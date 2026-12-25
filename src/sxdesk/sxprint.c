/*
 * sxprint - Print: send a file to a printer on a PC on the network.
 *
 * The laptop has no printer port driver; the store server on a PC
 * (tools/store-server.py --print) prints for it. This asks the server for
 * its printers (GET /printers.txt: name|1 for the default|) and, for the
 * chosen one, what it can do (GET /options.txt?printer=P: one line for
 * each choice, KEY|Label|default|value=Label|...: colour, two-sided,
 * paper size and type, tray, quality, as the printer reports them, and
 * scaling and pages a sheet, which the PC's CUPS does for any printer).
 * It sends the file with PUT /print/<file name>?printer=P&copies=N
 * [&layout=landscape][&pages=1-3,5][&o=KEY=VALUE...]. The PC does the
 * rest. The server is the Store's (/etc/sxstore.conf, set with Server...
 * in the Store). An older server without /options.txt gives the copies,
 * pages and layout only.
 *
 * The last "printer" in the list is a PDF file, made on the laptop by
 * sxpdf (src/sxpdf), so there is always something to print to: it is
 * there at once, while a child process still asks the PC for its
 * printers (fetch_printers), and stays the choice if the PC doesn't
 * answer. It has its own choices (paper, text size) and a "Save as" box.
 *
 *   sxprint FILE                 the Print window
 *   sxprint -r PROGRAM DOC FILE  the same; FILE is a PDF of the document DOC
 *                                that an Office program made
 *   sxprint -t [-P printer] [-n copies] [-L] [-p PAGES] [-o KEY=VALUE]... FILE
 *                                print without the window (default printer)
 *   sxprint -l                   list the PC's printers
 *   sxprint -O [-P printer]      list a printer's choices
 *
 *   sxprint -v [-P printer] [-L] [-p PAGES] [-o KEY=VALUE]... FILE
 *                                ask for a preview and list its pages
 *
 * Files (right-click > Print...), the Text Editor (File > Print...) and
 * others open the window.
 *
 * Layout begins with the way the file's own pages lie (pdf_wide), and
 * layout= is sent only when the user picks the other one. A finished PDF is
 * then put on the other sheet by the PC, smaller. With -r it can be done
 * better: `PROGRAM -cl DOC NEW` (-cu for upright) lays the document out
 * again for the sideways page, and NEW is sent (lay_again).
 *
 * Preview first (a check box, kept in ~/.sxprint.preview): Print shows
 * the pages first, as the PC's CUPS will lay them out with the choices
 * made (PUT /preview/<file name> with the same query plus pw and ph; the
 * answer is "N pages of M" and a "page|NAME.pgm" line a page, each
 * fetched with GET /previews/NAME.pgm when it is shown, in four greys,
 * sxgrey.h). Print there prints, Close goes back to the choices.
 *
 * Keys: Up/Down choose the printer, + and - the copies, L landscape,
 * V preview first, Enter prints, Esc closes. Click Pages (or press Tab)
 * to type page numbers, or Save as for the PDF's name. A choice box opens a list: click, the wheel, or Up/Down and
 * Enter pick from it. In the preview, Left/Right (PgUp/PgDn) turn the
 * pages, Enter prints and Esc closes it.
 *
 * SX-Linux only: SX-ELKS has the older window without the choices.
 */
#define _GNU_SOURCE		/* memmem */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <signal.h>
#include <strings.h>
#include "nano-X.h"

#ifndef BINDIR
#define BINDIR		"/usr/bin/"
#endif
#define SXPDF		BINDIR "sxpdf"
#define SXREAD		BINDIR "sxread"

#define CONF_FILE	"/etc/sxstore.conf"	/* the Store's server */
#define PRINT_MAX	(4L * 1024 * 1024)	/* the server's limit */

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)

#define WIN_W		404
#define BTN_W		80
#define BTN_H		24
#define LIST_Y		46
#define ROW_H		18
#define ROWS		4
#define LIST_H		(ROWS * ROW_H + 4)
#define OPT_Y		(LIST_Y + LIST_H + 12)	/* the choices, two columns */
#define OPT_ROWS	6
#define OPT_H		28			/* one row of choices */
#define COL_W		196
#define LAB_W		68			/* "Per sheet:" */
#define BOX_W		(COL_W - LAB_W - 8)
#define BOX_H		22
#define BTN_Y		(OPT_Y + OPT_ROWS * OPT_H + 4)
#define STAT_Y		(BTN_Y + BTN_H + 10)
#define WIN_H		(STAT_Y + 18)
#define NUM_W		36			/* the copies number */

#define PV_BOX		360		/* the preview's page, at most */
#define PW_W		(PV_BOX + 16)	/* its window */
#define PW_BTN_Y	(8 + PV_BOX + 8)
#define PW_H		(PW_BTN_Y + BTN_H + 8)
#define PW_BTN_W	72
#define PV_PAGES	30		/* the server's PREVIEW_PAGES */
#define PREVIEW_FILE	user_file("sxprint.preview")	/* "on": preview first */

#define MAXPR		12
#define CHOICE_MAX	(OPT_ROWS * 2 - 2)	/* after Copies and Pages */

