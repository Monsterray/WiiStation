/**
 * Wii64 - InputManager.h
 * Copyright (C) 2009 sepp256
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: sepp256@gmail.com
 *
 *
 * This program is free software; you can redistribute it and/
 * or modify it under the terms of the GNU General Public Li-
 * cence as published by the Free Software Foundation; either
 * version 2 of the Licence, or any later version.
 *
 * This program is distributed in the hope that it will be use-
 * ful, but WITHOUT ANY WARRANTY; without even the implied war-
 * ranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public Licence for more details.
 *
**/

#ifndef INPUTMANAGER_H
#define INPUTMANAGER_H

#include "GuiTypes.h"

/* A scripted menu press with no pad button of its own: the in-game menu combination (menukeys M) */
#define MENU_SCRIPT_COMBO	0x8000

namespace menu {

/* The menu's one input path. Gui::draw calls refreshInput once per menu frame: it scans every
 * controller family that is due (GameCube pads, Wii Remotes, Wii U Pro Controllers, the GamePad,
 * a USB pad) and steps the input script. Everything else in the menu (focus, cursor, logo, the
 * pages) reads the pads through the getters below, never through libogc or a driver itself. The
 * getters return what the last scan left; the controller auto-assignment (assignControllers) can
 * scan a family again later in the same frame, and the getters then return that, as before. */
class Input
{
public:
	void refreshInput();
	/* Every 15 menu frames: the controller ports' auto-assignment (PadAutoAssign), which probes
	 * each controller family. Gui::draw calls it once per frame, after the focus step. */
	void assignControllers();
#ifdef HW_RVL
	WPADData* getWpad();
	WUPCData* getWupc();
	const WiiDRCData* getWiiDRC();
#endif
	PADStatus* getPad();
	void clearInputData();

	/* GameCube pad chan (0-3): held buttons with the input script's presses for that pad
	 * ("menukeys" pad 1, "menukeysp" pads 2-4), new presses, and a stick (main or C). */
	u16 padHeld(int chan);
	u16 padDown(int chan);
	void padStick(int chan, bool right, int *x, int *y);
	/* The in-game menu combination held on any controller now (the game's own reader,
	 * pad_menu_combo_held), or pressed by the input script ("menukeys M") this frame */
	bool menuComboHeld();
#ifdef HW_RVL
	/* Wii U Pro Controller chan: held buttons, a stick (raw steps) */
	u32 wupcHeld(int chan);
	void wupcStick(int chan, bool right, int *x, int *y);
	/* The Wii U GamePad: connected (and the driver up), held buttons, a stick (raw steps) */
	bool drcConnected();
	u32 drcHeld();
	void drcStick(bool right, int *x, int *y);
	/* USB pad chan, decoded by its ini; NULL when no USB pad is connected */
	const PADStatus* hidPad(int chan);
#endif
	/* The pointer table: each Wii Remote's pointer this menu frame. refreshInput fills it once per frame; it is the
	 * menu's only reader of a remote's IR and of its A and B as pointer buttons (the cursor, the pages' pointer
	 * handling). held / down / up are PTR_A | PTR_B. */
	enum { PTR_A = 1, PTR_B = 2 };
	struct Pointer
	{
		bool aimed;		/* the remote is connected and its IR sees the sensor bar */
		float x, y, rot;	/* where, in menu coordinates (16:9: 848 units from -104, mark_pointer_x); rot in degrees */
		u8 held, down, up;	/* held now, pressed this frame, let go this frame (aimed or not) */
		int seat;		/* the player 1..8 the remote drives, 0 none (pad_menu_seat) */
		char label[4];		/* that seat's label: "1", "2", "1A".."2D", "-" */
	};
	const Pointer& pointer(int chan) const { return ptr[chan & 3]; }
	unsigned aimedMask() const { return aimedBits; }	/* bit n: remote n is aimed */
	/* The remote that owns the hover (mark_hover_owner: the one that last moved or pressed), -1 none aimed. Its pointer
	 * moves the one focus and runs the pages' pointer handling; every aimed remote draws its hand. */
	int pointerOwner() const { return ownerChan; }
	/* The owner's pointer moved (mark_pointer_moved) or pressed A or B this frame */
	bool ownerActive() const { return ownerChan >= 0 && (activeBits & (1u << ownerChan)); }
	static Input& getInstance()
	{
		static Input obj;
		return obj;
	}

private:
	Input();
	~Input();
	PADStatus gcPad[4];
	void initHid();
	void fillPointers();
	void fillSeats();
	Pointer ptr[4];
	unsigned aimedBits;
	unsigned activeBits;		/* bit n: remote n moved or pressed this frame */
	int ownerChan;
	float anchor[4][2];		/* where each pointer last moved (mark_pointer_moved) */
#ifdef HW_RVL
	WPADData *wiiPad;
	WUPCData *wupcData;
	const WiiDRCData *wiidrcData;
#endif

};

} //namespace menu

extern bool isWiiVC;
static inline bool IsWiiU(void)
{
	return ((*(vu16*)0xCD8005A0 == 0xCAFE) || isWiiVC);
}
static inline bool IsWiiUFastCPU(void)
{
	return ((*(vu16*)0xCD8005A0 == 0xCAFE) && ((*(vu32*)0xCD8005B0 & 0x20) == 0));
}

#endif
