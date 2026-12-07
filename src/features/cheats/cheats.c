/* cheats.c -- the cheat engine: GameShark code lines run against guest RAM (cheats.h).
 * The code types and what they do are chtdb's cheat-format.txt (Docs/plans/CHEATS_PLAN.md, "Op support,
 * phase 1"); the register VM (51, 52), C1 (delay) and F4 (find and replace) are phase 2 and refused. */
#include <string.h>
#include "cheats.h"

uint32_t cheat_pad_bits(uint16_t bs, int analog, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry)
{
	/* buttonStatus, active low: bit 0 Select, 1 L3, 2 R3, 3 Start, 4 Up, 5 Right, 6 Down, 7 Left, 8 L2,
	 * 9 R2, 10 L1, 11 R1, 12 Triangle, 13 Circle, 14 Cross, 15 Square. The joker's low byte is the high one. */
	const uint16_t on = (uint16_t)~bs;
	uint32_t b = (uint32_t)(on >> 8) | ((uint32_t)(on & 0xFF) << 8);
	if (analog) {
		if (ry < 0x40) b |= CHEAT_BTN_RS_UP;
		if (rx > 0xC0) b |= CHEAT_BTN_RS_RIGHT;
		if (ry > 0xC0) b |= CHEAT_BTN_RS_DOWN;
		if (rx < 0x40) b |= CHEAT_BTN_RS_LEFT;
		if (ly < 0x40) b |= CHEAT_BTN_LS_UP;
		if (lx > 0xC0) b |= CHEAT_BTN_LS_RIGHT;
		if (ly > 0xC0) b |= CHEAT_BTN_LS_DOWN;
		if (lx < 0x40) b |= CHEAT_BTN_LS_LEFT;
	}
	return b;
}

int cheat_block(int officialMode, int hardcore, int officialCheats)
{
	if (hardcore)
		return CHEAT_BLOCK_HARDCORE;
	if (officialMode && !officialCheats)
		return CHEAT_BLOCK_OFFICIAL;
	return CHEAT_ALLOWED;
}

const char *cheat_block_text(int block)
{
	/* Hardcore is RetroAchievements', so the player sees one reason for both */
	return block == CHEAT_ALLOWED ? NULL : "Cheats off: Official achievements";
}

