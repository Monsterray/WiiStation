/* sub_cache_test.c - the .sub read cache (sub_cache.c) against direct reads, on the host.
 *
 *     sh tests/menu_engine/run.sh sub_cache
 *
 * A synthetic .sub (96 bytes per sector, every byte a function of the sector and its index) is
 * served from memory through the cache's read function. For every sector, including those before
 * the start and after the end, the cache must return what a direct read returns (or NULL where
 * the file ends). Sizes cover an empty file, one shorter than a window, exact windows, and a
 * partial last window. The read function counts its calls: a window is read once, not per poll,
 * and a failed window is not read again while the other windows still load.
 *
 * With a fetcher (the CD read-ahead thread or the share), simulated here as steps between the game's calls:
 *   - a stream that polls costs the game one read of its own, the first poll, even across window ends;
 *   - a game that never polls has nothing fetched, one that stopped polling only the window a jump lands in;
 *   - a drive that jumps leaves nothing wanted where it was;
 *   - every order of drive, poll and fetch steps (a seeded random walk), with failed and late fetches and polls
 *     while a fetch runs, gives the bytes a direct read gives.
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

	sub_cache_init(&c, buf, 1, NULL);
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

	sub_cache_init(&c, buf, 1, NULL);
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

	sub_cache_init(&c, buf, 1, NULL);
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

/* The fetcher: one read at a time, begun and ended by the test (or ended by the game's wait). */
static SubCache ac;
static unsigned char ahead_buf[SUB_CACHE_BYTES];
static Sub fetched;         /* what the fetcher read */
static SubWindow *running;
static int waits;

static int fetch_begin(void)
{
	if (!running)
		running = sub_cache_take(&ac);
	return running != NULL;
}

static void fetch_end(void)
{
	SubWindow *w = running;
	running = NULL;
	if (w)
		sub_cache_done(w, read_window(&fetched, w->first, sub_cache_data(&ac, w), (size_t)ac.sectors * SUB_CACHE_FRAME));
}

static void fetch_all(void)
{
	while (fetch_begin())
		fetch_end();
}

static void wait_for_fetch(void)
{
	waits++;
	check(running != NULL, "the game waits only while a fetch runs", waits, 0);
	fetch_end();
}

static void ahead_start(int sectors)
{
	memset(ahead_buf, 0xEE, sizeof ahead_buf);
	fetched = (Sub){ sectors, -1, 0, 0 };
	running = NULL;
	waits = 0;
	sub_cache_init(&ac, ahead_buf, SUB_CACHE_WINDOWS, wait_for_fetch);
}

static int polled_right(int sector, Sub *own)
{
	const unsigned char *got = sub_cache_get(&ac, sector, read_window, own);
	return sector >= 0 && sector < own->sectors ? got != NULL && same_as_direct(got, sector) : got == NULL;
}

/* Music at 2x: a poll every third sector; the fetch is done `late` sectors after it was asked for. */
static void ahead_stream(int late)
{
	enum { SECTORS = 6 * SUB_CACHE_SECTORS + 50 };
	Sub own = { SECTORS, -1, 0, 0 };
	int i, age = 0, wrong = 0;

	ahead_start(SECTORS);
	for (i = 3; i < SECTORS + 200; i++) {   /* on past the end of the .sub */
		sub_cache_ahead(&ac, i);
		if (fetch_begin() && ++age > late) {
			fetch_end();
			age = 0;
		}
		if (i % 3 == 0)
			wrong += !polled_right(i, &own);
	}
	check(wrong == 0, "stream: every poll as a direct read", wrong, late);
	check(own.reads == 1, "stream: the game reads only for its first poll", own.reads, late);
	check(waits == 0, "stream: the game never waits for the fetcher", waits, late);
}

