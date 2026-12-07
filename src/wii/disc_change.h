/**
 * WiiStation - disc_change.h
 *
 * A game asks for another disc. The CD drive emulation notices it (cdrom.c, Docs/reference/DISC_CHANGE.md) and calls
 * cdrDiscChangeRequested(), which is defined here. The emulation then stops; Func_PlayGame (menu/MainFrame.cpp)
 * sees discChange_pending(), shows the prompt page (menu/DiscChangeFrame.cpp) with the game's discs from
 * discChange_list(), swaps with discChange_swap() and goes on. The page is the only front end. A test script
 * can answer a request itself ("discswapauto", statetool.cpp).
 *
 * The DiscChange setting decides what the prompt does on its own: Ask waits for an answer, Auto counts down and
 * swaps to the next disc.
 **/

#ifndef DISC_CHANGE_H
#define DISC_CHANGE_H

#include "fileBrowser/next_disc.h"   /* ND_PATH */
#include "wiiSXconfig.h"             /* discChange, the DiscChange setting */

#ifdef __cplusplus
extern "C" {
#endif
#include "fileBrowser/fileBrowser.h"   /* fileBrowser_file (its header has no extern "C" of its own) */

#define DC_MAX_DISCS 8    /* two rows of four buttons on the prompt page (MenuEngine.h MAX_SLOTS) */
#define DC_LABEL     16

typedef struct {
	char label[DC_LABEL];   /* "Disc 2": its number from the name when it has one, else its place in the list */
	char path[ND_PATH];     /* the image to load */
	int  pbpDisc;           /* -1: an image of its own; else the disc inside the multi-disc PBP at path */
} dc_disc;

typedef struct {
	dc_disc disc[DC_MAX_DISCS];
	int n;         /* how many discs there are (1: no other disc was found) */
	int current;   /* the one in the drive */
	int next;      /* the disc after it, wrapping to the first; -1 when there is no other disc */
} dc_list;

/* 1 from the vblank the game's request stopped the emulation until discChange_clear(). Not for a test script's
 * request, which swaps by itself. */
int  discChange_pending(void);
void discChange_clear(void);

/* A line for perf.log, in a chained (test) run only. */
void discChange_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* One perf.log line at a chain game's end: how often the disc detector looked, armed and asked. It shows whether
 * a game that must not ask (a false-positive test) was watched at all. */
void discChange_logSummary(void);

/* The playlist step of loading a game (loadISO, before it closes the game that runs). A file that is not an
 * .m3u: 0, and the game has no playlist. An .m3u: its first disc replaces file->name, its discs are kept for
 * discChange_list, and 0. When the playlist does not open, is empty or its first disc is missing: -1, file is
 * unchanged, the game that runs goes on, and discChange_playlistError() says why in a few short lines. When the
 * share it is on does not come up: fileBrowser_waitForShare's SMB_ code (a loading box shows meanwhile). */
int  discChange_openPlaylist(fileBrowser_file *file);
const char *discChange_playlistError(void);

/* The game's discs: the playlist's entries when the game was loaded from an .m3u, the images of a multi-disc PBP,
 * else the folder's (next_disc.h). Always at least the disc in the drive. */
void discChange_list(dc_list *out);

/* Puts disc i of list in the drive (loadISOSwap). 0 on success; -1 when it does not open: the old disc is then
 * still in the drive and the game goes on. */
int  discChange_swap(const dc_list *list, int i);

/* The request is answered, swapped or kept: the detector stays quiet until the game stops the motor again. */
void discChange_answered(void);

#ifdef __cplusplus
}
#endif
#endif
