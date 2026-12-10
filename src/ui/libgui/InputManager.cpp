/**
 * Wii64 - InputManager.cpp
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
#include <stdio.h>
#include <ogc/machine/processor.h>

#include "InputManager.h"
#include "FocusManager.h"
#include "CursorManager.h"
#include "Frame.h"
#include "FocusMarks.h"
#include "../../wii/gc_input/controller.h"
#include "../../wii/DEBUG.h"

#include "../../wii/HidController/KernelHID.h"
extern "C" void SysPrintf(const char *fmt, ...);
bool isWiiVC = false;

void ShutdownWii();
void initHid();



namespace menu {

Input::Input()
{
	memset(ptr, 0, sizeof ptr);
	memset(anchor, 0, sizeof anchor);
	memset(prevKeys, 0, sizeof prevKeys);
	nEvents = 0;
	keyClear = ptrClear = true;	/* the first frame's held buttons are no presses */
	keyStale = false;
	dragClear = false;
	memset(bWait, 0, sizeof bWait);
	memset(hands, 0, sizeof hands);	/* MARK_HAND_EMPTY */
	for (int i = 0; i < 4; i++)
		handSlot[i] = mark_hand_slot(0, i);
	dragFrame = NULL;
	vertHeld = 0;
	aimedBits = 0;
	activeBits = 0;
	ownerChan = -1;
#ifdef HW_RVL
	initHid();
#endif // HW_RVL

	PAD_Init();
#ifdef HW_RVL
	CONF_Init();
	WUPC_Init();
	//WiiDRC_Init();
	//isWiiVC = WiiDRC_Inited();
	WPAD_Init();
	WPAD_SetIdleTimeout(300);   /* HBC uses 300; at 120 a still remote dropped and searched (LEDs blink) */
	WPAD_SetVRes(WPAD_CHAN_ALL, 640, 480);
	WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR);
	WPAD_SetPowerButtonCallback((WPADShutdownCallback)ShutdownWii);
	SYS_SetPowerCallback(ShutdownWii);

	/* HID */
	HIDUpdateControllerIni();

#endif
//	VIDEO_SetPostRetraceCallback (PAD_ScanPads);
}

Input::~Input()
{
#ifdef HW_RVL
	WUPC_Shutdown();
	WPAD_Shutdown();
#endif
}

void Input::initHid()
{
    int i;
    WiiDRC_Init();
    isWiiVC = WiiDRC_Inited();

	//memset((void*)0x93003010, 0, 0x190); //clears alot of pad stuff
	//DCFlushRange((void*)0x93003010, 0x190);
	//struct BTPadCont *BTPad = (struct BTPadCont*)0x932F0000;
	//for(i = 0; i < WPAD_MAX_WIIMOTES; ++i)
	//	BTPad[i].used = C_NOT_SET;
}

extern "C" unsigned autoinput_menukeys_frame;   /* PadWiiSX.c: "menukeys <frame> <keys>" */
extern "C" char autoinput_menukeys[64];

/* The scripted menu presses: what pad 0 holds on this menu frame (0 = nothing). The focus
 * manager ORs it into pad 0's buttons (it reads PAD_ButtonsHeld, not gcPad[]). */
u16 menu_script_keys;
/* The same for GameCube pads 2..4 ("menukeysp"): each is that pad's own press (all move the one focus) */
u16 menu_script_keys_pad[4];
extern "C" unsigned autoinput_padkeys_frame[4];
extern "C" char autoinput_padkeys[4][64];

static unsigned menu_frame;   /* the frames the menu has read the pads on, since boot */

/* A page that opens when a script's menukeys time is long past (the disc change prompt, after a game has run)
 * starts its own keys: they begin `delay` menu frames from now. */
extern "C" void menu_script_start(const char *keys, unsigned delay)
{
	snprintf(autoinput_menukeys, sizeof autoinput_menukeys, "%s", keys);
	autoinput_menukeys_frame = menu_frame + delay;
}

