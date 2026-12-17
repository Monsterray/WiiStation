/* SDL Driver for P.E.Op.S Sound Plugin
 * Copyright (c) 2010, Wei Mingzhi <whistler_wmz@users.sf.net>.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02111-1307 USA
 */

#include <stdlib.h>
#include <string.h>
#include <SDL/SDL.h>
#include "out.h"
#include "downmix.h"
#include "../../core/coredebug.h"
#include "../../wii/DEBUG.h"
#include "../../core/psxcommon.h"
#include "../../wii/perf_prof.h"
#include "ratectl.h"
#include "aiclock.h"
#include "resample.h"

// 2026-12-14: the operating point is 75 ms (7200 shorts), counted to the frame with the
// time base (sdl_queued_frames); it was 125 ms. The notes below are from the 250 ms days.
//
// Reverted to the original ~250ms: sdl_busy()'s "keep generating more
// samples" heuristic targets BUFFER_SIZE/2 fill as its steady-state
// operating point (not just an emergency-refill threshold), so doubling
// this also doubled the actual audio latency (~125ms -> ~250ms) --
// audible as audio lagging behind video. The frame-limiter fix
// (c19c70f) already removes the speed bursts this was meant to absorb.
//
// The ring holds 48000 Hz data (the conversion moved to resample.c, in
// front of the driver), so both sizes below are the old 44100 Hz figures
// scaled by 48000/44100: the same capacity and latency in milliseconds.
#define BUFFER_SIZE        24000
//#define BUFFER_SIZE        12000

// sdl_busy()'s operating point kept as its own literal, deliberately NOT
// derived from BUFFER_SIZE: the capacity (ring-buffer/overflow headroom)
// and the catch-up target (steady-state latency) are two different
// concerns that used to be the same constant (BUFFER_SIZE/2) -- that's
// exactly what caused the latency regression above. If BUFFER_SIZE ever
// needs to grow again for overflow headroom, this stays fixed and the
// operating latency won't silently move with it. Set to match the
// current BUFFER_SIZE/2 (12000) so behavior is unchanged by this split.
#define BUSY_TARGET_SAMPLES 7200

/* Dynamic rate control (ratectl.c): the callback keeps the ring near BUSY_TARGET_SAMPLES
 * by nudging the 44100 -> 48000 conversion ratio a fraction of a percent up or down, once
 * per callback (libSDL asks for half of spec.samples at a time: 1024 output frames, 21 ms,
 * measured as 47 callbacks a second), from the ring's occupancy. The conversion itself
 * lives in resample.c on the mixer's thread, for every SoundResampler mode, so the nudge
 * is handed over with resample_set_ppm() and this callback is a plain copy. Until the
 * ring has first reached its target after init, the callback plays silence: the loop
 * starts at its operating point instead of on the edge of empty. */
/* BUSY_TARGET_SAMPLES is the Normal depth; the SoundLatency setting (ai_queue_ms) picks the
 * real one at init: Low 2400, Normal 3600, High 6000 frames (50, 75, 125 ms). */
static unsigned sdl_target_frames = BUSY_TARGET_SAMPLES / 2;
#define SDL_TARGET_FRAMES   sdl_target_frames
#define SDL_CALLBACK_FRAMES 2048
static ratectl_t rate;
static int primed;                          /* the ring has reached its target since init */

/* Ring of 16-bit samples, L/R interleaved, so a frame is two shorts at an even index
 * (BUFFER_SIZE is even). iWritePos is the next index the emulator thread writes,
 * iReadPos the next index the SDL callback reads; equal means empty, and the writer
 * leaves one frame free so full and empty stay distinct. Each side stores only its
 * own index and only after its samples are in place, so no lock is needed.
 *
 * The ring used to be advanced one short at a time and the callback tested
 * `iReadPos != iWritePos` once per output frame before reading two shorts. When the
 * ring ran dry the reader could land one short past the writer, the test then held
 * for a whole lap and the previous 250 ms of audio played again: heard as an echo
 * whenever the core fell behind real time (Spyro speech under Dolphin, SoundTempo=0:
 * the dump's speech jumped by exactly +250 ms every few hundred ms).
 *
 * The old writer also pre-incremented iWritePos before each store, so the run's first
 * sample landed at index 1 and every frame the reader took at an even index straddled
 * two source frames: the right channel came out one 44.1 kHz sample behind the left in
 * every dump of this path (R[n] == L[n-1] in 75% of Spyro's dual-mono speech frames,
 * while the AESND path had R == L). Storing at wp and wp+1 keeps the frames whole. */
