/**
 * WiiStation - cdimg_util.h
 *
 * The pure helpers of cdriso.c (no libogc, no globals), so tests/cdimg_util_test.c runs them on the host:
 * the one case-blind extension check, the .cue FILE line, where a .cue's track file is looked for, a line
 * reader that never splits a line, and the 64-bit file offsets and sizes of the raw image path.
 **/

#ifndef CDIMG_UTIL_H
#define CDIMG_UTIL_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* True when path ends in ext (ext starts with the dot: ".pbp"), in any case. "Game.Pbp" is a ".pbp". */
int cd_ext_is(const char *path, const char *ext);

/* The longest cue line kept. A longer one is read whole and cut here, never split into two lines. */
#define CD_CUE_LINE 1024

/* Like fgets, but a line longer than n-1 bytes loses its tail instead of leaving it for the next call (the tail
 * of a long FILE line used to be read as a line of its own). NULL at end of file. */
char *cd_fgets_line(char *buf, int n, FILE *f);

/* The first word of a .cue line (TRACK, INDEX, FILE, ...), split at a space or a tab (strtok(line, " ") missed
 * a tab-indented "\tTRACK" and "FILE\t"a.bin""). Returns 1 and the word in out[n]; 0 for a blank line or a word
 * that does not fit. */
int cd_cue_keyword(const char *line, char *out, size_t n);

/* The file name of a .cue "FILE" line: FILE "a b.bin" BINARY, FILE a b.bin BINARY (unquoted, spaces allowed:
 * the trailing BINARY/MOTOROLA/WAVE/AIFF/MP3 is the file type, not part of the name), and FILE a.bin. Returns 1
 * and the name in out[n], or 0 when the line has no name or it does not fit. */
int cd_cue_file_name(const char *line, char *out, size_t n);

/* Where the track file of a cue FILE line is looked for, in order, as paths for fopen(): the name as written,
 * relative to the cue's folder ("Audio/track02.bin" -> "<cue folder>/Audio/track02.bin", backslashes made
 * slashes), then, when the name carries a folder or a drive ("C:\Rips\a.bin": a cue that names where its
 * dumper's PC kept the file), the base name beside the cue. Returns how many (0 to 2) were written to
 * out[0..1], each of n bytes; 0 when the path does not fit. */
int cd_cue_paths(const char *cue_path, const char *name, char out[2][1024], size_t n);

/* Byte offset of a sector: base + sector * size, in 64 bits (an int multiply wraps at 2 GiB: sector 912,262). */
int64_t cd_sector_offset(uint64_t base, int sector, int size);

/* The size of an open file in 64 bits, -1 on failure; the stream position is left at its end. */
int64_t cd_file_size(FILE *f);

#ifdef __cplusplus
}
#endif
#endif
