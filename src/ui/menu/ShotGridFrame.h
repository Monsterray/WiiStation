/**
 * WiiStation - ShotGridFrame.h
 * The screenshot grid (Docs/plans/MENU_PLAN.md 3.4 page 4), opened by Current ISO's Screenshots button: the loaded
 * game's screenshots as 4 x 3 tiles of 128 x 96, newest first, after a first tile that takes one (Take Screenshot).
 * The focused tile's details are in the facts strip. No title and no logo; B goes back to Current ISO.
 * Turn moves a page of 12; Up on the first row and Down on the last scroll a row.
**/

#ifndef SHOTGRIDFRAME_H
#define SHOTGRIDFRAME_H

#include "../libgui/Frame.h"
#include "MenuTypes.h"

class ShotGridFrame : public menu::Frame
{
public:
	ShotGridFrame();
	~ShotGridFrame();
	void activateSubmenu(int submenu);	/* lists the game's screenshots again, from the first page */
	void drawChildren(menu::Graphics &gfx);
	void hideFrame();					/* frees the tiles' textures */
	void turn(int dir);					/* a page of 12 */
};

#endif
