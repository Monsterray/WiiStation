#ifdef PERF_PROF
/* perf_prof.c - Phase 1 profiling counters + report.
 *
 * Report sinks (best effort, never fatal):
 *  - sd:/wiistation/perf.log (append) -- the durable record for A/B runs;
 *  - on-screen DEBUG overlay rows 22..35 when SHOW_DEBUG is on;
 *  - SysPrintf (USB gecko) when PRINTGECKO is on.
 */
#include <stdio.h>
#include <stdarg.h>           /* perf_event */
#include <malloc.h>
#include <string.h>
#include <unistd.h>           /* usleep: perf_feed_stall */
#include <gccore.h>
#ifdef HW_RVL
#include <wiiuse/wpad.h>      /* the vbltick line */
#endif
#include <ogc/lwp_watchdog.h>
#include "ogc_compat.h"       /* WS_LIBOGC3 */
#include <ogc/machine/processor.h>   /* _CPU_ISR_Disable: the fifostall and hostirq lines (deep has no PMC section to include it) */
#if WS_LIBOGC3
#include <tuxedo/thread.h>    /* KThread: the threads: line walks s_firstThread */
#else
#include <ogc/lwp_objmgr.h>   /* the threads: line (_lwp_thr_objects) */
#include <ogc/lwp_threads.h>
#endif

#include "perf_prof.h"
#include "version.h"
#include "screenshot.h"   /* screenshot_sync_vram */
#include "lc.h"
#include "gc_input/controller.h"   /* the ports report below */
#include "mem2_manager.h"
#include "fileBrowser/smb2dev.h"   /* the smb: line */
#include "../core/psxcommon.h"
#include "../core/cdriso.h"      /* cdrIsoImageInfo: the image: line */
#include "../core/r3000a.h"      /* psxRegs, for perf_state_log */
#include "MEM2.h"   /* NEW_MEM2_LO, LIGHTREC_CODE_SIZE: the mem2map: line */
#include "../plugins/gpu/lib/gx_overlay.h"   /* gx_tv_mode: frm_cfg_hash */

/* Diagnostic-only; declared here rather than in mem2_manager.h so the
 * profiler stays the single consumer. */
extern uint32_t gx_mem2_check(void);
extern char padType[10];   /* wiiSXconfig.h: the ctl: line */

#ifdef SHOW_DEBUG
#include "DEBUG.h"
#endif

perf_counters_t g_perf;
perf_carry_t g_carry;

unsigned long long perf_now_us(void)
{
	// gettime() (u64), NOT gettick() (u32): the Wii time base advances at
	// TB_TIMER_CLOCK*1000 == 60,750,000 ticks/sec, so a 32-bit tick counter
	// wraps every 2^32/60.75e6 ~= 70.7 seconds. Reports are emitted every
	// 1800 frames (~30 s), so wraps landed inside measurement windows
	// routinely, and every "perf_now_us() - t0" that straddled one underflowed
	// into a huge u64 (cpu_us/present_us showing ~1.8e19 in perf.log).
	//
	// ticks_to_microsecs() divides a u64: a libgcc call (__udivdi3) on this 32-bit CPU,
	// and 11% of a debug run's busy time with the probes that call this per HLE call, per
	// SPU mix and per CD sector (hprof, 2026-10-01). Multiply by 2^24/TB_TIMER_CLOCK (in
	// MHz) instead: 0.6 ppm low, no overflow before 12 days of uptime.
	return (gettime() * (((1ULL << 24) * 1000 + TB_TIMER_CLOCK / 2) / TB_TIMER_CLOCK)) >> 24;
}

unsigned long long perf_now_ticks(void)
{
	return gettime();
}

#if PERF_PROF_BIOS
/* The busiest HLE BIOS calls, by name (40: a game calls the rare ones that matter once or twice). A game that uses none prints nothing. */
extern char *biosA0n[256], *biosB0n[256], *biosC0n[256];

static void perf_report_bios(FILE *f)
{
	struct { const char *tab; unsigned n; unsigned long c; } top[40], t;
	const uint32_t *counts[3] = { g_perf.bios_a, g_perf.bios_b, g_perf.bios_c };
	char *const *names[3] = { biosA0n, biosB0n, biosC0n };
	static const char tabs[3] = { 'A', 'B', 'C' };
	unsigned long total = 0;
	int ntop = 0, i, j, k;

	memset(top, 0, sizeof(top));
	for (i = 0; i < 3; i++) {
		for (j = 0; j < 256; j++) {
			if (!counts[i][j])
				continue;
			total += counts[i][j];
			/* keep the forty biggest, insertion sorted: the list is tiny */
			t.tab = &tabs[i]; t.n = j; t.c = counts[i][j];
			for (k = 0; k < ntop && top[k].c >= t.c; k++)
				;
			if (k >= 40)
				continue;
			if (ntop < 40)
				ntop++;
			for (int m = ntop - 1; m > k; m--)
				top[m] = top[m - 1];
			top[k] = t;
		}
	}
	if (!total)
		return;

	fprintf(f, "bios: calls=%lu custom=%lu us=%llu exc=%lu exc_us=%llu |", total,
		(unsigned long)g_perf.bios_custom, g_perf.bios_us,
		(unsigned long)g_perf.bios_exc_calls, g_perf.bios_exc_us);
	for (i = 0; i < ntop; i++) {
		int tab = top[i].tab - tabs;
		const char *nm = names[tab][top[i].n];
		fprintf(f, " %c%02x:%s=%lu", tabs[tab], top[i].n,
			nm ? nm : "?", top[i].c);
	}
	fprintf(f, "\n");
}
#endif

/* PmcSet (GamecubeMain.cpp's table): defined in every debug build, read by the pmc and play ones. The play build
 * starts at set 1 "stall" (cycles, instructions, L1 load-miss cycles, mispredicted branches: IPC and what stalls it,
 * the emulation thread only); a PmcSet key in settings.ini still wins. */
char perf_pmc_set = PERF_PLAY && PERF_PROF_PMC ? 1 : 0;

#if PERF_PROF_PMC
#include <ogc/machine/processor.h>

#ifndef MSR_PM
#define MSR_PM 0x00000004       /* the 750 performance-monitor mark bit */
#endif

/* The PmcSet setting. Encodings from wii-bench's verified tables (docs/hardware/cpu-cache-timing.md:
 * cpu.pmc.* and cpu-cache.miss-counters.pmc; MMCR0 and MMCR1 layouts, LSB first):
 *   MMCR0: DMR 0x08000000 (frozen while MSR[PM] = 0), THRESHOLD bits 16-21, PMC1SELECT << 6, PMC2SELECT << 0
 *   MMCR1: PMC3SELECT << 27, PMC4SELECT << 22
 * PMC1 sel 1 cycles, 2 instructions, 10 with THRESHOLD t = loads whose L1 miss time exceeds t cycles
 * (L2 hit 5.5, MEM1 36.5, MEM2 137: t = 40 is MEM2 only). PMC2 sel 5 L1 I-misses, 7 L2 I-misses.
 * PMC3 sel 5 L1 D-misses, 7 L2 D-misses, 15 L1 load-miss cycles (reserved in the manual, verified).
 * PMC4 sel 5 L2 castouts, 8 mispredicted branches. Dolphin counts selects 1 only. */
#define PMC_DMR 0x08000000u
#define PMC_THR(t) (((unsigned)(t) & 63u) << 16)
#define PMC_S1(s) ((unsigned)(s) << 6)
#define PMC_S2(s) ((unsigned)(s))
#define PMC_S3(s) ((unsigned)(s) << 27)
#define PMC_S4(s) ((unsigned)(s) << 22)
static const struct { const char *name; uint32_t mmcr0, mmcr1; } pmc_sets[] = {
	{ "base",  PMC_MMCR0, PMC_MMCR1 },
	{ "stall", PMC_DMR | PMC_S1(1) | PMC_S2(2), PMC_S3(15) | PMC_S4(8) },
	{ "mem",   PMC_DMR | PMC_THR(40) | PMC_S1(10) | PMC_S2(7), PMC_S3(7) | PMC_S4(5) },
	{ "l1",    PMC_DMR | PMC_S1(1) | PMC_S2(5), PMC_S3(5) | PMC_S4(2) },
	/* 4 and 5 check the THRESHOLD split of PMC1 sel 10 (fact cpu.pmc.mmcr0-options): thr 6 = loads served by
	 * MEM1 or MEM2 (L2 misses), thr 40 (set 2) = MEM2 only, thr 0 = load-miss cycles, which PMC3 sel 15 also counts. */
	{ "thr6",  PMC_DMR | PMC_THR(6) | PMC_S1(10) | PMC_S2(2), PMC_S3(7) | PMC_S4(2) },
	{ "thr0",  PMC_DMR | PMC_THR(0) | PMC_S1(10) | PMC_S2(1), PMC_S3(15) | PMC_S4(8) },
};
static int pmc_set_now;

/* Point the counters at the chosen events and zero them. Called from perf_reset(), so the
 * numbers cover one run of the emulated machine. perf_reset runs in the emulation thread: with
 * DMR that thread alone gets MSR[PM] (a thread's MSR[PM] is in its saved context; the others
 * start without it), so the counters follow the emulation and nothing else. */
static void perf_pmc_start(void)
{
	int set = perf_pmc_set;
	if (set < 0 || set >= (int)(sizeof pmc_sets / sizeof pmc_sets[0]))
		set = 0;
	pmc_set_now = set;
	mtmmcr0(0);                 /* stop counting while the selects change */
	mtpmc1(0); mtpmc2(0); mtpmc3(0); mtpmc4(0);
	mtmmcr1(pmc_sets[set].mmcr1);
	if (pmc_sets[set].mmcr0 & PMC_DMR)
		mtmsr(mfmsr() | MSR_PM);
	mtmmcr0(pmc_sets[set].mmcr0);
}

/* The frame limiter's wait is not emulation: with a DMR set, MSR[PM] off around it. */
void perf_pmc_pause(void)
{
	if (pmc_sets[pmc_set_now].mmcr0 & PMC_DMR)
		mtmsr(mfmsr() & ~MSR_PM);
}
void perf_pmc_resume(void)
{
	if (pmc_sets[pmc_set_now].mmcr0 & PMC_DMR)
		mtmsr(mfmsr() | MSR_PM);
}

/* Add what each counter moved since the last read. Called at every present (well inside the
 * 5.9 s it takes a 32-bit cycle count to wrap) and once more at report time. The unsigned
 * subtraction is right across a wrap. */
static void perf_pmc_read(void)
{
	uint32_t now[4];
	int i;
	now[0] = mfpmc1(); now[1] = mfpmc2(); now[2] = mfpmc3(); now[3] = mfpmc4();
	for (i = 0; i < 4; i++) {
		g_perf.pmc[i] += (uint32_t)(now[i] - g_perf.pmc_last[i]);
		g_perf.pmc_last[i] = now[i];
	}
}
#endif

#if PERF_PROF_GPUTIL
/* The GP counters (perf_prof.h, PERF_PROF_GPUTIL). The words go out through the write-gather pipe
 * as libogc's GX_InitXfRasMetric sends its own: BP 0x2402C064 = counter 0 rasterizer field 4 (idle,
 * waiting for triangles), counter 1 field 3 (held up by TEV or texture); XF 0x1006 = 0x0C000 =
 * counter 2 XF field 16 (busy), counter 3 XF field 1 (GP clocks). wii-bench template/lib/wiiperf
 * does the same. */
#define GPUTIL_CP ((volatile u16 *)0xCC000000)

/* CP counter i (registers 0x40 + 4i low half, +2 high half), the high half re-read until it holds:
 * one high-then-low read tears a few times in 20000 (fact gx.gp-counters.width-devwii). */
static u32 perf_gputil_cnt(unsigned i)
{
	volatile u16 *r = GPUTIL_CP + 0x20 + 2 * i;
	u16 hi = r[1], lo, h2;
	do {
		h2 = hi;
		lo = r[0];
		hi = r[1];
	} while (hi != h2);
	return (u32)hi << 16 | lo;
}

/* Add what each counter moved since the last read. Every emulated vblank (perf_vblank_tick) and
 * at report time; the unsigned subtraction is right across a wrap. */
static void perf_gputil_read(void)
{
	int i;
	for (i = 0; i < 4; i++) {
		u32 now = perf_gputil_cnt(i);
		g_perf.gpc[i] += (u32)(now - g_perf.gpc_last[i]);
		g_perf.gpc_last[i] = now;
	}
}

/* FIFO-full stalls (issue #55). libogc's CP interrupt handler (gx.c __GXCPInterruptHandler) suspends
 * the GX thread when the FIFO passes its high watermark (overflow: GX_GetOverflowCount() goes up)
 * and resumes it when the GP has drained it to the low watermark (underflow). Neither handler can be
 * reached, so this wraps the whole interrupt: a stall opens when the count moved during the call and
 * closes at the first later call that leaves the CP status saying underflow (the bit libogc acted on:
 * it stays set while the GX thread, the only writer, is suspended). Both stamps are taken in the
 * interrupt, so the time is the GX thread's suspension to within the interrupt's own latency; the
 * scheduler may run a higher-priority thread before the GX thread, which is not counted. Other
 * threads (sound, the read-ahead) run during a stall: it is the GX thread's time, not the CPU's. */
static raw_irq_handler_t perf_fifo_cp_orig;
static void hirq_note(int i, uint64_t t0);   /* hostirq: below */

static void perf_fifo_cp_irq(u32 irq, void *ctx)
{
	u32 ovf = GX_GetOverflowCount();
	uint64_t hirq_t0 = gettime();
	perf_fifo_cp_orig(irq, ctx);
	hirq_note(0, hirq_t0);
	if (g_perf.fifo_stall_open) {
		u8 hi, lo, readIdle, cmdIdle, brk;
		GX_GetGPStatus(&hi, &lo, &readIdle, &cmdIdle, &brk);
		if (lo) {
			uint64_t d = gettime() - g_perf.fifo_stall_t0;
			g_perf.fifo_stall_ticks += d;
			if (d > g_perf.fifo_stall_max)
				g_perf.fifo_stall_max = d;
			g_perf.fifo_stall_n++;
			g_perf.fifo_stall_open = 0;
		}
	}
	if (GX_GetOverflowCount() != ovf) {
		g_perf.fifo_stall_t0 = gettime();
		g_perf.fifo_stall_open = 1;
	}
}

/* Once per boot: libogc's GX_Init set the handler and nothing sets it again. */
static void perf_fifo_stall_hook(void)
{
	raw_irq_handler_t cur = IRQ_GetHandler(IRQ_PI_CP);
	if (cur && cur != perf_fifo_cp_irq) {
		perf_fifo_cp_orig = cur;
		IRQ_Request(IRQ_PI_CP, perf_fifo_cp_irq, NULL);
	}
}

/* "fifostall:" -- n stalls, us in total, the longest in us, since the game started, and the FIFO size in KiB
 * (the GxFifo setting, libgui/GraphicsGX.cpp). ovf on the gputil line counts overflows; n here
 * counts the stalls that ended (one may be open at the report). */
static void perf_fifo_stall_report(FILE *f)
{
	extern unsigned gx_fifo_bytes;
	uint64_t t, mx;
	uint32_t n;
	u32 level;
	_CPU_ISR_Disable(level);   /* the interrupt writes the three */
	t = g_perf.fifo_stall_ticks;
	mx = g_perf.fifo_stall_max;
	n = g_perf.fifo_stall_n;
	_CPU_ISR_Restore(level);
	fprintf(f, "fifostall: n=%lu us=%llu max=%llu fifo_kb=%u\n", (unsigned long)n,
		(unsigned long long)ticks_to_microsecs(t), (unsigned long long)ticks_to_microsecs(mx),
		gx_fifo_bytes >> 10);
}

/* "hostirq:" -- what the interrupt handlers cost the CPU, per cause (the ones with a handler at
 * the game's start): n calls, us in the handler, and the longest call in us. Exceptions leave the
 * counters of a DMR pmc set (MSR[PM] clear), so this is the time the emulation does not see. The
 * handlers are wrapped once per boot (the original is kept in hirq_orig, the context is NULL for
 * all of libogc's own: the CP wrapper above already assumes it); the CP cause is timed by
 * perf_fifo_cp_irq. A handler that libogc or the game installs later replaces the wrapper and
 * drops out of the count. */
#define HIRQ_N 16
static const struct { u32 irq; const char *name; } hirq_causes[HIRQ_N] = {
	{ IRQ_PI_CP, "cp" }, { IRQ_PI_PETOKEN, "token" }, { IRQ_PI_PEFINISH, "finish" }, { IRQ_PI_VI, "vi" },
	{ IRQ_PI_SI, "si" }, { IRQ_PI_DI, "di" }, { IRQ_DSP_DSP, "dsp" }, { IRQ_DSP_AI, "ai" },
	{ IRQ_DSP_ARAM, "aram" }, { IRQ_EXI0_EXI, "exi0" }, { IRQ_EXI0_TC, "exi0tc" }, { IRQ_EXI1_EXI, "exi1" },
	{ IRQ_EXI1_TC, "exi1tc" }, { IRQ_EXI2_EXI, "exi2" }, { IRQ_EXI2_TC, "exi2tc" }, { IRQ_PI_HSP, "hsp" },
};
static raw_irq_handler_t hirq_orig[HIRQ_N];
static struct { uint32_t n; uint64_t ticks, max; } hirq[HIRQ_N];

static void hirq_note(int i, uint64_t t0)
{
	uint64_t d = gettime() - t0;
	hirq[i].n++;
	hirq[i].ticks += d;
	if (d > hirq[i].max)
		hirq[i].max = d;
}

static void hirq_irq(u32 irq, void *ctx)
{
	uint64_t t0 = gettime();
	int i;
	for (i = 1; i < HIRQ_N && hirq_causes[i].irq != irq; i++)
		;
	hirq_orig[i](irq, ctx);
	hirq_note(i, t0);
}

static void perf_hostirq_hook(void)
{
	int i;
	for (i = 1; i < HIRQ_N; i++) {
		raw_irq_handler_t cur;
		if (hirq_orig[i])
			continue;   /* hooked already: a second install would make it chain to itself */
		cur = IRQ_GetHandler(hirq_causes[i].irq);
		if (cur && cur != hirq_irq) {
			hirq_orig[i] = cur;
			IRQ_Request(hirq_causes[i].irq, hirq_irq, NULL);
		}
	}
}

static void perf_hostirq_report(FILE *f)
{
	int i;
	u32 level;
	fprintf(f, "hostirq:");
	for (i = 0; i < HIRQ_N; i++) {
		uint32_t n;
		uint64_t t, mx;
		_CPU_ISR_Disable(level);   /* the interrupts write them */
		n = hirq[i].n; t = hirq[i].ticks; mx = hirq[i].max;
		_CPU_ISR_Restore(level);
		if (n)
			fprintf(f, " %s=%lu/%llu/%llu", hirq_causes[i].name, (unsigned long)n,
				(unsigned long long)ticks_to_microsecs(t), (unsigned long long)ticks_to_microsecs(mx));
	}
	fprintf(f, "\n");
}

/* "memtraffic:" -- the ten MI request counters (fact memory.mi.request-counters): 32-byte requests to
 * MEM1 per requester, in the SDK's GXReadMemMetric order: cp tc cpu_rd cpu_wr dsp io vi pe rf fi.
 * They stop at 0xffffffff instead of wrapping, and some start there, so they are cleared (16-bit
 * writes of 0 to both halves, as GXClearMemMetric) at each game's start. MEM1 only: MEM2 traffic is
 * invisible here (a MEM2 miss is the PMC "mem" set's PMC1). rf counts time (2.5 M/s), not requests.
 * Each is two 16-bit halves, high first; the high half is re-read until it holds. Dolphin: all 0. */
#define MI_CTR ((volatile u16 *)0xCC004000)
static void perf_memtraffic_clear(void)
{
	int i;
	for (i = 0; i < 10; i++) {
		MI_CTR[0x32 / 2 + 2 * i] = 0;
		MI_CTR[0x34 / 2 + 2 * i] = 0;
	}
}

static void perf_memtraffic_report(FILE *f)
{
	static const char *const nm[10] = { "cp", "tc", "cpu_rd", "cpu_wr", "dsp", "io", "vi", "pe", "rf", "fi" };
	int i;
	fprintf(f, "memtraffic:");
	for (i = 0; i < 10; i++) {
		volatile u16 *r = MI_CTR + 0x32 / 2 + 2 * i;
		u16 hi = r[0], lo, h2;
		do {
			h2 = hi;
			lo = r[1];
			hi = r[0];
		} while (hi != h2);
		fprintf(f, " %s=%lu", nm[i], (unsigned long)((u32)hi << 16 | lo));
	}
	fprintf(f, "\n");
}

/* Select the counters and clear them, at each game's start (perf_reset, main thread, no GX_Begin
 * open). The words are in the FIFO behind whatever the menu drew: the DrawDone makes the GP take
 * them before the clear, so no count of an older selection is left in the totals. */
static void perf_gputil_start(void)
{
	perf_fifo_stall_hook();
	perf_hostirq_hook();
	memset(hirq, 0, sizeof hirq);
	perf_memtraffic_clear();
	volatile u8 *wg8 = (volatile u8 *)0xCC008000;
	volatile u32 *wg32 = (volatile u32 *)0xCC008000;
	*wg8 = 0x61; *wg32 = 0x2402C064;                    /* BP 0x24: rasterizer fields 4 and 3 */
	*wg8 = 0x10; *wg32 = 0x1006; *wg32 = 0x0C000;       /* XF 0x1006: XF fields 16 and 1 */
	GX_Flush();
	GX_DrawDone();
	GPUTIL_CP[2] = 4;                                   /* CP 0x04: clear the counters */
	GPUTIL_CP[2] = 0;
	memset(g_perf.gpc_last, 0, sizeof g_perf.gpc_last);
	perf_gputil_read();                                 /* the start: what the clear left */
	memset(g_perf.gpc, 0, sizeof g_perf.gpc);
	g_perf.gpc_ovf0 = GX_GetOverflowCount();
}

/* "gputil:" -- per mille of the GP clocks: util (busy = not waiting for triangles), held (the
 * rasterizer held up by TEV or texture: texture-bound), xf (the XF busy); wait = the CPU's
 * GX_DrawDone waits (OpenGX's, the present's lifecycle drain, the EFB captures) per mille of
 * the wall; ovf = times the FIFO filled and libogc suspended the drawing thread. The verdict is
 * advisory, from the recipe's midpoints (util 0.95, wait 0.5, util 0.5), untested on real games:
 * gp (GP-bound: saturated and the CPU waits for it), gp-sat (saturated, the CPU does not wait),
 * cpu (the GP waits for the CPU), mid (between). Dolphin's counters read 0: util=n/a. */
static void perf_gputil_report(FILE *f, unsigned long long wall_us)
{
	unsigned long long clks, wait_us;
	unsigned wait_pm;
	perf_gputil_read();
	clks = g_perf.gpc[3];
	wait_us = g_perf.gx_drawdone_us + ticks_to_microsecs(g_perf.gx_efb_dd_ticks);
	wait_pm = wall_us ? (unsigned)(wait_us * 1000 / wall_us) : 0;
	if (!clks) {
		fprintf(f, "gputil: util=n/a clks=0 wait_us=%llu wait_pm=%u ovf=%lu verdict=n/a\n",
			wait_us, wait_pm, (unsigned long)(GX_GetOverflowCount() - g_perf.gpc_ovf0));
		return;
	}
	{
		unsigned long long idle = g_perf.gpc[0] < clks ? g_perf.gpc[0] : clks;
		unsigned util_pm = (unsigned)(1000 - idle * 1000 / clks);
		unsigned held_pm = (unsigned)(g_perf.gpc[1] * 1000 / clks);
		unsigned xf_pm = (unsigned)(g_perf.gpc[2] * 1000 / clks);
		const char *v = util_pm >= 950 ? (wait_pm > 500 ? "gp" : "gp-sat") : util_pm < 500 ? "cpu" : "mid";
		fprintf(f, "gputil: util_pm=%u held_pm=%u xf_pm=%u wait_pm=%u wait_us=%llu clks=%llu idle=%llu held=%llu"
			" xfbusy=%llu ovf=%lu verdict=%s\n",
			util_pm, held_pm, xf_pm, wait_pm, wait_us, clks, (unsigned long long)g_perf.gpc[0],
			(unsigned long long)g_perf.gpc[1], (unsigned long long)g_perf.gpc[2],
			(unsigned long)(GX_GetOverflowCount() - g_perf.gpc_ovf0), v);
	}
}
#endif

unsigned long long g_netwait_old_us, g_netwait_new_us;
unsigned long g_netwait_old_wakes, g_netwait_new_wakes;

/* One log per boot: the SD image keeps files across runs, so appending across boots made
 * the log grow and mixed runs. Called at start-up and again by perf_reset(); the first call
 * starts the file. (It used to be the first game's perf_reset() only, which wiped the chain
 * markers of games before it that never started -- a disc that could not be read.) */
static void perf_log_header(void)
{
	int queued = log_restart();   /* the log writer starts the file anew (play_log.c) */
	FILE *f = queued ? perf_log_open() : fopen(WS_DEBUG_DIR "perf.log", "w");
	if (f) {
		char when[32];
		perf_datetime(when, sizeof when);
		fprintf(f, "# run started %s, build %s %s\n", when, __DATE__, __TIME__);
		/* what the build is, for scripts/benchdb.py: the version and the probe gates
		 * (scripts/build.sh presets; what each costs: Docs/testing/PROBE_COST.md) */
		fprintf(f, "# version %s probes trace=%d gpu=%d cpu=%d vsig=%d vsig_every=%d gpusplit=%d gte=%d spu=%d pmc=%d hprof=%d texcheck=%d ach=%d play=%d gate=%d cov=%d gputil=%d\n",
			WIISTATION_VERSION, PERF_PROF_TRACE, PERF_PROF_GPU, PERF_PROF_CPU, PERF_PROF_VSIG,
			PERF_PROF_VSIG_EVERY, PERF_PROF_GPUSPLIT, PERF_PROF_GTE, PERF_PROF_SPU, PERF_PROF_PMC, PERF_PROF_HPROF,
			PERF_PROF_TEXCHECK, PERF_PROF_ACHIEVEMENTS, PERF_PLAY, PERF_PROF_GATE, PERF_PROF_COV, PERF_PROF_GPUTIL);
		if (queued)
			perf_log_close(f);
		else
			fclose(f);
	}
}

