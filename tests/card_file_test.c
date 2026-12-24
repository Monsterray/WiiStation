/* card_file_test.c -- a memory card is written only to the file it was loaded from (src/core/sio.c and
 * src/wii/fileBrowser/fileBrowser.c with the real card writer), on real files.
 *   sh tests/menu_engine/run.sh card_file
 * SD and USB are the folders sd and usb of the scratch folder. A GameCube card is the folder cardA, and works only
 * between its init and deinit, as a mounted card does. Every card file holds one letter 131072 times. */
#include <stdarg.h>
#include "../src/core/sio.h"
#include "../src/wii/ws_file.h"
#include "../src/wii/wiiSXconfig.h"
#include "../src/wii/fileBrowser/fileBrowser-libfat.h"
#include "../src/wii/fileBrowser/fileBrowser-CARD.h"

void mcd_track_begin(void);
void mcd_track_delete(void);
extern char mcd1Written, mcd2Written;

/* ---- what the card code needs from the rest of the emulator ---- */

char CdromId[10], CdromLabel[33];
char nativeSaveDevice, memCard[2] = { MEMCARD_ENABLE, MEMCARD_ENABLE }, memCardFile[2], sioTiming;
psxRegisters psxRegs;
s8 *psxH;
u32 event_cycles[PSXINT_COUNT], next_interupt;
unsigned char SSS_PortByte(int port, unsigned char value, int *ack) { (void)port; (void)value; *ack = 0; return 0xff; }
unsigned char SSS_PortStart(int port, unsigned char addr, int *ack) { (void)port; (void)addr; *ack = 0; return 0xff; }
void ClosePlugins(void) {}
void SysMessage(char *fmt, ...) { (void)fmt; }
void SysRunGui(void) {}
int gzread(gzFile f, voidp b, unsigned n) { (void)f; (void)b; return (int)n; }
int gzwrite(gzFile f, voidpc b, unsigned n) { (void)f; (void)b; return (int)n; }
void card_watch_pause(void) {}
void card_watch_resume(void) {}

/* ---- the save devices ---- */

fileBrowser_file saveDir_libfat_Default, saveDir_libfat_USB, topLevel_CARD_SlotA, topLevel_CARD_SlotB;
static const char *root;
static int mounted;

int fileBrowser_libfat_init(fileBrowser_file *f)   { (void)f; return 1; }
int fileBrowser_libfat_deinit(fileBrowser_file *f) { (void)f; return 0; }
int fileBrowser_CARD_init(fileBrowser_file *f)     { (void)f; mounted = 1; return 0; }
int fileBrowser_CARD_deinit(fileBrowser_file *f)   { (void)f; mounted = 0; return 0; }

int fileBrowser_CARD_readFile(fileBrowser_file *f, void *b, unsigned int n)
{
	char path[600];
	int r;
	if (!mounted)
		return FILE_BROWSER_ERROR;
	snprintf(path, sizeof path, "%s/cardA%s", root, f->name);
	r = mcd_file_read(path, b);
	return r == MCD_FILE_READ ? (int)n : r == MCD_FILE_NONE ? FILE_BROWSER_ERROR_NO_FILE : FILE_BROWSER_ERROR;
}

int fileBrowser_CARD_writeFile(fileBrowser_file *f, void *b, unsigned int n)
{
	char path[600];
	if (!mounted)
		return FILE_BROWSER_ERROR;
	snprintf(path, sizeof path, "%s/cardA%s", root, f->name);
	ws_mkdirs(path);
	return ws_file_write_atomic(path, b, n) == 0 ? (int)n : FILE_BROWSER_ERROR;
}

/* ---- the test ---- */

static const char *const files[] = {
	"sd/GAMEA.mcd", "sd/GAMEB.mcd", "sd/shared1.mcd", "sd/GAMEA-2.mcd", "sd/slot2.mcd", "sd/chain/GAMEA.mcd", "sd/chain/shared1.mcd",
	"sd/chain/slot2.mcd", "usb/GAMEA.mcd", "usb/GAMEB.mcd", "usb/shared1.mcd", "usb/slot2.mcd", "cardA/GAMEA.mcd", "cardA/slot2.mcd",
};
#define FILES ((int)(sizeof files / sizeof files[0]))

static int failed, checks;
static const char *scene;

static const char *path_of(const char *file)
{
	static char path[600];
	snprintf(path, sizeof path, "%s/%s", root, file);
	return path;
}

static void put(const char *file, char v, size_t size)
{
	static char data[MCD_SIZE];
	memset(data, v, sizeof data);
	ws_mkdirs(path_of(file));
	if (ws_file_write_atomic(path_of(file), data, size) != 0) { printf("cannot write %s\n", file); exit(2); }
}

