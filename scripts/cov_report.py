"""cov_report.py -- which of WiiStation's own code a run executed (PROBES=cov builds).

  cov_report.py index ELF OUT.json            build the site table of one cov build (slow, once per DOL)
  cov_report.py merge  OUT.json RUN... [--chain FILE]   per-game and total coverage per subsystem
  cov_report.py funcs  OUT.json RUN... [--sub NAME] [--max N]   functions NOT executed, biggest first
  cov_report.py files  OUT.json RUN... [--sub NAME] [--max N]   blocks and hits per file
  cov_report.py fn     OUT.json RUN... --file PATH [--max N]    blocks and hits per function of one file
  cov_report.py dump   IDX.json RUN... --out DIR/cov.json --rev GITREV [--repo DIR] [--pick PICK.txt]
                       [--deps BUNDLE [--ra-https 0|1]]   (BUNDLE: scripts/depbundle.sh output; stored as "build_deps")
  cov_report.py adddeps COV.json BUNDLE [--ra-https 0|1] [--note TEXT]   add "build_deps" to an existing reference
                       [--dol-sha S --chain-name C --key K --run NAME --note TEXT]
                       the covered sites of the union, for cov_gate.py. It records the git revision the cov build was made
                       from (required: the gate refuses a reference whose source it cannot place) and copies the index to
                       DIR/idx.json (named relative, so the folder can move). wsx.sh covbase writes
                       $GAME_LIBRARY/cov/<rev12>_<chain>_<key>/cov.json; abcheck uses only the store measured on exactly the revision it stands for (cov_gate.py --find).
                       --pick keeps only the games that cov_pick.py chose (its "game N + ..." lines)
  cov_report.py cmpcov A.json B.json [--max N]   blocks only in A / only in B, per subsystem and function

How it works: the cov build compiles every basic block of our code with a call to
__sanitizer_cov_trace_pc (-fsanitize-coverage=trace-pc). `index` lists those call sites in the ELF
and maps each to file:line:function (innermost frame, so an inlined function counts as itself). A run writes
cov_NN.bin per game (a bitmap of call sites hit, src/wii/perf_prof.c),
counted only inside the coverage window: go()'s Execute loop (COV2 files; loader, menu and boot code outside it are not counted).
Blocks are the unit; a function is "executed" when any of its blocks ran.

Index version 3 (scan_elf(): one `objdump -d -l` pass, about 4 s) also holds a "lines" map {file: {line: [site index]}}:
for every source line ALL the blocks whose instructions carry it (a block = the address range from one site to the next
within a function). cov_gate.py needs it: a changed line counts as run only when every block that carries it ran, so a line
in the middle of a block that never ran is not "covered" by that block's first line. A line that appears nowhere in the map
carries no instructions. An index without "lines" (version 2) is refused by the gate: re-run `index` on the ELF. Only code compiled with the
flag is in the table: the game's own sources and the OpenGX library, not libogc, Lightrec or Dolphin.
"""
import json
import os
import posixpath
import re
import shutil
import struct
import subprocess
import sys

import tools


def devkit_bin(name):
    """A devkitPPC tool: $DEVKITPRO/devkitPPC/bin/NAME (DEVKITPRO from ~/wii-tools.env, scripts/tools.py)."""
    return os.path.join(tools.get("DEVKITPRO"), "devkitPPC", "bin", name)


