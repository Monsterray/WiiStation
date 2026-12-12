#!/usr/bin/env python3
"""test_tier.py smoke | area NAME | changed [BASE] | release   [--list] [--no-wii] [--only ID,..] [--dol PATH]

The test runner (Docs/testing/TEST_TIERS.md): reads tests/manifest.toml, picks the tier's tests, builds each build
preset once (the DOL is copied into the tier folder, so a later build cannot change what a test boots), runs host
tests, then Dolphin tests (an ab pair as two Dolphins at once), then Wii tests (wii_run.py, the bench queue), and
judges each against its manifest entry on top of its run's verdict (run_verdict.py).

  smoke          the tests with tier "smoke"
  area NAME      the tests of area NAME with tier "area"
  changed [BASE] the areas whose [area.*].paths match the files changed since the merge base with BASE (default
                 develop; committed, uncommitted and untracked), then their area tests; an area with no test is a SKIP
  release        the tests with tier "release"; no SKIP is allowed
  --list         print the plan only
  --no-wii       Wii tests are SKIP ("no Wii run"): the tier cannot PASS, it is INCOMPLETE at best
  --only ID,..   only these tests (ids as in the manifest; a test on two Wiis is ID@devwii, ID@lrwii)
  --dol PATH     boot this DOL in every Dolphin and Wii test instead of building

Per test: PASS | FAIL | NO-RESULTS | RAN (ran, nothing judged, or judge = "report") | SKIP (with its reason) | WII-LOST.
Writes .runs/test_<tier>_<stamp>/summary.txt and summary.json, plus one log per test and the DOLs it built.
The tier: PASS (exit 0) when every test is PASS or an allowed SKIP; FAIL (exit 1) on any FAIL, NO-RESULTS or
WII-LOST; INCOMPLETE (exit 5) otherwise (a RAN, a SKIP that is not allowed). 2 = usage or manifest error.
"""
import argparse
import concurrent.futures
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import run_verdict as rv  # noqa: E402
from chain_table import results_log  # noqa: E402

MANIFEST = os.path.join(REPO, 'tests', 'manifest.toml')
PLATFORMS = ('host', 'dolphin', 'devwii', 'lrwii')
TIERS = ('smoke', 'area', 'release')
FIELDS = {'id', 'area', 'tiers', 'platform', 'build', 'cmd', 'chain', 'args', 'ab', 'expect', 'needs_probes', 'judge',
          'note', 'timeout_s', 'skips_allowed'}
VERDICT_STATUS = {'OK': 'PASS', 'RAN': 'RAN', 'CHECK': 'FAIL', 'DIFFERS': 'FAIL', 'NO-RESULTS': 'NO-RESULTS',
                  'WII-LOST': 'WII-LOST'}
EXIT = {'PASS': 0, 'FAIL': 1, 'INCOMPLETE': 5}


# ---- the manifest ----

def load(path=MANIFEST):
    """(areas {name: [path patterns]}, tests [dict]) of the manifest, each test with one platform (a test on a list of
    platforms becomes one test per platform, id ID@PLATFORM). Raises ValueError with every problem found."""
    import tomllib   # Python 3.11+
    with open(path, 'rb') as f:
        doc = tomllib.load(f)
    areas = {k: v.get('paths', []) for k, v in doc.get('area', {}).items()}
    tests = doc.get('test', [])
    bad = problems(areas, tests)
    if bad:
        raise ValueError('tests/manifest.toml:\n  ' + '\n  '.join(bad))
    out = []
    for t in tests:
        plats = t['platform'] if isinstance(t['platform'], list) else [t['platform']]
        for p in plats:
            u = dict(t, platform=p)
            u.setdefault('base_id', t['id'])
            if len(plats) > 1:
                u['id'] = '%s@%s' % (t['id'], p)
            out.append(u)
    return areas, out


