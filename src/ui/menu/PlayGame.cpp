/**
 * WiiStation - PlayGame.cpp
 *
 * Play Game's run (PlayGame.h): the menu hands the screen, the sound and the pads to the game, runs it (go), takes them
 * back, and answers the game's disc requests. Moved out of MainFrame.cpp unchanged (MENU_FORMS_PLAN.md step 6).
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

#include "MenuContext.h"
#include "PlayGame.h"
#include "../libgui/Gui.h"
#include "../libgui/GraphicsGX.h"
#include "../libgui/MenuColors.h"
#include "../libgui/FocusManager.h"
#include "../libgui/InputManager.h"
#include "../libgui/CursorManager.h"
#include "../libgui/MessageBox.h"
#include "../../features/achievements/achievements.h"
#include "../../features/cover_art/cover_cache.h"	/* cover_cache_stop */
#include "../../wii/disc_change.h"
#include "../../core/mcd_writer.h"
#include "DiscChangeFrame.h"
#include <ogc/lwp_watchdog.h>
#ifdef DEBUGON
# include <debug.h>
#endif
extern "C" {
#include "../../wii/fileBrowser/fileBrowser.h"
#include "../../wii/fileBrowser/fileBrowser-libfat.h"
#include "../../wii/fileBrowser/fileBrowser-SMB.h"
#include "../../../deps/opengx/GL/gl.h"
}

extern "C" {
void pauseAudio(void);  void pauseInput(void);
void resumeAudio(void); void resumeInput(void);
void go(void);
}

extern volatile char ws_shutdown;
extern int backFromMenu;
extern char menuActive;
extern char autoSave;
extern "C" char mcd1Written;
extern "C" char mcd2Written;

extern "C" void switchToTVMode(short dWidth, short dHeight, bool retMenu);
extern "C" void gxApplyEfbFormat(int game);

/* Waits until 'A' is released on every controller the menu reads (and a scripted A has ended): the press that
 * started the game (or answered the disc change page) must not reach it. Gui::draw reads the pads and formats
 * the USB pads' buffer first. */
static void waitForARelease()
{
	menu::Cursor::getInstance().setFreezeAction(true);
	menu::Focus::getInstance().setFreezeAction(true);
	int buttonHeld = 1;
	while(buttonHeld)
	{
		buttonHeld = 0;
		menu::Gui::getInstance().draw();
		menu::Input::forEachSource([&](int, const menu::Input::SrcKeys &k) {
			if (k.cur & k.a) buttonHeld++;
		});
	}
	menu::Cursor::getInstance().setFreezeAction(false);
	menu::Focus::getInstance().setFreezeAction(false);
}

/* The screen, the sound and the pads as the game has them, until go() returns; leaveGame gives them back to the menu. */
static void enterGame()
{
	menu::Gui::getInstance().gfx->clearEFB(MC_BLACK, GX_MAX_Z24);   /* far: OpenGX reads depth as bit 15 = 0 there (STP_BIT15.md) */
	resumeAudio();
	resumeInput();
	menuActive = 0;
#ifdef DEBUGON
	_break();
#endif
	if (originalMode)
		backFromMenu = 1;
	syncFrameLimit();
	glResetCacheRegion();
	gxApplyEfbFormat(1);	/* GxColor: the game's EFB format (GraphicsGX.cpp) */
}

static void leaveGame()
{
	gxApplyEfbFormat(0);
#ifdef DEBUGON
	_break();
#endif
	menuActive = 1;
	pauseInput();
	pauseAudio();

	if (originalMode)
		switchToTVMode(640, 480, 1);
}

extern "C" int chain_step_overdue(void);   /* GamecubeMain.cpp: this chain step's wall-clock deadline has passed */

/* go() returned because the game asked for another disc (disc_change.h): the page asks the player (or counts
 * down), and the game goes on with the disc it settles on. False when go() returned for any other reason. */
static bool answerDiscRequest()
{
	if (!discChange_pending() || ws_shutdown)
		return false;
	dc_list discs;
	discChange_list(&discs);
	/* A chain step has no one to answer, and its vblanks do not run while the prompt waits: past its wall-clock
	 * deadline the step ends, as a game end would, and the prompt is not entered again. */
	if (chain_step_overdue() || !discChangeFrame_Run(discs)) {
		if (!ws_shutdown)
			discChange_log("discprompt: chain step deadline passed: the step ends\n");
		discChange_clear();
		return false;
	}
	discChange_answered();
	waitForARelease();   /* the A that swapped must not be the game's first press */
	return true;
}

void PlayGame_run()
{
	waitForARelease();   /* before play/resume game */
	discChange_clear();
	extern bool executingBios;
	executingBios = false;
#ifdef HW_RVL
	pause_netinit_thread();
	pauseRemovalThread();
#endif
	cover_cache_stop();   /* the explorer's cover worker: nothing loading, no covers held, during play */
	if (achievements_loading()) {   /* Official: the set's parse, here and not in the game's first seconds */
		u64 end = gettime() + millisecs_to_ticks(8000);
		menu::MessageBox::getInstance().fadeMessage("Loading achievements...");
		while (achievements_loading() && gettime() < end) {
			achievements_idle();
			menu::Gui::getInstance().draw();
		}
	}
	do {
		enterGame();
		go();
		leaveGame();
	} while (answerDiscRequest());


	/* Auto save: a short fading note when it worked, a message to dismiss when a card failed */
	if (autoSave == AUTOSAVE_ENABLE && (mcd1Written || mcd2Written)) {
		if (!mcd_save_all())
			menu::MessageBox::getInstance().setMessage("Failed to save game");
		else if (const char *text = mcd_message(MCD_MSG_AUTOSAVED, nativeSaveDevice))
			menu::MessageBox::getInstance().fadeMessage(text);
	}
	else if (mcd_writer_unsaved())   /* no auto save: go()'s own last try failed */
		menu::MessageBox::getInstance().setMessage("Failed to save game");
#ifdef HW_RVL
  continueRemovalThread();
  resume_netinit_thread();
#endif
}
