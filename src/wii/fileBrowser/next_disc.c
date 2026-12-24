/* Finds the other discs of the game that is playing. See next_disc.h. */
#include "next_disc.h"
#include "../../features/disc/cd_formats.h"

#include <stdio.h>
#include <string.h>

static int lc(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

/* The extensions the loader opens, best first (a .cue beats the .bin beside it): the one table, cd_formats.c. */
static int ext_rank(const char *name) { return cd_format_rank(name); }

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

/* The first place s holds the lowercase word w, any case */
static char *find_word(char *s, const char *w)
{
	for (; *s; s++) {
		int i = 0;
		while (w[i] && lc((unsigned char)s[i]) == w[i]) i++;
		if (!w[i]) return s;
	}
	return NULL;
}

/* nd_key over the first len characters of name; lower = 0 keeps the case (nd_title) */
static void name_key(const char *name, int len, char *out, int outlen, int *disc, int *total, int lower)
{
	char grp[ND_NAME];
	int n = 0, depth = 0, g = 0, i, d = 0, t = 0;
	char close = 0;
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
			out[n++] = lower ? (char)lc((unsigned char)c) : c;
	}
	while (n && out[n - 1] == ' ') n--;
	out[n] = 0;
	/* "Game Disc 2" and "Game Disc 2 of 4" written outside brackets */
	{
		char *p = find_word(out, " disc ");
		if (!p) p = find_word(out, " disk ");
		if (p) {
			int dd = 0, tt = 0;
			for (g = 0; p[1 + g] && g < (int)sizeof grp - 1; g++)
				grp[g] = (char)lc((unsigned char)p[1 + g]);
			grp[g] = 0;
			group_disc(grp, &dd, &tt);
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

void nd_key(const char *name, char *out, int outlen, int *disc, int *total)
{
	int len = (int)strlen(name);
	if (ext_rank(name) >= 0) len = (int)(strrchr(name, '.') - name);
	name_key(name, len, out, outlen, disc, total, 1);
}

/* A serial, whatever is between its letters and digits: "slus-01251", "scus_944.61" */
static int group_is_serial(const char *g)
{
	int letters = 0, digits = 0;
	for (; *g >= 'a' && *g <= 'z'; g++) letters++;
	for (; *g; g++) {
		if (*g >= '0' && *g <= '9') digits++;
		else if (*g != '-' && *g != '_' && *g != '.' && *g != ' ') return 0;
	}
	return letters == 4 && digits == 5;
}

int nd_release(const char *name, char *out, int outlen)
{
	char grp[ND_NAME];
	int n = 0, i, g, disc = 0, title = 0;
	if (outlen <= 0) return 0;
	for (i = 0; name[i]; i++) {
		char c = name[i];
		if (c == '(' || c == '[') {
			const char *end = strchr(name + i, c == '(' ? ')' : ']');
			if (!end) break;
			for (g = 0, i++; name + i < end; i++)
				if (g < (int)sizeof grp - 1) grp[g++] = (char)lc((unsigned char)name[i]);
			grp[g] = 0;
			group_disc(grp, &disc, NULL);
			if (disc && !title) break;   /* "(Disc 1).cue": of which game? */
			if (disc) {
				while (n && out[n - 1] == ' ') n--;
				out[n] = 0;
				return disc;
			}
			if (!group_is_serial(grp) && n < outlen - 1)
				n += snprintf(out + n, outlen - n, "(%s)", grp);
			if (n > outlen - 1) n = outlen - 1;
		} else if (c == ' ' || c == '_' || c == '\t') {
			if (n && out[n - 1] != ' ' && n < outlen - 1) out[n++] = ' ';
		} else {
			title |= (c & 0x80) || (c >= '0' && c <= '9') || (lc((unsigned char)c) >= 'a' && lc((unsigned char)c) <= 'z');
			if (n < outlen - 1) out[n++] = (char)lc((unsigned char)c);
		}
	}
	out[0] = 0;
	return 0;
}

void nd_title(const char *name, char *out, int outlen)
{
	const char *dot = strrchr(name, '.');
	int len = (int)strlen(name), disc = 0, n;
	if (outlen <= 0) return;
	/* any short extension goes ("Spyro.cue", "Game.exe"); "Dr. Mario" keeps its dot (a space after it) */
	if (dot && dot != name && strlen(dot) <= 5 && !strchr(dot, ' ') && !strchr(dot, ']') && !strchr(dot, ')'))
		len = (int)(dot - name);
	name_key(name, len, out, outlen, &disc, NULL, 0);
	if (!out[0])   /* a name that is all tags: the name as it is, less the extension */
		snprintf(out, outlen, "%.*s", len, name);
	n = (int)strlen(out);
	while (n > 1 && (out[n - 1] == ' ' || out[n - 1] == '-'))   /* "Game - Disc 2": the dash went with the disc */
		out[--n] = 0;
	if (disc && n < outlen - 1)
		snprintf(out + n, outlen - n, " (Disc %d)", disc);
}

/* Is a folder of this key (nd_key) named like the game? A game whose name is all tags has only such folders. */
static int named_like(const char *folder_key, const char *key)
{
	return *key ? !strncmp(folder_key, key, strlen(key)) : !*folder_key;
}

/* ---- gathering ------------------------------------------------------------------------------ */

#define CD_RANK_WORST 1000   /* above every extension's rank */
#define ND_SUBS ND_MAX   /* subfolders named like the game that one scan of a game folder remembers */

typedef struct {
	nd_list_fn list; void *ud;
	int n, max; nd_disc *d; const char *key; const char *cur_dir; const char *cur_name;
	const char *dir;            /* the folder being scanned */
	char release[ND_NAME];      /* the current disc's (nd_release), "" when its name does not say */
	int base, rank[ND_MAX];     /* where this scan's discs start in d[], and each one's extension rank */
	int collect, nsubs;         /* a game folder's scan also remembers the subfolders named like the game */
	char subs[ND_SUBS][ND_NAME];
} gather;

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

/* One entry of the folder being scanned. The listing is streamed, so a folder of any size is read whole. */
static void visit(void *ctx, const char *name, int isdir)
{
	gather *g = ctx;
	char key[ND_NAME], release[ND_NAME];
	int d = 0, t = 0, r, j;
	if (isdir) {
		if (g->collect && g->nsubs < ND_SUBS) {
			nd_key(name, key, sizeof key, NULL, NULL);
			if (named_like(key, g->key))   /* only folders named like the game */
				snprintf(g->subs[g->nsubs++], ND_NAME, "%s", name);
		}
		return;
	}
	r = ext_rank(name);
	if (r < 0) return;
	nd_key(name, key, sizeof key, &d, &t);
	if (strcmp(key, g->key)) return;
	if (g->release[0] && (!nd_release(name, release, sizeof release) || strcmp(release, g->release)))
		r += CD_RANK_WORST;   /* another release of the game: only when this disc of the current one is not here */
	for (j = g->base; j < g->n; j++)
		if (g->d[j].disc == d) break;
	if (j < g->n) {   /* the same disc again (.bin beside .cue): the better one wins */
		if (r < g->rank[j - g->base]) { join(g->d[j].path, g->dir, name); g->rank[j - g->base] = r; }
		return;
	}
	if (g->n >= g->max || g->n - g->base >= ND_MAX) return;
	memset(&g->d[g->n], 0, sizeof g->d[0]);
	join(g->d[g->n].path, g->dir, name);
	g->d[g->n].disc = d;
	g->d[g->n].total = t;
	g->rank[g->n - g->base] = r;
	g->n++;
}

/* Adds the images of the game in DIR, one per disc number (.cue before .bin). */
static void gather_dir(gather *g, const char *dir, int collect)
{
	int i;
	g->dir = dir;
	g->base = g->n;
	g->collect = collect;
	if (collect) g->nsubs = 0;
	if (g->list(g->ud, dir, visit, g) < 0) return;
	if (same_dir(dir, g->cur_dir)) {   /* the folder that is playing: keep the file that is playing */
		char key[ND_NAME];
		int d = 0;
		nd_key(g->cur_name, key, sizeof key, &d, NULL);
		for (i = g->base; i < g->n; i++)
			if (g->d[i].disc == d) {
				join(g->d[i].path, dir, g->cur_name);
				g->d[i].current = 1;
			}
	}
}

/* The game folder: its own images, then the subfolders named like the game (one folder per disc). */
static void gather_game(gather *g, const char *game_dir)
{
	char sub[ND_PATH];
	int i;
	gather_dir(g, game_dir, 1);
	for (i = 0; i < g->nsubs && g->n < g->max; i++) {
		join(sub, game_dir, g->subs[i]);
		gather_dir(g, sub, 0);   /* g->subs is not touched: collect is off */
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
	char cur_dir[ND_PATH], game_dir[ND_PATH], key[ND_NAME], folder_key[ND_NAME];
	const char *cur_name, *folder;
	gather g;
	int d0 = 0, t0 = 0;
	if (!cur_path || !*cur_path || max < 1) return 0;
	parent_of(cur_path, cur_dir, sizeof cur_dir, &cur_name);
	if (!*cur_name) return 0;
	nd_key(cur_name, key, sizeof key, &d0, &t0);
	memset(&g, 0, sizeof g);
	g.list = list; g.ud = ud;
	nd_release(cur_name, g.release, sizeof g.release);
	g.d = out; g.max = max; g.key = key; g.cur_dir = cur_dir; g.cur_name = cur_name;
	/* One folder per disc (the game folder is the parent of the disc folder) is the layout where the folder
	 * is named like the game. Anything else is flat, and its parent is no business of ours. */
	parent_of(cur_dir, game_dir, sizeof game_dir, &folder);
	nd_key(folder, folder_key, sizeof folder_key, NULL, NULL);
	if (*game_dir && named_like(folder_key, key))
		gather_game(&g, game_dir);
	if (!has_current(&g)) {   /* flat: the discs sit beside the current file */
		g.n = 0;
		gather_dir(&g, cur_dir, 0);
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
