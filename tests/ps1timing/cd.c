/* CD-ROM timing. The controller is driven by its registers with the interrupt masked at the CPU, so what
   is timed is the drive and not a library's interrupt handler. Register use follows psx-spx. */
#include "common.h"
#include <string.h>

enum { GETSTAT = 1, SETLOC, PLAY, READN = 6, PAUSE = 9, INIT, DEMUTE = 12, SETFILTER, SETMODE,
	GETLOCL = 16, GETLOCP, GETTN = 19, GETTD, SEEKL, SEEKP, TEST = 25, GETID, READS };
enum { SPEED2 = 0x80, XA_ON = 0x40, WHOLE = 0x20, FILTER = 0x08, REPORT = 0x04, CDDA = 0x01 };

static uint32_t t_cmd, t_int;           /* when the last command went out, and its interrupt came in */
static uint8_t resp[16];
static int nresp;
static int xa_lba, dead;
static uint32_t buf[512];

/* The register index stays 1 between commands: 1803h is then the interrupt flag. */
static void cd_ack(void)
{
	CD_REG(3) = 0x07;
	for (int i = 0; i < 4; i++) (void)CD_STAT;
}

int cd_poll(void)
{
	int k = CD_REG(3) & 7;
	if (!k) return 0;
	t_int = now();
	k = CD_REG(3) & 7;                  /* psx-spx: a flag read while it changes can be wrong */
	for (nresp = 0; (CD_STAT & 0x20) && nresp < 16; ) resp[nresp++] = CD_REG(1);
	cd_ack();
	return k;
}

/* Waits for one of the interrupts in mask (bit n = INTn); an error (INT5) always ends it.
   Sectors that come in meanwhile are acknowledged and dropped. 0: nothing came. */
static int cd_wait(int mask, uint32_t limit)
{
	uint32_t t = now();
	while (now() - t < limit) {
		int k = cd_poll();
		if (k && ((mask >> k) & 1 || k == 5)) return k;
	}
	return 0;
}

static void cd_send(int cmd, const uint8_t *par, int n)
{
	uint32_t t = now();
	while ((CD_STAT & 0x80) && now() - t < SEC) ;
	CD_STAT = 0;
	for (int i = 0; i < n; i++) CD_REG(2) = par[i];
	t_cmd = now();
	CD_REG(1) = (uint8_t)cmd;
	CD_STAT = 1;
}

/* A command and its first reply. 1: accepted. */
static int cd_do(int cmd, const uint8_t *par, int n)
{
	int silent = 0;
	if (dead) return 0;
	for (int try = 0; try < 5; try++) {     /* a 9001 refuses Pause for 80 ms after ReadN */
		cd_send(cmd, par, n);
		int k = cd_wait(1 << 3, 2 * SEC);
		if (k == 3) return 1;
		if (k == 0 && silent++) { dead = 1; return 0; }
		wait_ticks(SEC / 20);
	}
	return 0;
}

static uint32_t took(void) { return CYC(t_int - t_cmd); }

/* A command with two replies; adds their times to rows id1 and id2 (-1: not kept). */
static int cd_do2(int cmd, const uint8_t *par, int n, int id1, int id2)
{
	if (!cd_do(cmd, par, n)) return 0;
	uint32_t first = took();
	if (cd_wait(1 << 2, 10 * SEC) != 2) return 0;
	if (id1 >= 0) add(id1, first);
	if (id2 >= 0) add(id2, took());
	return 1;
}

static uint8_t bcd(int v) { return (uint8_t)(v / 10 * 16 + v % 10); }
static int unbcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }

static int setloc(int lba)
{
	lba += 150;
	uint8_t p[3] = { bcd(lba / 4500), bcd(lba / 75 % 60), bcd(lba % 75) };
	return cd_do(SETLOC, p, 3);
}

static int setmode(int mode)
{
	uint8_t p = (uint8_t)mode;
	return cd_do(SETMODE, &p, 1);
}

void cd_pause(void) { cd_do2(PAUSE, 0, 0, -1, -1); }

/* The drive at lba, stopped there with its head on the track */
static int park(int lba)
{
	return setloc(lba) && cd_do2(SEEKL, 0, 0, -1, -1);
}

static void data_request(void)
{
	CD_STAT = 0;
	CD_REG(3) = 0;
	CD_REG(3) = 0x80;
	for (int i = 0; i < 10000 && !(CD_STAT & 0x40); i++) ;
}

void cd_sector_dma(uint32_t *to)
{
	data_request();
	DMA_MADR(3) = (uint32_t)to;
	DMA_BCR(3) = 0x00010200;
	DMA_CHCR(3) = 0x11000000;
	dma_wait(3);
	CD_STAT = 0;
	CD_REG(3) = 0;
	CD_STAT = 1;
}

