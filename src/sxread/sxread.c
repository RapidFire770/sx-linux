/*
 * sxread - the PDF Reader: shows a PDF document a page at a time, zooms,
 * moves around in the page and prints it.
 *
 *   sxread [FILE [PAGE]]        the window, with FILE or with the Open list
 *   sxread -T FILE [PAGE [DPI [OUT.ppm]]]
 *                               no window: draw a page and say how long
 *                               each step took and how much memory it had
 *
 * Mouse: drag the page to move it; the wheel scrolls, and goes on to the
 * next page at the end of one; with Ctrl, or over the small overview, it
 * zooms. A double-click zooms in there, the right button zooms out. Keys:
 * Page Up/Down, Space and the arrows move and turn pages, Home and End go
 * to the page's ends, then the document's; a number and Enter goes to that
 * page; + and - zoom (100%: a point is a pixel), W fits the page's width,
 * F the whole page, R turns the page, O opens, P prints, Esc stops a page
 * that takes long. The overview in the bottom right corner is
 * the Image Viewer's (sxpan.h), and so is the Open list (sxpick.h).
 *
 * The drawing is in the other files (see pdf.h). What it draws into is a
 * struct shot: a page, or for a big zoom a part of it, at one size, a
 * colour number a pixel. There are three: the page in the window, the next
 * one, drawn ahead while the reader is reading, and the one before. While
 * a page is drawn at a new zoom, its old picture is shown stretched.
 *
 * Drawing a page takes the laptop seconds, so the window stays alive
 * meanwhile: the drawing calls host_tick() all the time, which shows what
 * is new and handles events. Events never draw a page themselves, since
 * the drawing isn't made to be entered twice: they only change what is
 * wanted (pno, mode, zoom, turned) and set `stale`; host_tick() then stops
 * the drawing with fail(), and the main loop starts the right one.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <math.h>
#include <time.h>
#include "nano-X.h"
#include "fast.h"
#include "../sxdesk/sxtheme.h"
#include "pdf.h"

#ifndef BINDIR
#define BINDIR		"/usr/bin/"
#endif
#define SXPRINT		BINDIR "sxprint"

#define SHOT_MAX	(5L << 19)	/* bytes for a page's pixels: 2.5 MB */
#define KEEP_FREE	1800		/* KB of the laptop's memory left alone */
#define DRAW_MAX	(10L << 20)	/* the drawing never needs more */
#define DRAW_MIN	(1L << 20)

#define PAGE_MAX	30000.0		/* pixels: the drawing's numbers stay small */

#define ZOOM_WAIT	350	/* ms: zoom steps wait for the last one */
#define TURN_WAIT	250	/* ms: the wheel rests after turning a page */
#define PAN_BELOW	40	/* the overview must not hide a page's end */
#define PICK_HINT	"Double-click a document to open it"
#define PICK_NONE	"No PDF documents or folders here."

static GR_WINDOW_ID win;
static GR_GC_ID gc;
static int win_w = 608, win_h = 400;

/* ---------- what the reader wants to see ---------- */

enum { Z_WIDTH, Z_PAGE, Z_FREE };
static int have;			/* a document is open */
static char path[512];			/* it */
static char want_file[512];		/* one to open next */
static int pno;				/* the page, from 0 */
static int mode = Z_WIDTH;
static double zoom = 1;			/* for Z_FREE: pixels a point */
static int turned;			/* 0, 90, 180, 270 */
static int stale;			/* the window shows something else */
static int halt;			/* Esc: leave the page as it is */

/* and which part of the page, once its size is known */
enum { AT_TOP, AT_BOTTOM, AT_POINT };
static int where;
static double at_x, at_y;		/* this point, in parts of the page, */
static int at_vx, at_vy;		/* here in the view */

/* a new zoom that waits for the last step */
static int zpend, zpend_x, zpend_y;
static double zpend_z;

/* ---------- the pages in memory ---------- */

struct shot {
	int page;			/* -1: nothing */
	int turned;
	double s;			/* pixels a point */
	double pts_w, pts_h;		/* the page in points, as turned */
	int pw, ph;			/* and in pixels */
	int x0, y0, w, h;		/* the part of it that is here */
	uchar *px;
	size_t cap;
	int done;			/* all of it is drawn */
	char why[80];			/* why not all, or nothing (px NULL) */
	int missing;			/* pictures that could not be shown */
};
#define NSHOTS	3
static struct shot shots[NSHOTS] = { { .page = -1 }, { .page = -1 }, { .page = -1 } };
static struct shot *cur = &shots[0];	/* in the window */
static struct shot *drawing;		/* the one page_draw() works on */
static struct shot *from;		/* shown stretched until cur is done */
static int engine;			/* pdf.h's functions are at work */
static int opening;			/* a document is being opened */
static int ahead_bad = -1;		/* a page that couldn't be drawn ahead */

static char msg[96];			/* the tool bar's text, if any */
static char err[200];			/* why there is no document */
static char go[8];			/* a page number being typed */
static const char big_page[] = "This page is too large for the memory that is free.";

static void draw_all(void);
static void draw_toolbar(void);
static void status(void);

/* ---------- the tool bar ---------- */

enum { B_OPEN, B_PRINT, B_PREV, B_NEXT, B_OUT, B_IN, B_WIDTH, B_PAGE, B_TURN, NBTN };
static const char *const btn_label[NBTN] = {
	"Open", "Print", "<", ">", "-", "+", "Width", "Page", "Turn"
};
#define BAR_WIDE(i)	((i) == B_PRINT || (i) == B_NEXT || (i) == B_IN)
#include "../sxdesk/sxbar.h"
#include "../sxdesk/sxpan.h"
#include "../sxdesk/sxpick.h"

