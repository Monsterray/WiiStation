/* mcd_writer_test.c -- src/core/mcd_writer.c on the PC, writing real files through src/wii/ws_file.c.
 *   clang tests/mcd_writer_test.c -o t && ./t SCRATCH_FOLDER
 * Its thread is not there: a save writes at once, and write_one() is one turn of the thread's loop. The clock
 * is mcd_writer_test_ms. The file write can fail, be cut off in the middle, or have the game change the card
 * while it runs; a read can fail a number of times, and the device can fail to say whether a file is there. */
#include <stdio.h>
#include <sys/stat.h>
static size_t test_read(void *dst, size_t size, size_t n, FILE *f);
static int test_stat(const char *path, struct stat *st);
static int test_write(const char *path, const void *buf, size_t len);
#define stat(path, st) test_stat(path, st)
#include "../src/wii/ws_file.c"
#define ws_file_write_atomic test_write
#define fread test_read
#include "../src/core/mcd_writer.c"
#undef stat
#undef fread
#undef ws_file_write_atomic

static int failed;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failed++; } } while (0)

static char card1[MCD_SIZE], card2[MCD_SIZE], got[MCD_HEADER_MAX + MCD_SIZE + 1];
static char name1[300], name2[300], tmp1[310];

static enum { WORKS, FAILS, CUT, GAME_WRITES } mode;
static const char *fail_only;       /* FAILS: this file only */
static int writes;                  /* calls so far */

/* The first half of the card is one thing, the second half another: a mix of two states shows */
static void set(char *card, char v)  { memset(card, v, MCD_SIZE); }
static int is(const char *p, char v) { for (int i = 0; i < MCD_SIZE; i++) if (p[i] != v) return 0; return 1; }

static long load(const char *name)
{
	FILE *f = fopen(name, "rb");
	long n;
	if (!f)
		return -1;
	n = (long)fread(got, 1, sizeof got, f);
	fclose(f);
	return n;
}
static int file_is(const char *name, char v) { return load(name) == MCD_SIZE && is(got, v); }

static int test_write(const char *path, const void *buf, size_t len)
{
	char tmp[310];
	FILE *f;

	writes++;
	if (mode == FAILS && (!fail_only || !strcmp(path, fail_only)))
		return -1;
	if (mode != CUT && mode != GAME_WRITES)
		return ws_file_write_atomic(path, buf, len);
	f = ws_atomic_open(path, tmp, sizeof tmp);
	fwrite(buf, 1, len / 2, f);
	if (mode == CUT) {              /* the power goes: half a temp file, and no commit */
		fclose(f);
		return -1;
	}
	mode = WORKS;                   /* the game saves again while the file is half written */
	set(card1, 'B');
	mcd_writer_save(1, name1, card1);
	fwrite((const char *)buf + len / 2, 1, len - len / 2, f);
	CHECK(ws_atomic_commit(f, tmp, path) == 0);
	CHECK(file_is(path, 'A'));      /* the card as it was when the write began, not half of each */
	return 0;
}

static void changed_during_write(void)
{
	set(card1, 'A');
	mode = GAME_WRITES;
	writes = 0;
	mcd_writer_save(1, name1, card1);
	CHECK(writes == 2 && file_is(name1, 'B'));   /* and once more for the change */
	CHECK(mcd_writer_flush() == 0 && writes == 2);
}

static void failing_writes(void)
{
	mode = FAILS;
	fail_only = name1;
	writes = 0;
	mcd_writer_test_ms = 1000;
	set(card1, 'C');
	set(card2, 'c');
	mcd_writer_save(1, name1, card1);
	CHECK(mcd_writer_unsaved() == 1 && mcd_writer_failed == 1 && writes == 1);
	CHECK(file_is(name1, 'B'));                  /* the old file */
	mcd_writer_told(1);

	/* A save of the failing card waits for the retry; the other card's save does not */
	mcd_writer_save(1, name1, card1);
	CHECK(writes == 1);
	mcd_writer_save(2, name2, card2);
	CHECK(writes == 2 && file_is(name2, 'c') && mcd_writer_unsaved() == 1);

	/* The retries: after 10 s, 20 s more, ... at most 160 s; the player is not told again */
	for (unsigned wait = MCDW_RETRY_MS, i = 0; i < 7; i++, wait = wait < MCDW_RETRY_MAX_MS ? wait * 2 : wait) {
		mcd_writer_test_ms += wait - 1;
		CHECK(!write_one());
		mcd_writer_test_ms += 1;
		CHECK(write_one() && !write_one());
	}
	CHECK(writes == 9 && mcd_writer_failed == 0);

	/* The flush tries once and comes back; then nothing is tried until the next save */
	CHECK(mcd_writer_flush() == 1 && writes == 10);
	mcd_writer_test_ms += 1000 * 1000;
	CHECK(!write_one());
	mcd_writer_save(1, name1, card1);
	CHECK(writes == 11 && mcd_writer_failed == 0);

	/* The device is back: the save is there after all, and the next failure is a new one */
	mode = WORKS;
	CHECK(mcd_writer_flush() == 0 && file_is(name1, 'C'));
	mode = FAILS;
	mcd_writer_save(1, name1, card1);
	CHECK(mcd_writer_failed == 1);

	/* Another card is loaded into the slot: its contents must not go into this file */
	mcd_writer_forget(1);
	mode = WORKS;
	set(card1, 'X');
	CHECK(mcd_writer_failed == 0 && mcd_writer_flush() == 0 && file_is(name1, 'C'));
}