void perf_log_begin(void)
{
	static int fresh = PERF_PLAY;   /* the play build appends to play.log instead */
	if (!fresh) {
		perf_log_header();
		fresh = 1;
	}
}

/* Start the file again, header first, where something emptied it after the start-up's perf_log_begin()
 * wrote the header: a lab run's staging (lab_net.c: wii_lab.py empties perf.log) and a chain's start
 * (chainLoad, GamecubeMain.cpp). Without it hardware runs had no version line from 2026-10-25 to
 * 2026-12-13 (benchdb.py could not tell their preset). */
void perf_log_restart(void)
{
	if (!PERF_PLAY)
		perf_log_header();
}

static void vtl_restart(void);
static void dryev_reset(void);
static int ctl_fresh;   /* perf_vblank_tick: the stretch's first ctl: line is due */

static unsigned perf_games;   /* +1 at every perf_reset: which game's ring perf_audio_flush wrote */
void perf_reset(void)
{
	log_sync();   /* the writer reads g_perf (perf_files_flush): done before it is cleared */
	perf_games++;
	/* vramio.log: a line where each game of a chain starts (kind FF) */
	perf_vram_event(0xFF, 0, 0, 1024, 512, 0, 0);
	perf_log_begin();
	perf_mcd_flush();   /* a burst still open (the menu's auto save): its line before this stretch's */
	ctl_fresh = 1;
	memset(&g_perf, 0, sizeof(g_perf));
	g_perf.wall_start_ticks = gettime();
	vtl_restart();   /* the counters it takes differences of just went back to zero */
	dryev_reset();   /* the same for the dry-run probe's vblank ring */
#if PERF_PROF_PMC
	perf_pmc_start();
#endif
#if PERF_PROF_GPUTIL
	perf_gputil_start();
#endif
#if PERF_PROF_HPROF
	hprof_start();
#endif
}

/* Every N presented frames, append one block. 1800 ~= 30 s at 60 fps. */
#define PERF_REPORT_EVERY_FRAMES 1800

static void perf_sample_mem(void)
{
	uint32_t used_kb = gx_mem2_used() >> 10;
	if (used_kb > g_perf.mem2_peak_kb)
		g_perf.mem2_peak_kb = used_kb;
}

/* One-shot snapshot of PSX VRAM at a fixed emulated time. Keyed on the
 * core's vblank count rather than on presents so that two plugins' runs of
 * the same autoboot stop at the same game frame whatever their speed; the
 * two dumps are then diffed offline. All GPU plugins publish their VRAM
 * through the one psxVuw global. */
#define PERF_VRAM_DUMP_VBLANK 6000
extern unsigned short *psxVuw;
extern unsigned autoinput_dump_vbl[];   /* PadWiiSX.c: "dump <vblank>" lines of this game, in order */
extern int autoinput_dump_n, autoinput_dump_next;
/* The XFB the TV shows: an 8-byte header (width, height, big-endian u32) and YUYV.
 * Under Dolphin it holds the copies only with XFB_RAM=1 (XFBToTextureEnable=False). */
static void perf_xfb_write(const char *path)
{
	extern u32 *xfb[3];
	extern unsigned g_xfb_w, g_xfb_h;
	unsigned hdr[2] = { g_xfb_w, g_xfb_h };
	FILE *f;
	if (xfb[2]) {   /* the picture now, the card later (the log writer, play_log.c) */
		DCInvalidateRange(MEM_K1_TO_K0(xfb[2]), g_xfb_w * g_xfb_h * 2);
		if (log_file_put(path, hdr, sizeof hdr, MEM_K1_TO_K0(xfb[2]), g_xfb_w * g_xfb_h * 2))
			return;
	}
	f = fopen(path, "wb");
	if (f) {
		fwrite(hdr, 4, 2, f);
		if (xfb[2]) {   /* FB_FRONT in src/plugins/gpu/soft/drawGX.c */
			/* the GP wrote it behind the data cache: drop any stale lines before reading it cached */
			DCInvalidateRange(MEM_K1_TO_K0(xfb[2]), g_xfb_w * g_xfb_h * 2);
			fwrite(MEM_K1_TO_K0(xfb[2]), 2, g_xfb_w * g_xfb_h, f);
		}
		fclose(f);
	}
}

/* VRAM and the TV picture into WS_DEBUG_DIR vram<tag>.bin and xfb<tag>.bin. OpenGX's newest
 * pixels are still in the EFB, so they are copied into psxVuw first (the chain-end dump does the
 * same). The log line names the file, which is how a run collects dumps whose names depend on
 * the game and the line (dolphin_run.sh, wii_lab.py). */
static void perf_vram_dump(const char *tag)
{
	size_t n = 0;
	char path[48];
	FILE *f;
	screenshot_sync_vram();
	if (!ws_pathf(path, sizeof path, WS_DEBUG_DIR "vram%s.bin", tag))
		f = NULL;
	else if (psxVuw && log_file_put(path, psxVuw, 1024u * 512u * 2u, NULL, 0))
		f = NULL, n = 1024u * 512u * 2u;   /* copied: the log writer writes it (play_log.c) */
	else
		f = fopen(path, "wb");
	if (f) {
		if (psxVuw) n = fwrite(psxVuw, 1, 1024u * 512u * 2u, f);
		fclose(f);
	}
	if (ws_pathf(path, sizeof path, WS_DEBUG_DIR "xfb%s.bin", tag))
		perf_xfb_write(path);
	f = perf_log_open();
	if (f) {
		fprintf(f, "vramdump: frames=%lu vblanks=%lu bytes=%lu file=vram%s.bin\n",
			(unsigned long)g_perf.present_frames, (unsigned long)g_perf.vblanks, (unsigned long)n, tag);
		perf_log_close(f);
	}
}

/* The file tag of the k-th (from 0) "dump" line of this game. The only line of an unchained game
 * is plain vram.bin; a chained game adds _gNN (its place in the chain, as vram_NN.bin), a later
 * line _dNN (its number). */
static const char *perf_dump_tag(int k)
{
	static char tag[16];
	extern int perf_chain_index(void);   /* GamecubeMain.cpp: 0 when not chained */
	int g = perf_chain_index(), len = 0;
	tag[0] = 0;
	if (g)
		len = snprintf(tag, sizeof tag, "_g%02d", g);
	if (k)
		snprintf(tag + len, sizeof tag - len, "_d%02d", k + 1);
	return tag;
}

/* Primitive-stream trace. flags: bit0 semi-transparent, bit1 textured,
 * bit2 quad, bit3 gouraud. cmd 0x02 = fill, 0xF5 = display address change
 * (x0,y0 = new position). Arms on the first untextured semi-transparent
 * polygon at least 200x150 PSX pixels; records the next 96 events and
 * per-present counts for 8 presents. */
#ifndef PERF_PT_ARM_PRESENT
#define PERF_PT_ARM_PRESENT 0      /* 0 = arm only on a large untextured semi-transparent polygon */
#endif
extern unsigned int frame_counter;            /* psxcounters.c: +1 per VBlank */
extern unsigned autoinput_atrace_vbl;         /* PadWiiSX.c: 'atrace <vblank>' line */

/* Audio timeline (aev[] in perf_prof.h). Record fields per kind:
 *   F/R  XA sector queued (R = stream start): a = ring fill before the feed (samples),
 *        b = cycle - cycles_played (mixer lag), c = bit0 output driver busy,
 *        bits1-3 XARepeat, bit4 a gap was open (this sector ends it)
 *   H    MixCD started repeating the last sample (ring empty): a = ns_to, b = XARepeat
 *   G    MixCD started contributing silence: a = ns_to, b = cdClearSamples
 *   S    heartbeat every 16th SPU_async: a = ring fill, b = cycle - cycles_played
 *        (after the tempo pull-back, if any), c = driver busy
 *   D    rate control, every 16th update (src/plugins/dfsound/ratectl.c): a = queued frames at the
 *        driver, b = nudge in ppm, c = bit0 driver (0 sdl, 1 cube), bit1 demand saturated,
 *        bits2+ the integral term + 4096
 * Own file, rewritten whole: like ptrace.log, appending thousands of lines to perf.log
 * risks a broken FAT chain when Dolphin is killed mid-write. */
static void perf_audio_flush(void)
{
	static unsigned done_game = ~0u, done_n;
	unsigned k, n = g_perf.aev_n;   /* the ring only grows: [0, n) stays put while it is written */
	FILE *f;
	if (done_game == perf_games && done_n == n)
		return;   /* nothing new (a full ring stops filling): the file already holds it */
	if (!(f = fopen(WS_DEBUG_DIR "atrace.log", "w"))) return;
	done_game = perf_games;
	done_n = n;
	fprintf(f, "--- audio trace events=%lu flushed_at_present=%lu vblank=%lu ---\n",
		(unsigned long)n, (unsigned long)g_perf.present_frames, (unsigned long)g_perf.vblanks);
	for (k = 0; k < n; k++) {
		if ((k & 127) == 127)
			log_pause();
		fprintf(f, "ae: %c w=%lu c=%lu a=%ld b=%ld f=%u\n", g_perf.aev[k].kind,
			(unsigned long)g_perf.aev[k].wall_us, (unsigned long)g_perf.aev[k].cycle,
			(long)g_perf.aev[k].a, (long)g_perf.aev[k].b, g_perf.aev[k].c);
	}
	fclose(f);
	g_perf.aev_printed = 1;
}
void perf_audio_event(unsigned kind, unsigned cycle, int a, int b, unsigned c)
{
	unsigned k;
	if (!g_perf.aev_on) {
		if (autoinput_atrace_vbl && frame_counter < autoinput_atrace_vbl) return;
		g_perf.aev_on = 1;
	}
	if (g_perf.aev_n >= PERF_AEV_N) return;
	k = g_perf.aev_n++;
	g_perf.aev[k].kind = (uint8_t)kind; g_perf.aev[k].wall_us = (uint32_t)perf_now_us();
	g_perf.aev[k].cycle = cycle; g_perf.aev[k].a = a; g_perf.aev[k].b = b; g_perf.aev[k].c = (uint16_t)c;
}
/* Each counted silence with the clock the smb trace uses (ms of gettime()), so it can be matched
 * with the share's stalls ("silev:" in perf.log) */
static void adrop_note(int host, unsigned ms);   /* the adrop: ring, below */
#define SILEV_MAX 512
static struct { uint32_t end_ms, ms; uint8_t host; } silev[SILEV_MAX];
static unsigned silev_n;
void perf_silence(int host, unsigned ms)
{
	static const unsigned edge[4] = { 50, 100, 250, 1000 };   /* classes: 20-49, 50-99, 100-249, 250-999, 1000+ ms */
	unsigned k = 0;

	if (ms < SILENCE_MIN_MS)
		return;
	adrop_note(host, ms);
	if (host && !g_perf.xa_stream_on)
		return;
	while (k < 4 && ms >= edge[k])
		k++;
	g_perf.silence[host != 0][k]++;
	if (silev_n < SILEV_MAX) {
		silev[silev_n].end_ms = (uint32_t)(ticks_to_microsecs(gettime()) / 1000);
		silev[silev_n].ms = ms;
		silev[silev_n++].host = (uint8_t)(host != 0);
	}
}
/* Small rings of rare episodes, printed and emptied at each report: "adrop:" (audio dropouts) and "cdslow:" (slow
 * CD image reads). At most EVR_N per report are kept with their vblank; lost= counts the rest, max= covers all.
 * Filled from the emulation thread, the SDL audio thread and the AESND interrupt: interrupts off for the store. */
#define EVR_N 16
typedef struct { uint32_t vbl, a, b; } evr_rec_t;
typedef struct { evr_rec_t r[EVR_N]; uint32_t n, lost, max; } evr_t;
static evr_t adrop, cdslow;

static void evr_put(evr_t *e, uint32_t vbl, uint32_t a, uint32_t b, uint32_t mx)
{
	u32 level;
	_CPU_ISR_Disable(level);
	if (e->n < EVR_N) {
		e->r[e->n].vbl = vbl;
		e->r[e->n].a = a;
		e->r[e->n++].b = b;
	} else {
		e->lost++;
	}
	if (mx > e->max)
		e->max = mx;
	_CPU_ISR_Restore(level);
}

/* The ring's episodes since the last report, as "NAME: n= lost= max_ms= min_ms= | vbl:a:b ..." (b as a letter
 * when `letters` is given), then empty. */
static void evr_report(FILE *f, const char *name, evr_t *e, const char *letters)
{
	evr_t c;
	u32 level;
	unsigned k;
	_CPU_ISR_Disable(level);
	c = *e;
	e->n = e->lost = e->max = 0;
	_CPU_ISR_Restore(level);
	fprintf(f, "%s: n=%u lost=%u max_ms=%u min_ms=%u |", name, (unsigned)(c.n + c.lost), (unsigned)c.lost,
		(unsigned)c.max, letters ? SILENCE_MIN_MS : PERF_CDSLOW_MS);
	for (k = 0; k < c.n; k++)
		if (letters)
			fprintf(f, " %u:%u:%c", (unsigned)c.r[k].vbl, (unsigned)c.r[k].a, letters[c.r[k].b & 1]);
		else
			fprintf(f, " %u:%u:%u", (unsigned)c.r[k].vbl, (unsigned)c.r[k].a, (unsigned)c.r[k].b);
	fprintf(f, "\n");
}

/* An audio dropout of `ms` (from SILENCE_MIN_MS) ended. Host (the output driver ran dry: the emulation did not
 * keep up): it began at g_perf.out_dry_vbl (cube.c, sdl.c). Guest (the XA ring ran empty): measured in guest
 * samples, so it began about ms * 60 / 1000 vblanks back. Unlike "silence:", host dropouts count with or
 * without an XA stream. */
static void adrop_note(int host, unsigned ms)
{
	unsigned now = perf_vblank_now(), back = (ms * 3 + 25) / 50;
	evr_put(&adrop, host ? g_perf.out_dry_vbl : (now > back ? now - back : 1), ms, host != 0, ms);
}

void perf_cd_slow(int sector, unsigned us)
{
	evr_put(&cdslow, perf_vblank_now(), (uint32_t)sector, us / 1000, us / 1000);
}

void perf_event(const char *name, unsigned vbl, const char *fmt, ...)
{
	FILE *f = perf_log_open();
	va_list ap;
	if (!f)
		return;
	fprintf(f, "%s: vbl=%u ", name, vbl);
	va_start(ap, fmt);
	vfprintf(f, fmt, ap);
	va_end(ap);
	perf_log_close(f);
}

/* "mcd:" -- a burst of memory card writes: the guest's 128-byte sector writes per card and the card files written
 * (SaveMcd: the HLE BIOS writes the file at once, the menu's auto save at a return to the menu), from vbl= to to=;
 * file1= and file2= name the file each card was written to ("-": none). sio.c's "mcdload:" names the file it was read from.
 * Closed after 60 vblanks without a write (perf_vblank_tick), at the next game start (perf_reset) and at a
 * session's end (play_log.c). The files are counted on the card writer's thread (mcd_writer.c), the rest on the
 * emulation thread: interrupts off for each update. */
static struct mcdb_t { uint32_t sec[2], files, fails, ms, first, last; char name[2][96]; } mcdb;

static void mcd_touch(void)
{
	unsigned v = perf_vblank_now();
	if (!mcdb.sec[0] && !mcdb.sec[1] && !mcdb.files)
		mcdb.first = v;
	mcdb.last = v;
}

void perf_mcd_write(int card)
{
	u32 level;
	_CPU_ISR_Disable(level);
	mcd_touch();
	mcdb.sec[card != 1]++;
	_CPU_ISR_Restore(level);
}

void perf_mcd_file(int card, const char *name, int ok, unsigned ms)
{
	char n[sizeof mcdb.name[0]];
	u32 level;
	snprintf(n, sizeof n, "%s", name);
	_CPU_ISR_Disable(level);
	mcd_touch();
	mcdb.files++;
	mcdb.fails += !ok;
	memcpy(mcdb.name[card != 1], n, sizeof n);
	mcdb.ms += ms;
	_CPU_ISR_Restore(level);
}

void perf_mcd_flush(void)
{
	struct mcdb_t c;
	u32 level;
	_CPU_ISR_Disable(level);
	c = mcdb;
	memset(&mcdb, 0, sizeof mcdb);
	_CPU_ISR_Restore(level);
	if (!c.sec[0] && !c.sec[1] && !c.files)
		return;
	perf_event("mcd", c.first, "to=%u card1=%u card2=%u files=%u fails=%u file_ms=%u file1=%s file2=%s\n", (unsigned)c.last,
		(unsigned)c.sec[0], (unsigned)c.sec[1], (unsigned)c.files, (unsigned)c.fails, (unsigned)c.ms,
		c.name[0][0] ? c.name[0] : "-", c.name[1][0] ? c.name[1] : "-");
}

/* "ctl:" -- the controllers: ports 1 and 2's types (padType: 0 none, 1 GameCube, 2 Wii, 3 USB, 4 multitap, 5 Co-Op),
 * the GameCube pads answering (gc, a bit each), and each seat 1..10 in use (s1, s2 the ports, s3..s10 the multitap
 * slots) as its driver's letter (controller_t identifier: G GameCube, W Wii Remote, N Nunchuk, C Classic, D GamePad,
 * H USB, ...) and number, with "!" when that controller does not answer. perf_vblank_tick calls it every 32 vblanks:
 * a line at a stretch's first call (why=start) and at every change (why=change). */
void perf_ctl_poll(int fresh)
{
	static char last[160];
	char now[160];
	int i, n;

	n = snprintf(now, sizeof now, "ports=%d,%d gc=%x", padType[0], padType[1], (unsigned)gc_connected);
	for (i = 0; i < 10 && n > 0 && n < (int)sizeof now - 12; i++) {
		virtualControllers_t *vc = &virtualControllers[i];
		int num = vc->number, here;
		if (!vc->inUse || !vc->control)
			continue;
		here = vc->control->identifier == 'G' ? (num >= 0 && num < 4 && (gc_connected >> num & 1))
			: (num >= 0 && num < 4 && vc->control->available[num]);
		n += snprintf(now + n, sizeof now - n, " s%d=%c%d%s", i + 1, vc->control->identifier ? vc->control->identifier : '?',
			num + 1, here ? "" : "!");
	}
	if (fresh || strcmp(now, last)) {
		strcpy(last, now);
		perf_event("ctl", perf_vblank_now(), "why=%s %s\n", fresh ? "start" : "change", now);
	}
}

#define GAPEV_MAX 1024
static struct { uint32_t end_ms, ms; } gapev[GAPEV_MAX];
static unsigned gapev_n;
/* dryev: the output driver's dry runs, each matched with the vblanks before it. The vblank ring
 * (dryfr, 64 vblanks, about a second) keeps per vblank its end time and the deltas of the
 * counters that say where the emulation thread's time went; the drivers only stamp a run's
 * start and end (perf_dry_start/end, audio thread or interrupt), and perf_vblank_tick looks a
 * finished run up in the ring: the vblanks that ended from DRYEV_LOOK_MS before the run's start
 * to its end, the one with the most time outside the limiter's wait, and the sum over the
 * window of that time beyond a vblank's period (the audio the queue lost). Printed with "alat:". */
#define DRYFR_N 64
#define DRYEV_MAX 128
#define DRYEV_LOOK_MS 300
typedef struct {
	u64 t;                       /* time base at this vblank */
	u32 vbl, pc;
	u32 wall, limit, sched, jit, post, comp, cthr, gpu, spu, smax;   /* ticks */
	u32 cd, sdr, sdw, sdbg, pres;                                    /* us */
} dryfr_t;
static dryfr_t dryfr[DRYFR_N];
static unsigned dryfr_n;
static struct {
	u64 t;
	u64 lim, sched, jit, post, comp, cthr, gpu, spu, cd, sdr, sdw, sdbg, pres;
} dryfr0;
typedef struct {
	u64 t0, t1;
	u32 vbl0, pk0, pk1;
	volatile u8 open, done;
	/* filled by dryev_match */
	u8 matched;
	u32 n, slow, excess_us, top_vbl, top_pc;
	u32 top_wall, top_limit, top_sched, top_jit, top_post, top_comp, top_cthr, top_gpu, top_spu, top_smax; /* us */
	u32 top_cd, top_sdr, top_sdw, top_sdbg, top_pres;
} dryev_t;
static dryev_t dryev[DRYEV_MAX];
static volatile unsigned dryev_n;     /* written by the audio side only */
static unsigned dryev_lost, dryev_shown;

void perf_dry_start(unsigned peak)
{
	unsigned k = dryev_n;
	if (k >= DRYEV_MAX) { dryev_lost++; return; }
	dryev[k].t0 = gettime();
	dryev[k].vbl0 = frame_counter;
	dryev[k].pk0 = peak;
	dryev[k].matched = 0;
	dryev[k].done = 0;
	dryev[k].open = 1;
}
void perf_dry_end(unsigned peak)
{
	unsigned k = dryev_n;
	if (k >= DRYEV_MAX || !dryev[k].open) return;
	dryev[k].t1 = gettime();
	dryev[k].pk1 = peak;
	dryev[k].open = 0;
	dryev[k].done = 1;
	__asm__ __volatile__("" ::: "memory");
	dryev_n = k + 1;
}

static void dryfr_tick(void)
{
	extern unsigned long long lightrec_jit_ticks, lightrec_jitq_stall_ticks, lightrec_jitq_thread_ticks;
	u64 now = gettime();
	u64 v[13];
	unsigned i, j;
	v[0] = g_perf.limit_ticks; v[1] = g_perf.slice_sched_ticks; v[2] = g_perf.slice_jit_ticks;
	v[3] = g_perf.slice_post_ticks; v[4] = lightrec_jit_ticks + lightrec_jitq_stall_ticks;
	v[5] = lightrec_jitq_thread_ticks; v[6] = g_perf.hw_gpu_ticks; v[7] = g_perf.spu_ticks;
	v[8] = g_perf.io_total_us; v[9] = g_perf.sd_rd_us; v[10] = g_perf.sd_wr_us; v[11] = g_perf.sd_rd_bg_us;
	v[12] = g_perf.present_us;
	if (dryfr0.t) {
		dryfr_t *f = &dryfr[dryfr_n++ % DRYFR_N];
		f->t = now; f->vbl = frame_counter; f->pc = psxRegs.pc;
		f->wall = (u32)(now - dryfr0.t);
		f->limit = (u32)(v[0] - dryfr0.lim); f->sched = (u32)(v[1] - dryfr0.sched);
		f->jit = (u32)(v[2] - dryfr0.jit); f->post = (u32)(v[3] - dryfr0.post);
		f->comp = (u32)(v[4] - dryfr0.comp); f->cthr = (u32)(v[5] - dryfr0.cthr);
		f->gpu = (u32)(v[6] - dryfr0.gpu); f->spu = (u32)(v[7] - dryfr0.spu);
		f->cd = (u32)(v[8] - dryfr0.cd); f->sdr = (u32)(v[9] - dryfr0.sdr);
		f->sdw = (u32)(v[10] - dryfr0.sdw); f->sdbg = (u32)(v[11] - dryfr0.sdbg);
		f->pres = (u32)(v[12] - dryfr0.pres);
		f->smax = g_perf.slice_max_ticks;
	}
	g_perf.slice_max_ticks = 0;
	dryfr0.t = now; dryfr0.lim = v[0]; dryfr0.sched = v[1]; dryfr0.jit = v[2]; dryfr0.post = v[3];
	dryfr0.comp = v[4]; dryfr0.cthr = v[5]; dryfr0.gpu = v[6]; dryfr0.spu = v[7]; dryfr0.cd = v[8];
	dryfr0.sdr = v[9]; dryfr0.sdw = v[10]; dryfr0.sdbg = v[11]; dryfr0.pres = v[12];

	/* match finished runs whose window is still in the ring */
	for (i = 0; i < dryev_n; i++) {
		dryev_t *e = &dryev[i];
		u64 from;
		u32 period = (u32)(TB_TIMER_CLOCK * 1000000ULL / 59940ULL);   /* ticks of one NTSC vblank (TB_TIMER_CLOCK: ticks a ms) */
		u64 best = 0, excess = 0;
		u64 until;
		if (!e->done || e->matched) continue;
		/* the vblank the run ended in ends after the feed that ended it: wait for it */
		until = e->t1 + (u64)TB_TIMER_CLOCK * 40;
		if (now < until) continue;
		e->matched = 1;
		from = e->t0 - (u64)TB_TIMER_CLOCK * DRYEV_LOOK_MS;
		e->n = 0; e->slow = 0;
		for (j = 0; j < DRYFR_N && j < dryfr_n; j++) {
			dryfr_t *f = &dryfr[(dryfr_n - 1 - j) % DRYFR_N];
			u32 work;
			if (f->t > until) continue;
			if (f->t < from) break;
			e->n++;
			work = f->wall > f->limit ? f->wall - f->limit : 0;
			if (work > period) { e->slow++; excess += work - period; }
			if (work >= best) {
				best = work;
				e->top_vbl = f->vbl; e->top_pc = f->pc;
				e->top_wall = ticks_to_microsecs(f->wall); e->top_limit = ticks_to_microsecs(f->limit);
				e->top_sched = ticks_to_microsecs(f->sched); e->top_jit = ticks_to_microsecs(f->jit);
				e->top_post = ticks_to_microsecs(f->post); e->top_comp = ticks_to_microsecs(f->comp);
				e->top_cthr = ticks_to_microsecs(f->cthr); e->top_gpu = ticks_to_microsecs(f->gpu);
				e->top_spu = ticks_to_microsecs(f->spu); e->top_smax = ticks_to_microsecs(f->smax);
				e->top_cd = f->cd; e->top_sdr = f->sdr; e->top_sdw = f->sdw; e->top_sdbg = f->sdbg; e->top_pres = f->pres;
			}
		}
		e->excess_us = ticks_to_microsecs(excess);
	}
}

