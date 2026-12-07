/* sub_cache_test.c - the .sub read cache (sub_cache.c) against direct reads, on the host.
 *
 *     cc -std=c11 -O2 -o sub_cache_test tests/sub_cache_test.c src/features/disc/sub_cache.c && ./sub_cache_test
 *
 * A synthetic .sub (96 bytes per sector, every byte a function of the sector and its index) is
 * served from memory through the cache's read function. For every sector, including those before
 * the start and after the end, the cache must return what a direct read returns (or NULL where
 * the file ends). Sizes cover an empty file, one shorter than a window, exact windows, and a
 * partial last window. The read function counts its calls: a window is read once, not per poll,
 * and a failed window is not read again while the other windows still load.
 * Exit status = the number of failed checks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/features/disc/sub_cache.h"

static int failures, checks;

static void check(int ok, const char *what, int a, int b)
{
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL: %s (%d, %d)\n", what, a, b);
	}
}

typedef struct {
	int sectors;       /* the .sub holds this many sectors */
	int fail_window;   /* first sector of a window whose read fails, -1 = none */
	int reads;         /* calls so far */
	int reads_of_fail; /* calls for the failing window */
} Sub;

static unsigned char sub_byte(int sector, int i)
{
	return (unsigned char)(sector * 7 + i * 13 + 1);
}

static long read_window(void *ctx, int first, unsigned char *dst, size_t bytes)
{
	Sub *s = ctx;
	size_t have, n, i;

	s->reads++;
	if (first == s->fail_window) {
		s->reads_of_fail++;
		return -1;
	}
	have = first < s->sectors ? (size_t)(s->sectors - first) * SUB_CACHE_FRAME : 0;
	n = have < bytes ? have : bytes;
	for (i = 0; i < n; i++)
		dst[i] = sub_byte(first + (int)(i / SUB_CACHE_FRAME), (int)(i % SUB_CACHE_FRAME));
	return (long)n;
}

static int same_as_direct(const unsigned char *got, int sector)
{
	int i;
	for (i = 0; i < SUB_CACHE_FRAME; i++)
		if (got[i] != sub_byte(sector, i))
			return 0;
	return 1;
}

/* Every sector from -2 to a window past the end, read in order and then backwards. */
static void sweep(int sectors)
{
	static unsigned char buf[SUB_CACHE_BYTES];
	SubCache c;
	Sub s = { sectors, -1, 0, 0 };
	char what[96];
	int sector, pass;

	sub_cache_init(&c, buf);
	for (pass = 0; pass < 2; pass++)
		for (sector = -2; sector < sectors + SUB_CACHE_SECTORS + 3; sector++) {
			const int sc = pass ? sectors + SUB_CACHE_SECTORS - sector : sector;   /* backwards */
			const unsigned char *got = sub_cache_get(&c, sc, read_window, &s);
			const int in_file = sc >= 0 && sc < sectors;
			snprintf(what, sizeof what, "%d sectors, sector %d: %s", sectors, sc, in_file ? "data differs" : "must be NULL");
			check(in_file ? got != NULL && same_as_direct(got, sc) : got == NULL, what, sc, pass);
		}
}

static void window_reads(void)
{
	static unsigned char buf[SUB_CACHE_BYTES];
	SubCache c;
	Sub s = { 3 * SUB_CACHE_SECTORS, -1, 0, 0 };
	int i;

	sub_cache_init(&c, buf);
	for (i = 0; i < SUB_CACHE_SECTORS; i++)
		sub_cache_get(&c, i, read_window, &s);
	check(s.reads == 1, "512 polls in one window = 1 read", s.reads, 1);
	/* position polls bounce a few sectors around the read position: still one window */
	for (i = 0; i < 100; i++)
		sub_cache_get(&c, 300 + (i % 5) - 2, read_window, &s);
	check(s.reads == 1, "polls near each other = no read", s.reads, 1);
	sub_cache_get(&c, SUB_CACHE_SECTORS, read_window, &s);
	check(s.reads == 2, "next window = 1 more read", s.reads, 2);
	/* past the end: the window says so, the file is not asked again */
	sub_cache_get(&c, 3 * SUB_CACHE_SECTORS + 5, read_window, &s);
	check(s.reads == 3, "first poll past the end reads that window once", s.reads, 3);
	sub_cache_get(&c, 3 * SUB_CACHE_SECTORS + 5, read_window, &s);
	sub_cache_get(&c, 3 * SUB_CACHE_SECTORS + 900, read_window, &s);
	check(s.reads == 4, "polls past the end: no repeat read of a known empty window", s.reads, 4);
}

static void failed_window(void)
{
	static unsigned char buf[SUB_CACHE_BYTES];
	SubCache c;
	Sub s = { 4 * SUB_CACHE_SECTORS, SUB_CACHE_SECTORS, 0, 0 };   /* window 1 fails */
	int i, nulls = 0;
	const unsigned char *g;

	sub_cache_init(&c, buf);
	g = sub_cache_get(&c, 10, read_window, &s);
	check(g != NULL && same_as_direct(g, 10), "window 0 loads", 0, 0);
	for (i = 0; i < 200; i++)
		nulls += sub_cache_get(&c, SUB_CACHE_SECTORS + i, read_window, &s) == NULL;
	check(nulls == 200, "every poll in the failed window is NULL", nulls, 200);
	check(s.reads_of_fail == 1, "the failed window is read once, not on every poll", s.reads_of_fail, 1);
	g = sub_cache_get(&c, 2 * SUB_CACHE_SECTORS + 3, read_window, &s);
	check(g != NULL && same_as_direct(g, 2 * SUB_CACHE_SECTORS + 3), "the next window loads after a failure", 0, 0);
	g = sub_cache_get(&c, 5, read_window, &s);
	check(g != NULL && same_as_direct(g, 5), "back to window 0 after a failure", 0, 0);
	check(sub_cache_get(&c, SUB_CACHE_SECTORS + 1, read_window, &s) == NULL && s.reads_of_fail == 1,
	      "the failed window stays off after other windows were read", s.reads_of_fail, 1);
	/* a failure is not taken for the end of the file: the rest of that window is not "past the end" */
	check(sub_cache_get(&c, SUB_CACHE_SECTORS + SUB_CACHE_SECTORS - 1, read_window, &s) == NULL && s.reads_of_fail == 1,
	      "the whole failed window is NULL", s.reads_of_fail, 1);
}

int main(void)
{
	sweep(0);
	sweep(1);
	sweep(SUB_CACHE_SECTORS - 1);
	sweep(SUB_CACHE_SECTORS);
	sweep(SUB_CACHE_SECTORS + 1);
	sweep(2 * SUB_CACHE_SECTORS);
	sweep(3 * SUB_CACHE_SECTORS + 37);
	window_reads();
	failed_window();

	printf("sub_cache: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
