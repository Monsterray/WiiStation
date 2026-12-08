/**
 * WiiStation - StatePic.h
 * One save-state slot as the menu shows it: whether it holds a state, when it was saved, and its picture
 * (MENU_PLAN 3.4, the shared StatePic piece). Every state file holds a 128 x 96 RGB picture after its header
 * (src/core/misc.c statePicWrite); it is read here and made a GX_TF_RGB5A3 texture in GX's 4 x 4 tile order.
 * The Save States list, its slot view and Current ISO's picture all use it.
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
/* The picture in a 1 px grey frame at x, y, w x h; a dark box when there is none. focus: a 3 px frame in the
 * focus colour instead (a picture that is itself a button, inset 4 px in it: Current ISO) */
void statePicDraw(menu::Graphics &gfx, StateSlot &s, int x, int y, int w, int h, bool focus = false);

#endif
