/***************************************************************************
 *   Copyright (C) 2007 Ryan Schultz, PCSX-df Team, PCSX team              *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   51 Franklin Street, Fifth Floor, Boston, MA 02111-1307 USA.           *
 ***************************************************************************/

/*
* SIO functions.
*/

#include "sio.h"
#include "../wii/fileBrowser/fileBrowser.h"
#include "../wii/fileBrowser/card_watch.h"
#include <stdlib.h>
#include <errno.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include "../wii/wiiSXconfig.h"
#include "../wii/PadSSSPSX.h"
#include "../wii/perf_prof.h"
#include "../wii/ws_file.h"
#include "mcd_join.h"

void netError(void); // defined below; used earlier in this file

// *** FOR WORKS ON PADS AND MEMORY CARDS *****

static unsigned char buf[256];
static unsigned char cardh1[4] = { 0xff, 0x08, 0x5a, 0x5d };
static unsigned char cardh2[4] = { 0xff, 0x08, 0x5a, 0x5d };

// Transfer Ready and the Buffer is Empty
// static unsigned short StatReg = 0x002b;
unsigned short StatReg = TX_RDY | TX_EMPTY;
unsigned short ModeReg;
unsigned short CtrlReg;
unsigned short BaudReg;

static unsigned int bufcount;
static unsigned int parp;
static unsigned int mcdst, rdwr;
static unsigned char adrH, adrL;
static unsigned int padst;	/* a controller transfer is going on: each byte goes to padport */
static int padport;

char mcd1Written = 0;
char mcd2Written = 0;

PadDataS pad;

#ifdef HW_RVL
#include "../wii/MEM2.h"
char *Mcd1Data = (char*)MCD1_LO;
char *Mcd2Data = (char*)MCD2_LO;
#else
char Mcd1Data[MCD_SIZE], Mcd2Data[MCD_SIZE];
#endif
char McdDisable[2];
int mcd_unreadable;

/* The file each slot was loaded from (sio.h McdDevice); dev NULL: none */
static struct {
	const save_device *dev;
	fileBrowser_file file;
} mcdFile[2];

const save_device *McdDevice(int mcd) { return mcdFile[mcd - 1].dev; }

int McdInserted(int mcd)
{
	return McdDevice(mcd) && memCard[mcd - 1] != MEMCARD_DISABLE && !McdDisable[mcd - 1] && !(mcd_unreadable & mcd);
}

// clk cycle byte
// 4us * 8bits = (PSXCLK / 1000000) * 32; (linuzappz)
#define SIO_CYCLES		535

/* SioTiming Accurate, controller transfers: a byte takes 8 bits at the baud rate (JOY_BAUD
 * times the JOY_MODE factor, psx-spx; DuckStation takes JOY_BAUD x 8), so the reply is in the
 * receive register only then, and the controller's /ACK comes 450 cycles after (DuckStation
 * measured 6.8..13.7 us on hardware). PadTest DX shows both: "byte 1 took" 32 us at the
 * BIOS's 250 kHz, "/ACK after" 13.3 us. Fast keeps the old timing: the reply at once, the
 * /ACK 535 cycles later. Memory card transfers keep the old timing in both. */
#define SIO_ACK_PAD		450
static int sio_rx_due;		/* Accurate: the byte in flight ends at the next SIO event */
static int sio_ack_due;	/* ... and then this many cycles to its /ACK, or 0 for none */

static unsigned int sio_byte_cycles(void)
{
	static const unsigned int factor[4] = { 1, 1, 16, 64 };
	unsigned int baud = BaudReg ? BaudReg : 0x88;
	return baud * factor[ModeReg & 3] * 8;
}

/* A controller byte has gone out and its reply is in buf[0]: when does it arrive, and is
 * there an /ACK (an IRQ, and the next byte) after it */
static void sio_pad_byte(int ack)
{
	if (sioTiming == SIO_TIMING_ACCURATE) {
		StatReg &= ~RX_RDY;
		sio_rx_due = 1;
		sio_ack_due = ack ? SIO_ACK_PAD : 0;
		set_event(PSXINT_SIO, sio_byte_cycles());
		return;
	}
	StatReg |= RX_RDY;
	if (ack)
		set_event(PSXINT_SIO, SIO_CYCLES);
}

