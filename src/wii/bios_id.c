/* Which PS1 BIOS a file is, by its content: the rules are in bios_id.h. */
#if !defined(HW_RVL) && !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L   /* stat under -std=c11 */
#endif
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "bios_id.h"
#include "bios_pick.h"
#include "ws_file.h"
#include "../../deps/rcheevos/src/util/md5.h"

#ifndef S_ISREG   /* the host test under clang's MSVC target */
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#endif

void (*bios_log)(const char *line);

enum { J = BIOS_REGION_J, U = BIOS_REGION_U, E = BIOS_REGION_E };

/* The known dumps (Redump; MD5s from DuckStation's src/core/bios.cpp and the LiquidSevens BIOS guide, both checked
 * 2026-12-07). Two common traps: libretro's "scph1001.bin" is v2.2 and its "scph101.bin" is v4.5; the MD5 says so. */
static const bios_known_t known[] = {
	{ "239665b1a3dade1b5a52c06338011044", "SCPH-1000", "1.0", J, 50 },
	{ "849515939161e62f6b866f6853006780", "SCPH-3000", "1.1", J, 10 },
	{ "cba733ceeff5aef5c32254f1d617fa62", "SCPH-3500", "2.1", J, 10 },
	{ "57a06303dfa9cf9351222dfcbb4a29d9", "SCPH-5000", "2.2", J, 5 },
	{ "8dd7d5296a650fac7319bce665a6a53c", "SCPH-5500", "3.0", J, 5 },
	{ "8e4c14f567745eff2f0408c8129f72a6", "SCPH-7000", "4.0", J, 10 },
	{ "8abc1b549a4a80954addc48ef02c4521", "SCPH-100", "4.3", J, 10 },
	{ "476d68a94ccec3b9c8303bbd1daf2810", "SCPH-1000R", "4.5", J, 10 },
	{ "ca5cfc321f916756e3f0effbfaeba13b", "DTL-H1100", "2.2", J, 30 },
	{ "dc2b9bf8da62ec93e868cfd29f0d067d", "SCPH-1001", "2.0", U, 10 },
	{ "da27e8b6dab242d8f91a9b25d80c63b8", "SCPH-1001", "2.1", U, 10 },
	{ "924e392ed05558ffdb115408c263dccf", "SCPH-1001", "2.2", U, 10 },
	{ "490f666e1afb15b7362b406ed1cea246", "SCPH-5501", "3.0", U, 5 },
	{ "b84be139db3ee6cbd075630aa20a6553", "SCPH-7000W", "4.1", U, 10 },
	{ "1e68c231d0896b7eadcad1d7d8e76129", "SCPH-7001", "4.1", U, 10 },
	{ "9a09ab7e49b422c007e6d54d7c49b965", "SCPH-101", "4.4", U, 10 },
	{ "6e3735ff4c7dc899ee98981385f6f3d0", "SCPH-101", "4.5", U, 10 },
	{ "54847e693405ffeb0359c6287434cbef", "SCPH-1002", "2.0", E, 10 },
	{ "417b34706319da7cf001e76e40136c23", "SCPH-1002", "2.1", E, 10 },
	{ "e2110b8a2b97a8e0b857a45d32f7e187", "SCPH-1002", "2.2", E, 10 },
	{ "32736f17079d0b2b7024407c39bd3050", "SCPH-5502", "3.0", E, 5 },
	{ "b9d9a0286c33dc6b7237bb13cd46fdee", "SCPH-7002", "4.1", E, 10 },
	{ "b10f5e0e3d9eb60e5159690680b1e774", "SCPH-102", "4.4", E, 20 },
	{ "de93caec13d1a141a40a79f5c86168d6", "SCPH-102", "4.5", E, 20 },
	/* The 512 KB PS1 BIOS of a PlayStation 2 (TOSEC v5.0; MD5s from the RetroBIOS pack, checked 2026-12-09; the
	 * 4 MB PS2 images stay unused). Untested here, like the PSP's: after the region's console dumps. */
	{ "d8f485717a5237285e4d7c5f881b7f32", "PS2", "5.0", J, 80 },
	{ "71f50ef4f4e17c163c78908e16244f7d", "PS2 SCPH-30003", "5.0", E, 80 },
	/* The PSP's PS1 BIOS (PSXONPSP660.bin): region-free, no shell or CD player; after every region's own dumps.
	 * Untested: no copy here. psxExecuteBios stops at its first jump into RAM; if that is not the shell entry
	 * (0x80030000) there is no fast boot and the BIOS boots the disc itself ("non-standard BIOS detected"). */
	{ "c53ca5908936d412331790f4426c6c33", "PSP", "4.5", BIOS_REGION_ANY, 90 },
	/* The PS3's 512 KB ps1_rom.bin (v5.0 06/23/03 A; MD5 from the RetroBIOS pack): region-free like the PSP's (Monty,
	 * Q114, 2026-12-09), untested. Equal priority: the newer version first, so it goes before the PSP's. The 4 MB
	 * ps1_rom.bin of later PS3 firmware stays unused. */
	{ "81bbe60ba7a3d1cea1d48c14cbcc647b", "PS3", "5.0", BIOS_REGION_ANY, 90 },
};

