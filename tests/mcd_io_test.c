/* The memory card load/save sequence and its message table (src/wii/fileBrowser/fileBrowser.c:
 * mcd_load_all, mcd_save_all, mcd_message), with the device and card calls stubbed.
 *
 *     cc -std=c11 -o t tests/mcd_io_test.c src/wii/fileBrowser/fileBrowser.c && ./t
 *
 * Checks, per save device: which device's init/deinit run, in which order, on which folder, both
 * slots read or written there; what the calls return for each card outcome; when the "written"
 * flags clear; a save and its message after the setting changed; and every card message, word for word (the .lang
 * files translate them whole). Which file a card goes to: card_file_test.c. */
#include <stdio.h>
#include <string.h>
#include "../src/wii/fileBrowser/fileBrowser.h"
#include "../src/wii/fileBrowser/fileBrowser-libfat.h"
#include "../src/wii/fileBrowser/fileBrowser-CARD.h"
#include "../src/wii/wiiSXconfig.h"
#include "../src/core/mcd_writer.h"
#include "../src/wii/card_set.h"

fileBrowser_file topLevel_libfat_Default, topLevel_libfat_USB, saveDir_libfat_Default, saveDir_libfat_USB;
fileBrowser_file biosDir_libfat_Default, biosDir_libfat_USB, topLevel_CARD_SlotA, topLevel_CARD_SlotB;
char nativeSaveDevice;
char mcd1Written, mcd2Written;

static char trace[256];
static int cardResult[3];   /* what LoadMcd (MCD_FILE_*) and SaveMcd (saved or not) return for slot 1 and 2 */

static const char *dirName(fileBrowser_file *f)
{
	return f == &saveDir_libfat_Default ? "sd" : f == &saveDir_libfat_USB ? "usb"
	     : f == &topLevel_CARD_SlotA ? "cardA" : f == &topLevel_CARD_SlotB ? "cardB" : "?";
}
static void note(const char *what, fileBrowser_file *f)
{
	size_t n = strlen(trace);
	snprintf(trace + n, sizeof trace - n, "%s%s(%s)", n ? " " : "", what, dirName(f));
}

int fileBrowser_libfat_init(fileBrowser_file *f)   { note("fat_init", f); return 1; }
int fileBrowser_libfat_deinit(fileBrowser_file *f) { note("fat_deinit", f); return 0; }
int fileBrowser_CARD_init(fileBrowser_file *f)     { note("card_init", f); return 1; }
int fileBrowser_CARD_deinit(fileBrowser_file *f)   { note("card_deinit", f); return 0; }
int fileBrowser_CARD_readFile(fileBrowser_file *f, void *b, unsigned int n)    { (void)f; (void)b; (void)n; return 0; }
int fileBrowser_CARD_removeFile(fileBrowser_file *f) { (void)f; return 0; }
long long fileBrowser_CARD_fileTime(fileBrowser_file *f) { (void)f; return 0; }
int mcd_joined;
char memCardFile[2];   /* both shared: no set is asked for */
void card_set_current(card_set *set) { note("set", &saveDir_libfat_Default); set->n = 0; }
int fileBrowser_CARD_writeFile(fileBrowser_file *f, void *b, unsigned int n)   { (void)f; (void)b; (void)n; return 0; }
static const save_device *slotDevice[3];
const save_device *McdDevice(int mcd) { return slotDevice[mcd]; }
int LoadMcd(int mcd, const save_device *dev, const card_set *set)
{
	(void)set;
	slotDevice[mcd] = dev;
	note(mcd == 1 ? "load1" : "load2", dev->dir);
	return cardResult[mcd];
}
int SaveMcd(int mcd) { note(mcd == 1 ? "save1" : "save2", slotDevice[mcd]->dir); return cardResult[mcd]; }

static int failed, checks;
static void expectStr(const char *what, const char *got, const char *want)
{
	checks++;
	if ((got == NULL) != (want == NULL) || (got && strcmp(got, want))) {
		failed++;
		printf("FAIL %s:\n  got  %s%s%s\n  want %s%s%s\n", what, got ? "\"" : "", got ? got : "NULL", got ? "\"" : "",
		       want ? "\"" : "", want ? want : "NULL", want ? "\"" : "");
	}
}
static void expectInt(const char *what, int got, int want)
{
	checks++;
	if (got != want) { failed++; printf("FAIL %s: got %d, want %d\n", what, got, want); }
}

