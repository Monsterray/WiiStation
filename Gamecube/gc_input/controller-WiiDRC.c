#ifdef HW_RVL

#include <gccore.h>
#include <string.h>
#include <wiidrc/wiidrc.h>
#include "controller.h"
#include "../wiiSXconfig.h"

/* Full deflection reads about +/-75. This pad's sticks rest noisily, so a dead zone is
 * taken out first and what is left is stretched back over the full travel. As WUPC, the
 * old body returned a negative float as an unsigned int, which C does not define. */
#define DRC_DEADZONE 0.078f
static u8 convertToPSRange(const int raw)
{
	float converted = (float)raw / 75.0f;

	if (converted > DRC_DEADZONE)
		converted = (converted - DRC_DEADZONE) / (1.0f - DRC_DEADZONE);
	else if (converted < -DRC_DEADZONE)
		converted = (converted + DRC_DEADZONE) / (1.0f - DRC_DEADZONE);
	else
		converted = 0.0f;

	return psx_analog(converted);
}

enum {
	L_STICK_AS_ANALOG = 1, R_STICK_AS_ANALOG = 2, DPAD_AS_ANALOG = 3,
};

enum {
	L_STICK_L = 0x01 << 16,
	L_STICK_R = 0x02 << 16,
	L_STICK_U = 0x04 << 16,
	L_STICK_D = 0x08 << 16,
	R_STICK_L = 0x10 << 16,
	R_STICK_R = 0x20 << 16,
	R_STICK_U = 0x40 << 16,
	R_STICK_D = 0x80 << 16,
};

static button_t buttons[] = {
	{ 0, ~0, "None" },
	{ 1, WIIDRC_BUTTON_UP, "D-Up" },
	{ 2, WIIDRC_BUTTON_LEFT, "D-Left" },
	{ 3, WIIDRC_BUTTON_RIGHT, "D-Right" },
	{ 4, WIIDRC_BUTTON_DOWN, "D-Down" },
	{ 5, WIIDRC_BUTTON_L, "L" },
	{ 6, WIIDRC_BUTTON_R, "R" },
	{ 7, WIIDRC_BUTTON_ZL, "Left Z" },
	{ 8, WIIDRC_BUTTON_ZR, "Right Z" },
	{ 9, WIIDRC_BUTTON_A, "A" },
	{ 10, WIIDRC_BUTTON_B, "B" },
	{ 11, WIIDRC_BUTTON_X, "X" },
	{ 12, WIIDRC_BUTTON_Y, "Y" },
	{ 13, WIIDRC_BUTTON_PLUS, "+" },
	{ 14, WIIDRC_BUTTON_MINUS, "-" },
	{ 15, WIIDRC_BUTTON_HOME, "Home" },
	{ 16, WIIDRC_EXTRA_BUTTON_L3<<24, "LS-Button" },
	{ 17, WIIDRC_EXTRA_BUTTON_R3<<24, "RS-Button" },
	{ 18, R_STICK_U, "RS-Up" },
	{ 19, R_STICK_L, "RS-Left" },
	{ 20, R_STICK_R, "RS-Right" },
	{ 21, R_STICK_D, "RS-Down" },
	{ 22, L_STICK_U, "LS-Up" },
	{ 23, L_STICK_L, "LS-Left" },
	{ 24, L_STICK_R, "LS-Right" },
	{ 25, L_STICK_D, "LS-Down" },
};

static button_t analog_sources[] = {
		{ 0, L_STICK_AS_ANALOG, "L-Stick" },
		{ 1, R_STICK_AS_ANALOG, "R-Stick" },
		{ 2, DPAD_AS_ANALOG,    "PSX D-pad" },   /* appended: saved slots hold these indexes */
};

static button_t menu_combos[] = {
		{ 0, WIIDRC_BUTTON_X | WIIDRC_BUTTON_Y, "X+Y" },
		{ 1, WIIDRC_BUTTON_ZL | WIIDRC_BUTTON_ZR | WIIDRC_BUTTON_L, "ZL+ZR+L" },
		{ 2, WIIDRC_BUTTON_HOME, "Home" },
};

/* Screenshot combinations, entry 0 is Off. Start is in none of them, so the game does not pause.
 * Entry 1 is the default. No menu combination may lie inside one of these (Configure Buttons
 * refuses it). */
