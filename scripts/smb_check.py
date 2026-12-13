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
"smbbench:" lines is the gate, never a pair). The link gate: the rate is 16 KiB over the median p50_ms of the 16 KB
1-in-flight benchmark rounds; below the reference's min_kibs the run is NO-RESULTS "link too slow" (the LRWii's link runs
~500-630 KiB/s in one boot and ~100-125 in the next: a slow boot is not the share code's fault). Then each share game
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
import chainfile  # noqa: E402

MIN_COMMON = 50
MOUNT_FACTOR = 2.0
LATENCY_FACTOR = 1.5
STEPS = ('connect', 'login', 'list', 'stat', 'open')
CLUSTERS = ((35, 50), (190, 230))   # delayed-ACK steps: Linux 40 ms, Windows 200 ms (the Nagle lead)
# S5 (Docs/testing/TEST_TIERS.md "SMB"): written into a new stream reference; the judge reads the reference's own values.
# K: the LRWii's share-minus-card silences over 10 runs (2026-12-12, sp_lr1..10) were 1,0,0,1,0,0,19,1,0,0, the 19 a
# share stall (169 of 171 traced replies >= 100 ms); devwii 3,0. MIN_KIBS: the LRWii's fast boots read 16 KB in a p50 of
# 26-32 ms (500-630 KiB/s), its slow ones 131-160 ms (100-125 KiB/s); 450 sits in the gap.
STREAM_K = 2
STREAM_MIN_KIBS = 450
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


def same_cd(run, a, b):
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
        if want is None or len(rows) < want - 3:   # abcmp.py game_problem: the last vblanks of a game are not recorded
            return 'NO-RESULTS', 'game %d has %d vblanks in its record, the chain asks for %s: it did not reach its end' % (
                g, len(rows), want)
        recs.append((fields, rows))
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
    first = next((i for i in range(min(len(ra), len(rb))) if any(ra[i][fa.index(c)] != rb[i][fb.index(c)] for c in cols)), None)
    guest = ('guest ram/cycle/pc the same at every vblank' if first is None else
             'guest ram/cycle/pc part at vblank %d (not judged: share timing)' % (first + 1))
    for n in common:
        if maps[0][n] != maps[1][n]:
            return 'FAIL', 'disc bytes differ: after %d sectors game %d hash %08x, game %d %08x (%s)' % (
                n, a, maps[0][n], b, maps[1][n], guest)
    if len(common) < MIN_COMMON:
        return 'NO-RESULTS', 'only %d sector counts in common (games read %d and %d sectors); %d needed' % (
            len(common), max(maps[0] or [0]), max(maps[1] or [0]), MIN_COMMON)
    return None, 'disc bytes the same at %d sector counts (games read %d and %d sectors); %s' % (
        len(common), max(maps[0]), max(maps[1]), guest)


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
    """(KiB/s, median p50 ms) of the run's 16 KB 1-in-flight benchmark rounds, or (None, None) when it has none."""
    p50 = [int(kv(ln)['p50_ms']) for lines in parts(run).values() for ln in lines
           if ln.startswith('smbbench: round=') and ' depth=1 req=16384 ' in ln and 'p50_ms=' in ln]
    if not p50:
        return None, None
    med = statistics.median(p50)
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
    fields = dict(kibs=rate, p50_ms=p50, min_kibs=floor, k=k, pairs=pairs, wii=ref.get('wii'))
    res = None
    if rate is None:
        res = 'NO-RESULTS', 'no 16 KB 1-in-flight "smbbench: round=" line: no link rate (a SmbBench=1 step first, debug build)'
    elif rate < floor:
        res = 'NO-RESULTS', 'link too slow: %d KiB/s (16 KB p50 %s ms) < %d KiB/s; the silences are not judged (%s)' % (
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
            'stream': 'link >= min_kibs KiB/s (16 KiB / median p50 of the 16 KB 1-in-flight rounds), else NO-RESULTS; '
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
        print('link: %s' % ('%d KiB/s (16 KB p50 %s ms)' % (rate, p50) if rate else 'no 16 KB 1-in-flight smbbench round'))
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
