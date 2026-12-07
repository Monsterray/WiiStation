/* cd_boot_test.c - the SYSTEM.CNF boot line and the serial rule (cd_boot.c), on the host.
 *
 *     cc -std=c11 -O2 -o cd_boot_test tests/cd_boot_test.c src/features/disc/cd_boot.c
 *     ./cd_boot_test
 *
 * The samples live in tests/cd_boot_samples.tsv (the SYSTEM.CNF texts of real discs read from the library on
 * 2026-11-22 and the odd spellings the old parsers disagreed on). tests/disc_serial_py_test.py runs the same
 * file through the PC's port (scripts/disc_serial.py), so the two rules cannot drift.
 * Exit status = the number of failed checks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/features/disc/cd_boot.h"

static int checks, failures;

static void want(const char *what, const char *text, size_t n, int found, const char *exe, const char *serial, int standard)
{
	cd_boot b;
	int rc = cd_boot_parse(text, n, &b);
	int ok = rc == found && (!found || (!strcmp(b.exe, exe) && !strcmp(b.serial, serial) && b.standard == standard));
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL: %s: found %d exe '%s' serial '%s' standard %d (want %d '%s' '%s' %d)\n", what, rc, b.exe, b.serial, b.standard, found, exe, serial, standard);
	}
}

/* the text column's C escapes (\r \n \t \0 \\) -> bytes; returns the length */
static size_t unescape(char *s)
{
	char *w = s, *r = s;
	size_t n;
	while (*r) {
		if (*r == '\\' && r[1]) {
			r++;
			*w++ = *r == 'r' ? '\r' : *r == 'n' ? '\n' : *r == 't' ? '\t' : *r == '0' ? '\0' : *r;
			r++;
		} else
			*w++ = *r++;
	}
	n = (size_t)(w - s);
	*w = 0;
	return n;
}

/* the next TAB-separated column of *p (ends it at the TAB or the end of the line); "" past the end */
static char *column(char **p)
{
	char *s = *p, *t = strchr(s, '\t');
	if (t) {
		*t = 0;
		*p = t + 1;
	} else
		*p = s + strlen(s);
	return s;
}

/* tests/game_id_samples.tsv: cd_game_id (path, the disc's SYSTEM.CNF) -> source and id */
static void game_id_rows(const char *file)
{
	FILE *f = fopen(file, "rb");
	char line[1024];
	int rows = 0;
	if (!f) {
		failures++;
		printf("FAIL: cannot read %s\n", file);
		return;
	}
	while (fgets(line, sizeof line, f)) {
		char *p = line, *name, *path, *text, *src, *id, id_out[CD_ID_MAX];
		static const char *const SRC[] = { "NONE", "?", "DISC", "NAME", "HOMEBREW" };
		cd_boot b;
		const cd_boot *disc = &b;
		size_t n;
		int rc, want_src, i;
		line[strcspn(line, "\r\n")] = 0;
		if (!line[0] || line[0] == '#')
			continue;
		name = column(&p);
		path = column(&p);
		text = column(&p);
		src = column(&p);
		id = column(&p);
		unescape(path);
		n = unescape(text);
		if (!strcmp(text, "-"))
			disc = NULL;
		else if (!strcmp(text, "PSXEXE"))
			cd_boot_psxexe(&b);
		else if (!cd_boot_parse(text, n, &b))
			disc = NULL;
		rc = cd_game_id(!strcmp(path, "-") ? NULL : path, disc, id_out);
		for (want_src = -1, i = 0; i < 5; i++)
			if (!strcmp(src, SRC[i]))
				want_src = i;
		checks++;
		if (rc != want_src || strcmp(id_out, !strcmp(id, "-") ? "" : id)) {
			failures++;
			printf("FAIL: game id '%s': src %d id '%s' (want %s '%s')\n", name, rc, id_out, src, id);
		}
		rows++;
	}
	fclose(f);
	checks++;
	if (rows < 18) {
		failures++;
		printf("FAIL: only %d game id rows read from %s\n", rows, file);
	}
}

/* what the rows cannot hold: the standard shape and the name rule's edges */
static void id_extra(void)
{
	char o[CD_ID_MAX];
	static const struct { const char *s; int std; } SH[] = {
		{ "SCUS94423", 1 }, { "sCUS94183", 1 }, { "PADTESTEX", 0 }, { "Homebrew", 0 }, { "SLUS99999", 1 },
		{ "SCUS9442", 0 }, { "SCUS944231", 0 }, { "", 0 }, { NULL, 0 }
	};
	size_t i;
	for (i = 0; i < sizeof SH / sizeof *SH; i++) {
		checks++;
		if (cd_serial_is_standard(SH[i].s) != SH[i].std) {
			failures++;
			printf("FAIL: cd_serial_is_standard('%s')\n", SH[i].s ? SH[i].s : "NULL");
		}
	}
	checks++;
	if (cd_name_serial(NULL, o) || cd_name_serial("", o) || !cd_name_serial("a/SLUS-00892/b", o) || strcmp(o, "SLUS00892")) {
		failures++;
		printf("FAIL: cd_name_serial edge cases\n");
	}
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "tests/cd_boot_samples.tsv";
	FILE *f = fopen(path, "rb");
	char line[1024];
	int rows = 0;
	if (!f) {
		printf("cannot read %s\n", path);
		return 2;
	}
	while (fgets(line, sizeof line, f)) {
		char *p = line, *name, *text, *found, *exe, *serial, *standard;
		size_t n;
		line[strcspn(line, "\r\n")] = 0;
		if (!line[0] || line[0] == '#')
			continue;
		name = column(&p);
		text = column(&p);
		found = column(&p);
		exe = column(&p);
		serial = column(&p);
		standard = column(&p);
		n = unescape(text);
		unescape(exe);
		want(name, text, n, atoi(found), exe, serial, atoi(standard));
		rows++;
	}
	fclose(f);

	if (rows < 35) {
		failures++;
		printf("FAIL: only %d sample rows read from %s\n", rows, path);
	}
	want("NULL", NULL, 0, 0, "", "", 0);

	/* the n argument, not the terminator, ends the text */
	{
		const char text[] = "BOOT = cdrom:\\SLUS_006.34;1\r\nBOOT = cdrom:\\SLUS_999.99;1\r\n";
		cd_boot b;
		checks++;
		if (!cd_boot_parse(text, 24, &b) || strcmp(b.exe, "SLUS_006.3") || strcmp(b.serial, "SLUS0063")) {
			failures++;
			printf("FAIL: n cuts the text: exe '%s' serial '%s'\n", b.exe, b.serial);
		}
	}
	/* a path longer than the buffer is cut, not overrun */
	{
		char text[600] = "BOOT = cdrom:\\";
		cd_boot b;
		size_t k = strlen(text);
		memset(text + k, 'A', 500);
		text[k + 500] = 0;
		checks++;
		if (!cd_boot_parse(text, strlen(text), &b) || strlen(b.exe) != CD_BOOT_EXE_MAX - 1 || b.standard) {
			failures++;
			printf("FAIL: long name: len %u standard %d\n", (unsigned)strlen(b.exe), b.standard);
		}
	}
	/* a disc with a PSX.EXE and no SYSTEM.CNF */
	{
		cd_boot b;
		cd_boot_psxexe(&b);
		checks++;
		if (strcmp(b.exe, "PSX.EXE;1") || strcmp(b.serial, "SLUS99999") || b.standard) {
			failures++;
			printf("FAIL: psxexe\n");
		}
	}

	game_id_rows(argc > 2 ? argv[2] : "tests/game_id_samples.tsv");
	id_extra();

	printf("cd_boot: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