void sioWrite8(unsigned char value) {
	int more_data = 0;
#ifdef PAD_LOG
	PAD_LOG("sio write8 %x\n", value);
#endif
	PERF_INC(sio_write8);
	/* A controller or multitap transfer: each byte goes to the device on the port until it
	 * stops acknowledging (src/wii/PadSSSPSX.c). The device decides how long its reply is;
	 * it used to come from the ID byte here, and a byte after the address byte that was
	 * not a command (bit 6 clear) ended the transfer without a reply. */
	if (padst) {
		int ack;
		buf[0] = SSS_PortByte(padport, value, &ack);
		parp = bufcount = 0;
		if (!ack)
			padst = 0;
		sio_pad_byte(ack);
		return;
	}

	switch (mcdst) {
		case 1:
			set_event(PSXINT_SIO, SIO_CYCLES);
			if (rdwr) { parp++; return; }
			parp = 1;
			switch (value) {
				case 0x52: rdwr = 1; break;
				case 0x57: rdwr = 2; break;
				default: mcdst = 0;
			}
			return;
		case 2: // address H
			set_event(PSXINT_SIO, SIO_CYCLES);
			adrH = value;
			*buf = 0;
			parp = 0;
			bufcount = 1;
			mcdst = 3;
			return;
		case 3: // address L
			set_event(PSXINT_SIO, SIO_CYCLES);
			adrL = value;
			*buf = adrH;
			parp = 0;
			bufcount = 1;
			mcdst = 4;
			return;
		case 4:
			set_event(PSXINT_SIO, SIO_CYCLES);
			parp = 0;
			switch (rdwr) {
				case 1: // read
					buf[0] = 0x5c;
					buf[1] = 0x5d;
					buf[2] = adrH;
					buf[3] = adrL;
					switch (CtrlReg & 0x2002) {
						case 0x0002:
							memcpy(&buf[4], Mcd1Data + (adrL | (adrH << 8)) * 128, 128);
							break;
						case 0x2002:
							memcpy(&buf[4], Mcd2Data + (adrL | (adrH << 8)) * 128, 128);
							break;
					}
					{
					char xor = 0;
					int i;
					for (i = 2; i < 128 + 4; i++)
						xor ^= buf[i];
					buf[132] = xor;
					}
					buf[133] = 0x47;
					bufcount = 133;
					break;
				case 2: // write
					buf[0] = adrL;
					buf[1] = value;
					buf[129] = 0x5c;
					buf[130] = 0x5d;
					buf[131] = 0x47;
					bufcount = 131;
					break;
			}
			mcdst = 5;
			return;
		case 5:
			parp++;
			if ((rdwr == 1 && parp == 132) ||
			    (rdwr == 2 && parp == 129)) {
				// clear "new card" flags
				if (CtrlReg & 0x2000)
					cardh2[1] &= ~8;
				else
					cardh1[1] &= ~8;
			}
			if (rdwr == 2) {
				if (parp < 128) buf[parp + 1] = value;
			}
			set_event(PSXINT_SIO, SIO_CYCLES);
			return;
	}

	/* The first byte of a transfer: 81h addresses the memory card, anything else a controller.
	 * A memory card answers 81h only (psx-spx, Mednafen, DuckStation): 82h..84h address the
	 * cards in a multitap's slots B..D, which WiiStation does not have. */
	if (value == 0x81) {
		if (CtrlReg & 0x2000)
		{
			if (!McdInserted(2))
				goto no_device;
			memcpy(buf, cardh2, 4);
		}
		else
		{
			if (!McdInserted(1))
				goto no_device;
			memcpy(buf, cardh1, 4);
		}
		StatReg |= RX_RDY;
		parp = 0;
		bufcount = 3;
		mcdst = 1;
		rdwr = 0;
		set_event(PSXINT_SIO, SIO_CYCLES);
		return;
	}
	if ((value & 0xf0) != 0x80) {
		int ack, port = (CtrlReg & 0x2000) ? 1 : 0;
		if (!port)
			PERF_INC(sio_start);
		buf[0] = SSS_PortStart(port, value, &ack);
		parp = bufcount = 0;
		if (ack) {
			padst = 1;
			padport = port;
		}
		sio_pad_byte(ack);
		return;
	}
no_device:
	StatReg |= RX_RDY;
	buf[0] = 0xff;
	parp = 0;
	bufcount = 0;
}

