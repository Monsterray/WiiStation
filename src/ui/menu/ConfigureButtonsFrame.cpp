/**
 * WiiSX - ConfigureButtonsFrame.cpp
 * Copyright (C) 2010 sepp256
 *
 * WiiSX homepage: http://www.emulatemii.com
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
#include "MenuContext.h"
#include "ConfigureButtonsFrame.h"
#include "../libgui/GuiTypes.h"
#include "../libgui/GuiResources.h"
#include "MenuEngine.h"	/* before Button.h: its include guard is BUTTON_H, a name the engine uses */
#include "../libgui/IPLFont.h"
#include "../libgui/Button.h"
#include "../libgui/TextBox.h"
#include "../libgui/resources.h"
#include "../libgui/FocusManager.h"
#include "../libgui/CursorManager.h"
#include "../libgui/MessageBox.h"
#include "MenuGlue.h"
#include "MenuPageView.h"
#include "pages/FreePages.h"
//#include "../main/timers.h"
//#include "../main/wii64config.h"

extern "C" {
#include "../../wii/gc_input/controller.h"
}

void Func_NextPad();
void Func_DefaultConfig();
void Func_ToggleConfigSlot();
extern const char* buttonDevice;                 /* GamecubeMain.cpp: "usb" or "sd" */
int saveButtonConfigs(const char* dev);          /* GamecubeMain.cpp: every slot file and the Game file */
void saveAllButtonConfigs(const char* dev, bool fade);   /* below: the one Save, with its message */
void Func_LoadConfig();
void Func_SaveConfig();

static void cycleMapping(int id);   /* below: a mapping button (no clickedFunc) cycles its entry */
static void mappingLabels(const controller_config_t *cfg);   /* below: every mapping button's label */
void Func_ToggleInvertYL();
void Func_ToggleInvertYR();
void Func_SensMinus();
void Func_SensPlus();
void Func_ToggleGunMouse();

void Func_ReturnFromConfigureButtonsFrame();


#define NUM_FRAME_BUTTONS 32
typedef char cb_rects_match[NUM_FRAME_BUTTONS == CB_BUTTONS ? 1 : -1];   /* one rectangle per button (pages/FreePages.h) */
#define FRAME_BUTTONS configureButtonsFrameButtons
#define FRAME_STRINGS configureButtonsFrameStrings
#define NUM_FRAME_TEXTBOXES 7
#define FRAME_TEXTBOXES configureButtonsFrameTextBoxes
#define TITLE_STRING configureButtonsTitleString

static char FRAME_STRINGS[40][20] =
	{ "",
	  "Built-in",
	  "Default",
	  "Load",
	  "Save",
	  "X+Y",
	  "Btn L1",
	  "Btn L2",
	  "Btn Select",
	  "Btn Start",
	  "Btn R1",
	  "Btn R2",
	  "Btn Dup",
	  "Btn Dleft",
	  "Btn Dright",
	  "Btn Ddown",
	  "Btn Tri",
	  "Btn Squ",
	  "Btn Cir",
	  "Btn Cro",
	  "Analog Stick L",
	  "Analog Stick R",
	  "Invert Y L",
	  "Invert Y R",
	  "Btn L3",
	  "Btn R3",
	  "???",
	  "???",
	  "-",
	  "x1.0",
	  "Menu:",
	  "+",
	  "X+Y",
	  "Limit FPS:",
	  "Lift Mouse:",
	  "Light Gun: Off",
	  "Off",
	  "Shot:",
	  "Off",
	  "ANALOG:"};

static char TITLE_STRING[64] = "Gamecube Pad 1 to PSX Port 1 Mapping";

struct ConfigButtonInfo
{
	menu::Button	*button;
	int				buttonStyle;
	char*			buttonString;
	ButtonFunc		clickedFunc;
} FRAME_BUTTONS[NUM_FRAME_BUTTONS] =
{ //	button	buttonStyle buttonString	clickFunc (the rectangle is CB_RECT[i], pages/FreePages.h)
	{	NULL,	BTN_STD,	TITLE_STRING,	Func_NextPad  }, // The pad, a Cycle (Next Pad)
	{	NULL,	BTN_STD,	FRAME_STRINGS[1],	Func_DefaultConfig  }, // Built-in: the shipped mapping
	{	NULL,	BTN_STD,	FRAME_STRINGS[2],	Func_ToggleConfigSlot  }, // The slot, a Cycle
	{	NULL,	BTN_STD,	FRAME_STRINGS[3],	Func_LoadConfig  }, // Load Config
	{	NULL,	BTN_STD,	FRAME_STRINGS[4],	Func_SaveConfig  }, // Save Config

	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[5],	NULL  }, // Menu combination (CB_MAP)

	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[6],	NULL  }, // L1 (CB_MAP, as every NULL handler below)
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[7],	NULL  }, // L2
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[8],	NULL  }, // Select
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[9],	NULL  }, // Start
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[10],	NULL  }, // R1
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[11],	NULL  }, // R2

	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[12],	NULL  }, // D-up
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[13],	NULL  }, // D-left
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[14],	NULL  }, // D-right
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[15],	NULL  }, // D-down

	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[16],	NULL  }, // Triangle
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[17],	NULL  }, // Square
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[18],	NULL  }, // Circle
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[19],	NULL  }, // Cross

	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[20],	NULL  }, // Analog Stick L
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[21],	NULL  }, // Analog Stick R
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[22],	Func_ToggleInvertYL  }, // Toggle Analog Invert Y L
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[23],	Func_ToggleInvertYR  }, // Toggle Analog Invert Y R
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[24],	NULL  }, // L3
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[25],	NULL  }, // R3
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[31],	Func_SensPlus  }, // Stick Sensitivity +
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[28],	Func_SensMinus  }, // Stick Sensitivity -
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[32],	NULL  }, // Fast-forward combination
	{	NULL,	BTN_STD,	FRAME_STRINGS[35],	Func_ToggleGunMouse  }, // Light Gun Off | On, a Cycle (Wiimote only)
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[36],	NULL  }, // Screenshot combination
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[38],	NULL  }, // ANALOG button combination
};

