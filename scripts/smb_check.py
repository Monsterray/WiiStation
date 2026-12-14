#!/usr/bin/env python3
"""smb_check.py: the judges of the share tests (tests/manifest.toml area smb, Docs/testing/TEST_TIERS.md "SMB").

  smb_check.py same-cd RUN A B      the disc bytes chain games A and B got are the same (S1 smb_bytes, S3 smb_reconnect)
  smb_check.py crc RUN              the raw-read benchmark's sums equal the library copy's (S1)
  smb_check.py mount RUN            the mount rounds' p90 per step, every game (S2 smb_mount_timing)
  smb_check.py latency RUN          the 1-in-flight request latencies of the raw-read benchmark, as a histogram (S4)
  smb_check.py stream RUN           the share/card silence pairs and the link rate of a run (S5 smb_stream), not judged
  smb_check.py ref KIND WII RUN..   write the reference $GAME_LIBRARY/refs/smb_KIND/WII.json from runs (every game of
                                    each that has the lines is one measurement); KIND mount, latency or stream
  smb_check.py judge KIND WII RUN   a run against that reference
Exit code 0 pass (or a report), 1 fail, 2 no results (a line, file or reference missing).

stream (S5). The same game from the share and from the card in one boot, after a SmbBench=1 step (a game with
"smbbench:" lines is the gate, never a pair). The link gate: the rate is 16 KiB over the median time of the 16 KB
1-in-flight benchmark requests (every request of the step's rounds, "smbbench_ms:"); below the reference's min_kibs the
run is NO-RESULTS "link too slow" (the LRWii's link runs ~500-630 KiB/s in one boot and ~100-125 in the next: a slow
boot is not the share code's fault; the floor is what the game's 2x stream needs, see STREAM_MIN_KIBS). Then each share game
may have at most the reference's k more audible silences (audio_silence.py) than its card control. Not judged, printed
and written to RUN/smb_stream.json: the silences of 100 ms and more (share and card) and the share game's traced replies
("smbtr:" lines) of 100 ms and more. k and min_kibs live in the reference ($GAME_LIBRARY/refs/smb_stream/WII.json, with
the runs they came from); `ref stream` writes STREAM_K and STREAM_MIN_KIBS there.

same-cd. vsig_NN.bin (perf_prof.c) holds per vblank cd, a running FNV hash of every sector the game got (cdriso.c, sector
number and 2352 bytes), and cdn, their count. A game from the share runs on other guest time by design: cdrom.c puts a read
off while the share has not delivered the sector (cdrNetDefer), so the same sector comes at another vblank and guest RAM,
cycle and pc part. What must not change is the stream of bytes: at every count of sectors both games' records stop at,
the hash must be the same. Fewer than MIN_COMMON such counts is NO-RESULTS; a record shorter than the chain's vblanks for
the game is NO-RESULTS (it did not reach its end). Where ram/cycle/pc first part is printed, never judged.
Two more rules keep it from passing on the bytes of the game's load only. A share game against a card game (S1) must read
at least MIN_SHARE_FRACTION of the card game's sectors, else NO-RESULTS (a slow link). When one of the games has an
"smbdrop:" line (S3), at least MIN_AFTER_DROP of the common counts must lie past the count that game had at the drop's
vblank (at=): else FAIL when the dropped game read fewer than that many sectors after the drop while the other game read
on, and NO-RESULTS when neither did.
Per sector, when the run has cds_NN.bin (debug builds from 2026-12-12, perf_prof.c: every sector read, its number and an
FNV of its bytes). The running hash assumes both games ask for the same sectors in the same order, and they need not: a
game that streams in overlapping windows (Game of Life re-reads 190341.. after 190344) gets one sector more or less
before its seek back depending on when the drive delivers it, which share timing moves (tt1212_210641_smb_reconnect_hw,
LRWii: game 1 read 190345 as its 394th sector, game 2 190341, both with the image's bytes; every later step matched the
library copy). So with cds files the judgment is per sector, whatever the order: a sector both games read must hold the
same bytes in both (and the same bytes each time a game reads it), and, when the library copy of a single-file .cue is
found ($GAME_LIBRARY/games/<folder name>/<its .bin>), every read must hold the copy's bytes. MIN_COMMON counts distinct
sectors read by both, MIN_AFTER_DROP the checked reads of the dropped game after the drop's vblank (checked: the other
game read that sector too, or the library copy was found). Where the read order first parts is printed, never judged.
Without cds files the running hash is judged.

crc. smb2dev.c bench_pattern prints per pattern start= (file offset), reqs= (replies), req= (bytes each) and crc= (the sum
mod 2^32 of zlib's crc32 of each reply, seeded with the low 32 bits of its offset); requests go out in offset order and
wrap to 0 at the end of the file. The file is the largest of the game's share folder ("smbbench: file=... size=..."); its
library copy is $GAME_LIBRARY/games/<the same folder name>/<the same file>, and must have the same size.

mount / latency references (rule 4: a tolerance is measured): a reference stores every measurement, its median, min and
max, and where it came from (commit, DOL md5, date, Wii, runs). judge: mount, each step's p90 at most MOUNT_FACTOR x the
reference's median of that step's p90 (and no round in error); latency, the p90 of the 16 KB requests at 1 in flight at
most LATENCY_FACTOR x the reference's median p90.
Standard library only.
"""
import glob
import json
import os
import re
import statistics
import subprocess
import sys
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import abcmp  # noqa: E402
import chainfile  # noqa: E402

