#!/usr/bin/env python3
"""bios_intro.py RUN [--ref RUN] [--check] [--min-speed S] [--max-len-diff V] [--max-xfb-diff D] -- the real BIOS's intro, per game.

A chain from scripts/make_bios_intro_chain.py boots every game through the real BIOS (BootThruBios=1). Its debug DOL
(PERF_PROF; preset light or deeper, which keep cds_NN.bin) prints perf.log "boot:" per game: the guest's first read of
SYSTEM.CNF (cnf_vbl: the shell's logos are over, the kernel boots the disc) and of the executable (exe_vbl, its last
in-order sector at exe_end_vbl: the hand-off to the game's own code). The intro is vblanks 1..cnf_vbl, the load
cnf_vbl..exe_end_vbl. Per game, over vblanks 1..exe_end_vbl:

  intro, load   vblanks of each (against --ref: the same game number of a reference run, e.g. Dolphin or the card)
  pres          frames presented in the intro (vtl_NN.bin); fewer than the reference = skipped frames
  spd_min       the slowest second (60 vblanks) of emulated time against wall time (vtl_NN.bin; 1.00 = full speed)
  slow          vblanks over 1.05 vblank times (17.5 ms; PAL 21 ms) with no frame-limiter wait (the stutters a person sees)
  dry, dry_ms   the audio output's dry runs that started in the window (perf.log "dryev:"; AESND repeats its last
                buffer while dry: the repeated sound) and their length; `top` names the phase that took most of the
                slowest vblank before each: core (running the game), comp (Lightrec compiling), gpu, spu, cd (disc
                image I/O), sdr/sdw (SD reads/writes), pres (presenting), sched
  xfb           the TV pictures of scripts/autoinput/bios_intro.txt ("xfb <vblank>" lines, K a game): with --ref, the
                largest mean |Y difference| (0-255) against the reference's same picture; without, the share of the
                most common colour (1.00 = one flat colour). Each picture is a synchronous 614 KiB SD write on a Wii,
                so the XFB_SHADOW vblanks from each picture on are left out of spd_min, slow and dry.

--check: exit 1 and print "CHECK game N: why" lines when a game's spd_min is under --min-speed (0.95), it had a dry run
in the window, it has no "boot:" line, or with --ref its intro or load differs by more than --max-len-diff vblanks (30),
its presents by more than 5%, or a picture by more than --max-xfb-diff (24). run_verdict.py runs it for a chain with a
`# verdict: bios_intro` line. Exit 2: no perf.log. Needs numpy for the pictures only.
"""
import argparse
import glob
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from chain_table import results_log, sections  # noqa: E402
from vtl_view import load as vtl_load  # noqa: E402

VBL_MS = 1000 / 59.94
BOOT = re.compile(r'^boot: cnf=(-?\d+) exe=(-?\d+) cnf_vbl=(\d+) exe_vbl=(\d+) exe_end_vbl=(\d+) exe_sectors=(\d+)', re.M)
DRY = re.compile(r'^dryev: vbl=(\d+) at=\d+ms dur=(\d+)ms .*?\| top (.*)$', re.M)
PHASES = ('sched', 'jit', 'post', 'comp', 'gpu', 'spu', 'cd', 'sdr', 'sdw', 'pres')
NAMES = {'jit': 'core'}
XFB_SHADOW = 30   # vblanks after an xfb picture left out of spd_min, slow and dry


