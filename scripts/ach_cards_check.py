#!/usr/bin/env python3
"""ach_cards_check.py dolphin | wii  -- the achievement failure cards, through the real login and set load.

    python scripts/ach_cards_check.py dolphin     the three boots below, in Dolphin (about 3 minutes)
    python scripts/ach_cards_check.py wii         boot 1 on the bench Wii (wii_run.py, through the queue)

Boot 1 runs scripts/chains/ach_cards.txt against the fake server tests/fixtures/ach_cards/achievements/
test_fault.txt (src/features/achievements/ra_fault.c, debug build): 11 loads of one game, each answered its own way. The
run's tty.log has one `Achievements: on screen: TITLE / DESC` line per card; each must be the one EXPECTED
names, in order. Exit 1 on the first mismatch, so a changed or too-long text fails here and in
tests/ach_cards_test.c (the width of every text on the card).
Boot 2 (Dolphin): the same chain with no tls_seed.bin and no fake server: every load says why there is no
connection. Boot 3: a garbage cacert.pem against the real server: "Bad cacert.pem" (skipped without internet).

The card folder is built here under .runs/NAME_src/achievements: a dummy account and a random TLS seed,
never committed. On the bench Wii only test_fault.txt is put (wii_run.py --put): the card's own account,
seed and certificates stay, and with the fake server no request leaves the console. There the Local loads
(5-7, 11) may load the set saved on the card instead of failing; a Local load with no card is accepted only when
its own log lines say it loaded that saved set (`Local: set from the card`).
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
SAVED_SET = "Achievements: Local: set from the card"   # logged when a Local load used the set saved on the card

LOCAL_LOADS = (5, 6, 7, 11)   # the chain's Achievements=4 loads
# Boot 1: the card of each load, in order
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


def loads_of(name):
    """One (card, from_card) per set load of the run's tty.log: the `on screen:` card it showed (None = no card)
    and whether it loaded the set saved on the card. A load starts at its `disc hash` line."""
    tty = REPO / ".runs" / name / "tty.log"
    if not tty.exists():
        return None
    return parse_loads(tty.read_text(errors="replace"))


def parse_loads(log):
    """loads_of() on the text of a tty.log"""
    loads = []
    for line in log.splitlines():
        if "Achievements: disc hash" in line:
            loads.append([None, False])
        elif loads and (m := CARD.search(line)):
            loads[-1][0] = m[1]
        elif loads and SAVED_SET in line:
            loads[-1][1] = True
    return [tuple(x) for x in loads]


def verdict(label, loads, want, skippable=()):
    """Each load must show its expected card. A skippable (Local) load may show none, but only if its own log
    lines say it loaded the set saved on the card: then no card is the right outcome (hardware, where the
    card holds a saved set). A load with no card that did not load the saved set fails."""
    if loads is None:
        print(f"FAIL {label}: no tty.log in the run")
        return False
    if len(loads) != len(want):
        print(f"FAIL {label}: {len(loads)} set loads in the log, {len(want)} expected")
        return False
    for i, ((card, from_card), w) in enumerate(zip(loads, want), 1):
        if card == w:
            continue
        if card is None and i in skippable and from_card:
            print(f"     {label}: load {i} showed no card: it loaded the set saved on the card")
            continue
        print(f"FAIL {label}: load {i} shows {card or 'no card'}"
              + (" (and did not load the saved set)" if card is None else "") + f"\n          expects {w}")
        return False
    print(f"ok   {label}: {len(loads)} loads as expected")
    return True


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
    ok &= verdict("fake server", loads_of("ach_cards"), EXPECTED)

    # no seed: nothing can connect, whatever the mode; Local falls back to "no saved set"
    why = "tls_seed.bin missing on the card"
    want = [f"Local: no saved set / {why}" if i in LOCAL_LOADS else f"Official: no connection / {why}"
            for i in range(1, 12)]
    boot_dolphin("ach_cards_noseed", make_card("ach_cards_noseed", fixture=False, seed=False))
    ok &= verdict("no seed", loads_of("ach_cards_noseed"), want)

    if has_internet():
        why = "Bad cacert.pem or Wii date (curl 77)"
        want = [f"Local: no saved set / {why}" if i in LOCAL_LOADS else f"Official: no connection / {why}"
                for i in range(1, 12)]
        boot_dolphin("ach_cards_cert", make_card("ach_cards_cert", fixture=False, cacert="not a certificate\n"))
        ok &= verdict("bad cacert", loads_of("ach_cards_cert"), want)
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
    return verdict("fake server on the Wii", loads_of(name), EXPECTED, skippable=LOCAL_LOADS)


def main():
    if sys.argv[1:] not in (["dolphin"], ["wii"]):
        sys.exit(__doc__)
    ok = dolphin() if sys.argv[1] == "dolphin" else wii()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
