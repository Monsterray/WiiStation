/* mcd_writer.c - see mcd_writer.h. */
#include "mcd_writer.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "../wii/perf_prof.h"
#include "../wii/ws_file.h"

#define NEVER (~0ull)

static struct {
	char name[256];
	const char *card;
	int dirty;                      /* the card has changes its file does not have */
	int told;                       /* this run of failures is in mcd_writer_failed already */
	unsigned int retry_ms;          /* the wait after the last failure; 0 when the last write worked */
	unsigned long long due_ms;      /* a dirty card is written from this time on; NEVER: not before a save or flush */
} job[2];

static int busy;                    /* a write is going on, without the lock */
static int flushing;
volatile int mcd_writer_failed;

/* ---- the thread, and what stands in for it on the PC ---- */

#ifdef GEKKO
#include <unistd.h>
#include <gccore.h>
#include <ogc/cond.h>
#include <ogc/lwp.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>
#include "../wii/MEM2.h"

/* Just above the emulator (64), below the CD read-ahead (66): its CPU part is small, and while the device
 * works the thread waits in IOS and the emulator runs. */
#define MCDW_PRIO 65

static char *const file_buf = MCDW_BUF_LO;   /* the longest header, then the copy of the card */
typedef char file_buf_fits[MCDW_BUF_SIZE >= MCD_HEADER_MAX + MCD_SIZE ? 1 : -1];

static int threaded;                /* set once, by the first save */
static mutex_t mutex;               /* job[], busy, flushing, and the cards' contents (edit_begin) */
static cond_t work, done;

static unsigned long long now_ms(void) { return ticks_to_millisecs(gettime()); }
static void lock(void)      { if (threaded) LWP_MutexLock(mutex); }
static void unlock(void)    { if (threaded) LWP_MutexUnlock(mutex); }
static void wake(void)      { if (threaded) LWP_CondSignal(work); }
static void wait_ms(int ms) { usleep(ms * 1000); }

static int write_one(void);
static unsigned long long next_due(void);

static void *writer_main(void *arg)
{
	(void)arg;
	lock();
	for (;;) {
		unsigned long long due, now;
		if (write_one()) {
			LWP_CondBroadcast(done);
			continue;
		}
		due = next_due();
		now = now_ms();
		if (due == NEVER)
			LWP_CondWait(work, mutex);
		else if (due > now) {
			struct timespec ts = { (due - now) / 1000, (due - now) % 1000 * 1000000 };
			LWP_CondTimedWait(work, mutex, &ts);
		}
	}
	return NULL;
}

static void start(void)
{
	static int tried;
	lwp_t thread;

	if (tried)
		return;
	tried = 1;
	if (LWP_MutexInit(&mutex, false) < 0 || LWP_CondInit(&work) < 0 || LWP_CondInit(&done) < 0)
		return;
	threaded = 1;
	if (LWP_CreateThread(&thread, writer_main, NULL, NULL, 32 * 1024, MCDW_PRIO) < 0)
		threaded = 0;
}
#else
static char file_buf[MCD_HEADER_MAX + MCD_SIZE];
enum { threaded = 0 };
unsigned long long mcd_writer_test_ms;   /* the test's clock */
static unsigned long long now_ms(void) { return mcd_writer_test_ms; }
static void lock(void)   {}
static void unlock(void) {}
static void wake(void)   {}
static void start(void)  {}
static void wait_ms(int ms) { mcd_writer_test_ms += ms; }
#endif

/* ---- one card file ---- */

unsigned int mcd_header_size(long file_size)
{
	if (file_size == MCD_SIZE + 64) return 64;
	if (file_size == MCD_SIZE + 3904) return 3904;
	return 0;
}

/* The size bytes at offset in the file, all or nothing (dst may hold part of them when it fails) */
static int read_part(const char *name, unsigned int offset, char *dst, unsigned int size)
{
	FILE *f = fopen(name, "rb");
	int ok = f && fseek(f, (long)offset, SEEK_SET) == 0 && fread(dst, 1, size, f) == size;

	if (f)
		fclose(f);
	return ok;
}

/* ws_atomic_recover for a card. With no file, a <name>.tmp that is no whole card is the very first write of the file,
 * cut off: nothing was ever saved in it, and as the card's file it would be unreadable for good. It goes. */
static int recover(const char *name)
{
	char tmp[300];
	struct stat st;

	if (snprintf(tmp, sizeof tmp, "%s.tmp", name) < (int)sizeof tmp && stat(name, &st) != 0 && errno == ENOENT &&
	    stat(tmp, &st) == 0 && st.st_size != (long)(mcd_header_size((long)st.st_size) + MCD_SIZE))
		remove(tmp);
	return ws_atomic_recover(name);
}

static int read_file(const char *name, char *card)
{
	unsigned int header;
	struct stat st;

	if (recover(name) < 0)
		return MCD_FILE_UNREADABLE;
	if (stat(name, &st) != 0)
		return errno == ENOENT ? MCD_FILE_NONE : MCD_FILE_UNREADABLE;
	header = mcd_header_size((long)st.st_size);
	if (st.st_size != (long)(header + MCD_SIZE) || !read_part(name, header, card, MCD_SIZE))
		return MCD_FILE_UNREADABLE;
	return MCD_FILE_READ;
}

int mcd_file_read(const char *name, char *card)
{
	int i, result = read_file(name, card);

	for (i = 1; i < MCD_READ_TRIES && result == MCD_FILE_UNREADABLE; i++) {
		wait_ms(MCD_READ_WAIT_MS);
		result = read_file(name, card);
	}
	return result;
}

