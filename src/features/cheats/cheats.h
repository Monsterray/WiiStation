/* cheats.h -- the cheat engine and the DuckStation .cht reader (Docs/plans/CHEATS_PLAN.md).
 * Plain C, no libogc: tests/cheats/cheats_test.c builds it on the host.
 *
 * The engine runs one instruction set, the GameShark codes of every PS1 cheat format (chtdb's
 * cheat-format.txt is the spec; DuckStation's code is not used). A program is a list of code lines
 * {code, value}, the `?` nibbles already filled with the chosen option. cheat_run() applies one
 * program once (DuckStation's EndFrame: once per emulated vblank); a write happens only when the value
 * differs, and then the host's clear() drops any JIT block compiled from that word (ASM cheats patch
 * code). cheat_restore() is the A7/A8 restore when a cheat is turned off.
 *
 * The reader (cheats_cht.c) never holds a file whole: SLUS-01251.cht is 7.9 MB with 5,405 cheats.
 * cht_scan() streams the file once and keeps per cheat only its name, where its body is in the file
 * and how many options it has (cheat_index; MEM2 on the Wii). cht_body() reads one cheat's body when
 * it is turned on or its options are shown, and cht_program()/cht_option() parse that.
 *
 * The enabled list (also cheats_cht.c) is one file per game, one "Name" or "Name = value" line per cheat
 * that is on. */
#ifndef WIISTATION_CHEATS_H
#define WIISTATION_CHEATS_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef HW_RVL
#include <stdbool.h>   /* mem2_manager.h */
#include "../../wii/mem2_manager.h"
#define CHEATS_ALLOC(n) _mem2_malloc(n)
#define CHEATS_REALLOC(p, n) _mem2_realloc(p, n)
#define CHEATS_FREE(p) _mem2_free(p)
#else
#define CHEATS_ALLOC(n) malloc(n)
#define CHEATS_REALLOC(p, n) realloc(p, n)
#define CHEATS_FREE(p) free(p)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*  The engine  */

#define CHEAT_RAM_MASK 0x1FFFFFu	/* 2 MiB of guest RAM; the 80/A0/00 segments and the mirrors fold onto it */
#define CHEAT_SCRATCH_MASK 0x3FFu	/* the 1 KiB scratchpad at 1F800000 */

/* Port 1's buttons in the D7 joker's bits (D4 uses the low 16). Pressed = 1. */
enum {
	CHEAT_BTN_L2 = 0x000001, CHEAT_BTN_R2 = 0x000002, CHEAT_BTN_L1 = 0x000004, CHEAT_BTN_R1 = 0x000008,
	CHEAT_BTN_TRIANGLE = 0x000010, CHEAT_BTN_CIRCLE = 0x000020, CHEAT_BTN_CROSS = 0x000040, CHEAT_BTN_SQUARE = 0x000080,
	CHEAT_BTN_SELECT = 0x000100, CHEAT_BTN_L3 = 0x000200, CHEAT_BTN_R3 = 0x000400, CHEAT_BTN_START = 0x000800,
	CHEAT_BTN_UP = 0x001000, CHEAT_BTN_RIGHT = 0x002000, CHEAT_BTN_DOWN = 0x004000, CHEAT_BTN_LEFT = 0x008000,
	CHEAT_BTN_RS_UP = 0x010000, CHEAT_BTN_RS_RIGHT = 0x020000, CHEAT_BTN_RS_DOWN = 0x040000, CHEAT_BTN_RS_LEFT = 0x080000,
	CHEAT_BTN_LS_UP = 0x100000, CHEAT_BTN_LS_RIGHT = 0x200000, CHEAT_BTN_LS_DOWN = 0x400000, CHEAT_BTN_LS_LEFT = 0x800000
};

/* Port 1's pad as the pad plugin hands it to the game (PadDataS: buttonStatus active low, sticks 0..255,
 * 0x80 centred) -> CHEAT_BTN_* bits. A stick counts as a direction past a quarter of its travel. */
uint32_t cheat_pad_bits(uint16_t buttonStatus, int analog, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry);

/* May cheats run with these achievements? (Monty, Q81.) Never while RetroAchievements Hardcore is on; in
 * Official mode only when the settings file allows it (OfficialCheats = 1); in every other mode, yes. The
 * block holds for every source: the enabled list and an input script's `cheat` lines. */
enum { CHEAT_ALLOWED = 0, CHEAT_BLOCK_HARDCORE = 1, CHEAT_BLOCK_OFFICIAL = 2 };
int cheat_block(int officialMode, int hardcore, int officialCheats);
/* What the menus say when blocked ("Cheats off: Official achievements"); NULL for CHEAT_ALLOWED. */
const char *cheat_block_text(int block);

typedef struct cheat_line {
	uint32_t code;		/* TTXXXXXX: the type in the top byte */
	uint32_t value;
} cheat_line;

typedef struct cheat_mem {
	uint8_t  *ram;			/* 2 MiB of guest RAM, in the PS1's (little-endian) byte order */
	uint8_t  *scratch;		/* 1 KiB scratchpad, or NULL */
	void    (*clear)(uint32_t addr, uint32_t words);	/* drop JIT code compiled from these words; NULL none */
	uint32_t  pad;			/* port 1's buttons this vblank (CHEAT_BTN_*); the host sets it before cheat_run */
	uint32_t  writes;		/* writes that changed memory (a counter for tests and perf.log) */
	int       off;			/* D6 turned every code off, until a D5 turns them on */
	uint32_t  reg[256];		/* the D7 jokers' frame counters (TT) */
} cheat_mem;

