/* Host test of the menu's per-controller marker table (src/ui/libgui/FocusMarks.h): the player
 * number and label of a seat, the colors, and Turn.   focus_marks_test        exit status = failed checks */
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

	/* A page change: only the presser's marker carries over, and only to a per-controller page */
	CHECK(mark_carry_source(5, 0, 1) == 5);
	CHECK(mark_carry_source(0, 0, 1) == 0);
	CHECK(mark_carry_source(5, 1, 1) == -1);	/* shared page: one focus, nothing to carry */
	CHECK(mark_carry_source(5, 0, 0) == -1);	/* no place to put it */
	CHECK(mark_carry_source(-1, 0, 1) == -1);	/* a change nobody pressed for */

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

	printf("focus_marks: %d checks, %d failed\n", checks, failed);
	return failed > 255 ? 255 : failed;   /* an exit status is taken mod 256: 256 failures would pass */
}