static const bios_known_t *table = known;
static int table_n = (int)(sizeof known / sizeof known[0]);

const bios_known_t *bios_known_table(int *n)
{
	*n = (int)(sizeof known / sizeof known[0]);
	return known;
}

void bios_known_override(const bios_known_t *t, int n)
{
	table = t ? t : known;
	table_n = t ? n : (int)(sizeof known / sizeof known[0]);
}

static void say(const char *fmt, ...)
{
	char line[200];
	va_list ap;
	if (!bios_log)
		return;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	bios_log(line);
}

/* OpenBIOS (pcsx-redux's free BIOS) signs every build with "OpenBIOS" at 0x78 (DuckStation reads the same mark); its
 * MD5 changes with each build. Marked with letter 'O' (no version). */
#define OPENBIOS_AT 0x78
static int is_openbios(const unsigned char *p, unsigned long n)
{
	return n >= OPENBIOS_AT + 8 && !memcmp(p + OPENBIOS_AT, "OpenBIOS", 8);
}

/* "System ROM Version 4.1 12/16/97 E" in p[n]: "4.1" and 'E' */
static void find_version(const unsigned char *p, unsigned long n, char ver[8], char *letter)
{
	static const char key[] = "System ROM Version ";
	const unsigned long k = sizeof key - 1;
	for (unsigned long i = 0; i + k < n; i++) {
		if (p[i] != 'S' || memcmp(p + i, key, k))
			continue;
		const unsigned char *s = p + i + k, *end = p + n;
		int v = 0;
		while (s < end && v < 7 && ((*s >= '0' && *s <= '9') || *s == '.'))
			ver[v++] = (char)*s++;
		ver[v] = 0;
		while (s < end && *s == ' ') s++;           /* the date */
		while (s < end && *s != ' ' && *s > ' ') s++;
		while (s < end && *s == ' ') s++;
		if (s >= end) {                             /* cut by the end of a read chunk: the next one has it whole */
			ver[0] = 0;
			return;
		}
		*letter = *s == 'J' || *s == 'A' || *s == 'E' ? (char)*s : 0;
		if (v)
			return;
	}
}

static void hex(const md5_byte_t d[16], char out[33])
{
	for (int i = 0; i < 16; i++)
		snprintf(out + 2 * i, 3, "%02x", d[i]);
}

void bios_hash(const unsigned char *data, unsigned long size, char md5[33], char ver[8], char *letter)
{
	md5_state_t st;
	md5_byte_t d[16];
	md5_init(&st);
	md5_append(&st, data, (int)size);
	md5_finish(&st, d);
	hex(d, md5);
	ver[0] = 0;
	*letter = 0;
	find_version(data, size, ver, letter);
	if (is_openbios(data, size)) {
		ver[0] = 0;
		*letter = 'O';
	}
}

