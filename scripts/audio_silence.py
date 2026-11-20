#!/usr/bin/env python3
"""audio_silence.py RUN_DIR [--allow N]

The verdict of a share-versus-card audio test: a chain that plays one game from the share (smb:)
and the same game from the card (sd:), in one boot. For each game it reads the "silence:" line
of the perf block (dfsound, Gamecube/perf_prof.c): the audible silences of 20 ms and more during
an XA stream -- gaps in the guest's XA ring that ended with the stream going on, plus the host
output running dry -- and says whether the share is as audible as the card.

  OK      every share game has at most N more silences than its card control (default 1)
  CHECK   a share game has more, or a game of the pair played no XA at all (nothing to judge)

Run by run_verdict.py for every chain run, so `wsx.sh verdict` and the end of wii_run.py print it.
Exit code: 0 OK or no pair in the chain, 1 CHECK. Standard library only.
"""
import argparse
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from chain_table import games  # noqa: E402

DEVICE = re.compile(r'^(sd|smb|usb|dvd):/')
HIST_MS = ('20-49', '50-99', '100-249', '250-999', '1000+')


def chain_devices(chain_text):
    """The device of each game of a chain file, in order: the first line of each game's pair that
    starts with sd:/ smb:/ usb:/ dvd:/."""
    return [m.group(1) for l in chain_text.splitlines() if (m := DEVICE.match(l.strip()))]


def silences(run_dir):
    """[dict(n, rom, device, xa, total, guest, host, hist)] for each game of a chain run, or []
    when the run has no perf.log or no chain.txt."""
    log = os.path.join(run_dir, 'perf.log')
    chain = os.path.join(run_dir, 'chain.txt')
    if not os.path.isfile(log) or not os.path.isfile(chain):
        return []
    with open(chain, encoding='utf-8', errors='replace') as f:
        devices = chain_devices(f.read())
    out = []
    for n, rom, _, block in games(log):
        s = block.get('silence', {})
        g, h = s.get('guest_hist', (0,) * 5), s.get('host_hist', (0,) * 5)
        out.append(dict(n=n, rom=rom, device=devices[n - 1] if n <= len(devices) else '?',
                        xa=block.get('xa', {}).get('sectors', 0) if block else 0,
                        total=s.get('total'), guest=s.get('guest', 0), host=s.get('host', 0),
                        hist=tuple(a + b for a, b in zip(g if isinstance(g, tuple) else (g,), h if isinstance(h, tuple) else (h,)))))
    return out


def judge(rows, allow=1):
    """(status, [lines]) for the share games of `rows` against the card game of the same name."""
    lines, bad = [], False
    controls = {r['rom']: r for r in rows if r['device'] == 'sd'}
    for r in rows:
        if r['device'] != 'smb':
            continue
        c = controls.get(r['rom'])
        if c is None:
            continue   # a share game with no control: nothing to compare with
        name = re.sub(r'\s*[\[(].*$', '', os.path.splitext(r['rom'])[0])[:28]
        if r['total'] is None or c['total'] is None:
            lines.append(f"{name}: no silence line in the perf block (a build without PERF_PROF?)")
            bad = True
        elif not r['xa'] or not c['xa']:
            lines.append(f"{name}: no XA played ({'share' if not r['xa'] else 'card'}): nothing to judge")
            bad = True
        else:
            worse = r['total'] > c['total'] + allow
            bad |= worse
            hist = '/'.join(map(str, r['hist']))
            lines.append(f"{name}: share {r['total']} audible silences >20 ms (guest {r['guest']}, host {r['host']}; "
                         f"{hist} by {'/'.join(HIST_MS)} ms) vs card {c['total']}" + (' -- WORSE' if worse else ''))
    return ('CHECK' if bad else 'OK'), lines


def main():
    ap = argparse.ArgumentParser(add_help=False)
    ap.add_argument('run')
    ap.add_argument('--allow', type=int, default=1)
    a = ap.parse_args()
    status, lines = judge(silences(a.run), a.allow)
    print('\n'.join([f'audio {status}'] + lines))
    return 0 if status == 'OK' else 1


if __name__ == '__main__':
    sys.exit(main())
