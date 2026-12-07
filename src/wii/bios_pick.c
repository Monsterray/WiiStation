/* Which BIOS file a game starts with: the order is in bios_pick.h. */
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "bios_pick.h"

static const char *const region_files[BIOS_REGIONS][2] = {
	{ "SCPH1000.BIN", "SCPH5500.BIN" },   /* Japan */
	{ "SCPH1001.BIN", "SCPH5501.BIN" },   /* USA */
	{ "SCPH1002.BIN", "SCPH5502.BIN" },   /* Europe */
};

/* The regions a disc of each region tries, in order */
static const int region_order[BIOS_REGIONS][BIOS_REGIONS] = {
	{ BIOS_REGION_J, BIOS_REGION_U, BIOS_REGION_E },
	{ BIOS_REGION_U, BIOS_REGION_J, BIOS_REGION_E },
	{ BIOS_REGION_E, BIOS_REGION_U, BIOS_REGION_J },
};

const char *bios_region_name(int region)
{
	static const char *const names[BIOS_REGIONS] = { "Japan", "USA", "Europe" };
	return region >= 0 && region < BIOS_REGIONS ? names[region] : "?";
}

int bios_disc_region(const char *serial, int pal)
{
	/* The license areas of romInfoRegion (RomInfo.cpp); Korea and Asia used NTSC-J consoles. The PAL
	 * serials with odd prefixes are CheckPsxType's (misc.c). */
	static const struct { const char *prefix; int region; } areas[] = {
		{ "SLUS", BIOS_REGION_U }, { "SCUS", BIOS_REGION_U }, { "PUPX", BIOS_REGION_U },
		{ "SLES", BIOS_REGION_E }, { "SCES", BIOS_REGION_E }, { "SLED", BIOS_REGION_E }, { "SCED", BIOS_REGION_E },
		{ "PUEX", BIOS_REGION_E }, { "DTLS3035", BIOS_REGION_E }, { "PBPX95001", BIOS_REGION_E },
		{ "PBPX95007", BIOS_REGION_E }, { "PBPX95008", BIOS_REGION_E },
		{ "SLPS", BIOS_REGION_J }, { "SLPM", BIOS_REGION_J }, { "SCPS", BIOS_REGION_J }, { "SCPM", BIOS_REGION_J },
		{ "SIPS", BIOS_REGION_J }, { "PAPX", BIOS_REGION_J }, { "PCPX", BIOS_REGION_J },
		{ "SLKA", BIOS_REGION_J }, { "SCKA", BIOS_REGION_J }, { "SLAJ", BIOS_REGION_J }, { "SCAJ", BIOS_REGION_J },
	};
	if (serial)
		for (size_t i = 0; i < sizeof areas / sizeof areas[0]; i++) {
			size_t n = strlen(areas[i].prefix);
			size_t k = 0;
			while (k < n && toupper((unsigned char)serial[k]) == areas[i].prefix[k])
				k++;
			if (k == n)
				return areas[i].region;
		}
	return pal ? BIOS_REGION_E : BIOS_REGION_U;
}

static int pick_set(bios_pick_t *out, const char *file, int kind, int bios_region)
{
	snprintf(out->file, sizeof out->file, "%s", file);
	out->kind = kind;
	out->bios_region = bios_region;
	return 1;
}

void bios_pick(const char *dir, const char *game_file, int region, int (*exists)(const char *path), bios_pick_t *out)
{
	char path[320];
	if (region < 0 || region >= BIOS_REGIONS)
		region = BIOS_REGION_U;
	out->disc_region = region;

	/* 1. The game's own: the name without its last extension (".m3u8" too), only when one is left */
	if (game_file && game_file[0]) {
		const char *dot = strrchr(game_file, '.');
		int n = dot && dot != game_file ? (int)(dot - game_file) : (int)strlen(game_file);
		char own[64];
		if (n + 4 < (int)sizeof own) {
			snprintf(own, sizeof own, "%.*s.bin", n, game_file);
			snprintf(path, sizeof path, "%s/%s", dir, own);
			if (exists(path) && pick_set(out, own, BIOS_PICK_GAME, -1))
				return;
		}
	}

	/* 2-3. The disc's region, then the others */
	for (int r = 0; r < BIOS_REGIONS; r++) {
		const int br = region_order[region][r];
		for (int f = 0; f < 2; f++) {
			snprintf(path, sizeof path, "%s/%s", dir, region_files[br][f]);
			if (exists(path) && pick_set(out, region_files[br][f], r ? BIOS_PICK_OTHER : BIOS_PICK_REGION, br))
				return;
		}
	}

	/* 4. None */
	pick_set(out, region_files[region][0], BIOS_PICK_MISSING, region);
}

void bios_pick_reason(const bios_pick_t *p, char *buf, int len)
{
	const char *disc = bios_region_name(p->disc_region);
	switch (p->kind) {
	case BIOS_PICK_GAME:
		snprintf(buf, len, "BIOS: %s, the game's own", p->file);
		break;
	case BIOS_PICK_REGION:
		snprintf(buf, len, "BIOS: %s (%s) for a %s disc", p->file, bios_region_name(p->bios_region), disc);
		break;
	case BIOS_PICK_OTHER:
		snprintf(buf, len, "BIOS: %s (%s) for a %s disc: no %s BIOS", p->file, bios_region_name(p->bios_region), disc, disc);
		break;
	default:
		snprintf(buf, len, "BIOS: %s missing: no BIOS file for a %s disc", p->file, disc);
		break;
	}
}
