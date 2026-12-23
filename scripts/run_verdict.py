#!/usr/bin/env python3
"""run_verdict.py RUN_DIR [--base RUN_DIR] [--menu-rc N] [--no-write]

The last thing wsx.sh run / chain / menu print: one VERDICT line and at most 6 lines under it,
so a reader (a person, or a model with a small context) knows from the end of the output whether
the run worked, how fast each game went, and where to look next -- without opening perf.log or
the frame dumps. Also written to RUN_DIR/verdict.txt and RUN_DIR/verdict.json; verdict.json is
written last and is what `wsx.sh wait NAME` waits for.

  status OK        nothing looks wrong (run_triage.triggers() found nothing, and every picture check the
                   chain asked for with a `# verdict: xfb_flat [--max-flat F] [--per-game K]` line passed)
                   and the run was judged by something: an `#expect` line, a `# verdict:` line, --needs,
                   the share/card audio rule, or a frame/audio comparison with --base
  status RAN       a chain that finished with nothing wrong, but that states nothing to judge (no `#expect`,
                   no `# verdict:` line): it ran, it did not pass anything. Exit 0; `wsx.sh test` never counts
                   it as PASS (Docs/testing/TEST_TIERS.md)
  status CHECK     the run finished but something looks wrong: the reasons follow, file:line
  status NO-RESULTS  no perf.log (a play build: no debuglogs/play_<boot>.log), or no game reached its perf block, or a
                   probe the test needs is off in this build (perf.log line 2), or under --base one run has a
                   frame or audio dump and the other has none
  status DIFFERS   (with --base) frames or audio are not the same as the base run's
  status WII-LOST  (wii_run.py only, through write_verdict) the queue job never finished or the Wii did not come back

--base RUN_DIR: also compare with an earlier run of the same test -- the speed change per game
(matched by name, printed, never judged), frames (frame_compare.py) and audio (wav_compare.py --exact).
A dump on one side only is NO-RESULTS; neither side with one is said in one line ("not compared").
A chain with a game from the share and the same game from the card also gets audio_silence.py's verdict, unless it
says `# verdict: audio off` (a pair that is not an audio test: smb_bytes.txt).
--needs PROBE[,PROBE]: probe gates the test needs (the names of perf.log line 2, "# version V probes trace=0
vsig=1 ..."); one that is 0 or absent is NO-RESULTS. A chain asks the same with a `# verdict: needs PROBE...` line.
`vsig` is met by any vsig record, also preset light's every 60th vblank (vsig_every=60); `vsig_per_vblank` asks for a
record at every vblank (vsig=1 and vsig_every=1, or a log from before vsig_every, which always had one).
--menu-rc N: a menu comparison's result (menu_compare.py: 0 same, 1 differs, 2 the walk did not
move, other: failed).
--no-write: print the verdict only; no verdict.txt / verdict.json, and `running` stays (wii_run.py, for a lost Wii).

Exit code: 0 OK or RAN, 1 CHECK or DIFFERS, 2 NO-RESULTS (3 WII-LOST, wii_run.py). `wsx.sh run` and `wsx.sh chain`
exit with it. Standard library only.
"""
import argparse
import glob
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import chainfile  # noqa: E402
from chain_table import END, games, pads_differ, parse_block, results_log, row, speed  # noqa: E402
from audio_silence import judge, silences  # noqa: E402
from run_triage import read_rc, triggers  # noqa: E402


FAULT = re.compile(r'Unknown instruction|Invalid (read|write)|Unable to resolve|PANIC|Exception')   # dolphin_run.sh's own


def short_name(rom):
    base, _, sets = rom.partition(' {')
    name = re.sub(r'\s*[\[(].*$', '', os.path.splitext(os.path.basename(base))[0])
    return (name + (' ' + sets.rstrip('}') if sets else ''))[:40]


