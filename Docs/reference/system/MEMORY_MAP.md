# The Wii's memory, and what WiiStation does with it

Part of the run-time system map ([README.md](README.md)). Every allocator and pool, row by row:
[HEAPS.md](HEAPS.md). Buffers shared with the GP, DSP, DMA and IOS, and their cache operations:
[BUFFERS.md](BUFFERS.md).

Written 2026-09-21. Section 1 is the hardware; section 2 is where this emulator's memory
actually goes, measured from the debug ELF and the live counters on the menu's Memory page;
section 3 is the 9 MB glyph cache and what to do about it.

## 1. What the machine has

Broadway (the Wii's 729 MHz PowerPC 750CL) sees five distinct kinds of storage, and they
differ by more than an order of magnitude in speed. Fast code is mostly a question of
putting each thing in the right one.

| | Size | Where | Latency | Who else can reach it |
|---|---|---|---|---|
| **L1 data cache** | 32 KB | on the core | 2 cycles (measured) | nobody — not coherent with any DMA |
| **Locked cache (LC)** | 16 KB of that L1 | on the core, addressed at `0xE0000000` | as L1 (not measured) | its own DMA engine, to and from main memory |
| **L2 cache** | 256 KB unified | on the core | ~10-15 cycles | nobody |
| **MEM1** | 24 MB (1T-SRAM, unverified) | on the graphics die (unverified) | low | GPU, video interface |
| **MEM2** | 64 MB (GDDR3, unverified) | separate chip (unverified) | substantially higher | IOS, USB and SD DMA; the GPU and VI too (WiiStation keeps textures in a MEM2 pool) |
| **TMEM** | 1 MB | inside the GPU | — | GPU only; the CPU fills it through GX |

The L1 latency is a pointer chase in MEM1 and MEM2 on both dev Wiis: 2.000 cycles for 4-16 KiB
(fact `cpu-cache.latency.l1d`). The sizes of MEM1 and MEM2 are measured. The memory technology
and where each chip sits are not: the fact `memory.hw.mem1-mem2-technology` is unverified.

Two more that are easy to forget:

- **The uncached mirror.** Every physical address is visible twice: cached at `0x8...`,
  uncached at `0xC...` (`MEM_K0_TO_K1`). Uncached access needs no flushing and is correct by
  construction, but every read is a bus transaction. Right for a DMA descriptor or a status
  word, wrong for anything bulk.
- **ARAM**, 16 MB, exists on the GameCube only and the CPU cannot address it at all — data
  moves in and out by DMA (`AR_*`). On the Wii, MEM2 took its place. WiiStation's GameCube
  build is the only place this would matter.

### What each one is actually for

**MEM1 is the one that decides frame rate.** It is on the same die as the graphics
processor, and everything the CPU touches every frame belongs there: emulated PSX RAM, the
emulated VRAM, the GX command buffer, the display buffers. Being physically closer is most
of why it is faster, and it is also the memory the GPU reads while drawing.

**MEM2 is bulk.** Four times the capacity, meaningfully slower, and shared with IOS (which
owns USB, SD and networking, and keeps a slice for itself — libogc's usable window ends at
`0x933E0000`). It is the right home for anything streamed, DMA'd or read once: recompiled
code, disc-image buffers, texture pages, decompressed assets. Putting a per-frame structure
here is a measurable mistake.

**The locked cache is the interesting one, and almost nothing uses it.** Half the L1 data
cache can be switched out of being a cache and into being 16 KB of directly addressed
memory at `0xE0000000`, with a DMA engine of its own that moves 32-byte blocks to and from
main memory while the CPU works. The pattern it is built for is streaming: start the load
for block N+1, process block N out of the scratchpad, store block N-1 — a tight kernel over
a large buffer then runs with no cache misses at all. The cost is that everything else gets
half the L1. WiiStation has the code for it (`src/wii/lc.c`, the `LockedCache` setting), but every
region is off by default until a Wii run shows a gain. `Docs/reference/LOCKED_CACHE.md` has the
regions and the procedure; `Docs/plans/PERFORMANCE_PLAN.md` (Part B) has the measured case. The
DMA goes through lc.c's own helpers: libogc v3.1.0's are broken (issue #38).

**TMEM** is the GPU's own texture memory. The CPU never addresses it; textures are uploaded
into MEM1/MEM2 and GX manages the cache regions. Dolphin does not emulate it at all, which
is why a TMEM-related bug is invisible under the emulator.

### The rules that bite

- Nothing snoops the CPU's caches. Every buffer shared with the GPU, the DSP or any DMA
  engine needs `DCFlushRange` after the CPU writes it and `DCInvalidateRange` before the CPU
  reads what an engine wrote. These work on 32-byte lines, so a shared buffer must be
  32-byte aligned and a multiple of 32 long, or flushing it corrupts whatever shares its
  line. (This is exactly how the AESND audio driver's buffers are sized.)
- `DCZeroRange` (`dcbz`) establishes cache lines as zero without reading memory first. The gain
  over `memset(0)` grows with the buffer: 1.007x at 8 KiB, 1.891x at 256 KiB, 2.243x at 2 MiB
  (cached MEM1, both dev Wiis, fact `cpu-cache.dcbz.vs-memset`). For a small buffer it buys
  nothing.

## 2. Where WiiStation's memory goes

### MEM1 (24 MB)

From the debug ELF: 3.06 MB of code, 0.30 MB of initialised data and 8.93 MB of zeroed data,
so the binary alone occupies about 12.3 MB before a single allocation. The largest individual
items:

| Symbol | Size | What |
|---|---|---|
| `psxM_buf` | 2.13 MB | emulated PSX main RAM (2 MB) plus the parallel-port and scratchpad windows |
| `globalVram` | 2.00 MB | emulated PSX video RAM, shared by every GPU plugin |
| `GXtexture` | 2.00 MB | OpenGX's movie and 24-bit frame textures, and the soft plugins' frame texture (the OpenGX texture pages are in MEM2, below) |
| `psxMemRLUT` + `psxMemWLUT` | 0.50 MB | the 64K-entry read and write address lookup tables |
| `texturepart` | 0.25 MB | the staging buffer the CLUT expansion writes into |
| `memb_mem_pool_pbufs` | 0.20 MB | lwIP network buffers |
| `semiTransBuf` | 0.13 MB | opengx's semi-transparent texture scratch |
| `g_perf` | 0.11 MB | the profiler's counters — **debug build only** |

Measured free at runtime, in a game: **5.2-5.6 MB**, consistently, across every title tested --
before 2026-09-30, when Lightrec's code buffer moved here from MEM2 (1.5 MB, `LIGHTREC_CODE_SIZE`):
an instruction-cache miss in compiled code is served faster from MEM1, and on the Wii every one of
eleven games ran 0.4-1.4 load points lower (mean 38.2 -> 37.5%). The code peaked at 1.0 MB in the
five recordings; a full buffer makes Lightrec interpret a block (`jit_full`), never crash. Since
then the lowest MEM1 free seen on the Wii is 1.67 MB in the debug build (perf.log `mem2map:`).

**MEM1 ran out in October 2026** (CTR after Spyro in one Official chain, PARKED_BUGS.md).
WiiStation's malloc never spills into MEM2, because WiiStation sets `MALLOC_MEM2 = 0`
(`src/wii/GamecubeMain.cpp`): a full MEM1 is a NULL, and GNU Lightning does not check its
allocations. libogc 3.1.0 itself can spill: with `MALLOC_MEM2 = 1` a malloc past MEM1 succeeds
(fact `memory.libogc3.malloc-spills-to-mem2-when-enabled`, both dev Wiis). Keep the 0: it keeps the GX FIFO
(`memalign` in GraphicsGX.cpp) in MEM1, and a FIFO partly in MEM2 hung the GPU at random in HBC
(fact `gx.fifo.in-mem2-hangs-gpu`, provisional: one console, one build). Since then nothing that grows with a game allocates in MEM1:
- Lightrec's blocks/IR/MIPS copies and Lightning's compile state: a 4 MB TLSF pool in MEM2,
  Lightrec's part capped at 3 MB (Docs/reference/BACKENDS.md).
- rcheevos, curl, Mbed TLS, achievement badges: MEM2.
- The XA ring (`XABuf`, 375 KB), the chain list (75 KB) and the overlay's EFB save buffer
  (1.4 MB, `OverlaySaveEfb`): MEM2, taken once.
- The CD read-ahead ring (`cdriso.c` `pf_start`, `CdPrefetch` on): MEM2, taken at game load. For a
  raw image (bin, iso, img, mdf, toc) it is 4 chunks of max(32 KB, `CdBuffer`): 131072 bytes at the
  default 16 KB, 1048576 at 256 KB. Before 2026-12-13 (a .bin: 32 sectors plus the thread's stdio
  buffer) it was 91648 and 337408 bytes. A bigger chunk makes a read-ahead miss wait behind the
  thread's card read of a whole chunk.
What stays in MEM1 is fixed: the state and code LUT (2.5 MB), the code buffer (2 MB), PS1 RAM,
VRAM, the memory LUTs, `GXtexture`.

**The three XFBs are in MEM2** (`GraphicsGX.cpp`, 1.8 MB, PAL 2.1 MB). The menu flips two; a game
uses all three (`src/plugins/gpu/soft/drawGX.c`: one being copied to, one finished and waiting for the
retrace, one on the TV), so a present never waits for the retrace. The VI reads MEM2: libogc's
`__setFbbRegs` sets the extended-address bit for any address over 16 MB (bench Wii perf.log
`vireg: cur=130cb140`, TFBL `1098 658a`). Measured: Dolphin frames (XFB read from RAM) and
menu pages identical; bench Wii `library20.txt` speed identical, mean load 30.8 -> 30.7%,
lowest MEM1 free 1600 -> 3400 KB. The TV picture, from the HDMI capture card (`wii_check.py agent
--card`, `.runs/xfb_tv`): the menu matches the XFB (SSIM 0.86), 60 fps, 0 late frames.

perf.log `gameclose:` after every game
(`chain_table.py` checks it): in Dolphin malloc 5185 KB and 2368 KB of MEM1 free after every close;
on the bench Wii malloc 5904 KB, lowest MEM1 free 1600 KB (Official achievements and CTR included).

### MEM2

libogc's usable window is 51.4 MB. WiiStation reserves fixed regions at fixed addresses
(`src/wii/MEM2.h`), and whatever is left becomes the general heap that `_mem2_malloc` hands
out:

| Region | Size | Notes |
|---|---|---|
| Memory card 1 / 2 | 0.25 MB | |
| HID controller buffer | 0.13 MB | |
| SPU buffer | 0.50 MB | |
| PSX BIOS image | 0.50 MB | read-mostly, cold under the default HLE |
| Card writer's copy | 0.13 MB | the card being written (`src/core/mcd_writer.c`) |
| libogc arena | 1.84 MB | kept below the heap for libogc's own Arena2 allocations; 0 KB used on the Wii with networking. Its top holds the Wii Remotes' six command queues (108 KB, `src/wii/wpad_queue.c`, issue #40) |
| **reserved total** | **3.4 MB** | |
| general heap | **46.9 MB** | textures, disc buffers, the font's glyph heap, the old dynarec's code when `Core = 2` |
| gap under the IPC buffer | 1.16 MB | between the heap's end and libogc's IPC buffer at 0x933E0000 (not IOS: see below) |

Since 2026-09-30 (598aaa3) the 9 MB font region and the 10 MB old-dynarec region are no
longer fixed: the font takes a block sized to it (~430 KB for a Latin menu, up to 9 MB for a
full CJK font) and `Core = 2` takes its 10 MB when it starts. The heap went from 24.6 MB to
47 MB (43 MB, then 4 MB more when Lightrec's code buffer moved to MEM1, below). Measured on the Wii, five recordings in one boot: peak 22.8 MB (Crash 3's exit
transition fills every texture page), no failed allocation. Above the arena is libogc's
IPC buffer: `rvl.ld` reserves 0x933E0000-0x93400000, and an app started from HBC reads
`IPC_GetBufferLo` = 0x933E3000 and `IPC_GetBufferHi` = 0x93400000 (both dev Wiis, fact
`memory.mem2.ios-top`). IOS's own MEM2 starts at the
address in the low-memory word at 0x80003130, 0x935E0000 on both bench Wiis (wii-bench hwprobe
mode layout, 2026-11-18).

This is why the Memory page is a set of readouts and not a set of settings: every large
region above is reserved at a compile-time address, with the next region defined relative to
the end of the previous one, so there is nothing a runtime setting could move. Changing the
balance means changing that layout and rebuilding — which section 3 is about.

### OpenGX texture pages: MEM2 is fine (measured 2026-12-13)

The texture pages (256x256 RGB5A3, 128 KiB each, and as many semi-transparent copies; 14-29 live
in a game, 2.8-5.9 MB) are in the MEM2 heap (`deps/opengx/gc_gl.c` `ogx_tex_alloc`). The bench fact
`gx.texcache.sweep` has the GP sampling 256x256 textures from MEM2 at 0.69x of MEM1 when its texture
cache misses, a pool of MEM1 pages was tried (hidden setting `GxTexMem1`, 0-16: the first N pages a game
allocates in MEM1, taken once and only while 2 MiB of MEM1 stayed unclaimed after it) and has been removed (the
change is commit da7bef4e on branch `try/tex-mem1`). On lrwii
(480i), chain `tex_mem1_ab` (speed DOL with a 1 MiB margin, 16 pages = 2 MiB in MEM1; each game off,
on, off, on in one boot): load Tiger Temple 45.8 -> 45.6%, Spyro 33.6 -> 33.35%, Crash 3 32.35 ->
32.35%, MediEvil FMV 30.55 -> 30.65% (noise 0.3, a gain counts above 0.6). The GP is not
texture-bound: its backlog when a frame is presented (perf.log `gpu: gp_lag_us / gp_lag_n`, the
present's draw-done) is 1.53 ms in Tiger Temple, 1.56 ms in Spyro and 0.90 ms in Crash 3, the same
with the pages in MEM1 (35%, 44% and 73% of the texture bytes); the CPU's waits for the GP
(`drawdone_us` + `efb_dd_us`) are 3.0% of wall in Tiger Temple and 0.16% in Spyro, also unchanged.
Each page fits one of the eight 128 KiB TMEM cache regions (`GraphicsGX.cpp`), so a page misses
mostly after an upload invalidates it. The pages stay in MEM2; the 2 MiB of MEM1 the pool took was
worth more as headroom (lowest MEM1 free in that chain 3084 KB before the pool, 964 KB with it).

## 3. The 9 MB glyph cache

`src/ui/libgui/IPLFont.cpp` builds the menu font by allocating **one 1152-byte RGB5A3 tile
per character** out of a dedicated heap covering the whole `CN_FONT_SIZE` region. 9 MB
divided by 1152 is 8192 glyphs, which is the giveaway: the region is sized for a full CJK
font, and it is reserved whether or not one is loaded.

What the shipped fonts actually need:

| Font | Glyphs | Heap used |
|---|---|---|
| `En.dat` (built in, English) | 95 | 106 KB |
| `Sans`, `Serif`, `SansBold` | 319 | 358 KB |
| a 3500-character common-hanzi set | 3500 | 3.9 MB |
| full GB2312 | 6763 | 7.6 MB |

So for a Latin menu, **about 8.6 MB of the 9 MB is reserved and never touched** — a third of
what is left for the general heap, for nothing. For a Chinese menu the reservation is
justified and 9 MB is about right.

The Memory page now shows this directly ("Font glyph cache: 106 / 9216 KB"), which is the
point of putting it there: the waste is visible instead of buried in a header.

**One real bug found and fixed while investigating.** The allocation had no failure check:

```c
u8 *tmpPngBuf = (u8*) __lwp_heap_allocate(GXtexCache, CHAR_IMG_SIZE);
memcpy(tmpPngBuf, ...);          /* tmpPngBuf is NULL when the heap is exhausted */
```

A font with more glyphs than the region holds would `memcpy` to address 0. It now stops
loading and keeps the glyphs read so far. This was latent rather than observed — no shipped
font comes close to 8192 glyphs — but it is exactly what a user supplying their own large
`chs.dat` would hit.

### What could be done, and the catch

Shrinking `CN_FONT_SIZE` moves every region defined after it (they chain: `CN_FONT_HI` ->
`RECMEM2_LO` -> ... -> `NEW_MEM2_LO`), so the difference lands in the general MEM2 heap. A
one-line change to `MEM2.h` would move ~8 MB from reserved-and-unused to available.

The catch is that it is a **compile-time** layout, so a smaller build simply cannot load a
CJK font at all: a user who selects the Chinese menu language and supplies `chs.dat` would
get a partial font (gracefully, now, rather than a crash). The honest options are:

1. **Leave it.** Neither MEM1 nor MEM2 is under pressure, so the 8 MB buys nothing today.
   This is the recommendation until something actually needs the memory.
2. **Shrink it to ~1 MB** and accept that CJK menus need a separate build. Simple, frees the
   most, loses a feature.
3. **Size the heap at runtime from the font file** — read the glyph count, take what is
   needed, and give the remainder to the general heap. This keeps CJK working and recovers
   the memory for everyone else. It means the MEM2 layout can no longer be a chain of
   compile-time constants, which is a real refactor of `MEM2.h` and `gx_init_mem2`.

The memory was needed (Crash 3 after FF7 ran the heap out, 2026-09-30), and option 3 is what
was done: the glyph heap is now a block of the general heap sized to the font (598aaa3).

## Open items

- Section 2's MEM2 table says the libogc arena is 1.84 MB; `src/wii/mem2_manager.c:99-103` keeps a
  2 MiB window (0x901E0000-0x903E0000). Which number is current: perf.log `mem2map: arena2_used_kb=N
  of M` prints M (HEAPS.md, "libogc Arena2 window").
- MEM1/MEM2 technology and chip placement: unverified (fact `memory.hw.mem1-mem2-technology`).
- The locked cache's latency: not measured (section 1 table).
- Per-consumer numbers for MEM2 and MEM1 live in HEAPS.md; add new measurements there, and keep
  this page to the overview.
