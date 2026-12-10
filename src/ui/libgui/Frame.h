/**
 * WiiSX - Frame.h
 * Copyright (C) 2009, 2010 sepp256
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

#ifndef FRAME_H
#define FRAME_H

#include "GuiTypes.h"
#include "Component.h"

typedef void (*FrameFunc)( void );

namespace menu {

class Frame : public Component
{
public:
	Frame();
	~Frame();
	void showFrame();
	virtual void hideFrame();	/* a frame that holds textures while shown frees them here (Current ISO's picture) */
	void setEnabled(bool enable);
	virtual void drawChildren(Graphics& gfx);
	void remove(Component* component);
	bool has(Component* component);
	void removeAll();
	void add(Component* comp);
	void updateTime(float deltaTime);
	void setDefaultFocus(Component* comp);
	Component* getDefaultFocus();
	void setBackFunc(FrameFunc backFn);
	void setSelectFunc(FrameFunc selectFn);
	Component* updateFocus(int direction, int buttonsPressed);
	virtual void activateSubmenu(int submenu) {};
	virtual void updateFrame(float deltaTime) {};
	/* Turn (Docs/plans/MENU_PLAN.md 1.7): the arrows move the focus, Turn changes what the screen shows (a tab,
	 * a list page, a slot), without moving the focus. Gui::draw calls it on the focused frame once a frame, with
	 * dir -1 (previous: L, Wii Remote -) or +1 (next: R, +). Pages never read the pads for it. A frame with
	 * nothing to turn does not override it (a MessageBox or LoadingBar neither: Turn does nothing under them). */
	virtual void turn(int dir) {};
	/* The page's input step (input rework step 4): Gui::draw calls it on every frame once a frame, after the focus and
	 * the cursor ran this frame's events and before anything is drawn. A page that handles the pointer or the
	 * controllers itself (a board's hover and drag, the explorer's letter strip) does it here, from in (its events
	 * and its pointer table), never in its draw. A frame that is not shown does nothing. */
	virtual void input(const Input &in) {};
	/* Where the logo goes on this frame: a menu::engine::LogoSpot value (0 none, 1 top right, 2 bottom
	 * right), the logo field of its page table. A frame with no engine page, or a page that gives the
	 * logo no room, keeps 0. (An int: MenuEngine.h must not be pulled in by every frame.) */
	virtual int logoSpot() const { return 0; }

private:
	Component* defaultFocus;
	FrameFunc backFunc, selectFunc;

};

} //namespace menu 

#endif
