/**
 * WiiSX - MainFrame.cpp
 * Copyright (C) 2009 sepp256
 *
 * WiiSX homepage: http://www.emulatemii.com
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
#include "../../wii/version.h"
#include "MainFrame.h"
#include "MenuPageView.h"
#include "SettingsFrame.h"
#include "../libgui/Button.h"
#include "../libgui/IPLFont.h"
#include "../libgui/Gui.h"
#include "../libgui/InputStatusBar.h"
#include "../libgui/resources.h"
#include "../libgui/FocusManager.h"
#include "../libgui/InputManager.h"
#include "../libgui/CursorManager.h"
#include "../libgui/MessageBox.h"
#include "../../features/players/players.h"
#include "PlayGame.h"
#include "MenuGlue.h"
#ifdef DEBUGON
# include <debug.h>
#endif
#ifdef SHOW_DEBUG
#include "../../wii/DEBUG.h"
#endif // SHOW_DEBUG
extern "C" {
#ifdef WII
#include <di/di.h>
#endif
#include "../../wii/fileBrowser/fileBrowser.h"
#include "../../wii/fileBrowser/fileBrowser-libfat.h"
#include "../../wii/fileBrowser/fileBrowser-CARD.h"
#include "../../wii/fileBrowser/fileBrowser-SMB.h"
#include "../../../deps/opengx/GL/gl.h"
}
#include <ogc/dvd.h>
#include "../../wii/HidController/KernelHID.h"

static void Func_BackToGame();
extern BOOL hasLoadedISO;

namespace eng = menu::engine;

/* The Play button says Play Game, or Resume Game once a game has been played and the menu was opened
 * from it. The menu (the page's buttons) exists once the frame is made. */
static menu::glue::ActionMenu *mainMenu;
static bool resumeLabel;

static void setPlayLabel(bool resume)
{
	resumeLabel = resume;
	if (mainMenu)
		mainMenu->setText(MAIN_PLAY, resume ? "Resume Game" : "Play Game");
}

MainFrame::MainFrame()
{
	inputStatusBar = new menu::InputStatusBar(450,100);
	add(inputStatusBar);

	actions = new menu::glue::ActionMenu(this, MAIN_MENU, Func_BackToGame);
	mainMenu = actions;
	setPlayLabel(resumeLabel);
	setDefaultFocus(actions->button(0));
	setBackFunc(Func_BackToGame);	/* B with the pointer on no button */
	setEnabled(true);
}

int MainFrame::logoSpot() const { return MAIN_MENU.logo; }

/* A small amber disc on the Players button's top right corner while an active seat has no Mii
 * ("players start empty"); gone when achievements are off or every active seat is seated. */
void MainFrame::drawChildren(menu::Graphics& gfx)
{
	Frame::drawChildren(gfx);
	if (!isVisible() || players_unseated(NULL) <= 0)
		return;
	gfx.setTEV(GX_PASSCLR);
	gfx.enableBlending(true);
	gfx.setColor(MC_MAIN_BADGE_RING);
	gfx.fillRing(503, 231, 0, 8, 48);
	gfx.setColor(MC_MAIN_BADGE);
	gfx.fillRing(503, 230, 0, 6, 48);
}

MainFrame::~MainFrame()
{
	mainMenu = NULL;
	delete actions;
	delete inputStatusBar;
}

extern MenuContext *pMenuContext;

void Func_LoadROM()
{
	explorerOpen(FileBrowserFrame::FILEBROWSER_LOADISO);   /* the explorer, on the last source used */
}

bool requireLoadedIso()
{
	if (hasLoadedISO)
		return true;
	menu::MessageBox::getInstance().setMessage("Please load an ISO first");
	return false;
}

void Func_CurrentROM()
{
	if (!requireLoadedIso())
		return;
	pMenuContext->setActiveFrame(MenuContext::FRAME_CURRENTROM);
}

void Func_Settings()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_SETTINGS,SettingsFrame::SUBMENU_VIDEO);
}

