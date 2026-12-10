/* cover_cache.h: the explorer's covers, kept per game file and loaded by a worker thread. */
#include <stdio.h>
#include <string.h>
#include "cover_cache.h"
#include "../../wii/ws_paths.h"				/* WS_ROOT, the covers folders */
#include "../../wii/fileBrowser/fileBrowser.h"	/* FILE_BROWSER_MAX_PATH_LEN */
#include "../../wii/fileBrowser/cover_index.h"
#include "../../wii/fileBrowser/disc_serial.h"

#ifdef HW_RVL
#include <unistd.h>			/* usleep */
#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <ogc/semaphore.h>
#endif

#ifdef EXPLORER_TIMING
/* A timing build (a debug build with -DEXPLORER_TIMING in PROBES): sd:/wiistation/explorer_time.log, menu thread
 * only. cover_timing_log_ticks sums the time the log itself took, so a frame probe can leave it out. */
#include <stdarg.h>
#include <ogc/lwp_watchdog.h>
unsigned long long cover_timing_log_ticks;
void cover_timing_log(const char *fmt, ...)
{
	const unsigned long long t = gettime();
	FILE *f = fopen(WS_ROOT "explorer_time.log", "ab");
	if (f)
	{
		va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
		fclose(f);
	}
	cover_timing_log_ticks += gettime() - t;
}
#define TUS(t) ((unsigned long long)(t) * 1000ULL / 60750ULL)
#endif

#ifdef HW_RVL
/* One game file's cover. ser: 0 not looked up, 1 serial known, 2 none. tex: 0 not tried, 1 loaded (buf, obj),
 * 2 none. While busy the worker owns serial, ser, tex, buf and obj (the menu thread reads none of them and never
 * reuses the slot); gen moves whenever the slot is emptied, so the worker drops a result for an emptied slot.
 * want: in the current wanted list. Every field is read and written under covLock. */
typedef struct {
	char key[FILE_BROWSER_MAX_PATH_LEN];
	char recent[12];		/* the Recent record's serial for key ("" none) */
	char serial[12];
	unsigned char ser, tex, busy, want;
	unsigned gen;
	void *buf;
	GXTexObj obj;
#ifdef EXPLORER_TIMING
	unsigned long long tMade, tDone;
	unsigned tSer, tIdx, tRead, tDec;
	unsigned char logged;
#endif
} CovSlot;
static CovSlot covSlots[COVER_CACHE_SLOTS];
static unsigned covNext;			/* where the next slot to reuse is looked for */
static int covWant[COVER_CACHE_WANT];		/* slot indices, in the order to load */
static int covNWant;
static int covFocusSlot = -1;			/* the focused game's slot: loaded first */
static unsigned covW = 4, covH = 4;		/* the pictures' size */
static char covFocus[FILE_BROWSER_MAX_PATH_LEN];	/* the game file the strip is about */
static int covRest;				/* frames covFocus has been focused */

static cover_cache_resolve_fn covResolve;	/* a folder key's first game (set once by the explorer) */
static mutex_t covLock;
static sem_t covWake;
static int covSync;				/* covLock and covWake are made */
static lwp_t covThread = LWP_THREAD_NULL;

/* A DVD image's serial is read on the menu thread (libiso9660 is not known to be safe with two threads): the
 * focused row's, once it has rested. Every other source is read by the worker. */
static int covMenuReads(const char *key) { return !strncmp(key, "dvd:", 4); }

/* The index lookup and the picture: 1 and *buf, *obj when the pack has a box picture for serial */
static int covLoad(const char *serial, GXTexObj *obj, void **buf, unsigned w, unsigned h, CovSlot *t)
{
	static const char *const dirs[] = { WS_ROOT WS_SUB_COVERS, WS_USB_ROOT WS_SUB_COVERS };
	(void)t;
	for (unsigned d = 0; d < sizeof dirs / sizeof dirs[0]; d++)
	{
		char idx[48], path[112];
		cover_row r;
		snprintf(idx, sizeof idx, "%s/index.txt", dirs[d]);
#ifdef EXPLORER_TIMING
		unsigned long long q = gettime();
		const int found = cover_index_find(idx, serial, &r);
		t->tIdx += (unsigned)(gettime() - q);
		cover_art_t_read = cover_art_t_dec = 0;
		const int ok = found && r.box[0] && !cover_index_path(path, sizeof path, dirs[d], r.box) &&
		               cover_art_load_buf(path, obj, w, h, buf);
		t->tRead += cover_art_t_read;
		t->tDec += cover_art_t_dec;
		if (ok)
			return 1;
#else
		if (cover_index_find(idx, serial, &r) && r.box[0] &&
		    !cover_index_path(path, sizeof path, dirs[d], r.box) &&
		    cover_art_load_buf(path, obj, w, h, buf))
			return 1;
#endif
	}
	return 0;
}

