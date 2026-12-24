/* disc_serial_test.c - the explorer's serial reader (names, BOOT lines, every image layout), on the host.
 *
 *     cc -std=c11 -O2 -D_CRT_SECURE_NO_WARNINGS -o disc_serial_test tests/disc_serial_test.c src/wii/fileBrowser/disc_serial.c \
 *         src/wii/fileBrowser/m3u.c src/features/disc/cdimg_util.c src/features/disc/cd_formats.c src/features/disc/cd_boot.c
 *     ./disc_serial_test SCRATCH_DIR [name samples tsv] [path cases tsv]   (tests/menu_engine/run.sh builds and runs it)
 *
 * Builds a tiny ISO 9660 volume (SYSTEM.CNF in the root) in the sector layouts the explorer meets
 * (2048, raw 2352 with the data at 16 or 24, 2336), wraps it as iso/bin/img/mdf and behind a cue,
 * toc, ccd, mds and m3u, writes PBPs with a PARAM.SFO, and reads each one's serial.
 * Exit status = the number of failed checks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir((p), 0777)
#endif

#include "../src/wii/fileBrowser/disc_serial.h"
#include "../src/wii/fileBrowser/next_disc.h"
#include "../src/wii/card_set.h"
#include "../src/features/disc/cd_boot.h"
#include "../src/features/disc/cdimg_util.h"
#include "../src/wii/fileBrowser/m3u.h"

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#include <sys/stat.h>
#define make_dir(p) mkdir(p, 0777)
#endif

static int failures, checks;

static void check(int ok, const char *what, const char *got)
{
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL: %s (got %s)\n", what, got ? got : "(none)");
	}
}

static void want(const char *path, const char *serial, const char *what)
{
	char out[DS_SERIAL_MAX] = "";
	const int rc = ds_read_serial(path, out);
	char msg[256];
	snprintf(msg, sizeof msg, "%s: %s", what, serial ? serial : "no serial");
	check(serial ? rc == 1 && !strcmp(out, serial) : rc == 0, msg, rc ? out : NULL);
}

static void put_le32(unsigned char *p, unsigned v)
{
	p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

/* sector n of the volume: 2048 bytes */
static void make_volume(unsigned char (*sec)[2048], int count, const char *cnf)
{
	unsigned char *pvd = sec[16], *dir = sec[20], *r;
	memset(sec, 0, (size_t)count * 2048);
	pvd[0] = 1;
	memcpy(pvd + 1, "CD001", 5);
	pvd[156] = 34;
	put_le32(pvd + 156 + 2, 20);
	put_le32(pvd + 156 + 10, 2048);
	r = dir;
	r[0] = 34; r[32] = 1; r[33] = 0;  put_le32(r + 2, 20); put_le32(r + 10, 2048);	/* "." */
	r += 34;
	r[0] = 34; r[32] = 1; r[33] = 1;  put_le32(r + 2, 20); put_le32(r + 10, 2048);	/* ".." */
	r += 34;
	r[0] = 40; r[32] = 7; memcpy(r + 33, "OTHER.X", 7); put_le32(r + 2, 25); put_le32(r + 10, 10);
	r += 40;
	r[0] = 46; r[32] = 12; memcpy(r + 33, "SYSTEM.CNF;1", 12); put_le32(r + 2, 22); put_le32(r + 10, (unsigned)strlen(cnf));
	memcpy(sec[22], cnf, strlen(cnf));
}

static void write_image(const char *path, unsigned char (*sec)[2048], int count, unsigned stride, unsigned off)
{
	FILE *f = fopen(path, "wb");
	unsigned char frame[2448];
	int i;
	if (!f) { printf("cannot write %s\n", path); exit(2); }
	for (i = 0; i < count; i++) {
		memset(frame, 0xAA, sizeof frame);
		if (stride == 2352 || stride == 2448 || stride == 2336) {
			memset(frame, 0, 12);
			frame[0] = 0xFF;
		}
		memcpy(frame + off, sec[i], 2048);
		fwrite(frame, 1, stride, f);
	}
	fclose(f);
}

static void write_text(const char *path, const char *text)
{
	FILE *f = fopen(path, "wb");
	if (!f) { printf("cannot write %s\n", path); exit(2); }
	fputs(text, f);
	fclose(f);
}

static void write_pbp(const char *path, const char *discId)
{
	unsigned char b[0x200];
	unsigned char *sfo;
	memset(b, 0, sizeof b);
	memcpy(b, "\0PBP", 4);
	put_le32(b + 8, 0x28);		/* PARAM.SFO */
	put_le32(b + 12, 0x28 + 0x80);	/* the next section */
	put_le32(b + 0x24, 0x1000);
	sfo = b + 0x28;
	memcpy(sfo, "\0PSF", 4);
	put_le32(sfo + 8, 0x30);		/* key table */
	put_le32(sfo + 12, 0x40);		/* data table */
	put_le32(sfo + 16, 1);
	sfo[20] = 0; sfo[21] = 0;		/* key offset 0 */
	put_le32(sfo + 20 + 12, 0);		/* data offset 0 */
	memcpy(sfo + 0x30, "DISC_ID", 8);
	memcpy(sfo + 0x40, discId, strlen(discId));
	{
		FILE *f = fopen(path, "wb");
		if (!f) { printf("cannot write %s\n", path); exit(2); }
		fwrite(b, 1, 0x28 + 0x80, f);
		fclose(f);
	}
}

static void zeros(FILE *f, long n)
{
	static const unsigned char z[4096];
	while (n > 0) {
		const size_t k = n < (long)sizeof z ? (size_t)n : sizeof z;
		fwrite(z, 1, k, f);
		n -= (long)k;
	}
}