int main(void)
{
	static const struct { int dev; const char *fs, *dir, *name; } devs[] = {
		{ NATIVESAVEDEVICE_SD,    "fat",  "sd",    "SD card" },
		{ NATIVESAVEDEVICE_USB,   "fat",  "usb",   "USB device" },
		{ NATIVESAVEDEVICE_CARDA, "card", "cardA", "memcard in slot A" },
		{ NATIVESAVEDEVICE_CARDB, "card", "cardB", "memcard in slot B" },
	};
	const int devCount = sizeof devs / sizeof devs[0];
	char want[256], what[96];

	/* No card was loaded yet: no device is touched, and there is none to name */
	expectInt("save before a load", mcd_save_all(), 1);
	mcd1Written = 1;
	expectInt("save before a load, written", mcd_save_all(), 0);
	expectStr("save before a load", trace, "");
	expectStr("message before a load", mcd_message(MCD_MSG_SAVED), NULL);

	for (int i = 0; i < devCount; i++) {
		const char *fs = devs[i].fs, *d = devs[i].dir;
		nativeSaveDevice = (char)devs[i].dev;

		/* load: init, slot 1, slot 2, deinit, all on this device; a card that could not be read is what the
		 * player hears of, whatever the other one did, and it is never "no saves found" */
		enum { R = MCD_FILE_READ, N = MCD_FILE_NONE, U = MCD_FILE_UNREADABLE };
		static const struct { int r1, r2, msg; } loads[] = {
			{ R, R, MCD_MSG_LOADED }, { R, N, MCD_MSG_LOADED }, { N, R, MCD_MSG_LOADED }, { N, N, MCD_MSG_NOT_FOUND },
			{ U, R, MCD_MSG_1_UNREADABLE }, { U, N, MCD_MSG_1_UNREADABLE },
			{ R, U, MCD_MSG_2_UNREADABLE }, { N, U, MCD_MSG_2_UNREADABLE }, { U, U, MCD_MSG_BOTH_UNREADABLE },
		};
		for (unsigned r = 0; r < sizeof loads / sizeof loads[0]; r++) {
			cardResult[1] = loads[r].r1; cardResult[2] = loads[r].r2;
			trace[0] = '\0';
			snprintf(what, sizeof what, "%s load, results %d+%d", d, cardResult[1], cardResult[2]);
			expectInt(what, mcd_load_all(), loads[r].msg);
			snprintf(want, sizeof want, "%s_init(%s) load1(%s) load2(%s) %s_deinit(%s)", fs, d, d, d, fs, d);
			expectStr(what, trace, want);
		}

		/* the setting changes to the next device: saves and messages stay with the cards' own */
		nativeSaveDevice = (char)devs[(i + 1) % devCount].dev;

		/* save: ok when every written card was saved; a card's flag clears when that card was */
		static const struct { char w1, w2; int r1, r2, ok; } saves[] = {
			{ 1, 0, 1, 0, 1 },   /* slot 1 written and saved; slot 2 not written */
			{ 1, 1, 1, 1, 1 },
			{ 1, 1, 1, 0, 0 },   /* one of two failed */
			{ 1, 0, 0, 0, 0 },
			{ 1, 0, 0, 1, 0 },   /* the written card failed: the other one's save does not make up for it */
			{ 0, 1, 1, 0, 0 },
			{ 0, 1, 0, 1, 1 },   /* only a card nobody wrote to failed */
			{ 0, 0, 0, 0, 1 },   /* nothing written (the callers do not save then) */
		};
		for (unsigned s = 0; s < sizeof saves / sizeof saves[0]; s++) {
			mcd1Written = saves[s].w1; mcd2Written = saves[s].w2;
			cardResult[1] = saves[s].r1; cardResult[2] = saves[s].r2;
			trace[0] = '\0';
			snprintf(what, sizeof what, "%s save, written %d+%d, saved %d+%d", d, saves[s].w1, saves[s].w2, saves[s].r1, saves[s].r2);
			expectInt(what, mcd_save_all(), saves[s].ok);
			expectInt(what, mcd1Written, saves[s].w1 && !saves[s].r1);
			expectInt(what, mcd2Written, saves[s].w2 && !saves[s].r2);
			snprintf(want, sizeof want, "%s_init(%s) save1(%s) save2(%s) %s_deinit(%s)", fs, d, d, d, fs, d);
			expectStr(what, trace, want);
		}

		/* the messages, word for word */
		const char *n = devs[i].name;
		snprintf(want, sizeof want, "Loaded save from %s", n);          expectStr("loaded", mcd_message(MCD_MSG_LOADED), want);
		snprintf(want, sizeof want, "No saves found on %s", n);         expectStr("not found", mcd_message(MCD_MSG_NOT_FOUND), want);
		snprintf(want, sizeof want, "Saved game to %s", n);             expectStr("saved", mcd_message(MCD_MSG_SAVED), want);
		snprintf(want, sizeof want, "Automatically saved to %s", n);    expectStr("autosaved", mcd_message(MCD_MSG_AUTOSAVED), want);
		snprintf(want, sizeof want, "Found & loaded save from %s\n", n); expectStr("found", mcd_message(MCD_MSG_FOUND), want);
		expectStr("card 1", mcd_message(MCD_MSG_1_UNREADABLE), "Memory card 1 could not be read. Saves to it are off.");
		expectStr("card 2", mcd_message(MCD_MSG_2_UNREADABLE), "Memory card 2 could not be read. Saves to it are off.");
		expectStr("both", mcd_message(MCD_MSG_BOTH_UNREADABLE), "The memory cards could not be read. Saves to them are off.");
	}

	expectStr("bad message", mcd_message(MCD_MSG_COUNT), NULL);
	expectStr("negative message", mcd_message(-1), NULL);

	/* A value past the list loads from SD, and says so */
	nativeSaveDevice = 7;
	cardResult[1] = cardResult[2] = 0;
	trace[0] = '\0';
	mcd_load_all();
	expectStr("unknown device", trace, "fat_init(sd) load1(sd) load2(sd) fat_deinit(sd)");
	expectStr("unknown device", mcd_message(MCD_MSG_LOADED), "Loaded save from SD card");

	printf("mcd_io: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
