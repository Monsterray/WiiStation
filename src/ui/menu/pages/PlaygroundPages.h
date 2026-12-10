/**
 * WiiStation - pages/PlaygroundPages.h
 *
 * The tables of the Playground (debug builds only: Advanced > Input > Playground, menupage 80-88). The Playground
 * shows every menu widget in every state, so a change to the framework can be looked at in one place. Its pages:
 *
 *   0 Playground      the index (a PageView): one button per sub-page
 *   1 Button Styles   an Editor: each Button style in each state (Normal, Focused, Lit, Lit + Focused, Inactive)
 *   2 Button Options  an Editor: fit to the label, a maximum width, the label modes, heights, a picture, colors
 *   3 Rows: Regular   a PageView: Toggle, Choice, Flags, Cycle, Range and Buttons rows
 *   4 Rows: Compact   a PageView: small cycles, a choice with an action, inactive buttons, a readout
 *   5 Lists and Tabs  a ListView: source tabs, folders, tags, notes, groups, values, pictures, three pages
 *   6 Popups          a PageView whose buttons open the message box, Game Loaded, a fading note, a notice, the loading bar
 *   7 Colors          a Board: the shared colors of MenuColors.h
 *   8 Fonts           a Board: the text sizes of the standard
 *
 * Plain data and the page builder, nothing that needs the Wii: PlaygroundFrame.cpp builds its pages here and the host
 * test (tests/menu_pages_test.cpp) lays the same pages out and checks them. Docs/reference/MENU_WIDGETS.md is the guide.
**/

#ifndef PLAYGROUNDPAGES_H
#define PLAYGROUNDPAGES_H

#include <stdio.h>
#include <string.h>
#include "../MenuEngine.h"
#include "FreePages.h"

namespace eng = menu::engine;

/* The sub-pages, in menupage order (PG_MENUPAGE + sub) */
enum PgSub { PG_INDEX = 0, PG_STYLES, PG_OPTIONS, PG_ROWS, PG_COMPACT, PG_LISTS, PG_POPUPS, PG_COLORS, PG_FONTS, PG_COUNT };
enum { PG_MENUPAGE = 80 };

static const char *const PG_TITLES[PG_COUNT] = {
	"Playground", "Button Styles", "Button Options", "Rows: Regular", "Rows: Compact",
	"Lists and Tabs", "Popups", "Colors", "Fonts"
};

/* The view that shows each sub-page: each kind is a frame of its own (PlaygroundFrame.h). */
enum PgView { PGV_PAGE, PGV_EDITOR, PGV_LIST, PGV_BOARD, PGV_COUNT };
static const PgView PG_VIEW[PG_COUNT] = {
	PGV_PAGE, PGV_EDITOR, PGV_EDITOR, PGV_PAGE, PGV_PAGE, PGV_LIST, PGV_PAGE, PGV_BOARD, PGV_BOARD
};

/* A Turn (L / R) steps the sub-pages 1..8 and wraps; the index is not in the loop. */
static inline int pgTurn(int sub, int dir)
{
	int s = sub + (dir < 0 ? -1 : 1);
	if (s < PG_STYLES) s = PG_COUNT - 1;
	if (s >= PG_COUNT) s = PG_STYLES;
	return s;
}

/* The marks of a PageView button (glue::PageView::TOGGLE, CYCLE, FLAT; PlaygroundFrame.cpp checks they match). */
enum { PG_MARK_TOGGLE = 1, PG_MARK_CYCLE = 2, PG_MARK_FLAT = 4 };

/* ---- The PageView sub-pages ---- */

/* What the rows show. The frame keeps it; a click changes it and the page is built again. */
struct PgState {
	int toggle;			/* Rows: Toggle, 0 or 1 */
	int choice;			/* Rows: Choice, 0..2 */
	unsigned flags;		/* Rows: Flags, bit k lit */
	int cycle;			/* Rows: Cycle, 0..3 */
	int range;			/* Rows: Range, 0..100 */
	int cards[2];		/* Compact: the two small cycles, 0..2 */
	int yesNo;			/* Compact: the choice with an action, 0 or 1 */
	int device;			/* Compact: the choice with an inactive button, 0..3 */
	const char *answer;	/* Popups: what the last box answered */
};
static const PgState PG_STATE0 = { 1, 1, 1u, 2, 75, { 1, 0 }, 1, 0, "Nothing asked yet" };