struct TextBoxInfo
{
	menu::TextBox	*textBox;
	char*			textBoxString;
	float			x;
	float			y;
	float			scale;
	bool			centered;
} FRAME_TEXTBOXES[NUM_FRAME_TEXTBOXES] =
{ //	textBox	textBoxString		x		y		scale	centered
	{	NULL,	TITLE_STRING,		320.0,	100.0,	 1.0,	true }, // not shown: the pad is the Cycle at the top left
	{	NULL,	FRAME_STRINGS[30],	 70.0,	120.0,	 0.9,	true }, // Menu Combo
	{	NULL,	FRAME_STRINGS[29],	 318.0,	323.0,	 0.9,	true }, // Stick Sensitivity
	{	NULL,	FRAME_STRINGS[33],	 570.0,	120.0,	 0.9,	true }, // Fast Forward
	{	NULL,	FRAME_STRINGS[34],	 520.0,	310.0,	 0.9,	true }, // Lift Mouse
	{	NULL,	FRAME_STRINGS[37],	 70.0,	190.0,	 0.9,	true }, // Screenshot
	{	NULL,	FRAME_STRINGS[39],	 570.0,	190.0,	 0.9,	true }, // ANALOG button
};

namespace eng = menu::engine;

/* The buttons that show a mapping (5..25: the menu combination, the PlayStation buttons,
 * the sticks and their inversion; 28: fast forward). Their labels are whatever the
 * controller calls its buttons, up to "RS-Button", so each one takes its width from its
 * label, centred on its place in the table: never narrower than the table's width, and
 * growing into at most half the space between it and a neighbour beside it. A label too
 * wide even for that is drawn smaller (Button::setMaxWidth). */
static bool isMapping(int i) { return (i >= 5 && i <= 25) || i == 28; }
static float mapMaxWidth[NUM_FRAME_BUTTONS], mapWidth[NUM_FRAME_BUTTONS];
#define MAP_GAP 4.0f   /* the least space left between two buttons side by side */

static float maxWidthFor(int i)
{
	const FreeRect &b = CB_RECT[i];
	float cx = b.x + b.w / 2, half = b.w / 2;
	float room = cx - 4.0f < 636.0f - cx ? cx - 4.0f : 636.0f - cx;   /* the screen edges */
	for (int j = 0; j < NUM_FRAME_BUTTONS; j++)
	{
		const FreeRect &o = CB_RECT[j];
		float ocx = o.x + o.w / 2, d = cx > ocx ? cx - ocx : ocx - cx;
		if (j == i || o.y >= b.y + b.h || b.y >= o.y + o.h || d < 1.0f)
			continue;   /* not beside it */
		float free = d - half - o.w / 2;   /* between the two as the table has them */
		float r = half + (free - MAP_GAP) / 2;
		if (r < room) room = r;
	}
	return 2 * floorf(room);
}

/* Refit the mapping buttons to their labels; the labels change whenever a mapping does */
static void fitMappingButtons(menu::Frame *frame)
{
	for (int i = 0; i < NUM_FRAME_BUTTONS; i++)
	{
		if (!isMapping(i)) continue;
		menu::Button *btn = FRAME_BUTTONS[i].button;
		btn->fitToLabel();
		float w = btn->getWidth();
		if (w == mapWidth[i]) continue;
		const FreeRect &b = CB_RECT[i];
		float x = floorf(b.x + b.w / 2 - w / 2);   /* whole pixels: see Button::fitToLabel */
		btn->setBounds(x, b.y, w, b.h);
		menu::Cursor::getInstance().moveComponent(frame, btn, x, x + w, b.y, b.y + b.h);
		mapWidth[i] = w;
	}
}

static menu::glue::Editor *cbEd;	/* the buttons and labels: layout, focus, click by id */

/* A press of button id: the table's handler */
static void cbClick(void *, int id)
{
	if (FRAME_BUTTONS[id].clickedFunc)
		FRAME_BUTTONS[id].clickedFunc();
	else
		cycleMapping(id);
}

