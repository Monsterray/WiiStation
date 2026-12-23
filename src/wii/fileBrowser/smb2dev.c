/**
 * WiiStation - smb2dev.c
 *
 * "smb:" as a newlib device over libsmb2 (SMB2/3): the file browser lists it with opendir(),
 * and the CD code reads games from it with fopen()/fread() as from the SD card (smb2dev.h).
 *
 * One libsmb2 context serves the whole device, and a context is not safe for two threads,
 * so every call into it takes `lock`: the menu lists folders while the emulator reads the game.
 * A connection per open file was measured on the bench Wii (2026-10-08) and dropped: IOS
 * does not overlap socket calls, so two connections were no faster than one.
 *
 * Two locks, because of what a call into the context costs. IOS hands over one TCP segment per
 * socket call, about 1.4 KB in about 2 ms (compat.c), so taking one 16 KB reply is some 11 calls and
 * 20-25 ms with `lock` held. The emulated drive asks the cache about its next sector every few
 * milliseconds, and when that waited on `lock` the emulation thread stood still for those 20-25 ms,
 * over and over while a stream played: with a frame budget of about 70 % of real time, the audio ring
 * (120 ms) ran dry. Chain ctr_smb_sd, LRWii, 11-20, the share leg: with one lock the emulation thread
 * waited 20 ms and more for it 291 times and the audio output ran dry of what the emulator fed it 35 and
 * 41 times (two runs); with two, no wait over 2 ms and 1 and 2 such silences (two runs).
 *  - `lock`: the context, its file handles, open_files[] and every blocking call. Held across IOS.
 *  - `cache_lock`: the blocks, the counters, the readers' state. Held for microseconds, never across
 *    a call into the context or IOS. smb2dev_cread() takes this one alone: the emulation thread
 *    never waits for the network. Order: `lock`, then `cache_lock`.
 * A request is written down in a block (`queued`) under `cache_lock`; the pump hands it to libsmb2
 * and sends it.
 *
 * Speed. The bench Wii's Wi-Fi carries about 1 MB/s of plain TCP to the Wii (hbc-reborn's
 * tests/netblock, 2026-10-08), but a reply to an SMB read comes in at about 650 KB/s, about
 * 1.3 KB per IOS call of about 2 ms. So the device sends as few bytes as it can, in small
 * requests, and takes the replies on a thread of its own:
 *  - Blocks sit on a grid of 16 KB: a sector read at any offset and every read-ahead ask for the
 *    same blocks, so none is fetched twice (blocks at the offsets of the reads overlapped and
 *    fetched 7x the bytes the game used, 2026-11-16). smb2dev_cread() takes the CD reads
 *    (sectors) from the blocks without waiting.
 *  - Reads go into 16 KB blocks (one stdio buffer, CdBuffer), 16 of them, shared by every
 *    handle on the same file. A read larger than a block sends a request per block at once.
 *  - The block after the one a read ended in is requested at once, so it comes in while the
 *    game uses this one (cdriso.c starts no CD read-ahead of its own for a game here).
 *  - The pump thread keeps the socket serviced while requests are in flight
 *    (smb2_pread_async()), so replies come in while the game runs.
 * Measured on the bench Wii, Ape Escape's first 1200 vblanks: 5.7.0 (one request at a time,
 * on the game's thread, growing to 128 KB) made the game wait 7.8-8.8 s; this, 0.6-5 s with
 * Wi-Fi conditions, and as fast as the SD card (0.96x) on a good run. Fetching further ahead
 * was slower: 64-256 KB ahead waited 5.7-6.7 s, the data sent ahead of a jump being wasted
 * and in the way of what the game wanted next (2026-10-08, .runs/hw_pipe_ab*).
 *
 * The blocks are allocated at the first mount and never freed: blocks allocated per open
 * and freed per close fragmented the heap the next game's recompiler needs (5.7.1).
 *
 * A request that fails means the connection is gone (the server restarted, Wi-Fi dropped).
 * The device then connects again and opens the file again, once, before it gives up, so a
 * game keeps running across a short network drop.
 *
 * This program is free software; you can redistribute it and/
 * or modify it under the terms of the GNU General Public Li-
 * cence as published by the Free Software Foundation; either
 * version 2 of the Licence, or any later version.
**/

#include <gccore.h>
#include <ogc/mutex.h>
#include <ogc/cond.h>
#include <ogc/lwp_watchdog.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../deps/libsmb2/include/smb2/smb2.h"
#include "../../../deps/libsmb2/include/smb2/libsmb2.h"
#include <network.h>
#include <poll.h>   /* POLLOUT, the bits smb2_which_events() and smb2_service() speak */
#include <time.h>
#include "smb2dev.h"
#include "smb_cache.h"      /* which block to reuse (host-tested) */
#include "../perf_prof.h"   /* PERF_PROF: g_perf.xa_stream_on */
#ifdef PERF_PROF
#include <zlib.h>           /* crc32: the bytes the raw-read benchmark got */
#include "../ws_crash.h"    /* ws_alive: the benchmarks are progress for the agent's hang watchdog */
#endif

#define BLOCK_BITS     4
#define SMB_BLOCKS     (1 << BLOCK_BITS)   /* 16 blocks, 256 KB in all, never freed */
#define SMB_BLOCK      (16 * 1024)    /* one request: one stdio buffer */
#define SMB_OPEN_MAX   8
#define SMB_TIMEOUT    10             /* seconds before a request counts as lost */
#define UNMOUNT_TIMEOUT 2             /* seconds the log off may wait per request: bounds power off on a dead share */
#define PUMP_PRIO      67            /* above the emulator (64), whose frame limiter busy-waits */
/* The pump's longest wait: libsmb2's timeouts run then. A reply ends the poll at once; a request
 * queued meanwhile is handed over (submit_queued) when the poll ends, so it waits this long at most. Game of Life from the share (chain smb_gol,
 * 2400 vblanks, devwii, 11-19/20): poll 5 ms, 3 read-aheads in flight, 8-block stream: 1 and 0
 * audio silences in two runs, 22 and 24 in two later ones; poll 20 ms with 8 read-aheads in
 * flight: 16 and 5. That build changed three things at once, so it does not say which one hurt;
 * 5 ms is the measured-safe value. The run-to-run spread is devwii's Wi-Fi, not the NAS: the
 * raw-read benchmark (chain SmbBench, .runs/smb_bench_*) reads 250-330 KiB/s there at best
 * against 450-660 KiB/s on the LRWii, whatever the pump does. Before 11-20 a second spread came
 * from the cache: it threw out the block the reader needed next and fetched it again behind
 * the read-aheads (smb_cache.h: 82 of 1872 requests were such refetches on the LRWii, 4 of 2222
 * after). */
#define PUMP_POLL_MS   5
#define STREAM_RUN     (2 * SMB_BLOCK) /* bytes read in a row before the device reads far ahead */
/* Blocks (208 KB) requested ahead of a streaming reader. The link loses a whole flight of requests
 * for 0.55-0.7 s now and then (every request in flight answers 547-560 ms late; the raw-read
 * benchmark, chain smb_bench, sees the same: TCP's retransmission timeout), and the ring that plays
 * an XA stream holds about 56 samples, so what rides out such a stall is the blocks held ahead: at
 * the 2x the game reads, a block is 46 ms of sound, so 8 blocks (370 ms) ran dry in the stalls
 * and 13 (600 ms) rarely do. Chain ctr_smb_sd on the LRWii, 11-20: XA stalls 36 and 22 (6.9 and 4.0 s)
 * with 8, 16 and 7 (2.7 and 1.0 s) with 13. A deeper buffer cannot make up for a link slower than
 * the stream: 20 blocks in 32 (in MEM2) were tried on devwii, 250-330 KiB/s against 350, and heard
 * as 21 silences against 14, before smb_cache.h. */
#define STREAM_AHEAD   13
#define AHEAD_INFLIGHT 3              /* read-ahead requests in flight at once: a jump waits behind at most these (measured: see PUMP_POLL_MS) */
#define DEMAND         SMB_BLOCKS     /* no cap: a read that is wanted now (never more in flight than blocks) */
#define READ_SPAN_MAX  (4 * SMB_BLOCK) /* the most one stdio read puts in flight at once */
#define SEQ_MASK       (0xFFFFFFFFu >> BLOCK_BITS)

enum { B_FREE = SMBC_FREE, B_PENDING = SMBC_PENDING, B_READY = SMBC_READY, B_FAILED = SMBC_FAILED };
#define NO_READ        (~(u64)0)      /* smb_file.at of a handle that has not asked for anything yet */
enum { SMB_C_MISS, SMB_C_NEAR, SMB_C_FAR, SMB_C_SUB };   /* why a block was requested */

/* The fetch trace (smb2dev_trace(), perf.log "smbtr:") and the per-cause accounting exist in
 * the PERF_PROF build only: the release build keeps neither the 96 KB of trace nor the clock
 * reads (ticks_to_microsecs() is a 64-bit divide) in the request path. */
