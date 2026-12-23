#!/usr/bin/env python3
"""check.py NAME: the HLE BIOS memory card against the real BIOS (run.sh starts it).

run.sh builds the card_io test program, runs scripts/chains/card_io.txt as run NAME (the program
on the real BIOS, BiosDevice=1, on the HLE, BiosDevice=0, and on the HLE with failing card writes) and calls this, which reads each
run's result table out of its save state (card_io.c, RAM at 0x1E0000, saved by scripts/autoinput/card_io_*.txt) and
checks:

  1. both tables are complete (the last record "done" is there),
  2. the two tables are identical: every return value, file offset, event and data byte the
     real BIOS gives, the HLE gives too,
  3. the HLE run's perf.log "card:" line: the asynchronous reads and writes the program made
     were counted, and the operations were finished both by a vblank and by _card_wait; the
     real-BIOS run has no HLE card calls,
  4. the third game (HLE, card writes failing until vblank 300): one write failed while the
     program made its nine saves, and the card writer's own retry saved the card in the game.

Prints OK or the differences; exit 0 OK, 1 a check failed, 2 the run did not produce a table.
It needs the game library (GAME_LIBRARY in ~/wii-tools.env, as for every wsx.sh run).
"""
import argparse
import gzip
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))

sys.path.insert(0, os.path.join(REPO, 'scripts'))
import tools  # noqa: E402  (~/wii-tools.env: GAME_LIBRARY)
from chain_table import sections  # noqa: E402

RAM_OFFSET = 36897   # RAM in a decompressed save state (misc.c SaveState)
TABLE = 0x1E0000     # card_io.c TABLE_ADDR
RECORDS = 250        # card_io.c TABLE_MAX


def read_table(path):
    """[(name, value)] from a save state, or None when the program's table is not in it."""
    with gzip.open(path, 'rb') as f:
        data = f.read(RAM_OFFSET + TABLE + 16 + RECORDS * 16)
    t = data[RAM_OFFSET + TABLE:]
    if t[:8] != b'CARDIO01':
        return None
    count = struct.unpack_from('<i', t, 8)[0]
    out = []
    for i in range(count):
        name, value = struct.unpack_from('<12si', t, 16 + 16 * i)
        out.append((name.split(b'\0')[0].decode('ascii'), value))
    return out


def chain_blocks(perf_log):
    """The perf.log text of each chained game: what comes before its '=== chain n/m end' line."""
    return [b for _, b in sections(open(perf_log, encoding='utf-8', errors='replace').read())]


def counters(block):
    """The last card: line of a game's block (perf.log repeats it as the run goes on)."""
    m = re.findall(r'^card: async_reads=(\d+) async_writes=(\d+) done_wait=(\d+) done_vint=(\d+)', block, re.M)
    return dict(zip(('async_reads', 'async_writes', 'done_wait', 'done_vint'),
                    map(int, m[-1]))) if m else None


def card_writes(block):
    """[(vblank, files tried, failed)] of a game's perf.log "mcd:" lines that tried a card file."""
    m = re.findall(r'^mcd: vbl=(\d+) .* files=(\d+) fails=(\d+)', block, re.M)
    return [tuple(map(int, x)) for x in m if x[1] != '0']


def check_counters(name, need):
    """Verdict for a chain of games on the HLE BIOS: each game's card: counters must show every
    counter in NEED above 0 (a game that never used the card path, or one that hung before it,
    fails). Exit 0 OK, 1 a counter is 0."""
    blocks = chain_blocks(os.path.join(REPO, '.runs', name, 'perf.log'))
    bad = 0
    for i, b in enumerate(blocks, 1):
        c = counters(b) or {}
        missing = [k for k in need if not c.get(k)]
        bad += bool(missing)
        print(f'game {i}: {c or "no card calls"}' + (f'  FAIL: {", ".join(missing)} is 0' if missing else ''))
    print(f'card counters {name}: {"FAIL" if bad or not blocks else "OK"}')
    return 1 if bad or not blocks else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('name', help='the wsx.sh chain run to check (.runs/NAME)')
    ap.add_argument('--counters', metavar='A,B', help='check a chain on the HLE BIOS instead: '
                    'these counters (async_reads async_writes done_wait done_vint) must be above 0 in every game')
    args = ap.parse_args()
    if args.counters:
        return check_counters(args.name, args.counters.split(','))
    lib = tools.get('GAME_LIBRARY')

    tables = []
    for bios in ('bios', 'hle'):
        state = os.path.join(lib, 'states', f'card_io_{bios}.st')
        t = read_table(state) if os.path.isfile(state) else None
        if not t or t[-1][0] != 'done':
            print(f'card_io {args.name}: no complete result table from the {bios} run ({state})')
            return 2
        tables.append(dict(t))
    real, hle = tables

    problems = [f'{n}: real BIOS {real[n]}, HLE {hle.get(n)}' for n in real if real[n] != hle.get(n)]
    problems += [f'{n}: only in the HLE table' for n in hle if n not in real]

    blocks = chain_blocks(os.path.join(REPO, '.runs', args.name, 'perf.log'))
    c = [counters(b) for b in blocks]
    if len(c) != 3:
        problems.append(f'perf.log has {len(c)} chained games, expected 3')
    else:
        if c[0]:
            problems.append(f'the real BIOS run counted HLE card calls: {c[0]}')
        h = c[1] or {}
        # the program makes 5 asynchronous reads (4 stepping, 1 for _card_wait) and 4 writes
        if h.get('async_reads') != 5 or h.get('async_writes') != 4:
            problems.append(f'HLE async calls {h}, expected 5 reads and 4 writes')
        if not h.get('done_wait'):
            problems.append(f'no operation was finished by _card_wait: {h}')
        if not h.get('done_vint'):
            problems.append(f'no operation was finished by the vblank handler: {h}')
        # the first line is the game before's auto save at the return to the menu
        w = card_writes(blocks[2])[1:]
        if [x[1:] for x in w] != [(1, 1), (1, 0)] or not 300 <= w[1][0] < 1400:
            problems.append(f'failing card writes: (vblank, files, failed) = {w}, expected one that fails, then one '
                            'from vblank 300 on that works')

    for p in problems:
        print('FAIL', p)
    print(f'card_io {args.name}: {"FAIL" if problems else "OK"} ({len(real)} values compared'
          f'{"" if len(c) < 2 or not c[1] else ", HLE counters " + str(c[1])})')
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
