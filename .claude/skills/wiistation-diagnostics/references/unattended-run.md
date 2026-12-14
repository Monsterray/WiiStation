# Unattended runs in Dolphin

## Layout on this machine

A run uses its OWN Dolphin user directory, a fresh lean profile under `<repo>\.profiles\`
(gitignored). `scripts/profile.sh new` builds it from `profiles/template/` (the pad and key
INIs) and copies in only the games the run names, from the game library `C:\wiistation-lib\`
(one copy of each game). The profile is locked while the run uses it and deleted when the run
ends, errors included; `KEEP_PROFILE=1` keeps it. Dolphin rebuilds the card image at every boot,
so a profile holds nothing a run must keep (save states are promoted to the library at the end).
Nothing is shared with the user's Dolphin except the executable and the CPU, so a run can go
while they play something else, and while another project runs its own tests.
`WSX_PROFILE=NAME` runs on a named profile instead: `scripts/profile.sh new NAME` makes it, it
is kept, and `scripts/profile.sh rm NAME` removes it. `movie_capture` records on one.

`scripts/profile.sh list` shows kind (run or named), lock owner, age and size. `scripts/profile.sh gc`
deletes unlocked run profiles older than two days and clears locks whose holder is gone. A lock
names its owner, so a second user is refused with the holder's line. `dolphin-busy` matches the
profile path exactly (`.dolphin` does not match `.dolphin2`).

| Thing | Where |
|---|---|
| Dolphin | `$DOLPHIN` (found by `python scripts/tools.py DOLPHIN`; build 2609 on the dev PC since 2026-10-01). Its `User\` may be a junction to another Dolphin's `User` (16 GB, one copy), so a path below that names `Dolphin-x64\User` means the `User` folder of the Dolphin install. A second, older build is the fallback: `DOLPHIN_DIR=<its folder>`. |
| This run's user dir (`-u`) | `<repo>\.profiles\run-<name>-<time>\` (deleted at the end), or the `WSX_PROFILE` named profile |
| SD sync folder (master; synced INTO the image at launch, never back on a kill) | `<profile>\Load\WiiSDSync\wiistation\` (`isos\` holds the games the run names) |
| SD image (locked while Dolphin runs) | `<profile>\Load\WiiSD.raw` |
| Game library (one copy; `scripts/library_check.py` checks it, `games.tsv` lists it) | `C:\wiistation-lib\games\<game>\`; a game is named by its path there, e.g. `Final Fantasy VII/Final Fantasy VII 1` |
| Save states (promoted from each run's card when it ends) | `C:\wiistation-lib\states\` |
| BIOS, fonts, NAND skeleton copied into each profile | `C:\wiistation-lib\bios\`, `fonts\`, `wii\` |
| Frame dumps | `<profile>\Dump\Frames\framedump_<n>.png` (824x480), moved to the run directory |
| Dolphin log | `<profile>\Logs\dolphin.log`, timestamps are `MM:SS:mmm`, not hours |
| Where the USER drops games (the library was copied from it; read only) | `<Dolphin install>\User\Load\WiiSDSync\wiistation\` |
| Staged test files (autoboot, autoinput, settings presets) | `scripts\runfiles\` in the repo |
| Builds | `build\WiiSXRX_debug.dol` (run this), `build\WiiSXRX_Release.dol` (scripts ask `scripts/ws_paths.py`; `Gamecube\` before the source move) (never boot the release .elf under Dolphin: unzeroed BSS crashes) |

## The short loop: `scripts/wsx.sh`

Use this first; it exists so that a build-run-read cycle costs three short commands and
three short outputs instead of long paths, log tails and three analysis tools.

```bash
scripts/wsx.sh build debug light          # or: build release. Prints the DOL and time, or the first errors.
scripts/wsx.sh run rc_cpu                 # debug DOL, Spyro speech script, audio dump, then the summary
scripts/wsx.sh run rc_dsp --dsp           # DSP sound path: SoundDriver=1 + Dolphin DSP LLE
scripts/wsx.sh run legacy --dol release --set SoundRateControl=0,SoundTempo=1
scripts/wsx.sh run title --input title --secs 120 --nodump
scripts/wsx.sh summary rc_cpu rc_dsp legacy   # one block per run and a comparison table
scripts/wsx.sh runs                       # what is in .runs/
```

- Each run directory (`.runs/NAME`, gitignored) holds `boot.dol` (a copy, so a rebuild
  between queued runs cannot change what boots), `settings.cfg`, `autoinput.txt`,
  `run.info` (dol, settings, env, commit), `run.log` and everything dolphin_run.sh collects.
- `build` refuses while Dolphin is running (a compile skews the run's timing; `FORCE=1`).
- `run_summary.py` reads `perf.log` (last `xa:`/`xamix:`/`rate:` lines), `atrace.log`
  (core speed, XA gaps, rate-control nudge and queue per 10 s) and the largest
  `*dspdump*.wav` (runs of exact digital silence 3..400 ms: count, total, histogram, when;
  longer ones are the game's own silences). `--detail` lists each silence run.
- Input scripts live in `scripts/autoinput/` (`spyro_speech.txt`: title, new game, skip the
  intro, stay in the level with the dragon speech, audio timeline from vblank 2500;
  `spyro_title.txt`: the same with the timeline from vblank 700).
- Queue several runs in one shell line (`run a ...; run b ...; summary a b`) and read one
  table; a Dolphin run cannot overlap another (SD image lock), and nothing else should run
  alongside it if timing is being measured.
- Editing sources from a tool: `scripts/patch_text.py SPEC.py` applies exact-match edits
  from a Python spec (`EDITS = {path: [(old, new), ...]}`) with the file's own line ending
  and refuses anything that does not match exactly once. Write the spec with the Write
  tool: shell heredocs lose backslashes.

## The loop: `scripts/dolphin_run.sh`

```
KEEP=3200 SHEET_STEP=150 bash scripts/dolphin_run.sh <outdir> <seconds> [autoinput] [settings] [autoboot]
```

It: backs up and edits `Dolphin.ini` (`[Movie] DumpFrames = True`), `GFX.ini`
(`[Settings] DumpFramesAsImages = True`, `PNGCompressionLevel = 1`), `Logger.ini`
(`[Logs] FRAMEDUMP = True`); stages the three files into the sync folder (autoboot only if
given, restoring the original after); runs `Dolphin.exe -b -e <debug .dol>`; sleeps; kills
Dolphin; restores everything; keeps the last `KEEP` frames in `<outdir>/frames/`; extracts
`wiistation/ptrace.log` and `vram.bin` (no `dump` line) with 7-Zip; reads `perf.log` with
`scripts/sdimage_read.py` (7-Zip reports "Data Error" on a file whose directory entry was
updated after the last cluster flush, which a kill always leaves behind); prints the last
`sio:`/`offsoft:` counter lines; builds `sheet.png` with `scripts/sheet.py`.

Timing: boot to menu ≈ 15 s, autoboot into a game ≈ 20 s; a PSX vblank is 1/60 s of emulated
time and the emulation runs near real time, so vblank N happens ≈ 20 + N/60 s after launch;
frame dumping slows Dolphin (allow 1.5x).

**Frame index is the PRESENT index, not the vblank.** Dolphin writes one PNG per XFB it is
given, so a game that swaps buffers every second vblank produces one dump per two emulated
frames and no duplicates at all (measured on Crash 3's title: 1215 presents over 2652
vblanks, 0 of 118 consecutive dumps identical; `perf.log`'s `--- perf frames=N ---` is the
present count and `wall: vblanks=` the vblank count). Treating a dump index as a vblank
silently doubles every animation period you measure. The debug build's EC trace entries
carry the vblank of each present, which is also how you tell an even cadence from a
stutter. Two runs are comparable frame-for-frame only while both present at the same rate;
a debug DOL reaches a given scene at a similar present index but a much later wall time.

Only one Dolphin may run. `dolphin_run.sh` refuses to start while a `Dolphin.exe` exists and
kills only the PID it launched; earlier versions killed by image name and closed the user's own
session twice. The symptom of a collision is `Rename failed ... Access is denied` in dolphin.log
and a boot without SD card (no autoboot, no frames). The frames of a previous run must be moved
out before the next.

## Files that drive the run

**Chain files need a `CHAIN` header line** (both `wsx.sh chain` and the WiiStation autoboot
parser): line 1 is the literal `CHAIN`, then blank lines and lines starting `#` are skipped.
Without it the first comment line becomes the content: nothing boots to a folder named
"# G5 verify gate...", and WiiStation pops a **blocking "OK" message box whose text is that
line** — on the bench Wii a person has to press it, and the run hangs until killed (measured
2026-10-17, the g5verify job: 17 minutes, then the agent self-exited). Both `scripts/wsx.sh
chain` and `scripts/wii_lab.py` now refuse a chain whose first non-empty line is not `CHAIN`.

