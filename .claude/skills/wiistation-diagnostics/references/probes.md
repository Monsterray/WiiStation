# Debug-build probes

Everything here is compiled only with `-DPERF_PROF` (Makefile_Wii debug target and the
`libOpengx_prof.a` archive). In the release build `PERF_INC()` and friends are no-ops and
the timers are inline zero, so probes cost nothing on hardware. Source: `src/wii/perf_prof.c`
and `.h`; the GX plugin's hooks are in `src/plugins/gpu/gles/gpuPlugin.c`, `gpuPrim.c`, `gpuVramReadback.inc`
and `deps/opengx/gc_gl.c`.

## perf.log (sd:/wiistation/perf.log, read it with scripts/sdimage_read.py)

Truncated once per boot by `perf_reset()` (called from `go()` for games and from
`Func_ExecuteBios()` for the BIOS). A report block is appended every 1800 presents and at the
scheduled `dump` vblank. Lines and what they mean:

| Line | Meaning |
|---|---|
| `--- perf frames=N ---` | presents so far (flipEGL count) |
| `fixes: dwActFixes=.. cdrom=..` | active per-game hack bits (database.c) and the disc id |
| `cpu:`, `wall:`, `inside:`, `slicecost:`, `slice:` | CPU core timing; `wall: vblanks=` is the emulated vblank count. `inside: spu_us` is the whole audio mixer per report, and `out_us` the part of it spent in the 44100→48000 output conversion (`src/plugins/dfsound/resample.c`; zero on the DSP path in Hold mode, where the microcode converts) |
| `irq: cdr=.. gpudma=.. rcnt=..` | interrupt histogram; only non-zero sources are printed — a missing `sio=` means the SIO never interrupted (no pad traffic) |
| `ram:` | MEM1/MEM2 usage, `heap_ok`, `null_read` |
| `gpu: tex_hit/miss/resets/loads` | texture cache activity |
| `cdpf: hit miss reads` | the CD read-ahead thread (`CdPrefetch`): sectors served from its ring, sectors it did not have, sectors it fetched. With the setting off all three stay 0 |
| `texk: conv_us conv texels tile_us tile mdec_us mdec` | CPU kernels sized as locked-cache candidates: the CLUT expansion (`LoadSubTexturePageSort`, with texel count), opengx's RGB5A3 tiling pass (`glTexSubImage2D`), and the MDEC decode per DMA (`psxDma1`) |
| `ogx: gc sub_new sub_hit skip unaligned oob` | opengx sub-texture uploads and skips |
| `ogxskip`, `ogxupl` | why uploads were skipped / semi vs opaque uploads, `mismatch` must be 0. `ogxskip: mask2=` opaque textured draws that took both STP passes and `zcap=` Z8 copies beside EFB snapshots, both with `GxMask` 0 only (Docs/reference/STP_BIT15.md); with GxMask 0 the `op_*` counters stay 0 (a one-class texture skips a pass by design) |
| `ogxoff: prims tex off_roi fills fills_off va va_roi` | primitives whose destination misses both display buffers (render-to-texture), fills, VRAM-area invalidations; `ogxva:` the first rects |
| `efbloss: upl_calls upl_done \| pres: total clear inflight_skip` | the two ways already-drawn EFB content can go away again: `UploadScreen` calls (the PSX VRAM rect blitted over the EFB, which has no GX-drawn primitives in it) and those that reached the EFB; then presents, presents that cleared the EFB (`GX_CopyDisp(.., GX_TRUE)`, armed only by a GP0 02 fill covering the next screen) and presents refused because a copy was still in flight. Crash 3's title reads `upl_calls=0 ... total=1215 clear=2 inflight_skip=0`: the EFB is never re-uploaded, essentially never cleared, and no present is dropped |
| `uplret: dis skip rgb24 px1 il_early` | UploadScreen's early returns (display off, frame skip, 24-bit not ready, 1-pixel) and `il_early`: pending interlaced uploads done before a GX primitive over them (gpuPlugin.c EfbBeforeGxCommand; FF8 591, FF7 253 a 2400-vblank opening, 0 in Spyro/CTR/Gex 3/Tobal 2) |
| `ogxeq: n mism hole` | texel-equivalence detector: GX texel at the UV centroid vs PSX texel from VRAM; `mism=0` means the CPU side (converter, cache, placement) is right |
| `ogxud: gt nv mode page clut tex semi texel uv1024` | ring of draws that sampled a uniform texture (mode 2 = 15-bit direct, `texel=0000` = black) |
| `offsoft: prims rejected` | off-screen primitives handed to the software rasterizer; rejected = off-screen but wholly outside the drawing area (draws nothing; left to GX) |
| `pad: startpoll update ai_calls` | SSS pad plugin start-polls, state refreshes, scripted-input mask calls |
| `sio: write8 start ctrl16 read8 irq padtype0` | SIO data writes, pad-select starts that reached the plugin, control writes, reads, SIO interrupts, and `padType[0]` as the SIO sees it |
| `ai_ev: vblank mask` | every change of the scripted button mask |
| `ptrace:` + `pt:` (older builds) | trace episode, now in ptrace.log |
| `xa: sectors starts fed trunc fill_min fill_max freq stereo dt_min dt_max filtered` | CD-XA sectors queued into the SPU (`FeedXA`), stream starts, 44.1 kHz samples written, feeds cut short by a full ring, ring fill at feed time, the stream's format, PSX cycles between sectors (37.8 kHz stereo at 2x = 1806336), sectors dropped by the file/channel filter |
| `rate: ppm i min max occ_min occ_max occ_avg updates sat changes prefill \| limit: debt_max debt_drops` | output-stage rate control (`src/plugins/dfsound/ratectl.c`): the playback-rate nudge now applied (ppm; + = faster), its integral term's share, the extremes it reached (must stay within +-5000), the driver's queue occupancy in 44.1 kHz frames at each update (min, max, mean; the targets are 5512 for SDL and 5760 for the DSP path), controller updates, updates whose demand exceeded the cap, AESND voice-frequency writes, output frames of silence played before the queue first reached its target; frame limiter: the largest schedule debt carried (100 us ticks, bound 1250) and stalls longer than the bound |
| `xamix: mix hold gaps gap_calls gap_samples \| spu: ns pulls busy desync aev \| out: dry drop` | `MixCD` calls that consumed XA, calls that repeated the last sample (ring empty), silence episodes and their length in calls/samples while a stream was active; mixer samples produced, tempo pull-backs (`SoundTempo`), calls that found the output driver busy, `do_samples` clock resets, audio-timeline records; output frames the driver had no data for (SDL zero-fills, AESND repeats its last buffer) and feeds dropped because the driver was full |
| `adrop: n lost max_ms min_ms \| vbl:ms:g\|h ...` | session event ring (below): audio dropouts of `min_ms` (20) or more since the last report, the first 16 listed (`lost` = the rest; `n` and `max_ms` count all). `h` = the output driver ran dry (the emulation fell behind; `vbl` = when it began, `out_dry_vbl` set in cube.c/sdl.c), `g` = the XA ring ran empty (`vbl` = about when it began). Host dropouts count with or without an XA stream, unlike `silence:` |
| `cdslow: n lost max_ms min_ms \| vbl:sector:ms ...` | session event ring: CD image reads (`perf_cd_done`, data, CDDA and subchannel) of `PERF_CDSLOW_MS` (20) ms or more since the last report, with the sector |

