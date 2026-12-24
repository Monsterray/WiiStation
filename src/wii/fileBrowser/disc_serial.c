/* See disc_serial.h. */
#include "disc_serial.h"
#include "m3u.h"
#include "../../features/disc/cdimg_util.h"
#include "../../features/disc/cd_boot.h"
#include "../../features/disc/cd_formats.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32) && !defined(__MINGW32__)
#define strcasecmp  _stricmp
#define strncasecmp _strnicmp
#else
#include <strings.h>
#endif

#if defined(HW_RVL)
#ifndef DS_ZLIB
#define DS_ZLIB
#endif
#include <stdbool.h>
#include <stdint.h>
#include "../mem2_manager.h"
#define DS_ALLOC(n) _mem2_malloc((uint32_t)(n))
#define DS_FREE(p)  _mem2_free(p)
#else
#define DS_ALLOC(n) malloc(n)
#define DS_FREE(p)  free(p)
#endif

static unsigned le32(const unsigned char *b)
{
	return (unsigned)b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24;
}

/* ---- from the names ---- */

int ds_name_serial(const char *path, char out[DS_SERIAL_MAX])
{
	return cd_name_serial(path, out);		/* the rule is in cd_boot.c, with the rest of the id */
}

/* ---- the BOOT line ----
 * One reader and one rule for the whole program: cd_boot.c (the emulator's CdromReadId uses it too). The browser
 * wants a PlayStation serial, so a homebrew or odd boot name (standard 0) is no serial here. */

static int boot_serial(const char *text, unsigned n, char out[DS_SERIAL_MAX])
{
	cd_boot b;
	if (!cd_boot_parse(text, n, &b) || !b.standard)
		return 0;
	memcpy(out, b.serial, 10);
	return 1;
}

/* ---- the volume ---- */

static const unsigned OFFS[] = { 0, 16, 24, 8 };		/* where the 2048 data bytes sit in a frame */

int ds_serial_from_frames(ds_frame_fn rd, void *ctx, char out[DS_SERIAL_MAX])
{
	unsigned char frame[DS_FRAME], pvd[2048], dir[2048];
	unsigned off = 0, i, rootLba, rootSize, pos, sector;
	int n, capped = 0;
	if (!rd || !out)
		return -1;
	n = rd(ctx, 16, frame);
	if (n < 2048)
		return -1;
	for (i = 0; i < sizeof OFFS / sizeof *OFFS; i++)
	{
		off = OFFS[i];
		if ((int)(off + 2048) <= n && frame[off] == 1 && !memcmp(frame + off + 1, "CD001", 5))
			break;
	}
	if (i == sizeof OFFS / sizeof *OFFS)
		return -1;
	memcpy(pvd, frame + off, 2048);
	rootLba = le32(pvd + 156 + 2);
	rootSize = le32(pvd + 156 + 10);
	if (rootSize > 4 * 2048)
	{
		rootSize = 4 * 2048;
		capped = 1;
	}
	for (sector = 0; sector * 2048 < rootSize; sector++)
	{
		if (rd(ctx, rootLba + sector, frame) < (int)(off + 2048))
			return -1;
		memcpy(dir, frame + off, 2048);
		for (pos = 0; pos < 2048;)
		{
			const unsigned len = dir[pos];
			if (len == 0)
				break;			/* records do not cross a sector: on to the next one */
			/* a record that holds a 10-byte name (33 bytes of fields before it) and lies inside the sector, and a name
			 * that lies inside the record: every byte looked at is in dir[] and in the record */
			if (len >= 33 + 10 && pos + len <= 2048 && dir[pos + 32] >= 10 && 33u + dir[pos + 32] <= len &&
			    !strncasecmp((const char *)dir + pos + 33, "SYSTEM.CNF", 10))
			{
				char text[2048];
				const unsigned lba = le32(dir + pos + 2), size = le32(dir + pos + 10);
				if (rd(ctx, lba, frame) < (int)(off + 2048))
					return -1;
				memcpy(text, frame + off, 2048);
				return boot_serial(text, size < 2048 ? size : 2048, out);
			}
			pos += len;
		}
	}
	return capped ? -1 : 0;		/* a root directory longer than the part read: SYSTEM.CNF may be beyond it, so unreadable */
}

/* ---- images in a plain file ---- */

struct Raw { FILE *f; unsigned stride; };

