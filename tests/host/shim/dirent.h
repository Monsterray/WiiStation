/* <dirent.h> for host tests built by clang's MSVC target, which has none (bios_id.c lists the BIOS folder).
 * Every other compiler gets its own header. Only what bios_id.c uses: opendir, readdir, closedir, d_name. */
#if __has_include_next(<dirent.h>)
#include_next <dirent.h>
#else
#ifndef WS_SHIM_DIRENT_H
#define WS_SHIM_DIRENT_H
#include <io.h>
#include <stdio.h>
#include <stdlib.h>

struct dirent { char d_name[260]; };
typedef struct { intptr_t h; struct _finddata_t fd; int first; struct dirent de; } DIR;

static DIR *opendir(const char *dir)
{
	char pat[300];
	DIR *d = (DIR *)calloc(1, sizeof *d);
	snprintf(pat, sizeof pat, "%s/*", dir);
	if (d && (d->h = _findfirst(pat, &d->fd)) == -1) { free(d); return NULL; }
	if (d) d->first = 1;
	return d;
}

static struct dirent *readdir(DIR *d)
{
	if (!d->first && _findnext(d->h, &d->fd))
		return NULL;
	d->first = 0;
	snprintf(d->de.d_name, sizeof d->de.d_name, "%s", d->fd.name);
	return &d->de;
}

static int closedir(DIR *d)
{
	_findclose(d->h);
	free(d);
	return 0;
}
#endif
#endif
