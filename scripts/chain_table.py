#!/usr/bin/env python3
"""chain_table.py RUN_DIR [--csv OUT.csv] [--detail GROUP]

Split the perf.log of a chained autoboot (several games in one boot; see GamecubeMain.cpp)
into its games, and print where each game's time went, as shares of its wall time.

perf.log holds, per game, one or more "--- perf" blocks -- each a running total since the
game started -- and then the line "=== chain <n>/<total> end vblanks=<v> [set=K=V,...] rom=<file> ===".
A game run with settings of its own is named with them, e.g. "Crash Bash LockedCache=2".
The last block before each end line is that game's whole run.

Also draws each game's VRAM snapshot as RUN_DIR/vram_NN.png, so each row can be checked against
what the game was doing. dolphin_run.sh collects the .bin files into the run directory; the
card image is read only when a .bin is missing (a named WSX_PROFILE that is still there).

The columns, all percent of wall except where named:
  load    wall minus the frame limiter's idle: 100 means the emulator could not keep up
  speed   emulated seconds (vblanks / the game's video rate: vbl_hz) per wall second
  psx     recompiled PlayStation code, GTE included (jit_us - hw_us)
  gte     the geometry coprocessor, inside psx
  gpu     everything behind the GP0 and DMA2 registers
  poly    polygon primitives, inside gpu
  hle     the HLE BIOS, exception handlers included
  spu     the sound mixer, its output resampler included
  mdec    video decode (psxDma1)
  cd      CD sector reads

--detail GROUP prints one of these instead: the sub-lines each probe writes, per game, so a
question about one subsystem needs no hand-written parsing. Percent of wall unless a name
ends in '#' (a count). The groups and their fields are the DETAIL table below; add a field
there when a probe gains one.
  gpu   the GPU split: command loop parts, primitive classes, the OpenGX draw, GP1, present
  tex   texture uploads: CLUT expansion, tiling, new/unaligned/invalidated counts
  cpu   slices, the HLE soft calls, nested entries, BIOS, GTE
  lc    the locked cache: which regions, DMA traffic, waiting
  pmc   Broadway's counters (needs a PERF_PROF_PMC=1 build) and the GP's: gputil, gpheld, xfbusy,
        gpwait in percent (PERF_PROF_GPUTIL; n/a in Dolphin), and the FIFO-full stalls: fifost (percent
        of wall), fifo# (stalls), fifomax# (longest, us), fifokb# (the FIFO size, GxFifo)
"""
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cliutil import flag, need  # noqa: E402
from result_files import dated_logs  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
# The end line of a chained game (src/wii/GamecubeMain.cpp, chain end); every script reads it through END, ends(), sections() or games().
# Groups: n, total, vblanks, set (K=V,K=V; optional), at (optional: older builds lack it), rom (may be empty).
END_PREFIX = '=== chain '   # gpucmd_table.sh, softgpu_check.sh and wsx.sh wait find the line by this prefix
END = re.compile(r'^=== chain (?P<n>\d+)/(?P<total>\d+) end vblanks=(?P<vblanks>\d+)(?: set=(?P<set>\S+))?'
                 r'(?: at=(?P<at>\S+))? rom=(?P<rom>.*) ===')
PAIR = re.compile(r'(\w+)=(-?\d+(?:/\d+)*)')   # a number, or a/b/c... (a tuple)


def parse_block(lines):
    """{'wall': {'wall_us': ...}, 'gpuprim': {'poly': (us, calls)}, ...}"""
    out = {}
    for ln in lines:
        m = re.match(r'^(\w+):\s', ln)
        if not m:
            continue
        d = out.setdefault(m.group(1), {})
        for k, v in PAIR.findall(ln[m.end():]):
            v = tuple(int(x) for x in v.split('/'))
            d[k] = v if len(v) > 1 else v[0]
    return out


