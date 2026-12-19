/*
 * sxdemo: a test of how smooth a desktop can be on the Book386 under
 * Linux 3.7, drawn the way Nugget Linux's NugDesk draws: one program owns
 * the screen and keeps a picture of every window, so nothing is ever asked
 * to repaint. It is a measuring tool, not the new desktop.
 *
 * Screen: vga16fb (640x480, 16 colours, planar), with our own VGA register
 * work through ioperm(): pictures are kept in plane order and copied a
 * plane at a time, a moved window is copied inside video memory with the
 * VGA latches (one byte moves 8 pixels in all 4 planes), and the Start
 * menu keeps what is under it in spare video memory.
 *
 * Input: /dev/input/mice (the PS/2 mouse) and /dev/ttyS1 read directly as
 * a Microsoft serial mouse (the touchpad on COM2), the keyboard on stdin.
 * Keys: Esc or q quits, o switches between full and outline drag, b runs
 * the benchmark. "sxdemo bench" runs the benchmark, prints the numbers and
 * exits. "sxdemo bus" times the video memory's bus (see bus()).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <sys/io.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/select.h>

#include "font8x16.h"

#define SW	640
#define SH	480
#define BPR	80			/* bytes per screen row */
#define OFFSCREEN (BPR * SH)		/* spare video memory starts here */
#define TBH	28			/* taskbar height */

enum { BLACK, NAVY, GREEN, TEAL, MAROON, PURPLE, OLIVE, SILVER,
	GRAY, BLUE, LIME, CYAN, RED, FUCHSIA, YELLOW, WHITE };

typedef unsigned char u8;

struct pic {
	int w, h, bpr;			/* pixels; bytes per row of a plane */
	u8 *pl[4];
};

struct win {
	int x, y, w, h;			/* x and w are multiples of 8 */
	struct pic p;
	const char *title;
};

static volatile u8 *vga;
static int fbfd = -1, ttyfd = -1, mfd = -1, sfd = -1;
static struct termios oldtio;
static int tio_saved;

#define NW 4
static struct win wins[NW];		/* 0 = taskbar, always on top */
static int z[NW];			/* z[0] is the top */
static int nwin;
static struct win *stats;

static int menu_open;
#define MX 0
#define MW 184
#define MH 220
#define MY (SH - TBH - MH)

static int px = SW / 2, py = SH / 2, pvis;	/* pointer */
static u8 psave[4][19][3];
static int psx, psy;
static int outline_drag;

static char line[6][48];

/* ---- time ---- */

static long now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000L + ts.tv_nsec / 1000;
}

/* ---- VGA registers ---- */

static void gc(int reg, int val)
{
	outw((val << 8) | reg, 0x3CE);
}

static void mapmask(int m)
{
	outw((m << 8) | 2, 0x3C4);
}

/* write mode 0, replace, all planes, all bits, no set/reset */
static void vga_reset(void)
{
	gc(5, 0);
	gc(3, 0);
	gc(1, 0);
	gc(8, 0xFF);
	mapmask(0xF);
}

/* ---- drawing on the screen ---- */

static void scr_fill(int x0, int y0, int x1, int y1, int col)
{
	int y, b0, b1;
	u8 lm, rm;

	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > SW) x1 = SW;
	if (y1 > SH) y1 = SH;
	if (x0 >= x1 || y0 >= y1)
		return;
	gc(0, col);
	gc(1, 0xF);
	b0 = x0 >> 3;
	b1 = (x1 - 1) >> 3;
	lm = 0xFF >> (x0 & 7);
	rm = 0xFF << (7 - ((x1 - 1) & 7));
	for (y = y0; y < y1; y++) {
		volatile u8 *r = vga + y * BPR;
		u8 t;
		if (b0 == b1) {
			gc(8, lm & rm);
			t = r[b0]; r[b0] = t;
			continue;
		}
		gc(8, lm);
		t = r[b0]; r[b0] = t;
		gc(8, rm);
		t = r[b1]; r[b1] = t;
		if (b1 > b0 + 1) {
			gc(8, 0xFF);
			memset((void *)(r + b0 + 1), 0, b1 - b0 - 1);
		}
	}
	vga_reset();
}

/* XOR a one-pixel rectangle outline (outline drag) */
static void scr_xor_frame(int x, int y, int w, int h)
{
	int i, j;

	gc(3, 0x18);			/* XOR */
	gc(0, WHITE);
	gc(1, 0xF);
	for (j = 0; j < 2; j++) {
		int yy = j ? y + h - 1 : y;
		if (yy < 0 || yy >= SH)
			continue;
		for (i = x; i < x + w; i++) {
			volatile u8 *b;
			u8 t;
			if (i < 0 || i >= SW)
				continue;
			b = vga + yy * BPR + (i >> 3);
			gc(8, 0x80 >> (i & 7));
			t = *b; *b = t;
		}
	}
	for (j = 0; j < 2; j++) {
		int xx = j ? x + w - 1 : x;
		if (xx < 0 || xx >= SW)
			continue;
		gc(8, 0x80 >> (xx & 7));
		for (i = y + 1; i < y + h - 1; i++) {
			volatile u8 *b;
			u8 t;
			if (i < 0 || i >= SH)
				continue;
			b = vga + i * BPR + (xx >> 3);
			t = *b; *b = t;
		}
	}
	vga_reset();
}

