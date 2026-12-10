/**
 * WiiStation - PlaygroundFrame.cpp
 * The Playground (PlaygroundFrame.h, pages/PlaygroundPages.h): every menu widget in every state, debug builds only.
 * Four frames, one per kind of view; each shows its sub-pages (the frame's submenu). The pages are built from the
 * tables in pages/PlaygroundPages.h, which the host test lays out too. Docs/reference/MENU_WIDGETS.md is the guide.
**/

#ifdef PERF_PROF

#include <stdio.h>
#include <string.h>
#include "MenuGlue.h"
#include "MenuPageView.h"
#include "MenuContext.h"
#include "PlaygroundFrame.h"
#include "pages/PlaygroundPages.h"
#include "../libgui/Button.h"
#include "../libgui/TextBox.h"
#include "../libgui/MessageBox.h"
#include "../libgui/LoadingBar.h"
#include "../libgui/FocusManager.h"
#include "../libgui/MenuColors.h"
#include "../libgui/MenuLayout.h"
#include "../../features/achievements/ach_toast.h"

extern MenuContext *pMenuContext;
extern "C" void SysPrintf(const char *fmt, ...);
void OptionsFrame_BackToInput();	/* OptionsFrame.cpp */

static_assert(PG_MARK_TOGGLE == menu::glue::PageView::TOGGLE && PG_MARK_CYCLE == menu::glue::PageView::CYCLE &&
              PG_MARK_FLAT == menu::glue::PageView::FLAT, "PlaygroundPages.h's marks are PageView's");
static_assert(MenuContext::FRAME_PLAYGROUND + PGV_COUNT - 1 == MenuContext::FRAME_PLAYGROUND_LAST,
              "one frame per Playground view");

static int shownSub;		/* the sub-page on show (PgSub) */

void playground_open(int sub)
{
	if (sub < 0 || sub >= PG_COUNT)
		sub = PG_INDEX;
	pMenuContext->setActiveFrame(MenuContext::FRAME_PLAYGROUND + PG_VIEW[sub], sub);
}

void Func_Playground(void) { playground_open(PG_INDEX); }

/* B: a sub-page goes to the index, the index back to Advanced > Input. */
static void pgBack(void)
{
	if (shownSub == PG_INDEX)
		OptionsFrame_BackToInput();
	else
		playground_open(PG_INDEX);
}

/* ---- The PageView sub-pages: the index, the two row pages, Popups ---- */

static menu::glue::PageView *pview;
static PgState st = PG_STATE0;
static PgBuilt built;
static char pickText[96];

/* The worst case the Game Loaded box gets: long rows, a warning and a save note. */
static const char LOADED_TEXT[] =
	"Game\tYu-Gi-Oh! Forbidden Memories (Europe) (En,Fr,De,Es,It)\n"
	"Disc\tDisc 1 of 4 (SLES-03947), CHD, 712 MB\n"
	"Region\tPAL (50 Hz), BIOS SCPH-5502\n"
	"Achievements\t42 of 120 earned (Official, 1250 points)\n"
	"Warning: LibCrypt protected game with missing SBI\n"
	"Memory card 1 loaded from SD: saves/Yu-Gi-Oh! Forbidden Memories (Europe)_1.mcd\n";

/* Builds the sub-page from the state and shows it. fresh: a new page (everything hidden first, the problems logged once). */
static void pageShow(bool fresh)
{
	if (fresh)
		pview->hideAll();
	if (!buildPlaygroundPage(shownSub, st, built))
		return;
	for (int r = 0; r < built.page.nRows; r++)
		for (int c = 0; c < eng::MAX_SLOTS; c++)
			pview->mark(r, c, built.marks[r][c]);
	if (!pview->show(built.page, true))
	{
		SysPrintf("PlaygroundFrame: page %d does not fit the menu engine\n", shownSub);
		return;
	}
	for (int r = 0; r < built.page.nRows; r++)
		if (built.noLit[r])
			for (int c = 0; c < built.rows[r].count; c++)
				pview->setLit(r, c, false);
	static unsigned logged;		/* bit N: sub-page N has been checked */
	if (fresh && !(logged & (1u << shownSub)))
	{
		logged |= 1u << shownSub;
		menu::glue::logProblems("PlaygroundFrame", PG_TITLES[shownSub], built.page, pview->layout());
	}
}

static void note(const char *text)
{
	menu::MessageBox::getInstance().fadeMessage(text);
}