/* The letter a card file holds; '-': no file, 'n': a new blank card, '!': too short for a card, '?': anything else */
static char letter_of(const char *file)
{
	static char data[MCD_SIZE + 1];
	FILE *f = fopen(path_of(file), "rb");
	size_t n, i;
	if (!f)
		return '-';
	n = fread(data, 1, sizeof data, f);
	fclose(f);
	if (n < MCD_SIZE)
		return '!';
	if (data[0] == 'M' && data[1] == 'C')
		return 'n';
	for (i = 1; i < n && data[i] == data[0]; i++) {}
	return n == MCD_SIZE && i == n ? data[0] : '?';
}

/* Every file there is, and no other: "sd/GAMEA.mcd=x sd/slot2.mcd=n" in the order of files[] */
static void expect_files(int line, const char *want)
{
	char got[600] = "";
	int i;
	for (i = 0; i < FILES; i++) {
		char v = letter_of(files[i]);
		if (v != '-')
			snprintf(got + strlen(got), sizeof got - strlen(got), "%s%s=%c", got[0] ? " " : "", files[i], v);
	}
	checks++;
	if (strcmp(got, want)) { failed++; printf("FAIL line %d, %s:\n  got  %s\n  want %s\n", line, scene, got, want); }
}
#define FILES_ARE(want) expect_files(__LINE__, want)
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d, %s: %s\n", __LINE__, scene, #c); } } while (0)

static void settings(int device, int type1, int type2)
{
	nativeSaveDevice = (char)device;
	memCardFile[0] = (char)type1;
	memCardFile[1] = (char)type2;
}

/* A new scene: the files sd/GAMEA.mcd (a) and sd/slot2.mcd (s) only, game A, the default settings */
static void start(const char *name)
{
	int i;
	scene = name;
	for (i = 0; i < FILES; i++)
		remove(path_of(files[i]));
	put("sd/GAMEA.mcd", 'a', MCD_SIZE);
	put("sd/slot2.mcd", 's', MCD_SIZE);
	strcpy(CdromId, "GAMEA");
	settings(NATIVESAVEDEVICE_SD, MEMCARDFILE_PER_GAME, MEMCARDFILE_SHARED);
	mcd1Written = mcd2Written = 0;
}

