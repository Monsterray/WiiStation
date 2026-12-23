# WiiStation threads

Every thread WiiStation runs on the Wii: where it is made, its priority and stack, what it does,
what it shares, and how it can hold up the emulator thread. Heard sound dropouts are emulator-thread
stalls (the sound queue runs dry while the emulator does not produce), so read this before you add a
thread, move work to one, or change a priority.

Part of the run-time system map ([README.md](README.md)). The rings and hand-offs between these
threads: [BUFFERS.md](BUFFERS.md), "Rings and hand-offs between threads". Stacks that come from a
heap: [HEAPS.md](HEAPS.md).

State: `develop` at 75ab0c81 (2026-12-19), libogc v3 build. Branch-only threads are marked. Runtime
evidence: the play build's `threads:` line on the production Wii, 2026-12-17
(`.runs/prod_logs_1219/play_20261217-182620.log`, build 6.0.0 of Dec 17 15:54).

## How the scheduler works (libogc v3, tuxedo)

- **Two priority scales.** `LWP_CreateThread` takes the LWP priority, 0 to 127, higher runs first
  (`LWP_PRIO_HIGHEST` 127). Tuxedo stores `127 - prio`, lower runs first
  (`libogc/lwpcompat/lwpc_thread.c:39`). perf.log's `threads:` line prints the tuxedo number.
- **The main thread is LWP 64** (tuxedo `KTHR_MAIN_PRIO` 0x3f, `tuxedo/thread.c:38`). WiiStation never
  changes it: no `LWP_SetThreadPriority` in `src/`. The idle thread is tuxedo 128, below everything.
- **Strict priority, no time slicing.** A thread that becomes ready preempts a lower one at once.
  Threads of equal priority queue first-come (`KThreadEnqueue`) and one runs until it blocks or
  yields. A thread that never blocks starves every thread below it.
- **Mutexes inherit priority.** `LWP_MutexLock`, newlib's locks (FILE streams, malloc) and tuxedo's
  KMutex all bump the holder to the highest waiter (`tuxedo/sync.c` `KThreadUpdateDynamicPrio`).
  Semaphores and conditions do not: a thread that waits on a semaphore for a low thread's result
  gets nothing until every ready thread between them has run.
- **Limits.** 64 LWP mutexes, 64 conditions, 64 semaphores and 64 thread queues in all (bit masks in
  `lwpcompat`). Threads have no fixed limit: each `KThread` is malloc'd. With a NULL stack,
  `LWP_CreateThread` mallocs the stack too (MEM1 heap); a stack size of 0 means 8 KiB.
- **pthreads start at LWP 0** (`tuxedo/newlib_syscalls.c:119`, `KTHR_MIN_PRIO`). None are made in
  this build: the ELF has no `pthread_create`.
- **Interrupt context runs above every thread:** the VI post-retrace callback (`ScanPADSandReset`,
  GamecubeMain.cpp:1080, with the HBC agent's wrap), alarms (the limiter's `fc_alarm`, WPAD's 1 s
  timeout), the DSP/AESND voice callbacks (`cube_callback` on the DSP sound driver; SDL's
  `DMACallback`, which only resumes the SDL audio thread), IPC completions (Bluetooth, the HID
  `ipcCallBack`). Keep each of these to microseconds.

## The emulator thread

`main()` (GamecubeMain.cpp:1542), LWP 64, 128 KiB stack (perf.log `stack:` line). It runs the menu,
the CPU core (Lightrec), the GPU plugin, the SPU mixer and the frame limiter. The limiter runs inside
the VBlank counter callback (`src/plugins/gpu/soft/oldGpuFps.c:263`):

- `LimiterWait = 1` (the default, GamecubeMain.cpp:914): sleep on an alarm until 0.2 ms before the
  frame is due, then spin (`src/wii/framecap_wait.c`). Threads below 64 run while it sleeps.
- `LimiterWait = 0`: spin the whole wait. Threads below 64 then run only when the emulator blocks
  (a CD read that misses the read-ahead, a card write, a JIT compile it must wait for).

Things the emulator thread still does that block it: CD reads that miss the read-ahead, memory-card
saves (`SaveMcd`, 70-130 ms for a 128 KB card on the bench Wii, longer than the sound queue: commit
a01830cd), save states, perf.log and other debug-log writes in debug builds (the play build queues
them instead: `play_log.c`), waits for a JIT compile (`jitq: stalls`).

