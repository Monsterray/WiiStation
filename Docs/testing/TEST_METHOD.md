# Testing a change that should not change behavior

Use this after a refactor, a cleanup or a speed change that is meant to keep the emulation exact. `wsx.sh abcheck` runs your
build and the build you started from through the same chain of games in Dolphin, compares everything the guest did vblank
by vblank, and says which of your changed lines the games actually ran. Everything runs on this PC, in Dolphin, no Wii.
The design, the exact rules and the limits are in `Docs/testing/TEST_METHOD_DESIGN.md`; the measurements and audits that led here are in
`Docs/history/TEST_METHOD_HISTORY.md`.

## When to use which check

| You want | Use | Time | Best possible answer |
|---|---|---|---|
| "Did my refactor change anything?" while you work | quick check (`--quick`, 9 games) | about 2 to 3 min | `SAME (quick)`, exit 6 |
| An answer to rely on: a release, a risky change, judged lines | full check (30 games) with both coverage flags | about 30 min, 1 hour the first time | `PROVEN`, exit 0 |
| A change meant to alter behavior (timing, CD, the CPU core) | not this tool: it differs by design; use the counters and the Wii queue (`Docs/testing/TEST_REGIMEN.md`) | | |

Menu, loader, achievements, pads, speed and anything hardware-only are not shown by a chain: use host tests
(`tests/run_all.sh`, every host test, runs inside every `wsx.sh build`; `tests/menu_engine/run.sh` is its C/C++ part), a menu walk,
or the Wii.

## The 3-command recipe

Run the long ones with `run_in_background`. `BASE` is the commit you started from, `NEW` your commit (commit first: the full check
needs commits, not uncommitted edits).

```
export WSX_RUNS=$PWD/.runs; mkdir -p .runs/dols
# 1. build both DOLs with the gate preset (BASE once, in a work tree at BASE so your own tree is not touched)
git worktree add ../base_wt <base commit>
# when your tree has the HTTPS stack (ignored by git), give it to BASE too, or the two DOLs are two configurations
[ ! -d build_ogc3/deps/ra_https ] || { mkdir -p ../base_wt/build_ogc3/deps && cp -rp build_ogc3/deps/ra_https ../base_wt/build_ogc3/deps/; }
(cd ../base_wt && bash scripts/wsx.sh build debug gate && cp build/WiiSXRX_debug.dol "$OLDPWD/.runs/dols/BASE.dol")
bash scripts/wsx.sh build debug gate && cp build/WiiSXRX_debug.dol .runs/dols/NEW.dol
git worktree remove ../base_wt
# 2. quick check (about 3 min):
ABC_BASE_REV=<base commit> ABC_NEW_REV=HEAD bash scripts/wsx.sh abcheck --quick .runs/dols/BASE.dol .runs/dols/NEW.dol
# 3. the full proof (the references for BASE and NEW are made on demand, once per commit):
ABC_BASE_REV=<base commit> ABC_NEW_REV=HEAD ABC_BASE_COV=1 ABC_NEW_COV=1 bash scripts/wsx.sh abcheck .runs/dols/BASE.dol .runs/dols/NEW.dol
```

Rules that bite:
- Never `git stash` to build BASE: all worktrees share one stash list, so a `pop` can take another agent's work (issue #53). Use the worktree at BASE as above; set your own work aside with a WIP commit.
- Build gate DOLs with `wsx.sh build debug gate` (or `cov`): the build stamps the source tree id into the DOL. abcheck compares each stamp
  with the tree of `ABC_BASE_REV` / `ABC_NEW_REV` and will not say PROVEN for a stale or unstamped DOL (it names which side).
  Docs, and files in `scripts/`, `tests/` and the like that no Makefile or build script names (but not `build.sh`), are not in the id, so editing them does not stale a DOL.
