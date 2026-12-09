/**
 * WiiStation - StatePic.cpp
 * A save-state slot's facts and picture for the menu (StatePic.h). Moved out of SaveStatesFrame.cpp so the
 * Save States list and Current ISO share it.
**/

#include <cstdio>
#include <ctime>
#include "StatePic.h"
#include "MenuGlue.h"	/* glue::fill */
#include "../libgui/GraphicsGX.h"

extern "C" {
int StateSlotInfo(unsigned int slot, unsigned char *rgb, time_t *saved);	/* src/core/misc.c (misc.h) */
#include "../../wii/mem2_manager.h"
#include "../../wii/fileBrowser/recent_list.h"	/* recent_when: "today", "yesterday" or the date */
#include "../../wii/screenshot.h"	/* screenshot_thumb_load, screenshot_thumbs: the thumbnail pack */
}

extern GXTexRegion texCacheRegionS[8];	/* GraphicsGX.cpp: the menu's texture cache region */

enum { PIC_RGB = STATE_PIC_W * STATE_PIC_H * 3, PIC_TEX = STATE_PIC_W * STATE_PIC_H * 2 };
static_assert(PIC_RGB == SHOT_THUMB_BYTES, "a screenshot's thumbnail is a state picture");

void statePicFree(StateSlot &s)
{
	if (s.tex)
		_mem2_free(s.tex);
	s.tex = NULL;
	s.read = false;
}

void statePicInfo(StateSlot &s, int slot, long long now)
{
	time_t t = 0;
	char day[16] = "";
	statePicFree(s);
	snprintf(s.text, sizeof s.text, "Slot %d", slot);
	const int there = StateSlotInfo((unsigned)slot, NULL, &t);
	s.exists = there > 0;
	s.other = there < 0;	/* Load State offers to try it */
	if (s.exists && t)
	{
		struct tm tm;
		gmtime_r(&t, &tm);	/* the console keeps no time zone: recent_when counts UTC days too */
		recent_when((long long)t, now, day, sizeof day);
		snprintf(s.note, sizeof s.note, "%s %02d:%02d", day, tm.tm_hour, tm.tm_min);
	}
	else if (s.exists)
		snprintf(s.note, sizeof s.note, "saved");
	else
		snprintf(s.note, sizeof s.note, s.other ? "other build" : "Empty");
}

/* 128 x 96 RGB to RGB5A3 (opaque: 1 rrrrr ggggg bbbbb) in GX's order: 4 x 4 tiles left to right,
 * top to bottom, 32 bytes a tile (the conversion of src/features/achievements/ach_badge_conv.h). */
static void picToTex(const unsigned char *rgb, u16 *out)
{
	for (int y = 0; y < STATE_PIC_H; y++)
		for (int x = 0; x < STATE_PIC_W; x++)
		{
			const unsigned char *p = rgb + (y * STATE_PIC_W + x) * 3;
			out[((y >> 2) * (STATE_PIC_W / 4) + (x >> 2)) * 16 + (y & 3) * 4 + (x & 3)] =
				(u16)(0x8000 | (p[0] >> 3) << 10 | (p[1] >> 3) << 5 | (p[2] >> 3));
		}
}

