/* Which entry of a folder's listing an autoboot names. See autoboot_match.h. */
#include "autoboot_match.h"
#include "../../features/disc/cd_formats.h"

#include <ctype.h>
#include <string.h>

typedef int (*name_test)(const char *name, const char *wanted);

static const char *file_name(const char *path)
{
	const char *name = path;
	for (; *path; path++)
		if (*path == '/' || *path == '\\' || *path == ':')
			name = path + 1;
	return name;
}

/* name starts with prefix, in any letter case: the rest of name, or NULL */
static const char *after_prefix(const char *name, const char *prefix)
{
	for (; *prefix; name++, prefix++)
		if (tolower((unsigned char)*name) != tolower((unsigned char)*prefix))
			return NULL;
	return name;
}

static int is_name(const char *name, const char *wanted)
{
	const char *rest = after_prefix(name, wanted);
	return rest && !*rest;
}

static int holds_name(const char *name, const char *wanted)
{
	for (; *name; name++)
		if (after_prefix(name, wanted))
			return 1;
	return 0;
}

static int find(const char *wanted, int count, autoboot_entry_fn entry, void *ud, name_test test)
{
	int i;
	for (i = 0; i < count; i++) {
		const char *path = entry(ud, i);
		if (path && test(file_name(path), wanted))
			return i;
	}
	return -1;
}

int autoboot_match(const char *wanted, int count, autoboot_entry_fn entry, void *ud)
{
	const char *const *sheet_ext;
	char sheet[1024];
	int i;

	wanted = file_name(wanted);
	if (!*wanted)
		return -1;
	i = find(wanted, count, entry, ud, is_name);
	if (i >= 0)
		return i;
	if (!cd_format_of(wanted))
		return find(wanted, count, entry, ud, holds_name);
	sheet_ext = cd_data_sheet_exts(strrchr(wanted, '.'));
	for (; sheet_ext && *sheet_ext; sheet_ext++)
		if (cd_path_with_ext(sheet, sizeof sheet, wanted, *sheet_ext)) {
			i = find(sheet, count, entry, ud, is_name);
			if (i >= 0)
				return i;
		}
	/* "Name (Track 2).bin": listed as "Name.cue" (fileBrowser-libfat.c isTrackOfSheet) */
	if (is_name(strrchr(wanted, '.'), ".bin"))   /* cd_format_of: it has an extension */
		for (i = 0; wanted[i]; i++)
			if (after_prefix(wanted + i, " (Track ") && i + sizeof ".cue" <= sizeof sheet) {
				memcpy(sheet, wanted, i);
				strcpy(sheet + i, ".cue");
				return find(sheet, count, entry, ud, is_name);
			}
	return -1;
}
