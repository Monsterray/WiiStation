/* lab_net.c -- a test run driven over the network, for a Wii on the bench.
 *
 * scripts/wii_lab.py sends the DOL with wiiload (the Homebrew Channel, TCP 4299) and the
 * argument "lab=HOST:PORT", where it listens. Then:
 *
 *   1. lab_fetch(), before autoboot.txt is read: connect, say "HELLO WiiStation", and take
 *      lines from the PC until "GO":
 *        PUT <bytes> <path>   the next <bytes> bytes are sd:/wiistation/<path> (autoboot.txt,
 *                             input scripts, settings; games too, into isos/...)
 *        WANT <path>          send sd:/wiistation/<path> back at the end, if it exists
 *   2. The chain runs as it does in Dolphin.
 *   3. lab_report(), when the chain is done: connect again, say "RESULTS", then
 *      "FILE <bytes> <path>" + the bytes for each wanted file, then "END". The chain then
 *      exits to the Homebrew Channel (its reload stub) instead of powering off, so the next
 *      test can be sent at once. A crash returns there too (__exception_setreload).
 *
 *   4. A stop listener (lab_stop_listen_start, after GO): TCP LAB_STOP_PORT (4301) answers "STOP" with "OK" and sets
 *      lab_stop_requested(). The retrace callback (hbc_home_retrace) then stops a running game and the menu
 *      (MenuContext::isRunning) ends the run as a walk's end does: menu.log (ok=0, end=pc stop), the results
 *      (lab_report), back to HBC. wii_lab.py sends it when its timeout passes and a run is still alive, so a
 *      stuck run gives its logs and needs no power cycle. The lab has no listener on 4299 (hbc_home.c), so
 *      this is the only way in. It needs the main loop to run: a frozen CPU loop or IOS still answers nothing.
 *
 * Paths are relative to sd:/wiistation/ and may not contain "..", ':' or start with '/'. */
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "perf_prof.h"
#include <errno.h>
#include <unistd.h>
#include "lab_net.h"
#include "ws_crash.h"
#include "ogc_compat.h"   /* POLL*, ws_if_config() on libogc v3 */
#include "boot_guard.h"
#include "ws_paths.h"   /* WS_ROOT */
#include "ws_file.h"    /* ws_mkdirs */

#define LAB_ROOT WS_ROOT

static char lab_host[64];
static int lab_port;
/* the files to send back: wii_lab.py's RESULTS (10) + vram/vtl/vsig/hprof per game. 64 held
 * 13 games: a 17-game chain (library20) overflowed, and the extra WANT ended the exchange (FAIL). */
#define LAB_WANT_MAX 256
static char lab_want[LAB_WANT_MAX][96];
static int lab_nwant;
static u8 lab_buf[32 * 1024] __attribute__((aligned(32)));

void lab_args(int argc, char **argv)
{
	int i;
	for (i = 1; i < argc; i++) {
		char *c;
		if (!argv[i] || strncmp(argv[i], "lab=", 4))
			continue;
		snprintf(lab_host, sizeof lab_host, "%s", argv[i] + 4);
		c = strchr(lab_host, ':');
		lab_port = c ? atoi(c + 1) : 4300;
		if (c)
			*c = 0;
	}
}

int lab_active(void)
{
	return lab_host[0] != 0;
}

/* Each step and its result, on the TV and in sd:/wiistation/lab.log (wii_lab.py asks for it
 * back): the only witnesses when the PC never hears from the Wii. The console is libogc's,
 * on a framebuffer of its own, up before WiiStation's graphics exist; the Graphics
 * constructor (libgui/GraphicsGX.cpp) replaces it with its own video setup later. The log
 * is synced line by line: libfat keeps directory updates in its cache, and a Wii that is
 * reset while a step hangs lost the whole file. */
static int lab_console;
static u64 lab_t0;

static void lab_console_up(void)
{
	GXRModeObj *m;
	void *fb;
	CONF_Init();
	VIDEO_Init();
	m = VIDEO_GetPreferredMode(NULL);
	fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(m));   /* ponytail: kept, 0.6 MB MEM1, lab runs only */
	console_init(fb, 20, 20, m->fbWidth, m->xfbHeight, m->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(m);
	VIDEO_SetNextFramebuffer(fb);
	VIDEO_SetBlack(FALSE);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	lab_console = 1;
	lab_t0 = gettime();
	printf("\n  WiiStation lab mode: PC %s:%d\n\n", lab_host, lab_port);
}

