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
	void input(const menu::Input &in);	/* the board: the pointer's hover */
	bool dragAt(int chan, unsigned buttons, float x, float y, MarkHand &take);	/* A+B on a Mii picks it up (the framework drag) */
	void dragEnd(const MarkHand &h, bool lost);	/* dropped on a seat, Edit, a Co-Op card or the strip */

private:
	PlayersBoard *board;
};

#endif