#ifdef PERF_PROF
#define TRACE_MAX 4096
#define TOMB_MAX  32
#define STALL_MAX 1024
static smb2dev_trace_t trace[TRACE_MAX];
static u32 trace_n, trace_dropped;
static smb2dev_stall_t stalls[STALL_MAX];
static u32 stall_n, stall_dropped;
/* Blocks evicted lately: a request for one of them is a refetch (what it cost to lose it) */
static struct { u32 key; u64 off; u32 ms; } tomb[TOMB_MAX];
static u32 tomb_n;
/* What the emulation thread spends in smb2dev_cread(): waiting for cache_lock (before the two locks, the
 * one lock the pump held while it serviced replies) and the whole call; calls over 2/5/20/50 ms */
static struct { u32 calls, wait_over[4], call_over[4], wait_max_us, call_max_us; } cread_t;
#define LOCKEV_MAX 8192
static smb2dev_lockev_t lockev[LOCKEV_MAX];
static u32 lockev_n;
static void lockev_note(char kind, u64 wait_us, u64 hold_us);   /* below: it takes cache_lock */
static void cread_note(u32 *over, u32 *max_us, u64 us)
{
	static const u32 edge_us[4] = { 2000, 5000, 20000, 50000 };
	int k;

	for (k = 0; k < 4; k++)
		if (us >= edge_us[k])
			over[k]++;
	if (us > *max_us)
		*max_us = (u32)us;
}
#define SMB_PROBE(stmt) do { stmt; } while (0)
#else
#define SMB_PROBE(stmt) do { } while (0)
#endif

typedef struct {
	u8 *buf;
	u32 key;            /* the file: key_of() */
	u64 off;            /* file offset of buf[0] */
	u32 len;            /* bytes asked for while pending, bytes got once ready */
	u32 used;           /* last use, for the replacement choice */
	u8 touched;         /* a read copied from it since it was requested */
	u8 cause;           /* SMB_C_*: why it was requested */
	u32 seq;            /* the request in flight: a callback for an older one is ignored */
	u8 state;
	struct smb2fh *fh;  /* the handle a pending request reads through */
	u64 t0;             /* when the request was issued */
	u8 queued;          /* pending, and not yet handed to libsmb2: the pump does that (submit_queued) */
	u8 sent;            /* its bytes have left the outqueue (PERF_PROF: send_wait) */
	u32 tix;            /* PERF_PROF: its entry in the fetch trace (TRACE_MAX when not listed) */
} smb_block;

typedef struct smb_file_s {
	struct smb2fh *fh;
	char path[256];
	u32 key;
	u64 size, pos;
	u64 last_end; /* where the previous read ended */
	u64 at;       /* where the reader last asked (NO_READ: not yet): its window in the cache starts there */
	u32 run;      /* reads in a row that began where the one before ended */
	u8 sub;       /* the disc's sub-channel (smb2dev_cread says so): filed apart in the counters */
} smb_file;

typedef struct {
	struct smb2dir *dir;
} smb_dir;

static struct smb2_context *volatile ctx;   /* set by the menu thread (connect), polled by the pump thread */
static mutex_t lock = LWP_MUTEX_NULL;         /* the context and everything that blocks (see the top) */
static mutex_t cache_lock = LWP_MUTEX_NULL;   /* the blocks and the counters: short, nothing blocking inside */
static cond_t work_cond = LWP_COND_NULL;   /* a request was queued: the pump has work (waited on with cache_lock) */
static cond_t done_cond = LWP_COND_NULL;   /* a request ended (waited on with cache_lock) */
static lwp_t pump_thread = LWP_THREAD_NULL;
static int shut_down;          /* the program is leaving: no new mount (lock) */
static volatile int mounted;  /* set by the pump thread, polled by the menu (GCC 16 + LTO hoisted the load) */
static volatile int pending;            /* requests queued or in flight (cache_lock) */
static volatile u32 generation;         /* a new context: the pump's poll of the old socket is stale; set by the menu thread, polled by the pump thread */
static volatile u32 failures;           /* requests that failed, for a reader waiting on one; set by the pump thread, polled by the menu thread */
static volatile int broken;             /* set by the pump thread, polled by the menu thread: smb2_service() failed, no request goes out until a reconnect,
                                * as a late reply to one given up on could land in its block */
static u32 use_clock, req_seq;
static char cfg_ip[64], cfg_share[128], cfg_user[64], cfg_pass[64];
static char last_error[128];
static volatile u32 errors;             /* times last_error was set (smb2dev_stats) */
static smb2dev_stats_t stats;
static smb_block blocks[SMB_BLOCKS];
static smb_file *open_files[SMB_OPEN_MAX];

static void locks_init(void);

#ifdef PERF_PROF
static void lockev_note(char kind, u64 wait_us, u64 hold_us)
{
	if (wait_us < 10000 && hold_us < 10000)
		return;
	LWP_MutexLock(cache_lock);
	if (lockev_n < LOCKEV_MAX) {
		lockev[lockev_n].end_ms = (u32)(ticks_to_microsecs(gettime()) / 1000);
		lockev[lockev_n].wait_ms = (u32)(wait_us / 1000);
		lockev[lockev_n].hold_ms = (u32)(hold_us / 1000);
		lockev[lockev_n++].kind = kind;
	}
	LWP_MutexUnlock(cache_lock);
}
#endif

/* deps/libsmb2/lib/compat.c: what the sockets cost */
extern struct smb2_wii_counters {
	unsigned polls, recvs, sends;
	unsigned long long poll_us, recv_us, send_us, recv_bytes;
} smb2_wii_count;

/* "smb:/a/b" -> "a/b"; libsmb2 wants the path inside the share, and turns '/' into '\'. */
static const char *share_path(const char *path)
{
	const char *p = strchr(path, ':');
	p = p ? p + 1 : path;
	while (*p == '/')
		++p;
	return p;
}

/* Which file a block holds: the path, size and time, so a file changed on the server
 * does not match the blocks of the old one */
static u32 key_of(const char *path, u64 size, u64 mtime)
{
	u32 h = 2166136261u;
	const unsigned char *p;

	for (p = (const unsigned char *)path; *p; p++)
		h = (h ^ *p) * 16777619u;
	h = (h ^ (u32)size) * 16777619u;
	h = (h ^ (u32)(size >> 32)) * 16777619u;
	h = (h ^ (u32)mtime) * 16777619u;
	return h ? h : 1;
}

static void note_error(const char *what)
{
	snprintf(last_error, sizeof last_error, "%s: %s", what, ctx ? smb2_get_error(ctx) : "no context");
	errors++;
}

/* The connection is gone or replaced: every request queued or in flight is lost. Their callbacks may
 * still come (libsmb2 cancels them when the context goes); block_cb() ignores them. Lock held. */
static void fail_pending(void)
{
	int i;

	LWP_MutexLock(cache_lock);
	for (i = 0; i < SMB_BLOCKS; i++)
		if (blocks[i].state == B_PENDING) {
			blocks[i].state = B_FAILED;
			blocks[i].fh = NULL;
			blocks[i].queued = 0;
			failures++;
		}
	pending = 0;
	LWP_CondBroadcast(done_cond);
	LWP_MutexUnlock(cache_lock);
}

/* Make the context and connect it. Called with the lock held. */
static int connect_ctx(void)
{
	fail_pending();
	generation++;
	broken = 0;
	if (ctx)
		smb2_destroy_context(ctx);
	ctx = smb2_init_context();
	if (!ctx) {
		snprintf(last_error, sizeof last_error, "no memory for the SMB context");
		errors++;
		return -ENOMEM;
	}
	smb2_set_security_mode(ctx, SMB2_NEGOTIATE_SIGNING_ENABLED);
	smb2_set_version(ctx, SMB2_VERSION_ANY);
	smb2_set_timeout(ctx, SMB_TIMEOUT);
	if (cfg_user[0])
		smb2_set_user(ctx, cfg_user);
	if (cfg_pass[0])
		smb2_set_password(ctx, cfg_pass);
	if (smb2_connect_share(ctx, cfg_ip, cfg_share, cfg_user[0] ? cfg_user : NULL) < 0) {
		note_error("connect");
		smb2_destroy_context(ctx);
		ctx = NULL;
		fail_pending();   /* a request written down during the connect has no context to go to: submit_queued() stops on a NULL ctx */
		return -EIO;
	}
	return 0;
}

/* The connection is gone: connect again and open every open file again. Lock held. */
static int reconnect_all(void)
{
	struct smb2fh *fh;
	int i;

	LWP_MutexLock(cache_lock);
	stats.reconnects++;
	LWP_MutexUnlock(cache_lock);
	if (connect_ctx() < 0)
		return -1;
	for (i = 0; i < SMB_OPEN_MAX; i++) {
		smb_file *o = open_files[i];
		if (!o)
			continue;
		fh = smb2_open(ctx, o->path, O_RDONLY);
		if (!fh)
			note_error("open after reconnect");
		LWP_MutexLock(cache_lock);   /* a reader of the cache takes the handle for a request */
		o->fh = fh;
		LWP_MutexUnlock(cache_lock);
	}
	return 0;
}

