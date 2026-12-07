/* cdimg_util_test.c - the pure helpers of cdriso.c, on the host.
 *
 *     cc -std=c11 -O2 -o cdimg_util_test tests/cdimg_util_test.c src/features/disc/cdimg_util.c
 *     ./cdimg_util_test [scratch folder]
 *
 * cc ... -DLEGACY builds the same checks against the logic src/core/cdriso.c had before the loader fixes (copied from
 * be8486ce, with the Wii's 32-bit int and long made explicit), to show the checks fail on the old code.
 * Exit status = the number of failed checks.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "../src/features/disc/cdimg_util.h"

#ifdef LEGACY
/* be8486ce: .pbp was matched as exactly ".pbp" or ".PBP"; .cue exactly ".cue"; the FILE line by sscanf
 * (quoted, else one word); the folder part cut to the base name; positions in a 32-bit long, sizes in an int. */
#undef cd_ext_is
static int legacy_ext_is(const char *path, const char *ext)
{
	const char *e = strlen(path) >= strlen(ext) ? path + strlen(path) - strlen(ext) : NULL;
	if (!strcmp(ext, ".pbp"))
		return e && (!strcmp(e, ".pbp") || !strcmp(e, ".PBP"));
	if (!strcmp(ext, ".cue"))
		return e && !strcmp(e, ".cue");
	/* the others (.cbn, .cbin, .chd) were already strcasecmp */
	{
		size_t i;
		if (!e)
			return 0;
		for (i = 0; ext[i]; i++)
			if ((e[i] | 0x20) != (ext[i] | 0x20))
				return 0;
		return 1;
	}
}
#define cd_ext_is legacy_ext_is

static int legacy_file_name(const char *line, char *out, size_t n)
{
	char tmpb[256];
	(void)n;
	if (sscanf(line, " FILE \"%255[^\"]\"", tmpb) != 1 && sscanf(line, " FILE %255s", tmpb) != 1)
		return 0;
	strcpy(out, tmpb);
	return 1;
}
#define cd_cue_file_name legacy_file_name

static char *legacy_fgets(char *buf, int n, FILE *f) { return fgets(buf, n > 256 ? 256 : n, f); }
#define cd_fgets_line legacy_fgets

static int legacy_paths(const char *cue, const char *name, char out[2][1024], size_t n)
{
	const char *s = strrchr(name, '\\'), *c = strrchr(cue, '/');
	(void)n;
	if (!s)
		s = strrchr(name, '/');
	s = s ? s + 1 : name;
	snprintf(out[0], 1024, "%.*s%s", c ? (int)(c - cue) + 1 : 0, cue, s);
	return 1;
}
#define cd_cue_paths legacy_paths

static int64_t legacy_offset(uint64_t base, int sector, int size)
{
	return (int32_t)(base + (int32_t)(sector * size));   /* long pos = base + sector * 2352 */
}
#define cd_sector_offset legacy_offset

static int64_t legacy_size(FILE *f)
{
	int size;   /* int trackFileSize = ftell(...) */
	fseek(f, 0, SEEK_END);
	size = (int)ftell(f);
	return size;
}
#define cd_file_size legacy_size

/* parsecue: token = strtok(line, " ") */
static int legacy_keyword(const char *line, char *out, size_t n)
{
	char tmp[CD_CUE_LINE];
	char *t;
	(void)n;
	strncpy(tmp, line, sizeof tmp - 1);
	tmp[sizeof tmp - 1] = 0;
	t = strtok(tmp, " ");
	if (!t)
		return 0;
	strcpy(out, t);
	return 1;
}
#define cd_cue_keyword legacy_keyword
#endif

static int failures, checks;

static void check(int ok, const char *what, const char *got)
{
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL: %s (got %s)\n", what, got ? got : "(null)");
	}
}

static void ext(const char *path, const char *e, int want)
{
	char what[200];
	snprintf(what, sizeof what, "cd_ext_is(\"%s\", \"%s\") is %d", path, e, want);
	check(cd_ext_is(path, e) == want, what, want ? "0" : "1");
}

static void name(const char *line, const char *want, const char *what)
{
	char out[CD_CUE_LINE];
	int ok = cd_cue_file_name(line, out, sizeof out);
	check(want ? (ok && !strcmp(out, want)) : !ok, what, ok ? out : "(no name)");
}