/* The file in chunks (no 512 KB buffer in MEM1), the version text looked for across chunk ends too */
static int hash_file(const char *path, char md5[33], char ver[8], char *letter)
{
	enum { CHUNK = 8192, KEEP = 48 };
	static unsigned char buf[KEEP + CHUNK];
	md5_state_t st;
	md5_byte_t d[16];
	unsigned long keep = 0, total = 0;
	size_t n;
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	md5_init(&st);
	ver[0] = 0;
	*letter = 0;
	while ((n = fread(buf + keep, 1, CHUNK, f)) > 0) {
		md5_append(&st, buf + keep, (int)n);
		if (!total && is_openbios(buf, n))   /* the first chunk starts at the file's start (keep is 0) */
			*letter = 'O';
		total += n;
		if (!ver[0] && *letter != 'O')
			find_version(buf, keep + n, ver, letter);
		const unsigned long have = keep + n, next = have < KEEP ? have : KEEP;
		memmove(buf, buf + have - next, next);
		keep = next;
	}
	fclose(f);
	md5_finish(&st, d);
	hex(d, md5);
	return total == BIOS_SIZE;
}

void bios_identify(const char *md5, const char *ver, char letter, bios_file_t *f)
{
	snprintf(f->md5, sizeof f->md5, "%s", md5);
	for (int i = 0; i < table_n; i++)
		if (!strcmp(table[i].md5, md5)) {
			snprintf(f->model, sizeof f->model, "%s", table[i].model);
			snprintf(f->version, sizeof f->version, "%s", table[i].version);
			f->region = table[i].region;
			f->priority = table[i].priority;
			f->kind = BIOS_ID_KNOWN;
			return;
		}
	if (letter == 'O') {   /* OpenBIOS: any build, any region, only when no dump of any region is there */
		snprintf(f->model, sizeof f->model, "OpenBIOS");
		f->version[0] = 0;
		f->region = BIOS_REGION_ANY;
		f->priority = BIOS_PRIO_LAST;
		f->kind = BIOS_ID_KNOWN;
		return;
	}
	f->model[0] = 0;
	snprintf(f->version, sizeof f->version, "%s", ver ? ver : "");
	f->region = letter == 'J' ? J : letter == 'A' ? U : letter == 'E' ? E : -1;
	f->kind = f->version[0] ? BIOS_ID_STRING : BIOS_ID_UNKNOWN;
	f->priority = f->kind == BIOS_ID_STRING && f->region >= 0 ? BIOS_PRIO_STRING : BIOS_PRIO_UNKNOWN;
}

void bios_describe(const bios_file_t *f, char *buf, int len)
{
	if (f->kind == BIOS_ID_KNOWN && !f->version[0])
		snprintf(buf, len, "%s (%s)", f->model, bios_region_name(f->region));
	else if (f->kind == BIOS_ID_KNOWN)
		snprintf(buf, len, "%s v%s (%s)", f->model, f->version, bios_region_name(f->region));
	else if (f->kind == BIOS_ID_STRING && f->region >= 0)
		snprintf(buf, len, "v%s (%s), not a known dump", f->version, bios_region_name(f->region));
	else
		snprintf(buf, len, "unknown BIOS");
}

/* The cache: one line per 512 KB file, "name<TAB>size<TAB>time<TAB>md5<TAB>version<TAB>letter" ("-" for none) */
typedef struct {
	char name[64];
	unsigned long size;
	long long mtime;
	char md5[33];
	char ver[8];
	char letter;
} cache_line_t;

static int cache_read(const char *path, cache_line_t *c, int max)
{
	size_t len;
	char *text = (char *)ws_file_read(path, 1, 64 * 1024, &len, WS_FILE_NUL | WS_FILE_RECOVER);
	int n = 0;
	if (!text)
		return 0;
	for (char *line = text, *next; line && *line && n < max; line = next) {
		next = strchr(line, '\n');
		if (next)
			*next++ = 0;
		char name[64], md5[33], ver[8], letter[2];
		unsigned long size;
		long long mtime;
		if (sscanf(line, "%63[^\t]\t%lu\t%lld\t%32s\t%7s\t%1s", name, &size, &mtime, md5, ver, letter) != 6 || strlen(md5) != 32)
			continue;   /* a damaged line: that file is hashed again */
		cache_line_t *e = &c[n++];
		snprintf(e->name, sizeof e->name, "%s", name);
		e->size = size;
		e->mtime = mtime;
		snprintf(e->md5, sizeof e->md5, "%s", md5);
		snprintf(e->ver, sizeof e->ver, "%s", strcmp(ver, "-") ? ver : "");
		e->letter = letter[0] == '-' ? 0 : letter[0];
	}
	free(text);
	return n;
}

