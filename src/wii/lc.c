/* lc.c - the locked cache's regions. The why and the rules are in lc.h; the procedure for a
 * hardware measurement is in Docs/reference/LOCKED_CACHE.md. */
#include <stdint.h>
#include <string.h>
#include <gccore.h>
#include <ogc/cache.h>
#include <ogc/lwp_watchdog.h>   /* ticks_to_microsecs */
#include "lc.h"
#include "ogc_compat.h"   /* WS_LIBOGC3 */
#include "perf_prof.h"

char lockedCache = 0;   /* the setting; all regions off until a Wii has measured them */

/* ---------------------------------------------------------------------------------------
 * THE TABLE. One line per use of the locked cache.
 *
 *   name     what perf.log calls it
 *   bytes    its size; the regions that are on are packed in this order
 *   owner    the file that uses it, and so the file with its fallback path
 *   why      the measurement that justified trying it (share of wall, 11-game chain, Dolphin)
 *   fill     fixed contents to copy in when it is laid out, or NULL for scratch
 *
 * Candidates that are not here, and why (the bench Wii's miss profile of 2026-12-12,
 * Docs/reference/LOCKED_CACHE.md): a table or state that fits here is already L1-hot, so
 * moving it can remove only the misses the L2 catches, 0.15-0.43% of wall for all code
 * together. The PSX scratchpad is under 0.07% of wall in Spyro (and needs an MMU page mapped
 * onto the locked cache); the SPU channel state, the GTE tables, Lightrec's map table and
 * the memory LUTs do not show in the miss profile at all. The two streams the profile did
 * find (the GPU's image write, the 24-bit FMV source) were tried as regions, and plain
 * dcbt/dcbz prefetch on them and on memcpy's callers was tried too: no gain on the bench
 * Wii, all removed again (LOCKED_CACHE.md, "Tried and removed").
 * --------------------------------------------------------------------------------------- */
extern const short gauss[];   /* src/plugins/dfsound/gauss_i.h, via src/plugins/dfsound/dfspu.c */

static const struct {
	const char *name;
	unsigned bytes;
	const char *owner;
	const char *why;
	const void *fill;
} lc_regions[LC_REGION_COUNT] = {
	[LC_SPU_GAUSS] = { "spu-gauss", LC_SPU_GAUSS_BYTES, "src/plugins/dfsound/dfspu.c",
		"read 4x per sample per voice; the SPU is 1.8-10.9% of wall", gauss },
	[LC_TEX_TILE]  = { "tex-tile",  LC_TEX_TILE_BYTES,  "deps/opengx/gc_gl.c",
		"tiling output; the tiling pass is 4.0% of wall in Crash Bash", NULL },
};

/* The table must fit even with every region on; a region that would not fit is a build error,
 * not a region that is silently left out. */
#define LC_SUM (LC_SPU_GAUSS_BYTES + LC_TEX_TILE_BYTES)
_Static_assert(LC_SUM <= LC_TOTAL_BYTES, "locked-cache regions exceed 16 KB");
_Static_assert(LC_REGION_COUNT == 2, "a region was added: add its size to LC_SUM above");

static void *lc_base[LC_REGION_COUNT];
static unsigned lc_active;   /* the mask in effect */
static unsigned lc_ignored;  /* the bits of the last mask asked for that name no region */

extern void SysPrintf(char *fmt, ...);

#if WS_LIBOGC3
/* libogc v3 has no LCIsEnable(). This file is the only caller of LCEnable/LCDisable,
 * so it keeps the state itself. */
static int lc_hw_on;
static int lc_hw_is_enabled(void) { return lc_hw_on; }
static void lc_hw_enable(void)    { LCEnable();  lc_hw_on = 1; }
static void lc_hw_disable(void)   { LCDisable(); lc_hw_on = 0; }
#else
#define lc_hw_is_enabled() LCIsEnable()
#define lc_hw_enable()     LCEnable()
#define lc_hw_disable()    LCDisable()
#endif

#ifdef PERF_PROF
static void lc_selftest(void);
#endif

