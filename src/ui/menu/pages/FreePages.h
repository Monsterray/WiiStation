/**
 * WiiStation - pages/FreePages.h
 *
 * The rectangles of the two pages that are a controller picture: Configure Buttons and Customize Co-Op. Each
 * button is a free button (menu::engine::FreeButton) at its own place; the page's focus is the engine's geometry
 * rule over them. The frames (ConfigureButtonsFrame.cpp, CustomizeCoopFrame.cpp) put their buttons here and the
 * host test (tests/menu_pages_test.cpp) lays the same rectangles out and checks the focus graph, so a button
 * moved by hand that no longer links right fails on the host.
**/

#ifndef FREEPAGES_H
#define FREEPAGES_H

struct FreeRect
{
	const char	*name;
	float		x, y, w, h;
};

/* Configure Buttons: button i of the page, in the frame's order. */
#define CB_BUTTONS 32
static const FreeRect CB_RECT[CB_BUTTONS] =
{
	{ "Pad",           20.0f,  20.0f, 280.0f, 40.0f },   /* a Cycle (Next Pad) */
	{ "Built-in",     500.0f,  68.0f, 120.0f, 40.0f },
	{ "Slot",          20.0f,  68.0f, 220.0f, 40.0f },   /* a Cycle */
	{ "Load",         250.0f,  68.0f,  80.0f, 40.0f },
	{ "Save",         340.0f,  68.0f,  80.0f, 40.0f },
	{ "Menu combo",    15.0f, 135.0f, 110.0f, 40.0f },
	{ "L1",           140.0f, 130.0f,  80.0f, 40.0f },
	{ "L2",           140.0f, 180.0f,  80.0f, 40.0f },
	{ "Select",       235.0f, 140.0f,  80.0f, 40.0f },
	{ "Start",        325.0f, 140.0f,  80.0f, 40.0f },
	{ "R1",           420.0f, 130.0f,  80.0f, 40.0f },
	{ "R2",           420.0f, 180.0f,  80.0f, 40.0f },
	{ "D-up",          75.0f, 250.0f,  80.0f, 40.0f },
	{ "D-left",        30.0f, 300.0f,  80.0f, 40.0f },
	{ "D-right",      120.0f, 300.0f,  80.0f, 40.0f },
	{ "D-down",        75.0f, 350.0f,  80.0f, 40.0f },
	{ "Triangle",     485.0f, 250.0f,  80.0f, 40.0f },
	{ "Square",       440.0f, 300.0f,  80.0f, 40.0f },
	{ "Circle",       530.0f, 300.0f,  80.0f, 40.0f },
	{ "Cross",        485.0f, 350.0f,  80.0f, 40.0f },
	{ "Stick L",      160.0f, 345.0f, 100.0f, 40.0f },
	{ "Stick R",      380.0f, 345.0f, 100.0f, 40.0f },
	{ "Invert Y L",    95.0f, 395.0f, 130.0f, 40.0f },
	{ "Invert Y R",   415.0f, 395.0f, 130.0f, 40.0f },
	{ "L3",           235.0f, 395.0f,  80.0f, 40.0f },
	{ "R3",           325.0f, 395.0f,  80.0f, 40.0f },
	{ "Sens +",       325.0f, 340.0f,  50.0f, 40.0f },
	{ "Sens -",       265.0f, 340.0f,  50.0f, 40.0f },
	{ "Fast Forward", 515.0f, 135.0f, 110.0f, 40.0f },
	{ "Light Gun",    430.0f,  20.0f, 190.0f, 40.0f },   /* a Cycle (Wiimote only) */
	{ "Screenshot",    15.0f, 205.0f, 110.0f, 40.0f },
	{ "ANALOG",       515.0f, 205.0f, 110.0f, 40.0f },
};

/* Customize Co-Op: the presets in two rows of three (0..2 at y=12, 3..5 at y=50, clear of the title), then the
 * PlayStation buttons where Configure Buttons puts them. */
#define COOP_PRESET_COUNT 6
#define COOP_INDICATORS 18
static inline FreeRect coopPresetRect(int i)
{
	const FreeRect r = { "Preset", 20.0f + 205.0f * (i % 3), i < 3 ? 12.0f : 50.0f, 190.0f, 34.0f };
	return r;
}
static const FreeRect COOP_RECT[COOP_INDICATORS] =
{
	{ "L1",      140, 130,  80, 40 }, { "L2",      140, 180,  80, 40 }, { "Select",  235, 140,  80, 40 },
	{ "Start",   325, 140,  80, 40 }, { "R1",      420, 130,  80, 40 }, { "R2",      420, 180,  80, 40 },
	{ "Up",       75, 230,  80, 40 }, { "Left",     30, 280,  80, 40 }, { "Right",   120, 280,  80, 40 },
	{ "Down",     75, 330,  80, 40 }, { "Tri",     485, 230,  80, 40 }, { "Squ",     440, 280,  80, 40 },
	{ "Cir",     530, 280,  80, 40 }, { "Cro",     485, 330,  80, 40 }, { "L Stick", 160, 345, 100, 40 },
	{ "R Stick", 380, 345, 100, 40 }, { "L3",      235, 395,  80, 40 }, { "R3",      325, 395,  80, 40 },
};

