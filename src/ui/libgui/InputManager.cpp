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
#include <math.h>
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
	selHeld = false;
	stripNow = stripHeld = stripFrames = 0;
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

	/* no PAD_Init: control_info_init (PlugPAD.c) set the GameCube pads up at start-up */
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
	fillStrip();
}

static_assert(Focus::DIRECTION_LEFT == 1 && Focus::DIRECTION_RIGHT == 2 && Focus::DIRECTION_DOWN == 3 &&
	      Focus::DIRECTION_UP == 4, "mark_key_edge's directions are Focus's");

/* The menu with the stick as well as the D-pad (2026-09-23). A stick pushed past STICK_ON of
 * its full travel reads as that D-pad direction until it falls back under STICK_OFF: the gap
 * stops a stick resting near the edge from flickering, and a thumb resting on the stick, or a
 * worn stick's drift, stays well under STICK_ON. The larger axis wins, so a diagonal gives one
 * direction; a held stick is one press, as a held D-pad is. Each device's result is ORed into
 * its own D-pad bits, so everything below treats the stick exactly as the D-pad. */
#define STICK_ON  0.60f
#define STICK_OFF 0.35f
enum { STICK_UP = 1, STICK_DOWN = 2, STICK_LEFT = 4, STICK_RIGHT = 8 };

/* x right +, y up +, each -1..1 of full travel. held: this stick's direction last time. */
static int stickDirection(float x, float y, int *held)
{
	float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
	float m = ax > ay ? ax : ay;
	int dir = 0;

	if (m >= STICK_ON)
		dir = ax > ay ? (x > 0 ? STICK_RIGHT : STICK_LEFT) : (y > 0 ? STICK_UP : STICK_DOWN);
	else if (m >= STICK_OFF)
		dir = *held;
	*held = dir;
	return dir;
}

static u32 stickBits(int dir, u32 up, u32 down, u32 left, u32 right)
{
	return (dir & STICK_UP ? up : 0) | (dir & STICK_DOWN ? down : 0) |
	       (dir & STICK_LEFT ? left : 0) | (dir & STICK_RIGHT ? right : 0);
}

bool Input::srcStick(int s, bool right, float *x, float *y)
{
	const int i = s & 3;
	Input &in = Input::getInstance();
	int rx, ry;

	if (s < SRC_WII)
	{
		in.padStick(i, right, &rx, &ry);
		*x = rx / (right ? GC_CSTICK_FULL : GC_MAIN_FULL);
		*y = ry / (right ? GC_CSTICK_FULL : GC_MAIN_FULL);
		return true;
	}
#ifdef HW_RVL
	if (s < SRC_WUPC)
	{	/* A Wii joystick reports angle (degrees, 0 = up, clockwise) and magnitude (0..1) */
		const WPADData *w = &in.getWpad()[i];
		const joystick_t *j = NULL;
		if (w->err != WPAD_ERR_NONE)
			return false;
		if (w->exp.type == WPAD_EXP_CLASSIC)
			j = right ? &w->exp.classic.rjs : &w->exp.classic.ljs;
		else if (w->exp.type == WPAD_EXP_NUNCHUK && !right)
			j = &w->exp.nunchuk.js;
		if (!j)
			return false;
		const float a = j->ang * 3.14159265f / 180.0f;
		*x = j->mag * sinf(a);
		*y = j->mag * cosf(a);
		return true;
	}
	if (s < SRC_HID)
	{	/* No connection test: libwupc's stick reads return 0 for a channel with no pad */
		in.wupcStick(i, right, &rx, &ry);
		*x = rx / PSX_WUPC_FULL;
		*y = ry / PSX_WUPC_FULL;
		return true;
	}
	if (s < SRC_DRC)
	{
		const PADStatus *p = in.hidPad(i);
		if (!p)
			return false;
		*x = right ? p->substickX / GC_CSTICK_FULL : p->stickX / GC_MAIN_FULL;
		*y = right ? p->substickY / GC_CSTICK_FULL : p->stickY / GC_MAIN_FULL;
		return true;
	}
	if (s == SRC_DRC)
	{	/* WiiDRC_ScanPads copies the I2C buffer whether or not the GamePad is connected, so
		 * its sticks can hold stale values (the game driver, controller-WiiDRC.c, tests the same) */
		if (!in.drcConnected())
			return false;
		in.drcStick(right, &rx, &ry);
		*x = rx / PSX_DRC_FULL;
		*y = ry / PSX_DRC_FULL;
		return true;
	}
#endif
	return false;
}

