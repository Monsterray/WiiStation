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
#include "MenuPageView.h"
#include "MenuContext.h"
#include "MenuEngine.h"	/* before Button.h: its include guard is BUTTON_H, a name the engine uses */
#include "SaveStatesFrame.h"
#include "RomInfo.h"	/* romInfoTitle: the game's name in the facts */
#include "../libgui/Button.h"
#include "../libgui/IPLFont.h"
#include "../libgui/FocusManager.h"
#include "../libgui/MenuLayout.h"

extern "C" {
int StateSlotInfo(unsigned int slot, unsigned char *rgb, time_t *saved);	/* src/core/misc.c (misc.h) */
#include "../../wii/mem2_manager.h"
#include "../../wii/fileBrowser/recent_list.h"	/* recent_when: "today", "yesterday" or the date */
extern char CdromId[10];	/* the disc's ID: the state files are named by it (misc.c stateFilename) */
}

namespace eng = menu::engine;

extern MenuContext *pMenuContext;
extern GXTexRegion texCacheRegionS[8];	/* GraphicsGX.cpp: the menu's texture cache region */
extern "C" void SysPrintf(const char *fmt, ...);
void Func_LoadState();	/* CurrentRomFrame.cpp: Load State and Save State on the picked slot, with their messages */
void Func_SaveState();

enum { SLOTS = 10, PIC_W = 128, PIC_H = 96, PIC_RGB = PIC_W * PIC_H * 3, PIC_TEX = PIC_W * PIC_H * 2 };
/* The focused slot's picture in the facts strip: the cover's place (STD_COVER_*), its full width, 4:3 */
enum { FACTS_PIC_H = STD_COVER_W * 3 / 4 };

struct StateSlot
{
	bool exists;		/* a state this build can read */
	bool other;			/* a file is there, from another build (Load State asks first) */
	bool read;			/* its picture was looked for */
	u16 *tex;			/* the picture, RGB5A3 (MEM2), or NULL: none, or not read yet */
	GXTexObj obj;
	char text[12];		/* "Slot 3" */
	char note[28];		/* "today 14:05", "Empty": the row's note and the facts' Saved */
};

static StateSlot slots[SLOTS];
/* The facts strip's texts for slot focus (-1: none made; slotsRead clears it) */
enum { FACT_LEN = 128 };
static struct { int focus; char title[FACT_LEN], val[3][FACT_LEN]; } ssFacts = { -1, "", {""} };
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
	ssFacts.focus = -1;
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
		}
		else if (s.exists)
			snprintf(s.note, sizeof s.note, "saved");
		else
			snprintf(s.note, sizeof s.note, s.other ? "other build" : "Empty");
	}
}

static void ssItem(void *, int index, eng::ListItem &out)
{
	const StateSlot &s = slots[index];
	out.text = s.text;
	out.note = s.note;
	out.dim = !s.exists && !s.other;
	out.pic = true;	/* every row: the names line up; an empty slot's box stays empty (ssRowPic) */
}

static void drawPic(menu::Graphics &gfx, StateSlot &s, int x, int y, int w, int h);

/* A row's picture box (ListItem::pic): the slot's picture, nothing for an empty slot */
static void ssRowPic(void *, int index, menu::Graphics &gfx, int x, int y, int w, int h)
{
	if (index >= 0 && index < SLOTS && slots[index].exists)
		drawPic(gfx, slots[index], x, y, w, h);
}

static void ssBack()
{
	slotsFree();
	pMenuContext->setActiveFrame(MenuContext::FRAME_CURRENTROM);
}

static SaveStatesFrame *ssFrame;
static void slotOpen(int i);

/* A on a slot: an empty one gets the game saved into it (picked first, as Save State), and the list shows it;
 * a filled one (or a file from another build) opens the slot view (Q82) */
static void ssPick(void *, int i)
{
	if (i < 0 || i >= SLOTS)
		return;
	if (slots[i].exists || slots[i].other)
	{
		slotOpen(i);
		return;
	}
	pickStateSlot((unsigned)i);
	Func_SaveState();
	ssFrame->activateSubmenu(0);	/* read again: the new picture and time, focus on the slot */
}

