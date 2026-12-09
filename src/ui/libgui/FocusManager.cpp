/**
 * Wii64 - FocusManager.cpp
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

#include <math.h>
#include "FocusManager.h"
#include "InputManager.h"
#include "Frame.h"
#include "IPLFont.h"
#include "Button.h"
#include "GraphicsGX.h"
#include "FocusMarks.h"
extern "C" void SysPrintf(const char *fmt, ...);

#include "../../wii/HidController/KernelHID.h"
#include "ListRepeat.h"
#include "../../wii/gc_input/controller.h"
/* Time base ticks per millisecond (not lwp_watchdog.h: its inline gettime clashes with ogc_compat.c) */
#ifdef HW_RVL
#define TB_TIMER_CLOCK 60750
#else
#define TB_TIMER_CLOCK 40500
#endif

namespace menu {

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

bool Focus::srcStick(int s, bool right, float *x, float *y)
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

float Focus::srcStripPush(int s)
{
	return STRIP_PUSH[(s < 0 ? 0 : s >= NUM_SRC ? NUM_SRC - 1 : s) / 4];
}

/* The left stick as a D-pad direction (STICK_*), with each source's own hysteresis */
static int stickDpad(int s)
{
	static int held[Focus::NUM_SRC];
	float x, y;
	if (!Focus::srcStick(s, false, &x, &y))
		return held[s] = 0;
	return stickDirection(x, y, &held[s]);
}

bool Focus::srcHeld(int s, SrcKeys &k)
{
	const int i = s & 3;
	Input &in = Input::getInstance();

	k.prev = k.next = k.sort = k.trig = 0;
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
		k.trig = WPAD_CLASSIC_BUTTON_FULL_L | WPAD_CLASSIC_BUTTON_FULL_R;	/* - and + are not triggers */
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
	if (s < SRC_WII || s >= SRC_WUPC)
		k.trig = k.prev | k.next;	/* every other family's Turn keys are its shoulder triggers (L / R, ZL / ZR) */
	/* The stick in this family's D-pad bits (a Nunchuk's in the Wii Remote's, a Classic's in its own) */
	k.cur |= stickBits(stickDpad(s), k.up, k.down, k.left, k.right);
	return true;
}

Focus::Focus()
		: pointerSrc(-1),
		  actionSrc(-1),
		  padShown(false),
		  pressed(false),
		  frameSwitch(true),
		  clearInput(true),
		  freezeAction(false),
		  buttonsPressed(0),
		  focusList(0),
		  shared(true),
		  joinTarget(0),
		  joinLit(false),
		  lastSource(-1),
		  primaryFocusOwner(0),
		  secondaryFocusOwner(0),
		  returnFocus(0),
		  actionOwner(0),
		  actionBack(false),
		  listRepeat(false),
		  repDir(0),
		  repStart(0),
		  repNext(0)
{
	turnNow = 0;
	turnTrig = false;
	padTurn = 0;
	sortNow = false;
	for (int s=0; s<NUM_SRC; s++) {
		prevKeys[s] = 0;
		pageHeld[s] = 0;
		srcOwner[s] = 0;
		srcShown[s] = false;
	}
}

Focus::~Focus()
{
}

/* One focus for all controllers: while a list is on screen (it calls setListRepeat every frame it
 * is drawn), on a frame that asks for it (message boxes, the pages with a pointer or capture of
 * their own), and with no frame at all. Every other page gives each controller its own. */
bool Focus::sharedNow() const
{
	return !currentFrame || currentFrame->sharedFocus() || listRepeat;
}

void Focus::hideAll()
{
	for (int s=0; s<NUM_SRC; s++) {
		if (srcOwner[s]) srcOwner[s]->setFocus(false);
		srcOwner[s] = NULL;
		srcShown[s] = false;
	}
}

/* A component is lit when any controller's focus is on it */
void Focus::relight()
{
	for (int s=0; s<NUM_SRC; s++)
		if (srcShown[s] && srcOwner[s]) srcOwner[s]->setFocus(true);
}

bool Focus::pointAt(int source, Component* button)
{
	if (sharedNow() || frameSwitch || !button)
		return false;
	if (srcShown[source] && srcOwner[source] == button)
		return true;
	if (srcOwner[source]) srcOwner[source]->setFocus(false);
	srcOwner[source] = button;
	srcShown[source] = true;
	relight();
	return true;
}

void Focus::updateFocus()
{
	const bool nowShared = sharedNow();

	if (frameSwitch)
	{
		shared = nowShared;
		padShown = false;
		hideAll();
		if(primaryFocusOwner) primaryFocusOwner->setFocus(false);
		joinTarget = NULL;
		joinLit = false;
		if (currentFrame)
		{
			/* A Back returns to the button the screen was left by, if it is still shown and can
			 * take focus. Otherwise the frame's default, as on any other switch. */
			joinLit = returnFocus && currentFrame->has(returnFocus) &&
				(returnFocus->getType() != Component::TYPE_BUTTON ||
				 static_cast<Button*>(returnFocus)->canTakeFocus());
			joinTarget = joinLit ? returnFocus : currentFrame->getDefaultFocus();
		}
		/* Shared: the one focus starts there. Per controller: each one's first press puts its
		 * focus there. */
		primaryFocusOwner = shared ? joinTarget : NULL;
		if (shared && joinLit) primaryFocusOwner->setFocus(true);
		returnFocus = NULL;
		frameSwitch = false;
		/* The controller that pressed last keeps its marker, on the new page's default button (or
		 * the one a Back returns to), whether its own press changed the page or code did later
		 * (a deferred switch). The others stay hidden until they move. */
		const int carry = mark_carry_source(lastSource, shared, joinTarget != NULL);
#ifdef PERF_PROF
		SysPrintf("FC last=%d shared=%d carry=%d\n", lastSource, shared ? 1 : 0, carry);   /* the seat carry, for the focus probes */
#endif
		if (carry >= 0)
		{
			srcOwner[carry] = joinTarget;
			srcShown[carry] = true;
		}
	}
	else if (nowShared != shared)
	{
		shared = nowShared;
		hideAll();
		if (shared)
		{
			primaryFocusOwner = joinTarget;
			if (joinLit && primaryFocusOwner) primaryFocusOwner->setFocus(true);
		}
		else
		{
			if (primaryFocusOwner) primaryFocusOwner->setFocus(false);
			primaryFocusOwner = NULL;
		}
	}

	if(clearInput)
	{
		forEachSource([this](int s, const SrcKeys &k) { prevKeys[s] = k.cur; });
		clearInput = false;
	}

	if (!shared) relight();

	int repHeld = 0;
	bool changed = false;
	SrcKeys k;
	for (int s=0; s<NUM_SRC; s++)
	{
		if (!srcHeld(s, k)) continue;
		if (!repHeld)
		{	/* Up or Down held on this controller */
			const u32 g = k.cur & k.mask;
			repHeld = g == k.up ? DIRECTION_UP : g == k.down ? DIRECTION_DOWN : 0;
		}
		if (k.cur == prevKeys[s]) continue;
		u32 down = (k.cur ^ prevKeys[s]) & k.cur;
		prevKeys[s] = k.cur;
#ifdef HW_RVL
		if (shared && s == pointerSrc)
			down &= ~(u32)(WPAD_BUTTON_A | WPAD_BUTTON_B);   /* the Cursor runs the pointing remote's own A and B */
#endif
		if (changed) continue;		/* the page changed: a press in the same frame was not meant for the new page, dropped */

		const u32 d = down & k.mask;
		int focusDirection = d == k.left ? DIRECTION_LEFT : d == k.right ? DIRECTION_RIGHT :
			d == k.down ? DIRECTION_DOWN : d == k.up ? DIRECTION_UP : DIRECTION_NONE;
		int buttonsDown = 0;
		if (down & k.a) buttonsDown |= ACTION_SELECT;
		if (down & k.b) buttonsDown |= ACTION_BACK;
#ifdef PERF_PROF
		if (!freezeAction && (focusDirection != DIRECTION_NONE || (buttonsDown & ACTION_SELECT)))
			SysPrintf("KD src=%d dir=%d sel=%d shown=%d on=\"%s\"\n", s, focusDirection, (buttonsDown & ACTION_SELECT) ? 1 : 0, srcShown[s] ? 1 : 0,
				srcOwner[s] && srcOwner[s]->getType() == Component::TYPE_BUTTON ? static_cast<Button*>(srcOwner[s])->getText() : "-");
#endif
		if (freezeAction)
		{
			focusDirection = DIRECTION_NONE;
			buttonsDown = 0;
		}
		else if (focusDirection != DIRECTION_NONE || buttonsDown)
			lastSource = s;

		if (shared)
		{
			/* a pad's press while a remote is aimed: the one focus is hidden then (setPointer), and a hidden button takes no press:
			 * it shows again, and stays shown until the pointer presses (setPointer) */
			if (focusDirection != DIRECTION_NONE || buttonsDown) padShown = true;
			if (primaryFocusOwner && padShown) primaryFocusOwner->setFocus(true);
			primaryFocusOwner = pressOn(primaryFocusOwner, focusDirection, buttonsDown, s);
		}
		else if (!freezeAction && down && !srcShown[s] && (buttonsDown & ACTION_BACK))
		{
			/* B is Back on every page, from a controller that has not joined yet and on a page with nothing to
			 * focus: the frame's own Back (a first press otherwise only joins; a page of readouts has no join target) */
			pressOn(NULL, DIRECTION_NONE, ACTION_BACK, s);
		}
		else if (!freezeAction && down && (srcShown[s] || joinTarget))
		{
			/* Any controller's first press only joins: its focus appears on the page's default button. */
			if (!srcShown[s])
			{
				srcOwner[s] = joinTarget;
				srcShown[s] = true;
				relight();
				continue;
			}
			Component* owner = srcOwner[s];
			for (int t=0; t<NUM_SRC; t++)		/* only this one is lit while it presses */
				if (srcOwner[t]) srcOwner[t]->setFocus(false);
			owner->setFocus(true);
			Component* result = pressOn(owner, focusDirection, buttonsDown, s);
			if (result) srcOwner[s] = result;
			relight();
		}
		if (frameSwitch)
		{
			changed = true;
			hideAll();
		}
	}

	/* The page keys (Turn and sort), once a frame for every page: their own edge state, so a press is seen once
	 * whichever page reads it (MENU_PLAN 1.7). Gui::draw hands Turn to the focused frame. */
	{
		/* KEY_PREV / KEY_NEXT: the Turn keys that are no trigger (a Wii Remote's - / +); KEY_TPREV / KEY_TNEXT the
		 * triggers (SrcKeys::trig), apart so turnByTrigger can tell them */
		enum { KEY_PREV = 1, KEY_NEXT = 2, KEY_SORT = 4, KEY_TPREV = 8, KEY_TNEXT = 16 };
		int press = 0;
		forEachSource([&](int s, const SrcKeys &k) {
			const u32 p = k.cur & k.prev, n = k.cur & k.next;
			const u32 held = (p & ~k.trig ? KEY_PREV : 0) | (n & ~k.trig ? KEY_NEXT : 0) |
			                 (p & k.trig ? KEY_TPREV : 0) | (n & k.trig ? KEY_TNEXT : 0) |
			                 (k.cur & k.sort ? KEY_SORT : 0);
			press |= held & ~pageHeld[s];
			pageHeld[s] = held;
		});
		press |= padTurn < 0 ? KEY_PREV : padTurn > 0 ? KEY_NEXT : 0;	/* an explorer row's Left / Right (pressTurn) */
		padTurn = 0;
		if (freezeAction)
			press = 0;
		const int turnKeys = (press | press >> 3) & (KEY_PREV | KEY_NEXT);
		turnNow = turnKeys == KEY_PREV ? -1 : turnKeys == KEY_NEXT ? 1 : 0;
		turnTrig = turnNow != 0 && !(press & (KEY_PREV | KEY_NEXT));
		sortNow = (press & KEY_SORT) != 0;
	}

	/* Hold-to-repeat for Up and Down, only while a list is on screen. The press itself was handled
	 * above; this adds the repeats (timing: engine::repeatInterval in ListRepeat.h). */
	u32 now;			/* the time base's low 32 bits (wraps in 70 s: only differences are used) */
	asm volatile("mftb %0" : "=r"(now));
	if (!shared || !listRepeat || freezeAction || !repHeld)
		repDir = 0;
	else if (repHeld != repDir)
	{
		repDir = repHeld;
		repStart = now;
		repNext = now + engine::REPEAT_DELAY_MS * TB_TIMER_CLOCK;
	}
	else if ((s32)(now - repNext) >= 0)
	{
		const int held = (int)((now - repStart) / TB_TIMER_CLOCK);
		repNext = now + engine::repeatInterval(held) * TB_TIMER_CLOCK;
		primaryFocusOwner = pressOn(primaryFocusOwner, repDir, 0);
	}
	listRepeat = false;
#ifdef PERF_PROF   /* the shared focus, with a remote aimed, as the frame is drawn: each change (scripts/menu_back_real.py --pb shared_pad_focus) */
	static int lastShown = -1;
	const int shownNow = shared && pointerSrc >= 0 && primaryFocusOwner ? (primaryFocusOwner->getFocus() ? 1 : 0) : -1;
	if (shownNow != lastShown && shownNow >= 0) SysPrintf("FS shown=%d\n", shownNow);
	lastShown = shownNow;
#endif
}

/* A small icon in front of a tile's label (none yet: drawTile takes NULL) */
struct MarkIcon
{
	int w;
	void (*draw)(Graphics &gfx, int x, int y, int h, GXColor ink);
};

#define TILE_H      16		/* 640x480 menu pixels */
#define TILE_PAD    4
#define TILE_SCALE  0.8f
#define TILE_ABOVE  7		/* how far the tile reaches above the button's top edge */

static void tileBox(Graphics &gfx, int x, int y, int w, int h, GXColor c)
{
	gfx.setColor(c);
	gfx.fillRect(x, y, w, h);
}

/* The state the boxes need. The label's drawInit changes it (projection, vertex setup), so it is set
 * again before every tile: the second tile of a frame lost its box (2026-11-15). */
static void boxState(Graphics &gfx)
{
	gfx.enableBlending(true);
	gfx.setTEV(GX_PASSCLR);
	gfx.setDepth(-10.0f);
	gfx.newModelView();
	gfx.loadModelView();
	gfx.loadOrthographic();
}

/* The tile of a marker: a colored box with a 1 px dark outline and the label, and room for the icon.
 * right is its RIGHT edge, y its top. Returns its width. */
static int drawTile(Graphics &gfx, int right, int y, const MarkColor &mc, char *label, const MarkIcon *icon)
{
	boxState(gfx);
	IplFont &font = IplFont::getInstance();
	const int iw = icon ? icon->w + 1 : 0;
	const int w = font.getStringWidth(label, TILE_SCALE) + 2 * TILE_PAD + iw;
	const int x = right - w;
	const GXColor edge = MC_MARK_INK;
	const GXColor fill = {mc.r, mc.g, mc.b, 255};
	const GXColor ink = mc.dark ? MC_MARK_INK : MC_WHITE;

	tileBox(gfx, x, y, w, TILE_H, edge);
	tileBox(gfx, x + 1, y + 1, w - 2, TILE_H - 2, fill);
	if (icon && icon->draw)
		icon->draw(gfx, x + TILE_PAD, y, TILE_H, ink);
	font.drawInit(ink);
	font.drawString(x + TILE_PAD + iw + (w - 2 * TILE_PAD - iw) / 2, y + TILE_H / 2, label, TILE_SCALE, true);
	return w;
}

int Focus::seatOf(int source, char label[4])
{
	const int kind = source < SRC_WII ? MARK_GC : source < SRC_WUPC ? MARK_WII : source < SRC_HID ? MARK_WUPC :
		source < SRC_DRC ? MARK_HID : MARK_DRC;
	return pad_menu_seat(kind, source & 3, label);
}

int Focus::drawSeatTile(Graphics &gfx, int right, int y, int player, char *label)
{
	if (player < 0 || player >= MARK_COLORS) player = 0;
	return drawTile(gfx, right, y, markColors[player], label, NULL);
}

/* The corner tiles: each button with at least one focus gets one tile per controller at its
 * top-right corner, half above the top edge, chained leftward from the highest player to the
 * lowest, 1 px apart. (The buttons light themselves: Button::draw reads getFocus().) */
void Focus::drawMarks(Graphics &gfx)
{
	if (shared || !currentFrame) return;

	Component *done[NUM_SRC];
	int ndone = 0;
	for (int s=0; s<NUM_SRC; s++)
	{
		Component *c = srcOwner[s];
		if (!srcShown[s] || !c || c->getType() != Component::TYPE_BUTTON || !c->isVisible())
			continue;
		bool seen = false;
		for (int j=0; j<ndone; j++) seen |= done[j] == c;
		if (seen) continue;
		done[ndone++] = c;

		struct Mark { int player, src; char label[4]; } mark[NUM_SRC];
		int n = 0;
		for (int t=0; t<NUM_SRC; t++)
		{
			if (!srcShown[t] || srcOwner[t] != c) continue;
			mark[n].src = t;
			mark[n].player = seatOf(t, mark[n].label);
			n++;
		}
		for (int a = 1; a < n; a++)		/* by player number (no seat first), then by source */
			for (int j = a; j > 0 && (mark[j-1].player > mark[j].player ||
			     (mark[j-1].player == mark[j].player && mark[j-1].src > mark[j].src)); j--)
			{
				const Mark tmp = mark[j-1];
				mark[j-1] = mark[j];
				mark[j] = tmp;
			}
		Button *b = static_cast<Button*>(c);
		int right = (int)(b->getX() + b->getWidth()) - 3;
		const int y = (int)b->getY() - TILE_ABOVE;
		for (int j = n - 1; j >= 0; j--)
			right -= drawTile(gfx, right, y, markColors[mark[j].player], mark[j].label, NULL) + 1;
	}
}

/* Runs a press on target. NULL means the frame itself (its Back func). */
Component* Focus::pressOn(Component* target, int direction, int buttons, int source)
{
	if (!target && !currentFrame)
		return NULL;
	bool prevBack = actionBack;
	Component* prevOwner = actionOwner;
	const int prevSrc = actionSrc;
	actionSrc = source;
	if (buttons && direction == DIRECTION_NONE && source >= 0 && source == pointerSrc) padShown = false;   /* the pointer's own press */
#ifdef PERF_PROF   /* every B a controller delivers, once, from the pointer or a pad (the page it changes is the EF line, MenuContext.cpp): scripts/menu_back_real.py */
	if ((buttons & ACTION_BACK) && source >= 0)
		SysPrintf("BD src=%d shown=%d shared=%d ptr=%d\n", source, srcShown[source] ? 1 : 0, shared ? 1 : 0, shared && source == pointerSrc ? 1 : 0);
#endif
	actionBack = (buttons & ACTION_BACK) != 0;
	actionOwner = target;
	Component* result = target ? target->updateFocus(direction, buttons)
		: currentFrame->updateFocus(direction, buttons);
	actionBack = prevBack;
	actionOwner = prevOwner;
	actionSrc = prevSrc;
	return result;
}

bool Focus::actionIsBack() const
{
	return actionBack;
}

Component* Focus::actionTarget() const
{
	return actionOwner;
}

void Focus::setReturnFocus(Component* component)
{
	returnFocus = component;
}

void Focus::addComponent(Component* component)
{
	focusList.push_back(component);
}

void Focus::removeComponent(Component* component)
{
	ComponentList::iterator iter = std::find(focusList.begin(), focusList.end(),component);
	if(iter != focusList.end())
	{
		focusList.erase(iter);
	}
}

Frame* Focus::getCurrentFrame()
{
	return currentFrame;
}

void Focus::setCurrentFrame(Frame* frame)
{
	currentFrame = frame;
	frameSwitch = true;
	Input::getInstance().clearInputData();
}

void Focus::setPointer(int source)
{
	pointerSrc = source;
	if (primaryFocusOwner) primaryFocusOwner->setFocus(source < 0 || padShown);   /* the focus ring hides while a pointer is aimed, unless a pad pressed since the pointer did */
}

void Focus::clearInputData()
{
	clearInput = true;
}

void Focus::clearPrimaryFocus()
{
	if(primaryFocusOwner) primaryFocusOwner->setFocus(false);
	primaryFocusOwner = NULL;
	frameSwitch = true;
}

void Focus::setFreezeAction(bool freeze)
{
	freezeAction = freeze;
}

} //namespace menu