**`autoboot.txt`** (SD sync folder, read after settings load): line 1 the ISO folder, line 2
the file name (matched with `strcasestr`, so it must be unique); or just `BIOS` to run the
BIOS shell via the menu's Execute Bios path. Delete it (or pass an empty file as the run
script's autoboot argument, `scripts/runfiles/autoboot_none.txt`) to boot to the
WiiStation menu itself — that is how menu rendering (fonts, buttons) gets frame-dumped. The
menu cannot be navigated by autoinput.txt (it reads the host pads, not the PSX port), so only
the first screen is reachable unattended. A savestate-
anchored Dolphin movie (`.dtm` with `from_savestate=1`) cannot replace it: it restores the
recorded binary, so code changes are invisible under it.

**`settings.ini` (was settingsRX2022.cfg)** (bare `key = value`, unlisted keys keep compiled defaults — NOT the
user's values; per-game files in `wiistation/settings/<CdromId>.ini` (or a legacy `.cfg`) are read on top of it when the
game has one: a game start is defaults, then settings.ini, then the game's file, and the game's file
never sets the global-only keys -- SETTINGS.md 1.4). Keys that unattended runs need:

```
gpuPlugin = 2        # 0 Soft Fast (ground truth), 1 Soft Timed, 2 OpenGX
FPS = 1              # the user wants the FPS overlay visible while runs play; it lands in the frames too
PadType1 = 1         # sio.c polls a port only when padType[0] != 0
PadAutoAssign = 0    # otherwise auto-assign resets PadType1 to 0 when no host pad exists
BiosDevice = 1       # for BIOS runs; SCPH1001.BIN in wiistation/bios/
```

