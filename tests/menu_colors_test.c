/* menu_colors_test.c - the menu's colors stay in one place.
 *
 * Every color the menu draws is a name in src/ui/libgui/MenuColors.h. This fails when a GXColor written
 * with numbers appears in any other file of src/ui/menu or src/ui/libgui:
 *   (GXColor){r, g, b, a}         a compound literal
 *   GXColor{r, g, b, a}           a C++ temporary
 *   GXColor x = {r, g, b, a}, ... a declaration (arrays too: every {r, g, b, a} in it)
 *   #define X {r, g, b, a}        a macro used as a color
 * where at least one of r, g, b is a number (decimal or hex); so {255, 255, 255, alpha} counts, and a
 * color made from others ({c.r, c.g, c.b, 255}) does not. Comments and strings are skipped, and so are
 * brace lists that are not GXColor (rectangles: int lines[][4] = {{420, 200, 408, 204}, ...}).
 *
 *     menu_colors_test ROOT LIST     LIST: a file with one source path per line, relative to ROOT (run.sh writes it)
 *
 * It first checks itself on samples, then every listed file. Exit 0 = no literal, 1 = a literal (or a
 * failed self-check, or too few files: the list was not built). */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Files that may hold a literal, each with its reason. MenuColors.h is the palette itself. */
static const char *const ALLOWED[] = {
	"MenuColors.h",		/* the palette */
};

static int report;	/* 1: print each hit */

/* Blank comments, strings and character literals (newlines kept, so line numbers hold) */
static void strip(char *s)
{
	for (char *p = s; *p; p++) {
		if (p[0] == '/' && p[1] == '/') {
			while (*p && *p != '\n') *p++ = ' ';
			if (!*p) break;
		} else if (p[0] == '/' && p[1] == '*') {
			*p++ = ' '; *p = ' ';
			while (p[1] && !(p[1] == '*' && p[2] == '/')) { p++; if (*p != '\n') *p = ' '; }
			if (!p[1]) break;
			p[1] = ' '; p[2] = ' '; p += 2;
		} else if (*p == '"' || *p == '\'') {
			char q = *p;
			*p++ = ' ';
			while (*p && *p != q && *p != '\n') {
				if (*p == '\\' && p[1]) *p++ = ' ';
				*p++ = ' ';
			}
			if (!*p) break;
			if (*p == q) *p = ' ';
		}
	}
}

static int line_of(const char *base, const char *p)
{
	int n = 1;
	for (const char *q = base; q < p; q++) n += *q == '\n';
	return n;
}

static const char *skip_ws(const char *p)
{
	while (*p && isspace((unsigned char)*p)) p++;
	return p;
}

static int is_ident(char c) { return isalnum((unsigned char)c) || c == '_'; }

/* Is [a, b) an integer literal (decimal or 0x hex), spaces around it allowed? */
static int is_number(const char *a, const char *b)
{
	while (a < b && isspace((unsigned char)*a)) a++;
	while (b > a && isspace((unsigned char)b[-1])) b--;
	if (a == b) return 0;
	if (b - a > 2 && a[0] == '0' && (a[1] == 'x' || a[1] == 'X')) {
		for (a += 2; a < b; a++) if (!isxdigit((unsigned char)*a)) return 0;
		return 1;
	}
	for (; a < b; a++) if (!isdigit((unsigned char)*a)) return 0;
	return 1;
}

/* p at '{': its matching '}' (or NULL) */
static const char *close_of(const char *p)
{
	int depth = 0;
	for (; *p; p++) {
		if (*p == '{') depth++;
		else if (*p == '}' && --depth == 0) return p;
	}
	return NULL;
}

/* p at '{' of a group with no '{' inside: 1 if it is {r, g, b, a} with a number among r, g, b */
static int color_group(const char *p, const char *end)
{
	const char *item[5];
	int n = 0, paren = 0;
	item[n++] = p + 1;
	for (const char *q = p + 1; q < end; q++) {
		if (*q == '(') paren++;
		else if (*q == ')') paren--;
		else if (*q == ',' && !paren) {
			if (n == 4) return 0;
			item[n++] = q + 1;
		}
	}
	if (n != 4) return 0;
	const char *stop[4] = { item[1] - 1, item[2] - 1, item[3] - 1, end };
	for (int i = 0; i < 3; i++)
		if (is_number(item[i], stop[i])) return 1;
	return 0;
}

