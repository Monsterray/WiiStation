/**
 * WiiStation - screenshot.c
 *
 * Saves the picture the PlayStation shows as a PNG file. The file goes to
 * sd:/wiistation/screenshots/<CdromId>_<n>.png, n the game's next number, and its 128 x 96 thumbnail into
 * the game's pack, screenshots/thumbs/<CdromId>.pak (shot_pack.h), for the menu's screenshot grid. The pack
 * also keeps the next number, so a save opens no other screenshot (issue #22).
 *
 * Two ways to take one:
 *  - The Take Screenshot tile of the menu's screenshot grid (ShotGridFrame.cpp) calls screenshot_save().
 *    The emulator is stopped there, and VRAM still holds the last picture drawn.
 *  - A button combination in a game only sets a request (screenshot_poll). The next vblank
 *    serves it (screenshot_vblank), when VRAM holds the picture on screen. With OpenGX it
 *    waits (up to SHOT_WAIT_VBLANKS) while the renderer cannot yet copy all of the picture
 *    into VRAM: without that the file is the game's fill (one colour).
 *
 * Each save pauses the emulator while it compresses and writes the file. The pixels and the
 * compressed copy share one temporary buffer in MEM2.
 **/

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>     /* open: O_EXCL, a new file only */
#include <unistd.h>    /* close */
#include <sys/stat.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <zlib.h>
#include "../plugins/gpu/lib/gpu.h"
#include "mem2_manager.h"
#include "wiiSXconfig.h"   /* OPEN_GX */
#include "screenshot.h"
#include "ws_paths.h"   /* WS_SCREENSHOTS */
#include "ws_file.h"    /* ws_mkdirs */
#include "perf_prof.h"   /* perf_log_open: perf.log, or the play build's play.log */
#include "shot_pack.h"   /* the thumbnail pack */
#include "../features/cover_art/cover_art.h"   /* cover_art_decode_rgb: a thumbnail made from the PNG */

#define SHOT_DIR WS_SCREENSHOTS

/* The display width for each GPUSTAT horizontal resolution (src/plugins/gpu/lib/gpulib.c update_width) */
static const unsigned short SHOT_HRES[8] = { 256, 368, 320, 368, 512, 368, 640, 368 };

extern unsigned short *psxVuw;   /* the VRAM, 1024 x 512 16-bit pixels */
extern char CdromId[10];
extern unsigned int frame_counter;   /* psxcounters.c: +1 per vblank -- the screenshot's place in a recording */
extern char gpuPlugin;           /* GamecubeMain.cpp: the renderer the settings chose */
int gpu_screenshot_sync(int x, int y, int w, int h);   /* src/plugins/gpu/gles/gpuPlugin.c */
void gpu_screenshot_stats(int out[4]);   /* src/plugins/gpu/gles/gpuPlugin.c: what that sync found */
void PSX_display_rect(int *x, int *y, int *w, int *h, int *rgb24);   /* src/plugins/gpu/lib/oldGpu.c */

void screenshot_sync_vram(void)
{
	if (gpuPlugin == OPEN_GX && psxVuw)
		gpu_screenshot_sync(0, 0, 1024, 512);
}

/* Set by a button combination, cleared when the next vblank saves the picture. */
static volatile int shot_due;
static int shot_waited, shot_waited_last;   /* vblanks a request has waited for the picture to be complete */
static int shot_peeked, shot_peek[4];   /* the sync it made at the first of them (gpu_screenshot_stats) */
#define SHOT_WAIT_VBLANKS 6

/* A 5-bit colour channel as 8 bits. The top bits fill the bottom, so 31 is 255. */
static unsigned char c5(unsigned v)
{
	v &= 31;
	return (unsigned char)((v << 3) | (v >> 2));
}

/* The share, in percent, of the picture that one colour fills (a sample of the pixels): a
 * picture that is nearly all one colour is what the log line must say, since a screenshot the
 * renderer could not sync is the game's fill and nothing else. */
