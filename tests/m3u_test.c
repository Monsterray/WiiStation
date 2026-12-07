/* m3u_test.c - the .m3u playlist parser, on the host.
 *
 *     cc -std=c11 -O2 -o m3u_test tests/m3u_test.c src/wii/fileBrowser/m3u.c
 *     ./m3u_test [scratch folder]
 *
 * Exit status = the number of failed checks.
 */
#include <stdio.h>
#include <string.h>

#include "../src/wii/fileBrowser/m3u.h"

static int failures, checks;

static void check(int ok, const char *what, const char *got)
{
	checks++;
	if (!ok)
	{
		failures++;
		printf("FAIL: %s (got %s)\n", what, got ? got : "(null)");
	}
}

static const char *PL = "sd:/wiistation/isos/FF9/FF9.m3u";

static void count(const char *text, int want, const char *what)
{
	char got[16];
	snprintf(got, sizeof got, "%d", m3u_count(text, (unsigned)strlen(text)));
	check(m3u_count(text, (unsigned)strlen(text)) == want, what, got);
}

/* The first entry of the playlist as a path. */
static void first(const char *text, const char *want, const char *what)
{
	static char out[4][M3U_PATH];
	int n = m3u_parse(text, (unsigned)strlen(text), PL, out, 4);
	check(n >= 1 && !strcmp(out[0], want), what, n >= 1 ? out[0] : "(none)");
}

