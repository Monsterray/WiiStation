# GPU command parser: measurement and design (2026-12-15)

Context: `Docs/plans/HW_SPEEDUP_PLAN.md`. The cycle profile ranked `GL_GPUwriteDataMem` (the GP0 word parser) first among
host functions (4.9-7.3% of busy samples). This note measures what the parser really costs and what a rewrite could win.

## Measurement (devwii, `deep` build, chain `hw_gameplay`, whole plays; `gpusplit:` line of perf.log)

`gpusplit:` times the parser, the primitive handlers and the software off-screen path separately (the probe itself costs
a little: two time-base reads per command, so the shares are slight over-estimates). "Busy" = the emulation thread's cycles
(PmcSet 1 runs: Spyro 30%, CTR 45%, Crash Bash 34%, Crash 3 37% of wall).

| game | parse % wall | parse % busy | prim handlers % wall | prim % busy | us per prim | off-screen soft % wall |
|---|---|---|---|---|---|---|
| Spyro | 0.88 | 2.9 | 8.43 | 28 | 3.2 | 0.19 |
| CTR | 0.94 | 2.1 | 11.13 | 25 | 4.1 | 0.20 |
| Crash Bash | 0.92 | 2.7 | 6.83 | 20 | 1.8 | 0.89 |
| Crash 3 | 0.85 | 2.3 | 9.56 | 26 | 3.6 | 1.29 |

- The parser (the per-word command loop, without the handlers) is 2-3% of busy time. A rewrite that halves it wins about
  1-1.5% of cycles. That matches the profile's line attribution (command loop about 45% of `GL_GPUwriteDataMem`, the
  byte-reversed word loads in `gpu.h` about 15%, `efbSync.inc` about 11%).
- The primitive handlers (`primFunc[cmd]`: texture lookup, state, GX emit) are 20-28% of busy time, at 1.8-4.1 us
  (1300-3000 cycles) per primitive. That is where the GPU cost is; the parser is a tenth of it.

## Design A: fast path in `GL_GPUwriteDataMem` (small, safe, about 1-1.5%)

Today every word goes through the state machine (`gpuDataC`, `gpuDataP`, `primTableCX`, `PUTLE32` into `gpuDataM`).
Proposal, for the common case only:
1. At the top of the loop, when `gpuDataC == 0` and the command is fixed length (`primTableCX[cmd]` is 1..128, so not the
   polyline codes 254/255) and the whole command is in the block (`i - 1 + len <= iSize`): copy `len` words with one
   unrolled copy into `gpuDataM` (or, after the audit below, hand the handler a pointer into `pMem`), then run the same
   post-command code (OffscreenSoftDraw, frame-skip bookkeeping, EfbBeforeGxCommand, `primFunc`).
2. Everything else (a command split over two blocks, polylines, VRAM transfers, `0xE2` texture window) keeps the old loop,
   so the old path stays the reference.
3. In-place handoff only if no handler writes into its data buffer: audit every `prim*` in `gpuPrim.c` and the soft
   handlers for stores through the data pointer (a store would corrupt PSX RAM). Until then, copy.

Risks and checks:
- State carried across calls (`gpuDataC`, `gpuDataP`, `gpuCommand`, `gpuDataM`) is part of the save state (`GL_GPUfreeze`):
  the fast path must leave them as the slow path would (0 after a complete command).
- `E2` also copies to `g_gp0TexWindow`; `dwActFixes & AUTO_FIX_GPU_BUSY` sets `iFakePrimBusy`: keep both in the fast path.
- `GL_GPUdmaChain` with `gpuTiming == ACCURATE` calls `gl_dma_cost`, which walks the words again: untouched, but a second
  cost to look at if the parser change is not enough.
- Proof: `wsx.sh frames A B` identical on the four `hw_gameplay` plays and library20; `abcheck` full (not `--quick`);
  then cycles per vblank on devwii (`PmcSet 1`, two runs each, noise is 0.03%): the gate is at least -0.5%.

## Design B: the primitive path (large, needs its own profile; 20-28% of busy time)

At 1300-3000 cycles per primitive there is room, but the hprof profile is flat inside it (`_ogx_apply_state`, `ogx_same`,
texture sub-cache lookup, `glTexSubImage2D`, `BuildClutCacheKey`, each 1-2%). Next measurement before any design: split
`prim_us` by handler class (`gpu_cls_ticks` already counts by `command >> 5`: polygons, lines, sprites, tiles) and by phase
(texture lookup, state apply, vertex emit), on CTR and Crash 3. Candidate directions, none measured yet: batch consecutive
primitives that share state so `ogx_apply_state` runs once; skip the state compare when the previous primitive set it;
cache the CLUT key per texture page.

## Order

1. Design A (about a day, bounded gain 1-1.5%), only if the proof above passes.
2. The class/phase split for Design B (one `deep` run on devwii; `chain_table.py --detail gpu` already prints the classes).
3. A Design B experiment chosen from that split.
