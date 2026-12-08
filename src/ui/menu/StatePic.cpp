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
}

extern GXTexRegion texCacheRegionS[8];	/* GraphicsGX.cpp: the menu's texture cache region */

enum { PIC_RGB = STATE_PIC_W * STATE_PIC_H * 3, PIC_TEX = STATE_PIC_W * STATE_PIC_H * 2 };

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
	if (any && (s.tex = (u16 *)_mem2_memalign(32, PIC_TEX)) != NULL)
	{
		picToTex(rgb, s.tex);
		DCFlushRange(s.tex, PIC_TEX);
		GX_InitTexObj(&s.obj, s.tex, STATE_PIC_W, STATE_PIC_H, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
		GX_InitTexObjFilterMode(&s.obj, GX_LINEAR, GX_LINEAR);
	}
	_mem2_free(rgb);
}

void statePicDraw(menu::Graphics &gfx, StateSlot &s, int x, int y, int w, int h, bool focus)
{
	if (focus)	/* 3 px in the focus colour: the button's own focused edge shows only 2 px beside a picture */
		menu::glue::fill(gfx, x - 3, y - 3, w + 6, h + 6, (GXColor) {226,150,132,255});
	else
		menu::glue::fill(gfx, x - 1, y - 1, w + 2, h + 2, (GXColor) {120,120,120,255});
	if (!s.tex)
	{
		menu::glue::fill(gfx, x, y, w, h, (GXColor) {24,24,24,255});	/* no picture: an empty frame */
		return;
	}
	GX_InvalidateTexRegion(&texCacheRegionS[0]);			/* the font's region: other texels */
	GX_LoadTexObjPreloaded(&s.obj, &texCacheRegionS[0], GX_TEXMAP0);	/* outside Begin/End */
	gfx.setColor((GXColor) {255,255,255,255});
	gfx.setTEV(GX_MODULATE);
	gfx.enableBlending(true);
	gfx.drawImage(0, x, y, w, h, 0, 1, 0, 1);
}