/* copy part of a picture to the screen; x, w and sx multiples of 8 */
static void scr_blit(struct pic *p, int sx, int sy, int x, int y, int w, int h)
{
	int pl, r, nb = w >> 3;

	for (pl = 0; pl < 4; pl++) {
		mapmask(1 << pl);
		for (r = 0; r < h; r++)
			memcpy((void *)(vga + (y + r) * BPR + (x >> 3)),
			       p->pl[pl] + (sy + r) * p->bpr + (sx >> 3), nb);
	}
	mapmask(0xF);
}

/*
 * Copy a rectangle inside video memory through the latches: a byte read
 * loads all four planes, a byte written in write mode 1 stores them. Byte
 * accesses only. srcoff/dstoff are byte offsets, strides in bytes.
 */
static void latch_copy(int srcoff, int sstride, int dstoff, int dstride,
		       int nb, int h, int backwards)
{
	int r, i;

	gc(5, 1);
	mapmask(0xF);
	for (r = 0; r < h; r++) {
		int rr = backwards ? h - 1 - r : r;
		volatile u8 *s = vga + srcoff + rr * sstride;
		volatile u8 *d = vga + dstoff + rr * dstride;
		u8 t;
		if (backwards)
			for (i = nb - 1; i >= 0; i--) { t = s[i]; d[i] = t; }
		else
			for (i = 0; i < nb; i++) { t = s[i]; d[i] = t; }
	}
	gc(5, 0);
}

/* ---- the pointer: an arrow, black outline, white inside ---- */

static const char *arrow[19] = {
	"X..........",
	"XX.........",
	"XOX........",
	"XOOX.......",
	"XOOOX......",
	"XOOOOX.....",
	"XOOOOOX....",
	"XOOOOOOX...",
	"XOOOOOOOX..",
	"XOOOOOOOOX.",
	"XOOOOOOOOOX",
	"XOOOOOOXXXX",
	"XOOOXOOX...",
	"XOOXXOOX...",
	"XOX..XOOX..",
	"XX...XOOX..",
	"X.....XOOX.",
	"......XOOX.",
	".......XX..",
};

static void ptr_hide(void)
{
	int pl, r, i;

	if (!pvis)
		return;
	for (pl = 0; pl < 4; pl++) {
		mapmask(1 << pl);
		for (r = 0; r < 19 && psy + r < SH; r++)
			for (i = 0; i < 3 && (psx >> 3) + i < BPR; i++)
				vga[(psy + r) * BPR + (psx >> 3) + i] = psave[pl][r][i];
	}
	mapmask(0xF);
	pvis = 0;
}

static void ptr_show(void)
{
	int pl, r, i, c;

	if (pvis)
		return;
	psx = px;
	psy = py;
	for (pl = 0; pl < 4; pl++) {
		gc(4, pl);
		for (r = 0; r < 19 && psy + r < SH; r++)
			for (i = 0; i < 3 && (psx >> 3) + i < BPR; i++)
				psave[pl][r][i] = vga[(psy + r) * BPR + (psx >> 3) + i];
	}
	gc(4, 0);
	gc(1, 0xF);
	for (c = 0; c < 2; c++) {
		gc(0, c ? WHITE : BLACK);
		for (r = 0; r < 19 && psy + r < SH; r++) {
			unsigned long bits = 0;
			for (i = 0; i < 11; i++)
				if (arrow[r][i] == (c ? 'O' : 'X'))
					bits |= 0x800000UL >> i;
			bits >>= (psx & 7);
			for (i = 0; i < 3 && (psx >> 3) + i < BPR; i++) {
				u8 m = bits >> (16 - 8 * i);
				volatile u8 *b;
				u8 t;
				if (!m)
					continue;
				b = vga + (psy + r) * BPR + (psx >> 3) + i;
				gc(8, m);
				t = *b; *b = t;
			}
		}
	}
	vga_reset();
	pvis = 1;
}

/* ---- drawing into pictures ---- */

static int pic_new(struct pic *p, int w, int h)
{
	int i;

	p->w = w;
	p->h = h;
	p->bpr = (w + 7) >> 3;
	for (i = 0; i < 4; i++)
		if (!(p->pl[i] = calloc(p->bpr, h)))
			return -1;
	return 0;
}

static void pic_fill(struct pic *p, int x0, int y0, int w, int h, int col)
{
	int x1 = x0 + w, y1 = y0 + h, y, x, pl;

	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > p->w) x1 = p->w;
	if (y1 > p->h) y1 = p->h;
	for (pl = 0; pl < 4; pl++) {
		int on = (col >> pl) & 1;
		for (y = y0; y < y1; y++) {
			u8 *r = p->pl[pl] + y * p->bpr;
			for (x = x0; x < x1; ) {
				if (!(x & 7) && x + 8 <= x1) {
					r[x >> 3] = on ? 0xFF : 0;
					x += 8;
					continue;
				}
				if (on)
					r[x >> 3] |= 0x80 >> (x & 7);
				else
					r[x >> 3] &= ~(0x80 >> (x & 7));
				x++;
			}
		}
	}
}