All keys are documented in `SETTINGS.md`.

**`autoinput.txt`** lines `<vblank> <hex PSX mask>` (Start 0008, Cross 4000, Circle 2000,
Triangle 1000, Square 8000, Up 0010, Right 0020, Down 0040, Left 0080, Select 0001), plus
`trace <vblank>` (up to 8; arms a 16-present primitive-trace episode) and `dump <vblank>`
(a VRAM dump + the TV picture + a perf report at that moment; up to 8 lines, files per game: probes.md "VRAM dump"); `xfbcol <from> <to>` (2026-11-01) logs the TV picture's mean
Y/Cb/Cr at every vblank of the window as `xfbcol:` lines in perf.log, so a one-frame flash shows on the Wii
without frame dumps (Dolphin needs `--env XFB_RAM=1`; Ape finish_lvl1: Wii and Dolphin agree within one
present). Parsed when the pad plugin opens
(`autoinput_load()` in `src/wii/PadWiiSX.c`); a script with presses also makes port 1 report
a connected digital pad. Known timelines: Spyro title Start ~1400-1500, level pause ~2100 or
~3634 with the recorded movie; BIOS shell menu visible from ~600, X at 1500 opens Memory
Card, Triangle back, Down, X opens CD Player.

**Is a game black? (2026-11, black-games)** The Game of Life, SpongeBob SuperSponge and Toy Story 2 show
pictures (FMV, logos, title) in Dolphin and on the dev Wii. Judge "boots / black" from the TV picture
(`xfb <vblank>` lines, `--env XFB_RAM=1` in Dolphin), which `bash tests/boot_smoke/run.sh` does for
all three plus Chef's Luv Shack (its title waits on PRESS START; X alone never continues, Start does:
`scripts/autoinput/chef_start.txt`). A VRAM `dump` shows the same frames as the TV: OpenGX's pixels are
synced into `psxVuw` first, and a run that schedules a dump keeps the EFB history. Chained games have
their own `xfb`, `report` and `dump` schedules (autoinput_reset); the `xfb_NN` files are numbered on through
the chain and a game's dumps are `vram_gNN[_dNN].bin`. An input script goes right after the vblank count
(`3000 sd:/wiistation/f.txt K=V`). A game is stopped at its last vblank, which is too late for a
picture or a dump: schedule them before it.

**Analog stick and Wii Remote pointer in a script** (2026-10-18): `stick <vblank> <lx> <ly>`
holds port 1's left stick (0..255, 128 at rest) until the next stick line (MediEvil's analog
check: `.runs` A/B with ControllerType 0 and 1). `irfake <vblank> <x> <y>` gives a Wii Remote that
sees no sensor bar a pointer (640x480) in debug builds: Dolphin's emulated remote with no device
bound has none, and runs must not bind the host mouse. It drives the GunCon, Justifier, mouse and
the reticle; recipe and expected numbers in `Docs/testing/GUN_MOUSE_TESTING.md`. An emulated remote needs
a named profile with `[Wiimote1] Source = 1` (`WSX_PROFILE`). `padtrace.csv` is now extracted
into the run directory. Debug `tty.log` also has `pad` (each config command and every change of
a 42h read: motor bytes, ID), `rumble` (motor values and the motor-on vblanks) and `led` lines.