def games(path):
    """[(n, rom, vblanks, block)] -- block is the game's last perf block, or {} if none."""
    res, blocks, cur = [], [], None
    for ln in open(path, encoding='utf-8', errors='replace'):
        ln = ln.rstrip('\r\n')
        if ln.startswith('--- perf'):
            cur = []
            blocks.append(cur)
            continue
        m = END.match(ln)
        if m:
            rom = m['rom'] + (' {%s}' % m['set'] if m['set'] else '')
            res.append((int(m['n']), rom, int(m['vblanks']),
                        parse_block(blocks[-1]) if blocks else {}))
            blocks, cur = [], None
            continue
        if cur is not None:
            cur.append(ln)
    return res


def vbl_hz(wall):
    """The game's vblanks per second, from its wall: line (a parse_block() dict): 50 for a PAL game (pal=1), else 59.94."""
    return 50.0 if wall.get('pal') == 1 else 59.94


def speed(wall):
    """Emulated seconds per wall second of a wall: line; 0.0 for one with no time in it."""
    us = wall.get('wall_us', 0)
    return wall.get('vblanks', 0) / vbl_hz(wall) / (us / 1e6) if us else 0.0


def pads(text):
    """{game number: its pads} of a perf.log's text: every different "ports: ... | avail ..." line (which controller
    each seat has, which ones answer) and "pad1=" (port 1's pad at the start, on the carry: line), in order."""
    out = {}
    for m, part in sections(text):
        lines = [x.group(1) or x.group(0) for x in re.finditer(r'^ports: .*$|^carry: .*?\b(pad1=\S+)', part, re.M)]
        out[int(m['n'])] = list(dict.fromkeys(lines))
    return out


def pads_differ(log_a, log_b):
    """The numbers of the games, in both results logs, whose pads were not the same: a controller that connected during
    one run changes what the guest does, so the two are no A/B of the build or the setting (issue #77)."""
    a, b = (pads(open(p, encoding='utf-8', errors='replace').read()) for p in (log_a, log_b))
    return [n for n in sorted(a) if n in b and a[n] != b[n]]


def end_sets(m):
    """{KEY: VALUE} of an END match's set= field ({} without one)."""
    return dict(kv.split('=', 1) for kv in (m['set'] or '').split(',') if '=' in kv)


def sections(text):
    """[(END match, the game's text before its end line)] of a perf.log's text (str or bytes); a game cut off
    before its end line is not in it."""
    if isinstance(text, bytes):
        text = text.decode('utf-8', 'replace')
    out, cur = [], []
    for ln in text.splitlines(True):
        m = END.match(ln.rstrip('\r\n'))
        if m:
            out.append((m, ''.join(cur)))
            cur = []
        else:
            cur.append(ln)
    return out


def ends(text):
    """[END match] of every end line of a perf.log's text (str or bytes)."""
    return [m for m, _ in sections(text)]


def row(b, vbl):
    g = lambda line, key: b.get(line, {}).get(key, 0)
    wall = g('wall', 'wall_us')
    if not wall:
        return None
    pct = lambda us: 100.0 * us / wall
    hw = g('inside', 'hw_us')
    poly = b.get('gpuprim', {}).get('poly', (0, 0))
    return {
        'wall_s': wall / 1e6,
        'load': pct(wall - g('inside', 'limit_us')),
        'speed': vbl / vbl_hz(b['wall']) / (wall / 1e6),
        'psx': pct(g('slicecost', 'jit_us') - hw),
        'gte': pct(g('gte', 'us')),
        'gpu': pct(g('inside', 'hw_gpu_us')),
        'poly': pct(poly[0] if isinstance(poly, tuple) else 0),
        # the frame limiter's wait when a vblank lands inside an HLE handler's run is not
        # the handler's cost: nested limit_us (2026-09-30; 0 in older logs) takes it out
        'hle': pct(g('bios', 'us') - g('nested', 'limit_us')),
        'spu': pct(g('inside', 'spu_us')),
        'mdec': pct(g('texk', 'mdec_us')),
        'cd': pct(g('cd', 'total_us')),
    }


