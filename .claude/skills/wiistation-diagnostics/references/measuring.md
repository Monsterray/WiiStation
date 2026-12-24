# Measuring, comparing, and proving a change

The tools for "is it faster", "does it still look and sound the same", and "where does the
time go", all driven from `scripts/wsx.sh`. Use them instead of writing inline Python: each
one prints a screen or less, and every one of them exists because the same comparison was
hand-written several times.

## Build with the right probes

`bash scripts/wsx.sh build debug PRESET` (or `PROBES=PRESET bash scripts/build.sh debug`):

| preset | what | use it for |
|---|---|---|
| `light` | counters, no primitive trace, no GX sample rings | ordinary runs (wsx.sh's default) |
| `deep` | light + GPU split (`PERF_PROF_GPUSPLIT`), GTE, SPU split, GP utilisation | ranking subsystems; what `--detail` reads |
| `pmc` | light + Broadway's performance counters + the GP's (`gputil:`: GP-bound or not), no vsig | hardware sessions (Dolphin counts cycles only; GP counters read n/a) |
| `pmc` sets | `--set PmcSet=N` (per game in a chain): 0 base, 1 stall (cycles, instr, L1 load-miss cycles, mispredicts), 2 mem (MEM2 loads, L2 I/D misses, L2 castouts), 3 l1; 1-3 count the emulation thread only | `scripts/pmc_report.py STALL MEM L1` joins three runs per game; `hostirq:` and `memtraffic:` lines come with the build; results: Docs/research/HW_MEASURE_2026-12.md |
| `hprof` | light + the sampling profiler (PMC1 overflow, 100 us) | where the CPU is, per function; not with `pmc` ; input line `hprofevent 0-3` (3 = MEM2 loads, charged to SIA-4; `scripts/autoinput/hprof_m2.txt`, chain `hprof_m2`) |
| `min` | light without the per-slice CPU timing | cheapest |
| `all` | everything, trace included | primitive-trace work |
| `play` | light without vsig, no on-screen debug text, logs to `sd:/wiistation/debuglogs/` from the heartbeat thread; `WiiSXRX_play.dol`, `build_play/` | long sessions on a real console (Docs/guide/DEBUG_PLAY.md); `--dol play` in Dolphin |

`PROBES="-D..."` still takes raw defines. Build switches worth knowing:
`-DOGX_STATE_CACHE=0` (GX state cache off), `-DSUBTEX_ALIGN=0` (old texture placement),
`-DCMD_LOG_2D` etc. (per-primitive logging, opt-in).

### The sampling profiler (`hprof`)

`src/wii/hprof.c` + `hprof_entry.s`: PMC1 counts cycles; at each overflow (every 72900
cycles, 100 us) the 0xF00 exception counts the interrupted PC in 32-byte buckets. Each chained
game writes `hprof_NN.bin`; `dolphin_run.sh` and `wii_lab.py` bring them back. Keep the ELF of
the DOL that ran (`cp build/WiiSXRX_debug.elf` beside the DOL copy):

```bash
python scripts/hprof_view.py .runs/NAME/hprof_01.bin --elf DOL.elf --top 30
python scripts/hprof_view.py .runs/NAME/hprof_01.bin --elf DOL.elf --callers
```

- `busy%` is the share without `idle_func` (the limiter's idle thread). `FrameCap`'s samples
  are mostly its final spin (up to 1 ms a frame): waiting, not work.
- `jit` = samples in Lightrec's code buffer (the guest's recompiled code), one number.
- `--callers` lists who called the 64-bit divide helpers (`__udivdi3` etc.). They are leaves,
  so LR is the caller. Found 2026-10-01: `timeGetTime()` (limiter) and `perf_now_us()` (probes)
  divided a u64 per call; both now multiply by 2^24/60.75.
- Samples land only with MSR[EE] on. Time in exception handlers shows at the next instruction.
- `hprofevent 1` / `hprofevent 2` input lines sample L1 data-cache misses (PMC3 event 5, one
  sample per 1000) or L2 data misses (PMC3 event 7, per 250) instead of cycles: which code
  misses the data cache (the locked-cache question). Wii only: Dolphin counts neither, so its
  profile is empty. `hprof_view.py` reads the event from the file; `--lines N` lists the busiest
  32-byte buckets by source line. Example: `scripts/chains/lc_miss_profile.txt`.
- `hprof <from> <to>` input lines (up to 8) sample only those vblanks (a slow stretch alone). `hprofwatch ADDR SIZE` (hex, `powerpc-eabi-nm -S` of the ELF) makes `hprof_view.py --callers` show the callers of that leaf (memset, memcpy) instead of the divide helpers.
- **libogc v3: the 0xF00 handler is `hprof_pm_entry` (hprof.c), never tuxedo's
  `PPCExcptDefaultHandler`.** The default handler is the crash path: its "FP spill" `stfiwx`
  takes a nested FPU exception that sets the FPU owner (SPRG3) to NULL, so after every sample
  the interrupted thread's FP registers were reloaded from the sample-time copy at its next
  FP use after an IRQ (lost FP writes, 10000 times a second). Under Dolphin (2026-10-20) the
  float loop in libogc's `GX_GetYScaleFactor` (from `RestoreDispCopyInfo`) never ended. 60 guest
  seconds later the HBC agent's hang watchdog fired (`lastlog_write(HBC_LASTLOG_HANG)` from
  `watchdog`, MSR EE off), and its `__reload()` found no HBC stub. After that, execution ran
  wild (one run: ISI at 0x00860140 with RI clear, LR = ASCII; the others: the lastlog checksum
  loop at 0x8016bb20 with a garbage CTR) and wrote 100 million MMU warnings (28.5 GB). Any new
  exception that must return to the thread it interrupted needs its own entry like
  `hprof_pm_entry`.
- The `hprof:` line's `nested=` (v3) counts PM samples taken with MSR[RI] clear: those still go
  through the default handler (FPU owner reset). It has been 0. If it is not 0, find the code
  that enables EE with RI clear.
- Under Dolphin about 13% of a Tiger Temple profile lands in `__PPCContextPrepareToJump`. Its
  32-byte bucket also holds `__PPCContextJump` and `KThreadIdleMain`. Dolphin counts PMC1
  whatever MSR[PM] and MMCR0 FCM0 say, so read that bucket as thread switching and idle, not
  as work.
- Dolphin emulates the exception, so the profiler runs there. There it counts instructions
  (no cache misses), and its cycle estimate gives about 1.9x the samples of a Wii.
- On a Wii the idle thread dozes and PMC1 stops, so there are no idle samples: the shares
  are of busy time.
- **Re-arm with isync, interrupt off first.** Written as PMC1 then MMCR0 with no isync, a
  real Wii sometimes took a second performance-monitor exception at 0x00000F00 itself: HBC
  showed "performance monitor exception (15)", pc 00000f00, a crash with MSR[RI] clear that
  only the c_default_exceptionhandler wrap records. Before the wrap these runs came back
  with "no crash reported". Dolphin never showed it.

## Chains: many games, one boot

