/**
 * Host test of the shared page tables (src/ui/menu/pages/*.h): the tables the menu runs, compiled
 * here with empty hooks. Checks what used to be index coupling with nothing watching it.
 *     sh tests/menu_engine/run.sh        (builds and runs this too)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/ui/menu/pages/OptionsPages.h"
#include "../src/ui/menu/pages/SettingsPages.h"
#include "../src/ui/menu/pages/ActionPages.h"
#include "../src/ui/menu/pages/FreePages.h"
#include "../src/ui/menu/pages/PlaygroundPages.h"

#include "menu_engine/font_metrics.h"

/* the hooks the action menus name */
void Func_LoadROM() {}
void Func_CurrentROM() {}
void Func_Settings() {}
void Func_Players() {}
void Func_Credits() {}
void Func_ExitToLoader() {}
void Func_PlayGame() {}
void Func_ShowRomInfo() {}
void Func_ResetROM() {}
void Func_SwapCD() {}
void Func_LoadSave() {}
void Func_SaveGame() {}
void Func_LoadState() {}
void Func_SaveState() {}
void Func_StateCycle() {}
void Func_ScreenshotGrid() {}
void Func_AchievementsList() {}
void Func_Cheats() {}
void Func_StatePicture() {}
void stateSlotStep(int) {}

/* the hooks the Settings tables name */
void settingsClick(int) {}
bool litXa(void) { return false; }
bool litCdda(void) { return false; }
bool litSyncOff(void) { return false; }
bool litSyncTempo(void) { return false; }
bool litSyncRate(void) { return false; }
const char *textCard0(void) { return "Off"; }
const char *textCard1(void) { return "Off"; }
void applyOriginalMode(void) {}
void applyTrapFilter(void) {}
void applyBilinear(void) {}
void applyInterpolation(void) {}

/* the hooks the tables name */
void applySpuReverb(void) {}
void Func_AchievementsMode(void) {}
void applyFrameSkip(void) {}
void applyVideoGamma(void) {}
extern "C" void applyCopyFilter(void) {}
void Func_UsbPadTestAdvanced(void) {}
void pluginsEnter(void) {}
void pluginsLeave(void) {}
void isoInfoEnter(void) {}
void isoInfoLeave(void) {}
void infoMem1(char *, int) {}
void infoMem2(char *, int) {}
void infoTexPool(char *, int) {}
void infoLockedCache(char *, int) {}
void infoFontCache(char *, int) {}
void infoJitBuffer(char *, int) {}
void infoFixedBuffers(char *, int) {}
void infoPsxBuffers(char *, int) {}
void infoSpuPlugin(char *, int) {}
void infoAchFile(char *, int) {}
void infoAchOnline(char *, int) {}
#define ROM_STUB(label, fn) void fn(char *, int) {}
ROM_INFO_ROWS(ROM_STUB)

static int failures, checks;
static void check(bool ok, const char *what, const char *page)
{
	checks++;
	if (!ok) { failures++; printf("FAIL %s: %s\n", page, what); }
}

/* ---- The shipped pages through the real engine ----
 * Each page is built by the same function the Wii runs (buildActionPage, buildSettingsPage,
 * buildOptionsPage) and put through layoutPage, linkFocus, checkLayout and checkFooters. The texts
 * the program works out at run time come from the real tables: the settings' labels and choice
 * texts are read from src/wii/GamecubeMain.cpp (OPTIONS and the OPT_* arrays). */

using namespace menu::engine;

static void fail(const char *where, const char *what) { check(false, what, where); }
#include "menu_engine/probe.h"

/* No STL: the same file builds with the MSVC library under clang++ and with devkitPro's g++. */
enum { MAX_OPTS = 400, MAX_ARRAYS = 64, MAX_TEXTS = 16 };
struct HostArray { char name[40]; const char *t[MAX_TEXTS]; int n; };
struct HostOpt { char key[40]; SettingOption so; const char *choices[MAX_TEXTS]; };
static HostArray hostArrays[MAX_ARRAYS];
static int nHostArrays;
static HostOpt hostOpts[MAX_OPTS];
static int nHostOpts;
static char hostPool[96 * 1024];
static size_t hostPoolUsed;
static char hostValue;

static const char *keep(const char *s)
{
	char *p = hostPool + hostPoolUsed;
	hostPoolUsed += strlen(s) + 1;
	if (hostPoolUsed > sizeof hostPool) { printf("host pool full\n"); exit(2); }
	return strcpy(p, s);
}

/* The top-level comma-separated fields of s, in place: trimmed, a quoted one unquoted. */
static int splitFields(char *s, char *out[], int max)
{
	int n = 0, depth = 0;
	bool q = false;
	char *start = s, *w = s;
	for (char *r = s;; r++) {
		const char c = *r;
		if (q) {
			if (c == '\\' && r[1]) { *w++ = *++r; continue; }
			if (c == '"') { q = false; continue; }
			if (!c) break;
			*w++ = c;
			continue;
		}
		if (c == '"') { q = true; continue; }
		if (c == '(' || c == '{') depth++;
		if (c == ')' || c == '}') depth--;
		if ((c == ',' && depth == 0) || !c) {
			*w = 0;
			while (*start == ' ' || *start == '\t') start++;
			for (char *e = w; e > start && (e[-1] == ' ' || e[-1] == '\t'); e--) e[-1] = 0;
			if (n < max) out[n++] = start;
			start = w = r + 1;
			if (!c) break;
			continue;
		}
		*w++ = c;
	}
	return n;
}

static HostArray *findArray(const char *name)
{
	for (int i = 0; i < nHostArrays; i++)
		if (!strcmp(hostArrays[i].name, name)) return &hostArrays[i];
	return NULL;
}

static bool loadSettingsTable(const char *root)
{
	char path[512], line[2048], *fl[16];
	snprintf(path, sizeof path, "%s/src/wii/GamecubeMain.cpp", root);
	FILE *f = fopen(path, "r");
	bool inTable = false;
	if (!f)
		return false;
	while (fgets(line, sizeof line, f)) {
		char *o = strchr(line, '{'), *e = strrchr(line, '}');
		if (!strncmp(line, "static const char* const OPT_", 29) && o && e && nHostArrays < MAX_ARRAYS) {
			HostArray &a = hostArrays[nHostArrays++];
			char *a0 = strstr(line, "OPT_"), *b = strstr(line, "[]");
			*e = 0;
			snprintf(a.name, sizeof a.name, "%.*s", (int)(b - a0), a0);
			a.n = splitFields(o + 1, (char **)a.t, MAX_TEXTS);
			for (int k = 0; k < a.n; k++) a.t[k] = keep(a.t[k]);
		} else if (strstr(line, "OPTIONS[] =")) {
			inTable = true;
		} else if (inTable && !strncmp(line, "};", 2)) {
			break;
		} else if (inTable && o && e && strstr(line, "{ \"") && nHostOpts < MAX_OPTS) {
			*e = 0;
			const int n = splitFields(o + 1, fl, 16);
			if (n < 7 || !strcmp(fl[1], "NULL") || !strcmp(fl[5], "NULL"))
				continue;		/* a section, or a setting with no menu row */
			HostOpt &h = hostOpts[nHostOpts++];
			snprintf(h.key, sizeof h.key, "%s", fl[0]);
			h.so.key = h.key;
			h.so.value = &hostValue;
			h.so.min = 0;
			h.so.label = keep(fl[5]);
			h.so.help = n > 7 && strcmp(fl[7], "NULL") ? keep(fl[7]) : NULL;
			if (strcmp(fl[6], "NULL")) {
				const HostArray *a = findArray(fl[6]);
				if (!a) { printf("no choice array %s\n", fl[6]); exit(2); }
				for (int k = 0; k < a->n; k++) h.choices[k] = a->t[k];
				h.so.choices = h.choices;
				h.so.max = (char)(a->n - 1);
			}
		}
	}
	fclose(f);
	return nHostOpts > 0;
}

static const SettingOption *lookup(const char *key)
{
	for (int i = 0; i < nHostOpts; i++)
		if (!strcmp(hostOpts[i].key, key)) return &hostOpts[i].so;
	return NULL;
}

/* A problem the test knows and the owner has not decided on: it is listed, never silently passed. */
struct KnownProblem { const char *page; int kind; const char *why; };
static const KnownProblem KNOWN[] = {
	/* MENU_PLAN 3.4 sets the state buttons 148 wide: Load State (118 px), Save State and Screenshots (133 px) have
	 * less than the rule's 16 px a side. Button draws them whole (it shrinks a label only past width - 8). */
	{ "Current ISO", PROB_TEXT_WIDE, "3.4's 148 px state buttons" },
	{ NULL, PROB_PAST_EDGE, NULL },	/* the list ends at a NULL page after the last entry */
};

static bool known(const char *page, int kind)
{
	for (unsigned k = 0; k < sizeof KNOWN / sizeof KNOWN[0]; k++)
		if (KNOWN[k].page && !strcmp(KNOWN[k].page, page) && KNOWN[k].kind == kind)
			return true;
	return false;
}

/* Where the focus goes (the engine's job, so every page is held to the same rules):
 *  - the default focus is a focusable control, and not a tab when the page has something to press;
 *  - a link goes to a focusable control on its side of the source, or wraps round to the far side
 *    when nothing lies on its side;
 *  - a link is never missing while a focusable control lies strictly on that side (no dead end), except
 *    off a list item, whose Left/Right belong to the list (on the explorer's list they turn the page);
 *  - every focusable control can be reached from the default by following links, except the explorer's
 *    page arrows, which only the pointer reaches (a row's Left/Right do what they do, issue #17). */
