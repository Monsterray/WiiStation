/*
 * card_io: what the BIOS memory card file calls return, and where they leave the file
 * offset, for synchronous and asynchronous (FASYNC) reads and writes.
 *
 * It exists to settle what the HLE BIOS (psxbios.c, card_buf_io) must do: run it once on a
 * real BIOS (BiosDevice=1) and once on the HLE (BiosDevice=0), and the two result tables must
 * be identical (run.sh does both and compares them).
 *
 * The program prints nothing: a real BIOS has no console. It writes a table of named values
 * to a fixed RAM address, which run.sh reads back out of a save state.
 */
#include <stdint.h>
#include <string.h>
#include <psxapi.h>

#define FREAD   0x0001
#define FWRITE  0x0002
#define FCREAT  0x0200
#define FASYNC  0x8000
#define SEEK_SET 0
#define SEEK_CUR 1

#define EV_HW   0xf0000011u	// card hardware events
#define EV_SW   0xf4000001u	// card software events
#define EV_IOE  0x0004u
#define EV_ERR  0x8000u
#define EV_TMO  0x0100u
#define EV_NEW  0x2000u

#define PIECE   128
#define NPIECES 4

/* The result table. Each record is a 12-character name and one value. */
#define TABLE_ADDR 0x801E0000u
#define TABLE_MAX  250

typedef struct { char name[12]; int32_t value; } Record;
typedef struct { char magic[8]; int32_t count; int32_t pad; Record rec[TABLE_MAX]; } Table;

static Table *const table = (Table *)TABLE_ADDR;

static void rec(const char *name, int value)
{
	if (table->count >= TABLE_MAX)
		return;
	Record *r = &table->rec[table->count++];
	memset(r->name, 0, sizeof r->name);
	strncpy(r->name, name, sizeof r->name);
	r->value = value;
}

/* Record name + index, e.g. recn("ar", 2, "ret") -> "ar2_ret" */
static void recn(const char *prefix, int n, const char *what, int value)
{
	char name[12];
	char *p = name;
	while (*prefix) *p++ = *prefix++;
	*p++ = (char)('0' + n);
	*p++ = '_';
	while (*what) *p++ = *what++;
	*p = 0;
	rec(name, value);
}

static int events[8];
static const uint32_t ev_class[2] = { EV_HW, EV_SW };
static const uint32_t ev_spec[4] = { EV_IOE, EV_ERR, EV_TMO, EV_NEW };

static void open_events(void)
{
	EnterCriticalSection();
	for (int c = 0; c < 2; c++)
		for (int s = 0; s < 4; s++) {
			int e = OpenEvent(ev_class[c], ev_spec[s], 0x2000 /* EvMdNOINTR */, 0);
			events[c * 4 + s] = e;
			EnableEvent(e);
		}
	ExitCriticalSection();
}

/* One vblank, from the BIOS's own root counter 3 event. PSn00bSDK's VSync is not used: its
   ResetGraph puts the SDK's interrupt handler in front of the BIOS's, and the BIOS card driver
   then never sees its vblank. */
static int vblank_event;

static void vsync(void)
{
	while (!TestEvent(vblank_event))
		;
}

static void drain_events(void)
{
	for (int i = 0; i < 8; i++)
		TestEvent(events[i]);
}

/* Wait up to five seconds for the card to say it is done, then one more frame for the other
   event of the pair. Returns a bit per event that fired: bit c*4+s. */
static int wait_events(void)
{
	int mask = 0;
	for (int frame = 0; frame < 300 && !mask; frame++) {
		vsync();
		for (int i = 0; i < 8; i++)
			if (TestEvent(events[i]))
				mask |= 1 << i;
	}
	vsync();
	for (int i = 0; i < 8; i++)
		if (TestEvent(events[i]))
			mask |= 1 << i;
	return mask;
}

/* The events raised right now, without waiting for a vblank. */
static int poll_events(void)
{
	int mask = 0;
	for (int i = 0; i < 8; i++)
		if (TestEvent(events[i]))
			mask |= 1 << i;
	return mask;
}

static void fill(uint8_t *buf, int p, uint8_t base)
{
	memset(buf, (uint8_t)(base + p), PIECE);
}

static uint8_t buf[PIECE];
static uint8_t pad_buf[2][34];

/* Create the file and write it with synchronous calls: the reference for "advances". */
static void sync_write(void)
{
	int fd = open("bu00:T", FCREAT | FWRITE | (1 << 16));
	rec("create_fd", fd);
	for (int p = 0; p < NPIECES; p++) {
		fill(buf, p, 0xA0);
		recn("sw", p, "ret", write(fd, buf, PIECE));
		recn("sw", p, "off", lseek(fd, 0, SEEK_CUR));
	}
	close(fd);
}

static void sync_read(void)
{
	int fd = open("bu00:T", FREAD);
	rec("sr_fd", fd);
	for (int p = 0; p < NPIECES; p++) {
		memset(buf, 0, PIECE);
		recn("sr", p, "ret", read(fd, buf, PIECE));
		recn("sr", p, "off", lseek(fd, 0, SEEK_CUR));
		recn("sr", p, "b0", buf[0]);
	}
	close(fd);
}