struct printer {
	char name[40];
	int def;
	int pdf;			/* the PDF file, not a printer */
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
static int own;				/* the file's own pages are wide */
static const char *maker, *doc;		/* -r */
static char again[1024];		/* the other way round, made by it */
static int text_mode;
static char pages[24];			/* "" = all of them */
static int pages_focus;
static const char *cmd_ch[16];	/* -o in text mode */
static int ncmd_opts;
static int preview_on;			/* "Preview first" */
static GR_WINDOW_ID pwin;		/* the preview's window, or 0 */
static char pv_names[PV_PAGES][40];	/* its pages on the server */
static int pv_n, pv_total, pv_cur;	/* pages drawn, in all, shown */
static unsigned char pv[PV_BOX * PV_BOX];	/* the page shown, 4 greys */
static int pv_w, pv_h;			/* 0: none (yet) */
static char pv_why[72];			/* why there is none */

#include "sxnet.h"
#include "sxpaint.h"
#include "sxfield.h"
#include "sxchoice.h"
#include "sxgrey.h"
#include "sxuser.h"
static struct field pf;

static char save_as[256];		/* the PDF file's name */
static char asked[256];			/* the name "replace it?" was said for */
static struct field sf;
static char list_buf[768];		/* the PC's answer to /printers.txt */
static int list_len;
static int list_fd = -1;		/* the child asking for the printers */
static int list_pid;
static int pdf_fd = -1;			/* sxpdf's output while it works */
static int saved;			/* the PDF is there: Open and Close */
static int pdf_pid;
static char pdf_out[160];		/* what it said */
static int pdf_len;
static int touched;			/* a key or click before the list came */

static int is_pdf(void)
{
	return npr > 0 && prs[sel].pdf;
}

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
	fill(i == sel && i < npr ? C_SEL : C_WHITE, 10, y, WIN_W - 20, ROW_H);
	if (i >= npr)
		return;
	snprintf(buf, sizeof(buf), "%s%s", prs[i].name, prs[i].def ? " (default)" : "");
	text(i == sel ? C_SELTEXT : C_BLACK, 16, y + (ROW_H - font_h) / 2, buf);
}

static void draw_list(void)
{
	int i;

	sunken(8, LIST_Y, WIN_W - 16, LIST_H);
	for (i = top; i < top + ROWS; i++)
		draw_row(i);
}

/* where item k (0 Copies, 1 Pages, 2.. the choices) is */
static int item_x(int k) { return 8 + (k & 1) * COL_W; }
static int item_y(int k) { return OPT_Y + (k >> 1) * OPT_H; }
static int box_x(int k) { return item_x(k) + LAB_W; }

/* item k's drop-down box (the choices are items 2 on) */
static void draw_choice(int k)
{
	choice_draw(win, k - 2, box_x(k), item_y(k), BOX_W, BOX_H);
}

static void draw_copies(void)
{
	int x = box_x(0), y = item_y(0);
	char buf[8];

	fill(C_WHITE, x + 2, y + 2, NUM_W - 4, BOX_H - 4);
	sunken(x, y, NUM_W, BOX_H);
	snprintf(buf, sizeof(buf), "%d", copies);
	text(C_BLACK, x + (NUM_W - text_width(buf)) / 2, y + (BOX_H - font_h) / 2, buf);
	fill(C_FACE, x + NUM_W + 4, y - 1, 2 * BOX_H + 2, BTN_H);
	button(x + NUM_W + 4, y - 1, BOX_H, "-", copies > 1);
	button(x + NUM_W + 4 + BOX_H + 2, y - 1, BOX_H, "+", copies < 99);
}

static void draw_pages(void)
{
	int x = box_x(1), y = item_y(1);

	sunken(x, y, BOX_W, BOX_H);
	field_draw(&pf, win, x + 2, y + 2, BOX_W - 4, BOX_H - 4, pages_focus);
	if (!pages[0] && !pages_focus)
		text(C_DKGRAY, x + 5, y + (BOX_H - font_h) / 2, "All");
}

/* the PDF file's name, where a printer has its copies and pages */
static void draw_save(void)
{
	int x = box_x(0), y = item_y(0), w = box_x(1) + BOX_W - x;

	sunken(x, y, w, BOX_H);
	field_draw(&sf, win, x + 2, y + 2, w - 4, BOX_H - 4, pages_focus);
}

static void draw_options(void)
{
	static const char *const fixed[2] = { "Copies:", "Pages:" };
	int k;

	fill(C_FACE, 0, OPT_Y - 4, WIN_W, BTN_Y - OPT_Y + 2);
	if (is_pdf()) {
		text(C_BLACK, item_x(0) + 4, item_y(0) + (BOX_H - font_h) / 2, "Save as:");
		draw_save();
	}
	for (k = is_pdf() ? 2 : 0; k < 2 + nch; k++) {
		char lab[20];

		if (k < 2)
			snprintf(lab, sizeof(lab), "%s", fixed[k]);
		else
			snprintf(lab, sizeof(lab), "%s:", ch[k - 2].label);
		text(C_BLACK, item_x(k) + 4, item_y(k) + (BOX_H - font_h) / 2, lab);
		if (k == 0)
			draw_copies();
		else if (k == 1)
			draw_pages();
		else
			draw_choice(k);
	}
}

static void checkbox(int x, int y, int on, const char *label, int able)
{
	fill(C_WHITE, x + 2, y + 2, 9, 9);
	sunken(x, y, 13, 13);
	if (on) {
		int i;

		for (i = 0; i < 3; i++) {	/* a tick */
			line(able ? C_BLACK : C_DKGRAY, x + 3, y + 5 + i, x + 5, y + 7 + i);
			line(able ? C_BLACK : C_DKGRAY, x + 5, y + 7 + i, x + 9, y + 3 + i);
		}
	}
	text(able ? C_BLACK : C_DKGRAY, x + 20, y + (13 - font_h) / 2, label);
}

static void draw_buttons(void)
{
	fill(C_FACE, 0, BTN_Y, WIN_W, BTN_H);
	if (saved) {
		button(WIN_W - 2 * BTN_W - 18, BTN_Y, BTN_W, "Open", 1);
		button(WIN_W - BTN_W - 10, BTN_Y, BTN_W, "Close", 1);
		return;
	}
	/* the PC draws the previews, from what a printer would get */
	checkbox(12, BTN_Y + (BTN_H - 13) / 2, preview_on, "Preview first", !is_pdf());
	button(WIN_W - 2 * BTN_W - 18, BTN_Y, BTN_W, is_pdf() ? "Save PDF" : "Print",
	       npr > 0 && pdf_fd < 0);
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
	if (in_paint(0, OPT_Y - 4, WIN_W, BTN_Y - OPT_Y + 2))
		draw_options();
	if (in_paint(0, BTN_Y, WIN_W, BTN_H))
		draw_buttons();
	if (in_paint(0, STAT_Y, WIN_W, WIN_H - STAT_Y))
		draw_status();
}

static void select_row(int i);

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

