# WiiStation backends: where each one plugs in

WiiStation is PCSX-ReARMed's core with Wii front ends. Every emulated device is a
"backend" behind a table of function pointers, but the tables were added at different
times and are wired three different ways. This page says, per backend, what the table
is, where the choice is made, and what a new implementation has to provide. Read it
before touching any of them; the traps at the end cost real sessions.
Which thread each part runs on, its priority and the locks it shares: [THREADS.md](system/THREADS.md).

| Backend | Vtable | Chosen by | Implementations |
|---|---|---|---|
| CPU core | `R3000Acpu` (`r3000a.h`) | `psxCpuSelect()` in `r3000a.c`, from `Config.Cpu` (`Core` setting) | interpreter (`psxinterpreter.c`), Lightrec (`deps/lightrec/` + Wii adapter `lightrec.c`), old PPC dynarec (`src/core/ppc/`) |
| GPU | `gpu_t` (`gpu.h`) | `setGpuPlugin()` in `src/wii/GamecubeMain.cpp`, from `gpuPlugin` setting | Soft Fast (`src/plugins/gpu/lib/oldGpu.c`), Soft Timed (`src/plugins/gpu/soft/`), OpenGX (`src/plugins/gpu/gles/`, renders through `deps/opengx`). Both soft front ends draw through one of two pixel pipelines, chosen per command list by `SoftGpuMode`: `primTableAcc` (`src/plugins/gpu/soft/acc.c`, Accurate / Hi-Fi, Mednafen's rules, PS1-identical on ps1-tests) or `primTableJ` (`soft.c`/`prim.c`, P.E.Op.S., Fast) |
| SPU | PCSX plugin API (`SPU_*` pointers in `plugins.h`) | fixed: `DFSOUND_PLUGIN` slot in `src/wii/GamecubePlugins.h`, resolved by name in `src/wii/plugins.c` `LoadPlugins()` | dfsound (`src/plugins/dfsound/`) |
| CD-ROM | PCSX plugin API (`CDR_*`) | fixed: `CDR_ISO_PLUGIN` slot | cdriso (`cdriso.c`: .cue/.bin, .ccd/.img/.sub, .toc, .mds/.mdf, .iso or bare .bin, .pbp, .cbn/.cbin, .chd, PS-X .exe; the formats and their limits are in the user README). One read-ahead thread (`pf_*`, `CdPrefetch`; priority 66 for raw images, above the emulator because it only issues reads, and 48, below it, when it decodes: [THREADS.md](system/THREADS.md)) reads raw images ahead and, since 5.13.0, decodes the next PBP/CBN blocks and CHD hunks ahead with its own FILE, z_stream and chd_file; never for `smb:` or `dvd:` |
| Pad | PCSX plugin API (`PAD1_*`, `PAD2_*`) | fixed: `SSS_PAD1_PLUGIN`/`SSS_PAD2_PLUGIN` slots | SSSPSX (`src/wii/PadSSSPSX.c`); `PadWiiSX.c` keeps the scripted-input parser both use |
| Host input | `controller_t` (`src/wii/gc_input/controller.h`) | auto-assign or the `PadType*`/`PadAssign*` settings | GameCube pad, Wiimote variants, Classic, Wii U Pro/GamePad, HID |
| Menu font | `.dat` glyph files (`src/ui/libgui/IPLFont.cpp`) | `MenuFont` setting, else per-language file, else built-in `release/sd/wiistation/fonts/En.dat` | `release/sd/wiistation/fonts/*.dat`, made by `scripts/genfont.py` |
| Network share | newlib device `smb:` (`src/wii/fileBrowser/smb2dev.c`) | `smbipaddr`/`smbsharename` settings; mounted by the network thread (`fileBrowser-SMB.c`) | libsmb2 v6.0.0 (`deps/libsmb2`, SMB2/3), built by `deps/libsmb2/Makefile.wiistation`; patches below |
| DVD | newlib device `dvd:` (`src/wii/fileBrowser/fileBrowser-DVD.c`) | Load from DVD mounts the disc in the drive, again each time unless a game from it is loaded | libiso9660 (vendored: `src/wii/fileBrowser/iso9660.c`, libogc2 2026, patches marked `WiiStation`) over WiiStation's own drive reader in `fileBrowser-DVD.c` (direct DI registers with AHBPROT, 0xD0 then 0xA8, every wait bounded; libdi only for DI_Init/DI_Mount/DI_Identify); a spin-up that times out is broken off and the drive reset (HW_RESETS bit 10), as IOS otherwise stalls every request behind it; no CD read-ahead thread (libiso9660 has no lock) |
| Settings | `OPTIONS[]` table in `GamecubeMain.cpp` | `settings.ini` (was settingsRX2022.cfg) (see `SETTINGS.md`) | one table, integers and quoted strings |

## libsmb2 patches (deps/libsmb2)

The tarball of tag v6.0.0, unpacked, with these changes (each marked `WiiStation patch`). An
update must keep them: libsmb2's own Wii port had never run.

- `include/portable-endian.h`: the Wii, GameCube and Wii U use the big-endian branch (they
  were in the little-endian list, so every SMB field went out byte-swapped).
- `lib/compat.h`, `lib/compat.c`: every socket call goes through a wrapper with POSIX
  results (libogc's `net_*` return -errno; its sockets are IOS handles, not newlib file
  descriptors, so `close`/`fcntl`/`read`/`write` on them did nothing). `connect` blocks
  (IOS has no `getsockopt(SO_ERROR)`); `poll` calls `net_poll` directly; `readv` reads
  straight into the caller's buffers, at most 16 KB per call (libogc copies each through
  its 64 KB network heap, and a 128 KB read failed there with -22; plain TCP is 30% faster
  at 16 KB than at 4 KB and no faster above, hbc-reborn's tests/netblock), and drains
  while IOS has data. Counters for the perf report (`smb2_wii_count`), and the polls of 20 ms
  and more with their event sets (`smb2_wii_slow`, perf.log `smbpoll:`). Because `connect` blocks,
  libsmb2's POLLOUT polls (the one on the "connecting" socket, and any with a request queued)
  return at once: on an established socket IOS answers POLLOUT at once (wii-bench fact
  net-ios-tcp.poll.established-idle). Long polls in the synchronous calls are POLLIN waits for
  the server's reply (smb_gol on the LRWii, 2026-12-12: none of 20 ms or more in one run, 13 in
  another, 0.46 and 0.75 s the longest).
