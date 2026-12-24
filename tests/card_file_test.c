/* card_file_test.c -- a memory card is written only to the file it was loaded from (src/core/sio.c and
 * src/wii/fileBrowser/fileBrowser.c with the real card writer), on real files.
 *   sh tests/menu_engine/run.sh card_file
 * SD and USB are the folders sd and usb of the scratch folder. A GameCube card is the folder cardA, and works only
 * between its init and deinit, as a mounted card does. A card file holds one letter 131072 times, or, for the cards that
 * the discs of one game used to have each (joined_cards), a real directory with saves. */
#include <stdarg.h>
#include "../src/core/sio.h"
#ifdef _WIN32
#include <sys/utime.h>
#define utimbuf _utimbuf
#define utime _utime
#else
#include <utime.h>
#endif
#include <sys/stat.h>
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

/* The GameCube card stops taking changes after this many (-1: never): a card pulled out, or a power cut */
static int changes_left = -1;
static int change_fails(void) { return changes_left == 0 || (changes_left > 0 && changes_left-- == 0); }

/* The discs of the loaded game (disc_change.cpp, tested in disc_serial_test.c); none: a game on one disc */
static card_set discs;
void card_set_current(card_set *set) { *set = discs; }

int fileBrowser_CARD_removeFile(fileBrowser_file *f)
{
	char path[600];
	snprintf(path, sizeof path, "%s/cardA%s", root, f->name);
	return !mounted || change_fails() ? FILE_BROWSER_ERROR : remove(path);
}

long long fileBrowser_CARD_fileTime(fileBrowser_file *f)
{
	char path[600];
	struct stat st;
	snprintf(path, sizeof path, "%s/cardA%s", root, f->name);
	return stat(path, &st) ? 0 : (long long)st.st_mtime;
}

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
	if (!mounted || change_fails())
		return FILE_BROWSER_ERROR;
	if (strlen(f->name) > 32) { printf("a name too long for a GameCube card: %s\n", f->name); exit(2); }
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

/* ---- the card files of a game's discs become one ---- */

#define T0 1700000000L   /* a set clock */

/* A card with saves: "A=x B=yy" is save A, one block of x, and save B, two blocks of y; blocks are given from the
 * highest one down, so a chain never lies in the order of the directory. */
static void build(char *card, const char *saves)
{
	int b, at = 15, i;
	memset(card, 0, MCD_SIZE);
	card[0] = 'M'; card[1] = 'C'; card[127] = 0x0E;
	for (b = 1; b < 16; b++)
		card[b * 128] = card[b * 128 + 127] = (char)0xA0;
	while (*saves) {
		const char *v = strchr(saves, '=') + 1;
		const int n = (int)strcspn(v, " ");
		for (i = 0; i < n; i++, at--) {
			char *e = card + at * 128;
			int x = 0, next = i + 1 < n ? at - 2 : 0xFFFF;
			e[0] = (char)(!i ? 0x51 : i + 1 < n ? 0x52 : 0x53);
			if (!i) {
				e[5] = (char)(n * 0x20);
				if (n > 7) { e[5] = (char)(n * 0x20 & 0xFF); e[6] = 1; }
				memcpy(e + 10, "BASLUS-00001", 12);
				e[22] = *saves;
			}
			e[8] = (char)next; e[9] = (char)(next >> 8);
			for (b = 0; b < 127; b++) x ^= e[b];
			e[127] = (char)x;
			memset(card + at * 8192, v[i], 8192);
		}
		saves = v + n + (v[n] == ' ');
	}
}

