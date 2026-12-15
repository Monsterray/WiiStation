/**
 * WiiStation - MenuGlue.h
 *
 * The Wii side of the menu engine. Every frame needs these three things, and they are here once:
 * the IplFont measures for the engine's Metrics, the focus links on the libgui buttons, and a
 * bounded string append. MenuEngine.h stays free of GX and libogc, so the host test builds
 * without this file.
 *
 * This program is free software; you can redistribute it and/
 * or modify it under the terms of the GNU General Public Li-
 * cence as published by the Free Software Foundation; either
 * version 2 of the Licence, or any later version.
 *
 * This program is distributed in the hope that it will be use-
 * ful, but WITHOUT ANY WARRANTY; without even the implied war-
 * ranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public Licence for more details.
 *
**/

#ifndef MENUGLUE_H
#define MENUGLUE_H

#include <stddef.h>

#include "MenuEngine.h"
#include "../libgui/text_fit.h"
#include "../libgui/Button.h"
#include "../libgui/Frame.h"
#include "../libgui/FocusManager.h"

namespace menu {
namespace glue {

/* The text measures of IplFont, for every page's engine Metrics. */
extern const engine::Metrics METRICS;
/* The same width for the text cutters (libgui/text_fit.h) */
extern const tf_font TEXT_FONT;

/* The hook that gives a FOCUS_ROWS page its remembered column (engine::columnStep): installed by
 * linkControls as the NavFunc of each plain button, it sets that button's next-focus link for the press
 * just before libgui follows it, and never uses the press itself. */
bool columnNav(Button *self, int direction);

/* The engine's four focus links on the buttons: for each control of lay that has a button
 * (of(control) is the button, or NULL), and is a focus target or inactiveToo, the buttons its
 * links point at. A link of -1 is no link. One loop for every frame. */
template <class Of>
void linkControls(const engine::Layout &lay, Of of, bool inactiveToo = false)
{
	static const int DIRS[engine::DIR_COUNT] = {
		Focus::DIRECTION_UP, Focus::DIRECTION_DOWN,
		Focus::DIRECTION_LEFT, Focus::DIRECTION_RIGHT
	};
	for (int i = 0; i < lay.n; i++)
		lay.user[i] = NULL;
	for (int i = 0; i < lay.n; i++)
	{
		const engine::Control &c = lay.c[i];
		if (!c.focusable && !inactiveToo)
			continue;
		Button *b = of(c);
		if (!b)
			continue;
		lay.user[i] = b;
		if (lay.columnNav && (c.role == engine::ROLE_BUTTON || c.role == engine::ROLE_CHOICE || c.role == engine::ROLE_FREE))
		{
			b->setNavData(&lay);
			b->setNavFunc(columnNav);
		}
		for (int d = 0; d < engine::DIR_COUNT; d++)
		{
			const int to = c.link[d];
			b->setNextFocus(DIRS[d], to >= 0 ? of(lay.c[to]) : NULL);
		}
	}
}

/* A filled rectangle in a flat color, blended. */
void fill(Graphics &gfx, int x, int y, int w, int h, GXColor c);
/* The outline of the rectangle (x, y, w, h) in a flat color, from `from` to `to` EFB pixels outside its edges
 * (Graphics::frameBox): (-1, 0) the 1-pixel edge of a card or field, (0, 3) a focus frame around it. Draw the face
 * with fill first and the outline over it: an edge as a fill with the face inset by 1 unit lost its left or right
 * side in 16:9, where a unit is 0.755 px. */
void frame(Graphics &gfx, int x, int y, int w, int h, int from, int to, GXColor c);

/* The facts strip under a list (engine::factsLayout: the explorer's game facts, the Cheats page's cheat): the panel,
 * then its texts. A frame that puts a picture in it (the explorer's cover) draws it between the two calls. The
 * texts are the frame's, made when the focus changes and cut to fit (engine::fitText, engine::factsWrap), so
 * nothing is measured per frame but the keys. key[k] NULL: cell k is not drawn. line[i] (lines of them) is drawn
 * across both columns on fact line from + i. */
struct FactsText {
	const char *title;
	const char *key[STD_FACTS_N];
	const char *val[STD_FACTS_N];
	const char *line[engine::FACTS_LINES];
	int from, lines;
};
void factsPanel(Graphics &gfx, const engine::FactsBox &b);
void factsText(const engine::FactsBox &b, const FactsText &t);

/* The picture view (engine::shotLayout, a save-state slot): the panel, then its lines (engine::shotLines, made once
 * when the view opens). The frame draws the picture at b.pic* between the two calls, as factsPanel / factsText. */
void shotPanel(Graphics &gfx, const engine::ShotBox &b);
void shotText(const engine::ShotBox &b, const engine::ShotText &t);

/* Turn (MENU_SYSTEM 1.7): previous / next is GameCube and HID pads L / R, Classic and Wii U Pro L / R,
 * a Wiimote's - / +, the GamePad's ZL / ZR, and an input script's '<' / '>' (menukeys). Focus reads
 * it once a frame and Gui::draw calls the focused frame's Frame::turn(dir); a frame forwards it to
 * its view (PageView::turn, ListView::turn) or board (Board::turn). No page reads the pads for it.
 * One exception (issue #17): on a list view with source tabs (the explorer) all of those keys
 * (Focus::turnByPageKey) step the lit tab, round the ends, and do not turn the page there; D-pad Left / Right on a
 * row (and the pointer on the arrows) turn it. */

/* The libgui buttons of one frame, made, added to the frame, given a Cursor box and focus-linked
 * in one place. Every frame used to repeat that loop and its own xxxButtonOf(control). A button is
 * kept under the (role, row, slot) of the engine control it draws (a free button:
 * ROLE_FREE, row -1, slot = its index; a tab: ROLE_TAB, row -1), which is how link() finds the neighbour a focus link points at.
 * The frame owns the Pool; the destructor takes every button out of the Cursor and deletes it. */
class Pool {
public:
	Pool(Frame *owner, int capacity);
	~Pool();