COLS = ['load', 'speed', 'psx', 'gte', 'gpu', 'poly', 'hle', 'spu', 'mdec', 'cd']

# (column, perf.log line, field, kind): kind '%' = microseconds shown as percent of wall,
# '#' = a count, '/' = the first number of a "time/count" pair as percent of wall, 'p' = per mille shown as percent.
DETAIL = {
    'gpu': [('gpu', 'inside', 'hw_gpu_us', '%'), ('parse', 'gpusplit', 'parse_us', '%'),
            ('vram', 'gpusplit', 'vram_us', '%'), ('offscr', 'gpusplit', 'off_us', '%'),
            ('prim', 'gpusplit', 'prim_us', '%'), ('poly', 'gpuprim', 'poly', '/'),
            ('rect', 'gpuprim', 'rect', '/'), ('fill', 'gpuprim', 'misc', '/'),
            ('ogx', 'gpudraw', 'ogx_us', '%'), ('state', 'gpudraw', 'state_us', '%'),
            ('vfmt', 'gpudraw', 'common_us', '%'), ('texsel', 'gpudraw', 'tex_us', '%'),
            ('gp1', 'gpuregs', 'gp1_us', '%'), ('upload', 'gpupres', 'upload_us', '%')],
    'tex': [('conv', 'texk', 'conv_us', '%'), ('tile', 'texk', 'tile_us', '%'),
            ('new#', 'ogx', 'sub_new', '#'), ('unalgn#', 'ogx', 'unaligned', '#'),
            ('hits#', 'ogx', 'sub_hit', '#'), ('inval#', 'ogxdraw', 'inval', '#'),
            ('ddone#', 'gpu', 'drawdone', '#')],
    'cpu': [('sched', 'slicecost', 'sched_us', '%'), ('jit', 'slicecost', 'jit_us', '%'),
            ('post', 'slicecost', 'post_us', '%'), ('nest#', 'nested', 'n', '#'),
            ('nsched', 'nested', 'sched_us', '%'), ('njit', 'nested', 'jit_us', '%'),
            ('runs#', 'softcall', 'runs', '#'), ('steps#', 'softcall', 'steps', '#'),
            ('escp#', 'softcall', 'escapes', '#'), ('runesc#', 'softcall', 'run_escapes', '#'),
            ('bios', 'bios', 'us', '%'), ('exc#', 'bios', 'exc', '#'), ('gte', 'gte', 'us', '%')],
    'lc':  [('mask#', 'lc', 'mask', '#'), ('stores#', 'lc', 'stores', '#'),
            ('storekb#', 'lc', 'store_kb', '#'), ('loads#', 'lc', 'loads', '#'),
            ('waitus#', 'lc', 'wait_us', '#'), ('sync#', 'lc', 'sync', '#')],
    # gputil: the GP's utilisation, rasterizer held up (texture-bound), XF busy, all percent of GP clocks, and the CPU's
    # GX_DrawDone wait in percent of wall (PERF_PROF_GPUTIL, pmc and deep; n/a in Dolphin, whose counters read 0)
    'pmc': [('pmc1#', 'pmc', 'pmc1', '#'), ('pmc2#', 'pmc', 'pmc2', '#'),
            ('pmc3#', 'pmc', 'pmc3', '#'), ('pmc4#', 'pmc', 'pmc4', '#'),
            ('gputil', 'gputil', 'util_pm', 'p'), ('gpheld', 'gputil', 'held_pm', 'p'),
            ('xfbusy', 'gputil', 'xf_pm', 'p'), ('gpwait', 'gputil', 'wait_pm', 'p'), ('ovf#', 'gputil', 'ovf', '#'),
            ('fifost', 'fifostall', 'us', '%'), ('fifo#', 'fifostall', 'n', '#'),
            ('fifomax#', 'fifostall', 'max', '#'), ('fifokb#', 'fifostall', 'fifo_kb', '#'),
            # hostirq: time in each interrupt handler, percent of wall (cp = the GX FIFO, vi, token/finish = PE,
            # dsp/ai = audio); memtraffic: MEM1 32-byte requests per requester, since the game started (Wii only)
            ('irq_cp', 'hostirq', 'cp[1]', '%'), ('irq_vi', 'hostirq', 'vi[1]', '%'),
            ('irq_pe', 'hostirq', 'token[1]', '%'), ('irq_dsp', 'hostirq', 'dsp[1]', '%'),
            ('irq_ai', 'hostirq', 'ai[1]', '%'), ('irq_si', 'hostirq', 'si[1]', '%'),
            ('mi_cp#', 'memtraffic', 'cp', '#'), ('mi_tc#', 'memtraffic', 'tc', '#'),
            ('mi_rd#', 'memtraffic', 'cpu_rd', '#'), ('mi_wr#', 'memtraffic', 'cpu_wr', '#'),
            ('mi_dsp#', 'memtraffic', 'dsp', '#'), ('mi_vi#', 'memtraffic', 'vi', '#')],
    # screen re-uploads (UploadScreen) asked for, done, and each early return that skipped one
    # the CD image (cd:, cdriso.c), the SD card's own commands beneath it (sd:, the driver
    # wrapper in fileBrowser-libfat.c; times real only on a Wii), read-ahead and CHD.
    # h1..hbig: card read commands of 1, 2-8, 9-32, 33-128, >128 sectors; kind 'k' = KB
    'cd':  [('cdus', 'cd', 'total_us', '%'), ('reads#', 'cd', 'reads', '#'),
            ('rand#', 'cd', 'rand', '#'), ('sdrd#', 'sd', 'rd', '#'), ('sdkb#', 'sd', 'sec', 'k'),
            ('h1#', 'sd', 'h[0]', '#'), ('h8#', 'sd', 'h[1]', '#'), ('h32#', 'sd', 'h[2]', '#'),
            ('h128#', 'sd', 'h[3]', '#'), ('hbig#', 'sd', 'h[4]', '#'), ('bg#', 'sd', 'bg', '#'),
            ('sdus#', 'sd', 'us', '#'), ('worst#', 'sd', 'worst_us', '#'),
            ('pfhit#', 'cdpf', 'hit', '#'), ('pfmiss#', 'cdpf', 'miss', '#'),
            ('bmiss#', 'cdpf', 'bmiss', '#'), ('slow4#', 'cdpf', 'slow4', '#'),
            ('chdmiss#', 'chd', 'miss', '#')],
    'upl': [('calls#', 'efbloss', 'upl_calls', '#'), ('done#', 'efbloss', 'upl_done', '#'),
            ('dis#', 'uplret', 'dis', '#'), ('skip#', 'uplret', 'skip', '#'),
            ('rgb24#', 'uplret', 'rgb24', '#'), ('px1#', 'uplret', 'px1', '#'),
            ('front#', 'uplret', 'front_enter', '#'), ('pres#', 'gpuflip', 'presents', '#')],
    # Frame Skip on OpenGX (gpuPlugin.c FrameSkipGx): skipped frames, drawing commands left
    # out, skips ended by the guard, presents
    'fskip': [('skip#', 'fskip', 'frames', '#'), ('cmds#', 'fskip', 'cmds', '#'),
              ('guard#', 'fskip', 'guard', '#'), ('pres#', 'fskip', 'presents', '#')],
}


