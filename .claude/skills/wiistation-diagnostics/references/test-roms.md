# PS1 test programs (PS-X EXE) and host A/B harnesses

How to run a PS1 test program in WiiStation unattended and read its verdict, and how to
compare two versions of a core file on the PC. Every step below cost a run to find.

## Running a PS-X EXE

- Put the `.exe` in its own folder on the automated card:
  `.dolphin/Load/WiiSDSync/wiistation/isos/<name>/<file>.exe`. A chain entry is the same as for
  a game: `VBLANKS [input] KEY=V...` / `sd:/wiistation/isos/<name>` / `<file>.exe`.
- **Lightrec runs EXEs since 2303729.** The EXE path skipped `loadSeparatelySetting()`, which
  makes the CPU core (`psxCpuInit`): Lightrec ran on a NULL state and stopped at the EXE's
  first block (the "Dolphin shuts down 2 s after an EXE" of 2026-09-30). Now an EXE gets the
  same settings/CPU/GPU steps as a disc, with no disc ID, so chain-line settings apply too.
  The interpreter (`Core=1`) runs at about 0.29x with `FPS=0`.
- **A stop says why:** `ws_fatal` writes `fatal: code= pc= cycle= vblank= <reason>` to perf.log;
  a Lightrec fault names its site (1 load/store to no memory ... 6 no map for the pc).
- **Use the HLE BIOS for console output.** Only the HLE BIOS printf reaches tty.log; a real
  BIOS (`BiosDevice=1`) sends putchar to a TTY device a retail PS1 does not have (and
  `psxJumpTest` is commented out). HLE printf took no flags before 62bfbcf (`%-10s` printed
  `10s`). HLE calls cost no guest cycles: timing lines that include a BIOS call (per-frame
  delays) are not a CPU-core measure.
- **The screen needs the soft GPU:** `--set gpuPlugin=0` on the `wsx.sh chain` command line.
  A `gpuPlugin=0` on the chain line itself does not apply (a plugin change resets the game;
  the run still uses OpenGX -- vramio.log `F1` lines prove it). Under OpenGX the AmiDog
  screens stay black: the program draws into the displayed buffer and OpenGX never presents
  (`iDrawnSomething=0`, vramio `F1 ... 0 8`), an open present-path bug.
- **See the screen:** input-script line `dump <vblank>` plus `--env XFB_RAM=1`, then
  `python scripts/xfb2png.py .runs/NAME/xfb.bin out.png`. Crop and enlarge with PIL to read
  the colours. A chain run turns frame dumps off; `dump` still works.
- Console text: debug builds copy SysPrintf (the HLE BIOS printf/puts) to
  `sd:/wiistation/tty.log`, and `dolphin_run.sh` extracts it into `.runs/NAME/tty.log`. Most test
  programs print only a banner there and put their results on screen.
- Reading a program: RAM from a save state (below), then `python scripts/mipsdis.py RAM OFF:PC:N` (hex file offset, guest PC, word count;
  a small MIPS disassembler) and `strings`. perf.log `pcs:` lists the hottest guest PCs:
  a hot delay loop next to a SIO pad read (`01 42 00 00 00` to 0x1F801040) is a menu
  waiting for input.

## PadTest DX: the controller test ROM

- github.com/Monsterray/padtest at `../padtest` (PSn00bSDK at `$PSN00BSDK`), `bash
  build.sh`; WiiStation's `scripts/padtest_dx.sh` copies build/padtest.bin+cue to the test
  card and runs the matrix (measuring.md, "Controller and multitap tests"). What it sends
  and why: the fork's docs/PROTOCOL.md; status block layout: include/dx.h (version 4, in
  step with scripts/padtest_dx.py).
- It boots in under a vblank on the HLE BIOS, so a cell's vblanks are all ROM time.
- **A PSn00bSDK program that hangs before it draws** (VRAM all black, `gpu 0.0`, PC in
  DrawSync or `_default_vsync_halt`): read SR from a save state. PSn00bSDK waits for the GPU
  DMA IRQ to drain its draw queue, so interrupts left off hang it there. The 2026-10-02 case
  was the HLE BIOS's syscall return (epc + 4 done on byte-swapped words: a syscall at
  ...FCh went back 256 bytes); `BiosDevice=1` (real BIOS) ran the same ROM, which is the
  quick way to tell an HLE bug from a program bug. Both CPU cores hung, so not the JIT.
