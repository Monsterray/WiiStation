/* mcd_join.h - the saves of one memory card put into another, by content.
 *
 *   long long when[16];
 *   mcd_join_times(when, time_of_card_file);
 *   if (mcd_join(card, when, other, time_of_other_file, 0) & MCD_JOIN_CHANGES)   // look first
 *           mcd_join(card, when, other, time_of_other_file, 1);                  // then do it
 *
 * The discs of one game used to have a card file each. A save (one file name in the card's directory) that only one
 * card has is taken from it, one that is the same on both stays as it is. Where both have the name with different
 * contents, the game went on in one of them, and the contents cannot say in which: the later file decides, if both
 * files have a believable time. mcd_join never guesses: MCD_JOIN_APART means that card is untouched and the two
 * cannot be one card.
 *
 * Plain C without files, for the Wii and tests/card_file_test.c. */
#ifndef MCD_JOIN_H
#define MCD_JOIN_H

#define MCD_JOIN_BLOCKS 16      /* block 0 is the directory, 1 to 15 hold saves */

enum {
	MCD_JOIN_CHANGES = 1,       /* card gets saves from other; without it, card has all it should already */
	MCD_JOIN_DIFFERED = 2,      /* a name with different contents on both: the later file's was taken */
	MCD_JOIN_APART = 4          /* not joined: over 15 blocks, a damaged directory, or no believable times */
};

/* Every save of a card has its file's time (seconds since 1970; 0: not known). */
void mcd_join_times(long long when[MCD_JOIN_BLOCKS], long long file_time);

/* The saves of other (MCD_SIZE bytes, from a file of other_time) into card; when[] follows, by a save's first block.
 * With apply 0 nothing is changed and the answer is the same. */
int mcd_join(char *card, long long when[MCD_JOIN_BLOCKS], const char *other, long long other_time, int apply);

#endif
