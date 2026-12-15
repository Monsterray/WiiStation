/* Which PS1 BIOS each file in the BIOS folder is, by its content, whatever its name (Docs/history/BIOS_SELECT.md).
 * Plain C, no libogc: the host test (tests/bios_pick_test.c) runs it on fake files.
 *
 * A file is a candidate when it is exactly 512 KB. It is identified, in this order:
 *   1. the MD5 of the whole file in the table of known dumps (bios_id.c: model, version, region, priority);
 *   2. else the text "System ROM Version x.y MM/DD/YY R" in it (R: J Japan, A USA, E Europe): a dump that is not
 *      in the table (a bad dump, a patched BIOS): the version and region shown in ISO Info;
 *   3. else unknown.
 * Only a known dump (1) serves any game of its region; the others are only their own game's <game>.bin (bios_pick.h).
 * Bigger files (PS2 and PS3 images) are not used: the emulator maps 512 KB and runs the BIOS up to its shell
 * (psxExecuteBios), which those never reach without a patch. Each is named in the log. The PSP's image
 * (PSXONPSP660.bin, 512 KB) is a known dump of every region, after each region's own (untested: no copy here).
 *
 * Reading 512 KB per file at every game load is slow on SD, so the folder keeps a cache, BIOS_ID_CACHE, with one
 * line per file: name, size, time, MD5 and the version text. Only a file that is new or whose size or time changed
 * is read; the cache is written again (ws_file_write_atomic) only when something changed. */
#ifndef BIOS_ID_H
#define BIOS_ID_H

#ifdef __cplusplus
extern "C" {
#endif

#define BIOS_SIZE      0x80000              /* a PS1 BIOS: 512 KB */
#define BIOS_ID_CACHE  "bios_ids.cache"     /* in the BIOS folder */
#define BIOS_ID_FILES  24                   /* the most files bios_scan lists */

enum { BIOS_ID_KNOWN, BIOS_ID_STRING, BIOS_ID_UNKNOWN };

/* Priorities, lower first (DuckStation's ranking): the table gives 5 (v3.0, and v2.2 SCPH-5000), 10 (most),
 * 20 (SCPH-102, PAL v4.4/4.5: extra region checks), 30 (a development BIOS), 50 (SCPH-1000 v1.0: bugs) and 90
 * (the PSP's and the PS3's, region-free, untested). OpenBIOS (BIOS_PRIO_LAST) is used only when no dump of any region
 * is there. */
#define BIOS_PRIO_STRING   60
#define BIOS_PRIO_LAST     95
#define BIOS_PRIO_UNKNOWN  100

typedef struct {
	const char *md5;       /* 32 lower-case hex digits */
	const char *model;     /* "SCPH-5501" */
	const char *version;   /* "3.0" */
	int region;            /* BIOS_REGION_* (bios_pick.h); BIOS_REGION_ANY for the region-free PSP image */
	int priority;
} bios_known_t;

typedef struct {
	char file[64];         /* the name in the BIOS folder */
	char md5[33];
	char model[16];        /* "SCPH-5501"; "" when not known */
	char version[8];       /* "3.0"; "" when not known */
	int region;            /* BIOS_REGION_*, -1 when not known */
	int priority;
	int kind;              /* BIOS_ID_* */
} bios_file_t;

/* The table of known dumps; *n gets its length */
const bios_known_t *bios_known_table(int *n);
/* For the host test only: a table to use instead (NULL: the built-in one again) */
void bios_known_override(const bios_known_t *table, int n);

/* The MD5 of data[size] as 32 hex digits, and its version text ("4.1" and 'E'; "" and 0 when there is none) */
void bios_hash(const unsigned char *data, unsigned long size, char md5[33], char ver[8], char *region_letter);

/* f's identity from its MD5 and version text (f->file is left as it is) */
void bios_identify(const char *md5, const char *ver, char region_letter, bios_file_t *f);

/* Fill list (at most max) with the usable BIOS files of dir, through the cache. Returns how many. *hashed (when
 * not NULL) gets the number of files that were read and hashed. */
int bios_scan(const char *dir, bios_file_t *list, int max, int *hashed);

/* "SCPH-5501 v3.0 (USA)", "v4.1 (Europe), not a known dump", "unknown BIOS" */
void bios_describe(const bios_file_t *f, char *buf, int len);

/* Where bios_scan and the pick write their log lines (tty.log on the Wii); NULL: nowhere */
extern void (*bios_log)(const char *line);

#ifdef __cplusplus
}
#endif

#endif
