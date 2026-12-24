/* Host test of the next-disc lookup (src/wii/fileBrowser/next_disc.c) with the real folder names of
 * the library (C:/wiistation-lib/games) and the share's "<Game> (Disc N)" layout, on a fake file system.
 *   next_disc_test        exit status = failed checks */
#include "../src/wii/fileBrowser/next_disc.h"

#include <stdio.h>
#include <string.h>

static int checks, failed;

#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* The fake disk: every file and folder path; a path ending in '/' is a folder. */
static const char *const fs[] = {
	/* the library, FF IX: one folder per disc, .cue + .bin in each, a PDF beside them */
	"lib/Final Fantasy IX/",
	"lib/Final Fantasy IX/Final Fantasy IX Official Strategy Guide.pdf",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 1] [SLUS-01251]/",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 1] [SLUS-01251]/Final Fantasy IX [U] [Disc 1] [SLUS-01251].bin",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 1] [SLUS-01251]/Final Fantasy IX [U] [Disc 1] [SLUS-01251].cue",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 2] [SLUS-01295]/",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 2] [SLUS-01295]/Final Fantasy IX [U] [Disc 2] [SLUS-01295].bin",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 2] [SLUS-01295]/Final Fantasy IX [U] [Disc 2] [SLUS-01295].cue",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 3] [SLUS-01296]/",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 3] [SLUS-01296]/Final Fantasy IX [U] [Disc 3] [SLUS-01296].bin",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 3] [SLUS-01296]/Final Fantasy IX [U] [Disc 3] [SLUS-01296].cue",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 4] [SLUS-01297]/",
	"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 4] [SLUS-01297]/Final Fantasy IX [U] [Disc 4] [SLUS-01297].cue",
	/* FF VIII: "Disc1of4", a .img + .ccd + .cue set */
	"lib/Final Fantasy VIII/",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc1of4] [SLUS-00892]/",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc1of4] [SLUS-00892]/Final Fantasy VIII [NTSC-U] [Disc1of4] [SLUS-00892].ccd",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc1of4] [SLUS-00892]/Final Fantasy VIII [NTSC-U] [Disc1of4] [SLUS-00892].cue",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc1of4] [SLUS-00892]/Final Fantasy VIII [NTSC-U] [Disc1of4] [SLUS-00892].img",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc2of4] [SLUS-00908]/",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc2of4] [SLUS-00908]/Final Fantasy VIII [NTSC-U] [Disc2of4] [SLUS-00908].img",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc2of4] [SLUS-00908]/Final Fantasy VIII [NTSC-U] [Disc2of4] [SLUS-00908].cue",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc3of4] [SLUS-00909]/",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc3of4] [SLUS-00909]/Final Fantasy VIII [NTSC-U] [Disc3of4] [SLUS-00909].cue",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc4of4] [SLUS-00910]/",
	"lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc4of4] [SLUS-00910]/Final Fantasy VIII [NTSC-U] [Disc4of4] [SLUS-00910].cue",
	/* FF VII in the library today: the folder is "Final Fantasy VII 1", only disc 1 */
	"lib/Final Fantasy VII/",
	"lib/Final Fantasy VII/Final Fantasy VII 1/",
	"lib/Final Fantasy VII/Final Fantasy VII 1/Final Fantasy VII [U] [Disc 1] [SLUS-94163].cue",
	"lib/Final Fantasy VII/Final Fantasy VII 1/Final Fantasy VII [U] [Disc 1] [SLUS-94163].bin",
	/* the share's new layout (share_fix/renames.txt): "<Game> (Region) (Disc N)", originals set aside */
	"share/Final Fantasy VII/",
	"share/Final Fantasy VII/_originals/",
	"share/Final Fantasy VII/_originals/Final Fantasy 7 Disk 2-3.zip",
	"share/Final Fantasy VII/Final Fantasy VII (USA) (Disc 1)/",
	"share/Final Fantasy VII/Final Fantasy VII (USA) (Disc 1)/Final Fantasy VII (USA) (Disc 1).bin",
	"share/Final Fantasy VII/Final Fantasy VII (USA) (Disc 1)/Final Fantasy VII (USA) (Disc 1).cue",
	"share/Final Fantasy VII/Final Fantasy VII (Europe) (Disc 2)/",
	"share/Final Fantasy VII/Final Fantasy VII (Europe) (Disc 2)/Final Fantasy VII (Europe) (Disc 2).bin",
	"share/Final Fantasy VII/Final Fantasy VII (Europe) (Disc 2)/Final Fantasy VII (Europe) (Disc 2).cue",
	"share/Final Fantasy VII/Final Fantasy VII (USA) (Disc 3)/",
	"share/Final Fantasy VII/Final Fantasy VII (USA) (Disc 3)/Final Fantasy VII (USA) (Disc 3).bin",
	"share/Final Fantasy VII/Final Fantasy VII (USA) (Disc 3)/Final Fantasy VII (USA) (Disc 3).cue",
	/* loose files in one folder, two games, and a "Disc 2 of 3" spelling */
	"flat/Crash Bandicoot (USA).chd",
	"flat/Gex (USA) (Disc 2 of 3).chd",
	"flat/Gex (USA) (Disc 1 of 3).chd",
	"flat/Gex (USA) (Disc 3 of 3).chd",
	"flat/Gex Deep Cover (USA).chd",
	/* one PBP holding every disc, and a sequel whose name starts with the same words */
	"pbp/Final Fantasy VIII/",
	"pbp/Final Fantasy VIII/Final Fantasy VIII (USA).pbp",
	"pbp/Spyro the Dragon/",
	"pbp/Spyro the Dragon/Spyro the Dragon.cue",
	"pbp/Spyro the Dragon 2/",
	"pbp/Spyro the Dragon 2/Spyro the Dragon 2 - Ripto's Rage.cue",
	/* images whose names are all tags: which game, only the folder says */
	"tags/FF7/",
	"tags/FF7/(Disc 1).cue",
	"tags/FF7/(Disc 2).cue",
	"tags/FF8/",
	"tags/FF8/(Disc 1).cue",
	"tags/FF8/(Disc 2).cue",
	"tags/FF8/(Disc 3).cue",
	"tags/FF9/",
	"tags/FF9/(Disc 1)/",
	"tags/FF9/(Disc 1)/(Disc 1).cue",
	"tags/FF9/(Disc 2)/",
	"tags/FF9/(Disc 2)/(Disc 2).cue",
	NULL
};

