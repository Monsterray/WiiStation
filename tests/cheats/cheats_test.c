/* cheats_test.c - the cheat engine and the DuckStation .cht reader (src/features/cheats), on the host.
 *
 *     cc -std=c11 -O2 -o cheats_test tests/cheats/cheats_test.c src/features/cheats/cheats.c src/features/cheats/cheats_cht.c
 *     ./cheats_test FIXTURES_DIR SCRATCH_DIR [CHT_LIST]
 *
 * Every code type against a fake 2 MiB RAM (writes only on a change, the JIT clear, chains, blocks,
 * restore), the '?' option digits, the index of a fixture file, bodies, options, the enabled list and the
 * serial. With CHT_LIST (one .cht path per line; tests/menu_engine/run.sh lists the cheats/ and patches/
 * files of a duckstation/chtdb checkout, CHTDB in the environment or ~/wii-tools.env): every file is
 * indexed and every cheat's program parsed; it prints the code types by use, the cheats refused, and the
 * largest index (the Wii keeps that in MEM2).
 *
 * Exit status = the number of failed checks.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../src/features/cheats/cheats.h"

static int failures, checks;

static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL: %s\n", what);
	}
}

static uint8_t ram[0x200000], scratch[0x400];
static uint32_t cleared[64], nCleared;

static void clear(uint32_t addr, uint32_t words)
{
	if (nCleared < 64)
		cleared[nCleared++] = addr | (words - 1);
}

static cheat_mem mem;

static void reset(void)
{
	memset(ram, 0, sizeof ram);
	memset(scratch, 0, sizeof scratch);
	memset(&mem, 0, sizeof mem);
	mem.ram = ram;
	mem.scratch = scratch;
	mem.clear = clear;
	nCleared = 0;
}

static uint16_t r16(uint32_t a) { return (uint16_t)(ram[a] | ram[a + 1] << 8); }
static uint32_t r32(uint32_t a) { return r16(a) | (uint32_t)r16(a + 2) << 16; }

/* text: code lines, one per '\n' */
static int prog(const char *text, uint32_t opt, cheat_line *out, int max)
{
	return cht_program(text, opt, out, max);
}

static void run(const char *text)
{
	cheat_line l[64];
	int n = prog(text, 0, l, 64);
	check(n > 0 && !cheat_unsupported(l, n), text);
	if (n > 0)
		cheat_run(l, n, &mem);
}

static void t_parse(void)
{
	cheat_line l;
	check(cheat_parse_line("800EC2C8 0005", 0, &l) == 1 && l.code == 0x800EC2C8 && l.value == 5, "16-bit line");
	check(cheat_parse_line("  A702C86C FFFF0000\r\n", 0, &l) == 1 && l.code == 0xA702C86C && l.value == 0xFFFF0000, "8-digit value, blanks, CRLF");
	check(cheat_parse_line("3006995A 00??", 0x58, &l) == 1 && l.value == 0x58, "?? option");
	check(cheat_parse_line("801045F4 000?", 3, &l) == 1 && l.value == 3, "? range");
	check(cheat_parse_line("8010????  ????", 0x12345678, &l) == 1 && l.code == 0x80101234 && l.value == 0x5678, "? in the address too");
	check(cheat_parse_line("Type = Gameshark", 0, &l) == 0, "a key is not a code");
	check(cheat_parse_line("; 80010000 0001", 0, &l) == 0, "a comment is not a code");
	check(cheat_parse_line("80010000 001", 0, &l) == 0, "3-digit value");
	check(cheat_parse_line("8001000 0001", 0, &l) == 0, "7-digit address");
	check(cheat_parse_line("80010000 0001x", 0, &l) == 0, "junk after the value");
}