ConfigureButtonsFrame::ConfigureButtonsFrame()
{
	setSharedFocus(true);
	cbEd = new menu::glue::Editor(this, NUM_FRAME_BUTTONS, NUM_FRAME_TEXTBOXES, cbClick, NULL,
	                              Func_ReturnFromConfigureButtonsFrame);
	cbEd->setWrap(true);		/* the old table wrapped at the screen edges */
	for (int i = 0; i < NUM_FRAME_BUTTONS; i++)
	{
		/* the table's rectangle is the button's, the Cursor's and the layout's (style A makes itself 56 high; the
		 * table's rows are 40 apart in places) */
		FRAME_BUTTONS[i].button = cbEd->add(i, FRAME_BUTTONS[i].buttonStyle, &FRAME_BUTTONS[i].buttonString,
										CB_RECT[i].x, CB_RECT[i].y, CB_RECT[i].w, CB_RECT[i].h);
		if (isMapping(i))
		{
			mapMaxWidth[i] = maxWidthFor(i);
			FRAME_BUTTONS[i].button->setPadding(10.0f, 6.0f);   /* tight: the slots are 90 apart */
			FRAME_BUTTONS[i].button->setMinWidth(CB_RECT[i].w);
			FRAME_BUTTONS[i].button->setMaxWidth(mapMaxWidth[i]);
			FRAME_BUTTONS[i].button->setAutoSize(menu::Button::BTN_FIT_WIDTH);
			mapWidth[i] = -1.0f;   /* placed on the first draw */
		}
	}

	for (int i = 0; i < NUM_FRAME_TEXTBOXES; i++)
		FRAME_TEXTBOXES[i].textBox = cbEd->addLabel(i, &FRAME_TEXTBOXES[i].textBoxString,
										FRAME_TEXTBOXES[i].x, FRAME_TEXTBOXES[i].y,
										FRAME_TEXTBOXES[i].scale, FRAME_TEXTBOXES[i].centered);

	for (int i = 0; i < NUM_FRAME_BUTTONS; i++)
	{
		if (i == 0 || i == 2 || i == 29)	/* the pad, the slot and Light Gun: Cycles */
			FRAME_BUTTONS[i].button->setArrows(true);
		else if (i == 1 || i == 3 || i == 4)	/* Built-in, Load, Save: plain actions */
			FRAME_BUTTONS[i].button->setPlain(true);
	}
	FRAME_TEXTBOXES[0].textBox->setVisible(false);

	setDefaultFocus(FRAME_BUTTONS[0].button);
	setBackFunc(Func_ReturnFromConfigureButtonsFrame);
	setEnabled(true);
	activateSubmenu(SUBMENU_PSX_PADNONE);
}

ConfigureButtonsFrame::~ConfigureButtonsFrame()
{
	delete cbEd;	/* the labels, and the buttons out of the Cursor */
	cbEd = NULL;
}

static char controllerTypeStrings[8][17] =
	{ "Gamecube",
	  "Classic",
	  "Wiimote + Nunchuk",
	  "Wiimote",
	  "Wii U Pro",
	  "Wii U Gamepad",
	  "HID Gamepad",
	  "NULL"};

static char padNames[10][3] = {"1","2","1A","1B","1C","1D",
							"2A","2B","2C","2D"};

enum ActivePadType
{
	ACTIVEPADTYPE_GAMECUBE=0,
	ACTIVEPADTYPE_CLASSIC,
	ACTIVEPADTYPE_WIIMOTENUNCHUCK,
	ACTIVEPADTYPE_WIIMOTE,
	ACTIVEPADTYPE_WIIUPRO,
	ACTIVEPADTYPE_WIIUGAMEPAD,
	ACTIVEPADTYPE_HID,
	ACTIVEPADTYPE_NONE,
};

enum ActivePadAssigned
{
	ACTIVEPADASSIGNED_FALSE=0,
	ACTIVEPADASSIGNED_TRUE,
};

enum IsLightgun
{
	ISLIGHTGUN_FALSE=0,
	ISLIGHTGUN_TRUE,
};

int activePad=ConfigureButtonsFrame::SUBMENU_PSX_PAD0;
int activePadType=ACTIVEPADTYPE_NONE;
int activePadAssigned=ACTIVEPADASSIGNED_TRUE;
int isLightgun=ISLIGHTGUN_FALSE;

/* The virtual controllers this page can map, in Next Pad order: each port's own, or its
 * multitap slots, or its Co-Op players (COOP_VC). A Multitap or Co-Op port has no
 * controller of its own, so mapping the port itself showed "No Physical Controller". */
static int padList(int *list)
{
	int n = 0;
	for (int p = 0; p < 2; p++)
	{
		if (padType[p] == PADTYPE_MULTITAP)
			for (int k = 0; k < SEAT_TAP_SLOTS; k++) list[n++] = seat_base(p) + k;
		else if (padType[p] == PADTYPE_COOP)
			for (int k = 0; k < coopPlayers[p] && k < COOP_MAX; k++) list[n++] = COOP_VC(p, k);
		else
			list[n++] = p;
	}
	return n;
}

static int padPort(int vc)
{
	return seat_port(vc);
}

/* activePad if this page can still map it, else the first controller of the same port */
static int padResolve(int vc)
{
	int list[NUM_VIRTUAL_CONTROLLERS], n = padList(list);
	for (int i = 0; i < n; i++)
		if (list[i] == vc) return vc;
	for (int i = 0; i < n; i++)
		if (padPort(list[i]) == padPort(vc)) return list[i];
	return list[0];
}

/* A Co-Op player has no light gun: Co-Op mixes buttons and sticks only (coop.c) */
static char padGun(void)
{
	return activePad < 10 ? padLightgun[activePad] : PADLIGHTGUN_DISABLE;
}

