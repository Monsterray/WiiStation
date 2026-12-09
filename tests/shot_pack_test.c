/* shot_pack_test.c -- src/wii/shot_pack.c on the PC: the screenshot thumbnail pack (MENU_PLAN 3.4). The names it
 * takes, the index (add, order, eviction when full, remove, record slot reuse), the header (round trip, every way it
 * is refused), a file cut short, a damaged record, and the folder listing that makes and refreshes the index.
 *   clang -Itests/host/shim tests/shot_pack_test.c src/wii/shot_pack.c -o .runs/shot_pack_test.exe && .runs/shot_pack_test.exe .runs
 * The argument is a scratch folder; exit status = failed checks. */
#include "../src/wii/shot_pack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failed++; } } while (0)

static char dir[512];
static const char *ID = "SLUS00001";

static void path_of(char *out, size_t n, const char *name) { snprintf(out, n, "%s/%s", dir, name); }

static void touch(const char *name)
{
	char p[600];
	FILE *f;
	path_of(p, sizeof p, name);
	if ((f = fopen(p, "wb")) != NULL)
		fclose(f);
}

static void rm(const char *name)
{
	char p[600];
	path_of(p, sizeof p, name);
	remove(p);
}

static long file_size(const char *p)
{
	FILE *f = fopen(p, "rb");
	long n;
	if (!f)
		return -1;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fclose(f);
	return n;
}

/* the first len bytes of the file at p stay, the rest goes */
static void cut(const char *p, long len)
{
	FILE *f = fopen(p, "rb");
	unsigned char *b = malloc((size_t)len);
	size_t got = f && b ? fread(b, 1, (size_t)len, f) : 0;
	if (f)
		fclose(f);
	if ((f = fopen(p, "wb")) != NULL) {
		fwrite(b, 1, got, f);
		fclose(f);
	}
	free(b);
}

static void poke(const char *p, long at, unsigned char v)
{
	FILE *f = fopen(p, "r+b");
	if (!f)
		return;
	fseek(f, at, SEEK_SET);
	fputc(v, f);
	fclose(f);
}

static void fill(unsigned char *rgb, unsigned seed)
{
	unsigned i;
	for (i = 0; i < SHOT_PACK_REC; i++)
		rgb[i] = (unsigned char)((i * 7 + seed * 31) ^ (i >> 9));
}

static void test_names(void)
{
	CHECK(shot_name_num("SLUS00001_13.png", ID) == 13);
	CHECK(shot_name_num("slus00001_13.PNG", ID) == 13);
	CHECK(shot_name_num("SLUS00001_1.png", ID) == 1);
	CHECK(shot_name_num("SLUS00001_65534.png", ID) == 65534);
	CHECK(shot_name_num("SLUS00001_65535.png", ID) == 0);
	CHECK(shot_name_num("SLUS00001_013.png", ID) == 0);   /* not a name screenshot_save makes */
	CHECK(shot_name_num("SLUS00001_0.png", ID) == 0);
	CHECK(shot_name_num("SLUS00001_.png", ID) == 0);
	CHECK(shot_name_num("SLUS00001_3.png.bak", ID) == 0);
	CHECK(shot_name_num("SLUS00001_3.jpg", ID) == 0);
	CHECK(shot_name_num("SLUS000012_3.png", ID) == 0);
	CHECK(shot_name_num("SLUS00002_3.png", ID) == 0);
	CHECK(shot_name_num("SLUS00001_3", ID) == 0);
	CHECK(shot_name_num("SLUS00001.pak", ID) == 0);
}

