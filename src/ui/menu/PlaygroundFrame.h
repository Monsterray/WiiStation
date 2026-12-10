/**
 * WiiStation - PlaygroundFrame.h
 * The Playground (debug builds only, PERF_PROF): every menu widget in every state, on nine pages
 * (pages/PlaygroundPages.h). Opened from Advanced > Input > Playground, or by "menupage 80" .. "menupage 88".
 * Each kind of view is a frame of its own, as Cheats and its Value page are: a PageView (the index, the two row
 * pages, Popups), an Editor (the two button pages), a ListView and a Board (Colors, Fonts). L / R step the
 * sub-pages; B goes to the index, and from the index back to Advanced > Input.
**/

#ifndef PLAYGROUNDFRAME_H
#define PLAYGROUNDFRAME_H

#ifdef PERF_PROF

#include "../libgui/Frame.h"
#include "MenuTypes.h"

/* view: a PgView (pages/PlaygroundPages.h). submenu: the sub-page (PgSub) it shows. */
class PlaygroundFrame : public menu::Frame
{
public:
	explicit PlaygroundFrame(int view);
	~PlaygroundFrame();
	void activateSubmenu(int submenu);
	void drawChildren(menu::Graphics &gfx);
	void turn(int dir);
	int logoSpot() const;
private:
	int view;
};

/* Opens sub-page sub (0 = the index) in its frame. */
void playground_open(int sub);
/* Advanced > Input > Playground */
void Func_Playground(void);

#endif

#endif
