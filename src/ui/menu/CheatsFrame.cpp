/**
 * WiiStation - CheatsFrame.cpp
 * The Cheats page and its Value page (CheatsFrame.h; Docs/plans/CHEATS_PLAN.md 4). Every control is the menu
 * framework's: nothing here has a coordinate or draws a glyph.
 *
 *   Cheats                                     On      the Cheats setting (in memory, like any settings row)
 *   [] Adaman Hat Codes                                a group (engine::groupRows): A opens and closes it
 *        Select Ability 1                      On      a cheat: A turns it on or off (the enabled list)
 *             Auto-Potion                Selected      its options while it is on: A picks one
 *   Spyro color changing codes 'RGB' RED       On
 *        Value                                 128     a range: A opens the Value page
 *   [facts strip: the focused row's name, state, choices, how it runs, its Description]
 *
 * The page reads the whole .cht file once when it opens (cheats_index_open, MEM2) and frees it when it closes.
 * Option names and descriptions come from the bodies of the cheats on screen (a few small reads, cached).
**/

#include <stdio.h>
#include <string.h>
#include "MenuGlue.h"
#include "MenuPageView.h"
#include "MenuContext.h"
#include "MenuEngine.h"	/* before Button.h: its include guard is BUTTON_H, a name the engine uses */
#include "CheatsFrame.h"
#include "MainFrame.h"
#include "RomInfo.h"
#include "../libgui/Button.h"
#include "../libgui/LoadingBar.h"
#include "../libgui/MessageBox.h"
#include "../libgui/FocusManager.h"
#include "../../wii/wiiSXconfig.h"

extern "C" {
#include "../../features/cheats/cheats.h"
#include "../../features/cheats/cheats_wii.h"
}

namespace eng = menu::engine;

extern MenuContext *pMenuContext;
extern char CdromId[10];
extern "C" void SysPrintf(const char *fmt, ...);

enum { SLOTS = menu::glue::ListView::SLOTS, NAME_LEN = 128, VALUE_LEN = 24, BODY_CACHE = 4,
       BODY_MAX = 256 * 1024, LINE_LEN = 160 };

/*  The list  */

static cheat_index ix;
static bool ixOpen;
static menu::glue::ListView *view;
static eng::ListState st;
static char title[NAME_LEN], subtitle[24];	/* the game's name, and its disc ID under it (Q85) */
static eng::ListItem items[SLOTS];
static char itemText[SLOTS][NAME_LEN], itemValue[SLOTS][VALUE_LEN];
static eng::ListRow rows[SLOTS];
static int rowFirst, rowShown;		/* rows[] holds the shown rows rowFirst .. rowFirst + rowShown - 1 */
static unsigned gen;				/* bumped by every change: the facts are made again */

static const char *const ON = "On", *const OFF = "Off";
static const char *const SELECTED = "Selected";	/* the chosen option of a pick-one cheat (Q87) */
/* The achievements block cheats (cheat_block, Q81): row 0 then reads "Cheats  Off: Official achievements" */
static const char *const BLOCKED = "Off: Official achievements";

/* The bodies of the cheats on screen (option names, descriptions): read once each, MEM2 */
static struct { int entry; char *body; } cache[BODY_CACHE];
static int cacheNext;

static void cacheFree()
{
	for (int i = 0; i < BODY_CACHE; i++)
	{
		if (cache[i].body)
			CHEATS_FREE(cache[i].body);
		cache[i].body = NULL;
		cache[i].entry = -1;
	}
}

/* Entry e's body, or "" when it cannot be read */
static const char *bodyOf(int e)
{
	for (int i = 0; i < BODY_CACHE; i++)
		if (cache[i].body && cache[i].entry == e)
			return cache[i].body;
	const cheat_entry &ce = ix.e[e];
	if (ce.len >= BODY_MAX)
		return "";
	char *b = (char*)CHEATS_ALLOC(ce.len + 1);
	FILE *f = b ? cheats_open_file() : NULL;
	if (!f || cht_body(f, &ce, b, (int)ce.len + 1) < 0)
	{
		if (f) fclose(f);
		if (b) CHEATS_FREE(b);
		return "";
	}
	fclose(f);
	const int k = cacheNext;
	cacheNext = (cacheNext + 1) % BODY_CACHE;
	if (cache[k].body)
		CHEATS_FREE(cache[k].body);
	cache[k].entry = e;
	cache[k].body = b;
	return b;
}

