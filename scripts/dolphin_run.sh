#!/bin/bash
# dolphin_run.sh -- unattended WiiStation run in Dolphin with frame dumping.
#
#   usage: dolphin_run.sh <outdir> [seconds] [autoinput file] [settings file] [autoboot file]
#
#   env:   DOL=<path>     build to boot (default: the repo's debug .dol)
#          KEEP=<n>       frames to keep, the last ones (default 120)
#          SHEET_STEP=<n> contact-sheet stride (default 20)
#          CACHE=1        emulate the PPC data cache: catches missing DCFlushRange /
#                         DCInvalidateRange, which are invisible in a default Dolphin and
#                         corrupt memory on real hardware. Costs ~4x the wall clock, so it is
#                         for RELEASE TESTING, not for the ordinary iterate-and-measure loop.
#          XFB_RAM=1      present CPU-written framebuffers, so a libogc crash screen shows
#                         up in the frame dump (Dolphin otherwise keeps XFB copies on the GPU)
#          MMU=1          emulate address translation; wild pointers fault instead of landing
#                         somewhere harmless
#          DSP_LLE=1      run the DSP microcode for real instead of Dolphin's high-level
#                         reimplementations. Needed for any custom ucode -- HLE matches
#                         ucodes by hash and falls back to a WRONG one otherwise (libogc's
#                         AESND is not on its list). Uses the DSP ROMs in Sys/GC.
#          FRAMES_DUMP=False  no frame dump: for a long run (a chain), where it slows Dolphin
#                         and fills the disk
#          AUDIO_DUMP=1   write the mixed audio to the profile's Dump/Audio and collect it;
#                         compare two runs with scripts/wav_compare.py
#          WSX_PROFILE=NAME|DIR  run on this named profile (scripts/profile.sh new NAME), which
#                         must exist and is kept. Default: a fresh profile for this run, deleted
#                         at the end (KEEP_PROFILE=1 keeps it). See the PROFILE note below.
#          WSX_ISOS=<list>    extra library games for the card, comma separated, or "all" for
#                         every one. The game the autoboot file names is always staged; this
#                         is for a run that browses to another one.
#          DOLPHIN_ARGS   extra arguments appended verbatim, e.g. "-C Graphics.Settings.OverlayStats=True"
#          SMB_FROM=FILE  add the smb* / RomDirSMB lines of FILE (a settings.ini with the
#                         share login) to the run's settings, unread and unprinted;
#                         SMB_FROM=shared: the settings.ini of the user's own Dolphin card
#          CARDS=1        put your own memory cards (the shared card's saves/*.mcd) on the
#                         test card. Default: none, so every game starts from a fresh card
#                         and a run does not change when you save a game in your own window
#                         (Ape Escape's boot-time card read moved every fingerprint).
#
# <seconds> is a limit, not a length: the run ends early if Dolphin exits on its own. A chained
# autoboot (see GamecubeMain.cpp) powers the console off after its last game, and Dolphin in
# batch mode exits then. Files in <out_dir>/card/ are put in the card's wiistation/ folder for the
# run and taken off after -- a chain's per-game input scripts go there.
#
# ---------------------------------------------------------------------------------------
# THE PROFILE. This runs against its own Dolphin user directory, not the install's shared
# User/, so it can run beside the user's own Dolphin session and beside another project's
# runs: nothing is shared except the CPU.
#
# A run gets a fresh, lean profile (scripts/profile.sh new): the template's Config, the BIOS and
# fonts, and only the games this run names, copied from the library ($GAME_LIBRARY). It is
# locked while it runs and deleted at the end (KEEP_PROFILE=1 keeps it). Dolphin rebuilds the
# card image at every boot, so nothing in a profile has to outlive a run; save states are
# promoted to the library when a run ends. WSX_PROFILE=NAME runs on a named profile instead.
#
# Dolphin's SD folder sync is fixed at <userdir>/Load/WiiSDSync and does NOT follow junctions,
# so the games are COPIED in. Every Dolphin setting the run depends on is passed with -C below.
# ---------------------------------------------------------------------------------------
#
# Stages the input script, settings and (optionally) autoboot.txt into the SD sync folder, boots the
# .dol in batch mode, kills Dolphin after <seconds>, keeps the last KEEP frames, extracts
# ptrace.log/vram.bin and reads perf.log straight from the FAT image (sdimage_read.py), then builds a
# contact sheet (sheet.py). Defaults for the optional files come from scripts/runfiles/.
#
# Every Dolphin setting is passed with -C <System>.<Section>.<Key>=<Value>. Nothing here writes to
# Dolphin.ini/GFX.ini/Logger.ini, so a run that dies half way cannot leave anything misconfigured.
# Note the system name for GFX.ini is "Graphics" -- "-C GFX.*" is silently ignored.
set -u
OUT="$1"; SECS="${2:-170}"; AIN="${3:-}"; SET="${4:-}"; ABOOT="${5:-}"
# phase stamps ("[t+12s] label" in run.log): where the host time of a run goes
T_START=$(date +%s); TS() { echo "[t+$(( $(date +%s) - T_START ))s] $*"; }
SP="$(cd "$(dirname "$0")" && pwd)"   # sheet.py and sdimage_read.py live next to this script
REPO="$(cd "$SP/.." && pwd)"
. "$SP/ws_paths.sh"
DOL="${DOL:-$(ws_out "$REPO" debug dol)}"