/* GET /printers.txt into buf; its length, or -1 with the reason in why */
static int fetch_printers(char *buf, int size, char *why, int wsize)
{
	char req[96];
	int fd, n, len = -1;

	if (!server[0]) {
		snprintf(why, wsize, "No server yet: set it with Server... in the Store");
		return -1;
	}
	fd = net_server(server, host, sizeof(host));
	if (fd < 0) {
		snprintf(why, wsize, "No printers: can't reach the server at %s", server);
		return -1;
	}
	snprintf(req, sizeof(req), "GET /printers.txt HTTP/1.0\r\nHost: %s\r\n\r\n", host);
	if (net_write_all(fd, req, strlen(req)) == 0)
		len = net_reply(fd, buf, size, why, wsize);
	else
		snprintf(why, wsize, "The server closed the connection");
	while (len >= 0 && len < size - 1 && (n = read(fd, buf + len, size - 1 - len)) > 0)
		len += n;
	close(fd);
	if (len >= 0)
		buf[len] = '\0';
	return len;
}

/* "name|1|" lines into prs[], the default first chosen */
static void parse_printers(char *buf)
{
	char *p, *e, *bar;

	npr = sel = top = 0;
	for (p = buf; *p && npr < MAXPR - 1; p = e) {
		e = strchr(p, '\n');
		if (e)
			*e++ = '\0';
		else
			e = p + strlen(p);
		bar = strchr(p, '|');
		if (!bar || bar == p)
			continue;
		*bar = '\0';
		memset(&prs[npr], 0, sizeof(prs[npr]));
		snprintf(prs[npr].name, sizeof(prs[npr].name), "%s", p);
		prs[npr].def = bar[1] == '1';
		if (prs[npr].def)
			sel = npr;
		npr++;
	}
	if (sel >= ROWS)
		top = sel - ROWS + 1;
}

static void load_printers(void)
{
	char why[80];

	if (fetch_printers(list_buf, sizeof(list_buf), why, sizeof(why)) < 0)
		say(why);
	else {
		parse_printers(list_buf);
		if (!npr)
			say("The PC has no printers set up");
	}
}

/*
 * The window asks in a child process, so a PC that is switched off (10
 * seconds) doesn't hold up someone who wants a PDF file. The child sends
 * the list, or "!" and the reason, through a pipe (list_input).
 */
