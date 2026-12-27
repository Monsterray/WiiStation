/**
 * WiiSX - controller.h
 * Copyright (C) 2007, 2008, 2009 Mike Slegeir
 * Copyright (C) 2007, 2008, 2009 emu_kidid
 * Copyright (C) 2007, 2008, 2009, 2010 sepp256
 *
 * Standard prototypes for accessing different controllers
 *
 * WiiSX homepage: http://www.emulatemii.com
 * email address: tehpola@gmail.com
 *                emukidid@gmail.com
 *                sepp256@gmail.com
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


#ifndef CONTROLLER_H
#define CONTROLLER_H

#include <stdio.h>
#include <string.h>

#include "../ogc_compat.h"  /* TRUE/FALSE/BOOL on libogc v3 */
#include "psx_analog.h"     /* psx_analog(), apply_sensitivity() -- the stick path */

/* Every definition here is in a .c file. Most C++ includers wrap this header in
 * extern "C" themselves; two do not, so it says so itself. */
#ifdef __cplusplus
extern "C" {
#endif

extern volatile char padNeedScan, wpadNeedScan, hidPadNeedScan;
extern u32 gc_connected;

/* Poll every Wii input path once per frame, if the retrace callback has asked for it.
 * Wiimote/Classic, the Wii U Pro Controller and the Wii U GamePad are three separate
 * polls behind the one wpadNeedScan flag, so they have to be done together: a driver
 * that ran only its own and cleared the flag left the other two reading last frame's
 * data for as long as two different families were in use at once. (PlugPAD.c) */
void wpad_scan_if_needed(void);
int wpad_extension(int chan);    /* PlugPAD.c: the extension that WPAD_Data has the data of, -1 none yet */
void wpad_seats_follow(void);    /* PlugPAD.c: each Wii Remote's seat gets the driver of its extension */

void control_info_init(void);
void auto_assign_controllers(void);

typedef union {
	u16 All;
	struct {
		unsigned SQUARE_BUTTON    : 1;
		unsigned CROSS_BUTTON     : 1;
		unsigned CIRCLE_BUTTON    : 1;
		unsigned TRIANGLE_BUTTON  : 1;
		unsigned R1_BUTTON        : 1;
		unsigned L1_BUTTON        : 1;
		unsigned R2_BUTTON        : 1;
		unsigned L2_BUTTON        : 1;
		unsigned L_DPAD           : 1;
		unsigned D_DPAD           : 1;
		unsigned R_DPAD           : 1;
		unsigned U_DPAD           : 1;
		unsigned START_BUTTON     : 1;
		unsigned L3_BUTTON        : 1;
		unsigned R3_BUTTON        : 1;
		unsigned SELECT_BUTTON    : 1;
	};
} _BUTTONS;

typedef struct {
	_BUTTONS btns;
	u8 leftStickX;
	u8 leftStickY;
	u8 rightStickX;
	u8 rightStickY;
} BUTTONS;


typedef struct {
	int index;
	unsigned int mask;
	char* name;
} button_t;

typedef button_t* button_tp;

/* ---- The one stick path (psx_analog.h has the maths) ----
 *
 * Each driver fills in its buttons first, then calls controller_sticks() with a read function
 * for its hardware: read(chan, source, &x, &y) stores the stick the source entry names as
 * fractions of full travel, -1..+1 with +y UP, and returns non-zero if that reading came from
 * a gated stick (to be stretched to the PlayStation's square), 0 for tilt, the pointer and
 * anything else without a gate. A source it does not know leaves x = y = 0, a stick at rest.
 * This is where a driver declares the gate of its sticks; the Y inversion, the square, the
 * centre and the D-pad source below are done once, here, for every driver.
 *
 * The analog source every driver lists last, "PSX D-pad": the stick follows the D-pad the
 * mapping gives the PlayStation pad, whatever the controller's own D-pad or sticks are. For
 * a controller without a stick (a Wii Remote on its own, a digital USB pad) it is how a game
 * that wants the sticks gets them. The mask tells it from the driver's own sources, which
 * are all small numbers. */
#define ANALOG_SRC_DPAD 100u
#define ANALOG_SRC_DPAD_ENTRY(i) { (i), ANALOG_SRC_DPAD, "PSX D-pad" }   /* appended: saved slots hold indexes */

typedef int (*stick_read_fn)(int chan, const button_t *source, float *x, float *y);

static inline void controller_stick(const BUTTONS *c, int chan, const button_t *source,
                                    int invertY, stick_read_fn read, u8 *px, u8 *py)
{
	float x = 0.0f, y = 0.0f;
	int gated = 0;
	if (source && source->mask == ANALOG_SRC_DPAD)   /* buttons are active low */
		psx_dpad_unit(!c->btns.U_DPAD, !c->btns.D_DPAD, !c->btns.L_DPAD, !c->btns.R_DPAD, &x, &y);
	else if (source)
		gated = read(chan, source, &x, &y);
	psx_stick_out(x, y, gated, invertY, px, py);
}

#define CONTROLLER_CONFIG_VERSION 1
typedef struct {
	button_tp SQU, CRO, CIR, TRI;
	button_tp R1, L1, R2, L2, R3, L3;
	button_tp DL, DR, DU, DD;
	button_tp START, SELECT;
	button_tp analogL, analogR, exit;
	int invertedYL, invertedYR;
	float sensitivity;
	button_tp fastf;
	button_tp screenshot;	/* the screenshot combination; mask 0 (Off) takes no picture */
	button_tp analog;	/* the DualShock's ANALOG button; mask 0 (Off): none */
} controller_config_t;

/* Both PlayStation sticks, from the sources and Y inversions the mapping names */
static inline void controller_sticks(BUTTONS *c, int chan, const controller_config_t *config,
                                     stick_read_fn read)
{
	controller_stick(c, chan, config->analogL, config->invertedYL, read, &c->leftStickX, &c->leftStickY);
	controller_stick(c, chan, config->analogR, config->invertedYR, read, &c->rightStickX, &c->rightStickY);
}

typedef struct HidController
{
	u32 VID;
	u32 PID;
	u32 Polltype;
	u32 DPAD;
	u32 DPADMask;
	u32 DigitalLR;
	u32 MultiIn;
	u32 MultiInValue;

} hidController;

typedef struct {
	// Identifier used in configuration file names
	char identifier;
	// The family a port it drives gets in padType[] (PADTYPE_GAMECUBE, _WII or _HID, wiiSXconfig.h)
	int padtype;
	// Call GetKeys to read in BUTTONS for a controller of this type
	// You should pass in controller num for this type
	//   Not for the player number assigned
	//   (eg use GC Controller 1, not player 1)
	int (*GetKeys)(int, BUTTONS*, controller_config_t*);
	// Assign actual controller to virtual controller.
	// Second argument is the virtual controller (the player), or -1 when the
	// physical controller is being given up.
	void (*assign)(int,int);
	// Pause/Resume a controller
	void (*pause)(int);
	void (*resume)(int);
	// Rumble controller (0 stops rumble)
	void (*rumble)(int, int);
	// Fill in available[] for this type
	void (*refreshAvailable)(void);
	// Controllers plugged in/available of this type
	char available[4];
	// Number of buttons available for this controller type
	int num_buttons;
	// Pointer to buttons for this controller type
	button_t* buttons;
	// Number of analog sources available for this controller type
	int num_analog_sources;
	// Pointer to analog sources for this controller type
	button_t* analog_sources;
	// Number of menu combos available for this controller type
	int num_menu_combos;
	// The menu combinations (the menu and fast-forward entries of a mapping pick from them)
	button_t* menu_combos;
	// Screenshot combinations: entry 0 is Off (COMBO_OFF), entry 1 the default. Start is in none
	// of them, so the game does not pause. No menu combination may lie inside one of these
	// (Configure Buttons refuses it).
	int num_screenshot_combos;
	button_t* screenshot_combos;
	// ANALOG button combinations (PadSSSPSX.c analog_button): entry 0 is Off, entry 1 the default,
	// the screenshot's pair with another button. While one is held the game sees no buttons, so
	// its Start does not pause. Configure Buttons keeps it apart from the menu, fast-forward and
	// screenshot combinations.
	int num_analog_combos;
	button_t* analog_combos;
	// Default controller mapping
	controller_config_t config_default;
	// Current controller mapping
	controller_config_t config[4];
	// Saved controller mappings: slots 0..3 (the slot files, buttonfiles.c), and the Game
	// slot at CONTROLLER_GAME_SLOT (its own file per game, save_game_slot)
	// and the user's Default at CONTROLLER_DEFAULT_SLOT (in the slot file, after the four slots;
	// config_default until Save on Default overwrites it)
	controller_config_t config_slot[6];
} controller_t;

/* A list and its length, in the order controller_t takes them */
#define CONTROLLER_LIST(list) (int)(sizeof(list) / sizeof((list)[0])), (list)
/* Entry 0 of the screenshot and ANALOG combination lists */
#define COMBO_OFF { 0, 0, "Off" }

typedef struct _virtualControllers_t {
	BOOL          inUse;   // This virtual controller is being controlled
	controller_t* control; // The type of controller being used
	int           number;  // The physical controller number
	controller_config_t* config; // This is no longer needed...
} virtualControllers_t;

/* 0, 1: PlayStation ports 1 and 2. 2..5, 6..9: multitap 1 and 2 slots A..D.
 * 10..17, 18..25: Co-Op players 1..8 of port 1 and of port 2 (COOP_VC, coop.c).
 * seats.h has the arithmetic (seat_port, seat_slot, seat_base, ...). */
#include "seats.h"
#define NUM_VIRTUAL_CONTROLLERS 26
#define COOP_VC(port, k) (SEAT_FIRST_COOP + (port) * SEAT_COOP_MAX + (k))
extern virtualControllers_t virtualControllers[NUM_VIRTUAL_CONTROLLERS];

/* coop.c */
void coop_assign_port(int port);     /* assign the port's players their controllers */
void coop_unassign_port(int port);
int  coop_get_keys(int port, BUTTONS *out, int *connected);   /* combined, as GetKeys */
void coop_rumble(int port, int on);
/* screenshot.c: a driver reports the screenshot combination's state each time it reads a pad.
 * It takes the shot when the combination goes down. */
void screenshot_poll(int control, int held);
/* PlugPAD.c: is the menu combination held on port 1 or 2 now? For the menu (the achievements
 * book goes back into the game on it). It reads through the drivers' GetKeys, with
 * pad_probing set: screenshot_poll and analog_poll then do nothing, since no game reads. */
int pad_menu_combo_held(void);
extern int pad_probing;
/* PlugPAD.c, every emulated vblank: any connected controller, seated or not, opens the menu with its
 * menu combination or its Home (gc_input/menu_open.h has the rules) */
void pad_menu_poll(void);
/* PadSSSPSX.c: a driver reports whether the ANALOG combination is held each time it reads a
 * pad; the PlayStation pad being read presses its ANALOG button when it goes down. */
void analog_poll(int held);

/* ---- The end of every driver's GetKeys ----
 *
 * A driver reads its hardware into one bit mask b (its buttons, its stick directions, anything
 * else its button_t entries name), then calls controller_map_keys with a held() test for one
 * entry. Every driver but the USB pad uses controller_mask_held; the USB pad's entries may name a
 * HID input by number, so it passes hidgc_held. */
typedef int (*held_fn)(const button_t *bt, u32 b);

/* Every bit of the entry is in b. "None" (mask ~0) never is; an Off combination (mask 0) always
 * is, which is why the screenshot and ANALOG tests below check the mask first. */
static inline int controller_mask_held(const button_t *bt, u32 b) { return (b & bt->mask) == bt->mask; }

/* The PlayStation pad at rest: no button pressed (the bits are active low), the sticks centred */
static inline void controller_keys_rest(BUTTONS *c)
{
	memset(c, 0, sizeof(BUTTONS));
	c->btns.All = 0xFFFF;
	c->leftStickX = c->leftStickY = c->rightStickX = c->rightStickY = 128;
}

/* The 16 PlayStation buttons from the mapping, both sticks, then the combinations. Returns 1 when
 * the menu combination is held, 2 for fast-forward; else reports the screenshot and ANALOG
 * combinations (screenshot_poll, analog_poll) and returns 0. */
static inline int controller_map_keys(BUTTONS *c, int chan, const controller_config_t *config,
                                      u32 b, held_fn held, stick_read_fn read)
{
#define MAP_KEY(field, entry) c->btns.field = held(config->entry, b) ? 0 : 1
	MAP_KEY(SQUARE_BUTTON, SQU);
	MAP_KEY(CROSS_BUTTON, CRO);
	MAP_KEY(CIRCLE_BUTTON, CIR);
	MAP_KEY(TRIANGLE_BUTTON, TRI);
	MAP_KEY(R1_BUTTON, R1);
	MAP_KEY(L1_BUTTON, L1);
	MAP_KEY(R2_BUTTON, R2);
	MAP_KEY(L2_BUTTON, L2);
	MAP_KEY(L_DPAD, DL);
	MAP_KEY(R_DPAD, DR);
	MAP_KEY(U_DPAD, DU);
	MAP_KEY(D_DPAD, DD);
	MAP_KEY(START_BUTTON, START);
	MAP_KEY(R3_BUTTON, R3);
	MAP_KEY(L3_BUTTON, L3);
	MAP_KEY(SELECT_BUTTON, SELECT);
#undef MAP_KEY

	controller_sticks(c, chan, config, read);

	if (held(config->exit, b)) return 1;
	if (held(config->fastf, b)) return 2;
	screenshot_poll(chan, config->screenshot && config->screenshot->mask && held(config->screenshot, b));
	analog_poll(config->analog && config->analog->mask && held(config->analog, b));
	return 0;
}

extern const char *coop_layout_names[];
#define COOP_STICK_L 1
#define COOP_STICK_R 2
u16 coop_layout_buttons(int layout, int *sticks);
/* Player k's buttons and sticks (COOP_STICK_*), its own list when its layout is Custom */
u16 coop_player_buttons(int port, int k, int *sticks);
/* The 18 things a player can have, in the Customize screen's order: their names in a
 * CoopPButtonsK list, and each one's mask (buttons in the low 16 bits, sticks << 16) */
#define COOP_NUM_BUTTONS 18
extern const char *coop_button_names[COOP_NUM_BUTTONS];
u32 coop_button_mask(int i);
u32 coop_buttons_parse(const char *list);
void coop_buttons_format(u32 mask, char *out, int size);
controller_t *assign_port_as(int wv, int type, int w);   /* PlugPAD.c */
/* PlugPAD.c: the seat shown by the menu marker of a physical controller (kind: MARK_* in
 * libgui/FocusMarks.h): player number (1..16, its own per seat, a Co-Op player's too) and label,
 * or 0 and "-" for no seat (the menu shows its own id there: Input::seatOf, mark_source_label);
 * pad_menu_vc: that seat (virtual controller, seats.h), -1 none */
int pad_menu_seat(int kind, int chan, char label[4]);
int pad_menu_vc(int kind, int chan);
/* PlugPAD.c: the Wii Remote channel that is the light gun or mouse of seat wv (0..9), or -1 */
int pad_gun_chan(int wv);

// List of all the defined controller_t's
#if defined(WII) && !defined(NO_BT)

#define num_controller_t 7
extern controller_t controller_GC;
extern controller_t controller_Classic;
extern controller_t controller_WiiUPro;
extern controller_t controller_WiiUGamepad;
extern controller_t controller_WiimoteNunchuk;
extern controller_t controller_Wiimote;
extern controller_t controller_HidGC;
extern controller_t* controller_ts[num_controller_t];

#else // WII && !NO_BT

#define num_controller_t 1
extern controller_t controller_GC;
extern controller_t* controller_ts[num_controller_t];

#endif // WII && !NO_BT

void init_controller_ts(void);
void assign_controller(int whichVirtual, controller_t*, int whichPhysical);
controller_t *manual_assign_port(int i);   /* PlugPAD.c: PadAutoAssign off */
void manual_assign_controllers(void);
void set_port_analog(int seat, int right, int index);   /* PlugPAD.c: a seat's stick source, as the menu sets it */
void set_port_type(int port, int type);   /* PlugPAD.c: a port's type, as the menu sets it */
void unassign_controller(int whichVirtual);
int controller_there(const controller_t *type, int whichPhysical);   /* PlugPAD.c: still connected? */

int load_configurations(FILE*, controller_t*);
void save_configurations(FILE*, controller_t*);
#define CONTROLLER_GAME_SLOT 4
#define CONTROLLER_DEFAULT_SLOT 5
void save_game_slot(FILE*, controller_t*);
int load_game_slot(FILE*, controller_t*);

/* controller-HidGC.c: the USB pad's entries, which may name a HID input (Btn 13, Hat Up ...) */
int hidgc_held(const button_t *bt, u32 gcBits);
int hidgc_entry_present(const button_t *bt);
int hidgc_combo_inside(const button_t *a, const button_t *b);

#ifdef __cplusplus
}
#endif

#endif
