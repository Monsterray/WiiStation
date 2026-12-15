/**
 * WiiStation - MenuEngine.h
 *
 * The menu framework's core (Docs/history/MENU_PLAN.md, step 1). A page is described as
 * data -- tabs, rows, footer help, where the logo is -- and this code works out where every
 * control goes and where D-pad focus goes. It is plain C++ with no GX or libogc calls, so a
 * host build (tests/menu_engine_test.cpp) lays out the real pages and checks them.
 *
 * A page opts in to the standard (Page::standard, layoutStandard); a page that does not is one of the
 * two old-grid kinds that are left (see grid:: below).
 *
 *   Metrics m = { fontWidth, fontHeight, NULL };   // IplFont on the Wii, a file stub on the host
 *   Layout  lay;                                    // caller-owned; nothing is allocated here
 *   layoutPage(page, m, lay);                       // once, when the page is shown
 *   linkFocus(page, lay);                           // once, after layoutPage
 *   checkLayout(page, m, lay, problems, max);       // host checks; optional on the Wii
 *
 * Focus is either FOCUS_ROWS (OptionsFrame's rule: Up/Down keep the column, the tab row is the
 * top of the loop) or FOCUS_GEOMETRY (CustomizeCoopFrame's rule: the nearest control in each
 * direction, scored by the gap between the boxes + 2 x sideways). Both use only controls that are shown.
 *
 * A page may also set some links by hand (Page::overrides, LinkOverride): applied after the rule,
 * each one only when both of its buttons are focus targets, so one never points at a hidden or
 * inactive control. Current ROM uses four of them to keep Save State and Cycle State together.
 *
 * A list (ROW_LIST, step 4) is a window of N item buttons over a list of any length, plus Prev and
 * Next buttons where the page turns. The engine lays out only the window: the caller gives the
 * count, and a callback that says what item i is, called for the shown items only. The scrolling
 * state is a ListState the caller owns, changed by listTurn() (pages), and the page is laid out again after each change -- never per frame.
 *
 * Free buttons (step 5) are buttons at their own rectangles, for a picture rather than a grid:
 * Customize Co-Op's presets and controller buttons. Page::freeButtons holds them, after the rows;
 * they take part in FOCUS_GEOMETRY links, and Layout::freeCtl gives each one's control.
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

#ifndef MENUENGINE_H
#define MENUENGINE_H

#include "../libgui/MenuLayout.h"
#include "../libgui/ListRepeat.h"

namespace menu {
namespace engine {

/* Fixed sizes: a page is laid out in these arrays and nothing else is allocated. */
enum {
	MAX_ROWS     = 9,		/* rows on one page (the density holds fewer) */
	MAX_SLOTS    = 4,		/* focusable buttons in one row: choices, or action buttons */
	MAX_TABS     = 6,
	MAX_CONTROLS = 96,
	MAX_PROBLEMS = 64,
	MAX_LIST_SLOTS = 16,	/* item buttons in one list's window */
	MAX_FREE     = 56		/* free buttons on one page (Configure Input: 2 + 4 + 2 x 4 slots x 2 + 2 x 8 x 3) */
};

/* The numbers of the old-grid pages that are left: an action menu (rows of buttons, ActionMenu) and a free
 * page (a title, free buttons and texts, Editor). The standard's numbers are STD_* in MenuLayout.h. */
namespace grid {
	const float TITLE_X       = 320.0f;
	const float TITLE_Y       =  44.0f;
	const float ROW_DY        =  60.0f;	/* an action menu's row pitch */
	const float BUTTON_H      =  56.0f;
	const float BUTTON_PAD_X  =  16.0f;	/* Button's default padding, left and right */
	const float TEXT_SCALE    =   1.0f;
	const float FONT_H        =  24.0f;	/* the glyph tile: CH_FONT_HEIGHT in IPLFont.cpp */
}

/* Text measurement. The Wii passes IplFont's getStringWidth and getStringHeight; the host
 * passes a file-backed stub. Both return whole pixels, as IplFont does. */
typedef int (*TextWidthFn)(const char *text, float scale, void *ctx);
typedef int (*TextHeightFn)(const char *text, float scale, void *ctx);

struct Metrics {
	TextWidthFn  width;
	TextHeightFn height;
	void        *ctx;
};

/*  Lists  */

/* The scrolling state of one list. The caller owns it and sets count, slots and focus; the
 * engine changes top and focus through listTurn(). Nothing is kept per item. */