/* One read at an offset, whole, into buf, waiting for it: when no block can take it. `lock` held. */
static int pread_full(smb_file *f, u8 *buf, u32 len, u64 off)
{
	u32 got = 0;
	int retried = 0;
	u64 t0 = gettime();

	if (broken) {   /* the connection failed under the pump: start on a new one */
		retried = 1;
		if (reconnect_all() < 0 || !f->fh)
			return -1;
	}
	while (got < len) {
		int n = f->fh && ctx ? smb2_pread(ctx, f->fh, buf + got, len - got, off + got) : -ENOTCONN;
		if (n < 0) {
			note_error("read");
			if (retried++ || reconnect_all() < 0 || !f->fh)
				return -1;
			continue;
		}
		if (n == 0)
			break;   /* end of file */
		got += n;
		LWP_MutexLock(cache_lock);
		stats.requests++;
		LWP_MutexUnlock(cache_lock);
	}
	LWP_MutexLock(cache_lock);
	stats.bytes += got;
	stats.us += ticks_to_microsecs(diff_ticks(t0, gettime()));
	LWP_MutexUnlock(cache_lock);
	return (int)got;
}

/* pread_full() for a caller that holds only cache_lock or none (smb_read) */
static int net_pread_full(smb_file *f, u8 *buf, u32 len, u64 off)
{
	int n;

	LWP_MutexLock(lock);
	n = pread_full(f, buf, len, off);
	LWP_MutexUnlock(lock);
	return n;
}

#ifdef PERF_PROF
/* After a service step: the requests that were queued and are now on the wire have waited
 * from issue() to here. Whether the queue is empty is told by smb2_which_events(): it asks
 * for POLLOUT while there is anything to write. */
static void note_sent(void)
{
	static const u32 edge_us[SMB2DEV_SENDW_CLASSES - 1] = { 1000, 5000, 10000, 20000, 50000 };
	u64 now = gettime();
	int i, k;

	if (!ctx || (smb2_which_events(ctx) & POLLOUT))
		return;
	LWP_MutexLock(cache_lock);
	for (i = 0; i < SMB_BLOCKS; i++) {
		smb_block *b = &blocks[i];
		u32 us;

		if (b->state != B_PENDING || b->queued || b->sent)
			continue;
		b->sent = 1;
		us = (u32)ticks_to_microsecs(diff_ticks(b->t0, now));
		for (k = 0; k < SMB2DEV_SENDW_CLASSES - 1 && us >= edge_us[k]; k++)
			;
		stats.sendw_hist[k]++;
		stats.sendw_n++;
		stats.sendw_us += us;
		if (us > stats.sendw_max_us)
			stats.sendw_max_us = us;
	}
	LWP_MutexUnlock(cache_lock);
}
#define SMB_SENT() note_sent()
#else
#define SMB_SENT() do { } while (0)
#endif

/* libsmb2's I/O step with what the socket has (revents), under the lock: replies come in (block_cb),
 * queued requests go out on POLLOUT, timed-out ones fail. A failure loses every request in flight
 * and the context is not used again until a reconnect, as a late reply to a request given up on
 * could land in its block. Returns 0, or -1 once the connection is broken. */
static int service(int revents)
{
	if (!ctx || broken)
		return -1;
	if (smb2_service(ctx, revents) < 0) {
		note_error("read");
		broken = 1;
		fail_pending();
		return -1;
	}
	SMB_SENT();
	return 0;
}

/* A request ended (in smb2_service(), on whichever thread called it, with `lock` held) */
static void block_cb(struct smb2_context *c, int status, void *command_data, void *priv)
{
	u32 v = (u32)priv;
	smb_block *b = &blocks[v & (SMB_BLOCKS - 1)];

	(void)c;
	(void)command_data;
	LWP_MutexLock(cache_lock);
	if (b->state != B_PENDING || b->seq != v >> BLOCK_BITS) {
		LWP_MutexUnlock(cache_lock);
		return;   /* given up on by fail_pending(): the block has moved on */
	}
	if (status >= 0) {
		b->state = B_READY;
		b->len = (u32)status;
		stats.bytes += (u32)status;
		SMB_PROBE(stats.c_us[b->cause] += ticks_to_microsecs(diff_ticks(b->t0, gettime())));
	} else {
		b->state = B_FAILED;
		failures++;
		note_error("read");
	}
	b->fh = NULL;
	stats.req_us += ticks_to_microsecs(diff_ticks(b->t0, gettime()));
	SMB_PROBE(if (b->tix < TRACE_MAX) trace[b->tix].lat_ms = (u32)(ticks_to_microsecs(diff_ticks(b->t0, gettime())) / 1000) + 1);
	pending--;
	LWP_CondBroadcast(done_cond);
	LWP_MutexUnlock(cache_lock);
}

/* The block of this file that holds offset at, ready or on its way. cache_lock held. */
static smb_block *find_block(u32 key, u64 at)
{
	int i;

	for (i = 0; i < SMB_BLOCKS; i++) {
		smb_block *b = &blocks[i];
		if ((b->state == B_PENDING || b->state == B_READY) && b->key == key
		    && at >= b->off && at < b->off + b->len)
			return b;
	}
	return NULL;
}

/* A block to reuse (smbc_victim(): stale blocks before the ones a reader is about to need). The
 * readers are the open files that have asked for something. cache_lock held. */
static smb_block *victim(void)
{
	smbc_block view[SMB_BLOCKS];
	smbc_reader readers[SMB_OPEN_MAX];
	int i, nr = 0, v;

	for (i = 0; i < SMB_BLOCKS; i++) {
		view[i].key = blocks[i].key;
		view[i].off = blocks[i].off;
		view[i].used = blocks[i].used;
		view[i].state = blocks[i].buf ? blocks[i].state : B_PENDING;   /* no buffer: never chosen */
	}
	for (i = 0; i < SMB_OPEN_MAX; i++)
		if (open_files[i] && open_files[i]->at != NO_READ) {
			readers[nr].key = open_files[i]->key;
			readers[nr++].at = open_files[i]->at;
		}
	/* read_ahead() asks for STREAM_AHEAD blocks from the end of a read; a sector that straddles a grid line
	 * ends one block on, so the reader's window reaches STREAM_AHEAD + 1 blocks past its own */
	v = smbc_victim(view, SMB_BLOCKS, readers, nr, SMB_BLOCK, STREAM_AHEAD + 1);
	return v < 0 ? NULL : &blocks[v];
}

#ifdef PERF_PROF
static u32 now_ms(void)
{
	return (u32)(ticks_to_microsecs(gettime()) / 1000);
}

/* The cache as a request finds it: blocks read, and blocks held that nothing has read yet */
static void count_ready(u8 *untouched, u8 *touched)
{
	int i;

	*untouched = *touched = 0;
	for (i = 0; i < SMB_BLOCKS; i++)
		if (blocks[i].state == B_READY)
			++*(blocks[i].touched ? touched : untouched);
}

/* b is about to be reused for a request at (key, off): what is lost with it (smb2dev_trace_t.evict),
 * and whether this request fetches again a block lost lately (refetch_ms). cache_lock held. */
static void probe_evict(const smb_block *b, u32 key, u64 off, u8 *evict, u32 *refetch_ms)
{
	u32 ms = now_ms();
	unsigned i;

	*evict = b->state == B_READY ? (b->touched ? 1 : 2) : 0;
	*refetch_ms = 0;
	for (i = 0; i < TOMB_MAX; i++)
		if (tomb[i].key == key && tomb[i].off == off && tomb[i].ms) {
			*refetch_ms = ms - tomb[i].ms + 1;
			tomb[i].ms = 0;
		}
	if (b->state == B_READY) {
		tomb[tomb_n % TOMB_MAX].key = b->key;
		tomb[tomb_n % TOMB_MAX].off = b->off;
		tomb[tomb_n % TOMB_MAX].ms = ms;
		tomb_n++;
	}
}

static u32 trace_request(u64 off, u32 len, int cause, u8 evict, u32 refetch_ms)
{
	smb2dev_trace_t *t;

	if (trace_n >= TRACE_MAX) {
		trace_dropped++;
		return TRACE_MAX;
	}
	t = &trace[trace_n];
	memset(t, 0, sizeof *t);
	t->ms = now_ms();
	t->off = off;
	t->len = len;
	t->cause = (u8)cause;
	t->pend = (u8)pending;
	t->evict = evict;
	t->refetch_ms = refetch_ms;
	count_ready(&t->ready_untouched, &t->ready_touched);
	return trace_n++;
}

/* The emulated drive's poll of the sector it wants next (smb2dev_cread() with no buffer) says "not
 * yet" or "ready": an episode runs from the first "not yet" to the next "ready", the time the
 * drive's read was put off and an XA stream, which has no buffer past the sector in play, was silent.
 * why: the block the sector waits on when it begins (NULL: none, then off is the sector). cache_lock held. */
static void probe_stall(const smb_file *f, const smb_block *why, u64 off, int ready)
{
	static u8 open;
	static smb2dev_stall_t cur;

	if (!ready && !open) {
		open = 1;
		memset(&cur, 0, sizeof cur);
		cur.ms = now_ms();
		cur.off = why ? why->off : off;
		cur.blk = why ? 1 : 0;
		cur.cause = why ? why->cause : 0;
		cur.req = why ? why->tix : TRACE_MAX;
		cur.age_ms = why && why->state == B_PENDING ? (u32)(ticks_to_microsecs(diff_ticks(why->t0, gettime())) / 1000) : 0;
		cur.pend = (u8)pending;
		cur.xa = g_perf.xa_stream_on != 0;
		count_ready(&cur.ready_untouched, &cur.ready_touched);
		if (why) {   /* the blocks that follow the one waited on, in a row: how far ahead the reader stood */
			const smb_block *n;
			u64 g = why->off + SMB_BLOCK;

			while ((n = find_block(f->key, g)) && (n->state == B_READY || n->state == B_PENDING)) {
				++*(n->state == B_READY ? &cur.ahead_ready : &cur.ahead_pend);
				g += SMB_BLOCK;
			}
		}
	} else if (ready && open) {
		open = 0;
		cur.dur_ms = now_ms() - cur.ms;
		if (cur.dur_ms < 10)
			return;   /* under a sector's time: not heard */
		if (stall_n < STALL_MAX)
			stalls[stall_n++] = cur;
		else
			stall_dropped++;
	}
}
#endif

