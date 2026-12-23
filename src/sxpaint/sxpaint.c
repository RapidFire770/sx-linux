/*
 * sxpaint - Paint: draw pictures, and change photos and scans.
 *
 *   sxpaint [FILE]
 *   sxpaint -T FILE      how long things take, without a window
 *
 * It looks and works like the Paint of Windows 95: the tools on the left,
 * the colours below, the left button draws in the first colour and the
 * right one in the second. Changes to a photo or a scan (turn, resize,
 * crop, brightness, ...) are in the Image menu and work on the part that
 * is selected, or on all of the picture.
 *
 * This file is the window. The view of the picture is a child window of
 * its own (view), so nothing drawn in it can reach the tools. Moving
 * around in a picture bigger than the view, with the overview box, is
 * ../sxdesk/sxpan.h, the Open list ../sxdesk/sxpick.h and the menus
 * ../sxdesk/sxmenu.h. The drawing helpers of those draw in the window win,
 * which is the view except inside the functions that draw the rest.
 *
 * The view is kept as one colour number a pixel (fb), made from the
 * picture by render(). What a tool changes is shown tile by tile
 * (show_dirty). While the button is down, lines and shapes are only drawn
 * over the view with XOR (rub_*); they go into the picture when it comes
 * up. A selected piece floats above the picture (F in canvas.c) until it
 * is put down.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include "nano-X.h"
#include "paint.h"
#include "tools.h"
#include "../sxdesk/sxtheme.h"
#include "../sxdesk/sxmem.h"
#include "../sxdesk/sxmix.h"

#ifndef BINDIR
#define BINDIR		"/usr/bin/"
#endif
#define SXPRINT		BINDIR "sxprint"

static GR_WINDOW_ID win;		/* what is drawn in: the view, or another */
static GR_WINDOW_ID top, view, dlg;
static GR_GC_ID gc;
static int top_w = 588, top_h = 404;
static int win_w, win_h;		/* the view's size */

/* where things are in the window */
#define MBAR_H		20
#define TOOLS_W		58
#define TOOL_SZ		26
#define TOOL_H		24
#define OPT_X		4
#define OPT_Y		(MBAR_H + 4 + 8 * TOOL_H + 6)
#define OPT_W		50
#define OPT_H		74
#define COL_H		42
#define STAT_H		18
#define COL_Y		(top_h - STAT_H - COL_H)

#include "../sxdesk/sxdraw.h"

/* a menu's commands */
enum {
	C_NEW = 1, C_OPEN, C_SAVE, C_SAVEAS, C_PRINT, C_EXIT,
	C_UNDO, C_REDO, C_CUT, C_COPY, C_PASTE, C_DELETE, C_SELALL, C_COPYTO, C_PASTEFROM,
	C_IN, C_OUT, C_100, C_FIT, C_GRID, C_OVER,
	C_FLIPH, C_FLIPV, C_RIGHT, C_LEFT, C_RESIZE, C_PAPER, C_CROP, C_LIGHT, C_INVERT,
	C_GREY, C_CLEAR, C_EDITCOL,
	C_FONT, C_SIZE = C_FONT + NFONTS	/* and the sizes after it */
};
#define MENU_WIN	top
#define MENU_W		top_w
#define MENU_H		top_h
#define NMBARS		5
#include "../sxdesk/sxmenu.h"

/* moving around in the view: under it and right of it there is room for
 * the handles that change the paper's size, and to bring the corner out
 * from under the overview */
#define TB_H		0
#define PAN_CORNER	1
#define PAN_RIGHT	8
#define PAN_BELOW	(ov_on ? ov_h + 2 * OV_PAD + 8 : 8)
#include "../sxdesk/sxpan.h"

static int saving;			/* the list is there to save */
static int list_for;			/* what the list is there for: C_OPEN,
					 * C_SAVEAS, C_COPYTO or C_PASTEFROM */
#define PICK_ABOVE	(saving ? 58 : 0)
#define PICK_HINT	(saving ? "Type a name, or click one" : list_for == C_PASTEFROM ? \
			 "Double-click the picture to paste" : "Double-click a picture to open it")
#define PICK_NONE	"No pictures or folders here."
static char path[512];			/* the picture's file, or empty */
static char msg[120];			/* what the line at the bottom says */
static void draw_all(void);
static void draw_toolbar(void);
#include "../sxdesk/sxpick.h"
#include "../sxdesk/sxfield.h"

/* ---------- what is chosen ---------- */

enum {
	TL_FREE, TL_SEL, TL_ERASER, TL_FILL, TL_PICK, TL_ZOOM, TL_PENCIL, TL_BRUSH,
	TL_SPRAY, TL_TEXT, TL_LINE, TL_CURVE, TL_RECT, TL_POLY, TL_ELLIPSE, TL_ROUND, NTOOLS
};
static const char *const hint[NTOOLS] = {
	"Draw around a part of the picture to select it",
	"Drag over a part of the picture to select it",
	"Drag to erase. The right button only erases the first colour",
	"Click a place to fill it with the colour",
	"Click the picture to take a colour from it",
	"Click to zoom in there, right-click to zoom out",
	"Drag to draw a thin line",
	"Drag to paint with the brush",
	"Hold the button down to spray",
	"Click where the text begins, then type",
	"Drag to draw a line. Shift makes it straight",
	"Drag a line, then drag twice to bend it",
	"Drag to draw a box. Shift makes it a square",
	"Drag the first side, click each corner, double-click the last",
	"Drag to draw an ellipse. Shift makes it a circle",
	"Drag to draw a box with round corners",
};
static int tool = TL_PENCIL, tool_before = TL_PENCIL;
static int opt_clear;			/* selections and text: the second colour is
					 * see-through */
static int opt_erase = 1, opt_brush = 1, opt_spray, opt_line, opt_shape, opt_near;
static const int erase_size[4] = { 4, 6, 10, 16 };
static const int spray_size[3] = { 4, 8, 14 };

/* Windows 95's 28 colours */
#define NCOL	28
static uchar cols[NCOL][3] = {
	{ 0, 0, 0 }, { 128, 128, 128 }, { 128, 0, 0 }, { 128, 128, 0 }, { 0, 128, 0 },
	{ 0, 128, 128 }, { 0, 0, 128 }, { 128, 0, 128 }, { 128, 128, 64 }, { 0, 64, 64 },
	{ 0, 128, 255 }, { 0, 64, 128 }, { 64, 0, 255 }, { 128, 64, 0 },
	{ 255, 255, 255 }, { 192, 192, 192 }, { 255, 0, 0 }, { 255, 255, 0 }, { 0, 255, 0 },
	{ 0, 255, 255 }, { 0, 0, 255 }, { 255, 0, 255 }, { 255, 255, 128 }, { 0, 255, 128 },
	{ 128, 255, 255 }, { 128, 128, 255 }, { 255, 0, 128 }, { 255, 128, 64 }
};
static uchar fg[3] = { 0, 0, 0 }, bg[3] = { 255, 255, 255 };
#define COLS_X		44
#define CELL		17

/* ---------- the zoom ---------- */

static const struct { int n, d; } zooms[] = {
	{ 1, 8 }, { 1, 6 }, { 1, 5 }, { 1, 4 }, { 1, 3 }, { 1, 2 },
	{ 1, 1 }, { 2, 1 }, { 4, 1 }, { 8, 1 }
};
#define NZOOMS	((int)(sizeof(zooms) / sizeof(zooms[0])))
#define Z_100	6
static int zl = Z_100;			/* the zoom */
static int zn = 1, zd = 1;		/* screen pixels for each zd of the picture's */
#define ZOOM_WAIT	250		/* ms the wheel must rest before it is drawn */
static int zpend = -1, zpend_x, zpend_y;
static int grid, ov_off;

static long disp_w(void) { return ((long)P.w * zn + zd - 1) / zd; }
static long disp_h(void) { return ((long)P.h * zn + zd - 1) / zd; }
static int pan_ready(void) { return P.px && !listing; }
static void pan_shape(int *w, int *h) { *w = P.w; *h = P.h; }

/* a point of the view as one of the picture, and back: a pixel's first
 * column or row, and its middle */
static int pic_x(int x) { long v = (px + x) * zd; return v < 0 ? -1 - (int)((-v - 1) / zn) : v / zn; }
static int pic_y(int y) { long v = (py + y) * zd; return v < 0 ? -1 - (int)((-v - 1) / zn) : v / zn; }
static int fl(long v, int d) { return v < 0 ? -(int)((-v + d - 1) / d) : v / d; }
static int at_x(int x) { return fl((long)x * zn, zd) - px; }
static int at_y(int y) { return fl((long)y * zn, zd) - py; }
static int mid_x(int x) { return at_x(x) + (zn > 1 ? zn / 2 : 0); }
static int mid_y(int y) { return at_y(y) + (zn > 1 ? zn / 2 : 0); }

/* ---------- from the picture's colours to the screen's ---------- */

/* for each colour its 16 places in the 4 x 4 dither. The screen's own
 * colours stay as they are, greys come from the four greys. */
static uchar greys[256][16];
static uchar pures[16][16];
static uchar cube[65536];		/* 4096 others, made when they are needed */
static uchar made[4096];		/* what is among the 4096 colours that share them: */
#define OTHER		1		/* only such as look the same */
#define SOME		2		/* also a grey, or one of the screen's colours */
#define PAPER		3		/* also some that are to be white */
static uchar step_of[256];		/* 0..3 for 0, 128, 192, 255, else 64 */
static uchar pure_at[64];		/* three of those -> a colour, or 255 */

static void make_luts(void)
{
	int i, k;

	for (i = 0; i < 256; i++) {
		/* paper in a scan is seldom quite white: without this it
		 * would be speckled */
		int v = i >= 236 ? 255 : i <= 15 ? 0 : i;
		for (k = 0; k < 16; k++)
			greys[i][k] = grey_step(v, bayer4[k]);
		step_of[i] = i == 0 ? 0 : i == 128 ? 1 : i == 192 ? 2 : i == 255 ? 3 : 64;
	}
	memset(pure_at, 255, sizeof(pure_at));
	for (i = 0; i < 16; i++) {
		memset(pures[i], i, 16);
		pure_at[pal_step[i][0] << 4 | pal_step[i][1] << 2 | pal_step[i][2]] = i;
	}
	memset(cube, 0, 16);			/* nearly black, nearly white */
	memset(cube + 0xfff * 16, 15, 16);
	made[0] = made[0xfff] = OTHER;
}

/* the screen's colour near each nibble's 16 values, or none */
static int near_step(int n) { return n == 0 ? 0 : n == 8 ? 1 : n == 12 ? 2 : n == 15 ? 3 : 64; }

static const uchar *look_of(int r, int g, int b)
{
	uchar *m;
	int s = step_of[r] | step_of[g] | step_of[b], k;

	if (s < 64) {
		s = pure_at[step_of[r] << 4 | step_of[g] << 2 | step_of[b]];
		if (s != 255)
			return pures[s];
	}
	if (r == g && g == b)
		return greys[r];
	if (r >= 232 && g >= 232 && b >= 232)
		return pures[15];		/* paper again */
	k = (r & 0xf0) << 4 | (g & 0xf0) | b >> 4;
	m = cube + k * 16;
	if (!made[k]) {
		int hr = r >> 4, hg = g >> 4, hb = b >> 4;
		mix(hr * 17, hg * 17, hb * 17, m);
		s = near_step(hr) | near_step(hg) | near_step(hb);
		made[k] = hr >= 14 && hg >= 14 && hb >= 14 ? PAPER :
			(hr == hg && hg == hb) ||
			(s < 64 && pure_at[near_step(hr) << 4 | near_step(hg) << 2 |
					   near_step(hb)] != 255) ? SOME : OTHER;
	}
	return m;
}

/*
 * A view is 170,000 pixels and the laptop does 4 million instructions a
 * second, so what follows takes a pixel as one number, r | g << 8 |
 * b << 16 with anything above, and asks look_of() only when it must.
 */
static inline unsigned rd4(const uchar *p) { unsigned v; memcpy(&v, p, 4); return v; }

static inline __attribute__((always_inline)) const uchar *look_at(unsigned c, int upto)
{
	unsigned k = (c << 4 & 0xf00) | (c >> 8 & 0xf0) | (c >> 20 & 0xf);

	if (made[k] - 1u < (unsigned)upto)
		return cube + k * 16;
	return look_of(c & 255, c >> 8 & 255, c >> 16 & 255);
}

/* n pixels of s to screen colours; X, Y is the first one's place in the
 * dither */
static void conv(const uchar *s, uchar *o, int n, long X, long Y)
{
	int row = (Y & 3) * 4, x = X & 3;

	if (P.bpp == 1) {
		const uchar *g = greys[0] + row;
		for (; n > 0; n--, x = (x + 1) & 3)
			*o++ = g[*s++ * 16 + x];
		return;
	}
	while (n > 1) {
		unsigned c = rd4(s);
		if (n >= 8 && c == rd4(s + 3) && c == rd4(s + 6)) {
			/* a run of one colour, most of a drawing: four pixels at
			 * a time */
			const uchar *m = look_at(c, OTHER) + row;
			unsigned a, b, d, v = m[x] | m[(x + 1) & 3] << 8 |
				m[(x + 2) & 3] << 16 | (unsigned)m[(x + 3) & 3] << 24;
			c &= 0xffffff;
			a = c | c << 24;
			b = c >> 8 | c << 16;
			d = c >> 16 | c << 8;
			while (n >= 4 && rd4(s) == a && rd4(s + 4) == b && rd4(s + 8) == d) {
				memcpy(o, &v, 4);
				n -= 4;
				s += 12;
				o += 4;
			}
			if (n < 1)
				return;
			if ((rd4(s) ^ c) << 8 || n < 2)
				continue;
			*o++ = m[x];
		} else
			*o++ = look_at(c, OTHER)[row + x];
		x = (x + 1) & 3;
		s += 3;
		n--;
	}
	if (n > 0)
		*o = look_of(s[0], s[1], s[2])[row + x];
}

/* the same for a smaller view: each is the mean of four pixels, s[0],
 * s[off] and the two below them, from s[down] on; the next one is step
 * on. Four different ones may come out a little off, four equal ones
 * never. */
static void conv_mean(const uchar *s, int off, long down, int step, uchar *o, int n,
		      long X, long Y)
{
	int row = (Y & 3) * 4, x = X & 3;
	uchar *end = o + n;
	const uchar *flat = greys[0];
	unsigned last = 0, c, d, e, f;

	if (P.bpp == 1) {
		const uchar *g = greys[0] + row;
		for (; o < end; x = (x + 1) & 3, s += step)
			*o++ = g[(s[0] + s[off] + s[down] + s[down + off] + 2) / 4u * 16 + x];
		return;
	}
#define MEAN(at) \
	c = rd4(s); \
	d = rd4(s + off); \
	e = rd4(s + down); \
	f = rd4(s + down + off); \
	if (((c ^ d) | (c ^ e) | (c ^ f)) << 8) { \
		c = (c >> 2 & 0x3f3f3f) + (d >> 2 & 0x3f3f3f) + (e >> 2 & 0x3f3f3f) + \
			(f >> 2 & 0x3f3f3f) + 0x010101; \
		*o++ = look_at(c, SOME)[at]; \
	} else { \
		c <<= 8; \
		if (c != last) { \
			last = c; \
			flat = look_at(c >> 8, OTHER); \
		} \
		*o++ = flat[at]; \
	} \
	s += step

	for (; x && o < end; x = (x + 1) & 3) {
		MEAN(row + x);
	}
	while (end - o >= 4) {		/* each in its own place of the dither */
		MEAN(row);
		MEAN(row + 1);
		MEAN(row + 2);
		MEAN(row + 3);
	}
	for (; o < end; x++) {
		MEAN(row + x);
	}
#undef MEAN
}

/* the piece alone, for moving it: seen_row() for it */
static const uchar *piece_row(int y, int a, int b, uchar *tmp)
{
	int i, k, bpp = P.bpp;
	const uchar *s;

	/* zoomed out, a view pixel at its edge can begin beside it */
	y -= F.y;
	y = y < 0 ? 0 : y >= F.p.h ? F.p.h - 1 : y;
	if (!F.text) {
		s = F.p.px + (size_t)y * F.p.w * bpp;
		if (a >= F.x && b <= F.x + F.p.w)
			return s + (a - F.x) * bpp;
		for (i = a; i < b; i++) {
			k = i - F.x;
			k = k < 0 ? 0 : k >= F.p.w ? F.p.w - 1 : k;
			memcpy(tmp + (i - a) * bpp, s + k * bpp, bpp);
		}
		return tmp;
	}
	for (i = a; i < b; i++)
		for (k = 0; k < bpp; k++) {
			int x = i < F.x ? 0 : i >= F.x + F.p.w ? F.p.w - 1 : i - F.x;
			int m = F.mask[(size_t)y * F.p.w + x];
			int back = F.clear ? 255 : F.back[k];
			tmp[(i - a) * bpp + k] = back + (F.key[k] - back) * m / 255;
		}
	return tmp;
}

/* a row of the picture as the screen shows it: n pixels from place X, Y
 * of the zoomed picture on. rows gives the picture's rows. */
