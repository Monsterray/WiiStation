#!/usr/bin/env python3
"""benchdb.py -- every chained run's per-game numbers in one SQLite file, bench.sqlite in the
baselines store outside git (WS_BASELINES; the default is in scripts/tools.py),
so "where does this version stand" and "what changed" are one query, not a hunt through .runs/.

  benchdb.py ingest RUN_DIR... [--note TEXT]   add or replace runs (wsx.sh chain and wii_lab.py call it)
  benchdb.py backfill                          ingest every chained run under .runs/ and the baselines store
  benchdb.py runs [--platform wii|dolphin] [--version V] [--limit N]
  benchdb.py latest [--platform wii] [--version V] [--preset speed]
                                               each game's most recent result
  benchdb.py compare RUN_A RUN_B               per game, matched on name and chain settings
  benchdb.py history GAME [--platform wii]     one game over time (GAME: a substring)
  benchdb.py probe-cost [--wii W] [--preset P] what each probe preset costs, measurement by measurement
                                               (scripts/probe_cost.py report writes the table probe_cost)
  benchdb.py sql "SELECT ..."                  anything else

Tables: runs (one per run directory: platform, version and where it was read (version_src: log, dol or
commit, see version_of; both empty when unknown), commit, preset, probe gates, DOL hash)
and results (one per chained game: chain_table.py's columns, MEM1/malloc, a fatal: line, and
the game's whole last perf block as JSON for questions nobody has asked yet; a game that a fatal: line
stopped before its end line has a row too, named by its disc id, with no speed or shares). Only runs with the
same preset compare: every preset but speed carries the vsig RAM hash (Docs/testing/PROBE_COST.md).
probe_cost: one row per measurement and preset (scripts/probe_cost.py): flat-out Wii seconds of
play_cost.txt against release, the load at normal speed, the runs it came from.
"""
import functools
import glob
import hashlib
import json
import os
import re
import sqlite3
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chain_table  # noqa: E402
from cliutil import flag  # noqa: E402
from wsversion import from_dol, parse_header  # noqa: E402
import tools  # noqa: E402
import ws_paths  # noqa: E402

REPO = chain_table.REPO
DB = os.environ.get('WSX_BENCHDB') or tools.baselines('bench.sqlite')
COLS = chain_table.COLS
GATES = ('trace', 'gpu', 'cpu', 'vsig', 'gpusplit', 'gte', 'spu', 'pmc', 'hprof', 'texcheck', 'ach', 'play', 'gate', 'cov', 'gputil')

SCHEMA = '''
CREATE TABLE IF NOT EXISTS runs (
  id TEXT PRIMARY KEY, path TEXT, started TEXT, build TEXT, version TEXT, version_src TEXT,
  commit_sha TEXT, platform TEXT, preset TEXT, probes TEXT, vsig INTEGER, dol TEXT, dol_sha1 TEXT,
  chain TEXT, settings TEXT, env TEXT, note TEXT, ingested TEXT DEFAULT CURRENT_TIMESTAMP);
CREATE TABLE IF NOT EXISTS results (
  run_id TEXT REFERENCES runs(id) ON DELETE CASCADE, n INTEGER, game TEXT, sets TEXT, rom TEXT,
  vblanks INTEGER, wall_s REAL, %s,
  mem1_min_kb INTEGER, malloc_close_kb INTEGER, mem1_close_kb INTEGER, lr_dyn_close_kb INTEGER,
  fatal TEXT, block TEXT, PRIMARY KEY (run_id, n));
CREATE INDEX IF NOT EXISTS results_game ON results(game);
CREATE TABLE IF NOT EXISTS probe_cost (
  measure TEXT, wii TEXT, preset TEXT, recorded TEXT DEFAULT CURRENT_TIMESTAMP, commit_sha TEXT, n INTEGER,
  flat_s REAL, flat_spread REAL, overhead_pct REAL, load REAL, load_spread REAL, load_vs_speed REAL,
  gates TEXT, runs TEXT, games TEXT, PRIMARY KEY (measure, preset));
''' % ', '.join('%s REAL' % c for c in COLS)

