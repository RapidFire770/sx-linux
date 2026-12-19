/*
 * sxscan - Scan: scan a page on the network's scanner (a printer that
 * scans, say) and keep it on the laptop.
 *
 * The laptop can't talk to a scanner itself (no USB scanner driver, and a
 * network scanner wants more than this little program should do), so the
 * store server on a PC does it (tools/store-server.py --scan): it finds
 * the scanners (GET /scanners.txt: one "name|" a line), says what one can
 * do (GET /scanopts.txt?scanner=S: "KEY|Label|default|value=Name|..."
 * lines: source, colour, resolution, size, PDF or JPEG), scans (POST
 * /scan?scanner=S&o=KEY=VALUE...&pw=W&ph=H, answered with "Scanned N
 * pages", then "file|bytes" lines and "preview|file") and keeps the files
 * for a GET /scans/<file>. This program saves them in /data/scans (or
 * /root/scans when there is no /data) and shows the first page in grey,
 * from the server's small picture of it (a PGM; the PC needs Pillow for
 * it).
 *
 *   sxscan                       the Scan window
 *   sxscan -l                    list the scanners and their choices
 *   sxscan -t [-S scanner] [-o KEY=VALUE]...   scan without the window
 *
 * The scan itself can take a minute: the window stays alive meanwhile
 * (the server's answer comes in as a GrRegisterInput event). Every other
 * wait for the PC goes through wait_fd(), which keeps the window painted
 * and closable and gives up after a while, so a PC that stops answering
 * can't leave a window that won't close.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include "nano-X.h"

#ifndef BINDIR
#define BINDIR		"/usr/bin/"
#endif
#define CONF_FILE	"/etc/sxstore.conf"	/* the Store's server */

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)

#define WIN_W		484
#define ROW_Y		12			/* the first choice */
#define ROW_H		30
#define LAB_X		10
#define BOX_X		92
#define BOX_W		188
#define BOX_H		22
#define PV_W		176			/* the preview, inside its frame */
#define PV_H		228
#define PV_X		(WIN_W - PV_W - 12)
#define PV_Y		12
#define BTN_Y		(PV_Y + PV_H + 14)
#define BTN_W		80
#define BTN_H		24
#define FOLD_W		100
#define STAT_Y		(BTN_Y + BTN_H + 10)
#define WIN_H		(STAT_Y + 18)
#define CHOICE_MAX	7			/* the scanner and its 6 */

static GR_WINDOW_ID win;
static GR_GC_ID gc;
static int font_h = 13;
static char server[48], host[40];
static char status[80];
static int text_mode;
static int scan_fd = -1;		/* the scan the server is doing */
static unsigned char pv[PV_W * PV_H];	/* the preview: 0 black .. 3 white */
static int pv_w, pv_h;
static char dir[200];			/* where scans are kept */
static char last[48];			/* the last file saved */
static const char *cmd_opts[8];		/* -o in text mode */
static int ncmd_opts;

#include "sxnet.h"
#include "sxpaint.h"
#include "sxchoice.h"

/* ---------- drawing ---------- */

static void fill(GR_COLOR col, int x, int y, int wd, int ht)
{
	GrSetGCForeground(gc, col);
	GrFillRect(win, gc, x, y, wd, ht);
}

static void line(GR_COLOR col, int x0, int y0, int x1, int y1)
{
	GrSetGCForeground(gc, col);
	GrLine(win, gc, x0, y0, x1, y1);
}

static void box3d(int x, int y, int wd, int ht, GR_COLOR tl, GR_COLOR br)
{
	line(tl, x, y, x + wd - 1, y);
	line(tl, x, y, x, y + ht - 1);
	line(br, x, y + ht - 1, x + wd - 1, y + ht - 1);
	line(br, x + wd - 1, y, x + wd - 1, y + ht - 1);
}

static int text_width(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, strlen(s), GR_TFASCII, &w, &h, &b);
	return w;
}

