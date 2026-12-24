/* mcd_join.c - see mcd_join.h. */
#include "mcd_join.h"

#include <string.h>

#define BLOCK 8192
#define FRAME 128

/* The Wii came out on 2006-11-19. A clock that is not set gives an earlier time. */
#define CLOCK_SET 1163894400LL
#define CLOCK_STEP 2   /* FAT keeps times in steps of 2 seconds */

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

static void free_save(char *card, const save *s)
{
	int i;
	for (i = 0; i < s->n; i++) {
		char *e = card + s->block[i] * FRAME;
		memset(e, 0, FRAME);
		e[0] = (char)0xA0;
		set_checksum(e);
	}
}

/* Returns the first block. The caller has made sure that there is room. */
static int copy_save(char *card, const char *from, const save *s)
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
	return to[0];
}

void mcd_join_times(long long when[MCD_JOIN_BLOCKS], long long file_time)
{
	int b;
	for (b = 0; b < MCD_JOIN_BLOCKS; b++)
		when[b] = file_time;
}

int mcd_join(char *card, long long when[MCD_JOIN_BLOCKS], const char *other, long long other_time, int apply)
{
	directory mine, theirs;
	int take[MCD_JOIN_BLOCKS] = { 0 }, replace[MCD_JOIN_BLOCKS] = { 0 };
	int b, need = 0, result = 0;

	if (!read_directory(card, &mine) || !read_directory(other, &theirs))
		return MCD_JOIN_APART;
	for (b = 1; b < MCD_JOIN_BLOCKS; b++) {
		const save *s = &theirs.of[b];
		int old = s->n ? find(card, &mine, name_of(other, b)) : 0;
		if (!s->n || (old && same_contents(card, &mine.of[old], other, s)))
			continue;
		if (old) {
			long long later = other_time - when[old];
			if (other_time < CLOCK_SET || when[old] < CLOCK_SET || (later <= CLOCK_STEP && later >= -CLOCK_STEP))
				return MCD_JOIN_APART;
			result |= MCD_JOIN_DIFFERED;
			if (later < 0)
				continue;
			replace[b] = old;
			need -= mine.of[old].n;
		}
		take[b] = 1;
		need += s->n;
		result |= MCD_JOIN_CHANGES;
	}
	if (need > mine.free)
		return MCD_JOIN_APART;
	if (!apply)
		return result;
	for (b = 1; b < MCD_JOIN_BLOCKS; b++)
		if (replace[b])
			free_save(card, &mine.of[replace[b]]);
	for (b = 1; b < MCD_JOIN_BLOCKS; b++)
		if (take[b])
			when[copy_save(card, other, &theirs.of[b])] = other_time;
	return result;
}