static unsigned shot_flat_share(const unsigned char *raw, unsigned w, unsigned h, unsigned lead, unsigned long *color)
{
	unsigned long c[8];
	unsigned n[8], x, y, k, total = 0, best = 0;

	memset(n, 0, sizeof n);
	memset(c, 0, sizeof c);
	for (y = 0; y < h; y += 3)
		for (x = 0; x < w; x += 5) {
			/* lead: bytes before each row's pixels (1 for PNG scanlines, 0 for plain RGB) */
			const unsigned char *p = raw + (unsigned long)y * (lead + 3 * w) + lead + 3 * x;
			unsigned long v = ((unsigned long)p[0] << 16) | ((unsigned long)p[1] << 8) | p[2];

			total++;
			for (k = 0; k < 8; k++)
				if (n[k] && c[k] == v) { n[k]++; break; }
			if (k == 8)
				for (k = 0; k < 8; k++)
					if (!n[k]) { c[k] = v; n[k] = 1; break; }
		}
	for (k = 0; k < 8; k++)
		if (n[k] > n[best]) best = k;
	*color = c[best];
	return total ? 100 * n[best] / total : 0;
}

/* Writes the displayed picture as PNG scanlines: a filter byte, then RGB per pixel.
 * The area wraps at the edges of VRAM. 15-bit colour is read from little-endian words, and
 * 24-bit colour is read as raw bytes from the VRAM address, as drawGX.c displays them. */
static void shot_rows(unsigned char *raw, unsigned w, unsigned h, unsigned sx, unsigned sy,
                      int rgb24)
{
	const unsigned char *bytes = (const unsigned char *)psxVuw;
	unsigned x, y;

	for (y = 0; y < h; y++) {
		unsigned row = (sy + y) & 511;
		unsigned char *d = raw + (unsigned long)y * (1 + 3 * w);

		*d++ = 0;   /* filter type 0: none */
		if (rgb24) {
			const unsigned char *s = bytes + row * 2048;

			for (x = 0; x < w; x++, d += 3) {
				unsigned b = sx * 2 + x * 3;

				d[0] = s[b & 2047];
				d[1] = s[(b + 1) & 2047];
				d[2] = s[(b + 2) & 2047];
			}
		} else {
			const unsigned char *s = bytes + row * 2048;

			for (x = 0; x < w; x++, d += 3) {
				/* VRAM holds each 16-bit word little-endian, as the PSX does */
				unsigned b = ((sx + x) & 1023) * 2;
				unsigned v = s[b] | (s[b + 1] << 8);

				d[0] = c5(v);
				d[1] = c5(v >> 5);
				d[2] = c5(v >> 10);
			}
		}
	}
}

static void be32(unsigned char *p, unsigned long v)
{
	p[0] = (unsigned char)(v >> 24);
	p[1] = (unsigned char)(v >> 16);
	p[2] = (unsigned char)(v >> 8);
	p[3] = (unsigned char)v;
}

/* One PNG chunk: its length, its type, its data, then a CRC over the type and data. */
static int put_chunk(FILE *f, const char *type, const unsigned char *data, unsigned long len)
{
	unsigned char head[8], tail[4];
	uLong crc;

	be32(head, len);
	memcpy(head + 4, type, 4);
	crc = crc32(0L, head + 4, 4);
	if (len)
		crc = crc32(crc, data, (uInt)len);
	be32(tail, crc);
	return fwrite(head, 1, 8, f) == 8 &&
	       (len == 0 || fwrite(data, 1, len, f) == len) &&
	       fwrite(tail, 1, 4, f) == 4;
}

/* Where the picture is in VRAM, and its size. The new soft renderer keeps this in gpulib's
 * gpu struct. The old soft renderer and OpenGX keep it in PSXDisplay (oldGpu.c). */