static void text(GR_COLOR col, int x, int y, const char *s)
{
	GrSetGCForeground(gc, col);
	GrText(win, gc, x, y, (void *)s, strlen(s), GR_TFASCII | GR_TFTOP);
}

static void button(int x, int y, int wd, const char *label, int on)
{
	fill(C_FACE, x, y, wd, BTN_H);
	box3d(x, y, wd, BTN_H, C_WHITE, C_BLACK);
	box3d(x + 1, y + 1, wd - 2, BTN_H - 2, C_FACE, C_DKGRAY);
	if (!on)
		text(C_WHITE, x + (wd - text_width(label)) / 2 + 1, y + (BTN_H - font_h) / 2 + 1, label);
	text(on ? C_BLACK : C_DKGRAY, x + (wd - text_width(label)) / 2,
	     y + (BTN_H - font_h) / 2, label);
}

static void draw_status(void)
{
	fill(C_FACE, 0, STAT_Y, WIN_W, WIN_H - STAT_Y);
	box3d(2, STAT_Y + 1, WIN_W - 4, WIN_H - STAT_Y - 2, C_DKGRAY, C_WHITE);
	text(C_BLACK, 6, STAT_Y + (WIN_H - STAT_Y - font_h) / 2, status);
}

static void say(const char *s)
{
	if (text_mode) {
		printf("%s\n", s);
		return;
	}
	snprintf(status, sizeof(status), "%s", s);
	draw_status();
	GrFlush();
}

static void draw_choices(void)
{
	int i;

	fill(C_FACE, 0, 0, PV_X - 4, BTN_Y - 4);
	for (i = 0; i < nch; i++) {
		char lab[20];

		snprintf(lab, sizeof(lab), "%s:", ch[i].label);
		text(C_BLACK, LAB_X, ROW_Y + i * ROW_H + (BOX_H - font_h) / 2, lab);
		choice_draw(win, i, BOX_X, ROW_Y + i * ROW_H, BOX_W, BOX_H);
	}
}

static void draw_buttons(void)
{
	fill(C_FACE, 0, BTN_Y, WIN_W, BTN_H);
	button(LAB_X, BTN_Y, BTN_W, scan_fd >= 0 ? "Scanning" : "Scan",
	       scan_fd < 0 && nch > 0);
	button(LAB_X + BTN_W + 8, BTN_Y, FOLD_W, "Open Folder", dir[0] != '\0');
	button(WIN_W - BTN_W - 12, BTN_Y, BTN_W, "Close", 1);
}

static const GR_COLOR greys[4] = { C_BLACK, C_DKGRAY, C_FACE, C_WHITE };

/* the preview in its frame; each pixel is drawn once, in its colour */
static void draw_preview(void)
{
	static GR_BITMAP bits[16 * ((PV_W + 15) / 16)];
	int words = (pv_w + 15) / 16, x0, y0, y, r, c, x, any;

	box3d(PV_X - 2, PV_Y - 2, PV_W + 4, PV_H + 4, C_DKGRAY, C_WHITE);
	box3d(PV_X - 1, PV_Y - 1, PV_W + 2, PV_H + 2, C_BLACK, C_FACE);
	if (!pv_w) {
		const char *s = "The page shows here";

		fill(C_DKGRAY, PV_X, PV_Y, PV_W, PV_H);
		text(C_FACE, PV_X + (PV_W - text_width(s)) / 2, PV_Y + PV_H / 2 - font_h / 2, s);
		return;
	}
	x0 = PV_X + (PV_W - pv_w) / 2;
	y0 = PV_Y + (PV_H - pv_h) / 2;
	/* the grey around a page smaller than the frame */
	if (pv_h < PV_H) {
		fill(C_DKGRAY, PV_X, PV_Y, PV_W, y0 - PV_Y);
		fill(C_DKGRAY, PV_X, y0 + pv_h, PV_W, PV_Y + PV_H - y0 - pv_h);
	}
	if (pv_w < PV_W) {
		fill(C_DKGRAY, PV_X, y0, x0 - PV_X, pv_h);
		fill(C_DKGRAY, x0 + pv_w, y0, PV_X + PV_W - x0 - pv_w, pv_h);
	}
	for (y = 0; y < pv_h; y += 16) {
		int rows = pv_h - y < 16 ? pv_h - y : 16;

		for (c = 0; c < 4; c++) {
			memset(bits, 0, sizeof(bits));
			any = 0;
			for (r = 0; r < rows; r++)
				for (x = 0; x < pv_w; x++)
					if (pv[(y + r) * pv_w + x] == c) {
						bits[r * words + x / 16] |= 0x8000 >> (x & 15);
						any = 1;
					}
			if (!any)
				continue;
			GrSetGCForeground(gc, greys[c]);
			GrBitmap(win, gc, x0, y0 + y, pv_w, rows, bits);
		}
	}
}

