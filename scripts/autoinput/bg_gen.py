"""Writes bg_none.txt and bg_press.txt: TV pictures (xfb) every 400 vblanks from 600 to 3600 for the
black-screen games, without input and with a Start/X press every 200 vblanks from 1200.
Run: python bg_gen.py (writes next to itself)."""
import os
d = os.path.dirname(os.path.abspath(__file__))
a = []
b = []
for v in range(600, 3601, 400):
    a.append((v, "xfb %d" % v))
    b.append((v, "xfb %d" % v))
a.append((1800, "dump 1800"))
a.append((3400, "dump 3400"))
b.append((3400, "dump 3400"))
t = 1200
while t < 3400:
    for dv, m in ((0, "0008"), (10, "0000"), (100, "4000"), (110, "0000")):
        b.append((t + dv, "%d %s" % (t + dv, m)))
    t += 200
for name, l in (("bg_none.txt", a), ("bg_press.txt", b)):
    l.sort(key=lambda x: x[0])
    open(os.path.join(d, name), "w", newline="\n").write("\n".join(x[1] for x in l) + "\n")