/* Asynchronous reads, stepping through the file the way a game does: read, wait for the
   event, lseek(SEEK_CUR) to the next piece. */
static void async_read(void)
{
	int fd = open("bu00:T", FREAD | FASYNC);
	rec("ar_fd", fd);
	for (int p = 0; p < NPIECES; p++) {
		memset(buf, 0, PIECE);
		drain_events();
		recn("ar", p, "ret", read(fd, buf, PIECE));
		recn("ar", p, "off0", lseek(fd, 0, SEEK_CUR));
		recn("ar", p, "ev", wait_events());
		recn("ar", p, "off1", lseek(fd, 0, SEEK_CUR));
		recn("ar", p, "b0", buf[0]);
		recn("ar", p, "seek", lseek(fd, PIECE, SEEK_CUR));
	}
	close(fd);
}

/* Asynchronous writes, the same way. The file is read back afterwards: where each piece
   landed says what the offset really was when the write ran. */
static void async_write(void)
{
	int fd = open("bu00:T", FWRITE | FASYNC);
	rec("aw_fd", fd);
	for (int p = 0; p < NPIECES; p++) {
		fill(buf, p, 0xC0);
		drain_events();
		recn("aw", p, "ret", write(fd, buf, PIECE));
		recn("aw", p, "off0", lseek(fd, 0, SEEK_CUR));
		recn("aw", p, "ev", wait_events());
		recn("aw", p, "off1", lseek(fd, 0, SEEK_CUR));
		recn("aw", p, "seek", lseek(fd, PIECE, SEEK_CUR));
	}
	close(fd);

	fd = open("bu00:T", FREAD);
	for (int p = 0; p < 2 * NPIECES; p++) {
		memset(buf, 0, PIECE);
		read(fd, buf, PIECE);
		recn("aw", p, "land", buf[0]);
	}
	close(fd);
}

/* What a game does after starting an operation: ask for the card's state and _card_wait.
   Final Fantasy IX waits like this between _card_info and its first read. _card_wait on the
   other port must not finish this port's operation. */
static void card_wait(void)
{
	int fd = open("bu00:T", FREAD | FASYNC);
	memset(buf, 0, PIECE);
	drain_events();
	rec("cw_ret", read(fd, buf, PIECE));
	rec("cw_stat0", _card_status(0));
	rec("cw_wait1", _card_wait(1));
	rec("cw_stat1", _card_status(0));
	rec("cw_wait0", _card_wait(0));
	rec("cw_stat2", _card_status(0));
	rec("cw_off", lseek(fd, 0, SEEK_CUR));
	rec("cw_b0", buf[0]);
	rec("cw_ev", poll_events());
	close(fd);
}

/* B0:41h; PSn00bSDK has no wrapper for it */
int bios_format(const char *device);
asm(".pushsection .text\n"
    ".globl bios_format\n"
    "bios_format:\n"
    ".set push\n"
    ".set noreorder\n"
    "li $10, 0xb0\n"
    "jr $10\n"
    "li $9, 0x41\n"
    ".set pop\n"
    ".popsection\n");

/* Formatting a card takes its files away and leaves room for new ones. Slot 2 is empty (the chain turns memory
   card 2 off): what the calls say of no card. */
static void format_card(void)
{
	int fd;

	rec("fmt_ret", bios_format("bu00:"));
	rec("fmt_old", open("bu00:T", FREAD));
	fd = open("bu00:N", FCREAT | FWRITE | (1 << 16));
	rec("fmt_new", fd);
	close(fd);

	rec("no_open", open("bu10:T", FREAD));
	rec("no_fmt", bios_format("bu10:"));
}

int main(void)
{
	memset(table, 0, sizeof *table);
	memcpy(table->magic, "CARDIO01", 8);

	EnterCriticalSection();
	vblank_event = OpenEvent(0xf2000003u, 0x0002 /* EvSpINT */, 0x2000, 0);
	EnableEvent(vblank_event);
	ExitCriticalSection();
	open_events();
	/* The BIOS card driver runs from the same vblank handler as the pad driver. */
	InitPAD(pad_buf[0], sizeof pad_buf[0], pad_buf[1], sizeof pad_buf[1]);
	StartPAD();
	ChangeClearPAD(0);
	EnterCriticalSection();
	InitCARD(1);
	StartCARD();
	_bu_init();
	ExitCriticalSection();

	/* What a game does before it opens a file: ask for the card's state, then load it. */
	drain_events();
	rec("info_ret", _card_info(0));
	rec("info_ev", wait_events());
	drain_events();
	rec("load_ret", _card_load(0));
	rec("load_ev", wait_events());

	sync_write();
	sync_read();
	async_read();
	async_write();
	card_wait();
	format_card();

	rec("done", 1);
	for (;;)
		vsync();
}