static void pic_text(struct pic *p, int x, int y, const char *s, int fg, int bg)
{
	int r, b, pl;

	for (; *s; s++, x += 8) {
		const u8 *g = font8x16 + (u8)*s * 16;
		for (r = 0; r < 16; r++) {
			if (y + r < 0 || y + r >= p->h)
				continue;
			for (b = 0; b < 8; b++) {
				int xx = x + b, col;
				if (xx < 0 || xx >= p->w)
					continue;
				col = (g[r] & (0x80 >> b)) ? fg : bg;
				if (col < 0)
					continue;
				for (pl = 0; pl < 4; pl++) {
					u8 *c = p->pl[pl] + (y + r) * p->bpr + (xx >> 3);
					if ((col >> pl) & 1)
						*c |= 0x80 >> (xx & 7);
					else
						*c &= ~(0x80 >> (xx & 7));
				}
			}
		}
	}
}

/* a Win95 raised edge */
static void pic_raised(struct pic *p, int x, int y, int w, int h)
{
	pic_fill(p, x, y, w, 1, WHITE);
	pic_fill(p, x, y, 1, h, WHITE);
	pic_fill(p, x, y + h - 1, w, 1, BLACK);
	pic_fill(p, x + w - 1, y, 1, h, BLACK);
	pic_fill(p, x + 1, y + h - 2, w - 2, 1, GRAY);
	pic_fill(p, x + w - 2, y + 1, 1, h - 2, GRAY);
}

static void pic_frame(struct pic *p, const char *title)
{
	pic_fill(p, 0, 0, p->w, p->h, SILVER);
	pic_raised(p, 0, 0, p->w, p->h);
	pic_fill(p, 3, 3, p->w - 6, 18, NAVY);
	pic_text(p, 8, 4, title, WHITE, -1);
	/* close box */
	pic_fill(p, p->w - 22, 5, 16, 14, SILVER);
	pic_raised(p, p->w - 22, 5, 16, 14);
	pic_text(p, p->w - 18, 4, "x", BLACK, -1);
}

/* ---- windows and painting ---- */

static int hit(struct win *w, int x, int y)
{
	return x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + w->h;
}

/*
 * Paint the screen rectangle [x0,x1) x [y0,y1) from the pictures, looking
 * at windows z[from] and below. Each pixel is written once: the top
 * window there draws its part, the rest is split into up to four pieces
 * for the windows under it, and what no window covers is the desktop.
 */
static void paint(int x0, int y0, int x1, int y1, int from)
{
	int i;

	x0 &= ~7;
	x1 = (x1 + 7) & ~7;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > SW) x1 = SW;
	if (y1 > SH) y1 = SH;
	if (x0 >= x1 || y0 >= y1)
		return;
	for (i = from; i < nwin; i++) {
		struct win *w = &wins[z[i]];
		int ix0 = x0 > w->x ? x0 : w->x;
		int iy0 = y0 > w->y ? y0 : w->y;
		int ix1 = x1 < w->x + w->w ? x1 : w->x + w->w;
		int iy1 = y1 < w->y + w->h ? y1 : w->y + w->h;

		if (ix0 >= ix1 || iy0 >= iy1)
			continue;
		scr_blit(&w->p, ix0 - w->x, iy0 - w->y, ix0, iy0, ix1 - ix0, iy1 - iy0);
		paint(x0, y0, x1, iy0, i + 1);
		paint(x0, iy1, x1, y1, i + 1);
		paint(x0, iy0, ix0, iy1, i + 1);
		paint(ix1, iy0, x1, iy1, i + 1);
		return;
	}
	scr_fill(x0, y0, x1, y1, TEAL);
}

static void raise_win(int idx)
{
	int i, k = -1;

	for (i = 1; i < nwin; i++)
		if (z[i] == idx)
			k = i;
	if (k <= 1)
		return;
	for (i = k; i > 1; i--)
		z[i] = z[i - 1];
	z[1] = idx;
	paint(wins[idx].x, wins[idx].y, wins[idx].x + wins[idx].w,
	      wins[idx].y + wins[idx].h, 0);
}

/* is window idx (at z[1]) clear of every other window above it and fully
 * on the screen and off the taskbar at rectangle (x, y)? */
static int clear_at(struct win *w, int x, int y)
{
	return x >= 0 && y >= 0 && x + w->w <= SW && y + w->h <= SH - TBH;
}

