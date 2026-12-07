/* The loaded game's information rows (RomInfo.h): each function writes one value. */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "RomInfo.h"
#include "MenuGlue.h"
#include "../../wii/wiiSXconfig.h"
#include "../../core/psxcommon.h"
#include "../../features/achievements/achievements.h"
#include "../../features/disc/cd_formats.h"
#include "../../wii/bios_pick.h"

extern "C" {
#include "../../wii/fileBrowser/fileBrowser.h"   /* isoFile */
#include "../../wii/fileBrowser/explorer_info.h" /* ei_format */
#include "../../wii/fileBrowser/next_disc.h"     /* nd_title */
extern long ISOgetTN(unsigned char *buffer);
extern unsigned int cdrIsoMultidiskCount, cdrIsoMultidiskSelect;
}
extern char CdromId[10];
extern char CdromLabel[33];
extern char biosFileName[64];   /* src/wii/biosSelect.cpp: the BIOS file the PSX BIOS setting uses */
extern bios_pick_t biosPick;    /* and why (bios_pick.h) */
const char *romGameSettingsPath(void);   /* GamecubeMain.cpp: the game's own settings file, or NULL */

static const char *fileName(void)
{
	const char *slash = strrchr(isoFile.name, '/');
	return slash ? slash + 1 : isoFile.name;
}

/* A .exe is a program, not a disc: it has no label, serial, tracks or achievements */
static bool loadedIsExe(void)
{
	return cd_is_exe(isoFile.name) != 0;
}

static bool nothingLoaded(void) { return !isoFile.name[0]; }

/* "SCUS94228" -> "SCUS-94228" (the form printed on the disc); anything else as it is */
static void dashedSerial(char *out, int len)
{
	if (strlen(CdromId) > 4 && CdromId[4] != '-')
		snprintf(out, len, "%.4s-%s", CdromId, CdromId + 4);
	else
		snprintf(out, len, "%s", CdromId);
}

void romInfoGame(char *buf, int len)
{
	const char *name = fileName();
	const char *dot = strrchr(name, '.');
	int n = dot && dot != name ? (int)(dot - name) : (int)strlen(name);
	if (!n)
		snprintf(buf, len, "None loaded");
	else if (n >= len)
		snprintf(buf, len, "%.*s...", len - 4, name);	/* the start names the game; the end is tags */
	else
		snprintf(buf, len, "%.*s", n, name);
}

void romInfoTitle(char *buf, int len)
{
	if (nothingLoaded())
		snprintf(buf, len, "None loaded");
	else
		nd_title(fileName(), buf, len);
}

void romInfoDisc(char *buf, int len)
{
	char serial[16];
	if (nothingLoaded()) { snprintf(buf, len, "None"); return; }
	if (loadedIsExe()) { snprintf(buf, len, "None (a program)"); return; }
	dashedSerial(serial, sizeof serial);
	if (!serial[0])
		snprintf(serial, sizeof serial, "No serial");
	if (cdrIsoMultidiskCount > 1)
		snprintf(buf, len, "%s, disc %u of %u", serial, cdrIsoMultidiskSelect + 1, cdrIsoMultidiskCount);
	else if (CdromLabel[0])
		snprintf(buf, len, "%s, label %s", serial, CdromLabel);
	else
		snprintf(buf, len, "%s", serial);
}

void romInfoImage(char *buf, int len)
{
	char size[16];
	unsigned char tracks[2] = { 0, 0 };
	const char *fmt;
	if (nothingLoaded()) { snprintf(buf, len, "None"); return; }
	fmt = ei_format(isoFile.name);
	if (isoFile.size < 1024 * 1024)   /* under 1 MB in KB (rounded up): never "0 MB" */
		snprintf(size, sizeof size, "%u KB", (isoFile.size + 1023) / 1024);
	else
		snprintf(size, sizeof size, "%u MB", isoFile.size / 1024 / 1024);
	if (loadedIsExe()) { snprintf(buf, len, "EXE, %s", size); return; }
	ISOgetTN(&tracks[0]);
	snprintf(buf, len, "%s, %u track%s, %s", fmt ? fmt : "Disc", tracks[1], tracks[1] == 1 ? "" : "s", size);
}

const char *romInfoSerial(void)
{
	return nothingLoaded() || loadedIsExe() ? "" : CdromId;
}

void romInfoSystem(char *buf, int len)
{
	char bios[48];
	const bios_file_t *id = &biosPick.id;
	const bool file = Config.HLE == BIOS_USER_DEFINED;   /* a BIOS file: its name needs the row, so no "60 Hz" */
	if (!file)
		snprintf(bios, sizeof bios, "HLE BIOS");
	else if (biosPick.kind == BIOS_PICK_MISSING)                    /* "NTSC, no BIOS file" */
		snprintf(bios, sizeof bios, "no BIOS file");
	else if (id->kind == BIOS_ID_KNOWN)                             /* "SCPH-5501 v3.0 (USA)" */
		snprintf(bios, sizeof bios, "%s v%s (%s)", id->model, id->version, bios_region_name(id->region));
	else if (id->kind == BIOS_ID_STRING && id->region >= 0)         /* not a known dump: "BIOS v4.1 (Europe)" */
		snprintf(bios, sizeof bios, "BIOS v%s (%s)", id->version, bios_region_name(id->region));
	else if (biosPick.kind == BIOS_PICK_UNKNOWN)                    /* "unknown BIOS" */
		snprintf(bios, sizeof bios, "unknown BIOS");
	else                                                            /* the game's own, not identified */
		snprintf(bios, sizeof bios, "%s", biosFileName);
	if (forceNTSC == FORCENTSC_ENABLE && Config.PsxType)
		snprintf(buf, len, file ? "PAL as NTSC, %s" : "PAL, forced to NTSC, %s", bios);
	else if (file)                                                  /* "NTSC, SCPH-5501 v3.0 (USA)" */
		snprintf(buf, len, "%s, %s", Config.PsxType ? "PAL" : "NTSC", bios);
	else
		snprintf(buf, len, "%s, %s", Config.PsxType ? "PAL, 50 Hz" : "NTSC, 60 Hz", bios);
}

