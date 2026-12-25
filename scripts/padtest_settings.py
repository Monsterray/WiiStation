#!/usr/bin/env python3
"""padtest_settings.py -- every controller setting, checked by what PadTest DX receives.

  padtest_settings.py chain OUT.TXT [CELLS]   write the chain (one boot runs every cell)
  padtest_settings.py buttons OUT.CFG         write the GameCube button slots the slot_* cells load
  padtest_settings.py judge RUN_DIR [CELLS]   one PASS/FAIL line per cell
  padtest_settings.py cells                   list the cells

The port and multitap matrix is padtest_dx.py; this file covers the settings beside it (PadAssign,
PadAutoAssign, AnalogAuto, PadMirror, Co-Op, RumbleEnabled, LightGun, LoadButtonSlot).
scripts/padtest_dx.sh --settings does the run. Needs a debug build: "gcpads" lets the script play four
GameCube pads, each pressing its buttons in an order of its own, so the order the ROM sees names the
pad; "irfake" is the light gun's pointer. CELLS is a comma list of names (default: all).
"""
import os
import re
import struct
import sys

import padtest_dx as dx

BIT = {n: i for i, n in enumerate(dx.BUTTONS)}
# controller-GC.c SWEEP_BUTTONS through the default GameCube mapping
GC_SWEEP = ['X', 'Sq', 'Cir', 'Tri', 'L1', 'R1', 'L2', 'R2', 'Start', 'Sel', 'Up', 'Down', 'Left', 'Right']
ALL = set(GC_SWEEP) | {'L3', 'R3'}
DPAD = {'Up', 'Down', 'Left', 'Right'}
FACE = {'Tri', 'Cir', 'X', 'Sq'}
# coop.c coop_layout_buttons: layout -> (buttons, sticks); 6 is CUSTOM, Coop1Buttons1 and
# Coop2Buttons1 as padtest_dx.sh sets them
LAYOUT = {
    0: (ALL, 'LR'),
    1: ({'L1', 'L2', 'L3', 'Sel'} | DPAD, 'L'),
    2: ({'R1', 'R2', 'R3', 'Start'} | FACE, 'R'),
    3: (DPAD | {'L3', 'R3'}, 'LR'),
    4: (FACE, ''),
    5: ({'L1', 'L2', 'R1', 'R2'}, ''),
}
CUSTOM = [({'L1', 'X', 'Up'}, 'L'), ({'R2', 'Sq', 'Start'}, 'R')]
VBLANKS = 304       # as a matrix cell: config tests, then one whole sweep
STICK = {'L': (0, 1), 'R': (2, 3)}
SWEEP, IDLE, GUN, GUN_OFF, MOUSE, RUMBLE, RUMBLE2 = (
    'pts_%s.txt' % n for n in ('sweep', 'idle', 'gun', 'gunoff', 'mouse', 'rumble', 'rumble2'))


def swapped(order, k):
    """order with the pair at k - 1 and k swapped (k > 0): pad k + 1's sweep, or button slot k's mapping."""
    o = list(order)
    if k > 0:
        o[k - 1], o[k] = o[k], o[k - 1]
    return o


def pads(*players, id=0x73):
    """A seat played by GameCube pads: players = (pad 0..3, buttons it may press, sticks it moves)."""
    seq = [set() for _ in GC_SWEEP]
    for pad, allowed, _ in players:
        for step, b in zip(seq, swapped(GC_SWEEP, pad)):
            step |= {b} & allowed
    return dict(id=id, seq=seq, sticks={s for p in players for s in p[2]})


def gc(pad, id=0x73):
    return pads((pad, ALL, 'LR'), id=id)


def rest(id=0x73):
    """A controller that answers and that nobody touches."""
    return dict(id=id, seq=[], sticks=set())


def scripted(id, sp, allowed, data=None):
    """A gun or mouse whose buttons script port sp's sweep presses; data = the reply after the buttons."""
    names = [dx.BUTTONS[b] for b in dx.sweep_order(sp)]
    return dict(id=id, seq=[{n} & allowed for n in names], sticks=set(), data=data)