void sioWriteCtrl16(unsigned short value) {
	PERF_INC(sio_ctrl16);
	CtrlReg = value & ~RESET_ERR;
	if (value & RESET_ERR) StatReg &= ~IRQ;
	if ((CtrlReg & SIO_RESET) || !(CtrlReg & DTR)) {
		padst = 0; mcdst = 0; parp = 0;
		sio_rx_due = sio_ack_due = 0;
		StatReg = TX_RDY | TX_EMPTY;
		psxRegs.interrupt &= ~(1 << PSXINT_SIO);
	}
}

unsigned char sioRead8() {
	unsigned char ret = 0;

	PERF_INC(sio_read8);
	if ((StatReg & RX_RDY)/* && (CtrlReg & RX_PERM)*/) {
//		StatReg &= ~RX_OVERRUN;
		ret = buf[parp];
		if (parp == bufcount) {
			StatReg &= ~RX_RDY;		// Receive is not Ready now
			if (mcdst == 5) {
				mcdst = 0;
				if (rdwr == 2) {
					switch (CtrlReg & 0x2002) {
						case 0x0002:
							mcd_writer_edit_begin();
							memcpy(Mcd1Data + (adrL | (adrH << 8)) * 128, &buf[1], 128);
							mcd_writer_edit_end();
							mcd1Written = 1;
							perf_mcd_write(1);
							break;
						case 0x2002:
							mcd_writer_edit_begin();
							memcpy(Mcd2Data + (adrL | (adrH << 8)) * 128, &buf[1], 128);
							mcd_writer_edit_end();
							mcd2Written = 1;
							perf_mcd_write(2);
							break;
					}
				}
			}
			if (mcdst == 1) {
				mcdst = 2;
				StatReg|= RX_RDY;
			}
		}
	}

#ifdef PAD_LOG
	PAD_LOG("sio read8 ;ret = %x\n", ret);
#endif
	return ret;
}

void netError() {
	ClosePlugins();
	SysMessage(_("Connection closed!\n"));

	CdromId[0] = '\0';
	CdromLabel[0] = '\0';

	SysRunGui();
}

void sioInterrupt() {
#ifdef PAD_LOG
	PAD_LOG("Sio Interrupt (CP0.Status = %x)\n", psxRegs.CP0.n.Status);
#endif
	if (sio_rx_due) {   /* SioTiming Accurate: the byte has arrived; its /ACK follows */
		sio_rx_due = 0;
		StatReg |= RX_RDY;
		if (sio_ack_due)
			set_event(PSXINT_SIO, sio_ack_due);
		return;
	}
	PERF_INC(sio_irq);
//	SysPrintf("Sio Interrupt\n");
	if (!(StatReg & IRQ)) {
		StatReg |= IRQ;
		psxHu32ref(0x1070) |= SWAPu32(0x80);
	}
}

/* The file one card lives in, as the settings say now: for LoadMcd only, a slot keeps its file (mcdFile). Per game it
 * carries the serial of the game's disc 1 (card_set.h), so each game has its own card on all its discs; shared, it has a fixed
 * name that every game opens. Card 2's shared name stays "slot2.mcd" and card 1's per-game name stays
 * "<CdromId>.mcd", so nobody's existing card is left behind by this setting. */
static int mcd_track_n = -1;   /* below: a chained autoboot's card files */

/* A chain's cards live in <saves>/chain/, never in the player's own files: it deletes
 * them when it ends (mcd_track_delete), and once took the player's real saves with it */
static const char *McdSubDir(void) { return mcd_track_n >= 0 ? "/chain" : ""; }

static void McdFileName(char *out, int size, int mcd, const char *dir, const char *serial)
{
	int perGame = memCardFile[mcd - 1] == MEMCARDFILE_PER_GAME;
	const char *chain = McdSubDir();
	if (mcd == 1)
		snprintf(out, size, perGame ? "%s%s/%s.mcd" : "%s%s/shared1.mcd", dir, chain, serial);
	else
		snprintf(out, size, perGame ? "%s%s/%s-2.mcd" : "%s%s/slot2.mcd", dir, chain, serial);
}

/* A chained autoboot (src/wii/GamecubeMain.cpp) deletes, when it ends, every memory card
 * file its games loaded: it runs on a development card, and it should leave the
 * next chain the same fresh start it had. Off until mcd_track_begin(). The files are in
 * <saves>/chain/ (McdFileName), so a player's own cards are never loaded or deleted. */
