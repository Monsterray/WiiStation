#!/usr/bin/env python3
"""pmc_check.py BASE_RUN STALL_RUN MEM_RUN THR6_RUN THR0_RUN   (hw_pmc0 hw_pmc1 hw_pmc2 hw_pmc4 hw_pmc5)

The two open questions of try/hw-measure, per game, from library20 runs of PmcSet 0, 1, 2, 4, 5:
 1. Does the MSR[PM] thread filter hold across context switches? Set 0 counts every thread (no DMR); set 1 the
    emulation thread only. cyc0/wall is the CPU's busy share; cyc1/wall must be lower by the other threads and the
    interrupts (about 2-3 points in the first run), not equal and not near zero.
 2. Does PMC1 sel 10 separate the loads by where they are served? thr0 (set 5, load-miss cycles) must equal PMC3 sel 15
    (same run); thr6 (set 4, MEM1 + MEM2 loads) must be <= L2 data misses (PMC3 sel 7, same run) and >= thr40 (set 2);
    MEM1 loads = thr6 - thr40. MEM1 share of the data-miss time = (36.5 x MEM1 + 137 x MEM2) per cycle shown beside the
    measured load-miss cycles (set 5 pmc1 / cycles).
Counts per vblank (runs are separate boots).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import chain_table as ct  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load(a):
    p = a if os.path.isdir(a) else os.path.join(ROOT, '.runs', a)
    return {n: (rom, vbl or 1, b) for n, rom, vbl, b in ct.games(os.path.join(p, 'perf.log'))}


def main():
    if len(sys.argv) != 6:
        print(__doc__)
        return 1
    r0, r1, r2, r4, r5 = (load(a) for a in sys.argv[1:])
    print('%-26s %7s %7s | %9s %9s %7s | %8s %8s %8s %8s | %7s %7s' % (
        'game', 'cyc0%', 'cyc1%', 'thr0/vbl', 'p3s15/vbl', 'ratio', 'thr6/vbl', 'l2d/vbl', 'thr40/vbl', 'mem1/vbl', 'est%', 'meas%'))
    for n in sorted(r1):
        if not all(n in r for r in (r0, r2, r4, r5)):
            continue
        g = lambda r, k: r[n][2].get('pmc', {}).get(k, 0)
        w = lambda r: r[n][2]['wall']['wall_us'] / 1e6 * 729e6
        v = lambda r: r[n][1]
        thr0, p3 = g(r5, 'pmc1') / v(r5), g(r5, 'pmc3') / v(r5)
        thr6, l2d = g(r4, 'pmc1') / v(r4), g(r4, 'pmc3') / v(r4)
        m2 = g(r2, 'pmc1') / v(r2)
        m1 = thr6 - m2
        cyc_vbl = g(r1, 'pmc1') / v(r1)
        est = 100.0 * (36.5 * m1 + 137 * m2) / cyc_vbl if cyc_vbl else 0
        meas = 100.0 * p3 / cyc_vbl if cyc_vbl else 0
        print('%-26s %7.1f %7.1f | %9.0f %9.0f %7.3f | %8.0f %8.0f %8.0f %8.0f | %7.1f %7.1f' % (
            r1[n][0][:26], 100 * g(r0, 'pmc1') / w(r0), 100 * g(r1, 'pmc1') / w(r1),
            thr0, p3, thr0 / p3 if p3 else 0, thr6, l2d, m2, m1, est, meas))
    return 0


if __name__ == '__main__':
    sys.exit(main())