/* Each family's letter-strip push, as each had it before the families shared one reader: the
 * GameCube C stick 48 and the USB pad's 43 raw steps (half a step below, as the test is "more
 * than"), the Classic Controller 0.45. The Wii U Pro Controller and the GamePad had no letter strip
 * stick: half travel. Indexed by family (source / 4). */
static const float STRIP_PUSH[] = {
	47.5f / GC_CSTICK_FULL,   /* SRC_GC */
	0.45f,                    /* SRC_WII: the Classic Controller's right stick */
	0.5f,                     /* SRC_WUPC */
	42.5f / GC_CSTICK_FULL,   /* SRC_HID */
	0.5f,                     /* SRC_DRC */
};

/* The left stick as a D-pad direction (STICK_*), with each source's own hysteresis */
static int stickDpad(int s)
{
	static int held[Input::NUM_SRC];
	float x, y;
	if (!Input::srcStick(s, false, &x, &y))
		return held[s] = 0;
	return stickDirection(x, y, &held[s]);
}

bool Input::srcHeld(int s, SrcKeys &k)
{
	const int i = s & 3;
	Input &in = Input::getInstance();

	k.prev = k.next = k.sort = 0;
	if (s < SRC_WII)
	{
		k.cur = in.padHeld(i);
		k.mask = 0xf;
		k.left = PAD_BUTTON_LEFT; k.right = PAD_BUTTON_RIGHT; k.down = PAD_BUTTON_DOWN; k.up = PAD_BUTTON_UP;
		k.a = PAD_BUTTON_A; k.b = PAD_BUTTON_B;
		k.prev = PAD_TRIGGER_L; k.next = PAD_TRIGGER_R; k.sort = PAD_TRIGGER_Z;
	}
#ifdef HW_RVL
	else if (s < SRC_WUPC)
	{
		const WPADData *w = &in.getWpad()[i];
		k.cur = w->err == WPAD_ERR_NONE ? w->btns_h : 0;
		k.a = WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A;
		k.b = WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B;
		if (w->exp.type == WPAD_EXP_CLASSIC)
		{
			k.mask = 0xc0030000;
			k.left = WPAD_CLASSIC_BUTTON_LEFT; k.right = WPAD_CLASSIC_BUTTON_RIGHT;
			k.down = WPAD_CLASSIC_BUTTON_DOWN; k.up = WPAD_CLASSIC_BUTTON_UP;
		}
		else
		{
			k.mask = 0xf00;
			k.left = WPAD_BUTTON_LEFT; k.right = WPAD_BUTTON_RIGHT;
			k.down = WPAD_BUTTON_DOWN; k.up = WPAD_BUTTON_UP;
		}
		k.prev = WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_FULL_L;
		k.next = WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_FULL_R;
		k.sort = WPAD_BUTTON_1 | WPAD_CLASSIC_BUTTON_ZR;
	}
	else if (s < SRC_HID)
	{
		k.cur = in.wupcHeld(i);
		k.mask = 0xc0030000;
		k.left = WPAD_CLASSIC_BUTTON_LEFT; k.right = WPAD_CLASSIC_BUTTON_RIGHT;
		k.down = WPAD_CLASSIC_BUTTON_DOWN; k.up = WPAD_CLASSIC_BUTTON_UP;
		k.a = WPAD_CLASSIC_BUTTON_A; k.b = WPAD_CLASSIC_BUTTON_B;
		k.prev = WPAD_CLASSIC_BUTTON_FULL_L; k.next = WPAD_CLASSIC_BUTTON_FULL_R; k.sort = WPAD_CLASSIC_BUTTON_ZR;
	}
	else if (s < SRC_DRC)
	{
		const PADStatus *p = in.hidPad(i);
		k.cur = p ? p->button : 0;
		k.mask = 0x0F;
		k.left = PAD_BUTTON_LEFT; k.right = PAD_BUTTON_RIGHT; k.down = PAD_BUTTON_DOWN; k.up = PAD_BUTTON_UP;
		k.a = PAD_BUTTON_A; k.b = PAD_BUTTON_B;
		k.prev = PAD_TRIGGER_L; k.next = PAD_TRIGGER_R; k.sort = PAD_TRIGGER_R1;
	}
	else if (s == SRC_DRC)
	{
		k.cur = in.drcHeld();
		k.mask = 0x0F00;
		k.left = WIIDRC_BUTTON_LEFT; k.right = WIIDRC_BUTTON_RIGHT; k.down = WIIDRC_BUTTON_DOWN; k.up = WIIDRC_BUTTON_UP;
		k.a = WIIDRC_BUTTON_A; k.b = WIIDRC_BUTTON_B;
		k.prev = WIIDRC_BUTTON_ZL; k.next = WIIDRC_BUTTON_ZR;
	}
#endif
	else
		return false;
	/* The stick in this family's D-pad bits (a Nunchuk's in the Wii Remote's, a Classic's in its own) */
	k.cur |= stickBits(stickDpad(s), k.up, k.down, k.left, k.right);
#ifdef HW_RVL
	/* A remote aimed at the screen is a pointer: its D-pad, the Nunchuk's stick with it, moves no focus (Q9) */
	if (s >= SRC_WII && s < SRC_WUPC && k.left == WPAD_BUTTON_LEFT &&
	    (mark_remote_strip(in.ptr[i].aimed, 0) & MARK_STRIP_DPAD))
		k.cur &= ~k.mask;
#endif
	return true;
}

