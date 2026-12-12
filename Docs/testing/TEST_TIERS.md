# Test tiers: the manifest and the runner

`scripts/wsx.sh test smoke | area NAME | changed [BASE] | release [--list] [--no-wii] [--only ID,..] [--dol PATH]`
runs the tests that `tests/manifest.toml` names for a tier and says, for each, whether it passed. It is
`scripts/test_tier.py`; `tests/test_tier_test.py` checks the manifest and the runner's judgments (`tests/run_all.sh` runs it).

## Rules

1. **No evidence, no pass.** A test names what it needs: `expect` lines in perf.log, `needs_probes` (gates of perf.log's
   `# version V probes ...` line), an A/B record comparison, or its command's exit code. A missing perf.log, verdict or
   evidence line, or a probe gate that is off, is NO-RESULTS. NO-RESULTS fails every tier.
2. **A skip is a result.** A SKIP is printed with its reason and counted. A test may allow named skips
   (`skips_allowed`) outside the release tier; release allows none.
3. **A rule under the noise is reported, not judged** (`judge = "report"`): the run's verdict is printed and the test is
   RAN. `smb_gol`'s rule (at most 1 more silence on the share) is under devwii's spread (4, 5, 8, 23 more, 2026-12-12).
4. **A test must be able to fail.** Each judgment in `tests/test_tier_test.py` and `tests/run_verdict_honest_test.py`
   has its negative case.

## Results

| Per test | Meaning |
|---|---|
| PASS | everything it names was there and right |
| FAIL | a check failed (an `expect` line wrong, records differ, command exit 1, verdict CHECK or DIFFERS, build failed) |
| NO-RESULTS | the evidence is missing (no line of the kind, no verdict, probe off, record not full, timed out) |
| RAN | it ran and nothing was judged (no rule, or `judge = "report"`) |
| SKIP (reason) | not run: `--no-wii`, an area with no tests, a host-test skip |
| WII-LOST | the Wii did not come back (wii_run.py) |

The tier is PASS (exit 0) when every test is PASS or an allowed SKIP, FAIL (exit 1) on any FAIL, NO-RESULTS or WII-LOST,
and INCOMPLETE (exit 5) otherwise. Output: `.runs/test_<tier>_<stamp>/summary.txt` and `summary.json` (one line per test:
result, seconds, reason, run folder), a log per test, and the DOLs the runner built (`dols/`).

The runs' own verdicts (`run_verdict.py`, which `wsx.sh run` and `chain` now exit with: 0 OK or RAN, 1 CHECK or DIFFERS,
2 NO-RESULTS) feed this: a chain with no `#expect` or `# verdict:` line is **RAN**, not OK; a chain can ask for probe gates
with `# verdict: needs vsig`; under `--base` a frame or audio dump on one side only is NO-RESULTS.

## Tiers

| Tier | What | Seeded with |
|---|---|---|
| smoke | every commit | `host` (`tests/run_all.sh`), `smoke_chain` (smoke.txt, both games end), `boot_smoke` |
| area NAME | a change touches the area | `lc`: LC1 `lc_identity` (quick_gate on one gate DOL, LockedCache=0 vs 3, every per-vblank record equal, `lcdma: ok`, side A `lc: mask=0`), LC2 `lc_selftest_hw` (devwii and lrwii, `lcdma: ok` with qpeak>=1 qend=0 bad_words=0), LC3 `lc_frames_hw` (devwii, `lc_frames.txt`: a Spyro replay with LockedCache 0 then 3 in one boot, 4 `dump` lines each, every VRAM and TV-picture dump pair byte-identical, `lc: mask=0` and `lc: mask=3` both shown), LC4 `lc_mask` (host: the mask helpers, and `lc_configure()`/`lc_report()` from `lc.c` itself); `smb`: `smb_cache` (host), `smb_gol` (reported); `cheats`: `cheats_host` (host) |
| changed [BASE] | the areas of the files changed since the merge base with BASE (default develop), including uncommitted and untracked files | the union of their area tests; an area with none is a SKIP (allowed only when the area says `untested`, as `docs` does); a changed file that maps to no area is printed and makes the tier INCOMPLETE |
| release | a release candidate | every test with tier `release` |

The path-to-area map is `[area.*].paths` in the manifest (`{a,b}`, `**`, `*`, `[ch]`). Every tracked file maps to at
least one area: `tests/test_tier_test.py` fails on a file that maps to none. The design behind all this, with
the inventory of the existing tests and the SMB and locked-cache plans: `.runs/scratch/test-design/TEST_TIERS.md` (local).

## Builds

A tier builds each preset its tests name once, as its own DOL: `build/WiiSXRX_tier_<preset>.dol` from
`build/tier_<preset>/` (`WS_DEBUG_NAME`, `scripts/build.sh`), then copies it into the tier folder (`dols/`).
`build/WiiSXRX_debug.dol` (the DOL movies are recorded with) and `build/WiiSXRX_Release.dol` are never written: the
runner takes their md5 before and after each build, and a build that changed one is a FAIL. Manifest builds are debug
builds (`build = "debug PRESET"`).

## Judging fields beyond `expect`

- `expect_a`: regexes for the first run of an `ab` pair (`lc_identity` checks side A really ran with `lc: mask=0`).
- `same_dumps = [A, B]`: every `dump` file of chain game A (`vram_gNN[_dKK].bin`, `xfb_...`) equals game B's byte for
  byte; the number of dumps is the `dump` lines of the game's input script. A missing or empty file is NO-RESULTS.
- `xfb_mask = "fps_overlay"` (with `same_dumps`): unattended runs keep the FPS overlay on, and its numbers differ from
  run to run, so an xfb pair may differ inside the overlay's box and nowhere else; VRAM dumps stay compared whole. The
  box comes from the draw calls (`showFpsAndDebugInfo` in `src/plugins/gpu/soft/drawGX.c`: the FPS line at 10,35 scale
  1.0 and debug line 0, the MEM line, at 10,60 scale 0.5, in IplFont's 640x480 units), each line at its longest
  (`9999` for every number), the widest glyphs of the menu fonts, both projections (4:3 and the 16:9 pillarbox), scaled
  to the dump's picture size, padded 2 pixels: x 8-471, y 33-73 at 640x480; y 15-37 at 640x240
  (`scripts/test_tier.py overlay_box`). The other debug lines are not masked. An xfb dump whose size is not its header's
  is NO-RESULTS. `tests/test_tier_test.py` checks the draw calls are still those, and that a pixel just outside the box
  FAILs.