static void ask_printers(void)
{
	char why[80];
	int p[2], pid, n;

	if (pipe(p) < 0)
		return;
	pid = fork();
	if (pid == 0) {
		close(p[0]);
		alarm(60);		/* never longer than that */
		n = fetch_printers(list_buf, sizeof(list_buf), why, sizeof(why));
		if (n < 0) {
			write(p[1], "!", 1);
			write(p[1], why, strlen(why));
		} else
			net_write_all(p[1], list_buf, n);
		_exit(0);
	}
	close(p[1]);
	if (pid < 0) {
		close(p[0]);
		return;
	}
	list_pid = pid;
	fcntl(p[0], F_SETFD, FD_CLOEXEC);
	list_fd = p[0];
	list_len = 0;
	GrRegisterInput(list_fd);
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


/* the Layout choice, which every printer has */
static void layout_opt(void)
{
	struct choice *c;

	nch = 0;
	c = choice_add("layout", "Layout");
	choice_value(c, "portrait", "Portrait");
	choice_value(c, "landscape", "Landscape");
	c->cur = landscape;
}

/* is the file a picture, going by its name? */
static int is_picture(void)
{
	static const char *const ext[] = {
		".jpg", ".jpeg", ".png", ".bmp", ".gif", ".ppm", ".pgm"
	};
	const char *dot = strrchr(file, '.');
	unsigned i;

	for (i = 0; dot && i < sizeof(ext) / sizeof(ext[0]); i++)
		if (!strcasecmp(dot, ext[i]))
			return 1;
	return 0;
}

/* the PDF file's choices, for sxpdf */
static void pdf_options(void)
{
	struct choice *c;

	layout_opt();
	if (is_picture()) {
		choice_value(&ch[0], "auto", "Automatic");
		ch[0].cur = 2;
	}
	c = choice_add("paper", "Paper");
	choice_value(c, "letter", "Letter");
	choice_value(c, "a4", "A4");
	choice_value(c, "legal", "Legal");
	if (is_picture())
		choice_value(c, "picture", "Picture's size");
	else {
		c = choice_add("size", "Text size");
		choice_value(c, "8", "Small");
		choice_value(c, "10", "Normal");
		choice_value(c, "12", "Large");
		c->cur = c->def = 1;
	}
}

/* the first name for the PDF: the file's with .pdf, in its folder (or the
 * home folder, if that can't be written), and not one that is there */
static void pdf_name(void)
{
	const char *base = strrchr(file, '/'), *dot, *home = getenv("HOME");
	char dir[200], cwd[200];
	int n, len;

	if (base) {
		snprintf(dir, sizeof(dir), "%.*s", (int)(base - file), file);
		base++;
	} else {
		base = file;
		snprintf(dir, sizeof(dir), "%s", getcwd(cwd, sizeof(cwd)) ? cwd : ".");
		if (!strcmp(dir, "/"))
			dir[0] = '\0';
	}
	if (access(dir[0] ? dir : "/", W_OK) < 0 || !strcmp(dir, "/tmp"))
		snprintf(dir, sizeof(dir), "%s", home && strcmp(home, "/") ? home : "");
	dot = strrchr(base, '.');
	len = dot && dot != base ? (int)(dot - base) : (int)strlen(base);
	snprintf(save_as, sizeof(save_as), "%s/%.*s.pdf", dir, len, base);
	for (n = 2; n < 100 && access(save_as, F_OK) == 0; n++)
		snprintf(save_as, sizeof(save_as), "%s/%.*s-%d.pdf", dir, len, base, n);
	field_init(&sf, save_as, sizeof(save_as) - 1, 0);
}

/* what the chosen printer can do; an older server has no /options.txt */
static void load_options(const char *printer)
{
	static char buf[2048];
	char req[160], why[64];
	int fd, n, len;

	layout_opt();
	fd = open_server();
	if (fd < 0)
		return;
	snprintf(req, sizeof(req), "GET /options.txt?printer=");
	enc(req, sizeof(req) - 40, printer);
	n = strlen(req);
	snprintf(req + n, sizeof(req) - n, " HTTP/1.0\r\nHost: %s\r\n\r\n", host);
	len = -1;
	if (net_write_all(fd, req, strlen(req)) == 0)
		len = net_reply(fd, buf, sizeof(buf), why, sizeof(why));
	while (len >= 0 && len < (int)sizeof(buf) - 1 &&
	       (n = read(fd, buf + len, sizeof(buf) - 1 - len)) > 0)
		len += n;
	close(fd);
	if (len < 0)
		return;
	buf[len] = '\0';
	choice_parse_all(buf);
}

/* is "KEY=VALUE" one the server offers? (text mode's -o) */
static int known_opt(const char *kv)
{
	int i, j, kl = strcspn(kv, "=");

	for (i = 1; i < nch; i++) {
		if ((int)strlen(ch[i].key) != kl || strncmp(ch[i].key, kv, kl))
			continue;
		for (j = 0; j < ch[i].n; j++)
			if (!strcmp(ch[i].val[j], kv + kl + 1))
				return 1;
	}
	return 0;
}

/* the pages: digits, commas and dashes, as "1-3,5" */
static int pages_ok(const char *s)
{
	for (; *s; s++)
		if (!((*s >= '0' && *s <= '9') || *s == ',' || *s == '-'))
			return 0;
	return 1;
}

/* 1 if the file is a PDF whose first page is wider than high. A page's
 * size stands near the beginning or the end of the file; one that is packed
 * away isn't found, but then the PC looks. */
static int pdf_wide(void)
{
	enum { PART = 65536 };
	char *b = malloc(PART + 1), *p;
	float x0, y0, x1, y1;
	int fd = open(file, O_RDONLY), k, n, wide = 0;
	off_t at = 0, size;

	size = fd >= 0 ? lseek(fd, 0, SEEK_END) : 0;
	for (k = 0; b && k < 8 && at < size; k++) {
		n = pread(fd, b, PART, at);
		if (n < 8 || (!at && memcmp(b, "%PDF-", 5)))
			break;
		b[n] = '\0';
		p = memmem(b, n, "/MediaBox", 9);
		if (p && (p + 60 < b + n || n < PART)) {
			p += 9 + strspn(p + 9, " [\r\n");
			if (sscanf(p, "%f %f %f %f", &x0, &y0, &x1, &y1) == 4)
				wide = x1 - x0 > y1 - y0;
			break;
		}
		at += n < PART ? n : PART - 100;
		if (k == 3 && size - at > 4 * (PART - 100))
			at = size - 4 * (PART - 100);
	}
	if (fd >= 0)
		close(fd);
	free(b);
	return wide;
}

static void draw_page_box(void);
static void draw_pwin_buttons(void);
static void leave(void);

/* wait for the program that makes again[], keeping the window alive: Esc or its close button stops
 * the work. 0 when it did what it should. */
static int wait_for(int pid)
{
	GR_EVENT ev;
	int st = 0;

	if (text_mode)
		return waitpid(pid, &st, 0) == pid && !st ? 0 : -1;
	while (waitpid(pid, &st, WNOHANG) == 0) {
		GrGetNextEventTimeout(&ev, 200);
		if (ev.type == GR_EVENT_TYPE_EXPOSURE) {
			if (ev.exposure.wid == win) {
				expose_add(&ev.exposure);
				expose_paint(draw_all);
			} else if (pwin && ev.exposure.wid == pwin) {
				draw_page_box();
				draw_pwin_buttons();
			}
		} else if (ev.type == GR_EVENT_TYPE_CLOSE_REQ ||
			   (ev.type == GR_EVENT_TYPE_KEY_DOWN &&
			    ev.keystroke.ch == MWKEY_ESCAPE)) {
			kill(pid, SIGKILL);
			waitpid(pid, &st, 0);
			if (ev.type == GR_EVENT_TYPE_CLOSE_REQ && ev.general.wid == win)
				leave();
			return -2;
		}
	}
	return st || access(again, R_OK) < 0 ? -1 : 0;
}

/* have the program that made the PDF lay its document out the other way;
 * 0: again[] is it, -1: it can't, -2: the user stopped it */
static int lay_again(void)
{
	int pid, r;

	if (again[0])
		return 0;
	say(landscape ? "Laying the pages out sideways... (Esc stops)" :
	    "Laying the pages out upright... (Esc stops)");
	/* beside the first, which is in a folder that goes away afterwards */
	snprintf(again, sizeof(again), "%.*s-2.pdf", (int)strlen(file) - 4, file);
	pid = fork();
	if (pid == 0) {
		execlp(maker, maker, landscape ? "-cl" : "-cu", doc, again, (char *)NULL);
		_exit(127);
	}
	r = pid < 0 ? -1 : wait_for(pid);
	if (r < 0) {
		unlink(again);
		again[0] = '\0';
	}
	return r;
}

/*
 * Send the file to print it, or with preview set for a preview (its
 * pages into pv_names[]); 0 when the PC took it (the status says to
 * which printer).
 */
static int send_file(const char *printer, int preview)
{
	static char req[1024];
	static char buf[64 + PV_PAGES * 48];
	const char *from = file, *base, *lay = "";
	char why[72], kv[72];
	struct stat st;
	long left, done = 0, next = 16384;
	int fd, sock, n, i;

	if (!pages_ok(pages)) {
		say("Pages: numbers like 1-3,5");
		return -1;
	}
	if (landscape != own) {
		i = maker ? lay_again() : -1;
		if (i == -2) {
			say("Stopped: not printed");
			return -1;
		}
		if (i == 0)
			from = again;
		else
			lay = landscape ? "&layout=landscape" : "&layout=portrait";
	}
	fd = open(from, O_RDONLY);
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
	strcpy(req, preview ? "PUT /preview/" : "PUT /print/");
	enc(req, sizeof(req) - 80, base ? base + 1 : file);
	strcat(req, "?printer=");
	enc(req, sizeof(req) - 80, printer);
	n = strlen(req);
	if (preview)
		snprintf(req + n, sizeof(req) - n, "&pw=%d&ph=%d%s", PV_BOX, PV_BOX, lay);
	else
		snprintf(req + n, sizeof(req) - n, "&copies=%d%s", copies, lay);
	if (pages[0]) {
		strcat(req, "&pages=");
		enc(req, sizeof(req) - 80, pages);
	}
	/* only what differs from the printer's own default */
	for (i = 1; i < nch; i++) {
		if (ch[i].cur == ch[i].def)
			continue;
		snprintf(kv, sizeof(kv), "%s=%s", ch[i].key, ch[i].val[ch[i].cur]);
		strcat(req, "&o=");
		enc(req, sizeof(req) - 80, kv);
	}
	for (i = 0; i < ncmd_opts; i++) {
		strcat(req, "&o=");
		enc(req, sizeof(req) - 80, cmd_ch[i]);
	}
	n = strlen(req);
	snprintf(req + n, sizeof(req) - n, " HTTP/1.0\r\nHost: %s\r\n"
	         "Content-Length: %ld\r\n\r\n", host, (long)st.st_size);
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
		say(preview ? "The PC is laying out the pages..." : "The PC is printing it...");
	n = net_reply(sock, buf, sizeof(buf), why, sizeof(why));
	if (n >= 0 && preview) {	/* "N pages of M", then "page|NAME" lines */
		char *p, *e;
		int k;

		while (n < (int)sizeof(buf) - 1 && (k = read(sock, buf + n, sizeof(buf) - 1 - n)) > 0)
			n += k;
		buf[n] = '\0';
		close(sock);
		pv_n = pv_total = 0;
		if (sscanf(buf, "%*d pages of %d", &pv_total) != 1) {
			say("The server doesn't make previews: update it");
			return -1;
		}
		for (p = buf; *p && pv_n < PV_PAGES; p = e) {
			e = p + strcspn(p, "\n");
			if (*e)
				*e++ = '\0';
			if (!strncmp(p, "page|", 5))
				snprintf(pv_names[pv_n++], sizeof(pv_names[0]), "%s", p + 5);
		}
		if (!pv_n) {
			say("The preview has no pages");
			return -1;
		}
		return 0;
	}
	if (n >= 0) {			/* "Printed on <printer> ..." */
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
	                "       sxprint -r PROGRAM DOCUMENT FILE.pdf   (-cl, -cu)\n"
	                "       sxprint -t [-P printer] [-n copies] [-L] [-p PAGES]\n"
	                "                  [-o KEY=VALUE]... FILE\n"
	                "       sxprint -l                list the PC's printers\n"
	                "       sxprint -O [-P printer]   list a printer's choices\n"
	                "       sxprint -v [-P printer] [-L] [-p PAGES] [-o KEY=VALUE]... FILE\n"
	                "                                 a preview: list its pages\n");
	return 2;
}

static int text_main(int argc, char **argv, char mode)
{
	const char *printer = NULL;
	int i, j;

	text_mode = 1;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-t") || !strcmp(argv[i], "-l") || !strcmp(argv[i], "-O") ||
		    !strcmp(argv[i], "-v"))
			continue;
		else if (!strcmp(argv[i], "-P") && i + 1 < argc)
			printer = argv[++i];
		else if (!strcmp(argv[i], "-n") && i + 1 < argc)
			copies = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-L"))
			landscape = 1;
		else if (!strcmp(argv[i], "-p") && i + 1 < argc)
			snprintf(pages, sizeof(pages), "%s", argv[++i]);
		else if (!strcmp(argv[i], "-o") && i + 1 < argc && ncmd_opts < 16)
			cmd_ch[ncmd_opts++] = argv[++i];
		else if (argv[i][0] == '-')
			return usage();
		else
			file = argv[i];
	}
	if (copies < 1 || copies > 99)
		copies = 1;
	load_printers();
	if (mode == 'l') {
		for (i = 0; i < npr; i++)
			printf("%s%s\n", prs[i].name, prs[i].def ? " (default)" : "");
		return npr ? 0 : 1;
	}
	if (!npr)
		return 1;
	if (!printer)
		printer = prs[sel].name;	/* the default, else the first */
	if (mode == 'O' || ncmd_opts)
		load_options(printer);
	if (mode == 'O') {
		for (i = 1; i < nch; i++) {
			printf("%s (%s):", ch[i].label, ch[i].key);
			for (j = 0; j < ch[i].n; j++)
				printf(" %s%s", ch[i].val[j], j == ch[i].def ? "*" : "");
			printf("\n");
		}
		return 0;
	}
	if (!file)
		return usage();
	own = pdf_wide();
	landscape |= own;
	for (i = 0; i < ncmd_opts; i++)
		if (!known_opt(cmd_ch[i])) {
			fprintf(stderr, "sxprint: %s isn't a choice of %s (see sxprint -O)\n",
			        cmd_ch[i], printer);
			return 2;
		}
	if (mode == 'v') {
		if (send_file(printer, 1) < 0)
			return 1;
		printf("%d pages, %d drawn\n", pv_total, pv_n);
		for (i = 0; i < pv_n; i++)
			printf("%s\n", pv_names[i]);
		return 0;
	}
	return send_file(printer, 0) < 0;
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