def detail(b, group):
    """{column: value} for one game's block. A probe the log lacks (wrong build
    preset, old log) is None, never 0: a missing counter must read n/a, not
    measured-zero. Callers doing arithmetic must handle None (see chain_compare)."""
    wall = b.get('wall', {}).get('wall_us', 0) or 1
    out = {}
    for col, line, key, kind in DETAIL[group]:
        key, _, i = key.partition('[')   # 'h[2]': element 2 of h=a/b/c/...
        if line not in b or key not in b[line]:
            out[col] = None
            continue
        v = b[line][key]
        if isinstance(v, tuple):
            v = v[int(i[:-1]) if i else 0]
        elif i and i != '0]':
            v = 0
        out[col] = 100.0 * v / wall if kind in '%/' else v // 2 if kind == 'k' else v / 10.0 if kind == 'p' else v
    return out


def fmt(col, v):
    if v is None:
        return '     n/a'
    return '%8d' % v if col.endswith('#') else '%8.2f' % v


def vram_pictures(run, n):
    card = os.path.join(os.environ.get('WSX_PROFILE', ''), 'Load', 'WiiSD.raw')
    for i in range(1, n + 1):
        b = os.path.join(run, 'vram_%02d.bin' % i)
        p = os.path.join(run, 'vram_%02d.png' % i)
        if os.path.exists(p):
            continue
        if not os.path.exists(b):
            if not os.path.isfile(card):
                continue
            subprocess.run([sys.executable, os.path.join(HERE, 'sdimage_read.py'), card,
                            'wiistation/vram_%02d.bin' % i, b], capture_output=True)
        if os.path.exists(b) and os.path.getsize(b) == 1024 * 512 * 2:
            subprocess.run([sys.executable, os.path.join(HERE, 'vram2png.py'), b, p],
                           capture_output=True)