## The threads

Priority: LWP number, tuxedo number in brackets (the number perf.log prints).

| Thread | Created at | Priority | Stack | Lifetime | What it does, wakes on | Shares | Can it stall the emulator, and how |
|---|---|---|---|---|---|---|---|
| Boot guard | `src/wii/boot_guard.c:41` | 127 (0) | 8 KiB static | `main()`'s first line to the first menu (`boot_guard_done`, GamecubeMain.cpp:1697), then ends | every 250 ms: has one start-up stage lasted over 90 s? then crash report 0x85 and back to HBC | nothing | no: start-up only |
| HBC agent watchdog | `deps/hbc_agent/sdk/hbc_agent/agent.c:1158` | 127 (0) | 4 KiB, top of the MEM2 arena | whole run | every 250 ms; once a second the safety checks (reload-stub checksum, `mallinfo`), the hang check (`hbc_agent_alive`) | malloc lock (`mallinfo`) | preempts 4 times a second for microseconds; on a hang it records and leaves for HBC |
| Heartbeat (debug builds only, `PERF_PROF`) | `src/wii/hb_probe.c:253` | 110 (17) | 16 KiB heap | whole run | every 2 s: appends `hb.log` itself (a few hundred bytes), so a hang loses at most 2 s of it and a thread that spins at 65 or more cannot stop it. It writes no other log: those go to the log writer (below) | `sd:` FAT lock | yes, briefly: one small append above everything but the watchdog. It gives the CPU back while IOS writes, but an emulator file access on `sd:` waits for that append |
| HBC overlay keeper | `deps/hbc_agent/sdk/hbc_agent/overlay.c:385` | 90 (37) | 4 KiB static | only while an overlay setting needs it (rumble off, IR sensitivity, sensor bar position) | every 8 ms: applies those settings to each remote | wiiuse (interrupts off briefly) | 125 short wake-ups a second above the emulator while it lives |
| SDL audio (CPU sound driver, the default `SoundDriver`) | SDL 1.2 ogc port, `OGC_AudioStart` (`li r8,80` before `LWP_CreateThread` in the ELF); opened once in `src/plugins/dfsound/sdl.c:218` | 80 (47) | 8 KiB, inside SDL's device struct | from the first game on (the device stays open: sdl.c:196) | resumed by the AESND voice callback for each 4608-byte half (1152 stereo frames, 24 ms at 48 kHz): runs `SOUND_FillAudio` under SDL's audio mutex, converts, hands the buffer to AESND | SDL audio mutex (the emulator takes it only in `sdl_init`/`sdl_finish`) | it is the consumer: it cannot stall the emulator; it is delayed only by 90, 110, 127 and interrupts |
| WPAD config save | libogc `wiiuse/wpad.c:1326` | 80 (47) | 8 KiB (default) | whole run, from `WPAD_Init` | waits on a semaphore; when pairing changes, writes SYSCONF (`CONF_SaveChanges`, NAND) | NAND (ISFS) | rare; the NAND wait does not hold the emulator |
| USB HID pad reader | `src/wii/HidController/KernelHID.c:307` (`HIDRun`, :962) | 70 (57) | 8 KiB (default) | whole run, when `HIDInit` got `/dev/usb/hid` | `usleep(800)` loop; every 2.5 ms services attach, rumble and reads (async IOS) | `/dev/usb/hid` | about 1250 wake-ups a second above the emulator for the whole run, with or without a USB pad; cost not measured |
| SMB pump | `src/wii/fileBrowser/smb2dev.c:1605` (`pump_main`, :1052) | 67 (60) | 16 KiB heap | from the first mount, forever | waits on `work_cond`; while requests are in flight, `net_poll` 5 ms and `service()` | smb2dev `lock` and `cache_lock` (the emulator's `smb:` reads take both), the socket | short bursts above the emulator while a request is in flight; every `smb:` read that misses the cache waits for it |
| CD read-ahead (raw images) | `src/core/cdriso.c:903` (`PF_PRIO`, why at :385-421) | 66 (61) | 16 KiB MEM2 | one per game with `CdPrefetch` on and the image on `sd:` or `usb:` (never `smb:`, `dvd:`) | kicked by the emulator's reads (`pf_sem`); `read()`s whole chunks into the ring | FAT lock of the image's partition | preempts to issue a read, then waits in IOS; the emulator waits only on a miss. While a chunk is read, an emulator write to the same partition (a card save) waits |
| Unlock-picture writer | `src/features/achievements/ach_shot.c:256` | 66 (61) | 16 KiB static | from the first unlock, forever | waits on a semaphore; mkdir, temp file, rename (deflate runs on the emulator in per-vblank slices) | `sd:` FAT lock | card waits only; holds the FAT lock for the file's write |
| Players (Mii faces) reader | `src/features/players/players.c:203` | 65 (62) | 32 KiB heap | from the Players or Achievements page; joined before every game (`players_idle`, GamecubeMain.cpp:2468) | reads the Mii database (NAND), builds coins and head models (CPU), polls every 5 ms for the menu to take each head | NAND, MEM2 heap | menu only: CPU-heavy above the menu thread, gone before a game runs |
| Log writer `logw` (debug builds only, `PERF_PROF`) | `src/wii/play_log.c:529` (`LOGW_PRIO 65`) | 65 (62) | 32 KiB heap | from `hb_start` (`log_boot`), forever | every 250 ms it checks; it writes when a perf report or a dump waits (`log_kick`), a queue is half full, or every 10 s (`LOGW_PERIOD_MS`). Queues in MEM2: perf.log text (128 KiB; the play build 64 KiB for play_<boot>.log plus 64 KiB for the vtl records), two scratch streams for open reports, up to 4 whole-file jobs (VRAM/XFB dumps). It writes in 4 KiB pieces (dumps 16 KiB) with a 1 ms sleep between pieces. `log_sync()` writes everything on the caller's thread at the safe points: a game's end (`gameEndReport`), `perf_reset`, a fatal stop, the crash and hang tests, a chain's end, a menu walk's end (`lab_menu_exit`), `SysClose` and power off | `sd:` FAT lock, `drain_mx` | no: the emulator only copies into a queue (`q_put`, interrupts off for the copy); a full queue drops and counts (perf.log `logw:`). An emulator read on `sd:` waits at most one piece |
| Memory-card writer | `src/core/mcd_writer.c` `start` (`MCDW_PRIO 65`) | 65 (62) | 32 KiB heap | from the first SD/USB card save, forever | waits on the condition `work` (with a time limit while a failed write is due again: 10 s, doubling to 160 s); copies the marked card, then writes the copy with `ws_file_write_atomic` | FAT lock of the card's partition; its own mutex, never during file I/O | moves the 70-130 ms write off the emulator; the emulator waits in `mcd_writer_flush` (condition `done`; one try per unsaved card) only at `SaveMcd`, `LoadMcd` and game end |
| **Emulator / menu** | `main()`, GamecubeMain.cpp:1542 | 64 (63) | 128 KiB | whole run | see above | everything | none |
| RetroAchievements HTTPS | `src/wii/ra_transport.c:512` | 48 (79) | 128 KiB static | from the first request (login at boot), forever | waits on a condition; one curl HTTPS request (TLS) at a time | network, heap | no; it starves while the limiter spins, so requests wait |
| CD decode-ahead (PBP, CBN, CHD) | `src/core/cdriso.c:903` (`DA_PRIO`) | 48 (79) | 64 KiB MEM2 | one per game with a compressed image | decodes the next blocks into the ring with its own FILE, z_stream, chd_file | FAT lock of the image's partition | no: runs only in time the emulator leaves; when it does not run, the emulator decodes the block itself |
| HBC agent devstream worker | `deps/hbc_agent/channel/channelapp/source/devstream.c:118` | agent + 8 = 48 (79) | 32 KiB pool | only during `hbc.py put`/`get` | moves file data between the socket and the card | FAT lock, network | below the emulator; a transfer holds the FAT lock the emulator may need (inheritance lifts it to 64 then) |
| HBC agent | `deps/hbc_agent/sdk/hbc_agent/agent.c:1354` (`AGENT_DEFAULT_PRIO`; 48 while a transfer runs, `devfile_handle`) | 40 (87) | 12 KiB, top of the MEM2 arena | whole run; not in lab mode (`cfg.no_network`, `src/wii/hbc_home.c:40`) | TCP 4299: `hbc.py status`, `ls`, `get`, `put`, `exit` | network, FAT lock | as the devstream worker |
| Card removal | `src/wii/fileBrowser/fileBrowser-libfat.c:250` (`removalCallback`, :190) | 40 (87) | 8 KiB (default) | whole run; `PlayGame_run` pauses it for a game, every `fileBrowser_libfat_*` call resumes it | `usleep(100)` loop (10,000 wake-ups a second); once a second `isInserted()` on the front SD and USB | SD and USB drivers (IOS) | `pauseRemovalThread` (fileBrowser-libfat.c:176) polls every 100 us until this thread suspends itself, which needs it to get the CPU; it is resumed in a game by the first card save (see Open items) |
| Network and SMB start | `src/wii/fileBrowser/fileBrowser-SMB.c:199` (`init_network`, :151) | 40 (87) | 8 KiB (default) | when a share is set; suspends itself when done; paused for a game (`pause_netinit_thread`) | network start (DHCP), `smb2dev_mount`, retries | network, smb2dev `lock` | no: paused in games |
| Lab STOP listener | `src/wii/lab_net.c:421` | 40 (87) | 16 KiB static | lab mode only (bench runs) | `net_accept` for `STOP` from the bench PC | network | no |
| Cover worker | `src/features/cover_art/cover_cache.c:225` | 32 (95) | 32 KiB heap | from the explorer's first cover, forever (idle in games: `cover_cache_stop`) | reads and decodes the focused game's cover | FAT lock, `covLock` | no |
| HBC overlay info, SD check, NTP, speaker WAV | `deps/hbc_agent/sdk/hbc_agent/overlay.c:1542`, `:1775`, `:821`, `:893` | 30 (97) | 16 KiB heap | only while the HOME overlay asks (menu only) | info pages, SD card check, clock sync, `speaker.wav` load | FAT lock, network | no |
| Lightrec JIT queue | `deps/lightrec/lightrec.c:2412` (`jq_main`, :2133) | 20 (107) | 64 KiB heap | from the first game with the JIT queue on, forever | compiles queued blocks; the emulator waits on `jq_done` for a block it needs now | `jq_mutex`, `jq_alloc_mutex`, heap | yes, indirectly: when the emulator waits for a compile (a semaphore, no inheritance), every ready thread from 21 to 63 runs first |
| Idle | tuxedo `thread.c:43` | below 0 (128) | none | whole run | spins | nothing | no |

Not running in this build, though the code is there: Lightrec's threaded recompiler
(`deps/lightrec/recompiler.c:263`, `ENABLE_THREADED_COMPILER 0`, not in `Makefile.WithLog`); libogc's
keyboard, mouse, mp3, modplay, tinysmb and lwIP threads (never started); SDL's event and timer
threads (`SDL_Init(SDL_INIT_AUDIO)` only); the zstd thread pool in libchdr; `deps/hbc-reborn` (the
submodule is a reference: `deps/hbc_agent` is the copy that is built). libogc v3 itself starts no
thread for Bluetooth, USB storage, the network or DVD: they run in IPC callbacks and the caller's
thread. libwupc and libwiidrc start none.

## Reading perf.log's threads line

`threads: live=12 | 8038a2cc@0/3 ... 8038fc48@63/2 ... 80389f58@128/2` (`src/wii/perf_prof.c:2094`).
Each entry is `saved PC @ tuxedo priority / state`. States: 1 finished, 2 ready or running, 3
waiting, 4 waiting for a mutex. The line shows the first 16 threads; `live` counts all of them.
Every waiting thread shows the same PC, inside `KThreadSwitchTo` (0x374 after `KThreadIdleMain`,
the idle thread's PC; the same layout holds in the three ELFs in `build/`), so the PC does not tell
threads apart: the priority does.

The production Wii, 2026-12-17 (debug play build, games from `usb:` and Spyro from `sd:`):

| Entry | LWP | Thread |
|---|---|---|
| @0 | 127 | HBC agent watchdog (the boot guard has ended) |
| @17 | 110 | heartbeat (that build also drained the play logs on it; since try/log-writer the log writer at 65 does) |
| @47 | 80 | WPAD config save. No second @47 appears, so the SDL audio thread did not run: that Wii plays with the DSP sound driver (inferred, see Open items) |
| @57 | 70 | USB HID pad reader |
| @60 | 67 | SMB pump (a share is set on that Wii) |
| @61 | 66 | CD read-ahead (in a game); a second @61 during Spyro is most likely the unlock-picture writer |
| @63 | 64 | emulator |
| @79 | 48 | RetroAchievements HTTPS worker |
| @87 x3 | 40 | HBC agent, card removal, network and SMB start |
| @95 | 32 | cover worker |
| @107 | 20 | JIT queue (in a game) |
| @128 | idle | idle |

12 threads in the menu, 14 in a game, 15 with the unlock writer. One @87 entry is often in state 2
(ready, not running): a thread at 40 that wants the CPU and does not get it.

## The priority ladder

From the top. Each band has a rule.

1. **127, watchdogs only:** boot guard, HBC agent watchdog. They must run when everything else is
   stuck; each wake-up costs microseconds; they never touch the card in normal running.
2. **81-126, must preempt the sound consumer:** overlay keeper (90), heartbeat (110). Work per
   wake-up in microseconds. The heartbeat's small hb.log append does not fit this rule (see Risks).
3. **80, the sound consumer:** SDL audio, and WPAD's config save (libogc's choice). Nothing that
   produces sound may sit below anything that can block it for long.
4. **65-79, must run while the limiter spins:** HID (70), SMB pump (67), CD read-ahead (66), unlock
   writer (66), card writer (65), log writer (65, debug builds), players reader (65, menu only). These mostly wait on a
   device or the network: they preempt the emulator just long enough to start a request, then
   block in IOS and give the CPU back. Their CPU work must be small.
5. **64, the emulator and the menu.** Nothing else goes here: with no time slicing, an equal
   thread would run only when the emulator blocks, and then hold the CPU until it blocks.
6. **21-63, real CPU work that may starve:** RA HTTPS (48), decode-ahead (48), the agent and its
   transfers (40, 48), card removal (40), network start (40), cover worker (32). They use only the
   time the emulator leaves: limiter sleep or emulator I/O waits.
7. **1-20, work the emulator may wait for but that must never preempt it:** the JIT queue (20). It
   runs last, after everything in band 6.
8. **0: pthreads would land here; none exist.**

## Shared resources

- **The FAT lock of each partition** (`sd:`, `usb:`; libfat over libdvm). Every file access takes
  it, from any thread: the emulator (CD reads on a miss, card loads and saves, save states, perf.log in release builds), the
  CD read-ahead and decode-ahead, the heartbeat, the log writer, the unlock writer, the card writer,
  the cover worker, the HBC agent. It inherits priority, but inheritance cannot speed up a
  holder that waits on the card: an emulator access to a partition waits for whatever operation
  holds its lock. A writer moved off the emulator thread only removes the stall if the emulator
  does not need that partition while it writes (a game on `sd:` with logs and cards on `sd:` does).
- **The card-removal pause.** `fileBrowser_libfat_readFile`, `writeFile`, `readDir` and the others
  pause the removal thread (`pauseRemovalThread`, which waits for it to suspend) and resume it after.
  Any thread that uses them pays that wait.
- **IOS.** SD, USB storage, NAND, HID, the network and Bluetooth are all IOS devices behind one IPC
  channel. A thread waiting in IOS gives the CPU back, so a device wait above the emulator is cheap;
  a lock held across it is not.
- **The network:** SMB pump and start (smb2dev `lock`), RA HTTPS, the HBC agent, the lab listener,
  the overlay's NTP. Only the pump is above the emulator.
- **The DSP and audio interface:** AESND voices, fed from interrupt context (DSP driver) or by the SDL
  audio thread (CPU driver). The emulator fills a ring that the consumer drains; the ring's depth is
  the longest emulator stall that is not heard.
- **The heap (MEM1 malloc, MEM2 `_mem2_*`):** every thread; malloc's lock inherits priority.
  The watchdog calls `mallinfo` once a second.

## Where a new thread goes

1. **Decide what it waits on.** Mostly a device or the network, little CPU: band 4, just above the
   emulator, so it can start its request while the limiter spins. Real CPU work (decode, compress,
   compile, TLS, image decode): band 6 or 7, and the feature must still work if the thread never
   runs (the decode-ahead and the JIT queue fall back to the emulator).
2. **Background writers** (the log writer `logw`, the memory-card writer): 65, below
   the CD read-ahead (66) and the SDL audio thread (80), above the emulator. Rules:
   - the emulator only queues: it never waits for the writer in a game (`q_put` in `play_log.c`
     drops when full; the card writer's marks coalesce);
   - write in pieces, so the partition's FAT lock is free between them and an emulator read waits at
     most one piece (how long libdvm holds the lock inside one `fwrite` is not confirmed, see Open
     items);
   - do not write through `fileBrowser_libfat_*` from a game-time writer until the removal-thread
     pause is fixed: the writer then waits for a thread at 40 to get the CPU;
   - the emulator must not hold the FAT lock, or a mutex the writer needs, while it waits for the
     writer (`mcd_writer_flush`);
   - the CPU part (formatting, compression) stays on the emulator in small slices, or goes below 64.
3. **Wait on a semaphore or condition, not a sleep loop.** Each wake-up is a timer interrupt and two
   context switches even when there is nothing to do. The HID reader (every 0.8 ms) and the removal
   thread (every 100 us) are the examples not to copy.
4. **Never 64, and never two CPU-bound threads at one priority:** there is no time slicing.
5. **Above 80 only if it must preempt the sound consumer,** and then microseconds per wake-up and no
   card access.
6. **Start it once and keep it.** Lazy start, then wait for work (the unlock writer, RA, the card
   writer). Threads made per game leaked before (SDL's audio thread under libogc2, sdl.c:196).
7. **Stack and slots.** A NULL stack is malloc'd from MEM1; big stacks go in MEM2 or static (the CD
   read-ahead's 64 KiB is MEM2). Each `LWP_MutexInit`, `LWP_CondInit`, `LWP_SemInit` takes one of 64
   slots.
8. **No pthreads** (they start at LWP 0).
9. **Add it here** and to the perf.log mapping above.

## Risks seen while mapping

- **The heartbeat thread still appends hb.log at 110** in debug and play builds: above the emulator
  and SDL audio, every 2 s, on `sd:`. A game on `sd:` (Spyro on the production Wii) or a card save
  waits for that small append. It is kept there on purpose: hb.log must reach the card during a hang.
  Until try/log-writer the play build also drained play.log and the vtl records there (CD reads of
  150-270 ms right after each tick, 2026-12-17); the log writer at 65 does that now.
- **The production Wii's limiter never slept:** `limitwait: sleeps=0` across the whole log while
  `inside: limit=203874` waits averaged 9.8 ms. With a spinning limiter, everything in bands 6 and 7
  runs only when the emulator blocks; the JIT queue then waits behind any ready thread at 21-63
  (`jitq: stalls=3133 stall_us=454906` in a later report of that log).
- **The card-removal thread is resumed in a game.** `PlayGame_run` pauses it, but every
  `fileBrowser_libfat_*` call ends with `continueRemovalThread()` (fileBrowser-libfat.c:417, 453, 505,
  and others), so a call made during play brings it back for the rest of the game (the card writer does not use them since issue #69): 10,000 wake-ups a
  second at 40, `isInserted()` IOS calls once a second, and the next pause waits for it to get the CPU.
- **HID wakes 1250 times a second above the emulator** for the whole run.
- **BACKENDS.md calls the read-ahead "below the emulator":** true for decode-ahead (48), not for raw
  images (66).

## Open items

- SDL audio's priority (80) is read from the release ELF's disassembly; the SDL 1.2 ogc source is not
  on this machine.
- The production Wii's sound driver (DSP inferred from the missing second @47) and its `LimiterWait`
  (0 inferred from `sleeps=0`): its `settings.ini` was not in the pulled logs.
- Which @87 thread is the starved one (state 2): probably card removal after an in-game save, or the
  agent. The second @61 during Spyro: probably the unlock writer.
- How long libdvm holds a partition lock inside one large `fwrite` (per call, or per cluster): its
  source is not on this machine.
- The cost of the HID reader's and the removal thread's wake-ups: not measured.
- The scheduler facts come from the libogc v3 source (code graph project `libogc3`); the installed
  libogc v3 was not compared with it, but the runtime line agrees (main at 63, idle at 128).
