/* The BIOS pick (src/wii/bios_pick.c) on a fake BIOS folder: every region with every set of files, the game's own
 * BIOS, long extensions, and the serial -> region rule.
 *     bios_pick_test DIR     (DIR: an empty folder the test may write) */
#include <stdio.h>
#include <string.h>
#include "../src/wii/bios_pick.h"

static int fails, checks;
static char dir[256];

static int exists(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	fclose(f);
	return 1;
}

/* The BIOS folder holds exactly the files named in list (space separated) */
static void folder(const char *list)
{
	static const char *const all[] = { "SCPH1000.BIN", "SCPH5500.BIN", "SCPH1001.BIN", "SCPH5501.BIN",
		"SCPH1002.BIN", "SCPH5502.BIN", "Crash.bin", "Game.bin", "Game.disc1.bin" };
	char path[320];
	for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
		snprintf(path, sizeof path, "%s/%s", dir, all[i]);
		remove(path);
	}
	char names[256], *tok;
	snprintf(names, sizeof names, "%s", list);
	for (tok = strtok(names, " "); tok; tok = strtok(NULL, " ")) {
		snprintf(path, sizeof path, "%s/%s", dir, tok);
		FILE *f = fopen(path, "wb");
		if (f) fclose(f);
	}
}

static void expect(const char *files, const char *game, int region, const char *file, int kind, int bios_region)
{
	bios_pick_t p;
	folder(files);
	memset(&p, 0x55, sizeof p);
	bios_pick(dir, game, region, exists, &p);
	checks++;
	if (strcmp(p.file, file) || p.kind != kind || p.bios_region != bios_region || p.disc_region != region) {
		fails++;
		printf("FAIL: folder [%s] game %s region %s: got %s kind %d bios %d, want %s kind %d bios %d\n", files, game,
			bios_region_name(region), p.file, p.kind, p.bios_region, file, kind, bios_region);
	}
}

static void region(const char *serial, int pal, int want)
{
	int got = bios_disc_region(serial, pal);
	checks++;
	if (got != want) {
		fails++;
		printf("FAIL: serial %s pal %d: region %s, want %s\n", serial ? serial : "(null)", pal, bios_region_name(got), bios_region_name(want));
	}
}