struct ListState {
	int count;		/* items in the list, of any length */
	int slots;		/* items shown at once: the window, 1..MAX_LIST_SLOTS */
	int top;		/* the first item shown; a multiple of slots in LIST_PAGED */
	int focus;		/* the item focus lands on when the page is shown; -1 for the first shown */
};

enum ListMode {
	LIST_PAGED		/* the file browser: Prev and Next turn pages (clamped); focus wraps round the
	                 * window, as the links say; listTurn() with wrap also turns pages by L/R */
};

/* What item i is: its text, and whether it is a folder (drawn in the folder colour). The text must
 * stay valid while the page is shown: the caller's own storage, nothing copied. */
struct ListItem {
	const char *text;
	bool        folder;
	bool        dim;		/* a list item shown dimmed (its source is not there now): grey label */
	const char *tag;	/* DENSITY_EXPLORER: the format tag at the row's right end, or NULL */
	const char *note;	/* DENSITY_EXPLORER: a short text left of the tag (disc count, date), or NULL */
	/* List groups and option rows (groupRows below). depth: the name moves right STD_LIST_INDENT per
	 * level. value: an option row's value, right-aligned at the row's right end in the name's size; a
	 * row with a value has no tag or note. 0 and NULL (the engine's defaults) for a plain list. */
	int         depth;
	const char *value;
	/* A picture box (STD_LIST_PIC_*) before the name, which starts after it: a save state's picture, an
	 * icon. The engine gives its place (listPicBox); the page draws it (glue::ListView::setPicture). */
	bool        pic;
};

/* Called by the engine for each shown item, when the window is laid out. index is absolute. */
typedef void (*ListItemFn)(void *ctx, int index, ListItem &out);

/* A Prev or Next button: its text (the standard places it). */
struct ListButton {
	const char *text;
};

struct ListSpec {
	ListState  *state;		/* caller-owned */
	ListMode    mode;
	ListItemFn  item;
	void       *ctx;
	ListButton  prev, next;	/* LIST_PAGED's page buttons; drawn in both modes, active only when paged */
};

/*  List groups and option rows (Docs/reference/MENU_SYSTEM.md 1.3, Docs/plans/CHEATS_PLAN.md 4)
 *
 * A flat list of entries whose names carry their group path, "Group\Sub\Name", shown as a tree: a group
 * is one row, and when it is open its subgroups and entries follow it, one level deeper. An entry can
 * have option rows under it, one level deeper again (a cheat's Option and OptionRange lines). Groups are
 * taken in list order: entries of one group are expected next to each other, and a group that comes back
 * after another one starts a new group row. A path deeper than GROUP_MAX_DEPTH keeps the rest in the
 * entry's name. Nothing is stored per entry: the rows are worked out from the names each time. */
enum { GROUP_SEP = '\\', GROUP_MAX_DEPTH = 8 };

enum ListRowKind {
	LROW_GROUP,		/* a group: name is its own part of the path */
	LROW_ENTRY,		/* an entry: name is the part after its last group */
	LROW_OPTION		/* option `option` of entry `entry` */
};

struct ListRow {
	ListRowKind kind;
	int         entry;		/* the entry; a group's is the first entry in it */
	int         option;		/* LROW_OPTION: the option's index; -1 otherwise */
	int         depth;		/* 0 = top level; ListItem::depth */
	const char *name;		/* LROW_GROUP, LROW_ENTRY: points into the entry's name, len bytes (not 0-ended) */
	int         len;
};

/* Callbacks: an entry's name (each one stays valid until groupRows returns: the host's own storage),
 * whether the group at level `depth` (0 = a top-level group) whose first entry is `entry` is open
 * (groupKey makes one key of the two), and how many option rows the entry shows now (0 for none; a host
 * that shows options only for an enabled entry returns 0 otherwise). */
typedef const char *(*EntryNameFn)(void *ctx, int entry);
typedef bool (*GroupOpenFn)(void *ctx, int entry, int depth);
typedef int (*EntryOptionsFn)(void *ctx, int entry);
struct GroupSpec {
	int            count;		/* entries */
	EntryNameFn    name;
	GroupOpenFn    open;		/* NULL: every group open */
	EntryOptionsFn options;		/* NULL: no option rows */
	void          *ctx;
};
inline int groupKey(int entry, int depth) { return entry * GROUP_MAX_DEPTH + depth; }

/* The shown rows from row `first` on: writes at most maxOut of them to out (out may be NULL) and returns
 * how many rows are shown in all (the list's count). A list window asks for its own slots:
 * groupRows(spec, state.top, out, state.slots). */
int groupRows(const GroupSpec &spec, int first, ListRow *out, int maxOut);

/*  Rows  */

