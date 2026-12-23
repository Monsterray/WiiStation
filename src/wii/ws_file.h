/* ws_file.h - the card file helpers: read a whole file, replace a file so that a power cut never
 * leaves it half written, and make the folders a path needs.
 *
 *   size_t n;
 *   u8 *png = ws_file_read(path, 9, MAX_FILE, &n, WS_FILE_MEM2);      // the whole file, or NULL
 *   ws_mkdirs(WS_ACH_BADGES_DIR);                                     // sd:/wiistation/achievements/badges
 *   ok = !ws_file_write_atomic(path, buf, len);                       // one buffer
 *
 *   char tmp[64];
 *   FILE *f = ws_atomic_open(path, tmp, sizeof tmp);   // writes <path>.tmp
 *   if (f) { fprintf(f, ...); ok = !ws_atomic_commit(f, tmp, path); }
 *
 * The new text goes to <path>.tmp; only when it is complete and closed does it take the old
 * file's place. FAT's rename does not replace an existing file, so the old one is removed
 * first: a power cut in that short gap leaves no <path> but a complete <path>.tmp, never a
 * half-written <path>. A reader that must not lose the file calls ws_atomic_recover(path) first
 * (or ws_file_read with WS_FILE_RECOVER), which finishes that rename. Plain stdio, so it also
 * runs in the host tests (tests/ws_file_test.c).
 */
#ifndef WS_FILE_H
#define WS_FILE_H

#include <stdio.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reading a whole file ------------------------------------------------------------------- */

#define WS_FILE_MEM2    1u   /* the buffer is in MEM2 (_mem2_malloc, free it with _mem2_free); else malloc/free.
                              * The PC build has no MEM2: malloc either way. */
#define WS_FILE_NUL     2u   /* one byte more, set to 0, after the data (not counted in *len): text */
#define WS_FILE_RECOVER 4u   /* when path cannot be opened, ws_atomic_recover(path) and try again */
#define WS_FILE_CHUNKED 8u   /* read in 16 KiB pieces: a file call of another thread waits at most one piece for the
                              * device (libfat holds it for a whole read); the explorer's cover worker */

/* The whole file in one new buffer, when its size is from min to max bytes (both included; a
 * min below 1 counts as 1, so an empty file is never read). *len (when len is not NULL) gets
 * the size. NULL when the file is missing, is out of bounds, or cannot be read in full, or when
 * there is no memory; *len is then not changed. */
void *ws_file_read(const char *path, size_t min, size_t max, size_t *len, unsigned flags);

/* Replacing a file ----------------------------------------------------------------------- */

/* Opens <path>.tmp for writing ("wb") and puts its name in tmp. NULL if the name does not fit
 * or the file cannot be made; the old file is then untouched. A <path>.tmp with no <path> is the
 * only copy there is (ws_atomic_recover): it takes path's place first, and when it cannot, the
 * answer is NULL rather than a write over it. */
FILE *ws_atomic_open(const char *path, char *tmp, size_t tmp_size);

/* Closes f and puts tmp in path's place. 0 on success. -1 if a write or the close failed (tmp
 * is removed, the old file is untouched). -2 if the rename failed: the old file is gone and
 * tmp, the only complete copy, is kept for ws_atomic_recover. */
int ws_atomic_commit(FILE *f, const char *tmp, const char *path);

/* buf[len] as the new content of path, through ws_atomic_open/ws_atomic_commit: the same 0, -1
 * and -2. The folder must exist (ws_mkdirs). */
int ws_file_write_atomic(const char *path, const void *buf, size_t len);

/* Before a read of path: when path is missing and <path>.tmp exists (a power cut or a failed
 * rename between ws_atomic_commit's remove and rename), renames <path>.tmp to path.
 * When both exist, path is kept and <path>.tmp is left alone: path is the last complete save,
 * the tmp is a write that never committed, and the next ws_atomic_open truncates it.
 * 1 renamed, 0 nothing to do, -1 the rename failed or the device could not say what is there (any
 * stat error but ENOENT). One limit: a power cut during the very
 * first save (no path yet) can leave a partial tmp, which this then takes as path. */
int ws_atomic_recover(const char *path);

/* Folders -------------------------------------------------------------------------------- */

/* mkdir -p for the folders in path, up to its last '/': the folders a file needs
 * ("sd:/wiistation/saves/x.mcd" makes sd:/wiistation and sd:/wiistation/saves), or a folder
 * itself when path ends in '/' (ws_mkdirs(WS_ACH_BADGES_DIR)). The part up to the first '/'
 * ("sd:", "usb:") is a device and is never made. A folder that exists is no error. 0 when
 * every mkdir was tried; -1 when path is longer than ws_mkdirs takes (511 bytes): then nothing
 * is made, rather than a folder with a cut name. */
int ws_mkdirs(const char *path);

#ifdef __cplusplus
}
#endif

#endif
