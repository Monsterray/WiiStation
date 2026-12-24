# The play build: a debug WiiStation to play with

`WiiSXRX_play.dol` is a debug build made for ordinary play on a real console. It looks and
plays like the release build (no debug text on the screen; the FPS line only when **Show FPS**
is on, and then the release one), and it keeps a record of every game session on the SD
card. Afterwards the record says what was slow, what went wrong, and in which game and scene.

It is installed as a second app, **WiiStation (debug)**, beside the normal WiiStation. Both
use the same settings, saves, memory cards and games.

## Build and install

```bash
bash scripts/wsx.sh build debug play          # build/WiiSXRX_play.dol (+ .elf: keep it)
```

Bench Wii (always through the queue):

```bash
python "$WII_BENCH" add --cwd <repo> \
    --name "WiiStation debug install" -- python scripts/wii_install.py --play-build
```

Monty's own Wii, only when he asks (run directly, not queued). It checks first that HBC is
idle on the TV, then writes `sd:/apps/WiiStationDebug/` (boot.dol, meta.xml, icon.png) and
nothing else:

```bash
python scripts/wii_install.py --play-build --production
```

`--dry-run` stages the files in `.runs/wii_install/` and talks to no Wii. The meta.xml says
`WiiStation (debug)` and the version of the build (`5.15.0-dev <commit>`).

## Play

Start **WiiStation (debug)** from the Homebrew Channel and play as usual. Nothing has to be
switched on. Quit, loading another game, or the power button (it goes through the menu) close
the session with an end line. A crash, a hang, a reset or pulling the plug leave none: the
heartbeat then says what WiiStation was doing last.

## What it writes, and where

Everything goes to **`sd:/wiistation/debuglogs/`**. Nothing else on the card is written
(no settings, saves, cards or states; screenshots and save states only when you make them,
as in the release build).

| File | What | Bound |
|---|---|---|
| `play_<boot>.log` | One file per start of the app, named by its date and time (`play_20261217-101500.log`). It holds that boot's line, a crash or hang that HBC kept from an earlier run (`crash:`), and one block per game session: start line (date, build, game ID, file), the settings file read, every numeric setting each time the game starts from the menu (`play: go`), a perf report every 1800 frames and at every return to the menu (with the CPU and GP counters and the audio dropouts and slow CD reads since the last report), the session events below as they happen, a fatal stop (`fatal:`), and the end line. | 8 MB a file: then it goes on in `play_<boot>_2.log`, `_3` ...; when the app starts and at each new part, the oldest go while all of them take more than 24 MB (never the one being written) |
| `vtl_<date>-<time>.bin` | The session's timeline: for every emulated vblank, the time it took and where it went (CPU core, GPU, sound, recompiler, frame limiter), and the frames shown. 14 bytes a vblank, 3 MB an hour. | 16 MB a session (about 5 hours); at each session start the oldest files go while all of them take more than 32 MB |
| `hb_<boot>.log` | The heartbeat of the same boot (same name as its `play_<boot>.log`), every 2 s: what WiiStation is doing (menu, loading, game), the frame counts, and any system call that has not come back for half a second. Shows where a freeze froze. | 2 MB a file (then `hb_<boot>_2.log` ...); the oldest go while all of them take more than 6 MB |
| `dvd.log`, `pcring.log` | Only when loading from DVD, and only with the interpreter CPU core when the guest jumps out of code. | small |

So the folder stays near 62 MB at most. Settings that hold text (folders, share names and
logins) are never written.

`<boot>` is the date and time the app started, from the Wii's clock. If the clock reads a year
before 2020 (not set), the name is `boot000001`, `boot000002` ...: one more than the highest
`play_boot*.log` in the folder. Those sort after the dated ones and go after them. A very long
boot can lose its own first parts to the 24 MB bound. `play.log`, `play_old.log`, `hb.log` and
`hb_old.log` from a play build before 2026-12-17 are left as they are: nothing deletes them,
and `play_logs.py` reads them first.

**Session events in `play_<boot>.log`.** Each says when it happened as `vbl=N`, the record of that
vblank in the session's `vtl_*.bin`; `play_logs.py` turns it into the time played. All of them
are counters or small rings in RAM, written as text a few times a minute at most:

| Line | When | Example (Dolphin, Spyro, 2026-12-17) |
|---|---|---|
| `ctl:` | the controllers at the start of each stretch and at every change (ports, GameCube pads answering, each seat's controller, `!` = not answering) | `ctl: vbl=2 why=start ports=1,0 gc=0` |
| `mcdload:` | a card file loaded into a slot: `read`, `new` (no such file: a blank card is made there) or `unreadable` | `mcdload: vbl=0 card=1 result=read file=sd:/wiistation/saves/SCUS94228.mcd` |
| `mcd:` | a burst of memory card writes: sectors per card, card files saved, how long, and the file each card went to (the one its `mcdload:` names) | `mcd: vbl=1639 to=1645 card1=0 card2=0 files=2 fails=0 file_ms=16 file1=sd:/wiistation/saves/SCUS94228.mcd file2=sd:/wiistation/saves/slot2.mcd` |
| `sstate:` | a save state saved or loaded | `sstate: vbl=600 save ok=1 ms=806 file=sd:/wiistation/states/_statecheck.st` |
| `disc:` | a disc swap, and whether the new image opened | `disc: vbl=300 swap ok=1 id=SCUS94228 disc=1/1 file=sd:/...` |
| `adrop:` | per report: audio dropouts of 20 ms or more (`h` = the emulation fell behind, `g` = the XA stream ran dry), the first 16 with their vblank | `adrop: n=2 lost=0 max_ms=721 min_ms=20 \| 600:721:h 720:40:h` |
| `cdslow:` | per report: CD image reads of 20 ms or more, the first 16 with vblank and sector | `cdslow: n=0 lost=0 max_ms=0 min_ms=20 \|` |
| `pmc:`, `gputil:` | per report: Broadway's counters (set 1: cycles, instructions, L1 load-miss cycles, mispredicted branches; a `PmcSet` key in settings.ini picks another) and the GP's (busy, texture-bound, the CPU waiting for it) | `pmc: set=1 name=stall ... pmc1=47405857313 pmc2=0 pmc3=0 pmc4=0` (Dolphin counts cycles only; the GP counters read 0 there) |

**No stalls.** The emulator thread never writes the card. Log lines and timeline records go
into RAM queues (in MEM2); the log writer thread (priority 65, just
above the emulator) appends them to the files every 10 s (a few KB) in 4 KB pieces, and the
queues are emptied at the safe points (a game closing, a fatal stop). If the card cannot keep
up, what does not fit is dropped and counted on the session's end line (`text_drops=`,
`vtl_drops=`) and on the `logw:` line of each report; the game never waits for it. The one
contact left: while the writer appends a piece, a CD read from an image on the same card waits
for that piece. Up to 6.0.0 the heartbeat thread wrote everything every 2 s, and on a slow card
those CD reads took 150-270 ms, heard as silences (2026-12-17).

**What it does not record:** the primitive trace, the per-transfer VRAM log, the per-vblank RAM
hash (vsig), the audio and pad timelines, the VRAM dump at vblank 6000. Those belong to the
`light`/`all` debug builds and Dolphin runs (skill `wiistation-diagnostics`, references/probes.md).

## Getting the logs back

- Take the SD card to the PC and copy `wiistation/debuglogs/` (the whole folder, or the
  `play_<boot>.log` and `hb_<boot>.log` of the boot and the `vtl_*.bin` of the sessions in question).
- Or over the network, read-only: `hbc.py ls sd:/wiistation/debuglogs`, then `hbc.py get` the
  `play_<boot>.log` (and its `hb_<boot>.log`, then the one `vtl_*.bin` wanted), small files only,
  under the rules for each Wii in AGENTS.md (bench: through the queue).

A crash or hang also stays in HBC's crash block: `hbc.py crash --elf WiiSXRX_play.elf` /
`hbc.py lastlog` (read-only). The play build copies that block at its next start into
that boot's `play_<boot>.log`, so the card has it too.

## Reading them

```bash
python scripts/play_logs.py FOLDER            # one block per session
python scripts/vtl_view.py FOLDER/vtl_<id>.bin --around VBLANK   # one stretch, vblank by vblank
```

