/* cheats_wii.c -- the cheat engine in the emulator (cheats_wii.h): the game's .cht file, the cheats that are on,
 * and their apply once per emulated vblank over the PlayStation's RAM and scratchpad.
 *
 * A cheat that runs is a program (cheat_line[], MEM1, a few lines) and its name; the file is never held:
 * cht_scan() finds the wanted cheats' bodies, cht_body() reads one. A write that changes RAM clears the
 * CPU core's code compiled from that word (psxCpu->Clear: Lightrec drops the block; ASM cheats patch code).
 *
 * Two sources turn a cheat on: the card's enabled list, cheats/enabled/<SERIAL>.txt next to the .cht file
 * (the Cheats page writes it; it runs only with the Cheats setting on), and an input script's `cheat` lines
 * (tests; whatever the setting).
 *
 * Neither source runs while the achievements forbid it (cheat_block, Q81): never with Hardcore on, and in
 * Official mode only with OfficialCheats = 1 in the settings file. The block is checked when a cheat would
 * be turned on, every vblank a cheat runs (it drops them all), and as the game resumes from the menu
 * (cheats_resume: the Achievements mode may have changed there). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/lwp_watchdog.h>

#include "cheats.h"
#include "cheats_wii.h"
#include "../../core/r3000a.h"
#include "../../wii/ws_paths.h"
#include "../../wii/ws_file.h"
#include "../../wii/perf_prof.h"
#include "../achievements/achievements.h"

extern uint32_t pad_cheat_bits(void);   /* src/wii/PadSSSPSX.c: port 1 as the game last read it */
extern char cheatsSetting;              /* GamecubeMain.cpp, the Cheats setting */
extern char officialCheats;             /* GamecubeMain.cpp, OfficialCheats (settings file only) */

#define SCAN_BUF (32 * 1024)   /* the .cht file's stdio buffer while it is scanned (MEM2) */
#define BODY_MAX (256 * 1024)  /* a cheat body longer than this is refused */
#define SCRIPT_MAX 16

typedef struct {
	char       *name;
	uint32_t    value;      /* in the '?' digits */
	cheat_line *l;
	int         n;
	int         manual;     /* Activation = Manual: runs once */
	int         done;
	int         script;     /* turned on by an input script, not by the enabled list */
} active_cheat;

int cheats_running;

static char gameId[16];          /* CdromId of the loaded game, "" for none */
static char chtPath[256];        /* its .cht file, "" for none */
static char listPath[256];       /* its enabled list (on the .cht file's device) */
static cheat_on *enabled;        /* the enabled list as the card has it */
static int nEnabled;
static active_cheat *act;
static int nAct, capAct;
static cheat_mem mem;
static struct { char name[128]; uint32_t value; int hasValue; } script[SCRIPT_MAX];
static int nScript;
static unsigned refused;         /* cheats asked for that are not in the file or that the engine does not run */
static int lastBlock;            /* block_now() as the last sync saw it (cheats_resume) */

/* CHEAT_ALLOWED, or why no cheat may run now */
static int block_now(void)
{
	return cheat_block(achievementsEnabled == ACH_OFFICIAL, achievements_hardcore(), officialCheats);
}

static void plog(const char *fmt, ...)
{
#ifdef PERF_PROF
	FILE *f = perf_log_open();
	va_list ap;
	if (!f)
		return;
	va_start(ap, fmt);
	vfprintf(f, fmt, ap);
	va_end(ap);
	fputc('\n', f);
	perf_log_close(f);
#else
	(void)fmt;
#endif
}

static void clear_code(uint32_t addr, uint32_t words)
{
	if (psxCpu && psxCpu->Clear)
		psxCpu->Clear(addr, words);
}

static int set_mem(void)
{
	if (!psxM)
		return 0;
	mem.ram = (uint8_t *)psxM;
	mem.scratch = psxH ? (uint8_t *)psxH : NULL;
	mem.clear = clear_code;
	return 1;
}

FILE *cheats_open_file(void)
{
	return chtPath[0] ? fopen(chtPath, "rb") : NULL;
}

const char *cheats_file(void)
{
	return chtPath;
}

