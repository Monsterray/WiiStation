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
#include "FocusMarks.h"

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
	/* A page change: the keys and pointer buttons held now are no presses on the new page. The events made this frame
	 * are dropped (takeKeyClear) and the next frame's are made against what is held now. */
	void clearInputData();
	/* The cursor's page changed: the pointers' buttons held now are no presses (only the pointers'), a waiting B is
	 * dropped and the drags go back (stepDrags) */
	void clearPointerPresses();

	/* This menu frame's input events, made once by refreshInput, in this order: one key event per controller that
	 * pressed (EV_PRESS) or let go (EV_RELEASE) a key, by source; then one pointer event per aimed remote that pressed
	 * or let go A or B (mark_pointer_events), by channel. The focus (key events), the cursor (pointer presses) and the
	 * pages' input steps (Frame::input) read them; nothing else in the menu reads a key's edge. An aimed remote's A
	 * and B are pointer events, never key events. */
	enum { EV_PRESS = 1, EV_RELEASE = 2 };
	/* A key event's keys: A, B, and the page keys (SrcKeys prev / next / sort: Focus::updateFocus makes Turn and the
	 * sort of them) */
	enum { EV_SELECT = 1, EV_BACK = 2, EV_PREV = 4, EV_NEXT = 8, EV_SORT = 16 };
	struct Event
	{
		u8 kind;		/* EV_PRESS or EV_RELEASE */
		u8 keys;		/* EV_SELECT (A), EV_BACK (B), EV_PREV / EV_NEXT / EV_SORT (a key event); a key event may have
					 * none of them (another key: it shows the focus) */
		u8 dir;			/* a key event's one D-pad direction (Focus::DIRECTION_*, mark_key_edge), 0 none */
		bool pointer;		/* a pointer event: an aimed remote's A / B, at (x, y) */
		s8 source;		/* the controller: Input::SRC_* + channel (a pointer: SRC_WII + its remote) */
		s8 seat;		/* its player 1..16, 0 none (pad_menu_seat) */
		float x, y;		/* a pointer event: where it points (menu coordinates) */
	};
	int eventCount() const { return nEvents; }
	const Event& event(int i) const { return events[i]; }
	/* clearInputData was called after this frame's events were made (a press in the cursor changed the page): the key
	 * events are not for the page shown now. Focus::updateFocus asks once a frame, before it reads them; then the next
	 * frame's events are made as usual (against this frame's keys, which count as held before the change). */
	bool takeKeyClear() { const bool c = keyStale; keyStale = false; if (c) keyClear = false; return c; }
	/* Up or Down held alone on a controller now (the first in source order; Focus::DIRECTION_UP / _DOWN), 0 none:
	 * the lists' hold-to-repeat */
	int heldVertical() const { return vertHeld; }
	/* A held on any controller now (SrcKeys::a; an aimed remote's A too): a Range row's hold-to-repeat
	 * (PageView::repeatRange) */
	bool selectHeld() const { return selHeld; }
	/* The explorer's letter strip this frame: -1 a step left, +1 right, 0 none. Any controller's right (C) stick pushed
	 * past its family's push is a step when it goes over, then a repeat after 20 frames and every 6 while it stays */
	int stripStep() const { return stripNow; }

	/* The controllers the menu reads, each a "source" (one device on one channel). They all drive one focus. */
	enum { SRC_GC = 0, SRC_WII = 4, SRC_WUPC = 8, SRC_HID = 12, SRC_DRC = 16, NUM_SRC = 17 };
	/* One source as the menu reads it now: its held keys (cur) with the left stick folded into the
	 * D-pad, where its D-pad (mask, left..up), A and B sit in them, and its page keys: the previous
	 * and next tab and the sort key (0 when the family has none). Input is the menu's only decoder of
	 * the controller families (srcHeld, srcStick); the focus and the pages read its events and queries. */
	struct SrcKeys
	{
		u32 cur, mask, left, right, down, up, a, b, prev, next, sort;
	};
	/* false: no such source in this build (the GameCube build has only the GameCube pads). A
	 * GameCube pad's keys include an input script's menukeys/menukeysp; a Wii Remote with an error
	 * and a USB pad while none is connected hold nothing. */
	static bool srcHeld(int source, SrcKeys &k);
	/* A source's left stick, or its right (C) stick: x right +, y up +, each -1..1 of full travel.
	 * false when the source has no such stick now (a Wii Remote without a Classic Controller has no
	 * right stick, with neither Nunchuk nor Classic no stick at all). */
	static bool srcStick(int source, bool right, float *x, float *y);
	/* f(source, keys) for every source this build has, read now (MainFrame's wait for A to be let go, which draws
	 * frames of its own) */
	template <class F> static void forEachSource(F f)
	{
		SrcKeys k;
		for (int s = 0; s < NUM_SRC; s++)
			if (srcHeld(s, k)) f(s, k);
	}
	/* A source's seat: the player (0 = none) and its label ("1", "1A", "P1"; with no seat the controller's own id,
	 * "GC3", "W2": mark_source_label, Q22): the color and number of its pointer and mark (pad_menu_seat) */
	static int seatOf(int source, char label[4]);
	/* A source's seat itself (the virtual controller, seats.h: 0, 1 the ports, 2..9 multitap slots, 10..25 Co-Op
	 * players), -1 none (pad_menu_vc) */
	static int seatVc(int source);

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
		int seat;		/* the player 1..16 the remote drives, 0 none (pad_menu_seat; its color: mark_color) */
		char label[4];		/* that seat's label: "1", "2", "1A".."2D", a Co-Op player's "P1".."P8"; no seat: "W1".."W4" */
	};
	const Pointer& pointer(int chan) const { return ptr[chan & 3]; }
	/* The remote that owns the hover (mark_hover_owner: the one that last moved or pressed), -1 none aimed. Its pointer
	 * moves the one focus and the pages' hover; every aimed remote draws its hand and presses what it points at. */
	int pointerOwner() const { return ownerChan; }
	/* The owner's pointer moved (mark_pointer_moved) or pressed A or B this frame */
	bool ownerActive() const { return ownerChan >= 0 && (activeBits & (1u << ownerChan)); }

	/* The framework drag (input rework step 5, FocusMarks.h mark_drag_buttons / mark_hand_step): one drag per remote, on
	 * the focused frame. When a remote's A and B go down together (A+B), or its A goes down alone, Gui::draw's
	 * stepDrags asks the frame what its pointer picks up with them (Frame::dragAt); the item then follows that remote
	 * until one of those buttons is let go (Frame::dragEnd at its pointer), or is lost (put back) when the remote leaves
	 * the screen or the page changes; an A+B carry that leaves the screen stays in the remote's pick hand (Q30, one
	 * hold: MARK_DRAG_KEPT, no dragEnd). Two remotes can drag at once, never the same item. A pointer B that goes down
	 * alone waits for an A on every page (mark_pointer_wait): a B that turns into A+B is no Back. */
	void stepDrags(Frame *frame);
	/* The hands (input rework step 6, FocusMarks.h MarkHand): what each player's pointer hand holds, keyed by seat
	 * (mark_hand_slot: player 1..8 is hand 0..7, a remote with no seat or a player past 8 its own after them; a Co-Op
	 * player has a seat of its own, pad_menu_seat), and where; after them each controller's pick hand (keyTake). stepDrags
	 * is the pointer hands' only writer; the cursor draws each hand from them (mark_hand_fist) and the pages read them (the carried
	 * Miis, the explorer's thumb). Nobody keeps a copy. */
	enum { HANDS = MARK_HANDS };
	const MarkHand& hand(int slot) const { return hands[slot < 0 || slot >= MARK_HANDS ? 0 : slot]; }
	/* The hand remote chan carries something in, NULL when it carries nothing */
	const MarkHand* handOf(int chan) const { const int s = mark_hand_of(hands, chan); return s >= 0 ? &hands[s] : NULL; }
	/* A controller's pick hand (Q13, Q18): what a controller (source, Input::SRC_* + channel; Focus::actionSource of a
	 * key press) picked with its keys, in its own hand (mark_key_hand_slot: one per controller, whatever its seat; chan
	 * -1, no pointer). The page that picks writes it: keyTake puts item there (false: that hand holds something, or
	 * another hand holds item: mark_hand_key_take), keySwap takes item in place of what it holds (false: another
	 * controller holds item; mark_hand_key_swap), keyDrop empties its hold (seated or put back). keyHand: what it
	 * picked, NULL nothing. holdOf: what it holds, its pick or a Wii Remote's pointer carry (one controller, one hold:
	 * Q30, mark_hold_slot; keyDrop ends that carry too). keyHolder: the controller holding item of kind in a pick hand,
	 * -1 none (mark_key_holder; seatOf names it). A page change empties them (stepDrags). */
	const MarkHand* keyHand(int source) const;
	const MarkHand* holdOf(int source) const { const int s = mark_hold_slot(hands, source); return s >= 0 ? &hands[s] : NULL; }
	bool keyTake(int source, int kind, int item);
	bool keySwap(int source, int kind, int item) { return mark_hand_key_swap(hands, source, kind, item) != 0; }
	void keyDrop(int source);
	int keyHolder(int kind, int item) const;
	/* Any hand holds item of kind, a pick or a pointer's carry (mark_hand_holds) */
	bool holds(int kind, int item) const { return mark_hand_holds(hands, kind, item) != 0; }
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
	void fillEvents();
	void fillStrip();
	void addEvent(int kind, int keys, int dir, bool pointer, int source, int seat, float x, float y);
	Pointer ptr[4];
	enum { MAX_EVENTS = 48 };	/* 17 sources and 4 remotes, a press and a release each */
	Event events[MAX_EVENTS];
	int nEvents;
	u32 prevKeys[NUM_SRC];		/* each source's keys last frame */
	bool selHeld;			/* selectHeld */
	int stripNow, stripHeld, stripFrames;	/* stripStep; the direction held and for how many frames since it went over */
	bool keyClear;			/* clearInputData: the next events are made against the keys held then */
	bool keyStale;			/* clearInputData since this frame's events were made (takeKeyClear) */
	bool ptrClear;			/* clearInputData / clearPointerPresses: no pointer press until a remote is aimed again */
	bool dragClear;			/* a clear since this frame's events: stepDrags drops every drag and starts none */
	unsigned char bWait[4];		/* each remote's B waiting for an A (mark_pointer_wait) */
	MarkHand hands[MARK_HANDS];	/* what each seat's pointer hand holds (mark_hand_step, keyed by mark_hand_slot), then
					 * each controller's pick hand (keyTake, mark_key_hand_slot) */
	int handSlot[4];		/* each remote's hand when it picks something up (mark_hand_slot of its seat, fillSeats) */
	Frame *dragFrame;		/* the frame the drags are on */
	int vertHeld;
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
