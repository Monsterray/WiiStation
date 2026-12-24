# PS1 accuracy: measured gaps, and the Fast / Accurate plan

## Status (checked 2026-12-14 against develop 29b84b9a: no change since 2026-12-06)

Plan items 1-8: done 0, partly 2, open 6, dropped 0. Apart from GpuTiming Accurate's GPU busy
and DMA times (52831e2e), no commit since 2026-10-01 changes CPU,
timer, register or exception behaviour in `src/core/psx{hw,counters,mem}.c`, `lightrec.c` or
`psxinterpreter.c`; the gap table below is still the last ps1-tests measurement.
Note: the "GTE" section is stale. `src/core/gte.c` is the upstream accuracy port (fe798371,
2026-09-30) for both options, and it was already in the measured build 87d77c4.
Still open or partly (what is left):
- 1 Setting: no `Accuracy` key or menu item exists.
- 2 GTE: the upstream port is in; `gte/test-all` still stopped at case 51 of 1150 when measured.
- 3 Register behavior: ROM write protect, expansion 2/3 reads, register masks.
- 4 Exceptions: bus error on fetch from scratchpad/I/O, COPn unusable.
- 5 Timer frame length and sync modes.
- 6 Bus wait states per region.
- 7 CPI and an instruction-cache model.
- 8 DMA time: only GPU DMA has a per-word time (GpuTiming Accurate); the CPU is not charged.

### Re-measured 2026-12-22 (develop ee154bb9, preset light, Dolphin)

- The CPU, timer and DMA gaps below are unchanged: timers 82 of 111 lines, chopping 130 of 132, chain-looping 4 of 10,
  otc-test 9 of 15, access-time 17 of 22, io-access-bitwidth 41 of 64; dpcr SAME.
- **`gte/test-all` now passes all 1150 cases** (SAME). The "stops at case 51" notes below are out of date.
- **Frame length: the gap is 1.2%, not 6%.** The 16-bit counter wraps, so the readings lack 7 x 65536: 571,282 cycles on
  the reference PS1 (59.29 Hz) and 564,447 here (60.00 Hz); system clock/8 agrees (71,409 and 70,554). The reference
  matches a GPU clock of CPU x 11/7. An NTSC GPU crystal (53.693175 MHz, what `FrameRate` PS1 uses) would give 59.82 Hz,
  so which rate a US console has needs a measurement on one.
- **CD command timing (`cdrom/timing`, first run):** command replies take about 5,070 ticks, almost constant; a PS1
  averages 46,000-58,000 and varies. Sectors: 449,092 / 224,105 ticks at 1x / 2x, PS1 about 446,100 / 222,200. Pause
  complete: 526,000-1,026,000, changing from try to try; a PS1 about 1,010,000.
- `cdrom/getloc` fails (a seek past the end of the disc succeeds). It ran as a bare EXE with no disc: check it on a disc
  image before calling it a bug. `spu/memory-transfer`: 8 of 9 parts pass; the ninth (`testDMAReadToRamSyncMode0`) is not
  in the PS1 log, so it has no reference.
- `wsx.sh chain` stops after 120 s unless `--secs` is given: 10 tests x 2400 vblanks need `--secs 700` or several parts.

### Our own timing disc (2026-12-22)

`tests/ps1timing` is a disc image with 137 measurements for a real console and any emulator (its README says how).
First numbers, WiiStation ee154bb9 in Dolphin (default Fast timing) and DuckStation; the SCPH-9001 run is still to do:

| | WiiStation | DuckStation | Published SCPH-9001 |
|---|---|---|---|
| Frame, 240p | 564,480 (60.000 Hz) | 566,204 (59.817) | 566,108 (59.827) |
| Command reply (Getstat) | 5,104 | 25,080 | about 50,000 on a PSone, varies |
| Seek 10,000 sectors | 3,158,000 | 10,638,000 | not published in this form |
| Fill 320x240 | 48 | 5,955 | 6,070 for 256x256 |

- 480i frames have 263 lines in every field here; a 9001 alternates 263 and 262.
- `SPU_ENDX_448`: WiiStation's ENDX bit never came on within a second. Not looked into.
- Two reads of a timer in one compiled Lightrec block return the same value.
- Drawing takes almost no time in WiiStation: a 240x240 textured rectangle 64 cycles, DuckStation 57,682; 256 small
  textured rectangles 1,055 against 18,475.