static void popup(int row, int slot)
{
	menu::MessageBox &box = menu::MessageBox::getInstance();
	switch (row)
	{
	case PGP_MESSAGE:
		if (slot == 0)
			box.setMessage("A message box with OK.\nIt holds at most 12 lines.\nOK or B closes it.");
		else
			st.answer = box.askMessage("A question with two answers.\nPick OK or Cancel: the answer shows on the page.") ? "OK" : "Cancel";
		break;
	case PGP_LOADED:
		box.setGameLoaded(LOADED_TEXT, NULL);
		break;
	case PGP_FADE:
		note("A fading note: no button, it goes by itself.");
		break;
	case PGP_NOTICE:
		ach_toast_menu_note("A notice card", "It fades by itself, over the page.");
		break;
	case PGP_LOADING:
	{
		menu::LoadingBar &bar = menu::LoadingBar::getInstance();
		bar.open();
		st.answer = "The loading bar filled";
		for (int i = 0; i <= 120; i++)
			if (bar.showBar(i / 120.0f, "Loading bar: B stops it"))
			{
				st.answer = "The loading bar was stopped";
				break;
			}
		bar.close();
		break;
	}
	}
}

static void pageAct(void *, int row, int slot)
{
	if (row < 0)
		return;		/* no tabs */
	switch (shownSub)
	{
	case PG_INDEX:
		if (row < PG_INDEX_ROWS && slot >= 0 && slot < 2 && PG_INDEX_GO[row][slot] >= 0)
			playground_open(PG_INDEX_GO[row][slot]);
		return;
	case PG_ROWS:
		switch (row)
		{
		case PGR_TOGGLE:  st.toggle ^= 1; break;
		case PGR_CHOICE:  st.choice = slot; break;
		case PGR_FLAGS:   st.flags ^= 1u << slot; break;
		case PGR_CYCLE:   st.cycle = (st.cycle + 1) % 4; break;
		case PGR_RANGE:   st.range = eng::rangeStep(built.rows[PGR_RANGE], slot == 0 ? -1 : 1, pview->heldMs()); break;
		case PGR_BUTTONS:
			if (slot == 1)
			{
				playground_open(PG_POPUPS);
				return;
			}
			note("Action: it does its thing at once, and is never lit.");
			break;
		}
		break;
	case PG_COMPACT:
		switch (row)
		{
		case PGC_CARDS:   st.cards[slot & 1] = (st.cards[slot & 1] + 1) % 3; break;
		case PGC_YESNO:
			if (slot < 2) st.yesNo = slot;
			else note("Run: the action at the end of a choice.");
			break;
		case PGC_DEVICE:  st.device = slot; break;
		case PGC_GAME:
			snprintf(pickText, sizeof pickText, "Saved to %s.", PG_SAVE_TO[slot % 3]);
			note(pickText);
			break;
		case PGC_PAGES:
			playground_open(PG_SUBPAGES_GO[slot % 3]);
			return;
		case PGC_SEGS:
			snprintf(pickText, sizeof pickText, "Saved to %s. A segment action is never lit.", PG_SEGS[slot & 1]);
			note(pickText);
			break;
		}
		break;
	case PG_POPUPS:
		popup(row, slot);
		break;
	}
	pageShow(false);
}

/* ---- The Editor sub-pages: Button Styles and Button Options ---- */

enum {
	ED_STYLES = PG_STYLE_ROWS * 3,				/* the live style buttons: Normal, Lit, Inactive of each row */
	ED_BUTTONS = ED_STYLES + PG_OPT_COUNT,
	ED_LBL_STATE = PG_STYLE_ROWS,				/* labels: the style names, the state names, the option captions */
	ED_LBL_OPT = ED_LBL_STATE + PG_STYLE_COLS,
	ED_LABELS = ED_LBL_OPT + PG_OPT_CAPTION_COUNT
};
static const int LIVE_COL[3] = { PGS_NORMAL, PGS_LIT, PGS_INACTIVE };
static const int STYLE_OF[PG_STYLE_ROWS] = { BTN_DEFAULT, BTN_A_NRM, BTN_A_SEL, BTN_STD, BTN_STD, BTN_STD };
static menu::glue::Editor *editor;
static menu::Button *pinned[PG_STYLE_ROWS][2];		/* the Focused and Lit + Focused samples */
static char labelText[] = "Label";
static char *labelPtr = labelText;
/* the arrows row: a cycle's short value. The arrows take no room of their own (the engine sizes a cycle button for
 * them), so "Label" touched both arrows in the 84 px cell */