static void test_index(ShotPack *p)
{
	unsigned short nums[8];
	shot_pack_init(p);
	CHECK(p->count == 0 && p->next == 1);
	CHECK(shot_pack_add(p, 5) == 0);
	CHECK(shot_pack_add(p, 3) == 0);
	CHECK(shot_pack_add(p, 9) == 2);
	CHECK(shot_pack_add(p, 5) == 1);   /* already there: the same entry */
	CHECK(p->count == 3 && p->num[0] == 3 && p->num[1] == 5 && p->num[2] == 9);
	CHECK(p->next == 10);
	CHECK(shot_pack_add(p, 0) == -1 && shot_pack_add(p, 65535) == -1);
	CHECK(shot_pack_find(p, 9) == 2 && shot_pack_find(p, 4) == -1);
	CHECK(shot_pack_newest(p, nums, 2) == 2 && nums[0] == 9 && nums[1] == 5);
	CHECK(shot_pack_alloc(p, 0) == 0 && shot_pack_alloc(p, 1) == 1 && shot_pack_alloc(p, 2) == 2 && p->nrec == 3);
	CHECK(shot_pack_remove(p, 5) == 1 && shot_pack_remove(p, 5) == 0);
	CHECK(p->count == 2 && p->next == 10);   /* a number is never given out twice */
	CHECK(shot_pack_add(p, 4) == 1);
	CHECK(shot_pack_alloc(p, 1) == 1 && p->nrec == 3);   /* the slot 5 had is reused */
	CHECK(shot_pack_alloc(p, 1) == 1);   /* asked again: the same slot, not a new one */
	CHECK(p->next == 10);

	shot_pack_init(p);   /* full: the oldest makes room for a newer one, never for an older one */
	{
		unsigned n;
		for (n = 1; n <= SHOT_PACK_MAX; n++)
			shot_pack_add(p, n * 2);
		CHECK(p->count == SHOT_PACK_MAX);
		CHECK(shot_pack_add(p, 1) == -1);
		CHECK(shot_pack_add(p, 3) >= 0 && p->count == SHOT_PACK_MAX && p->num[0] == 3);
		CHECK(shot_pack_add(p, 5000) == (int)SHOT_PACK_MAX - 1 && p->num[0] == 4 && p->next == 5001);
	}
}

static void test_header(ShotPack *p, ShotPack *q, unsigned char *head)
{
	const long whole3 = (long)SHOT_PACK_HEAD + 3L * SHOT_PACK_REC;
	shot_pack_init(p);
	shot_pack_add(p, 2);
	shot_pack_add(p, 7);
	shot_pack_add(p, 11);
	shot_pack_alloc(p, 0);
	shot_pack_alloc(p, 2);
	shot_pack_alloc(p, 1);
	p->sum[0] = 0x12345678u;
	p->sum[2] = 0xdeadbeefu;
	shot_pack_format(p, head);
	CHECK(memcmp(head, "WSTP", 4) == 0);
	CHECK(shot_pack_parse(q, head, whole3) == 1 && !q->dirty);
	CHECK(q->count == 3 && q->next == 12 && q->nrec == 3);
	CHECK(q->num[0] == 2 && q->num[1] == 7 && q->num[2] == 11);
	CHECK(q->rec[0] == 0 && q->rec[1] == 2 && q->rec[2] == 1);
	CHECK(q->sum[0] == 0x12345678u && q->sum[2] == 0xdeadbeefu);

	CHECK(shot_pack_parse(q, head, SHOT_PACK_HEAD - 1) == 0);   /* shorter than the header */
	head[0] = 'X';
	CHECK(shot_pack_parse(q, head, whole3) == 0 && q->count == 0 && q->next == 1);
	head[0] = 'W';
	head[4] = 2;
	CHECK(shot_pack_parse(q, head, whole3) == 0);   /* a version this build does not know */
	head[4] = 1;
	head[16 + 9] ^= 1;   /* a bit of the second entry: the check */
	CHECK(shot_pack_parse(q, head, whole3) == 0);
	head[16 + 9] ^= 1;
	CHECK(shot_pack_parse(q, head, whole3) == 1);

	/* well-formed checks around a bad index: each is refused */
	p->num[1] = 2;   /* not ascending */
	shot_pack_format(p, head);
	CHECK(shot_pack_parse(q, head, whole3) == 0);
	p->num[1] = 7;
	p->rec[1] = 0;   /* two entries on one slot */
	shot_pack_format(p, head);
	CHECK(shot_pack_parse(q, head, whole3) == 0);
	p->rec[1] = 3;   /* a slot past nrec */
	shot_pack_format(p, head);
	CHECK(shot_pack_parse(q, head, whole3) == 0);
	p->rec[1] = 2;
	p->next = 11;   /* next not past the highest number */
	shot_pack_format(p, head);
	CHECK(shot_pack_parse(q, head, whole3) == 0);
	p->next = 12;

	/* cut short: the records that are whole stay */
	shot_pack_format(p, head);
	CHECK(shot_pack_parse(q, head, (long)SHOT_PACK_HEAD + 2L * SHOT_PACK_REC + 100) == 1);
	CHECK(q->dirty && q->nrec == 2 && q->rec[0] == 0 && q->rec[1] == SHOT_PACK_NOREC && q->rec[2] == 1);
	CHECK(shot_pack_parse(q, head, SHOT_PACK_HEAD) == 1 && q->nrec == 0 && q->count == 3 &&
	      q->rec[0] == SHOT_PACK_NOREC && q->rec[2] == SHOT_PACK_NOREC);
}