/* <dev>:/wiistation/cheats/<name>.cht, usb: first; 1 when found (chtPath and listPath set) */
static int find_file(const char *id)
{
	static const char *const devs[] = { "usb", "sd" };
	char serial[24];
	const char *names[2];
	int d, k, nn = 0;
	if (!cht_serial(id, serial, sizeof serial))
		names[nn++] = serial;
	if (!nn || strcmp(serial, id))
		names[nn++] = id;
	for (d = 0; d < 2; d++)
		for (k = 0; k < nn; k++) {
			FILE *f;
			if (!ws_dev_pathf(chtPath, sizeof chtPath, devs[d], WS_SUB_CHEATS "/%s.cht", names[k]))
				continue;
			if ((f = fopen(chtPath, "rb")) != NULL) {
				fclose(f);
				if (!ws_dev_pathf(listPath, sizeof listPath, devs[d], WS_SUB_CHEATS "/enabled/%s.txt", names[0]))
					listPath[0] = 0;
				return 1;
			}
		}
	chtPath[0] = listPath[0] = 0;
	return 0;
}

static int find_active(const char *name)
{
	int i;
	for (i = 0; i < nAct; i++)
		if (!strcmp(act[i].name, name))
			return i;
	return -1;
}

static void drop_active(int i, int restore)
{
	if (restore && set_mem())
		cheat_restore(act[i].l, act[i].n, &mem);
	free(act[i].name);
	free(act[i].l);
	act[i] = act[--nAct];
	cheats_running = nAct;
}

/* A block came: every running cheat stops (its A7/A8 restore done), the script's too */
static void drop_blocked(int why)
{
	if (nAct)
		plog("cheats: blocked why=%d stopped=%d", why, nAct);
	while (nAct)
		drop_active(nAct - 1, 1);
}

/* Turns entry e (read from f) on with that value. 0, or -1 when it cannot run (logged). */
static int enable_entry(FILE *f, const cheat_entry *e, const char *name, int hasValue, uint32_t value, int fromScript)
{
	char *body;
	cheat_line *l;
	cheat_entry ce = *e;
	int n, max = 1, k;
	const char *why = NULL;
	active_cheat *a;

	if (e->flags & CHEAT_F_UNSUPPORTED) {
		plog("cheats: refused \"%s\": type %02X", name, e->bad);
		return -1;
	}
	if (e->len >= BODY_MAX || !(body = (char *)_mem2_malloc(e->len + 1))) {
		plog("cheats: refused \"%s\": body %u bytes", name, (unsigned)e->len);
		return -1;
	}
	if (cht_body(f, e, body, (int)e->len + 1) < 0) {
		_mem2_free(body);
		return -1;
	}
	if (!hasValue) {   /* the first option, the range's low end */
		ce.value = (ce.flags & CHEAT_F_RANGE) ? ce.lo : 0;
		value = cht_value(&ce, body);
	}
	for (k = 0; body[k]; k++)
		max += body[k] == '\n';
	if (!(l = (cheat_line *)malloc((size_t)max * sizeof *l))) {
		_mem2_free(body);
		return -1;
	}
	n = cht_program(body, value, l, max);
	_mem2_free(body);
	if (n <= 0 || (why = cheat_unsupported(l, n)) != NULL) {
		plog("cheats: refused \"%s\": %s", name, why ? why : "no code lines");
		free(l);
		return -1;
	}
	if (nAct == capAct) {
		const int cap = capAct ? capAct * 2 : 8;
		active_cheat *p = (active_cheat *)realloc(act, (size_t)cap * sizeof *p);
		if (!p) {
			free(l);
			return -1;
		}
		act = p;
		capAct = cap;
	}
	a = &act[nAct];
	memset(a, 0, sizeof *a);
	if (!(a->name = strdup(name))) {
		free(l);
		return -1;
	}
	a->value = value;
	a->l = (cheat_line *)realloc(l, (size_t)n * sizeof *l);
	if (!a->l)
		a->l = l;
	a->n = n;
	a->manual = (e->flags & CHEAT_F_MANUAL) != 0;
	a->script = fromScript;
	nAct++;
	cheats_running = nAct;
	plog("cheats: on \"%s\" value=%u lines=%d%s%s", name, (unsigned)value, n, a->manual ? " manual" : "",
		fromScript ? " script" : "");
	return 0;
}

/* Scans the game's file for these names and turns each on that is not yet; the names not found, or that cannot
 * run, are counted as refused. Returns how many were refused. */
