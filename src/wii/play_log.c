/* play_log.c - the debug builds' log writer, and the play build's logs.
 *
 * The log writer (every PERF_PROF build). The emulator thread never writes the card for a log:
 * perf.log lines (perf_log_open/close), the play
 * build's vtl records, and outside the play build the files perf_report rewrites whole
 * (atrace.log, padtrace.csv, vramio.log, tty.log: perf_files_flush) and the VRAM/XFB dumps
 * (log_file_put) all go through RAM (MEM2) to one thread, the writer, which writes them.
 * A perf.log append on the emulator thread cost 120-190 ms on the bench Wii (2026-12-18, perf.log
 * "dryev:" at every report: sdr 56-90 ms + sdw 65-94 ms in that vblank), longer than the sound
 * queue. Queuing a line is a copy with interrupts off; a full queue drops what does not fit
 * (counted: perf.log "logw:", the play session's end line) and never waits.
 *
 * The writer runs at LOGW_PRIO 65: above the emulator thread (64; its frame limiter can
 * busy-wait, so a lower thread would never run), below the CD read-ahead (66) and the SMB pump
 * (67). A write blocks in IOS, so it takes little CPU; it writes in LOGW_CHUNK pieces with a 1 ms
 * sleep between them (and between files), because a CD read from the same card waits for
 * libfat's partition lock: in the play build's session of 2026-12-17 every CD read of 150-270 ms
 * (each heard as a silence) came right after the heartbeat thread's write of play.log, the vtl
 * file and hb.log, which then ran at priority 110 every 2 s. It writes when a perf report or a
 * dump is waiting (a debug run the PC kills keeps it), when a queue is half full, and every
 * LOGW_PERIOD_MS otherwise. The safe points (a game's end, a fatal stop, the chain's end, Quit,
 * power off) write everything at once on their own thread: log_sync().
 *
 * hb.log is not queued: the heartbeat (hb_probe.c, priority 110) appends it itself every 2 s, as
 * before the writer. A hang keeps at most 2 s of it unwritten, and a thread that spins at 65 or
 * more (which stops this writer) does not stop it. Its write is a few hundred bytes.
 *
 * The play build (scripts/build.sh PROBES=play, WiiSXRX_play.dol).
 * Docs/guide/DEBUG_PLAY.md says the same for players; scripts/play_logs.py reads the folder.
 * Everything goes to sd:/wiistation/debuglogs/, nothing anywhere else:
 *   play.log      per game session: a start line (time, build, game ID, file), the settings
 *                 file read, the settings in force at every start from the menu ("play: go"),
 *                 the perf reports (every 1800 presents and at every return to the menu), a
 *                 crash HBC kept from an earlier run, and an end line. Over 4 MB it becomes
 *                 play_old.log (the older one is deleted).
 *   vtl_<id>.bin  the session's per-vblank timeline (VTL2, scripts/vtl_view.py): 14 bytes a
 *                 vblank, 16 MB (about 5 hours) at most per session. At a session start the
 *                 oldest are deleted while all of them take more than 32 MB.
 *   hb.log        the heartbeat (hb_probe.c), appended at every boot; over 1 MB -> hb_old.log.
 * So the folder never holds much more than 60 MB. */
#include "perf_prof.h"

#ifdef PERF_PROF
#include <gccore.h>
#include <ogc/machine/processor.h>   /* _CPU_ISR_Disable */
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include "version.h"
#include "mem2_manager.h"
#include "ws_paths.h"   /* WS_DEBUGLOGS, WS_DEBUG_DIR */
#include "ws_file.h"    /* ws_mkdirs */
#if PERF_PLAY
#define HBC_AGENT_LAYOUT_ONLY
#include "../../deps/hbc_agent/sdk/hbc_agent/hbc_agent.h"
#endif

#define LOGW_PRIO       65
#define LOGW_TICK_MS    250
#define LOGW_PERIOD_MS  10000
#define LOGW_CHUNK      4096
#define LOGW_GAP_US     1000
#define TEXT_Q          (PERF_PLAY ? (64u << 10) : (128u << 10))
#define SCRATCH        (PERF_PLAY ? (32u << 10) : (64u << 10))   /* one perf report is 5-10 KB */
#define FILE_JOBS       4