static int btn_on(int i)
{
	if (i == B_OPEN)
		return 1;
	if (!have || listing)
		return 0;
	if (i == B_PREV)
		return pno > 0;
	if (i == B_NEXT)
		return pno < doc_pages - 1;
	return 1;
}

/* the text beside the buttons */
static void status_text(char *b, size_t n)
{
	int k;

	b[0] = 0;
	if (msg[0]) {
		snprintf(b, n, "%s", msg);
		return;
	}
	if (!have || listing)
		return;
	if (go[0]) {
		snprintf(b, n, "Go to page %s_  (Enter)", go);
		return;
	}
	k = snprintf(b, n, "%d of %d   %d%%", pno + 1, doc_pages,
		     (int)((zpend ? zpend_z : cur->page >= 0 ? cur->s : zoom) * 100 + 0.5));
	if (drawing && drawing == cur) {
		if (page_part > 0)
			snprintf(b + k, n - k, "   Drawing %d%%", page_part);
		else
			snprintf(b + k, n - k, "   Drawing...");
	} else if (cur->page == pno && cur->px && cur->why[0]) {
		snprintf(b + k, n - k, "   %s", cur->why);
	} else if (cur->page == pno && cur->missing) {
		snprintf(b + k, n - k, cur->missing == 1 ? "   1 picture can't be shown" :
			 "   %d pictures can't be shown", cur->missing);
	}
}

static char status_now[128];

static void draw_toolbar(void)
{
	char b[128];

	bar_draw();
	status_text(b, sizeof(b));
	strcpy(status_now, b);
	bar_text(b);
}

/* only the text, when it changed */
static void status(void)
{
	char b[128];
	int x = btn_x(NBTN - 1) + btn_w[NBTN - 1] + 10;

	status_text(b, sizeof(b));
	if (!strcmp(b, status_now))
		return;
	strcpy(status_now, b);
	fill(C_FACE, x, BTN_Y, win_w - x, BTN_H);
	bar_text(b);
}

static void set_title(void)
{
	char t[300];
	const char *b = strrchr(path, '/');

	if (path[0])
		snprintf(t, sizeof(t), "PDF Reader - %s", b ? b + 1 : path);
	else
		snprintf(t, sizeof(t), "PDF Reader");
	GrSetWindowTitle(win, t);
}

static long now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long)(t.tv_sec & 0xfffff) * 1000 + t.tv_nsec / 1000000;
}

/* ---------- the view (see sxpan.h) ---------- */

static long disp_w(void) { return cur->pw; }
static long disp_h(void) { return cur->ph; }
static int pan_ready(void) { return have && cur->page >= 0 && cur->px && !listing; }

static void pan_shape(int *w, int *h)
{
	*w = cur->pw;
	*h = cur->ph;
}

/* one row of the page, columns X0..X1, from the picture of before */
static void stretch_row(uchar *o, long X0, long X1, long Y)
{
	const struct shot *s = from;
	long sy = (long)((double)(2 * Y + 1) * s->ph / (2 * cur->ph)) - s->y0;
	long f = (long)((double)s->pw * 65536 / cur->pw), i;
	const uchar *r;

	if (sy < 0 || sy >= s->h) {
		fill8(o, 15, X1 - X0);
		return;
	}
	r = s->px + (size_t)sy * s->w;
	/* 16 bits of fraction, from a start near enough not to overflow */
	{
		double a = ((double)X0 + 0.5) * s->pw / cur->pw - s->x0;
		long sx = (long)floor(a), fr = (long)((a - floor(a)) * 65536);

		for (i = X0; i < X1; i++) {
			*o++ = sx >= 0 && sx < s->w ? r[sx] : 15;
			fr += f;
			sx += fr >> 16;
			fr &= 65535;
		}
	}
}

/* view rectangle x0..x1, y0..y1 into fb */
static void render(int x0, int y0, int x1, int y1)
{
	const struct shot *s = cur;
	int y, a = x0, b = x1;		/* the page's columns */

	if (a < -px) a = -px;
	if (b > s->pw - px) b = s->pw - px;
	if (b < a) b = a;
	for (y = y0; y < y1; y++) {
		uchar *o = fb + (size_t)y * vw;
		long Y = py + y;
		int c = a, d = b;

		if (Y < 0 || Y >= s->ph) {
			fill8(o + x0, PAN_BG, x1 - x0);
			continue;
		}
		if (a > x0)
			fill8(o + x0, PAN_BG, a - x0);
		if (b < x1)
			fill8(o + b, PAN_BG, x1 - b);
		if (from) {
			stretch_row(o + a, px + a, px + b, Y);
			continue;
		}
		if (Y < s->y0 || Y >= s->y0 + s->h) {
			fill8(o + a, 15, b - a);
			continue;
		}
		if (px + c < s->x0) {
			c = s->x0 - px < b ? s->x0 - px : b;
			fill8(o + a, 15, c - a);
		}
		if (px + d > s->x0 + s->w) {
			d = s->x0 + s->w - px > c ? s->x0 + s->w - px : c;
			fill8(o + d, 15, b - d);
		}
		copy8(o + c, s->px + (size_t)(Y - s->y0) * s->w + (px + c - s->x0), d - c);
	}
}