static int srcKind(int source)
{
	return source < Input::SRC_WII ? MARK_GC : source < Input::SRC_WUPC ? MARK_WII : source < Input::SRC_HID ? MARK_WUPC :
		source < Input::SRC_DRC ? MARK_HID : MARK_DRC;
}

int Input::seatOf(int source, char label[4])
{
	const int seat = pad_menu_seat(srcKind(source), source & 3, label);
	if (!seat)	/* no seat: the controller's own id, "GC3", "W2" (Q22) */
		mark_source_label(label, source);
	return seat;
}

int Input::seatVc(int source)
{
	return pad_menu_vc(srcKind(source), source & 3);
}

/* The letter strip's step (stripStep): the first source whose right stick is past its family's push, edge-triggered
 * with a repeat while held (20 frames, then every 6). Once a menu frame, whatever page is shown. */
void Input::fillStrip()
{
	int dir = 0;
	for (int s = 0; s < NUM_SRC && !dir; s++)
	{
		float x, y;
		if (!srcStick(s, true, &x, &y))
			continue;
		const float push = STRIP_PUSH[s / 4];
		if (x > push) dir = 1; else if (x < -push) dir = -1;
	}
	stripNow = 0;
	if (!dir)
		stripHeld = stripFrames = 0;
	else if (dir != stripHeld)
	{
		stripHeld = dir;
		stripFrames = 0;
		stripNow = dir;
	}
	else if (++stripFrames >= 20 && (stripFrames - 20) % 6 == 0)
		stripNow = dir;
}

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
	selHeld = false;
	const bool clear = keyClear;
	keyClear = false;
	keyStale = false;
	dragClear = false;
	SrcKeys k;
	for (int s = 0; s < NUM_SRC; s++)
	{
		if (!srcHeld(s, k))
			continue;
		if (k.cur & k.a)
			selHeld = true;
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
		/* an aimed remote's own A and B are its pointer's, and so are they while its B waits off the screen (an A that
		 * joins it there is a drag's, no Select; its B let go there is the pointer's Back: mark_pointer_wait). Its D-pad
		 * is out of k.cur while it is aimed (srcHeld). */
		if (s >= SRC_WII && s < SRC_WUPC &&
		    (mark_remote_strip(ptr[s - SRC_WII].aimed, bWait[s - SRC_WII]) & MARK_STRIP_AB))
			strip = WPAD_BUTTON_A | WPAD_BUTTON_B;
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
				seat = seatOf(s, label);
			addEvent(kind, ((edge & k.a) ? EV_SELECT : 0) | ((edge & k.b) ? EV_BACK : 0) | ((edge & k.prev) ? EV_PREV : 0) |
				 ((edge & k.next) ? EV_NEXT : 0) | ((edge & k.sort) ? EV_SORT : 0), dir, false, s, seat, 0, 0);
		}
	}
