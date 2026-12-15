/**
 * WiiStation - PlayGame.h
 *
 * Play Game's run: the loaded game from the menu to the game and back (MENU_FORMS_PLAN.md step 6). Func_PlayGame
 * (MainFrame.cpp) checks that a game is loaded, calls PlayGame_run, then sets the Play button to Resume.
 **/

#ifndef PLAYGAME_H
#define PLAYGAME_H

/* Runs the loaded game until it stops for the menu: waits for A to be let go, stops the menu's background work (the
 * network and removal threads, the cover worker), waits for the achievement set (8 s at most), then runs the game,
 * answers its disc requests (DiscChangeFrame) and runs it again until it stops for another reason. Then the auto save
 * note and the background work again. The caller has checked that a game is loaded. */
void PlayGame_run();

#endif