static void move_win(int idx, int nx, int ny)
{
	struct win *w = &wins[idx];
	int ox = w->x, oy = w->y;

	if (nx == ox && ny == oy)
		return;
	if (clear_at(w, ox, oy) && clear_at(w, nx, ny)) {
		latch_copy(oy * BPR + (ox >> 3), BPR, ny * BPR + (nx >> 3), BPR,
			   w->w >> 3, w->h, ny > oy || (ny == oy && nx > ox));
		w->x = nx;
		w->y = ny;
	} else {
		w->x = nx;
		w->y = ny;
		paint(nx, ny, nx + w->w, ny + w->h, 0);
	}
	/* what the window left uncovered */
	if (ny > oy)
		paint(ox, oy, ox + w->w, ny < oy + w->h ? ny : oy + w->h, 0);
	if (ny < oy)
		paint(ox, ny + w->h > oy ? ny + w->h : oy, ox + w->w, oy + w->h, 0);
	{
		int ty0 = oy > ny ? oy : ny;
		int ty1 = (oy + w->h) < (ny + w->h) ? oy + w->h : ny + w->h;
		if (ty0 < ty1) {
			if (nx > ox)
				paint(ox, ty0, nx < ox + w->w ? nx : ox + w->w, ty1, 0);
			if (nx < ox)
				paint(nx + w->w > ox ? nx + w->w : ox, ty0, ox + w->w, ty1, 0);
		}
	}
}

static int stats_pending;

static void stats_update(void)
{
	int i;
	struct pic *p = &stats->p;

	pic_fill(p, 4, 24, p->w - 8, p->h - 28, WHITE);
	for (i = 0; i < 6; i++)
		pic_text(p, 8, 26 + i * 18, line[i], BLACK, -1);
	if (menu_open) {		/* shown when the menu closes */
		stats_pending = 1;
		return;
	}
	stats_pending = 0;
	ptr_hide();
	paint(stats->x, stats->y + 22, stats->x + stats->w, stats->y + stats->h, 0);
	ptr_show();
}

static void setline(int n, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line[n], sizeof(line[n]), fmt, ap);
	va_end(ap);
}

/* ---- the Start menu: what is under it kept in spare video memory ---- */

static const char *items[] = { "Files", "Terminal", "Text Editor",
	"Settings", "Store", "Backup", "Print", "Music", "Fractal",
	"Shut Down..." };

static struct pic menupic;

static long menu_show(int open)
{
	long t0 = now_us();
	int mb = MW >> 3;

	ptr_hide();
	if (open) {
		latch_copy(MY * BPR + (MX >> 3), BPR, OFFSCREEN, mb, mb, MH, 0);
		scr_blit(&menupic, 0, 0, MX, MY, MW, MH);
	} else {
		latch_copy(OFFSCREEN, mb, MY * BPR + (MX >> 3), BPR, mb, MH, 0);
	}
	menu_open = open;
	ptr_show();
	return now_us() - t0;
}

/* ---- set up ---- */

static void make_windows(void)
{
	struct win *w;
	struct pic *p;
	int i;

	/* taskbar */
	w = &wins[0];
	w->x = 0; w->y = SH - TBH; w->w = SW; w->h = TBH;
	pic_new(&w->p, SW, TBH);
	p = &w->p;
	pic_fill(p, 0, 0, SW, TBH, SILVER);
	pic_fill(p, 0, 1, SW, 1, WHITE);
	pic_raised(p, 2, 4, 64, 22);
	pic_text(p, 12, 7, "Start", BLACK, -1);
	pic_text(p, SW - 136, 7, "Linux 3.7", BLACK, -1);

	/* Files */
	w = &wins[1];
	w->x = 48; w->y = 40; w->w = 320; w->h = 224; w->title = "Files";
	pic_new(&w->p, w->w, w->h);
	p = &w->p;
	pic_frame(p, "Files - /data");
	pic_fill(p, 4, 24, w->w - 8, w->h - 28, WHITE);
	for (i = 0; i < 9; i++) {
		int ix = 16 + (i % 3) * 100, iy = 36 + (i / 3) * 60;
		pic_fill(p, ix + 20, iy, 32, 28, (i & 1) ? OLIVE : NAVY);
		pic_fill(p, ix + 24, iy + 4, 24, 20, (i & 1) ? YELLOW : CYAN);
		pic_text(p, ix + 4, iy + 32, i < 3 ? "Folder" : "File.txt", BLACK, -1);
	}

	/* Terminal */
	w = &wins[2];
	w->x = 232; w->y = 120; w->w = 368; w->h = 216; w->title = "Terminal";
	pic_new(&w->p, w->w, w->h);
	p = &w->p;
	pic_frame(p, "Terminal");
	pic_fill(p, 4, 24, w->w - 8, w->h - 28, BLACK);
	pic_text(p, 8, 28, "root@book386:~# uname -a", LIME, -1);
	pic_text(p, 8, 46, "Linux book386 3.7.10 i386", LIME, -1);
	pic_text(p, 8, 64, "root@book386:~# free", LIME, -1);
	pic_text(p, 8, 82, "Mem: 16 MB, most of it free", LIME, -1);
	pic_text(p, 8, 100, "root@book386:~# _", LIME, -1);

	/* Stats */
	w = &wins[3];
	w->x = 392; w->y = 24; w->w = 232; w->h = 140; w->title = "Stats";
	pic_new(&w->p, w->w, w->h);
	pic_frame(&w->p, "Smoothness test");
	pic_fill(&w->p, 4, 24, w->w - 8, w->h - 28, WHITE);
	stats = w;

	nwin = 4;
	z[0] = 0; z[1] = 3; z[2] = 2; z[3] = 1;

	/* the menu */
	pic_new(&menupic, MW, MH);
	pic_fill(&menupic, 0, 0, MW, MH, SILVER);
	pic_raised(&menupic, 0, 0, MW, MH);
	pic_fill(&menupic, 3, 3, 22, MH - 6, NAVY);
	for (i = 0; i < 10; i++)
		pic_text(&menupic, 34, 6 + i * 21, items[i], BLACK, -1);
}