/* The groups: entry names, open bits, the option rows of a cheat that is on */
static const char *entryName(void *, int e) { return cht_name(&ix, e); }
static bool groupOpen(void *, int e, int depth) { return (ix.e[e].open >> depth) & 1; }
static int entryOptions(void *, int e)
{
	const cheat_entry &ce = ix.e[e];
	if (!(ce.flags & CHEAT_F_ON))
		return 0;
	return (ce.flags & CHEAT_F_RANGE) ? 1 : ce.options;
}
static eng::GroupSpec groupSpec()
{
	eng::GroupSpec g;
	g.count = ixOpen ? ix.n : 0;
	g.name = entryName;
	g.open = groupOpen;
	g.options = entryOptions;
	g.ctx = NULL;
	return g;
}

static void copyName(char *out, const char *name, int len)
{
	if (len > NAME_LEN - 1)
		len = NAME_LEN - 1;
	memcpy(out, name, (size_t)len);
	out[len] = 0;
}

/* A cheat's choice as shown: its range value, or its option's name */
static void choiceText(int e, char *out, int size)
{
	const cheat_entry &ce = ix.e[e];
	if (ce.flags & CHEAT_F_RANGE)
		snprintf(out, (size_t)size, "%u", (unsigned)cht_value(&ce, NULL));
	else if (!ce.options || cht_option(bodyOf(e), ce.value, out, size, NULL) < 0)
		snprintf(out, (size_t)size, "-");
}

/* Before every layout: the count, and the shown rows' items (index 0 is the Cheats setting, then the tree) */
static void prepare(void *, eng::Page &page)
{
	page.subtitle = subtitle[0] ? subtitle : NULL;
	const eng::GroupSpec g = groupSpec();
	rowFirst = st.top > 0 ? st.top - 1 : 0;
	const int all = eng::groupRows(g, rowFirst, rows, SLOTS);
	st.count = 1 + all;
	if (st.top >= st.count)
	{	/* the list got shorter than the page it was on (a group closed): its last page */
		st.top = (st.count - 1) / SLOTS * SLOTS;
		rowFirst = st.top > 0 ? st.top - 1 : 0;
		eng::groupRows(g, rowFirst, rows, SLOTS);
	}
	rowShown = all - rowFirst < SLOTS ? all - rowFirst : SLOTS;
	for (int k = 0; k < SLOTS; k++)
	{
		const int index = st.top + k;
		eng::ListItem &it = items[k];
		memset(&it, 0, sizeof it);
		it.text = itemText[k];
		itemText[k][0] = itemValue[k][0] = 0;
		if (index == 0)
		{
			snprintf(itemText[k], NAME_LEN, "Cheats");
			it.value = cheats_block_text() ? BLOCKED : cheatsSetting ? ON : OFF;
			continue;
		}
		const int r = index - 1 - rowFirst;
		if (r < 0 || r >= rowShown)
			continue;
		const eng::ListRow &lr = rows[r];
		const cheat_entry &ce = ix.e[lr.entry];
		it.depth = lr.depth;
		switch (lr.kind)
		{
		case eng::LROW_GROUP:
			copyName(itemText[k], lr.name, lr.len);
			it.folder = true;
			break;
		case eng::LROW_ENTRY:
			copyName(itemText[k], lr.name, lr.len);
			it.dim = (ce.flags & CHEAT_F_UNSUPPORTED) != 0;
			it.value = it.dim ? "Can't run" : (ce.flags & CHEAT_F_ON) ? ON : OFF;
			break;
		case eng::LROW_OPTION:
			if (ce.flags & CHEAT_F_RANGE)
			{
				snprintf(itemText[k], NAME_LEN, "Value");
				choiceText(lr.entry, itemValue[k], VALUE_LEN);
				it.value = itemValue[k];
			}
			else
			{
				if (cht_option(bodyOf(lr.entry), lr.option, itemText[k], NAME_LEN, NULL) < 0)
					snprintf(itemText[k], NAME_LEN, "Option %d", lr.option + 1);
				it.value = ce.value == lr.option ? SELECTED : NULL;
			}
			break;
		}
	}
}

