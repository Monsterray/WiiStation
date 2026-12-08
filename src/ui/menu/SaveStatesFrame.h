/**
 * WiiStation - SaveStatesFrame.h
 * The save-state slots of the loaded game as a standard titled List page (Docs/plans/MENU_PLAN.md
 * Part 3): ten rows, each with the slot's picture, its number and when it was saved, or "Empty".
 * The focused slot is in the facts strip under the list (its picture in the cover's place, when it was
 * saved, the game). Opened by Current ISO's All Slots button.
 * A on an empty slot saves the game into it (the slot is picked, as Save State). A on a filled slot opens
 * StateSlotFrame (Q82): the picture large, the slot's facts and its actions (Load State, Save State here,
 * Delete).
**/

#ifndef SAVESTATESFRAME_H
#define SAVESTATESFRAME_H

#include "../libgui/Frame.h"
#include "MenuTypes.h"

class SaveStatesFrame : public menu::Frame
{
public:
	SaveStatesFrame();
	~SaveStatesFrame();
	/* 0: reads the slots again, focus on the slot in use (setActiveFrame(FRAME_SAVESTATES, 0));
	 * SUBMENU_BACK: back from the slot view, what was read is kept and focus goes to that slot */
	enum { SUBMENU_BACK = 1 };
	void activateSubmenu(int submenu);
	void drawChildren(menu::Graphics& gfx);
	void turn(int dir);		/* the list's pages */
};

/* One slot, big (the Game Loaded box's look on the menu standard, engine::shotLayout): the page title is the slot,
 * the panel holds the picture at 2.5x and the facts, and a Buttons row holds Load State, Save State here and Delete
 * for a filled slot, Save State here for an empty one (B leaves). Delete asks first, then shows the slot empty.
 * Turn steps the slot (9 and 0 wrap). */
class StateSlotFrame : public menu::Frame
{
public:
	StateSlotFrame();
	~StateSlotFrame();
	int logoSpot() const;
	void drawChildren(menu::Graphics& gfx);
	void turn(int dir);
};

/* CurrentRomFrame.cpp: the slot Load State and Save State use, and choosing it from the list. */
unsigned int currentStateSlot(void);
void pickStateSlot(unsigned int slot);
/* After a switch to Current ISO: its focus on the picture (the slot view's Load State and Save State here) */
void stateFocusPicture();
/* The slot view, opened from Current ISO's picture (a filled or an empty slot): its B, Load State and Save State
 * here go back to Current ISO */
void stateSlotOpen(unsigned int slot);

#endif
