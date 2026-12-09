/* recent_games.h: the Recent record in memory (moved out of FileBrowserFrame.cpp). */
#include <stdio.h>
#include <string.h>
#include <time.h>			/* the record's play time */
#include <sys/stat.h>		/* the saves count */
#include "recent_games.h"
#include "../ws_paths.h"	/* WS_ROOT */
#include "../ws_file.h"		/* ws_mkdirs: recent.ini's folder */
#include "../lab_net.h"		/* lab_active: no recovery, and no write, of recent.ini in a lab run */
#include "../wiiSXconfig.h"	/* saveStateDevice */
#include "../../core/cdriso.h"	/* cdrIsoMultidiskCount, cdrIsoMultidiskSelect */
#include "../../features/achievements/achievements.h"	/* the set result stored in the record */

#define RECENT_FILE WS_ROOT "recent.ini"
extern char *statespath;
extern char CdromId[10];

static recent_list fbRecent;
static int fbRecentLoaded;
static unsigned changes;
static int fbSavesIdx = -1, fbSavesN = -1;		/* the row index the count is for; the count (-1 unknown) */

const recent_list *recent_games(void) { return &fbRecent; }
int recent_games_loaded(void) { return fbRecentLoaded; }
unsigned recent_games_changes(void) { return changes; }

void recent_games_load(void)
{
	recent_load(&fbRecent, RECENT_FILE, !lab_active());	/* no recovery in a lab run (GamecubeMain.cpp recover_save) */
	fbRecentLoaded = 1;
	changes++;
}

const recent_entry *recent_games_find(const char *name)
{
	const int ri = recent_find(&fbRecent, name);
	return ri < 0 ? NULL : &fbRecent.e[ri];
}

void recent_games_saves_reset(void) { fbSavesIdx = -1; fbSavesN = -1; changes++; }

int recent_games_saves(int idx, const char *serial)
{
	if (idx == fbSavesIdx)
		return fbSavesN;
	int n = -1;
	if (serial && serial[0])
	{
		n = 0;
		char p[256];
		struct stat st;
		for (int slot = 0; slot < 10; slot++)
			if (recent_state_path(p, sizeof p, saveStateDevice == SAVESTATEDEVICE_USB ? "usb:" : "sd:",
			                      statespath, serial, slot) == 0 && stat(p, &st) == 0)
				n++;
	}
	fbSavesIdx = idx;
	fbSavesN = n;
	return n;
}

void recent_games_record(const char *path)
{
	recent_entry e;
	memset(&e, 0, sizeof e);
	snprintf(e.path, sizeof e.path, "%s", path);
	recent_src_of(path, e.src, sizeof e.src);
	e.disc = cdrIsoMultidiskCount > 1 ? (int)cdrIsoMultidiskSelect + 1 : 0;
	e.time = (long long)time(NULL);
	snprintf(e.serial, sizeof e.serial, "%s", CdromId);
	const char *h = achievements_disc_hash();
	if (h) snprintf(e.hash, sizeof e.hash, "%s", h);
	e.set = recent_set_result(achievementsEnabled == ACH_OFFICIAL || achievementsEnabled == ACH_LOCAL,
	                          e.hash, achievements_count(), achievements_loading());
	recent_games_load();						/* an unknown set keeps what an older entry knew */
	recent_keep_known(&e, &fbRecent);
	/* Not in a lab run: it skips the recovery of recent.ini (recent_games_load), so an earlier failed
	 * rename can have left the only complete copy in recent.ini.tmp, and ws_atomic_open would truncate
	 * it. A run leaves the player's Recent record alone; its row is only in memory. */
	if (recent_add(&fbRecent, &e) == 0 && !lab_active())
	{
		ws_mkdirs(RECENT_FILE);		/* sd:/wiistation: exists in practice; an error here is no matter */
		recent_save(&fbRecent, RECENT_FILE);
	}
	recent_games_saves_reset();
}