/* one line per dry run since the last report, at most DRYEV_MAX a game */
static void dryev_print(FILE *f)
{
	unsigned i, n = dryev_n;
	for (i = dryev_shown; i < n; i++) {
		dryev_t *e = &dryev[i];
		if (!e->matched) continue;
		fprintf(f, "dryev: vbl=%u at=%lums dur=%lums pk=%u/%u win=%u slow=%u excess=%lums | top vbl=%u pc=%08x wall=%lu lim=%lu "
			"sched=%lu jit=%lu post=%lu comp=%lu cthr=%lu gpu=%lu spu=%lu smax=%lu cd=%lu sdr=%lu sdw=%lu sdbg=%lu pres=%lu\n",
			(unsigned)e->vbl0, (unsigned long)(ticks_to_microsecs(e->t0) / 1000) % 10000000UL,
			(unsigned long)(ticks_to_microsecs(e->t1 - e->t0) / 1000), (unsigned)e->pk0, (unsigned)e->pk1,
			(unsigned)e->n, (unsigned)e->slow, (unsigned long)e->excess_us / 1000,
			(unsigned)e->top_vbl, (unsigned)e->top_pc, (unsigned long)e->top_wall / 1000, (unsigned long)e->top_limit / 1000,
			(unsigned long)e->top_sched / 1000, (unsigned long)e->top_jit / 1000, (unsigned long)e->top_post / 1000,
			(unsigned long)e->top_comp / 1000, (unsigned long)e->top_cthr / 1000, (unsigned long)e->top_gpu / 1000,
			(unsigned long)e->top_spu / 1000, (unsigned long)e->top_smax / 1000, (unsigned long)e->top_cd / 1000,
			(unsigned long)e->top_sdr / 1000, (unsigned long)e->top_sdw / 1000, (unsigned long)e->top_sdbg / 1000,
			(unsigned long)e->top_pres / 1000);
	}
	if (n < DRYEV_MAX && dryev[n].open)   /* still dry at this report: at a game's end, the end-of-game work (not heard) */
		fprintf(f, "dryev: open vbl=%u for=%lums pk=%u\n", (unsigned)dryev[n].vbl0,
			(unsigned long)(ticks_to_microsecs(gettime() - dryev[n].t0) / 1000), (unsigned)dryev[n].pk0);
	if (dryev_lost)
		fprintf(f, "dryev: lost=%u (cap %u)\n", dryev_lost, DRYEV_MAX);
	dryev_shown = n;
}
/* a new game: the ring and the runs start afresh (called with the audio driver closed) */
static void dryev_reset(void)
{
	unsigned i;
	for (i = 0; i < DRYEV_MAX; i++)
		dryev[i].open = dryev[i].done = 0;   /* a run left open by the last game is not this game's */
	dryev_n = 0; dryev_shown = 0; dryev_lost = 0;
	dryfr_n = 0; dryfr0.t = 0;
}

void perf_feedgap(unsigned ms)
{
	if (gapev_n < GAPEV_MAX) {
		gapev[gapev_n].end_ms = (uint32_t)(ticks_to_microsecs(gettime()) / 1000);
		gapev[gapev_n++].ms = ms;
	}
}
extern unsigned autoinput_trace_vbl[8];       /* PadWiiSX.c: 'trace <vblank>' lines */
extern int autoinput_trace_n;
extern int autoinput_tbox[4], autoinput_tbox_on;   /* PadWiiSX.c: 'tracebox x0 y0 x1 y1' */
static int trace_sched_next = 0;
#if PERF_PROF_TRACE
static void perf_trace_flush(void);
void perf_prim_trace(unsigned cmd, unsigned flags, unsigned abr, unsigned color, int x0, int y0, int x1, int y1)
{
	unsigned idx;
	int sched = 0;
	if (trace_sched_next < autoinput_trace_n && frame_counter >= autoinput_trace_vbl[trace_sched_next]) {
		trace_sched_next++; sched = 1;
	}
	int trigger = (!autoinput_trace_n && (flags & 3) == 1 && cmd >= 0x20 && cmd < 0x80 && (x1 - x0) >= 200 && (y1 - y0) >= 150) ||
	              (PERF_PT_ARM_PRESENT && !g_perf.pt_armed && g_perf.present_frames >= PERF_PT_ARM_PRESENT);
	/* tracebox: a primitive outside the rectangle is not recorded (synthetic entries >= 0xC0 are) */
	if (autoinput_tbox_on && !sched && (cmd < 0xC0 || cmd == 0xC9) &&
	    (x1 < autoinput_tbox[0] || x0 > autoinput_tbox[2] || y1 < autoinput_tbox[1] || y0 > autoinput_tbox[3]))
		return;
	if (sched) {
		/* scheduled capture: start a fresh episode now, whatever the primitive */
		if (g_perf.pt_armed && !g_perf.pt_printed) perf_trace_flush();
		g_perf.pt_n = 0;
		memset(g_perf.pt_prims, 0, sizeof(g_perf.pt_prims));
		memset(g_perf.pt_semi, 0, sizeof(g_perf.pt_semi));
		memset(g_perf.pt_fills, 0, sizeof(g_perf.pt_fills));
		g_perf.pt_armed = 0; g_perf.pt_printed = 0; trigger = 1;
	}
	if (!g_perf.pt_armed) {
		if (!trigger) return;
	} else if (g_perf.present_frames - g_perf.pt_start_present >= 16) {
		/* episode complete: keep it until the next overlay starts a new one, so
		 * the report always shows the most recent episode (e.g. the pause
		 * screen, not the boot fade) */
		if (!trigger) return;
		if (!g_perf.pt_printed) perf_trace_flush();
		g_perf.pt_printed = 0;
		g_perf.pt_n = 0;
		memset(g_perf.pt_prims, 0, sizeof(g_perf.pt_prims));
		memset(g_perf.pt_semi, 0, sizeof(g_perf.pt_semi));
		memset(g_perf.pt_fills, 0, sizeof(g_perf.pt_fills));
		g_perf.pt_armed = 0;
	}
	if (!g_perf.pt_armed) { g_perf.pt_armed = 1; g_perf.pt_start_present = g_perf.present_frames; g_perf.pt_start_vblank = g_perf.vblanks; }
	idx = g_perf.present_frames - g_perf.pt_start_present;
	if (idx < 16) {
		if (cmd == 0x02) g_perf.pt_fills[idx]++;
		else if (cmd != 0xF5 && cmd < 0xE0) { g_perf.pt_prims[idx]++; if (flags & 1) g_perf.pt_semi[idx]++; }
	}
	/* keep the ring for what matters: once a quarter full, small opaque
	 * polygons are counted but no longer stored */
	if (!autoinput_tbox_on && g_perf.pt_n >= 650 && cmd >= 0x20 && cmd < 0x80 && !(flags & 1) && (x1 - x0) * (y1 - y0) < 60000) return;
	/* a scene that draws hundreds of SMALL SEMI-TRANSPARENT primitives per present
	 * (Crash 3's title glow: 479 of them) fills the ring in five presents, so the
	 * whole-screen primitive at the end of each present never reaches the log.
	 * Past half full, keep only the big ones, whatever their blend. */
	if (!autoinput_tbox_on && g_perf.pt_n >= 1300 && cmd >= 0x20 && cmd < 0x80 && (x1 - x0) * (y1 - y0) < 60000) return;
	if (g_perf.pt_n < 2600) {
		unsigned k = g_perf.pt_n++;
		g_perf.pt[k].present = (uint16_t)idx; g_perf.pt[k].cmd = (uint8_t)cmd; g_perf.pt[k].flags = (uint8_t)flags;
		g_perf.pt[k].abr = (uint8_t)abr; g_perf.pt[k].color = color & 0xffffff;
		g_perf.pt[k].x0 = (int16_t)x0; g_perf.pt[k].y0 = (int16_t)y0; g_perf.pt[k].x1 = (int16_t)x1; g_perf.pt[k].y1 = (int16_t)y1;
	}
}

#endif /* PERF_PROF_TRACE */

/* Not part of the trace group: this records scripted input events for the report, and costs
 * one bounded array write per press. */
void perf_autoinput_event(unsigned vblank, unsigned mask)
{
	if (g_perf.ai_n < 16) {
		g_perf.ai_ev[g_perf.ai_n].vbl = vblank; g_perf.ai_ev[g_perf.ai_n].mask = (uint16_t)mask;
		g_perf.ai_ev[g_perf.ai_n].present = g_perf.present_frames; g_perf.ai_n++;
	}
}

#if PERF_PROF_TRACE

/* Write the current trace episode to perf.log (also printed by perf_report). */
static void perf_trace_lines(FILE *f)
{
	unsigned k;
	fprintf(f, "ptrace: armed_at_present=%lu vblank=%lu prims/semi/fills per present:", (unsigned long)g_perf.pt_start_present, (unsigned long)g_perf.pt_start_vblank);
	for (k = 0; k < 16; k++) fprintf(f, " %u/%u/%u", g_perf.pt_prims[k], g_perf.pt_semi[k], g_perf.pt_fills[k]);
	fprintf(f, "\n");
	for (k = 0; k < g_perf.pt_n; k++)
		fprintf(f, "pt: +%u cmd=%02x %s%s%s%s abr=%u col=%06lx (%d,%d)-(%d,%d)\n",
			g_perf.pt[k].present, g_perf.pt[k].cmd,
			(g_perf.pt[k].flags & 1) ? "S" : "-", (g_perf.pt[k].flags & 2) ? "T" : "-",
			(g_perf.pt[k].flags & 4) ? "Q" : "-", (g_perf.pt[k].flags & 8) ? "G" : "-",
			g_perf.pt[k].abr, (unsigned long)g_perf.pt[k].color,
			g_perf.pt[k].x0, g_perf.pt[k].y0, g_perf.pt[k].x1, g_perf.pt[k].y1);
}
static void perf_trace_flush(void)
{
	/* own file, rewritten per episode: a 2600-line flush appended to perf.log
	 * left a broken FAT chain when Dolphin was killed mid-write */
	FILE *f = fopen(WS_DEBUG_DIR "ptrace.log", "w");
	if (!f) return;
	fprintf(f, "--- trace episode (flushed at present %lu) ---\n", (unsigned long)g_perf.present_frames);
	perf_trace_lines(f);
	fclose(f);
	g_perf.pt_printed = 1;
}
#endif /* PERF_PROF_TRACE */

/* VRAM transfers, whole run (sd:/wiistation/vramio.log). One line per distinct event: a CPU
 * read of VRAM (C0), an image load (A0), a VRAM-to-VRAM move (80) or a readback outcome
 * (C1), with the rect, two values the caller chooses and, when the same event repeats,
 * a count and the last vblank. Only transfers of 32x32 or more are kept: that is where a
 * game moves pictures (a pause screen's frozen frame, a fade's last frame), and it keeps
 * the file to a few dozen lines instead of the primitive trace's thousands.
 *
 * A repeat folds into the same event among the last VIO_WINDOW lines, not only the last
 * one: a game cycles several transfers a frame (two buffers, a few texture strips), and
 * folding only neighbours filled 2048 lines in four minutes of Ape Escape. The search stops
 * at a game start (FF), so each game of a chain keeps its own lines. Past VIO_MAX lines new
 * events are counted, not kept ("lines dropped" in the header). */
#define VIO_MAX    4096
#define VIO_WINDOW 64
static struct { uint32_t vbl, last, n; uint16_t kind, x, y, w, h; int32_t a, b; } vio[VIO_MAX];
static unsigned vio_n, vio_count[4], vio_dropped;

/* the 16 most frequent PCs at vblank time (space-saving: a new PC replaces the rarest) */
static struct { uint32_t pc, n; } pcs[16];
static unsigned crumb_pc;   /* the last vblank's guest PC, for the breadcrumb */

void perf_pc_sample(unsigned pc)
{
	int i, low = 0;
	crumb_pc = pc;
	for (i = 0; i < 16; i++) {
		if (pcs[i].n && pcs[i].pc == pc) { pcs[i].n++; return; }
		if (pcs[i].n < pcs[low].n) low = i;
	}
	pcs[low].pc = pc;
	pcs[low].n++;
}

void perf_vram_event(unsigned kind, int x, int y, int w, int h, int a, int b)
{
	unsigned k = kind == 0xC0 ? 0 : kind == 0xA0 ? 1 : kind == 0x80 ? 2 : 3, i;
	if (kind != 0xFF) vio_count[k]++;
	if (w * h < 32 * 32 && kind < 0xF0) return;   /* F1, F5: w,h is the draw offset */
	for (i = kind == 0xFF ? 0 : vio_n; i > 0 && vio_n - i < VIO_WINDOW; i--) {   /* a game start never folds */
		if (vio[i - 1].kind == 0xFF) break;
		if (vio[i - 1].kind == kind && vio[i - 1].x == x && vio[i - 1].y == y &&
		    vio[i - 1].w == w && vio[i - 1].h == h && vio[i - 1].a == a && vio[i - 1].b == b) {
			vio[i - 1].n++; vio[i - 1].last = frame_counter;
			return;
		}
	}
	if (vio_n >= VIO_MAX) { vio_dropped++; return; }
	vio[vio_n].vbl = vio[vio_n].last = frame_counter; vio[vio_n].n = 1;
	vio[vio_n].kind = (uint16_t)kind;
	vio[vio_n].x = (uint16_t)x; vio[vio_n].y = (uint16_t)y; vio[vio_n].w = (uint16_t)w; vio[vio_n].h = (uint16_t)h;
	vio[vio_n].a = a; vio[vio_n].b = b;
	vio_n++;
}

/* The console text of the run (SysPrintf: the PS1 program's BIOS printf/puts/putchar under
 * the HLE BIOS, and WiiStation's own messages), for sd:/wiistation/tty.log. SysPrintf printed
 * only in USB Gecko builds, so a test program's results (AmiDog's psxtest_gte prints every
 * error it finds) were lost. */
static char tty_buf[64 * 1024];
static unsigned tty_n;

void perf_tty(const char *s)
{
	while (*s && tty_n < sizeof(tty_buf) - 1)
		tty_buf[tty_n++] = *s++;
}

static void perf_tty_flush(void)
{
	FILE *f;
	if (!tty_n) return;
	f = fopen(WS_DEBUG_DIR "tty.log", "w");
	if (!f) return;
	fwrite(tty_buf, 1, tty_n, f);
	fclose(f);
}

static void perf_vram_flush(void)
{
	unsigned k;
	FILE *f;
	if (!vio_n) return;
	f = fopen(WS_DEBUG_DIR "vramio.log", "w");
	if (!f) return;
	fprintf(f, "# vblank[-last] xN kind x,y wxh a b   (C0 CPU read; A0 image load; 80 move: a,b = source;"
		" C1 EFB sync of a read (src/plugins/gpu/gles/efbSync.inc): a = tiles GX drew, b = tiles no snapshot could fill;"
		" C2: a = %% of the rect written, b = 1 if the live EFB was copied for it;"
		" C4 present: a = frames kept (snapshots on), b = a read has missed;"
		" F1 vblank (OpenGX, non-interlaced): x,y display, wxh = draw offset, a = iDrawnSomething,"
		" b = 1 full-screen upload + 2 present pending + 4 presented + 8 drawing the displayed buffer;"
		" F5 GP1 05 display move: x,y new display, wxh = draw offset, a = iDrawnSomething, b = 1 presented;"
		" FF: a game starts)\n");
	{
		char when[32];
		perf_datetime(when, sizeof when);
		fprintf(f, "# written %s\n", when);
	}
	fprintf(f, "# counts all sizes: c0=%u a0=%u 80=%u c1=%u, lines dropped=%u\n",
		vio_count[0], vio_count[1], vio_count[2], vio_count[3], vio_dropped);
	for (k = 0; k < vio_n; k++) {
		if ((k & 127) == 127)
			log_pause();
		if (vio[k].n > 1)
			fprintf(f, "%lu-%lu x%lu ", (unsigned long)vio[k].vbl, (unsigned long)vio[k].last, (unsigned long)vio[k].n);
		else
			fprintf(f, "%lu ", (unsigned long)vio[k].vbl);
		fprintf(f, "%02X %u,%u %ux%u %ld %ld\n", vio[k].kind, vio[k].x, vio[k].y, vio[k].w, vio[k].h,
			(long)vio[k].a, (long)vio[k].b);
	}
	fclose(f);
}

/* The pad timeline. One line per change, with the driver's output beside what the game
 * reads, so a sweep sent in through Dolphin can be checked end to end: the stick should
 * cover 0..255, sit at 128 when Dolphin sends its centre, and never step backwards.
 * Own file, rewritten whole, like ptrace.log and atrace.log. */
static void perf_pad_flush(void)
{
	unsigned k;
	FILE *f;
	if (!g_perf.pev_n) return;
	f = fopen(WS_DEBUG_DIR "padtrace.csv", "w");
	if (!f) return;
	fprintf(f, "vbl,pad,type,drv_btns,drv_lx,drv_ly,drv_rx,drv_ry,out_btns,out_lx,out_ly,out_rx,out_ry\n");
	for (k = 0; k < g_perf.pev_n; k++) {
		if ((k & 127) == 127)
			log_pause();
		fprintf(f, "%lu,%u,%c,%04x,%u,%u,%u,%u,%04x,%u,%u,%u,%u\n",
			(unsigned long)g_perf.pev[k].vbl, g_perf.pev[k].pad,
			g_perf.pev[k].type ? g_perf.pev[k].type : '-',
			g_perf.pev[k].drv_btns, g_perf.pev[k].drv_lx, g_perf.pev[k].drv_ly,
			g_perf.pev[k].drv_rx, g_perf.pev[k].drv_ry,
			g_perf.pev[k].out_btns, g_perf.pev[k].out_lx, g_perf.pev[k].out_ly,
			g_perf.pev[k].out_rx, g_perf.pev[k].out_ry);
	}
	fclose(f);
}

#if !PERF_PLAY
/* The files perf_report rewrites whole, on the log writer's thread (play_log.c; before the
 * writer runs, on the caller's). The rings only grow while a game runs, and perf_reset waits
 * for this (log_sync) before it clears them. */
void perf_files_flush(void)
{
	if (g_perf.aev_n)
		perf_audio_flush();
	perf_pad_flush();
	perf_vram_flush();
	perf_tty_flush();
}
#endif

void perf_pad_event(unsigned pad, unsigned type, unsigned drv_btns, unsigned drv_l,
                    unsigned drv_r, unsigned out_btns, unsigned out_l, unsigned out_r)
{
	/* Last record per port, so a held stick does not fill the ring. */
	static uint32_t last[2][3];
	uint32_t a = (drv_btns << 16) | (out_btns & 0xFFFF);
	uint32_t b = (drv_l << 16) | (drv_r & 0xFFFF);
	uint32_t c = (out_l << 16) | (out_r & 0xFFFF);
	unsigned slot = pad < 2 ? pad : 1;
	unsigned k;

	if (last[slot][0] == a && last[slot][1] == b && last[slot][2] == c) return;
	last[slot][0] = a; last[slot][1] = b; last[slot][2] = c;

	if (g_perf.pev_n >= PERF_PEV_N) return;
	k = g_perf.pev_n++;
	g_perf.pev[k].vbl = (uint32_t)g_perf.vblanks;
	g_perf.pev[k].pad = (uint8_t)pad;
	g_perf.pev[k].type = (uint8_t)type;
	g_perf.pev[k].drv_btns = (uint16_t)drv_btns;
	g_perf.pev[k].out_btns = (uint16_t)out_btns;
	g_perf.pev[k].drv_lx = (uint8_t)(drv_l >> 8); g_perf.pev[k].drv_ly = (uint8_t)drv_l;
	g_perf.pev[k].drv_rx = (uint8_t)(drv_r >> 8); g_perf.pev[k].drv_ry = (uint8_t)drv_r;
	g_perf.pev[k].out_lx = (uint8_t)(out_l >> 8); g_perf.pev[k].out_ly = (uint8_t)out_l;
	g_perf.pev[k].out_rx = (uint8_t)(out_r >> 8); g_perf.pev[k].out_ry = (uint8_t)out_r;
}

/* Every emulated vblank (psxcounters.c): the scheduled dump. Not at a present: a game that
 * stops presenting while it loads (FF7 after vblank 688) never reached a dump set there. */
/* Per-vblank timeline: for every emulated vblank, the wall time since the last one and how
 * much of it the core (cpu_ticks), the GPU registers (hw_gpu_ticks), the frame limiter's wait
 * (limit_ticks) and the SPU took, plus the frames presented. A slowdown a person sees shows
 * as a run of vblanks with a long wall and no limiter wait; the totals once a minute hide it.
 * Units of 512 time-base ticks (8.4 us on the Wii), saturating at 0xffff: a shift, no divide.
 * The ring comes from the MEM2 heap (12 bytes a vblank, 65536 vblanks = 18 emulated minutes)
 * and each chained game writes it to sd:/wiistation/vtl_NN.bin at its end (perf_vtl_flush);
 * scripts/vtl_view.py reads it. */
#define VTL_MAX 65536
#define VTL_SHIFT 9
typedef struct { unsigned short wall, cpu, gpu, limit, spu, pres, jit; } vtl_t;   /* jit: Lightrec compiling */
static vtl_t *vtl;
static unsigned vtl_n;

unsigned perf_vblank_now(void)
{
#if PERF_PLAY
	return play_vbl + 1;   /* the session's vtl file: one record a vblank, streamed (play_log.c) */
#else
	return vtl_n + 1;
#endif
}
static unsigned drop_first_vbl;   /* M1: vblank records taken at the first audio drop of this game (perf_drop_note) */
static int drop_seen;

/* An output driver found its ring full and dropped frames. A drop depends on the host (how fast the consumer ran), so a first
 * drop inside the record explains a DIFFER: perf.log "audio: ... first drop" names its vblank. */
void perf_drop_note(void)
{
	if (!drop_seen) {
		drop_seen = 1;
		drop_first_vbl = vtl_n;
	}
}
static uint64_t vtl_t0, vtl_cpu0, vtl_gpu0, vtl_lim0, vtl_spu0, vtl_jit0;
extern unsigned long long lightrec_jit_ticks;   /* deps/lightrec/lightrec.c */
static uint32_t vtl_pres0;

static inline unsigned short vtl_u16(uint64_t ticks)
{
	ticks >>= VTL_SHIFT;
	return ticks > 0xffff ? 0xffff : (unsigned short)ticks;
}

/* The guest's signature per vblank, beside the timeline: hashes of the RAM (every 8th word, and
 * since VSG6 every word: vsig_hash.h; read through the locked cache, lc_stream), the cycle count
 * and the PC. Two runs that should be the same
 * show where the guest first differs: scripts/vsig_cmp.py, vsig_NN.bin per chained game.
 * VSG2 adds what goes into the guest from the host, to tell which parted first: a hash of
 * every CD sector the game read (cdriso.c ISOreadTrack) and their count, and Lightrec's
 * blocks compiled and code-buffer cleans (a full buffer frees the old blocks). VSG7 (non-gate builds) records its vblank:
 * preset light takes one every 60th (PERF_PROF_VSIG_EVERY, perf_prof.h), the tools compare the vblanks both runs have. */
typedef struct { u32 ram, cycle, pc, cd, cdn, jitb, cleans;
#if PERF_PROF_GATE
	u32 ramf, vram, spu, out;   /* gate record (PERF_PROF_GATE): full RAM, full VRAM, SPU mixer, resampled output */
	u32 drv, frm;               /* VSG5: what the output driver stored (g_perf.drv_hash); presents issued so far (frm_n) */
#else
	u32 ramw;                   /* VSG6: every RAM word (vsig_hash.h), so a change in any word shows at its vblank */
	u32 vbl;                    /* VSG7: the vblank of this record (vtl_n, 1-based); every PERF_PROF_VSIG_EVERY-th is taken */
#endif
} vsig_t;
#if PERF_PROF_GATE && PERF_PROF_VSIG_EVERY != 1
#error "the gate record (VSG5) is per vblank: PERF_PROF_VSIG_EVERY must be 1"
#endif
static vsig_t *vsig;
static u32 vsig_n;   /* records taken in this game (vtl_n / PERF_PROF_VSIG_EVERY) */
u32 vsig_cd, vsig_cdn;
/* Every CD sector the game got, in order (cdriso.c ISOreadTrack), beside vsig: when two games' cd hashes part, this
 * says which sector and how (another sector's bytes, zeros, a stale block). cds_NN.bin, "CDS1": u32 magic 0x43445331,
 * u32 n, then n records of 3 u32: sector, FNV-1a of its 2352 bytes, vblank (vtl_n: vsig's 1-based vblank). scripts/cds_cmp.py. */
#define CDS_MAX 16384
typedef struct { u32 sector, hash, vbl; } cds_t;
static cds_t *cds;
static u32 cds_n;
extern unsigned int lightrec_jit_blocks, lightrec_code_cleans;   /* deps/lightrec */
static unsigned int vsig_jit0, vsig_cleans0;   /* their values when this game began (perf_mem_closed) */

#if PERF_PROF_GATE
/* The presented-frame record (gate and cov builds). Dolphin copies the EFB to the XFB lazily and the VI
 * flips its buffers at retrace, so the picture at "a vblank" depends on host timing (live4: the per-vblank
 * XFB hash was never the same twice). What the guest does is a sequence of presents instead: each is made
 * synchronous in these builds (src/plugins/gpu/soft/drawGX.c: the present waits for its copy-done callback), then the
 * finished XFB is hashed here, in the calling (emulation) thread, never in an interrupt. The presents of
 * one chained game go to frm_NN.bin beside vsig_NN.bin; the per-vblank record's `frm` says how many had
 * been issued by that vblank.
 *
 * FORMAT (everything big-endian, as the Wii writes it; scripts read with ">I"):
 *   vsig_NN.bin  "VSG5": u32 magic 0x56534735, u32 n (vblank records), then n records of 13 u32:
 *                ram cycle pc cd cdn jitb cleans ramf vram spu out drv frm
 *                ram/ramf: every 8th / every word of the 2 MiB RAM; cycle, pc: PSX; cd, cdn: CD sector hash and
 *                count; jitb, cleans: Lightrec blocks compiled and code-buffer cleans in this game; vram: all
 *                of VRAM; spu: SPU mixer output hash; out: resampled (48 kHz) output hash; drv: running FNV-1a
 *                (byte-wise, offset basis 0 at the game's start) over the bytes sdl_feed/cube_feed stored in
 *                their output ring (dropped frames are not hashed); frm: presents issued before this record.
 *                (No xfb column: VSG4's per-vblank picture hash is gone.)
 *   frm_NN.bin   "FRM2": u32 magic 0x46524d32, u32 n (presents stored), u32 issued (presents issued in the
 *                game, can exceed n when FRM_MAX was reached), then n records of 5 u32:
 *                seq  0-based number of the present in this game (frames recorded before the game's first
 *                     vblank record, e.g. the mode-change frames, are in it too)
 *                vbl  the vblank record count when it was issued (vtl_n: the present follows its vblank's record)
 *                hash FNV-1a, offset basis 2166136261, over g_xfb_w, g_xfb_h and then the XFB as u32 words
 *                     (YUYV, g_xfb_w*g_xfb_h/2 words); 0xBAD0F00D if its copy never completed (3 s timeout)
 *                cfg  FNV-1a over the display configuration in force for that frame: the fields of the menu
 *                     mode (vmode), mgvmode and the TV mode (*g_tv_mode), g_xfb_w/h, the copy taps
 *                     (videoCopyTaps) with deflickerFilter, and the encoder's gamma and trap-filter shadows
 *                     (vi_gamma_state, vi_trap_state in vi_encoder.c): the state the guest asked for, not
 *                     the VI registers, which the retrace applies at its own time
 *                kind 0 OpenGX copy (gx_vout_render), 1 soft-plugin copy (gc_vout_render), 2 mode-change frame
 *                     (gx_vout_mode_changed: the black frame shown to the new mode), 3 audio feed timeout marker
 *                     (perf_feed_stall: not a frame; hash 0xBAD0F00D; the output ring stayed full for 3 s)
 * At most FRM_MAX presents are stored per game; `frm` and the header's `issued` keep counting. */
