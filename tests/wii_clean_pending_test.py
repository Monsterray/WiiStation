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
    wii_lab.CARD.update(wii=WII, before={"save.mcd"}, ours={"lab_settings.ini", "achievements/x.txt"})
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

    # settings.ini is never the lab's to delete or replace, whatever its size
    for size in (len(wii_lab.BASE_SETTINGS.encode()), 5, 900):
        check("settings.ini" not in wii_clean.doomed({"settings.ini": size, "perf.log": 1}), f"settings.ini ({size} bytes) is never doomed")
    check("lab_settings.ini" in wii_clean.doomed({"lab_settings.ini": 9}), "a leftover lab_settings.ini is doomed")

    # a whole run on a bench Wii: finish_card leaves settings.ini alone and takes the run's files off
    CARD.clear()
    CARD.update({"sd:/wiistation/settings.ini": LOGIN, "sd:/wiistation/save.mcd": 1})
    wii_lab.CARD.clear()
    wii_lab.CARD.update(wii=WII, before={"settings.ini", "save.mcd"}, ours={"lab_settings.ini", "autoboot.txt"})
    CARD["sd:/wiistation/lab_settings.ini"] = LOGIN
    CARD["sd:/wiistation/autoboot.txt"] = 1
    wii_lab.card_ls = lambda w, f: {n.rsplit("/", 1)[1]: 1 for n in CARD}
    wii_lab.finish_card()
    check(set(CARD) == {"sd:/wiistation/settings.ini", "sd:/wiistation/save.mcd"}, "run files off; settings.ini and saves untouched")
    check(not any(c[0] != "rm" or "settings.ini" in c[1] and "lab_" not in c[1] for c in CALLS[-4:]), "no call touched settings.ini")
print("all passed")