/* A PBP whose PARAM.SFO says discId and whose image (one stored block, sectors 16-31 of sec) holds the volume. */
static void write_pbp_image(const char *path, const char *discId, unsigned char (*sec)[2048])
{
	static unsigned char blk[16 * 2352];
	unsigned char entry[32];
	FILE *f;
	int i;
	write_pbp(path, discId);
	memset(blk, 0, sizeof blk);
	for (i = 0; i < 16; i++) {
		memset(blk + i * 2352 + 1, 0xFF, 10);		/* sync */
		memcpy(blk + i * 2352 + 24, sec[16 + i], 2048);
	}
	memset(entry, 0, sizeof entry);
	put_le32(entry, 0);
	put_le32(entry + 4, sizeof blk);		/* a block that did not shrink is stored as it is */
	f = fopen(path, "r+b");
	if (!f) { printf("cannot write %s\n", path); exit(2); }
	fseek(f, 0, SEEK_END);
	zeros(f, 0x1000 - (0x28 + 0x80));			/* on to the image at 0x1000 */
	fwrite("PSISOIMG00", 1, 10, f);
	zeros(f, 0x4000 - 10 + 32);				/* the block table: entry 0 is empty, entry 1 follows */
	fwrite(entry, 1, sizeof entry, f);
	zeros(f, 0x100000 - 0x4000 - 64);			/* the blocks start at 0x100000 */
	fwrite(blk, 1, sizeof blk, f);
	fclose(f);
}

/* A CISO (.cbn/.cbin): one 2352-byte sector per block, all stored; mark 1 leaves the index without its last entry,
 * mark 2 makes block 16 a deflate block (garbage: it cannot inflate, so the image is unreadable); mark 3 a deflate
 * block that inflates to 300 bytes only (with zlib, -DDS_ZLIB: a stream end before the block is full, also unreadable). */
static void write_ciso(const char *path, unsigned char (*sec)[2048], int count, int mark)
{
	FILE *f = fopen(path, "wb");
	unsigned char h[24], e[4], frame[2352];
	int i;
	if (!f) { printf("cannot write %s\n", path); exit(2); }
	memset(h, 0, sizeof h);
	memcpy(h, "CISO", 4);
	put_le32(h + 4, 24);
	put_le32(h + 8, (unsigned)count * 2352);
	put_le32(h + 16, 2352);
	h[20] = 1;
	fwrite(h, 1, sizeof h, f);
	for (i = 0; i <= count; i++) {
		if (i == count && mark == 1)
			break;
		put_le32(e, (24 + 4 * (count + (mark == 1 ? 0 : 1)) + 2352 * i) | ((mark == 2 || mark == 3) && i == 16 ? 0 : 0x80000000u));
		fwrite(e, 1, 4, f);
	}
	for (i = 0; i < count; i++) {
		memset(frame, 0xAA, sizeof frame);
		memset(frame, 0, 12);
		memcpy(frame + 24, sec[i], 2048);
		if (mark == 2 && i == 16)
			memset(frame, 0x5A, sizeof frame);
		if (mark == 3 && i == 16) {		/* a valid raw-deflate stream, one stored block of the frame's first 300 bytes (the PVD is in
						 * them): it ends in a stream end, short; the rest of the block would be uninitialized */
			static const unsigned char s[] = { 0x01, 0x2C, 0x01, 0xD3, 0xFE };
			unsigned char real[2352];
			memcpy(real, frame, sizeof real);
			memset(frame, 0x5A, sizeof frame);
			memcpy(frame, s, sizeof s);
			memcpy(frame + sizeof s, real, 300);
		}
		fwrite(frame, 1, sizeof frame, f);
	}
	fclose(f);
}

/* tests/disc_name_samples.tsv (shared with the PC port's test): path TAB serial, the serial empty for none */
static void names(const char *tsv)
{
	FILE *f = tsv ? fopen(tsv, "rb") : NULL;
	char line[1024], o[DS_SERIAL_MAX];
	int rows = 0;
	if (!f) {
		check(0, "cannot read the name samples", tsv);
		return;
	}
	while (fgets(line, sizeof line, f)) {
		char *tab, *want;
		line[strcspn(line, "\r\n")] = 0;
		if (!line[0] || line[0] == '#')
			continue;
		tab = strchr(line, '\t');		/* no TAB: the path carries no serial */
		if (tab)
			*tab++ = 0;
		want = tab ? tab : "";
		o[0] = 0;
		check(ds_name_serial(line, o) == (want[0] != 0) && (!want[0] || !strcmp(o, want)), line, o);
		rows++;
	}
	fclose(f);
	check(rows >= 10, "name sample rows", NULL);
}

/* the browser's view of a BOOT line: the standard serial, or nothing (cd_boot_test.c has the full cases) */
static int boot_serial(const char *text, unsigned n, char *out)
{
	cd_boot b;
	if (!cd_boot_parse(text, n, &b) || !b.standard)
		return 0;
	strcpy(out, b.serial);
	return 1;
}

static void boot(void)
{
	char o[DS_SERIAL_MAX];
	const char *a = "BOOT = cdrom:\\SLUS_008.92;1\r\nTCB = 4\r\n";
	const char *b = "BOOT=cdrom:SCES_123.45;1\nTCB=4";
	const char *c = "BOOT = cdrom:\\EXE\\SLES_001.23;1\r\n";
	const char *d = "BOOT = cdrom:\\PSX.EXE;1\r\n";
	check(boot_serial(a, (unsigned)strlen(a), o) && !strcmp(o, "SLUS00892"), "boot backslash", o);
	check(boot_serial(b, (unsigned)strlen(b), o) && !strcmp(o, "SCES12345"), "boot no backslash", o);
	check(boot_serial(c, (unsigned)strlen(c), o) && !strcmp(o, "SLES00123"), "boot in a subfolder", o);
	check(!boot_serial(d, (unsigned)strlen(d), o), "boot PSX.EXE", o);
	check(!boot_serial("TCB = 4", 7, o), "no boot line", o);
}

