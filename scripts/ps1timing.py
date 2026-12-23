"""ps1timing.py SOURCE [SOURCE2 ...] [--save FILE] [--all]

Reads the results of the PS1 timing test disc (tests/ps1timing) and prints them side by side. The first
source is the reference (a real console); a row the others miss by more than 2% and more than the
reference's own spread is marked with *. --all prints rows that agree too. --save writes the first source
as text, to keep it under tests/ps1timing/ref/.

A SOURCE is:
  a video or photos of the QR pages (.mp4 .mov .jpg .png, or a folder of photos): needs OpenCV
  a text file: a run's tty.log, a DuckStation log, a --save file, or the codes' text pasted in any order
  a run folder: its tty.log, else its vram.bin
Several files for one source: join them with a comma.
"""
import base64
import pathlib
import re
import sys
import zlib

DEF = pathlib.Path(__file__).resolve().parent.parent / "tests/ps1timing/tests.def"
TESTS = re.findall(r'^T\((\w+),\s*(\w+),\s*"(.*)"\)', DEF.read_text(encoding="utf-8"), re.M)
CPU = 33868800
PAGE = re.compile(r"PT1 (\d\d)/(\d\d) ([A-Za-z0-9+/=]+)")
IMAGES = {".png", ".jpg", ".jpeg", ".bmp", ".webp"}
VIDEOS = {".mp4", ".mov", ".mkv", ".avi", ".webm", ".m4v"}


def unpack(pages):
    """{page number: base64 text} -> {name: (n, min, avg, max)}"""
    raw = base64.b64decode("".join(pages[k] for k in sorted(pages)))
    data, crc = raw[:-4], int.from_bytes(raw[-4:], "little")
    if zlib.crc32(data) != crc:
        raise ValueError("the pages do not fit together (checksum): from two different runs?")
    vals, v, shift = [], 0, 0
    for b in data:
        v |= (b & 127) << shift
        shift += 7
        if b < 128:
            vals.append(v)
            v = shift = 0
    out = {}
    for i in range(0, len(vals), 5):
        k, n, lo, a, h = vals[i:i + 5]
        name = TESTS[k][0] if k < len(TESTS) else f"ROW{k}"
        out[name] = (n, lo, lo + a, lo + a + h)
    return out


def from_text(text):
    """printed rows (the last complete block), else pasted code text"""
    blocks = re.findall(r"PS1TIMING 1 begin(.*?)PS1TIMING 1 end", text, re.S)
    if blocks:
        return {m[1]: tuple(map(int, m.groups()[1:]))
                for m in re.finditer(r"PT (\w+) (\d+) (\d+) (\d+) (\d+)", blocks[-1])}
    return collect(PAGE.findall(text))


def collect(found):
    pages, total = {}, 0
    for no, of, body in found:
        if total and int(of) != total:
            raise ValueError("pages of two different runs")
        total = int(of)
        pages[int(no)] = body
    missing = [k for k in range(1, total + 1) if k not in pages]
    if not total or missing:
        raise ValueError(f"no codes found" if not total else f"pages missing: {missing} of {total}")
    return unpack(pages)


def read_code(det, img, cv2):
    """a camera's picture may need another size or contrast before the detector finds the code"""
    gray = cv2.cvtColor(img, cv2.COLOR_BGR2GRAY) if img.ndim == 3 else img
    h = max(gray.shape)
    for size in (h, 1600, 1000, 700):
        g = cv2.resize(gray, None, fx=size / h, fy=size / h, interpolation=cv2.INTER_AREA) if size != h else gray
        for v in (g, cv2.GaussianBlur(g, (0, 0), 2)):
            try:
                text = det.detectAndDecode(v)[0]
            except cv2.error:
                continue
            if (m := PAGE.search(text)):
                return m.groups()
    return None


def from_pictures(files):
    import cv2
    det, found = cv2.QRCodeDetector(), {}
    for f in files:
        if f.suffix.lower() in IMAGES:
            img = cv2.imread(str(f))
            if img is not None and (p := read_code(det, img, cv2)):
                found[p[0]] = p
            continue
        cap, i = cv2.VideoCapture(str(f)), 0
        while True:
            ok, img = cap.read()
            if not ok:
                break
            i += 1
            if i % 6 == 0 and (p := read_code(det, img, cv2)):
                found[p[0]] = p
                if len(found) == int(p[1]):
                    break
    return collect(found.values())


def load(spec):
    files = [pathlib.Path(p) for p in spec.split(",")]
    if files[0].is_dir():
        d = files[0]
        if (d / "tty.log").exists():
            files = [d / "tty.log"]
        else:
            files = sorted(p for p in d.iterdir() if p.suffix.lower() in IMAGES | VIDEOS)
    if files and files[0].suffix.lower() in IMAGES | VIDEOS:
        return from_pictures(files)
    return from_text("\n".join(f.read_text(errors="replace") for f in files))


def show(v, unit):
    if v is None:
        return "-"
    n, lo, avg, hi = v
    if unit == "hex":
        return f"{lo:08x}"
    if unit == "n":
        return f"{avg}" if lo == hi else f"{avg} ({lo}..{hi})"
    return f"{avg}" if hi - lo <= max(8, avg // 200) else f"{avg} ({lo}..{hi})"


def differs(ref, v):
    if ref is None or v is None:
        return ref is not v
    slack = max(ref[2] * 0.02, 8 if ref[2] > 400 else 1)
    return v[2] < ref[1] - slack or v[2] > ref[3] + slack


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    save = None
    if "--save" in sys.argv:
        save = sys.argv[sys.argv.index("--save") + 1]
        args.remove(save)
    if not args:
        sys.exit(__doc__)
    runs = [load(a) for a in args]
    if save:
        lines = [f"PT {t[0]} " + " ".join(map(str, runs[0][t[0]])) for t in TESTS if t[0] in runs[0]]
        pathlib.Path(save).write_text("PS1TIMING 1 begin\n" + "\n".join(lines) + "\nPS1TIMING 1 end\n", newline="\n")
    names = [pathlib.Path(a.split(",")[0]).stem if not pathlib.Path(a).is_dir() else pathlib.Path(a).name for a in args]
    print(f"{'':17}" + "".join(f"{n[:26]:>28}" for n in names))
    bad = 0
    for name, unit, what in TESTS:
        vs = [r.get(name) for r in runs]
        marks = [False] + [unit != "hex" and differs(vs[0], v) for v in vs[1:]]
        bad += any(marks)
        if len(runs) == 1 or any(marks) or "--all" in sys.argv:
            print(f"{name:17}" + "".join(f"{show(v, unit) + ('*' if m else ''):>28}" for v, m in zip(vs, marks))
                  + f"  {what}")
    frame = [r.get("VID_FRAME_240P") for r in runs]
    print(f"{'frame rate Hz':17}" + "".join(f"{CPU / v[2]:>28.3f}" if v else f"{'-':>28}" for v in frame))
    if len(runs) > 1:
        print(f"{bad} of {len(TESTS)} rows differ from {names[0]}")


if __name__ == "__main__":
    main()