enum RowKind {
	ROW_TOGGLE,		/* label + one button reading names[value]: two names, e.g. Off / On */
	ROW_CYCLE,		/* label + one button stepping through names[] and wrapping */
	ROW_CHOICE,		/* a row of 2..MAX_SLOTS buttons, the current one lit */
	ROW_READOUT,	/* label + text on the right, not focusable */
	ROW_BUTTONS,	/* no label: action buttons centred on the screen */
	ROW_LIST,		/* a ListSpec: a window of item buttons (and Prev/Next); at most one per page */
	ROW_RANGE		/* label + "-", the value, "+", apart: values lo .. lo + count - 1, no wrap (rangeStep).
	                 * Standard pages only. Slot 0 is "-", slot 1 is "+"; the value is a ROLE_VALUE text,
	                 * Row::text when the host formats it ("75%"), else the number */
};

struct ActionButton {
	const char *text;
	float       width;
	bool        lit;		/* Buttons: a toggle that is on (drawn lit); an action is never lit */
	float       dy;			/* Buttons: this far below the row's top; 0 = the row's top (Current ROM's Slot) */
	/* A cycle button (standard pages): every value it can show. Its width is the widest of them plus the
	 * arrows' room, measured by the engine; width is then not used. */
	const char *const *values;
	int                 nValues;
	float               h;			/* an action menu's button: its height, 0 = grid::BUTTON_H (Current ISO's picture) */
};

struct Row {
	RowKind             kind;
	const char         *label;		/* left-hand text; NULL for none */
	const char *const  *names;		/* Toggle/Cycle/Choice: names[value - lo] */
	int                 lo;			/* Toggle/Cycle/Choice: the value of names[0]; Range: the lowest value */
	int                 count;		/* Toggle/Cycle/Choice/Range: values; Choice and Buttons: buttons */
	int                 value;		/* Toggle/Cycle/Choice/Range: the current value; the host keeps it */
	const char         *text;		/* Readout: the right-hand text; the host refreshes it. Range: the
	                                 * value as shown ("75%"), or NULL for the number */
	const ActionButton *actions;	/* Buttons */
	/* An action menu's rows (not the standard): the first button's left edge, 0 = centred; the gap between
	 * two buttons, 0 = TAB_GAP. */
	float               x0;
	float               gap;
	int                 plain;		/* Choice: the last `plain` buttons are actions (lit only as a flag, like a Buttons row) */
	/* Bit k set: button k of the row is shown but inactive (This Game with no game loaded).
	 * It is drawn, but it is never a focus target and no link points at it. A Toggle or Cycle
	 * has one button, bit 0. Zero, the default, makes every button active. */
	unsigned            inactive;
	/* Added for lists (step 4). ROW_LIST only. */
	const ListSpec     *list;
	/* Added for the standard (step 3b). Buttons on a standard page: when set, action k is a cycle
	 * with a text in front of it (Memcard Type: "1" and "2"): prefix[k], then a STD_CYCLES_W button. */
	const char *const  *prefix;
};

/*  Free buttons (step 5)  */

/* A button at its own rectangle, for a screen that is a picture rather than a grid: Customize Co-Op's
 * presets and controller buttons, Configure Buttons' controller. The caller owns the array and sets
 * lit (and inactive) before layoutPage. Its links come from FOCUS_GEOMETRY only, like every button of a
 * geometry page, so a page with free buttons is laid out with that focus mode. */
/* A button that steps through names[] and wraps (ROW_CYCLE is the same rule for a row). The
 * label is always names[index]. A screen does not edit the text of a cycle button by hand. */
struct Cycle {
	const char *const *names;
	unsigned    count;
	unsigned    index;
};
inline const char *cycleText(const Cycle &c) { return c.names[c.index % c.count]; }
inline const char *cycleNext(Cycle &c) { c.index = (c.index + 1) % c.count; return cycleText(c); }

struct FreeButton {
	const char *text;
	float       x, y, w, h;
	bool        lit;
	bool        inactive;		/* drawn, but not a focus target (as Row::inactive) */
};

enum Dir { DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT, DIR_COUNT };

/* A text at its own anchor, for a free page's labels: centred on (ax, ay) or with its top left there,
 * drawn at scale. The caller owns the text and keeps it valid while the page is shown. */
struct FreeText {
	const char *text;
	float       ax, ay;
	float       scale;
	bool        centred;
	bool        right;		/* the anchor is the top-right corner (standard pages; not with centred) */
};

