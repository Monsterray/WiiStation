/* perf_prof.h - lightweight Wii (Broadway) performance counters.
 *
 * Phase 1 profiling infrastructure: cheap integer counters + microsecond
 * accumulators for CPU/JIT, RAM, GPU, storage and menu. All helpers are a
 * single integer op so they are safe in hot paths; timing uses libogc
 * gettick() (mftb, a few cycles) only around coarse regions (JIT slices,
 * presents, CD reads, menu frames), never per-vertex/per-sector-inner-loop.
 *
 * Counters are plain (non-atomic) globals: the emulated frame, GPU submit
 * and CD paths all run on the same thread; audio runs separately and never
 * touches these.
 *
 * Reporting: perf_present_tick() auto-appends a summary to
 * sd:/wiistation/perf.log every 1800 presented frames (~30 s at 60 fps) and
 * mirrors key lines to the on-screen DEBUG overlay when SHOW_DEBUG is on.
 * Method: run the same save-state 30-60 s per build and diff the log.
 */
#ifndef PERF_PROF_H
#define PERF_PROF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* "YYYY-MM-DD HH:MM:SS" wall clock, in every build (perf_prof.c) */
void perf_datetime(char *buf, int size);

/* The debug builds' log writer (src/wii/play_log.c): no log write from the emulator thread.
 * perf.log lines go to a RAM queue that the writer thread appends to perf.log (the play build:
 * sd:/wiistation/debuglogs/play_<boot>.log); the files perf_report rewrites whole and the VRAM/XFB
 * dumps go the same way. hb.log does not: the heartbeat (prio 110) appends it itself every 2 s,
 * so a hang or a spinning thread cannot hold it back. Release builds write perf.log directly, as
 * before. The play build (scripts/build.sh PROBES=play, WiiSXRX_play.dol; Docs/guide/DEBUG_PLAY.md)
 * is a debug build for long sessions on a real console, with no on-screen debug text. The
 * other debug files go to WS_DEBUG_DIR (ws_paths.h): debuglogs/ in the play build, the root
 * of sd:/wiistation/ in every other. */
#ifndef PERF_PLAY
#define PERF_PLAY 0
#endif
#include "ws_paths.h"   /* WS_DEBUG_DIR */
#ifdef PERF_PROF
#include <stdio.h>
FILE *perf_log_open(void);        /* a memory stream; NULL while two are open */
void perf_log_close(FILE *f);     /* queues what was written for perf.log (play.log) */
void log_boot(void);              /* hb_start(): the queues and the writer thread */
void log_sync(void);              /* write everything queued now, on this thread (safe points) */
void log_kick(void);              /* the writer writes what is queued within 250 ms */
int log_restart(void);            /* perf.log starts anew; 0 = no queue yet */
int log_file_put(const char *path, const void *a, unsigned na, const void *b, unsigned nb);   /* a whole file, copied; 0 = not taken */
void log_pause(void);             /* on the writer thread: sleep 1 ms (long formatting loops) */
int log_writer_is_self(void);
void log_stats(FILE *f);          /* perf.log "logw:" */
#if !PERF_PLAY
void log_files_dirty(void);       /* perf_report: the writer calls perf_files_flush() */
void perf_files_flush(void);      /* atrace.log, padtrace.csv, vramio.log, tty.log, rewritten whole */
#else
static inline void log_files_dirty(void) {}   /* the play build has none of those files */
#endif
#endif
#if PERF_PLAY
void play_vtl_put(const void *rec, unsigned n);   /* one vblank for the session's vtl file */
FILE *play_hb_open(void);         /* this boot's hb_<boot>.log to append (the heartbeat thread) */
int play_lab_file(const char *want, char *out, unsigned size);   /* lab_net.c: debuglogs/hb.log, play.log -> this boot's */
void play_session_begin(const char *game_id, const char *file);   /* loadISO() */
extern unsigned play_vbl;         /* vblank records of this session's vtl file (perf_vblank_now) */
void play_session_end(const char *why);   /* SysClose(), the chain's end: also log_sync() */
#else
#ifdef PERF_PROF
#define play_session_end(why) log_sync()
#else
#define perf_log_open() fopen(WS_DEBUG_DIR "perf.log", "a")
#define perf_log_close(f) fclose(f)
#define play_session_end(why) ((void)0)
#endif
#define play_session_begin(id, file) ((void)0)
#endif

/* Size of the per-event histogram below. Must be >= PSXINT_COUNT (r3000a.h);
 * checked at compile time in lightrec.c so this header needs no emulator
 * includes. */
#define PERF_IRQ_SLOTS 20

/* Records in the audio timeline ring (perf_audio_event). 3072 x 16 bytes. */
#define PERF_AEV_N 3072

/* Records in the pad timeline ring (perf_pad_event). 2048 x 16 bytes: one full sweep of
 * four stick axes is about 1030 records, so a smaller ring fills before the buttons. */
#define PERF_PEV_N 2048

/* A slice below this many PSX cycles does less work than the dispatch around
 * it costs, so these are counted separately as pure overhead. */
#define SLICE_TINY_CYCLES 64

/* The profiler exists only in builds compiled with -DPERF_PROF (the debug
 * Makefile and the matching libOpengx_prof.a). Release builds get no-op
 * macros and inline zero timers below, so every call site compiles away and
 * real hardware pays nothing for the instrumentation. */
#ifdef PERF_PROF

/* Sub-gates, so the expensive probe groups can be turned off without giving up the whole
 * profiler. Each defaults to on inside a PERF_PROF build, so an ordinary debug build is
 * unchanged; pass e.g. EXTRA_CFLAGS="-DPERF_PROF_TRACE=0" to scripts/build.sh to compile
 * one group out and get its cycles back.
 *
 * Cost, roughly, from the hottest down:
 *   PERF_PROF_TRACE  per-primitive tracing (perf_prim_trace, 14 call sites in the GX
 *                    plugin). Runs a scheduling check on EVERY primitive and can write
 *                    ptrace.log. By far the most expensive group; turn it off unless you
 *                    are actually reading a primitive trace.
 *   PERF_PROF_GPU    the per-draw and per-texture sample rings in GlesGpu (ogx_ud, ogx_mm,
 *                    ogx_eq, ogx_va, ogx_op). Several struct stores per primitive.
 *   PERF_PROF_CPU    per-slice timing in the CPU cores: two time-base reads per slice,
 *                    and there are millions of slices.
 *   PERF_PROF_IO     disc, SIO and pad counters. Cheap; here for completeness.
 *
 * Plain PERF_INC/PERF_ADD counters are a single increment and are never gated: they cost
 * about nothing and they are what most of the reports are built from. */
#ifndef PERF_PROF_TRACE
#define PERF_PROF_TRACE 1
#endif
#ifndef PERF_PROF_GPU
#define PERF_PROF_GPU 1
#endif
#ifndef PERF_PROF_CPU
#define PERF_PROF_CPU 1
#endif
#ifndef PERF_PROF_VSIG
#define PERF_PROF_VSIG 1
#endif
/* PERF_PROF_VSIG_EVERY N: the per-vblank signature is taken at every Nth vblank only (vblanks N, 2N, ...; each record
 * carries its vblank number, "VSG7"). Preset light sets 60: 0.5% of wall over speed on the bench Wii instead of
 * a whole RAM hash per vblank (Docs/testing/TEST_METHOD_DESIGN.md), and it still says whether two runs differ and in which second. gate and deep keep 1 (the exact first vblank). */
#ifndef PERF_PROF_VSIG_EVERY
#define PERF_PROF_VSIG_EVERY 1
#endif
/* PERF_PROF_GATE (preset "gate"): the per-vblank signature also holds a hash of every RAM word,
 * of the whole VRAM, of the SPU mixer, of the resampled output and of what the output driver stored
 * (the file is "VSG5"; Docs/testing/TEST_METHOD_DESIGN.md), and every present is synchronous and recorded in frm_NN.bin
 * (a hash of each finished XFB, "FRM1"; layout in perf_prof.c). About 940 K word hashes per vblank,
 * so a determinism-gate build only. The picture is in RAM under Dolphin only with XFB_RAM=1. */
#ifndef PERF_PROF_GATE
#define PERF_PROF_GATE 0
#endif
/* PERF_PROF_COV (preset "cov"): which basic blocks of our own code ran. The build adds
 * -fsanitize-coverage=trace-pc (scripts/build.sh), which makes GCC call __sanitizer_cov_trace_pc at
 * the start of every block; perf_prof.c sets one bit per call site and writes cov_NN.bin at each
 * chained game's end (scripts/cov_report.py reads it). Slow (a call per block); coverage runs only. */
#ifndef PERF_PROF_COV
#define PERF_PROF_COV 0
#endif
#ifndef PERF_PROF_ACHIEVEMENTS
#define PERF_PROF_ACHIEVEMENTS 0
#endif
#ifndef PERF_PROF_IO
#define PERF_PROF_IO 1
#endif
/* PERF_PROF_NETWAIT measures what the network thread's wait costs. Off by default,
 * because it spends two seconds before the menu opens. Turn it on with:
 *   PROBES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DPERF_PROF_NETWAIT=1" 
 *       bash scripts/build.sh debug
 * from the devkitPro shell. wsx.sh cannot pass this: it sets PROBES itself. */
#ifndef PERF_PROF_NETWAIT
#define PERF_PROF_NETWAIT 0
#endif
/* PERF_PROF_BIOS counts every HLE BIOS call by its number, so perf.log can name the ones a
 * game really uses. One increment per call and 2.5 KB of counters, so it is on by default;
 * turn it off with -DPERF_PROF_BIOS=0 to measure without it. */
#ifndef PERF_PROF_BIOS
#define PERF_PROF_BIOS 1
#endif
/* PERF_PROF_MDEC splits the video decode into its two halves, so a change to either can
 * be shown. Two time-base reads per macroblock; turn it off with -DPERF_PROF_MDEC=0. */
#ifndef PERF_PROF_MDEC
#define PERF_PROF_MDEC 1
#endif
/* PERF_PROF_SPU splits the sound mixer into its stages. Four time-base reads per channel
 * per do_channels() call, which is about 0.6% of a run, so it is off by default. Turn it
 * on with -DPERF_PROF_SPU=1 to decide where the SPU's time goes. */
