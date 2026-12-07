/* Which BIOS file a game starts with (Docs/plans/BIOS_SELECT.md). Plain C, no libogc: the host test
 * (tests/bios_pick_test.c) runs it on a fake BIOS folder. biosSelect.cpp calls it at every game load.
 *
 * The order, first file that exists wins:
 *   1. the game's own BIOS: the game file's name without its extension, plus ".bin" (Crash.chd -> Crash.bin);
 *   2. the disc's region:   Japan SCPH1000, SCPH5500; USA SCPH1001, SCPH5501; Europe SCPH1002, SCPH5502;
 *   3. the other regions:   a Japan disc tries USA then Europe, a USA disc Japan then Europe, a Europe disc
 *                           USA then Japan (the two NTSC regions first for an NTSC disc);
 *   4. none of them:        the disc region's first file, marked missing (the file the player should add). */
#ifndef BIOS_PICK_H
#define BIOS_PICK_H

#ifdef __cplusplus
extern "C" {
#endif

enum { BIOS_REGION_J, BIOS_REGION_U, BIOS_REGION_E, BIOS_REGIONS };
enum { BIOS_PICK_GAME, BIOS_PICK_REGION, BIOS_PICK_OTHER, BIOS_PICK_MISSING };

typedef struct {
	char file[64];      /* the file in the BIOS folder, no slash: "SCPH1001.BIN", "Crash.bin" */
	int kind;           /* BIOS_PICK_* */
	int disc_region;    /* BIOS_REGION_* of the disc */
	int bios_region;    /* BIOS_REGION_* of the file; -1 for the game's own BIOS */
} bios_pick_t;

/* The disc's region from its serial ("SLPS01234" -> J). A serial with no known prefix (a homebrew id, a
 * PS-X EXE, no disc) gives E when pal is set, else U: the same answer as the PAL/NTSC detection. */
int bios_disc_region(const char *serial, int pal);

/* Fill out for a game: dir is the BIOS folder, game_file the game's file name (no folder; "" for none),
 * exists(path) says whether a file is there. */
void bios_pick(const char *dir, const char *game_file, int region, int (*exists)(const char *path), bios_pick_t *out);

const char *bios_region_name(int region);   /* "Japan", "USA", "Europe" */

/* The debug log's line: "BIOS: SCPH1001.BIN (USA) for a Japan disc: no Japan BIOS" */
void bios_pick_reason(const bios_pick_t *p, char *buf, int len);

#ifdef __cplusplus
}
#endif

#endif