static void set_landscape(int on)
{
	landscape = ch[0].cur = on;	/* its values are in that order */
	draw_choice(2);
}

static void set_pages_focus(int on)
{
	if (pages_focus == on)
		return;
	pages_focus = on;
	if (is_pdf())
		draw_save();
	else
		draw_pages();
}

/* a new printer: its own choices */
static void new_printer(void)
{
	if (!npr)
		return;
	pages_focus = 0;
	if (is_pdf()) {
		pdf_options();
		draw_options();
		draw_buttons();
		say(list_fd >= 0 ? "Asking the PC for its printers..." :
		    "The laptop makes the PDF file itself");
		return;
	}
	draw_buttons();
	say("Asking the PC what this printer can do...");
	load_options(prs[sel].name);
	draw_options();
	say(nch > 1 ? "Choose how to print it" : "This printer has no other choices");
}

/* ---------- the preview ---------- */

/* GET page k of the preview into pv[]; pv_w 0 and pv_why say if not */
static void fetch_page(int k)
{
	static char buf[PV_BOX * PV_BOX + 64];
	char req[128];
	int fd, n, len, w, h;

	pv_w = pv_h = 0;
	snprintf(pv_why, sizeof(pv_why), "The PC didn't send the page");
	fd = open_server();
	if (fd < 0)
		return;
	strcpy(req, "GET /previews/");
	enc(req, sizeof(req) - 40, pv_names[k]);
	n = strlen(req);
	snprintf(req + n, sizeof(req) - n, " HTTP/1.0\r\nHost: %s\r\n\r\n", host);
	len = -1;
	if (net_write_all(fd, req, strlen(req)) == 0)
		len = net_reply(fd, buf, sizeof(buf), pv_why, sizeof(pv_why));
	while (len >= 0 && len < (int)sizeof(buf) - 1 &&
	       (n = read(fd, buf + len, sizeof(buf) - 1 - len)) > 0)
		len += n;
	close(fd);
	if (len >= 0 && grey_pgm(buf, len, pv, PV_BOX, PV_BOX, &w, &h) == 0) {
		pv_w = w;
		pv_h = h;
	}
}