/* is all of the page that the view shows in s? */
static int covers(const struct shot *s)
{
	long x0 = px > 0 ? px : 0, y0 = py > 0 ? py : 0;
	long x1 = px + vw < s->pw ? px + vw : s->pw;
	long y1 = py + vh < s->ph ? py + vh : s->ph;

	return x0 >= s->x0 && y0 >= s->y0 && x1 <= s->x0 + s->w && y1 <= s->y0 + s->h;
}

/* the view moved: a big zoom may need another part of the page */
static void moved(void)
{
	if (!pan_ready() || stale || covers(cur))
		return;
	where = AT_POINT;
	at_x = (double)px / cur->pw;
	at_y = (double)py / cur->ph;
	at_vx = at_vy = 0;
	stale = 1;
}

/* move the view; 0: it was there already */
static int move_to(long x, long y)
{
	long ox = px, oy = py;

	if (!pan_ready())
		return 0;
	pan_to(x, y);
	moved();
	return px != ox || py != oy;
}

/* text in the middle of the view, a line for each \n */
static void big_text(const char *s)
{
	char b[200];
	int n = 1, y;
	const char *p;

	for (p = s; *p; p++)
		n += *p == '\n';
	y = TB_H + (vh - n * (font_h + 4)) / 2;
	while (*s) {
		size_t k = strcspn(s, "\n");

		snprintf(b, sizeof(b), "%.*s", (int)k, s);
		text(C_WHITE, (win_w - text_width(b)) / 2, y, b);
		y += font_h + 4;
		s += k + (s[k] == '\n');
	}
}

static void draw_all(void)
{
	draw_toolbar();
	if (listing) {
		draw_list();
		return;
	}
	if (!pan_ready()) {
		fill(C_DKGRAY, 0, TB_H, win_w, win_h - TB_H);
		if (have && cur->page >= 0)
			big_text(cur->why);
		else if (want_file[0] || opening || have)
			big_text("Opening...");
		else
			big_text(err[0] ? err : "Open a document with the Open button (or O).");
		return;
	}
	render(0, 0, vw, vh);
	show(0, 0, vw, vh);
}

/* ---------- drawing pages ---------- */

/* the laptop has no swap: how much may the drawing take now? */
static long free_kb(void)
{
	static const char *const nm[] = { "MemFree:", "Buffers:", "Cached:", "Shmem:" };
	char b[1200];
	long sum = 0, v;
	FILE *f = fopen("/proc/meminfo", "r");
	size_t n;
	unsigned i;

	if (!f)
		return 6000;
	n = fread(b, 1, sizeof(b) - 1, f);
	fclose(f);
	b[n] = 0;
	for (i = 0; i < 4; i++) {
		char *p = strstr(b, nm[i]);

		v = p ? strtol(p + strlen(nm[i]), NULL, 10) : 0;
		sum += i < 3 ? v : -v;	/* /tmp's files count as cached */
	}
	return sum > KEEP_FREE ? sum - KEEP_FREE : 0;
}

static void set_limit(void)
{
	long kb = free_kb();
	size_t n = kb < (DRAW_MAX >> 10) ? (size_t)kb << 10 : DRAW_MAX;

	mem_max = mem_used + n;
	if (mem_max < DRAW_MIN)
		mem_max = DRAW_MIN;
}

static void drop(struct shot *s)
{
	free(s->px);
	s->px = NULL;
	s->cap = 0;
	s->page = -1;
	s->done = 0;
	if (from == s)
		from = NULL;
}

/* everything but s, and what the drawing remembers of other pages */
static void drop_others(const struct shot *s)
{
	int i;

	for (i = 0; i < NSHOTS; i++)
		if (&shots[i] != s)
			drop(&shots[i]);
	page_flush();
	font_flush();
}

static double want_scale(double w, double h)
{
	double a = vw / w, b = vh / h, most = PAGE_MAX / (w > h ? w : h);

	a = mode == Z_WIDTH ? a : mode == Z_PAGE ? (a < b ? a : b) : zoom;
	return a < most ? a : most;
}

/* does s hold page n the way it is wanted now? */
static int right_size(const struct shot *s, int n)
{
	double d;

	if (s->page != n || s->turned != turned || !s->px)
		return 0;
	d = s->s - want_scale(s->pts_w, s->pts_h);
	return d < 1e-6 && d > -1e-6;
}

/* page n as it is wanted now, complete, or NULL */
static struct shot *ready(int n)
{
	int i;

	for (i = 0; i < NSHOTS; i++)
		if (shots[i].done && right_size(&shots[i], n))
			return &shots[i];
	return NULL;
}

/* the shot to use for something new: an empty one, or the one whose page
 * is the furthest from here */
static struct shot *victim(const struct shot *keep, const struct shot *keep2)
{
	struct shot *v = NULL;
	int i, d, far = -1;

	for (i = 0; i < NSHOTS; i++) {
		struct shot *s = &shots[i];

		if (s == keep || s == keep2)
			continue;
		d = s->page < 0 ? 30000 : !right_size(s, s->page) ? 20000 : abs(s->page - pno);
		if (d > far) {
			far = d;
			v = s;
		}
	}
	return v;
}

