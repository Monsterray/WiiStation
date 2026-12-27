# Testing the controller subsystem

Written 2026-09-21. Two tools, because the input path has two halves that fail for
different reasons and neither tool can see the other's half.

## 1. The maths, on the host

`tests/psx_analog_test.c` compiles with any host compiler and runs every possible input
through the conversion the Wii runs, because `src/wii/gc_input/psx_analog.h` is plain C
with no libogc in it. The drivers call the same header functions (`psx_stick_out`, `psx_tilt_g`,
`psx_unit_*`, `psx_dpad_unit`), so the test includes them and copies no constants. `sh tests/menu_engine/run.sh`
runs it. It covers the conversions only: which axis a driver reads, driver dispatch and the active-low
D-pad bits are covered by the PadTest DX matrix (section 3), which runs the real GameCube driver,
including a GameCube pad on seat 2C with its left stick on the D-pad (`padanalog` lines).

```
cc -O2 -o psx_analog_test tests/psx_analog_test.c -lm && ./psx_analog_test
```

For each controller it asserts that rest reads exactly 128, that both 0 and 255 are
reachable, that the curve never steps backwards, and that no long run of raw positions
produces the same output. That last one is what catches the interesting failure: a stick
whose travel is partly wasted still reaches both ends, it just gets there too soon.

What it looked like before the stick path was fixed:

| | rest | full deflection at |
|---|---|---|
| GameCube | 128 | 72 % of travel |
| Classic Controller | 128 | 54 % of travel |
| Wiimote + Nunchuk | **126** | 72 % of travel |

Two gains were being applied one after the other: each driver's own scaling, then a fixed
x1.40625 in the pad plugin. The Nunchuk also centred on 127 rather than 128, so it drifted
at rest. All three now read 128 at rest and use their whole travel.

The numbers each driver scales by are repeated in the test rather than included from the
drivers, which need libogc. A driver that changes its scaling without changing the test
will not be caught, so the test prints the ranges it used.

