/* The Recent record in memory (moved out of FileBrowserFrame.cpp): sd:/wiistation/recent.ini, the last
 * games loaded (recent_list.h reads and writes the file). Read when the explorer opens (and the file again
 * after a game is recorded); the explorer's facts strip and Recent tab look rows up in it. A file that is
 * missing or damaged is an empty list. Also the saves count of one row (a stat of the game's .st0-.st9),
 * kept for the row it was made for so it is not redone every frame. Menu thread only. */
#ifndef RECENT_GAMES_H
#define RECENT_GAMES_H

#include "recent_list.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The record as last read (empty before the first recent_games_load). */
const recent_list *recent_games(void);
/* 1 once the file has been read at least once */
int recent_games_loaded(void);
/* Reads the file again. */
void recent_games_load(void);
/* A game was just loaded from path: record it (with the disc, serial, achievement set of the game now
 * loaded). Never fails loudly: no card folder, a full card or a read-only card leave the old file.
 * A lab run records it in memory only: recent.ini is not written. */
void recent_games_record(const char *path);
/* The record of the row whose path is name, or NULL. */
const recent_entry *recent_games_find(const char *name);

/* The saves count of the row index idx, for its game serial (-1 when serial is empty), counted again
 * only for another row or after recent_games_saves_reset. */
int recent_games_saves(int idx, const char *serial);
void recent_games_saves_reset(void);

/* Bumped on every read of the file and every saves reset: the explorer's facts strip and path line are
 * made again when it moves (FileBrowserFrame.cpp fbGenNow). */
unsigned recent_games_changes(void);

#ifdef __cplusplus
}
#endif
#endif