/* The groups found so far in this file: GXColor x = (GXColor){...} is found twice and counts once */
static const char *seen[4096];
static int nSeen;

static int new_group(const char *p)
{
	for (int i = 0; i < nSeen; i++)
		if (seen[i] == p) return 0;
	if (nSeen < (int)(sizeof seen / sizeof seen[0])) seen[nSeen++] = p;
	return 1;
}

/* Every innermost brace group in [p, end) that is a color: count them */
static int groups_in(const char *name, const char *base, const char *p, const char *end)
{
	int hits = 0;
	for (; p < end; p++) {
		if (*p != '{') continue;
		const char *c = close_of(p);
		if (!c || c > end) break;
		const char *inner = memchr(p + 1, '{', (size_t)(c - p - 1));
		if (inner) continue;		/* not innermost: its groups come next */
		if (color_group(p, c) && new_group(p)) {
			hits++;
			if (report) printf("%s:%d: a GXColor literal: use a name from MenuColors.h\n", name, line_of(base, p));
		}
		p = c;
	}
	return hits;
}

/* The hits in one (stripped) text */
static int scan(const char *name, const char *s)
{
	int hits = 0;
	nSeen = 0;
	for (const char *p = s; (p = strstr(p, "GXColor")) != NULL; p += 7) {
		if ((p > s && is_ident(p[-1])) || is_ident(p[7])) continue;
		const char *b = p;
		while (b > s && isspace((unsigned char)b[-1])) b--;
		const char *a = skip_ws(p + 7);
		if (b > s && b[-1] == '(' && *a == ')') {		/* (GXColor){...} */
			a = skip_ws(a + 1);
			if (*a == '{') { const char *c = close_of(a); if (c) hits += groups_in(name, s, a, c + 1); }
			continue;
		}
		if (*a == '{') {					/* GXColor{...} */
			const char *c = close_of(a);
			if (c) hits += groups_in(name, s, a, c + 1);
			continue;
		}
		while (*a == '*' || *a == '&' || isspace((unsigned char)*a)) a++;
		if (!is_ident(*a) || isdigit((unsigned char)*a)) continue;
		while (is_ident(*a)) a++;				/* the name */
		a = skip_ws(a);
		while (*a == '[') { while (*a && *a != ']') a++; if (*a) a = skip_ws(a + 1); }
		if (*a != '=' && *a != ',') continue;			/* a parameter, a member, a return type */
		const char *e = a;					/* the declaration: to its ';' */
		int depth = 0;
		for (; *e; e++) {
			if (*e == '{' || *e == '(') depth++;
			else if (*e == '}' || *e == ')') { if (--depth < 0) break; }
			else if (*e == ';' && !depth) break;
		}
		hits += groups_in(name, s, a, e);
	}
	for (const char *p = s; (p = strstr(p, "#define")) != NULL; p += 7) {
		const char *a = skip_ws(p + 7);
		while (is_ident(*a)) a++;
		while (*a == ' ' || *a == '\t') a++;
		if (*a != '{') continue;
		const char *c = close_of(a);
		const char *nl = strchr(a, '\n');
		if (c && (!nl || c < nl)) hits += groups_in(name, s, a, c + 1);
	}
	return hits;
}

static int scan_text(const char *name, const char *text)
{
	size_t n0 = strlen(text) + 1;
	char *s = malloc(n0);
	memcpy(s, text, n0);
	strip(s);
	int n = scan(name, s);
	free(s);
	return n;
}