#define FRM_MAX 65536
typedef struct { u32 seq, vbl, hash, cfg, kind; } frm_t;
static frm_t *frm_buf;
static u32 frm_n;            /* presents issued in this game (also past FRM_MAX) */
static u32 frm_timeouts;

extern int vi_gamma_state, vi_trap_state;   /* vi_encoder.c: the last VIDEO_SetGamma / SetTrapFilter (-1: never) */

static u32 frm_fnv(u32 h, u32 v)
{
	return (h ^ v) * 16777619u;
}

static u32 frm_mode_hash(u32 h, const GXRModeObj *m)
{
	int i;
	if (!m)
		return frm_fnv(h, 0xfffffffeu);
	h = frm_fnv(h, m->viTVMode);
	h = frm_fnv(h, m->fbWidth);
	h = frm_fnv(h, m->efbHeight);
	h = frm_fnv(h, m->xfbHeight);
	h = frm_fnv(h, m->viXOrigin);
	h = frm_fnv(h, m->viYOrigin);
	h = frm_fnv(h, m->viWidth);
	h = frm_fnv(h, m->viHeight);
	h = frm_fnv(h, m->xfbMode);
	h = frm_fnv(h, m->field_rendering);
	h = frm_fnv(h, m->aa);
	for (i = 0; i < 24; i++)
		h = frm_fnv(h, ((const u8 *)m->sample_pattern)[i]);
	for (i = 0; i < 7; i++)
		h = frm_fnv(h, m->vfilter[i]);
	return h;
}

static u32 frm_cfg_hash(void)
{
	extern GXRModeObj *vmode, *g_tv_mode;
	extern GXRModeObj mgvmode;
	extern unsigned g_xfb_w, g_xfb_h;
	extern char deflickerFilter;
	extern u8 *videoCopyTaps(u8 *modeTaps);
	GXRModeObj *m = gx_tv_mode();
	u32 h = 2166136261u;
	int i;
	h = frm_mode_hash(h, vmode);
	h = frm_mode_hash(h, &mgvmode);
	h = frm_mode_hash(h, g_tv_mode);
	h = frm_fnv(h, g_xfb_w);
	h = frm_fnv(h, g_xfb_h);
	h = frm_fnv(h, (u32)deflickerFilter);
	if (m) {
		const u8 *t = videoCopyTaps(m->vfilter);
		for (i = 0; i < 7; i++)
			h = frm_fnv(h, t[i]);
	}
	h = frm_fnv(h, (u32)vi_gamma_state);
	h = frm_fnv(h, (u32)vi_trap_state);
	h = frm_fnv(h, (u32)VIDEO_GetCurrentTvMode());   /* the TV format libogc applied (VIDEO_Configure sets it synchronously) */
	return h;
}

/* Wait for a present's copy-done callback to clear *busy (the callback runs in an interrupt; this
 * thread only yields). 0 after ~3 s: logged, the present is then recorded as not completed. */
int perf_frame_wait(volatile int *busy)
{
	u64 t0 = gettime();
	while (*busy) {
		if (gettime() - t0 > secs_to_ticks(3)) {
			FILE *f = perf_log_open();
			frm_timeouts++;
			if (f) {
				fprintf(f, "frame: copy of present %u did not finish in 3 s\n", (unsigned)frm_n);
				perf_log_close(f);
			}
			return 0;
		}
		LWP_YieldThread();
	}
	return 1;
}

/* Hash the finished XFB `xfb` (the buffer the copy went to, read before the copy was issued: the
 * rotation moves it afterwards) and record the present. done = 0: its copy did not complete. */
void perf_frame_present(int kind, const void *xfb, int done)
{
	extern unsigned g_xfb_w, g_xfb_h;
	extern GXRModeObj *vmode, *g_tv_mode;
	u32 w = g_xfb_w, hgt = g_xfb_h, hash = 0xBAD0F00Du;
	frm_t *r;
	if (!frm_buf) {
		frm_buf = (frm_t *)_mem2_malloc(FRM_MAX * sizeof(frm_t));
		if (!frm_buf)
			return;
	}
	if (!g_tv_mode && vmode) {   /* no switchToTVMode yet: the menu's mode and the copy Graphics() set up */
		w = VIDEO_PadFramebufferWidth(vmode->fbWidth);
		hgt = vmode->xfbHeight;
	}
	if (done && xfb && w && hgt) {
		u32 k, n = w * hgt / 2;   /* YUYV: 2 bytes a pixel, 2 pixels a word */
		const u32 *p = (const u32 *)MEM_K1_TO_K0(xfb);
		DCInvalidateRange((void *)p, n * 4);   /* the GP wrote it behind the data cache */
		hash = 2166136261u;
		hash = frm_fnv(hash, w);
		hash = frm_fnv(hash, hgt);
		for (k = 0; k < n; k++)
			hash = (hash ^ p[k]) * 16777619u;
	}
	if (frm_n < FRM_MAX) {
		r = &frm_buf[frm_n];
		r->seq = frm_n;
		r->vbl = vtl_n;
		r->hash = hash;
		r->cfg = frm_cfg_hash();
		r->kind = (u32)kind;
	}
	frm_n++;
}

/* The ring of an output driver (src/plugins/dfsound/sdl.c, cube.c) is full. A gate or cov build must not drop the rest of the feed: whether the
 * ring is full depends on how fast the consumer drained it (the Wii's audio DMA runs in emulated Wii time, so a faster gate build
 * fills it where the slower cov build does not), and a drop changes `drv`. So the feeding (emulation) thread sleeps until the
 * consumer has freed room: the consumer is the SDL audio thread (woken by the AI DMA interrupt) or the AESND DSP callback (an
 * interrupt), both run while this thread sleeps in usleep() (it does not spin or hold a lock; usleep lets lower priority threads and
 * interrupts run). After ~3 s of Wii time: log it, record a marker frame, and tell the driver to drop. */
int perf_feed_stall(unsigned long long *t0)
{
	u64 now = gettime();
	if (!*t0) {
		*t0 = now;
	} else if (now - *t0 > secs_to_ticks(3)) {
		FILE *f = perf_log_open();
		if (f) {
			fprintf(f, "audio: feed timeout at vblank %u (the output ring stayed full for 3 s: frames dropped)\n", vtl_n);
			perf_log_close(f);
		}
		perf_frame_present(3, NULL, 0);   /* kind 3: a marker, hash 0xBAD0F00D; abcmp refuses PROVEN */
		return 0;
	}
	usleep(500);
	return 1;
}
#endif

/* "boot:" (perf.log, at every report): where the boot files start (CdromReadId, misc.c, at the game's load)
 * and the vblank of the guest's first read of each. With the real BIOS (BootThruBios) the intro is
 * vblanks 1..cnf_vbl: the shell's logos, then the kernel reads SYSTEM.CNF and the executable; exe_end_vbl
 * is the last read of the executable's run of sectors from its first one (in order; a repeat counts),
 * the hand-off to the game's own code. The loader's own reads come at vblank 0 (vtl_n restarts at a
 * game's end) and are not counted. scripts/bios_intro.py reads it. */
static int boot_cnf = -1, boot_exe = -1, boot_exe_next;
static unsigned boot_cnf_vbl, boot_exe_vbl, boot_exe_end_vbl, boot_exe_n;
void perf_boot_files(int cnf, int exe)
{
	boot_cnf = cnf; boot_exe = exe;
	boot_cnf_vbl = boot_exe_vbl = boot_exe_end_vbl = boot_exe_n = 0;
}
static void boot_sector(int sector)
{
	if (!vtl_n)
		return;
	if (sector == boot_cnf && !boot_cnf_vbl)
		boot_cnf_vbl = vtl_n;
	if (sector == boot_exe && !boot_exe_vbl) {
		boot_exe_vbl = boot_exe_end_vbl = vtl_n;
		boot_exe_next = sector + 1;
		boot_exe_n = 1;
	} else if (boot_exe_vbl && boot_exe_next > 0) {
		if (sector == boot_exe_next || sector == boot_exe_next - 1) {
			boot_exe_end_vbl = vtl_n;
			if (sector == boot_exe_next) { boot_exe_next++; boot_exe_n++; }
		} else
			boot_exe_next = -1;   /* the run ended: the executable is in */
	}
}

void perf_cd_sector(int sector, u32 hash)
{
#if PERF_PROF_VSIG
	if (!cds)   /* here, not with vsig: the first game reads its first sectors before its first vblank record */
		cds = (cds_t *)_mem2_malloc(CDS_MAX * sizeof(cds_t));
#endif
	if (boot_exe >= 0)
		boot_sector(sector);
	if (cds && cds_n < CDS_MAX) {
		cds[cds_n].sector = (u32)sector;
		cds[cds_n].hash = hash;
		cds[cds_n++].vbl = vtl_n;
	}
}

#include "vsig_hash.h"

static void vsig_chunk(void *ctx, const void *chunk, unsigned len)
{
	vsig_hash_words((vsig_hash_t *)ctx, (const u32 *)chunk, len / 4, PERF_PROF_GATE);
}

#ifndef VSIG_BENCH
#define VSIG_BENCH 0
#endif
#if VSIG_BENCH
static void vsig_bench(void);
#endif

static void vsig_take(vsig_t *g)
{
	extern s8 *psxM;
	const u32 *w = (const u32 *)psxM;
	vsig_hash_t hs;
#if VSIG_BENCH
	if (vtl_n == 600)
		vsig_bench();
#endif
	/* the whole RAM through the locked cache (lc.c lc_stream), the DMA running ahead of the hash;
	 * the CPU's own loads (the fallback) wait out a miss per 32-byte line */
	vsig_hash_init(&hs);
	if (!lc_stream(w, VSIG_RAM_BYTES, vsig_chunk, &hs))
		vsig_hash_words(&hs, w, VSIG_RAM_BYTES / 4, PERF_PROF_GATE);
	if (vtl_n == 300) {   /* once a game: the CPU's own read must give the same (perf.log "vsigcheck: ok", else FAIL) */
		vsig_hash_t c;
		FILE *f;
		vsig_hash_init(&c);
		vsig_hash_words(&c, w, VSIG_RAM_BYTES / 4, PERF_PROF_GATE);
		if ((f = perf_log_open())) {
			fprintf(f, "vsigcheck: %s vblank=%u ram=%08x/%08x ramw=%08x/%08x ramf=%08x/%08x lc_used=%u\n",
				c.ram == hs.ram && vsig_hash_ramw(&c) == vsig_hash_ramw(&hs) && c.ramf == hs.ramf ? "ok" : "FAIL",
				vtl_n, (unsigned)hs.ram, (unsigned)c.ram, (unsigned)vsig_hash_ramw(&hs), (unsigned)vsig_hash_ramw(&c),
				(unsigned)hs.ramf, (unsigned)c.ramf, lc_usage(NULL, 0));
			perf_log_close(f);
		}
	}
	g->ram = hs.ram;
#if !PERF_PROF_GATE
	g->ramw = vsig_hash_ramw(&hs);
	g->vbl = vtl_n;
#endif
	g->cycle = psxRegs.cycle;
	g->pc = psxRegs.pc;
	g->cd = vsig_cd;
	g->cdn = vsig_cdn;
	g->jitb = lightrec_jit_blocks - vsig_jit0;   /* this game's, so a game run twice in a chain compares */
	g->cleans = lightrec_code_cleans - vsig_cleans0;
#if PERF_PROF_GATE
	/* gate record: every word of RAM (ram samples only every 8th), the whole VRAM the plugin holds in
	 * psxVuw, the SPU mixer's running hash and the resampled output's */
	{
		extern unsigned short *psxVuw;
		u32 hv = 2166136261u, k;
		if (psxVuw) {
			const u32 *v = (const u32 *)psxVuw;
			for (k = 0; k < 1024 * 512 / 2; k++)
				hv = (hv ^ v[k]) * 16777619u;
		}
		g->ramf = hs.ramf;
		g->vram = hv;
		g->spu = (u32)g_perf.spu_feed_hash;
		g->out = (u32)g_perf.rs_out_hash;
		g->drv = (u32)g_perf.drv_hash;
		g->frm = frm_n;
	}
#endif
}

#if VSIG_BENCH
/* PROBES="-DPERF_PROF_TRACE=0 -DPERF_PROF_GPU=0 -DVSIG_BENCH=1" (light plus this): at vblank 600 of each
 * game, time the ways to read the RAM (best of 3; the guest is stopped, so the same RAM) and print one
 * perf.log line "vsigbench: name=us[/ram[/ramw]] ...":
 *   cpu8   the old loop: FNV-1a over every 8th word, CPU loads (one miss per 32-byte line)
 *   vsig   what vsig_take does now: lc_stream + vsig_hash_words (ram must equal cpu8's)
 *   cpuw   vsig_hash_words over the RAM with CPU loads (ram and ramw must equal vsig's)
 *   dma    lc_stream with a callback that does nothing: the store of 2 MiB and the DMA alone
 *   dcbst  DCStoreRange of the 2 MiB alone
 *   lcw    the hash alone: vsig_hash_words 512 times over one 4 KiB chunk already in the locked cache
 * Results of 2026-12-13 and the ways tried and dropped: src/wii/lc.c above lc_stream, vsig_hash.h. */
#define VB_REP 3
static void vb_cb_nop(void *ctx, const void *c, unsigned len) { (void)ctx; (void)c; (void)len; }
static volatile u32 vb_sink;
static void vb_cb_hashonly(void *ctx, const void *c, unsigned len)
{
	unsigned rep;
	(void)ctx;
	for (rep = 0; rep < 512; rep++) {
		vsig_hash_t s;
		vsig_hash_init(&s);
		vsig_hash_words(&s, (const u32 *)c, len / 4, 0);
		vb_sink += s.ram ^ s.lane[0];
	}
}

static void vsig_bench(void)
{
	extern s8 *psxM;
	static const char *const names[] = { "cpu8", "vsig", "cpuw", "dma", "dcbst", "lcw" };
	enum { NW = sizeof names / sizeof names[0] };
	const u32 *w = (const u32 *)psxM;
	u64 best[NW];
	u32 ram[NW], ramw[NW];
	int v, r;
	u32 k;
	FILE *f;
	for (v = 0; v < NW; v++) {
		best[v] = ~0ull;
		for (r = 0; r < VB_REP; r++) {
			vsig_hash_t s;
			u64 t0 = gettime(), t;
			vsig_hash_init(&s);
			switch (v) {
			case 0: for (k = 0; k < VSIG_RAM_BYTES / 4; k += 8) s.ram = (s.ram ^ w[k]) * VSIG_FNV_PRIME; break;
			case 1: lc_stream(w, VSIG_RAM_BYTES, vsig_chunk, &s); break;
			case 2: vsig_hash_words(&s, w, VSIG_RAM_BYTES / 4, 0); break;
			case 3: lc_stream(w, VSIG_RAM_BYTES, vb_cb_nop, NULL); break;
			case 4: DCStoreRange((void *)w, VSIG_RAM_BYTES); break;
			default: lc_stream(w, 4096, vb_cb_hashonly, NULL); break;
			}
			t = gettime() - t0;
			if (t < best[v])
				best[v] = t;
			ram[v] = s.ram;
			ramw[v] = vsig_hash_ramw(&s);
		}
	}
	if ((f = perf_log_open())) {
		fprintf(f, "vsigbench: vblank=%u lc_used=%u", vtl_n, lc_usage(NULL, 0));
		for (v = 0; v < NW; v++) {
			fprintf(f, " %s=%llu", names[v], (unsigned long long)ticks_to_microsecs(best[v]));
			if (v <= 2)
				fprintf(f, "/%08x", (unsigned)ram[v]);
			if (v == 1 || v == 2)
				fprintf(f, "/%08x", (unsigned)ramw[v]);
		}
		fprintf(f, "\n");
		perf_log_close(f);
	}
}
#endif

static void vtl_fill(vtl_t *v, uint64_t now)
{
	v->wall = vtl_u16(now - vtl_t0);
	v->cpu = vtl_u16(g_perf.cpu_ticks - vtl_cpu0);
	v->gpu = vtl_u16(g_perf.hw_gpu_ticks - vtl_gpu0);
	v->limit = vtl_u16(g_perf.limit_ticks - vtl_lim0);
	v->spu = vtl_u16(g_perf.spu_ticks - vtl_spu0);
	v->pres = (unsigned short)(g_perf.present_frames - vtl_pres0);
	v->jit = vtl_u16(lightrec_jit_ticks - vtl_jit0);
}

/* An input script's "report"/"dump" writes a perf block to SD inside the core's slice: about
 * 180 ms on the Wii, which the timeline showed as one 200 ms vblank of "core" (the Ape demo's
 * "scene-change hitch" at vbl 8951 was report 8950, 2026-11-02). Leave the probe's time out of
 * the vblank it lands in. */
static void vtl_skip(uint64_t ticks)
{
	if (vtl_t0) {
		vtl_t0 += ticks;
		vtl_cpu0 += ticks;
	}
}

/* perf_reset(): the next vblank only takes the new starting values */
static void vtl_restart(void)
{
	vtl_t0 = 0;
}

static void vtl_tick(void)
{
	uint64_t now = gettime();
#if PERF_PLAY
	/* Streamed to the session's vtl_<id>.bin (play_log.c), no ring. The vblank after a
	 * (re)start has no differences to take: a record of wall 0 and limit 0xffff, so record N
	 * stays the session's vblank N and marks where the game came back from the menu (a
	 * real record can have wall 0, never with that limit). */
	vtl_t r;
	memset(&r, 0, sizeof r);
	if (vtl_t0)
		vtl_fill(&r, now);
	else
		r.limit = 0xffff;
	play_vtl_put(&r, sizeof r);
#else
	if (!vtl) {
		vtl = (vtl_t *)_mem2_malloc(VTL_MAX * sizeof(vtl_t));
#if PERF_PROF_VSIG
		vsig = (vsig_t *)_mem2_malloc((VTL_MAX / PERF_PROF_VSIG_EVERY + 1) * sizeof(vsig_t));
		vsig_n = 0;
#endif
		if (!vtl)
			return;
		vtl_n = 0;
	} else if (vtl_n < VTL_MAX && vtl_t0) {
		vtl_t *v = &vtl[vtl_n++];
#if PERF_PROF_VSIG
		if (vsig && vtl_n % PERF_PROF_VSIG_EVERY == 0)
			vsig_take(&vsig[vsig_n++]);
#endif
		vtl_fill(v, now);
	}
#endif
	vtl_t0 = now;
	vtl_cpu0 = g_perf.cpu_ticks; vtl_gpu0 = g_perf.hw_gpu_ticks;
	vtl_lim0 = g_perf.limit_ticks; vtl_spu0 = g_perf.spu_ticks;
	vtl_pres0 = g_perf.present_frames;
	vtl_jit0 = lightrec_jit_ticks;
}

/* The output driver's requests: at each one, the emulated vblank and PSX cycle, the mixer
 * frames produced so far, the queue the driver saw, the nudge it chose, the Wii time, and the
 * resampler's output so far (frames and hash: where the output stage itself first parts).
 * Under Dolphin two runs of one input that agree on the first four columns had the same
 * interleaving of mixer and driver; the first record where they part is where host timing
 * first moved the output stage. Written with the vtl at a chained game's end. */
typedef struct { u32 vbl, cycle, spu, queued; s32 ppm; u32 wii_us, out, out_hash; } aq_t;
#define AQ_MAX 65536
static aq_t *aq;
static unsigned aq_n;
static u64 aq_t0;

void perf_aq_log(unsigned queued, int ppm)
{
	aq_t *r;
	if (!aq && !(aq = (aq_t *)_mem2_malloc(AQ_MAX * sizeof(aq_t))))
		return;
	if (aq_n == 0)
		aq_t0 = gettime();
	if (aq_n >= AQ_MAX)
		return;
	r = &aq[aq_n++];
	r->vbl = frame_counter;
	r->cycle = psxRegs.cycle;
	r->spu = g_perf.spu_feed_frames;
	r->queued = queued;
	r->ppm = ppm;
	r->wii_us = (u32)ticks_to_microsecs(gettime() - aq_t0);
	r->out = g_perf.rs_out_frames;
	r->out_hash = g_perf.rs_out_hash;
}

#if PERF_PROF_COV
/* Block coverage (PERF_PROF_COV): the build compiles every block of our own code with a call to
 * this function (-fsanitize-coverage=trace-pc); the return address names the block. One bit per
 * instruction word of .text from __init, 4 MiB of address space (the DOL's .text is 3.6 MiB).
 * The fast path is a load and a test; a bit is set once, atomically (the emulation thread, the
 * audio thread and interrupt handlers all run instrumented code). cov_NN.bin per chained game:
 * "COV2", the base address, the word count, then the bitmap; read by scripts/cov_report.py. */
extern char __init[];
#define COV_WORDS (0x400000u / 4)
static u32 cov_bits[COV_WORDS / 32];

/* The coverage window: bits are set only while go() runs the core (GamecubeMain.cpp, around the Execute
 * loop). Loader, menu, loading bar and boot code outside it are not counted. Not cleared at open: go()
 * is entered again after a disc-change prompt; cov_flush clears at the game's end. */
static volatile int cov_on;
void perf_cov_window(int on) { cov_on = on; }

void __attribute__((no_sanitize_coverage, noinline)) __sanitizer_cov_trace_pc(void)
{
	if (!cov_on)
		return;
	u32 d = ((u32)__builtin_return_address(0) - (u32)__init) >> 2;
	if (d < COV_WORDS && !(cov_bits[d >> 5] & (1u << (d & 31))))
		__atomic_fetch_or(&cov_bits[d >> 5], 1u << (d & 31), __ATOMIC_RELAXED);
}

/* The cov build links without LTO. LTO deletes the dead stores in cdrIsoInit (cdriso.c, the CDR_*
 * plugin table) and the unreachable glCopyTexSubImage2D call in gpuTexture.c, so these symbols were
 * never defined; without LTO the linker wants them. Weak stubs, never called. */
__attribute__((weak)) long CDR__configure(void) { return 0; }
__attribute__((weak)) long CDR__test(void) { return 0; }
__attribute__((weak)) void CDR__about(void) {}
__attribute__((weak)) long CDR__setfilename(char *filename) { (void)filename; return 0; }
__attribute__((weak)) void glCopyTexSubImage2D(unsigned t, int l, int x, int y, int a, int b, int w, int h)
{ (void)t; (void)l; (void)x; (void)y; (void)a; (void)b; (void)w; (void)h; }

static void cov_flush(int game)
{
	char path[40];
	FILE *f;
	unsigned hdr[3] = { 0x434f5632, (unsigned)__init, COV_WORDS };   /* "COV2": windowed */
	if (ws_pathf(path, sizeof path, WS_DEBUG_DIR "cov_%02d.bin", game) && (f = fopen(path, "wb"))) {
		fwrite(hdr, sizeof hdr, 1, f);
		fwrite(cov_bits, sizeof cov_bits, 1, f);
		fclose(f);
	}
	memset(cov_bits, 0, sizeof cov_bits);
}
#endif

/* A chained game's end (GamecubeMain.cpp chainNext): its timeline to vtl_NN.bin, then a fresh
 * one for the next game. Header: "VTL1", the shift, the vblank count. */
void perf_vtl_flush(int game)
{
	char path[40];
	FILE *f;
	unsigned hdr[3] = { 0x56544c32, VTL_SHIFT, vtl_n };   /* "VTL2": 7 fields */
#if PERF_PROF_COV
	cov_flush(game);
#endif
	if (drop_seen) {
		FILE *lf = perf_log_open();
		if (lf) {
			fprintf(lf, "audio: game %d first drop at vblank %u\n", game, drop_first_vbl);
			perf_log_close(lf);
		}
		drop_seen = 0;
		drop_first_vbl = 0;
	}
	if (!vtl)
		return;
	if (ws_pathf(path, sizeof path, WS_DEBUG_DIR "vtl_%02d.bin", game) && (f = fopen(path, "wb"))) {
		fwrite(hdr, sizeof hdr, 1, f);
		fwrite(vtl, sizeof(vtl_t), vtl_n, f);
		fclose(f);
	}
	if (vsig && ws_pathf(path, sizeof path, WS_DEBUG_DIR "vsig_%02d.bin", game) && (f = fopen(path, "wb"))) {
		/* "VSG5" (13 fields, format in the FRM1 comment above, a record per vblank) or "VSG7" (9: ram cycle pc cd cdn
		 * jitb cleans ramw vbl: VSG2 plus ramw, vsig_hash.h, plus the record's vblank, a record every
		 * PERF_PROF_VSIG_EVERY-th vblank), then the vsig_t records. scripts/abcmp.py VSG_FORMATS reads them all. */
		unsigned vh[2] = { PERF_PROF_GATE ? 0x56534735 : 0x56534737, vsig_n };
		_Static_assert(sizeof(vsig_t) == (PERF_PROF_GATE ? 13 : 9) * 4, "vsig_t: update the magic and abcmp.py VSG_FORMATS");
		fwrite(vh, sizeof vh, 1, f);
		fwrite(vsig, sizeof(vsig_t), vsig_n, f);
		fclose(f);
	}
	if (cds && ws_pathf(path, sizeof path, WS_DEBUG_DIR "cds_%02d.bin", game) && (f = fopen(path, "wb"))) {
		unsigned ch[2] = { 0x43445331, cds_n };   /* "CDS1", then a cds_t per sector read */
		fwrite(ch, sizeof ch, 1, f);
		fwrite(cds, sizeof(cds_t), cds_n, f);
		fclose(f);
	}
	cds_n = 0;
#if PERF_PROF_GATE
	/* the presents of this game: frm_NN.bin, "FRM2" (layout above vsig_t's use); always written, so a
	 * missing file means the run did not finish this game */
	if (ws_pathf(path, sizeof path, WS_DEBUG_DIR "frm_%02d.bin", game) && (f = fopen(path, "wb"))) {
		unsigned stored = frm_n < FRM_MAX ? frm_n : FRM_MAX;
		unsigned fh[3] = { 0x46524d32, frm_buf ? stored : 0, frm_n };   /* "FRM2": stored n, issued total */
		fwrite(fh, sizeof fh, 1, f);
		if (frm_buf)
			fwrite(frm_buf, sizeof(frm_t), stored, f);
		fclose(f);
	}
	frm_n = 0;
#endif
	if (aq && ws_pathf(path, sizeof path, WS_DEBUG_DIR "aq_%02d.bin", game) && (f = fopen(path, "wb"))) {
		unsigned ah[2] = { 0x41513032, aq_n };   /* "AQ02", then an aq_t per request */
		fwrite(ah, sizeof ah, 1, f);
		fwrite(aq, sizeof(aq_t), aq_n, f);
		fclose(f);
	}
	aq_n = 0;
	vtl_n = 0;
	vsig_n = 0;
	vtl_t0 = 0;
#if PERF_PROF_HPROF
	hprof_flush(game);
#endif
}