#ifndef PERF_PROF_SPU
#define PERF_PROF_SPU 0
#endif
/* PERF_PROF_GTE times the geometry coprocessor and counts each of its 22 operations.
 * Every GTE instruction leaves the recompiled code for a C call (cop2_op in lightrec.c),
 * so one gate at that door covers the whole unit. Two time-base reads per operation, and
 * a 3D game issues hundreds of thousands a second, so it is off by default. Turn it on
 * with -DPERF_PROF_GTE=1 to find out what share of a run the geometry costs and which
 * operations to look at first. */
#ifndef PERF_PROF_GTE
#define PERF_PROF_GTE 0
#endif
/* PERF_PROF_GPUSPLIT breaks the GPU command loop up. PERF_PROF_CPU already says that
 * about two thirds of a run goes behind the GP0 and DMA2 registers -- the "hw_gpu_us"
 * field of the perf.log "inside:" line -- but that is one number covering everything a
 * display list asks for. This splits it into the image transfers into VRAM, the
 * off-screen software rasterizer, and the primitive functions, with the word-by-word
 * reading of the list itself as the remainder, so the four add up to the whole.
 *
 * Two time-base reads per primitive, and a busy game draws under ten thousand a second,
 * so it is cheap; it is off by default because it only means anything next to
 * PERF_PROF_CPU, which supplies the total it divides. */
#ifndef PERF_PROF_GPUSPLIT
#define PERF_PROF_GPUSPLIT 0
#endif
/* PERF_PROF_HPROF samples where the Wii's own CPU is, every 100 us, from PMC1's overflow
 * exception (src/wii/hprof.c). About 0.2% of a run. It uses PMC1, so not with
 * PERF_PROF_PMC. PROBES=hprof. */
#ifndef PERF_PROF_HPROF
#define PERF_PROF_HPROF 0
#endif
#if PERF_PROF_HPROF
#include <stdio.h>
void hprof_start(void);
void hprof_report(FILE *f);
void hprof_flush(int game);
#endif
/* One timed region, charged to a g_perf field. Only defined when the gate is on, so a
 * use of it has to sit behind the same gate. */
#if PERF_PROF_GPUSPLIT
#define PERF_TIME(field, expr) do { \
	unsigned long long pt_t0_ = perf_now_ticks(); \
	expr; \
	g_perf.field += perf_now_ticks() - pt_t0_; \
} while (0)
/* Time one GP0 command of any GPU plugin: gpu_cmd_* by command byte, gpu_cls_* by class.
 * The expression runs either way. */
#define PERF_GPU_CMD(cmd, expr) do { \
	unsigned long long pgc_t0_ = perf_now_ticks(); \
	unsigned pgc_c_ = (unsigned)(cmd) & 0xFF; \
	expr; \
	pgc_t0_ = perf_now_ticks() - pgc_t0_; \
	if (pgc_c_ < 128) { g_perf.gpu_cmd_ticks[pgc_c_] += pgc_t0_; g_perf.gpu_cmd_calls[pgc_c_]++; } \
	g_perf.gpu_cls_ticks[pgc_c_ >> 5] += pgc_t0_; \
	g_perf.gpu_cls_calls[pgc_c_ >> 5]++; \
} while (0)
#else
#define PERF_TIME(field, expr) do { expr; } while (0)
#define PERF_GPU_CMD(cmd, expr) do { expr; } while (0)
#endif
/* PERF_PROF_PMC reads Broadway's four performance counters over the whole run. It exists
 * for the locked-cache work, which cannot be judged in Dolphin at all: Dolphin implements
 * the locked-cache DMA as a synchronous copy and models no cache misses, so LC code runs
 * correctly there and tells you nothing about its speed. On hardware these counters are
 * what says whether locking something helped.
 *
 * Which event each counter follows is a RUN-TIME choice, the PmcSet setting (a settings.ini key
 * or `wsx.sh run|chain ... --set PmcSet=N`, per game in a chain), because the 750CL has far more
 * events than are worth naming here and the one that matters changes with the question. The
 * selects live in MMCR0 (PMC1, PMC2) and MMCR1 (PMC3, PMC4). The sets (perf_prof.c, pmc_sets):
 *   0 base   PMC1 cycles, PMC2 instructions (all threads; -DPMC_MMCR0=0x... overrides it, as before)
 *   1 stall  cycles, instructions, PMC3 sel 15 (L1 load-miss cycles), PMC4 sel 8 (mispredicted branches)
 *   2 mem    PMC1 sel 10 THRESHOLD 40 (loads served by MEM2), PMC2 sel 7 (L2 I-misses), PMC3 sel 7
 *            (L2 data misses), PMC4 sel 5 (L2 castouts)
 *   3 l1     cycles, PMC2 sel 5 (L1 I-misses), PMC3 sel 5 (L1 D-misses), instructions
 *   4 thr6   PMC1 sel 10 THRESHOLD 6 (loads served by MEM1 or MEM2), instructions, L2 data misses
 *   5 thr0   PMC1 sel 10 THRESHOLD 0 (load-miss cycles), cycles, PMC3 sel 15 (the same, to compare), mispredicts
 * Sets 1-3 set MMCR0[DMR] (counters frozen while MSR[PM] = 0) and MSR[PM] in the emulation thread
 * only: other threads and every interrupt handler (exceptions clear MSR[PM]) are not counted, and
 * the frame limiter's spin clears it (PERF_PMC_PAUSE), so IPC is the emulation's own.
 * Selects are from wii-bench's verified tables (docs/hardware/cpu-cache-timing.md, cpu.pmc.*);
 * the older notes below are from the 750CL manual.
 *
 * Verified encodings (they are also what Dolphin's interpreter implements, in
 * PowerPC.cpp UpdatePerformanceMonitor): PMC1 select 1 = processor cycles, PMC2 select 1
 * = processor cycles and 11 = loads and stores completed, PMC3 select 11 = FPU
 * instructions completed. PMC1 select 2 = instructions completed is in the manual but is
 * not implemented by Dolphin, so it reads 0 there and counts properly on a Wii.
 *
 * Measured under Dolphin with the defaults: pmc1 counts (1149497231 over a 120 s Spyro
 * run) and pmc2 reads 0, because Dolphin implements select 1 and not select 2. So a
 * Dolphin run gives cycles and nothing else; both count on a Wii. */
/* PERF_PROF_TEXCHECK: the texture-cache staleness oracle (gpuTexture.c). Every sub-cache
 * hit is checked, 64 texels at a time, against what VRAM holds now. "texcheck:" */
#ifndef PERF_PROF_TEXCHECK
#define PERF_PROF_TEXCHECK 0
#endif
#ifndef PERF_PROF_PMC
#define PERF_PROF_PMC 0
#endif
/* PERF_PROF_GPUTIL (presets pmc and deep): is the game GP-bound? The GP's utilisation, 1 - the
 * rasterizer's idle clocks / the GP's clocks, from its own counters, beside the share of the wall
 * the CPU waits in GX_DrawDone ("gputil:" in perf.log). The recipe is the wii-bench fact
 * gx.gp-metrics.gp-bound-recipe-devwii: BP 0x2402C064 and XF 0x1006 = 0x0C000 select the counters
 * (not libogc 3's GX_SetGPMetric, whose words are wrong), CP 0x04 clears them, and each is read as
 * two 16-bit halves with the high half re-read. About 12 CP reads of 54 ns each per vblank (under
 * 1 us), plus one DrawDone at each game's start. Dolphin's counters read 0: util=n/a there. Never add
 * GX_ReadClksPerVtx or CP 0x60-0x64 here (suspected of freezing LRWii).
 * The same gate times the FIFO-full stalls ("fifostall:", issue #55): a wrapper around libogc's CP
 * interrupt handler stamps the overflow (libogc suspends the GX thread) and the underflow that resumes
 * it. Two time base reads and two CP status reads per CP interrupt; nothing on the drawing path. */
#ifndef PERF_PROF_GPUTIL
#define PERF_PROF_GPUTIL 0
#endif
/* PMC1 = processor cycles (select 1), PMC2 = instructions completed (select 2).
 * MMCR0: PMC1SELECT is bits 19..25, PMC2SELECT bits 26..31, counting from the MSB. */
#ifndef PMC_MMCR0
#define PMC_MMCR0 ((1 << 6) | 2)
#endif
#ifndef PMC_MMCR1
#define PMC_MMCR1 0
#endif
/* The limiter's spin is not emulation: clear MSR[PM] around it so DMR sets leave it out of IPC. */
#if PERF_PROF_PMC
void perf_pmc_pause(void);
void perf_pmc_resume(void);
#define PERF_PMC_PAUSE() perf_pmc_pause()
#define PERF_PMC_RESUME() perf_pmc_resume()
#else
#define PERF_PMC_PAUSE() ((void)0)
#define PERF_PMC_RESUME() ((void)0)
#endif
#ifdef PERF_PROF
extern char perf_pmc_set;   /* the PmcSet setting (GamecubeMain.cpp); read at each game's start */
#endif