int main(int argc, char **argv)
{
	enum { J = BIOS_REGION_J, U = BIOS_REGION_U, E = BIOS_REGION_E };
	enum { GAME = BIOS_PICK_GAME, OWN = BIOS_PICK_REGION, OTHER = BIOS_PICK_OTHER, MISSING = BIOS_PICK_MISSING };
	const char *every = "SCPH1000.BIN SCPH5500.BIN SCPH1001.BIN SCPH5501.BIN SCPH1002.BIN SCPH5502.BIN";
	if (argc < 2) { printf("usage: bios_pick_test DIR\n"); return 2; }
	snprintf(dir, sizeof dir, "%s", argv[1]);

	/* The region table (the BIOS_SELECT.md report's table) */
	printf("%-44s %-8s %-8s %-8s\n", "BIOS folder", "J disc", "U disc", "E disc");
	{
		static const char *const sets[] = { "SCPH1000.BIN SCPH1001.BIN SCPH1002.BIN", "SCPH5500.BIN SCPH5501.BIN SCPH5502.BIN",
			"SCPH1001.BIN", "SCPH1000.BIN", "SCPH1002.BIN", "SCPH1001.BIN SCPH1002.BIN", "SCPH5500.BIN SCPH1002.BIN", "" };
		for (size_t s = 0; s < sizeof sets / sizeof sets[0]; s++) {
			printf("%-44s", sets[s][0] ? sets[s] : "(empty)");
			for (int r = J; r <= E; r++) {
				bios_pick_t p;
				folder(sets[s]);
				bios_pick(dir, "", r, exists, &p);
				printf(" %.8s%c", p.file, p.kind == MISSING ? '!' : p.kind == OTHER ? '*' : ' ');
			}
			printf("\n");
		}
		printf("(* another region's BIOS, ! missing)\n");
	}

	/* Every region with every file there: its own first file */
	expect(every, "", J, "SCPH1000.BIN", OWN, J);
	expect(every, "", U, "SCPH1001.BIN", OWN, U);
	expect(every, "", E, "SCPH1002.BIN", OWN, E);
	/* The second file of the region before any other region */
	expect("SCPH5500.BIN SCPH1001.BIN SCPH1002.BIN", "", J, "SCPH5500.BIN", OWN, J);
	expect("SCPH1000.BIN SCPH5501.BIN SCPH1002.BIN", "", U, "SCPH5501.BIN", OWN, U);
	expect("SCPH1000.BIN SCPH1001.BIN SCPH5502.BIN", "", E, "SCPH5502.BIN", OWN, E);
	/* The old rule's faults: a Japan disc got the USA BIOS first; now its own */
	expect("SCPH1001.BIN SCPH1000.BIN", "", J, "SCPH1000.BIN", OWN, J);
	/* Fallbacks: J -> U -> E, U -> J -> E, E -> U -> J */
	expect("SCPH1001.BIN SCPH1002.BIN", "", J, "SCPH1001.BIN", OTHER, U);
	expect("SCPH5501.BIN SCPH1002.BIN", "", J, "SCPH5501.BIN", OTHER, U);
	expect("SCPH1002.BIN", "", J, "SCPH1002.BIN", OTHER, E);
	expect("SCPH1000.BIN SCPH1002.BIN", "", U, "SCPH1000.BIN", OTHER, J);
	expect("SCPH5502.BIN", "", U, "SCPH5502.BIN", OTHER, E);
	expect("SCPH1000.BIN SCPH1001.BIN", "", E, "SCPH1001.BIN", OTHER, U);
	expect("SCPH5500.BIN", "", E, "SCPH5500.BIN", OTHER, J);
	/* None: the region's first file, missing */
	expect("", "", J, "SCPH1000.BIN", MISSING, J);
	expect("", "", U, "SCPH1001.BIN", MISSING, U);
	expect("", "", E, "SCPH1002.BIN", MISSING, E);
	expect("", "Crash.chd", E, "SCPH1002.BIN", MISSING, E);
	/* The game's own BIOS first, its name in biosFileName (the old code left SCPH1001.BIN there) */
	expect("Crash.bin SCPH1000.BIN SCPH1001.BIN SCPH1002.BIN", "Crash.chd", U, "Crash.bin", GAME, -1);
	expect("Crash.bin", "Crash.cue", E, "Crash.bin", GAME, -1);
	/* The last extension only, whatever its length (the old rule cut 4 characters) */
	expect("Game.bin SCPH1001.BIN", "Game.m3u8", U, "Game.bin", GAME, -1);
	expect("Game.disc1.bin Game.bin", "Game.disc1.chd", U, "Game.disc1.bin", GAME, -1);
	expect("Game.bin", "Game", U, "Game.bin", GAME, -1);
	expect("SCPH1001.BIN", "Crash.chd", U, "SCPH1001.BIN", OWN, U);   /* no own file */
	expect("SCPH1001.BIN", ".bin", U, "SCPH1001.BIN", OWN, U);        /* a dot file keeps its whole name: ".bin.bin" */
	expect(every, NULL, U, "SCPH1001.BIN", OWN, U);
	/* A region out of range is USA */
	{
		bios_pick_t p;
		folder(every);
		bios_pick(dir, "", 7, exists, &p);
		checks++;
		if (strcmp(p.file, "SCPH1001.BIN") || p.disc_region != U) { fails++; printf("FAIL: region 7 gave %s\n", p.file); }
	}

	/* Serials */
	region("SLPS01234", 0, J); region("SCPS10001", 0, J); region("SLPM86034", 0, J); region("SIPS60001", 0, J);
	region("PAPX90001", 0, J); region("PCPX96001", 0, J); region("SLKA25001", 0, J); region("SCAJ20001", 0, J);
	region("SLUS00892", 0, U); region("SCUS94228", 0, U); region("PUPX12345", 0, U);
	region("SLES00001", 0, E); region("SCES00344", 0, E); region("SCED01234", 0, E); region("SLED00001", 0, E);
	region("PBPX95001", 0, E); region("PBPX95007", 0, E); region("DTLS3035X", 0, E);
	region("PBPX95002", 0, U); region("PBPX95002", 1, E);   /* not one of the PAL ones: the PAL/NTSC answer */
	region("slus00892", 1, U);                              /* case-blind */
	region("SLUS99999", 1, U);                              /* a homebrew id with a USA prefix is USA */
	region("", 0, U); region("", 1, E); region(NULL, 1, E); region("HBREW0001", 0, U);
	region("SLU", 1, E);                                    /* too short for any prefix */

	/* The log line */
	{
		bios_pick_t p;
		char line[160];
		folder("SCPH1001.BIN");
		bios_pick(dir, "", J, exists, &p);
		bios_pick_reason(&p, line, sizeof line);
		checks++;
		if (strcmp(line, "BIOS: SCPH1001.BIN (USA) for a Japan disc: no Japan BIOS")) { fails++; printf("FAIL: reason \"%s\"\n", line); }
		folder("");
		bios_pick(dir, "", E, exists, &p);
		bios_pick_reason(&p, line, sizeof line);
		checks++;
		if (strcmp(line, "BIOS: SCPH1002.BIN missing: no BIOS file for a Europe disc")) { fails++; printf("FAIL: reason \"%s\"\n", line); }
	}
	folder("");
	printf("bios_pick: %d of %d checks failed\n", fails, checks);
	return fails ? 1 : 0;
}
