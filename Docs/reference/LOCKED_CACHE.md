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

The two regions together take 10 KB of the 16 KB. Two more (`vram-write`, `movie-src`) were
tried on 2026-12-12 and removed again: "Tried and removed" below.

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

## Where Broadway misses the data cache (bench Wii, 2026-12-12)

`hprof` can sample on data-cache misses instead of cycles: an input line `hprofevent 1` (one
sample per 1000 L1D misses, PMC3 event 5) or `hprofevent 2` (per 250 L2 data misses, PMC3
event 7); `scripts/hprof_view.py --lines N` lists the busiest 32-byte buckets by source line.
Dolphin counts neither event. Run `lcmiss_hw1` (chain `scripts/chains/lc_miss_profile.txt`,
devwii, hprof build of develop c7677542, LockedCache 0): each game three times (cycles, L1D,
L2D); the three runs of a game had the same load to 0.1 point. Stall estimate per miss over an
L1 hit: 9.25 cycles when the L2 hits, 46.5 when it misses (fact `cpu-cache.miss-counters.pmc`,
dependent chains, so an upper bound).

| game (vblanks) | busy | L1D misses | L2D misses | est. data stall | of it, L1 misses that hit the L2 |
|---|---|---|---|---|---|
| Spyro, title to gameplay (2400) | 12.9 s of 40.5 | 21.7 M | 13.5 M | 0.97 s, 7.5% of busy | 0.10 s |
| Crash 3, attract (1800) | 8.7 s of 30.3 | 9.6 M | 6.0 M | 0.43 s, 4.9% | 0.05 s |
| Crash Bash, attract (1800) | 9.8 s of 30.5 | 9.6 M | 5.2 M | 0.39 s, 4.0% | 0.06 s |
| FF7, intro (1800) | 8.8 s of 30.3 | 16.2 M | 8.6 M | 0.64 s, 7.4% | 0.10 s |
| MediEvil, intro FMV (1800) | 9.6 s of 30.3 | 22.7 M | 12.4 M | 0.92 s, 9.6% | 0.13 s |

What this says about the locked cache:

- **A table or state moved into the LC can gain at most the last column**, the misses that the
  L2 catches, summed over *all* code: 0.15-0.43% of wall per game. Data that fits in 16 KB and
  is used often stays in the 32 KB L1 already. This is why `spu-gauss` (its lookup line:
  0.2 M L1 misses in 30 s of Crash 3, about 2 ms) and the removed `mdec` gained nothing.
- **The stall is on streams over big buffers**, which miss the L2 (46.5 cycles a line): the
  image write into VRAM (FF7 0.41 s, MediEvil 0.23 s, Spyro 0.12 s), the guest's own loads and
  stores in recompiled code (Spyro 0.39 s; 72% of them miss the L2, so they are guest RAM),
  `memcpy`/`memset` (0.07-0.16 s), the FMV source rows (MediEvil 0.13 s), FF7's 16-bit VRAM
  tiling (0.08 s), MDEC's color conversion (MediEvil 0.06 s). The LC can only overlap these with
  its DMA (the two stream regions tried below), not remove them, and the cache maintenance it
  needs first (`dcbst`/`dcbf` per line) has its own cost.
- **The PSX scratchpad is not worth an MMU page:** every L1 miss in recompiled code that the
  L2 catches (scratchpad, Lightrec state, GTE registers, hot guest data together) cost about
  0.03 s in Spyro's 40.5 s, 0.07% of wall.
- Debug builds only: `__lwp_heap_getinfo` and `gameEndReport` miss 0.1-0.2 M lines a game
  (a heap walk for the memory report).

Profiles: `.runs/lcmiss_hw1/hprof_NN.bin` (01-03 Spyro, 04-06 Crash 3, 07-09 Crash Bash,
10-12 FF7, 13-15 MediEvil; cycles, L1D, L2D) with `.runs/scratch/lcmiss/hprof_miss.elf` in the
try/lc-candidates worktree. The profiler (`hprofevent`, `hprof_view.py --lines`) and the chains
`lc_miss_profile` and `lc_memcpy_callers` (a record: its watch addresses fit only that ELF) stay.