- psxRegs in a save state are big-endian (the Wii's order); RAM, BIOS and psxH are the
  PS1's little-endian bytes.

## Save states as a data source

- `state save NAME <vblank>` in the input script writes `sd:/wiistation/states/NAME.st`
  (perf.log `state: save NAME at vblank V ok`). Dolphin's folder sync-back can fail
  (dolphin.log `Failed to sync SD card with folder`): then the file is only inside the image.
  Read it with `python scripts/sdimage_read.py .dolphin/Load/WiiSD.raw wiistation/states/NAME.st OUT`.
- The file is gzip. Decompressed layout (`misc.c` SaveState): 32-byte header, 1-byte HLE
  flag, 36 KB of zeros, then RAM (2 MB) at offset 36897, BIOS (512 KB), scratchpad/HW
  (64 KB), psxRegs (to `gteBusyCycle`), GPUFreeze_t (1032 bytes; for a 2026-09-30 build it
  started 8988 bytes after the HW block), then VRAM (1024x512x2, little-endian 15-bit).
  Find GPUFreeze_t by its version word `00 00 00 01` followed by a sane GPUSTAT.
- **`statecheck` in a chain (fixed 2026-10-02).** It used to work only in the first chained
  game; every later one logged `statecheck: save at vblank 120 FAILED`. The cause was not the
  file or the chain: SaveStateFile returned -1 with ENOMEM. statecheck's comparison copies
  (`snap_ram` 2 MB, `snap_h` 64 KB, two psxRegs) were MEM1 `malloc`s that were never
  freed, so the next game had ~700 KB of MEM1 left (perf.log `ram: mem1_free_kb=711`) and
  SaveStateFile's ~540 KB SPU-freeze buffer did not fit. Older chains (Spyro, FF7 and Crash
  Bash, before 2026-09-30) passed only because MEM1 had more room before Lightrec's 1.5 MB
  code buffer moved there. Now the copies come from MEM2 and are freed when a check ends and in
  `statetool_reset`. A failed save names the reason: `FAILED (r, strerror)`, where r 0 = the
  file did not open and r -1 = a buffer did not allocate. Check: `wsx.sh chain NAME
  statecheck3.txt` (PadTest DX three times, `statecheck 120 60`): three `-> match`, and
  `mem1_free_kb` about 2840 after every game. Anything that holds a buffer across a chain's
  games costs every later game that much MEM1; free it in a reset that `autoinput_reset` runs.

## AmiDog psxtest_gte (v1.4)

- Menu: `START = RUN ALL, X = RUN, ^ = TOGGLE, L1 = NONE, R1 = ALL`. **Select does nothing.**
  An 8-vblank press is missed (one menu loop is a long delay plus a redraw): hold Start
  about 300 vblanks. Input script: `300 0008` / `600 0000` / `dump 29900`
  (`scripts/autoinput/gtetest_full.txt`).
- Results are only on screen: a grid of test names, each with four letters E F V T
  (exception, flag, value, timing) coloured brown N/A, green OK, cyan INFO, yellow WARNING,
  red ERROR; the bottom line names the test running. The BIOS printf gets 4 banner lines.
- Timing (T) is red on the interpreter: it does not charge GTE cycles.
- `python scripts/amidog_grid.py xfb.png` reads the letter colours per row (G/R/Y/C/n), so two
  runs are compared as text, not by eye. A failing test gives up early ("too many errors"),
  a passing one runs every case: the a7c329a gte.c reaches ALL DONE within 30000 vblanks, the
  more accurate upstream port was only at RTPT by 29900 -- give an accurate GTE 100000.
- Result for gte.c at a7c329a: SQR, NCLIP, OP pass; GPL and MVMVA FLAG errors; every other
  command FLAG and VALUE errors (the test uses sf=0 and other non-SDK encodings, which that
  gte.c ignores -- tests/gte_ab shows the same).
- Upstream port (8c387b8+8950ac8+77b4dd3): every OPCODE command AVSZ3..DCPL passes (19,
  17 of them failed before); register tests unchanged. After 100000 vblanks (92 min) MVMVA
  was still running: to finish it, save a state near the end and continue from it.
- A full run needs more than 2500 vblanks; at 2400 it is at the timing section.

## Host A/B of gte.c: `tests/gte_ab/run.sh`

`bash tests/gte_ab/run.sh [A_GTE_C] [B_GTE_C] [CASES]` builds gte.c twice with clang on the
PC (A defaults to HEAD, B to the working file), runs the same seeded states and opcodes
through both, reads every register back through MFC2/CFC2, and prints per command the %
of cases whose values and FLAG differ, which registers, and ns per command.
- Split by encoding: the PsyQ SDK encodings (sf=1, fixed lm) are what games issue; random
  encodings exercise sf=0 and the MVMVA mx=3/cv=2 quirks. A 70% difference that vanishes
  under the SDK encodings is sf=0 handling, not a game-visible change.
- Host speed is not Wii speed: the upstream port measured +60% per command on x86 and
  +12-16% on the Wii (hw_gte_old/new_20260930 baselines). Time it on the Wii.
