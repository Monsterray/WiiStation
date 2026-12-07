/* ws_paths_test.c -- src/wii/ws_paths.c (card paths that are never cut short) on the PC.
 *   clang tests/ws_paths_test.c src/wii/ws_paths.c -o .runs/ws_paths_test.exe && .runs/ws_paths_test.exe
 * Exit status = failed checks. tests/menu_engine/run.sh runs it with every build. */
#include "../src/wii/ws_paths.h"

#include <stdio.h>
#include <string.h>

static int failed;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failed++; } } while (0)

int main(void)
{
	char buf[64], tiny[4];
	size_t exact;

	/* the macros are the paths the code used before they were named once */
	CHECK(!strcmp(WS_ROOT, "sd:/wiistation/"));
	CHECK(!strcmp(WS_USB_ROOT, "usb:/wiistation/"));
	CHECK(!strcmp(WS_SD, "sd:/wiistation"));
	CHECK(!strcmp(WS_REL "savestates/", "/wiistation/savestates/"));
	CHECK(!strcmp(WS_ACH_DIR, "sd:/wiistation/achievements/"));
	CHECK(!strcmp(WS_ACH_RA, "sd:/wiistation/achievements/ra"));
	CHECK(!strcmp(WS_ACH_RA_CACHE_DIR, "sd:/wiistation/achievements/ra_cache/"));
	CHECK(!strcmp(WS_ACH_SHOTS_DIR, "sd:/wiistation/achievements/shots/"));
	CHECK(!strcmp(WS_ACH_BADGES_DIR, "sd:/wiistation/achievements/badges/"));
	CHECK(!strcmp(WS_ACH_ACCOUNT_INI, "sd:/wiistation/achievements/ra_account.ini"));
	CHECK(!strcmp(WS_DEBUGLOGS, "sd:/wiistation/debuglogs"));
	CHECK(!strcmp(WS_DEBUG_DIR, PERF_PLAY ? "sd:/wiistation/debuglogs/" : "sd:/wiistation/"));
	CHECK(!strcmp(WS_USB_ROOT WS_SUB_SETTINGS_INI, "usb:/wiistation/settings.ini"));

	/* device prefixes */
	CHECK(ws_path(buf, sizeof buf, "sd", "settings.ini") == 1 && !strcmp(buf, "sd:/wiistation/settings.ini"));
	CHECK(ws_path(buf, sizeof buf, "usb", WS_SUB_LANG "/de.lang") == 1 && !strcmp(buf, "usb:/wiistation/lang/de.lang"));
	CHECK(ws_path(buf, sizeof buf, "usb", "") == 1 && !strcmp(buf, "usb:/wiistation/"));    /* the device's root */
	CHECK(ws_path(buf, sizeof buf, "sd", NULL) == 1 && !strcmp(buf, "sd:/wiistation/"));
	memset(buf, 'x', sizeof buf);
	CHECK(ws_path(buf, sizeof buf, "", "a") == 0 && buf[0] == 0);                          /* no device */
	memset(buf, 'x', sizeof buf);
	CHECK(ws_path(buf, sizeof buf, NULL, "a") == 0 && buf[0] == 0);

	/* exact fit: the path and its NUL fill the buffer */
	exact = strlen("sd:/wiistation/players.ini") + 1;
	memset(buf, 'x', sizeof buf);
	CHECK(ws_path(buf, exact, "sd", "players.ini") == 1 && !strcmp(buf, "sd:/wiistation/players.ini"));
	/* one byte short: failure, and no part of the path is left */
	memset(buf, 'x', sizeof buf);
	CHECK(ws_path(buf, exact - 1, "sd", "players.ini") == 0);
	CHECK(buf[0] == 0);
	CHECK(buf[exact - 1] == 'x');   /* nothing written past the size given */

	/* overflow by far */
	memset(tiny, 'x', sizeof tiny);
	CHECK(ws_path(tiny, sizeof tiny, "usb", "settings.ini") == 0 && tiny[0] == 0);
	memset(tiny, 'x', sizeof tiny);
	CHECK(ws_path(tiny, 0, "sd", "a") == 0 && tiny[0] == 'x');   /* size 0: nothing touched */
	CHECK(ws_pathf(tiny, 0, "%s", "a") == 0 && tiny[0] == 'x');
	CHECK(ws_dev_pathf(tiny, 0, "sd", "%s", "a") == 0 && tiny[0] == 'x');
	CHECK(ws_path(NULL, 10, "sd", "a") == 0);

	/* ws_pathf: a fixed root and a format */
	CHECK(ws_pathf(buf, sizeof buf, WS_ROOT "vram_%02d.bin", 3) == 1 && !strcmp(buf, "sd:/wiistation/vram_03.bin"));
	exact = strlen("sd:/wiistation/vram_03.bin") + 1;
	CHECK(ws_pathf(buf, exact, WS_ROOT "vram_%02d.bin", 3) == 1);
	memset(buf, 'x', sizeof buf);
	CHECK(ws_pathf(buf, exact - 1, WS_ROOT "vram_%02d.bin", 3) == 0 && buf[0] == 0);
	CHECK(ws_pathf(buf, sizeof buf, WS_ACH_SHOTS_DIR "%s/%u.png", "s1", 7u) == 1 &&
	      !strcmp(buf, "sd:/wiistation/achievements/shots/s1/7.png"));

	/* ws_dev_pathf: a device and a formatted rest */
	CHECK(ws_dev_pathf(buf, sizeof buf, "usb", WS_SUB_FONTS "/%s.dat", "Sans") == 1 &&
	      !strcmp(buf, "usb:/wiistation/fonts/Sans.dat"));
	CHECK(ws_dev_pathf(buf, sizeof buf, "sd", WS_SUB_CONTROLLERS "/%04X_%04X.ini", 0x57eu, 0x2009u) == 1 &&
	      !strcmp(buf, "sd:/wiistation/controllers/057E_2009.ini"));
	exact = strlen("sd:/wiistation/settings/SLUS_123.45.ini") + 1;
	CHECK(ws_dev_pathf(buf, exact, "sd", WS_SUB_SETTINGS "/%s.ini", "SLUS_123.45") == 1 &&
	      !strcmp(buf, "sd:/wiistation/settings/SLUS_123.45.ini"));
	memset(buf, 'x', sizeof buf);
	CHECK(ws_dev_pathf(buf, exact - 1, "sd", WS_SUB_SETTINGS "/%s.ini", "SLUS_123.45") == 0 && buf[0] == 0);
	CHECK(buf[exact - 1] == 'x');
	memset(buf, 'x', sizeof buf);   /* the root alone does not fit */
	CHECK(ws_dev_pathf(buf, 8, "usb", "%s", "a") == 0 && buf[0] == 0);
	memset(buf, 'x', sizeof buf);   /* a long name in a font setting is never cut to another file's name */
	CHECK(ws_dev_pathf(buf, 30, "sd", WS_SUB_FONTS "/%s.dat", "AVeryLongFontName") == 0 && buf[0] == 0);
	CHECK(ws_dev_pathf(buf, sizeof buf, NULL, "%s", "a") == 0 && buf[0] == 0);

	printf("ws_paths: %d failed\n", failed);
	return failed > 255 ? 255 : failed;   /* an exit status is taken mod 256: 256 failures would pass */
}
