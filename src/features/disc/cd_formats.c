/**
 * WiiStation - cd_formats.c
 * The disc format table (cd_formats.h).
 **/

#include "cd_formats.h"

#include <ctype.h>
#include <string.h>

/* Table order = next-disc preference: .cue beats the .bin beside it, a single-file image beats a sheet's data. */
static const cd_format FORMATS[] = {
	{ "cue",  "CUE",  CDF_SHEET,    1 },
	{ "chd",  "CHD",  CDF_SINGLE,   1 },
	{ "pbp",  "PBP",  CDF_SINGLE,   1 },
	{ "iso",  "ISO",  CDF_SINGLE,   1 },
	{ "ccd",  "CCD",  CDF_SHEET,    1 },
	{ "mds",  "MDS",  CDF_SHEET,    1 },
	{ "toc",  "TOC",  CDF_SHEET,    1 },
	{ "cbn",  "CBN",  CDF_SINGLE,   1 },
	{ "cbin", "CBIN", CDF_SINGLE,   1 },	/* the same CISO image as .cbn (cdriso.c handlecbin) */
	{ "img",  "IMG",  CDF_DATA,     1 },
	{ "bin",  "BIN",  CDF_DATA,     1 },
	{ "mdf",  "MDF",  CDF_DATA,     1 },
	{ "m3u",  "M3U",  CDF_PLAYLIST, 0 },
	{ "exe",  "EXE",  CDF_EXE,      0 },
	/* containers and images the loader cannot open (README "Disc images"): listed dimmed, A shows a notice */
	{ "zip",  "ZIP",  CDF_UNSUPPORTED, 0 },
	{ "7z",   "7Z",   CDF_UNSUPPORTED, 0 },
	{ "rar",  "RAR",  CDF_UNSUPPORTED, 0 },
	{ "mdx",  "MDX",  CDF_UNSUPPORTED, 0 },
	{ "ecm",  "ECM",  CDF_UNSUPPORTED, 0 },
	{ "nrg",  "NRG",  CDF_UNSUPPORTED, 0 },
	{ "cdi",  "CDI",  CDF_UNSUPPORTED, 0 },
};
#define NFORMATS ((int)(sizeof FORMATS / sizeof FORMATS[0]))

const cd_format *cd_formats(int *count)
{
	if (count)
		*count = NFORMATS;
	return FORMATS;
}

/* The extension (after the last dot) of the final component of path; NULL when there is none or it is empty. */
static const char *ext_part(const char *path)
{
	const char *base = path, *dot = NULL, *p;
	if (!path)
		return NULL;
	for (p = path; *p; p++)
		if (*p == '/' || *p == '\\' || *p == ':')
			base = p + 1;
	for (p = base; *p; p++)
		if (*p == '.')
			dot = p;
	return dot && dot[1] ? dot + 1 : NULL;
}

static int eqi(const char *a, const char *b)
{
	for (; *a && *b; a++, b++)
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return 0;
	return *a == *b;
}

const cd_format *cd_format_of(const char *path)
{
	const char *e = ext_part(path);
	int i;
	if (!e)
		return NULL;
	for (i = 0; i < NFORMATS; i++)
		if (eqi(e, FORMATS[i].ext))
			return &FORMATS[i];
	return NULL;
}

int cd_format_listed(const char *path)
{
	return cd_format_of(path) != NULL;
}

int cd_format_rank(const char *path)
{
	const cd_format *f = cd_format_of(path);
	int i, rank = 0;
	if (!f || !f->next_disc)
		return -1;
	for (i = 0; i < NFORMATS && &FORMATS[i] != f; i++)
		if (FORMATS[i].next_disc)
			rank++;
	return rank;
}

int cd_is_exe(const char *path)
{
	const cd_format *f = cd_format_of(path);
	return f && f->role == CDF_EXE;
}

static int with_ext(char *out, size_t size, const char *path, const char *ext, int upper)
{
	const char *base = path, *dot = NULL, *p;
	size_t head, el, i;
	if (!out || !size)
		return 0;
	if (!path || !ext)
	{
		out[0] = 0;
		return 0;
	}
	for (p = path; *p; p++)
		if (*p == '/' || *p == '\\' || *p == ':')
			base = p + 1;
	for (p = base; *p; p++)
		if (*p == '.')
			dot = p;
	head = dot ? (size_t)(dot - path) : strlen(path);
	el = strlen(ext);
	if (head + el + 1 > size)
	{
		out[0] = 0;
		return 0;
	}
	if (out != path)
		memcpy(out, path, head);
	for (i = 0; i < el; i++)
		out[head + i] = upper ? (char)toupper((unsigned char)ext[i]) : ext[i];
	out[head + el] = 0;
	return 1;
}

int cd_path_with_ext(char *out, size_t size, const char *path, const char *ext)
{
	return with_ext(out, size, path, ext, 0);
}

int cd_path_with_ext_upper(char *out, size_t size, const char *path, const char *ext)
{
	return with_ext(out, size, path, ext, 1);
}

const char *const *cd_sheet_data_exts(const char *sheet_ext)
{
	static const char *const ccd[] = { ".img", ".bin", NULL };
	static const char *const mds[] = { ".mdf", NULL };
	if (!sheet_ext)
		return NULL;
	if (*sheet_ext == '.')
		sheet_ext++;
	if (eqi(sheet_ext, "ccd"))
		return ccd;
	if (eqi(sheet_ext, "mds"))
		return mds;
	return NULL;
}

const char *const *cd_data_sheet_exts(const char *data_ext)
{
	static const char *const bin[] = { ".cue", ".toc", NULL };
	static const char *const img[] = { ".ccd", ".cue", NULL };
	static const char *const mdf[] = { ".mds", NULL };
	if (!data_ext)
		return NULL;
	if (*data_ext == '.')
		data_ext++;
	if (eqi(data_ext, "bin"))
		return bin;
	if (eqi(data_ext, "img"))
		return img;
	if (eqi(data_ext, "mdf"))
		return mdf;
	return NULL;
}

const char *const *cd_data_exts(void)
{
	static const char *const all[] = { ".bin", ".img", ".mdf", NULL };
	return all;
}