- `tests/gte_ab/shim/` has the few libogc/zlib headers `psxcommon.h` includes; gte.c needs
  none of them. The same pattern (shim headers, stub `psxMemRead32`, a global `psxRegs`)
  works for other plain-C core files.

## JaCzekanski ps1-tests: emulator vs a real PS1

`$PS1_TESTS/` (release build-158, scanned 2026-10-01): `bin/` the EXEs, `ref/` each
test's `psx.log` -- its console output on a real PlayStation. The EXEs are staged as
`.dolphin/Load/WiiSDSync/wiistation/isos/ps1t_<name>/<name>.exe`.
- `scripts/wsx.sh chain NAME scripts/chains/ps1tests.txt --dol X` (10 tests x 2400 vblanks,
  about 8 min on Lightrec), then `python scripts/ps1tests_check.py [.runs/BASE] .runs/RUN`: per
  test SAME or the lines that differ, matched by label (numbers and hex taken out, spacing
  collapsed). Two runs = an A/B of two cores against the PS1.
  Exit codes of both ps1-tests checkers: 0 = nothing worse than in the base run (without one: all as on
  the PS1), 1 = worse, 2 = usage, 4 = not run.
- access-time and io-access-bitwidth touch expansion regions 1-3: keep them last in a chain.
- Results on main 2026-10-01 (both cores the same where both ran): code-in-io 3 fails (code
  in scratchpad/MDEC/IRQ registers must raise a bus error); io-access-bitwidth 42/64 lines
  (BIOS ROM writable, expansion 2/3 read back what was written, register masks).

## ps1-tests GPU tests against a real PS1 (2026-10-19)

`$PS1_TESTS/bin/gpu/<test>/` holds the real-PS1 result of 14 tests: `psx.log`
(bandwidth, gp0-e1, mask-bit) or `vram.png` (the other 11: VRAM at the end, 5-bit colour,
no bit 15). Library folders `C:/wiistation-lib/games/ps1t_<test>`.
- `wsx.sh chain NAME ps1tests_gpu.txt --fast` (each test under gpuPlugin 0, 1, 2; about 10
  min), `ps1tests_gpu_modes.txt` (the soft plugins under SoftGpuMode 1 and 2), then
  `python scripts/ps1tests_gpu_check.py [.runs/BASE] .runs/NAME [--detail] [--png DIR]`: a PASS/FAIL table
  per test and chain-line setting set. `--png` writes the run's VRAM with differing pixels
  in magenta.
- The chain lines set `ChainDump=1`: the VRAM dump waits for the next frame's GP0 02 clear.
  Without it gpu/lines is half drawn in every dump (it redraws every frame and takes longer
  than a vblank under WiiStation), and identical dumps at vblanks 300/600/601/603 look like
  a hang that is not one. A dump after go() returned was worse: the CPU runs on after the stop.
- Reference pictures hold VRAM the test never drew (transparency: white outside 320x240 from
  whatever ran before on the console): the checker compares a box there (`BOX`). gpu/lines
  leaves RGB3 of its LINE_G4 unset, so two diagonals fade to stack garbage (`DIAG`).
- A chain holds at most 64 entries (CHAIN_MAX; was 24 and dropped the rest silently), and
  dolphin_run.sh collects vram/vtl/vsig/aq files 01..64.
