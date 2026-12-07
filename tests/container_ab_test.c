/* container_ab_test.c - the explorer's PBP and CBN/CISO readers (disc_serial.c) against the emulator's (cdriso.c),
 * on the same files, on the host.
 *
 *     python tests/cdriso_extract.py src/core/cdriso.c T/cdriso_containers.c
 *     python tests/container_ab_fixtures.py T [C:/wiistation-lib/games]
 *     cc -std=gnu11 -w -O2 -c -Ideps/libchdr/deps/zlib-1.3.1 deps/libchdr/deps/zlib-1.3.1/{inflate,inftrees,inffast,adler32,crc32,zutil}.c
 *     cc -std=gnu11 -O2 -D_CRT_SECURE_NO_WARNINGS -Isrc/features/disc -Ideps/libchdr/deps/zlib-1.3.1 -o container_ab_test \
 *         tests/container_ab_test.c T/cdriso_containers.c src/wii/fileBrowser/m3u.c \
 *         src/features/disc/cdimg_util.c src/features/disc/cd_formats.c src/features/disc/cd_boot.c *.o
 *     ./container_ab_test T/list.tsv          (tests/menu_engine/run.sh does all of this)
 *
 * The explorer reads a game's serial from the image itself (disc_serial.c: pbp_frame, ciso_frame, inflate_block);
 * the emulator boots the same image through cdriso.c (handlepbp, handlecbin, cdread_compressed). Two readers of
 * one container can drift apart. For every image in the list this test:
 *   - opens it with both: disc_serial.c's frame readers (this file includes disc_serial.c, so the static
 *     readers are the real code; only the 15 lines that set up their state from the header are repeated here)
 *     and cdriso.c's, copied line for line from cdriso.c by tests/cdriso_extract.py (cdriso.c itself needs libogc);
 *   - reads the serial through disc_serial's frames with every frame compared, byte for byte, with cdriso's:
 *     that is the PVD (sector 16), the root directory and the sector that holds SYSTEM.CNF;
 *   - reads the serial again from cdriso's frames alone, and through ds_read_serial (the explorer's entry point,
 *     which sets up its own state): all three must agree, and match the list's serial when it names one;
 *   - compares a sweep of other sectors: all of them in a small image, the first 64, every 97th and the last
 *     one in a big one.
 * Each list line: path TAB serial ('-' = only that the readers agree) [TAB why: a divergence on record, which must
 * still be there; the serials must still agree]. Exit status = the number of failed checks.
 * A missing list or a list without images is a failure; a library image that cannot be opened is a failure too
 * (the list names only files that exist). */
#define DS_ZLIB
#include "../src/wii/fileBrowser/disc_serial.c"

int cdriso_shim_open(const char *path);
int cdriso_shim_read(unsigned long lba, unsigned char *frame);
void cdriso_shim_close(void);

static int failures, checks;

static void check(int ok, const char *what, const char *path)
{
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL: %s: %s\n", path, what);
	}
}

/* disc_serial's side: the state pbp_image_serial / ciso_serial set up, as they set it up */
struct Ds { int kind; struct Pbp p; struct Ciso c; FILE *f; unsigned long sectors; };