# Post-processing below is Python (summaries, sheets, FAT-image reads). Plain `python`
# does not exist in the devkitPro MSYS2 bash on a stock machine, so PYTHON comes from
# ~/wii-tools.env (scripts/tools.py check). See wsx.sh.
. "$SP/tools_env.sh"
need PYTHON "level 2"; need GAME_LIBRARY "level 2"
# Dolphin 2609 since 2026-10-01: the Dolphin-2609 folder next to the Dolphin that $DOLPHIN
# names, whose User folder is a junction to that Dolphin's (one copy, 16 GB). The older build
# stays as a fallback: DOLPHIN_DIR=<its folder>.
dolphin_dirs
D="$DOLPHIN_DIR"

# The library of games, the shared folder (the user's own: read only, for CARDS=1), and the
# autoboot/input/settings presets (scripts/runfiles).
LIB="$GAME_LIBRARY"
PROF="$SP/profile.sh"
SHARED="$D/User/Load/WiiSDSync/wiistation"
P="$SP/runfiles"

# The games this run puts on its card: the autoboot file's game folders, plus WSX_ISOS.
want_isos() {
  [ -n "$ABOOT" ] && "$PYTHON" "$SP/chainfile.py" --isos "$ABOOT"
  case "${WSX_ISOS:-}" in
    "")    ;;
    all)   bash "$PROF" keys ;;
    *)     echo "${WSX_ISOS}" | tr ',' '\n' ;;
  esac
}
GAME_ARGS=()
while IFS= read -r g; do
  g=$(echo "$g" | sed 's/[[:space:]]*$//')
  [ -n "$g" ] && GAME_ARGS+=(--game "$g")
done < <(want_isos | sort -u)

# The card. Default: a prebuilt image of everything the run puts on it (scripts/sdcache.py) is copied fresh into
# the run's profile, and Dolphin's SD folder sync is off: no games copied into the profile, no image packed at boot,
# no 2 GB unpacked back at exit. The run starts from the same bytes every time (the cached original is read only).
# WSX_SD_FULL=1: today's path (stage the folders, Dolphin packs them, Dolphin unpacks them again) and its slow exit check.
# Always the full path for a named profile (it keeps what it has), CARDS=1 (your memory cards), SMB_FROM (a password in
# settings.ini must not go into a cache) and DOLPHIN_ARGS that touch the SD card.
SDMODE=cached
if [ -n "${WSX_SD_FULL:-}" ] || [ -n "${WSX_PROFILE:-}" ] || [ "${CARDS:-0}" = 1 ] || [ -n "${SMB_FROM:-}" ] || [[ "${DOLPHIN_ARGS:-}" == *WiiSD* ]]; then SDMODE=full; fi
# One cache for the main checkout and all its worktrees: the limit is for the disk, and a worktree starts with images.
MAIN=$(git -C "$REPO" rev-parse --path-format=absolute --git-common-dir 2>/dev/null) && MAIN=$(dirname "$MAIN") || MAIN=$REPO
SDCACHE="${WSX_SD_CACHE:-$MAIN/.sdcache}"

# The run's profile: a fresh one (deleted at the end), or the named WSX_PROFILE that must exist.
if [ -z "${WSX_PROFILE:-}" ]; then
  EPHEMERAL=1
  PROFILE_NAME="run-$(basename "$OUT" | tr -c 'A-Za-z0-9._-' '_')-$(date +%H%M%S)-$$"
  if [ "$SDMODE" = cached ]; then
    PROFILE=$(bash "$PROF" new "$PROFILE_NAME" --ephemeral --no-sd) || exit 2
  else
    PROFILE=$(bash "$PROF" new "$PROFILE_NAME" --ephemeral ${GAME_ARGS[@]+"${GAME_ARGS[@]}"}) || exit 2
  fi
else
  EPHEMERAL=""
  PROFILE=$(bash "$PROF" path "$WSX_PROFILE") || { echo "no profile $WSX_PROFILE: make it with scripts/profile.sh new NAME"; exit 2; }
  PROFILE_NAME=$(basename "$PROFILE")
fi
S="$PROFILE/Load/WiiSDSync/wiistation"
PROFILE_WIN=$(cd "$PROFILE" && pwd -W | tr '/' '\\')

# Released at exit, however the run ends. An ephemeral profile goes with its card image unless
# KEEP_PROFILE is set. A child run of wsx.sh menu (WSX_LOCK_HELD) does not own the lock.
cleanup() {
  [ -n "${WSX_LOCK_HELD:-}" ] || bash "$PROF" unlock "$PROFILE_NAME" $$ >/dev/null 2>&1
  if [ -n "$EPHEMERAL" ] && [ -z "${KEEP_PROFILE:-}" ]; then rm -rf "$PROFILE" 2>/dev/null; fi
}
trap cleanup EXIT
if [ -z "${WSX_LOCK_HELD:-}" ]; then
  bash "$PROF" lock "$PROFILE_NAME" "run:$(basename "$OUT")" $$ || exit 2
fi

