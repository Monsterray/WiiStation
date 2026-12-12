# Plan: set up WiiStation on a clean PC

## Status (checked 2026-12-06 against develop 6ddf753b)

Done 7 / partly 1 / open 1 / dropped 0.

Steps 1-7 are one commit, 623d4840, merged to develop in 4cfd4895 (try/tools-setup).

- Step 8 open: the Windows Sandbox run. No commit mentions a sandbox run.
- Step 9 partly: the wii-bench kit's `template/tools/wii_paths.py` reads `~/wii-tools.env` (wii-bench
  36b2cea), but it is still `wii_paths.py`, not `tools.py`. Wii64 (`scripts/wii_paths.py`), hbc-reborn
  and d2x-cios still read `~/.wii-paths.json`, so that file stays on this PC.

Open: 2 items

Status: approved 2026-11-09 (answers under "Questions for Monty"). Steps 1-7 are done on try/tools-setup; SETUP.md is the result. Step 8 (Windows Sandbox) is next.
The first version only changed how scripts find tools. This version also makes the repo
self-contained, so a person who has never seen WiiStation or Wii homebrew can set it up alone.

## The goal

A new person reads one file, `SETUP.md`, and gets as far as they want in three levels:

| Level | They get | They install | Command |
|---|---|---|---|
| 1. Build | `boot.dol` | devkitPro | `scripts/setup-devkitpro-windows.sh`, then `scripts/wsx.sh build release` |
| 2. Dolphin | WiiStation running on the PC | + Python, Dolphin | `python scripts/tools.py setup`, then `scripts/wiistation_play.sh release` |
| 3. Real Wii | WiiStation sent to their Wii and run | + a Wii with the Homebrew Channel | `hbc.py send` (try it) or `scripts/wii_install.py` (install) |

Each level works without the next one. Nothing else is needed for these three levels: no other
repository, no queue server, no capture card, no folder in a special place.

## What a new person cannot get from the repo (and never will)

- **devkitPro, Python and Dolphin.** Separate installs. `SETUP.md` links each one.
- **A PS1 BIOS and games.** These cannot be shipped. Level 2 boots with the built-in HLE BIOS;
  `SETUP.md` says which games need a real BIOS file and where to put it.
- **A Wii with the Homebrew Channel.** Level 3 only.

Everything else that is our own code goes into the repo.

## What is wrong now

**1. Our own code lives outside the repo.**

| Needed for | Lives in | Today |
|---|---|---|
| sending a DOL to a Wii (level 3) | `hbc.py`, in the hbc-reborn repo | `../hbc-reborn` beside the project. Breaks in every worktree. |
| every Wii run (level 3) | the wii-bench queue + lease server on homeserver | `wii_lab.py` refuses to run without a queue job. |
| movie recording | dolphin-movie repo | `../dolphin-movie` |
| PS1 accuracy tests | a folder on one PC | env var only |
| game library | a folder on one PC | hard-coded in 9 scripts |