#define BIG 1000   /* the folder "root/big" holds this many other games' discs and one game's three */

static char listed[16][64];   /* every folder the lookup asked for, to show which ones it never opens */
static int nlisted;

static int list(void *ud, const char *dir, nd_visit_fn visit, void *ctx)
{
	size_t dl = strlen(dir);
	int n = 0, known = 0, i;
	(void)ud;
	if (nlisted < 16) snprintf(listed[nlisted++], sizeof listed[0], "%s", dir);
	if (!strcmp(dir, "root/big")) {   /* a library folder: far more entries than any fixed buffer holds */
		char name[ND_NAME];
		for (i = 0; i < BIG; i++) {
			snprintf(name, sizeof name, "Filler Game %d (USA).chd", i);
			visit(ctx, name, 0);
		}
		visit(ctx, "Gex (USA) (Disc 1 of 3).chd", 0);
		visit(ctx, "Gex (USA) (Disc 2 of 3).chd", 0);
		visit(ctx, "Gex (USA) (Disc 3 of 3).chd", 0);
		return BIG + 3;
	}
	for (i = 0; fs[i]; i++) {
		const char *p = fs[i], *rest, *slash;
		char name[ND_NAME];
		size_t rl;
		if (strncmp(p, dir, dl) || p[dl] != '/') {
			if (!strncmp(p, dir, dl) && p[dl] == 0) known = 1;
			continue;
		}
		known = 1;
		rest = p + dl + 1;
		if (!*rest) continue;
		slash = strchr(rest, '/');
		rl = slash ? (size_t)(slash - rest) : strlen(rest);
		if (slash && slash[1]) continue;   /* deeper than one level */
		memcpy(name, rest, rl);
		name[rl] = 0;
		visit(ctx, name, slash != NULL);
		n++;
	}
	return known ? n : -1;
}

static int was_listed(const char *dir)
{
	int i;
	for (i = 0; i < nlisted; i++)
		if (!strcmp(listed[i], dir)) return 1;
	return 0;
}

