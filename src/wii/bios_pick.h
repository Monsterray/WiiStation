/* Which BIOS file a game starts with (Docs/history/BIOS_SELECT.md). Plain C, no libogc: the host test
 * (tests/bios_pick_test.c) runs it on a fake BIOS folder. biosSelect.cpp calls it at every game load.
 *
 * The files are known by their content, whatever their names (bios_id.h: bios_scan). First match wins:
 *   1. the game's own BIOS: the game file's name without its extension, plus ".bin" (Crash.chd -> Crash.bin);
 *                           any 512 KB file, known dump or not;
 *   2. the disc's region:   the best known dump (MD5 in bios_id.c's table) of that region: lowest priority (v3.0
 *                           first, SCPH-102 and SCPH-1000 v1.0 last, the region-free PSP image after them), then
 *                           the newer version, then the name;
 *   3. the other regions:   the same, a Japan disc trying USA then Europe, a USA disc Japan then Europe, a Europe
 *                           disc USA then Japan (the two NTSC regions first for an NTSC disc);
 *   4. none of them:        the disc region's classic name (SCPH1000/1001/1002.BIN), marked missing.
 * A file whose MD5 the table does not know (patched, a bad or unlisted dump) is only its own game's BIOS: steps 2-3
 * skip it, with a log line, so a patched per-game BIOS never reaches another game. */
#ifndef BIOS_PICK_H
#define BIOS_PICK_H

#include "bios_id.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { BIOS_REGION_J, BIOS_REGION_U, BIOS_REGION_E, BIOS_REGIONS };
#define BIOS_REGION_ANY BIOS_REGIONS   /* a region-free BIOS (the PSP's): a candidate of every region, never a disc's */
enum { BIOS_PICK_GAME, BIOS_PICK_REGION, BIOS_PICK_OTHER, BIOS_PICK_MISSING };

typedef struct {
	char file[64];      /* the file in the BIOS folder, no slash: "SCPH1001.BIN", "Crash.bin" */
	int kind;           /* BIOS_PICK_* */
	int disc_region;    /* BIOS_REGION_* of the disc */
	int bios_region;    /* BIOS_REGION_* of the file; -1 for the game's own BIOS */
	bios_file_t id;     /* what the file is (bios_id.h); kind BIOS_ID_UNKNOWN and no MD5 when it was not in the scan */
} bios_pick_t;

/* The disc's region from its serial ("SLPS01234" -> J). A serial with no known prefix (a homebrew id, a
 * PS-X EXE, no disc) gives E when pal is set, else U: the same answer as the PAL/NTSC detection. */
int bios_disc_region(const char *serial, int pal);

/* Fill out for a game: dir is the BIOS folder, game_file the game's file name (no folder; "" for none),
 * exists(path) says whether a file is there, files[n] the folder's BIOS files (bios_scan). */
void bios_pick(const char *dir, const char *game_file, int region, int (*exists)(const char *path),
	const bios_file_t *files, int n, bios_pick_t *out);

const char *bios_region_name(int region);   /* "Japan", "USA", "Europe", "any region" */

/* The debug log's line: "BIOS: SCPH1001.BIN, SCPH-1001 v2.2 (USA), for a Japan disc: no Japan BIOS" */
void bios_pick_reason(const bios_pick_t *p, char *buf, int len);

#ifdef __cplusplus
}
#endif

#endif