/* "1", "1A".."2D", or "1 P3" for Co-Op player 3 of port 1 */
static void padName(int vc, char *out, size_t size)
{
	if (vc < 10)
		snprintf(out, size, "%s", padNames[vc]);
	else
		snprintf(out, size, "%d P%d", padPort(vc) + 1, (vc - 10) % COOP_MAX + 1);
}

/* D-pad links come from the editor (the engine's geometry rule over the buttons). A button that is hidden or
 * inactive is not a focus target, so each one's flag is read from the button. The page is laid out
 * again only when those flags change. */
static unsigned cbInactive = ~0u;

static void cbRelink(void)
{
	unsigned inactive = 0;
	for (int i = 0; i < NUM_FRAME_BUTTONS; i++)
	{
		menu::Button *b = FRAME_BUTTONS[i].button;
		const bool off = !(b->isVisible() && b->getActive());
		cbEd->item(i).active = !off;
		if (off)
			inactive |= 1u << i;
	}
	if (inactive == cbInactive)
		return;
	cbInactive = inactive;
	cbEd->relayout(false);	/* the buttons' own state is the frame's */
}

void ConfigureButtonsFrame::activateSubmenu(int submenu)
{

	if (submenu != SUBMENU_PSX_PADNONE)
		activePad = submenu;
	activePad = padResolve(activePad);
	char name[8];
	padName(activePad, name, sizeof(name));

	isLightgun=ISLIGHTGUN_FALSE;
	//Fill out title text
	if (virtualControllers[activePad].control == &controller_GC)
		activePadType = ACTIVEPADTYPE_GAMECUBE;
#ifdef HW_RVL
	else if (virtualControllers[activePad].control == &controller_Classic)
		activePadType = ACTIVEPADTYPE_CLASSIC;
	else if (virtualControllers[activePad].control == &controller_WiimoteNunchuk){
		activePadType = ACTIVEPADTYPE_WIIMOTENUNCHUCK;
		isLightgun = ISLIGHTGUN_TRUE;
	}
	else if (virtualControllers[activePad].control == &controller_Wiimote){
		activePadType = ACTIVEPADTYPE_WIIMOTE;
		isLightgun = ISLIGHTGUN_TRUE;
	}
	else if (virtualControllers[activePad].control == &controller_WiiUPro)
		activePadType = ACTIVEPADTYPE_WIIUPRO;
	else if (virtualControllers[activePad].control == &controller_WiiUGamepad)
		activePadType = ACTIVEPADTYPE_WIIUGAMEPAD;
	else if (virtualControllers[activePad].control == &controller_HidGC)
		activePadType = ACTIVEPADTYPE_HID;
#endif //HW_RVL
	else
		activePadType = ACTIVEPADTYPE_NONE;
	if (activePad >= 10)
		isLightgun = ISLIGHTGUN_FALSE;   /* see padGun() */

	if (activePadType == ACTIVEPADTYPE_NONE)
	{
		sprintf(TITLE_STRING, "Port %s: No Controller", name );

		if (activePadAssigned == ACTIVEPADASSIGNED_TRUE) //Reset to "Next Pad" button
		{
			activePadAssigned = ACTIVEPADASSIGNED_FALSE;
			menu::Focus::getInstance().clearPrimaryFocus();
		}
		for (int i = 5; i < 26; i++)
			strcpy(FRAME_STRINGS[i], "");
		strcpy(FRAME_STRINGS[32], "");
		strcpy(FRAME_STRINGS[36], "");
		strcpy(FRAME_STRINGS[38], "");
		FRAME_BUTTONS[29].button->setVisible(false);
		for (int i = 1; i < NUM_FRAME_BUTTONS; i++)
			FRAME_BUTTONS[i].button->setActive(false);
	}
	else
	{
		/* "Port 1: Wiimote + Nunchuk", and " 2" after it for the second pad of a type */
		int num = virtualControllers[activePad].number;
		sprintf(TITLE_STRING, "Port %s: %s%s%.0d", name, controllerTypeStrings[activePadType], num > 0 ? " " : "", num > 0 ? num + 1 : 0);

		controller_config_t* currentConfig = virtualControllers[activePad].config;

		if (activePadAssigned == ACTIVEPADASSIGNED_FALSE) //Reset to "Next Pad" button
		{
			activePadAssigned = ACTIVEPADASSIGNED_TRUE;
		}

		FRAME_TEXTBOXES[4].textBox->setVisible(false);
		FRAME_TEXTBOXES[2].textBox->setVisible(true);
		strcpy(FRAME_STRINGS[35], padGun() == PADLIGHTGUN_ENABLE ? "Light Gun: On" : "Light Gun: Off");

		if ((lightGun == LIGHTGUN_DISABLE) || !isLightgun || padGun() == PADLIGHTGUN_DISABLE){
			for (int i = 1; i < NUM_FRAME_BUTTONS; i++){
				FRAME_BUTTONS[i].button->setActive(true);
				FRAME_BUTTONS[i].button->setVisible(true);
			}
			FRAME_TEXTBOXES[1].textBox->setVisible(true);

			if (!isLightgun){
				FRAME_BUTTONS[29].button->setActive(false);
				FRAME_BUTTONS[29].button->setVisible(false);	/* Light Gun is for a Wiimote */
			}
		}
		else{

			for (int i = 6; i < NUM_FRAME_BUTTONS; i++){
				FRAME_BUTTONS[i].button->setActive(false);
				FRAME_BUTTONS[i].button->setVisible(false);
			}
			for (int i = 1; i < 6; i++)
				FRAME_BUTTONS[i].button->setActive(true);

			FRAME_BUTTONS[19].button->setActive(true);
			FRAME_BUTTONS[19].button->setVisible(true);

			FRAME_BUTTONS[28].button->setActive(true);
			FRAME_BUTTONS[28].button->setVisible(true);
			FRAME_BUTTONS[29].button->setActive(true);
			FRAME_BUTTONS[29].button->setVisible(true);
			if (lightGun == LIGHTGUN_JUST){
				FRAME_TEXTBOXES[2].textBox->setVisible(false);
				FRAME_BUTTONS[9].button->setActive(true);
				FRAME_BUTTONS[9].button->setVisible(true);
				FRAME_BUTTONS[17].button->setActive(true);
				FRAME_BUTTONS[17].button->setVisible(true);
			}
			else if (lightGun == LIGHTGUN_GUNCON){
				FRAME_TEXTBOXES[2].textBox->setVisible(false);
				FRAME_BUTTONS[9].button->setActive(true);
				FRAME_BUTTONS[9].button->setVisible(true);
				FRAME_BUTTONS[18].button->setActive(true);
				FRAME_BUTTONS[18].button->setVisible(true);
			}
			else {
				FRAME_TEXTBOXES[4].textBox->setVisible(true);
				FRAME_TEXTBOXES[2].textBox->setVisible(true);
				FRAME_BUTTONS[26].button->setActive(true);
				FRAME_BUTTONS[26].button->setVisible(true);
				FRAME_BUTTONS[27].button->setActive(true);
				FRAME_BUTTONS[27].button->setVisible(true);
				FRAME_BUTTONS[10].button->setActive(true);
				FRAME_BUTTONS[10].button->setVisible(true);
				FRAME_BUTTONS[11].button->setActive(true);
				FRAME_BUTTONS[11].button->setVisible(true);
			}

		}

		//Assign text to each button
		mappingLabels(currentConfig);
		strcpy(FRAME_STRINGS[22], currentConfig->invertedYL ? "Inverted Y" : "Normal Y");
		strcpy(FRAME_STRINGS[23], currentConfig->invertedYR ? "Inverted Y" : "Normal Y");
		if (currentConfig->sensitivity < 0.1) currentConfig->sensitivity = 1.0;
		sprintf(FRAME_STRINGS[29], "x%.1f", currentConfig->sensitivity);
	}
	cbRelink();
}