/* ---- input ---- */

static int mbtn;

static void apply_mouse(int dx, int dy, int btn)
{
	if (dx > 2 || dx < -2) dx *= 2;
	if (dy > 2 || dy < -2) dy *= 2;
	px += dx;
	py += dy;
	if (px < 0) px = 0;
	if (py < 0) py = 0;
	if (px > SW - 1) px = SW - 1;
	if (py > SH - 1) py = SH - 1;
	mbtn = btn;
}

static u8 pbuf[3], sbuf[3];
static int pn, sn;
static long pbytes, sbytes;


/* read whatever both mice have sent; returns 1 if anything came */
static int read_mice(void)
{
	u8 b[64];
	int n, i, got = 0;

	if (mfd >= 0)
		while ((n = read(mfd, b, sizeof(b))) > 0 && (pbytes += n))
			for (i = 0; i < n; i++) {
				if (pn == 0 && !(b[i] & 8))
					continue;	/* out of step */
				pbuf[pn++] = b[i];
				if (pn == 3) {
					int dx = pbuf[1] - ((pbuf[0] << 4) & 0x100);
					int dy = pbuf[2] - ((pbuf[0] << 3) & 0x100);
					apply_mouse(dx, -dy, pbuf[0] & 1);
					pn = 0;
					got = 1;
				}
			}
	if (sfd >= 0)
		while ((n = read(sfd, b, sizeof(b))) > 0 && (sbytes += n))
			for (i = 0; i < n; i++) {
				if (b[i] & 0x40)
					sn = 0;
				else if (sn == 0)
					continue;
				sbuf[sn++] = b[i];
				if (sn == 3) {
					int dx = (signed char)(((sbuf[0] & 3) << 6) | (sbuf[1] & 0x3F));
					int dy = (signed char)(((sbuf[0] & 0xC) << 4) | (sbuf[2] & 0x3F));
					apply_mouse(dx, dy, (sbuf[0] >> 5) & 1);
					sn = 0;
					got = 1;
				}
			}
	return got;
}

/* SX-Linux starts inputattach on COM2, which turns the touchpad into a
 * Linux mouse that /dev/input/mice already reports. Reading the port here
 * as well would change its settings under inputattach. */
static int inputattach_running(void)
{
	char path[32], name[32];
	int pid, fd, n;

	for (pid = 1; pid < 4096; pid++) {
		snprintf(path, sizeof(path), "/proc/%d/comm", pid);
		fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;
		n = read(fd, name, sizeof(name) - 1);
		close(fd);
		if (n > 0 && strncmp(name, "inputattach", 11) == 0)
			return 1;
	}
	return 0;
}

static void open_serial_mouse(void)
{
	struct termios t;

	if (inputattach_running())
		return;
	sfd = open("/dev/ttyS1", O_RDWR | O_NOCTTY | O_NONBLOCK);
	if (sfd < 0)
		return;
	memset(&t, 0, sizeof(t));
	t.c_cflag = CS7 | CREAD | CLOCAL | HUPCL;
	cfsetispeed(&t, B1200);
	cfsetospeed(&t, B1200);
	t.c_cc[VMIN] = 0;
	t.c_cc[VTIME] = 0;
	tcsetattr(sfd, TCSANOW, &t);
	{
		int m = TIOCM_DTR | TIOCM_RTS;
		ioctl(sfd, TIOCMBIS, &m);
	}
}

/* ---- how fast the VGA's bus is ("sxdemo bus") ----
 *
 * sxwin's paints are VGA writes, so their speed is set by how long one
 * write takes on the laptop's ISA bus, and by whether a 16- or 32-bit
 * write goes over as one transfer or is split into bytes (an 8-bit
 * card, or MEMCS16 off). This times byte, word and dword writes and
 * reads, latch copies and port writes in spare video memory, prints
 * the Cirrus chip's bus and memory settings, and with "bus 16" turns
 * the chip's 16-bit memory signal on for a second try (put back after).
 */

static void cleanup(void);

#define BUS_N	16384			/* bytes per pass, in spare memory */
#define BUS_REP	8

static u8 busbuf[BUS_N];

static int seq_in(int i)
{
	outb(i, 0x3C4);
	return inb(0x3C5);
}