/* A focus link the caller sets by hand on a free page, after the rule (linkFocus): from free button
 * `from` (its index in Page::freeButtons), the direction dir goes to free button `to`; to < 0 means
 * no link. Applied only when `from` is a focus target, and when `to` is one too (or to < 0), so a
 * link never points at a hidden or inactive control: the rule's link stands otherwise. */
struct FreeLink {
	int   from;
	Dir   dir;
	int   to;
};

/*  Pages  */

struct Tab {
	const char *text;
	float       width;
};

enum LogoSpot {
	LOGO_SPOT_NONE,		/* no logo drawn: both corners are free */
	LOGO_SPOT_TOP,		/* top right, the logo's usual place */
	LOGO_SPOT_BOTTOM	/* bottom right: a page with a tab row, or a row reaching x=634 */
};

enum FocusMode {
	FOCUS_ROWS,			/* OptionsFrame's rule: row by row, the column kept */
	FOCUS_GEOMETRY		/* CustomizeCoopFrame's rule: the nearest control in each direction */
};


/* A focus link the page sets by hand, after the rule has made the links: from the button at
 * (row, slot), the direction dir goes to the button at (toRow, toSlot). The override stands only
 * when both are focus targets (shown and active). Otherwise the rule's link is kept, so an
 * override never points at a hidden or inactive control. */
struct LinkOverride {
	int   row, slot;
	Dir   dir;
	int   toRow, toSlot;
};

/* How a standard page is laid out (STD_* in MenuLayout.h). */
enum Density {
	DENSITY_OFF = 0,	/* not the standard: an action menu or a free page, laid out with grid:: */
	DENSITY_REGULAR,	/* buttons 50 high, pitch 56, 6 rows */
	DENSITY_COMPACT,	/* buttons 40 high, pitch 46, 7 rows */
	DENSITY_TEXT,		/* text rows: 28 high, pitch 32, 10 rows (readout pages) */
	DENSITY_EXPLORER	/* one ROW_LIST: STD_LIST_ROWS (8) rows 34 high, pitch 34 (touching), from y 126, tag and note at the row's
	                     * right end, names cut to fit; the ListSpec's state, item function and the page
	                     * arrows' texts are used (STD_LIST_*) */
};

/* The help of one row, for the footer: up to two lines. */
struct FooterHelp {
	const char *line[2];	/* NULL = none */
};

struct Page {
	const char      *title;	/* shown only when there is no tab row */
	const Tab       *tabs;		/* the tab row, or NULL */
	int              nTabs;
	int              curTab;	/* the lit tab */
	Row             *rows;
	int              nRows;
	LogoSpot         logo;
	FocusMode        focus;
	float            rowY0;		/* an action menu's first row's top (rows are ROW_DY apart); a standard page: its first row's top when > 0, else STD_BODY_Y0 */
	/* Added for Current ROM (step 3). Zero means none. */
	const LinkOverride *overrides;	/* focus links set by hand, after the rule (linkFocus) */
	int              nOverrides;
	/* Added for Customize Co-Op (step 5). Zero means the default for each. */
	const FreeButton *freeButtons;	/* buttons at their own rectangles, after the rows */
	int              nFreeButtons;
	float            titleY;		/* the title's centre y, not TITLE_Y (Customize Co-Op: 112) */
	/* Added for Configure Input and Configure Buttons (step 5). Zero means none. */
	const FreeText   *freeTexts;	/* labels at their own anchors, after the free buttons */
	int              nFreeTexts;
	const FreeLink   *freeLinks;	/* focus links set by hand, after the rule and overrides */
	int              nFreeLinks;
	/* Edge wrap. FOCUS_GEOMETRY only; FOCUS_ROWS always wraps. Off by default.
	 * A direction with no target wraps to the farthest focusable control on its row or column.
	 * With none there, it wraps to the farthest focusable control on that side, nearest in the cross axis. */
	bool             wrap;
	/* The two-column layout, for a standard page with many short settings: 2 = two cells of label + button
	 * per line, on one grid for the page (shared label edges and button x; each button as wide as its widest
	 * name, so cycling never moves it). Cycle rows fill the cells in reading order (left, then right, then
	 * the next line); any other row (a Toggle too) takes a whole line. Zero or 1 is one row per line.
	 * FOCUS_ROWS: Left and Right run along a line, Up and Down keep the column. Each cell is its own Row,
	 * so its focus, footer help, hit box and menuclick key are the row's. Use: PG_COLS(2) in OptionsPages.h. */
	int              columns;
	/* The menu standard (MenuLayout.h STD_*, Docs/reference/MENU_SYSTEM.md 1.1-1.3). A non-zero Density opts the page in
	 * and layoutPage uses layoutStandard: the label edge, the rows' y and every width come from the standard
	 * and the text (Row::x0 and gap, rowY0 and titleY are ignored). Zero is one of the two old-grid kinds:
	 * an action menu (ROW_BUTTONS rows only) or a free page (free buttons and texts under a title). */
	Density          standard;
	/* Footer help: footer[i] is the help of row i (0-2 lines, either NULL), shown for the focused row
	 * only, see layoutFooter. NULL = the page has none. Standard pages only. */
	const FooterHelp *footer;
	/* A second, smaller line centred under the title (the Cheats page: the disc ID under the game's name).
	 * Standard pages with a title and no tabs only; NULL = none. The page cuts it to fit, as the title. */
	const char      *subtitle;
};