static int raw_frame(void *ctx, unsigned long lba, unsigned char *frame)
{
	struct Raw *r = (struct Raw *)ctx;
	const unsigned want = r->stride < 2352 ? r->stride : 2352;
	if (fseek(r->f, (long)(lba * r->stride), SEEK_SET))
		return 0;
	return (int)fread(frame, 1, want, r->f);
}

/* 1 / 0 / -1 as ds_serial_from_frames, trying the sector sizes of the formats in turn */
static int raw_serial(FILE *f, char out[DS_SERIAL_MAX])
{
	static const unsigned STRIDES[] = { 2352, 2048, 2448, 2336 };
	struct Raw r;
	unsigned i;
	r.f = f;
	for (i = 0; i < sizeof STRIDES / sizeof *STRIDES; i++)
	{
		int rc;
		r.stride = STRIDES[i];
		rc = ds_serial_from_frames(raw_frame, &r, out);
		if (rc >= 0)
			return rc;
	}
	return -1;
}

static const char *base_of(const char *path)
{
	const char *b = path, *p;
	for (p = path; *p; p++)
		if (*p == '/' || *p == '\\')
			b = p + 1;
	return b;
}

static const char *ext_of(const char *path)
{
	const char *b = base_of(path), *dot = 0;
	for (; *b; b++)
		if (*b == '.')
			dot = b;
	return dot ? dot + 1 : "";
}

/* dir of path + name, or name alone when it is a whole path ("sd:/..." or starts with a slash) */
static int sibling(char *out, unsigned size, const char *path, const char *name)
{
	const unsigned dirLen = (unsigned)(base_of(path) - path);
	if (!strchr(name, ':') && name[0] != '/' && name[0] != '\\')
	{
		if (dirLen + strlen(name) + 1 > size)
			return 0;
		memcpy(out, path, dirLen);
		strcpy(out + dirLen, name);
	}
	else if (strlen(name) + 1 > size)
		return 0;
	else
		strcpy(out, name);
	return 1;
}

/* The first track file a cue names, with the loader's own readers (cdimg_util.c): FILE with or without quotes,
 * any line length, and where the loader looks for the file (beside the cue as written, then by its base name). */
static int cue_file(const char *path, char *out, unsigned size)
{
	char line[CD_CUE_LINE], name[CD_CUE_LINE], kw[16], cands[2][1024];
	int n = 0, i;
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	while (cd_fgets_line(line, sizeof line, f))
		if (cd_cue_keyword(line, kw, sizeof kw) && !strcasecmp(kw, "FILE"))
		{
			if (cd_cue_file_name(line, name, sizeof name))
				n = cd_cue_paths(path, name, cands, sizeof cands[0]);
			break;
		}
	fclose(f);
	for (i = 0; i < n; i++)		/* the one that exists, else the first */
	{
		FILE *t = fopen(cands[i], "rb");
		if (t)
		{
			fclose(t);
			break;
		}
	}
	if (n == 0 || strlen(cands[i < n ? i : 0]) + 1 > size)
		return 0;
	strcpy(out, cands[i < n ? i : 0]);
	return 1;
}

/* The first file a toc names: DATAFILE "x" */
static int sheet_file(const char *path, char *out, unsigned size)
{
	char text[2048];
	size_t n;
	char *p, *q;
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	n = fread(text, 1, sizeof text - 1, f);
	fclose(f);
	text[n] = 0;
	for (p = text; *p;)		/* the first line that starts with FILE or DATAFILE */
	{
		char *line = p;
		while (*line == ' ' || *line == '\t')
			line++;
		if ((!strncasecmp(line, "FILE", 4) && (line[4] == ' ' || line[4] == '\t')) ||
		    (!strncasecmp(line, "DATAFILE", 8) && (line[8] == ' ' || line[8] == '\t')))
		{
			p = line;
			break;
		}
		p += strcspn(p, "\n");
		if (*p)
			p++;
	}
	if (!*p || !(p = strchr(p, '"')) || !(q = strchr(p + 1, '"')))
		return 0;
	*q = 0;
	return sibling(out, size, path, p + 1);
}