MIN_COMMON = 50
# S1: a share game must read at least this part of its card game's sectors. Game of Life loads its first 307 sectors
# (29% of the card game's 1061 in 1500 vblanks), then streams; 0.4 makes the comparison reach past the load. The slow
# LRWii boot of 2026-12-12 (.runs/smbt_s1_lr1, ~105 KiB/s) read 468 (44%).
MIN_SHARE_FRACTION = 0.4
# S3: sector counts in common after the drop (the bytes the dropped game got through the reconnect)
MIN_AFTER_DROP = 50
MOUNT_FACTOR = 2.0
LATENCY_FACTOR = 1.5
STEPS = ('connect', 'login', 'list', 'stat', 'open')
CLUSTERS = ((35, 50), (190, 230))   # delayed-ACK steps: Linux 40 ms, Windows 200 ms (the Nagle lead)
# S5 (Docs/testing/TEST_TIERS.md "SMB"): written into a new stream reference; the judge reads the reference's own values.
# K: the LRWii's share-minus-card silences over 20 runs were 1,0,0,1,0,0,19,1,0,0 (smb_gol, sp_lr1..10) and
# 0,2,0,6,2,0,1,2,1,0 (smb_stream, sf_st_lr01..10, 2026-12-12): two of 20 over 2, and a FAIL is run once more.
# MIN_KIBS: the stream's need, not a measured trouble point. Over those 10 gated runs (500-592 KiB/s) and 4 earlier ones
# (380-592) the rate did not predict the silences (571 KiB/s gave +6 and +0; 380 gave +0). Game of Life reads 150 sectors/s
# (2x: 125 sectors per 50 vblanks in vsig's cdn), 344.5 KiB/s; +10% margin for the gate's sampling: 380. The slow LRWii
# boots (100-125 KiB/s) stay below it.
STREAM_K = 2
STREAM_MIN_KIBS = 380
LONG_MS = 100   # silences and replies of this and more are counted, never judged


def kv(line):
    return dict(re.findall(r'(\w+)=("[^"]*"|\S+)', line))


def parts(run):
    """{game number: its perf.log lines} (run_verdict.chain_parts), {} when the run has none."""
    import run_verdict
    cp = run_verdict.chain_parts(run)
    return cp[1] if cp else {}


# ---- same-cd ----