- `lib/sync.c`: the poll error says its errno.

## libchdr patches (deps/libchdr)

- `include/libchdr/wii_alloc.h` (new), forced into every source by `Makefile.wii`
  (`-include`): `malloc`/`calloc`/`realloc`/`free` become `chdr_malloc` etc., defined in
  `cdriso.c` on the MEM2 heap (MEM1 only if MEM2 is full; `chdr_free` tells them apart by
  address). A CHD's map, hunk cache and codec state are 0.4-0.8 MB per open file, and the
  decode-ahead thread opens a second one (2026-10-13: 300 KB of MEM1 left on the bench Wii,
  save states failed).
- `deps/libchdr/src/libchdr_chd.c` `zstd_codec_init`: `ZSTD_createDStream_advanced(chdr_zstd_mem)`, as zstd
  allocates with its own malloc otherwise.
- `Makefile.wii`: the objects depend on `wii_alloc.h` and the makefile too, so a change to
  either rebuilds them (a stale archive links silently).

## Upstream status (2026-11-03)

Read from `gh api` on 2026-11-03. The Lightrec sync text is under "How each choice is made" below.

**Lightrec (pcercuei/lightrec).** Upstream HEAD is 4a428f5; we are at a7464cc, 10 commits behind:
- 441a540 Move CP2 regs to their own struct
- 0bcc2e9 Replace the `.cop2_op` callback with `.cop2_hdl`
- 74ca705 regcache `lightrec_unload_caller_saved_regs()`
- 853d0c8 Generate faster C calls to GTE handling functions
- bea9196 Drop the workaround for MIPS in `rec_cop_CP2()`
- b6c6a57 Handle a load target register write in a load delay
- 06ba761 Fix JR->J conversion switching memory segments
- 68af875 COPYING: LGPL 2.1 text
- 4885d60 Drop useless load delays for local branches
- 4a428f5 Allocate the state struct at +0x400 bytes above dcache alignment