struct PgBuilt {
	eng::Page page;
	eng::Row rows[eng::MAX_ROWS];
	eng::FooterHelp footer[eng::MAX_ROWS];
	eng::ActionButton actions[eng::MAX_ROWS][eng::MAX_SLOTS];
	const char *names[eng::MAX_ROWS][eng::MAX_SLOTS];
	unsigned char marks[eng::MAX_ROWS][eng::MAX_SLOTS];
	bool noLit[eng::MAX_ROWS];		/* a row of actions: the frame shows none of its buttons lit */
	char rangeText[12];
};

/* The index: label, the buttons, and the sub-page each opens */
enum { PG_INDEX_ROWS = 5 };
static const char *const PG_INDEX_LABEL[PG_INDEX_ROWS] = { "Buttons", "Rows", "Lists", "Popups", "Look" };
static const char *const PG_INDEX_TEXT[PG_INDEX_ROWS][2] = {
	{ "Styles", "Options" }, { "Regular", "Compact" }, { "Lists and Tabs", NULL }, { "Popups", NULL }, { "Colors", "Fonts" }
};
static const int PG_INDEX_GO[PG_INDEX_ROWS][2] = {
	{ PG_STYLES, PG_OPTIONS }, { PG_ROWS, PG_COMPACT }, { PG_LISTS, -1 }, { PG_POPUPS, -1 }, { PG_COLORS, PG_FONTS }
};
static const char *const PG_INDEX_HELP[PG_INDEX_ROWS][2] = {
	{ "Styles: every Button style in every state. Options: sizes, label modes, colors.", NULL },
	{ "The row kinds of a standard page, at the Regular and the Compact density.", "Each button changes what its row shows." },
	{ "A list view with source tabs and three pages of items.", NULL },
	{ "The message box, Game Loaded, a fading note, a notice card, the loading bar.", NULL },
	{ "Colors: the shared colors of MenuColors.h. Fonts: the text sizes of the standard.", NULL },
};

/* Rows: Regular */
enum { PGR_TOGGLE, PGR_CHOICE, PGR_FLAGS, PGR_CYCLE, PGR_RANGE, PGR_BUTTONS, PGR_COUNT };
static const char *const PG_ONOFF[2] = { "Off", "On" };
static const char *const PG_LEVELS[3] = { "Low", "Medium", "High" };
static const char *const PG_FLAGS[3] = { "Audio", "XA", "CDDA" };
static const char *const PG_CYCLE[4] = { "Hold", "Linear", "Cubic", "Gaussian" };
static const char *const PG_ACTS[2] = { "Action", "Popups" };
static const char *const PG_ROWS_HELP[PGR_COUNT][2] = {
	{ "Toggle: its two names as touching segments, the current one lit.", "A press on either flips it. Use it for an on/off setting." },
	{ "Choice: every value at once, the current one lit. A press picks one.", "Use it for 2 to 4 values that each fit." },
	{ "Flags: separate buttons, each lit when on. A press flips one.", "Use them for settings that are on or off on their own." },
	{ "Cycle: one button with arrows that steps through its values and wraps.", "Use it for more values than a Choice holds." },
	{ "Range: - and + around a number, no wrap. Hold A to step faster.", "Use it for a number with many values (a volume, a cheat's value)." },
	{ "Buttons: actions. Action shows a fading note; Popups opens that page.", "An action is never lit." },
};

/* Rows: Compact */
enum { PGC_CARDS, PGC_YESNO, PGC_DEVICE, PGC_GAME, PGC_PAGES, PGC_SEGS, PGC_READOUT, PGC_COUNT };
static const char *const PG_CARD_TYPES[3] = { "Off", "Shared", "Per Game" };
static const char *const PG_CARD_PREFIX[2] = { "1", "2" };
static const char *const PG_YESNO_RUN[3] = { "No", "Yes", "Run" };
static const char *const PG_DEVICES[4] = { "SD", "USB", "Card A", "Card B" };
static const char *const PG_SAVE_TO[3] = { "SD", "USB", "This Game" };
static const char *const PG_SUBPAGES[3] = { "Styles", "Lists", "Popups" };
static const int PG_SUBPAGES_GO[3] = { PG_STYLES, PG_LISTS, PG_POPUPS };
static const char *const PG_SEGS[2] = { "SD", "USB" };
static const char *const PG_COMPACT_HELP[PGC_COUNT][2] = {
	{ "Small cycles: a text in front of each (Memcard Type: 1 and 2).", "Use them for two short settings of one kind on one row." },
	{ "A choice with an action at its end (Boot Through BIOS + Execute BIOS).", "No and Yes are the choice; Run is an action, never lit." },
	{ "A choice with an inactive button: drawn, never focused.", "Card A cannot be picked here." },
	{ "Buttons with an inactive one: This Game needs a loaded game.", NULL },
	{ "Sub-page buttons with no label (Settings: Advanced, Achievements, Memory).", "Each opens that Playground page." },
	{ "Two segments that are actions (Save Configs): none is lit.", NULL },
	{ NULL, NULL },
};

