/**
 * WiiStation - ShotGridFrame.cpp
 * The screenshot grid (ShotGridFrame.h, Docs/plans/MENU_PLAN.md 3.4 page 4). Twelve free buttons (glue::Editor) at
 * the rectangles of pages/FreePages.h (shotGridRect), focus by the engine's geometry rule. Each button's face is the
 * frame of its tile's picture, drawn inset over it as Current ISO's picture button, so a tile shows focus as every
 * other button does.
 *
 * The items: 0 is Take Screenshot (screenshot_save, then the list again with the new one first), i > 0 the i-th
 * newest screenshot (screenshot_list: the game's thumbnail pack, no folder listing). The window shows 12 items from
 * gTop. Turn moves it a page (shotGridTurn); Down on the last row and Up on the first move it a row (gridNav,
 * shotGridEdgeTop); the focus stays on its tile, or goes to the last tile when its own has nothing to show.
 * A on a screenshot opens the Screenshot view (ShotViewFrame, below: MENU_PLAN 3.4 page 5); B there comes back
 * with the focus on the tile of the screenshot it showed last.
 *
 * Memory: one 128 x 96 texture (24,576 B of MEM2) per tile shown, at most 12 (295 KB), loaded a window at a time
 * with one shotPicLoadPage (a row scroll loads only the new row) and freed when the page is left. The list is 2 KB.
 * The view: one 512 x 384 texture (393,216 B of MEM2) for the screenshot shown, freed on a Turn, a Delete and when
 * the view is left; the grid's tiles are freed while the view is shown.
**/

#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>
#include "MenuContext.h"
#include "MenuEngine.h"	/* before Button.h: its include guard is BUTTON_H, a name the engine uses */
#include "ShotGridFrame.h"
#include "MenuGlue.h"
#include "MenuPageView.h"
#include "StatePic.h"
#include "RomInfo.h"	/* romInfoTitle: the game's name in the facts */
#include "pages/FreePages.h"
#include "../libgui/Button.h"
#include "../libgui/FocusManager.h"
#include "../libgui/GraphicsGX.h"
#include "../libgui/MenuLayout.h"
#include "../libgui/MessageBox.h"
#include "../../wii/screenshot.h"

extern "C" {
#include "../../features/cover_art/cover_art.h"	/* cover_art_load_buf: the view's picture */
#include "../../wii/ws_paths.h"
#include "../../wii/fileBrowser/explorer_info.h"	/* ei_fact_size */
#include "../../wii/fileBrowser/recent_list.h"		/* recent_when */
extern char CdromId[10];	/* the screenshots are named by it (screenshot.c) */
}

namespace eng = menu::engine;

extern MenuContext *pMenuContext;

enum { SHOTS_MAX = 1022 };	/* the pack lists up to SHOT_PACK_MAX (shot_pack.h) */
enum { FACT_LEN = 96 };
/* The focused tile's picture in the facts strip: the cover's place (STD_COVER_*), its full width, 4:3 */
enum { FACTS_PIC_H = STD_COVER_W * 3 / 4 };

static unsigned short nums[SHOTS_MAX];	/* the screenshots' numbers, newest first */
static int nShots;
static int gTop;						/* the window's first item */
static int loadedTop = -1;				/* the window tile[] holds pictures for; -1 none */
static StateSlot tile[SHOT_GRID_TILES];
static StateSlot noPic;					/* Take Screenshot's dark box */
static menu::glue::Editor *grid;
static char emptyText[] = "";
static char *tileText[SHOT_GRID_TILES];
static char pageText[32];
/* The facts of item `item` (-1: none made), cut to fit when the focus moves to another item */
static struct { int item; char title[FACT_LEN], val[STD_FACTS_N][FACT_LEN]; const char *key[STD_FACTS_N]; } gf = { -1, "", {""}, {} };

static const char *gameId(void) { return CdromId[0] ? CdromId : "noid"; }	/* as screenshot_save names them */
static int itemCount(void) { return nShots + 1; }

static void gridList(int rescan = 0)	/* rescan: the folder is listed again (PNGs copied onto the card by hand show) */
{
	nShots = screenshot_list(gameId(), nums, SHOTS_MAX, rescan);
	if (nShots < 0)
		nShots = 0;
}