/* The saves of a card, in the order of their names; "?" for a directory that is not sound */
static void describe(const char *card, char *out)
{
	int c, b;
	char *o = out;
	for (c = 'A'; c <= 'Z'; c++)
		for (b = 1; b < 16; b++) {
			const unsigned char *e = (const unsigned char *)card + b * 128;
			int at = b, x = 0, i;
			if (e[0] != 0x51 || e[22] != c)
				continue;
			for (i = 0; i < 127; i++) x ^= e[i];
			if (x != e[127]) { strcpy(out, "?"); return; }
			o += sprintf(o, "%s%c=", o == out ? "" : " ", c);
			for (;;) {
				const unsigned char *t = (const unsigned char *)card + at * 128;
				*o++ = card[at * 8192 + 5000];
				if (t[9] == 0xFF) break;
				at = (t[8] | t[9] << 8) + 1;
				if (at > 15) { strcpy(out, "?"); return; }
			}
			*o = 0;
		}
	if (o == out)
		strcpy(out, "empty");
}

static const char *const disc_files[] = { "SLUS00001", "SLUS00001-old1", "SLUS00001-old2", "SLUS00077", "SLUS00077-old1", "SLUS00077-old2", "SLUS00078",
	"SLUS00078-old1", "SLUS00001-2", "SLUS00077-2", "SLUS00077-2-old1" };
#define DISC_FILES ((int)(sizeof disc_files / sizeof disc_files[0]))
static const char *place;   /* "sd", "cardA" or "sd/chain" */

static const char *disc_file(int i)
{
	static char f[80];
	snprintf(f, sizeof f, "%s/%s.mcd", place, disc_files[i]);
	return f;
}

/* "1:A=x 77:B=y 77-old1:B=y": every card file of the game (the 5 zeros and SLUS left out) */
static const char *all_files(void)
{
	static char out[900];
	static char card[MCD_SIZE];
	int i;
	out[0] = 0;
	for (i = 0; i < DISC_FILES; i++) {
		char text[100];
		FILE *f = fopen(path_of(disc_file(i)), "rb");
		if (!f) continue;
		if (fread(card, 1, MCD_SIZE, f) == MCD_SIZE) describe(card, text); else strcpy(text, "short");
		fclose(f);
		snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s:%s", out[0] ? " " : "", disc_files[i] + strspn(disc_files[i], "SLU0"), text);
	}
	return out;
}

static void disc_card(const char *name, const char *saves, long mtime)
{
	static char card[MCD_SIZE];
	char f[80];
	struct utimbuf t;
	snprintf(f, sizeof f, "%s/SLUS000%s.mcd", place, name);
	build(card, saves);
	put(f, 0, 1);
	if (ws_file_write_atomic(path_of(f), card, MCD_SIZE)) exit(2);
	t.actime = t.modtime = mtime;
	utime(path_of(f), &t);
}

/* No card files; a game of discs SLUS00001, 77 and 78, the one of serial id in the drive */
static void set_start(const char *name, const char *where, const char *id)
{
	int i;
	start(name);
	place = where;
	for (i = 0; i < DISC_FILES; i++)
		remove(path_of(disc_file(i)));
	discs.n = 3;
	strcpy(discs.serial[0], "SLUS00001"); strcpy(discs.serial[1], "SLUS00077"); strcpy(discs.serial[2], "SLUS00078");
	strcpy(CdromId, id);
	if (!strcmp(where, "cardA"))
		settings(NATIVESAVEDEVICE_CARDA, MEMCARDFILE_PER_GAME, MEMCARDFILE_SHARED);
}

static void expect_set(int line, const char *slot, const char *all, int joined)
{
	char got[100];
	describe(Mcd1Data, got);
	checks++;
	if (strcmp(got, slot) || strcmp(all_files(), all) || mcd_joined != joined) {
		failed++;
		printf("FAIL line %d, %s:\n  slot %s, want %s\n  got  %s\n  want %s\n  joined %d, want %d\n", line, scene, got, slot, all_files(), all, mcd_joined, joined);
	}
}
#define SET_IS(slot, all, joined) expect_set(__LINE__, slot, all, joined)

