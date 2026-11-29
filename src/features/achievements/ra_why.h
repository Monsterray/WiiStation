/* Why the secure connection is off or a request failed: the words the failure card shows as its
 * second line (ra_transport.c writes them, achievements_official.c shows them).
 *
 * The card's second line is 240 pixels wide (about 33 letters). tests/ach_cards_test.c measures every
 * text here with the menu font (release/sd/wiistation/fonts/En.dat), so a longer text fails the host test instead of being
 * cut on the screen. Put what a player can do first. */
#ifndef RA_WHY_H
#define RA_WHY_H

/* The connection could not start (nothing was sent) */
#define RA_WHY_NO_HTTPS "No secure connection in this build"
#define RA_WHY_NO_SEED "tls_seed.bin missing on the card"
#define RA_WHY_BAD_SEED "tls_seed.bin unusable: put a fresh one"
#define RA_WHY_CLOCK "Wii clock out of range: set the date"
#define RA_WHY_NO_NET "No network: check the Wii's WiFi"
#define RA_WHY_NO_START "The secure connection did not start"

/* A curl error: the text, then " (curl N)" (RA_WHY_CURL_FMT), the code being what a player can report */
#define RA_WHY_CURL_FMT "%s (curl %d)"
#define RA_WHY_DNS "Name lookup failed"
#define RA_WHY_CONNECT "Cannot connect to the server"
#define RA_WHY_TIMEOUT "The server did not answer"
#define RA_WHY_CERT "Bad cacert.pem or Wii date"
#define RA_WHY_HANDSHAKE "Secure handshake failed"
#define RA_WHY_OTHER "The request failed"

/* The server answered with an error page (HTTP 500 and up) */
#define RA_WHY_HTTP_FMT "Server error: HTTP %d"

/* What the host test measures (the curl ones with the longest code, 2 digits) */
static const char *const RA_WHY_START_TEXTS[] = {
	RA_WHY_NO_HTTPS, RA_WHY_NO_SEED, RA_WHY_BAD_SEED, RA_WHY_CLOCK, RA_WHY_NO_NET, RA_WHY_NO_START,
};
static const char *const RA_WHY_CURL_TEXTS[] = {
	RA_WHY_DNS, RA_WHY_CONNECT, RA_WHY_TIMEOUT, RA_WHY_CERT, RA_WHY_HANDSHAKE, RA_WHY_OTHER,
};

#endif