static void shot_geometry(unsigned *sx, unsigned *sy, unsigned *w, unsigned *h, int *rgb24)
{
	if (gpuPlugin == NEW_SOFT) {
		*sx = (unsigned)gpu.screen.src_x;
		*sy = (unsigned)gpu.screen.src_y;
		*w = SHOT_HRES[(gpu.status >> 16) & 7];
		*h = (unsigned)gpu.screen.vres;
		*rgb24 = (gpu.status & PSX_GPU_STATUS_RGB24) != 0;
	} else {
		int x, y, mw, mh;

		PSX_display_rect(&x, &y, &mw, &mh, rgb24);
		*sx = (unsigned)x;
		*sy = (unsigned)y;
		*w = (unsigned)mw;
		*h = (unsigned)mh;
	}
	if (*w < 1 || *w > 640)
		*w = 320;
	if (*h < 1 || *h > 512)
		*h = 240;
	*sx &= 1023;
	*sy &= 511;
}

/* The picture as PNG scanlines for the unlock pictures (ach_shot.c): a MEM2 buffer the caller
 * frees with _mem2_free, rows of a filter byte and RGB per pixel, *w x *h. NULL: no picture or
 * no memory. Called from the emulator thread at a vblank, as screenshot_vblank. */
unsigned char *screenshot_grab(unsigned *w, unsigned *h)
{
	unsigned sx, sy;
	int rgb24;
	unsigned char *raw;

	if (!psxVuw)
		return NULL;
	shot_geometry(&sx, &sy, w, h, &rgb24);
	raw = _mem2_malloc((unsigned long)*h * (1 + 3 * *w));
	if (!raw)
		return NULL;
	if (gpuPlugin == OPEN_GX)   /* OpenGX keeps its newest pixels in the EFB until a read */
		gpu_screenshot_sync(sx, sy, rgb24 ? (3 * *w + 1) / 2 + 1 : *w, *h);
	shot_rows(raw, *w, *h, sx, sy, rgb24);
	return raw;
}

/* The displayed picture boxed down to SHOT_THUMB_W x SHOT_THUMB_H, RGB (screenshot.h). Each
 * output pixel is the average of the VRAM pixels its box covers, cut to 5 bits a channel (the
 * menu draws it as RGB5A3, and the state file compresses it better). */
static void shot_thumb_rows(unsigned char *rgb, unsigned sx, unsigned sy, unsigned w, unsigned h, int rgb24)
{
	const unsigned char *bytes = (const unsigned char *)psxVuw;
	unsigned x, y, bx, by;

	for (y = 0; y < SHOT_THUMB_H; y++) {
		unsigned y0 = y * h / SHOT_THUMB_H, y1 = (y + 1) * h / SHOT_THUMB_H;
		if (y1 <= y0) y1 = y0 + 1;
		for (x = 0; x < SHOT_THUMB_W; x++, rgb += 3) {
			unsigned x0 = x * w / SHOT_THUMB_W, x1 = (x + 1) * w / SHOT_THUMB_W;
			unsigned r = 0, g = 0, b = 0, n;
			if (x1 <= x0) x1 = x0 + 1;
			for (by = y0; by < y1; by++) {
				const unsigned char *s = bytes + ((sy + by) & 511) * 2048;
				for (bx = x0; bx < x1; bx++) {
					if (rgb24) {   /* raw bytes from the VRAM address, as shot_rows */
						unsigned o = sx * 2 + bx * 3;
						r += s[o & 2047]; g += s[(o + 1) & 2047]; b += s[(o + 2) & 2047];
					} else {
						unsigned o = ((sx + bx) & 1023) * 2, v = s[o] | (s[o + 1] << 8);
						r += c5(v); g += c5(v >> 5); b += c5(v >> 10);
					}
				}
			}
			n = (y1 - y0) * (x1 - x0);
			rgb[0] = c5((r / n) >> 3);
			rgb[1] = c5((g / n) >> 3);
			rgb[2] = c5((b / n) >> 3);
		}
	}
}

