/* Credential-free HTTPS probe, built from source by build-achievements-native-https-test.sh
 * (libogc v3). It uses public dummy NV seeds and accepts no credentials. */
#include <gccore.h>
#include <fat.h>
#include <network.h>
#include <curl/curl.h>
#include <ogc/lwp_watchdog.h>
#include <errno.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../deps/hbc_agent/sdk/hbc_agent/hbc_agent.h"
#ifdef ACHIEVEMENTS_NV_PROBE
#include "achievement_seed.h"
#include "achievement_clock.h"
#include "achievement_clock_test.h"
#include <mbedtls/platform.h>
#include <mbedtls/platform_time.h>
static uint64_t system_milliseconds(void) {
    s64 ticks = SYS_Time();
    return ticks < 0 ? UINT64_MAX : ticks_to_millisecs(ticks);
}
mbedtls_ms_time_t mbedtls_ms_time(void) {
    return (mbedtls_ms_time_t)system_milliseconds();
}
#endif
static void checkpoint(FILE *f) { fflush(f); fsync(fileno(f)); }
/* libogc v3 has poll() but no select(). curl, built with poll, calls select()
 * only to sleep (curlx_wait_ms); anything else fails closed. */
int select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv) {
    if (n || r || w || e || !tv || tv->tv_sec < 0 || tv->tv_usec < 0) { errno = ENOSYS; return -1; }
    if (tv->tv_sec) sleep(tv->tv_sec);
    usleep(tv->tv_usec);
    return 0;
}
/* libogc v3's getsockopt() always fails (net_getsockopt is an EINVAL stub). curl asks only
 * SO_ERROR, after poll() reported the socket writable without POLLERR/POLLHUP: report no
 * error. ponytail: a connect failure poll misses surfaces at the TLS handshake instead. */