SaveStatesFrame::SaveStatesFrame()
{
	memset(slots, 0, sizeof slots);
	ssFrame = this;
	ssView = new menu::glue::ListView(this, statesTitle, ssItem, ssPick, NULL, ssBack);
	ssView->setPicture(ssRowPic);
}

SaveStatesFrame::~SaveStatesFrame()
{
	slotsFree();
	delete ssView;
	ssView = NULL;
}

static int viewSlot = -1;		/* the slot the slot view shows */

void SaveStatesFrame::activateSubmenu(int submenu)
{
	const bool back = submenu == SUBMENU_BACK && viewSlot >= 0;
	if (!back)
		slotsRead();
	ssView->setCount(SLOTS);
	/* the page with the slot in use (or the one just viewed), focus on it */
	const int cur = back ? viewSlot : (int)currentStateSlot() % SLOTS;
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

static void drawFacts(menu::Graphics &gfx, int focus);

void SaveStatesFrame::turn(int dir) { ssView->turn(dir); }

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
	ssView->drawOverlay(gfx);	/* the rows' pictures too (ssRowPic) */
	drawFacts(gfx, focus);
}

/* The facts strip under the list (the engine's STD_FACTS_*, as the explorer's): the focused slot's
 * picture in the cover's place, its name as the title, then Saved, Game and Disc ID in one column, so a
 * value may take the strip's whole width (factsLayout(b, 1), Q84).
 * The texts of slot focus are cut to fit once when the focus changes (glue::FactsText). */
static void factsMake(const eng::FactsBox &b, int focus)
{
	const eng::Metrics &m = menu::glue::METRICS;
	const StateSlot &s = slots[focus];
	char id[sizeof CdromId + 1], game[FACT_LEN];
	snprintf(id, sizeof id, "%s", CdromId);
	romInfoTitle(game, sizeof game);	/* "Final Fantasy IX (Disc 1)": the file name less its tags */
	/* TODO(cheats): a fourth fact, "Cheats", when the state carries the CHT1 mark (misc.c stateExtWrite) */
	const char *vals[] = { s.note, game, id };
	const float tScale = (float)STD_FACTS_TITLE_PX / 24.0f, scale = (float)STD_FACTS_PX / 24.0f;
	char buf[128];
	snprintf(ssFacts.title, FACT_LEN, "%s", eng::fitText(m, s.text, tScale, b.titleRoom, buf, sizeof buf));
	for (int c = 0; c < 3; c++)
		snprintf(ssFacts.val[c], FACT_LEN, "%s", eng::fitText(m, vals[c], scale, b.cell[c].valRoom, buf, sizeof buf));
	ssFacts.focus = focus;
}

static void drawFacts(menu::Graphics &gfx, int focus)
{
	eng::FactsBox b;
	eng::factsLayout(b, 1);
	menu::glue::factsPanel(gfx, b);
	if (focus < 0 || focus >= SLOTS)
		return;
	StateSlot &s = slots[focus];
	if (s.exists)	/* 4:3 in the cover's square, before the text: drawInit sets the font's texture again */
		drawPic(gfx, s, STD_COVER_X, STD_COVER_Y + (STD_COVER_H - FACTS_PIC_H) / 2, STD_COVER_W, FACTS_PIC_H);
	if (ssFacts.focus != focus)
		factsMake(b, focus);
	static const char *keys[] = { "Saved", "Game", "Disc ID" };
	menu::glue::FactsText t;
	memset(&t, 0, sizeof t);
	t.title = ssFacts.title;
	for (int c = 0; c < 3; c++)
	{
		t.key[c] = keys[c];
		t.val[c] = ssFacts.val[c];
	}
	menu::glue::factsText(b, t);
}

/*  The slot view (StateSlotFrame, Q82): a filled slot opened from the list  */