static u16 scripted_keys(const char *keys, unsigned first, unsigned f)
{
	unsigned k;
	if (!keys[0] || f < first)
		return 0;
	f -= first;
	k = f / 12;
	if (k >= strlen(keys))
		return 0;
	switch (keys[k]) {
	/* lower case u / d / a: held the whole 12 frames, so a run of them is one long hold (a: a Range row's
	 * "-" or "+" held) */
	case 'u': return PAD_BUTTON_UP;    case 'd': return PAD_BUTTON_DOWN;
	case 'a': return PAD_BUTTON_A;
	}
	if (f % 12 >= 6)
		return 0;
	switch (keys[k]) {
	case 'U': return PAD_BUTTON_UP;    case 'D': return PAD_BUTTON_DOWN;
	case 'L': return PAD_BUTTON_LEFT;  case 'R': return PAD_BUTTON_RIGHT;
	case 'A': return PAD_BUTTON_A;     case 'B': return PAD_BUTTON_B;
	case 'S': return PAD_BUTTON_START; case 'Z': return PAD_TRIGGER_Z;
	case '<': return PAD_TRIGGER_L;    case '>': return PAD_TRIGGER_R;   /* the tab buttons */
	case 'M': return MENU_SCRIPT_COMBO;   /* the menu combination, for the book's way back into the game */
	}
	return 0;   /* '.', a space: a pause */
}

static u16 scripted_menu_keys(void)
{
	unsigned f = ++menu_frame;
	for (int p = 1; p < 4; p++)
		menu_script_keys_pad[p] = scripted_keys(autoinput_padkeys[p], autoinput_padkeys_frame[p], f);
	return scripted_keys(autoinput_menukeys, autoinput_menukeys_frame, f);
}

void Input::refreshInput()
{
	if(padNeedScan){ gc_connected = PAD_ScanPads(); padNeedScan = 0; }
	PAD_Read(gcPad);
	PAD_Clamp(gcPad);
	menu_script_keys = scripted_menu_keys();
#ifdef HW_RVL
	wpad_scan_if_needed();
//	WPAD_ScanPads();
	wiiPad = WPAD_Data(0);
	wupcData = WUPC_Data(0);
	wiidrcData = WiiDRC_Data();
	fillPointers();

	if (hidPadNeedScan)
	{
		hidPadNeedScan = 0;
		if (loadingControllerIni)
        {
            HIDUpdateControllerIni();
        }
	}
	/* The USB pad's report, decoded by its ini into HID_MEM2_PAD_BUFF (hidPad) */
	if (hidControllerConnected)
		HidFormatData();
#ifdef PERF_PROF   /* the extension libogc reports on each remote, when it changes: proves a Nunchuk or Classic attached (menu_back_real.py) */
	for (int c = 0; c < 4; c++)
	{
		static int lastExp[4] = {-2, -2, -2, -2};
		u32 exp = 0;
		const int e = WPAD_Probe(c, &exp) == WPAD_ERR_NONE ? (int)exp : -1;
		if (e != lastExp[c]) SysPrintf("WX chan=%d exp=%d\n", c, e);
		lastExp[c] = e;
	}
#endif
#endif
	fillSeats();
	fillEvents();
}

static_assert(Focus::NUM_SRC == 17, "Input::prevKeys holds one entry per Focus source");
static_assert(Focus::DIRECTION_LEFT == 1 && Focus::DIRECTION_RIGHT == 2 && Focus::DIRECTION_DOWN == 3 &&
	      Focus::DIRECTION_UP == 4, "mark_key_edge's directions are Focus's");

void Input::addEvent(int kind, int keys, int dir, bool pointer, int source, int seat, float x, float y)
{
	if (nEvents >= MAX_EVENTS)
		return;
	Event &e = events[nEvents++];
	e.kind = (u8)kind;
	e.keys = (u8)keys;
	e.dir = (u8)dir;
	e.pointer = pointer;
	e.source = (s8)source;
	e.seat = (s8)seat;
	e.x = x;
	e.y = y;
}