/* What activateSubmenu reads: the pad being mapped, the pads this page lists, its controller and config
 * (every byte: a handler or a load changes it), the gun settings. The page is synced and fitted only when
 * this changes, not every frame. */
static unsigned cbSignature(void)
{
	unsigned h = 2166136261u;
#define CB_MIX(v) h = (h ^ (unsigned)(v)) * 16777619u
	int list[NUM_VIRTUAL_CONTROLLERS], n = padList(list);
	CB_MIX(activePad); CB_MIX(n); CB_MIX(lightGun); CB_MIX(padGun());
	for (int i = 0; i < n; i++) CB_MIX(list[i]);
	CB_MIX((size_t)virtualControllers[activePad].control);
	CB_MIX(virtualControllers[activePad].number);
	const controller_config_t *c = virtualControllers[activePad].config;
	CB_MIX((size_t)c);
	if (c)
		for (size_t i = 0; i < sizeof *c; i++) CB_MIX(((const unsigned char*)c)[i]);
#undef CB_MIX
	return h;
}

static unsigned cbSeen;
static bool cbSeenValid = false, cbFit = true;

void ConfigureButtonsFrame::updateFrame(float deltaTime)
{
	unsigned sig = cbSignature();
	if (cbSeenValid && sig == cbSeen)
		return;
	activateSubmenu(activePad);
	cbSeen = cbSignature();		/* activateSubmenu may fix activePad or a sensitivity */
	cbSeenValid = true;
	cbFit = true;
}

#define NUM_LINES 10

