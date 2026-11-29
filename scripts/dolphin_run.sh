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
#                         share login) to the run's settings, unread and unprinted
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
  [ -n "$ABOOT" ] && tr -d '\r' < "$ABOOT" 2>/dev/null | sed -n 's|^sd:/wiistation/isos/||p'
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
SDCACHE="${WSX_SD_CACHE:-$REPO/.sdcache}"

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
  # its trace fired read the previous run's ptrace.log)
  rm -f "$S/perf.log" "$S/usbpad.log" "$S/tty.log" "$S/ptrace.log" "$S/vramio.log" "$S/atrace.log" "$S/lab.log" "$S/pcring.log" "$S/xfb.bin" "$S/"xfb_*.bin "$S/"vram_*.bin "$S/"vtl_*.bin "$S/"hprof_*.bin "$S/"vsig_*.bin "$S/"frm_*.bin "$S/"cov_*.bin "$S/"aq_*.bin
  cp "${AIN:-$P/autoinput.txt}" "$S/autoinput.txt"; cp "${SET:-$P/settingsRX2022.cfg}" "$S/settings.ini"
  # SMB_FROM=<settings.ini>: the share settings (smb* and RomDirSMB lines) of the user's own
  # file, appended unread and unprinted -- the password stays out of logs and run folders; the
  # staged settings.ini is removed after the run like the rest.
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
    "$PYTHON" "$SP/sdcache.py" put "$key" "$(wp "$SDCACHE")" "$(wp "$bp/Load/WiiSD.raw")" "${WSX_SD_CACHE_GB:-24}" || true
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
while [ $(( $(date +%s) - T0 )) -lt "$SECS" ]; do
  sleep $POLL
  LSZ=$(stat -c %s "$PROFILE/Logs/dolphin.log" 2>/dev/null || echo 0)
  if [ "$LSZ" -gt "$LOG_MAX" ]; then
    LOG_FLOOD="$(( LSZ / 1048576 )) MB after $(( $(date +%s) - T0 )) s"
    echo "STOPPED: dolphin.log passed ${DOLPHIN_LOG_MAX_MB:-1024} MB ($LOG_FLOOD): the guest is flooding the log, most likely a runaway loop; the log's start says where it began"
    break
  fi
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
# Everything is read in one process (scripts/sdimage_collect.py); WSX_SD_FULL=1 keeps one process per file.
if [ -z "${WSX_SD_FULL:-}" ]; then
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
else
  if [ -n "${SEVENZIP:-}" ]; then "$SEVENZIP" e -y -o"$OUT" "$CARD" 'wiistation/vram.bin' >/dev/null 2>&1 || echo "7z extract failed"
  else echo "SEVENZIP is not set: vram.bin not extracted (python scripts/tools.py setup, SETUP.md, extras)"; fi
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/perf.log "$OUT/perf.log" 2>&1 | tail -1
  # 7-Zip handed back a stale ptrace.log after a rewrite; our own FAT reader does not
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/ptrace.log "$OUT/ptrace.log" >/dev/null 2>&1
  # the seats the Players menu wrote when it closed (5.18.2)
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/players.ini "$OUT/players.ini" >/dev/null 2>&1
  # VRAM transfers of the whole run (C0 reads, A0 loads, 80 moves, readback outcomes), repeats merged
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/vramio.log "$OUT/vramio.log" >/dev/null 2>&1 && [ -s "$OUT/vramio.log" ] && echo "vramio: $(sed -n 2p "$OUT/vramio.log" | sed 's/^# //'), $(grep -vc '^#' "$OUT/vramio.log") lines"
  # the USB Pad Test page's log (Settings > Input > Test USB Pad; scripts/usbpad_read.py)
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/usbpad.log "$OUT/usbpad.log" >/dev/null 2>&1 && [ -s "$OUT/usbpad.log" ] && echo "usbpad: $(wc -l < "$OUT/usbpad.log") lines"
  # what each port handed the PlayStation, one line per change (debug builds; scripts/padtest.py)
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/padtrace.csv "$OUT/padtrace.csv" >/dev/null 2>&1
  # the run's console text (SysPrintf: a PS1 program's printf under the HLE BIOS), debug builds
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/tty.log "$OUT/tty.log" >/dev/null 2>&1 && [ -s "$OUT/tty.log" ] && echo "tty: $(wc -l < "$OUT/tty.log") lines"
  # the unlock pictures the run's achievements took (src/features/achievements/ach_shot.c): PNGs in files/shots/, <set id>_<achievement id>.png
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/achievements/shots "$OUT/shots" >/dev/null 2>&1 && echo "shots: $(ls "$OUT/shots" | wc -l) picture(s)"
  # the screenshots the run took (src/wii/screenshot.c, the Shot combination): PNGs in screenshots/, <CdromId>_<n>.png
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/screenshots "$OUT/screenshots" >/dev/null 2>&1 && echo "screenshots: $(ls "$OUT/screenshots" | wc -l) picture(s)"
  # the per-vblank timelines of a chain (debug builds; scripts/vtl_view.py)
  for i in $(seq -w 1 64); do
    "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/vtl_$i.bin" "$OUT/vtl_$i.bin" >/dev/null 2>&1 || break
  done
  ls "$OUT"/vtl_*.bin >/dev/null 2>&1 && echo "vtl: $(ls "$OUT"/vtl_*.bin | wc -l) timeline(s)"
  # the per-vblank guest signatures (debug builds; scripts/vsig_cmp.py)
  for i in $(seq -w 1 64); do
    "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/vsig_$i.bin" "$OUT/vsig_$i.bin" >/dev/null 2>&1 || break
  done
  # the presented frames per chained game (gate and cov builds, "FRM2": src/wii/perf_prof.c; scripts/abcmp.py)
  for i in $(seq -w 1 64); do
    "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/frm_$i.bin" "$OUT/frm_$i.bin" >/dev/null 2>&1 || break
  done
  # block coverage per chained game (PROBES=cov builds; scripts/cov_report.py)
  # (a game that failed to load leaves a gap: stop after three misses in a row, not the first)
  miss=0
  for i in $(seq -w 1 64); do
    if "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/cov_$i.bin" "$OUT/cov_$i.bin" >/dev/null 2>&1; then miss=0
    else miss=$((miss + 1)); [ $miss -ge 3 ] && break; fi
  done
  # the output driver's requests per chained game (debug builds; scripts/aq_cmp.py)
  for i in $(seq -w 1 64); do
    "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/aq_$i.bin" "$OUT/aq_$i.bin" >/dev/null 2>&1 || break
  done
  # the TV pictures of "xfb <vblank>" lines (debug builds; scripts/xfb2png.py)
  for i in $(seq -w 1 99); do
    "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/xfb_$i.bin" "$OUT/xfb_$i.bin" >/dev/null 2>&1 || break
  done
  ls "$OUT"/xfb_*.bin >/dev/null 2>&1 && echo "xfb: $(ls "$OUT"/xfb_*.bin | wc -l) picture(s)"
  # the sampling profiles (PROBES=hprof builds; scripts/hprof_view.py)
  for i in $(seq -w 1 16); do
    "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/hprof_$i.bin" "$OUT/hprof_$i.bin" >/dev/null 2>&1 || break
  done
  ls "$OUT"/hprof_*.bin >/dev/null 2>&1 && echo "hprof: $(ls "$OUT"/hprof_*.bin | wc -l) profile(s)"
  # per-game VRAM snapshots, up to CHAIN_MAX (64) (PadTest DX matrix writes wiistation/vram_NN.bin;
  # scripts/padtest_dx.py judge reads them from the run dir). Without this loop
  # the matrix always scores 0/12: nothing else collects them.
  for i in $(seq -w 1 64); do
    "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/vram_$i.bin" "$OUT/vram_$i.bin" >/dev/null 2>&1 || break
  done
  ls "$OUT"/vram_[0-9]*.bin >/dev/null 2>&1 && echo "vram-snaps: $(ls "$OUT"/vram_[0-9]*.bin | wc -l) snapshot(s)"
  # audio timeline (debug build, 'atrace <vblank>' in autoinput.txt); absent in most runs
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/atrace.log "$OUT/atrace.log" >/dev/null 2>&1 && [ -s "$OUT/atrace.log" ] && echo "atrace: $(wc -l < "$OUT/atrace.log") lines"
  # the front XFB a scheduled `dump` wrote (scripts/xfb2png.py; XFB_RAM=1 for the real TV image)
  "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/xfb.bin "$OUT/xfb.bin" >/dev/null 2>&1 && [ -s "$OUT/xfb.bin" ] && echo "xfb: $(wc -c < "$OUT/xfb.bin") bytes"
