#ifdef HW_RVL

#include <string.h>
#include <wiiuse/wpad.h>
#include <wupc/wupc.h>
#include "controller.h"
#include "../wiiSXconfig.h"

enum {
	L_STICK_AS_ANALOG = 1, R_STICK_AS_ANALOG = 2,
};

enum {
	L_STICK_L = 0x01 << 8,
	L_STICK_R = 0x02 << 8,
	L_STICK_U = 0x04 << 8,
	L_STICK_D = 0x08 << 8,
	R_STICK_L = 0x10 << 8,
	R_STICK_R = 0x20 << 8,
	R_STICK_U = 0x40 << 8,
	R_STICK_D = 0x80 << 8,
};

static button_t buttons[] = {
	{ 0, ~0, "None" },
	{ 1, WPAD_CLASSIC_BUTTON_UP, "D-Up" },
	{ 2, WPAD_CLASSIC_BUTTON_LEFT, "D-Left" },
	{ 3, WPAD_CLASSIC_BUTTON_RIGHT, "D-Right" },
	{ 4, WPAD_CLASSIC_BUTTON_DOWN, "D-Down" },
	{ 5, WPAD_CLASSIC_BUTTON_FULL_L, "L" },
	{ 6, WPAD_CLASSIC_BUTTON_FULL_R, "R" },
	{ 7, WPAD_CLASSIC_BUTTON_ZL, "Left Z" },
	{ 8, WPAD_CLASSIC_BUTTON_ZR, "Right Z" },
	{ 9, WPAD_CLASSIC_BUTTON_A, "A" },
	{ 10, WPAD_CLASSIC_BUTTON_B, "B" },
	{ 11, WPAD_CLASSIC_BUTTON_X, "X" },
	{ 12, WPAD_CLASSIC_BUTTON_Y, "Y" },
	{ 13, WPAD_CLASSIC_BUTTON_PLUS, "+" },
	{ 14, WPAD_CLASSIC_BUTTON_MINUS, "-" },
	{ 15, WPAD_CLASSIC_BUTTON_HOME, "Home" },
	{ 16, WUPC_EXTRA_BUTTON_LSTICK, "LS-Button" },
	{ 17, WUPC_EXTRA_BUTTON_RSTICK, "RS-Button" },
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
		ANALOG_SRC_DPAD_ENTRY(2),
};

static button_t menu_combos[] = {
		{ 0, WPAD_CLASSIC_BUTTON_X | WPAD_CLASSIC_BUTTON_Y, "X+Y" },
		{ 1, WPAD_CLASSIC_BUTTON_ZL | WPAD_CLASSIC_BUTTON_ZR | WPAD_CLASSIC_BUTTON_FULL_L, "ZL+ZR+L" },
		{ 2, WPAD_CLASSIC_BUTTON_HOME, "Home" },
};

/* Screenshot and ANALOG button combinations: controller.h (controller_t) has the rules. This pad
 * has stick buttons, so its ANALOG list adds LS+RS. */
static button_t screenshot_combos[] = {
	COMBO_OFF,
	{ 1, WPAD_CLASSIC_BUTTON_FULL_L|WPAD_CLASSIC_BUTTON_FULL_R|WPAD_CLASSIC_BUTTON_ZL, "L+R+ZL" },
	{ 2, WPAD_CLASSIC_BUTTON_FULL_L|WPAD_CLASSIC_BUTTON_FULL_R,                       "L+R" },
};

static button_t analog_combos[] = {
	COMBO_OFF,
	{ 1, WPAD_CLASSIC_BUTTON_FULL_L|WPAD_CLASSIC_BUTTON_FULL_R|WPAD_CLASSIC_BUTTON_ZR, "L+R+ZR" },
	{ 2, WUPC_EXTRA_BUTTON_LSTICK|WUPC_EXTRA_BUTTON_RSTICK, "LS+RS" },
};

static void pause(int Control){
	WUPC_Rumble(Control, 0);
}

static void resume(int Control){ }

static void rumble(int Control, int rumble){
	WUPC_Rumble(Control, (rumble && rumbleEnabled) ? 1 : 0);
}

static void assign(int p, int v){
	/* No LEDs to set: libogc2's wupc.h exposes none. */
}

static int available(int Control){
	struct WUPCData* data = WUPC_Data(Control);

	controller_WiiUPro.available[Control] = data != NULL ? 1 : 0;

	return controller_WiiUPro.available[Control];
}

static unsigned int getButtons(int Control){
	struct WUPCData* data = WUPC_Data(Control);
	if (data != NULL){
		unsigned int btns = (unsigned int)data->button;

		if(data->xAxisL < -256) btns |= L_STICK_L;
		if(data->xAxisL >  256) btns |= L_STICK_R;
		if(data->yAxisL >  256) btns |= L_STICK_U;
		if(data->yAxisL < -256) btns |= L_STICK_D;

		if(data->xAxisR < -256) btns |= R_STICK_L;
		if(data->xAxisR >  256) btns |= R_STICK_R;
		if(data->yAxisR >  256) btns |= R_STICK_U;
		if(data->yAxisR < -256) btns |= R_STICK_D;

		// Slight hack: Add the extra buttons (L3/R3 basically) to the data.
		// They do not interfere with the other Wii U controller buttons.
		btns |= data->extra;

		return btns;
	}

	return 0;
}

/* The Pro Controller's sticks (up reads positive), about +/-1024 at full deflection; gated.
 * The old conversion returned a negative float as an unsigned int and relied on the wrap to
 * land in range, which C does not define, and centred on 127 one way and 128 the other. */
static int read_stick(int Control, const button_t *source, float *x, float *y)
{
	if (source->mask == L_STICK_AS_ANALOG) {
		*x = psx_unit(WUPC_lStickX(Control), PSX_WUPC_FULL);
		*y = psx_unit(WUPC_lStickY(Control), PSX_WUPC_FULL);
	} else if (source->mask == R_STICK_AS_ANALOG) {
		*x = psx_unit(WUPC_rStickX(Control), PSX_WUPC_FULL);
		*y = psx_unit(WUPC_rStickY(Control), PSX_WUPC_FULL);
	} else
		return 0;
	return 1;
}

static int _GetKeys(int Control, BUTTONS * Keys, controller_config_t* config)
{
	wpad_scan_if_needed();
	controller_keys_rest(Keys);

	if (available(Control) == 0)
		return 0;

	return controller_map_keys(Keys, Control, config, getButtons(Control), controller_mask_held, read_stick);
}

static void refreshAvailable(void);

controller_t controller_WiiUPro =
{ 
	'P',
	PADTYPE_WII,
	_GetKeys,
	assign,
	pause,
	resume,
	rumble,
	refreshAvailable,
	{ 0, 0, 0, 0 },
	CONTROLLER_LIST(buttons),
	CONTROLLER_LIST(analog_sources),
	CONTROLLER_LIST(menu_combos),
	CONTROLLER_LIST(screenshot_combos),
	CONTROLLER_LIST(analog_combos),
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

	struct WUPCData* data = NULL;

	for (i = 0; i < 4; ++i)
	{
		data = WUPC_Data(i);

		controller_WiiUPro.available[i] = data != NULL ? 1 : 0;
	}
}

#endif // HW_RVL
