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
#include "StatePic.h"
#include <ctime>
#include "../libgui/Button.h"
#include "../libgui/TextBox.h"
#include "../libgui/IPLFont.h"
#include "../libgui/resources.h"
#include "../libgui/FocusManager.h"
#include "../libgui/CursorManager.h"
#include "../libgui/MessageBox.h"
#include "../../wii/wiiSXconfig.h"
#include "../../core/psxcommon.h"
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

/* The picked slot as the picture button shows it (StatePic.h), and the caption under it */
static StateSlot curPic;
static char captionText[48];
static char *captionPtr = captionText;
static menu::glue::ActionMenu *curActions;	/* the page's buttons, for stateFocusPicture */

CurrentRomFrame::CurrentRomFrame()
{
	actions = curActions = new menu::glue::ActionMenu(this, CUR_MENU, Func_ReturnFromCurrentRomFrame);
	/* the caption: centered under the picture button, between its face (the button less its shadow) and the state
	 * buttons' row */
	const menu::Button *pic = actions->button(CUR_PIC_BUTTON);
	caption = new menu::TextBox(&captionPtr, pic->getX() + pic->getWidth() / 2, pic->getY() + pic->getHeight() - STD_BTN_SHADOW + 16,
	                            0.8f, true);
	add(caption);
	setDefaultFocus(actions->button(0));
	setBackFunc(Func_ReturnFromCurrentRomFrame);
	setEnabled(true);
}

int CurrentRomFrame::logoSpot() const { return CUR_MENU.logo; }

CurrentRomFrame::~CurrentRomFrame()
{
	statePicFree(curPic);
	remove(caption);
	delete caption;
	delete actions;
	curActions = NULL;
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
	if (!requireLoadedIso())
		return;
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
static void refreshStateSlot();
static unsigned int which_slot = 0;
/* Set whenever the slot, or what is in it, may have changed. drawChildren then reads the
 * file once. Without it the picture would cost a file read on every frame. */
static bool slotLabelStale = true;

/* The card message for this outcome (fileBrowser.c's table) */
static void cardMessage(int msg)
{
	if (const char *text = mcd_message(msg))
		menu::MessageBox::getInstance().setMessage(text);
}

void Func_LoadSave()
{
	if (!requireLoadedIso())
		return;
	const int msg = mcd_load_all();
	const char *text = mcd_message(msg), *joined = mcd_join_message();
	char both[256];
	snprintf(both, sizeof both, "%s%s%s", text ? text : "", joined ? "\n" : "", joined ? joined : "");
	menu::MessageBox::getInstance().setMessage(both);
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

/* The game the picture was read for: state files are named by CdromId (misc.c stateFilename). */
static char slotLabelGame[sizeof CdromId];

/* The picked slot's picture and its caption, "< Slot 3 - today 14:44 >" or "< Slot 4 - Empty >" */
static void refreshStateSlot()
{
	statePicInfo(curPic, (int)which_slot, (long long)time(NULL));	/* frees the last slot's texture */
	statePicLoad(curPic, (int)which_slot);
	snprintf(captionText, sizeof captionText, "< %s - %s >", curPic.text, curPic.note);
	memcpy(slotLabelGame, CdromId, sizeof slotLabelGame);
	slotLabelStale = false;
}

void CurrentRomFrame::drawChildren(menu::Graphics& gfx)
{
	if (!isVisible()) return;
	if (slotLabelStale || memcmp(slotLabelGame, CdromId, sizeof slotLabelGame)) refreshStateSlot();
	menu::Frame::drawChildren(gfx);
	/* the picture 2x (256 x 192) centered on the face of its 272 x 212 button, 8 px in on all four sides: the
	 * button's own face, focused or not, is the frame around it, so the picture shows focus as every other button does */
	static_assert(CUR_PIC_W == STATE_PIC_W * 2 && CUR_PIC_H == STATE_PIC_H * 2, "Current ISO's picture is the state picture 2x");
	const menu::Button *pic = actions->button(CUR_PIC_BUTTON);
	const int bx = (int)pic->getX(), by = (int)pic->getY();
	statePicDraw(gfx, curPic, STD_FACE_PIC_X(bx, (int)pic->getWidth(), CUR_PIC_W), STD_FACE_PIC_Y(by, (int)pic->getHeight(), CUR_PIC_H),
	             CUR_PIC_W, CUR_PIC_H);
}

void CurrentRomFrame::turn(int dir) { stateSlotStep(dir); }

void CurrentRomFrame::hideFrame()
{
	statePicFree(curPic);
	slotLabelStale = true;	/* read again when shown: a slot may have been saved or loaded meanwhile */
	menu::Frame::hideFrame();
}

/* All Slots: the slot list, with each slot's picture and date (SaveStatesFrame.cpp). The name is from
 * when the button stepped through the slots; the host test (tests/menu_pages_test.cpp) has a stub of it. */
void Func_StateCycle()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_SAVESTATES, 0);
}

/* A on the picture: the slot view, filled or empty (an empty slot's view has Save: nothing is saved
 * until the player picks it, MENU_PLAN 3.4 step 2) */
void Func_StatePicture()
{
	stateSlotOpen(which_slot);
}

/* Back here from the slot view's Load or Save (called after the switch): focus on the picture
 * the view was opened from, as B gives. Without it the switch landed on Restart Game, the page's default, one A
 * from restarting the game (a walk did that, 2026-12-08). */
void stateFocusPicture()
{
	if (curActions)
		menu::Focus::getInstance().setReturnFocus(curActions->button(CUR_PIC_BUTTON));
}

/* Left / Right on the picture and Turn: the previous / next slot, 9 and 0 wrapping */
void stateSlotStep(int dir)
{
	pickStateSlot((which_slot + (dir < 0 ? 9u : 1u)) % 10);
}

unsigned int currentStateSlot(void) { return which_slot; }

/* A pick in the slot list: Load State and Save State use this slot now */
void pickStateSlot(unsigned int slot)
{
	which_slot = slot % 10;
	savestates_select_slot(which_slot);
	slotLabelStale = true;
}

void Func_ReturnFromCurrentRomFrame()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_MAIN);
}