/* The game fills the card with a letter, and the HLE BIOS saves it (psxbios.c: write()) */
static void game_saves(int mcd, char v)
{
	mcd_writer_edit_begin();
	memset(mcd == 1 ? Mcd1Data : Mcd2Data, v, MCD_SIZE);
	mcd_writer_edit_end();
	*(mcd == 1 ? &mcd1Written : &mcd2Written) = 1;
	SaveMcdByNum(mcd);
}

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	root = argv[1];
	snprintf(saveDir_libfat_Default.name, sizeof saveDir_libfat_Default.name, "%s/sd", root);
	snprintf(saveDir_libfat_USB.name, sizeof saveDir_libfat_USB.name, "%s/usb", root);

	start("no card was loaded yet");
	CHECK(!McdInserted(1) && !McdInserted(2));
	CHECK(SaveMcdByNum(1) != 1);
	mcd_save_all();
	FILES_ARE("sd/GAMEA.mcd=a sd/slot2.mcd=s");

	start("two slots, two files");
	CHECK(mcd_load_all() == MCD_MSG_LOADED && Mcd1Data[0] == 'a' && Mcd2Data[0] == 's');
	game_saves(1, 'x');
	FILES_ARE("sd/GAMEA.mcd=x sd/slot2.mcd=s");
	game_saves(2, 'y');
	CHECK(mcd_save_all() && !mcd1Written && !mcd2Written);
	FILES_ARE("sd/GAMEA.mcd=x sd/slot2.mcd=y");

	start("Save Memcards To changed in the game: SD to USB");
	put("usb/GAMEA.mcd", 'u', MCD_SIZE);
	mcd_load_all();
	settings(NATIVESAVEDEVICE_USB, MEMCARDFILE_PER_GAME, MEMCARDFILE_SHARED);
	game_saves(1, 'x');
	CHECK(mcd_save_all());
	FILES_ARE("sd/GAMEA.mcd=x sd/slot2.mcd=s usb/GAMEA.mcd=u");
	mcd1Written = 1;
	CHECK(mcd_load_all() == MCD_MSG_LOADED && Mcd1Data[0] == 'u' && !mcd1Written);   /* it counts from this load on */
	game_saves(1, 'v');
	FILES_ARE("sd/GAMEA.mcd=x sd/slot2.mcd=s usb/GAMEA.mcd=v usb/slot2.mcd=n");

	start("Save Memcards To changed in the game: SD to a GameCube card, and back");
	mcd_load_all();
	settings(NATIVESAVEDEVICE_CARDA, MEMCARDFILE_PER_GAME, MEMCARDFILE_SHARED);
	game_saves(1, 'x');
	CHECK(mcd_save_all());
	FILES_ARE("sd/GAMEA.mcd=x sd/slot2.mcd=s");
	CHECK(mcd_load_all() == MCD_MSG_NOT_FOUND);
	settings(NATIVESAVEDEVICE_SD, MEMCARDFILE_PER_GAME, MEMCARDFILE_SHARED);
	game_saves(1, 'g');
	CHECK(mcd_save_all());
	FILES_ARE("sd/GAMEA.mcd=x sd/slot2.mcd=s cardA/GAMEA.mcd=g cardA/slot2.mcd=n");

	start("Memcard Type changed in the game");
	put("sd/shared1.mcd", 'h', MCD_SIZE);
	put("sd/GAMEA-2.mcd", 'q', MCD_SIZE);
	mcd_load_all();
	settings(NATIVESAVEDEVICE_SD, MEMCARDFILE_SHARED, MEMCARDFILE_PER_GAME);
	game_saves(1, 'x');
	FormatMcd(2);
	CHECK(mcd_save_all());
	FILES_ARE("sd/GAMEA.mcd=x sd/shared1.mcd=h sd/GAMEA-2.mcd=q sd/slot2.mcd=n");
	CHECK(mcd_load_all() == MCD_MSG_LOADED && Mcd1Data[0] == 'h' && Mcd2Data[0] == 'q');

	start("another disc's serial, no load yet: a disc swap, a game that failed to start");
	put("sd/GAMEB.mcd", 'b', MCD_SIZE);
	mcd_load_all();
	strcpy(CdromId, "GAMEB");
	game_saves(1, 'x');
	CHECK(mcd_save_all());
	FILES_ARE("sd/GAMEA.mcd=x sd/GAMEB.mcd=b sd/slot2.mcd=s");
	CHECK(mcd_load_all() == MCD_MSG_LOADED && Mcd1Data[0] == 'b');

	start("no file yet: the blank card is made in the file the slot keeps");
	strcpy(CdromId, "GAMEB");
	mcd_load_all();
	FILES_ARE("sd/GAMEA.mcd=a sd/GAMEB.mcd=n sd/slot2.mcd=s");
	CHECK(McdInserted(1));
	settings(NATIVESAVEDEVICE_USB, MEMCARDFILE_SHARED, MEMCARDFILE_SHARED);
	game_saves(1, 'x');
	FILES_ARE("sd/GAMEA.mcd=a sd/GAMEB.mcd=x sd/slot2.mcd=s");

	start("an unreadable file: nothing is written, there or in the file of the new setting");
	put("usb/GAMEA.mcd", 'u', 10);
	settings(NATIVESAVEDEVICE_USB, MEMCARDFILE_PER_GAME, MEMCARDFILE_SHARED);
	CHECK(mcd_load_all() == MCD_MSG_1_UNREADABLE && !McdInserted(1) && McdInserted(2));
	settings(NATIVESAVEDEVICE_SD, MEMCARDFILE_PER_GAME, MEMCARDFILE_SHARED);
	game_saves(1, 'x');
	CHECK(!mcd_save_all() && mcd1Written);
	FILES_ARE("sd/GAMEA.mcd=a sd/slot2.mcd=s usb/GAMEA.mcd=! usb/slot2.mcd=n");
	CHECK(mcd_load_all() == MCD_MSG_LOADED && McdInserted(1));
	game_saves(1, 'x');
	FILES_ARE("sd/GAMEA.mcd=x sd/slot2.mcd=s usb/GAMEA.mcd=! usb/slot2.mcd=n");

	start("a chain: its own folder, and only what it loaded is deleted");
	put("sd/chain/shared1.mcd", 'k', MCD_SIZE);
	mcd_track_begin();
	mcd_load_all();
	settings(NATIVESAVEDEVICE_SD, MEMCARDFILE_SHARED, MEMCARDFILE_SHARED);
	game_saves(1, 'x');
	FILES_ARE("sd/GAMEA.mcd=a sd/slot2.mcd=s sd/chain/GAMEA.mcd=x sd/chain/shared1.mcd=k sd/chain/slot2.mcd=n");
	mcd_track_delete();
	FILES_ARE("sd/GAMEA.mcd=a sd/slot2.mcd=s sd/chain/shared1.mcd=k");
	game_saves(1, 'z');   /* the slot's file is gone: no card, and nothing brings it back */
	CHECK(!McdInserted(1));
	FILES_ARE("sd/GAMEA.mcd=a sd/slot2.mcd=s sd/chain/shared1.mcd=k");

	printf("card_file: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
