/**
 * WiiStation - m3u.h
 *
 * An .m3u playlist names the discs of one game, one image per line:
 *
 *     #EXTM3U
 *     Final Fantasy IX (USA) (Disc 1).cue
 *     Final Fantasy IX (USA) (Disc 2).cue
 *
 * The parser is the only one: the file browser's disc count, the loader (disc 1) and the disc change prompt (every
 * disc) all use it. Pure C, no libogc: tests/m3u_test.c runs it on the host.
 *
 * What a playlist may hold (the files real front ends write): a UTF-8 byte order mark, CRLF, CR or LF line ends,
 * "#" lines (#EXTM3U, #EXTINF, comments), blank lines, spaces and tabs around a line, no final line end, and either
 * kind of slash. A line is an image path. It is absolute when it has a device ("sd:/games/a.cue") or starts with a
 * slash ("/games/a.cue": the playlist's own device), else it is relative to the folder the playlist is in.
 **/

#ifndef M3U_H
#define M3U_H

#ifdef __cplusplus
extern "C" {
#endif

#define M3U_PATH 384   /* the longest path kept, with its end byte (the same as next_disc.h's ND_PATH) */

/* The entries of the playlist in text[0..n): the number of entries. At most max of them are written to
 * out[0..max), as full paths (see above) joined to m3u_path, the playlist's own path ("sd:/wiistation/a.m3u").
 * An entry whose path would not fit M3U_PATH is written as "" so the entries keep their numbers: the caller
 * reports it as one that does not open. out may be NULL to only count (m3u_path is then not read). */
int m3u_parse(const char *text, unsigned n, const char *m3u_path, char (*out)[M3U_PATH], int max);

/* The number of discs in the playlist: m3u_parse without the paths. */
int m3u_count(const char *text, unsigned n);

/* What m3u_load found wrong with a playlist that the entries alone do not show. Nothing is dropped silently:
 * the loader refuses a playlist with either set and says which. */
struct m3u_report {
	int too_long;   /* the number (from 1) of the first entry whose path does not fit M3U_PATH, else 0 */
	int cut;        /* 1 when the file is longer than M3U_READ: the entries after that point were not read */
};

/* m3u_parse of the playlist file at path (its first M3U_READ bytes, cut at a line end): the number of entries, or
 * -1 when the file does not open. The paths in out are joined to path itself. out and rep may be NULL. */
#define M3U_READ 65536   /* 64 KiB: about 170 discs at the longest path; the old 4096 cut a long list unseen */
int m3u_load(const char *path, char (*out)[M3U_PATH], int max, struct m3u_report *rep);

/* m3u_load without the report. */
int m3u_read(const char *path, char (*out)[M3U_PATH], int max);

#ifdef __cplusplus
}
#endif
#endif
