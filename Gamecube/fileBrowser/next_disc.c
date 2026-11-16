/* Finds the other discs of the game that is playing. See next_disc.h. */
#include "next_disc.h"

#include <stdio.h>
#include <string.h>

static int lc(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int eqi(const char *a, const char *b)
{
	for (; *a && *b; a++, b++)
		if (lc((unsigned char)*a) != lc((unsigned char)*b)) return 0;
	return *a == *b;
}

/* Extensions the loader opens, best first: a .cue beats the .bin beside it. */
static const char *const exts[] = { "cue", "chd", "pbp", "iso", "ccd", "mds", "toc", "cbn", "img", "bin", "mdf", NULL };

static int ext_rank(const char *name)
{
	const char *dot = strrchr(name, '.');
	int i;
	if (!dot) return -1;
	for (i = 0; exts[i]; i++)
		if (eqi(dot + 1, exts[i])) return i;
	return -1;
}

int nd_is_image(const char *name) { return ext_rank(name) >= 0; }

/* "disc 2", "disk2", "disc 2 of 4", "disc2of4" inside one bracket group (already lowercase) */
static void group_disc(const char *g, int *disc, int *total)
{
	const char *p = strstr(g, "disc");
	if (!p) p = strstr(g, "disk");
	if (!p) return;
	p += 4;
	while (*p == ' ') p++;
	if (*p < '0' || *p > '9') return;
	{
		int n = 0;
		while (*p >= '0' && *p <= '9') n = n * 10 + (*p++ - '0');
		if (disc && !*disc) *disc = n;
	}
	while (*p == ' ') p++;
	if (p[0] == 'o' && p[1] == 'f') {
		int m = 0;
		p += 2;
		while (*p == ' ') p++;
		while (*p >= '0' && *p <= '9') m = m * 10 + (*p++ - '0');
		if (total && !*total) *total = m;
	}
}

void nd_key(const char *name, char *out, int outlen, int *disc, int *total)
{
	char grp[ND_NAME];
	int n = 0, depth = 0, g = 0, len = (int)strlen(name), i, d = 0, t = 0;
	char close = 0;
	if (ext_rank(name) >= 0) len = (int)(strrchr(name, '.') - name);
	for (i = 0; i < len; i++) {
		char c = name[i];
		if (depth) {
			if (c == close) {
				grp[g] = 0;
				group_disc(grp, &d, &t);
				depth = 0;
			} else if (g < (int)sizeof grp - 1)
				grp[g++] = (char)lc((unsigned char)c);
			continue;
		}
		if (c == '(' || c == '[') {
			depth = 1;
			close = c == '(' ? ')' : ']';
			g = 0;
			continue;
		}
		if (c == ' ' || c == '_' || c == '\t') {
			if (n && out[n - 1] != ' ' && n < outlen - 1) out[n++] = ' ';
		} else if (n < outlen - 1)
			out[n++] = (char)lc((unsigned char)c);
	}
	while (n && out[n - 1] == ' ') n--;
	out[n] = 0;
	/* "Game Disc 2" and "Game Disc 2 of 4" written outside brackets */
	{
		char *p = strstr(out, " disc ");
		if (!p) p = strstr(out, " disk ");
		if (p) {
			int dd = 0, tt = 0;
			group_disc(p + 1, &dd, &tt);
			if (dd) {
				if (!d) d = dd;
				if (!t) t = tt;
				*p = 0;
			}
		}
	}
	if (disc) *disc = d;
	if (total) *total = t;
}

/* ---- gathering ------------------------------------------------------------------------------ */

typedef struct { int n, max; nd_disc *d; const char *key; const char *cur_dir; const char *cur_name; } gather;

static void join(char *out, const char *dir, const char *name)
{
	snprintf(out, ND_PATH, "%s/%s", dir, name);
}

static int same_dir(const char *a, const char *b)
{
	size_t la = strlen(a), lb = strlen(b);
	while (la && (a[la - 1] == '/' || a[la - 1] == '\\')) la--;
	while (lb && (b[lb - 1] == '/' || b[lb - 1] == '\\')) lb--;
	if (la != lb) return 0;
	for (size_t i = 0; i < la; i++) {
		int x = lc((unsigned char)a[i]), y = lc((unsigned char)b[i]);
		if (x == '\\') x = '/';
		if (y == '\\') y = '/';
		if (x != y) return 0;
	}
	return 1;
}

/* Adds the images of KEY in DIR, one per disc number (.cue before .bin). */
static void gather_dir(gather *g, nd_list_fn list, void *ud, const char *dir)
{
	static char names[ND_MAX * 8][ND_NAME];   /* not re-entrant; one folder at a time */
	unsigned char isdir[ND_MAX * 8];
	int rank[ND_MAX];
	int cnt = list(ud, dir, names, isdir, ND_MAX * 8), i, j, base = g->n;
	if (cnt < 0) return;
	for (i = 0; i < cnt; i++) {
		char key[ND_NAME];
		int d = 0, t = 0, r;
		if (isdir[i]) continue;
		r = ext_rank(names[i]);
		if (r < 0) continue;
		nd_key(names[i], key, sizeof key, &d, &t);
		if (strcmp(key, g->key)) continue;
		for (j = base; j < g->n; j++)
			if (g->d[j].disc == d) break;
		if (j < g->n) {   /* the same disc again (.bin beside .cue): the better extension wins */
			if (r < rank[j - base]) { join(g->d[j].path, dir, names[i]); rank[j - base] = r; }
			continue;
		}
		if (g->n >= g->max || g->n - base >= ND_MAX) continue;
		memset(&g->d[g->n], 0, sizeof g->d[0]);
		join(g->d[g->n].path, dir, names[i]);
		g->d[g->n].disc = d;
		g->d[g->n].total = t;
		rank[g->n - base] = r;
		g->n++;
	}
	if (same_dir(dir, g->cur_dir)) {   /* the folder that is playing: keep the file that is playing */
		for (i = base; i < g->n; i++) {
			char key[ND_NAME];
			int d = 0;
			nd_key(g->cur_name, key, sizeof key, &d, NULL);
			if (g->d[i].disc == d) {
				join(g->d[i].path, dir, g->cur_name);
				g->d[i].current = 1;
			}
		}
	}
}

static void gather_game(gather *g, nd_list_fn list, void *ud, const char *game_dir)
{
	static char names[ND_MAX * 8][ND_NAME];
	unsigned char isdir[ND_MAX * 8];
	char sub[ND_PATH];
	int cnt, i;
	gather_dir(g, list, ud, game_dir);
	cnt = list(ud, game_dir, names, isdir, ND_MAX * 8);
	for (i = 0; i < cnt && g->n < g->max; i++) {
		char key[ND_NAME];
		size_t kl = strlen(g->key);
		if (!isdir[i]) continue;
		nd_key(names[i], key, sizeof key, NULL, NULL);
		if (strncmp(key, g->key, kl)) continue;   /* only folders named like the game */
		join(sub, game_dir, names[i]);
		gather_dir(g, list, ud, sub);
	}
}

static void parent_of(const char *path, char *dir, int dlen, const char **base)
{
	const char *s = strrchr(path, '/'), *b = strrchr(path, '\\');
	size_t n;
	if (b && (!s || b > s)) s = b;
	if (!s) { dir[0] = 0; *base = path; return; }
	n = (size_t)(s - path);
	if ((int)n >= dlen) n = dlen - 1;
	memcpy(dir, path, n);
	dir[n] = 0;
	*base = s + 1;
}

static int has_current(const gather *g)
{
	int i;
	for (i = 0; i < g->n; i++)
		if (g->d[i].current) return 1;
	return 0;
}

static void sort_discs(nd_disc *d, int n)
{
	int i, j;
	for (i = 1; i < n; i++) {
		nd_disc t = d[i];
		for (j = i - 1; j >= 0; j--) {
			int a = d[j].disc ? d[j].disc : 1000, b = t.disc ? t.disc : 1000;
			if (a < b || (a == b && strcmp(d[j].path, t.path) <= 0)) break;
			d[j + 1] = d[j];
		}
		d[j + 1] = t;
	}
}

int nd_find(const char *cur_path, nd_list_fn list, void *ud, nd_disc *out, int max)
{
	char cur_dir[ND_PATH], game_dir[ND_PATH], key[ND_NAME];
	const char *cur_name, *unused;
	gather g;
	int d0 = 0, t0 = 0;
	if (!cur_path || !*cur_path || max < 1) return 0;
	parent_of(cur_path, cur_dir, sizeof cur_dir, &cur_name);
	if (!*cur_name) return 0;
	nd_key(cur_name, key, sizeof key, &d0, &t0);
	memset(&g, 0, sizeof g);
	g.d = out; g.max = max; g.key = key; g.cur_dir = cur_dir; g.cur_name = cur_name;
	/* one folder per disc: the game folder is the parent of the disc folder */
	parent_of(cur_dir, game_dir, sizeof game_dir, &unused);
	if (*game_dir)
		gather_game(&g, list, ud, game_dir);
	if (!has_current(&g)) {   /* flat: the discs sit beside the current file */
		g.n = 0;
		gather_dir(&g, list, ud, cur_dir);
	}
	if (!has_current(&g)) {   /* nothing listable: the current disc alone */
		g.n = 0;
		memset(&out[0], 0, sizeof out[0]);
		snprintf(out[0].path, ND_PATH, "%s", cur_path);
		out[0].disc = d0; out[0].total = t0; out[0].current = 1;
		return 1;
	}
	sort_discs(out, g.n);
	return g.n;
}

int nd_pick(const nd_disc *d, int n, int wanted)
{
	int i;
	for (i = 0; i < n; i++)
		if (d[i].disc == wanted) return i;
	return -1;
}

int nd_next(const nd_disc *d, int n)
{
	int i;
	if (n < 2) return -1;
	for (i = 0; i < n; i++)
		if (d[i].current) return (i + 1) % n;
	return -1;
}