/* page n's size, for s: 1, or 0 and s->why */
static int measure(struct shot *s, int n)
{
	volatile int ok = 0;

	s->page = -1;
	s->done = s->missing = 0;
	s->why[0] = 0;
	set_limit();
	engine++;
	if (setjmp(trap) == 0) {
		struct doc_page pg;

		if (doc_page(n, &pg)) {
			page_size(&pg, turned, &s->pts_w, &s->pts_h);
			ok = 1;
		} else {
			fail_why = "This page is damaged.";
		}
	}
	engine--;
	mem_drop(M_PAGE);
	if (!ok) {
		snprintf(s->why, sizeof(s->why), "%s", fail_why ? fail_why : "");
		s->pts_w = 612;
		s->pts_h = 792;
	}
	s->page = n;
	s->turned = turned;
	s->s = want_scale(s->pts_w, s->pts_h);
	s->pw = (int)(s->pts_w * s->s + 0.5);
	s->ph = (int)(s->pts_h * s->s + 0.5);
	if (s->pw < 1) s->pw = 1;
	if (s->ph < 1) s->ph = 1;
	return ok;
}

/* which part of the page to draw for a view at (x, y), and room for it: a
 * quarter of the free memory at most, and half of it for all the shots */
static int make_room(struct shot *s, long x, long y)
{
	size_t cap = (size_t)free_kb() << 10, least = (size_t)vw * vh * 2, n, all = 0;
	int i;

	for (i = 0; i < NSHOTS; i++)
		all += shots[i].cap;
	cap = (cap + all) / 4;
	if (cap > SHOT_MAX)
		cap = SHOT_MAX;
	if (cap < least)
		cap = least;

	s->x0 = s->y0 = 0;
	s->w = s->pw;
	s->h = s->ph;
	if ((size_t)s->w * s->h > cap) {
		if (s->w > vw + vw / 2 && (size_t)s->w * (vh + vh / 2) > cap)
			s->w = vw + vw / 2;
		s->h = cap / s->w;
		if (s->h > s->ph)
			s->h = s->ph;
		/* the view in its middle, but more below it than above */
		s->x0 = x - (s->w - vw) / 2;
		s->y0 = y - (s->h - vh) / 4;
		if (s->x0 > s->pw - s->w) s->x0 = s->pw - s->w;
		if (s->x0 < 0) s->x0 = 0;
		if (s->y0 > s->ph - s->h) s->y0 = s->ph - s->h;
		if (s->y0 < 0) s->y0 = 0;
	}
	n = (size_t)s->w * s->h;
	all = all - s->cap + n;
	for (i = 0; i < NSHOTS && all > 2 * cap; i++)
		if (&shots[i] != s && &shots[i] != cur && &shots[i] != from) {
			all -= shots[i].cap;
			drop(&shots[i]);
		}
	if (n > s->cap || n < s->cap / 4) {
		free(s->px);
		s->px = malloc(n);
		s->cap = s->px ? n : 0;
	}
	if (s->px)
		memset(s->px, 15, n);
	return s->px != NULL;
}

/* the view's corner for `where`, now that cur is the page */
static void place(void)
{
	static int last = -1;		/* the width px was for */

	if (where == AT_POINT) {
		px = (long)(at_x * cur->pw - at_vx + 0.5);
		py = (long)(at_y * cur->ph - at_vy + 0.5);
	} else {
		if (last != cur->pw)
			px = (cur->pw - vw) / 2;
		py = where == AT_TOP ? 0 : cur->ph;
	}
	last = cur->pw;
	clamp_pan();
	ov_drag = 0;
	ov_layout();
}

/* rows of the page that are new since the last look, on the screen */
static void show_new(void)
{
	long y0, y1;

	if (dirty0 >= dirty1 || !pan_ready())
		return;
	y0 = dirty0 + cur->y0 - py;
	y1 = dirty1 + cur->y0 - py;
	dirty0 = T.h;
	dirty1 = 0;
	if (y0 < 0) y0 = 0;
	if (y1 > vh) y1 = vh;
	if (y0 >= y1)
		return;
	render(0, y0, vw, y1);
	show_pic(0, y0, vw, y1);
}

static long show_at;		/* when to show the page as far as it is */

/* draw a shot; the window shows it as it comes when it is cur */
static void draw_shot(struct shot *shot)
{
	static struct shot *s;		/* static: they outlive a longjmp */
	static int again;

	s = shot;
	again = 0;
	drawing = s;
	show_at = now_ms() + 700;
	for (;;) {
		const char *why;

		T.px = s->px;
		T.w = s->w;
		T.h = s->h;
		T.grey = 0;
		set_limit();
		fail_why = NULL;
		engine++;
		if (setjmp(trap) == 0) {
			struct doc_page pg;

			if (!doc_page(s->page, &pg))
				fail("This page is damaged");
			page_draw(&pg, s->s, s->turned, s->x0, s->y0);
		}
		engine--;
		why = fail_why;
		mem_drop(M_PAGE);
		doc_trim();
		if (why == stopped && !halt) {
			s->page = -1;	/* something else is wanted */
			break;
		}
		if (why == too_large && !again) {
			/* once more with nothing else in memory */
			again = 1;
			if (s == cur)
				drop_others(s);
			fill8(s->px, 15, s->w * s->h);
			continue;
		}
		s->done = 1;
		s->missing = page_missing;
		if (why == stopped) {
			strcpy(s->why, "Stopped");
		} else if (why == too_large) {
			free(s->px);
			s->px = NULL;
			s->cap = 0;
			strcpy(s->why, big_page);
		} else if (why) {
			snprintf(s->why, sizeof(s->why), "%s", why);
		}
		break;
	}
	drawing = NULL;
	halt = 0;
	if (win && s == cur && s->page >= 0) {
		if (from || !s->px) {
			from = NULL;
			draw_all();
		} else {
			show_new();
			status();
		}
		GrFlush();
	}
}

