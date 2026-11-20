/* psx_analog_test.c - exhaustive check of WiiStation's analog-stick maths.
 *
 *     cc -O2 -o psx_analog_test tests/psx_analog_test.c -lm && ./psx_analog_test
 *
 * Runs on the host: psx_analog.h is plain C with no libogc in it, so the exact code the
 * Wii runs is the code under test here. This covers the maths; scripts/padtest.py covers
 * the live path through Dolphin, which this cannot see.
 *
 * What it asserts, for every driver's full input range:
 *   - rest reads exactly 128, so nothing drifts when the stick is let go;
 *   - the curve never goes backwards;
 *   - both ends are reached, so no part of the stick's travel is unreachable;
 *   - no long plateau, so no part of the stick's travel does nothing. This is the one
 *     that caught the real bug: a Classic Controller used to hit full deflection at about
 *     half its throw, because two separate gains were applied one after the other.
 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../Gamecube/gc_input/psx_analog.h"

/* Each driver's own raw-to-fraction conversion is in psx_analog.h, the file the drivers
 * include: the constants and functions named here are the ones the Wii runs, not copies.
 * What is not covered is which one a driver picks for which source; the padtest_dx
 * cells run the real drivers for that (scripts/padtest_dx.py). */
static uint8_t gc(int raw)       { return psx_analog(psx_unit(raw, GC_MAIN_FULL)); }
static uint8_t gc_c(int raw)     { return psx_analog(psx_unit(raw, GC_CSTICK_FULL)); }
static uint8_t classic(int raw)  { return psx_analog(psx_unit(raw, PSX_CLASSIC_FULL)); }   /* and the Nunchuk */
static uint8_t wupc(int raw)     { return psx_analog(psx_unit(raw, PSX_WUPC_FULL)); }
static uint8_t wiidrc(int raw)   { return psx_analog(psx_unit_drc(raw)); }
static uint8_t hid(int raw)      { return psx_analog(psx_unit_hid(raw)); }
#define DRC_DEADZONE PSX_DRC_DEADZONE

static int failures;

static void fail(const char *what, const char *detail)
{
	printf("  FAIL %s: %s\n", what, detail);
	failures++;
}

/* `lo`..`hi` is the driver's own full-travel range; `dead` is how much of it the driver
 * deliberately ignores around the centre, as a fraction (0 for everything but the GamePad). */
static void check(const char *name, uint8_t (*f)(int), int lo, int hi, float dead)
{
	char msg[160];
	int i, plateau = 0, worst = 0, worst_at = 0, span = hi - lo;
	/* A plateau is only a defect outside the dead zone, and a stick with many more raw
	 * steps than the PlayStation's 256 must repeat values -- allow for both. */
	int allowed = (span / 256) + 2 + (int)(span * dead);
	uint8_t prev = f(lo), v;

	if (f(0) != 128) {
		snprintf(msg, sizeof msg, "rest reads %u, not 128", f(0));
		fail(name, msg);
	}
	if (f(lo) != 0) {
		snprintf(msg, sizeof msg, "full one way reads %u, not 0", f(lo));
		fail(name, msg);
	}
	if (f(hi) != 255) {
		snprintf(msg, sizeof msg, "full the other way reads %u, not 255", f(hi));
		fail(name, msg);
	}
	for (i = lo + 1; i <= hi; i++) {
		v = f(i);
		if (v < prev) {
			snprintf(msg, sizeof msg, "curve goes backwards at raw %d (%u then %u)", i, prev, v);
			fail(name, msg);
			break;
		}
		plateau = (v == prev) ? plateau + 1 : 0;
		if (plateau > worst) { worst = plateau; worst_at = i; }
		prev = v;
	}
	if (worst > allowed) {
		snprintf(msg, sizeof msg, "%d raw steps around %d change nothing (allowed %d)",
			worst + 1, worst_at, allowed + 1);
		fail(name, msg);
	}
	printf("  %-22s raw %5d..%-5d  out %3u..%-3u  rest %3u  longest flat %d/%d\n",
		name, lo, hi, f(lo), f(hi), f(0), worst + 1, allowed + 1);
}

