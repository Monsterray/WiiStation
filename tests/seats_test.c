/* Host test of the seat arithmetic: which PlayStation seat a virtual controller is, and every number
 * derived from it (script port, multitap slot, LED, menu marker, light gun channel).
 *
 *     seats_test tests/seats_golden.txt      exit status = lines that differ from the golden table
 *     seats_test --dump                       print the table (how seats_golden.txt was made)
 *
 * Virtual controllers (controller.h): 0, 1 = ports 1 and 2; 2..5 and 6..9 = multitap 1 and 2 slots
 * A..D; 10..17 and 18..25 = Co-Op players 1..8 of port 1 and of port 2. Each port is a plain pad (G),
 * a multitap (M) or Co-Op (C): every seat is checked under all nine combinations.
 *
 * Where the numbers come from:
 * - the shipped code, cut out of the sources by tests/menu_engine/run.sh into seats_extract.c
 *   (whole functions, and real_* wrappers around single lines of functions too big to run here):
 *   src/wii/PadSSSPSX.c pad_note_show, script_port, script_has, mirror_src, the fast-forward seat
 *   of UpdateState (real_fastf), the multitap base of SSS_PortStart/SSS_PortByte (real_base_*);
 *   src/wii/PlugPAD.c manual_assign_controllers, set_port_type, pad_gun_chan, assign_controller,
 *   pad_menu_seat, and the slot, GameCube pad and script port lines of auto_assign_controllers
 *   (real_auto_slot, real_decode, real_auto_sp); src/features/players/players.c
 *   players_official; src/ui/menu/ConfigureButtonsFrame.cpp padList, padPort;
 *   src/ui/menu/PlayersFrame.cpp seatPort. They run against the stubs below;
 * - the expressions src/wii/gc_input/seats.h replaced, COPIED VERBATIM below (copy_*) from
 *   revision 957716b6, each with the place it was copied from (led_player was a function of
 *   PlugPAD.c); a later change to one is noted there.
 * The table is made twice, once from the old expressions and once from the shipped code, and both
 * must match the golden table, which was recorded from 957716b6 with --dump (the menu= column of the
 * Co-Op seats 10..25 again on 2026-12-10: each Co-Op player has its own number and label "P1".."P8",
 * where it showed its port's, so two Co-Op remotes shared one pointer hand; and the led= column of Co-Op players 5..8,
 * 4..7 where they lit 1..4 again, on 2026-12-10 for Q19 a, seats.h seat_led_mask; and the decode= column of ports=GM on
 * 2026-12-25: port 1 first, PlugPAD.c port1_first). run.sh also changes
 * one call site at a time in a copy of the sources (mutants) and checks that the table catches it.
 * A change to the seat arithmetic that changes any line here changes what a controller does on
 * some seat: say so, do not re-record. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
typedef int BOOL;

#define WII 1   /* every controller family, as the Wii build has them */
#include "../src/wii/wiiSXconfig.h"
#include "../src/wii/gc_input/controller.h"
#include "../src/ui/libgui/FocusMarks.h"
#include "../src/features/players/players.h"

char padType[10], padLightgun[10], lightGun, padMirror, padAssign[10], coopPlayers[2];
virtualControllers_t virtualControllers[NUM_VIRTUAL_CONTROLLERS];
controller_t controller_GC, controller_Classic, controller_WiiUPro, controller_WiiUGamepad,
             controller_WiimoteNunchuk, controller_Wiimote, controller_HidGC;

/* ---- Stubs for what the cut-out functions call: each records what the test reads back ---- */

u32 frame_counter;
static struct { int padMode1[10]; } global;   /* PadSSSPSX.c's: pad_note_show reads padMode1 */
static char pad_note_text[48];                /* PadSSSPSX.c: the note pad_note_show writes */
static u32 pad_note_vbl;
static int pad_note_red;
static int IsDualShock(const int pad) { (void)pad; return 0; }
static int IsPlainAnalog(const int pad) { (void)pad; return 0; }
int autoinput_active(int port) { (void)port; return 0; }   /* no script plays any port */