**Host combinations and GameCube pad 1 in Dolphin** (2026-10-19): the test profiles bind no host
device (c6e0f59), and Dolphin then reports its GameCube pads as unplugged: every run's perf.log
said `carry: ... gc=0`, so padsweep did nothing and the PadTest DX matrix fell to 3/12 without
anyone noticing. A script with `padsweep` or `gcpress` lines now makes pad 1 count as connected
(controller-GC.c `GC_SCAN`); matrix 12/12 again. `gcpress <vblank> <hex>` holds raw GC buttons
(`1060` = L+R+Start, the ANALOG combination) for 10 vblanks through the real driver; tty.log has
an `analog vbl=N Port 1: ...` line per ANALOG press. Recipe: Docs/testing/CONTROLLER_TESTING.md.

**Screenshots in a run (2026-11-02).** `gcpress V 70` (up to 64 lines now) is the Shot combination (L+R+Z):
the PNGs come back in `.runs/NAME/screenshots/` (dolphin_run.sh reads `wiistation/screenshots`), and perf.log
has two lines per shot: `screenshot: saved FILE WxH at X,Y .. vbl=N` and `screenshot: sync tiles= stale=
missed= hist= waited= flat=NN% color=RRGGBB`. A picture that is one colour (`flat=100%`) with `missed>0`
or `stale=0` is VRAM the renderer did not fill from the EFB (the game's own fill: Ape Escape's sky blue
0,41,181, 239 rows with the 240th left over; `EfbSync=2` makes every shot that). `scripts/autoinput/
shot_crash3.txt` + `scripts/chains/shot_crash3.txt`: Crash 3's first shot (a game with snapshots not yet
on) came out black until the request waited for the renderer (`waited=2`); `shot_lvl1` is 64 shots of
Ape Escape level 1. About 50k vblanks of Ape (title demo, level 1 recording) and 64-shot sets never gave a
blue picture under Dolphin with `EfbSync` on, so the Wii's blue shots were not reproduced.

**Movies → scripts:** `scripts/dtm2autoinput.py MOVIE.dtm --offset N [--trace-after-start]`
decodes a Dolphin `.dtm` (8-byte pad polls interleaved with Wiimote records, 2 polls per VI)
into autoinput lines; find the offset once from the first Start press.

## Wii Remote pointers (`wsx.sh menu --pointer STEPS`, 2026-12-09)

Scripted IR pointers for Wii Remotes 1-4 in menu runs, with no keyboard, mouse or window focus.
`scripts/dsu_pointer.py` is a DSU (cemuhook) server with one pad per remote; `wsx.sh menu` starts
it per run on a free UDP port, turns on only the remotes the step file names, and kills it after.

    wsx.sh menu NAME --dol DOL --pointer scripts/pointer/main_settings.txt --secs 26 [--set ScreenMode=1]
    python scripts/dsu_pointer.py plan STEPS [--screenmode 1]     # what each step sends, no Dolphin

`--input FILE` (GC pad keys) and `--pad` work beside it. The server log is
`.runs/menu_NAME/<run>.pointer.log`: one line per step with the wall time, and the `epoch` line
(the step clock starts when Dolphin first asks for pad data, about 6 s into the run).

**Step file** (`scripts/pointer/*.txt`): `TIME [remote=N] ACTION ...`, TIME in seconds after
Dolphin connects or `+S` after the previous line. Actions: `aim=X,Y` (menu pixels, 0..640 x
0..480; 16:9 menus -104..744), `move=X,Y`, `press A [S]`, `hold A+B`, `release [B]`, `hide`,
`show`, `raw=X,Y` (calibration). Buttons: A B 1 2 Minus Plus Home Up Down Left Right, joined with
`+`. The menu is up about 14 s after connect on the debug DOL: start at 16-17 s. Aim 0.1-0.2 s
before a press.

**How it aims.** Each remote's `IRPassthrough` group is on (Dolphin `WiimoteEmu.cpp`,
`GetPassthroughCameraPoints`): the camera sees exactly the two dots the pad sends, and the remote
stays level. Dot x comes from the pad's `Accel Right` and `Accel Forward` floats, y from
`Accel Down`, size from R2 (0 = no dots = pointer off the screen). Sticks cannot carry it:
Dolphin clamps every input at >= 0. libogc's ir = A + B * raw is linear (`CAL_*` in
dsu_pointer.py): measured A,B = 902.43,-1166.67 (x) and -323.73,874.44 (y), 9 points, residuals
<= 0.4 px. Aim error on a 3x3 grid of aims: <= 1.1 menu px in 4:3 and in 16:9 (ScreenMode=1:
menu x = ir.x*848/640-104, CursorManager.cpp `pointerX`). The old stick-driven IR (Dolphin turns
the remote) was off by up to 8 px with x and y coupled: do not go back to it.

