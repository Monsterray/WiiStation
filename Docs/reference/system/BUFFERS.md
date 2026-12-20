# Shared buffers and their cache operations

Every buffer the CPU shares with something else: the GP (GX), the DSP and audio interface, a DMA
engine or IOS, the locked-cache DMA, the CPU's own instruction fetch (JIT code), or another thread.
Per row: who writes it, who reads it, and the cache operation on each side. Allocation and sizes
of the pools these buffers come from are in [HEAPS.md](HEAPS.md).

Checked 2026-12-20 against `develop` 85409af0, the release ELF built 2026-12-20 01:48, and the
libogc v3 source (code graph project `libogc3`; written `libogc3-src path:line`). Rules for adding
rows: [README.md](README.md).

## Why this page exists

A buffer that the CPU and a device (GP, DSP, DMA, IOS) both touch needs the right cache operation on
each side, or one of them reads stale data. Dolphin hides most such bugs (even with
`AccurateCPUCache=True`), so they show only on a real Wii. Rows that may miss an operation are
marked **coherency suspect** with one line why.

History: this page was started for issue #76 (2026-12-20), a vsig difference on LRWii that looked
like a cache bug. It was not: a Wii Remote connected during that one run (`W=1000`, `pad1=1/W` in
perf.log) and `PadAutoAssign` put it in port 1 from game 2 on; a re-run (`jsfix2_lr`) matched the
base on all 10 games. Lesson: before blaming caches for a hardware-only vsig difference, compare the
two runs' `ports:` / `avail` / `carry pad1=` lines (issue #77). The suspects found while mapping are
still worth checking on their own (issue #78).

## The hazards (what to check in each row)

Nothing snoops the CPU's caches (MEMORY_MAP section 1). Cache lines are 32 bytes. The libogc v3
calls: `DCFlushRange` = `dcbf` loop + `sync` (write back and drop), `DCStoreRange` = `dcbst` loop +
`sync` (write back, keep), `DCInvalidateRange` = `dcbi` loop (drop, dirty data lost),
`ICInvalidateRange` = `icbi` loop (`libogc3-src gc/tuxedo/ppc/cache.h:24-44`,
`tuxedo/cache.c:24-30`).

- **H1, device reads CPU data:** the CPU must flush (or store) after writing, before the device reads.
- **H2, CPU reads device data:** the CPU must invalidate after the device wrote, or it may read a
  stale line it had cached before.
- **H3, a dirty line from an earlier user:** if a buffer the device writes still has dirty lines in
  the cache (from the CPU's own memset, or from whoever used that heap block before), a later
  eviction writes them back over the device's data. The buffer must be invalidated or flushed
  **before** the device writes. A buffer reused from the previous chained game is exactly this
  case; a big memset or a run of loads evicts those lines early and hides it.
- **H4, a partial line:** `DCInvalidateRange` on a range that shares a 32-byte line with other data
  drops that data's dirty writes. Device buffers are 32-byte aligned and a multiple of 32 long.
- **H5, code:** after writing instructions, store the data cache and invalidate the instruction
  cache (PowerPC's sequence is `dcbst`, `sync`, `icbi`, `sync`, `isync`).

**How libogc's IPC handles IOS buffers** (`libogc3-src libogc/ipc.c`): `IOS_Ioctlv` flushes
input vectors (`:1125`) and in/out vectors (`:1134`) before the request, and the reply handler
invalidates **every** vector, input ones too (`:369-377`); `IOS_Ioctl` invalidates both buffers in
the reply (`:354-362`); `IOS_Read` invalidates before and after (`:937`, `:352`); `IOS_Write`
flushes (`:980`). So an IOS buffer gets H1 and H2 for free. What IPC cannot fix is H4: a buffer
(input or output) that shares a line with other data loses that data's writes made while the
request ran, because the reply invalidates the whole line. IOS buffers must be whole lines.

## GX (the GP)

| Buffer | Region | Size | Writer | Reader | CPU-side cache op | Other side | Source | Note |
|---|---|---|---|---|---|---|---|---|
| GX command FIFO | MEM1 `memalign` | 256 KiB at boot, 64 KiB on demand | CPU through the write-gather pipe | GP | `DCFlushRange` once, after the zeroing memset | GP reads memory | `src/ui/libgui/GraphicsGX.cpp:595-602` | OK. Must stay in MEM1 (MEMORY_MAP) |
| OpenGX texture pages | MEM2 heap | 128 KiB a page (+ semi copy) | CPU tilers | GP (TMEM loads) | `DCFlushRange` after each upload; sub-uploads flush only the block rows they touched | GP | `deps/opengx/gc_gl.c:2053`, `:2538`, `:2795`, `:2858`, `:2887` | OK (H1) |
| OpenGX movie and 24-bit textures (`GXtexture`) | MEM1 static | 2 MiB | CPU (memset, scramblers) | GP | `DCFlushRange` of what was written | GP | `deps/opengx/gc_gl.c:2472`, `:2522` | OK |
| Soft GPU frame texture (`GXtexture`, plugins 0 and 1) | MEM1 static | 2 MiB | CPU memset through the cache (`drawGX.c:371`, `:671`, `:688`, `:734`); texels through the write-gather pipe (`:382`, `:415`), which bypasses the cache | GP | MISSING: no flush or invalidate after the memset | GP | `src/plugins/gpu/soft/drawGX.c` | suspect (H3): dirty memset lines left in L1/L2 can be written back over texels the pipe wrote. Display only, not guest state; soft plugins only |
| EFB snapshots (efbSync) | MEM2 heap | `GX_GetTexBufferSize` RGB565 (+ Z8) | GP (`GX_CopyTex`, `efbSync.inc:351`, `:356`) | CPU (copies into `psxVuw`: guest VRAM) | `DCInvalidateRange` after `GX_DrawDone` (`:266-268`); MISSING before the first copy into a newly allocated block (`:313-327`) | GP | `src/plugins/gpu/gles/efbSync.inc` | **coherency suspect** (H3): a new block can hold dirty lines of the heap's earlier user (the previous game's data); an eviction between the copy and the draw-done writes them over the GP's pixels, and the CPU then reads them into guest VRAM. `gpuPlugin.c:3064` shows the fix pattern |
| EFB mini copy (efbSync) | MEM2 heap | as above, the read's rectangle | GP (`efbSync.inc:629`, `:634`) | CPU (into `psxVuw`) | `DCInvalidateRange` after `GX_DrawDone` (`:651-653`); MISSING before the first copy into a new block (`:598-612`) | GP | `src/plugins/gpu/gles/efbSync.inc` | **coherency suspect** (H3), as the snapshots |
| Overlay EFB save and scratch | MEM2 heap | 1.4 MB each | GP (`GX_CopyTex`, `gpuPlugin.c:3040`) | GP | `DCInvalidateRange` right after allocation; the CPU never touches it again | GP | `src/plugins/gpu/gles/gpuPlugin.c:3064`, `:3166` | OK: the pattern to copy for any GP-only buffer |
| XFBs (3) | MEM2 heap, used through the uncached K1 alias | 1.8 MB together | GP (`GX_CopyDisp`, `GraphicsGX.cpp:764`, `:784`); console text through K1 | VI | n/a (K1). Debug dumps invalidate the K0 alias before reading (`src/wii/perf_prof.c:558`, `:567`, `:1363`) | VI | `src/ui/libgui/GraphicsGX.cpp:549-550` | OK. The K0 alias is never flushed after allocation; allocated at boot from a fresh heap, so low risk |
| Menu and feature textures | MEM2 heap (font atlas: UNKNOWN) | per picture | CPU | GP | `DCFlushRange` after writing: font (`IPLFont.cpp:219`, `:570`), cursor (`CursorManager.cpp:164`), cover art (`cover_art.c:129`), state pictures (`StatePic.cpp:74`, `:253`), badges (`ach_badge.c:182`), unlock pictures (`ach_picture.c:59`), toast dither (`ach_toast.c:427`), Mii coins (`players.c:126`) | GP | as listed | OK (H1) |
| Mii coin (GP draws the head, CPU adds the coin) | MEM2 heap | `PLAYERS_COIN`^2 x 4 | GP then CPU | GP | `DCInvalidateRange` before the GP draw and after `GX_DrawDone`, `DCFlushRange` after the CPU edit | GP | `src/features/players/players.c:234-239` | OK: H2 and H3 both handled |
| Mii models (deps/mii) | MEM1 / MEM2 | per model | CPU (display lists, vertex packs, matrices) and GP (texture copies) | GP and CPU | flushes: `miidraw.c:525`, `:1868-1869`, `:1890`, `:3202-3205`, `miibody.c:174`, `:428`, `:2055`, `miifx.c:177`; invalidates: `miidraw.c:2091` (after the copy is queued), `:2856` (before a display list), `:2873`, `:3493` (before a copy), `:3532` (after allocation) | GP | `deps/mii/` | OK (menu only) |
| GP stall dump | MEM1 / MEM2 at the FIFO read pointer | 64 bytes | GP | CPU | n/a: read through K1 | GP | `src/plugins/gpu/gles/gpuPlugin.c:3434` | diagnostic only |

## DSP and audio interface

| Buffer | Region | Size | Writer | Reader | CPU-side cache op | Other side | Source | Note |
|---|---|---|---|---|---|---|---|---|
| DSP sound ring (`SoundDriver` DSP) | MEM1 `memalign` | 8 x 4608 bytes | emulator (`cube_feed`, `cube.c:291`) | AESND voice callback (interrupt), which copies with `memcpy` | `DCFlushRange` after each fill (`cube.c:321`) and at init (`:210`) | none: AESND reads it with the CPU | `src/plugins/dfsound/cube.c` | OK. The flush is not needed for AESND's CPU copy, and harmless |
| AESND stream buffers | MEM1 static (`stream_buffer`) | 32 voices x 2 x 1152 = 73728 bytes | AESND (CPU `memcpy`) | DSP | `DCFlushRange` of each half it fills | DSP DMA | `libogc3-src libaesnd/aesndlib.c:240-256` | OK (libogc) |
| AESND mix output, mute buffer, DSP DRAM image | MEM1 static | `SND_BUFFERSIZE` 384 x 2, 8192 | DSP | AI DMA | UNKNOWN (how to find out: read `aesndlib.c` around `audio_buffer` and the AI callback) | DSP, AI | `libogc3-src libaesnd/aesndlib.c:86-88` | libogc internal |
| SDL audio buffer (`SoundDriver` CPU, the default) | inside SDL's device struct | 4608 bytes a half (THREADS) | SDL audio thread | AESND | UNKNOWN (how to find out: disassemble `OGC_AudioStart` and its fill in the release ELF; the SDL 1.2 ogc source is not here) | AESND | SDL 1.2 ogc port | UNKNOWN |
| SPU mix, CD audio and XA rings | MEM1 static, MEM2 heap | 48000, 65536, 384000 bytes | emulator | emulator | n/a (one thread) | none | `src/core/spu.c:31`, `:37`; `src/plugins/dfsound/dfspu.c:1386` | n/a |

## DMA and IOS (storage, input, network)

| Buffer | Region | Size | Writer | Reader | CPU-side cache op | Other side | Source | Note |
|---|---|---|---|---|---|---|---|---|
| SD read, 32-byte aligned caller buffer | caller's (CD stdio buffers, read-ahead ring, libfat) | whole sectors | IOS DMA | CPU | `DCFlushRange` before (the data buffer is an input vector: `libogc3-src libogc/wiisd.c:174`, `IOS_Ioctlv(..., 2, 1, ...)` at `:178`; flushed at `ipc.c:1125`); `DCInvalidateRange` in the reply (`ipc.c:369-377`) | IOS | `libogc3-src libogc/wiisd.c:604-605` | OK (H1, H2, H3). Caller buffers must be whole lines (H4) |
| SD read, unaligned caller buffer | IPC heap bounce `rw_buffer` | 4 KiB | IOS DMA | CPU `memcpy` into the caller's buffer | as the aligned case, on the bounce | IOS | `libogc3-src libogc/wiisd.c:549`, `:586-598` | OK |
| SD write | caller's or bounce | whole sectors | CPU | IOS DMA | `DCFlushRange` (input vector) | IOS | `libogc3-src libogc/wiisd.c:634-635`, `ipc.c:1125` | OK (H1) |
| USB storage read and write | MEM2 aligned caller buffer, else the driver's 16 KiB bounce | up to 16 KiB a transfer | IOS DMA / CPU | CPU / IOS | read: in/out vector, flushed before and invalidated after; write: input vector, flushed | IOS | `libogc3-src libogc/usbstorage.c:316-322`, `usb.c:553`, `ipc.c:1134`, `:366-374` | OK |
| libfat sector cache | UNKNOWN (how to find out: devkitPro libfat `cache.c`, which allocator) | UNKNOWN | SD / USB drivers | CPU | as SD / USB above | IOS | linked as `-lfat` (`src/wii/Makefile_Wii_common.mk:171`) | OK through IPC; buffer alignment UNKNOWN |
| CD read-ahead / decode-ahead ring | MEM2 heap | 4 chunks | read-ahead thread (`read()` into a slot) | emulator | as SD / USB above, through libfat | IOS | `src/core/cdriso.c:865`, `pf_sem` `:457`, `:624` | OK while the emulator never reads a slot before `pf_sem` says it is done |
| DVD read bounce | MEM1 static, 32-byte aligned | `DI_SECTORS` x 2048 | DI DMA (registers written directly) | CPU `memcpy` | `DCInvalidateRange` before the read only | DI | `src/wii/fileBrowser/fileBrowser-DVD.c:120`, `:159`, `:275` | suspect (low, H2): no invalidate after the DMA; the bench Wii's drive is broken, so untested there |
| USB HID IOS buffers (`iosAlloc`) | IPC heap | 32-512 bytes | IOS / CPU | CPU / IOS | through IPC; `DCFlushRange` of the PS3 and GC command buffers (`KernelHID.c:464`, `:1106`, `:1123`, `:1157`) | IOS | `src/wii/HidController/KernelHID.c:239-294` | OK |
| `HID_Packet` (HID thread to emulator) | MEM2 fixed HID region (`HID_MEM2_PACKET_ADDR`) | one report | HID thread: `memcpy` + `DCFlushRange` (`KernelHID.c:1138-1139`, `:1216-1217`) | emulator (`PADReadGC.c`) | `dcbi` of the first two lines on first use, and of each new line (`PADReadGC.c:228-233`, `:254`) | none: both sides are the CPU | `src/wii/HidController/` | suspect (H3/H4 by design): a Nintendont leftover from when IOS wrote this. `dcbi` drops dirty data: the first-use `dcbi` can drop the zeros of `memset(HID_BUF_LO, 0, ...)` (`KernelHID.c:310`) and expose the previous app's bytes. Guest-visible only with a USB HID pad |
| HID config file | MEM2 fixed region (`HID_MEM2_CFG_FILE`) | file size | `fread` | CPU | `DCFlushRange` after the read | none | `src/wii/HidController/PADReadGC.c:178-186` | OK (not needed, harmless) |
| Wii U GamePad state (`wiidrc`, vWii) | IOS memory (0x938B....) | 4-9 bytes | IOS | CPU | `DCInvalidateRange` before each read | IOS | `deps/wiidrc/source/wiidrc.c:24-130` | OK (we never write there) |
| Network (`net_*`, lwIP pbufs, SMB cache blocks) | MEM1 | SMB 16 x 16 KiB | IOS `/dev/net` | SMB pump thread | UNKNOWN (how to find out: `libogc3-src libogc/network_wii.c`, how `net_recv` passes the buffer to IOS) | IOS | `src/wii/fileBrowser/smb2dev.c:1604` | UNKNOWN |
| NAND reads (Mii database, SYSCONF) | caller's | file size | IOS | CPU | UNKNOWN (how to find out: alignment of the buffers `players.c` passes to `ISFS_Read`) | IOS | `src/features/players/players.c` | UNKNOWN |
| HBC agent file transfers | agent pool | 32 KiB | network / CPU | card | UNKNOWN (agent source `deps/hbc_agent/channel/channelapp/source/devstream.c`) | IOS | hbc_agent | UNKNOWN |
| HBC crash block (`HBC_CRASH_ADDR`) | low MEM1 | `sizeof(hbc_crash_block)` | WiiStation on a crash | the next boot | `DCFlushRange` after writing (`ws_crash.c:94`); `DCInvalidateRange` before reading (`play_log.c:492`) | survives a reset | `src/wii/ws_crash.c`, `src/wii/play_log.c` | OK |
| Memory-card images | MEM2 fixed (`MCD1_LO`, `MCD2_LO`) | 128 KiB each | emulator (SIO) | card writer thread, then libfat | n/a between threads; IOS side as SD / USB | IOS | `src/core/sio.c` (`mcdw_sem` `:469`, `:478`) | OK |
| PS1 BIOS image | MEM2 fixed (`PSXR_BUF_LO`) | 512 KiB | `fread` at load | CPU (core) | as SD / USB | IOS | `src/wii/MEM2.h:62` | OK through IPC. Guest-visible at boot, so keep it on this list when chasing #76 |

## Locked-cache DMA (`LockedCache`, off by default)

| Buffer | Region | Size | Writer | Reader | CPU-side cache op | Other side | Source | Note |
|---|---|---|---|---|---|---|---|---|
| Main memory side of `lc_store` | any | whole lines | LC DMA | CPU / GP | `DCInvalidateRange` of the destination before the DMA | LC DMA | `src/wii/lc.c:193-199` | OK (H3 handled); destination must be whole lines (H4) |
| Main memory side of `lc_load` | any | whole lines | CPU | LC DMA | `DCFlushRange` of the source before; the async path uses `DCStoreRange` (`lc.c:265`) | LC DMA | `src/wii/lc.c:201-207` | OK |
| OpenGX texture rows through the LC (`tile_via_lc`) | texture pages | a row of 4x4 blocks | LC DMA (`lc_store`) | GP | as `lc_store` | GP | `deps/opengx/gc_gl.c:2563-2564` | OK |

## Code (instruction cache)

| Buffer | Region | Size | Writer | Reader | CPU-side cache op | Other side | Source | Note |
|---|---|---|---|---|---|---|---|---|
| Lightrec code buffer | MEM1 static `code_buffer_mem1` | 2 MiB | GNU Lightning (CPU stores), on the emulator or the JIT queue thread | CPU instruction fetch | after each block: `DCFlushRange` + `ICInvalidateRange` of the block (`lightrec_code_inv`, `src/core/lightrec.c:640-644`, called at `deps/lightrec/lightrec.c:1282-1283`; both emit paths go through `lightrec_emit_code`, `:1609`, `:1981`) | I-cache | `src/core/lightrec.c:154` | **coherency suspect** (low, H5): (1) Lightning's own `jit_flush` does nothing in this build: `__clear_cache` compiles to no code, and `_emit_code` only calls `sysconf` (release ELF, call at 0x803de8b4); the only `icbi` in the ELF is in libogc's `PPCICacheInvalidate`. (2) libogc v3's `ICInvalidateRange` is an `icbi` loop with no `sync` or `isync` after it (`libogc3-src tuxedo/cache.c:30`; ELF 0x8035ed58-0x8035ed7c). Whether the 750CL needs them here: UNKNOWN |
| Old dynarec code (`Core = 2`) | MEM2 heap | `RECMEM_SIZE` | CPU | I-cache | `DCFlushRange` + `ICInvalidateRange` | I-cache | `src/core/ppc/pR3000A.c:3622-3623` | as above |
| PS1 cache-isolation save (`cache_buf`) | MEM1 static | 64 KiB | CPU | CPU | n/a | none | `src/core/lightrec.c:218`, `:542-544` | n/a (listed because it is guest RAM state the BIOS touches) |

## Rings and hand-offs between threads

One core, so a thread sees every other thread's writes through the same cache: no cache operation
is needed, and a flush or `dcbi` here is a leftover (see `HID_Packet`). What matters is the lock or
signal. Threads and priorities: [THREADS.md](THREADS.md).

| Buffer | Writer | Reader | Sync | Source |
|---|---|---|---|---|
| DSP sound ring | emulator | AESND voice callback (interrupt) | fill and play counters | `src/plugins/dfsound/cube.c:168`, `:291` |
| SDL audio | SDL audio thread (`SOUND_FillAudio`) | AESND | SDL audio mutex | `src/plugins/dfsound/sdl.c` |
| CD read-ahead / decode-ahead ring | read-ahead thread | emulator | `pf_sem` | `src/core/cdriso.c:457`, `:624` |
| Log writer queues | emulator (`q_put`, interrupts off) | log writer `logw` | queue counters, `log_kick` | `src/wii/play_log.c:90` |
| Memory-card writer | emulator (marks a card) | card writer | `mcdw_sem` | `src/core/sio.c:469`, `:478` |
| JIT queue jobs | emulator | JIT queue thread | `jq_mutex`, `jq_alloc_mutex`, `jq_work`, `jq_done` | `deps/lightrec/lightrec.c:2408-2411` |
| SMB cache blocks | SMB pump | emulator (`smb2dev_cread`) | `cache_lock`, `work_cond`, `done_cond` | `src/wii/fileBrowser/smb2dev.c:197-199` |
| `HID_Packet` | HID reader thread | emulator | none (flush and `dcbi`, see above) | `src/wii/HidController/` |
| Mii heads | players reader | menu | polled every 5 ms (THREADS) | `src/features/players/players.c` |
| Cover slots | cover worker | menu | `covLock` | `src/features/cover_art/cover_cache.c:41` |
| Unlock-picture jobs | emulator | unlock writer | semaphore `wake` | `src/features/achievements/ach_shot.c:255` |
| RetroAchievements requests | emulator / menu | RA HTTPS thread | condition `wake` | `src/wii/ra_transport.c:502` |

## Open items

- Coherency suspects, most likely first (none tied to a seen bug; #76 was a Wii Remote, not a cache bug): the efbSync snapshot and mini-copy blocks (H3; the only
  GP-written buffer found that reaches guest state and has no invalidate before its first copy),
  then the JIT's I-cache sequence (H5). None is proven. A local-LLM panel (2 models, 2026-12-20)
  ranked efbSync first; both noted that the JIT suspect would depend on the I-cache, which a data
  memset does not touch. Whether efbSync is active in a given chain is not checked: its perf.log efb counters would say. A
  test per suspect: add the missing operation (`DCInvalidateRange` right after each new block, as
  `gpuPlugin.c:3064`; `sync; isync` after `ICInvalidateRange`) and run a chain on LRWii
  with `scripts/vsig_cmp.py`.
- Does the 750CL load cache lines speculatively (a load after an unresolved branch)? If it does,
  "invalidate before the DMA only" (the DVD bounce) is not enough. UNKNOWN (how to find out: the
  750CL user manual, or `hwfacts.py find speculative`).
- Is the BTIC or the instruction queue a risk without `isync` after `icbi` on the 750CL? UNKNOWN
  (750CL user manual, instruction cache section).
- AESND's mix output and the AI DMA; the SDL audio buffer; network, NAND and HBC agent buffers;
  libfat's sector cache: cache handling not traced (rows above say where to look).
- Whether any buffer a device writes is not a multiple of 32 bytes (H4): checked for the rows
  marked OK only.