/* Parses one body line. A code line is 8 hex digits, blanks, then 4 to 8 hex digits ('?' digits are filled
 * with opt from the right, as many nibbles as there are '?'). Returns 1 for a code line (*out set), 0 for
 * any other line (a key, a comment, a blank). */
int cheat_parse_line(const char *s, uint32_t opt, cheat_line *out);

/* The lines of a code that starts at l[0]: 1, or 2 for 50/53/C2/F3, 5 for F4. */
int cheat_code_lines(const cheat_line *l);

/* NULL when the engine runs every line of the program; else why not ("type 51", "cut short"), a static text. */
const char *cheat_unsupported(const cheat_line *l, int n);

/* One pass of the program (once per vblank, or once for a manual cheat). Programs that cheat_unsupported()
 * refuses must not be run. */
void cheat_run(const cheat_line *l, int n, cheat_mem *m);

/* The program is turned off: its A7/A8 lines put the old value back where theirs is still there. */
void cheat_restore(const cheat_line *l, int n, cheat_mem *m);

/*  The DuckStation .cht reader  */

enum {
	CHEAT_F_RANGE = 1,			/* OptionRange: the value is lo..hi */
	CHEAT_F_UNSUPPORTED = 2,	/* a code type the engine does not run (bad = the type) */
	CHEAT_F_MANUAL = 4,			/* Activation = Manual: applied once when turned on */
	CHEAT_F_ON = 8,				/* turned on (the host's) */
	CHEAT_F_IGNORE = 16			/* Ignore = True: not listed */
};

typedef struct cheat_entry {
	uint32_t name;		/* offset of its name in cheat_index.names: "Group\Sub\Name" */
	uint32_t body;		/* file offset of the line after "[Name]" */
	uint32_t len;		/* bytes of the body, up to the next "[" line or the end */
	int32_t  lo, hi;	/* OptionRange */
	int32_t  value;		/* the host's: the option chosen (an index for Option lines, the value for a range) */
	uint16_t options;	/* Option lines */
	uint8_t  flags;		/* CHEAT_F_* */
	uint8_t  bad;		/* CHEAT_F_UNSUPPORTED: the first code type the engine does not run */
	uint8_t  open;		/* the host's: bit d = the group at depth d that starts with this entry is open */
	uint8_t  pad_[3];
} cheat_entry;

typedef struct cheat_index {
	cheat_entry *e;
	int          n, cap;
	char        *names;
	uint32_t     namesLen, namesCap;
	uint32_t     bytes;		/* the file's size, as read */
	int          error;		/* an allocation failed: the index holds what came before */
} cheat_index;

/* Reads the cheats of f (opened "rb") into ix, which must be zeroed or freed. want: only these names
 * (nWant of them; the scan stops once all are found), or NULL for every cheat. Returns the entries kept, or
 * -1 when an allocation failed. */
int cht_scan(FILE *f, cheat_index *ix, const char *const *want, int nWant);
void cht_free(cheat_index *ix);
static inline const char *cht_name(const cheat_index *ix, int i) { return ix->names + ix->e[i].name; }
/* The entry named name, or -1. */
int cht_find(const cheat_index *ix, const char *name);
/* The bytes of the size of the cheat_index's allocations (for perf.log). */
uint32_t cht_bytes(const cheat_index *ix);

/* One cheat's body into buf (size bytes; the body is cut to fit and 0-ended). Returns its length, -1 on a
 * read error. */
int cht_body(FILE *f, const cheat_entry *e, char *buf, int size);

/* The program of a body: at most max lines to out, with option value opt in the '?' digits. Returns the
 * lines, or -1 when there are more than max. */
int cht_program(const char *body, uint32_t opt, cheat_line *out, int max);

/* Option line k of a body ("Option = Name:value"): its name (cut to size) and value. 0, or -1 for none. */
int cht_option(const char *body, int k, char *name, int size, uint32_t *value);
/* The value of the body's first "Key = value" line ("Description") into out (cut to size, blanks at its end
 * dropped). 0, or -1 when there is none (out is then ""). */
int cht_key(const char *body, const char *key, char *out, int size);
/* The option whose value is v, or -1. */
int cht_option_of(const char *body, uint32_t v);
/* The option value of an entry whose choice is e->value: the range value, or option e->value's value; 0 when
 * it has no options. body is the entry's body (NULL is fine for a range or no options). */
uint32_t cht_value(const cheat_entry *e, const char *body);

/* The serial a .cht file is named by: "SCUS94228" -> "SCUS-94228" (a hyphen after the letters). Returns 0,
 * or -1 when id is empty or out is too small. */
int cht_serial(const char *cdromId, char *out, int size);

/*  The enabled list: cheats/enabled/<SERIAL>.txt  */

typedef struct cheat_on {
	char    *name;		/* allocated */
	uint32_t value;
	int      hasValue;
} cheat_on;

/* The lines of f: "Name" or "Name = value" (value decimal or 0x hex); blank lines and ';' comments are
 * skipped. *out is allocated (free with cheat_list_free). Returns the count, -1 on an allocation failure. */
int  cheat_list_read(FILE *f, cheat_on **out);
void cheat_list_free(cheat_on *l, int n);
/* Writes one line per cheat (a value only when hasValue). Returns 0, or -1 on a write error. */
int  cheat_list_write(FILE *f, const cheat_on *l, int n);

#ifdef __cplusplus
}
#endif

#endif