#define MCD_TRACK_MAX 32
static char mcd_track_name[MCD_TRACK_MAX][256];

void mcd_track_begin(void)
{
	if (mcd_track_n < 0)
		mcd_track_n = 0;
}

static void mcd_track_note(const char *name)
{
	int i;
	if (mcd_track_n < 0)
		return;
	for (i = 0; i < mcd_track_n; i++)
		if (!strcmp(mcd_track_name[i], name))
			return;
	if (mcd_track_n < MCD_TRACK_MAX)
		snprintf(mcd_track_name[mcd_track_n++], sizeof mcd_track_name[0], "%s", name);
}

void mcd_track_delete(void)
{
	int i;
	mcd_writer_flush();   /* a write still queued would bring a deleted file back */
	mcd_writer_forget(1);
	mcd_writer_forget(2);
	for (i = 0; i < mcd_track_n; i++)
		remove(mcd_track_name[i]);
	mcd_track_n = -1;
	mcdFile[0].dev = mcdFile[1].dev = NULL;   /* the slots' files are gone */
}

static char *McdData(int mcd) { return mcd == 1 ? &Mcd1Data[0] : &Mcd2Data[0]; }

/* The queued card writes, from the menu: the device removal thread rests meanwhile, as for any other write
 * (in a game it rests all the time: PlayGame_run) */
static int McdFlushFromMenu(void)
{
	int unsaved;
	card_watch_pause();
	unsaved = mcd_writer_flush();
	card_watch_resume();
	return unsaved;
}

static void McdBlank(char *card)
{
	int i;
	memset(card, 0, MCD_SIZE);
	card[0] = 'M';
	card[1] = 'C';
	card[127] = 0x0E;
	for (i = 1; i < 16; i++)   /* 15 free blocks */
		card[i * 128] = card[i * 128 + 127] = 0xA0;
}

static void McdMarkNew(int mcd)
{
	if (mcd == 1) cardh1[1] |= 8;
	else          cardh2[1] |= 8;
}

/* A card's file into data. fileBrowser_CARD_readFile (a GameCube card) says ..._NO_FILE only when the
 * card was read and has no such file. */
static int McdReadFile(const save_device *dev, fileBrowser_file file, char *data)
{
	int n;

	if (!dev->readFile) {
		card_watch_pause();
		n = mcd_file_read(file.name, data);
		card_watch_resume();
		return n;
	}
	n = dev->readFile(&file, data, MCD_SIZE);
	return n == MCD_SIZE ? MCD_FILE_READ : n == FILE_BROWSER_ERROR_NO_FILE ? MCD_FILE_NONE : MCD_FILE_UNREADABLE;
}

/* ---- one card for all discs of a game (card_set.h), on SD and USB ----
 *
 * The discs used to have a card file each. The first load puts their saves into the game's card (mcd_join.h) and keeps
 * a file it took saves from, or changed, as <its name>-old1.mcd. No file is ever deleted, and none is written over: new
 * contents are whole and read back before any file gets another name, so a cut at any point leaves every save in a
 * file that the next load reads. */

int mcd_joined;

/* <serial>.set beside the cards says whose card a disc uses. Without it, the disc would get a new, blank card on the
 * day disc 1's image is gone, renamed or cannot be read. Written for every disc of a set, before anything is joined. */
static void McdLinkName(char *out, int size, const char *dir, const char *serial)
{
	snprintf(out, size, "%s%s/%s.set", dir, McdSubDir(), serial);
}

/* The serial in the file; 0: there is no such file, or it holds none */
static int McdLinkRead(const char *name, char serial[CARD_SET_SERIAL])
{
	char *text = ws_file_read(name, 10, 200, NULL, WS_FILE_NUL | WS_FILE_RECOVER);
	int ok = text && sscanf(text, "%9[A-Z0-9]", serial) == 1 && strlen(serial) == 9 && text[9] == '\n';
	free(text);
	return ok;
}

/* Writes the links of the set's discs, or, when there is no set, makes it from the link of the disc in the drive.
 * Returns the discs (bits, by set->serial) that have a link: another one's card must not be joined. */