PRESETS = {   # scripts/build.sh's presets, by the gates that tell them apart (first match wins)
    # gate= and cov= are on the version line since 2026-12-13; an older gate or cov run reads as light
    'cov': dict(cov=1),
    'gate': dict(gate=1),
    'speed': dict(trace=0, gpu=0, vsig=0, gpusplit=0, pmc=0, hprof=0, play=0),
    'light': dict(trace=0, gpu=0, vsig=1, vsig_every=60, gpusplit=0, pmc=0, hprof=0),
    # light before vsig_every (2026-12-13): a vsig record at every vblank, much dearer than light; never compare the two
    'light1': dict(trace=0, gpu=0, vsig=1, vsig_every=1, gpusplit=0, pmc=0, hprof=0),
    'deep': dict(trace=0, gpu=0, vsig=1, gpusplit=1, texcheck=0),
    'texcheck': dict(gpusplit=1, texcheck=1),
    'pmc': dict(vsig=0, pmc=1),
    'hprof': dict(vsig=0, hprof=1),
    'play': dict(play=1),
    'all': dict(trace=1, gpu=1, vsig=1),
}
GATE_DEFAULTS = {'vsig_every': 1}   # gates an older perf.log does not name: its build took a vsig record at every vblank


def connect():
    # Parallel abcheck runs (BASE and NEW) ingest at the same time: wait for the lock.
    os.makedirs(os.path.dirname(os.path.abspath(DB)), exist_ok=True)   # a new PC has no store yet
    db = sqlite3.connect(DB, timeout=60)
    db.row_factory = sqlite3.Row
    db.execute('PRAGMA foreign_keys = ON')
    db.executescript(SCHEMA)
    return db


def git(*args):
    try:
        return subprocess.run(['git', '-C', REPO] + list(args), capture_output=True, text=True,
                              timeout=30).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return ''


@functools.lru_cache(None)
def version_at(sha):
    # src/wii/version.h since the 2026-11-29 layout move, Gamecube/version.h before it
    return parse_header(git('show', sha + ':src/wii/version.h')) or parse_header(git('show', sha + ':Gamecube/version.h'))


def preset_of(g):
    for name, want in PRESETS.items():
        if all(g.get(k, GATE_DEFAULTS.get(k)) == v for k, v in want.items()):
            return name
    return 'custom'


def release_preset(info):
    """'release' for a run of a release DOL (no version line: a release build writes only the chain end lines), else None."""
    return 'release' if re.search(r'(?i)release', os.path.basename(info.get('dol', ''))) else None


def sha1(path):
    try:
        with open(path, 'rb') as f:
            return hashlib.sha1(f.read()).hexdigest()
    except OSError:
        return None


def run_info(run):
    info = {}
    try:
        text = open(os.path.join(run, 'run.info'), encoding='utf-8', errors='replace').read()
    except OSError:
        return info
    m = re.search(r'^dol=(.*?) \([^()]*?(?:, ([\d-]{10} [\d:]{8}))?\)', text, re.M)
    if m:   # dol=PATH (NAME, FILE TIME): the path may have spaces; wii_lab.py leaves the time out
        info.update({k: v for k, v in zip(('dol', 'dol_time'), m.groups()) if v})
    m = re.search(r'^started=(\S+ \S+)', text, re.M)
    if m:
        info['started'] = m.group(1)
    for key in ('chain', 'autoboot', 'wii'):
        m = re.search(r'\b%s=(\S+)' % key, text)
        if m:
            info[key] = m.group(1)
    for key in ('settings', 'env', 'platform'):
        m = re.search(r'^%s: ?(.*)$' % key, text, re.M)
        if m:
            info[key] = m.group(1).strip()
    m = re.search(r'commit: (\w+)(\+dirty)?', text)
    if m:
        info['commit'] = m.group(1) + (m.group(2) or '')
    return info


log_path = chain_table.results_log   # the play build's play_<boot>.log, else perf.log


def run_id(run):
    """A run's id: its path from the repo, or baselines/<name> for a run in the baselines store
    (the ids it had while the store was in the repo)."""
    run = os.path.abspath(run)
    base = os.path.abspath(tools.baselines())
    if os.path.normcase(os.path.dirname(run)) == os.path.normcase(base):
        return 'baselines/' + os.path.basename(run)
    return os.path.relpath(run, REPO).replace('\\', '/')