The CP2 changes (441a540, 0bcc2e9, 853d0c8) touch the adapter contract: our `lightrec.c` adapter
and the GTE glue would change with them. The WiiStation patches listed below must be kept on an
update.

**WiiSXRX_2022 (xjsxjs197).** Last merged: b004f87 (2026-09-06). Ported since: the GTE commits
8c387b8, 8950ac8, 77b4dd3 (our fe798371). Not ported (each is a hand port: our GlesGpu has
diverged):
- 4994efe opaque black pixels in MoveImage uploads (may overlap our Gex 2 opaque-upload fix,
  6cd80628; compare before porting)
- 3778ed3 GTE opcode propagation in the PPC dynarec (old dynarec, `Core=2`)
- 5dccaf5 FF7/FF9 menu display pages (`AUTO_FIX_FF7_DISPLAY_PAGE`)
- 94ebeba Dino Crisis framebuffer feedback
- 603d4e8 MGS save description feedback (touches opengx)
- f46e65f Parasite Eve II EFB clear (`AUTO_FIX_PE2_CLEAR_EFB`)
- bb4296b Dino Crisis 2 readback snapshots halved
- 1fecb9d + 4fd6a87 AITD4 framebuffer texture feedback (`AUTO_FIX_FRAMEBUFFER_TEXTURE`, 472 lines)
- 68af8a7 GLES_GPU_FIX_HISTORY.md doc

**PCSX-ReARMed.** We take parts by hand; no sync point is recorded. Upstream HEAD is 7838055
(2026-11-01).

## How each choice is made

**CPU core.** `psxCpuSelect()` is the only mapping from the setting to a core; `psxInit()`,
`psxCpuInit()` and the netplay path call it. A core implements `Init/Reset/Execute/
ExecuteBlock/Clear/Notify/ApplyConfig/Shutdown`. Lightrec's adapter (`lightrec.c`) is the
reference: it owns the MEM2 code buffer, the memory map handed to the core, the HW
read/write callbacks, the interrupt scheduling glue and the register sync in both directions.
Updating the vendored core means replacing `deps/lightrec/*` only; the adapter's contract is
`lightrec_init/lightrec_execute/lightrec_invalidate/lightrec_set_*` and has not changed
between the 2021 snapshot and upstream HEAD a7464cc (2026-09-15).

The core is synced to a7464cc since 5.2.0 (merge 87d77c4). WiiStation's own changes in
`deps/lightrec/`, which an update must keep (each is marked `WiiStation` in the source):
- `lightrec_get_map_idx`: the last matching map is tried first (hprof: 1.3% of busy time).
- `lightrec_emit_code`: code checksums for perf.log `jitcode:` (`lightrec_code_sum/bytes/shape`),
  and the compile-time probes (`lightrec_cprof`, `lightrec_jit_*_ticks`).
- Segfault exits record a site and an address (`lightrec_segv_*`) for the `fatal:` line.
- `lightrec_rw`: `META_LWU`/`META_SWU` fall back to the LWR/LWL (SWR/SWL) pair when a map's
  ops have no `lwu`/`swu` (the HW-register ops), instead of calling address 0.
- `lightrec-config.h`: `OPT_DETECT_IDLE 0` (PS1 loop timing; Docs/plans/ACCURACY.md).
- `CpuTiming` Accurate: per-opcode GTE and multiply/divide wait cycles (`optimizer.c`,
  `disassembler.h` flags, `stall_cycles` in `lightrec-private.h`, `lightrec.h`).
- `emitter.c`: each opcode's code is named (`_jit_name`) with its source line, for the
  profiler.
- `lightrec_invalidate`: the clear stops at the end of RAM's part of the code LUT (it had no
  bound: a clear near the top of RAM or a long one zeroed past the LUT into the heap);
  `lightrec_inv_clamped` counts the cut ones (perf.log `cpu: inv_clamped=`, 2026-10-24).