# Only a Dolphin on THIS profile blocks a run: it would hold the same card image. Any other
# instance -- the user's own session, another project's runs -- has its own directory and is
# left strictly alone.
dolphin_instances() {   # prints "pid|commandline" per Dolphin.exe
  powershell.exe -NoProfile -Command 'Get-CimInstance Win32_Process | Where-Object Name -eq Dolphin.exe | ForEach-Object { "$($_.ProcessId)|$($_.CommandLine)" }' 2>/dev/null | tr -d '\r'
}
same_userdir_pids() { bash "$PROF" busy-pids "$PROFILE_NAME"; }
# (a fresh ephemeral profile has a name nobody else has -- its own pid is in it -- so the check, 1.4 s, is for the others)
if [ -z "$EPHEMERAL" ] || [ "$SDMODE" = full ]; then
  BLOCKERS=$(same_userdir_pids | tr '\n' ' ')
  if [ -n "${BLOCKERS// /}" ]; then
    echo "refusing to start: Dolphin PID(s) $BLOCKERS already use this profile ($PROFILE_WIN): same SD image. If stale from a killed run: taskkill //F //PID <pid>"; exit 2
  fi
fi
# a named profile gets this run's games now, under its lock (an ephemeral one got them in new)
[ -n "$EPHEMERAL" ] || bash "$PROF" stage "$PROFILE" ${GAME_ARGS[@]+"${GAME_ARGS[@]}"} || exit 2
# the count of other Dolphins is a note only: counted in the background while the card is staged
OTHERS_F="$PROFILE/others.count"; ( dolphin_instances | wc -l | tr -d ' ' > "$OTHERS_F" ) & OTHERS_PID=$!
[ -f "$DOL" ] || { echo "no such .dol: $DOL"; exit 2; }
mkdir -p "$OUT/frames"

# --- Dolphin settings for this run only -------------------------------------------------
CFGARGS=(
  # A guest crash, reload or exit asks the host to stop; with ConfirmStop on, Dolphin puts up a
  # modal dialog and waits for a human, batch mode included.
  -C Dolphin.Interface.ConfirmStop=False
  # A fresh profile would otherwise ask about analytics on first launch.
  -C Dolphin.Analytics.PermissionAsked=True
  -C Dolphin.Analytics.Enabled=False
  # The SD card. A fresh profile has none of this set, and without the folder sync the guest
  # boots to an empty card.
  -C Dolphin.Core.WiiSDCard=True
  -C Dolphin.Core.WiiSDCardAllowWrites=True
  -C Dolphin.DSP.DSPThread=True
  -C Dolphin.Movie.DumpFrames=${FRAMES_DUMP:-True}
  -C Graphics.Settings.DumpFramesAsImages=True
  -C Graphics.Settings.PNGCompressionLevel=1
  # The three options the OpenGX renderer needs to behave like hardware (see README).
  -C Graphics.Settings.SafeTextureCacheColorSamples=0
  -C Graphics.Hacks.EFBToTextureEnable=False
  -C Graphics.Hacks.EFBAccessEnable=True
  # Dolphin's default (True) renders an RGBA6 EFB at 8 bits per channel and drops the GX dither
  # (PixelShaderGen.cpp), so GxColor=1 frames would show neither the Wii's 6-bit banding nor its
  # dither. False makes them look like the Wii's (fact dolphin.gfx.forcetruecolor-hides-rgba6).
  # The Mii renderer (deps/mii/miidraw.c) also uses RGBA6, so Mii pages differ from frames
  # dumped before 2026-12-12.
  -C Graphics.Enhancements.ForceTrueColor=False
  # A panic dialog is as fatal to an unattended run as the stop dialog: Dolphin puts up a
  # modal box and waits for a human. They are still written to the log.
  -C Dolphin.Interface.UsePanicHandlers=False
  # The fault grep at the end reads these. Verbosity 4 and the PowerPC/memory categories are
  # what make "Unknown instruction" and "Invalid read" appear at all.
  -C Logger.Options.WriteToFile=True
  -C Logger.Options.Verbosity=4
  -C Logger.Logs.MASTER=True
  -C Logger.Logs.BOOT=True
  -C Logger.Logs.POWERPC=True
  -C Logger.Logs.MEMMAP=True
  -C Logger.Logs.OSREPORT=True
  -C Logger.Logs.FRAMEDUMP=True
  # What the app asks IOS (NAND files, title/ES, network, power): one line per call, so a
  # thread stuck on IOS or a file the profile lacks shows by name. IOS_SD and IOS_USB are
  # the disc image's stream, millions of lines in a game: IOSLOG=1 adds them.
  -C Logger.Logs.IOS=True
  -C Logger.Logs.IOS_FS=True
  -C Logger.Logs.IOS_ES=True
  -C Logger.Logs.IOS_NET=True
  -C Logger.Logs.IOS_STM=True
  -C Logger.Logs.WII_IPC=True
  # Host-side speed, next to WiiStation's own FPS counter. The guest's counter measures
  # EMULATED time (it reads the PPC time base), so it happily reports 40 fps while Dolphin
  # crawls in wall-clock; only these tell you what the host is actually managing.
  -C Graphics.Settings.ShowSpeed=True
  -C Graphics.Settings.ShowVPS=True
)
[ "${CACHE:-0}" != 0 ]   && CFGARGS+=(-C Dolphin.Core.AccurateCPUCache=True)
[ "${IOSLOG:-0}" != 0 ]  && CFGARGS+=(-C Logger.Logs.IOS_SD=True -C Logger.Logs.IOS_USB=True)
[ "${MMU:-0}" != 0 ]     && CFGARGS+=(-C Dolphin.Core.MMU=True)
[ "${XFB_RAM:-0}" != 0 ] && CFGARGS+=(-C Graphics.Hacks.XFBToTextureEnable=False)
[ "${DSP_LLE:-0}" != 0 ] && CFGARGS+=(-C Dolphin.Core.DSPHLE=False -C Logger.Logs.DSPLLE=True)
# NET_LOG=1: Dolphin's IOS network and SSL log (each socket call: connect, poll, send, recv)
[ "${NET_LOG:-0}" != 0 ] && CFGARGS+=(-C Logger.Logs.IOS_NET=True -C Logger.Logs.IOS_SSL=True)
# FAST=1: no speed limit (Dolphin runs the Wii as fast as the PC can; guest time is unchanged)
[ "${FAST:-0}" != 0 ]    && CFGARGS+=(-C Dolphin.Core.EmulationSpeed=0)
[ "${AUDIO_DUMP:-0}" != 0 ] && CFGARGS+=(-C Dolphin.DSP.DumpAudio=True)
# shellcheck disable=SC2206
[ -n "${DOLPHIN_ARGS:-}" ] && CFGARGS+=(${DOLPHIN_ARGS})

