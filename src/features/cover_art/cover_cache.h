/* The explorer's covers (moved out of FileBrowserFrame.cpp): the cover of the focused game, when its
 * serial is known and the cover pack (<dev>:/wiistation/covers/index.txt, SD first, then USB) has a box
 * picture for it. The file is read only after the focus has rested on the game COVER_CACHE_REST frames,
 * so scrolling never decodes a picture. COVER_CACHE_SLOTS games keep their cover, so going back to a row
 * is instant. The menu draws the texture (FileBrowserFrame.cpp fbCoverDraw). Menu thread only. */
#ifndef COVER_CACHE_H
#define COVER_CACHE_H

#include "cover_art.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COVER_CACHE_REST	9	/* 150 ms: a held direction (up to 30 rows/s) never starts the slow work */
#define COVER_CACHE_SLOTS	16

/* Every slot and its picture go, and the focus. The ISO Info disc band calls it first (through
 * fbCoverForget): it shares cover_art's texture memory. */
void cover_cache_free(void);

/* Once per drawn frame, for file, the game file of the focused row ("" for none), and recentSerial, the
 * Recent record's serial for it. At most one slow step per call: the serial (ds_game_serial: that
 * record when it has the standard shape, else the disc itself once the focus has rested, else the
 * serial in the file's names), then the picture one call later, w x h. 1 and *tex = the cover when it
 * is loaded; 0 otherwise (none, or not yet). */
#ifdef HW_RVL
int cover_cache_focus(const char *file, const char *recentSerial, unsigned w, unsigned h, GXTexObj **tex);
#else
int cover_cache_focus(const char *file, const char *recentSerial, unsigned w, unsigned h, void **tex);
#endif

/* 1 once the cover of file is settled (loaded, or known to be none); 1 for "" too. */
int cover_cache_settled(const char *file);

#ifdef __cplusplus
}
#endif
#endif
