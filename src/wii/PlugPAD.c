/**
 * WiiSX - PlugPAD.c
 * Copyright (C) 2007, 2008, 2009 Mike Slegeir
 * Copyright (C) 2007, 2008, 2009, 2010 sepp256
 * Copyright (C) 2007, 2008, 2009 emu_kidid
 *
 * Basic Analog PAD plugin for WiiSX
 *
 * WiiSX homepage: http://www.emulatemii.com
 * email address: tehpola@gmail.com
 *                sepp256@gmail.com
 *                emukidid@gmail.com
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

#include <gccore.h>
#include <stdint.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdarg.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>
#include <ogc/pad.h>
#include "../core/plugins.h"
#include "../core/psxcommon.h"
#include "../core/psemu_plugin_defs.h"
#include "gc_input/controller.h"
#include "gc_input/menu_open.h"
#include "hbc_home.h"
#include "../ui/libgui/FocusMarks.h"
#ifdef PERF_PROF
#include "perf_prof.h"   /* perf_tty */
#endif
#include "wiiSXconfig.h"
#include "PadSSSPSX.h"

PadDataS lastport1;
PadDataS lastport2;

extern void SysPrintf(char *fmt, ...);
extern volatile int stop;
extern volatile int stop_menu;   /* GamecubeMain.cpp: this stop is for the menu (go() menu_stop_wait) */
extern u32 frame_counter;        /* psxcounters.c: +1 per vblank */

/* Controller type, later do this by a Variable in the GUI */
//extern char controllerType = 0; // 0 = standard, 1 = analog (analog fails on old games)
long  PadFlags = 0;

virtualControllers_t virtualControllers[NUM_VIRTUAL_CONTROLLERS];

controller_t* controller_ts[num_controller_t] =
#if defined(WII) && !defined(NO_BT)
	{ &controller_GC, &controller_Classic,
	  &controller_WiimoteNunchuk,
	  &controller_Wiimote,
	  &controller_WiiUPro,
	  &controller_WiiUGamepad,
	  &controller_HidGC,
	 };
#else
	{ &controller_GC,
	 };
#endif

