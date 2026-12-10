/**
 * Wii64 - FocusManager.h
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

#ifndef FOCUSMANAGER_H
#define FOCUSMANAGER_H

#include "GuiTypes.h"

namespace menu {

class Focus
{
public:
	void updateFocus();
	void addComponent(Component* component);
	void removeComponent(Component* component);
	Frame* getCurrentFrame();
	void setCurrentFrame(Frame* frame);
	/* The remote that owns the hover (a source, SRC_WII + channel; -1 none aimed; Input::pointerOwner, the rule is
	 * mark_hover_owner): its pointer moves the focus (hover). updateFocus runs the key events (Input::event); the
	 * pointer events (every aimed remote's A and B) are the Cursor's. */
	void setPointer(int source);
	/* The owner's pointer is over button (NULL: over none). take (mark_hover_takes): the focus goes to that button. A
	 * hidden focus is shown then. False when it cannot (a page change is pending). */
	bool hover(Component* button, bool take);
	/* With a remote aimed: a key pressed since the pointer last took the focus, so its ring stays shown where the
	 * pointer is not. A page change clears it. Pages that draw their own focus (Players) read it too. */
	bool padFocusShown() const { return padShown; }
	/* The component that has the one focus (NULL none), lit or not */
	Component* focused() const { return primaryFocusOwner; }
	void clearPrimaryFocus();
	void setFreezeAction(bool freezeAction);
	/* A list calls this every frame it is on screen: Up and Down held then repeat (menu/MenuEngine.h
	 * has the timing). Cleared after each updateFocus. */
	void setListRepeat(bool on) { listRepeat = on; }
	/* Runs a press on target: the focused button, or the one under a remote's pointer; NULL means
	 * the frame itself. While it runs, actionIsBack() and actionTarget() say what was pressed.
	 * at: a pointer's press (or the owner's hover, buttons 0), where that remote points; NULL a key's. */
	Component* pressOn(Component* target, int direction, int buttons, int source = -1, const float *at = NULL);
	/* The controllers the menu reads, each a "source" (one device on one channel). They all drive one focus. */
	enum { SRC_GC = 0, SRC_WII = 4, SRC_WUPC = 8, SRC_HID = 12, SRC_DRC = 16, NUM_SRC = 17 };
	/* One source as the menu reads it now: its held keys (cur) with the left stick folded into the
	 * D-pad, where its D-pad (mask, left..up), A and B sit in them, and its page keys: the previous
	 * and next tab and the sort key (0 when the family has none). Every menu reader of the
	 * controllers goes through srcHeld, srcStick and forEachSource; nothing else lists the families. */
	struct SrcKeys
	{
		u32 cur, mask, left, right, down, up, a, b, prev, next, sort;
	};
	/* false: no such source in this build (the GameCube build has only the GameCube pads). A
	 * GameCube pad's keys include an input script's menukeys/menukeysp; a Wii Remote with an error
	 * and a USB pad while none is connected hold nothing. */
	static bool srcHeld(int source, SrcKeys &k);
	/* A source's left stick, or its right (C) stick: x right +, y up +, each -1..1 of full travel.
	 * false when the source has no such stick now (a Wii Remote without a Classic Controller has no
	 * right stick, with neither Nunchuk nor Classic no stick at all). */
	static bool srcStick(int source, bool right, float *x, float *y);
	/* How far (of full travel) the right stick goes before it steps the file list's letter strip */
	static float srcStripPush(int source);
	/* f(source, keys) for every source this build has */
	template <class F> static void forEachSource(F f)
	{
		SrcKeys k;
		for (int s = 0; s < NUM_SRC; s++)
			if (srcHeld(s, k)) f(s, k);
	}
	/* The page keys pressed this frame, read once in updateFocus from every controller (a press is a new hold):
	 * turnDir -1 previous / +1 next / 0 neither or both (Gui::draw hands it to the focused frame's turn), and the
	 * sort key. Both are 0 while actions are frozen. */
	int turnDir() const { return turnNow; }
	/* This frame's Turn came from the page keys only (SrcKeys::prev / next of any controller: L / R, ZL / ZR, a Wii
	 * Remote's - / +; not pressTurn): an explorer page with source tabs steps its lit tab with them
	 * (glue::ListView::turn); a row's Left / Right still turns its page (mark_turn, FocusMarks.h). */
	bool turnByPageKey() const { return turnKey; }
	bool sortPressed() const { return sortNow; }
	/* A direction press a page uses as Turn (the explorer rows' Left / Right, glue::ListView::rowNav): it counts as
	 * a press of the previous (dir < 0) or next page key in this frame's turnDir, with the same rules (both = neither,
	 * none while frozen). Called from a NavFunc during updateFocus. */
	void pressTurn(int dir) { padTurn = dir; }
	/* A press that did not come through updateFocus (a pointer click): the focus shows on the pages after it
	 * (mark_focus_shown) */
	void notePress(int source) { if (source >= 0 && source < NUM_SRC) pressedSinceOpen = true; }
	/* The menu opens anew (the game stopped): its focus is hidden until a controller presses. */
	void forgetPresses() { pressedSinceOpen = false; }
	/* A source's seat: the player 1..8 (0 = none) and its label ("1", "1A", "-"): the color and number of its pointer.
	 * (The corner tiles that showed each controller's focus are gone, 2026-12-09: a focused button shows its own
	 * highlight; Button::draw reads getFocus.) */
	static int seatOf(int source, char label[4]);
	bool actionIsBack() const;
	/* The press running is a pointer's (an aimed remote's A or B, or the owner's hover), not a key's; actionPoint:
	 * where that remote points (each remote's own: two remotes pressing on one frame are two presses) */
	bool actionIsPointer() const { return actionPtr; }
	int actionSource() const { return actionSrc; }	/* the controller of the press running (SRC_*), -1 none */
	void actionPoint(int *x, int *y) const { *x = (int)actionX; *y = (int)actionY; }
	Component* actionTarget() const;
	/* The button the next frame switch gives focus to. MenuContext sets it on a Back. */
	void setReturnFocus(Component* component);
	enum FocusDirection
	{
		DIRECTION_NONE=0,
		DIRECTION_LEFT,
		DIRECTION_RIGHT,
		DIRECTION_DOWN,
		DIRECTION_UP
	};
	enum FocusAction
	{
		ACTION_SELECT=1,
		ACTION_BACK=2
	};

	static Focus& getInstance()
	{
		static Focus obj;
		return obj;
	}

