/* ws_file_test.c -- Gamecube/ws_file.c (the atomic replace of settings.ini and players.ini) on the PC.
 *   clang tests/ws_file_test.c Gamecube/ws_file.c -o .runs/ws_file_test.exe && .runs/ws_file_test.exe .runs
 * The argument is a scratch folder; exit status = failed checks. */
#include "../Gamecube/ws_file.h"

#include <stdio.h>
#include <string.h>

static int failed;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failed++; } } while (0)

static int read_all(const char *path, char *buf, size_t size)
{
	FILE *f = fopen(path, "rb");
	size_t n;

	if (!f)
		return -1;
	n = fread(buf, 1, size - 1, f);
	buf[n] = 0;
	fclose(f);
	return (int)n;
}

static int exists(const char *path)
{
	FILE *f = fopen(path, "rb");

	if (f)
		fclose(f);
	return f != NULL;
}

int main(int argc, char **argv)
{
	char path[512], tmp[520], small[8], buf[256];
	FILE *f;

	snprintf(path, sizeof path, "%s/ws_file_test.ini", argc > 1 ? argv[1] : ".");
	remove(path);

	/* a new file */
	f = ws_atomic_open(path, tmp, sizeof tmp);
	CHECK(f != NULL);
	CHECK(!strcmp(tmp + strlen(path), ".tmp"));
	fprintf(f, "a = 1\n");
	CHECK(!exists(path));                       /* nothing in place until the commit */
	CHECK(ws_atomic_commit(f, tmp, path) == 0);
	CHECK(read_all(path, buf, sizeof buf) > 0 && !strcmp(buf, "a = 1\n"));
	CHECK(!exists(tmp));

	/* a replace: rename does not replace on FAT (nor on Windows), so the old file must go first */
	f = ws_atomic_open(path, tmp, sizeof tmp);
	CHECK(f != NULL);
	fprintf(f, "b = 2\n");
	CHECK(read_all(path, buf, sizeof buf) > 0 && !strcmp(buf, "a = 1\n"));   /* the old file, until the commit */
	CHECK(ws_atomic_commit(f, tmp, path) == 0);
	CHECK(read_all(path, buf, sizeof buf) > 0 && !strcmp(buf, "b = 2\n"));
	CHECK(!exists(tmp));

	/* a write that failed: the old file stays, the temp goes */
	f = ws_atomic_open(path, tmp, sizeof tmp);
	CHECK(f != NULL);
	fprintf(f, "half");
	(void)fgetc(f);   /* reading a write-only stream sets its error flag, like a full card */
	if (!ferror(f)) {   /* not in every C library: hand the commit a read-only stream with a failed write */
		fclose(f);
		f = fopen(tmp, "rb");
		CHECK(f != NULL);
		(void)fputc('x', f);
	}
	if (f && ferror(f)) {
		CHECK(ws_atomic_commit(f, tmp, path) == -1);
		CHECK(read_all(path, buf, sizeof buf) > 0 && !strcmp(buf, "b = 2\n"));
		CHECK(!exists(tmp));
	} else {
		printf("note: this C library sets no error on a read of a write-only stream; failed-write case not run\n");
		fclose(f);
		remove(tmp);
	}

	/* a temp name that does not fit: nothing opened, nothing touched */
	CHECK(ws_atomic_open(path, small, sizeof small) == NULL);
	CHECK(read_all(path, buf, sizeof buf) > 0 && !strcmp(buf, "b = 2\n"));

	/* a folder that does not exist: NULL */
	snprintf(buf, sizeof buf, "%s/no_such_folder/x.ini", argc > 1 ? argv[1] : ".");
	CHECK(ws_atomic_open(buf, tmp, sizeof tmp) == NULL);

	/* recover: only the tmp (a cut between the commit's remove and rename) -> it becomes path */
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	remove(path);
	f = fopen(tmp, "wb");
	CHECK(f != NULL);
	if (f) {
		fprintf(f, "c = 3\n");
		fclose(f);
	}
	CHECK(ws_atomic_recover(path) == 1);
	CHECK(read_all(path, buf, sizeof buf) > 0 && !strcmp(buf, "c = 3\n"));
	CHECK(!exists(tmp));

	/* recover: both (a save that never committed) -> path is kept, the tmp is left alone */
	f = fopen(tmp, "wb");
	CHECK(f != NULL);
	if (f) {
		fprintf(f, "ha");
		fclose(f);
	}
	CHECK(ws_atomic_recover(path) == 0);
	CHECK(read_all(path, buf, sizeof buf) > 0 && !strcmp(buf, "c = 3\n"));
	CHECK(read_all(tmp, buf, sizeof buf) > 0 && !strcmp(buf, "ha"));
	/* ... and the next save still goes over it */
	f = ws_atomic_open(path, tmp, sizeof tmp);
	CHECK(f != NULL);
	if (f) {
		fprintf(f, "d = 4\n");
		CHECK(ws_atomic_commit(f, tmp, path) == 0);
	}
	CHECK(read_all(path, buf, sizeof buf) > 0 && !strcmp(buf, "d = 4\n"));
	CHECK(!exists(tmp));

	/* recover: neither -> nothing is made */
	remove(path);
	CHECK(ws_atomic_recover(path) == 0);
	CHECK(!exists(path) && !exists(tmp));

	remove(path);
	printf("%s: %d failed\n", __FILE__, failed);
	return failed;
}
