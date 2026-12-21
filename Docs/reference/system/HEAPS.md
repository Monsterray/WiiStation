# Heaps, pools and big static arrays

Every allocator WiiStation uses, every pool carved out of one, and the static arrays that take
most of MEM1. Per row: where it lives, how big it is, where it is made, when it is freed, how
perf.log shows it, and what happens when it is full. The overview of MEM1 and MEM2 is in
[MEMORY_MAP.md](MEMORY_MAP.md); buffers another agent reads or writes are in [BUFFERS.md](BUFFERS.md).

Checked 2026-12-20 against `develop` 85409af0 and the release ELF built 2026-12-20 01:48
(`powerpc-eabi-nm -S`). Rules for adding rows: [README.md](README.md).

## The allocators

| Name | Region | Size (fixed or max) | Made at | Freed | perf.log | When full |
|---|---|---|---|---|---|---|
| newlib `malloc` / `memalign` | MEM1 only (libogc v3 Arena1). `MALLOC_MEM2 = 0` keeps it out of MEM2 (`src/wii/GamecubeMain.cpp:99`) | MEM1 left after the ELF (about 12.3 MB of the ELF is code, data and BSS: MEMORY_MAP section 2); lowest free seen on the bench Wii 1600 KB (MEMORY_MAP) | libogc start-up | per caller | `ram: mem1_free_kb`; `mem2map: mem1_min_kb malloc_used_kb malloc_arena_kb`; `gameclose: mem1_free_kb malloc_used_kb` (`src/wii/perf_prof.c:2512`, `:2531`, `:1837`) | returns NULL. GNU Lightning does not check its allocations (MEMORY_MAP), so the rule is: nothing that grows with a game allocates here |
| MEM2 general heap `gx_mem2_heap` (`_mem2_malloc`, `_mem2_memalign`, `_mem2_calloc`, `_mem2_realloc`, `_mem2_strdup`) | MEM2, from `NEW_MEM2_LO` + 2 MiB to 1 MiB under the top libogc reports | top - (0x901E0000 + 2 MiB) - 1 MiB: 47.0 MiB when the top is 0x933E0000 (python, 2026-12-20) | `gx_init_mem2`, `src/wii/mem2_manager.c:104` (libogc `__lwp_heap`, 32-byte pages) | per caller (`_mem2_free`, `mem2_manager.c:174`) | `ram: mem2=used/totalKB peak= fails= heap_ok=` (`perf_prof.c:2512`; `heap_ok` walks every block: `gx_mem2_check`, `mem2_manager.c:280`); `gameclose: mem2_used_kb` | returns NULL and counts `mem2_alloc_fails` (`mem2_manager.c:123`). `_mem2_memalign` ignores its `align` argument: every block is 32-byte aligned, never more (`mem2_manager.c:116-121`) |
| Fixed MEM2 regions (`src/wii/MEM2.h`) | MEM2, 0x90080000 to `NEW_MEM2_LO` 0x901E0000 | 1408 KiB: card 1 128 KiB (`MEM2.h:18`), card 2 128 KiB (`:23`), HID buffer 128 KiB (`:28`), SPU buffer 512 KiB (`:43`), PSX BIOS image 512 KiB (`:62`) | compile time | never | none | cannot fill: fixed size |
| libogc Arena2 window | MEM2, 2 MiB from `NEW_MEM2_LO` (0x901E0000-0x903E0000) | 2 MiB | `mem2_manager.c:95-103` (`SYS_SetArena2Lo/Hi`) | never | `mem2map: arena2_used_kb=N of M` (`perf_prof.c:2531`) | `SYS_AllocArena2MemLo` callers get NULL. Users: libogc itself; the HBC agent's lasting stacks, taken from the top (`deps/hbc_agent/sdk/hbc_agent/agent.c:1017-1046`); the Wii Remotes' command queues, 108 KB from the top (`src/wii/wpad_queue.c:60-75`, issue #40) |
| Gap under the IPC buffer | MEM2, from the heap's end to the top libogc reports | 1 MiB (`mem2_manager.c:104`, the `- 1024 * 1024`) | `gx_init_mem2` | never | `mem2map: heap_end_gap_kb` | unused on purpose (comment at `mem2_manager.c:80-93`: network, USB and Wii Remotes were "iffy" with less) |
| IPC heaps (`iosCreateHeap`) | MEM2, inside libogc's IPC buffer (0x933E0000-0x93400000, `rvl.ld`; `IPC_GetBufferLo` 0x933E3000 on both dev Wiis: MEMORY_MAP) | WiiStation makes one: 32 KiB for USB HID (`src/wii/HidController/KernelHID.c:238`, `USB_HEAPSIZE` at `:146`); libogc makes its own (SD `rw_buffer` 4 KiB: `libogc3-src libogc/wiisd.c:549`) | `iosCreateHeap` (`libogc3-src libogc/ipc.c:742-743`) | never | `mem2map: ipc=lo-hi` (the words at 0x80003130/0x80003134) | `iosAlloc` returns NULL. How full it gets: UNKNOWN (how to find out: sum the `iosCreateHeap` sizes in the libogc v3 source and WiiStation, compare with 0x1D000 bytes) |
| Lightrec code pool (TLSF) | MEM1, over the static `code_buffer_mem1` | 2 MiB (`LIGHTREC_CODE_SIZE`, `src/wii/MEM2.h:56`; buffer `src/core/lightrec.c:154`), as 8 zones of 256 KiB, each its own TLSF pool (`CODE_ZONES`, `deps/lightrec/lightrec.c:1109`; issue #83) | `deps/lightrec/lightrec.c:2759` (`tlsf_create_with_pool` per zone), at each `lightrec_init` | the whole pool at each init; a whole zone at a zone change; single blocks when Lightrec removes them | `jitcode: bytes cleans fails zmoves zblocks zkb zhot_kb marks zspills`, `jitfull: free pieces largest ask` (`perf_prof.c:2400`, `:2429`); `mem2map: lightrec_code_kb peak of` | new code goes to the current zone; when its code plus the reservations of queued compiles would pass `CZ_MAX` (`JQ_CODE_MAX` 1664 KiB / 8 = 208 KiB; `lightrec.c:129`, `cz_make_room` `:1236`, called from `jq_make_room` `:2410` and `jq_queue`), `cz_advance` (`:1196`) moves to the zone with the most room or, when none has 26 KiB, frees every block of the zone with the least code entered since the cold mark (`blockcache.c:192`, `:225`, `:249`). A compile that finds no piece in its zone takes one in another (`lightrec.c:1364`); only when every zone fails, the old ladder (another zone, then blocks compiled 4 s, 1 s, 250 ms ago, then all but the current block; `:1275`), then the block is interpreted (`:1376-1380`); never crashes. Before #83 the clean freed "compiled over 4 s ago", which dropped every hot block at once (Spyro 2, LRWii 2026-12-20: 890 KiB, 4 frames of 85 ms) |
| Lightrec MEM2 pool `lr_pool` (TLSF) | MEM2, one block of the general heap | 4 MiB (`LR_POOL`, `src/core/lightrec.c:39`); Lightrec's part capped at 3 MiB (`perf_prof.c:2543`) | `src/core/lightrec.c:131-133` | UNKNOWN (how to find out: read `src/core/lightrec.c` around `lr_pool_mem` for a `_mem2_free`) | `lrmem: dyn_kb peak_kb of cleans fallbacks pool_calls pool_us` (`perf_prof.c:2542`) | falls back to the general MEM2 heap and counts `fallbacks` (`src/core/lightrec.c:60-72`) |
| Lightrec state and code LUT | MEM1 (`malloc`) | `sizeof(*state)` + `CODE_LUT_SIZE` x 4 (about 2.5 MB: MEMORY_MAP) | `deps/lightrec/lightrec.c:2563-2570`, `:2624` | never: kept and handed to the next init (`:2715`, `:2747`) | not printed by name (`lightrec_state_bytes`, `deps/lightrec/lightrec.c:93`) | allocated once at the first game; a NULL there stops Lightrec (UNKNOWN what the user sees: read `lightrec_plugin_init`) |
| Font glyph heap `GXtexCache` | MEM2, one block of the general heap | sized to the font: about 106 KB (En.dat) to 7.6 MB (GB2312); at most `CN_FONT_SIZE` 9 MiB (`MEM2.h:36`) | `src/ui/libgui/IPLFont.cpp:128-147` (`__lwp_heap_init` over the block) | when the font is reloaded (`IPLFont.cpp:252`) | none | stops loading glyphs and keeps those read (MEMORY_MAP section 3) |
| VM pages (`VM_Init`) | MEM1 (`memalign`) plus a backing store through `AR_*` | 256 KiB of pages (`src/wii/vm/vm.c:237`), 1 MiB virtual (`src/wii/GamecubeMain.cpp:1708`); page table `virt_map` 128 KiB static (`vm.c:41`) | `GamecubeMain.cpp:1708`, also `src/ui/menu/SettingsFrame.cpp:628` | `VM_Deinit` at exit | none | UNKNOWN (how to find out: what uses `mmap` on the Wii build, and where libogc v3's `AR_*` puts the backing store) |
| `usb2storage` heap | MEM2 Arena2 top | 128 KiB + 4 KiB (`src/wii/utils/usb2storage.c:77`, `:103`) | `USB2CreateHeap` | never | none | not built: no `usb2storage` symbol in the release ELF (2026-12-20) |

## Consumers of the MEM2 general heap

All take blocks from `gx_mem2_heap` (row above); a failure is a NULL and a `fails` count.

| Name | Size | Made at | Freed | perf.log | When the block is missing |
|---|---|---|---|---|---|
| OpenGX texture pages (`ogx_tex_alloc`) | 128 KiB per 256x256 RGB5A3 page and as much for its semi-transparent copy; 14-29 live in a game, 2.8-5.9 MB (MEMORY_MAP) | `deps/opengx/gc_gl.c:2016-2018` | when the texture is deleted | `texmem: live data_kb semi_kb ... atfail:` (`perf_prof.c:2552`) | sets `ogx_tex_alloc_failed`; GlesGpu flushes its texture cache at the next present and rebuilds from VRAM (`gc_gl.c:2008-2011`) |
| XFBs (3) | `VIDEO_GetFrameBufferSize` each: 1.8 MB together, PAL 2.1 MB (MEMORY_MAP) | `src/ui/libgui/GraphicsGX.cpp:549` | never | none | falls back to `SYS_AllocateFramebuffer` (MEM1) (`GraphicsGX.cpp:550`) |
| CD stdio buffers (`setvbuf`) | `CdBuffer`: 16, 64 or 256 KiB each (`src/core/cdriso.c:255-259`); at most `CD_MAX_STDIO_BUFS` = MAXTRACKS + 3 (`:249`) | `src/core/cdriso.c:267` | after every handle that used one is closed (`cd_release_stdio_buffers`, `cdriso.c:287-292`) | none | the FILE keeps newlib's default buffer |
| CD read-ahead / decode-ahead ring and stack | 4 chunks of max(32 KB, `CdBuffer`) for a raw image (MEMORY_MAP); stack 16 KiB (raw) or 64 KiB (compressed) | `src/core/cdriso.c:865` (ring), `:900` (stack) | `pf_free` (`cdriso.c:575-598`), from `pf_stop`, `ISOclose`, `ISOopen` | none | no read-ahead: the emulator reads itself |
| CHD hunk buffer and libchdr allocations | `hunkbytes x ways` (`cdriso.c:1819`); libchdr through `cdriso.c:610`, `:694`, `:718` | `cdriso.c:1819` | at image close | none | the image does not open |
| PBP / CBN index tables | `(index_len + 1)` entries | `cdriso.c:1599`, `:1717`, `:1749` | at image close | none | the image does not open |
| Subchannel cache | `SUB_CACHE_BYTES` 48 KB (`src/features/disc/sub_cache.h:15`) | `cdriso.c:1924` | UNKNOWN | none | UNKNOWN |
| XA ring `XABuf` | 384000 bytes (`XABUF_SIZE` = 48000 x 4 x 2, `src/plugins/dfsound/dfspu.c:1372`) | `dfspu.c:1386`, once | never | none | XA audio is not played (UNKNOWN: read `dfspu.c:1386`) |
| EFB snapshots and the mini copy (efbSync) | `GX_GetTexBufferSize` of the copy (RGB565 + Z8) | `src/plugins/gpu/gles/efbSync.inc:315`, `:327`, `:600`, `:612` | only when a bigger one is needed (`:319`, `:604`, `:611`); kept across games (`efb_reset`, `:1028`) | none | the sync is skipped for that read (`return 0`) |
| Overlay EFB save and scratch | `GX_GetTexBufferSize(640, 576, RGBA8)` each, 1.4 MB (MEMORY_MAP) | `src/plugins/gpu/gles/gpuPlugin.c:3060` (`ovl_buf`), `:3163` (`ovl_tmp`) | never | none | no overlay is drawn |
| Sub-texture cache tables | `CSUBSIZES` entries per slot | `src/plugins/gpu/gles/gpuTexture.c:443`, `:449` | UNKNOWN | `texmem: subcache max wraps` | UNKNOWN |
| Save-state scratch (GPU, SPU, picture) | `sizeof(GPUFreeze_t)`, the SPU freeze, 36 KB picture | `src/core/misc.c:632`, `:854`, `:878`, `:1033`, `:1062` | after the save or load | none | the save or load fails (MEM1 is not used: 2026-10-13 note at `misc.c:878`) |
| Old dynarec (`Core = 2`) | `RECMEM_SIZE` (`RECMEM2_SIZE` 10 MiB, `src/core/ppc/pR3000A.h:43`) + 2 MiB + 512 KiB | `src/core/ppc/pR3000A.c:66-70` | at core shutdown | none | the core does not start |
| Achievements | badges 32 x `ACH_BADGE_BYTES` (`ach_badge.c:43`, "256 KB"); rcheevos past 1 MiB of MEM1 (`ws_rc_mem.c:22`, `:32`); curl and Mbed TLS (`src/wii/ra_transport.c:273-276`); unlock pictures (`ach_picture.c:46-47`); unlock-shot arena and PNG (`ach_shot.c:206`, `:268`); leaderboards (`ach_boards.h:25`) | as listed | per feature | none | per feature (UNKNOWN in detail) |
| Menu pictures | cover art (`src/features/cover_art/cover_art.c:119` and `CA_MALLOC`), cursor (`src/ui/libgui/CursorManager.cpp:154`), save-state pictures (`src/ui/menu/StatePic.cpp:71`, `:125`, `:250`), Mii coins and list (`src/features/players/players.c:122`, `:197`), unlock picture textures | as listed | when the page or cache drops them | none | the picture is not shown |
| Chain list, autoinput script | `CHAIN_MAX` 64 entries (`GamecubeMain.cpp:1185`, made at `:1311`); `AUTOIN_MAX` lines (`src/wii/PadWiiSX.c:330`, `:384`) | as listed | never | none | the chain or script does not run |
| Debug-build buffers (`PERF_PROF`) | frame records, CD log, vblank timeline and vsig, audio queue (`src/wii/perf_prof.c:1352`, `:1410`, `:1611`, `:1613`, `:1650`); log writer queues (`src/wii/play_log.c:518`); hprof histogram (`src/wii/hprof.c:317`); state tool snapshots (`src/wii/statetool.cpp:97-126`) | as listed | never | `logw: text_drops job_drops` for the log queues | that probe is off |

## Big static arrays (MEM1)

From `powerpc-eabi-nm -S --size-sort build/WiiSXRX_Release.elf` (2026-12-20 01:48). These never
move and are never freed. Sizes in bytes as `nm` prints them (converted with `-t d`).

| Symbol | Bytes | What | Defined at |
|---|---|---|---|
| `psxM_buf` | 2228224 | PS1 RAM (2 MB) plus the parallel-port and scratchpad windows | `src/core/psxmem.c:80` |
| `globalVram` | 2101311 | PS1 VRAM, shared by every GPU plugin | `src/plugins/gpu/lib/gpulib.c:234` |
| `GXtexture` | 2097152 | the soft plugins' frame texture and OpenGX's movie and 24-bit textures | `src/plugins/gpu/soft/drawGX.c:75` |
| `code_buffer_mem1` | 2097152 | Lightrec's code (the TLSF pool above) | `src/core/lightrec.c:154` |
| `psxMemRLUT`, `psxMemWLUT` | 262144 each | read and write address lookup tables | `src/core/psxmem.c:91-92` |
| `texturepart` | 262144 | GlesGpu's CLUT expansion staging buffer | `src/plugins/gpu/gles/gpuTexture.c:224` |
| `memb_mem_pool_pbufs` | 205440 | lwIP packet buffers | libogc v3 lwIP (UNKNOWN file) |
| `s_mainStack` | 131072 | the main (emulator) thread's stack | libogc v3 start-up (UNKNOWN file) |
| `semiTransBuf` | 131072 | OpenGX semi-transparent texture scratch | `deps/opengx/gc_gl.c:2077` |
| `stack` (RA) | 131072 | the RetroAchievements HTTPS thread's stack | `src/wii/ra_transport.c:500` |
| `virt_map` | 131072 | VM page table | `src/wii/vm/vm.c:41` |
| `stream_buffer` | 73728 | AESND's per-voice DSP stream buffers (32 voices x 2 x 1152) | `libogc3-src libaesnd/aesndlib.c:240` |
| `ram_block` | 65552 | a libogc v3 memory pool (uIP `memr.c` or lwBT `btmemr.c`) | UNKNOWN (how to find out: `nm -l` on the release ELF) |
| `CDDABuf` | 65536 | CD audio ring | `src/core/spu.c:37` |
| `cache_buf` | 65536 | the PS1 cache-isolation save of RAM's first 64 KiB | `src/core/lightrec.c:218` |
| `pSpuBuffer` | 48000 | SPU mix buffer | `src/core/spu.c:31` |
| `efb_cpu`, `efb_gx` | 16384 each | efbSync's per-tile write stamps | `src/plugins/gpu/gles/efbSync.inc:73-74` |
| `g_perf` | about 0.11 MB (MEMORY_MAP) | the profiler's counters: debug builds only | `src/wii/perf_prof.c` |

The GX FIFO is not static: `memalign` in MEM1, 256 KiB at boot (`GXFIFO_BIG`, `GraphicsGX.cpp:590`,
`:652`) and 64 KiB on demand (`:623`), never freed (`:586`). The DSP sound ring is 8 x 4608 bytes
of MEM1 `memalign` (`src/plugins/dfsound/cube.c:62`, `:205`). The SMB cache is 16 x 16 KiB of MEM1
`memalign`, never freed (`src/wii/fileBrowser/smb2dev.c:88`, `:1604`). Thread stacks: THREADS.md.

## Open items

- The IPC buffer's fill (how much of 0x933E3000-0x93400000 `iosCreateHeap` takes): not measured.
- When `lr_pool`, the subchannel cache and the sub-texture tables are freed:
  not traced (the rows say where to look).
- `ram_block`, `memb_mem_pool_pbufs`, `s_mainStack`: owning libogc v3 file not confirmed.
- What uses `VM_Init`'s pages on the Wii, and where libogc v3's `AR_*` keeps the backing store.
- Whether a block freed by one chained game and taken by the next carries dirty cache lines into a
  buffer a device writes (BUFFERS.md, "coherency suspect" rows): not measured.
- A per-consumer peak for the MEM2 heap (today only the total peak: `ram: peak=`).
