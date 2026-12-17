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
* Miscellaneous functions, including savestates and CD-ROM loading.
*/

#include <assert.h>
#include <sys/stat.h>   /* StateSlotInfo: when a slot was saved */
#include "psxcommon.h"
#include "misc.h"
#include "cdrom.h"
#include "psxhw.h"
#include "mdec.h"
#include "ppf.h"
#include "gpu.h"
#include "../wii/wiiSXconfig.h"
#include "../wii/ws_paths.h"   /* statespath */
#include "../features/achievements/achievements.h"
#include "../wii/fileBrowser/fileBrowser-libfat.h"

#include "../plugins/dfsound/externals.h"
#include "../features/disc/database.h"
#include "../wii/perf_prof.h"
#include "../wii/mem2_manager.h"   /* save-state buffers */
#include "../features/disc/cd_boot.h"        /* the one SYSTEM.CNF reader and serial rule */

int Log = 0;

char CdromId[10];
char debugInfo[256];
char CdromLabel[33];

/* The file the player picked ("sd:/wiistation/isos/Game.m3u": the playlist itself, as the explorer lists it), for
 * cd_game_id's name rule. Set by the loaders (GamecubeMain.cpp) before the disc is read. */
static char gamePath[256];

void CdromSetGamePath(const char *path)
{
	snprintf(gamePath, sizeof gamePath, "%s", path ? path : "");
}

const char *CdromGetGamePath(void)
{
	return gamePath;
}

/* PSX Executable types */
#define PSX_EXE     1
#define CPE_EXE     2
#define COFF_EXE    3
#define INVALID_EXE 4

#define ISODCL(from, to) (to - from + 1)

struct iso_directory_record {
	char length			[ISODCL (1, 1)]; /* 711 */
	char ext_attr_length		[ISODCL (2, 2)]; /* 711 */
	char extent			[ISODCL (3, 10)]; /* 733 */
	char size			[ISODCL (11, 18)]; /* 733 */
	char date			[ISODCL (19, 25)]; /* 7 by 711 */
	char flags			[ISODCL (26, 26)];
	char file_unit_size		[ISODCL (27, 27)]; /* 711 */
	char interleave			[ISODCL (28, 28)]; /* 711 */
	char volume_sequence_number	[ISODCL (29, 32)]; /* 723 */
	unsigned char name_len		[ISODCL (33, 33)]; /* 711 */
	char name			[1];
};

void mmssdd( char *b, char *p )
{
	int m, s, d;
	int block = SWAP32(*((uint32_t*) b));

	block += 150;
	m = block / 4500;			// minutes
	block = block - m * 4500;	// minutes rest
	s = block / 75;				// seconds
	d = block - s * 75;			// seconds rest

	m = ((m / 10) << 4) | m % 10;
	s = ((s / 10) << 4) | s % 10;
	d = ((d / 10) << 4) | d % 10;

	p[0] = m;
	p[1] = s;
	p[2] = d;
}

#define incTime() \
	time[0] = btoi(time[0]); time[1] = btoi(time[1]); time[2] = btoi(time[2]); \
	time[2]++; \
	if(time[2] == 75) { \
		time[2] = 0; \
		time[1]++; \
		if (time[1] == 60) { \
			time[1] = 0; \
			time[0]++; \
		} \
	} \
	time[0] = itob(time[0]); time[1] = itob(time[1]); time[2] = itob(time[2]);

#define READTRACK() \
	if (CDR_readTrack(time) == 0) return -1; \
	buf = (void *)CDR_getBuffer(); \
	if (buf == NULL) return -1; \
	/*else CheckPPFCache((u8 *)buf, time[0], time[1], time[2]);*/

#define READDIR(_dir) \
	READTRACK(); \
	memcpy(_dir, buf + 12, 2048); \
 \
	incTime(); \
	READTRACK(); \
	memcpy(_dir + 2048, buf + 12, 2048);

static void events_restore(void)
{
	int i;
	for (i = 0; i < PSXINT_COUNT; i++)
		event_cycles[i] = psxRegs.intCycle[i].sCycle + psxRegs.intCycle[i].cycle;

	event_cycles[PSXINT_RCNT] = psxNextsCounter + psxNextCounter;
	psxRegs.interrupt |=  1 << PSXINT_RCNT;
	psxRegs.interrupt &= (1 << PSXINT_COUNT) - 1;
	/* next_interupt still held the running game's next event, from before the load: events
	 * could be handled late until it came round. Now the next slice looks at every event. */
	next_interupt = psxRegs.cycle;
}

int GetCdromFile(u8 *mdir, u8 *time, char *filename) {
	struct iso_directory_record *dir;
	int retval = -1;
	u8 ddir[4096];
	u8 *buf;
	int i;

	// only try to scan if a filename is given
	if (!strlen(filename)) return -1;

	i = 0;
	while (i < 4096) {
		dir = (struct iso_directory_record*) &mdir[i];
		if (dir->length[0] == 0) {
			return -1;
		}
		i += (u8)dir->length[0];

		if (dir->flags[0] & 0x2) { // it's a dir
			if (!strnicmp((char *)&dir->name[0], filename, dir->name_len[0])) {
				if (filename[dir->name_len[0]] != '\\') continue;

				filename += dir->name_len[0] + 1;

				mmssdd(dir->extent, (char *)time);
				READDIR(ddir);
				i = 0;
				mdir = ddir;
			}
		} else {
			if (!strnicmp((char *)&dir->name[0], filename, strlen(filename))) {
				mmssdd(dir->extent, (char *)time);
				retval = 0;
				break;
			}
		}
	}
	return retval;
}

static void SetBootRegs(u32 pc, u32 gp, u32 sp)
{
	//printf("%s %08x %08x %08x\n", __func__, pc, gp, sp);
	psxCpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);

	psxRegs.pc = pc;
	psxRegs.GPR.n.gp = gp;
	psxRegs.GPR.n.sp = sp ? sp : 0x801fff00;
	psxRegs.GPR.n.fp = psxRegs.GPR.n.sp;

	psxRegs.GPR.n.t0 = psxRegs.GPR.n.sp; // mimic A(43)
	psxRegs.GPR.n.t3 = pc;

	psxCpu->Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
}

int BiosBootBypass() {
	struct CdrStat stat = { 0, 0, };
	assert(psxRegs.pc == 0x80030000);

	// no bypass if the lid is open
	CDR__getStatus(&stat);
	if (stat.Status & 0x10)
		return 0;

	// skip BIOS logos and region check
	psxCpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
	psxRegs.pc = psxRegs.GPR.n.ra;
	return 1;
}