void ConfigureButtonsFrame::drawChildren(menu::Graphics &gfx)
{
	if(isVisible())
	{
		if (cbFit)
		{
			fitMappingButtons(this);
			cbFit = false;
		}
		int base_x = 204;
		int base_y = 188;
		int lines[NUM_LINES][4] = {{164, 285, 221, 244}, //D-pad (17,56)
								   {476, 285, 419, 244}, //Tri,Squ,Cir,Cro btns (215,56)
								   {275, 160, 302, 240}, //SELECT (98,52)
								   {365, 160, 338, 242}, //START (134,54)
								   {220, 170, 242, 192}, //L1 (38,4)
								   {420, 170, 398, 192}, //R1 (194,4)
								   {220, 200, 232, 204}, //L2 (28,16)
								   {420, 200, 408, 204}, //R2 (204,16)
								   {250, 345, 278, 294}, //AnalogL (74,106)
								   {390, 345, 362, 294}}; //AnalogR (158,106)

		int linesSens[6][4] = 	  {{300, 310, 288, 294}, //AnalogL (74,106)
								   {340, 310, 352, 294}, //AnalogR (158,106
								   {295, 310, 345, 310},
								   {295, 335, 345, 335},
								   {295, 310, 295, 335},
								   {345, 310, 345, 335}};
		/* The gun and mouse pictures at their own size (GuiResources.cpp: 252x180, 144x256), where
		 * the pictures were before they were read from the TPL's data; the lines end on the same
		 * parts of the picture. */
		int baseGCon_x = 172;
		int baseGCon_y = 220;
		int linesGCon[3][4] =     {{560, 310, 274, 300}, //Cir
								   {506, 365, 362, 291}, //Cro
								   {365, 160, 362, 291}}; //START
		int baseJust_x = 153;
		int baseJust_y = 220;
		int linesJust[3][4] =     {{500, 310, 311, 300}, //Squ
								   {490, 380, 360, 275}, //Cro
								   {365, 160, 336, 270}}; //START

		int basePSMouse_x = 121;
		int basePSMouse_y = 135;
		int linesPSMouse[2][4] =  {{170, 240, 460, 150}, //Left
								   {220, 240, 460, 200}}; //Right


		GXColor controllerColors[7] = {	{  1,  29, 169, 255}, //blue
										{254,  32,  21, 255}, //orange/red
										{  8, 147,  48, 255}, //green
										{255, 192,   1, 255}, //yellow/gold
										{150, 150, 255, 255}, //light blue lines
										{255, 255, 255, 255},//white
										{80, 80, 80, 255}};// dark grey

		//Draw PSX Controller
		menu::Image* controllerIcon = NULL;
//		gfx.setColor(controllerColors[activePad]);
		gfx.setColor(controllerColors[5]);
		if ((lightGun == LIGHTGUN_DISABLE) || !isLightgun || padGun() == PADLIGHTGUN_DISABLE)
			controllerIcon = menu::Resources::getInstance().getImage(menu::Resources::IMAGE_PSX_CONTROLLER);
		else if (lightGun == LIGHTGUN_GUNCON)
			controllerIcon = menu::Resources::getInstance().getImage(menu::Resources::IMAGE_GCON);
		else if (lightGun == LIGHTGUN_JUST)
			controllerIcon = menu::Resources::getInstance().getImage(menu::Resources::IMAGE_JUST);
		else
			controllerIcon = menu::Resources::getInstance().getImage(menu::Resources::IMAGE_PSMOUSE);

		controllerIcon->activateImage(GX_TEXMAP0);
//		GX_SetTevColorIn(GX_TEVSTAGE0,GX_CC_ZERO,GX_CC_ZERO,GX_CC_ZERO,GX_CC_RASC);
		GX_SetTevColorIn(GX_TEVSTAGE0,GX_CC_ZERO,GX_CC_TEXC,GX_CC_RASC,GX_CC_ZERO);
		GX_SetTevColorOp(GX_TEVSTAGE0,GX_TEV_ADD,GX_TB_ZERO,GX_CS_SCALE_1,GX_TRUE,GX_TEVPREV);
		GX_SetTevAlphaIn(GX_TEVSTAGE0,GX_CA_ZERO,GX_CA_RASA,GX_CA_TEXA,GX_CA_ZERO);
		GX_SetTevAlphaOp(GX_TEVSTAGE0,GX_TEV_ADD,GX_TB_ZERO,GX_CS_SCALE_1,GX_TRUE,GX_TEVPREV);
		gfx.enableBlending(true);
		if ((lightGun == LIGHTGUN_DISABLE) || !isLightgun || padGun() == PADLIGHTGUN_DISABLE)
			gfx.drawImage(0, base_x, base_y, 232, 152, 0, 1, 0, 1);
		else if (lightGun == LIGHTGUN_GUNCON)
			gfx.drawImage(0, baseGCon_x, baseGCon_y, 252, 180, 0, 1, 0, 1);
		else if (lightGun == LIGHTGUN_JUST)
			gfx.drawImage(0, baseJust_x, baseJust_y, 252, 180, 0, 1, 0, 1);
		else
			gfx.drawImage(0, basePSMouse_x, basePSMouse_y, 144, 256, 0, 1, 0, 1);
		gfx.setTEV(GX_PASSCLR);

		//Draw lines and circles
		gfx.setColor(controllerColors[5]);
		gfx.setLineWidth(1);
		if ((lightGun == LIGHTGUN_DISABLE) || !isLightgun || padGun() == PADLIGHTGUN_DISABLE){
			gfx.drawCircle(115, 320, 60, 33);
			gfx.drawCircle(525, 320, 60, 33);

			for (int i=0; i<NUM_LINES; i++)
				gfx.drawLine(lines[i][0], lines[i][1], lines[i][2], lines[i][3]);
			gfx.setColor(controllerColors[6]);
			for (int i=0; i<6; i++)
				gfx.drawLine(linesSens[i][0], linesSens[i][1], linesSens[i][2], linesSens[i][3]);
		}
		else if (lightGun == LIGHTGUN_GUNCON){
			for (int i=0; i<3; i++)
				gfx.drawLine(linesGCon[i][0], linesGCon[i][1], linesGCon[i][2], linesGCon[i][3]);
		}
		else if (lightGun == LIGHTGUN_JUST){
			for (int i=0; i<3; i++)
				gfx.drawLine(linesJust[i][0], linesJust[i][1], linesJust[i][2], linesJust[i][3]);
		}
		else{
			for (int i=0; i<2; i++)
				gfx.drawLine(linesPSMouse[i][0], linesPSMouse[i][1], linesPSMouse[i][2], linesPSMouse[i][3]);
		}


		//Draw buttons
		menu::ComponentList::const_iterator iteration;
		for (iteration = componentList.begin(); iteration != componentList.end(); ++iteration)
		{
			(*iteration)->draw(gfx);
		}
	}
}