/*  Layout output  */

enum CtrlKind { CTRL_BUTTON, CTRL_TEXT };

enum CtrlRole {
	ROLE_TAB,
	ROLE_TITLE,
	ROLE_LABEL,		/* left-hand label of a cycle, toggle or readout row */
	ROLE_RLABEL,	/* left-hand label of a choice row (further left) */
	ROLE_VALUE,		/* a readout's text */
	ROLE_BUTTON,	/* a toggle or cycle button, or an action button */
	ROLE_CHOICE,	/* one button of a choice row */
	ROLE_LIST_ITEM,	/* one item of a list's window; inactive past the end of the list */
	ROLE_LIST_PAGE,	/* a list's Prev or Next button */
	ROLE_FREE,		/* a free button: at its own rectangle, not on the grid (FreeButton) */
	ROLE_FREE_TEXT,	/* a free text: at its own anchor (FreeText) */
	ROLE_LIST_TAG,	/* an explorer row's format tag: right-aligned text, row = list row, slot = window slot */
	ROLE_LIST_NOTE,	/* an explorer row's note, left of the tag */
	ROLE_FOOTER,	/* a line of footer help (layoutFooter); never part of a Layout */
	ROLE_LIST_VALUE,	/* an option row's value (ListItem::value): right-aligned at the row's right end */
	ROLE_SUBTITLE	/* the line under a centred title (Page::subtitle), smaller (STD_SUBTITLE_*) */
};

enum TextAlign {
	ALIGN_LEFT_TOP,		/* the anchor is the top-left corner */
	ALIGN_CENTRE,		/* the anchor is the centre: TextBox(..., centred = true) */
	ALIGN_RIGHT_TOP		/* the anchor is the top-right corner: setRightAligned(true) */
};

struct Rect {
	float x, y, w, h;
};

struct Control {
	CtrlKind    kind;
	CtrlRole    role;
	int         row;			/* the row, or -1 for tabs and title */
	int         slot;			/* tab, choice or action index */
	Rect        rect;			/* a button's box; a text's drawn box, from its anchor */
	float       ax, ay;			/* text: the anchor the page gives (the TextBox position) */
	TextAlign   align;
	float       scale;			/* text */
	const char *text;
	bool        focusable;		/* a focus target: a shown, active button (or a tab) */
	bool        selected;		/* lit: the current choice or the current tab */
	bool        folder;			/* a list item that is a folder: drawn in the folder colour */
	bool        dim;			/* a list item drawn dimmed (Recent: its device is not there) */
	bool        pic;			/* a list item with a picture box (ListItem::pic): listPicBox */
	/* A DENSITY_EXPLORER list item: text is the name cut to fit (the caller's own text when it fits),
	 * full the whole name, textX and textR the x range the name is drawn in (a focused row scrolls
	 * its full name inside it). Zero in every other control. */
	const char *full;
	float       textX, textR;
	int         link[DIR_COUNT];	/* index into Layout::c, or -1 */
};

struct Layout {
	Control c[MAX_CONTROLS];		/* shown controls only: a hidden one is not in the list;
	                                 * an inactive button is in it, but not focusable */
	int     n;
	int     tab[MAX_TABS];			/* index of each tab, -1 when there is no tab row */
	int     title;					/* index, or -1 */
	int     slot[MAX_ROWS][MAX_SLOTS];	/* focusable control of each row slot, or -1; a list row's
	                                 * slots 0 and 1 are its Prev and Next buttons */
	int     list;					/* the list row's index, or -1 */
	int     listItem[MAX_LIST_SLOTS];	/* control index of each window slot, or -1 */
	int     freeCtl[MAX_FREE];		/* control index of each free button, or -1 */
	int     defaultFocus;			/* where focus lands when the page is shown, or -1 */
	char    cut[MAX_LIST_SLOTS][STD_CUT_LEN];	/* the cut names of an explorer list (Control::text points here) */
	char    num[MAX_ROWS][12];		/* a Range row's value as a number, when the row has no text */
	/* The column memory of a FOCUS_ROWS page (columnStep). columnNav says the page uses it. user[i] is the
	 * caller's own object for control i (the libgui button), set by the glue and only read back by it.
	 * colMem and colLast are the state: the x kept across Up and Down, and where focus last landed. */
	bool    columnNav;
	mutable void *user[MAX_CONTROLS];
	mutable float colMem;
	mutable int   colLast;
};