/* Ask for a read of len bytes at off into a block, without waiting for it: the block is written down
 * (pending, queued) and the pump hands it to libsmb2 and sends it (submit_queued), so this never
 * touches the context. cache_lock held. */
static smb_block *issue(smb_file *f, u64 off, u32 len, int cause)
{
	smb_block *b;
#ifdef PERF_PROF
	u8 evict;
	u32 refetch_ms;
#endif

	if (off >= f->size || !f->fh || !mounted || !ctx || broken || pump_thread == LWP_THREAD_NULL)
		return NULL;   /* the caller reads synchronously; on a broken connection that fails
		                * and connects again. !mounted: unmount() fails what is pending and then
		                * spends seconds closing the share; a request written down meanwhile would
		                * never be answered or failed */
	if (len > f->size - off)
		len = (u32)(f->size - off);
	b = victim();
	if (!b)
		return NULL;   /* every block is in flight */
	if (b->state == B_READY && !b->touched)
		SMB_PROBE(stats.c_waste[b->cause] += b->len);
	SMB_PROBE(probe_evict(b, f->key, off, &evict, &refetch_ms));
	b->cause = (u8)cause;
	b->state = B_PENDING;
	b->key = f->key;
	b->off = off;
	b->len = len;
	b->fh = f->fh;
	b->used = ++use_clock;
	b->touched = 0;
	b->seq = ++req_seq & SEQ_MASK;
	b->t0 = gettime();
	b->sent = 0;
	b->queued = 1;
	SMB_PROBE(b->tix = trace_request(off, len, cause, evict, refetch_ms));
	stats.c_req[cause]++;
	stats.c_bytes[cause] += len;
	pending++;
	if ((unsigned)pending > stats.inflight_max)
		stats.inflight_max = pending;
	stats.requests++;
	if (f->sub)
		stats.sm_req_bytes += len;
	LWP_CondSignal(work_cond);
	return b;
}

/* Hand the queued blocks to libsmb2, and send them. The pump, with `lock` held. The pump is
 * usually inside its poll, which asked for POLLIN alone, so a request waits for that poll to end
 * (PUMP_POLL_MS at most) and is sent at once after it (the socket does not block; what it will
 * not take stays queued for the next poll), and behind a reply the pump is taking (20-25 ms). So a
 * request leaves later than when the emulation thread sent it itself, in smb2dev_cread(): 14 ms on
 * average, a third of them 20 ms and more, against 3.9 ms (chain ctr_smb_sd, LRWii, 11-20, share leg;
 * perf.log "smbsend"). But that send was a socket call of 3 ms and more, up to 30, on the thread that
 * runs the game, and the game's waits for blocks got shorter, not longer (40 waits, 1.0-1.2 s in all
 * against 2.9 s with the one lock). */
static void submit_queued(void)
{
	int i, sent = 0;

	for (i = 0; i < SMB_BLOCKS && ctx && !broken; i++) {
		smb_block *b = &blocks[i];
		struct smb2fh *fh = NULL;
		u32 len = 0, seq = 0, key = 0, j;
		u64 off = 0;
		int ok, bad;

		LWP_MutexLock(cache_lock);
		if (b->state == B_PENDING && b->queued) {
			b->queued = 0;
			fh = b->fh;
			key = b->key;
			len = b->len;
			off = b->off;
			seq = b->seq;
		}
		LWP_MutexUnlock(cache_lock);
		if (!len)
			continue;
		/* a handle that reconnect_all() replaced after the request was written down is not one any more
		 * (open_files[] changes under `lock`, which the pump holds; the key too, as a new handle may
		 * sit at the address of the old one) */
		for (j = 0, ok = 0; j < SMB_OPEN_MAX; j++)
			ok |= open_files[j] && open_files[j]->fh == fh && open_files[j]->key == key;
		bad = !ok ? 0 : smb2_pread_async(ctx, fh, b->buf, len, off, block_cb,
		                                 (void *)((seq << BLOCK_BITS) | (u32)i)) < 0;
		if (!ok || bad) {
			/* A stale handle is no sign of a bad connection (it is the new one that replaced it), so
			 * only a failed request counts as a failure: smb_read() connects again on those. */
			if (bad)
				note_error("read");
			LWP_MutexLock(cache_lock);
			if (b->state == B_PENDING && b->seq == seq) {
				b->state = B_FAILED;
				b->fh = NULL;
				failures += bad;
				pending--;
				LWP_CondBroadcast(done_cond);
			}
			LWP_MutexUnlock(cache_lock);
			continue;
		}
		sent++;
	}
	if (sent)
		service(POLLOUT);
}

/* Have the blocks that cover pos to pos + span requested. cache_lock held. */
static void top_up(smb_file *f, u64 pos, u32 span, int cap, int cause)
{
	u64 end = pos + span, g;

	if (end > f->size)
		end = f->size;
	/* Blocks sit on a grid of SMB_BLOCK: a sector read at any offset, and a read-ahead from
	 * wherever, ask for the same blocks, so none is fetched twice (blocks at arbitrary
	 * offsets overlapped: 7x the bytes the game used, 2026-11-16). */
	for (g = pos & ~(u64)(SMB_BLOCK - 1); g < end; g += SMB_BLOCK) {
		u64 left = f->size - g;

		if (find_block(f->key, g))
			continue;
		if (pending >= cap || !issue(f, g, left > SMB_BLOCK ? SMB_BLOCK : (u32)left, cause))
			break;
	}
}

/* The blocks after a read that ended at `end`, while the game uses what it got. A reader that
 * has gone on sequentially for STREAM_RUN bytes (XA speech, an FMV, CD-DA: 75-150 sectors a
 * second, for as long as it plays) gets STREAM_AHEAD blocks: with one request ahead the
 * share's latency (35 ms idle, 150 ms with the stream running, 2026-11-15) is more than the
 * 46-93 ms a block holds of a 2x or 1x stream, and the game waits on every block. After a
 * jump (f->run is 0) the reader is not streaming and costs one block again. cache_lock held. */
static void read_ahead(smb_file *f, u64 end)
{
	int stream = f->run >= STREAM_RUN;

	top_up(f, end, (stream ? STREAM_AHEAD : 1) * SMB_BLOCK, AHEAD_INFLIGHT, stream ? SMB_C_FAR : SMB_C_NEAR);
}

static int smb_open(struct _reent *r, void *fs, const char *path, int flags, int mode)
{
	smb_file *f = (smb_file *)fs;
	struct smb2_stat_64 st;
	int i;

	(void)mode;
	if ((flags & O_ACCMODE) != O_RDONLY) {
		r->_errno = EROFS;   /* games and folders are only read */
		return -1;
	}
	memset(f, 0, sizeof(*f));
	f->at = NO_READ;
	snprintf(f->path, sizeof f->path, "%s", share_path(path));
	LWP_MutexLock(lock);
	if (!mounted || !ctx || smb2_stat(ctx, f->path, &st) < 0 || st.smb2_type == SMB2_TYPE_DIRECTORY
	    || !(f->fh = smb2_open(ctx, f->path, O_RDONLY))) {
		LWP_MutexUnlock(lock);
		r->_errno = mounted ? ENOENT : ENODEV;
		return -1;
	}
	f->size = st.smb2_size;
	f->key = key_of(f->path, st.smb2_size, st.smb2_mtime);
	/* A file nobody has open starts with no blocks: a game opened again reads afresh, and a
	 * chained A/B run of the same game starts each run alike. */
	LWP_MutexLock(cache_lock);
	for (i = 0; i < SMB_OPEN_MAX; i++)
		if (open_files[i] && open_files[i]->key == f->key)
			break;
	if (i == SMB_OPEN_MAX)
		for (i = 0; i < SMB_BLOCKS; i++)
			if (blocks[i].key == f->key && blocks[i].state == B_READY)
				blocks[i].state = B_FREE;
	for (i = 0; i < SMB_OPEN_MAX; i++)
		if (!open_files[i]) {
			open_files[i] = f;
			break;
		}
	LWP_MutexUnlock(cache_lock);
	LWP_MutexUnlock(lock);
	return (int)f;
}

