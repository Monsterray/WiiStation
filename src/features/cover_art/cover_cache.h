/* The explorer's covers (moved out of FileBrowserFrame.cpp): the cover of a game file, when its serial is
 * known and the cover pack (<dev>:/wiistation/covers/index.txt, SD first, then USB) has a box picture for it.
 * A worker thread below the menu's priority does the slow work (the serial from the disc when the Recent record
 * has none, the index, the file, the decode) while the menu waits for the next frame, so no frame waits for a
 * cover. It loads the focused game first, then the files of cover_cache_want in order: the shown rows, then the
 * next and the previous page, so a cover is there before the focus comes to it. COVER_CACHE_SLOTS games keep
 * their cover. The menu draws the texture (FileBrowserFrame.cpp fbCoverDraw). Called from the menu thread only.
 * A key that ends in '/' is a folder (an SD or USB folder row): the worker finds its first game with the resolver
 * (cover_cache_resolver), so the menu thread lists no folder for a cover. */
#ifndef COVER_CACHE_H
#define COVER_CACHE_H

#include "cover_art.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COVER_CACHE_REST	9	/* 150 ms: a DVD image's serial is read (on the menu thread) only after this rest */
#define COVER_CACHE_SLOTS	48	/* 48 x 48 x 2 bytes each in MEM2: 216 KiB at most */
#define COVER_CACHE_WANT	32	/* the longest cover_cache_want list */

/* The first game file inside folder dir (no trailing '/') into path: 1, or 0 for none. Runs on the worker
 * thread, so it must list without the menu thread's state (fileBrowser_libfat_list). */
typedef int (*cover_cache_resolve_fn)(const char *dir, char *path, unsigned size);
void cover_cache_resolver(cover_cache_resolve_fn fn);

/* Every slot and its picture go, and the focus and the wanted list; does not wait for the worker (it drops the
 * cover it is on). The ISO Info disc band calls it first (through fbCoverForget). */
void cover_cache_free(void);

/* cover_cache_free, then waits until the worker is idle (at most one cover's decode): before a game starts
 * (PlayGame_run, PlayGame.cpp), so it never runs, or holds its buffers, during play. */
void cover_cache_stop(void);

/* The game files to load ahead, most wanted first (at most COVER_CACHE_WANT: the rest are left out), with their
 * Recent record serials (recents may be NULL; "" none); the first `visible` are the rows on the screen (only
 * the timing build uses that). Replaces the last list; covers no longer on it stay until their slot is needed. */
void cover_cache_want(const char *const *files, const char *const *recents, int n, int visible, unsigned w, unsigned h);

/* Once per drawn frame, for file, the game file of the focused row ("" for none), and recentSerial, the
 * Recent record's serial for it (ds_game_serial: that record when it has the standard shape, else the disc,
 * else the serial in the file's names). Asks the worker for it first. 1 and *tex = the cover (w x h) when it
 * is loaded; 0 otherwise (none, or not yet). */
#ifdef HW_RVL
int cover_cache_focus(const char *file, const char *recentSerial, unsigned w, unsigned h, GXTexObj **tex);
#else
int cover_cache_focus(const char *file, const char *recentSerial, unsigned w, unsigned h, void **tex);
#endif

/* 1 once the cover of file is settled (loaded, or known to be none); 1 for "" too. */
int cover_cache_settled(const char *file);

#ifdef EXPLORER_TIMING
/* The timing build's log, sd:/wiistation/explorer_time.log (menu thread), and the ticks it has taken in all */
void cover_timing_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
extern unsigned long long cover_timing_log_ticks;
#endif

#ifdef __cplusplus
}
#endif
#endif