/* the drawing helpers draw in win: point it at the preview for a while */
static GR_WINDOW_ID swap_win(GR_WINDOW_ID w)
{
	GR_WINDOW_ID old = win;

	win = w;
	return old;
}

static void draw_pwin_buttons(void)
{
	GR_WINDOW_ID old = swap_win(pwin);
	char buf[40];

	fill(C_FACE, 0, PW_BTN_Y, PW_W, PW_H - PW_BTN_Y);
	button(8, PW_BTN_Y, 28, "<", pv_cur > 0);
	button(40, PW_BTN_Y, 28, ">", pv_cur < pv_n - 1);
	if (pv_total > pv_n)
		snprintf(buf, sizeof(buf), "Page %d of %d (%d shown)", pv_cur + 1, pv_total, pv_n);
	else
		snprintf(buf, sizeof(buf), "Page %d of %d", pv_cur + 1, pv_total);
	text(C_BLACK, 76, PW_BTN_Y + (BTN_H - font_h) / 2, buf);
	button(PW_W - 2 * PW_BTN_W - 14, PW_BTN_Y, PW_BTN_W, "Print", 1);
	button(PW_W - PW_BTN_W - 8, PW_BTN_Y, PW_BTN_W, "Close", 1);
	swap_win(old);
}

/* the page in the middle of the dark grey box, each pixel drawn once */
static void draw_page_box(void)
{
	GR_WINDOW_ID old = swap_win(pwin);
	int x0 = 8 + (PV_BOX - pv_w) / 2, y0 = 8 + (PV_BOX - pv_h) / 2;

	fill(C_FACE, 0, 0, PW_W, 8);
	fill(C_FACE, 0, 8, 8, PV_BOX);
	fill(C_FACE, 8 + PV_BOX, 8, PW_W - 8 - PV_BOX, PV_BOX);
	fill(C_FACE, 0, 8 + PV_BOX, PW_W, PW_BTN_Y - 8 - PV_BOX);
	if (!pv_w) {
		fill(C_DKGRAY, 8, 8, PV_BOX, PV_BOX);
		text(C_WHITE, 8 + (PV_BOX - text_width(pv_why)) / 2,
		     8 + PV_BOX / 2 - font_h / 2, pv_why);
		swap_win(old);
		return;
	}
	fill(C_DKGRAY, 8, 8, PV_BOX, y0 - 8);
	fill(C_DKGRAY, 8, y0 + pv_h, PV_BOX, 8 + PV_BOX - y0 - pv_h);
	fill(C_DKGRAY, 8, y0, x0 - 8, pv_h);
	fill(C_DKGRAY, x0 + pv_w, y0, 8 + PV_BOX - x0 - pv_w, pv_h);
	grey_draw(pwin, gc, x0, y0, pv, pv_w, pv_h);
	swap_win(old);
}

static void show_page(int k)
{
	if (k < 0 || k >= pv_n)
		return;
	pv_cur = k;
	draw_pwin_buttons();
	GrFlush();
	fetch_page(k);
	draw_page_box();
}

static void close_preview(void)
{
	if (!pwin)
		return;
	GrDestroyWindow(pwin);
	pwin = 0;
	GrSetFocus(win);
}

/* lay the file out on the PC and show the first page */
static void open_preview(void)
{
	if (!npr || send_file(prs[sel].name, 1) < 0)
		return;
	if (!pwin) {
		pwin = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE,
		                     "Print Preview", GR_ROOT_WINDOW_ID, -1, -1,
		                     PW_W, PW_H, C_FACE);
		GrSelectEvents(pwin, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
		               GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_WHEEL);
		GrMapWindow(pwin);
	}
	GrSetFocus(pwin);
	say(pv_total == 1 ? "1 page" : "The pages as the printer will print them");
	pv_cur = 0;
	pv_w = 0;
	snprintf(pv_why, sizeof(pv_why), "Fetching the page...");
	draw_page_box();
	show_page(0);
}

/* print, and close the window when the PC took the file */
static void do_print(void)
{
	if (!npr)
		return;
	if (send_file(prs[sel].name, 0) == 0) {
		close_preview();
		GrFlush();
		sleep(2);		/* time to read where it went */
		GrClose();
		exit(0);
	}
}

