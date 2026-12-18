#!/usr/bin/env python3
"""play_logs.py FOLDER [--slow-ms MS] [--top N] [--selftest]

Reads the play build's logs (WiiSXRX_play.dol, Docs/guide/DEBUG_PLAY.md) and prints one block per
game session: which game, when and how long, the settings, the speed of each stretch played
between visits to the menu, the slowest stretches by vblank, and how it ended (a crash or
hang HBC kept, a fatal stop, or no end line at all).

FOLDER is a copy of sd:/wiistation/debuglogs/ (or .runs/NAME/debuglogs/ after a Dolphin run):
  play_<boot>.log          one per boot: sessions, settings, perf reports, events (src/wii/play_log.c);
                           <boot> = "20261217-101500" (or "boot000001" with no clock), next parts
                           play_<boot>_2.log ...; an older play build's play_old.log, play.log come first
  vtl_<session>.bin        per-vblank timelines (scripts/vtl_view.py reads one in detail)
  hb_<boot>.log            the heartbeat of that boot: what the console was doing every 2 s
                           (an older build's hb_old.log, hb.log)

Columns: speed = emulated vblanks against the game's rate (1.00x = full speed); load = the
share of the time the emulator worked (the rest the frame limiter waited; 100% = it could not
keep up); psx/gpu/spu = shares of the time (scripts/chain_table.py names them all).
Standard library only.
"""
import datetime
import itertools
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cliutil import parse_opts, req_float, req_int  # noqa: E402
from chain_table import parse_block  # noqa: E402
from result_files import dated_logs  # noqa: E402
import vtl_view  # noqa: E402

KINDS = {0: 'exception', 1: 'fatal stop', 2: 'hang', 3: 'assert', 4: 'abort', 5: 'stack overrun'}
EXC = {2: 'machine check', 3: 'DSI (bad data address)', 4: 'ISI (bad code address)', 6: 'alignment',
       7: 'program', 8: 'FPU unavailable', 0x0f: 'performance monitor'}
KEYS = ('Core', 'gpuPlugin', 'SoftGpuMode', 'GxColor', 'GxTexMin', 'SkipFrames', 'FrameRate', 'CpuTiming', 'GpuTiming', 'SoundDriver', 'LockedCache',
        'VideoMode', 'TVMode')
ATTR = re.compile(r'(\w+)=(\S+)')
# Session events (perf_prof.c; references/probes.md "Session events"): the two rings, printed and emptied at
# each perf report, and the one-off lines. Each carries vblanks: the 1-based record in the session's vtl file.
EVENTS = ('adrop: ', 'cdslow: ', 'ctl: ', 'disc: ', 'sstate: ', 'mcd: ')
RING = re.compile(r'^(adrop|cdslow): n=(\d+) lost=(\d+) max_ms=(\d+) min_ms=(\d+) \|(.*)$')


def when(s):
    try:
        return datetime.datetime.strptime(s.replace('T', ' '), '%Y-%m-%d %H:%M:%S')
    except ValueError:
        return None


def attrs(line):
    """key=value pairs of a marker line; file= takes the rest of the line (names have spaces)"""
    head, _, file = line.partition(' file=')
    d = dict(ATTR.findall(head.replace(' at=', ' at=', 1)))
    m = re.search(r' at=(\S+ \S+)', head)
    if m:
        d['at'] = m.group(1)
    if file:
        d['file'] = file.rsplit(' ===', 1)[0]
    return d


def log_files(folder, name):
    """[(boot, path)] of NAME ('play' or 'hb') in time order: an older play build's NAME_old.log and NAME.log
    (boot None), then each boot's NAME_<boot>.log and its parts (result_files.dated_logs)"""
    out = [(None, os.path.join(folder, f)) for f in (name + '_old.log', name + '.log')
           if os.path.isfile(os.path.join(folder, f))]
    for boot, parts in dated_logs(os.listdir(folder), name):
        out += [(boot, os.path.join(folder, p)) for p in parts]
    return out


def read_lines(folder, name):
    """[(boot, line)] of every NAME log, in time order"""
    return [(boot, ln) for boot, p in log_files(folder, name)
            for ln in open(p, encoding='utf-8', errors='replace').read().splitlines()]


