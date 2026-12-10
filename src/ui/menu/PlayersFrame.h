/**
 * WiiStation - PlayersFrame.h
 * The Players menu: the Miis on this Wii seated on the PlayStation ports (Docs/reference/ACHIEVEMENTS.md, Players and Miis,
 * layout D: port cards first, a paged strip of Mii coins below).
**/

#ifndef PLAYERSFRAME_H
#define PLAYERSFRAME_H

#include "../libgui/Frame.h"
#include "MenuTypes.h"

class PlayersBoard;

class PlayersFrame : public menu::Frame
{
public:
	PlayersFrame();
	~PlayersFrame();
	void activateSubmenu(int submenu);
	void drawChildren(menu::Graphics& gfx);
	void turn(int dir);		/* the board's page of Miis */
	void input(const menu::Input &in);	/* the board: the pointer's hover, drag and waiting Back */

private:
	PlayersBoard *board;
};

#endif
