#!/usr/bin/env python3
"""focus_map.py OUTDIR [--dump FILE] [--scale N]

Draw every menu page the host test lays out (tests/menu_pages_test.cpp) as a PNG: each control's
rectangle with its text, and one arrow per focus link, a color per direction (Up blue, Down green,
Left orange, Right purple). A wrap (a link that goes the other way) is drawn dashed. A link the
test's focus-sense rules flag (SENSE lines) is drawn thick, with a red ring at its target end, and
the rule is listed under the page. The default focus has a gold border. Writes one PNG per page and
contact_sheet.png into OUTDIR.

Without --dump it builds the test with clang++ (or g++), as tests/menu_engine/run.sh does, and runs
it with FOCUS_DUMP set. --scale (default 2) magnifies the 640x480 screen.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIRS = ('Up', 'Down', 'Left', 'Right')
COLORS = ((40, 110, 255), (20, 160, 60), (240, 140, 0), (170, 40, 200))
ROLE_TAB, ROLE_LABEL_ROLES, ROLE_FREE = 0, (1, 2, 3, 4, 10, 11, 12, 14), 9


def run_test(dump):
    cxx = shutil.which('clang++') or shutil.which('g++')
    cc = shutil.which('clang') or shutil.which('gcc')
    if not cxx or not cc:
        sys.exit('focus_map: no C++ compiler (clang++ or g++) on PATH')
    tmp = tempfile.mkdtemp(prefix='focusmap')
    exe = os.path.join(tmp, 't.exe')
    tfo = os.path.join(tmp, 'text_fit.o')
    subprocess.check_call([cc, '-std=c11', '-O0', '-D_CRT_SECURE_NO_WARNINGS', '-c', '-o', tfo,
                           os.path.join(ROOT, 'src/ui/libgui/text_fit.c')])
    subprocess.check_call([cxx, '-std=c++11', '-O0', '-w', '-D_CRT_SECURE_NO_WARNINGS', '-o', exe,
                           os.path.join(ROOT, 'tests/menu_pages_test.cpp'),
                           os.path.join(ROOT, 'src/ui/menu/MenuEngine.cpp'), tfo])
    env = dict(os.environ, FOCUS_DUMP=dump)
    out = subprocess.run([exe, ROOT, os.path.join(ROOT, 'release/sd/wiistation/fonts/En.dat')],
                         env=env, capture_output=True, text=True)
    print(out.stdout.strip().splitlines()[-2] if out.stdout.strip() else out.stderr)
    shutil.rmtree(tmp, ignore_errors=True)


def read_dump(path):
    pages = []
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            p = line.rstrip('\n').split('\t')
            if p[0] == 'PAGE':
                pages.append({'name': p[1], 'mode': p[2], 'ctl': [], 'bad': {}, 'default': -1})
            elif p[0] == 'C':
                pages[-1]['ctl'].append({
                    'role': int(p[2]), 'focusable': p[3] == '1', 'lit': p[4] == '1',
                    'r': tuple(float(v) for v in p[5:9]), 'link': [int(v) for v in p[9:13]],
                    'text': p[13] if len(p) > 13 else ''})
            elif p[0] == 'D':
                pages[-1]['default'] = int(p[1])
            elif p[0] == 'V':
                pages[-1]['bad'][(int(p[1]), int(p[2]))] = p[3]
    return pages


def font(size):
    for f in ('segoeui.ttf', 'arial.ttf', 'DejaVuSans.ttf'):   # FreeType finds these by name in the system font folder
        try:
            return ImageFont.truetype(f, size)
        except OSError:
            pass
    return ImageFont.load_default()


def port(r, d, s):
    """The point an arrow of direction d leaves from (or arrives at) on rectangle r: on the edge that
    faces d, moved a little to the side so the four arrows of a pair do not lie on each other."""
    x, y, w, h = (v * s for v in r)
    off = 5 * s
    if d == 0:
        return x + w / 2 - off, y
    if d == 1:
        return x + w / 2 + off, y + h
    if d == 2:
        return x, y + h / 2 - off
    return x + w, y + h / 2 + off


def arrow(dr, a, b, color, width, dashed, s):
    (x0, y0), (x1, y1) = a, b
    dx, dy = x1 - x0, y1 - y0
    ln = max((dx * dx + dy * dy) ** 0.5, 1e-3)
    if dashed:
        n = int(ln // (8 * s)) or 1
        for k in range(0, n, 2):
            t0, t1 = k / n, min((k + 1) / n, 1)
            dr.line((x0 + dx * t0, y0 + dy * t0, x0 + dx * t1, y0 + dy * t1), fill=color, width=width)
    else:
        dr.line((x0, y0, x1, y1), fill=color, width=width)
    ux, uy = dx / ln, dy / ln
    hs = 6 * s
    dr.polygon([(x1, y1), (x1 - ux * hs - uy * hs * 0.5, y1 - uy * hs + ux * hs * 0.5),
                (x1 - ux * hs + uy * hs * 0.5, y1 - uy * hs - ux * hs * 0.5)], fill=color)


def draw_page(pg, s):
    W, H = 640 * s, 480 * s
    notes = sorted(set(pg['bad'].items()))
    nh = (16 + 14 * len(notes)) * s // 2 + 40 * s // 2 if notes else 30 * s // 2
    img = Image.new('RGB', (W, H + nh), (250, 250, 247))
    dr = ImageDraw.Draw(img)
    f, fs = font(10 * s // 2 + 2), font(8 * s // 2 + 2)
    dr.rectangle((0, 0, W - 1, H - 1), outline=(200, 200, 200))
    ctl = pg['ctl']
    for i, c in enumerate(ctl):
        x, y, w, h = (v * s for v in c['r'])
        if c['role'] in ROLE_LABEL_ROLES:
            dr.rectangle((x, y, x + w, y + h), outline=(215, 215, 215))
            dr.text((x + 2, y + 1), c['text'], fill=(150, 150, 150), font=fs)
            continue
        fill = (255, 214, 196) if c['lit'] else ((232, 240, 255) if c['focusable'] else (235, 235, 235))
        edge = (215, 170, 0) if i == pg['default'] else (90, 90, 90)
        dr.rectangle((x, y, x + w, y + h), fill=fill, outline=edge, width=3 if i == pg['default'] else 1)
        dr.text((x + 3, y + 2), '%d %s' % (i, c['text']), fill=(0, 0, 0), font=f)
    for i, c in enumerate(ctl):
        if not c['focusable']:
            continue
        for d in range(4):
            t = c['link'][d]
            if t < 0 or t >= len(ctl):
                continue
            a, b = port(c['r'], d, s), port(ctl[t]['r'], d ^ 1, s)
            cx0, cy0 = c['r'][0] + c['r'][2] / 2, c['r'][1] + c['r'][3] / 2
            cx1, cy1 = ctl[t]['r'][0] + ctl[t]['r'][2] / 2, ctl[t]['r'][1] + ctl[t]['r'][3] / 2
            along = (cy0 - cy1, cy1 - cy0, cx0 - cx1, cx1 - cx0)[d]
            bad = (i, d) in pg['bad']
            arrow(dr, a, b, COLORS[d], (3 if bad else 1) * s, along < -1, s)
            if bad:
                r = 7 * s
                dr.ellipse((b[0] - r, b[1] - r, b[0] + r, b[1] + r), outline=(220, 0, 0), width=2 * s)
    y = H + 4 * s
    legend = '  '.join('%s %s' % (DIRS[d], ('blue', 'green', 'orange', 'purple')[d]) for d in range(4))
    dr.text((6 * s, y), '%s  (%s focus)   %s   dashed = wrap, thick + red ring = flagged, gold = default'
            % (pg['name'], pg['mode'], legend), fill=(0, 0, 0), font=f)
    y += 14 * s // 2 + 6
    for (i, d), rule in notes:
        t = ctl[i]['link'][d]
        dr.text((6 * s, y), '%d %s  %s ->  %s :  %s' % (i, ctl[i]['text'], DIRS[d], ctl[t]['text'] if t >= 0 else '-', rule),
                fill=(180, 0, 0), font=fs)
        y += 14 * s // 2
    return img


def slug(name):
    return re.sub(r'[^A-Za-z0-9]+', '_', name).strip('_')


def main(argv):
    if len(argv) < 2 or argv[1].startswith('-'):
        sys.exit(__doc__)
    out = argv[1]
    dump, s = None, 2
    if '--dump' in argv:
        dump = argv[argv.index('--dump') + 1]
    if '--scale' in argv:
        s = int(argv[argv.index('--scale') + 1])
    os.makedirs(out, exist_ok=True)
    if not dump:
        dump = os.path.join(out, 'focus_dump.tsv')
        run_test(dump)
    pages = read_dump(dump)
    thumbs = []
    for n, pg in enumerate(pages):
        img = draw_page(pg, s)
        img.save(os.path.join(out, '%02d_%s.png' % (n, slug(pg['name']))))
        thumbs.append((pg['name'], len(pg['bad']), img))
    tw, cols = 400, 4
    th = max(int(im.height * tw / im.width) for _, _, im in thumbs) + 20
    sheet = Image.new('RGB', (tw * cols, th * ((len(thumbs) + cols - 1) // cols)), (255, 255, 255))
    dr = ImageDraw.Draw(sheet)
    for k, (name, nb, im) in enumerate(thumbs):
        x, y = (k % cols) * tw, (k // cols) * th
        sheet.paste(im.resize((tw, int(im.height * tw / im.width))), (x, y + 18))
        dr.text((x + 4, y + 2), '%02d %s  (%d flagged)' % (k, name, nb), fill=(180, 0, 0) if nb else (0, 0, 0), font=font(13))
    sheet.save(os.path.join(out, 'contact_sheet.png'))
    print('focus_map: %d pages into %s' % (len(pages), out))


if __name__ == '__main__':
    main(sys.argv)
