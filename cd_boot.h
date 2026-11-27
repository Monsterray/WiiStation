/**
 * WiiStation - cd_boot.h
 *
 * The one reader of a disc's SYSTEM.CNF boot line and the one rule for a disc's serial ("SCUS94423").
 * Pure C (no libogc, no globals): tests/cd_boot_test.c runs the code the Wii runs.
 *
 * Before this there were three parsers and two serial rules (misc.c LoadCdrom and CdromReadId, and the
 * browser's disc_serial.c). The emulator's rule kept the case of the first letter and the folder of a
 * boot file in a subdirectory, the browser's did neither, so one disc could have two ids.
 *
 * Who uses the serial (all keep the upper-case "SCUS94423" form): the cover pack index, the per-game
 * settings, hacks, button and state files (CdromId), the Local and Test achievement sets' Game= lines.
 * The Official achievements do not use it: they hash the disc (rc_hash).
 **/

#ifndef CD_BOOT_H
#define CD_BOOT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CD_BOOT_EXE_MAX 256     /* the boot file's path as the loader looks it up */
#define CD_BOOT_SERIAL_MAX 10   /* nine characters and the end */
#define CD_ID_MAX 12            /* the room a caller gives cd_game_id (the browser's DS_SERIAL_MAX) */

typedef struct {
	/* The boot file as GetCdromFile looks it up: what follows "cdrom:" without its leading slashes, folders
	 * separated by backslashes, the ";1" kept ("SLUS_006.34;1", "EXE\SLUS_006.34;1"). */
	char exe[CD_BOOT_EXE_MAX];
	/* The disc's serial, upper case, never empty after a successful parse:
	 *   standard = 1: four letters and five digits taken from the boot file's name, as the PlayStation named
	 *     them (SLUS_008.92 -> SLUS00892, scus_941.83 -> SCUS94183). This is what the cover pack and the
	 *     achievement sets are keyed by.
	 *   standard = 0: a homebrew or odd name; the first nine letters and digits of the name (PADTEST.EXE ->
	 *     PADTESTEX), "SLUS99999" when it has none. The emulator still needs an id to key a game's settings
	 *     and cards by; the browser shows no cover for it. */
	char serial[CD_BOOT_SERIAL_MAX];
	int standard;
} cd_boot;

/* SYSTEM.CNF's text (n bytes, not necessarily terminated) -> the boot file and the serial.
 * Finds the BOOT line (any case, any spacing, any line order, CRLF or LF, "cdrom:" or "cdrom0:", either slash,
 * ";1" or none) and falls back to a "cdrom:" anywhere in the text. Returns 1, or 0 when there is none
 * (b is cleared). */
int cd_boot_parse(const char *text, size_t n, cd_boot *b);

/* The serial of a disc that has no SYSTEM.CNF but a PSX.EXE (the loader boots it): "SLUS99999", not standard. */
void cd_boot_psxexe(cd_boot *b);

/* ---- THE game id ----
 * One id for a game everywhere: the cover key, the Recent record, the per-game settings, hacks, button and state
 * files, the memory cards, the Local and Test achievement sets' Game= lines. cd_game_id is the one function that
 * decides it, for the emulator (misc.c CdromReadId, with the disc it has open) and for the browser (disc_serial.c
 * ds_game_serial, with the disc it read before the game is loaded). The rule, in order:
 *   1. the disc's standard serial (four letters and five digits from the boot file's name): names lie
 *      ("Crash Bandicoot 3 [SLUS-94244].cue" is SCUS94244 on the disc). CD_ID_DISC.
 *   2. the serial in the file's or its folder's name, when the disc gives no standard serial (a boot file with an
 *      odd name, a PS-X EXE disc, a disc that cannot be read). CD_ID_NAME.
 *   3. the homebrew id the emulator makes of the boot file's name (PADTESTEX), "SLUS99999" for none, when the name
 *      has no serial either. CD_ID_HOMEBREW. It keys the game's files; it is no cover key. Only a caller that
 *      gives it (disc->serial) gets it: the browser has no use for one.
 *   else "" (CD_ID_NONE).
 * path: the file the player picked (the .m3u, not its first disc), "" or NULL for none.
 * disc: the parse of the disc's SYSTEM.CNF, or NULL when it could not be read. */
enum { CD_ID_NONE = 0, CD_ID_DISC = 2, CD_ID_NAME = 3, CD_ID_HOMEBREW = 4 };
int cd_game_id(const char *path, const cd_boot *disc, char out[CD_ID_MAX]);

/* The serial in a file's name or, failing that, its folder's name ("Game [SCUS-94423].cue", ".../SLUS-00892/a.bin"):
 * four letters, an optional '-', '_' or ' ', five digits, standing alone, starting with S or P. 1 and the upper-case
 * "SCUS94423", or 0. A path of any slash kind, with or without a device. */
int cd_name_serial(const char *path, char out[CD_ID_MAX]);

/* 1 when s has the shape of a standard serial (four letters, five digits; case free): a stored id of any other
 * shape is a homebrew id and says nothing about a cover. */
int cd_serial_is_standard(const char *s);

#ifdef __cplusplus
}
#endif
#endif