- A memory card sector read takes 111,000 cycles here and 219,000 in DuckStation; a controller poll 3,300 and 8,800.
- Seeks past about 100,000 sectors all take 23,036,000 cycles here; DuckStation's keep growing (300,000: 29,185,000).

WiiStation must offer two options:

- **Fast**: the current emulation. Timing is an average tuned for games. It is the default.
- **Accurate**: timing and register behaviour as a real PlayStation shows them, at a cost in
  speed.

This file records what a real PS1 does that WiiStation does not, as measured on 2026-10-01
(main 87d77c4, Lightrec core synced to upstream a7464cc). It is the work list for the
Accurate option.

## How the gaps were measured

- Test programs: JaCzekanski's ps1-tests, release build-158, in `$PS1_TESTS/bin/`.
  Each test has `psx.log`, its console output on a real PlayStation, in
  `$PS1_TESTS/ref/`.
- Run: `bash scripts/wsx.sh chain NAME scripts/chains/ps1tests.txt --dol <dol>` (10 tests,
  2400 vblanks each, about 8 minutes on Lightrec in Dolphin). Use the HLE BIOS: only its
  printf reaches `tty.log`.
- Compare: `python scripts/ps1tests_check.py [.runs/BASE] .runs/RUN`. Each line is matched to the
  PS1 line with the same label. The result per test is SAME, or the lines that differ. With a base run,
  the check fails (exit 1) only on a line that the base has right and the run does not; exit 4 means that
  there was nothing to judge (no `PS1_TESTS`, a test with no output).
- Runs kept: `.runs/ps1t_main2` (main) and `.runs/ps1t_p2b` (phase 2 before the merge). The
  two give the same output on every line. These gaps are in the shared code, not in one core.
- The procedure is also in `.claude/skills/wiistation-diagnostics/references/test-roms.md`.

## Result per test

| Test | PS1 lines that differ | What is wrong |
|---|---|---|
| dma/dpcr | 0 of 6 | Nothing: SAME |
| cpu/code-in-io | 3 of 10 | Code that runs from the scratchpad, the MDEC or the IRQ registers must cause a bus error (exception 6). WiiStation runs it. |
| cpu/cop | 15 of 19 | The test stops after `testCop0InvalidOpcode`. `SWC0` with COP0 disabled must cause an exception; the test does not continue. |
| cpu/access-time | 17 of 22 | No bus wait states (see "CPU and bus timing"). |
| cpu/io-access-bitwidth | 42 of 64 | Register width and mask behaviour (see "Memory map and registers"). |
| timers | 82 of 111 | CPU cycle count, frame length, timer sync modes (see "Timers"). |
| dma/chain-looping | 4 of 10 | DMA takes no CPU time; a self-referencing linked list hangs the test. |
| dma/chopping | 130 of 132 | DMA chopping and block size have no effect on time. |
| dma/otc-test | 9 of 15 | The test stops after `testOtcWontStartWithoutStartFlag`; the 9 later tests (OTC/DMA6 direction, sync modes, control bits) do not run. |
| gte/test-all | 2 of 5 | 51 of 1150 cases pass, then the test stops at the first failure. |

## GPU (2026-10-19)

`scripts/chains/ps1tests_gpu.txt` runs the 14 ps1-tests GPU tests that have a real-PS1 result
(`bin/gpu/<test>/psx.log` or `vram.png`) under Soft Fast, Soft Timed and OpenGX;
`python scripts/ps1tests_gpu_check.py [.runs/BASE] .runs/NAME` prints PASS/FAIL per test and renderer
(same exit codes; a test is worse than in the base when more of its lines or pixels are wrong).
With `SoftGpuMode` Accurate (`src/plugins/gpu/soft/acc.c`) both soft plugins pass all 13 picture and
register tests; `gpu/bandwidth` (GPU and DMA speed) needs `GpuTiming` Accurate as well.
Hi-Fi passes the 6 tests that check state, not colour (mask-bit, gp0-e1, clut-cache,
texture-flip, texture-overflow, vram-to-vram-overlap); Fast (the P.E.Op.S. code) passes 2
(Soft Fast: clipping, transparency) or 3 (Soft Timed: also vram-to-vram-overlap); OpenGX 1
(clipping). Soft Fast with GpuTiming Accurate gives gpu/bandwidth's 14 timings within 3%.