/* A chained game's end: hashes of the guest's RAM and of VRAM, and its PC and cycle count.
 * Two runs with equal "state:" lines and different vram_NN.bin had the same guest and a
 * host-side difference in VRAM; a different ram= is a guest divergence. FNV-1a, 32-bit. */
/* How deep the main thread's stack has been: libogc2's is a 128 KiB .bss array, zero until
 * used, so the first non-zero word from its low end is the deepest point reached (the HBC
 * agent's "main_stack deepest" works the same way). Also that word and the current sp. */
#if WS_LIBOGC3
/* libogc v3's main stack: tuxedo/default_stacks.c's s_mainStack, 128 KiB below __ppc_main_sp.
 * Its start is not recorded, so the size is taken from that file. */
extern void *__ppc_main_sp;
#define WS_MAIN_STACK_SIZE 0x20000u
#endif

void perf_stack_log(const char *where)
{
#if WS_LIBOGC3
	u32 hi = (u32)__ppc_main_sp, lo = hi - WS_MAIN_STACK_SIZE, a = lo + 1024 + 8, sp;
#else
	extern lwp_cntrl *_thr_main;
	/* from above the agent's guard room (1 KiB: its marker words and breakpoint), as it scans */
	u32 lo = (u32)_thr_main->stack, hi = lo + _thr_main->stack_size, a = lo + 1024 + 8, sp;
#endif
	FILE *f;

	__asm__ volatile ("mr %0,1" : "=r" (sp));
	while (a < hi && !*(u32 *)a)
		a += 4;
	/* to the console too: the HBC agent keeps it for `hbc.py lastlog`, which works where the
	 * card cannot be read back (a Wii started from HBC, not in lab mode) */
	printf("stack: %s deepest=%u sp_depth=%u\n", where, (unsigned)(hi - a),
		sp >= lo && sp < hi ? (unsigned)(hi - sp) : 0);
	if ((f = perf_log_open())) {
		fprintf(f, "stack: %s deepest=%u at=%08x word=%08x sp_depth=%u size=%u lo=%08x\n", where,
			(unsigned)(hi - a), (unsigned)a, a < hi ? (unsigned)*(u32 *)a : 0,
			sp >= lo && sp < hi ? (unsigned)(hi - sp) : 0, (unsigned)(hi - lo), (unsigned)lo);
		perf_log_close(f);
	}
}

/* After SysClose(), before the next game opens: what is still in use. In a chain every line
 * should be the same (scripts/chain_table.py checks it): a game that leaves memory behind,
 * or a plugin that is not shut down, shows as a line that grows (Docs/reference/system/MEMORY_MAP.md). */
void perf_mem_closed(void)
{
	extern unsigned int lightrec_dyn_usage(void);
	static unsigned n;
	struct mallinfo mi = mallinfo();
	FILE *f = perf_log_open();
	if (!f) return;
	fprintf(f, "gameclose: n=%u mem1_free_kb=%u malloc_used_kb=%u mem2_used_kb=%u lr_dyn_kb=%u\n", ++n,
		(unsigned)(SYS_GetArena1Size() >> 10), (unsigned)(mi.uordblks >> 10),
		(unsigned)(gx_mem2_used() >> 10), lightrec_dyn_usage() >> 10);
	perf_log_close(f);
	/* the per-vblank signature's host-side counters start again with the next game */
	vsig_cd = vsig_cdn = 0;
	cds_n = 0;
	boot_exe = -1;   /* an EXE next has no boot files: no "boot:" line of this game's */
	vsig_jit0 = lightrec_jit_blocks;
	vsig_cleans0 = lightrec_code_cleans;
}

void perf_state_log(int game)
{
	extern s8 *psxM;
	extern unsigned short *psxVuw;
	u32 hr = 2166136261u, hv = 2166136261u, k;
	const u32 *w = (const u32 *)psxM;
	FILE *f;

	for (k = 0; k < 0x200000 / 4; k++)
		hr = (hr ^ w[k]) * 16777619u;
	if (psxVuw)
		for (k = 0, w = (const u32 *)psxVuw; k < 1024 * 512 / 2; k++)
			hv = (hv ^ w[k]) * 16777619u;
	if ((f = perf_log_open())) {
		fprintf(f, "state: game=%d ram=%08x vram=%08x pc=%08x cycle=%u vblank=%u\n",
			game, (unsigned)hr, (unsigned)hv, (unsigned)psxRegs.pc, (unsigned)psxRegs.cycle,
			(unsigned)frame_counter);
		fprintf(f, "state: game=%d spu_frames=%u spu_hash=%08x out_frames=%u out_hash=%08x\n",
			game, (unsigned)g_perf.spu_feed_frames, (unsigned)g_perf.spu_feed_hash,
			(unsigned)g_perf.rs_out_frames, (unsigned)g_perf.rs_out_hash);
		fprintf(f, "state: game=%d tb=%llu limit_drop_tb=%llu now=%u due=%u\n", game,
			(unsigned long long)gettime(), (unsigned long long)g_perf.limit_drop_tb,
			(unsigned)g_perf.limit_drop_now, (unsigned)g_perf.limit_drop_due);
		perf_log_close(f);
	}
	pad_gone_end();
}

/* "ramwatch LO HI" and "ramcell ADDR" (input script, PadWiiSX.c): who writes a piece of guest
 * RAM the CPU cannot be watched writing (Lightrec stores go straight to RAM). Every DMA and
 * HLE BIOS copy that lands in [LO,HI) is logged (perf_ram_write), and each "ramcell" word is
 * read at every vblank and logged when it changes; perf.log "rw:" lines, the first RW_MAX.
 * Found for: Gex 3's object field overwritten under the HLE BIOS (2026-10-09). */
#define RW_MAX 400
static char rw_lines[RW_MAX][72];
static unsigned rw_n, rw_dropped, rw_cell_val[8];
extern unsigned autoinput_ramwatch_lo, autoinput_ramwatch_hi, autoinput_ramcell[8], autoinput_ramcells;

static void rw_add(const char *s)
{
	if (rw_n < RW_MAX) {
		strncpy(rw_lines[rw_n], s, sizeof rw_lines[0] - 1);
		rw_lines[rw_n++][sizeof rw_lines[0] - 1] = 0;
	} else
		rw_dropped++;
}

void perf_ram_write(char who, unsigned madr, unsigned bytes)
{
	unsigned lo = autoinput_ramwatch_lo, hi = autoinput_ramwatch_hi, a = madr & 0x1fffff;
	char s[72];
	if (hi <= lo || a >= hi || a + bytes <= lo)
		return;
	snprintf(s, sizeof s, "rw: vbl=%u %c dst=%06x bytes=%u pc=%08x", (unsigned)frame_counter,
		who, a, bytes, (unsigned)psxRegs.pc);
	rw_add(s);
}

/* "ramwatch" with Lightrec's interpreter (lightrec.c): a guest store into the window */
void perf_store_watch(u32 addr, u32 data, u32 pc)
{
	extern unsigned autoinput_ramwatch_from;
	char s[72];
	if (autoinput_ramwatch_from == 1) {   /* "ramwatch LO HI 1": only each new lowest store */
		static u32 low = ~0u;
		if ((addr & 0x1fffff) >= low)
			return;
		low = addr & 0x1fffff;
	}
	snprintf(s, sizeof s, "rw: vbl=%u S dst=%06x val=%08x pc=%08x ra=%08x", (unsigned)frame_counter,
		addr & 0x1fffff, data, pc, (unsigned)psxRegs.GPR.n.ra);
	rw_add(s);
}

/* "cdlog": which host functions read sectors from the image, and how often */
void perf_cd_reader(void *ra, int sector)
{
	extern int autoinput_cdlog;
	static struct { void *ra; unsigned n; int first; } who[16];
	static unsigned last_vbl, in_vbl;
	unsigned i;
	if (!autoinput_cdlog)
		return;
	for (i = 0; i < 16 && who[i].ra && who[i].ra != ra; i++)
		;
	if (i < 16) {
		if (!who[i].ra) { who[i].ra = ra; who[i].first = sector; }
		if (++who[i].n == 1 || (who[i].n & 0xfff) == 0) {
			char s[72];
			snprintf(s, sizeof s, "rw: vbl=%u reader %p n=%u sector=%d", (unsigned)frame_counter,
				ra, who[i].n, sector);
			rw_add(s);
		}
	}
	if (frame_counter != last_vbl) { last_vbl = frame_counter; in_vbl = 0; }
	if (++in_vbl == 50) {   /* a burst: name the PS1 code behind it once */
		char s[72];
		snprintf(s, sizeof s, "rw: vbl=%u burst reader %p psx pc=%08x ra=%08x", (unsigned)frame_counter,
			ra, (unsigned)psxRegs.pc, (unsigned)psxRegs.GPR.n.ra);
		rw_add(s);
	}
}

/* "cdlog": a continuing CD read re-armed from a due time more than a vblank old */
void perf_cd_rearm(int line, unsigned now, unsigned s_cycle, unsigned cycle, unsigned armed)
{
	extern int autoinput_cdlog;
	static unsigned n;
	char s[72];
	int ahead = (int)(s_cycle + cycle - now);   /* when the event is due, from now */
	/* atrace 'Q': a sector read (re)started from now (first=1), beside the XA feeds and holds */
	if (armed)
		perf_audio_event('Q', now, (int)cycle, line, 0);
	if (!autoinput_cdlog || (ahead < 33868800 && ahead > -564480) || n >= 12)
		return;
	n++;
	snprintf(s, sizeof s, "rw: vbl=%u rearm line %d due in %d now=%u s=%u c=%u first=%u",
		(unsigned)frame_counter, line, ahead, now, s_cycle, cycle, armed);
	rw_add(s);
}

/* "cdlog" (input script): each CD-ROM command the game issues, with its parameters */
void perf_cd_cmd(unsigned cmd, const unsigned char *param, unsigned n, unsigned cycle)
{
	extern int autoinput_cdlog;
	char s[72];
	unsigned i, k;
	static unsigned ncmd;
	/* atrace 'C': every CD command but the GetlocP/Getstat polls (Gex 2 sends ~950 GetlocP a second,
	 * which fill the ring in 3 s), a = command, b = its first parameter bytes */
	if (cmd != 0x11 && cmd != 0x01)
		perf_audio_event('C', cycle, (int)cmd, n ? (int)(param[0] | (n > 1 ? param[1] << 8 : 0) | (n > 2 ? param[2] << 16 : 0)) : -1, n);
	if (!autoinput_cdlog || ncmd++ >= 40)
		return;
	k = snprintf(s, sizeof s, "rw: vbl=%u cd %02x", (unsigned)frame_counter, cmd);
	for (i = 0; i < n && i < 8 && k < sizeof s - 4; i++)
		k += snprintf(s + k, sizeof s - k, " %02x", param[i]);
	rw_add(s);
}

static void rw_cells_tick(void)
{
	extern s8 *psxM;
	unsigned i;
	for (i = 0; i < autoinput_ramcells && i < 8; i++) {
		unsigned v = *(u32 *)(psxM + (autoinput_ramcell[i] & 0x1ffffc));
		char s[72];
		if (v == rw_cell_val[i])
			continue;
		snprintf(s, sizeof s, "rw: vbl=%u cell %06x %08x -> %08x pc=%08x", (unsigned)frame_counter,
			autoinput_ramcell[i] & 0x1fffff, rw_cell_val[i], v, (unsigned)psxRegs.pc);
		rw_cell_val[i] = v;
		rw_add(s);
	}
}

static void perf_ramwatch_report(FILE *f)
{
	unsigned i;
	if (autoinput_ramwatch_hi || autoinput_ramcells)
		fprintf(f, "rw: watch %06x-%06x cells=%u lines=%u\n", autoinput_ramwatch_lo,
			autoinput_ramwatch_hi, autoinput_ramcells, rw_n);
	for (i = 0; i < rw_n; i++)
		fprintf(f, "%s\n", rw_lines[i]);
	if (rw_dropped)
		fprintf(f, "rw: %u more not kept\n", rw_dropped);
	rw_n = rw_dropped = 0;
}

void perf_fatal_log(unsigned code, const char *reason)
{
	FILE *f;

	perf_report();   /* the counters so far, then the reason: the run stops here */
	if ((f = perf_log_open())) {
		fprintf(f, "fatal: code=0x%02x pc=%08x cycle=%u vblank=%u %s\n", code,
			(unsigned)psxRegs.pc, (unsigned)psxRegs.cycle, (unsigned)frame_counter, reason);
		perf_log_close(f);
	}
	log_sync();   /* the run stops here: the reason has to reach the card now */
}

void perf_vblank_tick(void)
{
	extern unsigned autoinput_crash_vbl;
	vtl_tick();
	dryfr_tick();
	rw_cells_tick();
#if PERF_PROF_GPUTIL
	perf_gputil_read();   /* well inside the counters' 17.7 s wrap */
#endif
#if PERF_PROF_PMC
	perf_pmc_read();      /* also here: a game that presents nothing for 6 s (a load) would wrap the cycle count */
#endif
	{	/* the session events: the controllers every 32 vblanks, a card write burst once it has been quiet for 60 */
		static unsigned ctl_tick;
		if (ctl_fresh || (++ctl_tick & 31) == 0) {
			perf_ctl_poll(ctl_fresh);
			ctl_fresh = 0;
		}
		if ((mcdb.files || mcdb.sec[0] || mcdb.sec[1]) && perf_vblank_now() - mcdb.last > 60)
			perf_mcd_flush();
	}
	/* "crashtest <vblank>": a DSI on purpose, the way the 2026-09-29 Lightrec crash stored
	 * through r31 = 0, to prove the crash path (HBC agent -> report) on the Wii. */
	/* Crash breadcrumb: one line a second, written and closed at once, so the last line
	 * survives a freeze (a buffered perf.log block dies with it). Costs one small SD write
	 * a second (a dropped frame each time on the Wii), so only when the input script says
	 * "crumbs"; the line says which chained game, vblank, guest PC and presents. */
	extern int autoinput_crumbs;
	if (autoinput_crumbs && (frame_counter % 60) == 0) {
		extern int perf_chain_index(void);
		FILE *cf = fopen(WS_DEBUG_DIR "crumb.log", "a");
		if (cf) {
			fprintf(cf, "g%d v%u pc%08x p%lu cd%lu\n", perf_chain_index(), frame_counter, crumb_pc,
				(unsigned long)g_perf.present_frames, (unsigned long)g_perf.cd_reads);
			fclose(cf);
		}
	}
	{	/* "gpstall <vblank> [full]": the GP stall guard */
		extern unsigned autoinput_gpstall_vbl;
		extern int autoinput_gpstall_full;
		void gpu_gp_stall_test(unsigned vblank, int full);   /* src/plugins/gpu/gles/gpuPlugin.c */
		if (autoinput_gpstall_vbl)
			gpu_gp_stall_test(autoinput_gpstall_vbl, autoinput_gpstall_full);
	}
	if (autoinput_crash_vbl && frame_counter >= autoinput_crash_vbl) {
		perf_report();
		log_sync();
		*(volatile unsigned *)0xFFFFFFF4 = 0x0badc0de;
	}
	/* "hangtest <vblank>": spin here for good, interrupts on, to prove the hang watchdog
	 * (ws_crash.c): a crash block with code 0x81 about 60 s later, then HBC. */
	{
		extern unsigned autoinput_hang_vbl;
		if (autoinput_hang_vbl && frame_counter >= autoinput_hang_vbl) {
			perf_report();
			log_sync();
			for (;;)
				__asm__ volatile ("nop");
		}
	}
#ifdef HW_RVL
	{	/* "vbltick <n>": "pts game=4 vbl=60 wpad=0,1,2,-1" in Dolphin's log (OSREPORT). wpad: each channel's
		 * extension (WPAD_EXP_*: 0 none, 1 Nunchuk, 2 Classic), -1 when no remote answers there */
		extern unsigned autoinput_vbltick;   /* PadWiiSX.c */
		if (autoinput_vbltick && frame_counter % autoinput_vbltick == 0) {
			extern int perf_chain_index(void);
			int exp[4], w;
			u32 type;
			for (w = 0; w < 4; w++)
				exp[w] = WPAD_Probe(w, &type) == WPAD_ERR_NONE ? (int)type : -1;
			SYS_Report("pts game=%d vbl=%u wpad=%d,%d,%d,%d\n", perf_chain_index(), frame_counter, exp[0], exp[1], exp[2], exp[3]);
		}
	}
#endif
	/* "padtype <vblank> <port> <type>": the port's type changes as the Configure Input menu
	 * changes it (set_port_type), with the game running. A report first, so the counters
	 * before and after the change are apart. */
	{
		extern int autoinput_padtype_due(unsigned now, unsigned *port, unsigned *type);   /* PadWiiSX.c */
		extern void set_port_type(int port, int type);
		unsigned pt_port, pt_type;
		while (autoinput_padtype_due(frame_counter, &pt_port, &pt_type)) {
			FILE *pf;
			perf_report();
			set_port_type((int)pt_port, (int)pt_type);
			if ((pf = perf_log_open())) {
				fprintf(pf, "padtype: vblank=%u port=%u type=%u\n", frame_counter, pt_port + 1, pt_type);
				perf_log_close(pf);
			}
		}
	}
	/* "padanalog <vblank> <seat> <L|R> <source>": a stick's source changes, as in the menu */
	{
		extern int autoinput_padanalog_due(unsigned now, unsigned *seat, unsigned *right, unsigned *source);   /* PadWiiSX.c */
		extern void set_port_analog(int seat, int right, int index);
		unsigned pa_seat, pa_right, pa_source;
		while (autoinput_padanalog_due(frame_counter, &pa_seat, &pa_right, &pa_source))
			set_port_analog((int)pa_seat, (int)pa_right, (int)pa_source);
	}
	/* "xfb <vblank>" lines: the picture on the TV at each of those vblanks, xfb_01.bin ...
	 * (scripts/xfb2png.py), so two builds or plugins compare at the same guest moment. Each game
	 * has its own schedule (PadWiiSX.c); the files are numbered on through a chain, so a run
	 * lists them as one series. */
	{
		extern unsigned autoinput_xfb_vbl[];
		extern int autoinput_xfb_n, autoinput_xfb_next;
		extern int perf_chain_index(void);   /* GamecubeMain.cpp: 0 when not chained */
		static int xfb_file;
		if (autoinput_xfb_next == 0 && perf_chain_index() <= 1)
			xfb_file = 0;   /* the first picture of the first game */
		while (autoinput_xfb_next < autoinput_xfb_n && frame_counter >= autoinput_xfb_vbl[autoinput_xfb_next]) {
			char path[48];
			autoinput_xfb_next++;
			if (ws_pathf(path, sizeof path, WS_DEBUG_DIR "xfb_%02d.bin", ++xfb_file))
				perf_xfb_write(path);
		}
	}
	/* "xfbcol <from> <to>": the mean Y, Cb, Cr of the picture on the TV at every vblank of the
	 * window, read sparsely (every 16th pixel pair of every 16th line) through the uncached XFB,
	 * then one "xfbcol:" line per vblank in perf.log. Finds a one-frame flash (Ape Escape's blue
	 * level finish on the Wii) that 32 xfb dumps would miss. Blue: Cb well above 128. */
	{
		extern unsigned autoinput_xfbcol[2];
		extern u32 *xfb[3];
		extern unsigned g_xfb_w, g_xfb_h;
		static unsigned char col[2048][3];
		static unsigned col_n, col_done, col_fc;
		if (frame_counter < col_fc)   /* the next chained game: its own window */
			col_n = col_done = 0;
		col_fc = frame_counter;
		if (!col_done && autoinput_xfbcol[1] && frame_counter >= autoinput_xfbcol[0]) {
			if (frame_counter <= autoinput_xfbcol[1] && col_n < 2048 && xfb[2] && g_xfb_w) {
				const volatile u32 *fb = (const volatile u32 *)xfb[2];
				unsigned x, y, n = 0, sy = 0, su = 0, sv = 0;
				for (y = 8; y < g_xfb_h; y += 16)
					for (x = 8; x < g_xfb_w / 2; x += 8) {
						u32 p = fb[y * (g_xfb_w / 2) + x];   /* Y1 Cb Y2 Cr */
						sy += ((p >> 24) + ((p >> 8) & 0xff)) / 2; su += (p >> 16) & 0xff; sv += p & 0xff; n++;
					}
				if (n) { col[col_n][0] = sy / n; col[col_n][1] = su / n; col[col_n][2] = sv / n; col_n++; }
			} else {
				FILE *f = perf_log_open();
				unsigned i;
				col_done = 1;
				if (f) {
					for (i = 0; i < col_n; i++)
						fprintf(f, "xfbcol: vbl=%u y=%u cb=%u cr=%u\n", autoinput_xfbcol[0] + i, col[i][0], col[i][1], col[i][2]);
					perf_log_close(f);
				}
			}
		}
	}
	{
		extern unsigned autoinput_report_vbl[];
		extern int autoinput_report_n, autoinput_report_next;
		while (autoinput_report_next < autoinput_report_n && frame_counter >= autoinput_report_vbl[autoinput_report_next]) {
			uint64_t t = gettime();
			autoinput_report_next++;
			perf_report();
			vtl_skip(gettime() - t);
		}
	}
	while (autoinput_dump_next < autoinput_dump_n && frame_counter >= autoinput_dump_vbl[autoinput_dump_next]) {
		uint64_t t = gettime();
		g_perf.vram_dumped = 1;
		perf_vram_dump(perf_dump_tag(autoinput_dump_next++));
		perf_report();     /* a scheduled dump marks the moment of interest: report the counters now, not 1800 presents later */
		vtl_skip(gettime() - t);
	}
	{	/* "shotbench <vblank>": the screenshot grid's page load, timed once a boot (StatePic.cpp) */
		extern unsigned autoinput_shotbench_vbl;
		void shot_bench(void);
		static int shotbench_done;
		if (!shotbench_done && autoinput_shotbench_vbl && frame_counter >= autoinput_shotbench_vbl) {
			uint64_t t = gettime();
			shotbench_done = 1;
			shot_bench();
			vtl_skip(gettime() - t);
		}
	}
	{	/* "smbdrop <vblank>": the share's socket shut down at the first vblank from then on with a request in flight
		 * (at most 120 vblanks later, then anyway), once a game (test smb_reconnect) */
		extern unsigned autoinput_smbdrop_vbl;
		if (autoinput_smbdrop_vbl && frame_counter >= autoinput_smbdrop_vbl) {
			unsigned v = autoinput_smbdrop_vbl;
			if (smb2dev_drop(v, (unsigned)frame_counter, frame_counter >= v + 120))
				autoinput_smbdrop_vbl = 0;
		}
	}
}

void perf_present_tick(unsigned long long present_us)
{
	g_perf.present_frames++;
#if PERF_PROF_PMC
	perf_pmc_read();
#endif
#if PERF_PROF_TRACE
	if (g_perf.pt_armed && !g_perf.pt_printed && g_perf.present_frames - g_perf.pt_start_present >= 16)
		perf_trace_flush();
#endif
	g_perf.present_us += present_us;
	/* The full audio ring is no longer written here: rewriting atrace.log in the middle of a game took one
	 * vblank 70-120 ms on the Wii (formatting the lines plus ~40 ms of card writes), longer than the sound
	 * queue, so every debug run had one gap of its own making ("dryev:" 2026-12-15: gpu=71-116 sdw=30-47 ms
	 * once per game, Spyro, FF7 and CTR). The ring stops filling when full; perf_report writes it, at the
	 * game's end at the latest (and before a fatal stop). */
	/* the play build: no 1 MB card write in the middle of a game */
	if (!PERF_PLAY && !g_perf.vram_dumped && g_perf.vblanks >= PERF_VRAM_DUMP_VBLANK && !autoinput_dump_n) {
		g_perf.vram_dumped = 1;
		perf_vram_dump("");
	}
	if ((g_perf.present_frames % PERF_REPORT_EVERY_FRAMES) == 0)
		perf_report();
}

/* The idle menu presents nothing through a GPU backend, so perf_present_tick() never runs
 * and the menu counters would only reach the log when a game starts. Report on the menu's
 * own frame count instead, once per PERF_REPORT_EVERY_FRAMES draws. */
void perf_menu_tick(void)
{
	if (g_perf.menu_frames && (g_perf.menu_frames % PERF_REPORT_EVERY_FRAMES) == 0)
		perf_report();
}

/* Kept outside g_perf: perf_reset() clears that at every game start, and this happens once,
 * at boot (a chained run printed 0) */
static unsigned long long menu_init_us;

void perf_menu_init_us(unsigned long long us)
{
	menu_init_us = us;
}


/* Labels for the irq_fires[] histogram, in PSXINT_* order (r3000a.h). Kept as
 * a local table rather than including r3000a.h here, which would drag the
 * emulator core into every file that profiles. lightrec.c static-asserts that
 * the array is large enough; if an event is ever inserted mid-enum, this list
 * needs the same edit. */
static const char *perf_irq_name(unsigned i)
{
	static const char * const names[] = {
		"sio", "cdr", "cdread", "gpudma", "mdecoutdma", "spudma",
		"gpubusy", "mdecindma", "gpuotcdma", "cdrdma", "newdrc",
		"rcnt", "cdrlid", "cdrplay", "spu_update", "spu_irq",
		"lightgun"
	};
	return (i < sizeof(names) / sizeof(names[0])) ? names[i] : "?";
}

