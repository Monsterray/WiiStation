/* sub_cache.h - the .sub file (96 bytes of sub-channel data per sector), read in windows and ahead of the game.
 *
 * A game polls the drive position (GetlocP) close to where it reads. Fetching each 96 bytes with its own seek +
 * read costs a whole disc/share read per poll (Gex 2 from a real DVD: 52,000 seeks, 0.38x), so the .sub is read
 * in aligned windows of sectors and the polls are answered from memory.
 *
 * Two ways to fill a window:
 *   - by the caller: sub_cache_get() reads the window it needs with the caller's read function, and the game waits;
 *   - by a fetcher, ahead: sub_cache_ahead() marks the window under the drive and the one after it as wanted, the
 *     fetcher takes them one by one (sub_cache_take), reads into sub_cache_data() and hands them back
 *     (sub_cache_done). cdriso.c's fetchers are the CD read-ahead thread and the share's request pump.
 * The game gets the same bytes either way: a window that is not there in time, or whose fetch failed, is read by
 * sub_cache_get().
 *
 * Threads: one game thread (init, ahead, get) and one fetcher (take, data, done, later). Only the game thread gives
 * a window another place in the file, never one that is being read. Nothing here knows about files or libogc
 * threads, so tests/sub_cache_test.c runs the same code on the host. */
#ifndef SUB_CACHE_H
#define SUB_CACHE_H

#include <stddef.h>

#define SUB_CACHE_FRAME   96     /* bytes per sector in a .sub (cdrom.h SUB_FRAMESIZE) */
#define SUB_CACHE_SECTORS 512    /* sectors held in all, in 1 or SUB_CACHE_WINDOWS windows; a power of two */
#define SUB_CACHE_BYTES   (SUB_CACHE_SECTORS * SUB_CACHE_FRAME)   /* 48 KB */
#define SUB_CACHE_WINDOWS 4      /* with a fetcher: the drive's window, the next, and two of where the drive was before */
#define SUB_CACHE_IDLE    75     /* the drive read this many sectors without a poll: the game does not stream (0.5 s at 2x) */

_Static_assert((SUB_CACHE_SECTORS & (SUB_CACHE_SECTORS - 1)) == 0, "SUB_CACHE_SECTORS must be a power of two");
_Static_assert((SUB_CACHE_WINDOWS & (SUB_CACHE_WINDOWS - 1)) == 0, "SUB_CACHE_WINDOWS must be a power of two");

/* Reads `bytes` bytes of the .sub starting at sector `first` into dst. Returns the number of bytes
 * read (fewer than `bytes` at the end of the file), or -1 when the read failed for another reason
 * (the share or disc dropped out). */
typedef long (*sub_cache_read_fn)(void *ctx, int first, unsigned char *dst, size_t bytes);

enum { SUB_EMPTY, SUB_WANTED, SUB_READING, SUB_READY, SUB_FAILED };

typedef struct {
	volatile int first;    /* first sector of the window (unless SUB_EMPTY) */
	volatile int count;    /* SUB_READY: sectors held, fewer than a window when the .sub ends in it */
	unsigned used;         /* when it was last wanted or polled: larger is later */
	volatile int state;    /* SUB_* */
} SubWindow;

typedef struct {
	unsigned char *data;   /* SUB_CACHE_BYTES, owned by the caller (the Wii: MEM2, only when a .sub opens) */
	int windows;           /* 1: no fetcher, sub_cache_get() reads everything itself */
	int sectors;           /* per window */
	int bad;               /* first sector of a window sub_cache_get() could not read, -1 = none: not retried */
	int polled;            /* the game has polled the position at least once */
	int drive;             /* the sector the drive read last */
	int idle;              /* sectors the drive read since the last poll, up to SUB_CACHE_IDLE */
	unsigned clock;        /* for SubWindow.used */
	void (*wait)(void);    /* see sub_cache_init */
	SubWindow w[SUB_CACHE_WINDOWS];
} SubCache;

/* windows: 1 without a fetcher, else SUB_CACHE_WINDOWS. wait: for a fetcher on a thread of its own, blocks the game
 * thread while the fetcher is between sub_cache_take() and sub_cache_done(). */
void sub_cache_init(SubCache *c, unsigned char *data, int windows, void (*wait)(void));

/* The 96 bytes of `sector`, good until the next call here, or NULL: the sector is past the end of the .sub, negative,
 * or in a window whose read failed (that window is not read again; the others are). */
const unsigned char *sub_cache_get(SubCache *c, int sector, sub_cache_read_fn rd, void *ctx);

/* The drive is at `sector`. While the game polls the position as it reads (a stream), its window is wanted, and the
 * next one from a quarter into it. After that a jump wants only the window it lands in: Spyro 2 polls again 12 sectors
 * after the seek to its next piece of music, and most jumps are loads that never poll (2 legs of it, 20,503 sectors:
 * one read by the game itself, 21 of 131 windows unused; fetching at every sector, 100 of 210 unused). Until the
 * first poll nothing is wanted. Returns 1 when a window is newly wanted (wake the fetcher). */
int sub_cache_ahead(SubCache *c, int sector);

/* The fetcher's side. take: the window wanted most, now SUB_READING, or NULL. Then either done (got: as a
 * sub_cache_read_fn returns) or later (not there yet: wanted again). */
SubWindow *sub_cache_take(SubCache *c);
unsigned char *sub_cache_data(const SubCache *c, const SubWindow *w);
void sub_cache_done(SubWindow *w, long got);
void sub_cache_later(SubWindow *w);

#endif
