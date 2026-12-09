/**
 * WiiStation - shot_pack.c
 *
 * The thumbnail pack of one game's screenshots (the format is in shot_pack.h). Plain C on stdio and readdir:
 * screenshot.c runs it on the Wii, tests/shot_pack_test.c on the host.
 **/

#include <stdio.h>
#include <string.h>
#include <strings.h>   /* strncasecmp, strcasecmp */
#include <dirent.h>
#include "shot_pack.h"

#define FNV0 2166136261u
#define FNVP 16777619u
#define ENTRY0 16u     /* the first entry's offset */

static unsigned rd16(const unsigned char *b) { return (unsigned)b[0] << 8 | b[1]; }
static unsigned rd32(const unsigned char *b) { return (unsigned)b[0] << 24 | (unsigned)b[1] << 16 | (unsigned)b[2] << 8 | b[3]; }
static void wr16(unsigned char *b, unsigned v) { b[0] = (unsigned char)(v >> 8); b[1] = (unsigned char)v; }
static void wr32(unsigned char *b, unsigned v) { wr16(b, v >> 16); wr16(b + 2, v & 0xFFFF); }

static unsigned fnv(unsigned h, const unsigned char *b, size_t n)
{
	while (n--) {
		h ^= *b++;
		h *= FNVP;
	}
	return h;
}

unsigned shot_pack_sum(const unsigned char *rgb)
{
	unsigned h = FNV0, i;
	for (i = 0; i < SHOT_PACK_REC; i += 4) {   /* a word at a time: a page's 12 records are about 3 ms on the Wii */
		h ^= rd32(rgb + i);
		h *= FNVP;
	}
	return h;
}

void shot_pack_init(ShotPack *p)
{
	p->count = p->nrec = 0;
	p->next = 1;
	p->dirty = 1;
}

static unsigned head_check(const unsigned char *head, unsigned count)
{
	return fnv(fnv(FNV0, head, 12), head + ENTRY0, (size_t)count * 8);
}

int shot_pack_parse(ShotPack *p, const unsigned char *head, long filesize)
{
	unsigned char used[(SHOT_PACK_MAX + 7) / 8];
	unsigned i, count, nrec, next;
	unsigned long whole;

	shot_pack_init(p);
	if (filesize < (long)SHOT_PACK_HEAD || memcmp(head, "WSTP", 4) || head[4] != 1 || head[5])
		return 0;
	count = rd16(head + 6);
	next = rd16(head + 8);
	nrec = rd16(head + 10);
	if (count > SHOT_PACK_MAX || nrec > SHOT_PACK_MAX || !next || rd32(head + 12) != head_check(head, count))
		return 0;
	memset(used, 0, sizeof used);
	for (i = 0; i < count; i++) {
		const unsigned char *e = head + ENTRY0 + i * 8;
		unsigned num = rd16(e), rec = rd16(e + 2);
		if (!num || num > SHOT_PACK_NUM_MAX || num >= next || (i && num <= p->num[i - 1]))
			goto bad;
		if (rec != SHOT_PACK_NOREC) {
			if (rec >= nrec || (used[rec >> 3] & (1u << (rec & 7))))
				goto bad;
			used[rec >> 3] |= (unsigned char)(1u << (rec & 7));
		}
		p->num[i] = (unsigned short)num;
		p->rec[i] = (unsigned short)rec;
		p->sum[i] = rd32(e + 4);
	}
	p->count = count;
	p->next = next;
	p->nrec = nrec;
	p->dirty = 0;
	whole = (unsigned long)(filesize - (long)SHOT_PACK_HEAD) / SHOT_PACK_REC;
	if (whole < nrec) {   /* cut short: the records that are whole stay, the others are made again */
		for (i = 0; i < count; i++)
			if (p->rec[i] != SHOT_PACK_NOREC && p->rec[i] >= whole)
				p->rec[i] = SHOT_PACK_NOREC;
		p->nrec = (unsigned)whole;
		p->dirty = 1;
	}
	return 1;
bad:
	shot_pack_init(p);
	return 0;
}

void shot_pack_format(const ShotPack *p, unsigned char *head)
{
	unsigned i;
	memset(head, 0, SHOT_PACK_HEAD);
	memcpy(head, "WSTP", 4);
	head[4] = 1;
	wr16(head + 6, p->count);
	wr16(head + 8, p->next);
	wr16(head + 10, p->nrec);
	for (i = 0; i < p->count; i++) {
		unsigned char *e = head + ENTRY0 + i * 8;
		wr16(e, p->num[i]);
		wr16(e + 2, p->rec[i]);
		wr32(e + 4, p->sum[i]);
	}
	wr32(head + 12, head_check(head, p->count));
}