short            *pSndBuffer = NULL;
volatile int    iReadPos = 0, iWritePos = 0;

/* The queue in frames, to the frame. The ring alone is a staircase: it only drops when the
 * callback takes a block (1024 frames, 21 ms). The block taken last is still playing, and the
 * audio interface drains it at exactly 48000.0 Hz against the time base (aiclock.h), so what
 * is left of it follows from the time since the callback. ring + that remainder is the audio
 * the driver still owes the speakers; the emulator thread's sdl_busy() and the rate control
 * both read it. Written at the end of the callback: frames first, tick last, re-read until
 * the pair is stable. */
static volatile unsigned cb_tick;
static volatile int cb_frames;

static int sdl_queued_frames(void)
{
    int q = iWritePos - iReadPos, n;
    unsigned t;

    if (q < 0) q += BUFFER_SIZE;
    q >>= 1;
    do { t = cb_tick; n = cb_frames; } while (t != cb_tick);
    if (n > 0) {
        unsigned done = ai_ticks_to_frames(ai_tick() - t, AI_OUT_HZ);
        if (done < (unsigned)n) q += n - (int)done;
    }
    return q;
}
//extern char audioEnabled;

static void SOUND_FillAudio(void *unused, Uint8 *stream, int len) {
    extern int stop;
    if (stop == 1)
    {
        return;
    }

    int16_t *p = (int16_t *)stream;
    int queued, ppm = 0, len0;              /* 0 ppm: the converter's nominal ratio */

    if (pSndBuffer == NULL) {                /* between games: the device stays open (sdl_finish) */
        memset(stream, 0, len);
        return;
    }

    //len >>= 1;
    len >>= 2;
    len0 = len;

    queued = sdl_queued_frames();           /* frames: the ring plus what is left of the last block */
    if (!primed) {
        if (queued < SDL_TARGET_FRAMES) {
            memset(stream, 0, len * 2 * sizeof(int16_t));
            PERF_ADD(rate_prefill, len);
            perf_aq_log((unsigned)queued, 0);
            return;
        }
        primed = 1;
    }
    /* dt in 44.1 kHz frames, the controller's unit: what the mixer had to produce for this
     * callback's worth of output */
#if !PERF_PROF_GATE
    /* Not in gate and cov builds: the queue's occupancy (host speed) is the controller's only input, so there the rate
     * path does not run at all and the converter keeps its nominal ratio (resample_reset). Coverage then shows these
     * lines, and resample_set_ppm, as not run: a change to them cannot reach the record, and says so (cov_gate). */
    ppm  = ratectl_update(&rate, queued, (int)(((unsigned)len * SINC) >> 16));
    resample_set_ppm(ppm);
#endif
    perf_aq_log((unsigned)queued, ppm);

//    while (iReadPos != iWritePos && len > 0) {
//        *p++ = pSndBuffer[iReadPos++];
//        if (iReadPos >= BUFFER_SIZE) iReadPos = 0;
//        --len;
//    }
    // The ring already holds 48000 Hz frames (resample.c converted them before sdl_feed,
    // Hold mode included), so this is a plain copy, whole frames only: never step past
    // the writer.
    while (len > 0)
    {
        int rp = iReadPos;
        int avail = iWritePos - rp;
        if (avail < 0) avail += BUFFER_SIZE;
        if (avail < 2)
            break;
        *p++ = pSndBuffer[rp];
        *p++ = pSndBuffer[rp + 1];
        rp += 2;
        if (rp >= BUFFER_SIZE) rp = 0;
        iReadPos = rp;
        --len;
    }
    cb_frames = (len0 - len);               /* this block starts playing now */
    cb_tick   = ai_tick();
    PERF_ADD(out_dry, len);
#ifdef PERF_PROF
    {
        /* "dryev:": the loudest sample of what played next to the dry run (this block, or the one before) */
        static unsigned last_peak;
        unsigned peak = len0 > len ? perf_peak16((const short *)stream, (len0 - len) * 2) : last_peak;
        if (len > 0) {   /* a stretch of silence: counted once, however many callbacks it spans */
            if (g_perf.out_dry_cur == 0) {
                PERF_INC(out_dry_runs);
                perf_dry_start(peak);
                g_perf.out_dry_vbl = perf_vblank_now();   /* where the "adrop:" line puts it */
            }
            PERF_ADD(out_dry_cur, len);
            PERF_MAX(out_dry_run_max, g_perf.out_dry_cur);
        } else {
            if (g_perf.out_dry_cur)
                perf_dry_end(peak);
            perf_silence(1, g_perf.out_dry_cur / 48);   /* a dry run ends: 48 output frames a millisecond */
            PERF_SET(out_dry_cur, 0);
        }
        last_peak = peak;
    }
#endif

    // Ring buffer ran dry before satisfying the full request -- SDL does
    // not guarantee `stream` starts zeroed, so without this the tail would
    // play back whatever was previously in that memory (an audible pop).
    if (len > 0) {
        memset(p, 0, len * 2 * sizeof(int16_t));
    }

    #ifdef SHOW_DEBUG
//    if (len > 0) {
//        sprintf(txtbuffer, "Spu Speed slow %d \n", len * 2);
//        DEBUG_print(txtbuffer, DBG_SPU2);
//    }
    #endif // DISP_DEBUG
}