typedef struct {
	unsigned long long achievement_ticks, achievement_max_ticks;
	uint32_t achievement_frames;
	unsigned long long toast_ticks, toast_max_ticks;   /* ach_toast_draw: CPU time to issue the card */
	uint32_t toast_draws;
	uint32_t toast_idle;           /* OverlayToastIdle (src/plugins/gpu/gles/gpuPlugin.c): vblanks the pop-up was drawn with no game present */
	/* CPU / JIT (Wii adapter level, lightrec.c) */
	uint32_t jit_slices;          /* lightrec execute slices run */
	uint32_t jit_resets_full;     /* invalidate_all (cache flush) */
	uint32_t jit_resets_partial;  /* ranged invalidate */
	uint32_t jit_interp_fallbacks;/* slices run on Lightrec interpreter */
	uint32_t jit_hle;             /* unknown-op handled as PSX HLE call */
	uint32_t jit_exceptions;      /* syscall/break/RI taken from JIT */
	uint32_t int_slices;          /* interpreter execute entries */

	/* Slice cost breakdown, in RAW libogc timebase ticks -- converted to
	 * microseconds only at report time. ticks_to_microsecs() does a 64-bit
	 * divide, which has no hardware instruction on this 32-bit PPC and so
	 * costs ~100 cycles in a software routine; this path is entered ~32000
	 * times a second, so four conversions per slice would distort the very
	 * measurement they exist to take. Accumulate raw, divide once. */
	uint64_t cpu_ticks;           /* whole slice */
	uint64_t slice_sched_ticks;   /* gen_interupt: irq_test + reschedule */
	uint64_t slice_jit_ticks;     /* inside lightrec_execute */
	uint64_t slice_post_ticks;    /* transition back + exit-flag handling */

	/* Why the recompiler handed control back. NORMAL means it believes it
	 * used up the cycle budget; CHECK_INTERRUPT means a hardware access
	 * found an interrupt pending and bailed out. */
	uint32_t exit_normal;
	uint32_t exit_check_irq;

	/* Ground truth for speed. Everything above is time *inside* slices;
	 * wall_start_ticks anchors real elapsed time since perf_reset() so the
	 * report can state presents-per-second and slice-time-per-wall-second
	 * without inferring either from an assumed 60 Hz. vblanks counts
	 * emulated VBlanks: a 30 fps title presents on every other one, so
	 * presents alone under-report speed by 2x. */
	uint64_t wall_start_ticks;
	uint32_t vblanks;
	uint32_t psx_pal;             /* Config.PsxType at last VBlank: 0 NTSC, 1 PAL */

	/* Work that runs INSIDE a slice but is not emulation, so the phase
	 * buckets above mislabel it. Kept separate so they can be subtracted:
	 *  - limit: the FrameCap() spin in pl_frame_limit(), reached from the
	 *    VBlank rcnt callback, so it lands in slice_sched_ticks;
	 *  - spu: SPU_async() -- the whole audio mixer -- same path;
	 *  - hw: the hw_read/hw_write callbacks, i.e. all I/O emulation
	 *    including the DMA kick that rasterizes a display list; these run
	 *    inside lightrec_execute and so inflate slice_jit_ticks.
	 * jit_nested counts slices entered re-entrantly (HLE softCall); their
	 * time is already inside the outer slice, so the guard in lightrec.c
	 * keeps them out of the accumulators to avoid double counting. */
	uint64_t limit_ticks;
	uint32_t limit_calls;
	uint32_t limit_target;        /* dwFrameRateTicks being paced to, 10us units */
	uint32_t limit_sleeps;        /* LimiterWait=1: waits that slept on the timer alarm */
	uint64_t limit_sleep_ticks;   /* ... time asleep (other threads ran) */
	uint64_t limit_over_max;      /* ... worst wake-up past the alarm, ticks */
	uint32_t limit_overs;         /* ... wake-ups more than 0.5 ms late */
	uint64_t spu_ticks;
	uint32_t spu_calls;
	/* Subset of spu_*: the 44100 -> 48000 output conversion (src/plugins/dfsound/resample.c),
	 * so the cost of the SoundResampler modes can be read on its own. Zero on the
	 * DSP path in Hold mode, where the microcode does it. */
	uint64_t out_ticks;
	uint32_t out_calls;
	uint64_t hw_ticks;
	uint32_t hw_calls;
	/* Subset of hw_*: GPU data/status registers (0x1f801810) and the DMA2
	 * channel (0x1f8010a0), i.e. the accesses that rasterize -- a primitive
	 * on its final GP0 word, or a whole ordering table on the D2 kick.
	 * hw_ticks - hw_gpu_ticks is every other peripheral combined. */
	uint64_t hw_gpu_ticks;
	uint32_t hw_gpu_calls;
	uint32_t jit_nested;

	/* OpenGX texture-cache behaviour (src/plugins/gpu/gles/gpuTexture.c + deps/opengx),
	 * for the texture pop-in investigation: how hard the 64-page sub-texture
	 * pool is churning, and how often the opaque/semi-transparent layer
	 * split drops a draw outright. */
	uint32_t ogx_gc;          /* DoTexGarbageCollection calls (4 pages recycled each) */
	uint32_t ogx_sub_new;     /* sub-texture uploads, i.e. cache misses */
	uint32_t ogx_sub_hit;     /* sub-texture cache hits */
	uint32_t ogx_skip;        /* draws dropped: layer lacks the needed texel type */
	uint32_t ogx_unaligned;   /* glTexSubImage2D took the per-pixel (unaligned) path */
	uint32_t ogx_oob_upload;  /* sub-uploads that overhung the texture's own bounds */
	/* Skip sites split by site and by evidence. An OPAQUE draw dropped while
	 * its texture holds texels only in the semi layer is the signature of an
	 * entry converted under the wrong blend state -- a visible hole. */
	uint32_t ogx_skip_b1;        /* blended pass 1: no TEX_TYPE_1 texels */
	uint32_t ogx_skip_b2;        /* blended pass 2: no TEX_TYPE_2 texels */
	uint32_t ogx_skip_op_empty;  /* opaque draw: mask 0, nothing to draw (benign) */
	uint32_t ogx_skip_op_semi;   /* opaque draw: mask == TEX_TYPE_1 only (a hole) */
	uint32_t ogx_mask_2pass;     /* GxMask exact: opaque textured draws that took both passes */
	uint32_t efb_zcap;           /* GxMask exact: Z8 copies beside the EFB snapshots (efbSync.inc) */
	/* Upload-time blend state vs the primitive's DrawSemiTrans, the value its
	 * cache key is built from. The texel split must follow the key. First
	 * eight disagreements are kept in detail. */
	uint32_t ogx_upl_semi;       /* uploads made for semi-transparent primitives */
	uint32_t ogx_upl_opaque;     /* uploads made for opaque primitives */
	uint32_t ogx_upl_mismatch;   /* GL blend state disagreed with DrawSemiTrans */
	struct { uint16_t w, h, x, y, dw, dh; uint8_t blend, semi; } ogx_mm[8];
	uint32_t ogx_mm_n;
	/* Primitives the plugin refused to draw at all because CheckCoord* judged
	 * them too large (the PSX GPU's 1024x512 limit). A check that is off by a
	 * pixel drops exactly the big close-up ground quads. */
	uint32_t ogx_coord_rej;
	/* Per-draw texture probe for the flat-polygon investigation: for every
	 * textured draw, a 4x4 grid of texels across the draw's UV bounding box is
	 * read straight from the texture's tiled RAM buffer -- exactly what GX will
	 * sample -- and the draw is counted as "uniform" if all 16 are identical.
	 * A uniform textured draw is a flat polygon by construction; the ring keeps
	 * which texture (and which PSX texture mode) produced the first eight. */
	uint32_t ogx_draw_ft, ogx_draw_gt;   /* textured draws: flat-lit / Gouraud */
	uint32_t ogx_uni_ft, ogx_uni_gt;     /* of which sampled uniform */
	uint32_t ogx_cur_mode;               /* PSX texture mode of the current sub-texture */
	uint32_t ogx_cur_clut, ogx_cur_page; /* raw CLUT id and PSX texture page of the same */
	/* VRAM-write invalidation: how often the game wrote VRAM under cached
	 * sub-textures, and how many entries the sweep actually dropped. Writes
	 * with no drops means stale conversions are served forever. */
	uint32_t ogx_vram_wr, ogx_inval;
	struct { uint16_t texid, mode, w, h, texel, clut, page; uint16_t u[4], v[4]; uint8_t semi, gt, nv; } ogx_ud[8];
	uint32_t ogx_ud_n;
	/* Render-to-texture probe: primitives whose destination is VRAM outside
	 * the visible buffers (the dormant bDrawOffscreen* test), i.e. draws a
	 * software rasterizer would have written into VRAM and this port drops,
	 * plus GP0 fills. The ring keeps the first eight destination rects. */
	uint32_t ogx_off_prim, ogx_off_prim_tex, ogx_fill_all, ogx_fill_off;
	/* off-screen primitives handed to the software rasterizer (gpuPlugin.c
	 * OffscreenSoftDraw), and pad-plugin activity: SIO start-polls, pad state
	 * refreshes and calls into the scripted-input mask */
	/* hack_dc2: 64x48 sprites AUTO_FIX_DINO_CRISIS2 dropped; the last one's place */
	uint32_t hack_dc2, hack_dc2_x, hack_dc2_y;
	uint32_t off_soft_prims, off_soft_rejected, off_soft_inside, pad_startpoll, pad_update, ai_calls;
	uint32_t ai_ambiguous;        /* script lines without a read stamp that took effect in a vblank the game read the port twice */
	uint32_t rumble_on, rumble_off;   /* motor on/off calls into the controller driver */
	/* Port 1's protocol (src/wii/PadSSSPSX.c): commands by type (0x40..0x4F), and the
	 * first reply to a 0x42 poll sent while a button was held: its ID and bytes. */
	uint32_t pad_cmd[16];
	uint8_t pad_press_id, pad_press_len, pad_press[8];
	/* Multitap ports (perf.log "mtap:"): transfers in full mode (all four slots) and in
	 * single-slot mode, the TAP byte sent (0 or 1, the mode of the next transfer), the slot
	 * address byte (01h..04h) of single-slot transfers, those that found the slot empty,
	 * full transfers cut short after 4 bytes (a slot block the controllers refused), and
	 * the HLE BIOS's own vblank polls. Per PSX port. */
	uint32_t mtap_full[2], mtap_single[2], mtap_tap[2][2], mtap_addr[2][4], hle_padpoll[2];
	uint32_t mtap_empty[2], mtap_short[2];
	/* Where already-drawn EFB content can be lost again: screen re-uploads from
	 * psxVuw (which has no GX-drawn primitives in it) and the present's clear. */
	uint32_t upl_calls, upl_done, pres_total, pres_clear, pres_skipped;
	/* Frame Skip on OpenGX (gpuPlugin.c FrameSkipGx): frames not drawn nor presented,
	 * drawing commands left out, skips ended because the game stopped flipping */
	uint32_t fskip_frames, fskip_cmds, fskip_guard;
	uint32_t gpu_list_loops;   /* GPU DMA lists that ran in a circle (src/plugins/gpu/lib/gpu_list.h) */
	/* Textured polygon EFB area by GX LOD (gpuPrim.c lod_probe, PERF_PROF_GPUSPLIT) */
	unsigned long long lod_px[5];
	uint32_t upl_partial_calls, upl_partial_used;   /* CPU loads; with the EFB mirroring psxVuw */
	uint32_t mirror_geom_restarts, mirror_set, mirror_diff_word, mirror_off[8];   /* first differing int of MirrorGeom */
	/* UploadScreen early returns, by path, and the state its paths read at the first and
	 * the latest call of this game (upl_st[0] / [1]; upl_st_n = calls seen) */
	uint32_t upl_r_dis, upl_r_skip, upl_r_rgb24, upl_r_1px;
	uint32_t upl_unseen;   /* gpuPrim.c UnseenLoadShow: the display moved onto a load no screen showed */
	uint32_t upl_il_early;   /* gpuPlugin.c EfbBeforeGxCommand: an interlaced load uploaded before a GX draw over it */
	uint32_t front_enter;   /* gpuPrim.c FrontModeEnter: the game began drawing into the displayed buffer while the EFB held the other */
	int32_t upl_st[2][22];
	uint32_t upl_st_n;
	/* SIO activity (sio.c): data writes, pad-select starts that reached the
	 * pad plugin, control-register writes, data reads, SIO interrupts */
	uint32_t sio_write8, sio_start, sio_ctrl16, sio_read8, sio_irq;
	struct { int16_t x0, y0, x1, y1; uint16_t color; uint8_t kind, tex; } ogx_op[8];
	uint32_t ogx_op_n;
	/* Region of interest = PSX texture pages 12/13 (VRAM x 768..895, y 0..255),
	 * where the flat grey textures live. off_roi: off-screen primitives whose
	 * destination touches it; va_*: VRAM areas invalidated (image loads,
	 * moves, CPU writes) in total and touching it. ogx_va ring: first eight
	 * such areas. */
	uint32_t ogx_off_roi, ogx_va_all, ogx_va_roi;
	struct { int16_t x0, y0, x1, y1; } ogx_va[8];
	uint32_t ogx_va_n;
	/* Texel-equivalence detector: per textured opaque draw, the texel the GX
	 * texture holds at the polygon's UV centroid vs the texel the PSX would
	 * sample from VRAM through the CLUT at the same spot (3x3 tolerance for
	 * rounding). Context is published by SelectSubTextureS. A mismatch means
	 * the draw is bound to the wrong texture content; 'hole' = expected
	 * opaque, got transparent. */
	uint16_t ogx_cur_tx, ogx_cur_ty, ogx_cur_semi, ogx_cur_twin;
	uint16_t ogx_cur_u[4], ogx_cur_v[4];
	uint32_t ogx_eq_n, ogx_eq_mism, ogx_eq_hole;
	struct { uint16_t texid, mode, page, clut, pu, pv, x, y, exp, got; uint8_t nv; } ogx_eq[8];
	uint32_t ogx_eq_r;
	/* Primitive-stream trace (see perf_prim_trace in perf_prof.c). */
	struct { uint16_t present; uint8_t cmd, flags, abr; uint32_t color; int16_t x0, y0, x1, y1; } pt[2600];   /* one full PSX frame */
	uint32_t pt_n, pt_armed, pt_start_present, pt_start_vblank, pt_printed;
	/* scripted-input events (autoinput.txt): vblank, mask, present index */
	struct { uint32_t vbl, present; uint16_t mask; } ai_ev[16];
	uint32_t ai_n;
	uint16_t pt_prims[16], pt_semi[16], pt_fills[16];
	uint32_t vram_dumped;                /* one-shot VRAM snapshot taken (see perf_prof.c) */

	/* Slice granularity: why the recompiler keeps exiting.
	 *
	 * A slice runs until the nearest pending PSX event, so the event that
	 * fires most often is the one setting the slice length -- and a slice
	 * shorter than a basic block is nearly all dispatch overhead (exit,
	 * irq_test, reschedule, re-enter) rather than emulation. slice_cycles
	 * / jit_slices gives the average slice in PSX cycles; compare against
	 * 564480 cycles per NTSC frame to see how many slices a frame costs.
	 *
	 * irq_fires[] is indexed by PSXINT_*. PERF_IRQ_SLOTS must be >=
	 * PSXINT_COUNT; lightrec.c static-asserts that, since this header is
	 * deliberately free of emulator headers. */
	uint32_t irq_fires[PERF_IRQ_SLOTS];
	uint64_t irq_ticks[PERF_IRQ_SLOTS];   /* lightrec.c irq_test: each event callback's time */
	uint64_t irq_line_ticks;               /* irq_test_line: the exceptions interrupts raise */
	/* PSXINT_RCNT (psxRcntUpdate) split. FF7's FMV fires it every ~hblank
	 * block and the callback took >50% of wall on hardware: what does it?
	 * Fields are GPUSPLIT-gated (psxcounters.c), so release and light builds
	 * pay nothing. */
	uint64_t rcu_loop_ticks;   /* the rcnt 0..2 reset/hit loops, all fires */
	uint64_t rcu_base_ticks;   /* the hsync base branch (vblank + lace work + SysUpdate) */
	uint64_t rcu_set_ticks;    /* psxRcntSet: the reschedule, every fire */
	uint64_t rcu_vblank_ticks; /* base branch: the VBlankStart body (vblank tick, SysUpdate) */
	uint64_t rcu_frame_ticks;  /* base branch: the frame-end body (housekeeping, gpuSyncPluginSR) */
	uint64_t rcu_sched_ticks;  /* base branch: scheduleRcntBase */
	/* GL_GPUupdateLace ( gpuPlugin.c, the OpenGX vblank present): where the
	 * vblank body's ms go. Same gate as the fields above. */
	uint64_t rcu_vbpre_ticks;       /* the VBlank body before updateLace (setIrq, records) */
	uint64_t rcu_vbsys_ticks;       /* SysUpdate in the vblank body (softGpu: frame limit) */
	uint64_t rcu_lace_flush_ticks;  /* flip05Flush */
	uint64_t rcu_lace_limit_ticks;  /* the frame-limit housekeeping */
	uint64_t rcu_lace_flip_ticks;   /* the flip / updateDisplayGl body */
	uint32_t rcu_loop_fires;   /* reset() calls in the rc 0..2 loops */
	uint32_t rcu_base_fires;   /* fires where the base branch actually ran */
	uint64_t slice_cycles;        /* summed PSX-cycle budget over all slices */
	uint32_t slice_tiny;          /* slices shorter than SLICE_TINY_CYCLES */

	/* RAM (sampled at report; fails counted live) */
	uint32_t mem2_alloc_fails;    /* _mem2_memalign NULL returns */
	uint32_t ogx_tex_flush;       /* texture cache flushes after a failed texture allocation */
	uint32_t subcache_max;        /* GlesGpu sub-texture area: highest entry count (area size SOFFB-2) */
	uint32_t subcache_wraps;      /* ... and how often an area was full and wrapped */
	uint32_t mem2_peak_kb;        /* max sampled MEM2 used */
	/* PSX LUT health (Phase 3): RLUT-null reads = genuinely unmapped
	 * region touched (copy-protection probes, bad pointers). WLUT is
	 * intentionally NOT counted (PIO-drop + isolate protocol pollute
	 * it by design). */
	uint32_t mem_null_read;

	/* GPU. Cache hit/miss/batch counters come from deps/opengx gc_gl.c and so
	 * only move on the OpenGX (GlesGpu) plugin; the SoftGPU plugin does not go
	 * through that layer, and reports resets/loads/bytes/convert_us/drawdone
	 * from src/plugins/gpu/soft/drawGX.c instead. Present counters work on both. */
	uint32_t gx_tex_hits;         /* texture-cache hits (OpenGX only) */
	uint32_t gx_tex_misses;       /* texture-cache misses (OpenGX only) */
	uint32_t gx_tex_resets;       /* OpenGX: evicts; SoftGPU: tex re-inits */
	uint32_t gx_tex_loads;        /* OpenGX: uploads; SoftGPU: per-frame blits */
	uint64_t gx_tex_bytes;        /* uploaded/converted texture bytes */
	uint64_t gx_convert_us;       /* SoftGPU: CPU time converting PSX fb -> GX */
	uint32_t gx_drawdone;         /* blocking GX_DrawDone calls */
	uint64_t gx_drawdone_us;      /* time spent inside them */
	uint32_t gx_drawdone_skip;    /* texture writes that needed none: no queued draw
	                               * reads those texels (deps/opengx/tex_epoch.h) */
	uint32_t gx_batches;          /* glDrawArrays batches submitted */
	uint32_t present_frames;      /* emulated frames presented */
	uint64_t present_us;          /* time inside present/flip */
	uint64_t gx_efb_dd_ticks;     /* the EFB captures' GX_DrawDone waits (efbSync.inc; counted in
	                               * gx_drawdone, not timed in gx_drawdone_us) */
	uint64_t pres_gp_lag_ticks;   /* OpenGX present: from queueing the XFB copy (gx_vout_render) to
	                               * its draw-done interrupt = the GP's backlog at the present */
	uint64_t pres_gp_lag_max_ticks;
	uint32_t pres_gp_lag_n;

	/* CPU texture and decode kernels, timed to size them as locked-cache
	 * candidates (perf.log "texk:" line). Ticks, converted at report time. */
	uint64_t ogx_conv_ticks;      /* LoadSubTexturePageSort: CLUT expand into texturepart */
	uint32_t ogx_conv_calls;
	uint64_t ogx_conv_texels;     /* texels expanded (dx*dy per call) */
	uint64_t ogx_tile_ticks;      /* opengx glTexSubImage2D: RGB5A3 4x4 tiling + flush */
	uint32_t ogx_tile_calls;
	uint64_t mdec_ticks;          /* psxDma1: MDEC IDCT + YUV->RGB for one DMA */
	uint32_t mdec_calls;
	/* Inside that: rl2blk (run-length decode, dequantise, IDCT) against the colour
	 * conversion. mdec_blocks counts macroblocks, mdec_dconly the ones whose IDCT was
	 * the DC-only short cut. */
	uint64_t mdec_rl_us, mdec_yuv_us;
	uint32_t mdec_blocks, mdec_dconly;

	/* Storage (cdriso.c) */
	uint32_t cd_reads;            /* sector-read calls (raw + CHD) */
	uint32_t cd_idle_skips;       /* lightrec.c cd_poll_idle: CD-flag polls that jumped to the next event */
	unsigned long long cd_idle_cycles;   /* the PSX cycles they jumped */
	uint32_t gpu_idle_skips;      /* lightrec.c gpu_poll_idle: GPUSTAT / DMA2 polls that jumped */
	unsigned long long gpu_idle_cycles;
	uint64_t cd_bytes;            /* bytes handed to caller */
	uint32_t cd_seq;              /* sequential (no re-seek) reads */
	uint32_t cd_rand;             /* reads that needed a seek */
	uint32_t cd_pf_hit;           /* sector served from the read-ahead ring */
	uint32_t cd_pf_miss;          /* ring did not have it (or prefetch off: not counted) */
	uint32_t cd_pf_reads;         /* sectors the read-ahead thread fetched */
	/* The emulator's own reads after a miss: plain, or begun while the thread was inside a
	 * fetch (preempted holding libfat's or malloc's lock, perhaps: then this read waits for it) */
	uint32_t cd_sub_ahead;        /* .sub windows read ahead of the game (cdriso.c) */
	uint32_t cd_sub_reads;        /* .sub windows read on the emulator thread */
	uint32_t cd_sub_waits;        /* polls that waited for the read-ahead thread's .sub read */
	uint32_t card_looks;          /* the card-removal thread asked the SD or USB drive if it is there */
	uint32_t cd_pf_bmiss;         /* misses while the thread was mid-fetch */
	uint32_t cd_pf_miss_worst_us, cd_pf_bmiss_worst_us;
	uint64_t cd_pf_miss_us, cd_pf_bmiss_us;
	uint32_t cd_slow1, cd_slow4;  /* emulator CD reads over 1 ms, over 4 ms */
	uint32_t cd_slow50, cd_slow100, cd_slow200;   /* ... over 50 / 100 / 200 ms: the ring holds about 120 ms */
	uint32_t cdda_sectors, cdda_nonzero;   /* CD audio sectors played, and how many held a non-zero sample */
	uint32_t cd_defer_reads, cd_defer_steps, cd_defer_fallbacks;   /* smb: sector reads put off until the network block came, 1 ms steps waited, reads that gave up waiting */
	/* The front SD card's own commands, beneath libfat's cache and stdio's buffers
	 * (fileBrowser-libfat.c wraps the driver). Times are real on a Wii and ~0 under
	 * Dolphin, whose card answers at once; the counts are exact on both. "bg" = issued by
	 * the CD read-ahead thread, so the game did not wait for it. hist = read commands by
	 * size: 1 sector, 2-8 (4 KB), 9-32 (16 KB), 33-128 (64 KB), more. */
	uint32_t sd_rd, sd_rd_bg, sd_rd_worst_us, sd_rd_hist[5];
	uint64_t sd_rd_sec, sd_rd_us, sd_rd_bg_us;
	uint32_t sd_wr, sd_wr_worst_us;
	uint64_t sd_wr_sec, sd_wr_us;
	/* 240p mode (src/plugins/gpu/gles/gpuPlugin.c): switchToTVMode() calls, and the last one's size and
	 * the display range and height it came from. */
	uint32_t tv_calls, tv_w, tv_h, tv_y0, tv_y1, tv_height, tv_double;
	uint16_t tv_log[8][3];        /* the first 8 calls: width, height, vblank */
	uint32_t chd_hit;             /* CHD hunk already resident */
	uint32_t chd_miss;            /* CHD hunk decompressed */
	uint32_t chd_err;             /* chd_read failures */
	uint64_t chd_us;              /* time inside chd_read */
	uint64_t io_total_us;         /* total sector-read time */
	uint32_t io_worst_us;         /* worst single sector-read (stall) */

	/* CD-XA streaming: cdrom.c -> decode_xa.c -> src/plugins/dfsound/xa.c FeedXA -> MixCD. A gap is a
	 * MixCD call that found the XA ring empty with the repeat count used up while a stream
	 * was active: the mixer then contributes silence. */
	uint32_t xa_sectors;          /* sectors decoded and queued (FeedXA calls) */
	uint32_t xa_starts;           /* stream starts (XA ring reset) */
	uint32_t xa_fed;              /* 44.1 kHz stereo samples written into the XA ring */
	uint32_t xa_trunc;            /* FeedXA stopped early: ring full */
	uint32_t xa_fill_min, xa_fill_max; /* ring fill (samples) at FeedXA entry */
	uint32_t xa_freq, xa_stereo;  /* format of the last stream start */
	uint32_t xa_dt_min, xa_dt_max;/* PSX cycles between consecutive sectors of a stream */
	uint32_t xa_filtered;         /* XA sectors dropped by the file/channel filter */
	uint32_t xa_mix;              /* MixCD calls that consumed XA data */
	uint32_t xa_hold;             /* MixCD calls that repeated the last value: ring empty */
	uint32_t xa_gaps;             /* silence episodes while a stream was active */
	uint32_t xa_gap_calls, xa_gap_samples;
	uint32_t spu_ns;              /* mixer samples produced (44.1 kHz) */
	uint32_t spu_pulls;           /* tempo pull-backs: output driver not busy, SoundTempo on */
	uint32_t spu_busy;            /* SPU_async calls that found the output driver busy */
	uint32_t spu_desync;          /* do_samples resets: |cycle gap| > 2M cycles */
	uint32_t rcnt_fire[5];        /* psxRcntReset per root counter (3, the vblank base, never) */
	/* Where the mixer's time goes (PERF_PROF_SPU). `chans` counts channel-iterations, not
	 * channels: one per audible channel per do_channels() call. */
	uint64_t spu_adpcm_us;        /* ADPCM decode and interpolation, or the noise source */
	uint64_t spu_adsr_us;         /* the envelope */
	uint64_t spu_mix_us;          /* summing a channel into the output, dry or to reverb */
	uint64_t spu_rvb_us;          /* the reverb itself, once per call */
	uint32_t spu_chans;

	/* The geometry coprocessor (PERF_PROF_GTE). `gte_calls` is indexed by the CP2
	 * function field, so the 22 real operations sit at their own opcode numbers.
	 * Ticks, converted at report time: a 3D game issues hundreds of thousands of
	 * these a second, and perf_now_us() would charge each one a 64-bit divide. */
	uint64_t gte_ticks;

	/* Nested slices: the one-block steps an HLE exception handler runs through
	 * ExecuteBlock. `sched` is what gen_interupt() costs on those, which is the
	 * question of whether the scheduler belongs on that path at all. */
	uint64_t slice_nested_sched_ticks, slice_nested_jit_ticks, slice_nested_limit_ticks;

	/* HLE soft calls (psxbios.c SOFTCALL_END): run in one recompiler entry, stepped one
	 * block at a time (a handler's first call, or one known to leave the exception),
	 * stepped calls that left the exception, and run calls that did -- the case the
	 * per-handler learning cannot cover, which should stay 0. */
	uint32_t softcall_runs, softcall_steps, softcall_escapes, softcall_run_escapes;
	uint32_t softcall_hle_exits;  /* left through the HLE's ReturnFromException: safe */

	/* The HLE BIOS memory card (psxbios.c): asynchronous reads and writes started, and the
	 * operations finished by a game's _card_wait and by the vblank handler. */
	uint32_t card_async_reads, card_async_writes, card_done_wait, card_done_vint;

	/* The locked cache's DMA (src/wii/lc.c). */
	uint32_t lc_stores, lc_loads;
	uint64_t lc_store_bytes, lc_load_bytes, lc_wait_ticks;

	/* The GPU command loop, split (PERF_PROF_GPUSPLIT). Ticks, converted at report
	 * time. `parse` is whatever is left of GL_GPUwriteDataMem once the other three
	 * are taken out of it. */
	uint64_t gpu_vram_ticks, gpu_off_ticks, gpu_prim_ticks, gpu_parse_ticks;
	uint32_t gpu_vram_words, gpu_off_calls, gpu_prim_calls;
	/* The rest of the GPU's register time: GP1 writes (display control -- a moved
	 * display area is where a new frame is uploaded for presentation) and GPUREAD. What
	 * hw_gpu_us has beyond these and the four above is the DMA2 chain walk. */
	uint64_t gpu_gp1_ticks, gpu_read_ticks;
	uint32_t gpu_gp1_calls, gpu_read_calls;
	/* Inside GP1's display flip: the VRAM-readback bookkeeping before and after the
	 * display moves, and the presentation (updateDisplayGl) it can start. */
	uint64_t flip_geom_ticks, flip_present_ticks;
	uint32_t flip_presents;
	/* Inside a present: UploadScreen (VRAM -> GX texture, the 24-bit FMV path), its
	 * PrepareFullScreenUpload, the EFB snapshot flipEGL takes, and gx_vout_render (the
	 * copy to the TV, which can wait for the video interface). */
	uint64_t pres_upload_ticks, pres_prep_ticks, pres_capture_ticks, pres_vout_ticks;
	uint32_t pres_uploads;
	uint64_t pres_sync_ticks, efb_cap_ticks;   /* UploadScreen's efb_sync; efb_sync's live captures */
	uint32_t efb_cap_calls;
	uint32_t efb_mini_calls;   /* partial captures (efbSync.inc efb_capture_rect) */
	uint32_t efb_cap_by[8];   /* live captures by efb_sync caller (efbSync.inc efb_sync_from) */
	/* efblive: the last live geometry x y w h, the drawing area's y0 y1 then, and live switches */
	uint32_t efb_live_changes;
	int efb_live_geom[6];
	uint32_t efb_mini_by[8];     /* partial captures by efb_sync caller (as efb_cap_by) */
	uint32_t efb_mini_area[6];   /* their read areas: <=4, <=16, <=64, <=256, <=4096, more pixels */
	uint32_t efb_mini_mode[4];   /* texture reads among them by mode: 4-bit, 8-bit, 15-bit, 3 */
	unsigned long long efb_mini_ticks[4];   /* partial captures: whole, waiting for a full copy, queueing, the DrawDone */
	unsigned long long ogx_sel_ticks[3];   /* SelectSubTextureS: cache search, compress when full, load a new one */
	uint32_t ogx_sel_n[3];                 /* -, compresses, loads */
	unsigned long long ogx_scan[4];        /* CheckTextureInSubSCache: hit-search entries, free-slot entries, textures visited, free rects compared */
	uint32_t ogx_scan_reset;               /* no free space in any cache texture: the whole cache reset */	uint32_t efb_texrd[4];       /* those reads: semi-transparent prims; texels read, with bit 15, 0x0000 */
	uint32_t efb_exact[3];       /* reads needing live: nothing drawn over them since sync, drawn over, ring too short */
	/* The primitive time again, by class of GP0 command: index is the top three bits
	 * of the command byte, so 1 is the polygons, 2 the lines, 3 the sprites, and 7 the
	 * drawing-state commands (E1..E6). */
	uint64_t gpu_cls_ticks[8];
	uint32_t gpu_cls_calls[8];
	/* By GP0 command byte (00h-7Fh), for every GPU plugin (PERF_GPU_CMD): which primitive
	 * a renderer spends its time on. perf.log "gpucmd:", the ten most expensive. */
	uint64_t gpu_cmd_ticks[128];
	uint32_t gpu_cmd_calls[128];
	/* Inside the two expensive ones: the GP0 02 fill split into its GX half, its
	 * software half and the write record, and the image transfer split into the pixel
	 * loop against what FinishedVRAMWrite does afterwards. */
	uint64_t gpu_fill_gx_ticks, gpu_fill_sw_ticks, gpu_fill_mark_ticks;
	uint64_t gpu_vramfin_ticks;
	uint32_t gpu_vramfin_calls;
	/* InvalidateTextureArea (every VRAM write drops the cached textures under it): time,
	 * calls, and the texture-cache entries it looked at */
	uint64_t gpu_inv_ticks;
	uint32_t gpu_inv_calls, gpu_inv_scan;
	uint64_t gpu_cwu_ticks;   /* CheckWriteUpdate inside FinishedVRAMWrite */
	/* G5: texture-cache invalidations by source (gpuTexture.c ogx_inv_src: 0 other, 1 CPU
	 * image load, 2 move, 3 fill, 4 primitive, 5 EFB sync, 6 off-screen soft draw): calls,
	 * cached sub-textures dropped, and their texels. CPU loads that changed no pixel. */
	uint32_t inv_src_calls[8], inv_src_drop[8];
	uint64_t inv_src_texels[8];
	uint32_t vload_same, vload_changed;
	uint64_t vload_px_changed;
	/* the invalidating rects that dropped entries (distinct, first 8) and one dropped
	 * entry each: its mode, page, rect in page texels */
	struct { int16_t x, y, w, h; uint8_t src, mode, page, pad; uint8_t ex1, ey1, ex2, ey2; uint32_t n; } inv_rect[8];
	uint32_t inv_rect_n;
	/* texcheck: hits checked, texels compared, stale texels and hits, the first 8 stale ones */
	uint32_t tc_hits, tc_bad_hits;
	uint64_t tc_texels, tc_bad, tc_nonzero;
	struct { uint32_t vbl; uint16_t exp, got; uint8_t mode, page, u, v, x1, y1, x2, y2; } tc_s[8];
	uint32_t tc_n;
	/* upl: screen uploads that changed nothing -- same rectangle, same VRAM content, no
	 * primitive and no EFB clear since the last one (TEXCHECK builds: it hashes the rect) */
	uint32_t upl_checked, upl_redundant, upl_same_content;
	/* the pixels CPU loads changed since the last screen upload: their bounding box
	 * (gpuPlugin.c VW_PUT) against the upload's area */
	int16_t vw_dx0, vw_dy0, vw_dx1, vw_dy1;   /* x1/y1 exclusive; empty when x1 <= x0 */
	uint64_t upl_area_px, upl_dirty_px;
	/* One draw, split. `ogx` is every call into OpenGX's glPRIMdraw* functions; the rest
	 * of a primitive's time is the plugin preparing it. Inside ogx, `common` is the vertex
	 * format set on every draw and `state` the GX state (Z, alpha test, blend, texture
	 * object, TEV) set on every draw, twice for a blended one. `tex` and `mode` are two
	 * parts of the preparation: the texture-cache lookup and SetRenderMode. */
	uint32_t ogx_state_sets, ogx_state_skips;   /* the GX state cache in gc_gl.c */
	uint64_t ogx_draw_ticks, ogx_common_ticks, ogx_state_ticks;
	uint64_t gpu_tex_ticks, gpu_mode_ticks;
	uint32_t ogx_draw_calls, ogx_state_calls;
	uint32_t gte_calls[64];

	/* Broadway's performance counters, read once at the end of a run (PERF_PROF_PMC). */
	/* Totals since the game started. The counters themselves are 32 bits and a cycle count
	 * wraps every 2^32 / 729 MHz = 5.9 s, so they are read at every present and the deltas
	 * summed here; one read at the end would be the total modulo 2^32. */
	uint64_t pmc[4];
	uint32_t pmc_last[4];
	/* The GP's own counters (PERF_PROF_GPUTIL): CP counters 0-3 = rasterizer idle clocks, rasterizer
	 * held-up clocks, XF busy clocks, GP clocks. 32 bits, wrapping every 17.7 s at 243 MHz: read at
	 * every emulated vblank and the deltas summed here. */
	uint64_t gpc[4];
	uint32_t gpc_last[4];
	uint32_t gpc_ovf0;            /* GX_GetOverflowCount() at the game's start */
	/* FIFO-full stalls (PERF_PROF_GPUTIL, "fifostall:"): the CP interrupt's overflow (libogc suspends the
	 * GX thread) to its underflow (resumed), time base ticks, written in the interrupt (perf_fifo_cp_irq) */
	uint64_t fifo_stall_ticks;    /* total */
	uint64_t fifo_stall_max;      /* the longest one */
	uint64_t fifo_stall_t0;       /* the open one's start */
	uint32_t fifo_stall_n;        /* stalls that ended */
	uint32_t fifo_stall_open;     /* 1 between an overflow and its underflow */
	uint32_t out_dry;            /* output frames the driver had no data for (SDL: zero-filled; AESND: silence) */
	uint32_t out_drop;            /* feed() calls that found the driver full and dropped the rest */
	uint32_t out_dry_runs;        /* separate stretches of silence (AESND driver): each one is a click or a gap */
	uint32_t out_dry_run_max;     /* the longest stretch, output frames */
	uint32_t out_dry_cur;         /* the stretch in progress */
	uint32_t slice_max_ticks;     /* the longest top-level slice since the last vblank ("dryev:", perf_vblank_tick resets it) */
	uint32_t out_dry_vbl;         /* perf_vblank_now() when it began (the "adrop:" ring) */
	/* Audible silences during an XA stream (perf_silence): the one figure to compare a share with
	 * the card. Guest: the XA ring ran empty and the silence ended with XA resuming. Host: the output
	 * driver had nothing to play (the emulation stalled). Counted from SILENCE_MIN_MS up, in five
	 * duration classes (perf_silence). */
	uint32_t xa_stream_on;        /* a sector was queued and the silence since is under ~2 s */
	uint32_t silence[2][5];       /* [0] guest, [1] host */

	/* Output-stage rate control (src/plugins/dfsound/ratectl.c): the nudge applied to the playback
	 * rate, in ppm, and the queue occupancy it was computed from, in 44.1 kHz frames. */
	int32_t  rate_ppm_now, rate_ppm_min, rate_ppm_max;
	int32_t  rate_i_now;          /* the integral term's share of rate_ppm_now */
	uint32_t rate_occ_min, rate_occ_max;
	uint64_t rate_occ_sum;
	uint32_t rate_updates;        /* ratectl_update calls */
	uint32_t rate_sat;            /* updates whose demand exceeded +-RATECTL_MAX_PPM */
	uint32_t rate_changes;        /* AESND voice frequency writes (DSP path) */
	uint32_t rate_prefill;        /* output frames of silence before the queue first reached its target */
	uint32_t rate_hz;             /* frames a second of the occupancy figures above (the driver's frame rate), for the "alat:" line */
	uint32_t lat_min, lat_max, lat_n;   /* output queue in frames, to the frame (PERF_LAT), whatever the controller steers by */
	uint64_t lat_sum;
	/* The audio stream on both sides of the output resampler (resample.c resample_feed), as a
	 * frame count and an FNV-1a hash of the samples: the mixer's side is emulated output and
	 * must be the same in two runs of one input; the resampled side follows the rate control,
	 * which steers by Wii time, and may differ. perf.log "state:" at a chained game's end. */
	uint32_t spu_feed_frames, spu_feed_hash;
	uint32_t rs_out_frames, rs_out_hash;
#if PERF_PROF_GATE
	uint32_t drv_hash;            /* VSG5 "drv": FNV-1a over the bytes the output driver stored in its ring (perf_drv_bytes) */
#endif
	uint32_t limit_debt_max;     /* FrameCap: largest debt carried, 100 us ticks */
	uint32_t limit_debt_drops;    /* FrameCap: stalls longer than the debt bound, remainder dropped */
	uint64_t limit_drop_tb;       /* the first drop: Wii time base, and the limiter's tick then and due */
	uint32_t limit_drop_now, limit_drop_due;

	/* Audio timeline: one record per XA sector (F, R = stream start), gap start (G), first
	 * repeated sample (H) and a mixer heartbeat every 16th SPU_async (S). Recording starts at
	 * autoinput's 'atrace <vblank>' (or the first event without one), fills once, and is
	 * written to sd:/wiistation/atrace.log; scripts/atrace_summary.py reads it. */
	struct { uint32_t wall_us, cycle; int32_t a, b; uint16_t c; uint8_t kind; } aev[PERF_AEV_N];
	uint32_t aev_n;
	uint8_t  aev_on, aev_printed;

	/* Pad timeline: one record each time what a virtual port hands the PlayStation
	 * changes -- buttons or either stick. Both ends of the conversion are kept, so the
	 * driver's output and the bytes the game finally reads can be compared against the
	 * input Dolphin was told to send. Written to sd:/wiistation/padtrace.csv on every perf
	 * report; scripts/padtest.py generates the input and checks the result. */
	struct {
		uint32_t vbl;
		uint16_t drv_btns, out_btns;
		uint8_t  pad, type, drv_lx, drv_ly, drv_rx, drv_ry;
		uint8_t  out_lx, out_ly, out_rx, out_ry;
	} pev[PERF_PEV_N];
	uint32_t pev_n;

	/* Saves. A save state writes about 2.8 MB through gzip and a memory card 128 KB, both
	 * on the main thread with the picture frozen, so their wall time is what a player
	 * feels. `fail` counts the ones that wrote nothing. */
	uint32_t state_saves, state_loads, state_fails;
	uint64_t state_save_us, state_load_us;
	uint32_t state_bytes;          /* the last state file, uncompressed */
	uint32_t loadbar_draws;        /* frames the loading box was drawn: 0 after a save state means no bar showed */
	uint32_t mcd_saves, mcd_fails;
	uint32_t mcd_queued;          /* HLE card writes handed to the writer thread (sio.c SaveMcdByNum); mcd_saves counts the writes */
	uint64_t mcd_save_us;

	/* HLE BIOS calls by table and number (psxbios.c). `bios_custom` counts the ones a game
	 * redirected to its own code, which HLE has to run through softCall() instead. */
	uint32_t bios_a[256], bios_b[256], bios_c[256];
	uint32_t bios_custom;
	/* Wall time inside the whole HLE dispatch, from the JIT exit to the JIT re-entry:
	 * the register sync out, the BIOS function, and the sync back. Compare it with
	 * cpu_us to see what the HLE path really costs. */
	uint64_t bios_us;
	/* Of that, the part spent in the exception and boot hooks rather than in an
	 * A0/B0/C0 table call. hleop 1,2,3 and 24,25,26 are the tables; the rest are
	 * psxBiosException and the hleExc* handlers. */
	uint64_t bios_exc_us;
	uint32_t bios_exc_calls;

	/* Menu (src/ui/libgui) */
	uint32_t menu_frames;         /* Gui::draw calls */
	uint64_t menu_us;             /* time inside Gui::draw (includes the vsync wait) */
	uint64_t menu_draw_us;        /* of that, before swapBuffers: the CPU work */
	uint32_t menu_strings;        /* drawString calls */
	uint32_t menu_glyphs;         /* glyphs rastered */
	uint32_t menu_texloads;       /* font texture loads */
	uint32_t menu_small, menu_small_no;   /* strings below scale 1.0 drawn from the reduced glyph sets (IPLFont drawSmall), and not */
} perf_counters_t;