def guncon(x, y):
    """The GunCon's X, Y for a pointer at x, y of 640 x 480 (PadSSSPSX.c UpdateState, NTSC)."""
    return struct.pack('<HH', int(x / 1.72 + 75), int(y / 2 + 25))


CELLS = []


def cell(name, want, *sets, script=SWEEP, ct=1, auto=0, **more):
    """want: {(port, slot): seat} for every seat that must answer; all others must be empty (None: motors only).
    PadAutoAssign=0 is the run's own setting (padtest_dx.sh): a chain line has 254 characters."""
    sets = list(sets)
    if 'PadType1=1' in sets and not auto and not any(s.startswith('PadAssign1=') for s in sets):
        sets.append('PadAssign1=0')     # an auto cell writes its choice into padAssign[], and it stays
    CELLS.append(dict(name=name, want=want, script=script,
                      sets=['PadAutoAssign=1'] * auto + ['ControllerType=%d' % ct] + sets, **more))


def taps(port, seats):
    return {(port, s): d for s, d in enumerate(seats)}


# The order is the chain's. First the cells that must run early in the boot: rumble (its proof is in tty.log,
# which holds 64 KiB and is full after a few cells), then those with Wii Remotes (nobody touches them, and
# WiiStation lets a still remote go after 300 s: WPAD_SetIdleTimeout, InputManager.cpp).
# RumbleEnabled: PadTest runs a motor while L3 or R3 is down (Z+A, Z+B on the pad), and tty.log has what the
# GameCube pads are told ("gcmotor", controller-GC.c). motors = {pad: does it run}. These cells run PadTest 1.1:
# DX sends a multitap's long read after each read, and on a plain port its bytes stop the motors again at once.
RUMBLE_SETS = ['PadType2=0', 'AnalogAuto=2']
cell('rumble_on', None, 'PadType1=1', *RUMBLE_SETS, 'RumbleEnabled=1', script=RUMBLE, motors={0: 1})
cell('rumble_off', None, 'PadType1=1', *RUMBLE_SETS, 'RumbleEnabled=0', script=RUMBLE, motors={0: 0})
cell('rumble_coop', None, 'PadType1=5', *RUMBLE_SETS, 'CoopPlayers1=2', 'RumbleEnabled=1', script=RUMBLE2, motors={0: 1, 1: 1})
# LightGun on port 2's Wii Remote; the GameCube pad on port 1 stays a pad. Buttons: psx-spx.
REMOTE2 = ['PadType1=1', 'PadType2=2', 'PadAssign2=0']
cell('gun_guncon', {(0, 0): gc(0, 0x41), (1, 0): scripted(0x63, 1, {'Start', 'Cir', 'X'}, guncon(320, 240))},
     *REMOTE2, 'LightGun=1', script=GUN, ct=0)
cell('gun_guncon_off_screen', {(0, 0): gc(0, 0x41), (1, 0): scripted(0x63, 1, {'Start', 'Cir', 'X'}, struct.pack('<HH', 1, 10))},
     *REMOTE2, 'LightGun=1', script=GUN_OFF, ct=0)
cell('gun_justifier', {(0, 0): gc(0, 0x41), (1, 0): scripted(0x31, 1, {'Start', 'X', 'Sq'})},
     *REMOTE2, 'LightGun=2', script=GUN, ct=0)
# The mouse's right and left buttons are bits 10 and 11 (L1, R1); bits 8 and 9 (L2, R2) are always 0, which
# reads as pressed (psx-spx "Sony Mouse Controller"; DuckStation and Mednafen send FCh at rest too)
cell('gun_mouse', {(0, 0): gc(0, 0x41), (1, 0): dict(scripted(0x12, 1, {'L1', 'R1'}, bytes([10, 6])), low={'L2', 'R2'})},
     *REMOTE2, 'LightGun=3', script=MOUSE, ct=0)