/* This frame's events: each controller's keys against last frame's (mark_key_edge), then the pointers' A and B
 * (mark_pointer_events). After clearInputData the keys held now count as held before: no key event this frame. */
void Input::fillEvents()
{
	nEvents = 0;
	vertHeld = 0;
	const bool clear = keyClear;
	keyClear = false;
	keyStale = false;
	dragClear = false;
	Focus::SrcKeys k;
	for (int s = 0; s < Focus::NUM_SRC; s++)
	{
		if (!Focus::srcHeld(s, k))
			continue;
		if (!vertHeld)
		{	/* Up or Down held alone on this controller */
			const u32 g = k.cur & k.mask;
			vertHeld = g == k.up ? Focus::DIRECTION_UP : g == k.down ? Focus::DIRECTION_DOWN : 0;
		}
		const u32 prev = prevKeys[s];
		prevKeys[s] = k.cur;
		if (clear || k.cur == prev)
			continue;
		u32 strip = 0;
#ifdef HW_RVL
		if (s >= Focus::SRC_WII && s < Focus::SRC_WUPC && ptr[s - Focus::SRC_WII].aimed)
			strip = WPAD_BUTTON_A | WPAD_BUTTON_B;	/* an aimed remote's own A and B are its pointer's */
#endif
		char label[4];
		int seat = -1;
		for (int kind = EV_PRESS; kind <= EV_RELEASE; kind++)
		{
			int dir;
			const u32 edge = kind == EV_PRESS ?
				mark_key_edge(k.cur, prev, strip, k.mask, k.left, k.right, k.down, k.up, &dir) :
				mark_key_edge(prev, k.cur, strip, k.mask, k.left, k.right, k.down, k.up, &dir);
			if (!edge)
				continue;
			if (seat < 0)
				seat = Focus::seatOf(s, label);
			addEvent(kind, ((edge & k.a) ? EV_SELECT : 0) | ((edge & k.b) ? EV_BACK : 0), dir, false, s, seat, 0, 0);
		}
	}
#ifdef HW_RVL
	unsigned char held[4], down[4], up[4];
	for (int i = 0; i < 4; i++)
	{
		held[i] = ptr[i].held;
		down[i] = ptr[i].down;
		up[i] = ptr[i].up;
	}
	/* A clear waits for a remote to be aimed: its press then is the first one the new page could see */
	const bool cleared = ptrClear && aimedBits;
	if (aimedBits)
		ptrClear = false;
	dragClear = cleared;	/* nor a drag starts on that frame */
	MarkPtrEvent pe[4];
	const int n = mark_pointer_events(aimedBits, held, down, up, cleared, bWait, pe);
	for (int j = 0; j < n; j++)
	{
		const Pointer &p = ptr[pe[j].chan];	/* a remote that left the screen: where it last pointed */
		const int src = Focus::SRC_WII + pe[j].chan;
		const int pk = ((pe[j].press & PTR_A) ? EV_SELECT : 0) | ((pe[j].press & PTR_B) ? EV_BACK : 0);
		const int rk = ((pe[j].release & PTR_A) ? EV_SELECT : 0) | ((pe[j].release & PTR_B) ? EV_BACK : 0);
#ifdef PERF_PROF   /* scripts/menu_back_real.py players_b: why a waiting pointer B ran (every B press is one) */
		if (pk & EV_BACK)
			SysPrintf("PB why=%s chan=%d\n", p.aimed ? "released" : "left", pe[j].chan);
#endif
		if (pk) addEvent(EV_PRESS, pk, 0, true, src, p.seat, p.x, p.y);
		if (rk) addEvent(EV_RELEASE, rk, 0, true, src, p.seat, p.x, p.y);
	}
#endif
}