static void tilesFree(void)
{
	for (int k = 0; k < SHOT_GRID_TILES; k++)
		statePicFree(tile[k]);
	loadedTop = -1;
}

/* The pictures of the window at gTop: a row scroll moves the tiles it keeps and reads the new ones only; anything
 * else reads the window again. One shotPicLoadPage (one open of the pack) either way. */
static void tilesLoad(void)
{
	if (loadedTop == gTop)
		return;
	const int d = loadedTop < 0 ? SHOT_GRID_TILES : gTop - loadedTop;
	const size_t sz = sizeof tile[0];
	int from = 0, to = SHOT_GRID_TILES;	/* the window's tiles to read */
	if (d > 0 && d < SHOT_GRID_TILES)
	{
		for (int k = 0; k < d; k++)
			statePicFree(tile[k]);
		memmove(tile, tile + d, (SHOT_GRID_TILES - d) * sz);
		memset(tile + SHOT_GRID_TILES - d, 0, d * sz);
		from = SHOT_GRID_TILES - d;
	}
	else if (d < 0 && -d < SHOT_GRID_TILES)
	{
		for (int k = SHOT_GRID_TILES + d; k < SHOT_GRID_TILES; k++)
			statePicFree(tile[k]);
		memmove(tile - d, tile, (SHOT_GRID_TILES + d) * sz);
		memset(tile, 0, -d * sz);
		to = -d;
	}
	else
		tilesFree();
	loadedTop = gTop;
	int a = gTop + from, b = gTop + to;
	if (a < 1)
		a = 1;			/* item 0, Take Screenshot, has no picture */
	if (b > itemCount())
		b = itemCount();
	if (a < b)
		shotPicLoadPage(&tile[a - gTop], gameId(), &nums[a - 1], b - a, NULL);
}

/* The focused tile, or -1 */
static int focusedTile(void)
{
	for (int k = 0; k < SHOT_GRID_TILES; k++)
		if (grid->button(k)->getFocus())
			return k;
	return -1;
}

static bool gridNav(menu::Button *self, int direction);

/* The tile the focus was sent to (setReturnFocus): the engine sets it at its next update, so until then no tile has
 * the focus and the facts strip shows this one (shotGridFactsTile, #23). -1 none; drawChildren clears it once the
 * focus is on a shown tile. */
static int pendingTile = -1;

/* Sends the focus to tile k at the engine's next update */
static void gridFocusTile(int k)
{
	pendingTile = k;
	menu::Focus::getInstance().setReturnFocus(grid->button(k));
	menu::Focus::getInstance().clearPrimaryFocus();
}

/* The window at gTop on the buttons: the tiles with an item shown, laid out and linked; a focus on a tile that has
 * nothing now goes to the last one */
static void gridApply(void)
{
	const int shown = shotGridShown(gTop, itemCount());
	const int to = shotGridRefocus(focusedTile(), shown);
	for (int k = 0; k < SHOT_GRID_TILES; k++)
		grid->item(k).shown = k < shown;
	grid->relayout(true);
	for (int k = 0; k < SHOT_GRID_TILES; k++)
		grid->button(k)->setNavFunc(gridNav);	/* after relayout: it replaces any hook linkControls gave */
	snprintf(pageText, sizeof pageText, "page %d of %d", shotGridPageOf(gTop, itemCount()), shotGridPages(itemCount()));
	gf.item = -1;
	if (to >= 0)
		gridFocusTile(to);
}

static void gridSetTop(int top)
{
	if (top == gTop)
		return;
	gTop = top;
	gridApply();
}

/* Down on the last row, Up on the first: a row more that way when there is one (the explorer's fbRowNav) */
static bool gridNav(menu::Button *self, int direction)
{
	const int dir = direction == menu::Focus::DIRECTION_DOWN ? 1 : direction == menu::Focus::DIRECTION_UP ? -1 : 0;
	int k = 0;
	while (k < SHOT_GRID_TILES && grid->button(k) != self)
		k++;
	if (!dir || k == SHOT_GRID_TILES)
		return false;
	const int top = shotGridEdgeTop(gTop, itemCount(), k, dir);
	if (top < 0)
		return false;
	gridSetTop(top);
	return true;
}