fi
# the other dumps of "dump <vblank>" lines, one per game and line (vram_gNN.bin, vram_gNN_dKK.bin,
# vram_dKK.bin and the xfb files with the same tag): perf.log's "vramdump:" lines name them
for v in $(grep -o 'file=vram[^ ]*\.bin' "$OUT/perf.log" 2>/dev/null | sed 's/^file=//' | sort -u); do
	for f in "$v" "xfb${v#vram}"; do
		[ -s "$OUT/$f" ] || "$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/$f" "$OUT/$f" >/dev/null 2>&1
	done
done
grep -c "^vramdump:" "$OUT/perf.log" 2>/dev/null | grep -qv "^0$" && echo "dumps: $(grep -c "^vramdump:" "$OUT/perf.log") (vram[_gNN][_dNN].bin and xfb with the same tag)"
# the interpreter's PC ring (psxinterpreter.c), written once if the PC leaves code
[ -n "${WSX_SD_FULL:-}" ] && "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/pcring.log "$OUT/pcring.log" >/dev/null 2>&1 && [ -s "$OUT/pcring.log" ] && echo "pcring: $(head -1 "$OUT/pcring.log")"
# the play build's folder (src/wii/play_log.c): .runs/NAME/debuglogs/, read with scripts/play_logs.py
mkdir -p "$OUT/debuglogs"
if ! "$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/debuglogs/play.log "$OUT/debuglogs/play.log" >/dev/null 2>&1; then
	rm -rf "$OUT/debuglogs"   # not a play build
else
	"$PYTHON" "$SP/sdimage_read.py" "$CARD" wiistation/debuglogs/hb.log "$OUT/debuglogs/hb.log" >/dev/null 2>&1
	for id in $(sed -n 's/^=== play session \([0-9-]*\) start .*/\1/p' "$OUT/debuglogs/play.log"); do
		"$PYTHON" "$SP/sdimage_read.py" "$CARD" "wiistation/debuglogs/vtl_$id.bin" "$OUT/debuglogs/vtl_$id.bin" >/dev/null 2>&1
	done
	echo "debuglogs: $(ls "$OUT/debuglogs" | wc -l) file(s) (python scripts/play_logs.py $OUT/debuglogs)"
fi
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