void lc_configure(unsigned mask)
{
	unsigned off = 0;
	int r;

	if (lc_mask_ignored(mask) && lc_mask_ignored(mask) != lc_ignored)   /* once per value, not per menu return */
		SysPrintf("LockedCache=%u: bits %u name no region (0..%u), ignored\n",
			mask, lc_mask_ignored(mask), LC_MASK_ALL);
	lc_ignored = lc_mask_ignored(mask);
	mask = lc_mask_live(mask);
	lc_wait();
	memset(lc_base, 0, sizeof lc_base);
	lc_active = mask;
	if (!mask) {
		if (lc_hw_is_enabled())
			lc_hw_disable();   /* give the data cache back its 16 KB */
		return;
	}
	if (!lc_hw_is_enabled())
		lc_hw_enable();
#ifdef PERF_PROF
	{
		static int tested;
		if (!tested) {
			tested = 1;
			lc_selftest();   /* before the fills: it writes every region */
		}
	}
#endif
	for (r = 0; r < LC_REGION_COUNT; r++) {
		if (!(mask & (1u << r)))
			continue;
		lc_base[r] = (unsigned char *)LCGetBase() + off;
		off += (lc_regions[r].bytes + 31) & ~31u;
		if (lc_regions[r].fill)
			memcpy(lc_base[r], lc_regions[r].fill, lc_regions[r].bytes);
	}
}

void *lc_get(enum lc_region r)
{
	return (unsigned)r < LC_REGION_COUNT ? lc_base[r] : NULL;
}

/* ---------------------------------------------------------------------------------------
 * The DMA engine, driven directly. libogc v3.1.0's helpers are wrong (issue #38, fact
 * cpu-cache.lc.libogc310-dma-helper-defects): LCStoreBlocks puts the virtual memory address in
 * DMA_U and strips the 0xE0000000 tag from the LC address, LCLoadBlocks strips MEM2's physical
 * bit 28 (clrlwi 4), and LCQueueLength/LCQueueWait read HID2 bits 4-7, not DMAQL. The libogc2
 * build's helpers are right, but both builds use these, so there is one code path to trust.
 *
 * Register layout (Gekko/Broadway manual; Dolphin's Gekko.h UReg_DMAU/UReg_DMAL/UReg_HID2 has
 * the same fields, LSB-first bit numbers here):
 *   DMA_U (SPR 922): MEM_ADDR = bits 31-5 (the physical memory address, 32-byte aligned),
 *                    DMA_LEN_U = bits 4-0 (length in lines, upper 5 of 7 bits).
 *   DMA_L (SPR 923): LC_ADDR = bits 31-5 (the LC address with its 0xE0000000 tag),
 *                    DMA_LD = bit 4 (1: memory to LC), DMA_LEN_L = bits 3-2 (lower 2 bits),
 *                    DMA_T = bit 1 (start), DMA_F = bit 0 (flush the queue).
 *   HID2 (SPR 920):  DMAQL = bits 27-24, the number of queued transfers.
 * A length of 128 lines is encoded 0. The same encoding runs in wii-bench's hwprobe
 * (probes/hwprobe/plat.h, hp_lc_dma) on both dev Wiis (fact cpu-cache.lc.dma.queue-length.*).
 * --------------------------------------------------------------------------------------- */
#define LC_DMAU_ADDR_MASK 0x1FFFFFE0u   /* 29-bit physical address, line aligned: keeps MEM2's bit 28 */
#define LC_DMAL_ADDR_MASK 0xFFFFFFE0u   /* the LC address keeps its tag */
#define LC_DMAL_LD        0x10u
#define LC_DMAL_T         0x02u
#define LC_DMA_MAX_LINES  128

/* The queue holds 15 transfers; stay well under it rather than find out what 16 does. */
#define LC_QUEUE_LIMIT 12

#ifdef GEKKO
static inline unsigned lc_queue_len(void)
{
	unsigned hid2;
	__asm__ volatile("mfspr %0,920" : "=r"(hid2));
	return (hid2 >> 24) & 15;   /* HID2.DMAQL */
}
#else   /* the host test (tests/lc_mask_test.c) builds this file for lc_configure/lc_report: no DMA engine */
static inline unsigned lc_queue_len(void) { return 0; }
#endif