/* Under covLock: the next slot for the worker, the focus first, then the wanted list in order; -1 none */
static int covPick(void)
{
	for (int k = -1; k < covNWant; k++)
	{
		const int i = k < 0 ? covFocusSlot : covWant[k];
		if (i < 0)
			continue;
		const CovSlot *s = &covSlots[i];
		if (s->key[0] && !s->busy && !s->tex && s->ser != 2 && (s->ser || !covMenuReads(s->key)))
			return i;
	}
	return -1;
}

/* The worker: below the menu thread's priority, so it runs while the menu waits for the next frame (and not at
 * all while a game runs: Func_PlayGame stops the cache first). One cover at a time: a folder key's first game,
 * the serial (the disc, when the Recent record has none), the index, the file read in 16 KiB pieces, the decode. */
static void *covWorker(void *arg)
{
	(void)arg;
	for (;;)
	{
		LWP_SemWait(covWake);
		for (;;)
		{
			char key[FILE_BROWSER_MAX_PATH_LEN], recent[12], serial[12];
			unsigned char ser = 0;
			unsigned gen = 0, w = 4, h = 4;
			CovSlot *s = NULL;
			LWP_MutexLock(covLock);
			const int i = covPick();
			if (i >= 0)
			{
				s = &covSlots[i];
				s->busy = 1;
				memcpy(key, s->key, sizeof key);
				memcpy(recent, s->recent, sizeof recent);
				memcpy(serial, s->serial, sizeof serial);
				ser = s->ser;
				gen = s->gen;
				w = covW;
				h = covH;
			}
			LWP_MutexUnlock(covLock);
			if (i < 0)
				break;
			CovSlot t;		/* the timings, copied into the slot with the result */
#ifdef EXPLORER_TIMING
			t.tSer = t.tIdx = t.tRead = t.tDec = 0;
			unsigned long long q = gettime();
#endif
			if (!ser)
			{
				/* a folder row: its first game (the menu's own search is for the focused row's facts only) */
				char game[FILE_BROWSER_MAX_PATH_LEN];
				const char *file = key;
				const size_t kl = strlen(key);
				if (kl && key[kl - 1] == '/')
				{
					const cover_cache_resolve_fn fn = covResolve;
					key[kl - 1] = 0;
					file = fn && fn(key, game, sizeof game) ? game : NULL;
				}
				/* one decision (disc_serial.c, the emulator's cd_game_id rule): a standard Recent serial, else the
				 * disc, else the name when the disc gives no standard serial */
				const int src = file ? ds_game_serial(file, recent, 1, serial) : DS_SRC_NONE;
				ser = src == DS_SRC_NONE || src == DS_SRC_PENDING ? 2 : 1;
			}
#ifdef EXPLORER_TIMING
			t.tSer = (unsigned)(gettime() - q);
#endif
			void *buf = NULL;
			GXTexObj obj;
			unsigned char tex = 0;
			if (ser == 1)
				tex = covLoad(serial, &obj, &buf, w, h, &t) ? 1 : 2;
			LWP_MutexLock(covLock);
			if (s->gen == gen)
			{
				memcpy(s->serial, serial, sizeof s->serial);
				s->ser = ser;
				s->tex = tex;
				if (tex == 1)
				{
					s->buf = buf;
					s->obj = obj;
					buf = NULL;
				}
#ifdef EXPLORER_TIMING
				s->tSer = t.tSer; s->tIdx = t.tIdx; s->tRead = t.tRead; s->tDec = t.tDec;
				s->tDone = gettime();
#endif
			}
			s->busy = 0;
			LWP_MutexUnlock(covLock);
			cover_art_buf_free(buf);		/* a result for a slot emptied meanwhile */
		}
	}
	return NULL;
}

static int covStart(void)
{
	if (covThread != LWP_THREAD_NULL)
		return 1;
	if (!covSync)
	{
		if (LWP_MutexInit(&covLock, false) < 0)
			return 0;
		if (LWP_SemInit(&covWake, 0, 1) < 0)
		{
			LWP_MutexDestroy(covLock);
			return 0;
		}
		covSync = 1;
	}
	/* priority 32: under the menu (64) and the card-removal thread (40); 32 KiB of stack (serial and stb_image
	 * keep their big buffers on the heap) */
	if (LWP_CreateThread(&covThread, covWorker, NULL, NULL, 32 * 1024, 32) < 0)
	{
		covThread = LWP_THREAD_NULL;
		return 0;
	}
	return 1;
}