/* The data file beside a .ccd or .mds sheet: the extensions the loader tries (cd_formats.c), in both cases. */
static FILE *open_sheet_data(const char *path, const char *sheet_ext)
{
	const char *const *exts = cd_sheet_data_exts(sheet_ext);
	char p[1024];
	int i;
	for (i = 0; exts && exts[i / 2]; i++)
	{
		FILE *f;
		if (!(i & 1) ? !cd_path_with_ext(p, sizeof p, path, exts[i / 2]) : !cd_path_with_ext_upper(p, sizeof p, path, exts[i / 2]))
			continue;
		if ((f = fopen(p, "rb")) != NULL)
			return f;
	}
	return NULL;
}

/* ---- PBP ---- */

/* The image inside a PBP is read in 16-sector blocks, each deflated or, when it did not shrink, stored. Without
 * zlib (the host test) only the stored blocks read. */
#ifdef DS_ZLIB
#include <zlib.h>
#endif
/* One raw-deflate block (PBP and CISO store their blocks this way) into out, which it must fill completely: 1, or
 * 0 for a stream that is damaged or shorter than outsize. Without zlib (the host test) nothing inflates: only stored blocks read. */
static int inflate_block(const unsigned char *in, unsigned size, unsigned char *out, unsigned outsize)
{
#ifndef DS_ZLIB
	(void)in; (void)size; (void)out; (void)outsize;
	return 0;
#else
	z_stream z;
	int rc;
	memset(&z, 0, sizeof z);
	if (inflateInit2(&z, -15) != Z_OK)
		return 0;
	z.next_in = (Bytef *)in;
	z.avail_in = (uInt)size;
	z.next_out = out;
	z.avail_out = (uInt)outsize;
	rc = inflate(&z, Z_NO_FLUSH);
	inflateEnd(&z);
	/* the whole block: a stream that ends early (Z_STREAM_END) or runs dry (Z_OK, Z_BUF_ERROR) leaves the rest of
	 * out as it was, uninitialized MEM2 on the Wii. The PC port wants the same (scripts/disc_serial.py _inflate). */
	return (rc == Z_STREAM_END || rc == Z_OK) && z.avail_out == 0;
#endif
}

/* The block reader of the PBP and CISO images: one 16-sector block out (buf) and its stored bytes in (in), taken
 * from MEM2 per call (DS_ALLOC) so no BSS stays reserved; the two formats are never read at the same time. */
#define BLK_OUT (16 * 2352)
#define BLK_IN  (BLK_OUT + 128)
static unsigned char *blk_alloc(unsigned char **in)
{
	unsigned char *b = (unsigned char *)DS_ALLOC(BLK_OUT + BLK_IN);
	*in = b ? b + BLK_OUT : NULL;
	return b;
}

struct Pbp { FILE *f; unsigned long img; long block; unsigned char *buf, *in; };

static int pbp_frame(void *ctx, unsigned long lba, unsigned char *frame)
{
	struct Pbp *p = (struct Pbp *)ctx;
	const long block = (long)(lba >> 4);
	if (block != p->block)
	{
		unsigned char e[8];
		unsigned long off, size;
		if (fseek(p->f, (long)(p->img + 0x4000 + 32u * (unsigned)block), SEEK_SET) || fread(e, 1, 8, p->f) != 8)
			return 0;
		off = le32(e);
		size = le32(e + 4);
		if (size == 0 || size > BLK_IN || fseek(p->f, (long)(p->img + 0x100000 + off), SEEK_SET) ||
		    fread(p->in, 1, size, p->f) != size)
			return 0;
		if (size == BLK_OUT)
			memcpy(p->buf, p->in, size);			/* a block that did not shrink is stored as it is */
		else if (!inflate_block(p->in, size, p->buf, BLK_OUT))
			return 0;
		p->block = block;
	}
	memcpy(frame, p->buf + (lba & 15) * 2352, 2352);
	return 2352;
}