static int ds_open(struct Ds *d, const char *path)
{
	unsigned char h[0x28];
	memset(d, 0, sizeof *d);
	if (!(d->f = fopen(path, "rb")) || fread(h, 1, sizeof h, d->f) != sizeof h)
		return -1;
	if (!memcmp(h, "\0PBP", 4))
	{
		unsigned char sig[16];
		d->kind = 1;
		d->p.f = d->f;
		d->p.img = le32(h + 0x24);
		d->p.block = -1;
		if (fseek(d->f, (long)d->p.img, SEEK_SET) || fread(sig, 1, 16, d->f) != 16)
			return -1;
		if (!memcmp(sig, "PSTITLEIMG", 10))
		{
			unsigned char tab[4];
			if (!fseek(d->f, (long)(d->p.img + 0x200), SEEK_SET) && fread(tab, 1, 4, d->f) == 4 && le32(tab))
				d->p.img += le32(tab);
			fseek(d->f, (long)d->p.img, SEEK_SET);
			if (fread(sig, 1, 16, d->f) != 16)
				sig[0] = 0;
		}
		if (memcmp(sig, "PSISOIMG00", 10) || !(d->p.buf = blk_alloc(&d->p.in)))
			return -1;
		{	/* how many sectors: the blocks with a size in the index, 16 each (the last one may be part padding) */
			unsigned char e[8];
			unsigned long b = 0;
			while (!fseek(d->f, (long)(d->p.img + 0x4000 + 32u * b), SEEK_SET) && fread(e, 1, 8, d->f) == 8 && le32(e + 4) &&
			       b < (0x100000 - 0x4000) / 32)
				b++;
			d->sectors = b * 16;
		}
		return 1;
	}
	if (!memcmp(h, "CISO", 4) && le32(h + 16) && le32(h + 16) % 2352 == 0 && le32(h + 16) <= BLK_OUT && h[21] < 16)
	{
		const unsigned long long total = (unsigned long long)le32(h + 8) | (unsigned long long)le32(h + 12) << 32;
		d->kind = 2;
		d->c.f = d->f;
		d->c.head = le32(h + 4) ? le32(h + 4) : 24;
		d->c.bsize = le32(h + 16);
		d->c.align = h[21];
		d->c.blocks = (unsigned)(total / d->c.bsize);
		d->c.block = -1;
		d->sectors = (unsigned long)(total / 2352);
		return (d->c.buf = blk_alloc(&d->c.in)) ? 2 : -1;
	}
	return -1;
}

static void ds_close(struct Ds *d)
{
	if (d->p.buf)
		DS_FREE(d->p.buf);
	if (d->c.buf)
		DS_FREE(d->c.buf);
	if (d->f)
		fclose(d->f);
	memset(d, 0, sizeof *d);
}

static int ds_frame(struct Ds *d, unsigned long lba, unsigned char *frame)
{
	return d->kind == 1 ? pbp_frame(&d->p, lba, frame) : ciso_frame(&d->c, lba, frame);
}

/* ---- the comparison ---- */

struct Tap { struct Ds *d; const char *path; unsigned compared, differ, failed; unsigned long first_bad; };

static void note_bad(struct Tap *t, unsigned long lba)
{
	if (t->differ + t->failed == 0)
		t->first_bad = lba;
}

/* one sector from both readers: 1 the same 2352 bytes, 0 not */
static int same_sector(struct Tap *t, unsigned long lba, unsigned char *a)
{
	unsigned char b[2352];
	const int na = ds_frame(t->d, lba, a), nb = cdriso_shim_read(lba, b);
	t->compared++;
	if (na != 2352 || nb != 2352)
	{
		if (t->failed < 4)
			printf("  %s: sector %lu: disc_serial read %d bytes, cdriso %d\n", t->path, lba, na, nb);
		note_bad(t, lba);
		t->failed++;
		return 0;
	}
	if (memcmp(a, b, 2352))
	{
		unsigned i = 0;
		while (a[i] == b[i])
			i++;
		if (t->differ < 4)
			printf("  %s: sector %lu differs from byte %u (disc_serial %02x, cdriso %02x)\n", t->path, lba, i, a[i], b[i]);
		note_bad(t, lba);
		t->differ++;
		return 0;
	}
	return 1;
}

/* the serial reader's frames, each one compared */
static int tap_frame(void *ctx, unsigned long lba, unsigned char *frame)
{
	struct Tap *t = (struct Tap *)ctx;
	return same_sector(t, lba, frame) ? 2352 : 0;
}

static int cdriso_frame(void *ctx, unsigned long lba, unsigned char *frame)
{
	(void)ctx;
	return cdriso_shim_read(lba, frame);
}