# --- the card ---------------------------------------------------------------------------
# The BIOS, fonts, save states and games were staged by profile.sh (new / stage) above, or are in the prebuilt image.
# stage_card_files DIR: what a card holds besides the games -- the guest's input files and the memory cards (fresh
# ones unless CARDS=1, which copies the user's own saves, read only). DIR is the SD sync folder of a profile.
CARDFILES=$(ls "$OUT/card" 2>/dev/null)
stage_card_files() {
  local S="$1"
  mkdir -p "$S/saves"
  if [ "${CARDS:-0}" = 1 ]; then cp -ru "$SHARED/saves/." "$S/saves/" 2>/dev/null || true; else rm -f "$S/saves/"*.mcd; fi
  # the logs a run leaves: an earlier run's must not pass for this one's (a run cut off before
  # its trace fired read the previous run's ptrace.log). The play build writes them in debuglogs/
  # (WS_DEBUG_DIR, src/wii/ws_paths.h), where its own vtl_<session>.bin and play.log stay.
  local d
  for d in "$S" "$S/debuglogs"; do
    rm -f "$d/perf.log" "$d/usbpad.log" "$d/tty.log" "$d/ptrace.log" "$d/vramio.log" "$d/atrace.log" "$d/lab.log" "$d/pcring.log" "$d/padtrace.csv" "$d/xfb.bin" "$d/vram.bin" "$d/"xfb_*.bin "$d/"vram_*.bin "$d/"vtl_[0-9][0-9].bin "$d/"hprof_*.bin "$d/"vsig_*.bin "$d/"frm_*.bin "$d/"cov_*.bin "$d/"aq_*.bin "$d/"cds_*.bin
  done
  cp "${AIN:-$P/autoinput.txt}" "$S/autoinput.txt"; cp "${SET:-$P/settingsRX2022.cfg}" "$S/settings.ini"
  # SMB_FROM=<settings.ini>: the share settings (smb* and RomDirSMB lines) of the user's own
  # file, appended unread and unprinted -- the password stays out of logs and run folders; the
  # staged settings.ini is removed after the run like the rest.
  # SMB_FROM=shared: the settings.ini of the user's own Dolphin card ($SHARED), which holds the share login
  # (tests/manifest.toml names it so, with no path of this PC).
  [ "${SMB_FROM:-}" = shared ] && SMB_FROM="$SHARED/settings.ini"
  [ -n "${SMB_FROM:-}" ] && { echo >> "$S/settings.ini"; grep -E '^[[:space:]]*(smb[A-Za-z]+|RomDirSMB)[[:space:]]*=' "$SMB_FROM" >> "$S/settings.ini"; echo "share settings: from $SMB_FROM"; }
  if [ -n "$ABOOT" ]; then cp "$ABOOT" "$S/autoboot.txt"; fi
  [ -n "$CARDFILES" ] && cp -r "$OUT/card/"* "$S/"
  return 0
}