/* DISC_ID in PARAM.SFO: "SLUS00506" or "SCUS-94227" */
static int pbp_disc_id(FILE *f, const unsigned char *hdr, char out[DS_SERIAL_MAX])
{
	unsigned char sfo[1024];
	const unsigned at = le32(hdr + 8), icon = le32(hdr + 12);
	unsigned keys, data, count, k, len;
	if (icon <= at || fseek(f, (long)at, SEEK_SET))
		return 0;
	len = icon - at < sizeof sfo ? icon - at : (unsigned)sizeof sfo;
	if (fread(sfo, 1, len, f) != len || len < 20 || memcmp(sfo, "\0PSF", 4))
		return 0;
	keys = le32(sfo + 8);
	data = le32(sfo + 12);
	count = le32(sfo + 16);
	for (k = 0; k < count && 20 + 16 * (k + 1) <= len; k++)
	{
		const unsigned char *e = sfo + 20 + 16 * k;
		const unsigned koff = e[0] | e[1] << 8, doff = le32(e + 12);
		if (keys + koff + 8 <= len && !memcmp(sfo + keys + koff, "DISC_ID", 8) && data + doff + 9 <= len)
		{
			char v[24];
			unsigned i, m = 0;
			for (i = 0; i < 20 && data + doff + i < len && sfo[data + doff + i]; i++)
				if (isalnum(sfo[data + doff + i]))
					v[m++] = (char)toupper(sfo[data + doff + i]);
			v[m] = 0;
			if (m < 9 || !isalpha((unsigned char)v[0]) || !isdigit((unsigned char)v[4]))
				return 0;
			memcpy(out, v, 9);
			out[9] = 0;
			return 1;
		}
	}
	return 0;
}

/* The serial of image number disc (0: the first) in a PBP (the volume's SYSTEM.CNF): 1, 0 (no standard serial) or -1 (not readable). */
static int pbp_image_serial(FILE *f, const unsigned char *hdr, int disc, char out[DS_SERIAL_MAX])
{
	struct Pbp p;
	unsigned char sig[16];
	int rc;
	p.f = f;
	p.img = le32(hdr + 0x24);
	p.block = -1;
	if (fseek(f, (long)p.img, SEEK_SET) || fread(sig, 1, 16, f) != 16)
		return -1;
	if (!memcmp(sig, "PSTITLEIMG", 10))		/* several discs: a table of up to eight images */
	{
		unsigned char tab[4];
		if (!fseek(f, (long)(p.img + 0x200 + 4 * (unsigned)disc), SEEK_SET) && fread(tab, 1, 4, f) == 4 && le32(tab))
			p.img += le32(tab);
		else if (disc)
			return -1;
		fseek(f, (long)p.img, SEEK_SET);
		if (fread(sig, 1, 16, f) != 16)
			sig[0] = 0;
	}
	else if (disc)
		return -1;
	if (memcmp(sig, "PSISOIMG00", 10) || !(p.buf = blk_alloc(&p.in)))
		return -1;
	rc = ds_serial_from_frames(pbp_frame, &p, out);
	DS_FREE(p.buf);
	return rc;
}

/* The disc wins, as everywhere: the volume's SYSTEM.CNF (it is what the emulator boots; it never reads PARAM.SFO).
 * PARAM.SFO's DISC_ID is only a fallback when the image cannot be read at all (no PSISOIMG, a failed read,
 * compressed blocks without zlib). A readable image with no standard serial is a homebrew disc: this reader
 * gives no serial whatever a stub SFO says ("SLUS00000" in a homebrew PBP); ds_game_serial then takes the
 * serial in the file's names, if any (cd_game_id, as the emulator does). */
static int pbp_serial(const char *path, int disc, char out[DS_SERIAL_MAX])
{
	unsigned char hdr[0x28];
	int rc = -1;
	FILE *f = fopen(path, "rb");
	if (!f)
		return -1;
	if (fread(hdr, 1, sizeof hdr, f) == sizeof hdr && !memcmp(hdr, "\0PBP", 4))
	{
		rc = pbp_image_serial(f, hdr, disc, out);
		if (rc < 0 && !disc && pbp_disc_id(f, hdr, out))
			rc = 1;
	}
	fclose(f);
	return rc;
}

/* ---- CBN / CBIN (CISO) ---- */

/* The CISO image (cdriso.c handlecbin is the loader's reader): a 24-byte header (magic, header size, total bytes
 * as LE u64, block size, version, index shift), then total / block_size + 1 LE u32 index entries: the block's
 * offset >> align, the top bit set for a block stored as it is, the next entry the block's end. A PS1 CBN has one
 * 2352-byte sector per block. Only the two entries of the wanted block are read; no index table is kept. */
struct Ciso { FILE *f; unsigned head, blocks, bsize, align; long block; unsigned char *buf, *in; };