int main(void)
{
	uint8_t v;
	int i;

	printf("stick curves\n");
	check("GameCube",        gc,      -96,   96,   0.0f);
	check("GameCube C stick", gc_c,   -87,   87,   0.0f);
	/* A full push as Dolphin's pad model reads it (gates 0.794 and 0.722 of 127) must reach
	 * the end straight out, or Ape Escape takes no swing from the C stick */
	if (gc(101) != 255 || gc(-101) != 0) fail("GameCube", "a full push (101) does not reach the end");
	if (gc_c(92) != 255 || gc_c(-92) != 0) fail("GameCube C stick", "a full push (92) does not reach the end");
	check("Classic",         classic, -127,  127,  0.0f);
	check("Nunchuk (= Classic)", classic, -127, 127, 0.0f);
	check("USB pad axis",    hid,     -128,  127,  0.0f);
	check("Wii U Pro",       wupc,    -1024, 1024, 0.0f);
	check("Wii U GamePad",   wiidrc,  -75,   75,   DRC_DEADZONE);

	printf("gate to square\n");
	{
		/* The octagon's corners -- a full push in each of the 8 directions -- must reach the
		 * square's: 0 or 255 on a moved axis, 128 on an unmoved one. */
		int d;
		float x, y, prev, r;
		char msg[80];
		for (d = 0; d < 8; d++) {
			x = cosf(d * 3.14159265f / 4.0f);
			y = sinf(d * 3.14159265f / 4.0f);
			psx_square(&x, &y);
			if ((psx_analog(x) % 255 && psx_analog(x) != 128) || (psx_analog(y) % 255 && psx_analog(y) != 128)) {
				snprintf(msg, sizeof msg, "corner %d reads (%u, %u)", d, psx_analog(x), psx_analog(y));
				fail("gate to square", msg);
			}
		}
		x = y = 0.0f;
		psx_square(&x, &y);
		if (psx_analog(x) != 128 || psx_analog(y) != 128) fail("gate to square", "rest moved");
		/* Pushing further along any direction never comes back in. */
		for (d = 0; d < 64; d++) {
			prev = 0.0f;
			for (i = 1; i <= 100; i++) {
				x = cosf(d * 3.14159265f / 32.0f) * i / 100.0f;
				y = sinf(d * 3.14159265f / 32.0f) * i / 100.0f;
				psx_square(&x, &y);
				r = x * x + y * y;
				if (r < prev) { fail("gate to square", "goes backwards along a direction"); break; }
				prev = r;
			}
		}
		printf("  8 gate corners reach the square's; rest stays; outward stays outward\n");
	}

	printf("sensitivity\n");
	/* 1.0 must be the identity, or the default setting is not a 1:1 stick. */
	for (i = 0; i <= 255; i++)
		if (apply_sensitivity((uint8_t)i, 1.0f) != (uint8_t)i) {
			char msg[80];
			snprintf(msg, sizeof msg, "1.0 changed %d to %u", i, apply_sensitivity((uint8_t)i, 1.0f));
			fail("sensitivity", msg);
			break;
		}
	printf("  1.0 leaves all 256 values alone\n");

	/* Rest stays at rest at any setting. Below 1.0 the ends pull in -- that is what a
	 * lower sensitivity means -- so only 1.0 and above still have to reach them. */
	for (i = 1; i <= 40; i++) {
		float s = i / 10.0f;
		if (apply_sensitivity(128, s) != 128) fail("sensitivity", "rest moved");
		if (s >= 1.0f && (apply_sensitivity(0, s) != 0 || apply_sensitivity(255, s) != 255))
			fail("sensitivity", "an end stopped being reachable at or above 1.0");
	}
	printf("  0.1 .. 4.0 keep rest at 128; 1.0 and up still reach both ends\n");

	/* Above 1.0 the outer travel saturates -- that is the documented trade, so check it
	 * is a saturation and not a wrap. */
	v = apply_sensitivity(255, 2.0f);
	if (v != 255) fail("sensitivity", "2.0 did not saturate at 255");
	v = apply_sensitivity(0, 2.0f);
	if (v != 0) fail("sensitivity", "2.0 did not saturate at 0");
	printf("  2.0 saturates instead of wrapping\n");

	printf("stick as D-pad\n");
	{
		/* Every stick position: never two opposite directions, nothing inside the dead
		 * zone, and the same answer mirrored on both axes. */
		int x, y, d, n = 0;
		for (x = 0; x <= 255; x++)
			for (y = 0; y <= 255; y++) {
				d = stick_dpad(x, y);
				if ((d & 3) == 3 || (d & 12) == 12) { fail("stick dpad", "opposite directions"); x = 256; break; }
				if ((x - 128) * (x - 128) + (y - 128) * (y - 128) < STICK_DPAD_DEAD * STICK_DPAD_DEAD && d)
					{ fail("stick dpad", "pressed inside the dead zone"); x = 256; break; }
				if (x >= 1 && y >= 1) {   /* 1..255 mirrors about 128 */
					int m = stick_dpad(256 - x, y), e = (d & 3) | (d & 4 ? 8 : 0) | (d & 8 ? 4 : 0);
					if (m != e) { fail("stick dpad", "left and right are not mirrored"); x = 256; break; }
				}
				n += d != 0;
			}
		/* The 8 directions at full travel, in screen terms (0 is left/up) */
		if (stick_dpad(128, 0) != STICK_DPAD_UP || stick_dpad(128, 255) != STICK_DPAD_DOWN ||
		    stick_dpad(0, 128) != STICK_DPAD_LEFT || stick_dpad(255, 128) != STICK_DPAD_RIGHT)
			fail("stick dpad", "a full cardinal push is not exactly its direction");
		if (stick_dpad(0, 0) != (STICK_DPAD_UP | STICK_DPAD_LEFT) ||
		    stick_dpad(255, 255) != (STICK_DPAD_DOWN | STICK_DPAD_RIGHT))
			fail("stick dpad", "a full diagonal is not its two directions");
		/* 20 degrees off straight up is still only Up; 25 degrees is the diagonal */
		if (stick_dpad(128 + (int)(120 * sinf(0.349f)), 128 - (int)(120 * cosf(0.349f))) != STICK_DPAD_UP)
			fail("stick dpad", "20 degrees off up is not Up alone");
		if (stick_dpad(128 + (int)(120 * sinf(0.436f)), 128 - (int)(120 * cosf(0.436f))) != (STICK_DPAD_UP | STICK_DPAD_RIGHT))
			fail("stick dpad", "25 degrees off up is not Up+Right");
		printf("  %d of 65536 positions press a direction; no opposites, none at rest, mirrored\n", n);
	}

	printf("co-op mixing\n");
	{
		int a, b;
		/* any allowed press wins, a press outside the layout never reaches the pad */
		if (coop_buttons(0xFFFF, 0xFFFE, 0x0001) != 0xFFFE) fail("co-op", "an allowed press was lost");
		if (coop_buttons(0xFFFF, 0xFFFE, 0xFFFE) != 0xFFFF) fail("co-op", "a press outside the layout got through");
		if (coop_buttons(0xFFFE, 0xFFFF, 0xFFFF) != 0xFFFE) fail("co-op", "a second player released the first one's press");
		/* the stick: the larger push wins, either way round, and rest never beats a push */
		for (a = 0; a <= 255; a++)
			for (b = 0; b <= 255; b++) {
				int r = coop_axis((uint8_t)a, (uint8_t)b), da = a - 128, db = b - 128;
				int want = (db < 0 ? -db : db) > (da < 0 ? -da : da) ? b : a;
				if (r != want) { fail("co-op", "the stick is not the larger push"); a = 256; break; }
			}
		if (coop_axis(128, 200) != 200 || coop_axis(200, 128) != 200 || coop_axis(10, 240) != 10)
			fail("co-op", "a stick at rest or a smaller push won");
		printf("  presses combine within each layout; the larger stick push wins\n");
	}

	printf("one stick path: D-pad, Y, gate\n");
	{
		uint8_t px, py;
		float x, y;
		/* The D-pad as a stick, in the order controller_stick() feeds it: psx_dpad_unit, then
		 * psx_stick_out ungated. Up is +y and reads 0 unless Y is inverted. */
		struct { int u, d, l, r, inv; int ex, ey; const char *what; } dp[] = {
			{ 0, 0, 0, 0, 0, 128, 128, "rest is not 128" },
			{ 1, 0, 1, 0, 0,   0,   0, "up-left is not the corner" },
			{ 0, 1, 0, 1, 0, 255, 255, "down-right is not the corner" },
			{ 1, 1, 1, 1, 0, 128, 128, "opposite directions do not cancel" },
			{ 1, 0, 0, 0, 0, 128,   0, "up is not full travel on Y only" },
			{ 1, 0, 0, 0, 1, 128, 255, "Y inversion did not flip up" },
			{ 0, 0, 1, 0, 1,   0, 128, "Y inversion moved X or rest" },
		};
		unsigned i;
		for (i = 0; i < sizeof dp / sizeof dp[0]; i++) {
			psx_dpad_unit(dp[i].u, dp[i].d, dp[i].l, dp[i].r, &x, &y);
			psx_stick_out(x, y, 0, dp[i].inv, &px, &py);
			if (px != dp[i].ex || py != dp[i].ey) fail("dpad stick", dp[i].what);
		}
		/* A stick pushed full up-right is up (0) and right (255); inverted, down. */
		psx_stick_out(1.0f, 1.0f, 0, 0, &px, &py);
		if (px != 255 || py != 0) fail("stick out", "up-right is not (255, 0)");
		psx_stick_out(1.0f, 1.0f, 0, 1, &px, &py);
		if (px != 255 || py != 255) fail("stick out", "inverted up-right is not (255, 255)");
		/* The gate: a full diagonal of a Classic or GameCube stick (about 0.71 each way) reaches the
		 * square's corner; an ungated reading, tilt or the pointer, does not get stretched. */
		x = y = 0.70710678f;
		psx_stick_out(x, y, 1, 0, &px, &py);
		if (px != 255 || py != 0) fail("stick out", "a gated full diagonal does not reach the corner");
		psx_stick_out(x, y, 0, 0, &px, &py);
		if (px >= 250 || py <= 5) fail("stick out", "an ungated diagonal was stretched");
		psx_stick_out(0.0f, 0.0f, 1, 0, &px, &py);
		if (px != 128 || py != 128) fail("stick out", "a gated rest is not 128");
		printf("  D-pad corners/cancel/invert; the gate stretches gated sticks only\n");
	}

	printf("tilt, wheel, pointer\n");
	{
		float u;
		if (psx_tilt_unit(0.0f) != 0.0f || psx_tilt_unit(PSX_TILT_DEAD_DEG) != 0.0f ||
		    psx_tilt_unit(-PSX_TILT_DEAD_DEG) != 0.0f) fail("tilt", "the dead zone is not zero");
		if (psx_tilt_unit(PSX_TILT_FULL_DEG) != 1.0f || psx_tilt_unit(90.0f) != 1.0f ||
		    psx_tilt_unit(-PSX_TILT_FULL_DEG) != -1.0f || psx_tilt_unit(-90.0f) != -1.0f)
			fail("tilt", "45 degrees and beyond is not full travel");
		/* 24 degrees is exactly halfway between the dead zone and full: (24 - 3) / 42 */
		if (psx_analog(psx_tilt_unit(24.0f)) != 192 || psx_analog(psx_tilt_unit(-24.0f)) != 64)
			fail("tilt", "halfway tilt does not read 192 / 64");
		for (u = 0.0f; u <= 90.0f; u += 0.25f) {
			if (psx_tilt_unit(-u) != -psx_tilt_unit(u)) { fail("tilt", "not symmetric"); break; }
			if (psx_tilt_unit(u) < psx_tilt_unit(u - 0.25f) && u > 0.0f) { fail("tilt", "not monotonic"); break; }
		}
		if (psx_analog(psx_tilt_unit(PSX_TILT_FULL_DEG)) != 255 || psx_analog(psx_tilt_unit(-PSX_TILT_FULL_DEG)) != 0)
			fail("tilt", "full tilt does not reach 0 and 255");

		/* The wheel: the gravity component is the sine of the angle, so 45 degrees (0.7071 g) is
		 * full travel, a level wheel and the dead zone rest, and more than 1 g (noise) clamps */
		if (psx_analog(psx_tilt_g(0.0f)) != 128 || psx_analog(psx_tilt_g(0.05f)) != 128)
			fail("wheel", "a level wheel is not 128");
		if (psx_analog(psx_tilt_g(0.70710678f)) != 255 || psx_analog(psx_tilt_g(-0.70710678f)) != 0)
			fail("wheel", "a wheel turned 45 degrees does not reach 0 and 255");
		if (psx_analog(psx_tilt_g(1.0f)) != 255 || psx_analog(psx_tilt_g(-1.3f)) != 0)
			fail("wheel", "1 g or more does not clamp to the ends");
		for (u = -1.0f; u < 1.0f; u += 0.01f)
			if (psx_tilt_g(u + 0.01f) < psx_tilt_g(u)) { fail("wheel", "not monotonic"); break; }

		/* The pointer: sensor centre rests, the edges reach the ends (past them is clamped), +y up */
		if (psx_analog(psx_unit_ir_x(512)) != 128 || psx_analog(psx_unit_ir_y(384)) != 128)
			fail("pointer", "the sensor centre is not 128");
		if (psx_analog(psx_unit_ir_x(0)) != 0 || psx_analog(psx_unit_ir_x(1023)) != 255)
			fail("pointer", "the sensor's left and right edges do not reach 0 and 255");
		if (psx_unit_ir_y(0) <= 0.0f || psx_analog(psx_unit_ir_y(0)) != 255 || psx_analog(psx_unit_ir_y(767)) != 0)
			fail("pointer", "the top edge is not +y, or the edges do not reach the ends");
		printf("  tilt dead zone, 45 degrees full; wheel from gforce; pointer edges\n");
	}

	printf(failures ? "\n%d checks failed\n" : "\n0 checks failed\n", failures);
	return failures ? 1 : 0;
}