static void lab_log(const char *what, long r)
{
	FILE *f;
	if (lab_console)
		printf("  %6.1f s  %s %ld\n", ticks_to_millisecs(diff_ticks(lab_t0, gettime())) / 1000.0, what, r);
	f = fopen(LAB_ROOT "lab.log", "a");
	if (f) {
		char when[32];
		perf_datetime(when, sizeof when);
		fprintf(f, "%s %s %ld\n", when, what, r);
		fflush(f);
		fsync(fileno(f));
		fclose(f);
	}
}

/* The buttons while the lab talks to the PC. Nothing else handles them, and a lab that waited
 * for a PC that did not answer (net_connect timed out after 190 s, five times) left a Wii that
 * took no power, reset or Wii Remote: it had to be held off. Reset now goes back to the
 * Homebrew Channel, power powers off, and no wait is longer than a few seconds at a time. */
#define LAB_CONNECT_MS 10000   /* one connect attempt */
#define LAB_IDLE_MS    30000   /* the PC silent in the middle of a transfer */
static volatile int lab_button;     /* 1 reset, 2 power */
static void lab_on_reset(void) { lab_button = 1; }
static void lab_on_power(void) { lab_button = 2; }
static resetcallback lab_old_reset;
static powercallback lab_old_power;

static void lab_buttons(int on)
{
	if (on) {
		lab_old_reset = SYS_SetResetCallback(lab_on_reset);
		lab_old_power = SYS_SetPowerCallback(lab_on_power);
	} else {
		SYS_SetResetCallback(lab_old_reset);
		SYS_SetPowerCallback(lab_old_power);
	}
}

/* A button was pressed: power goes off from here, reset makes the caller give up */
static int lab_pressed(void)
{
	if (lab_button == 2) {
		lab_log("power button: off", 0);
		net_deinit();
		SYS_ResetSystem(SYS_POWEROFF, 0, 0);
	}
	if (lab_button == 1)
		lab_log("reset button: back to HBC", 0);
	return lab_button != 0;
}

/* Wait for s to be ready (POLLIN or POLLOUT), a quarter second at a time */
static int lab_wait(s32 s, int events, int ms)
{
	struct pollsd p;
	int t;
	for (t = 0; t < ms; t += 250) {
		if (lab_pressed())
			return -1;
		p.socket = s;
		p.events = events;
		p.revents = 0;
		if (net_poll(&p, 1, 250) > 0 && (p.revents & (events | POLLERR | POLLHUP)))
			return (p.revents & events) ? 0 : -1;
	}
	return -1;
}

/* One connect that gives up after LAB_CONNECT_MS: the socket is non-blocking meanwhile */
static s32 lab_connect_one(s32 s, struct sockaddr_in *sa)
{
	u32 on = 1, off = 0;
	u64 t0 = gettime();
	s32 r;
	net_ioctl(s, FIONBIO, &on);
	for (;;) {
		r = net_connect(s, (struct sockaddr *)sa, sizeof *sa);
		if (r == -EISCONN) { r = 0; break; }
		if (r >= 0 || (r != -EINPROGRESS && r != -EALREADY))
			break;
		if (lab_pressed() || ticks_to_millisecs(diff_ticks(t0, gettime())) > LAB_CONNECT_MS) {
			r = -ETIMEDOUT;
			break;
		}
		usleep(100 * 1000);
	}
	net_ioctl(s, FIONBIO, &off);
	return r;
}

static s32 lab_connect(void)
{
	static int up;
	struct sockaddr_in sa;
	char ip[16] = "";
	s32 s, r = 0;
	int t;

	if (!up) {
		/* IOS brings the network up for a few seconds after a program starts (HBC had it
		 * a moment ago): net_init() says -EAGAIN until then, and must be asked again */
		for (t = 0; t < 300 && (r = net_init()) == -EAGAIN; t++)
			usleep(100 * 1000);
		lab_log("net_init", r);
		for (t = 0; t < 10 && !up; t++) {
			up = (r = ws_if_config(ip, NULL, NULL, true)) >= 0;
			if (!up)
				usleep(500 * 1000);
		}
		lab_log(up ? ip : "if_config failed", r);
		if (!up)
			return -1;
	}
	memset(&sa, 0, sizeof sa);
	sa.sin_family = AF_INET;
	sa.sin_port = htons(lab_port);
	if (!inet_aton(lab_host, &sa.sin_addr)) {
		lab_log("bad lab address", 0);
		return -1;
	}
	for (t = 0; t < 3 && !lab_pressed(); t++) {   /* the PC may still be setting up */
		s = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
		if (s < 0) {
			lab_log("net_socket", s);
			return -1;
		}
		r = lab_connect_one(s, &sa);
		lab_log("net_connect", r);
		if (r >= 0)
			return s;
		net_close(s);
		sleep(1);
	}
	return -1;
}