def problems(areas, tests, repo=REPO):
    """Every mistake in the manifest's tests, as text (empty: the manifest is sound)."""
    out, seen = [], set()
    for i, t in enumerate(tests):
        tid = t.get('id') or 'test %d' % (i + 1)
        if not re.fullmatch(r'[A-Za-z0-9_]+', str(t.get('id', ''))):
            out.append('%s: id must be a word' % tid)
        if tid in seen:
            out.append('%s: id used twice' % tid)
        seen.add(tid)
        out += ['%s: unknown field %s' % (tid, k) for k in sorted(set(t) - FIELDS)]
        out += ['%s: no area %s' % (tid, a) for a in t.get('area', []) if a not in areas]
        if not t.get('area'):
            out.append('%s: no area' % tid)
        if not t.get('tiers') or set(t['tiers']) - set(TIERS):
            out.append('%s: tiers must be some of %s' % (tid, ', '.join(TIERS)))
        plats = t.get('platform')
        plats = plats if isinstance(plats, list) else [plats]
        if not plats or set(plats) - set(PLATFORMS):
            out.append('%s: platform must be %s (or a list)' % (tid, ' | '.join(PLATFORMS)))
        host = plats == ['host']
        if host and not t.get('cmd'):
            out.append('%s: a host test needs cmd' % tid)
        if not host:
            if not t.get('build'):
                out.append('%s: needs build (wsx.sh build arguments)' % tid)
            if bool(t.get('cmd')) == bool(t.get('chain')):
                out.append('%s: needs exactly one of cmd and chain' % tid)
            if t.get('cmd') and set(plats) != {'dolphin'}:
                out.append('%s: cmd is for host and dolphin tests' % tid)
        if t.get('chain') and not os.path.isfile(os.path.join(repo, 'scripts', 'chains', t['chain'])):
            out.append('%s: no chain scripts/chains/%s' % (tid, t['chain']))
        if t.get('ab') is not None and (len(t['ab']) != 2 or not t.get('chain') or plats != ['dolphin']):
            out.append('%s: ab is two settings strings of a Dolphin chain test' % tid)
        if t.get('judge', 'verdict') not in ('verdict', 'report'):
            out.append('%s: judge is "verdict" or "report"' % tid)
        for rx in t.get('expect', []) + t.get('skips_allowed', []):
            try:
                re.compile(rx)
            except re.error as e:
                out.append('%s: bad regex %r: %s' % (tid, rx, e))
        if not isinstance(t.get('timeout_s', 0), int) or t.get('timeout_s', 0) <= 0:
            out.append('%s: timeout_s must be a positive number of seconds' % tid)
    return out


def glob_re(pat):
    """A path pattern of [area.*].paths as a regex: {a,b} alternatives, ** any depth, * and ? within one folder,
    [ch] a class."""
    m = re.search(r'\{([^{}]*)\}', pat)
    if m:
        return '(?:%s)' % '|'.join(glob_re(pat[:m.start()] + alt + pat[m.end():]) for alt in m.group(1).split(','))
    out, i = '', 0
    while i < len(pat):
        c = pat[i]
        if pat.startswith('**', i):
            out += '.*'
            i += 2
            continue
        if c == '*':
            out += '[^/]*'
        elif c == '?':
            out += '[^/]'
        elif c == '[':
            j = pat.index(']', i)
            out += pat[i:j + 1]
            i = j + 1
            continue
        else:
            out += re.escape(c)
        i += 1
    return out


def areas_for(paths, areas):
    """{area: [the changed paths it matched]} for the changed paths."""
    rx = {a: re.compile('^(?:%s)$' % '|'.join(glob_re(p) for p in pats)) for a, pats in areas.items() if pats}
    out = {}
    for p in paths:
        for a, r in rx.items():
            if r.match(p.replace('\\', '/')):
                out.setdefault(a, []).append(p)
    return out


def select(tests, tier, name=None, areas=()):
    """The tests of a tier: smoke/release by tier; area NAME (or the areas of `changed`) by area with tier "area"."""
    if tier in ('smoke', 'release'):
        return [t for t in tests if tier in t['tiers']]
    want = {name} if tier == 'area' else set(areas)
    return [t for t in tests if 'area' in t['tiers'] and want & set(t['area'])]


# ---- judging ----