/* Under covLock: empties slot s (a busy one is only unhooked: the worker drops its result) */
static void covSlotEmpty(CovSlot *s)
{
	s->gen++;
	s->key[0] = 0;
	s->want = 0;
	if (s->busy)
		return;
	cover_art_buf_free(s->buf);
	const unsigned gen = s->gen;
	memset(s, 0, sizeof *s);
	s->gen = gen;
}

/* Under covLock: the slot of key; with make, a new one when there is none (in place of one that is neither the
 * worker's, nor wanted, nor the focus). NULL when there is none (or no room). */
static CovSlot *covFind(const char *key, const char *recent, int make)
{
	for (int i = 0; i < COVER_CACHE_SLOTS; i++)
	{
		CovSlot *s = &covSlots[i];
		if (!s->key[0] || strcmp(s->key, key))
			continue;
		/* a Recent serial known only now (a folder row's game, found after its slot was made): no disc read */
		if (recent && recent[0] && !s->recent[0] && !s->busy && !s->ser)
		{
			snprintf(s->recent, sizeof s->recent, "%s", recent);
			if (ds_game_serial(key, s->recent, 0, s->serial) == DS_SRC_KNOWN)
				s->ser = 1;
		}
		return s;
	}
	if (!make)
		return NULL;
	for (int n = 0; n < COVER_CACHE_SLOTS; n++)
	{
		const int i = (int)(covNext++ % COVER_CACHE_SLOTS);
		CovSlot *s = &covSlots[i];
		if (s->busy || s->want || i == covFocusSlot)
			continue;
		covSlotEmpty(s);
		snprintf(s->key, sizeof s->key, "%s", key);
		snprintf(s->recent, sizeof s->recent, "%s", recent ? recent : "");
		/* a standard Recent serial needs no read: known at once */
		if (ds_game_serial(key, s->recent, 0, s->serial) == DS_SRC_KNOWN)
			s->ser = 1;
#ifdef EXPLORER_TIMING
		s->tMade = gettime();
#endif
		return s;
	}
	return NULL;
}

#ifdef EXPLORER_TIMING
/* Menu thread: one line per cover the worker finished, and the time until the shown rows were all settled */
static unsigned long long covPageT0;
static int covPageVisible, covPageLogged;
static void covTimingLines(void)
{
	char lines[COVER_CACHE_SLOTS][160];
	int n = 0, settled = 0;
	LWP_MutexLock(covLock);
	for (int i = 0; i < COVER_CACHE_SLOTS; i++)
	{
		CovSlot *s = &covSlots[i];
		if (!s->key[0] || s->busy || s->logged || !(s->ser == 2 || s->tex))
			continue;
		s->logged = 1;
		if (!s->tDone)
			continue;		/* settled without the worker (a DVD serial of none) */
		snprintf(lines[n++], sizeof lines[0], "  cover %s tex %d ser_us %llu idx_us %llu read_us %llu dec_us %llu ready_ms %llu\n",
		         s->serial, s->tex, TUS(s->tSer), TUS(s->tIdx), TUS(s->tRead), TUS(s->tDec), TUS(s->tDone - s->tMade) / 1000);
	}
	for (int k = 0; k < covPageVisible && k < covNWant; k++)
	{
		const CovSlot *s = &covSlots[covWant[k]];
		settled += !s->busy && (s->ser == 2 || s->tex);
	}
	const int pageDone = !covPageLogged && covPageVisible && settled >= (covPageVisible < covNWant ? covPageVisible : covNWant);
	LWP_MutexUnlock(covLock);
	for (int k = 0; k < n; k++)
		cover_timing_log("%s", lines[k]);
	if (pageDone)
	{
		covPageLogged = 1;
		cover_timing_log("page %d rows covers_ms %llu\n", covPageVisible, TUS(gettime() - covPageT0) / 1000);
	}
}
#endif

void cover_cache_resolver(cover_cache_resolve_fn fn) { covResolve = fn; }