static void t_writes(void)
{
	reset();
	run("30000010 00AB\n80000020 1234\n90000030 DEADBEEF\n");
	check(ram[0x10] == 0xAB && r16(0x20) == 0x1234 && r32(0x30) == 0xDEADBEEF, "30/80/90 writes, little endian");
	check(mem.writes == 3 && nCleared == 3, "three writes, three clears");
	run("30000010 00AB\n80000020 1234\n90000030 DEADBEEF\n");
	check(mem.writes == 3 && nCleared == 3, "the same values again: no write, no clear");
	check(cleared[0] == 0x80000010 && cleared[1] == 0x80000020 && cleared[2] == 0x80000030, "clear: the word, 80 segment");
	reset();
	run("80000003 BBAA\n");
	check(ram[3] == 0xAA && ram[4] == 0xBB && nCleared == 1 && cleared[0] == (0x80000000 | 1), "unaligned 16-bit spans two words");
	reset();
	run("80200010 0001\n");
	check(r16(0x10) == 1, "addresses past 2 MiB fold onto RAM");
	reset();
	ram[0x40] = 0x0F; ram[0x50] = 0xFF;
	run("31000040 00F0\n32000050 000F\n");
	check(ram[0x40] == 0xFF && ram[0x50] == 0xF0, "31/32 bit set and clear");
	ram[0x60] = 0x00; ram[0x61] = 0x0F;
	run("81000060 00F0\n82000060 0F00\n");
	check(r16(0x60) == 0x00F0, "81/82");
	run("91000070 80000001\n");
	check(r32(0x70) == 0x80000001, "91");
	run("92000070 00000001\n");
	check(r32(0x70) == 0x80000000, "92");
	reset();
	ram[0x80] = 5;
	run("20000080 0003\n");
	check(ram[0x80] == 8, "20 increments every pass");
	run("20000080 0003\n21000080 0001\n");
	check(ram[0x80] == 10, "20 then 21");
	run("10000090 0102\n11000090 0001\n60000094 00010000\n61000094 00000001\n");
	check(r16(0x90) == 0x0101 && r32(0x94) == 0x0000FFFF, "10/11/60/61");
	reset();
	run("1F000004 BEEF\nA5000010 11223344\n");
	check(scratch[4] == 0xEF && scratch[5] == 0xBE && scratch[0x10] == 0x44 && scratch[0x13] == 0x11 && mem.writes == 0, "1F/A5 scratchpad");
}

