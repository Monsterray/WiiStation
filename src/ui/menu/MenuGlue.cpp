/**
 * WiiStation - MenuGlue.cpp
 *
 * The Wii side of the menu engine (see MenuGlue.h).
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

#include <string.h>

#include "MenuGlue.h"
#include "../libgui/IPLFont.h"
#include "../libgui/GraphicsGX.h"
#include "../libgui/FocusManager.h"
#include "../libgui/CursorManager.h"

namespace menu {
namespace glue {

static int textWidth(const char *s, float scale, void *)
{
	return IplFont::getInstance().getStringWidth((char*)s, scale);
}

static int textHeight(const char *s, float scale, void *)
{
	return IplFont::getInstance().getStringHeight((char*)s, scale);
}

const engine::Metrics METRICS = { textWidth, textHeight, NULL };
const tf_font TEXT_FONT = { textWidth, NULL };

Pool::Pool(Frame *owner, int capacity) : frame(owner), e(new Entry[capacity]), n(0), cap(capacity)
{
}

Pool::~Pool()
{
	for (int i = 0; i < n; i++)
	{
		Cursor::getInstance().removeComponent(frame, e[i].b);
		delete e[i].b;
	}
	delete[] e;
}

Button *Pool::button(engine::CtrlRole role, int row, int slot, char **text, float x, float y, float w, float h,
                     ButtonFunc click, ButtonFunc ret)
{
	if (n >= cap)
		return NULL;
	Button *b = new Button(text, x, y, w, h);
	b->setActive(true);
	if (click) b->setClicked(click);
	if (ret) b->setReturn(ret);
	frame->add(b);
	Cursor::getInstance().addComponent(frame, b, x, x + w, y, y + h);
	e[n].b = b; e[n].role = role; e[n].row = row; e[n].slot = slot;
	n++;
	return b;
}

Button *Pool::tab(int t, char **text, ButtonFunc ret, ButtonCtxFunc click, void *ctx, int tag)
{
	Button *b = button(engine::ROLE_TAB, -1, t, text, 0.0f, 0.0f, 0.0f, 0.0f, 0, ret);
	if (b)
		b->setClickedCtx(click, ctx, tag);
	return b;
}

bool columnNav(Button *self, int direction)
{
	const engine::Layout *lay = static_cast<const engine::Layout *>(self->getNavData());
	const int d = direction == Focus::DIRECTION_UP ? engine::DIR_UP : direction == Focus::DIRECTION_DOWN ? engine::DIR_DOWN :
	              direction == Focus::DIRECTION_LEFT ? engine::DIR_LEFT : direction == Focus::DIRECTION_RIGHT ? engine::DIR_RIGHT : -1;

	if (!lay || d < 0)
		return false;
	for (int i = 0; i < lay->n; i++)
		if (lay->user[i] == self) {
			const int to = engine::columnStep(*lay, i, d);
			if (to >= 0 && lay->user[to])
				self->setNextFocus(direction, static_cast<Button *>(lay->user[to]));
			break;
		}
	return false;		/* focus moves by the link, as it always has */
}

Button *Pool::at(engine::CtrlRole role, int row, int slot) const
{
	for (int i = 0; i < n; i++)
		if (e[i].role == role && e[i].row == row && e[i].slot == slot)
			return e[i].b;
	return NULL;
}

void Pool::link(const engine::Layout &lay, Resolver of, bool inactiveToo) const
{
	linkControls(lay, [&](const engine::Control &c) { return of ? of(c) : at(c); }, inactiveToo);
}

void placeButton(Button *b, const engine::Control &c, bool engineState)
{
	b->setBounds(c.rect.x, c.rect.y, c.rect.w, c.rect.h);
	b->setVisible(true);
	b->setActive(engineState ? c.focusable : true);
	if (engineState)
		b->setSelected(c.selected);
}

PageInput readInput(void)
{
	PageInput in;
	in.sort = Focus::getInstance().sortPressed();
	return in;
}

