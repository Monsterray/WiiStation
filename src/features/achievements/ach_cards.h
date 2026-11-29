/* The warning cards that say why no achievement set appears, and which one a failure gets.
 *
 * The kind comes from what rc_client reported (its result code), never from the words of an error:
 * a refused login, a denied account and an unknown disc are the server's answer and say so; "no
 * connection" is only for a request that got no answer (a curl error, an HTTP 5xx, a transport that
 * never started), and then the second line is the transport's reason (ra_why.h).
 *
 * A title is cut after about 234 pixels at scale 0.8, a second line after 240 at 0.56
 * (src/features/achievements/ach_toast.c). tests/ach_cards_test.c measures every text here with the menu font.
 * Put what a player can do first. */
#ifndef ACH_CARDS_H
#define ACH_CARDS_H

#include "rc_error.h"

typedef enum {
	ACH_FAIL_NO_ACCOUNT,    /* no account file for the account this game load wants (no request made) */
	ACH_FAIL_CREDENTIALS,   /* the server refused the login (RC_INVALID_CREDENTIALS, RC_EXPIRED_TOKEN) */
	ACH_FAIL_DENIED,        /* the server denied the account (RC_ACCESS_DENIED) */
	ACH_FAIL_NO_GAME,       /* the server knows no game by this disc's hash (RC_NO_GAME_LOADED) */
	ACH_FAIL_NETWORK,       /* no answer: a curl error, an HTTP 5xx, or the transport is off */
	ACH_FAIL_OTHER,         /* any other answer; the second line is the server's words */
	ACH_FAIL_KINDS
} ach_fail_kind;

/* result: rc_client's code for the request that failed; network: the transport says it got no answer */
static inline ach_fail_kind ach_fail_classify(int result, int network)
{
	switch (result) {
	case RC_INVALID_CREDENTIALS:
	case RC_EXPIRED_TOKEN: return ACH_FAIL_CREDENTIALS;
	case RC_ACCESS_DENIED: return ACH_FAIL_DENIED;
	case RC_NO_GAME_LOADED: return ACH_FAIL_NO_GAME;
	default: return network ? ACH_FAIL_NETWORK : ACH_FAIL_OTHER;
	}
}

typedef struct {
	const char *state;   /* what the page says when no set is loaded */
	const char *title;   /* the card's first line */
	const char *desc;    /* its second line; NULL: the reason (the transport's or the server's words) */
	const char *desc_none;   /* the second line when the reason is empty (NETWORK, OTHER) */
} ach_card_text;

static const ach_card_text ACH_CARDS_LOCAL[ACH_FAIL_KINDS] = {
	[ACH_FAIL_NO_ACCOUNT] = { "No account", "Local: no account", "Add ra_account.ini or link one", NULL },
	[ACH_FAIL_CREDENTIALS] = { "Login failed", "Local: login failed", "RA refused this account's login", NULL },
	[ACH_FAIL_DENIED] = { "Access denied", "Local: access denied", "RA denied this account access", NULL },
	[ACH_FAIL_NO_GAME] = { "Disc not on RA", "Local: disc not on RA", "RA has no set for this version", NULL },
	[ACH_FAIL_NETWORK] = { "No saved set", "Local: no saved set", NULL, "Go online once to save it" },
	[ACH_FAIL_OTHER] = { "No set", "Local: no set", NULL, "RA did not load the set" },
};

static const ach_card_text ACH_CARDS_OFFICIAL[ACH_FAIL_KINDS] = {
	[ACH_FAIL_NO_ACCOUNT] = { "No account", "Official: no account", "Add ra_account.ini or link one", NULL },
	[ACH_FAIL_CREDENTIALS] = { "Login failed", "Official: login failed", "RA refused this account's login", NULL },
	[ACH_FAIL_DENIED] = { "Access denied", "Official: access denied", "RA denied this account access", NULL },
	[ACH_FAIL_NO_GAME] = { "Disc not on RA", "Disc not on RA", "RA has no set for this version", NULL },
	[ACH_FAIL_NETWORK] = { "No connection", "Official: no connection", NULL, "No answer from RetroAchievements" },
	[ACH_FAIL_OTHER] = { "No set", "Official: no set", NULL, "RA did not load the set" },
};

/* The cards that are not a failure kind: a game that cannot be identified, a journal that cannot be read */
#define ACH_CARD_EXE_TITLE "No set for a .exe"
#define ACH_CARD_EXE_DESC "A .exe has no disc to identify"
#define ACH_CARD_NOHASH_TITLE "Disc not identified"
#define ACH_CARD_NOHASH_DESC "Cannot read the disc for its hash"
#define ACH_CARD_JOURNAL_TITLE "Local: journal error"
#define ACH_CARD_JOURNAL_DESC "Nothing will be earned for this game"

#endif