static int lab_send(s32 s, const void *p, int n)
{
	const u8 *b = p;
	while (n > 0) {
		s32 k;
		if (lab_wait(s, POLLOUT, LAB_IDLE_MS))
			return -1;
		k = net_send(s, b, n > 32768 ? 32768 : n, 0);
		if (k <= 0)
			return -1;
		b += k;
		n -= k;
	}
	return 0;
}

static int lab_line(s32 s, char *line, int max)
{
	int n = 0;
	while (n < max - 1) {
		char c;
		if (lab_wait(s, POLLIN, LAB_IDLE_MS) || net_recv(s, &c, 1, 0) != 1)
			return -1;
		if (c == '\n')
			break;
		if (c != '\r')
			line[n++] = c;
	}
	line[n] = 0;
	return n;
}

static int lab_path_ok(const char *p)
{
	return p[0] && p[0] != '/' && !strstr(p, "..") && !strchr(p, ':');
}

static void lab_stop_listen_start(void);

int lab_fetch(void)
{
	char line[256], full[256];
	s32 s;
	int ok = -1, lost = 0;

	if (!lab_active())
		return -1;
	/* LAB_ROOT itself first: a card that never had WiiStation's folder (5.6.0 moved it to
	 * sd:/wiistation) once took no file, said OK, and sat in the menu with no chain, out of
	 * reach (lab mode has no network for hbc.py). lab.log goes there before any PUT. */
	ws_mkdirs(LAB_ROOT);
	remove(LAB_ROOT "lab.log");
	remove(WS_DEBUG_DIR "crumb.log");   /* perf_prof.c's breadcrumb: one run's lines only */
#if PERF_PLAY
	remove(LAB_ROOT "crumb.log");       /* where a play build before WS_DEBUG_DIR wrote it */
#endif
	lab_console_up();
	lab_log(lab_host, lab_port);
	lab_buttons(1);
	if ((s = lab_connect()) < 0) {
		lab_log("no PC: back to HBC in 5 s", 0);
		sleep(5);
		lab_buttons(0);
		return -1;
	}
	lab_send(s, "HELLO WiiStation\n", 17);
	while (lab_line(s, line, sizeof line) >= 0) {
		if (!strcmp(line, "GO")) {
			ok = lost ? -1 : 0;
			if (lost)
				lab_log("files that could not be written", lost);
			break;
		}
		if (!strncmp(line, "WANT ", 5)) {   /* past the table or a bad path: not sent back, not fatal */
			if (lab_path_ok(line + 5) && lab_nwant < LAB_WANT_MAX)
				snprintf(lab_want[lab_nwant++], sizeof lab_want[0], "%s", line + 5);
			continue;
		}
		if (!strncmp(line, "PUT ", 4)) {
			char *path = strchr(line + 4, ' ');
			long left = atol(line + 4);
			FILE *f = NULL;
			if (path && lab_path_ok(path + 1)) {
				snprintf(full, sizeof full, LAB_ROOT "%s", path + 1);
				ws_mkdirs(full);   /* the folders it needs */
				f = fopen(full, "wb");
			}
			if (!f)
				lost++;   /* a file that cannot be written fails the run: GO answers FAIL */
			while (left > 0) {   /* read it even if it cannot be written, to stay in step */
				s32 k = lab_wait(s, POLLIN, LAB_IDLE_MS) ? -1 :
					net_recv(s, lab_buf, left > (long)sizeof lab_buf ? (s32)sizeof lab_buf : (s32)left, 0);
				if (k <= 0)
					break;
				if (f)
					fwrite(lab_buf, 1, k, f);
				left -= k;
				ws_alive();   /* a transfer is progress (the agent's hang watchdog) */
				boot_guard_stage("lab: a file from the PC");   /* and the boot guard's */
			}
			if (f)
				fclose(f);
			if (left > 0)
				break;
			continue;
		}
		break;   /* anything else: the PC side is not what we expect */
	}
	lab_send(s, ok ? "FAIL\n" : "OK\n", ok ? 5 : 3);
	net_close(s);
	lab_log(ok ? "the PC broke off: back to HBC in 5 s" : "files staged, starting the chain", lab_nwant);
	if (ok) {
		sleep(5);
	} else {
		perf_log_restart();   /* the PC emptied perf.log (stale results): its header again (perf_prof.c) */
		lab_stop_listen_start();
	}
	lab_buttons(0);
	return ok;
}