/* Popups */
enum { PGP_MESSAGE, PGP_LOADED, PGP_FADE, PGP_NOTICE, PGP_LOADING, PGP_ANSWER, PGP_COUNT };
static const char *const PG_POPUP_LABEL[PGP_COUNT] = { "Message box", "Game Loaded", "Fading note", "Notice card", "Loading bar", "Last answer" };
static const char *const PG_POPUP_MSG[2] = { "Message", "Ask" };
static const char *const PG_POPUP_SHOW[1] = { "Show" };
static const char *const PG_POPUPS_HELP[PGP_COUNT][2] = {
	{ "Message: a box with OK (at most 12 lines). Ask: a question, OK or Cancel.", "The answer shows in the last row." },
	{ "The box after a game loads, with the longest texts it gets.", NULL },
	{ "A message with no button that fades by itself.", NULL },
	{ "The black notice card (an achievement note) over the page.", NULL },
	{ "The loading bar fills in two seconds. B stops it.", NULL },
	{ NULL, NULL },
};

/* One row with its names (also the action texts), value and help. */
static inline eng::Row &pgRow(PgBuilt &o, int r, eng::RowKind kind, const char *label, const char *const *names, int count,
                              int value, const char *const help[2])
{
	eng::Row &row = o.rows[r];
	row.kind = kind;
	row.label = label;
	row.count = count;
	row.value = value;
	o.footer[r].line[0] = help ? help[0] : NULL;
	o.footer[r].line[1] = help ? help[1] : NULL;
	if (kind == eng::ROW_TOGGLE || kind == eng::ROW_CYCLE)
		row.names = names;		/* the engine shows names[value] */
	else if (kind == eng::ROW_CHOICE || kind == eng::ROW_BUTTONS)
	{
		/* a button per name (names may be NULL: the caller fills them) */
		for (int c = 0; names && c < count && c < eng::MAX_SLOTS; c++)
			o.names[r][c] = o.actions[r][c].text = names[c];
		row.names = o.names[r];
		row.actions = o.actions[r];
	}
	return row;
}

/* Sub-page `sub` (a PageView one: PG_INDEX, PG_ROWS, PG_COMPACT, PG_POPUPS) as an engine page, showing state s.
 * False for a sub-page that is not a PageView. */