static void getFromCnf(char *buf, const char *key, u32 *val)
{
	buf = strstr(buf, key);
	if (buf)
		buf = strchr(buf, '=');
	if (buf)
		*val = strtol(buf + 1, NULL, 16);
}

/* The disc's boot file, through the one parser (cd_boot.c): mdir is the root directory, time is set to the
 * file's first sector. 0: SYSTEM.CNF named it (b: its path and serial); 1: no SYSTEM.CNF, a PSX.EXE (b: the
 * fixed id); -1: neither, or the named file is not on the disc. Leaves nothing to read: callers READTRACK. */
static int find_boot_file(u8 *mdir, u8 *time, cd_boot *b)
{
	u8 *buf;

	if (GetCdromFile(mdir, time, "SYSTEM.CNF;1") == -1) {
		if (GetCdromFile(mdir, time, "PSX.EXE;1") == -1)
			return -1;
		cd_boot_psxexe(b);
		return 1;
	}
	READTRACK();
	if (!cd_boot_parse((char *)buf + 12, 2048, b))
		return -1;		/* no BOOT line */
	if (GetCdromFile(mdir, time, b->exe) == -1)
		return -1;		/* main executable not found */
	return 0;
}

int LoadCdrom() {
	EXE_HEADER tmpHead;
	struct iso_directory_record *dir;
	u8 time[4], *buf;
	u8 mdir[4096];

	if (!Config.HLE) {
		if (psxRegs.pc != 0x80030000) // BiosBootBypass'ed or custom BIOS?
			return 0;
		if (!LoadCdBios)
  	        psxRegs.pc = psxRegs.GPR.n.ra;
        return 0;
	}

	time[0] = itob(0); time[1] = itob(2); time[2] = itob(0x10);

	READTRACK();

	// skip head and sub, and go to the root directory record
	dir = (struct iso_directory_record*) &buf[12+156];

	mmssdd(dir->extent, (char*)time);

	READDIR(mdir);

	// SYSTEM.CNF's boot file, or an existing PSX.EXE when there is no SYSTEM.CNF
	{
		cd_boot boot;
		if (find_boot_file(mdir, time, &boot) < 0)
			return -1;
	}
	// Read the EXE-Header
	READTRACK();

	memcpy(&tmpHead, buf + 12, sizeof(EXE_HEADER));

	SetBootRegs(SWAP32(tmpHead.pc0), SWAP32(tmpHead.gp0), SWAP32(tmpHead.s_addr));

	tmpHead.t_size = SWAP32(tmpHead.t_size);
	tmpHead.t_addr = SWAP32(tmpHead.t_addr);

	psxCpu->Clear(tmpHead.t_addr, tmpHead.t_size / 4);
	//psxCpu->Reset();

	// Read the rest of the main executable
	while (tmpHead.t_size & ~2047) {
		void *ptr = (void *)PSXM(tmpHead.t_addr);

		incTime();
		READTRACK();

		if (ptr != NULL) memcpy(ptr, buf+12, 2048);

		tmpHead.t_size -= 2048;
		tmpHead.t_addr += 2048;
	}

	return 0;
}

int LoadCdromFile(const char *filename, EXE_HEADER *head, u8 *time_bcd_out) {
	struct iso_directory_record *dir;
	u8 time[4],*buf;
	u8 mdir[4096];
	char exename[256];
	const char *p1, *p2;
	u32 size, addr;
	void *mem;

	if (filename == INVALID_PTR)
		return -1;

	p1 = filename;
	if ((p2 = strchr(p1, ':')))
		p1 = p2 + 1;
	while (*p1 == '\\')
		p1++;
	snprintf(exename, sizeof(exename), "%s", p1);

	time[0] = itob(0); time[1] = itob(2); time[2] = itob(0x10);

	READTRACK();

	// skip head and sub, and go to the root directory record
	dir = (struct iso_directory_record *)&buf[12 + 156];

	mmssdd(dir->extent, (char*)time);

	READDIR(mdir);

	if (GetCdromFile(mdir, time, exename) == -1) return -1;

	READTRACK();
	incTime();

	memcpy(head, buf + 12, sizeof(EXE_HEADER));
	size = SWAP32(head->t_size);
	addr = SWAP32(head->t_addr);

	psxCpu->Clear(addr, size / 4);
	//psxCpu->Reset();

	psxRegs.ICache_valid = FALSE;

	while (size & ~2047) {
		READTRACK();
		incTime();

		mem = PSXM(addr);
		if (mem != INVALID_PTR)
			memcpy(mem, buf + 12, 2048);

		size -= 2048;
		addr += 2048;
	}
	if (time_bcd_out)
		memcpy(time_bcd_out, time, 3);

	return 0;
}

void CheckPsxType()
{
	if (
		/* Make sure Wild Arms SCUS-94608 is not detected as a PAL game. */
		((CdromId[0] == 's' || CdromId[0] == 'S') && (CdromId[2] == 'e' || CdromId[2] == 'E')) ||
		!strncmp(CdromId, "DTLS3035", 8) ||
		!strncmp(CdromId, "PBPX95001", 9) || // according to redump.org, these PAL
		!strncmp(CdromId, "PBPX95007", 9) || // discs have a non-standard ID;
		!strncmp(CdromId, "PBPX95008", 9))   // add more serials if they are discovered.
		Config.PsxType = PSX_TYPE_PAL; // pal
	else Config.PsxType = PSX_TYPE_NTSC; // ntsc
}

/* The disc's label and serial (CdromLabel, CdromId) from SYSTEM.CNF, and nothing else: no
 * region, hacks or PPF, so a disc swap may call it mid-game. 0, or -1 for no PS1 boot file. */