extern MenuContext *pMenuContext;

void Func_NextPad()
{
	int list[NUM_VIRTUAL_CONTROLLERS], n = padList(list), i;
	for (i = 0; i < n && list[i] != activePad; i++) ;
	activePad = list[i < n ? (i + 1) % n : 0];

	pMenuContext->getFrame(MenuContext::FRAME_CONFIGUREBUTTONS)->activateSubmenu(activePad);
}

void Func_DefaultConfig()
{
	controller_config_t* currentConfig = virtualControllers[activePad].config;
	memcpy(currentConfig, &virtualControllers[activePad].control->config_default, sizeof(controller_config_t));

	pMenuContext->getFrame(MenuContext::FRAME_CONFIGUREBUTTONS)->activateSubmenu(activePad);
}

/* The slot to load or save: the user's Default (config_slot[CONTROLLER_DEFAULT_SLOT], the shipped mapping until a Save
 * on Default), Slot 1..4, or Game (the file of this game). Built-in (Func_DefaultConfig) is the shipped mapping. */
static const char *const SLOT_NAMES[] = { "Default", "Slot 1", "Slot 2", "Slot 3", "Slot 4", "Game" };
static eng::Cycle slotCycle = { SLOT_NAMES, 6, 0 };
static unsigned int which_slot = CONTROLLER_DEFAULT_SLOT;   /* the controller's config_slot index */

void Func_ToggleConfigSlot()
{
	FRAME_BUTTONS[2].buttonString = (char *)eng::cycleNext(slotCycle);
	which_slot = slotCycle.index == 0 ? CONTROLLER_DEFAULT_SLOT : slotCycle.index - 1;
}

void Func_LoadConfig()
{
	controller_config_t* currentConfig = virtualControllers[activePad].config;
	memcpy(currentConfig, &virtualControllers[activePad].control->config_slot[which_slot], sizeof(controller_config_t));

	pMenuContext->getFrame(MenuContext::FRAME_CONFIGUREBUTTONS)->activateSubmenu(activePad);
}

/* The one Save of the button mappings: every slot file and the Game file, on dev. The message
 * names the device. Settings' Save Button Configs rows call this too. */
void saveAllButtonConfigs(const char* dev, bool fade)
{
	char buffer[120];
	const char* where = strcmp(dev, "usb") == 0 ? "USB" : "SD";
	int result = saveButtonConfigs(dev);
	if (result == 1)
		snprintf(buffer, sizeof buffer, "Saved all button configs to %s.", where);
	else if (result == 2)
		snprintf(buffer, sizeof buffer, "Saved to %s. No game is loaded, so the Game slot was not saved.", where);
	else
		snprintf(buffer, sizeof buffer, "Could not save all button configs to %s.", where);
	if (fade)
		menu::MessageBox::getInstance().fadeMessage(buffer);
	else
		menu::MessageBox::getInstance().setMessage(buffer);
}

/* The slot is copied in RAM, then every file is written, so nothing is left unsaved. */
void Func_SaveConfig()
{
	controller_config_t* currentConfig = virtualControllers[activePad].config;
	memcpy(&virtualControllers[activePad].control->config_slot[which_slot], currentConfig, sizeof(controller_config_t));
	saveAllButtonConfigs(buttonDevice, true);
}

/* A combination inside another one is pressed with it. The menu and fast-forward combinations
 * are checked first, so a menu combination inside the screenshot combination would open the
 * menu, and a screenshot combination inside a menu combination would be taken as one. Neither
 * is offered. b is the outer combination; Off (mask 0) contains nothing. */
static bool comboInside(const button_t *a, const button_t *b)
{
#ifdef HW_RVL
	if (virtualControllers[activePad].control == &controller_HidGC)
		return hidgc_combo_inside(a, b);   /* a HID input alone is inside only itself */
#endif
	return a->mask && b && (a->mask & b->mask) == a->mask;
}

/* An entry the active pad can press: a USB pad's Btn/Hat/Axis entries for inputs it does not
 * have are skipped (controller-HidGC.c) */
static bool usable(const button_t *b)
{
#ifdef HW_RVL
	return virtualControllers[activePad].control != &controller_HidGC || hidgc_entry_present(b);
#else
	return b != NULL;
#endif
}

/* Screenshot and ANALOG: either one inside the other would press both */
static bool combosClash(const button_t *a, const button_t *b)
{
	return comboInside(a, b) || (b && comboInside(b, a));
}

/* The rules an entry must pass to be the next one a mapping button shows */
typedef bool (*CbRule)(const controller_config_t *cfg, const button_t *e);
/* A stick takes any analog source */
static bool anySource(const controller_config_t *, const button_t *) { return true; }
/* A PlayStation button takes any entry the pad can press */
static bool pressable(const controller_config_t *, const button_t *e) { return usable(e); }
/* The menu and fast-forward combinations: never inside the screenshot or ANALOG one */
static bool menuComboOk(const controller_config_t *cfg, const button_t *e)
{
	return usable(e) && !comboInside(e, cfg->screenshot) && !comboInside(e, cfg->analog);
}
/* The screenshot combination: no menu combination inside it, and kept apart from ANALOG */
static bool shotComboOk(const controller_config_t *cfg, const button_t *e)
{
	return usable(e) && !comboInside(cfg->exit, e) && !comboInside(cfg->fastf, e) && !combosClash(e, cfg->analog);
}
/* The DualShock's ANALOG button: as the screenshot combination, kept apart from it too */
static bool analogComboOk(const controller_config_t *cfg, const button_t *e)
{
	return usable(e) && !comboInside(cfg->exit, e) && !comboInside(cfg->fastf, e) && !combosClash(e, cfg->screenshot);
}

