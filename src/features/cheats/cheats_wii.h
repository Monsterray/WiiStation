/* cheats_wii.h -- the cheat engine in the emulator (cheats_wii.c): the game's .cht file, the cheats that are on,
 * and their apply once per emulated vblank (Docs/plans/CHEATS_PLAN.md).
 *
 * Files: <dev>:/wiistation/cheats/<SERIAL>.cht (DuckStation's chtdb format; SERIAL "SLUS-01251", then the plain
 * CD-ROM id), usb: before sd:. Nothing is loaded and nothing runs while no cheat is on: cheats_vblank() is
 * then one branch. */
#ifndef WIISTATION_CHEATS_WII_H
#define WIISTATION_CHEATS_WII_H

#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The cheats that run: 0 = none (cheats_vblank does nothing). */
extern int cheats_running;

/* After the game is booted (CdromId known): finds its .cht file and turns on the cheats an input script
 * asked for. "" or NULL: no game (a PS-X EXE, the BIOS shell). */
void cheats_game_load(const char *cdromId);
/* The game closes (psxShutdown): every cheat off, the file and the lists freed. */
void cheats_game_close(void);
/* A disc swap put another disc in (its own serial): its own file and enabled cheats. */
void cheats_disc_change(const char *cdromId);

/* Once per emulated vblank (psxcounters.c), after the frame counter. */
void cheats_vblank(void);
#define CHEATS_VBLANK() do { if (cheats_running) cheats_vblank(); } while (0)

/* 1 when a cheat is on (and nothing blocks cheats): a save state gets its CHT1 mark. */
int cheats_active(void);
/* The status box's line: "Cheats on", "Cheats off: Official achievements" (a cheat would run but the
 * achievements block it: cheat_block), or NULL for none. */
const char *cheats_status(void);
/* "Cheats off: Official achievements" while the achievements block cheats, else NULL (the Cheats page). */
const char *cheats_block_text(void);
/* The game resumes from the menu: the Achievements mode may have changed there, so the cheats follow the
 * block (they stop, or the enabled list's and the script's come back). Nothing to do when it did not change. */
void cheats_resume(void);

/* The input script's line `cheat "Name" [value]` (PadWiiSX.c): turns that cheat on now when its game is loaded,
 * and at every game load until cheats_script_reset(). value fills the '?' digits (0x hex or decimal); without
 * it, the first option or the range's low end. The same line again does nothing. */
void cheats_script(const char *name, int hasValue, uint32_t value);
/* A chained game gets its own script: the last one's cheat lines are forgotten (they stay on until its close). */
void cheats_script_reset(void);

/* The enabled list: <dev>:/wiistation/cheats/enabled/<SERIAL>.txt beside the .cht file, one "Name" or
 * "Name = value" line per cheat the player turned on (value: the option's value, in the '?' digits). It runs
 * only with the Cheats setting on and no achievements block. */

/* The game's .cht file ("" for none), and a new handle on it (NULL for none; the caller closes it). */
const char *cheats_file(void);
FILE *cheats_open_file(void);
/* 1 when the list has that cheat (*value, *hasValue: its line's value). */
int cheats_enabled(const char *name, uint32_t *value, int *hasValue);
/* Turns a cheat on (with that value) or off in the list, writes the list, and makes the running programs
 * match (the setting on: the cheat runs; off or turned off: it stops, its A7/A8 restore done). 0, or -1 when
 * the list could not be written or the cheat cannot run. */
int cheats_set(const char *name, int on, int hasValue, uint32_t value);
/* The Cheats setting changed: on runs the list's cheats, off stops them (a script's stay). While the
 * achievements block cheats, every cheat stops, a script's too. */
void cheats_setting_changed(void);

/* The Cheats page (src/ui/menu/CheatsFrame.cpp). cheats_index_open: every cheat of the game's file into ix (MEM2;
 * cht_scan), with CHEAT_F_ON and the choice (cheat_entry.value) of each one in the enabled list. Returns the
 * entries, or -1 when the game has no file. perf.log: "cheats: list n= index_bytes= ms= mem1_free_kb=A->B
 * mem2_used_kb=A->B" (or "cheats: list none"). cheats_index_close frees it. cheats_set_entry is cheats_set with
 * the index's entry, so turning a cheat on reads its body without a scan of the file. */
struct cheat_index;
struct cheat_entry;
int  cheats_index_open(struct cheat_index *ix);
void cheats_index_close(struct cheat_index *ix);
int  cheats_set_entry(const struct cheat_entry *e, const char *name, int on, int hasValue, uint32_t value);

#ifdef __cplusplus
}
#endif

#endif