def run_expectations(d):
    """A single run's `#expect REGEX` / `#expect !REGEX` lines, comments of its input script (copied to autoinput.txt
    in the run folder): each must match a line of perf.log (debuglogs/play_<boot>.log for a play build), a `!` one none.
    Not a lab menu walk (menu.log): its expectations are about the walk's own report (menu_expectations)."""
    ai, log = os.path.join(d, 'autoinput.txt'), results_log(d)
    if not os.path.isfile(ai) or not os.path.isfile(log) or os.path.isfile(os.path.join(d, 'menu.log')):
        return []
    wants = re.findall(r'^#expect\s+(!?)(.*\S)', Path(ai).read_text(encoding='utf-8', errors='replace'), re.M)
    lines = Path(log).read_text(encoding='utf-8', errors='replace').splitlines()
    return ['perf.log %s /%s/' % ('has' if neg else 'lacks', rx)
            for neg, rx in wants if bool(any(re.search(rx, ln) for ln in lines)) == bool(neg)]


def chain_parts(d):
    """(wants, parts) of a chain run: wants [(game number, "!"-or-"", regex)] from the chain file's `#expect` lines, which
    sit above the game line they are about (the line the WiiStation parser skips as a comment); parts {game number:
    its lines of perf.log (debuglogs/play_<boot>.log for a play build), plus its skipped messages from tty.log}. None when
    the run has no chain.txt."""
    cf, log = os.path.join(d, 'chain.txt'), results_log(d)
    if not os.path.isfile(cf):
        return None
    wants = [(g.n, neg, rx) for g in chainfile.parse(cf) for neg, rx in g.expects]
    parts, cur = {}, []
    if os.path.isfile(log):
        for ln in Path(log).read_text(encoding='utf-8', errors='replace').splitlines():
            cur.append(ln)
            m = END.match(ln)
            if m:
                parts[int(m.group(1))], cur = cur, []
    # A message the chain skipped (MessageBox.cpp unattended_message: a disc that cannot be read, a cue's missing
    # track) goes to tty.log, tagged with its chain number, not to perf.log: it is a line of that game.
    # The set the game loaded ("Achievements: loaded N for ID", SysPrintf: tty.log only) is a line of that game as well.
    # tty.log has no chain tag on it, so the game is counted: each "Loaded CD Image:" starts the next game, a skipped
    # message names its own. A chain with a disc swap (a second "Loaded CD Image:" in one game) must not #expect an
    # "Achievements:" line.
    tty = os.path.join(d, 'tty.log')
    if parts and os.path.isfile(tty):
        game = 0
        for ln in Path(tty).read_text(encoding='utf-8', errors='replace').splitlines():
            m = re.match(r'message \(chain (\d+), not shown\):', ln)
            if m:
                game = int(m.group(1))
                if game in parts:
                    parts[game].append(ln)
            elif ln.startswith('Loaded CD Image:'):
                game += 1
            elif ln.startswith('Achievements: loaded') and game in parts:
                parts[game].append(ln)
    return wants, parts


def expectations(d):
    """Reasons from the chain file's `#expect REGEX` / `#expect !REGEX` lines (Docs/testing/CHAINS.md): each regex must match a
    line of that game's part of perf.log (or of its skipped messages, tty.log), a `!` one must match none. A game
    with none is checked for nothing."""
    cp = chain_parts(d)
    if cp is None:
        return run_expectations(d)
    wants, parts = cp
    out = []
    for n, neg, rx in wants:
        if n not in parts:
            out.append('chain game %d did not finish: cannot check /%s/' % (n, rx))
        elif bool(any(re.search(rx, ln) for ln in parts[n])) == bool(neg):
            out.append('chain game %d: perf.log or its messages in tty.log %s /%s/' % (n, 'has' if neg else 'lacks', rx))
    return out


def expected_load_failures(d):
    """Games of a chain that never started (end vblanks=0: the load failed) and carry `#expect` lines that all hold:
    the chain asked for that failure (scripts/chains/missing_track.txt), so its missing perf block is no fault."""
    cp = chain_parts(d)
    if cp is None:
        return set()
    wants, parts = cp
    unmet = {int(m.group(1)) for m in (re.match(r'chain game (\d+)', r) for r in expectations(d)) if m}
    out = set()
    for n in {w[0] for w in wants} - unmet:
        ends = [END.match(ln) for ln in parts.get(n, [])]
        if any(m and int(m.group(3)) == 0 for m in ends):
            out.add(n)
    return out


