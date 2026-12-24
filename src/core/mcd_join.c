/* mcd_join.c - see mcd_join.h. */
#include "mcd_join.h"

#include <string.h>

#define BLOCK 8192
#define FRAME 128

typedef struct {
	int n;                                /* the save's blocks, 0: no save begins here */
	unsigned char block[MCD_JOIN_BLOCKS];
} save;

/* The directory: each save by its first block, and the free blocks */
typedef struct {
	save of[MCD_JOIN_BLOCKS];
	int free;
} directory;

static const unsigned char *entry(const char *card, int block) { return (const unsigned char *)card + block * FRAME; }
static const char *name_of(const char *card, int block)        { return card + block * FRAME + 10; }
#define NAME_LEN 20

/* 0 when the directory is damaged: a chain that breaks or loops, a block of no save, a size that does not fit */
static int read_directory(const char *card, directory *d)
{
	int owned[MCD_JOIN_BLOCKS] = { 0 }, b;

	memset(d, 0, sizeof *d);
	if (card[0] != 'M' || card[1] != 'C')
		return 0;
	for (b = 1; b < MCD_JOIN_BLOCKS; b++) {
		const unsigned char *e = entry(card, b);
		save *s = &d->of[b];
		unsigned size = e[4] | e[5] << 8 | (unsigned)e[6] << 16;
		int at = b;
		if ((e[0] & 0xF0) == 0xA0)
			d->free++;
		if (e[0] != 0x51)
			continue;
		for (;;) {
			unsigned next = entry(card, at)[8] | entry(card, at)[9] << 8;
			if (owned[at])
				return 0;
			owned[at] = 1;
			s->block[s->n++] = (unsigned char)at;
			if (next == 0xFFFF)
				break;
			at = (int)next + 1;
			if (at >= MCD_JOIN_BLOCKS || (entry(card, at)[0] != 0x52 && entry(card, at)[0] != 0x53))
				return 0;
		}
		if ((size + BLOCK - 1) / BLOCK != (unsigned)s->n)
			return 0;
	}
	for (b = 1; b < MCD_JOIN_BLOCKS; b++)
		if (!owned[b] && (entry(card, b)[0] & 0xF0) != 0xA0)
			return 0;
	return 1;
}

static int find(const char *card, const directory *d, const char *name)
{
	int b;
	for (b = 1; b < MCD_JOIN_BLOCKS; b++)
		if (d->of[b].n && !strncmp(name_of(card, b), name, NAME_LEN))
			return b;
	return 0;
}

static int same_contents(const char *a, const save *sa, const char *b, const save *sb)
{
	int i;
	if (sa->n != sb->n)
		return 0;
	for (i = 0; i < sa->n; i++)
		if (memcmp(a + sa->block[i] * BLOCK, b + sb->block[i] * BLOCK, BLOCK))
			return 0;
	return 1;
}

static void set_checksum(char *e)
{
	int i, x = 0;
	for (i = 0; i < FRAME - 1; i++)
		x ^= e[i];
	e[FRAME - 1] = (char)x;
}

/* The caller has made sure that there is room. */
static void copy_save(char *card, const char *from, const save *s)
{
	int to[MCD_JOIN_BLOCKS], n = 0, b, i;
	for (b = 1; b < MCD_JOIN_BLOCKS && n < s->n; b++)
		if ((entry(card, b)[0] & 0xF0) == 0xA0)
			to[n++] = b;
	for (i = 0; i < s->n; i++) {
		char *e = card + to[i] * FRAME;
		int next = i + 1 < s->n ? to[i + 1] - 1 : 0xFFFF;
		memcpy(card + to[i] * BLOCK, from + s->block[i] * BLOCK, BLOCK);
		memcpy(e, from + s->block[i] * FRAME, FRAME);
		e[8] = (char)next;
		e[9] = (char)(next >> 8);
		set_checksum(e);
	}
}

int mcd_join(char *card, const char *other)
{
	directory mine, theirs;
	int take[MCD_JOIN_BLOCKS] = { 0 };
	int b, need = 0;

	if (!read_directory(card, &mine) || !read_directory(other, &theirs))
		return MCD_JOIN_APART;
	for (b = 1; b < MCD_JOIN_BLOCKS; b++) {
		const save *s = &theirs.of[b];
		int old = s->n ? find(card, &mine, name_of(other, b)) : 0;
		if (old && !same_contents(card, &mine.of[old], other, s))
			return MCD_JOIN_APART;
		if (s->n && !old) {
			take[b] = 1;
			need += s->n;
		}
	}
	if (need > mine.free)
		return MCD_JOIN_APART;
	for (b = 1; b < MCD_JOIN_BLOCKS; b++)
		if (take[b])
			copy_save(card, other, &theirs.of[b]);
	return need ? MCD_JOIN_CHANGES : MCD_JOIN_SAME;
}