static void zoom_row(uchar *o, int n, long X, long Y,
		     const uchar *(*rows)(int y, int a, int b, uchar *tmp))
{
	static uchar *t1;
	static size_t cap;
	int bpp = P.bpp, sy, a, b, i, k;
	const uchar *s;
	size_t need;

	if (n <= 0)
		return;
	sy = Y * zd / zn;
	a = X * zd / zn;
	b = (X + n - 1) * zd / zn + zd;
	if (b > P.w && rows == seen_row)
		b = P.w;
	need = (size_t)(b - a + n + 8) * 3;
	if (need > cap) {
		free(t1);
		t1 = malloc(need);
		cap = t1 ? need : 0;
		if (!cap)
			return;
	}
	s = rows(sy, a, b, t1);
	if (zn == 1 && zd == 1) {
		conv(s, o, n, X, Y);
		return;
	}
	if (zn > 1) {			/* each pixel zn times */
		int row = (Y & 3) * 4, left = zn - X % zn;
		unsigned last = 0;
		const uchar *m = greys[0] + row;
		for (i = 0; i < n; s += bpp, left = zn) {
			if (bpp == 1)
				m = greys[*s] + row;
			else {
				unsigned c = n - i > 2 * zn ? rd4(s) << 8 :
					(unsigned)s[0] << 8 | s[1] << 16 | (unsigned)s[2] << 24;
				if (c != last) {
					last = c;
					m = look_at(c >> 8, OTHER) + row;
				}
			}
			if (left == zn && n - i >= zn) {	/* 2, 4 or 8 */
				if (zn == 2)
					memcpy(o + i, m + ((X + i) & 2), 2);
				else
					memcpy(o + i, m, 4);
				if (zn == 8)
					memcpy(o + i + 4, m, 4);
				i += zn;
			} else
				for (k = left; k > 0 && i < n; k--, i++)
					o[i] = m[(X + i) & 3];
		}
		if (grid && zn >= 4) {
			if ((Y + 1) % zn == 0)
				for (i = 0; i < n; i++)
					o[i] = (X + i) & 1 ? 8 : 7;
			else
				for (i = zn - 1 - X % zn; i < n; i += zn)
					o[i] = Y & 1 ? 8 : 7;
		}
		return;
	}
	/* smaller: the mean of four pixels of each zd x zd */
	{
		static uchar *t3;
		static size_t cap3;
		const uchar *s2;
		int h = zd / 2, w = b - a, end = rows == seen_row ? P.h : F.y + F.p.h;
		if (need > cap3) {
			free(t3);
			t3 = malloc(need);
			cap3 = t3 ? need : 0;
			if (!cap3)
				return;
		}
		s2 = sy + h < end ? rows(sy + h, a, b, t3) : s;
		/* those that have all four, with a pixel to spare */
		k = w > h + 2 ? (w - h - 2) / zd + 1 : 0;
		if (k > n)
			k = n;
		conv_mean(s, h * bpp, s2 - s, zd * bpp, o, k, X, Y);
		for (i = k; i < n; i++) {
			uchar four[16];
			int c = i * zd, d = c + h < w ? c + h : c;
			if (c >= w)
				c = d = w - 1;
			memcpy(four, s + c * bpp, bpp);
			memcpy(four + 3, s + d * bpp, bpp);
			memcpy(four + 6, s2 + c * bpp, bpp);
			memcpy(four + 9, s2 + d * bpp, bpp);
			conv_mean(four, 3, 6, 0, o + i, 1, X + i, Y);
		}
	}
}

/* the three handles that change the paper's size: right, below, corner */
#define HANDLE	5
static void handle_at(int i, int *x, int *y)
{
	long w = disp_w(), h = disp_h();

	*x = (int)((i == 1 ? w / 2 - HANDLE / 2 : w + 1) - px);
	*y = (int)((i == 0 ? h / 2 - HANDLE / 2 : h + 1) - py);
}

static void render(int x0, int y0, int x1, int y1)
{
	long dw = disp_w(), dh = disp_h();
	int y, xb = px + x1 > dw ? (int)(dw - px) : x1, i;

	if (xb < x0)
		xb = x0;
	for (y = y0; y < y1; y++) {
		uchar *o = fb + (size_t)y * vw;
		long Y = py + y;
		if (Y >= dh) {
			memset(o + x0, PAN_BG, x1 - x0);
			continue;
		}
		memset(o + xb, PAN_BG, x1 - xb);
		zoom_row(o + x0, xb - x0, px + x0, Y, seen_row);
	}
	for (i = 0; i < 3; i++) {
		int hx, hy, a, b;
		handle_at(i, &hx, &hy);
		a = hx > x0 ? hx : x0;
		b = hx + HANDLE < x1 ? hx + HANDLE : x1;
		for (y = hy > y0 ? hy : y0; y < hy + HANDLE && y < y1 && a < b; y++)
			memset(fb + (size_t)y * vw + a, 9, b - a);
	}
}

/* ---------- lines over the view ---------- */

static int sel_on;			/* a part is selected, still in the picture */
static int sel_x, sel_y, sel_w, sel_h;
static uchar *sel_mask;			/* for a free shape */

/* the text being typed; it is F while it is */
static int txt_on, txt_x, txt_y, txt_n, txt_cur;
static uchar txt[TEXT_MAX + 1];
static struct pt txt_at[TEXT_MAX + 2];
static int txt_line;			/* how high a line is */
static int txt_font, txt_size = 24, txt_bold, txt_italic;

/* the rectangle the dashed line goes around */
static int ants_rect(int *x, int *y, int *w, int *h)
{
	if (F.on) {
		*x = F.x;
		*y = F.y;
		*w = F.p.w;
		*h = F.p.h;
		return 1;
	}
	*x = sel_x;
	*y = sel_y;
	*w = sel_w;
	*h = sel_h;
	return sel_on;
}

/* a line one pixel wide over the view, or what is under it again */
static void strip(int x, int y, int n, int down, int dash, int hide)
{
	uchar b[256];
	int i, k, end = down ? vh : vw, *a = down ? &y : &x, c = down ? x : y;

	if (c < 0 || c >= (down ? vw : vh))
		return;
	if (*a < 0) {
		n += *a;
		*a = 0;
	}
	if (*a + n > end)
		n = end - *a;
	/* not over the overview */
	if (ov_on && (down ? x >= ov_x : y >= ov_y) && *a + n > (down ? ov_y : ov_x))
		n = (down ? ov_y : ov_x) - *a;
	for (; n > 0; n -= k, *a += k) {
		k = n < (int)sizeof(b) ? n : (int)sizeof(b);
		for (i = 0; i < k; i++) {
			int xx = down ? x : x + i, yy = down ? y + i : y;
			b[i] = hide ? fb[(size_t)yy * vw + xx] :
				dash && !((px + xx + py + yy) & 4) ? 15 : 0;
		}
		GrArea(win, gc, x, y, down ? 1 : k, down ? k : 1, b, MWPF_PALETTE);
	}
}

static void ants(int hide)
{
	int x, y, w, h, x1, y1;

	if (!fb || !pan_ready() || !ants_rect(&x, &y, &w, &h))
		return;
	x1 = at_x(x + w);
	y1 = at_y(y + h);
	x = at_x(x);
	y = at_y(y);
	if (x1 <= x) x1 = x + 1;
	if (y1 <= y) y1 = y + 1;
	strip(x, y, x1 - x, 0, 1, hide);
	strip(x, y1 - 1, x1 - x, 0, 1, hide);
	strip(x, y, y1 - y, 1, 1, hide);
	strip(x1 - 1, y, y1 - y, 1, 1, hide);
	if (txt_on) {			/* the cursor */
		struct pt *p = &txt_at[txt_cur];
		x = at_x(F.x + p->x);
		y = at_y(F.y + p->y);
		y1 = at_y(F.y + p->y + txt_line);
		strip(x, y, y1 - y, 1, 0, hide);
		strip(x + 1, y, y1 - y, 1, 0, hide);
	}
}

/* what is drawn with XOR while the button is down */
enum { R_NONE, R_LINE, R_BOX, R_ELLIPSE, R_CURVE, R_POLY, R_PATH };
static int rub, rub_on;
static struct pt *pts;			/* its points, in the picture */
static int npts, pts_cap;

static int pts_add(int x, int y)
{
	if (npts == pts_cap) {
		int n = pts_cap ? pts_cap * 2 : 64;
		struct pt *p = realloc(pts, n * sizeof(*p));
		if (!p)
			return 0;
		pts = p;
		pts_cap = n;
	}
	pts[npts].x = x;
	pts[npts++].y = y;
	return 1;
}

static void rub_line(struct pt a, struct pt b)
{
	int x0 = mid_x(a.x), y0 = mid_y(a.y), x1 = mid_x(b.x), y1 = mid_y(b.y);

	GrLine(win, gc, x0, y0, x1, y1);
}

