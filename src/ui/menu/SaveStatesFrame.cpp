/**
 * WiiStation - SaveStatesFrame.cpp
 * The save-state slots as a List page (SaveStatesFrame.h). The page is the engine's titled explorer
 * list (glue::ListView), as the Account page. What this file adds is the pictures: every state file
 * holds a 128 x 96 RGB picture after its header (src/core/misc.c statePicWrite), which is read here
 * and made a GX_TF_RGB5A3 texture in GX's 4 x 4 tile order.
 *
 * Memory: a texture is 128 * 96 * 2 = 24,576 bytes of MEM2, one per slot that has a picture, only
 * while the page is shown (at most 245,760 bytes; freed when the page is left). The file is read
 * through one 36,864-byte MEM2 buffer, freed at once. Nothing is kept in MEM1. The pictures are read
 * one slot per menu frame, the focused one first, so the page opens without waiting for ten files.
**/

#include <cstdio>
#include <cstring>
#include <ctime>
#include <malloc.h>
#include <sys/stat.h>
#include "MenuGlue.h"
#include "MenuContext.h"
#include "MenuEngine.h"	/* before Button.h: its include guard is BUTTON_H, a name the engine uses */
#include "SaveStatesFrame.h"
#include "../libgui/Button.h"
#include "../libgui/IPLFont.h"
#include "../libgui/FocusManager.h"
#include "../libgui/MenuLayout.h"

extern "C" {
int StateSlotInfo(unsigned int slot, unsigned char *rgb, time_t *saved);	/* src/core/misc.c (misc.h) */
#include "../../wii/mem2_manager.h"
#include "../../wii/fileBrowser/recent_list.h"	/* recent_when: "today", "yesterday" or the date */
}

namespace eng = menu::engine;

extern MenuContext *pMenuContext;
extern GXTexRegion texCacheRegionS[8];	/* GraphicsGX.cpp: the menu's texture cache region */

enum { SLOTS = 10, PIC_W = 128, PIC_H = 96, PIC_RGB = PIC_W * PIC_H * 3, PIC_TEX = PIC_W * PIC_H * 2 };
/* The picture in a row (4:3, inside the 34 px row) and the room it takes: the name is pushed right by
 * two list indents (ListItem::depth), so it starts after the picture. */
enum { ROW_PIC_X = 36, ROW_PIC_W = 40, ROW_PIC_H = 30, ROW_PIC_DEPTH = 2 };
/* The focused slot's picture under the list, at the left of the facts strip (STD_FACTS_*) */
enum { BIG_PIC_X = 24, BIG_PIC_Y = 412, BIG_PIC_W = 80, BIG_PIC_H = 60 };

struct StateSlot
{
	bool exists;		/* a state this build can read */
	bool other;			/* a file is there, from another build (Load State asks first) */
	bool read;			/* its picture was looked for */
	u16 *tex;			/* the picture, RGB5A3 (MEM2), or NULL: none, or not read yet */
	GXTexObj obj;
	char text[12];		/* "Slot 3" */
	char note[28];		/* "today 14:05", "Empty" */
	char when[40];		/* the facts line: "Saved today at 14:05" */
};

static StateSlot slots[SLOTS];
static char statesTitle[] = "Save States";
static menu::glue::ListView *ssView;

static void slotFree(StateSlot &s)
{
	if (s.tex)
		_mem2_free(s.tex);
	s.tex = NULL;
	s.read = false;
}

static void slotsFree(void)
{
	for (int i = 0; i < SLOTS; i++)
		slotFree(slots[i]);
}

/* 128 x 96 RGB to RGB5A3 (opaque: 1 rrrrr ggggg bbbbb) in GX's order: 4 x 4 tiles left to right,
 * top to bottom, 32 bytes a tile (the conversion of src/features/achievements/ach_badge_conv.h). */
static void picToTex(const unsigned char *rgb, u16 *out)
{
	for (int y = 0; y < PIC_H; y++)
		for (int x = 0; x < PIC_W; x++)
		{
			const unsigned char *p = rgb + (y * PIC_W + x) * 3;
			out[((y >> 2) * (PIC_W / 4) + (x >> 2)) * 16 + (y & 3) * 4 + (x & 3)] =
				(u16)(0x8000 | (p[0] >> 3) << 10 | (p[1] >> 3) << 5 | (p[2] >> 3));
		}
}

/* The picture of slot i: a texture when the file has one (a state from before 2026-12-07 has zeros
 * there, and gets no picture). */
