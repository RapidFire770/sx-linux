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
 *   sxprint FILE                 the Print window
 *   sxprint -t [-P printer] [-n copies] [-L] [-p PAGES] [-o KEY=VALUE]... FILE
 *                                print without the window (default printer)
 *   sxprint -l                   list the PC's printers
 *   sxprint -O [-P printer]      list a printer's choices
 *
 * Files (right-click > Print...) and the Text Editor (File > Print...)
 * open the window.
 *
 * Keys: Up/Down choose the printer, + and - the copies, L landscape,
 * Enter prints, Esc closes. Click Pages to type page numbers. A choice
 * box opens a list: click, the wheel, or Up/Down and Enter pick from it.
 *
 * SX-Linux only: SX-ELKS has the older window without the choices.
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
#include <netdb.h>
#include "nano-X.h"

#define CONF_FILE	"/etc/sxstore.conf"	/* the Store's server */
#define PRINT_MAX	(4L * 1024 * 1024)	/* the server's limit */

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define C_NAVY		GR_RGB(0, 0, 128)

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
#define POP_ROW		16			/* a row of a choice list */
#define POP_ROWS	12			/* rows a list shows at once */

#define MAXPR		12
#define MAXOPT		(OPT_ROWS * 2 - 2)	/* after Copies and Pages */
#define MAXV		16

struct printer {
	char name[40];
	int def;
};

/* a choice: the layout (always first), then what the server offers */
struct opt {
	char key[24];
	char label[16];
	int n, cur, def;
	char val[MAXV][40];
	char name[MAXV][24];
};

static GR_WINDOW_ID win, pop;
static GR_GC_ID gc;
static int font_h = 13;
static char server[48], host[40];
static char status[80];
static const char *file;
static struct printer prs[MAXPR];
static int npr, sel, top;
static int copies = 1, landscape;
static int text_mode;
static struct opt opts[MAXOPT];
static int nopt;
static char pages[24];			/* "" = all of them */
static int pages_focus;
static const char *cmd_opts[16];	/* -o in text mode */
static int ncmd_opts;
static int pop_opt = -1, pop_top, pop_sel, pop_x, pop_y, pop_w, pop_h;

#include "sxnet.h"
#include "sxpaint.h"
#include "sxfield.h"
static struct field pf;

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

/* where item k (0 Copies, 1 Pages, 2.. the choices) is */
static int item_x(int k) { return 8 + (k & 1) * COL_W; }
static int item_y(int k) { return OPT_Y + (k >> 1) * OPT_H; }
static int box_x(int k) { return item_x(k) + LAB_W; }

