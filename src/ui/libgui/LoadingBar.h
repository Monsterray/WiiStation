/**
 * Wii64 - LoadingBar.h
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

#ifndef LOADINGBAR_H
#define LOADINGBAR_H

#include "Frame.h"
#include "Button.h"
#include "Image.h"
#include "Gui.h"
#include "GuiTypes.h"

namespace menu {

class LoadingBar : public Frame
{
public:
	void open();   /* takes the focus and the cursor; showBar frames follow, then close() gives them back */
	bool showBar(float percent, const char* text);   /* draws one frame; true when Back was pressed in the box since open() */
	void close();
	bool getActive();
	void drawLoadingBar(Graphics& gfx);

	static LoadingBar& getInstance()
	{
		static LoadingBar obj;
		return obj;
	}

private:
	LoadingBar();
	~LoadingBar();
	Image *buttonImage;
	bool loadingBarActive;
	Frame *currentCursorFrame;
	Frame *currentFocusFrame;
	Component *returnFocus;		/* the focus when the box opened: it goes back there on close() */
	float percentComplete;
	GXColor boxColor, backColor, barColor, textColor;

};

} //namespace menu 

#endif