static void one_image(const char *path, const char *want, const char *known)
{
	struct Ds d;
	struct Tap t;
	char s_tap[DS_SERIAL_MAX] = "", s_cd[DS_SERIAL_MAX] = "", s_ds[DS_SERIAL_MAX] = "";
	int kind_ds, kind_cd, r_tap, r_cd, r_ds;
	unsigned long lba, step, path_sectors;
	unsigned char fr[2352];
	const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;

	kind_ds = ds_open(&d, path);
	kind_cd = cdriso_shim_open(path);
	check(kind_ds > 0, "disc_serial cannot open it", name);
	check(kind_cd > 0, "cdriso cannot open it", name);
	check(kind_ds == kind_cd, "the readers see different formats", name);
	if (kind_ds <= 0 || kind_cd <= 0 || kind_ds != kind_cd)
	{
		ds_close(&d);
		cdriso_shim_close();
		return;
	}

	memset(&t, 0, sizeof t);
	t.d = &d;
	t.path = name;
	r_tap = ds_serial_from_frames(tap_frame, &t, s_tap);
	path_sectors = t.compared;
	check(path_sectors >= 3, "the serial read compared fewer than 3 sectors (PVD, root, SYSTEM.CNF)", name);
	r_cd = ds_serial_from_frames(cdriso_frame, NULL, s_cd);
	r_ds = ds_read_serial(path, s_ds);
	check(r_tap == 1 && t.differ == 0 && t.failed == 0, "no serial through the compared frames", name);
	check(r_cd == r_tap && !strcmp(s_cd, s_tap), "cdriso's frames give another serial", name);
	check(r_ds == r_tap && !strcmp(s_ds, s_tap), "ds_read_serial gives another serial than its own frames", name);
	if (strcmp(want, "-"))
		check(!strcmp(s_tap, want), "not the serial the list names", name);

	/* the sweep */
	step = d.sectors <= 4096 ? 1 : 97;
	for (lba = 0; lba < d.sectors; lba += (lba < 64 ? 1 : step))
		same_sector(&t, lba, fr);
	if (d.sectors)
		same_sector(&t, d.sectors - 1, fr);
	if (known)		/* a divergence on record: it must still be there (when it is gone, take the mark out of the list) */
		check(t.differ || t.failed, "the known divergence is gone: remove its mark from container_ab_fixtures.py", name);
	else
		check(t.differ == 0 && t.failed == 0, "the readers return different sectors", name);
	printf("%s %s: serial %s (disc_serial %d, cdriso %d, ds_read_serial %d), %u sectors compared (%lu on the serial's path)%s",
	       t.differ || t.failed ? (known ? "KNOWN DIFF" : "DIFF") : "same", name, s_tap[0] ? s_tap : "-", r_tap, r_cd, r_ds,
	       t.compared, path_sectors, t.differ || t.failed ? "" : "\n");
	if (t.differ || t.failed)
		printf(", %u differ, %u failed to read, first at sector %lu%s%s\n", t.differ, t.failed, t.first_bad,
		       known ? ": " : "", known ? known : "");
	ds_close(&d);
	cdriso_shim_close();
}

int main(int argc, char **argv)
{
	FILE *l;
	char line[1024], *known;
	int images = 0;
	if (argc != 2 || !(l = fopen(argv[1], "r")))
	{
		printf("FAIL: usage: container_ab_test LIST.tsv (path TAB serial per line)\n");
		return 1;
	}
	while (fgets(line, sizeof line, l))
	{
		char *tab = strchr(line, '\t'), *end;
		if (!tab)
			continue;
		*tab++ = 0;
		end = tab + strcspn(tab, "\r\n");
		*end = 0;
		known = strchr(tab, '\t');
		if (known)
			*known++ = 0;
		one_image(line, tab, known);
		images++;
	}
	fclose(l);
	check(images > 0, "no images in the list", argv[1]);
	printf("container_ab: %d images, %d checks, %d failed\n", images, checks, failures);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