static int ciso_frame(void *ctx, unsigned long lba, unsigned char *frame)
{
	struct Ciso *c = (struct Ciso *)ctx;
	const unsigned long at = lba * 2352;		/* where the sector starts in the plain image */
	const long block = (long)(at / c->bsize);
	if (block != c->block)
	{
		unsigned char e[8];
		unsigned long start, end, size;
		size_t got;
		if ((unsigned long)block >= c->blocks || fseek(c->f, (long)(c->head + 4u * (unsigned)block), SEEK_SET))
			return 0;
		got = fread(e, 1, 8, c->f);
		if (got < 4)
			return 0;
		start = (unsigned long)(le32(e) & 0x7fffffffu) << c->align;
		if (got == 8)
			end = (unsigned long)(le32(e + 4) & 0x7fffffffu) << c->align;
		else if (fseek(c->f, 0, SEEK_END) || (end = (unsigned long)ftell(c->f)) < start)		/* no last entry: to the end */
			return 0;
		size = end - start;
		if (size == 0 || size > BLK_IN || fseek(c->f, (long)start, SEEK_SET) || fread(c->in, 1, size, c->f) != size)
			return 0;
		if (le32(e) & 0x80000000u)
		{
			if (size < c->bsize)		/* a stored block's span may include its index-alignment padding */
				return 0;
			memcpy(c->buf, c->in, c->bsize);
		}
		else if (!inflate_block(c->in, (unsigned)size, c->buf, c->bsize))
			return 0;
		c->block = block;
	}
	memcpy(frame, c->buf + at % c->bsize, 2352);
	return 2352;
}

static int ciso_serial(const char *path, char out[DS_SERIAL_MAX])
{
	struct Ciso c;
	unsigned char h[24];
	int rc = -1;
	FILE *f = fopen(path, "rb");
	if (!f)
		return -1;
	if (fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "CISO", 4) && le32(h + 16) && le32(h + 16) % 2352 == 0 &&
	    le32(h + 16) <= BLK_OUT && h[21] < 16)
	{
		const unsigned long long total = (unsigned long long)le32(h + 8) | (unsigned long long)le32(h + 12) << 32;
		c.f = f;
		c.head = le32(h + 4) ? le32(h + 4) : (unsigned)sizeof h;
		c.bsize = le32(h + 16);
		c.align = h[21];
		c.blocks = (unsigned)(total / c.bsize);
		c.block = -1;
		if ((c.buf = blk_alloc(&c.in)) != NULL)
		{
			rc = ds_serial_from_frames(ciso_frame, &c, out);
			DS_FREE(c.buf);
		}
	}
	fclose(f);
	return rc;
}

/* ---- CHD (the Wii build links libchdr) ---- */

#ifdef USE_LIBCHDR
#include "../../../deps/libchdr/include/libchdr/chd.h"
struct Chd { chd_file *c; unsigned fps, base; unsigned char *hunk; long cur; };

static int chd_frame(void *ctx, unsigned long lba, unsigned char *frame)
{
	struct Chd *h = (struct Chd *)ctx;
	const unsigned long fr = h->base + lba;
	const long hunk = (long)(fr / h->fps);
	if (hunk != h->cur)
	{
		if (chd_read(h->c, (uint32_t)hunk, h->hunk) != CHDERR_NONE)
			return 0;
		h->cur = hunk;
	}
	memcpy(frame, h->hunk + (fr % h->fps) * 2448, 2352);
	return 2352;
}

static int chd_serial(const char *path, char out[DS_SERIAL_MAX])
{
	struct Chd h;
	const chd_header *hd;
	char meta[256], pgtype[32] = "";
	unsigned track = 0, frames = 0, pregap = 0;
	uint32_t msize = 0;
	int rc = -1;
	FILE *f = fopen(path, "rb");
	if (!f)
		return -1;
	memset(&h, 0, sizeof h);
	if (chd_open_file(f, CHD_OPEN_READ, NULL, &h.c) != CHDERR_NONE)
	{
		fclose(f);
		return -1;
	}
	hd = chd_get_header(h.c);
	h.fps = hd->hunkbytes / 2448;
	h.cur = -1;
	if (h.fps && (h.hunk = (unsigned char *)DS_ALLOC(hd->hunkbytes)) != NULL)
	{
		char type[64], sub[32], pgsub[32];
		unsigned postgap;
		if (chd_get_metadata(h.c, CDROM_TRACK_METADATA2_TAG, 0, meta, sizeof meta, &msize, NULL, NULL) == CHDERR_NONE)
			sscanf(meta, CDROM_TRACK_METADATA2_FORMAT, &track, type, sub, &frames, &pregap, pgtype, pgsub, &postgap);
		h.base = pgtype[0] == 'V' ? pregap : 0;		/* a pregap of type V... is stored in the file */
		rc = ds_serial_from_frames(chd_frame, &h, out);
		DS_FREE(h.hunk);
	}
	chd_close(h.c);		/* before its FILE: chd_open_file does not own it */
	fclose(f);
	return rc;
}
#endif