# (name, regex on the repo-relative path, optional regex on the function name); first match wins.
# The function rule lets sio.c and misc.c split (memory cards and save states live inside them).
SUBSYSTEMS = [
    # Paths are repo-relative, either layout: src/core/sio.c today, sio.c in a tree from before the 2026-11-29 move
    # (an old revision's reference), hence (^|/) for a core file and both folder names for the rest.
    ("vendor", r"^deps/(rcheevos|stb|mii)|^C:/|^deps/(libsmb2|smb2)", None),
    ("memcard-state", r"statetool", None),
    ("memcard-state", r"(^|/)(sio|misc)\.c$", r"Mcd|mcd|[sS]tate|events_restore|calcCrc"),
    ("pads-sio", r"(^|/)sio\.c$|PadWiiSX|PadSSSPSX|PlugPAD|HidController/|gc_input/|coop\.c|buttonfiles|autoinput", None),
    ("cd-readers", r"(^|/)(cdriso|cdimg_util|ppf|sub_cache)\.[ch]|^deps/(libiso9660|libchdr)|fileBrowser/iso9660", None),
    ("cdrom", r"(^|/)(cdrom|decode_xa)\.c", None),
    ("disc-load", r"(^|/)misc\.c$", r"Cdrom|Cdrom|Load$|PSXGetFileType|CheckPsxType|CheckCdrom|mmssdd|GetCdromFile|BiosBootBypass|SetBootRegs|SendPcsx|RecvPcsx"),
    ("disc-change", r"disc_change|DiscChange|next_disc|m3u", None),
    ("spu", r"^(src/plugins/)?dfsound/|(^|/)spu\.c|^(Gamecube|src/wii)/(spu|aesnd|audio|ratectl|sdl)", None),
    ("gpu-opengx", r"^(GlesGpu|src/plugins/gpu/gles)/|^deps/opengx/|PlugGPU", None),
    ("gpu-soft", r"^(SoftGPU|gpulib|src/plugins/gpu/soft|src/plugins/gpu/lib)/|(^|/)gpu\.c", None),
    ("mdec", r"(^|/)mdec\.c", None),
    ("gte", r"(^|/)gte", None),
    ("cpu-core", r"(^|/)(psxinterpreter|lightrec|r3000a|psxbios|psxmem|psxhw|psxcounters|psxdma|misc|coredebug)\.|^(Gamecube|src/wii)/(lightrec|vm/)|(^|/)mem2_manager", None),
    ("ppc-old-dynarec", r"^(src/core/)?ppc/", None),   # the pre-Lightrec PowerPC recompiler: linked, never run
    ("achievements", r"achievements|ach_|rc_|ra_transport|ra_fault", None),
    ("menu-ui", r"menu|explorer|cover|font|settings|config|lang|libgui|screenshot|players|theme|keyboard|PointerArt|vi_encoder", None),
    ("loader-fs", r"fileBrowser|smb|dvd|fat|chain|boot|GamecubeMain|plugins?\.c|Plugin\.c|database", None),
    ("diagnostics", r"perf_prof|DEBUG|ws_crash|hb_|hbc_|lab_|hprof|lc\.c|ws_rc_mem|ogc_compat|wpad_leds|wpad_queue|framecap_wait", None),
]


def subsystem(path, fn=""):
    for name, rx, frx in SUBSYSTEMS:
        if re.search(rx, path, re.I) and (frx is None or re.search(frx, fn)):
            return name
    return "other"


def norm(path):
    p = path.replace("\\", "/")
    m = re.search(r"/(?:ws-test-method|[Ww]ii[Ss]tation[^/]*|ws-[a-z0-9_-]+)/(.*)$", p)
    if m:
        p = m.group(1)
    top = ("src/core", "src/wii", "src/ui", "src/features", "src/plugins", "Gamecube", "GlesGpu", "SoftGPU", "dfsound", "deps", "HidController", "gpulib", "ppc")
    p = re.sub(r"^.*?/(%s)/" % "|".join(top), r"\1/", p) if "/" in p and not p.startswith(tuple(t + "/" for t in top)) else p
    # the Makefile names sources through its own folder, with a .. step (from src/wii/.. to src/core/cdriso.c;
    # from Gamecube/.. before the move): normpath folds it
    return posixpath.normpath(p) if "/" in p else p


_FUNC = re.compile(r"^[0-9a-f]+ <(.*)>:$")
_INS = re.compile(r"^([0-9a-f]+):\t(.*)$")
_LOC = re.compile(r"^(\S.*?):(\d+)(?: \(discriminator \d+\))?$")
_SITE = re.compile(r"^bl\s+[0-9a-f]+ <__sanitizer_cov_trace_pc>")