static void t_conditions(void)
{
	reset();
	ram[0x100] = 1;
	run("D0000100 0001\n80000200 1111\nD0000100 0002\n80000202 2222\n80000204 3333\n");
	check(r16(0x200) == 0x1111 && r16(0x202) == 0 && r16(0x204) == 0x3333, "D0 true runs the next, false skips only the next");
	reset();
	ram[0x100] = 1; ram[0x102] = 2;
	run("D0000100 0001\nD0000102 0002\n80000200 1111\n");
	check(r16(0x200) == 0x1111, "a chain of two true tests");
	reset();
	ram[0x100] = 1;
	run("D0000100 0009\nD0000102 0000\n80000200 1111\n80000202 2222\n");
	check(r16(0x200) == 0 && r16(0x202) == 0x2222, "a failed test skips the chain and its target, not more");
	reset();
	ram[0x100] = 5;
	run("E1000100 0005\n30000200 0001\nE2000100 0006\n30000201 0001\nE3000100 0004\n30000202 0001\n");
	check(ram[0x200] == 0 && ram[0x201] == 1 && ram[0x202] == 1, "E1 E2 E3");
	reset();
	ram[0x100] = 0x78; ram[0x101] = 0x56; ram[0x102] = 0x34; ram[0x103] = 0x12;
	run("A0000100 12345678\n30000200 0001\nA1000100 12345678\n30000201 0001\nA3000100 00000001\n30000202 0001\n");
	check(ram[0x200] == 1 && ram[0x201] == 0 && ram[0x202] == 1, "A0 A1 A3");
	reset();
	ram[0x100] = 0x10;
	run("D2000100 0020\n50000302 0000\n80000400 0007\n");
	check(r16(0x400) == 7 && r16(0x402) == 7 && r16(0x404) == 7, "a true test runs a two-line code");
	run("D3000100 0020\n50000302 0000\n80000500 0007\n80000600 0001\n");
	check(r16(0x500) == 0 && r16(0x600) == 1, "a false test skips a two-line code whole");
	/* jokers: port 1's buttons */
	reset();
	mem.pad = CHEAT_BTN_L1 | CHEAT_BTN_CROSS;
	run("D4000000 0044\n80000200 0001\nD4000000 0045\n80000202 0001\n");
	check(r16(0x200) == 1 && r16(0x202) == 0, "D4: all of the mask held");
	run("D7000000 00000044\n80000300 0001\n00000000 FFFF\n80000302 0001\n");
	check(r16(0x300) == 1 && r16(0x302) == 1, "D7 held: the block runs");
	run("D7100000 00000044\n80000304 0001\n00000000 FFFF\n80000306 0001\n");
	check(r16(0x304) == 0 && r16(0x306) == 1, "D7 P=1 (none held) fails: skips to the end line");
	reset();
	mem.pad = CHEAT_BTN_START;
	{
		cheat_line l[8];
		int n = prog("D7020003 05000800\n30000310 0001\n00000000 FFFF\n", 0, l, 8), k;
		for (k = 0; k < 2; k++)
			cheat_run(l, n, &mem);
		check(ram[0x310] == 0 && mem.reg[5] == 2, "D7 Q=2: not yet 3 frames");
		cheat_run(l, n, &mem);
		check(ram[0x310] == 1, "D7 Q=2: held 3 frames");
		mem.pad = 0;
		cheat_run(l, n, &mem);
		check(mem.reg[5] == 0, "D7: released resets the count");
	}
	/* block conditionals */
	reset();
	ram[0x100] = 0x34; ram[0x101] = 0x12;
	run("C0000100 1234\n80000200 0001\n80000202 0001\n00000000 FFFF\n80000204 0001\n");
	check(r16(0x200) == 1 && r16(0x202) == 1 && r16(0x204) == 1, "C0 true");
	run("C0000100 9999\n80000210 0001\n80000212 0001\n00000000 FFFF\n80000214 0001\n");
	check(r16(0x210) == 0 && r16(0x212) == 0 && r16(0x214) == 1, "C0 false skips to the end line");
	run("C6000100 9999\n80000220 0001\n");
	check(r16(0x220) == 0, "a block with no end line skips the rest");
	run("C3000100 0035\n30000230 0001\n00000000 FFFF\nC4000100 0035\n30000231 0001\n00000000 FFFF\nC5000100 1235\n30000232 0001\n");
	check(ram[0x230] == 1 && ram[0x231] == 0 && ram[0x232] == 1, "C3 C4 C5");
	run("A4000100 00001234\n30000240 0001\n");
	check(ram[0x240] == 1, "A4");
	/* D5 / D6: all codes on and off */
	reset();
	mem.pad = CHEAT_BTN_SELECT;
	run("D6000000 0100\n80000200 0001\n");
	check(r16(0x200) == 0 && mem.off, "D6 turns codes off");
	mem.pad = CHEAT_BTN_START;
	run("D5000000 0800\n80000200 0001\n");
	check(r16(0x200) == 1 && !mem.off, "D5 turns them on");
}