/* Take Screenshot: the paused game's picture (screenshot_save, as Current ISO's button did), then the list again
 * from the first page, the new one first; the focus stays on Take Screenshot */
static void takeScreenshot(void)
{
	char file[40];
	if (screenshot_save(file, sizeof file) != 0)
	{
		menu::MessageBox::getInstance().setMessage("The screenshot could not be saved");
		return;
	}
	gridList();
	tilesFree();
	gTop = 0;
	gridApply();
}

static void shotViewOpen(int idx);

static void gridClick(void *, int id)
{
	if (gTop + id == 0)
		takeScreenshot();
	else if (gTop + id <= nShots)
		shotViewOpen(gTop + id - 1);
}

static void gridBack()
{
	tilesFree();
	pMenuContext->setActiveFrame(MenuContext::FRAME_CURRENTROM);	/* focus on Screenshots: the button it was left by */
}

ShotGridFrame::ShotGridFrame()
{
	setSharedFocus(true);	/* one focus on a page of pictures */
	grid = new menu::glue::Editor(this, SHOT_GRID_TILES, 0, gridClick, NULL, gridBack);
	for (int k = 0; k < SHOT_GRID_TILES; k++)
	{
		const FreeRect r = shotGridRect(k);
		tileText[k] = emptyText;
		/* the standard style keeps any height; plain: the face is the frame, as Current ISO's picture button */
		grid->add(k, BTN_STD, &tileText[k], r.x, r.y, r.w, r.h)->setPlain(true);
	}
	gridApply();
	setDefaultFocus(grid->button(0));
	setBackFunc(gridBack);
	setEnabled(true);
}

ShotGridFrame::~ShotGridFrame()
{
	tilesFree();
	delete grid;
	grid = NULL;
}

static int viewIdx = -1;	/* the Screenshot view's screenshot: its index in nums[], -1 none */

void ShotGridFrame::activateSubmenu(int submenu)
{
	gridList(submenu != SUBMENU_BACK);	/* again on a back too (a Delete in the view made the list shorter); a fresh entry rescans the folder */
	tilesFree();
	if (submenu != SUBMENU_BACK)
	{
		gTop = 0;
		gridApply();
		return;
	}
	/* back from the view: the tile of the screenshot it showed last (one shown after a Delete, or Take Screenshot
	 * when none is left) */
	const int item = viewIdx < 0 ? 0 : viewIdx < nShots ? viewIdx + 1 : nShots;
	gTop = shotGridTopFor(gTop, itemCount(), item);
	gridApply();
	gridFocusTile(item - gTop);
}

void ShotGridFrame::hideFrame()
{
	tilesFree();
	pendingTile = -1;
	menu::Frame::hideFrame();
}

void ShotGridFrame::turn(int dir) { gridSetTop(shotGridTurn(gTop, itemCount(), dir)); }

/* The facts of item i: Take Screenshot (the game, how many), or a screenshot (when it was taken, the game, its file
 * and size: one stat, when the focus comes to it) */