/*  ListView  */

static char emptyText[1] = "";

ListView::ListView(Frame *owner, char *title, ItemFn item, PickFn pick, void *userData, ButtonFunc back)
	: frame(owner), pool(owner, BUTTONS + MAX_TABS), st(&own), itemFn(item), pickFn(pick), tabFn(NULL),
	  prepareFn(NULL), turnFn(NULL), pictureFn(NULL), user(userData), backFn(back), nTabs(0)
{
	memset(&lay, 0, sizeof lay);		/* if the first layout fails, controls 0 are inert */
	own.count = 0; own.slots = SLOTS; own.top = 0; own.focus = -1;
	engine::listViewPage(page, row, spec, st, title, itemFn, user);	/* the title centered; NULL with tabs */

	layout();					/* an empty list: every button is drawn inactive, at its box */
	for (int i = 0; i < BUTTONS; i++)
	{
		ctl[i] = control(i);
		text[i] = emptyText;
		const engine::Control &c = lay.c[ctl[i]];
		/* The arrows and the rows are the standard button, plain: an action, never lit */
		button[i] = pool.button(engine::ROLE_FREE, -1, i, &text[i],
		                        c.rect.x, c.rect.y, c.rect.w, c.rect.h, 0, back);
		button[i]->setClickedCtx(click, this, i);
		button[i]->setPlain(true);
		if (i >= 2)
		{
			button[i]->setLabelMode(Button::LABEL_SCROLLONFOCUS);
			button[i]->setNavData(this);
			button[i]->setNavFunc(rowNav);		/* Left / Right turn the page (a frame's own hook calls it too) */
		}
	}
	apply();
	frame->setDefaultFocus(button[2]);
	frame->setBackFunc(back);
	frame->setEnabled(true);
}

ListView::~ListView()
{
}

void ListView::setTabs(const engine::Tab *tabs, int n, TabFn fn)
{
	if (nTabs)
		return;						/* the pool holds one set of tab buttons */
	nTabs = n < MAX_TABS ? n : MAX_TABS;
	tabFn = fn;
	page.tabs = tabs;
	page.nTabs = nTabs;
	for (int t = 0; t < nTabs; t++)
	{
		/* the Settings tabs' button (Pool::tab): the current one stays lit. A tab acts on A; moving
		 * across them only moves the focus. The box comes from the layout (apply). */
		tabText[t] = (char*)tabs[t].text;
		tabB[t] = pool.tab(t, &tabText[t], backFn, click, this, BUTTONS + t);
	}
	relayout();
}

void ListView::setHooks(PrepareFn prepare, TurnFn turn)
{
	prepareFn = prepare;
	turnFn = turn;
}

void ListView::useState(engine::ListState *s)
{
	st = s;
	st->slots = SLOTS;		/* the buttons are SLOTS: a smaller window reads control -1 */
	spec.state = s;
}

int ListView::control(int i) const
{
	if (i == 0) return lay.slot[lay.list][0];
	if (i == 1) return lay.slot[lay.list][1];
	return lay.listItem[i - 2];
}

Button *ListView::buttonOf(const engine::Control &c) const
{
	if (c.role == engine::ROLE_TAB)
		return c.slot >= 0 && c.slot < nTabs ? tabB[c.slot] : NULL;
	const int id = int(&c - lay.c);
	for (int i = 0; i < BUTTONS; i++)
		if (ctl[i] == id)
			return button[i];
	return NULL;
}

int ListView::itemRow(const Button *b) const
{
	for (int k = 0; k < SLOTS; k++)
		if (button[2 + k] == b)
			return k;
	return -1;
}

void ListView::layout(void)
{
	if (prepareFn)
		prepareFn(user, page);
	if (engine::layoutPage(page, METRICS, lay) < 0)
		return;						/* keep the last good layout */
	engine::linkFocus(page, lay);
}