static void t_special(void)
{
	reset();
	ram[0x10] = 0x00; ram[0x11] = 0x10;
	run("A6000010 10002000\n");
	check(r16(0x10) == 0x2000, "A6 equal: write");
	run("A6000010 10003000\n");
	check(r16(0x10) == 0x2000, "A6 not equal: nothing");
	{
		cheat_line l[4];
		int n;
		reset();
		ram[0x20] = 0xFF; ram[0x21] = 0xFF; ram[0x30] = 0xAC;
		n = prog("A7000020 FFFF0000\nA8000030 AC24\n", 0, l, 4);
		cheat_run(l, n, &mem);
		check(r16(0x20) == 0 && ram[0x30] == 0x24, "A7/A8 write");
		cheat_restore(l, n, &mem);
		check(r16(0x20) == 0xFFFF && ram[0x30] == 0xAC, "A7/A8 restore");
		ram[0x20] = 0x55;
		cheat_restore(l, n, &mem);
		check(ram[0x20] == 0x55, "restore only where the cheat's value still is");
	}
	reset();
	ram[0x10] = 0x05; ram[0x11] = 0xF0;
	run("F0000010 99883020\nF0000011 99883020\n");
	check(ram[0x10] == 0x88 && ram[0x11] == 0x99, "F0 below and above");
	reset();
	ram[0x20] = 0x05;
	run("F1000020 01000010\n");
	check(r16(0x20) == 0x10, "F1 below: the low limit");
	ram[0x20] = 0x05;
	run("F2000020 01000010\n");
	check(r16(0x20) == 0x100, "F2 below: the high limit");
	ram[0x20] = 0x00; ram[0x21] = 0x02;
	run("F3000020 01000010\nF3000000 AAAA5555\n");
	check(r16(0x20) == 0xAAAA, "F3 above: HHHH");
	ram[0x20] = 0x01; ram[0x21] = 0x00;
	run("F3000020 01000010\nF3000000 AAAA5555\n");
	check(r16(0x20) == 0x5555, "F3 below: SSSS");
	reset();
	ram[0x40] = 0x01;
	run("F5000040 00010002\n");
	check(r16(0x40) == 2, "F5 toggles");
	run("F5000040 00010002\n");
	check(r16(0x40) == 1, "F5 toggles back");
	reset();
	ram[0x100] = 1; ram[0x101] = 2; ram[0x102] = 3;
	run("C2000100 0003\n80000200 0000\n");
	check(ram[0x200] == 1 && ram[0x201] == 2 && ram[0x202] == 3, "C2 copy");
	reset();
	run("50000402 0001\n80000100 0010\n");
	check(r16(0x100) == 0x10 && r16(0x102) == 0x11 && r16(0x104) == 0x12 && r16(0x106) == 0x13 && r16(0x108) == 0, "50 halfwords");
	run("50000301 0000\n30000200 00FF\n");
	check(ram[0x200] == 0xFF && ram[0x202] == 0xFF && ram[0x203] == 0, "50 bytes");
	run("53110003 00040001\n90000300 00000010\n");
	check(r32(0x300) == 0x10 && r32(0x2FC) == 0x0F && r32(0x2F8) == 0x0E, "53 down, down");
	{
		cheat_line l[8];
		int n = prog("51850000 00000000\n", 0, l, 8);
		check(n == 1 && cheat_unsupported(l, n) && !strcmp(cheat_unsupported(l, n), "type 51"), "51 refused");
		n = prog("50000402 0001\n", 0, l, 8);
		check(n == 1 && cheat_unsupported(l, n) && !strcmp(cheat_unsupported(l, n), "cut short"), "a repeater with no second line");
		n = prog("50000402 0001\nD0000100 0001\n", 0, l, 8);
		check(cheat_unsupported(l, n) != NULL, "a repeater of a size it has not");
		n = prog("00000000 FFFF\n80000000 0001\n", 0, l, 8);
		check(!cheat_unsupported(l, n), "00 is a nop");
	}
	check(cheat_pad_bits(0xFFFF, 0, 0x80, 0x80, 0x80, 0x80) == 0, "nothing held");
	check(cheat_pad_bits((uint16_t)~0x0008, 0, 0, 0, 0, 0) == CHEAT_BTN_START, "Start");
	check(cheat_pad_bits((uint16_t)~0x4000, 0, 0, 0, 0, 0) == CHEAT_BTN_CROSS, "Cross");
	check(cheat_pad_bits((uint16_t)~0x0010, 1, 0x80, 0x00, 0xFF, 0x80) == (CHEAT_BTN_UP | CHEAT_BTN_LS_UP | CHEAT_BTN_RS_RIGHT), "Up and sticks");
}

static FILE *open2(const char *dir, const char *name, const char *mode)
{
	char p[512];
	snprintf(p, sizeof p, "%s/%s", dir, name);
	return fopen(p, mode);
}

/* The largest body the Wii reads (cheats_wii.c BODY_MAX is 256 KiB): the host buffer holds one of that size.
 * Silent Hill's "60 FPS" patch is 105 KB (chtdb patches/SLUS-00707.cht). */
#define BODY_BUF (256 * 1024 + 1)

