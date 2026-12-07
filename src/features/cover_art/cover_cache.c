/* cover_cache.h: the explorer's covers, kept per game file (moved out of FileBrowserFrame.cpp). */
#include <stdio.h>
#include <string.h>
#include "cover_cache.h"
#include "../../wii/ws_paths.h"				/* WS_ROOT, the covers folders */
#include "../../wii/fileBrowser/fileBrowser.h"	/* FILE_BROWSER_MAX_PATH_LEN */
#include "../../wii/fileBrowser/cover_index.h"
#include "../../wii/fileBrowser/disc_serial.h"

#ifdef EXPLORER_TIMING
/* A timing build (EXPLORER_TIMING defined by hand at the top of this file and of FileBrowserFrame.cpp):
 * the serial and picture lines of sd:/wiistation/explorer_time.log */
#include <stdarg.h>
#include <ogc/lwp_watchdog.h>
static void explorerLog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void explorerLog(const char *fmt, ...)
{
	FILE *f = fopen(WS_ROOT "explorer_time.log", "ab");
	if (!f) return;
	va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
	fclose(f);
}
#endif

/* One row's cover: the serial (ser 0 not looked up, 1 known, 2 none) and the picture (tex 0 not tried,
 * 1 loaded in buf/obj, 2 none). Keyed by the game file's path; one lookup per frame at most (the serial
 * read, then the picture). */
typedef struct { char key[FILE_BROWSER_MAX_PATH_LEN]; char serial[12]; unsigned char ser, tex; void *buf;
#ifdef HW_RVL
                 GXTexObj obj;
#endif
} CovSlot;
static CovSlot covSlots[COVER_CACHE_SLOTS];
static unsigned covNext;
static char covFocus[FILE_BROWSER_MAX_PATH_LEN];	/* the game file the strip is about */
static int covRest;				/* frames covFocus has been focused */

static void covSlotFree(CovSlot *s)
{
#ifdef HW_RVL
	cover_art_buf_free(s->buf);
#endif
	memset(s, 0, sizeof *s);
}
void cover_cache_free(void)
{
	for (int i = 0; i < COVER_CACHE_SLOTS; i++)
		covSlotFree(&covSlots[i]);
	covFocus[0] = 0;
	covRest = 0;
}
static CovSlot *covFind(const char *key, int make)
{
	for (int i = 0; i < COVER_CACHE_SLOTS; i++)
		if (covSlots[i].key[0] && !strcmp(covSlots[i].key, key))
			return &covSlots[i];
	if (!make)
		return NULL;
	CovSlot *s = &covSlots[covNext++ % COVER_CACHE_SLOTS];
	covSlotFree(s);
	snprintf(s->key, sizeof s->key, "%s", key);
	return s;
}
static int covLoad(CovSlot *s, unsigned w, unsigned h)
{
#ifdef HW_RVL
	static const char *const dirs[] = { WS_ROOT WS_SUB_COVERS, WS_USB_ROOT WS_SUB_COVERS };
	for (unsigned d = 0; d < sizeof dirs / sizeof dirs[0]; d++)
	{
		char idx[48], path[112];
		cover_row r;
		snprintf(idx, sizeof idx, "%s/index.txt", dirs[d]);
		if (cover_index_find(idx, s->serial, &r) && r.box[0] &&
		    !cover_index_path(path, sizeof path, dirs[d], r.box) &&
		    cover_art_load_buf(path, &s->obj, w, h, &s->buf))
			return 1;
	}
#else
	(void)s; (void)w; (void)h;
#endif
	return 0;
}

#ifdef HW_RVL
int cover_cache_focus(const char *file, const char *recentSerial, unsigned w, unsigned h, GXTexObj **tex)
#else
int cover_cache_focus(const char *file, const char *recentSerial, unsigned w, unsigned h, void **tex)
#endif
{
	*tex = NULL;
	if (!file[0])
	{
		covFocus[0] = 0;
		return 0;
	}
	if (strcmp(file, covFocus))
	{
		snprintf(covFocus, sizeof covFocus, "%s", file);
		covRest = 0;
	}
	else if (covRest < 1000)
		covRest++;
	CovSlot *s = covFind(file, 1);
	int worked = 0;
	if (!s->ser)
	{
#ifdef EXPLORER_TIMING
		unsigned long long q = gettime();
#endif
		/* one decision (disc_serial.c, the emulator's cd_game_id rule): a standard Recent serial, else the disc,
		 * else the name when the disc gives no standard serial. The disc is read only once the focus has rested. */
		const int src = ds_game_serial(file, recentSerial, covRest >= COVER_CACHE_REST, s->serial);
		if (src != DS_SRC_PENDING)
		{
			s->ser = src == DS_SRC_NONE ? 2 : 1;
			worked = src == DS_SRC_DISC || src == DS_SRC_NAME;		/* a read happened: the picture waits a frame */
#ifdef EXPLORER_TIMING
			explorerLog("  serial src %d '%s' us %llu %s\n", src, s->serial, (gettime() - q) * 1000ULL / 60750ULL, file);
#endif
		}
	}
	if (!worked && s->ser == 1 && !s->tex && covRest >= COVER_CACHE_REST)
	{
#ifdef EXPLORER_TIMING
		unsigned long long q = gettime();
#endif
		s->tex = covLoad(s, w, h) ? 1 : 2;
#ifdef EXPLORER_TIMING
		explorerLog("  cover load %d '%s' us %llu\n", s->tex, s->serial, (gettime() - q) * 1000ULL / 60750ULL);
#endif
	}
	if (s->tex != 1)
		return 0;
#ifdef HW_RVL
	*tex = &s->obj;
	return 1;
#else
	return 0;
#endif
}

int cover_cache_settled(const char *file)
{
	const CovSlot *s = file[0] ? covFind(file, 0) : NULL;
	return !file[0] || (s && (s->ser == 2 || s->tex != 0));
}