int screenshot_thumb(unsigned char *rgb)
{
	unsigned sx, sy, w, h;
	int rgb24;
#ifdef PERF_PROF
	unsigned flat0 = 0, flat1;
	unsigned long col0 = 0, col1;
	int st[4] = { 0, 0, 0, 0 };
#endif

	if (!psxVuw || !rgb)
		return -1;
	shot_geometry(&sx, &sy, &w, &h, &rgb24);
	if (gpuPlugin == OPEN_GX) {   /* OpenGX keeps its newest pixels in the EFB until a read */
#ifdef PERF_PROF
		shot_thumb_rows(rgb, sx, sy, w, h, rgb24);   /* the picture without the sync, for the log */
		flat0 = shot_flat_share(rgb, SHOT_THUMB_W, SHOT_THUMB_H, 0, &col0);
#endif
		gpu_screenshot_sync(sx, sy, rgb24 ? (3 * w + 1) / 2 + 1 : w, h);
#ifdef PERF_PROF
		gpu_screenshot_stats(st);
#endif
	}
	shot_thumb_rows(rgb, sx, sy, w, h, rgb24);
#ifdef PERF_PROF
	{	/* what the save-state picture came from: flat0 is the same picture without OpenGX's sync */
		FILE *lf = perf_log_open();
		flat1 = shot_flat_share(rgb, SHOT_THUMB_W, SHOT_THUMB_H, 0, &col1);
		if (lf) {
			fprintf(lf, "statepic: gpu=%d %ux%u at %u,%u rgb24=%d flat=%u%% color=%06lx nosync_flat=%u%% nosync_color=%06lx sync tiles=%d stale=%d missed=%d hist=%d\n",
			        (int)gpuPlugin, w, h, sx, sy, rgb24, flat1, col1, flat0, col0, st[0], st[1], st[2], st[3]);
			perf_log_close(lf);
		}
	}
#endif
	return 0;
}

/* The pack of game id, its file open (made from one listing of the screenshots folder when it is missing or
 * damaged; pf->f stays NULL when the card takes no file: then nothing is kept). *built (when not NULL) is 1 when
 * the folder was listed. NULL: no memory. Ends with shot_pack_end. */
static ShotPackFile *shot_pack_begin(const char *id, int *built)
{
	char path[128];
	ShotPackFile *pf = _mem2_memalign(32, sizeof *pf);
	if (built)
		*built = 0;
	if (!pf)
		return NULL;
	pf->f = NULL;
	if (!ws_pathf(path, sizeof path, WS_SCREENSHOT_THUMBS "/%s.pak", id)) {
		shot_pack_init(&pf->p);
		return pf;
	}
	if (shot_pack_open(pf, path))
		return pf;
	shot_pack_scan(pf, SHOT_DIR, id);   /* no folder yet: an empty pack */
	if (built)
		*built = 1;
	ws_mkdirs(WS_SCREENSHOT_THUMBS "/");
	shot_pack_create(pf, path);
	return pf;
}

static void shot_pack_end(ShotPackFile *pf)
{
	if (pf) {
		shot_pack_close(pf);
		_mem2_free(pf);
	}
}

/* "<id>_<n>.png" (path or name) into id (size bytes) and n. 0, or -1 when it is no such name. */
static int shot_split(const char *png, char *id, unsigned size, unsigned *n)
{
	const char *name = strrchr(png, '/'), *us;
	size_t l;
	name = name ? name + 1 : png;
	if ((us = strrchr(name, '_')) == NULL || (l = (size_t)(us - name)) == 0 || l >= size)
		return -1;
	memcpy(id, name, l);
	id[l] = 0;
	return (*n = shot_name_num(name, id)) ? 0 : -1;
}