void ListView::link(void) const
{
	linkControls(lay, [this](const engine::Control &c) { return buttonOf(c); }, true);	/* shown or not */
}

/* The layout onto the buttons: boxes, text, label colour and room, active, and the focus links. */
void ListView::apply(void)
{
	for (int i = 0; i < BUTTONS; i++)
		ctl[i] = control(i);
	for (int i = 0; i < BUTTONS; i++)
	{
		const engine::Control &c = lay.c[ctl[i]];
		Button *b = button[i];
		placeButton(b, c, true);			/* active (a shown item or a live arrow) */
		if (i < 2)
			continue;							/* the arrows have no text */
		if (!c.focusable)
			b->setVisible(false);				/* a row past the end of the list is not drawn at all */
		text[i] = (char*)c.text;
		b->clearLabelFocusColor();
		if (c.dim)
		{
			b->setLabelColor(MC_GRAYED);			/* Recent: its device is not there */
			b->setLabelFocusColor(MC_ABSENT_FOCUS);	/* on the rose focus bar 160 gray did not read */
		}
		else if (c.folder)
			b->setLabelColor(MC_FOLDER);
		else
			b->setLabelColor(MC_WHITE);
		/* the name's room: from textX to textR, so a scrolling name stays left of the tag */
		b->setLabelScissor(c.full ? (int)(c.textX - c.rect.x) : 0);
		b->setLabelInsetRight(c.full ? (int)(c.rect.x + c.rect.w - c.textR) : -1);
	}
	for (int t = 0; t < nTabs; t++)
	{
		const int k = lay.tab[t];
		if (k >= 0)
			placeButton(tabB[t], lay.c[k], true);
		else
		{	/* no tab for this one (the layout always has them: kept for safety) */
			tabB[t]->setVisible(false);
			tabB[t]->setActive(false);
		}
	}
	link();
}

void ListView::relayout(void)
{
	layout();
	apply();
}

void ListView::refresh(void)
{
	relayout();
	Button *def = lay.defaultFocus >= 0 ? buttonOf(lay.c[lay.defaultFocus]) : NULL;
	if (!def && nTabs > 0 && page.curTab >= 0 && page.curTab < nTabs && lay.tab[page.curTab] >= 0)
		def = tabB[page.curTab];		/* an empty list: the lit tab */
	if (def)
		frame->setDefaultFocus(def);
}

void ListView::setCount(int n)
{
	st->count = n;
	st->top = 0;
	st->focus = st->top;
	refresh();
}

void ListView::turn(int dir, bool wrap)
{
	if (turnFn)
		turnFn(user, dir, wrap);
	else
	{
		engine::listTurn(*st, dir, wrap);
		st->focus = st->top;
		relayout();
	}
}

void ListView::click(void *self, int tag)
{
	ListView *v = (ListView*)self;
	if (tag >= BUTTONS)
	{
		if (v->tabFn)
			v->tabFn(v->user, tag - BUTTONS);
	}
	else if (tag >= 2)
		v->pickFn(v->user, v->st->top + tag - 2);
	else
		v->turn(tag ? 1 : -1, false);
}

void ListView::turn(int dir)
{
	if (Focus::getInstance().sortPressed())	/* sort + a Turn key in one frame: the sort only (as before step 0) */
		return;
	if (nTabs > 0 && tabFn && Focus::getInstance().turnByPageKey())
	{	/* a page with source tabs: the page keys step the lit tab, round the ends (as the tab row; not TabWrap) */
		const int t = engine::tabStep(page.curTab, nTabs, dir, true);
		if (t >= 0 && t < nTabs && t != page.curTab)
		{
			tabFn(user, t);
			Focus::getInstance().clearPrimaryFocus();
		}
		return;
	}
	turn(dir, false);		/* the page keys and a row's Left / Right stop at the first and last page */
	Focus::getInstance().clearPrimaryFocus();
}