# As gun_guncon with the gun off: the same remote is a digital pad, with every button (no gun's mask)
cell('gun_disabled', {(0, 0): gc(0, 0x41), (1, 0): scripted(0x41, 1, ALL)}, *REMOTE2, 'LightGun=0', script=GUN, ct=0)
# PadLightgun1..10, each value
for off in (1, 2):
    cell('gun_port%d_off' % off, {(p, 0): rest(0x41 if p + 1 == off else 0x63) for p in range(2)},
         'PadType1=2', 'PadType2=2', 'LightGun=1', 'PadLightgun%d=0' % off, script=IDLE, ct=0)
for odd in (0, 1):
    cell('gun_taps_%s' % ('bd' if odd else 'ac'),
         {(p, s): rest(0x63 if s % 2 == odd else 0x41) for p in range(2) for s in range(4)},
         'PadType1=4', 'PadType2=4', 'LightGun=1', *['PadType%d=2' % k for k in range(3, 11)],
         *['PadLightgun%d=0' % (3 + 4 * p + s) for p in range(2) for s in range(4) if s % 2 != odd], script=IDLE, ct=0)
# PadAutoAssign=1, four GameCube pads and four Wii Remotes there: a multitap's slot A..D is pad 1..4,
# then the first free controller, GameCube first (PlugPAD.c auto_assign_controllers)
FOUR = [gc(p) for p in range(4)]
cell('auto_ports', {(0, 0): gc(0), (1, 0): gc(1)}, 'PadType1=0', 'PadType2=0', auto=1)
cell('auto_tap1', {**taps(0, FOUR), (1, 0): rest()}, 'PadType1=4', 'PadType2=0', auto=1)
cell('auto_tap2', {(0, 0): rest(), **taps(1, FOUR)}, 'PadType1=0', 'PadType2=4', auto=1)
cell('auto_taps', {**taps(0, FOUR), **taps(1, [rest()] * 4)}, 'PadType1=4', 'PadType2=4', auto=1)
# PadAssign1..10, each value 0..3
for r in range(4):
    cell('assign_ports_%d' % r, {(0, 0): gc(r), (1, 0): gc((r + 1) % 4)},
         'PadType1=1', 'PadType2=1', 'PadAssign1=%d' % r, 'PadAssign2=%d' % ((r + 1) % 4))
for r in range(4):
    a = [(s + r) % 4 for s in range(4)] + [(s + r + 1) % 4 for s in range(4)]
    cell('assign_taps_%d' % r, {**taps(0, map(gc, a[:4])), **taps(1, map(gc, a[4:]))},
         'PadType1=4', 'PadType2=4', *['PadAssign%d=%d' % (3 + i, v) for i, v in enumerate(a)],
         *['PadType%d=1' % k for k in range(7, 11)])      # auto_taps left Wii Remotes there
# AnalogAuto: the mode at power-on. Types 3 and 4 take no config command, so they stay in it. The ROM
# switches a DualShock to analog itself (44h): there the count of ID changes tells (41h then 73h, or 73h
# at once), and Config (1) cannot differ from Off (scripts/chains/analog_regress.txt has games for it).
for aa, ct, idb, changes in ((0, 1, 0x73, 2), (1, 1, 0x73, 2), (2, 1, 0x73, 1), (2, 0, 0x41, 1), (2, 2, 0x41, 1),
                             (0, 3, 0x41, 1), (2, 3, 0x73, 1), (0, 4, 0x41, 1), (2, 4, 0x53, 1)):
    seat = dict(gc(0, id=idb), changes=changes)
    if ct == 2 or idb == 0x53:      # Stick Pad: the stick presses the D-pad too; 53h moves the buttons
        seat['seq'] = None
    cell('analogauto%d_ct%d' % (aa, ct), {(0, 0): seat}, 'PadType1=1', 'PadType2=0', 'AnalogAuto=%d' % aa, ct=ct)