/* Screenshot n of game id decoded from its PNG and boxed down to the thumbnail. 1, or 0 (no such PNG, damaged) */
static int shot_thumb_from_png(const char *id, unsigned n, unsigned char *rgb)
{
	char path[128];
	unsigned char *file;
	size_t len;
	unsigned i;
	int ok;
	if (!ws_pathf(path, sizeof path, SHOT_DIR "/%s_%u.png", id, n) ||
	    (file = ws_file_read(path, 17, 4 * 1024 * 1024, &len, WS_FILE_MEM2)) == NULL)
		return 0;
	ok = cover_art_decode_rgb(file, len, rgb, SHOT_THUMB_W, SHOT_THUMB_H);
	_mem2_free(file);
	if (!ok)
		return 0;
	for (i = 0; i < SHOT_THUMB_BYTES; i++)	/* 5 bits a channel, as screenshot_save makes it */
		rgb[i] = c5(rgb[i] >> 3);
	return 1;
}

int screenshot_thumbs(const char *id, const unsigned short *nums, int n, unsigned char *buf, unsigned char **pic,
                      unsigned char *how)
{
	ShotPackFile *pf;
	int i, s = 0, got;
	if (!id || !*id || !nums || n < 1 || n > (int)SHOT_PACK_PAGE || !buf || !pic || !how)
		return 0;
	if ((pf = shot_pack_begin(id, NULL)) == NULL) {
		for (i = 0; i < n; i++)
			pic[i] = NULL, how[i] = 0;
		return 0;
	}
	got = shot_pack_read(pf, nums, n, buf, pic);
	for (i = 0; i < n; i++) {
		unsigned char *rgb;
		int j;
		how[i] = pic[i] ? 1 : 0;
		if (pic[i])
			continue;
		for (;; s++) {   /* a place in buf no thumbnail holds */
			rgb = buf + (size_t)s * SHOT_THUMB_BYTES;
			for (j = 0; j < n && pic[j] != rgb; j++)
				;
			if (j == n)
				break;
		}
		if (shot_thumb_from_png(id, nums[i], rgb)) {   /* made once, then kept in the pack */
			pic[i] = rgb;
			how[i] = 2;
			got++;
			shot_pack_put(pf, nums[i], rgb);
		}
	}
	shot_pack_end(pf);
	return got;
}

int screenshot_thumb_load(const char *png, unsigned char *rgb)
{
	char id[32];
	unsigned short n;
	unsigned num;
	unsigned char *pic, how = 0;
	if (!png || !rgb || shot_split(png, id, sizeof id, &num))
		return 0;
	n = (unsigned short)num;
	return screenshot_thumbs(id, &n, 1, rgb, &pic, &how) ? how : 0;
}

int screenshot_list(const char *id, unsigned short *nums, int max, int rescan)
{
	int built, n = 0;
	ShotPackFile *pf;
	if (!id || !*id || !nums || max < 1 || (pf = shot_pack_begin(id, &built)) == NULL)
		return 0;
	if (rescan && !built)
		shot_pack_scan(pf, SHOT_DIR, id);
	n = shot_pack_newest(&pf->p, nums, max);
	shot_pack_end(pf);
	return n;
}

int screenshot_thumb_forget(const char *png)
{
	char id[32];
	unsigned num;
	int gone;
	ShotPackFile *pf;
	if (!png || shot_split(png, id, sizeof id, &num) || (pf = shot_pack_begin(id, NULL)) == NULL)
		return 0;
	gone = shot_pack_remove(&pf->p, num);
	shot_pack_end(pf);
	return gone;
}

/* A PNG file made in one buffer around a deflate stream: buf holds the stream (idat_len bytes)
 * at buf + SHOT_PNG_HEAD; this writes the signature, IHDR and IDAT's header before it and the
 * IDAT CRC and IEND after it. Returns the file's length. */