	/* Makes a button (new Button with exactly these arguments, active, click and return set),
	 * adds it to the frame and gives the Cursor the same box. Returns it. The frame's component
	 * list order is the order of these calls. */
	Button *button(engine::CtrlRole role, int row, int slot, char **text, float x, float y, float w, float h,
	               ButtonFunc click, ButtonFunc ret);

	/* Tab t of a page: the one tab button of PageView and ListView alike (the standard button, kept under
	 * ROLE_TAB, slot t), with B = ret and A = click(ctx, tag). It has no box until placeButton puts it on the
	 * engine's tab (STD_TAB_Y, STD_TAB_H); the engine's state lights the current one. */
	Button *tab(int t, char **text, ButtonFunc ret, ButtonCtxFunc click, void *ctx, int tag);

	/* The button kept for (role, row, slot), or NULL. */
	Button *at(engine::CtrlRole role, int row, int slot) const;
	Button *at(const engine::Control &c) const { return at(c.role, c.row, c.slot); }

	/* The four focus links of every focusable control of lay that has a button. A frame whose
	 * controls change buttons from page to page (Settings' tabs) passes its own resolver; the
	 * default is at(control). inactiveToo links the controls that are drawn but not focus
	 * targets as well. */
	typedef Button *(*Resolver)(const engine::Control &c);
	void link(const engine::Layout &lay, Resolver of = NULL, bool inactiveToo = false) const;

private:
	Frame *frame;
	struct Entry { Button *b; engine::CtrlRole role; int row, slot; };
	Entry *e;
	int n, cap;
};

/* A button at the engine's rectangle, shown (the Cursor hits a button by its own bounds). With
 * engineState the engine also decides what is active (a focus target) and lit (selected);
 * without it the button is active and its lit state is the caller's. */
void placeButton(Button *b, const engine::Control &c, bool engineState);

/* Appends src to dst, which is dstSize bytes long. Text past the end is cut. */
void appendBounded(char *dst, size_t dstSize, const char *src);

/* The page keys of this frame other than Turn: the sort key (GC Z, Wiimote 1, Classic ZR, HID R1),
 * pressed this frame. Focus read the pads once in updateFocus; this reads no pad, so any number of
 * calls in a frame see the same press. */
struct PageInput { bool sort; };
PageInput readInput(void);

/* A list page (Prev / Next arrows and STD_LIST_ROWS item buttons, explorer density; engine::listViewPage):
 * the engine page, the layout, the buttons, their focus links and the click handlers, written once. The frame
 * supplies the items, what a pick does and what B does, and calls update() before its components
 * draw and drawOverlay() after them. A titled list (Account) needs nothing more; the explorer adds
 * source tabs (setTabs), its own list state (useState), a hook that sets the page's texts and lit
 * tab before each layout, and a hook that turns the page its own way (setHooks). */
class ListView {
public:
	typedef void (*ItemFn)(void *user, int index, engine::ListItem &out);
	typedef void (*PickFn)(void *user, int index);
	typedef void (*TabFn)(void *user, int tab);
	typedef void (*PrepareFn)(void *user, engine::Page &page);	/* before every layout */
	typedef void (*TurnFn)(void *user, int dir, bool wrap);		/* an arrow (wrap false) or a shoulder (true) */