/* Returns the number of controls, or -1 if the page does not fit the fixed arrays or has a
 * malformed row (a Choice of more than MAX_SLOTS buttons, a Cycle with no names). */
int layoutPage(const Page &page, const Metrics &m, Layout &out);

/* Sets Up/Down/Left/Right on every focusable control, by page.focus, then applies the page's
 * overrides. Call after layoutPage. */
void linkFocus(const Page &page, Layout &lay);

/* Rule C, the remembered column, for a page with lay.columnNav (FOCUS_ROWS): where a press of dir on
 * control `from` lands. Left and Right are the static links, and the column becomes the x of the control
 * reached. Up and Down take the static link's line and pick on it the button that holds the remembered
 * column (else the nearest), so a trip through a short row comes back to where it started. The column is
 * dropped when focus did not arrive here by this function (a click, a tab press). Tabs and list items
 * keep their static links. Returns the control index, or -1 for no move. Changes lay.colMem and colLast. */
int columnStep(const Layout &lay, int from, int dir);

/* Lists. listTurn() turns a page: LIST_PAGED's Prev and Next clamp (wrap false), L and R wrap
 * (wrap true), and focus lands on the page's first item. Lays out nothing: the caller lays the
 * page out again. */
void listTurn(ListState &s, int delta, bool wrap);

/* The page of a glue::ListView (the explorer, Account, Cheats, Save States), so the host tests lay out the
 * same one: one ROW_LIST, LIST_PAGED with the "^" and "v" arrows, DENSITY_EXPLORER, FOCUS_ROWS, no logo, the
 * title centered (NULL on a page with tabs). The caller owns page, row, spec and st, and sets the tabs. */
void listViewPage(Page &page, Row &row, ListSpec &spec, ListState *st, const char *title, ListItemFn item, void *ctx);

/* A Range row's value after a press: dir -1 ("-") or +1 ("+") from its value, held to lo .. lo + count - 1
 * (no wrap; a value out of range starts from lo, as the row shows it). heldMs: how long A has been held on the
 * button (0 for a press; the view repeats the press while A is held, at the list repeat's timing). The step is
 * rangeHeldStep(count, heldMs): 1, and once the hold passes REPEAT_RAMP_MS a step that crosses the whole range in
 * about RANGE_FAST_STEPS repeats (0..255: 8), so a long range never takes one press per value. */
enum { RANGE_FAST_STEPS = 32 };
int rangeHeldStep(int count, int heldMs);
int rangeStep(const Row &r, int dir, int heldMs = 0);

/* Hold-to-repeat timing for lists: libgui/ListRepeat.h (REPEAT_*_MS, repeatInterval). */

/*  The letter strip and the scroll thumb (DENSITY_EXPLORER)
 *
 * Cell 0 is "#" (a name that starts with anything but a letter), cells 1-26 are A-Z. A name's cell
 * is its first character, upper-cased (ASCII only); "", "." and ".." (the up row) have none (-1). */
const int STRIP_CELLS = 27;
typedef const char *(*NameFn)(void *ctx, int index);	/* the name of item index; may return NULL */

int stripLetter(const char *name);				/* the cell of a name, -1 for none */
char stripChar(int cell);						/* '#', 'A'..'Z' */
unsigned stripMask(int count, NameFn name, void *ctx);	/* bit k set when some name has cell k */
/* The first item of cell k in list order (-1 when none). In a list that is sorted by name this is
 * the letter's first row; a list that puts folders first has a run of folders, then of files. */
int stripFirst(int count, NameFn name, void *ctx, int cell);
/* The next cell with items after cur (dir +1) or before it (dir -1); -1 at the end. cur -1 (nothing
 * lit) starts from the edge. No wrap. */
int stripStep(unsigned mask, int cur, int dir);
/* Cell k's box: x, y, w, h (y and h are the strip's). Cells never touch (STD_STRIP_GAP) and lie inside
 * STD_STRIP_X0..STD_STRIP_X1. The cell under a point, or -1: the gap belongs to the cell before it. */
void stripCell(int k, int *x, int *w);
int stripHit(int x, int y);