/* A body longer than 64 KiB (a real patch is): scan and a big enough buffer agree, a small buffer cuts it */
static void t_bigbody(void)
{
	FILE *f = tmpfile();
	cheat_index ix;
	char *big = (char *)malloc(BODY_BUF), small[64];
	int i, n;

	memset(&ix, 0, sizeof ix);
	check(f && big, "a big body: temp file");
	if (!f || !big) {
		free(big);
		return;
	}
	fputs("[Big]\n", f);
	for (i = 0; i < 2000; i++)
		fputs("; a long comment line of the kind a patch carries\n", f);
	fputs("80010000 0001\n[Next]\n80010002 0002\n", f);
	rewind(f);
	n = cht_scan(f, &ix, NULL, 0);
	check(n == 2 && ix.e[0].len > 65536, "a big body: 2 cheats, the first over 64 KiB");
	check(n == 2 && cht_body(f, &ix.e[0], big, BODY_BUF) == (int)ix.e[0].len, "a big body: read whole");
	check(n == 2 && cht_body(f, &ix.e[0], small, sizeof small) == (int)sizeof small - 1, "a big body: a small buffer cuts it");
	cht_free(&ix);
	fclose(f);
	free(big);
}

static void t_reader(const char *fixtures)
{
	cheat_index ix;
	FILE *f = open2(fixtures, "TEST-00001.cht", "rb");
	char body[1024], name[64];
	uint32_t v, whole = 0;
	cheat_line l[16];
	int i, n;

	memset(&ix, 0, sizeof ix);
	check(f != NULL, "the fixture opens");
	if (!f)
		return;
	n = cht_scan(f, &ix, NULL, 0);
	check(n == 8, "8 cheats (Ignore = True is not listed)");
	check(n > 3 && !strcmp(cht_name(&ix, 0), "Infinite Lives") && !strcmp(cht_name(&ix, 1), "Player\\Health\\Max HP") &&
	      !strcmp(cht_name(&ix, 3), "Player\\Item in Slot 1"), "names in file order, groups kept");
	check(cht_find(&ix, "Widescreen 16:9") < 0 && cht_find(&ix, "Not a section: a comment") < 0, "no ignored entry, no comment");
	i = cht_find(&ix, "Player\\Item in Slot 1");
	check(i >= 0 && ix.e[i].options == 3 && !(ix.e[i].flags & CHEAT_F_RANGE), "3 options");
	if (i >= 0) {
		check(cht_body(f, &ix.e[i], body, sizeof body) > 0 && strstr(body, "30010020 00??") && !strchr(body, '['), "the body, and no more");
		check(cht_option(body, 1, name, sizeof name, &v) == 0 && !strcmp(name, "1,000 Needles") && v == 0x58, "option 1");
		check(cht_option(body, 2, name, sizeof name, &v) == 0 && !strcmp(name, "Potion: the big one") && v == 236, "a name with ':' and a decimal value");
		check(cht_option(body, 3, name, sizeof name, &v) < 0, "no option 3");
		check(cht_option_of(body, 236) == 2 && cht_option_of(body, 7) < 0, "option by value");
		check(cht_key(body, "Description", name, sizeof name) < 0 && name[0] == 0, "no Description line: none, out empty");
		check(cht_key("Type = Gameshark\r\nDescription =  Press R2   \r\n80000000 0001\n", "Description", name, sizeof name) == 0 &&
		      !strcmp(name, "Press R2"), "Description: blanks and the line end dropped");
		check(cht_key("Description = A long one\n", "Description", name, 5) == 0 && !strcmp(name, "A lo"), "cut to size");
		check(cht_key("Descriptions = no\nDescription=yes\n", "Description", name, sizeof name) == 0 && !strcmp(name, "yes"),
		      "the key itself, not a longer one");
		ix.e[i].value = 1;
		n = cht_program(body, cht_value(&ix.e[i], body), l, 16);
		check(n == 1 && l[0].code == 0x30010020 && l[0].value == 0x58, "the program with option 1");
	}
	i = cht_find(&ix, "Level Select");
	check(i >= 0 && (ix.e[i].flags & CHEAT_F_RANGE) && ix.e[i].lo == 1 && ix.e[i].hi == 5, "OptionRange 1:5");
	if (i >= 0) {
		ix.e[i].value = 9;
		check(cht_value(&ix.e[i], NULL) == 5, "a range value is held to hi");
	}
	i = cht_find(&ix, "Register Trick");
	check(i >= 0 && (ix.e[i].flags & CHEAT_F_UNSUPPORTED) && ix.e[i].bad == 0x51, "type 51 marked");
	i = cht_find(&ix, "Manual Boost");
	check(i >= 0 && (ix.e[i].flags & CHEAT_F_MANUAL), "Activation = Manual");
	i = cht_find(&ix, "Player\\Speed");
	check(i >= 0 && cht_body(f, &ix.e[i], body, sizeof body) > 0 && cht_program(body, 0, l, 16) == 2, "the last cheat's body to the end");
	check(cht_program(body, 0, l, 1) == -1, "more lines than room");
	whole = ix.bytes;
	cht_free(&ix);

	{	/* a scan for some names: only those, and it stops after the last */
		static const char *const want[] = { "Level Select", "Player\\Health\\Max HP", "Not There" };
		rewind(f);
		memset(&ix, 0, sizeof ix);
		n = cht_scan(f, &ix, want, 3);
		check(n == 2 && cht_find(&ix, "Level Select") >= 0 && cht_find(&ix, "Player\\Health\\Max HP") >= 0, "a scan for two names");
		cht_free(&ix);
		rewind(f);
		n = cht_scan(f, &ix, want, 2);
		check(n == 2 && ix.bytes < whole, "a scan that finds all it wants stops early");
		i = cht_find(&ix, "Level Select");
		check(i >= 0 && cht_body(f, &ix.e[i], body, sizeof body) > 0 && strstr(body, "OptionRange") && !strchr(body, '['), "an early stop keeps the last body whole");
		cht_free(&ix);
	}
	fclose(f);
}

