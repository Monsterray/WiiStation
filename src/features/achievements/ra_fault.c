/* A fixture that plays the RetroAchievements server (ra_fault.h): the failure cards can be shown with no
 * account and no broken network, and the card texts tested for real, through rc_client.
 *
 * sd:/wiistation/achievements/test_fault.txt holds rules, one per line; blank lines and lines
 * starting with # are skipped. The first rule that matches a request answers it:
 *
 *   WHEN... : ANSWER [BODY]
 *
 * WHEN is `*` (every request) or `name=value` pairs, all of which must match: a parameter of the request's
 * form body (r=login2, u=<user name>, m=<disc hash>, g=<game id>; the token and the password are never
 * read), or load=N, the game load the request belongs to (the Nth achievements_official_load of the boot).
 * A chain that loads the same game ten times can give each load its own answer. The login is kept from one
 * load to the next, so only a load that finds itself logged out sends r=login2.
 * ANSWER is an HTTP status (200, 401, 503...), or `curl:N` for a request that failed with curl's error
 * N (6: name lookup, 7: connect, 28: timeout, 60: certificate). BODY is the rest of the line.
 *
 *   r=login2 u=dummy_ra : 401 {"Success":false,"Code":"invalid_credentials","Error":"Invalid credentials"}
 *   r=login2 : 200 {"Success":true,"User":"dummy_ra","Token":"dummy","Score":0,"SoftcoreScore":0,"Messages":0}
 *   *        : curl:6
 *
 * A request no rule matches fails as curl:7 and the log says which (the r= name only). */
#ifdef PERF_PROF
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ra_fault.h"
#include "../../wii/ra_transport.h"
#include "ach_ra_cache.h"   /* ach_req_param */
#include "../../wii/mem2_manager.h"
#include "../../wii/ws_paths.h"   /* WS_ACH_DIR */

extern void SysPrintf(const char *fmt, ...);

#define FAULT_FILE WS_ACH_DIR "test_fault.txt"
#define CURL_COULDNT_CONNECT 7   /* curl's code for a request no rule answers (curl.h is not needed here) */

static int loads;   /* game loads so far this boot: the load a request belongs to */

void ra_fault_load(void) { loads++; }

/* Do all the `name=value` words before the colon match the request? */
static int matches(char *when, const char *post)
{
	char *word, *save = NULL;
	for (word = strtok_r(when, " \t", &save); word; word = strtok_r(NULL, " \t", &save)) {
		char *eq = strchr(word, '='), value[64];
		if (!strcmp(word, "*")) continue;
		if (!eq) return 0;
		*eq = 0;
		if (!strcmp(word, "load")) {
			if (atoi(eq + 1) != loads) return 0;
			continue;
		}
		if (!ach_req_param(post, word, value, sizeof value) || strcmp(value, eq + 1)) return 0;
	}
	return 1;
}

static int answer(const char *post, long *http, char **body, size_t *len)
{
	char line[1024], name[24];
	FILE *f = fopen(FAULT_FILE, "r");
	int code = CURL_COULDNT_CONNECT;
	post = post ? post : "";
	if (!f) return code;
	while (fgets(line, sizeof line, f)) {
		char *colon, *answer_text, *text;
		line[strcspn(line, "\r\n")] = 0;
		if (!line[0] || line[0] == '#' || !(colon = strstr(line, " : "))) continue;
		*colon = 0;
		if (!matches(line, post)) continue;
		answer_text = colon + 3;
		if (!strncmp(answer_text, "curl:", 5)) code = atoi(answer_text + 5);
		else {
			code = 0;
			*http = strtol(answer_text, &text, 10);
			if (*text == ' ' && text[1] && (*body = _mem2_strdup(text + 1))) *len = strlen(*body);
		}
		fclose(f);
		return code;
	}
	fclose(f);
	if (!ach_req_param(post, "r", name, sizeof name)) name[0] = 0;
	SysPrintf("Achievements: fault: no rule for a request r=%s\n", name);
	return code;
}

void ra_fault_install(void)
{
	FILE *f = fopen(FAULT_FILE, "r");
	if (!f) return;
	fclose(f);
	SysPrintf("Achievements: %s answers the requests; none goes out\n", FAULT_FILE);
	ra_transport_set_backend(answer);
}
#endif
