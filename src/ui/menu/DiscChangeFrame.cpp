/**
 * WiiStation - DiscChangeFrame.cpp
 * The disc change prompt (DiscChangeFrame.h). A standard page of rows, built when it opens:
 *
 *   In the drive   Disc 2
 *   Swap to        [Disc 1] [Disc 2] [Disc 3] [Disc 4]     one lit, and focused; the one in the drive is greyed
 *   Status         Swapping to Disc 3 in 8 s
 *                  [Keep Disc 2]
 *
 * More than four discs make a second row of choices. The lit disc follows the focus, so Left and Right change what
 * the countdown will swap to. The countdown runs on the time base (gettime), not on a frame count: the emulation
 * is stopped, and every frame it counts is frozen.
**/

#include <stdio.h>
#include <string.h>
#include <ogc/lwp_watchdog.h>
#include "MenuGlue.h"
#include "MenuPageView.h"
#include "MenuContext.h"
#include "DiscChangeFrame.h"
#include "MenuEngine.h"
#include "../libgui/Button.h"
#include "../libgui/TextBox.h"
#include "../libgui/Gui.h"
#include "../../wii/wiiSXconfig.h"

extern MenuContext *pMenuContext;
extern "C" void SysPrintf(const char *fmt, ...);
extern volatile char ws_shutdown;   /* GamecubeMain.cpp: the power button or the loader's exit is on its way */
extern "C" void menu_script_start(const char *keys, unsigned delay);   /* libgui/InputManager.cpp */
extern "C" const char *chain_discprompt(void);                         /* GamecubeMain.cpp: the chain line's DiscPrompt= keys */
extern "C" int chain_step_overdue(void);                               /* GamecubeMain.cpp: the chain step's wall-clock deadline has passed */

namespace eng = menu::engine;

enum { COUNTDOWN_SECS = 10, SLOTS = eng::MAX_SLOTS, SCRIPT_DELAY_FRAMES = 20 };

/* The one page, as the Account and Options frames keep theirs. */
static menu::glue::PageView *view;
static dc_list discs;                       /* what the page was opened for */
static eng::Page page;
static eng::Row rows[eng::MAX_ROWS];
static eng::FooterHelp help[eng::MAX_ROWS];
static eng::ActionButton keepAction;
static const char *names[DC_MAX_DISCS];
static char keepText[DC_LABEL + 8];
static int rowStatus, rowKeep, swapRows, rowSwap[2];   /* the rows by what they are; swapRows 0: no other disc */
static int target;                          /* the lit disc: what the countdown and a click swap to */
static int shownTarget;
static bool armed, failed;
static char failedText[menu::glue::PageView::VALUE_LEN];
static unsigned long long deadline;         /* the time base when Auto swaps */
static DiscChangeFrame::Answer result;

/* The theme's inactive tone is barely darker than an active button, so the disc in the drive is faded on this
 * page: it reads as a label, not a choice. (Order: focus, inactive, active, selected, label.) */
static GXColor choiceColors[5] = {{255, 255, 255, 255}, {200, 200, 200, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}};
static GXColor inDriveColors[5] = {{255, 255, 255, 255}, {255, 255, 255, 90}, {255, 255, 255, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}};

static const char *const SWAP_HELP[2] = {
	"A swaps to the disc that is lit. Left and Right pick another disc.",
	"B keeps the disc in the drive." };
static const char *const KEEP_HELP[2] = { "The game goes on with the disc that is in the drive.", NULL };

static bool counting()
{
	return !failed && discChange == DISCCHANGE_AUTO && discs.next >= 0;
}

static int secondsLeft()
{
	if (!armed)
		return COUNTDOWN_SECS;
	const long long left = (long long)(deadline - gettime());
	return left <= 0 ? 0 : (int)((ticks_to_millisecs(left) + 999) / 1000);
}

/* The status line now. */
static void statusText(char *out, size_t size)
{
	if (discs.next < 0)
		snprintf(out, size, "No other disc found");
	else if (failed)
		snprintf(out, size, "%s", failedText);
	else if (counting())
		snprintf(out, size, "Swapping to %s in %d s", discs.disc[target].label, secondsLeft());
	else
		snprintf(out, size, "Waiting for your answer");
}

static menu::Button *discButton(int disc)
{
	return view->slotButton(rowSwap[disc / SLOTS], disc % SLOTS);
}