static int touched[NUM_VIRTUAL_CONTROLLERS];   /* manual_assign_controllers did something with the seat */
static int assigned[16], nassigned;            /* the seats manual_assign_port was asked for, in order */
static int led_lit;                            /* the LED assign_controller lit */
controller_t *manual_assign_port(int i) { if (nassigned < 16) assigned[nassigned++] = i; touched[i] = 1; return &controller_GC; }
void unassign_controller(int wv) { touched[wv] = 1; }
void coop_assign_port(int port) { touched[port] = 1; }
void coop_unassign_port(int port) { (void)port; }
static void led_stub(int chan, int led) { (void)chan; led_lit = led; }

char playerSeat[PLAYERS_SEATS][256], playersOfficial[256];
const char *players_account(const char *key) { return key; }   /* every seat's Mii has an account */
int players_seat_active(int s) { (void)s; return 0; }

int pad_gun_chan(int wv);
#include "seats_extract.c"   /* the shipped code (run.sh) */

/* ---- Copied verbatim (the expression; the function around it is what the test needs) ---- */

/* src/wii/PlugPAD.c auto_assign_controllers: the script port of a multitap slot i (2..9), -1 where
 * the loop skips it (its port is no multitap) */
static int copy_auto_sp(int i)
{
	int sp = i == 2 ? 0 : i == 6 ? 1 : i < 6 ? i - 1 : i - 2;
	if(padType[i < 6 ? 0 : 1] != PADTYPE_MULTITAP)
		return -1;
	return sp;
}

/* src/wii/PlugPAD.c auto_assign_controllers: a multitap slot's GameCube pad, 0..3 (4 = none). The second part is from
 * 2026-12-25: with a pad on port 1 and a multitap on port 2, port 1 goes first and the slots start at pad 2. */
static int copy_slot_decode(int v)
{
	return (v >= 6 ? v - 6 : v - 2) + (padType[0] == PADTYPE_GAMECUBE && padType[1] == PADTYPE_MULTITAP);
}

/* src/wii/PlugPAD.c auto_assign_controllers: the four slots of port i */
static int copy_auto_slot(int i, int s) { return 2 + i * 4 + s; }

/* src/ui/menu/ConfigureButtonsFrame.cpp padList: the same */
static int copy_padlist_slot(int p, int k) { return 2 + p * 4 + k; }

/* src/wii/PlugPAD.c manual_assign_controllers: 1 = the seat is skipped */
static int copy_manual_skip(int i)
{
	if (i >= 2 && i < 6 && padType[0] != PADTYPE_MULTITAP) return 1;
	if (i >= 6 && padType[1] != PADTYPE_MULTITAP) return 1;
	return 0;
}

/* src/wii/PlugPAD.c set_port_type `first`, src/wii/PadSSSPSX.c SSS_PortStart and SSS_PortByte `base` */
static int copy_base(int port) { return port ? 6 : 2; }

/* src/ui/menu/ConfigureButtonsFrame.cpp padPort */
static int copy_cb_port(int vc) { return vc < 2 ? vc : vc < 10 ? (vc - 2) / 4 : (vc - 10) / COOP_MAX; }

/* src/ui/menu/PlayersFrame.cpp seatPort */
static int copy_players_port(int seat) { return seat < 2 ? seat : seat < 10 ? (seat - 2) / 4 : (seat - 10) / COOP_MAX; }

/* src/wii/PadSSSPSX.c pad_note_show: the seat in the note */
static void copy_note(char *t, size_t size, int pad)
{
	if (pad < 2)
		snprintf(t, size, "Port %d", pad + 1);
	else
		snprintf(t, size, "Port %d%c", (pad - 2) / 4 + 1, 'A' + (pad - 2) % 4);
}

/* src/wii/PadSSSPSX.c UpdateState: the seat whose menu combination sets fast-forward */
static int copy_framelimit(int Control) { return Control == 0 || Control == 2; }

/* src/wii/PadSSSPSX.c mirror_src: the seat PadMirror copies */
static int copy_mirror_src(void) { return padType[0] == PADTYPE_MULTITAP ? 2 : 0; }

/* src/features/players/players.c players_official: port 1's first seat */
static int copy_first_seat(void) { return padType[0] == PADTYPE_MULTITAP ? 2 : padType[0] == PADTYPE_COOP ? COOP_VC(0, 0) : 0; }