def memory_check(log):
    """The memory between chained games (debug builds): perf.log "gameclose:" after each game is
    closed, and the lowest MEM1 seen ("mem2map: ... mem1_min_kb"). Every close after the first
    must be back at the same MEM1 and malloc (nothing left behind) with Lightrec's own memory at
    0, and MEM1 must never run out (libogc's malloc does not spill into MEM2: a NULL follows)."""
    text = open(log, encoding='utf-8', errors='replace').read()
    closes = [dict(kv.split('=') for kv in m.split()) for m in re.findall(r'^gameclose: (.*)$', text, re.M)]
    mins = [int(v) for v in re.findall(r'mem1_min_kb=(\d+)', text)]
    if not closes and not mins:
        return
    low = min(mins) if mins else None
    if not closes:
        print('memory: lowest MEM1 free %d KB' % low)
    else:
        print('memory: %d closes, MEM1 free after them %s KB, malloc %s KB, Lightrec left %s KB; lowest MEM1 free %s KB'
              % (len(closes), '/'.join(c['mem1_free_kb'] for c in closes),
                 '/'.join(c['malloc_used_kb'] for c in closes),
                 '/'.join(c['lr_dyn_kb'] for c in closes), low if low is not None else '-'))
    warn = []
    if len(closes) > 2:
        base = closes[1]   # the first close still includes one-time start-up allocations
        for c in closes[2:]:
            if int(c['malloc_used_kb']) > int(base['malloc_used_kb']) + 64:
                warn.append('malloc grew from %s KB to %s KB between games (close %s): something is not freed'
                            % (base['malloc_used_kb'], c['malloc_used_kb'], c['n']))
                break
    if any(c['lr_dyn_kb'] != '0' for c in closes):
        warn.append('Lightrec kept memory after a game closed (lr_dyn_kb not 0)')
    if low is not None and low < 512:
        warn.append('MEM1 went down to %d KB free: under 512 KB, a game may hit a failed malloc' % low)
    for w in warn:
        print('MEMORY WARNING: ' + w)