bool ListView::rowNav(Button *self, int direction)
{
	const ListView *v = (const ListView*)self->getNavData();
	const int dir = direction == Focus::DIRECTION_LEFT ? -1 : direction == Focus::DIRECTION_RIGHT ? 1 : 0;
	if (!v || !dir)
		return false;
	engine::ListState t = *v->st;		/* the first page's Left and the last page's Right do nothing */
	engine::listTurn(t, dir, false);
	if (t.top != v->st->top)
		Focus::getInstance().pressTurn(dir);	/* Turn this frame: Frame::turn, then turn(dir) as for L / R */
	return true;
}

PageInput ListView::update(void)
{
	const PageInput in = readInput();
	Focus::getInstance().setListRepeat(true);	/* Up and Down repeat while held, in every list */
	/* the focused row scrolls its whole name, the others show the cut one */
	for (int i = 2; i < BUTTONS; i++)
	{
		const engine::Control &c = lay.c[ctl[i]];
		text[i] = (char*)(c.full && button[i]->getFocus() ? c.full : c.text);
	}
	return in;
}

void fill(Graphics &gfx, int x, int y, int w, int h, GXColor c)
{
	gfx.setTEV(GX_PASSCLR);
	gfx.setColor(c);
	gfx.enableBlending(true);
	gfx.fillRect(x, y, w, h);
}

void frame(Graphics &gfx, int x, int y, int w, int h, int from, int to, GXColor c)
{
	gfx.setTEV(GX_PASSCLR);
	gfx.setColor(c);
	gfx.enableBlending(true);
	gfx.frameBox((float)x, (float)y, (float)(x + w), (float)(y + h), from, to);
}

void factsPanel(Graphics &gfx, const engine::FactsBox &b)
{
	fill(gfx, b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0, MC_PANEL);
	fill(gfx, b.x0, b.y0, b.x1 - b.x0, 1, MC_PANEL_EDGE);
}

void factsText(const engine::FactsBox &b, const FactsText &t)
{
	IplFont &font = IplFont::getInstance();
	const engine::Metrics &m = METRICS;
	if (t.title)
	{
		font.drawInit(MC_WHITE);
		font.drawString(b.titleX, b.titleY, (char*)t.title, (float)STD_FACTS_TITLE_PX / 24.0f, false);
	}
	const float scale = (float)STD_FACTS_PX / 24.0f;
	for (int c = 0; c < STD_FACTS_N; c++)
	{
		if (!t.key[c])
			continue;
		font.drawInit(MC_ROW_TEXT);
		font.drawString(b.cell[c].keyR - m.width(t.key[c], scale, m.ctx), b.cell[c].y, (char*)t.key[c], scale, false);
		font.drawInit(MC_WHITE);
		font.drawString(b.cell[c].valX, b.cell[c].y, (char*)(t.val[c] ? t.val[c] : ""), scale, false);
	}
	for (int i = 0; i < t.lines && t.from + i < engine::FACTS_LINES; i++)
	{
		if (!t.line[i])
			continue;
		font.drawInit(MC_WHITE);
		font.drawString(b.lineX, b.cell[t.from + i].y, (char*)t.line[i], scale, false);
	}
}

void shotPanel(Graphics &gfx, const engine::ShotBox &b)
{
	fill(gfx, b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0, MC_PANEL);	/* the facts strip's panel */
	fill(gfx, b.x0, b.y0, b.x1 - b.x0, 1, MC_PANEL_EDGE);
}