static void seq_out(int i, int v)
{
	outb(i, 0x3C4);
	outb(v, 0x3C5);
}

static int crt_in(int i)
{
	outb(i, 0x3D4);
	return inb(0x3D5);
}

/* run one way of moving BUS_N bytes BUS_REP times; us per byte */
static double bus_time(int how)
{
	volatile u8 *v = vga + OFFSCREEN;
	long t0;
	int r;

	t0 = now_us();
	for (r = 0; r < BUS_REP; r++) {
		void *d = (void *)v, *sv = (void *)v;
		u8 *b = busbuf;
		int n;
		switch (how) {
		case 0:		/* byte writes */
			n = BUS_N;
			__asm__ volatile ("cld; rep stosb" : "+D" (d), "+c" (n)
					  : "a" (0x55) : "memory");
			break;
		case 1:		/* word writes */
			n = BUS_N / 2;
			__asm__ volatile ("cld; rep stosw" : "+D" (d), "+c" (n)
					  : "a" (0x5555) : "memory");
			break;
		case 2:		/* dword writes */
			n = BUS_N / 4;
			__asm__ volatile ("cld; rep stosl" : "+D" (d), "+c" (n)
					  : "a" (0x55555555) : "memory");
			break;
		case 3:		/* byte reads */
			n = BUS_N;
			__asm__ volatile ("cld; rep movsb" : "+D" (b), "+S" (sv),
					  "+c" (n) : : "memory");
			break;
		case 4:		/* word reads */
			n = BUS_N / 2;
			__asm__ volatile ("cld; rep movsw" : "+D" (b), "+S" (sv),
					  "+c" (n) : : "memory");
			break;
		case 5:		/* RAM to video, as sxwin paints (memcpy) */
			memcpy((void *)v, busbuf, BUS_N);
			break;
		case 6:		/* latch copy: a read and a write a byte */
			n = BUS_N / 2;
			sv = (void *)(v + BUS_N / 2);
			gc(5, 1);
			__asm__ volatile ("cld; rep movsb" : "+D" (d), "+S" (sv),
					  "+c" (n) : : "memory");
			gc(5, 0);
			break;
		case 7:		/* RAM to RAM, for the CPU's own speed */
			memcpy(busbuf, busbuf + BUS_N / 2, BUS_N / 2);
			memcpy(busbuf + BUS_N / 2, busbuf, BUS_N / 2);
			break;
		case 8:		/* port writes (map mask), BUS_N of them */
			for (n = 0; n < BUS_N; n++)
				outw(0x0F02, 0x3C4);
			break;
		}
	}
	return (double)(now_us() - t0) / ((double)BUS_N * BUS_REP);
}

static void bus(int try16)
{
	static const char *what[] = {
		"byte writes", "word writes", "dword writes", "byte reads",
		"word reads", "memcpy RAM to video", "latch copies",
		"memcpy RAM to RAM", "port writes"
	};
	double t[9];
	int i, lock, sr08, sr0f, sr17, sr1f, cr27, k;
	volatile long spin;
	long t0;

	vga_reset();
	mapmask(1);
	for (i = 0; i < 9; i++)
		t[i] = bus_time(i);
	mapmask(0xF);
	/* the CPU: a counted loop, about 3 instructions a turn */
	t0 = now_us();
	for (spin = 0; spin < 200000; spin++)
		;
	k = (int)(now_us() - t0);

	lock = seq_in(6);
	seq_out(6, 0x12);		/* unlock the Cirrus registers */
	sr08 = seq_in(8);
	sr0f = seq_in(0x0F);
	sr17 = seq_in(0x17);
	sr1f = seq_in(0x1F);
	cr27 = crt_in(0x27);

	cleanup();			/* text mode back, to print */
	printf("sxdemo bus test (video memory, %d bytes x %d)\n", BUS_N, BUS_REP);
	for (i = 0; i < 9; i++)
		printf("  %-24s %6.3f us %s\n", what[i], t[i],
		       i == 8 ? "each" : "a byte");
	printf("  word / byte write: %.2f  (about 1 = 16-bit transfers, "
	       "2 = split into bytes)\n", t[1] / t[0]);
	printf("  CPU loop: %d us for 200000 turns\n", k);
	printf("Cirrus: SR06 %02x  CR27 %02x (chip id)  SR08 %02x (bit 6 = "
	       "16-bit memory off: %s)\n", lock, cr27, sr08,
	       sr08 & 0x40 ? "yes" : "no");
	printf("  SR0F %02x (memory width code %d)  SR17 %02x (bus type "
	       "code %d)  SR1F %02x (MCLK %.1f MHz)\n", sr0f,
	       (sr0f >> 3) & 3, sr17, (sr17 >> 3) & 7, sr1f,
	       14.31818 * (sr1f & 0x3F) / 8);

	if (try16 && (sr08 & 0x40)) {
		double w8, w16, w32;
		/* back to graphics for the second try */
		fbfd = open("/dev/fb0", O_RDWR);
		vga = fbfd < 0 ? MAP_FAILED :
			mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_SHARED,
			     fbfd, 0);
		if (vga == MAP_FAILED) {
			vga = NULL;
			perror("/dev/fb0");
			seq_out(6, lock);
			return;
		}
		if (ttyfd >= 0)
			ioctl(ttyfd, KDSETMODE, KD_GRAPHICS);
		seq_out(6, 0x12);
		seq_out(8, sr08 & ~0x40);
		vga_reset();
		mapmask(1);
		w8 = bus_time(0);
		w16 = bus_time(1);
		w32 = bus_time(5);
		mapmask(0xF);
		seq_out(8, sr08);	/* as it was */
		seq_out(6, lock);
		cleanup();
		printf("With 16-bit memory on: byte %.3f, word %.3f, memcpy "
		       "%.3f us a byte (put back to off)\n", w8, w16, w32);
	} else if (try16) {
		seq_out(6, lock);
		printf("16-bit memory is already on.\n");
	} else
		seq_out(6, lock);
}