int CdromReadId(void) {
	struct iso_directory_record *dir;
	unsigned char time[4];
	char *buf;
	unsigned char mdir[4096];
	int i;

	time[0] = itob(0);
	time[1] = itob(2);
	time[2] = itob(0x10);

	/* Cleared first: a read that fails below must not leave the last game's serial behind (per-game settings,
	 * cards and the test oracle all key on it). */
	memset(CdromLabel, 0, sizeof(CdromLabel));
	memset(CdromId, 0, sizeof(CdromId));

	READTRACK();

	strncpy(CdromLabel, buf + 52, 32);

	// skip head and sub, and go to the root directory record
	dir = (struct iso_directory_record *)&buf[12 + 156];

	mmssdd(dir->extent, (char *)time);

	READDIR(mdir);

	/* The id is cd_game_id's (cd_boot.c), the function the explorer's cover uses too, so a game has one id
	 * everywhere (cover, Recent, settings, cards, states, achievement sets): the disc's standard serial
	 * ("SCUS94423", from the boot file's name), else the serial in the picked file's name, else the homebrew id
	 * (the boot file's first nine letters and digits, "SLUS99999" for none). */
	{
		cd_boot boot;
		char id[CD_ID_MAX];
		if (find_boot_file(mdir, time, &boot) < 0)
			return -1;		// no SYSTEM.CNF and PSX.EXE, no BOOT line, or the main executable is not there
#ifdef PERF_PROF
		{	/* perf.log "boot:": the first sectors of SYSTEM.CNF and the main executable, numbered as
			 * ISOreadTrack numbers them (cds_NN.bin), so the real BIOS's intro can be timed up to the
			 * first read of the game's own code (scripts/bios_intro.py). A root entry: no read here. */
			extern void perf_boot_files(int cnf, int exe);
			u8 ct[4];
			perf_boot_files(GetCdromFile(mdir, ct, "SYSTEM.CNF;1") == 0 ? MSF2SECT(ct[0], ct[1], btoi(ct[2])) : -1,
				MSF2SECT(time[0], time[1], btoi(time[2])));
		}
#endif
		cd_game_id(gamePath, &boot, id);
		memset(CdromId, 0, sizeof CdromId);		/* ids are at most 9 characters: nothing past the NUL is copied */
		memcpy(CdromId, id, strnlen(id, sizeof CdromId - 1));
	}

	if (CdromLabel[0] == ' ') {
		memcpy(CdromLabel, CdromId, 9);
	}
	SysPrintf(_("CD-ROM Label: %.32s\n"), CdromLabel);
	SysPrintf(_("CD-ROM ID: %.9s\n"), CdromId);
  for(i = 32; i>0; i--) {
    if(CdromLabel[i]==' ') {
      CdromLabel[i]=0;
    }
  }
  for(i = 9; i>0; i--) {
    if(CdromId[i]==' ') {
      CdromId[i]=0;
    }
    else
    {
        CdromId[i] = toupper((unsigned char)CdromId[i]);
    }
  }
	return 0;
}

int CheckCdrom() {
	FreePPFCache();
	if (CdromReadId() != 0)
		return -1;

	if (forceNTSC){
		Config.PsxType = PSX_TYPE_NTSC;
	}
	else if (Config.PsxAuto) { // autodetect system (pal or ntsc)
		CheckPsxType();
	}

	Apply_Hacks_Cdrom();

	// xjsxjs197 mem too small
	// BuildPPFCache();

	return 0;
}

static int PSXGetFileType(fileBrowser_file *f) {
    unsigned long current;
    u32 mybuf[2048];
    EXE_HEADER *exe_hdr;
    FILHDR *coff_hdr;

    current = f->offset;
    isoFile_seekFile(f, 0, FILE_BROWSER_SEEK_SET);
    isoFile_readFile(f, mybuf, 2048);
    isoFile_seekFile(f, current, FILE_BROWSER_SEEK_SET);

    exe_hdr = (EXE_HEADER *)mybuf;
    if (memcmp(exe_hdr->id,"PS-X EXE",8)==0)
        return PSX_EXE;

    if (mybuf[0]=='C' && mybuf[1]=='P' && mybuf[2]=='E')
        return CPE_EXE;

    coff_hdr = (FILHDR*)mybuf;
    if (coff_hdr->f_magic == 0x0162)
        return COFF_EXE;

    return INVALID_EXE;
}

/* TODO Error handling - return integer for each error case below, defined in an enum. Pass variable on return */
int Load(fileBrowser_file *exe) {

	EXE_HEADER tmpHead;
	int temp;
	int retval = 0;

	strncpy(CdromId, "Homebrew\0", 9);
	strncpy(CdromLabel, "Demo\0",  5);

	if (isoFile_readFile(exe, &temp, 4) != 4) {
		SysMessage(_("Error opening file: %s"), exe->name);
		retval = 0;
	} else {
  	exe->offset = 0;  //reset the offset back to 0
		int type = PSXGetFileType(exe);
		switch (type) {
			case PSX_EXE:
				isoFile_readFile(exe, &tmpHead, sizeof(EXE_HEADER));
				isoFile_seekFile(exe, 0x800, FILE_BROWSER_SEEK_SET);
				isoFile_readFile(exe, (void *)PSXM(SWAP32(tmpHead.t_addr)), SWAP32(tmpHead.t_size));
				SetBootRegs(SWAP32(tmpHead.pc0), SWAP32(tmpHead.gp0), SWAP32(tmpHead.s_addr));
				retval = 0;
				break;
			case CPE_EXE:
				SysMessage(_("CPE files not supported."));
				retval = -1;
				break;
			case COFF_EXE:
				SysMessage(_("COFF files not supported."));
				retval = -1;
				break;
			case INVALID_EXE:
				SysMessage(_("This file does not appear to be a valid PSX file."));
				retval = -1;
				break;
		}
	}
	return retval;
}

// STATES
void LoadingBar_open(void);
int LoadingBar_showBar(float percent, const char* string);
void LoadingBar_close(void);

/* Set by statetool.cpp around scripted saves and loads: no loading bar. It is drawn with raw
 * GX calls in the middle of a running game, which changes the GPU plugin's state -- and the
 * point of a scripted state is that nothing but the state changes. */
int state_quiet;
#define STATE_BAR(v, msg) do { if (!state_quiet) LoadingBar_showBar((v), (msg)); } while (0)
/* The box is open for the whole save or load, however it ends: SaveStateFile and LoadStateFile open
 * it and call the body, which has many early returns and so cannot close it itself. */
#define WITH_STATE_BOX(call) \
	do { int r_; if (!state_quiet) LoadingBar_open(); r_ = (call); if (!state_quiet) LoadingBar_close(); return r_; } while (0)
/* Bump this whenever the layout of anything a state holds changes, because the whole
 * file is read back as raw structs and a shifted field is silently wrong, not an error.
 * LoadState refuses a state whose header does not match and offers "load it anyway";
 * taking that offer on a state from another layout gives garbage, so the bump is what
 * makes the refusal happen at all.
 *
 *   STv4 -> STv5 (2026-09-22): cdrom.c grew cdr.Param from 8 bytes to the hardware's 16,
 *                              which moves every field after it in the CD struct.
 *
 * What a bump breaks: every save state written by an older build of WiiStation, and by
 * upstream PCSX builds that still use the older header. Memory cards are a separate
 * format and are not affected. */