def sessions(lines):
    """[session dict] of [(boot, line)]; crash lines go to the last session before them that has no end line"""
    res, cur, seg, block, crashes = [], None, None, None, set()
    for boot, ln in lines:
        if ln.startswith('=== play session ') and ' start ' in ln:
            cur = dict(id=ln.split()[3], start=attrs(ln), segs=[], settings=[], fatal=[], crash=[],
                       end=None, sets=[], last_time=None, events=[], boot=boot)
            res.append(cur)
            seg = block = None
            continue
        if ln.startswith('crash: '):
            d = dict(ATTR.findall(ln))
            reason = ln.split(' reason=', 1)[1].split(' frames=')[0] if ' reason=' in ln else ''
            if d.get('check') not in crashes:
                crashes.add(d.get('check'))
                owner = next((s for s in reversed(res) if not s['end']), None)
                if owner:
                    owner['crash'].append((d, reason))
                else:
                    print(f"crash kept by HBC from before these logs: {d.get('kind')} pc={d.get('pc')} {reason}")
            continue
        if cur is None:
            continue
        if ln.startswith('=== play session ') and ' end ' in ln:
            cur['end'] = attrs(ln)
            cur = seg = block = None
        elif ln.startswith('settings: '):
            cur['settings'].append(ln[10:])
        elif ln.startswith('play: go '):
            seg = dict(go=attrs(ln.split(' set:')[0]), block=None)
            cur['segs'].append(seg)
            cur['sets'].append(dict(ATTR.findall(ln.split(' set:', 1)[1])) if ' set:' in ln else {})
        elif ln.startswith('play: menu '):
            seg = None
        elif ln.startswith('--- perf'):
            block = []
            if seg is not None:
                seg['block'] = block   # running totals since this stretch began: the last wins
        elif ln.startswith('fatal: '):
            cur['fatal'].append(ln[7:])
        elif ln.startswith('time: '):
            cur['last_time'] = ln[6:]
        elif ln.startswith(EVENTS):
            cur['events'].append(ln)   # rings since the last report and one-off events: every one counts
        elif block is not None:
            block.append(ln)
    return res


def heartbeats(folder):
    """[(boot, datetime, line)] for every hb/ph line, from the boot time in each header"""
    out, t0 = [], None
    for boot, ln in read_lines(folder, 'hb'):
        m = re.search(r'boot at=(\S+ \S+)', ln)
        if m:
            t0 = when(m.group(1))
            continue
        m = re.match(r'(hb|ph)\s+([\d.]+) (.*)', ln)
        if m and t0:
            out.append((boot, t0 + datetime.timedelta(seconds=float(m.group(2))), ln))
    return out


def stretch(seg):
    b = parse_block(seg['block'] or [])
    w = b.get('wall', {})
    wall, vbl = w.get('wall_us', 0) / 1e6, w.get('vblanks', 0)
    if not wall:
        return None
    pct = lambda us: 100.0 * us / (wall * 1e6)
    g = lambda line, key: b.get(line, {}).get(key, 0)
    rate = 50.0 if w.get('pal') else 59.94
    return dict(wall=wall, vbl=vbl, speed=vbl / rate / wall, load=pct(wall * 1e6 - g('inside', 'limit_us')),
                psx=pct(g('slicecost', 'jit_us') - g('inside', 'hw_us')), gpu=pct(g('inside', 'hw_gpu_us')),
                spu=pct(g('inside', 'spu_us')), mdec=pct(g('texk', 'mdec_us')), cd=pct(g('cd', 'total_us')))


def hms(s):
    s = int(s)
    return f"{s // 3600}:{s // 60 % 60:02d}:{s % 60:02d}"


def rings(events):
    """{'adrop'|'cdslow': dict(n, lost, max, min, items=[(vbl, a, b)])} summed over every report"""
    out = {}
    for ln in events:
        m = RING.match(ln)
        if not m:
            continue
        r = out.setdefault(m.group(1), dict(n=0, lost=0, max=0, min=int(m.group(5)), items=[]))
        r['n'] += int(m.group(2))
        r['lost'] += int(m.group(3))
        r['max'] = max(r['max'], int(m.group(4)))
        for it in m.group(6).split():
            p = it.split(':')
            if len(p) == 3 and p[0].isdigit() and p[1].isdigit():
                r['items'].append((int(p[0]), int(p[1]), p[2]))
    return out