static const char *base(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }

static void keys(void)
{
	char k[ND_NAME];
	int d, t;
	nd_key("Final Fantasy IX [U] [Disc 3] [SLUS-01296].cue", k, sizeof k, &d, &t);
	CHECK(!strcmp(k, "final fantasy ix") && d == 3 && t == 0);
	nd_key("Final Fantasy VIII [NTSC-U] [Disc1of4] [SLUS-00892]", k, sizeof k, &d, &t);
	CHECK(!strcmp(k, "final fantasy viii") && d == 1 && t == 4);
	nd_key("Gex (USA) (Disc 2 of 3).chd", k, sizeof k, &d, &t);
	CHECK(!strcmp(k, "gex") && d == 2 && t == 3);
	nd_key("Final Fantasy VII Disc 2", k, sizeof k, &d, &t);
	CHECK(!strcmp(k, "final fantasy vii") && d == 2);
	nd_key("Spyro the Dragon 2 - Ripto's Rage.cue", k, sizeof k, &d, &t);
	CHECK(!strcmp(k, "spyro the dragon 2 - ripto's rage") && d == 0);
	nd_key("Crash_Bandicoot   3 [SCUS-94244]", k, sizeof k, &d, &t);
	CHECK(!strcmp(k, "crash bandicoot 3") && d == 0);
	CHECK(nd_is_image("a.CUE") && nd_is_image("a.chd") && !nd_is_image("a.pdf") && !nd_is_image("Mr. Driller") && nd_is_image("a.cbin") && nd_is_image("a.cbn"));
}

/* nd_title: the name the menu's titles show */
static void titles(void)
{
	static const char *const cases[][2] = {
		{ "Final Fantasy IX [U] [Disc 1] [SLUS-01251].cue", "Final Fantasy IX (Disc 1)" },
		{ "Final Fantasy IX [U] [Disc 1] [SLUS-01251]",     "Final Fantasy IX (Disc 1)" },
		{ "Spyro the Dragon [NTSC-U] [SCUS-94228].cue",     "Spyro the Dragon" },
		{ "Final Fantasy VIII [NTSC-U] [Disc1of4] [SLUS-00892].img", "Final Fantasy VIII (Disc 1)" },
		{ "Gex (USA) (Disc 2 of 3).chd",                    "Gex (Disc 2)" },
		{ "Final Fantasy VII Disc 2.bin",                   "Final Fantasy VII (Disc 2)" },
		{ "Final Fantasy VII - Disc 3.cue",                 "Final Fantasy VII (Disc 3)" },
		{ "Spyro the Dragon 2 - Ripto's Rage.cue",          "Spyro the Dragon 2 - Ripto's Rage" },
		{ "Crash_Bandicoot   3 [SCUS-94244].pbp",           "Crash Bandicoot 3" },
		{ "Dr. Mario",                                      "Dr. Mario" },
		{ "Mr. Driller (USA).cue",                          "Mr. Driller" },
		{ "PSXTEST.EXE",                                    "PSXTEST" },
		{ "[SLUS-01251].bin",                               "[SLUS-01251]" },
		{ "Game",                                           "Game" },
	};
	char t[ND_NAME], small[12];
	unsigned i;
	for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		nd_title(cases[i][0], t, sizeof t);
		if (strcmp(t, cases[i][1])) printf("  title \"%s\" -> \"%s\"\n", cases[i][0], t);
		CHECK(!strcmp(t, cases[i][1]));
	}
	nd_title("Final Fantasy IX [U] [Disc 1] [SLUS-01251].cue", small, sizeof small);   /* cut, never overrun */
	CHECK(strlen(small) == sizeof small - 1 && !strncmp(small, "Final Fant", 10));
}

