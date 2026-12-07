/* Loading a game picked in the explorer (moved out of FileBrowserFrame.cpp): loadISO, then the per-game
 * fixes the emulator needs before the game runs. The explorer keeps the messages, the Recent record and the
 * frame changes. */
#ifndef GAME_LOAD_H
#define GAME_LOAD_H

extern "C" {
#include "fileBrowser/fileBrowser.h"
}

/* loadISO(file) (GamecubeMain.cpp); when it worked (0), the textured quads as 2 triangles and the R3000
 * auto-fix for the loaded game (Config.pR3000Fix, by CdromId). Returns loadISO's result. */
int gameLoad(fileBrowser_file *file);

#endif