/* get what is wanted into the window */
static void refresh(void)
{
	struct shot *s = ready(pno), *old = cur;
	int i, ok;

	stale = halt = 0;
	from = NULL;
	if (s) {
		cur = s;
		place();
		if (covers(cur)) {
			draw_all();
			GrFlush();
			return;
		}
		cur = old;
	}
	/* the same page at another size: shown until the new one is done */
	if (cur->done && cur->px && cur->page == pno && cur->turned == turned)
		from = cur;
	for (i = 0; i < NSHOTS && !from; i++)
		if (shots[i].done && shots[i].px && shots[i].page == pno &&
		    shots[i].turned == turned)
			from = &shots[i];
	s = victim(from, NULL);
	ok = measure(s, pno);
	cur = s;
	place();
	if (ok && !make_room(cur, px, py)) {
		drop_others(cur);
		if (!make_room(cur, px, py)) {
			ok = 0;
			strcpy(cur->why, big_page);
		}
	}
	if (!ok) {
		free(cur->px);
		cur->px = NULL;
		cur->cap = 0;
		cur->done = 1;
		from = NULL;
		draw_all();
		GrFlush();
		return;
	}
	drawing = cur;			/* for the tool bar */
	draw_all();
	GrFlush();
	draw_shot(cur);
}

/* the next page, while the reader reads this one */
static int want_ahead(void)
{
	return have && !listing && !stale && !zpend && cur->page == pno && cur->done &&
	       cur->px && pno + 1 < doc_pages && ahead_bad != pno + 1 && !ready(pno + 1);
}

static void draw_ahead(void)
{
	struct shot *s = victim(cur, NULL);
	int n = pno + 1;

	ahead_bad = n;
	/* not when it would push out what programs need */
	if (free_kb() + (long)(s->cap >> 10) < 2500 || !measure(s, n) ||
	    !make_room(s, px, 0)) {
		drop(s);
		return;
	}
	draw_shot(s);
	if (s->page != n)
		ahead_bad = -1;		/* only stopped */
	else if (!s->px || s->why[0])
		drop(s);		/* the reader's own turn tries again */
}

/* ---------- what the reader does ---------- */

static void turn(int n, int to)
{
	if (!have || n < 0 || n >= doc_pages || (n == pno && to == AT_TOP && !stale))
		return;
	zpend = 0;
	pno = n;
	where = to;
	stale = 1;
	ahead_bad = -1;
}

/* the size or the way the page is turned changes, view point (vx, vy) stays */
static void hold(int vx, int vy)
{
	stale = 1;
	ahead_bad = -1;
	if (cur->page != pno)
		return;			/* a turn is on its way: that one's place */
	at_x = (double)(px + vx) / cur->pw;
	at_y = (double)(py + vy) / cur->ph;
	if (at_x < 0) at_x = 0;
	if (at_x > 1) at_x = 1;
	if (at_y < 0) at_y = 0;
	if (at_y > 1) at_y = 1;
	at_vx = vx;
	at_vy = vy;
	where = AT_POINT;
}

static void set_mode(int m)
{
	if (!have)
		return;
	hold(vw / 2, 0);
	zpend = 0;
	mode = m;
}

static const double steps[] = {
	0.25, 1.0 / 3, 0.5, 2.0 / 3, 0.75, 1, 1.25, 1.5, 2, 3, 4, 6, 8
};
#define NSTEPS	(int)(sizeof(steps) / sizeof(steps[0]))

/* one step in or out; the page is drawn when no more come for a moment */
static void zoom_step(int in, int vx, int vy)
{
	double z = zpend ? zpend_z : cur->s;
	int i;

	if (!have || cur->page < 0)
		return;
	if (in) {
		for (i = 0; i < NSTEPS && steps[i] <= z * 1.01; i++)
			;
		if (i >= NSTEPS)
			return;
	} else {
		for (i = NSTEPS - 1; i >= 0 && steps[i] >= z * 0.99; i--)
			;
		if (i < 0)
			return;
	}
	zpend = 1;
	zpend_z = steps[i];
	zpend_x = vx;
	zpend_y = vy;
	status();
}

static void zoom_apply(void)
{
	if (!zpend)
		return;
	hold(zpend_x, zpend_y);
	zpend = 0;
	mode = Z_FREE;
	zoom = zpend_z;
}

/* down (or up) by d pixels; at the page's end on to the next one: 1 */
static int scroll(int d)
{
	if (!have || cur->page < 0 || stale)
		return 0;
	if (move_to(px, py + d))
		return 0;
	if (d > 0 && pno < doc_pages - 1)
		turn(pno + 1, AT_TOP);
	else if (d < 0 && pno > 0)
		turn(pno - 1, AT_BOTTOM);
	else
		return 0;
	return 1;
}

/* a view further, but nothing that was under the overview is missed */
static int screenful(void)
{
	int d = vh - (ov_on ? ov_h + 2 * OV_PAD : 0) - 24;

	return d < vh / 3 ? vh / 3 : d;
}

static void print_document(void)
{
	pid_t p;

	if (!have)
		return;
	if (access(SXPRINT, X_OK) != 0) {
		strcpy(msg, "Printing isn't on this card");
		status();
		return;
	}
	p = fork();
	if (p == 0) {
		execl(SXPRINT, "sxprint", path, (char *)NULL);
		_exit(127);
	}
}

static int pick_wanted(const char *n)
{
	const char *dot = strrchr(n, '.');

	return dot && !strcasecmp(dot, ".pdf");
}

static void pick_open(const char *file)
{
	snprintf(want_file, sizeof(want_file), "%s", file);
	listing = 0;
	msg[0] = 0;
	stale = 1;
}

