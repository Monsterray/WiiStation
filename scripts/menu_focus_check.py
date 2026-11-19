#!/usr/bin/env python3
"""menu_focus_check.py -- is the focus graph of every menu page right?

  menu_focus_check.py TTY_LOG [TTY_LOG ...]

Reads the "FG"/"FGB" lines a debug build writes 30 frames after each page of a "menutour" opens
(Focus::logGraph, libgui/FocusManager.cpp; the log is sd:/wiistation/tty.log, which dolphin_run.sh
extracts into the run folder). Per page it fails on:
  - a default focus that is missing, inactive, or on a tab while the page has other buttons;
  - a link to a button that cannot take focus;
  - a link that goes the wrong way (a wrap to the far side is fine, but only when nothing lies that way);
  - a dead end: no link in a direction although a button lies that way (Left/Right: on the same line);
  - a button the focus cannot reach from the default by following links;
  - a page where B cannot leave and nothing can be pressed (only tabs, or no buttons at all).
Exit 0 all pages clean, 1 a failure, 3 usage or no pages in the log.
"""
import re
import sys

L, R, D, U = range(4)
NAMES = ["Left", "Right", "Down", "Up"]
HEAD = re.compile(r"FG (\S+) n=(\d+) back=(\d) default=(-?\d+)")
BTN = re.compile(r'FGB (\S+) (\d+) "(.*)" (-?\d+) (-?\d+) (\d+) (\d+) act=(\d) ok=(\d) L=(-?\d+) R=(-?\d+) D=(-?\d+) U=(-?\d+)')


def parse(paths):
    pages, order = {}, []
    for path in paths:
        for line in open(path, errors="replace"):
            m = HEAD.search(line)
            if m:
                tag = m.group(1)
                pages[tag] = dict(back=m.group(3) == "1", default=int(m.group(4)), b=[])
                order.append(tag)
                continue
            m = BTN.search(line)
            if m and m.group(1) in pages:
                g = m.groups()
                pages[g[0]]["b"].append(dict(
                    text=g[2], cx=int(g[3]) + int(g[5]) / 2, cy=int(g[4]) + int(g[6]) / 2, h=int(g[6]),
                    ok=g[8] == "1", link=[int(g[9]), int(g[10]), int(g[11]), int(g[12])]))
    return pages, order


def along(a, b, d):
    dx, dy = b["cx"] - a["cx"], b["cy"] - a["cy"]
    return [-dx, dx, dy, -dy][d]


def beyond(a, b, d):
    """b lies on a's side d (Left/Right: on the same line)"""
    dx, dy = abs(b["cx"] - a["cx"]), abs(b["cy"] - a["cy"])
    if d in (L, R) and dy >= a["h"] / 2:
        return False
    return along(a, b, d) > 1 and along(a, b, d) > (dy if d in (L, R) else dx) * 0.5


def check(tag, pg):
    bad = []
    bs = pg["b"]
    foc = [i for i, b in enumerate(bs) if b["ok"]]
    # tabs are the focusable buttons on the top row of the page
    top = min((bs[i]["cy"] for i in foc), default=0)
    tabs = {i for i in foc if bs[i]["cy"] < top + 20 and len(foc) > 1 and bs[i]["cy"] < 120}
    others = [i for i in foc if i not in tabs and bs[i]["text"] != "Back"]
    if not foc:
        bad.append("no focusable button")
    if not others and not pg["back"] and not any(bs[i]["text"] == "Back" for i in foc):
        bad.append("nothing to press and no way back")
    dflt = pg["default"]
    if foc:
        if dflt < 0 or not bs[dflt]["ok"]:
            bad.append("no valid default focus")
        elif others and dflt in tabs:
            bad.append("default focus on a tab: '%s'" % bs[dflt]["text"])
    for i in foc:
        a = bs[i]
        for d in range(4):
            t = a["link"][d]
            beyond_any = any(j != i and beyond(a, bs[j], d) for j in foc)
            if t >= 0:
                if not bs[t]["ok"]:
                    bad.append("'%s' %s -> '%s' cannot take focus" % (a["text"], NAMES[d], bs[t]["text"]))
                elif along(a, bs[t], d) < -1 and beyond_any:
                    bad.append("'%s' %s goes the wrong way (to '%s')" % (a["text"], NAMES[d], bs[t]["text"]))
            elif beyond_any:
                bad.append("dead end: '%s' has no %s link" % (a["text"], NAMES[d]))
    if foc and 0 <= dflt < len(bs):
        seen, todo = {dflt}, [dflt]
        while todo:
            for t in bs[todo.pop()]["link"]:
                if t >= 0 and t not in seen:
                    seen.add(t)
                    todo.append(t)
        for i in foc:
            if i not in seen:
                bad.append("unreachable from the default focus: '%s'" % bs[i]["text"])
    return bad


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 3
    pages, order = parse(sys.argv[1:])
    if not pages and not any("BK p" in l for p in sys.argv[1:] for l in open(p, errors="replace")):
        print("no FG lines in the log (a debug build with PERF_PROF and a menutour/menupage run?)")
        return 3
    fails = 0
    order = list(dict.fromkeys(order))
    for tag in order:
        bad = check(tag, pages[tag])
        print("%-5s %s  (%d buttons, back=%d)" % (tag, "FAIL" if bad else "ok", len(pages[tag]["b"]), pages[tag]["back"]))
        for b in bad:
            print("      " + b)
        fails += bool(bad)
    print("%d pages, %d with a problem" % (len(order), fails))
    # "menubacktest": B from each kind of controller must leave every page (MenuContext.cpp)
    stayed, total = [], 0
    for path in sys.argv[1:]:
        for line in open(path, errors="replace"):
            m = re.search(r"BK (\S+) mode(\d) pad(\d) (left|STAYED)", line)
            if m:
                total += 1
                if m.group(4) != "left":
                    stayed.append("%s B from pad %s (mode %s)" % (m.group(1), m.group(3), m.group(2)))
    if total:
        print("B leaves the page: %d of %d presses did" % (total - len(stayed), total))
        for x in stayed:
            print("      STAYED " + x)
        fails += len(stayed)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