/* start sxpdf; pdf_input() gets what it says */
static void save_pdf(void)
{
	const char *lay = choice_get("layout"), *size = choice_get("size");
	char *arg[12];
	int p[2], n = 0, len;

	if (pdf_fd >= 0)
		return;
	len = strlen(save_as);
	while (len && save_as[len - 1] == ' ')
		save_as[--len] = '\0';
	if (!len || save_as[len - 1] == '/') {
		say("Type a name for the PDF file in Save as");
		set_pages_focus(1);
		return;
	}
	if ((len < 4 || strcasecmp(save_as + len - 4, ".pdf")) &&
	    len + 4 < (int)sizeof(save_as)) {
		strcat(save_as, ".pdf");
		draw_save();
	}
	if (access(save_as, F_OK) == 0 && strcmp(save_as, asked)) {
		strcpy(asked, save_as);
		say("That file is there already. Save PDF again replaces it.");
		return;
	}
	arg[n++] = "sxpdf";
	arg[n++] = "-s";
	arg[n++] = (char *)choice_get("paper");
	if (!strcmp(lay, "landscape"))
		arg[n++] = "-l";
	else if (!strcmp(lay, "portrait"))
		arg[n++] = "-p";
	if (size[0]) {
		arg[n++] = "-f";
		arg[n++] = (char *)size;
	}
	arg[n++] = "--";
	arg[n++] = (char *)file;
	arg[n++] = save_as;
	arg[n] = NULL;
	if (pipe(p) < 0)
		return;
	pdf_pid = fork();
	if (pdf_pid == 0) {
		dup2(p[1], 1);
		close(p[0]);
		close(p[1]);
		execv(SXPDF, arg);
		printf("The PDF maker (sxpdf) isn't on this card\n");
		fflush(stdout);
		_exit(1);
	}
	close(p[1]);
	if (pdf_pid < 0) {
		close(p[0]);
		say("Not enough memory to make the PDF file");
		return;
	}
	pdf_fd = p[0];
	pdf_len = 0;
	GrRegisterInput(pdf_fd);
	draw_buttons();
	say("Making the PDF file...");
}

/*
 * The end, from Cancel, Esc, the close button or a finished PDF. A child
 * still at work goes too: sxpdf takes its half file away, and the one
 * asking for printers holds a copy of our connection to sxwin, which
 * would keep the window on the screen until it is done.
 */
static void leave(void)
{
	if (pdf_fd >= 0)
		kill(pdf_pid, SIGTERM);
	if (list_fd >= 0)
		kill(list_pid, SIGKILL);
	GrClose();
	exit(0);
}

/* sxpdf's one line, then the end: it is done */
static void pdf_input(void)
{
	int n = read(pdf_fd, pdf_out + pdf_len, sizeof(pdf_out) - 1 - pdf_len);

	if (n > 0) {
		pdf_len += n;
		if (pdf_len < (int)sizeof(pdf_out) - 1)
			return;
	}
	GrUnregisterInput(pdf_fd);
	close(pdf_fd);
	pdf_fd = -1;
	pdf_out[pdf_len] = '\0';
	pdf_out[strcspn(pdf_out, "\n")] = '\0';
	draw_buttons();
	say(pdf_out[0] ? pdf_out : "The PDF maker stopped: not enough memory?");
	if (!strncmp(pdf_out, "Saved ", 6)) {
		if (access(SXREAD, X_OK) == 0) {
			saved = 1;
			draw_buttons();
			return;
		}
		GrFlush();
		sleep(2);		/* time to read it */
		leave();
	}
}

/* the PDF file as the last entry of the list (a PDF needs none) */
static void add_pdf(void)
{
	const char *dot = strrchr(file, '.');

	if ((dot && !strcasecmp(dot, ".pdf")) || npr >= MAXPR)
		return;
	memset(&prs[npr], 0, sizeof(prs[npr]));
	strcpy(prs[npr].name, "PDF file (on this laptop)");
	prs[npr].pdf = 1;
	npr++;
}

/* the PC's printers came, or why they didn't */
static void list_input(void)
{
	int n = read(list_fd, list_buf + list_len, sizeof(list_buf) - 1 - list_len);
	int keep = touched && is_pdf(), had = npr;
	char why[80];

	if (n > 0) {
		list_len += n;
		if (list_len < (int)sizeof(list_buf) - 1)
			return;
	}
	GrUnregisterInput(list_fd);
	close(list_fd);
	list_fd = -1;
	list_buf[list_len] = '\0';
	if (list_buf[0] == '!' || !list_buf[0]) {
		snprintf(why, sizeof(why), "%s", list_buf[0] ? list_buf + 1 :
			 "The PC has no printers set up");
		say(why);
		return;
	}
	parse_printers(list_buf);
	add_pdf();
	if (keep) {			/* working on a PDF already */
		sel = npr - 1;
		if (sel >= ROWS)
			top = sel - ROWS + 1;
	}
	draw_list();
	if (keep)
		say(npr > had ? "The PC's printers are in the list now" :
		    "The PC has no printers set up");
	else
		new_printer();
}

/* the PDF that was just made, in the PDF Reader */
static void open_pdf(void)
{
	if (fork() == 0) {
		execl(SXREAD, "sxread", save_as, (char *)NULL);
		_exit(127);
	}
	leave();
}

/* something else is chosen after a PDF was saved: the first buttons again */
static void not_saved(void)
{
	if (!saved)
		return;
	saved = 0;
	draw_buttons();
}

/* Print: a preview first when that is ticked */
static void print_button(void)
{
	if (saved)
		open_pdf();
	else if (is_pdf())
		save_pdf();
	else if (preview_on)
		open_preview();
	else
		do_print();
}

static void set_preview_on(int on)
{
	int fd;

	preview_on = on;
	draw_buttons();
	fd = open(PREVIEW_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		write(fd, on ? "on\n" : "off\n", on ? 3 : 4);
		close(fd);
	}
}

static void pwin_click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y;

	GrSetFocus(pwin);
	if (e->changebuttons & GR_BUTTON_SCROLLUP)
		show_page(pv_cur - 1);
	else if (e->changebuttons & GR_BUTTON_SCROLLDN)
		show_page(pv_cur + 1);
	else if (in_rect(x, y, 8, PW_BTN_Y, 28, BTN_H))
		show_page(pv_cur - 1);
	else if (in_rect(x, y, 40, PW_BTN_Y, 28, BTN_H))
		show_page(pv_cur + 1);
	else if (in_rect(x, y, PW_W - 2 * PW_BTN_W - 14, PW_BTN_Y, PW_BTN_W, BTN_H))
		do_print();
	else if (in_rect(x, y, PW_W - PW_BTN_W - 8, PW_BTN_Y, PW_BTN_W, BTN_H))
		close_preview();
}

static void pwin_key(int ch)
{
	switch (ch) {
	case MWKEY_LEFT: case MWKEY_PAGEUP: case MWKEY_UP:
		show_page(pv_cur - 1);
		break;
	case MWKEY_RIGHT: case MWKEY_PAGEDOWN: case MWKEY_DOWN: case ' ':
		show_page(pv_cur + 1);
		break;
	case MWKEY_HOME:
		show_page(0);
		break;
	case MWKEY_END:
		show_page(pv_n - 1);
		break;
	case MWKEY_ENTER: case '\n':
		do_print();
		break;
	case MWKEY_ESCAPE:
		close_preview();
		break;
	}
}

