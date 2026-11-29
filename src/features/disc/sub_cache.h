/* sub_cache.h - a read cache for the .sub file (96 bytes of sub-channel data per sector).
 *
 * A game polls the drive position (GetlocP) close to where it reads. Fetching each 96 bytes with
 * its own seek + read costs a whole disc/share read per poll (Gex 2 from a real DVD: 52,000 seeks,
 * 0.38x). The cache reads the .sub in aligned windows of SUB_CACHE_SECTORS sectors and answers
 * the polls from memory. It knows nothing about files: the caller gives it a read function, so
 * the same code runs on the Wii and in the host test (tests/sub_cache_test.c). */
#ifndef SUB_CACHE_H
#define SUB_CACHE_H

#include <stddef.h>

#define SUB_CACHE_FRAME   96     /* bytes per sector in a .sub (cdrom.h SUB_FRAMESIZE) */
#define SUB_CACHE_SECTORS 512    /* sectors per window; a power of two (the window start is masked) */
#define SUB_CACHE_BYTES   (SUB_CACHE_SECTORS * SUB_CACHE_FRAME)   /* 48 KB */

_Static_assert((SUB_CACHE_SECTORS & (SUB_CACHE_SECTORS - 1)) == 0, "SUB_CACHE_SECTORS must be a power of two");

/* Reads `bytes` bytes of the .sub starting at sector `first` into dst. Returns the number of bytes
 * read (fewer than `bytes` at the end of the file), or -1 when the read failed for another reason
 * (the share or disc dropped out). */
typedef long (*sub_cache_read_fn)(void *ctx, int first, unsigned char *dst, size_t bytes);

typedef struct {
	unsigned char *data;   /* SUB_CACHE_BYTES, owned by the caller (the Wii: MEM2, only when a .sub opens) */
	int first;             /* first sector held, -1 = none */
	int count;             /* sectors held: fewer than the window when the .sub ends in it */
	int bad;               /* first sector of a window whose read failed, -1 = none: not retried */
} SubCache;

void sub_cache_init(SubCache *c, unsigned char *data);

/* The 96 bytes of `sector`, or NULL: the sector is past the end of the .sub, negative, or in a
 * window whose read failed (that window is not read again; the others are). */
const unsigned char *sub_cache_get(SubCache *c, int sector, sub_cache_read_fn rd, void *ctx);

#endif