void lc_wait_queue(unsigned n)
{
	while (lc_queue_len() > n)
		;
}

/* One transfer of 1..128 lines. */
static inline void lc_dma_cmd(int load, unsigned lc, unsigned mem, unsigned lines)
{
	unsigned len = lines & 127;   /* 128 -> 0 */
	unsigned dmau = (mem & LC_DMAU_ADDR_MASK) | (len >> 2);
	unsigned dmal = (lc & LC_DMAL_ADDR_MASK) | (load ? LC_DMAL_LD : 0) | ((len & 3) << 2) | LC_DMAL_T;
#ifdef GEKKO
	__asm__ volatile("mtspr 922,%0\n\tmtspr 923,%1" : : "r"(dmau), "r"(dmal) : "memory");
#else
	(void)dmau; (void)dmal;
#endif
}

static void lc_dma(int load, void *lc, const void *mem, unsigned bytes)
{
	unsigned lines = (bytes + 31) >> 5;
	unsigned l = (unsigned)(uintptr_t)lc, m = (unsigned)(uintptr_t)mem;   /* uintptr_t: the 64-bit host test builds this too */
	while (lines) {
		unsigned n = lines > LC_DMA_MAX_LINES ? LC_DMA_MAX_LINES : lines;
		if (lc_queue_len() >= LC_QUEUE_LIMIT)
			lc_wait_queue(LC_QUEUE_LIMIT / 2);
		lc_dma_cmd(load, l, m, n);
		lines -= n;
		l += n * 32;
		m += n * 32;
	}
}

void lc_store(void *dst_main, const void *src_lc, unsigned bytes)
{
	DCInvalidateRange(dst_main, bytes);
	lc_dma(0, (void *)src_lc, dst_main, bytes);
	PERF_INC(lc_stores);
	PERF_ADD(lc_store_bytes, bytes);
}

void lc_load(void *dst_lc, const void *src_main, unsigned bytes)
{
	DCFlushRange((void *)src_main, bytes);   /* the DMA reads memory, not the cache */
	lc_dma(1, dst_lc, src_main, bytes);
	PERF_INC(lc_loads);
	PERF_ADD(lc_load_bytes, bytes);
}

void lc_wait(void)
{
#ifdef PERF_PROF
	unsigned long long t0 = perf_now_ticks();
	lc_wait_queue(0);
	PERF_ADD(lc_wait_ticks, perf_now_ticks() - t0);
#else
	lc_wait_queue(0);
#endif
}

/* ---------------------------------------------------------------------------------------
 * lc_stream (lc.h): main memory through the cache after the regions, in chunks, the DMA running
 * up to nbuf-1 chunks ahead of fn. Why: the CPU reads memory it has not touched one miss at a
 * time (~61 ns a 32-byte line in MEM1; a dcbt does not overlap: facts cpu-cache.dcbt.overlap),
 * so the old vsig loop took 3.40 ms for 2 MiB and emptied the L2 each vblank; the DMA alone moves
 * 2 MiB in 1.47 ms (1357 MiB/s) and leaves the L2 as it was.
 *
 * The DMA reads memory, not the cache, so the whole range is stored first (dcbst, dirty lines
 * written back and kept; 0.36 ms for 2 MiB) with ONE sync. Bench Wii, 2026-12-13 (perf_prof.c
 * VSIG_BENCH, vb_hw2..4): a store and sync per chunk, between transfers, ran the 2 MiB stream at
 * 3.5 ms instead of 1.47 (the stores and syncs collide with the transfers); with the hash between
 * them it came out within 0.06 ms of the one store up front, which is simpler. Chunks of 2 KiB or
 * 1 KiB, a backoff between the DMAQL polls, and fill-drain batches were no faster.
 * --------------------------------------------------------------------------------------- */
#define LC_STREAM_CHUNK_MAX 4096u   /* 128 lines: one transfer */

static void lc_stream_load(void *lc, const void *mem, unsigned bytes)
{
#ifdef GEKKO
	lc_dma(1, lc, mem, bytes);
#else   /* the host test: a DMA that completes at once */
	memcpy(lc, mem, bytes);
#endif
}

