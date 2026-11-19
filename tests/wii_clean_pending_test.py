"""Host test of the lab cleanup against a fake card (no Wii): python tests/wii_clean_pending_test.py

A --put file in a sub-folder is removed, a run that cannot reach the Wii leaves a pending
record of names only, and the next job takes them off. hbc() is replaced by a fake card."""
import os, pathlib, sys, tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import wii_clean, wii_lab  # noqa: E402
from wii_targets import Result  # noqa: E402

CARD = {}
ONLINE = [True]
CALLS = []


def fake_hbc(wii, *args, **kw):
    CALLS.append(args)
    if not ONLINE[0]:
        return Result(124, "", "timeout")
    if args[0] == "rm":
        return Result(0, "") if CARD.pop(args[1], None) is not None else Result(1, "", "not found")
    raise AssertionError(args)


def check(cond, what):
    print(("PASS " if cond else "FAIL ") + what)
    if not cond:
        sys.exit(1)


wii_clean.hbc = fake_hbc
WII = "192.168.8.213"
LOGIN = "smbPassword = secret"
with tempfile.TemporaryDirectory() as d:
    pend = pathlib.Path(d) / "pending.json"
    wii_clean.PENDING = pend

    # remove_paths: nested file goes, an already absent one is not a failure
    CARD["sd:/wiistation/achievements/test_fault.txt"] = 1
    check(wii_clean.remove_paths(WII, ["achievements/test_fault.txt", "gone.txt"]) == [], "nested --put removed")
    check(not CARD, "card empty after remove_paths")

    # Wii down: names recorded, contents never
    CARD["sd:/wiistation/lab_settings.ini"] = LOGIN
    CARD["sd:/wiistation/achievements/test_fault.txt"] = 1
    wii_clean.record_pending(WII, ["lab_settings.ini", "achievements/test_fault.txt"])
    check(LOGIN not in pend.read_text(), "pending record holds no contents")
    ONLINE[0] = False
    wii_clean.process_pending(WII)
    check(len(CARD) == 2 and len(wii_clean._pending_load()[WII]) == 2, "Wii down: files stay recorded")
    ONLINE[0] = True
    wii_clean.process_pending("192.168.8.99")   # another Wii: untouched
    check(len(CARD) == 2, "a pending record applies to its own Wii only")
    wii_clean.process_pending(WII)
    check(not CARD and not pend.exists(), "next job removes them and drops the record")

    # finish_card, protected branch, Wii down then up
    wii_lab.CARD.clear()
    wii_lab.CARD.update(wii=WII, backup=None, before={"save.mcd"}, ours={"lab_settings.ini", "achievements/x.txt"})
    wii_lab.hbc_ready = lambda w, s: ONLINE[0]
    wii_lab.card_ls = lambda w, f: {"save.mcd": 5, "lab_settings.ini": 9}
    wii_lab.hbc = fake_hbc
    CARD["sd:/wiistation/lab_settings.ini"] = LOGIN
    CARD["sd:/wiistation/achievements/x.txt"] = 1
    ONLINE[0] = False
    wii_lab.finish_card()
    check(set(wii_clean._pending_load()[WII]) == {"lab_settings.ini", "achievements/x.txt"}, "protected, Wii down: recorded")
    ONLINE[0] = True
    wii_clean.process_pending(WII)
    check(not CARD, "later job cleans the protected card")
print("all passed")