static inline bool buildPlaygroundPage(int sub, const PgState &s, PgBuilt &o)
{
	memset(&o, 0, sizeof o);
	int n = 0;
	switch (sub)
	{
	case PG_INDEX:
		for (int r = 0; r < PG_INDEX_ROWS; r++, n++)
			pgRow(o, r, eng::ROW_BUTTONS, PG_INDEX_LABEL[r], PG_INDEX_TEXT[r], PG_INDEX_TEXT[r][1] ? 2 : 1, 0, PG_INDEX_HELP[r]);
		o.page.standard = eng::DENSITY_REGULAR;
		break;
	case PG_ROWS:
		pgRow(o, PGR_TOGGLE, eng::ROW_TOGGLE, "Toggle", PG_ONOFF, 2, s.toggle, PG_ROWS_HELP[PGR_TOGGLE]);
		pgRow(o, PGR_CHOICE, eng::ROW_CHOICE, "Choice", PG_LEVELS, 3, s.choice, PG_ROWS_HELP[PGR_CHOICE]);
		pgRow(o, PGR_FLAGS, eng::ROW_BUTTONS, "Flags", PG_FLAGS, 3, 0, PG_ROWS_HELP[PGR_FLAGS]);
		for (int c = 0; c < 3; c++)
		{
			o.actions[PGR_FLAGS][c].lit = (s.flags >> c) & 1u;
			o.marks[PGR_FLAGS][c] = PG_MARK_TOGGLE;
		}
		pgRow(o, PGR_CYCLE, eng::ROW_CYCLE, "Cycle", PG_CYCLE, 4, s.cycle, PG_ROWS_HELP[PGR_CYCLE]);
		{
			eng::Row &r = pgRow(o, PGR_RANGE, eng::ROW_RANGE, "Range", NULL, 101, s.range, PG_ROWS_HELP[PGR_RANGE]);
			snprintf(o.rangeText, sizeof o.rangeText, "%d%%", s.range);
			r.text = o.rangeText;
		}
		pgRow(o, PGR_BUTTONS, eng::ROW_BUTTONS, "Buttons", PG_ACTS, 2, 0, PG_ROWS_HELP[PGR_BUTTONS]);
		n = PGR_COUNT;
		o.page.standard = eng::DENSITY_REGULAR;
		break;
	case PG_COMPACT:
	{
		eng::Row &cards = pgRow(o, PGC_CARDS, eng::ROW_BUTTONS, "Small cycles", NULL, 2, 0, PG_COMPACT_HELP[PGC_CARDS]);
		for (int c = 0; c < 2; c++)
		{
			o.names[PGC_CARDS][c] = o.actions[PGC_CARDS][c].text = PG_CARD_TYPES[s.cards[c] % 3];
			o.marks[PGC_CARDS][c] = PG_MARK_CYCLE;
		}
		cards.prefix = PG_CARD_PREFIX;
		pgRow(o, PGC_YESNO, eng::ROW_CHOICE, "Choice + action", PG_YESNO_RUN, 3, s.yesNo, PG_COMPACT_HELP[PGC_YESNO]).plain = 1;
		pgRow(o, PGC_DEVICE, eng::ROW_CHOICE, "Inactive choice", PG_DEVICES, 4, s.device, PG_COMPACT_HELP[PGC_DEVICE]).inactive = 1u << 2;
		pgRow(o, PGC_GAME, eng::ROW_BUTTONS, "Needs a game", PG_SAVE_TO, 3, 0, PG_COMPACT_HELP[PGC_GAME]).inactive = 1u << 2;
		pgRow(o, PGC_PAGES, eng::ROW_BUTTONS, NULL, PG_SUBPAGES, 3, 0, PG_COMPACT_HELP[PGC_PAGES]);
		pgRow(o, PGC_SEGS, eng::ROW_CHOICE, "Segment actions", PG_SEGS, 2, 0, PG_COMPACT_HELP[PGC_SEGS]);
		o.marks[PGC_SEGS][0] = o.marks[PGC_SEGS][1] = PG_MARK_FLAT;
		o.noLit[PGC_SEGS] = true;
		pgRow(o, PGC_READOUT, eng::ROW_READOUT, "Readout", NULL, 0, 0, PG_COMPACT_HELP[PGC_READOUT]).text = "A text the page writes";
		n = PGC_COUNT;
		o.page.standard = eng::DENSITY_COMPACT;
		break;
	}
	case PG_POPUPS:
		pgRow(o, PGP_MESSAGE, eng::ROW_BUTTONS, PG_POPUP_LABEL[PGP_MESSAGE], PG_POPUP_MSG, 2, 0, PG_POPUPS_HELP[PGP_MESSAGE]);
		for (int r = PGP_LOADED; r <= PGP_LOADING; r++)
			pgRow(o, r, eng::ROW_BUTTONS, PG_POPUP_LABEL[r], PG_POPUP_SHOW, 1, 0, PG_POPUPS_HELP[r]);
		pgRow(o, PGP_ANSWER, eng::ROW_READOUT, PG_POPUP_LABEL[PGP_ANSWER], NULL, 0, 0, PG_POPUPS_HELP[PGP_ANSWER]).text = s.answer;
		n = PGP_COUNT;
		o.page.standard = eng::DENSITY_REGULAR;
		break;
	default:
		return false;
	}
	o.page.title = PG_TITLES[sub];
	o.page.rows = o.rows;
	o.page.nRows = n;
	o.page.logo = eng::LOGO_SPOT_NONE;
	o.page.focus = eng::FOCUS_ROWS;
	o.page.footer = o.footer;
	return true;
}