static int smb_close(struct _reent *r, void *fd)
{
	smb_file *f = (smb_file *)fd;
	int i, busy = 1, tries;
	u32 gen;

	(void)r;
	/* First out of open_files[]: from then on no read of the cache (smb2dev_cread() finds its file
	 * there) writes down a request on this handle, and submit_queued() fails those already queued. */
	LWP_MutexLock(lock);
	LWP_MutexLock(cache_lock);
	for (i = 0; i < SMB_OPEN_MAX; i++)
		if (open_files[i] == f)
			open_files[i] = NULL;
	gen = generation;
	LWP_MutexUnlock(cache_lock);
	LWP_MutexUnlock(lock);
	/* A reply still on its way names this handle (libsmb2's read callback writes to it), so
	 * those come in first: the pump takes them while this waits, with `lock` free. */
	LWP_MutexLock(cache_lock);
	for (tries = 0; busy && tries < SMB_TIMEOUT * 5; tries++) {
		struct timespec ts = { 0, 200 * 1000 * 1000 };
		busy = 0;
		for (i = 0; i < SMB_BLOCKS; i++)
			if (blocks[i].state == B_PENDING && blocks[i].fh == f->fh)
				busy = 1;
		if (busy)
			LWP_CondTimedWait(done_cond, cache_lock, &ts);
	}
	LWP_MutexUnlock(cache_lock);
	LWP_MutexLock(lock);
	/* a new context (reconnect_all() skips a file that is out of open_files[]) took the handle with it */
	if (f->fh && ctx && !busy && gen == generation)
		smb2_close(ctx, f->fh);
	LWP_MutexUnlock(lock);
	memset(f, 0, sizeof(*f));
	return 0;
}

static ssize_t smb_read(struct _reent *r, void *fd, char *ptr, size_t len)
{
	smb_file *f = (smb_file *)fd;
	size_t done = 0;
	int retried = 0, small;

	if (f->pos >= f->size || !len)
		return 0;
	if (len > f->size - f->pos)
		len = (size_t)(f->size - f->pos);

	LWP_MutexLock(cache_lock);   /* `lock` only where the context is called (net_pread_full, reconnect_all) */
	small = len < SMB_BLOCK;
	if (f->pos != f->last_end)
		stats.jumps++;
	if (small)
		stats.sm_reads++;
	else
		stats.big_reads++;
	f->run = f->pos == f->last_end ? f->run + len : 0;
	while (done < len) {
		u64 at = f->pos + done;
		u32 want = len - done < SMB_BLOCK ? (u32)(len - done) : SMB_BLOCK;
		u32 span = len - done < READ_SPAN_MAX ? (u32)(len - done) : READ_SPAN_MAX;
		smb_block *b;
		u32 k;

		f->at = at;
		/* The blocks this read touches, whole and on the grid, so the reads that follow hit
		 * them: a short read (the .sub file's 2 KB buffer, at scattered but moving-on
		 * positions) once cost a round trip of its own size each, and a read-ahead of
		 * 128 KB (Gex 2: 29 MB of requests for 309 reads, 2026-11-15). */
		top_up(f, at, span, DEMAND, small ? SMB_C_SUB : SMB_C_MISS);
		b = find_block(f->key, at);
		if (!b) {
			/* every block in flight, or no pump: read it here and wait */
			int n;

			LWP_MutexUnlock(cache_lock);
			n = net_pread_full(f, (u8 *)ptr + done, want, at);
			LWP_MutexLock(cache_lock);
			if (n <= 0)
				break;
			done += n;
			continue;
		}
		if (b->state == B_PENDING) {
			struct timespec ts = { 1, 0 };
			u32 failed = failures;
			u64 t0 = gettime();

			stats.waits++;
			LWP_CondTimedWait(done_cond, cache_lock, &ts);   /* the pump takes the reply meanwhile */
			{
				u64 w = ticks_to_microsecs(diff_ticks(t0, gettime()));
				stats.us += w;
				if (small) {
					stats.sm_waits++;
					stats.sm_us += w;
				} else {
					stats.big_waits++;
					stats.big_us += w;
				}
			}
			if (failures != failed && !find_block(f->key, at)) {
				/* this request failed: the connection is gone. Connect again, once. */
				int lost;

				LWP_MutexUnlock(cache_lock);
				LWP_MutexLock(lock);
				lost = retried++ || reconnect_all() < 0 || !f->fh;
				LWP_MutexUnlock(lock);
				LWP_MutexLock(cache_lock);
				if (lost)
					break;
			}
			continue;   /* look again: answered, failed, or still on its way */
		}
		k = (u32)(b->off + b->len - at);
		if (!k)
			break;   /* end of file */
		if (k > len - done)
			k = len - done;
		memcpy(ptr + done, b->buf + (at - b->off), k);
		b->used = ++use_clock;
		b->touched = 1;
		stats.cache_hits++;
		done += k;
	}
	f->last_end = f->pos + done;
	if (small)   /* the block round the end of this read and the one after it, nothing more */
		top_up(f, (f->pos + done) & ~(u64)(SMB_BLOCK - 1), 2 * SMB_BLOCK, AHEAD_INFLIGHT, SMB_C_SUB);
	else
		read_ahead(f, f->pos + done);
	LWP_MutexUnlock(cache_lock);
	if (!done && len) {
		r->_errno = EIO;
		return -1;
	}
	f->pos += done;
	return (ssize_t)done;
}

int smb2dev_cread(const char *path, unsigned long long off, void *dst, unsigned len, int use)
{
	smb_file *f = NULL;
	const char *sp;
	u64 at, end;
	int i, ready = 1;
#ifdef PERF_PROF
	const smb_block *why = NULL;   /* the first block the sector waits on */
	u64 t_enter, t_locked;
#endif

	if (!mounted || !len)
		return -1;
	sp = share_path(path);
	SMB_PROBE(t_enter = gettime());
	LWP_MutexLock(cache_lock);   /* not `lock`: the emulation thread never waits for the network */
	SMB_PROBE(t_locked = gettime());
	for (i = 0; i < SMB_OPEN_MAX; i++)
		if (open_files[i] && !strcmp(open_files[i]->path, sp)) {
			f = open_files[i];
			break;
		}
	if (f) {
		f->sub = use == SMB2DEV_SUB;
		f->at = off;   /* a jump moves the window: the blocks of the place the game left are stale */
	}
	if (f && !dst && off < f->size && off + len > f->size)
		len = (unsigned)(f->size - off);   /* a fetch ahead of the last window: only what is there */
	if (!f || off >= f->size || off + len > f->size || !ctx || broken || pump_thread == LWP_THREAD_NULL) {
		LWP_MutexUnlock(cache_lock);
		return -1;
	}
	/* blocks sit on a grid of SMB_BLOCK */
	for (at = off, end = off + len; at < end; ) {
		smb_block *b = find_block(f->key, at);

		if (!b) {
			top_up(f, at, (u32)(end - at), DEMAND, f->sub ? SMB_C_SUB : SMB_C_MISS);   /* the sector blocks: two when it straddles a grid line */
			if (!f->sub)   /* a drive command that reads here goes on after it; the .sub's reader asks for its next window itself */
				top_up(f, end, SMB_BLOCK, AHEAD_INFLIGHT, SMB_C_NEAR);
			b = find_block(f->key, at);
		}
		if (!b || b->state != B_READY || !b->len) {
			SMB_PROBE(if (ready) why = b);
			ready = 0;
			if (!b)
				break;   /* every block in flight: try again later */
			at = b->off + (b->len ? b->len : SMB_BLOCK);
			continue;
		}
		b->used = ++use_clock;
		at = b->off + b->len;
	}
	if (ready && dst) {
		u32 done = 0;

		while (done < len) {
			smb_block *b = find_block(f->key, off + done);
			u32 k;

			if (!b || b->state != B_READY) {   /* evicted meanwhile: cannot happen under cache_lock */
				ready = 0;
				break;
			}
			k = (u32)(b->off + b->len - (off + done));
			if (k > len - done)
				k = len - done;
			memcpy((u8 *)dst + done, b->buf + (off + done - b->off), k);
			b->touched = 1;
			done += k;
		}
		if (ready) {
			stats.cache_hits++;
			f->run = off == f->last_end ? f->run + len : 0;
			f->last_end = off + len;
			if (!f->sub)
				read_ahead(f, off + len);
		}
	}
	SMB_PROBE(if (!dst && use == SMB2DEV_MAIN) probe_stall(f, why, off, ready));
	LWP_MutexUnlock(cache_lock);
	SMB_PROBE(cread_t.calls++; cread_note(cread_t.wait_over, &cread_t.wait_max_us, ticks_to_microsecs(diff_ticks(t_enter, t_locked)));
	          cread_note(cread_t.call_over, &cread_t.call_max_us, ticks_to_microsecs(diff_ticks(t_enter, gettime())));
	          lockev_note('c', ticks_to_microsecs(diff_ticks(t_enter, t_locked)), ticks_to_microsecs(diff_ticks(t_locked, gettime()))));
	return ready;
}

static off_t smb_seek(struct _reent *r, void *fd, off_t pos, int dir)
{
	smb_file *f = (smb_file *)fd;
	s64 to;

	switch (dir) {
	case SEEK_SET: to = pos; break;
	case SEEK_CUR: to = (s64)f->pos + pos; break;
	case SEEK_END: to = (s64)f->size + pos; break;
	default: r->_errno = EINVAL; return -1;
	}
	if (to < 0) {
		r->_errno = EINVAL;
		return -1;
	}
	f->pos = (u64)to;
	return (off_t)to;
}

/* The pump: hands the queued requests to libsmb2 and services the socket while they are in
 * flight, so their replies come in while the game runs. It waits in IOS's poll without `lock`;
 * the replies are taken in smb2_service() with it. Callers of the synchronous calls (stat, open, a
 * folder listing) service the same socket while they wait, under the lock, and take replies for the
 * pump's requests as they come. It sleeps with cache_lock (pending is that lock's). */