**Snap and smoothing.** libogc smooths the pointer (wiiuse ir.c, 8 camera units = 9.1 px): after
a jump it stops up to 9 px short along the move. After 8 or more reports with no dots it snaps
exactly. So `aim=` hides the pointer 0.2 s and shows it on the target; `move=` turns the remote
with no hide (drags, hover paths); `aim=` while a button is held becomes a `move=` (a drag must
not drop the pointer).

**Calibration** (only if libogc's IR code or the dot model changes): a step file of `hide` /
`raw=X,Y` pairs 1.2 s apart (X 0.3-0.7, Y 0.4-0.7 are on screen), run it with `KEEP_FRAMES=1`,
then `python scripts/pointer_calib.py .runs/menu_NAME_a --steps .runs/menu_NAME/pointer.txt
--log .runs/menu_NAME/menu_NAME_a.pointer.log --fit` prints the `CAL_*` lines. Without `--fit`
the same command checks an aim file (`error dx,dy` per aim; `--screenmode 1` for 16:9).
pointer_calib.py finds hands as blobs that differ from the run's median frame, so the hand must
move during the run.

**Traps.**
- Two remotes connected at once (both `Source = 1`): neither has a pointer (no hand; A acts as
  a pad press), even with the second unbound. Each remote alone works. Issue #31; until it is
  understood, `scripts/pointer/two_remotes.txt` shows the fault, not two hands.
- Four remotes connect (issue #40, 2026-12-13): `scripts/pointer/four_remotes.txt` has remote 4
  alone walk the main menu (Down, Down, A opens Settings). Before `src/wii/wpad_queue.c` its
  commands read address 0 (`faults in dolphin.log: 4`, PC in `__lwp_queue_get`) and the menu never
  moved. A menu run's verdict does not count those faults: read the `faults in dolphin.log` line.
- What wiiuse holds per slot (queue, connected, handshake, LED byte) in a live run:
  `scripts/wpad_slots.py PORT --elf X.elf` with `DOLPHIN_ARGS="-C Dolphin.General.GDBPort=PORT"`
  (recipe in its header). Take the port from a bind to port 0: a port in a Windows excluded range
  (`netsh interface ipv4 show excludedportrange protocol=tcp`; they can move at each boot) does not bind and
  Dolphin then waits at boot for ever, with no frame and no log line.
- The menu's hand is the fist while A is held (`PointerArt.h`, `pa_pose_for`). A+B is the
  Players page's drag of a Mii coin (`PlayersFrame.cpp`, `readPointer`): `scripts/pointer/drag.txt`
  picks up the first coin, carries it to port 1's seat in `move=` steps and lets go (the Mii
  sits there). Proof frames: `.runs/shots/dsu-pointer/`.
- `KEEP_FRAMES=1` keeps every frame (~0.3 GB per 1000 frames): copy the frames you need to
  `.runs/shots/`, then delete `.runs/menu_*_a/frames`.
- Main menu buttons (menu px): x 316-513; Load ISO y 37-87, Current ISO 97-147, Settings
  157-207, Players 217-267, Credits 277-327, Quit 337-387, Play Game 397-447.

## Keeping a run as a baseline

Runs worth comparing against later go into the baselines store with `scripts/baseline_add.py <run dir>
--id <date>_<game>_<variant> --game ... --purpose ... --settings <staged cfg>`. The store is outside
git since 2026-11-29: `WS_BASELINES`, default `C:/wiistation-lib/baselines`
(`python scripts/tools.py baselines` prints it; its `README.md` describes it). It keeps perf.log,
the run log, the settings and a notes page in `<id>/`, the audio (as FLAC) and the contact sheet
under `media/<id>/`, and appends the key metrics to `index.csv`. Compare with `perf_compare.py`, `wav_compare.py`,
`wav_spectrum.py` (both audio tools read FLAC). The scratchpad is per session and was 9 GB of
frame PNGs before this existed: file what matters, then delete `frames/` directories.

## Reading the results

- `python scripts/ptrace_summary.py <outdir>/ptrace.log [--big AREA] [--show N]` — per-present
  entry counts, control commands (fill / draw area / display), big primitives, semi-transparent
  ones, one line per VRAM→CPU read with mapping, capture result, merged pixels, state bits,
  and the screen re-uploads (EA/EB) and presents (EC).
- `python scripts/frame_cycle.py <frames dir> FIRST LAST [--period N] [--grid] [--map OUT.png]`
  — what changes between consecutive dumps and where: changed pixels, bright→dark against
  dark→bright (equal both ways is motion, one-sided is content being lost), the same count
  at six thresholds so a threshold artefact is obvious, a per-cell map of which part of the
  picture moves, and an image with the changing pixels in red. Reach for it before
  believing any "N things vanish per frame" count taken at one brightness threshold.
- `python scripts/dot_flicker.py <frames dir> FIRST LAST --exclude x0,y0,x1,y1` — tracks
  the small bright dots (a starfield of GP0 68 one-pixel rectangles) frame to frame and
  reports moved / dimmed / lost / new per third of the picture. This is what aggregate
  change counts cannot do: see ~90 dots blinking under ~250 pixels of animation. Compare
  plugins over the same present range with the same exclusion rectangle.
- `python scripts/vram2png.py vram.bin out.png [--crop X,Y,W,H] [--scale N]` — the 1024x512
  VRAM; display buffers at x<640 (or 512), texture pages and off-screen scratch to the right.
- `python scripts/sheet.py out.png frames_dir START STEP END [cols] [w]` — contact sheet with
  frame numbers burned in; then open single frames with the image reader.
- `python scripts/sdimage_read.py WiiSD.raw wiistation/<file> out` — any file from the image.
- Compare plugins by running the same script under `gpuPlugin = 0` and `2` and diffing
  `vram.bin` (texture pages identical ⇒ CPU side fine; display buffers differ by design).

## Restoring the user's setup

The user's play window (`scripts/wiistation_play.sh`, the shared profile without `-u`) starts
with folder sync OFF when `scripts/sd_sync.py` finds none of the user's SD files changed (it
copies WiiStation's own files from `WiiSD.raw` back into the folder first): WiiStation's writes
there live in the image until the next start through the script. Never start that Dolphin
another way after a session, or its folder sync repacks over them.


The script restores INIs and removes the staged files; `autoboot.txt` stays because the
user's own movies depend on it. `scripts/runfiles/` holds the presets (copies of the old paused_by_claude files).
Two permanent GFX.ini changes are deliberate (see dolphin-pitfalls.md).

## The bench Wii (real hardware, unattended)

**One command, ends in a verdict (2026-11-09):** `python scripts/wii_run.py NAME scripts/chains/X.txt
[--dol ..] [--set K=V] [--timeout S]`, or `wii_run.py NAME --menu scripts/autoinput/walk.txt` for a
menu walk (no game; WiiStation writes `menu.log` "walked N pages, last page X" when the script ends and
exits to HBC). Start it with the Bash tool's run_in_background and read the last lines:
`VERDICT NAME: OK|RAN|CHECK|DIFFERS|NO-RESULTS|WII-LOST ...` (RAN: the chain states nothing to check, so
nothing was judged; add `#expect` lines or run it from `tests/manifest.toml` with `wsx.sh test`). It queues
`wii_lab.py` on the dev Wii (the queue and lease server), waits quietly, cleans the card, and exits 0 OK or RAN,
1 CHECK/DIFFERS, 2 NO-RESULTS,
3 WII-LOST: the Wii did not come back (power cycle; never force one) or the queue job never finished
(`wsx.sh wait NAME` exits 3 on it too). No `wiibench wait`/`status` polling.
A menu run also ends by itself after 15 min (`MenuContext::isRunning`, lab mode).

The dev Wii is at 192.168.8.213 in the Homebrew Channel. `python scripts/wii_lab.py NAME
CHAINFILE` sends the DOL with wiiload and `lab=<PC>:4300`; `src/wii/lab_net.c` fetches the
chain and its input scripts, runs it, sends the logs back into `.runs/NAME/` and exits to
HBC, ready for the next one. A crash returns to HBC after 10 s with no results (exit 3).
It needs an inbound firewall allow for TCP 4300 (the network is Public). Speed numbers
from it are the real ones: Dolphin cannot show cache or locked-cache effects.

The bench scripts (`wii_lab`, `wii_install`, `wii_clean`, `wii_crash_job`, `wii_quit_test`,
`wii_getfiles`, `wii_check`, `wii_probe/probe`, `bench_*`) share `scripts/wii_targets.py`:
`bench_wii()` refuses to run outside a queue job (no `WII_BENCH_JOB_START`) and refuses the
production Wii; `hbc()` puts a timeout on every hbc.py call; `parser()` makes `--help` print the
docstring with the queue line, and rejects abbreviated flags. A new bench script uses them
instead of its own `subprocess` + address. `scripts/wii_check.py` replaces the one-off job
scripts: `agent [DOL]` (send, agent version/status, exit), `triage [--elf]` (read-only status,
crash, lastlog), `card [FOLDER...] [--fix]` (card game folders vs the library).

Rules and fixes learned on the bench (2026-09-29/30):
- **Always through the queue**, never wiiload directly:
  `python "$WII_BENCH" add --cwd <repo> --name "..." --timeout S -- CMD`,
  then `wiibench.py wait ID` (prints the end of the log, exits with the job's code). Other
  workstations share the Wii **through the lease server `http://homeserver.local:4310`**
  (the user's rule, 2026-09-30): the dispatcher takes the lease before each job.
  `status` must show a `lease http://homeserver.local:4310: ...` line; if it does not
  (no `server` file in the bench folder, the folder of `python scripts/tools.py WII_BENCH`), run
  `python <wii-bench checkout>/bench/wiibench.py setup --server http://homeserver.local:4310`.
  Never talk to the Wii (wiiload, hbc.py) outside a queue job.
- **Queue commands with the full python path** (`wii_targets.queue_cmd()` writes `sys.executable`'s full path). The
  dispatcher's `bash` is WSL's `C:\Windows\System32\bash.exe`, which has no python: a
  `bash job.sh` job fails at once with `python: command not found`.
- **Never queue `hbc.py get` without the user's go-ahead**, and never a large file: it crashed HBC 1.4.1
  and 1.5.0. On HBC 1.8.6 files up to 28 KB worked (2026-09-30, `scripts/wii_getfiles.py OUTDIR NAME... --limit BYTES`: size guard,
  smallest first, waits for HBC).
  Logs come back only through wii_lab.py's upload. `hbc.py crash [--clear]` is a small
  status request and is safe.
- **A DSI used to leave no crash report**: src/wii/vm/vm.c hooks EX_DSI after the HBC
  agent and its dsihandler.s passed every foreign DSI to libogc's default entry, skipping
  the agent. Fixed 2026-09-30 (vm_dsi_next: the entry VM_Init found). Proved on the Wii with
  the debug input command `crashtest <vblank>` (stores to 0xFFFFFFF4, a DSI like the
  2026-09-29 crash): crash screen, HBC after 10 s, `hbc.py crash` shows DSI + backtrace;
  resolve with `powerpc-eabi-addr2line -f -C -e build/WiiSXRX_debug.elf ADDR...` (the ELF
  of the DOL that ran). Re-run a crashtest after touching exception or VM code.
- **Crash hunts:** `scripts/wii_crash_job.py NAME CHAIN DOL SECS` clears HBC's crash
  report, runs the chain, then reads the report. A crash leaves libogc2's crash screen up
  until someone presses RESET, so ask the user to be at the Wii first. One game per job
  tells which game crashed; if every game alone is clean, run them in one boot.
- **"No crash reported" but the Wii went back to HBC** (2026-10-01): the death was not one the
  agent hooked. Since agent 1.9 (deps/hbc_agent = hbc-reborn 52eeebd, HBC 1.9.1):
  - a hang: `ws_alive()` (= `hbc_agent_alive()`) per PS1 vblank, menu frame and lab chunk;
    the agent's watchdog reports `HBC_CRASH_HANG` after 60 s and pauses during its HOME
    overlay. Test with the input line `hangtest <vblank>` (`scripts/chains/hangtest.txt`);
  - Lightrec's guest segfault (code 0x82), no sound driver (0x83) and a CPU core that could
    not start (0x84, Lightrec's state not allocated): `ws_fatal(code, reason)` sends the lab
    results, then `hbc_agent_fatal()`;
  - an exception with MSR[RI] clear still goes past the agent: libogc's vector code jumps
    straight to `default_exceptionhandler`. WiiStation wraps `c_default_exceptionhandler`
    (`-Wl,--wrap` in Makefile_Wii*) and writes the block itself (reason "past the agent's
    hook");
  - the agent keeps the app's last 4 KiB of output: `hbc.py lastlog`; wii_crash_job.py saves
    it to `.runs/NAME/lastlog.txt` when the run failed. The kept log and the version-2
    block need HBC 1.9 on the Wii.
  `wii_crash_job.py` passes `--elf` when the DOL copy has its ELF beside it.
- `wii_lab.py` keeps the files that arrived when the Wii stops sending mid-upload, and writes
  `incomplete:` in run.info (exit 1).
- A job's output is buffered until wii_lab.py exits: an empty `running/<id>.log` does not
  mean it is stuck.
- Before the queue fix of 2026-09-30 (hbc-reborn's dispatcher now reports an agent app as
  "busy or off"), `wiibench.py status` said "in HBC (free)" whenever TCP 4299 answered, and
  an app with the HBC agent in it (WiiStation since 7a38145) answers there too: WiiStation
  still running looked free. A job queued behind it then fails with `HBC did not take the DOL` (wiiload
  refused). Ask the user what the TV shows before trusting "free" after a job that did
  not return. Worse, another workstation's queue took a running WiiStation chain for idle
  HBC and its `hbc.py run` made the agent exit it mid-chain: games "played as normal", then
  HBC, no results, perf.log cut off mid-game (2026-09-30, twice). Fix: lab mode starts the
  agent with `no_network` (src/wii/hbc_home.c), so a running chain does not answer 4299.
  The queue-side fix (treat an agent app as busy) belongs to hbc-reborn's wiibench.py.
  A chain that stops mid-game with no crash report: suspect an outside exit first.
- Other agents and workstations can take the Wii between two of our jobs. A small request
  job (ls, crash, a tiny get) should retry for minutes rather than fail on the first
  timeout (pattern: `scripts/wii_getfiles.py`, `ls` every 20 s for 15 min).
- When a job returns no results, read what the card has (`scripts/wii_getfiles.py`, with the
  user's go-ahead): `lab.log` names the last lab step (a chain that ends logs nothing more
  than "starting the chain", then connects to send results; `lab_report()` gives up
  silently if that connect fails), `perf.log` has a block per 1800 presents and per game end,
  so its last `time:` line dates the stop, and the size of each `vram_NN.bin` (0 = emptied,
  never rewritten) says which chained game did not finish.
- Deep builds for A/Bs: `FORCE=1 bash scripts/wsx.sh build debug deep` (the build refuses
  while a Dolphin run is going), then copy the DOL to the scratchpad per variant; two DOLs
  from one tree differing in one file make a clean hardware A/B (`wsx.sh compare A B`).

## A GX question on the hardware in one job: `scripts/wii_probe/gxaa/` (2026-10-19)

When the question is "what does the Wii's GX do with this setup" (EFB formats, AA, copy
filter, readback), a WiiStation lab run is the slow way: a boot, a game, pictures only at
`xfb` vblanks. `gxaa.c` is a standalone DOL with the HBC agent: it draws a fixed GX test
pattern in WiiStation's 240p mode, one variant per wiiload argument (`key=value,...`),
cycling until `hbc.py exit`, and stamps each frame's variant number (and an EFB readback
texel) into the XFB with the CPU. `run.py NAME [VARIANT...]` (a queue job, about a minute for
8 variants) takes `hbc.py screen` pictures, sorts them by the stamp and writes
`.runs/NAME/sheet.png` + `result.txt`. Build: `bash scripts/wii_probe/gxaa/build.sh`. To test
a new GX idea, add a key to `parse()`/`apply()` and queue the variants against the default.
`hbc.py screen` reads the XFB in RAM: for "the TV is black but the XFB is right" questions,
use the `vireg:` perf.log line (debug builds: the framebuffer the VI scans and its first 32
registers). Docs/guide/GX_QUALITY.md "AA on the Wii" has the variant table and what it proved.

## Installing on the bench Wii (2026-10-01)

`scripts/wii_install.py` (as a queue job) syncs the release DOL to `sd:/apps/WiiStation/boot.dol`
with meta.xml, icon.png and the `wiistation/controllers`, `lang` and `fonts` folders; it deletes
nothing but `autoboot.txt` with `--remove-autoboot`. Before 5.2.0 a lab run left its chain in
`sd:/wiistation/autoboot.txt`, so the next start from HBC ran that chain and switched the Wii off;
lab mode now deletes the file once it has read it. A lab run still writes the lab's base settings
over `sd:/wiistation/settings.ini`.


## Crash Team Racing timelines (debug DOL, Dolphin, 2026-10-18)

- No input: Sony and Naughty Dog logos, intro movie (its blur transitions near vblank 9200),
  menu, then the attract demos: Crash Cove (~13000), Roo's Tubes (~19000), Tiger Temple (from
  ~27000). `scripts/chains/ctr_tiger_attract.txt` runs to 31000 for a bench reading.
- Start at 1500/1800 skips the intro; the menu takes input from ~2950. Time Trial, Crash Cove:
  `scripts/autoinput/ctr_tt_pause.txt` (Down 3000, X 3100, 3800, 4100, 4400, 4700, 5000): race
  intro with the TIME TRIAL / CRASH COVE text ~5030-5270, lights ~5300. At track select, Down
  moves to Roo's Tubes, Tiger Temple, Coco Park.
- Adventure: X 3000 (Adventure), X 3300 (New), character select from ~3750 (X twice), name
  entry from ~4350 (X types the highlighted letter; the grid is 4 rows that wrap, the 4th is
  CANCEL / SAVE). X on SAVE with the fresh test card did nothing visible for 3400 vblanks, so
  the adventure itself was not reached unattended.
