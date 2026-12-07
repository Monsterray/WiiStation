/* The HTTPS transport for Official mode (achievements_official.c). The emulator thread posts a
 * request and goes on; a worker does DNS, TLS and the transfer; ra_transport_poll(), on the
 * emulator thread, hands each response to its callback exactly once. The worker never reads
 * emulated RAM. Docs/reference/ACHIEVEMENTS.md, "Design rules for Official mode", rule 4. */
#ifndef RA_TRANSPORT_H
#define RA_TRANSPORT_H

#include "../../deps/rcheevos/include/rc_client.h"

#ifdef __cplusplus
extern "C" {
#endif

/* url, post (NULL: GET) and content_type are copied before this returns */
void ra_transport_post(const char *url, const char *post, const char *content_type,
                       rc_client_server_callback_t done, void *done_data);
/* An answer that never goes out (Local mode: the card's copy, or a refusal): delivered by
 * ra_transport_poll, once, like a response. body is copied (NULL: empty). */
void ra_transport_complete(rc_client_server_callback_t done, void *done_data, int status, const char *body, size_t len);
void ra_transport_poll(void);       /* deliver completed responses (emulator thread) */
int ra_transport_available(void);   /* 0: this build has no HTTPS stack, every request fails */
/* Why a request got no answer, in a few words for the screen (ra_why.h): the transport is off (no
 * seed, no clock, no network), a curl error, or an HTTP 5xx. Empty when nothing like that happened
 * since the last ra_transport_failure_clear(). An HTTP 4xx is an answer, not a failure: rc_client
 * reads its body. Kept until cleared, so a later request that succeeds does not hide it. Read on
 * the emulator thread. */
const char *ra_transport_failure(void);
void ra_transport_failure_clear(void);

/* A request backend answers instead of curl, and the network is not started (tests: ra_fault.c). It runs
 * on the worker thread with the POST body (NULL for a GET). It returns 0 and sets *http (the HTTP status)
 * and, when there is a body, *body (MEM2 memory, the transport frees it) and *len; or it returns a curl
 * error code, as if the request had failed with it. */
typedef int (*ra_backend_fn)(const char *post, long *http, char **body, size_t *len);
void ra_transport_set_backend(ra_backend_fn fn);

#ifdef __cplusplus
}
#endif
#endif