void Func_Players()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_PLAYERS, 0);   /* the two-argument form runs activateSubmenu: it starts the Mii reader */
}

void Func_Credits()
{
	char CreditsInfo[512] = "";
#ifdef HW_RVL
	sprintf(CreditsInfo,"WiiStation " WIISTATION_VERSION "\n");
#else
	sprintf(CreditsInfo,"CubeStation " WIISTATION_VERSION "\n");
#endif
	strcat(CreditsInfo,"www.github.com/xjsxjs197/WiiSXRX_2022\n");
	strcat(CreditsInfo,"WiiStation: xjsxjs197 - Icon: Dakangel\n");
	strcat(CreditsInfo,"- Original WiiSX team: -\n");
	strcat(CreditsInfo,"emu_kidid - general coding\n");
	strcat(CreditsInfo,"sepp256 - graphics & menu\n");
	strcat(CreditsInfo,"tehpola - audio\n");
	strcat(CreditsInfo,"PCSX/-df/-R/-Revolution/-ReARMed\n");
	strcat(CreditsInfo,"teams\n");
	strcat(CreditsInfo,"pcercuei - Lightrec\n");

	char wiiDetails[30];
	char wiiInfo[20];
#ifdef HW_RVL
	if(!IsWiiU()) {
		sprintf(wiiInfo, "Wii (729 MHz)");
	}
	else if(IsWiiUFastCPU()) {
		sprintf(wiiInfo, "vWii (1.215 GHz)");
	}
	else {
		sprintf(wiiInfo, "vWii (729 MHz)");
	}
	sprintf(wiiDetails, "IOS: %d / %s", IOS_GetVersion(), wiiInfo);
#endif
#ifdef HW_RVL
	strcat(CreditsInfo,"FIX94 - Wii U GamePad support\n");
	strcat(CreditsInfo,"matguitarist - USB 2.0 support\n");
	strcat(CreditsInfo,"Daxtsu - libwupc support\n");
	strcat(CreditsInfo,"NiuuS - WiiSXRX fork\n");
	strcat(CreditsInfo,"\n");
	strcat(CreditsInfo, wiiDetails);
#endif

	menu::MessageBox::getInstance().setMessage(CreditsInfo);
}

extern volatile char ws_shutdown;
extern "C" void SysClose();

/* Quit, after the question (also an input script's "menupage 90", MenuContext.cpp) */
extern "C" void quit_crumb(const char *fmt, ...);   /* Gui.cpp: the Quit log */
extern "C" void quit_log_begin(const char *how);

void ExitToLoaderNow()
{
        quit_log_begin(hasLoadedISO ? "Quit, a game loaded" : "Quit, no game");
        #ifdef HW_RVL
        HIDClose(0);
        quit_crumb("HIDClose(0) done");
        #endif
        ws_shutdown = 2;
        if (hasLoadedISO)
        {
            SysClose();
            quit_crumb("SysClose done");
        }
}

void Func_ExitToLoader()
{
    if (menu::MessageBox::getInstance().askMessage("Are you sure you want to exit to loader?"))
        ExitToLoaderNow();
}

extern "C" {
void cpu_init();
void cpu_deinit();
}

/* Play Game / Resume Game (also B on this page, autoboot, the menu combo on the Achievements page): the game's run
 * is PlayGame.cpp */
void Func_PlayGame()
{
	if (!requireLoadedIso())
		return;
	PlayGame_run();
	setPlayLabel(true);
	menu::Cursor::getInstance().clearCursorFocus();
}

void Func_SetPlayGame()
{
	setPlayLabel(false);
}

/* A game is loaded and has been played: the Play button says Resume (Func_PlayGame sets it
 * once the game stops for the menu, Func_SetPlayGame when another one is loaded). */
bool MainFrame_gameStarted()
{
	return hasLoadedISO && resumeLabel;
}

/* B on the main menu: back into the game, as the Resume button does. With no game started, B
 * does nothing, as before. */
static void Func_BackToGame()
{
	if (MainFrame_gameStarted())
		Func_PlayGame();
}
