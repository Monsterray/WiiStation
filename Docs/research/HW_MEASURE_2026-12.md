# Hardware measurement: where the CPU time and the MEM2 loads go (2026-12-14)

Branch `try/hw-measure`. Run on devwii, `scripts/chains/library20.txt` (17 games, 1200 vblanks each, no input),
one boot per counter set (`--set PmcSet=N`), `wsx.sh build debug pmc`; hprof event 3 with `scripts/chains/hprof_m2.txt`.
Runs: `.runs/hw_pmc1` (stall), `hw_pmc2` (mem), `hw_pmc3` (l1), `hw_hprof_m2`. Source of the selects: wii-bench
`cpu.pmc.mmcr0-options`, `cpu.pmc.pmi-sampling`, `cpu-cache.miss-counters.pmc`, `memory.mi.request-counters`.

Counters count the emulation thread only (MMCR0[DMR] + MSR[PM] in that thread; interrupt handlers and the limiter
wait are out). A mem or l1 figure per vblank is a count over the run / 1200 (the sets are separate boots).

## Results per game
```
game                                 ipc  dmiss% mispr/ki   m2/vbl  m2cyc%  l2d/vbl  l2i/vbl  l1i/vbl   irq%   mi_rd/s
Ape Escape [U] [SCUS-94423].cue     1.09     2.4     2.49      284     1.8     1475     1093     4776    0.3    274697
Crash Bandicoot 3 - Warped [U] [SC  1.04     3.5     5.97      495     2.3     2724     2486     9274    0.3    561923
Crash Bash [U] [SCUS-94570].cue     1.16     1.2     4.02      219     0.8     1425      961     5148    0.3    262016
Crash Team Racing [U] [SCUS-94426]  1.19     0.9     3.42      246     0.6     1324     1020     5382    0.3    259092
Dino Crisis 2 (USA).cue             0.96     7.0     3.88      770     3.1    10416     3068    11811    0.4   1224837
Final Fantasy VII [U] [Disc 1] [SC  1.06     5.9     5.91      390     1.2     6514     1263    10550    0.3    900315
Frogger (USA).cue                   1.10     4.3     4.11      636     2.9     5273     2000     8616    0.3    695390
Gex (USA).cue                       1.11     4.0     3.87      450     2.4     4182     1474     7654    0.3    543398
Gex 2 - Enter the Gecko [NTSC-U] [  1.13     2.6     5.03      671     1.7     6471     2657    19948    0.4    882065
Gex 3 - Deep Cover Gecko [NTSC-U]   1.10     3.1     5.65      719     2.0     5780     2767    16663    0.3    844727
Medievil [U] [SCUS-94227].cue       1.08     5.2     4.14      805     3.4     6822     2539    11913    0.4    903548
Micro Machines V3 (USA).cue         1.03     5.4     3.69      899     3.7     6803     3135    10755    0.4    946599
padtest.cue                         0.84     6.6     4.66      513     4.4     6777     1535     4887    0.3    650354
padtest.cue                         1.10     3.9     4.21      609     2.6     2728     2494     8680    0.4    542794
Point Blank (USA).cue               1.06     5.9     4.39      891     3.7     8095     2477    10404    0.3    972441
Resident Evil 3 - Nemesis (USA, Ca  1.02     6.2     3.41      660     3.4     6116     1837     7449    0.3    758141
Spyro the Dragon [NTSC-U] [SCUS-94  1.01     4.4     5.40      691     3.0     4591     2105     6547    0.3    649228
```
ipc = instructions/cycles. dmiss% = L1 load-miss cycles/cycles (PMC3 sel 15). mispr/ki = mispredicted branches per 1000
instructions. m2/vbl = loads served by MEM2 per emulated vblank (PMC1 sel 10, threshold 40). m2cyc% = m2 x 137 cycles /
cycles per vblank: an upper bound of the cycles the CPU waits on MEM2 loads. l2d/vbl = L2 data misses (MEM1 + MEM2,
loads and stores). l2i/vbl, l1i/vbl = L2 and L1 instruction misses. irq% = time in interrupt handlers, percent of wall
(`hostirq:`). mi_rd/s = MEM1 CPU-read requests of 32 B per second (`memtraffic:`).