## Tried and removed (bench Wii, 2026-12-12)

The miss profile's streams were attacked two ways: two locked-cache regions that overlap the
misses with the LC's DMA, and plain software prefetch with no locked cache. **Neither gained
anything on the bench Wii, and the code of both was removed again in the commit "lc: keep the
miss profiler, remove the tried regions and Prefetch" (try/lc-candidates, 2026-12-13):** the
regions, `lc_load_raw`/`lc_store_raw`, the `Prefetch` setting and every `PF_*` path. The
files they touched (`lc.h`, `gpuPlugin.c`, `gc_gl.c`, `cdriso.c`, `cdrom.c`, `GamecubeMain.cpp`)
are back to develop's code; `LockedCache` bits 4 and 8 name no region again. The chains of
these runs were removed with the code; their setup is described here.

### Two stream regions

| bit (then) | region | size | user | what it did |
|---|---|---|---|---|
| 4 | `vram-write` | 2.1 KB | `gpuPlugin.c` (`vw_lc`) | the GPU's CPU-to-VRAM image write: guest words and VRAM row in by DMA, compared and copied in the LC, VRAM out by DMA, 512 B chunks, double banked. The top data stall of the miss profile (FF7: 4.7% of busy). Only transfers at least 128 words wide in a row (FF7, Spyro; not MDEC's 16-pixel columns) |
| 8 | `movie-src` | 2 KB | `gc_gl.c` (`rgb24_via_lc`) | the 24-bit FMV's source rows (PSX VRAM), 4 rows x 64 pixels a unit, prefetched by DMA one unit ahead (MediEvil's FMV: 1.4% of busy) |

Run `lcab_hw1` (devwii, debug speed build; one boot: FF7 intro 1800 vblanks with LockedCache
0, 4, 0, 4, then MediEvil's FMV with 0, 8, 0, 8, then Spyro to gameplay, `spyro_title.txt`,
2400 vblanks, with 0, 4, 0, 4):

| game | region | load off | load on | end VRAM off = on |
|---|---|---|---|---|
| FF7 intro | `vram-write` (4) | 29.1, 29.1 (the boot's first run 28.8) | 29.2, 29.1 | yes for runs 02-04; run 01 (off, the boot's first game) ends with another VRAM |
| MediEvil FMV | `movie-src` (8) | 32.3, 32.3 | 32.7, 32.7 | yes |
| Spyro to gameplay | `vram-write` (4) | 34.2, 34.1 | 34.3, 34.1 | yes |

`vram-write` moved 498 MB through the LC in FF7 (166 MB out) and waited 19 ms for it, and
gained nothing; `movie-src` costs 0.4 points of load (the `dcbst` of every source row and four
small DMAs per unit cost more than the misses they hide). The stall estimate above is for
dependent misses; a sequential stream overlaps part of its misses already, so it overstates
what DMA can take away. Their Dolphin identity (run `lcprot_ident`, gate build, LockedCache 0
vs 12): FF7 and Spyro the same at every vblank (ram, vram, spu, output, frames); MediEvil the
same in every field but the first frame's issue vblank, a chain-position effect (Spyro's pair
shows it the other way round).

### Software prefetch without the locked cache

The same streams with plain `dcbt` (touch a source line a few lines ahead) and `dcbz` (claim a
destination line the loop writes whole, so the store miss reads nothing), no locked cache. The
`Prefetch` setting (not in the menu; chain lines set it per game) had one bit per stream,
`PF_*` in `lc.h`; 0 = the old code (cost when off: one byte load and branch per call or row):

