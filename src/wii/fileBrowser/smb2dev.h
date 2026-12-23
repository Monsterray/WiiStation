/**
 * WiiStation - smb2dev.h
 *
 * "smb:" as a device (fopen, opendir, stat) over libsmb2 (deps/libsmb2): SMB2 and SMB3, so
 * a current Samba or Windows share works as it is set up. It replaces libtinysmb, which
 * spoke only SMB1 and NTLMv1 -- both off by default on current servers.
 *
 * This program is free software; you can redistribute it and/
 * or modify it under the terms of the GNU General Public Li-
 * cence as published by the Free Software Foundation; either
 * version 2 of the Licence, or any later version.
**/

#ifndef SMB2DEV_H
#define SMB2DEV_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Connect to \\ip\share and add the "smb:" device. Returns 0, or a negative errno; then
 * smb2dev_error() says why in words. Blocks for up to the connect timeout. */
int  smb2dev_mount(const char *ip, const char *share, const char *user, const char *password);
void smb2dev_unmount(void);
void smb2dev_shutdown(void);   /* unmount for good: later mounts fail */
int  smb2dev_mounted(void);
const char *smb2dev_error(void);

/* What the share has cost so far: requests and the bytes they brought; us = the time the
 * game waited for data, over `waits` reads that had to; cache_hits = the copies from the
 * blocks; req_us = the requests' summed time in flight, inflight_max = most in flight at once;
 * the pump thread's polls and their time. */
#define SMB2DEV_SENDW_CLASSES 6

typedef struct {
	unsigned requests, cache_hits, reconnects, waits, inflight_max, pump_polls;
	unsigned errors;   /* times smb2dev_error()'s text was set, also to the same text */
	unsigned long long bytes, us, req_us, pump_poll_us;
	/* the socket calls under them (deps/libsmb2/lib/compat.c) */
	unsigned polls, recvs, sends;
	/* reads shorter than a block (a small stdio buffer: the .sub file) vs the rest */
	unsigned sm_reads, sm_waits, big_reads, big_waits, jumps;
	unsigned long long sm_us, big_us, sm_req_bytes;
	unsigned long long poll_us, recv_us, send_us, recv_bytes;
	/* per cause of a fetch (SMB_C_*): requests, bytes asked for, bytes of blocks that were
	 * evicted (or still stand) with no read ever copied from them, summed time in flight */
	unsigned c_req[4];
	unsigned long long c_bytes[4], c_waste[4], c_us[4];
	/* PERF_PROF: the time from a request's issue to its bytes leaving the outqueue (sendw_hist:
	 * under 1, 5, 10, 20, 50 ms, and over), the share's latency that is ours and not the network's */
	unsigned sendw_n, sendw_max_us, sendw_hist[SMB2DEV_SENDW_CLASSES];
	unsigned long long sendw_us;
} smb2dev_stats_t;
void smb2dev_stats(smb2dev_stats_t *out);

/* The fetch trace: the i-th request since the start (up to 4096). 0 when there is none, and in
 * a build without PERF_PROF, which keeps no trace. smb2dev_trace_dropped(): the requests after
 * the 4096th, which the trace does not hold. */
typedef struct {
	unsigned ms;                  /* time base, when the request went out */
	unsigned lat_ms;              /* until its reply was taken (+1; 0 = not yet) */
	unsigned len, refetch_ms;     /* refetch_ms: the block was evicted that long (+1) before; 0 = it was not */
	unsigned long long off;
	unsigned char cause, pend;    /* SMB_C_*, requests in flight before it */
	unsigned char evict;          /* the block it took: 0 free or failed, 1 read from, 2 never read from */
	unsigned char ready_untouched, ready_touched;   /* blocks held when it went out */
} smb2dev_trace_t;
unsigned smb2dev_trace_dropped(void);
int smb2dev_trace(unsigned i, smb2dev_trace_t *out);

/* The stalls: stretches of 10 ms and more during which the emulated drive's poll for its next sector
 * (smb2dev_cread() with no buffer) said "not yet" (up to 1024). What it waited on when the stall began:
 * blk 1 = a block (cause, age_ms since it was requested, req = its entry in the fetch trace, off),
 * 0 = none (off = the sector). */