/* ---- The Editor sub-pages: buttons at their own rectangles (pages/FreePages.h's FreeRect) ---- */

/* Button Styles: the one button style's three looks (selectable, plain, arrows) by the five states. The Focused and
 * Lit + Focused columns are samples pinned in focus; the rest are live buttons. */
enum { PG_STYLE_ROWS = 3, PG_STYLE_COLS = 5 };
enum { PGS_NORMAL, PGS_FOCUSED, PGS_LIT, PGS_LIT_FOCUSED, PGS_INACTIVE };
enum { PG_LOOK_SELECT, PG_LOOK_PLAIN, PG_LOOK_ARROWS };	/* the rows */
static const char *const PG_STYLE_NAMES[PG_STYLE_ROWS] = { "STANDARD", "STANDARD plain", "STANDARD arrows" };
static const char *const PG_STATE_NAMES[PG_STYLE_COLS] = { "Normal", "Focused", "Lit", "Lit + Focused", "Inactive" };
#define PG_STYLE_X0		160.0f
#define PG_STYLE_DX		 92.0f
#define PG_STYLE_W		 84.0f
#define PG_STYLE_Y0		100.0f
#define PG_STYLE_DY		 54.0f
#define PG_STYLE_H		 44.0f
#define PG_CAPTION_X	 20.0f
#define PG_CAPTION_SCALE 0.55f
#define PG_STATE_Y		 76.0f		/* the column captions' center */
#define PG_TITLE_Y		 40.0f
static inline FreeRect pgStyleRect(int row, int col)
{
	const FreeRect r = { PG_STATE_NAMES[col], PG_STYLE_X0 + col * PG_STYLE_DX, PG_STYLE_Y0 + row * PG_STYLE_DY, PG_STYLE_W, PG_STYLE_H };
	return r;
}

/* Button Options: what a button can do besides its style. Each entry is one live button. */
enum PgOptKind {
	PGO_FIT,		/* BTN_FIT_WIDTH: the width from the label */
	PGO_MAXW,		/* BTN_FIT_WIDTH and setMaxWidth: a label too wide is drawn smaller */
	PGO_FIXED,		/* a fixed width: a label too wide is drawn smaller (LABEL_CENTER) */
	PGO_LEFT,		/* LABEL_LEFT */
	PGO_SCROLL,		/* LABEL_SCROLL: a long label always moves */
	PGO_SCROLLFOCUS,	/* LABEL_SCROLLONFOCUS: moves while focused (the explorer's rows) */
	PGO_HEIGHT,		/* a STANDARD button at a standard height: Regular 50, Compact 40, a list row 34 (MenuLayout.h; the label
	 			 * keeps its size, so nothing smaller: 28 is a readout's height, and the label stood out of a 28 px button) */
	PGO_PICTURE,	/* a button that frames a picture (Current ISO) */
	PGO_COOP,		/* setButtonColors: Co-Op's unlit button */
	PGO_FADED		/* setButtonColors: Disc Change's disc in the drive (inactive, faded) */
};
struct PgOpt { PgOptKind kind; FreeRect r; };
enum { PG_PIC_W = 64, PG_PIC_H = 48, PG_PIC_INSET = 6 };
static const PgOpt PG_OPTS[] = {
	{ PGO_FIT,         { "OK",                                   160.0f, 100.0f,   0.0f, 44.0f } },
	{ PGO_FIT,         { "A longer label, a wider button",       240.0f, 100.0f,   0.0f, 44.0f } },
	{ PGO_MAXW,        { "This label is longer than 150 px",     160.0f, 156.0f, 150.0f, 44.0f } },
	{ PGO_FIXED,       { "Fixed 150 px, the label shrinks",      330.0f, 156.0f, 150.0f, 44.0f } },
	{ PGO_LEFT,        { "Left",                                 160.0f, 212.0f, 140.0f, 44.0f } },
	{ PGO_SCROLL,      { "This label scrolls all the time",      310.0f, 212.0f, 140.0f, 44.0f } },
	{ PGO_SCROLLFOCUS, { "This label scrolls while focused",     460.0f, 212.0f, 140.0f, 44.0f } },
	{ PGO_HEIGHT,      { "50",                                   160.0f, 268.0f,  80.0f, 50.0f } },
	{ PGO_HEIGHT,      { "40",                                   252.0f, 268.0f,  80.0f, 40.0f } },
	{ PGO_HEIGHT,      { "34",                                   344.0f, 268.0f,  80.0f, 34.0f } },
	{ PGO_PICTURE,     { "",                                     160.0f, 330.0f, (float)STD_PIC_BTN_W(PG_PIC_W, PG_PIC_INSET), (float)STD_PIC_BTN_H(PG_PIC_H, PG_PIC_INSET) } },
	{ PGO_COOP,        { "Co-Op unlit",                          160.0f, 410.0f, 140.0f, 40.0f } },
	{ PGO_FADED,       { "Disc in drive",                        312.0f, 410.0f, 140.0f, 40.0f } },
};
enum { PG_OPT_COUNT = (int)(sizeof PG_OPTS / sizeof PG_OPTS[0]) };
/* The row captions of Button Options: text and the top of its row (the caption is centered on a 44 px row) */
struct PgCaption { const char *text; float y; };
static const PgCaption PG_OPT_CAPTIONS[] = {
	{ "Fit width", 100.0f }, { "Max width", 156.0f }, { "Label modes", 212.0f }, { "Heights", 268.0f },
	{ "Picture", 340.0f }, { "Colors", 408.0f },
};
enum { PG_OPT_CAPTION_COUNT = (int)(sizeof PG_OPT_CAPTIONS / sizeof PG_OPT_CAPTIONS[0]) };