- `lightrec_invalidate_all`: clears only the code-LUT pages (256 entries, `LUT_PAGES`) that
  `lut_write` marked in `state->lut_dirty` (every non-NULL entry goes through it; compiled code
  and the other clears write NULL), not the whole 2.5 MB LUT in MEM1. The real BIOS's
  FlushCache (SR bit 16 back to 0, `lightrec_mtc0`) calls it many times when it starts the game:
  each whole clear was about 6 ms on the Wii, one 45-60 ms frame at the logo change in every
  real-BIOS boot (audio dry run with SoundLatency Normal; LRWii 2026-12-20). Guest-identical.
  perf.log `cpu: inv_all= inv_all_kb=` (calls, KB cleared).
- `lightrec_init`/`lightrec_destroy`: the state (2.5 MB with its code LUT) is allocated once
  and kept (`lightrec_alloc_state`). Freed and asked for again at every game switch, it found
  the heap too fragmented for one 2.5 MB block (5.7.1). The adapter stops with
  `fatal: code=0x84` if `lightrec_init` still returns NULL.
- A full code buffer (5.9.3; CTR crashed at a race's end). `get_next_block_func`: a compile
  that fails no longer exits with `LIGHTREC_EXIT_NOMEM` (that return left `curr_pc` before a
  block the first pass had already interpreted, so the PS1 ran it twice); the block is
  interpreted and compiled on a later visit. `lightrec_emit_code`: the clean frees blocks
  older than 4 s, 1 s, 0.25 s, then all but the one compiling (`lightrec_free_all_blocks_except`),
  until the code fits; a failed `jit_emit` frees its chunk (it leaked). Block ages use
  `lightrec_age_now()` (`age_base` in the state, kept by `lightrec_reset_cycle_count`): the
  adapter resets `current_cycle` (1/1024 cycles) every slice, so the old 1<<27 test freed
  blocks at random. A recompile clears the block's LUT range before freeing the old code.
  Counters: perf.log `jitcode: cleans= fails= reruns=` and the per-vblank signature (VSG2).
- Code zones (issue #83, 2026-12-20; `lightrec.c` `cz_*`, `blockcache.c`
  `lightrec_mark_cold_blocks`, `lightrec_zone_hot`, `lightrec_free_zone_blocks`). The age is
  the compile date, not the last use, so the old clean's "older than 4 s" was every hot block:
  in a 10-minute Spyro 2 run (LRWii, production settings) one clean at 1664 KB dropped 890 KB
  of code, all compiled again at once (4 frames of 85 ms, the sound ran dry). Now the 2 MB
  buffer is 8 zones of 256 KB, each a TLSF pool of its own (`CODE_ZONES`). New code goes to
  the current zone; when its code in use plus the reservations of the compiles queued for it
  pass `CZ_MAX` (`JQ_CODE_MAX` / 8, 208 KB), `cz_advance` takes the zone with the most room,
  or when none has `CZ_ROOM` (26 KB), the zone with the least code entered since the last
  cold mark, and frees every block in it: one whole piece comes back, so the buffer does not
  end in slivers (cold blocks freed one by one across one 2 MB pool left 412 KB in 1295
  pieces, the largest 1.2 KB, and compiles failed). The mark: in the current zone's last
  quarter, once no other zone has room, each compiled block's head LUT entry is cleared and
  its `cold` byte set (an entry already cleared by a RAM write counts as cold too: counted
  hot, an old level's dead code kept its zone and live code went instead); the next jump
  there takes the slow path, whose lookup puts the entry back, and `get_next_block_func`
  clears the byte. A compile whose zone has no piece big enough for Lightning's estimate
  takes a piece of another zone (`zspills=`) before any unplanned clean. The zone of a
  block's code is chosen on the emulator thread (at the compile or the queue), so the cleans
  do not depend on the jitq thread's speed. Dolphin, the same Spyro 2 run: worst frame after
  the intro 97 ms (jit 97) -> 34 ms, sound gaps after vblank 5000 6 (up to 90 ms) -> 2 (2
  and 4 ms), 6 cleans freeing 1122 KB of which 62 KB had been entered since the mark, 4.5 ->
  4.0 MB of code compiled in all; RAM, cycle, pc and CD signatures identical to the old
  clean for all 36000 vblanks (only `jitb`/`cleans` differ), replay3 identical. LRWii, the
  same run: frames after vblank 5000 with over 15 ms of compiling 5 (worst 89 ms, 69 ms of
  it jit) -> 0 (the most jit in one frame 13 ms), sound gaps 4 (23-42 ms) -> 0, the
  signature identical to the old clean's hardware run, and the zone counters equal to
  Dolphin's. perf.log
  `jitcode: zmoves= zblocks= zkb= zhot_kb= marks= zspills=`. The old age ladder stays as the
  last resort when an allocation fails in every zone.
- Bounded memory (2026-10-24): `memmanager.c` allocates through the adapter's
  `lightrec_host_malloc/calloc/free` (a 4 MB TLSF pool in MEM2, `lightrec.c`) and counts
  atomically (jitq's thread allocates too); Lightning gets the same pool through
  `jit_set_memory_functions`. `lightrec_bound_memory()` keeps IR + MIPS + Lightrec allocations
  (state excluded) under `LIGHTREC_DYN_MAX` (3 MB), freeing outdated blocks by age; it runs
  before each block lookup in `get_next_block_func` and in `jq_make_room`. perf.log `lrmem:`.
- The background compiler, "jitq" (try/jit-thread, 2026-10-19; `lightrec.c`, all marked
  `jitq`). A block is interpreted on its first `JitQueueAt` (2) visits; the second queues
  its compile on a thread at priority 20 (the emulator is 64), which compiles a copy of the
  block and its opcode list (`struct jitq_job`); the block is interpreted, or keeps its old
  code for a recompile, until exactly `JitDelay` (16) visits later, where the new code is
  switched in, after waiting for the thread if it is not done (a stall, perf.log
  `jitq: stalls= stall_us=`). Guest-visible = fixed by the guest: which code runs at which
  visit, which blocks a new one covers (`lightrec_install_code`, emulator only), when a
  block that stopped running gets its code anyway (1 s of guest time, `JQ_STALE`), and the
  code buffer's cleans: they follow the bytes of code in use (`MEM_FOR_CODE`, counted at
  installs and frees, limit `JQ_CODE_MAX` 1664 KB, per code zone `CZ_MAX`, above), not whether a TLSF allocation failed,
  since the thread's allocations land in any order. `realfull=` counts allocations that
  failed anyway (not guest-predictable; 0 so far). At most 768 compiles wait
  (`JQ_MAX_PENDING`); past that a block compiles on the emulator as before. Other parts:
  `lightrec_compile_block` is split into `lightrec_compile_code` (no shared state touched)
  and `lightrec_install_code`; `emitter.c` bakes `cstate->live_block` (not the copy) into
  jumps to the interpreter; `lightrec_free_block` cancels a pending compile; a tag found
  while a block waited re-arms its recompile (the LUT entry the install wrote hid it: Spyro
  spent a quarter more time in the core in Dolphin before that); a compile that finds only small pieces free tries
  `JQ_CODE_FIT` bytes before the estimate (Lightning's estimate is about 3 times the code);
  the `jitcode:` checksum is a sum over installed blocks (order-free). Lightning
  (`deps/lightning/lib/lightning.c` `_jit_emit`): a user buffer that is too small returns
  NULL instead of emitting again into it forever (`HAVE_MMAP=0`). Off: `JitDelay = 0`
  compiles on the emulator after the first pass, as before (guest identical to 5.13).
  Test only: `JitThreadTest = N` sleeps the thread N ms before each compile.
- jitq: first-run bursts (2026-11-02, Ape Escape title demo, `scripts/chains/ape_jit.txt`). The
  one visible hitch of a 322 s play session (vblanks 3234-3247, 153 ms lost, jit 58%) and the same
  event in the bench run (8773-8776, 230 ms of jit) are the demo switching to new code: about 1000
  blocks that run 16 times within 3-4 frames, queued at their second visit. Dolphin reproduces it at
  vblank 9631 with the same counts (perf.log `jitq:`, `scripts/autoinput/ape_jit_reports.txt`;
  `vtl_view.py --around`, and its `jit` column is a fair proxy in Dolphin: the compile's instructions).
  Where the emulator waits there: 441 install waits (`stall_us` 107 ms) and 576 blocks that found the
  768-job queue full and compiled on the emulator at their second visit (`cnow_us` 124 ms), then 137
  more waits. A compile is about 240 us of emulated time (Wii: stall_us / stalls = 275 us), so the
  work is about 270 ms of CPU, and there is no idle time in those frames for the thread to take it
  (the thread, priority 20, runs only while the emulator sleeps in the limiter or waits). Whatever
  keeps the guest the same cannot move it: the install visit is the guest's, a block that is hot
  by then has to have its code. What it can do is make the compile cheaper, and spread it.
  - Cheaper, guest-identical (vsig identical, base DOL against changed DOL, on replay3 (Spyro and
    Crash 3), ape_finish_lvl1 and the title demo; a temporary switch back to the old loops in one
    DOL gave the same code bytes, Spyro 6500 vblanks; `jitcode: sum=` cannot be compared between
    builds, it holds function addresses): `lightrec_early_unload` visits only the registers an opcode reads or writes
    (it looped over 34 registers with 64-bit shifts: 7% of the burst's CPU in hprof, Dolphin),
    and `lightrec_propagate_addi` takes the sum when both values are fully known (a 32-step
    bit adder before). Dolphin, title demo, 9800 vblanks: compiling 600 -> 482 ms of emulated time;
    the burst's frame 137 -> 122 ms. Left in the profile (hprof, same burst): Lightning's `_jit_update`,
    `_jit_optimize`, `_jit_reglive` (11% together), and the pool allocator and the kernel's
    interrupt-off sections it samples as (`host_malloc`/`free`/`lightning_alloc` 17%, perf.log
    `lrmem: pool_calls= pool_us=`, debug builds).
  - Lightning's own passes (try/lightning-cost, 2026-11-02; every change marked `WiiStation:` in
    `deps/lightning`, switch `JitLightning`, one bit each, default all on): the same code, byte for
    byte, from less work. (1) Emit-time liveness on demand: `_emit_code` updated `reglive`/`regarg`
    after every node (`_jit_reglive` + `_jit_update`, a forward scan per node), but only `jit_get_reg`
    and the fallbacks' register save/load read them. They now replay the updates of the nodes since
    the last label, in order, when one of those runs (`_jit_emit_sync`); a label, prolog or epilog resets
    `reglive`, so what came before it is never replayed (about 35% of the nodes are replayed, 13 syncs
    per block). (2) `jit_setup` takes the gpr/fpr register mask from one table per compile (64 class
    lookups per block before); the two patch-bit loops of `_jit_optimize` are skipped when there was no
    `jit_save` (only `jit_save` and `patch_registers` set that bit). (4) A call's effect on `reglive`
    (`_jit_reglive`, `_jit_follow`, `_jit_update`) is two masks plus the argument registers, not a loop
    over 64 registers (`jit_call_argp`). (8) `jit_follow` skips its three argument handlers: `jit_setup`
    already took every register the block names out of `regmask`, so they never fire. (16) `jit_get_reg`
    finds the free register with masks. (32) Node pools are not cleared (hprof on the Wii: `memset` was
    4.9% of the burst, 55% of it the 4 KB pool clear in `_new_pool`): `_new_node` takes the next node of the
    pool and clears only that one with 12 stores; freed nodes are reused first, as before. Also
    `functions` starts with 2 entries, not 16, and `check_block_again` tests the cheap flag first.
    Proof: `JitLightning` + 64 makes each compile emit three times (eager, lazy, eager), compares the
    bytes, and runs the old loop beside each mask (`jit_call_verify`, `free_reg_slow`, the `jit_follow`
    handlers with a change counter): perf.log `lightning2: bad= control_bad= opt_bad=` were 0 over
    3904 blocks (Ape title demo), 10030 (replay3: Spyro + Crash 3) and 11478 (finish_lvl1). `vsig_cmp.py`,
    base DOL against the changed DOL at defaults and with the self-check on: the same for every vblank
    (Ape 9799; Spyro 10798, Crash 3 10799; finish_lvl1 14399), and `jitq: delay queue_at queued installed
    cancels errs stale full pend_peak realfull fits cnow` match report by report. (`jitcode: sum=`
    cannot compare runs at all: it holds heap addresses, and the thread's timing moves them.)
    Numbers, same boot or same DOL with `JitLightning=0` against the default. Dolphin, Ape title demo
    9800 vblanks: `lightning: emit_us` 1134 -> 592 ms, `optimize_us` 635 -> 524, `jitq: thread_us` 2468 ->
    1770 (replay3 3173 -> 2342, finish_lvl1 3585 -> 2624), `stall_us` 232 -> 149; hprof of the burst
    (14 vblanks from 9626): 8312 -> 7224 samples (-13%). Bench Wii, hprof build, window 8741-8801:
    7744 -> 6861 samples (-11%), `memset` 303 -> 146, `_jit_update` 374 -> 128, `_jit_reglive` 249 -> under 87
    (out of the top 12); `jitq: thread_us` 1114 -> 870 ms (-22%), `stall_us` 180 -> 122 ms,
    `cnow_us` 106 -> 76 ms; `speed` build, `ape_jit_wii_base.txt` (v5): thread_us 1110 -> 887 ms (the
    run before jitq's later changes had 1115), stall_us 177 -> 123.
    Tried, not worth it: skipping `jit_follow`'s walk once `regmask` is empty (it never is: the 32 float
    registers are never named, so they stay unknown); deferring the block liveness (`do_setup`,
    `do_follow`) to emit time (the first pass sees nodes `simplify` later changes, and `reglive` only
    grows, so the result would differ from the current one). Left: the optimizer's own walks
    (`simplify`, `follow`, `check_block_again`, about 9% of the window), `memset` of the state arrays
    in `jit_new_state` and of `jit_alloc`, `_jit_data`'s 4 KB clear, Lightrec's passes
    (`lightrec_consts_propagate`, `lightrec_early_unload`, about 5%).
  - Spread, which moves the timing of any run that fills the queue (so a recording made with the
    defaults needs the defaults; replay3 and finish_lvl1 both fill it, `full=` in perf.log):
    `JitPending` (queue size in 64s, 12 = 768), `JitFull` (a block that finds the queue full keeps
    interpreting and queues later), `JitPick` (the thread takes the job closest to its install: no
    effect on the burst, since there is no idle time to use). Dolphin, same boot, the burst's worst
    frame: 122 ms (defaults) -> 88 (`JitPending=48`), 91 (`JitPending=48 JitFull=1`), 94
    (`JitFull=1`); the same total work lands in two or three frames of 60-90 ms instead of one.
    perf.log `jitq:` has `cnow= cnow_us=` (compiles the emulator did itself).
  - Not done: interpreting until the thread is ready would remove the wait, but the interpreter
    is not cycle-exact with the compiled code (see "Compiling ahead"), so the guest would depend on
    the thread's speed. Making them exact (one cycle in Crash 3 at vblank 1 now) would change every
    existing recording's timing once.
Compiling ahead (try/jit-ahead, 2026-10-19; replaced by jitq above). The Spyro elevator spike
(`scripts/chains/spyro_tornado.txt`, vblanks 2730-2735) is about 245 ms of compiling code that
first runs in those same frames (vblank 2731: 136 ms compiling, 10 ms running): there is no
idle time before it, so nothing done "ahead" can hide it without interpreting the new code.
- Lightrec's interpreter is not cycle-exact with its compiled code. Interpreting a block on
  its first 31 visits instead of its first only moved Crash 3 by one cycle at vblank 1
  (`replay3.txt`). The guest stays the same only if every block runs interpreted on its first
  visit and compiled from the second, as now.
- Upstream's threaded compiler (`ENABLE_THREADED_COMPILER 1`, libogc v3 pthreads) stopped
  about 30 s into every Dolphin run (the HBC agent's crash path; not root-caused, and no
  longer built: jitq replaces it). Its design cannot be predictable: the thread writes the
  LUT, reaps covered blocks and allocates code whenever it gets the CPU, and a block runs
  interpreted until the thread finishes.
- Compiling in the frame limiter's sleep between a block's first and second visit (guest
  identical: same vsig in all 3 games of replay3 + spyro_tornado, same ps1-tests output):
  on the bench Wii, compiling on the emulator's time 1.45 -> 1.31 s, but the spike was
  unchanged and slow vblanks went 13 -> 17 (510-512: 21 -> 40 ms lost).
jitq interprets new code on purpose and switches at a visit count, which keeps the guest
predictable (Lightrec's interpreter is not cycle-exact with its code, so the count is part
of the timing). Measured on the bench Wii, `spyro_tornado.txt`, JitDelay 0 against 8/16/32
(`.chains` in the try worktree): the elevator spike (2731-2815) 107 ms lost against
42/7/9, compiling on the emulator's time 1.41 s against 0.58/0.53/0.49 (of which 0.3 s is
decoding, which stays), load 57.8 against 57.1-57.2%, no cleans. Some short boot runs
(7-17, 510-522) get more slow vblanks but no lost time (the frames after catch up).

Check an update with `scripts/chains/ps1tests.txt` + `scripts/ps1tests_check.py` (same lines
as before) and with the recordings (`scripts/chains/replay3.txt`, `replay_rest.txt`).

**GPU.** `gpuPtr` points at one of three `gpu_t` tables. All three share the SAME global
VRAM and display state (`psxVuw`, `psxVub`, `PSXDisplay`, `PreviousPSXDisplay`,
`lGPUstatusRet`, defined in `src/plugins/gpu/soft/gpulib_if.c`), which is what lets OpenGX hand
off-screen primitives to the software rasterizer and lets a VRAM dump from one plugin be
compared with another. A fourth renderer would reuse those globals and provide the fourteen
`gpu_t` entries; `GamecubeMain.cpp` still special-cases `gpuPtr == &newSoftGpu` in two places
(rearmed callbacks, frame-limit refresh) that a new renderer must audit.

**SPU, CD-ROM, pad.** These still go through PCSX's dynamic-plugin machinery with the
dynamic part removed: `GamecubePlugins.h` declares each plugin as a table of
`{"SymbolName", function}` pairs, `plugins.c` `LoadPlugins()` looks the symbols up by string
in that table and stores them in the `SPU_*`/`CDR_*`/`PAD1_*` pointers. There is exactly one
implementation of each and no setting selects them. Adding a second one today means a new
macro block in `GamecubePlugins.h` and a slot swap; a cleaner step, when a second
implementation actually exists, is a `spu_t`/`cdr_t`/`pad_t` struct like `gpu_t` chosen by
a setting, and deleting the string lookup.

**Host input.** `controller_t` implementations register themselves in `controller_ts[]`;
`auto_assign_controllers()` (`src/wii/PlugPAD.c`) probes them and sets `padType[]`. Note
that auto-assign overwrites `PadType1` with "none" when no host controller is present, which
is why unattended runs set `PadAutoAssign = 0`.

## Adding a backend, minimal recipe

1. Implement the vtable for that backend type; keep it in its own directory.
2. Add one case to the selector (`psxCpuSelect`, `setGpuPlugin`, or a slot in
   `GamecubePlugins.h`) and, if the user should be able to pick it, one row in `OPTIONS[]`
   plus one line in `SETTINGS.md`.
3. Verify with the unattended loop (`scripts/dolphin_run.sh`) under the debug build: the
   `perf.log` counters and frame dumps are the acceptance test, see
   `.claude/skills/wiistation-diagnostics/`.
4. Keep hardware cost in mind: everything diagnostic goes under `PERF_PROF` or
   `DISP_DEBUG`; the release build runs on a 729 MHz PowerPC.

## Traps

- The GPU plugins share globals by design; a renderer that allocates its own VRAM breaks
  the readback, off-screen rasterization and VRAM-dump tooling.
- `sio.c` only polls a pad port whose `padType[]` is non-zero; the pad plugin never sees a
  poll otherwise.
- `Config.Cpu` values: 0 Lightrec, 1 interpreter, 2 old dynarec (`DYNACORE_*` in
  `src/wii/wiiSXconfig.h`), not the order the menu shows them in.
- The old dynarec and Lightrec both live in MEM2 with fixed regions (`src/wii/MEM2.h`);
  moving the JIT buffer to MEM1 crashed CHD titles before.
- The legacy plugin string lookup fails silently if a symbol name in a macro block is
  misspelled: the pointer stays NULL until first use.
