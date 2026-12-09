/* Which BIOS file a game starts with: the order is in bios_pick.h. */
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "bios_pick.h"

/* The name a missing BIOS is shown with */
static const char *const region_files[BIOS_REGIONS] = { "SCPH1000.BIN", "SCPH1001.BIN", "SCPH1002.BIN" };

/* The regions a disc of each region tries, in order */
static const int region_order[BIOS_REGIONS][BIOS_REGIONS] = {
	{ BIOS_REGION_J, BIOS_REGION_U, BIOS_REGION_E },
	{ BIOS_REGION_U, BIOS_REGION_J, BIOS_REGION_E },
	{ BIOS_REGION_E, BIOS_REGION_U, BIOS_REGION_J },
};

const char *bios_region_name(int region)
{
	static const char *const names[BIOS_REGIONS + 1] = { "Japan", "USA", "Europe", "any region" };
	return region >= 0 && region <= BIOS_REGION_ANY ? names[region] : "?";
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

static int pick_set(bios_pick_t *out, const char *file, int kind, int bios_region, const bios_file_t *id)
{
	snprintf(out->file, sizeof out->file, "%s", file);
	out->kind = kind;
	out->bios_region = bios_region;
	if (id)
		out->id = *id;
	else {
		memset(&out->id, 0, sizeof out->id);
		snprintf(out->id.file, sizeof out->id.file, "%s", file);
		out->id.region = -1;
		out->id.priority = BIOS_PRIO_UNKNOWN;
		out->id.kind = BIOS_ID_UNKNOWN;
	}
	return 1;
}

/* a before b: lower priority, then the newer version, then the name */
static int better(const bios_file_t *a, const bios_file_t *b)
{
	int c;
	if (a->priority != b->priority)
		return a->priority < b->priority;
	if ((c = strcmp(a->version, b->version)))
		return c > 0;
	return strcmp(a->file, b->file) < 0;
}

/* The best known dump of region r (a region-free one ranks after r's own by its priority), or NULL; r -1: the best
 * last-choice one (OpenBIOS). A file not in the table (patched, a bad dump) is only its game's own. */
static const bios_file_t *best(const bios_file_t *files, int n, int r)
{
	const bios_file_t *b = NULL;
	for (int i = 0; i < n; i++)
		if (files[i].kind == BIOS_ID_KNOWN && (r < 0 ? files[i].priority >= BIOS_PRIO_LAST
				: files[i].priority < BIOS_PRIO_LAST && (files[i].region == r || files[i].region == BIOS_REGION_ANY))
			&& (!b || better(&files[i], b)))
			b = &files[i];
	return b;
}

void bios_pick(const char *dir, const char *game_file, int region, int (*exists)(const char *path),
	const bios_file_t *files, int n, bios_pick_t *out)
{
	char path[320];
	const bios_file_t *f;
	if (region < 0 || region >= BIOS_REGIONS)
		region = BIOS_REGION_U;
	out->disc_region = region;

	/* 1. The game's own: the name without its last extension (".m3u8" too), only when one is left */
	if (game_file && game_file[0]) {
		const char *dot = strrchr(game_file, '.');
		int len = dot && dot != game_file ? (int)(dot - game_file) : (int)strlen(game_file);
		char own[64];
		if (len + 4 < (int)sizeof own) {
			snprintf(own, sizeof own, "%.*s.bin", len, game_file);
			snprintf(path, sizeof path, "%s/%s", dir, own);
			if (exists(path)) {
				const bios_file_t *id = NULL;
				for (int i = 0; i < n && !id; i++)
					if (!strcasecmp(files[i].file, own))
						id = &files[i];
				pick_set(out, own, BIOS_PICK_GAME, -1, id);
				return;
			}
		}
	}

	/* Files the table does not know: never for a region pick (a patched per-game BIOS must not reach other games) */
	if (bios_log)
		for (int i = 0; i < n; i++)
			if (files[i].kind != BIOS_ID_KNOWN) {
				char what[64], line[200];
				bios_describe(&files[i], what, sizeof what);
				snprintf(line, sizeof line, "BIOS folder: %s not used for a %s disc: %s, only its own game's BIOS",
					files[i].file, bios_region_name(region), what);
				bios_log(line);
			}

	/* 2-3. The disc's region, then the others */
	for (int r = 0; r < BIOS_REGIONS; r++)
		if ((f = best(files, n, region_order[region][r]))) {
			pick_set(out, f->file, r ? BIOS_PICK_OTHER : BIOS_PICK_REGION, f->region, f);
			return;
		}

	/* 3b. A last-choice BIOS (OpenBIOS), when no dump of any region is there (Monty, Q115, 2026-12-09) */
	if ((f = best(files, n, -1))) {
		pick_set(out, f->file, BIOS_PICK_OTHER, f->region, f);
		return;
	}

	/* 4. None */
	pick_set(out, region_files[region], BIOS_PICK_MISSING, region, NULL);
}

void bios_pick_reason(const bios_pick_t *p, char *buf, int len)
{
	const char *disc = bios_region_name(p->disc_region);
	char what[64];
	bios_describe(&p->id, what, sizeof what);
	switch (p->kind) {
	case BIOS_PICK_GAME:
		snprintf(buf, len, "BIOS: %s, the game's own, %s", p->file, what);
		break;
	case BIOS_PICK_REGION:
		snprintf(buf, len, "BIOS: %s, %s, for a %s disc", p->file, what, disc);
		break;
	case BIOS_PICK_OTHER:
		snprintf(buf, len, "BIOS: %s, %s, for a %s disc: no %s BIOS", p->file, what, disc, disc);
		break;
	default:
		snprintf(buf, len, "BIOS: %s missing: no BIOS file for a %s disc", p->file, disc);
		return;
	}
	if (p->id.kind == BIOS_ID_KNOWN && p->id.region == BIOS_REGION_ANY) {   /* no copy was here to test these */
		size_t n = strlen(buf);
		snprintf(buf + n, len - n, !strcmp(p->id.model, "PSP") ? " (untested: the PSP's, no shell)"
			: !strcmp(p->id.model, "OpenBIOS") ? " (untested: a free replacement BIOS, the last choice)" : " (untested)");
	}
}
