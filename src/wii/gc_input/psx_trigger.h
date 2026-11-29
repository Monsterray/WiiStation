/**
 * WiiStation - psx_trigger.h
 *
 * Instant Trigger, as a pure function every driver with analog shoulder triggers calls.
 *
 * A GameCube pad reports L/R as pressed only when the trigger reaches its click at the end of
 * the pull, and a Classic Controller does the same (its FULL_L / FULL_R bits). With Instant
 * Trigger on, the trigger also counts as pressed once its analog value passes TRIGGER_ON, so
 * a light pull fires whatever PlayStation button L/R is mapped to. With it off the result is
 * the digital bit alone, exactly as before.
 *
 * It is a latch (hysteresis): pressed from TRIGGER_ON up, released only at TRIGGER_OFF and
 * below, so a trigger resting near the threshold, or a noisy one, does not chatter. The
 * latch is one flag per trigger, kept by the driver.
 *
 * Plain C with no libogc in it, so tests/psx_trigger_test.c runs the code the Wii runs.
 */

#ifndef PSX_TRIGGER_H
#define PSX_TRIGGER_H

/* The analog value is 0 (released) .. 255 (fully pulled): each driver scales its own range.
 * TRIGGER_ON is 40 of 255 (16%): well above a resting GameCube trigger's noise once libogc
 * has taken the origin off (a few counts), and a light touch on a Classic Controller (its
 * shoulder reports 0..31, so 6 of 31). TRIGGER_OFF is 24 (9%): a 16-count band, wider than
 * the noise, narrow enough that a half-released trigger lets go. The GameCube click point
 * itself was not measured on hardware (no Wii time); Dolphin's pad model clicks at 90%. */
#define TRIGGER_ON  40
#define TRIGGER_OFF 24

/* One trigger's latch. 'digital' is the controller's own click; 'analog' the 0..255 value;
 * 'instant' the setting. Returns whether the trigger counts as pressed. */
static inline int trigger_pressed(unsigned char *latch, int digital, int analog, int instant)
{
	if (!instant) {
		*latch = 0;   /* nothing is held over from a time the setting was on */
		return digital != 0;
	}
	if (analog >= TRIGGER_ON) *latch = 1;
	else if (analog <= TRIGGER_OFF) *latch = 0;
	return digital != 0 || *latch;
}

#endif
