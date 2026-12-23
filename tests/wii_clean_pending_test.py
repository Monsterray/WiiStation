"""Host test of the lab cleanup against a fake card (no Wii): python -m unittest tests/wii_clean_pending_test.py

What a run leaves on a card, and what takes it off: a --put file in a sub-folder goes, a run that cannot
reach the Wii leaves a pending record of names only (never contents) and the next job takes them off,
a file WiiStation made itself goes too, and settings.ini is never touched. hbc() is a fake card that
answers as the real tools/hbc.py does."""
import contextlib
import io
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import wii_clean  # noqa: E402
import wii_lab  # noqa: E402
import wii_targets  # noqa: E402
from wii_targets import Result  # noqa: E402

WII = "192.0.2.13"   # RFC 5737 documentation addresses: the fake card never needs a real Wii's
LOGIN = "smbPassword = secret"
ROOT = "sd:/wiistation/"


class FakeCard:
    """The files under sd:/wiistation (path -> contents) and whether the Wii answers."""

    def __init__(self, files=()):
        self.files = {ROOT + n: c for n, c in dict(files).items()}
        self.online = True
        self.calls = []

    def hbc(self, wii, *args, **kw):
        self.calls.append(args)
        if not self.online:
            return Result(124, "", "timeout")
        assert args[0] == "rm", args
        if self.files.pop(args[1], None) is None:   # hbc.py's own words for a missing file
            return Result(1, "", "Wii returned ENOENT (No such file or directory)")
        return Result(0, "")

    def ls(self, wii, folder):
        """card_ls: the files directly in one folder; None when it has none (hbc.py ls fails)."""
        found = {n[len(folder) + 1:]: (self.files[n] if isinstance(self.files[n], int) else 1) for n in self.files
                 if n.startswith(folder + "/") and "/" not in n[len(folder) + 1:]}
        return found or None