static const char *const share_cause[4] = { "miss", "near", "far", "sub" };   /* why smb2dev.c fetched a block */
static unsigned share_t0;   /* when the first traced request was sent: "+ms" counts from it */

/* "#n": the request's number, which a stall names; lat: issue to reply; ev: the block it took
 * (-, T read from, U never read from); re: it fetched again a block evicted that long before;
 * ru/rt: blocks held, never read from / read from */
static int share_trace_line(FILE *f, unsigned i)
{
	smb2dev_trace_t tr;

	if (!smb2dev_trace(i, &tr))
		return 0;
	fprintf(f, "smbtr: #%u +%ums sec=%llu len=%u %s pend=%u lat=%ums ev=%c re=%ums ru=%u rt=%u\n", i,
		tr.ms - share_t0, tr.off / 2352, tr.len, share_cause[tr.cause & 3], tr.pend,
		tr.lat_ms ? tr.lat_ms - 1 : 0, "-TU"[tr.evict % 3], tr.refetch_ms ? tr.refetch_ms - 1 : 0,
		tr.ready_untouched, tr.ready_touched);
	return 1;
}

/* A stretch the drive's next sector was not there; it names the request it waited on (#n, its cause, how long
 * that had been out) and the cache then */
static int share_stall_line(FILE *f, unsigned i)
{
	smb2dev_stall_t st;

	if (!smb2dev_stall(i, &st))
		return 0;
	fprintf(f, "smbstall: +%ums dur=%ums sec=%llu %s req=#%d %s age=%ums pend=%u ru=%u rt=%u ahead=%u+%u xa=%u\n",
		st.ms - share_t0, st.dur_ms, st.off / 2352, st.blk ? "block" : "none",
		st.req < 4096 ? (int)st.req : -1, share_cause[st.cause & 3], st.age_ms, st.pend,
		st.ready_untouched, st.ready_touched, st.ahead_ready, st.ahead_pend, st.xa);
	return 1;
}

/* A list's lines from *done on, in log entries of 200 lines (about 20 KB), each written before the next is made. */
static void share_list(int (*line)(FILE *, unsigned), unsigned *done)
{
	int more = 1;

	while (more) {
		unsigned n;
		FILE *f = perf_log_open();
		if (!f)
			return;
		for (n = 0; n < 200 && (more = line(f, *done)); n++)
			(*done)++;
		perf_log_close(f);
		log_sync();
	}
}

/* The game's requests to the share and its stalls. Not in perf_report(): a report is one entry of the log writer, which
 * 700 requests filled, so the lines after them were lost; and writing 100 KB to the card disturbs the game measured. */
void perf_share_lists(void)
{
	static unsigned traced, stalled;
	FILE *f;

	share_list(share_trace_line, &traced);
	share_list(share_stall_line, &stalled);
	if ((smb2dev_trace_dropped() || smb2dev_stall_dropped()) && (f = perf_log_open())) {
		if (smb2dev_trace_dropped())
			fprintf(f, "smbtr: stopped, %u later requests are not listed\n", smb2dev_trace_dropped());
		if (smb2dev_stall_dropped())
			fprintf(f, "smbstall: stopped, %u later stalls are not listed\n", smb2dev_stall_dropped());
		perf_log_close(f);
	}
}

