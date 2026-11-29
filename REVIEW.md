# WiiStation review

## Plan

Each finding records its trigger, its effect, the smallest safe fix, and the check that shows it (a test where one can be written).

| Subsystem | What to trace | Check |
| --- | --- | --- |
| CPU (Lightrec, `lightrec.c`, `deps/lightrec/`) | PS1 code -> compiled block -> IRQs at block ends | `vsig_cmp.py`, `replay_check.py --all`, ps1-tests |
| GPU (OpenGX `src/plugins/gpu/gles/`, soft `src/plugins/gpu/soft/`) | GP0 command -> GX draw or software raster -> XFB | `wsx.sh frames A B` = 0 different, ptrace/vramio |
| SPU / XA / CDDA (`src/plugins/dfsound/`, `spu.c`) | sector -> XA ring -> mixer -> resampler -> AI/DSP | `wsx.sh audio A B` bit-identical (rate control off) |
| CD (`src/wii/fileBrowser`, CHD/PBP loaders) | file -> sector cache -> CD-ROM controller | `cd_*` chains, `cd_hash_check.txt` |
| Memory | MEM1 / MEM2 per game, between chained games | perf.log `gameclose:`, `chain_table.py` memory line |
| Menus (`src/ui/menu`, `libgui`) | input -> frame -> XFB | `wsx.sh menu A --dol X --dol2 Y` |
| Achievements | rcheevos client -> HTTPS -> toast | `ach_*` chains, `achdump` |

## Findings

### 5.17.0: tools

| Kind | Change | Check |
| --- | --- | --- |
| Tools | wii-homebrew-kit adopted: line endings LF, `.editorconfig`, `tests/host/hostcheck.h`, the kit's address comparison in `scripts/wii_targets.py` (protected Wiis can be added by `$WII_PROTECTED` or `.dev/wiis.json`, never removed) | `python scripts/wii_targets.py`, `python -m unittest tests/test_line_endings.py` |
| Tools | `scripts/benchdb.py`: every chained run in `bench.sqlite` of the baselines store outside git (`WS_BASELINES`, default `C:/wiistation-lib/baselines`); perf.log line 2 names the version and probe gates | `benchdb.py backfill`: 1113 runs, 3336 game results |

### 5.17.0: memory

| Kind | Change | Check |
| --- | --- | --- |
| Fix | CTR after Spyro in one chain ran MEM1 out (libogc v3 malloc has no MEM2 fallback; Lightning uses a NULL `jit_alloc`): Lightrec/Lightning in a 4 MB MEM2 TLSF pool, capped; XA ring, chain list, overlay buffer in MEM2 (dbf0054a, b5d837a6) | bench Wii: malloc 5904 KB after every game, lowest MEM1 1600 KB |
| Optimization | The three XFBs in MEM2 (1.8 MB of MEM1 back) | Dolphin frames/menus identical; bench Wii library20 speed identical, load 30.8 -> 30.7%, lowest MEM1 1600 -> 3400 KB |

### 5.17.0: benchmark

| Kind | Change | Check |
| --- | --- | --- |
| Measurement | First clean speed-preset baseline: `library20.txt` on the bench Wii, 17 games at 0.98-0.99x, mean load 30.8% (Gex 2 50.6%, Gex 3 46.4%, FF7 37.9%) | `.runs/bench517_lib20`, `benchdb.py latest --platform wii --preset speed` |

### Next

- Gex 2 / Gex 3 carry the most load (psx 24%, hle 5.6%): the first games to profile (`build debug hprof`).