def probe_line(text):
    """(version, {gate: value}) from perf.log's "# version V probes trace=0 vsig=1 vsig_every=60 ..." line, or (None, {}).
    Gates the line does not name are left out (preset_of reads them as GATE_DEFAULTS)."""
    m = re.search(r'^# version (\S+) probes (.*)$', text, re.M)
    if not m:
        return None, {}
    return m.group(1), {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', m.group(2))}


def fatals(text):
    """{game number: its first "fatal:" line} of a perf.log's text. The emulator writes the line as the run stops
    (perf_prof.c perf_fatal_log), so it belongs to the game whose end line follows, or, with no end line after it,
    to the game after the last one that ended."""
    out, reason, n = {}, None, 0
    for ln in text.splitlines():
        end = chain_table.END.match(ln)
        if end:
            n = int(end['n'])
            if reason:
                out[n] = reason
            reason = None
        elif ln.startswith('fatal: ') and not reason:
            reason = ln[len('fatal: '):]
    if reason:
        out[n + 1] = reason
    return out


def stopped_game(text, reason):
    """The results fields of the game a fatal line stopped, which has no end line to name it: its disc id, the vblank it
    reached and its last perf block. No speed or shares: it did not run to its end."""
    tail = text.rsplit(chain_table.END_PREFIX, 1)[-1]
    disc = re.search(r'^fixes: .*\bcdrom=(\w+)', tail, re.M)
    vblank = re.search(r'\bvblank=(\d+)', reason)
    block = chain_table.parse_block(tail.rsplit('--- perf', 1)[-1].splitlines())
    return dict(game=disc.group(1) if disc else None, vblanks=int(vblank.group(1)) if vblank else None,
                mem1_min_kb=block.get('mem2map', {}).get('mem1_min_kb'), fatal=reason, block=json.dumps(block))


def insert(db, table, row):
    """Insert {column: value}; the columns row does not name stay NULL."""
    db.execute('INSERT INTO %s (%s) VALUES (%s)' % (table, ', '.join(row), ', '.join('?' * len(row))), list(row.values()))


def checkout_of(run):
    """The root of the checkout whose .runs/ holds the run, or None (the baselines store, the run archive)."""
    root, sep, _ = os.path.abspath(run).replace('\\', '/').partition('/.runs/')
    return root if sep else None


def named_dol(run, info):
    """The file run.info's dol= names (a path from the run's checkout, or debug/release/play: that build's output), or None."""
    dol, root = info.get('dol'), checkout_of(run)
    if not dol:
        return None
    if dol in ('debug', 'release', 'play'):
        path = str(ws_paths.dol(dol, root)) if root else ''
    else:
        path = re.sub(r'^/([a-zA-Z])/', r'\1:/', dol) if os.name == 'nt' else dol   # Git Bash's form of a drive
        path = os.path.join(root or '', path)
        path = path if os.path.isabs(path) else ''
    return path if os.path.isfile(path) else None


def same_build(dol, build, info):
    """Is this file still the build the run booted? A DOL is often rebuilt in place, so its name proves nothing. The proof is
    perf.log's build time compiled into it; for a log without one, the file time run.info gives, or that it has not
    changed since the run started."""
    if build:
        with open(dol, 'rb') as f:
            data = f.read()
        return all(part.encode() in data for part in build.rsplit(' ', 1))   # __DATE__ and __TIME__, two strings
    mtime = time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(os.path.getmtime(dol)))
    if info.get('dol_time'):
        return mtime == info['dol_time']
    return 'started' in info and mtime <= info['started']


def run_dol(run, info, build):
    """The DOL the run booted: its own copy (wsx.sh keeps boot.dol), else the one run.info names if that is still the
    same build. None when neither is there."""
    own = os.path.join(run, 'boot.dol')
    if os.path.isfile(own):
        return own
    named = named_dol(run, info)
    return named if named and same_build(named, build, info) else None


def version_of(text, dol, info):
    """(version, version_src) of a run from its own evidence, best first; (None, None) without any.
    log     perf.log's version line, written by the build itself (since 5.17.0)
    dol     the version string in the DOL the run booted (since 2026-10-01)
    commit  version.h at the commit run.info names: the checkout's version, which a DOL built elsewhere need not have
    The build date is no evidence: the 2026-10-24 bench rebuilt 5.9 to 5.16 in one hour."""
    found = ((probe_line(text)[0], 'log'), (dol and from_dol(dol), 'dol'),
             ('commit' in info and version_at(info['commit'].split('+')[0]), 'commit'))
    return next(((v, src) for v, src in found if v), (None, None))