static void paths(const char *cue, const char *nm, int want_n, const char *p0, const char *p1, const char *what)
{
	char out[2][1024];
	int n = cd_cue_paths(cue, nm, out, sizeof out[0]);
	int ok = n == want_n && (n < 1 || !strcmp(out[0], p0)) && (n < 2 || !strcmp(out[1], p1));
	char got[2100];
	snprintf(got, sizeof got, "%d: %s | %s", n, n > 0 ? out[0] : "-", n > 1 ? out[1] : "-");
	check(ok, what, got);
}

int main(int argc, char **argv)
{
	const char *scratch = argc > 1 ? argv[1] : ".";
	char path[1024], got[64];
	FILE *f;
	size_t i;

	/* G2/G3: one case-blind extension check */
	ext("sd:/g/Game.pbp", ".pbp", 1);
	ext("sd:/g/Game.PBP", ".pbp", 1);
	ext("sd:/g/Game.Pbp", ".pbp", 1);
	ext("sd:/g/Game.pBP", ".pbp", 1);
	ext("sd:/g/Game.cue", ".cue", 1);
	ext("sd:/g/Game.CUE", ".cue", 1);
	ext("sd:/g/Game.Cue", ".cue", 1);
	ext("sd:/g/Game.ChD", ".chd", 1);
	ext("sd:/g/Game.CBN", ".cbn", 1);
	ext("sd:/g/Game.CBIN", ".cbin", 1);
	ext("sd:/g/Game.pbpx", ".pbp", 0);
	ext("sd:/g/pbp", ".pbp", 0);
	ext("sd:/g/Game.bin", ".pbp", 0);
	ext("pbp", ".pbp", 0);
	ext("", ".pbp", 0);

	/* G4: the FILE line */
	name("FILE \"Game (Track 1).bin\" BINARY\r\n", "Game (Track 1).bin", "quoted name with spaces and parentheses");
	name("FILE Game name with spaces.bin BINARY\r\n", "Game name with spaces.bin", "unquoted name with spaces");
	name("FILE Game name with spaces.bin\n", "Game name with spaces.bin", "unquoted name with spaces, no type");
	name("FILE Game.bin BINARY\n", "Game.bin", "unquoted one word");
	name("  FILE\tGame.bin\tBINARY  \r\n", "Game.bin", "tabs and indentation");
	name("FILE \"Audio/track02.bin\" WAVE\n", "Audio/track02.bin", "a folder part is kept (G5)");
	name("FILE BINARY\n", "BINARY", "a file called BINARY is a name, not a type");
	name("TRACK 01 MODE2/2352\n", NULL, "not a FILE line");
	name("FILE \n", NULL, "no name");

	/* parsecue's dispatch: the keyword, then (for FILE) the name, exactly as cdriso.c calls them. A cue written
	 * with tabs (a tab after FILE, tab-indented TRACK/INDEX) must read as a cue with a track file. */
	{
		static const char *const cue[] = {
			"FILE\t\"Game.bin\"\tBINARY\r\n", "\tTRACK 01 MODE2/2352\r\n", "\t\tINDEX\t01 00:00:00\r\n",
		};
		static const char *const kws[] = { "FILE", "TRACK", "INDEX" };
		char kw[16], nm[CD_CUE_LINE];
		int k, files = 0, ok = 1;
		for (k = 0; k < 3; k++) {
			int have = cd_cue_keyword(cue[k], kw, sizeof kw);
			if (!have || strcmp(kw, kws[k])) {
				ok = 0;
				snprintf(got, sizeof got, "line %d: %s", k, have ? kw : "(none)");
			}
			if (have && !strcmp(kw, "FILE") && cd_cue_file_name(cue[k], nm, sizeof nm) && !strcmp(nm, "Game.bin"))
				files++;
		}
		if (ok && files != 1) {
			ok = 0;
			snprintf(got, sizeof got, "%d file names", files);
		}
		check(ok, "a tab after FILE and tab-indented TRACK/INDEX lines parse as a cue", ok ? "" : got);
		check(!cd_cue_keyword("   \r\n", kw, sizeof kw), "a blank line has no keyword", "?");
		check(cd_cue_keyword("REM  comment\n", kw, sizeof kw) && !strcmp(kw, "REM"), "REM keyword", kw);
	}

	/* G4: a line longer than the buffer is one line, not two */
	{
		char big[700], line[CD_CUE_LINE], nm[CD_CUE_LINE];
		int lines = 0, got_name = 0;
		size_t long_len = 0;

		strcpy(big, "FILE \"");
		memset(big + 6, 'a', 580);
		strcpy(big + 6 + 580, ".bin\" BINARY");
		snprintf(path, sizeof path, "%s/cdimg_util_cue.tmp", scratch);
		f = fopen(path, "wb");
		if (!f) {
			printf("cannot write %s\n", path);
			return 99;
		}
		fprintf(f, "%s\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n", big);
		fclose(f);
		f = fopen(path, "rb");
		while (cd_fgets_line(line, sizeof line, f)) {
			lines++;
			if (cd_cue_file_name(line, nm, sizeof nm)) {
				got_name = 1;
				long_len = strlen(nm);
			}
		}
		fclose(f);
		remove(path);
		snprintf(got, sizeof got, "%d lines", lines);
		check(lines == 3, "a 600-byte FILE line is one line (3 lines in the cue)", got);
		snprintf(got, sizeof got, "%d, %u bytes", got_name, (unsigned)long_len);
		check(got_name && long_len == 584, "the whole 584-byte name is read", got);
	}

	/* G5: where the track file is looked for */
	paths("sd:/wiistation/isos/G/Game.cue", "Audio/track02.bin", 2,
	      "sd:/wiistation/isos/G/Audio/track02.bin", "sd:/wiistation/isos/G/track02.bin", "a folder part, then the base name");
	paths("sd:/wiistation/isos/G/Game.cue", "Audio\\track02.bin", 2,
	      "sd:/wiistation/isos/G/Audio/track02.bin", "sd:/wiistation/isos/G/track02.bin", "backslashes in the folder part");
	paths("sd:/wiistation/isos/G/Game.cue", "./track02.bin", 1, "sd:/wiistation/isos/G/track02.bin", "", "a leading ./");
	paths("sd:/wiistation/isos/G/Game.cue", "track02.bin", 1, "sd:/wiistation/isos/G/track02.bin", "", "a bare name");
	paths("sd:/wiistation/isos/G/Game.cue", "C:\\Rips\\Game\\track02.bin", 1,
	      "sd:/wiistation/isos/G/track02.bin", "", "a dumper's absolute path falls back to the base name only");
	paths("sd:/wiistation/isos/G/Game.cue", "Audio/", 0, "", "", "a folder with no file name");

	/* G6: sector offsets and file sizes past 2 GiB */
	{
		int64_t off = cd_sector_offset(0, 1000000, 2352);
		snprintf(got, sizeof got, "%lld", (long long)off);
		check(off == 2352000000LL, "sector 1,000,000 of a raw image is at byte 2,352,000,000", got);
		off = cd_sector_offset(3000000000u, 1000, 2048);
		snprintf(got, sizeof got, "%lld", (long long)off);
		check(off == 3002048000LL, "a track base of 3,000,000,000 plus 1000 cooked sectors", got);
		off = cd_sector_offset(100, 5, 2352);
		check(off == 11860, "a small offset is unchanged", "?");
	}
	{
		const int64_t want = 2500LL * 1024 * 1024 + 1;   /* 2.44 GiB: past 2 GiB, under FAT32's 4 GiB */
		int64_t size;
		snprintf(path, sizeof path, "%s/cdimg_util_big.tmp", scratch);
		f = fopen(path, "wb");
		if (!f) {
			printf("cannot write %s\n", path);
			return 99;
		}
#ifdef _WIN32
		_fseeki64(f, want - 1, SEEK_SET);
#else
		fseeko(f, (off_t)(want - 1), SEEK_SET);
#endif
		fputc(0, f);
		fclose(f);
		f = fopen(path, "rb");
		size = f ? cd_file_size(f) : -2;
		if (f)
			fclose(f);
		remove(path);
		snprintf(got, sizeof got, "%lld", (long long)size);
		check(size == want, "the size of a 2.44 GiB file", got);
	}

	(void)i;
	printf("cdimg_util: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