| bit | stream | where | what it did |
|---|---|---|---|
| 1 | image write into VRAM | `gpuPlugin.c` `vw_copy_pf`, `vw_track_pf` | `dcbt` the guest words 128 bytes ahead; copy mode `dcbz` each whole VRAM line; tracking mode (reads the old pixels) `dcbt` the VRAM row ahead, inside the row only |
| 16 | (with 1) | same | source only: no `dcbt` or `dcbz` on VRAM |
| 2 | 24-bit FMV source rows | `gc_gl.c` `_ogx_scramble_rgb24` | every second tile, `dcbt` each of the 4 source rows 96 bytes ahead (the output was already `dcbz`ed) |
| 4 | 16-bit screen upload | `gc_gl.c` `_ogx_scramble_4b_5a3` | `dcbz` each 32-byte output block (every texel is written); `dcbt` the 4 PSX VRAM rows 96 bytes ahead |
| 8 | CD sector copies | `lc.c` `pf_memcpy`, called from `cdriso.c` `pf_take`, `cdrom.c` `cdrUpdateTransferBuf` and the DMA3 copy | memcpy with `dcbt` 128 bytes ahead and `dcbz` on whole destination lines (K0 memory and equal word alignment only) |

**Who calls memcpy and memset** (run `lcmiss_callers_hw`, chain `scripts/chains/lc_memcpy_callers.txt`,
`hprofwatch` on each leaf, L1D-miss samples): memcpy's misses are the CD read path. Spyro (2.65 M
misses in memcpy): libfat's sector cache `dvm_cache.c:280` 31%, newlib `fread` 28%, the read-ahead
ring `pf_take` 25%, `cdrUpdateTransferBuf` 12%, the DMA3 copy into guest RAM 2%, Lightrec register
sync 2%; FF7 and MediEvil the same order. memset's: the HLE BIOS `FlushCache` (Lightrec drops every
block: the whole code table, 38% in MediEvil, 23% in Crash 3), the CD DMA's fill past a short
sector, the SPU reverb buffer, OpenGX texture allocation, the EFB mirror's tables. The two library
copies (libfat, newlib) are out of reach without replacing memcpy for everything; bit 8 covered
WiiStation's own three. (This is the profile before try/cd-copies; see the note under the
verdict below for what that branch removed.)

**Identity (Dolphin, same DOL, `debug light` build):** one boot per setting with FF7 intro,
MediEvil FMV and Spyro to gameplay, `SoundRateControl=0 SoundTempo=0`; `vsig_cmp.py` the same
at every vblank for all three games (1799, 1799, 2398) and all 2437 dumped frames 0 different,
for both versions of the code: round-1 code, runs `pf_ident_0` against `pf_ident_15` (Prefetch
0 against 15); round-2 code, runs `pf2_ident_0` against `pf2_ident_15` and `pf2_ident_31`. On
the Wii the end VRAM of every on line matched its off line.

**Bench Wii, round 1** (run `pf_ab_hw1`, `debug speed`, one boot: FF7 intro with Prefetch 0,
1, 4 twice, MediEvil FMV with 0, 2, 1 twice, Spyro to gameplay with 0, 1, 8 twice; load to two
decimals from perf.log):

| game | off | bit 1 vram-write (round-1 code) | bit 2 movie-src | bit 4 tex16 | bit 8 memcpy |
|---|---|---|---|---|---|
| FF7 intro | 28.89, 28.89 | **29.34, 29.34** | | 28.90, 28.92 | |
| MediEvil FMV | 32.25, 32.21 | 32.20, 32.21 | 32.30, 32.35 | | |
| Spyro to gameplay | 34.21, 34.19 | 34.12, 34.14 | | | 34.14, 34.18 |

**Misses** (run `pf_miss_hw1`, hprof build, each game off and on with an L1D and an L2D
profile, one sample per 1000 L1D or 250 L2 data misses; millions of misses, off -> on):

| game (bits) | function | L1D | L2D | load off -> on |
|---|---|---|---|---|
| FF7 (5) | `GL_GPUwriteDataMem` | 10.73 -> 10.71 | 5.39 -> 5.36 | 29.51 -> 29.82, 29.19 -> 29.97 |
| | `_ogx_scramble_4b_5a3` | 1.57 -> 0.81 | 1.15 -> 0.41 | |
| MediEvil (3) | `GL_GPUwriteDataMem` | 4.43 -> 2.74 | 3.46 -> 1.80 | 32.46 -> 32.47, 32.75 -> 32.70 |
| | `glInitMovieTextures` (rgb24 inlined) | 3.43 -> 3.40 | 1.71 -> 1.71 | |
| Spyro (9) | `GL_GPUwriteDataMem` | 2.72 -> 2.29 | 1.73 -> 1.36 | 34.16 -> 34.08, 34.37 -> 34.24 |
| | `memcpy` | 2.71 -> 2.03 | 1.44 -> 1.09 | |

