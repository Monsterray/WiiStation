/* mcd_writer.h - writes the memory-card files of SD and USB beside the running game.
 *
 *   mcd_writer_edit_begin(); memcpy(card + ofs, buf, 128); mcd_writer_edit_end();
 *   mcd_writer_save(1, "sd:/wiistation/saves/X.mcd", card);   // returns at once
 *   if (mcd_writer_flush() & 1) ...                           // card 1 could not be written
 *
 * A write takes 70-130 ms on a Wii, longer than the sound queue holds, so the emulator thread only marks
 * the card. The writer thread copies the card to its own buffer and writes that copy: what the game changes
 * meanwhile is not in the file, and its mark brings one more write afterwards. The copy waits for an
 * edit_begin/edit_end section to end, so it never holds half a sector or a directory entry without its
 * checksum.
 *
 * The file is replaced as a whole (ws_file.h), so a write that is cut off leaves the old one.
 *
 * A failed write leaves the card marked. It is tried again after MCDW_RETRY_MS, then after twice that each
 * time, up to MCDW_RETRY_MAX_MS, whatever the game saves meanwhile: a device that is full or gone fails each
 * time, and each try holds the device the game may be reading from. mcd_writer_flush tries once more at once;
 * after it nothing is written until the next save or flush, so a flush is also the end of all background
 * writing. The state machine is plain C (tests/mcd_writer_test.c); without its thread (the PC, or no memory
 * for one) the calls write on the caller's thread. */
#ifndef MCD_WRITER_H
#define MCD_WRITER_H

#ifdef __cplusplus
extern "C" {
#endif

#define MCD_SIZE (1024 * 8 * 16)     /* one card: 16 blocks of 8 KiB */
#define MCD_HEADER_MAX 3904          /* the longest header a card file can have (mcd_header_size) */

#define MCDW_RETRY_MS     10000u
#define MCDW_RETRY_MAX_MS 160000u

/* The bytes before the card in a file of this size: 0 (a raw card, or anything unknown), 64 (.mcr and .vgs
 * exports) or 3904 (PSP exports). */
unsigned int mcd_header_size(long file_size);

/* The card in the file name, read into the MCD_SIZE bytes at card. MCD_FILE_NONE only when the device says there
 * is no such file. MCD_FILE_UNREADABLE is everything else: the device does not answer, a read that fails or
 * ends early (tried MCD_READ_TRIES times, MCD_READ_WAIT_MS apart), or a size no card file has. The player's saves
 * may be in there, so the caller must leave that file alone; card then holds rubbish. A first write that was cut off (a
 * short <name>.tmp and no file) is no card: it is removed. */
enum { MCD_FILE_READ, MCD_FILE_NONE, MCD_FILE_UNREADABLE };
#define MCD_READ_TRIES   3
#define MCD_READ_WAIT_MS 100
int mcd_file_read(const char *name, char *card);

/* The first half of a card file's replacement: card as <name>.tmp, with name's header, read back and compared. 1: it is
 * there, whole, and its name is in tmp; when name is gone (renamed, to keep it), ws_atomic_recover(name) (ws_file.h), or
 * the next mcd_file_read after a power cut, puts it in name's place. 0: it could not be written, and is gone again. name
 * is untouched. scratch: MCD_SIZE bytes. */
int mcd_file_prepare(const char *name, const char *card, char *tmp, unsigned int tmp_size, char *scratch);

/* Around every change to a card's contents. Short: the writer waits meanwhile. No nesting. */
void mcd_writer_edit_begin(void);
void mcd_writer_edit_end(void);

/* Card mcd (1 or 2) has changed: write the MCD_SIZE bytes at card to the file name (an existing header is
 * kept). card stays the caller's and is read when the write starts. */
void mcd_writer_save(int mcd, const char *name, const char *card);

/* Waits for the write that is going on and tries every marked card once. Returns the cards that are still not
 * in their files: bit 0 is card 1, bit 1 card 2. */
int mcd_writer_flush(void);

/* The same bits, without trying or waiting. */
int mcd_writer_unsaved(void);

/* Card mcd is about to get other contents (a file is loaded over it): forget its unwritten save. */
void mcd_writer_forget(int mcd);

/* The cards (the same bits) whose writes have begun to fail and the player was not told yet. A card comes up
 * once, until a write of it works again. For the emulator thread: read it each vblank, say it, then call
 * mcd_writer_told with what was said. */
extern volatile int mcd_writer_failed;
void mcd_writer_told(int cards);

#ifdef __cplusplus
}
#endif

#endif
