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
	/* The remote whose pointer is on screen (a source, SRC_WII + channel; -1 none): on a shared page the Cursor
	 * runs that remote's A and B, so updateFocus leaves those two to it. Every other controller still presses. */
	void setPointer(int source);
	int pointerSource() const { return pointerSrc; }
	/* On a shared page with a remote aimed: a pad pressed since the pointer last did, so the one focus stays shown beside the pointer.
	 * A page change clears it. Pages that draw their own focus (Players) read it too. */
	bool padFocusShown() const { return padShown; }
	void clearInputData();
	void clearPrimaryFocus();
	void setFreezeAction(bool freezeAction);
	/* A list calls this every frame it is on screen: Up and Down held then repeat (menu/MenuEngine.h
	 * has the timing). Cleared after each updateFocus. */
	void setListRepeat(bool on) { listRepeat = on; }
	/* Runs a press on target: the focused button, or the one under the Wii pointer; NULL means
	 * the frame itself. While it runs, actionIsBack() and actionTarget() say what was pressed. */
	Component* pressOn(Component* target, int direction, int buttons, int source = -1);
	/* Every controller has its own focus (a "source": one device on one channel), except while a
	 * list is on screen or on a frame with setSharedFocus: then there is one focus all drive. */
	enum { SRC_GC = 0, SRC_WII = 4, SRC_WUPC = 8, SRC_HID = 12, SRC_DRC = 16, NUM_SRC = 17 };
	/* One source as the menu reads it now: its held keys (cur) with the left stick folded into the
	 * D-pad, where its D-pad (mask, left..up), A and B sit in them, and its page keys: the previous
	 * and next tab and the sort key (0 when the family has none); trig: the shoulder triggers among prev and
	 * next (all of them but the Wii Remote's - and +). Every menu reader of the
	 * controllers goes through srcHeld, srcStick and forEachSource; nothing else lists the families. */
	struct SrcKeys
	{
		u32 cur, mask, left, right, down, up, a, b, prev, next, sort, trig;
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
	/* This frame's Turn came from the shoulder triggers only (SrcKeys::trig: not a Wii Remote's - / +, not
	 * pressTurn): an explorer page with source tabs steps its lit tab with them (glue::ListView::turn). */
	bool turnByTrigger() const { return turnTrig; }
	bool sortPressed() const { return sortNow; }
	/* A direction press a page uses as Turn (the explorer rows' Left / Right, glue::ListView::rowNav): it counts as
	 * a press of the previous (dir < 0) or next page key in this frame's turnDir, with the same rules (both = neither,
	 * none while frozen). Called from a NavFunc during updateFocus. */
	void pressTurn(int dir) { padTurn = dir; }
	bool sharedNow() const;
	/* A Wii Remote's pointer moved onto a button: that remote's focus goes there. False when it
	 * cannot (a page change is pending). */
	bool pointAt(int source, Component* button);
	/* A press that did not come through updateFocus (a pointer click) was this source's: its marker is
	 * the one a page change keeps. */
	void notePress(int source) { if (source >= 0 && source < NUM_SRC) lastSource = source; }
	/* The menu opens anew (the game stopped): the last press belonged to a seat that may be unplugged now. */
	void forgetPresses() { lastSource = -1; }
	/* The corner tiles of the buttons that have a focus (multi-focus mode only) */
	void drawMarks(Graphics& gfx);
	/* A source's seat: the player 1..8 (0 = none) and its label ("1", "1A", "-") */
	static int seatOf(int source, char label[4]);
	/* One seat tile, as the corner tiles are drawn, with its right edge at right and top at y */
	static int drawSeatTile(Graphics& gfx, int right, int y, int player, char* label);
	bool actionIsBack() const;
	/* The press running is the pointer's (a pointing remote's A or B), not a pad's */
	bool actionIsPointer() const { return actionSrc >= 0 && actionSrc == pointerSrc; }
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
	bool padShown;
	bool pressed, frameSwitch, clearInput, freezeAction;
	int buttonsPressed, previousButtonsPressed;
	u32 prevKeys[NUM_SRC];			/* each source's keys last frame */
	u32 pageHeld[NUM_SRC];			/* each source's page keys last frame (prev, next, sort; trigger prev, next) */
	int turnNow;
	bool turnTrig;					/* turnNow came from the triggers only */
	int padTurn;					/* pressTurn's direction, until the page keys are read */
	bool sortNow;
	Component* srcOwner[NUM_SRC];	/* each source's own focus */
	bool srcShown[NUM_SRC];			/* false: no marker until it presses or moves again */
	bool shared;					/* the mode of the last frame */
	Component* joinTarget;			/* where a controller's first press puts its focus */
	bool joinLit;
	int lastSource;					/* the source that pressed last (-1 none): after a page change, from its press or from
									 * code (a deferred switch, a script), its marker stays */
	void hideAll();
	void relight();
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