/* ---- the benchmark ---- */

static void bench(void)
{
	long t0, t, tmin = 1L << 30, tmax = 0;
	int i, n = 48, xs, ys;
	long full, mo = 0, mc = 0;
	struct win *w = &wins[1];

	ptr_hide();
	raise_win(1);
	xs = w->x;
	ys = w->y;
	t0 = now_us();
	for (i = 0; i < n; i++) {
		long a = now_us();
		move_win(1, xs + 8 * (i % 24 < 12 ? i % 12 : 12 - i % 12),
			 ys + 3 * (i % 24 < 12 ? i % 12 : 12 - i % 12));
		a = now_us() - a;
		if (a < tmin) tmin = a;
		if (a > tmax) tmax = a;
	}
	t = now_us() - t0;
	move_win(1, xs, ys);
	t0 = now_us();
	for (i = 0; i < 5; i++)
		paint(0, 0, SW, SH, 0);
	full = (now_us() - t0) / 5;
	ptr_show();
	for (i = 0; i < 5; i++) {
		mo += menu_show(1);
		mc += menu_show(0);
	}
	setline(0, "Drag (clear): %ld ms a step", t / n / 1000);
	setline(1, "  fastest %ld, slowest %ld ms", tmin / 1000, tmax / 1000);
	setline(2, "Whole screen: %ld ms", full / 1000);
	setline(3, "Menu open %ld, close %ld ms", mo / 5000, mc / 5000);
	setline(4, "Steps/second: %ld", t ? n * 1000000L / t : 0);
	setline(5, "q quit, o outline, b bench, m mouse");
	stats_update();
}

/* ---- main ---- */

static void cleanup(void)
{
	if (ttyfd >= 0)
		ioctl(ttyfd, KDSETMODE, KD_TEXT);
	if (vga)
		munmap((void *)vga, 65536);
	if (fbfd >= 0)
		close(fbfd);		/* vga16fb puts the text mode back */
	if (tio_saved)
		tcsetattr(0, TCSANOW, &oldtio);
}

static void on_signal(int s)
{
	(void)s;
	cleanup();
	_exit(1);
}