static int enable_names(const char *const *names, const int *hasValue, const uint32_t *values, int n, int fromScript)
{
	cheat_index ix;
	FILE *f;
	char *buf;
	int i, bad = 0;
	u64 t0 = gettime();
	if (n <= 0)
		return 0;
	if ((i = block_now()) != CHEAT_ALLOWED) {   /* not refused: they run when the block goes (cheats_resume) */
		plog("cheats: blocked why=%d want=%d%s", i, n, fromScript ? " script" : "");
		return 0;
	}
	if (!(f = cheats_open_file())) {
		refused += (unsigned)n;
		return n;
	}
	if ((buf = (char *)_mem2_malloc(SCAN_BUF)) != NULL)
		setvbuf(f, buf, _IOFBF, SCAN_BUF);
	memset(&ix, 0, sizeof ix);
	cht_scan(f, &ix, names, n);
	for (i = 0; i < n; i++) {
		const int e = cht_find(&ix, names[i]);
		if (find_active(names[i]) >= 0)
			continue;
		if (e < 0) {
			plog("cheats: refused \"%s\": not in %s", names[i], chtPath);
			bad++;
		} else if (enable_entry(f, &ix.e[e], names[i], hasValue[i], values[i], fromScript))
			bad++;
	}
	refused += (unsigned)bad;
	plog("cheats: scan want=%d found=%d bytes=%u ms=%u", n, ix.n, (unsigned)ix.bytes,
		(unsigned)ticks_to_millisecs(gettime() - t0));
	cht_free(&ix);
	fclose(f);
	if (buf)
		_mem2_free(buf);
	return bad;
}

static void enable_script(void)
{
	const char *names[SCRIPT_MAX];
	int hv[SCRIPT_MAX], i;
	uint32_t vals[SCRIPT_MAX];
	for (i = 0; i < nScript; i++) {
		names[i] = script[i].name;
		hv[i] = script[i].hasValue;
		vals[i] = script[i].value;
	}
	enable_names(names, hv, vals, nScript, 1);
}

static void enable_list(void)
{
	const char **names;
	int *hv, i;
	uint32_t *vals;
	if (!nEnabled)
		return;
	names = (const char **)malloc((size_t)nEnabled * sizeof *names);
	hv = (int *)malloc((size_t)nEnabled * sizeof *hv);
	vals = (uint32_t *)malloc((size_t)nEnabled * sizeof *vals);
	if (names && hv && vals) {
		for (i = 0; i < nEnabled; i++) {
			names[i] = enabled[i].name;
			hv[i] = enabled[i].hasValue;
			vals[i] = enabled[i].value;
		}
		enable_names(names, hv, vals, nEnabled, 0);
	}
	free(names);
	free(hv);
	free(vals);
}

static void read_list(void)
{
	FILE *f;
	if (enabled)
		cheat_list_free(enabled, nEnabled);
	enabled = NULL;
	nEnabled = 0;
	if (!listPath[0])
		return;
	ws_atomic_recover(listPath);
	if ((f = fopen(listPath, "r")) != NULL) {
		const int n = cheat_list_read(f, &enabled);
		nEnabled = n > 0 ? n : 0;
		fclose(f);
	}
}

static int write_list(void)
{
	char tmp[280];
	FILE *f;
	if (!listPath[0])
		return -1;
	if (!nEnabled) {
		remove(listPath);
		return 0;
	}
	ws_mkdirs(listPath);
	if (!(f = ws_atomic_open(listPath, tmp, sizeof tmp)))
		return -1;
	if (cheat_list_write(f, enabled, nEnabled)) {
		fclose(f);
		remove(tmp);
		return -1;
	}
	return ws_atomic_commit(f, tmp, listPath) ? -1 : 0;
}

void cheats_game_load(const char *cdromId)
{
	cheats_game_close();
	if (!cdromId || !cdromId[0])
		return;
	snprintf(gameId, sizeof gameId, "%s", cdromId);
	if (!find_file(gameId)) {
		if (nScript)
			plog("cheats: id=%s no file (%d asked for)", gameId, nScript);
		return;
	}
	read_list();
	lastBlock = block_now();
	if (cheatsSetting)
		enable_list();
	enable_script();
	plog("cheats: id=%s file=%s enabled=%d setting=%d block=%d on=%d refused=%u mem1_free_kb=%u mem2_used_kb=%u", gameId,
		chtPath, nEnabled, (int)cheatsSetting, lastBlock, nAct, refused, (unsigned)(SYS_GetArena1Size() >> 10),
		(unsigned)(gx_mem2_used() >> 10));
}

