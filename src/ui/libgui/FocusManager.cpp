/**
 * Wii64 - FocusManager.cpp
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

#include "FocusManager.h"
#include "InputManager.h"
#include "Frame.h"
#include "IPLFont.h"
#include "Button.h"
#include "GraphicsGX.h"
#include "FocusMarks.h"
extern "C" void SysPrintf(const char *fmt, ...);

#include "ListRepeat.h"
/* Time base ticks per millisecond (not lwp_watchdog.h: its inline gettime clashes with ogc_compat.c) */
#ifdef HW_RVL
#define TB_TIMER_CLOCK 60750
#else
#define TB_TIMER_CLOCK 40500
#endif

namespace menu {

Focus::Focus()
		: pointerSrc(-1),
		  actionSrc(-1),
		  shown(false),
		  padShown(false),
		  hoverOn(false),
		  pressedSinceOpen(false),
		  frameSwitch(true),
		  freezeAction(false),
		  actionPtr(false),
		  actionX(0),
		  actionY(0),
		  focusList(0),
		  primaryFocusOwner(0),
		  secondaryFocusOwner(0),
		  returnFocus(0),
		  actionOwner(0),
		  actionBack(false),
		  listRepeat(false),
		  repDir(0),
		  repStart(0),
		  repNext(0)
{
	turnNow = 0;
	turnKey = false;
	padTurn = 0;
	sortNow = false;
}

Focus::~Focus()
{
}

/* The ring is drawn when the focus is shown and, with a remote aimed, only on the button under its pointer or after
 * a key moved it (Button::draw reads getFocus) */
void Focus::showFocus()
{
	if (primaryFocusOwner)
		primaryFocusOwner->setFocus(shown && (pointerSrc < 0 || padShown || hoverOn));
}

bool Focus::hover(Component* button, bool take)
{
	if (frameSwitch)
	{
		hoverOn = false;
		return false;
	}
	if (button && take)
	{
		if (button != primaryFocusOwner && primaryFocusOwner) primaryFocusOwner->setFocus(false);
		primaryFocusOwner = button;
		shown = true;
		padShown = false;	/* the pointer has it now: the ring goes where the pointer is */
	}
	hoverOn = button && button == primaryFocusOwner;
	showFocus();
	return true;
}

void Focus::updateFocus()
{
	if (frameSwitch)
	{
		padShown = false;
		hoverOn = false;
		if(primaryFocusOwner) primaryFocusOwner->setFocus(false);
		Component* target = NULL;
		bool returned = false;
		if (currentFrame)
		{
			/* A Back returns to the button the screen was left by, if it is still shown and can
			 * take focus. Otherwise the frame's default, as on any other switch. */
			returned = returnFocus && currentFrame->has(returnFocus) &&
				(returnFocus->getType() != Component::TYPE_BUTTON ||
				 static_cast<Button*>(returnFocus)->canTakeFocus());
			target = returned ? returnFocus : currentFrame->getDefaultFocus();
		}
		primaryFocusOwner = target;
		/* Lit on the new page when a press brought it up (or any press since the menu opened: a deferred switch
		 * from code, a script) or a Back returns it; else hidden until a press */
		shown = mark_focus_shown(pressedSinceOpen, returned, target != NULL);
		returnFocus = NULL;
		frameSwitch = false;
#ifdef PERF_PROF
		SysPrintf("FC pressed=%d shown=%d\n", pressedSinceOpen ? 1 : 0, shown ? 1 : 0);   /* the focus after a page change, for the focus probes */
#endif
		showFocus();
	}

	/* The key presses of this frame (Input's events; an aimed remote's A and B are the Cursor's). A page change since
	 * they were made (a pointer press in the Cursor), or by one of them: the rest were not meant for the new page. */
	Input &in = Input::getInstance();
	const int repHeld = in.heldVertical();
	bool changed = in.takeKeyClear();
	int pageKeys = 0;	/* the page keys pressed this frame (Input::EV_PREV / EV_NEXT / EV_SORT), for Turn and sort below */
	for (int e = 0; e < in.eventCount(); e++)
	{
		const Input::Event &ev = in.event(e);
		if (ev.pointer || ev.kind != Input::EV_PRESS)
			continue;
		if (changed || freezeAction) continue;	/* the page changed: a press in the same frame was not meant for the new page, dropped */

		pageKeys |= ev.keys & (Input::EV_PREV | Input::EV_NEXT | Input::EV_SORT);
		const int s = ev.source;
		const int focusDirection = ev.dir;
		int buttonsDown = 0;
		if (ev.keys & Input::EV_SELECT) buttonsDown |= ACTION_SELECT;
		if (ev.keys & Input::EV_BACK) buttonsDown |= ACTION_BACK;
#ifdef PERF_PROF
		if (focusDirection != DIRECTION_NONE || (buttonsDown & ACTION_SELECT))
			SysPrintf("KD src=%d dir=%d sel=%d shown=%d on=\"%s\"\n", s, focusDirection, (buttonsDown & ACTION_SELECT) ? 1 : 0, shown ? 1 : 0,
				primaryFocusOwner && primaryFocusOwner->getType() == Component::TYPE_BUTTON ? static_cast<Button*>(primaryFocusOwner)->getText() : "-");
#endif
		const int act = mark_key_press(shown, 1, (buttonsDown & ACTION_BACK) != 0);	/* a key event: some key went down */
		if (act != MARK_KEY_NONE)
			pressedSinceOpen = true;
		if (act == MARK_KEY_SHOW)
		{
			shown = true;		/* the first press only shows the focus */
			padShown = true;
			showFocus();
		}
		else if (act == MARK_KEY_BACK)
			pressOn(primaryFocusOwner, DIRECTION_NONE, ACTION_BACK, s);	/* unlit: a Button runs its Back and stays unlit; none: the frame's */
		else if (act == MARK_KEY_PRESS && (focusDirection != DIRECTION_NONE || buttonsDown))
		{
			/* With a remote aimed the ring may be hidden (showFocus); a key shows it again, and it stays shown until the
			 * pointer takes the focus (hover) */
			padShown = true;
			if (primaryFocusOwner) primaryFocusOwner->setFocus(true);
			primaryFocusOwner = pressOn(primaryFocusOwner, focusDirection, buttonsDown, s);
		}
		if (frameSwitch)
			changed = true;
	}

	/* The page keys (Turn and sort), once a frame for every page, from the key events above (dropped with them while
	 * frozen or after a page change), so a press is seen once whichever page reads it (MENU_PLAN 1.7). Gui::draw hands
	 * Turn to the focused frame. */
	{
		const int rowDir = freezeAction ? 0 : padTurn;	/* an explorer row's Left / Right (pressTurn) */
		padTurn = 0;
		int byKey;
		turnNow = mark_turn(pageKeys & Input::EV_PREV, pageKeys & Input::EV_NEXT, rowDir, &byKey);
		turnKey = byKey != 0;
		sortNow = (pageKeys & Input::EV_SORT) != 0;
	}

	/* Hold-to-repeat for Up and Down, only while a list is on screen. The press itself was handled
	 * above; this adds the repeats (timing: engine::repeatInterval in ListRepeat.h). */
	u32 now;			/* the time base's low 32 bits (wraps in 70 s: only differences are used) */
	asm volatile("mftb %0" : "=r"(now));
	if (!listRepeat || freezeAction || !repHeld || !shown)
		repDir = 0;
	else if (repHeld != repDir)
	{
		repDir = repHeld;
		repStart = now;
		repNext = now + engine::REPEAT_DELAY_MS * TB_TIMER_CLOCK;
	}
	else if ((s32)(now - repNext) >= 0)
	{
		const int held = (int)((now - repStart) / TB_TIMER_CLOCK);
		repNext = now + engine::repeatInterval(held) * TB_TIMER_CLOCK;
		primaryFocusOwner = pressOn(primaryFocusOwner, repDir, 0);
	}
	listRepeat = false;
#ifdef PERF_PROF   /* the focus, with a remote aimed, as the frame is drawn: each change (scripts/menu_back_real.py --pb shared_pad_focus) */
	static int lastShown = -1;
	const int shownNow = pointerSrc >= 0 && primaryFocusOwner ? (primaryFocusOwner->getFocus() ? 1 : 0) : -1;
	if (shownNow != lastShown && shownNow >= 0) SysPrintf("FS shown=%d\n", shownNow);
	lastShown = shownNow;
#endif
}

/* Runs a press on target. NULL means the frame itself (its Back func). */
Component* Focus::pressOn(Component* target, int direction, int buttons, int source, const float *at)
{
	if (!target && !currentFrame)
		return NULL;
	bool prevBack = actionBack;
	Component* prevOwner = actionOwner;
	const int prevSrc = actionSrc;
	const bool prevPtr = actionPtr;
	const float prevX = actionX, prevY = actionY;
	actionSrc = source;
	actionPtr = at != NULL;
	if (at)
	{
		actionX = at[0];
		actionY = at[1];
	}
	if (buttons && at) padShown = false;   /* a pointer's own press: the ring goes where the pointer is */
#ifdef PERF_PROF   /* every B a controller delivers, once, from the pointer or a pad (the page it changes is the EF line, MenuContext.cpp): scripts/menu_back_real.py */
	if ((buttons & ACTION_BACK) && source >= 0)
		SysPrintf("BD src=%d shown=%d shared=1 ptr=%d\n", source, shown ? 1 : 0, at ? 1 : 0);
#endif
	actionBack = (buttons & ACTION_BACK) != 0;
	actionOwner = target;
	Component* result = target ? target->updateFocus(direction, buttons)
		: currentFrame->updateFocus(direction, buttons);
	actionBack = prevBack;
	actionOwner = prevOwner;
	actionSrc = prevSrc;
	actionPtr = prevPtr;
	actionX = prevX;
	actionY = prevY;
	return result;
}

bool Focus::actionIsBack() const
{
	return actionBack;
}

Component* Focus::actionTarget() const
{
	return actionOwner;
}

void Focus::setReturnFocus(Component* component)
{
	returnFocus = component;
}

void Focus::addComponent(Component* component)
{
	focusList.push_back(component);
}

void Focus::removeComponent(Component* component)
{
	ComponentList::iterator iter = std::find(focusList.begin(), focusList.end(),component);
	if(iter != focusList.end())
	{
		focusList.erase(iter);
	}
}

Frame* Focus::getCurrentFrame()
{
	return currentFrame;
}

void Focus::setCurrentFrame(Frame* frame)
{
	currentFrame = frame;
	frameSwitch = true;
	Input::getInstance().clearInputData();
}

void Focus::setPointer(int source)
{
	pointerSrc = source;
	showFocus();
}

void Focus::clearPrimaryFocus()
{
	if(primaryFocusOwner) primaryFocusOwner->setFocus(false);
	primaryFocusOwner = NULL;
	frameSwitch = true;
}

void Focus::setFreezeAction(bool freeze)
{
	freezeAction = freeze;
}

} //namespace menu