/* The pointer table, from this frame's scan: where each remote points, in menu coordinates, and its A and B. A
 * remote that is not connected holds nothing; one that is but is not aimed keeps its buttons (a press off the
 * screen is a press, and is gone by the time it comes back). */
void Input::fillPointers()
{
	aimedBits = 0;
	activeBits = 0;
#ifdef HW_RVL
	unsigned moved = 0, pressed = 0;
	for (int i = 0; i < 4; i++)
	{
		const WPADData &w = wiiPad[i];
		Pointer &p = ptr[i];
		const bool on = w.err == WPAD_ERR_NONE;
		const bool was = p.aimed;
		const u8 held = on ? (u8)(((w.btns_h & WPAD_BUTTON_A) ? PTR_A : 0) | ((w.btns_h & WPAD_BUTTON_B) ? PTR_B : 0)) : 0;
		p.down = held & ~p.held;
		p.up = p.held & ~held;
		p.held = held;
		p.aimed = on && w.ir.valid;
		if (!p.aimed)
			continue;
		aimedBits |= 1u << i;
		p.x = mark_pointer_x(w.ir.x, screenMode != 0);
		p.y = w.ir.y;
		p.rot = w.ir.angle;
		/* Coming onto the screen is a move */
		if (!was || mark_pointer_moved(anchor[i][0], anchor[i][1], p.x, p.y))
		{
			moved |= 1u << i;
			anchor[i][0] = p.x;
			anchor[i][1] = p.y;
		}
		if (p.down)
			pressed |= 1u << i;
	}
	activeBits = moved | pressed;
	ownerChan = mark_hover_owner(ownerChan, aimedBits, moved, pressed);
#else
	ownerChan = -1;
#endif
}

/* Each remote's seat. Again after the auto-assignment, which can move a remote to another seat in the frame: a hand
 * that carries something goes with its remote to that seat's hand (mark_hands_reseat). */
void Input::fillSeats()
{
	for (int i = 0; i < 4; i++)
	{
		ptr[i].seat = pad_menu_seat(MARK_WII, i, ptr[i].label);
		handSlot[i] = mark_hand_slot(ptr[i].seat, i);
	}
	mark_hands_reseat(hands, handSlot);
}

void Input::assignControllers()
{
	if (!padAutoAssign)
		return;
	/* auto_assign_controllers() re-probes every controller type (each of which does its own
	 * WPAD_ScanPads()/WPAD_Probe() calls) across both virtual controller ports every time it
	 * runs. Rescanning hardware that hasn't changed on every single menu frame is wasted work,
	 * so only run it every 15 frames (~250ms) instead -- still fast enough that a newly
	 * connected controller gets picked up almost instantly on a menu screen. */
	static int autoAssignCounter = 0;
	if (--autoAssignCounter <= 0)
	{
		auto_assign_controllers();
		fillSeats();
		autoAssignCounter = 15;
	}
}

u16 Input::padHeld(int chan)
{
	return PAD_ButtonsHeld(chan) | (chan == 0 ? menu_script_keys : menu_script_keys_pad[chan]);
}

u16 Input::padDown(int chan)
{
	return PAD_ButtonsDown(chan);
}

void Input::padStick(int chan, bool right, int *x, int *y)
{
	*x = right ? PAD_SubStickX(chan) : PAD_StickX(chan);
	*y = right ? PAD_SubStickY(chan) : PAD_StickY(chan);
}

bool Input::menuComboHeld()
{
	return pad_menu_combo_held() || (menu_script_keys & MENU_SCRIPT_COMBO);
}

#ifdef HW_RVL
u32 Input::wupcHeld(int chan)
{
	return WUPC_ButtonsHeld(chan);
}

void Input::wupcStick(int chan, bool right, int *x, int *y)
{
	*x = right ? WUPC_rStickX(chan) : WUPC_lStickX(chan);
	*y = right ? WUPC_rStickY(chan) : WUPC_lStickY(chan);
}

