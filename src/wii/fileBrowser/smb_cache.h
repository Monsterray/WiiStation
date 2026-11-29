/* smb_cache.h - which block of the share cache to reuse (smb2dev.c). Plain C, no libogc, so
 * tests/smb_cache_test.c runs the same code on the host.
 *
 * The cache is a few blocks of a file's bytes; the readers are the open files, each at the place it
 * last asked for. A reader that streams (XA speech, an FMV, CD-DA) is served from the blocks in
 * front of it: its window is its own block and the `window` blocks after it. Anything else is
 * stale: a block behind a reader, a block of a file nobody reads, or what a reader left when the
 * game jumped far.
 *
 * The rule: a free block, else a stale block (least recently used first, which frees what the
 * game left at a jump and keeps the newest of it for a return), else the block of a window that
 * lies farthest ahead of its reader. A block in flight is never reused. The block under the
 * reader's own position goes last of all.
 *
 * The rule this replaced reused read blocks before unread ones, and the least recently requested
 * among the unread. A reader that stands at the front of its own read-ahead (the sector it wants
 * next is requested but not yet copied, so "unread") held the oldest unread block: the cache
 * threw out the very block the reader needed, requested it again within milliseconds and queued
 * it behind the stale read-aheads that had just been sent. The XA stream holds about 56 samples,
 * so every such wait was heard (LRWii, chain ctr_smb_sd, 2026-11-20: 76 requests of 1872). */
#ifndef SMB_CACHE_H
#define SMB_CACHE_H

#include <stdint.h>

enum { SMBC_FREE, SMBC_PENDING, SMBC_READY, SMBC_FAILED };

typedef struct {
	uint32_t key;     /* the file */
	uint64_t off;     /* where it starts in the file (on the block grid) */
	uint32_t used;    /* last use: larger is later */
	uint8_t state;    /* SMBC_*; a block with no buffer counts as SMBC_PENDING: never chosen */
} smbc_block;

typedef struct {
	uint32_t key;
	uint64_t at;      /* where the reader last asked, in bytes */
} smbc_reader;

/* How many blocks past the reader's own block the reader's window holds; -1: this block is
 * in no window. */
static inline int smbc_distance(const smbc_block *b, const smbc_reader *r, int nr, uint32_t block_size, int window)
{
	int best = -1, i;

	for (i = 0; i < nr; i++) {
		uint64_t from, at;
		int d;

		if (r[i].key != b->key)
			continue;
		from = r[i].at / block_size;
		at = b->off / block_size;
		if (at < from || at - from > (uint64_t)window)
			continue;
		d = (int)(at - from);
		if (best < 0 || d < best)   /* of two readers, the nearer one needs it sooner */
			best = d;
	}
	return best;
}

/* The index in b[0..nb) of the block to reuse, or -1 when every block is in flight. */
static inline int smbc_victim(const smbc_block *b, int nb, const smbc_reader *r, int nr, uint32_t block_size, int window)
{
	int stale = -1, window_far = -1, far_d = -1, i;

	for (i = 0; i < nb; i++) {
		int d;

		if (b[i].state == SMBC_PENDING)
			continue;
		if (b[i].state != SMBC_READY)
			return i;
		d = smbc_distance(&b[i], r, nr, block_size, window);
		if (d < 0) {
			if (stale < 0 || b[i].used < b[stale].used)
				stale = i;
		} else if (d > far_d || (d == far_d && b[i].used < b[window_far].used)) {
			far_d = d;
			window_far = i;
		}
	}
	return stale >= 0 ? stale : window_far;
}

#endif