# PadMirror: a seat with no controller of its own plays port 1's; port 2 not when port 1 has a multitap
NONE_BD = ['PadType4=0', 'PadType5=0', 'PadType6=0']
cell('mirror_ports', {(0, 0): gc(0), (1, 0): gc(0)}, 'PadType1=1', 'PadType2=0', 'PadMirror=1')
cell('mirror_own_pad', {(0, 0): gc(0), (1, 0): gc(1)}, 'PadType1=1', 'PadType2=1', 'PadAssign2=1', 'PadMirror=1')
cell('mirror_tap1', taps(0, [gc(0)] * 4), 'PadType1=4', 'PadType2=0', 'PadMirror=1', *NONE_BD)
cell('mirror_taps', {**taps(0, [gc(0)] * 4), **taps(1, [gc(0)] * 4)}, 'PadType1=4', 'PadType2=4', 'PadMirror=1',
     *NONE_BD, *['PadType%d=0' % s for s in range(7, 11)])


# Co-Op: player n is the only one of CoopPlayers = n with a pad (types of the others None, or a remote
# nobody touches), and player n + 1 (not of 4) has a pad it must not play. Port 1 has n players, port 2 has 9 - n.
def last_player(port, n):
    pad = n % 4
    sets = ['CoopPlayers%d=%d' % (port, n), 'Coop%dAssign%d=%d' % (port, n, pad)]
    sets += ['Coop%dType%d=0' % (port, k) for k in range(1, min(n, 5))]
    sets += ['Coop%dType%d=1' % (port, k) for k in (n, n + 1) if 5 <= k <= 8 and n != 4]     # n = 4: no room (254 characters)
    return gc(pad), sets


for n in range(1, 9):
    (d1, s1), (d2, s2) = last_player(1, n), last_player(2, 9 - n)
    cell('coop_players_%d_%d' % (n, 9 - n), {(0, 0): d1, (1, 0): d2}, 'PadType1=5', 'PadType2=5', *s1, *s2)
for l in range(1, 7):
    l2 = 6 if l == 6 else 6 - l
    a, b = LAYOUT.get(l) or CUSTOM[0], LAYOUT.get(l2) or CUSTOM[1]
    cell('coop_layout_%d_%d' % (l, l2), {(0, 0): pads((0, *a)), (1, 0): pads((1, *b))}, 'PadType1=5', 'PadType2=5',
         'CoopPlayers1=1', 'CoopPlayers2=1', 'Coop1Layout1=%d' % l, 'Coop2Layout1=%d' % l2, 'Coop2Assign1=1')
cell('coop_merge', {(0, 0): pads((0, *LAYOUT[1]), (1, *LAYOUT[2])), (1, 0): pads((2, *LAYOUT[0]), (3, *LAYOUT[0]))},
     'PadType1=5', 'PadType2=5', 'CoopPlayers1=2', 'CoopPlayers2=2', 'Coop1Layout1=1', 'Coop1Layout2=2',
     'Coop2Assign1=2', 'Coop2Assign2=3')
# LoadButtonSlot: slot k of the file "buttons" writes has two buttons of the sweep swapped, as pad k + 2's
# sweep does; its Default is the built-in mapping (4), which Auto (5) takes for a game with no file of its own.
for v in range(6):
    seat = dict(gc(0), seq=[{b} for b in swapped(GC_SWEEP, v + 1 if v < 4 else 0)])
    cell('slot_%d' % v, {(0, 0): seat}, 'PadType1=1', 'PadType2=0', 'LoadButtonSlot=%d' % v)


def write_chain(path, cells):
    with open(path, 'w', newline='\n') as f:
        f.write('CHAIN\n# PadTest DX, the controller settings (scripts/padtest_settings.py chain)\n')
        for c in cells:
            line = '%d sd:/wiistation/%s %s' % (VBLANKS, c['script'], ' '.join(c['sets']))
            assert len(c['sets']) <= 17 and len(line) <= 254, c['name']     # CHAIN_SETS, chainLine (GamecubeMain.cpp)
            f.write('# %s\n%s\nsd:/wiistation/isos/Tests/%s\n' % (
                c['name'], line, 'PadTest\npadtest.cue' if 'motors' in c else 'PadTestDX\npadtest.cue'))


