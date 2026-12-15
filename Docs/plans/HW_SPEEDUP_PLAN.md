# Speed plan from the hardware measurements (2026-12-14)

Source: `Docs/research/HW_MEASURE_2026-12.md` (devwii, library20 intros and four recorded plays, PmcSet 1/2/3/4/5,
hprof event 3). Tools: `scripts/pmc_report.py [--window]`, `scripts/pmc_check.py`, `wsx.sh build debug pmc|hprof`.

## What the numbers say

| Fact (measured) | Value |
|---|---|
| Data-miss stall share of cycles | 0.9-7.0%, mean 4.3% (gameplay 3.2-4.8%) |
| MEM2-served loads, upper bound on cost | mean 2.5% of cycles |
| IPC | 0.84-1.19, gameplay 0.97-1.05 |
| Mispredicts per 1000 instructions | intros 2.5-6.0, gameplay 5.7-9.9 |
| Instruction-cache misses | CTR play: 24 k L1 + 7 k L2 per vblank, about 4% of cycles (estimate, assumed miss costs) |
| Host interrupt time | 0.3-0.4% of wall time |

Memory is at most about 7% of cycles in total. The rest is instructions executed. So: no MEM2->MEM1 move for speed,
and the work below is ordered by expected gain per effort.

## Steps (each: build, measure with the same chain before and after, keep only if cycles per vblank drop)

Measure every step with `PmcSet=1` (cycles, instructions, mispredicts) on `library20` plus `hw_gameplay`
(`pmc_report.py --window`). Compare cycles per vblank, not IPC alone: a change that executes fewer instructions can
lower IPC and still win. Behavior-neutral changes: `abcheck --quick`; anything touching emulation: full `abcheck`.

0. **DONE 2026-12-14: cycle profile of the heavy plays (no code), results in HW_MEASURE_2026-12.md.** Jit is only 25-32% of
   time; host code is the rest: GPU data-write path 7-15%, GTE 6-9%, SPU 4-12%, OGX state 4-5%, lightrec_rw 2-3%. New first
   candidates: (a) `GL_GPUwriteDataMem`, (b) GTE call-outs (PERFORMANCE_PLAN C2), (c) SPU mixer (step 4), (d) OGX state
   compare (`ogx_same`, `_ogx_apply_state`). Steps 2-3 reach only the 25-32% that is jit. Next: a cycle-level look at
   (a) and (b) by source line (`hprof_view --elf`, `hprofevent 0`).
   Original step text:
1. **Cycle profile of the heavy plays (no code).** Run `hprofevent 0` (cycles) on the `hw_gameplay` games on devwii, rank
   functions by share, split Lightrec output (jit) from host code. This names the real targets; steps 2-5 are
   candidates until it does. Cost: one build, one queue job.
2. **Instruction-side misses (CTR first).** Check Lightrec block size and layout: code-buffer size, block alignment,
   whether hot blocks are spread across the L1 I-cache sets. Hypothesis, not yet checked: a smaller or better-packed
   code buffer cuts the 24 k L1 I-misses. Test with `PmcSet=3` (l1) beside `PmcSet=1`.
3. **Branch mispredicts in recompiled code (5.7-9.9 per ki).** Look at how Lightrec ends blocks (indirect jumps through the
   block lookup; `lightrec_find_block` shows in the MEM2 profile). A direct-jump block link or an inline cache on the hot
   exits would cut indirect branches. Check with `PmcSet=1` mispredicts and `PmcSet=5`.
4. **SPU mixer (`do_samples`, about 9% of MEM2 loads and a top cycle user).** Fewer instructions per sample (skip silent
   or muted voices, a fixed-point loop the compiler can pair). Verify with `wsx.sh audio A B` (audio must stay
   identical) before and after.
5. **FMV 24-bit read (`_ogx_scramble_rgb24`, 22-47% of MEM2 loads in FMV games).** The read is compulsory, but the loop is
   a candidate for paired loads or a wider read. Small gain; do it only if the step 1 profile shows it is high in cycles
   during FMV. Verify with `wsx.sh frames A B` (frames must stay identical).
6. **Profile hygiene.** The `__lwp_heap_blocksize` samples (6-22% of MEM2 loads) are probably `mallinfo()` in
   `pf_mem_snap` (cdriso.c, PERF_PROF only; not traced). Confirm with an `hprofwatch` or a caller trace; if so, make the
   snapshot rarer so debug profiles are cleaner. No effect on release.

## Not worth doing (from the data)

- MEM2->MEM1 moves of SPU RAM, texture sub-cache tables or the CD ring: each about 0.2-0.3% of cycles.
- Interrupt handler work: 0.3-0.4% of wall time.
- More counter-set work: the sets are verified (thread filter, threshold split); new sets only when a step needs one.

## Open items

- FF7: threshold-6 count above L2 data misses (7602 vs 6522 per vblank). Guess: uncached register loads count as slow
  loads. Not tested; matters only if MEM2 numbers are used for a decision on FF7.
- Instruction-miss cost (about 4% for CTR) uses assumed cycles per miss; step 1 or a threshold-style set for
  instruction misses would give a measured figure.