def chain_games(d):
    """How many games the run's chain.txt names; 0 for a menu walk's."""
    try:
        return len(chainfile.parse(os.path.join(d, 'chain.txt')))
    except OSError:
        return 0


def menu_expectations(d, menu):
    """A menu walk's `#expect REGEX` / `#expect !REGEX` lines (comments of its input script, copied to
    autoinput.txt in the run folder by wii_run.py), checked against the walk's report line."""
    try:
        text = Path(d, 'autoinput.txt').read_text(encoding='utf-8', errors='replace')
    except OSError:
        return []
    out = []
    for neg, rx in re.findall(r'^#expect\s+(!?)(.*\S)', text, re.M):
        if bool(re.search(rx, menu)) == bool(neg):
            out.append('menu walk report %s /%s/: %s' % ('has' if neg else 'lacks', rx, menu[:100]))
    return out


def game_rows(d):
    """[(name, vblanks, speed or None)] for a chain; [] for a single run without chain lines."""
    log = results_log(d)
    if not os.path.isfile(log):
        return None
    out = []
    for n, rom, vbl, b in games(log):
        r = row(b, vbl)
        out.append((short_name(rom), vbl, r['speed'] if r else None))
    if not out:   # a single run: its last "wall: wall_us=N vblanks=V" line (a running total)
        text = open(log, encoding='utf-8', errors='replace').read()
        lines = re.findall(r'^wall: .*$', text, re.M)
        wall = parse_block(lines[-1:]).get('wall', {})
        if wall.get('wall_us'):
            out.append(('run', wall['vblanks'], speed(wall)))
    return out


def menu_faults(d):
    """A menu comparison's faults: `wsx.sh menu` boots its DOLs as runs of their own, RUN_a and RUN_b beside RUN, and
    dolphin_run.sh ends each run.log with their count and the first ones. [] for none."""
    out = []
    for side in ('_a', '_b'):
        try:
            lines = Path(d + side, 'run.log').read_text(encoding='utf-8', errors='replace').splitlines()
        except OSError:
            continue
        for i, ln in enumerate(lines):
            if re.match(r'faults in dolphin\.log: [1-9]', ln):
                first = next((x.strip() for x in lines[i + 1:] if FAULT.search(x)), '')
                out.append('%s/run.log:%d: %s%s' % (os.path.basename(d) + side, i + 1, ln, first and ': ' + first))
    return out


def not_in_folder(d):
    """{file name} of the games autoboot did not find: tty.log's "autoboot: NAME is not in the folder"."""
    try:
        text = Path(d, 'tty.log').read_text(encoding='utf-8', errors='replace')
    except OSError:
        return set()
    return set(re.findall(r'^autoboot: (.+) is not in the folder\s*$', text, re.M))


def menu_report(d):
    """The one line WiiStation's lab menu walk writes (menu.log), or None."""
    try:
        return open(os.path.join(d, 'menu.log'), encoding='utf-8', errors='replace').read().strip() or None
    except OSError:
        return None


def is_fast(d):
    """A --fast run (Dolphin unthrottled): its wall-clock speed is not the game's speed."""
    try:
        return 'FAST=1' in open(os.path.join(d, 'run.info'), encoding='utf-8', errors='replace').read()
    except OSError:
        return False


def frames_count(d):
    return len(glob.glob(os.path.join(d, 'frames', 'framedump_*.png')))


def wav_of(d):
    w = glob.glob(os.path.join(d, '*dspdump1.wav'))
    return w[0] if w else None


def tool(args):
    """Run one of the compare scripts; (exit code, its most telling line)."""
    p = subprocess.run([sys.executable] + args, capture_output=True, text=True, errors='replace')
    lines = [l.strip() for l in (p.stdout + p.stderr).splitlines() if l.strip()]
    pick = next((l for l in lines if re.search(r'differ|identical|same|first', l, re.I)), lines[-1] if lines else '')
    return p.returncode, pick[:110]


