# A/B test method: history (archive)

The record of how the A/B test method was measured and audited (2026-11-21 to 2026-11-23): sections 1 to 15 and the later audits, written in
order, so an earlier text can be superseded by a later one. It is NOT the current description. Current texts:
- `Docs/testing/TEST_METHOD.md`: the user guide (when to use, recipe, RESULT lines, costs, options, short limits).
- `Docs/testing/TEST_METHOD_DESIGN.md`: the design record (formats, PROVEN rules, binding, lock, chain key, SD cache, limits).

What changed since this text was written: the sections' "How to test a change" and "Quick check vs full proof" moved into the two documents above; the
identical-DOL rule (section "Known limits": "taken on trust", and the How-to) is replaced by the source stamp (`scripts/srctree.py`); `PERF_PROF_VSIG3` is now `PERF_PROF_GATE`;
`ABC_QUICK`, the quick-with-coverage wording and `chain_key_sh`/`WSX_CHAIN_KEY_SH` are gone; the probe chains (`cov_probe*`, `cov_stab`, `xfb_short`, `ref_gate.txt`,
`ref_gate2.pick.txt`) and `make_cov_probe.py`, `cov_merge_runs.py` were dropped (they are on tag `archive/test-method`, if kept). Paths in the old text such as `WT` (`ws-test-method`) are scratch folders and may be gone.
Old statements about `VSG3`/`VSG4`/`COV1` are history.

## 1. Short answer

1. Bit-exact A/B in Dolphin is feasible today, with no extra knobs beyond what `wsx.sh chain --fast`
   already sets (`SoundRateControl=0 SoundTempo=0`, no frame dump, release-style single boot).
   Same DOL, same chain, run three times (alone, and once while a full LTO build ran on the same PC):
   end-of-game fingerprint (guest RAM hash, VRAM hash, pc, cycle, SPU mixer hash, resampled audio
   hash) and every per-vblank vsig record were identical. Ten-game chain, two runs: identical.
2. A behavior-neutral source change (swap two functions, rename a static; the DOL differs at byte
   1,035,274) gave identical signatures in all 3 games that completed (no false alarm).
3. A real change is caught only if the reference set runs the code. Measured:
   - CD timing +1 cycle on the seek floor: caught. First divergence at vblank 34 to 39, `cycle` first,
     `pc` 11 to 20 vblanks later, `ram` later still (WT/.runs/ref_B2cd).
   - SPU envelope detail (`EnvelopeVol <= level`) and one soft GPU blend mask: NOT caught, state
     identical in all games run. Not a method failure: those branches never ran in Spyro's first 1800
     vblanks. This is the coverage limit; a mutation list per subsystem must be checked against the
     reference set (section 8, step 3 is the stronger version of this test).
4. The existing per-vblank signature (vsig, VSG2) is blind to VRAM, SPU and audio output. It hashes
   only every 8th word of 2 MB RAM, plus cycle, pc, CD hash. GPU and SPU changes show only in the
   end-of-game `state:` line (vram, spu_hash, out_hash), so they have no "first diverging vblank".
   Fix prototyped (section 6, VSG3).
5. Parallel Dolphin runs do NOT break determinism (games 1 to 3 of four parallel runs matched the
   solo run exactly) but they are far slower than expected and conflict on port 4299 (section 3).

## 2. Determinism measurements (item 1)

| Run (WT/.runs/) | What | Result |
|---|---|---|
| det_smoke_a1, det_smoke_a2 | `chains/smoke.txt` (Crash 3, MediEvil, 600 vblanks each), DOL A, `--fast`, alone | identical: state, vsig 599 vblanks x2 |
| det_smoke_a3_underbuild | same, while `wsx.sh build` was linking | identical (wall 103 s instead of 81 s) |
| det_smoke_b1 | DOL B1 (neutral change) | identical |
| ref_A1 | `chains/ref_gate.txt` (10 lines, 12,700 vblanks), DOL A, alone | reference run for section 3 |

Facts read from the code and docs (not re-measured):
- Knobs that already make runs repeatable and are on by default in `wsx.sh chain|run`: audio rate control
  off (`SoundRateControl=0 SoundTempo=0`; with it on, resampled `out_hash` parts after 1 to 2 minutes
  though the guest does not), per-run fresh Dolphin profile, fresh memory cards each game, fixed
  autoinput. `FrameRate=3` (Unlimited) and `JitDelay=0` are said to keep replays exact (AGENTS.md,
  measuring.md) but were not measured here.
- Not exact across builds by design: Lightrec `jitcode sum=` (heap layout), the `tb=`/`limit_drop`
  host-time fields (abcmp.py drops them), frame dump numbering (one PNG per present, off by one
  between DOLs), anything under a rate-controlled audio dump.
- A CPU-core or timing change moves every recording (IRQs land at other block ends). Then A/B means
  "same recording, compare behavior counters", not bit-exact (measuring.md "A CPU-core change...").
- Knobs NOT yet tested for their effect on determinism: Core=1 interpreter vs Lightrec (the chain has a
  Core=1 line; compare two runs of it), CdPrefetch on/off (`chains/spyro_determinism.txt` exists, not
  run), JitThreadTest, `--realtime` vs `--fast`, Dolphin dual core, CustomRTC, share/SMB (not used in the
  gate, so not a risk), DSP LLE sound path.

## 3. Sensitivity and cost measurements (items 2 and 3)

DOLs (all `debug light`, WT/.runs/dols/; diffs in WT/.runs/):
- A_light = develop. B1_neutral = `psxcounters.c`: swap `psxRcntRmode`/`psxRcntRtarget`, rename a static.
- B2_cd = `cdrom.c` seek floor 20000 -> 20001. B2_spu = `src/plugins/dfsound/adsr.c` `<` -> `<=` at the sustain test.
  B2_gpu = `src/plugins/gpu/soft/soft.c` mode-0 blend mask 0x7bde -> 0x7fde on one operand.

Reference chain `scripts/chains/ref_gate.txt` (new, in WT, uncommitted): Spyro under OpenGX, Soft Fast,
Soft Timed (1800 vblanks each, title-screen input), Spyro Core=1 interpreter (600), Crash 3 with the
recorded pad-1+pad-2 replay (2400), FF7 intro with FMV (1800), Rayman CUE with CD-DA (900), MediEvil CHD
(600), Frogger PBP and ISO (300 each). Alone, `--fast`: 3 min 36 s total, of which Dolphin 178 s;
guest time 211 s. So `--fast` gives only about 1.2x here (the guest waits on its own limiter);
fixed cost about 35 s (profile build, SD pack, boot, collect). Per game: 5 to 38 s guest time.

Results, A vs each (WT/.runs/ref_*; only games 1 to 3 completed in the four-parallel batch, see below):

| B | game 1 OpenGX | game 2 Soft Fast | game 3 Soft Timed | verdict |
|---|---|---|---|---|
| B1 neutral | same | same | same | no false alarm |
| B2_cd | vsig differs at vbl 39 (cycle@39, pc@50, ram@82) | same numbers | differs at vbl 34 (cycle@34, pc@54, ram@398); end state cycle 1015499679 vs 1015499672 | caught, within 40 vblanks |
| B2_spu | same | same | same | not exercised |
| B2_gpu | same | same | same | not exercised |

Interesting facts from the A1 end states: Spyro OpenGX and Soft Fast have the same RAM hash and cycle
(1015511041) but different VRAM hash (OpenGX keeps a partial VRAM): GPU plugins can be compared on guest
state, but VRAM equality only holds within one plugin. Frogger PBP and Frogger ISO give the same RAM,
VRAM, pc and cycle: format equivalence is observable.

Parallel cost (the four runs started together, `--secs 600`): none finished the 10-game chain;
Dolphin was cut off by the 600 s limit after game 3 (a solo run finishes game 3 after about 100 s).
Roughly 5x slower per run with 4 at once, so 4 parallel is slower overall than 1 at a time (4 x 3.6 min
sequential = 14 min vs more than 10 min for 30 percent of the work each). Also dolphin.log shows
`SO_BIND failed ... 192.168.8.147:4299` (the HBC agent port, one listener per host) in parallel runs.
Not measured: 2 parallel, reason for the slowdown (thermal, memory, Dolphin spin loops). Do not claim
parallelism until the 2-instance run is measured.

Host unit tests: `sh tests/menu_engine/run.sh` runs 15 to 17 suites and runs before every `wsx.sh build`
(about 10 s, "15 suites passed"). They cover menu engine, explorer, covers, disc_serial, m3u, psx_analog,
sub_cache, smb_cache, config_parse, psx_trigger, cdimg_util. They do not touch cdrom.c, spu, gpu, core.
Other host harnesses: `tests/gte_ab`, `gte_fuzz`, `gpu_fill`, `card_io`, `boot_smoke`, and Python
`tests/*_test.py`. Their run time and flakiness were NOT measured.

## 4. Proposed method (gates)

Idea: guest state is deterministic, so a refactor that should not change behavior must give an
IDENTICAL fingerprint stream on the reference set, and a first-diverging-vblank report when it does not.

- G0, every edit (seconds): `sh tests/menu_engine/run.sh` (already in every build) plus the pure-module
  host tests for the files touched (cdimg_util, m3u, config_parse, sub_cache, disc_serial ...).
- G1, every change before commit (about 2 min): build `debug light` (about 2.5 min incremental, LTO link)
  and run `chains/smoke.txt` or a 3-game cut of ref_gate (about 80 s). Compare with a stored A result
  using abcmp.py. Catches boot, CD, JIT, core regressions that show in RAM/cycle in the first 600 vblanks.
- G2, every wave of the refactor (about 4 min plus 2.5 min build): the full `ref_gate.txt` chain on A and
  on the new DOL, in sequence, `abcmp.py ref_A ref_NEW`. Identical = no behavior change in everything the
  chain runs. A is built once per wave from the wave's base commit and the result kept
  (`baselines/`, `baseline_add.py`), so it is run once, not per change.
- G3, per release (existing): tier 1 and tier 2 of `Docs/testing/TEST_REGIMEN.md`, replays (`replay3`,
  `replay_rest`), ps1-tests accuracy, padtest_dx matrix, statecheck; then the Wii queue only for what
  Dolphin cannot show (speed, DVD drive, SD/USB timing, real GX). Not part of the per-change loop.
- The picture in the gate (VSG5, seventh audit): the A/B compares the ORDERED LIST OF PRESENTED FRAMES (`frm_NN.bin`: picture hash, display config, issue vblank, kind), not a
  sample of the TV at each vblank. Why: Dolphin writes the EFB-to-XFB copy to guest RAM lazily (it flushes pending copies at draw-done, `BPStructs.cpp`), and which buffer is the
  front one at a vblank depends on the video-interface retrace, which is host timed; so a per-vblank sample (VSG4) was nondeterministic (section 15, live4). A gate build waits for
  each copy to finish before the next present and hashes the finished buffer in the main thread, so the list does not depend on the host. The audio side is the same idea: `drv`
  hashes what the driver stored in its ring.
- Layers: pure functions (path, cue, m3u, settings parse, cdimg) belong in host tests, which are the
  fastest and most precise. Everything that touches guest time or plugin output belongs in the A/B
  signature run. Speed and hardware-only behavior stay on the Wii.

Commands (A/B, one at a time; `PY=C:/Python312/python.exe`):
```
export WSX_RUNS=$PWD/.runs
bash scripts/wsx.sh build debug light && cp build/WiiSXRX_debug.dol .runs/dols/NEW.dol
bash scripts/wsx.sh chain ref_NEW ref_gate.txt --dol .runs/dols/NEW.dol --fast --secs 270
$PY scripts/abcmp.py .runs/ref_A .runs/ref_NEW          # exit 0 identical, 1 differs
```
`--secs` must exceed the chain (270 s was enough alone; the Bash tool backgrounds at 180 s, so start it
with run_in_background and use `wsx.sh wait NAME --timeout 240`).

## 5. What the method cannot catch

- Code the reference set does not run (shown by B2_spu and B2_gpu). Needs a mutation score per subsystem
  (section 8) and more lines in ref_gate for the gaps (semi-transparent GPU modes, reverb, XA, multitap,
  memory card writes, disc change, menu).
- OpenGX picture correctness: OpenGX VRAM is partial. Since the frame record (VSG5 `frm_NN.bin`, section 15) an A/B sees a change in what OpenGX or the present path puts on the TV;
  what it still cannot see is in section 11.
- Real-time behavior: speed, pacing, rate-controlled audio, hardware timing, DVD, USB, Wi-Fi/SMB.
- A change that is meant to alter timing (CPU core, CD timing): bit-exact is impossible by design; use
  behavior counters (irq, cd reads, pad polls) with `replay_check.py`.
- A stale-global oracle (the audit's CdromId example): fingerprints compare two builds, so they do not
  care what a test asserts. But a chain's own `#expect` checks can be fooled; each chain with an
  expect line needs one negative run (wrong disc, expect must fail). Not done.

## 6. Tooling changes (sizes are estimates)

1. `scripts/abcmp.py` (written, WT, about 150 lines, tested on the runs above). Needs: treat a game
   missing in one run as INCOMPLETE (now it prints every field as a difference when a run was cut off);
   skip-out flag default for rate-controlled runs. About 20 lines.
2. `wsx.sh abcheck BASE_DOL NEW_DOL [CHAIN]` (about 40 lines of bash): run chain with each DOL in turn
   (sequential until parallel is measured), call abcmp.py, print "IDENTICAL" or first divergence per game
   with the subsystem (field that parted first: cd, cycle, pc, ram, vram, spu, out).
3. VSG3 in `src/wii/perf_prof.c` (written in WT, uncommitted, about 20 lines + 2 lines each in
   vsig_cmp.py and abcmp.py, build running at hand-off): per-vblank full RAM hash (`ramf`), full VRAM
   hash (`vram`), SPU mixer hash (`spu`), output hash (`out`). Gives a first diverging vblank for GPU
   and SPU changes. Cost: about 786 K word hashes per vblank on the guest; debug builds only (vsig is
   not in `speed`/release). Not yet measured (host time under Dolphin and on a Wii).
4. In-guest XFB hash (about 15 lines, build on the `xfbcol` code at perf_prof.c:1124, needs
   `XFB_RAM=1`): picture proof for OpenGX without PNGs. DONE in two steps. Sixth audit: VSG4 field `xfb`, one sample per vblank (nondeterministic, replaced). Seventh audit
   (section 15): VSG5 plus `frm_NN.bin`, the list of presented frames hashed after a synchronous present in gate and cov builds (`perf_frame_present`, `perf_frame_wait` in
   `src/wii/perf_prof.c`, called from `src/plugins/gpu/soft/drawGX.c`), and `drv` (driver output hash, `src/plugins/dfsound/sdl.c`, `src/plugins/dfsound/cube.c`).
5. Unique HBC-agent port per instance (or agent off in test runs) before running Dolphins in parallel
   (small; where the port is chosen was not looked up).
6. `ref_gate.txt` (written) plus a short `ref_smoke` cut (3 games, about 80 s).
7. Store each wave's A result as a baseline (`baseline_add.py` exists).

## 7. Surprising findings

- vsig is weaker than the docs suggest: 1/8 of RAM, no VRAM, no SPU. A GPU or SPU refactor could pass
  `vsig_cmp.py` and be wrong.
- Four Dolphins in parallel are about 5x slower each. Do not plan on parallel gates without measuring 2.
- Two weak mutations (SPU, GPU) passed cleanly: the reference chain's coverage is the real limit.
- Build is not the cost: incremental `debug light` is 2.5 min (LTO link); first build in a new worktree
  about 5 min including deps. A and B DOLs for one gate cost more than the chain run.

## 8. Second agent: what was built, what is open (partial, stopped at its size limit)

Built and committed on try/test-method (nothing merged or pushed):
- `scripts/abcmp.py` rewritten: a game with no end state or too few vblanks is INCOMPLETE (exit 3), a real
  difference wins (exit 1), reads VSG2 and VSG3 files, names the part that parted first (CD, JIT, timing,
  CPU flow, RAM, GPU/VRAM, SPU, audio). Tested on ref_A1 vs ref_B1 (INCOMPLETE, no false difference) and
  ref_A1 vs ref_B2cd (DIFFERENT, vblank 34 to 39 as before).
- VSG3 behind a build gate: `PERF_PROF_VSIG3` (preset `wsx.sh build debug gate`), default off, so `light` is
  unchanged. Not yet built from this gate and not measured.
- Coverage: `PERF_PROF_COV` + preset `wsx.sh build debug cov` (adds `-fsanitize-coverage=trace-pc`; the
  callback `__sanitizer_cov_trace_pc` in `src/wii/perf_prof.c` sets one bit per call site and writes
  `cov_NN.bin` per chained game; `dolphin_run.sh` collects it). Tools: `scripts/cov_report.py` (index the
  ELF, per-subsystem table, never-executed functions, dump), `scripts/cov_gate.py BASE NEW --base-cov`
  (lists changed functions and whether the reference run executed them; exit 3 = not proven),
  `scripts/cov_pick.py` (greedy set cover over a probe run, writes the gate chain),
  `scripts/make_cov_probe.py` + `scripts/chains/cov_probe1..3.txt` (83 candidate inputs: ref_gate, all disc
  formats, CPU/DMA/timer/SPU/MDEC/CD/pad ps1-tests, 14 GPU tests x 3 plugins, GTE on both cores, card_io,
  statecheck, real-BIOS boot). The new test EXEs were staged in `C:/wiistation-lib/games/Tests/ps1t_*`
  (spu-test, spu-memory-transfer, spu-ram-sandbox, spu-stereo, mdec-4bit, mdec-frame-24bit-dma,
  mdec-frame-15bit, cdrom-getloc, cdrom-timing, cdrom-disc-swap, input-pad). cov_gate.py and cov_pick.py are
  untested (no coverage data yet).

NOT working yet (first thing to fix): the cov build instruments almost nothing of our own code. The index
of `.runs/dols/COV.elf` has 11,460 blocks: 1,012 in `deps/opengx/gc_gl.c` and 10,446 with no line info
(functions of rc_*/achievements: the objects the Makefile builds with `-fno-lto`). The main objects are LTO
(`-flto` in `src/wii/Makefile_Wii:96`) and GCC drops `-fsanitize-coverage` at LTO. A second build with
`-fno-lto` appended to the preset gave the same 11,460 blocks, so either that flag did not reach the main
objects (check with a verbose make in the mirror `C:/devkitPro/msys2/tmp/wiistation-build-78f995fe66`, and
whether the "probe gates changed, cleaning" step really removed the objects) or they were not rebuilt. The
non-LTO objects also carry no `-g`, so addr2line gives `?`: add `-g` to the cov preset. Alternatives if that
fails: function-level coverage with `-finstrument-functions`, or `-fno-lto` per file in the cov preset only.

Stopped before: no coverage number measured, reference set not re-chosen, VSG3 not built or timed, the
sensitivity runs (A3 twice, B3_neutral, B3_spu, B3_gpu) not run, `wsx.sh abcheck` not written, 2-parallel not
run, per-wave base store not done. Sections 1 to 7 above are the first agent's text, unchanged.

Facts found this time:
- The first agent's `.runs/build_b3.sh` was NOT dead: PID 52084 (bash .runs/build_b3.sh) was still building
  in WT from 23:36 and mutates `psxcounters.c`, `src/plugins/dfsound/adsr.c`, `src/plugins/gpu/soft/soft.c` (it `git checkout`s them
  after each build). It started before the VSG3 edit was gated, so A3/B3_* DOLs are unreliable: rebuild them.
  Stopping it was denied to this agent (process kill); when it ends, `git status` in WT should show
  psxcounters.c clean. Commit only by named paths. `.runs/build_debug.log` is shared by every build.
- Builds for this work ran in a second, detached worktree `.../opencode/ws-test-method-b` (at 196a21f5, scoped
  with worktree_scope.py) through `WT/.runs/build_b.sh NAME PRESET` (copies perf_prof.c/h and build.sh from WT,
  writes `WT/.runs/dols/NAME.dol/.elf` and a line to `WT/.runs/build_b.status`). Remove it when done:
  `git worktree remove --force` on that path.
- Three `tests/menu_engine/run.sh` runs while builds were going took 153, 211 and 78 s (15 suites, same output
  every time, no flake). The 10 s in section 3 is the idle figure; re-time with nothing else running.
- The HBC agent port clash is harmless: `src/wii/hbc_home.c:35` sets `cfg.no_network = lab_active()`; in
  Dolphin runs a failed SO_BIND only means no listener, and games 1 to 3 of the parallel runs matched. A unique
  port per instance is needed only if `hbc.py` must talk to an instance. The 5x slowdown of 4 parallel runs is
  unexplained and 2 parallel was not measured.
- #expect audit (partial): the oracle is `scripts/run_verdict.py:97` (regex against the game's own slice of
  perf.log plus its tty.log messages; an unfinished game is reported, not passed). The stale CdromId hole was
  closed in 40b76050 (`GamecubeMain.cpp` clears `CdromId` before each load). Checked and fine: `discwatch:`
  counters are zeroed at game start (`cdrom.c:2133`), `image:` info is cleared at open (`cdriso.c:2231`). Not
  done: one negative run per chain (wrong disc, the expect must fail), timing of the other host tests
  (gte_ab, gte_fuzz, gpu_fill, card_io, python tests).

