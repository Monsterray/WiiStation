/**
 * WiiStation - config_parse.h
 *
 * The two scans in the settings-file parser, on their own so that a host test can feed
 * them a malformed line. Everything here works in place on one line of the file and has
 * no dependency on libogc, so tests/config_parse_test.c runs the same code the Wii runs.
 *
 * Both scans used to have no end test. A line with an opening quote and no closing one,
 * or a line with no separator at all -- a blank line, for example -- walked off the end
 * of the caller's 256-byte buffer and wrote a zero into whatever was after it. Hand
 * editing the settings file is the only way to set the SMB fields, so this was easy to
 * reach.
**/

#ifndef CONFIG_PARSE_H
#define CONFIG_PARSE_H

#include <stdio.h>    /* FILE, fgets, fgetc */
#include <stdlib.h>   /* malloc, realloc, free */
#include <string.h>   /* memcpy, strchr */

/* Every caller reads settings/chain lines into a buffer this big and hands the
 * buffer to the scans below. One constant so the size cannot drift apart again
 * (the scans once walked off a 256-byte buffer; see tests/config_parse_test.c). */
#define CONFIG_LINE_MAX 256

#ifdef __cplusplus
extern "C" {
#endif

/* The start of the setting on a line of settings.ini, or NULL for a line that holds none:
 * blank, a comment ('#' or ';', as INI files have them) or a [section] header (the file
 * has no sections; one an INI editor adds is ignored). Leading blanks are skipped, so an
 * indented line still reads. */
static inline char* config_line(char* l)
{
	while(*l == ' ' || *l == '\t')
		++l;
	if(!*l || *l == '\r' || *l == '\n' || *l == '#' || *l == ';' || *l == '[')
		return 0;
	return l;
}

/* The next item of a comma-separated value ("/wiistation/isos, /roms/psx") into out,
 * without the blanks around it. *p moves past the item and its comma. Returns 0 when the
 * list has no more items; an empty item ("a,,b") is skipped. */
static inline int config_list_next(const char** p, char* out, unsigned size)
{
	for(;;) {
		const char* s = *p;
		const char* e;
		unsigned n;

		while(*s == ' ' || *s == '\t' || *s == ',')
			++s;
		if(!*s)
			return 0;
		e = s;
		while(*e && *e != ',')
			++e;
		*p = e;
		while(e > s && (e[-1] == ' ' || e[-1] == '\t'))
			--e;
		n = (unsigned)(e - s);
		if(!n)
			continue;
		if(n >= size)
			n = size - 1;
		memcpy(out, s, n);
		out[n] = 0;
		return 1;
	}
}

/* True for the characters that can come between a key and its value. */
static inline int config_is_sep(char c)
{
	return c == ' ' || c == '\t' || c == ':' || c == '=';
}

/* Split "key = value" in place: writes a zero over the separator and returns the value.
 * Returns NULL when the line holds no separator, and so no value. */
static inline char* config_split(char* kv)
{
	char* vs = kv;

	while(*vs && !config_is_sep(*vs))
		++vs;
	if(!*vs)
		return 0;

	*(vs++) = 0;
	while(config_is_sep(*vs))
		++vs;

	return vs;
}

/* Take the quotes off a quoted value, in place. Give it a value that starts with a quote.
 * A value with no closing quote ends at the end of the line. */
static inline char* config_unquote(char* v)
{
	char* p = ++v;

	while(*p && *p != '"')
		++p;
	*p = 0;

	return v;
}

/* The next whole line of a settings file into line (size bytes, newline kept), or 0 at the
 * end of the file. A line longer than the buffer is not split: fgets would hand its tail
 * over as a line of its own, and a tail that happens to read "FPS = 1" would set FPS. So the
 * rest of such a line is read up to its newline and dropped, and the truncated start is
 * dropped with it. */
static inline int config_getline(char* line, int size, FILE* f)
{
	int c;

	for(;;) {
		if(!fgets(line, size, f))
			return 0;
		if(strchr(line, '\n') || feof(f))
			return 1;
		while((c = fgetc(f)) != '\n' && c != EOF)
			;
	}
}

/* The next line of a chain file that is not blank and not a comment (a '#' line), into line
 * (size bytes, newline cut off). Returns 1 for a line, 0 at the end of the file, -1 for a line
 * that does not fit: its tail would read as a line of its own, so the caller has to refuse the
 * chain. A comment of any length is skipped whole: it holds nothing to lose, and the chains'
 * comments say what they are for, at whatever length that takes. */
static inline int config_chain_line(char* line, int size, FILE* f)
{
	int c;

	while(fgets(line, size, f)) {
		int whole = strchr(line, '\n') != 0 || feof(f);

		if(!whole && line[0] != '#')
			return -1;
		if(!whole)
			while((c = fgetc(f)) != '\n' && c != EOF)
				;
		line[strcspn(line, "\r\n")] = 0;
		if(line[0] && line[0] != '#')
			return 1;
	}
	return 0;
}

/* One settings file's settings, for the count that Save Settings shows (SettingsFrame.cpp):
 * how many settings the new file holds, and how many of them the old file did not hold with
 * the same value. A key on two lines keeps its last value, as the reader takes it. A value is
 * kept as the reader sees it: the blanks at its end cut, the quotes taken off. */
typedef struct { char* key; char* val; } config_kv;
typedef struct { config_kv* kv; int n, cap; } config_table;

static inline void config_table_free(config_table* t)
{
	int i;

	for(i = 0; i < t->n; i++)
		free(t->kv[i].key);   /* the value is in the same block */
	free(t->kv);
	t->kv = 0;
	t->n = t->cap = 0;
}

/* The value of key, or NULL when the table does not hold it. */
static inline const char* config_table_get(const config_table* t, const char* key)
{
	int i;

	for(i = 0; i < t->n; i++)
		if(!strcmp(t->kv[i].key, key))
			return t->kv[i].val;
	return 0;
}

/* Every setting of f into t (start with t zeroed). Returns the number of settings, -1 when
 * memory ran out (t holds what was read until then). */
static inline int config_table_read(config_table* t, FILE* f)
{
	char line[CONFIG_LINE_MAX];

	while(config_getline(line, CONFIG_LINE_MAX, f)) {
		char *l = config_line(line), *v, *e, *s;
		size_t kl, vl;
		int i;

		if(!l || !(v = config_split(l)))
			continue;
		e = v + strlen(v);
		while(e > v && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ' || e[-1] == '\t'))
			*--e = 0;
		if(*v == '"')
			v = config_unquote(v);
		kl = strlen(l) + 1;
		vl = strlen(v) + 1;
		if(!(s = (char*)malloc(kl + vl)))
			return -1;
		memcpy(s, l, kl);
		memcpy(s + kl, v, vl);
		for(i = 0; i < t->n && strcmp(t->kv[i].key, l); i++)
			;
		if(i < t->n)
			free(t->kv[i].key);
		else {
			if(t->n == t->cap) {
				int cap = t->cap ? t->cap * 2 : 64;
				config_kv* kv = (config_kv*)realloc(t->kv, cap * sizeof *kv);
				if(!kv) {
					free(s);
					return -1;
				}
				t->kv = kv;
				t->cap = cap;
			}
			i = t->n++;
		}
		t->kv[i].key = s;
		t->kv[i].val = s + kl;
	}
	return t->n;
}

/* How many settings of after the table before does not hold with the same value. */
static inline int config_table_changed(const config_table* before, const config_table* after)
{
	int i, n = 0;

	for(i = 0; i < after->n; i++) {
		const char* old = config_table_get(before, after->kv[i].key);
		n += !old || strcmp(old, after->kv[i].val) != 0;
	}
	return n;
}

/* config_table_changed, and also every setting before held that after no longer holds (a game's file drops a
 * setting that went back to settings.ini's value: Save > This Game, Q39, Monty 2026-12-14). */
static inline int config_table_diff(const config_table* before, const config_table* after)
{
	int i, n = config_table_changed(before, after);

	for(i = 0; i < before->n; i++)
		n += !config_table_get(after, before->kv[i].key);
	return n;
}

#ifdef __cplusplus
}
#endif

#endif
