//cube.c -- audio output through the Wii's DSP, via libogc's AESND
/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version. See also the license.txt file for *
 *   additional informations.                                              *
 *                                                                         *
 ***************************************************************************/

/* The alternative to the SDL driver (src/plugins/dfsound/sdl.c), selected by the SoundHwAccel
 * setting. Both receive the same thing from the SPU emulator: a signed 16-bit stereo
 * stream at the PlayStation's own 44100 Hz. The difference is what happens next.
 *
 *   SDL driver:   the CPU resamples 44100 -> 48000 in the audio callback, then libSDL
 *                 hands the result to the audio interface's DMA.
 *   this driver:  the stream is handed to an AESND voice AT 44100 Hz, and the DSP's
 *                 microcode does the rate conversion, mixing and volume. The CPU only
 *                 copies bytes.
 *
 * The DSP reads these buffers by DMA and does not see the CPU's cache, so every buffer
 * is 32-byte aligned, a multiple of 32 bytes long, and flushed before it is handed over.
 * Getting any of that wrong is inaudible under an emulator that does not model the cache
 * and produces noise on real hardware.
 */

#include "out.h"
#include "downmix.h"
#include "ratectl.h"
#include "aiclock.h"
#include "resample.h"
#include "../../core/psxcommon.h"

#include <malloc.h>
#include <string.h>
#include <ogc/cache.h>
#include <aesndlib.h>

#include "../../wii/DEBUG.h"
#include "../../wii/perf_prof.h"

char audioEnabled;          /* the "Audio" setting; also read by the menu */
unsigned int aesndAttenuation = 3;   /* see aesnd_set_volume() */

/* Each buffer MUST be a whole number of DSP_STREAMBUFFER_SIZE (1152) bytes. AESND's
 * stream mode copies an application buffer into the DSP in 1152-byte chunks and zero-fills
 * whatever a short final chunk lacks (libogc2 aesndlib.c, __aesndfillbuffer), and the DSP
 * plays that padding. The first version of this driver used 4096-byte buffers: 4096 mod
 * 1152 = 640, so every buffer ended in 512 bytes of silence, 128 frames, about 2.7 ms,
 * one hole per buffer, ~1800 of them in 100 s of Spyro, heard as crackle. Halving the
 * buffers doubled the holes, which is what gave it away. Measured 2026-09-20 in Dolphin
 * (DSP LLE, audio dump; scripts/wav_compare.py counts the holes).
 *
 * Four chunks per buffer (1152 frames, 24 ms at 48000 Hz, 26 at 44100), eight buffers,
 * the emulator throttled (cube_busy) at three buffers' worth of frames queued, counted to
 * the frame (cube_queued_frames): about 75 ms in hand (it was five whole buffers, ~120 ms,
 * counted a buffer at a time, until 2026-12-14). 1152 is also a multiple of 32, as the
 * cache flush needs. */
#define CUBE_BUF_BYTES    (DSP_STREAMBUFFER_SIZE * 4)
#define CUBE_BUF_FRAMES   (CUBE_BUF_BYTES / 4)      /* stereo, 16-bit */
#define CUBE_BUFFERS      8
/* keep roughly this many buffers' worth queued: SoundLatency (ai_queue_ms) rounded to whole
 * buffers, set at init: Low 2 (48 ms), Normal 3 (72 ms), High 5 (120 ms) */
static unsigned cube_busy_buffers = 3;
#define CUBE_BUSY_BUFFERS cube_busy_buffers
typedef char cube_buf_is_whole_chunks[(CUBE_BUF_BYTES % DSP_STREAMBUFFER_SIZE) == 0 && (CUBE_BUF_BYTES % 32) == 0 ? 1 : -1];

/* Mono (SoundOutput = Mono, latched in iDisStereo when the driver opens): the voice is
 * VOICE_MONO16 and the ring holds one 16-bit sample per frame, the downmix of each stereo
 * frame (downmix.h). A buffer keeps its 1152 FRAMES, so it is half the bytes (2304, two
 * whole DSP chunks, still a multiple of 32) and the queue depth, the throttle and the rate
 * control's target stay the same in milliseconds. Before 2026-12-13 the format line read
 * iDisStereo, nothing set it, and the feed always wrote stereo: had anything set it, the DSP
 * would have read each stereo frame as two mono ones, at half speed. */
#define CUBE_MONO_BUF_BYTES (CUBE_BUF_FRAMES * 2)
typedef char cube_mono_buf_is_whole_chunks[(CUBE_MONO_BUF_BYTES % DSP_STREAMBUFFER_SIZE) == 0 && (CUBE_MONO_BUF_BYTES % 32) == 0 ? 1 : -1];
static int frame_bytes = 4;                         /* 4 stereo, 2 mono: set by cube_init */
static int buf_bytes = CUBE_BUF_BYTES;              /* CUBE_BUF_FRAMES * frame_bytes */