Next steps, in order: (1) make the cov build instrument the main objects, then report coverage per subsystem
with `cov_report.py index/merge/funcs` on `cov_probe1..3` runs (`wsx.sh chain NAME cov_probe1.txt --dol
.runs/dols/COV.dol --fast --secs 1500`; at most 30 games per file, each leaves a 1 MiB vram file on the SD
image); (2) `cov_pick.py` to choose the gate set, time it; (3) build `gate` (VSG3), measure the host cost, run
the sensitivity list; (4) `wsx.sh abcheck BASE_DOL NEW_DOL [CHAIN]` around abcmp.py and cov_gate.py, base
results cached per DOL sha; (5) release DOL before and after, byte-identical check (new code is behind
PERF_PROF_VSIG3 and PERF_PROF_COV only); (6) finish this document.

## 9. Coverage, measured (2026-11-22)

Cause of the empty index: the cov preset passed `-fsanitize-coverage=trace-pc` and `-fno-lto` correctly, but
the build never finished. Without LTO three things LTO had hidden break the compile or link, so the DOL
that `.runs/dols/COV.elf` came from was a stale relink (11,460 blocks: opengx and the `-fno-lto` rc_*
objects only). Fixes, all active only in `wsx.sh build debug cov` (the `light`, `debug` and release presets
are unchanged: the new variables are empty there):
1. `psxmem.c` `CAST_SetGQR`: its asm needs a constant register number, which exists only after LTO inlines
   it ("impossible constraint"). `always_inline` under `PERF_PROF_COV`.
2. Link: undefined `CDR__configure/test/about/setfilename` (dead stores in `cdrIsoInit`) and
   `glCopyTexSubImage2D` (unreachable call): weak stubs in `perf_prof.c` under `PERF_PROF_COV`.
3. Link order: libchdr needs zstd/lzma after it: `EXTRA_LIBS` in `Makefile_Wii`, set by the cov preset.
Also `-g1` (line tables for addr2line). Result: **70,242 blocks** (was 11,460) in 4,583 functions, all
sites inside the 4 MiB bitmap. Not instrumented: Lightrec, libogc, libchdr, Dolphin (only our sources
and OpenGX). First build about 6 min. `GCC -fsanitize-coverage` at the LTO link stage was tried: no effect.

Probe runs (Dolphin, `--fast`, COV2.dol): cov_probe1 30 games (10 min), cov_probe2 stopped at game 21
(texture-flip crashes the COV build at load, ISI at 0x2d2d2d2c; the same game alone on the `light` DOL is
fine, so it is specific to the cov build, cause not found; games 24 to 30 re-run as cov_probe2c),
cov_probe3 23 games. 80 games in all (the 3 texture-flip games are missing). Frogger MDS needed
`.mds`, not `.mdf` (fixed in make_cov_probe.py). Union, `cov_report.py merge`:

| subsystem | blocks hit / total | functions hit / total |
|---|---|---|
| cd-readers (cdriso, cdimg_util, ppf, iso9660) | 629 / 1418 (44%) | 76 / 123 |
| cdrom (cdrom.c, decode_xa) | 339 / 588 (58%) | 37 / 43 |
| disc-load (misc.c LoadCdrom ...) | 104 / 240 (43%) | 10 / 13 |
| spu (dfsound) | 695 / 1262 (55%) | 79 / 112 |
| gpu-opengx (GlesGpu, opengx) | 2959 / 5125 (58%) | 256 / 298 |
| gpu-soft (SoftGPU, gpulib) | 1582 / 9575 (17%) | 189 / 408 |
| mdec | 97 / 174 (56%) | 16 / 23 |
| gte | 2165 / 2616 (83%) | 54 / 55 |
| cpu-core (interpreter, bios, hw, counters, dma) | 1849 / 3513 (53%) | 291 / 416 |
| pads-sio | 603 / 4273 (14%) | 79 / 235 |
| memcard-state | 284 / 559 (51%) | 33 / 45 |
| disc-change (next_disc, m3u, DiscChangeFrame) | 20 / 571 (4%) | 7 / 49 |
| menu-ui | 2880 / 12449 (23%) | 380 / 971 |
| loader-fs (smb, dvd, fat, plugins) | 678 / 3341 (20%) | 101 / 270 |
| achievements | 82 / 4804 (2%) | 31 / 354 |
| diagnostics | 470 / 964 (49%) | 70 / 115 |
| vendor (rcheevos, stb, mii, STL) | 229 / 13999 (2%) | 68 / 874 |
| ppc-old-dynarec (linked, never run) | 212 / 4771 (4%) | 11 / 179 |
| TOTAL | 15877 / 70242 (22.6%) | 1788 / 4583 |
| OWN (without vendor and old dynarec) | 15436 / 51472 (30.0%) | 1709 / 3530 (48%) |

Reading: GTE, OpenGX, the CD-ROM controller, SPU and CD readers are reasonably covered. Soft GPU (17%),
pads and controllers (14%), disc change (4%), menu (23%), loader (20%) and achievements (2%) are not. The chain
runs never show the menu, so menu, disc change, loader and achievements need a menu-walk run on a cov
build (not done); a chain cannot gate those. Run-to-run stability of the block sets (same game twice, for
example Rayman in cov_probe1 game 7 and cov_probe3 game 23) was not compared yet.

Biggest functions never executed (blocks), per subsystem (`cov_report.py funcs IDX RUNS --sub NAME`):
- cd-readers: iso9660.c entry_from_index 44, cleanup_recursive 44, _ISO9660_getMountDescrFromPath 22
- cdrom: cdrLidSeekInterrupt 31, cdrAlignTimingHack 6, cdrRead2 5
- spu: registers.c FModOn 21, xa.c SkipCD 17, dfspu.c scan_for_irq 15, cube.c cube_feed and cube_callback 15
- gpu-soft: soft.c checkInterlace 337, prim.c CheckCoord4 226, soft.c NextRow_FT4 178, GetTextureTransColGX_Dither 153, GetTextureTransColGX 141
- gpu-opengx: gpuTexture.c LoadStretchWndTexturePage 157, gpuPrim.c DoLineCheck 62, CompressTextureSpace 52
- mdec: yuv2rgb15 12, chroma_upsample 7; gte: gteLWC2 6
- cpu-core: psxbios.c cdrom_sync 36, psxBios_rename 32, psxBios_PAD_dr_ 30, qsort_main 27
- pads-sio: PADReadGC.c HidFormatData 197, KernelHID.c ConfigGetValue 183, psx_analog.h psx_analog 179, PlugPAD.c getPointer 118
- memcard-state: statetool.cpp achdump_vblank 39, achdump_now 29, misc.c calcCrc 5
- disc-change: next_disc.c nd_key 67, m3u.c parse 46, DiscChangeFrame update 27
- menu-ui: PlayersFrame.cpp 162, 145 and 96, MenuContext::isRunning 116, UsbPadTestFrame::updateFrame 97

Gate set: `cov_pick.py ... --min-gain 20 --out scripts/chains/ref_gate2.txt` (cost = vblanks + 300 per game)
chose 30 of 80 games, 28,900 vblanks incl. overhead = 482 s guest, holding 15,693 of the 15,877 measured
blocks (98.8%): Frogger PBP, clipping (Soft Timed), Spyro Core=1, rectangles, bandwidth, test-all (both
cores), the padtest statecheck, Rayman, MediEvil CHD, the other disc formats, mask-bit, clut-cache and more.
Its solo `--fast` run time on the cov DOL is 12 min 10 s (section 10); a higher `--min-gain` shortens it. The
coverage numbers in the table above are the 80-game probe union; the reference the gate uses is the gate chain's
OWN cov run (section 10: 15,649 blocks, 22.3 percent, OWN 29.5 percent), which differs from the pick of the probes by
89 blocks. Tools: `cov_merge_runs.py` joins runs for `cov_pick.py`; `cov_report.py files|fn|cmpcov`
list blocks per file and per function and compare two references.

## 10. Final measurements (2026-11-22, all in WT/.runs, Dolphin `--fast`, same PC)