typedef struct { char *buf; unsigned size; volatile unsigned head, tail; unsigned drops; } queue_t;
static queue_t text_q;
static char *scratch[2];
static FILE *scratch_f[2];
static volatile int scratch_busy[2];
static mutex_t drain_mx = LWP_MUTEX_NULL;
static lwp_t logw_thread = LWP_THREAD_NULL;
static volatile int logw_kick;
static int text_fresh;         /* perf.log starts anew at the next write (perf_log_begin) */
static struct { char path[48]; char *buf; unsigned n; } jobs[FILE_JOBS];   /* whole files: dumps */
static volatile unsigned jobs_n;
static unsigned job_drops;
#if !PERF_PLAY
static volatile int files_dirty;   /* perf_report asked for perf_files_flush() */
#endif
static unsigned drains;
static u64 drain_ticks, drain_worst;

/* Any thread; interrupts off only for the copy, a few microseconds for a report. */
static void q_put(queue_t *q, const void *p, unsigned n)
{
	u32 level;
	unsigned h, k, first;

	if (!q->buf)
		return;
	_CPU_ISR_Disable(level);
	h = q->head;
	if (h - q->tail + n > q->size) {
		q->drops++;
	} else {
		k = h % q->size;
		first = n < q->size - k ? n : q->size - k;
		memcpy(q->buf + k, p, first);
		memcpy(q->buf, (const char *)p + first, n - first);
		q->head = h + n;
	}
	_CPU_ISR_Restore(level);
}

static int q_half(const queue_t *q)
{
	return q->buf && q->head - q->tail > q->size / 2;
}

int log_writer_is_self(void)
{
	return logw_thread != LWP_THREAD_NULL && LWP_GetSelf() == logw_thread;
}

/* On the writer: let the emulator (and a CD read waiting for the card) in. Elsewhere nothing. */
void log_pause(void)
{
	if (log_writer_is_self())
		usleep(LOGW_GAP_US);
}

/* Under drain_mx. Producers only write past head, so [tail, head) is stable while written;
 * the tail moves on with each piece, so the space comes back while the rest is written. */
static int q_drain(queue_t *q, const char *path, const char *mode)
{
	unsigned t = q->tail, n = q->head - t, k, c;
	FILE *f;

	if (!n || !(f = fopen(path, mode)))
		return 0;
	while (n) {
		k = t % q->size;
		c = q->size - k;
		if (c > n)
			c = n;
		if (c > LOGW_CHUNK)
			c = LOGW_CHUNK;
		fwrite(q->buf + k, 1, c, f);
		fflush(f);
		t += c;
		n -= c;
		q->tail = t;
		if (n)
			log_pause();
	}
	fclose(f);
	log_pause();
	return 1;
}

#if PERF_PLAY
#define PLAY_DIR        WS_DEBUGLOGS
#define TEXT_CAP        (4u << 20)
#define VTL_SESSION_CAP (16u << 20)
#define VTL_TOTAL_CAP   (32u << 20)
#define VTL_Q           (64u << 10)

static queue_t vtl_q;
static char session[20];       /* "20261019-153000"; empty outside a session */
static char vtl_path[64];
static int vtl_fresh;          /* the session's first write truncates (two sessions in one second) */
static unsigned vtl_bytes;

/* Also the heartbeat's, for hb.log (hb_probe.c) */
void log_rotate(const char *path, const char *old, unsigned cap)
{
	struct stat st;
	if (!stat(path, &st) && (unsigned)st.st_size > cap) {
		remove(old);
		rename(path, old);
	}
}
#endif