static void listItem(void *, int index, eng::ListItem &out)
{
	const int k = index - st.top;
	if (k >= 0 && k < SLOTS)
		out = items[k];
}

/* The row of list item index (index >= 1), from the shown rows */
static const eng::ListRow *rowAt(int index)
{
	const int r = index - 1 - rowFirst;
	return r >= 0 && r < rowShown ? &rows[r] : NULL;
}

/* Turns cheat e on (with its choice) or off; the list is what the card has afterwards */
static void setCheat(int e, bool on)
{
	cheat_entry &ce = ix.e[e];
	const char *name = cht_name(&ix, e);
	uint32_t v = 0;
	int has = 0;
	if (on && (ce.flags & CHEAT_F_RANGE))
	{
		ce.value = (int32_t)cht_value(&ce, NULL);	/* held to lo .. hi */
		v = (uint32_t)ce.value;
		has = 1;
	}
	else if (on && ce.options)
	{
		if (ce.value < 0 || ce.value >= ce.options)
			ce.value = 0;
		v = cht_value(&ce, bodyOf(e));
		has = 1;
	}
	if (cheats_set_entry(&ce, name, on ? 1 : 0, has, v) < 0 && on)
		menu::MessageBox::getInstance().setMessage("The cheat could not be turned on (perf.log says why)");
	if (cheats_enabled(name, NULL, NULL))
		ce.flags |= CHEAT_F_ON;
	else
		ce.flags &= ~CHEAT_F_ON;
	gen++;
}

static int valueEntry;		/* the cheat the Value page is for */
static void valueOpen(int e);

static void listPick(void *, int index)
{
	if (index == 0)
	{
		if (cheats_block_text())
		{	/* the setting is not what keeps them off: say what does */
			menu::MessageBox::getInstance().setMessage("No cheat runs while Official achievements are on. "
				"OfficialCheats = 1 in settings.ini allows them (never in Hardcore).");
			return;
		}
		cheatsSetting = !cheatsSetting;
		cheats_setting_changed();
		gen++;
		view->relayout();
		return;
	}
	const eng::ListRow *lr = rowAt(index);
	if (!lr)
		return;
	cheat_entry &ce = ix.e[lr->entry];
	switch (lr->kind)
	{
	case eng::LROW_GROUP:
		ce.open ^= (uint8_t)(1u << lr->depth);
		gen++;
		break;
	case eng::LROW_ENTRY:
		if (ce.flags & CHEAT_F_UNSUPPORTED)
		{
			char msg[96];
			snprintf(msg, sizeof msg, "WiiStation cannot run this cheat: it uses code type %02X", ce.bad);
			menu::MessageBox::getInstance().setMessage(msg);
			return;
		}
		setCheat(lr->entry, !(ce.flags & CHEAT_F_ON));
		break;
	case eng::LROW_OPTION:
		if (ce.flags & CHEAT_F_RANGE)
		{
			st.focus = index;		/* Done comes back to this row (valueDone) */
			valueOpen(lr->entry);
			return;
		}
		ce.value = lr->option;
		setCheat(lr->entry, true);
		break;
	}
	st.focus = index;
	view->relayout();
}

static void listClose()
{
	if (ixOpen)
		cheats_index_close(&ix);
	ixOpen = false;
	cacheFree();
	pMenuContext->setActiveFrame(MenuContext::FRAME_CURRENTROM);
}

/*  The facts strip  */

static struct {
	int index;
	unsigned gen;
	char title[NAME_LEN];
	char val[STD_FACTS_N][48];
	char line[eng::FACTS_LINES][LINE_LEN];
	menu::glue::FactsText t;
} facts = { -1, 0 };

static void factsVal(int k, const char *key, const char *text)
{
	char buf[48];
	eng::FactsBox b;
	eng::factsLayout(b);
	facts.t.key[k] = key;
	snprintf(facts.val[k], sizeof facts.val[k], "%s",
	         eng::fitText(menu::glue::METRICS, text, (float)STD_FACTS_PX / 24.0f, b.cell[k].valRoom, buf, sizeof buf));
	facts.t.val[k] = facts.val[k];
}

