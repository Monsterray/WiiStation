"""wii_clean.py [--dry-run] [--wii IP] -- take the test runs' files off the bench Wii's card.

Deletes from sd:/wiistation only what wii_lab.py runs leave there: their logs (perf, hb, dvd,
tty, lab, atrace, ptrace, vramio, ...), dumps (vram*, vsig_*, vtl_*, hprof_*, aq_*, xfb*.bin), run
inputs (autoboot/autoinput, and input scripts that are copies of scripts/autoinput/*.txt),
and stale files (settingsRX2022.cfg, smbtrace.log). settings.ini is never deleted (nor read:
an SMB password may be in it); a run's settings are lab_settings.ini, which stays (only a lab run
reads it, and the next run replaces it). Saves, button configs
(control*.cfg), BIOS, games (also the ones --send-isos sent: a copy takes minutes), fonts and languages stay. Queue it like any bench job:
  python $WII_BENCH add --cwd <repo> -- \\
      python scripts/wii_clean.py
"""
import fnmatch, os, pathlib, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wii_targets import bench_wii, card_ls, hbc, parser, refuse_production  # noqa: E402

REPO = pathlib.Path(__file__).resolve().parents[1]
LOGS = ["perf.log", "hb.log", "dvd.log", "tty.log", "lab.log", "atrace.log", "ptrace.log",
        "vramio.log", "menu.log", "menu_crumb.log", "pcring.log", "emu.log", "smbtrace.log", "padtrace.csv", "quit.log"]
DUMPS = ["vram.bin", "vram_*.bin", "vsig_*.bin", "vtl_*.bin", "hprof_*.bin", "aq_*.bin", "xfb.bin", "xfb_*.bin"]
INPUTS = ["autoboot.txt", "autoboot.txt.disabled", "autoinput.txt", "crashtest.txt", "hangtest.txt"]
STALE = ["settingsRX2022.cfg"]


PENDING = pathlib.Path.home() / ".wiistation_pending_clean.json"   # {wii ip: [paths under sd:/wiistation]}


def card_path(p):
    return p if ":" in p else f"sd:/wiistation/{p}"


def remove_paths(wii, paths):
    """rm each path (relative to sd:/wiistation, may be nested); returns those that failed.
    Only names this tool or a run itself recorded: never a listing of the card. A file that is not
    there is not a failure; hbc.py says so as "Wii returned ENOENT (No such file or directory)"."""
    failed = []
    for p in paths:
        r = hbc(wii, "rm", card_path(p), timeout=60)
        if r.rc and "ENOENT" not in r.text:
            failed.append(p)
    return failed


def _pending_load(path=None):
    import json
    try:
        return json.loads((path or PENDING).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def _pending_save(data, path=None):
    import json
    path = path or PENDING
    if data:
        path.write_text(json.dumps(data, indent=1), encoding="utf-8")
    elif path.exists():
        path.unlink()


def record_pending(wii, paths, path=None):
    """A run could not clean the card (the Wii never came back to HBC): remember the file
    names (never contents) so the next job on this Wii takes them off first."""
    data = _pending_load(path)
    data[wii] = sorted(set(data.get(wii, [])) | set(paths))
    _pending_save(data, path)


def process_pending(wii, path=None):
    """Take off what an earlier run left behind on this Wii; call it before anything else."""
    data = _pending_load(path)
    todo = data.get(wii)
    if not todo:
        return
    failed = remove_paths(wii, todo)
    if failed:
        data[wii] = failed
        print(f"still on {wii}'s card from an earlier run: {', '.join(failed)}")
    else:
        data.pop(wii)
        print(f"took off the earlier run's {len(todo)} left-over files from {wii}'s card")
    _pending_save(data, path)


def doomed(files):
    scripts = {p.name for p in (REPO / "scripts/autoinput").glob("*.txt")}
    out = []
    for name, size in sorted(files.items()):
        if (name in LOGS or name in INPUTS or name in STALE or name in scripts
                or any(fnmatch.fnmatch(name, p) for p in DUMPS)):
            out.append(name)
    return out


def clean(wii, dry_run=False):
    refuse_production(wii, "wii_clean.py")   # it deletes files: never on the production Wii
    files = card_ls(wii, "sd:/wiistation")
    if files is None:
        sys.exit("hbc.py ls sd:/wiistation failed: nothing was deleted")
    gone = doomed(files)
    total = sum(files[n] for n in gone)
    for name in gone:
        if dry_run:
            print(f"would delete {name} ({files[name]} bytes)")
            continue
        r = hbc(wii, "rm", f"sd:/wiistation/{name}", timeout=60)
        if r.rc:
            print(f"could not delete {name}: {r.text}")
    kept = sorted(set(files) - set(gone))
    print(f"{'would delete' if dry_run else 'deleted'} {len(gone)} files ({total / 1e6:.1f} MB); "
          f"kept {len(kept)}: {', '.join(kept)}")
    return gone


if __name__ == "__main__":
    # argparse refuses unknown flags and prefixes: a --dry-ruun typo once performed a real delete
    ap = parser(__doc__)
    ap.add_argument("--dry-run", action="store_true", help="list what would go; delete nothing")
    ap.add_argument("--wii", help="another bench Wii than the queue's $WII_BENCH_IP")
    a = ap.parse_args()
    target = bench_wii("wii_clean.py", a.wii)
    if not a.dry_run:
        process_pending(target)
    clean(target, a.dry_run)