static void draw_all(void)
{
	if (in_paint(0, 0, PV_X - 4, BTN_Y - 4))
		draw_choices();
	if (in_paint(PV_X - 4, 0, WIN_W - PV_X + 4, BTN_Y - 4)) {
		fill(C_FACE, PV_X - 4, 0, WIN_W - PV_X + 4, PV_Y - 2);
		fill(C_FACE, PV_X - 4, PV_Y - 2, 2, PV_H + 4);
		fill(C_FACE, PV_X + PV_W + 2, PV_Y - 2, WIN_W - PV_X - PV_W - 2, PV_H + 4);
		fill(C_FACE, PV_X - 4, PV_Y + PV_H + 2, WIN_W - PV_X + 4, BTN_Y - PV_Y - PV_H - 2);
		draw_preview();
	}
	if (in_paint(0, BTN_Y, WIN_W, BTN_H))
		draw_buttons();
	if (in_paint(0, STAT_Y, WIN_W, WIN_H - STAT_Y))
		draw_status();
}

/* ---------- the server ---------- */

#define ANSWER_SECS	90	/* for the first scanner list the PC looks around */
#define DATA_SECS	30	/* between two pieces of a file */

static void quit(void)
{
	GrClose();
	exit(0);
}

/*
 * Wait up to secs for something to read on fd: 0 when there is, -1 when
 * the time ran out (said so). The window keeps working meanwhile as far as
 * it can: it repaints, and Close, the close box and Esc end the program.
 */
static int wait_fd(int fd, int secs)
{
	time_t end = time(NULL) + secs;
	GR_EVENT ev;

	if (text_mode) {
		struct pollfd pf;

		pf.fd = fd;
		pf.events = POLLIN;
		if (poll(&pf, 1, secs * 1000) > 0)
			return 0;
	} else {
		GrRegisterInput(fd);
		while (time(NULL) < end) {
			GrGetNextEventTimeout(&ev, ex_on ? EXPOSE_WAIT : 500);
			switch (ev.type) {
			case GR_EVENT_TYPE_FDINPUT:
				if (ev.fdinput.fd == fd) {
					GrUnregisterInput(fd);
					return 0;
				}
				break;
			case GR_EVENT_TYPE_TIMEOUT:
				expose_paint(draw_all);
				break;
			case GR_EVENT_TYPE_EXPOSURE:
				if (ev.exposure.wid == win)
					expose_add(&ev.exposure);
				break;
			case GR_EVENT_TYPE_CLOSE_REQ:
				quit();
				break;
			case GR_EVENT_TYPE_KEY_DOWN:
				if (ev.keystroke.ch == MWKEY_ESCAPE)
					quit();
				break;
			case GR_EVENT_TYPE_BUTTON_DOWN:
				if (ev.button.wid == win &&
				    ev.button.x >= WIN_W - BTN_W - 12 &&
				    ev.button.x < WIN_W - 12 &&
				    ev.button.y >= BTN_Y && ev.button.y < BTN_Y + BTN_H)
					quit();
				break;
			}
		}
		GrUnregisterInput(fd);
		expose_paint(draw_all);
	}
	say("The PC stopped answering. Is the store server still running?");
	return -1;
}