`bash scripts/wsx.sh chain NAME FILE --secs LIMIT` runs a chained autoboot (format in
`src/wii/GamecubeMain.cpp` above `chainLoad()`), waits for the console to power off, and
prints the table. Files in `scripts/chains/` (all 200+ of them, sorted by purpose -- standing
suites, reusable checks, area tests, investigation records -- in `Docs/testing/CHAINS.md`; look there
before writing a new chain, and add a new standing one to it):

| file | what | time |
|---|---|---|
| `all.txt` | every game in the sync folder, 3600 vblanks each | ~12 min |
| `three.txt` | Spyro (3D), Crash Bash (texture streaming), Micro Machines (FMV) | ~3.5 min |
| `lc_ab.txt` | Spyro and Crash Bash with the locked cache off, then on | ~4.5 min |
| `cd_ab.txt` | Spyro, Medievil, CTR, Point Blank with a 16/64/256 KB CD buffer, then 64 KB + read-ahead | ~17 min |
| `fmv_ab.txt` | Micro Machines, Medievil, FF7 video with `FmvColour` 15-bit, then 24-bit | ~4.5 min |
| `smoke.txt` | two short games: does a chain still work | ~40 s |
| `gpu_carry.txt` | FF7, Medievil, FF7: does a game inherit GPU state from the last one (rows 1 and 3 must match) | ~3 min |
| `carry.txt` | FF7, Medievil, FF7, FF7: any state carried between games (every FF7 row must match; `carry:` line) | ~4 min |
| `ff7x3.txt` | FF7 three times: the three rows must match | ~3 min |

A chain line can set settings for its game alone -- `3600 sd:/wiistation/x.txt LockedCache=3
SoundRateControl=0` -- and they go back before the next game. Listing a game twice with
different settings is how one boot compares a setting on and off (the only way on a Wii,
where moving the SD card is the slow part). Games use memory cards normally; the chain deletes
each game's card files when that game ends, so both halves of an A/B boot the same way. `--env FRAMES_DUMP=True --env KEEP=100000` keeps every
frame; `--env AUDIO_DUMP=1` keeps the audio.

## Recording how a game is played

`bash scripts/movie_capture.sh GAME [NAME] [--mins M]` boots GAME (part of its folder name in
`all.txt`) as a one-game chain whose script is the line `record`; the person plays, and
WiiStation writes every change of the real pad, in emulated vblanks, to the card. The script
saves it as `scripts/autoinput/NAME_play.txt` and prints the chain line that plays it
(`... PadAutoAssign=1`). `--play NAME` boots it back in a window to check it. Use this, not a
Dolphin movie: a `.dtm` counts host frames, which drift from the game's vblanks whenever the
emulation runs below full speed (`dtm2autoinput.py` is for old movies only). Both ports are
recorded: port 2 lines read `p2 <vblank> <mask>`, and a script with any stands in for a pad
on port 2. The script draws both pads with their keys (`scripts/pad_layout.py`); a port 2
with nothing bound gets a keyboard layout (numpad D-pad) in the movie profile's copy only.

**The Dolphin side is shared with Wii64 (2026-10-23):** `../dolphin-movie`
(`DOLPHIN_MOVIE` overrides). movie_capture.sh calls its `dolphin_movie.py pads PROFILE
--fill-pad2 --detect` (the user's GCPadNew.ini copied into the movie profile, port 2 keyboard
fill, port 1 pointed at the USB pad connected now, emulated Wiimotes off) and, after its own
`wsx.sh run`, `dolphin_movie.py collect PROFILE --card wiistation/autoinput_rec.txt --press
'^(?:p2 )?(\d+) [0-9a-f]{4}'` (JSON summary; also `.runs/<run>/movie_summary.json`). The
recording format stays WiiStation's: dolphin-movie reads only press lines and `# alive N` /
`# end N`. Its README lists what every adapter must do. Switch verified: `spyro_tornado`
replayed through the new script with its capture DOL, `replay_check.py --all` identical at all
four reports (14399 vblanks).
`--ct 1` records with a DualShock (analog games). The recording's header names its build
(commit, DOL SHA-1), settings and pad type, and its chain line sets ControllerType: replay it
with that line, alone -- 4th in a chain with the wrong pad type it went its own way.

**The player points at a problem (marks, 2026-10-22).** While recording, the Shot button combo
saves a screenshot and perf.log gets `screenshot: saved FILE WxH ... vbl=N`; movie_capture copies
each into the recording's header as `# mark: VBLANK WxH FILE`. `python scripts/marks.py page NAME`
replays to the marks and writes `.runs/marks_NAME/marks.html` (the frame at each mark; the player
drags boxes and copies the JSON into `marks.json` or the chat); `marks.py trace NAME --dol X`
(a `build debug all` DOL) replays once per box with `trace VBLANK` + `tracebox` in PS1 screen
coordinates and writes `mark_VBLANK_N.txt`: every primitive drawn in the box, in draw order. For
draw-order bugs compare that against Soft (`gpuPlugin=0`) and DuckStation (test-roms.md) before
blaming the plugin: Spyro's mouths were the game's own sorting.

**Does a replay follow the session?** `python scripts/replay_check.py
.runs/capture_<name>_<date>/perf.log <replay>/perf.log --game N` compares only guest-side
counters (interrupts, CD reads, SIO/pad traffic, BIOS calls, GTE calls) at reports with the
SAME vblank -- reports come every 1800 presents, which depend on the host, so compare by
vblank, never by report number (2026-09-30: a "drift" that was a cut-short run's last report).
A report ends at the next `--- perf` header (before 2026-10-23 it ended at `gpupres:`, which only
some probe builds print, so plain debug runs gave "no report at a common vblank").
Host microseconds and OpenGX's drawn-primitive counts always differ and mean nothing here.
The `cd` field is `reads`/`bytes` only: `seq`/`rand` say how the host read the image (CdPrefetch
changes them). `--all` goes past the first difference: an offset that stays fixed is timing,
one that grows is a different game path.

**A CPU-core change moves every recording's timing.** 2026-10-01, Lightrec synced to upstream
(phase 2): `vsig_cmp.py` showed main and phase 2 part at vblank 1, in the BIOS, with the vblank
2-20 cycles apart at another pc. A dynarec services an event at the end of the block that
crosses it, so different block cuts deliver every IRQ a few cycles off. Spyro absorbed it
(same CD reads, pad polls and end VRAM); Crash 3 (variable frame rate) polled the pad 12 times
fewer by vblank 10800 and its input landed on other frames. That is not a bug: re-record. To
check a core change, A/B the same recording under both DOLs (`state:` lines, pad/CD counters)
rather than against an old capture log, which earlier core changes have already moved.

Fixed 2026-09-30 (ten-minute Spyro and Crash 3 sessions went out of step on replay, in Dolphin
and on the Wii): **port 2 must be plugged in on replay exactly as it was while recording.**
A session with a real pad 2 (movie_capture passes SIDevice1=6) has port 2 auto-assigned; the
replay had no pad there, `PadType2` defaults to none, and the game polled one pad instead of
two -- half the SIO interrupts from the first second. Now auto_assign_controllers() makes any
scripted port a GameCube-style digital pad (PlugPAD.c, and no Dolphin emulated Wiimote may
take it), and recordings with p2 lines carry `PadType2=1` in their chain line. Recordings
also stamp a change made at a vblank's second pad read (`<vblank> <mask> <read>`;
perf.log `pad: ... ambiguous=` counts unstamped lines a replay applied in a two-read vblank),
and the recorder no longer fsyncs on every change (a dropped frame per button press).

