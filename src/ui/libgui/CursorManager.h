/**
 * Wii64 - CursorManager.h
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

#ifndef CURSORMANAGER_H
#define CURSORMANAGER_H

#include "GuiTypes.h"
#include "PointerArt.h"
#include "FocusMarks.h"

namespace menu {

class Cursor
{
public:
	void updateCursor();
	void drawCursor(Graphics& gfx);
	void setCursorFocus(Component* component);
	void addComponent(Frame* frame, Component* component, float x1, float x2, float y1, float y2);
	void removeComponent(Frame* frame, Component* component);
	/* Sets the box of a component that is not a Button, the only kind that keeps one here. A
	 * Button's box is read from the Button itself at hit time, so it follows setBounds(). */
	void moveComponent(Frame* frame, Component* component, float x1, float x2, float y1, float y2);
	void setCurrentFrame(Frame* frame);
	Frame* getCurrentFrame();
	void clearInputData();
	void clearCursorFocus();
	void setFreezeAction(bool freezeAction);
	static Cursor& getInstance()
	{
		static Cursor obj;
		return obj;
	}

private:
	Cursor();
	~Cursor();

	class CursorEntry
	{
	public:
		Frame *frame;
		Component *comp;
		float xRange[2], yRange[2];
	};
	/* The box the pointer can hit: false when the component is hidden or, for a Button,
	 * inactive. A Button gives its current box; anything else gives the stored one. */
	bool pointerBox(const CursorEntry &entry, float box[4]);
	/* Pages with a focus per controller: every Wii Remote with a pointer has its own cursor, and
	 * the button it is over takes that remote's focus (Focus::pointAt). The shared pages use
	 * the single cursor below, as before. Where each points comes from Input's pointer table. */
	void updateMulti();
	/* The pointer hands (PointerArt.h): the Wii Menu's own when HBC saved its cursor.ash (PA_MENU_PATHS:
	 * sd:/wiimenu/pointer, then the old sd:/mii), else the built-in ones. The art is read on the first
	 * draw (the SD card is mounted by then). A hand is made the first time it is drawn, and kept: pose x
	 * seat color (0 = gray, 1..8) x with or without the seat number baked on its back (pa_hand: the
	 * Menu's own 1 and 2, else our glyphs). It is made again only when the label changes (a multitap
	 * plugged in). */
	void loadArt();
	Image* handImage(int color, int pose, const char* label);
	void drawPointer(Graphics& gfx, float x, float y, float rot, int pose, int color, const char* label);
	/* The last resort when there is no hand to draw (no art loaded, or no memory for its texture): an arrow of GX
	 * triangles in the seat color, with the seat label on a tag below it. Needs no texture. */
	void drawArrow(Graphics& gfx, float x, float y, float rot, int color, const char* label);
	Component *multiHover[4];

	/* One made hand: the picture, the texture it samples (MEM2, owned here) and the label on it */
	struct HandSlot
	{
		Image *img;
		u8 *tex;
		char label[4];
	};

	Frame *currentFrame;
	std::vector<CursorEntry> cursorList;
	PaArt art;
	PaFont font;
	bool artTried, artOk, fontOk;
	HandSlot hands[MARK_COLORS][PA_POSES][2];
	float cursorX, cursorY, cursorRot;
	Component *hoverOverComponent;
	bool aHeld, bHeld, frameSwitch, clearInput, freezeAction;
	int buttonsPressed, activeChan;	/* buttonsPressed: Input::PTR_A | PTR_B pressed on the cursor this frame */
	unsigned multiMask;		/* the remotes with a hand of their own (mark_pointers), 0 on a shared page */
};

} //namespace menu 

#endif