typedef struct {
	unsigned ms, dur_ms, req, age_ms;
	unsigned long long off;
	unsigned char blk, cause, pend, ready_untouched, ready_touched;
	unsigned char ahead_ready, ahead_pend;   /* blocks in a row after the one waited on: held, in flight */
	unsigned char xa;                        /* an XA stream was playing: this is silence the player hears */
} smb2dev_stall_t;
/* smb2dev_cread() as the emulation thread sees it: calls, calls whose lock wait / whole time was over
 * 2, 5, 20 and 50 ms, and the longest of each (us) */
void smb2dev_cread_time(unsigned calls[1], unsigned wait_over[4], unsigned call_over[4], unsigned max_us[2]);
/* The long ones, one by one (>= 10 ms, up to 8192), on the stall clock: kind 'c' = a smb2dev_cread() on the
 * emulation thread (wait_ms for the lock it takes, then hold_ms with it), 'p' = the pump servicing the
 * socket (hold_ms; it holds the context's lock for all of it); end_ms = when it ended */
typedef struct { unsigned end_ms, wait_ms, hold_ms; char kind; } smb2dev_lockev_t;
int smb2dev_lockev(unsigned i, smb2dev_lockev_t *out);
unsigned smb2dev_stall_dropped(void);
int smb2dev_stall(unsigned i, smb2dev_stall_t *out);

/* Without waiting: copy bytes off..off+len of this open smb: file into dst from the block
 * cache (dst NULL: only check, and start fetching what is missing). use: what the bytes are for,
 * which only files the requests apart in the accounting: SMB2DEV_MAIN the image, wanted now by the
 * drive; SMB2DEV_AHEAD the image, a read about to start there (the drive's seek time still to run,
 * so nothing waits yet); SMB2DEV_SUB the disc's sub-channel (cdriso knows):
 * only the bytes asked for are fetched, nothing after them.
 *   1  = done; the bytes were in the cache (a read that returns 1 never waited for the share)
 *   0  = not in the cache yet, the fetch is under way: call again later
 *   -1 = not an open smb: file, off..off+len is not inside it, or the share is gone: the
 *        caller reads it its own way (stdio, which waits and reconnects)
 * The emulated CD drive (cdrom.c) puts its read off while this says 0, instead of blocking in
 * fread(). */
enum { SMB2DEV_MAIN, SMB2DEV_AHEAD, SMB2DEV_SUB };
int smb2dev_cread(const char *path, unsigned long long off, void *dst, unsigned len, int use);

#ifdef PERF_PROF
/* The raw-read benchmark (PERF_PROF builds only; a chain line with SmbBench=1 runs it before its
 * game starts, see scripts/chains/smb_bench.txt): reads the largest file of the share folder `dir`
 * with one request in flight at 16 KB, one at 64 KB and four at 16 KB, 8 s each, twice over, and
 * keeps per-request latency, a histogram and KiB/s as lines for perf.log ("smbbench:",
 * "smbbench_ms:"). Nothing of the emulator is in the path, so it separates the link and the NAS
 * from the stream pump. Returns 0 or a negative errno. */
int smb2dev_bench(const char *dir);
/* The mount rounds (a chain line with SmbBench=2, test smb_mount_timing): 5 times what the menu does to show a
 * game of the share: a bare TCP connect to port 445 (connect_us), libsmb2's whole connect (login_us: TCP,
 * negotiate, session setup, tree connect), the listing of the folder above `dir` (list_us, n= entries), a
 * stat of up to 20 of its entries (stat_p50_us/stat_p90_us), an open and close of the largest file of `dir`
 * (open_us). perf.log "smbmnt:" lines, one per round and one with each step's p90. Before a game: no file
 * may be open. Returns 0 or a negative errno. */
int smb2dev_mount_bench(const char *dir);
void smb2dev_bench_report(FILE *out);   /* writes the lines kept so far to out, then forgets them */
/* The input script's "smbdrop <vblank>" (test smb_reconnect): shut the share's socket down, as a dropped link
 * would; the device then fails what is in flight and connects again on the next read. Called each vblank (now) from
 * the armed vblank on: it waits for one with a request pending, unless force. Returns 1 when it dropped. perf.log
 * "smbdrop: vblank=<armed> at=<now> pending=<requests out>". */
int smb2dev_drop(unsigned vblank, unsigned now, int force);
#endif

#ifdef __cplusplus
}
#endif

#endif