def ingest(db, run, note=None, quiet=False):
    log = log_path(run)
    if not os.path.isfile(log):
        return 0
    gs = chain_table.games(log)
    if not gs:
        return 0
    text = open(log, encoding='utf-8', errors='replace').read()
    info = run_info(run)
    m = re.search(r'^# run started (.*?), build (.*)$', text, re.M)
    started, build = (m.group(1), m.group(2)) if m else (None, None)
    gates = probe_line(text)[1]
    dol = run_dol(run, info, build)
    version, src = version_of(text, dol, info)
    vsig = gates.get('vsig')
    if vsig is None:
        vsig = 1 if any(os.path.getsize(f) for f in glob.glob(os.path.join(run, 'vsig_*.bin'))) else None   # wii_lab gets empty ones back
    rid = run_id(run)
    platform = 'wii' if info.get('platform', '').startswith('hardware') or info.get('wii') else 'dolphin'
    db.execute('DELETE FROM runs WHERE id=?', (rid,))
    db.execute('INSERT INTO runs (id, path, started, build, version, version_src, commit_sha, platform, '
               'preset, probes, vsig, dol, dol_sha1, chain, settings, env, note) '
               'VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)',
               (rid, os.path.abspath(run), started, build, version, src, info.get('commit'), platform,
                preset_of(gates) if gates else release_preset(info), json.dumps(gates) if gates else None, vsig,
                info.get('dol'), sha1(dol) if dol else None,
                info.get('chain') or info.get('autoboot'), info.get('settings'), info.get('env'), note))
    closes = [dict(kv.split('=') for kv in c.split())
              for c in re.findall(r'^gameclose: (.*)$', text, re.M)]
    stopped = fatals(text)
    for i, (n, rom, vbl, b) in enumerate(gs):
        base, _, sets = rom.partition(' {')
        name = re.sub(r'\s*[\[(].*$', '', os.path.splitext(base)[0])
        r = chain_table.row(b, vbl) or {}
        c = closes[i] if i < len(closes) else {}
        insert(db, 'results', dict(
            run_id=rid, n=n, game=name, sets=sets.rstrip('}') or None, rom=base, vblanks=vbl, wall_s=r.get('wall_s'),
            **{col: r.get(col) for col in COLS}, mem1_min_kb=b.get('mem2map', {}).get('mem1_min_kb'),
            malloc_close_kb=c.get('malloc_used_kb'), mem1_close_kb=c.get('mem1_free_kb'), lr_dyn_close_kb=c.get('lr_dyn_kb'),
            fatal=stopped.pop(n, None), block=json.dumps(b)))
    for n, reason in stopped.items():   # the game that never reached its end line
        insert(db, 'results', dict(run_id=rid, n=n, **stopped_game(text, reason)))
    db.commit()
    if not quiet:
        print('%s: %d games, %s %s %s' % (rid, len(gs), platform, version or '?', preset_of(gates) if gates else ''))
    return len(gs)


def record_probe_cost(db, measure, wii, rows):
    """Store one probe_cost.py measurement (its rows: preset, n, flat_s, ...), replacing an earlier one of that name."""
    db.execute('DELETE FROM probe_cost WHERE measure=?', (measure,))
    head = git('rev-parse', 'HEAD')
    for r in rows:
        db.execute('INSERT INTO probe_cost (measure, wii, preset, commit_sha, n, flat_s, flat_spread, overhead_pct, load, '
                   'load_spread, load_vs_speed, gates, runs, games) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?)',
                   (measure, wii, r['preset'], head, r['n'], r['flat_s'], r['flat_spread'], r['overhead'], r['load'],
                    r['load_spread'], r['load_vs_speed'], json.dumps(r['gates']), json.dumps(r['runs']),
                    json.dumps(dict(flat=r['flat_game'], load=r['load_game']))))
    db.commit()


def table(rows, cols):
    rows = [dict(r) for r in rows]
    if not rows:
        print('(nothing)')
        return
    w = {c: max(len(c), *(len(fmt(r[c])) for r in rows)) for c in cols}
    print('  '.join(c.ljust(w[c]) for c in cols))
    for r in rows:
        print('  '.join(fmt(r[c]).ljust(w[c]) for c in cols))


def fmt(v):
    if v is None:
        return '-'
    if isinstance(v, float):
        return '%.2f' % v
    return str(v)


def where(args, prefix='r.'):
    cond, par = [], []
    for key, col in (('--platform', 'platform'), ('--version', 'version'), ('--preset', 'preset')):
        v = flag(args, key)
        if v is not None:
            cond.append('%s%s=?' % (prefix, col))
            par.append(v)
    return (' AND '.join(cond) or '1'), par


