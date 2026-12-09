/**
 * WiiStation - pages/ActionPages.h
 *
 * The action menus: Main and Current ISO. A page of buttons that each do one thing, placed in rows. The
 * form is menu::glue::ActionMenu (MenuPageView.h); this file is the data of the two pages, plain tables
 * and function names that the Wii build and the host test (tests/menu_pages_test.cpp) both compile.
 *
 * A button is one line: its text, what A does, its row and slot (column) in the row, its width and how far
 * below the row's top it sits (0 = at the top), and optionally its height (0 = the row's 56) and what Left and
 * Right do on it (step: they step something, the focus stays). A row says where its first button starts and
 * the gap between buttons. Add, move or rename a button here; the rows, the focus links and the cursor follow.
**/

#ifndef ACTIONPAGES_H
#define ACTIONPAGES_H

#include <stddef.h>
#include <string.h>
#include "../MenuEngine.h"

struct ActionDef
{
	const char	*text;
	void		(*click)(void);
	int			row, slot;
	float		width, dy;
	float		h;					/* 0 = grid::BUTTON_H; a taller button reaches into the rows under it */
	void		(*step)(int dir);	/* Left (-1) and Right (+1) on this button, instead of moving the focus; NULL = none */
};

struct ActionRowDef { float x0, gap; };

struct ActionMenuDef
{
	const char						*name;		/* for the layout log */
	const ActionDef					*acts;
	int								nActs;
	const ActionRowDef				*rows;
	int								nRows;
	float							rowY0;		/* the first row's top */
	menu::engine::LogoSpot			logo;
	const menu::engine::LinkOverride *links;	/* focus links the rule does not give */
	int								nLinks;
	menu::engine::FocusMode			focus;		/* FOCUS_ROWS (0, the default) or FOCUS_GEOMETRY (a free layout) */
};

#define ACTION_COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ---- Main: seven rows of one button, 200 wide at x 315, 60 apart from y 36 ---- */

void Func_LoadROM();
void Func_CurrentROM();
void Func_Settings();
void Func_Players();
void Func_Credits();
void Func_ExitToLoader();
void Func_PlayGame();

enum { MAIN_PLAY = 6 };		/* the button that says Play Game or Resume Game */

static const ActionDef MAIN_ACTS[] =
{	//	text			A does				row slot width    dy
	{	"Load ISO",		Func_LoadROM,		0, 0, 200.0f, 0.0f },
	{	"Current ISO",	Func_CurrentROM,	1, 0, 200.0f, 0.0f },
	{	"Settings",		Func_Settings,		2, 0, 200.0f, 0.0f },
	{	"Players",		Func_Players,		3, 0, 200.0f, 0.0f },
	{	"Credits",		Func_Credits,		4, 0, 200.0f, 0.0f },
	{	"Quit",			Func_ExitToLoader,	5, 0, 200.0f, 0.0f },
	{	"Play Game",	Func_PlayGame,		6, 0, 200.0f, 0.0f },
};
static const ActionRowDef MAIN_ROW_PLACE[] =
{
	{ 315.0f, 0.0f }, { 315.0f, 0.0f }, { 315.0f, 0.0f }, { 315.0f, 0.0f }, { 315.0f, 0.0f }, { 315.0f, 0.0f }, { 315.0f, 0.0f },
};
static const ActionMenuDef MAIN_MENU =
{
	"Main", MAIN_ACTS, ACTION_COUNT(MAIN_ACTS), MAIN_ROW_PLACE, ACTION_COUNT(MAIN_ROW_PLACE),
	36.0f, menu::engine::LOGO_SPOT_TOP, NULL, 0,	/* the last row ends at 452 */
};

/* ---- Current ISO (MENU_PLAN 3.4, design E): the game's buttons in a column on the left, the picked save
 * slot's picture on the right (a button 272 x 212 over rows 0-3: A opens the slot, Left and Right step it),
 * the state buttons under it; geometry focus; the logo is bottom right ---- */

void Func_ShowRomInfo();
void Func_ResetROM();
void Func_SwapCD();
void Func_LoadSave();
void Func_SaveGame();
void Func_LoadState();
void Func_SaveState();
void Func_StateCycle();
void Func_ScreenshotGrid();	/* ShotGridFrame.cpp: the screenshot grid */
void Func_AchievementsList();
void Func_Cheats();
void Func_StatePicture();
void stateSlotStep(int dir);

enum { CUR_PIC_BUTTON = 1 };	/* the slot's picture: CurrentRomFrame draws it inside this button */
/* the picture: the 128 x 96 state picture 2x (StatePic.h), inset 8 px on all four sides of the button's face, so the
 * button is 272 x 212 (a 208 face and its shadow, STD_PIC_BTN_H in MenuLayout.h) */
enum { CUR_PIC_W = 256, CUR_PIC_H = 192, CUR_PIC_INSET = 8 };