static void rub_draw(void)
{
	int i;

	GrSetGCMode(gc, GR_MODE_XOR);
	GrSetGCForeground(gc, C_WHITE);
	switch (rub) {
	case R_LINE:
		rub_line(pts[0], pts[1]);
		break;
	case R_BOX: case R_ELLIPSE: {
		int x0 = mid_x(pts[0].x < pts[1].x ? pts[0].x : pts[1].x);
		int x1 = mid_x(pts[0].x < pts[1].x ? pts[1].x : pts[0].x);
		int y0 = mid_y(pts[0].y < pts[1].y ? pts[0].y : pts[1].y);
		int y1 = mid_y(pts[0].y < pts[1].y ? pts[1].y : pts[0].y);
		if (rub == R_BOX)
			GrRect(win, gc, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
		else
			GrEllipse(win, gc, (x0 + x1) / 2, (y0 + y1) / 2,
				  (x1 - x0) / 2, (y1 - y0) / 2);
		break;
	}
	case R_CURVE: {
		struct pt a = pts[0], b;
		for (i = 1; i <= 24; i++, a = b) {
			double t = i / 24.0, u = 1 - t;
			double k0 = u * u * u, k1 = 3 * u * u * t, k2 = 3 * u * t * t, k3 = t * t * t;
			b.x = (int)(k0 * pts[0].x + k1 * pts[1].x + k2 * pts[2].x + k3 * pts[3].x + 0.5);
			b.y = (int)(k0 * pts[0].y + k1 * pts[1].y + k2 * pts[2].y + k3 * pts[3].y + 0.5);
			rub_line(a, b);
		}
		break;
	}
	case R_POLY: case R_PATH:
		for (i = 0; i + 1 < npts; i++)
			rub_line(pts[i], pts[i + 1]);
		break;
	}
	GrSetGCMode(gc, GR_MODE_COPY);
}

static void rub_show(int on)
{
	if (rub && on != rub_on) {
		rub_draw();
		rub_on = on;
	}
}

static void rub_end(void)
{
	rub_show(0);
	rub = R_NONE;
}

/* ---------- showing the view ---------- */

/* a part of the view again, and what is drawn over it */
static void show_over(int x0, int y0, int x1, int y1)
{
	show(x0, y0, x1, y1);
	ants(0);
	if (rub_on) {
		/* the line was drawn over what is gone now, or not: all of it */
		show(0, 0, vw, vh);
		ants(0);
		rub_draw();
	}
}

/* this part of the picture is different now */
static void refresh(int x0, int y0, int x1, int y1)
{
	int a, b, c, d;

	if (!fb || !pan_ready())
		return;
	a = at_x(x0);
	b = at_y(y0);
	c = at_x(x1 + zd - 1);
	d = at_y(y1 + zd - 1);
	if (a < 0) a = 0;
	if (b < 0) b = 0;
	if (c > vw) c = vw;
	if (d > vh) d = vh;
	if (a >= c || b >= d)
		return;
	render(a, b, c, d);
	show_pic(a, b, c, d);
}

/* what the tools changed since the last time */
static void show_dirty(void)
{
	int tx, ty, x0 = dx0, y0 = dy0, x1 = dx1, y1 = dy1;
	int small = (long)(dx1 - dx0) * (dy1 - dy0) <= 2500;

	if (dx0 >= dx1)
		return;
	if (small)
		refresh(x0, y0, x1, y1);
	for (ty = y0 >> TSH; ty <= (y1 - 1) >> TSH; ty++) {
		int from_x = -1;
		for (tx = x0 >> TSH; tx <= ((x1 - 1) >> TSH) + 1; tx++) {
			int d = tx <= (x1 - 1) >> TSH && tflag[ty * tiles_x + tx] & T_DIRTY;
			if (d) {
				tflag[ty * tiles_x + tx] &= ~T_DIRTY;
				if (from_x < 0)
					from_x = tx;
			} else if (from_x >= 0) {
				int a = from_x << TSH, b = tx << TSH;
				int c = ty << TSH, e = c + TILE;
				if (!small)
					refresh(a > x0 ? a : x0, c > y0 ? c : y0,
						b < x1 ? b : x1, e < y1 ? e : y1);
				from_x = -1;
			}
		}
	}
	dx0 = dy0 = 1 << 30;
	dx1 = dy1 = -1;
	ants(0);
}

static void forget_dirty(void)
{
	int i;

	for (i = 0; i < tiles_x * tiles_y; i++)
		tflag[i] &= ~T_DIRTY;
	dx0 = dy0 = 1 << 30;
	dx1 = dy1 = -1;
}

/* all of the view: a new zoom, size or picture. It is shown in bands, as
 * it is made. */
static void view_all(void)
{
	int y;

	if (!fb || !P.px)
		return;
	ov_layout();
	if (ov_off)
		ov_on = 0;
	clamp_pan();
	forget_dirty();
	if (listing)
		return;
	for (y = 0; y < vh; y += JUMP_ROWS) {
		int y1 = y + JUMP_ROWS < vh ? y + JUMP_ROWS : vh;
		render(0, y, vw, y1);
		show_pic(0, y, vw, y1);
		GrFlush();
	}
	show(ov_on ? ov_x : 0, ov_on ? ov_y : 0, ov_on ? vw : 0, ov_on ? vh : 0);
	ants(0);
	rub_on = 0;
	rub_show(1);
}

static void go_to(long x, long y)
{
	int on = rub_on;

	rub_show(0);
	pan_to(x, y);
	ants(0);
	rub_show(on);
}

/* ---------- the rest of the window ---------- */

static void at(GR_WINDOW_ID w) { win = w; }

/* a colour as the screen can show it, in a small box */
static void patch(int x, int y, int w, int h, const uchar *c)
{
	uchar b[34 * 34];
	const uchar *m = look_of(c[0], c[1], c[2]);
	int i, k;

	for (k = 0; k < h; k++)
		for (i = 0; i < w; i++)
			b[k * w + i] = m[(k & 3) * 4 + (i & 3)];
	GrArea(win, gc, x, y, w, h, b, MWPF_PALETTE);
}

static void draw_tool(int i)
{
	static const char *const names = ".kwgsyrmbncto";
	static const uchar col[13] = { 7, 0, 15, 8, 7, 14, 12, 4, 9, 1, 11, 3, 6 };
	uchar b[256];
	int x = 3 + (i & 1) * TOOL_SZ, y = MBAR_H + 4 + (i >> 1) * TOOL_H, k;
	int down = i == tool;

	for (k = 0; k < 256; k++) {
		b[k] = col[strchr(names, tool_art[i][k >> 4][k & 15]) - names];
		if (down && b[k] == 7 && ((k >> 4) + k) & 1)
			b[k] = 15;
	}
	fill(C_FACE, x, y, TOOL_SZ, TOOL_H);
	box3d(x, y, TOOL_SZ, TOOL_H, down ? C_BLACK : C_WHITE, down ? C_WHITE : C_BLACK);
	box3d(x + 1, y + 1, TOOL_SZ - 2, TOOL_H - 2, down ? C_DKGRAY : C_FACE,
	      down ? C_FACE : C_DKGRAY);
	GrArea(win, gc, x + 5 + down, y + 4 + down, 16, 16, b, MWPF_PALETTE);
}

/* the box under the tools: how wide, which shape, ... Each tool's has n
 * rows of c columns, and the number that is chosen */
static int *opt_of(int *n, int *c)
{
	*c = 1;
	switch (tool) {
	case TL_FREE: case TL_SEL: case TL_TEXT:	*n = 2; return &opt_clear;
	case TL_ERASER:		*n = 4; return &opt_erase;
	case TL_FILL:		*n = 2; return &opt_near;
	case TL_BRUSH:		*n = 4; *c = 3; return &opt_brush;
	case TL_SPRAY:		*n = 3; return &opt_spray;
	case TL_LINE: case TL_CURVE:	*n = 5; return &opt_line;
	case TL_RECT: case TL_POLY: case TL_ELLIPSE: case TL_ROUND:
				*n = 3; return &opt_shape;
	case TL_ZOOM:		*n = 4; return &zl;
	}
	*n = 0;
	return NULL;
}
#define BRUSH_SIZE(i)	(8 - (i) % 3 * 3)	/* 8, 5, 2 */

static void draw_opts(void)
{
	static const char *const zname[4] = { "100%", "200%", "400%", "800%" };
	static const char *const sname[3] = { "Small", "Medium", "Large" };
	int n, c, *v = opt_of(&n, &c), i, k, now = v ? *v : 0;
	int w = (OPT_W - 4) / c, h;

	fill(C_FACE, OPT_X, OPT_Y, OPT_W, OPT_H);
	box3d(OPT_X, OPT_Y, OPT_W, OPT_H, C_DKGRAY, C_WHITE);
	if (!n)
		return;
	h = (OPT_H - 4) / n;
	if (n == 2)
		h = 22;
	if (tool == TL_ZOOM)
		now -= Z_100;
	for (i = 0; i < n * c; i++) {
		int x = OPT_X + 2 + i % c * w, y = OPT_Y + 2 + i / c * h, on = i == now;
		GR_COLOR col = on ? C_SELTEXT : C_BLACK;
		const char *s = NULL;
		if (on)
			fill(C_SEL, x, y, w, h);
		if (tool == TL_ERASER) {
			k = erase_size[i];
			fill(col, x + (w - k) / 2, y + (h - k) / 2, k, k);
		} else if (tool == TL_BRUSH) {
			int s8 = BRUSH_SIZE(i), cx = x + w / 2, cy = y + h / 2 - s8 / 2;
			for (k = 0; k < s8; k++) {
				int in = i / 3 == 0 && s8 > 2 && (k == 0 || k == s8 - 1) ? s8 / 4 + 1 : 0;
				if (i / 3 == 0 && s8 == 8 && (k == 1 || k == 6))
					in = 1;
				if (i / 3 < 2)
					fill(col, cx - s8 / 2 + in, cy + k, s8 - 2 * in, 1);
				else
					fill(col, cx - s8 / 2 + (i / 3 == 2 ? s8 - 1 - k : k),
					     cy + k, 1, 1);
			}
		} else if (tool == TL_LINE || tool == TL_CURVE) {
			fill(col, x + 5, y + (h - i - 1) / 2, w - 10, i + 1);
		} else if (n == 3 && tool != TL_SPRAY) {
			if (i != 0)
				fill(on ? C_FACE : C_DKGRAY, x + 7, y + 5, w - 14, h - 10);
			if (i != 2)
				box3d(x + 7, y + 5, w - 14, h - 10, col, col);
		} else {
			s = tool == TL_ZOOM ? zname[i] : tool == TL_SPRAY ? sname[i] :
				tool == TL_FILL ? (i ? "Near" : "Exact") : i ? "Clear" : "Solid";
			text(col, x + (w - text_width(s)) / 2, y + (h - font_h) / 2, s);
		}
	}
}

static void draw_tools(void)
{
	int i;

	at(top);
	fill(C_FACE, 0, MBAR_H, TOOLS_W, COL_Y - MBAR_H);
	for (i = 0; i < NTOOLS; i++)
		draw_tool(i);
	draw_opts();
	at(view);
}

/* the two colours that draw, the 28 to choose from, and for text its font */
#define TXT_X		(COLS_X + 14 * CELL + 10)
static const struct { int x, w; } txt_btn[4] = { { 0, 84 }, { 88, 40 }, { 132, 22 }, { 156, 22 } };

static void draw_txt_btn(int i)
{
	int x = TXT_X + txt_btn[i].x, w = txt_btn[i].w, y = COL_Y + 10, down;
	char b[20];

	down = i == 2 ? txt_bold : i == 3 ? txt_italic : 0;
	if (i == 0)
		snprintf(b, sizeof(b), "%s", font_name[txt_font]);
	else if (i == 1)
		snprintf(b, sizeof(b), "%d", txt_size);
	else
		strcpy(b, i == 2 ? "B" : "I");
	fill(down ? C_WHITE : C_FACE, x, y, w, 21);
	box3d(x, y, w, 21, down ? C_BLACK : C_WHITE, down ? C_WHITE : C_BLACK);
	box3d(x + 1, y + 1, w - 2, 19, down ? C_DKGRAY : C_FACE, down ? C_FACE : C_DKGRAY);
	text(C_BLACK, i < 2 ? x + 6 : x + (w - text_width(b)) / 2 + down,
	     y + (21 - font_h) / 2 + down, b);
	if (i < 2) {			/* there is a list behind it */
		int k;
		for (k = 0; k < 4; k++)
			fill(C_BLACK, x + w - 13 + k, y + 9 + k, 7 - 2 * k, 1);
	}
}

static void draw_colours(void)
{
	int i;

	at(top);
	fill(C_FACE, 0, COL_Y, top_w, COL_H);
	box3d(4, COL_Y + 4, 34, 34, C_DKGRAY, C_WHITE);
	fill(C_WHITE, 5, COL_Y + 5, 32, 32);
	box3d(17, COL_Y + 17, 17, 17, C_BLACK, C_BLACK);
	patch(18, COL_Y + 18, 15, 15, bg);
	box3d(8, COL_Y + 8, 17, 17, C_BLACK, C_BLACK);
	patch(9, COL_Y + 9, 15, 15, fg);
	for (i = 0; i < NCOL; i++) {
		int x = COLS_X + i % 14 * CELL, y = COL_Y + 4 + i / 14 * CELL;
		box3d(x, y, CELL, CELL, C_DKGRAY, C_WHITE);
		box3d(x + 1, y + 1, CELL - 2, CELL - 2, C_BLACK, C_FACE);
		patch(x + 2, y + 2, CELL - 4, CELL - 4, cols[i]);
	}
	if (tool == TL_TEXT)
		for (i = 0; i < 4; i++)
			draw_txt_btn(i);
	at(view);
}

/* the line at the bottom: a message or what the tool does, where the
 * pointer is, and the size of what is drawn or of the picture */
static char st_pos[24], st_size[32];
#define ST_POS		(top_w - 186)
#define ST_SIZE		(top_w - 110)

static void stat_box(int x, int w, const char *s)
{
	int y = top_h - STAT_H;
	char b[120];

	fill(C_FACE, x + 1, y + 2, w - 2, STAT_H - 4);
	box3d(x, y + 1, w, STAT_H - 2, C_DKGRAY, C_WHITE);
	snprintf(b, sizeof(b), "%s", s);
	while (b[0] && text_width(b) > w - 8)
		b[strlen(b) - 1] = 0;
	text(C_BLACK, x + 4, y + (STAT_H - font_h) / 2, b);
}

static void draw_pos(void)
{
	at(top);
	stat_box(ST_POS, ST_SIZE - ST_POS - 3, st_pos);
	at(view);
}

static void draw_size(void)
{
	char b[48];

	if (st_size[0])
		snprintf(b, sizeof(b), "%s", st_size);
	else if (zl == Z_100)
		snprintf(b, sizeof(b), "%d x %d", P.w, P.h);
	else
		snprintf(b, sizeof(b), "%d x %d  %d%%", P.w, P.h, 100 * zn / zd);
	at(top);
	stat_box(ST_SIZE, top_w - ST_SIZE - 3, b);
	at(view);
}

static void draw_hint(void)
{
	at(top);
	stat_box(3, ST_POS - 6, msg[0] ? msg : listing ? "" : hint[tool]);
	at(view);
}

static void draw_status(void)
{
	at(top);
	fill(C_FACE, 0, top_h - STAT_H, top_w, STAT_H);
	at(view);
	draw_hint();
	draw_pos();
	draw_size();
}

static void draw_toolbar(void) { draw_hint(); }	/* for sxpick.h */

static void say(const char *s)
{
	snprintf(msg, sizeof(msg), "%s", s);
	draw_hint();
	GrFlush();
}

/* the size of what is being drawn, and the pointer's place */
static void show_size(int w, int h)
{
	char b[32];

	b[0] = 0;
	if (w)
		snprintf(b, sizeof(b), "%d x %d", w, h);
	if (strcmp(b, st_size)) {
		strcpy(st_size, b);
		draw_size();
	}
}

static void show_pos(int x, int y)
{
	char b[24];

	b[0] = 0;
	if (x >= 0 && y >= 0 && x < P.w && y < P.h)
		snprintf(b, sizeof(b), "%d, %d", x, y);
	if (strcmp(b, st_pos)) {
		strcpy(st_pos, b);
		draw_pos();
	}
}

static void draw_frame(void)
{
	at(top);
	mbar_draw();
	fill(C_FACE, TOOLS_W, MBAR_H, top_w - TOOLS_W, 1);
	box3d(TOOLS_W, MBAR_H, win_w + 2, win_h + 2, C_DKGRAY, C_WHITE);
	fill(C_FACE, TOOLS_W + win_w + 2, MBAR_H, top_w - TOOLS_W - win_w - 2, win_h + 2);
	at(view);
}

static void draw_save(void);		/* the name's bar above the list */

static void draw_view(void)
{
	if (listing) {
		if (saving)
			draw_save();
		draw_list();
	} else {
		view_all();
	}
}

/* what was uncovered of the window around the view. A menu that closes
 * leaves a line of it, or a piece of the tools: all of it again took half
 * a second. */
static void draw_around(int x0, int y0, int x1, int y1)
{
	int i, y;

	if (x0 < TOOLS_W && y0 < COL_Y && y1 > MBAR_H) {
		at(top);
		y = y0 > MBAR_H ? y0 : MBAR_H;
		fill(C_FACE, x0, y, (x1 < TOOLS_W ? x1 : TOOLS_W) - x0,
		     (y1 < COL_Y ? y1 : COL_Y) - y);
		for (i = 0; i < NTOOLS; i++) {
			y = MBAR_H + 4 + (i >> 1) * TOOL_H;
			if (y0 < y + TOOL_H && y1 > y)
				draw_tool(i);
		}
		if (y0 < OPT_Y + OPT_H && y1 > OPT_Y)
			draw_opts();
		at(view);
	}
	if (x1 > TOOLS_W && y0 < COL_Y && y1 > MBAR_H)
		draw_frame();
	else if (y0 < MBAR_H) {
		at(top);
		mbar_draw();
		at(view);
	}
	if (y0 < COL_Y + COL_H && y1 > COL_Y)
		draw_colours();
	if (y1 > COL_Y + COL_H)
		draw_status();
}

static void draw_all(void)
{
	draw_frame();
	draw_tools();
	draw_colours();
	draw_status();
	draw_view();
}

static int was_changed = -1;

static void set_title(void)
{
	char t[340];
	const char *b = strrchr(path, '/');

	was_changed = changed;
	snprintf(t, sizeof(t), "Paint - %s%s", b ? b + 1 : path[0] ? path : "new picture",
		 changed ? " (changed)" : "");
	GrSetWindowTitle(top, t);
}

/* after each command and stroke */
static void settle(void)
{
	show_dirty();
	if (undo_lost) {
		undo_lost = 0;
		say("There wasn't enough memory to keep that for Undo.");
	}
	if (changed != was_changed)
		set_title();
}

/* the window has a new size */
static void layout(void)
{
	win_w = top_w - TOOLS_W - 5;
	win_h = COL_Y - MBAR_H - 3;
	if (win_w < 20) win_w = 20;
	if (win_h < 20) win_h = 20;
	pan_size(win_w, win_h);
}

/* the picture has a new size, or is another one */
static void new_size(void)
{
	draw_size();
	view_all();
}

/* ---------- dialogs ---------- */

/*
 * A dialog is a list of controls: L a text, F a text box, S a slider, T a
 * check box, R a radio button (chosen when *val is a), P a sample of the
 * colour being mixed, B a button that ends it with code a. Enter is the
 * first button, Esc is code 0. One is open at a time, and the rest of the
 * window waits for it.
 */
struct ctl {
	char t;
	short x, y, w;
	const char *label;
	int *val, a, b;
	struct field *f;
};
#define MAXCTL	16
static struct ctl ct[MAXCTL];
static int nct, d_w, d_h, d_focus, d_slide = -1;
static char d_title[40], d_text[3][120];
static void (*d_done)(int code);
static void (*d_change)(struct ctl *c);	/* a slider or a text box */

static struct ctl *ctl(int t, int x, int y, int w, const char *label, int *val, int a, int b)
{
	struct ctl *c = &ct[nct < MAXCTL - 1 ? nct++ : nct];

	memset(c, 0, sizeof(*c));
	c->t = t;
	c->x = x;
	c->y = y;
	c->w = w;
	c->label = label;
	c->val = val;
	c->a = a;
	c->b = b;
	return c;
}

static void ctl_paint(const struct ctl *c, int focus)
{
	int x = c->x, y = c->y, k;

	switch (c->t) {
	case 'L':
		text(C_BLACK, x, y, c->label);
		break;
	case 'F':
		box3d(x, y, c->w, 20, C_DKGRAY, C_WHITE);
		box3d(x + 1, y + 1, c->w - 2, 18, C_BLACK, C_FACE);
		field_draw(c->f, win, x + 2, y + 2, c->w - 4, 16, focus);
		break;
	case 'S':
		fill(C_FACE, x, y, c->w + 40, 20);
		box3d(x, y + 8, c->w, 4, C_DKGRAY, C_WHITE);
		k = x + (int)((long)(*c->val - c->a) * (c->w - 11) / (c->b - c->a));
		fill(C_FACE, k, y, 11, 20);
		box3d(k, y, 11, 20, C_WHITE, C_BLACK);
		box3d(k + 1, y + 1, 9, 18, C_FACE, C_DKGRAY);
		{
			char b[12];
			snprintf(b, sizeof(b), "%d", *c->val);
			text(C_BLACK, x + c->w + 8, y + 3, b);
		}
		break;
	case 'T':
		fill(C_WHITE, x, y, 13, 13);
		box3d(x, y, 13, 13, C_DKGRAY, C_WHITE);
		box3d(x + 1, y + 1, 11, 11, C_BLACK, C_FACE);
		if (*c->val)
			for (k = 0; k < 7; k++)
				line(C_BLACK, x + 3 + k, y + (k < 2 ? 5 + k : 9 - k) + 0,
				     x + 3 + k, y + (k < 2 ? 7 + k : 11 - k));
		text(C_BLACK, x + 19, y, c->label);
		break;
	case 'R':
		fill(C_FACE, x, y, 13, 13);
		GrSetGCForeground(gc, C_WHITE);
		GrFillEllipse(win, gc, x + 6, y + 6, 6, 6);
		GrSetGCForeground(gc, C_DKGRAY);
		GrEllipse(win, gc, x + 6, y + 6, 6, 6);
		if (*c->val == c->a) {
			GrSetGCForeground(gc, C_BLACK);
			GrFillEllipse(win, gc, x + 6, y + 6, 2, 2);
		}
		text(C_BLACK, x + 19, y, c->label);
		break;
	case 'P': {
		uchar col[3] = { ct[c->a].val[0], ct[c->a + 1].val[0], ct[c->a + 2].val[0] };
		box3d(x, y, 34, 34, C_DKGRAY, C_WHITE);
		patch(x + 1, y + 1, 32, 32, col);
		break;
	}
	case 'B':
		fill(C_FACE, x, y, c->w, 23);
		box3d(x, y, c->w, 23, C_WHITE, C_BLACK);
		box3d(x + 1, y + 1, c->w - 2, 21, C_FACE, C_DKGRAY);
		text(C_BLACK, x + (c->w - text_width(c->label)) / 2, y + (23 - font_h) / 2,
		     c->label);
		break;
	}
}

static void ctl_draw(int i)
{
	ctl_paint(&ct[i], d_focus == i);
}

static int ctl_hit(const struct ctl *c, int x, int y)
{
	int h = c->t == 'B' ? 23 : c->t == 'T' || c->t == 'R' ? 15 : 20;
	int w = c->t == 'T' || c->t == 'R' ? 19 + text_width(c->label) : c->w;

	return x >= c->x && x < c->x + w && y >= c->y && y < c->y + h;
}

static void dlg_draw(void)
{
	int i;

	at(dlg);
	fill(C_FACE, 0, 0, d_w, d_h);
	box3d(0, 0, d_w, d_h, C_WHITE, C_BLACK);
	box3d(1, 1, d_w - 2, d_h - 2, C_FACE, C_DKGRAY);
	fill(C_CAP, 3, 3, d_w - 6, 18);
	text(C_CAPTEXT, 8, 3 + (18 - font_h) / 2, d_title);
	for (i = 0; i < nct; i++)
		ctl_draw(i);
	at(view);
}

static void dlg_start(const char *title)
{
	nct = 0;
	d_change = NULL;
	snprintf(d_title, sizeof(d_title), "%s", title);
}

static void dlg_open(int w, int h, void (*done)(int code))
{
	int i;

	m_close();
	d_w = w;
	d_h = h;
	d_done = done;
	d_focus = -1;
	d_slide = -1;
	for (i = 0; i < nct && d_focus < 0; i++)
		if (ct[i].t == 'F')
			d_focus = i;
	i = (top_h - h) / 3;
	dlg = GrNewWindow(top, (top_w - w) / 2, i < 0 ? 0 : i, w, h, 0, C_FACE, 0);
	GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_MOTION);
	GrMapWindow(dlg);
	GrRaiseWindow(dlg);
}

static void dlg_end(int code)
{
	void (*done)(int) = d_done;

	if (!dlg)
		return;
	GrDestroyWindow(dlg);
	dlg = 0;
	if (done)
		done(code);
}

static void ctl_changed(int i)
{
	at(dlg);
	ctl_draw(i);
	at(view);
	if (d_change)
		d_change(&ct[i]);
}

static void slide(int x)
{
	struct ctl *c = &ct[d_slide];
	int v = c->a + (int)(((long)(x - c->x - 5) * (c->b - c->a) + (c->w - 11) / 2) / (c->w - 11));

	if (v < c->a) v = c->a;
	if (v > c->b) v = c->b;
	if (c->a < 0 && abs(v) < 4)
		v = 0;			/* the middle is easy to find */
	if (v != *c->val) {
		*c->val = v;
		ctl_changed(d_slide);
	}
}

static void dlg_press(int x, int y)
{
	int i, k;

	for (i = 0; i < nct; i++) {
		struct ctl *c = &ct[i];
		if (!ctl_hit(c, x, y))
			continue;
		switch (c->t) {
		case 'B':
			dlg_end(c->a);
			return;
		case 'F':
			k = d_focus;
			d_focus = i;
			if (k >= 0)
				ct[k].f->sel = 0;
			field_click(c->f, x - c->x - 2);
			at(dlg);
			if (k >= 0)
				ctl_draw(k);
			ctl_draw(i);
			at(view);
			return;
		case 'T':
			*c->val = !*c->val;
			ctl_changed(i);
			return;
		case 'R':
			*c->val = c->a;
			at(dlg);
			for (k = 0; k < nct; k++)
				if (ct[k].t == 'R' && ct[k].val == c->val)
					ctl_draw(k);
			at(view);
			if (d_change)
				d_change(c);
			return;
		case 'S':
			d_slide = i;
			slide(x);
			return;
		}
	}
}

static void dlg_key(int ch)
{
	int i, k;

	if (ch == MWKEY_ESCAPE || ch == 27) {
		dlg_end(0);
		return;
	}
	if (ch == MWKEY_ENTER || ch == '\r' || ch == '\n') {
		for (i = 0; i < nct; i++)
			if (ct[i].t == 'B') {
				dlg_end(ct[i].a);
				return;
			}
		return;
	}
	if (d_focus < 0)
		return;
	if (ch == MWKEY_TAB || ch == '\t') {
		k = d_focus;
		do
			d_focus = (d_focus + 1) % nct;
		while (ct[d_focus].t != 'F');
		ct[k].f->sel = 0;
		field_init(ct[d_focus].f, ct[d_focus].f->s, ct[d_focus].f->max, 1);
		at(dlg);
		ctl_draw(k);
		ctl_draw(d_focus);
		at(view);
		return;
	}
	if (field_key(ct[d_focus].f, ch, "^0123456789"))	/* all numbers */
		ctl_changed(d_focus);
}

