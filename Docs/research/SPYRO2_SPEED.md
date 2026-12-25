# Spyro 2: how fast it runs, and what is left to improve (2026-12-22)

**Short answer:** Spyro 2 is not slow on the Wii. It holds 1.00x in the attract demos and in 10 minutes of play,
and the emulator is idle about 60% of the time. Long play does not get slower. Two small things are left to see: a
late picture every 3.4 seconds, caused by how WiiStation reads the `.sub` file, and a few heavy scenes where the game
itself drops from 30 to 20 fps.

Update 2026-12-25: the late pictures are fixed (530db30f, issue #85). The runs of this page are in the benchmark
database as `wt/spyro2-perf/s2_*`; their files went with the worktree.

## What was measured

| Case | Wii | Length | Speed | Emulator busy | Pictures |
|---|---|---|---|---|---|
| Attract demos, nothing pressed | LRWii | 3 min | 1.00x | 34% | 30 fps; the ocean demo about 28 (2% of all pictures came at 20 fps pace) |
| Play: Glimmer, then the Summer Forest hub | LRWii | 10 min | 1.00x | about 35% (24-43% by scene) | 30 fps outside loads |
| Monty's own session, 2026-12-17, from USB | production, logs only | 65 min | 1.00x | 36% (26-47% by minute) | 30.0 fps in nearly every minute outside loads |

- The first two are new runs with develop b2ca7c32 and the `pmc` probe build (costs about 8% against release).
- The play run is the recording of 2026-10-21 (to vblank 14163), then generated wandering. It is not a full playthrough:
  only Glimmer and the hub were covered. Monty's session covers more, but has no per-frame timeline.
- 1.00x is against the frame limiter's own rate (59.82 Hz by default, 59.94 Hz with Monty's `FrameRate=1`).

## Does long play get slower?

