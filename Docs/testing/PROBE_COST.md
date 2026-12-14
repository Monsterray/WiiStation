# What the probes cost

Every debug build carries probes (`src/wii/perf_prof.h`, the presets in `scripts/build.sh`). They cost Wii time, and
the cost changes whenever a probe is added. This page holds the measured cost of each preset on the bench Wii, how to
measure it again, and the release rule (release carries no probe at all).

## How it is measured

`scripts/probe_cost.py run NAME --wii devwii` (or the release-tier test `probe_cost`, `tests/manifest.toml`):

1. Builds `build/WiiSXRX_pc_release.dol` (`WS_RELEASE_NAME=pc_release`) and `build/WiiSXRX_pc_<preset>.dol`
   (`WS_DEBUG_NAME`) for speed, light, all, deep, pmc and gate. The standard DOLs are not touched.
2. Queues `scripts/chains/play_cost.txt` once per build and round on the Wii, all at once and in order (round 2 in
   reverse), so other agents' jobs do not fall between them: 14 jobs of 9-12 minutes each.
3. `probe_cost.py report NAME` reads the runs `.runs/NAME_<preset>_<round>`:
   - **flat s**: the Wii seconds between the "chain end ... at=" stamps of the three games that run 14400 vblanks with
     the frame limit off (FrameRate=3: Spyro title, Crash Bash, Micro Machines V3). Release writes these stamps too, so
     this is the number that compares a preset with release. 1 s steps, so +-1 s per game.
   - **load**: the three games again at normal speed (3600 vblanks each); the perf block's load (the share of the
     time not waited) averaged. Release has no perf block, so its load is not known; "vs spd" is the difference to the
     speed preset.
4. `probe_cost.py ref NAME --wii devwii` stores the result as the Wii's reference
   (`$GAME_LIBRARY/refs/probe_cost/devwii.json`, with the commit, the date, the runs and the DOL md5s).
   `report` writes `.runs/NAME/table.txt`, `probe_cost.json` and `verdict.json`, and the rows go to `benchdb.py`
   (table `probe_cost`; `benchdb.py probe-cost [--wii W] [--preset P]` lists them over time).

Judged: release has no probe (below); the speed preset has no vsig (perf.log line 2 `vsig=0`); every run has all
seven chain end lines. Reported, not judged: each preset's overhead against the reference (over 1.5 x the reference's
overhead + 2 points is printed "OVER THE REFERENCE"), until two or three measurements show the spread.

## Release carries no probe

`probe_cost.py symbols [ELF]` (the smoke test `release_no_probes`, and every `report`):

- no symbol of the probe rules in the ELF (`powerpc-eabi-nm`): `g_perf*` (every counter is a field of that one struct,
  so its symbol stands for all of them), `perf_*` but `perf_datetime`, `hprof_*`, `pmc_*`, `gputil_*`, `vsig_*`, `cov_*`,
  `ptrace_*`, `__sanitizer_cov_*`, the play-log functions;
- none of the probe strings in the DOL: `# version %s probes`, `--- perf`, `gameclose:`, `smbmnt`, `hprof %u %u`.

With `--debug ELF` it also checks that the same rules find the probes in a debug build, so the check cannot pass by
looking for the wrong names: the speed, all and gate ELFs of 2026-12-13 gave 20, 26 and 23 probe symbols and all five
strings; the release ELF none.

Found on 2026-12-13: release carried `hprof_win_n` (the profiler's vblank windows, defined in every build so the
input-script parser linked; 4 bytes of BSS and the parser's `hprof` lines). They are debug-only now (`hprof.c`,
`PadWiiSX.c`); release skips `hprof` lines.

## The numbers

Bench Wii (`devwii`), 2026-12-13, run `pc1213` (`.runs/pc1213/table.txt`; reference
`$GAME_LIBRARY/refs/probe_cost/devwii.json`). Two rounds per preset (light's second round was queued again: the first try never connected
back to the PC). Every build repeated to the second: the spread is 0-3 s of the flat-out total.

