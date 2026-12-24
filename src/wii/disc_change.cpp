/**
 * WiiStation - disc_change.cpp
 * The game's request for another disc (disc_change.h): what the front end does with it.
 **/

#include <dirent.h>
#include <strings.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

extern "C" {
#include "../core/cdrom.h"      /* cdrDiscChangeRequested, cdrDiscRequestDone */
#include "../core/cdriso.h"     /* cdrIsoMultidiskCount / Select: the discs inside a PBP */
#include "fileBrowser/fileBrowser.h"
#include "fileBrowser/m3u.h"
#include "fileBrowser/fileBrowser-SMB.h"   /* fileBrowser_waitForShare */
}
#include "disc_change.h"
#include "card_set.h"
#include "perf_prof.h"   /* perf_log_open */

extern "C" int perf_chain_index(void);                 /* GamecubeMain.cpp: > 0 during a chain */

extern "C" volatile int stop;   /* GamecubeMain.cpp: the emulation returns to its caller at the next safe point */
extern bool executingBios;      /* SettingsFrame.cpp: the BIOS shell, which has no game to ask for a disc */
extern "C" int statetool_discswapauto(void);   /* statetool.cpp: a test script's answer, true when it answered */
int loadISOSwapDisc(fileBrowser_file *file, int pbpDisc);   /* GamecubeMain.cpp */

static volatile int pending;

extern "C" void cdrDiscChangeRequested(void)
{
	if (executingBios)
		return;
	if (statetool_discswapauto()) {
		cdrDiscRequestDone();
		return;
	}
	pending = 1;
	stop = 1;   /* PlayGame_run (PlayGame.cpp) comes back from go() and asks */
}

/* A chained (test) run's perf.log says what the prompt did; a player's session writes nothing. */
extern "C" void discChange_log(const char *fmt, ...)
{
	if (!perf_chain_index())
		return;
	if (FILE *f = perf_log_open()) {
		va_list ap;
		va_start(ap, fmt);
		vfprintf(f, fmt, ap);
		va_end(ap);
		perf_log_close(f);
	}
}

extern "C" void discChange_logSummary(void)
{
	unsigned windows, armed, requests;
	cdrDiscWatchStats(&windows, &armed, &requests);
	discChange_log("discwatch: windows=%u armed=%u requests=%u\n", windows, armed, requests);
}

extern "C" int discChange_pending(void) { return pending; }
extern "C" void discChange_clear(void) { pending = 0; }
extern "C" void discChange_answered(void) { pending = 0; cdrDiscRequestDone(); }

/* The folder listing next_disc.c asks for. FAT, SMB and the DVD mount all answer opendir. */
static int listDir(void *, const char *dir, nd_visit_fn visit, void *ctx)
{
	DIR *d = opendir(dir);
	int n = 0;
	if (!d)
		return -1;
	while (struct dirent *e = readdir(d)) {
		visit(ctx, e->d_name, e->d_type == DT_DIR);
		n++;
	}
	closedir(d);
	return n;
}

static void setLabel(dc_disc &d, int number)
{
	snprintf(d.label, sizeof d.label, "Disc %d", number);
}

/* A multi-disc PBP is one file: its discs are numbered inside it. */
static void listPbp(dc_list *out)
{
	out->n = (int)cdrIsoMultidiskCount < DC_MAX_DISCS ? (int)cdrIsoMultidiskCount : DC_MAX_DISCS;
	for (int i = 0; i < out->n; i++) {
		setLabel(out->disc[i], i + 1);
		snprintf(out->disc[i].path, ND_PATH, "%s", isoFile.name);
		out->disc[i].pbpDisc = i;
	}
	out->current = (int)cdrIsoMultidiskSelect < out->n ? (int)cdrIsoMultidiskSelect : 0;
}

/* The images next to the playing one, by disc number (next_disc.c). */
static void listFolder(dc_list *out)
{
	static nd_disc found[DC_MAX_DISCS];   /* a few KB: off the menu's stack */
	out->n = nd_find(isoFile.name, listDir, NULL, found, DC_MAX_DISCS);
	if (out->n < 1) {   /* a path with no file name: the disc in the drive alone */
		out->n = 1;
		memset(&found[0], 0, sizeof found[0]);
		snprintf(found[0].path, ND_PATH, "%s", isoFile.name);
		found[0].current = 1;
	}
	for (int i = 0; i < out->n; i++) {
		setLabel(out->disc[i], found[i].disc > 0 ? found[i].disc : i + 1);
		snprintf(out->disc[i].path, ND_PATH, "%s", found[i].path);
		out->disc[i].pbpDisc = -1;
		if (found[i].current)
			out->current = i;
	}
}

/* The game's playlist, when it was loaded from an .m3u (discChange_openPlaylist). Its discs, not the folder's. */
static char playlist[DC_MAX_DISCS][M3U_PATH];
static int playlistN;
static char playlistError[96];

static bool isPlaylist(const char *name)
{
	const char *dot = strrchr(name, '.');
	return dot && !strcasecmp(dot, ".m3u");
}

static bool opens(const char *path)
{
	FILE *f = path[0] ? fopen(path, "rb") : NULL;
	if (f)
		fclose(f);
	return f != NULL;
}

static int playlistFail(const char *what, const char *name)
{
	snprintf(playlistError, sizeof playlistError, "%s\n%.44s", what, name);
	return -1;
}

extern "C" const char *discChange_playlistError(void) { return playlistError; }