/* The buttons that show a mapping: the button, its label in FRAME_STRINGS, the field of the
 * mapping it sets, the controller's list it picks from and the rule the pick must pass */
struct CbMap
{
	int id, str;
	button_tp controller_config_t::*field;
	button_t *controller_t::*list;
	int controller_t::*count;
	CbRule ok;
};
#define CB_BTN(id, f)  { id, id, &controller_config_t::f, &controller_t::buttons, &controller_t::num_buttons, pressable }
#define CB_STICK(id, f) { id, id, &controller_config_t::f, &controller_t::analog_sources, &controller_t::num_analog_sources, anySource }
static const CbMap CB_MAP[] =
{
	{ 5, 5, &controller_config_t::exit, &controller_t::menu_combos, &controller_t::num_menu_combos, menuComboOk },
	CB_BTN(6, L1), CB_BTN(7, L2), CB_BTN(8, SELECT), CB_BTN(9, START), CB_BTN(10, R1), CB_BTN(11, R2),
	CB_BTN(12, DU), CB_BTN(13, DL), CB_BTN(14, DR), CB_BTN(15, DD),
	CB_BTN(16, TRI), CB_BTN(17, SQU), CB_BTN(18, CIR), CB_BTN(19, CRO),
	CB_STICK(20, analogL), CB_STICK(21, analogR),
	CB_BTN(24, L3), CB_BTN(25, R3),
	{ 28, 32, &controller_config_t::fastf, &controller_t::menu_combos, &controller_t::num_menu_combos, menuComboOk },
	{ 30, 36, &controller_config_t::screenshot, &controller_t::screenshot_combos, &controller_t::num_screenshot_combos, shotComboOk },
	{ 31, 38, &controller_config_t::analog, &controller_t::analog_combos, &controller_t::num_analog_combos, analogComboOk },
};
#undef CB_BTN
#undef CB_STICK

static void mappingLabels(const controller_config_t *cfg)
{
	for (const CbMap &m : CB_MAP)
		strcpy(FRAME_STRINGS[m.str], (cfg->*m.field)->name);
}

/* A press of mapping button id: the next entry of its list, after the one it shows, that passes its rule
 * (the one it shows if none does) */
static void cycleMapping(int id)
{
	controller_config_t *cfg = virtualControllers[activePad].config;
	controller_t *c = virtualControllers[activePad].control;
	for (const CbMap &m : CB_MAP)
	{
		if (m.id != id) continue;
		button_t *list = c->*m.list;
		int count = c->*m.count, cur = (cfg->*m.field)->index;
		for (int n = 0; n < count; n++) {
			cur = (cur + 1) % count;
			if (m.ok(cfg, &list[cur]))
				break;
		}
		cfg->*m.field = &list[cur];
		strcpy(FRAME_STRINGS[m.str], (cfg->*m.field)->name);
		return;
	}
}

void Func_ToggleInvertYL()
{
	int invertedY = virtualControllers[activePad].config->invertedYL;
	if (invertedY)
	{
		virtualControllers[activePad].config->invertedYL = 0;
		strcpy(FRAME_STRINGS[22], "Normal Y");
	}
	else
	{
		virtualControllers[activePad].config->invertedYL = 1;
		strcpy(FRAME_STRINGS[22], "Inverted Y");
	}
}

void Func_ToggleInvertYR()
{
	int invertedY = virtualControllers[activePad].config->invertedYR;
	if (invertedY)
	{
		virtualControllers[activePad].config->invertedYR = 0;
		strcpy(FRAME_STRINGS[23], "Normal Y");
	}
	else
	{
		virtualControllers[activePad].config->invertedYR = 1;
		strcpy(FRAME_STRINGS[23], "Inverted Y");
	}
}

void Func_SensPlus()
{
	float sensitivity = virtualControllers[activePad].config->sensitivity;
	if (sensitivity<2)
	{
		virtualControllers[activePad].config->sensitivity += 0.1;
		sprintf(FRAME_STRINGS[29], "x%.1f", virtualControllers[activePad].config->sensitivity);
	}
}

void Func_SensMinus()
{
	float sensitivity = virtualControllers[activePad].config->sensitivity;
	if (sensitivity>0.2)
	{
		virtualControllers[activePad].config->sensitivity -= 0.1;
		sprintf(FRAME_STRINGS[29], "x%.1f", virtualControllers[activePad].config->sensitivity);
	}
}

void Func_ToggleGunMouse()
{
	if (activePad < 10)   /* padLightgun has the ports and multitap slots only */
		padLightgun[activePad] ^= 1;
	pMenuContext->getFrame(MenuContext::FRAME_CONFIGUREBUTTONS)->activateSubmenu(activePad);
}

void Func_ReturnFromConfigureButtonsFrame()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_SETTINGS,SettingsFrame::SUBMENU_INPUT);
}