static unsigned int McdLinkDiscs(const char *dir, card_set *set)
{
	char name[256], serial[CARD_SET_SERIAL], text[120];
	unsigned int linked = 0;
	int i;

	if (!set->n) {
		McdLinkName(name, sizeof name, dir, CdromId);
		if (!CdromId[0] || !McdLinkRead(name, serial) || !strcmp(serial, CdromId))
			return 0;
		perf_event("mcdlink", perf_vblank_now(), "id=%s card=%s\n", CdromId, serial);
		mcd_track_note(name);
		strcpy(set->serial[0], serial);
		snprintf(set->serial[1], sizeof set->serial[1], "%s", CdromId);
		set->n = 2;
		return 1 << 1;
	}
	for (i = 1; i < set->n; i++) {
		McdLinkName(name, sizeof name, dir, set->serial[i]);
		mcd_track_note(name);
		if (!McdLinkRead(name, serial) || strcmp(serial, set->serial[0])) {
			snprintf(text, sizeof text, "%s\nThis disc's saves are in the memory card of the game's disc 1, %s.mcd\n", set->serial[0], set->serial[0]);
			ws_mkdirs(name);
			if (ws_file_write_atomic(name, text, strlen(text)))
				continue;
		}
		linked |= 1u << i;
	}
	return linked;
}

/* The name to keep a card file under: <name>-old1.mcd, or the next number that is free. 0: there is none. */
static int McdOldName(char *out, int size, const char *name)
{
	const int stem = (int)strlen(name) - 4;   /* less ".mcd" */
	struct stat st;
	int i;
	for (i = 1; i < 100 && snprintf(out, size, "%.*s-old%d.mcd", stem, name, i) < size; i++)
		if (stat(out, &st) != 0 && errno == ENOENT) {
			mcd_track_note(out);
			return 1;
		}
	return 0;
}

static int McdKeepOld(const char *name)
{
	char old[256];
	return McdOldName(old, sizeof old, name) && !rename(name, old);
}

/* The game's card file gets the joined card; it and the disc's file are kept under their old names. 1: done. 0: not, and
 * both files are as they were. -1: not finished and not undone either; the joined card is whole beside the file's
 * name, and the next load puts it there. */
static int McdPutJoined(const char *name, const char *disc, const char *joined, char *scratch)
{
	char old[256], discOld[256], tmp[300];

	if (!McdOldName(old, sizeof old, name) || !McdOldName(discOld, sizeof discOld, disc) ||
	    !mcd_file_prepare(name, joined, tmp, sizeof tmp, scratch))
		return 0;
	if (!rename(name, old)) {
		if (!rename(disc, discOld)) {
			if (ws_atomic_recover(name) == 1)
				return 1;
			if (rename(discOld, disc))
				return -1;
		}
		if (rename(old, name))
			return -1;
	}
	remove(tmp);
	return 0;
}

/* The game's card for the disc in the drive: into the slot, with the saves of the discs' own files. One disc after the
 * other, each of them whole or not at all; a disc whose card cannot be joined keeps it, and goes on with it. */
static int McdLoadSet(int mcd, const card_set *set, unsigned int linked)
{
	const save_device *dev = mcdFile[mcd - 1].dev;
	fileBrowser_file *file = &mcdFile[mcd - 1].file;
	char *card = McdData(mcd), *other = malloc(2 * MCD_SIZE), *joined = other + MCD_SIZE;
	char disc[256];
	int i, result, own = 0;

	if (!other)
		return MCD_FILE_UNREADABLE;   /* no memory to look at the discs' cards: no card, rather than one without their saves */
	result = mcd_file_read(file->name, card);
	for (i = 1; i < set->n; i++) {
		int how = MCD_JOIN_APART, done = 0, r;
		McdFileName(disc, sizeof disc, mcd, dev->dir->name, set->serial[i]);
		r = mcd_file_read(disc, other);
		if (r == MCD_FILE_NONE)
			continue;
		if (r == MCD_FILE_READ && result != MCD_FILE_UNREADABLE && (linked >> i & 1)) {
			if (result == MCD_FILE_NONE)
				McdBlank(card);
			memcpy(joined, card, MCD_SIZE);
			how = mcd_join(joined, other);
			if (how != MCD_JOIN_APART)
				done = result == MCD_FILE_NONE ? !rename(disc, file->name)   /* the game has no card yet: this is it */
				     : how == MCD_JOIN_SAME ? McdKeepOld(disc) : McdPutJoined(file->name, disc, joined, other);
		}
		perf_event("mcdjoin", perf_vblank_now(), "card=%d from=%s to=%s %s\n", mcd, disc, file->name, done < 0 ? "not finished" :
		           !done ? "kept apart" : how == MCD_JOIN_SAME ? "nothing new" : "joined");
		if (done > 0) {
			memcpy(card, joined, MCD_SIZE);
			result = MCD_FILE_READ;
			mcd_joined |= MCD_JOINED_FILES;
		} else if (done < 0)
			result = MCD_FILE_UNREADABLE;
		else if (!strcmp(set->serial[i], CdromId))
			own = i;
		else
			mcd_joined |= MCD_JOINED_OTHER_APART;
	}
	free(other);
	if (own) {
		mcd_joined |= MCD_JOINED_APART;
		McdFileName(file->name, sizeof file->name, mcd, dev->dir->name, CdromId);
		mcd_track_note(file->name);
		result = mcd_file_read(file->name, card);
	}
	return result;
}