static menu::glue::PageView *vview;
static eng::Page vpage;
static eng::Row vrow;
static eng::ActionButton vacts[3];
static char vTitle[16];
static eng::ShotText vtext;
enum { ACT_LOAD, ACT_SAVE, ACT_BACK };

static void slotViewBack()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_SAVESTATES, SaveStatesFrame::SUBMENU_BACK);
}

static void slotAct(void *, int, int slot)
{
	const int i = viewSlot;
	switch (slot)
	{
	case ACT_LOAD:		/* Load State on this slot (it asks first for a file from another build), then Current ISO */
		pickStateSlot((unsigned)i);
		Func_LoadState();
		ssBack();
		break;
	case ACT_SAVE:		/* Save State over it, then the list read again with its new picture */
		pickStateSlot((unsigned)i);
		Func_SaveState();
		pMenuContext->setActiveFrame(MenuContext::FRAME_SAVESTATES, 0);
		break;
	default:
		slotViewBack();
		break;
	}
}

static void slotOpen(int i)
{
	viewSlot = i;
	StateSlot &s = slots[i];
	if (!s.read)
		slotReadPicture(i);
	snprintf(vTitle, sizeof vTitle, "%s", s.text);

	/* the facts, made once: when it was saved, the game, the disc ID */
	char id[sizeof CdromId + 1], game[FACT_LEN];
	snprintf(id, sizeof id, "%s", CdromId);
	romInfoTitle(game, sizeof game);
	static const char *const keys[] = { "Saved:", "Game:", "Disc ID:" };
	const char *vals[] = { s.note, game, id };
	eng::ShotBox b;
	eng::shotLayout(b);
	eng::shotLines(menu::glue::METRICS, b, keys, vals, 3, vtext);

	memset(&vrow, 0, sizeof vrow);
	memset(vacts, 0, sizeof vacts);
	vacts[ACT_LOAD].text = "Load";
	vacts[ACT_SAVE].text = "Save over it";
	vacts[ACT_BACK].text = "Back";
	vrow.kind = eng::ROW_BUTTONS;
	vrow.count = 3;
	vrow.actions = vacts;
	memset(&vpage, 0, sizeof vpage);
	vpage.title = vTitle;
	vpage.rows = &vrow;
	vpage.nRows = 1;
	vpage.rowY0 = (float)STD_SHOT_BTN_Y;	/* under the picture's panel */
	vpage.logo = eng::LOGO_SPOT_BOTTOM;
	vpage.focus = eng::FOCUS_ROWS;
	vpage.standard = eng::DENSITY_REGULAR;

	pMenuContext->setActiveFrame(MenuContext::FRAME_STATESLOT);
	vview->hideAll();
	if (!vview->show(vpage, false))
		SysPrintf("StateSlotFrame: the page does not fit the menu engine\n");
	pMenuContext->getFrame(MenuContext::FRAME_STATESLOT)->setDefaultFocus(vview->startButton());
	menu::Focus::getInstance().clearPrimaryFocus();
}

StateSlotFrame::StateSlotFrame()
{
	vview = new menu::glue::PageView(this, slotAct, NULL, slotViewBack, "Slot");
	setBackFunc(slotViewBack);
	setEnabled(true);
}

StateSlotFrame::~StateSlotFrame()
{
	delete vview;
	vview = NULL;
}

int StateSlotFrame::logoSpot() const { return eng::LOGO_SPOT_BOTTOM; }

void StateSlotFrame::drawChildren(menu::Graphics &gfx)
{
	if (!isVisible())
		return;
	vview->update(vpage);
	Frame::drawChildren(gfx);
	eng::ShotBox b;
	eng::shotLayout(b);
	menu::glue::shotPanel(gfx, b);
	if (viewSlot >= 0 && viewSlot < SLOTS)
		drawPic(gfx, slots[viewSlot], b.picX, b.picY, b.picW, b.picH);	/* before the text: drawInit sets the font again */
	menu::glue::shotText(b, vtext);
}