static int open_server(void)
{
	char msg[80];
	int fd;

	if (!server[0]) {
		say("No server yet: set it with Server... in the Store");
		return -1;
	}
	fd = net_server(server, host, sizeof(host));
	if (fd < 0) {
		snprintf(msg, sizeof(msg), "Can't reach the server at %s", server);
		say(msg);
	}
	return fd;
}

/* URL-encode s onto the end of out */
static void enc(char *out, int size, const char *s)
{
	static const char hex[] = "0123456789ABCDEF";
	int n = strlen(out);

	for (; *s && n < size - 4; s++) {
		unsigned char c = *s;

		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
			out[n++] = c;
		else {
			out[n++] = '%';
			out[n++] = hex[c >> 4];
			out[n++] = hex[c & 15];
		}
	}
	out[n] = '\0';
}

/* send a request; the socket, or -1 (said why) */
static int request(const char *method, const char *path)
{
	char req[640];
	int fd = open_server();

	if (fd < 0)
		return -1;
	snprintf(req, sizeof(req), "%s %s HTTP/1.0\r\nHost: %s\r\nContent-Length: 0\r\n\r\n",
	         method, path, host);
	if (net_write_all(fd, req, strlen(req)) < 0) {
		close(fd);
		say("The server closed the connection");
		return -1;
	}
	return fd;
}

/* the whole answer to a request on fd into buf; its length, or -1 */
static int answer(int fd, char *buf, int size)
{
	char why[72];
	int n, len;

	if (wait_fd(fd, ANSWER_SECS) < 0) {
		close(fd);
		return -1;
	}
	len = net_reply(fd, buf, size, why, sizeof(why));
	while (len >= 0 && len < size - 1) {
		if (wait_fd(fd, DATA_SECS) < 0) {
			close(fd);
			return -1;
		}
		n = read(fd, buf + len, size - 1 - len);
		if (n <= 0)
			break;
		len += n;
	}
	close(fd);
	if (len < 0) {
		say(why);
		return -1;
	}
	buf[len] = '\0';
	return len;
}

/* the scanner's choices, after the scanner one */
static void load_options(void)
{
	static char buf[1536];
	char path[128];
	int fd;

	nch = 1;
	strcpy(path, "/scanopts.txt?scanner=");
	enc(path, sizeof(path), ch[0].val[ch[0].cur]);
	fd = request("GET", path);
	if (fd >= 0 && answer(fd, buf, sizeof(buf)) >= 0)
		choice_parse_all(buf);
}

/* the scanners the PC found */
static void load_scanners(void)
{
	static char buf[768];
	struct choice *c;
	char *p, *e;
	int fd;

	nch = 0;
	fd = request("GET", "/scanners.txt");
	if (fd < 0 || answer(fd, buf, sizeof(buf)) < 0)
		return;
	c = choice_add("scanner", "Scanner");
	for (p = buf; *p; p = e) {
		e = strchr(p, '\n');
		if (e)
			*e++ = '\0';
		else
			e = p + strlen(p);
		p[strcspn(p, "|\r")] = '\0';
		if (*p)
			choice_value(c, p, p);
	}
	if (!c->n) {
		nch = 0;
		say("The PC found no scanner");
		return;
	}
	load_options();
	if (!text_mode)
		say("Put the page on the scanner, then Scan");
}

/* where scans go: /data/scans when /data is the card's data partition */
static void pick_dir(void)
{
	struct stat d, r;

	if (stat("/data", &d) == 0 && stat("/", &r) == 0 && d.st_dev != r.st_dev)
		strcpy(dir, "/data/scans");
	else {			/* the home folder of whoever signed in */
		const char *h = getenv("HOME");
		snprintf(dir, sizeof(dir), "%s/scans", h && h[0] == '/' ? h : "/root");
	}
	mkdir(dir, 0755);
}