class CleanTest(unittest.TestCase):
    def setUp(self):
        self.card = FakeCard()
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.pending = pathlib.Path(tmp.name) / "pending.json"
        for target, attr, value in ((wii_clean, "hbc", self.card.hbc), (wii_clean, "PENDING", self.pending),
                                    (wii_clean, "card_ls", self.card.ls), (wii_clean, "card_ls_sure", self.card.ls),
                                    (wii_clean, "refuse_production", lambda w, t: None),
                                    (wii_lab, "hbc", self.card.hbc), (wii_lab, "card_ls", self.card.ls), (wii_lab, "card_ls_sure", self.card.ls),
                                    (wii_lab, "hbc_ready", lambda w, s: self.card.online)):
            patcher = mock.patch.object(target, attr, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        self.addCleanup(wii_lab.CARD.clear)
        wii_lab.CARD.clear()
        out = contextlib.redirect_stdout(io.StringIO())   # the scripts print their warnings
        out.__enter__()
        self.addCleanup(out.__exit__, None, None, None)

    def test_remove_paths_nested_and_absent(self):
        self.card.files[ROOT + "achievements/test_fault.txt"] = 1
        self.assertEqual(wii_clean.remove_paths(WII, ["achievements/test_fault.txt", "gone.txt"]), [])
        self.assertEqual(self.card.files, {})

    def test_remove_paths_reports_a_real_failure(self):
        self.card.online = False
        self.assertEqual(wii_clean.remove_paths(WII, ["a.txt"]), ["a.txt"])

    def test_pending_record_holds_names_only_and_is_per_wii(self):
        self.card.files[ROOT + "autoboot.txt"] = LOGIN
        self.card.files[ROOT + "achievements/test_fault.txt"] = 1
        wii_clean.record_pending(WII, ["autoboot.txt", "achievements/test_fault.txt"])
        self.assertNotIn(LOGIN, self.pending.read_text())
        self.card.online = False
        wii_clean.process_pending(WII)
        self.assertEqual(len(self.card.files), 2)   # the Wii is down: still recorded
        self.assertEqual(len(wii_clean._pending_load()[WII]), 2)
        self.card.online = True
        wii_clean.process_pending("192.0.2.99")   # another Wii: untouched
        self.assertEqual(len(self.card.files), 2)
        wii_clean.process_pending(WII)
        self.assertEqual(self.card.files, {})
        self.assertFalse(self.pending.exists())

    def test_finish_card_wii_down_then_up(self):
        wii_lab.CARD.update(wii=WII, before={"save.mcd"}, ours={"autoboot.txt", "achievements/x.txt"})
        self.card.files.update({ROOT + "save.mcd": 1, ROOT + "autoboot.txt": LOGIN, ROOT + "achievements/x.txt": 1})
        self.card.online = False
        wii_lab.finish_card()
        self.assertLessEqual({"autoboot.txt", "achievements/x.txt"}, set(wii_clean._pending_load()[WII]))
        self.card.online = True
        wii_clean.process_pending(WII)
        self.assertEqual(set(self.card.files), {ROOT + "save.mcd"})

    def test_protect_card_refuses_a_nested_put_over_a_real_file(self):
        """achievements/tls_seed.bin is the player's: a --put of the same path must stop the run,
        or finish_card would delete the player's file."""
        self.card.files.update({ROOT + "save.mcd": 1, ROOT + "achievements/tls_seed.bin": 1, ROOT + "lab_settings.ini": LOGIN})
        with self.assertRaises(SystemExit) as e:
            wii_lab.protect_card(WII, ["autoboot.txt", "achievements/tls_seed.bin"])
        self.assertIn("achievements/tls_seed.bin", str(e.exception))
        self.assertEqual(wii_lab.CARD, {})
        # new files, a new folder, and last run's lab_settings.ini (replaced by this run, so not "ours" to take off)
        wii_lab.protect_card(WII, ["lab_settings.ini", "autoboot.txt", "achievements/new.bin", "other/x.bin"])
        self.assertEqual(wii_lab.CARD["ours"], {"autoboot.txt", "achievements/new.bin", "other/x.bin"})

    def test_settings_ini_is_never_doomed(self):
        for size in (len(wii_lab.BASE_SETTINGS.encode()), 5, 900):
            self.assertNotIn("settings.ini", wii_clean.doomed({"settings.ini": size, "perf.log": 1}))
        self.assertIn("autoboot.txt", wii_clean.doomed({"autoboot.txt": 9}))
        self.assertNotIn("lab_settings.ini", wii_clean.doomed({"lab_settings.ini": 9}))   # replaced by the next run, never taken off

    def test_a_whole_run_takes_off_its_files_and_not_the_players(self):
        self.card.files.update({ROOT + "settings.ini": LOGIN, ROOT + "save.mcd": 1,
                                ROOT + "lab_settings.ini": LOGIN, ROOT + "autoboot.txt": 1})
        wii_lab.CARD.update(wii=WII, before={"settings.ini", "save.mcd"}, ours={"autoboot.txt"})
        wii_lab.finish_card()
        self.assertEqual(set(self.card.files), {ROOT + "settings.ini", ROOT + "save.mcd", ROOT + "lab_settings.ini"})   # the share login stays
        touched = [c[1] for c in self.card.calls]
        self.assertEqual(touched, [ROOT + "autoboot.txt"])

    def test_files_wiistation_made_itself_come_off_too(self):
        """hb.log and menu.log are not the run's puts: they are new on the card after it, and a Wii that
        never comes back to HBC must still have them recorded."""
        wii_lab.CARD.update(wii=WII, before={"save.mcd"}, ours={"autoboot.txt"})
        self.card.files.update({ROOT + "save.mcd": 1, ROOT + "autoboot.txt": LOGIN,
                                ROOT + "hb.log": 1, ROOT + "menu.log": 1, ROOT + "photo.jpg": 1})
        wii_lab.finish_card()
        self.assertEqual(set(self.card.files), {ROOT + "save.mcd", ROOT + "photo.jpg"})   # an unknown new file is left alone

    def test_a_sent_game_is_kept_and_not_sent_again(self):
        """--send-isos files are not the run's: finish_card leaves them, and the next run skips a game
        that is on the card with the same name and size (a partial copy is sent again)."""
        with tempfile.TemporaryDirectory() as tmp:
            whole, partial, absent = (pathlib.Path(tmp) / n for n in ("a.bin", "b.bin", "c.bin"))
            for f in (whole, partial, absent):
                f.write_bytes(b"12345")
            isos = [(f"isos/G/{f.name}", f) for f in (whole, partial, absent)]
            self.card.files.update({ROOT + "isos/G/a.bin": 5, ROOT + "isos/G/b.bin": 3, ROOT + "autoboot.txt": LOGIN})
            wii_lab.CARD.update(wii=WII, before=set(), ours={"autoboot.txt"})   # the isos are not in ours
            wii_lab.finish_card()
            self.assertIn(ROOT + "isos/G/a.bin", self.card.files)
            self.assertNotIn(ROOT + "autoboot.txt", self.card.files)
            self.assertEqual([p for p, _ in wii_lab.missing_isos(WII, isos)], ["isos/G/b.bin", "isos/G/c.bin"])

    def test_a_run_that_never_returns_records_the_logs_it_will_have_made(self):
        wii_lab.CARD.update(wii=WII, before={"save.mcd"}, ours={"autoboot.txt"})
        self.card.online = False
        wii_lab.finish_card()
        recorded = set(wii_clean._pending_load()[WII])
        self.assertIn("autoboot.txt", recorded)
        self.assertTrue({"hb.log", "menu.log"} <= recorded)
        self.assertNotIn("save.mcd", recorded)   # it was there before the run
        self.assertNotIn("settings.ini", recorded)
        self.assertFalse(any(n.startswith("debuglogs/") for n in recorded))   # not a play build: nothing there

    # the play build's debuglogs/: its run files go, what it keeps across boots stays (issue #2)
    PLAY_KEEPS = {"debuglogs/play.log": 1, "debuglogs/play_old.log": 1, "debuglogs/hb.log": 1, "debuglogs/hb_old.log": 1,
                  "debuglogs/dvd.log": 1, "debuglogs/vtl_20261019-153000.bin": 1}
    PLAY_RUN_FILES = {"debuglogs/crumb.log": 1, "debuglogs/vtl_01.bin": 1, "debuglogs/xfb_g01.bin": 1,
                      "debuglogs/tty.log": 1}

    def test_wii_clean_takes_run_files_off_debuglogs_too(self):
        self.card.files.update({ROOT + n: c for n, c in {**self.PLAY_KEEPS, **self.PLAY_RUN_FILES,
                                                          "perf.log": 1, "save.mcd": 1}.items()})
        gone = wii_clean.clean(WII)
        self.assertEqual(sorted(gone), sorted(["perf.log", *self.PLAY_RUN_FILES]))
        self.assertEqual(set(self.card.files), {ROOT + n for n in [*self.PLAY_KEEPS, "save.mcd"]})

    def test_a_play_run_takes_off_what_it_made_in_debuglogs(self):
        self.card.files.update({ROOT + n: c for n, c in {**self.PLAY_KEEPS, **self.PLAY_RUN_FILES,
                                                          "debuglogs/ptrace.log": 1, "autoboot.txt": 1}.items()})
        before = {"debuglogs/play.log", "debuglogs/hb.log", "debuglogs/vtl_20261019-153000.bin"}
        wii_lab.CARD.update(wii=WII, before=before, ours={"autoboot.txt", "debuglogs/ptrace.log"})
        wii_lab.finish_card()
        self.assertEqual(set(self.card.files), {ROOT + n for n in self.PLAY_KEEPS})   # dvd.log is new, and kept

    def test_a_play_run_that_never_returns_records_its_debuglogs_files(self):
        wii_lab.CARD.update(wii=WII, before={"debuglogs/play.log"}, ours={"autoboot.txt", "debuglogs/ptrace.log"})
        self.card.online = False
        wii_lab.finish_card()
        recorded = set(wii_clean._pending_load()[WII])
        self.assertTrue({"debuglogs/ptrace.log", "debuglogs/crumb.log", "debuglogs/tty.log"} <= recorded)
        self.assertFalse({"debuglogs/play.log", "debuglogs/hb.log", "debuglogs/dvd.log"} & recorded)



class FirstListing(unittest.TestCase):
    """card_ls_sure (issue #71): HBC resets a connection now and then; the queue's logs of 2026-12-19 have the words."""
    RESET = Result(1, "", "hbc.py: [WinError 10054] An existing connection was forcibly closed by the remote host")
    GOOD = Result(0, '[{"name": "settings.ini", "size": 9, "type": "f"}, {"name": "saves", "size": 0, "type": "d"}]')

    def ls(self, *answers):
        with mock.patch.object(wii_targets, "hbc", side_effect=answers) as calls, mock.patch.object(wii_targets.time, "sleep"), \
                mock.patch.object(wii_targets, "wait_in_hbc") as ready, contextlib.redirect_stdout(io.StringIO()) as out:
            return wii_targets.card_ls_sure(WII, "sd:/wiistation"), calls.call_count, ready.call_count, out.getvalue()

    def test_a_reset_is_tried_again_and_logged(self):
        files, calls, ready, out = self.ls(self.RESET, self.GOOD)
        self.assertEqual((files, calls, ready), ({"settings.ini": 9}, 2, 1))
        self.assertIn("try 1 of 3 failed: hbc.py: [WinError 10054]", out)

    def test_three_failures_are_the_end(self):
        self.assertEqual(self.ls(*[self.RESET] * 3)[:3], (None, 3, 2))

    def test_a_missing_folder_is_an_answer(self):
        self.assertEqual(self.ls(Result(1, "", "Wii returned ENOENT (No such file or directory)"))[:3], (None, 1, 0))

    def test_no_listing_starts_and_deletes_nothing(self):
        with mock.patch.object(wii_targets, "hbc", return_value=self.RESET), mock.patch.object(wii_targets.time, "sleep"), \
                mock.patch.object(wii_targets, "wait_in_hbc"), mock.patch.object(wii_clean, "hbc") as rm, \
                mock.patch.object(wii_clean, "refuse_production"), contextlib.redirect_stdout(io.StringIO()):
            self.assertRaises(SystemExit, wii_clean.clean, WII)
            self.assertRaises(SystemExit, wii_lab.protect_card, WII, ["autoboot.txt"])
            rm.assert_not_called()


if __name__ == "__main__":
    unittest.main()