def counters(segs, wall_s):
    """The CPU and GP counter lines of a session (pmc and play builds): each stretch's last perf block
    holds its totals (perf_reset zeroes them at a stretch's start), so the session is their sum."""
    out, pmc, gp, sets = [], [0, 0, 0, 0], dict(clks=0, idle=0, held=0, xfbusy=0, wait_us=0), set()
    seen_pmc = seen_gp = False
    for g in segs:
        b = parse_block(g['block'] or [])
        if 'pmc' in b:
            seen_pmc = True
            sets.add(b['pmc'].get('set', 0))
            for k in range(4):
                pmc[k] += b['pmc'].get(f'pmc{k + 1}', 0)
        if 'gputil' in b:
            seen_gp = True
            for k in gp:
                gp[k] += b['gputil'].get(k, 0)
    if seen_pmc:
        cyc, ins, lmiss, mis = pmc
        if sets == {1}:   # perf_prof.c pmc_sets[1] "stall": cycles, instructions, L1 load-miss cycles, mispredicts
            ipc = f"IPC {ins / cyc:.2f}" if cyc and ins else "IPC n/a (no instruction count: Dolphin counts cycles only)"
            out.append(f"  cpu (pmc set 1, the emulation thread): {cyc / 1e9:.1f} G cycles, {ipc},"
                       f" L1 load-miss cycles {100.0 * lmiss / cyc if cyc else 0:.0f}% of the cycles,"
                       f" {mis} mispredicted branches"
                       + (f" ({1000.0 * mis / ins:.1f} a 1000 instructions)" if ins else ""))
        else:
            out.append(f"  cpu (pmc set {'/'.join(str(s) for s in sorted(sets))}): pmc1={cyc} pmc2={ins}"
                       f" pmc3={lmiss} pmc4={mis} (perf_prof.c pmc_sets)")
    if seen_gp:
        wait = 100.0 * gp['wait_us'] / (wall_s * 1e6) if wall_s else 0
        if gp['clks']:
            util = 1000 - min(gp['idle'], gp['clks']) * 1000 // gp['clks']
            # perf_gputil_report's verdict, from the summed counts
            v = ('gp' if wait > 50 else 'gp-sat') if util >= 950 else 'cpu' if util < 500 else 'mid'
            out.append(f"  gp: busy {util / 10:.0f}%, held by TEV/texture {100.0 * gp['held'] / gp['clks']:.0f}%,"
                       f" xf {100.0 * gp['xfbusy'] / gp['clks']:.0f}%; the CPU waited for it {wait:.0f}% of the wall:"
                       f" verdict {v}")
        else:
            out.append(f"  gp: counters read 0 (Dolphin): verdict n/a; the CPU waited for it {wait:.0f}% of the wall")
    return out


def events(evs, vt):
    """The session events: audio dropouts, slow CD reads, then the one-off lines, each at its time played"""
    pre = list(itertools.accumulate((v[0] for v in vt), initial=0)) if vt else None
    at = lambda vbl: f"{hms(pre[min(max(vbl - 1, 0), len(pre) - 1)] / 1000)} " if pre else ""
    rg = rings(evs)
    for name, what, unit, legend in (
            ('adrop', 'audio dropouts', 'ms',
             "h = the output ran dry (the emulation fell behind), g = the XA stream ran empty"),
            ('cdslow', 'slow CD image reads', 'sector:ms', None)):
        r = rg.get(name)
        if not r:
            continue   # a build without the ring
        if not r['n']:
            print(f"  {what} (from {r['min']} ms): none")
            continue
        print(f"  {what} (from {r['min']} ms): {r['n']}, the worst {r['max']} ms"
              + (f"; {r['lost']} not listed (more than 16 between two reports)" if r['lost'] else "")
              + f". vblank (time played) {unit}" + (f"; {legend}" if legend else ""))
        fmt = (lambda v, a, b: f"{v} ({at(v).strip() or '-'}) {a}{b}") if name == 'adrop' \
            else (lambda v, a, b: f"{v} ({at(v).strip() or '-'}) {a}:{b}")
        its = r['items']
        for k in range(0, len(its), 6):
            print("    " + "   ".join(fmt(*it) for it in its[k:k + 6]))
    one = [ln for ln in evs if not RING.match(ln)]
    if one:
        print(f"  events ({len(one)}): controllers (ctl), disc swaps, save states, memory card writes (mcd)")
        for ln in one:
            m = re.search(r' vbl=(\d+)', ln)
            print(f"    {at(int(m.group(1))) if m else ''}{ln}")