int main(int argc, char **argv)
{
	struct fb_var_screeninfo var;
	struct termios t;
	int bench_only = argc > 1 && !strcmp(argv[1], "bench");
	int dragging = -1, dox = 0, doy = 0, ox = 0, oy = 0, olx = 0, oly = 0;
	long dsum = 0, dmax = 0;
	int dcount = 0;

	if (ioperm(0x3C0, 0x20, 1) < 0) {
		perror("ioperm (run as root)");
		return 1;
	}
	fbfd = open("/dev/fb0", O_RDWR);
	if (fbfd < 0) {
		perror("/dev/fb0");
		return 1;
	}
	if (ioctl(fbfd, FBIOGET_VSCREENINFO, &var) == 0) {
		var.xres = var.xres_virtual = SW;
		var.yres = var.yres_virtual = SH;
		var.bits_per_pixel = 4;
		var.left_margin = 32;	/* the BIOS's line timing: see sxwin */
		var.right_margin = 32;
		var.hsync_len = 96;
		var.upper_margin = 32;
		var.lower_margin = 11;
		var.vsync_len = 2;
		var.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
		if (ioctl(fbfd, FBIOPUT_VSCREENINFO, &var) < 0)
			perror("FBIOPUT_VSCREENINFO");
	}
	vga = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
	if (vga == MAP_FAILED) {
		vga = NULL;
		perror("mmap /dev/fb0");
		cleanup();
		return 1;
	}
	ttyfd = open("/dev/tty0", O_RDWR);
	if (ttyfd >= 0)
		ioctl(ttyfd, KDSETMODE, KD_GRAPHICS);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	if (tcgetattr(0, &oldtio) == 0) {
		tio_saved = 1;
		t = oldtio;
		t.c_lflag &= ~(ICANON | ECHO | ISIG);
		t.c_cc[VMIN] = 0;
		t.c_cc[VTIME] = 0;
		tcsetattr(0, TCSANOW, &t);
	}
	mfd = open("/dev/input/mice", O_RDONLY | O_NONBLOCK);
	open_serial_mouse();

	vga_reset();
	if (argc > 1 && !strcmp(argv[1], "bus")) {
		bus(argc > 2 && !strcmp(argv[2], "16"));
		return 0;
	}
	make_windows();
	{
		long t0 = now_us();
		paint(0, 0, SW, SH, 0);
		setline(0, "First paint: %ld ms", (now_us() - t0) / 1000);
	}
	setline(1, "Drag a window by its title.");
	setline(2, "Click Start for the menu.");
	setline(3, "Mouse: %s%s", mfd >= 0 ? "PS/2 " : "", sfd >= 0 ? "COM2" : "");
	setline(5, "q quit, o outline, b bench, m mouse");
	stats_update();
	ptr_show();

	if (bench_only) {
		bench();
		cleanup();
		printf("sxdemo benchmark (640x480, 16 colours)\n");
		{
			int i;
			for (i = 0; i < 5; i++)
				printf("  %s\n", line[i]);
		}
		return 0;
	}

	for (;;) {
		fd_set rf;
		struct timeval tv = { 1, 0 };
		int maxfd = 0, oldbtn = mbtn, i;
		char c;

		FD_ZERO(&rf);
		FD_SET(0, &rf);
		if (mfd >= 0) { FD_SET(mfd, &rf); if (mfd > maxfd) maxfd = mfd; }
		if (sfd >= 0) { FD_SET(sfd, &rf); if (sfd > maxfd) maxfd = sfd; }
		if (select(maxfd + 1, &rf, NULL, NULL, &tv) < 0 && errno != EINTR)
			break;
		if (read(0, &c, 1) == 1) {
			if (c == 'q' || c == 27)
				break;
			if (c == 'o') {
				outline_drag = !outline_drag;
				setline(4, "Drag: %s", outline_drag ? "outline" : "whole window");
				stats_update();
			}
			if (c == 'b')
				bench();
			if (c == 'm') {
				setline(3, "Mouse: PS/2 %ld, COM2 %ld", pbytes, sbytes);
				stats_update();
			}
		}
		if (!read_mice())
			continue;

		if (mbtn && !oldbtn) {			/* button down */
			if (menu_open) {
				if (!(px >= MX && px < MX + MW && py >= MY && py < MY + MH)) {
					long ms = menu_show(0);
					setline(3, "Menu closed in %ld ms", ms / 1000);
					stats_update();	/* also shows what changed meanwhile */
				}
			} else if (py >= SH - TBH + 4 && px < 68) {
				long ms = menu_show(1);
				setline(3, "Menu opened in %ld ms", ms / 1000);
				/* don't touch the stats window under the menu now */
			} else {
				for (i = 1; i < nwin; i++) {
					struct win *w = &wins[z[i]];
					if (hit(w, px, py)) {
						int idx = z[i];
						ptr_hide();
						raise_win(idx);
						if (py < w->y + 22) {
							dragging = idx;
							dox = px - w->x;
							doy = py - w->y;
							ox = olx = w->x;
							oy = oly = w->y;
							dsum = dmax = 0;
							dcount = 0;
							if (outline_drag)
								scr_xor_frame(olx, oly, w->w, w->h);
						}
						ptr_show();
						break;
					}
				}
			}
		} else if (mbtn && dragging >= 0) {	/* drag */
			struct win *w = &wins[dragging];
			int nx = ((px - dox) + 4) & ~7, ny = py - doy;
			if (ny < 0) ny = 0;
			if (ny > SH - TBH - 20) ny = SH - TBH - 20;
			if (nx < -w->w + 32) nx = -w->w + 32;
			if (nx > SW - 32) nx = (SW - 32) & ~7;
			ptr_hide();
			if (outline_drag) {
				scr_xor_frame(olx, oly, w->w, w->h);
				olx = nx; oly = ny;
				scr_xor_frame(olx, oly, w->w, w->h);
			} else if (nx != w->x || ny != w->y) {
				long a = now_us();
				move_win(dragging, nx, ny);
				a = now_us() - a;
				dsum += a;
				dcount++;
				if (a > dmax) dmax = a;
			}
			ptr_show();
		} else if (!mbtn && oldbtn && dragging >= 0) {	/* drop */
			struct win *w = &wins[dragging];
			ptr_hide();
			if (outline_drag) {
				long a = now_us();
				scr_xor_frame(olx, oly, w->w, w->h);
				move_win(dragging, olx, oly);
				a = now_us() - a;
				setline(0, "Outline drop: %ld ms", a / 1000);
			} else if (dcount) {
				setline(0, "Drag: %ld ms a step (%d)", dsum / dcount / 1000, dcount);
				setline(1, "  slowest step %ld ms", dmax / 1000);
			}
			(void)ox; (void)oy;
			dragging = -1;
			ptr_show();
			stats_update();
		} else if (px != psx || py != psy) {	/* just a move */
			ptr_hide();
			ptr_show();
		}
	}
	cleanup();
	return 0;
}