/* Everything queued, now, on the calling thread (the writer, or a safe point via log_sync). */
static void log_drain(void)
{
	unsigned i, n;
	u64 t0, d;

	if (drain_mx == LWP_MUTEX_NULL)
		return;
	LWP_MutexLock(drain_mx);
	t0 = gettime();
	logw_kick = 0;
#if PERF_PLAY
	log_rotate(PLAY_DIR "/play.log", PLAY_DIR "/play_old.log", TEXT_CAP);
	q_drain(&text_q, PLAY_DIR "/play.log", "a");
	if (vtl_path[0] && q_drain(&vtl_q, vtl_path, vtl_fresh ? "wb" : "ab"))
		vtl_fresh = 0;
#else
	if (q_drain(&text_q, WS_DEBUG_DIR "perf.log", text_fresh ? "w" : "a"))
		text_fresh = 0;
#endif
	n = jobs_n;   /* only this side lowers it, under drain_mx */
	for (i = 0; i < n; i++) {
		FILE *f = fopen(jobs[i].path, "wb");
		unsigned off, c;
		if (f) {
			for (off = 0; off < jobs[i].n; off += c) {
				c = jobs[i].n - off < LOGW_CHUNK * 4 ? jobs[i].n - off : LOGW_CHUNK * 4;
				fwrite(jobs[i].buf + off, 1, c, f);
				fflush(f);
				log_pause();
			}
			fclose(f);
		}
		_mem2_free(jobs[i].buf);
	}
	if (n) {
		u32 level;
		_CPU_ISR_Disable(level);   /* jobs put while these were written move down */
		memmove(jobs, jobs + n, (jobs_n - n) * sizeof jobs[0]);
		jobs_n -= n;
		_CPU_ISR_Restore(level);
	}
#if !PERF_PLAY
	if (files_dirty) {
		files_dirty = 0;
		perf_files_flush();
	}
#endif
	d = gettime() - t0;
	drains++;
	drain_ticks += d;
	if (d > drain_worst)
		drain_worst = d;
	LWP_MutexUnlock(drain_mx);
}

void log_sync(void)
{
	log_drain();
}

void log_kick(void)
{
	logw_kick = 1;
}

#if !PERF_PLAY
void log_files_dirty(void)
{
	if (logw_thread == LWP_THREAD_NULL) {
		perf_files_flush();   /* no writer (before log_boot): as before, here */
		return;
	}
	files_dirty = 1;
	logw_kick = 1;
}
#endif

/* A whole file (a VRAM or XFB dump): a + b copied now, written by the writer. 0: not taken
 * (no writer, or no memory), and the caller writes it itself. */
int log_file_put(const char *path, const void *a, unsigned na, const void *b, unsigned nb)
{
	char *buf;
	u32 level;
	unsigned k;

	if (logw_thread == LWP_THREAD_NULL || strlen(path) >= sizeof jobs[0].path)
		return 0;
	if (jobs_n >= FILE_JOBS)
		log_sync();   /* four dumps in a row: wait for them, as a direct write would */
	if (!(buf = (char *)_mem2_malloc(na + nb))) {
		job_drops++;
		return 0;
	}
	memcpy(buf, a, na);
	if (nb)
		memcpy(buf + na, b, nb);
	_CPU_ISR_Disable(level);
	k = jobs_n;
	if (k < FILE_JOBS) {
		strcpy(jobs[k].path, path);
		jobs[k].buf = buf;
		jobs[k].n = na + nb;
		jobs_n = k + 1;
	}
	_CPU_ISR_Restore(level);
	if (k >= FILE_JOBS) {   /* another thread took the room */
		_mem2_free(buf);
		return 0;
	}
	logw_kick = 1;
	return 1;
}

static void *logw_main(void *arg)
{
	u64 last = gettime();
	(void)arg;
	for (;;) {
		usleep(LOGW_TICK_MS * 1000);
		if (logw_kick || jobs_n || q_half(&text_q)
#if PERF_PLAY
		    || q_half(&vtl_q)
#endif
		    || diff_ticks(last, gettime()) >= millisecs_to_ticks(LOGW_PERIOD_MS)) {
			last = gettime();
			log_drain();
		}
	}
	return NULL;
}

/* Before log_boot() (no queue yet) perf.log itself, as before (the play build: nothing). Two
 * memory streams, so one report can be open on the emulator thread while another thread
 * writes a line. */
FILE *perf_log_open(void)
{
	u32 level;
	int i;
	FILE *f;

	if (!text_q.buf)
		return PERF_PLAY ? NULL : fopen(WS_DEBUG_DIR "perf.log", "a");
	_CPU_ISR_Disable(level);
	for (i = 0; i < 2 && scratch_busy[i]; i++)
		;
	if (i < 2)
		scratch_busy[i] = 1;
	_CPU_ISR_Restore(level);
	if (i == 2)
		return NULL;
	if (!(f = fmemopen(scratch[i], SCRATCH, "w"))) {
		scratch_busy[i] = 0;
		return NULL;
	}
	scratch_f[i] = f;
	return f;
}