static char cycleText[] = "Low";
static char *cyclePtr = cycleText;
static char *edText[ED_LABELS];
static char *optText[PG_OPT_COUNT];
static char edTitle[32];
/* setButtonColors (focus, inactive, active, selected, label): Co-Op's button the player's controller has not
 * (CustomizeCoopFrame.cpp), Disc Change's disc in the drive (DiscChangeFrame.cpp) */
static GXColor coopColors[5] = { MC_BTN_FOCUS_TINT, MC_COOP_UNLIT, MC_COOP_UNLIT, MC_WHITE, MC_MID_GRAY };
static GXColor fadedColors[5] = { MC_WHITE, MC_BTN_FADED, MC_WHITE, MC_WHITE, MC_WHITE };

/* STANDARD's other looks: row 4 the plain (action) art, row 5 the plain art with a cycle's arrows */
static void styleLook(menu::Button *b, int row)
{
	b->setPlain(row >= 4);
	b->setArrows(row == 5);
}

/* A press on a live style button flips its lit state, so each style's lit look can be seen focused too. */
static void editorClick(void *, int id)
{
	if (id < ED_STYLES && LIVE_COL[id % 3] != PGS_INACTIVE)
	{
		editor->item(id).lit = !editor->item(id).lit;
		editor->relayout(true);
	}
}

static void editorMake(menu::Frame *f)
{
	editor = new menu::glue::Editor(f, ED_BUTTONS, ED_LABELS, editorClick, NULL, pgBack);
	for (int r = 0; r < PG_STYLE_ROWS; r++)
	{
		char **text = r == 5 ? &cyclePtr : &labelPtr;
		for (int k = 0; k < 3; k++)
		{
			const FreeRect fr = pgStyleRect(r, LIVE_COL[k]);
			styleLook(editor->add(r * 3 + k, STYLE_OF[r], text, fr.x, fr.y, fr.w, fr.h), r);
		}
		for (int k = 0; k < 2; k++)
		{
			/* a sample, not a control: added to the frame only, so no focus link or pointer box reaches it; its focus is
			 * set here and nothing takes it (the focus clears only the buttons it gave focus to) */
			const FreeRect fr = pgStyleRect(r, k ? PGS_LIT_FOCUSED : PGS_FOCUSED);
			menu::Button *b = new menu::Button(STYLE_OF[r], text, fr.x, fr.y, fr.w, fr.h);
			b->setBounds(fr.x, fr.y, fr.w, fr.h);	/* style A makes itself 56 high */
			styleLook(b, r);
			b->setActive(true);
			b->setSelected(k == 1);
			b->setFocus(true);
			f->add(b);
			pinned[r][k] = b;
		}
		edText[r] = (char *)PG_STYLE_NAMES[r];
		editor->addLabel(r, &edText[r], PG_CAPTION_X, PG_STYLE_Y0 + r * PG_STYLE_DY + (PG_STYLE_H - 14.0f) / 2,
		                 PG_CAPTION_SCALE, false);
	}
	for (int c = 0; c < PG_STYLE_COLS; c++)
	{
		edText[ED_LBL_STATE + c] = (char *)PG_STATE_NAMES[c];
		editor->addLabel(ED_LBL_STATE + c, &edText[ED_LBL_STATE + c], PG_STYLE_X0 + c * PG_STYLE_DX + PG_STYLE_W / 2,
		                 PG_STATE_Y, PG_CAPTION_SCALE, true);
	}
	for (int i = 0; i < PG_OPT_COUNT; i++)
	{
		const PgOpt &o = PG_OPTS[i];
		optText[i] = (char *)o.r.name;
		menu::Button *b = editor->add(ED_STYLES + i, BTN_STD, &optText[i], o.r.x, o.r.y, o.r.w, o.r.h);
		b->setPlain(true);
		switch (o.kind)
		{
		case PGO_FIT:
			b->setAutoSize(menu::Button::BTN_FIT_WIDTH);
			break;
		case PGO_MAXW:
			b->setAutoSize(menu::Button::BTN_FIT_WIDTH);
			b->setMaxWidth(o.r.w);
			break;
		case PGO_LEFT:
			b->setLabelMode(menu::Button::LABEL_LEFT);
			b->setLabelScissor(12);
			break;
		case PGO_SCROLL:
			b->setLabelMode(menu::Button::LABEL_SCROLL);
			b->setLabelScissor(8);
			break;
		case PGO_SCROLLFOCUS:
			b->setLabelMode(menu::Button::LABEL_SCROLLONFOCUS);
			b->setLabelScissor(8);
			break;
		case PGO_COOP:
			b->setStyle(BTN_A_SEL);
			b->setBounds(o.r.x, o.r.y, o.r.w, o.r.h);
			b->setButtonColors(coopColors);
			break;
		case PGO_FADED:
			b->setPlain(false);
			b->setButtonColors(fadedColors);
			break;
		default:
			break;
		}
		/* a fitted button: the engine's rectangle is the width the label gave it */
		editor->item(ED_STYLES + i).w = b->getWidth();
	}
	for (int i = 0; i < PG_OPT_CAPTION_COUNT; i++)
	{
		edText[ED_LBL_OPT + i] = (char *)PG_OPT_CAPTIONS[i].text;
		editor->addLabel(ED_LBL_OPT + i, &edText[ED_LBL_OPT + i], PG_CAPTION_X, PG_OPT_CAPTIONS[i].y + (44.0f - 14.0f) / 2,
		                 PG_CAPTION_SCALE, false);
	}
	editor->setTitle(edTitle, PG_TITLE_Y);
	editor->relayout(false);	/* the title's box is made here, after the buttons */
}