def report(folder, slow, top):
    ses = sessions(read_lines(folder, 'play'))
    if not ses:
        print(f"{folder}: no sessions in the play logs (play_<boot>.log, play.log)")
        return
    hbs = heartbeats(folder)
    for i, s in enumerate(ses):
        st = s['start']
        t0 = when(st.get('at', ''))
        t1 = when(s['end']['at']) if s['end'] else when(s['last_time'] or '')
        print(f"session {s['id']}  {st.get('game', '-')}  {os.path.basename(st.get('file', '-'))}")
        print(f"  build {st.get('build', '?')}  started {st.get('at', '?')}"
              + (f", {hms((t1 - t0).total_seconds())} to its end" if t0 and t1 else ''))
        sets = s['sets'][0] if s['sets'] else {}
        if s['settings'] or sets:
            print(f"  settings: {', '.join(s['settings']) or '-'}; "
                  + ' '.join(f"{k}={sets[k]}" for k in KEYS if k in sets))
        for a, b in zip(s['sets'], s['sets'][1:]):
            ch = [f"{k} {a[k]}->{b[k]}" for k in b if k in a and a[k] != b[k]]
            if ch:
                print(f"  changed in the menu: {', '.join(ch)}")
        rows = [r for r in (stretch(g) for g in s['segs']) if r]
        if rows:
            wall = sum(r['wall'] for r in rows)
            vbl = sum(r['vbl'] for r in rows)
            avg = lambda k: sum(r[k] * r['wall'] for r in rows) / wall
            print(f"  played {hms(wall)} in {len(s['segs'])} stretch(es), {vbl} vblanks: speed {avg('speed'):.2f}x,"
                  f" load {avg('load'):.0f}% (psx {avg('psx'):.0f}, gpu {avg('gpu'):.0f}, spu {avg('spu'):.0f},"
                  f" mdec {avg('mdec'):.0f}, cd {avg('cd'):.0f})")
            if len(rows) > 1:
                for k, (g, r) in enumerate(((g, stretch(g)) for g in s['segs']), 1):
                    if r:
                        print(f"    stretch {k}: from {g['go'].get('at', '?')}, {hms(r['wall'])},"
                              f" speed {r['speed']:.2f}x, load {r['load']:.0f}%")
            for ln in counters(s['segs'], wall):
                print(ln)
        else:
            print("  no perf report: the game ran less than 1800 frames before the log stopped")
        vp = os.path.join(folder, f"vtl_{s['id']}.bin")
        vt = vtl_view.load(vp) if os.path.isfile(vp) else None
        if vt is not None:
            n, runs = vtl_view.slow_runs(vt, slow)
            # wall 0 with limit 0xffff (552 ms): the first vblank of a stretch (perf_prof.c vtl_tick)
            starts = [k for k, r in enumerate(vt) if r[0] == 0 and r[3] > 500]
            print(f"  timeline: {len(vt)} vblanks; {n} slow (> {slow} ms, the limiter not waiting)"
                  f" in {len(runs)} runs" + (", the worst:" if runs else ""))
            if runs:
                print("  " + vtl_view.RUNS_HEAD.strip() + "   played  stretch")
                for r in runs[:top]:
                    into = sum(v[0] for v in vt[:r['first'] - 1]) / 1000
                    k = sum(1 for z in starts if z < r['first'])
                    print(f"{vtl_view.run_line(r)}  {hms(into)}  {k}")
        else:
            print("  timeline: none (vtl file missing)")
        events(s['events'], vt)
        for f in s['fatal']:
            print(f"  FATAL: {f}")
        for d, reason in s['crash']:
            k = int(d.get('kind', 0))
            what = KINDS.get(k, f"kind {k}")
            if k == 0:
                what += ' ' + EXC.get(int(d.get('exception', 0)), f"exception {d.get('exception')}")
            print(f"  CRASH (HBC's report, seen at the next boot): {what}, pc={d.get('pc')} lr={d.get('lr')}"
                  f" dar={d.get('dar')} after {int(d.get('uptime_ms', 0)) / 1000:.0f} s; {reason}")
            print("    resolve with: hbc.py crash --elf WiiSXRX_play.elf (the ELF of this build)")
        e = s['end']
        if e:
            drops = [f"{k}={e[k]}" for k in ('text_drops', 'vtl_drops') if e.get(k, '0') != '0']
            print(f"  ended {e.get('at')} ({e.get('why')})" + (f"; lost to full queues: {' '.join(drops)}" if drops else ''))
        else:
            # the heartbeat of the session's own boot (hb_<boot>.log; an older build's hb.log), up to the next
            # session of that boot
            nx = ses[i + 1] if i + 1 < len(ses) and ses[i + 1]['boot'] == s['boot'] else None
            nxt = when(nx['start'].get('at', '')) if nx else None
            last = [ln for b, t, ln in hbs if b == s['boot'] and t0 and t >= t0 and (not nxt or t < nxt)]
            print("  NO END LINE: switched off, reset, crashed or hung." + (" The last heartbeat:" if last else ""))
            for ln in last[-2:]:
                print(f"    {ln[:160]}")
        print()


