/* ws_paths.h - every path WiiStation keeps on a card, named once.
 *
 * Everything lives under <device>:/wiistation/ (Docs/guide/FOLDERS.md; the card's tree is
 * release/sd/wiistation). The macros are string literals, so they join with other literals at
 * compile time:
 *
 *   fopen(WS_ROOT "menu.log", "w")            "sd:/wiistation/menu.log"
 *   ws_mkdirs(WS_ACH_BADGES_DIR)              "sd:/wiistation/achievements/badges/" and its parents
 *   WS_USB_ROOT WS_SUB_SETTINGS_INI           "usb:/wiistation/settings.ini"
 *
 * A folder macro has no '/' at the end (opendir, stat); its _DIR form has one (paths of files
 * in it, and ws_mkdirs, ws_file.h, which makes a folder only when the path ends in '/').
 * WS_SUB_* name a folder or file under the root on any device, for ws_path().
 *
 * A path built at run time goes through ws_path() / ws_pathf(): they never cut a path short.
 * When the result does not fit, they return 0 and leave out empty, so a caller opens nothing
 * rather than a shorter, wrong file.
 *
 * Plain C, no Wii calls (ws_paths.c): tests/ws_paths_test.c builds it on the PC, and
 * tests/release_skeleton_test.py reads these macros to check that every folder is in
 * release/sd and that no other source file names the root.
 */
#ifndef WS_PATHS_H
#define WS_PATHS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The root ------------------------------------------------------------------------------- */

#define WS_FOLDER         "/wiistation"      /* the folder on each device */
#define WS_REL            WS_FOLDER "/"      /* "/wiistation/": the root without a device (RomDirSD, statespath) */
#define WS_SD             "sd:" WS_FOLDER    /* the root folder itself (mkdir, stat, messages) */
#define WS_USB            "usb:" WS_FOLDER
#define WS_ROOT           WS_SD "/"          /* "sd:/wiistation/": WS_ROOT "name" is a file in it */
#define WS_USB_ROOT       WS_USB "/"

/* Under the root, on SD and USB alike (WS_ROOT WS_SUB_X, WS_USB_ROOT WS_SUB_X, ws_path) ------ */

#define WS_SUB_ISOS          "isos"           /* the games (RomDirSD/RomDirUSB default) */
#define WS_SUB_SAVES         "saves"          /* memory cards */
#define WS_SUB_BIOS          "bios"
#define WS_SUB_COVERS        "covers"         /* the cover pack */
#define WS_SUB_PPF           "ppf"            /* patches (Config.PatchesDir) */
#define WS_SUB_SETTINGS      "settings"       /* per-game settings: settings/<CD-ROM ID>.ini */
#define WS_SUB_CONTROLLERS   "controllers"    /* USB pad layouts: controllers/<VID>_<PID>.ini */
#define WS_SUB_BUTTONS       "buttons"        /* button maps: buttons/<type>.cfg, buttons/games/ */
#define WS_SUB_LANG          "lang"           /* menu languages: lang/<xx>.lang */
#define WS_SUB_FONTS         "fonts"          /* menu fonts: fonts/<Name>.dat */
#define WS_SUB_SAVESTATES    "savestates"     /* the menu's save state slots (misc.c) */
#define WS_SUB_CHEATS        "cheats"         /* cheats/<SERIAL>.cht (DuckStation's chtdb; src/features/cheats) */
#define WS_SUB_SETTINGS_INI  "settings.ini"
#define WS_SUB_PLAYERS_INI   "players.ini"
#define WS_SUB_USBPAD_LOG    "usbpad.log"     /* USB Pad Test's log */

/* SD-only folders ------------------------------------------------------------------------ */

#define WS_SCREENSHOTS       WS_ROOT "screenshots"
#define WS_SCREENSHOT_THUMBS WS_SCREENSHOTS "/thumbs"  /* one thumbnail pack per game: <CdromId>.pak (shot_pack.h) */
#define WS_STATES_DIR        WS_ROOT "states/"        /* scripted test runs only (statetool.cpp); not in a release */

/* Achievements: sd:/wiistation/achievements/ */
#define WS_ACH               WS_ROOT "achievements"
#define WS_ACH_DIR           WS_ACH "/"
#define WS_ACH_RA            WS_ACH_DIR "ra"          /* RetroAchievements accounts: ra/<link>.ini */
#define WS_ACH_RA_DIR        WS_ACH_RA "/"
#define WS_ACH_RA_LOCAL      WS_ACH_DIR "ra_local"    /* the Local journal of RA sets */
#define WS_ACH_RA_LOCAL_DIR  WS_ACH_RA_LOCAL "/"
#define WS_ACH_RA_CACHE      WS_ACH_DIR "ra_cache"    /* the card's copy of RA sets */
#define WS_ACH_RA_CACHE_DIR  WS_ACH_RA_CACHE "/"
#define WS_ACH_BOARDS        WS_ACH_DIR "boards"      /* Local leaderboards */
#define WS_ACH_BOARDS_DIR    WS_ACH_BOARDS "/"
#define WS_ACH_BADGES        WS_ACH_DIR "badges"      /* badge pictures */
#define WS_ACH_BADGES_DIR    WS_ACH_BADGES "/"
#define WS_ACH_SHOTS         WS_ACH_DIR "shots"       /* unlock pictures */
#define WS_ACH_SHOTS_DIR     WS_ACH_SHOTS "/"
#define WS_ACH_ACCOUNT_INI   WS_ACH_DIR "ra_account.ini"   /* This Wii's account */
#define WS_ACH_TLS_SEED      WS_ACH_DIR "tls_seed.bin"

/* Debug files. The play build (PERF_PLAY, Docs/guide/DEBUG_PLAY.md) writes nothing outside
 * debuglogs/; every other build writes its debug files at the root, as before. */
#define WS_DEBUGLOGS         WS_ROOT "debuglogs"
#define WS_DEBUGLOGS_DIR     WS_DEBUGLOGS "/"
#ifndef PERF_PLAY
#define PERF_PLAY 0
#endif
#if PERF_PLAY
#define WS_DEBUG_DIR         WS_DEBUGLOGS_DIR
#else
#define WS_DEBUG_DIR         WS_ROOT
#endif

/* Paths built at run time ---------------------------------------------------------------- */

/* "<dev>:/wiistation/<rest>" into out[size]. dev: "sd" or "usb" (no ':'); rest "" (or NULL)
 * gives the device's root, "<dev>:/wiistation/". 1 when the whole path fits; 0 when it does
 * not, or out is NULL or size 0: out is then "" (when there is room for that), never a part. */
int ws_path(char *out, size_t size, const char *dev, const char *rest);

/* ws_path with a printf format for rest: ws_dev_pathf(p, sizeof p, dev, WS_SUB_FONTS "/%s.dat", name).
 * Same result and failure rules. */
int ws_dev_pathf(char *out, size_t size, const char *dev, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
	__attribute__((format(printf, 4, 5)))
#endif
	;

/* snprintf into out[size] that never cuts: 1 when the whole result fits; 0 otherwise, and out
 * is "" (when size > 0). For a fixed root: ws_pathf(p, sizeof p, WS_DEBUG_DIR "vsig_%02d.bin", n). */
int ws_pathf(char *out, size_t size, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
	__attribute__((format(printf, 3, 4)))
#endif
	;

#ifdef __cplusplus
}
#endif

#endif /* WS_PATHS_H */