static void *pump_main(void *arg)
{
	struct pollsd p;
	s32 n;
	u32 gen;
	u64 t0;
#ifdef PERF_PROF
	u64 t_svc;
#endif

	(void)arg;
	for (;;) {
		LWP_MutexLock(cache_lock);
		while (!pending || !ctx)
			LWP_CondWait(work_cond, cache_lock);
		LWP_MutexUnlock(cache_lock);
		LWP_MutexLock(lock);
		if (!ctx) {   /* unmounted meanwhile */
			LWP_MutexUnlock(lock);
			continue;
		}
		submit_queued();
		p.socket = smb2_get_fd(ctx);
		p.events = smb2_which_events(ctx);
		p.revents = 0;
		gen = generation;
		LWP_MutexUnlock(lock);
		t0 = gettime();
		if (p.socket >= 0)
			n = net_poll(&p, 1, PUMP_POLL_MS);
		else {
			usleep(PUMP_POLL_MS * 1000);
			n = 0;
		}
		LWP_MutexLock(lock);
		LWP_MutexLock(cache_lock);
		stats.pump_polls++;
		stats.pump_poll_us += ticks_to_microsecs(diff_ticks(t0, gettime()));
		LWP_MutexUnlock(cache_lock);
		/* with no event too: libsmb2 times out lost requests in smb2_service() */
		if (gen == generation) {
			SMB_PROBE(t_svc = gettime());
			service(n > 0 ? p.revents : 0);
			SMB_PROBE(lockev_note('p', 0, ticks_to_microsecs(diff_ticks(t_svc, gettime()))));
		}
		LWP_MutexUnlock(lock);
	}
	return NULL;
}

static void fill_stat(struct stat *st, const struct smb2_stat_64 *s)
{
	memset(st, 0, sizeof(*st));
	st->st_mode = s->smb2_type == SMB2_TYPE_DIRECTORY ? (S_IFDIR | 0555) : (S_IFREG | 0444);
	st->st_size = (off_t)s->smb2_size;
	st->st_nlink = 1;
	st->st_mtime = (time_t)s->smb2_mtime;
	st->st_blksize = SMB_BLOCK;
}

static int smb_fstat(struct _reent *r, void *fd, struct stat *st)
{
	smb_file *f = (smb_file *)fd;

	(void)r;
	memset(st, 0, sizeof(*st));
	st->st_mode = S_IFREG | 0444;
	st->st_size = (off_t)f->size;
	st->st_nlink = 1;
	st->st_blksize = SMB_BLOCK;
	return 0;
}

static int smb_stat(struct _reent *r, const char *path, struct stat *st)
{
	struct smb2_stat_64 s;
	const char *p = share_path(path);
	int ret;

	LWP_MutexLock(lock);
	if (!mounted || !ctx) {
		LWP_MutexUnlock(lock);
		r->_errno = ENODEV;
		return -1;
	}
	if (!*p) {   /* the share itself */
		LWP_MutexUnlock(lock);
		memset(st, 0, sizeof(*st));
		st->st_mode = S_IFDIR | 0555;
		return 0;
	}
	ret = smb2_stat(ctx, p, &s);
	LWP_MutexUnlock(lock);
	if (ret < 0) {
		r->_errno = ENOENT;
		return -1;
	}
	fill_stat(st, &s);
	return 0;
}

static DIR_ITER *smb_diropen(struct _reent *r, DIR_ITER *ds, const char *path)
{
	smb_dir *d = (smb_dir *)ds->dirStruct;

	LWP_MutexLock(lock);
	d->dir = mounted && ctx ? smb2_opendir(ctx, share_path(path)) : NULL;
	if (!d->dir && ctx)
		note_error("opendir");
	LWP_MutexUnlock(lock);
	if (!d->dir) {
		r->_errno = ENOENT;
		return NULL;
	}
	return ds;
}

static int smb_dirreset(struct _reent *r, DIR_ITER *ds)
{
	smb_dir *d = (smb_dir *)ds->dirStruct;

	(void)r;
	LWP_MutexLock(lock);
	if (d->dir && ctx)
		smb2_rewinddir(ctx, d->dir);
	LWP_MutexUnlock(lock);
	return 0;
}

static int smb_dirnext(struct _reent *r, DIR_ITER *ds, char *filename, struct stat *st)
{
	smb_dir *d = (smb_dir *)ds->dirStruct;
	struct smb2dirent *e;

	LWP_MutexLock(lock);
	e = d->dir && ctx ? smb2_readdir(ctx, d->dir) : NULL;
	if (e) {
		snprintf(filename, NAME_MAX, "%s", e->name);
		if (st)
			fill_stat(st, &e->st);
	}
	LWP_MutexUnlock(lock);
	if (!e) {
		r->_errno = ENOENT;   /* the end of the folder */
		return -1;
	}
	return 0;
}

static int smb_dirclose(struct _reent *r, DIR_ITER *ds)
{
	smb_dir *d = (smb_dir *)ds->dirStruct;

	(void)r;
	LWP_MutexLock(lock);
	if (d->dir && ctx)
		smb2_closedir(ctx, d->dir);
	d->dir = NULL;
	LWP_MutexUnlock(lock);
	return 0;
}

#ifdef PERF_PROF
/* The raw-read benchmark (smb2dev.h): what the link and the NAS give with nothing of the emulator
 * in the way. It reads the largest file of a folder with libsmb2's own requests, one pattern at a
 * time, on the calling thread with the lock held (the pump has no requests of its own to service
 * meanwhile). Each request's latency runs from its issue to its reply being taken, the same span
 * as the game's req_us. */
#define BENCH_SLOTS    4
#define BENCH_LAT_MAX  600           /* latencies kept per pattern run */
#define BENCH_RUN_MS   8000
#define BENCH_ROUNDS   2
#define BENCH_LOG_MAX  (24 * 1024)
#define BENCH_EDGES    5
static struct { u64 t0, off; u8 *buf; int busy; } bslot[BENCH_SLOTS];
static u32 bench_lat[BENCH_LAT_MAX];
static unsigned bench_n, bench_fail, bench_reqs;
static u64 bench_bytes;
/* What the bytes were (test smb_bytes, scripts/smb_check.py): the sum, mod 2^32, of zlib's crc32 of each
 * reply seeded with the low 32 bits of its file offset. A sum, as the replies of four in flight may come
 * in any order; the seed ties each reply to where it was read from. The host sums the same over the
 * library's copy of the file (start=, reqs= and req= give every offset). */
static u32 bench_crc;
static char bench_log[BENCH_LOG_MAX];
static unsigned bench_log_n;

static void bench_say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void bench_say(const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(bench_log + bench_log_n, BENCH_LOG_MAX - bench_log_n, fmt, ap);
	va_end(ap);
	if (n > 0)
		bench_log_n = (bench_log_n + n < BENCH_LOG_MAX) ? bench_log_n + n : BENCH_LOG_MAX - 1;
}

static void bench_cb(struct smb2_context *c, int status, void *command_data, void *priv)
{
	unsigned i = (unsigned)priv;
	u32 us = (u32)ticks_to_microsecs(diff_ticks(bslot[i].t0, gettime()));

	(void)c;
	(void)command_data;
	bslot[i].busy = 0;
	if (status < 0) {
		bench_fail++;
		return;
	}
	bench_bytes += (u32)status;
	if (bench_n < BENCH_LAT_MAX)
		bench_lat[bench_n++] = us;
	bench_reqs++;
	bench_crc += (u32)crc32((uLong)(u32)bslot[i].off, bslot[i].buf, (uInt)status);
}

static int cmp_u32(const void *a, const void *b)
{
	u32 x = *(const u32 *)a, y = *(const u32 *)b;
	return x < y ? -1 : x > y;
}

/* One pattern for BENCH_RUN_MS: `depth` requests of len bytes kept in flight, reading on from *pos.
 * Lock held. */