# The prebuilt card image of this run's inputs (scripts/sdcache.py): the key names everything that goes into it.
wp() { cygpath -m "$1"; }
sd_build() {   # KEY DEST: pack the image with a Dolphin that may not write to it (killed as soon as it exists), cache it, move it to DEST
  local key="$1" dest="$2" bn bp bwin bpid i rc=1
  bn="sdb-$key-$$"
  bp=$(WSX_STATES_ONLY="${STATES_USED:--}" bash "$PROF" new "$bn" --ephemeral ${GAME_ARGS[@]+"${GAME_ARGS[@]}"}) || return 1
  stage_card_files "$bp/Load/WiiSDSync/wiistation"
  bwin=$(cd "$bp" && pwd -W | tr '/' '\\')
  cmd //c start "" //min "$(cygpath -w "$D/Dolphin.exe")" -b -e "$DOL" -u "$bwin" -C Dolphin.Interface.ConfirmStop=False \
    -C Dolphin.Analytics.PermissionAsked=True -C Dolphin.Analytics.Enabled=False -C Dolphin.Interface.UsePanicHandlers=False \
    -C Dolphin.Core.WiiSDCard=True -C Dolphin.Core.WiiSDCardAllowWrites=False -C Dolphin.Core.WiiSDCardEnableFolderSync=True
  # the image appears under its final name when the pack is complete (Dolphin writes a temp file and renames it)
  for i in $(seq 1 600); do [ -f "$bp/Load/WiiSD.raw" ] && break; sleep 0.5; done
  bpid=$(bash "$PROF" busy-pids "$bn" | head -1)
  [ -n "$bpid" ] && { taskkill //PID "$bpid" //F >/dev/null 2>&1; }
  for i in $(seq 1 60); do [ -z "$(bash "$PROF" busy-pids "$bn")" ] && break; sleep 1; done
  if [ -f "$bp/Load/WiiSD.raw" ] && [ -z "$(bash "$PROF" busy-pids "$bn")" ]; then
    "$PYTHON" "$SP/sdcache.py" put "$key" "$(wp "$SDCACHE")" "$(wp "$bp/Load/WiiSD.raw")" "${WSX_SD_CACHE_GB:-16}" || true
    mv "$bp/Load/WiiSD.raw" "$dest" && rc=0
  fi
  rm -rf "$bp"
  return $rc
}
sd_cached_card() {   # puts a fresh copy of the image at $PROFILE/Load/WiiSD.raw
  local key n st=()
  # the save states the run's inputs load go on the card, no others (the guest rewrites its own on every run: sdcache.py used)
  STATES_USED=$("$PYTHON" "$SP/sdcache.py" used --lib "$(wp "$LIB")" ${ABOOT:+"$(wp "$ABOOT")"} "$(wp "${AIN:-$P/autoinput.txt}")" ${CARDFILES:+"$(wp "$OUT/card")"}) || return 1
  while IFS= read -r n; do [ -n "$n" ] && st+=(--state "$n"); done <<< "$STATES_USED"
  key=$("$PYTHON" "$SP/sdcache.py" key ${st[@]+"${st[@]}"} --lib "$(wp "$LIB")" ${WSX_EXTRA_ISOS:+--extra "$(wp "$WSX_EXTRA_ISOS")"} --dolphin "$(wp "$D/Dolphin.exe")" \
        ${GAME_ARGS[@]+"${GAME_ARGS[@]}"} --file "autoinput.txt=$(wp "${AIN:-$P/autoinput.txt}")" --file "settings.ini=$(wp "${SET:-$P/settingsRX2022.cfg}")" \
        ${ABOOT:+--file "autoboot.txt=$(wp "$ABOOT")"} ${CARDFILES:+--cardfiles "$(wp "$OUT/card")"}) || return 1
  mkdir -p "$PROFILE/Load"
  if "$PYTHON" "$SP/sdcache.py" get "$key" "$(wp "$SDCACHE")" "$(wp "$PROFILE/Load/WiiSD.raw")" ${WSX_SD_CHECK:+--check}; then
    echo "card: image $key from the cache"
  else
    TS "no cached image $key: packing it"
    sd_build "$key" "$PROFILE/Load/WiiSD.raw" || return 1
    echo "card: image $key packed and cached"
  fi
}
if [ "$SDMODE" = cached ]; then
  sd_cached_card || { echo "card: no usable cached image; Dolphin's folder sync instead"; SDMODE=full; rm -f "$PROFILE/Load/WiiSD.raw"; bash "$PROF" stage "$PROFILE" ${GAME_ARGS[@]+"${GAME_ARGS[@]}"} || exit 2; }
fi
if [ "$SDMODE" = full ]; then
  CFGARGS+=(-C Dolphin.Core.WiiSDCardEnableFolderSync=True)
  stage_card_files "$S"
  echo "card: $(( ${#GAME_ARGS[@]} / 2 )) game(s) from the library"
else
  CFGARGS+=(-C Dolphin.Core.WiiSDCardEnableFolderSync=False)
fi
[ -n "$ABOOT" ] || echo "note: no autoboot file given -- the run will stay in the menu"   # without it WiiStation sits in its menu
[ -n "$CARDFILES" ] && echo "card files: $(echo $CARDFILES)"
TS "profile and card staged"

rm -rf "$PROFILE/Dump/Frames" "$PROFILE/Dump/Audio"
# Dolphin APPENDS to dolphin.log across launches. Keep the previous one aside so the copy this
# run collects, and the fault grep at the end, describe this run only.
[ -f "$PROFILE/Logs/dolphin.log" ] && mv "$PROFILE/Logs/dolphin.log" "$PROFILE/Logs/dolphin.log.prev"

# --- run --------------------------------------------------------------------------------
wait "$OTHERS_PID" 2>/dev/null; OTHERS=$(cat "$OTHERS_F" 2>/dev/null || echo 0); rm -f "$OTHERS_F"
[ "$OTHERS" != "0" ] && echo "note: $OTHERS other Dolphin instance(s) are running on their own profiles; this run shares the CPU with them"
echo "framedump run: start $(date +%T)"
echo "dol: $DOL ($(stat -c %y "$DOL" 2>/dev/null | cut -c1-19))"
echo "profile: $PROFILE_WIN"
printf 'options:'; printf ' %s' "${CFGARGS[@]}"; echo
printf '%s\n' "${CFGARGS[@]}" > "$OUT/dolphin-options.txt"
# Never on the user's screen or input (user rule 2026-10-12): "start /min" opens the window
# minimized and NOT activated (SW_SHOWMINNOACTIVE), so it never takes keyboard or mouse focus;
# the template binds no host device (profiles/template/Config: Device None, Wiimote Source 0).
# WSX_SHOW=1 (movie_capture.sh only: the user plays) opens it normally.
if [ "${WSX_SHOW:-0}" = 1 ]; then SHOW=; else SHOW=//min; fi
cmd //c start "" $SHOW "$(cygpath -w "$D/Dolphin.exe")" -b -e "$DOL" -u "$PROFILE_WIN" "${CFGARGS[@]}"
# The Windows PID: the only instance on our profile is the one just started.
# 30 tries: busy humans/agents on this PC slow a cold CIM enumeration past 10 s and a
# missed pid orphans the Dolphin, which locks the profile's WiiSD.raw and fails collect.
WPID=; for _ in $(seq 30); do WPID=$(same_userdir_pids | head -1); [ -n "$WPID" ] && break; sleep 1; done
echo "dolphin windows pid: ${WPID:-unknown}"
TS "dolphin started"
# Alive check: the tasklist line must name Dolphin.exe, not just any recycled pid.
# Process enumeration flaked repeatedly (2026-10-10: live pids missed by tasklist AND
# Get-Process alike), so ONE miss never ends the run -- two consecutive misses do.
dolphin_alive() {
  [ -n "$1" ] && tasklist //FI "PID eq $1" 2>/dev/null | grep -q "Dolphin\.exe  *$1 "
}
# Wait for Dolphin to exit on its own (a chain powers off at its end), up to SECS.
# Blind windows run ~15 s (live pids missed repeatedly while Dolphin cold-starts),
# so this is three strikes: a miss waits 10 s and misses again twice before the
# exit is declared. A hit resets the count, and a genuine quick exit just collects
# ~20 s later, which is noise next to run lengths.
# A runaway guest loop can make Dolphin log a warning per instruction (the hprof runs of
# 2026-10-20: 28.5 GB in 25 min, MMU "Invalid read" lines). Past DOLPHIN_LOG_MAX_MB (default
# 1024) the run is stopped, and the log kept is only its start and its end.
LOG_MAX=$(( ${DOLPHIN_LOG_MAX_MB:-1024} * 1024 * 1024 ))
LOG_FLOOD=
T0=$(date +%s)
misses=0
# WSX_SD_FULL=1 keeps the slow exit check: a miss waits 10 s and must repeat twice (about 30 s after every
# exit). Otherwise a miss is checked again with a second tasklist 2 s later (three misses in a row) and then with
# a different enumeration (the CIM command-line lookup that found the pid): both must agree that it is gone.
[ -n "${WSX_SD_FULL:-}" ] && POLL=5 || POLL=2
# WiiStation that leaves for the Homebrew Channel (the boot guard, a fatal error, the agent's exit) ends in a hot reset, which
# Dolphin only logs (Core/IOS/STM/STM.cpp): the guest is over and Dolphin idles. A power-off (IOCTL_STM_SHUTDOWN) needs
# nothing here: Dolphin exits on it by itself.
LSEEN=0   # bytes of dolphin.log searched so far
hot_reset() {   # is there one in what the log gained since the last look? (100 bytes again: a line cut in two)
  tail -c +$(( LSEEN > 100 ? LSEEN - 100 : 1 )) "$PROFILE/Logs/dolphin.log" 2>/dev/null | grep -a -q 'IOCTL_STM_HOTRESET'
}
while [ $(( $(date +%s) - T0 )) -lt "$SECS" ]; do
  sleep $POLL
  LSZ=$(stat -c %s "$PROFILE/Logs/dolphin.log" 2>/dev/null || echo 0)
  if [ "$LSZ" -gt "$LOG_MAX" ]; then
    LOG_FLOOD="$(( LSZ / 1048576 )) MB after $(( $(date +%s) - T0 )) s"
    echo "STOPPED: dolphin.log passed ${DOLPHIN_LOG_MAX_MB:-1024} MB ($LOG_FLOOD): the guest is flooding the log, most likely a runaway loop; the log's start says where it began"
    break
  fi
  if hot_reset; then
    echo "STOPPED: WiiStation exited to the loader (IOCTL_STM_HOTRESET in dolphin.log) at t+$(( $(date +%s) - T0 ))s"
    break
  fi
  LSEEN=$LSZ
  if [ -n "$WPID" ] && ! dolphin_alive "$WPID"; then
    misses=$((misses + 1))
    if [ -n "${WSX_SD_FULL:-}" ]; then
      if [ "$misses" -ge 3 ]; then
        echo "dolphin exited by itself after $(( $(date +%s) - T0 )) s"; WPID=""; break
      fi
      sleep 10
    elif [ "$misses" -ge 3 ]; then
      if [ -z "$(same_userdir_pids)" ]; then
        echo "dolphin exited by itself after $(( $(date +%s) - T0 )) s"; WPID=""; break
      fi
      misses=0   # tasklist missed a live process: the lookup by command line still sees it
    fi
  else
    misses=0
  fi
done
TS "dolphin wait over"
# Kill only the instance this script started, and only with taskkill /F: a POSIX kill on a native
# process posts a window close, which raises the stop dialog instead of ending the run.
KILLED=
if [ -n "$WPID" ]; then
  KILLED=1
  if taskkill //PID "$WPID" //F >/dev/null 2>&1 && sleep 2 && ! dolphin_alive "$WPID"; then :;
  else echo "WARNING: $WPID may still run -- an orphan Dolphin on this profile contaminates later runs' logs/frames"; fi
else echo "no pid: leaving Dolphin running rather than posting a close"; fi
# Teardown takes a while (shader cache + SD image flush); the collect phase reads the
# card image, and the next run reuses the profile, so wait until no same-profile
# Dolphin is left -- a fresh boot during teardown fights over WiiSD.raw and wedges
# pre-DOL (seen repeatedly 2026-10-10: frozen at Wii-boot setup, no guest output).
GONE=
for i in $(seq 1 30); do
  same_userdir_pids | grep -q . && { sleep 2; continue; }
  GONE=1; break
done
[ -n "$GONE" ] || echo "WARNING: a Dolphin still uses this profile after 60 s -- next run may collide on the SD image"
# a process we killed gets a moment to close its files; one that exited by itself has closed them
if [ -n "${WSX_SD_FULL:-}" ] || [ -n "$KILLED" ]; then sleep 3; fi
TS "dolphin gone"

# --- unstage ----------------------------------------------------------------------------
# The card belongs to this profile alone, so only the per-run files are taken back off it.
if [ "$SDMODE" = full ]; then
  rm -f "$S/autoinput.txt" "$S/settings.ini" "$S/autoboot.txt"
  for c in $CARDFILES; do rm -rf "$S/$c"; done   # a folder too (card/settings/<ID>.ini)
fi

# --- collect ----------------------------------------------------------------------------
N=$(ls "$PROFILE/Dump/Frames" 2>/dev/null | wc -l); echo "frames dumped: $N"
ls "$PROFILE/Dump/Frames"/framedump_*.png 2>/dev/null | sed -E 's/.*framedump_([0-9]+)\.png/\1/' | sort -n | tail -${KEEP:-120} | while read i; do mv "$PROFILE/Dump/Frames/framedump_$i.png" "$OUT/frames/"; done
rm -rf "$PROFILE/Dump/Frames"
if [ -n "$LOG_FLOOD" ]; then
  { head -n 20000 "$PROFILE/Logs/dolphin.log"
    echo "=== dolphin_run.sh: log cut here ($LOG_FLOOD); the last 2000 lines follow ==="
    tail -n 2000 "$PROFILE/Logs/dolphin.log"; } > "$OUT/dolphin.log" 2>/dev/null
  rm -f "$PROFILE/Logs/dolphin.log"
else
  cp "$PROFILE/Logs/dolphin.log" "$OUT/dolphin.log" 2>/dev/null || true
fi
# save states the guest wrote: promoted to the library, which outlives this run's profile
if [ "$SDMODE" = full ]; then
  if [ -d "$S/states" ]; then cp -ru "$S/states/." "$LIB/states/" 2>/dev/null || true; fi
else
  mkdir -p "$LIB/states"; "$PYTHON" "$SP/sdcache.py" states "$(wp "$PROFILE/Load/WiiSD.raw")" "$(wp "$LIB/states")" >/dev/null 2>&1 || true
fi
if [ "${AUDIO_DUMP:-0}" != 0 ]; then
  cp "$PROFILE/Dump/Audio"/*.wav "$OUT/" 2>/dev/null && ls -la "$OUT"/*.wav | awk '{print "audio dump:", $5, $9}'
fi
# Guest-side artifacts: 7-Zip refuses the FAT image after a kill often enough that perf.log is read
# with our own cluster-chain reader instead.
CARD="$PROFILE/Load/WiiSD.raw"
[ -f "$CARD" ] || echo "no card image at $CARD -- did the folder sync run?"
# sdget NAME DEST: wiistation/NAME, or wiistation/debuglogs/NAME when it is not there (the play build's
# debug files: WS_DEBUG_DIR, src/wii/ws_paths.h)
sdget() {
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/$1" "$2" || "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/debuglogs/$1" "$2"
}
# Everything is read in one process: scripts/sdimage_collect.py, which takes the "sd" rows of scripts/result_files.py
# (it prints what it wrote). The same with WSX_SD_FULL=1: the old one-process-per-file copy of it is gone.
COLLECTED=$("$PYTHON" "$SP/sdimage_collect.py" "$(wp "$CARD")" "$(wp "$OUT")" 2>/dev/null)
has() { case $'\n'"$COLLECTED"$'\n' in *$'\n'"$1"$'\n'*) return 0;; esac; return 1; }
has perf.log && echo "$OUT/perf.log: $(stat -c %s "$OUT/perf.log") bytes"
has vramio.log && [ -s "$OUT/vramio.log" ] && echo "vramio: $(sed -n 2p "$OUT/vramio.log" | sed 's/^# //'), $(grep -vc '^#' "$OUT/vramio.log") lines"
has usbpad.log && [ -s "$OUT/usbpad.log" ] && echo "usbpad: $(wc -l < "$OUT/usbpad.log") lines"
has tty.log && [ -s "$OUT/tty.log" ] && echo "tty: $(wc -l < "$OUT/tty.log") lines"
has shots && echo "shots: $(ls "$OUT/shots" | wc -l) picture(s)"
has screenshots && echo "screenshots: $(ls "$OUT/screenshots" | wc -l) picture(s)"
ls "$OUT"/vtl_*.bin >/dev/null 2>&1 && echo "vtl: $(ls "$OUT"/vtl_*.bin | wc -l) timeline(s)"
ls "$OUT"/xfb_*.bin >/dev/null 2>&1 && echo "xfb: $(ls "$OUT"/xfb_*.bin | wc -l) picture(s)"
ls "$OUT"/hprof_*.bin >/dev/null 2>&1 && echo "hprof: $(ls "$OUT"/hprof_*.bin | wc -l) profile(s)"
ls "$OUT"/vram_[0-9]*.bin >/dev/null 2>&1 && echo "vram-snaps: $(ls "$OUT"/vram_[0-9]*.bin | wc -l) snapshot(s)"
has atrace.log && [ -s "$OUT/atrace.log" ] && echo "atrace: $(wc -l < "$OUT/atrace.log") lines"
has xfb.bin && [ -s "$OUT/xfb.bin" ] && echo "xfb: $(wc -c < "$OUT/xfb.bin") bytes"
has pcring.log && [ -s "$OUT/pcring.log" ] && echo "pcring: $(head -1 "$OUT/pcring.log")"
# the play build's folder (src/wii/play_log.c): .runs/NAME/debuglogs/, read with scripts/play_logs.py
# (one play_<boot>.log and hb_<boot>.log per boot, an older build's play.log/hb.log, the sessions' vtl_<date>-<time>.bin)
mkdir -p "$OUT/debuglogs"
rm -rf "$OUT/debuglogs.all"
"$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/debuglogs "$OUT/debuglogs.all" >/dev/null 2>&1
for f in "$OUT/debuglogs.all"/*; do
	n=$(basename "$f" | tr 'A-Z' 'a-z')   # a short 8.3 entry reads upper case (PLAY.LOG)
	case "$n" in play*.log|hb*.log|vtl_[0-9]*-*.bin) mv "$f" "$OUT/debuglogs/$n" ;; esac
done
rm -rf "$OUT/debuglogs.all"   # the run files the collect step already took (dumps, numbered vtl_NN.bin)
if ! ls "$OUT"/debuglogs/play*.log >/dev/null 2>&1; then
	rm -rf "$OUT/debuglogs"   # not a play build
else
	echo "debuglogs: $(ls "$OUT/debuglogs" | tr '\n' ' ')(python scripts/play_logs.py $OUT/debuglogs)"
fi
# the other dumps of "dump <vblank>" lines, one per game and line (vram_gNN.bin, vram_gNN_dKK.bin,
# vram_dKK.bin and the xfb files with the same tag): the "vramdump:" lines of perf.log (the play
# build: debuglogs/play*.log) name them
DUMPS=$(cat "$OUT/perf.log" "$OUT"/debuglogs/play*.log 2>/dev/null | grep "^vramdump:")
for v in $(printf '%s\n' "$DUMPS" | grep -o 'file=vram[^ ]*\.bin' | sed 's/^file=//' | sort -u); do
	for f in "$v" "xfb${v#vram}"; do
		[ -s "$OUT/$f" ] || sdget "$f" "$OUT/$f" >/dev/null 2>&1
	done
done
[ -n "$DUMPS" ] && echo "dumps: $(printf '%s\n' "$DUMPS" | wc -l) (vram[_gNN][_dNN].bin and xfb with the same tag)"
# 0 bytes is normal for a short run: the guest writes a perf report every N presents, and a run
# that ends before the first one has nothing to read.
echo "run done $(date +%T)"
TS "collected"

# --- summarise ---------------------------------------------------------------------------
FIRST=$(ls "$OUT/frames" 2>/dev/null | sed -E 's/framedump_([0-9]+)\.png/\1/' | sort -n | head -1)
LAST=$(ls "$OUT/frames" 2>/dev/null | sed -E 's/framedump_([0-9]+)\.png/\1/' | sort -n | tail -1)
echo "kept frames ${FIRST:-none}..${LAST:-none}"
if [ -n "$FIRST" ]; then "$PYTHON" "$SP/sheet.py" "$OUT/sheet.png" "$OUT/frames" "$FIRST" "${SHEET_STEP:-20}" "$LAST" 6 206 && echo "sheet: $OUT/sheet.png"; else echo "no frames kept"; fi
grep -a -E "^--- perf|^sio|offsoft|ogxoff" "$OUT/perf.log" 2>/dev/null | tail -4
# Guest-side faults and emulator complaints worth seeing without opening the log. The log was
# rotated before the run, so anything here happened during it.
F=$(grep -a -c -E "Unknown instruction|Invalid (read|write)|Unable to resolve|PANIC|Exception" "$OUT/dolphin.log" 2>/dev/null || echo 0)
echo "faults in dolphin.log: $F"
[ -n "$LOG_FLOOD" ] && echo "dolphin.log flood: run stopped at $LOG_FLOOD (kept: first 20000 + last 2000 lines)"
[ "$F" != "0" ] && grep -a -E "Unknown instruction|Invalid (read|write)|Unable to resolve|PANIC|Exception" "$OUT/dolphin.log" | head -5
exit 0