/* One AESND request is a 2 ms DSP frame: 96 output frames at 48000 Hz. */
#define CUBE_DSP_FRAME_OUT 96

/* Dynamic rate control (ratectl.c): cube_feed keeps the ring near CUBE_BUSY_BUFFERS by
 * nudging the playback rate a fraction of a percent, once per feed (the SPU feeds about 16
 * times per emulated frame, ~46 frames each), from the ring's occupancy. In Hold mode the
 * DSP microcode does the 44100 -> 48000 conversion (hold_in_hw), so the nudge moves the
 * voice frequency either side of 44100 Hz; in the interpolating modes resample.c converts
 * on the CPU and the voice plays 48000 Hz 1:1, so the nudge goes to the converter's ratio
 * (resample_set_ppm) instead. Until the ring has first reached its depth after init the
 * callback hands the DSP nothing, which it plays as silence: the loop starts at its
 * operating point instead of on the edge of empty. */
#define CUBE_TARGET_FRAMES (CUBE_BUSY_BUFFERS * CUBE_BUF_FRAMES)
static ratectl_t rate;
static int primed;                                  /* the ring has reached its target since init */
static u32 voice_rate;                              /* what the voice is set to play at */
static unsigned last_tick;                          /* time base at the previous feed, for the rate control's dt */

static AESNDPB *voice = NULL;
static unsigned char *ring[CUBE_BUFFERS];
static int fill_used;                               /* bytes already in ring[fill] */

/* Single producer (the emulator thread) and single consumer (the AESND callback, which
 * runs at interrupt time). Each side only ever writes its own counter, so neither needs
 * a lock: a 32-bit aligned store is atomic on this CPU. queued = filled - played. */
static volatile unsigned int filled = 0, played = 0;
static volatile unsigned int hand_tick;             /* ai_tick() when the callback last handed buffer played-1 to the DSP */
#ifdef PERF_PROF
static unsigned buf_peak[CUBE_BUFFERS];             /* "dryev:": the loudest sample of each ring buffer (cube_feed) */
static unsigned last_peak, cur_peak;                /* of the buffer handed last; of the buffer being filled */
#endif

static unsigned int cube_queued(void)
{
    return filled - played;
}

/* Frames not yet played, to the frame instead of to the 24 ms buffer. The buffer the DSP took
 * last (played - 1) is being consumed at the voice's rate, and the audio interface runs
 * exactly 48000.0 Hz against the time base (aiclock.h), so what is left of it follows from
 * the time since the callback handed it over. `played` and `hand_tick` are written at
 * interrupt time, in that order (tick first): re-read until they agree. The hand-over comes
 * a little before the first chunk is audible (AESND copies a buffer into the DSP in 1152-byte
 * chunks), so this reads a few ms low: the safe side for an underrun. */
static int cube_queued_frames(void)
{
    unsigned p, t, f;
    int q;

    do { p = played; t = hand_tick; } while (p != played);
    f = filled;
    q = (int)((f - p) * CUBE_BUF_FRAMES) + fill_used / frame_bytes;
    if (p) {
        unsigned done = ai_ticks_to_frames(ai_tick() - t, voice_rate);
        if (done > CUBE_BUF_FRAMES) done = CUBE_BUF_FRAMES;
        q += (int)(CUBE_BUF_FRAMES - done);
    }
    return q;
}

static void aesnd_set_volume(void)
{
    /* A leftover knob: nothing sets aesndAttenuation, there is no menu control for it (the
     * one that used to be called "volume" actually toggles SPU interpolation), and the CPU
     * output path has no volume control at all and always plays at full scale. The old
     * mapping turned the default of 3 into 127 of 255, which measured as this path being
     * 6.1 dB quieter than the one it replaces. Full scale at the default; larger values
     * attenuate, should anything ever set one. */
    u16 volume = 255;
    if (aesndAttenuation > 3) volume = (u16)(255u >> (aesndAttenuation - 3));
    if (voice) AESND_SetVoiceVolume(voice, volume, volume);
}

