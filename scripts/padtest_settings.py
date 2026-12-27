#!/usr/bin/env python3
"""padtest_settings.py -- every controller setting, checked by what PadTest DX receives.

  padtest_settings.py chain OUT.TXT [CELLS]   write the chain (one boot runs every cell)
  padtest_settings.py remotes OUT.TXT [CELLS] write what the fake Wii Remotes do in that chain (fake_wiimote.py --script)
  padtest_settings.py buttons OUT.CFG         write the GameCube button slots the slot_* cells load
  padtest_settings.py judge RUN_DIR [CELLS]   one PASS/FAIL line per cell
  padtest_settings.py cells                   list the cells

The port and multitap matrix is padtest_dx.py; this file covers the settings beside it (PadAssign,
PadAutoAssign, AnalogAuto, PadMirror, Co-Op, RumbleEnabled, LightGun, LoadButtonSlot).
scripts/padtest_dx.sh --settings does the run. Needs a debug build: "gcpads" lets the script play four
GameCube pads, each pressing its buttons in an order of its own, so the order the ROM sees names the
pad; "irfake" is a light gun's pointer. The wm_ cells are played by fake Wii Remotes from outside, through
libogc's WPAD: wii-bench's fake_wiimote.py (FAKE_WIIMOTE in ~/wii-tools.env). CELLS is a comma list of names; default: all but the
wm_ cells; remotes: the wm_ cells (padtest_dx.sh --remotes).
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
SWEEP, SWEEP1, IDLE, GUN, MOUSE, RUMBLE, RUMBLE2, DROP, DROP_SHORT, REMOTE, DUMPED, REMOTE_MOUSE, REMOTE_IDLE = (
    'pts_%s.txt' % n for n in ('sweep', 'sweep1', 'idle', 'gun', 'mouse', 'rumble', 'rumble2', 'drop', 'drop_short',
                               'remote', 'remote_dumps', 'remote_mouse', 'remote_idle'))
# The vblanks of the scripts' "dump" lines: dump k of game g is vram_gNN.bin (k = 0) or vram_gNN_dKK.bin (k + 1)
DUMPS = {DUMPED: [100, 140, 150, 200, 250], REMOTE_MOUSE: [95, 122, 129, 136, 190, 222, 229, 236], REMOTE_IDLE: [18600],
         DROP: [175, 195], DROP_SHORT: [175, 195]}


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
# which holds 64 KiB and is full after a few cells), then those with Wii Remotes (most are not touched, and
# WiiStation lets a still remote go after 300 s: WPAD_SetIdleTimeout, InputManager.cpp).
# RumbleEnabled: PadTest runs a motor while L3 or R3 is down (Z+A, Z+B on the pad), and tty.log has what the
# GameCube pads are told ("gcmotor", controller-GC.c). motors = {pad: does it run}. These cells run PadTest 1.1:
# DX sends a multitap's long read after each read, and on a plain port its bytes stop the motors again at once.
RUMBLE_SETS = ['PadType2=0', 'AnalogAuto=2']
cell('rumble_on', None, 'PadType1=1', *RUMBLE_SETS, 'RumbleEnabled=1', script=RUMBLE, motors={0: 1})
cell('rumble_off', None, 'PadType1=1', *RUMBLE_SETS, 'RumbleEnabled=0', script=RUMBLE, motors={0: 0})
cell('rumble_coop', None, 'PadType1=5', *RUMBLE_SETS, 'CoopPlayers1=2', 'RumbleEnabled=1', script=RUMBLE2, motors={0: 1, 1: 1})
# The wm_ cells: four fake Wii Remotes outside the emulator (wii-bench's fake_wiimote.py, FAKE_WIIMOTE), which libogc's
# WPAD and gc_input/ see as real ones. remote = [(vblank of the cell, command of fake_wiimote.py)]; it waits for
# the "vbltick" line of that vblank, so the input is timed by the guest. From wm_plug on, remote 2 has a Nunchuk
# and remote 3 a Classic Controller. Buttons: the drivers' default mapping (controller-WiimoteNunchuk.c, -Classic.c).
WM = [('1', 'X'), ('2', 'Cir'), ('Plus', 'R1'), ('Minus', 'L1'), ('Home', 'Start'), ('Up', 'Left'), ('Down', 'Right'),
      ('Right', 'Up'), ('Left', 'Down'), ('A', None), ('B', None)]
NUNCHUK = [('Left', 'Sq'), ('Down', 'X'), ('Right', 'Cir'), ('Up', 'Tri'), ('A', 'R1'), ('Z on=nunchuk', 'L1'), ('B', 'R2'),
           ('C on=nunchuk', 'L2'), ('Minus', 'Start'), ('Plus', 'Sel')]
CLASSIC = [(b + ' on=classic', ps) for b, ps in (
    ('Y', 'Sq'), ('B', 'X'), ('A', 'Cir'), ('X', 'Tri'), ('R', 'R1'), ('L', 'L1'), ('ZR', 'R2'), ('ZL', 'L2'), ('Left', 'Left'),
    ('Right', 'Right'), ('Up', 'Up'), ('Down', 'Down'), ('Plus', 'Start'), ('Minus', 'Sel'))]
CORNERS = [(1, 0), (-1, 0), (0, 1), (0, -1), (0, 0)]


def presses(v, n, buttons, hold=10):
    """Remote n presses each button for `hold` vblanks, 10 apart, from vblank v on."""
    out = []
    for i, b in enumerate(buttons):
        out += [(v + i * (hold + 10), 'hold %s remote=%d' % (b, n)), (v + i * (hold + 10) + hold, 'release %s remote=%d' % (b, n))]
    return out


def sticks(v, n, *on):
    return [(v + 10 * i, 'stick %d %d on=%s remote=%d' % (x, y, o, n)) for i, (x, y) in enumerate(CORNERS) for o in on]


def played(id, names, ends='', once=True):
    """A seat a remote plays: these PlayStation buttons in this order, each once, and the sticks named in ends
    at rest and at both ends, with no value between."""
    return dict(id=id, seq=[{n} for n in names if n], sticks=set(), ends=ends, once=once)


def look(id, **more):
    return dict(id=id, seq=None, sticks=None, **more)


def aimed(x, y):
    """The GunCon's X, Y for fake_wiimote's "point x y": libogc's ir.x, ir.y is 314.3 + 339.3 x, 191.4 + 272.3 y,
    within 14 and 10 pixels (wii-bench docs/targets.md); guncon() turns that into within 9 and 6."""
    gx, gy = struct.unpack('<HH', guncon(314.3 + 339.3 * x, 191.4 + 272.3 * y))
    return look(0x63, near=[(0, '<H', gx - 9, gx + 9), (2, '<H', gy - 6, gy + 6)])


OFF_SCREEN = struct.pack('<HH', 1, 10)
ONE = ['PadType1=2', 'PadType2=0', 'PadAssign1=0']      # Wii Remote 1 alone, on port 1
TAP = ['PadType1=4', 'PadType2=0'] + ['PadType%d=2' % k for k in (3, 4, 5, 6)] + ['PadAssign%d=%d' % (k, k - 3) for k in (3, 4, 5, 6)]
# Dolphin sends nothing from two or more remotes until each has connected again: "reconnect" (4 s). Each
# remote then presses a button of its own.
cell('wm_connect', taps(0, [played(0x73, [b]) for b in ('X', 'Cir', 'R1', 'L1')]), *TAP, script=REMOTE, vblanks=560,
     remote=[(60, 'reconnect')] + [(400, 'hide remote=%d' % n) for n in (1, 2, 3, 4)]
     + [r for n, b in enumerate(('1', '2', 'Plus', 'Minus'), 1) for r in presses(400 + 20 * n, n, [b])])
cell('wm_buttons', {(0, 0): played(0x73, [p for _, p in WM])}, *ONE, 'LightGun=0', script=REMOTE,
     remote=presses(60, 1, [b for b, _ in WM]))
# The gun takes B, A and 1 of the remote itself; the other buttons must do nothing
cell('wm_guncon', {(0, 0): dict(aimed(.3, -.2), seq=[{'Cir'}, {'Start'}, {'X'}], once=True)}, *ONE, 'LightGun=1', script=DUMPED, ct=0,
     remote=[(60, 'point 0 0 remote=1'), (110, 'point -0.6 -0.5 remote=1'), (160, 'point 0.6 0.25 remote=1'), (210, 'hide remote=1'),
             (255, 'point 0.3 -0.2 remote=1')] + presses(62 + 3, 1, ['B', 'A', '1', '2', 'Plus', 'Minus', 'Up']),
     looks={100: aimed(0, 0), 150: aimed(-.6, -.5), 200: aimed(.6, .25), 250: look(0x63, data=OFF_SCREEN)})
cell('wm_justifier', {(0, 0): played(0x31, ['X', 'Start'])}, *ONE, 'LightGun=2', script=REMOTE, ct=0,
     remote=presses(60, 1, ['1', '2', 'Plus', 'Minus', 'Up', 'Home']) + [(200, 'hide remote=1')])
# The mouse: right and down while the pointer goes there, left and up on the way back, 0 at rest. How long after its command
# the pointer moves is host time, so it glides for 50 vblanks, a step each, and three looks fall within them: each must
# show movement in that direction or none, and one of them movement on both axes.
def glide(v, x0, y0, x1, y1, steps=50):
    return [(v + i, 'point %.3f %.3f remote=1' % (x0 + (x1 - x0) * (i + 1) / steps, y0 + (y1 - y0) * (i + 1) / steps)) for i in range(steps)]


STILL = look(0x12, data=bytes(2))
cell('wm_mouse', {(0, 0): dict(played(0x12, ['L1', 'R1']), data=bytes(2), low={'L2', 'R2'})}, *ONE, 'LightGun=3', script=REMOTE_MOUSE, ct=0,
     remote=[(60, 'point -0.5 -0.5 remote=1')] + glide(100, -.5, -.5, .5, .3) + glide(200, .5, .3, -.5, -.5)
     + presses(260, 1, ['Minus', 'Plus']) + [(300, 'hide remote=1')], vblanks=320,
     looks={95: STILL, 190: STILL, **{v: look(0x12, near=[(0, '<b', 0, 127), (1, '<b', 0, 127)]) for v in (122, 129, 136)},
            **{v: look(0x12, near=[(0, '<b', -128, 0), (1, '<b', -128, 0)]) for v in (222, 229, 236)}},
     moved=[(122, 129, 136), (222, 229, 236)])
# The connection drops in the game (Dolphin's hotkey) with a button down, and comes back: by the hotkey, or by a button of
# the remote. links = {vblank: what WPAD_Probe says of remote 1, 2, ..}: -1 gone, 0 there. While it is gone the port is empty
# (gone: no /ACK, the ROM reads FFh; PadSSSPSX.c host_vblank), and then the same pad again, nothing pressed. The ROM
# keeps its press counts, but starts the order of the presses again for a controller that comes back (order).
def gone(*names):
    return dict(gone=set(names))


AT_REST = look(0x41, buttons=b'\xff\xff')
cell('wm_drop', {(0, 0): dict(played(0x41, ['X', 'Cir']), order=[{'Cir'}])}, *ONE, 'LightGun=0', script=DUMPED, ct=0,
     remote=[(60, 'hold 1 remote=1'), (70, 'connection remote=1'), (105, 'release 1 remote=1'), (110, 'connection remote=1')]
     + presses(220, 1, ['2']), links={100: [-1], 200: [0]}, looks={100: gone('X'), 200: AT_REST})
# The same with a DualShock, which the ROM puts in analog mode: 73h again after it, sticks centered
REST73 = look(0x73, buttons=b'\xff\xff', data=b'\x80' * 4)
cell('wm_drop_ds', {(0, 0): dict(played(0x73, ['X', 'Cir']), order=[{'Cir'}])}, *ONE, 'LightGun=0', script=DUMPED, ct=1,
     remote=[(60, 'hold 1 remote=1'), (70, 'connection remote=1'), (105, 'release 1 remote=1'), (110, 'connection remote=1')]
     + presses(220, 1, ['2']), links={100: [-1], 200: [0]}, looks={100: gone('X'), 200: REST73})
# The button that wakes a remote is down when its pad comes back, within the ROM's config test or after it, and the ROM leaves
# presses during that test out of the order: no order here (None). The looks say which button came first.
cell('wm_wake', {(0, 0): dict(played(0x41, ['X', 'Cir'], once=False), order=None)}, *ONE, 'LightGun=0', script=DUMPED, ct=0,
     remote=[(50, 'connection remote=1')] + presses(150, 1, ['1'], hold=90) + presses(260, 1, ['2'], hold=20),
     links={140: [-1], 250: [0]}, looks={140: gone(), 200: look(0x41, buttons=b'\xff\xbf')})
# One remote of a multitap: only its slot goes empty, and the others play on. changes: the ROM counts each change of a
# seat's ID, no answer included, so 1 is a seat that answered from start to end and 2 one that was empty once
cell('wm_drop_tap', taps(0, [dict(played(0x41, ['Cir', 'X']), changes=1), dict(played(0x41, ['X', 'Cir']), order=[{'Cir'}], changes=2),
                             dict(played(0x41, ['R1']), changes=1), dict(played(0x41, ['L1']), changes=1)]),
     *TAP, 'LightGun=0', script=DUMPED, ct=0, vblanks=360,
     remote=presses(60, 2, ['1']) + [(75, 'connection remote=2')] + presses(110, 1, ['2']) + [(155, 'connection remote=2')]
     + presses(260, 2, ['2']) + presses(280, 1, ['1']) + presses(300, 3, ['Plus']) + presses(320, 4, ['Minus']),
     links={150: [0, -1, 0, 0], 250: [0, 0, 0, 0]}, looks={150: taps(0, [AT_REST, gone('X'), AT_REST, AT_REST]), 250: taps(0, [AT_REST] * 4)})
# Two remotes in a Co-Op pad: it stays while one of them is there, goes with the last, and comes back with the first
cell('wm_drop_coop', {(0, 0): dict(played(0x41, ['X', 'Cir', 'R1', 'L1']), order=[{'R1'}, {'L1'}], changes=2)},
     'PadType1=5', 'PadType2=0', 'CoopPlayers1=2', *['Coop1%s%d=%d' % (k, n, v) for n in (1, 2) for k, v in (('Type', 2), ('Assign', n - 1), ('Layout', 0))],
     'LightGun=0', script=DUMPED, ct=0, vblanks=480,
     remote=presses(60, 1, ['1']) + [(75, 'connection remote=1')] + presses(120, 2, ['2']) + [(160, 'connection remote=2'),
             (255, 'connection remote=1')] + presses(340, 1, ['Plus']) + [(365, 'connection remote=2')] + presses(455, 2, ['Minus']),
     links={150: [-1, 0], 250: [-1, -1], 335: [0, -1], 450: [0, 0]}, looks={150: dict(AT_REST, changes=1), 250: gone('X', 'Cir')})
# WPAD_SetIdleTimeout(300), InputManager.cpp: over five minutes, so only when it is named
cell('wm_idle', {(0, 0): dict(played(0x41, ['X', 'Cir'], once=False), order=None)}, *ONE, 'LightGun=0', script=REMOTE_IDLE, ct=0, vblanks=18900, named=True,
     remote=presses(60, 1, ['1']) + presses(18650, 1, ['2'], hold=90), links={17000: [0], 18600: [-1], 18800: [0]}, looks={18600: gone('X')})
# LightGun with the pointer and the buttons of the input script (irfake, sweep), which the fake remotes cannot do: a
# pointer exact to the pixel (GunCon X/Y and the mouse's movement to the byte), and all 14 buttons through the gun's mask.
# On port 2's Wii Remote; the GameCube pad on port 1 stays a pad. Buttons: psx-spx.
REMOTE2 = ['PadType1=1', 'PadType2=2', 'PadAssign2=0']
cell('gun_guncon', {(0, 0): gc(0, 0x41), (1, 0): scripted(0x63, 1, {'Start', 'Cir', 'X'}, guncon(320, 240))},
     *REMOTE2, 'LightGun=1', script=GUN, ct=0)
# The mouse's right and left buttons are bits 10 and 11 (L1, R1); bits 8 and 9 (L2, R2) are always 0, which
# reads as pressed (psx-spx "Sony Mouse Controller"; DuckStation and Mednafen send FCh at rest too)
cell('gun_mouse', {(0, 0): gc(0, 0x41), (1, 0): dict(scripted(0x12, 1, {'L1', 'R1'}, bytes([10, 6])), low={'L2', 'R2'})},
     *REMOTE2, 'LightGun=3', script=MOUSE, ct=0)
# PadLightgun1..10, each value
for off in (1, 2):
    cell('gun_port%d_off' % off, {(p, 0): rest(0x41 if p + 1 == off else 0x63) for p in range(2)},
         'PadType1=2', 'PadType2=2', 'LightGun=1', 'PadLightgun%d=0' % off, script=IDLE, ct=0)
for odd in (0, 1):
    cell('gun_taps_%s' % ('bd' if odd else 'ac'),
         {(p, s): rest(0x63 if s % 2 == odd else 0x41) for p in range(2) for s in range(4)},
         'PadType1=4', 'PadType2=4', 'LightGun=1', *['PadType%d=2' % k for k in range(3, 11)],
         *['PadLightgun%d=0' % (3 + 4 * p + s) for p in range(2) for s in range(4) if s % 2 != odd], script=IDLE, ct=0)
# Extensions plugged in while the game runs, with all four remotes in seats: the seat takes the new driver (wpad_seats_follow, PlugPAD.c)
cell('wm_plug', taps(0, [played(0x73, [b], once=False) for b in ('X', 'L2', 'Cir', 'Cir')]), *TAP, 'LightGun=0', script=REMOTE,
     remote=[(60, 'ext nunchuk remote=2'), (60, 'ext classic remote=3')] + presses(180, 1, ['1']) + presses(200, 2, ['C on=nunchuk'])
     + presses(220, 3, ['A on=classic']) + presses(240, 4, ['2']))
cell('wm_nunchuk', {(0, 0): played(0x73, [p for _, p in NUNCHUK], 'L')}, 'PadType1=2', 'PadType2=0', 'PadAssign1=1', 'LightGun=0',
     script=REMOTE, needs='wm_plug', vblanks=360, remote=presses(60, 2, [b for b, _ in NUNCHUK]) + sticks(270, 2, 'nunchuk'))
cell('wm_classic', {(0, 0): played(0x73, [p for _, p in CLASSIC], 'LR')}, 'PadType1=2', 'PadType2=0', 'PadAssign1=2', 'LightGun=0',
     script=REMOTE, needs='wm_plug', vblanks=440, remote=presses(60, 3, [b for b, _ in CLASSIC]) + sticks(350, 3, 'classic', 'classic-right'))
cell('wm_swap', {(0, 0): played(0x73, ['L1', 'Cir', 'L2'], once=False)}, 'PadType1=2', 'PadType2=0', 'PadAssign1=1', 'LightGun=0',
     script=REMOTE, needs='wm_plug', vblanks=360, remote=presses(60, 2, ['Z on=nunchuk']) + [(85, 'ext classic remote=2')]
     + presses(180, 2, ['A on=classic']) + [(205, 'ext nunchuk remote=2')] + presses(310, 2, ['C on=nunchuk']))
# PadAutoAssign with no GameCube pad: the Classic Controller first, then the Nunchuk, then plain remotes (controller_ts, PlugPAD.c)
cell('wm_auto_ports', {(0, 0): played(0x73, ['Cir']), (1, 0): played(0x73, ['L2'])}, 'PadType1=0', 'PadType2=0', 'LightGun=0', auto=1,
     script=REMOTE, needs='wm_plug', remote=presses(100, 3, ['A on=classic']) + presses(130, 2, ['C on=nunchuk'])
     + presses(160, 1, ['1']) + presses(190, 4, ['1']))
cell('wm_auto_tap', taps(0, [played(0x73, [b]) for b in ('Cir', 'L2', 'X', 'R1')]), 'PadType1=4', 'PadType2=0', 'LightGun=0', auto=1,
     script=REMOTE, needs='wm_plug', remote=presses(100, 3, ['A on=classic']) + presses(130, 2, ['C on=nunchuk'])
     + presses(160, 1, ['1']) + presses(190, 4, ['Plus']))
# Pulled out while the game runs: each seat goes on as a plain remote. Then plugged in again, as a Co-Op player's
cell('wm_pull', taps(0, [played(0x73, b, once=False) for b in (['X'], ['L2', 'Cir'], ['Cir', 'X'], ['Cir'])]), *TAP, 'LightGun=0',
     script=REMOTE, needs='wm_plug', remote=presses(60, 2, ['C on=nunchuk']) + presses(60, 3, ['A on=classic'])
     + [(90, 'ext none remote=2'), (90, 'ext none remote=3')] + presses(180, 1, ['1']) + presses(200, 2, ['2']) + presses(220, 3, ['1'])
     + presses(240, 4, ['2']))
cell('wm_plug_coop', {(0, 0): played(0x73, ['Cir', 'L2'], once=False)}, 'PadType1=5', 'PadType2=0', 'CoopPlayers1=1', 'Coop1Type1=2',
     'Coop1Assign1=1', 'Coop1Layout1=0', 'LightGun=0', script=REMOTE, needs='wm_pull',
     remote=presses(60, 2, ['2']) + [(90, 'ext nunchuk remote=2')] + presses(200, 2, ['C on=nunchuk']))
# PadAutoAssign=1, four GameCube pads and four Wii Remotes there: a multitap's slot A..D is pad 1..4,
# then the first free controller, GameCube first. A plain port 1 beside a multitap on port 2 goes first: it has pad 1,
# slots A..C have pads 2..4, and slot D gets a Wii Remote (PlugPAD.c auto_assign_controllers)
FOUR = [gc(p) for p in range(4)]
cell('auto_ports', {(0, 0): gc(0), (1, 0): gc(1)}, 'PadType1=0', 'PadType2=0', auto=1)
cell('auto_tap1', {**taps(0, FOUR), (1, 0): rest()}, 'PadType1=4', 'PadType2=0', auto=1)
cell('auto_tap2', {(0, 0): gc(0), **taps(1, [gc(1), gc(2), gc(3), rest()])}, 'PadType1=0', 'PadType2=4', auto=1)
# The same with one GameCube pad: port 1 has it, and the four slots get the Wii Remotes
cell('auto_tap2_one', {(0, 0): gc(0), **taps(1, [rest()] * 4)}, 'PadType1=0', 'PadType2=4', auto=1, script=SWEEP1)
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
# GameCube pad 1 is unplugged after its first sweep, for 20 vblanks: 8 missed scans and 12 of the 15 vblanks of grace, so
# the pad is at rest and the port never empty (changes, as in wm_drop_tap). For 40 vblanks: empty, and back for a second
# sweep. A port 2 that mirrors port 1 goes and comes back with it.
SWEPT = gone(*GC_SWEEP)
cell('drop_short', {(0, 0): dict(gc(0, 0x41), changes=1)}, 'PadType1=1', 'PadType2=0', script=DROP_SHORT, ct=0, vblanks=370,
     looks={175: AT_REST, 195: AT_REST})
cell('drop_long', {(0, 0): dict(gc(0, 0x41), changes=2)}, 'PadType1=1', 'PadType2=0', script=DROP, ct=0, vblanks=370,
     looks={175: AT_REST, 195: SWEPT})
cell('mirror_drop', {(p, 0): dict(gc(0, 0x41), changes=2) for p in range(2)}, 'PadType1=1', 'PadType2=0', 'PadMirror=1', script=DROP, ct=0,
     vblanks=370, looks={175: {(p, 0): AT_REST for p in range(2)}, 195: {(p, 0): SWEPT for p in range(2)}})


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
            line = '%d sd:/wiistation/%s %s' % (c.get('vblanks', VBLANKS), c['script'], ' '.join(c['sets']))
            assert len(c['sets']) <= 17 and len(line) <= 254, c['name']     # CHAIN_SETS, chainLine (GamecubeMain.cpp)
            f.write('# %s\n%s\nsd:/wiistation/isos/Tests/%s\n' % (
                c['name'], line, 'PadTest\npadtest.cue' if 'motors' in c else 'PadTestDX\npadtest.cue'))


def write_remotes(path, cells):
    """The fake_wiimote.py script that plays the wm_ cells of this chain; empty when there are none."""
    out = []
    for g, c in enumerate(cells, 1):
        last = None
        for v, cmd in sorted(c.get('remote', []), key=lambda r: r[0]):      # stable: one vblank's commands keep their order
            assert v % (1 if c['script'] == REMOTE_MOUSE else 5) == 0 and v < c.get('vblanks', VBLANKS), (c['name'], v)
            if v != last:
                # the first wait of a cell covers the cells before it, the next ones at most the 5 minutes of wm_idle
                out.append('wait_line "pts game=%d vbl=%d " timeout=%d' % (g, v, 900 if last is None or v - last > 1000 else 60))
                last = v
            out.append(cmd)
    with open(path, 'w', newline='\n') as f:
        f.write(''.join(l + '\n' for l in (['wait_connected timeout=300'] if out else []) + out))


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
            order = w.get('order', w['seq'])
            if order is not None and got not in first_presses(order):
                fails.append('%s: pressed %s, want the cycle %s' % (
                    where, ' '.join('+'.join(sorted(g)) for g in got), ' '.join('+'.join(sorted(g)) for g in order if g)))
    if w.get('once'):
        many = ['%s %d' % (dx.BUTTONS[b], n) for b, n in enumerate(s['press']) if n > 1 and dx.BUTTONS[b] not in low]
        if many:
            fails.append('%s: pressed more than once: %s' % (where, ' '.join(many)))
    if w['id'] == 0x73 and w['sticks'] is not None:         # the ROM keeps the sticks of a 73h pad only
        for name, axes in STICK.items():
            for a in axes:
                lo, hi, n = s['axis_min'][a], s['axis_max'][a], dx.axis_values(s, a)
                if name in w.get('ends', ''):
                    seen = [v for v in range(256) if s['seen'][a * 32 + v // 8] >> v % 8 & 1]
                    if seen != [0, 128, 255]:
                        fails.append('%s: %s read %s, want 0 128 255' % (where, dx.AXES[a], ' '.join(map(str, seen))))
                    continue
                if name in w['sticks'] and (lo, hi) == (0, 255) and n >= dx.LEAST_AXIS['gc']:
                    continue
                if name not in w['sticks'] and (lo, hi) == (128, 128):
                    continue
                fails.append('%s: %s %d..%d %d values, want %s' % (where, dx.AXES[a], lo, hi, n, 'a full sweep' if name in w['sticks'] else 'rest (128)'))
    if w.get('data') is not None and s['reply'][5:5 + len(w['data'])] != w['data']:
        fails.append('%s: data %s, want %s' % (where, dx.hexs(s['reply'][5:5 + len(w['data'])]), dx.hexs(w['data'])))
    if 'buttons' in w and s['reply'][3:5] != w['buttons']:
        fails.append('%s: buttons %s, want %s' % (where, dx.hexs(s['reply'][3:5]), dx.hexs(w['buttons'])))
    for off, fmt, lo, hi in w.get('near', []):
        v, = struct.unpack_from(fmt, s['reply'], 5 + off)
        if not lo <= v <= hi:
            fails.append('%s: data byte %d is %d, want %d..%d' % (where, off, v, lo, hi))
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


def seat_name(p, s, tap):
    return 'port %d%s' % (p + 1, 'ABCD'[s] if tap else '' if s == 0 else ' address %02X' % (s + 1))


def judge(st, c):
    fails = []
    for p in range(2):
        tap = 'PadType%d=4' % (p + 1) in c['sets']
        if bool(st['ports'][p]['tap']) != tap:
            fails.append('port %d: multitap %s, want %s' % (p + 1, st['ports'][p]['tap'], int(tap)))
        for s in range(dx.SLOTS):
            where = seat_name(p, s, tap)
            seat = st['slots'][p][s]
            fails += judge_seat(where, seat, c['want'][p, s], tap) if (p, s) in c['want'] else dx.judge_empty(where, seat, tap)
    return fails


def judge_looks(run, game, c):
    """The status blocks saved while the cell ran: looks = {vblank: port 1's seat, or {(port, slot): seat}}, moved = groups of
    vblanks with a mouse movement in at least one, and the remotes' connections (links) in the "vbltick" lines of Dolphin's log."""
    fails, moves = [], {}
    if 'links' in c:
        with open(os.path.join(run, 'dolphin.log'), errors='replace') as f:
            seen = dict(re.findall(r'pts game=%d vbl=(\d+) wpad=([-\d,]+)' % game, f.read()))
        for v, want in c['links'].items():
            got = seen.get(str(v), '').split(',')[:len(want)]
            if got != [str(n) for n in want]:
                fails.append('vblank %d: WPAD says %s of the remotes, want %s' % (v, ','.join(got) or 'nothing', ','.join(map(str, want))))
    for v, seats in c.get('looks', {}).items():
        k = DUMPS[c['script']].index(v)
        with open(os.path.join(run, 'vram_g%02d%s.bin' % (game, '_d%02d' % (k + 1) if k else '')), 'rb') as f:
            st = dx.decode(f.read())
        moves[v] = st['slots'][0][0]['reply'][5:7]
        for (p, slot), w in (seats if (0, 0) in seats else {(0, 0): seats}).items():
            tap = 'PadType%d=4' % (p + 1) in c['sets']
            where, s = 'vblank %d %s' % (v, seat_name(p, slot, tap)), st['slots'][p][slot]
            if 'gone' not in w:
                fails += judge_seat(where, s, w, tap)
                continue
            fails += dx.judge_empty(where, dict(s, polls=0), tap)       # the ROM keeps the counts from before
            pressed = {dx.BUTTONS[b] for b in range(16) if s['press'][b]}
            if pressed != w['gone']:
                fails.append('%s: pressed %s before the drop, want %s' % (where, '/'.join(sorted(pressed)) or 'none', '/'.join(sorted(w['gone'])) or 'none'))
    for group in c.get('moved', []):
        if not any(all(moves[v]) for v in group):
            fails.append('vblanks %s: the mouse did not move both ways' % ', '.join(map(str, group)))
    return fails


def pick(names):
    """The cells to run, in the chain's order. A wm_ cell brings wm_connect, and the cell its extensions come from."""
    if names in ('', 'remotes'):    # two runs: a chain has at most 64 games (GamecubeMain.cpp), and only one needs the tool
        want = {c['name'] for c in CELLS if ('remote' in c) == (names == 'remotes') and not c.get('named')}
    else:
        want = set(names.split(','))
    if want - {c['name'] for c in CELLS}:
        sys.exit('unknown cell in %s' % names)
    for c in reversed(CELLS):       # backward: a cell that is needed may need one before it
        if c['name'] in want and 'needs' in c:
            want.add(c['needs'])
    if any(c['name'] in want and 'remote' in c for c in CELLS):
        want.add('wm_connect')
    return [c for c in CELLS if c['name'] in want]


def main():
    a = sys.argv[1:]
    if not a or a[0] not in ('cells', 'chain', 'remotes', 'buttons', 'judge') or (a[0] != 'cells' and len(a) < 2):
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
    if a[0] == 'remotes':
        write_remotes(a[1], cells)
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
                fails = judge_looks(a[1], i + 1, c) + judge(st, c)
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