unsigned long screenshot_png_seal(unsigned char *buf, unsigned long idat_len, unsigned w, unsigned h)
{
	static const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
	unsigned char *p = buf, ihdr[13];
	uLong crc;

	memcpy(p, sig, 8);
	be32(ihdr, w);
	be32(ihdr + 4, h);
	ihdr[8] = 8;	/* bit depth */
	ihdr[9] = 2;	/* colour type: RGB */
	ihdr[10] = ihdr[11] = ihdr[12] = 0;
	be32(p + 8, 13);
	memcpy(p + 12, "IHDR", 4);
	memcpy(p + 16, ihdr, 13);
	crc = crc32(crc32(0L, p + 12, 4), ihdr, 13);
	be32(p + 29, crc);
	be32(p + 33, idat_len);
	memcpy(p + 37, "IDAT", 4);
	p = buf + SHOT_PNG_HEAD + idat_len;
	crc = crc32(crc32(0L, buf + 37, 4), buf + SHOT_PNG_HEAD, (uInt)idat_len);
	be32(p, crc);
	be32(p + 4, 0);
	memcpy(p + 8, "IEND", 4);
	be32(p + 12, crc32(0L, p + 8, 4));
	return SHOT_PNG_HEAD + idat_len + 16;
}

/* Saves the picture now. name (if not NULL) gets the file's name, such as "SCUS94228_2.png".
 * Returns 0 when the file is written, or -1 when it is not. */
int screenshot_save(char *name, unsigned size)
{
	static const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
	unsigned char ihdr[13];
	unsigned w, h, n, sx, sy;
	int rgb24;
	unsigned long rawlen, outlen;
	unsigned char *buf, *raw, *out;
	char file[40], path[96];
	const char *id;
	FILE *f;
	int ok = 0, thumb = -1, fd = -1, built = 0, sync[4] = { 0, 0, 0, 0 };
	ShotPackFile *pf = NULL;
	unsigned flat = 0, waited = shot_waited_last;
	unsigned long flatcol = 0;
	u64 t0 = gettime();

	if (!psxVuw)
		return -1;
	shot_geometry(&sx, &sy, &w, &h, &rgb24);
	rawlen = (unsigned long)h * (1 + 3 * w);
	outlen = compressBound(rawlen);
	buf = _mem2_malloc(rawlen + outlen);
	if (!buf)
		return -1;
	raw = buf;
	out = buf + rawlen;
	if (shot_peeked) {   /* screenshot_vblank synced already: its numbers are the real ones */
		memcpy(sync, shot_peek, sizeof sync);
	} else if (gpuPlugin == OPEN_GX) {   /* OpenGX keeps its newest pixels in the EFB until a read */
		gpu_screenshot_sync(sx, sy, rgb24 ? (3 * w + 1) / 2 + 1 : w, h);
		gpu_screenshot_stats(sync);
	}
	shot_peeked = 0;
	shot_waited_last = 0;
	shot_rows(raw, w, h, sx, sy, rgb24);
	flat = shot_flat_share(raw, w, h, 1, &flatcol);
	if (compress2(out, &outlen, raw, rawlen, Z_BEST_SPEED) != Z_OK)
		goto done;

	/* The game's next number from its pack (issue #22: no probing of _1, _2, ...). O_EXCL never overwrites a
	 * file: a PNG the pack did not know (copied onto the card) is listed and the number after it tried. */
	id = CdromId[0] ? CdromId : "noid";
	ws_mkdirs(SHOT_DIR "/");
	pf = shot_pack_begin(id, &built);
	for (n = pf ? pf->p.next : 1; n <= SHOT_PACK_NUM_MAX; n++) {
		sprintf(file, "%s_%u.png", id, n);
		if (!ws_pathf(path, sizeof path, SHOT_DIR "/%s", file))
			break;
		if ((fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_TRUNC, 0666)) >= 0 || errno != EEXIST)
			break;
		if (pf)
			shot_pack_add(&pf->p, n);
	}
	if (fd < 0 || (f = fdopen(fd, "wb")) == NULL) {
		if (fd >= 0)
			close(fd);
		goto done;
	}
	be32(ihdr, w);
	be32(ihdr + 4, h);
	ihdr[8] = 8;	/* bit depth */
	ihdr[9] = 2;	/* colour type: RGB */
	ihdr[10] = ihdr[11] = ihdr[12] = 0;
	ok = fwrite(sig, 1, 8, f) == 8 &&
	     put_chunk(f, "IHDR", ihdr, 13) &&
	     put_chunk(f, "IDAT", out, outlen) &&
	     put_chunk(f, "IEND", NULL, 0);
	ok = (fclose(f) == 0) && ok;
	if (!ok)
		remove(path);
	if (ok && name && size)
		snprintf(name, size, "%s", file);
	if (ok && pf) {	/* the grid's tile into the pack: the same VRAM, already synced, boxed down; reuses the raw rows */
		unsigned char *rgb = rawlen >= SHOT_THUMB_BYTES ? raw : _mem2_malloc(SHOT_THUMB_BYTES);
		if (rgb) {
			shot_thumb_rows(rgb, sx, sy, w, h, rgb24);
			thumb = shot_pack_put(pf, n, rgb);
			if (rgb != raw)
				_mem2_free(rgb);
		}
	}