void shotText(const engine::ShotBox &b, const engine::ShotText &t)
{
	IplFont &font = IplFont::getInstance();
	if (t.title)
	{	/* the heading: the slot's name, in place of a page title */
		font.drawInit(MC_WHITE);
		font.drawString(b.textX, b.titleY, (char*)t.title, (float)STD_SHOT_TITLE_PX / 24.0f, false);
	}
	const float scale = (float)STD_SHOT_PX / 24.0f;
	for (int i = 0; i < t.n; i++)
	{
		const engine::ShotLine &l = t.line[i];
		if (l.key)
		{	/* bold, as the Game Loaded box's keys */
			font.drawInit(MC_ROW_TEXT);
			font.drawStringBold(b.textX, l.y, (char*)l.key, scale, false);
		}
		font.drawInit(MC_WHITE);
		font.drawString(t.valX, l.y, (char*)l.text, scale, false);
	}
}

/* What the buttons do not draw: the folder icons, the arrow glyphs, the scroll thumb (to scale
 * between the arrows) and every text the layout holds (path, count, tag, note, title). */
void ListView::drawOverlay(Graphics &gfx) const
{
	const GXColor gold = MC_FOLDER, white = MC_WHITE, dim = MC_DEAD;

	for (int k = 0; k < SLOTS; k++)
	{
		if (lay.listItem[k] < 0)
			continue;
		const engine::Control &c = lay.c[lay.listItem[k]];
		if (c.pic && pictureFn)
		{
			int x, y, w, h;
			engine::listPicBox(c, &x, &y, &w, &h);
			pictureFn(user, st->top + k, gfx, x, y, w, h);
		}
		if (!c.folder)
			continue;
		/* the icon keeps its place before the name: a group's indent (ListItem::depth) moves both */
		const int x = (int)(c.textX - (float)(STD_LIST_FOLDER_X - STD_LIST_ICON_X)), y = (int)c.rect.y + ((int)c.rect.h - 14) / 2;
		fill(gfx, x, y, 8, 4, gold);			/* the tab */
		fill(gfx, x, y + 3, 20, 11, gold);	/* the folder */
	}

	if (lay.list >= 0 && lay.slot[lay.list][0] >= 0 && lay.slot[lay.list][1] >= 0)
	{
		const engine::Control &prev = lay.c[lay.slot[lay.list][0]], &next = lay.c[lay.slot[lay.list][1]];
		for (int p = 0; p < 2; p++)
		{
			const engine::Control &c = p ? next : prev;
			const int cx = (int)c.rect.x + (int)c.rect.w / 2, cy = (int)c.rect.y + (int)c.rect.h / 2;
			for (int r = 0; r < 4; r++)
			{
				const int w = 2 * (p ? 4 - r : r + 1);
				fill(gfx, cx - w / 2, cy - 4 + 2 * r, w, 2, c.focusable ? white : dim);
			}
		}
		const int y0 = (int)(prev.rect.y + prev.rect.h) + 2, y1 = (int)next.rect.y - 2, track = y1 - y0;
		const int x = (int)prev.rect.x;
		const engine::Thumb th = engine::scrollThumb(*st, y0, y1);	/* by page: a drag maps back to it */
		fill(gfx, x + 5, y0, 2, track, MC_PANEL_EDGE);
		fill(gfx, x + 2, th.y, 8, th.h, th.live ? MC_ROW_TEXT : dim);
	}

	IplFont &font = IplFont::getInstance();
	for (int i = 0; i < lay.n; i++)
	{
		const engine::Control &c = lay.c[i];
		if (c.kind != engine::CTRL_TEXT || !c.text)
			continue;
		/* the header's texts are on the light background, the rows' on the dark buttons */
		font.drawInit(c.role == engine::ROLE_TITLE ? MC_TEXT :
		              c.role == engine::ROLE_SUBTITLE ? MC_TEXT :
		              c.role == engine::ROLE_FREE_TEXT ? MC_TEXT : MC_ROW_TEXT);
		font.drawString((int)c.rect.x, (int)c.rect.y, (char*)c.text, c.scale, false);
	}
}


void appendBounded(char *dst, size_t dstSize, const char *src)
{
	size_t used = strlen(dst);
	if (used < dstSize - 1)
		strncat(dst, src, dstSize - used - 1);
}

} /* namespace glue */
} /* namespace menu */