| What | Result | Source |
|---|---|---|
| ref_gate2 solo, `light` DOL (A_light) | 30 of 30 games, VERDICT OK, wall 4 min 51 s (01:37:41 to 01:42:32), guest time 498 s (sum of the table column), so `--fast` is 1.7x here. Under the 12 min limit: `--min-gain 20` stays the default | `.runs/gate2.t0/.t1/.out`, run now `.runs/abc_2627bcba9a29be0c_ref_gate2` |
| ref_gate2 solo, cov DOL (COV2.dol), `--fast --secs 2400`, nothing else running | 30 of 30 games finished, VERDICT OK, `abcmp.py --complete --cov`: complete 30 games. Wall 12 min 10 s (03:33:26 to 03:45:36). No game crashed the cov build (the three texture-flip games are not in ref_gate2). Game 4 (padtest statecheck) ends at `vblank=240` in its end state in the cov run and in the `light` run alike (a state load restarts that counter); completeness of a cov run therefore counts vblanks from `vtl_NN.bin`, which has 299 for it | `.runs/covref`, `.runs/covref.t0/.t1`, `.runs/covref_summary.txt` |
| Coverage of the gate chain's own run (the reference) | 15,649 blocks of 70,242 (22.3 percent; OWN without vendor and old dynarec 15,208 of 51,472 = 29.5 percent), 1,775 of 4,583 functions. Per subsystem: gte 82.8, gpu-opengx 57.4, cdrom 57.7, spu 54.6, cpu-core 50.3, memcard-state 50.6, cd-readers 44.3, mdec 52.9, menu-ui 23.0, loader-fs 20.3, gpu-soft 15.9, pads-sio 13.9, disc-change 3.5, achievements 1.7 percent | `.runs/covref_summary.txt` (`cov_report.py merge`) |
| What the probe runs over-credited (`cov_report.py cmpcov`) | The earlier reference (pick of 30 games from the 80 probe runs, 15,693 blocks): 89 blocks credited only by the probes (diagnostics 24: `perf_report` 18, `perf_pad_flush`; menu-ui 23: `ConfigureInputFrame` 13+5+4; cpu-core 20: `psxBios__card_write` 8, `hleExcPadCard1` 5, `psxBranchTest` 3; gpu-soft 15: `acc_span_k` 9; pads-sio 5) and 45 blocks only in the chain's own run (gpu-opengx 21: `BlkFillArea`, `efb_publish`, `OverlaySaveEfb`; spu 7: `xa_zz_init`; menu-ui 9; gpu-soft 7). Against the whole 80-game probe union (15,877 blocks): 246 only in the probes (cpu-core 82, gpu-soft 64, diagnostics 25, gpu-opengx 23, menu-ui 23, pads-sio 11), 18 only in the chain run. So 0.6 percent of the old pick's credit (1.5 percent of the whole probe union) was not earned by the gate chain, in code that needs input or paths the chain never takes (memory card BIOS calls, controller configuration, soft GPU spans) | `cov_report.py cmpcov` of `.runs/abcache/cov_ref_gate2.json` and of the probe union (`.runs/covall`) against the reference in `C:/wiistation-lib/cov/25fa50c02033_ref_gate2_33d20fa432387963/cov.json` |
| `wsx.sh covbase` end to end at 403b36c9 (clean tree, cov build in WT, chain run, complete check, index, dump) | exit 0 after 10 min 34 s (04:03:47 to 04:14:21, build 2 min, chain about 8 min; the PC was otherwise idle), `complete: 30 games (cov)`, 70,242 blocks indexed, reference written to `C:/wiistation-lib/cov/403b36c94164_ref_gate2_33d20fa432387963/` (rev, DOL hash `3ffd99b6f644f9f2`, run name in `cov.json`). Its 15,649 covered blocks are identical to the reference made from COV2.dol (0 only in either): a second, independent build and run of the gate chain gives the same coverage bit for bit | `.runs/covbase.out`, `.runs/covbase_403b36c94164_ref_gate2_33d20fa432387963`, `.runs/covbase.t0/.t1` |
| Wiring test of the whole `abcheck` on `ref_gate2.txt` (A_light against itself, so SAME by construction; a throw-away commit with a one-line rewrite in `setIrq` as `ABC_NEW_REV`, base 25fa50c0) | `SAME 30 games`, `source binding: reference measured on the base revision`, `COVERAGE: every changed line with code ran`, `RESULT: PROVEN`, exit 0. Same DOLs without revs: `RESULT: SAME, NOT PROVEN (coverage not judged: ...)` exit 5; base = a commit that changed `cdrom.c`: `COVERAGE: not judged (the reference was measured on revision 25fa50c02033 but the base is ...)`, exit 5; HEAD against HEAD: NOT PROVEN, exit 5. This run also made the base of the new cache key (A_light, 4 min 51 s solo) | `.runs/wiring1.out`, `.runs/wiring_commit.txt` |
| ref_gate2 solo, `gate` DOL (VSG3) | wall 6 min 55 s (415 s): VSG3 costs 1.43x over `light` | `.runs/g3.t0/.t1`, `.runs/gate2g` |
| gate DOL vs light DOL on all 30 games | abcmp: SAME on every common field and end state: the test hooks do not change the guest | `abcmp.py abc_2627.. gate2g` |
| Coverage stability, same chain run twice (`cov_stab.txt` on COV2, 3 games) | the three `cov_NN.bin` files are byte-identical (7770 / 4228 / 6033 blocks): 100 percent | `.runs/covstab`, `.runs/covstab2` |
| Rayman in another place of another chain (cov1 game 7 vs covstab game 3, same line, other game before) | overlap (Jaccard) 96.6 percent: 93 blocks only in one, 116 only in the other, all in GPU texture-store and fill code (`BlkFillArea`, `CleanupTextureStore`, `glDeleteTextures`, soft `acc_ecmd`): state carried from the previous game | `.runs/cov1/cov_07.bin`, `.runs/covstab/cov_03.bin` |
| Same game as the FIRST game of a chain (covstab game 1) | 66.8 percent overlap with game 3: the first game of a boot also runs menu layout, perf report and loader start-up code (about 2200 extra blocks, mostly `menu-ui`) | same |
| Rayman cov1 g7 vs cov3 g23 | 70.2 percent, but game 23 boots through the BIOS (`BootThruBios=1`): a different input, not a stability test | `.runs/cov1`, `.runs/cov3` |
| A3 twice: `sens.txt` (Spyro Soft Timed, rectangles Soft Fast, Medievil CHD) on the gate DOL, run twice while a build and a coverage Dolphin were running | bit-identical: all 11 VSG3 fields on 598 / 299 / 599 vblanks and end states | `.runs/sA1`, `.runs/sA2` |
| Neutral change (a dead `volatile` counter in `accFill`) | SAME 3 games | `abcheck G_A G_neutral sens.txt`, patch `.runs/B4_neutral.diff` |
| SPU change (one sample of `mix_chan` left volume +1, the 20,000th mixed) | DIFFER, game 1 Spyro, vblank 536, `spu` and `out` hash, end state `spu_hash` and `out_hash` differ too | `.runs/B4_spu.diff`, `.runs/abcache/32971bea867a64a4_3a80b63140d029bd_sens.txt` |
| GPU change 1 (one pixel bit at the origin of the 4th soft block fill) | SAME: the game's own next draw covers that pixel before the vblank hash. A visible-then-overwritten pixel is not a difference in state at a vblank | `.runs/B4_gpu.diff`, `.runs/abc_49ae87231c3687f7_sens` |
| GPU change 2 (one bit of the last VRAM pixel at the 4th fill), clean single-change rerun | `abcheck G_A.dol G_gpu2b.dol sens.txt`: `DIFFER first at game 1 (Spyro the Dragon) vblank 511: vram hash (GPU/VRAM)`, `RESULT: DIFFER`, exit 1; game 1 end state the same (the bit was overwritten later), which is why a per-vblank record is needed. The first test DOL (G_gpu2, 6,283,328 bytes) had accidentally linked the RA HTTPS stack from a stale copy in the build mirror, so it was not a single-change test; G_gpu2b was built in `ws-test-method-b` at 25fa50c0 with no `ra_https` copy (checked in the worktree and in the mirror), preset `gate`, patch applied for the build only and reverted (worktree clean afterwards). Size 5,076,192 bytes against G_A.dol 5,076,128: +64 bytes, the patch's own code (same as the other GPU change, G_gpu.dol 5,076,192). New run 78 s; the base run was the cached complete G_A run. Same place and hash as the first test | `.runs/B4_gpu2.diff`, `.runs/dols/G_gpu2b.dol`, `.runs/sens2b.out`, `.runs/abcache/32971bea867a64a4_cbb97c324cad4fc5_sens_730e663343e580b6.txt`, run `.runs/abc_cbb97c324cad4fc5_sens_730e663343e580b6` |
| `abcheck` end to end | `sens.txt` on a gate DOL about 84 s per DOL; tool checked on neutral (SAME), SPU and GPU (DIFFER) and on the cached-base path with `cov_gate` | `.runs/abcache/*.txt` |
| Release byte identity, `release` at 25fa50c0 vs 196a21f5 (build worktree `ws-test-method-b`, same path, real HTTPS stack copied from the main repo) | the DOLs have equal size (6,113,216) and differ in exactly 4 bytes (file offset 4,854,332): the `__TIME__` compile-time string ("02:34:12" vs "02:27:39"). No code or data differs in the DOL: the test hooks do not change release. The ELFs are NOT identical: R_new.elf is 4 bytes larger (20,823,500 vs 20,823,496) and the first difference is at byte 36 (the ELF header's section-table offset); everything after it is shifted, so `cmp -l` of the ELFs is meaningless. Compare the DOLs | `.runs/dols/R_new.dol`, `R_old.dol` (`cmp -l`), `.runs/bgate/status` |
| Light (debug) byte identity, `debug light` at b4190c27 vs 196a21f5 (build worktree `ws-test-method-b`, detached, no RA HTTPS copy, same mirror, built one after the other) | DOLs equal size (5,075,872), `cmp -l` shows 6 differing bytes, all inside two `__TIME__` strings of the build (at 4,009,136 and 4,050,880; a third copy at 4,007,980 is equal because that file was not recompiled for the second build): only the compile-time clock changes. `__DATE__` is the same day. No code or data differs: the test hooks (VSG3, coverage, stubs, `always_inline` under `PERF_PROF_COV`) do not change the `light` build | `.runs/dols/L_new.dol`, `L_old.dol`, `.runs/blight/status`, `.runs/build_light.sh` |
| 2 chains at once (ref_gate2 x2, `light` DOL) | both runs bit-identical to the solo run and to each other (30 of 30 games). Wall 12 min 54 s for both, against 9 min 42 s for two solo runs (2 x 4 min 51 s): parallel is 33 percent SLOWER in total. Do not run chains in parallel | `.runs/par1`, `.runs/par2`, `.runs/par.t0/.t1` |

Notes:
- The first solo timing was spoiled by starting a second chain beside it; it was stopped (by PID) and redone alone.
- A gate or cov build takes 3 min with the PC idle and about 20 min while two Dolphins run: do not build during a chain.
- `cov_gate.py` had a crash on added files (`KeyError`, fixed in this commit) and works on the 20-file test-method diff.
- The coverage reference of `ref_gate2.txt` is the chain's own cov run (not a pick of probe runs): `.runs/covref` on COV2.dol, stored durably in
  `C:/wiistation-lib/cov/25fa50c02033_ref_gate2_33d20fa432387963/` (`cov.json` 15,649 blocks, `idx.json`, `bins/` = the 30 `cov_NN.bin` and `chain.txt`). It was made with
  `python scripts/cov_report.py dump .runs/dols/COV2.idx.json .runs/covref --out <folder>/cov.json --rev 25fa50c0 --repo . --chain-name ref_gate2 --key <key>`
  (`dump` now requires `--rev`, writes the index next to the json and names it relative). Provenance caveat for this one file: COV2.dol was built in
  `ws-test-method-b` from 5d99e050 plus copies of the five files that the commit 25fa50c0 then contained (their modification times, 00:40 to 00:43, are before the
  DOL, 00:46), and no code file differs between 25fa50c0 and HEAD. Check done afterwards: `wsx.sh covbase` rebuilt the cov DOL at 403b36c9 in WT
  (`.runs/dols/COV_403b36c94164.dol`): the same size as COV2.dol (5,343,392) and 99 bytes differ, all of them in `__TIME__` strings and in the build-mirror path
  hash (`wiistation-build-78f995fe66` for ws-test-method-b against `3a2f053a62` for WT); no code or data differs, so COV2.dol is that source. Every later reference
  comes from `wsx.sh covbase`, which builds at a clean HEAD and records its own revision and DOL hash. The older `.runs/abcache/cov_ref_gate2.json` (pick of
  probe runs, no revision) is superseded; `cov_gate.py` refuses a file without a revision.
- `texture-flip` is not in `ref_gate2.txt`, and none of its 30 games crashed the cov build. The three texture-flip games still crash COV2.dol at load; they are not in the
  reference and not in the gate (section 11).
- Gate decision rule from the stability data: coverage from the actual gate chain is exact (same chain, same DOL gives identical bits), but a game's
  coverage from a probe run elsewhere varies by about 3 to 4 percent of blocks (GPU cache state) and the first game of a chain adds start-up code. So use the
  chain's own coverage, never count a block as covered only because some probe run hit it once, and treat GPU texture-cache and fill code as "partly proven".

## 11. Known limits

- Menu, loader (SMB, DVD, FAT), achievements, disc change and pads/controllers are 0 to 23 percent covered by the chain and cannot be gated by it. The chain DOES show
  menu code between games (game switches, the loading bar, message boxes, the file browser), so before audit 9 those blocks counted as covered. Since audit 9 coverage counts
  only inside the window (next bullet). They need a menu walk (`wsx.sh menu`) on a cov build (not done), host tests, or the Wii.
- Coverage window (audit 9). A cov build records block hits only while `go()` (`src/wii/GamecubeMain.cpp`) runs its `psxCpu->Execute()` loop: `perf_cov_window(1)` before the
  `do { psxCpu->Execute(); ... } while (statetool_service());` loop, `perf_cov_window(0)` after it. Everything outside is NOT EXERCISED, whatever ran: the boot and loader code (`loadISO`,
  `SysInit`/`psxInit`/`LoadPlugins`/`OpenPlugins`, `SysReset`/`psxReset`, the CD image open, the BIOS load, the `go()` prelude), `enterGame`/`switchToTVMode`, the file browser,
  `MessageBox`, the `Logo` loading bar, `players.c`, the screenshot sync, and `gameEndReport`/`perf_vtl_flush`/`chainNext`. A changed line there is a false NOT PROVEN (accepted: the
  record starts in the window, so code before it is not in the record anyway). The bit map is not cleared when the window opens (`go()` is entered again after a disc-change prompt);
  `cov_flush` clears it at the end of each game. Cov files carry the magic `COV2` (a `COV1` file is refused: "not windowed"), `cov.json` has `version` 3 and `window` `go`, and the
  stores made with it are named `<rev12>_cw_<chain>_<key>` (`_cw_` = windowed). An old store (no `_cw_`) is never bound: `find_cov` skips it as "not windowed" and the on-demand
  maker makes a new one next to it; old stores stay on disk as evidence.
- `texture-flip.exe` (3 plugin variants) crashes the cov build at load (ISI at 0x2d2d2d2c); the same game on the `light` DOL is fine. Cause not found (suspects:
  stack use of non-LTO frames, the `-g1`/`trace-pc` build). Those three games are not in the coverage reference and not in the gate (`ref_gate2` has none of them, so the
  cov run of the gate chain is complete). Code only they run is NOT PROVEN by any `abcheck`.
- Reference binding is exact (`bind()` and `find_cov()` in `cov_gate.py`, fifth audit, section 15): a store counts only when the revision inside its `cov.json` is the commit it
  stands for (`ABC_BASE_REV` for the old side, `ABC_NEW_REV` for the new side). There is no ancestor rule, no ranking and no "docs differ only" exception: every commit that is
  used as BASE or NEW needs its own store (about 19 min, once; `ABC_BASE_COV=1`, `ABC_NEW_COV=1` or `covbase` make it). The older reference stores in `C:/wiistation-lib/cov/` (every one
  made before the run inputs went into the chain key) are never found again; they are kept as evidence only. A reference is only as good as the DOL recorded in it; `covbase`
  records the DOL's hash, the one made by hand from COV2.dol has the caveat in section 10.
- Host timing (what a measured reference proves and what it does not). The cov chain run is about 2 to 3 times slower than a gate chain run (15 min against 5.5 to 7.5 min), and some
  of our code reads the wall clock: the frame limiter in `src/wii/framecap_wait.c` (lines 62 to 67: the `now > target` check on `gettime()`) and the frame-skip decision in
  `src/plugins/gpu/gles/gpuPlugin.c` `FrameSkipGx` (lines 504 and 505, `FrameSkipBehind()`). Such code can run differently in a slow cov run than in a gate run.
  What `--refcheck` gives: the cov run's per-vblank guest record (RAM, cycle, pc, CD, JIT, VRAM, SPU, output) equals the gate run's in every vblank of all 30 games, and the run
  settings are equal byte for byte (the chain runs `--fast` with `SoundRateControl=0 SoundTempo=0`). That proves the guest took the same path. It does NOT prove that host-only
  lines ran the same way: the record shows only the guest, and the union of hit blocks hides the difference. Seen (sixth audit): two cov runs of the same code differed in the block
  `slot_give` of `src/wii/hb_probe.c` (games 6 and 7), because it depends on host timing. So code that depends on the host clock or exists only for the host is NOT PROVEN when a
  line of it changes, whatever the coverage says: "host-side code: the record cannot see its effect". The list is `HOST_SIDE` in `scripts/cov_gate.py` (files, folders, and
  functions where only part of a file is host-side; it is checked against the tree by `cov_gate_selftest.py`): the profiler (`perf_prof.c/.h`), the HBC agent and its probe
  (`hb_probe.c`, `deps/hbc_agent/`), `lab_net.c`, `DEBUG.c`, `profile.c`, `boot_guard.c`, the frame limiter and skip code (`framecap_wait.c`, `src/plugins/gpu/soft/oldGpuFps.c`,
  `PeopsSoftGPU/fps.c`, `FrameSkipGx`, the clocks and fps meter in `src/plugins/gpu/soft/drawGX.c`), and a few single functions that decide from the wall clock (`cdrNetDefer`,
  `HIDUpdateRegisters`, `timeGetTime_spu`, `achievements_official_wait`, `system_ms`, `now_ms`, `us_since`). To keep it current, search the sources for a clock read
  (`gettime(`, `SYS_Time`, `gettimeofday`, `timeGetTime`) and for new host-only files when you add one; a clock read that feeds guest state is in the record and does not belong
  there. A miss gives a false PROVEN, a needless member only a false NOT PROVEN. Check such a change with the Wii run (section 5).
- A changed header line (first header line to opening brace, either side) of a KEPT function is NOT PROVEN (`signature change affects callers`): the callers' code changes
  without an edit. "Kept" means the name exists on both sides and no same-name definition on the other side has this header (comments stripped, white space normalized), so a
  moved function (headers equal) is not a signature change. A function that exists on one side only (an extracted helper, an inlined function) is judged as plain code: its lines
  by the coverage of the side they are on, its callers as changed lines. A one-line function is all header. Headers the scanner cannot read are NOT PROVEN whenever a header
  line changes: a trailing return type, a macro after the parameters, a `try` block, a constructor's initializer list, K&R parameter declarations (listed as the name `?`).
  Not recognized at all, so judged as plain lines: a definition with no parameter list (a macro that expands to one, `DEFINE_OP(add)` is read as a function named
  `DEFINE_OP`) and lambdas. Operator names, a function that returns a function pointer, and `noexcept(..)`, `throw(..)` or `__attribute__` after the parameters are read.
  Over the repo (a scan of the 443 tracked C/C++ files outside `deps/`, 4,908 definitions) 24 are `?`, all constructors with initializer lists; a `{` that sits in an initializer
  or in a macro call's parentheses is not a function. A `(` left unbalanced by an `#if`/`#else` pair is forgotten after the next top-level `}`.
- What the gate treats as DOL-affecting beyond the C/C++/assembly sources (`affects_dol()`, fifth audit): `.gitattributes` and `.gitmodules` always; documentation (`*.md`,
  `Docs/`) and `LICENSE`, `.gitignore` and the like never; a file under `scripts/`, `tests/`, `host_tests/`, `tools/`, `baselines/`, `.claude/`, `.agents/`, `.runs/`,
  `.profiles/`, `profiles/` or `release/sd/wiistation/` only when a build input names it. The search (`referenced()`) looks, at BASE and at NEW, in Makefiles, `.mk`, assembly,
  linker scripts, C/C++ sources and headers (`deps/` included, the host folders not) and the build scripts for the file's name (so an `.incbin` or `bin2o` input that no `.d`
  file lists is found; a mention in a comment counts, which only makes more files count), and in Makefile and build-script lines before any `#` for the name of each folder above
  it plus `/`: one line naming `scripts/` makes every file under `scripts/` count. The search cannot find a name built at run time (`$(NAME)_blob.bin`); a failed search counts as
  referenced.
- The `uninst` list of `build_deps` (files that uninstrumented objects depend on, so a change there can alter code the index does not see): outside `deps/` every such file; under
  `deps/` only the headers that an instrumented object includes too (`deps/lightrec/lightrec.h`, `deps/lightrec/tlsf/tlsf.h`), since the rest is the uninstrumented code's own
  source. An existing `cov.json` made before this rule needs `cov_report.py adddeps COV.json BUNDLE` to learn it.
- Real-time behavior, rate-controlled audio, whether a picture is right (the A/B only sees that it changed, section 15), speed and anything hardware-only stay with the
  Wii queue and `Docs/testing/TEST_REGIMEN.md`.
