/* cover_art.h */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "cover_art.h"
#include "../achievements/ach_badge_conv.h"

#ifdef HW_RVL
#include "../../wii/mem2_manager.h"
#define CA_MALLOC(n)		_mem2_malloc((uint32_t)(n))
#define CA_REALLOC(p, n)	_mem2_realloc((p), (uint32_t)(n))
#define CA_FREE(p)		_mem2_free(p)
#else
#define CA_MALLOC(n)		malloc(n)
#define CA_REALLOC(p, n)	realloc((p), (n))
#define CA_FREE(p)		free(p)
#endif

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_FAILURE_STRINGS
#define STBI_MALLOC(n)		CA_MALLOC(n)
#define STBI_REALLOC(p, n)	CA_REALLOC(p, n)
#define STBI_FREE(p)		CA_FREE(p)
#define STB_IMAGE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include "../../../deps/stb/stb_image.h"

#define MAX_SIDE 4096
#define MAX_OUT 512

int cover_art_decode(const uint8_t *file, size_t n, uint16_t *out, unsigned ow, unsigned oh)
{
	int w, h, comp;
	uint8_t *rgba;
	if (!file || !out || n < 16 || n > 0x7fffffffu || !ow || !oh || (ow & 3) || (oh & 3) || ow > MAX_OUT || oh > MAX_OUT)
		return 0;
	if (!stbi_info_from_memory(file, (int)n, &w, &h, &comp) || w < 1 || h < 1 || w > MAX_SIDE || h > MAX_SIDE)
		return 0;
	rgba = stbi_load_from_memory(file, (int)n, &w, &h, &comp, 4);
	if (!rgba)
		return 0;
	ach_rgba_to_rgb5a3_box(rgba, (unsigned)w, (unsigned)h, out, ow, oh);
	stbi_image_free(rgba);
	return 1;
}

int cover_art_decode_rgb(const uint8_t *file, size_t n, uint8_t *rgb, unsigned ow, unsigned oh)
{
	int w, h, comp;
	unsigned x, y, sx, sy, c;
	uint8_t *px;
	if (!file || !rgb || n < 16 || n > 0x7fffffffu || !ow || !oh || ow > MAX_OUT || oh > MAX_OUT)
		return 0;
	if (!stbi_info_from_memory(file, (int)n, &w, &h, &comp) || w < 1 || h < 1 || w > MAX_SIDE || h > MAX_SIDE)
		return 0;
	px = stbi_load_from_memory(file, (int)n, &w, &h, &comp, 3);
	if (!px)
		return 0;
	for (y = 0; y < oh; y++) {	/* each output pixel the average of the box it covers, as ach_rgba_to_rgb5a3_box */
		unsigned y0 = (unsigned)((uint32_t)y * h / oh), y1 = (unsigned)((uint32_t)(y + 1) * h / oh);
		if (y1 <= y0) y1 = y0 + 1;
		for (x = 0; x < ow; x++, rgb += 3) {
			unsigned x0 = (unsigned)((uint32_t)x * w / ow), x1 = (unsigned)((uint32_t)(x + 1) * w / ow);
			uint32_t sum[3] = { 0, 0, 0 }, cnt;
			if (x1 <= x0) x1 = x0 + 1;
			for (sy = y0; sy < y1; sy++)
				for (sx = x0; sx < x1; sx++)
					for (c = 0; c < 3; c++)
						sum[c] += px[((size_t)sy * w + sx) * 3 + c];
			cnt = (uint32_t)(y1 - y0) * (x1 - x0);
			for (c = 0; c < 3; c++)
				rgb[c] = (uint8_t)(sum[c] / cnt);
		}
	}
	stbi_image_free(px);
	return 1;
}

#ifdef HW_RVL
#include "../../wii/ws_file.h"	/* ws_file_read */
#define MAX_FILE (4 * 1024 * 1024)	/* a bigger file is not a cover of ours */
#ifdef EXPLORER_TIMING
#include <ogc/lwp_watchdog.h>
unsigned cover_art_t_read, cover_art_t_dec;	/* the last cover_art_load_buf: time base ticks of the read and the decode */
#endif

static uint8_t *tex;

void cover_art_free(void)
{
	if (tex) _mem2_free(tex);
	tex = NULL;
}

int cover_art_load_buf(const char *path, GXTexObj *out, unsigned ow, unsigned oh, void **buf)
{
	size_t n;
	uint8_t *file, *t;
	int ok;
	*buf = NULL;
#ifdef EXPLORER_TIMING
	unsigned long long q = gettime();
#endif
	/* in pieces: the explorer's cover worker reads while the menu may want the card */
	if (!(file = ws_file_read(path, 17, MAX_FILE, &n, WS_FILE_MEM2 | WS_FILE_CHUNKED))) return 0;
#ifdef EXPLORER_TIMING
	cover_art_t_read = (unsigned)(gettime() - q);
	q = gettime();
#endif
	t = _mem2_memalign(32, ow * oh * 2);
	ok = t && cover_art_decode(file, n, (uint16_t *)t, ow, oh);
	_mem2_free(file);
#ifdef EXPLORER_TIMING
	cover_art_t_dec = (unsigned)(gettime() - q);
#endif
	if (!ok) {
		if (t) _mem2_free(t);
		return 0;
	}
	DCFlushRange(t, ow * oh * 2);
	GX_InitTexObj(out, t, ow, oh, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjFilterMode(out, GX_LINEAR, GX_LINEAR);
	*buf = t;
	return 1;
}

void cover_art_buf_free(void *buf)
{
	if (buf) _mem2_free(buf);
}

int cover_art_load(const char *path, GXTexObj *out, unsigned ow, unsigned oh)
{
	cover_art_free();
	return cover_art_load_buf(path, out, ow, oh, (void **)&tex);
}
#endif
