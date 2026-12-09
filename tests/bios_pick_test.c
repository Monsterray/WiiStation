/* The BIOS pick (src/wii/bios_pick.c) and the BIOS identification (src/wii/bios_id.c) on a fake BIOS folder: every
 * region with every set of files, priorities, files known by content whatever their names, the version text, unknown
 * files, files that are not used, the cache, the game's own BIOS, long extensions, and the serial -> region rule.
 * The fake files are 512 KB of a pattern; a fake table gives each real table entry the MD5 of its own pattern.
 *     bios_pick_test DIR     (DIR: an empty folder the test may write) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <sys/utime.h>
#define utime _utime
#define utimbuf _utimbuf
#else
#include <utime.h>
#endif
#include "../src/wii/bios_pick.h"

static int fails, checks;
static char dir[256];
static char logged[2048];

static void capture(const char *line)
{
	size_t n = strlen(logged);
	snprintf(logged + n, sizeof logged - n, "%s\n", line);
}

/* The fake table: the real one, each MD5 replaced by the MD5 of that entry's pattern */
static bios_known_t fake[40];
static char fake_md5[40][33];
static int fake_n;

/* 512 KB from a tag ("SCPH-5501 3.0"; anything else is a file no table knows), with text at an offset */
static unsigned char *pattern(const char *tag, const char *text, long at)
{
	static unsigned char buf[BIOS_SIZE];
	unsigned h = 2166136261u;
	for (const char *s = tag; *s; s++)
		h = (h ^ (unsigned char)*s) * 16777619u;
	for (long i = 0; i < BIOS_SIZE; i++) {
		h = h * 1103515245u + 12345u;
		buf[i] = (unsigned char)(h >> 16);
	}
	if (text)
		memcpy(buf + at, text, strlen(text));
	return buf;
}

static void make_fake_table(void)
{
	int n;
	const bios_known_t *t = bios_known_table(&n);
	char tag[40], ver[8], letter;
	for (int i = 0; i < n; i++) {
		fake[i] = t[i];
		snprintf(tag, sizeof tag, "%s %s", t[i].model, t[i].version);
		bios_hash(pattern(tag, NULL, 0), BIOS_SIZE, fake_md5[i], ver, &letter);
		fake[i].md5 = fake_md5[i];
	}
	fake_n = n;
	bios_known_override(fake, fake_n);
}

/* The files the test made, to remove them again */
static char made[64][64];
static int n_made;

static void put_bytes(const char *name, const void *data, long size)
{
	char path[320];
	snprintf(path, sizeof path, "%s/%s", dir, name);
	FILE *f = fopen(path, "wb");
	if (f) { fwrite(data, 1, size, f); fclose(f); }
	for (int i = 0; i < n_made; i++)
		if (!strcmp(made[i], name))
			return;
	if (n_made < 64)
		snprintf(made[n_made++], sizeof made[0], "%s", name);
}

static void put(const char *name, const char *tag)
{
	put_bytes(name, pattern(tag, NULL, 0), BIOS_SIZE);
}

static void wipe(void)
{
	char path[320];
	for (int i = 0; i < n_made; i++) {
		snprintf(path, sizeof path, "%s/%s", dir, made[i]);
		remove(path);
	}
	n_made = 0;
	snprintf(path, sizeof path, "%s/%s", dir, BIOS_ID_CACHE);
	remove(path);
}

/* The classic names hold the dump they are named after (SCPH1001.BIN: libretro's, v2.2) */
static const char *classic(const char *name)
{
	static const char *const map[][2] = {
		{ "SCPH1000.BIN", "SCPH-1000 1.0" }, { "SCPH5500.BIN", "SCPH-5500 3.0" }, { "SCPH1001.BIN", "SCPH-1001 2.2" },
		{ "SCPH5501.BIN", "SCPH-5501 3.0" }, { "SCPH1002.BIN", "SCPH-1002 2.2" }, { "SCPH5502.BIN", "SCPH-5502 3.0" },
	};
	for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
		if (!strcmp(map[i][0], name))
			return map[i][1];
	return name;   /* Crash.bin, Game.bin: a dump no table knows */
}

