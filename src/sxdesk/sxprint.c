/*
 * sxprint - Print: send a file to a printer on a PC on the network.
 *
 * The laptop has no printer port driver; the store server on a PC
 * (tools/store-server.py --print) prints for it. This asks the server for
 * its printers (GET /printers.txt: name|1 for the default|) and sends the
 * file with PUT /print/<file name>?printer=P&copies=N&layout=landscape.
 * The PC does the rest: text files print as they are, pictures and other
 * files go through the PC's own programs. The server is the Store's
 * (/etc/sxstore.conf, set with Server... in the Store).
 *
 *   sxprint FILE                 the Print window: printer, copies, landscape
 *   sxprint -t [-P printer] [-n copies] [-L] FILE
 *                                print without the window (default printer)
 *   sxprint -l                   list the PC's printers
 *
 * Files (right-click > Print...) and the Text Editor (File > Print...)
 * open the window.
 *
 * Keys: Up/Down choose the printer, + and - the copies, L landscape,
 * Enter prints, Esc closes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#ifndef ELKS
#include <netdb.h>
#endif
#include "nano-X.h"

#define CONF_FILE	"/etc/sxstore.conf"	/* the Store's server */
#define PRINT_MAX	(4L * 1024 * 1024)	/* the server's limit */

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define C_NAVY		GR_RGB(0, 0, 128)

#define WIN_W		340
#define WIN_H		262
#define BTN_W		80
#define BTN_H		24
#define LIST_Y		46
#define ROW_H		18
#define ROWS		5
#define LIST_H		(ROWS * ROW_H + 4)
#define COP_Y		(LIST_Y + LIST_H + 12)
#define LAND_Y		(COP_Y + 32)
#define BTN_Y		(LAND_Y + 30)
#define STAT_Y		(WIN_H - 18)
#define NUM_X		70		/* the copies box */
#define NUM_W		36

#define MAXPR		12

struct printer {
	char name[40];
	int def;
};

static GR_WINDOW_ID win;
static GR_GC_ID gc;
static int font_h = 13;
static char server[48], host[40];
static char status[80];
static const char *file;
static struct printer prs[MAXPR];
static int npr, sel, top;
static int copies = 1, landscape;
static int text_mode;

#include "sxnet.h"
#include "sxpaint.h"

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

static void raised(int x, int y, int wd, int ht)
{
	box3d(x, y, wd, ht, C_WHITE, C_BLACK);
	box3d(x + 1, y + 1, wd - 2, ht - 2, C_FACE, C_DKGRAY);
}

static void sunken(int x, int y, int wd, int ht)
{
	box3d(x, y, wd, ht, C_DKGRAY, C_WHITE);
	box3d(x + 1, y + 1, wd - 2, ht - 2, C_BLACK, C_FACE);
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
	raised(x, y, wd, BTN_H);
	if (!on)
		text(C_WHITE, x + (wd - text_width(label)) / 2 + 1, y + (BTN_H - font_h) / 2 + 1, label);
	text(on ? C_BLACK : C_DKGRAY, x + (wd - text_width(label)) / 2,
	     y + (BTN_H - font_h) / 2, label);
}

static void checkbox(int x, int y, int on, const char *label)
{
	fill(C_WHITE, x + 2, y + 2, 9, 9);
	sunken(x, y, 13, 13);
	if (on) {
		int i;

		for (i = 0; i < 3; i++) {	/* a tick */
			line(C_BLACK, x + 3, y + 5 + i, x + 5, y + 7 + i);
			line(C_BLACK, x + 5, y + 7 + i, x + 9, y + 3 + i);
		}
	}
	text(C_BLACK, x + 20, y + (13 - font_h) / 2, label);
}

static void draw_status(void)
{
	fill(C_FACE, 0, STAT_Y, WIN_W, WIN_H - STAT_Y);
	sunken(2, STAT_Y + 1, WIN_W - 4, WIN_H - STAT_Y - 2);
	text(C_BLACK, 6, STAT_Y + (WIN_H - STAT_Y - font_h) / 2, status);
}

/* the message in the status line (or on the terminal) */
static void say(const char *s)
{
	if (text_mode) {
		printf("%s\n", s);
		return;
	}
	strncpy(status, s, sizeof(status) - 1);
	status[sizeof(status) - 1] = '\0';
	draw_status();
	GrFlush();
}