void perf_report(void)
{
	char line[160];
	FILE *f;

	perf_sample_mem();

	f = perf_log_open();
	if (f) {
		uint32_t mem1_kb = SYS_GetArena1Size() >> 10;
		uint32_t m2used = gx_mem2_used() >> 10;
		uint32_t m2tot = gx_mem2_total() >> 10;

		fprintf(f, "--- perf frames=%lu ---\n", (unsigned long)g_perf.present_frames);
#if PERF_PROF_ACHIEVEMENTS
		fprintf(f, "achperf: calls=%u total_us=%llu max_us=%llu vsig=%u toast_draws=%u toast_idle=%u toast_us=%llu toast_max_us=%llu\n",
			(unsigned)g_perf.achievement_frames,
			(unsigned long long)ticks_to_microsecs(g_perf.achievement_ticks),
			(unsigned long long)ticks_to_microsecs(g_perf.achievement_max_ticks), PERF_PROF_VSIG,
			(unsigned)g_perf.toast_draws, (unsigned)g_perf.toast_idle,
			(unsigned long long)ticks_to_microsecs(g_perf.toast_ticks),
			(unsigned long long)ticks_to_microsecs(g_perf.toast_max_ticks));
#endif
		{
			char when[32];
			perf_datetime(when, sizeof when);
			fprintf(f, "time: %s\n", when);
		}
		{
			extern uint32_t dwActFixes; extern char CdromId[10];
			fprintf(f, "fixes: dwActFixes=%08lx cdrom=%s", (unsigned long)dwActFixes, CdromId);
			if (g_perf.hack_dc2)   /* where the hack still fires, and on what (GAME_HACKS.md) */
				fprintf(f, " dc2_drop=%lu at=%lu,%lu", (unsigned long)g_perf.hack_dc2,
					(unsigned long)g_perf.hack_dc2_x, (unsigned long)g_perf.hack_dc2_y);
			fprintf(f, "\n");
		}
		if (boot_exe >= 0)   /* the boot files' first reads (boot_sector above; scripts/bios_intro.py) */
			fprintf(f, "boot: cnf=%d exe=%d cnf_vbl=%u exe_vbl=%u exe_end_vbl=%u exe_sectors=%u\n", boot_cnf, boot_exe,
				boot_cnf_vbl, boot_exe_vbl, boot_exe_end_vbl, boot_exe_n);
		{
			extern u32 lightrec_inv_clamped, lightrec_inv_clamp_addr, lightrec_inv_clamp_len;   /* deps/lightrec */
			extern u32 lightrec_inv_all_n, lightrec_inv_all_kb;
			fprintf(f, "cpu: slices=%lu int=%lu cpu_us=%llu jit_full=%lu jit_part=%lu interp_fb=%lu hle=%lu exc=%lu inv_clamped=%lu last=%08lx+%lu"
				" inv_all=%lu inv_all_kb=%lu\n",
				(unsigned long)g_perf.jit_slices, (unsigned long)g_perf.int_slices,
				(unsigned long long)ticks_to_microsecs(g_perf.cpu_ticks),
				(unsigned long)g_perf.jit_resets_full,
				(unsigned long)g_perf.jit_resets_partial,
				(unsigned long)g_perf.jit_interp_fallbacks,
				(unsigned long)g_perf.jit_hle, (unsigned long)g_perf.jit_exceptions,
				(unsigned long)lightrec_inv_clamped, (unsigned long)lightrec_inv_clamp_addr,
				(unsigned long)lightrec_inv_clamp_len,
				(unsigned long)lightrec_inv_all_n, (unsigned long)lightrec_inv_all_kb);
		}
		/* The live LWP threads (libogc2 allows LWP_MAX_THREADS, 16): their count and, for
		 * each, its entry function, priority and state -- a count that grows from one chained
		 * game to the next is a leak (the CD read-ahead failed to start late in a 16-game
		 * chain, 2026-09-30); powerpc-eabi-addr2line -f -e the ELF names the entries. */
		{
#if WS_LIBOGC3
			/* libogc v3: the thread list is tuxedo's s_firstThread chain (thread.c). Its
			 * entries are not kept, so each shows the thread's saved PC, priority and state
			 * instead of the entry function; the idle thread (priority KTHR_MIN_PRIO+1) is
			 * listed too. No object-table free count exists, so there is none on this line. */
			extern KThread *s_firstThread;
			KThread *t;
			unsigned live = 0;
			char tl[16 * 24] = "";
			for (t = s_firstThread; t; t = t->next) {
				live++;
				if (live <= 16)   /* the field holds 16; the count does not stop at it */
					snprintf(tl + strlen(tl), sizeof tl - strlen(tl), " %08x@%u/%x",
						(unsigned)t->ctx.pc, (unsigned)t->prio, (unsigned)t->state);
			}
			fprintf(f, "threads: live=%u |%s\n", live, tl);
#else
			extern lwp_objinfo _lwp_thr_objects;
			unsigned i, live = 0;
			char tl[16 * 24] = "";
			for (i = 0; i < _lwp_thr_objects.max_nodes; i++) {
				lwp_cntrl *t = (lwp_cntrl *)_lwp_thr_objects.local_table[i];
				if (!t)
					continue;
				live++;
				snprintf(tl + strlen(tl), sizeof tl - strlen(tl), " %08x@%u/%x",
					(unsigned)t->entry, (unsigned)t->cur_prio, (unsigned)t->cur_state);
			}
			fprintf(f, "threads: live=%u of %u free=%u |%s\n", live, (unsigned)_lwp_thr_objects.max_nodes,
				(unsigned)_lwp_thr_objects.inactives_cnt, tl);
#endif
		}
		/* Lightrec compiling (deps/lightrec/lightrec.c): new blocks decoded and optimized
		 * (pre) and blocks turned into PowerPC code; a game that loads new code stalls on it */
		{
			extern unsigned long long lightrec_jit_ticks, lightrec_jit_pre_ticks;
			extern unsigned int lightrec_jit_blocks, lightrec_jit_pre_blocks;
			fprintf(f, "jit: pre_blocks=%u pre_us=%llu blocks=%u gen_us=%llu\n",
				lightrec_jit_pre_blocks, (unsigned long long)ticks_to_microsecs(lightrec_jit_pre_ticks),
				lightrec_jit_blocks,
				(unsigned long long)ticks_to_microsecs(lightrec_jit_ticks - lightrec_jit_pre_ticks));
		}
		{   /* lightrec_compile_block's parts (deps/lightrec/lightrec.c lightrec_cprof) */
			extern unsigned long long lightrec_cprof[4];
			fprintf(f, "jitparts: new_state_us=%llu nodes_us=%llu emit_code_us=%llu tail_us=%llu\n",
				(unsigned long long)ticks_to_microsecs(lightrec_cprof[0]),
				(unsigned long long)ticks_to_microsecs(lightrec_cprof[1]),
				(unsigned long long)ticks_to_microsecs(lightrec_cprof[2]),
				(unsigned long long)ticks_to_microsecs(lightrec_cprof[3]));
		}
		{   /* the emitted code's checksum: equal in two runs = the same code was generated */
			extern unsigned int lightrec_code_sum, lightrec_code_bytes, lightrec_code_shape;
			extern unsigned int lightrec_code_fails, lightrec_code_reruns;
			/* the code zones (deps/lightrec/lightrec.c cz_advance, issue #83): zone changes,
			 * the blocks and KB of code they freed, how much of that had been entered since
			 * the mark before (what gets compiled again), the cold marks, and the compiles
			 * whose code went to another zone for want of a big enough piece */
			extern unsigned int lightrec_cz_moves, lightrec_cz_blocks, lightrec_cz_bytes,
				lightrec_cz_hot, lightrec_cold_marks, lightrec_cz_spills;
			fprintf(f, "jitcode: bytes=%u sum=%08x shape=%08x cleans=%u fails=%u reruns=%u "
				"zmoves=%u zblocks=%u zkb=%u zhot_kb=%u marks=%u zspills=%u\n",
				lightrec_code_bytes, lightrec_code_sum, lightrec_code_shape,
				lightrec_code_cleans, lightrec_code_fails, lightrec_code_reruns,
				lightrec_cz_moves, lightrec_cz_blocks, lightrec_cz_bytes >> 10,
				lightrec_cz_hot >> 10, lightrec_cold_marks, lightrec_cz_spills);
		}
		{   /* the background compiler (deps/lightrec/lightrec.c jitq): stall_us is the
		     * emulator's wait at install points (also in jit:), thread_us the thread's work;
		     * realfull = allocations that failed with room left by the count (not
		     * guest-predictable: should stay 0) */
			extern unsigned int lightrec_jitq_delay, lightrec_jitq_queue_at;
			extern unsigned int lightrec_jitq_queued, lightrec_jitq_installed, lightrec_jitq_stalls,
				lightrec_jitq_cancels, lightrec_jitq_errs, lightrec_jitq_stale, lightrec_jitq_full,
				lightrec_jitq_pend_peak, lightrec_jitq_realfull, lightrec_code_fits, lightrec_jitq_cnow;
			extern unsigned long long lightrec_jitq_stall_ticks, lightrec_jitq_thread_ticks, lightrec_jitq_cnow_ticks;
			fprintf(f, "jitq: delay=%u queue_at=%u queued=%u installed=%u stalls=%u stall_us=%llu "
				"thread_us=%llu cancels=%u errs=%u stale=%u full=%u pend_peak=%u realfull=%u fits=%u cnow=%u cnow_us=%llu\n",
				lightrec_jitq_delay, lightrec_jitq_queue_at, lightrec_jitq_queued,
				lightrec_jitq_installed, lightrec_jitq_stalls,
				(unsigned long long)ticks_to_microsecs(lightrec_jitq_stall_ticks),
				(unsigned long long)ticks_to_microsecs(lightrec_jitq_thread_ticks),
				lightrec_jitq_cancels, lightrec_jitq_errs, lightrec_jitq_stale, lightrec_jitq_full,
				lightrec_jitq_pend_peak, lightrec_jitq_realfull, lightrec_code_fits,
				lightrec_jitq_cnow, (unsigned long long)ticks_to_microsecs(lightrec_jitq_cnow_ticks));
		}
		{   /* the code buffer when the last clean began (deps/lightrec/lightrec.c) */
			extern unsigned int lightrec_full_free, lightrec_full_pieces, lightrec_full_largest,
				lightrec_full_ask;
			fprintf(f, "jitfull: free=%u pieces=%u largest=%u ask=%u\n", lightrec_full_free,
				lightrec_full_pieces, lightrec_full_largest, lightrec_full_ask);
		}
#if PERF_PROF_HPROF
		hprof_report(f);
#endif
		{   /* _jit_optimize's passes (deps/lightning/lib/lightning.c lightning_opt_ticks) */
			extern unsigned long long lightning_opt_ticks[10];
			static const char *nm[10] = { "thread", "labels", "split", "setup", "follow",
				"patch", "simplify", "store", "refollow", "final" };
			extern unsigned int lightning_saves, lightning_patch_nodes;
			int k;
			fprintf(f, "lopt:");
			for (k = 0; k < 10; k++)
				fprintf(f, " %s=%llu", nm[k], (unsigned long long)ticks_to_microsecs(lightning_opt_ticks[k]));
			fprintf(f, " | saves=%u nodes=%u\n", lightning_saves, lightning_patch_nodes);
		}
		{   /* Lightning's node-pool allocation (deps/lightning/lib/lightning.c new_pool) */
			extern unsigned long long lightning_pool_ticks;
			extern unsigned int lightning_pools;
			fprintf(f, "lpool: pool_us=%llu pools=%u\n",
				(unsigned long long)ticks_to_microsecs(lightning_pool_ticks), lightning_pools);
		}
		{   /* GNU Lightning's own stages inside gen_us (deps/lightning/lib/lightning.c) */
			extern unsigned long long lightning_prof_ticks[3];
			extern unsigned int lightning_prof_emits, lightning_prof_blocks;
			fprintf(f, "lightning: blocks=%u optimize_us=%llu size_us=%llu emit_us=%llu emits=%u\n",
				lightning_prof_blocks,
				(unsigned long long)ticks_to_microsecs(lightning_prof_ticks[0]),
				(unsigned long long)ticks_to_microsecs(lightning_prof_ticks[1]),
				(unsigned long long)ticks_to_microsecs(lightning_prof_ticks[2]),
				lightning_prof_emits);
		}
		{   /* the lazy emit-time liveness and the self-check (deps/lightning/lib/lightning.c) */
			extern unsigned int lightning_opts, lightning_emit_nodes, lightning_lazy_replayed,
				lightning_get_regs, lightning_verify_blocks, lightning_verify_bad,
				lightning_verify_control_bad, lightning_verify_opt_bad;
			fprintf(f, "lightning2: opts=%u emit_nodes=%u lazy_replayed=%u syncs=%u verify=%u bad=%u control_bad=%u opt_bad=%u\n",
				lightning_opts, lightning_emit_nodes, lightning_lazy_replayed, lightning_get_regs,
				lightning_verify_blocks, lightning_verify_bad, lightning_verify_control_bad, lightning_verify_opt_bad);
		}
		/* LimiterWait=1 (src/plugins/gpu/soft/oldGpuFps.c): how the sleeping wait behaved */
		fprintf(f, "limitwait: sleeps=%lu sleep_us=%llu over_max_us=%llu overs=%lu\n",
			(unsigned long)g_perf.limit_sleeps,
			(unsigned long long)ticks_to_microsecs(g_perf.limit_sleep_ticks),
			(unsigned long long)ticks_to_microsecs(g_perf.limit_over_max),
			(unsigned long)g_perf.limit_overs);
		fprintf(f, "wall: wall_us=%llu vblanks=%lu pal=%lu nested=%lu\n",
			(unsigned long long)ticks_to_microsecs(gettime() - g_perf.wall_start_ticks),
			(unsigned long)g_perf.vblanks,
			(unsigned long)g_perf.psx_pal,
			(unsigned long)g_perf.jit_nested);
		fprintf(f, "inside: limit_us=%llu limit=%lu target=%lu spu_us=%llu spu=%lu out_us=%llu out=%lu hw_us=%llu hw=%lu hw_gpu_us=%llu hw_gpu=%lu\n",
			(unsigned long long)ticks_to_microsecs(g_perf.limit_ticks),
			(unsigned long)g_perf.limit_calls,
			(unsigned long)g_perf.limit_target,
			(unsigned long long)ticks_to_microsecs(g_perf.spu_ticks),
			(unsigned long)g_perf.spu_calls,
			(unsigned long long)ticks_to_microsecs(g_perf.out_ticks),
			(unsigned long)g_perf.out_calls,
			(unsigned long long)ticks_to_microsecs(g_perf.hw_ticks),
			(unsigned long)g_perf.hw_calls,
			(unsigned long long)ticks_to_microsecs(g_perf.hw_gpu_ticks),
			(unsigned long)g_perf.hw_gpu_calls);
		fprintf(f, "slicecost: sched_us=%llu jit_us=%llu post_us=%llu exit_norm=%lu exit_irq=%lu\n",
			(unsigned long long)ticks_to_microsecs(g_perf.slice_sched_ticks),
			(unsigned long long)ticks_to_microsecs(g_perf.slice_jit_ticks),
			(unsigned long long)ticks_to_microsecs(g_perf.slice_post_ticks),
			(unsigned long)g_perf.exit_normal,
			(unsigned long)g_perf.exit_check_irq);
		if (g_perf.softcall_runs || g_perf.softcall_steps)
			fprintf(f, "softcall: runs=%lu steps=%lu escapes=%lu run_escapes=%lu hle_exits=%lu\n",
				(unsigned long)g_perf.softcall_runs, (unsigned long)g_perf.softcall_steps,
				(unsigned long)g_perf.softcall_escapes,
				(unsigned long)g_perf.softcall_run_escapes,
				(unsigned long)g_perf.softcall_hle_exits);
		if (g_perf.card_async_reads || g_perf.card_async_writes || g_perf.card_done_wait || g_perf.card_done_vint)
			fprintf(f, "card: async_reads=%lu async_writes=%lu done_wait=%lu done_vint=%lu\n",
				(unsigned long)g_perf.card_async_reads, (unsigned long)g_perf.card_async_writes,
				(unsigned long)g_perf.card_done_wait, (unsigned long)g_perf.card_done_vint);
		if (g_perf.jit_nested)
			fprintf(f, "nested: n=%lu sched_us=%llu jit_us=%llu limit_us=%llu\n",
				(unsigned long)g_perf.jit_nested,
				(unsigned long long)ticks_to_microsecs(g_perf.slice_nested_sched_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.slice_nested_jit_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.slice_nested_limit_ticks));
		fprintf(f, "slice: cycles=%llu avg=%lu tiny=%lu\n",
			g_perf.slice_cycles,
			(unsigned long)(g_perf.jit_slices
				? g_perf.slice_cycles / g_perf.jit_slices : 0),
			(unsigned long)g_perf.slice_tiny);
		fprintf(f, "irq:");
		{
			unsigned i;
			for (i = 0; i < PERF_IRQ_SLOTS; i++)
				if (g_perf.irq_fires[i])
					fprintf(f, " %s=%lu", perf_irq_name(i),
						(unsigned long)g_perf.irq_fires[i]);
		}
		fprintf(f, "\n");
		/* the time each event's callback took (lightrec.c irq_test), exceptions it raised
		 * included: what the scheduler's share of wall is made of */
		fprintf(f, "irqus:");
		{
			unsigned i;
			for (i = 0; i < PERF_IRQ_SLOTS; i++)
				if (g_perf.irq_ticks[i])
					fprintf(f, " %s=%llu", perf_irq_name(i),
						(unsigned long long)ticks_to_microsecs(g_perf.irq_ticks[i]));
			fprintf(f, " line_exc=%llu\n", (unsigned long long)ticks_to_microsecs(g_perf.irq_line_ticks));
		{
			/* PSXINT_RCNT split (psxcounters.c): every hblank-block fire. */
			unsigned long long rcu_tot = g_perf.rcu_loop_ticks + g_perf.rcu_base_ticks + g_perf.rcu_set_ticks;
			fprintf(f, "rcntsplit: fires=%lu base_fires=%lu loop_fires=%lu loop_us=%llu base_us=%llu set_us=%llu sum_hot_us=%llu"
				" | vblank_us=%llu frame_us=%llu sched_us=%llu\n",
				(unsigned long)g_perf.irq_fires[PSXINT_RCNT],
				(unsigned long)g_perf.rcu_base_fires,
				(unsigned long)g_perf.rcu_loop_fires,
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_loop_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_base_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_set_ticks),
				(unsigned long long)ticks_to_microsecs(rcu_tot),
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_vblank_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_frame_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_sched_ticks));
			fprintf(f, "lace: flush_us=%llu limit_us=%llu flip_us=%llu vbpre_us=%llu vbsys_us=%llu\n",
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_lace_flush_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_lace_limit_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_lace_flip_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_vbpre_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.rcu_vbsys_ticks));
		}
		}
		fprintf(f, "ram: mem1_free_kb=%lu mem2=%lu/%luKB peak=%luKB fails=%lu null_read=%lu heap_ok=%u\n",
			(unsigned long)mem1_kb, (unsigned long)m2used, (unsigned long)m2tot,
			(unsigned long)g_perf.mem2_peak_kb, (unsigned long)g_perf.mem2_alloc_fails,
			(unsigned long)g_perf.mem_null_read, (unsigned)gx_mem2_check());
		{
			/* MEM2 below and above the heap, and the JIT's code: what the fixed reserves and
			 * the Lightrec buffer are really used for (Docs/reference/system/MEMORY_MAP.md). arena2 = libogc's
			 * own allocations from the 2 MB kept for it below the heap (SYS_AllocArena2MemLo
			 * moves Arena2Lo up); top_gap = from the heap's end to IOS's top. */
			extern unsigned int lightrec_get_mem_usage(int type);   /* deps/lightrec memmanager.c */
			static unsigned code_peak_kb, mem1_min_kb = ~0u;
			unsigned code_kb = lightrec_get_mem_usage(0) >> 10;   /* MEM_FOR_CODE */
			unsigned a2lo = (unsigned)SYS_GetArena2Lo(), a2hi = (unsigned)SYS_GetArena2Hi();
			unsigned base = (unsigned)NEW_MEM2_LO;
			if (code_kb > code_peak_kb) code_peak_kb = code_kb;
			if (mem1_kb < mem1_min_kb) mem1_min_kb = mem1_kb;
			/* Lightrec's own heap use by kind (memmanager.h: 1 the MIPS copies, 2 the IR, 3 its
			 * structures and jitq jobs) and newlib's malloc in use: MEM1's consumers in a game */
			struct mallinfo mi = mallinfo();
			fprintf(f, "mem2map: arena2_used_kb=%u of %u ios_hi=%08x heap_end_gap_kb=%u ipc=%08x-%08x | lightrec_code_kb=%u peak=%u of %u | mem1_min_kb=%u"
				" | lr_mips_kb=%u lr_ir_kb=%u lr_state_kb=%u malloc_used_kb=%u malloc_arena_kb=%u\n",
				(a2lo - base) >> 10, (a2hi - base) >> 10, (unsigned)gx_mem2_ios_hi,
				(unsigned)((gx_mem2_ios_hi - (a2hi + gx_mem2_total())) >> 10),
				*(unsigned *)0x80003130, *(unsigned *)0x80003134,
				code_kb, code_peak_kb, (unsigned)(LIGHTREC_CODE_SIZE >> 10), mem1_min_kb,
				lightrec_get_mem_usage(1) >> 10, lightrec_get_mem_usage(2) >> 10, lightrec_get_mem_usage(3) >> 10,
				(unsigned)(mi.uordblks >> 10), (unsigned)(mi.arena >> 10));
			{	/* Lightrec's bounded memory (deps/lightrec/lightrec.c LIGHTREC_DYN_MAX, in MEM2) */
				extern unsigned int lightrec_mem_cleans, lightrec_dyn_peak, lightrec_dyn_usage(void), lr_pool_fallbacks, lr_pool_calls;
				extern unsigned long long lr_pool_ticks;
				fprintf(f, "lrmem: dyn_kb=%u peak_kb=%u of %u cleans=%u fallbacks=%u pool_calls=%u pool_us=%llu\n", lightrec_dyn_usage() >> 10,
					lightrec_dyn_peak >> 10, 3072u, lightrec_mem_cleans, lr_pool_fallbacks, lr_pool_calls,
					(unsigned long long)ticks_to_microsecs(lr_pool_ticks));
			}
		}
		{
			extern void ogx_tex_mem(unsigned *n, unsigned *data_kb, unsigned *semi_kb);
			unsigned tn, tkb, skb;
			ogx_tex_mem(&tn, &tkb, &skb);
			extern unsigned ogx_fail_n, ogx_fail_data_kb, ogx_fail_semi_kb, ogx_fail_mem2_kb, ogx_fail_want;
			fprintf(f, "texmem: live=%u data_kb=%u semi_kb=%u flushes=%lu | atfail: live=%u data_kb=%u semi_kb=%u mem2_kb=%u want=%u | subcache max=%lu wraps=%lu\n",
				tn, tkb, skb, (unsigned long)g_perf.ogx_tex_flush,
				ogx_fail_n, ogx_fail_data_kb, ogx_fail_semi_kb, ogx_fail_mem2_kb, ogx_fail_want,
				(unsigned long)g_perf.subcache_max, (unsigned long)g_perf.subcache_wraps);
		}
		fprintf(f, "gpu: tex_hit=%lu miss=%lu resets=%lu loads=%lu bytes=%llu batches=%lu\n",
			(unsigned long)g_perf.gx_tex_hits, (unsigned long)g_perf.gx_tex_misses,
			(unsigned long)g_perf.gx_tex_resets, (unsigned long)g_perf.gx_tex_loads,
			g_perf.gx_tex_bytes, (unsigned long)g_perf.gx_batches);
		fprintf(f, "gpu: drawdone=%lu dd_skip=%lu drawdone_us=%llu convert_us=%llu present_us=%llu"
			" efb_dd_us=%llu gp_lag_us=%llu gp_lag_n=%lu gp_lag_max_us=%llu\n",
			(unsigned long)g_perf.gx_drawdone, (unsigned long)g_perf.gx_drawdone_skip, g_perf.gx_drawdone_us,
			g_perf.gx_convert_us, g_perf.present_us, (unsigned long long)ticks_to_microsecs(g_perf.gx_efb_dd_ticks),
			(unsigned long long)ticks_to_microsecs(g_perf.pres_gp_lag_ticks), (unsigned long)g_perf.pres_gp_lag_n,
			(unsigned long long)ticks_to_microsecs(g_perf.pres_gp_lag_max_ticks));
		fprintf(f, "texk: conv_us=%llu conv=%lu texels=%llu tile_us=%llu tile=%lu mdec_us=%llu mdec=%lu\n",
			(unsigned long long)ticks_to_microsecs(g_perf.ogx_conv_ticks), (unsigned long)g_perf.ogx_conv_calls,
			g_perf.ogx_conv_texels,
			(unsigned long long)ticks_to_microsecs(g_perf.ogx_tile_ticks), (unsigned long)g_perf.ogx_tile_calls,
			(unsigned long long)ticks_to_microsecs(g_perf.mdec_ticks), (unsigned long)g_perf.mdec_calls);
		fprintf(f, "ogx: gc=%lu sub_new=%lu sub_hit=%lu skip=%lu unaligned=%lu oob=%lu\n",
			(unsigned long)g_perf.ogx_gc, (unsigned long)g_perf.ogx_sub_new,
			(unsigned long)g_perf.ogx_sub_hit, (unsigned long)g_perf.ogx_skip,
			(unsigned long)g_perf.ogx_unaligned, (unsigned long)g_perf.ogx_oob_upload);
		fprintf(f, "ogxskip: b1=%lu b2=%lu op_empty=%lu op_semi=%lu mask2=%lu zcap=%lu\n",
			(unsigned long)g_perf.ogx_skip_b1, (unsigned long)g_perf.ogx_skip_b2,
			(unsigned long)g_perf.ogx_skip_op_empty, (unsigned long)g_perf.ogx_skip_op_semi,
			(unsigned long)g_perf.ogx_mask_2pass, (unsigned long)g_perf.efb_zcap);
		fprintf(f, "ogxupl: semi=%lu opaque=%lu mismatch=%lu\n",
			(unsigned long)g_perf.ogx_upl_semi, (unsigned long)g_perf.ogx_upl_opaque,
			(unsigned long)g_perf.ogx_upl_mismatch);
		fprintf(f, "ogxgeom: coord_rej=%lu\n", (unsigned long)g_perf.ogx_coord_rej);
		fprintf(f, "efbloss: upl_calls=%lu upl_done=%lu | pres: total=%lu clear=%lu inflight_skip=%lu | mirror: loads=%lu used=%lu\n",
			(unsigned long)g_perf.upl_calls, (unsigned long)g_perf.upl_done,
			(unsigned long)g_perf.pres_total, (unsigned long)g_perf.pres_clear,
			(unsigned long)g_perf.pres_skipped,
			(unsigned long)g_perf.upl_partial_calls, (unsigned long)g_perf.upl_partial_used);
		fprintf(f, "mirror: set=%lu geom_restarts=%lu first_diff_word=%lu off=%lu,%lu,%lu,%lu,%lu,%lu,%lu\n",
			(unsigned long)g_perf.mirror_set, (unsigned long)g_perf.mirror_geom_restarts,
			(unsigned long)g_perf.mirror_diff_word,
			(unsigned long)g_perf.mirror_off[1], (unsigned long)g_perf.mirror_off[2],
			(unsigned long)g_perf.mirror_off[3], (unsigned long)g_perf.mirror_off[4],
			(unsigned long)g_perf.mirror_off[5], (unsigned long)g_perf.mirror_off[6],
			(unsigned long)g_perf.mirror_off[7]);
		fprintf(f, "fskip: frames=%lu cmds=%lu guard=%lu presents=%lu\n",
			(unsigned long)g_perf.fskip_frames, (unsigned long)g_perf.fskip_cmds,
			(unsigned long)g_perf.fskip_guard, (unsigned long)g_perf.pres_total);
		fprintf(f, "gpulist: loops=%lu\n", (unsigned long)g_perf.gpu_list_loops);
		fprintf(f, "lod: mag=%llu l0=%llu l1=%llu l2=%llu aniso2=%llu\n",
			g_perf.lod_px[0], g_perf.lod_px[1], g_perf.lod_px[2], g_perf.lod_px[3], g_perf.lod_px[4]);
		fprintf(f, "uplret: dis=%lu skip=%lu rgb24=%lu px1=%lu unseen=%lu il_early=%lu front_enter=%lu\n",
			(unsigned long)g_perf.upl_r_dis, (unsigned long)g_perf.upl_r_skip,
			(unsigned long)g_perf.upl_r_rgb24, (unsigned long)g_perf.upl_r_1px,
			(unsigned long)g_perf.upl_unseen, (unsigned long)g_perf.upl_il_early,
			(unsigned long)g_perf.front_enter);
		{
			int k, j;
			for (k = 0; k < 2 && g_perf.upl_st_n; k++) {
				fprintf(f, "uplst%d:", k);
				for (j = 0; j < 22; j++) fprintf(f, " %ld", (long)g_perf.upl_st[k][j]);
				fprintf(f, "\n");
			}
		}
		{   /* where the PSX CPU was at each vblank, most frequent first: pc=count */
			int k, j, used[16] = { 0 };
			fprintf(f, "pcs:");
			for (k = 0; k < 8; k++) {
				int best = -1;
				for (j = 0; j < 16; j++)
					if (!used[j] && pcs[j].n && (best < 0 || pcs[j].n > pcs[best].n)) best = j;
				if (best < 0) break;
				used[best] = 1;
				fprintf(f, " %08lx=%lu", (unsigned long)pcs[best].pc, (unsigned long)pcs[best].n);
			}
			fprintf(f, "\n");
		}
		fprintf(f, "offsoft: prims=%lu rejected=%lu inside=%lu | pad: startpoll=%lu update=%lu ai_calls=%lu rumble=%lu/%lu ambiguous=%lu\n",
			(unsigned long)g_perf.off_soft_prims, (unsigned long)g_perf.off_soft_rejected,
			(unsigned long)g_perf.off_soft_inside,
			(unsigned long)g_perf.pad_startpoll, (unsigned long)g_perf.pad_update, (unsigned long)g_perf.ai_calls,
			(unsigned long)g_perf.rumble_on, (unsigned long)g_perf.rumble_off,
			(unsigned long)g_perf.ai_ambiguous);
		{
			unsigned k;
			if (g_perf.mtap_full[0] | g_perf.mtap_single[0] | g_perf.mtap_full[1] | g_perf.mtap_single[1])
				for (k = 0; k < 2; k++)
					fprintf(f, "mtap: port=%u full=%lu single=%lu tap0=%lu tap1=%lu addr=%lu/%lu/%lu/%lu empty=%lu short=%lu hle=%lu\n", k + 1,
						(unsigned long)g_perf.mtap_full[k], (unsigned long)g_perf.mtap_single[k],
						(unsigned long)g_perf.mtap_tap[k][0], (unsigned long)g_perf.mtap_tap[k][1],
						(unsigned long)g_perf.mtap_addr[k][0], (unsigned long)g_perf.mtap_addr[k][1],
						(unsigned long)g_perf.mtap_addr[k][2], (unsigned long)g_perf.mtap_addr[k][3],
						(unsigned long)g_perf.mtap_empty[k], (unsigned long)g_perf.mtap_short[k],
						(unsigned long)g_perf.hle_padpoll[k]);
			fprintf(f, "padproto:");
			for (k = 0; k < 16; k++)
				if (g_perf.pad_cmd[k])
					fprintf(f, " %02x=%lu", 0x40 + k, (unsigned long)g_perf.pad_cmd[k]);
			fprintf(f, " | press id=%02x len=%u bytes=", g_perf.pad_press_id, g_perf.pad_press_len);
			for (k = 0; k < 8; k++)
				fprintf(f, "%02x", g_perf.pad_press[k]);
			fprintf(f, "\n");
		}
		{
			extern char padType[10];
			fprintf(f, "sio: write8=%lu start=%lu ctrl16=%lu read8=%lu irq=%lu padtype0=%d\n",
				(unsigned long)g_perf.sio_write8, (unsigned long)g_perf.sio_start, (unsigned long)g_perf.sio_ctrl16,
				(unsigned long)g_perf.sio_read8, (unsigned long)g_perf.sio_irq, (int)padType[0]);
		}
		fprintf(f, "ogxoff: prims=%lu tex=%lu off_roi=%lu fills=%lu fills_off=%lu va=%lu va_roi=%lu\n",
			(unsigned long)g_perf.ogx_off_prim, (unsigned long)g_perf.ogx_off_prim_tex,
			(unsigned long)g_perf.ogx_off_roi,
			(unsigned long)g_perf.ogx_fill_all, (unsigned long)g_perf.ogx_fill_off,
			(unsigned long)g_perf.ogx_va_all, (unsigned long)g_perf.ogx_va_roi);
		{
			unsigned k;
			for (k = 0; k < g_perf.ogx_va_n && k < 8; k++)
				fprintf(f, "ogxva: rect=(%d,%d)-(%d,%d)\n",
					g_perf.ogx_va[k].x0, g_perf.ogx_va[k].y0, g_perf.ogx_va[k].x1, g_perf.ogx_va[k].y1);
		}
		{
			unsigned k;
			for (k = 0; k < g_perf.ogx_op_n && k < 8; k++)
				fprintf(f, "ogxop: kind=%u tex=%u rect=(%d,%d)-(%d,%d) color=%04x\n",
					g_perf.ogx_op[k].kind, g_perf.ogx_op[k].tex,
					g_perf.ogx_op[k].x0, g_perf.ogx_op[k].y0, g_perf.ogx_op[k].x1, g_perf.ogx_op[k].y1,
					g_perf.ogx_op[k].color);
		}
		{
			unsigned k;
			for (k = 0; k < g_perf.ai_n; k++)
				fprintf(f, "autoinput: vblank=%lu mask=%04x at_present=%lu\n", (unsigned long)g_perf.ai_ev[k].vbl, g_perf.ai_ev[k].mask, (unsigned long)g_perf.ai_ev[k].present);
			/* what the script scheduled, so a missing dump can be told from a missing script */
			fprintf(f, "autosched: dump=%d dumped=%d trace=%d atrace=%u\n", autoinput_dump_n,
				autoinput_dump_next, autoinput_trace_n, autoinput_atrace_vbl);
		}
		if (g_perf.pt_armed) {
			unsigned k;
			fprintf(f, "ptrace: armed_at_present=%lu vblank=%lu prims/semi/fills per present:", (unsigned long)g_perf.pt_start_present, (unsigned long)g_perf.pt_start_vblank);
			/* cmd legend: 02 fill, E3/E4 draw area start/end (x,y), E5 draw offset, F5 display address (x,y),
			 * F6 horizontal range (x1,x2), F7 vertical range (y1,y2), F8 display mode (raw in col) */
			for (k = 0; k < 16; k++) fprintf(f, " %u/%u/%u", g_perf.pt_prims[k], g_perf.pt_semi[k], g_perf.pt_fills[k]);
			fprintf(f, "\n");
			for (k = 0; k < g_perf.pt_n; k++)
				fprintf(f, "pt: +%u cmd=%02x %s%s%s%s abr=%u col=%06lx (%d,%d)-(%d,%d)\n",
					g_perf.pt[k].present, g_perf.pt[k].cmd,
					(g_perf.pt[k].flags & 1) ? "S" : "-", (g_perf.pt[k].flags & 2) ? "T" : "-",
					(g_perf.pt[k].flags & 4) ? "Q" : "-", (g_perf.pt[k].flags & 8) ? "G" : "-",
					g_perf.pt[k].abr, (unsigned long)g_perf.pt[k].color,
					g_perf.pt[k].x0, g_perf.pt[k].y0, g_perf.pt[k].x1, g_perf.pt[k].y1);
		}
		fprintf(f, "ogxeq: n=%lu mism=%lu hole=%lu\n",
			(unsigned long)g_perf.ogx_eq_n, (unsigned long)g_perf.ogx_eq_mism, (unsigned long)g_perf.ogx_eq_hole);
		{
			unsigned k;
			for (k = 0; k < g_perf.ogx_eq_r && k < 8; k++)
				fprintf(f, "ogxeqr: tex=%u mode=%u page=%u clut=%04x nv=%u psx_uv=(%u,%u) gx_xy=(%u,%u) exp=%04x got=%04x\n",
					g_perf.ogx_eq[k].texid, g_perf.ogx_eq[k].mode, g_perf.ogx_eq[k].page, g_perf.ogx_eq[k].clut,
					g_perf.ogx_eq[k].nv, g_perf.ogx_eq[k].pu, g_perf.ogx_eq[k].pv, g_perf.ogx_eq[k].x, g_perf.ogx_eq[k].y,
					g_perf.ogx_eq[k].exp, g_perf.ogx_eq[k].got);
		}
		fprintf(f, "ogxdraw: ft=%lu gt=%lu uni_ft=%lu uni_gt=%lu vram_wr=%lu inval=%lu\n",
			(unsigned long)g_perf.ogx_draw_ft, (unsigned long)g_perf.ogx_draw_gt,
			(unsigned long)g_perf.ogx_uni_ft, (unsigned long)g_perf.ogx_uni_gt,
			(unsigned long)g_perf.ogx_vram_wr, (unsigned long)g_perf.ogx_inval);
		{
			unsigned k;
			for (k = 0; k < g_perf.ogx_ud_n && k < 8; k++)
				fprintf(f, "ogxud: gt=%u nv=%u mode=%u page=%u clut=%04x tex=%u %ux%u semi=%u texel=%04x uv1024=(%u,%u)(%u,%u)(%u,%u)(%u,%u)\n",
					g_perf.ogx_ud[k].gt, g_perf.ogx_ud[k].nv, g_perf.ogx_ud[k].mode, g_perf.ogx_ud[k].page, g_perf.ogx_ud[k].clut, g_perf.ogx_ud[k].texid,
					g_perf.ogx_ud[k].w, g_perf.ogx_ud[k].h, g_perf.ogx_ud[k].semi, g_perf.ogx_ud[k].texel,
					g_perf.ogx_ud[k].u[0], g_perf.ogx_ud[k].v[0], g_perf.ogx_ud[k].u[1], g_perf.ogx_ud[k].v[1],
					g_perf.ogx_ud[k].u[2], g_perf.ogx_ud[k].v[2], g_perf.ogx_ud[k].u[3], g_perf.ogx_ud[k].v[3]);
		}
		{
			unsigned k;
			for (k = 0; k < g_perf.ogx_mm_n && k < 8; k++)
				fprintf(f, "ogxmm: tex=%ux%u rect=%u,%u %ux%u glblend=%u semitrans=%u\n",
					g_perf.ogx_mm[k].w, g_perf.ogx_mm[k].h, g_perf.ogx_mm[k].x, g_perf.ogx_mm[k].y,
					g_perf.ogx_mm[k].dw, g_perf.ogx_mm[k].dh, g_perf.ogx_mm[k].blend, g_perf.ogx_mm[k].semi);
		}
		fprintf(f, "image: %s\n", cdrIsoImageInfo());
		fprintf(f, "cd: reads=%lu bytes=%llu seq=%lu rand=%lu worst_us=%lu total_us=%llu idle_skips=%lu idle_cycles=%llu gpu_idle_skips=%lu gpu_idle_cycles=%llu\n",
			(unsigned long)g_perf.cd_reads, g_perf.cd_bytes,
			(unsigned long)g_perf.cd_seq, (unsigned long)g_perf.cd_rand,
			(unsigned long)g_perf.io_worst_us, g_perf.io_total_us,
			(unsigned long)g_perf.cd_idle_skips, g_perf.cd_idle_cycles,
			(unsigned long)g_perf.gpu_idle_skips, g_perf.gpu_idle_cycles);
		fprintf(f, "sd: rd=%lu sec=%llu us=%llu worst_us=%lu bg=%lu bg_us=%llu"
			" h=%lu/%lu/%lu/%lu/%lu wr=%lu wsec=%llu wus=%llu wworst_us=%lu\n",
			(unsigned long)g_perf.sd_rd, g_perf.sd_rd_sec, g_perf.sd_rd_us,
			(unsigned long)g_perf.sd_rd_worst_us, (unsigned long)g_perf.sd_rd_bg, g_perf.sd_rd_bg_us,
			(unsigned long)g_perf.sd_rd_hist[0], (unsigned long)g_perf.sd_rd_hist[1],
			(unsigned long)g_perf.sd_rd_hist[2], (unsigned long)g_perf.sd_rd_hist[3],
			(unsigned long)g_perf.sd_rd_hist[4], (unsigned long)g_perf.sd_wr, g_perf.sd_wr_sec,
			g_perf.sd_wr_us, (unsigned long)g_perf.sd_wr_worst_us);
		{   /* the share (fileBrowser/smb2dev.c): this game's part of the running totals */
			static smb2dev_stats_t last;
			static unsigned err_game, err_before;   /* last_error: only one of this game, not an earlier one's */
			smb2dev_stats_t now;
			smb2dev_stats(&now);
			if (err_game != perf_games) {
				err_game = perf_games;
				err_before = last.errors;
			}
			fprintf(f, "smb: req=%u bytes=%llu us=%llu waits=%u req_us=%llu inflight_max=%u"
				" pump_polls=%u pump_poll_us=%llu hits=%u reconnects=%u polls=%u poll_us=%llu"
				" recvs=%u recv_us=%llu recv_bytes=%llu sends=%u send_us=%llu last_error=\"%s\"\n",
				now.requests - last.requests, now.bytes - last.bytes, now.us - last.us,
				now.waits - last.waits, now.req_us - last.req_us, now.inflight_max,
				now.pump_polls - last.pump_polls, now.pump_poll_us - last.pump_poll_us,
				now.cache_hits - last.cache_hits, now.reconnects - last.reconnects,
				now.polls - last.polls, now.poll_us - last.poll_us, now.recvs - last.recvs,
				now.recv_us - last.recv_us, now.recv_bytes - last.recv_bytes,
				now.sends - last.sends, now.send_us - last.send_us,
				now.errors != err_before ? smb2dev_error() : "");
			smb2dev_bench_report(f);
			fprintf(f, "smbsend: n=%u avg_us=%u max_us=%u hist=%u/%u/%u/%u/%u/%u\n", now.sendw_n - last.sendw_n,
				now.sendw_n - last.sendw_n ? (unsigned)((now.sendw_us - last.sendw_us) / (now.sendw_n - last.sendw_n)) : 0,
				now.sendw_max_us, now.sendw_hist[0] - last.sendw_hist[0], now.sendw_hist[1] - last.sendw_hist[1],
				now.sendw_hist[2] - last.sendw_hist[2], now.sendw_hist[3] - last.sendw_hist[3],
				now.sendw_hist[4] - last.sendw_hist[4], now.sendw_hist[5] - last.sendw_hist[5]);
			fprintf(f, "smbrd: small=%u small_waits=%u small_us=%llu big=%u big_waits=%u big_us=%llu"
				" jumps=%u subfile_req_bytes=%llu\n",
				now.sm_reads - last.sm_reads, now.sm_waits - last.sm_waits, now.sm_us - last.sm_us,
				now.big_reads - last.big_reads, now.big_waits - last.big_waits, now.big_us - last.big_us,
				now.jumps - last.jumps, now.sm_req_bytes - last.sm_req_bytes);
			{
				unsigned k;
				smb2dev_trace_t first;

				if (!share_t0 && smb2dev_trace(0, &first))
					share_t0 = first.ms;
				for (k = 0; k < 4; k++)
					fprintf(f, "smbwhy: %s req=%u bytes=%llu waste=%llu us=%llu\n", share_cause[k],
						now.c_req[k] - last.c_req[k], now.c_bytes[k] - last.c_bytes[k],
						now.c_waste[k] - last.c_waste[k], now.c_us[k] - last.c_us[k]);
				{
					unsigned calls[1], wo[4], co[4], mx[2];
					smb2dev_cread_time(calls, wo, co, mx);
					fprintf(f, "smbcread: calls=%u lock_over2/5/20/50=%u/%u/%u/%u lock_max=%uus call_over2/5/20/50=%u/%u/%u/%u call_max=%uus\n",
						calls[0], wo[0], wo[1], wo[2], wo[3], mx[0], co[0], co[1], co[2], co[3], mx[1]);
				}
				{	/* lockev: each cread / pump service that held the emulation thread or the lock for 10 ms and more */
					static unsigned le_done;
					smb2dev_lockev_t le;
					for (; smb2dev_lockev(le_done, &le); le_done++)
						fprintf(f, "lockev: %c end=+%ums wait=%ums hold=%ums\n", le.kind, le.end_ms - share_t0, le.wait_ms, le.hold_ms);
				}
				{	/* gapev: the emulation thread did not feed the audio output for 30 ms and more */
					static unsigned gp_done;
					for (; gp_done < gapev_n; gp_done++)
						fprintf(f, "gapev: end=+%ums dur=%ums\n", gapev[gp_done].end_ms - share_t0, gapev[gp_done].ms);
				}
				{	/* silev: each audible silence (g guest XA ring, h host output), its end and length, on the smbstall clock */
					static unsigned sv_done;
					for (; sv_done < silev_n; sv_done++)
						fprintf(f, "silev: %c end=+%ums dur=%ums\n", silev[sv_done].host ? 'h' : 'g',
							silev[sv_done].end_ms - share_t0, silev[sv_done].ms);
				}
			}
			last = now;
		}
		fprintf(f, "tvmode: calls=%lu w=%lu h=%lu range=%lu-%lu height=%lu double=%lu\n",
			(unsigned long)g_perf.tv_calls, (unsigned long)g_perf.tv_w, (unsigned long)g_perf.tv_h,
			(unsigned long)g_perf.tv_y0, (unsigned long)g_perf.tv_y1,
			(unsigned long)g_perf.tv_height, (unsigned long)g_perf.tv_double);
		{
			unsigned k;
			for (k = 0; k < g_perf.tv_calls && k < 8; k++)
				fprintf(f, "tvlog: %ux%u at vblank %u\n", g_perf.tv_log[k][0],
					g_perf.tv_log[k][1], g_perf.tv_log[k][2]);
		}
		{	/* what the VI scans now: its first 32 registers (0xCC002000) and the XFB the
			 * 'xfb' dump reads, so a TV-only symptom can be told from an XFB one
			 * (Docs/guide/GX_QUALITY.md, AA) */
			extern u32 *xfb[3];
			volatile u16 *vi = (volatile u16 *)0xCC002000;
			unsigned k;
			fprintf(f, "vireg: cur=%08x front=%08x |", (unsigned)MEM_VIRTUAL_TO_PHYSICAL(VIDEO_GetCurrentFramebuffer()),
				(unsigned)MEM_VIRTUAL_TO_PHYSICAL(xfb[2]));
			for (k = 0; k < 32; k++)
				fprintf(f, " %04x", vi[k]);
			fprintf(f, "\n");
		}
		fprintf(f, "cdpf: hit=%lu miss=%lu reads=%lu bmiss=%lu miss_us=%llu miss_worst=%lu"
			" bmiss_us=%llu bmiss_worst=%lu slow1=%lu slow4=%lu slow50=%lu slow100=%lu slow200=%lu\n",
			(unsigned long)g_perf.cd_pf_hit, (unsigned long)g_perf.cd_pf_miss,
			(unsigned long)g_perf.cd_pf_reads, (unsigned long)g_perf.cd_pf_bmiss,
			g_perf.cd_pf_miss_us, (unsigned long)g_perf.cd_pf_miss_worst_us,
			g_perf.cd_pf_bmiss_us, (unsigned long)g_perf.cd_pf_bmiss_worst_us,
			(unsigned long)g_perf.cd_slow1, (unsigned long)g_perf.cd_slow4,
			(unsigned long)g_perf.cd_slow50, (unsigned long)g_perf.cd_slow100, (unsigned long)g_perf.cd_slow200);
		fprintf(f, "cdsub: ahead=%lu own=%lu waits=%lu\n", (unsigned long)g_perf.cd_sub_ahead,
			(unsigned long)g_perf.cd_sub_reads, (unsigned long)g_perf.cd_sub_waits);
		fprintf(f, "cardwatch: looks=%lu\n", (unsigned long)g_perf.card_looks);   /* 0 in a game */
		evr_report(f, "cdslow", &cdslow, NULL);   /* vbl:sector:ms, since the last report */
		fprintf(f, "cdda: sectors=%lu nonzero=%lu\n",
			(unsigned long)g_perf.cdda_sectors, (unsigned long)g_perf.cdda_nonzero);
		fprintf(f, "cddefer: reads=%lu steps=%lu fallbacks=%lu\n",
			(unsigned long)g_perf.cd_defer_reads, (unsigned long)g_perf.cd_defer_steps,
			(unsigned long)g_perf.cd_defer_fallbacks);
		fprintf(f, "chd: hit=%lu miss=%lu err=%lu chd_us=%llu\n",
			(unsigned long)g_perf.chd_hit, (unsigned long)g_perf.chd_miss,
			(unsigned long)g_perf.chd_err, g_perf.chd_us);
		fprintf(f, "xa: sectors=%lu starts=%lu fed=%lu trunc=%lu fill_min=%lu fill_max=%lu freq=%lu stereo=%lu dt_min=%lu dt_max=%lu filtered=%lu\n",
			(unsigned long)g_perf.xa_sectors, (unsigned long)g_perf.xa_starts, (unsigned long)g_perf.xa_fed,
			(unsigned long)g_perf.xa_trunc, (unsigned long)g_perf.xa_fill_min, (unsigned long)g_perf.xa_fill_max,
			(unsigned long)g_perf.xa_freq, (unsigned long)g_perf.xa_stereo,
			(unsigned long)g_perf.xa_dt_min, (unsigned long)g_perf.xa_dt_max, (unsigned long)g_perf.xa_filtered);
		fprintf(f, "xamix: mix=%lu hold=%lu gaps=%lu gap_calls=%lu gap_samples=%lu | spu: ns=%lu pulls=%lu busy=%lu desync=%lu aev=%lu | out: dry=%lu drop=%lu dry_runs=%lu dry_max=%lu\n",
			(unsigned long)g_perf.xa_mix, (unsigned long)g_perf.xa_hold, (unsigned long)g_perf.xa_gaps,
			(unsigned long)g_perf.xa_gap_calls, (unsigned long)g_perf.xa_gap_samples,
			(unsigned long)g_perf.spu_ns, (unsigned long)g_perf.spu_pulls, (unsigned long)g_perf.spu_busy,
			(unsigned long)g_perf.spu_desync, (unsigned long)g_perf.aev_n,
			(unsigned long)g_perf.out_dry, (unsigned long)g_perf.out_drop,
			(unsigned long)g_perf.out_dry_runs, (unsigned long)g_perf.out_dry_run_max);
		{   /* audible silences during an XA stream, >= SILENCE_MIN_MS: classes 20-49/50-99/100-249/250-999/1000+ ms */
			unsigned h, k, n[2] = { 0, 0 };
			for (h = 0; h < 2; h++)
				for (k = 0; k < 5; k++)
					n[h] += g_perf.silence[h][k];
			fprintf(f, "silence: min_ms=%u total=%u guest=%u host=%u guest_hist=%u/%u/%u/%u/%u host_hist=%u/%u/%u/%u/%u\n",
				SILENCE_MIN_MS, n[0] + n[1], n[0], n[1],
				g_perf.silence[0][0], g_perf.silence[0][1], g_perf.silence[0][2], g_perf.silence[0][3], g_perf.silence[0][4],
				g_perf.silence[1][0], g_perf.silence[1][1], g_perf.silence[1][2], g_perf.silence[1][3], g_perf.silence[1][4]);
		}
		evr_report(f, "adrop", &adrop, "gh");   /* vbl:ms:g|h, since the last report */
		fprintf(f, "rate: ppm=%ld i=%ld min=%ld max=%ld occ_min=%lu occ_max=%lu occ_avg=%lu updates=%lu sat=%lu changes=%lu prefill=%lu | limit: debt_max=%lu debt_drops=%lu\n",
			(long)g_perf.rate_ppm_now, (long)g_perf.rate_i_now, (long)g_perf.rate_ppm_min, (long)g_perf.rate_ppm_max,
			(unsigned long)g_perf.rate_occ_min, (unsigned long)g_perf.rate_occ_max,
			(unsigned long)(g_perf.rate_updates ? g_perf.rate_occ_sum / g_perf.rate_updates : 0),
			(unsigned long)g_perf.rate_updates, (unsigned long)g_perf.rate_sat, (unsigned long)g_perf.rate_changes,
			(unsigned long)g_perf.rate_prefill, (unsigned long)g_perf.limit_debt_max, (unsigned long)g_perf.limit_debt_drops);
		{   /* output latency: the occupancy the rate control saw, in ms, and the underruns (AESND/SDL stretches of silence after the start-up fill) */
			unsigned long hz = g_perf.rate_hz ? g_perf.rate_hz : 48000;
			unsigned long avg = g_perf.lat_n ? (unsigned long)(g_perf.lat_sum / g_perf.lat_n) : 0;
			fprintf(f, "alat: ms_min=%lu ms_avg=%lu ms_max=%lu hz=%lu underruns=%lu dry_frames=%lu dry_run_max_ms=%lu\n",
				(unsigned long)g_perf.lat_min * 1000 / hz, avg * 1000 / hz, (unsigned long)g_perf.lat_max * 1000 / hz, hz,
				(unsigned long)g_perf.out_dry_runs, (unsigned long)g_perf.out_dry, (unsigned long)g_perf.out_dry_run_max / 48);
		}
		dryev_print(f);
		fprintf(f, "save: states=%lu save_us=%llu loads=%lu load_us=%llu bytes=%lu fails=%lu mcd=%lu mcd_us=%llu mcd_fails=%lu loadbar_draws=%lu mcd_queued=%lu\n",
			(unsigned long)g_perf.state_saves, g_perf.state_save_us,
			(unsigned long)g_perf.state_loads, g_perf.state_load_us,
			(unsigned long)g_perf.state_bytes, (unsigned long)g_perf.state_fails,
			(unsigned long)g_perf.mcd_saves, g_perf.mcd_save_us,
			(unsigned long)g_perf.mcd_fails, (unsigned long)g_perf.loadbar_draws, (unsigned long)g_perf.mcd_queued);
		if(g_netwait_old_us)
			fprintf(f, "netwait: old_us=%llu old_wakes=%lu new_us=%llu new_wakes=%lu\n",
				g_netwait_old_us, g_netwait_old_wakes,
				g_netwait_new_us, g_netwait_new_wakes);
		#if PERF_PROF_BIOS
		perf_report_bios(f);
		#endif
		if (g_perf.mdec_blocks)
			fprintf(f, "mdec: blocks=%lu dconly=%lu rl_us=%llu yuv_us=%llu\n",
				(unsigned long)g_perf.mdec_blocks, (unsigned long)g_perf.mdec_dconly,
				g_perf.mdec_rl_us, g_perf.mdec_yuv_us);
		{
			/* What each PlayStation port ended up as, and which physical controllers the
			 * drivers found. Without this an assignment can only be judged from whether a
			 * game happens to poll a port. */
			extern char padType[10], padAssign[10];
			int p;
			fprintf(f, "ports:");
			for (p = 0; p < 10; p++)
				fprintf(f, " %d:%d/%d", p, padType[p], padAssign[p]);
			fprintf(f, " | avail");
			for (p = 0; p < num_controller_t; p++) {
				const controller_t *c = controller_ts[p];
				fprintf(f, " %c=%d%d%d%d", c->identifier,
					c->available[0], c->available[1],
					c->available[2], c->available[3]);
			}
			fprintf(f, "\n");
		}
		{
			const perf_carry_t *c = &g_carry;
			int k;
			fprintf(f, "carry: fc=%lu", (unsigned long)c->frame_counter);
			for (k = 0; k < 3; k++)
				fprintf(f, " rc%d=%lx/%lx/%lu/%lu", k, (unsigned long)c->rcnt[k][0],
					(unsigned long)c->rcnt[k][1], (unsigned long)c->rcnt[k][2], (unsigned long)c->rcnt[k][3]);
			fprintf(f, " spu=%lu/%lu/%04lx/%06lx/%08lx sio=%04lx/%04lx/%lu/%lu pad1=%lu/%c gc=%lx av=%lu"
				" | rcntfire=%lu,%lu,%lu,%lu\n",
				(unsigned long)c->spu[0], (unsigned long)c->spu[1], (unsigned long)c->spu[2],
				(unsigned long)c->spu[3], (unsigned long)c->spu[4],
				(unsigned long)c->sio[0], (unsigned long)c->sio[1], (unsigned long)c->sio[2],
				(unsigned long)c->sio[3],
				(unsigned long)c->pad[0], c->pad[1] ? (char)c->pad[1] : '-',
				(unsigned long)c->pad[2], (unsigned long)c->pad[3],
				(unsigned long)g_perf.rcnt_fire[0], (unsigned long)g_perf.rcnt_fire[1],
				(unsigned long)g_perf.rcnt_fire[2], (unsigned long)g_perf.rcnt_fire[4]);
		}
		#if PERF_PROF_GPUSPLIT
		if (g_perf.gpu_prim_calls || g_perf.gpu_vram_words)
			fprintf(f, "gpusplit: parse_us=%llu vram_us=%llu vram_words=%lu "
				"off_us=%llu off=%lu prim_us=%llu prims=%lu\n",
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_parse_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_vram_ticks),
				(unsigned long)g_perf.gpu_vram_words,
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_off_ticks),
				(unsigned long)g_perf.gpu_off_calls,
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_prim_ticks),
				(unsigned long)g_perf.gpu_prim_calls);
		if (g_perf.gpu_gp1_calls || g_perf.gpu_read_calls)
			fprintf(f, "gpuregs: gp1_us=%llu gp1=%lu read_us=%llu reads=%lu\n",
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_gp1_ticks),
				(unsigned long)g_perf.gpu_gp1_calls,
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_read_ticks),
				(unsigned long)g_perf.gpu_read_calls);
		if (g_perf.gpu_gp1_calls)
			fprintf(f, "gpuflip: geom_us=%llu present_us=%llu presents=%lu\n",
				(unsigned long long)ticks_to_microsecs(g_perf.flip_geom_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.flip_present_ticks),
				(unsigned long)g_perf.flip_presents);
		if (g_perf.pres_uploads || g_perf.pres_vout_ticks)
			fprintf(f, "gpupres: upload_us=%llu uploads=%lu prep_us=%llu capture_us=%llu vout_us=%llu sync_us=%llu efbcap_us=%llu efbcap=%lu\n",
				(unsigned long long)ticks_to_microsecs(g_perf.pres_upload_ticks),
				(unsigned long)g_perf.pres_uploads,
				(unsigned long long)ticks_to_microsecs(g_perf.pres_prep_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.pres_capture_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.pres_vout_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.pres_sync_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.efb_cap_ticks),
				(unsigned long)g_perf.efb_cap_calls);
			fprintf(f, "efbcapby: other=%lu read=%lu offsoft=%lu ext=%lu presupl=%lu c0=%lu move=%lu tex=%lu mini=%lu\n",
				(unsigned long)g_perf.efb_cap_by[0], (unsigned long)g_perf.efb_cap_by[1],
				(unsigned long)g_perf.efb_cap_by[2], (unsigned long)g_perf.efb_cap_by[3],
				(unsigned long)g_perf.efb_cap_by[4], (unsigned long)g_perf.efb_cap_by[5],
				(unsigned long)g_perf.efb_cap_by[6], (unsigned long)g_perf.efb_cap_by[7],
				(unsigned long)g_perf.efb_mini_calls);
			fprintf(f, "efblive: x=%d y=%d w=%d h=%d drawy=%d-%d switches=%lu\n",
				g_perf.efb_live_geom[0], g_perf.efb_live_geom[1], g_perf.efb_live_geom[2],
				g_perf.efb_live_geom[3], g_perf.efb_live_geom[4], g_perf.efb_live_geom[5],
				(unsigned long)g_perf.efb_live_changes);
			fprintf(f, "efbmini: other=%lu read=%lu offsoft=%lu ext=%lu presupl=%lu c0=%lu move=%lu tex=%lu | area<=4=%lu <=16=%lu <=64=%lu <=256=%lu <=4096=%lu more=%lu\n",
				(unsigned long)g_perf.efb_mini_by[0], (unsigned long)g_perf.efb_mini_by[1],
				(unsigned long)g_perf.efb_mini_by[2], (unsigned long)g_perf.efb_mini_by[3],
				(unsigned long)g_perf.efb_mini_by[4], (unsigned long)g_perf.efb_mini_by[5],
				(unsigned long)g_perf.efb_mini_by[6], (unsigned long)g_perf.efb_mini_by[7],
				(unsigned long)g_perf.efb_mini_area[0], (unsigned long)g_perf.efb_mini_area[1],
				(unsigned long)g_perf.efb_mini_area[2], (unsigned long)g_perf.efb_mini_area[3],
				(unsigned long)g_perf.efb_mini_area[4], (unsigned long)g_perf.efb_mini_area[5]);
			fprintf(f, "efbminitime: whole_us=%llu fullwait_us=%llu queue_us=%llu drawdone_us=%llu\n",
				ticks_to_microsecs(g_perf.efb_mini_ticks[0]), ticks_to_microsecs(g_perf.efb_mini_ticks[1]),
				ticks_to_microsecs(g_perf.efb_mini_ticks[2]), ticks_to_microsecs(g_perf.efb_mini_ticks[3]));
			fprintf(f, "texsel: search_us=%llu compress_us=%llu compresses=%lu load_us=%llu loads=%lu\n",
				ticks_to_microsecs(g_perf.ogx_sel_ticks[0]), ticks_to_microsecs(g_perf.ogx_sel_ticks[1]),
				(unsigned long)g_perf.ogx_sel_n[1], ticks_to_microsecs(g_perf.ogx_sel_ticks[2]),
				(unsigned long)g_perf.ogx_sel_n[2]);
			fprintf(f, "texscan: hit=%llu slot=%llu texvisits=%llu rects=%llu resets=%lu\n",
				g_perf.ogx_scan[0], g_perf.ogx_scan[1], g_perf.ogx_scan[2], g_perf.ogx_scan[3],
				(unsigned long)g_perf.ogx_scan_reset);
			fprintf(f, "efbtexrd: semi=%lu texels=%lu bit15=%lu zero=%lu\n",
				(unsigned long)g_perf.efb_texrd[0], (unsigned long)g_perf.efb_texrd[1],
				(unsigned long)g_perf.efb_texrd[2], (unsigned long)g_perf.efb_texrd[3]);
			fprintf(f, "efbexact: clear=%lu drawn=%lu unknown=%lu\n",
				(unsigned long)g_perf.efb_exact[1], (unsigned long)g_perf.efb_exact[0],
				(unsigned long)g_perf.efb_exact[2]);
			fprintf(f, "efbminimode: 4bit=%lu 8bit=%lu 15bit=%lu mode3=%lu\n",
				(unsigned long)g_perf.efb_mini_mode[0], (unsigned long)g_perf.efb_mini_mode[1],
				(unsigned long)g_perf.efb_mini_mode[2], (unsigned long)g_perf.efb_mini_mode[3]);
		{   /* the ten GP0 commands that took longest, any GPU plugin: cmd=us/calls */
			int c, k, best, used[128] = { 0 };
			fprintf(f, "gpucmd:");
			for (k = 0; k < 10; k++) {
				best = -1;
				for (c = 0; c < 128; c++)
					if (!used[c] && g_perf.gpu_cmd_calls[c] &&
					    (best < 0 || g_perf.gpu_cmd_ticks[c] > g_perf.gpu_cmd_ticks[best]))
						best = c;
				if (best < 0) break;
				used[best] = 1;
				fprintf(f, " %02x=%llu/%lu", best,
					(unsigned long long)ticks_to_microsecs(g_perf.gpu_cmd_ticks[best]),
					(unsigned long)g_perf.gpu_cmd_calls[best]);
			}
			fprintf(f, "\n");
		}
		if (g_perf.gpu_prim_calls) {
			static const char *const cls[8] = {
				"misc", "poly", "line", "rect", "vv", "cv", "vc", "state"
			};
			int c;
			fprintf(f, "gpuprim:");
			for (c = 0; c < 8; c++)
				if (g_perf.gpu_cls_calls[c])
					fprintf(f, " %s=%llu/%lu", cls[c],
						(unsigned long long)ticks_to_microsecs(g_perf.gpu_cls_ticks[c]),
						(unsigned long)g_perf.gpu_cls_calls[c]);
			fprintf(f, "\n");
			fprintf(f, "gpudeep: fill_gx_us=%llu fill_sw_us=%llu fill_mark_us=%llu "
				"vramfin_us=%llu vramfin=%lu inv_us=%llu inv=%lu inv_scan=%lu cwu_us=%llu\n",
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_fill_gx_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_fill_sw_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_fill_mark_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_vramfin_ticks),
				(unsigned long)g_perf.gpu_vramfin_calls,
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_inv_ticks),
				(unsigned long)g_perf.gpu_inv_calls, (unsigned long)g_perf.gpu_inv_scan,
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_cwu_ticks));
#if PERF_PROF_TEXCHECK
			{   /* the staleness oracle: cached texels that no longer match VRAM */
				unsigned k;
				fprintf(f, "texcheck: hits=%lu texels=%llu nonzero=%llu stale=%llu stale_hits=%lu\n",
					(unsigned long)g_perf.tc_hits, (unsigned long long)g_perf.tc_texels,
					(unsigned long long)g_perf.tc_nonzero,
					(unsigned long long)g_perf.tc_bad, (unsigned long)g_perf.tc_bad_hits);
				fprintf(f, "uplcheck: uploads=%lu same_content=%lu redundant=%lu area_px=%llu dirty_px=%llu\n",
					(unsigned long)g_perf.upl_checked, (unsigned long)g_perf.upl_same_content,
					(unsigned long)g_perf.upl_redundant, (unsigned long long)g_perf.upl_area_px,
					(unsigned long long)g_perf.upl_dirty_px);
				for (k = 0; k < g_perf.tc_n; k++)
					fprintf(f, "texcheckr: vbl=%lu mode=%u page=%u texel=%u,%u entry=(%u,%u)-(%u,%u) want=%04x got=%04x\n",
						(unsigned long)g_perf.tc_s[k].vbl, g_perf.tc_s[k].mode, g_perf.tc_s[k].page,
						g_perf.tc_s[k].u, g_perf.tc_s[k].v, g_perf.tc_s[k].x1, g_perf.tc_s[k].y1,
						g_perf.tc_s[k].x2, g_perf.tc_s[k].y2, g_perf.tc_s[k].exp, g_perf.tc_s[k].got);
			}
