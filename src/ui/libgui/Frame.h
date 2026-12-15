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
struct MarkHand;	/* FocusMarks.h: what a pointer hand holds */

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
	/* Turn (Docs/reference/MENU_SYSTEM.md 1.7): the arrows move the focus, Turn changes what the screen shows (a tab,
	 * a list page, a slot), without moving the focus. Gui::draw calls it on the focused frame once a frame, with
	 * dir -1 (previous: L, Wii Remote -) or +1 (next: R, +). Pages never read the pads for it. A frame with
	 * nothing to turn does not override it (a MessageBox or LoadingBar neither: Turn does nothing under them). */
	virtual void turn(int dir) {};
	/* The page's input step (input rework step 4): Gui::draw calls it on every frame once a frame, after the focus and
	 * the cursor ran this frame's events and before anything is drawn. A page that handles the pointer or the
	 * controllers itself (a board's hover and drag, the explorer's letter strip) does it here, from in (its events
	 * and its pointer table), never in its draw. A frame that is not shown does nothing. */
	virtual void input(const Input &in) {};
	/* The framework drag (input rework steps 5-6, Input::stepDrags), on the focused frame; what each hand holds is
	 * Input's hands (FocusMarks.h MarkHand, keyed by seat), never a copy in the page. dragAt: remote chan's buttons
	 * (Input::PTR_A | Input::PTR_B for A+B, Input::PTR_A for A alone) went down together with its pointer at (x, y):
	 * true when they pick something up there, and take says what (kind MARK_HAND_MII or MARK_HAND_ITEM, item: a number
	 * of the page's own; dx, dy: where on it the pointer took it, optional); chan, hold, x and y are already set. The
	 * page reads Input::hand / handOf in its input step and its draw to show the item at that hand. dragEnd: the drag is
	 * over: let go at (h.x, h.y), or lost (the remote left the screen, or the page changed): put it back. */
	virtual bool dragAt(int chan, unsigned buttons, float x, float y, MarkHand &take) { return false; }
	virtual void dragEnd(const MarkHand &h, bool lost) {}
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