/* With WHOLE set, a sector starts with its header: minute, second, frame, mode */
static int header_lba(void)
{
	data_request();
	int m = unbcd(CD_DATA), s = unbcd(CD_DATA), f = unbcd(CD_DATA);
	CD_STAT = 0;
	CD_REG(3) = 0;
	CD_STAT = 1;
	return (m * 60 + s) * 75 + f - 150;
}

static int read_sector(int lba)
{
	if (!setmode(SPEED2) || !setloc(lba) || !cd_do(READN, 0, 0)) return 0;
	if (cd_wait(1 << 1, 5 * SEC) != 1) return 0;
	cd_sector_dma(buf);
	cd_pause();
	return 1;
}

int cd_setup(void)
{
	dead = 0;
	BUS_COM_DELAY = 0x1325;
	BUS_CD_CFG = 0x20943;
	CD_STAT = 1;
	CD_REG(3) = 0x1f;
	CD_REG(2) = 0x1f;
	CD_STAT = 0;
	CD_REG(3) = 0;
	/* the drive's sound at normal volume: left to left, right to right (index 2 and 3) */
	CD_STAT = 2; CD_REG(2) = 0x80; CD_REG(3) = 0;
	CD_STAT = 3; CD_REG(1) = 0x80; CD_REG(2) = 0; CD_REG(3) = 0x20;
	CD_STAT = 1;
	wait_ticks(SEC / 10);
	cd_poll();
	if (!cd_do2(INIT, 0, 0, -1, -1)) return 0;
	cd_do(DEMUTE, 0, 0);

	/* TONE.XA's place, from the root directory (its record: length, x, LBA...; name at 33) */
	if (!read_sector(16)) return 0;
	uint8_t *b = (uint8_t *)buf;
	int root = b[158] | b[159] << 8 | b[160] << 16;
	if (!read_sector(root)) return 0;
	for (int i = 0; i < 2000 && b[i]; i += b[i])
		if (!memcmp(b + i + 33, "TONE.XA", 7)) xa_lba = b[i + 2] | b[i + 3] << 8 | b[i + 4] << 16;
	return xa_lba != 0;
}

/* A one-reply command, 50 times with an uneven pause between, so it meets the controller at any point */
static void replies(int id, int cmd, const uint8_t *par, int n)
{
	for (int i = 0; i < 50; i++) {
		if (cd_do(cmd, par, n)) add(id, took());
		uint32_t t = now(), gap = SEC / 400 + (uint32_t)(i * 37 % 50) * 211;
		while (now() - t < gap) cd_poll();
	}
}

static int start_read(int lba, int mode)
{
	return setmode(mode) && setloc(lba) && cd_do(READN, 0, 0);
}

static void sectors(int id, int n)
{
	uint32_t last = 0;
	for (int i = 0; i <= n; i++) {
		if (cd_wait(1 << 1, 2 * SEC) != 1) return;
		if (i) add(id, CYC(t_int - last));
		last = t_int;
	}
}

enum { HOME = 5000 };                   /* inside the filler that starts the disc's long data area */

/* for places in an audio track, where SeekL finds no data header */
static int park_audio(int lba)
{
	return setloc(lba) && cd_do2(SEEKP, 0, 0, -1, -1);
}

static void seeks_audio(int id, int from, int to, int n)
{
	/* stops at the first failure: a CD-R's outer edge can be unreadable, and each try waits 10 s */
	for (int i = 0; i < n && !dead; i++)
		if (!park_audio(from + i * 7) || !setloc(to + i * 7) || !cd_do2(SEEKP, 0, 0, -1, id)) return;
}

static void seeks(int id, int cmd, int dist, int n)
{
	for (int i = 0; i < n && !dead; i++) {
		int from = HOME + i * 7, to = from + dist;
		if (dist < 0) { to = from; from -= dist; }
		if (!park(from) || !setloc(to)) continue;
		cd_do2(cmd, 0, 0, -1, id);
	}
}

/* Leave a sector unacknowledged for half/2 periods: how many sectors has the drive moved on? */
static void late(int skip, int next, int half)
{
	const uint32_t period = SEC / 150;
	for (int i = 0; i < 10 && !dead; i++) {
		if (!start_read(HOME + i * 40, SPEED2 | WHOLE)) return;
		for (int k = 0; k < 8; k++) if (cd_wait(1 << 1, 2 * SEC) != 1) return;
		/* the 9th sector is left waiting */
		uint32_t t = now();
		while (!(CD_REG(3) & 7) && now() - t < SEC) ;
		wait_ticks(period * (uint32_t)half / 2);
		int a = header_lba();
		cd_poll();
		t = now();
		if (cd_wait(1 << 1, 2 * SEC) != 1) return;
		add(next, CYC(t_int - t));
		add(skip, (uint32_t)(header_lba() - a));
		cd_pause();
	}
}

