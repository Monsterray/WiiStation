#!/usr/bin/env python3
"""probe_cost.py -- what each debug probe preset costs on a Wii, against release, and that release carries no probe.

  probe_cost.py symbols [ELF|DOL ...]        release has no probe: no probe symbol (nm) in the ELF and no probe string in
                                             the DOL. Default build/WiiSXRX_Release.elf (+ .dol); exit 1 a probe found, else
                                             0 (no ELF or no nm: a "SKIP ..." line). --debug ELF also
                                             checks that the same rules do find the probes in a debug build (not vacuous).
  probe_cost.py run NAME [--wii devwii] [--presets speed,light,...] [--rounds 2] [--dols DIR] [--timeout S]
                                             build pc_release and pc_<preset> (scripts/wsx.sh, WS_RELEASE_NAME / WS_DEBUG_NAME:
                                             the standard DOLs stay as they are), queue scripts/chains/play_cost.txt on the Wii
                                             for each, round by round (round 2 in reverse order), then `report`.
  probe_cost.py report NAME [--wii devwii]   the table of the runs .runs/NAME_<preset>_<round>, judged; writes
                                             .runs/NAME/{probe_cost.json,table.txt,verdict.json,run.info}; exit 0/1/2
  probe_cost.py ref NAME [--wii devwii]      store NAME's numbers as the Wii's reference
                                             ($GAME_LIBRARY/refs/probe_cost/<wii>.json, with provenance)

The method is play_cost.txt's (Docs/guide/DEBUG_PLAY.md): three games run 14400 vblanks each with the frame limit off
(FrameRate=3), so the Wii seconds between their "chain end ... at=" stamps (1 s steps, written by release too) are what
the build costs; then the same three at normal speed, where a debug build's perf block gives the load (the share of the
time not waited). A release build has no load line: its flat-out seconds are the base.

Judged (FAIL): a probe symbol or string in the release build; vsig on in the speed preset (the benchmark preset must not
carry the RAM hash); a run with fewer chain end lines than the chain has games (NO-RESULTS). Reported, never judged: each
preset's overhead against the stored reference (over FACTOR x the reference's overhead + SLACK points is printed as
"over the reference"), until the spread is known. The numbers also go to benchdb.py (table probe_cost).
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import statistics
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import chain_table  # noqa: E402

CHAIN = 'play_cost.txt'
PRESETS = ('speed', 'light', 'all', 'deep', 'pmc', 'gate')   # what the tools build; 'all' is build.sh's default (trace + GPU rings)
FACTOR, SLACK = 1.5, 2.0   # report: overhead over FACTOR x the reference's + SLACK points
VBL_HZ = 59.94

# ---- release: no probe ----
# Symbols only a PERF_PROF build defines (perf_prof.c, hprof.c, pmc, the vsig hash, the GX sample rings). The counters
# are fields of one struct (g_perf), so its symbol stands for all of them; a probe added as a field is caught by g_perf,
# one added as its own function by the name rules, and one that only formats a line by PROBE_STRINGS below.
PROBE_SYMBOLS = re.compile(r'^(g_perf\w*|perf_(?!datetime$)\w+|hprof_\w+|pmc_\w+|gputil_\w+|vsig_\w+|cov_\w+|ptrace_\w+|ogx_prof_\w+'
                           r'|__sanitizer_cov_\w+|play_(?:vtl_put|drain|boot|session_\w+))$')
# Strings only a PERF_PROF build has, each in every preset's DOL (the per-group ones, e.g. gpuprim: or vsig_%02d.bin,
# are not in speed): perf.log's version line, its per-game block, the close and share-mount lines, the hprof input line.
# Release keeps "perf.log" itself (the chain end lines) and the input parser.
PROBE_STRINGS = (b'# version %s probes', b'--- perf', b'gameclose:', b'smbmnt', b'hprof %u %u')


def devkit(tool):
    import tools
    return os.path.join(tools.get('DEVKITPRO'), 'devkitPPC', 'bin', tool)


def nm_symbols(elf):
    """Every defined symbol name of ELF (powerpc-eabi-nm), or None when nm cannot run."""
    try:
        out = subprocess.run([devkit('powerpc-eabi-nm'), '--defined-only', elf], capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.SubprocessError, SystemExit):
        return None
    if out.returncode != 0:
        return None
    return [ln.split()[-1] for ln in out.stdout.splitlines() if len(ln.split()) >= 3]


def probe_hits(elf, dol=None):
    """(symbols, strings) of the probe rules found in ELF and DOL (the DOL is ELF with .dol when not given)."""
    syms = nm_symbols(elf)
    if syms is None:
        return None, None
    dol = dol or os.path.splitext(elf)[0] + '.dol'
    data = open(dol if os.path.isfile(dol) else elf, 'rb').read()
    return sorted({s for s in syms if PROBE_SYMBOLS.match(s)}), [s.decode() for s in PROBE_STRINGS if s in data]


def cmd_symbols(a):
    elfs = a.elf or [os.path.join(REPO, 'build', 'WiiSXRX_Release.elf')]
    rc = 0
    for elf in elfs:
        if elf.endswith('.dol'):
            elf = elf[:-4] + '.elf'
        if not os.path.isfile(elf):
            print('SKIP no release ELF %s (build one: scripts/wsx.sh build release)' % os.path.relpath(elf, REPO))
            continue   # a SKIP line, not a failure: the release tier allows no skip (tests/manifest.toml)
        syms, strs = probe_hits(elf)
        if syms is None:
            print('SKIP no powerpc-eabi-nm (DEVKITPRO in ~/wii-tools.env)')
            return rc
        when = datetime.datetime.fromtimestamp(os.path.getmtime(elf)).strftime('%Y-%m-%d %H:%M')
        if syms or strs:
            print('FAIL %s (built %s) carries probes: symbols %s; strings %s' % (elf, when, ' '.join(syms[:12]) or '-',
                                                                               ' | '.join(strs) or '-'))
            rc = 1
        else:
            print('ok   %s (built %s): no probe symbol, no probe string' % (elf, when))
    for elf in a.debug or []:   # the rules must find the probes in a debug build, or the check proves nothing
        syms, strs = probe_hits(elf) if os.path.isfile(elf) else (None, None)
        if syms is None:
            print('SKIP no debug ELF %s' % elf)
            continue
        if not syms or len(strs) != len(PROBE_STRINGS):
            print('FAIL the rules miss the probes of debug build %s: %d symbols, strings %s' % (elf, len(syms), strs))
            rc = 1
        else:
            print('ok   debug %s: the rules find %d probe symbols and all %d strings' % (elf, len(syms), len(strs)))
    return rc


# ---- reading runs ----

def read_run(run):
    """{gates, games: [{n, rom, vblanks, flat, at, load, speed}], ends, expected} of one play_cost run folder."""
    log = os.path.join(run, 'perf.log')
    try:
        text = open(log, encoding='utf-8', errors='replace').read()
    except OSError:
        return None
    m = re.search(r'^# version (\S+) probes (.*)$', text, re.M)
    gates = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', m.group(2))} if m else {}
    vsigs = [os.path.join(run, f) for f in os.listdir(run) if re.fullmatch(r'vsig_\d+\.bin', f)]
    if not m and vsigs and '--- perf' in text:
        # a lab run before 2026-12-13 lost the version line (perf_log_restart, perf_prof.c); wii_lab.py brings each
        # vsig_NN.bin back, empty when the build has no vsig, so the files still say that one gate
        gates = {'vsig': int(any(os.path.getsize(f) for f in vsigs))}
    blocks = {n: b for n, _, _, b in chain_table.games(log)}
    games, prev = [], None
    for em in chain_table.ends(text):
        at = datetime.datetime.strptime(em['at'], '%Y-%m-%dT%H:%M:%S') if em['at'] else None
        sets = chain_table.end_sets(em)
        n, vbl = int(em['n']), int(em['vblanks'])
        flat = sets.get('FrameRate') == '3'
        row = chain_table.row(blocks.get(n, {}), vbl) or {}
        games.append(dict(n=n, rom=re.sub(r'\s*[\[(].*$', '', os.path.splitext(em['rom'])[0]), vblanks=vbl, flat=flat,
                          secs=(at - prev).total_seconds() if at and prev else None, load=row.get('load'),
                          wall=row.get('wall_s')))
        prev = at
        total = int(em['total'])
    return dict(gates=gates, version=m.group(1) if m else None, games=games,
                expected=total if games else 0)


def summarize(run):
    """{flat_s: total flat-out seconds (game 1 is the anchor), flat: {rom: s}, load: {rom: %}, ok, why} of one run."""
    r = read_run(run)
    if r is None:
        return dict(ok=False, why='no perf.log in %s' % run)
    if not r['games'] or len(r['games']) < r['expected']:
        return dict(ok=False, why='%d of %d chain end lines in %s' % (len(r['games']), r['expected'], run), **r)
    flat = {g['rom']: g['secs'] for g in r['games'][1:] if g['flat']}
    load = {g['rom']: g['load'] for g in r['games'] if not g['flat'] and g['load'] is not None}
    if None in flat.values():
        return dict(ok=False, why='an end line without at= in %s' % run, **r)
    return dict(ok=True, flat_s=sum(flat.values()), flat=flat, load=load,
                load_avg=statistics.mean(load.values()) if load else None, **r)


def runs_of(name):
    """{preset: [run folder, ...]} of .runs/NAME_<preset>_<round> (release included)."""
    out = {}
    base = os.path.join(REPO, '.runs')
    for d in sorted(os.listdir(base)) if os.path.isdir(base) else []:
        m = re.fullmatch(re.escape(name) + r'_(release|%s)_(\d+)' % '|'.join(PRESETS), d)
        if m and os.path.isdir(os.path.join(base, d)):
            out.setdefault(m.group(1), []).append(os.path.join(base, d))
    return out


def table(name):
    """(rows, problems): one row per preset with the mean of its runs; problems are judged failures/no-results."""
    runs = runs_of(name)
    rows, fails, missing = [], [], []
    for p in ('release',) + PRESETS:
        ss = [summarize(r) for r in runs.get(p, [])]
        good = [s for s in ss if s.get('ok')]
        for s in ss:
            if not s.get('ok'):
                missing.append('%s: %s' % (p, s['why']))
        if not good:
            if p in runs:
                missing.append('%s: no complete run' % p)
            continue
        flats = [s['flat_s'] for s in good]
        loads = [s['load_avg'] for s in good if s['load_avg'] is not None]
        gates = good[0]['gates']
        if p == 'speed' and any(s['gates'].get('vsig') for s in good):
            fails.append('speed carries the vsig RAM hash (perf.log: vsig=1)')
        if p != 'release' and any('vsig' not in s['gates'] for s in good):
            missing.append('%s: no version line and no vsig files: the gates are not known' % p)
        if p == 'release' and any(s['version'] for s in good):
            fails.append('release wrote a probe version line (# version ... probes): %s' % next(s['gates'] for s in good if s['version']))
        roms = list(good[0]['flat'])
        rows.append(dict(preset=p, runs=[os.path.basename(s_r) for s_r in runs[p]], n=len(good), flat_s=statistics.mean(flats),
                         flat_spread=max(flats) - min(flats), load=statistics.mean(loads) if loads else None,
                         load_spread=(max(loads) - min(loads)) if loads else None,
                         flat_game={g: statistics.mean(s['flat'][g] for s in good) for g in roms},
                         load_game={g: statistics.mean(s['load'][g] for s in good if g in s['load'])
                                    for g in good[0]['load']},
                         gates={k: v for k, v in gates.items() if v} if gates else None))
    rel = next((r for r in rows if r['preset'] == 'release'), None)
    spd = next((r for r in rows if r['preset'] == 'speed'), None)
    for r in rows:
        r['overhead'] = 100.0 * (r['flat_s'] / rel['flat_s'] - 1) if rel else None
        r['load_vs_speed'] = (r['load'] - spd['load']) if spd and r['load'] is not None and spd['load'] is not None else None
        r['realtime_pct'] = 100.0 * r['flat_s'] / sum(14400 / VBL_HZ for _ in r['flat_game'])   # the build's work per real second
    return rows, fails, missing


def fmt(v, f='%.1f'):
    return '-' if v is None else f % v


def render(rows):
    out = ['%-8s %2s %9s %6s %9s %8s %6s %7s  %s' % ('preset', 'n', 'flat s', '+-', 'vs rel', 'load %', '+-', 'vs spd',
                                                    'gates on')]
    for r in rows:
        out.append('%-8s %2d %9.1f %6.1f %8s%% %8s %6s %7s  %s' % (
            r['preset'], r['n'], r['flat_s'], r['flat_spread'], fmt(r['overhead'], '%+.1f'), fmt(r['load']),
            fmt(r['load_spread']), fmt(r['load_vs_speed'], '%+.1f'),
            ' '.join(sorted(r['gates'])) if r['gates'] else ('(no probes)' if r['preset'] == 'release' else '')))
    games = list(rows[0]['flat_game']) if rows else []
    out.append('')
    out.append('per game, flat-out seconds (14400 vblanks) | load at normal speed:')
    for r in rows:
        out.append('%-8s %s | %s' % (r['preset'], '  '.join('%s %.0f' % (g[:12], r['flat_game'][g]) for g in games),
                                      '  '.join('%s %.1f' % (g[:12], v) for g, v in r['load_game'].items()) or '-'))
    return '\n'.join(out)


# ---- references ----

def library():
    import tools
    return tools.get('GAME_LIBRARY', False) or ''


def ref_path(wii, lib=None):
    return os.path.join(library() if lib is None else lib, 'refs', 'probe_cost', '%s.json' % wii)


def load_ref(wii):
    try:
        with open(ref_path(wii), encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def against_ref(rows, ref):
    """Report lines: each preset's overhead against the reference's (never judged)."""
    if not ref:
        return ['no reference (probe_cost.py ref NAME --wii WII)']
    out = []
    for r in rows:
        want = ref['presets'].get(r['preset'], {}).get('overhead')
        if r['overhead'] is None or want is None or r['preset'] == 'release':
            continue
        lim = FACTOR * max(want, 0) + SLACK
        out.append('%s %+.1f%% (ref %+.1f%%, limit %.1f%%)%s' % (r['preset'], r['overhead'], want, lim,
                                                                 ' OVER THE REFERENCE (reported)' if r['overhead'] > lim else ''))
    return out


def cmd_ref(a):
    rows, fails, missing = table(a.name)
    if fails or missing or not rows:
        print('no reference from %s: %s' % (a.name, '; '.join(fails + missing) or 'no runs'))
        return 2
    head = subprocess.run(['git', 'rev-parse', 'HEAD'], cwd=REPO, capture_output=True, text=True).stdout.strip()

    def md5(p):
        try:
            return hashlib.md5(open(os.path.join(p, 'boot.dol'), 'rb').read()).hexdigest()
        except OSError:
            return None
    ref = dict(kind='probe_cost', wii=a.wii, chain=CHAIN, unit='Wii seconds for 3 x 14400 vblanks flat out; load %',
               rule='report only: overhead over %.1f x the reference + %.0f points is printed, never judged' % (FACTOR, SLACK),
               presets={r['preset']: {k: r[k] for k in ('n', 'flat_s', 'flat_spread', 'overhead', 'load', 'load_spread',
                                                        'load_vs_speed', 'flat_game', 'load_game', 'gates')} for r in rows},
               provenance=dict(commit=head, date=time.strftime('%Y-%m-%d %H:%M'), wii=a.wii, name=a.name,
                               runs={r['preset']: r['runs'] for r in rows},
                               dol_md5={r['preset']: sorted({m for m in (md5(os.path.join(REPO, '.runs', x)) for x in r['runs'])
                                                             if m}) for r in rows}))
    path = ref_path(a.wii)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(ref, f, indent=1)
    print('wrote %s' % path)
    return 0


# ---- report ----

def to_benchdb(name, wii, rows):
    try:
        import benchdb
        db = benchdb.connect()
        benchdb.record_probe_cost(db, name, wii, rows)
    except Exception as e:   # the measurement stands without the database
        print('benchdb: not recorded (%s)' % e)


def cmd_report(a):
    rows, fails, missing = table(a.name)
    out = os.path.join(REPO, '.runs', a.name)
    os.makedirs(out, exist_ok=True)
    rel = os.path.join(REPO, 'build', 'WiiSXRX_pc_release.elf')
    sym_lines = []
    if os.path.isfile(rel):
        syms, strs = probe_hits(rel)
        if syms is None:
            missing.append('no powerpc-eabi-nm for the release symbol check')
        elif syms or strs:
            fails.append('release carries probes: symbols %s; strings %s' % (' '.join(syms[:8]) or '-', ' | '.join(strs) or '-'))
        else:
            sym_lines.append('release %s: no probe symbol, no probe string' % os.path.relpath(rel, REPO))
    else:
        missing.append('no %s for the release symbol check' % os.path.relpath(rel, REPO))
    if not any(r['preset'] == 'release' for r in rows):
        missing.append('no release run')
    text = render(rows) if rows else '(no complete run)'
    cost = against_ref(rows, load_ref(a.wii))
    status = 'CHECK' if fails else 'NO-RESULTS' if missing else 'OK'
    with open(os.path.join(out, 'table.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text + '\n')
    with open(os.path.join(out, 'probe_cost.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(dict(name=a.name, wii=a.wii, rows=rows, fails=fails, missing=missing), f, indent=1)
    with open(os.path.join(out, 'verdict.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(dict(status=status, reasons=fails + missing, compare=['cost: ' + c for c in cost] + sym_lines), f, indent=1)
    with open(os.path.join(out, 'run.info'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('probe_cost %s wii=%s chain=%s\n' % (a.name, a.wii, CHAIN))
    if rows and not missing:
        to_benchdb(a.name, a.wii, rows)
    print(text)
    print('\n'.join(['cost: ' + c for c in cost] + sym_lines))
    print('VERDICT %s: %s%s' % (a.name, status, (' | ' + '; '.join(fails + missing)) if fails or missing else ''))
    return {'OK': 0, 'CHECK': 1}.get(status, 2)


# ---- run ----

def build(kind, preset, log):
    env = dict(os.environ, WSX_NO_HOSTTEST='1')
    if kind == 'release':
        env['WS_RELEASE_NAME'] = 'pc_release'
        args, dol = ['release'], 'build/WiiSXRX_pc_release.dol'
    else:
        env['WS_DEBUG_NAME'] = 'pc_' + preset
        args, dol = ['debug', preset], 'build/WiiSXRX_pc_%s.dol' % preset
    import tools
    with open(log, 'a', encoding='utf-8') as f:
        rc = subprocess.run([tools.git_bash(), 'scripts/wsx.sh', 'build'] + args, cwd=REPO, env=env, stdout=f,
                            stderr=subprocess.STDOUT).returncode
    return os.path.join(REPO, dol) if rc == 0 else None


def cmd_run(a):
    presets = [p for p in a.presets.split(',') if p]
    bad = [p for p in presets if p not in PRESETS]
    if bad:
        print('unknown preset %s (one of %s)' % (','.join(bad), ','.join(PRESETS)))
        return 2
    out = os.path.join(REPO, '.runs', a.name)
    os.makedirs(out, exist_ok=True)
    dols = {}
    for p in ['release'] + presets:
        if a.dols:
            dols[p] = os.path.join(a.dols, 'WiiSXRX_pc_%s.dol' % p)
        else:
            dols[p] = build('release' if p == 'release' else 'debug', p, os.path.join(out, 'build.log'))
        if not dols[p] or not os.path.isfile(dols[p]):
            print('build %s failed (%s)' % (p, os.path.join(out, 'build.log')))
            return 2
    order = ['release'] + presets
    names = [('%s_%s_%d' % (a.name, p, k), p) for k in range(1, a.rounds + 1)
             for p in (order if k % 2 else order[::-1])]   # round 2 backwards: a drift over the session falls on both ends
    # Every run goes into the queue now, in this order (one waiting wii_run.py each, a few seconds apart): queued one
    # after another, each would go behind whatever other agents queued meanwhile, and 14 runs would take most of a day.
    procs = []
    for name, p in names:
        if os.path.isdir(os.path.join(REPO, '.runs', name)) and not a.again:   # wii_run.py makes the folder when it queues
            print('%s: queued or run already (--again runs it anew)' % name)
            continue
        print('%s: queued on %s' % (name, a.wii), flush=True)
        log = open(os.path.join(out, name + '.log'), 'w', encoding='utf-8')
        procs.append((name, log, subprocess.Popen(
            [sys.executable, 'scripts/wii_run.py', name, 'scripts/chains/' + CHAIN, '--dol', dols[p], '--wii', a.wii,
             '--timeout', str(a.timeout), '--queue-wait', str(a.timeout * len(names))], cwd=REPO, stdout=log,
            stderr=subprocess.STDOUT)))
        time.sleep(3)   # the queue orders jobs by the time they were added
    for name, log, pr in procs:
        print('%s: exit %d' % (name, pr.wait()), flush=True)
        log.close()
    return cmd_report(a)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    s = sub.add_parser('symbols')
    s.add_argument('elf', nargs='*')
    s.add_argument('--debug', action='append', help='a debug ELF the rules must find probes in')
    for c in ('run', 'report', 'ref'):
        s = sub.add_parser(c)
        s.add_argument('name')
        s.add_argument('--wii', default='devwii', choices=('devwii', 'lrwii'))
        if c == 'run':
            s.add_argument('--presets', default=','.join(PRESETS))
            s.add_argument('--rounds', type=int, default=2)
            s.add_argument('--dols', help='a folder with WiiSXRX_pc_<preset>.dol (no build)')
            s.add_argument('--timeout', type=int, default=3600)
            s.add_argument('--again', action='store_true', help='run again what has a verdict already')
    a = ap.parse_args(argv)
    return {'symbols': cmd_symbols, 'run': cmd_run, 'report': cmd_report, 'ref': cmd_ref}[a.cmd](a)


if __name__ == '__main__':
    sys.exit(main())