## Save states: run settings from one moment

Docs/testing/SAVE_STATES.md. `wsx.sh state NAME GAME --at V [--rec REC]` saves a game at vblank V; the
state is promoted to the library (`C:\wiistation-lib\states\`) when its run ends, and every run
stages the library's states onto its card. `wsx.sh abstate RUN NAME VBL SETS...` runs each settings group ("K=V,K=V", `-`
for none) from that moment for VBL vblanks, in one boot, and prints the table. A chain line's
`State=NAME` does the same by hand. Script lines: `state save|load NAME V`, `statefp V`,
`statecheck V N` (save, run N, fingerprint; load, run N, fingerprint; `match` or the parts
that differ, plus the bytes a load did not restore). A loaded state continues exactly as the
saved game did -- checked on seven games, and across boots -- because of four fixes found
this way (timers, events, SPU mixer, GPU draw state; see the doc). Run `statecheck` again
after changing anything a state holds.

`discswap V PATH` (the path may hold spaces) is the menu's Swap CD at vblank V, done where the
state lines are done (src/wii/statetool.cpp, the CPU stopped): perf.log says
`discswap: PATH at vblank V ok`. The disc must be on the run's card (`WSX_ISOS` for wsx.sh).
Example: `scripts/autoinput/ach_discswap.txt` with `scripts/chains/ach_discswap.txt`.
`menuopen V PAGE` stops the game at vblank V as the menu combination does and opens menupage
PAGE in the menu that comes up (15 = the achievements list of the game being played): a picture
of a menu page with a game loaded, which `menupage` (boot only) cannot give. Not in a chain: a
stopped chained game ends (chainNext), so use `wsx.sh run --autoboot spyro --input FILE`
(`scripts/autoinput/ach_hud.txt`). `achdump V` writes the achievement set as the menus see it
into perf.log at vblank V (list, presence, boards, board 0's scores, the first badge fetched):
the menu's data on the bench Wii, where chains run and no menu is photographed
(`scripts/chains/ach_official_bench.txt`). `wii_lab.py --put LOCAL=PATH` (repeatable) puts a small
file at sd:/wiistation/PATH for the run, e.g. a fixture achievement set the `--set` names.

`mcdfail FROM TO` makes every SD/USB memory card write fail between those vblanks (debug builds,
`src/core/mcd_writer.c`): the notice, the retry after 10 s, and the message at the menu
(`scripts/autoinput/card_io_fail.txt`).

An input script line is read whole up to 319 characters (was 127 before 2026-10-24: a longer
discswap path was cut, the swap "ok"ed onto a missing file, which the CD plugin opens as an
empty drive). A swap to a different disc while the game reads its own can crash the game; swap
where the game waits for it, or read only what happens before the crash.

## Reading and comparing

Start from the verdict (`scripts/run_verdict.py`, 2026-11-09): the last lines of every
`wsx.sh run|chain|menu`, also `.runs/NAME/verdict.txt` and `verdict.json`.

| status | means | next |
|---|---|---|
| OK | `run_triage.triggers()` found nothing: exit 0, no fault/hang lines, every game has its perf block, audio not all silence | the speeds in the line; `table` only for where the time went |
| CHECK | finished, but something looks wrong; up to 4 reasons with `file:line` | read the log at that line, or `wsx.sh triage NAME` |
| NO-RESULTS | no perf.log, or no game reached its perf block | `wsx.sh triage NAME`; run.log's start (staging, shell) |
| DIFFERS | with `--base`: frames (`frame_compare.py`) or audio (`wav_compare.py --exact`) not the same | `wsx.sh frames A B --crop` -- mind the off-by-one dump numbering below |
| WII-LOST | `scripts/wii_run.py` only: the queue job never finished, or the Wii did not come back to HBC (what did come back is under it, `results:`) | `wiibench.py status`; the Wii needs a power cycle, never a forced one |

`--base NAME` (run, chain) adds speed per game against that run (matched by position and
name), and frames/audio when both runs have them. `wsx.sh wait NAME [--timeout S]` blocks until
a background run's verdict exists and prints it (exit 0 OK, 1 CHECK/DIFFERS, 2 NO-RESULTS,
3 ended without a verdict or WII-LOST, 4 still running: call it again). The run writes `running` at start
and the verdict removes it, so `wait` never returns the verdict of an earlier run of that name.

| command | answers |
|---|---|
| `wsx.sh table NAME` | per game: load, speed, psx, gte, gpu, poly, hle, spu, mdec, cd (% of wall) |
| `wsx.sh table NAME --detail gpu` | the GPU split: loop parts, primitive classes, OpenGX draw, GP1, present |
| `wsx.sh table NAME --detail tex` | texture uploads: CLUT, tiling, new/unaligned/invalidated |
| `wsx.sh table NAME --detail cpu` | slices, HLE soft calls, nested entries, BIOS, GTE |
| `wsx.sh table NAME --detail lc` | locked-cache regions and DMA |
| `wsx.sh table NAME --detail cd` | CD reads, the SD card's own commands (count, KB, size histogram, wait; times real on a Wii only), read-ahead hits, CHD misses |
| `wsx.sh table NAME --detail pmc` | performance counters (a `pmc` build), and the GP's: `gputil` (GP busy, % of GP clocks), `gpheld` (held up by TEV/texture), `xfbusy`, `gpwait` (CPU in GX_DrawDone, % of wall), `ovf#`. GP-bound: gputil >= 95 and gpwait > 50; gputil < 50: CPU-bound (probes.md, `gputil:`). n/a in Dolphin |
| `wsx.sh table NAME --detail upl` | screen re-uploads asked for and done, and which early return skipped the rest |
| `wsx.sh compare A B [--detail G]` | two chains game by game: A, B, B - A |
| `wsx.sh compare A [--detail G]` | one A/B chain: each on/off pair |
| `scripts/perf_windows.py perf.log --slow A-B,...` | what a game does more of when it is slow: `report <vblank>` lines in the input script put a perf report at each edge of the stretches `vtl_view.py` lists (counters are cumulative, so two reports bracket a window); it ranks time counters by difference and event counters by ratio, slow windows against the rest. Found Tiger Temple's cause in one bench run (2026-10-20: 44 partial EFB captures and 64 DrawDones per vblank when slow, 9 and 12 otherwise) |

Frame proof between two builds: Dolphin's dump numbering can differ by one between DOLs
(5167.. vs 5168..) while the presents are the same (`efbloss: pres: total=`), and `wsx.sh frames`
then reported every frame different (2026-10-20); pair the kept frames by position and check
offsets -1/0/+1 before believing a whole-frame difference. The debug
overlay's memory line (x 37-328, y 61-71 in an 824x480 dump) and the run's last frame differ
between any two builds.
| `wsx.sh frames A B [--crop out.png]` | two runs' frame dumps pixel by pixel, overlay masked |
| `wsx.sh audio A B` | two runs' audio dumps sample by sample |

The groups and their fields are the `DETAIL` table in `scripts/chain_table.py`; add a field
there when a probe gains one. Keep a run you will compare against later with
`scripts/baseline_add.py`; it goes to the baselines store outside git (`WS_BASELINES`, default
`C:/wiistation-lib/baselines`).

## Triage and the reading under a compare (2026-10-11)

Three things call the local LLM (`scripts/run_triage.py`, through `scripts/llm.py`; only log tails
or a compare table go out, each call about 2 s to a minute). A second opinion, not proof: check
any number against the table or the log before acting on it.

- `wsx.sh triage NAME [question]` condenses the run's `run.log`, `tty.log`, `perf.log`,
  `dolphin.log`, `lab.log`, `lastlog.txt` and `crash.txt` into 15 lines, saved to
  `.runs/NAME/triage.txt`.
- After `wsx.sh run`, `wsx.sh chain` and the bench queue's `wii_lab.py` / `wii_crash_job.py`, the
  same triage runs by itself only when the run looks wrong (non-zero exit, a crash/fatal/fault/hang
  line, a game with no perf block, "could not open", or a dump that is 95% exact silence) and
  prints a `triage:` block of up to 10 lines. It never changes the exit code, times out at 120 s
  and prints `triage unavailable` on error. `WSX_NO_LLM=1` turns the automatic part off. A chain
  triages once, at its end (the games inside it do not).
- `wsx.sh compare A B --explain` prints the normal table, then an `explain:` block of up to 8
  lines: what moved, the largest columns, and whether it is beyond noise (run.info and both tables
  are the input). The exit code is the table's.

## What counts as proof

- **Speed under Dolphin:** two runs of the same build and chain agree to 0.1% of wall in
  every column. A larger move is the change. Dolphin charges instructions, not cache misses
  or GPU stalls: a change whose gain is fewer misses (the locked cache, flush sizes, fewer
  GX_DrawDone) shows nothing here, and needs the `pmc` build on a Wii.
- **Rendering:** the emulation is deterministic, so frame N is the same guest frame in two
  runs. `wsx.sh frames` must report 0 differing outside the overlay. A few pixels with steps
  of 100+ in a texture change are texel rounding (a texture's position moved), not a fault;
  look at the crop.
- **Audio:** two runs of the same build are bit-identical. **But the output rate control
  steers by Wii time**, so any change that moves Wii-side timing changes the resampled
  output though the SPU's samples are the same. Prove a mixer-side change with a chain line
  that sets `SoundRateControl=0 SoundTempo=0` for both runs; then `wsx.sh audio` must say
  `identical`. (Measured with the locked cache: 857,344 samples differed with rate control
  on, none with it off.)
- **Behaviour:** interrupt counts (`irq:`), exceptions (`bios:` exc) and vblanks match to
  within 0.1% for a timing-neutral change; a change that is meant to be exact, like
  `c38d4d1`, matches to the cycle.
- **Compiler (Lightrec/Lightning):** a change meant to emit the same code must give the
  same `jitcode: bytes= shape=` in every game of a chain (checksums of all emitted code,
  deps/lightrec/lightrec.c). `sum=` covers every bit, so it also moves when only the heap
  layout does (Lightrec emits `struct block` pointers as immediates): any change to
  allocation sizes or to BSS. `shape=` drops each word's low 16 bits. It can still move
  when the DOL's text layout moves, because `b`/`bl` from generated code to C functions
  carry displacement bits in the high half (a classify table that grew the text did this,
  2026-10-01). Then compare A and B builds with the same probes. VRAM alone is weaker proof. The upstream behaviour of the
  Lightning changes is one flag away: `make -C deps/lightning DEVKITPPC=... TMP=... TEMP=...
  EXTRA_CFLAGS=-DLIGHTNING_UPSTREAM=1`, then `wsx.sh build` (touch lightning.c after to go
  back). Compile cost per pass: `lopt:`, `lightning:`, `jitparts:`, `jit:` in perf.log.
  When a block compiles is guest-visible: Lightrec's interpreter is not cycle-exact with
  its compiled code, so any change to how often a block is interpreted (the first pass)
  moves Crash 3's timeline (2026-10-19, Docs/reference/BACKENDS.md "Compiling ahead"). Prove such a
  change with `vsig_cmp.py` on `replay3.txt`: ram/cycle/pc must stay the same; `jitb`
  (blocks compiled) may differ. A JIT stall in `vtl_view.py` is new code compiled in the
  frame that first runs it; look at `--around V` before planning to move the compiles.
  Since jitq (the background compiler, `JitDelay`, Docs/reference/BACKENDS.md) the vtl `jit` column is
  the emulator's share only: decoding, compiles it does itself and its waits for the thread
  (perf.log `jitq: stall_us=`); the thread's work is `thread_us`, and in vtl it shows as
  `core`. Ape's demo burst on the bench Wii (2026-11-02): vtl said jit 12-18%, `hprof` said
  compiling was 34% of the CPU. Profile a burst before calling it "not compiling". Prove that a jitq change
  is predictable with two runs of the same build and `--set JitThreadTest=5` on one (the
  thread sleeps 5 ms per compile): `vsig_cmp.py` must say "the same" for every vblank,
  jitb included (replay3 + spyro_tornado, Dolphin 2026-10-19). `JitDelay=0` is the old
  timing (vsig identical to the build before jitq). Chain lines can A/B it per game.
  Trap found on the way: a recompile request (a newly tagged access) that arrives while a
  block waits for its install must re-arm the block's LUT entry after the install, or the
  block keeps its slow generic accesses for good (Dolphin: a quarter more core time).
  Lightning's estimate (`jit_get_size`) is about 3 times the code; reserving code memory
  from it per pending compile cut the 2 MB buffer into pieces too small to use (a clean
  with 685 KB free in 1824 pieces): perf.log `jitfull:` shows the buffer at the last clean.
  Dolphin trap: a run that dies in the HBC agent's crash path can fill `dolphin.log` with
  MMU warnings (38 GB in 40 min, `.runs/NAME/dolphin.log`); a perf.log with only its header
  and no `fatal:` line is the sign. Keep `--secs` short for a build that may crash.
  On 32-bit PPC, `__builtin_ctzll` is a libgcc call (`__ctzdi2`); check with
  `powerpc-eabi-nm build/lightning.o`.

## Probes that lie, and were fixed

Check a probe's cost and gate before trusting a debug-build share of wall: four debug-only
costs were charged to the GPU until 2026-09-22 (per-primitive sprintf, VRAM hashes, frame
hashes in UploadScreen, OpenGX texel checks). The pattern to grep for is a loop or a
`sprintf` whose only consumer is a log line; guard it with `logFileEnabled()`.

## Soft GPU accuracy and cost

- `scripts/softgpu_check.sh --compare before` -- six games on both soft plugins (0 old,
  1 new), statefp VRAM/RAM hashes at fixed vblanks. Emulation is deterministic, so any
  change to the soft rasterizer that changes a pixel shows as DIFFERENT. Use it for every
  soft GPU optimization; `--save NAME` stores a new baseline in `softgpu/` of the baselines store (`WS_BASELINES`).
- Both soft plugins use one rasterizer, `src/plugins/gpu/soft/soft.c` (plugin 0 dispatches from
  `src/plugins/gpu/lib/oldGpu.c`, plugin 1 from `src/plugins/gpu/soft/gpulib_if.c`). The unbuilt `PeopsSoftGPU/` was deleted on 2026-11-29.
- A `PROBES=deep` debug build writes `gpucmd:` (time per GP0 command) for every GPU
  plugin; `scripts/gpucmd_table.sh [perf.log]` sums it per chained game.
- `le16_store` (src/plugins/gpu/lib/gpu.h) has a memory clobber: every global is read again after each
  pixel store. Read the globals into locals before a span loop (see `drawPoly3Gi`).

## Controller and multitap tests (2026-10-02)

- **The controller matrix**: `bash scripts/padtest_dx.sh` (about two minutes, one Dolphin
  boot, ends in `matrix: N/12 cells PASS`, one PASS/FAIL line per cell). It runs PadTest DX
  2.4.0 (`../padtest`, `bash build.sh` there first) once per setup: ports None / pad /
  multitap, slots filled or empty, ControllerType 0/1/2, a multitap -> pad -> multitap
  `padtype` switch, and two `SioTiming=1` cells that also judge byte and /ACK times.
  `--cells a,b` for some, `-v` for what each received, `--frames` for pictures;
  `python scripts/padtest_dx.py cells` lists them, `show VRAM.BIN` decodes one status block.
  The cells are a table in `scripts/padtest_dx.py` (CELLS); add a setup there, not a script.
- How the matrix tells slots apart: GameCube pad 1 (the only one in the test profile) plays
  port 1 or slot 1A through the driver (`padsweep 1 fast`); every other port and slot gets
  the script's `sweep`, each pressing the buttons in its own order, and the ROM records the
  frame of each button's first press. A slot fed by the wrong controller fails with
  "buttons in pX order, want pY". Multitap 2's slot A defaults to GameCube pad 1 as well
  (`PadAssign7=0`): the matrix sets `PadAssign7=1`, or both slot A's get the same pad.
- Script ports for slots: lines `p1b`..`p1d`, `p2b`..`p2d` (slot A = `p1`/`p2`), `sweep V
  p1b ...`, up to eight `padtype` lines (SETTINGS.md section 11). `script_port()` in
  PadSSSPSX.c maps pads to them.
- The input script's clock (`frame_counter`) ticks at the END of the frame (psxcounters.c,
  `HSyncTotal`), not at the vblank IRQ (`VBlankStart`), so a scripted button changes in the
  middle of a game's vblank-time pad reads. Two reads in one frame can differ. Not a game
  bug, but a test that compares two reads must allow it (the ROM's `long_diff` does).
- PadTest DX's own frame budget is in its status block (`last frame N scanlines, reading the
  ports A + B`, root counter 1): eight slots at `SioTiming=1` read in 136 of 263 lines.
  Formatting text with sprintf per byte once cost a quarter of the frame there.
- **Test the test on the old code**: the 5.3.0 PadSSSPSX.c/sio.c/psxbios.c over the new
  tree, with only script_port() and the sweep hooks added to PadSSSPSX.c, failed 10 of 10
  cells -- the evidence for every protocol fix of that commit. A matrix that passes on new
  code only shows the code matches its own model.
- **Replay a recording only as a chain** (`wsx.sh chain NAME FILE`, the chain line from the
  recording's header). `wsx.sh run --autoboot` boots by another path with other timing: the
  user's Crash Bash session went off course at once that way.
- An input script's port 1 (port 2) also drives multitap slot 1A (2A) when that port is a
  multitap (`script_port()` in PadSSSPSX.c), so a recording made with a pad plays a multitap game.
- `padtype <vblank> <port 1|2> <type 0..4>` in the script changes the port's type as the
  Configure Input menu does (`set_port_type()`, PlugPAD.c), with a perf report just before.
- perf.log `mtap: port= full= single= tap0= tap1= addr=a/b/c/d hle=` counts multitap replies
  (all four slots or one), the TAP byte the game sent, single-slot addresses and HLE BIOS polls.
  Crash Bash: TAP 1 on every poll, all replies full, no HLE polls.
- **Contact sheets with different steps are not comparable frame by frame**: `sheet.py ... 1
  $((f1/58+1)) $f1` picks other frames for runs with other frame counts. Two runs part where
  `vsig_cmp.py A/vsig_01.bin B/vsig_01.bin` says, not where two sheets look different.
- Automatic assignment raced the pads' first scan (a second Dolphin pad answered or not), and
  the game saw one or two players; auto mode now gives multitap slots their GameCube pads by
  position. Use `PadAutoAssign=0` and explicit `PadTypeN` for a deterministic pad setup.
- Crash Bash's pause text needs the GPU list walked in slices (`gpu_slow_llist_db`): every
  renderer honours `progress_addr` since 5.3.0 (Docs/reference/GAME_HACKS.md).
- Soft Timed (gpulib) had its own frame limiter (src/plugins/gpu/soft/drawGX.c) that waited a frame after
  every call, late or not: in vtl, `limit` > 0 in a vblank that is already over 17 ms is that
  bug. It now uses the shared limiter (oldGpuFps.c FrameCap).

## Co-Op and the input menus (2026-10-04, 5.4.0)

- Co-Op (`PadType1/2` = 5, src/wii/coop.c): players are virtual controllers 10..25
  (`COOP_VC`); mixing rules are `coop_buttons`/`coop_axis` in psx_analog.h, host-tested in
  tests/psx_analog_test.c. A script drives a Co-Op port like a pad (`script_port`), so a
  recording replays through it: `.runs/inputs/coop_crash.txt` must end in the same `state:`
  as the plain-pad replay. Mixing two controllers needs real pads (Dolphin: map GC pad 2).
- Menu screenshots: `menupage 20` (Configure Input), `21..36` (Customize, port*8+player)
  besides 1..10. The hook re-reads the script: a read before the SD card was mounted (the
  power-on controller assignment asks for scripted ports) found nothing and was kept, and
  every `menupage` silently did nothing (fixed 2026-10-04).
- **One button style since 2026-12-09** (Style A and DEFAULT removed): `Button(label, x, y, w, h)`
  keeps the height it is given (Style A forced 56). A centered label too wide for its button is
  drawn smaller. `setAutoSize(BTN_FIT_WIDTH)` + `setBounds()` fits a button to its label (+ padding).
- The Settings, Options and action pages are tables in `src/ui/menu/pages/*.h`; the host tests
  (`sh tests/menu_engine/run.sh`) check them and the engine's layout rules. ConfigureInputFrame lays
  itself out in code (layoutTables) and is checked by screenshot only.
- **A `vram=` difference in chained games 4+ with equal `ram=`/`pc=`/`cycle=`** was the
  last 7..23 pixels of row 511 keeping game 3's data (CTR's 0x8000). OpenPlugins() points
  the shared psxVuw at gpulib's gpu.vram (globalVram + 4 KB, aligned up to 64) via
  renderer_set_config, and GL_GPUinit cleared only its own smaller VRAM_SIZE from
  globalVram[0]: how much was left moved with the linker's placement of globalVram, so
  every build had its own hash (first 0x8000 pixel at x 1001/1011/1015/1017 across old
  runs). Both inits now clear the whole array. Find such a cause by diffing vram_NN.bin
  (find the first differing pixel) before suspecting the guest.
- **Button sizing is CSS-like (5.4.2):** `setPadding(all | v,h | t,r,b,l)` (default 10/16,
  was 8/14 as the totals 16/28 of the removed `setAutoSizePadding`), `setMinWidth`,
  `setMaxWidth` (a label too wide for the max is drawn smaller). Fitted widths are whole
  even pixels: the button art is a 9-slice (two mirrored halves below 8 x 14 px), and a
  fractional x or width shows a seam. Configure Buttons fits its mapping buttons every frame
  (fitMappingButtons): min = table width, max = half the free space to a neighbour beside it.
  `menupage 40..65` photographs it per virtual controller.

## HBC 1.10 agent (2026-10-07, 5.5.0)

- `hbc.py status` (a queue job: `.runs/agent_frames_job.py`, `.runs/agent_stack_rel_job.py`
  are the patterns, Python not bash -- the queue's bash cannot see C:/ paths) shows
  `safety.frames` (fps, late, worst_ms) and `safety.main_stack.deepest`. Lab mode has no
  network, so read these from a normal `hbc.py send` start.
- **libogc2's VIDEO_Init() clears the post-retrace callback.** The menu calls it
  (GraphicsGX.cpp), so the agent starts after `VIDEO_SetPostRetraceCallback(ScanPADSandReset)`
  or its frame pacing reads 0 (it wraps WiiStation's callback).
- `no_safety = HBC_AGENT_NO_BUTTONS`: WiiStation reads Reset itself (= menu); the agent would
  send Reset to HBC.
- `perf_stack_log(where)` (debug): main-stack depth to perf.log and stdout (`hbc.py lastlog`).
  Measured: menu 4.3 KB, after games 30 KB of 128 KB. One 128700 reading (release, 2026-10-07
  19:57) never reproduced in three later runs.

## The card folder (2026-10-07, 5.6.0)

- WiiStation's own files and the test games are in `sd:/wiistation/` (was `wiisxrx/`) on the
  bench Wii, the user's Dolphin folder and the test profile (moved 2026-10-08); before that
  `sd:/wiistation/isos/` on the Dolphin profile and the bench Wii, and chains name them there.
  RomDir1..4 (settings) are the browser's game folders; `menupage 70` photographs Load from SD.
- **A lab run that "starts but never runs or returns" = the Wii could not write the staged
  files** (5.6.0's first bench run: no `sd:/wiistation` on the card, lab_mkdirs made only what
  is below it). WiiStation then sat in its menu, out of reach: lab mode has no network for
  hbc.py. Now it makes the folder, a lost file answers FAIL and returns to HBC, and wii_lab.py
  exits on a non-OK reply. If a run still hangs that way, someone has to exit it on the Wii.
- Dolphin runs: give the first run after the card layout changes 60 s or more; Dolphin packs
  the SD folder before booting and a 22 s limit ended before the DOL started (0 frames, a
  two-line dolphin.log).

## SMB shares (2026-10-08, 5.7.0)

- `smb:` is `src/wii/fileBrowser/smb2dev.c` over libsmb2 (deps/libsmb2, patches in
  Docs/reference/BACKENDS.md). The user's share login is in their Dolphin `settings.ini`; never read
  or print the password. Runs take it unread: `SMB_FROM=<their settings.ini>` for
  dolphin_run.sh / wsx.sh, `--smb-from <file>` for wii_lab.py (kept out of run.info).
- Chain lines can boot from the share: `smb:/<folder>` then `.cue` (autoboot matches a
  substring). Autoboot waits up to 30 s for the mount. `menupage 71` = Load from Samba.
- DVD (5.9.0): `scripts/dvd_image.ps1 -Out X.iso -GameRoot <isos folder>` makes a test disc
  with Windows' IMAPI2 (as Explorer burns) plus a GameCube header so Dolphin inserts it; boot
  with `DOLPHIN_ARGS="-C Dolphin.Core.DefaultISO=C:/.../X.iso"`. Chain lines
  `dvd:/PSX Games/<game>` + `.cue`; `menupage 72` = Load from DVD. Same end state as SD
  (Ape Escape ram=c1f11dea, Frogger 900 vbl ram=0d083f06). No DefaultISO = empty drive.
  Dolphin's DVD reads do not show in its log (direct register reads); write a file to
  sd:/ from the code and read it with `scripts/sdimage_read.py <profile>/Load/WiiSD.raw`. A run's
  profile is deleted at its end: keep it with `KEEP_PROFILE=1`, or run on a named one (`WSX_PROFILE`).
  A Dolphin run whose SD folder changed spends ~40 s repacking before boot: give it 120 s.
- TWO WIIS: the bench Wii 192.168.8.213 (tests, always via the queue) and the PRODUCTION Wii
  192.168.8.200 (Monty's everyday console, real saves and data): read-only there unless he asks;
  status + screen before anything that changes what runs; never runs, cleanups or deletes;
  scripts/wii_targets.py refuses it in every test tool. AGENTS.md "The two Wiis".
- DVD on the bench Wii (2026-10-09): **its drive is broken** (it will not load retail Wii discs
  either, the user found), so it cannot test DVD reading. The drive (rev 0000 code 0002, 2006-05-26) never finishes
  spinning up a burned DVD+R or DVD-R (IMAPI2); debug builds write `sd:/wiistation/dvd.log`
  line by line (spin-up, drive ID, read commands, timeouts). A failed spin-up used to stall
  IOS -- every request, SD included -- for minutes to forever; fileBrowser-DVD.c now breaks
  the command and resets the drive (HW_RESETS bit 10): stall 34 min -> 33 s.
- wii_lab.py on "no results": waits up to 300 s for HBC, then saves `hbc.py crash`/`lastlog`
  and fetches dvd.log/lab.log/tty.log/perf.log (<512 KB each) into the run folder, so a
  hung run explains itself without the user; if HBC never answers it says the Wii needs a
  power cycle. Results now include tty.log and dvd.log.
- Heartbeat (debug builds, src/wii/hb_probe.c): sd:/wiistation/hb.log (the play build: debuglogs/hb_<boot>.log, one per boot), "ph" lines for every
  phase change (chain start/end, autoboot, load steps, game, dvd steps, message, lab report)
  and an "hb" line every 2 s (VI count, PS1 vblanks, guest PC, IOS call count, slowest call,
  current phase and its age, and every IOS call in flight > 500 ms with device and thread).
  All IOS_Open/Close/Read/Write/Seek/Ioctl/Ioctlv are wrapped at link time (Makefile_Wii), so
  library calls are covered. Read it first when a Wii run "freezes": a phase that never
  ends with no IOS call in flight is a wait in WiiStation itself, not IOS. ~190 KB/hour;
  wii_lab fetches it (after a failure up to 4 MB).
- A chain must never block on input: MessageBox setMessage/askMessage return at once during a
  chain and log the text ("message (chain N, not shown)" in tty.log/stdout, "ph message" in
  hb.log). The 2026-10-09 "8-hour freeze" was a "disc cannot be read" box waiting for OK.
- perf.log `smb:` line per game: requests, bytes, us (time the game waited), waits,
  req_us (requests' summed time in flight), inflight_max (running max), the pump thread's
  polls, cache hits, reconnects, and the socket calls under them (polls/recvs/sends, us
  each, bytes per recv). Read `cd: total_us` for the game's real wait.
- Speed (5.8.0, 2026-10-08): plain TCP to the bench Wii is ~1 MB/s (hbc-reborn
  `tests/netblock_run.py`, queue it: 0.80 MB/s at 4 KB calls, 1.05 at 16 KB, no more above);
  an SMB reply comes in at ~650 KB/s, ~1.3 KB per recv at ~2 ms per call. What helped: 16 KB
  requests, replies taken on a pump thread, the next 16 KB requested at once (5.7.0 waited
  7.8-8.8 s per 20 s of Ape Escape, 5.8.0 0.6-5 s). What did not: read-ahead of 64-256 KB
  (5.7-6.7 s: data sent ahead of a jump is wasted and in the way), recv sizes (data never
  piles up), SO_RCVBUF, a wait before recv, a connection per file. Wi-Fi noise between runs
  in one boot is up to 5x: interleave A/B lines and repeat them (.runs/hw_pipe_ab*).
- Correctness check: the same game from SD and from the share must get the same disc bytes.
  Since cdrNetDefer (src/core/cdrom.c) puts a drive read off while the share has not delivered
  the sector, a share game runs on other guest time, so `state:` ram/cycle/pc may part from the
  card's (the old "same `state:`" rule held only before it). The judged check is
  `scripts/smb_check.py same-cd RUN A B`: vsig's `cd` hash (a running hash of every sector the
  game got) at every sector count both games pass through, at least 50 counts (test S1 smb_bytes).
- Share test probes (debug/PERF_PROF builds only; tests S1-S4, Docs/testing/TEST_TIERS.md "SMB"):
  - Chain token `SmbBench=N` on a share line, a bit mask: 1 = the raw-read benchmark before the
    game (`smbbench:` / `smbbench_ms:` lines; each pattern line has `crc=`, the sum of crc32 of
    each reply seeded with its offset, which `smb_check.py crc` checks against the library copy),
    2 = 5 mount rounds (`smbmnt: round=N connect_us= login_us= list_us= n= stat_n= stat_p50_us=
    stat_p90_us= open_us= err=` per round, then `smbmnt: rounds=5 errors= <step>_p90_us=`; all in
    us; with 5 rounds the "p90" is the slowest round). 3 = both. Both run in Autoboot before the
    game, with the menu loop stopped: in a chain the last game is closed first (its image would
    stay open on the share), and each round and pattern calls `ws_alive()`: 48 s of benchmark,
    the rounds and a slow load had passed the agent's 60 s hang watchdog on the LRWii
    (.runs/smbt_ref2_lr2, "no hbc_agent_alive() for 60 s").
  - Input-script line `smbdrop <vblank>`: from that vblank on, at the first vblank with a share
    request pending (at most 120 vblanks later, then anyway), the share's socket is shut down
    (`smb2dev_drop`, `net_shutdown`), once; perf.log `smbdrop: vblank=<armed> at=<vblank it went>
    pending=<requests out> fd= ret=`. The device must reconnect (`smb: ... reconnects=1
    last_error="..."`). Test S3 smb_reconnect, input script `scripts/autoinput/smbdrop780.txt` (it
    goes on the card through the chain line; vblank 780 is mid-stream in Game of Life). Before
    2026-12-12 the drop was at 900, while the game read nothing (sector count 307 from 850 to 1050),
    and the line had no `at=`/`pending=`.
  - Dolphin reaches the share with `SMB_FROM=shared` (dolphin_run.sh / `wsx.sh --env`): the login
    of the user's own Dolphin card's settings.ini, taken unread. A Wii uses its own settings.ini's.
  - **Never `--fast` with a share game in Dolphin.** Unthrottled, guest time runs 30x or more ahead
    of the host's network while the guest waits on a socket: the mount took 90 guest seconds in about 2.4
    host seconds, the boot guard (src/wii/boot_guard.c, 90 s per start-up stage) fired, and its
    exit to HBC ended in an STM hot reset that Dolphin ignores: the run hung to its limit with no
    perf block (.runs/smbt_s1_d1, 2026-12-12; hb.log shows the `autoboot: open the folder` phase
    reaching vi=3600). guest-time numbers (`smbmnt:`, `smbbench:`) are only meaningful on a Wii.
  - References for S2/S4 live outside the repo: `$GAME_LIBRARY/refs/smb_mount/<wii>.json` and
    `smb_latency/<wii>.json`, written by `smb_check.py ref KIND WII RUN...` from two
    `smb_net_ref.txt` boots (each holds every measurement, median/min/max and where it came from).
  - S5 `smb_stream` (LRWii): `smb_check.py stream RUN` prints the boot's link rate (16 KiB over the
    median p50 of the 16 KB 1-in-flight `smbbench:` rounds) and each share/card silence pair with
    the >= 100 ms counts; the judge reads `k` and `min_kibs` from `refs/smb_stream/lrwii.json`
    (link below the floor: NO-RESULTS "link too slow"). Docs/testing/TEST_TIERS.md "SMB".
- Trap found: per-open malloc/free of the 128 KB windows made the second share game in a
  boot crash in Lightrec (fault site 6, map count 0). Not a use-after-free: the windows
  landed in the hole of the freed Lightrec state, the next game's 2.5 MB calloc failed with
  2.8 MB free, and the adapter ran on a NULL state (address 0 = PS1 RAM on the Wii, so no
  DSI). Fixed in 5.7.1: the state is kept across games, a NULL init is `fatal: code=0x84`.
  Reproduce without a share: 2 x 128 KB memalign per image fopen, freed in ISOclose
  (cdriso.c), and an SD chain of the same game three times. The windows stay a fixed pool.
- After changing a bundled library (deps/*/lib), the DOL now relinks (Makefile_Wii
  BUNDLED_LIBS); before, a rebuilt libsmb2 was silently not linked in.

- `menuclick <name> <n> [frame]` presses a Settings button by name at that menu frame (default 40):
  a setting by key and value (`menuclick FPS 1`), an action n times (`menuclick SaveSettingsSD 1`);
  names in src/ui/menu/pages/SettingsPages.h. One click per script (the last line wins). A modal
  MessageBox stops the menu frames, so a walk must dismiss it first. Save This Game, proven
  2026-10-18: `menupage 70`, `menukeys 60 A . . . . . . D A . . . . . . . . A` (open the Spyro
  folder, load the .cue, OK the info box), `menuclick SaveSettingsGame 1 600`, with `WSX_ISOS="Spyro the Dragon"
  KEEP_PROFILE=1 wsx.sh menu ...`; read the file back with sdimage_read.py from the kept profile.
  The file holds only the keys that differ from the staged settings.ini (or the defaults), never
  a global-only key (GamecubeMain.cpp GLOBAL_ONLY_KEYS); the message says how many it wrote.
  `wsx.sh run --settings FILE` stages a whole settings file; `--card DIR` stages a folder
  (`settings/` with a game's own file). Round trip of every key: scripts/settings_roundtrip.py.
- `menukeys` presses are ignored while a Wiimote IR pointer is valid (the menu follows the pointer): for scripted menu walks in Dolphin set the emulated Wiimotes' Source=0 in the run profile (restore after). Found 2026-10-11; a focus walk "passed" with no movement before this was known.

## Menu comparisons: wsx.sh menu (2026-10-11)

**`--pad` (2026-10-22): a GameCube pad on port 1**, the way Wii64 does it (`scripts/dsu_pad.py`, copied
from Wii64: a DSU/cemuhook UDP server Dolphin reads as pad 1; no keyboard, mouse or focus). Without
it the menu has no controller and Configure Buttons (`--page 40..65`) shows only empty buttons --
which is how the ANALOG combo's cut-off label shipped. `--set K=V,...` passes settings to the runs.
Game folders for a browser walk: `WSX_EXTRA_ISOS=DIR WSX_ISOS=FOLDER` (page 70 lists them; the
cursor starts on the first folder, so `menukeys 90 S . A` opens it: S is the pad's join press, see PadWiiSX.c).
**`menubrowse sd:/wiistation/isos/DimTest` (2026-11-27)** starts the browser in that folder (needs `menupage 70`), whatever else
is on the card: on the dev Wii's real card the first folder is one of the player's games and `A` loaded it (a "browser
walk" written against Dolphin's test card did, and the run then sat in the game: fixed, see below). A walk that has
the line and a `labwalk` marker line (a leftover `menubrowse` on a player's card never quits WiiStation) also ends like a lab walk in Dolphin (menu.log on the card; read it with `scripts/sdimage_read.py` with
`KEEP_PROFILE=1`, and run at least 45 s: a killed Dolphin loses the card's unwritten data). The report carries
`folder=<folder shown last> notes=<notices shown> loaded_game=<0|1>`; put `#expect folder=\S*DimTest` and
`#expect notes=[1-9]` lines in the walk so the verdict fails a walk that never showed the folder or notice
(scripts/autoinput/browser_list_walk.txt, browser_press_walk.txt). A walk that loads a game ends after its script
with `ok=0 ... loaded_game=1`; a lab chain with `menuopen` and `--single` runs (labend) are unchanged.
**A stuck lab run (2026-11-27):** `wii_lab.py` on its timeout sends `STOP` to TCP 4301 on the Wii (src/wii/lab_net.c
listener thread, started after GO); WiiStation then stops the game, writes menu.log (`ok=0 ... end=pc stop`), sends
the results and returns to HBC. It needs the CPU loop and IOS alive: a frozen one answers nothing, and the old
wait-for-HBC / power-cycle path applies.

- `wsx.sh menu NAME --dol A.dol [--dol2 B.dol] --page N` opens menu page N (`menupage N`) in
  each build and compares the still picture. `--input FILE` walks the menu frame by frame (a
  file of `menupage` and `menukeys` lines) and compares frame N of A with frame N of B.
- The menu runs on its own profile, `menu_NAME`, made from the template and removed at the end
  (`KEEP_PROFILE=1` keeps it). The run sets `Source = 0` on Wiimotes 1-4 in that profile's
  WiimoteNew.ini, and the child runs use the profile (`WSX_PROFILE`) without taking its lock.
  The user's own profile is never touched.
- Menu runs turn the FPS overlay off, so the only mask is the spinning logo. The logo boxes come from
  src/ui/libgui/MenuLayout.h and are padded by 12 px.
- `--page` takes the last still picture of each run: the page opens a few frames after boot,
  so the main menu is an earlier still. Check the picture in `before_after.png`.
- A walk prints how many times each run moved: changes above 2000 px after the menu settled. A
  focus move repaints a button. A page opening is not a press, so it is not counted. A walk with
  a `menukeys` line that never moves exits 2, with "the walk did not move the menu".
- Exit codes: 0 same, 1 differs, 2 the walk did not move, 3 nothing to compare or a usage error.
- Output: `.runs/menu_NAME/` (`before_after.png`, `input.txt`) and the runs `menu_NAME_a` and
  `menu_NAME_b`. Every frame is kept: about 220 MB per 1000 frames, so keep `--secs` short (the
  default is 20).
- Code: `scripts/menu_compare.py` (PIL). The Python does the comparing and the bash does the
  Wiimote switch and the restore.

- Parallel agents: every run gets its own profile, so runs in parallel need no copies. Two runs
  on different profiles go at once. Two on the same named profile: the second is refused by the
  lock, and the refusal names the holder (`scripts/profile.sh list`). Do not copy a profile by hand
  (2026-10-12: that is how `.dolphin_ui` and `.dolphin-shot` came to exist). One stray Dolphin made
  a menu highlight vanish in a capture, so a menu capture still wants the machine to itself.

## Max speed: `--fast` (2026-10-12)

Since 2026-11-09 `--fast` is the DEFAULT for `wsx.sh run` (with `--secs 120`); `--realtime` turns it
off. `chain`, `menu`, `state`, `abstate` and movie capture stay real time unless given `--fast`.

`wsx.sh run|chain ... --fast` runs Dolphin with `Dolphin.Core.EmulationSpeed=0` (FAST=1 in
dolphin_run.sh): about 2.1x on this PC, even single-core. Guest time is emulated, so frames are
pixel-identical to a normal run, and with `SoundRateControl=0 SoundTempo=0` (which --fast sets) the
audio dump is bit-identical too. `--secs` stays wall time: a fast run covers about twice the game;
chains end on their own vblank counts, so they are unaffected.

Why rate control is off: its ppm nudge follows the ring fill when the Wii audio callback fires, and
that interleaving is not exactly reproducible under Dolphin (the callback lands a tick or a few PSX
cycles apart between runs, even single-core with a fixed RTC). Settled 2026-10-13 (try/audio-sync,
`scripts/chains/spyro_speech.txt`, debug probes below): host timing does NOT reach the emulated
side. Two rate-controlled runs agree on every vblank's vsig, on the final RAM/VRAM hashes and on
the hash of every frame the mixer fed the resampler (perf.log `state: ... spu_hash=`); only the
resampled output (`out_hash=`) differed. Three things made it part early, two fixed:
- the resampler applied a new nudge at whichever sample it had reached when the callback ran
  (now once per `resample_feed`), and the ring's write index was published per frame, so the
  callback read a half-written feed (now once per feed). Before: output parted at the first
  sound (10.3 s); after: debug runs identical for all 5400 vblanks, release runs to 122 s.
- `timeGetTime()` (the limiter's tick) jumped every 2^32 us of the RTC-based time base (71.6 min,
  phase set by the boot second): FrameCap dropped a "stall", ran 125 ms ahead, the ring overflowed.
  Runs booted in different seconds then parted even with the rate control OFF (main: 33 s with
  `CustomRTCValue=1000002521` vs `1000000000`). Fixed: the tick counts from its first call.
What remains is the callback crossing a feed boundary by a tick: a rate-controlled release pair
can still part after a minute or two, by a few LSB. Keep `SoundRateControl=0 SoundTempo=0` for
`wsx.sh audio`. Probes: `aq_NN.bin` (one record per SDL callback: vblank, cycle, mixer frames,
queue, ppm, Wii time, resampler output so far) and `scripts/aq_cmp.py A [B]` (latency, ppm range,
emulated/Wii drift; with two files the first request where they part); perf.log `state: ... tb=
limit_drop_tb=` (the first limiter debt drop). Pin Dolphin's clock for a repeatable boot with
`--env "DOLPHIN_ARGS=-C Dolphin.Core.EnableCustomRTC=True -C Dolphin.Core.CustomRTCValue=N"`.