/* The rows, from the discs: the engine lays them out and the view puts its widgets there. */
static void layout()
{
	memset(rows, 0, sizeof rows);
	memset(help, 0, sizeof help);
	int r = 0;

	rows[r].kind = eng::ROW_READOUT;
	rows[r].label = "In the drive";
	rows[r].text = view->value(r);
	snprintf(view->value(r), menu::glue::PageView::VALUE_LEN, "%s", discs.disc[discs.current].label);
	r++;

	for (int k = 0; k < swapRows; k++, r++)
	{
		const int first = k * SLOTS;
		rows[r].kind = eng::ROW_CHOICE;
		rows[r].label = k == 0 ? "Swap to" : NULL;
		rows[r].names = names + first;
		rows[r].lo = first;
		rows[r].count = discs.n - first < SLOTS ? discs.n - first : SLOTS;
		rows[r].value = target;
		if (discs.current >= first && discs.current < first + rows[r].count)
			rows[r].inactive = 1u << (discs.current - first);   /* shown, never a target: it is in the drive */
		help[r].line[0] = SWAP_HELP[0];
		help[r].line[1] = SWAP_HELP[1];
		rowSwap[k] = r;
	}

	rowStatus = r;
	rows[r].kind = eng::ROW_READOUT;
	rows[r].label = "Status";
	rows[r].text = view->value(r);
	statusText(view->value(r), menu::glue::PageView::VALUE_LEN);
	r++;

	rowKeep = r;
	snprintf(keepText, sizeof keepText, "Keep %s", discs.disc[discs.current].label);
	keepAction.text = keepText;
	rows[r].kind = eng::ROW_BUTTONS;
	rows[r].count = 1;
	rows[r].actions = &keepAction;
	help[r].line[0] = KEEP_HELP[0];
	r++;

	page.title = "Disc change requested";
	page.rows = rows;
	page.nRows = r;
	page.logo = eng::LOGO_SPOT_BOTTOM;
	page.focus = eng::FOCUS_ROWS;
	page.standard = eng::DENSITY_REGULAR;
	page.footer = help;

	if (!view->show(page, true))
		SysPrintf("DiscChangeFrame: the page does not fit the menu engine\n");
	for (int i = 0; i < discs.n && swapRows; i++)
	{
		view->setLit(rowSwap[i / SLOTS], i % SLOTS, i == target);
		discButton(i)->setButtonColors(i == discs.current ? inDriveColors : choiceColors);
	}
	shownTarget = target;
}

static void swapTo(int disc)
{
	if (disc == discs.current)
		return;
	if (discChange_swap(&discs, disc) == 0)
		result = DiscChangeFrame::SWAPPED;
	else
	{
		failed = true;   /* the old disc is in the drive still; Auto stops counting, the player decides */
		snprintf(failedText, sizeof failedText, "Cannot open %s", discs.disc[disc].label);
	}
}

static void keep()
{
	discChange_log("discprompt: kept %s\n", discs.disc[discs.current].label);
	result = DiscChangeFrame::KEPT;
}

static void click(void *, int row, int slot)
{
	if (row == rowKeep)
		keep();
	else
		for (int k = 0; k < swapRows; k++)
			if (row == rowSwap[k])
				swapTo(k * SLOTS + slot);
}

DiscChangeFrame::DiscChangeFrame()
{
	view = new menu::glue::PageView(this, click, NULL, keep, "Disc change requested");
	setBackFunc(keep);
	setEnabled(true);
}

DiscChangeFrame::~DiscChangeFrame()
{
	delete view;
	view = NULL;
}

int DiscChangeFrame::logoSpot() const { return eng::LOGO_SPOT_BOTTOM; }

void DiscChangeFrame::open(const dc_list &list)
{
	discs = list;
	for (int i = 0; i < discs.n; i++)
		names[i] = discs.disc[i].label;
	swapRows = discs.next < 0 ? 0 : (discs.n + SLOTS - 1) / SLOTS;
	target = discs.next >= 0 ? discs.next : discs.current;
	result = OPEN;
	armed = failed = false;

	view->hideAll();
	layout();
	setDefaultFocus(swapRows ? discButton(target) : view->rowButton(rowKeep));
}

void DiscChangeFrame::arm()
{
	armed = true;
	deadline = gettime() + millisecs_to_ticks(COUNTDOWN_SECS * 1000);
	if (chain_discprompt()[0])   /* a chain line's scripted answer */
	{
		/* A controller's first press on a page only joins (its focus appears on the default button; FocusManager.cpp),
		 * except B, which is Back. A person's first press has the same effect, so the script starts with one that
		 * moves nothing and its keys mean what they say: "R.A" is Right, then A. */
		char keys[64];
		snprintf(keys, sizeof keys, "U.%s", chain_discprompt());
		menu_script_start(keys, SCRIPT_DELAY_FRAMES);
	}
}

DiscChangeFrame::Answer DiscChangeFrame::answer() const { return result; }

/* What the page does between frames: the lit disc follows the focus, Auto counts down, and the text is laid out
 * again when it or the lit disc changed (the text is centred; once a second at most). */
void DiscChangeFrame::update()
{
	if (result != OPEN)
		return;
	for (int i = 0; i < discs.n && swapRows; i++)
		if (i != discs.current && discButton(i)->getFocus())
			target = i;
	if (armed && counting() && secondsLeft() == 0)
		swapTo(target);
	if (result != OPEN)
		return;
	char text[menu::glue::PageView::VALUE_LEN];
	statusText(text, sizeof text);
	if (strcmp(text, view->value(rowStatus)) || target != shownTarget)
		layout();
}

void DiscChangeFrame::drawChildren(menu::Graphics &gfx)
{
	if (!isVisible())
		return;
	view->update(page);
	Frame::drawChildren(gfx);
}

bool discChangeFrame_Run(const dc_list &list)
{
	DiscChangeFrame *frame = static_cast<DiscChangeFrame*>(pMenuContext->getFrame(MenuContext::FRAME_DISCCHANGE));
	const int previous = pMenuContext->shownFrame(), previousSubmenu = pMenuContext->shownSubmenu();

	frame->open(list);
	pMenuContext->setActiveFrame(MenuContext::FRAME_DISCCHANGE);
	frame->arm();
	while (frame->answer() == DiscChangeFrame::OPEN && !ws_shutdown && !chain_step_overdue())
	{
		menu::Gui::getInstance().draw();
		frame->update();
	}
	pMenuContext->setActiveFrame(previous, previousSubmenu);
	return frame->answer() != DiscChangeFrame::OPEN;
}