/* a message with one to three buttons; a text of up to three lines */
static void ask(const char *title, const char *s, const char *b1, const char *b2,
		const char *b3, void (*done)(int code))
{
	const char *b[3] = { b1, b2, b3 };
	int n = 0, i, w = 200, y = 34, x, bw[3], all = 0;

	dlg_start(title);
	while (*s && n < 3) {
		int k = 0, cut = 0;
		for (;; k++) {		/* as many words as fit in a line */
			if (!s[k] || s[k] == ' ' || s[k] == '\n') {
				memcpy(d_text[n], s, k);
				d_text[n][k] = 0;
				if (cut && text_width(d_text[n]) > 380)
					break;
				cut = k;
				if (!s[k] || s[k] == '\n')
					break;
			}
			if (k == (int)sizeof(d_text[0]) - 2) {
				cut = cut ? cut : k;
				break;
			}
		}
		d_text[n][cut] = 0;
		if (text_width(d_text[n]) + 40 > w)
			w = text_width(d_text[n]) + 40;
		ctl('L', 20, y, 0, d_text[n], NULL, 0, 0);
		y += font_h + 3;
		n++;
		s += cut;
		while (*s == ' ' || *s == '\n')
			s++;
	}
	for (i = 0; i < 3; i++) {
		bw[i] = b[i] ? text_width(b[i]) + 24 : 0;
		if (b[i] && bw[i] < 72)
			bw[i] = 72;
		all += bw[i] ? bw[i] + 8 : 0;
	}
	all -= 8;
	if (all + 32 > w)
		w = all + 32;
	x = (w - all) / 2;
	for (i = 0; i < 3; i++)
		if (b[i]) {
			ctl('B', x, y + 12, bw[i], b[i], NULL, strcmp(b[i], "Cancel") ? i + 1 : 0, 0);
			x += bw[i] + 8;
		}
	dlg_open(w, y + 48, done);
}

static void tell_user(const char *s)
{
	ask("Paint", s, "OK", NULL, NULL, NULL);
}

#define NO_MEMORY	"There isn't enough memory for that. A smaller picture needs less, and " \
			"so does a grey one (Image > Make Grey)."

/* ---------- selections and text ---------- */

static void sel_none(void)
{
	if (sel_on)
		ants(1);
	sel_on = 0;
	free(sel_mask);
	sel_mask = NULL;
	show_size(0, 0);
}

/* the text as it is now, floating above the picture */
static void txt_make(void)
{
	int ox = F.x, oy = F.y, ow = F.on ? F.p.w : 0, oh = F.p.h, w, h, line;
	uchar *m;

	m = text_mask(txt, txt_n, txt_font, txt_size, txt_bold, txt_italic,
		      &w, &h, txt_at, &line);
	if (!m) {
		if (txt_n)
			txt_n--;	/* no room for the last letter */
		if (txt_cur > txt_n)
			txt_cur = txt_n;
		say("That is too much text for the memory, or its letters are missing.");
		return;
	}
	ants(1);
	free(F.mask);
	F.on = F.text = 1;
	F.clear = opt_clear;
	memcpy(F.key, fg, 3);
	memcpy(F.back, bg, 3);
	F.mask = m;
	F.p.w = w;
	F.p.h = h;
	F.x = txt_x;
	F.y = txt_y;
	txt_line = line;
	if (ow)
		refresh(ox, oy, ox + ow, oy + oh);
	refresh(F.x, F.y, F.x + w, F.y + h);
	ants(0);
}

static void ready_colour(const uchar *c);

/* a new text, still empty, its corner at x,y of the picture */
static int txt_start(int x, int y)
{
	ready_colour(fg);
	if (!opt_clear)
		ready_colour(bg);
	txt_on = 1;
	txt_n = txt_cur = 0;
	txt_x = x;
	txt_y = y;
	txt_make();
	if (F.on)
		return 1;
	txt_on = 0;
	tell_user("The letters for the text can't be read (/usr/share/sxread).");
	return 0;
}

/* put down whatever floats, and end lines that wait for more clicks */
static void curve_done(void);
static void poly_done(void);

static void put_down(void)
{
	if (rub == R_CURVE)
		curve_done();
	if (rub == R_POLY)
		poly_done();
	if (txt_on) {
		txt_on = 0;
		if (!txt_n) {
			int x = F.x, y = F.y, w = F.p.w, h = F.p.h;
			float_free();
			refresh(x, y, x + w, y + h);
			return;
		}
	}
	if (F.on) {
		ants(1);
		float_drop();
		show_size(0, 0);
	}
	sel_none();
	settle();
}

/* the selected part out of the picture, floating; copy: it stays there too */
static int sel_lift(int copy)
{
	uchar *m = sel_mask;

	if (F.on)
		return 1;
	if (!sel_on)
		return 0;
	sel_mask = NULL;
	sel_on = 0;
	if (!lift(sel_x, sel_y, sel_w, sel_h, m, bg, copy)) {
		tell_user(NO_MEMORY);
		return 0;
	}
	F.clear = opt_clear;
	memcpy(F.key, bg, 3);
	return 1;
}

static void sel_all(void)
{
	put_down();
	sel_on = 1;
	sel_x = sel_y = 0;
	sel_w = P.w;
	sel_h = P.h;
	show_size(sel_w, sel_h);
	ants(0);
}

/* the piece is somewhere else now, or gone: x0.. is where it was */
static void moved(int x, int y, int w, int h)
{
	refresh(x, y, x + w, y + h);
	if (F.on)
		refresh(F.x, F.y, F.x + F.p.w, F.y + F.p.h);
	show_dirty();
	ants(0);
}

/* what is selected goes away: the second colour is there then */
static void sel_delete(void)
{
	int x, y, w, h;

	if (!F.on && !sel_lift(0))
		return;
	x = F.x;
	y = F.y;
	w = F.p.w;
	h = F.p.h;
	ants(1);
	txt_on = 0;
	step_end();
	float_free();
	moved(x, y, w, h);
	show_size(0, 0);
	settle();
}

/* ---------- the clipboard (clip.c in ../sxwin) ---------- */

static const char *clip_picture(char *path, size_t n);

/* is there something for Paste */
static int clip_have(void)
{
	char b[600];

	if (txt_on)
		return SxClipHas(SX_CLIP_TEXT);
	return SxClipHas(SX_CLIP_PICTURE) || clip_picture(b, sizeof(b)) ||
		SxClipHas(SX_CLIP_TEXT);
}

/* what is selected as a picture of its own */
static int sel_pic(struct pic *p, uchar **mask)
{
	static const uchar none[3];
	int y, x;

	*mask = NULL;
	if (F.on && !F.text) {
		if (!pic_copy(&F.p, p))
			return 0;
	} else if (F.on) {		/* text: on its second colour */
		uchar *t;
		if (!pic_new(p, F.p.w, F.p.h, P.bpp) || !(t = malloc(p->w * 3))) {
			pic_free(p);
			return 0;
		}
		for (y = 0; y < p->h; y++) {
			const uchar *r = piece_row(F.y + y, F.x, F.x + p->w, t);
			uchar *o = p->px + (size_t)y * p->w * p->bpp;
			for (x = 0; x < p->w * p->bpp; x++)
				o[x] = r[x];
		}
		free(t);
		return 1;
	} else if (!pic_crop(&P, p, sel_x, sel_y, sel_w, sel_h, none)) {
		return 0;
	}
	if (F.on ? F.mask != NULL : sel_mask != NULL) {
		*mask = malloc((size_t)p->w * p->h);
		if (*mask)
			memcpy(*mask, F.on ? F.mask : sel_mask, (size_t)p->w * p->h);
	}
	return 1;
}

static int sel_copy(void)
{
	struct sx_clip_pic h = { "SXP1", 0, 0, 0, 0 };
	struct pic p;
	uchar *m;
	size_t n;

	if (!F.on && !sel_on)
		return 0;
	if (!sel_pic(&p, &m)) {
		tell_user(NO_MEMORY);
		return 0;
	}
	h.w = p.w;
	h.h = p.h;
	h.bpp = p.bpp;
	h.mask = m != NULL;
	n = pic_bytes(&p);
	SxClipNew();
	SxClipAdd(SX_CLIP_PICTURE, &h, sizeof(h));
	SxClipAdd(SX_CLIP_PICTURE, p.px, n);
	if (m)
		SxClipAdd(SX_CLIP_PICTURE, m, n / p.bpp);
	if (F.on && F.text)		/* for other programs */
		SxClipAdd(SX_CLIP_TEXT, txt, txt_n);
	pic_free(&p);
	free(m);
	if (SxClipDone() < 0) {
		tell_user("There isn't enough room on the card to copy that.");
		return 0;
	}
	return 1;
}

static int read_all(int fd, uchar *p, size_t n)
{
	while (n) {
		ssize_t k = read(fd, p, n);
		if (k <= 0)
			return 0;
		p += k;
		n -= k;
	}
	return 1;
}

static int clip_read(struct pic *p, uchar **mask)
{
	struct sx_clip_pic h;
	int fd = SxClipOpen(SX_CLIP_PICTURE), ok = 0;

	*mask = NULL;
	p->px = NULL;
	if (fd < 0)
		return 0;
	if (read_all(fd, (uchar *)&h, sizeof(h)) && !memcmp(h.id, "SXP1", 4) &&
	    h.w > 0 && h.h > 0 && h.w <= 32000 && h.h <= 32000 && (h.bpp == 1 || h.bpp == 3) &&
	    pic_new(p, h.w, h.h, h.bpp)) {
		ok = read_all(fd, p->px, pic_bytes(p));
		if (ok && h.mask) {
			*mask = malloc((size_t)h.w * h.h);
			if (*mask && !read_all(fd, *mask, (size_t)h.w * h.h)) {
				free(*mask);
				*mask = NULL;
			}
		}
	}
	close(fd);
	if (!ok)
		pic_free(p);
	return ok;
}

/* the name of the copied file, if it is one picture: from Files, or from the
 * Image Viewer */
static const char *clip_picture(char *name, size_t n)
{
	int fd = SxClipOpen(SX_CLIP_FILES);
	char b[800], *dir, *f, *e;
	int k;

	if (fd < 0)
		return NULL;
	k = read(fd, b, sizeof(b) - 1);
	close(fd);
	b[k > 0 ? k : 0] = '\0';
	/* "copy" or "cut", the folder, the names */
	if (!(dir = strchr(b, '\n')) || !(f = strchr(++dir, '\n')) ||
	    !(e = strchr(f + 1, '\n')) || e[1])
		return NULL;
	*f++ = *e = '\0';
	if (!can_read(f) || snprintf(name, n, "%s/%s", dir, f) >= (int)n)
		return NULL;
	return name;
}

/* ---------- pasting ---------- */

static struct pic in_pic;		/* what comes in */
static int in_less;			/* read with fewer pixels than its file has */
static uchar *in_mask;

static void set_tool(int t);

static void paste_now(void)
{
	int x = pic_x(0), y = pic_y(0);

	F.on = 1;
	F.p = in_pic;
	F.mask = in_mask;
	in_pic.px = NULL;
	in_mask = NULL;
	F.x = x > 0 && x < P.w ? x : 0;
	F.y = y > 0 && y < P.h ? y : 0;
	F.clear = opt_clear;
	memcpy(F.key, bg, 3);
	if (!float_fit()) {
		float_free();
		tell_user(NO_MEMORY);
		return;
	}
	forget_dirty();
	view_all();
	show_size(F.p.w, F.p.h);
	say(in_less ? "Too big for the memory, so it is smaller now. Drag it to its place"
		    : "Drag it to its place, then click beside it");
	settle();
}

static void paste_big(int code)
{
	struct pic n;

	if (code == 1) {
		int w = in_pic.w > P.w ? in_pic.w : P.w, h = in_pic.h > P.h ? in_pic.h : P.h;
		if (!pic_crop(&P, &n, 0, 0, w, h, bg)) {
			pic_free(&in_pic);
			free(in_mask);
			in_mask = NULL;
			tell_user(NO_MEMORY);
			return;
		}
		pic_replace(&n);
		px = py = 0;
		new_size();
	} else if (code == 0) {
		pic_free(&in_pic);
		free(in_mask);
		in_mask = NULL;
		return;
	}
	paste_now();
}

static void paste_in(void)
{
	put_down();
	set_tool(TL_SEL);
	if (in_pic.w > P.w || in_pic.h > P.h)
		ask("Paste", "That is bigger than the picture. Make the picture as big?",
		    "Make It Bigger", "Keep Its Size", "Cancel", paste_big);
	else
		paste_now();
}

static void busy_start(const char *what, const char *file);
static void busy_end(void);
static int busy_look(int percent);
static long read_max(void);

/* a picture file, at a size that fits the memory */
static void paste_file(const char *file)
{
	char err[100], b[200];
	struct pt full;

	busy_start("Opening", file);
	if (!pic_read(file, &in_pic, read_max() / 2, P.bpp == 1, &full, err, sizeof(err), busy_look)) {
		busy_end();
		if (err[0]) {
			snprintf(b, sizeof(b), "It can't be pasted. %s%s", err,
				 strstr(err, "memory") ? " Closing other "
				 "programs may help." : "");
			tell_user(b);
		}
		return;
	}
	busy_end();
	in_mask = NULL;
	in_less = in_pic.w < full.x;
	paste_in();
}

static int txt_start(int x, int y);

/* text goes into the text that is being typed; without one it starts one in
 * the corner of the view */
static void paste_text(void)
{
	uchar *t = (uchar *)SxClipText(4 * TEXT_MAX), *s;
	int x = pic_x(0), y = pic_y(0);

	if (!t || !*t) {
		free(t);
		return;
	}
	if (!txt_on) {
		set_tool(TL_TEXT);
		if (!txt_start((x > 0 ? x : 0) + 4, (y > 0 ? y : 0) + 4)) {
			free(t);
			return;
		}
	}
	for (s = t; *s; s++) {
		int c = *s == '\t' ? ' ' : *s;

		if (c < ' ' && c != '\n')
			continue;
		if (txt_n >= TEXT_MAX)
			break;
		memmove(txt + txt_cur + 1, txt + txt_cur, txt_n - txt_cur);
		txt[txt_cur++] = c;
		txt_n++;
	}
	txt_make();
	if (*s)
		say("The text was too long: only its start is here");
	free(t);
}

static void paste(void)
{
	char f[800];

	if (txt_on)
		paste_text();
	else if (clip_read(&in_pic, &in_mask)) {
		in_less = 0;
		paste_in();
	} else if (SxClipHas(SX_CLIP_PICTURE))
		tell_user(NO_MEMORY);
	else if (clip_picture(f, sizeof(f)))
		paste_file(f);
	else
		paste_text();
}

/* ---------- moving a selection ---------- */

#define MOVE_MAX	60000L		/* pixels of the view: a bigger one moves
					 * as an outline */
static uchar *mv_under, *mv_px, *mv_mask;	/* the view without it, itself */
static int mv_x, mv_y;			/* the pointer's place in it */
static int mv_vx, mv_vy, mv_w, mv_h;	/* where it is in the view, how big */

static void mv_free(void)
{
	free(mv_under);
	free(mv_px);
	free(mv_mask);
	mv_under = mv_px = mv_mask = NULL;
}

static void mv_start(int x, int y)
{
	int i, k;

	mv_x = x - F.x;
	mv_y = y - F.y;
	mv_vx = at_x(F.x);
	mv_vy = at_y(F.y);
	mv_w = at_x(F.x + F.p.w) - mv_vx;
	mv_h = at_y(F.y + F.p.h) - mv_vy;
	mv_free();
	if ((long)mv_w * mv_h > MOVE_MAX || mv_w < 1 || mv_h < 1)
		return;
	mv_under = malloc((size_t)vw * vh);
	mv_px = malloc((size_t)mv_w * mv_h);
	if (F.mask || F.clear)
		mv_mask = malloc((size_t)mv_w * mv_h);
	if (!mv_under || !mv_px || ((F.mask || F.clear) && !mv_mask)) {
		mv_free();
		return;
	}
	for (i = 0; i < mv_h; i++) {
		int sy = (int)((py + mv_vy + i) * zd / zn) - F.y;
		zoom_row(mv_px + (size_t)i * mv_w, mv_w, px + mv_vx, py + mv_vy + i, piece_row);
		if (!mv_mask)
			continue;
		sy = sy < 0 ? 0 : sy >= F.p.h ? F.p.h - 1 : sy;
		for (k = 0; k < mv_w; k++) {
			int sx = (int)((px + mv_vx + k) * zd / zn) - F.x;
			size_t p = (size_t)sy * F.p.w +
				(sx < 0 ? 0 : sx < F.p.w ? sx : F.p.w - 1);
			int on = !F.mask || F.mask[p] >= 128;
			if (F.text && !F.clear)
				on = 1;
			if (!F.text && F.clear && !memcmp(F.p.px + p * P.bpp, F.key, P.bpp))
				on = 0;
			mv_mask[(size_t)i * mv_w + k] = on;
		}
	}
	/* the view without it */
	{
		int a = mv_vx > 0 ? mv_vx : 0, b = mv_vy > 0 ? mv_vy : 0;
		int c = mv_vx + mv_w < vw ? mv_vx + mv_w : vw;
		int d = mv_vy + mv_h < vh ? mv_vy + mv_h : vh;
		F.on = 0;
		if (a < c && b < d)
			render(a, b, c, d);
		F.on = 1;
		memcpy(mv_under, fb, (size_t)vw * vh);
	}
}

static void mv_blit(int x, int y)
{
	int i, k;

	for (i = y < 0 ? -y : 0; i < mv_h && y + i < vh; i++) {
		int a = x < 0 ? -x : 0, b = x + mv_w > vw ? vw - x : mv_w;
		uchar *o = fb + (long)(y + i) * vw + x;
		const uchar *s = mv_px + (size_t)i * mv_w;
		if (a >= b)
			continue;
		if (!mv_mask) {
			memcpy(o + a, s + a, b - a);
			continue;
		}
		for (k = a; k < b; k++)
			if (mv_mask[(size_t)i * mv_w + k])
				o[k] = s[k];
	}
}