extern perf_counters_t g_perf;

/* What a game found left behind by the game before it in the same boot (a chain, or a
 * second game loaded from the menu): each module's init writes the state it is about to
 * reset, go() writes port 1's controller. perf_reset() does not clear it, because the inits
 * run before go(). Printed as "carry:"; at power-on every field is zero. */
typedef struct {
	uint32_t rcnt[3][4];          /* root counters 0..2: mode, target, irqState, counterState */
	uint32_t frame_counter;
	uint32_t spu[5];              /* cycles_played, XARepeat, spuCtrl, dwChannelsAudible, cdv */
	uint32_t sio[4];              /* StatReg, CtrlReg, padst, parp */
	uint32_t pad[4];              /* port 1 at go(): inUse, driver identifier, gc_connected, GC available[0] */
} perf_carry_t;
extern perf_carry_t g_carry;

#define PERF_INC(f)    (g_perf.f++)
#define PERF_ADD(f, n) (g_perf.f += (n))
#define PERF_SET(f, v) (g_perf.f = (v))
#define PERF_MAX(f, v) do { if ((v) > g_perf.f) g_perf.f = (v); } while (0)
/* one sample of the audio output queue, in frames: the "alat:" line (perf_prof.c) */
#define PERF_LAT(q) do { unsigned lat_q_ = (unsigned)(q); \
	if (g_perf.lat_n == 0 || lat_q_ < g_perf.lat_min) g_perf.lat_min = lat_q_; \
	if (lat_q_ > g_perf.lat_max) g_perf.lat_max = lat_q_; \
	g_perf.lat_sum += lat_q_; g_perf.lat_n++; } while (0)

