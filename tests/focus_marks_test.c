/* Host test of the menu's input rules (src/ui/libgui/FocusMarks.h): the player number, label and color
 * of a seat (each pointer's hand), the one focus, Turn, the hover owner, a pointer's presses, and the
 * Players board's drags.   focus_marks_test        exit status = failed checks */
#include "../src/ui/libgui/FocusMarks.h"

#include <stdio.h>
#include <string.h>

static int checks, failed;

#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int label_is(int port, int slot, int tap, const char *want)
{
	char l[4];
	mark_label(l, port, slot, tap);
	return strcmp(l, want) == 0;
}

int main(void)
{
	int p, s;

	/* No multitap: port 1 is player 1, port 2 is player 2; labels "1" and "2" */
	CHECK(mark_player(0, 0, 0) == 1);
	CHECK(mark_player(0, 1, 0) == 2);
	CHECK(label_is(0, 0, 0, "1") && label_is(1, 0, 0, "2"));

	/* A multitap on port 1 only: its slots are players 1..4, the plain port 2 is player 5 */
	for (s = 0; s < 4; s++)
		CHECK(mark_player(1, 0, s) == s + 1);
	CHECK(mark_player(1, 1, 0) == 5);
	CHECK(label_is(0, 0, 1, "1A") && label_is(0, 3, 1, "1D"));
	CHECK(label_is(1, 0, 0, "2"));

	/* A multitap on both: 1A..1D = 1..4, 2A..2D = 5..8 */
	for (s = 0; s < 4; s++)
		CHECK(mark_player(1, 1, s) == 5 + s);
	CHECK(label_is(1, 0, 1, "2A") && label_is(1, 3, 1, "2D"));

	/* A multitap on port 2 only: port 1 is player 1, slots 2A..2D are players 2..5 */
	for (s = 0; s < 4; s++)
		CHECK(mark_player(0, 1, s) == 2 + s);

	/* The colors differ; index 0 (no seat) is the gray */
	CHECK(markColors[0].r == markColors[0].g && markColors[0].g == markColors[0].b);
	CHECK(markColors[1].r == 0 && markColors[1].g == 140 && markColors[1].b == 255);   /* 1 blue */
	CHECK(markColors[2].r == 255 && markColors[2].g == 56 && markColors[2].b == 56);    /* 2 red */
	CHECK(markColors[3].r == 16 && markColors[3].g == 189 && markColors[3].b == 13);    /* 3 green */
	CHECK(markColors[4].r == 255 && markColors[4].g == 156 && markColors[4].b == 0);    /* 4 orange */
	CHECK(markColors[8].r == 235 && markColors[8].g == 80 && markColors[8].b == 150);   /* 8 pink */
	for (p = 1; p < 9; p++)
		for (s = p + 1; s < 9; s++)
			CHECK(memcmp(&markColors[p], &markColors[s], 3) != 0);

	/* A page change (one focus, 2026-12-09): lit on the new page after a press, or when a Back returns it */
	CHECK(mark_focus_shown(1, 0, 1));
	CHECK(mark_focus_shown(0, 1, 1));		/* a Back from code returns it to its button */
	CHECK(!mark_focus_shown(0, 0, 1));		/* the menu just opened, nobody pressed: hidden */
	CHECK(!mark_focus_shown(1, 1, 0));		/* no place to put it */

	/* A key press on the one focus: the first only shows it, B is Back at once, then presses move and press */
	CHECK(mark_key_press(0, 0, 0) == MARK_KEY_NONE && mark_key_press(1, 0, 0) == MARK_KEY_NONE);
	CHECK(mark_key_press(0, 1, 0) == MARK_KEY_SHOW);	/* a direction, A or Start while hidden: shows it only */
	CHECK(mark_key_press(0, 1, 1) == MARK_KEY_BACK);	/* B while hidden: the page's Back */
	CHECK(mark_key_press(1, 1, 0) == MARK_KEY_PRESS);
	CHECK(mark_key_press(1, 1, 1) == MARK_KEY_PRESS);	/* B on a lit button: its own Back */

	/* Turn (2026-12-09): every page key (L / R, ZL / ZR, a Wii Remote's - / +) is a page-key Turn, which steps the
	 * explorer's source tab; an explorer row's Left / Right (pressTurn) is a Turn that turns its page */
	{
		int k = -1;
		CHECK(mark_turn(1, 0, 0, &k) == -1 && k == 1);		/* L, ZL or - : the previous tab */
		CHECK(mark_turn(0, 1, 0, &k) == 1 && k == 1);		/* R, ZR or + : the next tab */
		CHECK(mark_turn(0, 0, -1, &k) == -1 && k == 0);		/* a row's Left: the previous page */
		CHECK(mark_turn(0, 0, 1, &k) == 1 && k == 0);		/* a row's Right: the next page */
		CHECK(mark_turn(1, 1, 0, &k) == 0 && k == 0);		/* previous and next at once: neither */
		CHECK(mark_turn(0, 0, 0, &k) == 0 && k == 0);		/* nothing pressed */
		CHECK(mark_turn(1, 0, 1, &k) == 0 && k == 0);		/* a page key and a row the other way: neither */
		CHECK(mark_turn(0, 1, 1, &k) == 1 && k == 0);		/* the same way from both: the page (not the tab) */
	}

	/* The remote that runs the page: the first one aimed at the screen */
	/* The pointer's x: 4:3 as libogc gives it; 16:9 spans -104..744, the middle stays */
	CHECK(mark_pointer_x(0, 0) == 0 && mark_pointer_x(640, 0) == 640 && mark_pointer_x(123.5f, 0) == 123.5f);
	CHECK(mark_pointer_x(0, 1) == -104 && mark_pointer_x(640, 1) == 744 && mark_pointer_x(320, 1) == 320);
	CHECK(mark_pointer_x(160, 1) == 108);	/* a quarter in: 848 / 4 - 104 */

	CHECK(mark_lowest_chan(0) == -1);
	CHECK(mark_lowest_chan(1) == 0);
	CHECK(mark_lowest_chan(0xf) == 0);
	CHECK(mark_lowest_chan(0xc) == 2);
	CHECK(mark_lowest_chan(0x8) == 3);
	CHECK(mark_lowest_chan(0xf0) == -1);	/* no channel past the fourth */

	/* A pointer moved: more than MARK_HOVER_MOVE from its anchor on either axis; a hand's shake is no move */
	CHECK(!mark_pointer_moved(100, 100, 100, 100));
	CHECK(!mark_pointer_moved(100, 100, 108, 92));
	CHECK(mark_pointer_moved(100, 100, 111, 100) && mark_pointer_moved(100, 100, 100, 89));
	CHECK(mark_pointer_moved(-104, 0, -80, 0));	/* 16:9 x left of 0 */

	/* The hover rule (Q6): the remote that last moved or pressed owns the hover */
	CHECK(mark_hover_owner(-1, 0, 0, 0) == -1);			/* nobody aimed */
	CHECK(mark_hover_owner(2, 0, 0, 0) == -1);			/* the owner left the screen, nobody else aimed */
	CHECK(mark_hover_owner(-1, 0xa, 0, 0) == 1);			/* nobody moved yet: the lowest aimed */
	CHECK(mark_hover_owner(3, 0xa, 0, 0) == 3);			/* everyone still: the owner keeps it */
	CHECK(mark_hover_owner(3, 0xa, 0x2, 0) == 1);			/* remote 2 moves: it takes the hover */
	CHECK(mark_hover_owner(3, 0xa, 0xa, 0) == 3);			/* both move: the owner keeps it */
	CHECK(mark_hover_owner(3, 0xa, 0x8, 0x2) == 1);			/* a press beats a move */
	CHECK(mark_hover_owner(1, 0xa, 0, 0x8) == 3);			/* the other one presses: it takes the hover */
	CHECK(mark_hover_owner(1, 0xa, 0, 0xa) == 1);			/* both press: the owner keeps it */
	CHECK(mark_hover_owner(1, 0x8, 0, 0) == 3);			/* the owner left: the one still aimed */
	CHECK(mark_hover_owner(0, 0x1, 0x2, 0x2) == 0);			/* moves and presses of a remote not aimed count for nothing */
	CHECK(mark_hover_owner(7, 0x4, 0, 0) == 2 && mark_hover_owner(0, 0xf0, 0xf0, 0xf0) == -1);
	for (unsigned a = 0; a < 16; a++)
		for (int o = -1; o < 4; o++) {
			const int w = mark_hover_owner(o, a, a, 0);
			CHECK(a ? (w >= 0 && (a & (1u << w))) : w == -1);	/* always an aimed remote, or none */
		}

	/* The pointer takes the focus when it comes onto a button, or moves or presses on it; resting, it leaves the
	 * D-pad's focus alone */
	CHECK(mark_hover_takes(1, 1, 0) && mark_hover_takes(1, 0, 1));
	CHECK(!mark_hover_takes(1, 0, 0));
	CHECK(!mark_hover_takes(0, 1, 1));

	/* A pointer's A and B: A+B is a drag, so neither counts while the other is held */
	CHECK(mark_pointer_press(1, 1) == 1);		/* A */
	CHECK(mark_pointer_press(2, 2) == 2);		/* B */
	CHECK(mark_pointer_press(3, 1) == 0);		/* A down while B is held: the drag, no Select */
	CHECK(mark_pointer_press(3, 2) == 0);		/* B down while A is held: no Back */
	CHECK(mark_pointer_press(3, 3) == 0);		/* both on one frame */
	CHECK(mark_pointer_press(1, 0) == 0 && mark_pointer_press(3, 0) == 0);	/* held, nothing new */

	/* The Players board's drags, one per remote, at the same time (A+B held on a Mii; let go drops it) */
	{
		int hand[4] = { -1, -1, -1, -1 }, mii = 99;
		CHECK(mark_drag_step(hand, 0, 1, 0, 5, &mii) == MARK_DRAG_NONE && mii == -1);	/* A+B not held */
		CHECK(mark_drag_step(hand, 0, 1, 1, -1, &mii) == MARK_DRAG_NONE);		/* held over nothing */
		CHECK(mark_drag_step(hand, 0, 0, 1, 5, &mii) == MARK_DRAG_NONE);		/* not aimed */
		CHECK(mark_drag_step(hand, 0, 1, 1, 5, &mii) == MARK_DRAG_TAKE && mii == 5 && hand[0] == 5);
		CHECK(mark_drag_step(hand, 1, 1, 1, 5, &mii) == MARK_DRAG_NONE && hand[1] == -1);	/* player 2 cannot take player 1's Mii */
		CHECK(mark_drag_step(hand, 1, 1, 1, 7, &mii) == MARK_DRAG_TAKE && hand[1] == 7);	/* ...but its own, at the same time */
		CHECK(mark_drag_step(hand, 0, 1, 1, 7, &mii) == MARK_DRAG_NONE && hand[0] == 5);	/* still holding: no swap */
		CHECK(mark_drag_step(hand, 1, 1, 0, 7, &mii) == MARK_DRAG_DROP && mii == 7 && hand[1] == -1);	/* player 2 lets go */
		CHECK(hand[0] == 5);								/* player 1 still holds theirs */
		CHECK(mark_drag_step(hand, 0, 0, 1, -1, &mii) == MARK_DRAG_LOST && mii == 5 && hand[0] == -1);	/* off screen: back */
		CHECK(mark_drag_step(hand, 2, 1, 1, 5, &mii) == MARK_DRAG_TAKE && hand[2] == 5);	/* free again: anyone takes it */
		CHECK(mark_drag_step(hand, 3, 1, 1, 9, &mii) == MARK_DRAG_TAKE);
		CHECK(mark_drag_step(hand, 3, 1, 0, -1, &mii) == MARK_DRAG_DROP && mii == 9);
		CHECK(mark_drag_step(hand, 4, 1, 1, 1, &mii) == MARK_DRAG_NONE && mark_drag_step(hand, -1, 1, 1, 1, &mii) == MARK_DRAG_NONE);
	}

	printf("focus_marks: %d checks, %d failed\n", checks, failed);
	return failed > 255 ? 255 : failed;   /* an exit status is taken mod 256: 256 failures would pass */
}
