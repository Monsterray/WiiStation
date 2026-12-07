/* smb_cache_test.c - the share cache's choice of block to reuse (smb_cache.h), on the host.
 *
 *     cc -std=c11 -O2 -o smb_cache_test tests/smb_cache_test.c && ./smb_cache_test
 *
 * Two parts. The first checks the rule one state at a time: a free block first, a stale block
 * before one a reader is about to need, the one farthest ahead before the reader's own, a block
 * in flight never. The second replays a streaming reader (XA speech: it needs the next block now
 * and the cache can hold only a little more than its read-ahead) against a cache that also holds
 * blocks an earlier stream left, and counts the blocks fetched twice.
 *
 * The replay also runs the rule smb2dev.c used before (old_victim() below, a copy of it: reuse
 * read blocks first, then the least recently requested unread one). It must lose blocks the
 * reader needs and the new rule must not: that shows the replay can fail. Exit status = the
 * number of failed checks. */
#include <stdio.h>
#include <string.h>

#include "../src/wii/fileBrowser/smb_cache.h"

#define BLK    16384u
#define NB     16
#define WINDOW 8

static int failures, checks;

static void check(int ok, const char *what, long a, long b)
{
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL %s (%ld, %ld)\n", what, a, b);
	}
}

static smbc_block blk(uint32_t key, uint64_t block, uint32_t used, int state)
{
	smbc_block b;

	b.key = key;
	b.off = block * BLK;
	b.used = used;
	b.state = (uint8_t)state;
	return b;
}

static smbc_reader reader(uint32_t key, uint64_t block, uint32_t into_block)
{
	smbc_reader r;

	r.key = key;
	r.at = block * BLK + into_block;
	return r;
}

static void order(void)
{
	smbc_block c[NB];
	smbc_reader r[2];
	int i;

	/* free and failed blocks go first, in-flight ones never */
	for (i = 0; i < NB; i++)
		c[i] = blk(1, 100 + i, 10 + i, SMBC_PENDING);
	r[0] = reader(1, 100, 0);
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == -1, "all in flight: none", 0, 0);
	c[7].state = SMBC_FAILED;
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 7, "failed block", 0, 0);
	c[3].state = SMBC_FREE;
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 3, "free block, first of free and failed", 0, 0);
	c[3].state = SMBC_PENDING;
	c[7].state = SMBC_READY;
	c[9].state = SMBC_READY;   /* both ready, none stale: in window 100..108 only 9 is not (109) */
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 9, "ready block outside the window, the others in flight", 0, 0);

	/* a stale block goes before any window block, even the least recently used one of the window */
	for (i = 0; i < NB; i++)
		c[i] = blk(1, 100 + i, 10 + i, SMBC_READY);   /* 100..115; the window is 100..108 */
	c[0].used = 1;                                    /* the reader's own block: the oldest */
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 9, "stale before the window: the oldest stale", 0, 0);
	c[12].used = 2;
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 12, "least recently used among the stale", 0, 0);
	c[12].state = SMBC_PENDING;
	c[9].state = c[10].state = c[11].state = c[13].state = c[14].state = c[15].state = SMBC_PENDING;
	/* only the window left: the farthest ahead goes, the reader's own block last */
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 8, "window: the farthest ahead", 0, 0);
	c[8].state = SMBC_PENDING;
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 7, "window: next farthest", 0, 0);
	for (i = 1; i <= 7; i++)
		c[i].state = SMBC_PENDING;
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 0, "the reader's own block, when nothing else is left", 0, 0);

	/* a block behind the reader is stale; the position inside the block does not matter */
	for (i = 0; i < NB; i++)
		c[i] = blk(1, 100 + i, 10 + i, SMBC_PENDING);
	c[2] = blk(1, 102, 50, SMBC_READY);   /* the reader's block */
	c[1] = blk(1, 101, 60, SMBC_READY);   /* behind */
	r[0] = reader(1, 102, BLK - 1);
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 1, "behind the reader is stale", 0, 0);

	/* a block of another file is stale for a reader of this one; two readers of a file protect both windows */
	c[1] = blk(2, 101, 60, SMBC_READY);
	check(smbc_victim(c, NB, r, 1, BLK, WINDOW) == 1, "another file's block is stale", 0, 0);
	c[1] = blk(1, 150, 60, SMBC_READY);
	c[4] = blk(1, 150 - 1, 70, SMBC_READY);
	r[1] = reader(1, 149, 0);
	check(smbc_victim(c, NB, r, 2, BLK, WINDOW) == 1, "the second reader's farther block", 0, 0);
	r[1] = reader(1, 300, 0);
	check(smbc_victim(c, NB, r, 2, BLK, WINDOW) == 1, "blocks no reader needs: the least recently used", 0, 0);

	/* a reader that has not asked yet (at 0 of an unread file) is the caller's to leave out */
	check(smbc_distance(&c[2], r, 0, BLK, WINDOW) == -1, "no readers: no windows", 0, 0);
}