/* ---- The list sub-page: one item of each kind a ListItem has, and enough of them for three pages ---- */

struct PgItem { const char *text; bool folder, dim; const char *tag, *note; int depth; const char *value; bool pic; };
static const PgItem PG_ITEMS[] = {
	{ "..",                                              true,  false, NULL,  NULL,      0, NULL,     false },
	{ "A folder",                                        true,  false, NULL,  NULL,      0, NULL,     false },
	{ "A game with a tag",                               false, false, "CHD", NULL,      0, NULL,     false },
	{ "A game with a tag and a note",                    false, false, "PBP", "4 discs", 0, NULL,     false },
	{ "A game with a note only",                         false, false, NULL,  "12 Mar",  0, NULL,     false },
	{ "A dimmed row (its device is not there)",          false, true,  "ISO", NULL,      0, NULL,     false },
	{ "A very long name that is cut to fit the row, and scrolls when it has focus", false, false, "BIN", NULL, 0, NULL, false },
	{ "A plain row",                                     false, false, NULL,  NULL,      0, NULL,     false },
	{ "A group",                                         false, false, NULL,  NULL,      0, NULL,     false },
	{ "An entry in the group",                           false, false, NULL,  NULL,      1, NULL,     false },
	{ "An option of the entry",                          false, false, NULL,  NULL,      2, "On",     false },
	{ "Another option",                                  false, false, NULL,  NULL,      2, "75%",    false },
	{ "A row with a picture",                            false, false, NULL,  NULL,      0, NULL,     true  },
	{ "Another row with a picture",                      false, false, NULL,  NULL,      0, NULL,     true  },
	{ "A picture and a value",                           false, false, NULL,  NULL,      0, "Slot 3", true  },
	{ "Row 16",                                          false, false, NULL,  NULL,      0, NULL,     false },
	{ "Row 17: the third page",                          false, false, "CUE", NULL,      0, NULL,     false },
	{ "Row 18",                                          false, false, NULL,  NULL,      0, NULL,     false },
};
enum { PG_ITEM_COUNT = (int)(sizeof PG_ITEMS / sizeof PG_ITEMS[0]) };
static const eng::Tab PG_LIST_TABS[] = { { "SD", 0.0f }, { "USB", 0.0f }, { "DVD", 0.0f }, { "Network", 0.0f }, { "Recent", 0.0f } };
enum { PG_LIST_TAB_COUNT = (int)(sizeof PG_LIST_TABS / sizeof PG_LIST_TABS[0]) };

static inline void pgListItem(void *, int index, eng::ListItem &out)
{
	const PgItem &e = PG_ITEMS[index];
	out.text = e.text;
	out.folder = e.folder;
	out.dim = e.dim;
	out.tag = e.tag;
	out.note = e.note;
	out.depth = e.depth;
	out.value = e.value;
	out.pic = e.pic;
}

#endif
