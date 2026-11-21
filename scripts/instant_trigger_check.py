#!/usr/bin/env python3
"""instant_trigger_check.py -- Instant Trigger through Dolphin and PadTest DX.

  instant_trigger_check.py chain OUT.TXT    write the chain: two cells, setting On and Off
  instant_trigger_check.py judge RUN_DIR    PASS/FAIL per cell, from RUN_DIR/vram_NN.bin

The DSU pad (scripts/dsu_pad.py) holds a light pull of L, 0.3 of the travel, the whole run;
Dolphin's GameCube pad 1 reports it as an analog trigger value of about 76 of 255 with no click
(the click is at 90%). Both cells read it through the real GameCube driver and PadTest DX
shows the PlayStation buttons the game gets. On: L1 (the GameCube L) is pressed. Off: it is
not. scripts/instant_trigger_check.sh does the run.
"""
import os
import sys

import padtest_dx as dx

PULL = 0.3          # of the trigger's travel: above TRIGGER_ON (16%), below the click
L1 = dx.BUTTONS.index('L1')
CELLS = [
    dict(name='instant_on', ct=0, ports=[('pad', ''), ('none', '')], sets=['InstantTrigger=1'], want=True),
    dict(name='instant_off', ct=0, ports=[('pad', ''), ('none', '')], sets=['InstantTrigger=0'], want=False),
]
VBLANKS = 120       # the ROM's main loop starts at 10; the pad is held the whole time


def write_chain(path):
    with open(path, 'w', newline='\n') as f:
        f.write('CHAIN\n# Instant Trigger (scripts/instant_trigger_check.py)\n')
        for c in CELLS:
            f.write('# %s\n%d sd:/wiistation/instant_trigger.txt %s\nsd:/wiistation/isos/Tests/PadTestDX\npadtest.cue\n'
                    % (c['name'], VBLANKS, ' '.join(dx.settings(c))))


def judge(run):
    bad = 0
    for i, c in enumerate(CELLS):
        path = os.path.join(run, 'vram_%02d.bin' % (i + 1))
        try:
            s = dx.decode(open(path, 'rb').read())['slots'][0][0]
            pressed = s['press'][L1] > 0
            why = 'ok' if s['type'] != 0xFF and s['polls'] and pressed == c['want'] else \
                'no pad answered' if s['type'] == 0xFF or not s['polls'] else \
                'L1 %s, want %s' % ('pressed' if pressed else 'not pressed', 'pressed' if c['want'] else 'not pressed')
        except (OSError, ValueError) as e:
            why = str(e)
        bad += why != 'ok'
        print('%s %s: %s' % ('PASS' if why == 'ok' else 'FAIL', c['name'], why))
    return 1 if bad else 0


if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) == 2 and a[0] == 'chain':
        write_chain(a[1])
    elif len(a) == 2 and a[0] == 'judge':
        sys.exit(judge(a[1]))
    else:
        print(__doc__)