static button_t screenshot_combos[] = {
	{ 0, 0,                                              "Off" },
	{ 1, WIIDRC_BUTTON_L|WIIDRC_BUTTON_R|WIIDRC_BUTTON_ZL, "L+R+ZL" },
	{ 2, WIIDRC_BUTTON_L|WIIDRC_BUTTON_R,                   "L+R" },
};

/* ANALOG button combinations (PadSSSPSX.c analog_button), entry 0 is Off, entry 1 the default:
 * the screenshot's pair with another button. While one is held the game sees no buttons, so
 * its Start does not pause. Configure Buttons keeps it apart from the menu, fast-forward and
 * screenshot combinations. */
static button_t analog_combos[] = {
	{ 0, 0, "Off" },
	{ 1, WIIDRC_BUTTON_L|WIIDRC_BUTTON_R|WIIDRC_BUTTON_ZR, "L+R+ZR" },
	{ 2, (WIIDRC_EXTRA_BUTTON_L3|WIIDRC_EXTRA_BUTTON_R3)<<24, "LS+RS" },
};

static void pause(int Control){ }

static void resume(int Control){ }

static void rumble(int Control, int rumble){ }

static void configure(int Control, controller_config_t* config){
	// Don't know how this should be integrated
}

static void assign(int p, int v){
	/* No LEDs to set: libogc2's wiidrc.h exposes none. */
}

static int available(int Control){
	if(Control == 0)
		controller_WiiUGamepad.available[Control] = (WiiDRC_Inited() && WiiDRC_Connected()) ? 1 : 0;
	else
		controller_WiiUGamepad.available[Control] = 0;
	return controller_WiiUGamepad.available[Control];
}

static unsigned int getButtons(int Control)
{
	if (Control == 0 && WiiDRC_Inited() && WiiDRC_Connected())
	{
		const struct WiiDRCData *data = WiiDRC_Data();

		unsigned int btns = (unsigned int)data->button;

		if(data->xAxisL < -20) btns |= L_STICK_L;
		if(data->xAxisL >  20) btns |= L_STICK_R;
		if(data->yAxisL >  20) btns |= L_STICK_U;
		if(data->yAxisL < -20) btns |= L_STICK_D;

		if(data->xAxisR < -20) btns |= R_STICK_L;
		if(data->xAxisR >  20) btns |= R_STICK_R;
		if(data->yAxisR >  20) btns |= R_STICK_U;
		if(data->yAxisR < -20) btns |= R_STICK_D;

		// Slight hack: Add the extra buttons (L3/R3 basically) to the data.
		// They do not interfere with the other Wii U controller buttons.
		btns |= (data->extra)<<24;

		return btns;
	}

	return 0;
}

/* Either physical stick (or the D-pad) can drive either PlayStation stick, and the Y
 * inversion settings apply: the conversion used to ignore both and always send left to left
 * and right to right. */
static void stick_out(unsigned int source, int invertY, const BUTTONS *c, u8 *px, u8 *py)
{
	int x = 0, y = 0;

	if (source == DPAD_AS_ANALOG) {
		controller_dpad_stick(c, invertY, px, py);
		return;
	}
	if (source == L_STICK_AS_ANALOG) {
		x = WiiDRC_lStickX();
		y = WiiDRC_lStickY();
	} else if (source == R_STICK_AS_ANALOG) {
		x = WiiDRC_rStickX();
		y = WiiDRC_rStickY();
	}
	/* Up reads positive here and is 0 on the PlayStation, so Y is inverted unless the setting says not
	 * (a stick that is not inverted drove Snake down instead of up in Metal Gear Solid) */
	*px = convertToPSRange(x);
	*py = convertToPSRange(invertY ? y : -y);
}