static void joined_cards(void)
{
	static char late_wins[900];
	int cut;

	set_start("no old cards: every disc has disc 1's card", "sd", "SLUS00077");
	disc_card("01", "A=x", T0);
	CHECK(mcd_load_all() == MCD_MSG_LOADED);
	SET_IS("A=x", "1:A=x", 0);
	strcpy(CdromId, "SLUS00078");
	mcd_load_all();
	SET_IS("A=x", "1:A=x", 0);

	set_start("no card at all: the new one is disc 1's", "sd", "SLUS00077");
	mcd_load_all();
	SET_IS("empty", "1:empty", 0);

	set_start("only disc 2 has a card", "sd", "SLUS00001");
	disc_card("77", "A=x B=yy", T0);
	CHECK(mcd_load_all() == MCD_MSG_LOADED);
	SET_IS("A=x B=yy", "1:A=x B=yy 77-old1:A=x B=yy", MCD_JOINED_FILES);
	mcd_load_all();   /* once */
	SET_IS("A=x B=yy", "1:A=x B=yy 77-old1:A=x B=yy", 0);

	set_start("disc 2 went on: more saves, an unset clock", "sd", "SLUS00077");
	disc_card("01", "A=x", 1000);
	disc_card("77", "A=x B=yy", 500);
	mcd_load_all();
	SET_IS("A=x B=yy", "1:A=x B=yy 1-old1:A=x 77-old1:A=x B=yy", MCD_JOINED_FILES);

	set_start("disc 2's card is the older part, and disc 3's is empty: disc 1's file is not written", "sd", "SLUS00077");
	disc_card("01", "A=x B=y", T0);
	disc_card("77", "A=x", T0 + 100);
	disc_card("78", "", T0 + 200);
	mcd_load_all();
	SET_IS("A=x B=y", "1:A=x B=y 77-old1:A=x 78-old1:empty", MCD_JOINED_FILES);

	set_start("each has saves the other lacks: all of them", "sd", "SLUS00001");
	disc_card("01", "A=x C=zzz", T0);
	disc_card("77", "A=x B=yy", T0 + 100);
	disc_card("78", "D=w", T0 + 50);
	mcd_load_all();
	SET_IS("A=x B=yy C=zzz D=w", "1:A=x B=yy C=zzz D=w 1-old1:A=x C=zzz 77-old1:A=x B=yy 78-old1:D=w", MCD_JOINED_FILES);

	set_start("one save, three versions: the latest, whatever the order", "sd", "SLUS00001");
	disc_card("01", "A=p", T0);
	disc_card("77", "A=qq", T0 + 300);
	disc_card("78", "A=r", T0 + 200);
	mcd_load_all();
	SET_IS("A=qq", "1:A=qq 1-old1:A=p 77-old1:A=qq 78-old1:A=r", MCD_JOINED_FILES);

	set_start("two versions and no clock to tell: disc 2 keeps its card, disc 1 too", "sd", "SLUS00077");
	disc_card("01", "A=p", T0);
	disc_card("77", "A=q", 1000);
	mcd_load_all();
	SET_IS("A=q", "1:A=p 77:A=q", MCD_JOINED_APART);
	game_saves(1, 'z');
	CHECK(letter_of("sd/SLUS00077.mcd") == 'z');
	disc_card("77", "A=q", T0 + 1);   /* closer than FAT can tell */
	strcpy(CdromId, "SLUS00001");
	mcd_load_all();
	SET_IS("A=p", "1:A=p 77:A=q", 0);

	set_start("more than 15 blocks: apart, but disc 3's one block fits", "sd", "SLUS00077");
	disc_card("01", "A=pppppppp", T0);
	disc_card("77", "B=qqqqqqqq", T0 + 100);
	disc_card("78", "C=r", T0 + 100);
	mcd_load_all();
	SET_IS("B=qqqqqqqq", "1:A=pppppppp C=r 1-old1:A=pppppppp 77:B=qqqqqqqq 78-old1:C=r", MCD_JOINED_FILES | MCD_JOINED_APART);

	set_start("a full card and a newer version of one save in it", "sd", "SLUS00001");
	disc_card("01", "A=pppppppp B=qqqqqqq", T0);
	disc_card("77", "B=rrrrrrr", T0 + 100);
	mcd_load_all();
	SET_IS("A=pppppppp B=rrrrrrr", "1:A=pppppppp B=rrrrrrr 1-old1:A=pppppppp B=qqqqqqq 77-old1:B=rrrrrrr", MCD_JOINED_FILES);

	set_start("disc 2's file is damaged: it is left alone", "sd", "SLUS00001");
	disc_card("01", "A=x", T0);
	put("sd/SLUS00077.mcd", 'u', 10);
	mcd_load_all();
	SET_IS("A=x", "1:A=x 77:short", 0);

	set_start("disc 1's file cannot be read: no card, and nothing is changed", "sd", "SLUS00077");
	put("sd/SLUS00001.mcd", 'u', 10);
	disc_card("77", "A=x", T0);
	CHECK(mcd_load_all() == MCD_MSG_1_UNREADABLE && !McdInserted(1));
	CHECK(!strcmp(all_files(), "1:short 77:A=x"));

	set_start("an old copy of that name is never overwritten", "sd", "SLUS00001");
	disc_card("77", "A=x", T0);
	disc_card("77-old1", "Z=z", T0);
	mcd_load_all();
	SET_IS("A=x", "1:A=x 77-old1:Z=z 77-old2:A=x", MCD_JOINED_FILES);

	set_start("card 2 per game too; card 1 shared stays shared", "sd", "SLUS00078");
	settings(NATIVESAVEDEVICE_SD, MEMCARDFILE_SHARED, MEMCARDFILE_PER_GAME);
	disc_card("77", "A=x", T0);
	disc_card("77-2", "B=y", T0);
	mcd_load_all();
	CHECK(!strcmp(all_files(), "77:A=x 1-2:B=y 77-2-old1:B=y"));
	FILES_ARE("sd/GAMEA.mcd=a sd/shared1.mcd=n sd/slot2.mcd=s");

	set_start("a chain: joined in its folder, and all of it deleted", "sd/chain", "SLUS00077");
	disc_card("01", "A=x", T0);
	disc_card("77", "B=y", T0);
	mcd_track_begin();
	mcd_load_all();
	SET_IS("A=x B=y", "1:A=x B=y 1-old1:A=x 77-old1:B=y", MCD_JOINED_FILES);
	mcd_track_delete();
	CHECK(!strcmp(all_files(), ""));

	/* The device stops at each step of the way, then works again. The steps: a copy of each old file, the card, the
	 * two removals. No save is ever without a file, and the end is the same as without the cut. */
	for (cut = 0; cut <= 7; cut++) {
		char at_cut[900];
		set_start("cut off at each step", "cardA", "SLUS00078");
		disc_card("01", "A=p", T0);
		disc_card("77", "A=q B=y", T0 + 300);
		disc_card("78", "A=r C=z", T0 + 200);
		changes_left = cut;
		mcd_load_all();
		changes_left = -1;
		strcpy(at_cut, all_files());
		CHECK(strstr(at_cut, "A=p") && strstr(at_cut, "A=q B=y") && strstr(at_cut, "A=r C=z"));
		CHECK(strstr(at_cut, "1:A=p") == at_cut || !strncmp(at_cut, "1:A=q B=y C=z", 13));   /* the game's card: before or after, whole */
		mcd_load_all();
		describe(Mcd1Data, at_cut);
		CHECK(!strcmp(at_cut, "A=q B=y C=z"));
		if (cut == 0)
			strcpy(late_wins, all_files());
		CHECK(!strcmp(all_files(), late_wins));
	}
	CHECK(!strcmp(late_wins, "1:A=q B=y C=z 1-old1:A=p 77-old1:A=q B=y 78-old1:A=r C=z"));
	discs.n = 0;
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

	joined_cards();
	printf("card_file: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