static void ff9(void)
{
	nd_disc d[ND_MAX];
	const char *cur = "lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 1] [SLUS-01251]/Final Fantasy IX [U] [Disc 1] [SLUS-01251].cue";
	int n = nd_find(cur, list, NULL, d, ND_MAX), i;
	CHECK(n == 4);
	for (i = 0; i < n; i++) CHECK(d[i].disc == i + 1);
	CHECK(d[0].current && !d[1].current && !d[2].current && !d[3].current);
	CHECK(!strcmp(d[0].path, cur));
	CHECK(!strcmp(d[2].path,
		"lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 3] [SLUS-01296]/Final Fantasy IX [U] [Disc 3] [SLUS-01296].cue"));
	/* playing disc 4: a .cue for every disc, never the .bin beside it */
	cur = "lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 4] [SLUS-01297]/Final Fantasy IX [U] [Disc 4] [SLUS-01297].cue";
	n = nd_find(cur, list, NULL, d, ND_MAX);
	CHECK(n == 4 && d[3].current);
	for (i = 0; i < n; i++) CHECK(!strcmp(base(d[i].path) + strlen(base(d[i].path)) - 4, ".cue"));
	/* playing the .bin of disc 2 (no .cue loaded): that file stays the current one */
	cur = "lib/Final Fantasy IX/Final Fantasy IX [U] [Disc 2] [SLUS-01295]/Final Fantasy IX [U] [Disc 2] [SLUS-01295].bin";
	n = nd_find(cur, list, NULL, d, ND_MAX);
	CHECK(n == 4 && d[1].current && !strcmp(d[1].path, cur));
}

static void ff8(void)
{
	nd_disc d[ND_MAX];
	int n = nd_find("lib/Final Fantasy VIII/Final Fantasy VIII [NTSC-U] [Disc2of4] [SLUS-00908]/Final Fantasy VIII [NTSC-U] [Disc2of4] [SLUS-00908].cue",
		list, NULL, d, ND_MAX), i;
	CHECK(n == 4);
	for (i = 0; i < n; i++) CHECK(d[i].disc == i + 1 && d[i].total == 4);
	CHECK(d[1].current);
	CHECK(strstr(d[0].path, "Disc1of4") && strstr(d[0].path, ".cue"));   /* .cue beats .ccd and .img */
}

static void ff7(void)
{
	nd_disc d[ND_MAX];
	/* the library today: "Final Fantasy VII 1" holds disc 1 only */
	int n = nd_find("lib/Final Fantasy VII/Final Fantasy VII 1/Final Fantasy VII [U] [Disc 1] [SLUS-94163].cue", list, NULL, d, ND_MAX);
	CHECK(n == 1 && d[0].current && d[0].disc == 1);
	/* the share's new layout: USA, Europe and USA discs of one game, _originals ignored */
	n = nd_find("share/Final Fantasy VII/Final Fantasy VII (USA) (Disc 1)/Final Fantasy VII (USA) (Disc 1).cue", list, NULL, d, ND_MAX);
	CHECK(n == 3 && d[0].disc == 1 && d[1].disc == 2 && d[2].disc == 3 && d[0].current);
	CHECK(strstr(d[1].path, "(Europe) (Disc 2)/Final Fantasy VII (Europe) (Disc 2).cue"));
}

static void flat(void)
{
	nd_disc d[ND_MAX];
	int n = nd_find("flat/Gex (USA) (Disc 2 of 3).chd", list, NULL, d, ND_MAX);
	CHECK(n == 3 && d[0].disc == 1 && d[1].disc == 2 && d[2].disc == 3 && d[1].current);
	CHECK(!strcmp(base(d[0].path), "Gex (USA) (Disc 1 of 3).chd"));   /* Gex Deep Cover is another game */
	nlisted = 0;
	n = nd_find("flat/Crash Bandicoot (USA).chd", list, NULL, d, ND_MAX);
	CHECK(n == 1 && d[0].current);
	/* a folder with a thousand other games' files: every disc of the one game is still found */
	nlisted = 0;
	n = nd_find("root/big/Gex (USA) (Disc 2 of 3).chd", list, NULL, d, ND_MAX);
	CHECK(n == 3 && d[0].disc == 1 && d[1].disc == 2 && d[2].disc == 3 && d[1].current);
	CHECK(nlisted == 1 && !was_listed("root"));   /* the parent of a flat folder is not read */
}

/* nd_release, and the disc of the same release first when a folder has two releases of one game */
static const char *const *names;
static int list_names(void *ud, const char *dir, nd_visit_fn visit, void *ctx)
{
	int i;
	(void)ud; (void)dir;
	for (i = 0; names[i]; i++) visit(ctx, names[i], 0);
	return i;
}