static void press(int b)
{
	if (!btn_on(b))
		return;
	switch (b) {
	case B_OPEN:
		if (listing && have)
			close_list();
		else
			open_list();
		break;
	case B_PRINT:	print_document(); break;
	case B_PREV:	turn(pno - 1, AT_TOP); break;
	case B_NEXT:	turn(pno + 1, AT_TOP); break;
	case B_IN:	zoom_step(1, vw / 2, vh / 2); break;
	case B_OUT:	zoom_step(0, vw / 2, vh / 2); break;
	case B_WIDTH:	set_mode(Z_WIDTH); break;
	case B_PAGE:	set_mode(Z_PAGE); break;
	case B_TURN:
		if (!have)
			break;
		zpend = 0;
		turned = (turned + 90) % 360;
		where = AT_TOP;
		stale = 1;
		ahead_bad = -1;
		break;
	}
}

static void key(GR_KEY k)
{
	int step = vh / 8 > 16 ? vh / 8 : 16;
	int n = strlen(go);

	if (listing) {
		if (k == 'o' || k == 'O')
			press(B_OPEN);
		else
			list_key(k);
		return;
	}
	if (k >= '0' && k <= '9' && have) {
		if (n < 5 && (n || k != '0')) {
			go[n] = k;
			go[n + 1] = 0;
		}
		status();
		return;
	}
	if (n) {
		if (k == '\b') {
			go[n - 1] = 0;
			status();
			return;
		}
		n = atoi(go);
		go[0] = 0;
		if (k == MWKEY_ENTER || k == '\n') {
			n = (n < 1 ? 1 : n > doc_pages ? doc_pages : n) - 1;
			if (n == pno)
				move_to(px, 0);
			else
				turn(n, AT_TOP);
			status();
			return;
		}
		status();
	}
	switch (k) {
	case '+': case '=':	press(B_IN); break;
	case '-': case '_':	press(B_OUT); break;
	case 'w': case 'W':	press(B_WIDTH); break;
	case 'f': case 'F':	press(B_PAGE); break;
	case 'r': case 'R':	press(B_TURN); break;
	case 'o': case 'O':	press(B_OPEN); break;
	case 'p': case 'P':	press(B_PRINT); break;
	case 'n': case 'N':	press(B_NEXT); break;
	case 'b': case 'B':	press(B_PREV); break;
	case MWKEY_UP:		scroll(-step); break;
	case MWKEY_DOWN:	scroll(step); break;
	case MWKEY_PAGEUP:
	case '\b':		scroll(-screenful()); break;
	case MWKEY_PAGEDOWN:
	case ' ':		scroll(screenful()); break;
	case MWKEY_LEFT:
		if (cur->pw > vw)
			move_to(px - step, py);
		else
			press(B_PREV);
		break;
	case MWKEY_RIGHT:
		if (cur->pw > vw)
			move_to(px + step, py);
		else
			press(B_NEXT);
		break;
	case MWKEY_HOME:
		if (!move_to(px, 0))
			turn(0, AT_TOP);
		break;
	case MWKEY_END:
		if (!move_to(px, disp_h()) && pno != doc_pages - 1)
			turn(doc_pages - 1, AT_BOTTOM);
		break;
	case MWKEY_ESCAPE:
		halt = 1;
		break;
	}
}

/* ---------- events ---------- */

static int dragging;			/* 1 the page, 2 the overview's outline */
static long drag_x, drag_y, drag_px, drag_py;	/* where a drag began */
static int wheel;			/* steps that wait, down is more than 0 */
static GR_TIMEOUT wheel_time, turn_time;	/* the last one; one turned a page */

/* a run of steps is one move. The one that turns a page comes alone, and a
 * quick roll rests there. */
static void wheel_apply(void)
{
	int d = wheel * 60;

	wheel = 0;
	if (d && scroll(d))
		turn_time = wheel_time;
}

static void button_down(GR_EVENT_BUTTON *b)
{
	static GR_TIMEOUT last_time;
	static int last_x = -100, last_y = -100;
	int i, dbl;

	GrSetFocus(win);
	if (b->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		int up = (b->changebuttons & GR_BUTTON_SCROLLUP) != 0;

		ov_drop(0);
		if (listing) {
			list_wheel(up);
		} else if (ov_hit(b->x, b->y - TB_H)) {
			zoom_step(up, vw / 2, vh / 2);
		} else if (b->modifiers & (MWKMOD_LCTRL | MWKMOD_RCTRL)) {
			if (b->y >= TB_H)
				zoom_step(up, b->x, b->y - TB_H);
		} else if (b->time - turn_time > TURN_WAIT || b->time < turn_time) {
			wheel += up ? -1 : 1;
			wheel_time = b->time;
		}
		return;
	}
	if (b->y < TB_H) {
		i = btn_at(b->x, b->y);
		if (i >= 0)
			press(i);
		return;
	}
	dbl = b->time - last_time < 500 && abs(b->x - last_x) < 5 &&
	      abs(b->y - last_y) < 5;
	last_time = b->time;
	last_x = b->x;
	last_y = b->y;
	if (listing) {
		if (list_click(b->y, dbl && (b->changebuttons & GR_BUTTON_L)))
			last_time = 0;
		return;
	}
	if (!pan_ready())
		return;
	if (ov_hit(b->x, b->y - TB_H)) {
		last_time = 0;		/* no double-click zoom here */
		if (b->changebuttons & GR_BUTTON_L) {
			dragging = 2;
			ov_aim(b->x, b->y - TB_H);
		}
		return;
	}
	if (b->changebuttons & GR_BUTTON_R) {
		zoom_step(0, b->x, b->y - TB_H);
	} else if (dbl) {
		last_time = 0;
		dragging = 0;
		zoom_step(1, b->x, b->y - TB_H);
	} else if (b->changebuttons & GR_BUTTON_L) {
		dragging = 1;
		drag_x = b->x;
		drag_y = b->y;
		drag_px = px;
		drag_py = py;
	}
}