/* The screenshot grid (Docs/history/MENU_PLAN.md 3.4 page 4, ShotGridFrame.cpp): no title, 4 x 3 tiles, each a button
 * whose face frames a 128 x 96 picture inset SHOT_GRID_INSET px on all four sides (the face is the button less its
 * shadow, STD_PIC_BTN_H in MenuLayout.h; as Current ISO's picture button), then the "page 1 of 3" line right-aligned
 * at the facts strip's right edge, then the facts strip (STD_FACTS_*, y 412). Tiles 140 x 112 (a 108 face and its
 * shadow), 10 apart across (x 25 .. 615) and 120 a row (y 36 .. 388: 12 px from a face to the next row's, 4 of them
 * the shadow); the page line's top is at y 392.
 * The items are one list: item 0 is Take Screenshot, item i > 0 the i-th newest screenshot. The window shows
 * SHOT_GRID_TILES items from `top`, a multiple of SHOT_GRID_COLS; tile k shows item top + k. */
#define SHOT_GRID_COLS	 4
#define SHOT_GRID_ROWS	 3
#define SHOT_GRID_TILES	(SHOT_GRID_COLS * SHOT_GRID_ROWS)
#define SHOT_GRID_PIC_W	128
#define SHOT_GRID_PIC_H	 96
#define SHOT_GRID_INSET	  6
#define SHOT_GRID_W		STD_PIC_BTN_W(SHOT_GRID_PIC_W, SHOT_GRID_INSET)	/* 140 */
#define SHOT_GRID_H		STD_PIC_BTN_H(SHOT_GRID_PIC_H, SHOT_GRID_INSET)	/* 112 */
#define SHOT_GRID_X0	 25
#define SHOT_GRID_Y0	 36
#define SHOT_GRID_DX	(SHOT_GRID_W + 10)
#define SHOT_GRID_DY	(SHOT_GRID_H + 8)	/* 120, as before the shadow was counted */
#define SHOT_GRID_PAGE_R  616	/* the page line's right edge: the facts strip's */
#define SHOT_GRID_PAGE_Y  392	/* its top; 12 px text, clear of the strip at 412 */
#define SHOT_GRID_PAGE_PX  12

/* Tile k's button (0 .. SHOT_GRID_TILES-1, left to right, top to bottom) */
static inline FreeRect shotGridRect(int k)
{
	const FreeRect r = { "Tile", (float)(SHOT_GRID_X0 + SHOT_GRID_DX * (k % SHOT_GRID_COLS)),
	                     (float)(SHOT_GRID_Y0 + SHOT_GRID_DY * (k / SHOT_GRID_COLS)), (float)SHOT_GRID_W, (float)SHOT_GRID_H };
	return r;
}
/* The last top for count items: the window's last row holds the last item */
static inline int shotGridMaxTop(int count)
{
	const int rows = (count + SHOT_GRID_COLS - 1) / SHOT_GRID_COLS;
	return rows > SHOT_GRID_ROWS ? (rows - SHOT_GRID_ROWS) * SHOT_GRID_COLS : 0;
}
static inline int shotGridClampTop(int top, int count)
{
	const int max = shotGridMaxTop(count);
	top -= top % SHOT_GRID_COLS;
	return top < 0 ? 0 : top > max ? max : top;
}
/* Tiles shown from top: up to SHOT_GRID_TILES */
static inline int shotGridShown(int top, int count)
{
	const int n = count - top;
	return n < 0 ? 0 : n > SHOT_GRID_TILES ? SHOT_GRID_TILES : n;
}
/* Turn: a page of SHOT_GRID_TILES back (dir < 0) or on, stopping at the first and the last window */
static inline int shotGridTurn(int top, int count, int dir)
{
	return shotGridClampTop(top + (dir < 0 ? -SHOT_GRID_TILES : SHOT_GRID_TILES), count);
}
/* Up on the first row or Down on the last scrolls a row (the explorer's ei_edge_top): the new top, or -1 when the
 * press is a plain focus move (another row, or nothing more that way) */
