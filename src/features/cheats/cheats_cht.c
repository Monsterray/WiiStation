/* cheats_cht.c -- DuckStation's .cht files (chtdb): the index of a file, one cheat's body, its program
 * and options, and the enabled list (cheats.h).
 *
 * A file is sections: "[Group\Name]", then "Key = value" lines (Type, Activation, Description, Option,
 * OptionRange, Ignore, Author) and code lines, in any order; ';' starts a comment line. */
#include <ctype.h>
#include <string.h>
#include "cheats.h"

#define LINE_MAX_ 1024	/* longer lines (a long Description) are read in pieces; only a piece that starts a line counts */

static int starts(const char *s, const char *key)
{
	return !strncmp(s, key, strlen(key));
}

/* "Key = value": the value after the '=' and its blanks, or NULL when the line is not that key */
static const char *keyval(const char *s, const char *key)
{
	size_t n = strlen(key);
	if (strncmp(s, key, n))
		return NULL;
	s += n;
	while (*s == ' ' || *s == '\t')
		s++;
	if (*s != '=')
		return NULL;
	s++;
	while (*s == ' ' || *s == '\t')
		s++;
	return s;
}

/* A number, decimal or 0x hex */
static int32_t num(const char *s, const char **end)
{
	char *e;
	long v;
	while (*s == ' ' || *s == '\t')
		s++;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		v = (long)strtoul(s + 2, &e, 16);
	else
		v = strtol(s, &e, 10);
	if (end)
		*end = e;
	return (int32_t)v;
}

static int grow(cheat_index *ix)
{
	if (ix->n == ix->cap) {
		const int cap = ix->cap ? ix->cap * 2 : 64;
		cheat_entry *e = (cheat_entry *)CHEATS_REALLOC(ix->e, (uint32_t)cap * sizeof *e);
		if (!e)
			return -1;
		ix->e = e;
		ix->cap = cap;
	}
	return 0;
}

static int addname(cheat_index *ix, const char *s, size_t len, uint32_t *at)
{
	if (ix->namesLen + len + 1 > ix->namesCap) {
		uint32_t cap = ix->namesCap ? ix->namesCap * 2 : 4096;
		char *p;
		while (cap < ix->namesLen + len + 1)
			cap *= 2;
		if (!(p = (char *)CHEATS_REALLOC(ix->names, cap)))
			return -1;
		ix->names = p;
		ix->namesCap = cap;
	}
	memcpy(ix->names + ix->namesLen, s, len);
	ix->names[ix->namesLen + len] = 0;
	*at = ix->namesLen;
	ix->namesLen += (uint32_t)len + 1;
	return 0;
}

static int wanted(const char *name, size_t len, const char *const *want, int nWant, unsigned char *found)
{
	int k;
	for (k = 0; k < nWant; k++)
		if (!found[k] && strlen(want[k]) == len && !memcmp(want[k], name, len)) {
			found[k] = 1;
			return 1;
		}
	return 0;
}