def main():
    a = sys.argv[1:]
    if not a or a[0] in ('-h', '--help'):
        sys.exit(__doc__)
    db = connect()
    cmd = a[0]
    if cmd == 'ingest':
        note = flag(a, '--note')
        runs = [x for x in a[1:] if x != '--note' and x != note]
        if not sum(ingest(db, r, note) for r in runs):
            sys.exit('nothing ingested: no chained perf.log in %s' % ' '.join(runs))
    elif cmd == 'backfill':
        n = k = 0
        for perf in sorted(glob.glob(os.path.join(REPO, '.runs', '*', 'perf.log'))
                           + glob.glob(os.path.join(tools.baselines(), '*', 'perf.log'))):
            try:
                g = ingest(db, os.path.dirname(perf), quiet=True)
            except Exception as e:   # one damaged log must not stop the rest
                print('skipped %s: %s' % (perf, e))
                continue
            n, k = n + (g > 0), k + g
        print('backfill: %d runs, %d game results in %s' % (n, k, DB))
    elif cmd == 'runs':
        cond, par = where(a, '')
        lim = int(flag(a, '--limit') or 30)
        table(db.execute('SELECT id, started, platform, version, preset, chain, '
                         '(SELECT count(*) FROM results WHERE run_id=id) games FROM runs WHERE %s '
                         'ORDER BY started DESC LIMIT %d' % (cond, lim), par),
              ['id', 'started', 'platform', 'version', 'preset', 'games', 'chain'])
    elif cmd == 'latest':
        cond, par = where(a)
        table(db.execute('SELECT s.game, s.sets, s.vblanks, s.speed, s.load, s.psx, s.gpu, s.spu, s.mdec, '
                         's.mem1_min_kb, r.platform, r.version, r.preset, r.started, r.id FROM results s '
                         'JOIN runs r ON r.id=s.run_id WHERE %s AND s.speed IS NOT NULL AND '
                         'r.started = (SELECT max(r2.started) FROM results s2 JOIN runs r2 ON r2.id=s2.run_id '
                         'WHERE s2.game=s.game AND %s) GROUP BY s.game ORDER BY s.game'
                         % (cond, cond.replace('r.', 'r2.')), par + par),
              ['game', 'speed', 'load', 'psx', 'gpu', 'spu', 'mdec', 'mem1_min_kb', 'platform', 'version',
               'preset', 'id'])
    elif cmd == 'compare':
        ra, rb = a[1].rstrip('/'), a[2].rstrip('/')
        ra, rb = [x if x.startswith('.runs/') or x.startswith('baselines/') else '.runs/' + x for x in (ra, rb)]
        # a game twice in one chain pairs first with first, second with second (k)
        one = ('SELECT *, row_number() OVER (PARTITION BY game, coalesce(sets, "") ORDER BY n) k '
               'FROM results WHERE run_id=?')
        q = ('SELECT a.game, a.sets, a.speed sa, b.speed sb, a.load la, b.load lb, a.gpu ga, b.gpu gb, '
             'a.psx pa, b.psx pb FROM (%s) a JOIN (%s) b ON a.game=b.game AND a.k=b.k AND '
             'coalesce(a.sets,"")=coalesce(b.sets,"") ORDER BY a.n' % (one, one))
        rows = []
        for r in db.execute(q, (ra, rb)):
            r = dict(r)
            d = (r['sb'] or 0) - (r['sa'] or 0)
            r['d_speed'] = d
            r['d_load'] = (r['lb'] or 0) - (r['la'] or 0)
            r['flag'] = 'SLOWER' if d < -0.01 or r['d_load'] > 2 else ('faster' if d > 0.01 else '')
            rows.append(r)
        for x in (ra, rb):
            info = db.execute('SELECT platform, version, preset FROM runs WHERE id=?', (x,)).fetchone()
            print('%s: %s' % (x, dict(info) if info else 'NOT IN THE DB (ingest it)'))
        table(rows, ['game', 'sa', 'sb', 'd_speed', 'la', 'lb', 'd_load', 'ga', 'gb', 'flag'])
    elif cmd == 'history':
        cond, par = where(a)
        table(db.execute('SELECT r.started, r.platform, r.version, r.preset, s.game, s.vblanks, s.speed, '
                         's.load, s.gpu, r.id FROM results s JOIN runs r ON r.id=s.run_id WHERE '
                         's.game LIKE ? AND %s ORDER BY r.started' % cond, ['%' + a[1] + '%'] + par),
              ['started', 'platform', 'version', 'preset', 'game', 'vblanks', 'speed', 'load', 'gpu', 'id'])
    elif cmd == 'probe-cost':
        cond, par = ['1=1'], []
        for key, col in (('--wii', 'wii'), ('--preset', 'preset')):
            v = flag(a, key)
            if v:
                cond.append('%s=?' % col)
                par.append(v)
        table(db.execute('SELECT recorded, wii, measure, preset, n, flat_s, overhead_pct, load, load_vs_speed, commit_sha '
                         'FROM probe_cost WHERE %s ORDER BY recorded, measure' % ' AND '.join(cond), par),
              ['recorded', 'wii', 'measure', 'preset', 'n', 'flat_s', 'overhead_pct', 'load', 'load_vs_speed', 'commit_sha'])
    elif cmd == 'sql':
        cur = db.execute(a[1])
        table(cur.fetchall(), [d[0] for d in cur.description or []])
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