/* rgb (128 x 96) as s's texture. false: no memory */
static bool rgbToSlot(StateSlot &s, const unsigned char *rgb)
{
	if ((s.tex = (u16 *)_mem2_memalign(32, PIC_TEX)) == NULL)
		return false;
	picToTex(rgb, s.tex);
	DCFlushRange(s.tex, PIC_TEX);
	GX_InitTexObj(&s.obj, s.tex, STATE_PIC_W, STATE_PIC_H, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjFilterMode(&s.obj, GX_LINEAR, GX_LINEAR);
	return true;
}

void statePicLoad(StateSlot &s, int slot)
{
	s.read = true;
	if (!s.exists)
		return;
	unsigned char *rgb = (unsigned char *)_mem2_malloc(PIC_RGB);
	if (!rgb)
		return;
	bool any = false;
	if (StateSlotInfo((unsigned)slot, rgb, NULL))
		for (int k = 0; k < PIC_RGB && !any; k++)
			any = rgb[k] != 0;
	if (any)
		rgbToSlot(s, rgb);
	_mem2_free(rgb);
}

int shotPicLoad(StateSlot &s, const char *path)
{
	statePicFree(s);
	s.read = true;
	unsigned char *rgb = (unsigned char *)_mem2_malloc(PIC_RGB);
	if (!rgb)
		return 0;
	int got = screenshot_thumb_load(path, rgb);
	if (got && !rgbToSlot(s, rgb))
		got = 0;
	_mem2_free(rgb);
	return got;
}

int shotPicLoadPage(StateSlot *s, const char *id, const unsigned short *nums, int n, unsigned char *how)
{
	enum { PAGE_MAX = 64 };
	unsigned char *pic[PAGE_MAX] = {}, hw[PAGE_MAX] = {};
	int got = 0;
	if (n < 1 || n > PAGE_MAX)
		return 0;
	for (int i = 0; i < n; i++)
	{
		statePicFree(s[i]);
		s[i].read = true;
		if (how)
			how[i] = 0;
	}
	unsigned char *buf = (unsigned char *)_mem2_memalign(32, (size_t)n * PIC_RGB);	/* aligned: the card reads into it */
	if (!buf)
		return 0;
	screenshot_thumbs(id, nums, n, buf, pic, hw);
	for (int i = 0; i < n; i++)
		if (pic[i] && rgbToSlot(s[i], pic[i]))
		{
			got++;
			if (how)
				how[i] = hw[i];
		}
	_mem2_free(buf);
	return got;
}

void statePicDraw(menu::Graphics &gfx, StateSlot &s, int x, int y, int w, int h)
{
	menu::glue::fill(gfx, x - 1, y - 1, w + 2, h + 2, MC_MID_GRAY);
	if (!s.tex)
	{
		menu::glue::fill(gfx, x, y, w, h, MC_EMPTY_BOX);	/* no picture: an empty frame */
		return;
	}
	GX_InvalidateTexRegion(&texCacheRegionS[0]);			/* the font's region: other texels */
	GX_LoadTexObjPreloaded(&s.obj, &texCacheRegionS[0], GX_TEXMAP0);	/* outside Begin/End */
	gfx.setColor(MC_WHITE);
	gfx.setTEV(GX_MODULATE);
	gfx.enableBlending(true);
	gfx.drawImage(0, x, y, w, h, 0, 1, 0, 1);
}

#ifdef PERF_PROF
/* The probe "shotbench <vblank>" (input script, debug builds; perf_prof.c calls it once): how long a page of
 * the screenshot grid (MENU_PLAN 3.4, 12 tiles of 128 x 96) takes to load, for the running game (CdromId).
 * perf.log "shotbench:" lines: the list from the thumbnail pack (made from one folder listing when there is none),
 * a page through shotPicLoadPage twice (pass 1 makes the records the pack lacks, pass 2 reads them), the same 12
 * one by one through shotPicLoad (an open of the pack each), a list with rescan (the folder listed again), then
 * each PNG read, decoded and boxed down to a 128 x 96 texture as cover_art_load_buf does it (the way without a
 * pack). */
#include <sys/stat.h>
#include <ogc/lwp_watchdog.h>	/* gettime, diff_ticks, ticks_to_microsecs */
extern "C" {
#include "../../wii/ws_paths.h"
#include "../../wii/ws_file.h"
#include "../../wii/perf_prof.h"
#include "../../features/cover_art/cover_art.h"
extern char CdromId[10];
extern int autoinput_shotbench_fresh;	/* PadWiiSX.c: "shotbench <vblank> fresh" */
}

enum { BENCH_N = 12 };

static unsigned long long benchUs(u64 t0, u64 t1) { return ticks_to_microsecs(diff_ticks(t0, t1)); }

extern "C" void shot_bench(void)
{
	FILE *lf = perf_log_open();
	if (!lf)
		return;
	const char *id = CdromId[0] ? CdromId : "noid";
	char pak[128];
	struct stat st;
	const bool named = ws_pathf(pak, sizeof pak, WS_SCREENSHOT_THUMBS "/%s.pak", id);
	if (named && autoinput_shotbench_fresh)	/* "shotbench <vblank> fresh": made from the PNGs again */
		remove(pak);
	const bool had = named && !stat(pak, &st);
	unsigned short nums[BENCH_N];
	u64 t0 = gettime();
	const int k = screenshot_list(id, nums, BENCH_N, 0);
	fprintf(lf, "shotbench: list id=%s page=%d fresh=%d pack_before=%d us=%llu (from the pack; no pack: one folder listing)\n",
	        id, k, autoinput_shotbench_fresh, had ? (int)st.st_size : -1, benchUs(t0, gettime()));

	/* The grid's path (shotPicLoadPage), twice: pass 1 makes the records the pack lacks (how=2), pass 2 reads them
	 * (how=1). The 12 textures stay until the pass ends, as a page does. */
	for (int pass = 1; pass <= 2; pass++)
	{
		StateSlot tile[BENCH_N] = {};
		unsigned char how[BENCH_N] = {};
		u64 a = gettime();
		const int got = shotPicLoadPage(tile, id, nums, k, how);
		const unsigned long long us = benchUs(a, gettime());
		int made = 0, read = 0;
		for (int i = 0; i < k; i++)
			made += how[i] == 2, read += how[i] == 1;
		for (int i = 0; i < k; i++)
			statePicFree(tile[i]);
		fprintf(lf, "shotbench: page pass=%d n=%d got=%d read=%d made=%d us=%llu\n", pass, k, got, read, made, us);
	}
	{	/* one at a time, as shotPicLoad: an open of the pack per tile */
		StateSlot tile[BENCH_N] = {};
		unsigned long long sum = 0, lo = ~0ULL, hi = 0;
		int read = 0;
		for (int i = 0; i < k; i++)
		{
			char path[128];
			ws_pathf(path, sizeof path, WS_SCREENSHOTS "/%s_%u.png", id, (unsigned)nums[i]);
			u64 a = gettime();
			read += shotPicLoad(tile[i], path) == 1;
			const unsigned long long us = benchUs(a, gettime());
			sum += us;
			if (us < lo) lo = us;
			if (us > hi) hi = us;
		}
		for (int i = 0; i < k; i++)
			statePicFree(tile[i]);
		fprintf(lf, "shotbench: single n=%d read=%d us=%llu min_us=%llu max_us=%llu\n", k, read, sum, k ? lo : 0, hi);
	}
	t0 = gettime();
	const int k2 = screenshot_list(id, nums, BENCH_N, 1);
	fprintf(lf, "shotbench: list rescan page=%d us=%llu (one readdir of the folder, no stat) pack_bytes=%d\n", k2,
	        benchUs(t0, gettime()), named && !stat(pak, &st) ? (int)st.st_size : -1);

	/* Before (today's path): the PNG read, decoded by stb_image and boxed down to RGB5A3 (cover_art_load_buf) */
	void *tex[BENCH_N] = {};
	unsigned long long sum = 0, lo = ~0ULL, hi = 0, rsum = 0;
	for (int i = 0; i < k; i++)
	{
		char path[128];
		size_t len = 0;
		GXTexObj obj;
		ws_pathf(path, sizeof path, WS_SCREENSHOTS "/%s_%u.png", id, (unsigned)nums[i]);
		u64 a = gettime();
		uint8_t *file = (uint8_t *)ws_file_read(path, 17, 4 * 1024 * 1024, &len, WS_FILE_MEM2);
		u64 b = gettime();
		int ok = 0;
		if (file && (tex[i] = _mem2_memalign(32, PIC_TEX)) != NULL &&
		    cover_art_decode(file, len, (uint16_t *)tex[i], STATE_PIC_W, STATE_PIC_H))
		{
			DCFlushRange(tex[i], PIC_TEX);
			GX_InitTexObj(&obj, tex[i], STATE_PIC_W, STATE_PIC_H, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
			GX_InitTexObjFilterMode(&obj, GX_LINEAR, GX_LINEAR);
			ok = 1;
		}
		if (file)
			_mem2_free(file);
		u64 c = gettime();
		const unsigned long long us = benchUs(a, c);
		sum += us;
		rsum += benchUs(a, b);
		if (us < lo) lo = us;
		if (us > hi) hi = us;
		fprintf(lf, "shotbench: png %2d %s_%u ok=%d bytes=%u read_us=%llu decode_us=%llu us=%llu\n", i, id,
		        (unsigned)nums[i], ok, (unsigned)len, benchUs(a, b), benchUs(b, c), us);
	}
	for (int i = 0; i < k; i++)
		if (tex[i])
			_mem2_free(tex[i]);
	fprintf(lf, "shotbench: png total n=%d us=%llu read_us=%llu min_us=%llu max_us=%llu\n", k, sum, rsum,
	        k ? lo : 0, hi);
	perf_log_close(lf);
}
#endif