/* a choice box: its value and the arrow button of a drop-down list */
static void draw_choice(int k)
{
	struct opt *o = &opts[k - 2];
	int x = box_x(k), y = item_y(k);
	int i;

	fill(C_WHITE, x + 2, y + 2, BOX_W - 4, BOX_H - 4);
	sunken(x, y, BOX_W, BOX_H);
	text(C_BLACK, x + 5, y + (BOX_H - font_h) / 2, o->name[o->cur]);
	fill(C_FACE, x + BOX_W - 18, y + 2, 16, BOX_H - 4);
	raised(x + BOX_W - 18, y + 2, 16, BOX_H - 4);
	for (i = 0; i < 4; i++)		/* the arrow */
		line(C_BLACK, x + BOX_W - 14 + i, y + 9 + i, x + BOX_W - 8 - i, y + 9 + i);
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

static void draw_options(void)
{
	static const char *const fixed[2] = { "Copies:", "Pages:" };
	int k;

	fill(C_FACE, 0, OPT_Y - 4, WIN_W, BTN_Y - OPT_Y + 2);
	for (k = 0; k < 2 + nopt; k++) {
		char lab[20];

		if (k < 2)
			snprintf(lab, sizeof(lab), "%s", fixed[k]);
		else
			snprintf(lab, sizeof(lab), "%s:", opts[k - 2].label);
		text(C_BLACK, item_x(k) + 4, item_y(k) + (BOX_H - font_h) / 2, lab);
		if (k == 0)
			draw_copies();
		else if (k == 1)
			draw_pages();
		else
			draw_choice(k);
	}
}

static void draw_buttons(void)
{
	fill(C_FACE, 0, BTN_Y, WIN_W, BTN_H);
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
	if (in_paint(0, OPT_Y - 4, WIN_W, BTN_Y - OPT_Y + 2))
		draw_options();
	if (in_paint(0, BTN_Y, WIN_W, BTN_H))
		draw_buttons();
	if (in_paint(0, STAT_Y, WIN_W, WIN_H - STAT_Y))
		draw_status();
}

/* ---------- a choice's drop-down list ---------- */

static void pop_draw(void)
{
	struct opt *o = &opts[pop_opt];
	int i, y;

	GrSetGCForeground(gc, C_BLACK);
	GrRect(pop, gc, 0, 0, pop_w, pop_h);
	for (i = pop_top; i < o->n && i < pop_top + POP_ROWS; i++) {
		y = 1 + (i - pop_top) * POP_ROW;
		GrSetGCForeground(gc, i == pop_sel ? C_NAVY : C_WHITE);
		GrFillRect(pop, gc, 1, y, pop_w - 2, POP_ROW);
		GrSetGCForeground(gc, i == pop_sel ? C_WHITE : C_BLACK);
		GrText(pop, gc, 5, y + (POP_ROW - font_h) / 2, o->name[i], strlen(o->name[i]),
		       GR_TFASCII | GR_TFTOP);
	}
	if (o->n > POP_ROWS) {		/* more above or below: a thin bar shows where */
		int bh = pop_h - 2, th = bh * POP_ROWS / o->n;

		GrSetGCForeground(gc, C_FACE);
		GrFillRect(pop, gc, pop_w - 5, 1, 4, bh);
		GrSetGCForeground(gc, C_DKGRAY);
		GrFillRect(pop, gc, pop_w - 5, 1 + bh * pop_top / o->n, 4, th);
	}
}

static void pop_close(void)
{
	if (pop)
		GrDestroyWindow(pop);
	pop = 0;
	pop_opt = -1;
}

static void pop_open(int k)
{
	struct opt *o = &opts[k - 2];
	int i, rows = o->n < POP_ROWS ? o->n : POP_ROWS, w;

	pop_close();
	pop_opt = k - 2;
	pop_sel = o->cur;
	pop_top = pop_sel >= POP_ROWS ? pop_sel - POP_ROWS + 1 : 0;
	pop_w = BOX_W;
	for (i = 0; i < o->n; i++) {
		w = text_width(o->name[i]) + 16;
		if (w > pop_w)
			pop_w = w;
	}
	pop_h = rows * POP_ROW + 2;
	pop_x = box_x(k);
	if (pop_x + pop_w > WIN_W - 2)
		pop_x = WIN_W - 2 - pop_w;
	pop_y = item_y(k) + BOX_H;
	if (pop_y + pop_h > WIN_H)	/* no room below: above */
		pop_y = item_y(k) - pop_h;
	if (pop_y < 0)
		pop_y = 0;
	pop = GrNewWindow(win, pop_x, pop_y, pop_w, pop_h, 0, C_WHITE, 0);
	/* BUTTON_UP too, so the click stays with the list */
	GrSelectEvents(pop, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_WHEEL);
	GrMapWindow(pop);
	GrRaiseWindow(pop);
}

static void pop_choose(int i)
{
	int k = pop_opt + 2;

	if (i >= 0 && i < opts[pop_opt].n) {
		opts[pop_opt].cur = i;
		if (pop_opt == 0)
			landscape = i == 1;
	}
	pop_close();
	draw_choice(k);
}

static void pop_move(int d)
{
	struct opt *o = &opts[pop_opt];

	pop_sel += d;
	if (pop_sel < 0)
		pop_sel = 0;
	if (pop_sel >= o->n)
		pop_sel = o->n - 1;
	if (pop_sel < pop_top)
		pop_top = pop_sel;
	if (pop_sel >= pop_top + POP_ROWS)
		pop_top = pop_sel - POP_ROWS + 1;
	pop_draw();
}

static void pop_click(GR_EVENT_BUTTON *e)
{
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		int d = (e->changebuttons & GR_BUTTON_SCROLLUP) ? -1 : 1;
		int max = opts[pop_opt].n - POP_ROWS;

		pop_top += d;
		if (pop_top > max)
			pop_top = max;
		if (pop_top < 0)
			pop_top = 0;
		pop_draw();
		return;
	}
	pop_choose(pop_top + (e->y - 1) / POP_ROW);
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


/* the Layout choice, which every printer has */
static void layout_opt(void)
{
	struct opt *o = &opts[0];

	memset(o, 0, sizeof(*o));
	strcpy(o->key, "layout");
	strcpy(o->label, "Layout");
	o->n = 2;
	strcpy(o->val[0], "portrait");
	strcpy(o->name[0], "Portrait");
	strcpy(o->val[1], "landscape");
	strcpy(o->name[1], "Landscape");
	o->cur = landscape;
	nopt = 1;
}

/* one "KEY|Label|default|value=Label|..." line into opts[] */
static void parse_opt(char *p)
{
	struct opt *o = &opts[nopt];
	char *f[3 + MAXV], *eq;
	int nf = 0, i;

	while (p && nf < 3 + MAXV) {
		f[nf++] = p;
		p = strchr(p, '|');
		if (p)
			*p++ = '\0';
	}
	if (nf < 4 || !f[0][0] || nopt >= MAXOPT)
		return;
	memset(o, 0, sizeof(*o));
	snprintf(o->key, sizeof(o->key), "%s", f[0]);
	snprintf(o->label, sizeof(o->label), "%s", f[1]);
	for (i = 3; i < nf && o->n < MAXV; i++) {
		eq = strchr(f[i], '=');
		if (!eq || eq == f[i])
			continue;
		*eq = '\0';
		snprintf(o->val[o->n], sizeof(o->val[0]), "%s", f[i]);
		snprintf(o->name[o->n], sizeof(o->name[0]), "%s", eq + 1);
		if (!strcmp(o->val[o->n], f[2]))
			o->def = o->n;
		o->n++;
	}
	if (o->n < 1)
		return;
	o->cur = o->def;
	nopt++;
}

/* what the chosen printer can do; an older server has no /options.txt */
static void load_options(const char *printer)
{
	static char buf[2048];
	char req[160], why[64], *p, *e;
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
	for (p = buf; *p; p = e) {
		e = strchr(p, '\n');
		if (e)
			*e++ = '\0';
		else
			e = p + strlen(p);
		p[strcspn(p, "\r")] = '\0';
		parse_opt(p);
	}
}

/* is "KEY=VALUE" one the server offers? (text mode's -o) */
static int known_opt(const char *kv)
{
	int i, j, kl = strcspn(kv, "=");

	for (i = 1; i < nopt; i++) {
		if ((int)strlen(opts[i].key) != kl || strncmp(opts[i].key, kv, kl))
			continue;
		for (j = 0; j < opts[i].n; j++)
			if (!strcmp(opts[i].val[j], kv + kl + 1))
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

/* send the file; 0 when the PC took it (the status says to which printer) */
static int send_file(const char *printer)
{
	static char req[1024];
	char buf[512], why[72], kv[72], *base;
	struct stat st;
	long left, done = 0, next = 16384;
	int fd, sock, n, i;

	if (!pages_ok(pages)) {
		say("Pages: numbers like 1-3,5");
		return -1;
	}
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
	enc(req, sizeof(req) - 80, base ? base + 1 : file);
	strcat(req, "?printer=");
	enc(req, sizeof(req) - 80, printer);
	n = strlen(req);
	snprintf(req + n, sizeof(req) - n, "&copies=%d%s", copies,
	         landscape ? "&layout=landscape" : "");
	if (pages[0]) {
		strcat(req, "&pages=");
		enc(req, sizeof(req) - 80, pages);
	}
	/* only what differs from the printer's own default */
	for (i = 1; i < nopt; i++) {
		if (opts[i].cur == opts[i].def)
			continue;
		snprintf(kv, sizeof(kv), "%s=%s", opts[i].key, opts[i].val[opts[i].cur]);
		strcat(req, "&o=");
		enc(req, sizeof(req) - 80, kv);
	}
	for (i = 0; i < ncmd_opts; i++) {
		strcat(req, "&o=");
		enc(req, sizeof(req) - 80, cmd_opts[i]);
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
		say("The PC is printing it...");
	n = net_reply(sock, buf, sizeof(buf), why, sizeof(why));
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
	                "       sxprint -t [-P printer] [-n copies] [-L] [-p PAGES]\n"
	                "                  [-o KEY=VALUE]... FILE\n"
	                "       sxprint -l                list the PC's printers\n"
	                "       sxprint -O [-P printer]   list a printer's choices\n");
	return 2;
}

static int text_main(int argc, char **argv, char mode)
{
	const char *printer = NULL;
	int i, j;

	text_mode = 1;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-t") || !strcmp(argv[i], "-l") || !strcmp(argv[i], "-O"))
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
			cmd_opts[ncmd_opts++] = argv[++i];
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
		for (i = 1; i < nopt; i++) {
			printf("%s (%s):", opts[i].label, opts[i].key);
			for (j = 0; j < opts[i].n; j++)
				printf(" %s%s", opts[i].val[j], j == opts[i].def ? "*" : "");
			printf("\n");
		}
		return 0;
	}
	if (!file)
		return usage();
	for (i = 0; i < ncmd_opts; i++)
		if (!known_opt(cmd_opts[i])) {
			fprintf(stderr, "sxprint: %s isn't a choice of %s (see sxprint -O)\n",
			        cmd_opts[i], printer);
			return 2;
		}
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

static void set_landscape(int on)
{
	landscape = on;
	opts[0].cur = on;
	draw_choice(2);
}

static void set_pages_focus(int on)
{
	if (pages_focus == on)
		return;
	pages_focus = on;
	draw_pages();
}

/* a new printer: its own choices */
static void new_printer(void)
{
	if (!npr)
		return;
	say("Asking the PC what this printer can do...");
	load_options(prs[sel].name);
	draw_options();
	say(nopt > 1 ? "Choose how to print it" : "This printer has no other choices");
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
	int x = e->x, y = e->y, k, old = sel;

	GrSetFocus(win);
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		if (in_rect(x, y, 8, LIST_Y, WIN_W - 16, LIST_H)) {
			select_row(sel + ((e->changebuttons & GR_BUTTON_SCROLLUP) ? -1 : 1));
			if (sel != old)
				new_printer();
		}
		return;
	}
	if (in_rect(x, y, box_x(1), item_y(1), BOX_W, BOX_H)) {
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
	if (in_rect(x, y, box_x(0) + NUM_W + 4, item_y(0) - 1, BOX_H, BTN_H)) {
		set_copies(copies - 1);
		return;
	}
	if (in_rect(x, y, box_x(0) + NUM_W + 6 + BOX_H, item_y(0) - 1, BOX_H, BTN_H)) {
		set_copies(copies + 1);
		return;
	}
	for (k = 2; k < 2 + nopt; k++)
		if (in_rect(x, y, box_x(k), item_y(k), BOX_W, BOX_H)) {
			pop_open(k);
			return;
		}
	if (in_rect(x, y, WIN_W - 2 * BTN_W - 18, BTN_Y, BTN_W, BTN_H))
		do_print();
	else if (in_rect(x, y, WIN_W - BTN_W - 10, BTN_Y, BTN_W, BTN_H)) {
		GrClose();
		exit(0);
	}
}

static void key(int ch)
{
	int old = sel;

	if (pop) {
		switch (ch) {
		case MWKEY_UP:      pop_move(-1); break;
		case MWKEY_DOWN:    pop_move(1); break;
		case MWKEY_ENTER: case '\n': case ' ':
			pop_choose(pop_sel);
			break;
		case MWKEY_ESCAPE:  pop_close(); break;
		}
		return;
	}
	if (pages_focus) {
		if (ch == MWKEY_ENTER || ch == '\n')
			do_print();
		else if (ch == MWKEY_ESCAPE || ch == '\t')
			set_pages_focus(0);
		else if (field_key(&pf, ch, NULL))
			draw_pages();
		return;
	}
	switch (ch) {
	case MWKEY_UP:       select_row(sel - 1); break;
	case MWKEY_DOWN:     select_row(sel + 1); break;
	case '+': case '=':  set_copies(copies + 1); return;
	case '-':            set_copies(copies - 1); return;
	case '\t':           set_pages_focus(1); return;
	case 'l': case 'L':  set_landscape(!landscape); return;
	case MWKEY_ENTER: case '\n':
		do_print();
		return;
	case MWKEY_ESCAPE:
		GrClose();
		exit(0);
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
	                 !strcmp(argv[1], "-O")))
		return text_main(argc, argv, argv[1][1]);
	if (argc != 2 || argv[1][0] == '-')
		return usage();
	file = argv[1];
	layout_opt();
	field_init(&pf, pages, sizeof(pages) - 1, 0);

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
	draw_list();
	draw_buttons();
	new_printer();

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
			else if (pop && ev.exposure.wid == pop)
				pop_draw();
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			if (pop && ev.button.wid == pop)
				pop_click(&ev.button);
			else if (pop)	/* a click outside closes the list */
				pop_close();
			else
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