static void checkFocusGraph(const Page &p, const Layout &lay, const char *name)
{
	bool pressable = false, any = false;
	for (int i = 0; i < lay.n; i++) {
		any = any || lay.c[i].focusable;
		if (lay.c[i].focusable && lay.c[i].role != ROLE_TAB)
			pressable = true;
	}
	if (!any)
		check(lay.defaultFocus < 0, "a page with nothing focusable has no default focus", name);   /* B must leave it all the same */
	else if (lay.defaultFocus >= 0) {
		check(lay.c[lay.defaultFocus].focusable, "default focus is focusable", name);
		check(pressable ? lay.c[lay.defaultFocus].role != ROLE_TAB : true, "default focus is a control, not a tab", name);
	} else
		check(false, "the page has a default focus", name);
	for (int i = 0; i < lay.n; i++) {
		const Control &s = lay.c[i];
		if (!s.focusable)
			continue;
		const float sx = s.rect.x + s.rect.w * 0.5f, sy = s.rect.y + s.rect.h * 0.5f;
		for (int d = 0; d < DIR_COUNT; d++) {
			const int t = s.link[d];
			bool anyBeyond = false;
			for (int j = 0; j < lay.n; j++) {
				if (j == i || !lay.c[j].focusable)
					continue;
				const float dx = lay.c[j].rect.x + lay.c[j].rect.w * 0.5f - sx;
				const float dy = lay.c[j].rect.y + lay.c[j].rect.h * 0.5f - sy;
				const float along = d == DIR_UP ? -dy : d == DIR_DOWN ? dy : d == DIR_LEFT ? -dx : dx;
				const float across = (d == DIR_UP || d == DIR_DOWN) ? dx : dy;
				const float ac = across < 0 ? -across : across;
				const bool sameLine = (d == DIR_UP || d == DIR_DOWN) ? true : ac < lay.c[i].rect.h * 0.5f;
				if (along > 1.f && sameLine && along > ac * 0.5f)
					anyBeyond = true;
			}
			char what[160];
			if (t >= 0) {
				const Control &u = lay.c[t];
				check(u.focusable, "a link goes to a focusable control", name);
				const float dx = u.rect.x + u.rect.w * 0.5f - sx, dy = u.rect.y + u.rect.h * 0.5f - sy;
				const float along = d == DIR_UP ? -dy : d == DIR_DOWN ? dy : d == DIR_LEFT ? -dx : dx;
				snprintf(what, sizeof what, "link %d of '%s' goes the wrong way (to '%s')", d, s.text, u.text);
				check(along > -1.f || !anyBeyond, what, name);   /* the other way = a wrap, only from the last control */
			} else if (anyBeyond && s.role != ROLE_LIST_ITEM && !((d == DIR_LEFT || d == DIR_RIGHT) && s.role == ROLE_TAB)) {
				snprintf(what, sizeof what, "dead end: '%s' has no link %d though a control lies that way", s.text, d);
				check(false, what, name);
			}
		}
	}
	/* every focusable control can be reached from the default by following links */
	if (any && lay.defaultFocus >= 0) {
		bool seen[MAX_CONTROLS] = { false };
		int todo[MAX_CONTROLS], nt = 0;
		seen[lay.defaultFocus] = true;
		todo[nt++] = lay.defaultFocus;
		while (nt > 0) {
			const Control &s = lay.c[todo[--nt]];
			for (int d = 0; d < DIR_COUNT; d++)
				if (s.link[d] >= 0 && s.link[d] < lay.n && !seen[s.link[d]]) {
					seen[s.link[d]] = true;
					todo[nt++] = s.link[d];
				}
		}
		for (int i = 0; i < lay.n; i++) {
			char what[160];
			snprintf(what, sizeof what, "'%s' is reachable from the default focus", lay.c[i].text);
			if (lay.c[i].focusable && !(lay.c[i].role == ROLE_LIST_PAGE && p.standard == DENSITY_EXPLORER))
				check(seen[i], what, name);
		}
	}
}

/* ---- Focus sense: does each move go where a person expects? ----
 * checkFocusGraph proves the links are complete; these rules judge where each one lands, on the laid-out
 * rectangles (box centres; two boxes are on one visual line when they overlap vertically by half the
 * smaller height):
 *  a. a move goes its way: Down lands below the source (Up above, Left left, Right right), unless it is a
 *     wrap, and a wrap is only allowed when nothing lies that way (on the line for Left/Right);
 *  b. Left/Right stay on the line while a control lies that way on it, and take the nearest one;
 *  c. Up/Down land on the nearest line that way (a line in between whose control is no further to the side
 *     than the target counts as skipped), and on it on the control nearest under the source (on a
 *     FOCUS_ROWS page the kept column passes too);
 *  d. a wrap goes to the far end of the same line (Left/Right) or column (Up/Down);
 *  e. a tab row: Up from the first row reaches a tab, Down from a tab reaches the first row (and rule c
 *     picks the control there).
 * Each break is printed as "SENSE page | source | dir | target | rule" and counted; the suite does not
 * fail on them when FOCUS_SENSE_STRICT=0; otherwise (the default) the suite fails on any. FOCUS_DUMP=FILE appends every checked page's rectangles and
 * links for scripts/focus_map.py. */
static int senseCount, sensePages;
static const char *const DIR_NAME[DIR_COUNT] = { "Up", "Down", "Left", "Right" };
static FILE *focusDump;

