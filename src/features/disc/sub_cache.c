/* sub_cache.c - see sub_cache.h */
#include <ogc/machine/processor.h>   /* _CPU_ISR_Disable: one core, so no other thread runs until the restore */
#include "sub_cache.h"

void sub_cache_init(SubCache *c, unsigned char *data, int windows, void (*wait)(void))
{
	int i;

	c->data = data;
	c->windows = windows;
	c->sectors = SUB_CACHE_SECTORS / windows;
	c->bad = -1;
	c->polled = 0;
	c->drive = -1;
	c->idle = SUB_CACHE_IDLE;
	c->clock = 0;
	c->wait = wait;
	for (i = 0; i < SUB_CACHE_WINDOWS; i++)
		c->w[i] = (SubWindow){ .state = SUB_EMPTY };
}

unsigned char *sub_cache_data(const SubCache *c, const SubWindow *w)
{
	return c->data + (size_t)(w - c->w) * c->sectors * SUB_CACHE_FRAME;
}

static SubWindow *find(SubCache *c, int first)
{
	int i;

	for (i = 0; i < c->windows; i++)
		if (c->w[i].state != SUB_EMPTY && c->w[i].first == first)
			return &c->w[i];
	return NULL;
}

/* From `from` to `to`; 0 = the other thread changed the state since the caller looked. */
static int change(SubWindow *w, int from, int to)
{
	u32 level;
	int ok;

	_CPU_ISR_Disable(level);
	ok = w->state == from;
	if (ok)
		w->state = to;
	_CPU_ISR_Restore(level);
	return ok;
}

/* A window for the sectors from `first`: an empty one, else the least recently used that is not being read (the
 * fetcher reads one at a time, and with a fetcher there are several). SUB_EMPTY, so the fetcher leaves it alone. */
static SubWindow *claim(SubCache *c, int first)
{
	SubWindow *w;
	int i, state;

	do {
		w = NULL;
		for (i = 0; i < c->windows; i++) {
			SubWindow *k = &c->w[i];
			if (k->state == SUB_READING)
				continue;
			if (!w || k->state == SUB_EMPTY || (w->state != SUB_EMPTY && (int)(k->used - w->used) < 0))
				w = k;
		}
		state = w->state;
	} while (state == SUB_READING || !change(w, state, SUB_EMPTY));
	w->first = first;
	return w;
}

/* The window from `first`, SUB_READY, or SUB_EMPTY for the caller to read. */
static SubWindow *settle(SubCache *c, int first)
{
	for (;;) {
		SubWindow *w = find(c, first);
		int state;

		if (!w)
			return claim(c, first);
		state = w->state;
		if (state == SUB_READING)
			c->wait();        /* it is on its way: a read of our own would only queue behind it */
		else if (state == SUB_READY || change(w, state, SUB_EMPTY))
			return w;
	}
}

const unsigned char *sub_cache_get(SubCache *c, int sector, sub_cache_read_fn rd, void *ctx)
{
	const int first = sector & ~(c->sectors - 1);
	SubWindow *w;

	if (sector < 0)
		return NULL;
	c->polled = 1;
	c->idle = 0;
	if (first == c->bad)
		return NULL;   /* this window failed: the next poll would only wait out the same timeout */
	w = settle(c, first);
	if (w->state != SUB_READY) {
		sub_cache_done(w, rd(ctx, first, sub_cache_data(c, w), (size_t)c->sectors * SUB_CACHE_FRAME));
		if (w->state != SUB_READY) {
			w->state = SUB_EMPTY;
			c->bad = first;
			return NULL;
		}
	}
	w->used = ++c->clock;
	if (sector >= first + w->count)
		return NULL;   /* past the end of the .sub: known from the window, no read */
	return sub_cache_data(c, w) + (size_t)(sector - first) * SUB_CACHE_FRAME;
}

/* 1 = newly wanted. A window whose fetch failed is left to sub_cache_get(). */
static int want(SubCache *c, int first)
{
	SubWindow *w = find(c, first);
	const int fresh = !w && first != c->bad;

	if (fresh)
		w = claim(c, first);
	if (w)
		w->used = ++c->clock;
	if (fresh)
		w->state = SUB_WANTED;
	return fresh;
}

int sub_cache_ahead(SubCache *c, int sector)
{
	const int first = sector & ~(c->sectors - 1);
	const int moved = sector != c->drive, jumped = moved && sector != c->drive + 1;
	int i, streams, fresh = 0;

	c->drive = sector;
	if (sector < 0 || c->windows == 1 || !c->polled)
		return 0;
	if (moved && c->idle < SUB_CACHE_IDLE)
		c->idle++;
	streams = c->idle < SUB_CACHE_IDLE;
	/* what was wanted where the drive no longer is */
	for (i = 0; i < c->windows; i++)
		if (c->w[i].first != first && c->w[i].first != first + c->sectors)
			change(&c->w[i], SUB_WANTED, SUB_EMPTY);
	if (!streams && !jumped)
		return 0;
	if (streams && sector - first >= c->sectors / 4)
		fresh = want(c, first + c->sectors);
	return want(c, first) | fresh;      /* last: the drive's own window is the one wanted most */
}

SubWindow *sub_cache_take(SubCache *c)
{
	SubWindow *w = NULL;
	int i;
	u32 level;

	_CPU_ISR_Disable(level);
	for (i = 0; i < c->windows; i++)
		if (c->w[i].state == SUB_WANTED && (!w || (int)(c->w[i].used - w->used) > 0))
			w = &c->w[i];
	if (w)
		w->state = SUB_READING;
	_CPU_ISR_Restore(level);
	return w;
}

void sub_cache_done(SubWindow *w, long got)
{
	w->count = got < 0 ? 0 : (int)(got / SUB_CACHE_FRAME);
	w->state = got < 0 ? SUB_FAILED : SUB_READY;
}

void sub_cache_later(SubWindow *w)
{
	w->state = SUB_WANTED;
}
