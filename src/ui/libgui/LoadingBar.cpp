/**
 * Wii64 - LoadingBar.cpp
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

#include "LoadingBar.h"
#include "GraphicsGX.h"
#include "GuiResources.h"
#include "resources.h"
#include "CursorManager.h"
#include "FocusManager.h"
#include "IPLFont.h"
#include <assert.h>
#include <stdio.h>
#include "../../wii/perf_prof.h"
#include <debug.h>

namespace menu {

#define LOADINGBAR_TEXT_WIDTH 100
char loadingBarText[LOADINGBAR_TEXT_WIDTH];

/* Back, pressed while the bar is up (the focus frame is the bar itself, so the press reaches Frame::updateFocus). */
static bool cancelled;
static void Func_LoadingBarCancel() { cancelled = true; }

LoadingBar::LoadingBar()
		: buttonImage(0),
		  loadingBarActive(false),
		  currentCursorFrame(0),
		  currentFocusFrame(0),
		  returnFocus(0),
		  percentComplete(0.0f)
{
	buttonImage = Resources::getInstance().getImage(Resources::IMAGE_DEFAULT_BUTTON);

	showFrame();
	setBackFunc(Func_LoadingBarCancel);
	setEnabled(true);

	boxColor = MC_BOX;
	backColor = MC_BOX_TRACK;
	barColor = MC_BOX_BAR;
	textColor = MC_WHITE;

}

LoadingBar::~LoadingBar()
{
}

/* The box takes the focus once, for all of its frames: every Focus::setCurrentFrame clears the input edges
 * (the buttons held now count as already pressed), so a focus switch per frame could never see Back go down. */
void LoadingBar::open()
{
	loadingBarActive = true;
	cancelled = false;
	currentCursorFrame = Cursor::getInstance().getCurrentFrame();
	Cursor::getInstance().setCurrentFrame(NULL);
	currentFocusFrame = Focus::getInstance().getCurrentFrame();
	returnFocus = Focus::getInstance().focused();
	Focus::getInstance().setCurrentFrame(this);
}

/* Only between open() and close(): without open() the box is never drawn (Gui::draw asks getActive()) and
 * the menu underneath keeps the input -- a save state that called showBar alone showed no bar at all. */
bool LoadingBar::showBar(float percent, const char* string)
{
	assert(loadingBarActive);
	percentComplete = percent;
	strncpy(loadingBarText, string, LOADINGBAR_TEXT_WIDTH);
	loadingBarText[LOADINGBAR_TEXT_WIDTH - 1] = '\0';

	menu::Gui::getInstance().draw();
	return cancelled;
}

void LoadingBar::close()
{
	loadingBarActive = false;
	if (currentCursorFrame) Cursor::getInstance().setCurrentFrame(currentCursorFrame);
	currentCursorFrame = NULL;
	if (currentFocusFrame)
	{
		Focus::getInstance().setCurrentFrame(currentFocusFrame);
		/* The one focus goes back to the button it was on, not the page's first (Focus checks it is still there) */
		Focus::getInstance().setReturnFocus(returnFocus);
	}
	currentFocusFrame = NULL;
	returnFocus = NULL;
}

bool LoadingBar::getActive()
{
	return loadingBarActive;
}

void LoadingBar::drawLoadingBar(Graphics& gfx)
{
	PERF_INC(loadbar_draws);
	gfx.setColor(boxColor);

	gfx.enableBlending(true);
	gfx.setTEV(GX_MODULATE);

	gfx.setDepth(-10.0f);
	gfx.newModelView();
	gfx.loadModelView();
	gfx.loadOrthographic();

	//draw box
	float x = 120; float y = 160; float width = 400; float height = 150;
	buttonImage->activateImage(GX_TEXMAP0);
	gfx.drawImage(0, x, y, width/2, height/2, 0.0, width/16.0, 0.0, height/16.0);
	gfx.drawImage(0, x+width/2, y, width/2, height/2, width/16.0, 0.0, 0.0, height/16.0);
	gfx.drawImage(0, x, y+height/2, width/2, height/2, 0.0, width/16.0, height/16.0, 0.0);
	gfx.drawImage(0, x+width/2, y+height/2, width/2, height/2, width/16.0, 0.0, height/16.0, 0.0);

	//draw bar background
	gfx.setColor(backColor);
	x = 140; y = 245; width = 360; height = 30;
	buttonImage->activateImage(GX_TEXMAP0);
	gfx.drawImage(0, x, y, width/2, height/2, 0.0, width/16.0, 0.0, height/16.0);
	gfx.drawImage(0, x+width/2, y, width/2, height/2, width/16.0, 0.0, 0.0, height/16.0);
	gfx.drawImage(0, x, y+height/2, width/2, height/2, 0.0, width/16.0, height/16.0, 0.0);
	gfx.drawImage(0, x+width/2, y+height/2, width/2, height/2, width/16.0, 0.0, height/16.0, 0.0);

	//draw bar
	gfx.setColor(barColor);
	x = 140; y = 245; width = 360*percentComplete; height = 30;
	buttonImage->activateImage(GX_TEXMAP0);
	gfx.drawImage(0, x, y, width/2, height/2, 0.0, width/16.0, 0.0, height/16.0);
	gfx.drawImage(0, x+width/2, y, width/2, height/2, width/16.0, 0.0, 0.0, height/16.0);
	gfx.drawImage(0, x, y+height/2, width/2, height/2, 0.0, width/16.0, height/16.0, 0.0);
	gfx.drawImage(0, x+width/2, y+height/2, width/2, height/2, width/16.0, 0.0, height/16.0, 0.0);

	//draw text 'box'
	x = 120; y = 200; width = 400; height = 40;
	IplFont::getInstance().drawInit(textColor);
	IplFont::getInstance().drawString((int) (x+width/2), (int) (y+height/2), loadingBarText, 0.9, true);
}

extern "C" {
	void LoadingBar_open(void);
	int LoadingBar_showBar(float percent, const char* string);
	void LoadingBar_close(void);
}

/* open, then showBar once a frame (1 when the player pressed Back in the box), then close */
void LoadingBar_open(void) { LoadingBar::getInstance().open(); }
int LoadingBar_showBar(float percent, const char* string)
{
	return LoadingBar::getInstance().showBar(percent, string);
}
void LoadingBar_close(void) { LoadingBar::getInstance().close(); }

} //namespace menu 