**2. Scripts find tools in six different ways:** environment variables, `~/.wii-paths.json`,
`scripts/wii_paths.py` (214 lines), `find_python.sh` / `find_dolphin.sh` (all three deleted in 623d4840;
`scripts/tools.py` and `scripts/tools_env.sh` replace them), `../sibling` paths,
and hard-coded `C:/` paths. That makes 28 environment variables. Hard-coded `ffmpeg`, 7-Zip and
clang paths too (`wav_compare.py:39`'s is corrupted).

**3. The docs disagree.** README says devkitPPC r41-2 + libogc2. CONTRIBUTING says current
devkitPPC + libogc v3. The truth: since 5.13.0 the default build is pacman's current devkitPPC
+ libogc v3. The r41-2 install and the prebuilt zips at the repo root (`lightrec+Libogc2.zip`,
`libogc_1.8.16_ipcfix.zip`, `libSDL.a`) exist only for the old `LIBOGC=2` build, "kept for one
release" in 5.13.0. We are at 5.19.

## The new way

**1. Our own tools come with the repo.**
- `hbc.py` (standard library only) comes as a git submodule of the public hbc-reborn repo,
  `deps/hbc-reborn` (`shallow = true` in `.gitmodules`), pinned at 7179140 (HBC 1.16.11, hbc-reborn develop; was 485f510, HBC 1.16.0). Scripts
  call `deps/hbc-reborn/tools/hbc.py`. A clone needs `git submodule update --init deps/hbc-reborn`
  (or `git clone --recursive`); an update is a checkout of a newer commit and a commit here. No
  vendored copy, so no copy-check test.
- The queue, the capture card, movie recording, ps1-tests and chdman become **extras**: one
  section of `SETUP.md` each, after the three levels. A script that needs an extra stops with one
  line that names the extra and its section.

**2. One file per PC for tool paths, `~/wii-tools.env`** (plain `NAME=path` lines, as in the first
version). Required names by level:

| Level | Names |
|---|---|
| 1 | `DEVKITPRO` |
| 2 | + `PYTHON`, `DOLPHIN`, `GAME_LIBRARY` |
| 3 | + `WII_IP` |
| extras | `WII_BENCH`, `WIICAP`, `DOLPHIN_MOVIE`, `PS1_TESTS`, `CHDMAN`, `FFMPEG`, `SEVENZIP` |

Bash reads it with `. ~/wii-tools.env`; Python with a 10-line function. An environment variable of
the same name wins, for a one-off. The file is in the home folder, so every worktree and every
project sees it.

**3. `scripts/tools.py` (about 80 lines)** replaces `wii_paths.py`, `find_python.sh` and
`find_dolphin.sh`.
- `tools.py setup` looks in the usual install places, writes the lines it finds, asks for the
  rest, and creates the `GAME_LIBRARY` folders (`bios/`, `games/`) with a short README in each.
- `tools.py check` prints each name, its path, whether it exists, and which levels work now.
- No script guesses a path. A missing name stops the script with one line, for example:
  `DOLPHIN is not set: run python scripts/tools.py setup (SETUP.md, level 2)`.

**4. Level 3 without a queue.** (As built: `wii_targets.bench_wii()` takes `WII_IP` when `WII_BENCH` is not set, so `wii_install.py` and `wii_lab.py` work as they are.) `wsx.sh wii run` sends the DOL with the submodule's `hbc.py` to
`WII_IP` and reads the logs back.
- On a PC with `WII_BENCH` set (Monty's), Wii runs still go **only** through the queue. That rule
  does not change.
- Without `WII_BENCH`, the run goes straight to `WII_IP`.
- The protected-Wii guard stays in code (`wii_targets.py`): the production Wii (.200) is
  refused whatever the file says. A missing or wrong file can never unprotect it. (The LRWii became
  a normal bench Wii on 2026-11-21.)

**5. One setup doc.** `SETUP.md` holds the three levels, the extras and the table of names.
README's "Compilation information" becomes one line pointing to it. CONTRIBUTING keeps only how to
work on the code (branches, tests, style) and points to it too.

**6. Tests guard it.**
- `tests/test_workstation_paths.py` is widened: it fails on any absolute path, `../sibling` path
  or LAN address in tracked scripts (today it misses `/c/wiistation-lib`, `/c/devkitPro`,
  `Program Files` and `192.168.x`). `wii_targets.py` is the one allowed place for addresses.

**7. Proof: a clean-PC run.** Windows Sandbox (built into Windows 11 Pro) starts empty each time.
An agent follows only `SETUP.md`, from a fresh clone, through levels 1 and 2, and writes down
every place it had to guess. Each guess becomes a fix to the doc or a script. Level 3 is checked
on the dev Wii from a fresh worktree, with `WII_BENCH` unset in that one shell (the queue still
holds the lease; see question 2).

## What stays as it is

- Folder layout on Monty's PC. The tools file names the paths, so nothing moves.
- The queue's own variables (`WII_BENCH_IP` and the rest): the queue sets them per job.
- `deps/` as it is (already vendored).

## Steps (each one small and testable)

1. **[done 623d4840]** `scripts/tools.py` + `~/wii-tools.env` on this PC; `tools.py check` passes.
2. **[done 623d4840]** (`.gitmodules`; `scripts/wii_targets.py:76`) Add the `deps/hbc-reborn` submodule; point `wii_lab.py`, `wsx.sh` and the bench scripts at it.
3. **[done 623d4840]** Move the bash scripts to `. ~/wii-tools.env` (wsx.sh, dolphin_run.sh, movie_capture.sh,
   wiistation_play.sh, profile.sh, padtest_dx.sh, menu_pages_walk.sh, the build scripts). Delete
   `find_python.sh` and `find_dolphin.sh`.
4. **[done 623d4840]** Move the Python scripts to `tools.get("NAME")`. Delete `wii_paths.py` and `~/.wii-paths.json`.
   Fix the hard-coded ffmpeg, 7-Zip, clang and nm paths and the `wav_compare.py` literal.
   (No WiiStation file reads `~/.wii-paths.json` now; the file stays on this PC for the other repos, see step 9.)
5. **[done 623d4840]** (`scripts/wii_targets.py:172-176`) The direct path (built into `bench_wii()`, no new command) when `WII_BENCH` is not set.
6. **[done 623d4840]** (`tests/test_workstation_paths.py`, `SETUP.md`) Widen the guard test. Write `SETUP.md`; trim README and CONTRIBUTING.
7. **[done 623d4840]** (its message: build, Dolphin run, menu walk, direct dev-Wii install, a queued `menu_hw` lab run) Check on this PC from a fresh worktree: one `wsx.sh run`, one menu walk, one dev-Wii queue job.
8. **[open]** The Windows Sandbox run (point 7 above). Fix what it finds.
9. **[partly: the wii-bench kit reads `~/wii-tools.env` through its own `wii_paths.py` (wii-bench 36b2cea), not `tools.py`; Wii64, hbc-reborn and d2x-cios still use `wii_paths.py` / `~/.wii-paths.json`]** Later: the same `tools.py` and `~/wii-tools.env` in the wii-bench kit, for Wii64, hbc-reborn and
   d2x-cios.

Estimate: steps 1-7 are one focused session for one agent; step 8 is a second short one.

## Questions for Monty

1. Drop the old `LIBOGC=2` build now? **Answer: keep it for now.** Do not remove the r41-2
   install, the root zips or the Makefile branches.
2. A direct (no-queue) level-3 run on the dev Wii? **Answer: later, a separate step.**
3. `hbc.py`: a copy or a git submodule? **Answer: submodule** of the public
   https://github.com/Monsterray/hbc-reborn at `deps/hbc-reborn`, pinned at 7179140 (HBC 1.16.11, hbc-reborn develop; was 485f510, HBC 1.16.0),
   `shallow = true`. Scripts call `deps/hbc-reborn/tools/hbc.py`; there is no `HBC_PY` name and
   no vendored-copy check test.