/* The BIOS folder holds exactly the files in list (space separated): "NAME" (classic(NAME)'s pattern) or
 * "NAME=MODEL_VERSION" ("bios.rom=SCPH-5502_3.0") */
static void folder(const char *list)
{
	char names[512], *tok;
	wipe();
	snprintf(names, sizeof names, "%s", list);
	for (tok = strtok(names, " "); tok; tok = strtok(NULL, " ")) {
		char *eq = strchr(tok, '='), tag[40];
		if (eq) {
			*eq = 0;
			snprintf(tag, sizeof tag, "%s", eq + 1);
			char *us = strchr(tag, '_');
			if (us) *us = ' ';
			put(tok, tag);
		} else
			put(tok, classic(tok));
	}
}

static int exists(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	fclose(f);
	return 1;
}

static void pick(const char *game, int region, bios_pick_t *p)
{
	bios_file_t files[BIOS_ID_FILES];
	int n = bios_scan(dir, files, BIOS_ID_FILES, NULL);
	memset(p, 0x55, sizeof *p);
	bios_pick(dir, game, region, exists, files, n, p);
}

static void expect(const char *files, const char *game, int region, const char *file, int kind, int bios_region)
{
	bios_pick_t p;
	folder(files);
	pick(game, region, &p);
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

static void check(int ok, const char *what)
{
	checks++;
	if (!ok) { fails++; printf("FAIL: %s\n", what); }
}

static int scan_hashed(void)
{
	bios_file_t files[BIOS_ID_FILES];
	int hashed = -1;
	bios_scan(dir, files, BIOS_ID_FILES, &hashed);
	return hashed;
}

static void set_time(const char *name, long t)
{
	char path[320];
	struct utimbuf u = { t, t };
	snprintf(path, sizeof path, "%s/%s", dir, name);
	utime(path, &u);
}

int main(int argc, char **argv)
{
	enum { J = BIOS_REGION_J, U = BIOS_REGION_U, E = BIOS_REGION_E };
	enum { GAME = BIOS_PICK_GAME, OWN = BIOS_PICK_REGION, OTHER = BIOS_PICK_OTHER, MISSING = BIOS_PICK_MISSING };
	const char *every = "SCPH1000.BIN SCPH5500.BIN SCPH1001.BIN SCPH5501.BIN SCPH1002.BIN SCPH5502.BIN";
	if (argc < 2) { printf("usage: bios_pick_test DIR\n"); return 2; }
	snprintf(dir, sizeof dir, "%s", argv[1]);
	bios_log = capture;

	/* The MD5 and the real table */
	{
		char md5[33], ver[8], letter;
		int n;
		const bios_known_t *t = bios_known_table(&n);
		bios_hash((const unsigned char *)"abc", 3, md5, ver, &letter);
		check(!strcmp(md5, "900150983cd24fb0d6963f7d28e17f72"), "md5(abc)");
		bios_hash((const unsigned char *)"", 0, md5, ver, &letter);
		check(!strcmp(md5, "d41d8cd98f00b204e9800998ecf8427e"), "md5()");
		check(n >= 26, "the table has the 24 console dumps and the 2 PS2 ones");
		for (int i = 0; i < n; i++) {
			int ok = strlen(t[i].md5) == 32 && strspn(t[i].md5, "0123456789abcdef") == 32;
			for (int k = 0; k < i; k++)
				ok &= strcmp(t[i].md5, t[k].md5) != 0;
			char what[80];
			snprintf(what, sizeof what, "table entry %d (%s %s): 32 hex digits, no repeat", i, t[i].model, t[i].version);
			check(ok, what);
		}
		/* The real MD5 of the workstation's v2.2 USA dump identifies as it */
		bios_file_t f;
		bios_identify("924e392ed05558ffdb115408c263dccf", "", 0, &f);
		char d[64];
		bios_describe(&f, d, sizeof d);
		check(f.kind == BIOS_ID_KNOWN && f.region == U && !strcmp(d, "SCPH-1001 v2.2 (USA)"), d);
		bios_identify("b9d9a0286c33dc6b7237bb13cd46fdee", "", 0, &f);
		bios_describe(&f, d, sizeof d);
		check(f.kind == BIOS_ID_KNOWN && f.region == E && !strcmp(d, "SCPH-7002 v4.1 (Europe)"), d);
		/* The PS2's PS1 BIOS: a known dump of its region, ranked after the consoles' */
		bios_identify("d8f485717a5237285e4d7c5f881b7f32", "", 0, &f);
		bios_describe(&f, d, sizeof d);
		check(f.kind == BIOS_ID_KNOWN && f.region == J && f.priority > 50 && !strcmp(d, "PS2 v5.0 (Japan)"), d);
		bios_identify("71f50ef4f4e17c163c78908e16244f7d", "", 0, &f);
		bios_describe(&f, d, sizeof d);
		check(f.kind == BIOS_ID_KNOWN && f.region == E && !strcmp(d, "PS2 SCPH-30003 v5.0 (Europe)"), d);
	}
	make_fake_table();

	/* The region table (the BIOS_SELECT.md report's table) */
	printf("%-44s %-13s %-13s %-13s\n", "BIOS folder", "J disc", "U disc", "E disc");
	{
		static const char *const sets[] = { "SCPH1000.BIN SCPH1001.BIN SCPH1002.BIN", "SCPH5500.BIN SCPH5501.BIN SCPH5502.BIN",
			"SCPH1000.BIN SCPH5500.BIN", "SCPH1001.BIN", "SCPH1000.BIN", "SCPH1002.BIN", "SCPH1001.BIN SCPH1002.BIN",
			"SCPH5500.BIN SCPH1002.BIN", "" };
		for (size_t s = 0; s < sizeof sets / sizeof sets[0]; s++) {
			printf("%-44s", sets[s][0] ? sets[s] : "(empty)");
			for (int r = J; r <= E; r++) {
				bios_pick_t p;
				folder(sets[s]);
				pick("", r, &p);
				printf(" %-12.12s%c", p.file, p.kind == MISSING ? '!' : p.kind == OTHER ? '*' : ' ');
			}
			printf("\n");
		}
		printf("(* another region's BIOS, ! missing)\n");
	}

	/* Every region with every file there: v3.0 first */
	expect(every, "", J, "SCPH5500.BIN", OWN, J);
	expect(every, "", U, "SCPH5501.BIN", OWN, U);
	expect(every, "", E, "SCPH5502.BIN", OWN, E);
	/* The region's own before any other region */
	expect("SCPH5500.BIN SCPH1001.BIN SCPH1002.BIN", "", J, "SCPH5500.BIN", OWN, J);
	expect("SCPH1000.BIN SCPH5501.BIN SCPH1002.BIN", "", U, "SCPH5501.BIN", OWN, U);
	expect("SCPH1000.BIN SCPH1001.BIN SCPH5502.BIN", "", E, "SCPH5502.BIN", OWN, E);
	expect("SCPH1000.BIN SCPH1001.BIN SCPH1002.BIN", "", E, "SCPH1002.BIN", OWN, E);
	/* The old rule's faults: a Japan disc got the USA BIOS first; now its own, even v1.0 */
	expect("SCPH1001.BIN SCPH1000.BIN", "", J, "SCPH1000.BIN", OWN, J);
	/* Fallbacks: J -> U -> E, U -> J -> E, E -> U -> J */
	expect("SCPH1001.BIN SCPH1002.BIN", "", J, "SCPH1001.BIN", OTHER, U);
	expect("SCPH5501.BIN SCPH1002.BIN", "", J, "SCPH5501.BIN", OTHER, U);
	expect("SCPH1002.BIN", "", J, "SCPH1002.BIN", OTHER, E);
	expect("SCPH1000.BIN SCPH1002.BIN", "", U, "SCPH1000.BIN", OTHER, J);
	expect("SCPH5502.BIN", "", U, "SCPH5502.BIN", OTHER, E);
	expect("SCPH1000.BIN SCPH1001.BIN", "", E, "SCPH1001.BIN", OTHER, U);
	expect("SCPH5500.BIN", "", E, "SCPH5500.BIN", OTHER, J);
	/* None: the region's classic name, missing */
	expect("", "", J, "SCPH1000.BIN", MISSING, J);
	expect("", "", U, "SCPH1001.BIN", MISSING, U);
	expect("", "", E, "SCPH1002.BIN", MISSING, E);
	expect("", "Crash.chd", E, "SCPH1002.BIN", MISSING, E);

	/* Any name: the content says what a file is */
	expect("my_bios.rom=SCPH-5501_3.0", "", U, "my_bios.rom", OWN, U);
	expect("SCPH1001.BIN=SCPH-5502_3.0", "", E, "SCPH1001.BIN", OWN, E);          /* named USA, a Europe dump */
	expect("SCPH1001.BIN=SCPH-5502_3.0", "", U, "SCPH1001.BIN", OTHER, E);
	expect("SCPH9002(7502).BIN=SCPH-7002_4.1 SCPH1001.BIN", "", E, "SCPH9002(7502).BIN", OWN, E);   /* the workstation's pair */
	expect("SCPH9002(7502).BIN=SCPH-7002_4.1 SCPH1001.BIN", "", U, "SCPH1001.BIN", OWN, U);
	expect("SCPH9002(7502).BIN=SCPH-7002_4.1 SCPH1001.BIN", "", J, "SCPH1001.BIN", OTHER, U);
	/* Priorities: v1.0 and SCPH-102 last; equal priority: the newer version, then the name */
	expect("a.bin=SCPH-1000_1.0 b.bin=SCPH-7000_4.0", "", J, "b.bin", OWN, J);
	expect("a.bin=SCPH-102_4.5 b.bin=SCPH-1002_2.2", "", E, "b.bin", OWN, E);
	expect("a.bin=SCPH-102_4.4 b.bin=SCPH-102_4.5", "", E, "b.bin", OWN, E);
	expect("a.bin=SCPH-1001_2.2 b.bin=SCPH-7001_4.1", "", U, "b.bin", OWN, U);
	expect("b.bin=SCPH-1001_2.2 a.bin=SCPH-1001_2.2", "", U, "a.bin", OWN, U);
	expect("a.bin=SCPH-5000_2.2 b.bin=SCPH-5500_3.0", "", J, "b.bin", OWN, J);

	/* The version text, for a dump the table does not know: identified, but only its own game's BIOS */
	{
		bios_pick_t p;
		const char *text = "System ROM Version 4.1 12/16/97 E";
		wipe();
		put_bytes("patched.bin", pattern("patched", text, 0x7FF32), BIOS_SIZE);
		logged[0] = 0;
		pick("", E, &p);
		check(p.kind == MISSING, "version text: not for a region pick");
		check(strstr(logged, "BIOS folder: patched.bin not used for a Europe disc: v4.1 (Europe), not a known dump, only its own game's BIOS") != NULL,
			"the log names the skipped version-text file");
		pick("patched.cue", E, &p);
		check(p.kind == GAME && p.id.region == E && p.id.kind == BIOS_ID_STRING && !strcmp(p.id.version, "4.1"), "version text: E 4.1, the game's own");
		char line[200];
		bios_pick_reason(&p, line, sizeof line);
		check(!strcmp(line, "BIOS: patched.bin, the game's own, v4.1 (Europe), not a known dump"), line);
		put("SCPH1002.BIN", classic("SCPH1002.BIN"));
		pick("", E, &p);
		check(p.kind == OWN && !strcmp(p.file, "SCPH1002.BIN"), "a known dump, never a version text");
		/* Across the end of a read chunk (8 KB) at every cut, and "A" is USA */
		for (int cut = 1; cut < 34; cut++) {
			char what[80];
			wipe();
			put_bytes("x.bin", pattern("x", "System ROM Version 3.0 11/18/96 A", 8192 - cut), BIOS_SIZE);
			pick("x.chd", U, &p);
			snprintf(what, sizeof what, "version text cut %d bytes before a chunk end", cut);
			check(p.kind == GAME && p.id.region == U && !strcmp(p.id.version, "3.0"), what);
		}
	}

	/* Unknown files: only their own game's BIOS, never another game's */
	{
		bios_pick_t p;
		folder("odd.bin=nothing_known");
		for (int r = J; r <= E; r++) {
			logged[0] = 0;
			pick("", r, &p);
			check(p.kind == MISSING, "an unknown file is not used for a region pick");
			check(strstr(logged, "BIOS folder: odd.bin not used for a ") != NULL && strstr(logged, "unknown BIOS, only its own game's BIOS") != NULL,
				"the log names the skipped unknown file");
		}
		pick("odd.iso", U, &p);
		check(p.kind == GAME && !strcmp(p.file, "odd.bin") && p.id.kind == BIOS_ID_UNKNOWN, "an unknown file is its own game's BIOS");
		folder("odd.bin=nothing_known SCPH1000.BIN");
		pick("", E, &p);
		check(p.kind == OTHER && !strcmp(p.file, "SCPH1000.BIN"), "another region's known BIOS, never an unknown file");
	}

	/* A game's own BIOS that is patched never reaches another game; a known dump with a game's name does */
	expect("Crash.bin", "Spyro.chd", U, "SCPH1001.BIN", MISSING, U);
	expect("Crash.bin SCPH1002.BIN", "Spyro.chd", U, "SCPH1002.BIN", OTHER, E);
	expect("Crash.bin", "Crash.chd", U, "Crash.bin", GAME, -1);
	expect("Crash.bin=SCPH-5501_3.0", "Spyro.chd", U, "Crash.bin", OWN, U);
	{
		bios_pick_t p;
		wipe();
		put_bytes("Crash.bin", pattern("Crash", "System ROM Version 2.2 12/04/95 A", 0x7FF32), BIOS_SIZE);
		put("SCPH1001.BIN", classic("SCPH1001.BIN"));
		pick("Spyro.chd", U, &p);
		check(!strcmp(p.file, "SCPH1001.BIN"), "a patched USA Crash.bin is not a USA disc's BIOS");
		pick("Crash.chd", U, &p);
		check(p.kind == GAME && !strcmp(p.file, "Crash.bin"), "but it is Crash's");
	}

	/* Files that are not used: other sizes (PS2 and PS3 images) */
	{
		bios_pick_t p;
		static unsigned char big[4 * 1024 * 1024];
		wipe();
		logged[0] = 0;
		put_bytes("ps2.bin", big, sizeof big);
		put_bytes("short.bin", big, 1000);
		put_bytes("README.txt", "Put a BIOS here", 15);
		pick("", U, &p);
		check(p.kind == MISSING, "PS2 and short images are not used");
		check(strstr(logged, "ps2.bin not used: 4194304 bytes") != NULL, "the log names the PS2 image");
		check(strstr(logged, "short.bin not used: 1000 bytes") != NULL, "the log names the short file");
		check(strstr(logged, "README") == NULL, "a text file is not named");
	}

	/* The PSP's image: every region's, after each region's own dumps, before another region's; "untested" */
	{
		bios_pick_t p;
		char line[200], d[64];
		bios_file_t f;
		bios_known_override(NULL, 0);
		bios_identify("c53ca5908936d412331790f4426c6c33", "", 0, &f);   /* the real table's MD5 */
		bios_known_override(fake, fake_n);
		check(f.kind == BIOS_ID_KNOWN && f.region == BIOS_REGION_ANY && !strcmp(f.model, "PSP"), "the PSP MD5 is a known dump");
		bios_describe(&f, d, sizeof d);
		check(!strcmp(d, "PSP v4.5 (any region)"), d);
		for (int r = J; r <= E; r++)
			expect("PSXONPSP660.bin=PSP_4.5", "", r, "PSXONPSP660.bin", OWN, BIOS_REGION_ANY);
		expect("PSXONPSP660.bin=PSP_4.5 SCPH1001.BIN", "", U, "SCPH1001.BIN", OWN, U);       /* after the region's own */
		expect("PSXONPSP660.bin=PSP_4.5 SCPH1000.BIN", "", J, "SCPH1000.BIN", OWN, J);       /* even v1.0 */
		expect("PSXONPSP660.bin=PSP_4.5 SCPH1001.BIN", "", J, "PSXONPSP660.bin", OWN, BIOS_REGION_ANY);   /* before another region's */
		expect("PSXONPSP660.bin=PSP_4.5 SCPH5501.BIN", "", E, "PSXONPSP660.bin", OWN, BIOS_REGION_ANY);
		folder("PSXONPSP660.bin=PSP_4.5");
		pick("", E, &p);
		bios_pick_reason(&p, line, sizeof line);
		check(!strcmp(line, "BIOS: PSXONPSP660.bin, PSP v4.5 (any region), for a Europe disc (untested: the PSP's, no shell)"), line);
	}

	/* The PS3's 512 KB ps1_rom.bin: every region's (Q114), before the PSP's (same priority, newer) */
	{
		bios_file_t f;
		char d[64];
		bios_known_override(NULL, 0);
		bios_identify("81bbe60ba7a3d1cea1d48c14cbcc647b", "", 0, &f);
		bios_known_override(fake, fake_n);
		bios_describe(&f, d, sizeof d);
		check(f.kind == BIOS_ID_KNOWN && f.region == BIOS_REGION_ANY && !strcmp(d, "PS3 v5.0 (any region)"), d);
		expect("ps1_rom.bin=PS3_5.0 PSXONPSP660.bin=PSP_4.5", "", J, "ps1_rom.bin", OWN, BIOS_REGION_ANY);
		expect("ps1_rom.bin=PS3_5.0 SCPH5502.BIN", "", E, "SCPH5502.BIN", OWN, E);
	}

	/* OpenBIOS: known by "OpenBIOS" at 0x78 (any build), used only when no dump of any region is there (Q115) */
	{
		bios_pick_t p;
		char md5[33], ver[8], letter, line[200], d[64];
		bios_file_t f;
		bios_hash(pattern("an OpenBIOS build", "OpenBIOS", 0x78), BIOS_SIZE, md5, ver, &letter);
		check(letter == 'O' && !ver[0], "the OpenBIOS mark at 0x78 is found in memory");
		bios_identify(md5, ver, letter, &f);
		bios_describe(&f, d, sizeof d);
		check(f.kind == BIOS_ID_KNOWN && f.region == BIOS_REGION_ANY && f.priority == BIOS_PRIO_LAST
			&& !strcmp(d, "OpenBIOS (any region)"), d);
		bios_hash(pattern("not it", "OpenBIOS", 0x79), BIOS_SIZE, md5, ver, &letter);
		check(letter != 'O', "the mark one byte off is not OpenBIOS");
		folder("");
		put_bytes("openbios.bin", pattern("an OpenBIOS build", "OpenBIOS", 0x78), BIOS_SIZE);
		pick("", U, &p);
		checks++;
		if (strcmp(p.file, "openbios.bin") || p.kind != OTHER) {
			fails++;
			printf("FAIL: OpenBIOS alone: got %s kind %d\n", p.file, p.kind);
		}
		bios_pick_reason(&p, line, sizeof line);
		check(!strcmp(line, "BIOS: openbios.bin, OpenBIOS (any region), for a USA disc: no USA BIOS (untested: a free replacement BIOS, the last choice)"), line);
		const char *after[][2] = { { "SCPH1000.BIN", "SCPH1000.BIN" }, { "SCPH5502.BIN", "SCPH5502.BIN" }, { "PSXONPSP660.bin", "PSXONPSP660.bin" } };
		for (int i = 0; i < 3; i++) {
			folder(i == 2 ? "PSXONPSP660.bin=PSP_4.5" : after[i][0]);
			put_bytes("openbios.bin", pattern("an OpenBIOS build", "OpenBIOS", 0x78), BIOS_SIZE);
			pick("", U, &p);
			checks++;
			if (strcmp(p.file, after[i][1])) {
				fails++;
				printf("FAIL: OpenBIOS ranked before %s: got %s\n", after[i][0], p.file);
			}
		}
		/* the cache keeps the mark: a second scan reads no file and still knows it */
		folder("");
		put_bytes("openbios.bin", pattern("an OpenBIOS build", "OpenBIOS", 0x78), BIOS_SIZE);
		pick("", J, &p);
		pick("", J, &p);
		check(!strcmp(p.file, "openbios.bin"), "OpenBIOS from the cache");
		wipe();
	}

	/* The cache: only new or changed files are read */
	{
		char path[320];
		wipe();
		folder("SCPH1001.BIN SCPH1002.BIN a.bin=SCPH-5500_3.0");
		check(scan_hashed() == 3, "first scan reads all 3");
		check(scan_hashed() == 0, "second scan reads none");
		snprintf(path, sizeof path, "%s/%s.tmp", dir, BIOS_ID_CACHE);
		check(!exists(path), "no cache .tmp left");
		put("a.bin", "SCPH-5502 3.0");      /* new content, same size */
		set_time("a.bin", 1000000000L);
		check(scan_hashed() == 1, "a changed file is read again");
		bios_pick_t p;
		pick("", E, &p);
		check(!strcmp(p.file, "a.bin") && p.id.region == E, "and identified again");
		snprintf(path, sizeof path, "%s/SCPH1002.BIN", dir);
		remove(path);
		check(scan_hashed() == 0, "a removed file: nothing read");
		snprintf(path, sizeof path, "%s/%s", dir, BIOS_ID_CACHE);
		size_t len = 0;
		char text[1024] = "";
		FILE *f = fopen(path, "rb");
		if (f) { len = fread(text, 1, sizeof text - 1, f); fclose(f); }
		text[len] = 0;
		check(strstr(text, "SCPH1002.BIN") == NULL && strstr(text, "SCPH1001.BIN\t524288\t") != NULL, "the cache drops a removed file");
		f = fopen(path, "wb");
		if (f) { fputs("garbage\nSCPH1001.BIN\t524288\tx\n", f); fclose(f); }
		check(scan_hashed() == 2, "a damaged cache: every file read again");
	}

	/* The game's own BIOS first, its name in biosFileName (the old code left SCPH1001.BIN there) */
	expect("Crash.bin SCPH1000.BIN SCPH1001.BIN SCPH1002.BIN", "Crash.chd", U, "Crash.bin", GAME, -1);
	expect("Crash.bin", "Crash.cue", E, "Crash.bin", GAME, -1);
	{
		bios_pick_t p;
		folder("Crash.bin=SCPH-5501_3.0");
		pick("Crash.cue", E, &p);
		check(p.kind == GAME && p.id.kind == BIOS_ID_KNOWN && !strcmp(p.id.model, "SCPH-5501"), "the game's own BIOS is identified too");
	}
	/* The last extension only, whatever its length (the old rule cut 4 characters) */
	expect("Game.bin SCPH1001.BIN", "Game.m3u8", U, "Game.bin", GAME, -1);
	expect("Game.disc1.bin Game.bin", "Game.disc1.chd", U, "Game.disc1.bin", GAME, -1);
	expect("Game.bin", "Game", U, "Game.bin", GAME, -1);
	expect("SCPH1001.BIN", "Crash.chd", U, "SCPH1001.BIN", OWN, U);   /* no own file */
	expect("SCPH1001.BIN", ".bin", U, "SCPH1001.BIN", OWN, U);        /* a dot file keeps its whole name: ".bin.bin" */
	expect(every, NULL, U, "SCPH5501.BIN", OWN, U);
	/* A region out of range is USA */
	{
		bios_pick_t p;
		folder(every);
		pick("", 7, &p);
		check(!strcmp(p.file, "SCPH5501.BIN") && p.disc_region == U, "region 7 is USA");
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

	/* The log lines */
	{
		bios_pick_t p;
		char line[200];
		folder("SCPH1001.BIN");
		pick("", J, &p);
		bios_pick_reason(&p, line, sizeof line);
		check(!strcmp(line, "BIOS: SCPH1001.BIN, SCPH-1001 v2.2 (USA), for a Japan disc: no Japan BIOS"), line);
		folder("x.bin=SCPH-5501_3.0");
		pick("", U, &p);
		bios_pick_reason(&p, line, sizeof line);
		check(!strcmp(line, "BIOS: x.bin, SCPH-5501 v3.0 (USA), for a USA disc"), line);
		folder("");
		pick("", E, &p);
		bios_pick_reason(&p, line, sizeof line);
		check(!strcmp(line, "BIOS: SCPH1002.BIN missing: no BIOS file for a Europe disc"), line);
	}
	wipe();
	printf("bios_pick: %d of %d checks failed\n", fails, checks);
	return fails ? 1 : 0;
}