/* Append one record to the audio timeline (see aev[] above). cycle is the PSX cycle the
 * event belongs to; a, b, c are event-specific and documented in perf_prof.c. */
void perf_audio_event(unsigned kind, unsigned cycle, int a, int b, unsigned c);

/* A silence of `ms` ended (host 0: the XA ring ran empty and XA resumed; 1: the output driver
 * ran dry during an XA stream). Under SILENCE_MIN_MS it is not counted: a sector is 13 ms. */
#define SILENCE_MIN_MS 20
void perf_silence(int host, unsigned ms);
/* The audio feed (cube_feed) came after a gap of `ms`: the emulation thread was away that long ("gapev:") */
void perf_feedgap(unsigned ms);
/* An output driver's dry run ("dryev:" in perf.log): start when its first request finds nothing
 * queued, end when the next one is served. peak = the largest |sample| of the block played just
 * before (start) or just after (end): both small means the game was silent anyway. Called from
 * the audio thread or the AESND interrupt; perf_vblank_tick matches each finished run with the
 * vblanks before it (where the emulation thread's time went). */
void perf_dry_start(unsigned peak);
void perf_dry_end(unsigned peak);
static inline unsigned perf_peak16(const short *s, int n)
{ int m = 0; while (n-- > 0) { int v = *s++; if (v < 0) v = -v; if (v > m) m = v; } return (unsigned)m; }