const char PcsxHeader[32] = "STv5 PCSX 3.0";
char* statespath = WS_REL WS_SUB_SAVESTATES "/";
static unsigned int savestates_slot = 0;
extern unsigned char  *psxVub;

#define iGPUHeight 512
#define SAVE_STATE_MSG "Saving State .."
#define LOAD_STATE_MSG "Loading State .."

void savestates_select_slot(unsigned int s)
{
   if (s > 9) {
     return;
   }
   savestates_slot = s;
}

/* sd:/wiistation/savestates/ does not exist on a new card, and gzopen("wb") fails outright
 * when the folder is missing -- the only symptom was "Error Saving State". The memory-card
 * writer already creates its own folders; save states now do the same (ws_mkdirs). */
#include "../wii/ws_file.h"

/* The path of one slot's state file. It was built with sprintf into a 1 KB malloc on every
 * save and load; a bounded copy on the stack does the same job and cannot overflow. */
#define STATE_PATH_LEN 256
static void stateFilename(char *out, unsigned int slot)
{
#ifdef HW_RVL
	snprintf(out, STATE_PATH_LEN, "%s%s%s.st%u",
		(saveStateDevice == SAVESTATEDEVICE_USB) ? "usb:" : "sd:", statespath, CdromId, slot);
#else
	snprintf(out, STATE_PATH_LEN, "sd:%s%s.st%u", statespath, CdromId, slot);
#endif
}

/* Does a slot hold a state this build can read? Opens the file and looks at the header
 * only. This replaces CheckState(), which had no caller and reset the CPU -- a side effect
 * no "check" should have. */
int StateExists(unsigned int slot)
{
	char filename[STATE_PATH_LEN];
	char header[32];
	int ok;
	gzFile f;

	stateFilename(filename, slot);
	f = gzopen(filename, "rb");
	if (!f) return 0;
	ok = gzread(f, header, sizeof(header)) == (int)sizeof(header)
	  && strncmp(PcsxHeader, header, sizeof(header)) == 0;
	gzclose(f);
	return ok;
}

/* Deletes a slot's state file (the Slot view's Delete, SaveStatesFrame.cpp). 1 when the file was
 * removed, 0 when it was not (no file there, or the card refused). */
int StateDelete(unsigned int slot)
{
	char filename[STATE_PATH_LEN];

	stateFilename(filename, slot);
	return remove(filename) == 0;
}

/* The picture every state carries after its header (33 bytes in: the header, then one byte of
 * Config.HLE): 128 x 96 RGB, 3 bytes a pixel. The size is fixed, because LoadState seeks over it;
 * a state from a build before 2026-12-07 holds zeros there. */
#define STATE_PIC_BYTES (128 * 96 * 3)

/* The picture from the renderer (GPU__getScreenPic), or zeros when it has none. */
static void statePicWrite(gzFile f)
{
	static const char zeros[1024] = { 0 };
	unsigned char *pic = _mem2_malloc(STATE_PIC_BYTES);   /* for the save only: 36 KB of MEM2 */
	int i;

	if (pic && GPU__getScreenPic(pic) == 0)
		gzwrite(f, pic, STATE_PIC_BYTES);
	else
		for (i = 0; i < STATE_PIC_BYTES / (int)sizeof(zeros); i++)
			gzwrite(f, (void *)zeros, sizeof(zeros));
	if (pic)
		_mem2_free(pic);
}

/* For the slot list (SaveStatesFrame.cpp): 1 when the slot holds a state this build can read, and
 * then rgb (STATE_PIC_BYTES, or NULL) gets its picture and *saved (or NULL) the file's time, 0 when
 * the card does not keep one. 0: no file; -1: a file this build cannot read (another build's).
 * Opens the file and reads its first 36 KB only. */
int StateSlotInfo(unsigned int slot, unsigned char *rgb, time_t *saved)
{
	char filename[STATE_PATH_LEN];
	char header[33];
	struct stat st;
	int ok;
	gzFile f;

	stateFilename(filename, slot);
	f = gzopen(filename, "rb");
	if (!f) return 0;
	ok = gzread(f, header, sizeof(header)) == (int)sizeof(header)
	  && strncmp(PcsxHeader, header, 32) == 0;
	if (ok && rgb && gzread(f, rgb, STATE_PIC_BYTES) != STATE_PIC_BYTES)
		memset(rgb, 0, STATE_PIC_BYTES);   /* cut short: LoadState will say so */
	gzclose(f);
	if (ok && saved)
		*saved = stat(filename, &st) == 0 ? st.st_mtime : 0;
	return ok ? 1 : -1;
}

#define MISC_MAGIC 0x4353494d
struct misc_save_data {
	u32 magic;
	u32 gteBusyCycle;
	u32 muldivBusyCycle;
	u32 biuReg;
	u32 biosBranchCheck;
	u32 gpuIdleAfter;
	u32 gpuSr;
	u32 frame_counter;
	int CdromFrontendId;
};

/* Sections after the PCSX layout, which ends with mdecFreeze. Older builds stop reading
 * before them, so they still load these states; an older state has none, and loading it
 * leaves what a section would hold as it is. Layout: "WSXE", then sections of a 4-byte tag,
 * a u32 length and that many bytes, ended by the tag "END0". A reader skips a tag it does
 * not know, so a later build can add sections without breaking this one.
 *   PAD1  the pad plugin: DualShock mode, config mode, rumble map (PadSSSPSX.c)
 *   SPU1  the SPU mixer: interpolation history, FM buffer, XA and CD-DA samples waiting
 *         (src/plugins/dfsound/dfspu.c spu_ext_save)
 *   GPU1  the OpenGX GPU plugin between commands: a command half received, a VRAM transfer
 *         part done, the busy countdown (src/plugins/gpu/gles/gpuPlugin.c GL_GPUfreezeExtra); only
 *         written and read with that plugin
 *   BIO1  the HLE BIOS's learned interrupt handlers (psxbios.c psxBiosSoftcallFreeze); only
 *         written with the HLE BIOS
 *   TIM1  no data: the timers and the event table were saved exactly, and are put back as
 *         they were, after the devices' own restores have rescheduled their events
 *         (psxcounters.c psxRcntRestoreExact)
 *   ACH1  bounded, versioned local achievement progress tied to the definition digest;
 *         missing/invalid data resets progress, while earned unlocks remain earned
 *   CHT1  no data: the state was saved with cheats on (src/features/cheats/cheats_wii.c) */