static void bench_pattern(smb_file *f, u8 *buf, unsigned depth, u32 len, u64 *pos, int round)
{
	static const u32 edge_ms[BENCH_EDGES] = { 20, 40, 80, 160, 320 };
	u32 hist[BENCH_EDGES + 1] = { 0 };
	u64 t0 = gettime(), elapsed_us, pt, wait_us = 0, start = *pos;
	unsigned i, k, busy;
	struct smb2_wii_counters c0 = smb2_wii_count;   /* the socket calls this pattern cost */

	memset(bslot, 0, sizeof bslot);
	bench_n = bench_fail = bench_reqs = 0;
	bench_bytes = 0;
	bench_crc = 0;
	for (;;) {
		int open = ticks_to_millisecs(diff_ticks(t0, gettime())) < BENCH_RUN_MS && !broken && !bench_fail;
		struct pollsd p;
		s32 n;

		for (busy = 0, i = 0; i < depth; i++) {
			if (!bslot[i].busy && open) {
				if (*pos + len > f->size)
					*pos = 0;
				bslot[i].busy = 1;
				bslot[i].t0 = gettime();
				bslot[i].off = *pos;
				bslot[i].buf = buf + i * len;
				if (smb2_pread_async(ctx, f->fh, buf + i * len, len, *pos, bench_cb, (void *)i) < 0) {
					bslot[i].busy = 0;
					bench_fail++;
					open = 0;
				} else
					*pos += len;
			}
			busy += bslot[i].busy;
		}
		if (!busy || !ctx)
			break;
		if (service(POLLOUT) < 0)   /* libsmb2 only queued them: send now */
			break;
		p.socket = smb2_get_fd(ctx);
		p.events = smb2_which_events(ctx);
		p.revents = 0;
		pt = gettime();
		n = net_poll(&p, 1, PUMP_POLL_MS);
		wait_us += ticks_to_microsecs(diff_ticks(pt, gettime()));
		if (service(n > 0 ? p.revents : 0) < 0)
			break;
	}
	elapsed_us = ticks_to_microsecs(diff_ticks(t0, gettime()));
	bench_say("smbbench_ms: round=%d depth=%u req=%u", round, depth, (unsigned)len);   /* every request, in order */
	for (i = 0; i < bench_n; i++)
		bench_say("%c%u", i ? ',' : ' ', bench_lat[i] / 1000);
	bench_say("\n");
	qsort(bench_lat, bench_n, sizeof bench_lat[0], cmp_u32);
	for (i = 0; i < bench_n; i++) {
		for (k = 0; k < BENCH_EDGES && bench_lat[i] >= edge_ms[k] * 1000; k++)
			;
		hist[k]++;
	}
	bench_say("smbbench: round=%d depth=%u req=%u n=%u fail=%u kibs=%u p50_ms=%u p90_ms=%u max_ms=%u"
	          " hist_ms=<20/<40/<80/<160/<320/more:%u/%u/%u/%u/%u/%u"
	          " recvs=%u recv_ms=%llu recv_kib=%llu wait_ms=%llu elapsed_ms=%llu start=%llu reqs=%u bytes=%llu crc=%08x\n",
	          round, depth, (unsigned)len, bench_n, bench_fail,
	          elapsed_us ? (unsigned)(bench_bytes * 1000000ull / 1024 / elapsed_us) : 0,
	          bench_n ? bench_lat[bench_n / 2] / 1000 : 0, bench_n ? bench_lat[bench_n * 9 / 10] / 1000 : 0,
	          bench_n ? bench_lat[bench_n - 1] / 1000 : 0,
	          hist[0], hist[1], hist[2], hist[3], hist[4], hist[5],
	          smb2_wii_count.recvs - c0.recvs, (smb2_wii_count.recv_us - c0.recv_us) / 1000,
	          (smb2_wii_count.recv_bytes - c0.recv_bytes) / 1024, wait_us / 1000, elapsed_us / 1000,
	          start, bench_reqs, bench_bytes, (unsigned)bench_crc);
}

/* The folder's largest file, "dir/name": the disc image of a game's folder. Lock held. */
static int bench_pick(const char *dir, char *out, size_t outn, u64 *size)
{
	struct smb2dir *d = smb2_opendir(ctx, dir);
	struct smb2dirent *e;

	*size = 0;
	if (!d)
		return -1;
	while ((e = smb2_readdir(ctx, d)))
		if (e->st.smb2_type == SMB2_TYPE_FILE && e->st.smb2_size > *size) {
			*size = e->st.smb2_size;
			snprintf(out, outn, "%s/%s", dir, e->name);
		}
	smb2_closedir(ctx, d);
	return *size ? 0 : -1;
}

int smb2dev_bench(const char *dir)
{
	static const struct { unsigned depth; u32 len; } pat[] = { { 1, 16 * 1024 }, { 1, 64 * 1024 }, { 4, 16 * 1024 } };
	smb_file f;
	u8 *buf;
	u64 pos;
	int r, k;

	if (!mounted || !ctx)
		return -ENODEV;
	buf = (u8 *)memalign(32, BENCH_SLOTS * 64 * 1024);
	if (!buf)
		return -ENOMEM;
	memset(&f, 0, sizeof f);
	LWP_MutexLock(lock);
	if (bench_pick(share_path(dir), f.path, sizeof f.path, &f.size) < 0 || !(f.fh = smb2_open(ctx, f.path, O_RDONLY))) {
		note_error("bench open");
		LWP_MutexUnlock(lock);
		free(buf);
		return -ENOENT;
	}
	bench_say("smbbench: file=\"%s\" size=%llu pump_poll_ms=%d\n", f.path, f.size, PUMP_POLL_MS);
	for (r = 1; r <= BENCH_ROUNDS; r++)
		for (k = 0; k < (int)(sizeof pat / sizeof pat[0]); k++) {
			/* a region of its own per run: the NAS's read-ahead cache holds nothing of it */
			pos = (f.size / (BENCH_ROUNDS * 3 + 1)) * (u64)((r - 1) * 3 + k + 1) & ~(u64)(64 * 1024 - 1);
			bench_pattern(&f, buf, pat[k].depth, pat[k].len, &pos, r);
			/* The menu loop is not running: 6 x 8 s here, the mount rounds and the game's load passed the agent's
			 * 60 s watchdog on the LRWii (.runs/smbt_ref2_lr2, "no hbc_agent_alive() for 60 s"). */
			ws_alive();
		}
	if (ctx && !broken)
		smb2_close(ctx, f.fh);
	LWP_MutexUnlock(lock);
	free(buf);
	return 0;
}

#define MNT_ROUNDS 5
#define MNT_STATS  20

static u32 us_since(u64 t0)
{
	return (u32)ticks_to_microsecs(diff_ticks(t0, gettime()));
}

static int cmp_u32_n(u32 *v, unsigned n, unsigned pct)   /* sorts v; the value at pct % (n > 0) */
{
	qsort(v, n, sizeof v[0], cmp_u32);
	return n ? (int)v[n * pct / 100] : 0;
}

/* A bare TCP connect to the server's SMB port, closed at once: the network's part of a connect. The address is
 * numeric, as libsmb2's own getaddrinfo on the Wii (compat.c) takes it. */
static int tcp_connect_us(u32 *us)
{
	struct sockaddr_in sa;
	s32 fd, ret;
	u64 t0;

	memset(&sa, 0, sizeof sa);
	sa.sin_len = sizeof sa;
	sa.sin_family = AF_INET;
	sa.sin_port = htons(445);
	sa.sin_addr.s_addr = inet_addr(cfg_ip);
	fd = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
	if (fd < 0)
		return -1;
	t0 = gettime();
	ret = net_connect(fd, (struct sockaddr *)&sa, sizeof sa);
	*us = us_since(t0);
	net_close(fd);
	return ret < 0 ? -1 : 0;
}

int smb2dev_mount_bench(const char *dir)
{
	static char names[MNT_STATS][NAME_MAX + 1];
	static u32 stat_all[MNT_ROUNDS * MNT_STATS];
	static char parent[256], path[512], big[256];
	u32 step[5][MNT_ROUNDS], st[MNT_STATS];
	const char *d = share_path(dir), *slash = strrchr(d, '/');
	unsigned r, i, k, n = 0, ns, nall = 0, errors = 0;
	u64 size, t0;
	int big_ok;

	if (!mounted || !ctx)
		return -ENODEV;
	snprintf(parent, sizeof parent, "%.*s", slash ? (int)(slash - d) : 0, d);
	LWP_MutexLock(lock);
	for (i = 0; i < SMB_OPEN_MAX; i++)
		if (open_files[i]) {   /* a new context would leave its handle behind */
			LWP_MutexUnlock(lock);
			bench_say("smbmnt: skipped: a file of the share is open\n");
			return -EBUSY;
		}
	big_ok = bench_pick(d, big, sizeof big, &size) == 0;
	for (r = 0; r < MNT_ROUNDS; r++) {
		struct smb2dir *dh;
		struct smb2dirent *e;
		struct smb2fh *fh;
		unsigned err = 0;

		for (k = 0; k < 5; k++)
			step[k][r] = 0;
		if (tcp_connect_us(&step[0][r]) < 0)
			err |= 1;
		t0 = gettime();
		if (connect_ctx() < 0)
			err |= 2;
		step[1][r] = us_since(t0);
		ns = 0;
		if (ctx) {
			t0 = gettime();
			dh = smb2_opendir(ctx, parent);
			n = 0;
			if (dh) {
				while ((e = smb2_readdir(ctx, dh))) {
					if (ns < MNT_STATS && strcmp(e->name, ".") && strcmp(e->name, ".."))
						snprintf(names[ns++], sizeof names[0], "%s", e->name);
					n++;
				}
				smb2_closedir(ctx, dh);
			} else
				err |= 4;
			step[2][r] = us_since(t0);
			for (i = 0; i < ns; i++) {
				struct smb2_stat_64 s;

				snprintf(path, sizeof path, "%s%s%s", parent, parent[0] ? "/" : "", names[i]);
				t0 = gettime();
				if (smb2_stat(ctx, path, &s) < 0)
					err |= 8;
				st[i] = us_since(t0);
				stat_all[nall++] = st[i];
			}
			t0 = gettime();
			if (!big_ok || !(fh = smb2_open(ctx, big, O_RDONLY)))
				err |= 16;
			else
				smb2_close(ctx, fh);
			step[4][r] = us_since(t0);
		} else
			err |= 32;
		step[3][r] = cmp_u32_n(st, ns, 90);
		bench_say("smbmnt: round=%u connect_us=%u login_us=%u list_us=%u n=%u stat_n=%u stat_p50_us=%u stat_p90_us=%u"
		          " open_us=%u err=%u\n", r + 1, step[0][r], step[1][r], step[2][r], n, ns,
		          ns ? st[ns / 2] : 0, step[3][r], step[4][r], err);
		if (err) {
			errors++;
			if (err & 32)
				note_error("mount round");
		}
		ws_alive();   /* progress for the agent's watchdog, as in smb2dev_bench */
	}
	if (!ctx)   /* the last round's connect failed: the game still needs one */
		connect_ctx();
	for (k = 0; k < 5; k++)
		cmp_u32_n(step[k], MNT_ROUNDS, 90);
	bench_say("smbmnt: rounds=%u errors=%u connect_p90_us=%u login_p90_us=%u list_p90_us=%u stat_p90_us=%u open_p90_us=%u"
	          " n=%u stat_n=%u\n", MNT_ROUNDS, errors, step[0][MNT_ROUNDS * 9 / 10], step[1][MNT_ROUNDS * 9 / 10],
	          step[2][MNT_ROUNDS * 9 / 10], cmp_u32_n(stat_all, nall, 90), step[4][MNT_ROUNDS * 9 / 10], n, nall);
	LWP_MutexUnlock(lock);
	return errors ? -EIO : 0;
}