| preset | runs | flat-out s (3 x 14400 vblanks) | vs release | load at normal speed | vs speed (load points) |
|---|---|---|---|---|---|
| release | 2 | 287.0 | - | - (no perf block) | - |
| speed | 2 | 310.0 | +8.0% | 33.0% | 0 |
| pmc | 2 | 311.0 | +8.4% | 33.0% | 0.0 |
| light | 2 | 462.5 | +61.1% | 53.9% | +20.9 |
| deep | 2 | 477.0 | +66.2% | 55.0% | +22.0 |
| all (build.sh default) | 2 | 489.5 | +70.6% | 55.8% | +22.8 |
| gate | 2 | 980.5 | +241.6% | 99.8% | +66.8 |

> Update 2026-12-14 (try/vsig-fast merged): the rows above are from before it. Light and deep now take the vsig hash every 60th vblank: speed +8.2% (310.5 s), light +8.7% (312.0 s), deep +49.7% (429.5 s) against release 287 s; see TEST_METHOD_DESIGN.md. The vsig rows below describe the hash at every vblank (`vsig_every=1`, benchdb preset `light1`).

Per game, flat out (s): release Spyro 101, Crash Bash 81, Micro Machines V3 105; speed 105 / 86 / 118; light
157 / 136 / 169; gate 325 / 302 / 354.

What each probe group costs (the difference of two presets that differ only in it):

| probe group | presets | flat-out s | of the smaller preset | of release | load points |
|---|---|---|---|---|---|
| base profiler (counters, per-slice CPU timing, perf.log) | speed vs release | +23.0 | +8.0% | +8.0% | - |
| vsig, the per-vblank RAM hash (`PERF_PROF_VSIG`) | light vs speed | +152.5 | +49.2% | +53.1% | +20.9 |
| primitive trace + GX sample rings (`PERF_PROF_TRACE`, `PERF_PROF_GPU`) | all vs light | +27.0 | +5.8% | +9.4% | +1.9 |
| GPU, GTE and SPU splits (`deep`) | deep vs light | +14.5 | +3.1% | +5.1% | +1.1 |
| Broadway performance counters (`PERF_PROF_PMC`) | pmc vs speed | +1.0 | +0.3% | +0.3% | 0.0 |
| GATE record (full per-vblank signature, `gate`) | gate vs light | +518.0 | +112.0% | +180.5% | +45.9 |

The GP utilisation probe (`PERF_PROF_GPUTIL`, `gputil:`, in pmc and deep since 2026-12-13) costs nothing measurable:
run `gpc1213` (devwii, 2026-12-13, `.runs/gpc1213/table.txt`), pmc with it 311.0 s flat out (+8.4%, 0 s spread) against
a release re-run of 287.0 s, the same as pmc before it (311.0 s, +8.4%); load 32.9% against 33.0%. Per game 106 / 86 /
118 s (before 106 / 86 / 119).

So: speed and pmc are the only presets near release (+8%); vsig is most of every other preset's cost; gate runs at
about 0.3x of release and is not for speed numbers of any kind (its load is 99.8%: it never waits).

Found while measuring:

- release carried `hprof_win_n` (above).
- 144 hardware runs from 2026-10-25 to 2026-12-13 have no `# version ... probes` line in perf.log. The start-up's
  settings read writes the header once (`perf_log_begin()`), and two later steps empty the file: `wii_lab.py`'s
  staging (it puts an empty perf.log) and a chain's start (`chainLoad()`, `GamecubeMain.cpp`). Dolphin chain runs kept the
  line. Both places now write the header again
  (`perf_log_restart()`, `perf_prof.c`; called from `lab_fetch()` and `chainLoad()`). The runs of this table were
  built before the fix; `probe_cost.py` takes their vsig gate from the `vsig_NN.bin` files instead.

## Older figures

- vsig (the per-vblank RAM hash, `PERF_PROF_VSIG`): 23.5% of a Wii frame, and FrameCap's pace spin 24%, on the FF7
  intro (2026-10-21, deep debug load 76% against a release-equivalent ~53%).
- Dolphin, `play_cost.txt`, 2026-10-19 (Docs/guide/DEBUG_PLAY.md): play build +3.7%, light +14% against release.
  The bench Wii's +61% for light (above, measured before try/vsig-fast; light is +8.7% now, see TEST_METHOD_DESIGN.md) shows Dolphin's timing hides most of the probe cost: measure it on a Wii.
- Bench Wii, library20, 2026-10-24 (benchdb): Crash Bash load 53.8% (light) against 32.9% (speed); Micro Machines V3
  51.1% against 30.8%.