int SSS_PADfreeze(int save, void *data, int len);
int cheats_active(void);
void psxRcntRestoreExact(void);
int spu_ext_save(void *data, int len);
int spu_ext_load(const void *data, int len);
int GL_GPUfreezeExtra(int save, void *data, int len);
int psxBiosSoftcallFreeze(int save, void *data, int len);
#define STATE_EXT_TIMERS 1   /* stateExtRead: section TIM1 was there */

static void stateExtSection(gzFile f, const char *tag, const void *data, u32 len)
{
	gzwrite(f, (void *)tag, 4);
	gzwrite(f, &len, 4);
	if (len) gzwrite(f, (void *)data, len);
}

static void stateExtWrite(gzFile f)
{
	int n = SSS_PADfreeze(1, NULL, 0);
	void *pad = malloc(n);

	gzwrite(f, (void *)"WSXE", 4);
	if (pad) {
		SSS_PADfreeze(1, pad, n);
		stateExtSection(f, "PAD1", pad, (u32)n);
		free(pad);
	}
	n = spu_ext_save(NULL, 0);
	if ((pad = malloc(n)) != NULL) {
		if (spu_ext_save(pad, n) == n)
			stateExtSection(f, "SPU1", pad, (u32)n);
		free(pad);
	}
	if (gpuPtr == &glesGpu) {
		n = GL_GPUfreezeExtra(1, NULL, 0);
		if ((pad = malloc(n)) != NULL) {
			GL_GPUfreezeExtra(1, pad, n);
			stateExtSection(f, "GPU1", pad, (u32)n);
			free(pad);
		}
	}
	if (Config.HLE) {
		n = psxBiosSoftcallFreeze(1, NULL, 0);
		if ((pad = malloc(n)) != NULL) {
			psxBiosSoftcallFreeze(1, pad, n);
			stateExtSection(f, "BIO1", pad, (u32)n);
			free(pad);
		}
	}
	stateExtSection(f, "TIM1", NULL, 0);
	n = achievements_state_save(NULL, 0);
	if (n > 0 && (pad = malloc(n)) != NULL) {
		if (achievements_state_save(pad, n) == n)
			stateExtSection(f, "ACH1", pad, (u32)n);
		free(pad);
	}
	if (cheats_active()) stateExtSection(f, "CHT1", NULL, 0);
	stateExtSection(f, "END0", NULL, 0);
}

static int stateExtRead(gzFile f)
{
	char tag[4];
	u32 len;
	int found = 0;

	if (gzread(f, tag, 4) != 4 || memcmp(tag, "WSXE", 4))
		return 0;   /* an older state: no sections */
	while (gzread(f, tag, 4) == 4 && gzread(f, &len, 4) == 4 && memcmp(tag, "END0", 4)) {
		void *data = NULL;
		if (!memcmp(tag, "TIM1", 4) && !len) {
			found |= STATE_EXT_TIMERS;
			continue;
		}
		if (!memcmp(tag, "PAD1", 4) && len <= 4096 && (data = malloc(len)) != NULL
		 && gzread(f, data, len) == (int)len)
			SSS_PADfreeze(0, data, (int)len);
		else if (!memcmp(tag, "SPU1", 4) && len <= 0x200000 && (data = malloc(len)) != NULL
		 && gzread(f, data, len) == (int)len)
			spu_ext_load(data, (int)len);
		else if (!memcmp(tag, "GPU1", 4) && gpuPtr == &glesGpu && len <= 4096
		 && (data = malloc(len)) != NULL && gzread(f, data, len) == (int)len)
			GL_GPUfreezeExtra(0, data, (int)len);
		else if (!memcmp(tag, "BIO1", 4) && Config.HLE && len <= 4096
		 && (data = malloc(len)) != NULL && gzread(f, data, len) == (int)len)
			psxBiosSoftcallFreeze(0, data, (int)len);
		else if (!memcmp(tag, "ACH1", 4) && len > 0 && len <= ACHIEVEMENTS_STATE_MAX
		 && (data = malloc(len)) != NULL && gzread(f, data, len) == (int)len)
			achievements_state_load(data, len);
		else if (!data)
			gzseek(f, len, SEEK_CUR);
		free(data);
	}
	return found;
}

