"""mklicense.py GAME.bin OUT.dat: copies the license sectors (0-11) of a retail disc image you own into the file
mkpsxiso's <license> wants: 12 sectors of 2336 bytes (subheader, data, EDC/ECC; no sync or address).
GAME.bin is a raw 2352-byte-sector image of track 1. The region must fit the console the disc is for."""
import sys

SECTOR, RAW, COUNT = 2352, 2336, 12
SYNC = b"\x00" + b"\xff" * 10 + b"\x00"

def main(src, dst):
    with open(src, "rb") as f:
        sectors = [f.read(SECTOR) for _ in range(COUNT)]
    if any(len(s) != SECTOR or s[:12] != SYNC for s in sectors):
        sys.exit(f"{src}: not a raw 2352-byte-sector image")
    text = sectors[4][24:24 + 72].decode("ascii", "replace")
    if "Licensed  by" not in text or "Sony Computer Entertainment" not in text:
        sys.exit(f"{src}: sector 4 has no license text: {text!r}")
    with open(dst, "wb") as f:
        f.write(b"".join(s[SECTOR - RAW:] for s in sectors))
    print("license:", " ".join(text.split()))

if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
