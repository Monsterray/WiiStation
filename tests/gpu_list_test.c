/* gpu_list_test.c - the GPU DMA list walk every renderer uses (src/plugins/gpu/lib/gpu_list.h).
 *
 *     cc -O2 -o gpu_list_test tests/gpu_list_test.c && ./gpu_list_test
 *
 * Lists that end (each kind of end marker, RAM mirrors, a list that fills the RAM, a walk
 * stopped and gone on with) and lists that run in a circle (every lead-in and circle length up
 * to 40, in shuffled memory order: an address-order guard misses some of those). */
#include <stdio.h>
#include <string.h>
#include "../src/plugins/gpu/lib/gpu_list.h"

#define RAM_WORDS (0x200000 / 4)
static uint32_t ram[RAM_WORDS];
static int bad;

static void check(int ok, const char *what, long a, long b)
{
	if (!ok) { printf("FAIL: %s (%ld, %ld)\n", what, a, b); bad++; }
}

static void packet(uint32_t at, uint32_t words, uint32_t next)
{
	PUTLE32(&ram[at / 4], words << 24 | next);
}

/* packets walked, at most max; *l is left as the walk left it */
static long walk(GpuList *l, uint32_t start, long max)
{
	long n = 0;
	gpu_list_start(l, start);
	while (n < max && gpu_list_next(l, ram))
		n++;
	return n;
}

static void ends(void)
{
	static const uint32_t marker[] = { 0xffffff, 0x800000, 0xfffffc, 0x80abcd };
	GpuList l;
	unsigned i;

	for (i = 0; i < sizeof marker / sizeof *marker; i++) {
		uint32_t *gp0;
		packet(0x1000, 3, 0x0200);
		packet(0x0200, 0, 0x201007);    /* 0x1004 through a RAM mirror, low bits set */
		packet(0x1004, 255, marker[i]);
		gpu_list_start(&l, 0x1000);
		gp0 = gpu_list_next(&l, ram); check(gp0 == &ram[0x1004 / 4] && l.words == 3, "first packet", i, l.words);
		gp0 = gpu_list_next(&l, ram); check(gp0 == &ram[0x0204 / 4] && l.words == 0, "empty packet", i, l.words);
		gp0 = gpu_list_next(&l, ram); check(gp0 == &ram[0x1008 / 4] && l.words == 255, "mirrored packet", i, l.words);
		check(!gpu_list_next(&l, ram) && l.addr == marker[i], "end marker", i, l.addr);
		check(!gpu_list_next(&l, ram), "the end stays the end", i, l.addr);
	}
}

static void full_ram(void)
{
	GpuList l;
	long i, n;

	/* upwards, then downwards: every word of the RAM is a packet */
	for (i = 0; i < RAM_WORDS; i++)
		packet(i * 4, 0, i + 1 < RAM_WORDS ? (i + 1) * 4 : 0xffffff);
	n = walk(&l, 0, RAM_WORDS + 1L);
	check(n == RAM_WORDS && l.addr == 0xffffff, "list as long as the RAM", n, l.addr);
	for (i = 0; i < RAM_WORDS; i++)
		packet(i * 4, 0, i ? (i - 1) * 4 : 0x800000);
	n = walk(&l, 0x1ffffc, RAM_WORDS + 1L);
	check(n == RAM_WORDS && l.addr == 0x800000, "list as long as the RAM, down", n, l.addr);

	/* stopped and gone on with, as a list walked in slices is */
	n = walk(&l, 0x1ffffc, 1000);
	check(n == 1000 && l.addr == 0x1ffffc - 4000, "stopped", n, l.addr);
	n = walk(&l, l.addr, RAM_WORDS + 1L);
	check(n == RAM_WORDS - 1000, "gone on with", n, l.addr);
}

static void circles(void)
{
	int lead, len, i, cases = 0;
	GpuList l;

	for (lead = 0; lead <= 40; lead++)
		for (len = 1; len <= 40; len++, cases++) {
			int total = lead + len;
			long n;
#define AT(i) ((uint32_t)((i) * 37 % 101) * 16)     /* 101 is prime: all different */
			for (i = 0; i < total; i++)
				packet(AT(i), 1, AT(i + 1 < total ? i + 1 : lead));
			n = walk(&l, AT(0), 1000);
			check(n >= total && n <= 3 * total, "circle: packets walked", lead, len);
			check(!(l.addr & GPU_LIST_END), "circle: not taken for an end", lead, len);
			packet(AT(total - 1), 1, 0xffffff);     /* the same list, opened */
			n = walk(&l, AT(0), 1000);
			check(n == total && (l.addr & GPU_LIST_END), "opened circle", lead, len);
		}
	printf("%d circles found, ", cases);
}

int main(void)
{
	ends();
	full_ram();
	circles();
	printf("%s\n", bad ? "FAILED" : "all lists walked as they should");
	return bad != 0;
}