/* A state in a file of its own name (statetool.cpp), rather than a slot. */
static int saveStateBody(const char *filename) {
	unsigned long long t0 = perf_now_us();
	struct misc_save_data *misc = (void *)(psxH + 0xf000);
    gzFile f;
    GPUFreeze_t *gpufP;
	SPUFreeze_t *spufP;

	int Size;

	//assert(!psxRegs.branching);
	//assert(!psxRegs.cpuInRecursion);
	//assert(!misc->magic); // After SaveState ->LoadState, attempting to save the state again will result in an error
	misc->magic = MISC_MAGIC;
	misc->gteBusyCycle = psxRegs.gteBusyCycle;
	misc->muldivBusyCycle = psxRegs.muldivBusyCycle;
	misc->biuReg = psxRegs.biuReg;
	misc->biosBranchCheck = psxRegs.biosBranchCheck;
	misc->gpuIdleAfter = psxRegs.gpuIdleAfter;
	misc->gpuSr = HW_GPU_STATUS;
	misc->frame_counter = frame_counter;
	//misc->CdromFrontendId = CdromFrontendId;

	ws_mkdirs(filename);

	/* The default level, 6. Level 1 writes a Crash 3 state in 0.72 s instead of 1.12 s, but
	 * the file is larger, and a save that takes about a second is fast enough. Space on the
	 * card matters more: ten slots per game. */
	f = gzopen(filename, "wb");
	if (!f) {
		PERF_INC(state_fails);
		return 0;
	}

    psxCpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);

    STATE_BAR(0.0f, SAVE_STATE_MSG);
    pauseRemovalThread();

	gzwrite(f, (void*)PcsxHeader, 32);
	gzwrite(f, (void *)&Config.HLE, sizeof(bool));

	statePicWrite(f);   /* the slot list's picture, 128 x 96 */

	if (Config.HLE) {
		psxBiosFreeze(1);
	}
    STATE_BAR(0.10f, SAVE_STATE_MSG);
	gzwrite(f, psxM, 0x00200000);
	STATE_BAR(0.40f, SAVE_STATE_MSG);
	gzwrite(f, psxR, 0x00080000);
	STATE_BAR(0.60f, SAVE_STATE_MSG);
	gzwrite(f, psxH, 0x00010000);
	// only partial save of psxRegisters to maintain savestate compat
	gzwrite(f, (void*)&psxRegs, offsetof(psxRegisters, gteBusyCycle));
    STATE_BAR(0.70f, SAVE_STATE_MSG);
	// gpu
	gpufP = (GPUFreeze_t *) _mem2_malloc(sizeof(GPUFreeze_t));   /* MEM2: see SPU below */
	if (!gpufP) {
		gzclose(f);
		continueRemovalThread();
		return -1;
	}
	gpufP->ulFreezeVersion = 1;
	gpuPtr->freeze(1, gpufP);
	gzwrite(f, gpufP, sizeof(GPUFreeze_t));
	_mem2_free(gpufP);
	// When using the lightrec core at that time, the memory of WiiStation was already less than 2MB
    // so the VRAM data was directly saved to file
	gzwrite(f, &psxVub[0], 1024 * iGPUHeight * 2);
    STATE_BAR(0.80f, SAVE_STATE_MSG);
	// spu
	spufP = (SPUFreeze_t *) malloc(16);
	if (!spufP) {
		gzclose(f);
		continueRemovalThread();
		return -1;
	}
	SPU_freeze(2, spufP, psxRegs.cycle);
	Size = spufP->ulFreezeSize; gzwrite(f, &Size, 4);
	free(spufP);
	spufP = (SPUFreeze_t *) _mem2_malloc(Size);   /* MEM2: with a CHD's decode-ahead open, MEM1 had 772 KB left and saves failed (bench Wii, 2026-10-13) */
	if (!spufP) {
		gzclose(f);
		continueRemovalThread();
		return -1;
	}
	SPU_freeze(1, spufP, psxRegs.cycle);
	gzwrite(f, spufP, Size);
	_mem2_free(spufP);
    STATE_BAR(0.90f, SAVE_STATE_MSG);

	sioFreeze(f, 1);
	cdrFreeze(f, 1);
	psxHwFreeze(f, 1);
	psxRcntFreeze(f, 1);
	mdecFreeze(f, 1);
	//new_dyna_freeze(f, 1);
	stateExtWrite(f);

    STATE_BAR(0.99f, SAVE_STATE_MSG);
	gzclose(f);

	continueRemovalThread();
	STATE_BAR(1.0f, SAVE_STATE_MSG);
	PERF_INC(state_saves);
	PERF_ADD(state_save_us, perf_now_us() - t0);
	/* What the state holds, uncompressed: RAM, BIOS, hardware, VRAM and the rest. */
	PERF_SET(state_bytes, 0x00200000 + 0x00080000 + 0x00010000 + 1024 * iGPUHeight * 2);
	return 1; //ok
}

/* "sstate:" in perf.log (play.log): a save state saved or loaded, how long it took and the file. Returns r. */
#ifdef PERF_PROF
static int state_event(const char *what, int r, unsigned long long t0, const char *filename)
{
	perf_event("sstate", perf_vblank_now(), "%s ok=%d ms=%u file=%s\n", what, r > 0,
		(unsigned)((perf_now_us() - t0) / 1000), filename);
	return r;
}
#else
#define state_event(what, r, t0, filename) ((void)(t0), (r))
#endif

int SaveStateFile(const char *filename) {
	unsigned long long t0 = perf_now_us();
	WITH_STATE_BOX(state_event("save", saveStateBody(filename), t0, filename));
}

/* For statetool.cpp's check: a CRC of each part of the emulated machine a state holds, so a
 * state that loses something shows which part. out[]: RAM, VRAM, hardware registers, CPU
 * registers, SPU RAM, and the CPU cycle count itself. */
void state_fingerprint(unsigned out[6])
{
	/* Lightrec keeps the CPU registers itself; copy them to psxRegs first, as a save does */
	psxCpu->Notify(R3000ACPU_NOTIFY_BEFORE_SAVE, NULL);
	out[0] = crc32(0, (const Bytef *)psxM, 0x00200000);
	out[1] = crc32(0, (const Bytef *)psxVub, 1024 * iGPUHeight * 2);
	out[2] = crc32(0, (const Bytef *)psxH, 0x00010000);
	/* The CPU: registers, pc, cycle, the pending events and when each is due. An event's start
	 * cycle alone is history -- a finished event keeps the one it had -- and is left out. */
	{
		u32 due[32];
		int k;
		out[3] = crc32(0, (const Bytef *)&psxRegs, offsetof(psxRegisters, interrupt) + 4);
		for (k = 0; k < 32; k++)
			due[k] = (psxRegs.interrupt >> k & 1) ? psxRegs.intCycle[k].sCycle + psxRegs.intCycle[k].cycle : 0;
		out[3] = crc32(out[3], (const Bytef *)due, sizeof(due));
	}
	out[4] = spu.spuMemC ? crc32(0, (const Bytef *)spu.spuMemC, 512 * 1024) : 0;
	out[5] = psxRegs.cycle;
}

int SaveState() {
	char filename[STATE_PATH_LEN];
	stateFilename(filename, savestates_slot);
	return SaveStateFile(filename);
}

/* A short read means the file is truncated or damaged. By then part of the emulated
 * machine holds the new state and part still holds the old one, which no game can survive,
 * so the machine is reset to a state it can run from and the failure is reported. */
static int stateTruncated(gzFile f)
{
	gzclose(f);
	continueRemovalThread();
	psxReset();
	return -1;
}

/* Every read of a state file is this size, or the file is damaged. `force` is the player
 * saying to go on anyway; `f` is the open file. Both are in scope wherever this is used. */
#define STATE_READ(buf, len) \
	do { if (gzread(f, (buf), (len)) != (int)(len) && !force) return stateTruncated(f); } while (0)

/* `force` = 1 loads a file that fails the checks: one from another build, or one that is
 * cut short. What comes out may not run, which is why the menu asks first. */