int LoadMcd(int mcd, const save_device *dev, const card_set *set) {
	fileBrowser_file *file = &mcdFile[mcd - 1].file;
	card_set game = { 0 };
	unsigned int linked = 0;
	int result, apart = 0;

	if (mcd_writer_unsaved())
		McdFlushFromMenu();   /* the last try for the save this slot still holds, into its own game's file */
	mcd_writer_forget(mcd);
	*(mcd == 1 ? &mcd1Written : &mcd2Written) = 0;
	mcd_unreadable &= ~mcd;   /* that was the last file */
	mcdFile[mcd - 1].dev = dev;
	card_watch_pause();   /* the device removal thread rests, as for any other card file work */
	if (memCardFile[mcd - 1] == MEMCARDFILE_PER_GAME) {
		/* A GameCube card is written in place and has little room: nothing is joined there */
		if (!dev->readFile) {
			game = *set;
			linked = McdLinkDiscs(dev->dir->name, &game);
		}
		apart = !game.n && set->several && set->n != 1;   /* n 1: one serial on every disc, so one card anyway */
	}
	*file = *dev->dir;
	McdFileName(file->name, sizeof file->name, mcd, dev->dir->name, game.n ? game.serial[0] : CdromId);
	mcd_track_note(file->name);
	McdMarkNew(mcd);

	result = game.n > 1 ? McdLoadSet(mcd, &game, linked) : McdReadFile(dev, *file, McdData(mcd));
	card_watch_resume();
	/* On a GameCube card every disc has its own, so that is told once: when the disc's card is made */
	if (apart && (!dev->readFile || result == MCD_FILE_NONE))
		mcd_joined |= MCD_JOINED_APART;
	perf_event("mcdload", perf_vblank_now(), "card=%d result=%s file=%s\n", mcd,
	           result == MCD_FILE_READ ? "read" : result == MCD_FILE_NONE ? "new" : "unreadable", file->name);
	if (result != MCD_FILE_READ)
		McdBlank(McdData(mcd));   /* nothing of the last game's card, or of half a file */
	if (result == MCD_FILE_UNREADABLE)
		mcd_unreadable |= mcd;
	if (result == MCD_FILE_NONE && !SaveMcd(mcd))
		mcd_writer_forget(mcd);   /* no save of the player's is in it: the first one is tried, and reported, again */
	return result;
}

/* The HLE BIOS's card writes (psxbios.c: every write(), _card_write and directory change) used to write the
 * whole 128 KB card file on the emulator thread: 70-130 ms each on the bench Wii, longer than the ~75 ms of
 * sound the output queue holds, so each one was a gap in the sound (Spyro at the title, perf.log "dryev:"
 * 2026-12-15: two 72-96 ms dry runs, the vblank before 131 ms long). Now SD and USB cards go through the
 * card writer (mcd_writer.h); a GameCube memory card in slot A/B is still written in place.
 *
 * go() flushes the writer at the end of the Execute loop (GamecubeMain.cpp), so no write goes on beside the
 * menu, a game change, exit or power off. */
