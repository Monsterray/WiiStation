#!/usr/bin/env python3
"""pmc_report.py STALL_RUN MEM_RUN [L1_RUN]   (run directories or names under .runs/)

One row per game from chains run with the pmc build (wsx.sh build debug pmc) once per counter set
(PmcSet=1 stall, 2 mem, 3 l1; src/wii/perf_prof.c pmc_sets). The same chain, so game n is the same
game in each run. Counts are the emulation thread only (MMCR0 DMR), interrupts and the limiter's
wait left out. A set's counters are per emulated vblank where the sets are compared: the runs are
separate boots, and a game does not run the same number of cycles in each.

  ipc       instructions / cycles                       (stall)
  dmiss%    L1 load-miss cycles / cycles                (stall, PMC3 sel 15)
  mispr/ki  mispredicted branches per 1000 instr        (stall, PMC4 sel 8)
  m2/vbl    MEM2-served loads per emulated vblank       (mem, PMC1 sel 10 thr 40)
  m2cyc%    m2 loads x 137 cycles / cycles per vblank   (the MEM2 share of the data-miss time, upper bound)
  l2d/vbl   L2 data misses per vblank (MEM1 + MEM2)     (mem, PMC3 sel 7)
  l2i/vbl   L2 instruction misses per vblank            (mem, PMC2 sel 7)
  l1i/vbl   L1 instruction misses per vblank            (l1, PMC2 sel 5)
  irq%      time in interrupt handlers, percent of wall (hostirq: of the stall run)
  mi_rd/s   MEM1 CPU read requests per second           (memtraffic cpu_rd, 32 B each)
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chain_table as ct  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MEM2_CYC = 137   # PMC3 sel 15 per MEM2-served load (fact cpu.pmc.mmcr0-options)


def load(arg):
    p = arg if os.path.isdir(arg) else os.path.join(ROOT, '.runs', arg)
    return {n: (rom, vbl, b) for n, rom, vbl, b in ct.games(os.path.join(p, 'perf.log'))}


def main():
    a = sys.argv[1:]
    if len(a) < 2:
        print(__doc__)
        return 1
    stall, mem = load(a[0]), load(a[1])
    l1 = load(a[2]) if len(a) > 2 else {}
    print('%-34s %5s %7s %8s %8s %7s %8s %8s %8s %6s %9s' % (
        'game', 'ipc', 'dmiss%', 'mispr/ki', 'm2/vbl', 'm2cyc%', 'l2d/vbl', 'l2i/vbl', 'l1i/vbl', 'irq%', 'mi_rd/s'))
    for n in sorted(stall):
        rom, vbl, b = stall[n]
        pm = b.get('pmc', {})
        cyc, ins, dm, mp = (pm.get('pmc%d' % i, 0) for i in (1, 2, 3, 4))
        vbl = vbl or 1
        wall = (b.get('wall', {}).get('wall_us', 0) or 1)
        irq = sum(v[1] if isinstance(v, tuple) else 0 for v in b.get('hostirq', {}).values())
        rd = b.get('memtraffic', {}).get('cpu_rd')
        cell = lambda v, f: (f % v) if v is not None else '     n/a'
        ipc = ins / cyc if cyc else None
        m_ = mem.get(n)
        mb = m_[2].get('pmc', {}) if m_ else {}
        mv = (m_[1] or 1) if m_ else 1
        m2 = mb.get('pmc1', 0) / mv if m_ else None
        l2d = mb.get('pmc3', 0) / mv if m_ else None
        l2i = mb.get('pmc2', 0) / mv if m_ else None
        l_ = l1.get(n)
        l1i = (l_[2].get('pmc', {}).get('pmc2', 0) / (l_[1] or 1)) if l_ else None
        print('%-34s %5s %7s %8s %8s %7s %8s %8s %8s %6s %9s' % (
            rom[:34], cell(ipc, '%.2f'), cell(100.0 * dm / cyc if cyc else None, '%.1f'),
            cell(1000.0 * mp / ins if ins else None, '%.2f'), cell(m2, '%.0f'),
            cell(100.0 * m2 * MEM2_CYC / (cyc / vbl) if m2 is not None and cyc else None, '%.1f'),
            cell(l2d, '%.0f'), cell(l2i, '%.0f'), cell(l1i, '%.0f'),
            cell(100.0 * irq / wall if 'hostirq' in b else None, '%.1f'),
            cell(rd * 1e6 / wall if rd is not None else None, '%.0f')))
    return 0


if __name__ == '__main__':
    sys.exit(main())