/* src/wii/PlugPAD.c led_player; the Co-Op line changed on 2026-12-10 (Q19 a: players 5..8 have LED patterns of their
 * own, seats.h seat_led_mask, where they lit 1..4 again; the golden table's led= of Co-Op players 5..8 with it) */
static int copy_led_player(int wv)
{
	if (wv < 2)  return wv;
	if (wv < 10) return (wv - 2) % 4;
	return (wv - 10) % 8;
}

/* ---- The same numbers from the shipped code: drive each cut-out function, read back the seat ---- */

static void set_ports(int k0, int k1);

/* The note pad_note_show puts on screen, up to its ':' */
static void real_note(char *t, size_t size, int pad)
{
	char *c;
	pad_note_show(pad, "", 1);
	(void)pad_note_vbl, (void)pad_note_red;   /* its other outputs */
	snprintf(t, size, "%s", pad_note_text);
	if ((c = strchr(t, ':')))
		*c = 0;
}

/* manual_assign_controllers with every seat in use: a seat 0..9 it does nothing with is skipped */
static int real_skips[10];
static void real_manual(void)
{
	int i;
	memset(touched, 0, sizeof touched);
	for (i = 0; i < NUM_VIRTUAL_CONTROLLERS; i++)
		virtualControllers[i].inUse = 1;
	manual_assign_controllers();
	for (i = 0; i < 10; i++)
		real_skips[i] = !touched[i];
}

/* The LED assign_controller lights for a controller on seat wv */
static int real_led(int wv)
{
	controller_GC.assign = led_stub;
	led_lit = -99;
	assign_controller(wv, &controller_GC, 0);
	return led_lit;
}

/* Multitap slot A of a port, where SSS_PortStart, SSS_PortByte and set_port_type all agree, else -1.
 * set_port_type makes a port with four empty slots a multitap: it fills the slots with GameCube pads
 * 1..4 and assigns them, slot A first. */
static int real_base(int p)
{
	char saved[10];
	int b = real_base_start(p), ok, j;
	memcpy(saved, padType, sizeof saved);
	for (j = 0; j < 10; j++)
		padType[j] = j < 2 ? PADTYPE_GAMECUBE : PADTYPE_NONE;
	nassigned = 0;
	set_port_type(p, PADTYPE_MULTITAP);
	ok = real_base_byte(p) == b && nassigned == 4;
	for (j = 0; ok && j < 4; j++)
		ok = assigned[j] == b + j && padType[b + j] == PADTYPE_GAMECUBE && padAssign[b + j] == j;
	memcpy(padType, saved, sizeof saved);
	return ok ? b : -1;
}

/* Configure Buttons' Next Pad list with a multitap on both ports: slot s of port p */
static int real_padlist(int p, int s)
{
	char saved[10];
	int list[NUM_VIRTUAL_CONTROLLERS], n;
	memcpy(saved, padType, sizeof saved);
	set_ports(1, 1);
	n = padList(list);
	memcpy(padType, saved, sizeof saved);
	return n == 8 ? list[p * 4 + s] : -1;
}

/* The pad PadMirror copies: mirror_src of slot 1D with no controller, every other seat in use */
static int real_mirror(void)
{
	int i, r;
	for (i = 0; i < NUM_VIRTUAL_CONTROLLERS; i++)
		virtualControllers[i].inUse = i != 5;
	padMirror = 1;
	r = mirror_src(5);
	padMirror = 0;
	return r;
}

/* Port 1's first seat: players_official with no official player gives the Mii seated there */
static int real_first(void)
{
	int s;
	playersOfficial[0] = 0;
	for (s = 0; s < PLAYERS_SEATS; s++)
		snprintf(playerSeat[s], sizeof playerSeat[s], "%d", s);
	return atoi(players_official());
}

static int use_real;   /* 0: the copied expressions, 1: the shipped code */