def write_buttons(path):
    """buttons/<GameCube>.cfg as PlugPAD.c write_slot has it: four slots, then the Default."""
    # The built-in mapping's button indexes (controller-GC.c config_default), in file order
    names = ['Sq', 'X', 'Cir', 'Tri', 'R1', 'L1', 'R2', 'L2', 'R3', 'L3', 'Left', 'Right', 'Up', 'Down', 'Start', 'Sel']
    index = dict(zip(names, [24, 23, 11, 12, 6, 5, 8, 7, 26, 25, 2, 3, 1, 4, 13, 14]))

    def slot(k):
        source = dict(zip(swapped(GC_SWEEP, k), GC_SWEEP))      # PlayStation button -> the one whose input it takes
        b = [index[source.get(n, n)] for n in names]
        return struct.pack('>16i5ifi', *b, 0, 1, 1, 0, 0, 1.0, 2)   # sticks, menu, inversions, sensitivity, fast forward
    ones = struct.pack('>i', 1)
    with open(path, 'wb') as f:
        f.write(b'WXG\x01' + b''.join(slot(k) for k in (1, 2, 3, 4)) + ones * 8 + slot(0) + ones * 2)


def first_presses(seq):
    """Every order of first presses the ROM may see of a repeated sequence, by where its count began."""
    out = []
    for r in range(len(seq)):
        seen, got = set(), []
        for step in seq[r:] + seq[:r]:
            if step - seen:
                got.append(frozenset(step - seen))
                seen |= step
        out.append(got)
    return out