static void slotReadPicture(int i)
{
	StateSlot &s = slots[i];
	s.read = true;
	if (!s.exists)
		return;
	unsigned char *rgb = (unsigned char *)_mem2_malloc(PIC_RGB);
	if (!rgb)
		return;
	bool any = false;
	if (StateSlotInfo((unsigned)i, rgb, NULL))
		for (int k = 0; k < PIC_RGB && !any; k++)
			any = rgb[k] != 0;
	if (any && (s.tex = (u16 *)_mem2_memalign(32, PIC_TEX)) != NULL)
	{
		picToTex(rgb, s.tex);
		DCFlushRange(s.tex, PIC_TEX);
		GX_InitTexObj(&s.obj, s.tex, PIC_W, PIC_H, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
		GX_InitTexObjFilterMode(&s.obj, GX_LINEAR, GX_LINEAR);
	}
	_mem2_free(rgb);
}

/* What each slot holds (the header and the file's time only: the pictures come later, one a frame) */
static void slotsRead(void)
{
	const long long now = (long long)time(NULL);
	slotsFree();
	for (int i = 0; i < SLOTS; i++)
	{
		StateSlot &s = slots[i];
		time_t t = 0;
		char day[16] = "";
		snprintf(s.text, sizeof s.text, "Slot %d", i);
		const int there = StateSlotInfo((unsigned)i, NULL, &t);
		s.exists = there > 0;
		s.other = there < 0;	/* Load State offers to try it */
		if (s.exists && t)
		{
			struct tm tm;
			gmtime_r(&t, &tm);	/* the console keeps no time zone: recent_when counts UTC days too */
			recent_when((long long)t, now, day, sizeof day);
			snprintf(s.note, sizeof s.note, "%s %02d:%02d", day, tm.tm_hour, tm.tm_min);
			snprintf(s.when, sizeof s.when, "Saved %s at %02d:%02d", day, tm.tm_hour, tm.tm_min);
		}
		else if (s.exists)
		{
			snprintf(s.note, sizeof s.note, "saved");
			snprintf(s.when, sizeof s.when, "Saved (no date on the card)");
		}
		else
		{
			snprintf(s.note, sizeof s.note, s.other ? "other build" : "Empty");
			snprintf(s.when, sizeof s.when, s.other ? "A state from another build" : "Empty: Save State writes here");
		}
	}
}

static void ssItem(void *, int index, eng::ListItem &out)
{
	const StateSlot &s = slots[index];
	out.text = s.text;
	out.note = s.note;
	out.dim = !s.exists && !s.other;
	out.depth = ROW_PIC_DEPTH;	/* the name after the picture */
}

static void ssBack()
{
	slotsFree();
	pMenuContext->setActiveFrame(MenuContext::FRAME_CURRENTROM);
}

static void ssPick(void *, int i)
{
	if (i < 0 || i >= SLOTS)
		return;
	pickStateSlot((unsigned)i);
	ssBack();
}

SaveStatesFrame::SaveStatesFrame()
{
	memset(slots, 0, sizeof slots);
	ssView = new menu::glue::ListView(this, statesTitle, ssItem, ssPick, NULL, ssBack);
}

SaveStatesFrame::~SaveStatesFrame()
{
	slotsFree();
	delete ssView;
	ssView = NULL;
}

void SaveStatesFrame::activateSubmenu(int)
{
	slotsRead();
	ssView->setCount(SLOTS);
	/* the page with the slot in use, focus on it */
	const int cur = (int)currentStateSlot() % SLOTS;
	eng::ListState &st = ssView->list();
	st.top = cur - cur % st.slots;
	st.focus = cur;
	ssView->refresh();
	menu::Focus::getInstance().clearPrimaryFocus();
}

/* the slot of the focused row, or -1 */
static int focusedSlot(void)
{
	for (int k = 0; k < menu::glue::ListView::SLOTS; k++)
		if (ssView->item(k)->getFocus())
			return ssView->top() + k;
	return -1;
}

static void drawPic(menu::Graphics &gfx, StateSlot &s, int x, int y, int w, int h)
{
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

void SaveStatesFrame::drawChildren(menu::Graphics &gfx)
{
	if (!isVisible())
		return;
	ssView->update();
	const int focus = focusedSlot();
	/* one picture a frame, the focused slot's first */
	if (focus >= 0 && !slots[focus].read)
		slotReadPicture(focus);
	else
		for (int i = 0; i < SLOTS; i++)
			if (!slots[i].read) { slotReadPicture(i); break; }

	Frame::drawChildren(gfx);
	ssView->drawOverlay(gfx);

	const eng::Layout &lay = ssView->laid();
	for (int k = 0; k < menu::glue::ListView::SLOTS; k++)
	{
		const int i = ssView->top() + k;
		if (lay.listItem[k] < 0 || i >= SLOTS || !slots[i].exists)
			continue;
		const eng::Control &c = lay.c[lay.listItem[k]];
		drawPic(gfx, slots[i], ROW_PIC_X, (int)c.rect.y + ((int)c.rect.h - ROW_PIC_H) / 2, ROW_PIC_W, ROW_PIC_H);
	}

	if (focus >= 0 && focus < SLOTS)
	{	/* the facts strip: the focused slot larger, its number and when it was saved */
		StateSlot &s = slots[focus];
		const int tx = BIG_PIC_X + (s.exists ? BIG_PIC_W + 14 : 0);
		if (s.exists)
			drawPic(gfx, s, BIG_PIC_X, BIG_PIC_Y, BIG_PIC_W, BIG_PIC_H);
		menu::IplFont &font = menu::IplFont::getInstance();
		font.drawInit((GXColor) {255,255,255,255});
		font.drawString(tx, BIG_PIC_Y + 6, s.text, 0.8f, false);
		font.drawInit((GXColor) {200,200,200,255});
		font.drawString(tx, BIG_PIC_Y + 34, s.when, 0.65f, false);
	}
}
