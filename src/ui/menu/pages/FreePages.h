/**
 * WiiStation - pages/FreePages.h
 *
 * The rectangles of the two pages that are a controller picture: Configure Buttons and Customize Co-Op. Each
 * button is a free button (menu::engine::FreeButton) at its own place; the page's focus is the engine's geometry
 * rule over them. The frames (ConfigureButtonsFrame.cpp, CustomizeCoopFrame.cpp) put their buttons here and the
 * host test (tests/menu_pages_test.cpp) lays the same rectangles out and checks the focus graph, so a button
 * moved by hand that no longer links right fails on the host.
**/

#ifndef FREEPAGES_H
#define FREEPAGES_H

struct FreeRect
{
	const char	*name;
	float		x, y, w, h;
};

/* Configure Buttons: button i of the page, in the frame's order. */
#define CB_BUTTONS 32
static const FreeRect CB_RECT[CB_BUTTONS] =
{
	{ "Pad",           20.0f,  20.0f, 280.0f, 40.0f },   /* a Cycle (Next Pad) */
	{ "Built-in",     500.0f,  68.0f, 120.0f, 40.0f },
	{ "Slot",          20.0f,  68.0f, 220.0f, 40.0f },   /* a Cycle */
	{ "Load",         250.0f,  68.0f,  80.0f, 40.0f },
	{ "Save",         340.0f,  68.0f,  80.0f, 40.0f },
	{ "Menu combo",    15.0f, 135.0f, 110.0f, 40.0f },
	{ "L1",           140.0f, 130.0f,  80.0f, 40.0f },
	{ "L2",           140.0f, 180.0f,  80.0f, 40.0f },
	{ "Select",       235.0f, 140.0f,  80.0f, 40.0f },
	{ "Start",        325.0f, 140.0f,  80.0f, 40.0f },
	{ "R1",           420.0f, 130.0f,  80.0f, 40.0f },
	{ "R2",           420.0f, 180.0f,  80.0f, 40.0f },
	{ "D-up",          75.0f, 250.0f,  80.0f, 40.0f },
	{ "D-left",        30.0f, 300.0f,  80.0f, 40.0f },
	{ "D-right",      120.0f, 300.0f,  80.0f, 40.0f },
	{ "D-down",        75.0f, 350.0f,  80.0f, 40.0f },
	{ "Triangle",     485.0f, 250.0f,  80.0f, 40.0f },
	{ "Square",       440.0f, 300.0f,  80.0f, 40.0f },
	{ "Circle",       530.0f, 300.0f,  80.0f, 40.0f },
	{ "Cross",        485.0f, 350.0f,  80.0f, 40.0f },
	{ "Stick L",      160.0f, 345.0f, 100.0f, 40.0f },
	{ "Stick R",      380.0f, 345.0f, 100.0f, 40.0f },
	{ "Invert Y L",    95.0f, 395.0f, 130.0f, 40.0f },
	{ "Invert Y R",   415.0f, 395.0f, 130.0f, 40.0f },
	{ "L3",           235.0f, 395.0f,  80.0f, 40.0f },
	{ "R3",           325.0f, 395.0f,  80.0f, 40.0f },
	{ "Sens +",       325.0f, 340.0f,  50.0f, 40.0f },
	{ "Sens -",       265.0f, 340.0f,  50.0f, 40.0f },
	{ "Fast Forward", 515.0f, 135.0f, 110.0f, 40.0f },
	{ "Light Gun",    430.0f,  20.0f, 190.0f, 40.0f },   /* a Cycle (Wiimote only) */
	{ "Screenshot",    15.0f, 205.0f, 110.0f, 40.0f },
	{ "ANALOG",       515.0f, 205.0f, 110.0f, 40.0f },
};

/* Customize Co-Op: the presets in two rows of three (0..2 at y=12, 3..5 at y=50, clear of the title), then the
 * PlayStation buttons where Configure Buttons puts them. */
#define COOP_PRESET_COUNT 6
#define COOP_INDICATORS 18
static inline FreeRect coopPresetRect(int i)
{
	const FreeRect r = { "Preset", 20.0f + 205.0f * (i % 3), i < 3 ? 12.0f : 50.0f, 190.0f, 34.0f };
	return r;
}
static const FreeRect COOP_RECT[COOP_INDICATORS] =
{
	{ "L1",      140, 130,  80, 40 }, { "L2",      140, 180,  80, 40 }, { "Select",  235, 140,  80, 40 },
	{ "Start",   325, 140,  80, 40 }, { "R1",      420, 130,  80, 40 }, { "R2",      420, 180,  80, 40 },
	{ "Up",       75, 230,  80, 40 }, { "Left",     30, 280,  80, 40 }, { "Right",   120, 280,  80, 40 },
	{ "Down",     75, 330,  80, 40 }, { "Tri",     485, 230,  80, 40 }, { "Squ",     440, 280,  80, 40 },
	{ "Cir",     530, 280,  80, 40 }, { "Cro",     485, 330,  80, 40 }, { "L Stick", 160, 345, 100, 40 },
	{ "R Stick", 380, 345, 100, 40 }, { "L3",      235, 395,  80, 40 }, { "R3",      325, 395,  80, 40 },
};

#endif