def selftest():
    import tempfile
    d = tempfile.mkdtemp()
    open(os.path.join(d, 'play.log'), 'w').write(
        "=== play boot at=2026-10-19 10:00:00 build=5.15.0 x y ===\n"
        "=== play session 20261019-100001 start at=2026-10-19 10:00:01 build=5.15.0 x y game=SCUS94228 file=sd:/a b/Spyro.cue ===\n"
        "settings: sd:/wiistation/settings.ini\n"
        "play: go at=2026-10-19 10:00:02 vblank=0 game=SCUS94228 set: Core=0 gpuPlugin=2\n"
        "ctl: vbl=1 why=start ports=1,0 gc=1 s1=G1\n"
        "--- perf frames=1800 ---\nwall: wall_us=60000000 vblanks=3596 pal=0\ninside: limit_us=30000000 hw_us=0\n"
        "cdslow: n=1 lost=0 max_ms=33 min_ms=20 | 60:1234:33\n"
        "adrop: n=3 lost=1 max_ms=45 min_ms=20 | 50:45:h 90:25:g\n"
        "pmc: set=1 name=stall mmcr0=08000042 mmcr1=78400000 pmc1=1000000000 pmc2=500000000 pmc3=200000000"
        " pmc4=1000000\n"
        "mcd: vbl=80 to=95 card1=40 card2=0 files=1 fails=0 file_ms=30\n"
        "gputil: util_pm=700 held_pm=300 xf_pm=100 wait_pm=50 wait_us=3000000 clks=1000 idle=300 held=300"
        " xfbusy=100 ovf=0 verdict=mid\n"
        "sstate: vbl=101 save ok=1 ms=250 file=sd:/x.st0\n"
        "play: menu at=2026-10-19 10:01:02 vblank=3596 game=SCUS94228\n"
        "disc: vbl=102 swap ok=1 id=SCUS94228 disc=2/2 file=sd:/b.pbp\n"
        "play: go at=2026-10-19 10:01:30 vblank=3596 game=SCUS94228 set: Core=0 gpuPlugin=0\n"
        "=== play boot at=2026-10-19 11:00:00 build=5.15.0 x y ===\n"
        "crash: check=1234abcd kind=0 exception=3 code=0 pc=80001234 lr=80005678 dar=00000000 dsisr=0 uptime_ms=90000 app=WiiStation reason=bad frames=80001234\n"
        "crash: check=1234abcd kind=0 exception=3 code=0 pc=80001234 lr=80005678 dar=00000000 dsisr=0 uptime_ms=90000 app=WiiStation reason=bad frames=80001234\n")
    open(os.path.join(d, 'hb.log'), 'w').write(
        "# WiiStation heartbeat (src/wii/hb_probe.c): every 2 s; boot at=2026-10-19 10:00:00\n"
        "hb    95.0 vi=1 psxvbl=4000 pc=80001234 calls=1 slowest=1ms | game 93.0s sd:/a b/Spyro.cue\n")
    # an older play build's play.log above; then this build's: one boot with a clock in two parts (a session
    # with no end line, its heartbeat in hb_<boot>.log), one without a clock (play_boot000001.log)
    w = lambda name, text: open(os.path.join(d, name), 'w').write(text)
    w('play_20261019-120000.log',
      "=== play boot at=2026-10-19 12:00:00 build=5.20.0 x y ===\n"
      "=== play session 20261019-120001 start at=2026-10-19 12:00:01 build=5.20.0 x y game=SLUS00001 file=sd:/isos/Crash.cue ===\n"
      "play: go at=2026-10-19 12:00:02 vblank=0 game=SLUS00001 set: Core=0 gpuPlugin=2\n")
    w('play_20261019-120000_2.log',
      "--- perf frames=1800 ---\nwall: wall_us=30000000 vblanks=1798 pal=0\ninside: limit_us=15000000 hw_us=0\n")
    w('hb_20261019-120000.log',
      "# WiiStation heartbeat (src/wii/hb_probe.c): every 2 s; boot at=2026-10-19 12:00:00\n"
      "hb    50.0 vi=1 psxvbl=2900 pc=80004321 calls=1 slowest=1ms | game 48.0s sd:/isos/Crash.cue\n")
    w('play_boot000001.log',
      "=== play boot at=1970-01-01 00:00:05 build=5.20.0 x y ===\n"
      "=== play session 19700101-000006 start at=1970-01-01 00:00:06 build=5.20.0 x y game=SLUS00002 file=sd:/isos/d.cue ===\n"
      "=== play session 19700101-000006 end at=1970-01-01 00:00:09 why=quit text_drops=0 vtl_drops=0 vtl_bytes=12 ===\n")
    w('hb_boot000001.log',
      "# WiiStation heartbeat (src/wii/hb_probe.c): every 2 s; boot at=1970-01-01 00:00:05\n"
      "hb     3.0 vi=1 psxvbl=0 pc=00000000 calls=1 slowest=1ms | menu 1.0s CLOCKLESS\n")
    names = ['hb_20261019-120000.log', 'play_20261019-120000_10.log', 'play_20261019-120000_2.log', 'play_boot000010.log',
             'play_boot000002.log', 'play_20261019-120000.log', 'play_old.log', 'play.log', 'vtl_20261019-120001.bin']
    assert dated_logs(names, 'play') == [
        ('20261019-120000', ['play_20261019-120000.log', 'play_20261019-120000_2.log', 'play_20261019-120000_10.log']),
        ('boot000002', ['play_boot000002.log']), ('boot000010', ['play_boot000010.log'])], dated_logs(names, 'play')
    assert [b for b, _ in log_files(d, 'play')] == [None, '20261019-120000', '20261019-120000', 'boot000001']
    import io
    import contextlib
    import struct
    ms = lambda v: int(v * 60.75e6 / 1000 / 512)   # vtl units (VTL_SHIFT 9)
    recs = [(0, 0, 0, 0xffff, 0, 0, 0)] + [(ms(16.7), ms(8), 0, ms(8), 0, 1, 0)] * 100 \
        + [(0, 0, 0, 0xffff, 0, 0, 0)] + [(ms(40), ms(40), ms(20), 0, 0, 1, 0)] * 5   # stretch 2 is slow
    with open(os.path.join(d, 'vtl_20261019-100001.bin'), 'wb') as f:
        f.write(struct.pack('>III', 0x56544c32, 9, 0) + b''.join(struct.pack('>7H', *r) for r in recs))
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        report(d, 17.5, 3)
    out = buf.getvalue()
    for want in ('SCUS94228  Spyro.cue', 'speed 1.00x, load 50%', 'changed in the menu: gpuPlugin 2->0',
                 'CRASH', 'DSI', 'NO END LINE', 'hb    95.0', 'timeline: 107 vblanks; 5 slow',
                 '103-107', '0:00:01  2',
                 # the session events and the counters (gputil after an event line: still in the block)
                 'IPC 0.50', 'L1 load-miss cycles 20%', '1000000 mispredicted branches (2.0 a 1000 instructions)',
                 'gp: busy 70%', 'verdict mid', 'audio dropouts (from 20 ms): 3, the worst 45 ms; 1 not listed',
                 '50 (0:00:00) 45h   90 (0:00:01) 25g', 'slow CD image reads (from 20 ms): 1', '60 (0:00:00) 1234:33',
                 'events (4)', '0:00:00 ctl: vbl=1 why=start', '0:00:01 sstate: vbl=101 save ok=1',
                 'disc: vbl=102 swap ok=1',
                 # the dated logs: a boot's parts read as one, its heartbeat from its own hb_<boot>.log
                 'session 20261019-120001  SLUS00001  Crash.cue', 'played 0:00:30 in 1 stretch(es), 1798 vblanks',
                 'hb    50.0 vi=1 psxvbl=2900', 'session 19700101-000006  SLUS00002', 'ended 1970-01-01 00:00:09 (quit)'):
        assert want in out, (want, out)
    assert out.count('CRASH') == 1, out
    assert out.count('NO END LINE') == 2 and 'CLOCKLESS' not in out, out
    print("selftest ok")


def main():
    args, opts = parse_opts(sys.argv, valued=('--slow-ms', '--top'), bools=('--selftest', '--help', '-h'))
    if '--selftest' in opts:
        return selftest()
    if '--help' in opts or '-h' in opts or len(args) != 1:
        print(__doc__)
        return
    if not os.path.isdir(args[0]):
        sys.exit(f"{args[0]}: not a folder")
    report(args[0], req_float(opts.get('--slow-ms', 17.5), '--slow-ms'), req_int(opts.get('--top', 5), '--top'))


if __name__ == '__main__':
    main()