static void t_list(const char *scratchDir)
{
	char p[512], s[32];
	cheat_on in[3] = { { "Infinite Lives", 0, 0 }, { "Player\\Item in Slot 1", 0x58, 1 }, { "A = B = C", 3, 1 } }, *out;
	FILE *f;
	int n;

	snprintf(p, sizeof p, "%s/list.txt", scratchDir);
	f = fopen(p, "w");
	check(f && cheat_list_write(f, in, 3) == 0, "the list writes");
	if (f) fclose(f);
	f = fopen(p, "a");
	if (f) {
		fputs("; a comment\n\nTrailing blanks   \r\n", f);
		fclose(f);
	}
	f = fopen(p, "r");
	n = f ? cheat_list_read(f, &out) : -1;
	if (f) fclose(f);
	check(n == 4, "4 lines back");
	if (n == 4) {
		check(!strcmp(out[0].name, "Infinite Lives") && !out[0].hasValue, "a name alone");
		check(!strcmp(out[1].name, "Player\\Item in Slot 1") && out[1].hasValue && out[1].value == 0x58, "a name and a value");
		check(!strcmp(out[2].name, "A = B = C") && out[2].value == 3, "the value after the last ' = '");
		check(!strcmp(out[3].name, "Trailing blanks"), "blanks and CR cut");
		cheat_list_free(out, n);
	}
	check(cht_serial("SCUS94228", s, sizeof s) == 0 && !strcmp(s, "SCUS-94228"), "serial");
	check(cht_serial("SLPS00500", s, 10) == -1, "serial: no room");
	check(cht_serial("", s, sizeof s) == -1, "serial: no id");
}

/* Every chtdb file (list: one path per line, made by the runner): indexed, every program parsed; the
 * counts per code type */