/* Rare events for a play session (Docs/guide/DEBUG_PLAY.md; references/probes.md "Session events"). Each is
 * stamped vbl=N: perf_vblank_now(), the 1-based record of the vblank in progress in the session's vtl file
 * (play build) or the chained game's vtl_NN.bin (other debug builds), so it lines up with vtl_view.py. */
unsigned perf_vblank_now(void);
/* One perf.log line "NAME: vbl=VBL " + fmt, for an event that comes a few times a minute at most (a save
 * state, a disc swap, a controller change). Main thread only. */
void perf_event(const char *name, unsigned vbl, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
/* A CD image read that took `us` (cdriso.c perf_cd_done), from PERF_CDSLOW_MS up: the "cdslow:" ring of the
 * next report (vblank, sector, ms). */
#define PERF_CDSLOW_MS 20
void perf_cd_slow(int sector, unsigned us);
/* Memory card writes (sio.c): a guest's sector write to card 1 or 2, a card file written (SaveMcd). One "mcd:"
 * line per burst, once a second passes without a write (or at the next game start or session end). */
void perf_mcd_write(int card);
void perf_mcd_file(int card, const char *name, int ok, unsigned ms);
void perf_mcd_flush(void);
void perf_ctl_poll(int fresh);   /* perf_vblank_tick: "ctl:", the controllers, at a stretch's start and at each change */

/* Microsecond timestamp (libogc ticks). Declared here, defined in
 * perf_prof.c so this header stays dependency-free (no gccore.h). */
unsigned long long perf_now_us(void);

/* What a one-second wait really takes, measured once at start-up: the part over 1000000us
 * is what the wakeups cost. `old` is the shape the network thread used before -- usleep(100)
 * ten thousand times -- and `new` is the shape it uses now. These sit outside g_perf
 * because perf_reset() wipes it at every go(). */
extern unsigned long long g_netwait_old_us, g_netwait_new_us;
extern unsigned long g_netwait_old_wakes, g_netwait_new_wakes;

/* Raw timebase ticks, no unit conversion -- for hot paths that accumulate and
 * convert once at report time. See the cpu_ticks comment above. */
unsigned long long perf_now_ticks(void);

/* Zero all counters (called when a game session starts). */
void perf_reset(void);
void perf_log_begin(void);   /* start this boot's perf.log, once */
void perf_log_restart(void);   /* start it again, header first: after a lab run's staging (lab_net.c), at a chain's start */

/* Write one summary block to sd:/wiistation/perf.log (+ DEBUG overlay /
 * SysPrintf when available). */
void perf_report(void);
void perf_share_lists(void);      /* a game ended: its share requests and stalls, one line each */

/* Call once per presented emulated frame with the flip cost in us.
 * Accumulates present time and auto-reports ~every 30 s. */
void perf_present_tick(unsigned long long present_us);
/* Call once per emulated vblank: the "dump <vblank>" of the autoinput script. */
void perf_vblank_tick(void);
/* The menu has no presented game frame, so it reports on its own draw count: call once per
 * Gui::draw, and the counters are appended to perf.log every PERF_REPORT_EVERY_FRAMES. */
void perf_menu_tick(void);
/* MenuContext construction at start-up, us (GamecubeMain). */
void perf_menu_init_us(unsigned long long us);
#if PERF_PROF_TRACE
void perf_prim_trace(unsigned cmd, unsigned flags, unsigned abr, unsigned color, int x0, int y0, int x1, int y1);
#else
static inline void perf_prim_trace(unsigned cmd, unsigned flags, unsigned abr, unsigned color, int x0, int y0, int x1, int y1)
{ (void)cmd; (void)flags; (void)abr; (void)color; (void)x0; (void)y0; (void)x1; (void)y1; }
#endif
void perf_autoinput_event(unsigned vblank, unsigned mask);
/* A VRAM transfer for sd:/wiistation/vramio.log (perf_prof.c). kind: 0xC0 read, 0xA0 load,
 * 0x80 move, 0xC1 readback outcome. */
void perf_vram_event(unsigned kind, int x, int y, int w, int h, int a, int b);
void perf_tty(const char *s);   /* the run's console text, for sd:/wiistation/tty.log */
void perf_vtl_flush(int game);  /* the per-vblank timeline, to sd:/wiistation/vtl_NN.bin */
#if PERF_PROF_COV
void perf_cov_window(int on);   /* coverage counts only while on: go() around the Execute loop */
#else
static inline void perf_cov_window(int on) { (void)on; }
#endif
void perf_state_log(int game);  /* guest RAM/VRAM hashes at a chained game's end: perf.log "state:" */
/* The input script's "padgone <port> <from> <to> <mode>" (PadWiiSX.c reads it, PadSSSPSX.c plays it): between
 * those vblanks the game finds the controller of the port, or of one slot of its multitap, gone. */
enum padgone_mode {
	PADGONE_OFF,      /* no line */
	PADGONE_NONE,     /* "none": nothing changes, only the "padgone:" counters: the run to compare with */
	PADGONE_REST,     /* "rest": the controller answers as before, nothing pressed */
	PADGONE_DIGITAL,  /* "digital": a digital pad (41h) with nothing pressed, then the controller as it was */
	PADGONE_EMPTY,    /* "empty": no answer, then the controller as it was */
	PADGONE_REPLUG,   /* "replug": no answer, then a controller just powered on: a DualShock is digital */
	PADGONE_MODES
};
struct padgone { int port, slot; unsigned from, to; enum padgone_mode mode; };
extern struct padgone autoinput_padgone;   /* PadWiiSX.c, with the names */
extern const char *const padgone_names[PADGONE_MODES];
void pad_gone_end(void);        /* a chained game's end: the last "padgone:" line (PadSSSPSX.c) */
void perf_mem_closed(void);     /* the memory in use once a game is closed: perf.log "gameclose:" */
/* One record per output-driver request (sdl.c callback, cube.c feed): where the mixer was
 * when the Wii asked, to aq_NN.bin at a chained game's end (scripts/aq_cmp.py). */
void perf_aq_log(unsigned queued, int ppm);
void perf_drop_note(void);   /* the first audio drop of a game: its vblank goes to perf.log */
static inline unsigned perf_fnv(unsigned h, const short *s, int n)
{ while (n-- > 0) h = (h ^ (unsigned short)*s++) * 16777619u; return h; }
#if PERF_PROF_GATE
/* Gate and cov builds (VSG5, Docs/testing/TEST_METHOD_DESIGN.md): the output drivers (src/plugins/dfsound/sdl.c, cube.c) hash what they
 * store in their rings (perf_drv_bytes: a running byte-wise FNV-1a, so the split into chunks does not
 * matter), and a present is synchronous (perf_frame_wait spins on the flag the copy-done callback
 * clears, perf_frame_present hashes the finished XFB in the calling thread and records it). */
static inline void perf_drv_bytes(const void *p, int n)
{
	const unsigned char *b = (const unsigned char *)p;
	unsigned h = g_perf.drv_hash;
	while (n-- > 0) h = (h ^ *b++) * 16777619u;
	g_perf.drv_hash = h;
}
/* an integer (a ring index) mixed into the same running hash, as four bytes, low byte first */
static inline void perf_drv_u32(unsigned v)
{
	unsigned h = g_perf.drv_hash;
	int i;
	for (i = 0; i < 4; i++, v >>= 8) h = (h ^ (v & 0xff)) * 16777619u;
	g_perf.drv_hash = h;
}
int perf_frame_wait(volatile int *busy);   /* 1 once *busy is 0; 0 after ~3 s (logged) */
void perf_frame_present(int kind, const void *xfb, int done);   /* kind 0 OpenGX copy, 1 soft copy, 2 mode change, 3 audio feed timeout marker */
/* An output driver found its ring full. In gate and cov builds the feed never drops (a drop depends on how fast the Wii's audio DMA
 * drained the ring, i.e. on host speed): the driver calls this in a loop, with *t0 = 0 on the first call. 1 = the thread slept a
 * moment, test the ring again; 0 = it stayed full for ~3 s: logged, recorded as a marker frame (kind 3, hash 0xBAD0F00D) so abcmp
 * refuses PROVEN, and the driver drops as before. */
int perf_feed_stall(unsigned long long *t0);
#endif
void perf_stack_log(const char *where);   /* the main thread's deepest stack use: perf.log "stack:" */
void perf_fatal_log(unsigned code, const char *reason);   /* ws_fatal: perf.log "fatal:" */
void perf_ram_write(char who, unsigned madr, unsigned bytes);   /* "ramwatch": a DMA or HLE copy into guest RAM */
void perf_cd_cmd(unsigned cmd, const unsigned char *param, unsigned n, unsigned cycle);   /* "cdlog": the CD commands */
void perf_cd_rearm(int line, unsigned now, unsigned s_cycle, unsigned cycle, unsigned armed);
/* the PSX PC at each vblank: where the CPU spends its time, "pcs:" in perf.log */
void perf_pc_sample(unsigned pc);

/* One pad record (see pev[] above). `type` is the driver's identifier letter, or 0 for a
 * port with nothing assigned. Sticks are packed x << 8 | y. Repeats are dropped, so a
 * stick held still costs one record, not one per poll. */
void perf_pad_event(unsigned pad, unsigned type, unsigned drv_btns, unsigned drv_l,
                    unsigned drv_r, unsigned out_btns, unsigned out_l, unsigned out_r);

#else /* !PERF_PROF: everything is a no-op */

#define PERF_PROF_NETWAIT 0
#define PERF_PROF_BIOS 0
#define PERF_PROF_MDEC 0
#define PERF_PROF_SPU 0
#define PERF_PROF_PMC 0
#define PERF_PROF_GTE 0
#define PERF_PROF_GPUSPLIT 0
#define PERF_TIME(field, expr) do { expr; } while (0)
#define PERF_GPU_CMD(cmd, expr) do { expr; } while (0)

#define PERF_PROF_TRACE 0
#define PERF_PROF_GPU   0
#define PERF_PROF_CPU   0
#define PERF_PROF_IO    0

#define PERF_INC(f)    ((void)0)
#define PERF_ADD(f, n) ((void)(n))
#define PERF_PMC_PAUSE() ((void)0)
#define PERF_PMC_RESUME() ((void)0)
#define PERF_SET(f, v) ((void)(v))
#define PERF_MAX(f, v) ((void)(v))
#define PERF_LAT(q) ((void)(q))
#define perf_audio_event(k, cy, a, b, c) ((void)0)
#define perf_silence(host, ms) ((void)0)
#define perf_feedgap(ms) ((void)0)
#define perf_dry_start(peak) ((void)0)
#define perf_dry_end(peak) ((void)0)
#define perf_event(...) ((void)0)
#define perf_cd_slow(sector, us) ((void)0)
#define perf_mcd_write(card) ((void)0)
#define perf_mcd_file(card, name, ok, ms) ((void)0)
#define perf_mcd_flush() ((void)0)
static inline unsigned perf_vblank_now(void) { return 0; }
#define perf_aq_log(q, ppm) ((void)0)
#define perf_drop_note() ((void)0)
static inline void perf_drv_bytes(const void *p, int n) { (void)p; (void)n; }
static inline void perf_drv_u32(unsigned v) { (void)v; }
static inline int perf_frame_wait(volatile int *busy) { (void)busy; return 1; }
static inline void perf_frame_present(int kind, const void *xfb, int done) { (void)kind; (void)xfb; (void)done; }
static inline unsigned long long perf_now_us(void) { return 0; }
static inline unsigned long long perf_now_ticks(void) { return 0; }
static inline void perf_reset(void) {}
static inline void perf_log_begin(void) {}
static inline void perf_log_restart(void) {}
static inline void log_sync(void) {}
static inline void log_files_dirty(void) {}
static inline void perf_report(void) {}
static inline void perf_share_lists(void) {}
static inline void perf_present_tick(unsigned long long present_us) { (void)present_us; }
static inline void perf_vblank_tick(void) {}
static inline void perf_menu_tick(void) {}
static inline void perf_menu_init_us(unsigned long long us) { (void)us; }
static inline void perf_prim_trace(unsigned cmd, unsigned flags, unsigned abr, unsigned color, int x0, int y0, int x1, int y1)
{ (void)cmd; (void)flags; (void)abr; (void)color; (void)x0; (void)y0; (void)x1; (void)y1; }
static inline void perf_autoinput_event(unsigned vblank, unsigned mask) { (void)vblank; (void)mask; }
static inline void perf_pc_sample(unsigned pc) { (void)pc; }
static inline void perf_tty(const char *s) { (void)s; }
static inline void perf_vtl_flush(int game) { (void)game; }
static inline void perf_cov_window(int on) { (void)on; }
static inline void perf_state_log(int game) { (void)game; }
static inline void perf_mem_closed(void) {}
static inline void perf_stack_log(const char *where) { (void)where; }
static inline void perf_fatal_log(unsigned code, const char *reason) { (void)code; (void)reason; }
static inline void perf_ram_write(char who, unsigned madr, unsigned bytes) { (void)who; (void)madr; (void)bytes; }
static inline void perf_cd_cmd(unsigned cmd, const unsigned char *param, unsigned n, unsigned cycle) { (void)cmd; (void)param; (void)n; (void)cycle; }
static inline void perf_cd_rearm(int line, unsigned now, unsigned s_cycle, unsigned cycle, unsigned armed) { (void)line; (void)now; (void)s_cycle; (void)cycle; (void)armed; }
static inline void perf_vram_event(unsigned kind, int x, int y, int w, int h, int a, int b)
{ (void)kind; (void)x; (void)y; (void)w; (void)h; (void)a; (void)b; }
static inline void perf_pad_event(unsigned pad, unsigned type, unsigned drv_btns, unsigned drv_l,
                                  unsigned drv_r, unsigned out_btns, unsigned out_l, unsigned out_r)
{ (void)pad; (void)type; (void)drv_btns; (void)drv_l; (void)drv_r; (void)out_btns; (void)out_l; (void)out_r; }

#endif /* PERF_PROF */

#ifdef __cplusplus
}
#endif

#endif /* PERF_PROF_H */