/* the volume in memory: one 2048-byte sector per lba, the data at offset 0 of the frame */
static int mem_frame(void *ctx, unsigned long lba, unsigned char *frame)
{
	if (lba >= 40)
		return 0;
	memcpy(frame, (unsigned char (*)[2048])ctx + lba, 2048);
	return 2048;
}

/* directory bytes from..to as records of no name (filler that a walk steps over); to is a sector offset */
static void fill_dir(unsigned char *dir, unsigned from, unsigned to)
{
	while (from < to) {
		const unsigned n = to - from < 31 ? to - from : 31;
		memset(dir + from, 0, n);
		dir[from] = (unsigned char)n;
		from += n;
	}
}

/* ---- tests/disc_path_cases.tsv (shared with the PC port's test): the path rules of cue sheets and playlists ---- */

/* C escapes (\r \n \t \0 \\ \xNN) -> bytes in place; returns the length */
static size_t unescape(char *s)
{
	char *w = s, *r = s;
	size_t n;
	while (*r) {
		if (*r == '\\' && r[1] == 'x' && r[2] && r[3]) {
			char h[3] = { r[2], r[3], 0 };
			*w++ = (char)strtol(h, NULL, 16);
			r += 4;
		} else if (*r == '\\' && r[1]) {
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

static void path_cases(const char *tsv)
{
	FILE *f = tsv ? fopen(tsv, "rb") : NULL;
	char line[2048];
	int rows[3] = { 0, 0, 0 };
	if (!f) {
		check(0, "cannot read the path cases", tsv);
		return;
	}
	while (fgets(line, sizeof line, f)) {
		char *col[3] = { NULL, NULL, NULL }, *p = line, *kind;
		int i;
		line[strcspn(line, "\r\n")] = 0;
		if (!line[0] || line[0] == '#')
			continue;
		kind = p;
		for (i = 0; i < 3; i++) {			/* three TAB-separated columns after the kind */
			char *t = strchr(p, '\t');
			if (!t)
				break;
			*t = 0;
			col[i] = p = t + 1;
		}
		if (!col[0] || !col[1])
			continue;
		if (!strcmp(kind, "cuename")) {		/* col[0] line, col[1] name */
			char name[CD_CUE_LINE];
			size_t n = unescape(col[0]);
			(void)n;
			unescape(col[1]);
			rows[0]++;
			name[0] = 0;
			check(cd_cue_file_name(col[0], name, sizeof name) == (strcmp(col[1], "-") != 0) &&
			      (!strcmp(col[1], "-") || !strcmp(name, col[1])), col[0], name);
		} else if (!strcmp(kind, "cuepaths") && col[2]) {	/* col[0] cue path, col[1] name, col[2] places */
			char c[2][1024], joined[2200] = "";
			int n, k;
			unescape(col[0]);
			unescape(col[1]);
			unescape(col[2]);
			rows[1]++;
			n = cd_cue_paths(col[0], col[1], c, sizeof c[0]);
			for (k = 0; k < n; k++) {
				if (k)
					strcat(joined, "|");
				strcat(joined, c[k]);
			}
			check(!strcmp(n ? joined : "-", col[2]), col[1], joined);
		} else if (!strcmp(kind, "m3u") && col[2]) {		/* col[0] playlist path, col[1] text, col[2] first entry */
			char out[1][M3U_PATH];
			size_t n;
			int cnt;
			unescape(col[0]);
			n = unescape(col[1]);
			unescape(col[2]);
			rows[2]++;
			out[0][0] = 0;
			cnt = m3u_parse(col[1], (unsigned)n, col[0], out, 1);
			check(strcmp(col[2], "-") ? cnt >= 1 && !strcmp(out[0], col[2]) : cnt == 0, col[1], cnt ? out[0] : "(no entry)");
		}
	}
	fclose(f);
	check(rows[0] >= 10 && rows[1] >= 8 && rows[2] >= 12, "path case rows", NULL);
}

/* ---- card_set.c: one memory card for the discs of a game, from real images found by next_disc.c ---- */

static const char *const *set_files;   /* the "folder": "name.iso", or "disc folder/name.iso" */

static int set_list(void *ud, const char *dir, nd_visit_fn visit, void *ctx)
{
	const char *root = ud, *in = !strcmp(dir, root) ? "" : dir + strlen(root) + 1;
	int i;
	for (i = 0; set_files[i]; i += 2) {
		const char *slash = strchr(set_files[i], '/');
		if (!*in && !slash)
			visit(ctx, set_files[i], 0);
		else if (!*in) {
			char sub[ND_NAME];
			snprintf(sub, sizeof sub, "%.*s", (int)(slash - set_files[i]), set_files[i]);
			visit(ctx, sub, 1);
		} else if (slash && !strncmp(set_files[i], in, strlen(in)) && set_files[i][strlen(in)] == '/')
			visit(ctx, slash + 1, 0);
	}
	return 0;
}

/* The set of the files (name, serial; ...) with the disc of serial id in the drive: "card's serial, the others". */
static void want_set(const char *root, const char *const *files, const char *id, const char *want_serials, int several, const char *what)
{
	static unsigned char sec[32][2048];
	char path[600], cnf[64], cur[600] = "", got[200] = "", msg[300];
	nd_disc found[CARD_SET_DISCS];
	card_set_disc discs[CARD_SET_DISCS];
	card_set set;
	const char *why;
	int i, n;
	set_files = files;
	for (i = 0; files[i]; i += 2) {
		snprintf(path, sizeof path, "%s/%s", root, files[i]);
		snprintf(cnf, sizeof cnf, "BOOT = cdrom:\\%.4s_%.3s.%.2s;1\r\n", files[i + 1], files[i + 1] + 4, files[i + 1] + 7);
		make_volume(sec, 32, cnf);
		if (strchr(files[i], '/')) {
			*strrchr(path, '/') = 0;
			make_dir(path);
			snprintf(path, sizeof path, "%s/%s", root, files[i]);
		}
		if (files[i + 1][0] == '-')
			write_text(path, "a damaged image");
		else
			write_image(path, sec, 32, 2048, 0);
		if (!strcmp(files[i + 1], id))
			snprintf(cur, sizeof cur, "%s", path);
	}
	n = nd_find(cur, set_list, (void *)root, found, CARD_SET_DISCS);
	for (i = 0; i < n; i++) {
		discs[i].path = found[i].path;
		discs[i].pbpDisc = -1;
		discs[i].current = found[i].current;
	}
	why = card_set_find(&set, discs, n, id);
	for (i = 0; i < set.n; i++)
		snprintf(got + strlen(got), sizeof got - strlen(got), "%s%s", i ? " " : "", set.serial[i]);
	snprintf(msg, sizeof msg, "card set: %s: %s (%s)", what, want_serials, why ? why : "ok");
	check(!strcmp(got, want_serials) && !why == (set.n > 0), msg, got);
	check(set.several == several, "card set: is the disc one of several", msg);
	for (i = 0; files[i]; i += 2) {
		snprintf(path, sizeof path, "%s/%s", root, files[i]);
		remove(path);
	}
}

static void card_sets(const char *dir)
{
	static const char *const flat[] = { "Gex (USA) (Disc 1).iso", "SLUS00001", "Gex (USA) (Disc 2).iso", "SLUS00077", "Gex (USA) (Disc 3).iso", "SLUS00078",
	                                    "Gex 2 (USA) (Disc 1).iso", "SLUS00500", NULL };
	static const char *const folders[] = { "Gex [U] [Disc 1] [SLUS-00001]/Gex [U] [Disc 1] [SLUS-00001].iso", "SLUS00001",
	                                       "Gex [U] [Disc 2] [SLUS-00077]/Gex [U] [Disc 2] [SLUS-00077].iso", "SLUS00077", NULL };
	static const char *const modes[] = { "GT (USA) (Disc 1) (Arcade Mode).iso", "SCUS94455", "GT (USA) (Disc 2) (Simulation) (Rev 1).iso", "SCUS94488", NULL };
	static const char *const no_first[] = { "Gex (USA) (Disc 2).iso", "SLUS00077", "Gex (USA) (Disc 3).iso", "SLUS00078", NULL };
	static const char *const damaged[] = { "Gex (USA) (Disc 1).iso", "-", "Gex (USA) (Disc 2).iso", "SLUS00077", NULL };
	static const char *const releases[] = { "FF (Europe) (Disc 1).iso", "SCES00867", "FF (France) (Disc 1).iso", "SCES00868",
	                                        "FF (Europe) (Disc 2).iso", "SCES10867", "FF (France) (Disc 2).iso", "SCES10868", "FF (USA) (Disc 3).iso", "SCUS94165", NULL };
	static const char *const mixed[] = { "FF (USA) (Disc 1).iso", "SCUS94163", "FF (Europe) (Disc 2).iso", "SCES10867", NULL };
	static const char *const tag_last[] = { "FF (Disc 1) (USA).iso", "SCUS94163", "FF (Disc 2) (Europe).iso", "SCES10867", NULL };
	static const char *const lang_last[] = { "FF (Disc 1) (France).iso", "SCES00868", "FF (Disc 2) (Germany).iso", "SCES10869", NULL };
	static const char *const demos[] = { "Magazine Demo Disc 1.iso", "SCUS94001", "Magazine Demo Disc 2.iso", "SCUS94002", NULL };
	static const char *const bare[] = { "(Disc 1).iso", "SLUS00892", "[SLUS-00908] (Disc 2).iso", "SLUS00908", NULL };
	static const char *const japan[] = { "Gex (Disc 1).iso", "SLUS00001", "Gex (Disc 2).iso", "SLPS00077", NULL };
	static const char *const one_id[] = { "Gex (USA) (Disc 1).iso", "SLUS00001", "Gex (USA) (Disc 2).iso", "SLUS00001", NULL };
	char root[500], p[600];
	unsigned char head[0x204];
	static unsigned char sec[32][2048];
	card_set set;
	card_set_disc pbp[2];
	char out[DS_SERIAL_MAX];
	const char *why;
	FILE *f, *g;
	long at, size;
	int c;

	snprintf(root, sizeof root, "%s/Gex", dir);
	make_dir(root);
	want_set(root, flat, "SLUS00001", "SLUS00001 SLUS00077 SLUS00078", 1, "disc 1 of a flat folder");
	want_set(root, flat, "SLUS00077", "SLUS00001 SLUS00077 SLUS00078", 1, "disc 2");
	want_set(root, flat, "SLUS00078", "SLUS00001 SLUS00077 SLUS00078", 1, "the last disc");
	want_set(root, flat, "SLUS00500", "SLUS00500", 0, "the sequel beside it is another game");
	want_set(root, folders, "SLUS00077", "SLUS00001 SLUS00077", 1, "a folder per disc");
	want_set(root, no_first, "SLUS00078", "", 1, "no disc 1");
	want_set(root, damaged, "SLUS00077", "", 1, "disc 1 cannot be read");
	want_set(root, demos, "SCUS94002", "", 0, "a number that is not in brackets");
	want_set(root, one_id, "SLUS00001", "SLUS00001", 1, "one serial on both discs");
	want_set(root, bare, "SLUS00908", "", 0, "names of tags only: no telling which game");
	want_set(root, japan, "SLPS00077", "", 1, "one name, the USA's disc 1 and Japan's disc 2");
	want_set(root, japan, "SLUS00001", "SLUS00001", 1, "the same, from disc 1");
	snprintf(root, sizeof root, "%s/GT", dir);
	make_dir(root);
	want_set(root, modes, "SCUS94488", "SCUS94455 SCUS94488", 1, "each disc's own mode after the number");
	snprintf(root, sizeof root, "%s/FF", dir);
	make_dir(root);
	want_set(root, releases, "SCES10868", "SCES00868 SCES10868", 1, "France among Europe and the USA");
	want_set(root, releases, "SCES10867", "SCES00867 SCES10867", 1, "Europe among France and the USA");
	want_set(root, mixed, "SCES10867", "", 1, "Europe's disc 2 beside the USA's disc 1");
	want_set(root, tag_last, "SCES10867", "", 1, "the same, the region after the number");
	want_set(root, lang_last, "SCES10869", "", 1, "two languages, the tag after the number");
	check(!card_set_possible("sd:/isos/Crash (USA).cue") && !card_set_possible("Magazine Demo Disc 5.cue") &&
	      card_set_possible("sd:/isos/Gex (USA) [Disc2of3].cue"), "card set: one disc ends at its name", NULL);

	/* two discs in one PBP: a table of images at 0x200 */
	for (c = 0; c < 2; c++) {
		make_volume(sec, 32, c ? "BOOT = cdrom:\\SLUS_000.77;1\r\n" : "BOOT = cdrom:\\SLUS_000.01;1\r\n");
		snprintf(p, sizeof p, "%s/one%d.pbp", dir, c);
		write_pbp_image(p, "SLUS00001", sec);
	}
	snprintf(p, sizeof p, "%s/one0.pbp", dir);
	f = fopen(p, "rb");
	fseek(f, 0, SEEK_END);
	size = ftell(f) - 0x1000;
	fclose(f);
	snprintf(p, sizeof p, "%s/both.pbp", dir);
	write_pbp(p, "SLUS00001");
	g = fopen(p, "r+b");
	fseek(g, 0, SEEK_END);
	zeros(g, 0x1000 - (0x28 + 0x80));
	memset(head, 0, sizeof head);
	memcpy(head, "PSTITLEIMG", 10);
	put_le32(head + 0x200, 0x8000);
	fwrite(head, 1, sizeof head, g);
	at = 0x8000 + size;
	put_le32(head, (unsigned)at);
	fwrite(head, 1, 4, g);
	zeros(g, 0x8000 - 0x208);
	for (c = 0; c < 2; c++) {
		static unsigned char buf[65536];
		size_t k;
		snprintf(root, sizeof root, "%s/one%d.pbp", dir, c);
		f = fopen(root, "rb");
		fseek(f, 0x1000, SEEK_SET);
		while ((k = fread(buf, 1, sizeof buf, f)) > 0)
			fwrite(buf, 1, k, g);
		fclose(f);
	}
	fclose(g);
	check(ds_read_serial_disc(p, 0, out) && !strcmp(out, "SLUS00001"), "pbp: disc 1 of 2", out);
	check(ds_read_serial_disc(p, 1, out) && !strcmp(out, "SLUS00077"), "pbp: disc 2 of 2", out);
	check(!ds_read_serial_disc(p, 2, out), "pbp: no disc 3 (never the SFO's serial)", out);
	pbp[0].path = pbp[1].path = p;
	pbp[0].pbpDisc = 0; pbp[1].pbpDisc = 1;
	pbp[0].current = 0; pbp[1].current = 1;
	why = card_set_find(&set, pbp, 2, "SLUS00077");
	check(!why && set.n == 2 && !strcmp(set.serial[0], "SLUS00001"), "card set: disc 2 inside a PBP", set.serial[0]);

	{	/* a playlist's discs, each in a folder of any name (disc_change.cpp lists them in the playlist's order) */
		static char entry[2][M3U_PATH];
		struct m3u_report rep;
		for (c = 0; c < 2; c++) {
			snprintf(root, sizeof root, "%s/list%d", dir, c);
			make_dir(root);
			snprintf(p, sizeof p, "%s/Gex (USA) (Disc %d).iso", root, c + 1);
			make_volume(sec, 32, c ? "BOOT = cdrom:\\SLUS_000.77;1\r\n" : "BOOT = cdrom:\\SLUS_000.01;1\r\n");
			write_image(p, sec, 32, 2048, 0);
		}
		snprintf(p, sizeof p, "%s/Gex.m3u", dir);
		write_text(p, "list1/Gex (USA) (Disc 2).iso\nlist0/Gex (USA) (Disc 1).iso\n");
		check(m3u_load(p, entry, 2, &rep) == 2, "card set: the playlist", entry[0]);
		for (c = 0; c < 2; c++) {
			pbp[c].path = entry[c];
			pbp[c].pbpDisc = -1;
			pbp[c].current = !c;
		}
		why = card_set_find(&set, pbp, 2, "SLUS00077");
		check(!why && set.n == 2 && !strcmp(set.serial[0], "SLUS00001"), "card set: disc 2 first in a playlist", why ? why : set.serial[0]);
	}
}

int main(int argc, char **argv)
{
	static unsigned char sec[32][2048];
	char p[600], q[600];
	const char *dir = argc > 1 ? argv[1] : ".";
	static const struct { unsigned stride, off; const char *ext; } L[] = {
		{ 2048, 0, "iso" }, { 2352, 24, "bin" }, { 2352, 16, "bin" }, { 2448, 24, "img" }, { 2336, 8, "mdf" },
	};
	unsigned i;

	names(argc > 2 ? argv[2] : "tests/disc_name_samples.tsv");
	path_cases(argc > 3 ? argv[3] : "tests/disc_path_cases.tsv");
	boot();

	make_volume(sec, 32, "BOOT = cdrom:\\SCUS_944.23;1\r\nTCB = 4\r\n");
	for (i = 0; i < sizeof L / sizeof *L; i++) {
		char what[64];
		snprintf(p, sizeof p, "%s/v%u.%s", dir, i, L[i].ext);
		write_image(p, sec, 32, L[i].stride, L[i].off);
		snprintf(what, sizeof what, "layout %u/%u", L[i].stride, L[i].off);
		want(p, "SCUS94423", what);
	}
	/* a cue, its file in the same folder (a quoted name with spaces, upper-case keywords, CRLF) */
	snprintf(p, sizeof p, "%s/Game One.bin", dir);
	write_image(p, sec, 32, 2352, 24);
	snprintf(q, sizeof q, "%s/Game One.cue", dir);
	write_text(q, "FILE \"Game One.bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\nFILE \"Other.bin\" BINARY\r\n");
	want(q, "SCUS94423", "cue");
	snprintf(q, sizeof q, "%s/Game One.CUE", dir);
	write_text(q, "  file \"Game One.bin\" binary\n");
	want(q, "SCUS94423", "cue, lower case");
	/* the loader's cue forms (cdimg_util.c): no quotes, a tab after FILE, a folder in the name */
	snprintf(q, sizeof q, "%s/Game One.cue", dir);
	write_text(q, "FILE Game One.bin BINARY\r\n  TRACK 01 MODE2/2352\r\n");
	want(q, "SCUS94423", "cue, unquoted name with spaces");
	write_text(q, "FILE\t\"Game One.bin\"\tBINARY\n");
	want(q, "SCUS94423", "cue, tab after FILE");
	{
		char sub[600];
		snprintf(sub, sizeof sub, "%s/sub", dir);
		MKDIR(sub);
		snprintf(p, sizeof p, "%s/sub/Game Two.bin", dir);
		write_image(p, sec, 32, 2352, 24);
		write_text(q, "FILE \"sub\\Game Two.bin\" BINARY\n");
		want(q, "SCUS94423", "cue, a folder in the name");
	}
	write_text(q, "FILE \"C:\\Rips\\Game One.bin\" BINARY\n");
	want(q, "SCUS94423", "cue, a dumper's absolute path: the base name beside the cue");
	snprintf(q, sizeof q, "%s/Game One.toc", dir);
	write_text(q, "CD_ROM_XA\nTRACK MODE2_RAW\nDATAFILE \"Game One.bin\" 0\n");
	want(q, "SCUS94423", "toc");
	snprintf(q, sizeof q, "%s/Game One.m3u", dir);
	write_text(q, "# playlist\n\nGame One.cue\n");
	snprintf(q, sizeof q, "%s/Game One.cue", dir);
	write_text(q, "FILE \"Game One.bin\" BINARY\n");
	snprintf(q, sizeof q, "%s/Game One.m3u", dir);
	want(q, "SCUS94423", "m3u");
	write_text(q, "\xEF\xBB\xBF#EXTM3U\r\n  Game One.cue \t\r\n");
	want(q, "SCUS94423", "m3u: UTF-8 byte order mark, CRLF, spaces and a tab around the entry");
	write_text(q, "#EXTM3U\rGame One.cue\r");
	want(q, "SCUS94423", "m3u: CR line ends");
	write_text(q, "# playlist\n\nGame One.cue\n");
	{
		/* a playlist whose first disc comes after more than 512 bytes of comments (the old reader read 512) */
		static char big[4096];
		unsigned n = 0, k;
		for (k = 0; k < 40; k++)
			n += (unsigned)snprintf(big + n, sizeof big - n, "# padding line %02u ------------------------\n", k);
		snprintf(big + n, sizeof big - n, "Game One.cue\n");
		write_text(q, big);
		want(q, "SCUS94423", "m3u, first disc after 1.5 KB of comments");
	}
	/* ccd -> .img, mds -> .mdf */
	snprintf(p, sizeof p, "%s/Twin.img", dir);
	write_image(p, sec, 32, 2352, 16);
	snprintf(q, sizeof q, "%s/Twin.ccd", dir);
	write_text(q, "[CloneCD]\nVersion=3\n");
	want(q, "SCUS94423", "ccd");
	snprintf(p, sizeof p, "%s/TwinBin.bin", dir);		/* a .ccd beside a .bin: cdriso reads that too */
	write_image(p, sec, 32, 2352, 16);
	snprintf(q, sizeof q, "%s/TwinBin.ccd", dir);
	write_text(q, "[CloneCD]\nVersion=3\n");
	want(q, "SCUS94423", "ccd beside a .bin");
	snprintf(p, sizeof p, "%s/Twin2.mdf", dir);
	write_image(p, sec, 32, 2352, 16);
	snprintf(q, sizeof q, "%s/Twin2.mds", dir);
	write_text(q, "MEDIA DESCRIPTOR");
	want(q, "SCUS94423", "mds");
	/* no SYSTEM.CNF, and a PS-X EXE boot */
	make_volume(sec, 32, "BOOT = cdrom:\\PSX.EXE;1\r\n");
	snprintf(p, sizeof p, "%s/exe.iso", dir);
	write_image(p, sec, 32, 2048, 0);
	want(p, NULL, "PSX.EXE disc");
	write_text(p, "not a disc at all");
	want(p, NULL, "not a disc");
	snprintf(p, sizeof p, "%s/missing.bin", dir);
	want(p, NULL, "no such file");
	snprintf(q, sizeof q, "%s/dangling.cue", dir);
	write_text(q, "FILE \"gone.bin\" BINARY\n");
	want(q, NULL, "cue without its file");
	/* PBP: PARAM.SFO's DISC_ID, with and without the dash */
	snprintf(p, sizeof p, "%s/a.pbp", dir);
	write_pbp(p, "SLUS00506");
	want(p, "SLUS00506", "pbp plain");
	write_pbp(p, "SCUS-94227");
	want(p, "SCUS94227", "pbp dash");
	write_pbp(p, "Frogger");
	want(p, NULL, "pbp title not a serial");
	/* PBP with the image: the disc's SYSTEM.CNF beats a PARAM.SFO that lies or is a stub */
	make_volume(sec, 32, "BOOT = cdrom:\\SCUS_942.44;1\r\nTCB = 4\r\n");
	write_pbp_image(p, "SLUS-94244", sec);
	want(p, "SCUS94244", "pbp: the disc beats the SFO");
	write_pbp_image(p, "SLUS00000", sec);
	want(p, "SCUS94244", "pbp: stub SFO");
	make_volume(sec, 32, "BOOT = cdrom:\\PADTEST.EXE;1\r\n");
	write_pbp_image(p, "SLUS00506", sec);
	want(p, NULL, "pbp: a readable homebrew image is no serial, not the SFO's");
	write_pbp_image(p, "SLUS00000", sec);
	want(p, NULL, "pbp: stub SFO, homebrew image");
	make_volume(sec, 32, "BOOT = cdrom:\\PSX.EXE;1\r\n");
	write_pbp_image(p, "SLUS00506", sec);
	want(p, NULL, "pbp: a PSX.EXE image is no serial, not the SFO's");
	write_pbp(p, "SLUS00506");
	want(p, "SLUS00506", "pbp: SFO when the image cannot be read");

	/* CISO */
	make_volume(sec, 32, "BOOT = cdrom:\\SCUS_942.44;1\r\n");
	snprintf(p, sizeof p, "%s/a.cbn", dir);
	write_ciso(p, sec, 32, 0);
	want(p, "SCUS94244", "cbn");
	snprintf(p, sizeof p, "%s/Crash [SLUS-94244].cbin", dir);
	write_ciso(p, sec, 32, 1);
	want(p, "SCUS94244", "cbin without the last index entry, lying name");
	{
		char o[DS_SERIAL_MAX];
		check(ds_game_serial(p, "", 1, o) == DS_SRC_DISC && !strcmp(o, "SCUS94244"), "cbin: the disc beats a lying name", o);
	}
	write_ciso(p, sec, 32, 2);
	want(p, NULL, "cbin with a block that cannot inflate");
	write_ciso(p, sec, 32, 3);
	want(p, NULL, "cbin with a deflate block that ends short (the tail would be uninitialized)");
	{
		char o[DS_SERIAL_MAX];
		check(ds_game_serial(p, "", 1, o) == DS_SRC_NAME && !strcmp(o, "SLUS94244"), "cbin unreadable: the name serves", o);
	}
	make_volume(sec, 32, "BOOT = cdrom:\\PADTEST.EXE;1\r\n");
	snprintf(p, sizeof p, "%s/Homebrew [SLUS-00892].cbn", dir);
	write_ciso(p, sec, 32, 0);
	{
		char o[DS_SERIAL_MAX];
		check(ds_game_serial(p, "", 1, o) == DS_SRC_NAME && !strcmp(o, "SLUS00892"), "cbn: a homebrew image falls back to the name's serial", o);
	}
	snprintf(p, sizeof p, "%s/cut.cbn", dir);
	write_text(p, "CISO");
	want(p, NULL, "cbn too short");

	/* ds_game_serial: the disc beats the name; the name only when the disc cannot be read */
	{
		char o[DS_SERIAL_MAX];
		int src;
		make_volume(sec, 32, "BOOT = cdrom:\\SCUS_942.44;1\r\n");
		snprintf(p, sizeof p, "%s/Crash Bandicoot 3 [SLUS-94244].bin", dir);
		write_image(p, sec, 32, 2352, 24);
		src = ds_game_serial(p, "", 1, o);
		check(src == DS_SRC_DISC && !strcmp(o, "SCUS94244"), "game serial: the disc beats a lying name", o);
		src = ds_game_serial(p, "", 0, o);
		check(src == DS_SRC_PENDING && !o[0], "game serial: no read yet is pending", o);
		src = ds_game_serial(p, "SCUS94244", 0, o);
		check(src == DS_SRC_KNOWN && !strcmp(o, "SCUS94244"), "game serial: the Recent serial needs no read", o);
		src = ds_game_serial(p, NULL, 1, o);
		check(src == DS_SRC_DISC, "game serial: NULL known", o);
		make_volume(sec, 32, "BOOT = cdrom:\\PADTEST.EXE;1\r\n");
		snprintf(p, sizeof p, "%s/Homebrew [SLUS-00892].bin", dir);
		write_image(p, sec, 32, 2048, 0);
		src = ds_game_serial(p, "", 1, o);
		check(src == DS_SRC_NAME && !strcmp(o, "SLUS00892"), "game serial: a readable disc without a standard serial falls back to the name's", o);
			snprintf(p, sizeof p, "%s/Homebrew plain.bin", dir);
			write_image(p, sec, 32, 2048, 0);
			src = ds_game_serial(p, "", 1, o);
			check(src == DS_SRC_NONE && !o[0], "game serial: homebrew without a serial in its name has none", o);
		snprintf(p, sizeof p, "%s/Gone [SLUS-00892].cue", dir);
		write_text(p, "FILE \"gone.bin\" BINARY\n");
		src = ds_game_serial(p, "", 1, o);
		check(src == DS_SRC_NAME && !strcmp(o, "SLUS00892"), "game serial: unreadable disc, the name is used", o);
		snprintf(p, sizeof p, "%s/Gone too.cue", dir);
		write_text(p, "FILE \"gone.bin\" BINARY\n");
		src = ds_game_serial(p, "", 1, o);
		check(src == DS_SRC_NONE && !o[0], "game serial: unreadable disc, no name serial", o);
		snprintf(p, sizeof p, "%s/Odd [SLUS-00892].xyz", dir);
		write_text(p, "x");
		src = ds_game_serial(p, "", 1, o);
		check(src == DS_SRC_NAME && !strcmp(o, "SLUS00892"), "game serial: a format not read here, the name is used", o);
	}

	/* ONE id: what the emulator stores (cd_game_id with the disc it has open) is what the explorer finds, for every
	 * mix of boot file and name, and a stored id of a homebrew shape is looked up again, not kept */
	{
		static const struct { const char *cnf, *file, *id; } M[] = {
			{ "BOOT = cdrom:\\SLUS_005.06;1\r\n", "Frogger.bin", "SLUS00506" },
			{ "BOOT = cdrom:\\SCUS_942.44;1\r\n", "Crash 3 [SLUS-94244].bin", "SCUS94244" },
			{ "BOOT = cdrom:PADTEST.EXE;1\r\n", "Pad [SLUS-00892].bin", "SLUS00892" },
			{ "BOOT = cdrom:\\MAIN.EXE;1\r\n", "Main [SCES-12345].bin", "SCES12345" },
		};
		unsigned i;
		for (i = 0; i < sizeof M / sizeof *M; i++) {
			char o[DS_SERIAL_MAX], id[CD_ID_MAX];
			cd_boot b;
			int rc;
			make_volume(sec, 32, M[i].cnf);
			snprintf(p, sizeof p, "%s/%s", dir, M[i].file);
			write_image(p, sec, 32, 2048, 0);
			if (!cd_boot_parse(M[i].cnf, strlen(M[i].cnf), &b))
				check(0, "one id: parse", M[i].cnf);
			cd_game_id(p, &b, id);
			rc = ds_game_serial(p, "", 1, o);
			check(rc != DS_SRC_NONE && !strcmp(o, id) && !strcmp(id, M[i].id), "one id: the emulator's id is the explorer's", o);
		}
		make_volume(sec, 32, "BOOT = cdrom:PADTEST.EXE;1\r\n");
		snprintf(p, sizeof p, "%s/Pad [SLUS-00892].bin", dir);
		write_image(p, sec, 32, 2048, 0);
		{
			char o[DS_SERIAL_MAX];
			int src = ds_game_serial(p, "PADTESTEX", 1, o);		/* written by a build that had no name rule */
			check(src == DS_SRC_NAME && !strcmp(o, "SLUS00892"), "one id: an old homebrew id in Recent is looked up again", o);
			src = ds_game_serial(p, "Homebrew", 0, o);
			check(src == DS_SRC_PENDING, "one id: a homebrew id in Recent waits for the rest, then reads", o);
			src = ds_game_serial(p, "SLUS00892", 0, o);
			check(src == DS_SRC_KNOWN && !strcmp(o, "SLUS00892"), "one id: a standard id in Recent is taken as it is", o);
		}
	}

	/* directory records that lie, and a root directory longer than the part that is read */
	{
		static unsigned char vol[40][2048];
		char o[DS_SERIAL_MAX] = "";
		const char *cnf = "BOOT = cdrom:\\SCUS_942.44;1\r\n";
		int rc;
		/* a record whose name runs past its own length: the name is cut, so it is not SYSTEM.CNF */
		make_volume(vol, 32, cnf);
		vol[20][34 + 34 + 40] = 40;				/* the SYSTEM.CNF record: length 40, its 12-byte name needs 45 */
		rc = ds_serial_from_frames(mem_frame, vol, o);
		check(rc == 0, "hostile record: a name longer than its record is not matched", o);
		/* the last record of the sector: its name would start at the sector's end (a read past the buffer) */
		make_volume(vol, 32, cnf);
		fill_dir(vol[20], 0, 2015);
		vol[20][2015] = 33; vol[20][2015 + 32] = 10;
		rc = ds_serial_from_frames(mem_frame, vol, o);
		check(rc == 0, "hostile record: a name at the sector's end", o);
		/* a record that claims to run past the sector */
		make_volume(vol, 32, cnf);
		fill_dir(vol[20], 0, 2000);
		vol[20][2000] = 200; vol[20][2000 + 32] = 12;
		memcpy(vol[20] + 2000 + 33, "SYSTEM.CNF;1", 12);
		put_le32(vol[20] + 2000 + 2, 22); put_le32(vol[20] + 2000 + 10, 30);
		rc = ds_serial_from_frames(mem_frame, vol, o);
		check(rc == 0, "hostile record: a record longer than the sector is not matched", o);
		/* a five-sector root at lba 30: SYSTEM.CNF in the fifth sector is beyond the four read (-1, not "no serial") */
		make_volume(vol, 40, cnf);
		put_le32(vol[16] + 156 + 2, 30);
		put_le32(vol[16] + 156 + 10, 5 * 2048);
		memcpy(vol[34], vol[20], 2048);
		fill_dir(vol[30], 0, 2048); fill_dir(vol[31], 0, 2048); fill_dir(vol[32], 0, 2048); fill_dir(vol[33], 0, 2048);
		rc = ds_serial_from_frames(mem_frame, vol, o);
		check(rc == -1, "root directory longer than the part read: unreadable", o);
		put_le32(vol[16] + 156 + 10, 4 * 2048);
		rc = ds_serial_from_frames(mem_frame, vol, o);
		check(rc == 0, "root directory of exactly the part read, no SYSTEM.CNF: no serial", o);
	}

	card_sets(dir);
	printf("disc_serial: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