/* The scroll thumb between track ends y0 and y1: it is drawn by page (top / slots), so a drag maps back
 * exactly. live is false when everything fits (the thumb then fills the track). */
struct Thumb { int y, h; bool live; };
Thumb scrollThumb(const ListState &s, int y0, int y1);
/* The page whose thumb is nearest to a thumb top at thumbY (a drag: pointer y minus where it grabbed). */
int scrollDragPage(const ListState &s, int y0, int y1, int thumbY);

/* The picture box of a list item with ListItem::pic: STD_LIST_PIC_W x STD_LIST_PIC_H, centred in the row's
 * height, ending STD_LIST_PIC_GAP before the name (so a group's indent moves it with the name). */
void listPicBox(const Control &item, int *x, int *y, int *w, int *h);

/* The facts strip (STD_FACTS_*): the panel, the title line and six fact cells (0-2 the first column,
 * 3-5 the second). Every y is a text top; keyR is the key's right edge, valX the value's left edge,
 * valRoom the width the value may take. Pure numbers: the frame draws. */
struct FactsCell { int keyR, valX, y, valRoom; };
struct FactsBox {
	int x0, y0, x1, y1;				/* the panel */
	int titleX, titleY, titleRoom;	/* the title line's left, top and room */
	FactsCell cell[STD_FACTS_N];
	/* A text line across both columns (factsWrap): its left and room; line k's top is cell[k].y. */
	int lineX, lineRoom;
};
/* columns 1: a frame that shows only cells 0-2 (the save-state slot's facts, Q84): their values may run the
 * strip's whole width (to lineX + lineRoom); cells 3-5 get no room. The default, 2, is the two columns. */
void factsLayout(FactsBox &out, int columns = 2);
/* A long text (a cheat's description) on the fact lines from line `from` (0-2) down: wrapped between words to
 * lineRoom px at STD_FACTS_PX, the last line ending in "..." when the text goes on. out holds FACTS_LINES lines of
 * lineSize bytes; returns the lines written (0 for an empty text). */
enum { FACTS_LINES = 3 };
int factsWrap(const Metrics &m, const FactsBox &b, const char *text, int from, char *out, int lineSize);

/* The picture view (STD_SHOT_*, a save-state slot opened from its list): the panel, the picture's rectangle (right,
 * STD_SHOT_PIC_W x STD_SHOT_PIC_H) and the text area left of it (textX .. textR, lines from textY). Pure numbers. */
struct ShotBox {
	int x0, y0, x1, y1;				/* the panel */
	int picX, picY, picW, picH;		/* the picture */
	int titleY;						/* the heading's top (at textX), level with the picture's top */
	int textX, textY, textR;		/* the facts: left, first line's top (under the heading), right edge */
};
void shotLayout(ShotBox &out);
/* n facts (keys[i], vals[i]) as the view's lines: a fact's first line has its key (at textX), every line its text
 * from valX (the widest key at STD_SHOT_PX, bold: + 1 px, + STD_SHOT_KEY_GAP), a long value wrapped to textR in at
 * most STD_SHOT_VAL_LINES lines; STD_SHOT_PITCH apart, STD_SHOT_GAP more between facts. Lines that would pass the
 * panel's bottom are left out. Returns the line count. */
enum { SHOT_LINES = 12, SHOT_LINE_LEN = 96 };
struct ShotLine { const char *key; int y; char text[SHOT_LINE_LEN]; };
struct ShotText { int n, valX; ShotLine line[SHOT_LINES]; const char *title; };	/* title: the heading, set by the caller */
int shotLines(const Metrics &m, const ShotBox &b, const char *const keys[], const char *const vals[], int n, ShotText &out);
/* `text` cut with "..." to room px at scale (the text itself when it fits; else buf, bufSize bytes). */
const char *fitText(const Metrics &m, const char *text, float scale, int room, char *buf, int bufSize);
/* `text` into out (size bytes): itself when it fits room px, else "..." and the longest tail that fits
 * (cut at a character boundary; at least the first character goes). */
void cutTextLeft(const Metrics &m, const char *text, float scale, int room, char *out, int size);

/* The explorer's count text: "42 games, A-Z", "3 folders, 6 games, folders first", on Recent
 * "9 games, newest first" and, with a letter filter on (filterCell >= 0), "3 games, C". Too wide
 * for room: the hint goes, then the text is cut with "...". `hint` is a COUNT_HINT_*. */
enum { COUNT_HINT_NONE, COUNT_HINT_AZ, COUNT_HINT_FOLDERS, COUNT_HINT_NEWEST };
void countText(const Metrics &m, float scale, int room, int folders, int games, int hint, int filterCell,
               char *out, int size);