static void draw_row(int i)
{
	int y = LIST_Y + 2 + (i - top) * ROW_H;
	char buf[56];

	if (i < top || i >= top + ROWS)
		return;
	fill(i == sel && i < npr ? C_NAVY : C_WHITE, 10, y, WIN_W - 20, ROW_H);
	if (i >= npr)
		return;
	snprintf(buf, sizeof(buf), "%s%s", prs[i].name, prs[i].def ? " (default)" : "");
	text(i == sel ? C_WHITE : C_BLACK, 16, y + (ROW_H - font_h) / 2, buf);
}

static void draw_list(void)
{
	int i;

	sunken(8, LIST_Y, WIN_W - 16, LIST_H);
	for (i = top; i < top + ROWS; i++)
		draw_row(i);
}

static void draw_copies(void)
{
	char buf[8];

	fill(C_FACE, 0, COP_Y - 4, WIN_W, LAND_Y - COP_Y);
	text(C_BLACK, 12, COP_Y + (BTN_H - font_h) / 2, "Copies:");
	fill(C_WHITE, NUM_X + 2, COP_Y + 2, NUM_W - 4, BTN_H - 4);
	sunken(NUM_X, COP_Y, NUM_W, BTN_H);
	snprintf(buf, sizeof(buf), "%d", copies);
	text(C_BLACK, NUM_X + (NUM_W - text_width(buf)) / 2, COP_Y + (BTN_H - font_h) / 2, buf);
	button(NUM_X + NUM_W + 4, COP_Y, BTN_H, "-", copies > 1);
	button(NUM_X + NUM_W + 4 + BTN_H + 2, COP_Y, BTN_H, "+", copies < 99);
}

static void draw_rest(void)
{
	fill(C_FACE, 0, LAND_Y - 4, WIN_W, STAT_Y - LAND_Y + 4);
	checkbox(12, LAND_Y, landscape, "Landscape (the page turned sideways)");
	button(WIN_W - 2 * BTN_W - 18, BTN_Y, BTN_W, "Print", npr > 0);
	button(WIN_W - BTN_W - 10, BTN_Y, BTN_W, "Cancel", 1);
}

static void draw_all(void)
{
	char buf[64];
	const char *base = strrchr(file, '/');

	if (in_paint(0, 0, WIN_W, LIST_Y)) {
		fill(C_FACE, 0, 0, WIN_W, LIST_Y);
		snprintf(buf, sizeof(buf), "Print %s", base ? base + 1 : file);
		text(C_BLACK, 12, 8, buf);
		text(C_BLACK, 12, LIST_Y - font_h - 4, "Printer:");
	}
	if (in_paint(0, LIST_Y, WIN_W, LIST_H))
		draw_list();
	if (in_paint(0, COP_Y - 4, WIN_W, LAND_Y - COP_Y))
		draw_copies();
	if (in_paint(0, LAND_Y - 4, WIN_W, STAT_Y - LAND_Y + 4))
		draw_rest();
	if (in_paint(0, STAT_Y, WIN_W, WIN_H - STAT_Y))
		draw_status();
}

static void select_row(int i)
{
	int old = sel, oldtop = top;

	if (i >= npr)
		i = npr - 1;
	if (i < 0)
		i = 0;
	sel = i;
	if (sel < top)
		top = sel;
	if (sel >= top + ROWS)
		top = sel - ROWS + 1;
	if (top != oldtop)
		draw_list();
	else {
		draw_row(old);
		draw_row(sel);
	}
}

/* ---------- the server ---------- */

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