int lc_stream(const void *src, unsigned bytes, lc_stream_fn fn, void *ctx)
{
	unsigned used = lc_usage(NULL, 0), room = LC_TOTAL_BYTES - used, chunk, nbuf, n, issued, i;
	const unsigned char *s = (const unsigned char *)src;
	unsigned char *base;
	int locked = 0;

	if (((uintptr_t)src | bytes) & 31)
		return 0;
	for (chunk = LC_STREAM_CHUNK_MAX; chunk >= 1024 && room / chunk < 2; chunk >>= 1)
		;
	nbuf = room / chunk;
	if (nbuf < 2)
		return 0;
	if (!lc_hw_is_enabled()) {   /* no region on (LockedCache=0, the default): lock it for this call only (19 us) */
		lc_hw_enable();
		locked = 1;
	}
	base = (unsigned char *)LCGetBase() + used;
#ifdef GEKKO
	DCStoreRange((void *)src, bytes);   /* ends in a sync: memory holds every dirty line before a transfer reads it */
#endif
	lc_wait_queue(0);   /* a region's transfer still queued finishes first: the counts below are ours */
	n = (bytes + chunk - 1) / chunk;
	for (issued = 0; issued < n && issued < nbuf; issued++)
		lc_stream_load(base + issued * chunk, s + issued * chunk,
			issued == n - 1 ? bytes - issued * chunk : chunk);
	for (i = 0; i < n; i++) {
		unsigned len = i == n - 1 ? bytes - i * chunk : chunk;
		unsigned char *buf = base + (i % nbuf) * chunk;
		/* FIFO: chunk i is in when at most the ones after it are queued. DMAQL counts the transfer in
		 * progress: it reads 1 right after one request (fact cpu-cache.lc.dma.queue-length) */
		lc_wait_queue(issued - i - 1);
		fn(ctx, buf, len);
		if (issued < n) {   /* into the buffer fn just finished with */
			lc_stream_load(buf, s + issued * chunk, issued == n - 1 ? bytes - issued * chunk : chunk);
			issued++;
		}
	}
	if (locked)
		lc_hw_disable();
	return 1;
}

#ifdef PERF_PROF
/* Debug builds: prove the DMA once per boot, the first time the cache is locked. For each region
 * (at its offset with every region packed, before any fill): load a pattern from memory, store
 * it back to another buffer, compare. Even regions load from MEM2 and store to MEM1, odd ones
 * the reverse, so both of MEM2's directions (bit 28) are covered. The load goes out as 4
 * transfers so DMAQL has something to show. One perf.log line: "lcdma: ok|fail ...". */
#include <malloc.h>
#include "mem2_manager.h"   /* _mem2_memalign */

#define LC_TEST_BYTES 512

static int lc_test_wait(unsigned long long limit)
{
	unsigned long long t0 = perf_now_ticks();
	while (lc_queue_len()) {
		if (perf_now_ticks() - t0 > limit)
			return 0;
	}
	return 1;
}