def chain_checks(d):
    """The `# verdict: xfb_flat [xfb_flat.py options]` lines of the chain the run came from (chain.txt):
    a chain that takes TV pictures to be judged says so. Other runs that take pictures (to look at,
    or of a screen that is meant to be dark) are not judged."""
    try:
        text = open(os.path.join(d, 'chain.txt'), encoding='utf-8', errors='replace').read()
    except OSError:
        return []
    return [m.split() for m in re.findall(r'^#\s*verdict:\s*xfb_flat\b(.*)$', text, re.M)]


def chain_audio_off(d):
    """A chain whose share and card games are not an audio test says `# verdict: audio off` (smb_bytes.txt: its share
    game runs a raw-read benchmark first, and only the bytes are judged): the share/card silence rule is not applied."""
    try:
        text = open(os.path.join(d, 'chain.txt'), encoding='utf-8', errors='replace').read()
    except OSError:
        return False
    return bool(re.search(r'^#\s*verdict:\s*audio\s+off\s*$', text, re.M))


def chain_needs(d):
    """The probe gates a chain asks for with `# verdict: needs PROBE [PROBE...]` lines (chain.txt)."""
    try:
        text = open(os.path.join(d, 'chain.txt'), encoding='utf-8', errors='replace').read()
    except OSError:
        return []
    return [p for m in re.findall(r'^#\s*verdict:\s*needs\b(.*)$', text, re.M) for p in re.split(r'[\s,]+', m) if p]


