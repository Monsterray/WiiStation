/* cheats_wii.c -- the cheat engine in the emulator (cheats_wii.h): the game's .cht file, the cheats that are on,
 * and their apply once per emulated vblank over the PlayStation's RAM and scratchpad.
 *
 * A cheat that is on is a program (cheat_line[], MEM1, a few lines) and its name; the file is never held:
 * cht_scan() finds the wanted cheats' bodies, cht_body() reads one. A write that changes RAM clears the
 * CPU core's code compiled from that word (psxCpu->Clear: Lightrec drops the block; ASM cheats patch code). */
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
#include "../../wii/perf_prof.h"

extern uint32_t pad_cheat_bits(void);   /* src/wii/PadSSSPSX.c: port 1 as the game last read it */

#define SCAN_BUF (32 * 1024)   /* the .cht file's stdio buffer while it is scanned (MEM2) */
#define BODY_MAX (256 * 1024)  /* a cheat body longer than this is refused */
#define SCRIPT_MAX 16

typedef struct {
	char       *name;
	uint32_t    value;      /* in the '?' digits */
	int         hasValue;
	cheat_line *l;
	int         n;
	int         manual;     /* Activation = Manual: runs once */
	int         done;
} active_cheat;

int cheats_running;

static char gameId[16];          /* CdromId of the loaded game, "" for none */
static char chtPath[256];        /* its .cht file, "" for none */
static active_cheat *act;
static int nAct, capAct;
static cheat_mem mem;
static struct { char name[128]; uint32_t value; int hasValue; } script[SCRIPT_MAX];
static int nScript;
static unsigned refused;         /* cheats asked for that are not in the file or that the engine does not run */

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

static FILE *open_cht(void)
{
	return chtPath[0] ? fopen(chtPath, "rb") : NULL;
}

/* <dev>:/wiistation/cheats/<name>.cht, usb: first; 1 when found (chtPath set) */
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
				return 1;
			}
		}
	chtPath[0] = 0;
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

static void drop_active(int i)
{
	free(act[i].name);
	free(act[i].l);
	act[i] = act[--nAct];
	cheats_running = nAct;
}

/* Turns entry e (read from f) on with that value. 0, or -1 when it cannot run (logged). */
static int enable_entry(FILE *f, const cheat_entry *e, const char *name, int hasValue, uint32_t value)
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
	a->hasValue = hasValue;
	a->l = (cheat_line *)realloc(l, (size_t)n * sizeof *l);
	if (!a->l)
		a->l = l;
	a->n = n;
	a->manual = (e->flags & CHEAT_F_MANUAL) != 0;
	nAct++;
	cheats_running = nAct;
	plog("cheats: on \"%s\" value=%u lines=%d%s", name, (unsigned)value, n, a->manual ? " manual" : "");
	return 0;
}

/* Scans the game's file for these names and turns each on; the names not found are counted as refused. */
static void enable_names(const char *const *names, const int *hasValue, const uint32_t *values, int n)
{
	cheat_index ix;
	FILE *f;
	char *buf;
	int i;
	u64 t0 = gettime();
	if (n <= 0)
		return;
	if (!(f = open_cht())) {
		refused += (unsigned)n;
		return;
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
			refused++;
		} else if (enable_entry(f, &ix.e[e], names[i], hasValue[i], values[i]))
			refused++;
	}
	plog("cheats: scan want=%d found=%d bytes=%u ms=%u", n, ix.n, (unsigned)ix.bytes,
		(unsigned)ticks_to_millisecs(gettime() - t0));
	cht_free(&ix);
	fclose(f);
	if (buf)
		_mem2_free(buf);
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
	enable_names(names, hv, vals, nScript);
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
	enable_script();
	plog("cheats: id=%s file=%s on=%d refused=%u mem1_free_kb=%u mem2_used_kb=%u", gameId, chtPath, nAct,
		refused, (unsigned)(SYS_GetArena1Size() >> 10), (unsigned)(gx_mem2_used() >> 10));
}

void cheats_game_close(void)
{
	if (gameId[0] && (nAct || mem.writes))
		plog("cheats: close id=%s on=%d writes=%u", gameId, nAct, (unsigned)mem.writes);
	while (nAct)
		drop_active(nAct - 1);
	free(act);
	act = NULL;
	capAct = 0;
	memset(&mem, 0, sizeof mem);
	gameId[0] = chtPath[0] = 0;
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
	if (!nAct || !psxM)
		return;
	mem.ram = (uint8_t *)psxM;
	mem.scratch = psxH ? (uint8_t *)psxH : NULL;
	mem.clear = clear_code;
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
	return nAct > 0;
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
		enable_names(names, &hasValue, &value, 1);
	}
}

void cheats_script_reset(void)
{
	nScript = 0;
}
