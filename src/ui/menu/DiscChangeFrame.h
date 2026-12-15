/**
 * WiiStation - DiscChangeFrame.h
 * The page a game's request for another disc opens (src/wii/disc_change.h, Docs/reference/DISC_CHANGE.md): the discs
 * of the game, one lit and focused, a status line with the countdown, and Keep. A standard titled page of
 * rows, like the Advanced pages, built when the page opens because its discs are only known then.
 *
 * Left and Right pick a disc, A swaps to it, B keeps the disc in the drive. With the DiscChange setting on
 * Auto the page counts down 10 seconds from the moment it opens, then swaps to the disc that is lit.
**/

#ifndef DISCCHANGEFRAME_H
#define DISCCHANGEFRAME_H

#include "../libgui/Frame.h"
#include "MenuTypes.h"
#include "../../wii/disc_change.h"

class DiscChangeFrame : public menu::Frame
{
public:
	DiscChangeFrame();
	~DiscChangeFrame();
	int logoSpot() const;
	void drawChildren(menu::Graphics& gfx);

	enum Answer { OPEN, SWAPPED, KEPT };

	/* Lays out the page for these discs and makes the disc after the current one the choice. Call before the frame
	 * is entered, so that it takes the focus on entering. */
	void open(const dc_list &discs);
	/* The page is on screen and the buttons are released: Auto's countdown starts now. */
	void arm();
	/* Between frames, after each Gui::draw: the lit disc follows the focus, Auto's countdown runs, the text updates. */
	void update();
	Answer answer() const;
};

/* Asks the player (or the Auto countdown) what to do with a disc change request, on a page of its own over
 * the menu. Returns when the request is answered, by a swap (already done) or by keeping the disc: true. False when it is left open (a
 * shutdown, or the chain step's deadline). Called by
 * PlayGame_run (PlayGame.cpp) with the game stopped and the menu active. */
bool discChangeFrame_Run(const dc_list &discs);

#endif