/* "name|1|" lines into prs[], the default first chosen */
static void load_printers(void)
{
	static char buf[768];
	char req[96], why[64], *p, *e, *bar;
	int fd, n, len;

	npr = sel = top = 0;
	fd = open_server();
	if (fd < 0)
		return;
	snprintf(req, sizeof(req), "GET /printers.txt HTTP/1.0\r\nHost: %s\r\n\r\n", host);
	len = -1;
	if (net_write_all(fd, req, strlen(req)) == 0)
		len = net_reply(fd, buf, sizeof(buf), why, sizeof(why));
	else
		strcpy(why, "The server closed the connection");
	while (len >= 0 && len < (int)sizeof(buf) - 1 &&
	       (n = read(fd, buf + len, sizeof(buf) - 1 - len)) > 0)
		len += n;
	close(fd);
	if (len < 0) {
		say(why);
		return;
	}
	buf[len] = '\0';
	for (p = buf; *p && npr < MAXPR; p = e) {
		e = strchr(p, '\n');
		if (e)
			*e++ = '\0';
		else
			e = p + strlen(p);
		bar = strchr(p, '|');
		if (!bar || bar == p)
			continue;
		*bar = '\0';
		snprintf(prs[npr].name, sizeof(prs[npr].name), "%s", p);
		prs[npr].def = bar[1] == '1';
		if (prs[npr].def)
			sel = npr;
		npr++;
	}
	if (sel >= ROWS)
		top = sel - ROWS + 1;
	if (!npr)
		say("The PC has no printers set up");
	else if (!text_mode)
		say(npr == 1 ? "1 printer on the PC" : "Choose a printer");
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

/* send the file; 0 when the PC took it (the status says to which printer) */
static int send_file(const char *printer)
{
	static char req[320];
	char buf[512], why[72], *base;
	struct stat st;
	long left, done = 0, next = 16384;
	int fd, sock, n;

	fd = open(file, O_RDONLY);
	if (fd < 0 || fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) {
		if (fd >= 0)
			close(fd);
		say("Can't read that file");
		return -1;
	}
	if (st.st_size > PRINT_MAX) {
		close(fd);
		say("The file is too big to print (4 MB at most)");
		return -1;
	}
	sock = open_server();
	if (sock < 0) {
		close(fd);
		return -1;
	}
	base = strrchr(file, '/');
	strcpy(req, "PUT /print/");
	enc(req, sizeof(req), base ? base + 1 : file);
	strcat(req, "?printer=");
	enc(req, sizeof(req), printer);
	n = strlen(req);
	snprintf(req + n, sizeof(req) - n, "&copies=%d%s HTTP/1.0\r\nHost: %s\r\n"
	         "Content-Length: %ld\r\n\r\n", copies, landscape ? "&layout=landscape" : "",
	         host, (long)st.st_size);
	if (!text_mode)
		say("Sending to the PC...");
	left = st.st_size;
	if (net_write_all(sock, req, strlen(req)) < 0)
		left = -1;
	while (left > 0) {
		n = read(fd, buf, sizeof(buf));
		if (n <= 0 || net_write_all(sock, buf, n) < 0)
			break;
		left -= n;
		done += n;
		if (done >= next && !text_mode) {
			char msg[48];

			snprintf(msg, sizeof(msg), "Sending to the PC... %ld KB", done / 1024);
			say(msg);
			next = done + 16384;
		}
	}
	close(fd);
	if (left != 0) {
		close(sock);
		say("The connection to the server broke off: not printed");
		return -1;
	}
	if (!text_mode)
		say("The PC is printing it...");
	n = net_reply(sock, buf, sizeof(buf), why, sizeof(why));
	if (n >= 0) {			/* "Sent to <printer> ..." */
		int k;

		while (n < (int)sizeof(buf) - 1 && (k = read(sock, buf + n, sizeof(buf) - 1 - n)) > 0)
			n += k;
		buf[n] = '\0';
		buf[strcspn(buf, "\r\n")] = '\0';
		snprintf(why, sizeof(why), "%s", buf[0] ? buf : "Sent to the printer");
	}
	close(sock);
	say(why);
	return n < 0 ? -1 : 0;
}

/* ---------- text mode ---------- */

static int usage(void)
{
	fprintf(stderr, "usage: sxprint FILE              the Print window\n"
	                "       sxprint -t [-P printer] [-n copies] [-L] FILE\n"
	                "       sxprint -l                list the PC's printers\n");
	return 2;
}

static int text_main(int argc, char **argv, int list)
{
	const char *printer = NULL;
	int i;

	text_mode = 1;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-t") || !strcmp(argv[i], "-l"))
			continue;
		else if (!strcmp(argv[i], "-P") && i + 1 < argc)
			printer = argv[++i];
		else if (!strcmp(argv[i], "-n") && i + 1 < argc)
			copies = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-L"))
			landscape = 1;
		else if (argv[i][0] == '-')
			return usage();
		else
			file = argv[i];
	}
	if (copies < 1 || copies > 99)
		copies = 1;
	load_printers();
	if (list) {
		for (i = 0; i < npr; i++)
			printf("%s%s\n", prs[i].name, prs[i].def ? " (default)" : "");
		return npr ? 0 : 1;
	}
	if (!file)
		return usage();
	if (!npr)
		return 1;
	if (!printer)
		printer = prs[sel].name;	/* the default, else the first */
	return send_file(printer) < 0;
}