int SaveMcdByNum(int mcd) {
	if (mcd != 1 && mcd != 2)
		return -1;   /* card 1 or 2 only: anything else used to save "card 0" from no data, synchronously */
	if (!McdDevice(mcd) || (mcd_unreadable & mcd))
		return -1;
	if (McdDevice(mcd)->writeFile)
		return SaveMcd(mcd);
	PERF_INC(mcd_queued);
	mcd_writer_save(mcd, mcdFile[mcd - 1].file.name, McdData(mcd));
	return 1;
}

int SaveMcd(int mcd) {
	const save_device *dev = mcdFile[mcd - 1].dev;
	fileBrowser_file file = mcdFile[mcd - 1].file;
	unsigned long long t0;
	int ret;

	if (!dev || (mcd_unreadable & mcd))
		return 0;
	if (!dev->writeFile) {
		mcd_writer_save(mcd, file.name, McdData(mcd));
		return !(McdFlushFromMenu() & mcd);   /* card 1 is bit 0, card 2 bit 1 */
	}
	t0 = perf_now_us();
	ret = dev->writeFile(&file, McdData(mcd), MCD_SIZE) == MCD_SIZE;
	PERF_INC(mcd_saves);
	PERF_ADD(mcd_save_us, perf_now_us() - t0);
	if (!ret) PERF_INC(mcd_fails);
	perf_mcd_file(mcd, file.name, ret, (unsigned)((perf_now_us() - t0) / 1000));   /* the "mcd:" burst line */
	(void)t0;
	return ret;
}

void FormatMcd(int mcd) {
	mcd_writer_edit_begin();
	McdBlank(McdData(mcd));
	mcd_writer_edit_end();
	McdMarkNew(mcd);
	SaveMcdByNum(mcd);
}

void ConvertMcd(char *mcd, char *data) {
	/*FILE *f;
	int i=0;
	int s = MCD_SIZE;

	if (strstr(mcd, ".gme")) {
		f = fopen(mcd, "wb");
		if (f != NULL) {
			fwrite(data-3904, 1, MCD_SIZE+3904, f);
			fclose(f);
		}
		f = fopen(mcd, "r+");
		s = s + 3904;
		fputc('1', f); s--;
		fputc('2', f); s--;
		fputc('3', f); s--;
		fputc('-', f); s--;
		fputc('4', f); s--;
		fputc('5', f); s--;
		fputc('6', f); s--;
		fputc('-', f); s--;
		fputc('S', f); s--;
		fputc('T', f); s--;
		fputc('D', f); s--;
		for(i=0;i<7;i++) {
			fputc(0, f); s--;
		}
		fputc(1, f); s--;
		fputc(0, f); s--;
		fputc(1, f); s--;
		fputc('M', f); s--;
		fputc('Q', f); s--;
		for(i=0;i<14;i++) {
			fputc(0xa0, f); s--;
		}
		fputc(0, f); s--;
		fputc(0xff, f);
		while (s-- > (MCD_SIZE+1)) fputc(0, f);
		fclose(f);
	} else if(strstr(mcd, ".mem") || strstr(mcd,".vgs")) {
		f = fopen(mcd, "wb");
		if (f != NULL) {
			fwrite(data-64, 1, MCD_SIZE+64, f);
			fclose(f);
		}
		f = fopen(mcd, "r+");
		s = s + 64;
		fputc('V', f); s--;
		fputc('g', f); s--;
		fputc('s', f); s--;
		fputc('M', f); s--;
		for(i=0;i<3;i++) {
			fputc(1, f); s--;
			fputc(0, f); s--;
			fputc(0, f); s--;
			fputc(0, f); s--;
		}
		fputc(0, f); s--;
		fputc(2, f);
		while (s-- > (MCD_SIZE+1)) fputc(0, f);
		fclose(f);
	} else {
		f = fopen(mcd, "wb");
		if (f != NULL) {
			fwrite(data, 1, MCD_SIZE, f);
			fclose(f);
		}
	}*/
}