static void InitSDL() {
    if (SDL_WasInit(SDL_INIT_EVERYTHING)) {
        SDL_InitSubSystem(SDL_INIT_AUDIO);
    } else {
        SDL_Init(SDL_INIT_AUDIO | SDL_INIT_NOPARACHUTE);
    }
}

static void DestroySDL() {
    if (SDL_WasInit(SDL_INIT_EVERYTHING & ~SDL_INIT_AUDIO)) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    } else {
        SDL_Quit();
    }
}

/* The audio device is opened once and stays open for the session. SDL-for-Wii's
 * SDL_CloseAudio() leaves its AudioThread behind: one thread per game, and after ten or so
 * games all 16 of libogc2's threads were taken and the next thread (the CD read-ahead) could
 * not start (2026-09-30, perf.log "threads:"). A game's end now pauses the device and
 * drops its ring; the next game reuses the device. */
static int sdl_opened;

static int sdl_init(void) {
    SDL_AudioSpec                spec;
    short *buf;

    if (pSndBuffer != NULL) return -1;

    if (!sdl_opened) {
        InitSDL();

        spec.freq = WII_SPU_FREQ;
        spec.format = AUDIO_S16SYS;
        spec.channels = 2;
        spec.samples = SDL_CALLBACK_FRAMES;
        spec.callback = SOUND_FillAudio;

        if (SDL_OpenAudio(&spec, NULL) < 0) {
            DestroySDL();
            return -1;
        }
        sdl_opened = 1;
    }

    buf = (short *)malloc(BUFFER_SIZE * sizeof(short));
    if (buf == NULL)
        return -1;

    SDL_LockAudio();                         /* the callback runs under this lock */
    iReadPos = 0;
    iWritePos = 0;
    primed = 0;
    cb_frames = 0;
    sdl_target_frames = ai_queue_ms() * 48u;   /* 2400 / 3600 / 6000: well inside BUFFER_SIZE/2 */
    ratectl_init(&rate, SDL_TARGET_FRAMES, RATECTL_SDL);
    PERF_SET(rate_hz, WII_SPU_FREQ);
    pSndBuffer = buf;
    SDL_UnlockAudio();

    SDL_PauseAudio(0);
    return 0;
}