/* ---------- the window ---------- */

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void set_copies(int n)
{
	if (n >= 1 && n <= 99 && n != copies) {
		copies = n;
		draw_copies();
	}
}

/* print, and close the window when the PC took the file */
static void do_print(void)
{
	if (!npr)
		return;
	if (send_file(prs[sel].name) == 0) {
		GrFlush();
		sleep(2);		/* time to read where it went */
		GrClose();
		exit(0);
	}
}

static void click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y;

	GrSetFocus(win);
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		select_row(sel + ((e->changebuttons & GR_BUTTON_SCROLLUP) ? -1 : 1));
		return;
	}
	if (in_rect(x, y, 10, LIST_Y + 2, WIN_W - 20, ROWS * ROW_H)) {
		int row = top + (y - LIST_Y - 2) / ROW_H;

		if (row < npr)
			select_row(row);
	} else if (in_rect(x, y, NUM_X + NUM_W + 4, COP_Y, BTN_H, BTN_H))
		set_copies(copies - 1);
	else if (in_rect(x, y, NUM_X + NUM_W + 4 + BTN_H + 2, COP_Y, BTN_H, BTN_H))
		set_copies(copies + 1);
	else if (in_rect(x, y, 10, LAND_Y - 2, WIN_W - 20, 18)) {
		landscape = !landscape;
		draw_rest();
	} else if (in_rect(x, y, WIN_W - 2 * BTN_W - 18, BTN_Y, BTN_W, BTN_H))
		do_print();
	else if (in_rect(x, y, WIN_W - BTN_W - 10, BTN_Y, BTN_W, BTN_H)) {
		GrClose();
		exit(0);
	}
}

static void key(int ch)
{
	switch (ch) {
	case MWKEY_UP:       select_row(sel - 1); break;
	case MWKEY_DOWN:     select_row(sel + 1); break;
	case '+': case '=':  set_copies(copies + 1); break;
	case '-':            set_copies(copies - 1); break;
	case 'l': case 'L':
		landscape = !landscape;
		draw_rest();
		break;
	case MWKEY_ENTER: case '\n':
		do_print();
		break;
	case MWKEY_ESCAPE:
		GrClose();
		exit(0);
	}
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	int fd, n;

	fd = open(CONF_FILE, O_RDONLY);
	if (fd >= 0) {
		n = read(fd, server, sizeof(server) - 1);
		close(fd);
		server[n > 0 ? n : 0] = '\0';
		server[strcspn(server, " \r\n")] = '\0';
	}
	if (argc > 1 && (!strcmp(argv[1], "-t") || !strcmp(argv[1], "-l")))
		return text_main(argc, argv, !strcmp(argv[1], "-l"));
	if (argc != 2 || argv[1][0] == '-')
		return usage();
	file = argv[1];

	if (GrOpen() < 0) {
		fprintf(stderr, "sxprint: can't open Nano-X\n");
		return 1;
	}
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	{
		GR_SIZE w, h, b;

		GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
		font_h = h;
	}
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE, "Print",
	                    GR_ROOT_WINDOW_ID, -1, -1, WIN_W, WIN_H, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
	               GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_WHEEL);
	GrMapWindow(win);
	GrSetFocus(win);
	strcpy(status, "Asking the PC for its printers...");
	for (;;) {			/* the list once the window is up */
		GrGetNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_EXPOSURE && ev.exposure.wid == win)
			break;
		if (ev.type == GR_EVENT_TYPE_CLOSE_REQ)
			return 0;
	}
	draw_all();
	GrFlush();
	load_printers();
	draw_all();

	for (;;) {
		if (ex_on)
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else
			GrGetNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_TIMEOUT:
			expose_paint(draw_all);
			break;
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.wid == win)
				expose_add(&ev.exposure);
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
