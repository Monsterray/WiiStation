/* seats.h - the seat arithmetic of the virtual controllers, in one place. Pure: no libogc, no
 * globals, so tests/seats_test.c checks it on the host (C and C++).
 *
 * A seat is a virtual controller (controller.h virtualControllers[]):
 *     0, 1     PlayStation ports 1 and 2
 *     2..5     multitap on port 1, slots A..D
 *     6..9     multitap on port 2, slots A..D
 *     10..17   Co-Op players 1..8 of port 1 (COOP_VC, coop.c)
 *     18..25   Co-Op players 1..8 of port 2
 * Which of a port's seats are live depends on its type (padType[port]: a pad, a multitap or
 * Co-Op); the functions here only say what a seat number means. */

#ifndef WS_SEATS_H
#define WS_SEATS_H

#define SEAT_TAP_SLOTS   4    /* slots A..D of a multitap */
#define SEAT_FIRST_COOP  10
#define SEAT_COOP_MAX    8    /* = COOP_MAX (wiiSXconfig.h) */

static inline int seat_is_tap(int wv)  { return wv >= 2 && wv < SEAT_FIRST_COOP; }
static inline int seat_is_coop(int wv) { return wv >= SEAT_FIRST_COOP; }

/* Slot A of the multitap on port 0 or 1; its slot s is seat_base(port) + s */
static inline int seat_base(int port) { return port ? 6 : 2; }

/* The PlayStation port (0 or 1) a seat plays on */
static inline int seat_port(int wv)
{
	return wv < 2 ? wv : wv < SEAT_FIRST_COOP ? (wv - 2) / SEAT_TAP_SLOTS : (wv - SEAT_FIRST_COOP) / SEAT_COOP_MAX;
}

/* A multitap seat's slot 0..3 (A..D), which is also the GameCube pad 1..4 an automatic assignment
 * gives it; 0 for a port and a Co-Op player */
static inline int seat_slot(int wv) { return seat_is_tap(wv) ? (wv - 2) % SEAT_TAP_SLOTS : 0; }

/* A Co-Op seat's player 0..7 (COOP_VC); 0 for a port and a multitap slot */
static inline int seat_coop_player(int wv) { return seat_is_coop(wv) ? (wv - SEAT_FIRST_COOP) % SEAT_COOP_MAX : 0; }

/* The player LED a controller on this seat lights, 0..3 = LED 1..4: the port, the multitap slot,
 * the Co-Op player (players 5..8 light 1..4 again). PlugPAD.c assign_controller. */
static inline int seat_led(int wv)
{
	return wv < 2 ? wv : wv < SEAT_FIRST_COOP ? seat_slot(wv) : (wv - SEAT_FIRST_COOP) % 4;
}

/* Which autoinput.txt port drives a seat (PadWiiSX.c): 0 = "p1" (port 1, or multitap 1 slot A),
 * 1 = "p2" (port 2, or multitap 2 slot A), 2..4 = "p1b".."p1d", 5..7 = "p2b".."p2d"; -1 none.
 * Slot A shares its port's lines, so a recording made with a pad plays a multitap game too.
 * tap: the seat's port is a multitap (a slot of a port that is not has no script). Co-Op
 * players have none: a script plays the port. */
static inline int seat_script_port(int wv, int tap)
{
	if (wv < 2) return wv;
	if (seat_is_coop(wv) || !tap) return -1;
	return wv == 2 ? 0 : wv == 6 ? 1 : wv < 6 ? wv - 1 : wv - 2;
}

#endif