int getsockopt(int s, int level, int name, void *value, socklen_t *size) {
    (void)s;
    if (level != SOL_SOCKET || name != SO_ERROR || !value || !size || *size < sizeof(int)) { errno = ENOPROTOOPT; return -1; }
    *(int *)value = 0;
    *size = sizeof(int);
    return 0;
}
static size_t bounded_body(char *p, size_t size, size_t count, void *data) {
    size_t *used = data, n = size * count;
    (void)p;
    if (size && n / size != count) return 0;
    if (n > 65536 - *used) return 0;
    *used += n;
    return n;
}
static int probe(FILE *f, const char *name, const char *url, const char *ca, int expected_failure) {
    CURL *c = curl_easy_init();
    CURLcode r;
    char error[CURL_ERROR_SIZE] = {0};
    long http = 0, verify = 0;
    double total = 0, handshake = 0;
    size_t bytes = 0;
    int ok;
    if (!c) return 0;
#define SET(option, value) do { if (curl_easy_setopt(c, option, value) != CURLE_OK) { curl_easy_cleanup(c); return 0; } } while (0)
    SET(CURLOPT_URL, url);
    SET(CURLOPT_ERRORBUFFER, error);
    SET(CURLOPT_CAINFO, ca);
    SET(CURLOPT_SSL_VERIFYPEER, 1L);
    SET(CURLOPT_SSL_VERIFYHOST, 2L);
    SET(CURLOPT_PROTOCOLS_STR, "https");
    SET(CURLOPT_REDIR_PROTOCOLS_STR, "https");
    SET(CURLOPT_FOLLOWLOCATION, 0L);
    SET(CURLOPT_CONNECTTIMEOUT, 10L);
    SET(CURLOPT_TIMEOUT, 20L);
    SET(CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    SET(CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    SET(CURLOPT_USERAGENT, "WiiStation/2026.10.11 HTTPS-probe");
    SET(CURLOPT_WRITEFUNCTION, bounded_body);
    SET(CURLOPT_WRITEDATA, &bytes);
    r = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &http);
    curl_easy_getinfo(c, CURLINFO_SSL_VERIFYRESULT, &verify);
    curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &total);
    curl_easy_getinfo(c, CURLINFO_APPCONNECT_TIME, &handshake);
    ok = expected_failure ? (r == CURLE_PEER_FAILED_VERIFICATION && http == 0)
                          : (r == CURLE_OK && verify == 0 && http > 0);
    fprintf(f, "%s: curl=%d http=%ld verify=%ld bytes=%u total_ms=%.2f tls_ms=%.2f pass=%d\n",
            name, (int)r, http, verify, (unsigned)bytes, total * 1000, handshake * 1000, ok);
    fprintf(f, "diagnostic: %s\n", error);
    checkpoint(f);
    curl_easy_cleanup(c);
    hbc_agent_alive();
    return ok;
}
int main(int argc, char **argv) {
    GXRModeObj *m;
    char ca[256], path[256];
    FILE *f;
    hbc_agent_config cfg = {0};
    int pass = 1;
    VIDEO_Init(); m = VIDEO_GetPreferredMode(NULL);
    void *fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(m));
    console_init(fb, 20, 20, m->fbWidth, m->xfbHeight, m->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(m); VIDEO_SetNextFramebuffer(fb); VIDEO_SetBlack(FALSE); VIDEO_Flush(); VIDEO_WaitVSync();
    if (argc != 2 || strncmp(argv[1], "sd:/wiistation/bench-", 21) || strlen(argv[1]) > 180 || !fatInitDefault()) return 1;
    cfg.name = "WiiStation HTTPS probe"; cfg.version = __DATE__ " " __TIME__; cfg.crash_reload_s = 3;
    if (hbc_agent_init(&cfg)) return 1;
    hbc_agent_net_wait(20000);
    snprintf(ca, sizeof ca, "%s/cacert.pem", argv[1]);
    snprintf(path, sizeof path, "%s/probe.log", argv[1]);
    f = fopen(path, "w"); if (!f) return 1;
#ifdef ACHIEVEMENTS_NV_PROBE
    char seed[256];
    FILE *fixture;
    snprintf(seed, sizeof seed, "%s/public-seed", argv[1]);
    fixture = fopen(seed, "wb"); if (!fixture) return 1;
    for (unsigned i = 0; i < ACHIEVEMENT_SEED_SIZE; ++i)
        if (fputc((unsigned char)i, fixture) == EOF) return 1;
    if (fclose(fixture) || achievement_seed_begin(seed) ||
        mbedtls_platform_set_nv_seed(achievement_seed_read, achievement_seed_write)) return 1;
    pass &= achievement_clock_test(f) == 0;
    char correction[16] = {0};
    snprintf(path, sizeof path, "%s/clock-offset.txt", argv[1]);
    fixture = fopen(path, "r");
    if (fixture) {
        size_t n = fread(correction, 1, sizeof correction - 1, fixture);
        if (ferror(fixture) || !feof(fixture) || memchr(correction, 0, n)) correction[0] = 0;
        else if (n && correction[n - 1] == '\n') correction[n - 1] = 0;
        fclose(fixture);
    }
    int64_t rtc = (int64_t)time(NULL);
    pass &= achievement_clock_tls_install(system_milliseconds) == 0;
    int clock_ready = achievement_clock_start(correction, rtc, system_milliseconds()) == 0;
    pass &= clock_ready;
    fprintf(f, "rtc=%lld utc=%lld correction_minutes=%s ready=%d entropy=NV-only-public-dummy-source-build\n",
            (long long)rtc, (long long)achievement_clock_now(system_milliseconds()), correction, clock_ready);
#else
    fprintf(f, "clock=%lld entropy=fake-public-probe-only\n", (long long)time(NULL));
#endif
    checkpoint(f);
    /* libogc v3 sockets: the agent started the network; this registers the "soc" devoptab. */
    if (if_configex(NULL, NULL, NULL, true, 20) < 0) return 1;
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return 1;
#ifdef ACHIEVEMENTS_NV_PROBE
    if (clock_ready) {
#endif
    pass &= probe(f, "ra", "https://retroachievements.org/robots.txt", ca, 0);
    pass &= probe(f, "valid-control", "https://sha256.badssl.com/", ca, 0);
    pass &= probe(f, "wrong-host", "https://wrong.host.badssl.com/", ca, 1);
    pass &= probe(f, "untrusted", "https://untrusted-root.badssl.com/", ca, 1);
    pass &= probe(f, "expired", "https://expired.badssl.com/", ca, 1);
#ifdef ACHIEVEMENTS_NV_PROBE
    } else fprintf(f, "UTC unavailable: no HTTPS requests attempted\n");
#endif
    curl_global_cleanup();
#ifdef ACHIEVEMENTS_NV_PROBE
    pass &= achievement_seed_end() == 0;
    pass &= remove(seed) == 0;
#endif
    fclose(f);
    snprintf(path, sizeof path, "%s/result.json", argv[1]);
    f = fopen(path, "w"); if (!f) return 1;
    fprintf(f, "{\"pass\":%s,\"suite\":\"https-public\",\"authenticated_transport_ready\":false}\n", pass ? "true" : "false"); fclose(f);
    fatUnmount("sd");
    return 0;
}