static void releases(void)
{
	static const char *const two[] = { "FF (Europe) (Disc 1).cue", "FF (Europe) (Disc 2).cue", "FF (France) (Disc 1).chd", "FF (France) (Disc 2).chd",
	                                   "FF (USA) (Disc 3).cue", NULL };
	nd_disc d[ND_MAX];
	char r[ND_NAME], tiny[6];
	CHECK(nd_release("Final Fantasy_VII  (Europe) (Disc 2) (Rev 1).cue", r, sizeof r) == 2 && !strcmp(r, "final fantasy vii (europe)"));
	CHECK(nd_release("Gex [SLUS-00001] [U] [Disc1of4].cue", r, sizeof r) == 1 && !strcmp(r, "gex (u)"));
	CHECK(nd_release("Magazine Demo Disc 5.cue", r, sizeof r) == 0 && !r[0]);
	CHECK(nd_release("Gex (USA", r, sizeof r) == 0 && nd_release("", r, sizeof r) == 0);
	CHECK(nd_release("Final Fantasy (Europe) (Disc 2)", tiny, sizeof tiny) == 2 && !strcmp(tiny, "final"));
	names = two;
	CHECK(nd_find("isos/FF (France) (Disc 2).chd", list_names, NULL, d, ND_MAX) == 3);
	CHECK(!strcmp(base(d[0].path), two[2]) && !strcmp(base(d[1].path), two[3]) && d[1].current && !strcmp(base(d[2].path), two[4]));
	CHECK(nd_find("isos/FF (Europe) (Disc 1).cue", list_names, NULL, d, ND_MAX) == 3 && !strcmp(base(d[1].path), two[1]));
}

static void all_tags(void)
{
	nd_disc d[ND_MAX];
	char r[ND_NAME];
	int n = nd_find("tags/FF7/(Disc 1).cue", list, NULL, d, ND_MAX);
	CHECK(n == 2 && d[0].current && !strcmp(d[1].path, "tags/FF7/(Disc 2).cue"));   /* FF8's third disc is not FF7's */
	n = nd_find("tags/FF9/(Disc 2)/(Disc 2).cue", list, NULL, d, ND_MAX);
	CHECK(n == 2 && d[1].current && !strcmp(d[0].path, "tags/FF9/(Disc 1)/(Disc 1).cue"));
	CHECK(nd_release("(Disc 1).cue", r, sizeof r) == 0 && !r[0]);
	CHECK(nd_release("[SLUS-00892] (Disc 1).cue", r, sizeof r) == 0 && !r[0]);
	CHECK(nd_release("(USA) - (Disc 1).cue", r, sizeof r) == 0 && !r[0]);
	CHECK(nd_release("D (USA) (Disc 1).cue", r, sizeof r) == 1 && nd_release("\xe3\x83\x89 (Disc 2).cue", r, sizeof r) == 2);
}

static void single(void)
{
	nd_disc d[ND_MAX];
	int n = nd_find("pbp/Final Fantasy VIII/Final Fantasy VIII (USA).pbp", list, NULL, d, ND_MAX);
	CHECK(n == 1 && d[0].current);   /* the caller advances cdrIsoMultidiskSelect */
	n = nd_find("pbp/Spyro the Dragon/Spyro the Dragon.cue", list, NULL, d, ND_MAX);
	CHECK(n == 1);                    /* the sequel's folder starts with the same words but is another game */
	/* a folder that cannot be listed, a name with no folder, an empty path */
	n = nd_find("nowhere/Game (Disc 1).cue", list, NULL, d, ND_MAX);
	CHECK(n == 1 && d[0].current && d[0].disc == 1);
	CHECK(nd_find("", list, NULL, d, ND_MAX) == 0);
	CHECK(nd_find("dir/", list, NULL, d, ND_MAX) == 0);
	n = nd_find("Game.cue", list, NULL, d, ND_MAX);
	CHECK(n == 1);
}

int main(void)
{
	keys();
	titles();
	ff9();
	ff8();
	ff7();
	flat();
	releases();
	all_tags();
	single();
	printf("next_disc_test: %d checks, %d failed\n", checks, failed);
	return failed ? 1 : 0;
}