def judge_seat(where, s, w, tap):
    if s['type'] != w['id'] or not s['polls']:
        return ['%s: id %02X, want %02X' % (where, s['type'], w['id'])]
    fails = []
    want_len = {0x31: 5}.get(w['id']) or dx.REPLY_LEN[w['id']]
    if s['reply_len'] != want_len:
        fails.append('%s: read %d bytes, want %d' % (where, s['reply_len'], want_len))
    if 'changes' in w and s['type_changes'] != w['changes']:
        fails.append('%s: %d ID changes, want %d' % (where, s['type_changes'], w['changes']))
    low = w.get('low', set())   # buttons whose bit is 0 in every reply
    up = {n for n in low if s['press'][BIT[n]] > 1 or s['reply'][4 - BIT[n] // 8] >> BIT[n] % 8 & 1}
    if up:
        fails.append('%s: %s not 0 all the time (presses %s, buttons %s)' % (
            where, '/'.join(sorted(up)), ' '.join('%s %d' % (n, s['press'][BIT[n]]) for n in sorted(low)), dx.hexs(s['reply'][3:5])))
    if w['seq'] is not None:
        pressed = {dx.BUTTONS[b] for b in range(16) if s['press'][b]} - low
        want = set().union(*w['seq'])
        if pressed != want:
            fails.append('%s: missing %s, extra %s' % (where, '/'.join(sorted(want - pressed)) or '-', '/'.join(sorted(pressed - want)) or '-'))
        elif want:
            at = {}
            for b, f in enumerate(s['first']):
                if f != dx.NO_FRAME and dx.BUTTONS[b] not in low:
                    at.setdefault(f, set()).add(dx.BUTTONS[b])
            got = [frozenset(at[f]) for f in sorted(at)]
            if got not in first_presses(w['seq']):
                fails.append('%s: pressed %s, want the cycle %s' % (
                    where, ' '.join('+'.join(sorted(g)) for g in got), ' '.join('+'.join(sorted(g)) for g in w['seq'] if g)))
    if w['id'] == 0x73:         # the ROM keeps the sticks of a 73h pad only
        for name, axes in STICK.items():
            for a in axes:
                lo, hi, n = s['axis_min'][a], s['axis_max'][a], dx.axis_values(s, a)
                if name in w['sticks'] and (lo, hi) == (0, 255) and n >= dx.LEAST_AXIS['gc']:
                    continue
                if name not in w['sticks'] and (lo, hi) == (128, 128):
                    continue
                fails.append('%s: %s %d..%d %d values, want %s' % (where, dx.AXES[a], lo, hi, n, 'a full sweep' if name in w['sticks'] else 'rest (128)'))
    if w.get('data') is not None and s['reply'][5:5 + len(w['data'])] != w['data']:
        fails.append('%s: data %s, want %s' % (where, dx.hexs(s['reply'][5:5 + len(w['data'])]), dx.hexs(w['data'])))
    if tap and s['long_reply'][0] != w['id']:
        fails.append('%s: long read id %02X, want %02X' % (where, s['long_reply'][0], w['id']))
    return fails


def judge_motors(tty, game, want):
    """{pad: runs}: every pad must have been asked to run its motor, and told to only with the setting on."""
    fails = []
    for pad, runs in want.items():
        seen = re.findall(r'gcmotor game=%d pad=%d asked=1 motor=(\d)' % (game, pad), tty)
        if not seen:
            fails.append('pad %d: the game never reached its motor' % (pad + 1))
        elif set(seen) != {str(runs)}:
            fails.append('pad %d: motor told %s, want %d' % (pad + 1, '/'.join(sorted(set(seen))), runs))
    return fails


def judge(st, c):
    fails = []
    for p in range(2):
        tap = 'PadType%d=4' % (p + 1) in c['sets']
        if bool(st['ports'][p]['tap']) != tap:
            fails.append('port %d: multitap %s, want %s' % (p + 1, st['ports'][p]['tap'], int(tap)))
        for s in range(dx.SLOTS):
            where = 'port %d%s' % (p + 1, 'ABCD'[s] if tap else '' if s == 0 else ' address %02X' % (s + 1))
            seat = st['slots'][p][s]
            fails += judge_seat(where, seat, c['want'][p, s], tap) if (p, s) in c['want'] else dx.judge_empty(where, seat, tap)
    return fails


def pick(names):
    if not names:
        return CELLS
    out = [c for c in CELLS if c['name'] in names.split(',')]
    if len(out) != len(names.split(',')):
        sys.exit('unknown cell in %s' % names)
    return out


def main():
    a = sys.argv[1:]
    if not a or a[0] not in ('cells', 'chain', 'buttons', 'judge') or (a[0] != 'cells' and len(a) < 2):
        print(__doc__)
        return 2
    if a[0] == 'buttons':
        write_buttons(a[1])
        return 0
    cells = pick(a[2] if len(a) > 2 and a[2] != '-v' else '')
    if a[0] == 'cells':
        for c in CELLS:
            print('%-22s %s' % (c['name'], ' '.join(c['sets'])))
        return 0
    if a[0] == 'chain':
        write_chain(a[1], cells)
        return 0
    try:
        with open(os.path.join(a[1], 'tty.log'), errors='replace') as f:
            tty = f.read()
    except OSError:
        tty = ''
    bad = 0
    for i, c in enumerate(cells):
        try:
            if 'motors' in c:       # PadTest 1.1 leaves no status block
                fails = judge_motors(tty, i + 1, c['motors'])
            else:
                with open(os.path.join(a[1], 'vram_%02d.bin' % (i + 1)), 'rb') as f:
                    st = dx.decode(f.read())
                fails = judge(st, c)
                if '-v' in a:
                    dx.show(st, verbose=False)
        except (OSError, ValueError) as e:
            fails = [str(e)]
        bad += bool(fails)
        print('%-22s %s' % (c['name'], 'PASS' if not fails else 'FAIL: ' + '; '.join(fails)))
    print('settings: %d/%d cells PASS' % (len(cells) - bad, len(cells)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