def check_expect(lines, expect):
    """(status, reason) of expect regexes against a run's log lines: a regex whose "^word:" prefix has no line at all
    is NO-RESULTS (no evidence); one that matches no line is FAIL; all matched: (None, '')."""
    for rx in expect:
        if any(re.search(rx, ln) for ln in lines):
            continue
        m = re.match(r'\^([A-Za-z_][\w ]*:)', rx)
        if m and not any(ln.startswith(m.group(1)) for ln in lines):
            return 'NO-RESULTS', 'no "%s" line in perf.log (needed for /%s/)' % (m.group(1), rx)
        return 'FAIL', 'perf.log lacks /%s/' % rx
    return None, ''


def read_verdict(run):
    try:
        with open(os.path.join(run, 'verdict.json'), encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def log_lines(run):
    try:
        with open(results_log(run), encoding='utf-8', errors='replace') as f:
            return f.read().splitlines()
    except OSError:
        return []


def judge(t, run, cmd_rc=None, ab=None):
    """(status, reason) of one finished test from its run folder (the second run of an ab pair), the exit code of its
    cmd (cmd tests), and ab = (abcmp exit, its line, preset line, the first run's folder)."""
    v = read_verdict(run) if run else None
    if run and v is None:
        return 'NO-RESULTS', 'no verdict.json in %s' % run
    if ab:
        va = read_verdict(ab[3])
        if va is None:
            return 'NO-RESULTS', 'no verdict.json in %s' % ab[3]
        if va['status'] in ('NO-RESULTS', 'WII-LOST', 'CHECK'):
            return VERDICT_STATUS[va['status']], 'run A %s: %s' % (va['status'], '; '.join(va.get('reasons', []))[:150])
    status = VERDICT_STATUS.get(v['status'], 'NO-RESULTS') if v else 'PASS'
    reason = ('verdict %s: %s' % (v['status'], '; '.join(v.get('reasons', []))[:150])) if v and status != 'PASS' else ''
    if t.get('judge') == 'report':
        if status in ('PASS', 'RAN', 'FAIL'):
            return 'RAN', 'reported, not judged: verdict %s%s' % (v['status'], (' (' + reason + ')') if reason else '')
        return status, reason
    if status not in ('PASS', 'RAN'):
        return status, reason
    judged = status == 'PASS'
    if cmd_rc is not None:
        if cmd_rc != 0:
            return {1: 'FAIL', 2: 'NO-RESULTS', 3: 'WII-LOST'}.get(cmd_rc, 'FAIL'), 'command exit %d' % cmd_rc
        judged = True
    if t.get('needs_probes'):
        gaps = rv.probe_reasons(run, t['needs_probes'])
        if gaps:
            return 'NO-RESULTS', gaps[0]
        judged = True
    if ab:
        rc, line, preset = ab[:3]
        if preset.strip() != 'ok':
            return 'NO-RESULTS', 'the per-vblank record is not full (abcmp --preset): %s' % preset.strip()[:120]
        if rc == 1:
            return 'FAIL', 'the two settings differ: %s' % line[:150]
        if rc != 0:
            return 'NO-RESULTS', 'abcmp exit %d: %s' % (rc, line[:150])
        judged = True
    if t.get('expect'):
        st, why = check_expect(log_lines(run), t['expect'])
        if st:
            return st, why
        judged = True
    return ('PASS', '') if judged else ('RAN', 'nothing to judge: no expect, probe, ab or #expect in the chain')


def tier_result(results, tier):
    """PASS, FAIL or INCOMPLETE for a tier's results [{status, allowed}]."""
    if any(r['status'] in ('FAIL', 'NO-RESULTS', 'WII-LOST') for r in results):
        return 'FAIL'
    if all(r['status'] == 'PASS' or (r['status'] == 'SKIP' and r.get('allowed') and tier != 'release') for r in results):
        return 'PASS'
    return 'INCOMPLETE'


# ---- running ----

def bash():
    import tools
    return tools.git_bash() or 'bash'


def sh(cmd, log, timeout, env=None):
    """Run cmd (a list, or a string for bash -c) in the repo, output to log; the exit code, or None on a timeout."""
    argv = cmd if isinstance(cmd, list) else [bash(), '-c', cmd]
    with open(log, 'a', encoding='utf-8', errors='replace') as f:
        f.write('$ %s\n' % (cmd if isinstance(cmd, str) else ' '.join(cmd)))
        f.flush()
        try:
            return subprocess.run(argv, cwd=REPO, stdout=f, stderr=subprocess.STDOUT, timeout=timeout,
                                  env={**os.environ, 'WSX_NO_LLM': '1', **(env or {})}).returncode
        except subprocess.TimeoutExpired:
            f.write('\n(timed out after %d s)\n' % timeout)
            return None


def build(args, out):
    """wsx.sh build ARGS once; the DOL copied to out/dols/. (path, None) or (None, why)."""
    log = os.path.join(out, 'build_%s.log' % args.replace(' ', '_'))
    rc = sh([bash(), 'scripts/wsx.sh', 'build', *args.split()], log, 3600, {'WSX_NO_HOSTTEST': '1'})
    text = open(log, encoding='utf-8', errors='replace').read()
    m = re.search(r'^built (\S+\.dol)', text, re.M)
    if rc != 0 or not m:
        return None, 'build %s failed (exit %s, %s)' % (args, rc, log)
    os.makedirs(os.path.join(out, 'dols'), exist_ok=True)
    dol = os.path.join(out, 'dols', 'WiiSXRX_%s.dol' % args.replace(' ', '_'))
    shutil.copyfile(os.path.join(REPO, m.group(1)), dol)
    return dol.replace(os.sep, '/'), None   # a path bash -c and wsx.sh read as it is


def run_host(t, out, tier):
    log = os.path.join(out, t['id'] + '.log')
    rc = sh(t['cmd'], log, t.get('timeout_s', 600))
    text = open(log, encoding='utf-8', errors='replace').read()
    skips = sorted(set(re.findall(r'^SKIP (.*)$', text, re.M)))
    if rc is None:
        return dict(status='NO-RESULTS', reason='timed out after %d s' % t['timeout_s'], log=log)
    if rc != 0:
        fails = re.findall(r'^(?:FAIL|FAILED|BUILD FAILED)\b.*$', text, re.M)
        return dict(status='FAIL', reason='exit %d%s' % (rc, (': ' + fails[0][:120]) if fails else ''), log=log, skips=skips)
    allowed = [] if tier == 'release' else t.get('skips_allowed', [])
    other = [s for s in skips if not any(re.search(a, s) for a in allowed)]
    if other:
        return dict(status='SKIP', reason='not allowed in this tier: ' + ' | '.join(other)[:200], log=log, skips=skips)
    return dict(status='PASS', reason=('%d allowed skips' % len(skips)) if skips else '', log=log, skips=skips)


def run_dolphin(t, out, dol, stamp):
    name = 'tt%s_%s' % (stamp, t['id'].replace('@', '_'))
    log = os.path.join(out, t['id'] + '.log')
    run = os.path.join(REPO, '.runs', name)
    to = t.get('timeout_s', 900)
    if t.get('cmd'):
        rc = sh(t['cmd'].replace('{dol}', shlex.quote(dol)).replace('{run}', name), log, to)
        if rc is None:
            return dict(status='NO-RESULTS', reason='timed out after %d s' % to, log=log, run=run)
        if not os.path.isfile(os.path.join(run, 'run.info')):
            return dict(status='NO-RESULTS', reason='the command made no run (exit %s; see %s)' % (rc, log), log=log, run=run)
        st, why = judge(t, run, cmd_rc=rc)
        return dict(status=st, reason=why, log=log, run=run)
    chain = [bash(), 'scripts/wsx.sh', 'chain']
    tail = [t['chain'], '--dol', dol] + t.get('args', [])
    if not t.get('ab'):
        rc = sh(chain + [name] + tail, log, to)
        if rc is None:
            return dict(status='NO-RESULTS', reason='timed out after %d s' % to, log=log, run=run)
        st, why = judge(t, run)
        return dict(status=st, reason=why, log=log, run=run)
    names = [name + '_a', name + '_b']
    with concurrent.futures.ThreadPoolExecutor(2) as ex:   # two Dolphins at once, each with its own profile
        rcs = list(ex.map(lambda i: sh(chain + [names[i]] + tail + ['--set', t['ab'][i].replace(' ', ',')],
                                       log + '.%s' % 'ab'[i], to), (0, 1)))
    runs = [os.path.join(REPO, '.runs', n) for n in names]
    if None in rcs:
        return dict(status='NO-RESULTS', reason='timed out after %d s' % to, log=log, run=runs[1])
    py = sys.executable
    p = subprocess.run([py, os.path.join(HERE, 'abcmp.py'), runs[0], runs[1], '--verdict'], capture_output=True, text=True,
                       errors='replace')
    pre = subprocess.run([py, os.path.join(HERE, 'abcmp.py'), runs[0], runs[1], '--preset'], capture_output=True, text=True,
                         errors='replace')
    line = (p.stdout.strip().splitlines() or [p.stderr.strip()])[-1:] or ['']
    with open(log, 'a', encoding='utf-8') as f:
        f.write('abcmp --verdict (exit %d): %s\nabcmp --preset: %s\n' % (p.returncode, p.stdout.strip(), pre.stdout.strip()))
    st, why = judge(t, runs[1], ab=(p.returncode, line[0], pre.stdout.strip().splitlines()[-1] if pre.stdout.strip() else
                                    pre.stderr.strip(), runs[0]))
    return dict(status=st, reason=why, log=log, run=runs[1])


def run_wii(t, out, dol, stamp):
    name = 'tt%s_%s' % (stamp, t['id'].replace('@', '_'))
    log = os.path.join(out, t['id'] + '.log')
    run = os.path.join(REPO, '.runs', name)
    rc = sh([sys.executable, 'scripts/wii_run.py', name, 'scripts/chains/' + t['chain'], '--dol', dol, '--wii', t['platform']]
            + t.get('args', []), log, t.get('timeout_s', 3600))
    if rc is None:
        return dict(status='NO-RESULTS', reason='timed out after %d s (the queue job may still run)' % t['timeout_s'], log=log,
                    run=run)
    st, why = judge(t, run)
    return dict(status=st, reason=why, log=log, run=run)


def plan_line(t):
    what = t.get('cmd') or ('chain %s %s' % (t['chain'], ' '.join(t.get('args', []))))
    if t.get('ab'):
        what += '  A/B: %s | %s' % tuple(t['ab'])
    return '%-26s %-8s %-12s %s\n%28s%s' % (t['id'], t['platform'], t.get('build', '-'), what.strip(), '', t.get('note', ''))


def main(argv=None):
    ap = argparse.ArgumentParser(add_help=False)
    ap.add_argument('tier', choices=('smoke', 'area', 'changed', 'release'))
    ap.add_argument('name', nargs='?')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--no-wii', action='store_true')
    ap.add_argument('--only')
    ap.add_argument('--dol')
    ap.add_argument('--manifest', default=MANIFEST)
    a = ap.parse_args(argv)
    try:
        areas, tests = load(a.manifest)
    except (ValueError, OSError, ImportError) as e:
        print('test: %s' % e)
        return 2
    extra = []   # results that are not runs: an area with no tests
    if a.tier == 'area':
        if a.name not in areas:
            print('test area NAME: one of %s' % ', '.join(sorted(areas)))
            return 2
        picked = select(tests, 'area', a.name)
    elif a.tier == 'changed':
        base = a.name or 'develop'
        mb = subprocess.run(['git', 'merge-base', base, 'HEAD'], cwd=REPO, capture_output=True, text=True).stdout.strip()
        if not mb:
            print('test changed: no merge base with %s' % base)
            return 2
        files = subprocess.run(['git', 'diff', '--name-only', mb], cwd=REPO, capture_output=True, text=True).stdout.split()
        files += subprocess.run(['git', 'ls-files', '--others', '--exclude-standard'], cwd=REPO, capture_output=True,
                                text=True).stdout.split()
        hit = areas_for(sorted(set(files)), areas)
        print('changed since %s (%s): %d files -> areas %s' % (base, mb[:10], len(set(files)), ', '.join(sorted(hit)) or 'none'))
        for ar, fs in sorted(hit.items()):
            print('  %-9s %s%s' % (ar, ', '.join(fs[:4]), ' +%d' % (len(fs) - 4) if len(fs) > 4 else ''))
        picked = select(tests, 'changed', areas=hit)
        extra = [dict(id='area_' + ar, platform='-', status='SKIP', reason='area %s has no tests in the manifest yet' % ar)
                 for ar in sorted(hit) if not select(tests, 'area', ar)]
    else:
        picked = select(tests, a.tier)
    if a.only:
        ids = set(a.only.split(','))
        picked = [t for t in picked if t['id'] in ids or t['base_id'] in ids]
    label = a.tier + (' ' + a.name if a.name else '')
    if a.list:
        print('test %s: %d tests' % (label, len(picked)))
        for t in picked:
            print(plan_line(t))
        for e in extra:
            print('%-26s SKIP     %s' % (e['id'], e['reason']))
        return 0
    if not picked and not extra:
        print('test %s: no tests' % label)
        return 2

    stamp = time.strftime('%m%d_%H%M%S')
    out = os.path.join(REPO, '.runs', 'test_%s_%s' % (a.tier + ('_' + a.name if a.tier == 'area' else ''), stamp))
    os.makedirs(out, exist_ok=True)
    t0 = time.time()
    results = {}

    def done(t, r, secs):
        r.update(id=t['id'], platform=t['platform'], secs=round(secs, 1))
        r['allowed'] = r['status'] == 'SKIP' and bool(r.get('allowed'))
        results[t['id']] = r
        print('%-10s %-26s %6.0f s  %s' % (r['status'], t['id'], secs, r.get('reason', '')), flush=True)

    wii = {'devwii', 'lrwii'}
    for t in picked:   # host first
        if t['platform'] == 'host':
            s = time.time()
            done(t, run_host(t, out, a.tier), time.time() - s)
    for t in picked:
        if t['platform'] in wii and a.no_wii:
            done(t, dict(status='SKIP', reason='no Wii run (--no-wii)'), 0)
    need = [t for t in picked if t['platform'] != 'host' and t['id'] not in results]
    dols = {}
    for args in sorted({t['build'] for t in need}):
        if a.dol:
            dols[args] = (os.path.abspath(a.dol).replace(os.sep, '/'), None)
            continue
        s = time.time()
        dols[args] = build(args, out)
        print('build %-14s %6.0f s  %s' % (args, time.time() - s, dols[args][0] or dols[args][1]), flush=True)
    for t in need:
        dol, why = dols[t['build']]
        if not dol:
            done(t, dict(status='FAIL', reason=why), 0)
    for t in need:
        if t['platform'] == 'dolphin' and t['id'] not in results:
            s = time.time()
            done(t, run_dolphin(t, out, dols[t['build']][0], stamp), time.time() - s)
    wt = [t for t in need if t['platform'] in wii and t['id'] not in results]
    if wt:
        with concurrent.futures.ThreadPoolExecutor(2) as ex:   # one job per Wii; the queue serialises each Wii
            futs = {ex.submit(run_wii, t, out, dols[t['build']][0], stamp): (t, time.time()) for t in wt}
            for f in concurrent.futures.as_completed(futs):
                t, s = futs[f]
                done(t, f.result(), time.time() - s)

    rows = [results[t['id']] for t in picked] + extra
    res = tier_result(rows, a.tier)
    counts = {}
    for r in rows:
        counts[r['status']] = counts.get(r['status'], 0) + 1
    secs = time.time() - t0
    head = 'TEST %s: %s | %s | %.0f s' % (label, res, ', '.join('%d %s' % (n, s) for s, n in sorted(counts.items())), secs)
    lines = [head] + ['%-10s %-26s %-8s %6.0f s  %s%s' % (r['status'], r['id'], r['platform'], r.get('secs', 0),
                                                        r.get('reason', ''), ('  [%s]' % r['run']) if r.get('run') else '')
                      for r in rows]
    with open(os.path.join(out, 'summary.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    with open(os.path.join(out, 'summary.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(dict(tier=a.tier, name=a.name, result=res, secs=round(secs, 1), started=stamp, no_wii=a.no_wii,
                       dol=a.dol, tests=rows), f, indent=1)
    print('\n'.join(lines))
    print('(%s)' % os.path.join(out, 'summary.txt'))
    return EXIT[res]


if __name__ == '__main__':
    sys.exit(main())
