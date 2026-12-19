# WiiStation sound system: map, measured facts, and where to expand it

This is the reference for the SPU emulation and the sound output: the signal path, the
settings, the output drivers, the rate control, what was measured and what is still open.
Written 2026-09-20; paths, functions and settings last checked against the code on 2026-12-06
(develop 6ddf753b). Line numbers are approximate: check them against the tree you are on.

- The SPU plugin is `src/plugins/dfsound/`. In this file a bare `dfsound/x.c` means
  `src/plugins/dfsound/x.c`. Docs/reference/SOURCE_LAYOUT.md maps the old paths (`Gamecube/`,
  `SoftGPU/`, `GlesGpu/`) to the new ones.
- User-facing wording lives in `SETTINGS.md` section 4. The measurement method, the run loop
  and the case studies live in `.claude/skills/wiistation-diagnostics/` (case studies in
  `references/case-studies.md`).
- Anything marked *(unverified)* or **[unverified]** was not checked against a source or a
  run. Plans and ideas carry a status tag: **[done]**, **[partly]**, **[open]** or
  **[dropped]**.

## 0. Ten facts that cost runs to learn (read first)

1. `SPU_async(cycle, 1, ...)` fires **735 times per emulated second** (`src/core/psxcounters.c`
   root counter 4: every 46080 PSX cycles = 60 samples), not once per frame. Per-frame assumptions
   are 12x off; the first rate controller had the DSP integral 16x too fast for this reason.
2. The mixer's clock is `spu.cycles_played` (768 PSX cycles per 44.1 kHz frame). Anything
   that moves it (the legacy tempo pull-back) moves the SPU ahead of the *emulated* clock the
   CD-XA stream is fed on: one-sector (53 ms) speech gaps. **A gap exactly one source block
   long is a rate problem, not a decoder problem.**
3. CD-XA sectors arrive on the emulated schedule to the cycle: 37.8 kHz stereo = 1806336
   cycles apart (measured 1806050..1806618), one of every 8 sectors at 2x speed; the other 7
   are the interleave's other channels and are correctly filtered (`xa: filtered`).
4. The debug build runs at **about 0.5-0.56x of real time** in Spyro's speech scene under
   Dolphin. No output policy is clean there; the deficit lands as XA gaps (pull-back) or
   driver starvation (anything else). Judge audio behaviour on the **release DOL's dump**
   (`DOL=` env of `dolphin_run.sh`) and read the debug probes beside it, never one alone.
5. libSDL on the Wii calls the audio callback with **1024 output frames (21 ms), 47 times a
   second** (half of `spec.samples`), on its own thread. AESND asks every **2 ms DSP frame**
   (96 frames at 48 kHz) at interrupt time.
6. AESND stream mode copies in **1152-byte chunks and zero-fills a short final chunk**: a
   buffer that is not a whole number of chunks plays a hole every buffer (4096-byte buffers
   gave 2.7 ms of silence each, ~1800/100 s, heard as crackle). Compile-time check in
   `dfsound/cube.c` (`cube_buf_is_whole_chunks`, ~line 62).
7. Under Dolphin's default DSP HLE the AESND path is **silent** (ucode CRC 8d527c50 unknown to
   Dolphin, which instantiates AXWii). Use `DSP_LLE=1` (`scripts/dolphin_run.sh`; `wsx.sh run
   --dsp` sets it). The CRC was measured with libogc2's AESND microcode; libogc v3, the default
   build, ships a different `libaesnd/dspcode/dspmixer.s`, so its CRC is **[unverified]**.
   `dolphin_run.sh` now tests the value (`${DSP_LLE:-0} != 0`): `DSP_LLE=0` means HLE.
8. Two output drivers consuming the same mixer buffer are the cheapest source-vs-driver test:
   the DSP path's dump cleared the mixer and the disc when the SDL path showed R one sample
   behind L (it was the ring writer).
9. A bare autocorrelation peak can belong to the signal (Spyro's speech has one at 32 ms in
   every clean dump). To prove a repeat or an insertion, **align the suspect dump against a
   clean one** in 150 ms chunks and read the offset steps (+250 ms steps = the SDL ring
   replayed; +53 ms steps = an XA sector of silence inserted).
10. Since 2026-10-24 every text file is LF in the repository and in every checkout
    (`.gitattributes`), so exact-match edits work. Before that the sources were CRLF and
    `scripts/patch_text.py` was the way to edit them; it is still there. Build only from the
    devkitPro bash (`scripts/build.sh` or `scripts/wsx.sh build`).

## 1. Signal path

```
PSX game: SPU registers / SPU RAM DMA          disc sectors (src/core/cdrom.c cdrReadInterrupt)
        |                                              |  xa_decode_sector (src/core/decode_xa.c;
        |                                              |  psDecodeBlock16 in src/core/xaDecode.S)
        v                                              v  SPU_playADPCMchannel -> dfspu.c DF_SPUplayADPCMchannel
dfsound/registers.c                             dfsound/xa.c FeedXA: 37.8/18.9 kHz -> 44.1 kHz into the XA ring
        |                                         37.8 kHz with SoundXaResampler = 1 (default): FeedXA_zigzag,
        |                                         the PS1's 29-tap filter (xa_zigzag.h); otherwise nearest-sample
        |                                         (or Gaussian when Interpolation = 2)
        v                                         (spu.XAStart..XAEnd, 48000 uint32 = ~1.1 s); CDDA has its own ring
dfsound/dfspu.c do_samples(cycles_to): (cycles_to - cycles_played)/768 frames, rounded up to a
   multiple of 4; nothing below 4 frames
   24 ADPCM voices (adsr.c, gauss_i.h), reverb.c stereo bus (RVB[]), IRQ scheduling,
   xa.c MixCD: XA/CDDA ring -> CD attenuator matrix (spu.cdv) -> SSumLR[]; when the XA ring is
   empty it repeats the last value for 3 calls (XARepeat) then adds silence;
   do_samples_finish: main volume, saturate -> spu.pSpuBuffer (s16 stereo, 44100 Hz)
        |
        v
DF_SPUasync(cycle, flags=1): resample_feed(pSpuBuffer, frames)          [dfsound/resample.c]
   SoundResampler: Hold / Linear / Cubic, 44100 -> 48000, phase step = SINC * (1 + ppm)
   (ppm from the active driver's rate controller, resample_set_ppm, clamped to +-25000 ppm).
   Bypassed when the DSP driver is active in Hold mode (out_driver.hold_in_hw): the microcode
   holds instead. dfsound/out.c (SetupSound) picks the driver.
        |
        +--> dfsound/sdl.c  (SoundDriver = 0 "CPU", default): ring of 24000 shorts = 250 ms of
        |      48 kHz frames; callback is a plain frame-granular copy, measures occupancy,
        |      calls ratectl_update -> resample_set_ppm; zero-fills when dry (out_dry).
        |      Plays silence until the ring first reaches its target (6000 frames, 125 ms).
        |
        +--> dfsound/cube.c (SoundDriver = 1 "DSP"): 8 buffers x 1152 frames, one
               AESND VOICE_STEREO16; voice at 44100 Hz in Hold mode (microcode 16.16 hold,
               nudge = voice frequency) or 48000 Hz in Linear/Cubic (nudge -> resample_set_ppm).
               Throttle at 5 of 8 buffers (~120 ms at 48 kHz). DCFlushRange before publishing.
        |
        v
dfsound/ratectl.c: PI controller, +-5000 ppm authority, slew 3000 ppm/s, integral tau 30 s
   (only while |e| < 2500 ppm), occupancy EMA 125 ms; time constants in audio frames, so the
   call cadence does not matter. One instance per driver.
        |
        v
Audio Interface: one 2-channel 16-bit stream at 48000 Hz. libSDL or AESND sets the AI up;
WiiStation's own code does not. No other format leaves the console; an HDMI mod re-wraps this
same stereo stream (section 8.0).

Pacing of the whole core: src/plugins/gpu/soft/oldGpuFps.c FrameCap, due-time schedule with up
a bounded debt (LimiterDebt = 1 = Auto, the default: it follows SoundLatency, Low 12.5 ms,
Normal 40 ms, High 125 ms; 0 = 12.5 ms, 2 = 40 ms, 3 = 125 ms), a stall repaid by running
unthrottled, period from psxGetFps() in 1/256 tick.
```

Glue:
- `src/core/spu.c` maps the plugin API (`SPU_async`) and applies settings to the plugin
  (`setSpuInterpolation`, `setSpuTempo`, `setSpuReverb`).
- `src/wii/GamecubeMain.cpp` owns the setting variables, their defaults (`loadSettings`) and
  the `OPTIONS[]` table that reads `settings.ini` (was settingsRX2022.cfg).
  `src/wii/wiiSXconfig.h` has their enums.
