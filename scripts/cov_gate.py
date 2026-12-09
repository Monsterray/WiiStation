"""cov_gate.py BASE NEW --base-cov COV.json [--new-cov COV.json] [--repo DIR] [--json]

The accuracy half of the A/B gate. A bit-exact A/B only proves "no behavior change" for code the
reference run executes; this lists what the change touches and whether the reference run executed it.

  BASE, NEW   git revisions (NEW may be "WORKTREE" for the uncommitted tree: tracked edits and the untracked,
              non-ignored files, which the Makefile wildcards compile, as added files)
  --base-cov  coverage of the reference set on a cov build of BASE (cov_report.py dump): the lines
              the change REMOVES or REWRITES are looked up here
  --new-cov   the same for a cov build of NEW: the lines the change ADDS or REWRITES (optional; without
              it added code is NOT PROVEN: the base coverage knows nothing about lines that did not exist)

How a changed line is judged (the reference index maps every source line to ALL the blocks whose instructions carry
that line, from the ELF line table; a block is the address range from one coverage site to the next):
  - the line carries instructions: EXERCISED only when every block that carries it ran; a line in the middle of a
    block that never ran is NOT EXERCISED (the site sits on the block's first line, not on the line that changed)
  - the line carries no instructions and is blank or comment-only: ignored
  - the line carries no instructions and holds anything else (a declaration, a macro, an initializer, a brace, a
    line the compiler merged into its neighbour): NOT PROVEN, such a line can change code elsewhere
  - lines the change adds beyond the ones it removes (counting only lines with code, so added comments and blank
    lines are free): NOT PROVEN without --new-cov
Per changed function it says EXERCISED, PARTLY (some changed lines ran), NOT EXERCISED, or NOT PROVEN. Changed files
that can change the DOL but have no coverage data (Makefiles, assembly, data, linker scripts, build scripts, binary
files, files with no line hunks) are NOT PROVEN as a whole ("OUTSIDE the method"); only files that cannot change the
DOL are ignored (affects_dol() below; the list follows from how scripts/build.sh and src/wii/Makefile_Wii work). Host tests
(host_test(): tests/ files only tests/menu_engine/run.sh uses, such as tests/seats_test.c and its golden file) are listed as
"host-side code (host tests ...)" and take no part in the result.
Exit codes: 0 = all changed code was executed and nothing is outside the method, 3 = not, 4 = nothing to judge (no
difference between the revs, bad revs, or only files that cannot affect the DOL), 5 = not judged because the reference
was measured on other source or has no line map: never a pass.
Exact binding: a reference file (cov_report.py dump, version 2) records the git revision of its cov build. The gate judges
only when that revision is exactly the revision the reference stands for (--base-cov: BASE, --new-cov: NEW; WORKTREE is
refused). There is no "nearby revision" rule: a reference measured on another revision, one without a revision, and one whose
revision this repository does not know are all "COVERAGE: not judged (...)", exit 5. Fix: `wsx.sh covbase` at BASE (or
ABC_BASE_COV=1 in abcheck). The run prints which reference it used. That the reference ran the same guest path as the gate run
it stands for is not checked here: abcheck proves it with `abcmp.py --refcheck` before it calls this gate.
Which lines changed (fifth audit): the hunks come from a diff of the two files with the comments stripped and the white space
normalized (code_view()), not from git's diff of the raw text. A line whose code differs is in a hunk on its side even when
its own text did not change (a moved comment delimiter turns it into code, or into comment); a pure comment edit is no change.
A changed line inside a function header (first header line to the opening brace) is NOT PROVEN only when the function exists
on both sides under one name and its header (comments stripped, white space normalized) differs: the callers' code changes
without an edit. A function added or removed is no signature change: its lines are judged like any added or removed code (the
new ones by the new-side coverage) and its callers are changed lines too. A header the scanner cannot read (trailing return
type, a macro after the parameters, a try block, a constructor's initializer list, K&R) is NOT PROVEN whenever it changes.
  cov_gate.py --find KEY REV [--repo DIR] DIR...         print the reference file for chain key KEY measured on exactly REV
                                                         (the store <dir>/*_KEY/cov.json whose revision resolves to REV);
                                                         none: message on stderr, exit 1
  cov_gate.py --affecting BASE NEW [--repo DIR]          print the changed files that can affect the DOL (also the
                                                         untracked ones for NEW=WORKTREE); exit 0 none, 10 some
  cov_gate.py --untracked [--repo DIR]                   print the untracked, non-ignored files that can affect the
                                                         DOL (the build copies them); exit 0 none, 10 some
"""
import difflib
import json
import posixpath
import re
import subprocess
import sys
import os

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import cov_report  # noqa: E402
import depset  # noqa: E402

# files the line logic can judge (the index maps lines of these; assembly never has instrumented blocks, so it ends NOT PROVEN)
CODE = (".c", ".cpp", ".cc", ".inc", ".h", ".hpp", ".s", ".S")