static void factsTitle(const char *text)
{
	char buf[NAME_LEN];
	eng::FactsBox b;
	eng::factsLayout(b);
	snprintf(facts.title, sizeof facts.title, "%s",
	         eng::fitText(menu::glue::METRICS, text, (float)STD_FACTS_TITLE_PX / 24.0f, b.titleRoom, buf, sizeof buf));
	facts.t.title = facts.title;
}

static void factsLines(const char *text, int from)
{
	eng::FactsBox b;
	eng::factsLayout(b);
	facts.t.from = from;
	facts.t.lines = eng::factsWrap(menu::glue::METRICS, b, text, from, &facts.line[0][0], LINE_LEN);
	for (int i = 0; i < facts.t.lines; i++)
		facts.t.line[i] = facts.line[i];
}

/* The facts of list item index: the setting, a group (its cheats and how many are on), or a cheat */
static void factsMake(int index)
{
	memset(&facts.t, 0, sizeof facts.t);
	if (index == 0)
	{
		if (const char *why = cheats_block_text())
		{
			factsTitle(why);
			factsLines("No cheat runs while Official achievements are on; this list keeps what you turn on. "
			           "OfficialCheats = 1 in settings.ini allows cheats in Official mode (never in Hardcore).", 0);
			return;
		}
		factsTitle("Cheats");
		factsLines(cheatsSetting ? "On: the cheats turned on in this list run while the game plays. A turns them all off."
		                         : "Off: no cheat runs, whatever this list has on. A runs the cheats turned on here.", 0);
		return;
	}
	const eng::ListRow *lr = rowAt(index);
	if (!lr)
		return;
	const int e = lr->entry;
	const cheat_entry &ce = ix.e[e];
	const char *name = cht_name(&ix, e);
	char text[NAME_LEN];
	if (lr->kind == eng::LROW_GROUP)
	{
		/* the group's path: the name up to the end of its own part */
		const char *p = name;
		for (int d = 0; d <= lr->depth && p; d++)
		{
			p = strchr(p, eng::GROUP_SEP);
			if (p && d < lr->depth)
				p++;
		}
		const int len = p ? (int)(p - name) : (int)strlen(name);
		int all = 0, on = 0;
		for (int i = e; i < ix.n && !strncmp(cht_name(&ix, i), name, (size_t)len) && cht_name(&ix, i)[len] == eng::GROUP_SEP; i++)
		{
			all++;
			on += (ix.e[i].flags & CHEAT_F_ON) != 0;
		}
		copyName(text, name, len);
		factsTitle(text);
		snprintf(text, sizeof text, "%d", all);
		factsVal(0, "Cheats", text);
		snprintf(text, sizeof text, "%d", on);
		factsVal(3, "On", text);
		return;
	}
	factsTitle(name);
	if (ce.flags & CHEAT_F_UNSUPPORTED)
		snprintf(text, sizeof text, "Can't run (type %02X)", ce.bad);
	else
		snprintf(text, sizeof text, "%s", !(ce.flags & CHEAT_F_ON) ? "Off" : cheats_block_text() ? "On (blocked)" :
		         cheatsSetting ? "On" : "On (Cheats Off)");
	factsVal(0, "State", text);
	if (ce.flags & CHEAT_F_RANGE)
		snprintf(text, sizeof text, "%d to %d", (int)ce.lo, (int)ce.hi);
	else if (ce.options)
		snprintf(text, sizeof text, "%d options", (int)ce.options);
	else
		snprintf(text, sizeof text, "None");
	factsVal(3, "Choices", text);
	char desc[LINE_LEN * eng::FACTS_LINES];
	if (cht_key(bodyOf(e), "Description", desc, sizeof desc) == 0 && desc[0])
	{
		factsLines(desc, 1);
		return;
	}
	choiceText(e, text, sizeof text);
	factsVal(1, "Value", (ce.flags & (CHEAT_F_RANGE)) || ce.options ? text : "-");
	factsVal(4, "Runs", (ce.flags & CHEAT_F_MANUAL) ? "Once" : "Every frame");
}

