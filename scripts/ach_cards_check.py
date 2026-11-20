#!/usr/bin/env python3
"""ach_cards_check.py dolphin | wii  -- the achievement failure cards, through the real login and set load.

    python scripts/ach_cards_check.py dolphin     the three boots below, in Dolphin (about 3 minutes)
    python scripts/ach_cards_check.py wii         boot 1 on the bench Wii (wii_run.py, through the queue)

Boot 1 runs scripts/chains/ach_cards.txt against the fake server tests/fixtures/ach_cards/achievements/
test_fault.txt (Gamecube/ra_fault.c, debug build): 11 loads of one game, each answered its own way. The
run's tty.log has one `Achievements: on screen: TITLE / DESC` line per card; each must be the one EXPECTED
names, in order. Exit 1 on the first mismatch, so a changed or too-long text fails here and in
tests/ach_cards_test.c (the width of every text on the card).
Boot 2 (Dolphin): the same chain with no tls_seed.bin and no fake server: every load says why there is no
connection. Boot 3: a garbage cacert.pem against the real server: "Bad cacert.pem" (skipped without internet).

The card folder is built here under .runs/NAME_src/achievements: a dummy account and a random TLS seed,
never committed. On the bench Wii only test_fault.txt is put (wii_run.py --put): the card's own account,
seed and certificates stay, and with the fake server no request leaves the console. There the Local loads
(5-7, 11) may use the set saved on the card instead of failing, so a missing Local card is accepted.
"""
import os
import pathlib
import re
import shutil
import socket
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[1]
CHAIN = "scripts/chains/ach_cards.txt"
FIXTURE = REPO / "tests/fixtures/ach_cards/achievements/test_fault.txt"
DUMMY_ACCOUNT = "User=dummy_ra\nToken=dummy\n"
CARD = re.compile(r"Achievements: on screen: (.*)")

LOCAL_LOADS = (5, 6, 7, 11)   # the chain's Achievements=4 loads
# Boot 1: the card of each load. None = a Local load that hardware may skip (the saved set is used)
EXPECTED = [
    "Official: no connection / Name lookup failed (curl 6)",
    "Official: no connection / Server error: HTTP 503",
    "Official: login failed / RA refused this account's login",
    "Official: access denied / RA denied this account access",
    "Local: no saved set / Name lookup failed (curl 6)",
    "Local: login failed / RA refused this account's login",
    "Local: no set / Test: this set cannot be served",
    "Official: no set / Test: this set cannot be served",
    "Official: no set / No response",
    "Disc not on RA / RA has no set for this version",
    "Local: disc not on RA / RA has no set for this version",
]


def git_bash():
    """Git's bash (what wsx.sh runs under), not WSL's bash.exe that comes first on a Windows PATH"""
    git = shutil.which("git")
    for rel in ("../bin/bash.exe", "../../bin/bash.exe"):
        cand = pathlib.Path(git, rel).resolve() if git else None
        if cand and cand.exists():
            return str(cand)
    return shutil.which("bash")


def bash(*args):
    return subprocess.run([git_bash(), *args], cwd=REPO).returncode


def make_card(name, fixture=True, seed=True, cacert=None):
    """.runs/NAME_src/achievements, the folder wsx.sh --card puts into the card's wiistation/"""
    card = REPO / ".runs" / f"{name}_src" / "achievements"
    shutil.rmtree(card.parent, ignore_errors=True)
    card.mkdir(parents=True)
    (card / "ra_account.ini").write_text(DUMMY_ACCOUNT)
    if fixture:
        shutil.copy(FIXTURE, card / "test_fault.txt")
    if seed:
        (card / "tls_seed.bin").write_bytes(os.urandom(64))
    if cacert is not None:
        (card / "cacert.pem").write_text(cacert)
    return card


def cards_of(name):
    tty = REPO / ".runs" / name / "tty.log"
    if not tty.exists():
        return None
    return [m[1] for m in map(CARD.search, tty.read_text(errors="replace").splitlines()) if m]


def verdict(label, got, want, skippable=()):
    """Compare the cards shown with the cards expected; skippable: 1-based loads that may show none (hardware)."""
    if got is None:
        print(f"FAIL {label}: no tty.log in the run")
        return False
    if skippable:   # a skippable load may show no card (each on its own: load 11 can show one while 5-7 do not)
        kept, j = [], 0
        for i, w in enumerate(want, 1):
            if j < len(got) and got[j] == w:
                kept.append(w)
                j += 1
            elif i not in skippable:
                kept.append(w)
        want = kept
    if got == want:
        print(f"ok   {label}: {len(got)} cards as expected")
        return True
    print(f"FAIL {label}: {len(got)} cards shown, {len(want)} expected")
    for i in range(max(len(got), len(want))):
        g = got[i] if i < len(got) else "(none)"
        w = want[i] if i < len(want) else "(none)"
        if g != w:
            print(f"  card {i + 1}: shows  {g}\n          expects {w}")
            break
    return False


def boot_dolphin(name, card):
    return bash("scripts/wsx.sh", "chain", name, CHAIN, "--fast", "--secs", "200", "--card", str(card))


def has_internet():
    try:
        socket.getaddrinfo("retroachievements.org", 443)
        return True
    except OSError:
        return False


def dolphin():
    ok = True
    boot_dolphin("ach_cards", make_card("ach_cards"))
    ok &= verdict("fake server", cards_of("ach_cards"), EXPECTED)

    # no seed: nothing can connect, whatever the mode; Local falls back to "no saved set"
    why = "tls_seed.bin missing on the card"
    want = [f"Local: no saved set / {why}" if i in LOCAL_LOADS else f"Official: no connection / {why}"
            for i in range(1, 12)]
    boot_dolphin("ach_cards_noseed", make_card("ach_cards_noseed", fixture=False, seed=False))
    ok &= verdict("no seed", cards_of("ach_cards_noseed"), want)

    if has_internet():
        why = "Bad cacert.pem or Wii date (curl 77)"
        want = [f"Local: no saved set / {why}" if i in LOCAL_LOADS else f"Official: no connection / {why}"
                for i in range(1, 12)]
        boot_dolphin("ach_cards_cert", make_card("ach_cards_cert", fixture=False, cacert="not a certificate\n"))
        ok &= verdict("bad cacert", cards_of("ach_cards_cert"), want)
    else:
        print("skip bad cacert: no internet to reach the server's certificate")
    return ok


def wii():
    name = "ach_cards_wii"
    r = subprocess.run([sys.executable, "scripts/wii_run.py", name, CHAIN, "--put",
                        f"{FIXTURE}=achievements/test_fault.txt", "--timeout", "900"], cwd=REPO)
    if r.returncode in (2, 3):
        print(f"FAIL hardware run: wii_run.py exit {r.returncode}")
        return False
    return verdict("fake server on the Wii", cards_of(name), EXPECTED, skippable=LOCAL_LOADS)


def main():
    if sys.argv[1:] not in (["dolphin"], ["wii"]):
        sys.exit(__doc__)
    ok = dolphin() if sys.argv[1] == "dolphin" else wii()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