/* GET /scans/<name> into dir/<name>; 0 when it arrived whole */
static int fetch(const char *name, long size)
{
	char path[96], file[80], tmp[84], buf[1024], why[72], msg[64];
	long got = 0, next = 32768;
	int fd, out, n;

	strcpy(path, "/scans/");
	enc(path, sizeof(path), name);
	fd = request("GET", path);
	if (fd < 0)
		return -1;
	if (wait_fd(fd, ANSWER_SECS) < 0) {
		close(fd);
		return -1;
	}
	n = net_reply(fd, buf, sizeof(buf), why, sizeof(why));
	if (n < 0) {
		close(fd);
		say(why);
		return -1;
	}
	snprintf(file, sizeof(file), "%s/%s", dir, name);
	snprintf(tmp, sizeof(tmp), "%s.part", file);
	out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out < 0) {
		close(fd);
		say("Can't write in the scans folder");
		return -1;
	}
	do {
		if (n > 0 && write(out, buf, n) != n) {
			got = -1;
			break;
		}
		got += n;
		if (got >= next && !text_mode) {
			snprintf(msg, sizeof(msg), "Saving %s... %ld KB", name, got / 1024);
			say(msg);
			next = got + 32768;
		}
		if (wait_fd(fd, DATA_SECS) < 0) {
			got = -2;
			break;
		}
	} while ((n = read(fd, buf, sizeof(buf))) > 0);
	close(fd);
	if (close(out) < 0 || got != size || rename(tmp, file) < 0) {
		unlink(tmp);
		if (got != -2)	/* -2: wait_fd said why */
			say(got < 0 ? "The card is full: the scan wasn't saved" :
			    "The scan didn't arrive whole");
		return -1;
	}
	snprintf(last, sizeof(last), "%s", name);
	return 0;
}

/* a 4x4 ordered dither between the four greys the screen has */
static const unsigned char bayer[16] = {
	0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5
};

static int grey_level(int g, int x, int y)
{
	static const int lv[4] = { 0, 128, 192, 255 };
	int lo = g < 128 ? 0 : g < 192 ? 1 : 2;

	return (g - lv[lo]) * 16 / (lv[lo + 1] - lv[lo]) > bayer[(y & 3) * 4 + (x & 3)] ?
	       lo + 1 : lo;
}

/* GET the server's PGM of the first page into pv[] */
static void fetch_preview(const char *name)
{
	static char buf[PV_W * PV_H + 64];
	char path[96], *p;
	int fd, len, w, h, max, x, y;

	strcpy(path, "/scans/");
	enc(path, sizeof(path), name);
	fd = request("GET", path);
	if (fd < 0 || (len = answer(fd, buf, sizeof(buf))) < 0)
		return;
	if (sscanf(buf, "P5 %d %d %d", &w, &h, &max) != 3 || w < 1 || h < 1 ||
	    w > PV_W || h > PV_H)
		return;
	/* the pixels start after the third number and one space */
	p = buf + 2;
	for (x = 0; x < 3; x++) {
		while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')
			p++;
		while (*p >= '0' && *p <= '9')
			p++;
	}
	p++;
	if (p + w * h > buf + len)
		return;
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			pv[y * w + x] = grey_level((unsigned char)p[y * w + x], x, y);
	pv_w = w;
	pv_h = h;
}

/* send the scan; the socket the answer will come on, or -1 */
static int scan_start(void)
{
	char path[512], kv[72];
	int i, j;

	strcpy(path, "/scan?scanner=");
	enc(path, sizeof(path) - 40, ch[0].val[ch[0].cur]);
	for (i = 1; i < nch; i++) {
		for (j = 0; j < ncmd_opts; j++)	/* -o wins over the choice */
			if (!strncmp(cmd_opts[j], ch[i].key, strlen(ch[i].key)) &&
			    cmd_opts[j][strlen(ch[i].key)] == '=')
				break;
		if (j < ncmd_opts)
			continue;
		snprintf(kv, sizeof(kv), "%s=%s", ch[i].key, ch[i].val[ch[i].cur]);
		strcat(path, "&o=");
		enc(path, sizeof(path) - 40, kv);
	}
	for (i = 0; i < ncmd_opts; i++) {
		strcat(path, "&o=");
		enc(path, sizeof(path) - 40, cmd_opts[i]);
	}
	snprintf(path + strlen(path), 40, "&pw=%d&ph=%d", PV_W, PV_H);
	return request("POST", path);
}

