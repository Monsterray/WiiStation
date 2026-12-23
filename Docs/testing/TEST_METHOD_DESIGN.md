# A/B test method: design record

How `wsx.sh abcheck` decides, and why. The user guide is `Docs/testing/TEST_METHOD.md`. The measurements, audits and live results behind
each rule are in `Docs/history/TEST_METHOD_HISTORY.md` (sections and audits are named below where they hold the evidence).
Where a list is long it lives in the code, and the code is the truth: this text names the constant.

## Layers

| Layer | Files | Job |
|---|---|---|
| Record | `src/wii/perf_prof.c/.h`, `src/plugins/gpu/soft/drawGX.c`, `src/wii/vi_encoder.c`, `src/plugins/dfsound/` (presets `gate`, `cov` in `scripts/build.sh`) | the guest's per-vblank record, the presented frames, block coverage |
| Run | `scripts/dolphin_run.sh`, `scripts/sdcache.py`, `scripts/sdimage_collect.py` | one game chain in Dolphin on a fresh profile and card, results collected |
| Compare | `scripts/abcmp.py` | two runs equal or not, `--preset` and `--refcheck` rules |
| Coverage | `scripts/cov_gate.py`, `cov_report.py`, `cov_pick.py`, `depset.py`, `depbundle.sh` | which changed lines a reference run exercised |
| Source stamp | `scripts/srctree.py` | the tree id a DOL was built from |
| Orchestrator | `wsx.sh abcheck` (and `covbase`, `abckey`) | runs BASE and NEW, calls the layers, prints one RESULT line |

Self-tests: `abcmp_selftest.py`, `cov_gate_selftest.py`, `abcheck_selftest.py` (the whole abcheck with pre-made runs), `srctree.py selftest`,
and `tests/resample_test.c` for the rate path.

## The record