static void mv_to(int x, int y)
{
	int nx = x - mv_x, ny = y - mv_y, ox = mv_vx, oy = mv_vy, i;

	if (nx == F.x && ny == F.y)
		return;
	ants(1);
	F.x = nx;
	F.y = ny;
	mv_vx = at_x(nx);
	mv_vy = at_y(ny);
	if (mv_px) {
		for (i = oy < 0 ? 0 : oy; i < oy + mv_h && i < vh; i++) {
			int a = ox < 0 ? 0 : ox, b = ox + mv_w < vw ? ox + mv_w : vw;
			if (a < b)
				memcpy(fb + (size_t)i * vw + a, mv_under + (size_t)i * vw + a, b - a);
		}
		mv_blit(mv_vx, mv_vy);
		if (abs(mv_vx - ox) < mv_w / 2 && abs(mv_vy - oy) < mv_h / 2) {
			show_pic(ox < mv_vx ? ox : mv_vx, oy < mv_vy ? oy : mv_vy,
				 (ox > mv_vx ? ox : mv_vx) + mv_w, (oy > mv_vy ? oy : mv_vy) + mv_h);
		} else {
			show_pic(ox, oy, ox + mv_w, oy + mv_h);
			show_pic(mv_vx, mv_vy, mv_vx + mv_w, mv_vy + mv_h);
		}
	}
	ants(0);
}

/* ---------- drawing with the mouse ---------- */

enum { D_NONE, D_DRAW, D_SPRAY, D_SHAPE, D_BEND, D_CORNER, D_PATH, D_SEL, D_MOVE,
       D_PAPER, D_OVER, D_PAN, D_COL };
static int drag, drag_btn;		/* what the mouse does while it is down */
static int start_x, start_y, last_x, last_y;	/* in the picture */
static int from_fx, from_fy;		/* where a moved piece was */
static long pan_x, pan_y;
static int paper_i;			/* which handle */
static int curve_n;			/* bends the curve has */
static uchar draw_c[3], other_c[3];	/* this button's colour, the other one's */

/* the colour to draw with: a grey picture becomes a colour one for it */
static void ready_colour(const uchar *c)
{
	if (P.bpp == 3 || is_grey(c))
		return;
	if (need_colour()) {
		forget_dirty();
		return;
	}
	say("Not enough memory for colours in this picture: drawing in grey.");
}

static void ink_is(const uchar *c)
{
	memcpy(ink, c, 3);
	if (P.bpp == 1)
		ink[0] = is_grey(c) ? c[0] : (c[0] * 77 + c[1] * 150 + c[2] * 29) >> 8;
}

/* the colours for a shape: its edge, and inside it */
static void shape_colours(uchar *edge, uchar *in, const uchar **e, const uchar **i)
{
	ready_colour(draw_c);
	if (opt_shape == 1)
		ready_colour(other_c);
	ink_is(draw_c);
	memcpy(edge, ink, 3);
	ink_is(opt_shape == 2 ? draw_c : other_c);
	memcpy(in, ink, 3);
	*e = edge;
	*i = opt_shape ? in : NULL;
}

/* a second point held straight (Shift): a square, or a line in one of
 * eight directions */
static void hold_straight(int *x, int *y)
{
	int dx = *x - start_x, dy = *y - start_y, ax = abs(dx), ay = abs(dy), m;

	if (tool == TL_LINE || tool == TL_CURVE) {
		if (ax > 2 * ay) {
			*y = start_y;
			return;
		}
		if (ay > 2 * ax) {
			*x = start_x;
			return;
		}
	}
	m = ax > ay ? ax : ay;
	*x = start_x + (dx < 0 ? -m : m);
	*y = start_y + (dy < 0 ? -m : m);
}

static void curve_done(void)
{
	rub_end();
	ready_colour(draw_c);
	step_begin();
	ink_is(draw_c);
	only = 0;
	dot_set(DOT_ROUND, opt_line + 1);
	draw_curve(pts);
	step_end();
	npts = curve_n = 0;
	settle();
}

static void poly_done(void)
{
	uchar a[3], b[3];
	const uchar *e, *in;

	rub_end();
	if (npts > 1 && pts[npts - 1].x == pts[npts - 2].x && pts[npts - 1].y == pts[npts - 2].y)
		npts--;
	shape_colours(a, b, &e, &in);
	step_begin();
	only = 0;
	if (in && npts > 2) {
		memcpy(ink, in, 3);
		fill_poly(pts, npts);
	}
	memcpy(ink, e, 3);
	dot_set(DOT_ROUND, opt_shape == 2 ? 1 : opt_line + 1);
	draw_poly(pts, npts, 1);
	step_end();
	npts = 0;
	settle();
}

/* the shape in the picture, when the button comes up */
static void shape_done(int x, int y)
{
	int x0 = start_x < x ? start_x : x, x1 = (start_x < x ? x : start_x) + 1;
	int y0 = start_y < y ? start_y : y, y1 = (start_y < y ? y : start_y) + 1;
	int w = x1 - x0, h = y1 - y0, r = (w < h ? w : h) < 20 ? (w < h ? w : h) : 20;
	uchar a[3], b[3];
	const uchar *e, *in;

	rub_end();
	if (tool == TL_LINE) {
		ready_colour(draw_c);
		step_begin();
		ink_is(draw_c);
		only = 0;
		dot_set(DOT_ROUND, opt_line + 1);
		draw_line(start_x, start_y, x, y);
	} else {
		shape_colours(a, b, &e, &in);
		step_begin();
		only = 0;
		if (tool == TL_ELLIPSE)
			draw_box(x0, y0, x1, y1, w, h, opt_line + 1, e, in);
		else if (tool == TL_ROUND)
			draw_box(x0, y0, x1, y1, r, r, opt_line + 1, e, in);
		else
			draw_box(x0, y0, x1, y1, 0, 0, opt_line + 1, e, in);
	}
	step_end();
	settle();
}

static void path_done(void)
{
	int i, x0 = P.w, y0 = P.h, x1 = -1, y1 = -1;

	rub_end();
	for (i = 0; i < npts; i++) {
		if (pts[i].x < 0) pts[i].x = 0;
		if (pts[i].y < 0) pts[i].y = 0;
		if (pts[i].x >= P.w) pts[i].x = P.w - 1;
		if (pts[i].y >= P.h) pts[i].y = P.h - 1;
		if (pts[i].x < x0) x0 = pts[i].x;
		if (pts[i].y < y0) y0 = pts[i].y;
		if (pts[i].x > x1) x1 = pts[i].x;
		if (pts[i].y > y1) y1 = pts[i].y;
	}
	if (npts > 2 && x1 > x0 && y1 > y0) {
		sel_x = x0;
		sel_y = y0;
		sel_w = x1 - x0 + 1;
		sel_h = y1 - y0 + 1;
		sel_mask = poly_mask(pts, npts, x0, y0, sel_w, sel_h);
		sel_on = sel_mask != NULL;
		show_size(sel_w, sel_h);
		ants(0);
	}
	npts = 0;
}

static void sel_drag(int x, int y)
{
	int x0 = start_x < x ? start_x : x, x1 = start_x < x ? x : start_x;
	int y0 = start_y < y ? start_y : y, y1 = start_y < y ? y : start_y;

	ants(1);
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 >= P.w) x1 = P.w - 1;
	if (y1 >= P.h) y1 = P.h - 1;
	sel_x = x0;
	sel_y = y0;
	sel_w = x1 - x0 + 1;
	sel_h = y1 - y0 + 1;
	sel_on = sel_w > 0 && sel_h > 0 && (sel_w > 1 || sel_h > 1);
	ants(0);
	show_size(sel_on ? sel_w : 0, sel_h);
}

/* the paper's edge as it is dragged */
static void paper_rub(int x, int y)
{
	rub_show(0);
	npts = 0;
	pts_add(0, 0);
	pts_add(paper_i == 1 ? P.w - 1 : x < 1 ? 0 : x > 8000 ? 8000 : x,
		paper_i == 0 ? P.h - 1 : y < 1 ? 0 : y > 8000 ? 8000 : y);
	rub = R_BOX;
	rub_show(1);
	show_size(pts[1].x + 1, pts[1].y + 1);
}

static void paper_done(void)
{
	struct pic n;
	int w = pts[1].x + 1, h = pts[1].y + 1;

	rub_end();
	npts = 0;
	show_size(0, 0);
	if (w == P.w && h == P.h)
		return;
	if (!pic_crop(&P, &n, 0, 0, w, h, bg)) {
		tell_user(NO_MEMORY);
		return;
	}
	pic_replace(&n);
	new_size();
	settle();
}

static void draw_step(int x, int y)
{
	if (tool == TL_ERASER) {
		ink_is(drag_btn == GR_BUTTON_R ? bg : bg);
		draw_line(last_x, last_y, x, y);
	} else {
		draw_line(last_x, last_y, x, y);
	}
	last_x = x;
	last_y = y;
}

static void zoom_to(int l, int vx, int vy);

static void view_press(GR_EVENT_BUTTON *b)
{
	static GR_TIMEOUT last_t;
	static int last_px, last_py;
	int x = pic_x(b->x), y = pic_y(b->y), i, dbl;
	int right = (b->changebuttons & GR_BUTTON_R) != 0;

	dbl = b->time - last_t < 500 && abs(b->x - last_px) < 5 && abs(b->y - last_py) < 5;
	last_t = b->time;
	last_px = b->x;
	last_py = b->y;
	if (drag)			/* the other button too: never mind */
		return;
	if (ov_hit(b->x, b->y)) {
		if (b->changebuttons & GR_BUTTON_L) {
			drag = D_OVER;
			ov_aim(b->x, b->y);
		}
		return;
	}
	if (b->changebuttons & GR_BUTTON_M) {
		drag = D_PAN;
		pan_x = px + b->x;
		pan_y = py + b->y;
		return;
	}
	if (msg[0]) {
		msg[0] = 0;
		draw_hint();
	}
	drag_btn = right ? GR_BUTTON_R : GR_BUTTON_L;
	memcpy(draw_c, right ? bg : fg, 3);
	memcpy(other_c, right ? fg : bg, 3);

	/* a click in a text or a selection that is there */
	if (F.on || sel_on) {
		int rx, ry, rw, rh, in;
		ants_rect(&rx, &ry, &rw, &rh);
		in = x >= rx && x < rx + rw && y >= ry && y < ry + rh;
		if (in && !right && (txt_on || tool == TL_SEL || tool == TL_FREE)) {
			int copy = (b->modifiers & MWKMOD_CTRL) != 0;
			if (!F.on) {
				if (!sel_lift(copy))
					return;
			} else if (copy && !F.text) {
				/* one stays here */
				struct flt keep = F;
				int had = step_open();
				struct pic n;
				if (pic_copy(&F.p, &n)) {
					uchar *m = NULL;
					if (F.mask && (m = malloc((size_t)F.p.w * F.p.h)))
						memcpy(m, F.mask, (size_t)F.p.w * F.p.h);
					float_drop();
					F = keep;
					F.p = n;
					F.mask = m;
					F.lifted = 0;
				}
				(void)had;
			}
			from_fx = F.x;
			from_fy = F.y;
			start_x = x;
			start_y = y;
			mv_start(x, y);
			drag = D_MOVE;
			return;
		}
		put_down();
		if (tool == TL_TEXT)
			return;		/* that click only ended the text */
	}
	/* the handles beside the picture */
	for (i = 0; i < 3 && !right; i++) {
		int hx, hy;
		handle_at(i, &hx, &hy);
		if (b->x >= hx - 2 && b->x < hx + HANDLE + 2 && b->y >= hy - 2 &&
		    b->y < hy + HANDLE + 2) {
			put_down();
			paper_i = i;
			drag = D_PAPER;
			paper_rub(P.w - 1, P.h - 1);
			return;
		}
	}
	start_x = last_x = x;
	start_y = last_y = y;
	switch (tool) {
	case TL_FREE:
		npts = 0;
		pts_add(x, y);
		rub = R_PATH;
		rub_on = 1;		/* one point: nothing to draw */
		drag = D_PATH;
		break;
	case TL_SEL:
		drag = D_SEL;
		break;
	case TL_ERASER: case TL_PENCIL: case TL_BRUSH:
		only = 0;
		if (tool == TL_ERASER)
			ready_colour(bg);
		else
			ready_colour(draw_c);
		step_begin();
		if (tool == TL_ERASER) {
			dot_set(DOT_SQUARE, erase_size[opt_erase]);
			if (right) {	/* only what has the first colour */
				ink_is(fg);
				memcpy(from, ink, 3);
				only = 1;
			}
			ink_is(bg);
		} else {
			if (tool == TL_PENCIL)
				dot_set(DOT_SQUARE, 1);
			else
				dot_set(opt_brush / 3, BRUSH_SIZE(opt_brush));
			ink_is(draw_c);
		}
		draw_step(x, y);
		show_dirty();
		drag = D_DRAW;
		break;
	case TL_SPRAY:
		ready_colour(draw_c);
		step_begin();
		ink_is(draw_c);
		only = 0;
		spray(x, y, spray_size[opt_spray]);
		show_dirty();
		drag = D_SPRAY;
		break;
	case TL_FILL:
		if (x < 0 || y < 0 || x >= P.w || y >= P.h)
			break;
		ready_colour(draw_c);
		step_begin();
		ink_is(draw_c);
		if (!flood(x, y, opt_near ? 40 : 0))
			say("There isn't enough memory to fill all of that.");
		step_end();
		settle();
		break;
	case TL_PICK:
		drag = D_COL;
		get_colour(x, y, right ? bg : fg);
		draw_colours();
		break;
	case TL_ZOOM:
		zoom_to(zl + (right ? -1 : 1), b->x, b->y);
		break;
	case TL_TEXT:
		if (x < 0 || y < 0 || x >= P.w || y >= P.h)
			break;
		txt_start(x, y - txt_size / 2);
		break;
	case TL_CURVE:
		if (rub == R_CURVE) {
			drag = D_BEND;
			rub_show(0);
			pts[1 + curve_n].x = x;
			pts[1 + curve_n].y = y;
			if (!curve_n)
				pts[2] = pts[1];
			rub_show(1);
			break;
		}
		/* fall through */
	case TL_LINE: case TL_RECT: case TL_ELLIPSE: case TL_ROUND:
		npts = 0;
		pts_add(x, y);
		pts_add(x, y);
		rub = tool == TL_LINE || tool == TL_CURVE ? R_LINE :
			tool == TL_ELLIPSE ? R_ELLIPSE : R_BOX;
		rub_show(1);
		drag = D_SHAPE;
		break;
	case TL_POLY:
		if (rub == R_POLY) {
			struct pt *a = &pts[0];
			if (dbl || (npts > 2 && abs(at_x(a->x) - b->x) < 5 &&
				    abs(at_y(a->y) - b->y) < 5)) {
				last_t = 0;
				poly_done();
				break;
			}
			rub_show(0);
			pts_add(x, y);
			rub_show(1);
		} else {
			npts = 0;
			pts_add(x, y);
			pts_add(x, y);
			rub = R_POLY;
			rub_show(1);
		}
		drag = D_CORNER;
		break;
	}
}

static void view_move(int vx, int vy, int mods)
{
	int x = pic_x(vx), y = pic_y(vy), idle = GrQueueLength() == 0;

	if (idle)
		show_pos(x, y);
	switch (drag) {
	case D_OVER:
		if (idle)
			ov_aim(vx, vy);
		return;
	case D_PAN:
		if (idle)
			go_to(pan_x - vx, pan_y - vy);
		return;
	case D_DRAW:
		if (x != last_x || y != last_y)
			draw_step(x, y);
		if (idle)
			show_dirty();
		return;
	case D_SPRAY:
		last_x = x;
		last_y = y;
		return;
	case D_COL:
		if (idle) {
			get_colour(x, y, drag_btn == GR_BUTTON_R ? bg : fg);
			draw_colours();
		}
		return;
	case D_PATH:
		if (x != last_x || y != last_y) {
			int n = npts;
			pts_add(x, y);
			if (npts > n) {	/* only the new piece */
				GrSetGCMode(gc, GR_MODE_XOR);
				GrSetGCForeground(gc, C_WHITE);
				rub_line(pts[n - 1], pts[n]);
				GrSetGCMode(gc, GR_MODE_COPY);
			}
			last_x = x;
			last_y = y;
		}
		return;
	}
	if (!idle || !drag)
		return;			/* the last of a run of moves will do */
	switch (drag) {
	case D_SHAPE:
		if (mods & MWKMOD_SHIFT)
			hold_straight(&x, &y);
		rub_show(0);
		pts[1].x = x;
		pts[1].y = y;
		rub_show(1);
		show_size(abs(x - start_x) + 1, abs(y - start_y) + 1);
		break;
	case D_BEND:
		rub_show(0);
		pts[1 + curve_n].x = x;
		pts[1 + curve_n].y = y;
		if (!curve_n)
			pts[2] = pts[1];
		rub_show(1);
		break;
	case D_CORNER:
		rub_show(0);
		pts[npts - 1].x = x;
		pts[npts - 1].y = y;
		rub_show(1);
		break;
	case D_SEL:
		sel_drag(x, y);
		break;
	case D_MOVE:
		mv_to(x, y);
		break;
	case D_PAPER:
		paper_rub(x, y);
		break;
	}
}