void cd_stream_start(void)
{
	uint8_t filter[2] = { 1, 1 };
	setmode(SPEED2 | XA_ON | FILTER);
	cd_do(SETFILTER, filter, 2);
	setloc(xa_lba);
	cd_do(READS, 0, 0);
}

/* the capture buffer holds the last sound for a moment */
static void cd_quiet(void)
{
	uint32_t t = now();
	while (cd_sound_heard() && now() - t < SEC) ;
}

static void sound_tests(void)
{
	uint8_t track = 2;
	uint32_t t0, last = 0;
	int heard;

	for (int i = 0; i < 3 && !dead; i++) {      /* from near the end of the data track */
		setmode(SPEED2);
		park(HOME + 100000);
		cd_quiet();
		setmode(CDDA | REPORT);
		if (!cd_do(PLAY, &track, 1)) break;
		t0 = t_cmd;
		heard = 0;
		for (int n = 0; n < 20 && now() - t0 < 10 * SEC; ) {
			if (cd_poll() == 1) {
				if (n) add(CDDA_REPORT, CYC(t_int - last));
				else add(CDDA_FIRST, CYC(t_int - t0));
				last = t_int;
				n++;
			}
			if (!heard && cd_sound_heard()) {
				heard = 1;
				add(CDDA_AUDIO, CYC(now() - t0));
			}
		}
		cd_pause();
	}

	for (int i = 0; i < 4 && !dead; i++) {
		setmode(SPEED2);
		park(xa_lba);
		cd_quiet();
		cd_stream_start();
		t0 = t_cmd;
		heard = 0;
		uint32_t silent = 0;
		for (int n = 0; n < 400 && now() - t0 < 6 * SEC; ) {
			if (cd_poll() == 1) {
				if (n) add(XA_SECTOR, CYC(t_int - last));
				last = t_int;
				n++;
			}
			if (cd_sound_heard()) {
				if (!heard) add(XA_AUDIO, CYC(now() - t0));
				heard = 1;
			} else silent += (uint32_t)heard;
		}
		if (heard) add(XA_SILENT, silent);
		cd_pause();
	}
}

int cd_past_end(void)
{
	uint8_t p[3] = { 0x79, 0x00, 0x00 };
	if (!cd_do(SETLOC, p, 3)) return cd_setup();
	cd_send(SEEKL, 0, 0);
	int k = cd_wait(1 << 3, 2 * SEC);
	if (k == 3) k = cd_wait(1 << 2, 12 * SEC);
	add(CD_END_REPLY, k ? took() : 0);
	add(CD_END_INT, (uint32_t)k << 16 | (uint32_t)resp[0] << 8 | (nresp > 1 ? resp[1] : 0u));
	return cd_setup();
}