Built by `PERF_PROF_GATE` (preset `gate`; `cov` adds `PERF_PROF_COV` and `-fsanitize-coverage=trace-pc -fno-lto -g1`).
- `vsig_NN.bin` (magic `VSG5`, one record per emulated vblank, 13 big-endian words): RAM (every 8th word), cycle, pc, CD, JIT counters,
  `ramf` (every RAM word), `vram` (all VRAM the plugin holds), `spu` (mixer), `out` (resampled output), `drv` (bytes `sdl_feed`/`cube_feed` stored in the
  ring, with the ring indexes), `frm` (presents issued so far). Older magics: `VSG1`..`VSG4` are never PROVEN (`abcmp.py` `BASE` table).
  Non-gate builds (light, deep, ...) write `VSG7` (9 words: `VSG2` plus `ramw`, a hash of every RAM word, `src/wii/vsig_hash.h`, plus `vbl`,
  the record's vblank); it is never PROVEN either. Preset light records every 60th vblank only (`PERF_PROF_VSIG_EVERY=60`, `perf_prof.h`): it
  says whether two runs differ and in which second ("between vblank A and B": the same at A, different at B); deep and gate keep a record
  per vblank for the exact first vblank. `abcmp.py`, `vsig_cmp.py` and `smb_check.py` compare the vblanks both records have, so a light run
  also compares with a deep or gate one. (`VSG6`, the same without `vbl`, was an intermediate format of 2026-12-13; the readers keep it.)
  Both read the RAM through the locked cache (`lc.c` `lc_stream`); perf.log `vsigcheck: ok` once a game (vblank 300) says the CPU's own read agreed.
  What it costs (bench Wii devwii, 2026-12-13, `scripts/chains/play_cost.txt`, 2 rounds each, round 2 reversed; runs `vf1213_<preset>_<round>`,
  against `pc1213` of try/probe-cost, whose release took 287 s): the vsig step alone went from 3.40 to 2.37 ms a vblank (`VSIG_BENCH`).

  | preset | before: flat-out s, vs release, load vs speed | after (`lc_stream`, light every 60th vblank) |
  |---|---|---|
  | speed (no vsig) | 310.0 s, +8.0%, load 33.0% | 310.5 s, +8.2%, load 33.0% |
  | light | 462.5 s, +61.1%, +20.9 points | 312.0 s, +8.7%, +0.3 points |
  | deep (vsig every vblank) | 477.0 s, +66.2%, +22.0 points | 429.5 s, +49.7%, +15.4 points |

  Light now costs about what speed does (0.5% of flat-out wall over speed); every light and deep run printed `vsigcheck: ok` in each game
  past vblank 300 (6 per run) and no `FAIL`. Dolphin (2026-12-13): `abcheck --quick` SAME on the gate pair and the light pair (develop
  against this change); Spyro with its title input against none parts at ram 1501, cycle and pc 1504, jitb 1506 under the old and new deep
  DOLs (new `ramw` at 1500, the input word the 8th-word sample skips); the new light DOL brackets them: `ramw` between vblank 1440 and 1500,
  ram/cycle/pc/jitb between 1500 and 1560; light records equal the deep ones on every common vblank.
- `frm_NN.bin` (magic `FRM2`, header: magic, count, issued; then per present: seq, vblank, hash of the finished XFB, hash of the display configuration, kind
  0 OpenGX copy, 1 soft copy, 2 mode-change black frame, 3 audio-feed-timeout marker with hash `0xBAD0F00D`). Cap 65,536 presents per game.
- `cov_NN.bin` (magic `COV2`): block hits, recorded only while `go()` runs `psxCpu->Execute()` (the coverage window); `cov.json` has `version` 3, `window` `go`.
- Gate builds present synchronously, feed the audio ring losslessly (the emulation thread waits, `perf_feed_stall`, 3 s bound) and pin the rate ratio, so
  `drv` does not depend on host speed. The run needs `--env XFB_RAM=1` (Dolphin copies the XFB to guest RAM; `XFBToTextureEnable=False`) and `--set FPS=0`
  (the overlay digits hold host speed); `wsx.sh` passes both.

## What PROVEN requires (all of it; `wsx.sh abcheck` verdict block)

1. Both runs complete (every game has an end state, a full record and its frame file) and every per-vblank word, end state and frame record is equal (`abcmp.py --verdict`).
2. The picture is in the record (`abcmp.py --preset`): both VSG5 with frame files, `XFBToTextureEnable=False` in both `dolphin-options.txt` (last option counts),
   last `FPS` line 0, no `0xBAD0F00D` hash, and `frm` hash and `drv` each change somewhere in each run.
3. The two runs took the same inputs (`settings.cfg`, `dolphin-options.txt`, `autoinput.txt`, byte for byte).
4. Source stamp: each DOL carries the tree id of the source it was built from; the stamp must equal the tree of `ABC_BASE_REV` (BASE DOL) and
   `ABC_NEW_REV` (NEW DOL). A DOL with no stamp, or a stale one, is NOT PROVEN with the side named. This replaced the identical-DOL rule (a stale NEW DOL
   with different bytes passed it). See "Source stamp".
5. A coverage reference stands for each side (exact binding, below) and passes `abcmp.py --refcheck` against that side's gate run.
6. Every changed line that can change the DOL is judged against the reference of its side (old side: BASE reference; new side: NEW reference, `ABC_NEW_COV=1`):
   it counts as run only when EVERY block carrying it ran. `cov_gate.py` rules for what is not judged (all NOT PROVEN, never a false PROVEN):
   - `AFTER_RECORD`: functions that run after the record or set up the output (the copy-done rotation, the pre-retrace swap, mode switch, I2C writes, audio device side, the menu).
   - `HOST_SIDE`: code that reads the host clock or exists only for the host (profiler, HBC agent, frame limiter, a few single functions). The reference only vouches for the guest path.
   - `INFLIGHT_RE` / `in_flight()`: per function, a body that names a present in flight (gate builds present synchronously).
   - `BYPASSED` / `BYPASS_RE`: all of `src/plugins/dfsound/ratectl.c` and `resample.c`, `sdl_busy`, `cube_busy`, named rate symbols: gate builds pin the rate. Checked by `tests/resample_test.c`.
   - `affects_dol()`, `SRC_EXT`, `HOST_FOLDERS`, `BUILD_SCRIPTS`, `BUILD_FILES`, `NO_EFFECT_FILES`: which changed files count at all; a file the method cannot judge (Makefile, assembly,
     linker script, data, build script) is "OUTSIDE the method": NOT PROVEN.
   - Signature changes of a kept function (callers change without an edit), code lines with no instructions, and headers the scanner cannot read: NOT PROVEN.
   - The changed lines come from a diff with comments stripped and white space normalized (`code_view()`, `view_hunks()`): a comment edit or re-indent is no change (exit 4).
   The lists are checked against the tree by `cov_gate_selftest.py` (every named function and file must exist).
7. NEW is built and measured from a clean tree: the cov build refuses untracked non-ignored files that can change the DOL (`cov_gate.py --untracked`).

## Quick mode

`--quick` (or a `#quick` line in the chain file, under any name) runs `quick_gate.txt` (9 games of the full chain, chosen by `quick_pick.py` from host seconds per game with a floor of
70 percent of the blocks of each subsystem; 84 percent of the full chain's blocks at about a third of its cost) and skips coverage. It never prints PROVEN
and never exits 0: `SAME (quick, N games) - not a proof` exits 6; a gate-part reason (light/gate mix, picture not in the record, inputs differ, stale DOL)
is `SAME, NOT PROVEN (quick, N games; reason)` exit 5; `DIFFER (quick, ...; a real difference)` exit 1 (a difference in 9 games is as real as in 30).

## Exit codes

0 PROVEN; 1 DIFFER; 2 NO COMPARISON (usage, bad revision, tool error, `ABC_*_COV` with `WORKTREE` or no revision); 3 INCOMPLETE; 4 no code change (cov_gate); 5 SAME, NOT PROVEN;
6 SAME (quick). Only 0 means proven.

## Source stamp

`wsx.sh build debug gate|cov` computes `srctree.py tree WORKTREE` before the build and appends `"\nWSTREE1:" + id + "\n"` to the DOL after it succeeds (loaders read a DOL by its
section header, so trailing bytes are ignored; a second stamp replaces the first). The id is `git write-tree` of a temporary index: the working tree as it is (uncommitted
edits, untracked files, deletions), minus the files `cov_gate.affects_dol` says cannot change a build: `*.md`, `Docs/`, `LICENSE`-like files and the files in the host folders of
`cov_gate.HOST_FOLDERS` (`scripts/`, `tests/`, `tools/`, ...) that no Makefile, build script or source of the build names (`BUILD_SCRIPTS` always stay in). For a revision the same filter is applied to `git read-tree REV`. So `WORKTREE` works, a docs-only commit
on top of a build does not stale it, and a stale or old DOL is refused. abcheck reads both stamps and both trees before the runs start.
The tree is read again after the build: if it changed while the build ran, `wsx.sh build` prints `BUILD NOT STAMPED` and exits 1 (the DOL has no stamp, so abcheck will not call it PROVEN).

## Exact reference binding

A coverage reference is the store `C:/wiistation-lib/cov/<rev12>_cw_<chain>_<key>/` (`cov.json`, `idx.json`, `bins/`, `build_deps`). It counts only when the revision inside
`cov.json` is the commit it stands for (`bind()`, `find_cov()` in `cov_gate.py`). No ancestor rule, no ranking, no docs-only exception: every commit used as BASE or NEW needs its
own store (about 19 min once; `ABC_BASE_COV=1`, `ABC_NEW_COV=1`, `covbase` make it, only after a SAME verdict). Stores without `_cw_` (before the coverage window) are skipped as "not windowed".
A reference must also pass `abcmp.py --refcheck`: its own per-vblank record, frames and run inputs equal those of the gate run it is paired with. That proves the guest took the same path,
not that host-only code ran the same way (hence `HOST_SIDE`).
`build_deps` (from `depbundle.sh` and `depset.py`) is the dependency set of the cov build; a file in it counts as DOL-affecting, and the `uninst` list (files that uninstrumented objects depend on)
makes a change there NOT PROVEN.

## The lock

One reference maker at a time: `C:/wiistation-lib/cov/.making`, a folder holding the maker's Windows PID, built whole as `.making.new.<PID>` and renamed into place with `mv -T`
(no moment without a PID). It is taken BEFORE the second work tree (`<repo>-covnew`, `COV_WT`) is touched. A lock whose process is gone is taken over by renaming it to
`.making.dead.<PID>.<mtime>`; of several makers exactly one wins; a grave is never pruned while it protects the lock, and graves older than a day are pruned. Every killed-maker state
is one the next maker resolves. Accepted residue: a maker killed between the move and the `touch` of its grave, which only matters to a maker stalled across two lock lifetimes.
Code: `cov_lock_take`, `cov_lock_release`, `cov_ref_make` in `wsx.sh`; the lock section of `abcheck_selftest.py` has the cases (and `ABST_ONLY=lock` runs just them).

## Chain key

`wsx.sh abckey CHAIN` (`scripts/chain_key.py`): 16 hex digits of sha256 over `== chain` + the chain file, then `== <relative path>` + bytes (or `== missing`) of each input: the
`scripts/autoinput/<f>` of every game whose input script is `sd:/wiistation/<f>` (the games as `scripts/chainfile.py` reads the chain, by WiiStation's own rules), `dolphin_run.sh`,
`profile.sh`, `runfiles/autoinput_none.txt`, every file under `scripts/runfiles/` and
`profiles/template/`. It names the stores and the cached runs (`.runs/abcache/<dolsha>_<chain>_<key>.run`). Not in the key: the game files, `wsx.sh`, the Dolphin install, `sdcache.py`,
`sdimage_collect.py`, `result_files.py` (the card cache keys its own inputs), and `chainfile.py` (it picks the input scripts above and the game folders `dolphin_run.sh` puts on the
card; it is the parser of every chain tool, so hashing it would orphan every store at each edit, and `tests/chainfile_test.py` holds it to WiiStation's rules): after changing those,
`ABC_RERUN_BASE=1`. The run drivers stay in the key on purpose (they set the Dolphin flags and the card
the guest sees); every edit of them orphans every store and cached run once (about 19 min per store). The self-test holds a golden key of a synthetic repo so the key can not change by accident.
Open point: a run manifest checked by `--refcheck` could replace hashing the drivers.

## SD card cache

`dolphin_run.sh` asks `sdcache.py` for a prebuilt card image keyed by the set of inputs: Dolphin.exe size and mtime, library BIOS, fonts, states and Mii, every game folder of the chain
(files up to 8 MiB by content, bigger by size and mtime), the run files (`autoinput.txt`, `settings.ini`, `autoboot.txt`) by hash, the card files. Only save states the chain names
(`State=NAME`) go on the card (`WSX_STATES_ONLY`). Each run gets a fresh copy with `EnableFolderSync=False`; results are read back in one process (`sdimage_collect.py`, which takes the "sd" rows of
`result_files.py`), in every mode.
Cache: the main checkout's `.sdcache`, shared by its worktrees (`WSX_SD_CACHE`), cap `WSX_SD_CACHE_GB` (16, least recently used first; an image over the cap is refused), originals read-only, a sidecar `KEY.json` with size and sha256
(`WSX_SD_CHECK=1` verifies before each run). `WSX_SD_FULL=1`, `WSX_PROFILE`, `CARDS=1`, `SMB_FROM`, or `DOLPHIN_ARGS` naming WiiSD use the old path (staged folders, the slow exit check; the collect is the same). The guest sees fewer files on the card, so
its heap line `pfmem: ... used=` in `tty.log` differs (1046 legacy, 1078 cached); no record differs.

Proofs (A10_gate, 2026-11-23): quick and full records of cache hit and miss runs equal the legacy runs (`vsig`, `frm`, `vram`, `tty.log` byte-identical except the `pfmem` lines; files that
differ are host timing and differ between two legacy runs too); the cached image holds exactly the staged folder (`sdcache.py verify`: tiny 38/38, quick 25/25, full 101/101 files, 0 differ, 0
extra); the image hash with the clock fields masked (`sdcache.py hash`) equals independent fresh Dolphin builds; the same chain twice gives identical records (no carry-over); quick records equal the
full run's for the same 9 games (18 of 18 files); a quick DIFFER (TW9_late) is found at game 1 vblank 1 (`drv`). The fast exit check (a 2 s poll, three `tasklist` misses) put `[t+Ns]` phase stamps
in `run.log`; a 1-game chain went 62 s to 33 s. Timings are in the user guide; before and after (legacy to cache hit) fell about 30 percent.

## BASE and NEW at the same time

`ABC_PARALLEL` (default 1): `abrun()` starts both chain runs in the background and waits. Nothing is shared: own run folder (`abc_<sha>_<key>`), own ephemeral profile, own Dolphin user directory,
own card copy, own log; the card cache is read-only for both (a simultaneous miss builds the image twice; the second store is a no-op, temp names carry the PID). Records are the same bytes as serial
(quick: 36 files, 2 serial + 2 parallel runs, 0 differ; full: 120 files, 0 differ). Gain 17 to 45 percent. A cached BASE (or identical DOL bytes) means one Dolphin only. Do not read host timing
files (`perf.log` fps, `aq`, `vtl`) of parallel runs as speed.

## Limits (consolidated)

None of these can turn into a false PROVEN by the tool's own rules; the tool cannot show them either.
- Code the chain's games never run (the COVERAGE lines say which); texture-flip (3 games) crashes the cov build at load (ISI at 0x2d2d2d2c, cause not found), so code only they run is NOT PROVEN.
- Outside the coverage window (`go()` Execute loop): boot, loader, menu, message boxes, file browser, `players.c`, game switches, end-of-game reports. A false NOT PROVEN by design; needs a menu walk, host test or Wii.
- Menu, loader (SMB, DVD, FAT), achievements, disc change and pads are 0 to 23 percent covered and cannot be gated by a chain.
- Dolphin only: the picture is Dolphin's EFB copy (comparable only on the same install, backend and driver: `ABC_RERUN_BASE=1` after changing one); real GX, cache, DMA, IOS are not covered.
  It sees a CHANGE of the picture, not a wrong one; a pixel moved less than one YUV step may not move a byte; a frame drawn and never presented is not in it.
- Rate-dependent audio (`resample.c`, `ratectl.c`, `resample_set_ppm`, `ppm`, `voice_rate`, the voice-frequency write): bypassed, listed as bypassed; the check is `tests/resample_test.c`.
- Host-side code (`HOST_SIDE`), code after the record (`AFTER_RECORD`), present in flight (per function), the video-interface scanout, TV mode switches (kind 2 has no chain game), what the
  audio device does with the bytes in the ring.
- The per-vblank VRAM hash sees only what the plugin keeps in `psxVuw`; OpenGX draws into the EFB and is seen only through the picture hash.
- Coverage instruments only our sources and OpenGX (not Lightrec, libogc, libchdr, Dolphin) and counts basic blocks, not values or branches. A block is the range between two coverage sites; the
  compiler can duplicate or merge code so one range may hold several real blocks. The index comes from the non-LTO cov build, the gate DOLs are LTO: block execution is a source-level property, so a line
  that ran in the cov build ran in the gate DOL; compiler-introduced semantic differences are what the per-vblank record catches.
- `#if 0` blocks and assembly comments count as code (editing them is NOT PROVEN). A name carrying present-in-flight state under another name is a miss: add it to `INFLIGHT_RE`.
- The `#expect` lines of the chains have never had a negative run (a wrong disc, a changed expectation): `run_verdict.py`'s check is untested against a chain that should fail.
- Release DOLs carry `__TIME__`: compare DOLs (not ELFs) with `cmp -l` (4 differing bytes is identical).
- The PC throttles its CPU: compare guest `wall_us`, never wall time; a timeout set from one run can fail on another.
- Accepted lock window (see "The lock").
- Source stamp: see its residue above; the stamp says which tree was built, not that the build was correct.

## Post-merge restructure (open)

Move the scripts into `scripts/ab/`; make `abcheck` a Python orchestrator (`--base-rev --new-rev --cov none|base|both --quick --serial --rerun --secs`, the verdict a pure tested function)
with `wsx.sh abcheck` a thin wrapper; replace the driver hashes in the chain key with a run manifest checked by `--refcheck`; a fast self-test subset or parallel self-tests (about 14 min now);
ship small fixtures for the 20 `abcmp_selftest.py` cases that read finished runs.