static int _GetKeys(int Control, BUTTONS * Keys, controller_config_t* config)
{
	wpad_scan_if_needed();
	BUTTONS* c = Keys;
	memset(c, 0, sizeof(BUTTONS));
	//Reset buttons & sticks
	c->btns.All = 0xFFFF;
	c->leftStickX = c->leftStickY = c->rightStickX = c->rightStickY = 128;

	if (available(Control) == 0)
		return 0;

	unsigned int b = getButtons(Control);
	inline int isHeld(button_tp button){
		return (b & button->mask) == button->mask ? 0 : 1;
	}

	c->btns.SQUARE_BUTTON = isHeld(config->SQU);
	c->btns.CROSS_BUTTON = isHeld(config->CRO);
	c->btns.CIRCLE_BUTTON = isHeld(config->CIR);
	c->btns.TRIANGLE_BUTTON = isHeld(config->TRI);

	c->btns.R1_BUTTON = isHeld(config->R1);
	c->btns.L1_BUTTON = isHeld(config->L1);
	c->btns.R2_BUTTON = isHeld(config->R2);
	c->btns.L2_BUTTON = isHeld(config->L2);

	c->btns.L_DPAD = isHeld(config->DL);
	c->btns.R_DPAD = isHeld(config->DR);
	c->btns.U_DPAD = isHeld(config->DU);
	c->btns.D_DPAD = isHeld(config->DD);

	c->btns.START_BUTTON = isHeld(config->START);
	c->btns.R3_BUTTON = isHeld(config->R3);
	c->btns.L3_BUTTON = isHeld(config->L3);
	c->btns.SELECT_BUTTON = isHeld(config->SELECT);

	// When converting the stick coordinates to the PS1's range,
	// we need to invert the Y axes of both sticks, since it tends to
	// cause funny side-effects if we don't, like making Snake run down
	// instead of up in Metal Gear Solid, for example.
	// The sticks the mapping names, as every other driver does (see stick_out).
	stick_out(config->analogL->mask, config->invertedYL, c, &c->leftStickX, &c->leftStickY);
	stick_out(config->analogR->mask, config->invertedYR, c, &c->rightStickX, &c->rightStickY);

	// Return 1 if exit, 2 if fastforward
	if (!isHeld(config->exit)) return 1;
	if (!isHeld(config->fastf)) return 2;
	screenshot_poll(Control, config->screenshot && config->screenshot->mask && !isHeld(config->screenshot));
	analog_poll(config->analog && config->analog->mask && !isHeld(config->analog));
	return 0;
}

static void refreshAvailable(void);

controller_t controller_WiiUGamepad =
{ 
	'D', //for DRC I guess
	_GetKeys,
	configure,
	assign,
	pause,
	resume,
	rumble,
	refreshAvailable,
	{ 0, 0, 0, 0 },
	sizeof(buttons) / sizeof(buttons[0]),
	buttons,
	sizeof(analog_sources) / sizeof(analog_sources[0]),
	analog_sources,
	sizeof(menu_combos) / sizeof(menu_combos[0]),
	menu_combos,
	sizeof(screenshot_combos)/sizeof(screenshot_combos[0]),
	screenshot_combos,
	sizeof(analog_combos)/sizeof(analog_combos[0]),
	analog_combos,
	{ 
		.SQU = &buttons[12], // Y
		.CRO = &buttons[10], // B
		.CIR = &buttons[9],  // A
		.TRI = &buttons[11], // X
		.R1 = &buttons[6],  // Full R
		.L1 = &buttons[5],  // Full L
		.R2 = &buttons[8],  // Right Z
		.L2 = &buttons[7],  // Left Z
		.R3 = &buttons[17],  // Right Stick Button
		.L3 = &buttons[16],  // Left Stick Button
		.DL = &buttons[2],  // D-Pad Left
		.DR = &buttons[3],  // D-Pad Right
		.DU = &buttons[1],  // D-Pad Up
		.DD = &buttons[4],  // D-Pad Down
		.START = &buttons[13], // +
		.SELECT = &buttons[14], // -
		.analogL = &analog_sources[0], // Left Stick
		.analogR = &analog_sources[1], // Right stick
		.exit = &menu_combos[2], // Home
		.invertedYL = 0,
		.invertedYR = 0,
		.sensitivity = 1.0,
		.fastf       = &menu_combos[1], // ZL+ZR+L
		.screenshot = &screenshot_combos[1],
		.analog = &analog_combos[1],
	}
};

static void refreshAvailable(void){
	int i = 0;

	for (i = 0; i < 4; ++i)
	{
		if(i == 0)
			controller_WiiUGamepad.available[i] = (WiiDRC_Inited() && WiiDRC_Connected()) ? 1 : 0;
		else
			controller_WiiUGamepad.available[i] = 0;
	}
}

#endif // HW_RVL