/* A power cut in the middle of a write, from both states a file can be in: whole under its name, or (the write
 * before it was cut between the remove and the rename) whole under the temp name only. */
static void cut_off(void)
{
	for (int only_tmp = 0; only_tmp < 2; only_tmp++) {
		mode = WORKS;
		set(card1, 'D');
		mcd_writer_save(1, name1, card1);
		if (only_tmp)
			CHECK(rename(name1, tmp1) == 0);
		mode = CUT;
		set(card1, 'E');
		mcd_writer_save(1, name1, card1);
		mcd_writer_forget(1);
		ws_atomic_recover(name1);        /* the next start: every card read begins with this */
		CHECK(file_is(name1, 'D'));
	}
}

/* A card file with a header keeps it, also when only its temp name is there */
static void header_kept(void)
{
	static char file[64 + MCD_SIZE];
	FILE *f = fopen(tmp1, "wb");

	memset(file, 'h', 64);
	fwrite(file, 1, sizeof file, f);
	fclose(f);
	remove(name1);
	mode = WORKS;
	set(card1, 'F');
	mcd_writer_save(1, name1, card1);
	CHECK(load(name1) == 64 + MCD_SIZE && got[0] == 'h' && got[63] == 'h' && is(got + 64, 'F'));
}

static int bad_reads;               /* so many reads end early, then they work again */
static const char *bad_stat;        /* the device cannot say whether this file is there */

static size_t test_read(void *dst, size_t size, size_t n, FILE *f)
{
	return fread(dst, size, bad_reads && bad_reads-- ? n / 2 : n, f);
}
static int test_stat(const char *path, struct stat *st)
{
	if (bad_stat && !strcmp(path, bad_stat)) {
		errno = EIO;
		return -1;
	}
	return stat(path, st);
}

static void make_file(const char *name, long size)
{
	FILE *f = fopen(name, "wb");
	for (long i = 0; i < size; i++)
		fputc(i < size - MCD_SIZE ? 'h' : 'G', f);
	fclose(f);
}

/* What mcd_file_read says of a card file, and that it never changes one */
static void reading(void)
{
	static const long good[] = { MCD_SIZE, MCD_SIZE + 64, MCD_SIZE + 3904 }, bad[] = { 0, 4, MCD_SIZE - 1, MCD_SIZE + 1 };

	for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++) {
		make_file(name1, good[i]);
		CHECK(mcd_file_read(name1, card1) == MCD_FILE_READ && is(card1, 'G'));
	}
	for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		make_file(name1, bad[i]);
		CHECK(mcd_file_read(name1, card1) == MCD_FILE_UNREADABLE && load(name1) == bad[i]);
	}

	/* A hiccup of the device is read again; one that stays is not "no such file" */
	make_file(name1, MCD_SIZE);
	bad_reads = MCD_READ_TRIES - 1;
	CHECK(mcd_file_read(name1, card1) == MCD_FILE_READ && is(card1, 'G'));
	bad_reads = MCD_READ_TRIES;
	CHECK(mcd_file_read(name1, card1) == MCD_FILE_UNREADABLE && bad_reads == 0);
	bad_stat = name1;
	CHECK(mcd_file_read(name1, card1) == MCD_FILE_UNREADABLE);
	bad_stat = NULL;

	/* Only its temp name is there: that is the card, also when the device cannot say so. Neither: no card yet. */
	CHECK(rename(name1, tmp1) == 0);
	bad_stat = tmp1;
	CHECK(mcd_file_read(name1, card1) == MCD_FILE_UNREADABLE);
	bad_stat = NULL;
	CHECK(mcd_file_read(name1, card1) == MCD_FILE_READ && file_is(name1, 'G'));
	remove(name1);
	CHECK(mcd_file_read(name1, card1) == MCD_FILE_NONE && load(name1) == -1);
}

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : ".";

	snprintf(name1, sizeof name1, "%s/one.mcd", dir);
	snprintf(name2, sizeof name2, "%s/two.mcd", dir);
	snprintf(tmp1, sizeof tmp1, "%s.tmp", name1);
	changed_during_write();
	failing_writes();
	cut_off();
	header_kept();
	reading();
	remove(name1);
	remove(name2);
	remove(tmp1);
	printf("mcd_writer: %d failed\n", failed);
	return failed != 0;
}
