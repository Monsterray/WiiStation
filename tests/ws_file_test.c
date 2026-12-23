/* ws_file_test.c -- src/wii/ws_file.c on the PC: the atomic replace (settings.ini, players.ini, recent.ini,
 * the achievement files, memory cards), the whole-file read and mkdir -p.
 *   clang tests/ws_file_test.c src/wii/ws_file.c -o .runs/ws_file_test.exe && .runs/ws_file_test.exe .runs
 * The argument is a scratch folder; exit status = failed checks. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "../src/wii/ws_file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)   /* the Windows C library */
#endif
#ifdef _WIN32
#include <direct.h>
#define rmd(p) _rmdir(p)
#else
#include <unistd.h>
#define rmd(p) rmdir(p)
#endif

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

static int is_dir(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void put(const char *path, const char *text)
{
	FILE *f = fopen(path, "wb");

	CHECK(f != NULL);
	if (f) {
		fputs(text, f);
		fclose(f);
	}
}

static void test_read(const char *dir)
{
	char path[512];
	size_t len = 12345;
	char *b;

	snprintf(path, sizeof path, "%s/ws_file_read.bin", dir);
	put(path, "0123456789");                                       /* 10 bytes */
	b = ws_file_read(path, 11, 100, &len, 0);                      /* too small */
	CHECK(b == NULL && len == 12345);
	b = ws_file_read(path, 1, 9, &len, 0);                         /* too big */
	CHECK(b == NULL && len == 12345);
	b = ws_file_read(path, 10, 10, &len, 0);                       /* exact: min and max both included */
	CHECK(b != NULL && len == 10 && !memcmp(b, "0123456789", 10));
	free(b);
	b = ws_file_read(path, 1, 10, &len, WS_FILE_NUL | WS_FILE_MEM2);   /* text: a NUL after it, not counted */
	CHECK(b != NULL && len == 10 && !strcmp(b, "0123456789"));
	free(b);
	b = ws_file_read(path, 1, 10, NULL, 0);                         /* len is optional */
	CHECK(b != NULL);
	free(b);
	put(path, "");
	CHECK(ws_file_read(path, 0, 10, &len, 0) == NULL);              /* empty: never read, even with min 0 */
	remove(path);
	CHECK(ws_file_read(path, 1, 10, &len, 0) == NULL);              /* missing */

	/* a cut between the commit's remove and rename: only the tmp. Without WS_FILE_RECOVER nothing is read
	 * and nothing is renamed; with it the tmp becomes the file and is read. */
	snprintf(path, sizeof path, "%s/ws_file_read.ini", dir);
	{
		char tmp[520];
		snprintf(tmp, sizeof tmp, "%s.tmp", path);
		remove(path);
		put(tmp, "e = 5\n");
		CHECK(ws_file_read(path, 1, 100, &len, 0) == NULL && exists(tmp));
		b = ws_file_read(path, 1, 100, &len, WS_FILE_RECOVER | WS_FILE_NUL);
		CHECK(b != NULL && len == 6 && !strcmp(b, "e = 5\n"));
		free(b);
		CHECK(exists(path) && !exists(tmp));
	}
	remove(path);
}

static void test_write(const char *dir)
{
	char path[512], tmp[520], blocker[560], buf[64];

	snprintf(path, sizeof path, "%s/ws_file_write.bin", dir);
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	remove(path);
	CHECK(ws_file_write_atomic(path, "first", 5) == 0);             /* new */
	CHECK(read_all(path, buf, sizeof buf) == 5 && !strcmp(buf, "first"));
	CHECK(ws_file_write_atomic(path, "second!", 7) == 0);           /* replace */
	CHECK(read_all(path, buf, sizeof buf) == 7 && !strcmp(buf, "second!"));
	CHECK(!exists(tmp));
	CHECK(ws_file_write_atomic(path, "", 0) == 0);                  /* an empty file is a file */
	CHECK(read_all(path, buf, sizeof buf) == 0 && exists(path));
	remove(path);

	/* the rename fails (the target is a folder that is not empty, which neither remove nor rename takes):
	 * -2, and the complete new file stays as the tmp */
	snprintf(blocker, sizeof blocker, "%s/x", path);
	CHECK(ws_mkdirs(blocker) == 0 && is_dir(path));
	put(blocker, "x");
	CHECK(ws_file_write_atomic(path, "third", 5) == -2);
	CHECK(read_all(tmp, buf, sizeof buf) == 5 && !strcmp(buf, "third"));
	remove(blocker);
	rmd(path);   /* the folder, now empty */
	CHECK(ws_atomic_recover(path) == 1);                             /* and the next read takes it */
	CHECK(read_all(path, buf, sizeof buf) == 5 && !strcmp(buf, "third"));
	remove(path);

	/* a folder that does not exist: -1, nothing made */
	snprintf(path, sizeof path, "%s/no_such_folder/w.bin", dir);
	CHECK(ws_file_write_atomic(path, "x", 1) == -1);
}

static void test_mkdirs(const char *dir)
{
	char path[600], d1[512], d2[520], d3[530], file[560], longp[700];

	snprintf(d1, sizeof d1, "%s/ws_mk", dir);
	snprintf(d2, sizeof d2, "%s/ws_mk/a", dir);
	snprintf(d3, sizeof d3, "%s/ws_mk/a/b", dir);
	snprintf(file, sizeof file, "%s/f.txt", d3);
	remove(file);
	rmd(d3);
	rmd(d2);
	rmd(d1);
	CHECK(!is_dir(d1));

	/* a file's folders: every level, not the file */
	CHECK(ws_mkdirs(file) == 0);
	CHECK(is_dir(d1) && is_dir(d2) && is_dir(d3) && !exists(file));
	put(file, "f");
	CHECK(ws_mkdirs(file) == 0 && exists(file));                     /* again: they exist, nothing changes */

	/* a trailing '/': the folder itself */
	snprintf(path, sizeof path, "%s/c/", d3);
	CHECK(ws_mkdirs(path) == 0);
	path[strlen(path) - 1] = 0;
	CHECK(is_dir(path));
	rmd(path);

	/* no '/' at all: nothing to make */
	CHECK(ws_mkdirs("sd:") == 0);

	/* longer than it takes: -1 and nothing made (a cut name would be a wrong folder) */
	memset(longp, 'z', sizeof longp - 1);
	longp[sizeof longp - 1] = 0;
	memcpy(longp, d3, strlen(d3));
	longp[strlen(d3)] = '/';
	longp[strlen(d3) + 2] = '/';
	CHECK(ws_mkdirs(longp) == -1);
	snprintf(path, sizeof path, "%s/z", d3);
	CHECK(!is_dir(path));

	remove(file);
	rmd(d3);
	rmd(d2);
	rmd(d1);
}

int main(int argc, char **argv)
{
	char path[512], tmp[520], small[8], buf[256];
	FILE *f;

	snprintf(path, sizeof path, "%s/ws_file_test.ini", argc > 1 ? argv[1] : ".");
	remove(path);
	test_read(argc > 1 ? argv[1] : ".");
	test_write(argc > 1 ? argv[1] : ".");
	test_mkdirs(argc > 1 ? argv[1] : ".");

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

	/* a cut between the commit's remove and rename, then the next save cut in the middle of its write: the tmp was
	 * the only copy, so it must be path again before the new write goes over the tmp */
	remove(path);
	put(tmp, "the only copy");
	f = ws_atomic_open(path, tmp, sizeof tmp);
	CHECK(f != NULL);
	if (f) {
		fputs("ha", f);
		fclose(f);   /* no commit: the power went */
	}
	ws_atomic_recover(path);
	CHECK(read_all(path, buf, sizeof buf) > 0 && !strcmp(buf, "the only copy"));
	remove(tmp);

	/* recover: neither -> nothing is made */
	remove(path);
	CHECK(ws_atomic_recover(path) == 0);
	CHECK(!exists(path) && !exists(tmp));

	remove(path);
	printf("%s: %d failed\n", __FILE__, failed);
	return failed > 255 ? 255 : failed;   /* an exit status is taken mod 256: 256 failures would pass */
}