void cheats_game_close(void)
{
	if (gameId[0] && (nAct || mem.writes))
		plog("cheats: close id=%s on=%d writes=%u", gameId, nAct, (unsigned)mem.writes);
	while (nAct)
		drop_active(nAct - 1, 0);
	free(act);
	act = NULL;
	capAct = 0;
	if (enabled)
		cheat_list_free(enabled, nEnabled);
	enabled = NULL;
	nEnabled = 0;
	memset(&mem, 0, sizeof mem);
	gameId[0] = chtPath[0] = listPath[0] = 0;
	refused = 0;
	cheats_running = 0;
}

void cheats_disc_change(const char *cdromId)
{
	if (cdromId && !strcmp(cdromId, gameId))
		return;   /* the same disc again */
	cheats_game_load(cdromId);
}

void cheats_vblank(void)
{
	int i;
	if (!nAct || !set_mem())
		return;
	if ((i = block_now()) != CHEAT_ALLOWED) {   /* never a frame with a cheat while the block holds */
		drop_blocked(i);
		lastBlock = i;
		return;
	}
	mem.pad = pad_cheat_bits();
	for (i = 0; i < nAct; i++) {
		active_cheat *a = &act[i];
		if (a->manual) {
			if (a->done)
				continue;
			a->done = 1;
		}
		cheat_run(a->l, a->n, &mem);
	}
}

int cheats_active(void)
{
	return nAct > 0 && block_now() == CHEAT_ALLOWED;
}

const char *cheats_status(void)
{
	const int b = block_now();
	if (b == CHEAT_ALLOWED)
		return nAct > 0 ? "Cheats on" : NULL;
	/* blocked: said only when a cheat would run without the block */
	return nAct > 0 || (chtPath[0] && ((cheatsSetting && nEnabled > 0) || nScript > 0)) ? cheat_block_text(b) : NULL;
}

const char *cheats_block_text(void)
{
	return cheat_block_text(block_now());
}

void cheats_resume(void)
{
	if (chtPath[0] && block_now() != lastBlock)
		cheats_setting_changed();
}

void cheats_script(const char *name, int hasValue, uint32_t value)
{
	int i;
	for (i = 0; i < nScript; i++)
		if (!strcmp(script[i].name, name))
			return;
	if (nScript == SCRIPT_MAX || strlen(name) >= sizeof script[0].name)
		return;
	snprintf(script[nScript].name, sizeof script[0].name, "%s", name);
	script[nScript].hasValue = hasValue;
	script[nScript].value = value;
	nScript++;
	if (chtPath[0]) {   /* the game is loaded: on now */
		const char *names[1] = { name };
		enable_names(names, &hasValue, &value, 1, 1);
	}
}

void cheats_script_reset(void)
{
	nScript = 0;
}

/*  The enabled list, for the Cheats page  */

int cheats_enabled(const char *name, uint32_t *value, int *hasValue)
{
	int i;
	for (i = 0; i < nEnabled; i++)
		if (!strcmp(enabled[i].name, name)) {
			if (value)
				*value = enabled[i].value;
			if (hasValue)
				*hasValue = enabled[i].hasValue;
			return 1;
		}
	return 0;
}

/* cheats_set, with the entry when the caller has it (the Cheats page's index): no scan of the file then */
static int set_cheat(const cheat_entry *e, const char *name, int on, int hasValue, uint32_t value)
{
	int i, k = -1, r = 0;
	const int run = cheatsSetting && block_now() == CHEAT_ALLOWED;
	if (!chtPath[0])
		return -1;
	for (i = 0; i < nEnabled; i++)
		if (!strcmp(enabled[i].name, name))
			k = i;
	if (!on && k >= 0) {
		free(enabled[k].name);
		enabled[k] = enabled[--nEnabled];
	} else if (on) {
		if (k < 0) {
			cheat_on *p = (cheat_on *)realloc(enabled, (size_t)(nEnabled + 1) * sizeof *p);
			char *nm = strdup(name);
			if (!p || !nm) {
				free(nm);
				if (p)
					enabled = p;
				return -1;
			}
			enabled = p;
			k = nEnabled++;
			enabled[k].name = nm;
		}
		enabled[k].value = value;
		enabled[k].hasValue = hasValue;
	}
	if (write_list())
		r = -1;
	/* what runs: the old program goes (its A7/A8 restore), the new one comes when the setting is on and
	 * nothing blocks cheats */
	if ((i = find_active(name)) >= 0 && (!on || act[i].value != value || !run))
		drop_active(i, 1);
	if (on && run && find_active(name) < 0) {
		const char *names[1] = { name };
		FILE *f = NULL;
		if (!e) {
			if (enable_names(names, &hasValue, &value, 1, 0))
				r = -1;
		} else if (!(f = cheats_open_file()) || enable_entry(f, e, name, hasValue, value, 0)) {
			refused++;
			r = -1;
		}
		if (e && f)
			fclose(f);
	}
	return r;
}