static void mouse_moved(GR_EVENT_MOUSE *m)
{
	if (!(m->buttons & GR_BUTTON_L))
		dragging = 0;
	/* only the last of a run of moves is drawn */
	if (dragging == 1 && GrQueueLength() == 0) {
		move_to(drag_px - (m->x - drag_x), drag_py - (m->y - drag_y));
	} else if (dragging == 2 && ov_drag && GrQueueLength() == 0) {
		ov_aim(m->x, m->y - TB_H);
	} else if (!dragging && ov_drag) {
		ov_drop(1);
		moved();
	}
}

static void handle(GR_EVENT *ev)
{
	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (ev->exposure.wid == win)
			draw_all();
		break;
	case GR_EVENT_TYPE_BUTTON_DOWN:
		button_down(&ev->button);
		break;
	case GR_EVENT_TYPE_BUTTON_UP:
		dragging = 0;
		if (ov_drag) {
			ov_aim(ev->button.x, ev->button.y - TB_H);
			ov_drop(1);
			moved();
		}
		break;
	case GR_EVENT_TYPE_MOUSE_MOTION:
		mouse_moved(&ev->mouse);
		break;
	case GR_EVENT_TYPE_KEY_DOWN:
		ov_drop(0);
		if (msg[0] && !listing) {
			msg[0] = 0;
			status();
		}
		key(ev->keystroke.ch);
		break;
	case GR_EVENT_TYPE_UPDATE:
		if (ev->update.wid == win && ev->update.utype == GR_UPDATE_SIZE &&
		    (ev->update.width != win_w || ev->update.height != win_h)) {
			ov_drop(0);
			if (have)
				hold(mode == Z_FREE ? vw / 2 : 0,
				     mode == Z_FREE ? vh / 2 : 0);
			win_w = ev->update.width;
			win_h = ev->update.height;
			if (!pan_size(win_w, win_h - TB_H)) {
				GrClose();
				exit(1);
			}
			if (mode == Z_FREE) {
				at_vx = vw / 2;
				at_vy = vh / 2;
			}
			if (listing) {
				list_show_sel();
			} else if (pan_ready()) {
				/* until the main loop gets to it */
				clamp_pan();
				ov_layout();
			}
			draw_all();
		}
		break;
	case GR_EVENT_TYPE_CLOSE_REQ:
		GrClose();
		exit(0);
	}
	if (wheel && GrQueueLength() == 0)
		wheel_apply();
}

/* an event that is itself a zoom step, so the waiting zoom keeps waiting */
static int is_zoom_event(const GR_EVENT *ev)
{
	const GR_EVENT_BUTTON *b = &ev->button;
	int i;

	switch (ev->type) {
	case GR_EVENT_TYPE_NONE:
	case GR_EVENT_TYPE_EXPOSURE:
	case GR_EVENT_TYPE_TIMEOUT:
	case GR_EVENT_TYPE_BUTTON_UP:
		return 1;
	case GR_EVENT_TYPE_MOUSE_MOTION:
		return !(ev->mouse.buttons & GR_BUTTON_L);
	case GR_EVENT_TYPE_KEY_DOWN:
		return ev->keystroke.ch > 0 && ev->keystroke.ch < 128 &&
		       strchr("+=-_", (int)ev->keystroke.ch);
	case GR_EVENT_TYPE_BUTTON_DOWN:
		if (b->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN))
			return (b->modifiers & (MWKMOD_LCTRL | MWKMOD_RCTRL)) ||
			       ov_hit(b->x, b->y - TB_H);
		i = btn_at(b->x, b->y);
		return i == B_IN || i == B_OUT ||
		       (b->y >= TB_H && (b->changebuttons & GR_BUTTON_R));
	}
	return 0;
}

/*
 * Called all the time while a document is opened or a page is drawn (and
 * only then): the window's events, and now and then the page as far as it
 * is. Showing it costs a good part of a second on the laptop, so the next
 * time comes only after several times as long as the last one took.
 */
void host_tick(void)
{
	static long last, zoom_at;
	GR_EVENT ev;
	long t;

	if (!win)
		return;
	t = now_ms();
	if (t - last < 50 && t >= last)
		return;
	last = t;
	for (;;) {
		GrCheckNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_NONE)
			break;
		if (zpend && !is_zoom_event(&ev))
			zoom_apply();
		else if (zpend)
			zoom_at = t + ZOOM_WAIT;
		handle(&ev);
		if (zpend && !zoom_at)
			zoom_at = t + ZOOM_WAIT;
	}
	if (!zpend)
		zoom_at = 0;
	else if (t >= zoom_at)
		zoom_apply();
	if (want_file[0] || (halt && (!drawing || drawing == cur)))
		fail(stopped);
	halt = 0;
	if (stale && drawing && drawing != cur && right_size(drawing, pno)) {
		/* the page being drawn ahead is the one wanted now */
		struct shot *old = cur;

		cur = drawing;
		place();
		if (covers(cur)) {
			stale = 0;
			dirty0 = T.h;
			dirty1 = 0;
			draw_all();
			GrFlush();
			show_at = now_ms() + 700;
			return;
		}
		cur = old;
	}
	if (stale && drawing)
		fail(stopped);
	if (drawing == cur && !listing && t >= show_at) {
		long t1;

		if (!from)
			show_new();
		status();
		GrFlush();
		t1 = now_ms();
		show_at = t1 + 500 + 5 * (t1 - t);
	}
}