static void ahead_gate(void)
{
	Sub own = { 40 * SUB_CACHE_SECTORS, -1, 0, 0 };
	int i;

	ahead_start(own.sectors);
	for (i = 0; i < 2000; i++) {
		sub_cache_ahead(&ac, i % 500 * 40);   /* jumps too */
		fetch_all();
	}
	check(fetched.reads == 0, "never polled: nothing is fetched", fetched.reads, 0);
	polled_right(i, &own);
	for (; i < 2000 + SUB_CACHE_IDLE / 2; i++) {
		sub_cache_ahead(&ac, i);
		sub_cache_ahead(&ac, i);   /* the share: asked again and again until the sector is there */
		fetch_all();
	}
	check(fetched.reads > 0, "after a poll: fetched ahead", fetched.reads, 0);
	for (; i < 2000 + SUB_CACHE_IDLE; i++)
		sub_cache_ahead(&ac, i);
	fetch_all();
	fetched.reads = 0;
	for (; i < 6000; i++) {
		sub_cache_ahead(&ac, i);
		fetch_all();
	}
	check(fetched.reads == 0, "polls ended: nothing more is fetched", fetched.reads, 0);
	for (i = 9000; i < 9200; i++) {
		sub_cache_ahead(&ac, i);
		fetch_all();
	}
	check(fetched.reads == 1, "a jump: the window it lands in, no more", fetched.reads, 1);
	own.reads = 0;
	check(polled_right(9012, &own) && own.reads == 0, "the first poll after a jump finds its window", own.reads, 0);
}

static void ahead_jump(void)
{
	Sub own = { 40 * SUB_CACHE_SECTORS, -1, 0, 0 };
	const int far_away = 20 * SUB_CACHE_SECTORS + 10;
	SubWindow *w;

	ahead_start(own.sectors);
	polled_right(5, &own);
	check(sub_cache_ahead(&ac, ac.sectors - 1) == 1, "the next window is newly wanted", 0, 0);
	check(sub_cache_ahead(&ac, ac.sectors - 1) == 0, "wanted once", 0, 0);
	w = sub_cache_take(&ac);
	check(w && w->first == ac.sectors, "taken: the next window", w ? w->first : -1, ac.sectors);
	if (w)
		sub_cache_later(w);        /* the share has not answered */
	sub_cache_ahead(&ac, far_away);
	w = sub_cache_take(&ac);
	check(w && w->first == (far_away & ~(ac.sectors - 1)), "after a jump: the window under the drive", w ? w->first : -1, far_away);
	if (w)
		sub_cache_done(w, -1);     /* the fetch fails: the game reads that window itself */
	check(sub_cache_take(&ac) == NULL, "after a jump: nothing wanted where the drive was", 0, 0);
	sub_cache_ahead(&ac, far_away + 1);
	check(sub_cache_take(&ac) == NULL, "a failed fetch is not tried again", 0, 0);
	own.reads = 0;
	check(polled_right(far_away, &own) && own.reads == 1, "a failed fetch: read for the poll", own.reads, 1);
}

static void ahead_random(unsigned seed)
{
	enum { SECTORS = 9 * SUB_CACHE_SECTORS / 2 + 77 };   /* ends inside a window */
	Sub own = { SECTORS, SUB_CACHE_SECTORS / SUB_CACHE_WINDOWS * 7, 0, 0 };   /* window 7 cannot be read */
	unsigned r = seed;
	int i, sector = 0, wrong = 0;

	ahead_start(SECTORS);
	fetched.fail_window = own.fail_window;
	for (i = 0; i < 40000; i++) {
		int at, want;
		r = r * 1103515245u + 12345u;
		switch (r >> 16 & 15) {
		case 0:
			sector = (int)(r >> 20) % (SECTORS + 300);   /* a seek */
			break;
		case 1: case 2:
			fetch_begin();
			break;
		case 3: case 4:
			if ((r >> 20 & 7) || !running)
				fetch_end();
			else {
				sub_cache_later(running);
				running = NULL;
			}
			break;
		case 5: case 6: case 7:
			at = sector + (int)(r >> 20 & 3) - 2;
			want = (at & ~(ac.sectors - 1)) != own.fail_window;
			wrong += want ? !polled_right(at, &own) : sub_cache_get(&ac, at, read_window, &own) != NULL;
			break;
		default:
			sub_cache_ahead(&ac, ++sector);
		}
	}
	check(wrong == 0, "random order: every poll as a direct read", wrong, (int)seed);
	check(waits > 0 && fetched.reads > 0 && own.reads > 0, "random order: fetches, waits and own reads all happened", waits, own.reads);
}

int main(void)
{
	unsigned seed;

	sweep(0);
	sweep(1);
	sweep(SUB_CACHE_SECTORS - 1);
	sweep(SUB_CACHE_SECTORS);
	sweep(SUB_CACHE_SECTORS + 1);
	sweep(2 * SUB_CACHE_SECTORS);
	sweep(3 * SUB_CACHE_SECTORS + 37);
	window_reads();
	failed_window();
	ahead_stream(0);
	ahead_stream(60);
	ahead_gate();
	ahead_jump();
	for (seed = 1; seed <= 20; seed++)
		ahead_random(seed);

	printf("sub_cache: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