extern "C" int discChange_openPlaylist(fileBrowser_file *file)
{
	static char entries[DC_MAX_DISCS][M3U_PATH];   /* off the menu's stack; copied to playlist once the first disc opens */
	const char *slash = strrchr(file->name, '/');
	const char *name = slash ? slash + 1 : file->name;

	playlistError[0] = 0;
	if (!isPlaylist(file->name)) {
		playlistN = 0;
		return 0;
	}
	/* The playlist, and the discs it names, are on one share or none: wait for it once, before reading. */
	if (int rc = fileBrowser_waitForShare(file->name))
		return rc;
	m3u_report rep;
	int n = m3u_load(file->name, entries, DC_MAX_DISCS, &rep);
	if (n < 0)
		return playlistFail("Cannot open the playlist", name);
	if (n == 0)
		return playlistFail("The playlist has no discs", name);
	/* Nothing is dropped unseen: a playlist that would lose a disc does not load, and says which. */
	if (rep.cut) {
		char what[48];
		snprintf(what, sizeof what, "Playlist over %d KiB (%d discs read)", M3U_READ / 1024, n);
		return playlistFail(what, name);
	}
	if (rep.too_long) {
		char what[48];
		snprintf(what, sizeof what, "Disc %d: path over %d bytes", rep.too_long, M3U_PATH - 1);
		return playlistFail(what, name);
	}
	if (n > DC_MAX_DISCS) {
		char what[48];
		snprintf(what, sizeof what, "%d discs listed, %d at most", n, DC_MAX_DISCS);
		return playlistFail(what, name);
	}
	if (int rc = fileBrowser_waitForShare(entries[0]))   /* the discs may be on the share though the file is not */
		return rc;
	if (!opens(entries[0]) || strlen(entries[0]) >= sizeof file->name)
		return playlistFail("Cannot open Disc 1", name);

	memcpy(playlist, entries, sizeof playlist);
	playlistN = n < DC_MAX_DISCS ? n : DC_MAX_DISCS;
	snprintf(file->name, sizeof file->name, "%s", entries[0]);
	return 0;
}

/* The playlist's discs, in its order: false when the disc in the drive is not one of them (the player loaded
 * another game since), and the folder answers instead. */
static bool listPlaylist(dc_list *out)
{
	int current = -1;
	for (int i = 0; i < playlistN && current < 0; i++)   /* a disc listed twice is the first entry */
		if (!strcmp(playlist[i], isoFile.name))
			current = i;
	if (current < 0)
		return false;
	out->n = playlistN;
	out->current = current;
	for (int i = 0; i < out->n; i++) {
		setLabel(out->disc[i], i + 1);
		snprintf(out->disc[i].path, ND_PATH, "%s", playlist[i]);
		out->disc[i].pbpDisc = -1;
	}
	return true;
}

extern "C" void discChange_list(dc_list *out)
{
	memset(out, 0, sizeof *out);
	if (listPlaylist(out))
		;
	else if (cdrIsoMultidiskCount > 1)
		listPbp(out);
	else
		listFolder(out);
	out->next = out->n > 1 ? (out->current + 1) % out->n : -1;
}

/* The card is asked for once per load. A game on one disc stops at card_set_possible; a set costs the folder's
 * listing and one serial read per other disc. */
extern "C" void card_set_current(card_set *set)
{
	memset(set, 0, sizeof *set);
	if (!CdromId[0] || (cdrIsoMultidiskCount <= 1 && !card_set_possible(isoFile.name)))
		return;
	static dc_list list;   /* a few KB: off the menu's stack */
	static card_set_disc discs[DC_MAX_DISCS];
	typedef char discs_fit[CARD_SET_DISCS >= DC_MAX_DISCS ? 1 : -1] __attribute__((unused));
	const unsigned long long t0 = perf_now_us();
	discChange_list(&list);
	for (int i = 0; i < list.n; i++) {
		discs[i].path = list.disc[i].path;
		discs[i].pbpDisc = list.disc[i].pbpDisc;
		discs[i].current = i == list.current;
	}
	const char *why = card_set_find(set, discs, list.n, CdromId);
	(void)why; (void)t0;
	perf_event("cardset", perf_vblank_now(), "id=%s card=%s discs=%d serials=%d ms=%u %s\n", CdromId,
		set->n ? set->serial[0] : CdromId, list.n, set->n, (unsigned)((perf_now_us() - t0) / 1000), why ? why : "ok");
}

int loadRomSourceOf(const char *path);                       /* menu/ExplorerSources.cpp */
void loadRomUseSource(int src);

/* The swap goes through the open/read handlers of the device the disc in the drive came from, so a playlist
 * whose discs sit on two devices points them at the new disc's device first, and back if the swap fails. */
extern "C" int discChange_swap(const dc_list *list, int i)
{
	fileBrowser_file disc = isoFile;
	/* ND_PATH is longer than a fileBrowser name: refuse a path that would be cut. */
	if (i < 0 || i >= list->n || strlen(list->disc[i].path) >= sizeof disc.name)
		return -1;
	snprintf(disc.name, sizeof disc.name, "%s", list->disc[i].path);

	const fileBrowser_file inDrive = isoFile;
	const int from = loadRomSourceOf(inDrive.name), to = loadRomSourceOf(disc.name);
	const bool crossDevice = from >= 0 && to >= 0 && from != to;
	if (crossDevice)
		loadRomUseSource(to);
	bool ok = loadISOSwapDisc(&disc, list->disc[i].pbpDisc) == 0;
	if (!ok && crossDevice) {   /* loadISOSwapDisc put the old image back through the new device's handlers */
		loadRomUseSource(from);
		fileBrowser_file back = inDrive;
		loadISOSwapDisc(&back, -1);
	}
	discChange_log("discprompt: swap to %s %s\n", list->disc[i].label, ok ? "ok" : "FAILED");
	return ok ? 0 : -1;
}