- Both DOLs need the same preset. `light` against `gate` can never be PROVEN.
- Both DOLs, and the cov references, need the same HTTPS configuration: with the Official mode stack (`build_ogc3/deps/ra_https`,
  from `scripts/build-ra-https.sh`) or both without it. It is ignored by git, so the stamp cannot see it: a fresh `git worktree add`
  has none, and its DOL is about 1.2 MB smaller. abcheck reads it from the DOLs and the references' `build_config.ra_https`
  (`scripts/srctree.py https`) and says `SAME, NOT PROVEN (the builds differ in the HTTPS stack ...)`. Copy the stack into the
  BASE worktree (step 1); abcheck copies it into the worktree where it makes a reference. A reference already made without it
  stays so: `COVBASE_REDO=1` makes it again.
- Do not build or start another Dolphin while a chain runs (a build then takes 20 min, and the timing of the run changes).
- Files git does not know yet (untracked, not ignored) are part of the build: commit or remove them.
- Without `ABC_BASE_REV` and `ABC_NEW_REV` the games are compared but coverage is not judged: never PROVEN.

## The last line: RESULT, exit code, what to do

The last line of the output is the answer. Only `PROVEN` exits 0.

| RESULT line | Exit | Meaning | Next action |
|---|---|---|---|
| `PROVEN` | 0 | Records equal in all 30 games and every changed line with code ran in a reference | Done |
| `SAME (quick, N games) - not a proof` | 6 | The N quick games are equal; coverage not judged | Good for the loop; run the full check before you rely on it |
| `SAME, NOT PROVEN (reason)` | 5 | Records equal, but something is not shown. The reason names it | See the reasons below |
| `DIFFER` / `DIFFER (quick, N games; a real difference)` | 1 | The guest did something different | Read the `DIFFER first at game G vblank V: ... (<part>)` line (below) |
| `INCOMPLETE` | 3 | A game has no end state or record in a run (cut off by `ABC_SECS`, crash, game missing) | Run again; read `.runs/abcache/abc_*.log` |
| `NO COMPARISON` | 2 | Wrong usage, a bad revision, or a tool error (never a verdict) | Fix the command |

Common `NOT PROVEN` reasons and what to do:
- `... DOL has no source stamp` / `was built from source tree X, not from <rev>`: a stale or old DOL; rebuild it with `wsx.sh build debug gate`.
- `coverage not judged: no reference for BASE <rev>`: add `ABC_BASE_COV=1`, or run `wsx.sh covbase` at BASE.
- `new-side lines not measured`: add `ABC_NEW_COV=1` (only a change that adds or rewrites code needs it).
- `NOT EXERCISED` / `PARTLY` functions: no game in the chain runs that code. Add a game (how to pick one: the steps at the top of `scripts/cov_pick.py`; the probe chains come from `scripts/make_cov_probe.py`) or test it another way.
- `OUTSIDE the method`: a changed Makefile, assembly, linker script, data file or build script: line coverage cannot judge it.
- `picture not in the record`, `overlay on`: the runs need `--env XFB_RAM=1 --set FPS=0`; abcheck passes both, so this means a cached run made without them (`ABC_RERUN_BASE=1`).
- `light build` or `record different per-vblank fields`: not both gate builds.
- `host-side code`, `bypassed in gate builds`, `runs after the record`, `depends on a present in flight`: those lines are outside what the record can see (design doc, "Limits"). Test them on the Wii or with a host test.

`DIFFER first at game G vblank V: <hash> hash (<part>)`: where to look. `ram`/`cycle`/`pc` = CPU or timing; `cd` = CD reads; `spu`/`out` = mixer or
audio output; `vram` = GPU (a Soft plugin); `drv` = the audio driver's stored frames; `frm` / `frames` = the presented pictures. Details per game:
`.runs/abcache/<shaA>_<shaB>_<chain>_<key>.txt`; `scripts/vsig_cmp.py` finds the vblank and the line.

## COVERAGE lines