- Code the 30 games never run is not proven by SAME (the COVERAGE line says which), on the old side (BASE's coverage) and on the new side (`ABC_NEW_COV=1`). A change meant to alter
  timing differs by design.
- A coverage reference costs about 19 min per commit (cov build 2 to 3 min, chain 15 min with VSG3 on, index and dump 10 s; 30 min when the CPU is shared; section 15) on top of the gate run, for BASE (once) and for each NEW; it needs a committed NEW (not `WORKTREE`), and measures only the chain's games. Without `ABC_NEW_COV=1` every change that
  adds or rewrites code is NOT PROVEN, however identical the A/B. The dependency set (`build_deps`) comes from one build configuration (debug cov, no `RA_HTTPS`); the any-source-anywhere
  rule covers the rest, and makes some harmless changes (a host-test-only `.c`) NOT PROVEN.
- Per-vblank VRAM hash only sees what the plugin keeps in `psxVuw`; a pixel drawn and covered inside one frame is invisible (GPU change 1). OpenGX draws into the EFB, not into
  `psxVuw`: its drawing is seen only through the picture hash (next item).
- The picture record (VSG5 `frm_NN.bin`, seventh audit, section 15) holds, for every present of a game in order, the hash of the finished XFB (every pixel, YUYV, XFB size mixed in),
  a hash of the display configuration (all `GXRModeObj` fields of the menu, game and TV modes, XFB size, deflicker and copy taps, gamma and trap-filter state), the vblank it was
  issued at and its kind. Gate and cov builds wait for each copy before the next present. The older VSG4 text below, "one sample per emulated vblank", is history. What it still cannot see:
  - It is Dolphin's picture, not a Wii's: Dolphin's EFB copy to RAM comes from the host GPU's drawing, so a hash is only comparable on the same Dolphin install, graphics backend
    and driver (none of them is in the abcheck cache key, so `ABC_RERUN_BASE=1` after changing one), and says nothing about what real GX would draw (blend rounding, TEV precision,
    texture cache): hardware picture bugs stay with the Wii run (section 5).
  - It sees a CHANGE of the picture, not a wrong one: a bug that both BASE and NEW have is invisible, and a change that only moves a pixel by less than one YUV step may not move a byte.
  - It is the list of frames the emulator PRESENTED, each hashed once its copy finished, not a sample of what the TV shows at each vblank (VSG4 did that; Dolphin's lazy XFB copy
    and the host-timed retrace rotation made it differ between two runs of one build, section 15, live4). A frame drawn and never presented is not in it. When a present
    happens relative to the vblanks is recorded as its issue vblank (`vbl`), and `frm` in each vblank record counts presents issued so far.
  - Gate builds present synchronously. The in-flight SKIP and `gx_vout_busy` of the asynchronous path real builds use never run in a gate build. The copy-done IRQ rotation DOES run in gate builds
    (`gc_vout_copydone` / `gx_vout_copydone` are called by the draw-done interrupt; the synchronous present only waits for them), but it is not in the record (the hash is of the
    buffer contents, not of which XFB is NEXT or BACK), so a change that only touches it is not seen; since audit 9 both are in `AFTER_RECORD`. `AFTER_RECORD` lists the functions after the record by name (NOT PROVEN, "runs after the record"): `gc_vout_copydone` and `gx_vout_copydone` (XFB rotation, `new_frame`, `gc_present_pending`), `gc_vout_vsync` (the pre-retrace swap and
    `VIDEO_SetNextFramebuffer`), `gc_vout_open` and `gx_vout_open` (they register that callback: without it the TV freezes in release and the record stays identical),
    `gx_vout_mode_changed` (its copies are recorded as kind 2, its scanout call is not), `gc_vout_disabled`, `gx_vout_wait_idle`, `gx_vout_busy`, `switchToTVMode` and
    `menu::Graphics::Graphics` in `GraphicsGX.cpp` (`VIDEO_Configure`; the scanner cannot name a constructor with an initializer list, so the entry is `?`, which also covers file-scope
    lines of that file), `src/wii/vi_encoder.c` (I2C writes; the record has only the requested gamma and trap state), the audio device side in `src/plugins/dfsound/sdl.c` (`SOUND_FillAudio`,
    `InitSDL`, `DestroySDL`, `sdl_init`, `sdl_finish`) and `src/plugins/dfsound/cube.c` (`cube_callback`, `cube_init`, `cube_finish`, `pauseAudio`, `resumeAudio`), and the menu
    (`src/ui/menu/`, `src/ui/libgui/Gui.cpp`, `GraphicsGX.cpp` `swapBuffers`). Each is checked against the tree by `cov_gate_selftest.py` (the exists-in-tree test).
  - Present in flight (audit 8). Code whose behavior depends on whether a present is still on its way is fixed in gate builds (the present is synchronous), yet a coverage run shows it
    as exercised. `cov_gate.py` therefore judges by TEXT, per function since audit 9 (per line before: a changed line next to the flagged line escaped): any changed line in a function whose body, on
    either side (old or new text), mentions `gx_vout_busy`, `gx_vout_wait_idle`, `gx_present_inflight`, `gc_present_pending`, `new_frame`, `presentSubmitted`, `needFlipEGL`,
    `lastPresentVbl` or `pres_skipped` (comments removed), or uses the return value of `gx_vout_render`, is NOT PROVEN. A bare statement `gx_vout_render(x);` does not count, but a
    bare statement whose previous code line ends in `=`, `(`, `return`, `&&`, `||`, `?` or `:` does (the split `int r =` / `gx_vout_render(x);`). Lines at file scope (`?`) keep the per-line rule. Examples: `src/plugins/gpu/gles/gpuPlugin.c` `if (presentSubmitted && canClearFrameBuf)` and `... && !gx_vout_busy()`.
    The rule is by name, so a new variable that carries the same state under another name is a miss: add it to `INFLIGHT_RE`. It is over-conservative (every `needFlipEGL = TRUE` in
    `gpuPrim.c` counts).
  - What `drv` covers (audit 8). The audio driver's stored frames in order, and where they went: `sdl_feed` mixes the write index into the hash before each frame and the published
    `iWritePos` once per feed; `cube_feed` mixes `filled % CUBE_BUFFERS` and `fill_used` before each chunk and the published `filled` once per feed. So a ring-index bug changes `drv` (before,
    the frames were read back at the writer's own index, so it did not). The reader side (what the device takes) stays out of it. The TV mode libogc applied (`VIDEO_GetCurrentTvMode`) is in `cfg`.
  - Lossless feed and pinned ratio in gate and cov builds (audit 10, `PERF_PROF_VSIG3`). Before, `sdl_feed` / `cube_feed` dropped the rest of a feed when the ring was full. Whether it
    was full depended on how fast the Wii's audio DMA drained the ring in emulated Wii time: a gate build (fast) dropped frames in five games (5, 8, 12, 15, 16, deterministic for one DOL), the
    slower cov build never did, so `drv` differed (live8: the BASE reference refused at game 5 vblank 95) and any Wii-side speed change would have differed on `drv` too. Now the feeding
    (emulation) thread calls `perf_feed_stall`: it sleeps (`usleep(500)`) and tests the ring again until the consumer has freed room. The consumer is the SDL audio thread (it runs
    `SOUND_FillAudio`, woken by the AI DMA interrupt; the feeder holds no lock, and a sleeping thread lets lower priority threads and interrupts run, which `LWP_YieldThread` would not), or the AESND
    callback (an interrupt). The ring (12,000 frames) is far larger than one feed (at most 576 frames), so published frames are always there for the consumer to take. Bound: after 3 s of Wii time it logs
    `audio: feed timeout at vblank V` to `perf.log`, writes a marker record into the frame file (kind 3, hash 0xBAD0F00D) and drops as before; `abcmp.py` then refuses PROVEN ("driver output not in the
    record: N audio feed timeout(s) ..."), and a refcheck refuses the reference the same way. (Superseded by "Audit 10 fixes" below: `ratectl_update` is not built in these builds, and the rate path, the voice-frequency write and the `SoundTempo` pull-back are compiled out. The old text was: `ratectl_update` returns 0 ppm in these builds (the occupancy it reads is host speed and `out` hashes the
    converter's output; the chains already ran with `SoundRateControl=0`), and the `SoundTempo` pull-back never acts.) Light and release builds are unchanged. Code that only acts on a full ring or the queue
    depth is never seen by the record: it is listed as bypassed (How-to). A `first drop` line cannot appear in a gate or cov run any more (the drop path now only follows a timeout).
  - Frame cap: the frame file holds at most 65,536 presents a game. `abcmp.py` refuses (NOT PROVEN, "issued more frames than the frame file holds") when the largest `frm` counter of a
    game's vsig exceeds the number of frames in its frame file, and treats a frame file shorter than its header says as missing (INCOMPLETE). Frames issued after the last vblank record
    and past the cap are not seen by this check.
  - The FPS overlay's digits hold host speed: runs need `--set FPS=0` (the tools refuse a run with the last `FPS` line not 0). The pad note and achievement toasts depend only on
    emulated vblanks and are in the record. Nothing after the XFB: the video interface's scaling, filtering, interlacing, TV mode and the real display are not in it; a TV mode
    change (kind 2, `gx_vout_mode_changed`) has no chain game, so it was never exercised live. Menus and any CPU-written screen are not in a chain either.
  - The audio side: `drv` hashes the bytes `sdl_feed` / `cube_feed` actually stored in the output ring (frames the ring dropped are not hashed). What the host audio device does
    with them is not in the record.
  - It is not the PS1 VRAM: a Soft plugin's picture is also in `vram`; an OpenGX picture is only in `xfb`.
  - Without `XFB_RAM=1` the guest hashes a constant. The tools refuse that: PROVEN needs `XFBToTextureEnable=False` in both runs' `dolphin-options.txt` and an `xfb` field that changes.
- Coverage instruments only our sources and OpenGX (not Lightrec, libogc, libchdr, Dolphin) and counts basic blocks, not values or branches taken.
- `abcheck` needs BASE and NEW built with the same preset and chain-compatible code; mixing `light` and `gate`, or two `light` builds, can never give PROVEN (no VRAM/SPU/output
  hash per vblank): the last line is `RESULT: SAME, NOT PROVEN (<why>)`.
- `ABC_BASE_REV` and `ABC_NEW_REV` are taken on trust: nothing checks that the BASE DOL was really built from `ABC_BASE_REV`, or the NEW DOL from `ABC_NEW_REV`. Give the commits the
  DOLs came from. The one thing that is checked: NEW byte-identical to BASE while the revs differ in code is NOT PROVEN (NEW was not rebuilt). A NEW DOL built from other source than
  `ABC_NEW_REV` (a stale DOL with different bytes) is not caught.
- Soft spots of the line-to-blocks rule (what PROVEN does and does not mean):
  - A block is the address range between two coverage sites. The compiler can duplicate or merge code (RTL block duplication, tail merging) so one range may hold several real
    basic blocks; a line in such a range counts as run when the range's site ran, even if the duplicated copy it sits in did not.
  - Every inlined or duplicated copy of a changed line must have run. The index maps a line to all blocks carrying it; one copy that never ran gives `PARTLY` (NOT PROVEN). Example at
    403b36c9: `setIrq` (cdrom.c line 424) is carried by 6 blocks, 3 never ran.
  - Finding E (third audit), "every inlined copy must have run" is about the INDEX, not about the DOL you compare. The
    coverage index comes from the `cov` build (`-fno-lto`, `-g1`, instrumented); the gate DOLs are LTO builds, where
    the compiler inlines differently. Block execution is a source-level property: if a block of a line ran in the
    cov build, the same source statement ran in the LTO gate DOL (same inputs, same chain, deterministic). Inlining
    only changes how many copies of a line the index sees, hence which `PARTLY` cases appear; it cannot make a line
    that ran look unrun, and a copy that exists only in the LTO build runs exactly when its source statement runs.
    What this does NOT cover is a compiler-introduced difference of semantics (undefined behavior, a different
    optimization result): the per-vblank hash of the gate A/B is what catches that, on the code the chain runs.
  - `ABC_NEW_COV=1` makes the new side exact in source (the cov DOL is built from exactly `ABC_NEW_REV`, checked by revision
    equality), but the gate NEW DOL is still taken on trust to be built from that revision (see above).
  - Which lines changed comes from a diff of the two files with the comments stripped and white space normalized (`code_view()`, `view_hunks()`), not from git's diff of the raw text:
    the scanner handles `//` and `/* */`, strings and character literals, and a backslash continuation. A comment edit, a trailing comment and a re-indent are no change (exit 4); a
    line that a moved comment delimiter turns into code, or code into comment, is in a hunk on its side even though its text is the same. `#if 0` blocks and assembly comments
    count as code, so editing them is NOT PROVEN, never wrongly proven (conservative).
  - A code line with no instructions is NOT PROVEN (it can change data or code elsewhere); a comment turned into code counts as added code.
- Release DOLs carry `__TIME__`: compare the DOLs (not the ELFs) with `cmp -l` (4 differing bytes is identical).
- The abcheck cache key covers the DOL, the chain file, its input scripts, `dolphin_run.sh`, `profile.sh`, `scripts/runfiles/` and `profiles/template/`; it does not cover the game files in the
  library, `wsx.sh` (what it writes into a run is compared instead, `--refcheck`) or the Dolphin install: `ABC_RERUN_BASE=1` after changing those.
- The `#expect` lines of the chains have never had a negative run (a wrong disc or a changed expectation, where the expect must fail): `run_verdict.py`'s check is untested against
  a chain that should fail. A passing `#expect` is not yet evidence. (The stale `CdromId` hole was closed in 40b76050, section 8.) Every chain with an `#expect` line needs one such run.

## 12. Second audit (2026-11-22): what changed and the live results

An audit of the first version of `abcheck`/`cov_gate.py` found eleven ways to get `RESULT: PROVEN` (or a pass-like exit) without a proof: a changed line in the middle of
a block that never ran counted as covered (only the block's first line was looked up); a code line with no instructions counted as nothing; Makefiles, assembly and other
non-`.c` files were ignored; untracked files were invisible; two `light` builds could be called PROVEN; the same DOL twice with different revs looked like a proof; a tool
crash exited 1 (the code of DIFFER); and more. Fixes (all in `try/test-method`):

- `cov_report.py` index version 3: `scan_elf()` maps every source line to all blocks that carry it (`"lines"`). Both durable references were re-indexed from the kept ELFs
  (`.runs/dols/COV_403b36c94164.elf`, `COV2.elf`; the block addresses and hit sets are unchanged, only `idx.json` is new).
- `cov_gate.py`: per-line rule (every carrying block ran), no-instruction code lines NOT PROVEN, files outside the method NOT PROVEN (`affects_dol()`), untracked files,
  header/assembly/build files between the reference's revision and BASE refuse the judgment, `--affecting`, `--untracked`.
- `abcmp.py`: `--preset`, tool errors exit 2 (`NO COMPARISON (tool error: ...)`), a truncated `state:` line no longer crashes.
- `wsx.sh abcheck`: PROVEN needs `--preset ok`; identical DOL with differing revs is NOT PROVEN; only DIFFER exits 1; everything not PROVEN exits non-zero; `covbase` refuses
  untracked DOL-affecting files.
- Self-tests: `abcmp_selftest.py` (now with made-up runs: truncated state line, light vs light, mixed presets, usage error, tool exception), `cov_gate_selftest.py` (every audit repro)
  and the new `abcheck_selftest.py` (the whole `abcheck` on pre-made runs and a throw-away repo: 13 cases covering PROVEN, each NOT PROVEN reason, DIFFER 1, INCOMPLETE 3, NO COMPARISON 2).

Live results (one Dolphin at a time, this PC; the cache lets a base run be reused, so the times below are for the runs that actually ran):

| Check | Command (env `ABC_BASE_REV`, `ABC_NEW_REV`) | Result | Wall time | Run folders |
|---|---|---|---|---|
| DIFFER still found, `sens.txt`, `G_A.dol` against `G_spu.dol` (the SPU change) | `abcheck G_A.dol G_spu.dol sens.txt` (`403b36c9`, `HEAD`) | `DIFFER first at game 1 (Spyro the Dragon/...) vblank 536: spu hash (SPU mixer)`, `RESULT: DIFFER`, exit 1 (both runs were cached from earlier: 1.2 s) | 1.2 s (cached) | `.runs/abc_32971bea867a64a4_sens_730e663343e580b6`, `abc_3a80b63140d029bd_sens_730e663343e580b6`; output `.runs/live_3a.out` |
| PROVEN reachable: BASE = `gate` build of `403b36c9` code (built in WT, `.runs/dols/GATE_BASE.dol`, 3 min); NEW = the same plus a `__asm__ volatile("nop");` appended to `cdrom.c` line 166 (`dw.start_vbl = frame_counter;`, in `dwReset`, inlined twice; all 2 carrying blocks ran in the reference), built from an off-branch throw-away commit `09542fd5716762fec4f54a1b9ccf2956a191951a` (parent `403b36c9`, not on any branch; `.runs/dols/GATE_TW_ran.dol`, 2 min build); DOL bytes differ (273 bytes, code layout, not only `__TIME__`; the ELF has 2 more `nop`) | `abcheck GATE_BASE.dol GATE_TW_ran.dol` (chain `ref_gate2.txt`, `403b36c9`, `09542fd5`) | `SAME 30 games`, `COVERAGE: every changed line with code ran in the reference set`, `RESULT: PROVEN`, exit 0 | 18 min 15 s for both runs (1095 s) | `.runs/abc_d08555a4c5274b83_ref_gate2_33d20fa432387963` (BASE), `abc_b3287dc2abc09ba8_ref_gate2_33d20fa432387963` (NEW); `.runs/live_3b_ran.out` |
| Same method, but the nop sits on a line that never ran in the reference: `cdrom.c` line 463 (`cdr.DriveState = DRIVESTATE_LID_OPEN;` in `cdrLidSeekInterrupt`, the lid-open path), throw-away commit `53a1478ab4fe9651ccad7e5fa79f89b9c40c5d2c` (`.runs/dols/GATE_TW_dead.dol`) | the same, NEW = `GATE_TW_dead.dol`, base run reused from the cache | the A/B is `SAME 30 games` again (the nop is neutral), but `[old] NOT EXERCISED cdrom.c cdrLidSeekInterrupt (0/1 code lines ran) lines never run: 463`, `RESULT: SAME, NOT PROVEN (changed code the reference did not fully run, ...)`, exit 5 | 7 min 4 s (424 s, the NEW run only) | `.runs/abc_635eee7b3f99c7a0_ref_gate2_33d20fa432387963`; `.runs/live_3b_dead.out` |

Both lines were picked by `scripts/cov_gate.py`'s own tables from the reference index, programmatically: a line in the middle of a block (no site on it), a plain assignment statement,
with every carrying block in the hit set (`ran`) or none (`dead`). The two throw-away commits are not in any branch (`git branch --contains` is empty); the patched sources are
`.runs/tw_ran_cdrom.c` and `.runs/tw_dead_cdrom.c`, the tree was reverted by `git checkout -- cdrom.c` after each build.
What the PROVEN row means and does not: the 30 chain games run bit-identically (every per-vblank RAM, VRAM, SPU, output hash and every end state) on a build that has the nop,
and that nop sits on code those games run; it says nothing about the games' unrun code (section 11). The same nop on a never-run line gives the same SAME and is correctly NOT PROVEN.

## 13. Third audit (2026-11-22): what changed, and the first live new-side coverage results

The third audit found five ways to a wrong PROVEN after the second audit's fixes: (A) new-side code (added or rewritten lines) was never measured, and a rewrite that
adds as many lines as it removes (for example a ran line that also calls a never-run function) passed the "adds more than it removes" shortcut; (B) an untracked
file without a trailing newline counted as zero lines; (C) the "can this file change the DOL" rule was a list of folders, while the build dependencies decide it
(`tests/achievement_seed.c` is compiled by the HTTPS build, so a C source in `tests/` counts); (D) the function name of a hunk came from the index ranges, so a line in
`dwReset` was reported as `cdrWrite1`; (E) the argument "an inlined copy that never ran" mixed up the cov build (`-fno-lto`) and the LTO gate DOL (see section 11).
Fixes, all in `try/test-method` (part 1 `5184682d`, part 2 on top): `ABC_NEW_COV=1` and the new-side judgment (`judge()` takes a side, old or new; no shortcut),
`scripts/depset.py` and `depbundle.sh` (the build dependency set from the `.d` files, stored in `cov.json` as `build_deps` and `build_config`; `cov_report.py adddeps` adds
it to an old reference), `affects_dol()` with the any-source-anywhere rule, function names from the source text, `wsx.sh cov_ref_make` shared by `covbase` and the new-side
build. Part 2: the live runs below, the `[blocks: ...]` detail in the COVERAGE line (the site addresses of the never-run blocks), a self-test reference-choice fix (below)
and this documentation.

Live results (this PC, `ref_gate2.txt`, 30 games, `--fast`; BASE = `.runs/dols/GATE_BASE.dol`, a `gate` build of `403b36c9`'s code, coverage reference
`C:/wiistation-lib/cov/403b36c94164_ref_gate2_33d20fa432387963/`; every NEW DOL differs from BASE; `WSX_RUNS=WT/.runs`, `ABC_BASE_REV=403b36c9`; the NEW commits are off-branch,
parent `403b36c9`):

| # | Case | Expected | Got | Exit | Wall time | Run folders and files (under WT/.runs unless a full path) |
|---|---|---|---|---|---|---|
| 1a | NEW `09542fd57167`: nop appended to `cdrom.c` line 166 (a ran line), `GATE_TW_ran.dol`, without `ABC_NEW_COV` | NOT PROVEN, new line not measured | `SAME 30 games`; `[new] NOT PROVEN cdrom.c dwReset (0/0 code lines ran) new-side lines not measured: 166`; `RESULT: SAME, NOT PROVEN (changed code the reference did not fully run, ...)` | 5 | 3 s (both gate runs cached from section 12) | `live3i/case1_nocov.out`; gate runs `abc_d08555a4c5274b83_ref_gate2_33d20fa432387963` (BASE), `abc_b3287dc2abc09ba8_ref_gate2_33d20fa432387963` (NEW) |
| 1b | the same, with `ABC_NEW_COV=1` (the first real new-side run) | PROVEN | `SAME 30 games`; `[old] EXERCISED cdrom.c dwReset (1/1 code lines ran)`, `[new] EXERCISED cdrom.c dwReset (1/1 code lines ran)`; `COVERAGE: every changed line with code ran in the reference set`; `RESULT: PROVEN` | 0 | 14 min 49 s (889 s): creating the `-covnew` work tree and the cov build 4 min 53 s (first build there, two other gate builds ran in WT at the same time), cov chain, index and dump about 9 min 52 s | `live3i/case1_cov.out`; cov run `covbase_09542fd57167_ref_gate2_33d20fa432387963`; store `C:/wiistation-lib/cov/09542fd57167_ref_gate2_33d20fa432387963/` (`cov.json` with `build_deps`: 450 files, 207 translation units, 9 inc_src, 0 uninst, `build_config` preset cov, ra_https 0; `complete: 30 games (cov)`; 31 files in `bins/`; 9.8 MB); cov DOL `dols/COV_09542fd57167.dol` |
| 2 | NEW `305ca35dc2912f5a2953a56f6bb20047c97f68ad`: line 166 rewritten to `dw.start_vbl = frame_counter; if (frame_counter == 0xdeadbeefu) { extern void cdrLidSeekInterrupt(void); cdrLidSeekInterrupt(); }` (a call the reference never ran, same line count), `GATE_TW_never.dol`, `ABC_NEW_COV=1` | SAME, NOT PROVEN, never-run block named | `SAME 30 games` (the condition never holds); `[old] EXERCISED cdrom.c dwReset (1/1)`, `[new] PARTLY cdrom.c dwReset (0/1 code lines ran) lines never run (or only partly): 166`; `RESULT: SAME, NOT PROVEN (changed code the reference did not fully run, ...)`. The abcheck run named only the line. The report now also names the blocks: re-running `cov_gate.py` on the same two references prints `[blocks: 166: 2 of 4 blocks ran, never ran: 0x801041cc, 0x80104590]` (2 inlined copies of `dwReset`, each with the ran block and the call block) | 5 | 15 min 51 s (951 s): NEW gate run 5 min 15 s, cov build about 2 min (incremental, work tree reused), cov chain and dump 8 min 24 s | `live3i/case2_never.out`; `live3i/case2_never_gate_rerun.txt` (the re-run); gate run `abc_da6818f15d896c97_ref_gate2_33d20fa432387963`; cov run `covbase_305ca35dc291_ref_gate2_33d20fa432387963`; store `C:/wiistation-lib/cov/305ca35dc291_ref_gate2_33d20fa432387963/`; detail `abcache/d08555a4c5274b83_da6818f15d896c97_ref_gate2_33d20fa432387963.cov.txt` |
| 3 | NEW `90e15d5f758b127d2cd805508c1e6e5acfc195c5`: line 166 rewritten to `{ volatile u32 fc = frame_counter; dw.start_vbl = fc; }` (different code, the chain runs it, behavior-neutral), `GATE_TW_neutral.dol`, `ABC_NEW_COV=1` | PROVEN | `SAME 30 games`; `[old] EXERCISED`, `[new] EXERCISED cdrom.c dwReset (1/1 code lines ran)`; `COVERAGE: every changed line with code ran in the reference set`; `RESULT: PROVEN` | 0 | 22 min 19 s (1339 s): NEW gate run 6 min 6 s, cov build 1 min 47 s, cov chain and dump 14 min 21 s (longer than case 2 for the same chain; not explained: only short self-tests ran on the PC in the first minutes) | `live3i/case3_neutral.out`; gate run `abc_893b0f7241c6f6c3_ref_gate2_33d20fa432387963`; cov run `covbase_90e15d5f758b_ref_gate2_33d20fa432387963`; store `C:/wiistation-lib/cov/90e15d5f758b_ref_gate2_33d20fa432387963/` |

How the commits and DOLs were made: `mk_throwaway2.sh LINE TAG REPLACEMENT` (git plumbing, no branch, no tag; case 1's commit comes from `mk_throwaway.sh`); the gate DOLs by
`live3i/build_tw23.sh` (`wsx.sh build debug gate` with the patched `cdrom.c` copied in and reverted with `git checkout -- cdrom.c`, 154 s and 290 s); drivers
`live3i/case1_cov.sh`, `case_never.sh`, `case_neutral.sh`; replacement text `live3i/repl_never.txt`, `repl_neutral.txt`; commit hashes `live3i/hashes.txt`.
Case 2's gate A/B is SAME because the condition never holds: exactly the case only coverage can tell, and it did. Case 3 shows the new-side path reaches PROVEN with real code
(not only a nop) when the chain runs it. Cost of `ABC_NEW_COV=1`, measured above: 15 to 22 min wall time per new commit on top of the two gate runs (cov build 2 min incremental to 5 min
for the first build in the work tree; cov chain 8 to 14 min); the store is about 10 MB. The `-covnew` work tree is
`C:/Users/Monty Perrotti/AppData/Local/Temp/opencode/ws-test-method-covnew` (created by case 1; `worktree_scope.py` said "nothing to change": already scoped).

Note for `cov_gate.py --find` (superseded by the fourth audit, section 14): new-side stores sit in the same folder as the base references. It used to take the newest store when none was
measured on `ABC_BASE_REV`, which could be a new-side store of a throw-away commit; it now ranks only stores that bind to BASE. The three stores above are throw-away evidence and may be
deleted (`09542fd57167_...`, `305ca35dc291_...`, `90e15d5f758b_...` in `C:/wiistation-lib/cov/`; the owner decides; `--find` is correct with them present); `403b36c94164_...` is the real base reference.

Tool bug found by the live runs: `cov_gate_selftest.py` and `abcheck_selftest.py` took the NEWEST reference in `C:/wiistation-lib/cov` as their model; after case 1 that was a new-side store of a
throw-away commit whose `cdrom.c` differs, and the A and D repro cases failed ("repro lines present in this reference's cdrom.c"). They now prefer the newest reference whose revision has the stock
`cdrom.c` (line 166 `dw.start_vbl = frame_counter;`).

Limits that stay (see also section 11): the new-side measurement covers only what the 30 chain games run; the gate NEW DOL is taken on trust to be built from `ABC_NEW_REV`; the build
dependency set of the BASE reference `403b36c9` was taken from the work tree mirror at `2cec150b`, not from a rebuild of `403b36c9` (its note in `cov.json` says so; rule 3 makes this
conservative); menu, loader and other code the chain never runs stays NOT PROVEN; finding E is an argument, not a measurement (no experiment compared an LTO and a non-LTO run of the same
changed line beyond the cases above).

## 14. Fourth audit (2026-11-22): reference binding, `--find` ranking, signatures, depbundle

Superseded in part by section 15: items 1 and 2 (binding through "no DOL-affecting file differs" and the ancestor ranking in `find_cov`) are replaced by exact binding (the store's
revision must be the commit it stands for) and the `--refcheck` guest-path proof; `wsx.sh` and `depbundle.sh` are no longer in the build-script list. Items 3 to 5 stand.

Findings and fixes (all in `try/test-method`; each has self-test cases, `cov_gate_selftest.py` unless noted):

1. BLOCKER, `bind()` accepted a reference at another revision when only plain `.c` files differed from BASE (a plain `.c` change can change what runs: the auditor's `repro_ancestor`,
   BASE drops a call, the reference still ran it). Now a reference at another revision binds only when NO `affects_dol()` file differs between it and BASE; otherwise exit 5, `not judged:
   reference measured on <rev>, which differs from BASE <rev> in N DOL-affecting file(s) (...); run covbase at BASE`. Cases: "repro_ancestor (audit 4)", "an untouched plain .c changed between: refused".
2. BLOCKER, `find_cov` took the newest store of any kind (`repro_find`: a newer new-side store of an off-branch commit became the BASE reference). Now only stores whose revision resolves and binds
   to BASE are ranked: equal revision, nearest ancestor of BASE by commit count, other binding revisions, then newest file; the best is returned and `--find` prints which one and why on stderr;
   skipped stores and reasons are printed when nothing binds. Cases: the `--find` ranking group and "repro_find (audit 4)"; `abcheck_selftest.py`: a BASE moved by docs only binds the ancestor
   reference (PROVEN, output names it), a BASE moved by a plain `.c` is NOT PROVEN with the skip reason.
3. A changed line in a function signature is NOT PROVEN (`signature change affects callers`), see section 11. Cases: "sig:" group (parameter, return type line, attribute line, one-line function, controls).
4. `depbundle.sh` dropped whole `.d` lines that held a toolchain path, losing repo files on the same line (`deps/opengx/utils.h`). The filter is gone (only whole phony lines are dropped);
   `depset.parse` skips toolchain paths. Checked on the real build mirror: the new bundle parses to the same 451 files as an unfiltered bundle; the old one had 450 (no `deps/opengx/utils.h`).
   The stored `cov.json` of `403b36c9` was made with the old filter and still lacks it (rule 3, any header counts, covers it). Case: the depbundle group (fails with the old script).
5. This documentation: the "residual risk" claim and the "source binding still refuses it" line are gone; the How-to states the rule and that the output names the reference used.

`--find ref_gate2_33d20fa432387963 <rev>` after the fix, with the three throw-away stores still present: `403b36c9` gives `403b36c94164_...`. `2cec150b`, `5184682d` and `3c37d7ff` are
refused (exit 1): `scripts/wsx.sh` (all three) and `scripts/depbundle.sh` (the last two) are in `BUILD_SCRIPTS`, so they count as DOL-affecting. The `wsx.sh` change from `403b36c9` to
`2cec150b` is in its `run`, `abcheck` and `covbase` sections, not in `build`, so it is a false NOT PROVEN by design (accepted); a `covbase` at the new base clears it.

## 15. Fifth audit (2026-11-22): exact references, guest-path check, and the live results of the redesign

The fifth audit showed that a coverage reference could vouch for lines in a run that was not the run being judged: a store from a nearby commit (ranked, or "no DOL-affecting file
differs") may have taken other code paths, and a cov build is slower than a gate build, so it could take other host-timing paths too. The redesign (commits `59979387`,
`d730294b`, `12fa13cb`, `6a5ad351`, all in `try/test-method`):

- Exact binding (`bind()`, `find_cov()`): the store's revision must be the commit it stands for, `ABC_BASE_REV` for the old side and `ABC_NEW_REV` for the new side. No ancestor
  rule, no ranking, no abcache candidates. `--find` prints why a store was skipped.
- A measured guest path (`abcmp.py --refcheck STORE/bins GATE_RUN`, called by `abcheck` for both sides): the reference's per-vblank record (VSG3; the `cov` preset now records it)
  and its three run-input files (`settings.cfg`, `dolphin-options.txt`, `autoinput.txt`) must equal those of the gate run it stands for. A failure is NOT PROVEN with the reason
  (game, vblank, field). `cov_ref_make` keeps these files in the store's `bins/`.
- `ABC_BASE_COV=1` makes a missing BASE store on demand (as `ABC_NEW_COV=1` does for NEW), after a SAME verdict. Without a BASE store: `COVERAGE: not judged: no reference for BASE`.
- The chain key now hashes the run inputs too (run drivers, `scripts/runfiles/`, `profiles/template/`), so every older gate run and store (everything in `C:/wiistation-lib/cov/`
  before this section) is never matched again. `BUILD_SCRIPTS` is only `build.sh`, `tools_env.sh`, `fetch_deps.sh`, `build-ra-https.sh`: `wsx.sh` and `depbundle.sh` left the list,
  because the settings `wsx.sh` writes into a run are compared byte for byte instead.
- Gate scanner and rules (`12fa13cb`, `6a5ad351`): the changed lines come from a comment-stripped diff, a header line is NOT PROVEN only for a kept function whose header
  changed, shared `deps/` headers that instrumented objects include are `uninst`, `.gitattributes`, `.gitmodules` and referenced host files count, the function scanner reads more
  forms. Section 11 has the rules.

Live results (this PC, `WSX_RUNS=WT/.runs`, `ref_gate2.txt`, 30 games, `--fast`, one Dolphin at a time). Code commit and BASE: `6a5ad3519ae8` (= `6a5ad351`, tree clean). Chain key
`ref_gate2_bfe62302450c48e9`. BASE gate DOL `.runs/dols/GATE_6a5ad351.dol` (`wsx.sh build debug gate`, 175 s): against `GATE_BASE.dol` (the `403b36c9` build of sections 12 and 13)
10 bytes differ (`cmp -l`), so the compiled source is the same and only embedded build times differ. NEW: the throw-away commit `79b75461ce5a99981a2fa86e132be26fafa89609` (parent
`6a5ad351`, on no branch; `.runs/live3n/mk_throwaway.sh 6a5ad351 166 ran`) whose only change is ` __asm__ volatile("nop");` appended to `cdrom.c` line 166 (`dw.start_vbl = frame_counter;`
in `dwReset`); its gate DOL `.runs/dols/GATE_TW79b7.dol` (136 s, `.runs/live3n/build_gates.sh`; the patch was applied for the build only and reverted).

| # | Case | Expected | Got | Exit | Time | Run folders and files (under WT/.runs) |
|---|---|---|---|---|---|---|
| 1 | `wsx.sh covbase` at `6a5ad351` (the cov preset now has VSG3) | store written, 30 games complete | `complete: 30 games (cov)`, 70,256 blocks indexed, 15,630 covered, `build_deps` 451 files with `uninst` = `deps/lightrec/lightrec.h`, `deps/lightrec/tlsf/tlsf.h` (the new rule is already in this store: `cov_report.py adddeps` not needed). The wrapper exited 1 with a JSON traceback in the output (see "Findings"); the store checks out; a second `covbase` call says it exists and exits 0 | wrapper 1, store ok | 30 min 10 s (1810 s): cov build about 3 min, chain 25 min 3 s with another Dolphin sharing the CPU (run.log: "1 other Dolphin instance(s) are running"), index, dump and `bins/` about 1 min | `live3n/covbase.out`, run `covbase_6a5ad3519ae8_ref_gate2_bfe62302450c48e9`, store `C:/wiistation-lib/cov/6a5ad3519ae8_ref_gate2_bfe62302450c48e9/` |
| 2 | Refcheck of that store against the old gate run `abc_d08555a4c5274b83_ref_gate2_33d20fa432387963` (`GATE_BASE.dol`, old key, same compiled source) | ok | `ok` (exit 0, 0.15 s); `abcmp.py covbase_6a5ad3519ae8_... abc_d085... --verdict`: `SAME 30 games` | 0 | under 1 s | `abcmp.py --refcheck C:/wiistation-lib/cov/6a5ad3519ae8_ref_gate2_bfe62302450c48e9/bins .runs/abc_d08555a4c5274b83_ref_gate2_33d20fa432387963` |
| 3 | Case 1b end to end: `ABC_BASE_REV=6a5ad3519ae8 ABC_NEW_REV=79b75461... ABC_BASE_COV=1 ABC_NEW_COV=1 wsx.sh abcheck GATE_6a5ad351.dol GATE_TW79b7.dol` | PROVEN | `SAME 30 games`; `cov_gate --find: using ...6a5ad3519ae8... (measured on exactly 6a5ad3519ae8)` (the BASE store existed from row 1, so `ABC_BASE_COV=1` built nothing); the NEW store made on demand; `source binding: reference measured on the NEW revision 79b75461ce5a`; `COVERAGE: every changed line with code ran in the reference set`; `RESULT: PROVEN` | 0 | 31 min 44 s (1904 s): BASE gate run 7 min 34 s (454 s), NEW gate run 5 min 31 s (331 s), NEW reference 18 min 36 s (1116 s: work tree checkout, host tests and cov build to 969 s, about 3 min; chain 15 min 9 s; index and dump 8 s), both refchecks and the judgment 2 s | `live3n/case2.out` (every line time-stamped), BASE gate run `abc_37136695674d0fc8_ref_gate2_bfe62302450c48e9`, NEW gate run `abc_47f7908c488137f8_ref_gate2_bfe62302450c48e9`, NEW cov run `covbase_79b75461ce5a_ref_gate2_bfe62302450c48e9`, store `C:/wiistation-lib/cov/79b75461ce5a_ref_gate2_bfe62302450c48e9/`, detail `abcache/37136695674d0fc8_47f7908c488137f8_ref_gate2_bfe62302450c48e9.cov.txt` |
| 4 | Negative: same DOLs and NEW, `COV_LIB` an empty directory (`live3n/empty_cov_lib`), no `ABC_BASE_COV` | `COVERAGE: not judged`, NOT PROVEN | `cov_gate --find: no reference for key ref_gate2_bfe62302450c48e9 at rev 6a5ad3519ae8 (stores for this chain: none)`; `COVERAGE: not judged: no reference for BASE 6a5ad3519ae8; run wsx.sh covbase at BASE (or ABC_BASE_COV=1)`; `RESULT: SAME, NOT PROVEN (coverage not judged: no reference for BASE 6a5ad3519ae8; ...)` | 5 | 2 s (both gate runs cached) | `live3n/case3.out` (3a) |
| 5 | Negative: real `COV_LIB`, `ABC_BASE_REV=403b36c9` (its only store has the old chain key), `ABC_NEW_COV=1`, no `ABC_BASE_COV` | NOT PROVEN, no reference for BASE | `no reference for key ... at rev 403b36c9 (stores for this chain: ...6a5ad3519ae8...: measured on 6a5ad3519ae8, not on 403b36c94164; ...79b75461ce5a...: ...)`; `COVERAGE: not judged: no reference for BASE 403b36c94164`; `RESULT: SAME, NOT PROVEN (...)`. The NEW store of row 3 was not used and nothing was built | 5 | 3 s | `live3n/case3.out` (3b) |
| 6 | Refcheck of the NEW store and of the BASE store against the gate runs of row 3 | ok | `ok` and `ok` (run by `abcheck` in row 3, and again by hand afterwards) | 0 | under 1 s | `abcmp.py --refcheck C:/wiistation-lib/cov/79b75461ce5a_ref_gate2_bfe62302450c48e9/bins .runs/abc_47f7908c488137f8_ref_gate2_bfe62302450c48e9`; the `6a5ad351` store against `abc_37136695674d0fc8_ref_gate2_bfe62302450c48e9` |

Cost summary: gate build 2 min 16 s to 2 min 55 s, gate run 5 min 31 s to 7 min 34 s, cov reference about 19 min when the PC is otherwise idle (row 3), 30 min with a second Dolphin on the PC
(row 1). A first check of a new BASE with both flags is the sum, about 1 hour; each later NEW about 30 min. The whole first-check path was not run in one go: row 1 (BASE store) and row 3
(everything else) together make it.

Findings from the live runs:
- The refcheck passed on every pair. No cov-versus-gate guest-path difference appeared, so host timing (`framecap_wait.c`, `FrameSkipGx`) did not leak into the guest record in these runs.
  That does not say the host-only lines ran the same way (section 11).
- The two cov runs of the same code differ in exactly one block each, in two games: block `0x8009c3b0` (`hb_probe.c` `slot_give`, host-side agent code) is in game 6 (`test-all`) of the
  `6a5ad351` run and not in the `79b75461` run, and the other way round in game 7 (`bandwidth gpuPlugin=2`). The other 28 `cov_NN.bin` files are byte for byte equal and the merged
  `cov.json` hit sets are equal (15,630 blocks each). This is host timing at a game boundary in code the guest never reads: the first real example for the section 11 note. A changed line in
  `hb_probe.c` would be judged by one run's hits and could be `NOT EXERCISED` in the other.
- Tool finding (a): the first `covbase` was started twice by mistake (a first `nohup ... &` launch looked dead; two run profiles `run-covbase_...-091715` and `-091743` existed, and
  the chain's run.log says another Dolphin was running). The output file got interleaved writes, one JSON traceback (`cov_report.py table`, reading a half-written `idx.json`) and
  `exit 1`. Every file left behind parses (`idx.json`, `cov.json`), the store passes refcheck, and 28 of its 30 hit files equal the clean second run, so the store is good and only its 30 min
  are inflated. The race is real: `cov_ref_make` checks `dolphin_running` once at its start, so two `covbase` calls could overlap in their build and in the same run folder. Fixed after
  these runs: `cov_ref_make` now takes the lock folder `$COV_LIB/.making` (the maker's Windows PID; a lock whose process is gone is taken over, one without a PID yet is
  not; reusing an existing store takes no lock), so a second maker is refused with "another one is being made" (abcheck_selftest.py, three cases). (b) No other tool bug found.

Self-tests after the live runs, no code changed since `6a5ad351`: `scripts/abcmp_selftest.py` ("all cases behave", 19 s), `scripts/cov_gate_selftest.py` ("all cases behave", 134 s),
`scripts/abcheck_selftest.py` (exit 0, 169 s); outputs in `.runs/live3n/selftest_*.out`.

### Picture hash (VSG4), sixth audit blocker (2026-11-22)

The per-vblank record had no picture: OpenGX (`src/plugins/gpu/gles/`, `gpuPlugin=2`) draws with GX into the EFB, not into `psxVuw` (`efbSync.inc`), so a change to its drawing (a blend mode,
a vertex color) left every field identical and was PROVEN while the picture was wrong. The present path (how any plugin's frame reaches the TV) was invisible too.

What changed (commit "test-method: picture hash per vblank in the A/B record"):
- `src/wii/perf_prof.c`: `vsig_t` gets a 12th field `xfb` (preset gate and cov; file magic `VSG4`, 0x56534734). `vsig_xfb_hash()` takes FNV-1a over the front XFB, `xfb[2]` (FB_FRONT,
  what `VIDEO_SetNextFramebuffer` gave the video interface: the one `xfbcol` and the `xfb` dumps read), `g_xfb_w * g_xfb_h * 2` bytes, after `DCInvalidateRange` over it (the GP wrote
  it), with width and height mixed in; 0 when there is no XFB. About 153 K word hashes a vblank at 640x480, on top of the 790 K the RAM and VRAM hashes already take.
  Under Dolphin the copies reach RAM only with `XFB_RAM=1` (`Graphics.Hacks.XFBToTextureEnable=False`, `dolphin_run.sh`); without it the field is a constant.
- `scripts/abcmp.py`: reads VSG4, names the field `xfb` ("picture on the TV") in the first-difference output; the PROVEN gate (`--preset`, used by `abcheck`, and `--refcheck` for the
  coverage references) needs VSG4 in both runs, `XFBToTextureEnable=False` as the last such option in both runs' `dolphin-options.txt`, and an `xfb` that changes in some game of each
  run (a constant picture in every game means the XFB in RAM was not the picture). Else NOT PROVEN: `picture not in the record: ...`. VSG3 runs and stores are never PROVEN.
  `--complete --cov` wants VSG4 too. `scripts/vsig_cmp.py` reads VSG4 and prints `xfb`.
- `scripts/abcmp_selftest.py`: 24 new cases with controls (VSG3 on either side, no or contrary XFB option, last option wins, a look-alike option name, a constant picture, xfb-only
  difference is a DIFFER, ram before xfb at the same vblank, `--refcheck` and `--complete --cov` variants).
- `scripts/wsx.sh`: `abcheck`'s gate chain runs and the cov maker's chain run (`cov_ref_make_locked`) pass `--env XFB_RAM=1` (dolphin_run.sh turns it into `-C Graphics.Hacks.XFBToTextureEnable=False`, which it records in the run's `dolphin-options.txt`; `chain_key` hashes only repo files, so the option is guarded by that record: `abcmp.py --preset` and `--refcheck` read it, and the BASE/NEW run-input comparison sees a run without it). A cached run made before this change has no such line and is refused as `picture not in the record`.
- `scripts/abcheck_selftest.py`: fake runs are VSG4 (12 fields, a varying `xfb` column, the XFB option line in `dolphin-options.txt`); 5 new exit-5 cases: a VSG3-only coverage reference, VSG3-only gate runs, gate runs whose options lack the XFB line (and the reason names `--env XFB_RAM=1`), gate runs whose `xfb` never changes; the PROVEN control stays.

Live results (this PC, Dolphin `--fast`, one at a time, `--env XFB_RAM=1`, DOL `.runs/dols/XFB_gate.dol` = `debug gate` of this tree, built 10:52):

| # | Case | Expected | Got | Run folders (under WT/.runs) |
|---|---|---|---|---|
| a | Determinism: `scripts/chains/xfb_short.txt` (new; 6 games: Frogger PBP, clipping gpuPlugin=1, bandwidth, lines, rectangles all gpuPlugin=2, Spyro gpuPlugin=2), the same DOL twice | every field identical | `SAME 6 games`, `IDENTICAL`, 12 fields in every vblank of 299/299/299/299/299/598 vblanks; `--preset` ok. The `xfb` field takes 19, 2, 5, 7, 11 and 63 different values per game, so it is a picture, not a constant | `xfb_det1`, `xfb_det2` |
| b | Sensitivity: an off-tree change (`.runs/xfb/mutation.diff`: flat colors of tiles and flat quads in `src/plugins/gpu/gles/gpuPrim.c` `^ 0x00100000`, and the modulation color at `SetRenderMode` `^ 0x00080000`; applied to the work tree for one build and reverted with `git checkout -- src/plugins/gpu/gles/gpuPrim.c`, never committed), gate DOL `XFB_gate_mut.dol`, same chain | `xfb` differs, `ram`/`ramf`/`vram`/`spu`/`out` do not | `DIFFER`: game 1 (Frogger) first `xfb` difference at vblank 66, game 3 (bandwidth) at vblank 15, game 5 (rectangles) at vblank 1, game 6 (Spyro) at vblank 512; games 2 (clipping, soft) and 4 (lines) identical. In every differing game ONLY `xfb` parts: ram, cycle, pc, cd, cdn, jitb, cleans, ramf, vram, spu and out are the same in every vblank (vsig_cmp.py). The end-of-game `state:` vram hash differs in games 3, 5 and 6 (the chain end copies the EFB into `psxVuw`), which is the only place the old tool could have seen it | `xfb_mut` against `xfb_det1` |
| c | Cost: `ref_gate2.txt` (30 games), the same chain, `--fast`, with the picture hash and `XFB_RAM=1` (`XFB_gate.dol`) against the same chain on the VSG3 gate DOL `GATE_6a5ad351.dol` without it (one extra run, because the known 6 min 55 s was taken on a busier PC and is not comparable) | small | 3 min 47 s (227 s) against 3 min 24 s (204 s): +23 s, +11 percent of the whole chain run (build of the profile, boot and collect included). Both complete (30 games). The guest records agree: `abcmp.py` of the two runs says `SAME 30 games` on the 11 fields both have, so `XFB_RAM=1` and the hash move nothing in the guest. The `xfb` field varies in every run: 19, 2, 71, 9, 12, 1, 5, 6, 8, 13, 7, 180, 7, 1, 666, 11, 177, 18, 18, 1, 315, 1, 1, 5, 18, 2, 18, 1, 2, 633 different values per game (a 1 is a game whose picture never changes, for example a test that draws once) | `xfb_cost`, `xfb_costbase` |

Not measured: the determinism of the `xfb` field over all 30 games twice (case a is 6 games, case c one run), the cost on a Wii (the gate preset is Dolphin-only), and a sensitivity run on the full chain (case b is a 6-game chain).

### Live A/B with the picture hash (2026-11-22, `.runs/live4/`)

BASE = `3b657aa3` (`3b657aa37f590845b16e6735f225fc69b3b095bf`), gate DOL `.runs/dols/GATE4_BASE3b65.dol` (123 s). Throw-away commits on it, off every branch, made by `.runs/live4/mk_tw.sh`
and built detached in `ws-test-method-b` (`.runs/live4/build_gates.sh`): `a25e0a2c4714cdb426cd5dc4736ead1e18c651ac` (` __asm__ volatile("nop");` after `cdrom.c` line 166, `dw.start_vbl = frame_counter;`
in `dwReset`, still there; DOL `GATE4_TWnop.dol`, 92 s) and `6b6d08c1a002fa1aac53c290c9a8c60bb7768b02` (`.runs/xfb/mutation.diff` applied to `src/plugins/gpu/gles/gpuPrim.c`; DOL `GATE4_TWcol.dol`, 93 s).
Chain `ref_gate2.txt` (30 games), `--fast`, `--env XFB_RAM=1` (done by `abcheck`).

| # | Case | Expected | Got | Exit | Time | Files (under WT/.runs/live4 unless noted) |
|---|---|---|---|---|---|---|
| 1 | BASE against the `nop` commit, `ABC_BASE_COV=1 ABC_NEW_COV=1` | `RESULT: PROVEN` | `RESULT: DIFFER`: game 15 (Spyro) vblank 870, field `xfb`; games 27 (vblank 67) and 30 (vblank 684) too. Every other field is the same in all 30 games | 1 | base run 3 min 28 s, new run 3 min 28 s; no cov store was made (DIFFER stops before it) | `case1.out`; runs `abc_a5aae088204e993d_...`, `abc_cdcc4947b31331ec_...` |
| 1 retry | the same, `ABC_RERUN_BASE=1` (both DOLs run again) | PROVEN | `RESULT: DIFFER`: game 18 (Frogger TOC) vblank 217 and game 30 vblank 1062, `xfb` only. Other games than in the first try | 1 | 3 min 18 s each | `case1_retry.out` |
| 2 | BASE against the OpenGX color commit | `DIFFER`, field `xfb`, no cov store | `RESULT: DIFFER`, first difference game 1 (Frogger) vblank 67, `xfb`. 23 games differ in `xfb` (many at vblank 1 or 2); in games 3, 7, 12, 14, 16, 21, 30 the end-of-game `vram` differs too. No cov reference built | 1 | new run 3 min 18 s (the BASE run of the retry was reused) | `case2.out`; run `abc_f6edcb181d327399_...`, detail `abcache/a5aae088204e993d_f6edcb181d327399_ref_gate2_bfe62302450c48e9.txt` |
| 3 | refcheck of new stores against their gate runs | `ok` | not reached: case 1 never got a SAME verdict, so no store was made | | | |

Finding: the `xfb` field is NOT deterministic from run to run over the 30-game chain. A change that cannot alter the picture (a `nop` in `dwReset`) gave an `xfb`-only DIFFER in 3 games, and the same pair
run again gave a different set (2 games, not the same ones). The 6-game chain of the earlier section (`xfb_short.txt`) was deterministic twice. So the picture hash on the TV, as it stands, makes
`PROVEN` unreachable on the full chain, and case 2 alone cannot show sensitivity (noise gives the same kind of answer). Open: where the noise comes from (a host-timing difference in which XFB is the front one at
a vblank, or a GX copy that lands after the hash) and a base-against-base run of `ref_gate2.txt` to list the noisy games. `.runs/notes/handoff_xfb.md` is stale.

### VSG5: presented-frame record and driver output, seventh audit (2026-11-22)

Live4 showed the per-vblank picture hash (VSG4 `xfb`) was nondeterministic over the 30-game chain: Dolphin writes the EFB-to-XFB copy to guest RAM lazily (it flushes pending copies at
draw-done, `VideoCommon/BPStructs.cpp`), and which of the XFB buffers is the front one at a PS1 vblank is rotated by the video-interface retrace (`gc_vout_vsync`), which is host timed.
A sample at an arbitrary vblank therefore saw a copy that had landed in some runs and not in others.

VSG5 (commits `1d0063f9`, `22988317`, `63455a8f`; format in the comment above `frm_t` in `src/wii/perf_prof.c`):
- `vsig_NN.bin` magic `VSG5` (0x56534735): 13 fields per vblank, `ram cycle pc cd cdn jitb cleans ramf vram spu out drv frm`. `xfb` is gone. `drv` is a running FNV-1a over the bytes
  `sdl_feed` / `cube_feed` stored in the output ring; `frm` is the number of presents issued before this record.
- `frm_NN.bin` (magic `FRM2`, 0x46524d32 since audit 9; `FRM1` 0x46524d31 is history and is now read as a missing frame file; header 3 big-endian u32: magic, stored count, issued count, which may exceed the 65536 stored; `abcmp.py` says NOT PROVEN, "issued more frames than the frame file holds", when issued is larger than stored): per present 5 big-endian u32 `seq vbl hash cfg kind`. `hash` = FNV-1a over the XFB size and the finished XFB words; `cfg` = FNV-1a over the display
  configuration in force (see section 11); `kind` 0 OpenGX copy, 1 soft-plugin copy, 2 mode-change black frame. Hash 0xBAD0F00D = the copy did not finish in 3 s (a failed run).
- In gate and cov builds (`PERF_PROF_VSIG3`) each present is synchronous: after issuing, the main thread yields until the existing copy-done callback sets a flag, then hashes the buffer
  the copy wrote (never in an IRQ). That makes the sequence of copies independent of the host, and removes the in-flight skip. Light and release builds are unchanged (VSG2, no frame file).
- Tools: `abcmp.py` reads VSG5 and the frame files, names the first differing frame (game, number, issue vblank, part) and refuses a run with `FPS` not 0, no frame hash change, no `drv`
  change, or a missing frame file; `wsx.sh` passes `--set FPS=0` next to `--env XFB_RAM=1`, and copies `frm_*.bin` into the cov store; `dolphin_run.sh` collects `frm_NN.bin`
  (live5 runs A and B lost it before that fix). `cov_gate.py` has `AFTER_RECORD` (section 11).
- Self-tests at HEAD `63455a8f`: `abcmp_selftest.py` 111 cases, `cov_gate_selftest.py` 209, `abcheck_selftest.py` 106, all behave. After audit 8 (below): `abcmp_selftest.py` 122, `cov_gate_selftest.py` 243, `abcheck_selftest.py` 108 (ok lines), all behave. After audit 9: `abcmp_selftest.py` 126, `cov_gate_selftest.py` 258, `abcheck_selftest.py` 113, all pass.

Determinism result (`.runs/live5_C`, `.runs/live5_D`; same gate DOL `.runs/dols/V5_gate.dol` built from `22988317`, full `ref_gate2.txt`, `--fast --secs 3000 --env XFB_RAM=1 --set FPS=0`,
PC alone): both runs `VERDICT OK`, 30 games; `vsig_NN.bin` and `frm_NN.bin` byte-identical in all 30 games (60 of 60 files). The run A (no frame files collected) agrees with C and D in all 30
`vsig` files. Frames in the chain: 4792 presents (3453 OpenGX copies, 1339 soft copies, no kind 2).
Costs: chain run time 3 min 14 s (A), 3 min 21 s (C), 3 min 32 s (D) on an idle PC, against 3 min 47 s for the VSG4 gate DOL in section 15 (a different day and load; not a measured
speedup). Frame files add about 145 KB for the 30 games. The `wsx.sh`-only commit `63455a8f` does not change the DOL (`git diff 22988317 63455a8f --stat`: `scripts/wsx.sh` only).

### Live A/B with VSG5 (2026-11-22, `.runs/live6/`)

BASE = `63455a8f` (`63455a8f610fdee55f5de361699354738a0c54c6`), gate DOL `.runs/dols/GATE6_base.dol` (built in `ws-test-method-b`; the older `V5_gate.dol` came from the work tree before the commit and was not used).
Throw-away commits on it, off every branch, made by `.runs/live6/mk_tw6.sh` and built detached in `ws-test-method-b` (`build6.sh`, 42 to 97 s each): `0cd1d5a1a1546222d65f8ffbf34eec6bc57e365e`
(`__asm__ volatile("nop");` after `cdrom.c` line 166, in `dwReset`), `f1ec80e5f2649f1d4d8d3aa87165b530f250999f` (`.runs/xfb/mutation.diff` on `src/plugins/gpu/gles/gpuPrim.c`), `7fbfeb7a0f489cad078ee0dc5aa03d2dbbc668c3`
(`src/plugins/dfsound/sdl.c` `sdl_feed`: L and R swapped in the input buffer before it is hashed and stored; the chain runs use `sdl_feed` because `SoundDriver` defaults to CPU/SDL, `soundHwAccel` 0).
Chain `ref_gate2.txt` (30 games), `--fast --env XFB_RAM=1 --set FPS=0` (done by `abcheck`). One `abcheck` per case, no retries needed; BASE gate run `abc_2b68485880e11ad0_...` made in case 1 and reused.

| # | Case | Expected | Got | Exit | Time | Files (under WT/.runs/live6 unless noted) |
|---|---|---|---|---|---|---|
| 1 | BASE against the `nop` commit, `ABC_BASE_COV=1 ABC_NEW_COV=1` | `RESULT: PROVEN` | `SAME 30 games`, `COVERAGE: every changed line with code ran in the reference set`, `RESULT: PROVEN`. Both refchecks (`abcmp.py --refcheck`, run again by hand on the stores and the gate runs) print `ok` | 0 | whole `abcheck` 23 min 51 s: BASE gate run about 3.5 min, NEW gate run about 3.4 min, BASE cov build and chain (store `63455a8f610f_ref_gate2_336679e78a813fb1`) about 8.5 min, NEW cov build and chain (store `0cd1d5a1a154_ref_gate2_336679e78a813fb1`) about 7 min (13 min less than the 19 min each assumed above: the PC was idle) | `case1.out`; runs `abc_2b68485880e11ad0_...`, `abc_95dffd8fe4b8c1a7_...`; cov stores in `C:/wiistation-lib/cov/` |
| 2 | BASE against the OpenGX color commit | `DIFFER`, first difference in `frames` (hash), other fields equal | `DIFFER first at game 1 (Frogger) vblank 66: frames: frame 2 differs in hash`. 14 games differ in the frame hash (picture only: same number of frames, kinds and configs); `vsig` is identical in all 30 games (13 fields); the end state `vram` differs in games 3, 7, 12, 14, 16, 21 and 30 (the chain end copies the EFB into `psxVuw`, as in section 15 case b). No cov store made | 1 | 3 min 26 s (the BASE run reused) | `case2.out`; run `abc_535e618871f4352f_...`; detail `abcache/2b68485880e11ad0_535e618871f4352f_ref_gate2_336679e78a813fb1.txt` |
| 3 | BASE against the L/R swap in `sdl_feed` | `DIFFER` on `drv` only | `DIFFER first at game 1 (Frogger) vblank 254: drv hash (audio driver output)`. 10 games differ, every one in `drv` first and only (the `first differs` line names `drv` in all 10; no `ram`, `cycle`, `vram`, `spu`, `out` or `frm` difference, no end-state difference, frames same in all 30). `out` (the resampler output, hashed before the driver) is equal, as it must be | 1 | 3 min 18 s | `case3.out`; run `abc_247428b96fadce2e_...`; detail `abcache/2b68485880e11ad0_247428b96fadce2e_ref_gate2_336679e78a813fb1.txt` |

Notes. (1) `abcheck` prints nothing for a refcheck that passes; the `ok` lines above come from running `abcmp.py --refcheck <store>/bins <gate run>` by hand afterwards. (2) In these runs `drv` hashed what `sdl_feed`
was handed (the swap was placed before that hash), so a bug in the ring store itself would not have shown. Fixed after these runs: `sdl_feed` and `cube_feed` now hash the bytes read
back from the ring / DMA buffer after the store, so `drv` covers the store too. For correct code the hashed bytes are the same, so the results above stand. (3) A first build attempt of the three throw-aways used an unquoted path with a space in the build script and compiled the previous commit three times; those DOLs were
discarded before any run.

### Audit 8 (2026-11-22): output setup, present in flight, ring indexes, frame cap

Commits `434e5695` (cov_gate: AFTER_RECORD gets `gc_vout_open`, `gx_vout_open`, `switchToTVMode`, menu `Graphics::Graphics` (`?`), SDL and AESND init/teardown; the present-in-flight text rule), `3fe09f2e` (`drv` mixes ring indexes, first audio drop logged, `VIDEO_GetCurrentTvMode` in `cfg`), `8fe6f8db` (abcmp: frame cap and cut-off frame files), then the abcheck self-test fixes. Live7 determinism: see `.runs/notes/handoff_a8.md` (run A `.runs/live7_A` complete, VERDICT OK, 30 games; run B `.runs/live7_B` was not finished when this was written, and finished later: see below).

Live7 result (checked against `.runs/live7_A` and `.runs/live7_B`, same gate DOL `V8_gate.dol`, `ref_gate2.txt`, `--fast --secs 3000 --env XFB_RAM=1 --set FPS=0`): both runs `VERDICT OK`, 30 games, rc=0.
All 60 files (`vsig_NN.bin` and `frm_NN.bin`, 30 games each) are byte-identical between A and B (`cmp`). The "first drop" lines of both `perf.log` are identical (5 lines: games 5, 8, 12, 15 and 16, at vblanks 94, 28, 24, 54 and 68). Wall time was 11.5 min for A and 33 min for B: the host CPU was firmware-throttled, not a regression. The guest time, the sum of `wall_us` over the 30 games, is 566.8 s (A) and 566.9 s (B), so the guest-side work did not change; only the host was slower.

### Audit 9 (2026-11-22): coverage window, copy-done rotation, in-flight per function, frame count

Commits `128d3447` (coverage window: `perf_cov_window`, `COV2`, windowed stores `_cw_`, `cov_report`, `abcmp` and `cov_gate` refuse unwindowed references), `3d7b82e0` (`gc_vout_copydone`
and `gx_vout_copydone` are `AFTER_RECORD`), `fca67273` (in-flight rule per function, with the split-assignment case), `b224a7a9` (`FRM2` frame file header with the issued total; `abcmp` refuses
issued larger than stored). Gate DOL of `b224a7a9`: `.runs/dols/A9_gate.dol`. Details in `.runs/notes/handoff_a9.md`. The rules are in the How-to and section 11. Self-tests: see the counts at the end of the VSG5 list above.

### Live8 (2026-11-22, `.runs/live8/`): audit 9 on a firmware-throttled host

BASE = `b224a7a9` (`b224a7a9aea64bde14865cf5c0e6a7772efcf28d`), gate DOL `.runs/dols/A9_gate.dol`. Throw-aways off every branch, made by `.runs/live8/mk_tw8.py` (commits `831176550b3a3e4c6520efca5b80c7a56915e54e` nop
after `cdrom.c` line 166 in `dwReset`, `94ea535dc2fc97046e0913506523a4858f7ec88d` `sdl_feed` publishing `iWritePos` one frame late, `58dcc5b3364dbdbc3c9181f583859f959f416231` `GX_Color1x8 (c ^ 1)` in `Logo::drawBand`, line 305) and built by
`build8.sh` in `ws-test-method-b` (quoted paths; each build's HEAD equals the wanted commit, tree clean): `TW8_nop.dol` 114 s, `TW8_late.dol` 86 s. Chain `ref_gate2.txt`, key `2d9203107060d1cd`.

| # | Case | Expected | Got | Exit | Time |
|---|---|---|---|---|---|
| 1 | `ABC_BASE_REV=b224a7a9... ABC_NEW_REV=8311765... ABC_BASE_COV=1 ABC_NEW_COV=1 abcheck A9_gate.dol TW8_nop.dol` | PROVEN | `SAME 30 games`; the new BASE store `C:/wiistation-lib/cov/b224a7a9aea6_cw_ref_gate2_2d9203107060d1cd` was made (10,208 blocks, 30 games, `VERDICT covbase_... OK`), then `RESULT: SAME, NOT PROVEN (the BASE coverage reference does not stand for the BASE gate run: coverage run took a different guest path than the gate run: DIFFER first at game 5 (ps1t_rectangles/rectangles.exe) vblank 95: drv hash (audio driver output))`. The NEW store was not made (the BASE refcheck fails first). | 5 | 17 min 43 s |
| 1b | `abcmp.py --refcheck <BASE store>/bins .runs/abc_bec3335b79547712_ref_gate2_2d9203107060d1cd` by hand | ok | `coverage run took a different guest path than the gate run: DIFFER first at game 5 (ps1t_rectangles/rectangles.exe) vblank 95: drv hash (audio driver output)` | 1 | under 1 s |
| 2 | `cov_gate.py b224a7a9 <Logo.cpp throw-away> --base-cov <new store cov.json>` (no Dolphin) | NOT EXERCISED / NOT PROVEN | `[old] NOT PROVEN src/ui/libgui/Logo.cpp drawBand (0/0 code lines ran) lines with no instructions: 305`, `[new] NOT PROVEN ... new-side lines not measured: 305`, `COVERAGE: 2 changed function(s) NOT fully exercised or NOT PROVEN` | 3 | 1 s |
| 3 | the `cdrom.c` line 166 nop, same call | the window's effect | `[old] PARTLY cdrom.c dwReset (0/1 code lines ran) ... never ran: 0x80104d00`: `dwReset` runs when a game starts, before the `go()` window, so it is now NOT EXERCISED (a false NOT PROVEN, section 11); the line-166 nop can no longer be PROVEN | 3 | 1 s |
| 4 | a nop on `cdrom.c` line 1660 (`*((u32*)subqPos) = ...` in `cdrReadInterrupt`, commit made by `mk_tw8b.py hot`), same call | EXERCISED (old side) | `[old] EXERCISED cdrom.c cdrReadInterrupt (1/1 code lines ran)`; the new side is NOT PROVEN only because `--new-cov` was not given | 3 | 1 s |
| 5 | `sdl_feed` late publish, gate runs only | DIFFER on `drv` | not run: stopped after case 1 (the instructions say to stop when case 1 is not PROVEN); `TW8_late.dol` is built | | |

Findings. (1) The cov reference of `b224a7a9` took another guest path than the gate run, in `drv` only, at the audio first-drop vblank of game 5. The gate run's `perf.log` has five "first drop" lines (games 5, 8, 12, 15, 16 at vblanks 94, 28, 24, 54, 68, the same as live7), the cov run has none: a cov build runs at 0.05 to 0.35 of real time, so its ring never fills, while the gate chain feeds faster. Since audit 8 `drv` mixes the ring indexes, so a drop (which stops a feed early) changes `drv` and the refcheck refuses the reference. Until the cov run drops the same frames (or the refcheck ignores the drop-caused `drv` difference after the first-drop line, or the cov preset paces like the gate), no `_cw_` store binds and PROVEN is not reachable with `ABC_BASE_COV=1`. (2) The window turns the `dwReset` nop of earlier live runs into NOT PROVEN, as designed (case 3); the earlier "PROVEN reachable" demo needs a nop on a line that runs inside `go()` (case 4's line). (3) `Logo.cpp` line 305 has no instructions in the table at all (the `GX_Color1x8` line is inlined): NOT PROVEN either way.

### Audit 10 / live9 (2026-11-22, `.runs/live9/`): lossless feed, pinned ratio, and the first PROVEN with `ABC_BASE_COV=1`

Commits `ed5a9831` (gate and cov builds feed the audio ring losslessly and pin the rate control), `49ed7812` (`abcmp` refuses PROVEN on a feed-timeout marker), `ae3482bf` (`cov_gate`: lines the gate builds bypass are
reported as bypassed; self-test block "audit 10"). Details in `.runs/notes/handoff_live9.md`.

What changed and why. Live8 found that the cov reference took another guest path than the gate run, in `drv` only: the audio ring dropped frames in the fast gate chain and not in the slow cov chain, and a drop changes
`drv`. The fix removes the cause, not the symptom. In builds with `PERF_PROF_VSIG3` (gate and cov) a full ring makes the emulation thread wait (`perf_feed_stall`: `usleep(500)` in a loop, at most 3 s of Wii time) until the
consumer has freed room, so no frame is dropped whatever the host speed. The consumer is the SDL audio thread (woken by the AI DMA) or the AESND callback (an interrupt); both run while the feeding thread sleeps. The ring holds 12,000
frames and one feed is at most 576, so the wait cannot deadlock. (Superseded by "Audit 10 fixes" below: the rate path no longer runs at all in those builds.) The rate control read the ring occupancy (host speed) and is now pinned to 0 ppm under `PERF_PROF_VSIG3` (the chains ran `SoundRateControl=0` anyway), and so is the
tempo pull-back. A feed that still times out is logged ("audio: feed timeout at vblank V"), recorded as a marker frame (kind 3, hash `0xBAD0F00D`) and `abcmp` refuses PROVEN on it. `cov_gate` lists `ratectl.c` (whole file),
`sdl_busy` and `cube_busy` as bypassed in gate builds (a change there cannot show in the record and is reported as such, NOT PROVEN).

Light and release builds. Every C hunk of `ed5a9831` sits inside `#if PERF_PROF_VSIG3` except the `#include <unistd.h>` and a local `tempo_pull` variable in `DF_SPUasync` that has the same value as the old condition. Checked
three ways: (1) a light build of `2ec47d3d` (before) and one of the tree at `ed5a9831` (after) give DOLs of the same size that differ in 76 bytes, all of them the build temp-dir hash in `__FILE__` strings (`wiistation-build-<hash>`,
one per worktree) and four `__TIME__` bytes (`HH:MM:SS`); after replacing the hash the only differences are those 4 time bytes. (2) `powerpc-eabi-nm` on the light ELF finds no `perf_feed_stall` (the function is static to the gate path
and inlined, so a gate ELF shows no symbol either: the positive control is the string "audio: feed timeout", present once in the gate ELF and absent from the light and the release ELF). (3) the hunks are guarded by the same macro the
gate and cov presets alone define (`scripts/build.sh` lines 167 and 177).

Determinism of the gate record (the same gate DOL `A10_gate.dol`, `ref_gate2.txt`, `--fast --secs 3000 --env XFB_RAM=1 --set FPS=0`, two chains one after the other, `.runs/live9_A` and `.runs/live9_B`): both `VERDICT OK`, rc=0,
30 games. `cmp` of all 30 `vsig_NN.bin` and all 30 `frm_NN.bin`: 60 of 60 identical. Neither `perf.log` has a "first drop" or a "feed timeout" line (live7 had five "first drop" lines in each run). Guest `wall_us` sum 567.0 s in both.

| # | Case | Revs | Expected | RESULT | Exit | Refchecks | First difference | Guest wall_us sum (30 games) / wall time |
|---|---|---|---|---|---|---|---|---|
| 1 | `ABC_BASE_COV=1 ABC_NEW_COV=1 abcheck A10_gate.dol TW9_hot.dol` (nop on `cdrom.c` line 1660, `cdrReadInterrupt`, runs inside `go()`) | BASE `ed5a9831210b`, NEW `258c9859c7b8` | PROVEN | `SAME 30 games`, `COVERAGE: every changed line with code ran in the reference set`, `RESULT: PROVEN` | 0 | `abcmp.py --refcheck <store>/bins <gate run>` by hand on both new `_cw_` stores: `ok` and `ok` (exit 0 each) | none | gate runs 567.0 s each; cov runs 2614.1 s each; about 31 min in all (two cov builds and two cov chains) |
| 2 | `abcheck A10_gate.dol TW9_late.dol`, no cov flags (`sdl_feed` publishes `iWritePos` one frame late) | BASE `ed5a9831210b`, NEW `20399fcec6a5` | DIFFER on `drv` | `DIFFER first at game 1 (Frogger (USA) [PBP]/Frogger (USA).pbp) vblank 1: drv hash (audio driver output)`; all 30 games: state same, first difference `drv@1`, frames same; `COVERAGE ... NOT PROVEN` (`sdl_feed`, new side not measured) | 1 | none (no cov) | game 1, vblank 1, `drv` | gate runs: base run reused from case 1, new run 566.9 s; 5.6 min (335 s) |

The hot nop was PROVEN with both stores made fresh in this run: `C:/wiistation-lib/cov/ed5a9831210b_cw_ref_gate2_2d9203107060d1cd` and `C:/wiistation-lib/cov/258c9859c7b8_cw_ref_gate2_2d9203107060d1cd`. Neither the gate nor the cov runs
have a "first drop" or "feed timeout" line (the cov chains ran in real time, about 0.2 of Wii speed, the gate chains in `--fast` mode: the two modes now take the same guest path). The late publish changes `drv` from the first vblank in every game; nothing else in the record differs (state and frames are the same in all 30 games), which is the point of `drv`. Throw-aways were built in `ws-test-method-b` (`build9.sh`; `hot` 126 s, `late` 90 s, head equals the wanted commit, tree clean).

Self-tests at `ae3482bf`: `cov_gate_selftest.py` 290 ok, 0 FAIL ("all cases behave"); `abcmp_selftest.py` 132 ok, 0 FAIL; `abcheck_selftest.py` 113 ok, 0 FAIL (3 runs in a row after the lock fix below, 113 each; before the fix 2 of 4 runs failed with 4 FAIL lines). One expectation was stale, not a tool bug: case "D: line 166 is in dwReset"
expected exit 0, but since audit 9 the self-test's default reference is a windowed `_cw_` store, where `dwReset` (it runs when a game starts, before the `go()` window) is PARTLY and the exit is 3. It fails the same way at `2ec47d3d`
(checked in a temporary worktree against the same store: `[old] PARTLY cdrom.c dwReset (0/1 code lines ran) ... never ran: 0x80104d00`) and passes against the older unwindowed store `403b36c94164` (exit 0). The case is about the function
name, so it now expects 3 for a windowed reference and 0 for an unwindowed one. The 20 other failures of the first run were new cases that looked for the reason text, which the print loop did not print (fixed). The self-tests must run one at a time and with no chain running.
`abcheck_selftest.py` seemed to stall at the same case (47 ok) in two runs; that was output buffering, not a hang (found by audit 10's audit): its log stayed at 8,416 bytes (just past Python's 8 KB buffer for a redirected stdout) and the run then finished with 113 ok, 0 FAIL. Run the self-tests with `python -u` (unbuffered) so a log shows the progress.

Tool bug found by `abcheck_selftest.py` and fixed (`wsx.sh`, `cov_lock_take`): the case "two makers on one stale lock" failed in 2 of 4 runs, and with it the later case "a worktree for BASE was made", because a lock without a PID was left in
`$COV_LIB/.making` (log line "another one is being made ... Windows PID not written yet"). A stale lock (owner PID gone) was taken over by moving the lock folder away; a second maker could move the first maker's NEW lock (no PID yet) away and give it back
without the PID, and the first maker's PID write failed unnoticed. Both makers refused and the lock stayed behind. A false NOT PROVEN, never a false PROVEN, but it blocks every later maker until someone removes the folder. Now the right to replace a dead
lock is the atomic folder `.making.takeover` (one taker at a time; the lock is only replaced if it still holds the PID that was seen dead), and a failed PID write releases the lock and says so.

Local second review (`llm_review_diff`, `muse-glimmer:30b`) of the `cov_gate.py`, `cov_gate_selftest.py` and `abcmp.py` diffs: 0 findings each (response ids `705a2b6c7058`, `0cbcae78b2ad`, `57dad7d22605`). The C diff review of `ed5a9831` had 3 findings, all false. The `wsx.sh` lock diff: 0 findings (`6b960f33320e`); the race above was found by the self-test, not by the review.
Open: a `stop == 1` early return in `SOUND_FillAudio` (the SDL callback) does not drain the ring; no feed timeout occurred in any of the runs above, so it was not changed.

### Audit 10 fixes (2026-11-22, `.runs/a10fix/`): the rate path does not run in gate and cov builds; takeover without a folder to leave behind

The audit of the audit-10 work found one blocker and two should-fix items. Commits: `3ba22d25` (C), `e5a1f663` (`cov_gate.py` and its self-test), `0b0379ef` (`wsx.sh`), `296c1aca` (self-tests), `e2e1eeda` (the buffering note above).

1. Blocker, a false PROVEN. The gate and cov builds pinned the rate control by having `ratectl_update` return 0, but `resample_set_ppm(0)` still RAN inside the coverage window on every `SOUND_FillAudio`, so its lines counted as exercised, and a change to its math (a sign flip, a clamp, the auditor's probe: `ppm` doubled in line 69) did nothing at 0 ppm: identical records, EXERCISED, PROVEN. The `ppm` lines of `cube_feed` (`resample_set_ppm(ppm)`, the `hz` line) had the same problem. In release `SoundRateControl` defaults ON, so such a bug ships.
   Fix at the cause: code whose only input is host speed must not run at all in those builds, so that coverage tells the truth. Under `PERF_PROF_VSIG3` (a) `sdl.c` `sdl_callback` and `cube.c` `cube_feed` no longer call `ratectl_update` / `resample_set_ppm` (and `cube_feed` skips the voice-frequency write; `cube_init` sets the frequency at start), (b) `ratectl_update` is not built (a call added there fails to link), (c) the SoundTempo pull-back in `DF_SPUasync` is compiled out instead of `tempo_pull = 0`. The converter keeps the `step` that `resample_reset` gave it (`SINC`), the same value `resample_set_ppm(0)` computed, so the record is unchanged. What else has only a pinned input in gate builds (graph: `trace_path` from `ratectl_update`, `resample_set_ppm`, `busy`): `sdl_busy` and `cube_busy` (the queue depth; their only readers are the perf timeline and the pull-back) stay listed in `BYPASSED`; `resample_active` does not depend on host speed. A changed line in a compiled-out block carries no instructions, so a cov store made at the new base says NOT PROVEN for it, and `resample_set_ppm` (which still exists in the build) never runs: NOT EXERCISED.
   `cov_gate.py` keeps the lists as the backstop for bases made before this change (their cov stores still show those lines as run code): `BYPASSED["src/plugins/dfsound/resample.c"] = {"resample_set_ppm"}`, and `BYPASS_RE` gains `ppm`, `resample_set_ppm`, `voice_rate`, `AESND_SetVoiceFrequency`. Self-tests: a math change in `resample_set_ppm` is NOT PROVEN; ppm lines of `cube_feed` (`ppm * 2`, the `hz` line) are NOT PROVEN while a recorded store next to them stays PROVEN; the wiring check now looks for the `#if !PERF_PROF_VSIG3` guards.
2. Should-fix, a stale lock for ever (`wsx.sh`, `cov_lock_take`). The takeover was guarded by a `.making.takeover` folder that nothing but the taker's own `rmdir` removed: a maker killed between its `mkdir` and its `rmdir` blocked every later takeover ("was taken over by another maker just now"). The folder is gone, not patched: a PID in it would only move the question to the PID-less moment before it is written, and clearing a dead guard needs a guard of its own. Now the right to replace a dead lock is the rename itself, `mv -T .making .making.dead.<PID>.<mtime of its pid file>`. `mv -T` renames only to a name that is free (onto a non-empty folder it fails) and the name belongs to that one dead lock, so of several makers that saw it exactly one wins, and a slow maker with an old view cannot move the winner's NEW lock (its name differs, or the grave is taken). The two-maker race of `ff0dfccd` (both makers winning, each with a name of its own) cannot recur in the form it had: there is no name of the taker's own. (Audit 11 found the same failure by another way: the winner's own grave was pruned when the dead lock was more than a day old, so a slow maker's `mv` could succeed; see "Audit 11 fixes".) A maker killed after the rename leaves a grave and no lock: the next maker's plain `mkdir` succeeds. A grave is never reused (the mtime tells two dead locks of one reused PID apart) and graves older than a day are pruned. A grave that holds another PID than the one seen (the lock was replaced while the maker looked) is put back. Residual: a manual `rm -rf .making` between a slow maker's read and its `mv` can let it move a NEW lock; it then checks the PID in the grave and puts it back (two makers would have to race inside that put-back).
   Checked by reproducing the leftover with the old and the new function (a dead lock and a leftover `.making.takeover` folder): old `rc=2` "taken over by another maker just now", new `rc=0`.
3. Should-fix, vacuous assertions (`abcheck_selftest.py` 309, 362). They looked for `.making.stale.*` (the method before last), which nothing creates, so they could not fail. Now: after a takeover exactly one grave exists and no `.takeover*` or `.stale.*` name; after the two-maker race exactly one grave (one winner). New cases: a leftover `.making.takeover` folder of a killed taker does not block; a grave and no lock (killed after the rename): the next maker builds; an old grave of the same PID and another mtime does not block; the grave of this very dead lock exists: refused and the lock is left alone (a real grave holds the moved lock, so the test's grave holds a pid file: a rename onto an EMPTY folder would succeed).
4. Minor, the `wsx.sh` comment that still said takeover is by `mv`: rewritten with the above.
5. Minor, the note about `abcheck_selftest.py` "stalling at 47 ok" repeated "and with no chain running" and gave no cause: it was output buffering (log stuck at 8,416 bytes, just past Python's 8 KB buffer for a redirected stdout, then the run finished 113 ok, 0 FAIL). The three self-tests now set `sys.stdout.reconfigure(line_buffering=True)`, so a log shows progress without `python -u`.
6. Minor, `BYPASS_RE` `CUBE_BUFFERS` also matches the recorded ring-index lines (`cube.c` `ring[filled % CUBE_BUFFERS]`, the `perf_drv_u32` line). Left as it is and documented in the comment above the list: taking it out would let a rewritten ring-full test that has no `cube_queued` call through (a false PROVEN), and the regex cannot tell the two uses apart without parsing. The noise is a false NOT PROVEN for a behavior-preserving edit of those two lines; a behavior-changing one shows as DIFFER on `drv`.
7. The `stop == 1` early return in `SOUND_FillAudio` (the SDL callback; a feed into a full ring while stopped would wait 3 s and record a marker: a false NOT PROVEN only). Checked: `grep -c "feed timeout\|first drop"` on `perf.log` of the chain below: 0 (and 0 in `.runs/live9_A`). Not changed.

Determinism: the new gate DOL (`.runs/dols/A10b_gate.dol`, tree at `3ba22d25`) on `ref_gate2.txt` with the options of `.runs/live9_A` (`--fast --secs 3000 --env XFB_RAM=1 --set FPS=0`), run `.runs/a10fix_A`: `VERDICT OK`, rc=0, 30 games; `cmp` of all 30 `vsig_NN.bin` and all 30 `frm_NN.bin` against `.runs/live9_A`: 60 of 60 identical (`vsig` holds the `drv` hash, so the audio driver record is the same). Self-tests at `296c1aca`, one at a time: `cov_gate_selftest.py` 299 ok, 0 FAIL; `abcmp_selftest.py` 132 ok, 0 FAIL; `abcheck_selftest.py` 121 ok, 0 FAIL.
Local second review (`llm_review_diff`, `muse-glimmer:30b`): the C diff (`a3d991a66ea0`), `cov_gate.py` (`34ef25d179ae`), `wsx.sh` (`e2f5ed4572f1`), `abcheck_selftest.py` (`539d77e5e5c6`): 0 findings each.

The auditor's probe, repeated after the fix. Real cov store for the new base: `C:/wiistation-lib/cov/e2e1eeda2228_cw_ref_gate2_2d9203107060d1cd` (`wsx.sh covbase` at `e2e1eeda`, 30 games complete, no "feed timeout" or "first drop" in its `perf.log`). Throw-away commit `210851a4e2ac69c445e9637689b2425dbe1f2a54` (a dangling commit on top of `e2e1eeda`, no branch): line 69 of `src/plugins/dfsound/resample.c` doubles ppm (`1000000 + 2 * ppm`). `python scripts/cov_gate.py e2e1eeda 210851a4e2ac69c445e9637689b2425dbe1f2a54 --base-cov <store> --repo .` (output `.runs/a10fix/probe_cov_gate.txt`):
```
  [old] NOT PROVEN    src/plugins/dfsound/resample.c  resample_set_ppm  (0/0 code lines ran)  bypassed in gate builds: the feed is lossless and the ratio pinned (1 changed line(s)
  [new] NOT PROVEN    src/plugins/dfsound/resample.c  resample_set_ppm  (0/0 code lines ran)  bypassed in gate builds: the feed is lossless and the ratio pinned (1 changed line(s)
COVERAGE: 2 changed function(s) NOT fully exercised or NOT PROVEN: an identical A/B does not prove them   (rc=3)
```
The same with the backstop switched off (`BYPASSED` and `BYPASS_RE` emptied; output `.runs/a10fix/probe_cov_gate_nobackstop.txt`), i.e. what coverage alone says: `[old] NOT PROVEN src/plugins/dfsound/resample.c resample_set_ppm (0/0 code lines ran) lines with no instructions: 69`: the function is never called in the build, so the linker drops it and line 69 has no code in the store. Before the fix the same probe said `[old] EXERCISED`.

### Audit 11 fixes (2026-11-22): the winner's grave, the pinned ratio read by gate builds, a resampler test, a stricter wiring check

Audit 11 found no false PROVEN. Five should-fix items remained; all were checked real.

1. Lock takeover (`wsx.sh`, `cov_lock_take`). After `mv -T .making .making.dead.<PID>.<mtime>` and the new `mkdir .making`, the prune `find ... -name '.making.dead.*' -mtime +0` also deleted the grave the maker had just made when the dead lock was more than a day old (`mv` keeps the folder's mtime). A slow second maker with the same view then computed the same grave name, its `mv -T` succeeded (the name was free again) and it moved the winner's live lock: the PID-less lock of `ff0dfccd` again, by another way. The comment above the function was also wrong: it said a slow maker's name "differs"; the move always starts from `.making` whatever lock stands there, so only an EXISTING grave protects the winner.
   Fix: two lines. After the move the grave is touched (`touch "$g"`), so it ages from the takeover and not from the dead lock's mtime; and the prune never takes the maker's own grave (`! -path "$g"`). Each alone protects an aged lock in the tested paths; both stay (the second covers the moment before the `touch`). The comment now says what protects what. The "cannot recur" claims in "Audit 10 fixes" are qualified.
   Replay, the auditor's `demo1.sh` (maker A runs the real `cov_lock_take`; maker B resumes with its old view and runs the same `mv -T`), before and after:
   ```
   before: [fresh] A rc=0 ... graves=1        [fresh] B's mv refused (grave taken)
           [old]   A rc=0 ... graves=0        [old]   B's mv MOVED A's live lock into .../.making.dead.4194300.1795235074 (lock present: no)
   after:  [fresh] A rc=0 ... graves=1        [fresh] B's mv refused (grave taken)
           [old]   A rc=0 ... graves=1        [old]   B's mv refused (grave taken)
   ```
   (`demo2.sh` inlines the old steps instead of calling the function, so it still prints the old worst case; the case below replaces it.)
2. The pinned ratio is still consumed (`src/plugins/dfsound/resample.c`: `phase += st` in `run()`, `st = step;` in `resample_feed`). In gate builds `step` is always `SINC`, so `phase += SINC` (rate control off in a release build) gives the same gate record; it was NOT PROVEN only by the per-block rule (PARTLY), by luck. Now by rule: `cov_gate.py` `BYPASS_FILE_RE = {"src/plugins/dfsound/resample.c": \b(st|step)\b}`, per file so it hides no other `st`. A changed line (either side) that names `st` or `step` in `resample.c` is NOT PROVEN "bypassed in gate builds: the feed is lossless and the ratio pinned". It also catches a change of the declaration, `resample_reset`'s `step = SINC;` and the call that passes `st` on: a false NOT PROVEN for a behavior-preserving edit there, never a false PROVEN. Self-tests (`cov_gate_selftest.py`): the auditor's probe (`phase += st` to `phase += SINC`), `st = step;` to `st = SINC;`, the call, a deleted line, without `--new-cov`; controls: another line of `resample.c` PROVEN, a longer name (`stx`) is no member, the same lines in another file are no member; the real `resample.c` still holds the lines the rule is for. With the rule emptied (mutant) 5 of those cases FAIL: the four with `--new-cov` then end `rc=0`, PROVEN (a false PROVEN at the toy level), the fifth `rc=3` for another reason.
   Since the A/B tool can never prove rate behavior, a host test now does: `tests/resample_test.c` (run by `tests/menu_engine/run.sh`, plain `clang`) `#include`s the real `resample.c` and, for Hold, Linear and Cubic, feeds 441,000 input frames at a ppm that is not 0: ppm 0 gives 480,000 output frames; +1000/+5000/+25000 ppm give fewer, by 1/(1+ppm/1e6) (`resample.h`: "Positive plays faster"), -1000/-5000/-25000 give more; ppm beyond +-25000 (also INT_MAX, INT_MIN) equals the limit; `resample_reset` returns to nominal; the count does not depend on how the input is cut (blocks of 1, 777, 4096). `phase += SINC`, `st = SINC`, a wrong clamp or a wrong phase carry each fail it (36, 36, 6 and 33 failed checks in scratch runs).
   The test found a real latent bug at once. The guard in `resample_set_ppm` was +-50000, but the output buffer holds 576 frames per 512 input frames, which is enough only down to about -32500 ppm: below that `run()` stopped at `max_out` with the phase still below 1 and `phase -= 0x10000` wrapped, a corrupt stream (4096 output frames for 441,000 input frames at -50000). The controller's own authority is +-5000, so no release build reaches it; the guard was wrong all the same. The guard is now `PPM_LIMIT 25000` with a compile-time check (`resample_chunk_holds_ppm_limit`) that a chunk fits the buffer at the slowest ratio the limit allows. This changes `resample_set_ppm` (not called in gate builds, bypassed by the list) and a typedef, nothing a gate build runs, so no gate chain was run for it.
3. Self-tests (`abcheck_selftest.py`). Deleting the put-back branch gave 0 FAIL and no case aged a dead lock. New cases, each run against the fixed code and against a mutant (scratch clone, `mut` = the change named):
   - an aged dead lock (`os.utime` two days back on the folder and the PID file) is taken over, and its grave is still there afterwards;
   - the two-maker race on an aged lock: the slow maker is simulated by the first maker's own build command (it runs while the first holds the lock) doing the slow maker's `mv -T .making <the grave name>`; the case fails if that `mv` succeeds (a marker file);
   - the put-back: a `tasklist` stand-in on PATH replaces the lock by a live maker's exactly between the PID read and the move; the maker must refuse, put the lock back (its PID file intact, no grave) and say so.
   Results (`abcheck_selftest.py`, the lock block): fixed code 0 FAIL. Original `wsx.sh` (`c9a8175b`): FAIL on "its grave is NOT pruned by the maker that made it" and on "the lock was not moved". Prune-all mutant (no `touch`, no `! -path`; the old behavior): the same two FAIL. No-put-back mutant (the `if [ "$(cat "$g/pid")" != "$w" ]` branch deleted): FAIL on "the lock was replaced by a live maker's while we looked" and on its lock check. Mutants without only the `touch`, or without only the `! -path`: 0 FAIL, as designed (each protects alone).
4. Docs: the How-to list of bypassed names now has `resample_set_ppm` (function), `ppm`, `voice_rate`, `AESND_SetVoiceFrequency` and the `step`/`st` rule of `resample.c`; the "Known limits" text that said `ratectl_update` returns 0 ppm and the pull-back never acts is marked superseded, like the one in "Audit 10 / live9".
5. Wiring check (`cov_gate_selftest.py`). The regex accepted an `#else` between the guard and the call and tested one occurrence. Now `vsig3_sites` walks the file with a stack of `#if`s (comments removed by `code_view`): every `ratectl_update(`, `resample_set_ppm(`, `AESND_SetVoiceFrequency(voice, hz)` (the init call is not a rate-path call) and `iTempo` line of `sdl.c`, `cube.c`, `dfspu.c` and `ratectl.c` must be inside the FIRST branch of an `#if !PERF_PROF_VSIG3` (alone on its line: `|| X` is no guard), and each name must be found at least once. Self-tests of the walker: control, nested `#if`, and reported unguarded: no guard, after the `#else`, after an `#elif`, after the `#endif`, in `#if PERF_PROF_VSIG3`, `|| X`, a second call outside. Mutant on the real source (scratch clone): the `cube.c` guard followed by an `#else` right away: the wiring check FAILs and names `src/plugins/dfsound/cube.c` and its `ratectl_update(` line (the other 5 sites pass); 293 other cases ok before the run was stopped.

Self-tests at the code commits `351fcbe4`, `97f77137`, `c089e6b6`, one at a time, `python -u`, no Dolphin running: `cov_gate_selftest.py` 320 ok, 0 FAIL; `abcheck_selftest.py` 127 ok, 0 FAIL (full run, before a last tidy of one cleanup loop in the test); `tests/resample_test.c` 0 checks failed. The final `abcheck_selftest.py` and `abcmp_selftest.py` re-runs at `c089e6b6` were still going when this was written: their counts are in the report of the run, not here.

### Audit 12 fixes (2026-11-22/23): `resample.c` as a whole file, a lock built whole, a token walker

Audit 12 found no false PROVEN on the code as built. Five findings remained; all were checked real. No audit 13 (agreed with Monty): the limits below are documented, not chased.

1. `src/plugins/dfsound/resample.c` is bypassed as a whole file (`cov_gate.py`, `BYPASSED["src/plugins/dfsound/resample.c"] = None`; the per-name `BYPASS_FILE_RE` of audit 11 is gone). The audit's mutants changed the output bound (`n < max_out` to `n < 560`) and hard-coded the chunk size (527); neither names `st` or `step`, so the name rule let them through as PROVEN. The code is rate-dependent: an identical A/B cannot show it, because the gate build pins the ratio. The status line now says so: "rate-dependent code: an identical A/B cannot prove it, its check is tests/resample_test.c". `tests/resample_test.c` can be built on its own (`#ifndef RESAMPLE_SRC` include hook) and `tests/menu_engine/run.sh` feeds it four mutants (`n < 560`, chunk 527, `phase += SINC`, `st = SINC`); the run fails if one of them passes (12, 12, 36 and 36 failed checks).
2. Lock (`scripts/wsx.sh`, `cov_lock_take`). The lock is built whole, with the maker's PID in it, under `.making.new.<PID>`, and renamed into place with `mv -T` (atomic; it fails when the target is not empty). So a lock can no longer stand without a PID for a moment, and a PID-less, garbage-PID or empty `.making` is a leftover: an empty one is replaced by the rename, the others go to a grave `.making.dead.none.<mtime>`. Temp folders of dead PIDs, and any older than a day, are pruned.
3. Residue, accepted. A maker killed between the `mv` and the `touch` of its grave leaves a grave with the old mtime that a later prune may take. It needs a second maker that stalls across two lock lifetimes, and the put-back check still follows. Not removed; documented in the comment of `cov_lock_take`.
4. Wiring walker (`cov_gate_selftest.py`, `vsig3_sites`). It reads tokens (`\bname\b`, so `ratectl_update (x)` and a call split over lines count), joins backslash continuations, follows `#define` aliases to a fixed point, and treats any use of `AESND_SetVoiceFrequency` except `(x, voice_rate)` as a rate-path call. The old walker missed a call with a space, a split call, a pointer taken, a macro alias, and 3 of 4 AESND variants. Limits (in its docstring): a pointer or macro copied inside the guard and used outside, token pasting, and wrappers in other files. The `BYPASS_RE` backstop still covers changed lines.
5. Counts: `abcheck` 127 ok / 0 FAIL and `abcmp` 132 ok / 0 FAIL at `d78c3b83` (earlier counts, before this audit's changes). Final self-tests at `6fc00c4a` (code unchanged since; one at a time, `python -u`, no Dolphin running; wall time of this run, the PC not throttled this time): `abcheck_selftest.py` 139 ok / 0 FAIL, 512 s; `abcmp_selftest.py` 132 ok / 0 FAIL, 32 s; `cov_gate_selftest.py` 333 ok / 0 FAIL, 256 s (the reference stores were already made); `tests/menu_engine/run.sh` rc=0 (the resample test and its four mutants: 12, 12, 36 and 36 failed checks), 24 s.

Self-test filters added so a mutant run costs minutes: `SELFTEST_ONLY=a12resample|a12wiring` for `cov_gate_selftest.py`, `ABST_ONLY=lock` for `abcheck_selftest.py`.

Mutant runs (scratch clone, one change per run, driver `a12/mutants.py`, this machine, throttled CPU; `ok` and `FAIL` count cases; the text after FAIL is the cut-off case name). `lock_fixed_code` and `wire_real_source` are the unchanged code and must show 0 FAIL; every mutant fails at least one case:

```
lock_fixed_code            rc=0  828 s  ok=44 FAIL=0
wire_real_source           rc=0   88 s  ok=21 FAIL=0
lock_old_wsx               rc=1  203 s  ok=3 FAIL=3
      FAIL: a lock with no PID in it (a leftover: no maker can be in the middle of making one): taken over, not refused for ever rc=5 RESULT: SAME, NOT PROVEN (ne
      FAIL: ... the build ran and the lock is released
      FAIL: ... the leftover is in a grave (.making.dead.none.<mtime of the folder>)
lock_no_temp_prune         rc=1 1236 s  ok=42 FAIL=2
      FAIL: ... the folder of the dead PID is pruned, the live maker's is left alone, the lock is released
      FAIL: ... pruned
lock_pidless_is_live       rc=1  152 s  ok=3 FAIL=3
      FAIL: a lock with no PID in it (a leftover: no maker can be in the middle of making one): taken over, not refused for ever rc=5 RESULT: SAME, NOT PROVEN (ne
      FAIL: ... the build ran and the lock is released
      FAIL: ... the leftover is in a grave (.making.dead.none.<mtime of the folder>)
lock_no_put_back           rc=1  580 s  ok=31 FAIL=2
      FAIL: the lock was replaced by a live maker's while we looked: put back, refused, the live maker's lock is intact rc=5 RESULT: SAME, NOT PROVEN (new-side co
      FAIL: ... the live maker's lock (its PID file) is back where it was, in no grave
lock_prune_own_grave       rc=1  849 s  ok=42 FAIL=2
      FAIL: ... its grave is NOT pruned by the maker that made it (it protects the maker's lock from a slow second maker)
      FAIL: ... and the lock was not moved (the slow maker's mv found the grave)
cg_resample_not_whole      rc=1  236 s  ok=4 FAIL=11
      FAIL: bypass whole file: resample.c, `phase += st` -> `phase += SINC` (rate control gone in release, the gate record the same): NOT PROVEN, the real check i
      FAIL: bypass whole file: resample.c, the output bound `n < max_out` -> `n < 560` (audit 12): NOT PROVEN, the real check is named rc=0  ['COVERAGE: every cha
      FAIL: bypass whole file: resample.c, the chunk size hard-coded to 527 (audit 12): NOT PROVEN, the real check is named rc=0  ['COVERAGE: every changed line w
      FAIL: bypass whole file: resample.c, `st = step;` -> `st = SINC;`: NOT PROVEN, the real check is named rc=0  ['COVERAGE: every changed line with code ran in
      FAIL: bypass whole file: resample.c, the call that passes st on: NOT PROVEN, the real check is named rc=0  ['COVERAGE: every changed line with code ran in t
      FAIL: bypass whole file: resample.c, a refactor that touches no rate name (`n++` -> `n += 1`): NOT PROVEN, the real check is named rc=0  ['COVERAGE: every c
      FAIL: bypass whole file: resample.c, a line of a function that has no rate name at all (`return n;` -> `return n + 0;`): NOT PROVEN, the real check is named
      FAIL: ... a line deleted (old side)                                        rc=0  ['COVERAGE: every changed line with code ran in the reference set']
      FAIL: ... a line added (new side)                                          rc=0  ['COVERAGE: every changed line with code ran in the reference set']
      FAIL: ... without --new-cov too                                            rc=3  ['COVERAGE: 1 changed function(s) NOT fully exercised or NOT PROVEN: an ide
      FAIL: BYPASSED: src/plugins/dfsound/resample.c is listed as a whole file, with a note that names its real check
cg_no_note                 rc=1   48 s  ok=4 FAIL=11
      FAIL: bypass whole file: resample.c, `phase += st` -> `phase += SINC` (rate control gone in release, the gate record the same): NOT PROVEN, the real check i
      FAIL: bypass whole file: resample.c, the output bound `n < max_out` -> `n < 560` (audit 12): NOT PROVEN, the real check is named rc=3  ['COVERAGE: 2 changed
      FAIL: bypass whole file: resample.c, the chunk size hard-coded to 527 (audit 12): NOT PROVEN, the real check is named rc=3  ['COVERAGE: 2 changed function(s
      FAIL: bypass whole file: resample.c, `st = step;` -> `st = SINC;`: NOT PROVEN, the real check is named rc=3  ['COVERAGE: 2 changed function(s) NOT fully exe
      FAIL: bypass whole file: resample.c, the call that passes st on: NOT PROVEN, the real check is named rc=3  ['COVERAGE: 2 changed function(s) NOT fully exerc
      FAIL: bypass whole file: resample.c, the ppm math of resample_set_ppm (audit 10's probe): NOT PROVEN, the real check is named rc=3  ['COVERAGE: 2 changed fu
      FAIL: bypass whole file: resample.c, a refactor that touches no rate name (`n++` -> `n += 1`): NOT PROVEN, the real check is named rc=3  ['COVERAGE: 2 chang
      FAIL: bypass whole file: resample.c, a line of a function that has no rate name at all (`return n;` -> `return n + 0;`): NOT PROVEN, the real check is named
      FAIL: ... a line deleted (old side)                                        rc=3  ['COVERAGE: 1 changed function(s) NOT fully exercised or NOT PROVEN: an ide
      FAIL: ... a line added (new side)                                          rc=3  ['COVERAGE: 1 changed function(s) NOT fully exercised or NOT PROVEN: an ide
      FAIL: ... without --new-cov too                                            rc=3  ['COVERAGE: 2 changed function(s) NOT fully exercised or NOT PROVEN: an ide
wire_cubeOff               rc=1   16 s  ok=20 FAIL=1
      FAIL: gate builds: every mention of the rate path (ratectl_update, resample_set_ppm, the voice-frequency write, the SoundTempo pull-back) is in the first br
wire_sdlOff                rc=1   14 s  ok=20 FAIL=1
      FAIL: gate builds: every mention of the rate path (ratectl_update, resample_set_ppm, the voice-frequency write, the SoundTempo pull-back) is in the first br
wire_cubeElse              rc=1   20 s  ok=20 FAIL=1
      FAIL: gate builds: every mention of the rate path (ratectl_update, resample_set_ppm, the voice-frequency write, the SoundTempo pull-back) is in the first br
wire_cubeSpaceCall         rc=1   26 s  ok=20 FAIL=1
      FAIL: gate builds: every mention of the rate path (ratectl_update, resample_set_ppm, the voice-frequency write, the SoundTempo pull-back) is in the first br
wire_sdlSplitCall          rc=1   40 s  ok=20 FAIL=1
      FAIL: gate builds: every mention of the rate path (ratectl_update, resample_set_ppm, the voice-frequency write, the SoundTempo pull-back) is in the first br
wire_cubeAlias             rc=1   94 s  ok=20 FAIL=1
      FAIL: gate builds: every mention of the rate path (ratectl_update, resample_set_ppm, the voice-frequency write, the SoundTempo pull-back) is in the first br
```

Reading the table: `lock_old_wsx` is the `wsx.sh` of `c9a8175b`; `lock_no_temp_prune`, `lock_pidless_is_live`, `lock_no_put_back` and `lock_prune_own_grave` each remove one rule of the new lock; `cg_resample_not_whole` restores the per-name rule, `cg_no_note` drops the note; the `wire_*` runs edit the real `sdl.c` or `cube.c` (guard off, an `#else`, a call with a space, a split call, a macro alias) and the wiring check names the site.

## Known limits (consolidated, 2026-11-23)

What an identical-A/B gate (`abcheck`: coverage, gate record, `abcmp`) cannot prove, and why. Where this text and an older section disagree, this one wins. A line in any of these places is reported NOT PROVEN or is outside the check; none of them can turn into a false PROVEN by the tool's own rules, but the tool cannot show them either.

- Rate-dependent audio code, all of `src/plugins/dfsound/resample.c` included. Gate and cov builds pin the ratio and feed the ring losslessly, so an identical A/B gives the same record whatever the rate code does. The check for it is a host test, `tests/resample_test.c` (run by `tests/menu_engine/run.sh`). The same holds for `ratectl.c`, `resample_set_ppm`, `ppm`, `voice_rate` and the voice-frequency write: they are bypassed by name and listed as bypassed.
- Host-side code (SDL, the Windows tools, the scripts): it never runs on the Wii, so no Wii record shows it. Host tests only.
- Code after the record (`AFTER_RECORD`: the copy-done rotation and what follows the last recorded vblank): the record is closed by then.
- Present in flight: a frame being presented when the record stops. It is counted per function (audit 9), but timing inside it is not shown.
- Code outside the coverage window, which is only the `go()` Execute loop: boot, loader, menu, message boxes, the file browser, `players.c`, game switches, end-of-game reports. A changed line there is a false NOT PROVEN, by design. It needs a menu walk (`wsx.sh menu`), a host test or the Wii.
- Dolphin only. Every gate run and every coverage store was made in Dolphin (`--fast`). There was no gate run on a real Wii: the cache, DMA timing and IOS of a real console are not covered.
- The accepted lock window: between the `mv` that takes a dead lock and the `touch` of its grave (see finding 3 above). It needs a stalled maker across two lock lifetimes.
- Walker limits (`vsig3_sites`, the wiring check): a rate-path pointer or macro copied inside the guard and used outside, token pasting, and wrappers in other files are not followed. The `BYPASS_RE` backstop covers changed lines only.
- CPU throttle. This PC throttles its CPU, so wall time varies from run to run. Compare guest `wall_us` (the guest's own clock in the record), never wall time. A timeout set from a wall time of one run can fail on another.
- Everything in "Known limits" of section 11 that is not repeated here still holds (texture-flip games, the 19 minute store per commit, the exact reference binding).
