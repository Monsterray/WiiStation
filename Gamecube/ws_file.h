/* ws_file.h - replace a file so that a power cut never leaves it half written.
 *
 *   char tmp[64];
 *   FILE *f = ws_atomic_open(path, tmp, sizeof tmp);   // writes <path>.tmp
 *   if (f) { fprintf(f, ...); ok = !ws_atomic_commit(f, tmp, path); }
 *
 * The new text goes to <path>.tmp; only when it is complete and closed does it take the old
 * file's place. FAT's rename does not replace an existing file, so the old one is removed
 * first: a power cut in that short gap leaves no <path> but a complete <path>.tmp, never a
 * half-written <path>. Every reader calls ws_atomic_recover(path) first, which finishes that
 * rename. Plain stdio, so it also runs in the host tests (tests/ws_file_test.c).
 */
#ifndef WS_FILE_H
#define WS_FILE_H

#include <stdio.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opens <path>.tmp for writing ("wb") and puts its name in tmp. NULL if the name does not fit
 * or the file cannot be made; the old file is then untouched. */
FILE *ws_atomic_open(const char *path, char *tmp, size_t tmp_size);

/* Closes f and puts tmp in path's place. 0 on success. -1 if a write or the close failed (tmp
 * is removed, the old file is untouched) or the rename failed (tmp, the only complete copy,
 * is kept). */
int ws_atomic_commit(FILE *f, const char *tmp, const char *path);

/* Before a read of path: when path is missing and <path>.tmp exists (a power cut or a failed
 * rename between ws_atomic_commit's remove and rename), renames <path>.tmp to path.
 * When both exist, path is kept and <path>.tmp is left alone: path is the last complete save,
 * the tmp is a write that never committed, and the next ws_atomic_open truncates it.
 * 1 renamed, 0 nothing to do, -1 the rename failed. One limit: a power cut during the very
 * first save (no path yet) can leave a partial tmp, which this then takes as path. */
int ws_atomic_recover(const char *path);

#ifdef __cplusplus
}
#endif

#endif