int cht_scan(FILE *f, cheat_index *ix, const char *const *want, int nWant)
{
	char line[LINE_MAX_];
	uint32_t off = 0;
	int cur = -1, atStart = 1, left = nWant;
	unsigned char *found = NULL;

	if (want && nWant > 0 && !(found = (unsigned char *)calloc((size_t)nWant, 1)))
		return -1;
	while (fgets(line, sizeof line, f)) {
		const size_t len = strlen(line);
		const int start = atStart;
		atStart = len > 0 && line[len - 1] == '\n';
		off += (uint32_t)len;
		if (!start)
			continue;
		if (line[0] == '[') {
			const char *close = strrchr(line, ']');
			uint32_t at;
			if (cur >= 0) {
				ix->e[cur].len = off - (uint32_t)len - ix->e[cur].body;
				if (ix->e[cur].flags & CHEAT_F_IGNORE) {	/* not listed: forget it and its name */
					ix->namesLen = ix->e[cur].name;
					ix->n--;
				}
				cur = -1;
			}
			if (want && left == 0)
				break;
			if (!close || close == line + 1)
				continue;
			if (want && !wanted(line + 1, (size_t)(close - line - 1), want, nWant, found))
				continue;
			if (grow(ix) || addname(ix, line + 1, (size_t)(close - line - 1), &at)) {
				ix->error = 1;
				break;
			}
			cur = ix->n++;
			memset(&ix->e[cur], 0, sizeof ix->e[cur]);
			ix->e[cur].name = at;
			ix->e[cur].body = off;
			if (want)
				left--;
			continue;
		}
		if (cur < 0)
			continue;
		{
			cheat_entry *e = &ix->e[cur];
			const char *v;
			cheat_line l;
			if (starts(line, "Option") && keyval(line, "Option")) {
				if (e->options < 0xFFFF)
					e->options++;
			} else if ((v = keyval(line, "OptionRange")) != NULL) {
				const char *end;
				e->lo = num(v, &end);
				e->hi = *end == ':' ? num(end + 1, NULL) : e->lo;
				if (e->hi < e->lo)
					e->hi = e->lo;
				e->flags |= CHEAT_F_RANGE;
			} else if ((v = keyval(line, "Ignore")) != NULL) {
				if (tolower((unsigned char)v[0]) == 't' || v[0] == '1')
					e->flags |= CHEAT_F_IGNORE;
			} else if ((v = keyval(line, "Activation")) != NULL) {
				if (starts(v, "Manual"))
					e->flags |= CHEAT_F_MANUAL;
			} else if ((v = keyval(line, "Type")) != NULL) {
				if (!starts(v, "Gameshark") && !(e->flags & CHEAT_F_UNSUPPORTED)) {
					e->flags |= CHEAT_F_UNSUPPORTED;
					e->bad = 0xFF;
				}
			} else if (cheat_parse_line(line, 0, &l) && !(e->flags & CHEAT_F_UNSUPPORTED)) {
				/* the type of every line that could start a code: a second line of 50/53/C2/F3 is a
				 * 30/80/90 or F3 line, which runs anyway; F4's data lines follow a refused F4 */
				if (cheat_unsupported(&l, 1) && cheat_code_lines(&l) == 1) {
					e->flags |= CHEAT_F_UNSUPPORTED;
					e->bad = (uint8_t)(l.code >> 24);
				}
			}
		}
	}
	if (cur >= 0) {
		ix->e[cur].len = off - ix->e[cur].body;
		if (ix->e[cur].flags & CHEAT_F_IGNORE) {
			ix->namesLen = ix->e[cur].name;
			ix->n--;
		}
	}
	ix->bytes = off;
	free(found);
	return ix->error ? -1 : ix->n;
}

void cht_free(cheat_index *ix)
{
	CHEATS_FREE(ix->e);
	CHEATS_FREE(ix->names);
	memset(ix, 0, sizeof *ix);
}

int cht_find(const cheat_index *ix, const char *name)
{
	int i;
	for (i = 0; i < ix->n; i++)
		if (!strcmp(cht_name(ix, i), name))
			return i;
	return -1;
}

uint32_t cht_bytes(const cheat_index *ix)
{
	return (uint32_t)ix->cap * (uint32_t)sizeof(cheat_entry) + ix->namesCap;
}

int cht_body(FILE *f, const cheat_entry *e, char *buf, int size)
{
	size_t n = e->len < (uint32_t)(size - 1) ? e->len : (size_t)(size - 1);
	if (size <= 0 || fseek(f, (long)e->body, SEEK_SET))
		return -1;
	n = fread(buf, 1, n, f);
	buf[n] = 0;
	return (int)n;
}

/* The next line of a body: its start, and *next the one after */
static const char *nextline(const char *s, const char **next)
{
	const char *nl = strchr(s, '\n');
	*next = nl ? nl + 1 : s + strlen(s);
	return s;
}

int cht_program(const char *body, uint32_t opt, cheat_line *out, int max)
{
	const char *s = body, *next;
	int n = 0;
	while (*s) {
		cheat_line l;
		nextline(s, &next);
		if (cheat_parse_line(s, opt, &l)) {
			if (n >= max)
				return -1;
			out[n++] = l;
		}
		s = next;
	}
	return n;
}