## CPU and bus timing

- **Cycles per instruction.** Lightrec and the interpreter charge 1.75 cycles for each
  instruction (`cycle_multiplier` 175, as in PCSX-ReARMed). A busy loop that takes 1000
  cycles on a PS1 measures 1769 (`timers`: "1000 cycles delay").
  - The PS1 executes from the instruction cache at about 1 cycle per instruction. A cache
    miss costs a RAM burst. 1.75 is an average over game code.
- **Bus wait states.** WiiStation charges the same time for every load (about 1.77 cycles,
  the CPI above). A PS1 charges per region and width (`access-time`, cycles per access):

  | Region | PS1 8/16/32-bit | WiiStation |
  |---|---|---|
  | RAM | 5.2 / 5.3 / 5.1 | 1.77 |
  | BIOS ROM | 7.6 / 12.9 / 24.9 | 1.77 |
  | Scratchpad | 1.5 / 1.1 / 0.9 | 1.73 |
  | Expansion 1 | 6.9 / 13.7 / 25.7 | 1.77 |
  | Expansion 2 | 11.0 / 26.0 / 56.0 | 1.0 |
  | Expansion 3 | 6.7 / 6.1 / 10.0 | 1.77 |
  | I/O registers (DMA, pad, SIO, IRQ, timers, GPU, MDEC) | about 3 | 1.0 |
  | CD-ROM registers | 8.0 / 14.0 / 25.9 | 1.0 |
  | SPU registers | 18.0 / 18.0 / 38.9 | 1.0 / 1.0 / 3.0 |
  | Cache control | 1.0 / 1.9 / 1.9 | 1.77 |

- **DMA time.** A DMA does not take CPU time (`chain-looping`: work with no DMA took 16040
  ticks on a PS1 and 12264 in WiiStation, the same as with a DMA). A GPU DMA of 8192 bytes
  takes 549 cycles at any block size; a PS1 takes 5000-22800, by block size (`chopping`).

## Timers

- **Frame length.** Timer 0/1/2 on the system clock count 105,695 per frame; a PS1 counts
  about 112,530 (6% more). The dot clock counts 112,888 (PS1 112,030) and hblank counts 262
  per frame (PS1 263).
- **Jitter.** A PS1's frame readings vary by about ±20 ticks; WiiStation's by ±6.
  Lightrec's idle-loop skip (`OPT_DETECT_IDLE`) made them constant: it is off for this
  reason (deps/lightrec/lightrec-config.h).
- **Sync modes.** Timer 0 sync modes 0-3 (pause or reset at hblank) give other counts than a
  PS1 at every resolution (`timers`, "Testing Timer0 sync modes").
- **Hblank-clocked Timer 1.** Over 5000 cycles it counts 4; a PS1 counts 2-3 (this follows
  from the CPI above).

## Memory map and registers

From `io-access-bitwidth` (write 8/16/32 bits, read back 32/16/8 bits):

- **BIOS ROM is writable.** A PS1 ignores writes to 0xBFC00000 and reads the ROM word
  (`0x3c080013`); WiiStation reads back the value written.
- **Expansion 2 (0x1F802000)** must read `0xffffffff`. Expansion 3 (0x1FA00000) keeps only
  some byte lanes (`0xff785678`). WiiStation reads back what was written, or 0.
- **Register masks.** DMA0 address keeps 24 bits (`0x345678`). DICR (0x1F8010F4) and I_MASK
  keep only their defined bits. Timer target, MDEC status, SPU control and CD-ROM status
  read back other values than a PS1.
- **Narrow I/O writes.** A PS1 widens an 8/16-bit write to some registers (pad, SIO
  control); some 32-bit writes crash a PS1 (`--CRASH--` in the log). WiiStation stores them.

## Exceptions

- Instruction fetch from the scratchpad and from I/O must cause a bus error (`code-in-io`).
- Coprocessor-unusable and invalid-opcode behaviour for COP0-COP3 and SWC0-SWC3 (`cop`).