static int loadStateBody(const char *filename, int force) {
	unsigned long long t0 = perf_now_us();
	typeof(psxRegs.intCycle[0]) savedEvents[32];
	u32 savedPending;
	struct misc_save_data *misc = (void *)(psxH + 0xf000);
	u32 biosBranchCheckOld = psxRegs.biosBranchCheck;
	gzFile f;
	GPUFreeze_t *gpufP;
	SPUFreeze_t *spufP;
	int Size;
	char header[32];

	f = gzopen(filename, "rb");
	if (!f) {
		return 0;
	}

	pauseRemovalThread();
	STATE_BAR(0.0f, LOAD_STATE_MSG);

	/* Read the header and judge it before anything else is touched. It used to read
	 * Config.HLE first, so a file this build cannot read still changed the BIOS mode of
	 * the game that was running. The early return also used to leave the card-removal
	 * thread suspended, because only the success path resumed it. */
	if (gzread(f, header, sizeof(header)) != (int)sizeof(header)
	 || strncmp(PcsxHeader, header, sizeof(header))) {
		if (!force) {
			gzclose(f);
			continueRemovalThread();
			return -1;
		}
	}
	STATE_READ(&Config.HLE, sizeof(bool));
	achievements_state_load(NULL, 0); /* old/missing/corrupt extensions reset trigger progress */
	STATE_BAR(0.10f, LOAD_STATE_MSG);

	if (Config.HLE)
		psxBiosInit();

	gzseek(f, STATE_PIC_BYTES, SEEK_CUR);

	STATE_READ(psxM, 0x00200000);
	STATE_BAR(0.40f, LOAD_STATE_MSG);
	STATE_READ(psxR, 0x00080000);
	STATE_BAR(0.60f, LOAD_STATE_MSG);
	STATE_READ(psxH, 0x00010000);
	STATE_READ((void*)&psxRegs, offsetof(psxRegisters, gteBusyCycle));
	/* The event table as saved: the SPU, CD and timer restores reschedule their events */
	memcpy(savedEvents, psxRegs.intCycle, sizeof(savedEvents));
	savedPending = psxRegs.interrupt;
	psxRegs.gteBusyCycle = psxRegs.cycle;
	psxRegs.biosBranchCheck = ~0;
	psxRegs.gpuIdleAfter = psxRegs.cycle - 1;
	HW_GPU_STATUS &= SWAP32(~PSXGPU_nBUSY);
	if (misc->magic == MISC_MAGIC) {
		psxRegs.gteBusyCycle = misc->gteBusyCycle;
		psxRegs.muldivBusyCycle = misc->muldivBusyCycle;
		psxRegs.biuReg = misc->biuReg;
		psxRegs.biosBranchCheck = misc->biosBranchCheck;
		psxRegs.gpuIdleAfter = misc->gpuIdleAfter;
		HW_GPU_STATUS = misc->gpuSr;
		frame_counter = misc->frame_counter;
		//CdromFrontendId = misc->CdromFrontendId;
	}
    STATE_BAR(0.70f, LOAD_STATE_MSG);

	psxCpu->Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);

	if (Config.HLE)
		psxBiosFreeze(0);

	// gpu
	gpufP = (GPUFreeze_t *) _mem2_malloc(sizeof(GPUFreeze_t));   /* MEM2, as in SaveState */
	if (!gpufP) {
		gzclose(f);
		continueRemovalThread();
		return -1;
	}
	if (gzread(f, gpufP, sizeof(GPUFreeze_t)) != (int)sizeof(GPUFreeze_t) && !force) {
		_mem2_free(gpufP);
		return stateTruncated(f);
	}
	gpuPtr->freeze(0, gpufP);
	_mem2_free(gpufP);
	// gpu VRAM load (load directly to save memory)
	STATE_READ(&psxVub[0], 1024 * iGPUHeight * 2);
	gpuSyncPluginSR();
	STATE_BAR(0.80f, LOAD_STATE_MSG);

	// spu
	STATE_READ(&Size, 4);
	// Size comes straight from the savestate file -- a corrupted/foreign
	// file could hand us a bogus or negative value here.
	if (Size <= 0 || Size > 16 * 1024 * 1024) {
		if (!force) {
			gzclose(f);
			continueRemovalThread();
			return -1;
		}
		Size = 16 * 1024;   /* the file is not to be trusted; take a small, safe amount */
	}
	spufP = (SPUFreeze_t *) _mem2_malloc(Size);   /* MEM2, as in SaveState */
	if (!spufP) {
		gzclose(f);
		continueRemovalThread();
		return -1;
	}
	if (gzread(f, spufP, Size) != Size && !force) {
		_mem2_free(spufP);
		return stateTruncated(f);
	}
	SPU_freeze(0, spufP, psxRegs.cycle);
	_mem2_free(spufP);
    STATE_BAR(0.99f, LOAD_STATE_MSG);

	sioFreeze(f, 0);
	cdrFreeze(f, 0);
	psxHwFreeze(f, 0);
	psxRcntFreeze(f, 0);
	mdecFreeze(f, 0);
	//new_dyna_freeze(f, 0);
	if (stateExtRead(f) & STATE_EXT_TIMERS) {
		psxRcntRestoreExact();
		memcpy(psxRegs.intCycle, savedEvents, sizeof(savedEvents));
		psxRegs.interrupt = savedPending;
	}

	gzclose(f);
    continueRemovalThread();

	events_restore();
	if (Config.HLE)
		psxBiosCheckExe(biosBranchCheckOld, 0x60, 1);

	STATE_BAR(1.0f, LOAD_STATE_MSG);
	PERF_INC(state_loads);
	PERF_ADD(state_load_us, perf_now_us() - t0);

	return 1;
}

int LoadStateFile(const char *filename, int force) {
	unsigned long long t0 = perf_now_us();
	WITH_STATE_BOX(state_event("load", loadStateBody(filename, force), t0, filename));
}

int LoadState(int force) {
	char filename[STATE_PATH_LEN];
	stateFilename(filename, savestates_slot);
	return LoadStateFile(filename, force);
}

// NET Function Helpers

int SendPcsxInfo() {
	if (NET_recvData == NULL || NET_sendData == NULL)
		return 0;

//	SysPrintf("SendPcsxInfo\n");

	NET_sendData(&Config.Xa, sizeof(Config.Xa), PSE_NET_BLOCKING);
	NET_sendData(&Config.Sio, sizeof(Config.Sio), PSE_NET_BLOCKING);
	NET_sendData(&Config.SpuIrq, sizeof(Config.SpuIrq), PSE_NET_BLOCKING);
	NET_sendData(&Config.RCntFix, sizeof(Config.RCntFix), PSE_NET_BLOCKING);
	NET_sendData(&Config.PsxType, sizeof(Config.PsxType), PSE_NET_BLOCKING);
	NET_sendData(&Config.Cpu, sizeof(Config.Cpu), PSE_NET_BLOCKING);

//	SysPrintf("Send OK\n");

	return 0;
}