static int self_check(void)
{
	static const struct { const char *code; int hits; } T[] = {
		{ "fill(gfx, 0, 0, 1, 1, (GXColor){52, 52, 52, 255});", 1 },
		{ "fill(gfx, 0, 0, 1, 1, (GXColor) {0,0,0,0xFF});", 1 },
		{ "x = on ? (GXColor){1, 2, 3, 4} : (GXColor){5, 6, 7, 8};", 2 },
		{ "gfx.setColor((GXColor){255, 255, 255, alpha});", 1 },
		{ "f(GXColor{1, 2, 3, 4});", 1 },
		{ "GXColor c = GXColor{1, 2, 3, 4};", 1 },
		{ "GXColor c = on ? (GXColor) {1, 2, 3, 4} : (GXColor) {5, 6, 7, 8};", 2 },
		{ "const GXColor DARK = {62, 62, 62, 255}, MID = {90, 90, 90, 255};", 2 },
		{ "static GXColor c[2] = {{1, 2, 3, 4},\n {5, 6, 7, 8}};", 2 },
		{ "\tGXColor background = {0, 0, 0, 0xff};", 1 },
		{ "GXColor a, b = {1, 2, 3, 4};", 1 },
		{ "void f(GXColor a, GXColor b) { int r[4] = {1, 2, 3, 4}; }", 0 },
		{ "#define STD_TITLE_COLOR\t\t{ 56, 56, 56, 255 }", 1 },
		{ "int lines[2][4] = {{164, 285, 221, 244}, {476, 285, 419, 244}};", 0 },
		{ "static const int lines[][4] = { {420, 200, 408, 204} };", 0 },
		{ "const Rect OFF_BTN = { 210, 262, 220, 36 };", 0 },
		{ "// GXColor colors[5] = {{255, 100, 100, 255}};", 0 },
		{ "/* (GXColor){1, 2, 3, 4} */ x = 1;", 0 },
		{ "puts(\"(GXColor){1, 2, 3, 4}\");", 0 },
		{ "void f(GXColor c) { int r[4] = {1, 2, 3, 4}; }", 0 },
		{ "a = (GXColor){ (u8)((a.r * 55 + p.r * 45) / 100), (u8)(a.g), (u8)(a.b), 255 };", 0 },
		{ "const GXColor fill = {mc.r, mc.g, mc.b, 255};", 0 },
		{ "GXColor x = MC_WHITE, y = mc_alpha(MC_BLACK, 9);", 0 },
		{ "GXColor *p = &x; int q[4] = {1, 2, 3, 4};", 0 },
		{ "void setColor(GXColor* color);\nint r[4] = {1, 2, 3, 4};", 0 },
	};
	int bad = 0;
	for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
		int n = scan_text("sample", T[i].code);
		if (n != T[i].hits) {
			printf("FAIL self-check %u: %d hits, want %d: %s\n", (unsigned)i, n, T[i].hits, T[i].code);
			bad++;
		}
	}
	return bad;
}

static char *read_file(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	char *s = malloc((size_t)n + 1);
	if (s && fread(s, 1, (size_t)n, f) != (size_t)n) { free(s); s = NULL; }
	if (s) s[n] = 0;
	fclose(f);
	return s;
}

static int allowed(const char *path)
{
	const char *base = path;
	for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
	for (size_t i = 0; i < sizeof ALLOWED / sizeof ALLOWED[0]; i++)
		if (!strcmp(base, ALLOWED[i])) return 1;
	return 0;
}

int main(int argc, char **argv)
{
	if (argc != 3) { fprintf(stderr, "usage: %s ROOT LIST\n", argv[0]); return 2; }
	int bad = self_check();
	report = 1;
	FILE *list = fopen(argv[2], "r");
	if (!list) { printf("FAIL: no list %s\n", argv[2]); return 1; }
	char path[1024], full[2048];
	int files = 0, hits = 0, palette = 0;
	while (fgets(path, sizeof path, list)) {
		path[strcspn(path, "\r\n")] = 0;
		if (!path[0]) continue;
		if (allowed(path)) { palette++; continue; }
		snprintf(full, sizeof full, "%s/%s", argv[1], path);
		char *s = read_file(full);
		if (!s) { printf("FAIL: cannot read %s\n", path); bad++; continue; }
		strip(s);
		hits += scan(path, s);
		free(s);
		files++;
	}
	fclose(list);
	if (files < 40 || !palette) { printf("FAIL: %d files and %d palette in the list: it was not built\n", files, palette); bad++; }
	printf("menu_colors: %d files, %d GXColor literals outside MenuColors.h, %d self-check failures\n", files, hits, bad);
	return hits || bad;
}
