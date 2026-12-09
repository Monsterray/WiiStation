/**
 * WiiStation - shot_pack.h
 *
 * The thumbnail pack: one file per game holding the 128 x 96 thumbnails of its screenshots (MENU_PLAN 3.4, the
 * screenshot grid) and the next screenshot number. screenshot.c keeps it at
 * sd:/wiistation/screenshots/thumbs/<CdromId>.pak; this file is the format and its plain-C logic (stdio and
 * readdir only, so the host tests run it: tests/shot_pack_test.c).
 *
 * The file, all numbers big-endian:
 *   0     "WSTP"
 *   4     u8 version (1), u8 0, u16 count: screenshots listed
 *   8     u16 next: the number the next screenshot of this game gets (one past the highest ever listed)
 *   10    u16 nrec: record slots the file holds
 *   12    u32 check: FNV-1a of bytes 0-11 and of the count entries
 *   16    count entries of 8 bytes, the numbers ascending: u16 num (the n of <CdromId>_<n>.png), u16 rec (its
 *         record slot, 0xFFFF while it has no thumbnail yet), u32 sum (FNV-1a of the record); zeros after them
 *   8192  the records: slot r at 8192 + r * 36,864, each 128 x 96 RGB, rows top to bottom (the state picture:
 *         5-bit channels widened to 8). 36,864 B is 72 sectors, so each record starts on a sector.
 *
 * Nothing is trusted blindly: a file with a bad magic, version, check or order is no pack (the caller makes a new
 * one from one listing of the folder); a file cut short keeps the records that are whole; a record whose sum does
 * not match is made again. A slot no entry names is free and the next thumbnail reuses it. A record is written
 * before the header that names it, so a write cut short loses at most that thumbnail.
 *
 * Memory: a ShotPackFile is about 25 KB (the header, a folder listing bitmap, the index); screenshot.c takes it
 * from MEM2 for the length of one call.
 **/

#ifndef SHOT_PACK_H
#define SHOT_PACK_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SHOT_PACK_HEAD 8192u                 /* the header and index; the records start here */
#define SHOT_PACK_MAX 1022u                  /* entries: (8192 - 16) / 8. A game with more lists its newest 1022 */
#define SHOT_PACK_REC (128u * 96u * 3u)      /* one thumbnail, 36,864 B (SHOT_THUMB_BYTES) */
#define SHOT_PACK_NOREC 0xFFFFu              /* an entry with no thumbnail yet */
#define SHOT_PACK_NUM_MAX 65534u             /* the highest screenshot number */
#define SHOT_PACK_PAGE 64u                   /* the most thumbnails one shot_pack_read takes */

typedef struct {
	unsigned count;                          /* entries, num ascending */
	unsigned nrec;                           /* record slots in the file */
	unsigned next;                           /* the next screenshot number, 1 .. SHOT_PACK_NUM_MAX + 1 */
	int dirty;                               /* the header must be written */
	unsigned short num[SHOT_PACK_MAX];
	unsigned short rec[SHOT_PACK_MAX];
	unsigned sum[SHOT_PACK_MAX];
} ShotPack;

typedef struct {
	unsigned char head[SHOT_PACK_HEAD];      /* the header as read or written (first: aligned with the struct) */
	unsigned char seen[65536 / 8];           /* shot_pack_scan: the numbers found in the folder */
	ShotPack p;
	FILE *f;                                 /* the open pack, or NULL */
} ShotPackFile;

/* --- the index (no file) --- */
void shot_pack_init(ShotPack *p);            /* empty, next 1, dirty */
/* head (SHOT_PACK_HEAD bytes, the start of a file of filesize bytes) into p. 1: a pack (records past the end of
 * the file dropped, p->dirty then set); 0: not a pack (p is empty). */
int shot_pack_parse(ShotPack *p, const unsigned char *head, long filesize);
void shot_pack_format(const ShotPack *p, unsigned char *head);   /* p as the header (SHOT_PACK_HEAD bytes) */
int shot_pack_find(const ShotPack *p, unsigned num);   /* num's entry, or -1 */
/* num's entry, added (no record) when it is not there; next moves past num. When the index is full the lowest
 * number makes room if num is higher. -1: num out of range, or full of higher numbers. */
int shot_pack_add(ShotPack *p, unsigned num);
int shot_pack_remove(ShotPack *p, unsigned num);       /* 1 removed (its record slot is free), 0 not listed */
/* A record slot for entry i (the lowest slot no entry names, else a new one at the end), set in rec[i]. -1: none */
int shot_pack_alloc(ShotPack *p, int i);
unsigned shot_pack_sum(const unsigned char *rgb);       /* FNV-1a of SHOT_PACK_REC bytes */
/* n when name is "<id>_<n>.png" (case of the letters ignored, n 1 .. SHOT_PACK_NUM_MAX), else 0 */
unsigned shot_name_num(const char *name, const char *id);
int shot_pack_newest(const ShotPack *p, unsigned short *nums, int max);   /* numbers newest first; how many */

/* --- the file (stdio) --- */
/* Opens the pack at path and reads its header. 1: pf->f is open (read and write), pf->p its index; 0: no file
 * or not a pack (pf->f NULL, pf->p empty). */
int shot_pack_open(ShotPackFile *pf, const char *path);
/* A new file at path (an old one is replaced) holding pf->p's header and no records (nrec 0). 0, or -1. */
int shot_pack_create(ShotPackFile *pf, const char *path);
/* One listing of dir: the entries become the numbers of id's PNGs there (added without records, gone ones
 * removed). The number of PNGs found, or -1 when dir cannot be read (pf->p unchanged). */
int shot_pack_scan(ShotPackFile *pf, const char *dir, const char *id);
/* The records of nums[0..n) (n up to SHOT_PACK_PAGE) read into buf (room for n records), each run of consecutive
 * slots in one read. pic[i] is where nums[i]'s thumbnail landed, NULL when it has none (not listed, no record, a
 * bad sum: then the entry loses its record, to be made again). Returns how many landed; a place in buf that no
 * pic[] names is free for the caller. */
int shot_pack_read(ShotPackFile *pf, const unsigned short *nums, int n, unsigned char *buf, unsigned char **pic);
/* rgb (SHOT_PACK_REC) as num's thumbnail, num listed if it was not; written at once, the header at close.
 * 0, or -1 (no file, full, a write failed). */
int shot_pack_put(ShotPackFile *pf, unsigned num, const unsigned char *rgb);
/* Writes the header when it changed and closes the file. 0, or -1 when a write failed. */
int shot_pack_close(ShotPackFile *pf);

#ifdef __cplusplus
}
#endif

#endif