/* ---- by the file's extension ---- */

/* 1 and the serial; 0 when the disc was read and has no standard serial (a PS-X EXE disc, no SYSTEM.CNF); -1 when
 * it could not be read (no such file, a format not read here, a sidecar missing, a failed read). */
static int open_serial(const char *path, int depth, char out[DS_SERIAL_MAX])
{
	const char *e = ext_of(path);
	char other[256];
	FILE *f = NULL;
	int rc;
	if (!strcasecmp(e, "pbp"))
		return pbp_serial(path, 0, out);
	if (!strcasecmp(e, "cbn") || !strcasecmp(e, "cbin"))
		return ciso_serial(path, out);
#ifdef USE_LIBCHDR
	if (!strcasecmp(e, "chd"))
		return chd_serial(path, out);
#endif
	if (!strcasecmp(e, "m3u"))
	{
		/* the loader's own playlist reader (m3u.c): the first disc, whole file, any line end or slash */
		char first[1][M3U_PATH];
		if (depth || m3u_load(path, first, 1, NULL) < 1 || !first[0][0])
			return -1;
		return open_serial(first[0], depth + 1, out);
	}
	if (!strcasecmp(e, "cue") || !strcasecmp(e, "toc"))
	{
		if (!strcasecmp(e, "cue") ? !cue_file(path, other, sizeof other) : !sheet_file(path, other, sizeof other))
			return -1;
		if (depth > 1)		/* a sheet naming a sheet naming a sheet */
			return -1;
		return open_serial(other, depth + 1, out);
	}
	if (!strcasecmp(e, "ccd") || !strcasecmp(e, "mds"))
		f = open_sheet_data(path, e);
	else if (!strcasecmp(e, "bin") || !strcasecmp(e, "iso") || !strcasecmp(e, "img") || !strcasecmp(e, "mdf"))
		f = fopen(path, "rb");
	if (!f)
		return -1;
	rc = raw_serial(f, out);
	fclose(f);
	return rc;
}

int ds_read_serial(const char *path, char out[DS_SERIAL_MAX])
{
	if (!path || !out)
		return 0;
	out[0] = 0;
	return open_serial(path, 0, out) == 1;
}

int ds_read_serial_disc(const char *path, int disc, char out[DS_SERIAL_MAX])
{
	if (disc < 1 || !path || !out || strcasecmp(ext_of(path), "pbp"))
		return ds_read_serial(path, out);
	out[0] = 0;
	return disc < 8 && pbp_serial(path, disc, out) == 1;
}

/* ---- the one decision ---- */

int ds_game_serial(const char *path, const char *known, int allow_read, char out[DS_SERIAL_MAX])
{
	cd_boot disc;
	char id[CD_ID_MAX], got[DS_SERIAL_MAX];
	int rc, src;
	if (!path || !out)
		return DS_SRC_NONE;
	out[0] = 0;
	/* A stored id of the standard shape is the emulator's CdromId for this file: the disc's serial, else the name's
	 * (cd_game_id). One of any other shape is a homebrew id (PADTESTEX, Homebrew, written before the name rule was
	 * shared): no cover key, so it is looked up again. */
	if (known && cd_serial_is_standard(known))
	{
		snprintf(out, DS_SERIAL_MAX, "%s", known);
		return DS_SRC_KNOWN;
	}
	if (!allow_read)
		return DS_SRC_PENDING;
	memset(&disc, 0, sizeof disc);
	got[0] = 0;
	rc = open_serial(path, 0, got);
	disc.standard = rc == 1;
	if (rc == 1)
		memcpy(disc.serial, got, sizeof disc.serial);
	/* the disc's standard serial, else the name's; this side has no homebrew id (disc.serial is empty then) */
	src = cd_game_id(path, rc >= 0 ? &disc : NULL, id);
	snprintf(out, DS_SERIAL_MAX, "%s", id);
	return src == CD_ID_DISC ? DS_SRC_DISC : src == CD_ID_NAME ? DS_SRC_NAME : DS_SRC_NONE;
}