int main(int argc, char **argv)
{
	static char out[3][M3U_PATH];
	char longline[M3U_PATH + 32];
	int n;

	/* The count (what the file browser shows) */
	count("Final Fantasy IX (USA) (Disc 1).chd\r\nFinal Fantasy IX (USA) (Disc 2).chd\r\n"
	      "Final Fantasy IX (USA) (Disc 3).chd\r\nFinal Fantasy IX (USA) (Disc 4).chd\r\n", 4, "four lines, CRLF");
	count("#EXTM3U\n#a comment\nDisc 1.cue\n\n   \nDisc 2.cue", 2, "comments and blanks do not count; no final newline");
	count("\xEF\xBB\xBF#EXTM3U\nDisc 1.cue\n", 1, "a byte order mark before a comment");
	count("\xEF\xBB\xBF" "Disc 1.cue\n", 1, "a byte order mark before an entry");
	count("  Disc 1.cue  \n\tDisc 2.cue\t\n", 2, "indented lines");
	count("A.cue\rB.cue\rC.cue", 3, "bare CR line ends");
	count("", 0, "an empty playlist");
	count("\n\n\r\n", 0, "only line breaks");
	count("Disc 1.cue", 1, "one line");
	count("#EXTINF:-1,Disc 1\nDisc 1.cue\n#EXTINF:-1,Disc 2\nDisc 2.cue\n", 2, "#EXTINF lines are not discs");

	/* Paths */
	first("FF9 (Disc 1).cue\n", "sd:/wiistation/isos/FF9/FF9 (Disc 1).cue", "relative: next to the playlist");
	first("./FF9 (Disc 1).cue\n", "sd:/wiistation/isos/FF9/FF9 (Disc 1).cue", "./ is the playlist's folder");
	first("Discs\\FF9 (Disc 1).cue\n", "sd:/wiistation/isos/FF9/Discs/FF9 (Disc 1).cue", "backslashes, relative");
	first("sd:/other/FF9.cue\n", "sd:/other/FF9.cue", "absolute with a device");
	first("smb:\\share\\FF9.cue\n", "smb:/share/FF9.cue", "absolute with a device, backslashes");
	first("/other/FF9.cue\n", "sd:/other/FF9.cue", "a leading slash: the playlist's device");
	first("\\other\\FF9.cue\r\n", "sd:/other/FF9.cue", "a leading backslash");
	first("FF9.cue  \r\n", "sd:/wiistation/isos/FF9/FF9.cue", "trailing spaces and CR");
	first("\xEF\xBB\xBF#EXTM3U\r\n#EXTINF:1,x\r\nFF9.cue\r\n", "sd:/wiistation/isos/FF9/FF9.cue", "BOM, header, info, entry");
	check(m3u_parse("a.cue\n", 6, "a.m3u", out, 3) == 1 && !strcmp(out[0], "a.cue"), "a playlist path with no folder", out[0]);
	check(m3u_parse("a.cue\n", 6, "sd:a.m3u", out, 3) == 1 && !strcmp(out[0], "sd:a.cue"), "a device and no folder", out[0]);
	check(m3u_parse("/a.cue\n", 7, "x.m3u", out, 3) == 1 && !strcmp(out[0], "/a.cue"), "a leading slash, no device", out[0]);

	/* Limits: the count goes on past max; a too long path is "" and keeps its number */
	n = m3u_parse("1\n2\n3\n4\n5\n", 10, PL, out, 3);
	check(n == 5, "the count is not cut at max", "");
	check(!strcmp(out[2], "sd:/wiistation/isos/FF9/3"), "max entries are written", out[2]);
	memset(longline, 'x', sizeof longline);
	longline[sizeof longline - 1] = 0;
	{
		static char text[sizeof longline + 16];
		snprintf(text, sizeof text, "%s\nB.cue\n", longline);
		n = m3u_parse(text, (unsigned)strlen(text), PL, out, 3);
		check(n == 2 && out[0][0] == 0 && !strcmp(out[1], "sd:/wiistation/isos/FF9/B.cue"),
		      "a path too long for the buffer is empty and keeps its place", out[0]);
	}
	check(m3u_parse("a.cue\n", 6, PL, out, 0) == 1, "max 0 only counts", "");

	/* A file */
	{
		const char *dir = argc > 1 ? argv[1] : ".";
		char path[512];
		FILE *f;
		snprintf(path, sizeof path, "%s/m3u_test.m3u", dir);
		f = fopen(path, "wb");
		if (f)
		{
			fputs("\xEF\xBB\xBF#EXTM3U\r\nOne.cue\r\nTwo.cue\r\n", f);
			fclose(f);
			n = m3u_read(path, out, 3);
			check(n == 2 && out[1][0] != 0 && strstr(out[1], "/Two.cue"), "m3u_read joins to the file's folder", out[1]);
			remove(path);
		}
		check(m3u_read("no/such/folder/x.m3u", out, 3) == -1, "m3u_read: a missing file", "");
	}

	/* G8: a long playlist is read whole; a disc that cannot be kept is reported, not dropped */
	{
		const char *dir = argc > 1 ? argv[1] : ".";
		char path[512], line[96];
		FILE *f;
		int i;
		snprintf(path, sizeof path, "%s/m3u_long_test.m3u", dir);
		f = fopen(path, "wb");
		if (f)
		{
			for (i = 1; i <= 300; i++)   /* about 15 KB: the old 4096-byte read lost three quarters of it */
			{
				snprintf(line, sizeof line, "Some Long Game Name (USA) (Disc %03d of 300).cue\r\n", i);
				fputs(line, f);
			}
			fclose(f);
			n = m3u_read(path, NULL, 0);
			snprintf(line, sizeof line, "%d", n);
			check(n == 300, "a 15 KB playlist of 300 discs is counted whole", line);
			remove(path);
		}
	}
#ifndef M3U_OLD_API   /* the report is new: -DM3U_OLD_API builds the checks above against the old m3u.c */
	{
		const char *dir = argc > 1 ? argv[1] : ".";
		char path[512], big[M3U_PATH + 40], msg[64];
		static char out8[8][M3U_PATH];
		struct m3u_report rep;
		FILE *f;
		int i;

		snprintf(path, sizeof path, "%s/m3u_report_test.m3u", dir);
		memset(big, 'y', sizeof big);
		big[sizeof big - 1] = 0;

		/* the third entry's path is too long: its number is reported */
		f = fopen(path, "wb");
		if (!f)
			return 99;
		fprintf(f, "A.cue\nB.cue\n%s.cue\nD.cue\n", big);
		fclose(f);
		n = m3u_load(path, out8, 8, &rep);
		check(n == 4 && rep.too_long == 3 && !rep.cut, "m3u_load names the entry whose path is too long", "");

		/* ... also past the entries the caller keeps (max 2) */
		n = m3u_load(path, out8, 2, &rep);
		check(n == 4 && rep.too_long == 3, "a too long entry past max is still reported", "");

		/* a clean list reports nothing */
		f = fopen(path, "wb");
		fputs("A.cue\nB.cue\n", f);
		fclose(f);
		n = m3u_load(path, out8, 8, &rep);
		check(n == 2 && rep.too_long == 0 && rep.cut == 0, "a clean playlist reports nothing", "");
		check(m3u_load("no/such/folder/x.m3u", out8, 8, &rep) == -1, "m3u_load: a missing file", "");

		/* longer than M3U_READ: cut at a line end, and said */
		f = fopen(path, "wb");
		for (i = 0; i < 2000; i++)
			fprintf(f, "Some Game (Disc %04d).cue\n", i);
		for (i = 0; i < 2000; i++)
			fprintf(f, "Another Game (Disc %04d).cue\n", i);
		fclose(f);
		n = m3u_load(path, out8, 8, &rep);
		snprintf(msg, sizeof msg, "%d entries, cut %d", n, rep.cut);
		check(rep.cut == 1 && n > 2000 && n < 4000, "a playlist over M3U_READ is cut at a line end and reported", msg);
		remove(path);
	}
#endif

	printf("m3u: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
