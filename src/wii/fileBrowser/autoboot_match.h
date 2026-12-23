/* Which entry of a folder's listing an autoboot names: a forwarder's or autoboot.txt's file name, or a chain's.
 *
 * Pure C with no libogc and no file system calls (tests/autoboot_match_test.c): the caller gives the listing.
 * Only file names are compared, in any letter case; the folder part of the entries and of the wanted name is ignored.
 * The first rule that finds an entry wins:
 *   1. the file itself: "Frogger (USA).cue";
 *   2. the sheet the browser shows in place of a data file: "Frogger (USA).mdf" is listed as "Frogger (USA).mds"
 *      (cd_data_sheet_exts), and "Frogger (USA) (Track 2).bin" as "Frogger (USA).cue";
 *   3. for a name with no disc-image extension ("Frogger"), the first entry that holds it.
 * A complete file name that is not there matches nothing: a missing "Frogger.cue" must not start "Super Frogger.cue". */
#ifndef AUTOBOOT_MATCH_H
#define AUTOBOOT_MATCH_H

#ifdef __cplusplus
extern "C" {
#endif

/* The path (or name) of entry i, or NULL for one that is no file (a folder). */
typedef const char *(*autoboot_entry_fn)(void *ud, int i);

/* The index of the entry `wanted` names, 0..count-1, or -1 when there is none. */
int autoboot_match(const char *wanted, int count, autoboot_entry_fn entry, void *ud);

#ifdef __cplusplus
}
#endif
#endif