// Use to invoke func on the mapped controller with args
#define DO_CONTROL(Control,func,args...) \
	virtualControllers[Control].control->func( \
		virtualControllers[Control].number, ## args)

#ifdef HW_RVL
#include <wiiuse/wpad.h>
#include <wupc/wupc.h>
#include <wiidrc/wiidrc.h>

void wpad_scan_if_needed(void){
	if(!wpadNeedScan) return;
	WUPC_UpdateButtonStats();
	WiiDRC_ScanPads();
	WPAD_ScanPads();
	wpadNeedScan = 0;
}

/* The extension of Wii Remote chan whose data the last scan holds: WPAD_EXP_NONE, _NUNCHUK, _CLASSIC or one that no
 * driver reads, or -1 when no remote answers or the extension has sent nothing yet. For some reports after a plug,
 * libogc already names the new extension, but WPAD_Data still has the bytes of the one before: the shoulders of a Classic
 * Controller were read from a Nunchuk's data, and the game got an R1 press nobody made (#116; seen 2026-12-27 in wm_swap: probe Classic,
 * exp.type still Nunchuk, and its bytes read as a Classic had the R bit set). */
int wpad_extension(int chan){
	const WPADData *d = WPAD_Data(chan);
	u32 type;
	if (WPAD_Probe(chan, &type) != WPAD_ERR_NONE)
		return -1;
	if (type != WPAD_EXP_NONE && (d->exp.type != type || !(d->data_present & WPAD_DATA_EXPANSION)))
		return -1;
	return type;
}

/* Every vblank of a running game, after the scan: a seat that a Wii Remote plays (a port, a multitap slot, a Co-Op
 * player) takes the driver of what is plugged into the remote now, as the next assignment would. UpdateState did
 * it for a Nunchuk and a Classic Controller that change places only: a plain remote that got one, and one that
 * was pulled out, read as a pad at rest until the next game (#115, 2026-12-27). While the remote is gone or the
 * extension starts up, the seat keeps its driver, which then reads nothing. */
void wpad_seats_follow(void){
	int wv;
	for (wv = 0; wv < NUM_VIRTUAL_CONTROLLERS; wv++) {
		const virtualControllers_t *vc = &virtualControllers[wv];
		controller_t *c = vc->control;
		if (!vc->inUse || (c != &controller_Wiimote && c != &controller_WiimoteNunchuk && c != &controller_Classic))
			continue;
		switch (wpad_extension(vc->number)) {
		case WPAD_EXP_NONE:    c = &controller_Wiimote; break;
		case WPAD_EXP_NUNCHUK: c = &controller_WiimoteNunchuk; break;
		case WPAD_EXP_CLASSIC: c = &controller_Classic; break;
		}
		if (c != vc->control)
			assign_controller(wv, c, vc->number);
	}
}
#endif

/* The manual assignment (PadAutoAssign off): port i takes controller padAssign[i] of the
 * family padType[i] names, if that controller answers. Returns the driver it assigned, or
 * NULL, when the port keeps what it had (a manual port is never unassigned here).
 *
 * The menu's status bar calls this on every frame it draws, and that used to be the only
 * place a manual port was filled. An autoboot draws the menu once, just after power-on, and
 * a GameCube pad that had not answered its first scan yet left the first game with nothing
 * in port 1 -- while a second game in the same boot found the pad. go() calls it too. */
controller_t *manual_assign_port(int i)
{
	return assign_port_as(i, padType[i], padAssign[i]);
}

/* Virtual controller wv takes controller w of family `ptype` (PADTYPE_*), if it answers:
 * a port or multitap slot through manual_assign_port(), a Co-Op player through coop.c. */
controller_t *assign_port_as(int i, int ptype, int w)
{
	controller_t *type = NULL;

	if (w < 0 || w > 3)
		return NULL;
	switch (ptype) {
	case PADTYPE_GAMECUBE:
		controller_GC.refreshAvailable();   /* PAD_ScanPads when one is due */
		controller_GC.available[w] = (gc_connected & (1 << w)) ? 1 : 0;
		if (controller_GC.available[w])
			type = &controller_GC;
		break;
#if defined(HW_RVL) && defined(WII) && !defined(NO_BT)
	case PADTYPE_HID: {
		extern volatile s32 hidControllerConnected;   /* src/wii/HidController/KernelHID.c */
		if (hidControllerConnected)
			type = &controller_HidGC;
		break;
	}
	case PADTYPE_WII: {
		u32 exp;
		s32 err = WPAD_Probe(w, &exp);
		controller_Classic.available[w] = (err == WPAD_ERR_NONE && exp == WPAD_EXP_CLASSIC) ? 1 : 0;
		controller_WiimoteNunchuk.available[w] = (err == WPAD_ERR_NONE && exp == WPAD_EXP_NUNCHUK) ? 1 : 0;
		controller_Wiimote.available[w] = (err == WPAD_ERR_NONE && exp == WPAD_EXP_NONE) ? 1 : 0;
		controller_WiiUPro.available[w] = (WUPC_Data(w) != NULL) ? 1 : 0;
		controller_WiiUGamepad.available[w] = (w == 0 && WiiDRC_Inited() && WiiDRC_Connected()) ? 1 : 0;
		if (controller_Classic.available[w])             type = &controller_Classic;
		else if (controller_WiiUPro.available[w])        type = &controller_WiiUPro;
		else if (controller_WiiUGamepad.available[w])    type = &controller_WiiUGamepad;
		else if (controller_WiimoteNunchuk.available[w]) type = &controller_WiimoteNunchuk;
		else if (controller_Wiimote.available[w])        type = &controller_Wiimote;
		break;
	}
#endif
	default:
		break;
	}
	if (type)
		assign_controller(i, type, w);
	return type;
}

/* Is controller chan of driver c connected to the Wii now? For a driver on a Wii Remote the remote decides,
 * not its extension: a Nunchuk or Classic Controller that is pulled out or swapped leaves the player with a
 * controller, and a remote whose extension is still starting up answers "not ready", not "no controller".
 * As fresh as the last scan; pad_menu_poll scans every family once a vblank. */
int controller_there(const controller_t *c, int chan)
{
	if (chan < 0 || chan > 3)
		return 0;
#if defined(HW_RVL) && defined(WII) && !defined(NO_BT)
	if (c == &controller_HidGC) {
		extern volatile s32 hidControllerConnected;   /* src/wii/HidController/KernelHID.c */
		return hidControllerConnected != 0;
	}
	if (c == &controller_WiiUPro)
		return WUPC_Data(chan) != NULL;
	if (c == &controller_WiiUGamepad)
		return WiiDRC_Inited() && WiiDRC_Connected();
	if (c != &controller_GC)
		return WPAD_Probe(chan, NULL) != WPAD_ERR_NO_CONTROLLER;
#endif
	return (gc_connected >> chan) & 1;
}

/* Every port the manual assignment uses: 1 and 2, or a multitap's four slots in their place.
 * One whose type is None, or whose controller does not answer, gives its controller up: a
 * chain game that set a slot to None, or to a pad that is not there (PadTest DX's matrix), kept
 * the controller an earlier game had assigned there. */
void manual_assign_controllers(void)
{
	int i;
	for (i = 0; i < 10; i++) {
		if (seat_is_tap(i) && padType[seat_port(i)] != PADTYPE_MULTITAP) continue;
		if (padType[i] == PADTYPE_NONE || (i < 2 && (padType[i] == PADTYPE_MULTITAP || padType[i] == PADTYPE_COOP))) {
			if (virtualControllers[i].inUse)
				unassign_controller(i);
			if (i < 2 && padType[i] == PADTYPE_COOP)
				coop_assign_port(i);
			continue;
		}
		if (!manual_assign_port(i) && virtualControllers[i].inUse)
			unassign_controller(i);   /* its pad is gone: do not keep the last game's */
	}
}

/* A PlayStation port (0 or 1) becomes `type` (PADTYPE_*), as the Configure Input menu sets
 * it, also while a game runs. A multitap whose slots are all None gets GameCube pads 1..4
 * in slots A..D; leaving Multitap frees the four slots, which used to stay assigned. */
/* Vblanks left during which a port answers as empty (sio.c): a new device on a port, while
 * a game runs, comes after a moment with nothing plugged in, as a real swap does. Crash Bash
 * read a multitap that became a GameCube pad as a multitap still, and took no more input;
 * games look for their controllers again when one goes away. */
unsigned char pad_unplug[2];
#define PAD_UNPLUG_VBLANKS 30

/* The analog source (an index into the device's analog_sources) of one stick of the pad on
 * seat 0..9, as the Configure Input menu sets it. Ignored for an empty seat or a bad index. */
void set_port_analog(int seat, int right, int index)
{
	virtualControllers_t *vc = &virtualControllers[seat];

	if (seat < 0 || seat >= 10 || !vc->inUse || !vc->control || !vc->config ||
	    index < 0 || index >= vc->control->num_analog_sources)
		return;
	if (right)
		vc->config->analogR = vc->control->analog_sources + index;
	else
		vc->config->analogL = vc->control->analog_sources + index;
}

void set_port_type(int port, int type)
{
	int first = seat_base(port), j;

	if (type != padType[port])
		pad_unplug[port] = PAD_UNPLUG_VBLANKS;

	if (padType[port] == PADTYPE_MULTITAP && type != PADTYPE_MULTITAP)
		for (j = first; j < first + 4; j++)
			unassign_controller(j);
	if (padType[port] == PADTYPE_COOP && type != PADTYPE_COOP)
		coop_unassign_port(port);
	padType[port] = type;
	if (type == PADTYPE_COOP) {
		unassign_controller(port);
		coop_assign_port(port);
	}
	else if (type == PADTYPE_MULTITAP) {
		unassign_controller(port);
		for (j = first; j < first + 4 && padType[j] == PADTYPE_NONE; j++)
			;
		if (j == first + 4)
			for (j = 0; j < 4; j++) {
				padType[first + j] = PADTYPE_GAMECUBE;
				padAssign[first + j] = (char)j;
			}
		for (j = first; j < first + 4; j++)
			if (!(padType[j] && manual_assign_port(j)))
				unassign_controller(j);
	}
	else if (!(type && manual_assign_port(port)))
		unassign_controller(port);
}

void control_info_init(void){
	/* Call once during emulator start, before anything else reads a GameCube pad: sets up libogc's pad
	 * driver and auto assigns the controllers. The assignment scans the pads, and a scan before PAD_Init
	 * switches a pad on while the driver has no function to decode it: the next read of that pad jumped
	 * to 0 (issue #72). */
	PAD_Init();
	init_controller_ts();
	auto_assign_controllers();
}

/* The game stops (the menu, a game switch): every motor stops, multitap and Co-Op ones too,
 * and the Wii Remotes show their own player number again. resumeInput: the game goes on,
 * each remote shows the PlayStation player it plays. */
extern void pad_rumble_stop(void);   /* PadSSSPSX.c */
#if defined(WII) && !defined(NO_BT)
extern void wpad_leds_mode(int game);   /* gc_input/controller-WiimoteNunchuk.c */
#else
#define wpad_leds_mode(game) ((void)0)
#endif

void pauseInput(void){
	int i;
	pad_rumble_stop();
	for(i=0; i<2; ++i)
		if(virtualControllers[i].inUse) DO_CONTROL(i, pause);
	wpad_leds_mode(0);
#ifdef HW_RVL
	hbc_home_game_stopped();   /* the Home that stopped the game does not open HBC's overlay too */
#endif
}

static unsigned menu_prev;      /* pad_menu_poll: the controllers holding their menu button at the last poll */
static int menu_rearm = 1;      /* the game goes on: the next poll only takes note of what is held */

void resumeInput(void){
	int i;
	for(i=0; i<2; ++i)
		if(virtualControllers[i].inUse) DO_CONTROL(i, resume);
	wpad_leds_mode(1);
	menu_rearm = 1;
}

int pad_probing;

int pad_menu_combo_held(void){
	BUTTONS keys;
	int i, held = 0;
	pad_probing = 1;
	for(i=0; i<2; ++i)
		if(virtualControllers[i].inUse && virtualControllers[i].control &&
		   DO_CONTROL(i, GetKeys, &keys, virtualControllers[i].config) == 1)
			held = 1;
	pad_probing = 0;
	return held;
}

/* ---- The menu from every connected controller (gc_input/menu_open.h has the rules) ----
 *
 * A seated controller opened the menu only when the game read its seat (PadSSSPSX.c UpdateState):
 * a controller on no seat, a seat the game does not read (port 2 in a one-player game, a multitap slot
 * in a game without multitap) and every controller while the game read no pad at all (a load, a game
 * that hung) could not, and the only way out was the console's Reset button. This reads each
 * controller the Wii has, once per emulated vblank, through its own driver and mapping. */

/* Is physical controller chan of driver c on a seat (a port, a multitap slot, a Co-Op player)? */
static int pad_seated(const controller_t *c, int chan)
{
	int wv;
	for (wv = 0; wv < NUM_VIRTUAL_CONTROLLERS; wv++)
		if (virtualControllers[wv].inUse && virtualControllers[wv].control == c &&
		    virtualControllers[wv].number == chan)
			return 1;
	return 0;
}

/* Is controller chan of driver c holding its menu combination, or its Home (home: the driver's Home
 * entry, NULL for a pad without one) where Home counts? Read through the driver's GetKeys with a copy of
 * its mapping whose fast-forward entry is Home, or None: GetKeys returns 1 for the menu combination and
 * 2 for that entry. pad_probing keeps the screenshot and ANALOG combinations out of it. */
static int pad_menu_pressed(controller_t *c, int chan, button_t *home)
{
	static button_t none = { 0, ~0u, "None" };
	controller_config_t cfg = c->config[chan];
	BUTTONS keys;

	cfg.fastf = &none;
	if (home) {
		const controller_config_t *m = &c->config[chan];
#define MASK(e) ((e) ? (unsigned)(e)->mask : ~0u)
		const unsigned masks[] = {
			MASK(m->SQU), MASK(m->CRO), MASK(m->CIR), MASK(m->TRI), MASK(m->R1), MASK(m->L1),
			MASK(m->R2), MASK(m->L2), MASK(m->R3), MASK(m->L3), MASK(m->DL), MASK(m->DR),
			MASK(m->DU), MASK(m->DD), MASK(m->START), MASK(m->SELECT), MASK(m->fastf) };
#undef MASK
		if (menu_home_counts(pad_seated(c, chan), menu_home_mapped(masks, sizeof masks / sizeof masks[0], home->mask)))
			cfg.fastf = home;
	}
	return c->GetKeys(chan, &keys, &cfg) != 0;
}

/* Every connected controller holding its menu button now: a MENU_BIT_* mask */
static unsigned pad_menu_mask(void)
{
	unsigned now = 0;
	int w;

	for (w = 0; w < 4; w++)   /* GetKeys answers 0 for a pad that is not there */
		if (pad_menu_pressed(&controller_GC, w, NULL))
			now |= MENU_BIT_GC(w);
#if defined(HW_RVL) && defined(WII) && !defined(NO_BT)
	{
		extern volatile s32 hidControllerConnected;   /* src/wii/HidController/KernelHID.c */
		static button_t home_wm   = { 0, WPAD_BUTTON_HOME,         "Home" };
		static button_t home_cc   = { 0, CLASSIC_CTRL_BUTTON_HOME, "Home" };
		static button_t home_wupc = { 0, WPAD_CLASSIC_BUTTON_HOME, "Home" };
		static button_t home_drc  = { 0, WIIDRC_BUTTON_HOME,       "Home" };

		wpad_scan_if_needed();
		for (w = 0; w < 4; w++) {
			u32 exp;
			int on = 0;
			if (WPAD_Probe(w, &exp) == WPAD_ERR_NONE) {
				if (exp == WPAD_EXP_NONE)
					on = pad_menu_pressed(&controller_Wiimote, w, &home_wm);
				else if (exp == WPAD_EXP_NUNCHUK)
					on = pad_menu_pressed(&controller_WiimoteNunchuk, w, &home_wm);
				else if (exp == WPAD_EXP_CLASSIC)   /* the Classic driver does not see the remote's own Home */
					on = pad_menu_pressed(&controller_Classic, w, &home_cc) ||
					     (WPAD_ButtonsHeld(w) & WPAD_BUTTON_HOME);
				else   /* an extension no driver reads: the remote's Home */
					on = (WPAD_ButtonsHeld(w) & WPAD_BUTTON_HOME) != 0;
			}
			if (on)
				now |= MENU_BIT_WPAD(w);
			if (WUPC_Data(w) && pad_menu_pressed(&controller_WiiUPro, w, &home_wupc))
				now |= MENU_BIT_WUPC(w);
		}
		if (WiiDRC_Inited() && WiiDRC_Connected() && pad_menu_pressed(&controller_WiiUGamepad, 0, &home_drc))
			now |= MENU_BIT_DRC;
		if (hidControllerConnected && pad_menu_pressed(&controller_HidGC, 0, NULL))
			now |= MENU_BIT_HID;
	}
#endif
	return now;
}

/* Every emulated vblank (PadSSSPSX.c pad_vblank): a controller's menu button went down, the game
 * stops for the menu. */
void pad_menu_poll(void)
{
	unsigned now, down;

	pad_probing = 1;
	now = pad_menu_mask();
	pad_probing = 0;
	down = menu_open_down(now, &menu_prev, &menu_rearm);
	if (!down)
		return;
	stop = stop_menu = 1;
#ifdef PERF_PROF
	{   /* tty.log: which controller (MENU_BIT_*: GC 0-3, Wii Remote 4-7, Pro 8-11, GamePad 12, USB 13) */
		char l[80];
		snprintf(l, sizeof l, "menu: opened vbl=%lu by controllers=%04x (gc_input/menu_open.h bits)\n",
		         (unsigned long)frame_counter, down);
		perf_tty(l);
	}
#endif
}

void init_controller_ts(void){
	int i, j;
	for(i=0; i<num_controller_t; ++i){
		controller_ts[i]->refreshAvailable();

		for(j=0; j<4; ++j){
			memcpy(&controller_ts[i]->config[j],
			       &controller_ts[i]->config_default,
			       sizeof(controller_config_t));
			memcpy(&controller_ts[i]->config_slot[j],
			       &controller_ts[i]->config_default,
			       sizeof(controller_config_t));
		}
		memcpy(&controller_ts[i]->config_slot[CONTROLLER_GAME_SLOT],
		       &controller_ts[i]->config_default,
		       sizeof(controller_config_t));
		memcpy(&controller_ts[i]->config_slot[CONTROLLER_DEFAULT_SLOT],
		       &controller_ts[i]->config_default,
		       sizeof(controller_config_t));
	}
}

/* The Wii Remote channel whose pointer is the light gun or mouse of port or multitap slot
 * wv (0..9), or -1: the test PadSSSPSX.c UpdateState makes (src/plugins/gpu/soft/drawGX.c's reticle) */
int pad_gun_chan(int wv)
{
#if defined(WII) && !defined(NO_BT)
	const virtualControllers_t *vc = &virtualControllers[wv];
	if (lightGun && padLightgun[wv] && vc->inUse && vc->number >= 0 && vc->number < 4 &&
	    (vc->control == &controller_Wiimote || vc->control == &controller_WiimoteNunchuk))
		return vc->number;
#endif
	return -1;
}

void assign_controller(int wv, controller_t* type, int wp){
	virtualControllers[wv].control = type;
	virtualControllers[wv].inUse   = 1;
	virtualControllers[wv].number  = wp;
	virtualControllers[wv].config  = &type->config[wp];

	/* The player number its LEDs show (seats.h seat_led, 0..7; a Wii Remote lights seat_led_mask of
	 * it: Co-Op players 5..8 two or three LEDs). The drivers lit LED 1 << wv, which past wv 3 is no
	 * LED at all: multitap slots 1C..2D and Co-Op players went dark. */
	type->assign(wp, seat_led(wv));
}

/* The PlayStation seat the menu's marker of a physical controller shows (libgui/FocusMarks.h):
 * its player number (mark_player: its place in seat order, 1..16) and label ("1", "2",
 * "1A".."2D", a Co-Op player "P1".."P8"), or 0 and "-" when it drives no seat. kind is a MARK_*
 * value, chan its channel (GC pad, Wii Remote, Wii U Pro, HID pad). Every seat has its own
 * number, a Co-Op player too, so two controllers never share a pointer hand (Input::stepDrags).
 * pad_menu_vc: the seat itself (the virtual controller, seats.h), -1 none: the Players board
 * starts a seated controller's mark on that seat's card (Q23). */
int pad_menu_vc(int kind, int chan)
{
	int wv;

	for (wv = 0; wv < NUM_VIRTUAL_CONTROLLERS; wv++) {
		const virtualControllers_t *vc = &virtualControllers[wv];
		const controller_t *c = vc->control;
		int hit = 0;

		if (!vc->inUse || !c || vc->number != chan)
			continue;
		if (kind == MARK_GC)
			hit = c == &controller_GC;
#if defined(WII) && !defined(NO_BT)
		else if (kind == MARK_WII)
			hit = c == &controller_Wiimote || c == &controller_WiimoteNunchuk || c == &controller_Classic;
		else if (kind == MARK_WUPC)
			hit = c == &controller_WiiUPro;
		else if (kind == MARK_HID)
			hit = c == &controller_HidGC;
		else if (kind == MARK_DRC)
			hit = c == &controller_WiiUGamepad;
#endif
		if (hit)
			return wv;
	}
	return -1;
}

int pad_menu_seat(int kind, int chan, char label[4])
{
	const int wv = pad_menu_vc(kind, chan);
	int places0;

	if (wv >= 0) {
		places0 = mark_places(padType[0] == PADTYPE_MULTITAP, padType[0] == PADTYPE_COOP ? coopPlayers[0] : 0);
		if (seat_is_coop(wv)) {
			mark_coop_label(label, seat_coop_player(wv));
			return mark_player(places0, seat_port(wv), seat_coop_player(wv));
		}
		mark_label(label, seat_port(wv), seat_slot(wv), seat_is_tap(wv));
		return mark_player(places0, seat_port(wv), seat_slot(wv));
	}
	label[0] = '-';
	label[1] = 0;
	return 0;
}

void unassign_controller(int wv){
	controller_t* type = virtualControllers[wv].control;

	/* Tell the pad it is no longer a player, so it can put its LEDs back. */
	if(type && virtualControllers[wv].number >= 0)
		type->assign(virtualControllers[wv].number, -1);

	virtualControllers[wv].control = NULL;
	virtualControllers[wv].inUse   = 0;
	virtualControllers[wv].number  = -1;
}

/* 1 = automatic assignment gives port 1 its controller before the multitap on port 2: port 1 is one
 * seat (no multitap, no Co-Op). The multitap's slots then want the GameCube pads after pad 1. */
static int port1_first(void)
{
	return padType[0] != PADTYPE_MULTITAP && padType[0] != PADTYPE_COOP && padType[1] == PADTYPE_MULTITAP;
}

/* Give seat v the first controller that is still free, in the order of controller_ts. used: the
 * controllers that have a seat. */
static void assign_first_free(int v, char used[num_controller_t][4])
{
	int t, w;

	for(t=0; t<num_controller_t; ++t){
		controller_t* type = controller_ts[t];
		type->refreshAvailable();

		// Which controller: the lowest one of this type still free
		for(w=0; w<4 && (!type->available[w] || used[t][w]); ++w);
		// If we've exhausted this type, move on
		if(w == 4) continue;

		assign_controller(v, type, w);
		padType[v] = type->padtype;
		padAssign[v] = w;

		// Don't assign the same controller twice
		used[t][w] = 1;
		return;
	}
	/* No controller for this one: it stays empty, and the next one still gets a turn
	 * (an empty multitap slot used to leave port 2 empty too) */
	unassign_controller(v);
	padType[v] = PADTYPE_NONE;
}

/* Fill the PlayStation's ports from whatever is plugged into the Wii.
 *
 * A port the user set to Multitap has four slots rather than one, and keeps that type:
 * this used to overwrite padType[] with the driver's own type, so a multitap worked only
 * with the assignment set to Manual. The ten virtual controllers are port 1, port 2, then
 * multitap 1 slots A to D, then multitap 2 slots A to D (SETTINGS.md section 6.1). */
void auto_assign_controllers(void)
{
	int i,t,w;
	int slots[10], nslots = 0;
	char used[num_controller_t][4], done[10];
	int gct;   /* controller_GC's place in controller_ts */

//	init_controller_ts();

	memset(used, 0, sizeof(used));
	memset(done, 0, sizeof(done));

	for(i=0; i<2; ++i){
		if(padType[i] == PADTYPE_COOP){
			/* A Co-Op port keeps its own players (coop.c), set by hand */
			if(virtualControllers[i].inUse)
				unassign_controller(i);
			coop_assign_port(i);
			for(w=0; w<COOP_MAX; ++w){   /* their controllers are taken */
				virtualControllers_t *vc = &virtualControllers[COOP_VC(i, w)];
				for(t=0; vc->inUse && t<num_controller_t; ++t)
					if(controller_ts[t] == vc->control && vc->number >= 0 && vc->number < 4)
						used[t][vc->number] = 1;
			}
			continue;
		}
		if(padType[i] == PADTYPE_MULTITAP){
			int s;
			for(s=0; s<4; ++s)
				slots[nslots++] = seat_base(i) + s;
		} else
			slots[nslots++] = i;
	}

	/* Port 1 first. The multitap on port 2 took GameCube pad 1 for its slot A, and port 1 got what was
	 * left: a Wii Remote, or nothing with one pad plugged in (Monty 2026-12-25). */
	if(port1_first()){
		assign_first_free(0, used);
		done[0] = 1;
	}

	/* A multitap's slot A..D is GameCube pad 1..4 when that pad is there, so a player keeps
	 * the same slot whatever answered first. Slots were filled in order with the first
	 * controllers found, and a pad that missed the first scan moved every player along and
	 * could take port 2's pad (2026-10-02, Crash Bash: a "number of players" prompt that
	 * came and went from one boot to the next). When port 1 went first, slots A..C are pads 2..4
	 * and slot D has no pad of its own. */
	for(gct=0; gct<num_controller_t && controller_ts[gct] != &controller_GC; ++gct);
	controller_GC.refreshAvailable();
	for(i=0; i<nslots && gct<num_controller_t; ++i){
		int v = slots[i], s = seat_slot(v) + port1_first();
		if(!seat_is_tap(v) || s > 3 || !controller_GC.available[s] || used[gct][s])
			continue;
		assign_controller(v, &controller_GC, s);
		padType[v] = PADTYPE_GAMECUBE;
		padAssign[v] = s;
		used[gct][s] = 1;
		done[v] = 1;
	}

	// Every seat still without one, in order
	for(i=0; i<nslots; ++i)
		if(!done[slots[i]])
			assign_first_free(slots[i], used);

	/* A port an input script plays (PadWiiSX.c autoinput_active) is a digital pad whatever is
	 * plugged into the Wii: a recording is made with a GameCube pad on each port it uses, and a
	 * replay that left port 2 empty, or gave it to Dolphin's emulated Wiimote, made the game
	 * talk to a different set of pads -- different pad traffic every frame, and ten-minute
	 * recordings drifted out of step (2026-09-30). A host GameCube pad on the port may stay. */
	for(i=0; i<2; ++i){
		extern int autoinput_active(int port);
		if(padType[i] == PADTYPE_MULTITAP || !autoinput_active(i))
			continue;
		if(virtualControllers[i].inUse && virtualControllers[i].control != &controller_GC)
			unassign_controller(i);
		padType[i] = PADTYPE_GAMECUBE;
	}
	/* The same for a multitap slot a script plays ("p1b" lines, or a "sweep"): script port
	 * 0/1 for slot A, 2..4 for multitap 1's B..D, 5..7 for multitap 2's (seats.h). */
	for(i=2; i<10; ++i){
		extern int autoinput_active(int port);
		int sp = seat_script_port(i, padType[seat_port(i)] == PADTYPE_MULTITAP);
		if(sp < 0 || !autoinput_active(sp))
			continue;
		if(virtualControllers[i].inUse && virtualControllers[i].control != &controller_GC)
			unassign_controller(i);
		padType[i] = PADTYPE_GAMECUBE;
	}
}

/* One controller_config_t, read in the order write_slot writes it (the file format). */
static void read_slot(FILE* f, controller_t* controller, controller_config_t* slot){
	inline button_t* getPointer(button_t* list, int size){
		// A truncated/corrupt config previously left `index` as uninitialized
		// stack garbage (fread's return value was ignored) and then used
		// signed `%`, which can go negative on a negative dividend -- turning
		// list + (index % size) into an out-of-bounds pointer that callers
		// later dereference unconditionally (e.g. .SQU->index on save, with
		// no NULL check), so falling back to NULL here isn't safe either.
		// Clamp to a known-valid index instead.
		int index;
		if (fread(&index, 4, 1, f) != 1 || index < 0 || index >= size)
				index = 0;
		return list + index;
	}
	inline button_t* getButton(void){
		return getPointer(controller->buttons, controller->num_buttons);
	}

	slot->SQU = getButton();
	slot->CRO = getButton();
	slot->CIR = getButton();
	slot->TRI = getButton();

	slot->R1 = getButton();
	slot->L1 = getButton();
	slot->R2 = getButton();
	slot->L2 = getButton();
	slot->R3 = getButton();
	slot->L3 = getButton();

	slot->DL = getButton();
	slot->DR = getButton();
	slot->DU = getButton();
	slot->DD = getButton();

	slot->START  = getButton();
	slot->SELECT = getButton();

	slot->analogL = getPointer(controller->analog_sources, controller->num_analog_sources);
	slot->analogR = getPointer(controller->analog_sources, controller->num_analog_sources);
	slot->exit = getPointer(controller->menu_combos, controller->num_menu_combos);
	fread(&slot->invertedYL, 4, 1, f);
	fread(&slot->invertedYR, 4, 1, f);
	fread(&slot->sensitivity, 4, 1, f);
	slot->fastf = getPointer(controller->menu_combos, controller->num_menu_combos);
	/* A GameCube pad slot saved before the stick buttons had a default (5.19.0): Cross on A,
	 * Square on B, no L3 or R3. It takes the new four, so Z+A and Z+B press L3 and R3. */
	if (controller->identifier == 'G' && slot->L3->index == 0 && slot->R3->index == 0 &&
	    slot->CRO->index == 9 && slot->SQU->index == 10) {
		slot->CRO = controller->config_default.CRO;
		slot->SQU = controller->config_default.SQU;
		slot->L3 = controller->config_default.L3;
		slot->R3 = controller->config_default.R3;
	}
}

/* An ANALOG combination index, or the controller's default when the file has none: a file from
 * before the ANALOG combination ends here, or (a Game file, one controller after another) the next controller's
 * magic "WX" follows, which is put back. An index is a small number, never "WX". */
static button_t* read_analog(FILE* f, controller_t* controller){
	int index;
	if (fread(&index, 4, 1, f) != 1)
		index = -1;
	else if (((u32)index >> 16) == ('W' << 8 | 'X')) {
		fseek(f, -4, SEEK_CUR);
		index = -1;
	}
	if (index < 0 || index >= controller->num_analog_combos)
		index = controller->config_default.analog->index;
	return controller->analog_combos + index;
}

int load_configurations(FILE* f, controller_t* controller){
	int i;
	char magic[4] = { 
		'W', 'X', controller->identifier, CONTROLLER_CONFIG_VERSION
	};
	char actual[4];
	if(fread(actual, 1, 4, f) != 4 || memcmp(magic, actual, 4))
		return 0;

	for(i=0; i<4; ++i)
		read_slot(f, controller, &controller->config_slot[i]);

	/* The screenshot combinations come after the four slots. A file from before them
	 * has none, so every slot takes the controller's default. */
	for(i=0; i<4; ++i){
		int index;
		if (fread(&index, 4, 1, f) != 1 || index < 0 || index >= controller->num_screenshot_combos)
			index = controller->config_default.screenshot->index;
		controller->config_slot[i].screenshot = controller->screenshot_combos + index;
	}
	/* The ANALOG button combinations, after them; the default when missing */
	for(i=0; i<4; ++i)
		controller->config_slot[i].analog = read_analog(f, controller);

	/* The user's Default follows, in the same form as a slot. A file from before it ends here:
	 * the slot stays config_default. */
	{
		controller_config_t* d = &controller->config_slot[CONTROLLER_DEFAULT_SLOT];
		int probe, index;
		if (fread(&probe, 4, 1, f) == 1) {
			fseek(f, -4, SEEK_CUR);
			read_slot(f, controller, d);
			if (fread(&index, 4, 1, f) != 1 || index < 0 || index >= controller->num_screenshot_combos)
				index = controller->config_default.screenshot->index;
			d->screenshot = controller->screenshot_combos + index;
			d->analog = read_analog(f, controller);
		}
	}

	/* Auto Load Slot 1..4 copies that slot to the mapping now; Auto (the Game slot) and Default
	 * (the built-in mapping) are applied at each game start (loadGameButtons, GamecubeMain.cpp). */
	if (loadButtonSlot >= LOADBUTTON_SLOT0 && loadButtonSlot <= LOADBUTTON_SLOT3) {
		int j;
		for(j=0; j<4; ++j)
			memcpy(&controller->config[j],
			       &controller->config_slot[(int)loadButtonSlot],
			       sizeof(controller_config_t));
	}
	
	return 1;
}

/* One controller_config_t, written in the order read_slot reads it. */
static void write_slot(FILE* f, controller_t* controller, controller_config_t* slot){
	fwrite(&slot->SQU->index, 4, 1, f);
	fwrite(&slot->CRO->index, 4, 1, f);
	fwrite(&slot->CIR->index, 4, 1, f);
	fwrite(&slot->TRI->index, 4, 1, f);

	fwrite(&slot->R1->index, 4, 1, f);
	fwrite(&slot->L1->index, 4, 1, f);
	fwrite(&slot->R2->index, 4, 1, f);
	fwrite(&slot->L2->index, 4, 1, f);
	fwrite(&slot->R3->index, 4, 1, f);
	fwrite(&slot->L3->index, 4, 1, f);

	fwrite(&slot->DL->index, 4, 1, f);
	fwrite(&slot->DR->index, 4, 1, f);
	fwrite(&slot->DU->index, 4, 1, f);
	fwrite(&slot->DD->index, 4, 1, f);

	fwrite(&slot->START->index, 4, 1, f);
	fwrite(&slot->SELECT->index, 4, 1, f);

	fwrite(&slot->analogL->index, 4, 1, f);
	fwrite(&slot->analogR->index, 4, 1, f);
	fwrite(&slot->exit->index, 4, 1, f);
	fwrite(&slot->invertedYL, 4, 1, f);
	fwrite(&slot->invertedYR, 4, 1, f);
	fwrite(&slot->sensitivity, 4, 1, f);
	fwrite(&slot->fastf->index, 4, 1, f);
}

void save_configurations(FILE* f, controller_t* controller){
	int i;
	char magic[4] = { 
		'W', 'X', controller->identifier, CONTROLLER_CONFIG_VERSION
	};
	fwrite(magic, 1, 4, f);

	for(i=0; i<4; ++i)
		write_slot(f, controller, &controller->config_slot[i]);
	for(i=0; i<4; ++i)
		fwrite(&controller->config_slot[i].screenshot->index, 4, 1, f);
	for(i=0; i<4; ++i)
		fwrite(&controller->config_slot[i].analog->index, 4, 1, f);
	/* the user's Default */
	write_slot(f, controller, &controller->config_slot[CONTROLLER_DEFAULT_SLOT]);
	fwrite(&controller->config_slot[CONTROLLER_DEFAULT_SLOT].screenshot->index, 4, 1, f);
	fwrite(&controller->config_slot[CONTROLLER_DEFAULT_SLOT].analog->index, 4, 1, f);
}

/* The Game slot of one controller (config_slot[CONTROLLER_GAME_SLOT]): the magic and that slot.
 * GamecubeMain.cpp writes one for every controller, in controller_ts order, to the game's file
 * (buttonfiles.c: buttons/games/<CdromId>.cfg). */
void save_game_slot(FILE* f, controller_t* controller){
	char magic[4] = { 
		'W', 'X', controller->identifier, CONTROLLER_CONFIG_VERSION
	};
	fwrite(magic, 1, 4, f);
	write_slot(f, controller, &controller->config_slot[CONTROLLER_GAME_SLOT]);
	fwrite(&controller->config_slot[CONTROLLER_GAME_SLOT].screenshot->index, 4, 1, f);
	fwrite(&controller->config_slot[CONTROLLER_GAME_SLOT].analog->index, 4, 1, f);
}

int load_game_slot(FILE* f, controller_t* controller){
	char magic[4] = { 
		'W', 'X', controller->identifier, CONTROLLER_CONFIG_VERSION
	};
	char actual[4];
	if(fread(actual, 1, 4, f) != 4 || memcmp(magic, actual, 4))
		return 0;
	read_slot(f, controller, &controller->config_slot[CONTROLLER_GAME_SLOT]);
	{
		int index;
		if (fread(&index, 4, 1, f) != 1 || index < 0 || index >= controller->num_screenshot_combos)
			index = controller->config_default.screenshot->index;
		controller->config_slot[CONTROLLER_GAME_SLOT].screenshot = controller->screenshot_combos + index;
	}
	controller->config_slot[CONTROLLER_GAME_SLOT].analog = read_analog(f, controller);
	return 1;
}

long PAD__init(long flags) {
	PadFlags |= flags;

	return PSE_PAD_ERR_SUCCESS;
}

long PAD__shutdown(void) {
	return PSE_PAD_ERR_SUCCESS;
}

long PAD__open(void)
{
	return PSE_PAD_ERR_SUCCESS;
}

long PAD__close(void) {
	return PSE_PAD_ERR_SUCCESS;
}