/* the server's answer to a scan: fetch the files and the preview */
static int scan_finish(int fd)
{
	static char buf[1024];
	char head[40], msg[80], *p, *e, *bar, preview[48] = "";
	int nfiles = 0, failed = 0;

	if (answer(fd, buf, sizeof(buf)) < 0)
		return -1;
	snprintf(head, sizeof(head), "%.*s", (int)strcspn(buf, "\r\n"), buf);
	pick_dir();
	p = buf + strcspn(buf, "\n");
	for (; *p; p = e) {
		if (*p == '\n')
			p++;
		e = p + strcspn(p, "\n");
		if (*e)
			*e++ = '\0';
		bar = strchr(p, '|');
		if (!bar)
			continue;
		*bar++ = '\0';
		if (!strcmp(p, "preview")) {
			snprintf(preview, sizeof(preview), "%s", bar);
			continue;
		}
		if (strchr(p, '/') || p[0] == '.' || !p[0])
			continue;	/* only plain names from the server */
		if (!text_mode) {
			snprintf(msg, sizeof(msg), "%s; saving it...", head);
			say(msg);
		}
		if (fetch(p, atol(bar)) == 0)
			nfiles++;
		else
			failed = 1;
	}
	if (failed)
		return -1;		/* the status says why */
	if (!nfiles) {
		say("The server sent no file");
		return -1;
	}
	if (preview[0] && !text_mode) {
		say("Making the preview...");
		fetch_preview(preview);
		draw_preview();
	}
	if (nfiles == 1)
		snprintf(msg, sizeof(msg), "Saved %s/%s", dir, last);
	else
		snprintf(msg, sizeof(msg), "Saved %d files in %s", nfiles, dir);
	if (preview[0] == '\0' && !text_mode)
		strncat(msg, " (no preview)", sizeof(msg) - strlen(msg) - 1);
	say(msg);
	return 0;
}

/* ---------- text mode ---------- */

static int usage(void)
{
	fprintf(stderr, "usage: sxscan                   the Scan window\n"
	                "       sxscan -l                list the scanners and their choices\n"
	                "       sxscan -t [-S scanner] [-o KEY=VALUE]...  scan\n");
	return 2;
}

static int text_main(int argc, char **argv)
{
	const char *want = NULL;
	int i, j, list = !strcmp(argv[1], "-l"), fd;

	text_mode = 1;
	for (i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "-S") && i + 1 < argc)
			want = argv[++i];
		else if (!strcmp(argv[i], "-o") && i + 1 < argc && ncmd_opts < 8)
			cmd_opts[ncmd_opts++] = argv[++i];
		else
			return usage();
	}
	load_scanners();
	if (!nch)
		return 1;
	if (want) {
		for (i = 0; i < ch[0].n && strcmp(ch[0].val[i], want); i++)
			;
		if (i == ch[0].n) {
			fprintf(stderr, "sxscan: no scanner called %s\n", want);
			return 1;
		}
		ch[0].cur = i;
		load_options();
	}
	if (list) {
		for (i = 0; i < nch; i++) {
			printf("%s (%s):", ch[i].label, ch[i].key);
			for (j = 0; j < ch[i].n; j++)
				printf(" %s%s", ch[i].val[j], j == ch[i].def ? "*" : "");
			printf("\n");
		}
		return 0;
	}
	printf("Scanning...\n");
	fflush(stdout);
	fd = scan_start();
	return fd < 0 || scan_finish(fd) < 0;
}

/* ---------- the window ---------- */

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void do_scan(void)
{
	if (scan_fd >= 0 || !nch)
		return;
	say("Scanning... the scanner is working");
	scan_fd = scan_start();
	if (scan_fd < 0)
		return;
	GrRegisterInput(scan_fd);
	draw_buttons();
}

