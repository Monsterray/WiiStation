/**
 * WiiStation - SaveStatesFrame.h
 * The save-state slots of the loaded game as a standard titled List page (Docs/plans/MENU_PLAN.md
 * Part 3): ten rows, each with the slot's picture, its number and when it was saved, or "Empty".
 * The focused slot is in the facts strip under the list (its picture in the cover's place, when it was
 * saved, the game). Opened by Current ISO's Slot button;
 * A picks the slot that Load State and Save State use and goes back to Current ISO.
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
	void activateSubmenu(int submenu);	/* reads the slots again (setActiveFrame(FRAME_SAVESTATES, 0)) */
	void drawChildren(menu::Graphics& gfx);
};

/* CurrentRomFrame.cpp: the slot Load State and Save State use, and choosing it from the list. */
unsigned int currentStateSlot(void);
void pickStateSlot(unsigned int slot);

#endif