#ifdef HW_RVL
	unsigned char held[4], down[4], up[4];
	unsigned present = 0;
	for (int i = 0; i < 4; i++)
	{
		held[i] = ptr[i].held;
		down[i] = ptr[i].down;
		up[i] = ptr[i].up;
		if (wiiPad[i].err == WPAD_ERR_NONE)
			present |= 1u << i;
	}
	/* A clear waits for a remote to be aimed: its press then is the first one the new page could see */
	const bool cleared = ptrClear && aimedBits;
	if (aimedBits)
		ptrClear = false;
	dragClear = cleared;	/* nor a drag starts on that frame */
	/* A B going down alone is Back now, unless its pointer is over something A+B picks up on the focused frame (the
	 * frame's Frame::dragAt, asked as stepDrags would; nothing is taken): there it may be a drag's first button and
	 * waits (mark_pointer_wait) */
	unsigned takes = 0;
	if (Frame *frame = Focus::getInstance().getCurrentFrame())
		for (int i = 0; i < 4; i++)
		{
			if (!(aimedBits & (1u << i)) || !(down[i] & PTR_B) || (held[i] & PTR_A))
				continue;
			MarkHand probe;
			memset(&probe, 0, sizeof probe);
			probe.chan = (s8)i;
			probe.hold = (u8)(PTR_A | PTR_B);
			probe.x = ptr[i].x;
			probe.y = ptr[i].y;
			if (frame->dragAt(i, PTR_A | PTR_B, ptr[i].x, ptr[i].y, probe))
				takes |= 1u << i;
		}
	MarkPtrEvent pe[4];
	const int n = mark_pointer_events(present, aimedBits, takes, held, down, up, cleared, bWait, pe);
	for (int j = 0; j < n; j++)
	{
		const Pointer &p = ptr[pe[j].chan];	/* a remote that left the screen: where it last pointed */
		const int src = SRC_WII + pe[j].chan;
		const int pk = ((pe[j].press & PTR_A) ? EV_SELECT : 0) | ((pe[j].press & PTR_B) ? EV_BACK : 0);
		const int rk = ((pe[j].release & PTR_A) ? EV_SELECT : 0) | ((pe[j].release & PTR_B) ? EV_BACK : 0);
#ifdef PERF_PROF   /* scripts/menu_back_real.py --pb: why a pointer B ran (every pointer B press is one) */
		if (pk & EV_BACK)	/* B pressed where A+B takes nothing; or a waiting B let go on / off the screen */
			SysPrintf("PB why=%s chan=%d\n", (down[pe[j].chan] & PTR_B) ? "pressed" : p.aimed ? "released" : "offscreen", pe[j].chan);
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
		ptr[i].seat = seatOf(SRC_WII + i, ptr[i].label);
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
	/* stale bits can stay behind when the GamePad is not connected (as its sticks, srcStick) */
	return drcConnected() ? WiiDRC_ButtonsHeld() : 0;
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

/* One pick hand per controller (Q18): FocusMarks.h counts the controllers without Input */
static_assert(MARK_KEY_HANDS == Input::NUM_SRC, "a pick hand per source");

const MarkHand* Input::keyHand(int source) const
{
	const int s = mark_key_hand_slot(source);
	return s >= 0 && hands[s].kind != MARK_HAND_EMPTY ? &hands[s] : NULL;
}

bool Input::keyTake(int source, int kind, int item)
{
	return mark_hand_key_take(hands, mark_key_hand_slot(source), kind, item) != 0;
}

void Input::keyDrop(int source)
{
	mark_hand_key_drop(hands, source);
}

int Input::keyHolder(int kind, int item) const
{
	return mark_key_holder(hands, kind, item);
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
	{	/* a page change: every hand puts its item back where it came from. A clear on the same page (the first remote
		 * aimed after a change) drops only the pointers' drags: a controller's pick stays (keyTake). */
		for (int s = 0; s < MARK_HANDS; s++)
		{
			if (hands[s].kind == MARK_HAND_EMPTY || (frame == dragFrame && hands[s].chan < 0))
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