`play_logs.py` prints, per session: the game and file, the build, when and how long; the
settings file and the main settings, and any changed in the menu between stretches; speed and
load of the whole session and of each stretch between menu visits; the slowest runs of
vblanks from the timeline, with when they happened (time played, which stretch); the CPU
(IPC, load-miss share, mispredicts; IPC only on a Wii) and GP headline (busy, verdict: GP-bound
or not); the audio dropouts and slow CD reads, each with its vblank and time played; the
session events one per line at their time played; and how it
ended: the end line, a fatal stop, a crash HBC reported, or no end line and the last two
heartbeat lines of that boot's `hb_<boot>.log`. It reads every `play_*.log` of the folder in time
order (an older build's `play_old.log` and `play.log` first, then each boot and its parts). The perf reports in `play_<boot>.log` are the usual `perf.log` blocks, so
`scripts/chain_table.py` fields and the skill's references/probes.md explain each line.

## What it costs

Measured in Dolphin, 2026-10-19 (`scripts/chains/play_cost.txt`, `--fast`, Wii time): each game
runs 14400 vblanks with the frame limit off, so the emulated seconds it takes are its cost.
Same build, same game: the same seconds to the second on a second run. These figures predate
the counters and session events added 2026-12-17 (not measured again yet).

| Game, frame limit off | Release | Play build | Debug (`light`) |
|---|---|---|---|
| Spyro (3D) | 118 s | 120 s (+1.7%) | 132 s (+12%) |
| Crash Bash (2D, streaming) | 103 s | 105 s (+1.9%) | 117 s (+14%) |
| Micro Machines V3 (FMV) | 134 s | 143 s (+6.7%) | 156 s (+16%) |
| All three | 355 s | 368 s (+3.7%) | 405 s (+14%) |

At normal speed every game ran at 1.00x in all three builds; the play build's load (the share
of the time the emulator works) was 38% / 46% / 35%, the debug build's 43% / 51% / 41%. What
the play build leaves out against `light`: the per-vblank RAM hash (vsig), the on-screen text
and its formatting (every flip and every MTC0), and the SD writes from the emulator thread.
It keeps Lightrec's asserts (the debug Lightrec, so a play session finds its bugs; the same
seconds as release's Lightrec in Dolphin). Dolphin
counts instructions, not cache misses: the bench Wii can differ, read the load in `play_<boot>.log`.

The screen: frame dumps of release and the play build (Show FPS on, Crash 3 and MediEvil, 568
frames) are identical outside the FPS line; the FPS line differs only in its digits. The
`light` debug build differs in 364 of the 568 frames (its debug text).

## For developers

- Build preset: `scripts/build.sh` `PROBES=play`: `-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0
  -DPERF_PROF_VSIG=0 -DPERF_PROF_PMC=1 -DPERF_PROF_GPUTIL=1 -DPERF_PLAY=1 -UDISP_DEBUG -USHOW_DEBUG`
  (PMC and GPUTIL since 2026-12-17: register reads each vblank, `PmcSet` defaults to 1 here) on top of the debug Makefile, and
  the debug Lightrec (`lightrecWithLog`, asserts on); built in `build/play/`, output `WiiSXRX_play.dol`/`.elf`.
- `src/wii/play_log.c` holds the queues, the files (names, parts, bounds) and the session lines; `perf_log_open()` /
  `perf_log_close()` (perf_prof.h) are where every `perf.log` line goes in every build (the
  plain file in the others). `GamecubeMain.cpp`: session start in `loadISO()`, end in
  `SysClose()` and at a chain's end, `play: go` / `play: menu` in `go()`.
- Session events: `perf_event()`, the `adrop`/`cdslow` rings, `perf_mcd_*` and `perf_ctl_poll` in
  `src/wii/perf_prof.c`; call sites in sio.c, misc.c (`SaveStateFile`/`LoadStateFile`), cdriso.c
  (`perf_cd_done`), dfsound cube.c/sdl.c (`out_dry_vbl`) and `loadISOSwapDisc`. Every line is
  explained in the diagnostics skill's references/probes.md ("Session events"). They compile out
  of release (perf_prof.h stubs; `scripts/probe_cost.py symbols` checks).
- A Dolphin run of the play build brings the folder back as `.runs/NAME/debuglogs/`
  (`dolphin_run.sh`: every `play*.log`, `hb*.log` and session `vtl_*.bin`); `chain_table.py`,
  `run_verdict.py` and `benchdb.py` read the newest boot's `play_<boot>.log` (a boot of several parts
  joined into `debuglogs/run_play.log`). A lab run (`wii_lab.py`) that asks for `debuglogs/hb.log` gets
  this boot's `hb_<boot>.log` (`play_lab_file`), saved as `hb.log`; after a failed run it fetches the
  newest `hb_<boot>.log`. `scripts/chains/play_cost.txt` measures the cost against release.
