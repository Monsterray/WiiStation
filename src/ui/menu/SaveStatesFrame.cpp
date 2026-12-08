/**
 * WiiStation - SaveStatesFrame.cpp
 * The save-state slots as a List page (SaveStatesFrame.h). The page is the engine's titled explorer
 * list (glue::ListView), as the Account page. What this file adds is the pictures (StatePic.h).
 *
 * Memory: a texture is 128 * 96 * 2 = 24,576 bytes of MEM2, one per slot that has a picture, only
 * while the page is shown (at most 245,760 bytes; freed when the page is left). The pictures are read
 * one slot per menu frame, the focused one first, so the page opens without waiting for ten files.
**/

#include <cstdio>
#include <cstring>
#include <ctime>
#include "MenuGlue.h"
#include "MenuPageView.h"
#include "MenuContext.h"
#include "MenuEngine.h"	/* before Button.h: its include guard is BUTTON_H, a name the engine uses */
#include "SaveStatesFrame.h"
#include "StatePic.h"
#include "RomInfo.h"	/* romInfoTitle: the game's name in the facts */
#include "../libgui/Button.h"
#include "../libgui/IPLFont.h"
#include "../libgui/FocusManager.h"
#include "../libgui/MenuLayout.h"
#include "../libgui/MessageBox.h"

extern "C" {
extern char CdromId[10];	/* the disc's ID: the state files are named by it (misc.c stateFilename) */
int StateDelete(unsigned int slot);	/* misc.c (misc.h): 1 when the slot's file was removed */
}

namespace eng = menu::engine;

extern MenuContext *pMenuContext;
extern "C" void SysPrintf(const char *fmt, ...);
void Func_LoadState();	/* CurrentRomFrame.cpp: Load State and Save State on the picked slot, with their messages */
void Func_SaveState();

enum { SLOTS = 10 };
/* The focused slot's picture in the facts strip: the cover's place (STD_COVER_*), its full width, 4:3 */
enum { FACTS_PIC_H = STD_COVER_W * 3 / 4 };

static StateSlot slots[SLOTS];
/* The facts strip's texts for slot focus (-1: none made; slotsRead clears it) */
enum { FACT_LEN = 128 };
static struct { int focus; char title[FACT_LEN], val[3][FACT_LEN]; } ssFacts = { -1, "", {""} };
static char statesTitle[] = "Save States";
static menu::glue::ListView *ssView;

static void slotsFree(void)
{
	for (int i = 0; i < SLOTS; i++)
		statePicFree(slots[i]);
}

static void slotReadPicture(int i) { statePicLoad(slots[i], i); }

/* What each slot holds (the header and the file's time only: the pictures come later, one a frame) */
static void slotsRead(void)
{
	const long long now = (long long)time(NULL);
	ssFacts.focus = -1;
	for (int i = 0; i < SLOTS; i++)
		statePicInfo(slots[i], i, now);
}

static void ssItem(void *, int index, eng::ListItem &out)
{
	const StateSlot &s = slots[index];
	out.text = s.text;
	out.note = s.note;
	out.dim = !s.exists && !s.other;
	out.pic = true;	/* every row: the names line up; an empty slot's box stays empty (ssRowPic) */
}

/* A row's picture box (ListItem::pic): the slot's picture, nothing for an empty slot */
static void ssRowPic(void *, int index, menu::Graphics &gfx, int x, int y, int w, int h)
{
	if (index >= 0 && index < SLOTS && slots[index].exists)
		statePicDraw(gfx,slots[index], x, y, w, h);
}

static void ssBack()
{
	slotsFree();
	pMenuContext->setActiveFrame(MenuContext::FRAME_CURRENTROM);
}

static SaveStatesFrame *ssFrame;
static void slotOpen(int i);
static bool viewFromCur;	/* the slot view was opened from Current ISO's picture: B and Save State here go back there */

/* A on a slot: an empty one gets the game saved into it (picked first, as Save State), and the list shows it;
 * a filled one (or a file from another build) opens the slot view (Q82) */