static void factsMake(const eng::FactsBox &b, int i)
{
	const eng::Metrics &m = menu::glue::METRICS;
	const float tScale = (float)STD_FACTS_TITLE_PX / 24.0f, scale = (float)STD_FACTS_PX / 24.0f;
	char title[48], game[FACT_LEN], val[STD_FACTS_N][FACT_LEN], buf[128];
	memset(val, 0, sizeof val);
	memset(gf.key, 0, sizeof gf.key);
	romInfoTitle(game, sizeof game);	/* "Final Fantasy IX (Disc 1)": the file name less its tags */
	if (i == 0)
	{
		snprintf(title, sizeof title, "Take Screenshot");
		gf.key[0] = "Game";
		snprintf(val[0], FACT_LEN, "%s", game);
		gf.key[1] = "Screenshots";
		if (nShots)
			snprintf(val[1], FACT_LEN, "%d", nShots);
		else
			snprintf(val[1], FACT_LEN, "None yet");
	}
	else
	{
		const unsigned n = nums[i - 1];
		char path[128];
		struct stat st;
		snprintf(title, sizeof title, "Screenshot %u", n);
		snprintf(val[3], FACT_LEN, "%s_%u.png", gameId(), n);
		const bool there = ws_pathf(path, sizeof path, WS_SCREENSHOTS "/%s", val[3]) && !stat(path, &st);
		if (there && st.st_mtime)
		{
			const time_t t = st.st_mtime;
			struct tm tm;
			char day[16] = "";
			gmtime_r(&t, &tm);	/* the console keeps no time zone: recent_when counts UTC days too (StatePic.cpp) */
			recent_when((long long)t, (long long)time(NULL), day, sizeof day);
			snprintf(val[0], FACT_LEN, "%s %02d:%02d", day, tm.tm_hour, tm.tm_min);
		}
		else
			snprintf(val[0], FACT_LEN, "%s", there ? "-" : "not on the card");
		snprintf(val[1], FACT_LEN, "%s", game);
		if (there)
			ei_fact_size((unsigned)st.st_size, val[4], FACT_LEN);
		else
			snprintf(val[4], FACT_LEN, "-");
		gf.key[0] = "Taken";
		gf.key[1] = "Game";
		gf.key[3] = "File";
		gf.key[4] = "Size";
	}
	snprintf(gf.title, FACT_LEN, "%s", eng::fitText(m, title, tScale, b.titleRoom, buf, sizeof buf));
	for (int c = 0; c < STD_FACTS_N; c++)
		snprintf(gf.val[c], FACT_LEN, "%s", gf.key[c] ? eng::fitText(m, val[c], scale, b.cell[c].valRoom, buf, sizeof buf) : "");
	gf.item = i;
}

void ShotGridFrame::drawChildren(menu::Graphics &gfx)
{
	if (!isVisible())
		return;
	tilesLoad();
	Frame::drawChildren(gfx);

	/* each tile's picture centered on its button's face (SHOT_GRID_INSET on all four sides); Take Screenshot a dark
	 * box with its name */
	const int shown = shotGridShown(gTop, itemCount());
	const float lScale = 16.0f / 24.0f;
	for (int k = 0; k < shown; k++)
	{
		const FreeRect r = shotGridRect(k);
		const int x = STD_FACE_PIC_X((int)r.x, (int)r.w, SHOT_GRID_PIC_W), y = STD_FACE_PIC_Y((int)r.y, (int)r.h, SHOT_GRID_PIC_H);
		if (gTop + k == 0)
		{
			statePicDraw(gfx, noPic, x, y, SHOT_GRID_PIC_W, SHOT_GRID_PIC_H);
			const int cx = x + SHOT_GRID_PIC_W / 2, cy = y + SHOT_GRID_PIC_H / 2;
			menu::glue::textCenter(cx, cy - 10, "Take", lScale, MC_WHITE);
			menu::glue::textCenter(cx, cy + 10, "Screenshot", lScale, MC_WHITE);
		}
		else
			statePicDraw(gfx, tile[k], x, y, SHOT_GRID_PIC_W, SHOT_GRID_PIC_H);
	}

	/* "page 1 of 3", right-aligned over the strip's right end */
	const float pScale = (float)SHOT_GRID_PAGE_PX / 24.0f;
	menu::glue::text(SHOT_GRID_PAGE_R - menu::glue::width(pageText, pScale), SHOT_GRID_PAGE_Y, pageText, pScale, MC_TEXT);

	/* the facts strip: the focused tile's picture in the cover's place, its details (the pending tile's while the
	 * focus is on its way there) */
	eng::FactsBox b;
	eng::factsLayout(b);
	menu::glue::factsPanel(gfx, b);
	const int focused = focusedTile();
	if (focused >= 0 && focused < shown)
		pendingTile = -1;	/* the focus has landed */
	const int k = shotGridFactsTile(focused, pendingTile, shown);
	if (k < 0)
		return;
	const int i = gTop + k;
	if (i > 0 && tile[k].tex)	/* before the text: drawInit sets the font's texture again */
		statePicDraw(gfx, tile[k], STD_COVER_X, STD_COVER_Y + (STD_COVER_H - FACTS_PIC_H) / 2, STD_COVER_W, FACTS_PIC_H);
	if (gf.item != i)
		factsMake(b, i);
	menu::glue::FactsText t;
	memset(&t, 0, sizeof t);
	t.title = gf.title;
	for (int c = 0; c < STD_FACTS_N; c++)
	{
		t.key[c] = gf.key[c];
		t.val[c] = gf.val[c];
	}
	menu::glue::factsText(b, t);
}