/* Tabs. Turn (the shoulder keys: Frame::turn, menu::glue::PageView::turn) steps the tabs of every tabbed screen:
 * delta -1 or +1 from tab cur of n. wrap: past the last tab is the first (the TabWrap setting);
 * without it the ends stop. Returns the new tab, or cur when there is none to go to. */
int tabStep(int cur, int n, int delta, bool wrap);

/*  Widths of the standard (Docs/reference/MENU_SYSTEM.md 1.2: "widths come from the text")
 *
 * No page types a width. Each width is the measured text (the menu font, scale 1) plus a padding,
 * rounded up to a multiple of STD_STEP (8). An empty text measures 0. */

/* text + pad, rounded up to a multiple of 8. */
int stdStepWidth(const Metrics &m, const char *text, int pad);

/* A separate button (an action, a flag, a sub-page button): text + 32. */
int stdButtonWidth(const Metrics &m, const char *text);
int stdCycleWidth(const Metrics &m, const char *const *values, int n, const char *first);

/* The segments of one choice (they touch). Writes n widths to out and returns their sum.
 * Equal widths, the widest text + 32, when n of them fit in `room`; otherwise each segment its own
 * text + 16. The sum may still exceed room: that is a layout error the caller reports (a row that
 * does not fit is never squeezed). `equal` (may be NULL) is set to whether the equal rule was used. */
int stdSegmentWidths(const Metrics &m, const char *const *names, int n, int room, int *out, bool *equal);

/* A tab strip's widths (n values to out; returns the strip's total width with the gaps). Equal widths,
 * the widest text + 16 rounded up to 8 (STD_TAB_PAD), when the strip fits between the screen margins;
 * otherwise each tab its own text + 16 (STD_TAB_PAD_OWN). The gap between tabs is STD_TAB_GAP. */
int stdTabWidths(const Metrics &m, const Tab *tabs, int n, int *out);

/*  Footer help
 *
 * The help of the focused row (page.footer[row]): up to STD_HELP_LINES lines of STD_HELP_PX px text,
 * left-aligned at STD_HELP_X0, from STD_HELP_Y0 down, STD_HELP_DY apart. Writes the lines to out
 * (ROLE_FOOTER texts, ALIGN_LEFT_TOP, not part of any Layout) and returns how many (0 when the page has
 * no footer or the row no help). -1 when a line is wider than STD_HELP_X1 - STD_HELP_X0. The caller
 * draws them for the focused row only, and clears them when focus leaves. */
int layoutFooter(const Page &page, const Metrics &m, int row, Control out[STD_HELP_LINES]);

/* The number of rows of a standard page whose footer help is invalid (too wide); 0 = all fit. */
int checkFooters(const Page &page, const Metrics &m);

enum ProblemKind {
	PROB_OVERLAP,		/* two shown controls share a pixel */
	PROB_IN_LOGO,		/* a control reaches the logo's box */
	PROB_PAST_EDGE,		/* a control comes within MENU_EDGE of an edge, or is off screen */
	PROB_TEXT_WIDE,		/* a button's label is wider than the button */
	PROB_UNREACHABLE,	/* a focusable control cannot be reached from the default focus (the explorer's page
	                 	 * arrows may: Left and Right on a row turn the page, the pointer reaches them) */
	PROB_BAD_LINK,		/* a link points at a control that is not focusable */
	/* Standard pages only (Page::standard != DENSITY_OFF); the old checks above apply to every page,
	 * except IN_LOGO, which uses the standard's own box there. */
	PROB_LABEL_WIDE,	/* a label is wider than STD_LABEL_MAX_W (224 px) */
	PROB_PAST_RIGHT,	/* a body control reaches past x STD_CTRL_X1 (616) */
	PROB_IN_STD_LOGO,	/* a control enters the standard's logo box (STD_LOGO_*) */
	PROB_BTN_TOUCH,		/* two action buttons, or an action and a segment, closer than STD_BTN_GAP */
	PROB_ARROW_TIGHT	/* a Cycle button too narrow for its widest value plus its two arrows (STD_CELL_PAD) */
};

struct Problem {
	int kind;	/* ProblemKind */
	int a, b;	/* control indices; b is -1 when there is only one */
};

/* Writes up to maxOut problems and returns how many there are. out may be NULL. */
int checkLayout(const Page &page, const Metrics &m, const Layout &lay, Problem *out, int maxOut);

const char *problemName(int kind);

} /* namespace engine */
} /* namespace menu */

#endif