static void editorShow(menu::Frame *f, int sub)
{
	const bool styles = sub == PG_STYLES;
	for (int r = 0; r < PG_STYLE_ROWS; r++)
	{
		for (int k = 0; k < 3; k++)
		{
			menu::glue::Editor::Item &it = editor->item(r * 3 + k);
			it.shown = styles;
			it.active = LIVE_COL[k] != PGS_INACTIVE;
			it.lit = LIVE_COL[k] == PGS_LIT;
		}
		pinned[r][0]->setVisible(styles);
		pinned[r][1]->setVisible(styles);
	}
	for (int i = 0; i < PG_OPT_COUNT; i++)
	{
		menu::glue::Editor::Item &it = editor->item(ED_STYLES + i);
		it.shown = !styles;
		it.active = PG_OPTS[i].kind != PGO_FADED;
	}
	for (int l = 0; l < ED_LABELS; l++)
		editor->label(l).shown = (l < ED_LBL_OPT) == styles;
	snprintf(edTitle, sizeof edTitle, "%s", PG_TITLES[sub]);
	editor->relayout(true);
	f->setDefaultFocus(editor->defaultButton());
}

/* Button Options' picture button: the picture (here the empty box a save state without one shows) on the face. */
static void editorDraw(menu::Graphics &gfx)
{
	if (shownSub != PG_OPTIONS)
		return;
	for (int i = 0; i < PG_OPT_COUNT; i++)
		if (PG_OPTS[i].kind == PGO_PICTURE)
		{
			const FreeRect &r = PG_OPTS[i].r;
			menu::glue::fill(gfx, (int)STD_FACE_PIC_X(r.x, r.w, PG_PIC_W), (int)STD_FACE_PIC_Y(r.y, r.h, PG_PIC_H),
			                 PG_PIC_W, PG_PIC_H, MC_EMPTY_BOX);
		}
}

/* ---- The list sub-page ---- */

static menu::glue::ListView *lview;
static int listTab;

static void listPick(void *, int i)
{
	if (i < 0 || i >= PG_ITEM_COUNT)
		return;
	snprintf(pickText, sizeof pickText, "Picked: %s", PG_ITEMS[i].text);
	note(pickText);
}

static void listTabClick(void *, int t)
{
	listTab = t;
	lview->refresh();
}

static void listPrepare(void *, eng::Page &page) { page.curTab = listTab; }

static void listPicture(void *, int, menu::Graphics &gfx, int x, int y, int w, int h)
{
	menu::glue::fill(gfx, x, y, w, h, MC_EMPTY_BOX);
}

/* ---- The Board sub-pages: Colors and Fonts ---- */