static void ssPick(void *, int i)
{
	if (i < 0 || i >= SLOTS)
		return;
	if (slots[i].exists || slots[i].other)
	{
		viewFromCur = false;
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
		statePicDraw(gfx,s, STD_COVER_X, STD_COVER_Y + (STD_COVER_H - FACTS_PIC_H) / 2, STD_COVER_W, FACTS_PIC_H);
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

/*  The slot view (StateSlotFrame, Q82, MENU_PLAN 3.4 page 3): a slot opened from the list, or from Current ISO's
 *  picture. No page title: the slot's name heads the facts in the panel (Monty, 2026-12-08), so the panel starts
 *  at the top. A filled slot (or a file from another build) has Load State and Save State here on one row and
 *  Delete on the row under it; an empty one Save State here only. No Back button: B leaves, as on every page.
 *  Turn steps the slot (9 and 0 wrap); B goes back where it came from.  */

static menu::glue::PageView *vview;
static eng::Page vpage;
enum { ACT_LOAD, ACT_SAVE, ACT_DELETE, ACTS };
enum { VROWS = 2, VSLOTS = 2 };
static eng::Row vrows[VROWS];
static eng::ActionButton vacts[VROWS][VSLOTS];
static int vActOf[VROWS][VSLOTS];	/* the action of each button (the empty form has fewer) */
static int vRows, vCount[VROWS];	/* rows now, and buttons in each */
static char vTitle[16];
static eng::ShotText vtext;
static const char *const ACT_TEXT[ACTS] = { "Load State", "Save State here", "Delete" };

static void slotViewBack()
{
	if (viewFromCur)
		ssBack();
	else
		pMenuContext->setActiveFrame(MenuContext::FRAME_SAVESTATES, SaveStatesFrame::SUBMENU_BACK);
}

/* Lays the view out for viewSlot as slots[viewSlot] says (the frame is already the active one). Focus goes to
 * the button of action act when the form has it (Turn and Delete keep their place), else to the first. */
static void slotShow(int act)
{
	const int i = viewSlot;
	StateSlot &s = slots[i];
	if (!s.read)
		slotReadPicture(i);
	ssFacts.focus = -1;	/* the list's facts are made again on return: a Delete or a Turn may have read slots[] anew */
	snprintf(vTitle, sizeof vTitle, "%s", s.text);

	/* the facts: when it was saved ("Empty"), the game, the disc ID */
	char id[sizeof CdromId + 1], game[FACT_LEN];
	snprintf(id, sizeof id, "%s", CdromId);
	romInfoTitle(game, sizeof game);
	static const char *const keys[] = { "Saved:", "Game:", "Disc ID:" };
	const char *vals[] = { s.note, game, id };
	eng::ShotBox b;
	eng::shotLayout(b);
	eng::shotLines(menu::glue::METRICS, b, keys, vals, 3, vtext);
	vtext.title = vTitle;

	/* the rows: Load State + Save State here, then Delete; an empty slot: Save State here */
	static const int FILLED[VROWS][VSLOTS] = { { ACT_LOAD, ACT_SAVE }, { ACT_DELETE, -1 } }, EMPTY[VROWS][VSLOTS] = { { ACT_SAVE, -1 }, { -1, -1 } };
	const bool filled = s.exists || s.other;
	const int (*ids)[VSLOTS] = filled ? FILLED : EMPTY;
	int focusRow = 0, focusSlot = 0;
	memset(vrows, 0, sizeof vrows);
	memset(vacts, 0, sizeof vacts);
	vRows = 0;
	for (int r = 0; r < VROWS; r++)
	{
		vCount[r] = 0;
		for (int k = 0; k < VSLOTS && ids[r][k] >= 0; k++)
		{
			vActOf[r][k] = ids[r][k];
			vacts[r][k].text = ACT_TEXT[ids[r][k]];
			if (ids[r][k] == act)
			{
				focusRow = r;
				focusSlot = k;
			}
			vCount[r]++;
		}
		if (vCount[r])
		{
			vrows[r].kind = eng::ROW_BUTTONS;
			vrows[r].count = vCount[r];
			vrows[r].actions = vacts[r];
			vRows = r + 1;
		}
	}
	memset(&vpage, 0, sizeof vpage);
	vpage.title = NULL;					/* the slot's name is the panel's heading */
	vpage.rows = vrows;
	vpage.nRows = vRows;
	vpage.rowY0 = (float)STD_SHOT_BTN_Y;	/* under the picture's panel */
	vpage.logo = eng::LOGO_SPOT_BOTTOM;
	vpage.focus = eng::FOCUS_ROWS;
	vpage.standard = eng::DENSITY_REGULAR;

	vview->hideAll();
	if (!vview->show(vpage, false))
		SysPrintf("StateSlotFrame: the page does not fit the menu engine\n");
	pMenuContext->getFrame(MenuContext::FRAME_STATESLOT)->setDefaultFocus(vview->slotButton(focusRow, focusSlot));
	menu::Focus::getInstance().clearPrimaryFocus();
}

/* The action of the focused button, or -1 */
static int focusedAct(void)
{
	for (int r = 0; r < vRows; r++)
		for (int k = 0; k < vCount[r]; k++)
			if (vview->slotButton(r, k)->getFocus())
				return vActOf[r][k];
	return -1;
}

static void slotAct(void *, int row, int slot)
{
	const int i = viewSlot;
	switch (row >= 0 && row < vRows && slot >= 0 && slot < vCount[row] ? vActOf[row][slot] : -1)
	{
	case ACT_LOAD:		/* Load State on this slot (it asks first for a file from another build), then Current ISO */
		pickStateSlot((unsigned)i);
		Func_LoadState();
		ssBack();
		if (viewFromCur)
			stateFocusPicture();
		break;
	case ACT_SAVE:		/* Save State here, then the list read again with its new picture (or Current ISO, on the picture) */
		pickStateSlot((unsigned)i);
		Func_SaveState();
		if (viewFromCur)
		{
			ssBack();
			stateFocusPicture();
		}
		else
			pMenuContext->setActiveFrame(MenuContext::FRAME_SAVESTATES, 0);
		break;
	case ACT_DELETE:	/* asks first; then the view shows the slot empty. The list (SUBMENU_BACK) keeps slots[],
						 * read again here; Current ISO reads its slot again when shown (hideFrame) */
	{
		char ask[48];
		snprintf(ask, sizeof ask, "Delete the state in slot %d?", i);
		if (!menu::MessageBox::getInstance().askMessage(ask))
			break;
		if (!StateDelete((unsigned)i))
			menu::MessageBox::getInstance().setMessage("The state could not be deleted");
		statePicInfo(slots[i], i, (long long)time(NULL));
		slotShow(ACT_SAVE);
		break;
	}
	default:
		break;
	}
}

static void slotOpen(int i)
{
	viewSlot = i;
	pMenuContext->setActiveFrame(MenuContext::FRAME_STATESLOT);
	slotShow(-1);
}

void stateSlotOpen(unsigned int slot)
{
	const int i = (int)(slot % SLOTS);
	slotsFree();
	statePicInfo(slots[i], i, (long long)time(NULL));	/* only this slot: B goes back to Current ISO, not the list */
	viewFromCur = true;
	slotOpen(i);
}

/* Turn: the previous / next slot (9 and 0 wrap), read afresh, focus kept on the same action when the new slot's
 * form has it. From Current ISO the slot is picked too, so B returns to its picture; the list (SUBMENU_BACK)
 * returns with focus on the slot shown last. */
void StateSlotFrame::turn(int dir)
{
	if (viewSlot < 0)
		return;
	const int act = focusedAct();
	statePicFree(slots[viewSlot]);	/* one picture at a time in the view; the list reads the others again */
	viewSlot = (viewSlot + (dir < 0 ? SLOTS - 1 : 1)) % SLOTS;
	statePicInfo(slots[viewSlot], viewSlot, (long long)time(NULL));
	if (viewFromCur)
		pickStateSlot((unsigned)viewSlot);
	slotShow(act);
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
		statePicDraw(gfx,slots[viewSlot], b.picX, b.picY, b.picW, b.picH);	/* before the text: drawInit sets the font again */
	menu::glue::shotText(b, vtext);
}