| Line | Meaning |
|---|---|
| `COVERAGE: every changed line with code ran in the reference set` | SAME proves your change (given the rest) |
| `COVERAGE: N changed function(s) NOT fully exercised or NOT PROVEN` | SAME proves nothing for those; each is listed with the reason; full list in `<...>.cov.txt` |
| `COVERAGE: not judged: no reference for BASE <rev12>` | see the reason list above |
| `COVERAGE: not judged: the BASE coverage reference does not stand for the BASE gate run` | the reference run took another guest path or other settings than the gate run; a real finding, the reason is printed |
| `COVERAGE: not judged (quick mode: ...)` | quick checks skip coverage |
| `COVERAGE: no code changes between the revs given` | comment, white-space and doc edits are no change |

A changed line counts as run only when every block carrying it ran in a reference measured on exactly that side's commit. A code line
with no instructions (a declaration, a macro) is NOT PROVEN.

## What it costs

On this PC (it throttles: compare within a row). One Dolphin run is a chain; BASE and NEW run at the same time by default.

| What | Time |
|---|---|
| Gate build | 2 to 3 min |
| `abcheck --quick`, cached BASE or not | 2 to 3 min |
| Full `abcheck` without coverage | 5 to 7 min |
| A coverage reference for one commit (cov build plus 30-game chain), once per commit | about 19 min |
| First full check against a new BASE (both references) | about 1 hour |
| Each later NEW against the same BASE | about 30 min |

Gate chain runs are cached by DOL hash and chain key (`.runs/abcache/`); only complete runs are reused. Coverage references live in
`C:/wiistation-lib/cov/` and are reused. The card image of each set of inputs is cached in the main checkout's `.sdcache`, which all worktrees share (16 GB cap).

## Options

| Option | Effect |
|---|---|
| `--quick` (or a `#quick` line in the chain file) | 9-game chain `quick_gate.txt`, never PROVEN, never exit 0 |
| `ABC_BASE_REV`, `ABC_NEW_REV` | the commits the two DOLs were built from (names are resolved to shas once) |
| `ABC_BASE_COV=1`, `ABC_NEW_COV=1` | make the missing reference for that side, after a SAME verdict |
| `ABC_RERUN_BASE=1` | ignore the cache and run both DOLs again (after changing the game library, `wsx.sh`, or the Dolphin install) |
| `ABC_PARALLEL=0` | run BASE and NEW one after the other |
| `ABC_SECS=N` | wall limit per chain run (default 1500) |
| `COVBASE_REDO=1`, `COV_WT=<dir>` | remake a store; where the second work tree for NEW is |
| `WSX_SD_CACHE=<dir>`, `WSX_SD_CACHE_GB`, `WSX_SD_FULL=1`, `WSX_SD_CHECK=1` | card image cache folder, size cap, bypass, verify before each run |
| `bash scripts/wsx.sh abckey CHAIN` | prints the chain key that names stores and cached runs |
| `bash scripts/wsx.sh covbase [CHAIN]` | makes the reference of the current clean HEAD |

## Short limits (what a PROVEN still does not cover)

- Only the games of the chain: code they never run is not proven (the COVERAGE lines say which).
- Dolphin only: no real-console cache, DMA timing or IOS; the picture is Dolphin's.
- Rate-dependent audio (`resample.c`, `ratectl.c`): gate builds pin the rate, so only `tests/resample_test.c` checks it.
- Host-side code, code that runs after the record or depends on a present in flight, the menu, and code outside the `go()` window.
- A bug both BASE and NEW have is invisible; the record shows a change, not a wrong picture.
- `texture-flip` games crash the cov build, so code only they run is NOT PROVEN.

The full list with the reasons is "Limits" in `Docs/testing/TEST_METHOD_DESIGN.md`.

## Self-tests (no Dolphin, no build; run them one at a time)

```
python scripts/abcmp_selftest.py        # run comparer and --refcheck
python scripts/cov_gate_selftest.py     # the coverage gate
python scripts/abcheck_selftest.py      # the whole abcheck with pre-made runs
python scripts/srctree.py selftest      # the source stamp
```