int smb2dev_drop(unsigned vblank, unsigned now, int force)
{
	s32 fd = -1, ret = -1;
	int pend = pending;   /* a heuristic read (cache_lock not taken): only when the drop goes */

	if (!pend && !force)
		return 0;   /* nothing in flight: wait for a vblank with a request out (S3 tests the in-flight failure) */
	LWP_MutexLock(lock);
	if (ctx)
		fd = smb2_get_fd(ctx);
	if (fd >= 0)
		ret = net_shutdown(fd, SHUT_RDWR);
	LWP_MutexUnlock(lock);
	bench_say("smbdrop: vblank=%u at=%u pending=%d fd=%d ret=%d\n", vblank, now, pend, (int)fd, (int)ret);
	return 1;
}

/* deps/libsmb2/lib/compat.c: the slow polls of the synchronous calls (mount, stat, open, listing) */
extern struct smb2_wii_slow_poll {
	unsigned long long tb;
	unsigned us, sends;
	int timo, ret;
	unsigned short events, revents;
} smb2_wii_slow[];
extern unsigned smb2_wii_slow_n, smb2_wii_out_polls;
extern unsigned long long smb2_wii_out_poll_us;

void smb2dev_bench_report(FILE *out)
{
	unsigned i;

	bench_log[bench_log_n] = 0;
	fputs(bench_log, out);
	bench_log_n = 0;
	/* totals since boot; the slow ones (>= 20 ms) since the last report, times from the first of them */
	fprintf(out, "smbpoll: out_polls=%u out_poll_us=%llu slow=%u\n", smb2_wii_out_polls,
	        smb2_wii_out_poll_us, smb2_wii_slow_n);
	for (i = 0; i < smb2_wii_slow_n; i++) {
		const struct smb2_wii_slow_poll *s = &smb2_wii_slow[i];

		fprintf(out, "smbpoll: #%u +%ums us=%u timo=%d ev=0x%x rev=0x%x ret=%d sends=%u\n", i,
		        (unsigned)(ticks_to_microsecs(diff_ticks(smb2_wii_slow[0].tb, s->tb)) / 1000), s->us,
		        s->timo, s->events, s->revents, s->ret, s->sends);
	}
	smb2_wii_slow_n = 0;   /* each report lists only the slow polls since the last one */
}
#endif /* PERF_PROF */

static const devoptab_t smb_devoptab = {
	"smb", sizeof(smb_file),
	smb_open, smb_close, NULL, smb_read, smb_seek, smb_fstat, smb_stat,
	NULL, NULL, NULL, NULL, NULL,
	sizeof(smb_dir), smb_diropen, smb_dirreset, smb_dirnext, smb_dirclose,
	NULL, NULL, NULL, NULL,
	NULL, NULL, NULL, NULL, NULL
};

int smb2dev_mount(const char *ip, const char *share, const char *user, const char *password)
{
	int ret, i;

	locks_init();
	LWP_MutexLock(lock);
	if (shut_down) {
		LWP_MutexUnlock(lock);
		return -ENODEV;
	}
	if (work_cond == LWP_COND_NULL) {
		LWP_CondInit(&work_cond);
		LWP_CondInit(&done_cond);
		for (i = 0; i < SMB_BLOCKS; i++)
			blocks[i].buf = (u8 *)memalign(32, SMB_BLOCK);
		if (LWP_CreateThread(&pump_thread, pump_main, NULL, NULL, 16 * 1024, PUMP_PRIO) != 0)
			pump_thread = LWP_THREAD_NULL;   /* reads then wait for each request */
	}
	snprintf(cfg_ip, sizeof cfg_ip, "%s", ip);
	snprintf(cfg_share, sizeof cfg_share, "%s", share);
	snprintf(cfg_user, sizeof cfg_user, "%s", user ? user : "");
	snprintf(cfg_pass, sizeof cfg_pass, "%s", password ? password : "");
	ret = connect_ctx();
	if (ret == 0 && !mounted) {
		AddDevice(&smb_devoptab);
		mounted = 1;
	}
	LWP_MutexUnlock(lock);
	return ret;
}

static void locks_init(void)
{
	if (lock == LWP_MUTEX_NULL)
		LWP_MutexInit(&lock, true);
	if (cache_lock == LWP_MUTEX_NULL)
		LWP_MutexInit(&cache_lock, true);
}

static void unmount(int final)
{
	locks_init();
	LWP_MutexLock(lock);
	if (final)
		shut_down = 1;
	if (mounted) {
		RemoveDevice("smb:");
		mounted = 0;
	}
	fail_pending();
	generation++;
	if (ctx) {
		/* A dead share would hold the program here for a full SMB_TIMEOUT per request (tree
		 * disconnect, then log off). A live one answers in milliseconds, so wait little. */
		smb2_set_timeout(ctx, UNMOUNT_TIMEOUT);
		smb2_disconnect_share(ctx);
		smb2_destroy_context(ctx);
		ctx = NULL;
	}
	LWP_MutexUnlock(lock);
}

void smb2dev_unmount(void)
{
	unmount(0);
}

/* The program is leaving: unmount, and refuse every later mount (the session thread may be
 * about to make a new one). The lock makes this safe against a mount in progress: it waits. */
void smb2dev_shutdown(void)
{
	unmount(1);
}

int smb2dev_mounted(void)
{
	return mounted;
}

const char *smb2dev_error(void)
{
	return last_error;
}

void smb2dev_stats(smb2dev_stats_t *out)
{
	int i;

	/* the report runs on the emulation thread while the pump thread counts: a 64-bit counter
	 * read half-way through its update would be torn. Every counter is cache_lock's, so the
	 * report does not wait for the network either. */
	if (cache_lock != LWP_MUTEX_NULL)
		LWP_MutexLock(cache_lock);
	*out = stats;
	for (i = 0; i < SMB_BLOCKS; i++)   /* blocks standing now, never read from */
		if (blocks[i].state == B_READY && !blocks[i].touched)
			out->c_waste[blocks[i].cause] += blocks[i].len;
	if (cache_lock != LWP_MUTEX_NULL)
		LWP_MutexUnlock(cache_lock);
	out->errors = errors;
	out->polls = smb2_wii_count.polls;
	out->recvs = smb2_wii_count.recvs;
	out->sends = smb2_wii_count.sends;
	out->poll_us = smb2_wii_count.poll_us;
	out->recv_us = smb2_wii_count.recv_us;
	out->send_us = smb2_wii_count.send_us;
	out->recv_bytes = smb2_wii_count.recv_bytes;
}

unsigned smb2dev_trace_dropped(void)
{
#ifdef PERF_PROF
	return trace_dropped;
#else
	return 0;
#endif
}

int smb2dev_trace(unsigned i, smb2dev_trace_t *out)
{
#ifdef PERF_PROF
	if (i >= trace_n)
		return 0;
	*out = trace[i];
	return 1;
#else
	(void)i; (void)out;
	return 0;
#endif
}

int smb2dev_lockev(unsigned i, smb2dev_lockev_t *out)
{
#ifdef PERF_PROF
	if (i >= lockev_n)
		return 0;
	*out = lockev[i];
	return 1;
#else
	(void)i; (void)out;
	return 0;
#endif
}

void smb2dev_cread_time(unsigned calls[1], unsigned wait_over[4], unsigned call_over[4], unsigned max_us[2])
{
#ifdef PERF_PROF
	memcpy(wait_over, cread_t.wait_over, sizeof cread_t.wait_over);
	memcpy(call_over, cread_t.call_over, sizeof cread_t.call_over);
	calls[0] = cread_t.calls;
	max_us[0] = cread_t.wait_max_us;
	max_us[1] = cread_t.call_max_us;
#else
	memset(wait_over, 0, 4 * sizeof *wait_over);
	memset(call_over, 0, 4 * sizeof *call_over);
	calls[0] = max_us[0] = max_us[1] = 0;
#endif
}

unsigned smb2dev_stall_dropped(void)
{
#ifdef PERF_PROF
	return stall_dropped;
#else
	return 0;
#endif
}

int smb2dev_stall(unsigned i, smb2dev_stall_t *out)
{
#ifdef PERF_PROF
	if (i >= stall_n)
		return 0;
	*out = stalls[i];
	return 1;
#else
	(void)i; (void)out;
	return 0;
#endif
}