- Results (SoftGpuMode Accurate, 2026-10-19): both soft plugins 13/14, bandwidth only with
  GpuTiming=1 (Soft Fast within 3% of the PS1; Soft Timed's DMA lines are still 30-40% fast);
  Hi-Fi 6/14 (the state tests), Fast 2-3/14, OpenGX 1/14. clut-cache settled two CLUT-cache rules against the
  PS1: GP0 01 empties the CLUT cache, and an 8-bit draw reloads a cache that holds only a
  4-bit load's 16 entries (same CLUT word otherwise: no reload, also after E1 changes).
- **Bit 15 (STP / mask) of OpenGX against the soft renderer** (2026-10-19): `wsx.sh chain NAME
  bit15_oracle.txt --fast` (ps1t mask-bit and transparency, CTR's intro blur at 9212, Ape Escape's
  play at 3460, each under Soft Fast `SoftGpuMode=0` and OpenGX), then `python scripts/bit15_cmp.py
  .runs/NAME --png DIR [--box X0,Y0,X1,Y1]`: per game the bit-15 share of both VRAM dumps, pixels
  set only in the reference / only under OpenGX, colour differences (context), and `parted` (the
  first vblank where the two guests' vsig differ: past it the dumps are different moments; Ape
  Escape parts at 3930, right after its frame readback, whose colours differ). The PNG map: the
  reference dimmed, both set green, ref-only red, ogx-only cyan. `bit15_pics.txt` adds TV pictures
  (`--env XFB_RAM=1`) under the reference, `GxMask=0` and `GxMask=1`. Ape Escape's columns 368-383
  are drawn by the soft renderer (drawing area) but not by GX (the 368-wide display): `--box
  0,0,368,512` leaves them out. OpenGX passes mask-bit since GxMask (2/14 with transparency's
  bit 15 right but 448 colour pixels off).
- The three SoftGpuMode values on games: `wsx.sh chain NAME softmodes_play.txt` (the user's
  recordings under Soft Fast in Accurate, Hi-Fi, Fast), then `python scripts/softmode_cmp.py
  .runs/NAME`: pixels that differ from Accurate's VRAM and how many by at most one 5-bit step;
  the cost is the chain table's load and gpu columns. Intro-only chains (library20) end in
  FMVs at 1200 vblanks: their VRAM is the same in every mode.
- Fast must stay as before: `bash scripts/softgpu_check.sh --save NAME --mode 2 --dol OLD.dol`
  with a DOL from before SoftGpuMode (it ignores the key), then `--compare NAME --mode 2`
  (IDENTICAL, 36 fingerprints, 2026-10-19: baselines/softgpu/fast_main321ac62.txt). Accurate and
  Hi-Fi as of 2026-10-19: accurate_20261019.txt, hifi_20261019.txt (an acc.c change that keeps
  pixels must still match them: `--compare accurate_20261019 --mode 0`, `--compare
  hifi_20261019 --mode 1`).

## DuckStation as the reference (2026-10-12)

`$DUCKSTATION` (the portable DuckStation folder) (portable, 2026-10-11 build, scanned clean): BIOS and games from
`C:/wiistation-lib`, software renderer at 1x (closest to a PS1 GPU), GDB server on
127.0.0.1:2345 (`[Debug] EnableGDBServer`). Use it to ask "does a PS1 do this too?".

- Start it like the test Dolphins, minimized and never activated:
  `cmd //c start "" //min "$DUCKSTATION/duckstation-qt-x64-ReleaseLTCG.exe -batch -fastboot GAME.cue`.
- Screenshots: `powershell -File scripts/ds_key.ps1 F10 [-Repeat N -IntervalMs M]` posts the
  hotkey to its windows only (no focus, no real keyboard). Files land in
  `$DUCKSTATION/screenshots`. Pad keys posted this way are ignored (Qt sends keys to
  the focused window), so:
- Buttons: `python scripts/ds_gdb.py press ADDR BYTE N` -- a GDB write watchpoint on the game's
  pad buffer; each time the pad library copies the pad data there, the byte is replaced and
  the PS1 runs on (N copies = a hold). Find the buffer with `ds_gdb.py find 0041ffff` (status,
  digital id, buttons). Spyro: 0x800786a0, Start = `press 800786a2 f7 40`, Cross =
  `press 800786a3 bf 4`. Writing the buffer without the watchpoint (`hold`) never wins: the
  copy and the game's read happen in the same interrupt.
- First use: Spyro's grey-dragon mouth sorting (new-game movie, head turn) is the same in
  DuckStation: the game's own polygon order, not a WiiStation bug.


## GTE against a real PS1, on the PC: `tests/gte_fuzz/run.sh` (2026-10-18)

ps1-tests' `tests.zip` holds `gte-fuzz/gte_valid_0xc0ffee_50.log`: 50 random register states
per GTE command (22 commands), written with MTC2 0..31 / CTC2 0..31, one command, all 64
registers read back -- on a real PlayStation. `bash tests/gte_fuzz/run.sh` replays it through
gte.c twice: with the interpreter's transfers (gte.c MTC2/MFC2) and with Lightrec's (copies of
lightrec_mtc2/ctc2/mfc2). Result at 84cb091: 0 of 1100 cases differ on either path. `NOOP=1`
skips the command: the harness must then report differences (it does: 50/50 per command).

`gte/test-all` (real-PS1 log `ref/gte_test-all.psx.log`, 1150 cases) through a chain
(`scripts/chains/gte_testall.txt`, interpreter: `gte_testall_int.txt`): the interpreter passed
1150; Lightrec stopped at test 52 (IR1 0 instead of -0x8000). A `cop2` probe in lightrec.c
printed the command the JIT ran: test 51's (`4a00c401`, lm=1), not test 52's (`4a058001`). The
test writes each command into its own code and calls FlushCache (A(44h)); the real BIOS
isolates the cache there and lightrec_mtc0 drops every block, the HLE BIOS did nothing, and
Lightrec did not see the CPU store as a code write. Fixed: psxbios FlushCache notifies
`CACHE_UNISOLATED` with PTR_1 and lightrec.c invalidates on it. Now 1150/1150 on Lightrec;
cost: about one full invalidation per game boot (`cpu: jit_full=` 1 per game over a minute of
Spyro, Crash 3, CTR, Crash Bash).
