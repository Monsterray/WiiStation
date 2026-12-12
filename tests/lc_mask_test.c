/* Host test: the LockedCache bits beyond the live regions (src/wii/lc.h, issue #43).
 * lc_configure() keeps lc_mask_live(v) and reports lc_mask_ignored(v) ("lc: mask=N ignored=M").
 * LockedCache=4 (the removed mdec region, scripts/chains/lc34.txt) must come out as off with 4 ignored,
 * never as a region that is on. */
#include <stdio.h>
#include "../src/wii/lc.h"

char lockedCache;   /* lc.h declares it; lc.c (not linked here) defines it */

static int fails;
static void check(unsigned v, unsigned live, unsigned ignored)
{
	if (lc_mask_live(v) != live || lc_mask_ignored(v) != ignored) {
		printf("FAIL lc_mask %u: live %u ignored %u, expected %u and %u\n",
			v, lc_mask_live(v), lc_mask_ignored(v), live, ignored);
		fails++;
	}
}

int main(void)
{
	unsigned v;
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
	if (!fails)
		printf("lc_mask: 7 cases and 128 values ok\n");
	return fails != 0;
}
