/* The rules of the in-game menu button (PlugPAD.c pad_menu_poll), plain C so that the host test
 * (tests/menu_open_test.c) runs the code the Wii runs.
 *
 * Every controller the Wii has connected opens the menu, seated or not (Monty, 2026-12-11: nothing may
 * be stuck in a game). Each one is read once per emulated vblank, whatever the game polls:
 *   - its mapping's menu combination (Configure Buttons; every mapping has one, the lists have no None);
 *   - its Home button (Wii Remote, Classic Controller, Wii U Pro Controller, Wii U GamePad), unless the
 *     controller is seated and its mapping gives Home to a PlayStation button or to fast-forward (the Wii
 *     Remote alone: Home is Start). A controller on no seat drives nothing, so its Home is always free.
 * The menu opens when one of them goes down: a button still held when the game goes on again (the
 * press that left the menu, the combination that brought the achievements book back) must be let go
 * first, or the game would stop again at once. */
#ifndef MENU_OPEN_H
#define MENU_OPEN_H

/* Bits of the poll's mask: one per physical controller */
#define MENU_BIT_GC(chan)   (1u << (chan))         /* GameCube pads 1..4 */
#define MENU_BIT_WPAD(chan) (1u << (4 + (chan)))   /* Wii Remotes 1..4, with or without an extension */
#define MENU_BIT_WUPC(chan) (1u << (8 + (chan)))   /* Wii U Pro Controllers 1..4 */
#define MENU_BIT_DRC        (1u << 12)             /* the Wii U GamePad */
#define MENU_BIT_HID        (1u << 13)             /* the USB pad */

/* The controllers whose menu button went down since the last poll. *prev holds the last poll's mask;
 * *rearm (set when the game goes on) makes this poll only take note of what is held. */
static inline unsigned menu_open_down(unsigned now, unsigned *prev, int *rearm)
{
	unsigned down = now & ~*prev;
	if (*rearm) {
		down = 0;
		*rearm = 0;
	}
	*prev = now;
	return down;
}

/* Does one of a mapping's entries (masks[0..n-1], ~0 = None) use the Home bit? */
static inline int menu_home_mapped(const unsigned *masks, int n, unsigned home)
{
	int i;
	for (i = 0; i < n; i++)
		if (masks[i] != ~0u && (masks[i] & home))
			return 1;
	return 0;
}

/* Does Home open the menu? Always on a controller with no seat; on a seated one, unless its mapping uses it. */
static inline int menu_home_counts(int seated, int mapped)
{
	return !seated || !mapped;
}

/* In WiiStation's menu, a Wii Remote's Home opens HBC's HOME overlay (hbc_home.c hbc_home_menu_frame).
 * The Home that stopped the game must not open it too: the menu's first frame still sees that press
 * as new (WPAD_ButtonsDown is from the last scan, the game's), and the overlay then took the screen,
 * so the game stopped behind it and nothing else reached the menu. The game stopping sets *latched;
 * a latched Home opens nothing until every Home is let go. held, down: the Home bits of the remotes. */
static inline int menu_home_overlay(unsigned held, unsigned down, int *latched)
{
	if (*latched) {
		if (!held)
			*latched = 0;
		return 0;
	}
	return down != 0;
}

#endif