**Bench Wii, round 2** (run `pf_ab_hw2`, FF7 and Spyro with Prefetch 0, 1, 17 twice): bit 1
with the VRAM `dcbt` kept inside the row (the round-1 code also touched 4 lines past every
row's end), and 17 (bits 1 + 16, source only):

| game | off | bit 1, inside the row | bits 1 + 16, source only |
|---|---|---|---|
| FF7 intro | 28.91, 29.06 | **29.98, 30.05** | **29.49, 29.50** |
| Spyro to gameplay | 34.16, 34.07 | 34.16, 34.14 | 34.12, 34.04 |

What it says (noise between repeats is 0.1-0.3 points, so a gain must be over 0.6):

- **No bit gains anything in any game.** Spyro and MediEvil stay within 0.15 points of off
  with every bit; FF7's tiling (bit 4) is the same as off.
- **`dcbz` removes the misses it should, and the time stays the same.** FF7's tiling lost 48%
  of its L1D and 64% of its L2 misses, MediEvil's image write (copy mode) 38% and 48%, Spyro's
  CD copies 25% and 24%, and none of their loads moved: the store misses to lines written whole
  were not what the loops waited for.
- **`dcbt` costs time in FF7's image write.** FF7's image write misses did not change with
  bit 1 (so it ran the tracking loop, which only uses `dcbt`), and its load went up: 0.45 points
  in round 1, 0.5 with the source touches alone, 1.0 with the VRAM touches kept inside the row.
  Touched lines are still counted as misses (the `dcbt` misses in their place), and no loop
  that reads (the image write, the FMV rows, the upload rows) got faster. The likely reason is
  that Broadway cannot keep several data misses in flight, so a touch ahead only queues the
  same line fills earlier, ahead of the loop's own misses; the fact database has no measured
  figure for `dcbt` or for misses in flight (a gap to measure with a micro-benchmark).
- **Verdict:** the `Prefetch` setting was removed with its code. Together with the two stream
  regions above, neither the locked cache's DMA nor plain software prefetch takes the data
  stall off these streams on a Wii. What is left is fewer bytes: smaller copies (the CD
  path copies each sector four or five times: libfat cache, `fread`, the read-ahead ring,
  `cdr.Transfer`, guest RAM) and skipping work (the tracking image write already skips
  unchanged words).
- **Fewer copies, done (try/cd-copies, 2026-12-13):** the raw read-ahead now `read()`s 32 KiB
  chunks into its MEM2 ring and hands each sector out in place, so the `fread` and `pf_take`
  copies are gone (CPU copies per sector 5 -> 3). Bench Wii A/B (`cdc_*` runs, devwii): load
  gain Spyro 0.8 points, MediEvil 0.5, FF7 and Crash 3 0; memcpy L1D misses 2.4-5.7x fewer;
  `fread` and `pf_take` memcpy misses 0, libdvm cache misses 5-15x fewer (Spyro 820 -> 54,
  `cdc_callers`). `cdrUpdateTransferBuf` and the DMA3 copy now lead.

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

No open candidates. Tried and removed (section above): the GPU's image write (`vram-write`),
the 24-bit FMV source (`movie-src`), and by software prefetch FF7's 16-bit VRAM-source tiling
(`_ogx_scramble_4b_5a3`'s `v16` path) and WiiStation's own memcpy callers. Assessed **no**
from the 2026-12-12 miss profile (section above): the PSX scratchpad (at most 0.07% of wall,
and it needs an MMU page mapped onto the locked cache), the SPU channel state and sample
buffers (the SPU's misses are SPU RAM and the XA ring; every L2-caught miss of the mixer is
under 0.03% of wall), the GTE registers and divide table, Lightrec's map table and the memory
LUTs (none of them in the miss profile at all).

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