bool Input::drcConnected()
{
	return WiiDRC_Inited() && WiiDRC_Connected();
}

u32 Input::drcHeld()
{
	return WiiDRC_ButtonsHeld();
}

void Input::drcStick(bool right, int *x, int *y)
{
	*x = right ? WiiDRC_rStickX() : WiiDRC_lStickX();
	*y = right ? WiiDRC_rStickY() : WiiDRC_lStickY();
}

const PADStatus* Input::hidPad(int chan)
{
	return hidControllerConnected ? &((const PADStatus*)HID_MEM2_PAD_BUFF)[chan] : NULL;
}
#endif

#ifdef HW_RVL
WPADData* Input::getWpad()
{
	return wiiPad;
}

WUPCData* Input::getWupc()
{
	return wupcData;
}

const WiiDRCData* Input::getWiiDRC()
{
	return wiidrcData;
}
#endif

PADStatus* Input::getPad()
{
	return &gcPad[0];
}

void Input::clearInputData()
{
	keyClear = keyStale = true;
	clearPointerPresses();
}

void Input::clearPointerPresses()
{
	ptrClear = dragClear = true;
	memset(bWait, 0, sizeof bWait);	/* a B waiting on the old page is no Back on the new one */
}

/* The framework drag, once a frame after the cursor and the focus ran this frame's events and before the pages' input
 * steps (Gui::draw). frame: the focused frame. */
void Input::stepDrags(Frame *frame)
{
	const bool clear = dragClear;
	dragClear = false;
	for (int s = 0; s < MARK_HANDS; s++)
		hands[s].fresh = 0;
	if (clear || frame != dragFrame)
	{	/* a page change: every hand puts its item back where it came from */
		for (int s = 0; s < MARK_HANDS; s++)
		{
			if (hands[s].kind == MARK_HAND_EMPTY)
				continue;
			const MarkHand h = hands[s];
			hands[s].kind = MARK_HAND_EMPTY;
			if (dragFrame)
				dragFrame->dragEnd(h, true);
		}
		dragFrame = frame;
		if (clear)
			return;	/* the buttons held across the change pick nothing up */
	}
	if (!frame)
		return;
	for (int ch = 0; ch < 4; ch++)
	{
		const Pointer &p = ptr[ch];
		const int full = mark_hand_of(hands, ch);
		const int slot = mark_hand_for(hands, p.seat, ch);	/* never another remote's hand */
		MarkHand take;
		memset(&take, 0, sizeof take);	/* MARK_HAND_EMPTY: nothing picked up */
		int ab;
		if (full >= 0)
		{	/* carrying: the hand follows its pointer while the buttons that took the item stay held */
			MarkHand &h = hands[full];
			if (p.aimed)
			{
				h.x = p.x;
				h.y = p.y;
			}
			ab = (p.held & h.hold) == h.hold;
		}
		else
		{
			const unsigned b = p.aimed ? mark_drag_buttons(p.held, p.down) : 0;
			ab = b != 0;
			if (b)
			{
				take.chan = (s8)ch;
				take.hold = (u8)b;
				take.x = p.x;
				take.y = p.y;
				if (!frame->dragAt(ch, b, p.x, p.y, take))
					take.kind = MARK_HAND_EMPTY;
			}
		}
		MarkHand out;
		const int r = mark_hand_step(hands, slot, p.aimed, ab, &take, &out);
		if (r == MARK_DRAG_TAKE)
		{
#ifdef PERF_PROF   /* scripts/menu_back_real.py players_b: a drag began */
			SysPrintf("PD drag chan=%d item=%d hold=%d\n", ch, out.item, out.hold);
#endif
		}
		else if (r == MARK_DRAG_DROP || r == MARK_DRAG_LOST)
			frame->dragEnd(out, r == MARK_DRAG_LOST);
	}
}

} //namespace menu
