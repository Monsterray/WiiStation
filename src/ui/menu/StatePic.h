/**
 * WiiStation - StatePic.h
 * One save-state slot as the menu shows it: whether it holds a state, when it was saved, and its picture
 * (MENU_PLAN 3.4, the shared StatePic piece). Every state file holds a 128 x 96 RGB picture after its header
 * (src/core/misc.c statePicWrite); it is read here and made a GX_TF_RGB5A3 texture in GX's 4 x 4 tile order.
 * The Save States list, its slot view and Current ISO's picture all use it, and the screenshot grid's tiles
 * (shotPicLoad, the same 128 x 96 RGB from a screenshot's sidecar).
 *
 * Memory: a texture is 128 * 96 * 2 = 24,576 bytes of MEM2 while it is loaded; the file is read through one
 * 36,864-byte MEM2 buffer, freed at once. Nothing is kept in MEM1.
**/

#ifndef STATEPIC_H
#define STATEPIC_H

#include <gccore.h>
#include "../libgui/GuiTypes.h"

enum { STATE_PIC_W = 128, STATE_PIC_H = 96 };

struct StateSlot
{
	bool exists;		/* a state this build can read */
	bool other;			/* a file is there, from another build (Load State asks first) */
	bool read;			/* its picture was looked for */
	u16 *tex;			/* the picture, RGB5A3 (MEM2), or NULL: none, or not read yet */
	GXTexObj obj;
	char text[12];		/* "Slot 3" */
	char note[28];		/* "today 14:05", "Empty", "other build": a list row's note, the facts' Saved */
};

/* What slot holds (the header and the file's time only; the picture is freed): now is time(NULL) */
void statePicInfo(StateSlot &s, int slot, long long now);
/* Its picture: a texture when the file has one (a state from before 2026-12-07 has zeros there, and gets none) */
void statePicLoad(StateSlot &s, int slot);
void statePicFree(StateSlot &s);
/* A screenshot's tile for the grid (MENU_PLAN 3.4): the 128 x 96 thumbnail of the PNG at path (its sidecar,
 * screenshot.h; made once from the PNG when it has none) as s's texture, drawn with statePicDraw and freed with
 * statePicFree; s's other fields are the caller's. 1 from the sidecar, 2 made from the PNG, 0 no picture. */
int shotPicLoad(StateSlot &s, const char *path);
/* The picture in a 1 px grey frame at x, y, w x h; a dark box when there is none */
void statePicDraw(menu::Graphics &gfx, StateSlot &s, int x, int y, int w, int h);

#endif