/* The header of the file name, put before file_buf's card. Its size; 0: it has none. */
static unsigned int keep_header(const char *name)
{
	struct stat st;
	unsigned int header = stat(name, &st) == 0 ? mcd_header_size((long)st.st_size) : 0;

	/* A header that cannot be read is given up: the container is worth keeping, the save is worth more. */
	return header && read_part(name, 0, file_buf + MCD_HEADER_MAX - header, header) ? header : 0;
}

/* file_buf's card as the file name. Not through fileBrowser_libfat_writeFile: that stops the device removal
 * thread (priority 40), which only runs when the game leaves the CPU, and starts it again during play. */
static int write_file(const char *name)
{
	unsigned int header;

#ifdef PERF_PROF
	extern int autoinput_mcdfail_now(void);   /* PadWiiSX.c: a scripted run's failure */
	if (autoinput_mcdfail_now())
		return 0;
#endif
	ws_mkdirs(name);
	recover(name);   /* before the size is read: the last write may have stopped at its rename */
	header = keep_header(name);
	return ws_file_write_atomic(name, file_buf + MCD_HEADER_MAX - header, header + MCD_SIZE) == 0;
}

int mcd_file_prepare(const char *name, const char *card, char *tmp, unsigned int tmp_size, char *scratch)
{
	unsigned int header;
	FILE *f;
	int ok;

	mcd_writer_flush();   /* file_buf is the writer's */
	memcpy(file_buf + MCD_HEADER_MAX, card, MCD_SIZE);
	header = keep_header(name);
	if (!(f = ws_atomic_open(name, tmp, tmp_size)))
		return 0;
	ok = fwrite(file_buf + MCD_HEADER_MAX - header, 1, header + MCD_SIZE, f) == header + MCD_SIZE;
	ok = fclose(f) == 0 && ok;
	ok = ok && read_part(tmp, header, scratch, MCD_SIZE) && !memcmp(scratch, card, MCD_SIZE);
	if (!ok)
		remove(tmp);
	return ok;
}

/* ---- the state machine; the lock is held ---- */

static int ready(int i) { return job[i].dirty && job[i].due_ms <= now_ms(); }

/* Writes one card that is due, with the lock released meanwhile. 0: none is. */
static int write_one(void)
{
	char name[sizeof job[0].name];
	unsigned long long t0;
	int i = ready(0) ? 0 : ready(1) ? 1 : -1, ok;

	if (i < 0)
		return 0;
	job[i].dirty = 0;   /* a save during the write sets it again */
	memcpy(name, job[i].name, sizeof name);
	memcpy(file_buf + MCD_HEADER_MAX, job[i].card, MCD_SIZE);
	busy = 1;
	unlock();
	t0 = perf_now_us();
	ok = write_file(name);
	PERF_INC(mcd_saves);
	PERF_ADD(mcd_save_us, perf_now_us() - t0);
	if (!ok) PERF_INC(mcd_fails);
	perf_mcd_file(i + 1, name, ok, (unsigned)((perf_now_us() - t0) / 1000));   /* the "mcd:" burst line */
	(void)t0;
	lock();
	busy = 0;
	if (ok) {
		job[i].told = 0;
		job[i].retry_ms = 0;
		job[i].due_ms = 0;
		return 1;
	}
	job[i].dirty = 1;
	job[i].retry_ms = !job[i].retry_ms ? MCDW_RETRY_MS
	                : job[i].retry_ms < MCDW_RETRY_MAX_MS ? job[i].retry_ms * 2 : MCDW_RETRY_MAX_MS;
	job[i].due_ms = flushing ? NEVER : now_ms() + job[i].retry_ms;
	if (!job[i].told) {
		job[i].told = 1;
		mcd_writer_failed |= 1 << i;
	}
	return 1;
}

#ifdef GEKKO
static unsigned long long next_due(void)
{
	unsigned long long a = job[0].dirty ? job[0].due_ms : NEVER, b = job[1].dirty ? job[1].due_ms : NEVER;

	return a < b ? a : b;
}
#endif

/* ---- the calls ---- */

void mcd_writer_edit_begin(void) { lock(); }
void mcd_writer_edit_end(void)   { unlock(); }

void mcd_writer_save(int mcd, const char *name, const char *card)
{
	int i = mcd - 1;

	start();
	lock();
	snprintf(job[i].name, sizeof job[i].name, "%s", name);
	job[i].card = card;
	job[i].dirty = 1;
	if (job[i].due_ms == NEVER)
		job[i].due_ms = 0;
	if (!threaded && !busy)
		while (write_one()) {}
	unlock();
	wake();
}

int mcd_writer_unsaved(void)
{
	return (job[0].dirty ? 1 : 0) | (job[1].dirty ? 2 : 0);
}

int mcd_writer_flush(void)
{
	int unsaved;

	lock();
	flushing = 1;
	job[0].due_ms = job[1].due_ms = 0;
	wake();
	while (busy || ready(0) || ready(1)) {
#ifdef GEKKO
		if (threaded) {
			LWP_CondWait(done, mutex);
			continue;
		}
#endif
		write_one();
	}
	flushing = 0;
	unsaved = mcd_writer_unsaved();
	unlock();
	return unsaved;
}

void mcd_writer_forget(int mcd)
{
	lock();
	job[mcd - 1].dirty = job[mcd - 1].told = 0;
	job[mcd - 1].retry_ms = 0;
	job[mcd - 1].due_ms = 0;
	mcd_writer_failed &= ~mcd;
	unlock();
}

void mcd_writer_told(int cards)
{
	lock();
	mcd_writer_failed &= ~cards;
	unlock();
}