private:
	Focus();
	~Focus();
	int pointerSrc, actionSrc;
	bool shown;			/* the focus is lit (mark_focus_shown, mark_key_press); a pointer may hide its ring */
	bool padShown;
	bool hoverOn;			/* the owner's pointer is over the focused button */
	bool pressedSinceOpen;		/* a controller pressed since the menu opened */
	void showFocus();		/* lights or hides the focus: shown, and with a remote aimed only under its pointer or after a key */
	bool frameSwitch, freezeAction;
	bool actionPtr;			/* the press running is a pointer's, at (actionX, actionY) */
	float actionX, actionY;
	u32 pageHeld[NUM_SRC];			/* each source's page keys last frame (prev, next, sort) */
	int turnNow;
	bool turnKey;					/* turnNow came from the page keys only (not pressTurn) */
	int padTurn;					/* pressTurn's direction, until the page keys are read */
	bool sortNow;
	ComponentList focusList;
	Component *primaryFocusOwner, *secondaryFocusOwner;
	Frame *currentFrame;
	Component *returnFocus, *actionOwner;
	bool actionBack;
	bool listRepeat;
	int repDir;				/* the vertical direction held now (a Focus direction), 0 for none */
	u32 repStart, repNext;	/* time base ticks: when it went down, and when the next repeat is due */

};

} //namespace menu

#endif
