/* cover_art_test.c - decoding a cover (JPEG or PNG) into the explorer's RGB5A3 slot, on the host.
 *
 *     cc -std=c11 -O2 -o cover_art_test tests/cover_art_test.c src/features/cover_art/cover_art.c
 *     ./cover_art_test [COVERS_DIR]        (the pack's covers folder: C:/wiistation-lib/cover_pack/covers)
 *
 * With a covers folder: the first JPEG and first PNG of box/ must decode, give a picture that is not
 * one flat colour, and a bigger output (96 x 96) must agree with the 48 x 48 one on the average colour;
 * every cover of a sample of the index decodes. Without it only the rejections are checked.
 * Exit status = the number of failed checks. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "../src/features/cover_art/cover_art.h"

static int failures, checks;

static void check(int ok, const char *what, const char *got)
{
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL: %s (got %s)\n", what, got ? got : "(null)");
	}
}

static uint8_t *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	uint8_t *b;
	long len;
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	b = malloc((size_t)len);
	if (b && fread(b, 1, (size_t)len, f) != (size_t)len) { free(b); b = NULL; }
	fclose(f);
	*n = (size_t)len;
	return b;
}

/* RGB5A3 pixel (opaque form) -> 8 bit channels */
static void px(uint16_t v, int *r, int *g, int *b)
{
	if (v & 0x8000) {
		*r = ((v >> 10) & 31) * 255 / 31; *g = ((v >> 5) & 31) * 255 / 31; *b = (v & 31) * 255 / 31;
	} else {
		*r = ((v >> 8) & 15) * 255 / 15; *g = ((v >> 4) & 15) * 255 / 15; *b = (v & 15) * 255 / 15;
	}
}

static void stats(const uint16_t *t, unsigned n, int mean[3], int *distinct)
{
	long sum[3] = { 0, 0, 0 };
	unsigned i;
	uint16_t first = t[0];
	*distinct = 0;
	for (i = 0; i < n; i++) {
		int r, g, b;
		px(t[i], &r, &g, &b);
		sum[0] += r; sum[1] += g; sum[2] += b;
		if (t[i] != first) (*distinct)++;
	}
	for (i = 0; i < 3; i++) mean[i] = (int)(sum[i] / (long)n);
}

static int decode_file(const char *path, unsigned ow, unsigned oh, uint16_t *out)
{
	size_t n;
	uint8_t *b = slurp(path, &n);
	int ok;
	if (!b) return -1;
	ok = cover_art_decode(b, n, out, ow, oh);
	free(b);
	return ok;
}

static void cover_checks(const char *path, const char *tag)
{
	static uint16_t a[48 * 48], b[96 * 96];
	int ma[3], mb[3], da, db, k, close = 1;
	check(decode_file(path, 48, 48, a) == 1, tag, path);
	check(decode_file(path, 96, 96, b) == 1, tag, path);
	stats(a, 48 * 48, ma, &da);
	stats(b, 96 * 96, mb, &db);
	check(da > 100, "the 48 x 48 picture is not one flat colour", path);
	for (k = 0; k < 3; k++) if (abs(ma[k] - mb[k]) > 6) close = 0;
	check(close, "48 and 96 agree on the average colour", path);
	printf("  %s %s mean %d %d %d, %d differing px\n", tag, path, ma[0], ma[1], ma[2], da);
}

static void be32(uint8_t *p, size_t v)
{
	p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

/* A w x h RGB PNG of rgb, its deflate stream in stored blocks (no compression). stb_image checks neither the
 * CRCs nor the Adler-32, so they stay 0. */
static uint8_t *make_png(const uint8_t *rgb, unsigned w, unsigned h, size_t *len)
{
	size_t row = 1 + 3 * (size_t)w, raw = h * row, z = 2 + raw + 5 * ((raw + 65534) / 65535) + 4, left, at = 0;
	uint8_t *p = calloc(1, 8 + 25 + 12 + z + 12), *q = p, *rows = malloc(raw);
	unsigned y;
	if (!p || !rows) { free(p); free(rows); return NULL; }
	for (y = 0; y < h; y++) {
		rows[y * row] = 0;	/* filter: none */
		memcpy(rows + y * row + 1, rgb + (size_t)y * 3 * w, 3 * (size_t)w);
	}
	memcpy(q, "\x89PNG\r\n\x1a\n", 8); q += 8;
	be32(q, 13); memcpy(q + 4, "IHDR", 4); be32(q + 8, w); be32(q + 12, h);
	q[16] = 8; q[17] = 2;	/* 8 bits, RGB; no interlace */
	q += 25;
	be32(q, z); memcpy(q + 4, "IDAT", 4); q += 8;
	*q++ = 0x78; *q++ = 0x01;	/* zlib header */
	for (left = raw; left; ) {
		size_t n = left > 65535 ? 65535 : left;
		*q++ = left == n;	/* the last block's flag; type 0, stored */
		q[0] = (uint8_t)n; q[1] = (uint8_t)(n >> 8); q[2] = (uint8_t)~n; q[3] = (uint8_t)(~n >> 8); q += 4;
		memcpy(q, rows + at, n); q += n; at += n; left -= n;
	}
	q += 4 + 4;	/* Adler-32, the CRC */
	memcpy(q + 4, "IEND", 4); q += 12;
	free(rows);
	*len = (size_t)(q - p);
	return p;
}

/* The screenshot thumbnail (cover_art_decode_rgb): a w x h picture boxed down to 128 x 96 gives each box's exact
 * average, and the same pixels as cover_art_decode's RGB5A3 at 5 bits. */
static void rgb_checks(unsigned w, unsigned h)
{
	static uint8_t pic[640 * 480 * 3], rgb[128 * 96 * 3];
	static uint16_t tex[128 * 96];
	unsigned x, y, bad = 0, bad5 = 0;
	size_t n;
	uint8_t *png;
	char tag[40];
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			uint8_t *p = pic + ((size_t)y * w + x) * 3;
			p[0] = (uint8_t)(x * 255 / (w - 1)); p[1] = (uint8_t)(y * 255 / (h - 1)); p[2] = (uint8_t)((x * 7) ^ (y * 13));
		}
	snprintf(tag, sizeof tag, "%ux%u", w, h);
	png = make_png(pic, w, h, &n);
	check(png && cover_art_decode_rgb(png, n, rgb, 128, 96) == 1, "a PNG decodes to 128 x 96 RGB", tag);
	check(png && cover_art_decode(png, n, tex, 128, 96) == 1, "the same PNG decodes to RGB5A3", tag);
	for (y = 0; y < 96; y++)
		for (x = 0; x < 128; x++) {
			unsigned x0 = x * w / 128, x1 = (x + 1) * w / 128, y0 = y * h / 96, y1 = (y + 1) * h / 96, sx, sy, c;
			const uint8_t *o = rgb + (y * 128 + x) * 3;
			uint16_t t = tex[((y >> 2) * 32 + (x >> 2)) * 16 + (y & 3) * 4 + (x & 3)];
			for (c = 0; c < 3; c++) {
				unsigned long sum = 0;
				for (sy = y0; sy < y1; sy++)
					for (sx = x0; sx < x1; sx++)
						sum += pic[((size_t)sy * w + sx) * 3 + c];
				bad += o[c] != sum / ((y1 - y0) * (x1 - x0));
			}
			bad5 += t != (uint16_t)(0x8000 | (o[0] >> 3) << 10 | (o[1] >> 3) << 5 | (o[2] >> 3));
		}
	check(bad == 0, "every thumbnail pixel is its box's average", tag);
	check(bad5 == 0, "the thumbnail at 5 bits is cover_art_decode's texture", tag);
	free(png);
}