static int hexval(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

int cheat_parse_line(const char *s, uint32_t opt, cheat_line *out)
{
	char digits[16];
	int nd = 0, nv, q = 0, i;
	uint32_t code = 0, value = 0;

	while (*s == ' ' || *s == '\t')
		s++;
	/* 8 address digits, blanks, 4..8 value digits, then the end of the line or a blank */
	for (i = 0; i < 8; i++, s++) {
		if (hexval(*s) < 0 && *s != '?')
			return 0;
		digits[nd++] = *s;
	}
	if (*s != ' ' && *s != '\t')
		return 0;
	while (*s == ' ' || *s == '\t')
		s++;
	for (nv = 0; nv < 8 && (hexval(*s) >= 0 || *s == '?'); nv++, s++)
		digits[nd++] = *s;
	if (nv < 4 || (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n'))
		return 0;
	/* '?' digits take opt's nibbles, the lowest at the rightmost '?' */
	for (i = nd - 1; i >= 0; i--)
		if (digits[i] == '?') {
			digits[i] = "0123456789ABCDEF"[(opt >> (4 * q)) & 0xF];
			q++;
		}
	for (i = 0; i < 8; i++)
		code = code << 4 | (uint32_t)hexval(digits[i]);
	for (i = 8; i < nd; i++)
		value = value << 4 | (uint32_t)hexval(digits[i]);
	out->code = code;
	out->value = value;
	return 1;
}

static uint8_t type_of(const cheat_line *l) { return (uint8_t)(l->code >> 24); }

int cheat_code_lines(const cheat_line *l)
{
	switch (type_of(l)) {
	case 0x50: case 0x53: case 0xC2: case 0xF3: return 2;
	case 0xF4: return 5;
	default:   return 1;
	}
}

/* A one-line conditional: it decides whether the next code runs */
static int is_cond(uint8_t t)
{
	return (t >= 0xD0 && t <= 0xD4) || (t >= 0xE0 && t <= 0xE3) || (t >= 0xA0 && t <= 0xA3);
}

/* A block conditional: it decides whether the codes up to "00000000 FFFF" run */
static int is_block(uint8_t t)
{
	return t == 0xA4 || t == 0xC0 || (t >= 0xC3 && t <= 0xC6) || t == 0xD7;
}

static int known(uint8_t t)
{
	if (is_cond(t) || is_block(t))
		return 1;
	switch (t) {
	case 0x00:
	case 0x10: case 0x11: case 0x1F: case 0x20: case 0x21: case 0x60: case 0x61:
	case 0x30: case 0x31: case 0x32: case 0x80: case 0x81: case 0x82: case 0x90: case 0x91: case 0x92:
	case 0x50: case 0x53: case 0xC2: case 0xA5: case 0xA6: case 0xA7: case 0xA8:
	case 0xD5: case 0xD6: case 0xF0: case 0xF1: case 0xF2: case 0xF3: case 0xF5:
		return 1;
	default:
		return 0;
	}
}

const char *cheat_unsupported(const cheat_line *l, int n)
{
	static char why[16];
	int i = 0;
	while (i < n) {
		const uint8_t t = type_of(&l[i]);
		if (!known(t)) {
			snprintf(why, sizeof why, "type %02X", t);
			return why;
		}
		if (i + cheat_code_lines(&l[i]) > n)
			return "cut short";
		if ((t == 0x50 || t == 0x53) && ((l[i + 1].code >> 24) != 0x30 && (l[i + 1].code >> 24) != 0x80 &&
		                                 !(t == 0x53 && (l[i + 1].code >> 24) == 0x90)))
			return "repeater size";
		i += cheat_code_lines(&l[i]);
	}
	return NULL;
}

/*  Memory: little-endian guest RAM, a write only when it changes something  */

static uint8_t  r8(const cheat_mem *m, uint32_t a)  { return m->ram[a & CHEAT_RAM_MASK]; }
static uint16_t r16(const cheat_mem *m, uint32_t a) { return (uint16_t)(r8(m, a) | r8(m, a + 1) << 8); }
static uint32_t r32(const cheat_mem *m, uint32_t a) { return (uint32_t)r16(m, a) | (uint32_t)r16(m, a + 2) << 16; }

static void changed(cheat_mem *m, uint32_t a, int bytes)
{
	m->writes++;
	if (m->clear) {
		const uint32_t first = a & CHEAT_RAM_MASK & ~3u, last = (a + (uint32_t)bytes - 1) & CHEAT_RAM_MASK & ~3u;
		m->clear(0x80000000u | first, last == first ? 1 : 2);
	}
}

static void w8(cheat_mem *m, uint32_t a, uint8_t v)
{
	a &= CHEAT_RAM_MASK;
	if (m->ram[a] != v) {
		m->ram[a] = v;
		changed(m, a, 1);
	}
}

static void w16(cheat_mem *m, uint32_t a, uint16_t v)
{
	if (r16(m, a) != v) {
		m->ram[a & CHEAT_RAM_MASK] = (uint8_t)v;
		m->ram[(a + 1) & CHEAT_RAM_MASK] = (uint8_t)(v >> 8);
		changed(m, a, 2);
	}
}

static void w32(cheat_mem *m, uint32_t a, uint32_t v)
{
	if (r32(m, a) != v) {
		int k;
		for (k = 0; k < 4; k++)
			m->ram[(a + (uint32_t)k) & CHEAT_RAM_MASK] = (uint8_t)(v >> (8 * k));
		changed(m, a, 4);
	}
}

/* A write of the size a repeater's second line names: 30 byte, 80 halfword, 90 word */
static void wsize(cheat_mem *m, uint8_t t, uint32_t a, uint32_t v)
{
	if (t == 0x30) w8(m, a, (uint8_t)v);
	else if (t == 0x80) w16(m, a, (uint16_t)v);
	else w32(m, a, v);
}

static void sw(cheat_mem *m, uint32_t a, const uint8_t *v, int n)
{
	int k;
	if (!m->scratch)
		return;
	for (k = 0; k < n; k++)
		m->scratch[(a + (uint32_t)k) & CHEAT_SCRATCH_MASK] = v[k];
}

static int cmp(int how, uint32_t have, uint32_t want)
{
	switch (how) {
	case 0: return have == want;
	case 1: return have != want;
	case 2: return have < want;
	default: return have > want;
	}
}

/* A one-line conditional's test */
static int cond(const cheat_mem *m, const cheat_line *l)
{
	const uint8_t t = type_of(l);
	const uint32_t a = l->code & 0xFFFFFF;
	if (t >= 0xD0 && t <= 0xD3) return cmp(t - 0xD0, r16(m, a), l->value & 0xFFFF);
	if (t >= 0xE0 && t <= 0xE3) return cmp(t - 0xE0, r8(m, a), l->value & 0xFF);
	if (t >= 0xA0 && t <= 0xA3) return cmp(t - 0xA0, r32(m, a), l->value);
	/* D4: every button of the mask is held */
	return (m->pad & (l->value & 0xFFFF)) == (l->value & 0xFFFF);
}

/* A block conditional's test; D7 also counts the frames its buttons are held in register TT */
static int block(cheat_mem *m, const cheat_line *l)
{
	const uint8_t t = type_of(l);
	const uint32_t a = l->code & 0xFFFFFF, v = l->value;
	switch (t) {
	case 0xA4: return r32(m, a) == v;
	case 0xC0: return r16(m, a) == (v & 0xFFFF);
	case 0xC3: return r8(m, a) < (v & 0xFF);
	case 0xC4: return r8(m, a) > (v & 0xFF);
	case 0xC5: return r16(m, a) < (v & 0xFFFF);
	case 0xC6: return r16(m, a) > (v & 0xFFFF);
	default: {	/* D7PQRRRR TTYYYYYY */
		const int p = (int)(l->code >> 20 & 0xF), q = (int)(l->code >> 16 & 0xF);
		const uint32_t frames = l->code & 0xFFFF, mask = v & 0xFFFFFF, tt = v >> 24;
		const int held = p ? (m->pad & mask) == 0 : (m->pad & mask) == mask;
		uint32_t n = 0;
		if (tt) {
			m->reg[tt] = held ? m->reg[tt] + 1 : 0;
			n = m->reg[tt];
		}
		if (!held)
			return 0;
		switch (q) {
		case 1: return n == frames;
		case 2: return n >= frames;
		case 3: return n < frames;
		case 4: return n != frames;
		default: return 1;
		}
	}
	}
}

/* The line after the block that starts at i ends: past its "00000000 FFFF" line, or n */
static int block_end(const cheat_line *l, int n, int i)
{
	while (i < n && !(l[i].code == 0 && (l[i].value & 0xFFFF) == 0xFFFF))
		i += cheat_code_lines(&l[i]);
	return i < n ? i + 1 : n;
}

/* One code (one or more lines) at l[0] */
static void exec(cheat_mem *m, const cheat_line *l)
{
	const uint8_t t = type_of(l);
	const uint32_t a = l->code & 0xFFFFFF, v = l->value;
	switch (t) {
	case 0x30: w8(m, a, (uint8_t)v); break;
	case 0x31: w8(m, a, (uint8_t)(r8(m, a) | v)); break;
	case 0x32: w8(m, a, (uint8_t)(r8(m, a) & ~v)); break;
	case 0x80: w16(m, a, (uint16_t)v); break;
	case 0x81: w16(m, a, (uint16_t)(r16(m, a) | v)); break;
	case 0x82: w16(m, a, (uint16_t)(r16(m, a) & ~v)); break;
	case 0x90: w32(m, a, v); break;
	case 0x91: w32(m, a, r32(m, a) | v); break;
	case 0x92: w32(m, a, r32(m, a) & ~v); break;
	case 0x10: w16(m, a, (uint16_t)(r16(m, a) + v)); break;
	case 0x11: w16(m, a, (uint16_t)(r16(m, a) - v)); break;
	case 0x20: w8(m, a, (uint8_t)(r8(m, a) + v)); break;
	case 0x21: w8(m, a, (uint8_t)(r8(m, a) - v)); break;
	case 0x60: w32(m, a, r32(m, a) + v); break;
	case 0x61: w32(m, a, r32(m, a) - v); break;
	case 0x1F: {
		const uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
		sw(m, a, b, 2);
		break;
	}
	case 0xA5: {
		const uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
		sw(m, a, b, 4);
		break;
	}
	case 0xA6:
	case 0xA7:
		if (r16(m, a) == (v >> 16))
			w16(m, a, (uint16_t)v);
		break;
	case 0xA8:
		if (r8(m, a) == ((v >> 8) & 0xFF))
			w8(m, a, (uint8_t)v);
		break;
	case 0xF0: {	/* HHSSULLL: below LL -> SS, above UL -> HH */
		const uint8_t x = r8(m, a);
		if (x < (v & 0xFF)) w8(m, a, (uint8_t)(v >> 16));
		else if (x > ((v >> 8) & 0xFF)) w8(m, a, (uint8_t)(v >> 24));
		break;
	}
	case 0xF1:
	case 0xF2: {	/* ULULLLLL: below LLLL / above ULUL -> the limit (F1) or the opposite one (F2) */
		const uint16_t x = r16(m, a), lo = (uint16_t)v, hi = (uint16_t)(v >> 16);
		if (x < lo) w16(m, a, t == 0xF1 ? lo : hi);
		else if (x > hi) w16(m, a, t == 0xF1 ? hi : lo);
		break;
	}
	case 0xF3: {	/* ULULLLLL, then F3000000 HHHHSSSS */
		const uint16_t x = r16(m, a), lo = (uint16_t)v, hi = (uint16_t)(v >> 16);
		if (x < lo) w16(m, a, (uint16_t)l[1].value);
		else if (x > hi) w16(m, a, (uint16_t)(l[1].value >> 16));
		break;
	}
	case 0xF5: {
		const uint16_t x = r16(m, a);
		if (x == (v >> 16)) w16(m, a, (uint16_t)v);
		else if (x == (uint16_t)v) w16(m, a, (uint16_t)(v >> 16));
		break;
	}
	case 0xC2: {	/* copy YYYY bytes from X to the next line's address */
		const uint32_t to = l[1].code & 0xFFFFFF, n = v & 0xFFFF;
		uint32_t k;
		for (k = 0; k < n; k++)
			w8(m, to + k, r8(m, a + k));
		break;
	}
	case 0x50: {	/* 5000PPQQ TTTT, X0YYYYYY ZZZZ */
		const uint32_t n = (l->code >> 8) & 0xFF, step = l->code & 0xFF, vstep = v & 0xFFFF;
		uint32_t k, at = l[1].code & 0xFFFFFF, val = l[1].value;
		for (k = 0; k < n; k++, at += step, val += vstep)
			wsize(m, type_of(&l[1]), at, val);
		break;
	}
	case 0x53: {	/* 53WVPPPP QQQQTTTT, X0YYYYYY ZZZZZZZZ */
		const int adown = (int)(l->code >> 20 & 0xF), vdown = (int)(l->code >> 16 & 0xF);
		const uint32_t n = l->code & 0xFFFF, step = v >> 16, vstep = v & 0xFFFF;
		uint32_t k, at = l[1].code & 0xFFFFFF, val = l[1].value;
		for (k = 0; k < n; k++) {
			wsize(m, type_of(&l[1]), at, val);
			at = adown ? at - step : at + step;
			val = vdown ? val - vstep : val + vstep;
		}
		break;
	}
	default:		/* 00: a nop (00000000 FFFF ends a block) */
		break;
	}
}

void cheat_run(const cheat_line *l, int n, cheat_mem *m)
{
	int i = 0;
	while (i < n) {
		const uint8_t t = type_of(&l[i]);
		if (t == 0xD5 || t == 0xD6) {	/* all codes on / off while these buttons are held */
			if ((m->pad & (l[i].value & 0xFFFF)) == (l[i].value & 0xFFFF))
				m->off = t == 0xD6;
			i++;
			continue;
		}
		if (m->off) {
			i += cheat_code_lines(&l[i]);
			continue;
		}
		if (is_cond(t)) {
			if (cond(m, &l[i])) {
				i++;	/* the next code runs (or is the next test of a chain) */
				continue;
			}
			/* failed: the rest of the chain and the code it guards are skipped */
			i++;
			while (i < n && is_cond(type_of(&l[i])))
				i++;
			if (i < n)
				i += cheat_code_lines(&l[i]);
			continue;
		}
		if (is_block(t)) {
			i = block(m, &l[i]) ? i + 1 : block_end(l, n, i + 1);
			continue;
		}
		exec(m, &l[i]);
		i += cheat_code_lines(&l[i]);
	}
}

void cheat_restore(const cheat_line *l, int n, cheat_mem *m)
{
	int i;
	for (i = 0; i < n; i += cheat_code_lines(&l[i])) {
		const uint32_t a = l[i].code & 0xFFFFFF, v = l[i].value;
		if (type_of(&l[i]) == 0xA7 && r16(m, a) == (uint16_t)v)
			w16(m, a, (uint16_t)(v >> 16));
		else if (type_of(&l[i]) == 0xA8 && r8(m, a) == (uint8_t)v)
			w8(m, a, (uint8_t)(v >> 8));
	}
}
