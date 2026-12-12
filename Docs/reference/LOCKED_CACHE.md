# The locked cache in WiiStation

Code: `src/wii/lc.h`, `src/wii/lc.c`. Plan and history: `Docs/plans/PERFORMANCE_PLAN.md`
(Part B is the locked-cache plan, Part A the GPU and recompiled-code plan).

## What it is

Broadway's L1 data cache is 32 KB. Half of it can be *locked*: that 16 KB stops caching and
becomes memory at `0xE0000000` that never misses, with a DMA engine of its own to and from
main memory. Everything else then runs with a 16 KB data cache. So a use of the locked cache
is only worth it if it saves more misses than the smaller cache costs, and only a Wii can say
whether it does.

## How WiiStation shares it

The 16 KB is divided into **regions**. Each region is one use, one line in the table in
`lc.c`, and one bit in the `LockedCache` setting:

| bit | region | size | user | why it is there |
|---|---|---|---|---|
| 1 | `spu-gauss` | 2 KB | `src/plugins/dfsound/dfspu.c` | the SPU's interpolation table: 4 reads per sample per voice; the SPU is 1.8-10.9% of wall |
| 2 | `tex-tile` | 8 KB | `deps/opengx/gc_gl.c` | texture tiling output, sent out by DMA with no flush; the tiling pass is 4.0% of wall in Crash Bash |
| | (free) | 6 KB | | |

The two regions together take 10 KB of the 16 KB.

**Removed: `mdec` (try/lc-step34, merged 2026-10-20, taken out 2026-10-21).** A 2.25 KB region
for the MDEC's IDCT tables and macroblock, synced from the masters once per DMA. Bench Wii,
FF7's first 7200 vblanks (opening FMV), `scripts/chains/lc_mdec_ab.txt`, LockedCache 0 vs 4:
`rl_us` 1601306 -> 1586131 (-0.9%), `yuv_us` 2911149 -> 2912338, `mdec_us` 4559201 -> 4583523
(+0.5%: the per-DMA table copy eats the gain), load 30.9% both. The tables are small enough
to stay in the ordinary L1 during a decode; the region bought nothing.

At every game start (`go()`) `lc_configure()` packs the regions whose bits are set, copies in
any fixed contents, and locks the cache -- or unlocks it when none is set, so an unused locked
cache costs nothing. A region that is off is simply absent: `lc_get()` returns NULL, and its
user runs its ordinary code. **Every user keeps that ordinary path.** It is what makes a region
safe to turn off, and what makes on-against-off comparisons possible.

`LockedCache` is a settings-file key (`settings.ini` (was settingsRX2022.cfg)), not a menu item: `0` all off
(the default), `1` spu-gauss, `2` tex-tile, `3` both. Every
region stays off by default until a hardware run has shown it helps.