	ListView(Frame *owner, char *title, ItemFn item, PickFn pick, void *user, ButtonFunc back);
	~ListView();

	enum { SLOTS = STD_LIST_ROWS, BUTTONS = 2 + SLOTS, MAX_TABS = 6 };	/* 0 Prev, 1 Next, then the item rows */

	/* Set up once, after the constructor. Tabs are Pool::tab buttons after the item buttons; the
	 * page's curTab is lit. useState: the list's top, count and focus live in the frame's state. */
	void setTabs(const engine::Tab *tabs, int n, TabFn fn);
	void setHooks(PrepareFn prepare, TurnFn turn);
	void useState(engine::ListState *s);
	/* The pictures of items with ListItem::pic: drawOverlay calls fn with each one's box (engine::listPicBox) */
	typedef void (*PictureFn)(void *user, int index, Graphics &gfx, int x, int y, int w, int h);
	void setPicture(PictureFn fn) { pictureFn = fn; }

	/* New contents: n items, the window back at the top. Lays out and updates the buttons. */
	void setCount(int n);
	/* Lays out the list as its state is now and puts the buttons on it (no focus change). */
	void relayout(void);
	/* relayout, then the frame's default focus: the layout's, or with no item the lit tab. */
	void refresh(void);
	/* Per drawn frame, before the components draw: the list repeat and the focused row's full name.
	 * Returns the input, so the frame can act on the keys the view does not (sort). */
	PageInput update(void);
	/* Turn (the frame's Frame::turn): the previous / next page, stopping at the first and last
	 * (the hook's own way with setHooks); the focus starts again on the new page. With tabs (setTabs) a
	 * Turn from the page keys only (Focus::turnByPageKey) is the previous / next tab instead, always round
	 * the ends (engine::tabStep with wrap, not the TabWrap setting): the tab's TabFn, as A on it. */
	void turn(int dir);
	/* The NavFunc of the item rows (issue #17): Left and Right on a row are Turn (previous / next page, through
	 * Focus::pressTurn, so turn(dir) runs as for L / R, focus then on the new page's first row); the first page's
	 * Left and the last page's Right do nothing. One page per press: Left and Right do not repeat while held.
	 * Up and Down: false (the links). A frame that sets its own NavFunc on the rows calls this from it. */
	static bool rowNav(Button *self, int direction);
	/* After the components: folder icons, pictures, arrows, scroll thumb, texts. */
	void drawOverlay(Graphics &gfx) const;

	engine::ListState &list(void) { return *st; }
	const engine::Layout &laid(void) const { return lay; }
	/* Item row k's button (k = 0 .. SLOTS-1), and the row of a button (-1 for none). */
	Button *item(int k) const { return button[2 + k]; }
	int itemRow(const Button *b) const;
	/* The first item's button, for the frame's default focus. */
	Button *firstItem(void) const { return button[2]; }
	int top(void) const { return st->top; }

private:
	void layout(void);
	void apply(void);
	int control(int i) const;
	Button *buttonOf(const engine::Control &c) const;
	static void click(void *self, int tag);
	void turn(int dir, bool wrap);
	void link(void) const;

	Frame *frame;
	Pool pool;
	engine::ListState own, *st;
	engine::ListSpec spec;
	engine::Row row;
	engine::Page page;
	engine::Layout lay;
	ItemFn itemFn;
	PickFn pickFn;
	TabFn tabFn;
	PrepareFn prepareFn;
	TurnFn turnFn;
	PictureFn pictureFn;
	void *user;
	ButtonFunc backFn;
	Button *button[BUTTONS];
	int ctl[BUTTONS];
	char *text[BUTTONS];
	Button *tabB[MAX_TABS];
	char *tabText[MAX_TABS];
	int nTabs;
};

} /* namespace glue */
} /* namespace menu */

#endif
