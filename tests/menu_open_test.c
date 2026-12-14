/* Host test of the in-game menu button's rules (src/wii/gc_input/menu_open.h, PlugPAD.c pad_menu_poll):
 * a press opens the menu once, a button still held when the game goes on needs a release first, and
 * Home counts on a controller with no seat and on a seated one whose mapping does not use it.
 *     menu_open_test        exit status = failed checks */
#include "../src/wii/gc_input/menu_open.h"

#include <stdio.h>

static int checks, failed;

#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
	unsigned prev = 0;
	int rearm = 1;

	/* The first poll of a game only takes note: a combination held at the start does not stop it */
	CHECK(menu_open_down(MENU_BIT_GC(0), &prev, &rearm) == 0);
	CHECK(menu_open_down(MENU_BIT_GC(0), &prev, &rearm) == 0);    /* still held */
	CHECK(menu_open_down(0, &prev, &rearm) == 0);                 /* let go */
	CHECK(menu_open_down(MENU_BIT_GC(0), &prev, &rearm) == MENU_BIT_GC(0));   /* pressed: opens */
	CHECK(menu_open_down(MENU_BIT_GC(0), &prev, &rearm) == 0);    /* held: once */

	/* Back in the game with it still held (resumeInput): no second stop until it is let go and pressed again */
	rearm = 1;
	CHECK(menu_open_down(MENU_BIT_GC(0), &prev, &rearm) == 0);
	CHECK(menu_open_down(MENU_BIT_GC(0), &prev, &rearm) == 0);
	CHECK(menu_open_down(0, &prev, &rearm) == 0);
	CHECK(menu_open_down(MENU_BIT_GC(0), &prev, &rearm) == MENU_BIT_GC(0));

	/* Let go in the menu and pressed again just after it: the rearm poll sees it released, the next press opens */
	menu_open_down(0, &prev, &rearm);
	prev = MENU_BIT_GC(0);   /* the last game poll saw it held */
	rearm = 1;
	CHECK(menu_open_down(0, &prev, &rearm) == 0);
	CHECK(menu_open_down(MENU_BIT_GC(0), &prev, &rearm) == MENU_BIT_GC(0));

	/* A second controller's press while the first is held still opens */
	CHECK(menu_open_down(MENU_BIT_GC(0) | MENU_BIT_WPAD(2), &prev, &rearm) == MENU_BIT_WPAD(2));
	CHECK(menu_open_down(MENU_BIT_GC(0) | MENU_BIT_WPAD(2) | MENU_BIT_HID | MENU_BIT_DRC | MENU_BIT_WUPC(3), &prev, &rearm)
	      == (MENU_BIT_HID | MENU_BIT_DRC | MENU_BIT_WUPC(3)));
	/* The bits are all different */
	CHECK((MENU_BIT_GC(3) & MENU_BIT_WPAD(0)) == 0 && (MENU_BIT_WPAD(3) & MENU_BIT_WUPC(0)) == 0 &&
	      (MENU_BIT_WUPC(3) & MENU_BIT_DRC) == 0 && (MENU_BIT_DRC & MENU_BIT_HID) == 0);

	/* Home in a mapping. The Wii Remote alone (controller-WiimoteNunchuk.c defaults): Start is Home (0x0080),
	 * so a seated remote keeps Home as Start and opens the menu with +&-; with the Nunchuk, Start is - and
	 * Select +, so Home is free. None (~0) uses no bit. */
	{
		/* libogc wpad.h: 2 0x0001, 1 0x0002, B 0x0004, A 0x0008, - 0x0010, Home 0x0080, Left 0x0100,
		 * Right 0x0200, Down 0x0400, Up 0x0800, + 0x1000; the Nunchuk's C 0x4000 and Z 0x2000. Order:
		 * Square Cross Circle Triangle R1 L1 R2 L2 R3 L3 DL DR DU DD Start Select fast-forward. */
		const unsigned home = 0x0080;
		const unsigned remote[] = { ~0u, 0x0002, 0x0001, ~0u, 0x1000, 0x0010, ~0u, ~0u, ~0u, ~0u,
		                            0x0800, 0x0400, 0x0200, 0x0100, 0x0080, ~0u, 0x0002 | 0x0001 };
		const unsigned nunchuk[] = { 0x0100, 0x0400, 0x0200, 0x0800, 0x0008, 0x2000, 0x0004, 0x4000, ~0u, ~0u,
		                             ~0u, ~0u, ~0u, ~0u, 0x0010, 0x1000, 0x1000 | 0x0010 };
		const unsigned fastf_home[] = { ~0u, 0x0080 };
		CHECK(menu_home_mapped(remote, sizeof remote / sizeof remote[0], home) == 1);
		CHECK(menu_home_mapped(nunchuk, sizeof nunchuk / sizeof nunchuk[0], home) == 0);
		CHECK(menu_home_mapped(fastf_home, 2, home) == 1);   /* Home as fast-forward is taken too */
		CHECK(menu_home_mapped(fastf_home, 1, home) == 0);   /* None alone */
	}
	CHECK(menu_home_counts(0, 0) == 1);   /* no seat: Home always */
	CHECK(menu_home_counts(0, 1) == 1);   /* no seat: the mapping drives nothing */
	CHECK(menu_home_counts(1, 0) == 1);   /* seated, Home unused */
	CHECK(menu_home_counts(1, 1) == 0);   /* seated, Home is a PlayStation button */

	/* An unseated Wii Remote, Dolphin's mo_wm_b case: B (no menu button) at 25 s, + and - at 35 s. B is not in the
	 * mask; the later +&- is a new press and opens. */
	prev = 0;
	rearm = 1;
	CHECK(menu_open_down(0, &prev, &rearm) == 0);                       /* the game's first poll */
	CHECK(menu_open_down(0, &prev, &rearm) == 0);                       /* B down: neither combo nor Home */
	CHECK(menu_open_down(0, &prev, &rearm) == 0);                       /* B up */
	CHECK(menu_open_down(MENU_BIT_WPAD(0), &prev, &rearm) == MENU_BIT_WPAD(0));   /* + and - */

	/* The same remote's Home at 25 s, then + and - at 35 s (mo_wm_b2, mo_wm_dbg). Home stops the game; the
	 * menu's first frame still reads that Home as down (WPAD_ButtonsDown is the game's last scan): HBC's HOME
	 * overlay opened over the menu and held the screen, so the +&- press never reached anything. Latched at
	 * the game's stop, it opens no overlay; a fresh Home in the menu still does. */
	{
		const unsigned home = 0x0080;   /* WPAD_BUTTON_HOME */
		int latched = 0;

		prev = 0;
		rearm = 1;
		CHECK(menu_open_down(0, &prev, &rearm) == 0);
		CHECK(menu_open_down(MENU_BIT_WPAD(0), &prev, &rearm) == MENU_BIT_WPAD(0));   /* Home: the menu */
		latched = 1;                                                     /* pauseInput: hbc_home_game_stopped */
		CHECK(menu_home_overlay(home, home, &latched) == 0);              /* first menu frame: stale down */
		CHECK(menu_home_overlay(home, 0, &latched) == 0);                 /* still held */
		CHECK(latched == 1);
		CHECK(menu_home_overlay(0, 0, &latched) == 0);                    /* let go */
		CHECK(latched == 0);
		CHECK(menu_home_overlay(home, home, &latched) == 1);              /* a new Home in the menu: the overlay */
		CHECK(menu_home_overlay(home, 0, &latched) == 0);                 /* held: once */

		/* Released before the menu's first frame: the latch only clears, a later press opens the overlay */
		latched = 1;
		CHECK(menu_home_overlay(0, 0, &latched) == 0 && latched == 0);
		CHECK(menu_home_overlay(home, home, &latched) == 1);

		/* A game stopped by something else (Reset, +&-) with no Home held: the latch clears on the first frame */
		latched = 1;
		CHECK(menu_home_overlay(0, 0, &latched) == 0 && latched == 0);
		CHECK(menu_home_overlay(0x0800u << 16, 0x0800u << 16, &latched) == 1);   /* a Classic Controller's Home */

		/* Back in the game, + and - on the same remote: a new press opens the menu again */
		rearm = 1;
		CHECK(menu_open_down(0, &prev, &rearm) == 0);
		CHECK(menu_open_down(MENU_BIT_WPAD(0), &prev, &rearm) == MENU_BIT_WPAD(0));
	}

	printf("menu_open: %d checks, %d failed\n", checks, failed);
	return failed;
}
