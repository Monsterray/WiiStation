/**
 * Wii64 - CurrentRomFrame.h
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

#ifndef CURRENTROMFRAME_H
#define CURRENTROMFRAME_H

#include "../libgui/Frame.h"
#include "MenuTypes.h"

namespace menu { class TextBox; namespace glue { class ActionMenu; } }

class CurrentRomFrame : public menu::Frame
{
public:
	CurrentRomFrame();
	~CurrentRomFrame();
	int logoSpot() const;
	void drawChildren(menu::Graphics& gfx);
	void turn(int dir);		/* the save slot (MENU_SYSTEM 1.7) */
	void hideFrame();		/* frees the slot's picture */

private:
	menu::glue::ActionMenu *actions;
	menu::TextBox *caption;	/* "< Slot 3 - today 14:44 >" under the picture */
};

#endif