int RecvPcsxInfo() {
	int tmp;

	if (NET_recvData == NULL || NET_sendData == NULL)
		return 0;

//	SysPrintf("RecvPcsxInfo\n");

	NET_recvData(&Config.Xa, sizeof(Config.Xa), PSE_NET_BLOCKING);
	NET_recvData(&Config.Sio, sizeof(Config.Sio), PSE_NET_BLOCKING);
	NET_recvData(&Config.SpuIrq, sizeof(Config.SpuIrq), PSE_NET_BLOCKING);
	NET_recvData(&Config.RCntFix, sizeof(Config.RCntFix), PSE_NET_BLOCKING);
	NET_recvData(&Config.PsxType, sizeof(Config.PsxType), PSE_NET_BLOCKING);
	//psxUpdateVSyncRate();

	SysUpdate();

	tmp = Config.Cpu;
	NET_recvData(&Config.Cpu, sizeof(Config.Cpu), PSE_NET_BLOCKING);
	if (tmp != Config.Cpu) {
		psxCpu->Shutdown();
		psxCpuSelect();
		if (psxCpu->Init() == -1) {
			SysClose(); return -1;
		}
		psxCpu->Reset();
		psxCpu->Notify(R3000ACPU_NOTIFY_AFTER_LOAD, NULL);
	}

//	SysPrintf("Recv OK\n");

	return 0;
}


void __Log(char *fmt, ...) {
	va_list list;
#ifdef LOG_STDOUT
	char tmp[1024];
#endif

	va_start(list, fmt);
#ifndef LOG_STDOUT
#if defined (CPU_LOG) || defined(DMA_LOG) || defined(CDR_LOG) || defined(HW_LOG) || \
	defined(PSXBIOS_LOG) || defined(GTE_LOG) || defined(PAD_LOG)
	vfprintf(emuLog, fmt, list);
#endif
#else
	vsprintf(tmp, fmt, list);
	SysPrintf(tmp);
#endif
	va_end(list);
}

// lookup table for crc calculation
static unsigned short crctab[256] = {
	0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7, 0x8108,
	0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF, 0x1231, 0x0210,
	0x3273, 0x2252, 0x52B5, 0x4294, 0x72F7, 0x62D6, 0x9339, 0x8318, 0xB37B,
	0xA35A, 0xD3BD, 0xC39C, 0xF3FF, 0xE3DE, 0x2462, 0x3443, 0x0420, 0x1401,
	0x64E6, 0x74C7, 0x44A4, 0x5485, 0xA56A, 0xB54B, 0x8528, 0x9509, 0xE5EE,
	0xF5CF, 0xC5AC, 0xD58D, 0x3653, 0x2672, 0x1611, 0x0630, 0x76D7, 0x66F6,
	0x5695, 0x46B4, 0xB75B, 0xA77A, 0x9719, 0x8738, 0xF7DF, 0xE7FE, 0xD79D,
	0xC7BC, 0x48C4, 0x58E5, 0x6886, 0x78A7, 0x0840, 0x1861, 0x2802, 0x3823,
	0xC9CC, 0xD9ED, 0xE98E, 0xF9AF, 0x8948, 0x9969, 0xA90A, 0xB92B, 0x5AF5,
	0x4AD4, 0x7AB7, 0x6A96, 0x1A71, 0x0A50, 0x3A33, 0x2A12, 0xDBFD, 0xCBDC,
	0xFBBF, 0xEB9E, 0x9B79, 0x8B58, 0xBB3B, 0xAB1A, 0x6CA6, 0x7C87, 0x4CE4,
	0x5CC5, 0x2C22, 0x3C03, 0x0C60, 0x1C41, 0xEDAE, 0xFD8F, 0xCDEC, 0xDDCD,
	0xAD2A, 0xBD0B, 0x8D68, 0x9D49, 0x7E97, 0x6EB6, 0x5ED5, 0x4EF4, 0x3E13,
	0x2E32, 0x1E51, 0x0E70, 0xFF9F, 0xEFBE, 0xDFDD, 0xCFFC, 0xBF1B, 0xAF3A,
	0x9F59, 0x8F78, 0x9188, 0x81A9, 0xB1CA, 0xA1EB, 0xD10C, 0xC12D, 0xF14E,
	0xE16F, 0x1080, 0x00A1, 0x30C2, 0x20E3, 0x5004, 0x4025, 0x7046, 0x6067,
	0x83B9, 0x9398, 0xA3FB, 0xB3DA, 0xC33D, 0xD31C, 0xE37F, 0xF35E, 0x02B1,
	0x1290, 0x22F3, 0x32D2, 0x4235, 0x5214, 0x6277, 0x7256, 0xB5EA, 0xA5CB,
	0x95A8, 0x8589, 0xF56E, 0xE54F, 0xD52C, 0xC50D, 0x34E2, 0x24C3, 0x14A0,
	0x0481, 0x7466, 0x6447, 0x5424, 0x4405, 0xA7DB, 0xB7FA, 0x8799, 0x97B8,
	0xE75F, 0xF77E, 0xC71D, 0xD73C, 0x26D3, 0x36F2, 0x0691, 0x16B0, 0x6657,
	0x7676, 0x4615, 0x5634, 0xD94C, 0xC96D, 0xF90E, 0xE92F, 0x99C8, 0x89E9,
	0xB98A, 0xA9AB, 0x5844, 0x4865, 0x7806, 0x6827, 0x18C0, 0x08E1, 0x3882,
	0x28A3, 0xCB7D, 0xDB5C, 0xEB3F, 0xFB1E, 0x8BF9, 0x9BD8, 0xABBB, 0xBB9A,
	0x4A75, 0x5A54, 0x6A37, 0x7A16, 0x0AF1, 0x1AD0, 0x2AB3, 0x3A92, 0xFD2E,
	0xED0F, 0xDD6C, 0xCD4D, 0xBDAA, 0xAD8B, 0x9DE8, 0x8DC9, 0x7C26, 0x6C07,
	0x5C64, 0x4C45, 0x3CA2, 0x2C83, 0x1CE0, 0x0CC1, 0xEF1F, 0xFF3E, 0xCF5D,
	0xDF7C, 0xAF9B, 0xBFBA, 0x8FD9, 0x9FF8, 0x6E17, 0x7E36, 0x4E55, 0x5E74,
	0x2E93, 0x3EB2, 0x0ED1, 0x1EF0
};

u16 calcCrc(u8 *d, int len) {
	u16 crc = 0;
	int i;

	for (i = 0; i < len; i++) {
		crc = crctab[(crc >> 8) ^ d[i]] ^ (crc << 8);
	}

	return (u16)(~crc);
}