struct PgColor { const char *name; GXColor c; };
static const PgColor COLORS[] = {
	{ "MC_WHITE", MC_WHITE }, { "MC_BLACK", MC_BLACK }, { "MC_MID_GRAY", MC_MID_GRAY }, { "MC_LIGHT_GRAY", MC_LIGHT_GRAY },
	{ "MC_GRAYED", MC_GRAYED }, { "MC_TEXT", MC_TEXT }, { "MC_TEXT_STRONG", MC_TEXT_STRONG }, { "MC_TEXT_DIM", MC_TEXT_DIM },
	{ "MC_WARNING", MC_WARNING }, { "MC_ROW_TEXT", MC_ROW_TEXT }, { "MC_ABSENT_FOCUS", MC_ABSENT_FOCUS }, { "MC_FOLDER", MC_FOLDER },
	{ "MC_DEAD", MC_DEAD }, { "MC_PANEL", MC_PANEL }, { "MC_PANEL_EDGE", MC_PANEL_EDGE }, { "MC_ROW", MC_ROW },
	{ "MC_EMPTY_BOX", MC_EMPTY_BOX }, { "MC_HINT_BAR", MC_HINT_BAR }, { "MC_FOCUS_FRAME", MC_FOCUS_FRAME }, { "MC_ROW_FOCUS", MC_ROW_FOCUS },
	{ "MC_ROW_FOCUS_LINE", MC_ROW_FOCUS_LINE }, { "MC_BOX", MC_BOX }, { "MC_BOX_TRACK", MC_BOX_TRACK }, { "MC_BOX_BAR", MC_BOX_BAR },
	{ "MC_NOTE_WARNING", MC_NOTE_WARNING }, { "MC_NOTE", MC_NOTE }, { "MC_BTN_FOCUS_TINT", MC_BTN_FOCUS_TINT }, { "MC_BTN_INACTIVE", MC_BTN_INACTIVE },
	{ "MC_BTN_ACTIVE", MC_BTN_ACTIVE }, { "MC_BTN_INACTIVE_FACE", MC_BTN_INACTIVE_FACE }, { "MC_BTN_FADED", MC_BTN_FADED }, { "MC_BTN_ARROW", MC_BTN_ARROW },
};
enum { NUM_COLORS = (int)(sizeof COLORS / sizeof COLORS[0]), COLOR_ROWS = (NUM_COLORS + 1) / 2 };

/* The sizes of the standard, as px (a scale is px / 24, the font's glyph height) */
struct PgFont { const char *name; float px; bool bold; };
static const PgFont FONTS[] = {
	{ "Title, button label: 24 px", 24.0f, false },
	{ "Game Loaded title: scale 1.35", 24.0f * 1.35f, false },
	{ "STD_SHOT_TITLE_PX: 20 px", (float)STD_SHOT_TITLE_PX, false },
	{ "Game Loaded rows: scale 0.8", 24.0f * 0.8f, false },
	{ "STD_SUBTITLE_PX: 16 px", (float)STD_SUBTITLE_PX, false },
	{ "STD_FACTS_TITLE_PX: 14 px", (float)STD_FACTS_TITLE_PX, false },
	{ "STD_SHOT_PX: 14 px", (float)STD_SHOT_PX, false },
	{ "Bold (glue::textBold): 14 px", 14.0f, true },
	{ "STD_HELP_PX: 13 px", (float)STD_HELP_PX, false },
	{ "STD_LIST_PX_TAG: 13 px", (float)STD_LIST_PX_TAG, false },
	{ "STD_FACTS_PX: 12 px", (float)STD_FACTS_PX, false },
};
enum { NUM_FONTS = (int)(sizeof FONTS / sizeof FONTS[0]) };

class PgBoard : public menu::glue::Board
{
public:
	PgBoard()
	{
		for (int i = 0; i < NUM_COLORS; i++)
			snprintf(rgba[i], sizeof rgba[i], "%d, %d, %d, %d", COLORS[i].c.r, COLORS[i].c.g, COLORS[i].c.b, COLORS[i].c.a);
	}
private:
	void paint(menu::Graphics &gfx);
	char rgba[NUM_COLORS][20];
};