def probe_gates(d):
    """{probe: value} from the results log's "# version V probes trace=0 vsig=1 ..." line (line 2 of a Dolphin run's
    perf.log; looked for in the first 40 lines), or None when it has none (a build before 5.17.0, a play build, no log,
    and the Wii lab runs of 2026-12, whose perf.log starts with stack: lines and has no such line)."""
    try:
        with open(results_log(d), encoding='utf-8', errors='replace') as f:
            head = [f.readline() for _ in range(40)]
    except OSError:
        return None
    m = next((re.match(r'#\s*version\s+\S+\s+probes\s+(.*)$', ln) for ln in head if ln.startswith('# version')), None)
    return {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', m.group(1))} if m else None


VSIG_PER_VBLANK = 'vsig_per_vblank'   # a need, not a gate: vsig=1 and a record at every vblank (vsig_every=1 or absent)


def probe_reasons(d, needs):
    """A NO-RESULTS reason for each needed probe gate the build does not have (perf.log line 2)."""
    if not needs:
        return []
    gates = probe_gates(d)
    if gates is None:
        return ['no probe line (perf.log line 2): cannot show the build has %s' % ', '.join(needs)]
    out = []
    for p in needs:
        if p == VSIG_PER_VBLANK:
            every = gates.get('vsig_every', 1)   # a line without it: a build from before PERF_PROF_VSIG_EVERY, every vblank
            if not gates.get('vsig'):
                out.append('the build lacks probe vsig (perf.log line 2: vsig=%s)' % gates.get('vsig', 'absent'))
            elif every != 1:
                out.append('the build records vsig at one vblank in %d, not at each (perf.log line 2: vsig_every=%d, '
                           'preset light): build deep or gate' % (every, every))
        elif not gates.get(p):
            out.append('the build lacks probe %s (perf.log line 2: %s=%s)' % (p, p, gates.get(p, 'absent')))
    return out


def picture_reasons(d):
    """Run xfb_flat.py as the chain asked: a CHECK reason for each flat picture, or for no pictures."""
    out = []
    for opts in chain_checks(d):
        p = subprocess.run([sys.executable, os.path.join(HERE, 'xfb_flat.py'), d] + opts,
                           capture_output=True, text=True, errors='replace')
        lines = [l.strip() for l in p.stdout.splitlines() if l.strip()]
        if p.returncode == 0:
            continue
        bad = [l for l in lines if l.startswith('FAIL')] or lines[-1:]
        out += ['pictures: ' + l for l in bad]
    return out


def intro_checks(d):
    """The `# verdict: bios_intro [bios_intro.py options]` lines of the chain (make_bios_intro_chain.py writes one)."""
    try:
        text = open(os.path.join(d, 'chain.txt'), encoding='utf-8', errors='replace').read()
    except OSError:
        return []
    return [m.split() for m in re.findall(r'^#\s*verdict:\s*bios_intro\b(.*)$', text, re.M)]


def intro_reasons(d, base):
    """Run bios_intro.py --check as the chain asked (with --ref BASE under --base): its CHECK lines are the reasons;
    the whole table is in RUN/bios_intro.txt."""
    out = []
    for opts in intro_checks(d):
        p = subprocess.run([sys.executable, os.path.join(HERE, 'bios_intro.py'), d, '--check'] + opts
                           + (['--ref', base] if base else []), capture_output=True, text=True, errors='replace')
        try:
            with open(os.path.join(d, 'bios_intro.txt'), 'w', encoding='utf-8') as f:
                f.write(p.stdout + p.stderr)
        except OSError:
            pass
        if p.returncode == 0:
            continue
        lines = [l.strip() for l in (p.stdout + p.stderr).splitlines() if l.strip()]
        bad = [l[len('CHECK '):] for l in lines if l.startswith('CHECK ')] or lines[-1:]
        out += ['intro: ' + l + ' (bios_intro.txt)' for l in bad]
    return out


def main():
    ap = argparse.ArgumentParser(add_help=False)
    ap.add_argument('run')
    ap.add_argument('--base')
    ap.add_argument('--menu-rc', type=int)
    ap.add_argument('--no-write', action='store_true')
    ap.add_argument('--needs', action='append', default=[])
    a = ap.parse_args()
    d = a.run.rstrip('/\\')
    name = os.path.basename(d)
    rc = read_rc(d)
    reasons = triggers(d, rc) if a.menu_rc is None else []
    missing = []   # NO-RESULTS reasons: what the test needs to be judged at all is not there
    judged = False   # something stated what to check (an expectation, a picture or probe rule, a comparison)
    if a.menu_rc is None:
        missed = not_in_folder(d)
        for i, r in enumerate(reasons):   # why the game has no block, when tty.log says it
            m = re.match(r'no perf block for game \d+ \((.*?)(?: \{.*)?\)$', r)
            if m and os.path.basename(m.group(1)) in missed:
                reasons[i] = '%s: tty.log: autoboot: %s is not in the folder' % (r.split(' (')[0], os.path.basename(m.group(1)))
        for n in expected_load_failures(d):   # a step the chain expects to fail to load has no perf block
            reasons = [r for r in reasons if not re.match(r'no perf block for game %d\b' % n, r)]
        reasons += expectations(d)
        reasons += picture_reasons(d)
        reasons += intro_reasons(d, a.base)
        needs = [p for s in a.needs for p in s.split(',') if p] + chain_needs(d)
        missing += probe_reasons(d, needs)
        cp = chain_parts(d)
        judged = bool(needs or chain_checks(d) or intro_checks(d) or (cp and cp[0]) or (cp is None))   # a single run keeps OK as before
    rows = game_rows(d) if a.menu_rc is None else []
    menu = menu_report(d) if a.menu_rc is None else None
    if menu:   # a lab menu walk (wii_run.py --menu): no game, no perf.log; WiiStation's own report
        reasons = [r for r in reasons if not r.startswith('no perf')]
        rows = []
    status = 'OK'
    if menu:
        if chain_games(d):   # the chain's games never started: WiiStation fell back to the menu (a chain file it refused?)
            reasons.append('the chain names %d game(s) but the run was a menu walk: the chain did not start (see tty.log or hb.log: "chain: ERROR")' % chain_games(d))
        if ' ok=1 ' not in menu + ' ':
            reasons.append('the walk did not end at its script: ' + menu[:100])
        try:   # a chain that names games but ended as a menu walk: WiiStation rejected the chain (a line over 254 characters)
            if re.search(r'(?m)^(sd|usb|smb|dvd):/', open(os.path.join(d, 'chain.txt'), encoding='utf-8', errors='replace').read()):
                reasons.append('the chain names games but WiiStation ran a menu walk: it did not load the chain (see tty.log)')
        except OSError:
            pass
        reasons += menu_expectations(d, menu)
        status = 'CHECK' if reasons else 'OK'
    elif a.menu_rc is not None:
        status = {0: 'OK', 1: 'DIFFERS', 2: 'CHECK'}.get(a.menu_rc, 'NO-RESULTS')
        if a.menu_rc == 2:
            reasons.append('the walk did not move the menu (menukeys ignored?)')
        elif a.menu_rc not in (0, 1):
            reasons.append(f'menu_compare.py exit {a.menu_rc}: see the menu log above')
        faults = menu_faults(d)
        reasons += faults
        if faults and status == 'OK':
            status = 'CHECK'
    elif rows is None or (rows and all(s is None for _, _, s in rows)) or any(r.startswith('no perf') for r in reasons) or missing:
        status = 'NO-RESULTS'
        reasons = missing + reasons
    elif reasons:
        status = 'CHECK'

    audio_lines = []
    if rows and not menu and a.menu_rc is None and not chain_audio_off(d):   # a share game and its card control: as audible?
        audio, audio_lines = judge(silences(d))
        judged = judged or bool(audio_lines)
        if audio == 'CHECK':
            reasons.append('audio: a share game is audibly worse than its card control, or played no XA')
            if status == 'OK':
                status = 'CHECK'

    fast = is_fast(d)
    games_txt = menu.replace('menu walk: ', 'menu walk ') if menu else ''
    if rows:   # "1 Crash Team Racing 0.99x": the game's settings are in `wsx.sh table`
        cut = lambda n: (n if len(n) <= 22 else n[:22].rsplit(' ', 1)[0]).rstrip(' -')
        spd = lambda s: ('' if fast else '%.2fx' % s) if s is not None else 'no block'
        if len(rows) == 1:
            games_txt = ('%s %s' % (cut(rows[0][0]), spd(rows[0][2]))).strip()
            if games_txt == 'run':   # a fast single run: nothing to say
                games_txt = ''
        else:
            games_txt = '; '.join(('%d %s %s' % (i, cut(n), spd(s))).strip() for i, (n, _, s) in enumerate(rows, 1))
    extra = []
    if fast and rows:
        extra.append('fast run: no speed (use --realtime to time)')
    nf = frames_count(d)
    if nf:
        extra.append(f'{nf} frames')
    if wav_of(d):
        extra.append('audio dump')

    cmp_lines = ['audio: ' + l for l in audio_lines]
    if a.base:
        b = a.base.rstrip('/\\')
        if not os.path.isdir(b):
            cmp_lines.append(f'base {b}: no such run')
        else:
            brows = game_rows(b) or []
            if rows and brows:
                cmp_lines += ['pads differ: game %d (a controller came or went in one run: no A/B)' % n
                              for n in pads_differ(results_log(d), results_log(b))[:1]]
            deltas = []
            for i, (n, _, s) in enumerate(rows or []):   # by position: an A/B chain repeats a name
                if not fast and not is_fast(b) and i < len(brows) and brows[i][0] == n and s is not None and brows[i][2]:
                    deltas.append('%d %+.1f%%' % (i + 1, 100.0 * (s / brows[i][2] - 1)))
            if deltas:
                cmp_lines.append('speed vs %s: %s' % (os.path.basename(b), '; '.join(deltas)))
            # a dump on one side only cannot be compared: NO-RESULTS, never a silent skip (issue #44)
            nb, wa, wb, neither, one_sided = frames_count(b), wav_of(d), wav_of(b), [], []
            for what, here, there in (('frames', nf, nb), ('audio', wa, wb)):
                if bool(here) != bool(there):
                    one_sided.append('%s: only the %s run has a dump: not compared' % (what, 'new' if here else 'base'))
                elif not here:
                    neither.append(what)
            if neither:
                cmp_lines.append('not compared: %s (neither run dumped)' % ', '.join(neither))
            if nf and nb:
                judged = True
                code, line = tool([os.path.join(HERE, 'frame_compare.py'), d, b])
                cmp_lines.append('frames vs base: %s (%s)' % ('same' if code == 0 else 'DIFFER', line))
                if code != 0 and status == 'OK':
                    status = 'DIFFERS'
            if wa and wb:
                judged = True
                code, line = tool([os.path.join(HERE, 'wav_compare.py'), wa, wb, '--exact'])
                cmp_lines.append('audio vs base: %s (%s)' % ('same samples' if code == 0 else 'DIFFER', line))
                if code != 0 and status == 'OK':
                    status = 'DIFFERS'
            # after the comparisons, so a found CHECK or DIFFERS stays (the worse verdict) and the gap is said too
            if one_sided and status in ('CHECK', 'DIFFERS'):
                reasons = reasons[:1] + ['also NO-RESULTS: ' + m for m in one_sided] + reasons[1:]
            elif one_sided:
                status = 'NO-RESULTS'
                reasons = one_sided + reasons
    if status == 'OK' and not judged and not menu and a.menu_rc is None:
        status = 'RAN'   # a chain that states nothing to check: it ran, it passed nothing (issue #44)

    summary = ' | '.join(s for s in (games_txt, ', '.join(extra)) if s)
    body = ['  ' + r[:150] for r in reasons[:4]] + ['  ' + c for c in cmp_lines]
    if status == 'RAN':
        body.insert(0, '  ran only: the chain has no #expect or # verdict: line, so nothing was judged')
    if os.path.isfile(os.path.join(d, 'triage.txt')):
        body.append('  triage: ' + os.path.join(d, 'triage.txt'))
    if any(r.startswith('no perf block') for r in reasons):
        body.append('  the first perf block is written after 1800 presented frames (~60-90 s of a game): run longer')
    if status in ('CHECK', 'NO-RESULTS'):
        body.append('  next: wsx.sh triage %s   (or read run.log / perf.log at the lines above)' % name)
    elif rows and len(rows) > 1:
        body.append('  next: wsx.sh table %s [--detail gpu|tex|cpu|lc|pmc] for where the time went' % name)
    return write_verdict(d, status, summary, body,
                         rc=rc, reasons=reasons, base=a.base,
                         games=[dict(name=n, vblanks=v, speed=s) for n, v, s in (rows or [])],
                         frames=nf, compare=cmp_lines, write=not a.no_write)


EXIT = {'OK': 0, 'RAN': 0, 'CHECK': 1, 'DIFFERS': 1, 'NO-RESULTS': 2, 'WII-LOST': 3}


def write_verdict(d, status, summary='', body=(), write=True, **fields):
    """The one writer of a verdict: prints "VERDICT NAME: STATUS | SUMMARY" and at most 6 body lines, writes the same
    lines to RUN_DIR/verdict.txt and STATUS (+ fields) to RUN_DIR/verdict.json (last, atomic: `wsx.sh wait` keys on
    it). NAME is the run folder's name. wii_run.py uses it for the outcomes no run file shows (the job was not queued
    or never finished: NO-RESULTS / WII-LOST; the Wii did not come back: WII-LOST). Returns the exit code.
    write=False (--no-write) only prints: wii_run.py reads what came back from a lost Wii without a verdict.json that
    `wsx.sh wait` would take before its WII-LOST one."""
    d = d.rstrip('/\\')
    name = os.path.basename(d)
    lines = [f'VERDICT {name}: {status}' + (' | ' + summary if summary else '')] + list(body)[:6]
    print('\n'.join(lines), flush=True)
    if not write:
        return EXIT.get(status, 2)
    with open(os.path.join(d, 'verdict.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    js = dict(name=name, status=status, **fields, finished=time.strftime('%Y-%m-%d %H:%M:%S'))
    tmp = os.path.join(d, 'verdict.json.tmp')
    with open(tmp, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(js, f, indent=1)
    os.replace(tmp, os.path.join(d, 'verdict.json'))   # last, and atomic: `wsx.sh wait` keys on it
    try:
        os.remove(os.path.join(d, 'running'))   # wsx.sh writes it when the run starts
    except OSError:
        pass
    return EXIT.get(status, 2)


if __name__ == '__main__':
    sys.exit(main())