static void test_file(ShotPackFile *pf, unsigned char *a, unsigned char *b, unsigned char *buf)
{
	char pak[600];
	unsigned short want[3] = { 8, 5, 7 };
	unsigned char *pic[3];
	long size;

	path_of(pak, sizeof pak, "SLUS00001.pak");
	touch("SLUS00001_1.png");
	touch("SLUS00001_2.png");
	touch("SLUS00001_5.png");
	touch("slus00001_7.png");
	touch("SLUS00002_3.png");   /* another game */
	touch("SLUS00001_3.txt");
	touch("SLUS00001_04.png");

	pf->f = NULL;
	CHECK(shot_pack_open(pf, pak) == 0 && pf->f == NULL);   /* none yet */
	CHECK(shot_pack_scan(pf, dir, ID) == 4);
	CHECK(pf->p.count == 4 && pf->p.num[0] == 1 && pf->p.num[3] == 7 && pf->p.next == 8);
	CHECK(shot_pack_create(pf, pak) == 0 && pf->f != NULL);
	CHECK(file_size(pak) == (long)SHOT_PACK_HEAD);
	fill(a, 1);
	fill(b, 2);
	CHECK(shot_pack_put(pf, 5, a) == 0);
	CHECK(shot_pack_put(pf, pf->p.next, b) == 0);   /* a new screenshot, number 8 */
	CHECK(pf->p.next == 9);
	CHECK(shot_pack_close(pf) == 0 && pf->f == NULL);
	CHECK(file_size(pak) == (long)SHOT_PACK_HEAD + 2L * SHOT_PACK_REC);

	CHECK(shot_pack_open(pf, pak) == 1);
	CHECK(pf->p.count == 5 && pf->p.next == 9 && pf->p.nrec == 2);
	CHECK(shot_pack_read(pf, want, 3, buf, pic) == 2);
	CHECK(pic[0] && memcmp(pic[0], b, SHOT_PACK_REC) == 0);
	CHECK(pic[1] && memcmp(pic[1], a, SHOT_PACK_REC) == 0);
	CHECK(pic[2] == NULL);   /* listed, no record yet */
	CHECK(pic[1] == buf && pic[0] == buf + SHOT_PACK_REC);   /* slots 0 and 1: one read, in slot order */
	CHECK(shot_pack_close(pf) == 0);

	/* a damaged record is not shown, and loses its slot */
	poke(pak, (long)SHOT_PACK_HEAD + SHOT_PACK_REC + 1000, (unsigned char)(b[1000] ^ 0x55));
	CHECK(shot_pack_open(pf, pak) == 1);
	CHECK(shot_pack_read(pf, want, 2, buf, pic) == 1 && pic[0] == NULL && pic[1] != NULL);
	CHECK(pf->p.rec[shot_pack_find(&pf->p, 8)] == SHOT_PACK_NOREC && pf->p.dirty);
	CHECK(shot_pack_put(pf, 8, b) == 0 && pf->p.rec[shot_pack_find(&pf->p, 8)] == 1);   /* made again: slot 1 free */
	CHECK(shot_pack_close(pf) == 0);
	CHECK(shot_pack_open(pf, pak) == 1);
	CHECK(shot_pack_read(pf, want, 1, buf, pic) == 1 && memcmp(pic[0], b, SHOT_PACK_REC) == 0);

	/* a deleted screenshot's slot is reused, the file does not grow */
	CHECK(shot_pack_remove(&pf->p, 5) == 1);
	fill(a, 3);
	CHECK(shot_pack_put(pf, 9, a) == 0 && pf->p.rec[shot_pack_find(&pf->p, 9)] == 0);
	CHECK(shot_pack_close(pf) == 0);
	size = file_size(pak);
	CHECK(size == (long)SHOT_PACK_HEAD + 2L * SHOT_PACK_REC);

	/* the folder listed again: a PNG gone, a PNG copied in by hand */
	rm("SLUS00001_1.png");
	touch("SLUS00001_20.png");
	CHECK(shot_pack_open(pf, pak) == 1);
	CHECK(shot_pack_scan(pf, dir, ID) == 4);   /* 2, 5, 7, 20 (8 and 9 have no PNG here) */
	CHECK(pf->p.count == 4 && shot_pack_find(&pf->p, 1) < 0 && shot_pack_find(&pf->p, 20) >= 0);
	CHECK(shot_pack_find(&pf->p, 9) < 0 && pf->p.next == 21);
	CHECK(shot_pack_close(pf) == 0);

	/* cut in the middle of the second record: the first stays, the header is fixed at the next close */
	touch("SLUS00001_8.png");
	touch("SLUS00001_9.png");
	CHECK(shot_pack_open(pf, pak) == 1);
	shot_pack_scan(pf, dir, ID);
	fill(a, 4);
	fill(b, 5);
	CHECK(shot_pack_put(pf, 9, a) == 0 && shot_pack_put(pf, 8, b) == 0);
	CHECK(pf->p.rec[shot_pack_find(&pf->p, 9)] == 0 && pf->p.rec[shot_pack_find(&pf->p, 8)] == 1);
	CHECK(shot_pack_close(pf) == 0);
	cut(pak, (long)SHOT_PACK_HEAD + SHOT_PACK_REC + 5000);
	CHECK(shot_pack_open(pf, pak) == 1 && pf->p.dirty && pf->p.nrec == 1);
	want[0] = 9;
	want[1] = 8;
	CHECK(shot_pack_read(pf, want, 2, buf, pic) == 1 && pic[0] && !pic[1] && memcmp(pic[0], a, SHOT_PACK_REC) == 0);
	CHECK(shot_pack_put(pf, 8, b) == 0 && pf->p.rec[shot_pack_find(&pf->p, 8)] == 1);
	CHECK(shot_pack_close(pf) == 0);
	CHECK(file_size(pak) == (long)SHOT_PACK_HEAD + 2L * SHOT_PACK_REC);
	CHECK(shot_pack_open(pf, pak) == 1 && !pf->p.dirty);
	CHECK(shot_pack_read(pf, want, 2, buf, pic) == 2 && memcmp(pic[1], b, SHOT_PACK_REC) == 0);
	CHECK(shot_pack_close(pf) == 0);

	/* not a pack at all: refused, and made again from the folder */
	cut(pak, 100);
	CHECK(shot_pack_open(pf, pak) == 0 && pf->f == NULL && pf->p.count == 0);
	poke(pak, 0, 'W');
	cut(pak, 0);
	CHECK(shot_pack_open(pf, pak) == 0);
	CHECK(shot_pack_scan(pf, dir, ID) == 6 && shot_pack_create(pf, pak) == 0);
	CHECK(pf->p.next == 21 && pf->p.nrec == 0);
	CHECK(shot_pack_close(pf) == 0);
	CHECK(shot_pack_open(pf, pak) == 1 && pf->p.count == 6);
	CHECK(shot_pack_close(pf) == 0);

	/* no folder: nothing changes */
	CHECK(shot_pack_scan(pf, "no/such/folder", ID) == -1);
}

int main(int argc, char **argv)
{
	ShotPackFile *pf = malloc(sizeof *pf);
	ShotPack *q = malloc(sizeof *q);
	unsigned char *a = malloc(SHOT_PACK_REC), *b = malloc(SHOT_PACK_REC), *buf = malloc(3 * SHOT_PACK_REC);
	if (argc < 2 || !pf || !q || !a || !b || !buf) {
		printf("usage: shot_pack_test SCRATCH_FOLDER\n");
		return 1;
	}
	snprintf(dir, sizeof dir, "%s", argv[1]);
	test_names();
	test_index(&pf->p);
	test_header(&pf->p, q, pf->head);
	test_file(pf, a, b, buf);
	printf("shot_pack: %d checks, %d failed\n", checks, failed);
	free(pf);
	free(q);
	free(a);
	free(b);
	free(buf);
	return failed;
}