def load_vsig(path):
    import abcmp
    import struct
    try:
        with open(path, 'rb') as f:
            d = f.read()
    except OSError:
        return None, None
    if len(d) < 8:
        return None, None
    magic, n = struct.unpack('>2I', d[:8])
    if magic not in abcmp.VSG_FORMATS:
        return None, None
    fields = abcmp.VSG_FORMATS[magic][1]
    k = len(fields)
    n = min(n, (len(d) - 8) // (4 * k))
    return fields, [struct.unpack('>%dI' % k, d[8 + 4 * k * i:8 + 4 * k * (i + 1)]) for i in range(n)]


CDS_MAGIC = 0x43445331   # "CDS1", perf_prof.c cds_NN.bin
SECTOR = 2352


def load_cds(run, g):
    """[(sector, fnv of its bytes, vblank)] of every sector chain game g read, or None (no cds_NN.bin: an older build)."""
    import struct
    try:
        with open(os.path.join(run, 'cds_%02d.bin' % g), 'rb') as f:
            d = f.read()
    except OSError:
        return None
    if len(d) < 8 or struct.unpack('>I', d[:4])[0] != CDS_MAGIC:
        return None
    n = min(struct.unpack('>I', d[4:8])[0], (len(d) - 8) // 12)
    return [struct.unpack('>3I', d[8 + 12 * i:20 + 12 * i]) for i in range(n)]


def fnv(b):
    h = 2166136261
    for x in b:
        h = ((h ^ x) * 16777619) & 0xFFFFFFFF
    return h


def library_image(game, lib=None):
    """The library copy of a chain game's disc when its .cue names one BINARY file: $GAME_LIBRARY/games/<folder name>/
    <that file>, sector N at N * 2352 (cdriso.c ISOreadTrack's sector of a single-file image). None when not found."""
    lib = library() if lib is None else lib
    if not lib or not game.file.lower().endswith('.cue'):
        return None
    d = os.path.join(lib, 'games', os.path.basename(game.folder.rstrip('/')))
    try:
        with open(os.path.join(d, game.file), encoding='utf-8', errors='replace') as f:
            files = re.findall(r'^\s*FILE\s+"([^"]+)"\s+BINARY', f.read(), re.M | re.I)
    except OSError:
        return None
    path = os.path.join(d, files[0]) if len(files) == 1 else None
    return path if path and os.path.isfile(path) else None


def same_sectors(run, games, a, b, cds, lib=None):
    """same_cd from cds_NN.bin: (status or None, text). See the module text ("Per sector")."""
    names = (a, b)
    seen = []
    for g, recs in zip(names, cds):
        m = {}
        for i, (s, h, v) in enumerate(recs):
            if m.setdefault(s, (h, i, v))[0] != h:
                return 'FAIL', 'game %d read sector %d twice with other bytes (reads %d and %d, vblanks %d and %d)' % (
                    g, s, m[s][1] + 1, i + 1, m[s][2], v)
        seen.append(m)
    common = set(seen[0]) & set(seen[1])
    for i, (s, h, v) in enumerate(cds[0]):
        if s in common and seen[1][s][0] != h:
            o = seen[1][s]
            return 'FAIL', 'disc bytes differ: sector %d, game %d read %d (vblank %d) %08x, game %d read %d (vblank %d) %08x' % (
                s, a, i + 1, v, h, b, o[1] + 1, o[2], o[0])
    image = [library_image(games[g - 1], lib) if g <= len(games) else None for g in names]
    checked_by_image = [False, False]
    for k, (g, recs, path) in enumerate(zip(names, cds, image)):
        if not path:
            continue
        with open(path, 'rb') as f:
            want = {}
            for i, (s, h, v) in enumerate(recs):
                if s not in want:
                    f.seek(s * SECTOR)
                    want[s] = fnv(f.read(SECTOR))
                if want[s] != h:
                    return 'FAIL', 'game %d read %d (vblank %d): sector %d does not hold the library copy\'s bytes (%s)' % (
                        g, i + 1, v, s, path)
        checked_by_image[k] = True
    tot = [len(c) for c in cds]
    first = next((i for i in range(min(tot)) if cds[0][i][0] != cds[1][i][0]), None)
    order = ('read order the same for %d reads' % min(tot) if first is None else
             'read order parts at read %d (sector %d against %d; not judged: share timing)' % (
                 first + 1, cds[0][first][0], cds[1][first][0]))
    extra = []
    if any(checked_by_image):
        extra.append('every read of game%s %s the library copy\'s bytes' % (
            's' if all(checked_by_image) else '', ' and '.join(str(g) for g, c in zip(names, checked_by_image) if c)))
    drop = drop_vblank(run, names)
    if drop is not None:
        d, vbl = drop
        at = sum(1 for r in cds[d] if r[2] <= vbl)
        after = [r for r in cds[d][at:] if checked_by_image[d] or r[0] in common]
        if len(after) < MIN_AFTER_DROP:
            got, other = tot[d] - at, tot[1 - d] - at
            if got < MIN_AFTER_DROP <= other:
                return 'FAIL', ('after the drop at vblank %d (read %d) game %d read %d more sectors, game %d (no drop) %d: '
                                'the disc did not come after the reconnect' % (vbl, at, names[d], got, names[1 - d], other))
            return 'NO-RESULTS', ('only %d checked reads after the drop at vblank %d (read %d; games read %d and %d '
                                  'sectors); %d needed: the comparison does not reach the reconnect' % (
                                      len(after), vbl, at, tot[0], tot[1], MIN_AFTER_DROP))
        extra.append('%d checked reads after the drop at vblank %d (read %d)' % (len(after), vbl, at))
    if len(common) < MIN_COMMON:
        return 'NO-RESULTS', 'only %d sectors read by both games (games read %d and %d sectors); %d needed' % (
            len(common), tot[0], tot[1], MIN_COMMON)
    devs = [games[g - 1].device for g in names]
    if devs.count('smb') == 1:
        s = devs.index('smb')
        if tot[s] < MIN_SHARE_FRACTION * tot[1 - s]:
            return 'NO-RESULTS', ('the share game %d read %d sectors, the card game %d %d (%.0f%%); at least %.0f%% '
                                  'needed: too little of the game to compare (a slow link)' % (
                                      names[s], tot[s], names[1 - s], tot[1 - s], 100.0 * tot[s] / tot[1 - s],
                                      100 * MIN_SHARE_FRACTION))
        extra.insert(0, 'share read %d of the card\'s %d sectors' % (tot[s], tot[1 - s]))
    return None, 'disc bytes the same in %d sectors both games read (games read %d and %d sectors%s); %s' % (
        len(common), tot[0], tot[1], ''.join('; ' + e for e in extra), order)


def same_cd(run, a, b, lib=None):
    """(status or None, text): None = the bytes are the same."""
    games = chainfile.parse(os.path.join(run, 'chain.txt')) if os.path.isfile(os.path.join(run, 'chain.txt')) else []
    recs = []
    for g in (a, b):
        fields, rows = load_vsig(os.path.join(run, 'vsig_%02d.bin' % g))
        if fields is None:
            return 'NO-RESULTS', 'no readable vsig_%02d.bin in %s' % (g, run)
        if 'cd' not in fields or 'cdn' not in fields:
            return 'NO-RESULTS', 'vsig_%02d.bin has no cd hash (VSG1)' % g
        want = games[g - 1].vblanks if g <= len(games) else None
        vbls = abcmp.vsig_vbls(rows, fields)   # a light build records every 60th vblank only (VSG7)
        last = vbls[-1] if vbls else 0
        if want is None or last < want - 3 - (abcmp.vsig_step(vbls) - 1):   # abcmp.py game_problem: the last vblanks are not recorded
            return 'NO-RESULTS', 'game %d has %d vblanks in its record, the chain asks for %s: it did not reach its end' % (
                g, last, want)
        recs.append((fields, rows))
    cds = [load_cds(run, g) for g in (a, b)]
    if all(c is not None for c in cds):
        return same_sectors(run, games, a, b, cds, lib)
    maps = []
    for fields, rows in recs:
        ic, ik = fields.index('cd'), fields.index('cdn')
        m = {}
        for r in rows:
            if r[ik]:
                m[r[ik]] = r[ic]
        maps.append(m)
    common = sorted(set(maps[0]) & set(maps[1]))
    guest = ''
    fa, ra = recs[0]
    fb, rb = recs[1]
    cols = [f for f in ('ram', 'cycle', 'pc') if f in fa and f in fb]
    gfirst, gprev, _ = abcmp.vsig_first(fa, ra, fb, rb, cols)
    guest = ('guest ram/cycle/pc the same at every vblank' if not gfirst else
             'guest ram/cycle/pc part %s (not judged: share timing)' % abcmp.vblank_text(min(gfirst.values()), gprev))
    for n in common:
        if maps[0][n] != maps[1][n]:
            return 'FAIL', 'disc bytes differ: after %d sectors game %d hash %08x, game %d %08x (%s)' % (
                n, a, maps[0][n], b, maps[1][n], guest)
    tot = [max(m or [0]) for m in maps]
    extra = []
    # S3: the comparison must cover the bytes the dropped game got after the drop (the reconnect's). Before the
    # MIN_COMMON check: a game that stops at the drop is a FAIL, whatever else it read.
    drop = drop_vblank(run, (a, b))
    if drop is not None:
        d, vbl = drop
        fields, rows = recs[d]
        # the sector count at the drop: the last record at or before its vblank (the first record if none)
        at = 0
        if rows:
            vbls = abcmp.vsig_vbls(rows, fields)
            at = rows[max([i for i, v in enumerate(vbls) if v <= vbl] or [0])][fields.index('cdn')]
        after = [n for n in common if n > at]
        if len(after) < MIN_AFTER_DROP:
            got, other = tot[d] - at, tot[1 - d] - at
            if got < MIN_AFTER_DROP <= other:
                return 'FAIL', ('after the drop at vblank %d (sector %d) game %d read %d more sectors, game %d (no drop) %d: '
                                'the disc did not come after the reconnect' % (vbl, at, (a, b)[d], got, (a, b)[1 - d], other))
            return 'NO-RESULTS', ('only %d sector counts in common after the drop at vblank %d (sector %d; games read %d and %d '
                                  'sectors); %d needed: the comparison does not reach the reconnect' % (
                                      len(after), vbl, at, tot[0], tot[1], MIN_AFTER_DROP))
        extra.append('%d of them after the drop at vblank %d (sector %d)' % (len(after), vbl, at))
    if len(common) < MIN_COMMON:
        return 'NO-RESULTS', 'only %d sector counts in common (games read %d and %d sectors); %d needed' % (
            len(common), tot[0], tot[1], MIN_COMMON)
    # S1: a share game against a card game must read far enough into the game (past its load) to be worth comparing
    devs = [games[g - 1].device for g in (a, b)]
    if devs.count('smb') == 1:
        s = devs.index('smb')
        if tot[s] < MIN_SHARE_FRACTION * tot[1 - s]:
            return 'NO-RESULTS', ('the share game %d read %d sectors, the card game %d %d (%.0f%%); at least %.0f%% '
                                  'needed: too little of the game to compare (a slow link)' % (
                                      (a, b)[s], tot[s], (a, b)[1 - s], tot[1 - s], 100.0 * tot[s] / tot[1 - s],
                                      100 * MIN_SHARE_FRACTION))
        extra.insert(0, 'share read %d of the card\'s %d sectors' % (tot[s], tot[1 - s]))
    return None, 'disc bytes the same at %d sector counts (games read %d and %d sectors%s); %s' % (
        len(common), tot[0], tot[1], ''.join('; ' + e for e in extra), guest)


def drop_vblank(run, games):
    """(index into games, vblank) of the game whose perf.log part has the "smbdrop:" line (at=, the vblank the socket went
    down; vblank= on builds before it waited for a request in flight), or None."""
    ps = parts(run)
    for i, g in enumerate(games):
        for ln in ps.get(g, []):
            if ln.startswith('smbdrop: '):
                v = kv(ln)
                return i, int(v.get('at', v.get('vblank', 0)))
    return None


# ---- crc ----

def library():
    import tools
    return tools.get('GAME_LIBRARY', False) or ''


def bench_sum(f, size, start, reqs, req):
    s, p = 0, start
    for _ in range(reqs):
        if p + req > size:
            p = 0
        f.seek(p)
        s = (s + zlib.crc32(f.read(req), p & 0xFFFFFFFF)) & 0xFFFFFFFF
        p += req
    return s


def crc(run, lib=None):
    """(status or None, text) of every raw-read benchmark of the run against the library copy of its file."""
    lib = library() if lib is None else lib
    checked, out = 0, []
    for n, lines in sorted(parts(run).items()):
        head = None
        for ln in lines:
            if ln.startswith('smbbench: file='):
                head = kv(ln)
                continue
            if not ln.startswith('smbbench: round='):
                continue
            v = kv(ln)
            if 'crc' not in v:
                return 'NO-RESULTS', 'game %d: smbbench line without crc= (a build before the byte check)' % n
            if head is None:
                return 'NO-RESULTS', 'game %d: smbbench round with no file= line before it' % n
            share = head['file'].strip('"')
            path = os.path.join(lib, 'games', os.path.basename(os.path.dirname(share)), os.path.basename(share))
            if not lib or not os.path.isfile(path):
                return 'NO-RESULTS', 'no library copy of %s (%s)' % (share, path)
            size = os.path.getsize(path)
            if size != int(head['size']):
                return 'FAIL', 'the share file is %s bytes, the library copy %d: not the same file' % (head['size'], size)
            if int(v['fail']):
                return 'FAIL', 'game %d round %s depth %s: %s requests failed' % (n, v['round'], v['depth'], v['fail'])
            reqs, req, start = int(v['reqs']), int(v['req']), int(v['start'])
            if int(v['bytes']) != reqs * req:
                return 'FAIL', 'game %d round %s depth %s: %s bytes for %d replies of %d' % (n, v['round'], v['depth'], v['bytes'], reqs, req)
            with open(path, 'rb') as f:
                want = bench_sum(f, size, start, reqs, req)
            got = int(v['crc'], 16)
            if got != want:
                return 'FAIL', 'game %d round %s depth %s req %d: share sum %08x, library %08x (%d replies from %d)' % (
                    n, v['round'], v['depth'], req, got, want, reqs, start)
            checked += 1
            out.append(reqs * req)
    if not checked:
        return 'NO-RESULTS', 'no smbbench round lines in %s (SmbBench=1 on a share line, debug build)' % run
    return None, '%d benchmark patterns, %.1f MB, the same bytes as the library copy' % (checked, sum(out) / 1e6)


# ---- mount, latency ----

def mount(run):
    """[{step: p90 us, 'errors': n, 'game': n}] of every game with an "smbmnt: rounds=" line."""
    out = []
    for n, lines in sorted(parts(run).items()):
        for ln in lines:
            if ln.startswith('smbmnt: rounds='):
                v = kv(ln)
                out.append(dict({s: int(v['%s_p90_us' % s]) for s in STEPS}, errors=int(v['errors']), game=n))
    return out


def pct(vals, p):
    v = sorted(vals)
    return v[min(len(v) - 1, len(v) * p // 100)] if v else 0


def latency(run):
    """[{'game', 'req': {16384: [ms...], 65536: [...]}}] from the depth=1 "smbbench_ms:" lines of every game."""
    out = []
    for n, lines in sorted(parts(run).items()):
        req = {}
        for ln in lines:
            m = re.match(r'smbbench_ms: round=\d+ depth=1 req=(\d+) ?(.*)$', ln)
            if m:
                req.setdefault(int(m.group(1)), []).extend(int(x) for x in m.group(2).split(',') if x.strip())
        if req:
            out.append(dict(game=n, req=req))
    return out


def histogram(ms, width=10, top=300):
    """'0-9:12 10-19:40 ...' (bins with a count), then the counts in the delayed-ACK clusters"""
    bins = {}
    for x in ms:
        b = min(x // width, top // width)
        bins[b] = bins.get(b, 0) + 1
    h = ' '.join('%s:%d' % (('%d-%d' % (b * width, b * width + width - 1)) if b < top // width else '%d+' % top, c)
                 for b, c in sorted(bins.items()))
    cl = ', '.join('%d-%d ms: %d' % (lo, hi - 1, sum(lo <= x < hi for x in ms)) for lo, hi in CLUSTERS)
    return h, cl


def latency_value(entry):
    return pct(entry['req'].get(16384, []), 90)


# ---- stream (S5) ----

def link_rate(run):
    """(KiB/s, median ms) of the run's 16 KB 1-in-flight benchmark requests: the median of every request's time
    ("smbbench_ms:" lines, 270-550 requests in a SmbBench=1 step), or, on a log without those, of the rounds' p50_ms.
    (None, None) when it has neither."""
    ms = [x for e in latency(run) for x in e['req'].get(16384, [])]
    if not ms:
        ms = [int(kv(ln)['p50_ms']) for lines in parts(run).values() for ln in lines
              if ln.startswith('smbbench: round=') and ' depth=1 req=16384 ' in ln and 'p50_ms=' in ln]
    if not ms:
        return None, None
    med = statistics.median(ms)
    return int(16 * 1000 / max(med, 1)), med


def stream(run):
    """[{game, rom, share, card, extra, long_share, long_card, slow_replies, replies, xa}] of each share game with a card
    control of the same rom (audio_silence.silences); games with "smbbench:" lines (the gate step) are left out. share or
    card None: the game has no silence line."""
    import audio_silence
    ps = parts(run)
    bench = {n for n, lines in ps.items() if any(ln.startswith('smbbench: ') for ln in lines)}
    rows = [r for r in audio_silence.silences(run) if r['n'] not in bench]
    cards = {r['rom']: r for r in rows if r['device'] == 'sd'}
    out = []
    for r in rows:
        c = cards.get(r['rom'])
        if r['device'] != 'smb' or c is None:
            continue
        lat = [int(m) for ln in ps.get(r['n'], []) if ln.startswith('smbtr: ') for m in re.findall(r' lat=(\d+)ms', ln)]
        out.append(dict(game=r['n'], card_game=c['n'], rom=r['rom'], share=r['total'], card=c['total'],
                        extra=None if r['total'] is None or c['total'] is None else r['total'] - c['total'],
                        long_share=sum(r['hist'][2:]), long_card=sum(c['hist'][2:]), xa=min(r['xa'], c['xa']),
                        slow_replies=sum(x >= LONG_MS for x in lat), replies=len(lat)))
    return out


def stream_text(p):
    return ('game %d share %s vs card %s audible silences (+%s); >= %d ms: share %d card %d; share replies >= %d ms: %d of %d '
            'traced' % (p['game'], p['share'], p['card'], p['extra'], LONG_MS, p['long_share'], p['long_card'], LONG_MS,
                        p['slow_replies'], p['replies']))


def judge_stream(ref, run):
    """(status or None, text) of an S5 run against a stream reference (k, min_kibs); writes RUN/smb_stream.json."""
    k, floor = ref['k'], ref['min_kibs']
    rate, p50 = link_rate(run)
    pairs = stream(run)
    fields = dict(kibs=rate, median_ms=p50, min_kibs=floor, k=k, pairs=pairs, wii=ref.get('wii'))
    res = None
    if rate is None:
        res = 'NO-RESULTS', 'no 16 KB 1-in-flight "smbbench: round=" line: no link rate (a SmbBench=1 step first, debug build)'
    elif rate < floor:
        res = 'NO-RESULTS', 'link too slow: %d KiB/s (16 KB median %s ms) < %d KiB/s; the silences are not judged (%s)' % (
            rate, p50, floor, '; '.join(stream_text(p) for p in pairs) or 'no pair')
    elif not pairs:
        res = 'NO-RESULTS', 'no share game with a card control of the same game (and no smbbench line)'
    else:
        gone = next((p for p in pairs if p['extra'] is None or not p['xa']), None)
        if gone:
            res = 'NO-RESULTS', 'game %d: %s' % (gone['game'], 'no silence line (PERF_PROF build?)' if gone['extra'] is None
                                                  else 'no XA played on the share or the card: nothing to compare')
        else:
            worse = next((p for p in pairs if p['extra'] > k), None)
            text = 'link %d KiB/s; %s' % (rate, '; '.join(stream_text(p) for p in pairs))
            res = ('FAIL', '%s: more than %d extra silences' % (text, k)) if worse else (None, '%s; at most %d extra' % (text, k))
    fields.update(status=res[0] or 'PASS', text=res[1])
    try:
        with open(os.path.join(run, 'smb_stream.json'), 'w', encoding='utf-8', newline='\n') as f:
            json.dump(fields, f, indent=1)
    except OSError:
        pass
    return res


# ---- references ----

def ref_path(kind, wii, lib=None):
    return os.path.join(library() if lib is None else lib, 'refs', 'smb_%s' % kind, '%s.json' % wii)


def provenance(runs, wii):
    def md5(p):
        import hashlib
        try:
            with open(p, 'rb') as f:
                return hashlib.md5(f.read()).hexdigest()
        except OSError:
            return None
    head = subprocess.run(['git', 'rev-parse', 'HEAD'], cwd=os.path.dirname(HERE), capture_output=True, text=True).stdout.strip()
    dols = sorted({m for m in (md5(os.path.join(r, 'boot.dol')) for r in runs) if m})
    return dict(commit=head, dol_md5=dols, date=time.strftime('%Y-%m-%d %H:%M'), wii=wii,
                runs=[os.path.basename(r.rstrip('/\\')) for r in runs])


def measurements(kind, runs):
    vals = []
    for r in runs:
        if kind == 'mount':
            vals += [dict(m, run=os.path.basename(r)) for m in mount(r) if not m['errors']]
        elif kind == 'stream':
            rate = link_rate(r)[0]
            vals += [dict(p, kibs=rate, run=os.path.basename(r.rstrip('/\\'))) for p in stream(r) if p['extra'] is not None]
        else:
            vals += [dict(p90_16k=latency_value(e), p50_16k=pct(e['req'].get(16384, []), 50),
                          p90_64k=pct(e['req'].get(65536, []), 90), game=e['game'], run=os.path.basename(r))
                     for e in latency(r) if e['req'].get(16384)]
    return vals


def make_ref(kind, wii, runs, lib=None):
    vals = measurements(kind, runs)
    keys = {'mount': STEPS, 'stream': ('extra', 'share', 'card', 'long_share')}.get(kind, ('p90_16k', 'p50_16k', 'p90_64k'))
    stat = {k: dict(median=statistics.median([v[k] for v in vals]), min=min(v[k] for v in vals),
                    max=max(v[k] for v in vals)) for k in keys} if vals else {}
    rule = {'mount': 'each step p90 <= %.1f x median' % MOUNT_FACTOR,
            'stream': 'link >= min_kibs KiB/s (16 KiB / the median time of every 16 KB 1-in-flight benchmark request), '
                      'else NO-RESULTS; '
                      'then share minus card audible silences <= k per pair; a FAIL is run once more (test_tier.py '
                      'rerun_on_fail) and fails only if the rerun fails too'}.get(
        kind, 'p90 of 16 KB requests at 1 in flight <= %.1f x median' % LATENCY_FACTOR)
    ref = dict(kind=kind, wii=wii, unit={'mount': 'us', 'stream': 'silences'}.get(kind, 'ms'), n=len(vals), stats=stat,
               values=vals, rule=rule, provenance=provenance(runs, wii))
    if kind == 'stream':
        ref.update(k=STREAM_K, min_kibs=STREAM_MIN_KIBS, extra_per_run=[v['extra'] for v in vals])
    path = ref_path(kind, wii, lib)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(ref, f, indent=1)
    return path, ref


def judge_ref(kind, wii, run, lib=None):
    """(status or None, text) of a run against the stored reference of its Wii."""
    path = ref_path(kind, wii, lib)
    try:
        with open(path, encoding='utf-8') as f:
            ref = json.load(f)
    except (OSError, ValueError):
        return 'NO-RESULTS', 'no reference %s (smb_check.py ref %s %s RUN...)' % (path, kind, wii)
    if kind == 'stream':
        return judge_stream(ref, run)
    if kind == 'mount':
        got = mount(run)
        if not got:
            return 'NO-RESULTS', 'no "smbmnt: rounds=" line (SmbBench=2 on a share line, debug build)'
        for m in got:
            if m['errors']:
                return 'FAIL', 'game %d: %d mount rounds in error (smbmnt: lines)' % (m['game'], m['errors'])
            for s in STEPS:
                lim = MOUNT_FACTOR * ref['stats'][s]['median']
                if m[s] > lim:
                    return 'FAIL', 'game %d: %s p90 %d us > %.1f x the %s median %d us' % (
                        m['game'], s, m[s], MOUNT_FACTOR, wii, ref['stats'][s]['median'])
        return None, 'mount rounds within %.1fx of %s\'s medians: %s' % (MOUNT_FACTOR, wii, '; '.join(
            ' '.join('%s %.0f ms' % (s, m[s] / 1000) for s in STEPS) for m in got))
    got = latency(run)
    if not got or not any(e['req'].get(16384) for e in got):
        return 'NO-RESULTS', 'no depth=1 req=16384 "smbbench_ms:" line (SmbBench=1 on a share line, debug build)'
    for e in got:
        p90, lim = latency_value(e), LATENCY_FACTOR * ref['stats']['p90_16k']['median']
        if p90 > lim:
            return 'FAIL', 'game %d: 16 KB p90 %d ms > %.1f x the %s median %s ms' % (
                e['game'], p90, LATENCY_FACTOR, wii, ref['stats']['p90_16k']['median'])
    return None, '16 KB p90 at 1 in flight %s ms, limit %.0f ms (%s median %s)' % (
        ', '.join(str(latency_value(e)) for e in got), LATENCY_FACTOR * ref['stats']['p90_16k']['median'], wii,
        ref['stats']['p90_16k']['median'])


EXIT = {None: 0, 'FAIL': 1, 'NO-RESULTS': 2}
KINDS = ('mount', 'latency', 'stream')


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    cmd, rest = argv[1], argv[2:]
    if cmd == 'same-cd' and len(rest) == 3:
        st, why = same_cd(rest[0], int(rest[1]), int(rest[2]))
    elif cmd == 'crc' and len(rest) == 1:
        st, why = crc(rest[0])
    elif cmd == 'mount' and len(rest) == 1:
        for m in mount(rest[0]):
            print('game %d: errors=%d ' % (m['game'], m['errors']) + ' '.join('%s_p90=%.1fms' % (s, m[s] / 1000) for s in STEPS))
        return 0
    elif cmd == 'latency' and len(rest) == 1:
        for e in latency(rest[0]):
            for req, ms in sorted(e['req'].items()):
                h, cl = histogram(ms)
                print('game %d req %d at 1 in flight: n=%d p50=%d p90=%d max=%d ms; %s' % (
                    e['game'], req, len(ms), pct(ms, 50), pct(ms, 90), max(ms), cl))
                print('  ' + h)
        return 0
    elif cmd == 'stream' and len(rest) == 1:
        rate, p50 = link_rate(rest[0])
        print('link: %s' % ('%d KiB/s (16 KB median %s ms)' % (rate, p50) if rate else 'no 16 KB 1-in-flight smbbench round'))
        for p in stream(rest[0]):
            print(stream_text(p))
        return 0
    elif cmd == 'ref' and len(rest) >= 3 and rest[0] in KINDS:
        path, ref = make_ref(rest[0], rest[1], rest[2:])
        print('%s: %d measurements; %s' % (path, ref['n'], '; '.join(
            '%s median %s (%s-%s)' % (k, v['median'], v['min'], v['max']) for k, v in ref['stats'].items())))
        return 0 if ref['n'] else 2
    elif cmd == 'judge' and len(rest) == 3 and rest[0] in KINDS:
        st, why = judge_ref(rest[0], rest[1], rest[2])
    else:
        print(__doc__)
        return 2
    print('%s: %s' % (st or 'PASS', why))
    return EXIT[st]


if __name__ == '__main__':
    sys.exit(main(sys.argv))