Bits above 3 name no region (4 was `mdec`, removed). `lc_configure()` drops them, prints
`LockedCache=N: bits M name no region (0..3), ignored` once per value on tty, and perf.log's `lc:` line
says `lc: mask=N ignored=M`: `LockedCache=4` is all off with `ignored=4`, `7` is `mask=3 ignored=4`
(issue #43; host test `lc_mask`, `tests/lc_mask_test.c`, runs `lc_configure()` and `lc_report()` itself).

Tests (`wsx.sh test area lc`, `tests/manifest.toml`): LC1 `lc_identity` (Dolphin, 0 against 3, every
per-vblank record equal), LC2 `lc_selftest_hw` (the DMA self-test on devwii and lrwii), LC3 `lc_frames_hw`
(devwii, `scripts/chains/lc_frames.txt`: a Spyro replay with LockedCache 0 then 3 in one boot, four VRAM and
TV-picture dumps each, every pair byte-identical), LC4 `lc_mask` (host).

**First hardware run (2026-09-28, `baselines/hw_chain_lc_ab_20260928`):** `LockedCache=3`
against `0`, Spyro and Crash Bash, one emulated minute each. No wall-time gain (every share
moves by 0.25 points or less). tex-tile: Spyro's tiling time -11%, Crash Bash's +3%, and
tiling is under 1% of wall on hardware in both. Both regions stay off. That run used the
libogc2 build, whose LC helpers are correct. No hardware run of a region on the libogc v3 build
(the default since 5.13.0) is valid before issue #38's fix.

**After the #38 fix (2026-12-12, devwii, chain `scripts/chains/lc_v3_ab.txt`, debug speed build):**
`LockedCache=2` against `0`, Crash Bash, Crash Team Racing and Spyro, 1800 vblanks each. The debug
self-test printed `lcdma: ok ... bad_words=0`. Speed 0.99-1.00x on both sides; `lc_wait` took
6, 56 and 99 us in total. No gain, so tex-tile stays off. Frames of the two sides were not compared.

## Adding a region

1. In `lc.h`: append an id to `enum lc_region` (never renumber: the id is the setting's bit)
   and a `LC_..._BYTES` size, a multiple of 32.
2. In `lc.c`: add its line to `lc_regions[]` -- name, size, owner, the measurement that
   justifies it, and fixed contents if it has any -- and its size to `LC_SUM`. The build
   fails if the regions exceed 16 KB, or if `LC_SUM` forgets one.
3. In the user: call `lc_get(LC_...)` once per batch of work, not per item, and fall back to
   the ordinary buffer when it returns NULL.
4. For DMA: `lc_store(dst, lc, bytes)` / `lc_load(lc, src, bytes)` (32-byte aligned, a
   multiple of 32; they handle the ordinary cache's lines), then `lc_wait()` before anything
   -- the CPU or the GPU -- reads what the DMA wrote. To reuse an LC buffer while later
   transfers are still queued, use `lc_wait_queue(n)` (wait until at most n are queued; the
   tex-tile banks do this). Never call libogc's `LCLoadData`/`LCStoreData`/`LCQueueLength`/
   `LCQueueWait`: v3.1.0's strip MEM2's bit 28 and the `0xE0000000` tag and read the wrong HID2
   bits, so the queue always reads 0 (issue #38, fact `cpu-cache.lc.libogc310-dma-helper-defects`,
   provisional: one Wii, but the source agrees). `lc.c` writes DMA_U/DMA_L and reads
   `HID2.DMAQL` (`(HID2 >> 24) & 15`) itself, in both libogc builds.
5. Prove it correct in Dolphin (below), add a line to `scripts/chains/lc_ab.txt` if it needs a
   different game, and add the region to the table in this file.

Candidates recorded but not yet regions: the PSX scratchpad (1 KB; needs an MMU page mapped
onto the locked cache, because Lightrec reaches guest memory through 4 KB pages that the
scratchpad shares with the hardware registers) and the FMV frame conversion (4.2% of wall in
Micro Machines; the same band pattern as `tex-tile`).

Also assessed, **no** (2026-10-18, try/lc-step34): the soft plugins' frame conversion
(src/plugins/gpu/soft/drawGX.c, whose cost is the `gx_convert_us` counter; PERFORMANCE_PLAN.md Part B, step 4).
It streams straight into the GX write-gather pipe (`GX_RedirectWriteGatherPipe`, `stwbrx`
per word): there is no intermediate buffer to relocate, so an LC form is not a table move
but a redesign -- an LC band buffer, `lc_store` to a GX texture in MEM1, a second texture
object kept coherent, and the queue discipline before the GP reads what the DMA wrote. It
would also not fit beside the three regions: a band of the remaining 3.75 KB is 960 texels,
under three rows of a 640-wide RGB5A3 frame. The soft plugins are the ground-truth
renderers, not the fast path, and the plan itself says the step is only worth it if they
are a target.

## Proving a region correct (Dolphin)

Dolphin runs the locked cache and its DMA, so the data path is checked here. Speed is
not: Dolphin models no cache misses and completes the DMA at once. Nor is the DMA encoding:
Dolphin masks the LC address to 18 bits (`MMU.cpp`, `& 0x3FFFF`), so a command without the
`0xE0000000` tag still works there and machine-checks on a Wii. Prove the encoding on a Wii:
the debug build tests the DMA the first time the cache is locked and writes one perf.log line,
`lcdma: ok|fail <region>:<from>>lc><to>=ok|bad ... qpeak= qend= hid2=`.

- Rendering: two runs, `LockedCache=0` and on, every frame dumped; `wsx.sh frames A B` must
  report 0 differing.
- Sound: the same with `SoundRateControl=0 SoundTempo=0` on both chain lines (the output rate
  control steers by Wii time, and the locked cache changes Wii-side timing); `wsx.sh audio A B`
  must say identical.

Measured 2026-09-22, Crash Bash: 235 frames, 0 differing; 1,305,728 audio frames, identical,
for each region on its own and both together.

## Measuring a region (a Wii)

1. Build with `bash scripts/wsx.sh build debug pmc`.
2. Copy `scripts/chains/lc_ab.txt` to the card as `sd:/wiistation/autoboot.txt`, with
   `scripts/autoinput/spyro_title.txt` beside it, and the DOL.
3. Boot. The console powers off when the chain is done.
4. Copy `sd:/wiistation/perf.log` back into a run directory and read it with
   `python scripts/chain_compare.py RUN` (each on/off pair) and
   `python scripts/chain_table.py RUN --detail lc` / `--detail pmc`. IPC is `pmc2 / pmc1`; the
   default counters are cycles and instructions completed.
5. A region whose pair shows no gain stays off. One that helps can become the default.
