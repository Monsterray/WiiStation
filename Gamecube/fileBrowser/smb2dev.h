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

/* The fetch trace: the i-th request since the start (up to 4096): ms of the time base, file
 * offset, length, cause, requests in flight when it went out. 0 when there is none, and in
 * a build without PERF_PROF, which keeps no trace. smb2dev_trace_dropped(): the requests after
 * the 4096th, which the trace does not hold. */
unsigned smb2dev_trace_dropped(void);
int smb2dev_trace(unsigned i, unsigned *ms, unsigned long long *off, unsigned *len, unsigned *cause, unsigned *pend);

/* Without waiting: copy bytes off..off+len of this open smb: file into dst from the block
 * cache (dst NULL: only check, and start fetching what is missing). sub: the file is the
 * disc's sub-channel (cdriso knows; only the accounting files its requests apart).
 *   1  = done; the bytes were in the cache (a read that returns 1 never waited for the share)
 *   0  = not in the cache yet, the fetch is under way: call again later
 *   -1 = not an open smb: file, off..off+len is not inside it, or the share is gone: the
 *        caller reads it its own way (stdio, which waits and reconnects)
 * The emulated CD drive (cdrom.c) puts its read off while this says 0, instead of blocking in
 * fread(). */
int smb2dev_cread(const char *path, unsigned long long off, void *dst, unsigned len, int sub);

#ifdef PERF_PROF
/* The raw-read benchmark (PERF_PROF builds only; a chain line with SmbBench=1 runs it before its
 * game starts, see scripts/chains/smb_bench.txt): reads the largest file of the share folder `dir`
 * with one request in flight at 16 KB, one at 64 KB and four at 16 KB, 8 s each, twice over, and
 * keeps per-request latency, a histogram and KiB/s as lines for perf.log ("smbbench:",
 * "smbbench_ms:"). Nothing of the emulator is in the path, so it separates the link and the NAS
 * from the stream pump. Returns 0 or a negative errno. */
int smb2dev_bench(const char *dir);
void smb2dev_bench_report(FILE *out);   /* writes the lines kept so far to out, then forgets them */
#endif

#ifdef __cplusplus
}
#endif

#endif