void perf_log_close(FILE *f)
{
	long n;
	int i;

	for (i = 0; i < 2 && !(scratch_busy[i] && scratch_f[i] == f); i++)
		;
	if (i == 2) {   /* opened before log_boot(): the file itself */
		fclose(f);
		return;
	}
	fflush(f);
	n = ftell(f);
	fclose(f);
	if (n > 0)
		q_put(&text_q, scratch[i], n < (long)SCRATCH ? (unsigned)n : SCRATCH);
	scratch_f[i] = NULL;
	scratch_busy[i] = 0;
}

/* perf.log starts anew (perf_log_begin): what was queued for the old one goes, and the writer
 * truncates the file at its next write. 0: no queue yet, the caller starts the file itself. */
int log_restart(void)
{
	if (drain_mx == LWP_MUTEX_NULL)
		return 0;
	LWP_MutexLock(drain_mx);
	text_q.tail = text_q.head;
	text_fresh = 1;
	LWP_MutexUnlock(drain_mx);
	return 1;
}

/* perf.log "logw:" (perf_report) */
void log_stats(FILE *f)
{
	fprintf(f, "logw: drains=%u us=%llu worst_us=%llu text_drops=%u job_drops=%u queued=%u\n",
		drains, (unsigned long long)ticks_to_microsecs(drain_ticks),
		(unsigned long long)ticks_to_microsecs(drain_worst), text_q.drops, job_drops,
		text_q.head - text_q.tail);
}

#if PERF_PLAY
unsigned play_vbl;   /* records put this session, also past the cap: perf_vblank_now() = play_vbl + 1 */

/* One vblank record (perf_prof.c vtl_tick) */
void play_vtl_put(const void *rec, unsigned n)
{
	if (!session[0])
		return;
	play_vbl++;
	if (vtl_bytes + n > VTL_SESSION_CAP)
		return;
	vtl_bytes += n;
	q_put(&vtl_q, rec, n);
}

static int by_name(const void *a, const void *b)
{
	return strcmp((const char *)a, (const char *)b);
}

/* The oldest timelines go while all of them take more than VTL_TOTAL_CAP. The names hold
 * the start time, so their order is their age. */
static void prune_vtl(void)
{
	static char names[128][32];
	unsigned sizes[128], total = 0;
	int n = 0, i;
	char path[64];
	struct stat st;
	struct dirent *e;
	DIR *d = opendir(PLAY_DIR);

	if (!d)
		return;
	while ((e = readdir(d)) && n < 128)
		if (!strncmp(e->d_name, "vtl_", 4) && strlen(e->d_name) < sizeof names[0])
			strcpy(names[n++], e->d_name);
	closedir(d);
	qsort(names, n, sizeof names[0], by_name);
	for (i = 0; i < n; i++) {
		sizes[i] = ws_pathf(path, sizeof path, PLAY_DIR "/%s", names[i]) && !stat(path, &st) ? (unsigned)st.st_size : 0;
		total += sizes[i];
	}
	for (i = 0; i < n && total > VTL_TOTAL_CAP; i++) {
		if (ws_pathf(path, sizeof path, PLAY_DIR "/%s", names[i]))
			remove(path);
		total -= sizes[i];
	}
}

static void log_line(const char *fmt, const char *a, const char *b)
{
	FILE *f = perf_log_open();
	if (f) {
		fprintf(f, fmt, a, b);
		perf_log_close(f);
	}
}

void play_session_end(const char *why)
{
	char when[32], line[160];
	if (!session[0]) {
		log_sync();
		return;
	}
	perf_mcd_flush();   /* a card write burst still open goes in this session */
	perf_datetime(when, sizeof when);
	snprintf(line, sizeof line, "at=%s why=%s text_drops=%u vtl_drops=%u vtl_bytes=%u", when,
		why, text_q.drops, vtl_q.drops, vtl_bytes);
	log_line("=== play session %s end %s ===\n", session, line);
	log_sync();
	LWP_MutexLock(drain_mx);   /* the writer may be writing it */
	session[0] = 0;
	vtl_path[0] = 0;
	LWP_MutexUnlock(drain_mx);
}

