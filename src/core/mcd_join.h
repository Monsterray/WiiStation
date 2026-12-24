/* mcd_join.h - the saves of one memory card put into another, by content.
 *
 *   if (mcd_join(card, other) == MCD_JOIN_CHANGES) ...   // card has other's saves too now: write its file
 *
 * The discs of one game used to have a card file each. A save (one file name in the card's directory) that only
 * other has is added to card; one that is the same on both stays as it is. Where both have the name with different
 * contents, the game went on in one of them, and nothing says in which (a file's time says when the game was last
 * played, not which save is the later one). mcd_join never guesses: MCD_JOIN_APART, and card is untouched.
 *
 * Plain C without files, for the Wii and tests/card_file_test.c. */
#ifndef MCD_JOIN_H
#define MCD_JOIN_H

#define MCD_JOIN_BLOCKS 16      /* block 0 is the directory, 1 to 15 hold saves */

enum {
	MCD_JOIN_SAME,              /* card has all of other's saves already, and is untouched */
	MCD_JOIN_CHANGES,           /* card got saves from other */
	MCD_JOIN_APART              /* not one card: a save in two versions, over 15 blocks, or a damaged directory */
};

/* Two whole cards, MCD_SIZE bytes each. */
int mcd_join(char *card, const char *other);

#endif
