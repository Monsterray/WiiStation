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

The per-class and per-phase split needed no new run: the `deep` run above already carries it (`chain_table.py --detail gpu`,
percent of wall, whole plays on devwii):

| | prim | poly | ogx draw | tex select | state | rect | other |
|---|---|---|---|---|---|---|---|
| Spyro | 8.43 | 7.73 | 2.99 | 1.39 | 2.10 | n/a | 0.70 |
| CTR | 11.13 | 10.52 | 3.57 | 2.59 | 2.47 | 0.02 | 0.59 |
| Crash Bash | 6.83 | 5.76 | 2.48 | 0.50 | 1.73 | 0.97 | 0.10 |
| Crash 3 | 9.56 | 8.70 | 3.34 | 2.21 | 2.35 | 0.62 | 0.24 |

- **Class:** polygons are 84-95% of `prim_us` (rects 0-14%, lines and fills are noise). Polygons, not sprites, are the target.
- **Phase, inside polygons:** the OpenGX draw call (`ogx_draw_ticks`, about 1.1 us per draw on Spyro and Crash Bash) is 34-43% of
  the polygon time; texture sub-cache selection (`SelectSubTextureS`) is 9-25% (CTR and Crash 3 are the high ones, Crash Bash the
  low one); state apply is 23-30%. State changes run 1.2-1.4 per draw.
- **Caveat:** `state_us` (the GX state flush) and `mode_us` (`SetRenderMode`, 0.5-0.7 us per call, roughly the same total as
  `state_us`) very likely overlap, so do not add them. The remainder of the polygon time (what is left after draw, texture and
  state) is 9-18% (about 0.8-1.9% of wall), probably vertex setup and clipping in `prim*`; if `state_us` is nested inside the draw call this figure is larger.
- **The state-skip counters read zero.** `gxcache: sets=0 skips=0` in every block: `ogx_state_sets` / `ogx_state_skips` exist in
  `perf_prof.h` but nothing in `gc_gl.c` increments them in this tree. So how many of the 1.2-1.4 state changes per draw are
  redundant is not measured yet.

Candidate directions, ranked by what the split supports (none built):
1. **Redundant GX state sets are already skipped.** `deps/opengx/gc_gl.c` has a GX state cache (`ogx_same`, `OGX_STATE_CACHE=1`, one generation counter), so `state_us` is the cost of applying state with that cache on, not of redundant writes. The `sets`/`skips` counters that would show the hit rate are compiled only under `PERF_PROF_GPU`, which the `deep` preset turns off, so they read 0. A count needs them gated on `PERF_PROF_GPUSPLIT` too (a two-line change, uncommitted in this worktree). The first deep build with that change hung devwii at start-up (the DOL never connected back; HBC returned after 630 s); the old `deep.dol` ran clean as a control. The unpatched rebuild is byte-identical to the old `deep.dol` (same sha256), so the build is deterministic and the two-line patch alone triggers the hang; the patched DOL boots and runs clean in Dolphin (120 s Spyro run, VERDICT OK), so it is hardware-only and layout-like (the patched DOL is 128 bytes smaller: inlining changed). Cause not found; not chased.
   **Host count (Dolphin, Spyro intro, counts are valid even though host timing is not):** `gxcache: sets=847864 skips=26876386`, so 97% of GX state writes are already skipped, at about 15 skips and 0.5 sets per draw (1.84M draws, 2.56M apply calls in the same block). The state cost is therefore the evaluation (about 15 compares per draw through `ogx_same` plus the apply function), not GX writes. Batching primitives to cut GX state writes has little left to win; the lever is evaluating less (dirty flags set by the PS1 side that changed, instead of comparing every slot per draw). Upper bound stays the state share, 1.7-2.5% of wall. The counter patch is not committed because of the hang.
2. **Texture selection: tried, no gain (2026-12-15).** `SelectSubTextureS` hashes the whole palette for every textured primitive (`BuildClutCacheKey`: 8 word pairs for 4 bit, 128 for 8 bit). A memo that keeps the last palette bytes per slot and reuses the fingerprint while a `memcmp` still matches gives bit-identical keys (verify build, abort on any mismatch: clean on all 17 `library20` games). On devwii (`hw_gameplay`, `texsel` % of wall, before to after): Spyro 1.39 to 1.34, CTR 2.59 to 2.61, Crash Bash 0.50 to 0.54, Crash 3 2.20 to 2.11; cycles per vblank not separately measured because the split already shows nothing. Why: in the `texsel:` split about half of CTR's texture time is real uploads (`load_us`, 16k loads) and the search; the hash was only about 0.2% of wall on Spyro. Dropped, not merged (patch kept outside the repo). The remaining texture time is uploads and the sub-cache scan, which a last-texture shortcut would not touch.
**Dirty-flag skip of the TEV stage setup: faster, committed (2026-12-15).** `setup_render_stages` (about a dozen cached TEV and channel setters per draw) is now skipped when its inputs (texen, color mode, blend, ABR, pass, semi type, mask mode, texture maps, constant color), the cache generation and a new count of stage-slot changes (`ogx_stage_chg`, bumped on every miss or forget of a stage slot) are all unchanged since its previous run; a rerun would find every setter a hit, so skipping it leaves identical GX state. `GX_SetTexCoordGen` (uncached) is still issued. Proof: a verify build (`-DOGX_STAGE_VERIFY=1`) reruns the full function on every skip and aborts if it would have changed a slot: clean on all 17 `library20` games (Dolphin). Devwii, `hw_gameplay`, percent of wall, before to after: `state` Spyro 2.10 to 1.61, CTR 2.47 to 2.05, Crash Bash 1.73 to 1.21, Crash 3 2.35 to 2.09; `poly` 7.75 to 7.23, 10.50 to 10.09, 5.76 to 5.18, 8.70 to 8.32; `load` 48.1 to 47.3, 62.3 to 61.8, 51.8 to 51.3, 51.8 to 51.5. That is 0.4-0.6 points of wall (about 1-1.5% of busy time). `state_us` is nested inside `ogx_us`, so the `ogx` column falls by the same amount: the two must not be added. Left to try in the same spirit: the ZMode, AlphaCompare and blend setters before the stage setup, and the mask-exact Z mode and projection block after it (state is still 1.2-2.1% of wall).

3. The OpenGX draw call itself (the largest share, 2.5-3.6%) is GX FIFO writes; cutting it means fewer vertices per primitive
   or batching, which needs item 1's counts to judge.

## Order

1. Design A (about a day, bounded gain 1-1.5%), only if the proof above passes.
2. Done: the class/phase split (above). Next: wire the state-skip counters and count redundant sets (one `deep` run).
3. A Design B experiment: state-equality skip or texture-selection cache, whichever the counts favor.

## Fast hit for the Z, alpha and blend setters

The three per-draw setters (ZMode, AlphaCompare, BlendMode) already went through the GX state cache, but every hit compared seven arguments after an extra call. `OGX_HIT4` compares only the arguments each slot uses; a miss still goes through `ogx_same`, so the result is identical. Devwii `hw_gameplay` (percent of wall, `gpd_stage` to `gpd_fast`): state 1.61 to 1.41 (Spyro), 2.05 to 1.81 (CTR), 1.21 to 1.04 (Crash Bash), 2.09 to 1.87 (Crash 3); poly falls by about 0.2 in each. Speed unchanged.