static inline int shotGridEdgeTop(int top, int count, int tile, int dir)
{
	if (dir < 0 && tile < SHOT_GRID_COLS && top > 0)
		return top - SHOT_GRID_COLS;
	if (dir > 0 && tile >= SHOT_GRID_TILES - SHOT_GRID_COLS && top < shotGridMaxTop(count))
		return top + SHOT_GRID_COLS;
	return -1;
}
/* "page P of N": N pages of SHOT_GRID_TILES, P the page of the window's last tile (so the last window is page N) */
static inline int shotGridPages(int count)
{
	return count > SHOT_GRID_TILES ? (count + SHOT_GRID_TILES - 1) / SHOT_GRID_TILES : 1;
}
static inline int shotGridPageOf(int top, int count)
{
	const int p = (top + SHOT_GRID_TILES - 1) / SHOT_GRID_TILES + 1, n = shotGridPages(count);
	return p > n ? n : p;
}
/* Back from the Screenshot view on item `item`: the window kept when it still shows the item (a Delete may have made
 * the list shorter), else the one whose first row holds it */
static inline int shotGridTopFor(int top, int count, int item)
{
	top = shotGridClampTop(top, count);
	if (item >= top && item < top + shotGridShown(top, count))
		return top;
	return shotGridClampTop(item, count);
}
/* A window of `shown` tiles with the focus on tile `focused` (-1: none): the tile the focus must go to because its own
 * has nothing now (the last shown), or -1 when it stays */
static inline int shotGridRefocus(int focused, int shown)
{
	return focused >= shown && shown > 0 ? shown - 1 : -1;
}
/* The tile the facts strip shows: the focused one; while no shown tile has the focus (gridApply moved it, and the
 * engine sets it at its next update) the tile it goes to, `pending`, so the strip is not blank for that frame. -1: none */
static inline int shotGridFactsTile(int focused, int pending, int shown)
{
	if (focused >= 0 && focused < shown)
		return focused;
	return pending >= 0 && pending < shown ? pending : -1;
}

/* The Screenshot view (MENU_PLAN 3.4 page 5, ShotViewFrame in ShotGridFrame.cpp): no title; the picture, 4:3, is one
 * button whose face frames it inset SHOT_VIEW_INSET px on all four sides, with Delete beside its bottom edge (their
 * bottoms level, STD_BTN_GAP apart), the two together as wide as the facts strip (x 24 .. 616); the strip under them.
 * Delete is a separate button (its text + 32, MenuLayout.h STD_SEG_PAD_EQ), so the picture takes what is left:
 * 456 x 342. The picture button (468 x 358) is as far from the screen's top as from the strip (27 px). The PNG is
 * decoded once to one 512 x 384 texture (cover_art_load_buf; MEM2, 393,216 B) drawn at this size and at
 * fullscreen (640 x 480, nothing else drawn). */
#define SHOT_VIEW_PIC_W	456
#define SHOT_VIEW_PIC_H	342
#define SHOT_VIEW_INSET	  6
#define SHOT_VIEW_W		STD_PIC_BTN_W(SHOT_VIEW_PIC_W, SHOT_VIEW_INSET)	/* 468 */
#define SHOT_VIEW_H		STD_PIC_BTN_H(SHOT_VIEW_PIC_H, SHOT_VIEW_INSET)	/* 358 */
#define SHOT_VIEW_X		STD_FACTS_X0									/* 24 */
#define SHOT_VIEW_Y		((STD_FACTS_Y0 - SHOT_VIEW_H) / 2)				/* 27 */
#define SHOT_VIEW_DEL_W	112
#define SHOT_VIEW_DEL_H	 50		/* STD_REG_H */
#define SHOT_VIEW_DEL_X	(SHOT_VIEW_X + SHOT_VIEW_W + 12)				/* 504 (STD_BTN_GAP) */
#define SHOT_VIEW_DEL_Y	(SHOT_VIEW_Y + SHOT_VIEW_H - SHOT_VIEW_DEL_H)	/* 335 */
#define SHOT_VIEW_TEX_W	512		/* the texture: cover_art_decode's largest side */
#define SHOT_VIEW_TEX_H	384
#define SHOT_FULL_W		640
#define SHOT_FULL_H		480

static inline FreeRect shotViewPicRect(void)
{
	const FreeRect r = { "Picture", (float)SHOT_VIEW_X, (float)SHOT_VIEW_Y, (float)SHOT_VIEW_W, (float)SHOT_VIEW_H };
	return r;
}
static inline FreeRect shotViewDelRect(void)
{
	const FreeRect r = { "Delete", (float)SHOT_VIEW_DEL_X, (float)SHOT_VIEW_DEL_Y, (float)SHOT_VIEW_DEL_W, (float)SHOT_VIEW_DEL_H };
	return r;
}

#endif
