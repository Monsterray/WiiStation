/* psx_trigger_test.c - Instant Trigger (Gamecube/gc_input/psx_trigger.h).
 *
 *     cc -O2 -o psx_trigger_test tests/psx_trigger_test.c && ./psx_trigger_test
 *
 * psx_trigger.h is plain C, so the code the drivers run is the code under test. What is not
 * covered is which analog value each driver passes in; scripts/padtest_dx.py runs the real
 * GameCube driver through Dolphin for that.
 *
 * Asserts: setting off, only the digital click counts, at any analog value; setting on, below
 * TRIGGER_ON a trigger is not pressed, from TRIGGER_ON it is; it lets go only at TRIGGER_OFF
 * and below (the band in between holds whichever state it had); the digital click still presses
 * on its own; switching the setting off drops a held latch.
 */
#include <stdio.h>

#include "../Gamecube/gc_input/psx_trigger.h"

static int failures;

static void check(int ok, const char *what, int a, int b)
{
	if (!ok) { printf("  FAIL %s (%d, %d)\n", what, a, b); failures++; }
}

int main(void)
{
	unsigned char latch;
	int v, pressed;

	/* off: the digital click alone, whatever the analog value says */
	for (v = 0; v <= 255; v++) {
		latch = 0;
		check(!trigger_pressed(&latch, 0, v, 0), "off, no click, never pressed", v, 0);
		check(trigger_pressed(&latch, 1, v, 0), "off, click, pressed", v, 1);
	}

	/* on, rising from rest: pressed exactly from TRIGGER_ON up */
	for (v = 0; v <= 255; v++) {
		latch = 0;
		pressed = trigger_pressed(&latch, 0, v, 1);
		check(pressed == (v >= TRIGGER_ON), "on, rising", v, pressed);
	}

	/* on, falling from a full pull: held down to TRIGGER_OFF + 1, let go at TRIGGER_OFF */
	for (v = 255; v >= 0; v--) {
		latch = 0;
		trigger_pressed(&latch, 0, 255, 1);
		pressed = trigger_pressed(&latch, 0, v, 1);
		check(pressed == (v > TRIGGER_OFF), "on, falling", v, pressed);
	}

	/* the band: a trigger wobbling inside it does not chatter, either side */
	latch = 0;
	for (v = TRIGGER_OFF + 1; v < TRIGGER_ON; v++)
		check(!trigger_pressed(&latch, 0, v, 1), "band from rest stays released", v, 0);
	trigger_pressed(&latch, 0, TRIGGER_ON, 1);
	for (v = TRIGGER_OFF + 1; v < TRIGGER_ON; v++)
		check(trigger_pressed(&latch, 0, v, 1), "band after a press stays pressed", v, 1);

	/* the click presses by itself, with the setting on, at any value */
	latch = 0;
	check(trigger_pressed(&latch, 1, 0, 1), "on, click at 0", 0, 1);

	/* off drops a latch left from a time it was on */
	latch = 0;
	trigger_pressed(&latch, 0, 255, 1);
	check(!trigger_pressed(&latch, 0, TRIGGER_OFF + 5, 0), "off clears the latch", 0, 0);
	check(!trigger_pressed(&latch, 0, TRIGGER_OFF + 5, 1), "and it stays clear when on again in the band", 0, 0);

	check(TRIGGER_OFF < TRIGGER_ON, "the band has a width", TRIGGER_OFF, TRIGGER_ON);

	if (failures) { printf("psx_trigger_test: %d FAILED\n", failures); return 1; }
	printf("psx_trigger_test: ok\n");
	return 0;
}
