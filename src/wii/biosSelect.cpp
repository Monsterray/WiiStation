/* The BIOS file of the game that loads (Docs/history/BIOS_SELECT.md): the folder's files known by their content
 * (bios_id.c), the order bios_pick.c's, by the disc's region. biosFileInit (GamecubeMain.cpp) calls GetGameBios at
 * every game load, after CheckCdrom: CdromId and Config.PsxType are the new disc's. */
#include <stdio.h>
#include <string.h>

#include "wiiSXconfig.h"
#include "../core/psxcommon.h"
#include "bios_pick.h"

char biosFileName[64];   /* the chosen file's name (ISO Info) */
bios_pick_t biosPick;    /* the choice, what the file is and why (RomInfo.cpp) */
extern char CdromId[10];
extern "C" void SysPrintf(const char *fmt, ...);   /* GamecubeMain.cpp: tty.log in debug builds */

static int biosExists(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	fclose(f);
	return 1;
}

static void biosLog(const char *line)
{
	SysPrintf("%s\n", line);
}

static bios_file_t biosFiles[BIOS_ID_FILES];

static int biosScan(const char *dir)
{
	int hashed;
	bios_log = biosLog;
	int n = bios_scan(dir, biosFiles, BIOS_ID_FILES, &hashed);
	if (hashed)
		SysPrintf("BIOS folder: %d BIOS file%s, %d read and hashed\n", n, n == 1 ? "" : "s", hashed);
	return n;
}

/* A known dump in dir, whatever its name: a BIOS any game of its region can use (SettingsFrame.cpp's checkBiosExists) */
int biosFolderUsable(const char *dir)
{
	const int n = biosScan(dir);
	for (int i = 0; i < n; i++)
		if (biosFiles[i].kind == BIOS_ID_KNOWN)
			return 1;
	return 0;
}

/* "/<file>", to append to the BIOS folder's path */
const char *GetGameBios(const char *biosPath, const char *fileName)
{
	static char tail[sizeof biosPick.file + 1];
	char line[200];
	int region = bios_disc_region(CdromId, Config.PsxType == PSX_TYPE_PAL);
	/* NTSC forced: a PAL disc runs as an NTSC one, with an NTSC BIOS (as before the region pick). Three PAL games ran
	 * the same with the USA and the PAL BIOS under Force NTSC (BIOS_SELECT.md, Q80), so this stays. */
	if (region == BIOS_REGION_E && forceNTSC == FORCENTSC_ENABLE)
		region = BIOS_REGION_U;
	const int n = biosScan(biosPath);
	bios_pick(biosPath, fileName, region, biosExists, biosFiles, n, &biosPick);
	snprintf(biosFileName, sizeof biosFileName, "%s", biosPick.file);
	snprintf(tail, sizeof tail, "/%s", biosPick.file);
	bios_pick_reason(&biosPick, line, sizeof line);
	SysPrintf("%s%s\n", line, forceNTSC == FORCENTSC_ENABLE ? " (NTSC forced)" : "");
	return tail;
}