static void view_release(int vx, int vy, int mods)
{
	int x = pic_x(vx), y = pic_y(vy), what = drag;

	drag = D_NONE;
	switch (what) {
	case D_OVER:
		ov_aim(vx, vy);
		rub_show(0);
		ov_drop(1);
		ants(0);
		break;
	case D_DRAW:
		if (x != last_x || y != last_y)
			draw_step(x, y);
		step_end();
		only = 0;
		settle();
		break;
	case D_SPRAY:
		step_end();
		settle();
		break;
	case D_COL:
		set_tool(tool_before);
		break;
	case D_SHAPE:
		if (mods & MWKMOD_SHIFT)
			hold_straight(&x, &y);
		show_size(0, 0);
		if (tool == TL_CURVE) {	/* a line so far; two bends come */
			rub_show(0);
			if (x == start_x && y == start_y) {
				rub = R_NONE;
				npts = 0;
				break;
			}
			npts = 1;
			pts_add(start_x, start_y);
			pts_add(x, y);
			pts_add(x, y);
			curve_n = 0;
			rub = R_CURVE;
			rub_show(1);
			say("Drag to bend the line, twice");
			break;
		}
		shape_done(x, y);
		break;
	case D_BEND:
		if (++curve_n == 2) {
			msg[0] = 0;
			curve_done();
			draw_hint();
		}
		break;
	case D_CORNER:
		rub_show(0);
		pts[npts - 1].x = x;
		pts[npts - 1].y = y;
		rub_show(1);
		break;
	case D_PATH:
		path_done();
		break;
	case D_SEL:
		sel_drag(x, y);
		break;
	case D_MOVE:
		mv_to(x, y);
		if (txt_on) {
			txt_x = F.x;
			txt_y = F.y;
			if (x == start_x && y == start_y) {	/* a click: the cursor */
				int i, best = 0;
				long bd = 1L << 30;
				ants(1);
				for (i = 0; i <= txt_n; i++) {
					long d = labs((long)F.x + txt_at[i].x - x) +
						16L * labs((long)F.y + txt_at[i].y +
							   txt_line / 2 - y);
					if (d < bd) {
						bd = d;
						best = i;
					}
				}
				txt_cur = best;
			}
		}
		mv_free();
		/* with the dither of its new place */
		if (F.x != from_fx || F.y != from_fy) {
			refresh(from_fx, from_fy, from_fx + F.p.w, from_fy + F.p.h);
			refresh(F.x, F.y, F.x + F.p.w, F.y + F.p.h);
		}
		show_dirty();
		ants(0);
		break;
	case D_PAPER:
		paper_done();
		break;
	}
}

/* ---------- the zoom ---------- */

static void set_zoom(int l)
{
	zl = l;
	zn = zooms[l].n;
	zd = zooms[l].d;
}

/* another zoom, with the picture's point under vx, vy staying there */
static void zoom_to(int l, int vx, int vy)
{
	double fx, fy;

	if (l < 0 || l >= NZOOMS || l == zl)
		return;
	rub_show(0);
	fx = (double)(px + vx) * zd / zn;
	fy = (double)(py + vy) * zd / zn;
	set_zoom(l);
	px = (long)(fx * zn / zd) - vx;
	py = (long)(fy * zn / zd) - vy;
	draw_size();
	if (tool == TL_ZOOM) {
		at(top);
		draw_opts();
		at(view);
	}
	view_all();
}

/* another zoom, around the middle of what is in view */
static void zoom_mid(int l)
{
	long w = disp_w() - px, h = disp_h() - py;

	zoom_to(l, (w < vw ? w : vw) / 2, (h < vh ? h : vh) / 2);
}

/* the biggest zoom, up to 100%, that shows all of it */
static int zoom_fit(void)
{
	int l = Z_100;

	while (l > 0 && ((long)P.w * zooms[l].n / zooms[l].d > vw ||
			 (long)P.h * zooms[l].n / zooms[l].d > vh))
		l--;
	return l;
}

/* a step of the wheel: only the number changes until it rests */
static void zoom_wheel(int up, int vx, int vy)
{
	int l = zpend >= 0 ? zpend : zl, keep = zl;

	l += up ? 1 : -1;
	if (l < 0 || l >= NZOOMS)
		return;
	if (zpend < 0) {
		zpend_x = vx;
		zpend_y = vy;
	}
	zpend = l;
	set_zoom(l);
	draw_size();
	set_zoom(keep);
}

static void zoom_apply(void)
{
	int l = zpend;

	zpend = -1;
	if (l == zl)
		draw_size();
	else
		zoom_to(l, zpend_x, zpend_y);
}

/* ---------- changes to a selection or to all of it ---------- */

static void image_op(int c)
{
	struct pic n, *p;
	int ok = 1, x, y, w, h;
	uchar t[256];

	if (txt_on || rub)
		put_down();
	if (sel_on && !sel_lift(0))
		return;
	for (x = 0; x < 256; x++)
		t[x] = 255 - x;
	if (F.on) {			/* the piece: no step of its own */
		p = &F.p;
		x = F.x;
		y = F.y;
		w = p->w;
		h = p->h;
		ants(1);
		switch (c) {
		case C_FLIPH: case C_FLIPV:
			pic_flip(p, c == C_FLIPV);
			if (F.mask) {
				struct pic m = { w, h, 1, F.mask };
				pic_flip(&m, c == C_FLIPV);
			}
			break;
		case C_RIGHT: case C_LEFT:
			ok = pic_turn(p, &n, c == C_RIGHT);
			if (ok) {
				struct pic m = { w, h, 1, F.mask }, k;
				pic_free(p);
				*p = n;
				if (F.mask && pic_turn(&m, &k, c == C_RIGHT)) {
					free(F.mask);
					F.mask = k.px;
				}
				F.x += (w - h) / 2;
				F.y += (h - w) / 2;
			}
			break;
		case C_INVERT:
			pic_table(p, t);
			break;
		case C_GREY:
			if (p->bpp == 3 && pic_to(p, &n, 1)) {
				struct pic k;
				ok = pic_to(&n, &k, 3);
				pic_free(&n);
				if (ok) {
					pic_free(p);
					*p = k;
				}
			}
			break;
		}
		moved(x, y, w, h);
		show_size(F.p.w, F.p.h);
		settle();
		if (!ok)
			tell_user(NO_MEMORY);
		return;
	}
	say("One moment...");
	switch (c) {
	case C_RIGHT: case C_LEFT:
		ok = pic_turn(&P, &n, c == C_RIGHT);
		break;
	case C_GREY:
		if (P.bpp == 1) {
			say("It is a grey picture already.");
			return;
		}
		ok = pic_to(&P, &n, 1);
		break;
	default:
		ok = pic_copy(&P, &n);
		if (!ok && (c == C_INVERT || c == C_FLIPH || c == C_FLIPV)) {
			/* these can do without a second one, but not go back */
			undo_forget();
			n = P;
			P.px = NULL;
			ok = undo_lost = 1;
		}
		if (ok && c == C_INVERT)
			pic_table(&n, t);
		else if (ok)
			pic_flip(&n, c == C_FLIPV);
		if (ok && !P.px) {
			P = n;
			changed = 1;
			new_size();
			settle();
			return;
		}
	}
	msg[0] = 0;
	draw_hint();
	if (!ok) {
		tell_user(NO_MEMORY);
		return;
	}
	pic_replace(&n);
	new_size();
	settle();
}

static void crop(void)
{
	struct pic n;
	int x, y, w, h;

	if (!ants_rect(&x, &y, &w, &h) || txt_on)
		return;
	put_down();
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > P.w) w = P.w - x;
	if (y + h > P.h) h = P.h - y;
	if (w < 1 || h < 1)
		return;
	if (!pic_crop(&P, &n, x, y, w, h, bg)) {
		tell_user(NO_MEMORY);
		return;
	}
	pic_replace(&n);
	px = py = 0;
	new_size();
	settle();
}

/* --- resize, and the paper's size --- */

static char f_w[8], f_h[8];
static struct field fw = { f_w, 5, 0, 0, 0 }, fh = { f_h, 5, 0, 0, 0 };
static int keep_shape = 1, smooth = 1, sz_cmd, sz_w, sz_h;

static int size_of(const char *s)
{
	int v = atoi(s);

	return v < 1 ? 1 : v > 16000 ? 16000 : v;
}

static void size_change(struct ctl *c)
{
	int i;

	if (c->t == 'T' && c->val == &keep_shape && keep_shape)
		c = &ct[1];
	if (c->t != 'F' || !keep_shape || sz_cmd != C_RESIZE)
		return;
	if (c->f == &fw)
		snprintf(f_h, sizeof(f_h), "%d",
			 (int)(((double)size_of(f_w) * sz_h) / sz_w + 0.5));
	else
		snprintf(f_w, sizeof(f_w), "%d",
			 (int)(((double)size_of(f_h) * sz_w) / sz_h + 0.5));
	if (c->f == &fw)
		field_init(&fh, f_h, 5, 0);
	else
		field_init(&fw, f_w, 5, 0);
	at(dlg);
	for (i = 0; i < nct; i++)
		if (ct[i].t == 'F' && ct[i].f != c->f)
			ctl_draw(i);
	at(view);
}

static void new_picture(int w, int h);

static void size_done(int code)
{
	int w = size_of(f_w), h = size_of(f_h), ok;
	struct pic n;

	if (!code)
		return;
	if (sz_cmd == C_NEW) {
		new_picture(w, h);
		return;
	}
	if (w == sz_w && h == sz_h)
		return;
	if ((long long)w * h * P.bpp > free_kb() * 1024LL) {
		tell_user(NO_MEMORY);
		return;
	}
	say("One moment...");
	msg[0] = 0;
	if (F.on && sz_cmd == C_RESIZE) {
		int x = F.x, y = F.y;
		ok = pic_scale(&F.p, &n, w, h, smooth);
		if (ok) {
			struct pic m = { sz_w, sz_h, 1, F.mask }, k;
			if (F.mask && pic_scale(&m, &k, w, h, 0)) {
				free(F.mask);
				F.mask = k.px;
			} else if (F.mask) {
				free(F.mask);
				F.mask = NULL;
			}
			ants(1);
			pic_free(&F.p);
			F.p = n;
			moved(x, y, sz_w, sz_h);
			show_size(w, h);
		}
	} else {
		if (sz_cmd == C_RESIZE)
			ok = pic_scale(&P, &n, w, h, smooth);
		else
			ok = pic_crop(&P, &n, 0, 0, w, h, bg);
		if (ok) {
			pic_replace(&n);
			new_size();
		}
	}
	draw_hint();
	settle();
	if (!ok)
		tell_user(NO_MEMORY);
}

/* New, Resize and Paper Size ask for a width and a height */
static void size_dialog(int c)
{
	int y = 32;

	if (c != C_NEW && (txt_on || rub))
		put_down();
	if (c == C_RESIZE && sel_on && !sel_lift(0))
		return;
	if (c == C_PAPER)
		put_down();
	sz_cmd = c;
	sz_w = F.on && c == C_RESIZE ? F.p.w : P.w;
	sz_h = F.on && c == C_RESIZE ? F.p.h : P.h;
	if (c == C_NEW) {
		sz_w = 480;
		sz_h = 300;
	}
	snprintf(f_w, sizeof(f_w), "%d", sz_w);
	snprintf(f_h, sizeof(f_h), "%d", sz_h);
	field_init(&fw, f_w, 5, 1);
	field_init(&fh, f_h, 5, 0);
	dlg_start(c == C_NEW ? "New Picture" : c == C_PAPER ? "Paper Size" :
		  F.on ? "Resize the Selection" : "Resize the Picture");
	ctl('L', 16, y + 3, 0, "Width:", NULL, 0, 0);
	ctl('F', 66, y, 60, NULL, NULL, 0, 0)->f = &fw;
	ctl('L', 142, y + 3, 0, "Height:", NULL, 0, 0);
	ctl('F', 194, y, 60, NULL, NULL, 0, 0)->f = &fh;
	y += 32;
	if (c == C_RESIZE) {
		ctl('T', 16, y, 0, "Keep its proportions", &keep_shape, 0, 0);
		ctl('T', 16, y + 20, 0, "Smooth (for photos and scans)", &smooth, 0, 0);
		y += 46;
	} else if (c == C_PAPER) {
		ctl('L', 16, y, 0, "New paper gets the second colour.", NULL, 0, 0);
		y += 24;
	}
	ctl('B', 60, y, 72, "OK", NULL, 1, 0);
	ctl('B', 140, y, 72, "Cancel", NULL, 0, 0);
	dlg_open(272, y + 34, size_done);
	d_change = size_change;
}

/* --- brightness and contrast, and mixing a colour --- */

static int bri, con;
static uchar light_t[256];
static double light_at;			/* when to show it, or 0 */

static double now_s(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static void light_show(void)
{
	int i;
	double k = con >= 0 ? 1 + con / 50.0 : 1 + con / 100.0;

	light_at = 0;
	for (i = 0; i < 256; i++) {
		int v = (int)((i - 128) * k + 128 + bri * 1.28 + 0.5);
		light_t[i] = v < 0 ? 0 : v > 255 ? 255 : v;
	}
	look = bri || con ? light_t : NULL;
	if (F.on)
		moved(F.x, F.y, F.p.w, F.p.h);
	else
		view_all();
}

static void light_change(struct ctl *c)
{
	(void)c;
	light_at = now_s() + 0.25;	/* once the slider rests */
}

static void light_done(int code)
{
	struct pic n;
	int was = look != NULL;

	if (code && light_at)
		light_show();
	light_at = 0;
	look = NULL;
	if (code && (bri || con)) {
		if (F.on) {
			pic_table(&F.p, light_t);
			moved(F.x, F.y, F.p.w, F.p.h);
		} else if (pic_copy(&P, &n)) {
			pic_table(&n, light_t);
			pic_replace(&n);
		} else {		/* without a way back */
			undo_forget();
			undo_lost = changed = 1;
			pic_table(&P, light_t);
		}
	} else if (was) {
		if (F.on)
			moved(F.x, F.y, F.p.w, F.p.h);
		else
			view_all();
	}
	settle();
}

static void light_dialog(void)
{
	if (txt_on || rub)
		put_down();
	if (sel_on && !sel_lift(0))
		return;
	bri = con = 0;
	light_at = 0;
	dlg_start("Brightness and Contrast");
	ctl('L', 16, 37, 0, "Brightness:", NULL, 0, 0);
	ctl('S', 92, 34, 160, NULL, &bri, -100, 100);
	ctl('L', 16, 65, 0, "Contrast:", NULL, 0, 0);
	ctl('S', 92, 62, 160, NULL, &con, -100, 100);
	ctl('B', 76, 96, 72, "OK", NULL, 1, 0);
	ctl('B', 156, 96, 72, "Cancel", NULL, 0, 0);
	dlg_open(304, 130, light_done);
	d_change = light_change;
}

static int mix_i, mix_v[3];		/* the colour being mixed */

static void mix_change(struct ctl *c)
{
	(void)c;
	at(dlg);
	ctl_draw(nct - 3);
	at(view);
}

static void mix_done(int code)
{
	int k;

	if (!code)
		return;
	for (k = 0; k < 3; k++)
		cols[mix_i][k] = fg[k] = mix_v[k];
	draw_colours();
	if (txt_on)
		txt_make();
}

static void mix_dialog(int i)
{
	static const char *const name[3] = { "Red:", "Green:", "Blue:" };
	int k, first;

	mix_i = i;
	dlg_start("Edit Colour");
	for (k = 0; k < 3; k++)
		ctl('L', 16, 37 + 26 * k, 0, name[k], NULL, 0, 0);
	first = nct;
	for (k = 0; k < 3; k++) {
		mix_v[k] = cols[i][k];
		ctl('S', 62, 34 + 26 * k, 150, NULL, &mix_v[k], 0, 255);
	}
	ctl('P', 256, 52, 34, NULL, NULL, first, 0);
	ctl('B', 76, 120, 72, "OK", NULL, 1, 0);
	ctl('B', 156, 120, 72, "Cancel", NULL, 0, 0);
	dlg_open(304, 154, mix_done);
	d_change = mix_change;
}

/* ---------- files ---------- */

static int busy, busy_stop;		/* reading or writing a picture */
static char busy_say[80];
static double busy_t;
static int reduced;			/* the file has more than the picture: 1 a
					 * bigger one, 2 the colours. Save then
					 * asks for a name */
static int after;			/* what waits for the picture to be saved: a
					 * command, or C_OPEN_ARG */
static char want[512];			/* the file to open then */
#define C_OPEN_ARG	120

static void handle(GR_EVENT *ev);

/* called while a file is read or written: how far it is, and Esc */
static int busy_look(int percent)
{
	GR_EVENT ev;
	double t = now_s();
	char b[120];

	if (t - busy_t < 0.5)
		return 1;
	busy_t = t;
	snprintf(b, sizeof(b), "%s %d%%   Esc stops", busy_say, percent);
	say(b);
	for (;;) {
		GrCheckNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_NONE)
			break;
		if (ev.type == GR_EVENT_TYPE_KEY_DOWN && ev.keystroke.ch == MWKEY_ESCAPE)
			busy_stop = 1;
		if (ev.type == GR_EVENT_TYPE_EXPOSURE ||
		    (ev.type == GR_EVENT_TYPE_UPDATE && ev.update.utype == GR_UPDATE_SIZE))
			handle(&ev);
	}
	return !busy_stop;
}

static void busy_start(const char *what, const char *file)
{
	const char *b = strrchr(file, '/');

	busy = 1;
	busy_stop = 0;
	busy_t = now_s();
	snprintf(busy_say, sizeof(busy_say), "%s %.50s", what, b ? b + 1 : file);
	say(busy_say);
	busy_t = now_s();
}

static void busy_end(void)
{
	busy = 0;
	msg[0] = 0;
	draw_hint();
}

/* what a picture may take: the rest is for Undo and the other programs */
static long read_max(void)
{
	long kb = free_kb() * 6 / 10;

	return (kb < 200 ? 200 : kb) * 1024;
}

static void fresh(struct pic *n)
{
	pic_set(n);
	px = py = 0;
	set_zoom(Z_100);
	set_zoom(zoom_fit());
	new_size();
	at(top);
	if (tool == TL_ZOOM)
		draw_opts();
	at(view);
	set_title();
}

static void new_picture(int w, int h)
{
	struct pic n;

	undo_forget();
	if (!pic_new(&n, w, h, 3) && !pic_new(&n, w, h, 1)) {
		tell_user(NO_MEMORY);
		return;
	}
	memset(n.px, 255, pic_bytes(&n));
	path[0] = 0;
	reduced = 0;
	fresh(&n);
}

static void load(const char *file, int grey);

static void load_grey(int code)
{
	if (code == 2) {
		char f[512];
		strcpy(f, path);
		load(f, 1);
	}
}