/*  The Screenshot view (ShotViewFrame, MENU_PLAN 3.4 page 5): button 0 is the picture (plain: its face is the
 *  picture's frame, SHOT_VIEW_INSET on all four sides), button 1 Delete beside its bottom edge (pages/FreePages.h
 *  shotViewPicRect, shotViewDelRect); the facts strip as the grid's for that screenshot. viewIdx is the screenshot
 *  (nums[], the list the grid read). Fullscreen hides Delete, so the picture keeps the one focus and A on it does
 *  nothing there; B leaves fullscreen first, then the view.  */

extern GXTexRegion texCacheRegionS[8];	/* GraphicsGX.cpp: the menu's texture cache region */

enum { VIEW_PIC, VIEW_DELETE, VIEW_BUTTONS };
static menu::glue::Editor *view;
static char deleteText[] = "Delete";
static char *viewText[VIEW_BUTTONS] = { emptyText, deleteText };
static bool viewFull;			/* fullscreen */
static StateSlot viewPic;		/* tex and obj only: SHOT_VIEW_TEX_W x SHOT_VIEW_TEX_H, cover_art_load_buf's buffer */

static void shotName(char *name, unsigned size, int idx) { snprintf(name, size, "%s_%u.png", gameId(), (unsigned)nums[idx]); }

static void viewFree(void)
{
	if (viewPic.tex)
		cover_art_buf_free(viewPic.tex);
	viewPic.tex = NULL;
}

/* viewIdx's PNG, decoded once to the one texture both sizes draw (none when it cannot be read: a dark box) */
static void viewLoad(void)
{
	char name[40], path[128];
	void *buf = NULL;
	viewFree();
	gf.item = -1;
	if (viewIdx < 0 || viewIdx >= nShots)
		return;
	shotName(name, sizeof name, viewIdx);
	if (ws_pathf(path, sizeof path, WS_SCREENSHOTS "/%s", name) &&
	    cover_art_load_buf(path, &viewPic.obj, SHOT_VIEW_TEX_W, SHOT_VIEW_TEX_H, &buf))
		viewPic.tex = (u16 *)buf;
}

/* Delete shown in the view, hidden in fullscreen */
static void viewApply(void)
{
	view->item(VIEW_DELETE).shown = !viewFull;
	view->relayout(true);
}

static void shotViewOpen(int idx)
{
	viewIdx = idx;
	viewFull = false;
	pMenuContext->setActiveFrame(MenuContext::FRAME_SHOTVIEW);	/* the grid's hideFrame frees its tiles first */
	viewApply();
	viewLoad();
}

static void viewBack()
{
	if (viewFull)	/* fullscreen is left by B only */
	{
		viewFull = false;
		viewApply();
		return;
	}
	viewFree();
	pMenuContext->setActiveFrame(MenuContext::FRAME_SHOTGRID, ShotGridFrame::SUBMENU_BACK);
}

/* Delete: asks first (as a state's Delete), removes the PNG and its thumbnail, then shows the screenshot that took
 * its place in the list (the next older; the one before when it was the last); none left: back to the grid */