int main(int argc, char **argv)
{
	static uint16_t out[48 * 48];
	uint8_t junk[64], png_head[16] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R' };
	memset(junk, 0x5a, sizeof junk);

	out[0] = 0x1234;
	check(!cover_art_decode(NULL, 100, out, 48, 48), "no file", "");
	check(!cover_art_decode(junk, sizeof junk, out, 48, 48), "garbage", "");
	check(!cover_art_decode(png_head, sizeof png_head, out, 48, 48), "a PNG header and nothing else", "");
	check(!cover_art_decode(junk, sizeof junk, out, 47, 48), "width not a multiple of 4", "");
	check(!cover_art_decode(junk, sizeof junk, out, 48, 0), "no height", "");
	check(!cover_art_decode(junk, sizeof junk, out, 1024, 48), "output too big", "");
	check(out[0] == 0x1234, "a failed decode leaves the output alone", "");

	rgb_checks(640, 480);	/* screenshots are 256 to 640 wide: 5 x 5 boxes here, boxes of unequal sizes next */
	rgb_checks(368, 240);
	{
		uint8_t rgb[12] = { 7 };
		check(!cover_art_decode_rgb(NULL, 100, rgb, 2, 2), "rgb: no file", "");
		check(!cover_art_decode_rgb(junk, sizeof junk, rgb, 2, 2), "rgb: garbage", "");
		check(!cover_art_decode_rgb(png_head, sizeof png_head, rgb, 2, 2), "rgb: a PNG header and nothing else", "");
		check(!cover_art_decode_rgb(junk, sizeof junk, rgb, 0, 2), "rgb: no width", "");
		check(!cover_art_decode_rgb(junk, sizeof junk, rgb, 513, 2), "rgb: output too big", "");
		check(rgb[0] == 7, "rgb: a failed decode leaves the output alone", "");
	}

	if (argc > 1) {
		char idx[512], line[512], path[600], jpg[600] = "", png[600] = "";
		FILE *f;
		int sampled = 0, ok = 0, rows = 0;
		snprintf(idx, sizeof idx, "%s/index.txt", argv[1]);
		f = fopen(idx, "rb");
		check(f != NULL, "the pack's index.txt is there", idx);
		while (f && fgets(line, sizeof line, f)) {
			char *tab = strchr(line, '\t'), *end;
			size_t l;
			if (!tab) continue;
			end = strchr(tab + 1, '\t');
			if (!end) continue;
			*end = 0;
			l = strlen(tab + 1);
			if (!strcmp(tab + 1, "-") || l < 5) continue;
			rows++;
			snprintf(path, sizeof path, "%s/%s", argv[1], tab + 1);
			if (!strcmp(tab + 1 + l - 4, ".jpg")) {
				if (!jpg[0]) strcpy(jpg, path);
				if ((++sampled % 40) == 0) {	/* about 1 in 40 of the covers */
					int r = decode_file(path, 48, 48, out);
					ok += r == 1;
					if (r != 1) check(0, "a sampled JPEG decodes", path);
				}
			} else if (!strcmp(tab + 1 + l - 4, ".png") && !png[0]) {
				strcpy(png, path);
			}
		}
		if (f) fclose(f);
		(void)rows;
		if (jpg[0]) cover_checks(jpg, "jpg");
		if (png[0]) cover_checks(png, "png");
		check(jpg[0] && png[0], "the pack has both a JPEG and a PNG cover", "");
		printf("  sampled %d JPEG covers, %d decoded\n", sampled / 40, ok);
		check(sampled / 40 > 100 && ok == sampled / 40, "every sampled cover decoded", "");
	}

	printf("cover_art: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;   /* an exit status is taken mod 256: 256 failures would pass */
}
