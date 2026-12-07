/**
 * Wii64 - CurrentRomFrame.cpp
 * Copyright (C) 2009 sepp256
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: sepp256@gmail.com
 *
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
#include "MenuEngine.h"	/* before Button.h: its include guard is BUTTON_H, a name the engine uses */
#include "CurrentRomFrame.h"
#include "MenuPageView.h"
#include "AchievementsFrame.h"
#include "OptionsFrame.h"
#include "SaveStatesFrame.h"
#include "../libgui/Button.h"
#include "../libgui/IPLFont.h"
#include "../libgui/resources.h"
#include "../libgui/FocusManager.h"
#include "../libgui/CursorManager.h"
#include "../libgui/MessageBox.h"
#include "../../wii/wiiSXconfig.h"
#include "../../core/psxcommon.h"
#include "../../wii/screenshot.h"
#include "MenuGlue.h"
#include "../../features/achievements/achievements.h"

extern "C" {
#include "../../wii/fileBrowser/fileBrowser.h"
#include "../../wii/fileBrowser/fileBrowser-libfat.h"
#include "../../wii/fileBrowser/fileBrowser-CARD.h"
extern long ISOgetTN(unsigned char *buffer);
void SysPrintf(const char *fmt, ...);	/* the debug layout log (PERF_PROF) */
}

void Func_ReturnFromCurrentRomFrame();
void Func_SetPlayGame();

namespace eng = menu::engine;

static menu::glue::ActionMenu *curMenu;

CurrentRomFrame::CurrentRomFrame()
{
	actions = new menu::glue::ActionMenu(this, CUR_MENU, Func_ReturnFromCurrentRomFrame);
	curMenu = actions;
	setDefaultFocus(actions->button(0));
	setBackFunc(Func_ReturnFromCurrentRomFrame);
	setEnabled(true);
}

int CurrentRomFrame::logoSpot() const { return CUR_MENU.logo; }

CurrentRomFrame::~CurrentRomFrame()
{
	curMenu = NULL;
	delete actions;
}

extern MenuContext *pMenuContext;
extern char CdromId[10];
extern char CdromLabel[33];
extern char debugInfo[256];

/* Show ISO Info: the ISO Info page (OptionsFrame.cpp ISOINFO_ROWS, an engine page of readouts) */
void Func_ShowRomInfo()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_OPTIONS, OptionsFrame::PAGE_ISOINFO);
}

extern BOOL hasLoadedISO;

extern "C" {
void SysReset();
int SysInit();   /* returns int (system.h, GamecubeMain.cpp); was declared void */
void SysClose();
void CheckCdrom();
void LoadCdrom();
}

void Func_ResetROM()
{
  SysClose();
	SysInit ();
	CheckCdrom();
  SysReset();
	LoadCdrom();
	menu::MessageBox::getInstance().setMessage("Game restarted");
	Func_SetPlayGame();
}

void Func_SwapCD()
{
	//Call Filebrowser with "Swap CD"
	explorerOpen(FileBrowserFrame::FILEBROWSER_SWAPCD);
}

extern "C" char mcd1Written;
extern "C" char mcd2Written;
extern "C" int LoadState(int force);
extern "C" int SaveState();
extern "C" void savestates_select_slot(unsigned int s);
extern "C" int StateExists(unsigned int slot);
static void refreshStateSlot();
static unsigned int which_slot = 0;
/* Set whenever the slot, or what is in it, may have changed. drawChildren then opens the
 * file once to see. Without it the label would cost a file open on every frame. */
static bool slotLabelStale = true;

/* The card message for this outcome on nativeSaveDevice (fileBrowser.c's table) */
static void cardMessage(int msg)
{
	if (const char *text = mcd_message(msg, nativeSaveDevice))
		menu::MessageBox::getInstance().setMessage(text);
}

void Func_LoadSave()
{
	if (!requireLoadedIso())
		return;
	cardMessage(mcd_load_all() ? MCD_MSG_LOADED : MCD_MSG_NOT_FOUND);
	mcd1Written = mcd2Written = false;
}

void Func_SaveGame()
{
  if(!mcd1Written && !mcd2Written) {
    menu::MessageBox::getInstance().setMessage("Nothing to save");
    return;
  }
	if (mcd_save_all())
		cardMessage(MCD_MSG_SAVED);
	else
		menu::MessageBox::getInstance().setMessage("Failed to save game");
}

void Func_LoadState()
{
    int status = LoadState(0);
    if (status == -1) {
        /* The file is from another build, or it is cut short. Neither is safe to load, but
         * the alternative is losing the state, so let the player decide. What comes back
         * may not run; Restart Game is next to this button. */
        if (menu::MessageBox::getInstance().askMessage(
                "This state is damaged or from another build. Load it anyway?"))
            status = LoadState(1);
        else
            return;
    }
    if (status == 1) {
        menu::MessageBox::getInstance().setMessage("Save State Loaded Successfully");
    } else if (status == -1) {
        menu::MessageBox::getInstance().setMessage("The state could not be read at all");
    } else {
        menu::MessageBox::getInstance().setMessage("Save doesn't exist");
    }
}

void Func_SaveState()
{
  if(SaveState()) {
    menu::MessageBox::getInstance().setMessage("Save State Saved Successfully");
  } else {
    menu::MessageBox::getInstance().setMessage("Error Saving State");
  }
  slotLabelStale = true;
}

/* The game the label was made for: state files are named by CdromId (misc.c stateFilename). */
static char slotLabelGame[sizeof CdromId];

/* "Slot 3", or "Slot 3*" when that slot holds a state this build can read. */
static void refreshStateSlot()
{
	char text[24];
	snprintf(text, sizeof text, "Slot %u%s", which_slot, StateExists(which_slot) ? "*" : "");
	if (curMenu)
		curMenu->setText(CUR_SLOT_BUTTON, text);
	memcpy(slotLabelGame, CdromId, sizeof slotLabelGame);
	slotLabelStale = false;
}

void CurrentRomFrame::drawChildren(menu::Graphics& gfx)
{
	if (!isVisible()) return;
	if (slotLabelStale || memcmp(slotLabelGame, CdromId, sizeof slotLabelGame)) refreshStateSlot();
	menu::Frame::drawChildren(gfx);
}

/* The Slot button: the slot list, with each slot's picture and date (SaveStatesFrame.cpp). The name
 * is from when the button stepped through the slots; the host test (tests/menu_pages_test.cpp) has a
 * stub of that name. */
void Func_StateCycle()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_SAVESTATES, 0);
}

unsigned int currentStateSlot(void) { return which_slot; }

/* A pick in the slot list: Load State and Save State use this slot now */
void pickStateSlot(unsigned int slot)
{
	which_slot = slot % 10;
	savestates_select_slot(which_slot);
	slotLabelStale = true;
}

/* Saves the picture on screen to screenshots/ on the SD card (screenshot.c) */
void Func_Screenshot()
{
	char file[40];
	char message[80];

	if (screenshot_save(file, sizeof file) == 0)
		sprintf(message, "Screenshot saved as screenshots/%s", file);
	else
		strcpy(message, "The screenshot could not be saved");
	menu::MessageBox::getInstance().setMessage(message);
}

void Func_ReturnFromCurrentRomFrame()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_MAIN);
}