static void sdl_finish(void) {
    short *buf;

    if (pSndBuffer == NULL) return;

    SDL_PauseAudio(1);                       /* not SDL_CloseAudio(): see sdl_opened */
    SDL_LockAudio();
    buf = pSndBuffer;
    pSndBuffer = NULL;
    SDL_UnlockAudio();
    free(buf);
}

static int sdl_busy(void) {
    if (pSndBuffer == NULL) return 1;
    /* sampled here, not in the callback: the callback runs when the last block has just
     * finished, which is the top of the queue's sawtooth, not its mean */
    if (primed) PERF_LAT(sdl_queued_frames());

    return sdl_queued_frames() > SDL_TARGET_FRAMES;    /* enough queued: stop producing */
}

static int sdl_feed(void *pSound, int lBytes) {
    const short *p = (const short *)pSound;
    const int mono = iDisStereo;            /* out.h; the device stays stereo (opened once per session) */
    int wp;
#if PERF_PROF_GATE
    unsigned long long stall_t0 = 0;
#endif

    if (pSndBuffer == NULL) return 0;

    wp = iWritePos;
    while (lBytes >= 2 * (int)sizeof(short)) {
        int next = wp + 2;
        if (next >= BUFFER_SIZE) next = 0;
        if (next == iReadPos) {             /* full: drop the rest; the throttle normally prevents this */
#if PERF_PROF_GATE
            /* Gate and cov builds never drop: wait for the SDL audio thread (it drains the ring from the AI DMA
             * interrupt's wake-up while this thread sleeps) so the record does not depend on host speed. Frames
             * stored so far are published only after the feed, but a feed (at most 576 frames) is far smaller
             * than the ring (12,000), so the consumer always has published frames to take. */
            if (perf_feed_stall(&stall_t0))
                continue;
#endif
            PERF_INC(out_drop);
            perf_drop_note();
            break;
        }
#if PERF_PROF_GATE
        perf_drv_u32((unsigned)wp);         /* VSG5 "drv": where in the ring the frame goes (a ring-index bug moves it) */
#endif
        if (mono) {                         /* Mono output: both channels carry the downmix */
            short m = downmix_sample(p[0], p[1]);
            pSndBuffer[wp]     = m;
            pSndBuffer[wp + 1] = m;
        } else {
            pSndBuffer[wp]     = p[0];
            pSndBuffer[wp + 1] = p[1];
        }
#if PERF_PROF_GATE
        perf_drv_bytes(&pSndBuffer[wp], 4); /* VSG5 "drv": the frame as stored (read back from the ring, so a bug in the store shows) */
        stall_t0 = 0;                       /* a frame went in: the next full ring starts a new 3 s wait */
#endif
        p += 2;
        lBytes -= 2 * sizeof(short);
        wp = next;
    }
    /* Published once per feed, after its frames: the callback's queue reading (the rate
     * control's input) then counts whole feeds, not however far this loop had got when the
     * callback interrupted it -- that was wall-clock timing too (aq_cmp.py: 3..27 frames
     * apart in two runs at the same emulated cycle). */
    __asm__ __volatile__("" ::: "memory");   /* the frames land before the index that publishes them */
    iWritePos = wp;
#if PERF_PROF_GATE
    perf_drv_u32((unsigned)iWritePos);      /* VSG5 "drv": the index the callback is told about, once per feed */
#endif

    return 0;
}

void out_register_sdl(struct out_driver *drv)
{
    drv->name = "sdl";
    drv->init = sdl_init;
    drv->finish = sdl_finish;
    drv->busy = sdl_busy;
    drv->feed = sdl_feed;
    drv->hold_in_hw = 0;    /* nothing behind libSDL converts; always fed 48000 Hz */
}
