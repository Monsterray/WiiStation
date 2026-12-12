/* Host test: the LockedCache bits beyond the live regions (src/wii/lc.h, issue #43).
 * lc_configure() keeps lc_mask_live(v) and reports lc_mask_ignored(v) ("lc: mask=N ignored=M").
 * LockedCache=4 (the removed mdec region, scripts/chains/lc34.txt) must come out as off with 4 ignored,
 * never as a region that is on.
 *
 * Part 1: the two mask helpers over every value of the setting.
 * Part 2: src/wii/lc.c itself (built for the host against tests/host/ogc_stub, no DMA engine): lc_configure()'s
 * layout, the cache lock, its one tty line per ignored value, and lc_report()'s perf.log line.
 *   cc -Itests/host/ogc_stub -o t tests/lc_mask_test.c src/wii/lc.c && ./t SCRATCH_FILE */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "../src/wii/lc.h"

static int fails;

/* ---- the libogc stand-ins lc.c calls (tests/host/ogc_stub/ogc/cache.h) ---- */
static unsigned char lc_mem[LC_TOTAL_BYTES] __attribute__((aligned(32)));
static int hw_on, enables, disables;
void LCEnable(void) { hw_on = 1; enables++; }
void LCDisable(void) { hw_on = 0; disables++; }
int LCIsEnable(void) { return hw_on; }
void *LCGetBase(void) { return lc_mem; }
void DCFlushRange(void *p, unsigned n) { (void)p; (void)n; }
void DCInvalidateRange(void *p, unsigned n) { (void)p; (void)n; }

const short gauss[LC_SPU_GAUSS_BYTES / 2] = { 0x12, 0x34, 0x56 };   /* dfspu.c's table; the fill is checked */

static char said[256];   /* the last SysPrintf (tty) line */
static int says;
void SysPrintf(char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(said, sizeof said, fmt, ap);
	va_end(ap);
	says++;
}

static void check(unsigned v, unsigned live, unsigned ignored)
{
	if (lc_mask_live(v) != live || lc_mask_ignored(v) != ignored) {
		printf("FAIL lc_mask %u: live %u ignored %u, expected %u and %u\n",
			v, lc_mask_live(v), lc_mask_ignored(v), live, ignored);
		fails++;
	}
}

static const char *scratch;

/* lc_report()'s line, without its newline */
static const char *report(void)
{
	static char line[256];
	FILE *f = fopen(scratch, "w+");
	line[0] = 0;
	if (!f) {
		printf("FAIL lc_report: cannot open %s\n", scratch);
		fails++;
		return line;
	}
	lc_report(f);
	rewind(f);
	if (!fgets(line, sizeof line, f))
		line[0] = 0;
	fclose(f);
	line[strcspn(line, "\r\n")] = 0;
	return line;
}

/* configure LockedCache=v, then: the perf.log line, the cache lock, the number of tty lines so far */
static void configure(unsigned v, const char *want, int locked, int want_says, const char *said_has)
{
	const char *got;
	lc_configure(v);
	got = report();
	if (strcmp(got, want)) {
		printf("FAIL lc_configure(%u): lc_report \"%s\", expected \"%s\"\n", v, got, want);
		fails++;
	}
	if (hw_on != locked) {
		printf("FAIL lc_configure(%u): cache %s, expected %s\n", v, hw_on ? "locked" : "unlocked", locked ? "locked" : "unlocked");
		fails++;
	}
	if (says != want_says || (said_has && !strstr(said, said_has))) {
		printf("FAIL lc_configure(%u): %d tty lines (last \"%s\"), expected %d%s%s\n", v, says, said, want_says,
			said_has ? " with " : "", said_has ? said_has : "");
		fails++;
	}
}

int main(int argc, char **argv)
{
	unsigned v;
	char buf[64];
	scratch = argc > 1 ? argv[1] : "lc_report.txt";
	if (LC_REGION_COUNT != 2 || LC_MASK_ALL != 3u) {   /* a new region: update the cases below */
		printf("FAIL lc_mask: %d regions, mask %u (the cases assume 2 and 3)\n", (int)LC_REGION_COUNT, LC_MASK_ALL);
		return 1;
	}
	check(0, 0, 0);
	check(1, 1, 0);   /* spu-gauss */
	check(2, 2, 0);   /* tex-tile */
	check(3, 3, 0);
	check(4, 0, 4);   /* the removed mdec bit: off, and said so */
	check(7, 3, 4);
	check(127, 3, 124);   /* the setting's top (GamecubeMain.cpp OPTIONS) */
	for (v = 0; v < 128; v++)   /* no bit lost, none counted twice */
		if ((lc_mask_live(v) | lc_mask_ignored(v)) != v || (lc_mask_live(v) & lc_mask_ignored(v))) {
			printf("FAIL lc_mask %u: live and ignored do not split it\n", v);
			fails++;
		}

	/* lc.c: the regions are packed in table order, 32-byte aligned; no PERF_PROF, so no DMA counters on the line */
	configure(3, "lc: mask=3 spu-gauss@0000+2048 tex-tile@0800+8192", 1, 0, NULL);
	if (lc_get(LC_SPU_GAUSS) != lc_mem || memcmp(lc_mem, gauss, sizeof gauss) || lc_get(LC_TEX_TILE) != lc_mem + 2048) {
		printf("FAIL lc_configure(3): spu-gauss not at the base with the table copied in, or tex-tile not after it\n");
		fails++;
	}
	if (lc_usage(buf, sizeof buf) != 2048 + 8192 || strcmp(buf, "spu-gauss, tex-tile")) {
		printf("FAIL lc_usage after 3: \"%s\"\n", buf);
		fails++;
	}
	configure(7, "lc: mask=3 ignored=4 spu-gauss@0000+2048 tex-tile@0800+8192", 1, 1,
		"LockedCache=7: bits 4 name no region (0..3), ignored");
	configure(7, "lc: mask=3 ignored=4 spu-gauss@0000+2048 tex-tile@0800+8192", 1, 1, NULL);   /* once per value, not per game */
	configure(4, "lc: mask=0 ignored=4", 0, 1, NULL);   /* the same ignored bits as 7: no second tty line */
	if (lc_get(LC_SPU_GAUSS) || lc_get(LC_TEX_TILE) || lc_usage(buf, sizeof buf) || strcmp(buf, "off")) {
		printf("FAIL lc_configure(4): a region is on (usage \"%s\")\n", buf);
		fails++;
	}
	configure(0, "lc: mask=0", 0, 1, NULL);   /* ignored= goes away with the bits */
	configure(2, "lc: mask=2 tex-tile@0000+8192", 1, 1, NULL);   /* alone, packed at the base */
	configure(127, "lc: mask=3 ignored=124 spu-gauss@0000+2048 tex-tile@0800+8192", 1, 2, "bits 124 name no region");
	configure(4, "lc: mask=0 ignored=4", 0, 3, "LockedCache=4: bits 4 name no region");   /* another value: said again */
	if (enables != 2 || disables != 2) {   /* locked only when it was not (3, 2); unlocked at 4 and 4 (0 found it off) */
		printf("FAIL lc_configure: %d locks and %d unlocks, expected 2 and 2\n", enables, disables);
		fails++;
	}
	remove(scratch);
	if (!fails)
		printf("lc_mask: 7 cases and 128 values ok; lc_configure/lc_report: 8 settings ok\n");
	return fails != 0;
}