/* ---- replay ---- */

/* the rule before smb_cache.h: read blocks first, then the least recently requested */
typedef struct { smbc_block b; uint8_t touched; } oblk;

static int old_victim(const oblk *o, int nb)
{
	int v = -1, i;

	for (i = 0; i < nb; i++) {
		if (o[i].b.state == SMBC_PENDING)
			continue;
		if (o[i].b.state != SMBC_READY)
			return i;
		if (v < 0 || (o[i].touched && !o[v].touched) || (o[i].touched == o[v].touched && o[i].b.used < o[v].b.used))
			v = i;
	}
	return v;
}

typedef struct {
	oblk c[NB];
	uint32_t clock;
	int old;               /* which rule */
	smbc_reader r;
	uint8_t fetched[512];  /* blocks asked for at least once (index: block - 100) */
	int refetches;         /* a block asked for again after it was lost */
} cache_t;

static void fetch(cache_t *k, uint64_t block)
{
	smbc_block v[NB];
	int i, at;

	for (i = 0; i < NB; i++)
		v[i] = k->c[i].b;
	at = k->old ? old_victim(k->c, NB) : smbc_victim(v, NB, &k->r, 1, BLK, WINDOW);
	if (k->fetched[block - 100])
		k->refetches++;
	k->fetched[block - 100] = 1;
	k->c[at].b = blk(1, block, ++k->clock, SMBC_READY);   /* the share answers at once */
	k->c[at].touched = 0;
}

static int cached(const cache_t *k, uint64_t block)
{
	int i;

	for (i = 0; i < NB; i++)
		if (k->c[i].b.state == SMBC_READY && k->c[i].b.off == block * BLK)
			return 1;
	return 0;
}

/* A stream from block 100 on, read one block at a time like the XA reader: ask for the block (a
 * refetch when it was lost), then the WINDOW blocks after it, then copy it out. The cache starts
 * with blocks 100..107 (the window of the reader that stands at 100, one block short), and eight
 * blocks of an earlier stream that polling kept recently used.
 * Nothing is copied yet when the first read-ahead needs room, as when a reader has just
 * arrived at the front of its window. */
static int replay(int old)
{
	cache_t k;
	uint64_t p;
	int i;

	memset(&k, 0, sizeof k);
	k.old = old;
	for (i = 0; i < 8; i++) {
		k.c[i].b = blk(1, 100 + i, 1 + i, SMBC_READY);   /* the window, requested in order */
		k.fetched[i] = 1;
	}
	for (i = 8; i < NB; i++) {
		k.c[i].b = blk(1, 300 + i, 20 + i, SMBC_READY);   /* an earlier stream, used more lately */
		k.fetched[200 + i] = 1;
	}
	k.clock = 40;
	for (p = 100; p < 130; p++) {
		uint64_t q;

		k.r = reader(1, p, 0);
		if (!cached(&k, p))
			fetch(&k, p);
		for (q = p + 1; q <= p + WINDOW; q++)
			if (!cached(&k, q))
				fetch(&k, q);
		if (!cached(&k, p))   /* the read-ahead pushed the block out before the reader copied it */
			fetch(&k, p);
		for (i = 0; i < NB; i++)
			if (k.c[i].b.state == SMBC_READY && k.c[i].b.off == p * BLK) {
				k.c[i].touched = 1;
				k.c[i].b.used = ++k.clock;
			}
	}
	return k.refetches;
}

int main(void)
{
	int old_lost, new_lost;

	order();
	old_lost = replay(1);
	new_lost = replay(0);
	check(new_lost == 0, "replay: no block the reader needs is fetched twice", new_lost, 0);
	check(old_lost > 0, "replay: the old rule loses blocks (the replay can fail)", old_lost, 0);
	printf("smb_cache: %d checks, %d failed (replay refetches: new rule %d, old rule %d)\n", checks, failures, new_lost, old_lost);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