static void cube_callback(AESNDPB *pb, u32 state)
{
    if (state != VOICE_STATE_STREAM)
        return;

    if (!primed) {
        if (filled - played < CUBE_BUSY_BUFFERS) {
            PERF_ADD(rate_prefill, CUBE_DSP_FRAME_OUT);
            return;
        }
        primed = 1;
    }

    if (filled != played) {
        AESND_SetVoiceBuffer(pb, ring[played % CUBE_BUFFERS], buf_bytes);
        hand_tick = ai_tick();
#ifdef PERF_PROF
        last_peak = buf_peak[played % CUBE_BUFFERS];
        if (g_perf.out_dry_cur)
            perf_dry_end(last_peak);
#endif
        played++;
#ifdef PERF_PROF
        perf_silence(1, g_perf.out_dry_cur / 48);   /* a dry run ends: 48 output frames a millisecond */
#endif
        PERF_SET(out_dry_cur, 0);
    }
    else {
        PERF_ADD(out_dry, CUBE_DSP_FRAME_OUT);
        PERF_ADD(out_dry_cur, CUBE_DSP_FRAME_OUT);
#ifdef PERF_PROF
        if (g_perf.out_dry_cur == CUBE_DSP_FRAME_OUT) {
            PERF_INC(out_dry_runs);
            perf_dry_start(last_peak);
            g_perf.out_dry_vbl = perf_vblank_now();   /* where the "adrop:" line puts it */
        }
        PERF_MAX(out_dry_run_max, g_perf.out_dry_cur);
#endif
    }
    /* Nothing queued: hand the DSP nothing. AESND then asks again every 2 ms frame and plays
     * silence until a buffer arrives (so this counts output frames per request, like sdl.c;
     * before 2026-09-20 it added a whole buffer per request and read 12x too high). */
}

static int cube_init(void)
{
    int i;

    AESND_Init();               /* idempotent in libogc; also starts the DSP microcode */

    for (i = 0; i < CUBE_BUFFERS; i++) {
        if (ring[i] == NULL) {
            ring[i] = (unsigned char *)memalign(32, CUBE_BUF_BYTES);
            if (ring[i] == NULL)
                return -1;
        }
        memset(ring[i], 0, CUBE_BUF_BYTES);
        DCFlushRange(ring[i], CUBE_BUF_BYTES);
    }
    filled = played = 0;
    fill_used = 0;
    primed = 0;
    frame_bytes = iDisStereo ? 2 : 4;
    buf_bytes = CUBE_BUF_FRAMES * frame_bytes;
    last_tick = ai_tick();
    hand_tick = last_tick;
    cube_busy_buffers = (ai_queue_ms() * 48u + CUBE_BUF_FRAMES / 2) / CUBE_BUF_FRAMES;   /* 50/75/125 ms -> 2/3/5 */
    ratectl_init(&rate, CUBE_TARGET_FRAMES, RATECTL_CUBE);

    voice = AESND_AllocateVoice(cube_callback);
    if (voice == NULL)
        return -1;

    AESND_SetVoiceFormat(voice, iDisStereo ? VOICE_MONO16 : VOICE_STEREO16);   /* the ring's format: see CUBE_MONO_BUF_BYTES */
    voice_rate = resample_active() ? WII_SPU_FREQ : PS_SPU_FREQ;
    PERF_SET(rate_hz, voice_rate);
    AESND_SetVoiceFrequency(voice, voice_rate);    /* cube_feed follows the resampler mode and nudges this */
    aesnd_set_volume();
    AESND_SetVoiceStream(voice, true);
    AESND_SetVoiceStop(voice, false);
    return 0;
}

static void cube_finish(void)
{
    if (voice) {
        AESND_SetVoiceStop(voice, true);
        AESND_FreeVoice(voice);
        voice = NULL;
    }
    filled = played = 0;
    fill_used = 0;
}

/* Non-zero means "enough audio is queued, stop producing". Returning zero makes the SPU
 * emulator generate more samples to catch up (see DF_SPUasync). */
static int cube_busy(void)
{
    if (voice == NULL) return 1;
    return cube_queued_frames() >= CUBE_TARGET_FRAMES;
}

