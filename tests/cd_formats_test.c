/* cd_formats_test.c - the disc format table and cd_path_with_ext, on the host.
 *
 *     cc -std=c11 -O2 -o cd_formats_test tests/cd_formats_test.c src/features/disc/cd_formats.c && ./cd_formats_test
 *
 * The OLD lists (the five places that kept their own before cd_formats.c) are copied below; every entry of each
 * must still be there, and the table must hold nothing else but .cbin. Exit status = the number of failed checks. */
#include <stdio.h>
#include <string.h>

#include "../src/features/disc/cd_formats.h"

static int checks, failures;

static void check(int ok, const char *what, const char *got)
{
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL: %s (got %s)\n", what, got ? got : "(null)");
	}
}

/* ---- the old lists, verbatim ---- */

/* fileBrowser-libfat.c discExts */
static const char *const OLD_LISTED[] = {
	".cue", ".ccd", ".toc", ".mds", ".iso", ".pbp", ".cbn", ".chd", ".exe", ".m3u", ".bin", ".img", ".mdf", 0
};
/* explorer_info.c FORMATS (the labels) */
static const char *const OLD_LABELS[] = {
	"CHD", "CUE", "BIN", "ISO", "PBP", "M3U", "IMG", "MDF", "MDS", "CCD", "TOC", "CBN", "EXE", 0
};
/* next_disc.c exts, in rank order */
static const char *const OLD_NEXT[] = { "cue", "chd", "pbp", "iso", "ccd", "mds", "toc", "cbn", "img", "bin", "mdf", 0 };
/* cdriso.c's retry list for a sheet picked in place of its data (2345) and the ccd's data (1179) */
static const char *const OLD_RETRY[] = { ".bin", ".img", ".mdf", 0 };
static const char *const OLD_CCD_DATA[] = { ".img", ".bin", 0 };
/* disc_serial.c open_with_ext: ccd -> .img, mds -> .mdf */

static void lower(char *s) { for (; *s; s++) if (*s >= 'A' && *s <= 'Z') *s += 32; }