int cheats_set(const char *name, int on, int hasValue, uint32_t value)
{
	return set_cheat(NULL, name, on, hasValue, value);
}

int cheats_set_entry(const cheat_entry *e, const char *name, int on, int hasValue, uint32_t value)
{
	return set_cheat(e, name, on, hasValue, value);
}

/*  The Cheats page's index  */

int cheats_index_open(cheat_index *ix)
{
	const unsigned mem1 = (unsigned)(SYS_GetArena1Size() >> 10), mem2 = (unsigned)(gx_mem2_used() >> 10);
	const u64 t0 = gettime();
	FILE *f;
	char *buf, *body = NULL;
	uint32_t bodyCap = 0;
	int i, n;
	memset(ix, 0, sizeof *ix);
	if (!(f = cheats_open_file())) {
		plog("cheats: list none id=%s mem1_free_kb=%u mem2_used_kb=%u", gameId, mem1, mem2);
		return -1;
	}
	if ((buf = (char *)_mem2_malloc(SCAN_BUF)) != NULL)
		setvbuf(f, buf, _IOFBF, SCAN_BUF);
	n = cht_scan(f, ix, NULL, 0);
	/* the enabled list: on, and the choice (an Option list's index from the value in the '?' digits) */
	for (i = 0; n > 0 && i < nEnabled; i++) {
		const int k = cht_find(ix, enabled[i].name);
		cheat_entry *e;
		if (k < 0)
			continue;
		e = &ix->e[k];
		e->flags |= CHEAT_F_ON;
		e->value = (e->flags & CHEAT_F_RANGE) ? e->lo : 0;
		if (!enabled[i].hasValue)
			continue;
		if (e->flags & CHEAT_F_RANGE)
			e->value = (int32_t)enabled[i].value;
		else if (e->options && e->len < BODY_MAX) {
			if (e->len + 1 > bodyCap) {
				if (body)
					_mem2_free(body);
				bodyCap = e->len + 1;
				body = (char *)_mem2_malloc(bodyCap);
			}
			if (body && cht_body(f, e, body, (int)bodyCap) >= 0) {
				const int o = cht_option_of(body, enabled[i].value);
				e->value = o >= 0 ? o : 0;
			}
		}
	}
	if (body)
		_mem2_free(body);
	fclose(f);
	if (buf)
		_mem2_free(buf);
	plog("cheats: list n=%d index_bytes=%u file_bytes=%u ms=%u mem1_free_kb=%u->%u mem2_used_kb=%u->%u", n,
		(unsigned)cht_bytes(ix), (unsigned)ix->bytes, (unsigned)ticks_to_millisecs(gettime() - t0), mem1,
		(unsigned)(SYS_GetArena1Size() >> 10), mem2, (unsigned)(gx_mem2_used() >> 10));
	return n;
}

void cheats_index_close(cheat_index *ix)
{
	cht_free(ix);
	memset(ix, 0, sizeof *ix);
	plog("cheats: list closed mem1_free_kb=%u mem2_used_kb=%u", (unsigned)(SYS_GetArena1Size() >> 10),
		(unsigned)(gx_mem2_used() >> 10));
}

void cheats_setting_changed(void)
{
	int i;
	if (!chtPath[0])
		return;
	if ((lastBlock = block_now()) != CHEAT_ALLOWED) {
		drop_blocked(lastBlock);
		return;
	}
	if (cheatsSetting)
		enable_list();
	else
		for (i = nAct - 1; i >= 0; i--)
			if (!act[i].script)
				drop_active(i, 1);
	enable_script();   /* a script's cheats that a block kept off (the ones on are skipped) */
}
