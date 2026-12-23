/* ws_file.c - see ws_file.h. */
#if !defined(HW_RVL) && !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L   /* mkdir and stat under -std=c99 (scripts/test-achievements.sh) */
#endif
#include "ws_file.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define WS_MKDIR(p) _mkdir(p)
#else
#define WS_MKDIR(p) mkdir((p), 0777)
#endif
#ifdef HW_RVL
#include <stdbool.h>   /* mem2_manager.h's own declarations need these */
#include <stdint.h>
#include "mem2_manager.h"
#endif

#define WS_TMP ".tmp"
#define WS_PATH_MAX 512   /* the longest path ws_file_write_atomic, ws_atomic_recover and ws_mkdirs take, with the NUL */

static void *ws_alloc(size_t n, unsigned flags)
{
#ifdef HW_RVL
	if (flags & WS_FILE_MEM2)
		return _mem2_malloc((uint32_t)n);
#endif
	(void)flags;
	return malloc(n);
}

static void ws_free(void *p, unsigned flags)
{
#ifdef HW_RVL
	if (flags & WS_FILE_MEM2) {
		_mem2_free(p);
		return;
	}
#endif
	(void)flags;
	free(p);
}

void *ws_file_read(const char *path, size_t min, size_t max, size_t *len, unsigned flags)
{
	FILE *f = fopen(path, "rb");
	size_t nul = (flags & WS_FILE_NUL) ? 1 : 0;
	char *buf = NULL;
	long n;

	if (!f && (flags & WS_FILE_RECOVER) && ws_atomic_recover(path) > 0)
		f = fopen(path, "rb");
	if (!f)
		return NULL;
	if (min < 1)
		min = 1;
	if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && (size_t)n >= min && (size_t)n <= max &&
	    fseek(f, 0, SEEK_SET) == 0 && (buf = ws_alloc((size_t)n + nul, flags))) {
		const size_t step = (flags & WS_FILE_CHUNKED) ? 16384 : (size_t)n;
		size_t got = 0, k;
		do {
			k = (size_t)n - got < step ? (size_t)n - got : step;
			if (fread(buf + got, 1, k, f) != k)
				break;
			got += k;
		} while (got < (size_t)n);
		if (got == (size_t)n) {
			if (nul)
				buf[n] = 0;
			if (len)
				*len = (size_t)n;
		} else {
			ws_free(buf, flags);
			buf = NULL;
		}
	}
	fclose(f);
	return buf;
}

FILE *ws_atomic_open(const char *path, char *tmp, size_t tmp_size)
{
	int n = snprintf(tmp, tmp_size, "%s" WS_TMP, path);

	if (n < 0 || (size_t)n >= tmp_size || ws_atomic_recover(path) < 0)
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
	return rename(tmp, path) ? -2 : 0;
}

int ws_file_write_atomic(const char *path, const void *buf, size_t len)
{
	char tmp[WS_PATH_MAX];
	FILE *f = ws_atomic_open(path, tmp, sizeof tmp);

	if (!f)
		return -1;
	if (len && fwrite(buf, 1, len, f) != len) {
		fclose(f);
		remove(tmp);
		return -1;
	}
	return ws_atomic_commit(f, tmp, path);
}

/* 1 there, 0 not there, -1 the device could not say */
static int ws_exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 ? 1 : errno == ENOENT ? 0 : -1;
}

int ws_atomic_recover(const char *path)
{
	char tmp[WS_PATH_MAX];
	int n = snprintf(tmp, sizeof tmp, "%s" WS_TMP, path), there;

	if (n < 0 || (size_t)n >= sizeof tmp)
		return 0;
	if ((there = ws_exists(path)) != 0)
		return there < 0 ? -1 : 0;   /* path wins over a stale tmp; the next ws_atomic_open truncates that */
	if ((there = ws_exists(tmp)) <= 0)
		return there;
	return rename(tmp, path) ? -1 : 1;
}

int ws_mkdirs(const char *path)
{
	char dir[WS_PATH_MAX];
	size_t n = strlen(path);
	char *p;

	if (n >= sizeof dir)
		return -1;
	memcpy(dir, path, n + 1);
	p = strchr(dir, '/');   /* "sd:/", "usb:/": a mount point is no folder to make */
	if (!p)
		return 0;
	for (p++; *p; p++) {
		if (*p != '/')
			continue;
		*p = 0;
		WS_MKDIR(dir);   /* EEXIST is the usual answer */
		*p = '/';
	}
	return 0;
}