done:
	if (pf && shot_pack_close(pf))
		thumb = -1;
	if (pf)
		_mem2_free(pf);
	_mem2_free(buf);
	{
		/* One line in perf.log: the file and what the save cost in emulator time */
		FILE *lf = perf_log_open();

		if (lf) {
			/* vbl=: a screenshot taken while a movie is recorded marks a moment to look at
			 * (scripts/marks.py: the frame, a box drawn on it, a trace of that box) */
			fprintf(lf, "screenshot: %s %s %ux%u at %u,%u %llu ms vbl=%u thumb=%s pack=%s\n", ok ? "saved" : "FAILED",
			        ok ? file : "-", w, h, sx, sy,
			        (unsigned long long)ticks_to_millisecs(diff_ticks(t0, gettime())), frame_counter,
			        !ok ? "-" : thumb ? "FAILED" : "saved", !pf ? "none" : built ? "listed" : "read");
			/* what the picture came from (OpenGX: tiles the renderer had drawn and not yet copied
			 * into VRAM, tiles it could not copy, whether it keeps snapshots) and how flat it is: a
			 * screenshot that is one colour with stale=0 or missed>0 was not synced */
			fprintf(lf, "screenshot: sync tiles=%d stale=%d missed=%d hist=%d waited=%u flat=%u%% color=%06lx\n", sync[0], sync[1], sync[2], sync[3], waited, flat, flatcol);
			perf_log_close(lf);
		}
	}
	return ok ? 0 : -1;
}

/* A button combination's state, from a controller driver each time it reads the pad. The
 * request is made when the combination goes down, not for as long as it is held. */
extern int pad_probing;   /* PlugPAD.c pad_menu_combo_held */

void screenshot_poll(int control, int held)
{
	static char was_held[4];
	int k = control & 3;

	if (pad_probing)   /* the menu asking about its own combination, not a game reading the pad */
		return;

	if (held && !was_held[k])
		shot_due = 1;
	was_held[k] = held != 0;
}

/* Called at each vblank (psxcounters.c). Does nothing unless a request is waiting. */
void screenshot_vblank(void)
{
	if (!shot_due)
		return;
	/* OpenGX: if the renderer could not copy some of the picture into VRAM (no snapshot of
	 * what it drew there), the file would show the game's fill where the picture is. The game
	 * draws again within a few frames and the renderer then keeps what it draws: wait for that,
	 * a few vblanks at most. */
	if (gpuPlugin == OPEN_GX && psxVuw && shot_waited < SHOT_WAIT_VBLANKS) {
		unsigned sx, sy, w, h;
		int rgb24, st[4];

		shot_geometry(&sx, &sy, &w, &h, &rgb24);
		gpu_screenshot_sync(sx, sy, rgb24 ? (3 * w + 1) / 2 + 1 : w, h);
		gpu_screenshot_stats(st);
		if (!shot_waited)
			memcpy(shot_peek, st, sizeof shot_peek);   /* the first look is what the log line shows */
		shot_peeked = 1;
		if (st[2] > 0) {
			shot_waited++;
			return;
		}
	}
	shot_waited_last = shot_waited;
	shot_waited = 0;
	shot_due = 0;
	screenshot_save(NULL, 0);
}