`tests/psx_trigger_test.c` does the same for Instant Trigger (`src/wii/gc_input/psx_trigger.h`, the one
latch every driver with analog triggers calls): setting Off gives the pad's own click and nothing else, On
presses from `TRIGGER_ON` (40 of 255) and lets go at `TRIGGER_OFF` (24), and the band between holds
whichever state the trigger had, so a resting or noisy trigger does not chatter. `sh tests/menu_engine/run.sh`
runs it. Which analog value each driver passes in is covered live: `bash scripts/instant_trigger_check.sh`
runs PadTest DX twice (setting On, then Off) while the DSU pad (`scripts/dsu_pad.py set "L=0.3"`) holds L
at 30 % of its travel, a pull that is below Dolphin's click (90 %); the game must see L1 with the setting
On and not with it Off. Drivers: GameCube pad (`PAD_TriggerL/R`), Classic Controller (wiiuse's shoulders),
USB pads (`PADStatus.triggerLeft/Right`; on the automatic layout, a trigger role bound to the Brake or
Accel axis, `hid_map_trigger`, tested in `tests/hid_layout_test.c`). The Wii Remote, Wii U Pro Controller
and Wii U GamePad have digital L/R only. The GameCube pad's real click point was not measured: no Wii time
was used, and Dolphin's pad model clicks at 90 %.

`tests/seats_test.c` checks the seat arithmetic: which PlayStation seat each virtual controller is
(ports 1 and 2, multitap slots 1A-2D, Co-Op players 1-8 of each port; `src/wii/gc_input/seats.h`)
and every number taken from it, for each of the 26 seats with each port set to a pad, a multitap or
Co-Op: the script port (`p1`, `p1b` ... lines), the auto-assign slot order and GameCube pad of each
multitap slot, which seats the manual assignment skips, the player LED, the menu marker's number
and label for each controller family, Configure Buttons' Next Pad list and port, the Players page's
port, the analog note ("Port 1C"), the fast-forward seat, the seat PadMirror copies, port 1's first
seat (Official achievements), and the light gun's Wii Remote channel. `sh tests/menu_engine/run.sh`
runs it: run.sh cuts the functions that hold these numbers out of `PadSSSPSX.c`, `PlugPAD.c`,
`players.c`, `ConfigureButtonsFrame.cpp` and `PlayersFrame.cpp` with `sed` (one line, wrapped as a
`real_*` function, from `UpdateState`, `SSS_PortStart`/`SSS_PortByte` and
`auto_assign_controllers`) and the test runs them against stubs. The table they make must match
`tests/seats_golden.txt` (352 lines, recorded before the seats.h refactor), and so must a second
table from the expressions seats.h replaced, copied into the test. run.sh then changes one call site
at a time in a copy of its file (15 mutants) and each must make the table differ. A function or
line that was renamed or reworded is no longer cut out, and the build stops on the undeclared
name: update the `sed` lines in run.sh with it. A difference in the table means a controller plays
another seat, lights another LED or answers a script it did not before: say so in the commit, do
not re-record the table.

The table's `led=` column is the player number a seat shows (seats.h `seat_led`, 0..7). A Wii
Remote lights `seat_led_mask` of it: players 1..4 one LED each, Co-Op players 5..8 two or three
(P5 = LEDs 1+4, P6 = 2+4, P7 = 3+4, P8 = 1+2+3); a multitap slot lights its one LED, A..D = 1..4.
The test checks all eight masks. Before Q19 a, Co-Op players 5..8 lit LEDs 1..4 again, so the
`led=` column of Co-Op seats 14..17 (port 1) and 22..25 (port 2) was re-recorded on 2026-12-10 (4..7
where it was 0..3). That was a decided change, the one exception to the rule above.

## 2. The live path, in a running game

The maths being right does not prove a press arrives. There are two moving parts:

**A scripted pad.** `padsweep <vblank>` in `sd:/wiistation/autoinput.txt` makes the GameCube
driver read a generated sweep instead of the pad from that vblank on: each stick axis
walked end to end a step per vblank, then each button held on its own. The substitution
happens at the very top of `controller-GC.c`, where the raw libogc reading is taken, so
everything below it -- that driver's own conversion, the pad plugin, the sensitivity gain,
the PlayStation packing -- runs on it exactly as on a real pad. It repeats, so a run
started before the game has finished loading still catches a whole sweep. Being inside the
emulator, it works on real hardware as well as under Dolphin.

**A pad timeline.** In a debug build `perf_pad_event` (`src/wii/perf_prof.c`) records one
line each time what a virtual port hands the PlayStation changes, with the driver's own
output beside the final bytes, and writes `sd:/wiistation/padtrace.csv` on every perf report.
Repeats are dropped, so a stick held still costs one line. Release builds compile it out.

Running it, with any game that polls the pad:

```
printf 'padsweep 1200\n' > <sync>/wiistation/autoinput.txt
DOLPHIN_ARGS="-C Dolphin.Core.SIDevice0=6" scripts/dolphin_run.sh out 160 \
    <that autoinput file> <settings with PadType1=1> <an autoboot file>
python scripts/sdimage_read.py <User>/Load/WiiSD.raw wiistation/padtrace.csv out/padtrace.csv
python scripts/padtest.py check out/padtrace.csv
```

`-C Dolphin.Core.SIDevice0=6` is needed: SIDEVICE_GC_CONTROLLER. Without a GameCube
controller on the port, `PAD_ScanPads` reports nothing connected, no driver is assigned to
the virtual port, and the trace holds one line saying so (`type` of `-`).

Since 2026-10-12 (c6e0f59) the test profiles bind no host device to Dolphin's GameCube pads,
and Dolphin then reports the pad as not connected, SIDevice0 or not: every Dolphin run showed
`carry: ... gc=0` and the PadTest DX matrix passed only the 3 cells without GameCube pad 1
(measured 2026-10-19, with the 5.14.0 DOL too). Now a script that drives pad 1 (`padsweep`
or `gcpress`) makes it count as plugged in (`autoinput_gcpad`, `GC_SCAN` in controller-GC.c):
the matrix is 12/12 again.

**Host button combinations.** `gcpress <vblank> <hex>` holds raw GameCube buttons (libogc
`PAD_BUTTON_*`/`PAD_TRIGGER_*`, e.g. `1060` = L+R+Start) on pad 1 for 10 vblanks, on top of
the pad, up to 8 lines. It goes through the driver, so it presses what the PSX press lines
cannot: the ANALOG button, the screenshot. `scripts/autoinput/medievil_analog_combo.txt`
presses ANALOG in MediEvil at vblank 6800; tty.log then has `analog vbl=6800 Port 1: Analog
(red light)` and the pad lines go from `id=41` to `id=73` (Docs/guide/ANALOG_BUTTON.md).

`padtest.py check` reports, per port, how much of 0..255 each axis covered and how many
buttons moved a bit of their own. It deliberately does not know which bit belongs to which
button: it asserts only that each press moves exactly one bit and that every press moves a
different one, which tests that the mapping is complete and one-to-one without hard-coding
the bit order, the active-low sense or the byte swap.

Two numbers in it are worth knowing:

- **193, not 256.** A GameCube stick has 193 usable positions (-96..96), so a perfect
  sweep of one produces 193 distinct PlayStation values. The check is that the values are
  finely graded and reach both ends, not that all 256 appear.
- **14, not 16.** The default GameCube mapping reaches fourteen of the PlayStation's
  sixteen buttons. L3 and R3 are "None" by default and no press can produce them.

A real result, Ape Escape under Dolphin, which is a good test because the game refuses to
start without an analog pad and uses both sticks throughout:

```
port 0: 2047 records, driver 'G'
  lx     0..255    193 distinct
  ly     0..255    193 distinct
  rx     0..255    193 distinct
  ry     0..255    193 distinct
buttons: rest word ffff, 14 distinct single-bit presses seen
pad path intact
```

Every one of the 193 raw stick steps produced a different value at the other end: no part
of the travel does nothing.

## 3. A test disc to look at

The trace says what the emulator handed the game. A PlayStation program written to display
the pad says what a program actually receives, on screen, which is the check a person can
make in two seconds. Two exist and both run in WiiStation:

**PadTest 1.1** by Shendo and ggrtk -- https://github.com/ShendoXT/padtest, a bin/cue in
the release zip. **This is the one to use.** It shows both ports side by side, whether each
is in digital or analog mode, every button, and each stick twice over: as a crosshair in a
circle and as numbers. Running it with `padsweep` gives a frame dump in which the crosshair
walks the circle and the numbers run the range, which is the whole path confirmed by eye.
Its README says it uses direct SIO access and "may not work on emulators" -- it works here,
because that SIO protocol is exactly what `SSS_PADpoll` implements.

**PadTest DX** -- the same program, forked to github.com/Monsterray/padtest and cloned to
`../padtest`, ported to PSn00bSDK (installed at `$PSN00BSDK`) and extended for
this work. Build it with `bash build.sh` in that folder. Since 2.4.0 (2026-10-02) it reads
both ports as a game does, multitaps included: per frame and port a request (TAP byte 01h),
the long read of all four slots, and a single-slot read of each other slot (01h..04h);
every rule and its source is in the fork's `docs/PROTOCOL.md`. On screen: a pad on its own
port as before (raw reply, `cfg n/16`, `btn n`, `axes`), a multitap as four slot blocks and
a `probe` line. Each frame it copies a status block to VRAM (640,256), 64x32 halfwords,
layout in the fork's `include/dx.h` (version 4). One command runs the **controller
matrix** -- a dozen setups in one Dolphin boot -- and prints one line per setup:

```
bash scripts/padtest_dx.sh               # about two minutes; -v for what each cell received
bash scripts/padtest_dx.sh --cells taps_ct1,switch_ct1   # some cells; --frames for pictures
```

`python scripts/padtest_dx.py cells` lists the cells: ports None / GameCube pad / Multitap,
slots filled or empty, ControllerType 0/1/2, a multitap -> pad -> multitap switch while the
ROM runs (`padtype` lines), and two cells with `SioTiming=1` that also check the byte and
/ACK times against hardware. GameCube pad 1 (the only one in Dolphin's test profile) plays
port 1 or slot 1A through the real driver (`padsweep 1 fast`), in one cell on seat 2C with its
left stick set to the D-pad (`padanalog`, checks LX and LY read exactly 0, 128, 255; the D-pad
buttons are still sent to the game too, by design: expect both in the report); every other port and slot
gets the input script's `sweep`, which presses the buttons in an order of its own, so a
controller that turns up in the wrong slot fails its cell. `python scripts/padtest_dx.py
show VRAM.BIN` prints one status block. The ROM goes on the test profile's card
(`.dolphin`) only. Use `vram_NN.bin` for the block, not for pictures: the hardware GPU draws
on the GX side, so the dump holds uploads, not the rendered screen.

The settings beside the ports have two runs of their own, 59 and 18 cells (debug build only; a chain holds 64 games):

```
bash scripts/padtest_dx.sh --settings                          # about eight minutes
bash scripts/padtest_dx.sh --remotes                           # the wm_ cells, about three minutes
bash scripts/padtest_dx.sh --settings --cells gun_mouse,slot_2 # some cells
python scripts/padtest_settings.py cells                       # the list, with each cell's settings
```

| Cells | What they check |
|---|---|
| `rumble_*` | `RumbleEnabled` On and Off, and both players of a Co-Op port, for each of the two motors |
| `wm_*` | Wii Remotes through libogc's WPAD, played from outside the emulator (below) |
| `gun_*` | `PadLightgun1..10`; with the input script's pointer (`irfake`) and `sweep`, what a fake remote cannot give: GunCon X/Y and mouse movement exact to the byte, and all 14 buttons through the gun's mask |
| `auto_*` | `PadAutoAssign`: ports, one multitap, both, with four GameCube pads and four Wii Remotes. A multitap's slots A..D get pads 1..4; with a plain port 1 and a multitap on port 2, port 1 gets pad 1 and slots A..C pads 2..4, or Wii Remotes when pad 1 is the only one (`auto_tap2_one`) |
| `assign_*` | `PadAssign1..10`, each with every value 0..3 |
| `analogauto*` | `AnalogAuto` with every Controller Type: the mode at power-on |
| `mirror_*` | `PadMirror` on port 2 and in multitap slots, and that a port with its own pad keeps it; `mirror_drop`: port 1's pad is unplugged in the game, and both ports go empty and come back |
| `drop_*` | GameCube pad 1 unplugged in the game: for 20 vblanks (within the grace time, the port never goes empty) and for 40 (empty, then the pad plays again) |
| `coop_*` | `CoopPlayers` 1..8 on each port, every button layout, two players in one pad |
| `slot_*` | `LoadButtonSlot` 0..5, from a button file that the script writes |

How it tells one pad from another, and one motor state from another:
- `gcpads <1..4>` in an input script (debug builds) makes GameCube pads 1..N count as plugged in. Each runs
  `padsweep 1 fast` in an order of its own, so the order the ROM sees names the pad that plays a seat.
- `gcpress <vblank> 8000` (debug builds) unplugs GameCube pad 1 for 10 vblanks: 8000h is no button, and the driver's scan does not see
  the pad (`GCPRESS_UNPLUGGED`, `controller-GC.c`). The `drop_*` cells and `mirror_drop` count the ID changes PadTest DX saw: 1 is a
  port that answered from start to end, 2 one that was empty once.
- `gcmotor game=1 pad=0 asked=1 motor=1` in `tty.log` (debug builds): what the game asked of GameCube pad 1's
  motor (`asked`), and what the pad was told (`motor`, 0 with `RumbleEnabled=0`).
- Four emulated Wii Remotes are connected, also for the cells that do not press anything on them.

**Fake Wii Remotes (the `wm_` cells).** wii-bench's `fake_wiimote.py` (its `docs/targets.md`, "Fake Wii Remotes")
plays the four emulated remotes over Dolphin's DSU client: no keyboard, mouse or focus. libogc's WPAD and
the drivers in `src/wii/gc_input/` see real remotes. `FAKE_WIIMOTE` in `~/wii-tools.env` names the file; it is run
from its checkout, not copied. Without it `--remotes` says `NO-RESULTS` and exits 2.

| Cell | What it checks (what PadTest DX received) |
|---|---|
| `wm_connect` | four remotes disconnect and connect again; each one's button reaches its own multitap slot only |
| `wm_buttons` | each of the 11 buttons on its own, default mapping; A and B do nothing |
| `wm_nunchuk`, `wm_classic` | every mapped button in turn; each stick axis reads exactly 0, 128 and 255 |
| `wm_guncon` | four aims, X within 9 and Y within 6 of the expected value; off screen is 1, 10; B, A and 1 are the gun's buttons |
| `wm_justifier` | ID 31h; only the two buttons mapped to its bits get through |
| `wm_mouse` | ID 12h; movement right and down, 0 at rest, left and up; both buttons. The pointer glides for 50 vblanks each way, with three looks in them, so host delay does not matter |
| `wm_drop`, `wm_wake` | the connection drops in the game, with a button down in `wm_drop`; the port is empty (FFh, no /ACK), then the seat plays again (hotkey; a button of the remote) |
| `wm_drop_ds` | the same drop with Controller Type 1 and the pad in analog mode: empty while the remote is gone, then 73h again, nothing pressed, sticks at 80h |
| `wm_drop_tap` | the remote of one multitap slot drops: only that slot goes empty, the other three play on, and it comes back |
| `wm_drop_coop` | two remotes in a Co-Op pad: the port stays while one of them is there, is empty when both are gone, and comes back with the first |
| `wm_idle` | the drop of `wm_drop` after the 300 s idle timeout; only with `--remotes --cells wm_idle`, over six minutes |
| `wm_plug` | a Nunchuk and a Classic Controller plugged into plain remotes in the game: each seat plays with the new mapping |
| `wm_pull` | the same two pulled out in the game: each seat goes on as a plain remote |
| `wm_plug_coop` | a Nunchuk plugged into the remote of a Co-Op player in the game |
| `wm_swap` | Nunchuk, Classic Controller, Nunchuk on one remote in the game, and no press that nobody made |
| `wm_auto_ports`, `wm_auto_tap` | `PadAutoAssign` with no GameCube pad: Classic Controller first, then Nunchuk, then plain remotes |

- Timing: the script line `vbltick 5` (debug builds) writes `pts game=2 vbl=60 wpad=0,1,2,-1` to Dolphin's log every
  5 vblanks (every vblank for `wm_mouse`; `wpad`: `WPAD_Probe` of each channel: 0 no extension, 1 Nunchuk, 2 Classic, -1 no remote). Each command waits
  for the line of its vblank, so a slow PC does not move it. `padtest_settings.py remotes OUT.txt CELLS` writes the commands.
- The aim's tolerance: the tool promises libogc's `ir.x`, `ir.y` within 14 and 10 pixels, and the GunCon is `x / 1.72 + 75`,
  `y / 2 + 25`: 9 and 6 with the rounding.
- `pts_remote_dumps.txt` saves the status block on the way, so that one cell can check several moments.
- `.runs/padtest_remotes.fw.err` says which line the tool waited for in vain.
- A remote that is gone leaves its port empty since 2026-12-26 (the rule: "A controller that goes away" below). PadTest DX
  keeps its press counts over the gap, but starts the order of the presses again.

Limits of the run:
- A chain line holds 254 characters and 17 settings, and numbers only: no string settings. The Co-Op custom
  buttons are strings, so `padtest_dx.sh` sets them for the whole run.
- The order of the cells matters. `tty.log` holds 64 KiB and PadTest DX fills it within seconds, so the
  rumble cells are first. The Wii Remote cells are next: WiiStation lets a still remote go after 300 s
  (`WPAD_SetIdleTimeout`). After that a gun seat reads 41h. `--cells` adds `wm_connect` and `wm_plug` where a cell needs them.
- An automatic assignment stays in `PadTypeN` and `PadAssignN` for the games after it, so a cell names the ones it needs.
- The rumble cells run PadTest 1.1 (from the game library). PadTest DX 2.4.0 sends a multitap's long read to a plain port too, and
  its bytes stop the motors again on the same frame.
- With a DualShock, `AnalogAuto` Config (1) looks the same as Off, because the ROM chooses analog itself;
  `scripts/chains/analog_regress.txt` has games for it.

### A controller that goes away in a running game

What WiiStation does since 2026-12-26 (`host_gone` and `host_vblank`, `src/wii/PadSSSPSX.c`; release builds too): the port, or the multitap
slot, gives no answer, as on a PlayStation with the pad unplugged. The emulated pad keeps its mode, rumble map and config
state, so it comes back as it was.
- Grace time: 15 vblanks (a quarter of a second), in which the pad is at rest. A GameCube pad has 8 missed scans before them.
- Only a seat whose controller answered when the game started, or went on from the menu, can go empty. A Wii Remote still
  connecting at the start changes nothing: its seat is as before (Manual: a pad at rest; Automatic: no pad).
- On a Wii Remote the remote counts, not its extension: a Nunchuk pulled out or swapped does not empty the port. The seat
  takes the mapping of what is plugged in now (`wpad_seats_follow`, `src/wii/PlugPAD.c`), so a remote whose Nunchuk was pulled
  plays as a plain remote, with tilt as the left stick by default. A light gun seat that gets a Classic Controller is a pad.
- A Co-Op port is empty when all its players' controllers are gone. A pad that mirrors port 1 (`PadMirror`) goes with port 1.
- A light gun or mouse seat follows the same rule. A port that an input script plays never goes empty.
- A remote that sleeps after 300 s without input (`WPAD_SetIdleTimeout`) is gone too: the game pauses until a button wakes it.
- Debug builds write `pad vbl=N p=SEAT controller gone` (or `back`) to `tty.log`.

`scripts/pad_hotplug.py` takes port 1's controller (`--pad`: port 2's, or one of a multitap) away for 5 seconds in a game that runs, gives it back, and says
from measurements how the game took it (Dolphin, debug build; one boot per game, about a minute):

```
python scripts/pad_hotplug.py padtest                        # proof: what PadTest DX receives in each mode, plain and on a multitap
python scripts/pad_hotplug.py run spyro9000 ctr9000 --pictures   # games, from save states (wsx.sh states)
```

The input-script line is `padgone <port> <from> <to> <mode>` (debug builds, one per script). It works where the
PlayStation reads the pad (`src/wii/PadSSSPSX.c`), not in a controller driver:

| Mode | Between the two vblanks | After |
|---|---|---|
| `none` | nothing changes: only counted, the run to compare with | |
| `rest` | the controller answers as before, nothing pressed: a Wii Remote that dropped, before 2026-12-26 | as it was |
| `digital` | a digital pad, 41h, nothing pressed; no config commands | as it was |
| `empty` | no answer: what WiiStation does now | as it was |
| `replug` | no answer | a pad just powered on: a DualShock is digital, its rumble map and config mode gone |

`perf.log` gets a `padgone:` line for before, during and after: vblanks, presents, reads and those with no answer, the
IDs answered, 43h and 44h commands, reads with a button down. The script's `--help` says how a verdict is made. `rest`
gives the same RAM as a player who presses nothing, so a game cannot notice it (checked in each game below).
On a multitap port `1a`..`1d` (or `2a`..`2d`) names
the slot that goes away, `1` is `1a`, and only the reads that ask that slot count.

Results of 2026-12-26 (`empty` and `replug` paused every game the same way or not at all; `digital` was ok in every
row, and an analog pad was 73h again after it):

| Game (state) | Pad when it went | `empty`, `replug`: what the game does | ID after `empty` / `replug` |
|---|---|---|---|
| Spyro the Dragon (`spyro9000`) | 41h | opens its pause menu; waits for a press | 73h / 73h |
| Spyro the Dragon (`spyro9250a`) | 73h | the same | 73h / 73h |
| Spyro 2 (`spyro2_9500a`) | 73h | opens its pause menu (Guidebook); waits for a press | 73h / 73h |
| Crash Team Racing (`ctr9000`) | 41h | pauses, "Controller 1 is unplugged"; waits for a press | 73h / 73h |
| Crash Team Racing, 4 players, slot A or B of a multitap (`ctr24400`) | 41h | pauses, "Controller 1A is unplugged" or "1B"; waits for a press | 41h / 41h (Controller Type 0) |
| Crash Bash (`crashbash5900`) | 73h | pauses, "is unplugged, please insert a controller"; waits for a press | 73h / 73h |
| Crash Bash, on its loading screen (`crashbash4560`) | 73h | loads on, no message | 73h / 73h |
| Soul Reaver (`soulreaver9000`) | 41h | pauses, "No controller in controller port 1"; waits for a press | not noted |
| Gran Turismo 2 (`gt2_9600`) | 73h | opens its pause menu; waits for a press | 73h / **41h** |
| Bomberman Party Edition (`bomberman4600`) | 41h | opens its pause menu; waits for a press | 41h / 41h (Controller Type 0) |
| Micro Machines V3 (`mmv3_4800`) | 41h | pauses, "Please replace the controller"; goes on by itself | 41h / 41h |
| MediEvil, AnalogAuto Config (`medievil3700a`) | 73h | "Controller removed or unsupported type"; goes on by itself | 73h / 73h, 600 vblanks after the game asked |
| Ape Escape (`ape3900`) | 73h | plays on | 73h / 73h |
| Vagrant Story (`vagrant10400`) | 73h | plays on | 73h / **41h** |
| Silent Hill (`silenthill8000`) | 73h | plays on | 73h / **41h** |
| Final Fantasy VII (`ff7_10500`) | 41h | plays on | 41h / 41h |
| Rayman (`rayman3700`) | 41h | plays on | 41h / 41h (Controller Type 0) |
| Tobal 2, against the computer (`tobal2_1700`) | 41h | plays on | 41h / 41h |
| Tobal 2, player 2 on port 2 (`tobal2_8400_2p`) | 41h | plays on | 41h / 41h |

- No game hung, crashed or lost its input.
- `empty` never cost a game its analog mode. `replug` did in Gran Turismo 2, Vagrant Story and Silent Hill: they ask the
  new pad with 43h and send no 44h, so the pad stays digital until ANALOG is pressed (AnalogAuto was off). So a
  controller that comes back must keep its mode, as `empty` does.
- MediEvil and Silent Hill stand in a quiet scene in their states (a talk box; the street).
- Not tested: a controller that goes away while a game writes its memory card.

The real path, with a fake Wii Remote that drops and comes back (`python scripts/pad_hotplug.py remote STATE`, needs `FAKE_WIIMOTE`; no
`padgone` mode, and no line of the input script plays port 1), 2026-12-26:

| Game (state) | What the game does | ID before / after | Reads unanswered in the 300 vblanks |
|---|---|---|---|
| Crash Bash (`crashbash5900`) | pauses, "is unplugged"; waits for a press; the presses act | 73h / 73h | 283 of 300 |
| Gran Turismo 2 (`gt2_9600`) | opens its pause menu; waits for a press; the presses act | 73h / 73h | 281 of 300 |

The commands that need options: `--pad 1a` or `--pad 1b` with `--set ControllerType=0` for `ctr24400`, `--pad 2` for
`tobal2_8400_2p`, `--set AnalogAuto=1 --end 1300` for `medievil3700a`, `--set ControllerType=0` for `bomberman4600` and
`rayman3700`.

What it found on 2026-09-23, against psx-spx, DuckStation, MiSTer's PSX core and PsxNewLib,
and what was changed so that both pad types act as the real pads do:
- Analog had DualShock 2 replies: 45h type 03h (a PS1 DualShock says 01h) and 4Fh switching
  to ID 79h. It answered config commands outside config mode, 42h in config mode gave the
  normal ID instead of F3h, and config-mode 43h returned the buttons. 44h with an LED value
  of 2 or more indexed past a table. 46h, 47h and 4Ch ignored their parameter; 48h was missing.
  4Dh did not return the old map, and a motor mapped late grew the reply (ID 42h, which no pad
  has). The small motor ran on any value, not bit 0, and the one-motor method did not work.
- Standard answered every command as a read, and `sio.c` changed the ID to 43h for 43h and
  to F3h for 45h. A real digital pad answers 42h only; anything else gets no /ACK.
- Now, 16/16 config checks pass for each type, the sweep passes, and the replies match
  (the matrix's `pads_ct1` and `pad_ct0` cells).
- /ACK comes after each byte but the last, as on hardware, 15.7 us after the byte: exactly
  `SIO_CYCLES` (535 cycles) in `sio.c`, which the ROM's timer confirms.
- A byte takes 0.5 us: the reply is ready as soon as the byte is written. On hardware 8 bits
  at 250 kHz take 32 us, so a whole poll here runs about twice as fast as on a console.
  Nothing found so far depends on it. `SioTiming = 1` (2026-10-02) times controller bytes
  as a PS1 does: the ROM then measures 33.0 us a byte and 13.0..13.6 us to /ACK.

What the matrix found on 2026-10-02 (the old code passed 0 of 10 cells; now 12 of 12):
- A plain pad answered addresses 02h..04h as if four pads were there, and an empty multitap
  slot answered single-slot reads as a pad. Both now get no /ACK, as on a PS1.
- In a long read, an empty slot's stick bytes and a digital pad's last four bytes held stick
  values (`80 80 80 80`, or another slot's) instead of FFh: the slots shared one stick
  buffer (`lastport1`). Each controller now has its own transfer state and output.
- The long read was a canned reply, not the four controllers clocked at once: no cut-short
  read after refused slot blocks, a command other than 42h taken as a read, a multitap with
  every slot empty still answering, and the request accepted from an empty slot.
  src/wii/PadSSSPSX.c now models the multitap as Mednafen does from hardware tests.
- The HLE BIOS returned from a `syscall` at an address ending in FCh 256 bytes short (a
  byte-swapped add on the big-endian Wii). PadTest DX 2.4.0 hung in ResetGraph under the HLE
  BIOS (main's build too); any program can hit it. Fixed in psxbios.c.
- A memory card answered addresses 82h..84h (multitap slots B..D); now 81h only.

**PSXTEST 2.3** by Haunted360 -- a general console tester (three songs for the speakers, a
dead-pixel checker, a pad tester). It runs too, and the trace under it is identical, but its
pad display is one line of digital button names on a menu screen with no analog readout, so
it says much less. `psxdev.net` no longer serves it; the Wayback Machine does, at
`web.archive.org/web/2018/http://psxdev.net/homebrew/files/psxtest.zip`.

PadTest 1.1 and PSXTEST are third-party binaries and not in this repository. Put the bin/cue in
`wiistation/isos/<name>/` on the SD card and point an autoboot file at it.

## 4. Things that did not work, so nobody tries them again

**Dolphin input movies (.dtm).** The obvious way to script a pad is to hand Dolphin a
movie with `-m`. `scripts/padtest.py make` still writes one, and it is well formed -- it
round-trips through this repo's own `scripts/dtm2autoinput.py`, which parses 2188 polls and
recognises every button press with the right mapping. The installed Dolphin
(`$DOLPHIN`) has the `-m` option in its binary and accepts it without
complaint, but `Movie::PlayController` never runs: a deliberately corrupt movie does not
produce the "Invalid recording file" it should, and a 100-frame movie does not produce
"Premature movie end", with `Logger.Logs.MASTER_LOG=True` and verbosity 5. So the movie is
not being loaded at all in this build, in batch mode or out of it. That is why the sweep
lives inside the emulator instead. The generator is kept because it costs nothing and
would be the better tool if a Dolphin build is found where playback works -- it is the only
way to test the path *above* the driver, including whether libogc's own SI handling is
right.

## 5. What neither tool covers

- **Two controller families at once.** The bug that motivated much of this -- one
  `wpadNeedScan` flag guarding three different hardware polls, so whichever driver ran
  first left the others unscanned -- needs a Classic Controller and a Wii U Pro Controller
  plugged in together. It was found by reading, not by testing.
- **The Wii U Pro, GamePad and USB drivers' own readings.** Their conversions are covered by the host
  test, but their live paths are not. The Wii Remote's, Nunchuk's and Classic Controller's are, in Dolphin, with the
  default mapping (the `wm_` cells, section 3); the tilt, wheel, pointer and D-pad analog sources are not.
  Each needs its controller in a person's hands, one run per analog source and per seat.
- **Anything about real controller hardware**: worn sticks, dead zones in practice,
  Bluetooth latency, how much travel a Classic Controller really has.
- **Rumble on anything but a GameCube pad.** What a GameCube pad's motor is told is in `tty.log`
  (`gcmotor`, section 3). The other drivers log nothing, Dolphin does not show a Wii Remote's motor or LEDs, and whether a motor really turns needs a hand on it.
- **The menus.** Nothing here drives the menu, which reads the pads directly rather than
  through these drivers: every menu read of a controller goes through `Input::srcHeld`,
  `Input::srcStick` and `Input::forEachSource` (`src/ui/libgui/InputManager.cpp`), one entry per
  controller family, and none of that decoding is tested on the host (the event and focus rules in
  `FocusMarks.h` are: `tests/focus_marks_test.c`). The host tests (`sh tests/menu_engine/run.sh`) check the Settings tabs' geometry
  against the 640-pixel screen instead, which is not the same as looking.

## 6. USB controllers (HID pads): the USB Pad Test page

Added 2026-10-18. A USB controller is read through its controller ini
(`<device>:/wiistation/controllers/VVVV_PPPP.ini`, VID and PID in hex) when it has one, and
through its own HID report descriptor when it has none (section 7). When a pad does nothing,
or the wrong thing, this page shows why, and writes an ini for it. It needs a real Wii: Dolphin has no USB HID pads (in Dolphin the page runs and
logs "devices: 0").

**Running it.**

1. Plug the USB controller into the Wii. A gamepad with no ini is read by its report
   descriptor (section 7). A device whose descriptor names no gamepad input, and has no
   ini: open the page first, then unplug it and plug it in again (the page says so); only
   while the page is open is it read at all ("raw"), and a game never gets it.
2. Settings > System > **Advanced** > **Input** tab > USB Pad: **Test**. B on the page
   goes back there. A scripted run opens the page with the autoinput line
   `menuclick TestUsbPad 1` (a script-only button of the Settings tabs; B then goes back to
   Settings > Input); `menupage 12` photographs the Advanced > Input tab.
3. Put the controller down flat and let go: the first second learns what the pad sends at
   rest. Then the page lights one PlayStation button at a time on the pad picture: the
   d-pad, the four face buttons, L1 R1 L2 R2, Select, Start, L3, R3, then each stick up,
   down, left and right, then "press nothing" for 3 seconds.
4. Press the lit button and let go. A button the pad does not have: press A on the Wii
   Remote or GameCube pad to skip it, or wait 10 seconds. B stops the test. At the end, A
   runs it again and B goes back to Settings.
5. Take `sd:/wiistation/usbpad.log` (or `usb:` when there is no SD card) to the PC and run
   `python scripts/usbpad_read.py usbpad.log`.

**What the log holds.** One line per fact, so it can be read by eye too:

| line | what |
|---|---|
| `hid:` | `running`, or `not-running` (no IOS58 USB HID: no USB pad can work) |
| `devices:` | every USB HID device the Wii lists, VID:PID |
| `device:` | the one picked as the controller: VID, PID, product name, interface class/subclass/protocol, endpoints, packet size |
| `ini:` | the ini path on SD and USB, `found` or `missing` |
| `mode:` | `mapped` (decoded as in a game), `raw` (no ini and no gamepad in the descriptor: bytes only), `not-read` |
| `layout:` | `ini` (an old-style ini), `auto` (no ini, or a new-style one: section 7), `none` (raw) |
| `params:` | the USB descriptors the Wii's HID driver gave (device, configuration, interface, endpoints), hex |
| `reportdesc:` | the HID report descriptor, hex, when the pad answered (the first 512 bytes) |
| `hidinputs:` | what WiiStation found in it: the count, report ID, report length, highest button number, hats, axes |
| `rest:`, `noise:` | the report at rest; the bytes that moved at rest (sticks, motion sensors) and their range |
| `step N Name: result` | `pressed` (with `raw=` the whole report held down, `changed=` byte:rest>pressed for each byte that moved, `hid=` the HID input that moved in the ini's words (`Button2`, `HatUp`, `AxisZ+`; for a stick step the axis, `AxisRz`), then `gc=`, `ps1=`, `buttons=`, `sticks=`, `triggers=`: what WiiStation decoded), `timeout`, `skipped`, `no-controller`; for the last step `rest-ok` or `moved` |
| `suggest:` | after a full run: a new-style controller ini made from the `hid=` answers (section 7) |
| `end:` | `done` or `stopped` |

**Reading the table.** `usbpad_read.py` prints the header, then one row per step with a
verdict: OK; WRONG (another PlayStation button came out: the ini, or the HID button
config, maps it elsewhere); NOT MAPPED (the report changed but WiiStation saw nothing: the
ini has no key for that byte and bit); NO INI (the pad was read raw); DRIFT (the pad moved
with nothing pressed: stick drift or a noisy byte). The `ini` column is a first guess at
the ini line (offset and mask in hex, as the ini takes them) for that button, from the bits
that turned on. A d-pad sent as a hat switch (one byte, 0..7, 8 or 0x0F at rest) needs
`DPAD=1` and the values as masks; check the `changed` column before writing it in. The `hid`
column is the same press in the new-style ini's words.

**The suggested ini.** The page shows the HID input each press moved ("Cross: pressed
Button2 ...") and, after a full run, writes a complete new-style ini into the log as
`suggest:` lines. `usbpad_read.py` prints it under the table; `usbpad_read.py --ini
usbpad.log > 046D_C216.ini` writes only the ini, ready for `<device>:/wiistation/controllers/`.
For a log from before these lines (no `hid=`), it builds an old-style ini from the `ini`
column instead (a hat d-pad: `DPAD=1` and the eight values).

The page reads the same report buffer the games read (`src/wii/HidController/KernelHID.c`,
`hidProbe`), so a pad that is NOT MAPPED here is not mapped in a game either. Its own code
is `src/ui/menu/UsbPadTestFrame.cpp`. A Dolphin run collects the log as
`.runs/NAME/usbpad.log` (`scripts/dolphin_run.sh`).

## 7. Every input of a USB pad: the report descriptor, the automatic layout, the ini

Added 2026-10-19 (`src/wii/HidController/hid_layout.c`, plain C). When a USB pad is plugged in,
WiiStation reads its HID report descriptor (the first 512 bytes) and finds every gamepad
input in it: buttons 1-32 (usage page Button), up to two hat switches, and the axes X, Y, Z,
Rx, Ry, Rz, Slider, Dial, Brake and Accelerator, each with its report ID, bit position, bit
size and logical range. Only inputs inside a Joystick, Gamepad or Multi-axis application
collection count (a keyboard or a vendor device is not taken for a pad), from the first
report ID that has one. A descriptor cut off part-way keeps the inputs described before the
cut. A logical maximum written `25 FF` (strictly -1) is read as 255, as every OS does.

**Which ini wins.**

| the pad has | it is read |
|---|---|
| an old-style ini (every shipped one) | exactly as before. New: its `KeyL3=` / `KeyR3=` lines (`byte,mask`), and Configure Buttons' Btn/Hat/Axis entries work on top of it |
| no ini | by the automatic layout below |
| a new-style ini: `Auto=1`, or any value `Button..`, `Hat..`, `Axis..` | the automatic layout, then each `Key...`/`Stick...` line of the ini replaces that one role |

A pad whose descriptor names no gamepad input and that has no ini is not read (only raw, in
the USB Pad Test page). A new-style ini on such a pad is read the old way.

**The automatic layout** (standard DirectInput numbering, which a DualShock 4, a Logitech
Dual Action and most generic pads use; PlayStation names under WiiStation's default HID
button config, Square = KeyA):

- Buttons 1-4: Square, Cross, Circle, Triangle (KeyA KeyB KeyX KeyY).
- 10 or more buttons: 5-8 L1 R1 L2 R2, 9 Select, 10 Start, 11 L3, 12 R3.
  5 to 9 buttons: Select and Start are the last two, the shoulders (L1 R1 L2 R2) the ones
  between (an 8-button SNES-style pad: 5 L1, 6 R1, 7 Select, 8 Start).
- Brake and Accelerator axes (Xbox-style analog triggers): L2 and R2, pushed past half.
- Hat 1: the D-pad. No hat: the X/Y axes are the D-pad too (an SNES-style pad sends its
  D-pad as X/Y).
- Left stick X/Y. Right stick Z/Rz; Rx/Ry when the pad has no Z/Rz pair, or is Microsoft's
  (VID 045E with Rx/Ry: the older Xbox layout, Z/Rz there are the triggers).
- A report ID: only reports with it are read (`MultiIn=1`); a DualShock 3 (054C:0268) with
  no ini is polled the way its ini says (`Polltype=0`).

Guesses that are wrong for known pads, all of which ship an ini: a DualShock 3 numbers its
buttons Select L3 R3 Start, D-pad, L2 R2 L1 R1, Triangle Circle Cross Square; an Xbox pad
over Bluetooth numbers A B (gap) X Y. Write a new-style ini for such a pad (the USB Pad Test
writes one).

**The ini syntax.** Keys: `KeyA KeyB KeyX KeyY KeyL1 KeyR1 KeyL2 KeyR2 KeySelect KeyStart
KeyL3 KeyR3 KeyUp KeyDown KeyLeft KeyRight` and `StickX StickY CStickX CStickY` (left and
right stick). Values:

| value | for | means |
|---|---|---|
| `Button13` | a key | button 13 (1-32) |
| `HatUp`, `HatRight`, `HatDown`, `HatLeft`; `Hat2Up` ... | a key | a hat direction (a diagonal holds both) |
| `AxisZ+`, `AxisRz-`, `AxisBrake+` ... | a key | an axis pushed past half its travel, that way (`-` left/up) |
| `5,40` | a key | report byte 5, mask 0x40 (hex, as in the old ini) |
| `AxisRz` | a stick | that axis (names: X Y Z Rx Ry Rz Slider Dial Brake Accel) |
| `6,0,0` | a stick | report byte 6 read as 0..255 with 128 at rest (the old form) |
| `None` | either | nothing |

A value it cannot read leaves the automatic layout's choice. In a new-style ini a hat d-pad is
`KeyUp=HatUp`, not the old `DPAD=1` value form. `Polltype` defaults to 1 there, and the
report ID filter is set from the descriptor unless the ini has `MultiIn=`. `Rumble...` lines
work as before. Example, a Dual Action by its descriptor, with Select and Start swapped:

```
[Logitech Dual Action For WiiStation]
VID=046D
PID=C216
Auto=1
KeySelect=Button10
KeyStart=Button9
```

**In Configure Buttons** every USB pad has, after the old entries (D-Up ... A-Down), `L3` and
`R3` (the ini's or the layout's), then every HID input by name: `Btn 1` ... `Btn 32`, `Hat Up`
... `Hat2 Left`, `Axis X-` ... `Axis Accel+`. Entries for inputs the pad does not have are
skipped. The menu, fast-forward, screenshot and ANALOG combinations can be any one HID input
alone too (a Home button for the menu). The analog sources add `Axes X/Y`, `Axes Z/Rz`,
`Axes Rx/Ry` and `Slider/Dial`. The A-/C- stick-direction entries now work (they were never
set before). A HID axis reaches the PlayStation stick through one mapping: its logical range
to -1..+1, `psx_square`, `psx_analog` (no GameCube scaling on the way).

**Host test.** `tests/hid_layout_test.c` runs every button, every hat value and every value of
every axis of five descriptors (the user's Dual Action as logged, cut off; a DualShock 3; a
DualShock 4 cut at 512 bytes; an Xbox-style pad with 16-bit sticks, 10-bit Brake/Accelerator
and a 1-based hat; an SNES-style pad with `25 FF`) through `hid_decode` and the automatic
layout, the ini syntax for all 60 inputs, every cut-off length, 20000 junk descriptors, and
that no shipped ini reads as new-style:

```
clang -O2 -Wall -o hid_layout_test tests/hid_layout_test.c src/wii/HidController/hid_layout.c
./hid_layout_test release/sd/wiistation/controllers/[0-9A-F]*.ini
```

It needs a real Wii for the rest: Dolphin has no USB HID pads.