static void load(const char *file, int grey)
{
	struct pic n;
	struct pt full = { 0, 0 };
	char err[100], b[300], f[512];
	const char *s;

	snprintf(f, sizeof(f), "%s", file);
	undo_forget();
	pic_free(&P);			/* it needs the room */
	at(view);
	fill(C_DKGRAY, 0, 0, win_w, win_h);
	busy_start("Opening", f);
	if (!pic_read(f, &n, read_max(), grey, &full, err, sizeof(err), busy_look)) {
		busy_end();
		new_picture(480, 300);
		s = strrchr(f, '/');
		if (err[0]) {
			snprintf(b, sizeof(b), "%.60s can't be opened. %s", s ? s + 1 : f, err);
			tell_user(b);
		}
		return;
	}
	busy_end();
	if (f[0] != '/') {		/* the list needs to know the folder */
		char d[256];
		snprintf(path, sizeof(path), "%s/%.250s", getcwd(d, sizeof(d)) ? d : "", f);
	} else {
		strcpy(path, f);
	}
	reduced = n.w < full.x ? 1 : grey ? 2 : 0;
	fresh(&n);
	if (reduced != 1)
		return;
	snprintf(b, sizeof(b), "This picture is too big for the memory (%d x %d), so it was "
		 "opened at %d x %d. The file stays as it is: saving makes a new one.",
		 full.x, full.y, P.w, P.h);
	/* a third of the memory: is the next step up possible then? */
	if (P.bpp == 3 && type_of(path) == T_JPEG &&
	    pic_bytes(&P) / 3 * 4 < (size_t)read_max() + pic_bytes(&P) / 2)
		ask("Paint", b, "OK", "Open in Grey, Bigger", NULL, load_grey);
	else
		tell_user(b);
}

static void do_after(void);

/* --- the list of files, to open one or to save --- */

static char sv_name[100];
static struct field sv_f = { sv_name, 90, 0, 0, 0 };
static int sv_type, sv_folder;		/* sv_folder: Enter opens the folder */
static struct ctl sv[7];

static void sv_layout(void)
{
	static const char *const name[NTYPES] = { "PNG, for drawings", "JPEG, for photos", "BMP" };
	int i, x = 60;

	memset(sv, 0, sizeof(sv));
	sv[0] = (struct ctl){ 'F', 52, 6, win_w - 52 - 170, NULL, NULL, 0, 0, &sv_f };
	sv[1] = (struct ctl){ 'B', win_w - 160, 5, 72, "Save", NULL, 1, 0, NULL };
	sv[2] = (struct ctl){ 'B', win_w - 80, 5, 72, "Cancel", NULL, 0, 0, NULL };
	for (i = 0; i < NTYPES; i++) {
		sv[3 + i] = (struct ctl){ 'R', x, 36, 0, name[i], &sv_type, i, 0, NULL };
		x += 19 + text_width(name[i]) + 20;
	}
}

static void draw_save(void)
{
	int i;

	sv_layout();
	fill(C_FACE, 0, 0, win_w, PICK_ABOVE);
	text(C_BLACK, 8, 9, "Name:");
	for (i = 0; i < 6; i++)
		ctl_paint(&sv[i], i == 0);
}

/* the name with the ending of the type that is chosen */
static void sv_ending(void)
{
	char *d = strrchr(sv_name, '.');

	if (d && can_read(sv_name))
		*d = 0;
	sv_name[80] = 0;
	strcat(sv_name, type_end[sv_type]);
	field_init(&sv_f, sv_name, 90, 0);
}

static int pick_wanted(const char *name)
{
	return can_read(name);
}

static void list_start(int c)
{
	list_for = c;
	saving = c == C_SAVEAS || c == C_COPYTO;
	if (saving) {
		const char *b = strrchr(path, '/'), *h = getenv("HOME");
		int t = type_of(path);
		if (c == C_COPYTO || !path[0]) {
			strcpy(sv_name, c == C_COPYTO ? "part" : "picture");
			if (c == C_SAVEAS)
				sv_type = P.bpp == 1 ? T_JPEG : T_PNG;
			else if (t >= 0)
				sv_type = t;
		} else {
			snprintf(sv_name, sizeof(sv_name), "%.70s", b ? b + 1 : path);
			if (t >= 0)
				sv_type = t;
			if (reduced) {
				char *d = strrchr(sv_name, '.');
				if (d)
					*d = 0;
				strcat(sv_name, reduced == 1 ? "-small" : "-grey");
			}
		}
		sv_ending();
		sv_f.sel = 1;
		if (!path[0] && !ldir[0] && h && h[0] == '/')
			snprintf(ldir, sizeof(ldir), "%s", h);
	}
	open_list();
	sv_folder = 0;
	if (saving)
		draw_save();
	draw_status();
}

static void list_end(void)
{
	close_list();
	saving = 0;
	view_all();
	draw_hint();
}

static void write_it(const char *file)
{
	struct pic part, *p = &P;
	uchar *m = NULL;
	char err[100], b[240];
	int t = type_of(file), ok;

	part.px = NULL;
	if (list_for == C_COPYTO && listing) {
		if (!sel_pic(&part, &m)) {
			tell_user(NO_MEMORY);
			return;
		}
		free(m);
		p = &part;
	}
	busy_start("Saving", file);
	ok = pic_write(file, t, p, err, sizeof(err), busy_look);
	busy_end();
	pic_free(&part);
	if (!ok) {
		after = 0;
		if (err[0]) {
			snprintf(b, sizeof(b), "%s", err);
			tell_user(b);
		} else {
			say("Not saved.");
		}
		return;
	}
	if (p == &P) {
		if (file != path)
			snprintf(path, sizeof(path), "%s", file);
		changed = 0;
		reduced = 0;
		set_title();
	}
	if (listing)
		list_end();
	snprintf(b, sizeof(b), "Saved %.80s", strrchr(file, '/') ? strrchr(file, '/') + 1 : file);
	say(b);
	do_after();
}

static char sv_full[700];

static void sv_replace(int code)
{
	if (code)
		write_it(sv_full);
}

static void sv_save(void)
{
	char b[200];
	int t = type_of(sv_name);

	if (!sv_name[0])
		return;
	if (t < 0) {
		sv_ending();
	} else {
		sv_type = t;		/* a typed ending counts */
	}
	draw_save();
	snprintf(sv_full, sizeof(sv_full), "%s/%s", strcmp(ldir, "/") ? ldir : "", sv_name);
	if (strlen(sv_full) >= sizeof(path)) {
		tell_user("That name is too long.");
		return;
	}
	if (access(sv_full, F_OK) == 0 && (strcmp(sv_full, path) || reduced)) {
		snprintf(b, sizeof(b), "%.90s is there already. Replace it?", sv_name);
		ask("Save", b, "Replace", "Cancel", NULL, sv_replace);
		return;
	}
	write_it(sv_full);
}

/* a double-click on a file, or Enter */
static void pick_open(const char *file)
{
	char f[800];

	snprintf(f, sizeof(f), "%s", file);
	if (saving) {
		const char *s = strrchr(f, '/');
		snprintf(sv_name, sizeof(sv_name), "%.90s", s ? s + 1 : f);
		field_init(&sv_f, sv_name, 90, 0);
		sv_save();
		return;
	}
	list_end();
	if (list_for == C_OPEN) {
		if (strlen(f) < sizeof(path))
			load(f, 0);
		return;
	}
	paste_file(f);
}

static void sv_press(int x, int y)
{
	int i;

	for (i = 0; i < 6; i++) {
		if (!ctl_hit(&sv[i], x, y))
			continue;
		if (i == 0) {
			field_click(&sv_f, x - sv[0].x - 2);
		} else if (i == 1) {
			sv_save();
			return;
		} else if (i == 2) {
			after = 0;
			list_end();
			return;
		} else {
			sv_type = sv[i].a;
			sv_ending();
		}
		draw_save();
		return;
	}
}

static void files_key(int ch)
{
	if (ch == MWKEY_ESCAPE || ch == 27) {
		after = 0;
		list_end();
		return;
	}
	if (!saving) {
		list_key(ch);
		return;
	}
	switch (ch) {
	case MWKEY_UP: case MWKEY_DOWN: case MWKEY_PAGEUP: case MWKEY_PAGEDOWN:
		list_key(ch);
		sv_folder = lsel < nents && ents[lsel].dir;
		if (lsel < nents && !ents[lsel].dir) {
			snprintf(sv_name, sizeof(sv_name), "%.90s", ents[lsel].name);
			field_init(&sv_f, sv_name, 90, 0);
			draw_save();
		}
		return;
	case MWKEY_ENTER: case '\n':
		if (sv_folder)
			list_open(lsel);
		else
			sv_save();
		return;
	}
	sv_folder = 0;
	if (field_key(&sv_f, ch, "/"))
		draw_save();
}

static void files_press(int x, int y, int dbl)
{
	if (saving && y < PICK_ABOVE) {
		sv_press(x, y);
		return;
	}
	if (list_click(y, dbl) || !saving || y < LIST_TOP)
		return;
	if (lsel < nents && !ents[lsel].dir) {
		snprintf(sv_name, sizeof(sv_name), "%.90s", ents[lsel].name);
		field_init(&sv_f, sv_name, 90, 0);
		draw_save();
	}
}

/* --- saving, and what has to wait for it --- */

static void save(void)
{
	put_down();
	if (!path[0] || reduced || type_of(path) < 0) {
		list_start(C_SAVEAS);
		return;
	}
	if (!changed) {			/* a JPEG loses a little each time */
		say("Nothing has changed since it was saved.");
		do_after();
		return;
	}
	list_for = C_SAVE;
	write_it(path);
}

static void print_it(void)
{
	pid_t pid = vfork();

	if (pid == 0) {
		execl(SXPRINT, "sxprint", path, (char *)NULL);
		_exit(127);
	}
	say("Printing: look in the Print window");
}

static void do_after(void)
{
	int c = after;

	after = 0;
	switch (c) {
	case C_NEW:	size_dialog(C_NEW); break;
	case C_OPEN:	list_start(C_OPEN); break;
	case C_OPEN_ARG: load(want, 0); break;
	case C_PRINT:	print_it(); break;
	case C_EXIT:
		GrClose();
		exit(0);
	}
}

static void after_ask(int code)
{
	if (code == 1)
		save();
	else if (code == 2)
		do_after();
	else
		after = 0;
}

/* do this, once the changes are saved or not wanted */
static void guard(int c)
{
	char b[160];
	const char *s = strrchr(path, '/');

	put_down();
	after = c;
	if (!changed) {
		do_after();
		return;
	}
	snprintf(b, sizeof(b), "Save the changes to %.80s first?", s ? s + 1 : "the picture");
	ask("Paint", b, "Save", "Don't Save", "Cancel", after_ask);
}

static void print_ask(int code)
{
	if (code) {
		after = C_PRINT;
		save();
	}
}

static void print(void)
{
	put_down();
	if (access(SXPRINT, X_OK) < 0)
		tell_user("The Print program isn't on this card yet.");
	else if (changed || !path[0])
		ask("Print", "The picture has to be saved before it can be printed.",
		    "Save and Print", "Cancel", NULL, print_ask);
	else
		print_it();
}

/* ---------- commands and menus ---------- */

static void clear_all(void)
{
	put_down();
	ready_colour(bg);
	step_begin();
	ink_is(bg);
	only = 0;
	draw_box(0, 0, P.w, P.h, 0, 0, 0, NULL, ink);
	step_end();
	settle();
}

/* take back the line or piece that isn't finished: 1 there was one */
static int undo_loose(void)
{
	int x = F.x, y = F.y, w = F.p.w, h = F.p.h;

	if (rub) {
		rub_end();
		npts = curve_n = 0;
		drag = D_NONE;
		msg[0] = 0;
		show_size(0, 0);
		draw_hint();
		return 1;
	}
	if (!F.on)
		return 0;
	ants(1);
	txt_on = 0;
	float_cancel();
	show_dirty();
	refresh(x, y, x + w, y + h);
	show_size(0, 0);
	settle();
	return 1;
}

static void do_undo(int redo)
{
	if (!redo && undo_loose())
		return;
	put_down();
	if (redo ? !can_redo() : !can_undo())
		return;
	if (undo(redo))
		new_size();
	settle();
}

static const int sizes[] = { 10, 12, 14, 18, 24, 36, 48, 72 };
#define NSIZES	((int)(sizeof(sizes) / sizeof(sizes[0])))

static void command(int c)
{
	if (busy)
		return;
	if (msg[0]) {
		msg[0] = 0;
		draw_hint();
	}
	if (c >= C_FONT && c < C_SIZE + NSIZES) {
		if (c < C_SIZE)
			txt_font = c - C_FONT;
		else
			txt_size = sizes[c - C_SIZE];
		draw_colours();
		if (txt_on)
			txt_make();
		return;
	}
	switch (c) {
	case C_NEW: case C_OPEN: case C_EXIT:	guard(c); break;
	case C_SAVE:	save(); break;
	case C_SAVEAS:	put_down(); list_start(C_SAVEAS); break;
	case C_PRINT:	print(); break;
	case C_UNDO: case C_REDO:	do_undo(c == C_REDO); break;
	case C_CUT:
		if (sel_copy())
			sel_delete();
		break;
	case C_COPY:	sel_copy(); break;
	case C_PASTE:	paste(); break;
	case C_DELETE:	sel_delete(); break;
	case C_SELALL:
		if (tool != TL_SEL)
			set_tool(TL_SEL);
		sel_all();
		break;
	case C_COPYTO:	list_start(C_COPYTO); break;
	case C_PASTEFROM: put_down(); list_start(C_PASTEFROM); break;
	case C_IN:	zoom_mid(zl + 1); break;
	case C_OUT:	zoom_mid(zl - 1); break;
	case C_100:	zoom_mid(Z_100); break;
	case C_FIT:	zoom_to(zoom_fit(), 0, 0); break;
	case C_GRID:	grid = !grid; view_all(); break;
	case C_OVER:	ov_off = !ov_off; view_all(); break;
	case C_FLIPH: case C_FLIPV: case C_RIGHT: case C_LEFT: case C_INVERT: case C_GREY:
			image_op(c); break;
	case C_RESIZE: case C_PAPER:	size_dialog(c); break;
	case C_CROP:	crop(); break;
	case C_LIGHT:	light_dialog(); break;
	case C_CLEAR:	clear_all(); break;
	case C_EDITCOL: {
		int i, at_c = NCOL - 1;
		for (i = 0; i < NCOL; i++)
			if (!memcmp(cols[i], fg, 3))
				at_c = i;
		if (memcmp(cols[at_c], fg, 3))
			memcpy(cols[at_c], fg, 3);
		mix_dialog(at_c);
		break;
	}
	}
}

static int item_on(const struct mitem *it)
{
	int part = (F.on || sel_on);

	switch (it->cmd) {
	case C_UNDO:	return can_undo() || F.on || rub;
	case C_REDO:	return can_redo() && !F.on && !rub;
	case C_CUT: case C_COPY: case C_DELETE: case C_COPYTO:	return part;
	case C_CROP:	return part && !txt_on;
	case C_PASTE:	return clip_have();
	case C_IN:	return zl < NZOOMS - 1;
	case C_OUT:	return zl > 0;
	case C_GRID:	return zn >= 4;
	}
	return 1;
}

static int item_tick(const struct mitem *it)
{
	int c = it->cmd;

	if (c >= C_SIZE)
		return txt_size == sizes[c - C_SIZE];
	if (c >= C_FONT)
		return txt_font == c - C_FONT;
	return c == C_GRID ? grid : c == C_OVER ? !ov_off : 0;
}

static const struct mitem file_items[] = {
	{ "New...", "Ctrl+N", C_NEW },
	{ "Open...", "Ctrl+O", C_OPEN },
	{ "Save", "Ctrl+S", C_SAVE },
	{ "Save As...", NULL, C_SAVEAS },
	{ NULL, NULL, 0 },
	{ "Print...", "Ctrl+P", C_PRINT },
	{ NULL, NULL, 0 },
	{ "Exit", NULL, C_EXIT },
};
static const struct mitem edit_items[] = {
	{ "Undo", "Ctrl+Z", C_UNDO },
	{ "Redo", "Ctrl+Y", C_REDO },
	{ NULL, NULL, 0 },
	{ "Cut", "Ctrl+X", C_CUT },
	{ "Copy", "Ctrl+C", C_COPY },
	{ "Paste", "Ctrl+V", C_PASTE },
	{ "Delete", "Del", C_DELETE },
	{ "Select All", "Ctrl+A", C_SELALL },
	{ NULL, NULL, 0 },
	{ "Copy to File...", NULL, C_COPYTO },
	{ "Paste from File...", NULL, C_PASTEFROM },
};
static const struct mitem view_items[] = {
	{ "Zoom In", "+", C_IN },
	{ "Zoom Out", "-", C_OUT },
	{ "Actual Size", "1", C_100 },
	{ "Whole Picture", "F", C_FIT },
	{ NULL, NULL, 0 },
	{ "Grid (from 400%)", "Ctrl+G", C_GRID },
	{ "Overview", NULL, C_OVER },
};
static const struct mitem image_items[] = {
	{ "Flip Left to Right", NULL, C_FLIPH },
	{ "Flip Upside Down", NULL, C_FLIPV },
	{ "Turn Right", "Ctrl+R", C_RIGHT },
	{ "Turn Left", "Ctrl+L", C_LEFT },
	{ NULL, NULL, 0 },
	{ "Resize...", "Ctrl+W", C_RESIZE },
	{ "Paper Size...", "Ctrl+E", C_PAPER },
	{ "Crop to Selection", NULL, C_CROP },
	{ NULL, NULL, 0 },
	{ "Brightness and Contrast...", NULL, C_LIGHT },
	{ "Invert Colours", NULL, C_INVERT },
	{ "Make Grey", NULL, C_GREY },
	{ "Clear Picture", NULL, C_CLEAR },
};
static const struct mitem colour_items[] = {
	{ "Edit Colour...", NULL, C_EDITCOL },
};
static const struct mbar mbars[NMBARS] = {
	{ "File", file_items, NITEMS(file_items) },
	{ "Edit", edit_items, NITEMS(edit_items) },
	{ "View", view_items, NITEMS(view_items) },
	{ "Image", image_items, NITEMS(image_items) },
	{ "Colours", colour_items, NITEMS(colour_items) },
};
static struct mitem font_items[NFONTS], size_items[NSIZES];

