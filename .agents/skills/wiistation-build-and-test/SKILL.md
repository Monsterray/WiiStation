---
name: wiistation-build-and-test
description: Build, test, review and hardware-check WiiStation (PS1 emulator for Wii). Use for any code change, a failing build or test, adding a test, a Dolphin run or chain, a benchmark, and before any work that touches a Wii. Covers Lightrec, the OpenGX and soft GPU plugins, the SPU/XA/CD paths, the menus, achievements and memory.
---

# WiiStation build and test

This is the kit's entry point. The full method lives in two places; read them, don't copy them:

- `AGENTS.md` (dev workstation only, gitignored): building, the Wiis and their rules, the
  measuring tools, the benchmark database.
- `.claude/skills/wiistation-diagnostics/SKILL.md` and its `references/`: the hypothesis -> probe
  -> unattended run -> measured answer loop, the probes, Dolphin's pitfalls, the bench Wii.

## Build

```sh
bash scripts/wsx.sh build release
bash scripts/wsx.sh build debug [light|speed|deep|pmc|hprof|play|all|min]
```

devkitPPC r50 + libogc v3.1.0, through a POSIX shell only (`scripts/build.sh` pins the paths). `speed` for any
speed or load number: every other preset but pmc carries the vsig RAM hash (bench Wii, 2026-12-13: speed +8.2% flat-out
time against release, light +8.7% since vsig-fast (every 60th vblank; it was +61%), deep +49.7%; Docs/testing/PROBE_COST.md).

## Host tests

Each `tests/*_test.c` names its build line at the top (`cc ... && ./NAME`); `tests/host/hostcheck.h`
is the kit's runner (`CHECK`, `known_bug`, `hc_hang()`) for new ones.

## Dolphin

`bash scripts/wsx.sh run|chain|frames|audio|menu ...` -- never raw Dolphin, never `tools/dolphin_run.py`
(WiiStation's `scripts/dolphin_run.sh` does frames, audio, chains and fresh profiles). Dolphin gives
exact counts and pictures, never GX times.

## Wii bench

Queue jobs only (`$WII_BENCH add ... -- python scripts/wii_lab.py ...`);
`scripts/wii_targets.py` refuses anything outside a job and the protected Wiis. Runs land in
`.runs/NAME` and in `bench.sqlite` of the baselines store (`WS_BASELINES`, default
`C:/wiistation-lib/baselines`; `python scripts/tools.py baselines`). A run's id there names its
folder, whichever checkout ingested it: `.runs/NAME` (main checkout), `wt/WORKTREE/NAME`,
`baselines/NAME`, `archive/DATE/WORKTREE/NAME`; `scripts/benchdb.py compare A B` also takes a bare
`NAME` while only one run has it.

## Review and release

Report whether a check covered a host test, a build, a Dolphin run, or the bench Wii, with numbers.
Release: `src/wii/version.h`, `meta.xml`, `release/README.txt`; install on the bench Wii
with `scripts/wii_install.py` (queued) and `--play-build`.
