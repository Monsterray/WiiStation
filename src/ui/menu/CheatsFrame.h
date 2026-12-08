/**
 * WiiStation - CheatsFrame.h
 * The Cheats page (Current ISO > Cheats; Docs/plans/CHEATS_PLAN.md 4) and its Value page, built from the menu
 * framework only: the list is a glue::ListView over engine::groupRows (groups as folders, each cheat On or Off,
 * the options of a cheat that is on as rows under it), the focused row's facts in the facts strip
 * (engine::factsLayout, glue::factsText), and a range cheat's value on a glue::PageView with a ROW_RANGE row.
**/

#ifndef CHEATSFRAME_H
#define CHEATSFRAME_H

#include "../libgui/Frame.h"
#include "MenuTypes.h"

class CheatsFrame : public menu::Frame
{
public:
	CheatsFrame();
	~CheatsFrame();
	void drawChildren(menu::Graphics& gfx);
	void turn(int dir);		/* the list's pages */
};

class CheatValueFrame : public menu::Frame
{
public:
	CheatValueFrame();
	~CheatValueFrame();
	int logoSpot() const;
	void drawChildren(menu::Graphics& gfx);
};

/* Current ISO > Cheats: reads the game's .cht file (the loading bar while it does) and opens the page, or says
 * where the file goes when there is none. */
void Func_Cheats();
/* menupage 69 (scripts and screenshots): the Cheats page, then the Value page of its first range cheat. The value
 * is not kept unless Done or B is pressed. */
void Func_CheatsFirstValue();

#endif