def xfb_y(path):
    b = open(path, 'rb').read()
    w, h = struct.unpack('>II', b[:8])
    import numpy as np
    px = np.frombuffer(b[8:8 + w * h * 2], dtype=np.uint8).reshape(h, w // 2, 4)
    return px[..., [0, 2]].reshape(h, w).astype(np.int16)


def flat(y):
    import numpy as np
    return float(np.bincount((y // 16).ravel()).max()) / y.size


def xfb_vbls(run):
    """the vblanks of the "xfb" lines of a game's input script (the chain's scripts all use bios_intro.txt)"""
    try:
        chain = open(os.path.join(run, 'chain.txt'), encoding='utf-8', errors='replace').read()
    except OSError:
        return []
    scripts = set(re.findall(r'(?m)^\d+\s+sd:/wiistation/(\S+\.txt)', chain))
    here = os.path.dirname(os.path.abspath(__file__))
    best = []
    for s in scripts:
        p = os.path.join(here, 'autoinput', s)
        if os.path.isfile(p):
            v = [int(l.split()[1]) for l in open(p, encoding='utf-8', errors='replace') if re.match(r'xfb \d+', l)]
            best = v if len(v) > len(best) else best
    return best


def near_xfb(vbl, xv):
    """the picture's 614 KiB write to SD stalls the Wii at that vblank: not the intro's own stutter"""
    return any(x <= vbl <= x + XFB_SHADOW for x in xv)


def game_rows(run):
    log = results_log(run)
    if not os.path.isfile(log):
        return None
    xv = xfb_vbls(run)
    k = len(xv)
    rows = []
    for m, text in sections(open(log, 'rb').read()):
        n = int(m['n'])
        r = {'n': n, 'rom': m['rom'], 'boot': None}
        b = BOOT.findall(text)
        if b:
            cnf, exe, cv, ev, eev, es = map(int, b[-1])
            r['boot'] = (cv, ev, eev, es)
        end = r['boot'][2] if r['boot'] and r['boot'][2] else int(m['vblanks'])
        vbl_ms = 20.0 if re.search(r'(?m)^wall: .* pal=1', text) else VBL_MS   # a PAL game's vblank is 1/50 s
        cnf_v = r['boot'][0] if r['boot'] and r['boot'][0] else end
        vtl = os.path.join(run, 'vtl_%02d.bin' % n)
        if os.path.isfile(vtl):
            v = vtl_load(vtl)[:end]
            walls = [x[0] for x in v]
            win = [sum(walls[i:i + 60]) for i in range(0, max(1, len(walls) - 59))
                   if not any(near_xfb(j + 1, xv) for j in range(i, i + 60))]
            r['spd_min'] = min(60 * vbl_ms / w for w in win if w > 0) if win and any(win) else None
            r['spd_mean'] = len(walls) * vbl_ms / sum(walls) if sum(walls) else None
            r['slow'] = sum(1 for i, x in enumerate(v) if x[0] > vbl_ms * 1.05 and x[3] == 0 and not near_xfb(i + 1, xv))
            r['pres'] = sum(x[5] for x in v[:cnf_v])
        dry = [(int(a), int(d), t) for a, d, t in DRY.findall(text) if 1 <= int(a) <= end and not near_xfb(int(a), xv)]
        r['dry'] = len(dry)
        r['dry_ms'] = sum(d for _, d, _ in dry)
        tops = {}
        for _, _, t in dry:
            f = dict((kk, int(vv)) for kk, vv in re.findall(r'(\w+)=(\d+)', t) if kk in PHASES)
            if f:
                p = max(f, key=f.get)
                tops[NAMES.get(p, p)] = tops.get(NAMES.get(p, p), 0) + 1
        r['top'] = ','.join('%s%d' % (p, c) for p, c in sorted(tops.items(), key=lambda x: -x[1]))
        r['xfb'] = [os.path.join(run, 'xfb_%02d.bin' % ((n - 1) * k + i + 1)) for i in range(k)]
        rows.append(r)
    return rows


def main():
    ap = argparse.ArgumentParser(add_help=True, description=__doc__.split('\n')[0])
    ap.add_argument('run')
    ap.add_argument('--ref')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--min-speed', type=float, default=0.95)
    ap.add_argument('--max-len-diff', type=int, default=30)
    ap.add_argument('--max-xfb-diff', type=float, default=24)
    a = ap.parse_args()
    rows = game_rows(a.run)
    if rows is None:
        print('NO-RESULTS: no perf.log in %s' % a.run)
        return 2
    ref = {r['n']: r for r in (game_rows(a.ref) or [])} if a.ref else {}
    checks = []
    print('%-3s %-32s %5s %5s %5s %7s %8s %5s %4s %6s %-14s %s' % (
        'n', 'game', 'intro', 'load', 'pres', 'spd_min', 'spd_mean', 'slow', 'dry', 'dry_ms', 'top', 'xfb'))
    for r in rows:
        n, name = r['n'], os.path.basename(r['rom'].replace('\\', '/'))[:32]
        f = ref.get(n)
        why = []
        if not r['boot'] or not r['boot'][0]:
            why.append('no "boot:" line with a SYSTEM.CNF read (not a BIOS boot, or a DOL without the probe)')
            intro = load = '-'
        else:
            cv, ev, eev, _ = r['boot']
            intro, load = cv, eev - cv
            if f and f['boot'] and f['boot'][0]:
                fi, fl = f['boot'][0], f['boot'][2] - f['boot'][0]
                intro, load = '%d%+d' % (cv, cv - fi), '%d%+d' % (eev - cv, eev - cv - fl)
                if abs(cv - fi) > a.max_len_diff or abs((eev - cv) - fl) > a.max_len_diff:
                    why.append('intro/load %d/%d vblanks, reference %d/%d' % (cv, eev - cv, fi, fl))
        pres = r.get('pres')
        ptxt = '-' if pres is None else str(pres)
        if f and pres is not None and f.get('pres'):
            ptxt = '%d%+d' % (pres, pres - f['pres'])
            if abs(pres - f['pres']) > 0.05 * f['pres']:
                why.append('%d frames presented in the intro, reference %d' % (pres, f['pres']))
        if r.get('spd_min') is not None and r['spd_min'] < a.min_speed:
            why.append('slowest second of the intro %.2fx' % r['spd_min'])
        if r['dry']:
            why.append('%d audio dry run(s), %d ms (%s)' % (r['dry'], r['dry_ms'], r['top']))
        pics = []
        for i, p in enumerate(r['xfb']):
            if not os.path.isfile(p) or os.path.getsize(p) < 16:
                pics.append(None)
                continue
            y = xfb_y(p)
            q = f and i < len(f['xfb']) and os.path.isfile(f['xfb'][i]) and os.path.getsize(f['xfb'][i]) >= 16 and xfb_y(f['xfb'][i])
            if q is not None and q is not False and q.shape == y.shape:
                pics.append(float(abs(y - q).mean()))
            else:
                pics.append(None if f else flat(y))
        known = [x for x in pics if x is not None]
        if f and known and max(known) > a.max_xfb_diff:
            why.append('TV picture %d differs from the reference by %.0f' % (pics.index(max(known)) + 1, max(known)))
        xtxt = ' '.join('-' if x is None else ('%.0f' % x if f else '%.2f' % x) for x in pics)
        fmt = lambda v, s='%.2f': '-' if v is None else s % v
        print('%-3d %-32s %5s %5s %5s %7s %8s %5s %4d %6d %-14s %s' % (
            n, name, intro, load, ptxt, fmt(r.get('spd_min')), fmt(r.get('spd_mean')), fmt(r.get('slow'), '%d'),
            r['dry'], r['dry_ms'], r['top'] or '-', xtxt))
        checks += ['CHECK game %d %s: %s' % (n, name, w) for w in why]
    for c in checks:
        print(c)
    return 1 if (a.check and checks) else 0


if __name__ == '__main__':
    sys.exit(main())
