#!/usr/bin/env python3
"""pad_hotplug.py -- how a running game takes port 1's controller going away and coming back.

  pad_hotplug.py padtest                 prove the harness: what PadTest DX receives in each mode
  pad_hotplug.py run STATE [STATE...]    one Dolphin boot per save state (wsx.sh states), a table line per variant
  pad_hotplug.py remote STATE [STATE...]  the real path: a fake Wii Remote ($FAKE_WIIMOTE) plays port 1, drops and
                                         comes back; no "padgone" mode, the emulator's own rule empties the port
  pad_hotplug.py judge STATE [STATE...]  the table again, from the runs in .runs/hotplug_STATE (judge-remote: of "remote")
  --pictures     also a sheet per state, .runs/hotplug_STATE.png: a row per cell, a column per picture
  --pad 1|2|1a..1d  the controller that goes away and that the presses are for (default 1; 1a..1d: a multitap's slot).
                 Another pad than 1 adds itself to the run's name: .runs/hotplug_STATE_p2
  --set K=V,K=V  settings after the script's own, e.g. ControllerType=0, AnalogAuto=1
  --end N        vblanks per cell (default 900); AnalogAuto switches a pad 600 after the game asked it: 1300

The input script's "padgone PAD FROM TO MODE" (debug builds, src/wii/perf_prof.h padgone_mode) does it, where the
PlayStation reads the pad (src/wii/PadSSSPSX.c). Every cell starts from the same save state, so the cells of a game
are the same machine until the controller goes. Each variant runs twice, with presses after the return (P) and
without (N). What is measured, from "padgone:" and "state:" in perf.log, vsig_NN.bin and xfb_NN.bin:
  noticed      the first vblank after the controller went at which the PS1's RAM differs from the run with no drop
  input back   P ends with other RAM than N. The last press is let go long before the end, so a pad reply left in a
               buffer does not count: the game acted on a press
  picture      the part of the screen that differs from the run with no drop, and whether the picture still moves
Verdicts: ok; pauses (the picture stands still, or is another one, while the run with no drop plays on), with
"goes on" (by itself when the controller is back) or "until input"; analog-lost (73h before, 41h at the end);
input-lost; hang/crash. More than one can apply. Look at the sheet before you quote a "pauses".
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import time

import numpy as np
from PIL import Image

import abcmp
import padtest_dx as dx
import tools

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RUNS = os.environ.get('WSX_RUNS') or os.path.join(REPO, '.runs')
SCRIPTS = os.path.join(REPO, 'scripts', 'autoinput')
BASE = 'PadAutoAssign=0 PadType1=1 PadType2=0 PadMirror=0 AnalogAuto=0 LightGun=0 FPS=0 ControllerType=1'

# Vblanks from the save state
GONE, BACK, PRESS, END = 120, 420, 540, 900
PICS = [115, 300, 360, 415, 480, 535, 640, 720, 800, 890]     # one before, three while gone, two back, four with presses
DURING, RETURNED, PRESSED = (1, 2, 3), (4, 5), (6, 7, 8, 9)
PRESSES = [(540, 0x4000), (550, 0), (580, 0x0080), (640, 0), (660, 0x0020), (720, 0), (740, 0x4000), (750, 0),
           (770, 0x0008), (780, 0)]      # Cross, Left, Right, Cross, Start
STICK = [(580, 0, 128), (640, 128, 128), (660, 255, 128), (720, 128, 128)]      # the left stick with the D-pad
# The same for a plain Wii Remote ("remote"), on its default mapping: Cross, Left, Right, Cross, Start
REMOTE_PRESSES = [(540, 550, '1'), (580, 640, 'Up'), (660, 720, 'Down'), (740, 750, '1'), (770, 780, 'Home')]
VARIANTS = ['digital', 'empty', 'replug']
CELLS = [('none', 'P'), ('none', 'N'), ('rest', 'N')] + [(v, k) for v in VARIANTS for k in 'PN']

PAD, SETS = '1', ''       # --pad, --set
TAP = ' PadType1=4 PadType3=1 PadType4=1 PadType5=1 PadType6=1'

MOVES = 0.2         # % of the pixels between two pictures of a cell: above, the picture moves
OTHER = 25.0        # % of the pixels against the run with no drop: above, another screen


def wsx(name, chain, scripts, secs, *opts):
    """Run a chain; its input scripts have to be in scripts/autoinput, only while it runs."""
    paths = {os.path.join(SCRIPTS, f): text for f, text in scripts.items()}
    try:
        for p, text in paths.items():
            with open(p, 'w', newline='\n') as f:
                f.write(text)
        with open(os.path.join(RUNS, name + '.chain.txt'), 'w', newline='\n') as f:
            f.write(chain)
        with open(os.path.join(RUNS, name + '.out'), 'w') as out:
            subprocess.run([tools.git_bash(), 'scripts/wsx.sh', 'chain', name, '.runs/%s.chain.txt' % name, '--secs', str(secs),
                            '--fast', '--nodump', '--env', 'XFB_RAM=1', *opts], cwd=REPO, stdout=out, stderr=subprocess.STDOUT)
    finally:
        for p in paths:
            if os.path.exists(p):
                os.remove(p)


def counters(run):
    """{game: {phase: {field: value}}} of the "padgone:" lines, and the "fatal:" lines"""
    games, fatal = {}, []
    with open(os.path.join(run, 'perf.log'), errors='replace') as f:
        for line in f:
            if line.startswith('padgone:'):
                d = dict(re.findall(r'(\w+)=(\S+)', line))
                games.setdefault(int(d['game']), {})[d['phase']] = {k: v if k in ('mode', 'phase', 'last') else int(v) for k, v in d.items()}
            elif line.startswith('fatal:'):
                fatal.append(line.strip())
    return games, fatal


# ---------------------------------------------------------------------------------------
# PadTest DX: the ROM's own view (its status block, saved at DUMPS) beside the counters
# ---------------------------------------------------------------------------------------
P_GONE, P_BACK, P_DUMPS, P_END = 300, 420, [290, 400, 600], 640
P_WANT = {      # the ID byte of the last read at each dump, and the IDs answered in the window
    'none': ([0x73, 0x73, 0x73], {'id73'}), 'rest': ([0x73, 0x73, 0x73], {'id73'}), 'digital': ([0x73, 0x41, 0x73], {'id41'}),
    'empty': ([0x73, 0xFF, 0x73], set()), 'replug': ([0x73, 0xFF, 0x73], set())}


# The same with a multitap on port 1: the slot that goes, the mode, the IDs of slots A..D at the second dump and that
# slot's ID at the third
T_WANT = [('1a', 'empty', [0xFF, 0x73, 0x73, 0x73], 0x73), ('1a', 'replug', [0xFF, 0x73, 0x73, 0x73], 0x73),
          ('1b', 'digital', [0x73, 0x41, 0x73, 0x73], 0x73), ('1b', 'empty', [0x73, 0xFF, 0x73, 0x73], 0x73)]


def padtest():
    name = 'hotplug_padtest'
    rom = os.path.join(RUNS, name + '.rom', 'Tests', 'PadTestDX')
    os.makedirs(rom, exist_ok=True)
    for f in ('padtest.bin', 'padtest.cue'):
        with open(os.path.join(tools.get('PADTEST'), 'build', f), 'rb') as a, open(os.path.join(rom, f), 'wb') as b:
            b.write(a.read())
    os.environ['WSX_EXTRA_ISOS'] = os.path.join(RUNS, name + '.rom')
    chain, scripts = 'CHAIN\n', {}
    for m in P_WANT:
        scripts['_hotplug_%s.txt' % m] = 'sweep 10 p1\npadgone 1 %d %d %s\n' % (P_GONE, P_BACK, m) + ''.join('dump %d\n' % v for v in P_DUMPS)
        chain += '%d sd:/wiistation/_hotplug_%s.txt %s\nsd:/wiistation/isos/Tests/PadTestDX\npadtest.cue\n' % (P_END, m, BASE)
    for pad, m, *_ in T_WANT:
        f = '_hotplug_%s_%s.txt' % (pad, m)
        scripts[f] = 'sweep 10 p1 p1b p1c p1d\npadgone %s %d %d %s\n' % (pad, P_GONE, P_BACK, m) + ''.join('dump %d\n' % v for v in P_DUMPS)
        chain += '%d sd:/wiistation/%s %s\nsd:/wiistation/isos/Tests/PadTestDX\npadtest.cue\n' % (P_END, f, BASE + TAP)
    wsx(name, chain, scripts, 320)
    run, bad = os.path.join(RUNS, name), 0
    games, fatal = counters(run)
    for g, (m, (ids, window)) in enumerate(P_WANT.items(), 1):
        seen, fails = [], []
        for k in range(len(P_DUMPS)):
            with open(os.path.join(run, 'vram_g%02d%s.bin' % (g, '_d%02d' % (k + 1) if k else '')), 'rb') as f:
                seen.append(dx.decode(f.read())['slots'][0][0])
        c = games.get(g, {})
        if [s['type'] for s in seen] != ids:
            fails.append('IDs %s, want %s' % (dx.hexs(s['type'] for s in seen), dx.hexs(ids)))
        if set(c) != {'before', 'during', 'after'}:
            fails.append('phases %s' % sorted(c))
        else:
            d, a = c['during'], c['after']
            if {k for k in ('id41', 'id73', 'id53') if d[k]} != window:
                fails.append('IDs answered in the window: %s' % {k: d[k] for k in ('id41', 'id73', 'id53')})
            if (d['none'] == d['polls'] > 0) != (not window):
                fails.append('%d of %d reads in the window unanswered' % (d['none'], d['polls']))
            if (d['pressed'] > 0) != (m == 'none') or not a['pressed']:
                fails.append('reads with a press: %d in the window, %d after' % (d['pressed'], a['pressed']))
            if (a['id41'] > 0) != (m == 'replug'):
                fails.append('41h %d times after the return' % a['id41'])
            print('%-8s ROM reads ID %s at vblanks %s; window: %d reads, %d unanswered, 41h %d, 73h %d, pressed %d; '
                  'after: 41h %d, 73h %d, 44h %d, pressed %d' % (m, dx.hexs(s['type'] for s in seen), P_DUMPS, d['polls'], d['none'], d['id41'],
                                                               d['id73'], d['pressed'], a['id41'], a['id73'], a['cfg44'], a['pressed']))
        bad += bool(fails)
        print('%-8s %s' % (m, 'PASS' if not fails else 'FAIL: ' + '; '.join(fails)))
    for g, (pad, m, ids, back) in enumerate(T_WANT, len(P_WANT) + 1):
        k = 'abcd'.index(pad[1])
        seen = []
        for d in ('_d02', '_d03'):
            with open(os.path.join(run, 'vram_g%02d%s.bin' % (g, d)), 'rb') as f:
                seen.append([s['type'] for s in dx.decode(f.read())['slots'][0]])
        d = games.get(g, {}).get('during', {'polls': 0, 'none': 0, 'id41': 0})
        ok = seen[0] == ids and seen[1][k] == back and d['polls'] > 0 and d['none'] == (0 if m == 'digital' else d['polls'])
        bad += not ok
        print('multitap %s %-8s %s: ROM reads slots A..D %s, back %s; window: %d reads of the slot, %d unanswered, 41h %d' % (
            pad, m, 'PASS' if ok else 'FAIL', dx.hexs(seen[0]), dx.hexs(seen[1]), d['polls'], d['none'], d['id41']))
    total = len(P_WANT) + len(T_WANT)
    print('padtest: %d/%d PASS%s' % (total - bad, total, ' '.join([''] + fatal)))
    return bad != 0 or bool(fatal)


# ---------------------------------------------------------------------------------------
# Games
# ---------------------------------------------------------------------------------------
def run_name(state):
    return 'hotplug_' + state + ('' if PAD == '1' else '_p' + PAD)


def pad_line(line):
    """an input script's line for PAD: the script names a pad "p2", "p1b"; port 1's own has no name"""
    return line if PAD in ('1', '1a') else 'p%s %s' % (PAD, line)


def run_state(state):
    with open(os.path.join(tools.get('GAME_LIBRARY'), 'states', state + '.txt'), errors='replace') as f:
        info = dict(re.findall(r'^# (folder|cue|vblank): (.*?)\s*$', f.read(), re.M))
    s = int(info['vblank'])
    sets = BASE + (TAP if len(PAD) > 1 else ' PadType2=1' if PAD == '2' else '') + SETS
    others = {'1': '', '2': 'p2 1 0000\n'}.get(PAD, 'p1b 1 0000\np1c 1 0000\np1d 1 0000\n')
    chain, scripts = 'CHAIN\n', {}
    for m, k in CELLS:
        text = '1 0000\n' + others + 'padgone %s %d %d %s\n' % (PAD, s + GONE, s + BACK, m) + ''.join('xfb %d\n' % (s + v) for v in PICS)
        if k == 'P':
            text += ''.join(pad_line('%d %04x\n' % (s + v, b)) for v, b in PRESSES)
            if PAD in ('1', '1a'):
                text += ''.join('stick %d %d %d\n' % (s + v, x, y) for v, x, y in STICK)
        f = '_%s_%s_%s.txt' % (run_name(state), m, k)
        scripts[f] = text
        chain += '%d sd:/wiistation/%s %s State=%s\n%s\n%s\n' % (END, f, sets, state, info['folder'], info['cue'])
    wsx(run_name(state), chain, scripts, 60 + 30 * len(CELLS))


def remote_state(state):
    """Cells of one boot: the remote stays, or its connection drops at GONE and is made again at BACK. No line of the
    input script may name port 1: a port that a script plays never goes empty. "padgone ... none" only counts."""
    with open(os.path.join(tools.get('GAME_LIBRARY'), 'states', state + '.txt'), errors='replace') as f:
        info = dict(re.findall(r'^# (folder|cue|vblank): (.*?)\s*$', f.read(), re.M))
    s = int(info['vblank']) // 5 * 5      # "vbltick 5" lines time the remote
    chain, scripts, remote = 'CHAIN\n', {}, ['wait_connected timeout=300']
    for g, (m, k) in enumerate(CELLS, 1):
        f = '_%s_%s_%s.txt' % (run_name(state), m, k)
        scripts[f] = 'vbltick 5\npadgone 1 %d %d none\n' % (s + GONE, s + BACK) + ''.join('xfb %d\n' % (s + v) for v in PICS)
        chain += '%d sd:/wiistation/%s %s State=%s\n%s\n%s\n' % (
            END, f, BASE.replace('PadType1=1', 'PadType1=2 PadAssign1=0') + SETS, state, info['folder'], info['cue'])
        todo = [(v, 'connection remote=1') for v in (GONE, BACK) if m == 'remote']
        for v, up, b in REMOTE_PRESSES if k == 'P' else []:
            todo += [(v, 'hold %s remote=1' % b), (up, 'release %s remote=1' % b)]
        for v, cmd in sorted(todo):
            remote += ['wait_line "pts game=%d vbl=%d " timeout=300' % (g, s + v), cmd]
    name, prof = run_name(state), 'hotplug_%d' % os.getpid()
    script = os.path.join(RUNS, name + '.remotes.txt')
    with open(script, 'w', newline='\n') as f:
        f.write('\n'.join(remote) + '\n')
    # As in padtest_dx.sh: the tool needs the profile before Dolphin starts, so this run makes its own
    os.environ.update(WSX_STATES_ONLY=state, WSX_PROFILE=prof)
    path = os.path.join(REPO, '.profiles', prof)
    subprocess.run([tools.git_bash(), 'scripts/profile.sh', 'new', prof], cwd=REPO, check=True, stdout=subprocess.DEVNULL)
    fake = None
    try:
        with open(os.path.join(RUNS, name + '.fw.out'), 'w') as out, open(os.path.join(RUNS, name + '.fw.err'), 'w') as err:
            fake = subprocess.Popen([sys.executable, tools.get('FAKE_WIIMOTE'), '--profile', path, '--remotes', '1',
                                     '--log', os.path.join(path, 'Logs', 'dolphin.log'), '--script', script, '--stay'], stdout=out, stderr=err)
        time.sleep(2)
        with open(os.path.join(RUNS, name + '.fw.out')) as f:
            sets = re.findall(r'^\w+\.\w+\.\w+=.*$', f.read(), re.M)
        os.environ['DOLPHIN_ARGS'] = ' '.join('-C ' + x for x in sets)
        wsx(name, chain, scripts, 60 + 35 * len(CELLS))
    finally:
        if fake:
            fake.kill()
            fake.wait()
        shutil.rmtree(path, ignore_errors=True)      # not "profile.sh rm": that keeps the profile's save states
    with open(os.path.join(RUNS, name + '.fw.err')) as f:
        print(f.read()[:300], end='')


def picture(path):
    with open(path, 'rb') as f:
        b = f.read()
    w, h = struct.unpack('>II', b[:8])
    return np.frombuffer(b[8:8 + w * h * 2], dtype=np.uint8)[::2].reshape(h, w).astype(np.int16)    # brightness only


def differ(a, b):
    """% of the pixels that are not the same"""
    return 100.0 if a.shape != b.shape else 100.0 * float(np.mean(np.abs(a - b) > 16))


def judge_state(state, sheet):
    run = os.path.join(RUNS, run_name(state))
    games, fatal = counters(run)
    with open(os.path.join(run, 'perf.log'), errors='replace') as f:
        end = dict((int(g), r) for g, r in re.findall(r'^state: game=(\d+) ram=(\w+)', f.read(), re.M))
    cell = {c: i for i, c in enumerate(CELLS, 1)}
    ends = {c: end.get(g) for c, g in cell.items()}
    pics, sigs = {}, {}
    for c, g in cell.items():
        files = [os.path.join(run, 'xfb_%02d.bin' % ((g - 1) * len(PICS) + k + 1)) for k in range(len(PICS))]
        if set(games.get(g, {})) == {'before', 'during', 'after'} and all(map(os.path.exists, files)):
            pics[c] = [picture(p) for p in files]
            sigs[c] = abcmp.load_vsig(os.path.join(run, 'vsig_%02d.bin' % g))   # a row: RAM hash first, the vblank last (VSG7)
    if sheet and pics:
        rows = [np.hstack([p[::2, ::2] for p in pics[c]]) for c in CELLS if c in pics and len({p.shape for p in pics[c]}) == 1]
        w = min(r.shape[1] for r in rows)
        Image.fromarray(np.vstack([r[:, :w] for r in rows]).clip(0, 255).astype(np.uint8)).save(run + '.png')
    bp, bn, rest = ('none', 'P'), ('none', 'N'), ('rest', 'N')
    if bp not in pics or bn not in pics:
        print('%-15s NO-RESULTS: the runs with no drop did not finish %s' % (state, ' '.join(fatal)))
        return 2
    moves = lambda c, ks: max(differ(pics[c][a], pics[c][b]) for a, b in zip(ks, ks[1:]))
    works = ends[bp] != ends[bn]
    after = games[cell[bp]]['after']
    print('%-15s no drop: ID %s, picture moves %.1f%%, presses %s, %d presents in %d vblanks after%s' % (
        state, after['last'], moves(bn, DURING), 'act' if works else 'DO NOTHING', after['presents'], after['vblanks'],
        '' if rest not in cell else '; at rest instead of gone: ' + (
            'the same RAM' if rest in pics and ends[rest] == ends[bn] else 'NOT THE SAME RAM')))
    for v in VARIANTS:
        p, n = (v, 'P'), (v, 'N')
        if p not in pics or n not in pics:
            print('%-15s %-8s hang/crash: no end of the game in the log %s' % (state, v, ' '.join(fatal)))
            continue
        b, d, a = (games[cell[p]][x] for x in ('before', 'during', 'after'))
        tags = []
        if not a['presents'] and after['presents']:
            tags.append('hang/crash')
        first = next((x[-1] for x, y in zip(sigs[n], sigs[bn]) if x[0] != y[0]), None)
        away = [differ(x, y) for x, y in zip(pics[n], pics[bn])]
        still = lambda ks: moves(n, ks) <= MOVES < moves(bn, ks)
        if still(DURING) or max(away[k] for k in DURING) > OTHER:
            tags.append('pauses')
            # its last picture is the one of the pause, if a menu's blinking is all that changed in it
            waits = differ(pics[n][DURING[-1]], pics[n][-1]) < differ(pics[bn][DURING[-1]], pics[bn][-1]) / 2
            if waits or still(PRESSED) or away[PRESSED[-1]] > OTHER:
                tags.append('until input' if moves(p, PRESSED) > MOVES else 'for good')
            else:
                tags.append('goes on')
        if after['last'] == '73' and a['last'] != '73':
            tags.append('analog-lost')
        if not a['polls'] or (works and ends[p] == ends[n]):
            tags.append('input-lost')
        print('%-15s %-8s %-24s ID %s > %s > %s, 43h/44h after %d/%d, reads %d of %d unanswered, noticed %s, picture away %.0f%% gone, '
              '%.0f%% back, moves %.1f%%/%.1f%%, presents %d/%d, presses read %d, act %s' % (
                  state, v, ', '.join(tags) or 'ok', b['last'], d['last'], a['last'], a['cfg43'], a['cfg44'], d['none'], d['polls'],
                  'never' if first is None else 'after %d vblanks' % (first - GONE), max(away[k] for k in DURING), away[-1],
                  moves(n, DURING), moves(n, PRESSED), d['presents'], a['presents'], a['pressed'],
                  ('yes' if ends[p] != ends[n] else 'NO') if works else 'unknown'))
    for f in fatal:
        print('%-15s %s' % (state, f))
    return 1 if fatal else 0


def main():
    global PAD, SETS, END, VARIANTS, CELLS
    a = [x for x in sys.argv[1:] if x != '--pictures']
    for opt in ('--pad', '--set'):
        if opt in a[:-1]:
            i = a.index(opt)
            PAD, SETS = (a[i + 1], SETS) if opt == '--pad' else (PAD, ' ' + a[i + 1].replace(',', ' '))
            del a[i:i + 2]
    if '--end' in a[:-1]:
        i = a.index('--end')
        END = int(a[i + 1])
        del a[i:i + 2]
    if not re.fullmatch('[12]|1[a-d]', PAD):
        print('--pad %s: 1, 2 or 1a..1d' % PAD)
        return 2
    if a == ['padtest']:
        return padtest()
    if len(a) < 2 or a[0] not in ('run', 'judge', 'remote', 'judge-remote'):
        print(__doc__)
        return 0 if a[:1] in (['-h'], ['--help']) else 2
    rc = 0
    if 'remote' in a[0]:
        PAD, VARIANTS = 'remote', ['remote']      # PAD: the runs' names
        CELLS = [(v, k) for v in ('none', 'remote') for k in 'PN']
    for state in a[1:]:
        if a[0] in ('run', 'remote'):
            (run_state if a[0] == 'run' else remote_state)(state)
        rc |= judge_state(state, '--pictures' in sys.argv)
    return rc


if __name__ == '__main__':
    sys.exit(main())