- The Audio tab is `AUD_ROWS` in `src/ui/menu/pages/SettingsPages.h`: Advanced, the Enable row
  (Audio, XA, CDDA), the Sync row (Off/Tempo/Rate), Interpolation, and the DSP/CPU driver row.
  Its hooks are in `src/ui/menu/SettingsFrame.cpp`.
- The Advanced Sound page is `SOUND_ROWS` in `src/ui/menu/pages/OptionsPages.h`: Output
  Resampler, Reverb, Mixer Precision, XA Resampler. Add sound rows there, not on the tab.

## 2. What the PlayStation side provides (the channel model)

The PS1 has no mono/stereo mode; its SPU is inherently two-channel. "Dual-mono" output is
never a WiiStation state: it is what the mixer produces when every active source is centred
(Spyro's speech: R == L in 76-80% of non-silent frames, the rest is stereo music and SFX).

| Source | Channels | Where L/R is decided |
|---|---|---|
| 24 ADPCM voices | mono each, independent L/R volume (16-bit, sweeps) | game, per voice (`dfsound/registers.c` -> `s_chan[].iVolume[0]` (L) and `[1]` (R); `mix_chan`) |
| Reverb | one stereo bus, per-voice enable bit | `reverb.c`, `mix_chan_rvb` -> `RVB[]`, added after the dry mix |
| CD-XA | 37.8 or 18.9 kHz, mono or stereo, 4 or 8 bit; `xa.c` writes mono to both halves | disc content + the CD attenuator matrix |
| CD-DA | 44.1 kHz stereo, `DF_SPUplayCDDAchannel` into its own ring | disc content + matrix |
| CD attenuator matrix | `src/core/cdrom.c` LL/LR/RL/RR -> `spu.cdv`; `l = L*ll + R*rl`, `r = R*rr + L*lr` | game; can swap, mono-sum or mute the CD |
| SPU CD input volume | `iLeftXAVol/iRightXAVol` (0x1F801DB0/2) | game |
| Main volume | `H_SPUmvolL/R` | game |

There is **no host-side volume** (`spu_config.iVolume` = 1024 and its multiply in
`do_samples_finish` is commented out, `dfsound/dfspu.c` ~line 1064; `aesndAttenuation` has no
setter, so `aesnd_set_volume` plays at full scale, 255/255; the menu control once labelled
"Volume" toggled `Interpolation`). `iDisStereo` in `dfsound/cube.c` was dead and dangerous (since 2026-12-13 it is the mono latch, see 4.3)
(section 4.3).

## 3. Settings (user wording in SETTINGS.md section 4)

The rows are in `OPTIONS[]` and the defaults in `loadSettings()`, both in
`src/wii/GamecubeMain.cpp`.

| Key | Values | Default | Menu | Effect |
|---|---|---|---|---|
| `Audio` | 0/1 | 1 | Audio tab, Enable row, "Audio" | output on/off; the SPU is always emulated |
| `Interpolation` | 1 Simple, 2 Gaussian | 2 | Audio tab | voice and legacy FeedXA sample interpolation |
| `DisableXa`, `DisableCdda` | 0/1 | 0 | Audio tab, Enable row, "XA" and "CDDA" (a lit button plays) | mute those sources |
| `SoundDriver` (was `SoundHwAccel` up to 5.13.1; the old key is still read) | 0 CPU, 1 DSP | 0 | Audio tab, DSP/CPU row | SDL (CPU) or AESND (DSP) output driver, read when a game starts |
| `SoundOutput` | 0 Stereo, 1 Mono | 0 | Audio tab, "Output" | M = (L + R) >> 1 on both channels, both drivers (section 4.3); read when a game starts |
| `SoundResampler` | 0 Hold, 1 Linear, 2 Cubic | 2 | Advanced Sound, "Output Resampler" | the 44100 -> 48000 conversion (resample.c); applies at once |
| `SoundRateControl` | 0/1 | 1 | Audio tab, Sync = Rate | output-stage rate nudge from queue occupancy (ratectl.c) |
| `SoundTempo` | 0/1 | 0 | Audio tab, Sync = Tempo | legacy mixer-clock pull-back; kept for A/B only |
| `SoundReverb` | 0/1 | 1 | Advanced Sound, "Reverb" | the SPU's stereo reverb bus on/off (`spu_config.iUseReverb`); added 2026-09-21 as the A/B tool for section 8's surround plan |
| `SoundMixerPrecision` | 0 Legacy, 1 Hi-Fi | 1 | Advanced Sound, "Mixer Precision" | round instead of truncate at each `>>14` in the mixer (section 12) |
| `SoundXaResampler` | 0 Legacy, 1 Hi-Fi | 1 | Advanced Sound, "XA Resampler" | 37800 Hz XA through the PS1's 29-tap filter; 18900 Hz streams always take the legacy step (section 12) |
| `SoundLatency` | 0 Low (~50 ms), 1 Normal (~75 ms), 2 High (~125 ms) | 2 | Advanced, SPU tab, "Sound Latency" | the output queue's target depth (`aiclock.h` `ai_queue_ms`; DSP 2, 3 or 5 buffers); read when a game starts |
| `LimiterDebt` | 0 = 12.5 ms, 1 = Auto, 2 = 40 ms, 3 = 125 ms | 1 | none | how much lateness the frame limiter pays back (section 5); Auto follows `SoundLatency` (Low 12.5, Normal 40, High 125 ms). Up to 6.0.0, 1 was 125 ms (the default then), so a saved settings.ini now reads Auto |

The Sync row writes both keys (Off = both 0). Both mechanisms can coexist in the file
without harm; the menu makes them exclusive. Not settings but state that matters:
`iDisStereo` (now the mono latch set from `SoundOutput`, see 4.3), `aesndAttenuation` (dead).

## 4. Output drivers in detail

### 4.1 SDL (`dfsound/sdl.c`)
- Ring of `BUFFER_SIZE = 24000` shorts = 12000 frames = 250 ms at 48 kHz. Frames are two
  shorts at even indexes; `iWritePos`/`iReadPos` are next-to-write/next-to-read, equal means
  empty, the writer leaves one frame free. The writer (`sdl_feed`) stores a whole feed, then a
  compiler barrier, then publishes `iWritePos` once per feed (e10b1fc7: a per-frame publish let
  the callback count half a feed, so two runs differed); the reader takes whole frames and
  never steps past the writer. A full ring drops the rest of the feed (`out: drop`); gate and
  cov builds wait instead and leave the rate control out (c3448b9f).
- `sdl_busy()` = queued frames (`sdl_queued_frames`: the ring plus what is left of the block the
  callback took last, from the time base, `aiclock.h`) > `SDL_TARGET_FRAMES`, from
  `BUSY_TARGET_SAMPLES` (7200 shorts, ~75 ms, the Normal depth) scaled by `SoundLatency`
  (`ai_queue_ms`: 50, 75 or 125 ms; the default High is the ~125 ms of before 2026-12-14): the
  steady-state latency knob, deliberately separate from capacity.
- Rate control target `SDL_TARGET_FRAMES` (3600 at Normal, 6000 at High); until first reached, the callback plays
  silence (`rate_prefill` counts it). Each callback: occupancy -> `ratectl_update` (dt in
  44.1 kHz frames = `len * SINC >> 16`) -> `resample_set_ppm`.
- History: two bugs in the pre-ce10881 ring. (a) The writer pre-incremented and stored, so the
  stream started at index 1 and every even frame straddled two source frames: **R one 44.1 kHz
  sample behind L** in every CPU-path dump ever made (case study 9). (b) The callback tested
  `iReadPos != iWritePos` once per output frame and then read two shorts: a dry ring let the
  reader hop past the writer and lap the stale ring, **replaying 250 ms** (case study 7's
  "echo", found with SoundTempo=0).
- `hold_in_hw = 0`: always fed 48 kHz; Hold mode is resample.c's Hold.

### 4.2 AESND / DSP (`dfsound/cube.c`)
- One stream voice, `VOICE_STEREO16` (`VOICE_MONO16` with `SoundOutput` = Mono, section 4.3). Voice frequency 44100 in Hold mode (the AESND microcode
  `libaesnd/dspcode/dspmixer.s` does a 16.16 zero-order hold to 48 kHz; an earlier note
  claiming a FIR was wrong; read in libogc2's copy, libogc v3's copy differs and is
  **[unverified]**), 48000 in Linear/Cubic (1:1). Volume 255/255 (`aesnd_set_volume`).
- Ring of 8 buffers x 4 chunks x 1152 bytes (1152 frames, 24 ms at 48 kHz); 32-byte aligned;
  `DCFlushRange` before `filled++`. Producer/consumer counters, no lock; the callback runs at
  interrupt time and hands the DSP nothing until `CUBE_BUSY_BUFFERS` (3; 5 until 2026-12-14)
  buffers are queued (silence, `rate_prefill`).
- Occupancy is counted to the frame, not the buffer (`cube_queued_frames`): whole buffers not
  yet handed over, the fill of the buffer being written, and what is left of the buffer the
  DSP took last, from the time base since the callback stamped `hand_tick` (the AI plays
  exactly 48000.0 Hz against the time base: wii-bench facts `timing.ai-sample-counter.read`,
  `timing.ai-dma.blocks-left`; `timing.ai-sample-counter.drift`, wii-bench d132101: under
  0.0001 ppm over 600 s on devwii and lrwii). `cube_busy` and the controller both use it. The stamp comes a
  few ms before the buffer is audible, so the figure reads slightly low (safe for underruns).
  Mixer and PS1 timers stay on emulated cycles; only the driver's throttle reads the time base.
- `cube_feed` runs the controller once per feed (dt = real elapsed time from the time base, in
  44.1 kHz frames; before 2026-12-14 the frames fed; in Linear/Cubic the 48 kHz figure is
  scaled by `SINC` where counted from frames, as in sdl.c, since 20320fc6); nudge = voice frequency (Hold) or `resample_set_ppm`
  (Linear/Cubic). A mode switch lets up to 5 queued buffers play
  at the wrong rate once (~130 ms wobble); the setting is a test knob.
- CPU saved versus SDL: ~25% of the sound system's time, itself < 1% of a frame. The gain is
  CPU time and latency, not fidelity.
- `hold_in_hw = 1`.

### 4.3 Mono output (`iDisStereo`, setting `SoundOutput`)
Until 2026-12-13 `AESND_SetVoiceFormat(voice, iDisStereo ? VOICE_MONO16 : VOICE_STEREO16)`
read a flag nothing set while the feed always wrote interleaved stereo bytes: had anything set
it, the DSP would have read each stereo frame as two mono ones (half speed, an octave down, L/R
alternating). Now `SetupSound` (out.c) latches `SoundOutput` into `iDisStereo` before the
driver opens, and both drivers downmix in their feed with one function
(`dfsound/downmix.h`, M = (L + R) >> 1: no clipping possible), after resample.c, so the
converter and the rate control see the same stereo stream in both modes:
- sdl.c: the device stays stereo; each ring frame is (M, M).
- cube.c: the voice is `VOICE_MONO16` and the ring holds one sample per frame. A buffer keeps
  its 1152 frames (2304 bytes, two whole DSP chunks), so queue depth, throttle and the rate
  control's target are unchanged in milliseconds; only the byte counts use `frame_bytes`.
- AESND's own two-chunk stream buffer (2 x 1152 bytes) holds 576 mono frames per chunk against 288 stereo, so the
  DSP path's mono plays 576 frames (12 ms) later than its stereo; the CPU path's is not delayed.
Proof (2026-12-13, Spyro speech input, `wsx.sh run --fast`, so `SoundRateControl=0 SoundTempo=0`):
`wsx.sh audio STEREO MONO --mono [--tol 1]` (wav_compare.py `--mono`, tested by tests/wav_compare_mono_test.py).
CPU driver: 7,072,757 frames (147.3 s) all L == R == (L + R) >> 1 of the stereo run, delay 0. DSP driver (LLE):
6,660,085 frames, delay 576, L == R on all, 0.47% off by 1 (the DSP's volume scaling rounds one mono sample, not
two), none by more. Same 48000 Hz, no drift over the run: no half speed.

## 5. Keeping the output fed: what was tried, what was measured

| Mechanism | Where | Effect | Measured |
|---|---|---|---|
| Tempo pull-back (`SoundTempo`) | `DF_SPUasync`: `cycles_played -= 367*768` when `!busy()` | mixer runs at wall rate; SPU state ahead of emulated time; XA drains | 61 one-sector gaps in 110 s at 0.56x (debug); release ~real time: 2 gaps in 110 s; release with it OFF and nothing else: 19 starvation gaps (before rate control existed) |
| Rate control (`SoundRateControl`) | ratectl.c via sdl.c / cube.c / resample.c | mixer on emulated time; playback +-0.5% from occupancy | release CPU 14 zero-runs / 209 ms in 160 s, DSP 4 / 203 ms, all at boot/title/level load; debug at 0.51x: controller pinned at -0.5%, queue empty, XA gaps 0, `out dry` ~1.17 M frames |
| Limiter debt | `FrameCap` (`src/plugins/gpu/soft/oldGpuFps.c`), `LimiterDebt` | core runs unthrottled after a stall until caught up, bound 125 ms from 814e989a (the bound was 12.5 ms by a unit slip, still `LimiterDebt` = 0); since try/audio-latency the default is Auto (`LimiterDebt` = 1), which follows `SoundLatency`: 125 ms at the default High, 40 ms at Normal, 12.5 ms at Low. More than about half the queue only overfills it after a stall (Normal queue peaks 161-211 ms at 125 ms of debt, 86-129 at 40) | removes the permanent lag every SD stall used to leave; PEOPS' 59.84 Hz pacing (-0.26% built-in drift) replaced by `psxGetFps()`. 814e989a, Spyro's world-entry stall: speed 1.000 vs 0.995, sound queue average 7033 vs 4411 samples, rate saturation 0 vs 240 updates (125 ms vs 12.5 ms) |

Upstream pcsx-rearmed ships the pull-back behind `iTempo = 0`. DuckStation and Mednafen
never let the SPU consume emulated sources faster than emulated time: CD audio sits in a
FIFO the SPU drains at exactly 44.1 kHz emulated, and the real-time mismatch is absorbed in
the host output (DuckStation: buffered stream with stretch/resample modes; libretro cores:
the frontend's dynamic rate control plus audio-occupancy-driven frame skip). The rate control
here is that model. A three-model local-LLM panel (gemma4, qwen3.6, muse-glimmer) agreed
unanimously on it and on keeping the mixer strictly on emulated time.

Open: the controller's **steady-state offset** on a machine with headroom is unmeasured
(debug too slow, release blind). **[open: no recorded measurement in git or Docs.]**
Boot-phase chop: during JIT warm-up the queue drains and the 0.5% loop takes ~25 s to refill;
5-6 silences of 10-20 ms when sound starts (release). **[open: see section 9.]**

Since 2026-10-13 (e10b1fc7) the rate control is deterministic per feed: resample.c reads the
nudge once per `resample_feed`, sdl.c publishes once per feed, and the limiter's tick no longer
jumps every 71.6 minutes (it made FrameCap run 125 ms ahead, then +0.5 % pitch for ~50 s).
Two rate-controlled runs of one input still differ in the resampled output, because the
controller reads host timing: `wsx.sh run` therefore defaults to `--fast` with
`SoundRateControl=0 SoundTempo=0`, and `--realtime` is for anything about timing.

## 6. XA path specifics

- `src/core/decode_xa.c` parses the sub-header (freq, bits, stereo) on the first sector of a stream,
  decodes 18 groups x 4 (or 2) blocks x 28 samples per sector via the asm `psDecodeBlock16`,
  and precomputes `newSize` (output frames per sector: 2352 for 37.8 kHz stereo) and `sinc`.
- `FeedXA` (`dfsound/xa.c`) steps through the decoded PCM by `sinc` (nearest sample, or 4-tap
  Gaussian when `Interpolation = 2`) into the XA ring; with `SoundXaResampler = 1` (the default)
  a 37800 Hz stream goes through `FeedXA_zigzag` instead (see below); `XARepeat = 3`. Stops early (`xa_trunc`) if the ring
  is full. Returns immediately for the CdlPause flush (`nsamples == 0`); before 2026-09-20 that
  flush re-queued the previous sector's PCM because `iSize` is precomputed here.
- `MixCD` applies the CD matrix and the SPU CD volume; also writes the CD capture buffers.
- Real hardware resamples XA 37.8 -> 44.1 kHz with a 7-phase, 29-tap "zigzag" FIR (6 in ->
  7 out; DuckStation `ResampleXAADPCM`, Mednafen `CDADPCMImpulse` 25 taps). **[done 720a264c:
  `SoundXaResampler`, `FeedXA_zigzag` in `dfsound/xa.c`; made 36% cheaper and exact in
  8643dfd3, `dfsound/xa_zigzag.h`, host test `tests/xa_zigzag_test.c`.]** The legacy path is
  still nearest or Gaussian. Cost estimate before it was built: ~34 MACs per output frame,
  ~1.5 M MAC/s at 44.1 kHz. A measured audible gain on speech is still missing (section 12).
- 18.9 kHz streams (`freq == 18900`) take the legacy path with `newSize` doubled, whatever
  `SoundXaResampler` says (the PS1's filter for that rate needs its own table); untested here
  **[unverified]**.

## 7. Verification tooling (measured, never by ear alone)

- `scripts/wsx.sh build debug light | run NAME [--dol release] [--dsp] [--set K=V,...]
  [--input speech|title] [--realtime]` is the short loop (runs under `.runs/`, DOL copied; the
  header of `wsx.sh` lists every command). `run` defaults to `--fast` (rate control and tempo
  off, the audio dump bit-identical between runs); use `--realtime` for timing and rate-control
  questions. Host tests of the sound code: `tests/resample_test.c`, `tests/xa_zigzag_test.c`.
  `scripts/dolphin_run.sh` is the underlying runner: `AUDIO_DUMP=1` collects Dolphin's
  `*_dspdump.wav` (48 kHz stereo); `DSP_LLE=1` for the DSP path; `DOL=` picks the build.
  **Instances**: the script starts its Dolphin with `-u <this install's User dir>`, finds
  instances by command line, refuses only when one shares that user directory (same SD
  image: the user's GUI session or a stale run) and kills only its own PID. Another project's
  Dolphin with its own `-u` profile is left alone and the run goes ahead beside it (the Wii64
  pattern, `.dev/dolphin_test.sh`); with 32 cores the shared CPU did not change the numbers.
- `scripts/run_summary.py`: perf.log counters, audio timeline, silence runs; table across
  runs. `scripts/atrace_summary.py`: the `atrace.log` timeline (core speed emulated/wall
  between XA sectors, ring fill, gap lengths, heartbeat busy fraction, rate `D` records).
  `scripts/wav_compare.py`: level, clipping, silence, **short zero gaps**, **R==L at shift
  -1/0/+1** (a shifted winner = interleave fault). `scripts/wav_spectrum.py`: band energies
  for resampler images. `scripts/aq_cmp.py`: the per-callback queue log of two runs.
  Correlation between two separate runs is meaningless (never aligned).
- perf.log lines (debug build, `src/wii/perf_prof.c`): `xa:` sectors/starts/fed/trunc/fill/
  freq/stereo/dt/filtered, `xamix:` mix/hold/gaps/gap_samples | `spu:` ns/pulls/busy/desync |
  `out:` dry/drop/dry_runs/dry_max, `rate:` ppm/i/min/max/occ/updates/sat/changes/prefill,
  `alat:` output queue ms min/avg/max (sampled from the throttle, after the start fill; the
  controller's own input does not feed it) and underruns = `dry_runs` |
  `dryev:` one line per underrun (2026-12-15): its vblank, length, `pk=before/after` (loudest
  sample of the block played just before and just after it: both under ~100 means the game was
  silent and the gap was not heard), and the vblank of the ~300 ms before it with the most time
  outside the limiter's wait, split into sched/jit/post (slice phases), comp (Lightrec
  compiling), gpu, spu, cd, sdr/sdw (SD read/write on any thread), smax (longest single slice);
  `dryev: open` = still dry at the report (the chain's end-of-game work, not heard) |
  `limit:` debt_max/debt_drops, and `state: spu_hash= out_hash=` (the hash of every frame the
  mixer fed and of the output: equal `spu_hash` means the emulated side agrees). A stream that ends
  normally leaves `xamix gaps=1 gap_samples~88260` (the detector's 2 s tail): not a gap.
  `atrace.log` records: F/R sector (fill, mixer lag, busy), H hold start, G gap start, S
  heartbeat, D rate control. Armed by `atrace <vblank>` in autoinput.txt (Spyro speech: 2500).
- Cache coherency of the DSP path passed Dolphin's AccurateCPUCache (`CACHE=1`) on
  2026-09-19; run it before a release, not in the ordinary loop.
- Reference scene: Spyro (SCUS-94228) level-intro speech, `scripts/autoinput/spyro_speech.txt`
  (or `autoinput.txt` + `atrace 2500`), `scripts/runfiles/autoboot_spyro.txt`; as a chain,
  `scripts/chains/spyro_speech.txt`. The 2026-09 runs used a `settings_res0.cfg` in a local
  Dolphin SD folder **[unverified: not in the repository; runs now take their settings from
  `wsx.sh --set` and the run profile]**. Release DOL: speech at ~61 s of the dump; debug DOL:
  ~82 s (it is that much slower).

## 8. Surround over an HDMI-modded Wii: staged plan (planning only, nothing implemented)

**[open: nothing of 8.1-8.5 is built: no `SoundSurround` setting, no `dfsound/dpl2.c`, and no
source file calls `CONF_GetSoundMode()` (checked 2026-12-06). Only the A/B tool, `SoundReverb`,
exists (05b1372d).]**

### 8.0 The physical ceiling -- now confirmed, not assumed (checked 2026-09-21)

The target hardware for this plan is the **ElectronAVE kit**
(electron-shepherd.com/products/electronave-kit), an internal HDMI mod. Its own spec sheet
lists its audio input as simply **"Wii I2S"** -- it taps the console's internal I2S bus and
says nothing about multichannel or bitstream audio anywhere on the product page.

That single fact is now corroborated, not just assumed, by how the console's real audio
hardware is wired. Dolphin's own Audio Interface emulation (`Source/Core/Core/HW/
AudioInterface.cpp`, which has to be hardware-accurate to run real games) documents the
signal path in its own header comment:

```
(RAM)---->[AI FIFO]---->[SRC]---->[Mixer]---->[DAC]---->(Speakers)
                          ^
                          |
                      [L/R Volume]
                           \
(DVD)---->[Drive I/F]---->[SRC]---->[Counter]
```

with the note "The [Mixer]/[DAC] only operate at 48KHz." Two things follow directly: the
**[L/R Volume] stage is explicitly two channels**, the last processing step before the
Mixer/DAC on the DSP-audio path our own AESND/SDL output feeds, and the **output rate is a
single fixed 48 kHz** regardless of what rate anything upstream mixed at (our own
`resample.c` exists for exactly this reason). Community hardware notes (WiiBrew's Hardware
wiki) independently describe "an interface to the external 16-bit stereo digital-to-analog
converter within the Hollywood chip" -- 16-bit stereo again, from a second, independent
source. I2S itself (the bus ElectronAVE reads) is the same signal that would otherwise have
gone to that DAC: whatever the DAC would have played, I2S carries, in the same 2-channel
form. There is no point in this chain, on this specific kit, where more than two channels
ever exist. **This closes the "unverified" flag the previous draft of this plan carried**;
the ceiling is confirmed by the mod's own spec sheet and by Dolphin's hardware-accurate
emulation of the chip agreeing independently. It also means the plan needs no per-kit
branching -- any other HDMI mod that also taps Wii I2S (Wii Dual and similar) sees the same
signal and the same ceiling.

Given that ceiling, "surround in hardware" can only mean one thing on this console: **Dolby
Pro Logic II matrix-encoded stereo**, the same 2-channel signal carrying front and rear
information via amplitude and a 90-degree phase relationship, decoded back into more
speakers by a receiver or TV downstream. The Wii system menu already has a sound-mode
setting for exactly this (`CONF_SOUND_MONO`/`STEREO`/`SURROUND`, read with
`CONF_GetSoundMode()`), but nothing in libogc/libogc2 ships a DPL2 *encoder*, and WiiStation
never reads the setting. Both gaps have to be closed for this to work.

### 8.1 What we would be encoding (there is no real 5.1 source)

A conventional DPL2 encoder takes real front L/R/C and surround L/R and folds them into
two channels. We do not have that: the PS1's SPU only ever produces a genuine 2-channel
mix (`SSumLR[]`) plus one genuine stereo *reverb* bus (`RVB[]`, computed separately in
`do_samples` and added to `SSumLR[]` afterwards -- see section 1's diagram). So step one is
not encoding, it is **deciding what synthetic rear content to manufacture from a stereo
source**, i.e. an ambience-extraction upmix, and only step two is the real, checkable DPL2
math. The proposal carried over from the earlier draft of this section still holds and
needs no new invention: front = the dry mix, rear = the reverb bus. It is the one upmix that
tracks the game's own authored intent (SPU reverb is how PS1 games do hall/room/echo), not
a generic stereo-to-surround heuristic, and it is free: `RVB[]` already exists at exactly the
right point in the pipeline. A game that never turns SPU reverb on will simply upmix to
nothing and sound like plain stereo -- an acceptable degrade, not a bug, and worth a line in
the setting's own description so nobody reports it as broken.

### 8.1a Checked against Nintendo's own first-party ucodes -- the picture changed (2026-09-21)

Two of Dolphin's HLE ucode reimplementations cover real, famous, DPL2-marketed GameCube/Wii
titles: AX (`AX.cpp`, several commercial titles) and Zelda (`Zelda.cpp`, used by *The Legend
of Zelda: The Wind Waker* among others; Dolphin's `UCodes.cpp` lists it as
`case 0x86840740 // Zelda WW - US`. An earlier draft said WiiStation's own `perf_prof.c` has
that line: it does not). Reading both end to end for the actual DPL2/surround mixing code found **no phase
shift, no Hilbert filter, no all-pass network anywhere in either one**:

- AX's `ConvertMixerControl` (`AX.cpp`): "DPL2 mixing" is a *routing* decision -- which
  gain-scaled buses (`MIX_MAIN_L/R`, `MIX_AUXA`, `MIX_AUXB`) a voice's samples get added
  into, selected by bits in `mixer_control`. `AXVoice.h` even carries its own
  `// TODO: Handle DPL2 on AUXB`, an admitted gap in Dolphin's reimplementation of this exact
  feature.
- Zelda's `use_dolby_volume` path (`Zelda.cpp` ~line 1284) is more sophisticated but the same
  family: a sine-table **2D quadrant panner** -- each voice has an X/Y position,
  `front_volume`/`back_volume`/`left_volume`/`right_volume` come from `m_sine_table` (a
  constant-power pan law), and the four quadrant volumes are `left*front`, `left*back`,
  `right*front`, `right*back`. Clever amplitude panning across four buses; still no phase
  term anywhere in the computation.

**This does not prove real hardware has no phase step it's hiding from Dolphin's HLE** (an
HLE reimplementation only has to reproduce what's audibly correct, and could be silently
skipping something). But real Dolby Pro Logic decoders are themselves *adaptive* --
they steer output from level and correlation cues between channels, not purely from a fixed
linear phase relationship -- so a well-tuned, gain-only, multi-bus upmix like Zelda's really
can produce a reasonable result on a real Pro Logic-capable receiver without the source ever
doing textbook quadrature encoding. That is the simplest explanation consistent with what
both ucodes actually do. It changes this plan's own ambition level: **a well-tuned gain-based
front/rear upmix, verified the same way (8.5), may already be "as legitimate" as what
Nintendo's own first-party audio engines did for the same marketing claim** -- build that
first, and only escalate to a real Hilbert phase network if round-trip verification through
a real decoder shows it is not enough. See 8.2 below either way; the gain coefficients there
apply to both approaches, phase or no phase.

**Could WiiStation drive one of these ucodes directly, then, to get surround for free?**
Architecturally, less awkward than it first looked: `AXUCode::OutputSamples` (`AX.cpp`)
just writes the final mixed samples into RAM at addresses *the caller* supplies -- it does
not demand exclusive ownership of the audio output path, so its result could in principle be
read back and spliced into this project's existing output drivers (`sdl.c`/`cube.c`) exactly
where `pSpuBuffer` plugs in today. But the DPL2/surround *math* it would hand back is, per
the code above, gain-only panning -- not a phase-encoded signal a real receiver would steer
any better than an upmix built here. The honest conclusion: driving Nintendo's ucode buys the
routing convenience of hardware already present, at the real cost of the full mailbox/PB
protocol (still large, section 9.2), for a mixing *result* this project could implement
itself, faster and more transparently, with a gain-based upmix of its own. **Recommendation:
build the gain-based upmix locally; do not chase driving AX or Zelda for this specific goal.**
If it turns out a real Hilbert phase network is worth adding later, drive real DSP LLE
(already used in this project's own test loop) to boot Wind Waker or an AX-DPL2 title,
capture its dump, and run Dolphin's own DPL2 decoder against it -- cheap, no new driver code,
and the only way to settle whether real hardware secretly does more than either HLE
reimplementation shows.

### 8.2 The DPL2 encode math -- researched 2026-09-21; the gains are solved, the phase network is not

Two independent notes on this project had recalled DPL2 coefficients from memory and they
disagreed with each other -- proof "from memory" is not good enough here, so this was
checked against real sources rather than picked. With no real center channel the encoder
still reduces to two terms per output:

```
Lt = L - j(a*Ls + b*Rs)
Rt = R + j(b*Ls + a*Rs)
```

**The gains (`a`, `b`) are the easy, converged part.** Every real source checked agrees on
the shape and lands in a narrow range: a general audio-engineering write-up gives
`a=0.8164, b=0.5774` (these satisfy `a^2+b^2=1`, a proper constant-power pan, checked by
hand). FFmpeg's own matrix-encoding code (`libswresample/rematrix.c`, the implementation
behind its documented `aresample=matrix_encoding=dplii` option) uses `a=sqrt(3)/2=0.8660`,
`b=1/sqrt(2)=0.7071` for its 5.1-source DPLII case -- close to the other source, not
identical, both self-consistent, both real and checkable. Either pair is a reasonable
starting point; the exact choice will not be the thing that makes this sound wrong or right.

**The phase network is the actual hard part, and there is no public reference to copy.**
Reading FFmpeg's `rematrix.c` end to end: it applies only static gain coefficients to build
its "DPLII" downmix. There is no Hilbert transform, no all-pass network, no phase shift
anywhere in that file -- and its own source carries the comment `// FIXME implement dolby
surround` directly above the whole downmix section. FFmpeg's matrix-encoding option is a
plausible-sounding gain mix for casual playback, not a decodable Dolby Surround/Pro Logic
signal; a real hardware Pro Logic decoder relies on the 90-degree phase relationship between
the direct and surround content to steer output to the rear speakers, and FFmpeg's own
"reference" simply does not produce that relationship. Dolby's actual filter design is
licensed/patented and was not found published anywhere freely available in this search.

**What this means for implementation:** do not go looking for "the" correct phase-network
coefficients; they are not published. Design a competent, generic wideband 90-degree
phase-shift network (a linear-phase Hilbert FIR, tap count and window chosen for flat phase
response across the audible band, which is a well-understood, patent-free DSP problem on
its own) rather than trying to reverse-engineer Dolby's exact one, and then let round-trip
verification (8.5) be the actual judge of whether it worked -- there is no coefficient table
to check the output against instead. This raises the importance of 8.5's decoder-based test:
with the gain matrix converged and low-risk, the phase network is now the one part of this
plan that is genuinely unverified until it is built and decoded back.

### 8.3 Entry point, cost, latency

Plug in inside `do_samples`, at the point `RVB[]` is still separate from `SSumLR[]` --
today that is where `do_samples` currently just adds them; a `SoundSurround` build would
instead run the encoder on the two buffers and replace the addition with its result. A new
module (`src/plugins/dfsound/dpl2.c`, not made yet, following the shape of `resample.c`/`ratectl.c`: one file, a reset
function, a per-block process function) keeps it isolated and easy to bypass. Cost is a
Hilbert FIR run at 44.1 kHz per channel: "a few dozen to a few hundred taps" was the earlier
estimate and is still the right order of magnitude, comparable to the reverb's own cost,
itself well inside the sound system's measured sub-1%-of-a-frame budget (section 5's
numbers). Once a tap count is chosen from 8.2, compute its actual group delay
(`taps / (2 * 44100)` seconds for a linear-phase FIR) and check it against the output
latency already spent (SDL ~125 ms, DSP ~130 ms, section 4) -- a few dozen taps is a
fraction of a millisecond and is not a concern; a few hundred approaches one, still small,
but the number should be written down once it is chosen, not assumed.

### 8.4 Setting and wiring

Follow the `SoundReverb` setting added 2026-09-21 as the literal template -- same shape of
change in the same places: `src/wii/wiiSXconfig.h` (extern char + enum),
`src/wii/GamecubeMain.cpp` (declare, variable, `OPTIONS[]` row, default in `loadSettings()`),
the apply call in `src/core/spu.c` (as `setSpuReverb`), and a row in `SOUND_ROWS` of
`src/ui/menu/pages/OptionsPages.h` (the Advanced Sound page). `SoundSurround`, 0/1,
default **off** -- this is a new creative decision about a stereo-only source, not a bug
fix, and should never surprise someone who has not opted in. Optionally, a second setting
or a plain code path can make it follow the Wii's own `CONF_GetSoundMode()` when the user
has selected Surround system-wide, but that is a policy layer on top of 8.1-8.3, not a
prerequisite -- ship the manual setting first.

### 8.5 Verification, staged like everything else in this project

1. **Round-trip via Dolphin's own decoder, no new tooling.** Dolphin already ships a DPL2
   decoder for exactly this class of game (noted in the original draft of this section);
   enabling it on a dump of the encoded output and listening for front/rear separation on a
   scene with strong SPU reverb is a real correctness check with zero new code, and should
   be the first gate before anything fancier.
2. **A numpy decoder against the dump**, if 1 is not precise enough: decode `Lt`/`Rt` back
   toward `L`/`R`/`Ls`/`Rs` with the inverse of the matrix from 8.2 and confirm the
   recovered signal correlates with what was fed into the encoder (the same "align and
   measure" discipline as section 0, fact 9, and `scripts/wav_compare.py`; the `align.py`
   an earlier draft named is not in the repository).
3. **Real hardware, the final and only gate that matters.** Nothing in 8.1-8.5 can be
   confirmed as actually *sounding* like surround without a real AVR or Pro Logic decoder
   wired through the real HDMI mod on real hardware. The sound system itself has run on real
   Wiis since at least 2026-10 (bench Wii runs such as 814e989a's); what no run has checked on
   hardware is listed in section 9.

### 8.6 What stays out of scope

Discrete 5.1/7.1 PCM, LPCM multichannel, Dolby Digital or DTS bitstreams: none of these are
possible over the console's own AI output regardless of the HDMI mod (8.0), so none belong
on this plan. Cheaper, unrelated audio-shape options that were folded into this section
before (honouring `CONF_SOUND_MONO` with a downmix, a channel-swap setting, a host volume)
are real but orthogonal ideas; they now live in section 9's SPU-feature list instead, so
this section stays about surround specifically.

## 9. Expansion ideas, with entry points

Status of the 19 ideas in sections 9 to 9.3 (the XA filter, named in 9 and 9.3, counted
once), checked 2026-12-06: 3 done, 3 partly, 13 open, 0 dropped. Still open: the rate controller's steady state, lower latency, DPL2 surround, SPU
master volume, DSP output volume, mono output, channel swap, the Wii's sound-mode setting,
finer reverb routing, paired singles in the mixer, driving the AX ucode, the CLUT table in
the locked cache, and dithered final quantization.

| Idea | Where | Notes | Status |
|---|---|---|---|
| Measure the rate controller's steady state | the `rate:` line (debug and probe builds), a debug scene with headroom (BIOS shell), or a bench Wii run | the one open measurement in section 5 | **[open]**: no recorded measurement in git or Docs |
| Boot-phase chop | ratectl.c / sdl.c prefill | re-arm the start threshold after a dry spell, or a larger limiter debt while the queue is empty | **[partly: the limiter debt is 125 ms by default (814e989a); the start threshold is still armed only at driver init (`dfsound/sdl.c` ~line 231, `dfsound/cube.c` ~line 160); no run has measured the chop since]** |
| Hardware-accurate XA FIR | `FeedXA` | 7-phase zigzag tables (DuckStation `cdrom.cpp`); replaces `sinc` stepping; cheap | **[done 720a264c]** (`SoundXaResampler`; 8643dfd3) |
| DPL2 surround | section 8 | full staged plan written there | **[open]**: nothing built |
| Lower latency | SDL target 125 ms, DSP ~120 ms, limiter debt 125 ms | move all three together | **[partly, try/audio-latency 2026-12-14, with try/card-stall and try/log-writer]**: occupancy to the frame from the time base; the depth is a setting, `SoundLatency` (Low ~50 ms, Normal ~75 ms, High ~125 ms = DSP 5 buffers); `LimiterDebt` Auto follows it. The default stays High: in same-boot bench Wii pairs Normal had heard gaps High did not (Spyro 3 vblank 880, Spyro 2 idle vblank 3899: 120 ms dry against 48 ms) and more dry time in all 4 pairs. Stalls longer than the queue (boot, loads) still underrun, as before (numbers: the branch's commit messages) |
| Real hardware | everything above | the AI clock's real ppm and the rate controller's behaviour on a Wii are unknown | **[partly: WiiStation and its sound run on real Wiis; no recorded hardware measurement of the AI clock or of the `rate:` line]** |

**Done:** Reverb on/off (`SoundReverb`, `spu_config.iUseReverb`, Advanced Sound page) --
added 2026-09-21 (05b1372d) as the template for the candidates below; A/B tool for the
surround work in section 8.

### 9.1 Further Advanced Sound page candidates -- planned, not implemented

Each row below is scoped and has a real entry point; none is coded yet. **[open: all six,
checked 2026-12-06: the `iVolume` multiply is still commented out (`dfsound/dfspu.c` ~line
1064), nothing set `aesndAttenuation` or `iDisStereo` (the latter is the mono latch since 2026-12-13) (`dfsound/cube.c` ~lines 42-43), and
no source file calls `CONF_GetSoundMode()`.]** "Effort" is sized against the `SoundReverb`
change (the template) as the baseline unit.

| Candidate | Entry point | What it needs | Effort / risk |
|---|---|---|---|
| **SPU master volume** | `dfsound/dfspu.c` `do_samples_finish`, the *already-written but commented-out* `vol_l/vol_r *= spu_config.iVolume >> 10` multiply | uncomment it, wire `spu_config.iVolume` from a new setting (guard 0 -> silence vs "off" being a real choice), pick step values (e.g. 100/75/50/25 %) | small; this is the more "correct" single volume knob since it sits before the CPU/DSP driver split and affects both paths identically -- prefer this over a DSP-only knob below unless the two are deliberately meant to stack |
| **DSP output volume** | `dfsound/cube.c` `aesnd_set_volume()`, reads the already-declared but never-set `aesndAttenuation` | wire a setting to it; `AESND_SetVoiceVolume` takes it directly | small, but DSP-path only -- the SDL path has no equivalent per-output volume at all, so this alone gives asymmetric behaviour between the two `SoundDriver` choices; note this in the setting's description if implemented instead of (or alongside) SPU master volume above |
| **Mono output** (done 2026-12-13: setting `SoundOutput`, section 4.3) | `dfsound/cube.c`'s existing `iDisStereo` flag, or better, a new downmix in `do_samples_finish`/the feed | **do not just flip `iDisStereo`** -- with the driver still fed interleaved stereo bytes and the voice format set to mono, AESND reads two frames as one: half speed, an octave down, L/R alternating (no code comment at the flag warns of this; section 4.3 does). A real mono option downmixes `(L+R)/2` before the driver, in one shared place so both `SoundDriver` paths agree. As done: `dfsound/downmix.h` downmixes in both drivers' feed, and `iDisStereo` stays as the mono latch (`out.c` `SetupSound` sets it from `SoundOutput` before the driver opens; `cube.c` then sets the voice to `VOICE_MONO16` and feeds one sample per frame) | medium; this project has twice shipped an interleave bug that sounded like this exact failure mode (case studies 7 and 9) -- budget for careful audio-dump verification, not just a build that compiles |
| **Channel swap** | same entry point as mono downmix | exchange L/R per frame; trivial once the downmix's shared entry point exists | small, but low value on its own -- bundle with the mono work above rather than as a separate change |
| **Honour the Wii's Mono/Stereo/Surround system setting** | `SetupSound()` or driver init, reading `CONF_GetSoundMode()` (never called today) | a policy layer that auto-selects the mono downmix (above) or the DPL2 surround setting (section 8) from the console's own setting instead of a WiiStation-specific one | small once its two targets exist; not useful before them |
| **Finer reverb routing** | same `spu_config.iUseReverb` gate in `do_samples`, once the plain on/off row above has shipped and proven useful | a 3/4-way row (Off / XA+CDDA only / Voices only / Both) instead of one bit, using the `CTRL_CDREVERB` bit already read in `xa.c` `MixCD` and the per-voice reverb-enable bits already read in `mix_chan_rvb` | small follow-up; only worth it if plain on/off turns out too coarse for whatever the reverb toggle is being used to test |

**Not candidates, and why:** `idiablofix` (`spu_config.idiablofix`) is set once at init and
never read anywhere else in `dfsound/` -- it is not a working feature to expose, it is a
placeholder for a per-game fix nothing implements. `iUseThread` is explicitly a no-op on
Wii's single core per its own comment in `DF_SPUinit()` (`dfsound/dfspu.c` ~line 1471) --
exposing it would add a setting that does nothing, the class of bug a 2026-09 commit ("two
settings that did not work") fixed.

### 9.2 Hardware acceleration candidates -- researched 2026-09-21

**[open: all three ideas below. The mixer is still fixed-point, nothing drives AX, and the
locked cache has two regions, `spu-gauss` (the SPU's Gaussian table, 2 KB) and `tex-tile`
(OpenGX's tiling output), both off by default (`src/wii/lc.c` ~line 39, 805659f4); neither
is the CLUT table proposed below.]**

**Paired-single FPU in the mixer/resampler.** `src/core/xaDecode.S` (`psDecodeBlock16`) already
proves the pattern works in this codebase: it decodes ADPCM using paired-single registers,
quantized loads/stores (`psq_l`/`psq_stux`) to move two samples per instruction, and
`fmadds` for the (inherently sequential, so not itself 2-wide) recursive filter. Two real
spots elsewhere in the mixer are actual 2-wide opportunities, not just memory-access
tricks, because they process a genuine L/R *pair* per iteration already:
- `dfsound/dfspu.c` `mix_chan`/`mix_chan_rvb` (~line 749): `l = sval*lv>>14; r =
  sval*rv>>14` -- one sample, two volumes, two accumulators. A paired multiply
  (`sval` broadcast to both lanes) times a paired `(lv, rv)` register, added into a paired
  accumulator, replaces two scalar multiplies and two scalar adds with one of each.
- `dfsound/dfspu.c` `do_samples_finish` (~line 1044): the exact same shape at the very end
  of the mixer, `d*vol_l>>14` then `d*vol_r>>14` per sample, already written as two
  sequential passes over the same `ns`/`ns+1` pair.
- `dfsound/resample.c` `run()`: calls `interp()` once for `hist[k][0]` (L) and again for
  `hist[k][1]` (R) per output sample in Linear/Cubic mode -- `hist[4][2]` already stores L
  and R adjacent in memory, loadable as one paired value; the whole Catmull-Rom Horner
  evaluation in `interp()` can run once on both lanes instead of twice.

All three need the per-voice/per-sample math to move from 32-bit fixed-point (today's
`>>14` shifts, `ssat32_to_16` clamps) to paired-single float for the duration of the
mixing pass, converting back to `s16` only where a quantized store already does that
conversion for free (as `xaDecode.S` does today). That is a real, contained refactor, not
a one-line change, and it changes the arithmetic's rounding behaviour from fixed-point to
float (more precision than the original hardware, not less, but "different from the
current int path" needs the same audio-dump-diff verification this project already uses
for every mixer change, not just a build that compiles).

**Drive Nintendo's own AX ucode instead of writing a new one.** The honest answer to
"how much work is a custom DSP microcode" is: don't write one -- every retail Wii already
has a full-featured one sitting in the DSP's own firmware. AX (used by the large majority
of commercial GameCube/Wii titles, background in delroth.net's "Emulating the Gamecube
audio processing in Dolphin" and Dolphin's own `Core/HW/DSPHLE/UCodes/AXVoice.h`/`AX.cpp`,
~1450 lines of C++ reimplementing its behaviour) already does everything a homemade ucode
would set out to build: per-voice ADPCM/PCM decode and resampling **on the DSP**, volume/
pan/loop control, mixing to left/right/surround plus two auxiliary effect buses (reverb,
chorus, delay), all via a mailbox + parameter-block (PB) protocol, one PB per voice,
driven by a 5 ms command list (`PBADDR`, `PROCESS`, `OUTPUT`, `MIX_AUXA`/`MIX_AUXB`,
`UPLOAD_LRS`). Real payoff for this project specifically: it would move the ADPCM decode
(today's paired-single `xaDecode.S`, already the busiest per-sample code in the whole SPU)
and all 24-voice mixing off Broadway entirely, and Dolphin's DSP HLE already recognises AX
perfectly -- using it sidesteps the entire "Dolphin doesn't know our microcode" class of
problem this project has already hit once (case study 7's DSP silence under default HLE).

It also connects directly to section 8: AX's mixer has a native DPL2 mode
(`AXMixControl::ConvertMixerControl` in `AX.cpp` decodes a `mixer_control` bit for it), so
routing PS1 voices to it would get **real hardware DPL2 encoding for free**, with no
encoder of our own to write or verify. The catch is the same file that proves DPL2 exists
also proves the exact math is not fully known: `AXVoice.h` carries `// TODO: Handle DPL2
on AUXB` in Dolphin's own reimplementation -- even the best available open reference is
admittedly incomplete on this one path, so driving real AX gets correct output on real
hardware without ever telling us how, which is fine for using it and no help at all for
building our own encoder from what it does.

Effort and risk, honestly: large, not small. It means reading and correctly reproducing a
whole real-time, mailbox-driven, DMA'd protocol against a specification that exists only
as another project's C++ reimplementation of the behaviour (not a published spec), driving
real DSP firmware where a malformed PB or command list is a hang on real hardware, not a
recoverable emulator bug -- multi-week scale, not a follow-up to the settings just added.
Worth scoping seriously only if AESND's ceiling (resampling and volume only, no on-DSP
decode or mixing) becomes the actual bottleneck; nothing measured so far says it has.

**Locked cache: the best use is outside audio entirely.** The Locked Cache is repurposed
L1 *data* cache, 16 KB, with its own DMA -- it cannot hold executable code, which rules out
the Lightrec JIT (the single largest CPU consumer in this emulator) regardless of anything
else. The best-fitting candidate actually found by reading the code is in the GPU plugin:
`src/plugins/gpu/gles/gpuTexture.c`'s CLUT expansion ("convert CLUT to 32bits .. and then use
THAT as a lookup table") builds a tiny table (up to 256 entries x 4 bytes = 1 KB for 8bpp, 64
bytes for 4bpp) once per texture and then indexes it in the innermost pixel loop, once or
twice per source byte, for every texel of every texture conversion -- exactly the "small,
hot, reused working set" the locked cache exists for. `src/wii/perf_prof.h`'s
`ogx_conv_ticks` times this expansion (`LoadSubTexturePageSort`) and `gx_tex_loads` counts
OpenGX uploads. (An earlier draft named `gx_convert_us`: that counter times the soft GPU's
framebuffer conversion, not this function.) A second, smaller candidate:
`src/core/decode_xa.c`'s `xa_decode_data()` local `u16
data[4096]` (8 KB) scratch buffer, reused across the 18 groups of every XA sector decoded
-- fits the 16 KB budget with headroom, real code location, but a smaller, already fairly
localized working set next to a recursive filter that is already paired-single accelerated,
so lower expected payoff than the CLUT case.

### 9.3 Going hi-fi: where more precision helps, and where it would hurt (2026-09-21)

Not every "use float instead of int" change is a fidelity win. The real PS1 SPU is itself a
16-bit fixed-point chip with a deliberately coarse, table-driven interpolator, and matching
that low precision *faithfully* is what makes a game sound the way it was authored and
tested to sound. The rule this project should follow: **raise precision only in the stages
that are our own software bookkeeping, not in the stages that model a specific, low-precision
real-hardware algorithm.**

| Stage | What it is today | Raise precision? |
|---|---|---|
| Voice pitch interpolation (`dfsound/gauss_i.h`, `gauss[]`) | a `const short[]` lookup table, `(gauss[i]*hist[i])>>15` -- this **is** the real PS1 hardware's own fixed Gaussian table, reproduced exactly | **No.** Converting this to float would make WiiStation less faithful to how the game actually sounds on a real PS1, not more -- it is not our bookkeeping, it is the chip. |
| ADPCM decode (`src/core/xaDecode.S`) | already paired-single float (`fmadds`, `IK0`/`IK1` filter coefficients) | Already there; this one was never fixed-point to begin with. |
| CD-XA rate conversion, 37.8/18.9 -> 44.1 kHz (`dfsound/xa.c` `FeedXA`) | nearest-sample or 4-tap Gaussian, neither of which is what the real hardware's ADPCM decoder chip actually does | **Yes, but not with "more precision" -- with the *real* algorithm.** Real hardware uses a 7-phase, 29-tap "zigzag" FIR (SOUND_SYSTEM.md section 6); DuckStation's `ResampleXAADPCM` and Mednafen's `CDADPCMImpulse` both publish its coefficients, already fetched into this session's research. This is the single best available "more hi-fi" lever in the whole pipeline: unlike the mixer question below, going to the real hardware filter is *both* more accurate to the source *and* higher fidelity, with no tradeoff and known, checkable coefficients -- do this first. **[done 720a264c for 37.8 kHz (`SoundXaResampler`); 18.9 kHz keeps the legacy step]** |
| Per-voice mixing (`mix_chan`/`mix_chan_rvb`, `dfsound/dfspu.c` ~749) and the final volume pass (`do_samples_finish` ~1044) | 32-bit fixed-point, `>>14` shifts, clamp to 16-bit only at the very end | **Yes.** This is pure software summing that has no equivalent on real PS1 hardware to be faithful to -- the chip never had to combine 24 voices' worth of `>>14` truncations in software. Paired-single float here (section 9.2) genuinely reduces accumulated rounding noise across 24 voices with no authenticity cost, because there is no "real" fixed-point behaviour being modelled at this specific step. **[partly: round-to-nearest at the existing scale shipped as `SoundMixerPrecision` (720a264c, section 12); float accumulation or one deferred shift is not built]** |
| Output resampler, 44.1 -> 48 kHz (`dfsound/resample.c`) | Hold / Linear / Cubic, float already, `SoundResampler` setting | **Yes, and it is the cheapest lever of all: just change the default to `Cubic`.** This conversion does not exist on real PS1 hardware at any precision -- it exists only because the Wii's DAC is fixed at 48 kHz -- so there is nothing to be faithful *to*; only better or worse interpolation of a problem real hardware never had. Cubic is already implemented and measured (section 11) to be indistinguishable from Hold below 16 kHz and meaningfully cleaner above it. A windowed-sinc fourth mode would go further still, at more CPU cost, if Cubic is not enough. **[done 720a264c: Cubic is the default; no windowed-sinc mode]** |
| Final 16-bit quantization (the very last store before a driver's ring) | hard truncation/clamp, one shared point in `do_samples_finish` | Optional, small: adding a tiny triangular dither before the final truncation is a standard mastering technique that removes correlated quantization distortion on quiet passages. Marginal on this content, cheap to add once, worth doing last, not first. **[open]** |

**In priority order for "as hi-fi as possible":** the XA hardware-accurate FIR first (real
algorithm, real coefficients, no tradeoff); the output resampler's default to Cubic second
(already built, one settings-default change); the mixer's float accumulation third (real
win, but the larger refactor from section 9.2, and it needs the same audio-dump-diff
verification as any other mixer change); dithered final quantization last, if at all. Do
not touch the voice Gaussian interpolator for this goal -- that would trade authenticity for
an illusion of "more precision" the original hardware never had either. Status: the first
two are done (720a264c), the mixer step is partly done, the dither is open (see the table).

## 10. Branch and merge state (2026-09-20)

Merged into `main` in this order, all sound work included:
1. `claude/goofy-panini-190a17` (ce10881): XA gap diagnosis, `SoundTempo` setting, frame-granular
   SDL ring, FeedXA flush fix, `xa:/xamix:/out:` probes, `atrace.log`, `atrace_summary.py`.
2. `claude/nice-yalow-4502c4` (defb702, fast-forward): `ratectl.c` rate control, limiter debt
   and pacing, `wsx.sh`/`run_summary.py`/`patch_text.py`, Sync menu trio, `SoundTempo` default 0.
3. `claude/priceless-aryabhata-18ef84` (1ec9fd3): right-channel skew explained, `wav_compare.py`
   skew check, case study 9 (renumbered from 8 at merge), `.gitignore` for this file.
4. `wip/sound-resampler` (954be31): the main checkout's uncommitted resampler work, committed
   as found: `resample.c/h` (Hold/Linear/Cubic), `hold_in_hw`, Advanced Sound page,
   `SoundResampler`, `Interpolation` default 2, `wav_spectrum.py`. Integrated by moving the
   rate nudge into `resample_set_ppm` (SDL callback is a plain copy; DSP keeps the voice
   frequency nudge in Hold mode only) and placing the Advanced button beside the Sync trio.

Not merged: `try/phase-2-on-main` (Lightrec sync, 0.994x, needs real-Wii runs) and
`try/phase-4-on-main` (OpenGX evict-one, no speed change in Dolphin); both are speed trials
outside the sound system with verdicts that say "decide on hardware".

The `.gitignore` entry for this file is gone: the file is tracked since 2026-12-06, as the
sound system's reference. The source moved to `src/` on 2026-11-29 (Docs/reference/SOURCE_LAYOUT.md);
the commit hashes above are from before the move, and `git log --follow` finds the files.

## 11. Post-merge verification

### 11.1 Runs m1-m5 after the merge (main 435bc21, 2026-09-20 evening, Spyro speech, 160 s, beside a Wii64 Dolphin on a 32-core host)

| run | DOL | path | resampler | zero runs / total ms | where | skew (R==L at -1/0/+1) |
|---|---|---|---|---|---|---|
| m1 | release | CPU (SDL) | Hold | 13 / 199 | boot 10 s, title 20 s, level load 60 s; none in speech | 0.05 / 0.52 / 0.05 |
| m2 | release | DSP (AESND, LLE) | Hold | 4 / 203 | same | 0.05 / 0.51 / 0.05 |
| m3 | release | CPU | Cubic | 14 / 201 | same | 0.00 / 0.51 / 0.00 |
| m4 | release | DSP | Cubic | 4 / 132 | same | 0.00 / 0.51 / 0.00 |
| m5 | debug (probes) | CPU | Hold | 2355 / 37228 | everywhere: core at 0.50x wall (min 0.22, max 0.86) | - |

m5 probes: `xa sectors=483 trunc=0 fill 0..60`, XA timeline gaps 0, holds 4, `spu pulls=0`,
`out dry=1223366`, `rate ppm med -4492 [-4878..-3050] sat 0`, `limit debt_max=1250 drops=1742`.
Reference before the merge (rate-control branch alone): release CPU 14 / 209, DSP 4 / 203,
debug 0.51x with `out dry` ~1.17 M and XA gaps 0. The merged tree reproduces them; the
resampler stage carrying the rate nudge changes nothing in the silence structure on either
path. Spectrum m1 vs m3 (`wav_spectrum.py`): 0-16 kHz identical, 16-20 kHz -1.4 dB,
20-24 kHz -12 dB and -15.8 dB in the two top bands: the hold images are what Cubic removes.
Not verified: the Audio tab's Advanced button label fit (95 px), and anything on real hardware.
**[dropped: the label check. The Audio tab was rebuilt on the menu engine; Advanced is now a
row of its own (`src/ui/menu/pages/SettingsPages.h` ~line 199). Real hardware: see section 9.]**

## 12. Hi-fi settings implemented 2026-09-21

Added, following the exact pattern `SoundReverb` established: `SoundMixerPrecision`
(round instead of truncate at every `>>14` scale-down in `mix_chan`/`mix_chan_rvb`/
`do_samples_finish`, no change to any value's scale, so nothing downstream needed to
change), `SoundXaResampler` (the real hardware 7-phase/29-tap zigzag FIR for 37800 Hz
XA streams, `dfsound/xa.c` `FeedXA_zigzag`, coefficients from DuckStation's
`ResampleXAADPCM`, fetched and diffed twice against the live source to be sure of every
digit), and `SoundResampler`'s default flipped from Hold to Cubic. Both new settings
default to Hi-Fi; two Advanced Sound rows added (the page has 4 rows today, `SOUND_ROWS` in
`src/ui/menu/pages/OptionsPages.h`).

One correctness note found while implementing, not while planning: `spu.SSumLR` is
written not only by the voice mixer but also by `xa.c`'s own `MixCD` (CD-XA/CDDA) and
read back by `reverb.c`'s `REVERBDo` at an established scale. The original plan (defer
the whole `>>14` to one combined shift at the end, section 9.3) would have had to touch
all three files' shared scale contract to stay correct -- a materially larger, riskier
change than first estimated. What shipped instead, round-to-nearest at the *existing*
scale, gets the real precision win (halves the average quantisation error at each shift)
with zero scale change anywhere, so `MixCD`/`REVERBDo` needed no changes at all. The
larger deferred-shift version is still real and still available as later, riskier work
if this one measures as insufficient; it was not the version shipped today.

Verified (release DOL, Spyro speech scene, three separate 150-160 s Dolphin runs, beside
another project's Dolphin on its own profile): all three settings at their new defaults
together (`run_hifi/default_new`) played 148.7 s clean, `peak -0.1 dBFS`, `clipped 0`,
`R==L` at shift 0 only (no skew); all three forced to legacy (`run_hifi/legacy`) played
148.0 s equally clean. Isolating just `SoundXaResampler=1` against the same legacy
baseline (`run_hifi/xa_isolated`, `SoundResampler`/`SoundMixerPrecision` held at legacy
in both) found the whole-file spectrum shifted (+3.2 dB at 16-20 kHz, +2.5 dB at
20-24 kHz), but windowing the comparison onto the actual speech scene specifically
(60-66 s and 80-90 s) found that difference disappears (+0.0 to +0.8 dB across every
band) -- the whole-file number was almost certainly two separately-booted, unaligned
runs differing at some other moment by simple timing jitter, not the filter, matching
this project's own standing rule that correlation between two separate runs proves
nothing. Honest reading: no crash, no clipping, no skew, no regression in any of the
three runs, but no clean measured proof of an audible improvement from the XA filter on
this specific (voice-dominated, below the frequencies the two filters actually differ on)
content either -- the case for it stays on the coefficients being the real, verified
hardware algorithm, not on a spectral win demonstrated here. Cubic's own spectral win
(-12 to -16 dB above 16 kHz) was already established earlier in section 11 with a
cleaner, non-XA-dependent test signal and still stands.
