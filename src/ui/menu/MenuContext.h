/**
 * WiiSX - MenuContext.h
 * Copyright (C) 2009, 2010 sepp256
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

#ifndef MENUCONTEXT_H
#define MENUCONTEXT_H

#include "../libgui/Gui.h"
#include "../libgui/Frame.h"
#include "../libgui/InputManager.h"
#include "MainFrame.h"
#include "ExplorerSources.h"
#include "FileBrowserFrame.h"
#include "CurrentRomFrame.h"
#include "SettingsFrame.h"
#include "ConfigureInputFrame.h"
#include "ConfigureButtonsFrame.h"
#include "CustomizeCoopFrame.h"
#include "OptionsFrame.h"
#include "UsbPadTestFrame.h"
#include "AchievementsFrame.h"
#include "PlayersFrame.h"
#include "AccountFrame.h"
#include "DiscChangeFrame.h"
#include "CheatsFrame.h"
#include "SaveStatesFrame.h"
#include "ShotGridFrame.h"
#include "PlaygroundFrame.h"	/* debug builds only */

#include "MenuTypes.h"

class MenuContext
{
public:
	explicit MenuContext(GXRModeObj *vmode);
	~MenuContext();
	bool isRunning();
	void Autoboot();
	void setActiveFrame(int frameIndex);
	void setActiveFrame(int frameIndex, int submenu);
	menu::Frame* getFrame(int frameIndex);
	/* The screen shown now (a FrameIndices value, 0 before the first), and its submenu: to come back to it. */
	int shownFrame() const { return activeIndex; }
	int shownSubmenu() const { return activeSubmenu; }
	enum FrameIndices
	{
		FRAME_MAIN=1,
		FRAME_FILEBROWSER,
		FRAME_CURRENTROM,
		FRAME_SETTINGS,
		FRAME_CONFIGUREINPUT,
		FRAME_CONFIGUREBUTTONS,
		FRAME_OPTIONS,
		FRAME_CUSTOMIZECOOP,
		FRAME_USBPADTEST,
		FRAME_ACHIEVEMENTS,
		FRAME_PLAYERS,
		FRAME_ACCOUNT,
		FRAME_DISCCHANGE,
		FRAME_CHEATS,
		FRAME_CHEATVALUE,
		FRAME_SAVESTATES,
		FRAME_STATESLOT,
		FRAME_SHOTGRID,
		FRAME_SHOTVIEW,
#ifdef PERF_PROF
		FRAME_PLAYGROUND,		/* the Playground's frames, one per view (PgView, pages/PlaygroundPages.h) */
		FRAME_PLAYGROUND_LAST = FRAME_PLAYGROUND + 3,
#endif
		FRAME_END,
		FRAME_LAST = FRAME_END - 1
	};

private:
	void draw();
	void enterFrame(int frameIndex, int submenu);
	menu::Frame *currentActiveFrame;
	MainFrame *mainFrame;
	FileBrowserFrame *fileBrowserFrame;
	CurrentRomFrame *currentRomFrame;
	SettingsFrame *settingsFrame;
	ConfigureInputFrame *configureInputFrame;
	ConfigureButtonsFrame *configureButtonsFrame;
	OptionsFrame *optionsFrame;
	CustomizeCoopFrame *customizeCoopFrame;
	UsbPadTestFrame *usbPadTestFrame;
	AchievementsFrame *achievementsFrame;
	PlayersFrame *playersFrame;
	AccountFrame *accountFrame;
	DiscChangeFrame *discChangeFrame;
	CheatsFrame *cheatsFrame;
	CheatValueFrame *cheatValueFrame;
	SaveStatesFrame *saveStatesFrame;
	StateSlotFrame *stateSlotFrame;
	ShotGridFrame *shotGridFrame;
	ShotViewFrame *shotViewFrame;
#ifdef PERF_PROF
	/* Built the first time a view is opened (playgroundView), then kept: all four cost 66 KiB of MEM1 heap */
	PlaygroundFrame *playgroundFrame[FRAME_PLAYGROUND_LAST - FRAME_PLAYGROUND + 1];
	PlaygroundFrame *playgroundView(int frameIndex);
#endif

	/* Where focus goes on a Back: the button a screen was left by, and the submenu (tab) it
	 * was left from. Set when the screen is left by a press; see enterFrame().
	 * ponytail: one slot per screen, so a screen left from two tabs remembers only the last one.
	 * A table per tab is the upgrade if both tabs must return where they were. */
	struct FocusMemory
	{
		menu::Component *button;
		int submenu;
	};
	FocusMemory focusMemory[FRAME_LAST + 1];
	int activeIndex, activeSubmenu;

};

extern bool Autoboot;
extern char AutobootROM[1024];
extern char AutobootPath[1024];

#endif