void cover_cache_want(const char *const *files, const char *const *recents, int n, int visible, unsigned w, unsigned h)
{
	if (!covStart())
		return;
#ifdef EXPLORER_TIMING
	static unsigned pageHash;		/* of the shown rows' files, in any order */
	unsigned hash = 0;
	for (int k = 0; k < visible && k < n; k++)
		for (const char *c = files[k]; *c; c++)
			hash = hash * 31 + (unsigned char)*c;
#endif
	LWP_MutexLock(covLock);
	for (int i = 0; i < COVER_CACHE_SLOTS; i++)
		covSlots[i].want = 0;
	covNWant = 0;
	covW = w;
	covH = h;
	for (int k = 0; k < n && covNWant < COVER_CACHE_WANT; k++)
	{
		CovSlot *s = files[k][0] ? covFind(files[k], recents ? recents[k] : "", 1) : NULL;
		if (!s || s->want)
			continue;
		s->want = 1;
		covWant[covNWant++] = (int)(s - covSlots);
	}
	LWP_MutexUnlock(covLock);
	LWP_SemPost(covWake);
#ifdef EXPLORER_TIMING
	if (hash != pageHash || visible != covPageVisible)	/* another page shown: its time starts again */
	{
		pageHash = hash;
		covPageT0 = gettime();
		covPageVisible = visible;
		covPageLogged = 0;
	}
#endif
}

int cover_cache_focus(const char *file, const char *recentSerial, unsigned w, unsigned h, GXTexObj **tex)
{
	*tex = NULL;
	if (!covStart())
		return 0;
#ifdef EXPLORER_TIMING
	covTimingLines();
#endif
	if (!file[0])
	{
		covFocus[0] = 0;
		LWP_MutexLock(covLock);
		covFocusSlot = -1;
		LWP_MutexUnlock(covLock);
		return 0;
	}
	if (strcmp(file, covFocus))
	{
		snprintf(covFocus, sizeof covFocus, "%s", file);
		covRest = 0;
	}
	else if (covRest < 1000)
		covRest++;
	LWP_MutexLock(covLock);
	covW = w;
	covH = h;
	CovSlot *s = covFind(file, recentSerial, 1);
	const int was = covFocusSlot;
	covFocusSlot = s ? (int)(s - covSlots) : -1;
	int dvdRead = s && !s->busy && !s->ser && covMenuReads(file) && covRest >= COVER_CACHE_REST;
	if (dvdRead)
		s->busy = 1;		/* the menu thread's own read: no one else takes the slot meanwhile */
	const int ready = s && !s->busy && s->tex == 1;
	if (ready)
		*tex = &s->obj;		/* stays valid: only the menu thread empties or reuses a loaded slot */
	LWP_MutexUnlock(covLock);
	if (dvdRead)
	{
		char serial[12];
		const int src = ds_game_serial(file, recentSerial, 1, serial);
		LWP_MutexLock(covLock);
		memcpy(s->serial, serial, sizeof s->serial);
		s->ser = src == DS_SRC_NONE || src == DS_SRC_PENDING ? 2 : 1;
		s->busy = 0;
		LWP_MutexUnlock(covLock);
	}
	if (dvdRead || covFocusSlot != was)
		LWP_SemPost(covWake);
	return ready;
}

int cover_cache_settled(const char *file)
{
	if (!file[0])
		return 1;
	if (!covStart())
		return 1;
	LWP_MutexLock(covLock);
	const CovSlot *s = covFind(file, NULL, 0);
	const int settled = s && !s->busy && (s->ser == 2 || s->tex != 0);
	LWP_MutexUnlock(covLock);
	return settled;
}

void cover_cache_free(void)
{
	covFocus[0] = 0;
	covRest = 0;
	if (!covSync)
		return;
	LWP_MutexLock(covLock);
	covNWant = 0;
	covFocusSlot = -1;
	for (int i = 0; i < COVER_CACHE_SLOTS; i++)
		covSlotEmpty(&covSlots[i]);
	LWP_MutexUnlock(covLock);
}

void cover_cache_stop(void)
{
	cover_cache_free();
	if (!covSync)
		return;
	/* the worker has nothing to pick now; wait for the cover it may be on (one decode), so a game never starts
	 * with it half done. The menu thread sleeping is what lets it run. */
	for (int n = 0; n < 1000; n++)
	{
		int busy = 0;
		LWP_MutexLock(covLock);
		for (int i = 0; i < COVER_CACHE_SLOTS; i++)
			busy |= covSlots[i].busy;
		LWP_MutexUnlock(covLock);
		if (!busy)
			break;
		usleep(2000);
	}
}

#else	/* no Wii: no covers */
void cover_cache_resolver(cover_cache_resolve_fn fn) { (void)fn; }
void cover_cache_want(const char *const *files, const char *const *recents, int n, int visible, unsigned w, unsigned h)
{
	(void)files; (void)recents; (void)n; (void)visible; (void)w; (void)h;
}
int cover_cache_focus(const char *file, const char *recentSerial, unsigned w, unsigned h, void **tex)
{
	(void)file; (void)recentSerial; (void)w; (void)h;
	*tex = NULL;
	return 0;
}
int cover_cache_settled(const char *file) { (void)file; return 1; }
void cover_cache_free(void) {}
void cover_cache_stop(void) {}
#endif
