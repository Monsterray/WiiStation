# Contributing to WiiStation

<!-- From wii-homebrew-kit (the wii-homebrew-kit repository), adopted 2026-10-24. -->

## Set up

[SETUP.md](SETUP.md) is the one setup guide: devkitPro, Python, Dolphin, a Wii, and the tool
paths in `~/wii-tools.env`. Things worth knowing on top of it:

- **Toolchain:** devkitPro's current devkitPPC and libogc v3 (pacman `wii-dev`). The libogc2 +
  devkitPPC r41-2 pair still builds with `LIBOGC=2`.
- **A POSIX shell:** devkitPro's MSYS2 bash (`C:\devkitPro\msys2\usr\bin\bash.exe`) or Git Bash.
  Never PowerShell with hand-set `DEVKITPRO`: Windows-style paths silently drop OpenGX
  functions, with no build error.
- **Python:** the devkitPro bash has no `python` of its own; scripts take `PYTHON` from
  `~/wii-tools.env`.
- **Submodule:** `deps/hbc-reborn` (hbc.py). A new worktree needs
  `git submodule update --init deps/hbc-reborn`.

## Build

```sh
bash scripts/wsx.sh build release          # build/WiiSXRX_Release.dol
bash scripts/wsx.sh build debug [PRESET]   # build/WiiSXRX_debug.dol; speed for any benchmark
```

`scripts/build.sh` pins the toolchain and rebuilds the dependencies in `build_ogc3/`.

Where the code lives (`src/core`, `src/plugins`, `src/wii`, `src/ui`, `src/features`), the card
tree a release ships (`release/sd`) and where the build writes: [Docs/reference/SOURCE_LAYOUT.md](Docs/reference/SOURCE_LAYOUT.md).

## Test

| Check | Command | Needs |
| --- | --- | --- |
| **Every host test below, at once** (about 13 s; one line per suite, the skips with their reasons) | `bash tests/run_all.sh` | Python, a C compiler; WSL or Linux for the achievements tests |
| Line endings and `.gitattributes` coverage | `python -m unittest tests/test_line_endings.py` | Python |
| Host tests (`wsx.sh build` runs them first) | `sh tests/menu_engine/run.sh [SUITE...]`; one test alone: the `cc ...` line at the top of each `tests/*_test.c` | a C compiler |
| Achievements tests (ASan, UBSan) | `bash scripts/test-achievements.sh` | gcc or clang on Linux or in WSL |
| Bench script tests | `python -m unittest discover -s tests -p "*_test.py"` | Python |
| No workstation paths in tracked files | `python -m unittest tests/test_workstation_paths.py` (run as a script, it lists the findings) | Python, git |
| Dolphin chain (many games, one boot) | `bash scripts/wsx.sh chain NAME scripts/chains/smoke.txt --secs 400` | Dolphin |
| Frames / audio unchanged | `bash scripts/wsx.sh frames A B`, `bash scripts/wsx.sh audio A B` | two runs |
| PS1 accuracy | `bash scripts/wsx.sh chain NAME scripts/chains/ps1tests.txt` then `python scripts/ps1tests_check.py .runs/BASE .runs/NAME` (exit 0: no line worse than in BASE, 1: worse, 4: not run) | Dolphin |
| Bench Wii | `python "$WII_BENCH" add --cwd . -- python scripts/wii_lab.py NAME scripts/chains/FILE.txt --dol X.dol` | the bench Wii |
| Benchmark | `scripts/chains/library20.txt` on the bench Wii with `build debug speed`, then `python scripts/benchdb.py latest --platform wii --preset speed` | the bench Wii |

A test marked `known_bug` (`tests/host/hostcheck.h`) describes behaviour that is still broken:
it is reported as `known` and doesn't fail the run. When you fix the bug, remove the mark; a
`known_bug` test that passes fails the run (`FIXED?`) as a reminder.

## Conventions

- **Line endings.** Every text file is LF, in the repository and in the checkout; `.bat` files
  are checked out with CRLF. Merge an older branch with `git merge -X renormalize`. For a checkout
  made before this rule: `python tools/fix_line_endings.py`.
- **Evidence.** Say what a change was checked with: a host test, a build, Dolphin, or a Wii, with
  the numbers. Record findings and ideas in `REVIEW.md` and open bugs in `Docs/plans/PARKED_BUGS.md`.
- **Release builds carry no probe cost.** Probes live in the debug build behind `PERF_PROF_*`.
- **Wiis.** Bench jobs only through the queue (`scripts/wii_targets.py` refuses anything else and
  refuses the protected Wiis). Never a test on a protected Wii.
- **No keys, console data or credentials.** `keys/` and `examples/ra_account.ini` are ignored;
  check `git status` before you commit.
- **AI agents** read `.agents/skills/wiistation-build-and-test/SKILL.md`, and on the dev
  workstation its local `AGENTS.md` (not in the repository: it names machines and paths).
