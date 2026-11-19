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
#include "../cdrom.h"      /* cdrDiscChangeRequested, cdrDiscRequestDone */
#include "../cdriso.h"     /* cdrIsoMultidiskCount / Select: the discs inside a PBP */
#include "fileBrowser/fileBrowser.h"
#include "fileBrowser/m3u.h"
#ifdef HW_RVL
#include "fileBrowser/fileBrowser-SMB.h"   /* fileBrowser_SMB_waitMounted */
#include "fileBrowser/smb2dev.h"           /* smb2dev_error */
#endif
}
#include "disc_change.h"
#include "perf_prof.h"   /* perf_log_open */
#ifdef HW_RVL
#include "libgui/InputManager.h"   /* the pads, to read B while waiting for the share */
namespace menu { extern u16 menu_script_keys; }           /* libgui/InputManager.cpp: a script's menu presses */
extern "C" void LoadingBar_showBar(float percent, const char *text);   /* libgui/LoadingBar.cpp */
#endif

extern "C" int perf_chain_index(void);                 /* GamecubeMain.cpp: > 0 during a chain */
extern "C" char autoinput_discprompt[64];              /* PadWiiSX.c: "discprompt <keys>" */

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
	stop = 1;   /* Func_PlayGame comes back from go() and asks */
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

/* A chained run has nobody to answer an Ask prompt, and the host watchdog is its only way out of one. So there a
 * request the script gave no "discprompt" keys for is kept (the game goes on with its disc) and noted in perf.log.
 * Auto answers by itself after its countdown, so it is left to run. */
extern "C" int discChange_unattended(void)
{
	if (!perf_chain_index() || discChange != DISCCHANGE_ASK || autoinput_discprompt[0])
		return 0;
	discChange_log("discprompt: no keys scripted in a chain: keeping the disc in the drive\n");
	return 1;
}

extern "C" int discChange_pending(void) { return pending; }
extern "C" void discChange_clear(void) { pending = 0; }
extern "C" void discChange_answered(void) { pending = 0; cdrDiscRequestDone(); }

/* The folder listing next_disc.c asks for. FAT, SMB and the DVD mount all answer opendir. */
static int listDir(void *, const char *dir, char names[][ND_NAME], unsigned char *isdir, int max)
{
	DIR *d = opendir(dir);
	int n = 0;
	if (!d)
		return -1;
	while (struct dirent *e = readdir(d)) {
		if (n >= max)
			break;
		snprintf(names[n], ND_NAME, "%s", e->d_name);
		isdir[n] = (e->d_type & DT_DIR) != 0;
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

/* An entry on "smb:" needs the share, which the network thread mounts a few seconds after start-up (and a
 * game paused). A playlist opened early (autoboot, or the menu right after boot) must wait for it, or its
 * first disc "does not open". 0 when no entry needs the share or it is mounted; else the reason is in
 * playlistError. */
#ifdef HW_RVL
enum { SHARE_WAIT_MS = 30 * 1000, SHARE_SLICE_MS = 200 };

static bool onShare(const char *path) { return !strncasecmp(path, "smb:", 4); }

/* B on any controller the menu reads, pressed now and not held since the wait began. */
static bool cancelPressed(bool &wasHeld)
{
	menu::Input &in = menu::Input::getInstance();
	const bool held = (PAD_ButtonsHeld(0) & PAD_BUTTON_B) || (menu::menu_script_keys & PAD_BUTTON_B) ||
		(in.getWpad() && (in.getWpad()->btns_h & (WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B)));
	const bool pressed = held && !wasHeld;
	wasHeld = held;
	return pressed;
}

/* Blocks for the share, a slice at a time so the menu can say what it waits for (the loading box, as the menu's
 * other long jobs) and B can stop it. A chained run has no menu to show or player to press B: it just waits. */
static int shareWait(const char *name)
{
	const bool menuUp = !perf_chain_index();
	bool bHeld = true;   /* a B still down from the click that began this is not a cancel */
	int rc = SMB_SMBERR;

	for (int waited = 0; waited < SHARE_WAIT_MS; waited += SHARE_SLICE_MS) {
		rc = fileBrowser_SMB_waitMounted(SHARE_SLICE_MS);
		if (rc == 0 || rc == SMB_SMBCFGERR)
			break;
		if (menuUp) {
			LoadingBar_showBar((float)waited / SHARE_WAIT_MS, "Waiting for the network share (B cancels)");
			if (cancelPressed(bHeld))
				return playlistFail("Cancelled while waiting for the network share", name);
		}
	}
	switch (rc) {
	case 0:
		return 0;
	case SMB_SMBCFGERR:
		return playlistFail("The network share is not set up", name);
	case SMB_NETINITERR:
		return playlistFail("The network is not connected", name);
	default:
		snprintf(playlistError, sizeof playlistError, "Cannot reach the network share\n%.44s", smb2dev_error());
		return -1;
	}
}
#endif

/* 0 when the path is not on the share or the share is mounted (asked again, it answers at once). */
static int waitForShare(const char *path, const char *name)
{
#ifdef HW_RVL
	if (onShare(path))
		return shareWait(name);
#else
	(void)path; (void)name;
#endif
	return 0;
}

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
	/* The playlist file itself may be on the share (a Recent entry, right after boot): wait before reading it. */
	if (waitForShare(file->name, name))
		return -1;
	int n = m3u_read(file->name, entries, DC_MAX_DISCS);
	if (n < 0)
		return playlistFail("Cannot open the playlist", name);
	if (n == 0)
		return playlistFail("The playlist has no discs", name);
	for (int i = 0; i < n && i < DC_MAX_DISCS; i++)   /* the discs may be on it though the file is not */
		if (waitForShare(entries[i], name))
			return -1;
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

extern "C" int discChange_swap(const dc_list *list, int i)
{
	fileBrowser_file disc = isoFile;   /* the device and its handlers stay: only the name changes */
	/* ND_PATH is longer than a fileBrowser name: refuse a path that would be cut. */
	if (i < 0 || i >= list->n || strlen(list->disc[i].path) >= sizeof disc.name)
		return -1;
	snprintf(disc.name, sizeof disc.name, "%s", list->disc[i].path);
	const int ok = loadISOSwapDisc(&disc, list->disc[i].pbpDisc) == 0;
	discChange_log("discprompt: swap to %s %s\n", list->disc[i].label, ok ? "ok" : "FAILED");
	return ok ? 0 : -1;
}