void cd_suite(void)
{
	static const uint8_t one = 1, date = 0x20, m2 = SPEED2;
	static const uint8_t loc[3] = { 0x02, 0x00, 0x00 };

	setmode(SPEED2);
	park(HOME);
	cd_pause();
	if (cd_do(TEST, &date, 1)) add(ENV_CD_DATE, (uint32_t)(resp[0] << 24 | resp[1] << 16 | resp[2] << 8 | resp[3]));
	replies(CD_GETSTAT, GETSTAT, 0, 0);
	replies(CD_GETTN, GETTN, 0, 0);
	replies(CD_GETTD, GETTD, &one, 1);
	replies(CD_GETLOCP, GETLOCP, 0, 0);
	replies(CD_SETLOC, SETLOC, loc, 3);
	replies(CD_SETMODE, SETMODE, &m2, 1);
	replies(CD_DEMUTE, DEMUTE, 0, 0);
	replies(CD_TEST20, TEST, &date, 1);
	for (int i = 0; i < 10; i++) cd_do2(GETID, 0, 0, CD_GETID_1, CD_GETID_2);
	for (int i = 0; i < 10; i++) cd_do2(PAUSE, 0, 0, -1, CD_PAUSE_IDLE_2);

	if (start_read(HOME, 0)) {
		sectors(CD_SECTOR_1X, 300);
		replies(CD_RD_GETSTAT, GETSTAT, 0, 0);
		replies(CD_RD_GETLOCL, GETLOCL, 0, 0);
		replies(CD_RD_GETLOCP, GETLOCP, 0, 0);
		cd_pause();
	}
	if (start_read(HOME, SPEED2)) {
		sectors(CD_SECTOR_2X, 600);
		cd_pause();
	}
	for (int fast = 0; fast < 2; fast++)
		for (int i = 0; i < 10 && !dead; i++) {
			setmode(fast ? SPEED2 : 0);
			park(HOME);
			if (!setloc(HOME) || !cd_do(READN, 0, 0)) continue;
			uint32_t t = t_cmd;
			if (cd_wait(1 << 1, 5 * SEC) != 1) continue;
			add(fast ? CD_START_2X : CD_START_1X, CYC(t_int - t));
			for (int k = 0; k < 10 + i; k++) cd_wait(1 << 1, 2 * SEC);
			wait_ticks((uint32_t)i * 2800);     /* less than a sector at 2x */
			if (fast) cd_do2(PAUSE, 0, 0, CD_PAUSE_2X_1, CD_PAUSE_2X_2);
			else cd_do2(PAUSE, 0, 0, CD_PAUSE_1X_1, CD_PAUSE_1X_2);
		}
	for (int i = 0; i < 6 && !dead; i++) {
		if (!start_read(HOME, 0)) break;
		for (int k = 0; k < 10; k++) cd_wait(1 << 1, 2 * SEC);
		uint32_t last = t_int, worst = 0;
		setmode(SPEED2);
		for (int k = 0; k < 40; k++) {
			if (cd_wait(1 << 1, 5 * SEC) != 1) break;
			if (t_int - last > worst) worst = t_int - last;
			last = t_int;
		}
		add(CD_SPEED_GAP, CYC(worst));
		cd_pause();
	}
	for (int i = 0; i < 20 && !dead; i++) {
		if (!start_read(HOME + i, SPEED2) || cd_wait(1 << 1, 5 * SEC) != 1) break;
		data_request();
		uint32_t t = now();
		DMA_MADR(3) = (uint32_t)buf;
		DMA_BCR(3) = 0x00010200;
		DMA_CHCR(3) = 0x11000000;
		dma_wait(3);
		add(DMA_CD_SECTOR, CYC(now() - t));
		CD_STAT = 1;
		cd_pause();
	}

	setmode(SPEED2);
	seeks(CD_SEEK_1, SEEKL, 1, 8);
	seeks(CD_SEEK_10, SEEKL, 10, 8);
	seeks(CD_SEEK_100, SEEKL, 100, 8);
	seeks(CD_SEEK_1K, SEEKL, 1000, 8);
	seeks(CD_SEEK_10K, SEEKL, 10000, 8);
	seeks(CD_SEEK_100K, SEEKL, 100000, 8);
	seeks(CD_SEEK_B10K, SEEKL, -10000, 8);
	seeks(CD_SEEK_B100K, SEEKL, -100000, 8);
	seeks(CD_SEEKP_10K, SEEKP, 10000, 8);
	for (int i = 0; i < 8 && !dead; i++) {
		if (!park(HOME + i) || !setloc(HOME + 10000 + i) || !cd_do(READN, 0, 0)) continue;
		uint32_t t = t_cmd;
		if (cd_wait(1 << 1, 10 * SEC) == 1) add(CD_SEEKREAD_10K, CYC(t_int - t));
		cd_pause();
	}
	late(CD_LATE15_SKIP, CD_LATE15_NEXT, 3);
	late(CD_LATE35_SKIP, CD_LATE35_NEXT, 7);
	sound_tests();
	for (int i = 0; i < 3 && !dead; i++) cd_do2(INIT, 0, 0, CD_INIT_1, CD_INIT_2);
	cd_do(DEMUTE, 0, 0);

	/* second disc: more distances, and across the whole disc (track 3 is silence up to 70 minutes) */
	setmode(SPEED2);
	seeks(CD_SEEK_3, SEEKL, 3, 6);
	seeks(CD_SEEK_30, SEEKL, 30, 6);
	seeks(CD_SEEK_300, SEEKL, 300, 6);
	seeks(CD_SEEK_3K, SEEKL, 3000, 6);
	seeks(CD_SEEK_30K, SEEKL, 30000, 6);
	seeks(CD_SEEK_B100, SEEKL, -100, 6);
	seeks(CD_SEEK_B1K, SEEKL, -1000, 6);
	seeks_audio(CD_SEEKP_100K, HOME, HOME + 100000, 6);
	seeks_audio(CD_SEEKP_200K, HOME, HOME + 200000, 6);
	seeks_audio(CD_SEEKP_300K, HOME, HOME + 300000, 6);
	seeks_audio(CD_SEEKP_B200K, HOME + 200000, HOME, 6);
	seeks_audio(CD_SEEKP_B300K, HOME + 300000, HOME, 6);
	seeks_audio(CD_SEEKP_O1K, 300000, 301000, 6);
	seeks_audio(CD_SEEKP_O10K, 300000, 310000, 6);
	seeks_audio(CD_SEEKP_OB10K, 310000, 300000, 6);
	setmode(0);
	seeks(CD_SEEKP1X_10K, SEEKP, 10000, 6);
	setmode(SPEED2);
	park(xa_lba);
}