static void viewDelete(void)
{
	char name[40], path[128], ask[48];
	struct stat st;
	if (viewIdx < 0 || viewIdx >= nShots)
		return;
	snprintf(ask, sizeof ask, "Delete screenshot %u?", (unsigned)nums[viewIdx]);
	if (!menu::MessageBox::getInstance().askMessage(ask))
		return;
	shotName(name, sizeof name, viewIdx);
	const bool havePath = ws_pathf(path, sizeof path, WS_SCREENSHOTS "/%s", name);
	if (havePath && remove(path) != 0 && !stat(path, &st))
	{
		menu::MessageBox::getInstance().setMessage("The screenshot could not be deleted");
		return;
	}
	screenshot_thumb_forget(name);	/* the file is gone (or was already): the pack drops it */
	gridList();
	if (!nShots)
	{
		viewFree();
		pMenuContext->setActiveFrame(MenuContext::FRAME_SHOTGRID, ShotGridFrame::SUBMENU_BACK);
		return;
	}
	if (viewIdx >= nShots)
		viewIdx = nShots - 1;
	viewLoad();
}

static void viewClick(void *, int id)
{
	if (id == VIEW_PIC && !viewFull)
	{
		viewFull = true;
		viewApply();
	}
	else if (id == VIEW_DELETE && !viewFull)
		viewDelete();
}

ShotViewFrame::ShotViewFrame()
{
	setSharedFocus(true);
	view = new menu::glue::Editor(this, VIEW_BUTTONS, 0, viewClick, NULL, viewBack);
	const FreeRect p = shotViewPicRect(), d = shotViewDelRect();
	view->add(VIEW_PIC, BTN_STD, &viewText[VIEW_PIC], p.x, p.y, p.w, p.h)->setPlain(true);
	view->add(VIEW_DELETE, BTN_STD, &viewText[VIEW_DELETE], d.x, d.y, d.w, d.h);
	viewApply();
	setDefaultFocus(view->button(VIEW_PIC));
	setBackFunc(viewBack);
	setEnabled(true);
}

ShotViewFrame::~ShotViewFrame()
{
	viewFree();
	delete view;
	view = NULL;
}

void ShotViewFrame::hideFrame()
{
	viewFree();
	viewFull = false;
	menu::Frame::hideFrame();
}

/* Turn: the previous (newer) or next (older) screenshot, wrapping; fullscreen stays */
void ShotViewFrame::turn(int dir)
{
	if (nShots <= 0 || viewIdx < 0)
		return;
	viewIdx = (viewIdx + (dir < 0 ? nShots - 1 : 1)) % nShots;
	viewLoad();
}

void ShotViewFrame::drawChildren(menu::Graphics &gfx)
{
	if (!isVisible())
		return;
	if (viewFull)	/* the picture alone: black around it (a 16:9 screen), no buttons, no facts */
	{
		menu::glue::fill(gfx, -104, 0, 848, SHOT_FULL_H, MC_BLACK);
		if (!viewPic.tex)
			return;
		GX_InvalidateTexRegion(&texCacheRegionS[0]);
		GX_LoadTexObjPreloaded(&viewPic.obj, &texCacheRegionS[0], GX_TEXMAP0);
		gfx.setColor(MC_WHITE);
		gfx.setTEV(GX_MODULATE);
		gfx.enableBlending(true);
		gfx.drawImage(0, 0, 0, SHOT_FULL_W, SHOT_FULL_H, 0, 1, 0, 1);
		return;
	}
	Frame::drawChildren(gfx);
	const FreeRect r = shotViewPicRect();
	statePicDraw(gfx, viewPic, STD_FACE_PIC_X((int)r.x, (int)r.w, SHOT_VIEW_PIC_W),
	             STD_FACE_PIC_Y((int)r.y, (int)r.h, SHOT_VIEW_PIC_H), SHOT_VIEW_PIC_W, SHOT_VIEW_PIC_H);

	eng::FactsBox b;
	eng::factsLayout(b);
	menu::glue::factsPanel(gfx, b);
	if (viewIdx < 0 || viewIdx >= nShots)
		return;
	if (gf.item != viewIdx + 1)
		factsMake(b, viewIdx + 1);
	menu::glue::FactsText t;
	memset(&t, 0, sizeof t);
	t.title = gf.title;
	for (int c = 0; c < STD_FACTS_N; c++)
	{
		t.key[c] = gf.key[c];
		t.val[c] = gf.val[c];
	}
	menu::glue::factsText(b, t);
}

/* Current ISO's Screenshots button */
void Func_ScreenshotGrid()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_SHOTGRID, 0);
}