int cht_option(const char *body, int k, char *name, int size, uint32_t *value)
{
	const char *s = body, *next;
	while (*s) {
		const char *v;
		nextline(s, &next);
		if ((v = keyval(s, "Option")) != NULL && k-- == 0) {
			/* "Name:value": the name may hold ':' itself, the value is after the last one */
			const char *end = v, *colon = NULL;
			int len;
			while (*end && *end != '\r' && *end != '\n') {
				if (*end == ':')
					colon = end;
				end++;
			}
			if (!colon)
				colon = end;
			len = (int)(colon - v);
			if (name && size > 0) {
				if (len > size - 1)
					len = size - 1;
				memcpy(name, v, (size_t)len);
				name[len] = 0;
			}
			if (value)
				*value = *colon == ':' ? (uint32_t)num(colon + 1, NULL) : 0;
			return 0;
		}
		s = next;
	}
	return -1;
}

int cht_key(const char *body, const char *key, char *out, int size)
{
	const char *s = body, *next;
	while (*s) {
		const char *v;
		nextline(s, &next);
		if ((v = keyval(s, key)) != NULL) {
			int len = 0;
			while (v[len] && v[len] != '\r' && v[len] != '\n')
				len++;
			while (len > 0 && (v[len - 1] == ' ' || v[len - 1] == '\t'))
				len--;
			if (out && size > 0) {
				if (len > size - 1)
					len = size - 1;
				memcpy(out, v, (size_t)len);
				out[len] = 0;
			}
			return 0;
		}
		s = next;
	}
	if (out && size > 0)
		out[0] = 0;
	return -1;
}

int cht_option_of(const char *body, uint32_t v)
{
	uint32_t x;
	int k;
	for (k = 0; cht_option(body, k, NULL, 0, &x) == 0; k++)
		if (x == v)
			return k;
	return -1;
}

uint32_t cht_value(const cheat_entry *e, const char *body)
{
	uint32_t v = 0;
	if (e->flags & CHEAT_F_RANGE)
		return (uint32_t)(e->value < e->lo ? e->lo : e->value > e->hi ? e->hi : e->value);
	if (e->options && body && cht_option(body, e->value >= 0 && e->value < e->options ? e->value : 0, NULL, 0, &v))
		v = 0;
	return v;
}

int cht_serial(const char *id, char *out, int size)
{
	int i = 0, o = 0;
	if (!id || !*id || size < 2)
		return -1;
	while (id[i] && isalpha((unsigned char)id[i])) {
		if (o >= size - 1) return -1;
		out[o++] = id[i++];
	}
	if (i > 0 && id[i]) {
		if (o >= size - 1) return -1;
		out[o++] = '-';
	}
	while (id[i]) {
		if (o >= size - 1) return -1;
		out[o++] = id[i++];
	}
	out[o] = 0;
	return 0;
}

/*  The enabled list  */

int cheat_list_read(FILE *f, cheat_on **out)
{
	char line[LINE_MAX_];
	cheat_on *l = NULL;
	int n = 0, cap = 0;
	*out = NULL;
	while (fgets(line, sizeof line, f)) {
		char *e = line + strlen(line), *eq;
		while (e > line && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t'))
			*--e = 0;
		if (!line[0] || line[0] == ';')
			continue;
		if (n == cap) {
			cheat_on *p = (cheat_on *)realloc(l, (size_t)(cap = cap ? cap * 2 : 16) * sizeof *p);
			if (!p) {
				cheat_list_free(l, n);
				return -1;
			}
			l = p;
		}
		/* "Name = value": the last " = " (a name may hold '=') */
		eq = NULL;
		{
			char *p = line;
			while ((p = strstr(p, " = ")) != NULL)
				eq = p++;
		}
		l[n].hasValue = eq != NULL;
		l[n].value = 0;
		if (eq) {
			l[n].value = (uint32_t)num(eq + 3, NULL);
			*eq = 0;
		}
		if (!(l[n].name = (char *)malloc(strlen(line) + 1))) {
			cheat_list_free(l, n);
			return -1;
		}
		strcpy(l[n].name, line);
		n++;
	}
	*out = l;
	return n;
}

void cheat_list_free(cheat_on *l, int n)
{
	int i;
	for (i = 0; i < n; i++)
		free(l[i].name);
	free(l);
}

int cheat_list_write(FILE *f, const cheat_on *l, int n)
{
	int i;
	for (i = 0; i < n; i++)
		if ((l[i].hasValue ? fprintf(f, "%s = 0x%X\n", l[i].name, (unsigned)l[i].value)
		                   : fprintf(f, "%s\n", l[i].name)) < 0)
			return -1;
	return ferror(f) ? -1 : 0;
}