/* ---- the stop listener (see the header comment, 4) ---- */
#define LAB_STOP_PORT 4301
static volatile int lab_stop, lab_listen_quit;
static lwp_t lab_listen_thread;
static u8 lab_listen_stack[16 * 1024] __attribute__((aligned(32)));

int lab_stop_requested(void) { return lab_stop; }

/* STOP counts only from the PC that drives this run (lab=HOST:PORT); anyone else on the network gets ALIVE */
static int lab_from_host(const struct sockaddr_in *from)
{
	struct in_addr h;
	return inet_aton(lab_host, &h) && from->sin_addr.s_addr == h.s_addr;
}

static void *lab_listen_main(void *arg)
{
	struct sockaddr_in sa;
	struct pollsd p;
	s32 l = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
	(void)arg;
	if (l < 0)
		return NULL;
	memset(&sa, 0, sizeof sa);
	sa.sin_family = AF_INET;
	sa.sin_port = htons(LAB_STOP_PORT);
	sa.sin_addr.s_addr = INADDR_ANY;
	if (net_bind(l, (struct sockaddr *)&sa, sizeof sa) < 0 || net_listen(l, 1) < 0) {
		net_close(l);
		return NULL;
	}
	while (!lab_listen_quit) {
		p.socket = l;
		p.events = POLLIN;
		p.revents = 0;
		if (net_poll(&p, 1, 250) > 0 && (p.revents & POLLIN)) {
			struct sockaddr_in from;
			socklen_t fl = sizeof from;
			s32 c = net_accept(l, (struct sockaddr *)&from, &fl);
			if (c >= 0) {
				char buf[16];
				int n = 0;
				p.socket = c;
				p.revents = 0;
				if (net_poll(&p, 1, 2000) > 0 && (n = net_recv(c, buf, sizeof buf - 1, 0)) > 0) {
					buf[n] = 0;
					if (!strncmp(buf, "STOP", 4) && lab_from_host(&from)) {
						lab_stop = 1;
						net_send(c, "OK\n", 3, 0);
					} else
						net_send(c, "ALIVE\n", 6, 0);   /* anything else: still running */
				}
				net_close(c);
			}
		}
	}
	net_close(l);
	return NULL;
}

static void lab_stop_listen_start(void)
{
	LWP_CreateThread(&lab_listen_thread, lab_listen_main, NULL, lab_listen_stack, sizeof lab_listen_stack, 40);
}

void lab_report(void)
{
	char line[160], full[256];
	struct stat st;
	s32 s;
	int i;

	if (!lab_active())
		return;
	lab_listen_quit = 1;   /* the stop listener ends within a quarter second, whether or not the PC answers below */
	/* wii_lab.py sends autoinput.txt with every run; left on the card, a later start from the Homebrew Channel
	 * would read the lab's script (a "menubrowse" walk ended the menu with it) */
	remove(LAB_ROOT "autoinput.txt");
	lab_buttons(1);
	if ((s = lab_connect()) < 0) {
		usleep(400 * 1000);   /* the listener is gone before net_deinit */
		lab_buttons(0);
		return;
	}
	lab_send(s, "RESULTS\n", 8);
	for (i = 0; i < lab_nwant; i++) {
		FILE *f;
		snprintf(full, sizeof full, LAB_ROOT "%s", lab_want[i]);
#if defined(PERF_PROF) && PERF_PLAY
		play_lab_file(lab_want[i], full, sizeof full);   /* the play build's hb.log, play.log: this boot's dated file */
#endif
		if (stat(full, &st) || !(f = fopen(full, "rb")))
			continue;
		snprintf(line, sizeof line, "FILE %ld %s\n", (long)st.st_size, lab_want[i]);
		lab_send(s, line, strlen(line));
		for (;;) {
			size_t k = fread(lab_buf, 1, sizeof lab_buf, f);
			if (!k || lab_send(s, lab_buf, (int)k))
				break;
			ws_alive();
		}
		fclose(f);
	}
	lab_send(s, "END\n", 4);
	net_close(s);
	usleep(400 * 1000);
	lab_buttons(0);
}
