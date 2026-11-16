"""Writes bg_chef_x.txt (X every 60 vblanks) and bg_chef_start.txt (the same plus Start every 240 from
1500) for Chef's Luv Shack, with a TV picture (xfb) every 500 vblanks to vblank 6000.
Run: python bg_chef_gen.py (writes next to itself)."""
import os
d = os.path.dirname(os.path.abspath(__file__))
END = 6000
def make(name, start):
    ev = [(v, "xfb %d" % v) for v in range(500, END + 1, 500)]
    t = 600
    while t < END:
        ev.append((t, "%d 4000" % t))
        ev.append((t + 8, "%d 0000" % (t + 8)))
        t += 60
    if start:
        t = 1500
        while t < END:
            ev.append((t + 20, "%d 0008" % (t + 20)))
            ev.append((t + 28, "%d 0000" % (t + 28)))
            t += 240
    ev.sort(key=lambda x: x[0])
    open(os.path.join(d, name), "w", newline="\n").write("\n".join(x[1] for x in ev) + "\n")
make("bg_chef_x.txt", False)
make("bg_chef_start.txt", True)