static int f_auto_sp(int i)     { return use_real ? real_auto_sp(i) : copy_auto_sp(i); }
static int f_decode(int v)      { return use_real ? real_decode(v) : copy_slot_decode(v); }
static int f_skip(int i)        { return use_real ? real_skips[i] : copy_manual_skip(i); }
static int f_led(int wv)        { return use_real ? real_led(wv) : copy_led_player(wv); }
static int f_cb_port(int wv)    { return use_real ? padPort(wv) : copy_cb_port(wv); }
static int f_pl_port(int wv)    { return use_real ? seatPort(wv) : copy_players_port(wv); }
static int f_fastf(int wv)      { return use_real ? real_fastf(wv) : copy_framelimit(wv); }
static int f_base(int p)        { return use_real ? real_base(p) : copy_base(p); }
static int f_slot(int p, int s) { return use_real ? real_auto_slot(p, s) : copy_auto_slot(p, s); }
static int f_padlist(int p, int s) { return use_real ? real_padlist(p, s) : copy_padlist_slot(p, s); }
static int f_mirror(void)       { return use_real ? real_mirror() : copy_mirror_src(); }
static int f_first(void)        { return use_real ? real_first() : copy_first_seat(); }
static void f_note(char *t, size_t size, int pad) { if (use_real) real_note(t, size, pad); else copy_note(t, size, pad); }

/* ---- The table ---- */

static const char PORT_KIND[3] = { 'G', 'M', 'C' };
static const char PORT_TYPE[3] = { PADTYPE_GAMECUBE, PADTYPE_MULTITAP, PADTYPE_COOP };

static controller_t *const CONTROLS[7] = { &controller_GC, &controller_Classic, &controller_WiiUPro,
	&controller_WiiUGamepad, &controller_WiimoteNunchuk, &controller_Wiimote, &controller_HidGC };
static const char *const CONTROL_NAMES[7] = { "GC", "Classic", "WiiUPro", "WiiUGamepad", "Nunchuk", "Wiimote", "HidGC" };

static void set_ports(int k0, int k1)
{
	int i;
	for (i = 0; i < 10; i++)
		padType[i] = PADTYPE_GAMECUBE;
	padType[0] = PORT_TYPE[k0];
	padType[1] = PORT_TYPE[k1];
}

static void only_seat(int wv, controller_t *c, int number)
{
	memset(virtualControllers, 0, sizeof virtualControllers);
	for (int i = 0; i < NUM_VIRTUAL_CONTROLLERS; i++)
		virtualControllers[i].number = -1;
	if (wv >= 0) {
		virtualControllers[wv].inUse = 1;
		virtualControllers[wv].control = c;
		virtualControllers[wv].number = number;
	}
}

typedef void (*line_fn)(const char *line);