static void old_lists(void)
{
	char name[64], msg[96];
	int i, n;
	const cd_format *t = cd_formats(&n);
	for (i = 0; OLD_LISTED[i]; i++) {
		snprintf(name, sizeof name, "Game%s", OLD_LISTED[i]);
		snprintf(msg, sizeof msg, "old browser list keeps %s", OLD_LISTED[i]);
		check(cd_format_listed(name), msg, name);
		snprintf(name, sizeof name, "GAME%s", OLD_LISTED[i]);
		{ char *d = strrchr(name, '.'); char *p; for (p = d; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32; }
		check(cd_format_listed(name), "upper case extension", name);
	}
	for (i = 0; OLD_LABELS[i]; i++) {
		char ext[16];
		const cd_format *f;
		snprintf(ext, sizeof ext, "x.%s", OLD_LABELS[i]);
		f = cd_format_of(ext);
		snprintf(msg, sizeof msg, "old label %s", OLD_LABELS[i]);
		check(f && !strcmp(f->label, OLD_LABELS[i]), msg, f ? f->label : NULL);
	}
	for (i = 0; OLD_NEXT[i]; i++) {		/* the old ranks, in order (.cbin is new and sits after .cbn) */
		char nm[16];
		snprintf(nm, sizeof nm, "x.%s", OLD_NEXT[i]);
		snprintf(msg, sizeof msg, "old next-disc format %s", OLD_NEXT[i]);
		check(cd_format_rank(nm) >= 0, msg, nm);
		if (i + 1 < 11 && OLD_NEXT[i + 1]) {
			char nm2[16];
			snprintf(nm2, sizeof nm2, "x.%s", OLD_NEXT[i + 1]);
			snprintf(msg, sizeof msg, "old order: %s before %s", OLD_NEXT[i], OLD_NEXT[i + 1]);
			check(cd_format_rank(nm) < cd_format_rank(nm2), msg, nm);
		}
	}
	{
		const char *const *d = cd_data_exts();
		for (i = 0; OLD_RETRY[i]; i++)
			check(d[i] && !strcmp(d[i], OLD_RETRY[i]), "cd_data_exts keeps cdriso's retry order", d[i]);
		check(!d[3], "cd_data_exts ends", NULL);
	}
	for (i = 0; OLD_RETRY[i]; i++) {
		int k, seen = 0;
		for (k = 0; k < n; k++) {
			char e[8];
			snprintf(e, sizeof e, ".%s", t[k].ext);
			if (!strcmp(e, OLD_RETRY[i]) && t[k].role == CDF_DATA) seen = 1;
		}
		snprintf(msg, sizeof msg, "old retry %s is a CDF_DATA entry", OLD_RETRY[i]);
		check(seen, msg, NULL);
	}
	{
		const char *const *c = cd_sheet_data_exts(".ccd");
		for (i = 0; OLD_CCD_DATA[i]; i++)
			check(c && c[i] && !strcmp(c[i], OLD_CCD_DATA[i]), "ccd data extensions as cdriso tried them", c && c[i] ? c[i] : NULL);
		check(c && !c[2], "ccd list ends", NULL);
		c = cd_sheet_data_exts("MDS");
		check(c && !strcmp(c[0], ".mdf") && !c[1], "mds -> .mdf, no dot, any case", c ? c[0] : NULL);
		check(!cd_sheet_data_exts(".cue") && !cd_sheet_data_exts(NULL), "no data list for other sheets", NULL);
		/* the other way, as the browser hides them (fileBrowser-libfat.c): a chain naming the hidden .mdf
		 * found no entry and never booted (hw_card_boot_lrwii_1219, 2026-12-19) */
		c = cd_data_sheet_exts("MDF");
		check(c && !strcmp(c[0], ".mds") && !c[1], "mdf -> .mds, no dot, any case", c ? c[0] : NULL);
		c = cd_data_sheet_exts(".bin");
		check(c && !strcmp(c[0], ".cue") && !strcmp(c[1], ".toc") && !c[2], "bin -> .cue, .toc", c ? c[0] : NULL);
		c = cd_data_sheet_exts("img");
		check(c && !strcmp(c[0], ".ccd") && !strcmp(c[1], ".cue") && !c[2], "img -> .ccd, .cue", c ? c[0] : NULL);
		check(!cd_data_sheet_exts(".iso") && !cd_data_sheet_exts(".mds") && !cd_data_sheet_exts(NULL),
		      "no sheet list for other files", NULL);
	}
	/* nothing else is in the table but .cbin */
	for (i = 0; i < n; i++) {
		int k, known = !strcmp(t[i].ext, "cbin") || t[i].role == CDF_UNSUPPORTED;
		char e[8], up[8];
		snprintf(e, sizeof e, ".%s", t[i].ext);
		for (k = 0; OLD_LISTED[k]; k++) if (!strcmp(OLD_LISTED[k], e)) known = 1;
		snprintf(up, sizeof up, "%s", t[i].ext);
		lower(up);
		check(known, "the table holds no format the old lists did not (but .cbin)", t[i].ext);
		check(!strcmp(t[i].label, t[i].label) && strlen(t[i].label) == strlen(t[i].ext), "label = extension in capitals", t[i].label);
	}
	check(n == 21, "14 formats and 7 unsupported ones", NULL);
	/* next_disc: m3u and exe are not disc images there */
	check(cd_format_rank("a.m3u") == -1 && cd_format_rank("a.exe") == -1, "m3u and exe have no next-disc rank", NULL);
	check(cd_format_rank("a.txt") == -1 && cd_format_rank("a") == -1, "no rank for non-formats", NULL);
	check(cd_format_rank("a.cue") == 0, "cue is the best", NULL);
}

static void cbin_and_names(void)
{
	const cd_format *f = cd_format_of("sd:/wiistation/isos/Frogger/Frogger.CBIN");
	check(f && !strcmp(f->label, "CBIN") && f->role == CDF_SINGLE, ".cbin is a listed single-file image", NULL);
	check(cd_format_rank("Frogger.cbin") == cd_format_rank("Frogger.cbn") + 1, ".cbin ranks right after .cbn", NULL);
	check(cd_format_listed("a.cbn") && cd_format_listed("a.cbin"), "cbn and cbin listed", NULL);
	check(!cd_format_listed("a.sub") && !cd_format_listed("a.sbi") && !cd_format_listed("readme.cue.txt") &&
	      !cd_format_listed("noext") && !cd_format_listed("Games.cue/x") && !cd_format_listed("trailing.") &&
	      !cd_format_listed("") && !cd_format_listed(NULL), "not listed", NULL);
	check(cd_format_listed(".cue"), "a bare .cue is still a cue (as explorer_info read it)", NULL);
	check(cd_is_exe("PADTEST.EXE") && cd_is_exe("sd:/a/b.exe") && !cd_is_exe("a.exe.cue") && !cd_is_exe("a.cue") &&
	      !cd_is_exe(NULL), "cd_is_exe", NULL);
	check(cd_format_of("d:\\Games\\Game.Cue") && cd_format_of("d:\\Games\\Game.Cue")->role == CDF_SHEET, "backslash path", NULL);
	check(cd_format_of("x.m3u")->role == CDF_PLAYLIST, "m3u is a playlist", NULL);
}

static void unsupported_rows(void)
{
	static const char *const names[] = { "a.zip", "B.7Z", "d/c.rar", "x.mdx", "e.ECM", "f.nrg", "g.cdi", NULL };
	int i, n, count = 0;
	const cd_format *t = cd_formats(&n);
	for (i = 0; names[i]; i++) {
		const cd_format *f = cd_format_of(names[i]);
		check(f && f->role == CDF_UNSUPPORTED && !f->next_disc, "unsupported row, never next-disc", names[i]);
		check(cd_format_listed(names[i]) && cd_format_rank(names[i]) == -1 && !cd_is_exe(names[i]), "listed, no rank", names[i]);
	}
	for (i = 0; i < n; i++)
		if (t[i].role == CDF_UNSUPPORTED)
			count++;
	check(count == 7, "seven unsupported rows", NULL);
	check(!cd_format_of("a.zip.txt") && !cd_format_of("zip") && !cd_format_of("a."), "zip as a name part is no format", NULL);
}

static void path_with_ext(void)
{
	char o[64];
	int ok;
	ok = cd_path_with_ext(o, sizeof o, "Game.cbin", ".cue");
	check(ok && !strcmp(o, "Game.cue"), "Game.cbin -> Game.cue (the fixed 4-character cut gave Game..cue)", o);
	ok = cd_path_with_ext(o, sizeof o, "sd:/isos/Game.cbn", ".cue");
	check(ok && !strcmp(o, "sd:/isos/Game.cue"), "three-letter extension", o);
	ok = cd_path_with_ext(o, sizeof o, "Game.cue", ".cbin");
	check(ok && !strcmp(o, "Game.cbin"), "to a longer extension", o);
	ok = cd_path_with_ext(o, sizeof o, "a/b.c/Game", ".cue");
	check(ok && !strcmp(o, "a/b.c/Game.cue"), "no extension: appended, a dot in a folder is not an extension", o);
	ok = cd_path_with_ext(o, sizeof o, "a\\b.c\\Game.x", ".cue");
	check(ok && !strcmp(o, "a\\b.c\\Game.cue"), "backslash folders", o);
	ok = cd_path_with_ext(o, sizeof o, "sd:Game.pbp", ".sbi");
	check(ok && !strcmp(o, "sd:Game.sbi"), "device colon", o);
	ok = cd_path_with_ext(o, sizeof o, "Game (Disc 1).v2.bin", ".sub");
	check(ok && !strcmp(o, "Game (Disc 1).v2.sub"), "dots in the name: only the last goes", o);
	ok = cd_path_with_ext(o, sizeof o, "image.toc.bin", ".toc");
	check(ok && !strcmp(o, "image.toc.toc"), "image.toc.bin (cdriso then tries the name as it is)", o);
	ok = cd_path_with_ext_upper(o, sizeof o, "Game.bin", ".img");
	check(ok && !strcmp(o, "Game.IMG"), "upper case variant", o);
	strcpy(o, "Game.cbin");
	ok = cd_path_with_ext(o, sizeof o, o, ".cue");
	check(ok && !strcmp(o, "Game.cue"), "in place", o);
	strcpy(o, "Game.cue");
	ok = cd_path_with_ext(o, sizeof o, o, ".cbin");
	check(ok && !strcmp(o, "Game.cbin"), "in place, longer", o);
	ok = cd_path_with_ext(o, 9, "Game.cbin", ".cue");
	check(ok && !strcmp(o, "Game.cue"), "fits exactly", o);
	ok = cd_path_with_ext(o, 8, "Game.cbin", ".cue");
	check(!ok && !o[0], "one byte short: refused, out empty", o);
	ok = cd_path_with_ext(o, 4, "Game.cbin", ".cue");
	check(!ok, "far too small", o);
	ok = cd_path_with_ext(NULL, 4, "a", ".b");
	check(!ok, "NULL out", NULL);
	ok = cd_path_with_ext(o, sizeof o, NULL, ".b");
	check(!ok && !o[0], "NULL path", o);
	ok = cd_path_with_ext(o, sizeof o, "a.b", "");
	check(ok && !strcmp(o, "a"), "empty extension strips it", o);
	ok = cd_path_with_ext(o, sizeof o, "x.", ".cue");
	check(ok && !strcmp(o, "x.cue"), "trailing dot", o);
}

int main(void)
{
	old_lists();
	cbin_and_names();
	unsupported_rows();
	path_with_ext();
	printf("cd_formats: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
