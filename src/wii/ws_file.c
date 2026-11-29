/* ws_file.c - see ws_file.h. */
#include "ws_file.h"

FILE *ws_atomic_open(const char *path, char *tmp, size_t tmp_size)
{
	int n = snprintf(tmp, tmp_size, "%s.tmp", path);

	if (n < 0 || (size_t)n >= tmp_size)
		return NULL;
	return fopen(tmp, "wb");
}

int ws_atomic_commit(FILE *f, const char *tmp, const char *path)
{
	int bad = ferror(f);

	if (fclose(f) != 0 || bad) {   /* a full card: keep the old file */
		remove(tmp);
		return -1;
	}
	remove(path);   /* FAT: rename does not replace */
	return rename(tmp, path) ? -1 : 0;
}

static int ws_exists(const char *path)
{
	FILE *f = fopen(path, "rb");

	if (f)
		fclose(f);
	return f != NULL;
}

int ws_atomic_recover(const char *path)
{
	char tmp[256];
	int n = snprintf(tmp, sizeof tmp, "%s.tmp", path);

	if (n < 0 || (size_t)n >= sizeof tmp || ws_exists(path) || !ws_exists(tmp))
		return 0;   /* path wins over a stale tmp; the next ws_atomic_open truncates that */
	return rename(tmp, path) ? -1 : 1;
}
