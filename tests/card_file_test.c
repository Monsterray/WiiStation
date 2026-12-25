/* card_file_test.c -- a memory card is written only to the file it was loaded from (src/core/sio.c and
 * src/wii/fileBrowser/fileBrowser.c with the real card writer), on real files.
 *   sh tests/menu_engine/run.sh card_file
 * SD and USB are the folders sd and usb of the scratch folder. A GameCube card is the folder cardA, and works only
 * between its init and deinit, as a mounted card does. A card file holds one letter 131072 times, or, for the cards that
 * the discs of one game used to have each (joined_cards), a real directory with saves. */
#undef fopen    /* the card code's own calls of these three are disk_* below (menu_engine/run.sh) */
#undef rename
#undef remove
#include <stdarg.h>
#include "../src/core/sio.h"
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

/* SD and USB, as the card code sees them. A power cut: after changes_left changes (-1: never) every call fails, and a
 * file that was being written is there with a part of its bytes. A device that is full. A file that cannot be renamed
 * or removed (locked). A device that gives back other bytes than were written (bad_media). */
static int changes_left = -1, bad_media, full;
static const char *locked;

static int change_fails(const char *path)
{
	if (changes_left == 0 || (locked && strlen(path) >= strlen(locked) && !strcmp(path + strlen(path) - strlen(locked), locked)))
		return 1;
	if (changes_left > 0)
		changes_left--;
	return 0;
}

FILE *disk_fopen(const char *path, const char *mode)
{
	const size_t n = strlen(path);
	FILE *f;
	if (changes_left == 0)
		return NULL;
	if (mode[0] == 'r') {
		if (bad_media && n > 4 && !strcmp(path + n - 4, ".tmp") && (f = fopen(path, "r+b"))) {
			fseek(f, 9000, SEEK_SET);
			fputc(0x5C, f);
			fclose(f);
		}
		return fopen(path, mode);
	}
	if (full)
		return NULL;
	if (changes_left == 1) {
		if ((f = fopen(path, mode))) {
			fwrite("MC of a card that was never whole", 1, 33, f);
			fclose(f);
		}
		changes_left = 0;
		return NULL;
	}
	if (changes_left > 0)
		changes_left--;
	return fopen(path, mode);
}
int disk_rename(const char *from, const char *to) { return change_fails(from) ? -1 : rename(from, to); }
int disk_remove(const char *path)                 { return change_fails(path) ? -1 : remove(path); }

/* The discs of the loaded game (disc_change.cpp, tested in disc_serial_test.c); none: a game on one disc */
static card_set discs;
void card_set_current(card_set *set) { *set = discs; }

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

/* A card with saves: "A=x B=yy" is save A, one block of x, and save B, two blocks of y; blocks are given from the
 * highest one down, so a chain never lies in the order of the directory. */
static void build(char *card, const char *saves)
{
	int b, at = 15, i;
	memset(card, 0, MCD_SIZE);
	card[0] = 'M'; card[1] = 'C'; card[127] = 0x0E;
	for (b = 1; b < 16; b++)   /* free: never used (A0h), or a deleted save's first, middle or last block */
		card[b * 128] = card[b * 128 + 127] = (char)(0xA0 + b % 4);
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
			for (i = 0; ; i++) {
				const unsigned char *t = (const unsigned char *)card + at * 128;
				*o++ = card[at * 8192 + 5000];
				if (t[9] == 0xFF) break;
				at = (t[8] | t[9] << 8) + 1;
				if (at > 15 || i > 15) { strcpy(out, "?"); return; }
			}
			*o = 0;
		}
	if (o == out)
		strcpy(out, "empty");
}

static const char *const disc_files[] = { "SLUS00001.mcd", "SLUS00001-old1.mcd", "SLUS00001-old2.mcd", "SLUS00001.mcd.tmp", "SLUS00077.mcd",
	"SLUS00077-old1.mcd", "SLUS00077-old2.mcd", "SLUS00077.mcd.tmp", "SLUS00078.mcd", "SLUS00078-old1.mcd", "SLUS00001-2.mcd", "SLUS00077-2.mcd",
	"SLUS00077-2-old1.mcd", "SLUS00001-2-old1.mcd" };