CheatsFrame::CheatsFrame()
{
	memset(&ix, 0, sizeof ix);
	for (int i = 0; i < BODY_CACHE; i++)
		cache[i].entry = -1;
	snprintf(title, sizeof title, "Cheats");
	view = new menu::glue::ListView(this, title, listItem, listPick, NULL, listClose);
	st.count = 0; st.slots = SLOTS; st.top = 0; st.focus = -1;
	view->useState(&st);
	view->setHooks(prepare, NULL);
}

CheatsFrame::~CheatsFrame()
{
	delete view;
	view = NULL;
	if (ixOpen)
		cht_free(&ix);
	ixOpen = false;
	cacheFree();
}

void CheatsFrame::turn(int dir) { view->turn(dir); }

void CheatsFrame::drawChildren(menu::Graphics &gfx)
{
	if (!isVisible())
		return;
	view->update();
	Frame::drawChildren(gfx);
	view->drawOverlay(gfx);

	int focused = -1;
	for (int k = 0; k < SLOTS && focused < 0; k++)
		if (view->item(k)->getFocus())
			focused = st.top + k;
	if (focused >= 0 && (focused != facts.index || gen != facts.gen))
	{
		facts.index = focused;
		facts.gen = gen;
		factsMake(focused);
	}
	eng::FactsBox b;
	eng::factsLayout(b);
	menu::glue::factsPanel(gfx, b);
	if (facts.index >= 0)
		menu::glue::factsText(b, facts.t);
}

void Func_Cheats()
{
	if (!requireLoadedIso())
		return;
	char serial[24];
	if (cht_serial(CdromId, serial, sizeof serial))
		snprintf(serial, sizeof serial, "%s", CdromId);
	if (ixOpen)
		cheats_index_close(&ix);
	ixOpen = false;
	cacheFree();
	if (!cheats_file()[0])
	{
		char msg[160];
		cheats_index_open(&ix);		/* logs the memory with no file, for the comparison */
		snprintf(msg, sizeof msg, "No cheats for this game: copy %s.cht from DuckStation's chtdb to wiistation/cheats/", serial);
		menu::MessageBox::getInstance().setMessage(msg);
		return;
	}
	menu::LoadingBar::getInstance().open();
	menu::LoadingBar::getInstance().showBar(0.0f, "Reading the cheats");
	const int n = cheats_index_open(&ix);
	menu::LoadingBar::getInstance().close();
	ixOpen = n >= 0;
	if (n <= 0)
	{
		if (ixOpen)
			cheats_index_close(&ix);
		ixOpen = false;
		menu::MessageBox::getInstance().setMessage(n < 0 ? "The cheats file could not be read" : "The cheats file has no cheats");
		return;
	}
	/* the title: the game's name (the file name less its tags), cut to the screen; the disc ID under it */
	char game[NAME_LEN], buf[NAME_LEN];
	romInfoTitle(game, sizeof game);
	snprintf(title, sizeof title, "%s", eng::fitText(menu::glue::METRICS, game[0] ? game : "Cheats", eng::grid::TEXT_SCALE,
	                                                 (int)(MENU_W - 2 * STD_LIST_X0), buf, sizeof buf));
	snprintf(subtitle, sizeof subtitle, "%s", serial);
	gen++;
	facts.index = -1;
	pMenuContext->setActiveFrame(MenuContext::FRAME_CHEATS);
	view->setCount(1 + eng::groupRows(groupSpec(), 0, NULL, 0));
	menu::Focus::getInstance().clearPrimaryFocus();
}

void Func_CheatsFirstValue()
{
	Func_Cheats();
	for (int e = 0; ixOpen && e < ix.n; e++)
		if ((ix.e[e].flags & (CHEAT_F_RANGE | CHEAT_F_UNSUPPORTED)) == CHEAT_F_RANGE)
		{
			valueOpen(e);
			return;
		}
}

/*  The Value page: a range cheat's value  */

static menu::glue::PageView *vview;
static eng::Page vpage;
static eng::Row vrows[3];
static eng::FooterHelp vhelp[3];
static eng::ActionButton doneAction;
static char vTitle[NAME_LEN], vRange[32];
static int vValue;