static void lc_selftest(void)
{
	unsigned char *m1 = memalign(32, 2 * LC_TEST_BYTES);
	unsigned char *m2 = _mem2_memalign(32, 2 * LC_TEST_BYTES);
	unsigned char *lcb = (unsigned char *)LCGetBase();
	unsigned long long limit = millisecs_to_ticks(10), t0 = perf_now_ticks();
	unsigned off = 0, qpeak = 0, qend = 0, bad = 0, hid2;
	char res[160];
	int n = 0, r, i, ok = 1;
	FILE *f;

	res[0] = 0;
	if (!m1 || !m2) {
		ok = 0;
		snprintf(res, sizeof res, " no-buffers");
	}
	for (r = 0; ok && r < LC_REGION_COUNT; r++) {
		unsigned char *src = (r & 1) ? m1 : m2, *dst = (r & 1) ? m2 + LC_TEST_BYTES : m1 + LC_TEST_BYTES;
		unsigned *s = (unsigned *)src, *d = (unsigned *)dst, *c = (unsigned *)(lcb + off);
		unsigned q, wrong = 0;
		for (i = 0; i < LC_TEST_BYTES / 4; i++) {
			s[i] = 0x5A000000u ^ ((unsigned)r << 16) ^ (unsigned)i;
			d[i] = 0xDEADBEEFu;
		}
		DCFlushRange(src, LC_TEST_BYTES);
		DCFlushRange(dst, LC_TEST_BYTES);
		/* lc_dma, not lc_load/lc_store: the test stays out of the game's lc_ counters */
		for (i = 0; i < 4; i++)
			lc_dma(1, lcb + off + i * (LC_TEST_BYTES / 4), src + i * (LC_TEST_BYTES / 4), LC_TEST_BYTES / 4);
		q = lc_queue_len();
		if (q > qpeak)
			qpeak = q;
		if (!lc_test_wait(limit)) {
			ok = 0;
			n += snprintf(res + n, sizeof res - n, " %s:load-timeout", lc_regions[r].name);
			break;
		}
		for (i = 0; i < LC_TEST_BYTES / 4; i++)
			wrong += c[i] != s[i];
		DCInvalidateRange(dst, LC_TEST_BYTES);
		lc_dma(0, lcb + off, dst, LC_TEST_BYTES);
		if (!lc_test_wait(limit)) {
			ok = 0;
			n += snprintf(res + n, sizeof res - n, " %s:store-timeout", lc_regions[r].name);
			break;
		}
		DCInvalidateRange(dst, LC_TEST_BYTES);
		for (i = 0; i < LC_TEST_BYTES / 4; i++)
			wrong += d[i] != s[i];
		if (wrong)
			ok = 0;
		bad += wrong;
		if (n < (int)sizeof res)
			n += snprintf(res + n, sizeof res - n, " %s:%s>lc>%s=%s", lc_regions[r].name,
				(r & 1) ? "mem1" : "mem2", (r & 1) ? "mem2" : "mem1", wrong ? "bad" : "ok");
		off += (lc_regions[r].bytes + 31) & ~31u;
	}
	qend = lc_queue_len();
	__asm__ volatile("mfspr %0,920" : "=r"(hid2));
	if (qend)
		ok = 0;
	if ((f = perf_log_open())) {
		fprintf(f, "lcdma: %s%s qpeak=%u qend=%u bad_words=%u hid2=%08x mem1=%08x mem2=%08x us=%llu\n",
			ok ? "ok" : "fail", res, qpeak, qend, bad, hid2, (unsigned)m1, (unsigned)m2,
			(unsigned long long)ticks_to_microsecs(perf_now_ticks() - t0));
		perf_log_close(f);
	}
	free(m1);
	if (m2)
		_mem2_free(m2);
}
#endif

unsigned lc_usage(char *buf, int len)
{
	unsigned used = 0;
	int r, n = 0;
	if (len > 0)
		buf[0] = 0;
	for (r = 0; r < LC_REGION_COUNT; r++)
		if (lc_base[r]) {
			used += (lc_regions[r].bytes + 31) & ~31u;
			if (n < len)
				n += snprintf(buf + n, len - n, "%s%s", n ? ", " : "", lc_regions[r].name);
		}
	if (!used && len > 0)
		snprintf(buf, len, "off");
	return used;
}

void lc_report(FILE *f)
{
	int r;
	fprintf(f, "lc: mask=%u", lc_active);
	if (lc_ignored)
		fprintf(f, " ignored=%u", lc_ignored);
	for (r = 0; r < LC_REGION_COUNT; r++)
		if (lc_base[r])
			fprintf(f, " %s@%04x+%u", lc_regions[r].name,
				(unsigned)((unsigned char *)lc_base[r] - (unsigned char *)LCGetBase()),
				lc_regions[r].bytes);
#ifdef PERF_PROF
	fprintf(f, " | stores=%lu store_kb=%llu loads=%lu load_kb=%llu wait_us=%llu",
		(unsigned long)g_perf.lc_stores, g_perf.lc_store_bytes >> 10,
		(unsigned long)g_perf.lc_loads, g_perf.lc_load_bytes >> 10,
		(unsigned long long)ticks_to_microsecs(g_perf.lc_wait_ticks));
#endif
	fprintf(f, "\n");
}