#define DISC_FILES ((int)(sizeof disc_files / sizeof disc_files[0]))
static const char *const link_files[] = { "SLUS00001.set", "SLUS00077.set", "SLUS00078.set" };
static const char *place;   /* "sd", "cardA" or "sd/chain" */

static const char *disc_file(int i)
{
	static char f[80];
	snprintf(f, sizeof f, "%s/%s", place, disc_files[i]);
	return f;
}

/* "1:A=x 77:B=y 77-old1:B=y": every card file of the game (the 5 zeros, SLUS and .mcd left out) */
static const char *all_files(void)
{
	static char out[900];
	static char card[MCD_SIZE];
	int i;
	out[0] = 0;
	for (i = 0; i < DISC_FILES; i++) {
		char text[100];
		const char *name = disc_files[i] + strspn(disc_files[i], "SLU0");
		FILE *f = fopen(path_of(disc_file(i)), "rb");
		if (!f) continue;
		if (fread(card, 1, MCD_SIZE, f) == MCD_SIZE) describe(card, text); else strcpy(text, "short");
		fclose(f);
		snprintf(out + strlen(out), sizeof out - strlen(out), "%s%.*s%s:%s", out[0] ? " " : "", (int)strcspn(name, "."), name,
		         strstr(name, ".tmp") ? ".tmp" : "", text);
	}
	return out;
}

/* The discs whose link file names disc 1's card: "77 78" */
static const char *links(void)
{
	static char out[40];
	char f[80], line[20];
	int i;
	out[0] = 0;
	for (i = 0; i < 3; i++) {
		FILE *l;
		snprintf(f, sizeof f, "%s/%s", place, link_files[i]);
		if (!(l = fopen(path_of(f), "rb"))) continue;
		if (fgets(line, sizeof line, l) && !strncmp(line, "SLUS00001", 9))
			snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s", out[0] ? " " : "", i == 0 ? "1" : i == 1 ? "77" : "78");
		fclose(l);
	}
	return out;
}

static void disc_card(const char *name, const char *saves)
{
	static char card[MCD_SIZE];
	char f[80];
	snprintf(f, sizeof f, "%s/SLUS000%s.mcd", place, name);
	build(card, saves);
	ws_mkdirs(path_of(f));
	if (ws_file_write_atomic(path_of(f), card, MCD_SIZE)) exit(2);
}

/* The game saves, or deletes: the card in the slot now holds these saves */
static void game_has(const char *saves)
{
	mcd_writer_edit_begin();
	build(Mcd1Data, saves);
	mcd_writer_edit_end();
	mcd1Written = 1;
	SaveMcdByNum(1);
}

/* What the names show with the disc of serial id in the drive: all three discs, or no disc 1 (gone, renamed, damaged) */
static void find_discs(const char *id, int found)
{
	memset(&discs, 0, sizeof discs);
	discs.several = 1;
	strcpy(CdromId, id);
	if (!found)
		return;
	discs.n = 3;
	strcpy(discs.serial[0], "SLUS00001"); strcpy(discs.serial[1], "SLUS00077"); strcpy(discs.serial[2], "SLUS00078");
}

