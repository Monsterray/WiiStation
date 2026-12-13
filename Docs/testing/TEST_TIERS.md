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
3. **A measurement under the noise is reported, not judged; its correctness checks are judged** (`judge = "report"`).
   Only the measurement against a reference factor is reported: the `smb_ref` timing rules (a mount step's p90 over 2x
   the Wii's median, the 16 KB p90 over 1.5x, more than k extra silences) and the share-vs-card silence counts
   (run_verdict's audio rule, `smb_gol` and `smb_stream_ctr`). Everything else stays judged as in any test: the run's
   other CHECK reasons (an `#expect` line, a crash), `expect`, `needs_probes`, `same_cd`, `smb_crc`, an `smb_ref` round
   in error (S2 `smbmnt: ... errors=` above 0), and a missing line is NO-RESULTS. A report test that passed its checks
   and gave its measurement is REPORTED; one with no measurement at all (no `smb_ref`, no silence count) is NO-RESULTS.
   `smb_gol`'s rule (at most 1 more silence on the share) is under devwii's spread (4, 5, 8, 23 more, 2026-12-12).
   A rule just above the noise may instead run once more on a FAIL (`rerun_on_fail = true`): FAIL then PASS is
   PASS-RERUN, FAIL twice a FAIL, and the result names both runs (S5 `smb_stream`).
4. **A test must be able to fail.** Each judgment in `tests/test_tier_test.py` and `tests/run_verdict_honest_test.py`
   has its negative case.
5. **A run record is not a test.** A chain with a `#record` line (Docs/testing/CHAINS.md, "Investigation records") is
   refused in any test but `judge = "report"`: the manifest does not load (`problems`), so the runner does not start.

## Results

| Per test | Meaning |
|---|---|
| PASS | everything it names was there and right |
| REPORTED | a `judge = "report"` test: its correctness checks passed and it gave its measurement, which is printed (rule 3) |
| PASS-RERUN | a FAIL (`rerun_on_fail`) or a link-gate NO-RESULTS ("link too slow"), then PASS on the one rerun; both runs named |
| FAIL | a check failed (an `expect` line wrong, records differ, command exit 1, verdict CHECK or DIFFERS, build failed) |
| NO-RESULTS | the evidence is missing (no line of the kind, no verdict, probe off, record not full, timed out, a report test's measurement) |
| RAN | it ran and nothing was judged (no rule) |
| SKIP (reason) | not run: `--no-wii`, an area with no tests, a host-test skip |
| WII-LOST | the Wii did not come back (wii_run.py) |

The tier (`TEST <tier>: RESULT | 6 PASS, 6 REPORTED | N s`, the exit code of `wsx.sh test`):

| Tier result | Exit | When |
|---|---|---|
| FAIL | 1 | any FAIL, NO-RESULTS or WII-LOST (a report test's included) |
| PASS | 0 | every test PASS, REPORTED, PASS-RERUN or an allowed SKIP; in `release` only PASS and REPORTED (no SKIP, no PASS-RERUN: a release passes first time) |
| INCOMPLETE | 5 | otherwise: a RAN, a SKIP that is not allowed, a PASS-RERUN in `release` |

Exit 2 is a usage or manifest error. Output: `.runs/test_<tier>_<stamp>/summary.txt` and `summary.json` (one line per
test: result, seconds, reason, run folder), a log per test, and the DOLs the runner built (`dols/`).

`wsx.sh test rejudge .runs/test_<tier>_<stamp>` judges a finished tier's run folders again under today's manifest and
rules, with no build and no run, and writes `rejudge.txt` there (host tests, ab pairs and `cmd` tests keep their saved
result, marked "(saved)"). The area run `.runs/test_area_smb_1212_194304` was INCOMPLETE (6 PASS, 6 RAN) under the
old rule 3; rejudged it is PASS, 6 PASS, 6 REPORTED.

The runs' own verdicts (`run_verdict.py`, which `wsx.sh run` and `chain` now exit with: 0 OK or RAN, 1 CHECK or DIFFERS,
2 NO-RESULTS) feed this: a chain with no `#expect` or `# verdict:` line is **RAN**, not OK; a chain can ask for probe gates
with `# verdict: needs vsig`; under `--base` a frame or audio dump on one side only is NO-RESULTS.

## Tiers

| Tier | What | Seeded with |
|---|---|---|
| smoke | every commit | `host` (`tests/run_all.sh`), `smoke_chain` (smoke.txt, both games end), `boot_smoke` |
| area NAME | a change touches the area | `lc`: LC1 `lc_identity` (quick_gate on one gate DOL, LockedCache=0 vs 3, every per-vblank record equal, `lcdma: ok`, side A `lc: mask=0`), LC2 `lc_selftest_hw` (devwii and lrwii, `lcdma: ok` with qpeak>=1 qend=0 bad_words=0), LC3 `lc_frames_hw` (devwii, `lc_frames.txt`: a Spyro replay with LockedCache 0 then 3 in one boot, 4 `dump` lines each, every VRAM and TV-picture dump pair byte-identical, `lc: mask=0` and `lc: mask=3` both shown), LC4 `lc_mask` (host: the mask helpers, and `lc_configure()`/`lc_report()` from `lc.c` itself); `smb`: `smb_cache` (host), `smb_gol` (reported), S1 `smb_bytes` (Dolphin) and `smb_bytes_hw` (lrwii), S3 `smb_reconnect` and `smb_reconnect_hw`, S2 `smb_mount_timing` and S4 `smb_latency` (lrwii and devwii, reported), S5 `smb_stream` (lrwii) and `smb_stream_ctr` (lrwii, reported); "SMB" below; `cheats`: `cheats_host` (host) |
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
- `same_cd = [A, B]`, `smb_crc = true`, `smb_ref = "mount" | "latency" | "stream"`: the share fields, judged by
  `scripts/smb_check.py` (next section).
- `rerun_on_fail = true`: a FAIL runs the test once more (run name suffix `_r2`); PASS on the rerun is PASS-RERUN, its
  reason "passed on the rerun after a FAIL" with both runs named; FAIL again is "failed twice"; a NO-RESULTS or WII-LOST
  rerun keeps that status. `summary.json` lists both in `runs`. PASS-RERUN passes smoke, area and changed, and makes
  `release` INCOMPLETE.
- The link gate: a NO-RESULTS whose reason has "link too slow:" (`smb_check.py` `judge_stream`, S5) runs once more in
  any test, `rerun_on_fail` or not: the boot's Wi-Fi was slow, not the share code. PASS then is PASS-RERUN ("passed on
  the rerun after the link was too slow"), slow again is NO-RESULTS "link too slow twice". Any other NO-RESULTS first
  run is never rerun.

## SMB (area `smb`)

The share tests need a debug (PERF_PROF) build: their evidence is debug-only perf.log lines (`smbbench:`, `smbmnt:`,
`smbdrop:`, vsig). Probes and input lines: the skill's `references/measuring.md`, "SMB shares".

| Test | Platform | Chain | Rule |
|---|---|---|---|
| S1 `smb_bytes`, `smb_bytes_hw` | Dolphin; lrwii | `smb_bytes.txt` | `same_cd [1, 2]` and `smb_crc` |
| S2 `smb_mount_timing` | lrwii, devwii | `smb_mount.txt` | `#expect smbmnt: rounds=5 errors=0`; `smb_ref = "mount"` |
| S3 `smb_reconnect`, `smb_reconnect_hw` | Dolphin; lrwii | `smb_reconnect.txt` | `#expect` one `smbdrop:`, `reconnects=1` with a `last_error`, never 2 or more; `same_cd [1, 2]` |
| S4 `smb_latency` | lrwii, devwii | `smb_bench.txt` | `smb_ref = "latency"` |
| S5 `smb_stream` | lrwii | `smb_stream.txt` | `smb_ref = "stream"`: link gate, then at most k more audible silences; `rerun_on_fail` |
| S5 `smb_stream_ctr` | lrwii | `ctr_smb_sd.txt` | reported (`judge = "report"`): share minus card 4 and 5 on a clean build, over k |

- **Disc bytes, not guest state (`same_cd`).** A game from the share runs on other guest time by design: cdrom.c's
  cdrNetDefer puts a drive read off while the share has not delivered the sector, so the same sector reaches the game at
  another vblank and guest RAM, cycle and pc part from the card's run. What must not change is the stream of bytes: vsig's
  `cd` is a running hash of every sector the game got (sector number and 2352 bytes) and `cdn` their count, and at every
  count both games' records pass through the hash must be the same. Fewer than 50 such counts, or a record that ends
  before the chain's vblanks for the game, is NO-RESULTS. Where ram/cycle/pc first part is printed, never judged.
- **The raw bytes (`smb_crc`).** `SmbBench=1` reads the largest file of the game's share folder in three patterns; each
  `smbbench: round=` line carries `start=`, `reqs=`, `req=` and `crc=` (the sum of crc32 of each reply, seeded with its
  offset), which `smb_check.py crc` recomputes from the library copy (`$GAME_LIBRARY/games/<folder>/<file>`, same size).
- **Timing against the Wii's own reference (`smb_ref`).** Mount and latency times depend on the Wi-Fi of each Wii, so each
  Wii has its own reference in the game library, outside the repo: `$GAME_LIBRARY/refs/smb_mount/<wii>.json` and
  `smb_latency/<wii>.json`. `smb_net_ref.txt` measures both five times in one boot; two boots per Wii, then
  `smb_check.py ref mount WII RUN_A RUN_B` (and `latency`) write the file: every measurement, the median, min and max per
  step, the rule, and where it came from (commit, DOL md5, date, Wii, runs). Mount: no round in error and each step's p90
  (with 5 rounds, the slowest) at most 2x the reference median; latency: the p90 of 16 KB requests at 1 in flight at most
  1.5x the median. A factor must be above the spread the reference itself shows (rule 3): where the reference's
  max/median is above the factor, the test is `judge = "report"` and its note gives the spread.
- **Dolphin runs in real time, never `--fast`.** Unthrottled guest time runs 30x or more ahead of the host's network while
  the guest waits on a socket, and the 90 s boot guard fired during the share's mount (.runs/smbt_s1_d1, 2026-12-12).
  Dolphin reaches the share with `--env SMB_FROM=shared` (the login of the user's own Dolphin card); a Wii uses its own.
- **Measured** (debug light DOL md5 328a393e, 2026-12-12): S1 Dolphin `.runs/smbt_s1_d2` PASS, 447 common sector counts
  (1061 sectors each), the benchmark's 211.9 MB equal to the library copy; S3 Dolphin `.runs/smbt_s3_d2` PASS
  (`smbdrop: vblank=900 ret=0`, `reconnects=1`, 447 counts). LRWii, same DOL: S1 `.runs/smbt_s1_lr1` PASS (137 counts:
  the share game read 468 sectors in its 1500 vblanks, the card game 1061; the benchmark ran at ~105 KiB/s, 5.5 MB equal
  to the library copy), S3 `.runs/smbt_s3_lr1` PASS (199 counts, `reconnects=1`).
- **References** (2026-12-12, 10 measurements each, DOLs 0f0c0e3a and 71137de1, commit dd15ed3e): devwii
  `.runs/smbt_ref2_dev1` + `smbt_ref2_dev2`, lrwii `.runs/smbt_ref2_lr1` + `smbt_ref3_lr1`. Every mount step but stat
  has max/median over 2x (devwii connect 3.6, login 4.4, list 7.1, stat 1.2, open 18.2; lrwii 7.3, 2.2, 3.8, 1.2, 19.2:
  single rounds of 450-570 ms where the median is 25-145 ms), and the 16 KB p90 over 1.5x (devwii 1.60, 42-85 ms; lrwii
  1.67, 35-194 ms). So S2 and S4 are reported, not judged. The LRWii's link is not steady: one boot read 16 KB in a median
  28 ms (~570 KiB/s), the next 135-149 ms (~115 KiB/s), as S1's benchmark did; S5 must gate on the boot's own rate.
- **The Nagle / delayed-ACK lead (S4): not seen.** A delayed-ACK stall adds a fixed step (about 40 ms on Linux, 200 ms on
  Windows) whatever the size, so the 1-in-flight histogram would have a second peak there. On both Wiis it has one peak
  and its time follows the bytes: 16 KB peaks at 20-39 ms (`.runs/smbt_ref_dev1` game 1: 20-29 ms 300 of 456, 30-39
  105, 40-49 18, falling off after), 64 KB at 90-109 ms. The `35-49 ms` count (52-131 of 316-523 per game, devwii and the
  fast LRWii boot) is the near tail of that peak (40-49 is always below 30-39), and `190-229 ms` has 0-4 per game. In the slow LRWii boot 16 KB takes 100-250 ms in one hump (190-229: 4-12
  of 104-116) and 64 KB 545 ms: the link's rate, not a timer.

- **S5 `smb_stream`: is the share as audible as the card, on a link that carries the stream?** One boot of
  `smb_stream.txt` on the LRWii: a 60-vblank `SmbBench=1` step, then Game of Life from the share and from the card
  (`# verdict: audio off`: run_verdict's own 1-silence rule is off, the judge below replaces it). `smb_check.py`
  (`smb_ref = "stream"`) reads `k` and `min_kibs` from `$GAME_LIBRARY/refs/smb_stream/lrwii.json`:
  1. **Link gate.** The rate is 16 KiB over the median `p50_ms` of the 16 KB 1-in-flight benchmark rounds. Below
     `min_kibs` (450) the run is NO-RESULTS "link too slow", never CHECK: a slow boot is the Wi-Fi, not the share code.
     The runner runs it once more (PASS-RERUN if the rerun passes, "link too slow twice" if not).
     Why the p50 and not the rounds' `kibs=`: on the fast LRWii boot (`.runs/smbt_ref2_lr1`) the 16 KB rounds' `kibs` is
     363-543 (it counts the gaps between requests) while the p50 is 26-32 ms (500-630 KiB/s); the slow boots read
     131-160 ms (100-125 KiB/s; `smbt_ref3_lr1`, `smbt_s1_lr1`). 450 sits in that gap.
  2. **Rule.** Each share game (a game with `smbbench:` lines is the gate, never a pair) has at most `k` (2) more audible
     silences (`silence: total=`, `scripts/audio_silence.py`) than the card game of the same rom. No silence line or no
     XA on either side is NO-RESULTS. A FAIL runs the test once more (`rerun_on_fail`): FAIL only if the rerun is over
     `k` too.
  3. **Reported, never judged** (in the reason and in `RUN/smb_stream.json`): the silences of 100 ms and more on each
     side, and the share game's traced replies (`smbtr:`) of 100 ms and more.
  4. **Where k comes from** (`smb_check.py ref stream lrwii RUN...`, the file keeps every pair and its provenance): share
     minus card on the LRWii over 10 runs of `smb_gol.txt` (debug light DOL md5 e48e8534, develop c7677542, 2026-12-12,
     `.claude/worktrees/smb-spread/.runs/sp_lr1..10`): 1, 0, 0, 1, 0, 0, 19, 1, 0, 0; the 19 (`sp_lr7`) came with 169 of
     171 traced replies at 100 ms or more, every reply slow as in a slow-link boot, the case the gate now takes out.
     devwii gave 3 and 0 (`sp_dw1/2`); card silences were 0 in all 12 runs. k = 2 is one above the most of the other 9.
  5. **CTR** (`smb_stream_ctr`, `ctr_smb_sd.txt`, no gate): share minus card 4 (`sp_ctr1`, 5 vs 1) and 5 (`sp_ctr2`, 6 vs
     1) on the same clean DOL, over k: reported. `smb_gol` (devwii) stays reported as before.
- **Measured S5** on the LRWii (debug light DOL md5 71137de1, 2026-12-12): `.runs/tt1212_193226_smb_stream` NO-RESULTS,
  link 395 KiB/s (the two 16 KB rounds' p50 49 and 32 ms: a boot that sped up during the benchmark; the stream itself
  had 0 extra silences and 34 of 487 replies >= 100 ms); `tt1212_193646_smb_stream` PASS, 592 KiB/s, +0 (judged after
  the run: its waiting runner was stopped, the queue job ran to the end); `tt1212_193712_smb_stream` PASS through
  `wsx.sh test area smb --only smb_stream`, 592 KiB/s, +1, 38 of 487 replies >= 100 ms; in the whole-area run
  (`.runs/test_area_smb_1212_194304`) `tt1212_194304_smb_stream` PASS, 524 KiB/s, +0, and `smb_stream_ctr` share 2 vs
  card 1 (+1, verdict OK). Open: whether 450 is too high a floor; a boot between 300 and 450 KiB/s carried the stream
  once (one run is no reason to move it).

**S6 later.** S6 `smb_sweep` (`smb_bios_a/b/c` with each share line paired to an `sd:` line: per pair `#expect` loaded
and `same_cd`) plugs in as a manifest entry in area `smb`; it needs only `same_cd` per pair (a list of pairs would extend
the field).