**Session events** (every debug build, 2026-12-17; `perf_event()` in perf_prof.c): one line each, `NAME: vbl=N ...`,
written when it happens (a few a minute at most, through `perf_log_open`, so the play build's queue). `vbl` (and the
rings' vblanks) = `perf_vblank_now()`, the 1-based record in the session's vtl file (play build) or in the game's
`vtl_NN.bin` (other builds): `vtl_view.py FILE --around N` shows that moment.

| Line | Meaning |
|---|---|
| `ctl: vbl why=start\|change ports=P1,P2 gc=MASK s1=G1 ...` | the controllers: at a stretch's first vblank and at every change (polled every 32 vblanks). `ports` = `padType[]` (0 none, 1 GameCube, 2 Wii, 3 USB, 4 multitap, 5 Co-Op); `gc` = the GameCube pads answering, a bit each; `sN` = seat N in use (s1/s2 the ports, s3..s10 multitap slots) as the driver's letter (G GameCube, W Wii Remote, N Nunchuk, C Classic, D GamePad, H USB) and number, `!` = not answering |
| `mcd: vbl to card1 card2 files fails file_ms` | a burst of memory card writes, `vbl` to `to`: the guest's 128-byte sector writes per card (sio.c) and the card files written (`SaveMcd`: the HLE BIOS at once, the menu's auto save), failed, and their total ms. Closed after 60 quiet vblanks, at the next game start or at the session's end |
| `sstate: vbl save\|load ok ms file` | a save state saved or loaded (misc.c `SaveStateFile`/`LoadStateFile`), with the loading box's time |
| `disc: vbl swap ok id disc=N/OF file` | a disc swap (`loadISOSwapDisc`, the menu's Swap CD and the disc prompt, `discswap` in a script): ok=1 with the new disc's id and, for a multi-disc PBP, its disc number of how many (else 1/1); ok=0 = the image did not open, the old disc stays (`id` is the old one's, no `disc=`) |

Typical readings: a game polls the pad ~2x per vblank (`start` ≈ 2×vblanks); `padtype0=0`
means no pad will ever be seen; `ogxeq mism=0` with wrong pictures means the fault is after
the draw (GX state, Dolphin); `offsoft prims` > 0 means the title renders off-screen.

## The play build (PROBES=play, 2026-10-19): logs from someone else's play

`wsx.sh build debug play` makes `WiiSXRX_play.dol`: the light probes without vsig, no debug text
on screen (`-UDISP_DEBUG -USHOW_DEBUG`; the FPS line only with FPS on, the release one), and
every log in `sd:/wiistation/debuglogs/` (src/wii/play_log.c, player guide Docs/guide/DEBUG_PLAY.md):
`play_<boot>.log`, one per boot since 2026-12-17 (`<boot>` = `20261217-101500`, the boot's clock; `boot000001`,
`boot000002` ... when the Wii's clock reads before 2020; per session: start/end lines, `settings:`, `play: go ... set:`
with every numeric setting, `play: menu`, the usual perf blocks, `fatal:`, `crash:` = HBC's crash block copied at
the next boot), `vtl_<session>.bin` (the vtl streamed for the whole session, header count 0 =
to the end of the file; a zero record = back from the menu) and `hb_<boot>.log` (that boot's heartbeat).
Capped: play 8 MB a file (then `play_<boot>_2.log`, `_3` ...) and 24 MB in all, hb 2 MB a file and 6 MB in all
(at boot and at each new part the oldest files go, never the one being written), vtl 16 MB a session and 32 MB
in all. An older play build's `play.log`, `play_old.log`, `hb.log`, `hb_old.log` are left alone and read first.
A lab run's `WANT debuglogs/hb.log` gets this boot's `hb_<boot>.log` (`play_lab_file`, lab_net.c).
The emulator thread never writes the card: `perf_log_open()`/`perf_log_close()` (perf_prof.h;
every perf.log writer goes through them, the plain file in other builds) fill a RAM queue
that the log writer thread appends every 10 s (hb_<boot>.log: the heartbeat itself, every 2 s). A play run in Dolphin brings the folder back as
`.runs/NAME/debuglogs/`; `chain_table.py` reads the newest boot's `play_<boot>.log` and `scripts/play_logs.py FOLDER`
gives one block per session. Since 2026-12-17 the preset also has `PERF_PROF_PMC=1 PERF_PROF_GPUTIL=1` (PmcSet
defaults to 1 "stall" there: cycles, instructions, L1 load-miss cycles, mispredicts; read every vblank, a `pmc:` and a
`gputil:` line per report) and the session events above (`adrop:`, `cdslow:`, `ctl:`, `mcd:`, `sstate:`, `disc:`):
counters and 16-entry rings only, text through the queue. `play_logs.py` collects them per session (dropouts, slow
reads, events at their time played) with the IPC/load-miss/mispredict and GP verdict headline. The per-sector vsig
hash in `ISOreadTrack` is compiled only with `PERF_PROF_VSIG`. Not in it: ptrace, vramio, atrace, padtrace, tty, the vblank-6000
VRAM dump. Cost in Dolphin (play_cost.txt, frame limit off, emulated Wii time, 2026-10-19): +1.7% Spyro,
+1.9% Crash Bash, +6.7% MMV3 (FMV) against release; the `light` build +12/+14/+16%. On the bench Wii the probes cost
far more than Dolphin shows (2026-12-13, Docs/testing/PROBE_COST.md): speed +8.2%, light +8.7%, deep +49.7% (after try/vsig-fast; before it light +61%, all +71%, gate +242%)
flat out against release; vsig alone +21 load points. A run of one build repeats to the
second, so 1 s steps over 14400 vblanks resolve it.

## 240p, the XFB, and the pad protocol (perf.log lines, 2026-09-23)

- `tvmode:` / `tvlog:` -- switchToTVMode() calls: the last one's size, the GP1 07 range and height it came from, and the first 8 calls with their vblank.
- `vireg: cur= front= | 32 x u16` (2026-10-19) -- the framebuffer the VI scans now (physical), `xfb[2]` (what the `xfb` dump reads), and VI registers 0xCC002000-0x3E. Two runs that differ only in GX settings must match except the beam position (registers 0x2C/0x2E, the 23rd/24th values); then a right `xfb` picture is what the TV shows.
- `dump <vblank>` also writes the front XFB (`xfb.bin`, or `xfb_gNN[_dNN].bin` like the VRAM dump) (header w,h + YUYV); `python scripts/xfb2png.py xfb.bin out.png`. Run with `--env XFB_RAM=1`: Dolphin's default XFB cache never writes copies to memory, and its frame dumps and XFB dumps can both miss a wrong display copy. This is what found the 240p four-copies bug.
- `padproto:` -- port 1's controller commands by type (0x42 poll, 0x43 config, 0x44 mode, 0x4D rumble map, ...) and the first 0x42 reply sent while a button was held (ID and bytes). A digital pad replies `id=41 len=4`, an analog one `id=73 len=8`.
- A scheduled `dump`/`trace` fires only at a present after that vblank: a game that is loading (Spyro presents once in its first 300 vblanks) needs a later vblank.

## VRAM transfers, whole run (sd:/wiistation/vramio.log) -- look here before tracing

`perf_vram_event()` (perf_prof.c) logs every transfer of 32x32 or more for the whole run,
one line per distinct event, repeats merged (`first-last xN`, and two alternating events --
a double-buffered game -- fold too), 2048 lines max. `dolphin_run.sh` extracts it to
`.runs/NAME/vramio.log`; its two header lines explain the fields. Kinds: `C0` CPU read,
`A0` image load, `80` move (a,b = source), and the EFB sync (src/plugins/gpu/gles/efbSync.inc,
Docs/reference/EFB_SYNC.md): `C1` a = tiles GX drew in the rect, b = tiles no snapshot could fill;
`C2` a = % of the rect written, b = 1 if the live EFB was copied; `C4` per present, a =
snapshots on, b = a read has missed. `F1` per vblank and `F5` per GP1 05 (any size):
display x,y, draw offset in the wxh field, a = `iDrawnSomething`, b = why it presented
(F1: 1 full-screen upload, 2 pending, 4 presented, 8 drawing the displayed buffer; F5: 1
presented). A run of F5 lines with a = 0 is a flip that showed nothing new (Ape fades,
before tiles set 0x10); no F1 lines at all = the display is interlaced. `FF` a chained game starts. Works in the default
`light` debug build. It found Ape Escape's pause mechanism (a C0 read of the frame, then an
A0 upload of it every paused frame) in one run, after several trace windows had missed it.

## Primitive trace (sd:/wiistation/ptrace.log)

**Three traps (2026-09-27).** (1) `wsx.sh build debug` defaults to the `light` preset, which
compiles the trace out: build with `wsx.sh build debug all`. (2) An episode is written to the
file only when the NEXT trace fires: schedule a second `trace` line after the one you want.
(3) A stale ptrace.log from an earlier run stays on the card, so check the header's
`vblank=` before believing an episode.

**Measured 2026-10-21 (Spyro 3, Bomberman, Vagrant Story):** (2) is now wrong: the run's end
also flushes, so with `trace A` + `trace B` the file holds B's episode, not A's. Use ONE
`trace` line at the vblank you want. A `trace` arms at the first traced command after that
vblank, and an episode closes after 16 presents, so a still screen (no presents) records
everything until the next present. Once the ring is a quarter full, small opaque primitives
are dropped: add `tracebox x0 y0 x1 y1` (screen coordinates) to keep every primitive in an
area. To trace a moment from a user's movie, copy the movie into a new input file with the
`trace`/`tracebox`/`dump` lines on top (never edit the movie), and map a frame to its vblank
with `vtl_view.load()` (field 5 = presents per vblank; frames = presents + the menu frames
before the game). `C8` entries = off-screen primitives the plugin rasterised in software.

`perf_prim_trace(cmd, flags, abr, color, x0, y0, x1, y1)` appends to a 2600-entry ring;
an episode is 16 presents, armed by `trace <vblank>` lines in autoinput.txt (or the legacy
automatic trigger), flushed to `ptrace.log` (rewritten per episode — the file holds the LAST
episode only; schedule the interesting one last or read between runs).

**Two traps that cost four runs on the Crash 3 starfield.** (1) The automatic trigger is a
large *semi-transparent, untextured* primitive, which is what a fade-out quad looks like; a
scene that has none — an ordinary title screen — never re-arms the trace, so the file keeps
whatever fade came before it, with a header pointing at a vblank hundreds of frames earlier.
Always read the header's `vblank=` before believing an episode is the scene you wanted, and
put an explicit `trace <vblank>` in autoinput.txt for scenes that are visually quiet.
(2) A scene drawing hundreds of small semi-transparent primitives per present (that title:
2370 prims, 478 of them semi, every frame) fills the 2600-entry ring inside five presents,
so the whole-screen primitive at the *end* of each present never reaches the log. Past half
full the ring now keeps only primitives larger than 60000 PSX pixels² whatever their blend.
Header:
`ptrace: armed_at_present=P vblank=V prims/semi/fills per present: a/b/c ...`.
Entry: `pt: +<present> cmd=<hex> <S><T><Q><G> abr=<n> col=<rrggbb> (x0,y0)-(x1,y1)` with
S semi-transparent, T textured, Q quad, G gouraud; abr = blend mode 0..3.

Synthetic commands emitted by the read path and the off-screen path (not GP0 commands):

| cmd | Meaning | Fields |
|---|---|---|
| `c0` | a VRAM→CPU read (GP0 C0) was issued | rect |
| `c1` | readback outcome | flags S=previous-display mapping, T=unknown, none=current; `abr` = capture result + 8 (3 = captured back buffer, 1 = live, -5 = previous with no capture, -6 = unknown mapping); `col` = merged pixel count |
| `c2` | readback state | `col` bits: 1 pendingPresented 2 unused (was overlay contamination, removed 2026-09-27) 4 mixed 8 untracked 16 prevSnap 32 liveSnap 64 mapValid 128 contentValid 256 contentDirty 512 asyncInFlight; x0 map id, y0 previous map id, x1/y1 = FULL tiles in prev/live snapshot |
| `c3` | content the CPU will read | `col` = FNV hash of the rect's first 8 rows in psxVuw, x1 = non-black words, y1 = words hashed |
| `c8` | off-screen primitive rasterized in software | flags T=textured, `col` = GP0 command byte, rect |
| `ea` | a screen re-upload from PSX VRAM was asked for | flags S=`Position`, T=RGB24; `col` = map id; rect = `xrUploadArea` |
| `eb` | that re-upload actually reached the EFB | same fields |
| `f3` `f5` `f8` | GP1 display on/off, display start, display mode (gpuPlugin.c) | `col` = the GP1 word's low 24 bits; f5 x0,y0 = start; f3 x0 = 1 off; **x1 = the scanline counter: 0 in the picture, 240+ in the vblank** |
| `ec` | one entry per present | flags S=cleared the EFB, T=submitted, Q=`uploadedScreen`, G=`needFlipEGL`; `abr` = `iDrawnSomething`; **`col` = the emulated vblank**; rect = previous display position → new one |

EA/EB/EC are numbered above 0xE0 on purpose: `perf_prim_trace` counts anything below that
as a primitive in the per-present `prims/semi/fills` header, and a probe that fires every
present would inflate it.

`scripts/ptrace_summary.py` decodes all of this; read its output, not the raw file.

**Small objects in a busy scene (2026-10-12, Spyro mouths).** `tracebox x0 y0 x1 y1` in the
input script keeps only primitives touching that screen rectangle and lifts the 650/1300 ring
limits, so every primitive there is kept; scheduled `trace` lines switch the automatic fade
trigger off (it used to overwrite the episode you asked for). Extra entries: `c9` = a line given
to OpenGX `offsetline` before its checks; `e6` = GP0 E6 (x0 set mask, y0 check mask, x1
`iUseMask`). `ogxnomask` turns OpenGX mask emulation off for an A/B.

**Comparing two plugins: same vblank is not same frame.** The GPU plugin changes the game's
own timing (at vblank 4301 Soft had shown 2008 presents, OpenGX 1959), so frame N of one run
is not frame N of the other, and even one vblank can hold a different animation step. `xfb
<vblank>` (up to 16 lines; with `--env XFB_RAM=1`) saves the TV picture as xfb_NN.bin
(`xfb2png.py`) for exact-moment pictures; for an artifact, compare whole stretches (contact
sheets of both runs) and ask "does the reference show it too", not pixel pairs.


## Audio timeline (sd:/wiistation/atrace.log)

`perf_audio_event(kind, cycle, a, b, c)` appends to a 3072-record ring that starts at
`atrace <vblank>` in autoinput.txt (without the line: at the first event), fills once and is
written whole from the present path (and again with every perf report). `dolphin_run.sh`
extracts it as `<outdir>/atrace.log`; `scripts/atrace_summary.py` turns it into: emulated-vs-
wall speed between XA sectors, sector intervals in both clocks, ring fill, gap lengths, and
the fraction of mixer calls that found the output driver busy. Records:

| kind | When | a | b | f |
|---|---|---|---|---|
| `F` / `R` | an XA sector was queued (`R` = stream start, ring reset) | ring fill before the feed (samples) | `cycle - cycles_played`, the mixer's lag | bit0 driver busy, bits1-3 `XARepeat`, bit4 this sector ends a gap |
| `H` | `MixCD` started repeating the last sample: ring empty | `ns_to` | `XARepeat` left | |
| `G` | `MixCD` started contributing silence: repeats used up | `ns_to` | `cdClearSamples` | |
| `S` | heartbeat, every 16th `SPU_async` | ring fill | `cycle - cycles_played` after any pull-back | driver busy |

Lines are `ae: <kind> w=<wall_us> c=<psx cycle> a=.. b=.. f=..`. Emulated ms = cycles / 33868.8.
How this settled the Spyro speech gaps is in case-studies.md.

## Broadway performance counters (PERF_PROF_PMC) -- the wrap below is FIXED

`perf_pmc_read()` (`src/wii/perf_prof.c`) reads PMC1..4 once, at report time, over the
whole run. The counters are 32 bits: at 729 MHz a cycle count wraps every ~5.9 s, so on a
Wii any run longer than that reports the total modulo 2^32 -- meaningless, and it will not
look wrong. (Found while porting the probe to Wii64, September 2026; Dolphin's numbers hide
it because a Dolphin run's cycle count is not the Wii's.) The fix Wii64 uses
(`main/perf_prof.c` there): read the four counters at every periodic sample (well under
5.9 s apart) and add `(u32)(now - last)` into 64-bit totals. See the wii-homebrew skill's
"Standards shared by the projects here".

**Fixed 2026-09-22:** `perf_pmc_read()` now runs at every present and sums 32-bit deltas into
64-bit totals (`g_perf.pmc[]`, `pmc_last[]`). Checked under Dolphin: 7.6 billion cycles in
one 10 s game, 728.6 per microsecond. Build it with `PROBES=pmc`.

## GP-bound or not: `gputil:` (PERF_PROF_GPUTIL, presets pmc and deep)

The GP's own counters, read the way the wii-bench fact `gx.gp-metrics.gp-bound-recipe-devwii` says
(`python C:/projects/wii-bench/tools/hwfacts.py get gx.gp-metrics.gp-bound-recipe-devwii`):
`perf_gputil_start()` (`src/wii/perf_prof.c`, at each game's `perf_reset`) writes BP 0x2402C064 and
XF 0x1006 = 0x0C000 into the FIFO, drains it once (one DrawDone per game) and clears the counters
(CP 0x04 = 4, then 0); `perf_gputil_read()` reads CP counters 0-3 at every emulated vblank, each as two
16-bit halves with the high half re-read, and sums 32-bit deltas (the clock counter wraps every 17.7 s).
Not libogc 3's `GX_SetGPMetric`/`GX_ReadGPMetric`/`GX_SetVCacheMetric` (wrong words, per the facts);
never `GX_ReadClksPerVtx` or CP 0x60-0x64 (suspected of freezing LRWii).

One line per perf block, cumulative from the game's start like the rest of the block:

    gputil: util_pm=987 held_pm=412 xf_pm=150 wait_pm=12 wait_us=... clks=... idle=... held=... xfbusy=... ovf=0 verdict=gp-sat

- `util_pm`: 1000 x (1 - rasterizer idle clocks / GP clocks). Below 500 the GP waits for the CPU.
- `held_pm`: clocks the rasterizer was held up by TEV or texture, per mille of GP clocks: high = texture-bound.
- `xf_pm`: the transform unit busy, per mille (does not order GP load, per the facts).
- `wait_pm`: the CPU's GX_DrawDone waits (OpenGX's `gx_drawdone_us` plus the EFB captures' `efb_dd_us`)
  per mille of the wall. WiiStation skips a present while the last one is in flight instead of waiting,
  so a GP-saturated game can show little wait.
- `ovf`: times the FIFO filled and libogc suspended the drawing thread (`GX_GetOverflowCount`).
- `verdict` (advisory; the thresholds are the recipe's midpoints, untested on games): `gp` (util >= 950 and
  wait > 500: GP-bound), `gp-sat` (util >= 950, the CPU does not wait), `cpu` (util < 500), `mid`.
- Dolphin's counters read 0: `util=n/a clks=0 ... verdict=n/a`; `wsx.sh table NAME --detail pmc` shows n/a.

First hardware run (devwii, 2026-12-13, `.runs/gputil_hw1`, chain `gp_util.txt`, pmc build, every game at 0.99-1.00x):
the clock counter advanced 243.0 MHz against the wall in all five games (so the 17.7 s wrap is summed right), and
every game is far from GP-bound at normal speed: util 10.3% Spyro, 2.2% FF7 (opening + field), 12.0% CTR Tiger
Temple, 7.7% Crash 3, 4.5% MediEvil FMV; gpwait 0.1-3.0% of the wall (CTR's EFB captures the most); verdict `cpu`
everywhere. xfbusy reads 15-83% whatever the load (the facts' cpu frame read 85% too): not a load measure. `ovf`
was 837 (Spyro), 2959 (CTR), 773 (Crash 3), 0 (FF7, MediEvil): the 64 KiB FIFO (`GX_FIFO_MINSIZE`,
GraphicsGX.cpp) fills in bursts even with the GP 88-98% idle, and each overflow suspends the emulator thread for a
time nothing measures yet (issue #55). Flat out (FrameRate=3, `play_cost.txt`, `.runs/gpc1213_pmc_1` and `_2`, the
two runs within 0.1 point): Spyro 26.9% at 2.33x, Crash Bash 24.3% at 2.86x, Micro Machines V3 20.5% at 2.08x, so
even unthrottled the GP is three quarters idle and the CPU sets the speed. Cost: none measurable (PROBE_COST.md).

`wsx.sh table NAME --detail pmc` has the columns `gputil`, `gpheld`, `xfbusy`, `gpwait` (percent) and `ovf#`;
the chain `scripts/chains/gp_util.txt` runs one game of each kind on devwii. Cost: well under 1 us a vblank
(about 12 CP reads of 54 ns); the pmc preset's measured cost is in Docs/testing/PROBE_COST.md.

## Probes added 2026-09-22 (perf.log lines)

`gte:` (PERF_PROF_GTE), `gpusplit:`/`gpuprim:`/`gpudeep:`/`gpudraw:`/`gpuregs:`/`gpuflip:`/
`gpupres:`/`gxcache:` (PERF_PROF_GPUSPLIT), `nested:` (slices entered re-entrantly by HLE),
`softcall:` (HLE soft calls: runs/steps/escapes), `lc:` (locked-cache regions and DMA). All
are in the `deep` preset except `lc:`, which is always written. `scripts/chain_table.py
--detail` reads them; the reference is references/measuring.md.

`carry:` (every debug build) is what a game found left over from the game before it in the
same boot, written by each module's init just before it resets and by go() for port 1:
`rc0..2=mode/target/irqState/counterState`, `spu=cycles_played/XARepeat/spuCtrl/audible
channels/cd volume`, `sio=StatReg/CtrlReg/padst/parp`, `pad1=inUse/driver gc=gc_connected
av=GC available[0]`, then `rcntfire=` psxRcntReset counts for counters 0, 1, 2 and the SPU
timer. The first game of a boot shows zeros (and `sio=0005/...`); later games show the
previous game's values, which since case 13 the inits then clear. A later game whose rows
differ from the same game booted first: read `carry:` before theorising.

## VRAM dump

`dump <vblank>` (autoinput.txt; up to 8 lines, each game of a chain has its own) writes the whole
1 MB `psxVuw` and the TV picture, and appends a perf report; the fallback at vblank 6000 (no `dump`
line) writes `sd:/wiistation/vram.bin` and `xfb.bin`. The files of a scheduled dump are named by the
game and the line: `vram.bin` for the only line of an unchained run, `vram_gNN.bin` for chain game NN,
`_dNN` added from a game's second line (`vram_g01_d02.bin`), and `xfb...` with the same tag. perf.log's
`vramdump:` line names the file; `dolphin_run.sh` and `wii_lab.py` bring them all back. A dump first
copies OpenGX's newest pixels out of the EFB into `psxVuw` (`screenshot_sync_vram`), and a run that
schedules a dump keeps the EFB history (`EfbSync` as 1), so a picture a present already cleared is still in the
dump. Render with `scripts/vram2png.py`.
Because `psxVuw` is one global shared by all three plugins, dumps from Soft Fast and OpenGX at
the same vblank are directly comparable: identical texture pages ⇒ the GX plugin's CPU side is
right; the display buffers legitimately differ (GX draws to the EFB, not to psxVuw).

## Adding a probe

1. Counter: add a `uint32_t` to `struct perf` in `perf_prof.h`, `PERF_INC(name)` at the site,
   and an `fprintf` in `perf_report()`. Print related counters on one line so a single grep
   shows the whole picture.
2. Event with geometry: `perf_prim_trace(0xC9, flags, aux, colour_or_count, x0, y0, x1, y1)`
   under `#ifdef PERF_PROF`; pick an unused synthetic code and document it in the table above
   and in `ptrace_summary.py`.
3. One-shot data: follow `perf_vram_dump()` (fopen "wb" on sd:/) — small files are fine, the
   SD image survives; extract with `sdimage_read.py`.
4. Keep the release build clean: run `bash scripts/build.sh release` before committing.

Files in the GX plugin also carry `DISP_DEBUG` logging (`writeLogFile`) — that is a separate,
noisier facility writing `sd:/wiistation/log.txt`; prefer perf counters and traces.

## Where the PSX CPU is (2026-09-28)

- `pcs:` in perf.log: the PSX PC at each emulated vblank, the 8 most frequent (`pc=count`).
  Game code is 0x8001xxxx-0x801fxxxx; a run of 0x00000000, 0xffffffff or 0xbfc0xxxx after
  the boot means the CPU is lost. Every build.
- `pcring.log` (debug builds, interpreter core only): the last 4096 PC / sp / ra, written
  once to sd:/wiistation/pcring.log the first time the PC leaves code (RAM from 0x80, the BIOS
  ROM), plus the page-0 memory tables and the stack. It found why `Core=1` returned to
  address 0 (an HLE trap did not end the block; fixed a77f6ea). Disassemble the BIOS with
  `C:/PSn00bSDK/bin/mipsel-none-elf-objdump.exe -D -b binary -m mips:3000 -EL
  --adjust-vma=0xbfc00000 --start-address=A --stop-address=B SCPH1001.BIN`.
- A result is only this run's if the file is: `wsx.sh` and `dolphin_run.sh` now clear the
  run directory's and the test card's logs first. A cut-off run used to come back with the
  previous run's ptrace.log.

## Who writes this RAM? ramwatch / ramcell / cdlog (2026-10-09, Gex 3)

Input-script lines (autoinput.txt or a chain line's script; debug build), output as perf.log
`rw:` lines at the next report (a chain's end, a `fatal:`, or every 1800 presents):

- `ramcell ADDR` (hex, up to 8): the word at ADDR read every vblank; each change logged with
  the vblank and the PSX pc. Values print host-order (byte-swapped): 0x8009FDE4 shows e4fd0980.
- `ramwatch LO HI` (hex): every write into [LO,HI) logged with its source: `C` CD DMA, `G` GPU
  DMA, `M` MDEC, `S` SPU, `O` OT clear, `B`/`b` HLE memcpy/memset, and `S dst= val= pc=` for
  CPU stores. For CPU stores the JIT sends EVERY guest store through lightrec_rw while the watch
  is armed (optimizer.c and lightrec_rw tag stores as I/O) -- slow but same timing. `pc=0` means
  the store came from compiled code (no block pointer); `ra=` is psxRegs' copy, often stale.
- `ramwatch LO HI 1`: only each new LOWEST store address -- how deep a stack goes, and whether
  it grows or jumps.
- `cheat "Group\Name" [value]` (any build): turns on that cheat of the card's
  `cheats/<SERIAL>.cht` (stage it with `--card DIR`, DIR named `cheats`); perf.log `cheats:` lines
  say what was found, refused and written. With `ramcell` on the cheat's address the write shows
  as a `rw:` change at vbl=2 and back after every game write (`tests/cheats/spyro_key.txt`).
- `cdlog`: the first 40 CD commands (`cd XX params`), which host function reads the image
  (`reader`, addr2line it), the PS1 code behind a burst of >50 reads in one vblank, and any CD
  read event re-armed with a due time more than a second ahead / a vblank behind (`rearm line`).
- A guest segfault (`fatal: code=0x82`) also prints all 32 PS1 registers to tty.log
  (`segv r00..r24`): read them against a disassembly before theorising.

Found with these (Gex 3, HLE BIOS): the game's interrupt dispatcher stack overflowed into its
globals; `ramwatch ... 1` showed the stack JUMPED, `cdlog` showed 341 sector reads per vblank,
and `rearm` showed the CD read's due time 2^31 cycles ahead -- r3000a.c psxBranchTest (which
the HLE BIOS calls) compared due times unsigned. Static analysis by four agents could not find
it; the probes did in three runs.

Single-game runs (`wsx.sh run --autoboot FILE --input FILE`): before 5.9.4 the input script was
read at boot, before the SD mount, and never again -- every such run silently ignored its
presses, dumps, traces. Fixed in GamecubeMain.cpp (autoinput_reset after reading autoboot.txt).