/* No card files; a game of discs SLUS00001, 77 and 78, the one of serial id in the drive */
static void set_start(const char *name, const char *where, const char *id)
{
	char f[80];
	int i;
	start(name);
	place = where;
	for (i = 0; i < DISC_FILES; i++)
		remove(path_of(disc_file(i)));
	for (i = 0; i < 3; i++) {
		snprintf(f, sizeof f, "%s/%s", place, link_files[i]);
		remove(path_of(f));
	}
	find_discs(id, 1);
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

static unsigned char sio_byte(unsigned char v) { sioWrite8(v); return sioRead8(); }

/* One sector of the card in port 1 or 2 through the SIO, as the real BIOS and the games' own card code do it: written
 * with the byte v, or read. Returns the first byte read. */
static unsigned char sio_card(int mcd, int write, int sector, unsigned char v)
{
	const unsigned char head[] = { 0x81, write ? 0x57 : 0x52, 0, 0, (unsigned char)(sector >> 8), (unsigned char)sector };
	unsigned char got = 0;
	int i;
	sioWriteCtrl16((unsigned short)(mcd == 1 ? 0x0002 : 0x2002));
	for (i = 0; i < 6; i++)
		sio_byte(head[i]);
	for (i = 0; i < 134; i++) {   /* a read's data comes after 5Ch 5Dh and the address */
		unsigned char r = sio_byte(v);
		if (i == 4) got = r;
	}
	sioWriteCtrl16(0);
	return got;
}

static void reads_and_writes(void)
{
	int mcd;
	start("a card that is read is not a card to save; one that is written is");
	mcd_load_all();
	for (mcd = 1; mcd <= 2; mcd++) {
		char *written = mcd == 1 ? &mcd1Written : &mcd2Written, *data = mcd == 1 ? Mcd1Data : Mcd2Data;
		CHECK(sio_card(mcd, 0, 70, 0) == (mcd == 1 ? 'a' : 's') && !mcd1Written && !mcd2Written);
		sio_card(mcd, 1, 70, 'w');
		CHECK(*written && data[70 * 128] == 'w' && data[70 * 128 + 127] == 'w' && data[71 * 128] != 'w' && data[70 * 128 - 1] != 'w');
		CHECK(mcd_save_all() && !*written);
	}
	FILES_ARE("sd/GAMEA.mcd=? sd/slot2.mcd=?");   /* the one sector is in the files */
}

static void joined_cards(void)
{
	set_start("no old cards: every disc has disc 1's card", "sd", "SLUS00077");
	disc_card("01", "A=x");
	CHECK(mcd_load_all() == MCD_MSG_LOADED);
	SET_IS("A=x", "1:A=x", 0);
	CHECK(!mcd_join_message() && !strcmp(links(), "77 78"));
	strcpy(CdromId, "SLUS00078");
	mcd_load_all();
	SET_IS("A=x", "1:A=x", 0);

	set_start("no card at all: the new one is disc 1's", "sd", "SLUS00077");
	mcd_load_all();
	SET_IS("empty", "1:empty", 0);

	set_start("only disc 2 has a card: it is the game's card from now on", "sd", "SLUS00001");
	disc_card("77", "A=x B=yy");
	CHECK(mcd_load_all() == MCD_MSG_LOADED);
	SET_IS("A=x B=yy", "1:A=x B=yy", MCD_JOINED_FILES);
	CHECK(!strcmp(mcd_join_message(), "Memory cards of the discs joined"));
	mcd_load_all();   /* once */
	SET_IS("A=x B=yy", "1:A=x B=yy", 0);

	set_start("disc 1 was only started: its blank card gets disc 2's saves", "sd", "SLUS00001");
	disc_card("01", "");
	disc_card("77", "A=x B=yy");
	mcd_load_all();
	SET_IS("A=x B=yy", "1:A=x B=yy 1-old1:empty 77-old1:A=x B=yy", MCD_JOINED_FILES);

	set_start("disc 2's card is a part, and disc 3's is empty: disc 1's file is not written", "sd", "SLUS00077");
	disc_card("01", "A=x B=y");
	disc_card("77", "A=x");
	disc_card("78", "");
	mcd_load_all();
	SET_IS("A=x B=y", "1:A=x B=y 77-old1:A=x 78-old1:empty", MCD_JOINED_FILES);

	set_start("each has saves the other lacks: all of them, and a save deleted later stays deleted", "sd", "SLUS00001");
	disc_card("01", "A=x C=zzz");
	disc_card("77", "A=x B=yy");
	disc_card("78", "D=w");
	mcd_load_all();
	SET_IS("A=x B=yy C=zzz D=w", "1:A=x B=yy C=zzz D=w 1-old1:A=x C=zzz 1-old2:A=x B=yy C=zzz 77-old1:A=x B=yy 78-old1:D=w", MCD_JOINED_FILES);
	game_has("A=x C=zzz");
	strcpy(CdromId, "SLUS00077");
	mcd_load_all();
	SET_IS("A=x C=zzz", "1:A=x C=zzz 1-old1:A=x C=zzz 1-old2:A=x B=yy C=zzz 77-old1:A=x B=yy 78-old1:D=w", 0);

	set_start("one save in two versions: each disc keeps its card, and saves to it", "sd", "SLUS00077");
	disc_card("01", "A=p");
	disc_card("77", "A=qq B=y");
	mcd_load_all();
	SET_IS("A=qq B=y", "1:A=p 77:A=qq B=y", MCD_JOINED_APART);
	CHECK(!strcmp(mcd_join_message(), "This disc keeps its own memory card"));
	game_has("A=rr B=y");
	strcpy(CdromId, "SLUS00001");   /* disc 2 was played, and its file written, last: that decides nothing */
	mcd_load_all();
	SET_IS("A=p", "1:A=p 77:A=rr B=y", MCD_JOINED_OTHER_APART);
	CHECK(!strcmp(mcd_join_message(), "Another disc keeps its own card"));
	game_has("A=s");
	strcpy(CdromId, "SLUS00078");
	mcd_load_all();
	SET_IS("A=s", "1:A=s 77:A=rr B=y", MCD_JOINED_OTHER_APART);
	find_discs("SLUS00077", 0);   /* and without disc 1 */
	mcd_load_all();
	SET_IS("A=rr B=y", "1:A=s 77:A=rr B=y", MCD_JOINED_APART);

	set_start("more than 15 blocks: apart, but disc 3's one block fits", "sd", "SLUS00077");
	disc_card("01", "A=pppppppp");
	disc_card("77", "B=qqqqqqqq");
	disc_card("78", "C=r");
	mcd_load_all();
	SET_IS("B=qqqqqqqq", "1:A=pppppppp C=r 1-old1:A=pppppppp 77:B=qqqqqqqq 78-old1:C=r", MCD_JOINED_FILES | MCD_JOINED_APART);
	CHECK(!strcmp(mcd_join_message(), "Cards joined, except for this disc"));
	strcpy(CdromId, "SLUS00001");
	disc_card("78", "D=s");
	mcd_load_all();
	CHECK(!strcmp(mcd_join_message(), "Cards joined, except for one disc"));

	set_start("exactly 15 blocks fit", "sd", "SLUS00001");
	disc_card("01", "A=pppppppp");
	disc_card("77", "B=qqqqqqq");
	mcd_load_all();
	SET_IS("A=pppppppp B=qqqqqqq", "1:A=pppppppp B=qqqqqqq 1-old1:A=pppppppp 77-old1:B=qqqqqqq", MCD_JOINED_FILES);

	set_start("disc 2's file is damaged: it is left alone", "sd", "SLUS00001");
	disc_card("01", "A=x");
	put("sd/SLUS00077.mcd", 'u', 10);
	mcd_load_all();
	SET_IS("A=x", "1:A=x 77:short", MCD_JOINED_OTHER_APART);

	{	/* a chain of blocks that loops, one that leaves the card, and a block of no save */
		static const struct { const char *name; int at, v; } broken[] = { { "a loop", 14 * 128 + 8, 14 }, { "a chain off the card", 14 * 128 + 8, 40 }, { "a lost block", 3 * 128, 0x52 } };
		static char card[MCD_SIZE];
		int i, alone;
		for (i = 0; i < 3; i++)
			for (alone = 0; alone < 2; alone++) {
				set_start(broken[i].name, "sd", "SLUS00001");
				if (!alone) disc_card("01", "A=x");
				build(card, "B=yyy");
				card[broken[i].at] = (char)broken[i].v;
				if (ws_file_write_atomic(path_of("sd/SLUS00077.mcd"), card, MCD_SIZE)) exit(2);
				mcd_load_all();
				CHECK(mcd_joined == MCD_JOINED_OTHER_APART && letter_of("sd/SLUS00077-old1.mcd") == '-' && letter_of("sd/SLUS00077.mcd") == 'n');
				CHECK(!strncmp(all_files(), alone ? "1:empty 77:" : "1:A=x 77:", alone ? 11 : 9));
			}
	}

	set_start("disc 1's file cannot be read: disc 2 goes on with its own, disc 3 has no card; nothing is changed", "sd", "SLUS00077");
	put("sd/SLUS00001.mcd", 'u', 10);
	disc_card("77", "A=x");
	CHECK(mcd_load_all() == MCD_MSG_LOADED && McdInserted(1));
	SET_IS("A=x", "1:short 77:A=x", MCD_JOINED_APART);
	strcpy(CdromId, "SLUS00078");
	CHECK(mcd_load_all() == MCD_MSG_1_UNREADABLE && !McdInserted(1));
	CHECK(!strcmp(all_files(), "1:short 77:A=x"));

	set_start("an old copy of that name is never overwritten", "sd", "SLUS00001");
	disc_card("01", "A=x");
	disc_card("77", "A=x");
	disc_card("77-old1", "Z=z");
	mcd_load_all();
	SET_IS("A=x", "1:A=x 77-old1:Z=z 77-old2:A=x", MCD_JOINED_FILES);

	set_start("card 2 per game too; card 1 shared stays shared", "sd", "SLUS00078");
	settings(NATIVESAVEDEVICE_SD, MEMCARDFILE_SHARED, MEMCARDFILE_PER_GAME);
	disc_card("77", "A=x");
	disc_card("01-2", "C=z");
	disc_card("77-2", "B=y");
	mcd_load_all();
	CHECK(strstr(all_files(), "77:A=x 1-2:B=y C=z") && strstr(all_files(), "77-2-old1:B=y"));
	FILES_ARE("sd/GAMEA.mcd=a sd/shared1.mcd=n sd/slot2.mcd=s");

	set_start("a chain: joined in its folder, and all of it deleted", "sd/chain", "SLUS00077");
	disc_card("01", "A=x");
	disc_card("77", "B=y");
	mcd_track_begin();
	mcd_load_all();
	SET_IS("A=x B=y", "1:A=x B=y 1-old1:A=x 77-old1:B=y", MCD_JOINED_FILES);
	CHECK(!strcmp(links(), "77 78"));
	mcd_track_delete();
	CHECK(!strcmp(all_files(), "") && !strcmp(links(), ""));

	set_start("a GameCube card: nothing is joined, each disc has its card there", "cardA", "SLUS00077");
	disc_card("01", "A=x");
	disc_card("77", "B=y");
	mcd_load_all();
	SET_IS("B=y", "1:A=x 77:B=y", 0);
	strcpy(CdromId, "SLUS00078");
	mcd_load_all();   /* the player is told when the disc gets its card, not at every load */
	SET_IS("empty", "1:A=x 77:B=y 78:empty", MCD_JOINED_APART);
	mcd_load_all();
	SET_IS("empty", "1:A=x 77:B=y 78:empty", 0);
	CHECK(!strcmp(links(), ""));

	scene = "every message fits in the one line of a notice";
	for (mcd_joined = 1; mcd_joined < 8; mcd_joined++)
		CHECK(strlen(mcd_join_message()) <= 35);
	mcd_joined = 0;
}

/* The game's card is found again when disc 1 is not */
static void links_to_the_card(void)
{
	set_start("disc 1 is gone after a join: discs 2 and 3 still have the game's card", "sd", "SLUS00077");
	disc_card("01", "A=x");
	disc_card("77", "B=y");
	mcd_load_all();
	find_discs("SLUS00077", 0);
	CHECK(mcd_load_all() == MCD_MSG_LOADED);
	SET_IS("A=x B=y", "1:A=x B=y 1-old1:A=x 77-old1:B=y", 0);
	game_has("A=x B=z");
	find_discs("SLUS00078", 0);
	discs.several = 0;   /* renamed too: the name does not say that it is one of several */
	mcd_load_all();
	SET_IS("A=x B=z", "1:A=x B=z 1-old1:A=x 77-old1:B=y", 0);
	disc_card("77", "A=x C=w");   /* an older version made disc 2 a card meanwhile */
	find_discs("SLUS00077", 0);
	mcd_load_all();
	SET_IS("A=x B=z C=w", "1:A=x B=z C=w 1-old1:A=x 1-old2:A=x B=z 77-old1:B=y 77-old2:A=x C=w", MCD_JOINED_FILES);

	set_start("no disc 1, and no load ever saw it: disc 2 has a card of its own, and the player is told", "sd", "SLUS00077");
	find_discs("SLUS00077", 0);
	mcd_load_all();
	SET_IS("empty", "77:empty", MCD_JOINED_APART);
	put("sd/SLUS00077.set", '/', 60);   /* a damaged link is none */
	mcd_load_all();
	SET_IS("empty", "77:empty", MCD_JOINED_APART);
	remove(path_of("sd/SLUS00077.set"));

	set_start("the link cannot be written: nothing is joined, and disc 2 keeps its card", "sd", "SLUS00077");
	disc_card("01", "A=x B=y");
	disc_card("77", "A=x");
	full = 1;
	mcd_load_all();
	full = 0;
	SET_IS("A=x", "1:A=x B=y 77:A=x", MCD_JOINED_APART);
}

static void cut_off_joins(void)
{
	static const char *const cannot_move[] = { "SLUS00001.mcd", "SLUS00077.mcd" };
	int i, steps, no_first;

	set_start("the first write of the game's card is cut off: a short .tmp and no file", "sd", "SLUS00077");
	put("sd/SLUS00001.mcd.tmp", 'M', 700);
	disc_card("77", "A=x");
	CHECK(mcd_load_all() == MCD_MSG_LOADED);
	SET_IS("A=x", "1:A=x", MCD_JOINED_FILES);

	set_start("the same, with a whole one: only its rename was cut off", "sd", "SLUS00077");
	disc_card("01", "A=x");
	if (rename(path_of("sd/SLUS00001.mcd"), strcat(strcpy((char[700]){ 0 }, path_of("sd/SLUS00001.mcd")), ".tmp"))) exit(2);
	mcd_load_all();
	SET_IS("A=x", "1:A=x", 0);

	/* A file that cannot be renamed: both cards stay as they are, the player saves and deletes, and nothing comes back */
	for (i = 0; i < 2; i++) {
		set_start("a file that cannot be renamed", "sd", "SLUS00001");
		disc_card("01", "A=x C=z");
		disc_card("77", "B=y");
		locked = cannot_move[i];
		mcd_load_all();
		SET_IS("A=x C=z", "1:A=x C=z 77:B=y", MCD_JOINED_OTHER_APART);
		strcpy(CdromId, "SLUS00077");
		mcd_load_all();
		SET_IS("B=y", "1:A=x C=z 77:B=y", MCD_JOINED_APART);
		locked = NULL;
	}

	set_start("the joined card cannot take the file's name: both files get theirs back", "sd", "SLUS00077");
	disc_card("01", "A=x");
	disc_card("77", "B=y");
	locked = ".mcd.tmp";
	mcd_load_all();
	SET_IS("B=y", "1:A=x 1.tmp:A=x B=y 77:B=y", MCD_JOINED_APART);
	locked = NULL;

	set_start("the card gives back other bytes than were written: nothing is changed", "sd", "SLUS00001");
	disc_card("01", "A=x");
	disc_card("77", "B=yy");
	bad_media = 1;
	mcd_load_all();
	bad_media = 0;
	SET_IS("A=x", "1:A=x 77:B=yy", MCD_JOINED_OTHER_APART);

	/* The device is full: only the links were written before */
	set_start("the device is full", "sd", "SLUS00001");
	disc_card("01", "A=x");
	mcd_load_all();
	disc_card("77", "B=yy");
	full = 1;
	mcd_load_all();
	full = 0;
	SET_IS("A=x", "1:A=x 77:B=yy", MCD_JOINED_OTHER_APART);

	/* A power cut at each step of the way. No save is ever without a file, and the next load, without disc 1's image,
	 * from any disc, ends where it would have ended without the cut. */
	for (no_first = 0; no_first < 2; no_first++) {
		int done = 0;
		for (steps = 0; !done; steps++) {
			static const char *const id[] = { "SLUS00001", "SLUS00077", "SLUS00078" };
			char at_cut[900], slot[100];
			set_start("cut off at each step", "sd", id[steps % 3]);
			if (!no_first) disc_card("01", "A=p");
			disc_card("77", "A=p B=y");
			disc_card("78", "A=p C=zz");
			changes_left = steps;
			mcd_load_all();
			done = changes_left > 0;   /* it was not cut off any more */
			changes_left = -1;
			strcpy(at_cut, all_files());
			CHECK(strstr(at_cut, "B=y") && strstr(at_cut, "C=zz") && !strstr(at_cut, "?"));
			strcpy(CdromId, id[(steps + 1) % 3]);
			mcd_load_all();
			describe(Mcd1Data, slot);
			CHECK(!strcmp(slot, "A=p B=y C=zz") && !strncmp(all_files(), "1:A=p B=y C=zz ", 15) && !strstr(all_files(), "tmp"));
			game_has("B=n");
			strcpy(CdromId, id[(steps + 2) % 3]);
			mcd_load_all();
			describe(Mcd1Data, slot);
			CHECK(!strcmp(slot, "B=n") && !mcd_joined);
		}
		CHECK(steps > 12);
	}
	memset(&discs, 0, sizeof discs);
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

	reads_and_writes();
	joined_cards();
	links_to_the_card();
	cut_off_joins();
	printf("card_file: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
