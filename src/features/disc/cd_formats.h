/**
 * WiiStation - cd_formats.h
 *
 * THE table of the disc file formats WiiStation opens: which extensions, what each one is (a sheet that names
 * the data, a data file, a self-contained image, a playlist, a PS-X EXE), the label the explorer shows, and the
 * order the next-disc lookup prefers. Before, five places kept their own list (the browser's listing, the
 * explorer's labels, the next-disc ranks, the serial reader and cdriso's retry lists) and they had drifted:
 * .cbn was in four of them, .cbin in one.
 *
 * Also cd_path_with_ext: "the same file with another extension", whatever the extension's length. cdriso.c
 * cut a fixed 4 characters ("Game.cbin" became "Game..cue", so a .cbin never found its .cue).
 *
 * Pure C, no libogc, no globals: tests/cd_formats_test.c runs it on the host.
 **/

#ifndef CD_FORMATS_H
#define CD_FORMATS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	CDF_SHEET = 1,		/* .cue .ccd .toc .mds: names or describes the data file(s); the browser hides the data file beside it */
	CDF_DATA,		/* .bin .img .mdf: the data of a sheet (listed alone when no sheet is beside it) */
	CDF_SINGLE,		/* .iso .pbp .cbn .cbin .chd: the whole image in one file */
	CDF_PLAYLIST,		/* .m3u: one game's discs */
	CDF_EXE,		/* .exe: a PS-X EXE, booted without a disc */
	CDF_UNSUPPORTED		/* .zip .7z .rar .mdx .ecm .nrg .cdi: listed dimmed, "not supported"; the loader never opens it. Not a format
				   of ei_format (no tag), never next_disc */
};

typedef struct {
	const char *ext;	/* lower case, no dot: "cue" */
	const char *label;	/* the explorer's tag: "CUE" */
	int role;		/* CDF_* */
	int next_disc;		/* 1: the next-disc lookup (next_disc.c) treats it as a disc image; the rank is the table order */
} cd_format;

/* The table, in the next-disc preference order (a .cue beats the .bin beside it); *count = its length. */
const cd_format *cd_formats(int *count);

/* The format of a path (or name): its last extension, in any case, taken from the final path component
 * ("Games.d/Game" has none). NULL for an extension that is not in the table, for none, and for a trailing dot. */
const cd_format *cd_format_of(const char *path);

/* 1 when the browser lists a file with this name (every row of the table, the unsupported ones too: they are
 * listed dimmed). */
int cd_format_listed(const char *path);

/* The position of the format among the next_disc ones, in table order (0 = best); -1 when it is none. */
int cd_format_rank(const char *path);

/* 1 for a PS-X EXE ".exe" (any case; ".exe" must end the name: "a.exe.cue" is a cue). */
int cd_is_exe(const char *path);

/* path with its last extension replaced by ext (which starts with the dot: ".cue"), or ext appended when there
 * is none. out may be path itself. Returns 1, or 0 and out = "" when it does not fit in size bytes. */
int cd_path_with_ext(char *out, size_t size, const char *path, const char *ext);

/* The same, with the extension in capitals (".CUE"), for shares whose names are case-sensitive. */
int cd_path_with_ext_upper(char *out, size_t size, const char *path, const char *ext);

/* The data files a sheet may sit beside, best first, for the sheet's extension (".ccd" -> ".img", ".bin";
 * ".mds" -> ".mdf"; with or without the dot, any case), NULL-terminated; NULL for any other extension. */
const char *const *cd_sheet_data_exts(const char *sheet_ext);

/* The other way: the sheets that hide a data file in the browser (fileBrowser-libfat.c), for the data file's
 * extension (".bin" -> ".cue", ".toc"; ".img" -> ".ccd", ".cue"; ".mdf" -> ".mds"; with or without the dot, any
 * case), NULL-terminated; NULL for any other extension. */
const char *const *cd_data_sheet_exts(const char *data_ext);

/* Every data-file extension, in the order cdriso.c tries them when the file picked turns out to be a sheet
 * (".bin", ".img", ".mdf"), NULL-terminated. */
const char *const *cd_data_exts(void);

#ifdef __cplusplus
}
#endif
#endif