## What it says
- The CPU is **not** waiting on memory. Data-miss stalls are 0.9-7.0% of the cycles (mean about 4%); MEM2 loads at most
  0.6-4.4% (mean about 2.5%, upper bound). IPC is 0.84-1.19 (mean 1.06): the time is instructions executed.
  At these loads (15-48% of the wall) the Wii has idle time; the limiter spin used to be inside the old IPC of 0.73.
- Mispredicts: 2.5-6 per 1000 instructions. L1 I-misses 5-20 k per vblank, L2 I-misses 1-3 k per vblank (a few
  percent of cycles at 12-40 cycles each).
- Interrupt handlers: 0.3-0.4% of the wall in every game (vi 2-4 ms, si 10 ms, dsp 36 ms, ai 12 ms per 20 s). Not a lever.
- MEM1 CPU traffic: 8-39 MB/s reads, 2-21 MB/s writes; GX FIFO under 2 MB/s, texture fetch up to 6 MB/s, DSP 0.4 MB/s.

## Top MEM2 hot spots (hprof event 3, SIA-4, all 17 games, 99,864 samples of 100 loads)
Each game: its four biggest functions, as a share of its samples. `gameEndReport` (the profiler's own histogram scan at
the game's end, about 490 samples a game) is removed. Names are nm's nearest symbol; the source lines below were read
with `hprof_view.py --lines`.
```
Ape Escape [U] [SCUS-94423].cu jit%=5.8 report=489  do_samples.isra.0 58%  ISOreadTrack 12%  memcpy 3%  lightrec_find_block 2%
Crash Bandicoot 3 - Warped [U] jit%=17.4 report=489  __lwp_heap_getinfo 22%  InvalidateTextureArea. 12%  ISOreadTrack 9%  decode_block 7%
Crash Bash [U] [SCUS-94570].cu jit%=7.1 report=488  do_samples.isra.0 28%  ISOreadTrack 18%  lightrec_find_block 5%  GL_GPUwriteDataMem 4%
Crash Team Racing [U] [SCUS-94 jit%=5.7 report=489  ISOreadTrack 30%  schedule_next_irq 13%  __lwp_heap_getinfo 10%  do_samples.isra.0 5%
Dino Crisis 2 (USA).cue        jit%=7.1 report=489  do_samples.isra.0 18%  __lwp_heap_getinfo 17%  efb_sync.part.0 12%  _ogx_scramble_4b_5a3 12%
Final Fantasy VII [U] [Disc 1] jit%=3.7 report=489  GL_GPUwriteDataMem 52%  __lwp_heap_getinfo 19%  ISOreadTrack 4%  InvalidateTextureArea. 3%
Frogger (USA).cue              jit%=6.9 report=489  glInitMovieTextures 36%  ISOreadTrack 14%  InvalidateTextureArea. 13%  __lwp_heap_getinfo 7%
Gex (USA).cue                  jit%=5.9 report=488  glInitMovieTextures 31%  ISOreadTrack 17%  InvalidateTextureArea. 13%  do_samples.isra.0 8%
Gex 2 - Enter the Gecko [NTSC- jit%=6.5 report=488  glInitMovieTextures 43%  ISOreadTrack 14%  InvalidateTextureArea. 11%  __lwp_heap_getinfo 8%
Gex 3 - Deep Cover Gecko [NTSC jit%=9.7 report=489  glInitMovieTextures 23%  do_samples.isra.0 13%  ISOreadTrack 12%  InvalidateTextureArea. 9%
Medievil [U] [SCUS-94227].cue  jit%=5.9 report=488  glInitMovieTextures 47%  InvalidateTextureArea. 12%  ISOreadTrack 12%  __lwp_heap_getinfo 9%
Micro Machines V3 (USA).cue    jit%=6.2 report=489  glInitMovieTextures 36%  __lwp_heap_getinfo 15%  InvalidateTextureArea. 14%  ISOreadTrack 9%
padtest.cue                    jit%=2.0 report=487  __lwp_heap_getinfo 32%  memmove 23%  InvalidateTextureArea. 15%  efb_sync.part.0 3%
padtest.cue                    jit%=5.1 report=488  __lwp_heap_getinfo 30%  InvalidateTextureArea. 20%  memmove 19%  CheckTextureInSubSCach 3%
Point Blank (USA).cue          jit%=7.3 report=490  glInitMovieTextures 36%  InvalidateTextureArea. 13%  memmove 13%  ISOreadTrack 11%
Resident Evil 3 - Nemesis (USA jit%=4.6 report=489  memmove 18%  do_samples.isra.0 17%  glInitMovieTextures 14%  __lwp_heap_getinfo 11%
Spyro the Dragon [NTSC-U] [SCU jit%=11.3 report=489  memmove 19%  ISOreadTrack 13%  __lwp_heap_getinfo 12%  GL_GPUwriteDataMem 8%
--- all games, without gameEndReport: total samples 99864
  20.6%  glInitMovieTextures
  13.0%  __lwp_heap_getinfo
  10.9%  InvalidateTextureArea.part.0
  10.1%  ISOreadTrack.lto_priv.0
   8.4%  do_samples.isra.0
   6.4%  memmove
   4.7%  GL_GPUwriteDataMem
   2.7%  efb_sync.part.0.lto_priv.0
   1.6%  lightrec_find_block
   1.4%  _ogx_scramble_4b_5a3
   1.1%  get_next_block_func
   1.0%  _GetKeys.lto_priv.1
   0.8%  memcpy
   0.8%  pad_byte.lto_priv.0
   0.8%  menu::IplFont::drawSmall(int, int, wchar_t const*, int, float)
   0.7%  menu::IplFont::drawString(int, int, char*, float, bool)
   0.6%  lightrec_rw_generic_cb
   0.6%  CheckTextureInSubSCache
   0.6%  psxRcntUpdate
   0.6%  lightrec_find_block_from_lut
   0.6%  SI_GetResponseRaw
   0.5%  lightrec_plugin_execute_internal
```
By source line, the large ones: `_ogx_scramble_rgb24` (opengx gc_gl.c:2172, shown as glInitMovieTextures) = the 24-bit
FMV frame read, 29-47% of the loads in the FMV games (a once-read 230 KB frame: compulsory misses);
`__lwp_heap_blocksize` (lwp_heap.inl:54, shown as `__lwp_heap_getinfo`) 6-22%: a heap walk, most likely `mallinfo()` in
`pf_mem_snap` (cdriso.c:480, PERF_PROF only), so a debug-build artifact, not in release (unverified: no caller trace);
`ISOreadTrack` (cdriso.c:2756) about 10%: the CD buffer ring; `InvalidateTextureArea` (gpuTexture.c:688-708) about
11%: the texture sub-cache count words and entries; `do_samples` / `decode_block` (dfsound xa.c:124, dfspu.c:238)
about 9%: SPU RAM and the XA ring; `GL_GPUwriteDataMem` 5% (52% in FF7: the VRAM write from PSX RAM); `memmove` 6%.

## Which MEM2 -> MEM1 move to try
None is worth a build on speed. Moving a MEM2 load to MEM1 saves about 100 cycles (137 -> 36.5). Everything MEM2 serves
is at most 2.5% of the cycles, so each candidate is far below the 1% noise of a bench run:
- SPU RAM (512 KiB; MEM1 has about 1.6 MB free at its lowest): about 9% of the MEM2 loads = under 0.2% of the cycles.
- CD ring (ISOreadTrack): about 10% = under 0.25%.
- Texture sub-cache tables: the tables are 3 x 32 x 4096 x 16 B = 6 MB, which cannot move; only the count words and
  list heads are hot, and they are scattered. About 11% = 0.3%.
- The FMV frame read is compulsory (each line is read once). Not movable.
If one is wanted anyway (to free MEM2 pressure, not for speed), SPU RAM is the only simple one. The better next step is
fewer instructions: IPC is about 1.1 and the stalls total under 10%, so only less executed code (Lightrec output, the
interpreter fallbacks, the SPU mixer, the GPU command path) can move the speed.

## Checks of the two open questions (devwii, library20, PmcSet 0, 1, 2, 4, 5; `scripts/pmc_check.py`)
```
game                         cyc0%   cyc1% |  thr0/vbl p3s15/vbl   ratio | thr6/vbl  l2d/vbl thr40/vbl mem1/vbl |    est%   meas%
Ape Escape [U] [SCUS-94423    70.9    17.3 |     47727     47727   1.000 |      817     1486      284      533 |     2.7     2.2
Crash Bandicoot 3 - Warped   100.0    23.9 |    104669    104669   1.000 |     1509     2738      495     1014 |     3.6     3.6
Crash Bash [U] [SCUS-94570    71.0    28.7 |     42797     42797   1.000 |      819     1460      219      600 |     1.5     1.2
Crash Team Racing [U] [SCU    70.7    43.7 |     51119     51119   1.000 |      853     1350      246      607 |     1.0     1.0
Dino Crisis 2 (USA).cue      100.0    27.2 |    235827    235827   1.000 |     4198    10490      770     3427 |     6.9     7.0
Final Fantasy VII [U] [Dis   100.0    35.1 |    254966    254966   1.000 |     7602     6522      390     7212 |     7.4     5.9
Frogger (USA).cue            100.0    24.6 |    128985    128985   1.000 |     2711     5371      636     2075 |     5.4     4.3
Gex (USA).cue                100.0    20.6 |    100475    100475   1.000 |     2282     4160      450     1832 |     5.1     4.0
Gex 2 - Enter the Gecko [N   100.0    45.3 |    140816    140816   1.000 |     3065     6397      671     2395 |     3.2     2.5
Gex 3 - Deep Cover Gecko [   100.0    40.7 |    153965    153965   1.000 |     2944     5783      719     2226 |     3.6     3.1
Medievil [U] [SCUS-94227].   100.0    26.8 |    169604    169604   1.000 |     3738     6827      805     2933 |     6.6     5.2
Micro Machines V3 (USA).cu   100.0    26.8 |    182210    182210   1.000 |     3700     6781      899     2801 |     6.7     5.4
padtest.cue                  100.0    13.1 |    104864    104864   1.000 |      949     6810      513      436 |     5.3     6.5
padtest.cue                  100.0    26.4 |    126431    126431   1.000 |     1310     2776      609      701 |     3.4     3.9
Point Blank (USA).cue        100.0    26.9 |    193986    193986   1.000 |     3882     8190      891     2991 |     7.0     5.9
Resident Evil 3 - Nemesis    100.0    21.6 |    164802    164802   1.000 |     3161     6134      660     2501 |     6.9     6.2
Spyro the Dragon [NTSC-U]    100.0    26.0 |    141240    141240   1.000 |     2236     4574      691     1546 |     4.7     4.4
```
- **Thread filter holds.** Set 0 (no DMR, every thread) counts 71-100% of the wall; set 1 (DMR, emulation thread only)
  17-45%, which is 2-3 points under the CPU load the profiler reports (the other threads and the interrupts). MSR[PM]
  survives the context switches: the counts neither vanish nor follow the whole wall.
- **PMC1 sel 10 thr 0 = PMC3 sel 15**, exactly (ratio 1.000 in all 17 games).
- **thr 6 and thr 40 split by where the load is served:** thr40 <= thr6 <= L2 data misses in 16 of 17 games, so thr 40 counts
  the MEM2 loads and thr6 - thr40 the MEM1 loads (MEM1 loads are 1.5-5x the MEM2 loads). The estimate
  (36.5 x MEM1 + 137 x MEM2 cycles) comes within 0.1-1.7 points of the measured load-miss cycles (est% vs meas%; it runs a
  little high). Exception: FF7, thr6 7602 > L2 data misses 6522. Loads from uncached addresses (hardware registers)
  are slow loads too and are not L2 misses, so thr 40 may count some of them as MEM2 loads: the MEM2 numbers above are
  upper bounds in that respect as well.
- hprof event 3 rerun (`hw_hprof_m2b`, header label fixed): the same ranking as the first run; first lines: glInitMovieTextures
  (the 24-bit FMV read) 22%, `__lwp_heap_getinfo` (heap walk) 14%, InvalidateTextureArea 12%, ISOreadTrack 11%, do_samples 9%.
- hostirq cost per call: the wrapper reads the time base twice per call (about 0.05 us). wii-bench's measured baseline
  (fact `cpu.interrupt.pi-cause-cost`, commit d132101): interrupt entry 280-461 ns and dispatch 395-576 ns per PI cause, so a
  call costs about 0.7-1.0 us before the handler body. The per-cause times above (1-2 us) therefore include that fixed cost;
  the handler bodies themselves are about 0.3-1 us. This replaces the earlier estimate.

## Gameplay (devwii, `hw_gameplay` chain, PmcSet 1/2/3, last 1800 presents of each recorded play; `pmc_report.py --window`)
```
game                                 ipc  dmiss% mispr/ki   m2/vbl  m2cyc%  l2d/vbl  l2i/vbl  l1i/vbl   irq%   mi_rd/s
Spyro the Dragon [NTSC-U] [SCUS-94  1.01     4.2     5.93      620     2.4     4724     2631     8843    0.4    721861
Crash Team Racing [U] [SCUS-94426]  0.97     4.8     7.75     1067     2.7     6993     7033    24118    0.4   1442610
Crash Bash [U] [SCUS-94570].cue     1.05     3.2     5.74      544     1.8     5883     2414    10357    0.3    763010
Crash Bandicoot 3 - Warped [U] [SC  0.99     3.5     9.89      643     1.9     6077     3907    16226    0.4    968405
```
- Data-miss stall share is 3.2-4.8% of cycles and MEM2 waits 1.8-2.7%, the same as in the library20 intros (mean 4.3% and 2.5%).
  Gameplay does not move the conclusion: memory is not where the time goes.
- IPC is 0.97-1.05, a little under the intros (1.06). Mispredicts are higher: 5.7-9.9 per 1000 instructions (intros 2.5-6.0).
- Instruction side is the one that grows: CTR 24 k L1 I-misses and 7 k L2 I-misses per vblank (intros 5-20 k and 1-5 k).
  At roughly 10 cycles per L1 miss and 37 per L2 miss that is about 4% of CTR's cycles, as much as its data misses.
- IRQ time stays 0.3-0.4% of wall time.
- So the next speed work is fewer instructions and better branch and code locality in the Lightrec output, not memory moves.

## Cycle profile of the plays (HW_SPEEDUP_PLAN step 1; devwii, hprof build, `hprofevent 0`, chain `hw_gameplay_prof`)
Windows: the last 1800 vblanks of each recorded play; 99 k-240 k samples per game (`hprof_view.py --elf`). Share of samples
by group (only the named hot functions are grouped; the rest is spread thin):

| group (% of samples) | Spyro | CTR | Crash Bash | Crash 3 |
|---|---|---|---|---|
| jit (recompiled code) | 29.7 | 32.5 | 25.0 | 27.9 |
| gpu cmd | 9.6 | 7.5 | 15.1 | 9.0 |
| spu | 6.2 | 9.0 | 12.3 | 4.5 |
| gte | 7.6 | 7.1 | 6.4 | 8.8 |
| ogx state | 5.2 | 3.8 | 5.2 | 4.9 |
| texture | 3.9 | 4.0 | 2.0 | 5.7 |
| lightrec rw | 2.2 | 3.0 | 1.6 | 2.8 |
| limiter (idle) | 2.6 | 2.1 | 2.1 | 2.3 |
| memcpy | 1.1 | 1.1 | 0.7 | 2.1 |
| dcache inval | 1.4 | 1.1 | 1.1 | 0.6 |

- Recompiled code (jit) is 25-32% of the time; the host code that serves it is the other 68-75%.
- Largest single items in every game: `GL_GPUwriteDataMem` (4.9-7.3%, the GPU data-write path) and the GTE (`gteRTPS`,
  `gteRTPTVertex`, 5-11%). SPU mixing and XA (`do_samples*`, `DF_SPUasync`, `FeedXA`) is 5-14%; the OpenGX state
  compare and apply (`_ogx_apply_state`, `ogx_same`) is about 4-5%; `lightrec_rw` (memory-access call-outs) 1.5-2.3%.
- `framecap_run` (2-3%) is the frame limiter waiting, not work.
- Plan consequence: the biggest named targets are host code the plan did not list: the GPU data-write path and GTE
  call-outs (`lightrec_rw` and the GTE are the C2 items of PERFORMANCE_PLAN Part A). SPU (step 4) is confirmed as a
  second tier. Steps 2-3 (instruction cache, branch prediction in jit code) apply to the 25-32% that is jit only.

### Source lines of the hot host code (Crash 3 and CTR, `hprof_view --lines 30`, 32-byte buckets)
- The profile is flat: the busiest bucket is the frame limiter (`oldGpuFps.c:147`, 1.6%, idle). No other bucket passes 1.2%.
- `GL_GPUwriteDataMem` (6%) is spread over many buckets (`gpuPlugin.c:2610`, `:2632`, `gpu.h:61`): it is the per-word GP0
  command parser loop (`gpuPlugin.c` DR_NORMAL branch) with the primitive handlers inlined. No single hot spot; a gain needs a
  structural change (a fast path that parses a whole command list per call, or skipping the per-word `primTableCX`
  lookups), not a line fix.
- `gteRTPS`/`gteRTPTVertex` (7-9% together) and `cop2_op` (`lightrec.c:226`, 0.4%): the GTE is a C call-out per instruction.
  A gain is the plan item C2 (batch or inline the GTE in recompiled code), also structural.
- Smaller, concrete: `_ogx_scramble_4b_sub` (`gc_gl.c:2195-2221`, about 3% in Crash 3: texture tiling, opengx, a vendored
  dependency), `memcpy` 1.2%, `ogx_same` (`gc_gl.c:128-129`, state compare, 1.4% over its buckets), and Lightrec's own compile
  code (`lightrec_get_map_idx`, `opcode_reads_register`, `lightrec_unregister`, about 1.3% together) even in steady play.
- Conclusion: no cheap local win in the host code; the two big items need design work. The cheapest measurable candidates are
  the texture tiling loop and the SPU mixer loops (`do_samples*`, `dfspu.c:371`).

## Facts filed by wii-bench that match these results (commit d132101; cited, not re-measured here)
- `cpu.pmc.thread-filter`: MMCR0 DMR/DMS filter by MSR[PM], which libogc 3 keeps per thread; Dolphin ignores it. Matches the
  PmcSet 0 vs 1 check above (71-100% of wall unfiltered, 17-45% filtered).
- `cpu.pmc.threshold-event`: PMC1 select 10 with THRESHOLD 40-63 counts exactly MEM2 loads. Matches thr 40 (PmcSet 2) being
  the MEM2 count and thr 6 minus thr 40 the MEM1 count. The FF7 case (thr 6 above L2 data misses) is still unexplained here.
- `cpu.interrupt.pi-cause-cost`: used for the hostirq baseline above.
- `gx.gp-counters.xf-field16`: XF field 16 counts clocks inside a primitive including the wait for its data, not busy time.
  Not used by this branch (it never reads the GP counters).
- `memory.mi.ahb-counters`: five AHB-side MI counters exist besides the ten request counters `memtraffic:` reads. Not read
  here; the CPU, GP and DSP request counters were enough for the MEM1 traffic figures.

## SPU gaussian loop rewrite (HW_SPEEDUP_PLAN step 4; devwii, PmcSet 1, `hw_gameplay`, last 1800 presents, 2 runs of each build)
`do_samples_gauss` (dfspu.c) written out with the positions and the four taps in registers (the macro version reloaded
them through aliasing pointers and rotated the ring with `&3`). Audio: bit-identical to the base build over 8.4 M samples
of Spyro, Crash Bash and Crash 3 (`wsx.sh audio`, `--fast`, rate control off); the dump length varies by a few samples at the
end between runs of the same build, not in the content.

| game | cycles/vblank base (2 runs) | new (2 runs) | change |
|---|---|---|---|
| Spyro | 3.601, 3.600 M | 3.595, 3.595 M | -0.15% |
| CTR | 5.442, 5.443 M | 5.426, 5.428 M | -0.29% |
| Crash Bash | 4.094, 4.095 M | 4.070, 4.070 M | -0.60% |
| Crash 3 | 4.535, 4.537 M | 4.538, 4.536 M | +0.03% (none) |

Run-to-run noise is 0.03% or less, so the gains are real but small, as expected (the loop is 1-5% of time).
The mixer has no further cheap win in the interpolation; the rest of the SPU cost is ADPCM decode, ADSR and the output stage.