static void scan_done(void)
{
	int fd = scan_fd;

	GrUnregisterInput(fd);
	scan_fd = -1;
	scan_finish(fd);
	draw_buttons();
}

static void open_folder(void)
{
	if (!dir[0])
		return;
	if (vfork() == 0) {
		execl(BINDIR "sxfiles", "sxfiles", dir, (char *)NULL);
		_exit(1);
	}
}

static void click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y, i;

	GrSetFocus(win);
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN))
		return;
	for (i = 0; i < nch; i++)
		if (in_rect(x, y, BOX_X, ROW_Y + i * ROW_H, BOX_W, BOX_H)) {
			if (scan_fd < 0)
				choice_popup(win, i, BOX_X, ROW_Y + i * ROW_H, BOX_W, BOX_H,
				             WIN_W, WIN_H);
			return;
		}
	if (in_rect(x, y, LAB_X, BTN_Y, BTN_W, BTN_H))
		do_scan();
	else if (in_rect(x, y, LAB_X + BTN_W + 8, BTN_Y, FOLD_W, BTN_H))
		open_folder();
	else if (in_rect(x, y, WIN_W - BTN_W - 12, BTN_Y, BTN_W, BTN_H))
		quit();
}

static void key(int k)
{
	switch (k) {
	case MWKEY_ENTER: case '\n': case ' ':
		do_scan();
		break;
	case MWKEY_ESCAPE:
		quit();
	}
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	int fd, n;

	signal(SIGCHLD, SIG_IGN);	/* Files, from Open Folder */
	signal(SIGPIPE, SIG_IGN);
	fd = open(CONF_FILE, O_RDONLY);
	if (fd >= 0) {
		n = read(fd, server, sizeof(server) - 1);
		close(fd);
		server[n > 0 ? n : 0] = '\0';
		server[strcspn(server, " \r\n")] = '\0';
	}
	if (argc > 1 && (!strcmp(argv[1], "-t") || !strcmp(argv[1], "-l")))
		return text_main(argc, argv);
	if (argc > 1)
		return usage();

	if (GrOpen() < 0) {
		fprintf(stderr, "sxscan: can't open Nano-X\n");
		return 1;
	}
	theme_load();
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	{
		GR_SIZE w, h, b;

		GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
		font_h = h;
	}
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE, "Scan",
	                    GR_ROOT_WINDOW_ID, -1, -1, WIN_W, WIN_H, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
	               GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_WHEEL);
	GrMapWindow(win);
	GrSetFocus(win);
	strcpy(status, "Asking the PC for its scanners...");
	for (;;) {			/* the list once the window is up */
		GrGetNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_EXPOSURE && ev.exposure.wid == win)
			break;
		if (ev.type == GR_EVENT_TYPE_CLOSE_REQ)
			return 0;
	}
	draw_all();
	GrFlush();
	load_scanners();
	draw_choices();
	draw_buttons();

	for (;;) {
		if (ex_on)
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else
			GrGetNextEvent(&ev);
		n = choice_event(&ev);
		if (n >= 0) {		/* a new value from a list */
			if (n == 0) {	/* another scanner: its own choices */
				say("Asking the PC what this scanner can do...");
				load_options();
				draw_choices();
				say("Put the page on the scanner, then Scan");
			} else
				choice_draw(win, n, BOX_X, ROW_Y + n * ROW_H, BOX_W, BOX_H);
		}
		if (n != -1)
			continue;
		switch (ev.type) {
		case GR_EVENT_TYPE_TIMEOUT:
			expose_paint(draw_all);
			break;
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.wid == win)
				expose_add(&ev.exposure);
			break;
		case GR_EVENT_TYPE_FDINPUT:
			if (ev.fdinput.fd == scan_fd)
				scan_done();
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			click(&ev.button);
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			key(ev.keystroke.ch);
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			GrClose();
			return 0;
		}
	}
}