def scan_elf(elf):
    """One objdump pass over .text (line table included). Returns (sites, lines):
    sites  the call-site addresses of __sanitizer_cov_trace_pc, in address order (one per basic block);
    lines  {file: {line: [site index, ...]}}: for every source line, the blocks that hold at least one instruction carrying it.
    A block is the address range from its site to the next site of the same function (the instructions before a function's
    first site belong to its first block). The line of an instruction comes from the ELF line table (the innermost
    location: an inlined header function counts as its own file and line), so a line in the middle of a block is
    attributed to that block, not only the block's first line."""
    p = subprocess.Popen([devkit_bin("powerpc-eabi-objdump.exe"), "-d", "-l", "--no-show-raw-insn", elf],
                         stdout=subprocess.PIPE, text=True, errors="replace", bufsize=1 << 20)
    sites = []
    lines = {}
    fsites = []   # (address, global site index) of the current function
    fins = []     # (address, file, line) of every instruction of the current function that has a location
    loc = None
    normc = {}

    def flush():
        if fsites and fins:
            j = 0
            for addr, f, ln in fins:
                while j + 1 < len(fsites) and addr >= fsites[j + 1][0]:
                    j += 1
                lines.setdefault(f, {}).setdefault(ln, set()).add(fsites[j][1])
        fsites.clear()
        fins.clear()

    for raw in p.stdout:
        raw = raw.rstrip("\n")
        m = _INS.match(raw)
        if m:
            addr = int(m.group(1), 16)
            if _SITE.match(m.group(2)):
                fsites.append((addr, len(sites)))
                sites.append(addr)
            if loc:
                fins.append((addr, loc[0], loc[1]))
            continue
        m = _FUNC.match(raw)
        if m:
            flush()
            loc = None
            continue
        m = _LOC.match(raw)
        if m:
            f = normc.get(m.group(1))
            if f is None:
                f = normc[m.group(1)] = norm(m.group(1))
            loc = (f, int(m.group(2)))
    flush()
    if p.wait():
        raise SystemExit("objdump failed on %s" % elf)
    return sites, {f: {ln: sorted(bl) for ln, bl in d.items()} for f, d in lines.items()}


def index(elf, outp):
    sites, blines = scan_elf(elf)
    # the return address is the instruction after the bl
    ret = [a + 4 for a in sites]
    p = subprocess.Popen([devkit_bin("powerpc-eabi-addr2line.exe"), "-f", "-C", "-e", elf], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, text=True)
    res = []
    inp = "\n".join("0x%x" % (a - 4) for a in ret) + "\n"   # the bl itself carries the line of its block
    out, _ = p.communicate(inp)
    lines = out.splitlines()
    for i, a in enumerate(ret):
        fn, loc = lines[2 * i], lines[2 * i + 1]
        m = re.match(r"(.*):(\d+)(?: .*)?$", loc)
        f, ln = (norm(m.group(1)), int(m.group(2))) if m else ("?", 0)
        res.append([a, f, fn, ln])
    # version 3: "lines" = {file: {line: [index into sites, ...]}}, every block that holds an instruction of that line
    json.dump({"version": 3, "elf": elf, "sites": res, "lines": {f: {str(k): v for k, v in d.items()} for f, d in blines.items()}},
              open(outp, "w"), separators=(",", ":"))
    print("indexed %d blocks, %d source lines in %s" % (len(res), sum(len(d) for d in blines.values()), outp))


def load_cov(path):
    d = open(path, "rb").read()
    magic, base, words = struct.unpack(">3I", d[:12])
    if magic == 0x434f5631:
        raise SystemExit("%s: a COV1 file is not windowed: remake with covbase" % path)
    if magic != 0x434f5632:
        raise SystemExit("%s: not a COV2 file" % path)
    bits = d[12:]
    return base, words, bits


