/**
 * WiiStation - ShotGridFrame.h
 * The screenshot grid (Docs/history/MENU_PLAN.md 3.4 page 4), opened by Current ISO's Screenshots button: the loaded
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
	/* lists the game's screenshots again, from the first page; SUBMENU_BACK (back from the Screenshot view): the
	 * window that shows the screenshot viewed last, focus on its tile */
	enum { SUBMENU_BACK = 1 };
	void activateSubmenu(int submenu);
	void drawChildren(menu::Graphics &gfx);
	void hideFrame();					/* frees the tiles' textures */
	void turn(int dir);					/* a page of 12 */
};

/* The Screenshot view (MENU_PLAN 3.4 page 5), A on a screenshot's tile: the picture large (one button), Delete beside
 * its bottom edge, the details in the facts strip. A on the picture: fullscreen (640 x 480, nothing else drawn), left
 * by B only. Turn: the previous / next screenshot (wraps), in both. B goes back to the grid, focus on the tile of the
 * screenshot shown. Delete asks first, then shows the next one (the grid when none is left). */
class ShotViewFrame : public menu::Frame
{
public:
	ShotViewFrame();
	~ShotViewFrame();
	void drawChildren(menu::Graphics &gfx);
	void hideFrame();					/* frees the picture's texture */
	void turn(int dir);
};

#endif