enum { V_RANGE, V_LIMITS, V_DONE };

static const char *const RANGE_HELP[2] = {
	"A on - or + changes the value by 1; hold A to change it faster.",
	"B or Done turns the cheat on with this value." };
static const char *const DONE_HELP[2] = { "Turns the cheat on with this value.", NULL };

static void valueLayout()
{
	const cheat_entry &ce = ix.e[valueEntry];
	memset(vrows, 0, sizeof vrows);
	memset(vhelp, 0, sizeof vhelp);
	vrows[V_RANGE].kind = eng::ROW_RANGE;
	vrows[V_RANGE].label = "Value";
	vrows[V_RANGE].lo = ce.lo;
	vrows[V_RANGE].count = ce.hi - ce.lo + 1;
	vrows[V_RANGE].value = vValue;
	vhelp[V_RANGE].line[0] = RANGE_HELP[0];
	vhelp[V_RANGE].line[1] = RANGE_HELP[1];
	snprintf(vRange, sizeof vRange, "%d to %d", (int)ce.lo, (int)ce.hi);
	vrows[V_LIMITS].kind = eng::ROW_READOUT;
	vrows[V_LIMITS].label = "Range";
	vrows[V_LIMITS].text = vRange;
	doneAction.text = "Done";
	vrows[V_DONE].kind = eng::ROW_BUTTONS;
	vrows[V_DONE].count = 1;
	vrows[V_DONE].actions = &doneAction;
	vhelp[V_DONE].line[0] = DONE_HELP[0];

	vpage.title = vTitle;
	vpage.rows = vrows;
	vpage.nRows = 3;
	vpage.logo = eng::LOGO_SPOT_BOTTOM;
	vpage.focus = eng::FOCUS_ROWS;
	vpage.standard = eng::DENSITY_REGULAR;
	vpage.footer = vhelp;
	if (!vview->show(vpage, true))
		SysPrintf("CheatValueFrame: the page does not fit the menu engine\n");
}

static void valueOpen(int e)
{
	const cheat_entry &ce = ix.e[e];
	const char *name = cht_name(&ix, e), *leaf = strrchr(name, eng::GROUP_SEP);
	valueEntry = e;
	vValue = (int)cht_value(&ce, NULL);
	snprintf(vTitle, sizeof vTitle, "%s", leaf ? leaf + 1 : name);
	pMenuContext->setActiveFrame(MenuContext::FRAME_CHEATVALUE);
	vview->hideAll();
	valueLayout();
	pMenuContext->getFrame(MenuContext::FRAME_CHEATVALUE)->setDefaultFocus(vview->startButton());
	menu::Focus::getInstance().clearPrimaryFocus();
}

static void valueDone()
{
	cheat_entry &ce = ix.e[valueEntry];
	if (vValue != ce.value || !(ce.flags & CHEAT_F_ON))
	{
		ce.value = vValue;
		setCheat(valueEntry, true);
	}
	/* refresh, not relayout: the page's default focus becomes the Value row (st.focus), which Done (an A
	 * press, so no Back memory) lands on; it used to be the row focused when the page opened */
	view->refresh();
	pMenuContext->setActiveFrame(MenuContext::FRAME_CHEATS);
}

static void valueAct(void *, int row, int slot)
{
	if (row == V_RANGE)
	{
		vValue = eng::rangeStep(vrows[V_RANGE], slot == 0 ? -1 : 1, vview->heldMs());
		vrows[V_RANGE].value = vValue;
		vview->show(vpage, true);
	}
	else if (row == V_DONE)
		valueDone();
}

CheatValueFrame::CheatValueFrame()
{
	vview = new menu::glue::PageView(this, valueAct, NULL, valueDone, "Value");
	setBackFunc(valueDone);
	setEnabled(true);
}

CheatValueFrame::~CheatValueFrame()
{
	delete vview;
	vview = NULL;
}

int CheatValueFrame::logoSpot() const { return eng::LOGO_SPOT_BOTTOM; }

void CheatValueFrame::drawChildren(menu::Graphics &gfx)
{
	if (!isVisible())
		return;
	vview->update(vpage);
	Frame::drawChildren(gfx);
}
