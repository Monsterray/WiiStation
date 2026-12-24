#!/usr/bin/env python3
"""benchdb.py -- every chained run's per-game numbers in one SQLite file, bench.sqlite in the
baselines store outside git (WS_BASELINES; the default is in scripts/tools.py),
so "where does this version stand" and "what changed" are one query, not a hunt through .runs/.

  benchdb.py ingest RUN_DIR... [--note TEXT]   add or replace runs (wsx.sh chain and wii_lab.py call it)
  benchdb.py backfill                          ingest every chained run under .runs/, the baselines store and the run archive
  benchdb.py migrate                           bring a database of older ids and guessed versions up to date (backup first)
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
A run's id says where it is, whichever checkout ingested it: .runs/NAME (the main checkout), wt/WORKTREE/NAME,
baselines/NAME, archive/DATE/WORKTREE/NAME. A command takes the id, an id the run had before (table aliases), or the
bare NAME while only one run has it. Copies of one run are stored once.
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
import chainfile  # noqa: E402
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
CREATE TABLE IF NOT EXISTS aliases (alias TEXT PRIMARY KEY, run_id TEXT);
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
VERSION_SRC = ('log', 'dol', 'commit')   # what a version was read from, best evidence first (version_of)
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
    # wsx.sh ends the first line with autoboot=PATH, wii_lab.py's has "wii=ADDRESS chain=PATH secs=N": the paths may have spaces
    for key, value in (('chain', r'(.+?)(?= secs=|$)'), ('autoboot', r'(.+)$'), ('wii', r'(\S+)')):
        m = re.search(r'\b%s=%s' % (key, value), text, re.M)
        if m:
            info[key] = m.group(1).strip()
    for key in ('settings', 'env', 'platform'):
        m = re.search(r'^%s: ?(.*)$' % key, text, re.M)
        if m:
            info[key] = m.group(1).strip()
    m = re.search(r'commit: (\w+)(\+dirty)?', text)
    if m:
        info['commit'] = m.group(1) + (m.group(2) or '')
    return info


log_path = chain_table.results_log   # the play build's play_<boot>.log, else perf.log


def posix(path):
    return os.path.abspath(path).replace('\\', '/')


def same_path(a, b):
    return os.path.normcase(os.path.abspath(a)) == os.path.normcase(os.path.abspath(b))


def checkout_of(run):
    """The root of the checkout whose .runs/ holds the run, or None (the baselines store, the run archive)."""
    root, sep, _ = posix(run).partition('/.runs/')
    return root if sep else None


@functools.lru_cache(None)
def main_checkout():
    """The checkout that owns the .git folder: the same one asked from any of its worktrees."""
    common = git('rev-parse', '--path-format=absolute', '--git-common-dir')
    return os.path.dirname(common) if common else REPO


def run_id(run):
    """A run's id, from its folder alone (the forms are in the text at the top); another folder's full path."""
    path, root = posix(run), checkout_of(run)
    if same_path(os.path.dirname(path), tools.baselines()):
        return 'baselines/' + os.path.basename(path)
    _, archived, rest = path.partition('/run_archive/')
    if archived:   # DATE/WORKTREE/NAME, in some with a runs/ before NAME
        return 'archive/' + re.sub(r'^([^/]+/[^/]+)/runs/', r'\1/', rest)
    if not root:
        return path
    name = path[len(root) + len('/.runs/'):]
    return '.runs/' + name if same_path(root, main_checkout()) else 'wt/%s/%s' % (os.path.basename(root), name)


def resolve(db, name):
    """The id of the run a user names: an id, a former id, or the end of just one id. Exits when it names none or several."""
    for want in (name, '.runs/' + name):
        hit = (db.execute('SELECT id FROM runs WHERE id=?', (want,)).fetchone()
               or db.execute('SELECT run_id FROM aliases JOIN runs ON id=run_id WHERE alias=?', (want,)).fetchone())
        if hit:
            return hit[0]
    hits = [i for i, in db.execute('SELECT id FROM runs WHERE substr(id, -length(?1)) = ?1 ORDER BY id', ('/' + name,))]
    if len(hits) != 1:
        sys.exit('%s: %s' % (name, 'more than one run: ' + ' '.join(hits) if hits else 'not in the database (ingest it)'))
    return hits[0]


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


def named_file(run, path):
    """The file a path in run.info names (relative to the run's checkout, or absolute), or None when it is not there."""
    path = re.sub(r'^/([a-zA-Z])/', r'\1:/', path) if os.name == 'nt' else path   # Git Bash's form of a drive
    path = os.path.join(checkout_of(run) or '', path)
    return path if os.path.isabs(path) and os.path.isfile(path) else None


def booted_chain(run, info):
    """Did the run boot a chain file? run.info names the file (wii_lab.py's chain= can be a single game's autoboot too), and
    its first line says which it is. A file that is gone proves nothing: False."""
    path = named_file(run, info.get('chain') or info.get('autoboot') or '')
    return bool(path) and chainfile.read(path).kind == 'chain'


def named_dol(run, info):
    """The file run.info's dol= names (a path from the run's checkout, or debug/release/play: that build's output), or None."""
    dol, root = info.get('dol'), checkout_of(run)
    if not dol:
        return None
    if dol in ('debug', 'release', 'play'):
        path = str(ws_paths.dol(dol, root)) if root else ''
        return path if os.path.isfile(path) else None
    return named_file(run, dol)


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


def read_run(run, note=None):
    """(the runs row, [its results rows without run_id]) of a run directory, or None when it is not a chained run: no game
    has an end line, and it is not a chain that a fatal line stopped in its first game."""
    log = log_path(run)
    if not os.path.isfile(log):
        return None
    text = open(log, encoding='utf-8', errors='replace').read()
    info = run_info(run)
    gs = chain_table.games(log)
    if not gs and not (fatals(text) and booted_chain(run, info)):
        return None
    m = re.search(r'^# run started (.*?), build (.*)$', text, re.M)
    started, build = (m.group(1), m.group(2)) if m else (None, None)
    gates = probe_line(text)[1]
    dol = run_dol(run, info, build)
    version, src = version_of(text, dol, info)
    vsig = gates.get('vsig')
    if vsig is None:
        vsig = 1 if any(os.path.getsize(f) for f in glob.glob(os.path.join(run, 'vsig_*.bin'))) else None   # wii_lab gets empty ones back
    row = dict(
        id=run_id(run), path=os.path.abspath(run), started=started, build=build, version=version, version_src=src,
        commit_sha=info.get('commit'), platform='wii' if info.get('platform', '').startswith('hardware') or info.get('wii') else 'dolphin',
        preset=preset_of(gates) if gates else release_preset(info), probes=json.dumps(gates) if gates else None, vsig=vsig,
        dol=info.get('dol'), dol_sha1=sha1(dol) if dol else None, chain=info.get('chain') or info.get('autoboot'),
        settings=info.get('settings'), env=info.get('env'), note=note)
    closes = [dict(kv.split('=') for kv in c.split())
              for c in re.findall(r'^gameclose: (.*)$', text, re.M)]
    stopped = fatals(text)
    results = []
    for i, (n, rom, vbl, b) in enumerate(gs):
        base, _, sets = rom.partition(' {')
        name = re.sub(r'\s*[\[(].*$', '', os.path.splitext(base)[0])
        r = chain_table.row(b, vbl) or {}
        c = closes[i] if i < len(closes) else {}
        results.append(dict(
            n=n, game=name, sets=sets.rstrip('}') or None, rom=base, vblanks=vbl, wall_s=r.get('wall_s'),
            **{col: r.get(col) for col in COLS}, mem1_min_kb=b.get('mem2map', {}).get('mem1_min_kb'),
            malloc_close_kb=c.get('malloc_used_kb'), mem1_close_kb=c.get('mem1_free_kb'), lr_dyn_close_kb=c.get('lr_dyn_kb'),
            fatal=stopped.pop(n, None), block=json.dumps(b)))
    results += [dict(n=n, **stopped_game(text, reason)) for n, reason in stopped.items()]   # never reached its end line
    return row, results


def home(rid):
    """WORKTREE/NAME of an id, the same before and after the worktree's runs are archived."""
    return '/'.join(rid.split('/')[-2:])


def same_run(db, old, row, results):
    """Is the stored run `old` the one just read? The start, the build and every game's counters must match, to the microsecond."""
    ended = [(r['n'], r['rom'], r['sets'], r['vblanks'], r['block']) for r in results if r.get('rom') is not None]
    stored = [tuple(r) for r in db.execute('SELECT n, rom, sets, vblanks, block FROM results WHERE run_id=? AND rom IS NOT NULL '
                                           'ORDER BY rowid', (old['id'],))]
    return (old['started'], old['build'], stored) == (row['started'], row['build'], ended)


def originality(run):
    """Sort key: the run itself before its copies. A copy often lacks run.info, and its log is younger (a run that failed to
    start can also hold the log of the run before it)."""
    path, log = run['path'], log_path(run['path'])
    there = os.path.isfile(log)
    return not there, not os.path.isfile(os.path.join(path, 'run.info')), os.path.getmtime(log) if there else 0, run['id']


def evidence_rank(src):
    return VERSION_SRC.index(src) if src in VERSION_SRC else len(VERSION_SRC)


def keep_evidence(row, old):
    """Fill row from the same run's earlier row with what its folder no longer shows (runs_prune.py removes boot.dol and the
    vsig files, an archive has no worktree), and the note."""
    if evidence_rank(old['version_src']) < evidence_rank(row['version_src']):
        row.update(version=old['version'], version_src=old['version_src'])
    if old['version_src'] in ('log', 'dol'):   # else the hash of whatever file had the DOL's name when it was ingested
        row['dol_sha1'] = row['dol_sha1'] or old['dol_sha1']
    for col in ('commit_sha', 'preset', 'probes', 'vsig', 'dol', 'chain', 'settings', 'env', 'note'):
        if row[col] is None:
            row[col] = old[col]


def store(db, row, results):
    """Store a run read by read_run(), in place of what was stored for it. A copy of a stored run is not stored again: its
    id becomes a former id of the original. Returns the id the run is stored under.
    Only a run with the same start time can be a copy: a log without one (a release build's is only its end lines) is equal
    in every run of its chain, so there it takes the same folder, or the archive of that worktree's run (home)."""
    near = db.execute('SELECT * FROM runs WHERE id=?1 OR path=?2 OR started=?3 OR substr(id, -length(?4)) = ?4',
                      (row['id'], row['path'], row['started'], '/' + home(row['id']))).fetchall()
    same = [old for old in near if same_run(db, old, row, results)]
    here = [old for old in near if same_path(old['path'], row['path'])]   # the folder's earlier run, when its name was used again
    best = min([row] + same, key=originality)
    if best is row:
        if any(old['id'] == row['id'] for old in near if old not in same + here):
            row['id'] = posix(row['path'])   # two worktrees of one name: neither may replace the other's run
        for old in same:
            if old in here or not os.path.isdir(old['path']):
                keep_evidence(row, old)
    for old in same + here:
        if old['id'] != best['id']:
            add_alias(db, old['id'], best['id'])
        if best is row or old['id'] != best['id']:
            db.execute('DELETE FROM runs WHERE id=?', (old['id'],))
    if best is row:
        db.execute('DELETE FROM aliases WHERE alias=?', (row['id'],))
        insert(db, 'runs', row)
        for r in results:
            insert(db, 'results', dict(run_id=row['id'], **r))
    else:
        add_alias(db, row['id'], best['id'])
    return best['id']


def add_alias(db, former, now):
    db.execute('UPDATE aliases SET run_id=? WHERE run_id=?', (now, former))
    db.execute('INSERT OR REPLACE INTO aliases VALUES (?,?)', (former, now))


def ingest(db, run, note=None, quiet=False):
    """Add or replace one run; the number of games in it (0: not a chained run)."""
    read = read_run(run, note)
    if not read:
        return 0
    row, results = read
    rid = row['id']
    with db:   # one run, one transaction: parallel ingests wait for it, a failed one leaves nothing
        db.execute('BEGIN IMMEDIATE')
        kept = store(db, row, results)
    if not quiet:
        print('%s: %s' % (rid, '%d games, %s %s %s' % (len(results), row['platform'], row['version'] or '?', row['preset'] or '')
                          if kept == row['id'] else 'a copy of %s, not stored again' % kept))
    return len(results)


def run_folders():
    """Every folder a chained run may be in: .runs/ of the main checkout and of this one, the baselines store, the archive."""
    library = tools.get('GAME_LIBRARY', False)
    places = {os.path.join(main_checkout(), '.runs', '*'), os.path.join(REPO, '.runs', '*'), os.path.join(tools.baselines(), '*')}
    if library:
        places |= {os.path.join(library, 'run_archive', '*', '*', '*'), os.path.join(library, 'run_archive', '*', '*', 'runs', '*')}
    return sorted({posix(d) for place in places for d in glob.glob(place) if os.path.isdir(d)})


def ingest_all(db, folders):
    """(runs, games) ingested. One damaged log does not stop the rest."""
    counts = []
    for run in folders:
        try:
            counts.append(ingest(db, run, quiet=True))
        except (OSError, ValueError, KeyError, sqlite3.IntegrityError) as e:
            print('skipped %s: %r' % (run, e))
    return sum(n > 0 for n in counts), sum(counts)


def migrate(db):
    """Bring every stored run to run_id()'s ids and version_of()'s evidence, and drop copies. A run whose folder is gone is
    only in the database: its numbers stay, a version guessed from the build date goes. Safe to run again."""
    with db:
        db.execute('BEGIN IMMEDIATE')
        db.execute('PRAGMA defer_foreign_keys = ON')
        runs = [tuple(r) for r in db.execute('SELECT id, path FROM runs')]
        for old, path in runs:
            new = run_id(path)
            if new != old:
                db.execute('UPDATE runs SET id=? WHERE id=?', (new, old))
                db.execute('UPDATE results SET run_id=? WHERE run_id=?', (new, old))
                add_alias(db, old, new)
        db.execute("UPDATE runs SET version=NULL WHERE version_src='date'")
        db.execute('UPDATE runs SET version_src=NULL WHERE version IS NULL')
        db.execute("UPDATE runs SET commit_sha=NULL WHERE commit_sha LIKE 'date:%'")
    ingest_all(db, [path for _, path in runs])


def backup(db):
    """Copy the database beside itself; the copy's path."""
    path = '%s.before-migrate-%s' % (DB, time.strftime('%Y%m%d-%H%M%S'))
    copy = sqlite3.connect(path)
    db.backup(copy)
    copy.close()
    return path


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
        print('backfill: %d runs, %d game results read into %s' % (*ingest_all(db, run_folders()), DB))
    elif cmd == 'migrate':
        count = 'SELECT count(*) FROM runs'
        print('backup: %s' % backup(db))
        before = db.execute(count).fetchone()[0]
        migrate(db)
        print('migrate: %d runs, %d after merging copies' % (before, db.execute(count).fetchone()[0]))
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
        ra, rb = [resolve(db, x.replace('\\', '/').rstrip('/')) for x in a[1:3]]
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
            print('%s: %s' % (x, dict(info)))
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