No. In Monty's session the busy share was 26-47% in the first 12 minutes and 28-43% in the rest. In the 10-minute run
the busy share follows the scene, not the clock. Compiling costs under 0.02 ms per vblank after the first visit to a
scene, and free MEM1 stayed level. ee154bb9 (issue #83) had already removed the one long-play problem, the loud sound gaps
when all compiled code was thrown away; no such gap came back.

## Where the time goes

Milliseconds per vblank, out of 16.7. LRWii, `pmc` build.

| | Light scene (play 16800-18000) | Usual (play 9000-9600) | Heaviest play (15600-16200) | Heaviest demo (8400-9000) |
|---|---|---|---|---|
| Game code (Lightrec, with GTE) | 2.4 | 2.6 | 3.1 | 3.1 |
| Graphics (OpenGX plugin) | 1.5 | 1.8 | 2.5 | 2.8 |
| Sound | 0.5 | 0.5 | 0.6 | 0.7 |
| CD reads, compiling | < 0.02 | < 0.02 | 0.02 | 0.01 |
| Interrupts, timers, the rest | 0.6 | 0.7 | 0.7 | 0.8 |
| **Busy** | **5.0 (30%)** | **5.6 (34%)** | **6.8 (41%)** | **7.3 (44%)** |
| Waiting for the next frame | 11.7 | 11.1 | 9.9 | 9.4 |

- Heavy scenes do more of everything that comes with more polygons: about 1 ms more graphics and 0.7 ms more game code.
- The graphics chip is not the limit: it is busy 9-11% of the time, and the CPU waits for it 0.2-0.3% of the time.
- CPU profile (devwii, `hprof` build, share of busy time): compiled game code 30%, `gteRTPS` 8.5%,
  `GL_GPUwriteDataMem` 7.5%, everything else 3% or less each.
- The `deep` build (about 50% flat-out cost, load 40-66%) puts the GTE at 4.7% of the wall and polygon drawing at 9.9%.
  Use it only for shares.

## Pictures that come late

Three different causes, kept apart:

1. **WiiStation: the `.sub` file, every 3.4 s. Measured.** Issue #85. The `.ccd` image has a `.sub` file. WiiStation reads it
   512 sectors (48 KB) at a time on the emulator thread (`src/features/disc/sub_cache.h`, `SUB_CACHE_SECTORS`;
   `cdriso.c` `ISOgetBufferSub`). While music streams, that is one read every 512 / 150 = 3.4 s, and the picture then
   comes about 9 ms late. The next frames catch up, so speed stays 1.00x and the sound is not hurt.
   - Same demos, same Wii: 44 late pictures with the `.ccd`, 7 with the `.cue` copy of the game (no `.sub`).
     The four `.ccd` legs gave 44, 47, 44 and 46.
   - In three older runs, 70 of 94 late pictures fall within 2 vblanks of a 512-sector boundary; the others are
     mostly at scene starts.
   - Not measured: the size of the delay from USB. How visible it is on a TV is a guess: one picture held a little
     longer. Every `.ccd` game that streams and polls the drive position should have it.
2. **The game itself: 20 fps in heavy scenes. Measured.** In the ocean demo (vblanks 3900-5000), 72 of 503
   pictures took 3 vblanks instead of 2. The Wii was only about 39% busy there, so this is the emulated PS1 running out of time.
   Spyro 2 uses `CpuSpeed` Auto (100%); it has no built-in override as CTR has.

   | Timing, attract demos | 20 fps pictures | Busy |
   |---|---|---|
   | Fast, 100% (default) | 88 | 34% |
   | Fast, 150% | 2 | 38% |
   | Accurate, 100% (Monty's settings) | 93 | 33% |
   | Accurate, 150% | 4 | 38% |

   The speed stays 1.00x at 150%, and the demos follow the same route. Not checked: whether a real PS1 drops the same
   frames. A PS1 may well be slower here, because WiiStation's emulated GPU takes almost no time to draw.
3. **Scene starts. Measured.** Entering a scene costs one to three frames of 35-70 ms, for compiling and texture
   uploads (issue #64 covers the texture part). It happens at the cut, not in the middle of play.

The frames of 40-85 ms elsewhere in the two new runs sit on this test's own reports and picture dumps: the log write
holds the SD card while the game wants a sector. They are the probes, not the game.

The black screens between scenes last 5.7-8.2 s for the demos. They have the same length in all five legs, so they are
set by the emulated CD drive and the game, not by the Wii's speed.

## What to work on, in order

| | Work | Expected gain | Evidence |
|---|---|---|---|
| 1 | Done in 530db30f (2026-12-23, issue #85): the `.sub` is read ahead on the read-ahead thread | Late pictures in the demos 43 -> 8 on a Wii | Measured: runs `late_base_1223`, `late_new_1223` |
| 2 | `CpuSpeed` 150% as Spyro 2's built-in default, as for CTR | The 20 fps stretches become 30 fps in heavy scenes; about 4 points more load. Little change in ordinary play, which is already at 30 | Measured in the demos; a longer play test at 150% is still needed |
| 3 | Shorter stalls at scene starts (issue #64) | One to three frames per scene change | Stalls measured; the gain is a guess |
| - | Not worth doing for Spyro 2: a faster CPU core, GTE or graphics plugin | None to see: the Wii waits 60% of the time | Measured |

The second can be tried today without a new build: set CPU Speed to 150% for this game.

Still open: Monty's 65-minute session (play build of 2026-12-17, before the #83 fix) had 5 sound-gap events. Two came from the emulator
falling behind (62 and about 130 ms). Three came from the music stream running empty (110-250 ms), with no slow disc read
logged. The runs here had none, so their cause is not known.

## Repeat it

`python scripts/wii_run.py NAME scripts/chains/CHAIN.txt --dol DOL --wii lrwii`

| Chain | DOL preset | Run (in the `spyro2-perf` worktree's `.runs/`) |
|---|---|---|
| `spyro2_speed` | pmc | `s2_speed_pmc` |
| `spyro2_cpuspeed` | pmc | `s2_cpuspeed_pmc` |
| `spyro2_split` | deep, hprof | `s2_split_deep` (LRWii), `s2_split_hprof` (devwii) |

`python scripts/frame_pace.py .runs/NAME/vtl_01.bin` counts the 30, 20 and late pictures. Older runs used:
`hw_spyro2_dev_lrwii_1220`, `hw_spyro2_dev_devwii_1220`, `wt_code-clean/lr_zone8`, `prod_logs_1219`.