static void table(line_fn out)
{
	char l[256], lab[4], note[16];
	int k0, k1, wv, p, s, k, c;

	for (k0 = 0; k0 < 3; k0++)
		for (k1 = 0; k1 < 3; k1++) {
			set_ports(k0, k1);
			if (use_real)
				real_manual();
			for (wv = 0; wv < NUM_VIRTUAL_CONTROLLERS; wv++) {
				int player, led = f_led(wv);   /* before only_seat: real_led assigns the seat */
				only_seat(wv, &controller_GC, 0);
				player = pad_menu_seat(MARK_GC, 0, lab);
				note[0] = 0;
				if (wv < 10)
					f_note(note, sizeof note, wv);
				snprintf(l, sizeof l,
				         "seat ports=%c%c wv=%d script=%d autosp=%d decode=%d skip=%d led=%d menu=%d/%s"
				         " cbport=%d plport=%d note=%s fastf=%d",
				         PORT_KIND[k0], PORT_KIND[k1], wv,
				         wv < 10 ? script_port(wv) : -99,
				         wv >= 2 && wv < 10 ? f_auto_sp(wv) : -99,
				         wv >= 2 && wv < 10 ? f_decode(wv) : -99,
				         wv < 10 ? f_skip(wv) : -99,
				         led, player, lab,
				         f_cb_port(wv), f_pl_port(wv),
				         wv < 10 ? note : "-",
				         wv < 10 ? f_fastf(wv) : -99);
				out(l);
			}
			snprintf(l, sizeof l, "ports=%c%c mirror_src=%d first_seat=%d",
			         PORT_KIND[k0], PORT_KIND[k1], f_mirror(), f_first());
			out(l);
		}

	for (p = 0; p < 2; p++) {
		snprintf(l, sizeof l, "port=%d base=%d slots=%d,%d,%d,%d padlist=%d,%d,%d,%d", p, f_base(p),
		         f_slot(p, 0), f_slot(p, 1), f_slot(p, 2), f_slot(p, 3),
		         f_padlist(p, 0), f_padlist(p, 1), f_padlist(p, 2), f_padlist(p, 3));
		out(l);
		for (k = 0; k < 8; k++) {
			snprintf(l, sizeof l, "coop port=%d player=%d vc=%d", p, k, COOP_VC(p, k));
			out(l);
		}
	}

	/* The menu marker: which controller family each kind of menu input finds (seat 0, channel 2) */
	set_ports(0, 0);
	for (k = MARK_GC; k <= MARK_DRC; k++)
		for (c = 0; c < 7; c++) {
			only_seat(0, CONTROLS[c], 2);
			snprintf(l, sizeof l, "marker kind=%d control=%s player=%d", k, CONTROL_NAMES[c], pad_menu_seat(k, 2, lab));
			out(l);
		}

	/* The light gun's Wii Remote channel: every family, every switch, seats 0..9 (channel = seat % 4) */
	for (c = 0; c < 7; c++)
		for (s = 0; s < 8; s++) {
			char chans[64];
			int n = 0;
			lightGun = (s & 1) ? LIGHTGUN_GUNCON : LIGHTGUN_DISABLE;
			for (wv = 0; wv < 10; wv++) {
				only_seat((s & 4) ? wv : -1, CONTROLS[c], wv % 4);
				memset(padLightgun, (s & 2) ? PADLIGHTGUN_ENABLE : PADLIGHTGUN_DISABLE, sizeof padLightgun);
				n += snprintf(chans + n, sizeof chans - n, "%s%d", wv ? "," : "", pad_gun_chan(wv));
			}
			snprintf(l, sizeof l, "gun control=%s lightgun=%d enabled=%d inuse=%d chan=%s", CONTROL_NAMES[c],
			         s & 1, (s >> 1) & 1, (s >> 2) & 1, chans);
			out(l);
		}
}

static void print_line(const char *line) { printf("%s\n", line); }

static FILE *golden;
static int lines, failed;

static void check_line(const char *line)
{
	char want[256];
	size_t n;
	lines++;
	if (!fgets(want, sizeof want, golden))
		want[0] = 0;
	n = strlen(want);
	while (n && (want[n - 1] == '\n' || want[n - 1] == '\r'))
		want[--n] = 0;
	if (strcmp(want, line)) {
		failed++;
		if (failed <= 20)
			printf("FAIL line %d\n  want: %s\n  got:  %s\n", lines, want, line);
	}
}

int main(int argc, char **argv)
{
	char extra[8];

	if (argc > 1 && !strcmp(argv[1], "--dump")) {
		table(print_line);
		return 0;
	}
	for (use_real = 0; use_real < 2; use_real++) {
		if (argc < 2 || !(golden = fopen(argv[1], "r"))) {
			printf("seats: usage: seats_test GOLDEN.txt | --dump\n");
			return 1;
		}
		lines = 0;
		table(check_line);
		if (fgets(extra, sizeof extra, golden)) {
			failed++;
			printf("FAIL: the golden table has more lines than the %d checked\n", lines);
		}
		fclose(golden);
		printf("seats (%s): %d lines\n", use_real ? "the shipped code" : "copies of the old expressions", lines);
	}
	{	/* the LEDs a Wii Remote lights for each player number (Q19 a): one for 1..4, then 1+4, 2+4, 3+4, 1+2+3 */
		static const int want[8] = { 0x1, 0x2, 0x4, 0x8, 0x9, 0xA, 0xC, 0x7 };
		int p;
		for (p = 0; p < 8; p++)
			if (seat_led_mask(p) != want[p]) {
				failed++;
				printf("FAIL: seat_led_mask(%d) = %x, want %x\n", p, seat_led_mask(p), want[p]);
			}
	}
	printf("seats: %d failed\n", failed);
	return failed > 255 ? 255 : failed;   /* an exit status is taken mod 256: 256 failures would pass */
}