//void GetMcdBlockInfo(int mcd, int block, McdBlock *Info) {
//	char *data = NULL, *ptr, *str;
//	unsigned short clut[16];
//	int i, x;
//
//	memset(Info, 0, sizeof(McdBlock));
//
//	str = Info->Title;
//
//	if (mcd == 1) data = Mcd1Data;
//	if (mcd == 2) data = Mcd2Data;
//
//	ptr = data + block * 8192 + 2;
//
//	Info->IconCount = *ptr & 0x3;
//
//	ptr+= 2;
//
//	i=0;
//	memcpy(Info->sTitle, ptr, 48*2);
//
//	for (i=0; i < 48; i++) {
//		unsigned short c = *(ptr) << 8;
//		c|= *(ptr+1);
//		if (!c) break;
//
//		// Convert ASCII characters to half-width
//		if (c >= 0x8281 && c <= 0x829A)
//			c = (c - 0x8281) + 'a';
//		else if (c >= 0x824F && c <= 0x827A)
//			c = (c - 0x824F) + '0';
//		else if (c == 0x8140) c = ' ';
//		else if (c == 0x8143) c = ',';
//		else if (c == 0x8144) c = '.';
//		else if (c == 0x8146) c = ':';
//		else if (c == 0x8147) c = ';';
//		else if (c == 0x8148) c = '?';
//		else if (c == 0x8149) c = '!';
//		else if (c == 0x815E) c = '/';
//		else if (c == 0x8168) c = '"';
//		else if (c == 0x8169) c = '(';
//		else if (c == 0x816A) c = ')';
//		else if (c == 0x816D) c = '[';
//		else if (c == 0x816E) c = ']';
//		else if (c == 0x817C) c = '-';
//		else {
//			c = ' ';
//		}
//
//		str[i] = c;
//		ptr+=2;
//	}
//	str[i] = 0;
//
//	ptr = data + block * 8192 + 0x60; // icon palete data
//
//	for (i=0; i<16; i++) {
//		clut[i] = *((unsigned short*)ptr);
//		ptr+=2;
//	}
//
//	for (i=0; i<Info->IconCount; i++) {
//		short *icon = &Info->Icon[i*16*16];
//
//		ptr = data + block * 8192 + 128 + 128 * i; // icon data
//
//		for (x=0; x<16*16; x++) {
//			icon[x++] = clut[*ptr & 0xf];
//			icon[x]   = clut[*ptr >> 4];
//			ptr++;
//		}
//	}
//
//	ptr = data + block * 128;
//
//	Info->Flags = *ptr;
//
//	ptr+= 0xa;
//	strncpy(Info->ID, ptr, 12);
//	Info->ID[12] = 0;
//	ptr+= 12;
//	strncpy(Info->Name, ptr, 16);
//}

/* Called from psxHwReset(). Puts the port back as it is at power-on: nothing reset it before,
 * so a game started while the last one was part way through a pad or card transfer. */
void sioReset(void) {
#ifdef PERF_PROF
	g_carry.sio[0] = StatReg;
	g_carry.sio[1] = CtrlReg;
	g_carry.sio[2] = padst;
	g_carry.sio[3] = parp;
#endif
	memset(buf, 0, sizeof(buf));
	StatReg = TX_RDY | TX_EMPTY;
	ModeReg = CtrlReg = BaudReg = 0;
	bufcount = parp = mcdst = rdwr = padst = 0;
	sio_rx_due = sio_ack_due = 0;
	adrH = adrL = 0;
	memset(&pad, 0, sizeof(pad));
}

int sioFreeze(gzFile f, int Mode) {
	char Unused[4096];

	gzfreezel(buf);
	gzfreezel(&StatReg);
	gzfreezel(&ModeReg);
	gzfreezel(&CtrlReg);
	gzfreezel(&BaudReg);
	gzfreezel(&bufcount);
	gzfreezel(&parp);
	gzfreezel(&mcdst);
	gzfreezel(&rdwr);
	gzfreezel(&adrH);
	gzfreezel(&adrL);
	gzfreezel(&padst);
	/* Taken from the old padding, so the size stays: "SIOT", the port of the controller
	 * transfer, and SioTiming Accurate's byte in flight. Older states hold stack garbage
	 * there (it was never cleared), hence the tag. */
	if (Mode == 1) {
		memset(Unused, 0, sizeof(Unused));
		memcpy(Unused, "SIOT", 4);
		Unused[4] = (char)padport;
		Unused[5] = (char)sio_rx_due;
		memcpy(&Unused[8], &sio_ack_due, sizeof(sio_ack_due));
	}
	gzfreezel(Unused);
	if (Mode == 0 && !memcmp(Unused, "SIOT", 4)) {
		padport = Unused[4] & 1;
		sio_rx_due = Unused[5];
		memcpy(&sio_ack_due, &Unused[8], sizeof(sio_ack_due));
	}

	return 0;
}