void PgBoard::paint(menu::Graphics &gfx)
{
	namespace g = menu::glue;
	g::textCenter(320, (int)STD_TITLE_Y, PG_TITLES[shownSub], 1.0f, MC_TEXT);
	/* a light page under the samples: the backdrop is dark at the bottom, where the dark texts did not read.
	 * y 76-438: clear of the hint bar at 442. */
	g::fill(gfx, 16, 76, 608, 362, MC_BOOK_PAGE);
	if (shownSub == PG_COLORS)
	{
		for (int i = 0; i < NUM_COLORS; i++)
		{
			const int x = i < COLOR_ROWS ? 24 : 328, y = 84 + (i % COLOR_ROWS) * 22;
			g::fill(gfx, x, y, 38, 18, MC_TEXT);			/* the edge */
			g::fill(gfx, x + 1, y + 1, 36, 16, MC_WHITE);	/* a see-through color shows over white */
			g::fill(gfx, x + 1, y + 1, 36, 16, COLORS[i].c);
			/* 0.5: the longest name (MC_BTN_INACTIVE_FACE) touched its value at 0.55 */
			g::text(x + 46, y + 2, COLORS[i].name, 0.5f, MC_TEXT, 146);
			g::text(x + 200, y + 3, rgba[i], 0.45f, MC_TEXT_DIM, 86);
		}
	}
	else
	{
		int y = 84;
		for (int i = 0; i < NUM_FONTS; i++)
		{
			const float scale = FONTS[i].px / 24.0f;
			/* the 12 px caption centered on its sample's line */
			g::text(24, y + (int)((FONTS[i].px - 12.0f) / 2), FONTS[i].name, 0.5f, MC_TEXT_DIM, 236);
			if (FONTS[i].bold)
				g::textBold(270, y, "Aa Bb 0123 Settings", scale, MC_TEXT);
			else
				g::text(270, y, "Aa Bb 0123 Settings", scale, MC_TEXT, 346);
			y += (int)(FONTS[i].px > 12.0f ? FONTS[i].px : 12.0f) + 12;
		}
	}
	g::hintLine(gfx, "L / R: the next page.   B: back to the index.");
}

static PgBoard *board;

/* ---- The frames ---- */

PlaygroundFrame::PlaygroundFrame(int v) : view(v)
{
	switch (view)
	{
	case PGV_PAGE:
		pview = new menu::glue::PageView(this, pageAct, NULL, pgBack, (char *)PG_TITLES[PG_INDEX]);
		break;
	case PGV_EDITOR:
		editorMake(this);
		break;
	case PGV_LIST:
		lview = new menu::glue::ListView(this, NULL, pgListItem, listPick, NULL, pgBack);
		lview->setHooks(listPrepare, NULL);
		lview->setTabs(PG_LIST_TABS, PG_LIST_TAB_COUNT, listTabClick);
		lview->setPicture(listPicture);
		break;
	default:
		setSharedFocus(true);	/* no button: B reaches the frame (as USB Pad Test) */
		board = new PgBoard();
		add(board);
		break;
	}
	setBackFunc(pgBack);
	setEnabled(true);
}

PlaygroundFrame::~PlaygroundFrame()
{
	switch (view)
	{
	case PGV_PAGE:
		delete pview;
		pview = NULL;
		break;
	case PGV_EDITOR:
		for (int r = 0; r < PG_STYLE_ROWS; r++)
			for (int k = 0; k < 2; k++)
			{
				remove(pinned[r][k]);
				delete pinned[r][k];
			}
		delete editor;
		editor = NULL;
		break;
	case PGV_LIST:
		delete lview;
		lview = NULL;
		break;
	default:
		remove(board);
		delete board;
		board = NULL;
		break;
	}
}

int PlaygroundFrame::logoSpot() const { return eng::LOGO_SPOT_NONE; }

void PlaygroundFrame::activateSubmenu(int submenu)
{
	if (submenu < 0 || submenu >= PG_COUNT || PG_VIEW[submenu] != view)
		for (submenu = 0; submenu < PG_COUNT - 1 && PG_VIEW[submenu] != view; submenu++)
			;	/* the frame's first sub-page (every view has one; the bound only keeps the index valid) */
	shownSub = submenu;
	switch (view)
	{
	case PGV_PAGE:
		pageShow(true);
		setDefaultFocus(pview->startButton());
		break;
	case PGV_EDITOR:
		editorShow(this, submenu);
		break;
	case PGV_LIST:
		listTab = 0;
		lview->setCount(PG_ITEM_COUNT);
		break;
	default:
		break;
	}
}

/* L / R: the next sub-page. The list's own pages and tabs keep them (ListView::turn). */
void PlaygroundFrame::turn(int dir)
{
	if (view == PGV_LIST)
		lview->turn(dir);
	else
		playground_open(pgTurn(shownSub, dir));
}

void PlaygroundFrame::drawChildren(menu::Graphics &gfx)
{
	if (!isVisible())
		return;
	if (view == PGV_PAGE)
		pview->update(built.page);
	else if (view == PGV_LIST)
		lview->update();
	Frame::drawChildren(gfx);
	if (view == PGV_EDITOR)
		editorDraw(gfx);
	else if (view == PGV_LIST)
		lview->drawOverlay(gfx);
}

#endif