/* the first entry whose number is num or higher */
static unsigned lower(const ShotPack *p, unsigned num)
{
	unsigned lo = 0, hi = p->count;
	while (lo < hi) {
		unsigned mid = (lo + hi) / 2;
		if (p->num[mid] < num)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

int shot_pack_find(const ShotPack *p, unsigned num)
{
	unsigned i = lower(p, num);
	return i < p->count && p->num[i] == num ? (int)i : -1;
}

static void drop(ShotPack *p, unsigned i)
{
	unsigned k = p->count - i - 1;
	memmove(p->num + i, p->num + i + 1, k * sizeof p->num[0]);
	memmove(p->rec + i, p->rec + i + 1, k * sizeof p->rec[0]);
	memmove(p->sum + i, p->sum + i + 1, k * sizeof p->sum[0]);
	p->count--;
	p->dirty = 1;
}

int shot_pack_add(ShotPack *p, unsigned num)
{
	unsigned i, k;
	if (!num || num > SHOT_PACK_NUM_MAX)
		return -1;
	i = lower(p, num);
	if (i < p->count && p->num[i] == num)
		return (int)i;
	if (p->count >= SHOT_PACK_MAX) {   /* full: the oldest goes when num is newer */
		if (num < p->num[0])
			return -1;
		drop(p, 0);
		i--;
	}
	k = p->count - i;
	memmove(p->num + i + 1, p->num + i, k * sizeof p->num[0]);
	memmove(p->rec + i + 1, p->rec + i, k * sizeof p->rec[0]);
	memmove(p->sum + i + 1, p->sum + i, k * sizeof p->sum[0]);
	p->num[i] = (unsigned short)num;
	p->rec[i] = (unsigned short)SHOT_PACK_NOREC;
	p->sum[i] = 0;
	p->count++;
	if (num >= p->next)
		p->next = num + 1;
	p->dirty = 1;
	return (int)i;
}

int shot_pack_remove(ShotPack *p, unsigned num)
{
	int i = shot_pack_find(p, num);
	if (i < 0)
		return 0;
	drop(p, (unsigned)i);
	return 1;
}

int shot_pack_alloc(ShotPack *p, int i)
{
	unsigned char used[(SHOT_PACK_MAX + 7) / 8];
	unsigned k, r;
	if (i < 0 || (unsigned)i >= p->count)
		return -1;
	memset(used, 0, sizeof used);
	for (k = 0; k < p->count; k++)
		if (p->rec[k] != SHOT_PACK_NOREC && (int)k != i)
			used[p->rec[k] >> 3] |= (unsigned char)(1u << (p->rec[k] & 7));
	for (r = 0; r < p->nrec && (used[r >> 3] & (1u << (r & 7))); r++)
		;
	if (r >= SHOT_PACK_MAX)
		return -1;
	if (r == p->nrec)
		p->nrec++;
	p->rec[i] = (unsigned short)r;
	p->dirty = 1;
	return (int)r;
}

unsigned shot_name_num(const char *name, const char *id)
{
	size_t l = strlen(id);
	unsigned long n = 0;
	const char *s;
	if (!l || strncasecmp(name, id, l) || name[l] != '_')
		return 0;
	s = name + l + 1;
	if (*s < '1' || *s > '9')   /* no leading zero: the name must be the one screenshot_save makes */
		return 0;
	for (; *s >= '0' && *s <= '9'; s++)
		if ((n = n * 10 + (unsigned)(*s - '0')) > SHOT_PACK_NUM_MAX)
			return 0;
	return strcasecmp(s, ".png") ? 0 : (unsigned)n;
}

int shot_pack_newest(const ShotPack *p, unsigned short *nums, int max)
{
	int n = 0;
	unsigned i = p->count;
	while (i > 0 && n < max)
		nums[n++] = p->num[--i];
	return n;
}

int shot_pack_open(ShotPackFile *pf, const char *path)
{
	long size;
	shot_pack_init(&pf->p);
	if ((pf->f = fopen(path, "r+b")) == NULL)
		return 0;
	setvbuf(pf->f, NULL, _IONBF, 0);   /* each read and write straight to the card, the records in one piece */
	if (fread(pf->head, 1, SHOT_PACK_HEAD, pf->f) != SHOT_PACK_HEAD || fseek(pf->f, 0, SEEK_END) ||
	    (size = ftell(pf->f)) < 0 || !shot_pack_parse(&pf->p, pf->head, size)) {
		fclose(pf->f);
		pf->f = NULL;
		shot_pack_init(&pf->p);
		return 0;
	}
	return 1;
}

int shot_pack_create(ShotPackFile *pf, const char *path)
{
	unsigned i;
	if (pf->f)
		fclose(pf->f);
	if ((pf->f = fopen(path, "w+b")) == NULL)
		return -1;
	setvbuf(pf->f, NULL, _IONBF, 0);
	for (i = 0; i < pf->p.count; i++)
		pf->p.rec[i] = (unsigned short)SHOT_PACK_NOREC;
	pf->p.nrec = 0;
	shot_pack_format(&pf->p, pf->head);
	if (fwrite(pf->head, 1, SHOT_PACK_HEAD, pf->f) != SHOT_PACK_HEAD) {
		fclose(pf->f);
		pf->f = NULL;
		remove(path);
		return -1;
	}
	pf->p.dirty = 0;
	return 0;
}

int shot_pack_scan(ShotPackFile *pf, const char *dir, const char *id)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	int found = 0;
	unsigned n, i;
	if (!d)
		return -1;
	memset(pf->seen, 0, sizeof pf->seen);
	while ((e = readdir(d)) != NULL)
		if ((n = shot_name_num(e->d_name, id)) != 0 && !(pf->seen[n >> 3] & (1u << (n & 7)))) {
			pf->seen[n >> 3] |= (unsigned char)(1u << (n & 7));
			found++;
		}
	closedir(d);
	for (i = pf->p.count; i-- > 0;)   /* listed, but the PNG is gone: its record slot is free */
		if (!(pf->seen[pf->p.num[i] >> 3] & (1u << (pf->p.num[i] & 7))))
			drop(&pf->p, i);
	for (i = 0; i < sizeof pf->seen; i++)
		if (pf->seen[i])
			for (n = 0; n < 8; n++)
				if (pf->seen[i] & (1u << n))
					shot_pack_add(&pf->p, i * 8 + n);
	return found;
}

int shot_pack_read(ShotPackFile *pf, const unsigned short *nums, int n, unsigned char *buf, unsigned char **pic)
{
	int ent[SHOT_PACK_PAGE], tile[SHOT_PACK_PAGE], k = 0, a, b, i, used = 0, got = 0;
	for (i = 0; i < n; i++) {
		int e = shot_pack_find(&pf->p, nums[i]);
		pic[i] = NULL;
		if (pf->f && k < (int)SHOT_PACK_PAGE && e >= 0 && pf->p.rec[e] != SHOT_PACK_NOREC) {
			int j = k++;   /* insertion by record slot */
			while (j > 0 && pf->p.rec[ent[j - 1]] > pf->p.rec[e]) {
				ent[j] = ent[j - 1];
				tile[j] = tile[j - 1];
				j--;
			}
			ent[j] = e;
			tile[j] = i;
		}
	}
	for (a = 0; a < k; a = b) {   /* each run of consecutive slots in one read */
		unsigned char *dst = buf + (size_t)used * SHOT_PACK_REC;
		size_t len;
		int ok;
		for (b = a + 1; b < k && pf->p.rec[ent[b]] == pf->p.rec[ent[b - 1]] + 1; b++)
			;
		len = (size_t)(b - a) * SHOT_PACK_REC;
		ok = fseek(pf->f, (long)(SHOT_PACK_HEAD + (unsigned long)pf->p.rec[ent[a]] * SHOT_PACK_REC), SEEK_SET) == 0 &&
		     fread(dst, 1, len, pf->f) == len;
		for (i = a; i < b; i++) {
			unsigned char *rgb = dst + (size_t)(i - a) * SHOT_PACK_REC;
			if (ok && shot_pack_sum(rgb) == pf->p.sum[ent[i]]) {
				pic[tile[i]] = rgb;
				got++;
			} else {   /* damaged or not written: made again from the PNG */
				pf->p.rec[ent[i]] = (unsigned short)SHOT_PACK_NOREC;
				pf->p.dirty = 1;
			}
		}
		used += b - a;
	}
	return got;
}

int shot_pack_put(ShotPackFile *pf, unsigned num, const unsigned char *rgb)
{
	int i, r;
	if (!pf->f || (i = shot_pack_add(&pf->p, num)) < 0)
		return -1;
	r = pf->p.rec[i] != SHOT_PACK_NOREC ? pf->p.rec[i] : shot_pack_alloc(&pf->p, i);
	if (r < 0)
		return -1;
	if (fseek(pf->f, (long)(SHOT_PACK_HEAD + (unsigned long)r * SHOT_PACK_REC), SEEK_SET) ||
	    fwrite(rgb, 1, SHOT_PACK_REC, pf->f) != SHOT_PACK_REC) {
		pf->p.rec[i] = (unsigned short)SHOT_PACK_NOREC;
		pf->p.dirty = 1;
		return -1;
	}
	pf->p.sum[i] = shot_pack_sum(rgb);
	pf->p.dirty = 1;
	return 0;
}

int shot_pack_close(ShotPackFile *pf)
{
	int ok = 1;
	if (!pf->f)
		return 0;
	if (pf->p.dirty) {   /* the sectors the entries use; the rest of the header is not read */
		size_t len = (ENTRY0 + (size_t)pf->p.count * 8 + 511) & ~(size_t)511;
		shot_pack_format(&pf->p, pf->head);
		ok = fseek(pf->f, 0, SEEK_SET) == 0 && fwrite(pf->head, 1, len, pf->f) == len;
		if (ok)
			pf->p.dirty = 0;
	}
	ok = (fclose(pf->f) == 0) && ok;
	pf->f = NULL;
	return ok ? 0 : -1;
}