#endif
			{   /* G5: which source drops cached textures, and how much it drops */
				static const char *nm[8] = { "other", "load", "move", "fill", "prim", "efb", "soft", "7" };
				int k;
				fprintf(f, "texinv: same_loads=%lu changed_loads=%lu changed_px=%llu",
					(unsigned long)g_perf.vload_same, (unsigned long)g_perf.vload_changed,
					(unsigned long long)g_perf.vload_px_changed);
				for (k = 0; k < 8; k++)
					if (g_perf.inv_src_calls[k])
						fprintf(f, " %s=%lu/%lu/%llu", nm[k], (unsigned long)g_perf.inv_src_calls[k],
							(unsigned long)g_perf.inv_src_drop[k], (unsigned long long)g_perf.inv_src_texels[k]);
				fprintf(f, "\n");
				for (k = 0; k < (int)g_perf.inv_rect_n; k++)
					fprintf(f, "texinvr: src=%s rect=%d,%d %dx%d drops=%lu e.g. mode=%u page=%u entry=(%u,%u)-(%u,%u)\n",
						nm[g_perf.inv_rect[k].src & 7], g_perf.inv_rect[k].x, g_perf.inv_rect[k].y,
						g_perf.inv_rect[k].w, g_perf.inv_rect[k].h, (unsigned long)g_perf.inv_rect[k].n,
						g_perf.inv_rect[k].mode, g_perf.inv_rect[k].page,
						g_perf.inv_rect[k].ex1, g_perf.inv_rect[k].ey1, g_perf.inv_rect[k].ex2, g_perf.inv_rect[k].ey2);
			}
			fprintf(f, "gpudraw: ogx_us=%llu draws=%lu common_us=%llu state_us=%llu "
				"states=%lu tex_us=%llu mode_us=%llu\n",
				(unsigned long long)ticks_to_microsecs(g_perf.ogx_draw_ticks),
				(unsigned long)g_perf.ogx_draw_calls,
				(unsigned long long)ticks_to_microsecs(g_perf.ogx_common_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.ogx_state_ticks),
				(unsigned long)g_perf.ogx_state_calls,
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_tex_ticks),
				(unsigned long long)ticks_to_microsecs(g_perf.gpu_mode_ticks));
			fprintf(f, "gxcache: sets=%lu skips=%lu\n",
				(unsigned long)g_perf.ogx_state_sets, (unsigned long)g_perf.ogx_state_skips);
		}
		#endif
		#if PERF_PROF_GTE
		{
			/* Only the 22 defined functions can be reached; anything else would be an
			 * invalid CP2 instruction, which lightrec.c drops. */
			static const char *const gte_names[64] = {
				[0x01] = "RTPS",  [0x06] = "NCLIP", [0x0c] = "OP",   [0x10] = "DPCS",
				[0x11] = "INTPL", [0x12] = "MVMVA", [0x13] = "NCDS", [0x14] = "CDP",
				[0x16] = "NCDT",  [0x1b] = "NCCS",  [0x1c] = "CC",   [0x1e] = "NCS",
				[0x20] = "NCT",   [0x28] = "SQR",   [0x29] = "DCPL", [0x2a] = "DPCT",
				[0x2d] = "AVSZ3", [0x2e] = "AVSZ4", [0x30] = "RTPT", [0x3d] = "GPF",
				[0x3e] = "GPL",   [0x3f] = "NCCT",
			};
			unsigned long total = 0;
			int i, n;
			for (i = 0; i < 64; i++)
				total += g_perf.gte_calls[i];
			if (total) {
				fprintf(f, "gte: calls=%lu us=%llu |", total,
					(unsigned long long)ticks_to_microsecs(g_perf.gte_ticks));
				/* Biggest first, by selection: 64 entries, printed once. */
				for (n = 0; n < 8; n++) {
					int best = -1;
					for (i = 0; i < 64; i++)
						if (g_perf.gte_calls[i] &&
						    (best < 0 || g_perf.gte_calls[i] > g_perf.gte_calls[best]))
							best = i;
					if (best < 0)
						break;
					fprintf(f, " %s=%lu", gte_names[best] ? gte_names[best] : "?",
						(unsigned long)g_perf.gte_calls[best]);
					g_perf.gte_calls[best] = 0;   /* the report is the last reader */
				}
				fprintf(f, "\n");
			}
		}
		#endif
		#if PERF_PROF_SPU
		if (g_perf.spu_chans)
			fprintf(f, "spustage: chans=%lu adpcm_us=%llu adsr_us=%llu mix_us=%llu rvb_us=%llu\n",
				(unsigned long)g_perf.spu_chans, g_perf.spu_adpcm_us,
				g_perf.spu_adsr_us, g_perf.spu_mix_us, g_perf.spu_rvb_us);
		#endif
		#if PERF_PROF_PMC
		perf_pmc_read();
		fprintf(f, "pmc: set=%d name=%s mmcr0=%08x mmcr1=%08x pmc1=%llu pmc2=%llu pmc3=%llu pmc4=%llu\n",
			pmc_set_now, pmc_sets[pmc_set_now].name,
			(unsigned)pmc_sets[pmc_set_now].mmcr0, (unsigned)pmc_sets[pmc_set_now].mmcr1,
			(unsigned long long)g_perf.pmc[0], (unsigned long long)g_perf.pmc[1],
			(unsigned long long)g_perf.pmc[2], (unsigned long long)g_perf.pmc[3]);
		#endif
		#if PERF_PROF_GPUTIL
		perf_gputil_report(f, ticks_to_microsecs(gettime() - g_perf.wall_start_ticks));
		perf_fifo_stall_report(f);
		perf_hostirq_report(f);
		perf_memtraffic_report(f);
		#endif
		lc_report(f);
		fprintf(f, "menu: frames=%lu menu_us=%llu draw_us=%llu strings=%lu glyphs=%lu texloads=%lu\n",
			(unsigned long)g_perf.menu_frames, g_perf.menu_us, g_perf.menu_draw_us,
			(unsigned long)g_perf.menu_strings, (unsigned long)g_perf.menu_glyphs,
			(unsigned long)g_perf.menu_texloads);
		fprintf(f, "menusmall: drawn=%lu refused=%lu\n", (unsigned long)g_perf.menu_small, (unsigned long)g_perf.menu_small_no);
		fprintf(f, "menuinit: ctor_us=%llu\n", menu_init_us);
		perf_ramwatch_report(f);
		log_stats(f);
		perf_log_close(f);
	}
#if !PERF_PLAY
	log_files_dirty();   /* the files rewritten whole: by the log writer, off this thread */
	log_kick();          /* the report reaches the card at once: a run the PC kills keeps it */
#endif

#ifdef SHOW_DEBUG
	/* Mirror compact lines to overlay rows 22..29 (rows 0..21 are taken by
	 * the existing DBG_* slots; DEBUG_update ages them after 5 s). */
	snprintf(line, sizeof(line), "perf f=%lu cpu=%llums jitR=%lu/%lu fb=%lu",
		(unsigned long)g_perf.present_frames,
		(unsigned long long)ticks_to_microsecs(g_perf.cpu_ticks) / 1000,
		(unsigned long)g_perf.jit_resets_full,
		(unsigned long)g_perf.jit_resets_partial,
		(unsigned long)g_perf.jit_interp_fallbacks);
	DEBUG_print(line, 22);
	snprintf(line, sizeof(line), "gpu batch=%lu hit=%lu miss=%lu rst=%lu dd=%lu(%llums)",
		(unsigned long)g_perf.gx_batches,
		(unsigned long)g_perf.gx_tex_hits, (unsigned long)g_perf.gx_tex_misses,
		(unsigned long)g_perf.gx_tex_resets,
		(unsigned long)g_perf.gx_drawdone, g_perf.gx_drawdone_us / 1000);
	DEBUG_print(line, 23);
	snprintf(line, sizeof(line), "cd r=%lu seq=%lu chd h/m/e=%lu/%lu/%lu worst=%luus",
		(unsigned long)g_perf.cd_reads,
		(unsigned long)g_perf.cd_seq,
		(unsigned long)g_perf.chd_hit, (unsigned long)g_perf.chd_miss,
		(unsigned long)g_perf.chd_err, (unsigned long)g_perf.io_worst_us);
	DEBUG_print(line, 24);
	snprintf(line, sizeof(line), "mem2 %luKB peak %luKB fail %lu menu %lu glyphs",
		(unsigned long)(gx_mem2_used() >> 10),
		(unsigned long)g_perf.mem2_peak_kb,
		(unsigned long)g_perf.mem2_alloc_fails,
		(unsigned long)g_perf.menu_glyphs);
	DEBUG_print(line, 25);
#endif
}
#else
typedef int perf_prof_disabled_in_this_build;
#endif /* PERF_PROF */

/* outside PERF_PROF: the chain marker and lab.log use it in every build */
#include <stdio.h>
#include <time.h>

/* the wall-clock date and time, "2026-09-28 19:50:01": the Wii's clock (RTC) on a Wii, the
 * PC's in Dolphin. In every log, so a log says when its run was. */
void perf_datetime(char *buf, int size)
{
	time_t now = time(NULL);
	struct tm *t = localtime(&now);
	if (t)
		strftime(buf, size, "%Y-%m-%d %H:%M:%S", t);
	else
		snprintf(buf, size, "unknown");
}