# What can change the DOL? Decided from the build's real dependencies, not from a list of folders (third audit, finding C):
#   1. a file in the dependency set of the cov build (cov.json "build_deps", every .d file of the devkitPro build: sources,
#      headers, sources that other sources #include), always;
#   2. the build itself: scripts/build.sh and its helpers, the Makefiles, linker scripts, specs;
#   3. any C, C++, assembly or header source anywhere in the repo, in the set or not (conservative: the set comes from ONE
#      build configuration, and another one, for example with the HTTPS stack, compiles and #includes more: src/wii/
#      ra_transport.c includes ../tests/achievement_seed.c there);
#   4. .gitattributes and .gitmodules (line-ending rules and submodule pins change what a checkout feeds the build);
#   5. everything else, an unknown file type (a font, a language file, a picture, a binary) included, except the files that are
#      host-only. Host-only (fifth audit, finding 7) means one of:
#        - documentation: `*.md` and Docs/ (no build reads it);
#        - a file under scripts/, tests/, host_tests/, tools/, baselines/, .claude/, .agents/, .runs/, .profiles/, profiles/ or
#          release/sd/wiistation/ that nothing which builds the DOL names (`referenced()` below). The build reads files that never show in a
#          .d file (an .incbin or bin2o input), so a folder name alone proves nothing: the file counts unless a search of the build
#          inputs finds no mention of it.
#      LICENSE, .gitignore, .editorconfig, .cbmignore and build.log are host-only too.
SRC_EXT = (".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".inc", ".inl", ".s", ".S", ".asm", ".ld", ".specs", ".mk")
HOST_FOLDERS = ("scripts/", "tests/", "host_tests/", "tools/", "baselines/", ".claude/", ".agents/", ".runs/", ".profiles/",
                "profiles/", "release/")
NO_EFFECT_FILES = {"LICENSE", ".gitignore", ".editorconfig", ".cbmignore", "build.log"}
BUILD_FILES = {".gitattributes", ".gitmodules"}
BUILD_SCRIPTS = {"scripts/build.sh", "scripts/tools_env.sh", "scripts/fetch_deps.sh", "scripts/build-ra-https.sh"}
# wsx.sh and depbundle.sh are not in the list: `wsx.sh build` only forwards LIBOGC/PROBES to build.sh, and depbundle.sh only lists
# dependencies. What the host scripts change in a RUN (settings, input, options) is measured instead: the reference's per-vblank
# guest record and run-input files must equal the gate run's (abcmp.py --refcheck).
DEP = {}   # the dependency set of the reference(s) in use (set_deps), {} when a reference has none

# HOST-SIDE CODE (sixth audit, finding 2). The A/B record (per-vblank guest hashes) shows only the guest. Code whose effect depends
# on the HOST clock, or that exists only for the host, can change without any change in the record, and a coverage run of it
# differs from run to run (two cov runs of the same code differed in hb_probe.c slot_give), so "it ran in the reference and the A/B
# is identical" proves nothing about it. A changed code line in one of these is NOT PROVEN, "host-side code: the record cannot
# see its effect", whatever the coverage says. Path -> None (the whole file) or the set of function names in it (only those are
# host-side); a path ending in "/" is a whole folder. A function is listed by the name func_ranges() gives it.
# Keeping it current: grep the sources for the host clock (gettime(, SYS_Time, gettimeofday, ticks_to_, timeGetTime) and for new
# host-only files (profiler, agent probe, log writer, crash report); a clock read that only feeds a log or a limiter belongs here, one
# that feeds guest state (the emulated clock, a timer the game sees) does NOT: that path is in the record. A short, justified list
# is the aim: a miss is a false PROVEN (blocker), a member that should not be here only a false NOT PROVEN.
HOST_SIDE = {
    # host-only: written for the host (profile counters, logs, the HBC agent), never read by the guest
    "src/wii/perf_prof.c": None, "src/wii/perf_prof.h": None,            # sampling profiler and the perf.log counters
    "src/wii/hb_probe.c": None,                                           # HBC agent probe: slot timing, netlog lines
    "deps/hbc_agent/": None,                                               # the HBC agent itself (network, overlay, safety)
    "src/wii/lab_net.c": None,                                            # lab-run network client
    "src/wii/DEBUG.c": None, "src/wii/profile.c": None,                  # on-screen debug text and section timers (host clock)
    "src/wii/boot_guard.c": None,                                         # start-up watchdog on the host clock
    # host clock: when a frame is waited for, skipped or dropped follows the wall clock, not the emulated one
    "src/wii/framecap_wait.c": None,                                      # the sleeping limiter wait (timer alarm)
    "src/plugins/gpu/soft/oldGpuFps.c": None,                                           # frame limiter and frame skip (timeGetTime)
    "src/plugins/gpu/soft/drawGX.c": {"timeGetTime", "SoftTimedFrameCap", "CalcFps"},   # Soft Timed's clock, limiter call, fps meter
    "src/plugins/gpu/gles/gpuPlugin.c": {"FrameSkipGx"},                                # skip decision from the limiter's lateness (FrameSkipBehind)
    "src/core/cdrom.c": {"cdrNetDefer"},                                       # deferral of a network read ends after NET_DEFER_MAX_MS of wall time
    "src/wii/HidController/KernelHID.c": {"HIDUpdateRegisters"},                   # pad poll rate on the host clock
    "src/plugins/dfsound/xa.c": {"timeGetTime_spu"},                                   # gettimeofday
    "src/features/achievements/achievements_official.c": {"achievements_official_wait"},           # waits on the network with a wall-clock limit
    "src/wii/ra_transport.c": {"system_ms"}, "src/features/achievements/ach_badge.c": {"now_ms"}, "src/features/achievements/ach_shot.c": {"us_since"},
}


def _listed(table, path, fn):
    for p, fns in table.items():
        if path == p or (p.endswith("/") and path.startswith(p)):
            if fns is None or fn in fns:
                return True
    return False


def host_side(path, fn):
    """True when a changed line of function fn in file path is host-side code (HOST_SIDE above)"""
    return _listed(HOST_SIDE, path, fn)


# CODE THAT RUNS AFTER THE RECORD (VSG5 audit). The record holds the guest per vblank, every picture the guest issued (the frame sequence:
# each XFB copy, hashed after it completed, with the display setup hash) and what the audio driver stored. What happens AFTER those
# points is not in it: the VI scanout and the pre-retrace swap (which buffer the TV shows, and when), the video encoder's registers,
# the audio hardware's side of the stream, and the menu (no game running, so no vblank record). A cov run executes these, and an
# identical A/B record says nothing about them: a changed line is NOT PROVEN, "runs after the record". Same format as HOST_SIDE:
# path -> None (whole file, or a folder with "/") or the function names. A miss is a false PROVEN, so a member stays when in doubt.
AFTER_RECORD = {
    "src/plugins/gpu/soft/drawGX.c": {
        "gc_vout_vsync",         # pre-retrace callback: rotates FRONT/NEXT and calls VIDEO_SetNextFramebuffer / VIDEO_Flush (scanout phase)
        "gx_vout_mode_changed",  # the copies it issues are in the record (kind 2) but its VIDEO_SetNextFramebuffer / VIDEO_Flush are not
        "gc_vout_disabled",      # black frame to the TV when video is off: scanout only, no copy is recorded
        "gx_vout_wait_idle",     # lifecycle drain: gate builds never have a copy in flight, so its pending-copy branch does not run there
        "gx_vout_busy",          # the in-flight test: a gate build waits for every copy, so it is always 0 there; production reads it per frame
        # output setup that runs in every chain but is neither recorded nor read back (audit 8, B1): deleting the retrace callback
        # registration freezes the TV in release and the A/B record stays identical
        "gc_vout_open",          # VIDEO_SetPreRetraceCallback(gc_vout_vsync) for the soft plugins
        "gx_vout_open",          # the same for OpenGX
        # audit 9: the copy-done interrupt handlers DO run in gate builds (the draw-done IRQ calls them; the present only waits for them), but
        # the XFB rotation they do (NEXT/BACK, new_frame, gc_present_pending, gx_present_inflight) is not in the record: it hashes the
        # buffer contents, not which buffer the TV shows next
        "gc_vout_copydone",      # rotates NEXT/BACK, sets new_frame, clears gc_present_pending
        "gx_vout_copydone",      # the same for OpenGX, guarded on gx_present_inflight
    },
    "src/wii/vi_encoder.c": None,           # I2C writes to the video encoder: the record has the requested gamma/trap state, not the registers
    "src/plugins/dfsound/sdl.c": {
        "SOUND_FillAudio",       # the SDL callback that takes the ring to the device: drv hashes what was stored, not what is played
        "InitSDL", "DestroySDL", # SDL audio subsystem start and stop
        "sdl_init",              # SDL_OpenAudio spec (rate, format, channels, buffer size, callback) and SDL_PauseAudio(0): the device side
        "sdl_finish",            # SDL_PauseAudio(1) at a game's end
    },
    "src/plugins/dfsound/cube.c": {
        "cube_callback",         # the AESND DMA callback: the same, hardware side of the stream
        "cube_init", "cube_finish",       # AESND voice allocation, format, frequency, volume, start and stop
        "pauseAudio", "resumeAudio",      # AESND_SetVoiceStop from the menu and the HOME overlay
    },
    "src/ui/menu/": None,                  # the menu: runs before and after a game, no vblank record
    "src/ui/libgui/Gui.cpp": None,         # the menu's frame loop and fade (VIDEO_SetBlack, VIDEO_WaitVSync)
    "src/ui/libgui/GraphicsGX.cpp": {
        "swapBuffers",           # the menu's present (GX_CopyDisp + VIDEO_SetNextFramebuffer + VIDEO_WaitVSync)
        "switchToTVMode",        # the game's TV mode switch: VIDEO_Configure, VIDEO_Flush, the waits (cfg hashes the mode objects, not what the VI ends up doing)
        "?",                     # menu::Graphics::Graphics (func_ranges cannot name a constructor with an initializer list: it is "?"): VIDEO_Init,
                                 # VIDEO_Configure(vmode), the first framebuffer. Over-conservative for file-scope lines of this file, on purpose
    },
}

# CODE THAT DEPENDS ON A PRESENT IN FLIGHT (audit 8, B2). Gate and cov builds present synchronously (the copy has landed before the
# next line runs), so a branch that tests "is a present still on its way" never runs the in-flight side there, and an identical A/B
# record says nothing about it: a cov run of it shows the branch as exercised. Audit 9: the rule is per FUNCTION: a changed line (either
# side) of a function whose body, at BASE or at NEW, has such a line is NOT PROVEN, whatever the changed line says (in_flight_fn); file
# scope keeps the per-line rule. A call line that looks bare but continues `int r =` is a use of the value (split_use). A changed line (either side) whose code mentions one
# of these names, or uses the value returned by gx_vout_render (0 = skipped), is NOT PROVEN. Matched on the code text of the line (comments
# removed). The names are the async present state of src/plugins/gpu/soft/drawGX.c and what flipEGL (src/plugins/gpu/gles/gpuPlugin.c) derives from it.
INFLIGHT_RE = re.compile(r"\b(gx_vout_busy|gx_vout_wait_idle|gx_present_inflight|gc_present_pending|new_frame|presentSubmitted|"
                         r"needFlipEGL|lastPresentVbl|pres_skipped)\b")
RENDER_CALL_RE = re.compile(r"\bgx_vout_render(_t)?\b")
RENDER_BARE_RE = re.compile(r"^(?:[{}] )*gx_vout_render(_t)?\s*\([^;]*\);(?: [{}])*$")   # a statement that drops the value


def in_flight(code):
    """True when the code text of a changed line depends on a present in flight (see INFLIGHT_RE)"""
    if not code:
        return False
    if INFLIGHT_RE.search(code):
        return True
    return bool(RENDER_CALL_RE.search(code)) and not RENDER_BARE_RE.match(code)


def after_record(path, fn):
    """True when a changed line of function fn in file path runs after the record (AFTER_RECORD above)"""
    return _listed(AFTER_RECORD, path, fn)


# CODE THAT GATE BUILDS BYPASS (audit 10, tightened by audit 10's own audit). Gate and cov builds (PERF_PROF_GATE) feed the audio ring losslessly (a
# full ring makes the feeding thread wait for the consumer, perf_feed_stall: a drop would depend on host speed) and keep the output converter at its
# nominal ratio. The rate path is host-speed dependent (its only input is the ring's occupancy), so in those builds it does NOT RUN: sdl.c and cube.c
# compile out the calls to ratectl_update / resample_set_ppm / the voice-frequency write, ratectl_update is not built, and the SoundTempo pull-back is
# compiled out. Coverage then tells the truth (a changed line there carries no instructions, or sits in a function that never ran: NOT PROVEN / NOT
# EXERCISED) instead of "ran, with a neutral input" (the auditor's probe: ppm doubled in resample_set_ppm, which ran with ppm 0 on every feed, was
# EXERCISED and PROVEN). This list is the backstop for what coverage cannot see: a base built before that change (its cov store still has those lines
# as run code), and the ring-full test (it runs on every frame; a slow cov run never finds the ring full, a fast one does). A changed line there is
# NOT PROVEN, "bypassed in gate builds: the feed is lossless and the ratio pinned". Two parts: BYPASSED (path -> None for the whole file or the
# function names, the format of HOST_SIDE) for code that only acts on the ring's fullness, the queue depth or the ratio, and BYPASS_RE for single
# lines inside functions that also do recorded work (sdl_feed, cube_feed, DF_SPUasync: the per-LINE rule, since the store and its hash in the same
# function ARE in the record). `tempo_pull` is the name of a local variable that bases from ed5a9831 to 711588dc have (the pull-back test).
# Known noise (a false NOT PROVEN, never a false PROVEN): CUBE_BUFFERS also names the recorded ring index (`ring[filled % CUBE_BUFFERS]`, cube.c
# cube_feed). Taking it out of the list would let a rewritten ring-full test that has no `cube_queued` call through, and the list cannot tell the two
# uses apart without parsing, so a behavior-preserving edit of those two lines is reported NOT PROVEN; a behavior-changing one shows as DIFFER.
BYPASSED = {
    "src/plugins/dfsound/ratectl.c": None,                 # the whole controller: it does not run (not built) in gate builds
    "src/plugins/dfsound/resample.c": None,                # the whole file (audit 12): gate builds run the converter at the nominal ratio only, see BYPASS_NOTE
    "src/plugins/dfsound/sdl.c": {"sdl_busy"},             # reads the queue depth: its only readers are the perf timeline and the SoundTempo pull-back (compiled out)
    "src/plugins/dfsound/cube.c": {"cube_busy"},           # the same for the AESND ring
}
BYPASS_RE = re.compile(r"\b(out_drop|perf_drop_note|perf_feed_stall|iReadPos|cube_queued|CUBE_BUFFERS|ratectl_update|tempo_pull|spu_pulls|"
                       r"ppm|resample_set_ppm|voice_rate|AESND_SetVoiceFrequency)\b|->busy\s*\(")
# Why resample.c is bypassed as a whole file (audits 10, 11 and 12 each found one more of its lines that consumes the pinned ratio: the ppm math,
# `step` and `st`, then the output bound `n < max_out` and the chunk size; a per-line list was whack-a-mole). A gate build always runs the resampler at
# the nominal ratio, so no line of it can show rate-dependent behavior in the A/B record, whatever it does at another ratio. A change there can still be
# DIFFER (the bypass only stops PROVEN). Its real check is tests/resample_test.c, which drives the real file at ppm that are not 0 (and, run by
# tests/menu_engine/run.sh, must fail on mutants of the lines above). The text goes into the status of a function of such a file.
BYPASS_NOTE = {
    "src/plugins/dfsound/resample.c": "rate-dependent code: an identical A/B cannot prove it, its check is tests/resample_test.c",
}


def bypassed(path, fn, code):
    """True when a changed line (code text `code`, function fn of file path) acts only where gate builds differ from real ones: BYPASSED or BYPASS_RE"""
    return _listed(BYPASSED, path, fn) or bool(code and BYPASS_RE.search(code))


def set_deps(*covfiles):
    """load cov.json "build_deps" of the given references (union); a reference without one adds nothing"""
    DEP.clear()
    for f in covfiles:
        if not f:
            continue
        try:
            bd = json.load(open(f)).get("build_deps") or {}
        except (OSError, ValueError):
            continue
        for k in ("all", "inc_src", "uninst"):
            DEP.setdefault(k, set()).update(bd.get(k, []))


CTX = {"repo": None, "revs": (), "memo": {}}   # where referenced() looks (set_context): the repository and the revisions that are compared
MAKEFILE_GLOBS = ("**/Makefile*", "**/makefile*", "**/GNUmakefile*", "**/*.mk")
C_EXT = (".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".inc", ".inl")
BUILD_INPUTS = ([":(glob)" + g for g in MAKEFILE_GLOBS] + sorted(BUILD_SCRIPTS) +
                [":(glob)**/*" + e for e in C_EXT + (".s", ".S", ".asm", ".ld", ".specs")])


def set_context(repo, *revs):
    """name the repository and the revisions (BASE, NEW; "WORKTREE" = the checked-out tree) that referenced() searches"""
    CTX.update(repo=repo, revs=tuple(revs), memo={})


def _build_input(p):
    """a file that builds the DOL: not under a host folder (release/ is searched: the Makefile reads the card's lang/ and fonts/ from it), unless a build script"""
    return p in BUILD_SCRIPTS or not p.startswith(tuple(f for f in HOST_FOLDERS if f != "release/"))


def _mentions(rev, tokens, code_only):
    """True when a build input at rev (WORKTREE: the checked-out tree) holds one of tokens, or the search failed. code_only: only the
    part of a Makefile or build-script line before a `#`, and only Makefiles and build scripts, are looked at."""
    args = ["git", "-C", CTX["repo"], "grep", "-I", "-F", "-n"] + sum((["-e", t] for t in tokens), []) + ([] if rev == "WORKTREE" else [rev])
    spec = BUILD_INPUTS[:len(MAKEFILE_GLOBS) + len(BUILD_SCRIPTS)] if code_only else BUILD_INPUTS
    r = subprocess.run(args + ["--"] + spec, capture_output=True, text=True, errors="replace")
    if r.returncode > 1:
        return True
    for ln in r.stdout.splitlines():
        if rev != "WORKTREE":
            ln = ln[len(rev) + 1:]
        f, _n, text = ln.split(":", 2)
        if _build_input(f) and (not code_only or any(t in text.split("#", 1)[0] for t in tokens)):
            return True
    return False


def referenced(path):
    """True unless it is shown that nothing which builds the DOL mentions the file (host-only, see the rules above). Searched, at every
    revision compared, in the build inputs outside the host folders (Makefiles, .mk, assembly, linker scripts, C/C++ sources and headers
    anywhere including deps/, and the build scripts) for
      - the file's name (a relative path such as ../tests/x.bin and a bare `.incbin "x.bin"` both contain it); comments count, a false
        mention only makes the file DOL-affecting;
      - in the Makefiles and build scripts, before any `#`, the name of each folder above the file followed by `/` (a wildcard over
        a folder, `$(wildcard ../tests/*.bin)`, names no file).
    No repository set, or a failed search: referenced."""
    if CTX["repo"] is None:
        return True
    if path not in CTX["memo"]:
        parts = path.split("/")
        folders = [d + "/" for d in parts[:-1]]
        CTX["memo"][path] = any(_mentions(rev, [parts[-1]], False) or (folders and _mentions(rev, folders, True)) for rev in CTX["revs"])
    return CTX["memo"][path]


def _mentioned_tokens(rev, tokens, code_only):
    """the subset of tokens that _mentions() would find at rev, from one `git grep` for all of them (None: the search failed)"""
    import tempfile
    fd, pat = tempfile.mkstemp(prefix="cov_gate_pat_")
    try:
        with os.fdopen(fd, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(sorted(tokens)) + "\n")
        args = ["git", "-C", CTX["repo"], "grep", "-I", "-F", "-n", "-f", pat] + ([] if rev == "WORKTREE" else [rev])
        spec = BUILD_INPUTS[:len(MAKEFILE_GLOBS) + len(BUILD_SCRIPTS)] if code_only else BUILD_INPUTS
        r = subprocess.run(args + ["--"] + spec, capture_output=True, text=True, errors="replace")
    finally:
        os.remove(pat)
    if r.returncode > 1:
        return None
    found = set()
    for ln in r.stdout.splitlines():
        if rev != "WORKTREE":
            ln = ln[len(rev) + 1:]
        f, _n, text = ln.split(":", 2)
        if _build_input(f):
            text = text.split("#", 1)[0] if code_only else text
            found.update(t for t in tokens if t in text)
    return found


def referenced_many(paths):
    """fill the memo of referenced() for many paths with two searches per revision instead of two per path (a source tree id looks at
    every host file); the answers are the ones referenced() gives one by one"""
    if CTX["repo"] is None:
        return
    todo = sorted(p for p in paths if p not in CTX["memo"])
    if not todo:
        return
    names = {p.split("/")[-1] for p in todo}
    folders = {d + "/" for p in todo for d in p.split("/")[:-1]}
    hit = {p: False for p in todo}
    for rev in CTX["revs"]:
        n = _mentioned_tokens(rev, names, False)
        f = _mentioned_tokens(rev, folders, True) if folders else set()
        for p in todo:
            parts = p.split("/")
            if n is None or f is None or parts[-1] in n or any(d + "/" in f for d in parts[:-1]):
                hit[p] = True
    CTX["memo"].update(hit)


# HOST TESTS (GitHub issue #8). tests/menu_engine/run.sh compiles host tests (tests/seats_test.c, tests/resample_test.c ...) with the
# host compiler and reads their golden files; none of them is in the DOL. affects_dol() counts them (a .c file always counts, and a
# tests/ file whose folder name some Makefile mentions counts too), so a change that adds a host test could never be PROVEN. host_test()
# takes them out of the judgment, on its own stricter evidence, and affects_dol() (which source tree ids depend on) stays as it is.
HOST_TEST_RUNNER = "tests/menu_engine/run.sh"
_PATH_WORD = re.compile(r"[^\s\"'=,;<>|&]+")


def _build_lines(rev, tokens, code_only):
    """[(file, line text)] of the build inputs at rev that hold one of tokens (the search of _mentions()); None: the search failed"""
    args = ["git", "-C", CTX["repo"], "grep", "-I", "-F", "-n"] + sum((["-e", t] for t in tokens), []) + ([] if rev == "WORKTREE" else [rev])
    spec = BUILD_INPUTS[:len(MAKEFILE_GLOBS) + len(BUILD_SCRIPTS)] if code_only else BUILD_INPUTS
    r = subprocess.run(args + ["--"] + spec, capture_output=True, text=True, errors="replace")
    if r.returncode > 1:
        return None
    out = []
    for ln in r.stdout.splitlines():
        if rev != "WORKTREE":
            ln = ln[len(rev) + 1:]
        f, _n, text = ln.split(":", 2)
        if _build_input(f):
            out.append((f, text))
    return out


def _named_in_code(rev, name):
    """True when a build input at rev names `name` outside a comment: in a C/C++ source or header its code_view() text (strings and
    #include lines stay), in a Makefile or build script the part of a line before `#`, in any other build input (assembly, linker
    script) anywhere. A failed search: True."""
    hits = _build_lines(rev, [name], False)
    if hits is None:
        return True
    for f in sorted({f for f, _t in hits}):
        lines = [t for g, t in hits if g == f]
        if f.endswith(C_EXT):
            text = file_text(CTX["repo"], rev, f)
            if text is None or any(name in s for s in code_view(text)):
                return True
        elif f in BUILD_SCRIPTS or f.rsplit("/", 1)[-1].startswith(("Makefile", "makefile", "GNUmakefile")) or f.endswith(".mk"):
            if any(name in t.split("#", 1)[0] for t in lines):
                return True
        else:
            return True
    return False


def _folder_named(rev, path):
    """True when a Makefile or build script at rev names a folder above path (a wildcard over it) before any `#`. The path word around each
    mention is resolved against the Makefile's own folder (deps/.../zstd/Makefile's `-C tests/regression` is its own tests/, not the
    repository's); a word with a variable or a command in it, or a mention in a build script, counts whatever it says. A failed search: True."""
    comps = path.split("/")[:-1]
    tokens = [c + "/" for c in comps]
    hits = _build_lines(rev, tokens, True)
    if hits is None:
        return True
    for f, text in hits:
        for w in _PATH_WORD.findall(text.split("#", 1)[0]):
            if not any(t in w for t in tokens):
                continue
            if f in BUILD_SCRIPTS or "$" in w or "`" in w:
                return True
            w = re.sub(r"^-[A-Za-z]", "", w)   # -I../tests/x, -L...
            r = posixpath.normpath(posixpath.join(posixpath.dirname(f), w))
            r = re.split(r"[*?\[]", r, maxsplit=1)[0].rstrip("/")   # a wildcard: the folder before it
            if not r or r == "." or path == r or path.startswith(r + "/"):
                return True
    return False


def _runner_names(rev, path):
    """True when the host-test runner at rev (tests/menu_engine/run.sh) names path (as `tests/x`, `$root/tests/x` ...)"""
    text = file_text(CTX["repo"], rev, HOST_TEST_RUNNER)
    return bool(text) and re.search(r"(?:(?<![\w./-])|(?<=root/))" + re.escape(path) + r"(?![\w.-])", text) is not None


def host_test(path):
    """True for a host test: a file under tests/ that only the host-test runner uses. All of: under tests/menu_engine/ or named by
    tests/menu_engine/run.sh at one of the compared revisions; not in a reference's dependency set; at every compared revision no build
    input names its file name outside a comment (`#include "../../tests/achievement_seed.c"` in ra_transport.c keeps that file in the
    judgment), and no Makefile or build script names a folder above it. No repository set: False."""
    p = path.replace("\\", "/")
    if CTX["repo"] is None or not p.startswith("tests/") or p in DEP.get("all", ()):
        return False
    key = ("host_test", p)
    if key not in CTX["memo"]:
        revs = CTX["revs"]
        CTX["memo"][key] = ((p.startswith("tests/menu_engine/") or any(_runner_names(r, p) for r in revs)) and
                            not any(_named_in_code(r, p.rsplit("/", 1)[-1]) or _folder_named(r, p) for r in revs))
    return CTX["memo"][key]


def affects_dol(path):
    """False only for a file that cannot change the DOL (see the rules above)."""
    p = path.replace("\\", "/")
    if p in DEP.get("all", ()):
        return True
    base = p.rsplit("/", 1)[-1]
    if p.endswith(SRC_EXT) or base.startswith(("Makefile", "makefile", "GNUmakefile")) or p in BUILD_SCRIPTS or p in BUILD_FILES:
        return True
    if p.lower().endswith(".md") or p.startswith("Docs/") or p in NO_EFFECT_FILES:
        return False
    if p.startswith(HOST_FOLDERS):
        return referenced(p)
    return True


def code_view(text):
    """One string per source line (index = line number - 1, one more than the newlines): the line's code with every comment
    replaced by a space and every run of white space outside a string or character literal collapsed to one space, no leading or
    trailing space. "" = blank or comment-only. Strings, character literals and preprocessor lines stay as written, a backslash
    continuation ends the line (a `//` comment goes on after it). C, C++."""
    out, cur = [], []

    def sp():
        if cur and cur[-1] != " ":
            cur.append(" ")

    def nl():
        if cur and cur[-1] == " ":
            cur.pop()
        out.append("".join(cur))
        del cur[:]
    i, n, in_block = 0, len(text), False
    while i < n:
        c = text[i]
        if c == "\n":
            nl(); i += 1
        elif in_block:
            if text.startswith("*/", i):
                in_block = False; sp(); i += 2
            else:
                i += 1
        elif c in " \t\r\f\v":
            sp(); i += 1
        elif text.startswith("//", i):
            sp()
            while i < n and text[i] != "\n":   # a backslash before the newline continues the comment
                if text[i] == "\\" and (text.startswith("\n", i + 1) or text.startswith("\r\n", i + 1)):
                    i += 1 + (2 if text[i + 1] == "\r" else 1); nl()
                else:
                    i += 1
        elif text.startswith("/*", i):
            sp(); in_block = True; i += 2
        elif c in "\"'":
            cur.append(c)
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                if text[j] == "\\" and j + 1 < n:
                    cur.append("\\"); j += 1
                    if text[j] == "\n":   # the literal goes on in the next line
                        nl(); j += 1
                        continue
                cur.append(text[j]); j += 1
            if j < n and text[j] == c:
                cur.append(c); j += 1
            i = j
        else:
            cur.append(c); i += 1
    nl()
    return out


def code_lines(text):
    """Set of the 1-based line numbers that hold anything but whitespace and comments (code_view() lines that are not empty). A
    preprocessor line counts as code (it can change code elsewhere)."""
    return {i + 1 for i, s in enumerate(code_view(text)) if s}


def view_hunks(a, b):
    """The changed line ranges between two code_view() lists, ([(first line, count)] of a, the same of b), 1-based like `git diff -U0`.
    A line counts as changed when its code differs: a comment moved, added or edited, or a change of white space between runs, is not a
    change, but a line that a moved comment delimiter turns into code, or code into comment, is (it differs on both sides)."""
    lo = 0
    while lo < len(a) and lo < len(b) and a[lo] == b[lo]:
        lo += 1
    ha, hb = len(a), len(b)
    while ha > lo and hb > lo and a[ha - 1] == b[hb - 1]:
        ha -= 1; hb -= 1
    old, new = [], []
    for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, a[lo:ha], b[lo:hb], autojunk=False).get_opcodes():
        if tag != "equal":
            old.append((lo + i1 + 1, i2 - i1)); new.append((lo + j1 + 1, j2 - j1))
    return old, new


_NOT_FUNC = {"if", "for", "while", "switch", "catch", "sizeof", "return", "else", "do", "defined", "__attribute__", "__asm__", "asm"}


def blank_text(text):
    """text with comments, string and character literal bodies and preprocessor lines (continuations included) replaced by
    spaces; every newline and every other character position is kept"""
    out = list(text)
    i, n, in_block, bol = 0, len(text), False, True
    while i < n:
        c = text[i]
        if c == "\n":
            bol = True; i += 1
        elif in_block:
            if text.startswith("*/", i):
                out[i] = out[i + 1] = " "; in_block = False; i += 2
            else:
                out[i] = " "; i += 1
        elif c in " \t\r\f\v":
            i += 1
        elif text.startswith("//", i):
            while i < n and text[i] != "\n":
                out[i] = " "; i += 1
        elif text.startswith("/*", i):
            out[i] = out[i + 1] = " "; in_block = True; i += 2
        elif c == "#" and bol:   # a preprocessor line, with its backslash continuations
            while i < n:
                if text[i] == "\n":
                    k = i - 1 - (1 if i > 0 and text[i - 1] == "\r" else 0)
                    if k >= 0 and text[k] == "\\":
                        i += 1; continue
                    break
                out[i] = " "; i += 1
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                if text[j] == "\\" and j + 1 < n:
                    out[j] = " "; j += 1
                if text[j] != "\n":
                    out[j] = " "
                j += 1
            i = j + 1 if j < n and text[j] == c else j
            bol = False
        else:
            bol = False; i += 1
    return "".join(out)


_QUAL = re.compile(r"\b(const|noexcept|override|final|volatile)\s*$")
_GROUP_AFTER_PARAMS = ("noexcept", "throw", "__attribute__", "__asm__", "asm", "__declspec", "alignas")
_ACCESS = re.compile(r"\b(public|private|protected)\s*:")
_LONE_COLON = re.compile(r"(?<!:):(?!:)")
_KR = re.compile(r"\)\s*[A-Za-z_][^;(){}]*;")   # `f(a, b) int a;`: the header's `)` followed by a declaration
_OPERATOR = re.compile(r"\boperator\s*(\(\s*\)|[^\w\s()]+|[\w:]+(?:\s*[*&]+)?)\s*$")


def _match_open(t, k):
    """index of the `(` that matches the `)` at t[k], or -1"""
    depth = 0
    while k >= 0:
        if t[k] == ")":
            depth += 1
        elif t[k] == "(":
            depth -= 1
            if depth == 0:
                return k
        k -= 1
    return -1


def _skip_ws(t, k):
    while k >= 0 and t[k] in " \t\r\n":
        k -= 1
    return k


def _word_before(t, p):
    """(the identifier that ends before index p, white space skipped, "" when none; the index of its first character)"""
    e = _skip_ws(t, p - 1)
    q = e
    while q >= 0 and (t[q].isalnum() or t[q] in "_~"):
        q -= 1
    return t[q + 1:e + 1], q + 1


def _blank_groups(s, words):
    """s with each of the words and the parenthesized group after it (balanced) replaced by spaces"""
    out = list(s)
    for m in re.finditer(r"\b(%s)\s*\(" % "|".join(words), s):
        depth, j = 1, m.end()
        while j < len(s) and depth:
            depth += (s[j] == "(") - (s[j] == ")")
            j += 1
        for k in range(m.start(), j):
            out[k] = " "
    return "".join(out)


def _depth0(s):
    """s with everything inside parentheses and brackets replaced by spaces"""
    out, d = [], 0
    for c in s:
        if c in ")]":
            d = max(0, d - 1)
        out.append(c if d == 0 else " ")
        if c in "([":
            d += 1
    return "".join(out)


def _function_name(t, i):
    """Outside any function, a `{` at t[i]: the name of the function it opens, "?" when the header looks like a function definition
    that the scanner cannot read (a trailing return type, a macro after the parameters, a try block, a constructor's initializer
    list, K&R parameter declarations), None when the brace opens something else (a struct, enum, namespace, initializer ...)."""
    s = i - 1
    while s >= 0 and t[s] not in ";{}":
        s -= 1
    head = t[s + 1:i]
    k = _skip_ws(t, i - 1)
    while k >= 0:   # what may follow the parameter list: qualifiers, noexcept(..), throw(..), __attribute__((..)), a reference qualifier
        m = _QUAL.search(t[max(0, k - 16):k + 1])
        if m:
            k = _skip_ws(t, k - len(m.group(0)))
        elif t[k] == "&":
            k = _skip_ws(t, k - 1)
        elif t[k] == ")":
            p = _match_open(t, k)
            w, ws = _word_before(t, p)
            if p < 0 or w not in _GROUP_AFTER_PARAMS:
                break
            k = _skip_ws(t, ws - 1)
        else:
            break
    flat = _depth0(_blank_groups(head, _GROUP_AFTER_PARAMS))
    if k >= 0 and t[k] == ")" and not _LONE_COLON.search(_ACCESS.sub(" ", flat)):   # a lone `:` is a constructor's initializer list
        p = _match_open(t, k)
        w, _ws = _word_before(t, p)
        q = _skip_ws(t, p - 1)
        m = _OPERATOR.search(t[max(0, p - 40):p])
        if m:
            return "operator" + re.sub(r"\s+", "", m.group(1))
        if q >= 0 and t[q] == ")":   # a function returning a function pointer: type (*name(params))(args)
            o = _match_open(t, q)
            inner = t[o + 1:q] if o >= 0 else ""
            m = re.search(r"([A-Za-z_]\w*)\s*\(", inner) if inner.lstrip().startswith("*") else None
            if m:
                return m.group(1)
        elif w and not w[0].isdigit() and w not in _NOT_FUNC:
            return w
    if not flat.strip():
        if k < 0 or t[k] != ";":
            return None
        e = i - 1   # K&R: a `)`-ending header, then the parameter declarations that end in `;` right before the brace
        while e >= 0 and t[e] not in "{}":
            e -= 1
        return "?" if _KR.search(t[e + 1:i]) else None
    return "?" if "(" in flat and "=" not in flat else None


def func_ranges(text):
    """[(name, first line of the header, last line, line of the opening brace)] of the function definitions of a C/C++ text. A
    definition is a `{` outside any other function body that follows `)` (or `)` plus const/noexcept(..)/throw(..)/override/an
    attribute); the name is the identifier before the parameter list (`operator()` and the like, and a function that returns a
    function pointer, included); the header starts after the previous `;`, `{` or `}`. Used to NAME the function of a changed line and
    to find lines in a function HEADER. A header that looks like a definition but that the scanner cannot read (a trailing return
    type, a macro after the parameters, a try block, a constructor's initializer list, K&R parameter declarations) is returned under
    the name "?": its header lines are NOT PROVEN whenever they change. Not recognized: a definition with no parameter list (a macro
    that expands to one, `DEFINE_OP(add)` is read as a function named DEFINE_OP), a lambda."""
    t = blank_text(text)
    res, stack, line, i, n, paren = [], [], 1, 0, len(t), 0
    while i < n:
        c = t[i]
        if c == "\n":
            line += 1
        elif c == "(":
            paren += 1
        elif c == ")":
            paren = max(0, paren - 1)
        elif c == "{":
            fn = None
            # not a function: a `{` inside an initializer (`= { ..., (a) / 2, { ...`, whose commas and calls look like a constructor's
            # initializer list), or one that sits inside an unbalanced `(` and has an unreadable header (a macro call with braces in
            # its arguments)
            init = (i > 0 and t[_skip_ws(t, i - 1)] == "=") or (bool(stack) and stack[-1][0] == "O" and stack[-1][1])
            if not any(k[0] == "F" for k in stack) and not (stack and stack[-1][0] == "O" and stack[-1][1]):
                name = _function_name(t, i)
                if paren and name == "?":   # inside an unbalanced `(`: only a header that reads cleanly (a split `#if` in a parameter list) is a function
                    name = None
                if name:
                    # the header starts after the previous `;`, `{` or `}` (return type, storage class and attributes may sit on lines
                    # above the name) and ends at this `{`; K&R (`;` right before the brace): after the previous `{` or `}`
                    stops = "{}" if t[_skip_ws(t, i - 1)] == ";" else ";{}"
                    s = i - 1
                    while s >= 0 and t[s] not in stops:
                        s -= 1
                    s += 1
                    while s < i and t[s] in " \t\r\n":
                        s += 1
                    fn = (name, t.count("\n", 0, s) + 1, line)
            stack.append(("F", fn[0], fn[1], fn[2]) if fn else ("O", init))
        elif c == "}":
            if stack:
                k = stack.pop()
                if not stack:
                    paren = 0   # an `#if`/`#else` pair may leave a `(` unbalanced: do not let it hide the rest of the file
                if k[0] == "F":
                    res.append((k[1], k[2], line, k[3]))
        i += 1
    return res


def func_name(ranges, line):
    """the innermost function whose range holds line, or "?" (file scope)"""
    best = None
    for name, lo, hi, _brace in ranges or ():
        if lo <= line <= hi and (best is None or hi - lo < best[1]):
            best = (name, hi - lo)
    return best[0] if best else "?"


def in_signature(ranges, line):
    """True when line lies in the signature of a function definition: from the first line of its header (return type, storage
    class, attributes) to the line of the opening brace. Changing such a line changes the code at the call sites nobody edited."""
    return any(lo <= line <= brace for _name, lo, _hi, brace in ranges or ())


def git_run(repo, *args):
    r = subprocess.run(["git", "-C", repo] + list(args), capture_output=True, errors="replace", text=True)
    return r


def file_text(repo, rev, path):
    """text of path at rev (WORKTREE: the file on disk), or None"""
    if rev == "WORKTREE":
        try:
            return open(os.path.join(repo, path), "rb").read().decode("latin-1")
        except OSError:
            return None
    r = subprocess.run(["git", "-C", repo, "show", "%s:%s" % (rev, path)], capture_output=True)
    return r.stdout.decode("latin-1") if r.returncode == 0 else None


class Texts:
    """the code of a file at BASE ("old") or NEW ("new"): its lines with code, its functions, their headers; None / [] when the file is
    not there (then every line counts as code)"""

    def __init__(self, repo, base, new):
        self.repo, self.rev, self.cache = repo, {"old": base, "new": new}, {}

    def text(self, which, path):
        k = ("t", which, path)
        if k not in self.cache:
            self.cache[k] = file_text(self.repo, self.rev[which], path)
        return self.cache[k]

    def view(self, which, path):
        """code_view() of the file, None when it is not there"""
        k = ("v", which, path)
        if k not in self.cache:
            t = self.text(which, path)
            self.cache[k] = None if t is None else code_view(t)
        return self.cache[k]

    def code(self, which, path):
        v = self.view(which, path)
        return None if v is None else {i + 1 for i, s in enumerate(v) if s}

    def ranges(self, which, path):
        k = ("f", which, path)
        if k not in self.cache:
            t = self.text(which, path)
            self.cache[k] = func_ranges(t) if t is not None else []
        return self.cache[k]

    def func(self, which, path, line):
        """name of the function that holds line of the file at BASE ("old") or NEW ("new"), "?" at file scope"""
        return func_name(self.ranges(which, path), line)

    def header(self, which, path, lo, brace):
        """the comment-free, white-space-normalized text of lines lo to brace"""
        return " ".join(s for s in (self.view(which, path) or [])[lo - 1:brace] if s)

    def headers(self, which, path):
        """{function name: set of its headers} of the file"""
        k = ("h", which, path)
        if k not in self.cache:
            h = {}
            for name, lo, _hi, brace in self.ranges(which, path):
                h.setdefault(name, set()).add(self.header(which, path, lo, brace))
            self.cache[k] = h
        return self.cache[k]

    def sig(self, which, path, line):
        """True when line of the file at BASE ("old") or NEW ("new") lies in the header of a function whose header changed: the function
        exists on both sides under the same name and no definition of that name on the other side has this header. Also any header
        line of a definition the scanner could not name (func_ranges: "?"). A function that exists on one side only (added, removed:
        its callers are changed lines too) and a header that did not change (the function only moved) are plain lines."""
        for name, lo, _hi, brace in self.ranges(which, path):
            if lo <= line <= brace:
                if name == "?":
                    return True
                other = self.headers("new" if which == "old" else "old", path).get(name)
                return other is not None and self.header(which, path, lo, brace) not in other
        return False


def untracked_files(repo):
    """untracked, non-ignored files (the build copies and compiles them)"""
    r = git_run(repo, "ls-files", "--others", "--exclude-standard", "-z")
    return [p for p in r.stdout.split("\0") if p] if r.returncode == 0 else []


def diff_hunks(repo, base, new, texts=None):
    """{path: {"old": [(first line, count)], "new": [...], "nohunks": bool, ...}} of every changed path. The hunks of a C/C++/assembly
    source come from a diff of the two code_view() texts (comments stripped, white space normalized, strings kept), not from git's
    diff of the raw text: a moved comment delimiter turns unchanged lines into code (or code into comment) outside any raw hunk (fifth
    audit, finding 1). Every line whose code differs is in a hunk on its side, the line numbers are real. texts: the Texts to read from
    (None: only git's hunks, for the callers that need the names)."""
    tail = [] if new == "WORKTREE" else [new]
    cmd = ["git", "-C", repo, "-c", "core.quotepath=off", "diff", "-U0", "--no-color", "--no-renames", base] + tail
    r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    if r.returncode:
        print("COVERAGE: git diff %s %s failed (%s); check ABC_BASE_REV/ABC_NEW_REV" % (base, new, r.stderr.strip()[:200]))
        sys.exit(4)
    out = r.stdout
    files = {}
    cur = None
    for line in out.splitlines():
        if line.startswith("+++ "):   # also the only header line of an added file ("--- /dev/null")
            if line.startswith("+++ b/"):   # a deleted file ("+++ /dev/null") keeps its "--- a/" name
                cur = line[6:].rstrip("\t")
                files.setdefault(cur, {"old": [], "new": [], "path": cur})
        elif line.startswith("--- a/"):
            old = line[6:].rstrip("\t")
            files.setdefault(old, {"old": [], "new": [], "path": old})
            cur = old
        elif line.startswith("@@") and cur:
            m = re.match(r"@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@", line)
            os_, oc, ns, nc = int(m.group(1)), int(m.group(2) or 1), int(m.group(3)), int(m.group(4) or 1)
            files[cur]["old"].append((os_, oc))
            files[cur]["new"].append((ns, nc))
    # every changed path, also the ones with no line hunks (binary files, mode changes, odd names): git diff prints no
    # ---/+++ lines for them, and a file that is not listed is a file nobody judged
    r = subprocess.run(["git", "-C", repo, "diff", "--name-only", "-z", "--no-renames", base] + tail, capture_output=True, text=True, errors="replace")
    if r.returncode == 0:
        for p in r.stdout.split("\0"):
            if p:
                files.setdefault(p, {"old": [], "new": [], "path": p})
    for p, d in files.items():
        d["nohunks"] = not d["old"]
        if texts and not d["nohunks"] and p.endswith(CODE):
            a, b = texts.view("old", p) or [], texts.view("new", p) or []
            d["old"], d["new"] = view_hunks(a, b)
    if new == "WORKTREE":   # the Makefile wildcards compile untracked files: they are ADDED files
        for p in untracked_files(repo):
            try:
                data = open(os.path.join(repo, p), "rb").read()
                n = data.count(b"\n") + (1 if data and not data.endswith(b"\n") else 0)   # a last line without a newline is a line
            except OSError:
                n = 0
            files[p] = {"old": [(0, 0)], "new": [(1, n)], "path": p, "untracked": True, "nohunks": False}
    return files


def load_index(idx):
    j = json.load(open(idx))
    return j


def build_tables(idx):
    """(by_line, None): by_line[(file, line)] = [site address of every block that carries the line]"""
    j = load_index(idx)
    sites = j["sites"]
    lmap = j.get("lines")
    if lmap is None:
        raise LookupError("the index %s has no line map (made before the line-to-blocks index)" % idx)
    by_line = {}
    for f, d in lmap.items():
        for ln, blocks in d.items():
            by_line[(f, int(ln))] = [sites[b][0] for b in blocks]
    return by_line, None


def git_out(repo, *args):
    r = subprocess.run(["git", "-C", repo] + list(args), capture_output=True, text=True, errors="replace")
    return (r.returncode, r.stdout.strip())


def resolve(repo, rev):
    """full commit sha of rev, or None"""
    rc, out = git_out(repo, "rev-parse", "--verify", "--quiet", rev + "^{commit}")
    return out if rc == 0 and out else None


NOT_WINDOWED = "the reference is not windowed (made before audit 9): remake with covbase"


def windowed(cj):
    """a reference counts only the coverage window (go()'s Execute loop): cov.json version >= 3 and window "go" """
    return isinstance(cj, dict) and (cj.get("version") or 0) >= 3 and cj.get("window") == "go"


def bind(covfile, rev, repo, what="BASE"):
    """Exact binding (fifth audit). The coverage file was measured on a cov build of one git revision (its "rev"); its line numbers
    and its "this block ran" answers are only valid for exactly that source. Returns (ok, why): ok only when the file's revision
    resolves to the same commit as `rev` (what = "BASE" or "NEW", for the message). No "nearby revision" rule: a reference that
    was measured on another revision is not judged, whatever differs between them. WORKTREE is refused (it is no commit)."""
    cj = json.load(open(covfile))
    crev = cj.get("rev")
    if not windowed(cj):
        return False, NOT_WINDOWED
    if rev == "WORKTREE":
        return False, "a reference cannot be bound to the uncommitted worktree (it needs a commit)"
    rfull = resolve(repo, rev)
    if not rfull:
        return False, "%s revision %s not found" % (what, rev)
    if not crev:
        return False, "%s records no git revision (a file from before source binding): rebuild it with `wsx.sh covbase`" % covfile
    cfull = resolve(repo, crev)
    if not cfull:
        return False, "the reference was measured on revision %s, which is not in this repository" % crev[:12]
    if cfull != rfull:
        return False, ("the reference was measured on revision %s, %s is %s: a reference must be measured on exactly the revision it "
                       "stands for%s" % (cfull[:12], what, rfull[:12], "; run `wsx.sh covbase` at BASE (or ABC_BASE_COV=1)" if what == "BASE" else ""))
    return True, "reference measured on the %s revision %s" % (what, rfull[:12])


def find_cov(key, rev, repo, dirs, skipped=None):
    """--find KEY REV: the reference store for chain key KEY (<chain>_<hash>) measured on exactly REV: the store
    <dir>/*_KEY/cov.json whose cov.json "rev" resolves to the same commit as REV, else None. A store of another revision, with
    no revision, or with one that does not resolve here is never used (its reason is appended to the list `skipped`)."""
    import glob
    rfull = resolve(repo, rev)
    if not rfull:
        if skipped is not None:
            skipped.append("revision %s does not resolve in this repository" % rev)
        return None
    hits = []
    for d in dirs:
        for c in sorted(glob.glob(os.path.join(d, "*_%s" % key, "cov.json"))):
            short = c.replace("\\", "/")
            try:
                cj = json.load(open(c))
                crev = cj.get("rev") or ""
                mt = os.path.getmtime(c)
            except (OSError, ValueError) as e:
                if skipped is not None:
                    skipped.append("%s: unreadable (%s)" % (short, e))
                continue
            if not windowed(cj):
                if skipped is not None:
                    skipped.append("%s: %s" % (short, NOT_WINDOWED))
                continue
            cfull = resolve(repo, crev) if crev else None
            if cfull == rfull:
                hits.append((mt, c))
            elif skipped is not None:
                skipped.append("%s: %s" % (short, "records no git revision" if not crev else
                               "measured on %s, not on %s" % (crev[:12], rfull[:12]) if cfull else "revision %s does not resolve here" % crev[:12]))
    return max(hits)[1] if hits else None


SPLIT_END_RE = re.compile(r"(=|\(|\breturn|&&|\|\||\?|:|,)$")
LABEL_RE = re.compile(r"^(case\b.*|default|\w+):$")


def split_use(view, i):
    """True when the bare statement at view[i] (0-based) continues an expression of the previous code line (`int r =` / `gx_vout_render(x);`:
    the value is used although the call line alone looks bare)"""
    j = i - 1
    while j >= 0 and not view[j]:
        j -= 1
    if j < 0:
        return False
    p = view[j].rstrip()
    return bool(SPLIT_END_RE.search(p)) and not LABEL_RE.match(p)


def in_flight_line(view, i):
    """the per-line in-flight rule on view[i] (0-based), plus the split-assignment rule for a call line that looks bare"""
    s = view[i] if 0 <= i < len(view) else ""
    if not s:
        return False
    if in_flight(s):
        return True
    return bool(RENDER_CALL_RE.search(s)) and split_use(view, i)


def in_flight_fn(texts, path, fn):
    """audit 9: True when the BODY of function fn of file path, on either side (BASE or NEW text), depends on a present in flight: it holds one of
    INFLIGHT_RE's names or uses gx_vout_render's result. A changed line of such a function is NOT PROVEN whatever the line says: the line
    can change what the in-flight branch does without naming it. File scope ("?") has no body: only the per-line rule. Cached."""
    if fn == "?":
        return False
    k = ("if", path, fn)
    if k not in texts.cache:
        res = False
        for side in ("old", "new"):
            v = texts.view(side, path)
            if not v:
                continue
            for name, lo, hi, _brace in texts.ranges(side, path):
                if name == fn and any(in_flight_line(v, i) for i in range(lo - 1, min(hi, len(v)))):
                    res = True
                    break
            if res:
                break
        texts.cache[k] = res
    return texts.cache[k]


def in_flight_at(texts, side, path, fn, ln):
    """a changed line ln (side "old" or "new") of function fn: in flight by its own text (see in_flight_line) or by its function's body"""
    v = texts.view(side, path)
    return bool(v and in_flight_line(v, ln - 1)) or in_flight_fn(texts, path, fn)


def code_at(texts, side, path, ln):
    """the code text (comments removed) of line ln of the file at BASE ("old") or NEW ("new"), "" when there is none"""
    v = texts.view(side, path)
    return v[ln - 1] if v and 0 < ln <= len(v) else ""


def judge(files, side, covfile, report, texts):
    """Lines of one side of every hunk, looked up in the coverage of that side: side "old" = the lines the change removes or
    rewrites, in the base coverage; side "new" = the lines it adds or rewrites, in the coverage of a cov build of NEW (--new-cov).
    Each code line must be carried by blocks that ALL ran. A code line that carries no instructions is NOT PROVEN."""
    if not covfile:
        return
    cj = json.load(open(covfile))
    hit = set(cj["hit"])
    by_line, _ = build_tables(cov_report.idx_path(covfile, cj))
    per = {}
    for path, d in files.items():
        if not path.endswith(CODE) or not affects_dol(path) or d.get("nohunks"):
            continue
        cs = texts.code(side, path)
        for (start, count) in d[side]:
            for ln in range(start, start + count):   # count 0 (a pure insertion has no old side, a deletion no new side): nothing
                sites = by_line.get((path, ln))
                fn = texts.func(side, path, ln)
                e = per.setdefault((path, fn), {"code": 0, "hit": 0, "part": 0, "miss": [], "nocode": [], "blank": 0, "sig": []})
                if (cs is None or ln in cs) and host_side(path, fn):   # the record cannot see what it does: never proven by coverage
                    e["host"] = e.get("host", 0) + 1
                    continue
                if (cs is None or ln in cs) and after_record(path, fn):   # runs after the picture and audio were recorded: its effect is not in the record
                    e["after"] = e.get("after", 0) + 1
                    continue
                if (cs is None or ln in cs) and bypassed(path, fn, code_at(texts, side, path, ln)):   # the feed is lossless and the ratio pinned in gate builds
                    e["bypass"] = e.get("bypass", 0) + 1
                    continue
                if (cs is None or ln in cs) and in_flight_at(texts, side, path, fn, ln):   # depends on a present in flight: gate builds present synchronously
                    e["inflight"] = e.get("inflight", 0) + 1
                    continue
                if (cs is None or ln in cs) and texts.sig(side, path, ln):   # a header line (return type, parameters, storage class, attributes) changes the callers' code
                    e["sig"].append(ln)
                    continue
                if sites:
                    e["code"] += 1
                    nh = sum(1 for a in sites if a in hit)
                    if nh == len(sites):   # every block that carries the line ran
                        e["hit"] += 1
                    else:
                        e["miss"].append(ln)
                        dead = [a for a in sites if a not in hit]   # name the blocks that never ran (their site addresses)
                        e.setdefault("blocks", []).append("%d: %d of %d blocks ran, never ran: %s%s" % (
                            ln, nh, len(sites), ", ".join("0x%08x" % a if isinstance(a, int) else str(a) for a in dead[:3]),
                            " ..." if len(dead) > 3 else ""))
                        if nh:
                            e["part"] += 1
                elif cs is None or ln in cs:
                    e["nocode"].append(ln)   # no instruction carries it and it is not blank or a comment
                else:
                    e["blank"] += 1
    emit(per, side, report)


def judge_unmeasured(files, report, texts):
    """No --new-cov: the code lines on the NEW side of every hunk (added or rewritten) cannot be measured; each is NOT PROVEN.
    There is no 'adds more than it removes' shortcut: a rewritten line can hold new code (a branch, a call, a macro)."""
    per = {}
    for path, d in files.items():
        if not path.endswith(CODE) or not affects_dol(path) or d.get("nohunks"):
            continue
        cs = texts.code("new", path)
        for (start, count) in d["new"]:
            for ln in range(start, start + count):
                if cs is None or ln in cs:
                    e = per.setdefault((path, texts.func("new", path, ln)), {"code": 0, "hit": 0, "part": 0, "miss": [], "nocode": [], "blank": 0, "sig": []})
                    if host_side(path, texts.func("new", path, ln)):
                        e["host"] = e.get("host", 0) + 1
                        continue
                    if after_record(path, texts.func("new", path, ln)):
                        e["after"] = e.get("after", 0) + 1
                        continue
                    if bypassed(path, texts.func("new", path, ln), code_at(texts, "new", path, ln)):
                        e["bypass"] = e.get("bypass", 0) + 1
                        continue
                    if in_flight_at(texts, "new", path, texts.func("new", path, ln), ln):
                        e["inflight"] = e.get("inflight", 0) + 1
                        continue
                    e["unmeasured"] = e.get("unmeasured", []) + [ln]
                    if texts.sig("new", path, ln):
                        e["sig"].append(ln)
    emit(per, "new", report)


def emit(per, side, report):
    for (path, fn), e in sorted(per.items()):
        if e.get("host"):
            st = "NOT PROVEN (host-side code: the record cannot see its effect; %d changed line(s))" % e["host"]
        elif e.get("after"):
            st = "NOT PROVEN (runs after the record: the A/B record does not see its effect; %d changed line(s))" % e["after"]
        elif e.get("bypass"):
            st = "NOT PROVEN (bypassed in gate builds: the feed is lossless and the ratio pinned; %s%d changed line(s))" % (
                (BYPASS_NOTE[path] + "; ") if path in BYPASS_NOTE else "", e["bypass"])
        elif e.get("inflight"):
            st = "NOT PROVEN (depends on a present in flight (gate builds present synchronously); %d changed line(s))" % e["inflight"]
        elif e.get("sig"):
            st = ("NOT PROVEN (%d changed line(s) in the header of a function that exists on both sides with another header, or of a "
                  "definition the scanner cannot read: signature change affects callers)" % len(e["sig"]))
        elif e.get("unmeasured"):
            st = "NOT PROVEN (%d new-side code line(s), not measured: no --new-cov)" % len(e["unmeasured"])
        elif e["code"]:
            st = "EXERCISED" if e["hit"] == e["code"] else ("PARTLY" if e["hit"] or e["part"] else "NOT EXERCISED")
            if st == "EXERCISED" and e["nocode"]:
                st = "NOT PROVEN (%d changed line(s) carry no instructions: a declaration, macro, initializer or merged line can change code elsewhere)" % len(e["nocode"])
        elif e["nocode"]:
            st = ("NOT PROVEN (%d changed line(s) carry no instructions: a declaration, macro, initializer or merged line can change code elsewhere)"
                  % len(e["nocode"]))
        else:
            continue   # only blank and comment lines changed: nothing to prove
        report.append({"side": side, "file": path, "func": fn, "status": st, "code_lines": e["code"], "hit_lines": e["hit"],
                       "missed": e["miss"][:12], "nocode": e["nocode"][:12], "unmeasured": e.get("unmeasured", [])[:12],
                       "blocks": e.get("blocks", [])[:6], "sig": e.get("sig", [])[:12]})


def main():
    a = sys.argv[1:]
    if len(a) >= 3 and a[0] == "--find":   # --find KEY BASE_REV [--repo DIR] DIR...: print the best reference file, or nothing
        repo = "."
        rest = a[3:]
        if "--repo" in rest:
            i = rest.index("--repo"); repo = rest[i + 1]; del rest[i:i + 2]
        skipped = []
        r = find_cov(a[1], a[2], repo, rest, skipped)
        if r:
            print(r)
            print("cov_gate --find: using %s (measured on exactly %s)" % (r, a[2][:12]), file=sys.stderr)
        else:
            print("cov_gate --find: no reference for key %s at rev %s (stores for this chain: %s)" % (
                a[1], a[2][:12], "; ".join(skipped) if skipped else "none"), file=sys.stderr)
        sys.exit(0 if r else 1)
    if a and a[0] in ("--affecting", "--untracked"):
        repo = a[a.index("--repo") + 1] if "--repo" in a else "."
        set_deps(a[a.index("--base-cov") + 1] if "--base-cov" in a else None)
        set_context(repo, "WORKTREE") if a[0] == "--untracked" else set_context(repo, a[1], a[2])
        if a[0] == "--untracked":
            hit = sorted(p for p in untracked_files(repo) if affects_dol(p))
        else:
            hit = sorted(p for p, d in diff_hunks(repo, a[1], a[2]).items() if affects_dol(p))
        print("\n".join(hit[:20]) + (" ..." if len(hit) > 20 else ""))
        sys.exit(10 if hit else 0)
    if len(a) < 2:
        sys.exit(__doc__)
    base, new = a[0], a[1]
    opt = {"--base-cov": None, "--new-cov": None, "--repo": "."}
    i = 2
    as_json = False
    while i < len(a):
        if a[i] == "--json":
            as_json = True; i += 1
        else:
            opt[a[i]] = a[i + 1]; i += 2
    set_deps(opt["--base-cov"], opt["--new-cov"])   # the dependency sets of the references decide what can change the DOL
    set_context(opt["--repo"], base, new)   # referenced(): what the build inputs of BASE and NEW mention
    texts = Texts(opt["--repo"], base, new)
    files = diff_hunks(opt["--repo"], base, new, texts)
    report = []
    if not files:
        print("COVERAGE: no code changes between the revs given (check ABC_BASE_REV/ABC_NEW_REV)")
        sys.exit(4)
    host = sorted(p for p in files if host_test(p))   # host tests: not in the DOL, out of the judgment (issue #8)
    files = {p: d for p, d in files.items() if p not in host}
    for k in ("--base-cov", "--new-cov"):
        if opt[k]:
            # each reference must be a cov build of exactly the revision it stands for (BASE or NEW)
            ok, why = bind(opt[k], base if k == "--base-cov" else new, opt["--repo"], "BASE" if k == "--base-cov" else "NEW")
            if not ok:
                print("COVERAGE: not judged (%s)" % why)
                sys.exit(5)
            print("  source binding: %s" % why)
            print("  %s reference used: %s" % ("base" if k == "--base-cov" else "new-side", opt[k]))
            if "lines" not in load_index(cov_report.idx_path(opt[k], json.load(open(opt[k])))):
                print("COVERAGE: not judged (the index of %s has no line map (made before the line-to-blocks index): re-index it with "
                      "`cov_report.py index ELF IDX.json` or run `wsx.sh covbase`)" % opt[k])
                sys.exit(5)
    judge(files, "old", opt["--base-cov"], report, texts)
    if opt["--new-cov"]:
        judge(files, "new", opt["--new-cov"], report, texts)
    else:
        judge_unmeasured(files, report, texts)
    # files the line logic cannot judge: whatever can change the DOL and has no coverage data makes the result NOT PROVEN;
    # only files that cannot change the DOL are ignored. A file that code WITHOUT coverage instrumentation includes (Lightrec,
    # libchdr, the HBC agent ...) is outside too: a change there can alter code the index does not see.
    uninst = set(DEP.get("uninst", ())) | depset.static(opt["--repo"], base) | depset.static(opt["--repo"], new)
    outside = sorted(p for p, d in files.items() if affects_dol(p) and (not p.endswith(CODE) or d.get("nohunks") or p in uninst))
    ignored = sorted(p for p in files if not affects_dol(p))
    bad = [r for r in report if not r["status"].startswith("EXERCISED")]
    if as_json:
        print(json.dumps({"changed_files": len(files) + len(host), "report": report, "outside": outside, "ignored": ignored, "host_tests": host,
                          "bad": len(bad)}, indent=1))
    else:
        print("changed files %d; functions touched %d" % (len(files) + len(host), len(report)))
        for r in report:
            extra = ""
            if r["missed"]:
                extra = "  lines never run (or only partly): " + ",".join(map(str, r["missed"]))
                if r.get("blocks"):
                    extra += "  [blocks: " + "; ".join(r["blocks"]) + "]"
            if "host-side code" in r["status"]:
                extra += "  host-side code: the record cannot see its effect (%s)" % r["status"].rsplit("; ", 1)[-1].rstrip(")")
            if "runs after the record" in r["status"]:
                extra += "  runs after the record: the A/B record does not see its effect (%s)" % r["status"].rsplit("; ", 1)[-1].rstrip(")")
            if "bypassed in gate builds" in r["status"]:
                extra += "  bypassed in gate builds: the feed is lossless and the ratio pinned (%s)" % r["status"].split("ratio pinned; ", 1)[-1].rstrip(")")
            if "depends on a present in flight" in r["status"]:
                extra += "  depends on a present in flight: gate builds present synchronously, so the in-flight side never ran in the record"
            if r["nocode"]:
                extra += "  lines with no instructions: " + ",".join(map(str, r["nocode"]))
            if r["sig"]:
                extra += "  lines in a function signature (signature change affects callers): " + ",".join(map(str, r["sig"]))
            if r["unmeasured"]:
                extra += "  new-side lines not measured: " + ",".join(map(str, r["unmeasured"]))
            print("  [%s] %-13s %s  %s  (%d/%d code lines ran)%s" % (r["side"], r["status"].split(" (")[0], r["file"], r["func"],
                  r["hit_lines"], r["code_lines"], extra))
        if not opt["--new-cov"]:
            print("  note: no --new-cov: the code lines on the NEW side of every hunk (added or rewritten) are not measured and are NOT PROVEN; "
                  "the lines removed or rewritten are checked against the base coverage (ABC_NEW_COV=1 measures the new side)")
        if outside:
            print("OUTSIDE the method (can change the DOL, no coverage data: NOT PROVEN): " + ", ".join(outside[:20]) + (" ..." if len(outside) > 20 else ""))
            hit_u = [p for p in outside if p in uninst]
            if hit_u:
                print("  (included by code without coverage instrumentation: %s)" % ", ".join(hit_u[:6]))
        if ignored:
            print("ignored (cannot change the DOL): %d file(s): %s" % (len(ignored), ", ".join(ignored[:6]) + (" ..." if len(ignored) > 6 else "")))
        if host:
            print("host-side code (host tests, not in the DOL; no effect on the result): %d file(s): %s" % (
                len(host), ", ".join(host[:6]) + (" ..." if len(host) > 6 else "")))
        if not report and not outside:
            print("COVERAGE: no measurable code change (the changed files cannot affect the DOL, or no base coverage file was given); nothing proven")
        else:
            print("COVERAGE: %s" % ("every changed line with code ran in the reference set" if not bad and not outside else
                  "%d changed function(s) NOT fully exercised or NOT PROVEN%s: an identical A/B does not prove them" % (
                      len(bad), ", %d changed file(s) outside the method that can affect the DOL" % len(outside) if outside else "")))
    sys.exit(4 if not report and not outside else 0 if not bad and not outside else 3)


if __name__ == "__main__":
    main()