/* the file is on a stick that was pulled out, or got shorter */
static void bus_error(int sig)
{
	(void)sig;
	if (!engine)
		_exit(1);
	fail("The file can't be read any more.");
}

static void open_document(void)
{
	char f[512];
	const char *b;
	int rc;

	/* draw_all() says "Opening..." while want_file is set */
	have = 0;
	drop_others(NULL);
	snprintf(path, sizeof(path), "%s", want_file);
	set_title();
	draw_all();
	GrFlush();
	strcpy(f, want_file);
	want_file[0] = 0;
	halt = 0;
	set_limit();
	opening = 1;
	engine++;
	rc = doc_open(f);
	engine--;
	opening = 0;
	if (want_file[0])
		return;			/* another one was picked meanwhile */
	err[0] = 0;
	pno = turned = zpend = 0;
	mode = Z_WIDTH;
	where = AT_TOP;
	ahead_bad = -1;
	if (rc == 0) {
		have = stale = 1;
		return;
	}
	stale = 0;
	b = strrchr(f, '/');
	b = b ? b + 1 : f;
	if (fail_why == too_large)
		snprintf(err, sizeof(err), "%.60s can't be opened.\nIt is too large for "
			 "the memory this computer has free.", b);
	else if (fail_why == stopped)
		err[0] = 0;
	else
		snprintf(err, sizeof(err), "%.60s can't be opened.\n%s", b,
			 fail_why ? fail_why : "");
	path[0] = 0;
	set_title();
	if (!listing)
		draw_all();
	GrFlush();
}

/* sxread -T: the time each step takes, without the window */
static int time_test(int argc, char **argv)
{
	int n = argc > 3 ? atoi(argv[3]) : 1;
	double dpi = argc > 4 ? atof(argv[4]) : 72;
	struct shot *s = cur;
	long t0 = now_ms(), t1, t2, i;

	set_limit();
	printf("%ld KB for the drawing\n", (long)(mem_max >> 10));
	if (doc_open(argv[2]) < 0) {
		printf("%s: %s\n", argv[2], fail_why);
		return 1;
	}
	t1 = now_ms();
	printf("%d pages, opened in %ld ms\n", doc_pages, t1 - t0);
	mode = Z_FREE;
	zoom = dpi / 72;
	vw = 608;
	vh = 373;
	if (!measure(s, n - 1) || !make_room(s, 0, 0)) {
		printf("page %d: %s\n", n, s->why[0] ? s->why : too_large);
		return 1;
	}
	draw_shot(s);
	t2 = now_ms();
	printf("page %d: %d x %d, drawn in %ld ms%s%s, %d pictures missing, %ld KB kept\n",
	       n, s->pw, s->ph, t2 - t1, s->why[0] ? ", " : "", s->why, s->missing,
	       (long)(mem_used >> 10));
	if (argc > 5 && s->px) {
		FILE *f = fopen(argv[5], "wb");

		if (!f)
			return 1;
		fprintf(f, "P6 %d %d 255\n", s->w, s->h);
		for (i = 0; i < (long)s->w * s->h; i++)
			fwrite(pal[s->px[i]], 1, 3, f);
		fclose(f);
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct sigaction sa;
	GR_EVENT ev;

	ra_init();
	if (argc > 2 && !strcmp(argv[1], "-T"))
		return time_test(argc, argv);
	signal(SIGCHLD, SIG_IGN);	/* sxprint: no zombies */
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = bus_error;
	sa.sa_flags = SA_NODEFER;	/* it leaves with a longjmp */
	sigaction(SIGBUS, &sa, NULL);
	if (GrOpen() < 0) {
		fprintf(stderr, "sxread: no display server\n");
		return 1;
	}
	theme_load();
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	bar_init(24);
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, "PDF Reader", GR_ROOT_WINDOW_ID,
			    -1, -1, win_w, win_h, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_MOTION |
		       GR_EVENT_MASK_KEY_DOWN | GR_EVENT_MASK_CLOSE_REQ |
		       GR_EVENT_MASK_UPDATE | GR_EVENT_MASK_WHEEL);
	if (!pan_size(win_w, win_h - TB_H))
		return 1;
	GrMapWindow(win);
	GrSetFocus(win);
	if (argc > 1)
		pick_open(argv[1]);
	else
		open_list();
	if (argc > 2 && atoi(argv[2]) > 1)
		snprintf(go, sizeof(go), "%d", atoi(argv[2]) % 100000);

	for (;;) {
		if (want_file[0]) {
			open_document();
			if (have && go[0])
				key(MWKEY_ENTER);	/* the page given */
			continue;
		}
		if (stale && have && !listing) {
			refresh();
			continue;
		}
		if (zpend) {
			GrGetNextEventTimeout(&ev, ZOOM_WAIT);
			if (ev.type == GR_EVENT_TYPE_TIMEOUT) {
				zoom_apply();
				continue;
			}
		} else if (want_ahead()) {
			GrGetNextEventTimeout(&ev, 200);
			if (ev.type == GR_EVENT_TYPE_TIMEOUT) {
				draw_ahead();
				continue;
			}
		} else {
			GrGetNextEvent(&ev);
		}
		if (zpend && !is_zoom_event(&ev))
			zoom_apply();	/* anything else sees the new zoom */
		handle(&ev);
	}
}