static const ActionDef CUR_ACTS[] =
{	//	text				A does					row slot width   dy     h      Left/Right
	{	"Restart Game",		Func_ResetROM,			0, 0, 272.0f,  0.0f,   0.0f, NULL },
	{	"",					Func_StatePicture,		0, 1, (float)STD_PIC_BTN_W(CUR_PIC_W, CUR_PIC_INSET), 0.0f,
		(float)STD_PIC_BTN_H(CUR_PIC_H, CUR_PIC_INSET), stateSlotStep },
	{	"Swap CD",			Func_SwapCD,			1, 0, 272.0f,  0.0f,   0.0f, NULL },
	{	"Load MemCards",	Func_LoadSave,			2, 0, 272.0f,  0.0f,   0.0f, NULL },
	{	"Save MemCards",	Func_SaveGame,			3, 0, 272.0f,  0.0f,   0.0f, NULL },
	{	"Show ISO Info",	Func_ShowRomInfo,		4, 0, 272.0f,  0.0f,   0.0f, NULL },
	{	"Load State",		Func_LoadState,			4, 1, 148.0f,  0.0f,   0.0f, NULL },
	{	"Save State",		Func_SaveState,			4, 2, 148.0f,  0.0f,   0.0f, NULL },
	{	"Achievements",		Func_AchievementsList,	5, 0, 272.0f,  0.0f,   0.0f, NULL },
	{	"All Slots",		Func_StateCycle,		5, 1, 148.0f,  0.0f,   0.0f, NULL },
	{	"Screenshots",		Func_ScreenshotGrid,	5, 2, 148.0f,  0.0f,   0.0f, NULL },
	{	"Cheats",			Func_Cheats,			6, 0, 272.0f,  0.0f,   0.0f, NULL },
};
/* Rows 60 apart from y 24; the left column at x 24, the picture at x 326 (gap 30), the state buttons from x 308:
 * both centered on x 462 */
static const ActionRowDef CUR_ROW_PLACE[] =
{
	{ 24.0f, 30.0f }, { 24.0f, 0.0f }, { 24.0f, 0.0f }, { 24.0f, 0.0f }, { 24.0f, 12.0f }, { 24.0f, 12.0f }, { 24.0f, 0.0f },
};
/* Up from the picture wraps to All Slots (Q103), not Swap CD on the left. Down from All Slots stays Cheats: it lies Down */
static const menu::engine::LinkOverride CUR_LINKS[] =
{
	{ 0, 1, menu::engine::DIR_UP, 5, 1 },
};
static const ActionMenuDef CUR_MENU =
{
	"Current ISO", CUR_ACTS, ACTION_COUNT(CUR_ACTS), CUR_ROW_PLACE, ACTION_COUNT(CUR_ROW_PLACE),
	24.0f, menu::engine::LOGO_SPOT_BOTTOM, CUR_LINKS, ACTION_COUNT(CUR_LINKS), menu::engine::FOCUS_GEOMETRY,
};

/* ---- The engine page of an action menu: the Wii's ActionMenu and the host test build it here ---- */

enum { ACTION_MAX = 12 };

struct ActionPage
{
	menu::engine::ActionButton	acts[menu::engine::MAX_ROWS][menu::engine::MAX_SLOTS];
	menu::engine::Row			rows[menu::engine::MAX_ROWS];
	menu::engine::Page			page;
};

/* texts[k] is button k's text. False when the table does not fit the engine's arrays (nothing is built). */
static inline bool buildActionPage(const ActionMenuDef &d, const char *const *texts, ActionPage &o)
{
	namespace eng = menu::engine;
	int rowCount[eng::MAX_ROWS] = { 0 };
	if (d.nActs > ACTION_MAX || d.nRows > eng::MAX_ROWS)
		return false;
	for (int k = 0; k < d.nActs; k++)
		if (d.acts[k].row < 0 || d.acts[k].row >= d.nRows || d.acts[k].slot < 0 || d.acts[k].slot >= eng::MAX_SLOTS)
			return false;
	memset(&o, 0, sizeof o);
	for (int k = 0; k < d.nActs; k++)
	{
		const ActionDef &a = d.acts[k];
		eng::ActionButton &b = o.acts[a.row][a.slot];
		b.text  = texts[k];
		b.width = a.width;
		b.dy    = a.dy;
		b.h     = a.h;
		if (a.slot + 1 > rowCount[a.row])
			rowCount[a.row] = a.slot + 1;	/* a row holds slots 0 .. its last one */
	}
	for (int r = 0; r < d.nRows; r++)
	{
		o.rows[r].kind    = eng::ROW_BUTTONS;
		o.rows[r].count   = rowCount[r];
		o.rows[r].actions = o.acts[r];
		o.rows[r].x0      = d.rows[r].x0;
		o.rows[r].gap     = d.rows[r].gap;
	}
	o.page.rows       = o.rows;
	o.page.nRows      = d.nRows;
	o.page.logo       = d.logo;
	o.page.focus      = d.focus;
	o.page.rowY0      = d.rowY0;
	o.page.overrides  = d.links;
	o.page.nOverrides = d.nLinks;
	return true;
}

#endif