/* ---------- the rest of the mouse, and the keys ---------- */

static void set_tool(int t)
{
	int was = tool, i;

	put_down();
	if (t == was)
		return;
	if (was != TL_PICK)
		tool_before = was;
	tool = t;
	at(top);
	for (i = 0; i < NTOOLS; i++)
		if (i == t || i == was)
			draw_tool(i);
	draw_opts();
	at(view);
	if (t == TL_TEXT || was == TL_TEXT)
		draw_colours();
	msg[0] = 0;
	draw_hint();
}

static void opts_press(int x, int y)
{
	int n, c, *v = opt_of(&n, &c), i, h;

	if (!v)
		return;
	h = n == 2 ? 22 : (OPT_H - 4) / n;
	x = (x - OPT_X - 2) / ((OPT_W - 4) / c);
	y = (y - OPT_Y - 2) / h;
	if (x < 0 || y < 0 || x >= c || y >= n)
		return;
	i = y * c + x;
	if (tool == TL_ZOOM) {
		zoom_mid(Z_100 + i);
		return;
	}
	*v = i;
	at(top);
	draw_opts();
	at(view);
	if (v == &opt_clear && F.on) {
		F.clear = opt_clear;
		refresh(F.x, F.y, F.x + F.p.w, F.y + F.p.h);
		ants(0);
	}
}

static void colours_press(GR_EVENT_BUTTON *b, int dbl)
{
	int right = (b->changebuttons & GR_BUTTON_R) != 0, i, x = b->x - COLS_X;
	int y = b->y - COL_Y - 4;

	if (b->x < COLS_X - 4) {	/* the two of them: change places */
		uchar t[3];
		memcpy(t, fg, 3);
		memcpy(fg, bg, 3);
		memcpy(bg, t, 3);
	} else if (x >= 0 && y >= 0 && x < 14 * CELL && y < 2 * CELL) {
		i = y / CELL * 14 + x / CELL;
		if (dbl && !right) {
			mix_dialog(i);
			return;
		}
		memcpy(right ? bg : fg, cols[i], 3);
	} else {
		if (tool != TL_TEXT || right || b->y < COL_Y + 10 || b->y >= COL_Y + 31)
			return;
		for (i = 0; i < 4; i++) {
			int bx = TXT_X + txt_btn[i].x;
			if (b->x < bx || b->x >= bx + txt_btn[i].w)
				continue;
			if (i < 2) {
				m_open(i ? size_items : font_items, i ? NSIZES : NFONTS,
				       bx, COL_Y + 10, -1);
				return;
			}
			if (i == 2)
				txt_bold = !txt_bold;
			else
				txt_italic = !txt_italic;
			break;
		}
		if (i == 4)
			return;
	}
	draw_colours();
	if (txt_on) {
		ready_colour(fg);
		if (!opt_clear)
			ready_colour(bg);
		txt_make();
	} else if (F.on) {
		memcpy(F.key, bg, 3);
		if (F.clear) {
			refresh(F.x, F.y, F.x + F.p.w, F.y + F.p.h);
			ants(0);
		}
	}
}

/* the piece one pixel further, with the arrow keys */
static void nudge(int dx, int dy)
{
	int x, y;

	if (!sel_lift(0))
		return;
	x = F.x;
	y = F.y;
	ants(1);
	F.x += dx;
	F.y += dy;
	if (abs(dx) < 9 && abs(dy) < 9)	/* both places at once */
		refresh((dx < 0 ? F.x : x), (dy < 0 ? F.y : y),
			(dx < 0 ? x : F.x) + F.p.w, (dy < 0 ? y : F.y) + F.p.h);
	else
		moved(x, y, F.p.w, F.p.h);
	show_dirty();
	ants(0);
}

static void txt_key(int ch)
{
	int i, best;
	long d, bd = 1L << 30;

	switch (ch) {
	case MWKEY_LEFT:	if (txt_cur) txt_cur--; break;
	case MWKEY_RIGHT:	if (txt_cur < txt_n) txt_cur++; break;
	case MWKEY_HOME:
		while (txt_cur && txt[txt_cur - 1] != '\n')
			txt_cur--;
		break;
	case MWKEY_END:
		while (txt_cur < txt_n && txt[txt_cur] != '\n')
			txt_cur++;
		break;
	case MWKEY_UP: case MWKEY_DOWN:
		best = txt_cur;
		for (i = 0; i <= txt_n; i++) {
			if (txt_at[i].y != txt_at[txt_cur].y + (ch == MWKEY_UP ? -txt_line : txt_line))
				continue;
			d = labs((long)txt_at[i].x - txt_at[txt_cur].x);
			if (d < bd) {
				bd = d;
				best = i;
			}
		}
		ants(1);
		txt_cur = best;
		break;
	case MWKEY_BACKSPACE:
		if (!txt_cur)
			return;
		memmove(txt + txt_cur - 1, txt + txt_cur, txt_n - txt_cur);
		txt_cur--;
		txt_n--;
		txt_make();
		return;
	case MWKEY_DELETE: case 127:
		if (txt_cur == txt_n)
			return;
		memmove(txt + txt_cur, txt + txt_cur + 1, txt_n - txt_cur - 1);
		txt_n--;
		txt_make();
		return;
	default:
		if (ch == MWKEY_ENTER)
			ch = '\n';
		if ((ch < ' ' && ch != '\n') || ch > 255 || txt_n >= TEXT_MAX)
			return;
		memmove(txt + txt_cur + 1, txt + txt_cur, txt_n - txt_cur);
		txt[txt_cur++] = ch;
		txt_n++;
		txt_make();
		return;
	}
	ants(0);
}

static void key(int ch, int mods)
{
	int step = mods & MWKMOD_CTRL ? 8 : 1;

	if (busy)
		return;
	if (dlg) {
		dlg_key(ch);
		return;
	}
	if (menu) {
		m_key(ch);
		return;
	}
	if (listing) {
		files_key(ch);
		return;
	}
	if (drag) {
		if (ch != MWKEY_ESCAPE)
			return;
		if (drag == D_DRAW || drag == D_SPRAY) {
			step_cancel();
			only = 0;
			drag = D_NONE;
			settle();
		} else if (rub) {
			undo_loose();
		}
		return;
	}
	switch (ch) {
	case 14:	command(C_NEW); return;
	case 15:	command(C_OPEN); return;
	case 19:	command(C_SAVE); return;
	case 16:	command(C_PRINT); return;
	case 26:	command(C_UNDO); return;
	case 25:	command(C_REDO); return;
	case 24:	command(C_CUT); return;
	case 3:		command(C_COPY); return;
	case 22:	command(C_PASTE); return;
	case 1:		command(C_SELALL); return;
	case 7:		command(C_GRID); return;
	case 18:	command(C_RIGHT); return;
	case 12:	command(C_LEFT); return;
	case 23:	command(C_RESIZE); return;
	case 5:		command(C_PAPER); return;
	case MWKEY_F10:	mbar_open(0); return;
	case MWKEY_ESCAPE:
		if (rub || txt_on)
			undo_loose();
		else
			put_down();
		return;
	}
	if (txt_on) {
		txt_key(ch);
		return;
	}
	switch (ch) {
	case MWKEY_DELETE: case 127:
		if (F.on || sel_on)
			sel_delete();
		return;
	case MWKEY_LEFT: case MWKEY_RIGHT: case MWKEY_UP: case MWKEY_DOWN: {
		int dx = ch == MWKEY_LEFT ? -1 : ch == MWKEY_RIGHT;
		int dy = ch == MWKEY_UP ? -1 : ch == MWKEY_DOWN;
		if (F.on || sel_on)
			nudge(dx * step, dy * step);
		else
			go_to(px + dx * 32, py + dy * 32);
		return;
	}
	case MWKEY_PAGEUP:	go_to(px, py - vh * 9 / 10); return;
	case MWKEY_PAGEDOWN:	go_to(px, py + vh * 9 / 10); return;
	case MWKEY_HOME:	go_to(0, 0); return;
	case MWKEY_END:		go_to(px, disp_h()); return;
	case '+': case '=':	command(C_IN); return;
	case '-': case '_':	command(C_OUT); return;
	case '1':		command(C_100); return;
	case 'f': case 'F':	command(C_FIT); return;
	}
}

/* ---------- events ---------- */

static void press(GR_EVENT_BUTTON *b)
{
	static GR_TIMEOUT last_t;
	static int lx, ly;
	int x = b->x, y = b->y, dbl;

	if (b->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		int up = (b->changebuttons & GR_BUTTON_SCROLLUP) != 0;
		if (menu || dlg || drag || busy)
			return;
		if (listing)
			list_wheel(up);
		else if (b->modifiers & MWKMOD_SHIFT)
			go_to(px + (up ? -48 : 48), py);
		else if (b->modifiers & MWKMOD_CTRL)
			go_to(px, py + (up ? -48 : 48));
		else if (b->wid == view)
			zoom_wheel(up, x, y);
		return;
	}
	GrSetFocus(top);
	if (busy)
		return;
	if (b->wid == menu)
		return;			/* chosen on the release */
	if (b->wid == dlg) {
		if (b->changebuttons & GR_BUTTON_L) {
			at(dlg);
			dlg_press(x, y);
			at(view);
		}
		return;
	}
	if (dlg)
		return;
	dbl = b->time - last_t < 500 && abs(x - lx) < 5 && abs(y - ly) < 5;
	last_t = b->time;
	lx = x;
	ly = y;
	if (menu) {
		m_close();
		if (b->wid != top || y >= MBAR_H)
			return;
	}
	if (listing) {
		if (b->wid == view && b->changebuttons & GR_BUTTON_L) {
			files_press(x, y, dbl);
			if (dbl)
				last_t = 0;
		}
		return;
	}
	if (b->wid == view) {
		view_press(b);
		return;
	}
	if (drag)
		return;
	if (y < MBAR_H) {
		mbar_press(x);
		return;
	}
	if (y >= COL_Y && y < COL_Y + COL_H) {
		colours_press(b, dbl);
		return;
	}
	if (x >= TOOLS_W || y >= COL_Y || !(b->changebuttons & GR_BUTTON_L))
		return;
	if (y >= OPT_Y) {
		opts_press(x, y);
		return;
	}
	x = (x - 3) / TOOL_SZ;
	y = (y - MBAR_H - 4) / TOOL_H;
	if (b->x >= 3 && b->y >= MBAR_H + 4 && x < 2 && y < 8)
		set_tool(y * 2 + x);
}

static void handle(GR_EVENT *ev)
{
	GR_EVENT_EXPOSURE *e = &ev->exposure;

	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (e->wid == menu) {
			m_event(ev);
		} else if (e->wid == dlg) {
			dlg_draw();
		} else if (e->wid == top) {
			draw_around(e->x, e->y, e->x + e->width, e->y + e->height);
		} else if (e->wid == view) {
			if (listing)
				draw_view();
			else if (!P.px)
				fill(C_DKGRAY, 0, 0, win_w, win_h);
			else
				show_over(e->x, e->y, e->x + e->width, e->y + e->height);
		}
		break;
	case GR_EVENT_TYPE_BUTTON_DOWN:
		press(&ev->button);
		break;
	case GR_EVENT_TYPE_BUTTON_UP:
		if (ev->button.wid == menu)
			m_event(ev);
		else if (d_slide >= 0)
			d_slide = -1;
		else if (drag && (drag == D_PAN || drag == D_OVER ||
				  ev->button.changebuttons & drag_btn))
			view_release(ev->button.x, ev->button.y, ev->button.modifiers);
		break;
	case GR_EVENT_TYPE_MOUSE_MOTION:
	case GR_EVENT_TYPE_MOUSE_POSITION:
		if (ev->mouse.wid == menu)
			m_event(ev);
		else if (d_slide >= 0 && dlg)
			slide(ev->mouse.x);
		else if (ev->mouse.wid == view && !listing && !dlg)
			view_move(ev->mouse.x, ev->mouse.y, ev->mouse.modifiers);
		break;
	case GR_EVENT_TYPE_KEY_DOWN:
		key(ev->keystroke.ch, ev->keystroke.modifiers);
		break;
	case GR_EVENT_TYPE_UPDATE:
		if (ev->update.wid != top || ev->update.utype != GR_UPDATE_SIZE ||
		    (ev->update.width == top_w && ev->update.height == top_h))
			break;
		top_w = ev->update.width;
		top_h = ev->update.height;
		layout();
		GrResizeWindow(view, win_w, win_h);
		if (dlg) {
			int y = (top_h - d_h) / 3;
			GrMoveWindow(dlg, (top_w - d_w) / 2, y < 0 ? 0 : y);
		}
		draw_all();
		break;
	case GR_EVENT_TYPE_CLOSE_REQ:
		if (busy)
			break;
		m_close();
		dlg_end(0);
		if (listing)
			list_end();
		guard(C_EXIT);
		break;
	}
}

static int is_wheel(const GR_EVENT *ev)
{
	return ev->type == GR_EVENT_TYPE_BUTTON_DOWN &&
		ev->button.changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN);
}

static void timed(const char *what)
{
	static double t0;
	double t = now_s();

	if (what)
		printf("%-24s %.2f s\n", what, t - t0);
	fflush(stdout);
	t0 = now_s();
}

/* sxpaint -T FILE */
static int time_test(const char *file)
{
	static const char *const out[NTYPES] = { "save as PNG", "save as JPEG", "save as BMP" };
	struct pic n;
	struct pt full;
	char err[100], b[64];
	uchar red[3] = { 255, 0, 0 };
	int i;

	layout();
	timed(NULL);
	if (!pic_read(file, &n, read_max(), 0, &full, err, sizeof(err), NULL)) {
		printf("%s\n", err);
		return 1;
	}
	timed("open");
	printf("%d x %d, %d bytes a pixel\n", n.w, n.h, n.bpp);
	pic_set(&n);
	for (i = 0; i < NZOOMS; i++) {
		set_zoom(i);
		timed(NULL);
		render(0, 0, vw, vh);
		snprintf(b, sizeof(b), "show at %d%%", 100 * zn / zd);
		timed(b);
	}
	step_begin();
	memcpy(ink, red, 3);
	dot_set(DOT_ROUND, 5);
	draw_line(0, 0, P.w, P.h);
	step_end();
	timed("a line across it");
	step_begin();
	flood(2, P.h - 2, 40);
	step_end();
	timed("fill, near");
	undo(0);
	undo(0);
	timed("undo both");
	if (pic_turn(&P, &n, 1)) {
		timed("turn");
		pic_free(&n);
	}
	if (pic_scale(&P, &n, P.w / 2 + 1, P.h / 2 + 1, 1)) {
		timed("resize to half, smooth");
		pic_free(&n);
	}
	for (i = 0; i < NTYPES; i++) {
		snprintf(b, sizeof(b), "/var/tmp/sxpaint-%d", (int)getpid());
		timed(NULL);
		if (!pic_write(b, i, &P, err, sizeof(err), NULL))
			printf("%s\n", err);
		timed(out[i]);
		unlink(b);
	}
	return 0;
}

int main(int argc, char **argv)
{
	static char size_name[NSIZES][8];
	GR_SIZE w, h, b;
	GR_EVENT ev;
	struct pic n;
	int i;

	make_luts();
	if (argc > 2 && !strcmp(argv[1], "-T"))
		return time_test(argv[2]);
	signal(SIGCHLD, SIG_IGN);	/* sxprint: no zombies */
	if (GrOpen() < 0) {
		fprintf(stderr, "sxpaint: no display server\n");
		return 1;
	}
	theme_load();
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
	font_h = h;
	for (i = 0; i < NFONTS; i++)
		font_items[i] = (struct mitem){ font_name[i], NULL, C_FONT + i };
	for (i = 0; i < NSIZES; i++) {
		snprintf(size_name[i], sizeof(size_name[i]), "%d", sizes[i]);
		size_items[i] = (struct mitem){ size_name[i], NULL, C_SIZE + i };
	}
	top = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, "Paint", GR_ROOT_WINDOW_ID,
			    -1, -1, top_w, top_h, C_FACE);
	GrSelectEvents(top, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
		       GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_UPDATE | GR_EVENT_MASK_WHEEL);
	layout();
	view = GrNewWindow(top, TOOLS_W + 1, MBAR_H + 1, win_w, win_h, 0, C_DKGRAY, 0);
	GrSelectEvents(view, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_MOTION |
		       GR_EVENT_MASK_WHEEL);
	win = view;
	if (!fb || !pic_new(&n, 480, 300, 3)) {
		fprintf(stderr, "sxpaint: not enough memory\n");
		return 1;
	}
	memset(n.px, 255, pic_bytes(&n));
	pic_set(&n);
	GrMapWindow(view);
	GrMapWindow(top);
	GrSetFocus(top);
	view_all();
	set_title();
	if (argc > 1) {
		snprintf(want, sizeof(want), "%s", argv[1]);
		after = C_OPEN_ARG;
	}

	for (;;) {
		long wait = 0;
		if (after == C_OPEN_ARG && !dlg && !busy) {
			do_after();
			continue;
		}
		if (zpend >= 0)
			wait = ZOOM_WAIT;
		else if (drag == D_SPRAY)
			wait = 40;
		else if (light_at) {
			wait = (long)((light_at - now_s()) * 1000);
			if (wait <= 0) {
				light_show();
				continue;
			}
		}
		if (wait)
			GrGetNextEventTimeout(&ev, wait);
		else
			GrGetNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_TIMEOUT) {
			if (zpend >= 0) {
				zoom_apply();
			} else if (drag == D_SPRAY) {
				spray(last_x, last_y, spray_size[opt_spray]);
				show_dirty();
			}
			continue;
		}
		if (zpend >= 0 && !is_wheel(&ev) && ev.type != GR_EVENT_TYPE_MOUSE_MOTION)
			zoom_apply();	/* anything else sees the new zoom */
		handle(&ev);
	}
}
