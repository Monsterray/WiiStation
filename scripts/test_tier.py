#!/usr/bin/env python3
"""test_tier.py smoke | area NAME | changed [BASE] | release   [--list] [--no-wii] [--only ID,..] [--dol PATH]
test_tier.py rejudge .runs/test_<tier>_<stamp>

The test runner (Docs/testing/TEST_TIERS.md): reads tests/manifest.toml, picks the tier's tests, builds each build
preset once as its own DOL (build/WiiSXRX_tier_<preset>.dol, WS_DEBUG_NAME: build/WiiSXRX_debug.dol and _Release.dol
are never written, and a build that changes them is a FAIL), copies it into the tier folder (a later build cannot change
what a test boots), runs host tests, then Dolphin tests (an ab pair as two Dolphins at once), then Wii tests (wii_run.py,
the bench queue), and judges each against its manifest entry on top of its run's verdict (run_verdict.py).

  smoke          the tests with tier "smoke"
  area NAME      the tests of area NAME with tier "area"
  changed [BASE] the areas whose [area.*].paths match the files changed since the merge base with BASE (default
                 develop; committed, uncommitted and untracked), then their area tests; an area with no test is a SKIP
                 (allowed when the area says `untested`); a changed file that maps to no area is printed and makes the
                 tier INCOMPLETE
  release        the tests with tier "release"; no SKIP is allowed
  --list         print the plan only
  --no-wii       Wii tests are SKIP ("no Wii run"): the tier cannot PASS, it is INCOMPLETE at best
  --only ID,..   only these tests (ids as in the manifest; a test on two Wiis is ID@devwii, ID@lrwii)
  --dol PATH     boot this DOL in every Dolphin and Wii test instead of building
  rejudge DIR    judge a finished tier's run folders again under today's manifest and rules (no build, no run); prints
                 the summary it would write now and writes it to DIR/rejudge.txt

Per test: PASS | REPORTED | PASS-RERUN | FAIL | NO-RESULTS | RAN | SKIP (with its reason) | WII-LOST.
  REPORTED    a judge = "report" test: its correctness checks passed (verdict, #expect, expect, probes, same_cd,
              smb_crc, an smb_ref with no round in error) and it gave its measurement; the measurement against a
              reference factor (smb_ref timing, share-vs-card silences) is printed, never judged
  PASS-RERUN  FAIL (rerun_on_fail) or a link-gate NO-RESULTS ("link too slow"), then PASS on the one rerun; both runs named
  RAN         ran and nothing was judged
A chain with a `#record` line (a run record, not a test) is refused in any test but judge = "report".
Writes .runs/test_<tier>_<stamp>/summary.txt and summary.json, plus one log per test and the DOLs it built.
The tier: FAIL (exit 1) on any FAIL, NO-RESULTS or WII-LOST; PASS (exit 0) when every test is PASS, REPORTED, an
allowed SKIP or PASS-RERUN, except in `release`, which allows no SKIP and no PASS-RERUN (a release passes first time);
INCOMPLETE (exit 5) otherwise (a RAN, a SKIP that is not allowed, a PASS-RERUN in release). 2 = usage or manifest error.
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
          'note', 'timeout_s', 'skips_allowed', 'same_dumps', 'expect_a', 'xfb_mask', 'same_cd', 'smb_crc', 'smb_ref',
          'rerun_on_fail'}
SMB_REFS = ('mount', 'latency', 'stream')   # smb_ref kinds (scripts/smb_check.py): a stored reference per Wii
AREA_FIELDS = {'paths', 'untested'}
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
    bad = ['area %s: unknown field %s' % (k, f) for k, v in doc.get('area', {}).items() for f in sorted(set(v) - AREA_FIELDS)]
    bad += problems(areas, tests)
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
        wii_cmd = bool(t.get('cmd')) and set(plats) <= {'devwii', 'lrwii'}   # a Wii cmd test builds its own DOLs
        if not host:
            if not t.get('build'):
                if not wii_cmd:
                    out.append('%s: needs build (wsx.sh build arguments)' % tid)
            elif wii_cmd:
                out.append('%s: a Wii cmd test builds its own DOLs: no build' % tid)
            elif t['build'].split()[0] != 'debug':
                out.append('%s: build is a debug build ("debug PRESET"): a tier builds its own DOL, never the release DOL' % tid)
            if bool(t.get('cmd')) == bool(t.get('chain')):
                out.append('%s: needs exactly one of cmd and chain' % tid)
            if t.get('cmd') and set(plats) != {'dolphin'} and not wii_cmd:
                out.append('%s: cmd is for host, dolphin and Wii tests (not a mix)' % tid)
        if t.get('chain') and not os.path.isfile(os.path.join(repo, 'scripts', 'chains', t['chain'])):
            out.append('%s: no chain scripts/chains/%s' % (tid, t['chain']))
        elif t.get('chain') and t.get('judge', 'verdict') != 'report' and is_record(os.path.join(repo, 'scripts', 'chains', t['chain'])):
            out.append('%s: scripts/chains/%s is a run record (#record line), not a test: only judge = "report" may run it'
                       % (tid, t['chain']))
        if t.get('rerun_on_fail') is not None and t['rerun_on_fail'] is not True:
            out.append('%s: rerun_on_fail = true (a FAIL runs the test once more)' % tid)
        if t.get('ab') is not None and (len(t['ab']) != 2 or not t.get('chain') or plats != ['dolphin']):
            out.append('%s: ab is two settings strings of a Dolphin chain test' % tid)
        sd = t.get('same_dumps')
        if sd is not None:
            ok = isinstance(sd, list) and len(sd) == 2 and all(isinstance(g, int) for g in sd) and sd[0] != sd[1] and t.get('chain')
            n = [dump_lines(t['chain'], g) for g in sd] if ok and os.path.isfile(os.path.join(repo, 'scripts', 'chains', t['chain'])) else []
            if not ok or (n and (not n[0] or n[0] != n[1])):
                out.append('%s: same_dumps is two game numbers of its chain whose input scripts have the same number (>= 1) '
                           'of dump lines' % tid)
        if t.get('judge', 'verdict') not in ('verdict', 'report'):
            out.append('%s: judge is "verdict" or "report"' % tid)
        if t.get('xfb_mask') is not None and (t['xfb_mask'] not in XFB_MASKS or sd is None):
            out.append('%s: xfb_mask is one of %s, with same_dumps' % (tid, ', '.join(XFB_MASKS)))
        sc = t.get('same_cd')
        if sc is not None and not (isinstance(sc, list) and len(sc) == 2 and all(isinstance(g, int) and g >= 1 for g in sc)
                                   and sc[0] != sc[1] and t.get('chain')):
            out.append('%s: same_cd is two game numbers of its chain' % tid)
        if t.get('smb_crc') is not None and (t['smb_crc'] is not True or not t.get('chain')):
            out.append('%s: smb_crc = true, on a chain test' % tid)
        if t.get('smb_ref') is not None and (t['smb_ref'] not in SMB_REFS or not set(plats) <= {'devwii', 'lrwii'}):
            out.append('%s: smb_ref is one of %s, on a Wii test (the reference is per Wii)' % (tid, ', '.join(SMB_REFS)))
        if t.get('expect_a') and t.get('ab') is None:
            out.append('%s: expect_a is for the first run of an ab pair' % tid)
        for rx in t.get('expect', []) + t.get('expect_a', []) + t.get('skips_allowed', []):
            try:
                re.compile(rx)
            except re.error as e:
                out.append('%s: bad regex %r: %s' % (tid, rx, e))
        if not isinstance(t.get('timeout_s', 0), int) or t.get('timeout_s', 0) <= 0:
            out.append('%s: timeout_s must be a positive number of seconds' % tid)
    return out


def is_record(path):
    """A chain file with a `#record` line is the exact setup behind a past result (Docs/testing/CHAINS.md, "Investigation
    records"), not a test: no judged test may run it."""
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return any(ln.strip() == '#record' for ln in f)
    except OSError:
        return False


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


def unmapped(paths, areas):
    """The paths no area's patterns match (a changed one makes `test changed` INCOMPLETE)."""
    hit = {p for fs in areas_for(paths, areas).values() for p in fs}
    return [p for p in paths if p not in hit]


def untested_areas(path=MANIFEST):
    """{area: why} of the areas that say `untested = "why"`: nothing to run, so their SKIP is allowed in `changed`."""
    import tomllib
    with open(path, 'rb') as f:
        return {k: v['untested'] for k, v in tomllib.load(f).get('area', {}).items() if v.get('untested')}


def changed_plan(files, areas, tests, untested):
    """`test changed` for these changed files: (the tests to run, the result rows that are not runs, the files no area
    claims). An area with no tests is a SKIP, allowed only when it says `untested`; files that map to no area are one
    SKIP that is not allowed, so the tier is never a PASS with an untested change."""
    hit = areas_for(files, areas)
    extra = [dict(id='area_' + ar, platform='-', status='SKIP', allowed=ar in untested,
                  reason=('area %s: %s' % (ar, untested[ar])) if ar in untested else 'area %s has no tests in the manifest yet' % ar)
             for ar in sorted(hit) if not select(tests, 'area', ar)]
    lost = unmapped(files, areas)
    if lost:
        extra.append(dict(id='unmapped', platform='-', status='SKIP', allowed=False,
                          reason=('%d changed files map to no area ([area.*].paths): %s' % (len(lost), ', '.join(lost)))[:300]))
    return select(tests, 'changed', areas=hit), extra, lost


def git_lines(*args):
    """git's output, one path per line (core.quotepath off: a name with spaces or non-ASCII letters stays whole)."""
    return subprocess.run(['git', '-c', 'core.quotepath=off', *args], cwd=REPO, capture_output=True, text=True,
                          encoding='utf-8', errors='replace').stdout.splitlines()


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


def dump_lines(chain, game):
    """The number of `dump <vblank>` lines in the input script of game GAME (1-based) of scripts/chains/CHAIN; None when
    the chain has no such game or the game has no script under scripts/autoinput/."""
    import chainfile
    games = chainfile.parse(os.path.join(REPO, 'scripts', 'chains', chain))
    if not 1 <= game <= len(games) or not games[game - 1].script:
        return None
    try:
        with open(os.path.join(REPO, 'scripts', 'autoinput', games[game - 1].script), encoding='utf-8', errors='replace') as f:
            return sum(1 for ln in f if re.match(r'dump\s+\d+', ln))
    except OSError:
        return None


def dump_files(game, n):
    """The files the dumps of chain game GAME write (perf_prof.c perf_dump_tag: _gNN, then _dKK from the second line)."""
    return ['%s_g%02d%s.bin' % (kind, game, ('_d%02d' % k) if k > 1 else '') for k in range(1, n + 1) for kind in ('vram', 'xfb')]


# ---- the FPS overlay's box in a TV picture (an xfb dump), from the code that draws it ----
# showFpsAndDebugInfo() (src/plugins/gpu/soft/drawGX.c, called from gpuPlugin.c flipEGL with FPS on) draws, in IplFont's
# 640x480 units (IPLFont.cpp drawInit: guOrtho 0..480 down, pjL..pjR across):
#   IplFont_drawString(10,35,fpsInfo, 1.0, false)             fpsInfo: "FPS %.1f  VPS %.2f  %d%%" (oldGpuFps.c)
#   IplFont_drawString(10,(24*i+60),text[i], 0.5, false)      line 0 (DBG_MEMFREEINFO) every frame: DEBUG.c check_heap_space,
#                                                             "%dKB MEM1 (%dKB / %dKB MEM2)"
# Each glyph is a CH_FONT_WIDTH x CH_FONT_HEIGHT (24 x 24) cell times the scale, the pen moving by (advance + 1) * scale.
# The other debug lines (text[1..], event text such as "flipEGL 0") are NOT in the mask: they show the same events in
# both runs, and a difference there is a FAIL like any other. tests/test_tier_test.py checks these lines are still in
# the source as written here.
OVERLAY_LINES = ((10, 35, 1.0, 'FPS 9999.9  VPS 9999.99  9999%'),
                 (10, 60, 0.5, '99999KB MEM1 (99999KB / 99999KB MEM2)'))   # 9 = the widest digit of the font
OVERLAY_CELL = 24
OVERLAY_PROJECTIONS = ((0, 640), (-104, 744))   # IPLFont.cpp drawInit: 4:3, and 16:9 pillarbox (the run's mode is unknown)
OVERLAY_PAD = 2   # XFB pixels around the box: the copy's vertical filter and the YUYV pair reach one pixel out
XFB_MASKS = ('fps_overlay',)


def font_advances():
    """{char code: the widest advance of that character over the menu fonts} (release/sd/wiistation/fonts/*.dat: per
    glyph a 2-byte code, a 2-byte advance and a 24x24 IA8 cell; scripts/genfont.py read_dat)."""
    import glob
    import struct
    out = {}
    for path in glob.glob(os.path.join(REPO, 'release', 'sd', 'wiistation', 'fonts', '*.dat')):
        with open(path, 'rb') as f:
            data = f.read()
        entry = 4 + OVERLAY_CELL * OVERLAY_CELL * 2
        for i in range(len(data) // entry):
            code, adv = struct.unpack('>HH', data[i * entry:i * entry + 4])
            out[code] = max(out.get(code, 0), adv)
    return out


def overlay_box(w, h):
    """(x0, y0, x1, y1), end exclusive, of the FPS overlay in a w x h TV picture: the union of OVERLAY_LINES at their
    longest under both projections, scaled to the picture (x by w over the projection's width, y by h / 480), padded."""
    adv = font_advances()
    digit = max(adv.get(ord(c), 0) for c in '0123456789')
    ux0 = uy0 = 1e9
    ux1 = uy1 = -1e9
    for x, y, scale, text in OVERLAY_LINES:
        pen = sum(((digit if c.isdigit() else adv.get(ord(c), OVERLAY_CELL)) + 1) * scale for c in text)
        ux0, ux1 = min(ux0, x), max(ux1, x + pen + OVERLAY_CELL * scale)
        uy0, uy1 = min(uy0, y), max(uy1, y + OVERLAY_CELL * scale)
    xs = [(u - l) * w / (r - l) for l, r in OVERLAY_PROJECTIONS for u in (ux0, ux1)]
    import math
    x0 = max(0, (int(min(xs)) - OVERLAY_PAD) & ~1)              # whole YUYV pairs
    x1 = min(w, (math.ceil(max(xs)) + OVERLAY_PAD + 1) & ~1)
    y0 = max(0, int(uy0 * h / 480) - OVERLAY_PAD)
    y1 = min(h, math.ceil(uy1 * h / 480) + OVERLAY_PAD)
    return x0, y0, x1, y1


def xfb_diff(a, b, mask):
    """(status, text) of two xfb dumps (perf_prof.c: 8-byte header w, h big-endian, then w x h YUYV) compared outside
    the box of mask (None: every byte). A file whose size is not its header's is NO-RESULTS; another picture size, or
    a byte that differs outside the box, is FAIL; else (None, how much the box hid)."""
    import struct
    dims = []
    for d in (a, b):
        w, h = struct.unpack('>II', d[:8]) if len(d) >= 8 else (0, 0)
        if not (0 < w <= 1024 and 0 < h <= 1024) or len(d) != 8 + w * h * 2:
            return 'NO-RESULTS', 'not an xfb dump (%d bytes, header %dx%d)' % (len(d), w, h)
        dims.append((w, h))
    if dims[0] != dims[1]:
        return 'FAIL', 'picture sizes differ: %dx%d and %dx%d' % (dims[0] + dims[1])
    w, h = dims[0]
    box = overlay_box(w, h) if mask else (0, 0, 0, 0)
    hidden = 0
    for row in range(h):
        o = 8 + row * w * 2
        ra, rb = a[o:o + w * 2], b[o:o + w * 2]
        if ra == rb:
            continue
        for x in range(w):
            if ra[2 * x:2 * x + 2] != rb[2 * x:2 * x + 2]:
                if box[0] <= x < box[2] and box[1] <= row < box[3]:
                    hidden += 1
                else:
                    return 'FAIL', 'differs at x=%d y=%d, outside the %s box x %d-%d y %d-%d' % (
                        x, row, mask or 'no', box[0], box[2] - 1, box[1], box[3] - 1)
    return None, ('%d pixels differ inside the %s box x %d-%d y %d-%d' % (hidden, mask, box[0], box[2] - 1, box[1], box[3] - 1)
                  if hidden else '')


def check_same_dumps(t, run):
    """(status, reason) of same_dumps = [A, B]: every dump file of chain game A equals game B's byte for byte, except
    that with xfb_mask = "fps_overlay" an xfb pair may differ inside the FPS overlay's box (overlay_box; VRAM dumps are
    always whole). A file missing or empty on either side, or an xfb dump of the wrong size, is NO-RESULTS; a pair that
    differs is FAIL; all equal: (None, 'N pairs')."""
    ga, gb = t['same_dumps']
    mask = t.get('xfb_mask')
    n = dump_lines(t['chain'], ga)
    pairs = list(zip(dump_files(ga, n), dump_files(gb, n)))
    masked = []
    for fa, fb in pairs:
        data = []
        for f in (fa, fb):
            try:
                with open(os.path.join(run, f), 'rb') as h:
                    data.append(h.read())
            except OSError:
                data.append(b'')
            if not data[-1]:
                return 'NO-RESULTS', 'no dump %s (or empty) in %s' % (f, run)
        if fa.startswith('xfb'):
            st, why = xfb_diff(data[0], data[1], mask)
            if st:
                return st, '%s / %s: %s' % (fa, fb, why)
            if why:
                masked.append(why)
        elif data[0] != data[1]:
            at = next((i for i, (x, y) in enumerate(zip(*data)) if x != y), min(map(len, data)))
            return 'FAIL', '%s and %s differ (%d and %d bytes, first at byte %d)' % (fa, fb, len(data[0]), len(data[1]), at)
    if masked:
        return None, '%d dump pairs identical outside the %s box; %d xfb pairs differ inside it (last: %s)' % (
            len(pairs), mask, len(masked), masked[-1])
    return None, '%d dump pairs identical' % len(pairs)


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


# What a judge = "report" test reports instead of judging: a measurement against a reference factor. Everything else
# (the run's other CHECK reasons, #expect, expect, probes, same_cd, smb_crc, an smb_ref round in error) stays judged.
AUDIO_RULE = 'audio: a share game is audibly worse'   # run_verdict.py's reason for audio_silence.py's share-vs-card rule
AUDIO_MISSING = ('no silence line', 'no XA played')   # audio_silence.judge lines with no count: no evidence (NO-RESULTS)
FACTOR_RX = re.compile(r' > [\d.]+ x the \S+ median | more than \d+ extra silences')   # smb_check.judge_ref over its factor
LINK_SLOW = 'link too slow:'   # smb_check.judge_stream's link gate (NO-RESULTS): the boot's Wi-Fi, so one rerun


def judge(t, run, cmd_rc=None, ab=None):
    """(status, reason) of one finished test from its run folder (the second run of an ab pair), the exit code of its
    cmd (cmd tests), and ab = (abcmp exit, its line, preset line, the first run's folder). A judge = "report" test is
    judged like any other except for its measurement against a reference factor (AUDIO_RULE, FACTOR_RX), which is
    printed: REPORTED when the rest passed and the measurement is there, NO-RESULTS when it is not."""
    report = t.get('judge') == 'report'
    v = read_verdict(run) if run else None
    if run and v is None:
        return 'NO-RESULTS', 'no verdict.json in %s' % run
    if ab:
        va = read_verdict(ab[3])
        if va is None:
            return 'NO-RESULTS', 'no verdict.json in %s' % ab[3]
        if va['status'] in ('NO-RESULTS', 'WII-LOST', 'CHECK'):
            return VERDICT_STATUS[va['status']], 'run A %s: %s' % (va['status'], '; '.join(va.get('reasons', []))[:150])
        st, why = check_expect(log_lines(ab[3]), t.get('expect_a', []))
        if st:
            return st, 'run A: ' + why
    status = VERDICT_STATUS.get(v['status'], 'NO-RESULTS') if v else 'PASS'
    reason = ('verdict %s: %s' % (v['status'], '; '.join(v.get('reasons', []))[:150])) if v and status != 'PASS' else ''
    audio = []   # report: the share-vs-card silence counts or the probe costs (verdict.json compare lines), the measurement
    if report and v:
        if v['status'] == 'CHECK':   # the silence rule alone is a measurement; any other reason is a failed check
            other = [r for r in v.get('reasons', []) if not r.startswith(AUDIO_RULE)]
            status, reason = ('FAIL', 'verdict CHECK: %s' % '; '.join(other)[:150]) if other else ('PASS', '')
        audio = [c for c in v.get('compare', []) if c.startswith(('audio: ', 'cost: '))]   # cost: scripts/probe_cost.py
    if status not in ('PASS', 'RAN'):
        return status, reason
    gone = next((a for a in audio if any(m in a for m in AUDIO_MISSING)), None)
    if gone:
        return 'NO-RESULTS', gone[:200]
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
    notes = []
    if t.get('same_dumps'):
        st, why = check_same_dumps(t, run)
        if st:
            return st, why
        notes.append(why)
        judged = True
    if any(t.get(k) for k in ('same_cd', 'smb_crc', 'smb_ref')):
        st, why = smb_judgments(t, run, report)
        if st:
            return st, why
        notes.append(why)
        judged = True
    if report:
        if not (t.get('smb_ref') or audio):
            return 'NO-RESULTS', ('nothing measured: no smb_ref, no share-vs-card silence line and no cost line (audio:, cost: in verdict.json)'
                                  + ('; ' + '; '.join(n for n in notes if n) if any(notes) else ''))[:300]
        return 'REPORTED', '; '.join(n for n in notes + audio if n)
    return ('PASS', '; '.join(n for n in notes if n)) if judged else ('RAN', 'nothing to judge: no expect, probe, ab or #expect in the chain')


def smb_judgments(t, run, report=False):
    """(status or None, text) of the share fields (scripts/smb_check.py): same_cd [A, B] (the disc bytes two chain games
    got are the same), smb_crc (the raw-read benchmark's bytes are the library copy's), smb_ref KIND (against the stored
    reference of the test's Wii in $GAME_LIBRARY/refs/smb_KIND/). The first that is not a pass, or every text. With
    report, an smb_ref FAIL over the reference's factor (FACTOR_RX) is a text "over the reference (reported)", not a FAIL;
    an smb_ref FAIL of another kind (a mount round in error) stays a FAIL."""
    import smb_check
    out = []
    if t.get('same_cd'):
        out.append(smb_check.same_cd(run, *t['same_cd']))
    if t.get('smb_crc'):
        out.append(smb_check.crc(run))
    if t.get('smb_ref'):
        st, why = smb_check.judge_ref(t['smb_ref'], t['platform'], run)
        if report and st == 'FAIL' and FACTOR_RX.search(why):
            st, why = None, 'over the reference (reported): ' + why
        out.append((st, why))
    bad = next((o for o in out if o[0]), None)
    return bad if bad else (None, '; '.join(w for _, w in out if w))


def tier_result(results, tier):
    """PASS, FAIL or INCOMPLETE for a tier's results [{status, allowed}]: FAIL on any FAIL, NO-RESULTS or WII-LOST;
    PASS when every test is PASS, REPORTED, PASS-RERUN or an allowed SKIP, but release allows no SKIP and no PASS-RERUN
    (a release passes first time); else INCOMPLETE."""
    if any(r['status'] in ('FAIL', 'NO-RESULTS', 'WII-LOST') for r in results):
        return 'FAIL'
    ok = {'PASS', 'REPORTED'} | (set() if tier == 'release' else {'PASS-RERUN'})
    if all(r['status'] in ok or (r['status'] == 'SKIP' and r.get('allowed') and tier != 'release') for r in results):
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


STANDARD_DOLS = ('build/WiiSXRX_debug.dol', 'build/WiiSXRX_Release.dol')   # never written by a tier (movies are recorded with debug)


def dol_name(args):
    """The tier's own debug build name for wsx.sh build ARGS ("debug gate" -> tier_gate): build/WiiSXRX_tier_gate.dol
    from build/tier_gate/ (WS_DEBUG_NAME, scripts/build.sh), one object tree per preset."""
    w = args.split()
    return 'tier_' + re.sub(r'\W', '_', w[1] if len(w) > 1 else 'light')


def fingerprint(paths):
    import hashlib
    out = {}
    for p in paths:
        try:
            with open(os.path.join(REPO, p), 'rb') as f:
                out[p] = hashlib.md5(f.read()).hexdigest()
        except OSError:
            out[p] = None
    return out


def build(args, out):
    """wsx.sh build ARGS once, as the tier's own DOL (dol_name); copied to out/dols/. (path, None) or (None, why).
    The standard DOLs must come out of it as they went in, else the build is a FAIL."""
    log = os.path.join(out, 'build_%s.log' % args.replace(' ', '_'))
    before = fingerprint(STANDARD_DOLS)
    rc = sh([bash(), 'scripts/wsx.sh', 'build', *args.split()], log, 3600,
            {'WSX_NO_HOSTTEST': '1', 'WS_DEBUG_NAME': dol_name(args)})
    changed = [p for p, h in fingerprint(STANDARD_DOLS).items() if h != before[p]]
    if changed:
        return None, 'build %s changed %s (a tier build must not; %s)' % (args, ', '.join(changed), log)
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


def with_rerun(fn, t, *args):
    """fn(t, *args) (run_dolphin or run_wii), run once more (run name suffix _r2) after a FAIL of a test with
    rerun_on_fail, or after the link gate's NO-RESULTS (LINK_SLOW, smb_check.judge_stream: the boot's Wi-Fi, any test).
    PASS on the rerun is PASS-RERUN (a pass, except in the release tier); anything else is the rerun's status. Both runs
    are named in the reason and in `runs`."""
    r = fn(t, *args)
    slow = r['status'] == 'NO-RESULTS' and LINK_SLOW in r.get('reason', '')
    if not (slow or (r['status'] == 'FAIL' and t.get('rerun_on_fail'))):
        return r
    r2 = fn(t, *args, suffix='_r2')
    first = 'run 1 %s [%s]: %s' % (r['status'], os.path.basename(r.get('run') or '-'), r.get('reason', ''))
    second = 'rerun %s [%s]: %s' % (r2['status'], os.path.basename(r2.get('run') or '-'), r2.get('reason', ''))
    again = r2['status'] == r['status'] and (not slow or LINK_SLOW in r2.get('reason', ''))
    head = ('passed on the rerun after %s' % ('the link was too slow' if slow else 'a FAIL') if r2['status'] == 'PASS' else
            ('link too slow twice' if slow else 'failed twice') if again else 'rerun %s' % r2['status'])
    status = 'PASS-RERUN' if r2['status'] == 'PASS' else r2['status']
    return dict(r2, status=status, reason='%s; %s; %s' % (head, first, second), runs=[r.get('run'), r2.get('run')],
                rerun=True)


def run_dolphin(t, out, dol, stamp, suffix=''):
    name = 'tt%s_%s%s' % (stamp, t['id'].replace('@', '_'), suffix)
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


def run_wii(t, out, dol, stamp, suffix=''):
    name = 'tt%s_%s%s' % (stamp, t['id'].replace('@', '_'), suffix)
    log = os.path.join(out, t['id'] + '.log')
    run = os.path.join(REPO, '.runs', name)
    if t.get('cmd'):   # it builds and queues its own runs; {run} must end up with a verdict.json
        rc = sh(t['cmd'].replace('{run}', name).replace('{wii}', t['platform']), log, t.get('timeout_s', 3600))
        if rc is None:
            return dict(status='NO-RESULTS', reason='timed out after %d s (queue jobs may still run)' % t['timeout_s'], log=log,
                        run=run)
        if not os.path.isfile(os.path.join(run, 'verdict.json')):
            return dict(status='NO-RESULTS', reason='the command made no verdict (exit %s; see %s)' % (rc, log), log=log, run=run)
        st, why = judge(t, run, cmd_rc=rc)
        return dict(status=st, reason=why, log=log, run=run)
    rc = sh([sys.executable, 'scripts/wii_run.py', name, 'scripts/chains/' + t['chain'], '--dol', dol, '--wii', t['platform']]
            + t.get('args', []), log, t.get('timeout_s', 3600))
    if rc is None:
        return dict(status='NO-RESULTS', reason='timed out after %d s (the queue job may still run)' % t['timeout_s'], log=log,
                    run=run)
    st, why = judge(t, run)
    return dict(status=st, reason=why, log=log, run=run)


def summary_lines(label, res, rows, secs):
    """summary.txt: "TEST LABEL: RESULT | 6 PASS, 6 REPORTED | N s", then one line per test."""
    counts = {}
    for r in rows:
        counts[r['status']] = counts.get(r['status'], 0) + 1
    head = 'TEST %s: %s | %s | %.0f s' % (label, res, ', '.join('%d %s' % (n, s) for s, n in sorted(counts.items())), secs)
    return [head] + ['%-10s %-26s %-8s %6.0f s  %s%s' % (r['status'], r['id'], r['platform'], r.get('secs', 0),
                                                       r.get('reason', ''), ('  [%s]' % r['run']) if r.get('run') else '')
                     for r in rows]


def rejudge(folder, tests):
    """`test_tier.py rejudge DIR`: the tier in DIR (summary.json) judged again under today's manifest and rules, from its
    run folders, with no build and no run. A rerun is replayed from the saved runs (a first run that fails now but had no
    saved rerun is NO-RESULTS "no saved rerun"). Host tests, rows that are not runs, ab pairs and cmd tests (their exit
    code is not saved) keep their saved result, marked "(saved)". Prints the summary and writes DIR/rejudge.txt."""
    with open(os.path.join(folder, 'summary.json'), encoding='utf-8') as f:
        s = json.load(f)
    by = {t['id']: t for t in tests}
    rows = []
    for old in s['tests']:
        t = by.get(old['id'])
        runs = [x for x in (old.get('runs') or [old.get('run')]) if x]
        if t is None or t['platform'] == 'host' or t.get('ab') or t.get('cmd') or not runs:
            rows.append(dict(old, reason=('(saved) ' + old.get('reason', '')).strip()))
            continue
        left = list(runs)

        def saved(t, suffix=''):
            if not left:
                return dict(status='NO-RESULTS', reason='no saved rerun', run=None)
            x = left.pop(0)
            st, why = judge(t, x)
            return dict(status=st, reason=why, run=x)
        rows.append(dict(with_rerun(saved, t), id=old['id'], platform=old['platform'], secs=old.get('secs', 0)))
    res = tier_result(rows, s['tier'])
    label = 'rejudge %s%s' % (s['tier'], (' ' + s['name']) if s.get('name') else '')
    lines = summary_lines(label, res, rows, s.get('secs', 0)) + ['(was: %s)' % s.get('result')]
    with open(os.path.join(folder, 'rejudge.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    print('\n'.join(lines))
    return EXIT[res]


def plan_line(t):
    what = t.get('cmd') or ('chain %s %s' % (t['chain'], ' '.join(t.get('args', []))))
    if t.get('ab'):
        what += '  A/B: %s | %s' % tuple(t['ab'])
    return '%-26s %-8s %-12s %s\n%28s%s' % (t['id'], t['platform'], t.get('build', '-'), what.strip(), '', t.get('note', ''))


def main(argv=None):
    ap = argparse.ArgumentParser(add_help=False)
    ap.add_argument('tier', choices=('smoke', 'area', 'changed', 'release', 'rejudge'))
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
    if a.tier == 'rejudge':
        if not a.name or not os.path.isfile(os.path.join(a.name, 'summary.json')):
            print('test rejudge DIR: DIR is a tier folder with a summary.json (.runs/test_<tier>_<stamp>)')
            return 2
        return rejudge(a.name, tests)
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
        files = sorted(set(git_lines('diff', '--name-only', mb) + git_lines('ls-files', '--others', '--exclude-standard')))
        hit = areas_for(files, areas)
        print('changed since %s (%s): %d files -> areas %s' % (base, mb[:10], len(files), ', '.join(sorted(hit)) or 'none'))
        for ar, fs in sorted(hit.items()):
            print('  %-9s %s%s' % (ar, ', '.join(fs[:4]), ' +%d' % (len(fs) - 4) if len(fs) > 4 else ''))
        picked, extra, lost = changed_plan(files, areas, tests, untested_areas(a.manifest))
        if lost:
            print('  NO AREA  %s' % '\n           '.join(lost))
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
    for args in sorted({t['build'] for t in need if t.get('build')}):
        if a.dol:
            dols[args] = (os.path.abspath(a.dol).replace(os.sep, '/'), None)
            continue
        s = time.time()
        dols[args] = build(args, out)
        print('build %-14s %6.0f s  %s' % (args, time.time() - s, dols[args][0] or dols[args][1]), flush=True)
    for t in need:
        dol, why = dols[t['build']] if t.get('build') else ('-', None)   # a Wii cmd test builds its own
        if not dol:
            done(t, dict(status='FAIL', reason=why), 0)
    for t in need:
        if t['platform'] == 'dolphin' and t['id'] not in results:
            s = time.time()
            done(t, with_rerun(run_dolphin, t, out, dols[t['build']][0], stamp), time.time() - s)
    wt = [t for t in need if t['platform'] in wii and t['id'] not in results]
    if wt:
        with concurrent.futures.ThreadPoolExecutor(2) as ex:   # one job per Wii; the queue serializes each Wii
            futs = {ex.submit(with_rerun, run_wii, t, out, dols[t['build']][0] if t.get('build') else None, stamp): (t, time.time()) for t in wt}
            for f in concurrent.futures.as_completed(futs):
                t, s = futs[f]
                done(t, f.result(), time.time() - s)

    rows = [results[t['id']] for t in picked] + extra
    res = tier_result(rows, a.tier)
    secs = time.time() - t0
    lines = summary_lines(label, res, rows, secs)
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