def results_log(run):
    """The run's results file. The play build (Docs/guide/DEBUG_PLAY.md) writes its perf lines in debuglogs/, no
    perf.log: the newest boot's play_<stamp>.log (the run's boot; a boot of several parts is joined into
    debuglogs/run_play.log), else an older play build's debuglogs/play.log. Else perf.log (which may not exist)."""
    dbg = os.path.join(run, 'debuglogs')
    boots = dated_logs(os.listdir(dbg), 'play') if os.path.isdir(dbg) else []
    if boots:
        parts = [os.path.join(dbg, n) for n in boots[-1][1]]
        if len(parts) == 1:
            return parts[0]
        out = os.path.join(dbg, 'run_play.log')
        with open(out, 'wb') as f:
            for p in parts:
                with open(p, 'rb') as g:
                    f.write(g.read())
        return out
    play = os.path.join(dbg, 'play.log')
    return play if os.path.isfile(play) else os.path.join(run, 'perf.log')


def main():
    need(sys.argv, 2, "chain_table.py RUN_DIR [--csv OUT.csv] [--detail GROUP]")
    run = sys.argv[1]
    log = results_log(run)
    if not os.path.isfile(log):
        sys.exit('%s: no perf.log -- the run collected nothing (guest died '
                 'before its first report, or collection failed)' % log)
    gs = games(log)
    if not gs:
        sys.exit('%s: no "=== chain" lines -- not a chained run, or it ended before the '
                 'first game did' % log)
    vram_pictures(run, len(gs))
    group = flag(sys.argv, "--detail")
    if group is not None:
        if group not in DETAIL:
            sys.exit(f"--detail: unknown group {group} (have: {', '.join(sorted(DETAIL))})")
        cols = [c for c, _, _, _ in DETAIL[group]]
        print('%-46s ' % 'game' + ' '.join('%8s' % c for c in cols))
        for n, rom, vbl, b in gs:
            base, _, sets = rom.partition(' {')
            name = re.sub(r'\s*[\[(].*$', '', os.path.splitext(base)[0])
            name = (name + (' ' + sets.rstrip('}') if sets else ''))[:46]
            d = detail(b, group)
            print('%-46s ' % name + ' '.join(fmt(c, d[c]) for c in cols))
        return
    print('%-46s %6s %6s ' % ('game', 'vbl', 'wall') + ' '.join('%6s' % c for c in COLS))
    rows = []
    for n, rom, vbl, b in gs:
        base, _, sets = rom.partition(' {')
        name = re.sub(r'\s*[\[(].*$', '', os.path.splitext(base)[0])
        name = (name + (' ' + sets.rstrip('}') if sets else ''))[:46]
        r = row(b, vbl)
        if r is None:
            print('%-46s %6d   (no perf block: did not start, or a release build)' % (name, vbl))
            continue
        rows.append((name, vbl, r))
        print('%-46s %6d %6.1f ' % (name, vbl, r['wall_s'])
              + ' '.join('%6.1f' % r[c] if c != 'speed' else '%6.2f' % r[c] for c in COLS))
    if len(rows) > 1:
        # Wall-weighted: the aggregate share across games is sum(us)/sum(wall), and for
        # speed (each at its own video rate) sum(emulated s)/sum(wall s). An unweighted mean
        # of percents overweights short games.
        wsum = sum(r['wall_s'] for _, _, r in rows)
        m = {c: sum(r[c] * r['wall_s'] for _, _, r in rows) / wsum for c in COLS}
        print('%-46s %6s %6s ' % ('mean of %d' % len(rows), '', '')
              + ' '.join('%6.1f' % m[c] if c != 'speed' else '%6.2f' % m[c] for c in COLS))
    memory_check(log)
    csv = flag(sys.argv, "--csv")
    if csv is not None:
        with open(csv, 'w') as f:
            f.write('game,vblanks,wall_s,' + ','.join(COLS) + '\n')
            for name, vbl, r in rows:
                f.write('"%s",%d,%.2f,' % (name, vbl, r['wall_s'])
                        + ','.join('%.2f' % r[c] for c in COLS) + '\n')


if __name__ == '__main__':
    main()