void play_session_begin(const char *game_id, const char *file)
{
	static const unsigned hdr[3] = { 0x56544c32, 9, 0 };   /* "VTL2", VTL_SHIFT (perf_prof.c), count 0 = to the end */
	char when[32], line[320];
	const char *s;
	int k = 0;

	if (drain_mx == LWP_MUTEX_NULL)
		return;
	play_session_end("next_game");
	perf_datetime(when, sizeof when);
	for (s = when; *s && k < (int)sizeof session - 1; s++)   /* "2026-10-19 15:30:00" -> "20261019-153000" */
		if (*s >= '0' && *s <= '9')
			session[k++] = *s;
		else if (*s == ' ')
			session[k++] = '-';
	session[k] = 0;
	prune_vtl();
	LWP_MutexLock(drain_mx);
	ws_pathf(vtl_path, sizeof vtl_path, PLAY_DIR "/vtl_%s.bin", session);   /* "" (no file) if it did not fit */
	vtl_fresh = 1;
	vtl_bytes = sizeof hdr;
	play_vbl = 0;
	text_q.drops = vtl_q.drops = 0;
	LWP_MutexUnlock(drain_mx);
	q_put(&vtl_q, hdr, sizeof hdr);
	snprintf(line, sizeof line, "at=%s build=%s %s %s game=%s file=%s", when, WIISTATION_VERSION,
		__DATE__, __TIME__, game_id && game_id[0] ? game_id : "-", file ? file : "-");
	log_line("=== play session %s start %s ===\n", session, line);
}

/* A crash or hang the HBC agent recorded (deps/hbc_agent, `hbc.py crash`) stays in MEM2 until
 * HBC clears it, so the same one can be seen at several boots: play_logs.py keeps one per
 * check word. */
static void log_kept_crash(void)
{
	const hbc_crash_block *b = (const hbc_crash_block *)HBC_CRASH_ADDR;
	FILE *f;
	int i;

	DCInvalidateRange((void *)b, sizeof *b);
	if (b->magic != HBC_CRASH_MAGIC || b->version < 2 || b->check != hbc_crash_check(b))
		return;
	if (!(f = perf_log_open()))
		return;
	fprintf(f, "crash: check=%08x kind=%u exception=%u code=%u pc=%08x lr=%08x dar=%08x dsisr=%08x"
		" uptime_ms=%u app=%.20s reason=%.64s frames=", (unsigned)b->check, (unsigned)b->kind,
		(unsigned)b->exception, (unsigned)b->code, (unsigned)b->pc, (unsigned)b->lr,
		(unsigned)b->dar, (unsigned)b->dsisr, (unsigned)b->uptime_ms, b->app, b->reason);
	for (i = 0; i < HBC_CRASH_FRAMES && b->frames[i]; i++)
		fprintf(f, "%s%08x", i ? "," : "", (unsigned)b->frames[i]);
	fprintf(f, "\n");
	perf_log_close(f);
}
#endif   /* PERF_PLAY */

/* hb_start(): the queues and the writer, once the card is mounted */
void log_boot(void)
{
	static char *bufs;
	unsigned total = TEXT_Q + 2 * SCRATCH;
#if PERF_PLAY
	char when[32], line[96];
	total += VTL_Q;
	ws_mkdirs(PLAY_DIR "/");   /* and sd:/wiistation, on a card that has none yet */
#endif
	if (bufs || !(bufs = (char *)_mem2_malloc(total)))
		return;   /* no memory: every log is written where it is made, as before */
	text_q.buf = bufs;
	text_q.size = TEXT_Q;
	scratch[0] = text_q.buf + TEXT_Q;
	scratch[1] = scratch[0] + SCRATCH;
#if PERF_PLAY
	vtl_q.buf = scratch[1] + SCRATCH;
	vtl_q.size = VTL_Q;
#endif
	LWP_MutexInit(&drain_mx, false);
	if (LWP_CreateThread(&logw_thread, logw_main, NULL, NULL, 32 * 1024, LOGW_PRIO) < 0)
		logw_thread = LWP_THREAD_NULL;   /* the queues still work: the safe points write them */
#if PERF_PLAY
	perf_datetime(when, sizeof when);
	snprintf(line, sizeof line, "build=%s %s %s", WIISTATION_VERSION, __DATE__, __TIME__);
	log_line("=== play boot at=%s %s ===\n", when, line);
	log_kept_crash();
	log_sync();
#endif
}
#endif   /* PERF_PROF */