static void t_chtdb(const char *list)
{
	static unsigned long uses[256];
	unsigned long files = 0, cheats = 0, refused = 0, lines = 0;
	uint32_t biggest = 0;
	char biggestName[96] = "", path[1024];
	char *body = (char *)malloc(BODY_BUF);
	cheat_line *l = (cheat_line *)malloc(4096 * sizeof *l);
	int t;
	clock_t t0 = clock();
	FILE *paths = fopen(list, "r");

	if (!body || !l || !paths) {
		check(0, "the chtdb file list opens");
		free(body);
		free(l);
		return;
	}
	{
		while (fgets(path, sizeof path, paths)) {
			cheat_index ix;
			FILE *f;
			int n, i;
			const char *base;
			path[strcspn(path, "\r\n")] = 0;
			if (!path[0])
				continue;
			base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
			if (!(f = fopen(path, "rb"))) {
				check(0, path);
				continue;
			}
			memset(&ix, 0, sizeof ix);
			n = cht_scan(f, &ix, NULL, 0);
			files++;
			if (n < 0)
				check(0, path);
			if (cht_bytes(&ix) > biggest) {
				biggest = cht_bytes(&ix);
				snprintf(biggestName, sizeof biggestName, "%s (%d cheats, %u bytes)", base, n, (unsigned)ix.bytes);
			}
			for (i = 0; i < n; i++) {
				int k, m = cht_body(f, &ix.e[i], body, BODY_BUF);
				cheats++;
				if (m < 0 || (uint32_t)m != ix.e[i].len) {
					char msg[400];
					snprintf(msg, sizeof msg, "a whole body: %s cheat %d \"%s\" read %d, indexed %u", base, i,
						 cht_name(&ix, i), m, (unsigned)ix.e[i].len);
					check(0, msg);
					continue;
				}
				m = cht_program(body, cht_value(&ix.e[i], body), l, 4096);
				if (m < 0) {
					check(0, "a program that fits");
					continue;
				}
				lines += (unsigned long)m;
				for (k = 0; k < m; k += cheat_code_lines(&l[k]))
					uses[l[k].code >> 24]++;
				if (cheat_unsupported(l, m)) {
					refused++;
					if (!(ix.e[i].flags & CHEAT_F_UNSUPPORTED) && strcmp(cheat_unsupported(l, m), "cut short"))
						printf("note: %s: '%s' refused on load only (%s)\n", base, cht_name(&ix, i), cheat_unsupported(l, m));
				}
			}
			cht_free(&ix);
			fclose(f);
		}
		fclose(paths);
	}
	printf("chtdb: %lu files, %lu cheats, %lu code lines, %lu refused (%.1f%%), %.1f s\n", files, cheats, lines, refused,
	       cheats ? 100.0 * (double)refused / (double)cheats : 0.0, (double)(clock() - t0) / CLOCKS_PER_SEC);
	printf("chtdb: largest index %u bytes: %s\n", (unsigned)biggest, biggestName);
	printf("chtdb: code types by use:");
	for (t = 0; t < 256; t++)
		if (uses[t])
			printf(" %02X=%lu", t, uses[t]);
	printf("\n");
	check(files > 4000 && cheats > 60000, "the whole chtdb read");
	check(refused * 100 < cheats, "under 1% of chtdb refused");
	free(body);
	free(l);
}

/* Q81: never with Hardcore; Official only with OfficialCheats = 1; every other mode always */
static void t_block(void)
{
	int official, hardcore, allow;
	for (official = 0; official < 2; official++)
		for (hardcore = 0; hardcore < 2; hardcore++)
			for (allow = 0; allow < 2; allow++) {
				const int b = cheat_block(official, hardcore, allow);
				char what[96];
				snprintf(what, sizeof what, "cheat_block official=%d hardcore=%d OfficialCheats=%d", official, hardcore, allow);
				if (hardcore)
					check(b == CHEAT_BLOCK_HARDCORE, what);
				else if (official && !allow)
					check(b == CHEAT_BLOCK_OFFICIAL, what);
				else
					check(b == CHEAT_ALLOWED, what);
				check((b == CHEAT_ALLOWED) == (cheat_block_text(b) == NULL), "a block has its text, no block none");
			}
	check(!strcmp(cheat_block_text(CHEAT_BLOCK_OFFICIAL), "Cheats off: Official achievements"), "the Official block's words");
	check(!strcmp(cheat_block_text(CHEAT_BLOCK_HARDCORE), "Cheats off: Official achievements"), "Hardcore says the same");
}

int main(int argc, char **argv)
{
	if (argc < 3) {
		printf("usage: cheats_test FIXTURES SCRATCH [CHTDB]\n");
		return 2;
	}
	t_parse();
	t_writes();
	t_conditions();
	t_special();
	t_reader(argv[1]);
	t_bigbody();
	t_list(argv[2]);
	t_block();
	if (argc > 3 && argv[3][0])
		t_chtdb(argv[3]);
	else
		printf("SKIP cheats: the chtdb parse (no CHTDB)\n");
	printf("cheats: %d checks, %d failed\n", checks, failures);
	return failures > 255 ? 255 : failures;
}
