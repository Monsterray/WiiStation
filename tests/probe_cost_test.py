"""scripts/probe_cost.py: reading play_cost runs, the table and its judgments (no Wii, no build)."""
import os
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'scripts'))
import probe_cost  # noqa: E402

GAMES = [('120', True, 'Crash Bash [U] [SCUS-94570].cue'), ('14400', True, 'Spyro the Dragon [NTSC-U] [SCUS-94228].cue'),
         ('14400', True, 'Crash Bash [U] [SCUS-94570].cue'), ('14400', True, 'Micro Machines V3 (USA).cue'),
         ('3600', False, 'Spyro the Dragon [NTSC-U] [SCUS-94228].cue'), ('3600', False, 'Crash Bash [U] [SCUS-94570].cue'),
         ('3600', False, 'Micro Machines V3 (USA).cue')]


def perf_log(secs, load=None, gates=None, n_end=7):
    """A play_cost perf.log: secs = the seven games' seconds after the start; load (%) per normal-speed game."""
    lines = ['# run started 2026-12-13 10:00:00, build x']
    if gates is not None:
        lines.append('# version 6.1.0 probes ' + ' '.join('%s=%d' % kv for kv in gates.items()))
    for i, ((vbl, flat, rom), s) in enumerate(zip(GAMES[:n_end], secs[:n_end])):
        if load is not None:
            wall = 60 * 1000000
            lines += ['--- perf', 'wall: wall_us=%d' % wall, 'inside: limit_us=%d' % int(wall * (1 - load / 100.0))]
        at = '2026-12-13T10:%02d:%02d' % divmod(s, 60)
        lines.append('=== chain %d/7 end vblanks=%s%s at=%s rom=%s ===' % (i + 1, vbl, ' set=FrameRate=3' if flat else '', at,
                                                                          rom))
    return '\n'.join(lines) + '\n'


class ProbeCostTest(unittest.TestCase):
    def setUp(self):
        self.repo = tempfile.mkdtemp()
        os.makedirs(os.path.join(self.repo, '.runs'))
        self.old = probe_cost.REPO
        probe_cost.REPO = self.repo

    def tearDown(self):
        probe_cost.REPO = self.old
        shutil.rmtree(self.repo, ignore_errors=True)

    def run_dir(self, name, text):
        d = os.path.join(self.repo, '.runs', name)
        os.makedirs(d)
        with open(os.path.join(d, 'perf.log'), 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
        return d

    def test_flat_seconds_skip_the_anchor(self):
        d = self.run_dir('m_release_1', perf_log([10, 110, 210, 340, 410, 480, 550]))
        s = probe_cost.summarize(d)
        self.assertTrue(s['ok'], s.get('why'))
        self.assertEqual(s['flat'], {'Spyro the Dragon': 100, 'Crash Bash': 100, 'Micro Machines V3': 130})
        self.assertEqual(s['flat_s'], 330)
        self.assertEqual(s['load'], {})

    def test_cut_run_is_no_result(self):
        d = self.run_dir('m_release_1', perf_log([10, 110, 210, 340, 410, 480, 550], n_end=5))
        self.assertFalse(probe_cost.summarize(d)['ok'])

    def test_table_overhead_and_speed_vsig(self):
        g = dict(trace=0, gpu=0, cpu=1, vsig=0)
        self.run_dir('m_release_1', perf_log([10, 110, 210, 340, 410, 480, 550]))
        self.run_dir('m_release_2', perf_log([10, 110, 210, 340, 410, 480, 550]))
        self.run_dir('m_speed_1', perf_log([10, 120, 230, 373, 450, 520, 590], load=40, gates=g))
        self.run_dir('m_light_1', perf_log([10, 140, 270, 430, 500, 570, 640], load=60, gates=dict(g, vsig=1)))
        rows, fails, missing = probe_cost.table('m')
        by = {r['preset']: r for r in rows}
        self.assertEqual(fails, [])
        self.assertEqual(missing, [])
        self.assertAlmostEqual(by['speed']['overhead'], 100.0 * (363 / 330 - 1))
        self.assertAlmostEqual(by['light']['load_vs_speed'], 20.0)
        self.assertIsNone(by['release']['load'])
        self.run_dir('m_speed_2', perf_log([10, 120, 230, 373, 450, 520, 590], load=40, gates=dict(g, vsig=1)))
        self.assertTrue(any('vsig' in f for f in probe_cost.table('m')[1]))

    def test_lab_run_without_version_line_reads_vsig_files(self):
        self.run_dir('m_release_1', perf_log([10, 110, 210, 340, 410, 480, 550]))
        d = self.run_dir('m_speed_1', perf_log([10, 120, 230, 373, 450, 520, 590], load=40))
        for i, size in ((1, 0), (2, 0)):
            open(os.path.join(d, 'vsig_%02d.bin' % i), 'wb').write(b'x' * size)
        self.assertEqual(probe_cost.table('m')[1:], ([], []))
        open(os.path.join(d, 'vsig_02.bin'), 'wb').write(b'x' * 16)   # one game hashed RAM: vsig was on
        self.assertTrue(any('vsig' in f for f in probe_cost.table('m')[1]))
        d2 = self.run_dir('m_light_1', perf_log([10, 140, 270, 430, 500, 570, 640], load=60))   # no line, no files
        self.assertTrue(any(x.startswith('light: no version line') for x in probe_cost.table('m')[2]))
        self.assertTrue(os.path.isdir(d2))

    def test_release_with_a_version_line_fails(self):
        self.run_dir('m_release_1', perf_log([10, 110, 210, 340, 410, 480, 550], gates=dict(vsig=0)))
        self.assertTrue(any('release wrote a probe version line' in f for f in probe_cost.table('m')[1]))

    def test_reference_report(self):
        rows = [dict(preset='release', overhead=0.0), dict(preset='light', overhead=30.0), dict(preset='speed', overhead=5.0)]
        ref = dict(presets=dict(light=dict(overhead=10.0), speed=dict(overhead=4.0)))
        lines = probe_cost.against_ref(rows, ref)
        self.assertTrue(any(ln.startswith('light') and 'OVER THE REFERENCE' in ln for ln in lines), lines)
        self.assertTrue(any(ln.startswith('speed') and 'OVER' not in ln for ln in lines), lines)
        self.assertEqual(probe_cost.against_ref(rows, None)[0][:12], 'no reference')

    def test_symbol_rules(self):
        m = probe_cost.PROBE_SYMBOLS.match
        for s in ('g_perf', 'perf_prim_trace', 'hprof_win_n', 'pmc_read', 'vsig_hash', '__sanitizer_cov_trace_pc', 'play_drain'):
            self.assertTrue(m(s), s)
        for s in ('perf_datetime', 'performance', 'display_play', 'hb_phase', 'main'):
            self.assertFalse(m(s), s)


if __name__ == '__main__':
    unittest.main()