## GTE

`gte/test-all` passes 51 of 1150 cases, then stops. WiiStation's `gte.c` is the
paired-single rewrite (fast, less exact). The upstream PCSX-ReARMed GTE port passes the
AmiDog GTE opcode tests (`references/test-roms.md`, "AmiDog psxtest_gte") but costs
+12-16% per GTE command on the Wii. It is the Accurate option's GTE.

## The Accurate option: plan

One setting selects the option; each item below is a part of it. The Fast option keeps
today's code paths, so its speed does not change.

Three parts exist already, each a Fast/Accurate setting of its own (SETTINGS.md, section 2):
- `CpuTiming` (Lightrec): charges the cycles a PS1 CPU waits for the GTE and the
  multiply/divide unit.
- `GpuTiming` (OpenGX, Soft Fast): keeps the GPU busy for each command and transfer, as
  gpulib measures it.
- `SioTiming` (2026-10-02, sio.c): a controller byte takes its 8 bits at the baud rate (32 us
  at 250 kHz) and the /ACK comes 450 cycles later (DuckStation's measurement, 6.8..13.7 us).
  PadTest DX measures 33.0 us and 13.0..13.6 us with it (Docs/testing/CONTROLLER_TESTING.md); Crash
  Bash plays its recording to the same screen. Memory card bytes keep the Fast timing: their
  state machine reads the reply buffer at the write, and a card bug costs saves.
The controller protocol itself (multitap long reads, empty slots, addresses) is not an
option: it was wrong, and is now as on a PS1 in both (PadTest DX's matrix, 12 of 12 cells).
The measurements above are with both at Fast (the defaults). With both at Accurate
(`.runs/ps1t_520_acc`, 5.2.0) every test line is the same: these tests hardly wait for the GTE
or the multiply/divide unit, and `dma/chopping` still never sees the "GPU busy" state that a
PS1 reports. The Accurate items below are new work, not the two settings switched on.

1. **[open]** (no `Accuracy` key in `src/wii/GamecubeMain.cpp`; `CpuTiming`/`GpuTiming` are
   separate keys at lines 339-340) **Setting.** `Accuracy = 0` (Fast, default) / `1` (Accurate) in `settings.ini` (was settingsRX2022.cfg), the
   per-game files and the chain lines, with a menu item. Accurate sets `CpuTiming = 1` and
   `GpuTiming = 1` and turns on the items below as they are done. A change resets the game,
   as a CPU core change does.
2. **[partly: the upstream port is the only GTE, in both options (fe798371); `gte/test-all`
   still stops at case 51 of 1150, so a further fix is needed]** **GTE.** Accurate uses the upstream GTE port (tests/gte_ab shows the differences).
3. **[open]** **Register behaviour** (`psxhw.c`, the Lightrec map table in `lightrec.c`): ROM write
   protect, expansion 2/3 read values, register masks. These cost almost nothing; most can go
   into both options once each one is checked against games.
4. **[open]** **Exceptions.** Bus error on instruction fetch from scratchpad/I/O; COPn unusable.
   Lightrec must end a block on such a fetch.
5. **[open]** **Timer frame length and sync modes** (`psxcounters.c`): compare with the hardware
   numbers above. A fix here changes every game's timing, so check the game recordings
   (`scripts/chains/replay3.txt`, `replay_rest.txt`) and re-record those that drift.
6. **[open]** **Bus timing.** A per-region wait-state charge in the I/O callbacks and for RAM/BIOS
   accesses that Lightrec makes direct. The largest cost: direct accesses would need a
   cycle charge in the generated code.
7. **[open]** **CPI.** A cycle cost per instruction class and an instruction-cache model in place of the
   flat 1.75. This is the most expensive item; do it last and only for Accurate.
8. **[partly: GpuTiming Accurate gives GPU DMA a per-word time (52831e2e,
   `src/core/psxdma.c:173,199`); the CPU is still not charged, and block size and sync mode
   still change nothing]** **DMA time.** Charge the CPU for DMA by block size and sync mode (`psxdma.c`).

Check each item with `ps1tests_check.py` (the lines it fixes go to SAME) and with the game
chains (no game breaks). Record the result in this file.