static int cube_feed(void *data, int bytes)
{
    const unsigned char *src = (const unsigned char *)data;
#if PERF_PROF_GATE
    unsigned long long stall_t0 = 0;
#endif

    if (voice == NULL) return 0;   /* the audioEnabled gate lives in DF_SPUasync */
#ifdef PERF_PROF
    {
        static unsigned long long last_us;
        unsigned long long now = perf_now_us();
        if (last_us && now - last_us >= 30000 && g_perf.xa_stream_on)
            perf_feedgap((unsigned)((now - last_us) / 1000));
        last_us = now;
    }
#endif

    while (bytes > 0) {
        unsigned char *dst;
        int space, chunk;

        /* Ring full: drop the excess rather than overwrite a buffer the DSP may be
         * reading. The throttle above normally prevents this. */
        if (cube_queued() >= CUBE_BUFFERS) {
#if PERF_PROF_GATE
            /* Gate and cov builds never drop: wait for the AESND callback (an interrupt: it runs while this
             * thread sleeps) to hand a buffer to the DSP. The record then does not depend on host speed. */
            if (perf_feed_stall(&stall_t0))
                continue;
#endif
            PERF_INC(out_drop);
            perf_drop_note();
            break;
        }

        dst   = ring[filled % CUBE_BUFFERS];
        space = (buf_bytes - fill_used) / frame_bytes;   /* in frames: the input is stereo, the ring may be mono */
        chunk = bytes / 4 < space ? bytes / 4 : space;
        if (chunk == 0)
            break;                                       /* a partial frame: the mixer never sends one */

#if PERF_PROF_GATE
        perf_drv_u32((unsigned)(filled % CUBE_BUFFERS));   /* VSG5 "drv": which buffer and offset the chunk goes to */
        perf_drv_u32((unsigned)fill_used);
#endif
        if (frame_bytes == 2)
            downmix_frames((short *)(dst + fill_used), (const short *)src, chunk);
        else
            memcpy(dst + fill_used, src, chunk * 4);
#if PERF_PROF_GATE
        perf_drv_bytes(dst + fill_used, chunk * frame_bytes); /* VSG5 "drv": the bytes as stored (read back from the buffer, so a bug in the copy shows) */
        stall_t0 = 0;                           /* a chunk went in: the next full ring starts a new 3 s wait */
#endif
#ifdef PERF_PROF
        {
            unsigned pk = perf_peak16((const short *)src, chunk * 2);   /* chunk stereo input frames = 2 samples each */
            if (pk > cur_peak) cur_peak = pk;
        }
#endif
        fill_used += chunk * frame_bytes;
        src       += chunk * 4;
        bytes     -= chunk * 4;

        if (fill_used == buf_bytes) {
            /* The DSP fetches this by DMA and never sees the cache. */
            DCFlushRange(dst, buf_bytes);
#ifdef PERF_PROF
            buf_peak[filled % CUBE_BUFFERS] = cur_peak;
            cur_peak = 0;
#endif
            fill_used = 0;
            filled++;       /* publish only after the flush */
        }
    }

#if PERF_PROF_GATE
    perf_drv_u32((unsigned)filled);   /* VSG5 "drv": the buffer count published to the DSP callback, once per feed */
#endif

    /* Rate control, once per feed. `played` is written at interrupt time; a 32-bit read of
     * it is atomic and a value one request stale is fine for a loop this slow. The
     * frequency write masks interrupts and takes effect at the next 2 ms DSP frame; the
     * microcode's 16.16 accumulator just gets a new increment, nothing in the output jumps. */
    /* Hold mode hands the mixer's 44100 Hz stream to the DSP and its microcode holds; the
     * interpolating modes arrive here already at 48000 Hz and the voice plays them 1:1.
     * Up to five buffers queued at the old rate play at the new one after a mode change, a
     * ~130 ms pitch wobble once per switch; the setting is a test knob, changed from the menu. */
#if !PERF_PROF_GATE
    /* Not in gate and cov builds: the ring's occupancy (host speed) is the controller's only input, so there the rate
     * path does not run at all; the converter keeps its nominal ratio and the voice the frequency cube_init gave it.
     * Coverage then shows these lines as not run (cov_gate), instead of running them with a pinned 0 ppm. */
    {
        int queued = cube_queued_frames();
        const int resampling = resample_active();
        /* dt in 44.1 kHz frames, the controller's unit (as sdl.c), from the time base: the
         * audio interface drains at exactly 48000.0 Hz against it, so real elapsed time is
         * the consumer's time. (Before, it was the audio fed, i.e. emulated time.) */
        unsigned now = ai_tick();
        if (primed) PERF_LAT(cube_queued_frames());
        int dt     = (int)ai_ticks_to_frames(now - last_tick, PS_SPU_FREQ);
        last_tick  = now;
        int ppm    = ratectl_update(&rate, queued, dt);
        u32 hz;
        if (resampling) {
            resample_set_ppm(ppm);
            hz = WII_SPU_FREQ;
        } else {
            hz = (u32)(((u64)PS_SPU_FREQ * (u32)(1000000 + ppm)) / 1000000u);
        }
        if (hz != voice_rate) {
            AESND_SetVoiceFrequency(voice, hz);
            voice_rate = hz;
            PERF_INC(rate_changes);
        }
    }
#endif

    return 0;
}

void pauseAudio(void)
{
    if (voice) AESND_SetVoiceStop(voice, true);
}

void resumeAudio(void)
{
    if (voice) AESND_SetVoiceStop(voice, false);
}

void out_register_cube(struct out_driver *drv)
{
    drv->name   = "cube";
    drv->init   = cube_init;
    drv->finish = cube_finish;
    drv->busy   = cube_busy;
    drv->feed   = cube_feed;
    drv->hold_in_hw = 1;    /* the microcode's own 16.16 hold, when the mode is Hold */
}