void romInfoCards(char *buf, int len)
{
	char serial[16];
	const bool on1 = memCard[0] == MEMCARD_ENABLE, on2 = memCard[1] == MEMCARD_ENABLE;
	const bool game1 = on1 && memCardFile[0] == MEMCARDFILE_PER_GAME, game2 = on2 && memCardFile[1] == MEMCARDFILE_PER_GAME;
	dashedSerial(serial, sizeof serial);
	if (!on1 && !on2)
		snprintf(buf, len, "Off");
	else if (on1 && on2 && game1 != game2)		/* one card per game, the other shared */
		snprintf(buf, len, "Card %d per game, card %d shared", game1 ? 1 : 2, game1 ? 2 : 1);
	else if ((game1 || game2) && serial[0] && !loadedIsExe())
		snprintf(buf, len, "Per game (%s)", serial);
	else if (game1 || game2)
		snprintf(buf, len, "Per game");
	else
		snprintf(buf, len, "Shared");
}

void romInfoSettings(char *buf, int len)
{
	const char *path = romGameSettingsPath();
	if (!path) { snprintf(buf, len, "Global"); return; }
	const char *slash = strrchr(path, '/');
	snprintf(buf, len, "This Game (%s)", slash ? slash + 1 : path);
}

void romInfoFixes(char *buf, int len)
{
	int n = 0;
	buf[0] = 0;
#define FIX(on, name) if (on) { menu::glue::appendBounded(buf, len, n++ ? ", " : ""); menu::glue::appendBounded(buf, len, name); }
	FIX(Config.hacks.gpu_slow_list_walking, "GPU list");
	FIX(Config.cycle_multiplier_override, "Cycles");
	FIX(Config.hacks.gpu_busy_hack, "GPU busy");
	FIX(Config.hacks.dwActFixes, "Game fix");
	FIX(Config.hacks.lightrec_hacks, "Lightrec");
	FIX(Config.pR3000Fix, "pR3000");
#undef FIX
	if (!n) snprintf(buf, len, "None");
}

void romInfoAchievements(char *buf, int len) { snprintf(buf, len, "%s", achievements_status()); }

void romInfoText(char *text, int size)
{
	static const struct { const char *label; void (*value)(char *, int); } rows[] = {
#define ROM_INFO_LINE(label, fn) { label, fn },
		ROM_INFO_ROWS(ROM_INFO_LINE)
#undef ROM_INFO_LINE
	};
	char value[32], line[64];
	for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
		rows[i].value(value, sizeof value);
		snprintf(line, sizeof line, "%s: %s\n", rows[i].label, value);
		menu::glue::appendBounded(text, size, line);
	}
}

/* The disc's own region, from its serial prefix (the license area the disc was made for); "" when the prefix is not known */
void romInfoRegion(char *buf, int len)
{
	static const struct { const char *prefix; const char *region; } areas[] = {
		{ "SLUS", "USA" }, { "SCUS", "USA" }, { "PUPX", "USA" },
		{ "SLES", "Europe" }, { "SCES", "Europe" }, { "SLED", "Europe" }, { "SCED", "Europe" }, { "PUEX", "Europe" },
		{ "SLPS", "Japan" }, { "SLPM", "Japan" }, { "SCPS", "Japan" }, { "SCPM", "Japan" }, { "SIPS", "Japan" }, { "PAPX", "Japan" }, { "PCPX", "Japan" },
		{ "SLKA", "Korea" }, { "SCKA", "Korea" }, { "SLAJ", "Asia" }, { "SCAJ", "Asia" },
	};
	const char *serial = romInfoSerial();
	buf[0] = 0;
	for (size_t i = 0; i < sizeof areas / sizeof areas[0]; i++)
		if (!strncasecmp(serial, areas[i].prefix, 4)) { snprintf(buf, len, "%s", areas[i].region); return; }
}

/* The rows of the Game Loaded box: "Key<TAB>value" lines, read from the game itself (not settings or WiiStation state) */
void romInfoGameLoaded(char *text, int size)
{
	static const struct { const char *label; void (*value)(char *, int); } rows[] = {
		{ "Game", romInfoGame }, { "Disc", romInfoDisc }, { "Region", romInfoRegion }, { "Image", romInfoImage },
	};
	char value[64], line[96];
	for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
		rows[i].value(value, sizeof value);
		if (!value[0])
			continue;
		snprintf(line, sizeof line, "%s\t%s\n", rows[i].label, value);
		menu::glue::appendBounded(text, size, line);
	}
}