def covered_set(run, game, base_words_cache={}):
    base, words, bits = load_cov(os.path.join(run, "cov_%02d.bin" % game))
    s = set()
    # bits are big-endian u32 words, bit (d & 31) of word d >> 5
    for wi in range(len(bits) // 4):
        v = struct.unpack_from(">I", bits, 4 * wi)[0]
        while v:
            low = v & -v
            d = wi * 32 + low.bit_length() - 1
            s.add(base + 4 * d)
            v ^= low
    return s


def run_games(run):
    # a failed game leaves a gap in the numbering: take every file up to 200 (merged runs go past 64)
    return [i for i in range(1, 201) if os.path.exists(os.path.join(run, "cov_%02d.bin" % i))]


def chain_names(chain):
    """game number -> '<folder name> | <input and settings>' (40 characters)."""
    if not chain or not os.path.exists(chain):
        return {}
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # python -I drops the script's folder from the path
    import chainfile
    return {g.n: os.path.basename(g.folder.rstrip("/")) + " | " + g.rest[:40] for g in chainfile.parse(chain)}


def table(idx):
    return json.load(open(idx))["sites"]


def covered_union(runs):
    u = {}
    for run in runs:
        for g in run_games(run):
            for a in covered_set(run, g):
                u[a] = u.get(a, 0) + 1
    return u


def summarize(sites, cov, label):
    funcs = {}  # (file, func) -> [total, hit]
    subs = {}
    for a, f, fn, ln in sites:
        k = (f, fn)
        e = funcs.setdefault(k, [0, 0])
        e[0] += 1
        s = subs.setdefault(subsystem(f, fn), {"blocks": 0, "hit": 0, "funcs": set(), "fhit": set()})
        s["blocks"] += 1
        s["funcs"].add(k)
        if a in cov:
            e[1] += 1
            s["hit"] += 1
            s["fhit"].add(k)
    print("%-16s %8s %8s %6s   %7s %7s %6s" % (label, "blocks", "hit", "%", "funcs", "hit", "%"))
    tb = th = tf = tfh = 0
    for name in sorted(subs):
        s = subs[name]
        print("%-16s %8d %8d %5.1f%%   %7d %7d %5.1f%%" % (name, s["blocks"], s["hit"], 100.0 * s["hit"] / max(1, s["blocks"]),
              len(s["funcs"]), len(s["fhit"]), 100.0 * len(s["fhit"]) / max(1, len(s["funcs"]))))
        tb += s["blocks"]; th += s["hit"]; tf += len(s["funcs"]); tfh += len(s["fhit"])
    print("%-16s %8d %8d %5.1f%%   %7d %7d %5.1f%%" % ("TOTAL", tb, th, 100.0 * th / max(1, tb), tf, tfh, 100.0 * tfh / max(1, tf)))
    skip = ("vendor", "ppc-old-dynarec")   # third-party and dead code: the number that matters for a refactor
    ob = sum(s["blocks"] for n, s in subs.items() if n not in skip)
    oh = sum(s["hit"] for n, s in subs.items() if n not in skip)
    of = sum(len(s["funcs"]) for n, s in subs.items() if n not in skip)
    ofh = sum(len(s["fhit"]) for n, s in subs.items() if n not in skip)
    print("%-16s %8d %8d %5.1f%%   %7d %7d %5.1f%%" % ("OWN (no vend/ppc)", ob, oh, 100.0 * oh / max(1, ob), of, ofh, 100.0 * ofh / max(1, of)))
    return funcs


def idx_path(covjson_path, cj):
    """the index a cov json names: relative to the json's folder (version 2) or absolute (old files)"""
    p = cj["idx"]
    return p if os.path.isabs(p) else os.path.join(os.path.dirname(os.path.abspath(covjson_path)), p)


def cmpcov(pa, pb, top):
    ja, jb = json.load(open(pa)), json.load(open(pb))
    sa, sb = set(ja["hit"]), set(jb["hit"])
    sub = {s[0]: (s[1], s[2]) for s in table(idx_path(pa, ja))}   # both files must come from the same cov build
    for title, only in (("only in A", sa - sb), ("only in B", sb - sa)):
        per, fun = {}, {}
        for ad in only:
            f, fn = sub.get(ad, ("?", "?"))
            per[subsystem(f, fn)] = per.get(subsystem(f, fn), 0) + 1
            fun[(f, fn)] = fun.get((f, fn), 0) + 1
        print("%s: %d blocks (A %d, B %d, both %d)" % (title, len(only), len(sa), len(sb), len(sa & sb)))
        for k, v in sorted(per.items(), key=lambda kv: -kv[1]):
            print("  %-16s %6d" % (k, v))
        for (f, fn), v in sorted(fun.items(), key=lambda kv: -kv[1])[:top]:
            print("    %5d  %s  %s" % (v, f, fn))


def deps_of(bundle, ra_https):
    """(build_deps, build_config) from a scripts/depbundle.sh bundle: depset.parse() lists, and the configuration they come from.
    The cov build is the debug build with the cov probe preset; the HTTPS stack is built only when build_ogc3/deps/ra_https exists
    (ra_https "0"/"1"/None = unknown), so a source only that configuration compiles is NOT in the set: cov_gate.py still counts every
    C/C++/header file anywhere in the repo."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # python -I drops the script's folder from the path
    import depset
    d = depset.parse(bundle)
    cfg = {"preset": "cov", "ra_https": ra_https if ra_https in ("0", "1") else "unknown", "mirror_root": d.get("root"),
           "objects": d.get("objects")}
    return d, cfg


def adddeps(covjson, bundle, rest):
    """cov_report.py adddeps COV.json BUNDLE [--ra-https 0|1] [--note TEXT]: add or replace "build_deps" (and "build_config") of an
    existing reference, from the .d bundle of a build of (at least) the same sources. The note records where it came from."""
    ra = rest[rest.index("--ra-https") + 1] if "--ra-https" in rest else None
    note = rest[rest.index("--note") + 1] if "--note" in rest else None
    cj = json.load(open(covjson))
    cj["build_deps"], cj["build_config"] = deps_of(bundle, ra)
    if note:
        cj["build_config"]["note"] = note
    json.dump(cj, open(covjson, "w"))
    print("adddeps: %s now has build_deps (%d files, %d units)" % (covjson, len(cj["build_deps"]["all"]), len(cj["build_deps"]["tu"])))


def main():
    a = sys.argv[1:]
    if len(a) < 2:
        sys.exit(__doc__)
    cmd = a[0]
    if cmd == "index":
        return index(a[1], a[2])
    if cmd == "cmpcov":   # A.json B.json [--max N]: what A credits that B does not (A = probe union, B = the chain's own run)
        return cmpcov(a[1], a[2], int(a[a.index("--max") + 1]) if "--max" in a else 15)
    if cmd == "adddeps":   # COV.json BUNDLE [--ra-https 0|1] [--note TEXT]: add (or replace) build_deps of an existing reference
        return adddeps(a[1], a[2], a[3:])
    idx = a[1]
    opts = {}
    runs = []
    i = 2
    while i < len(a):
        if a[i] in ("--chain", "--sub", "--max", "--out", "--file", "--pick", "--rev", "--repo", "--dol-sha", "--chain-name", "--key", "--run", "--note",
                    "--deps", "--ra-https"):
            opts[a[i]] = a[i + 1]
            i += 2
        else:
            runs.append(a[i]); i += 1
    sites = table(idx)
    if cmd == "merge":
        names = chain_names(opts.get("--chain"))
        for run in runs:
            for g in run_games(run):
                cov = {x: 1 for x in covered_set(run, g)}
                hit = sum(1 for s in sites if s[0] in cov)
                print("game %2d %-50s blocks hit %6d (%.1f%% of %d)" % (g, names.get(g, ""), hit, 100.0 * hit / len(sites), len(sites)))
        print()
        summarize(sites, covered_union(runs), "UNION")
    elif cmd == "funcs":
        cov = covered_union(runs)
        funcs = {}
        for a_, f, fn, ln in sites:
            e = funcs.setdefault((f, fn), [0, 0, ln]); e[0] += 1; e[1] += (a_ in cov)
        want = opts.get("--sub")
        rows = [(v[0], k, v[1]) for k, v in funcs.items() if v[1] == 0 and (not want or subsystem(k[0], k[1]) == want)]
        rows.sort(reverse=True)
        for n, (f, fn), h in rows[:int(opts.get("--max", 60))]:
            print("%5d blocks  %-12s %s  %s" % (n, subsystem(f, fn), f, fn))
        print("%d functions never executed%s" % (len(rows), " in " + want if want else ""))
    elif cmd == "files":   # per-file blocks and hits, for one subsystem (--sub) or all
        cov = covered_union(runs)
        want = opts.get("--sub")
        files = {}
        for a_, f, fn, ln in sites:
            if want and subsystem(f, fn) != want:
                continue
            e = files.setdefault(f, [0, 0]); e[0] += 1; e[1] += (a_ in cov)
        for f, (n, h) in sorted(files.items(), key=lambda kv: -kv[1][0])[:int(opts.get("--max", 60))]:
            print("%6d %6d %5.1f%%  %s" % (n, h, 100.0 * h / n, f))
    elif cmd == "fn":   # per-function blocks and hits of one file (--file)
        cov = covered_union(runs)
        funcs = {}
        for a_, f, fn, ln in sites:
            if f == opts["--file"]:
                e = funcs.setdefault(fn, [0, 0]); e[0] += 1; e[1] += (a_ in cov)
        for fn, (n, h) in sorted(funcs.items(), key=lambda kv: -kv[1][0])[:int(opts.get("--max", 80))]:
            print("%6d %6d %5.1f%%  %s" % (n, h, 100.0 * h / n, fn))
    elif cmd == "dump":
        if not opts.get("--rev"):
            sys.exit("dump needs --rev GITREV: the git revision the cov build was made from (cov_gate.py refuses a reference whose source it cannot place)")
        if "--pick" in opts:
            picks = [int(m.group(1)) for l in open(opts["--pick"]) for m in [re.match(r"game\s+(\d+)", l)] if m]
            cov = {}
            for run in runs:
                for g in picks:
                    for ad in covered_set(run, g):
                        cov[ad] = cov.get(ad, 0) + 1
        else:
            cov = covered_union(runs)
        # the index is copied next to the json and named relative to it: the folder can move ($GAME_LIBRARY/cov/...)
        outdir = os.path.dirname(os.path.abspath(opts["--out"]))
        os.makedirs(outdir, exist_ok=True)
        dst = os.path.join(outdir, "idx.json")
        if os.path.abspath(idx) != dst:
            shutil.copyfile(idx, dst)
        rev = subprocess.run(["git", "-C", opts.get("--repo", "."), "rev-parse", "--verify", opts["--rev"] + "^{commit}"],
                             capture_output=True, text=True)
        if rev.returncode:
            sys.exit("dump: --rev %s is not a commit of %s" % (opts["--rev"], opts.get("--repo", ".")))
        meta = {k[2:]: opts[k] for k in ("--dol-sha", "--chain-name", "--key", "--run", "--note") if k in opts}
        out = {"version": 3, "window": "go", "rev": rev.stdout.strip(), "idx": "idx.json", "meta": meta, "hit": sorted(cov)}
        if "--deps" in opts:   # the dependency set of the cov build (scripts/depbundle.sh bundle): what can change the DOL
            out["build_deps"], out["build_config"] = deps_of(opts["--deps"], opts.get("--ra-https"))
        json.dump(out, open(opts["--out"], "w"))
        print("wrote", opts["--out"], len(cov), "blocks, rev", rev.stdout.strip()[:12], "idx", dst,
              "build_deps %d files" % len(out["build_deps"]["all"]) if "build_deps" in out else "(no build_deps)")


if __name__ == "__main__":
    main()