static int is_bin(const char *name)
{
	const char *dot = strrchr(name, '.');
	return dot && (!strcasecmp(dot, ".bin") || !strcasecmp(dot, ".rom"));
}

int bios_scan(const char *dir, bios_file_t *list, int max, int *hashed)
{
	static cache_line_t old[BIOS_ID_FILES], now[BIOS_ID_FILES];
	static char text[BIOS_ID_FILES * 160];
	char cache[320], path[320];
	int n_old, n_now = 0, n = 0, h = 0;
	struct dirent *de;
	DIR *d;

	if (hashed)
		*hashed = 0;
	snprintf(cache, sizeof cache, "%s/%s", dir, BIOS_ID_CACHE);
	n_old = cache_read(cache, old, BIOS_ID_FILES);
	if (!(d = opendir(dir)))
		return 0;
	while ((de = readdir(d))) {
		struct stat st;
		const char *name = de->d_name;
		if (name[0] == '.' || !strcasecmp(name, BIOS_ID_CACHE) || strlen(name) >= sizeof list->file)
			continue;
		snprintf(path, sizeof path, "%s/%s", dir, name);
		if (stat(path, &st) || !S_ISREG(st.st_mode))
			continue;
		if (st.st_size != BIOS_SIZE) {
			if (st.st_size > BIOS_SIZE)
				say("BIOS folder: %s not used: %lu bytes, not a 512 KB PS1 BIOS (a PS2 or PS3 image?)", name, (unsigned long)st.st_size);
			else if (is_bin(name))
				say("BIOS folder: %s not used: %lu bytes, not a 512 KB PS1 BIOS", name, (unsigned long)st.st_size);
			continue;
		}
		if (n_now >= BIOS_ID_FILES) {
			say("BIOS folder: %s not used: more than %d BIOS files", name, BIOS_ID_FILES);
			continue;
		}
		cache_line_t *e = &now[n_now];
		const cache_line_t *hit = NULL;
		for (int i = 0; i < n_old && !hit; i++)
			if (!strcmp(old[i].name, name) && old[i].size == (unsigned long)st.st_size && old[i].mtime == (long long)st.st_mtime)
				hit = &old[i];
		if (hit)
			*e = *hit;
		else {
			snprintf(e->name, sizeof e->name, "%s", name);
			e->size = (unsigned long)st.st_size;
			e->mtime = (long long)st.st_mtime;
			if (!hash_file(path, e->md5, e->ver, &e->letter)) {
				say("BIOS folder: %s not used: cannot be read", name);
				continue;
			}
			h++;
		}
		n_now++;
		bios_file_t f;
		snprintf(f.file, sizeof f.file, "%s", name);
		bios_identify(e->md5, e->ver, e->letter, &f);
		if (n < max)
			list[n++] = f;
	}
	closedir(d);

	/* A new or changed file, or one gone: the cache again */
	if (h || n_now != n_old) {
		int t = 0;
		for (int i = 0; i < n_now; i++)
			t += snprintf(text + t, sizeof text - t, "%s\t%lu\t%lld\t%s\t%s\t%c\n", now[i].name, now[i].size, now[i].mtime,
				now[i].md5, now[i].ver[0] ? now[i].ver : "-", now[i].letter ? now[i].letter : '-');
		if (ws_file_write_atomic(cache, text, (size_t)t))
			say("BIOS folder: %s not written", cache);
	}
	if (hashed)
		*hashed = h;
	return n;
}