static float cxOf(const Control &c) { return c.rect.x + c.rect.w * 0.5f; }
static float cyOf(const Control &c) { return c.rect.y + c.rect.h * 0.5f; }
static const char *txtOf(const Control &c) { return c.text && *c.text ? c.text : "(no text)"; }
/* two boxes share pixels (touching edges do not) */
static bool meetsRect(const Rect &a, const Rect &b)
{
	return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static bool onLine(const Control &a, const Control &b)
{
	const float top = a.rect.y > b.rect.y ? a.rect.y : b.rect.y;
	const float bot = a.rect.y + a.rect.h < b.rect.y + b.rect.h ? a.rect.y + a.rect.h : b.rect.y + b.rect.h;
	const float h = a.rect.h < b.rect.h ? a.rect.h : b.rect.h;
	return bot - top >= 0.5f * h;
}

/* signed distance of b's centre from a's along d */
static float alongOf(int d, const Control &a, const Control &b)
{
	const float dx = cxOf(b) - cxOf(a), dy = cyOf(b) - cyOf(a);
	return d == DIR_UP ? -dy : d == DIR_DOWN ? dy : d == DIR_LEFT ? -dx : dx;
}

/* the horizontal gap between two boxes (0 when their x ranges overlap) */
static float hGap(const Control &a, const Control &b)
{
	if (b.rect.x >= a.rect.x + a.rect.w) return b.rect.x - (a.rect.x + a.rect.w);
	if (a.rect.x >= b.rect.x + b.rect.w) return a.rect.x - (b.rect.x + b.rect.w);
	return 0.0f;
}

/* b is nearer under (over) s than t is: a box that overlaps s's x range beats one that does not, and
 * of two that do not, the smaller gap wins (by more than a pixel) */
static bool closerUnder(const Control &s, const Control &t, const Control &b)
{
	const float gt = hGap(s, t), gb = hGap(s, b);
	if (gt == 0.0f) return false;
	if (gb == 0.0f) return true;
	return gb < gt - 1.0f;
}

/* index of c among the focusable controls on its line, left to right, and how many there are */
static int lineIndex(const Layout &lay, int c, int *n)
{
	int k = 0, m = 0;
	for (int j = 0; j < lay.n; j++) {
		if (!lay.c[j].focusable || !onLine(lay.c[c], lay.c[j]) || (lay.c[j].role == ROLE_TAB) != (lay.c[c].role == ROLE_TAB))
			continue;
		m++;
		if (cxOf(lay.c[j]) < cxOf(lay.c[c]) - 0.5f) k++;
	}
	*n = m;
	return k;
}

static bool byHand(const Page &p, const Layout &lay, int s, int d)
{
	for (int o = 0; o < p.nOverrides; o++)
		if (p.overrides[o].row == lay.c[s].row && p.overrides[o].slot == lay.c[s].slot && p.overrides[o].dir == d && lay.c[s].row >= 0)
			return true;
	for (int o = 0; o < p.nFreeLinks; o++)
		if (p.freeLinks[o].dir == d && p.freeLinks[o].from >= 0 && p.freeLinks[o].from < p.nFreeButtons && lay.freeCtl[p.freeLinks[o].from] == s)
			return true;
	return false;
}

static void sense(const Page &p, const Layout &lay, const char *page, int s, int d, int t, const char *rule)
{
	senseCount++;
	printf("SENSE %s | '%s' | %s | '%s' | %s%s\n", page, txtOf(lay.c[s]), DIR_NAME[d], t >= 0 ? txtOf(lay.c[t]) : "-",
	       rule, byHand(p, lay, s, d) ? " (link set by hand)" : "");
	if (focusDump)
		fprintf(focusDump, "V\t%d\t%d\t%s\n", s, d, rule);
}

/* Is t the control a person expects on its line, coming from s? Nearest under the source, or on a
 * FOCUS_ROWS page the kept column. */
static bool goodLanding(const Page &p, const Layout &lay, int s, int t, int d, bool wrap)
{
	const Control &S = lay.c[s], &T = lay.c[t];
	for (int j = 0; j < lay.n; j++) {
		const Control &B = lay.c[j];
		if (j == s || j == t || !B.focusable || !onLine(B, T) || (B.role == ROLE_TAB) != (T.role == ROLE_TAB))
			continue;
		if (!wrap && alongOf(d, S, B) <= 1.0f)
			continue;
		if (closerUnder(S, T, B)) {
			int ns, nt;
			const int is = lineIndex(lay, s, &ns), it = lineIndex(lay, t, &nt);
			return p.focus == FOCUS_ROWS && S.role != ROLE_TAB && T.role != ROLE_TAB && it == (is < nt ? is : nt - 1);
		}
	}
	return true;
}

static void checkFocusSense(const Page &p, const Layout &lay, const char *name)
{
	char rule[200];
	int firstLine = -1;		/* the topmost focusable control that is not a tab, on a page with tabs */
	bool tabbed = false;

	sensePages++;
	if (focusDump) {
		fprintf(focusDump, "PAGE\t%s\t%s\t%d\n", name, p.focus == FOCUS_GEOMETRY ? "geometry" : "rows", (int)p.standard);
		for (int i = 0; i < lay.n; i++) {
			const Control &c = lay.c[i];
			fprintf(focusDump, "C\t%d\t%d\t%d\t%d\t%.1f\t%.1f\t%.1f\t%.1f\t%d\t%d\t%d\t%d\t%s\n", i, (int)c.role,
			        (int)c.focusable, (int)c.selected, c.rect.x, c.rect.y, c.rect.w, c.rect.h,
			        c.link[DIR_UP], c.link[DIR_DOWN], c.link[DIR_LEFT], c.link[DIR_RIGHT], c.text ? c.text : "");
		}
		fprintf(focusDump, "D\t%d\n", lay.defaultFocus);
	}
	for (int i = 0; i < lay.n; i++) {
		if (!lay.c[i].focusable) continue;
		if (lay.c[i].role == ROLE_TAB) tabbed = true;
		else if (firstLine < 0 || cyOf(lay.c[i]) < cyOf(lay.c[firstLine])) firstLine = i;
	}
	if (!tabbed) firstLine = -1;

	for (int s = 0; s < lay.n; s++) {
		const Control &S = lay.c[s];
		if (!S.focusable) continue;
		for (int d = 0; d < DIR_COUNT; d++) {
			const int t = S.link[d];
			const bool horiz = d == DIR_LEFT || d == DIR_RIGHT;
			/* a list item's Left/Right are its page buttons; on the explorer they turn the page and are no link */
			if (horiz && S.role == ROLE_LIST_ITEM && p.standard != DENSITY_EXPLORER) continue;
			const bool fromFirst = firstLine >= 0 && S.role != ROLE_TAB && onLine(S, lay.c[firstLine]);
			if (d == DIR_UP && fromFirst && (t < 0 || lay.c[t].role != ROLE_TAB)) {
				sense(p, lay, name, s, d, t, "e: Up from the first row does not reach the tab row");
				continue;
			}
			if (d == DIR_DOWN && S.role == ROLE_TAB && firstLine >= 0 && (t < 0 || !onLine(lay.c[t], lay.c[firstLine]) || lay.c[t].role == ROLE_TAB)) {
				sense(p, lay, name, s, d, t, "e: Down from a tab does not reach the first row");
				continue;
			}
			if (t < 0) continue;		/* a missing link is checkFocusGraph's */
			const Control &T = lay.c[t];
			const float al = alongOf(d, S, T);
			int ahead = -1;		/* horizontal: the nearest control on the line that way; vertical: any control that way, off the line */
			int far = -1;		/* the farthest control the other way (a wrap's end): on the line, or in the column */
			int farAll = -1;	/* Up/Down: the farthest the other way of any column */
			for (int j = 0; j < lay.n; j++) {
				const Control &B = lay.c[j];
				if (j == s || !B.focusable) continue;
				const float ab = alongOf(d, S, B);
				/* one column: either box's centre lies in the other's x range */
				const bool column = (cxOf(B) >= S.rect.x && cxOf(B) <= S.rect.x + S.rect.w) ||
				                    (cxOf(S) >= B.rect.x && cxOf(S) <= B.rect.x + B.rect.w);
				if (horiz ? (onLine(S, B) && ab > 1.0f) : (ab > 1.0f && !onLine(S, B)))
					if (ahead < 0 || ab < alongOf(d, S, lay.c[ahead])) ahead = j;
				if ((horiz ? onLine(S, B) : column) && ab < -1.0f && (far < 0 || ab < alongOf(d, S, lay.c[far])))
					far = j;
				if (!horiz && ab < -1.0f && (farAll < 0 || ab < alongOf(d, S, lay.c[farAll])))
					farAll = j;
			}
			if (far < 0) far = farAll;
			if (ahead >= 0) {
				if (al <= 1.0f) {
					snprintf(rule, sizeof rule, "a: goes the wrong way though '%s' lies %s", txtOf(lay.c[ahead]), DIR_NAME[d]);
					sense(p, lay, name, s, d, t, rule);
				} else if (horiz && p.focus == FOCUS_GEOMETRY) {
					/* rule D (MENU_PLAN 5): the nearest box that way, which may be on another line; no line rule applies */
				} else if (horiz && !onLine(S, T)) {
					snprintf(rule, sizeof rule, "b: leaves the line though '%s' is on it", txtOf(lay.c[ahead]));
					sense(p, lay, name, s, d, t, rule);
				} else if (horiz && alongOf(d, S, lay.c[ahead]) < al - 1.0f) {
					snprintf(rule, sizeof rule, "b: skips '%s' on the line", txtOf(lay.c[ahead]));
					sense(p, lay, name, s, d, t, rule);
				} else if (!horiz) {
					int skip = -1;
					for (int j = 0; j < lay.n && skip < 0; j++) {
						const Control &B = lay.c[j];
						const float ab = alongOf(d, S, B);
						if (j != s && j != t && B.focusable && ab > 1.0f && ab < al - 1.0f && !onLine(B, S) && !onLine(B, T) &&
						    (B.role == ROLE_TAB) == (T.role == ROLE_TAB) && hGap(S, B) <= hGap(S, T) &&
						    fabsf(cxOf(B) - cxOf(S)) <= fabsf(cxOf(T) - cxOf(S)))
							skip = j;
					}
					if (skip >= 0) {
						snprintf(rule, sizeof rule, "c: skips the line of '%s'", txtOf(lay.c[skip]));
						sense(p, lay, name, s, d, t, rule);
					} else if (!(T.role == ROLE_TAB && T.selected) && !goodLanding(p, lay, s, t, d, false)) {	/* into the tab row: the lit tab */
						int n;
						const bool leftmost = lineIndex(lay, t, &n) == 0 && n > 1;
						snprintf(rule, sizeof rule, "%s: not the control %s the source on that line%s", S.role == ROLE_TAB ? "e" : "c",
						         d == DIR_DOWN ? "under" : "over", leftmost ? " (the line's leftmost)" : "");
						sense(p, lay, name, s, d, t, rule);
					}
				}
				continue;
			}
			/* nothing that way: a sideways link, or a wrap */
			if (al > 1.0f) continue;	/* Left/Right to another line that way: no line rule applies */
			if (al > -1.0f) {
				sense(p, lay, name, s, d, t, "a: does not move that way (a sideways link)");
				continue;
			}
			if (!horiz && T.role == ROLE_TAB && p.focus == FOCUS_ROWS)
				continue;		/* the tab row is the top of the loop (MENU_PLAN 5) */
			if (horiz && far < 0 && T.rect.y < S.rect.y + S.rect.h && S.rect.y < T.rect.y + T.rect.h)
				continue;		/* alone on its line: a wrap to a box beside it, half a row off (Current ISO's Slot) */
			/* Up/Down: the far end of the source's column, or the page's far line (the loop's other end) */
			if (far < 0 || (horiz ? !onLine(S, T) : !onLine(T, lay.c[far]) && !onLine(T, lay.c[farAll]))) {
				snprintf(rule, sizeof rule, "d: the wrap does not go to the far end of the %s%s%s%s", horiz ? "line" : "column",
				         far >= 0 ? " ('" : "", far >= 0 ? txtOf(lay.c[far]) : "", far >= 0 ? "')" : ", nothing else is on the line");
				sense(p, lay, name, s, d, t, rule);
			} else if (horiz ? onLine(S, T) && alongOf(d, S, T) > alongOf(d, S, lay.c[far]) + 1.0f
			                 : !goodLanding(p, lay, s, t, d, true)) {
				int n;
				const bool leftmost = !horiz && lineIndex(lay, t, &n) == 0 && n > 1;
				snprintf(rule, sizeof rule, "d: the wrap lands on '%s', not the %s%s", txtOf(T),
				         horiz ? "far end of the line" : "control in the source's column", leftmost ? " (the line's leftmost)" : "");
				sense(p, lay, name, s, d, t, rule);
			}
		}
	}
}

/* Every row of a settings page that takes focus has a help line (the footer): a readout never takes focus. */
static void checkNotes(const SetPage &o, const char *name)
{
	for (int i = 0; i < o.page.nRows; i++) {
		if (o.rows[i].kind == ROW_READOUT || o.footer[i].line[0])
			continue;
		char what[160];
		snprintf(what, sizeof what, "row %d (%s) has no help line", i, o.rows[i].label ? o.rows[i].label : "no label");
		check(false, what, name);
	}
	checks++;
}

/* layoutPage + linkFocus + checkLayout + checkFooters on one built page. */
static void checkPage(const Page &p, const char *name)
{
	static Layout lay;
	static Problem probs[MAX_PROBLEMS];
	check(layoutPage(p, kFont, lay) >= 0, "layoutPage accepts the page", name);
	if (layoutPage(p, kFont, lay) < 0)
		return;
	linkFocus(p, lay);
	const int n = checkLayout(p, kFont, lay, probs, MAX_PROBLEMS);
	for (int k = 0; k < n && k < MAX_PROBLEMS; k++) {
		const Problem &q = probs[k];
		char what[160];
		snprintf(what, sizeof what, "layout: %s '%s'%s%s", problemName(q.kind), lay.c[q.a].text,
		         q.b >= 0 ? " and " : "", q.b >= 0 ? lay.c[q.b].text : "");
		if (known(name, q.kind)) { checks++; printf("known %s: %s\n", name, what); }
		else check(false, what, name);
	}
	for (int i = 0; i < p.nRows; i++) {
		Control fc[STD_HELP_LINES];
		if (layoutFooter(p, kFont, i, fc) < 0) {
			char what[200];
			snprintf(what, sizeof what, "help too wide for row %d: %s", i, p.footer[i].line[0]);
			check(false, what, name);
		}
	}
	check(checkFooters(p, kFont) == 0, "every help line fits (checkFooters)", name);
	check(checkSymmetry(name, p, lay) == 0, "focus links are two-way", name);
	check(n < MAX_PROBLEMS, "checkLayout did not run out of room", name);
	checkFocusGraph(p, lay, name);
	checkFocusSense(p, lay, name);
	if (p.tabs && p.standard) {
		int tws[8];
		const int total = stdTabWidths(kFont, p.tabs, p.nTabs, tws);
		check(((int)MENU_W - total) / 2 >= (int)MENU_EDGE, "the tab strip stays inside the screen margin", name);
	}
}

/* Every value of every Choice and Cycle row, laid out with the real font: a name that does not fit shows up here.
 * (A built page shows one value per cycle; this is the rest.) */
static void checkValues(SetPage &ob, const char *name)
{
	static Layout lay;
	static Problem probs[MAX_PROBLEMS];
	for (int r = 0; r < ob.page.nRows; r++) {
		Row &row = ob.rows[r];
		if (row.kind != ROW_CHOICE && row.kind != ROW_CYCLE)
			continue;
		const int saved = row.value;
		for (int v = row.lo; v < row.lo + row.count; v++) {
			row.value = v;
			check(layoutPage(ob.page, kFont, lay) >= 0, "layoutPage accepts every value", name);
			linkFocus(ob.page, lay);
			check(checkLayout(ob.page, kFont, lay, probs, MAX_PROBLEMS) == 0, "every value of every row lays out clean", name);
		}
		row.value = saved;
	}
}

/* A readout's text is whatever the emulator reports (OptionsFrame.cpp's info functions, not host code):
 * the longest each can be. A readout with no entry here is the length of a MEM1 line. */
static const struct { const char *label, *text; } WORST[] = {
	{ "Texture pool",   "999 textures, 9999 + 9999 KB" },
	{ "Locked cache",   "16 / 16 KB (spu-gauss, tex-tile)" },		/* lc_usage(): the region names */
	{ "Font glyph cache", "1024 / 1024 KB" },
	{ "Recompiler buffer", "1536 of 1536 KB used" },
	{ "PS1 RAM + VRAM", "2048 + 2048 KB" },
	{ "SPU + BIOS buffers", "64 + 512 KB" },
};
static const OptPage *readoutPage;
static const char *readoutHost(int row)
{
	for (unsigned k = 0; k < sizeof WORST / sizeof WORST[0]; k++)
		if (readoutPage->rows[row].label && !strcmp(readoutPage->rows[row].label, WORST[k].label))
			return WORST[k].text;
	return "24576 used, 24576 free KB";
}

/* The text a Settings button shows: the longest the setting can show, for a cycle. */
static const char *segTextHost(const SetSeg &g, int)
{
	if (g.textFn) return g.textFn();
	if (g.text) return g.text;
	const SettingOption *s = g.key ? lookup(g.key) : NULL;
	if (!s) return g.name;
	if (g.value == SEGV_FLAG) return s->label;
	if (g.value != SEGV_NEXT) return s->choices[g.value];
	const char *best = s->choices[0];
	for (int v = 1; v <= s->max; v++)
		if (strlen(s->choices[v]) > strlen(best)) best = s->choices[v];
	return best;
}
static bool segLitHost(const SetSeg &, int) { return false; }
static const SettingOption *segSettingHost(const SetSeg &g)
{
	return g.key ? lookup(g.key) : NULL;
}

/* A list view's items: the explorer's folders and games (tag, note), the Account list's names. */
struct HostItem { const char *text; bool folder; const char *tag, *note; };
static const HostItem EXPLORER_ITEMS[] = {
	{ "..", true, NULL, NULL }, { "Favorites", true, NULL, NULL }, { "Japan", true, NULL, NULL },
	{ "Ape Escape", false, "CHD", NULL }, { "Crash Bandicoot 3", false, "BIN", NULL },
	{ "Final Fantasy VII", false, "CHD", "3 discs" }, { "Final Fantasy VIII", false, "PBP", "4 discs" },
	{ "Gex", false, "CUE", NULL }, { "Gran Turismo 2", false, "CHD", "2 discs" }, { "MediEvil", false, "ISO", NULL },
	{ "Metal Gear Solid", false, "CHD", "2 discs" }, { "Spyro the Dragon", false, "ECM", NULL },
	{ "Spyro 2", false, "ISO", NULL }, { "Tekken 3", false, "BIN", NULL }, { "Tomb Raider", false, "CUE", NULL },
	{ "Vagrant Story", false, "CHD", NULL }, { "Wipeout 2097", false, "PBP", "12 Mar" }, { "Xenogears", false, "CHD", "2 discs" },
	{ "Yu-Gi-Oh! Forbidden Memories", false, "BIN", NULL }, { "Zero Divide", false, "ISO", NULL },
};
static const HostItem ACCOUNT_ITEMS[] = {
	{ "None: earn Local", false, NULL, NULL }, { "alpha", false, NULL, NULL }, { "bravo", false, NULL, NULL },
	{ "charlie", false, NULL, NULL }, { "delta", false, NULL, NULL }, { "echo", false, NULL, NULL },
	{ "foxtrot", false, NULL, NULL }, { "golf", false, NULL, NULL }, { "hotel", false, NULL, NULL },
	{ "india", false, NULL, NULL }, { "juliett", false, NULL, NULL }, { "kilo", false, NULL, NULL },
	{ "lima", false, NULL, NULL }, { "mike", false, NULL, NULL }, { "november", false, NULL, NULL },
	{ "oscar", false, NULL, NULL }, { "papa", false, NULL, NULL }, { "This Wii's account", false, NULL, NULL },
};

static void hostListItem(void *ctx, int index, ListItem &out)
{
	const HostItem &e = ((const HostItem *)ctx)[index];
	out.text = e.text;
	out.folder = e.folder;
	out.tag = e.tag;
	out.note = e.note;
}

static void checkListViews(void)
{
	static const Tab TABS[] = { { "SD", 0.0f }, { "USB", 0.0f }, { "DVD", 0.0f }, { "Network", 0.0f }, { "Recent", 0.0f } };
	static const struct { const char *name, *title; const HostItem *items; int count; bool tabs; } VIEWS[] = {
		{ "Explorer", NULL, EXPLORER_ITEMS, (int)(sizeof EXPLORER_ITEMS / sizeof EXPLORER_ITEMS[0]), true },
		{ "Account", "Account for Mii 1", ACCOUNT_ITEMS, (int)(sizeof ACCOUNT_ITEMS / sizeof ACCOUNT_ITEMS[0]), false },
	};
	for (unsigned v = 0; v < sizeof VIEWS / sizeof VIEWS[0]; v++) {
		const int pages = (VIEWS[v].count + STD_LIST_ROWS - 1) / STD_LIST_ROWS;
		check(pages >= 3, "the list has a first, a middle and a last page", VIEWS[v].name);
		for (int pg = 0; pg < pages; pg++) {
			static Page page;
			static Row row;
			static ListSpec spec;
			static ListState st;
			static Layout lay;
			char nm[64];
			st.count = VIEWS[v].count; st.slots = STD_LIST_ROWS; st.top = pg * STD_LIST_ROWS; st.focus = -1;
			listViewPage(page, row, spec, &st, VIEWS[v].title, hostListItem, (void *)VIEWS[v].items);
			if (VIEWS[v].tabs) {
				page.tabs = TABS;
				page.nTabs = (int)(sizeof TABS / sizeof TABS[0]);
				page.curTab = pg % page.nTabs;
			}
			snprintf(nm, sizeof nm, "%s, page %d of %d", VIEWS[v].name, pg + 1, pages);
			checkPage(page, nm);
			if (layoutPage(page, kFont, lay) < 0)
				continue;
			linkFocus(page, lay);
			int rows = 0;
			for (int k = 0; k < STD_LIST_ROWS; k++) {
				const int c = lay.listItem[k];
				if (c < 0 || !lay.c[c].focusable)
					continue;
				rows++;
				check(lay.c[c].link[DIR_LEFT] == -1 && lay.c[c].link[DIR_RIGHT] == -1,
				      "Left and Right on a row link nowhere (they turn the page, #17)", nm);
			}
			check(rows == (st.count - st.top < STD_LIST_ROWS ? st.count - st.top : STD_LIST_ROWS), "every item of the page is a row", nm);
			const int prev = lay.slot[lay.list][0], next = lay.slot[lay.list][1];
			check(prev >= 0 && next >= 0 && lay.c[prev].focusable == (pg > 0) && lay.c[next].focusable == (pg + 1 < pages),
			      "^ is live past the first page, v before the last", nm);
			check(prev >= 0 && lay.c[prev].link[DIR_DOWN] == lay.listItem[0] && next >= 0 && lay.c[next].link[DIR_LEFT] >= 0 &&
			      lay.c[lay.c[next].link[DIR_LEFT]].role == ROLE_LIST_ITEM, "the arrows keep their links into the list", nm);
		}
	}
}

static void checkShippedPages(const char *root)
{
	static ActionPage ap;
	static SetPage sp;
	static SetPage ob;
	const ActionMenuDef *defs[] = { &MAIN_MENU, &CUR_MENU };
	const int before = checks;

	if (!loadSettingsTable(root)) {
		check(false, "GamecubeMain.cpp: the settings table is readable", "shipped pages");
		return;
	}
	for (int m = 0; m < 2; m++) {
		const char *texts[ACTION_MAX];
		for (int k = 0; k < defs[m]->nActs; k++)
			texts[k] = defs[m]->acts[k].text;
		check(buildActionPage(*defs[m], texts, ap), "the action table fits the engine", defs[m]->name);
		checkPage(ap.page, defs[m]->name);
		if (m == 1) {	/* design E (MENU_PLAN 3.4): the picture button and the geometry links around it */
			static Layout lay;
			layoutPage(ap.page, kFont, lay);
			linkFocus(ap.page, lay);
			const int restart = lay.slot[0][0], pic = lay.slot[CUR_ACTS[CUR_PIC_BUTTON].row][CUR_ACTS[CUR_PIC_BUTTON].slot],load = lay.slot[4][1];
			bool clear = true;
			for (int i = 0; i < lay.n; i++)
				if (i != pic && lay.c[i].kind == CTRL_BUTTON && meetsRect(lay.c[i].rect, lay.c[pic].rect)) clear = false;
			check(clear, "no other button enters the picture button", "Current ISO");
			check(lay.c[restart].link[DIR_RIGHT] == pic && lay.c[pic].link[DIR_DOWN] == load,
			      "Right from Restart Game is the picture, Down from the picture is Load State", "Current ISO");
			check(lay.c[pic].link[DIR_UP] == lay.slot[5][1], "Up from the picture is All Slots (Q103)", "Current ISO");
		}
	}
	/* Settings: every tab. Its seg texts name settings that must exist. */
	for (int t = 0; t < SET_TAB_COUNT; t++) {
		const SetBind bind = { segTextHost, segLitHost, segSettingHost, NULL, true, false };
		bool keys = true;
		for (int r = 0; r < SET_TABS_DEF[t].nRows; r++)
			for (int c = 0; c < setRowSegs(SET_TABS_DEF[t].rows[r]); c++) {
				const SetSeg &g = SET_TABS_DEF[t].rows[r].seg[c];
				const bool needs = g.key && !g.text && !g.textFn && g.value != SEGV_FLAG;
				if (g.key && !lookup(g.key)) keys = false;
				else if (needs && g.value >= 0 && g.value > lookup(g.key)->max) keys = false;
			}
		check(keys, "every setting key of the tab is in the table with that value", SET_TAB_NAMES[t]);
		if (!keys) continue;
		buildSettingsPage(t, bind, sp);
		checkPage(sp.page, SET_TAB_NAMES[t]);
		checkNotes(sp, SET_TAB_NAMES[t]);
		if (!strcmp(SET_TAB_NAMES[t], "System")) {	/* the remembered column (rule C): DVD down, down, up, up comes back to DVD */
			static Layout lay;
			int dvd = -1, exec = -1, game = -1;
			layoutPage(sp.page, kFont, lay);
			linkFocus(sp.page, lay);
			for (int i = 0; i < lay.n; i++) {
				const char *tx = lay.c[i].text ? lay.c[i].text : "";
				if (lay.c[i].focusable && !strcmp(tx, "DVD")) dvd = i;
				if (lay.c[i].focusable && !strcmp(tx, "Execute BIOS")) exec = i;
				if (lay.c[i].focusable && !strcmp(tx, "This Game") && game < 0) game = i;
			}
			check(lay.columnNav && dvd >= 0 && exec >= 0 && game >= 0, "the System page has the column memory and its buttons", "System");
			if (lay.columnNav && dvd >= 0 && exec >= 0 && game >= 0) {
				const int a = columnStep(lay, dvd, DIR_DOWN);
				const int b = columnStep(lay, a, DIR_DOWN);
				const int c = columnStep(lay, b, DIR_UP);
				const int d = columnStep(lay, c, DIR_UP);
				check(a == exec && b == game && c == exec && d == dvd, "Down, Down, Up, Up from DVD returns to DVD (the column is remembered)", "System");
				const int e = columnStep(lay, dvd, DIR_LEFT);
				const int f = columnStep(lay, e, DIR_DOWN);
				check(e >= 0 && f >= 0 && lay.c[f].rect.x < lay.c[exec].rect.x + lay.c[exec].rect.w &&
				      lay.c[f].rect.x + lay.c[f].rect.w > lay.c[e].rect.x, "Left sets a new column", "System");
			}
		}
		if (!strcmp(SET_TAB_NAMES[t], "Saves")) {	/* Down from Save Memcards To keeps the column (MENU_PLAN 5): the Memcard Type button most under it */
			static Layout lay;
			layoutPage(sp.page, kFont, lay);
			linkFocus(sp.page, lay);
			for (int k = 0; k < sp.page.rows[1].count; k++) {
				const Rect &s = lay.c[lay.slot[1][k]].rect;
				const int to = lay.c[lay.slot[1][k]].link[DIR_DOWN];
				float best = -1e9f, got = -1e9f;
				for (int j = 0; j < MAX_SLOTS; j++) {
					const int b = lay.slot[2][j];
					if (b < 0 || !lay.c[b].focusable) continue;
					const Rect &r = lay.c[b].rect;
					const float ov = (s.x + s.w < r.x + r.w ? s.x + s.w : r.x + r.w) - (s.x > r.x ? s.x : r.x);
					if (ov > best) best = ov;
					if (b == to) got = ov;
				}
				check(to >= 0 && lay.c[to].row == 2 && got == best,
				      "Down from Save Memcards To lands on the Memcard Type button most under it", "Saves");
			}
			check(lay.c[lay.slot[1][0]].link[DIR_DOWN] == lay.slot[2][0], "Off is over the leftmost Memcard Type button", "Saves");
		}
	}
	/* Options: every page; a tabbed one once per tab, so every tab is lit once. */
	for (int i = 0; i < OPT_PAGE_COUNT; i++) {
		const OptPage &p = PAGES[i];
		const SetBind bind = { segTextHost, segLitHost, segSettingHost, readoutHost, true, true };
		bool keys = true;
		int tab = -1;
		for (int r = 0; r < p.nrows; r++)
			if (p.rows[r].kind != ROW_READOUT && p.rows[r].seg[0].key)
					keys = keys && lookup(p.rows[r].seg[0].key);
		check(keys, "every setting key of the page is in the table", p.title);
		if (!keys) continue;
		int nt = 0;
		const int *grp = tabGroupOf(i, &nt);
		for (int t = 0; t < nt; t++)
			if (grp[t] == i) tab = t;
		char name[48];
		snprintf(name, sizeof name, "%s%s%s", p.title, p.tab ? " / " : "", p.tab ? p.tab : "");
		readoutPage = &p;
		buildOptionsPage(i, tab, bind, ob);
		checkPage(ob.page, name);
		checkNotes(ob, name);
		checkValues(ob, name);
	}
	/* ISO Info with the disc band (STD_DISC_*): the rows after the band, clear of the disc, the name text, the title and the logo */
	{
		static SetPage ib;
		const SetBind bind = { segTextHost, segLitHost, segSettingHost, readoutHost, true, true };
		readoutPage = &PAGES[OPT_PAGE_ISOINFO];
		buildOptionsPage(OPT_PAGE_ISOINFO, -1, bind, ib, ISOINFO_BAND_ROWS, (float)STD_DISC_ROWS_Y0);
		checkPage(ib.page, "ISO Info (disc band)");
		static Layout lay;
		layoutPage(ib.page, kFont, lay);
		check(ib.page.nRows == PAGES[OPT_PAGE_ISOINFO].nrows - ISOINFO_BAND_ROWS, "the band takes the first rows", "ISO Info (disc band)");
		for (int k = 0; k < lay.n; k++) {
			const Control &c = lay.c[k];
			if (c.row < 0) continue;
			check(c.rect.y >= STD_DISC_Y + STD_DISC_D, "a row starts below the disc", "ISO Info (disc band)");
			check(c.rect.y + c.rect.h <= STD_BODY_Y1, "a row ends inside the body", "ISO Info (disc band)");
		}
		check(STD_DISC_Y >= STD_HEADER_Y1, "the disc starts below the title", "ISO Info (disc band)");
		check(STD_DISC_X + STD_DISC_D < STD_DISC_TEXT_X, "the band's text starts right of the disc", "ISO Info (disc band)");
		check(STD_DISC_LINE2_Y + 16 <= STD_DISC_ROWS_Y0 && STD_DISC_Y + STD_DISC_D <= STD_DISC_ROWS_Y0, "the band ends above the rows", "ISO Info (disc band)");
		check(STD_DISC_Y + STD_DISC_D <= STD_LOGO_Y && STD_CTRL_X1 <= STD_LOGO_X + STD_LOGO_W, "the band is clear of the logo box", "ISO Info (disc band)");
	}
	/* The two pages that are a controller picture (Editor::relayout's page, rectangles from pages/FreePages.h):
	 * all buttons shown and active, the engine's geometry rule over them, the same focus-graph checks. */
	{
		static FreeButton fb[CB_BUTTONS];
		static char title[] = "PSX Port 1, player 1: GameCube pad 1";
		for (int pg = 0; pg < 2; pg++) {
			Page p;
			memset(&p, 0, sizeof p);
			memset(fb, 0, sizeof fb);
			int n = 0;
			if (pg == 0) {
				for (int i = 0; i < CB_BUTTONS; i++, n++) {
					const FreeRect &r = CB_RECT[i];
					fb[n].text = r.name; fb[n].x = r.x; fb[n].y = r.y; fb[n].w = r.w; fb[n].h = r.h;
				}
				p.wrap = true;			/* the old table wrapped at the screen edges */
			} else {
				for (int i = 0; i < COOP_PRESET_COUNT + COOP_INDICATORS; i++, n++) {
					const FreeRect r = i < COOP_PRESET_COUNT ? coopPresetRect(i) : COOP_RECT[i - COOP_PRESET_COUNT];
					fb[n].text = r.name; fb[n].x = r.x; fb[n].y = r.y; fb[n].w = r.w; fb[n].h = r.h;
				}
				p.title = title;
				p.titleY = 112.0f;
			}
			p.logo = LOGO_SPOT_NONE;
			p.focus = FOCUS_GEOMETRY;
			p.freeButtons = fb; p.nFreeButtons = n;
			/* Focus only: the labels here are short names, the frames fit the real ones to the buttons (checkLayout's
			 * label-width test is for the standard pages). */
			static Layout lay;
			const char *name = pg == 0 ? "Configure Buttons" : "Customize Co-Op";
			check(layoutPage(p, kFont, lay) >= 0, "layoutPage accepts the page", name);
			linkFocus(p, lay);
			check(checkSymmetry(name, p, lay) == 0, "focus links are two-way", name);
			checkFocusGraph(p, lay, name);
			checkFocusSense(p, lay, name);
			if (pg == 0) {	/* a wide button right beside another on its line is the near one (the gap, not the centres) */
				int slot = -1, load = -1, save = -1, builtin = -1;
				for (int i = 0; i < lay.n; i++) {
					const char *t = lay.c[i].text ? lay.c[i].text : "";
					if (!strcmp(t, "Slot")) slot = i;
					if (!strcmp(t, "Load")) load = i;
					if (!strcmp(t, "Save")) save = i;
					if (!strcmp(t, "Built-in")) builtin = i;
				}
				check(slot >= 0 && load >= 0 && lay.c[slot].link[DIR_RIGHT] == load && lay.c[load].link[DIR_LEFT] == slot,
				      "Slot Right is Load, Load Left is Slot", name);
				check(save >= 0 && builtin >= 0 && lay.c[builtin].link[DIR_LEFT] == save, "Built-in Left is Save", name);
			}
		}
	}
	/* The Playground (pages/PlaygroundPages.h, debug builds only): its PageView sub-pages through the engine, the index
	 * reaching every sub-page, Turn, the two Editor pages (focus graph, nothing overlaps, inside the screen) and the list
	 * on each of its pages. */
	{
		const char *name = "Playground";
		static PgBuilt pb;
		int views = 0;
		for (int sub = 0; sub < PG_COUNT; sub++) {
			if (PG_VIEW[sub] != PGV_PAGE)
				continue;
			views++;
			check(buildPlaygroundPage(sub, PG_STATE0, pb), "a PageView sub-page builds", PG_TITLES[sub]);
			checkPage(pb.page, PG_TITLES[sub]);
		}
		check(views == 4, "four sub-pages are PageView pages", name);
		check(!buildPlaygroundPage(PG_STYLES, PG_STATE0, pb), "an Editor sub-page is not built as a PageView page", name);
		unsigned seen = 0;
		for (int r = 0; r < PG_INDEX_ROWS; r++)
			for (int c = 0; c < 2; c++)
				if (PG_INDEX_GO[r][c] >= 0) {
					check(PG_INDEX_TEXT[r][c] != NULL, "an index button has a text", name);
					seen |= 1u << PG_INDEX_GO[r][c];
				}
		check(seen == (1u << PG_COUNT) - 2u, "the index opens every sub-page", name);
		check(pgTurn(PG_FONTS, 1) == PG_STYLES && pgTurn(PG_STYLES, -1) == PG_FONTS && pgTurn(PG_INDEX, 1) == PG_STYLES &&
		      pgTurn(PG_ROWS, 1) == PG_COMPACT, "Turn steps the sub-pages and wraps, past the index", name);
		/* the Rows page's states: every value of each row lays out */
		for (int v = 0; v < 4; v++) {
			PgState s = PG_STATE0;
			s.toggle = v & 1; s.choice = v % 3; s.cycle = v; s.range = v * 33; s.flags = (unsigned)v * 3u;
			s.cards[0] = v % 3; s.cards[1] = (v + 1) % 3; s.yesNo = v & 1; s.device = v == 2 ? 3 : v;
			buildPlaygroundPage(PG_ROWS, s, pb);
			checkPage(pb.page, "Rows: Regular (other values)");
			buildPlaygroundPage(PG_COMPACT, s, pb);
			checkPage(pb.page, "Rows: Compact (other values)");
		}
		for (int pg = 0; pg < 2; pg++) {
			static FreeButton fb[PG_STYLE_ROWS * PG_STYLE_COLS + PG_OPT_COUNT];
			static Layout lay;
			Page p;
			memset(&p, 0, sizeof p);
			memset(fb, 0, sizeof fb);
			int n = 0;
			const char *nm = PG_TITLES[pg == 0 ? PG_STYLES : PG_OPTIONS];
			if (pg == 0) {
				for (int r = 0; r < PG_STYLE_ROWS; r++)
					for (int c = 0; c < PG_STYLE_COLS; c++) {
						if (c == PGS_FOCUSED || c == PGS_LIT_FOCUSED)
							continue;	/* the pinned samples are not the Editor's */
						const FreeRect fr = pgStyleRect(r, c);
						fb[n].text = fr.name; fb[n].x = fr.x; fb[n].y = fr.y; fb[n].w = fr.w; fb[n].h = fr.h;
						fb[n].inactive = c == PGS_INACTIVE;
						n++;
					}
			} else {
				for (int i = 0; i < PG_OPT_COUNT; i++, n++) {
					const FreeRect &fr = PG_OPTS[i].r;
					fb[n].text = fr.name; fb[n].x = fr.x; fb[n].y = fr.y; fb[n].h = fr.h;
					fb[n].w = fr.w > 0.0f ? fr.w : (float)stdStepWidth(kFont, fr.name, 32);	/* fitted to the label on the Wii */
					fb[n].inactive = PG_OPTS[i].kind == PGO_FADED;
				}
			}
			p.title = PG_TITLES[pg == 0 ? PG_STYLES : PG_OPTIONS];
			p.titleY = PG_TITLE_Y;
			p.logo = LOGO_SPOT_NONE;
			p.focus = FOCUS_GEOMETRY;
			p.freeButtons = fb; p.nFreeButtons = n;
			check(layoutPage(p, kFont, lay) >= 0, "layoutPage accepts the page", nm);
			linkFocus(p, lay);
			check(checkSymmetry(nm, p, lay) == 0, "focus links are two-way", nm);
			checkFocusGraph(p, lay, nm);
			checkFocusSense(p, lay, nm);
			bool apart = true, inside = true;
			for (int a = 0; a < n; a++) {
				const Rect ra = { fb[a].x, fb[a].y, fb[a].w, fb[a].h };
				inside = inside && ra.x >= MENU_EDGE && ra.y >= MENU_EDGE && ra.x + ra.w <= MENU_W - MENU_EDGE && ra.y + ra.h <= MENU_H - MENU_EDGE;
				for (int b = a + 1; b < n; b++) {
					const Rect rb = { fb[b].x, fb[b].y, fb[b].w, fb[b].h };
					if (meetsRect(ra, rb)) apart = false;
				}
			}
			check(apart, "no two buttons overlap", nm);
			check(inside, "every button is inside the screen's margin", nm);
		}
		{	/* the pinned samples and the captions stay clear of the live buttons' columns */
			const FreeRect last = pgStyleRect(PG_STYLE_ROWS - 1, PG_STYLE_COLS - 1);
			check(last.x + last.w <= MENU_W - MENU_EDGE && last.y + last.h <= MENU_H - MENU_EDGE, "the style grid fits the screen", "Button Styles");
			bool fit = true;
			for (int r = 0; r < PG_STYLE_ROWS; r++)
				fit = fit && PG_CAPTION_X + (float)kFont.width(PG_STYLE_NAMES[r], PG_CAPTION_SCALE, kFont.ctx) < PG_STYLE_X0 - 4.0f;
			check(fit, "every style name fits left of the grid", "Button Styles");
		}
		for (int pg = 0; pg < 3; pg++) {
			static Page page;
			static Row row;
			static ListSpec spec;
			static ListState st;
			char nm[64];
			st.count = PG_ITEM_COUNT; st.slots = STD_LIST_ROWS; st.top = pg * STD_LIST_ROWS; st.focus = -1;
			listViewPage(page, row, spec, &st, NULL, pgListItem, NULL);
			page.tabs = PG_LIST_TABS;
			page.nTabs = PG_LIST_TAB_COUNT;
			page.curTab = pg;
			snprintf(nm, sizeof nm, "Lists and Tabs, page %d of 3", pg + 1);
			checkPage(page, nm);
		}
		check((PG_ITEM_COUNT + STD_LIST_ROWS - 1) / STD_LIST_ROWS == 3, "the list has three pages", name);
	}
	/* The screenshot grid (ShotGridFrame.cpp, pages/FreePages.h): the tiles fit the screen and the facts strip's
	 * width, overlap nothing, end above the page line, which ends above the strip; every window (1 to 12 tiles shown)
	 * lays out with a sound focus graph; and the paging math (Turn, the row scroll, "page P of N"). */
	{
		const char *name = "Screenshot grid";
		check(SHOT_GRID_PIC_W + 2 * SHOT_GRID_INSET == SHOT_GRID_W && SHOT_GRID_PIC_H + 2 * SHOT_GRID_INSET + STD_BTN_SHADOW == SHOT_GRID_H,
		      "a tile is its 128 x 96 picture, the inset and the face's shadow", name);
		/* a picture centered on a button's face (the button less its shadow): the same gap on all four sides */
		struct { int bx, by, bw, bh, pw, ph; const char *what; } pics[] = {
			{ 25, 36, SHOT_GRID_W, SHOT_GRID_H, SHOT_GRID_PIC_W, SHOT_GRID_PIC_H, "Screenshot grid" },
			{ 326, 24, (int)CUR_ACTS[CUR_PIC_BUTTON].width, (int)CUR_ACTS[CUR_PIC_BUTTON].h, CUR_PIC_W, CUR_PIC_H, "Current ISO" },
		};
		for (const auto &p : pics) {
			const int px = STD_FACE_PIC_X(p.bx, p.bw, p.pw), py = STD_FACE_PIC_Y(p.by, p.bh, p.ph);
			const int l = px - p.bx, r = p.bx + p.bw - (px + p.pw), t = py - p.by, b = p.by + p.bh - STD_BTN_SHADOW - (py + p.ph);
			check(l == r && l == t && l == b, "the picture is centered on its button's face, the same gap on all four sides", p.what);
		}
		for (int k = 0; k < SHOT_GRID_TILES; k++) {
			const FreeRect a = shotGridRect(k);
			check(a.x >= STD_FACTS_X0 && a.x + a.w <= STD_FACTS_X1, "a tile is inside the facts strip's width", name);
			check(a.y >= MENU_EDGE && a.y + a.h + 4 <= SHOT_GRID_PAGE_Y, "a tile ends above the page line", name);
			for (int j = 0; j < k; j++) {
				const FreeRect b = shotGridRect(j);
				check(a.x >= b.x + b.w || b.x >= a.x + a.w || a.y >= b.y + b.h || b.y >= a.y + a.h, "two tiles do not overlap", name);
			}
		}
		check(SHOT_GRID_PAGE_Y + SHOT_GRID_PAGE_PX + 4 <= STD_FACTS_Y0 && SHOT_GRID_PAGE_R <= STD_FACTS_X1,
		      "the page line is above the strip, at its right end", name);
		check(STD_FACTS_Y1 <= MENU_BOTTOM, "the strip is on the screen", name);

		static FreeButton fb[SHOT_GRID_TILES];
		static char empty[] = "";
		for (int shown = 1; shown <= SHOT_GRID_TILES; shown++) {
			Page p;
			memset(&p, 0, sizeof p);
			memset(fb, 0, sizeof fb);
			for (int k = 0; k < shown; k++) {
				const FreeRect r = shotGridRect(k);
				fb[k].text = empty; fb[k].x = r.x; fb[k].y = r.y; fb[k].w = r.w; fb[k].h = r.h;
			}
			p.logo = LOGO_SPOT_NONE;
			p.focus = FOCUS_GEOMETRY;
			p.freeButtons = fb; p.nFreeButtons = shown;
			static Layout lay;
			char nm[48];
			snprintf(nm, sizeof nm, "Screenshot grid, %d tiles", shown);
			check(layoutPage(p, kFont, lay) >= 0, "layoutPage accepts the page", nm);
			linkFocus(p, lay);
			check(checkSymmetry(nm, p, lay) == 0, "focus links are two-way", nm);
			checkFocusGraph(p, lay, nm);
			checkFocusSense(p, lay, nm);
			if (shown == SHOT_GRID_TILES) {	/* the arrows move one tile in the grid, and stop at its edges */
				for (int i = 0; i < lay.n; i++) {
					if (lay.c[i].role != ROLE_FREE)
						continue;
					const int k = lay.c[i].slot, col = k % SHOT_GRID_COLS, row = k / SHOT_GRID_COLS;
					const int want[DIR_COUNT] = { row > 0 ? k - SHOT_GRID_COLS : -1, row < SHOT_GRID_ROWS - 1 ? k + SHOT_GRID_COLS : -1,
					                              col > 0 ? k - 1 : -1, col < SHOT_GRID_COLS - 1 ? k + 1 : -1 };
					for (int d = 0; d < DIR_COUNT; d++) {
						const int to = lay.c[i].link[d];
						check((to < 0 ? -1 : lay.c[to].slot) == want[d], "an arrow moves to the next tile that way", nm);
					}
				}
			}
		}

		/* the window math, for every count of items (Take Screenshot + 0 .. 99 screenshots) */
		for (int count = 1; count <= 100; count++) {
			const int max = shotGridMaxTop(count), pages = shotGridPages(count);
			check(max % SHOT_GRID_COLS == 0 && max >= 0, "the last window starts a row", name);
			check(max + shotGridShown(max, count) == count, "the last window shows the last item", name);
			check(count <= SHOT_GRID_TILES ? max == 0 && pages == 1 : count - max > SHOT_GRID_TILES - SHOT_GRID_COLS,
			      "the last window's rows are full but its last", name);
			check(shotGridPageOf(0, count) == 1 && shotGridPageOf(max, count) == pages, "page 1 first, page N last", name);
			int top = 0, turns = 0, last = 1;
			while (turns < 200) {	/* Turn on: a page at a time to the last window, then it stays */
				const int next = shotGridTurn(top, count, 1);
				check(next == top || next == top + SHOT_GRID_TILES || next == max, "Turn moves a page, or to the last window", name);
				check(shotGridPageOf(next, count) >= last, "the page number does not go back on a Turn on", name);
				last = shotGridPageOf(next, count);
				if (next == top)
					break;
				top = next;
				turns++;
			}
			check(top == max && turns == (pages > 1 ? pages - 1 : 0), "Turn reaches the last window in pages - 1 steps", name);
			while (top > 0 && turns < 400) { top = shotGridTurn(top, count, -1); turns++; }
			check(top == 0, "Turn back reaches the first window", name);
			check(shotGridTurn(0, count, -1) == 0, "Turn back stops at the first window", name);
			for (int t = 0; t <= max; t += SHOT_GRID_COLS) {	/* the row scroll from every window */
				for (int k = 0; k < SHOT_GRID_TILES; k++) {
					const int down = shotGridEdgeTop(t, count, k, 1), up = shotGridEdgeTop(t, count, k, -1);
					const bool lastRow = k >= SHOT_GRID_TILES - SHOT_GRID_COLS, firstRow = k < SHOT_GRID_COLS;
					check(down == (lastRow && t < max ? t + SHOT_GRID_COLS : -1), "Down scrolls a row from the last row only", name);
					check(up == (firstRow && t > 0 ? t - SHOT_GRID_COLS : -1), "Up scrolls a row from the first row only", name);
				}
			}
		}
		check(shotGridMaxTop(14) == 4 && shotGridShown(4, 14) == 10 && shotGridPages(14) == 2, "14 items: 2 pages, the last from item 4", name);
		check(shotGridMaxTop(22) == 12 && shotGridShown(12, 22) == 10 && shotGridPageOf(4, 22) == 2, "22 items: the last window from item 12", name);
		/* back from the view: the window that shows the item (kept when it still does) */
		for (int count = 1; count <= 60; count++)
			for (int top = 0; top <= shotGridMaxTop(count + 8); top += SHOT_GRID_COLS)
				for (int item = 0; item < count; item++) {
					const int t = shotGridTopFor(top, count, item);
					check(t == shotGridClampTop(t, count) && item >= t && item < t + shotGridShown(t, count),
					      "back from the view: a window that shows the item", name);
					if (top <= shotGridMaxTop(count) && item >= top && item < top + shotGridShown(top, count))
						check(t == top, "back from the view: the window kept when it shows the item", name);
				}
		/* a Turn or a row scroll onto a window that leaves the focused tile empty (#23): the focus goes to the last tile,
		 * and in the frame before the engine sets it (no tile focused) the facts strip shows that tile, not nothing */
		for (int count = 1; count <= 60; count++)
			for (int top = 0; top <= shotGridMaxTop(count); top += SHOT_GRID_COLS) {
				const int shown = shotGridShown(top, count);
				for (int k = 0; k < SHOT_GRID_TILES; k++) {
					const int to = shotGridRefocus(k, shown);
					const int lands = to >= 0 ? to : k;	/* the tile the focus is on once the engine has updated */
					check(k < shown ? to == -1 : to == shown - 1, "the focus stays on a shown tile, else goes to the last", name);
					check(lands >= 0 && lands < shown, "the focus lands on a shown tile", name);
					/* the frame between: the focus still on tile k (kept or hidden) or on none */
					const int between = shotGridFactsTile(to >= 0 ? -1 : k, to, shown);
					check(between == lands, "the facts strip shows the tile the focus lands on, in the frame before too", name);
					check(shotGridFactsTile(k, to, shown) == lands, "a focus left on the hidden tile: the facts show the pending one", name);
					check(shotGridFactsTile(lands, -1, shown) == lands, "once the focus lands: its tile", name);
				}
			}
		check(shotGridFactsTile(-1, -1, 12) == -1 && shotGridFactsTile(-1, 5, 4) == -1, "no focus, nothing pending (or not shown): no facts", name);
	}
	/* The Screenshot view (ShotViewFrame, pages/FreePages.h): the picture 4:3, centered on its button's face with the
	 * same gap on all four sides; Delete beside its bottom edge (bottoms level, the standard gap), wide enough for its
	 * text; the two inside the facts strip's width, above the strip, the picture button as far from the top as from
	 * the strip; the texture holds the picture at both sizes; the page lays out with a sound focus graph. */
	{
		const char *name = "Screenshot view";
		const FreeRect p = shotViewPicRect(), d = shotViewDelRect();
		check(SHOT_VIEW_PIC_W * 3 == SHOT_VIEW_PIC_H * 4 && SHOT_FULL_W * 3 == SHOT_FULL_H * 4 && SHOT_VIEW_TEX_W * 3 == SHOT_VIEW_TEX_H * 4,
		      "the picture, fullscreen and the texture are 4:3", name);
		check(SHOT_VIEW_TEX_W % 4 == 0 && SHOT_VIEW_TEX_H % 4 == 0 && SHOT_VIEW_TEX_W <= 512 && SHOT_VIEW_TEX_W >= SHOT_VIEW_PIC_W,
		      "the texture is a GX size cover_art_decode makes, not smaller than the view's picture", name);
		const int px = STD_FACE_PIC_X((int)p.x, (int)p.w, SHOT_VIEW_PIC_W), py = STD_FACE_PIC_Y((int)p.y, (int)p.h, SHOT_VIEW_PIC_H);
		const int l = px - (int)p.x, r = (int)(p.x + p.w) - (px + SHOT_VIEW_PIC_W), t = py - (int)p.y;
		const int b = (int)(p.y + p.h) - STD_BTN_SHADOW - (py + SHOT_VIEW_PIC_H);
		check(l == SHOT_VIEW_INSET && r == l && t == l && b == l, "the picture is centered on its button's face, the same gap on all four sides", name);
		check(p.x >= STD_FACTS_X0 && d.x + d.w <= STD_FACTS_X1 && p.y >= MENU_EDGE && d.y >= MENU_EDGE,
		      "the picture and Delete are inside the facts strip's width", name);
		check(p.y + p.h <= STD_FACTS_Y0 && d.y + d.h <= STD_FACTS_Y0, "the picture and Delete end above the facts strip", name);
		check((int)p.y == STD_FACTS_Y0 - (int)(p.y + p.h), "the picture button is as far from the top as from the strip", name);
		check(d.x >= p.x + p.w || p.x >= d.x + d.w || d.y >= p.y + p.h || p.y >= d.y + d.h, "Delete does not overlap the picture", name);
		check(d.x - (p.x + p.w) == STD_BTN_GAP && d.y + d.h == p.y + p.h, "Delete is beside the picture's bottom edge, the standard gap away", name);
		check(d.h == STD_REG_H && d.w >= kFont.width("Delete", 1.0f, NULL) + STD_SEG_PAD_EQ && (int)d.w % STD_STEP == 0,
		      "Delete is a Regular button, its text + 32 wide", name);
		check(d.x + d.w == STD_FACTS_X1, "the picture and Delete fill the strip's width (the picture as large as Delete leaves)", name);

		static FreeButton fb[2];
		static char empty[] = "", del[] = "Delete";
		for (int shown = 1; shown <= 2; shown++) {	/* fullscreen: the picture alone; the view: and Delete */
			Page pg;
			memset(&pg, 0, sizeof pg);
			memset(fb, 0, sizeof fb);
			fb[0].text = empty; fb[0].x = p.x; fb[0].y = p.y; fb[0].w = p.w; fb[0].h = p.h;
			fb[1].text = del; fb[1].x = d.x; fb[1].y = d.y; fb[1].w = d.w; fb[1].h = d.h;
			pg.logo = LOGO_SPOT_NONE;
			pg.focus = FOCUS_GEOMETRY;
			pg.freeButtons = fb; pg.nFreeButtons = shown;
			static Layout lay;
			const char *nm = shown == 1 ? "Screenshot view, fullscreen" : "Screenshot view";
			check(layoutPage(pg, kFont, lay) >= 0, "layoutPage accepts the page", nm);
			linkFocus(pg, lay);
			check(checkSymmetry(nm, pg, lay) == 0, "focus links are two-way", nm);
			checkFocusGraph(pg, lay, nm);
			checkFocusSense(pg, lay, nm);
			if (shown == 2)
				for (int i = 0; i < lay.n; i++)
					if (lay.c[i].role == ROLE_FREE && lay.c[i].slot == 0) {
						const int to = lay.c[i].link[DIR_RIGHT];
						check(to >= 0 && lay.c[to].slot == 1, "Right on the picture goes to Delete", nm);
					}
		}
	}
	/* The list views (glue::ListView: the explorer, Account, Cheats, Save States), built by engine::listViewPage as
	 * the Wii builds them: the explorer with its five source tabs, the Account list with its title, each on its
	 * first, a middle and its last page. The same checks as every page (layout, links, focus sense), and issue #17:
	 * Left and Right on a row link nowhere (glue::ListView::rowNav turns the page), the arrows keep theirs. */
	checkListViews();
	printf("shipped pages through the engine: %d checks\n", checks - before);
}

int main(int argc, char **argv)
{
	if (argc < 3 || !loadFont(argv[2])) {
		printf("usage: menu_pages_test REPO_ROOT FONT.dat\n");
		return 2;
	}
	if (getenv("FOCUS_DUMP") && *getenv("FOCUS_DUMP") && !(focusDump = fopen(getenv("FOCUS_DUMP"), "w"))) {
		printf("cannot write FOCUS_DUMP %s\n", getenv("FOCUS_DUMP"));
		return 2;
	}
	checkShippedPages(argv[1]);
	if (focusDump)
		fclose(focusDump);
	printf("focus sense: %d moves to look at on %d pages (listed as SENSE; not failures)\n", senseCount, sensePages);
	if (!(getenv("FOCUS_SENSE_STRICT") && *getenv("FOCUS_SENSE_STRICT") == '0'))	/* strict unless FOCUS_SENSE_STRICT=0 */
		check(senseCount == 0, "every focus move goes where a person expects (SENSE lines)", "focus sense");

	/* title and tab by id: the index coupling of OptPageId and PAGES[] */
	static const struct { int id; const char *title, *tab; } WANT[] = {
		{ OPT_PAGE_SOUND, "Advanced Sound", NULL }, { OPT_PAGE_ADVGFX, "Advanced Graphics", NULL },
		{ OPT_PAGE_PLUGINS, "Advanced", "CPU" }, { OPT_PAGE_STORAGE, "Advanced", "CD" },
		{ OPT_PAGE_MEMORY, "Memory", NULL }, { OPT_PAGE_ADV_GPU, "Advanced", "GPU" },
		{ OPT_PAGE_ADV_INPUT, "Advanced", "Input" }, { OPT_PAGE_ADV_SPU, "Advanced", "SPU" },
		{ OPT_PAGE_ACHIEVEMENTS, "Achievements", NULL }, { OPT_PAGE_ISOINFO, "ISO Info", NULL },
	};
	for (unsigned k = 0; k < sizeof WANT / sizeof WANT[0]; k++)
	{
		const OptPage &p = PAGES[WANT[k].id];
		check(!strcmp(p.title, WANT[k].title), "title at its id", WANT[k].title);
		check((p.tab == NULL) == (WANT[k].tab == NULL) && (!p.tab || !strcmp(p.tab, WANT[k].tab)), "tab at its id", WANT[k].title);
	}
	/* the Advanced tabs run in ADV_TABS order and each is a tabbed page */
	for (int t = 0; t < NUM_TABS; t++)
		check(PAGES[ADV_TABS[t]].tab != NULL, "ADV_TABS entry has a tab", PAGES[ADV_TABS[t]].title);
	check(PAGES[OPT_PAGE_ADVGFX].columns == 2 && PAGES[OPT_PAGE_ADVGFX].nrows == 9, "Advanced Graphics is one page of 9 rows in 2 columns", "Advanced Graphics");

	for (int i = 0; i < OPT_PAGE_COUNT; i++)
	{
		const OptPage &p = PAGES[i];
		check(p.id == i, "the page's id is its index in PAGES[]", p.title);
		check(p.nrows > 0 && p.nrows <= eng::MAX_ROWS, "row count in 1..eng::MAX_ROWS", p.title);
		check(p.returnSubmenu == RETURN_CURRENT_ISO || p.returnSubmenu == OPT_RET_GENERAL ||
		      p.returnSubmenu == OPT_RET_VIDEO || p.returnSubmenu == OPT_RET_AUDIO, "return target is a Settings tab or Current ISO", p.title);
		check(p.standard != eng::DENSITY_OFF, "every Options page is a standard page", p.title);
				for (int r = 0; r < p.nrows; r++)
		{
			const SetRow &o = p.rows[r];
			if (o.kind == ROW_CYCLE || (o.kind == ROW_CHOICE && o.seg[0].value == SEGV_EACH))
			{
				check(o.seg[0].key && *o.seg[0].key, "a setting row has a key", p.title);
				for (int q = r + 1; q < p.nrows; q++)
					check(!(p.rows[q].seg[0].key && o.seg[0].key && p.rows[q].kind != ROW_BUTTONS && !strcmp(p.rows[q].seg[0].key, o.seg[0].key)), "a key once per page", p.title);
			}
			else if (o.kind == ROW_READOUT)
				check(o.info && o.label, "a readout has a label and a function", p.title);
			else if (o.kind == ROW_BUTTONS)
				check(o.seg[0].act && o.label && o.seg[0].text, "an action has a label, a text and a function", p.title);
			else
				check(false, "a known row kind", p.title);
		}
	}
	/* The Settings tabs: tab order, rows and buttons */
	{
		bool seen[SET_TAB_COUNT] = { false };
		for (int p = 0; p < SET_TAB_COUNT; p++)
		{
			check(SET_TAB_AT_POS[p] >= 0 && SET_TAB_AT_POS[p] < SET_TAB_COUNT && !seen[SET_TAB_AT_POS[p]], "each tab once in the tab row", SET_TAB_NAMES[p]);
			seen[SET_TAB_AT_POS[p] < SET_TAB_COUNT && SET_TAB_AT_POS[p] >= 0 ? SET_TAB_AT_POS[p] : 0] = true;
		}
		for (int t = 0; t < SET_TAB_COUNT; t++)
		{
			const SetTab &tab = SET_TABS_DEF[t];
			const char *tn = SET_TAB_NAMES[t];
			check(tab.nRows > 0 && tab.nRows <= eng::MAX_ROWS, "row count in 1..MAX_ROWS", tn);
			for (int r = 0; r < tab.nRows; r++)
			{
				const SetRow &row = tab.rows[r];
				const int n = setRowSegs(row);
				check(n >= 1 && n <= eng::MAX_SLOTS, "a row has 1..MAX_SLOTS buttons", tn);
				check(row.kind == eng::ROW_CHOICE || row.kind == eng::ROW_BUTTONS, "a Settings row is a choice or buttons", tn);
				check(row.plain >= 0 && (row.kind == eng::ROW_CHOICE ? row.plain < n : row.plain == 0), "plain counts only the tail of a choice row", tn);
				check(!row.noLit || row.kind == eng::ROW_CHOICE, "noLit is for a choice row", tn);
				check(!row.prefix || row.kind == eng::ROW_BUTTONS, "prefix is for a buttons row", tn);
				check(row.kind != eng::ROW_CHOICE || row.label || row.seg[0].key, "a choice row has a label or a first setting to name it", tn);
				for (int c = 0; c < n; c++)
				{
					const SetSeg &g = row.seg[c];
					const bool plainSeg = row.kind == eng::ROW_CHOICE && c >= n - row.plain;
					check(g.name && *g.name, "a button has a name", tn);
					if (g.key)
					{
						check(!strcmp(g.name, g.key), "a setting's button is named by its key", g.name);
						check(g.value >= 0 || g.value == SEGV_FLAG || g.value == SEGV_NEXT, "a setting's button is a choice, a flag or a cycle", g.name);
						check(!g.text || g.value >= 0, "only a choice has its own text (Off)", g.name);
					}
					else
					{
						check(g.act && g.text, "an action has a text and a function", g.name);
						check(g.value == 0 || g.value == SEGV_GAME, "an action's value is 0 or SEGV_GAME", g.name);
					}
					check(g.value != SEGV_NEXT || row.kind == eng::ROW_BUTTONS, "a cycle sits in a buttons row", g.name);
					check(!(row.kind == eng::ROW_CHOICE && !plainSeg) || g.value >= 0 || g.lit, "a choice segment is a value, or has a lit function", g.name);
					check(!g.textFn || g.value == SEGV_NEXT, "worked-out text is for a cycle", g.name);
					check(!row.prefix || (g.value == SEGV_NEXT && g.textFn), "a prefix row holds only worked-out cycles", g.name);
					/* a name once per tab, except a choice's values */
					for (int r2 = r; r2 < tab.nRows; r2++)
						for (int c2 = (r2 == r ? c + 1 : 0); c2 < setRowSegs(tab.rows[r2]); c2++)
						{
							const SetSeg &h = tab.rows[r2].seg[c2];
							check(strcmp(g.name, h.name) || (g.key && h.key && g.value >= 0 && h.value >= 0 && g.value != h.value), "a name is once on a tab", g.name);
						}
				}
			}
		}
		/* a name once over all the tabs, so a script finds one button (a choice's values share one) */
		for (int t = 0; t < SET_TAB_COUNT; t++)
			for (int r = 0; r < SET_TABS_DEF[t].nRows; r++)
				for (int c = 0; c < setRowSegs(SET_TABS_DEF[t].rows[r]); c++)
				{
					const SetSeg &g = SET_TABS_DEF[t].rows[r].seg[c];
					for (int t2 = t + 1; t2 < SET_TAB_COUNT; t2++)
						for (int r2 = 0; r2 < SET_TABS_DEF[t2].nRows; r2++)
							for (int c2 = 0; c2 < setRowSegs(SET_TABS_DEF[t2].rows[r2]); c2++)
								check(strcmp(g.name, SET_TABS_DEF[t2].rows[r2].seg[c2].name), "a name is on one tab only", g.name);
				}
	}
	/* The action menus: Main and Current ISO */
	{
		const ActionMenuDef *defs[] = { &MAIN_MENU, &CUR_MENU };
		for (int m = 0; m < 2; m++)
		{
			const ActionMenuDef &d = *defs[m];
			check(d.nActs > 0 && d.nActs <= 12, "1..MAX_ACTIONS buttons", d.name);
			check(d.nRows > 0 && d.nRows <= eng::MAX_ROWS, "row count in 1..MAX_ROWS", d.name);
			for (int k = 0; k < d.nActs; k++)
			{
				const ActionDef &a = d.acts[k];
				check(a.text && (*a.text || a.h > 0.0f) && strlen(a.text) < 24, "a button has a text that fits its label (a picture button none)", d.name);
				check(a.click != NULL, "a button has a function", a.text);
				check(a.row >= 0 && a.row < d.nRows && a.slot >= 0 && a.slot < eng::MAX_SLOTS, "a button sits in a row and slot", a.text);
				check(a.width > 0.0f, "a button has a width", a.text);
				for (int j = k + 1; j < d.nActs; j++)
					check(!(d.acts[j].row == a.row && d.acts[j].slot == a.slot), "one button per place", a.text);
			}
			/* a row holds slots 0..n-1 with none missing */
			for (int r = 0; r < d.nRows; r++)
			{
				int n = 0, top = -1;
				for (int k = 0; k < d.nActs; k++)
					if (d.acts[k].row == r) { n++; if (d.acts[k].slot > top) top = d.acts[k].slot; }
				check(n > 0 && top == n - 1, "a row's slots are 0..n-1", d.name);
			}
			for (int l = 0; l < d.nLinks; l++)
			{
				bool from = false, to = false;
				for (int k = 0; k < d.nActs; k++)
				{
					from |= d.acts[k].row == d.links[l].row && d.acts[k].slot == d.links[l].slot;
					to |= d.acts[k].row == d.links[l].toRow && d.acts[k].slot == d.links[l].toSlot;
				}
				check(from && to, "a link joins two buttons", d.name);
			}
		}
		check(!strcmp(MAIN_ACTS[MAIN_PLAY].text, "Play Game"), "MAIN_PLAY is the Play button", "Main");
		check(CUR_ACTS[CUR_PIC_BUTTON].click == Func_StatePicture && CUR_ACTS[CUR_PIC_BUTTON].step, "CUR_PIC_BUTTON is the picture button", "Current ISO");
	}
	printf("pages: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