static void click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y, k, old = sel;

	GrSetFocus(win);
	if (y < BTN_Y)
		not_saved();
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		if (in_rect(x, y, 8, LIST_Y, WIN_W - 16, LIST_H)) {
			select_row(sel + ((e->changebuttons & GR_BUTTON_SCROLLUP) ? -1 : 1));
			if (sel != old)
				new_printer();
		}
		return;
	}
	if (is_pdf() && in_rect(x, y, box_x(0), item_y(0), box_x(1) + BOX_W - box_x(0), BOX_H)) {
		set_pages_focus(1);
		field_click(&sf, x - box_x(0) - 2);
		draw_save();
		return;
	}
	if (!is_pdf() && in_rect(x, y, box_x(1), item_y(1), BOX_W, BOX_H)) {
		set_pages_focus(1);
		return;
	}
	set_pages_focus(0);
	if (in_rect(x, y, 10, LIST_Y + 2, WIN_W - 20, ROWS * ROW_H)) {
		int row = top + (y - LIST_Y - 2) / ROW_H;

		if (row < npr) {
			select_row(row);
			if (sel != old)
				new_printer();
		}
		return;
	}
	if (!is_pdf() && in_rect(x, y, box_x(0) + NUM_W + 4, item_y(0) - 1, BOX_H, BTN_H)) {
		set_copies(copies - 1);
		return;
	}
	if (!is_pdf() &&
	    in_rect(x, y, box_x(0) + NUM_W + 6 + BOX_H, item_y(0) - 1, BOX_H, BTN_H)) {
		set_copies(copies + 1);
		return;
	}
	for (k = 2; k < 2 + nch; k++)
		if (in_rect(x, y, box_x(k), item_y(k), BOX_W, BOX_H)) {
			choice_popup(win, k - 2, box_x(k), item_y(k), BOX_W, BOX_H, WIN_W, WIN_H);
			return;
		}
	if (!is_pdf() && in_rect(x, y, 10, BTN_Y, 110, BTN_H))
		set_preview_on(!preview_on);
	else if (in_rect(x, y, WIN_W - 2 * BTN_W - 18, BTN_Y, BTN_W, BTN_H))
		print_button();
	else if (in_rect(x, y, WIN_W - BTN_W - 10, BTN_Y, BTN_W, BTN_H))
		leave();
}

static void key(int ch)
{
	int old = sel;

	if (ch != MWKEY_ENTER && ch != '\n' && ch != MWKEY_ESCAPE && ch != 3)
		not_saved();
	if (pages_focus) {
		if (ch == MWKEY_ENTER || ch == '\n')
			print_button();
		else if (ch == MWKEY_ESCAPE && saved)
			leave();
		else if (ch == MWKEY_ESCAPE || ch == '\t')
			set_pages_focus(0);
		else if (is_pdf()) {
			if (field_key(&sf, ch, NULL))
				draw_save();
		} else if (field_key(&pf, ch, NULL))
			draw_pages();
		return;
	}
	switch (ch) {
	case MWKEY_UP:       select_row(sel - 1); break;
	case MWKEY_DOWN:     select_row(sel + 1); break;
	case '+': case '=':  if (!is_pdf()) set_copies(copies + 1); return;
	case '-':            if (!is_pdf()) set_copies(copies - 1); return;
	case '\t':           set_pages_focus(1); return;
	case 'l': case 'L':  set_landscape(!landscape); return;
	case 'v': case 'V':  if (!is_pdf()) set_preview_on(!preview_on); return;
	case MWKEY_ENTER: case '\n':
		print_button();
		return;
	case MWKEY_ESCAPE:
		leave();
	}
	if (sel != old)
		new_printer();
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
	if (argc > 1 && (!strcmp(argv[1], "-t") || !strcmp(argv[1], "-l") ||
	                 !strcmp(argv[1], "-O") || !strcmp(argv[1], "-v")))
		return text_main(argc, argv, argv[1][1]);
	if (argc == 5 && !strcmp(argv[1], "-r") && strlen(argv[4]) > 4) {
		maker = argv[2];
		doc = argv[3];
		file = argv[4];
	} else if (argc != 2 || argv[1][0] == '-')
		return usage();
	else
		file = argv[1];
	own = landscape = pdf_wide();
	layout_opt();
	fd = open(PREVIEW_FILE, O_RDONLY);
	if (fd >= 0) {
		char word[4] = "";

		preview_on = read(fd, word, 2) == 2 && !strncmp(word, "on", 2);
		close(fd);
	}
	field_init(&pf, pages, sizeof(pages) - 1, 0);

	if (GrOpen() < 0) {
		fprintf(stderr, "sxprint: can't open Nano-X\n");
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
	add_pdf();
	if (npr) {
		pdf_options();
		pdf_name();
	}
	draw_all();
	GrFlush();
	ask_printers();

	for (;;) {
		if (ex_on)
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else
			GrGetNextEvent(&ev);
		n = choice_event(&ev);
		if (n >= 0) {		/* a new value from a list */
			if (n == 0)
				landscape = ch[0].cur == 1;
			draw_choice(n + 2);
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
			else if (pwin && ev.exposure.wid == pwin) {
				draw_page_box();
				draw_pwin_buttons();
			}
			break;
		case GR_EVENT_TYPE_FDINPUT:
			if (ev.fdinput.fd == list_fd)
				list_input();
			else if (ev.fdinput.fd == pdf_fd)
				pdf_input();
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			touched = 1;
			if (pwin && ev.button.wid == pwin)
				pwin_click(&ev.button);
			else
				click(&ev.button);
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			touched = 1;
			if (pwin && ev.keystroke.wid == pwin)
				pwin_key(ev.keystroke.ch);
			else
				key(ev.keystroke.ch);
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			if (pwin && ev.general.wid == pwin) {
				close_preview();
				break;
			}
			leave();
		}
	}
}
