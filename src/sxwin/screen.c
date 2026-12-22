/*
 * screen.c: putting pictures on the screen.
 *
 * The screen is vga16fb's 640x480 16 colour planar mode, written
 * directly with the VGA's registers (ioperm), as src/sxdemo measured:
 * - paint(): each damaged pixel is written once, from the top-most
 *   window there (sxdemo's region split), a plane at a time, whole bytes
 *   with memcpy and the partial bytes at window edges through the VGA bit
 *   mask, which keeps the other pixels of the byte.
 * - move_top(): a moving window is copied inside video memory with the
 *   latches (write mode 1: one byte read and written moves 8 pixels in
 *   all 4 planes), then only the strips it uncovered are painted.
 * - the pointer: drawn over the screen with what was under it saved.
 *
 * With SXWIN_HEADLESS=1 the screen is 4 planes in memory instead and
 * there is no pointer: for tests on any Linux PC (SxScreenShot to see it;
 * with SXWIN_SHOTPTR=1 the shot shows the pointer too).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <sys/io.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include "sxwin.h"
#include "common.h"
#include "fast.h"

int headless;
int ptr_x = SW / 2, ptr_y = SH / 2;

static volatile u8 *vga;		/* video memory */
static u8 *mem[4];			/* headless screen planes */
static int fbfd = -1;
static int suspended;		/* another console has the screen */
static unsigned short old_r[16], old_g[16], old_b[16];
static int have_old_cmap;

#define MAXDAMAGE 64
static struct rect dmg[MAXDAMAGE];
static int ndmg;

static int pvis, psx, psy, pdirty;
static u8 psave[4][19][3];

static int out_on, out_x, out_y, out_w, out_h;

/* ---- VGA registers ---- */

static inline void gc(int reg, int val)
{
	outw((val << 8) | reg, 0x3CE);
}

static inline void mapmask(int m)
{
	outw((m << 8) | 2, 0x3C4);
}

static void vga_reset(void)
{
	gc(5, 0);	/* write mode 0, read mode 0 */
	gc(3, 0);	/* replace */
	gc(1, 0);	/* no set/reset */
	gc(8, 0xFF);	/* all bits */
	mapmask(0xF);
}

/* ---- opening and closing ---- */

static void set_palette(void)
{
	struct fb_cmap cm;
	unsigned short r[16], g[16], b[16];
	int i;

	for (i = 0; i < 16; i++) {
		r[i] = sx_palette[i][0] * 0x101;
		g[i] = sx_palette[i][1] * 0x101;
		b[i] = sx_palette[i][2] * 0x101;
	}
	memset(&cm, 0, sizeof(cm));
	cm.start = 0;
	cm.len = 16;
	cm.red = r;
	cm.green = g;
	cm.blue = b;
	if (ioctl(fbfd, FBIOPUTCMAP, &cm) < 0)
		perror("sxwin: FBIOPUTCMAP");
}

/* the console's own colours, to give back when the server ends */
static void save_palette(void)
{
	struct fb_cmap cm;

	memset(&cm, 0, sizeof(cm));
	cm.len = 16;
	cm.red = old_r;
	cm.green = old_g;
	cm.blue = old_b;
	have_old_cmap = ioctl(fbfd, FBIOGETCMAP, &cm) == 0;
}

static void restore_palette(void)
{
	struct fb_cmap cm;

	if (!have_old_cmap)
		return;
	memset(&cm, 0, sizeof(cm));
	cm.len = 16;
	cm.red = old_r;
	cm.green = old_g;
	cm.blue = old_b;
	ioctl(fbfd, FBIOPUTCMAP, &cm);
}

static int fb_open(void);
static void ptr_hide(void);

int screen_open(void)
{
	int i;

	if (headless) {
		for (i = 0; i < 4; i++)
			if (!(mem[i] = calloc(BPR * SH + 4, 1)))
				return -1;
		return 0;
	}
	if (ioperm(0x3C0, 0x20, 1) < 0) {
		perror("sxwin: ioperm (run as root)");
		return -1;
	}
	if (fb_open() < 0)
		return -1;
	save_palette();
	set_palette();
	vga_reset();
	return 0;
}

/* vga16fb: open it and switch the VGA to 640x480 in 16 colours */
static int fb_open(void)
{
	struct fb_var_screeninfo var;

	/* not passed on to the programs the server starts: vga16fb puts the
	 * text mode back only when the last user closes it */
	fbfd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fbfd < 0) {
		perror("sxwin: /dev/fb0");
		return -1;
	}
	if (ioctl(fbfd, FBIOGET_VSCREENINFO, &var) == 0) {
		var.xres = var.xres_virtual = SW;
		var.yres = var.yres_virtual = SH;
		var.bits_per_pixel = 4;
		/*
		 * The BIOS's 640x480 timing (mode 12h). vga16fb's own starts
		 * the line sync 16 pixels earlier, and the Book386's panel
		 * then shows the picture 16 pixels to the right, with a black
		 * bar at the left and the right edge cut off. The total line
		 * length stays the same: 640 + 32 + 96 + 32.
		 */
		var.left_margin = 32;
		var.right_margin = 32;
		var.hsync_len = 96;
		var.upper_margin = 32;	/* and the frame sync a line later */
		var.lower_margin = 11;
		var.vsync_len = 2;
		var.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
		if (ioctl(fbfd, FBIOPUT_VSCREENINFO, &var) < 0)
			perror("sxwin: FBIOPUT_VSCREENINFO");
	}
	vga = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
	if (vga == MAP_FAILED) {
		vga = NULL;
		perror("sxwin: mmap /dev/fb0");
		close(fbfd);
		fbfd = -1;
		return -1;
	}
	return 0;
}

/* the VGA back to the console: text mode, its colours, a black screen */
static void fb_close(void)
{
	if (vga) {
		/* leave the VGA as the console's driver expects it: plain
		 * writes, a black screen and its own colours, so the text
		 * it redraws has nothing of the desktop around it */
		vga_reset();
		gc(0, 0);
		gc(4, 0);
		memset((void *)vga, 0, BPR * SH);
		restore_palette();
		munmap((void *)vga, 65536);
	}
	vga = NULL;
	if (fbfd >= 0)
		close(fbfd);	/* vga16fb puts the text mode back */
	fbfd = -1;
}

void screen_close(void)
{
	fb_close();
}

/*
 * Another console (Ctrl+Alt+F2) takes the screen: give the VGA back in
 * text mode and draw nothing until it comes back. Programs keep drawing
 * into their pictures; screen_resume paints the whole screen from them.
 */
void screen_suspend(void)
{
	if (headless || suspended)
		return;
	ptr_hide();
	fb_close();
	out_on = 0;
	suspended = 1;
}

void screen_resume(void)
{
	if (headless || !suspended)
		return;
	if (fb_open() < 0)
		return;		/* stays suspended: nothing to draw on */
	suspended = 0;
	set_palette();
	vga_reset();
	pvis = 0;
	damage(0, 0, SW, SH);
	pdirty = 1;
}

int screen_suspended(void)
{
	return suspended;
}

/*
 * ---- the pointer ----
 * The arrow (black outline, white inside), and over a window's edge the
 * Windows 95 resize arrows (black, white outline), which wm.c chooses.
 * 'X' is black, 'O' white. Each shape is at most 16 x 19 and has a hot
 * spot, the pixel that is at the mouse position.
 */
struct shape {
	int w, h, hx, hy;
	const char *rows[19];
};

static const struct shape shapes[PTR_COUNT] = {
	[PTR_ARROW] = { 11, 19, 0, 0, {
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
	} },
	[PTR_WE] = { 15, 7, 7, 3, {
	"...O.......O...",
	"..OXO.....OXO..",
	".OXXOOOOOOOXXO.",
	"OXXXXXXXXXXXXXO",
	".OXXOOOOOOOXXO.",
	"..OXO.....OXO..",
	"...O.......O...",
	} },
	[PTR_NS] = { 7, 15, 3, 7, {
	"...O...",
	"..OXO..",
	".OXXXO.",
	"OXXXXXO",
	".OOXOO.",
	"..OXO..",
	"..OXO..",
	"..OXO..",
	"..OXO..",
	"..OXO..",
	".OOXOO.",
	"OXXXXXO",
	".OXXXO.",
	"..OXO..",
	"...O...",
	} },
	[PTR_NWSE] = { 11, 11, 5, 5, {
	"OOOOOOO....",
	"OXXXXO.....",
	"OXXXO......",
	"OXXXXO.....",
	"OXOXXXO....",
	"OO.OXXXO.OO",
	"....OXXXOXO",
	".....OXXXXO",
	"......OXXXO",
	".....OXXXXO",
	"....OOOOOOO",
	} },
	[PTR_NESW] = { 11, 11, 5, 5, {
	"....OOOOOOO",
	".....OXXXXO",
	"......OXXXO",
	".....OXXXXO",
	"....OXXXOXO",
	"OO.OXXXO.OO",
	"OXOXXXO....",
	"OXXXXO.....",
	"OXXXO......",
	"OXXXXO.....",
	"OOOOOOO....",
	} },
};

static int ptr_shape, pshape;	/* the shape wanted, the shape shown */

/* where the shape's top left goes for the mouse at ptr_x, ptr_y (kept on
 * the screen: the byte arithmetic below has no negative positions) */
static void ptr_place(int *x, int *y)
{
	const struct shape *s = &shapes[ptr_shape];

	*x = ptr_x - s->hx;
	*y = ptr_y - s->hy;
	if (*x < 0)
		*x = 0;
	if (*y < 0)
		*y = 0;
}

/* the pointer has to be drawn again (moved, or another shape) */
static int ptr_stale(void)
{
	int x, y;

	ptr_place(&x, &y);
	return x != psx || y != psy || ptr_shape != pshape;
}

void screen_set_pointer(int shape)
{
	if (shape < 0 || shape >= PTR_COUNT)
		shape = PTR_ARROW;
	if (shape != ptr_shape) {
		ptr_shape = shape;
		pdirty = 1;
	}
}

static void ptr_hide(void)
{
	int pl, r, i;

	if (!pvis || headless)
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
	const struct shape *s = &shapes[ptr_shape];
	int pl, r, i, c;

	if (pvis || headless)
		return;
	ptr_place(&psx, &psy);
	pshape = ptr_shape;
	for (pl = 0; pl < 4; pl++) {
		gc(4, pl);
		for (r = 0; r < 19 && psy + r < SH; r++)
			for (i = 0; i < 3 && (psx >> 3) + i < BPR; i++)
				psave[pl][r][i] = vga[(psy + r) * BPR + (psx >> 3) + i];
	}
	gc(4, 0);
	gc(1, 0xF);
	for (c = 0; c < 2; c++) {
		gc(0, c ? 15 : 0);
		for (r = 0; r < s->h && psy + r < SH; r++) {
			unsigned long bits = 0;
			for (i = 0; i < s->w; i++)
				if (s->rows[r][i] == (c ? 'O' : 'X'))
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
				t = *b;
				*b = t;
			}
		}
	}
	vga_reset();
	pvis = 1;
}

static int ptr_hits(const struct rect *r)
{
	return pvis && r->x0 < psx + 24 && r->x1 > (psx & ~7) &&
		r->y0 < psy + 19 && r->y1 > psy;
}

void pointer_moved(void)
{
	pdirty = 1;
}

/* ---- outline (window resizing): XOR, so drawing it twice removes it ---- */

static void xor_span(int x0, int x1, int y)
{
	int b;

	if (y < 0 || y >= SH)
		return;
	if (x0 < 0) x0 = 0;
	if (x1 > SW) x1 = SW;
	for (b = x0 >> 3; x0 < x1 && b <= (x1 - 1) >> 3; b++) {
		int lo = b * 8 > x0 ? b * 8 : x0, hi = b * 8 + 8 < x1 ? b * 8 + 8 : x1;
		u8 m = (0xFF >> (lo & 7)) & (u8)(0xFF << (8 - (hi - b * 8)));
		if (headless) {
			int pl;
			for (pl = 0; pl < 4; pl++)
				mem[pl][y * BPR + b] ^= m;
		} else {
			volatile u8 *p = vga + y * BPR + b;
			u8 t;
			gc(8, m);
			t = *p;
			*p = t;
		}
	}
}

static void xor_rect(int x, int y, int w, int h)
{
	int i;

	if (!headless) {
		gc(3, 0x18);	/* XOR */
		gc(0, 15);
		gc(1, 0xF);
	}
	for (i = 0; i < 2; i++) {
		xor_span(x, x + w, y + i);
		xor_span(x, x + w, y + h - 1 - i);
	}
	for (i = y + 2; i < y + h - 2; i++) {
		xor_span(x, x + 2, i);
		xor_span(x + w - 2, x + w, i);
	}
	if (!headless)
		vga_reset();
}

void scr_outline(int x, int y, int w, int h)
{
	int hid = pvis;

	if (suspended) {
		out_on = 0;	/* the outline goes with the screen */
		return;
	}
	ptr_hide();
	if (out_on)
		xor_rect(out_x, out_y, out_w, out_h);
	out_on = w > 0;
	out_x = x;
	out_y = y;
	out_w = w;
	out_h = h;
	if (out_on)
		xor_rect(x, y, w, h);
	if (hid)
		ptr_show();
}

/* ---- copying pictures to the screen ---- */

/* screen rectangle [x0,x1) x [y0,y1) from picture p, which covers it */
/*
 * Plain-coloured runs. Each byte of a picture written plane by plane
 * costs four VGA writes, and on the laptop's ISA bus those writes are
 * most of the time a paint takes (a whole screen is about 90 ms). Where
 * 32 or more pixels in a row are all one colour (a window's background,
 * the desktop, the empty part of a line of text), the VGA's set/reset
 * writes that colour to all four planes with one write per byte. Those
 * runs are written that way, row by row, then
 * the mixed bytes in between plane by plane, so the registers change a
 * few times per paint rather than at every run.
 *
 * It is OFF unless SXWIN_SOLID=1: on the laptop (sxwtest bench, Josh,
 * 2026-12-19) it was slower, a whole screen 138 ms against 120 plane by
 * plane and a screen of text 173 against 119. Finding the runs costs
 * more CPU there than the saved bus cycles give back; the VGA writes are
 * cheaper than the 1.4 us a cycle sxdemo's numbers suggested.
 */
static int solid_on = -1;
static struct mrun {
	short y, b0, b1;
} mruns[SH * (BPR / 4 + 2)];

static inline uint32_t ld32(const u8 *s)
{
	uint32_t v;

	memcpy(&v, s, 4);
	return v;
}

/* one solid run: colour c on bytes [i,j) of screen row y */
static void put_solid(int y, int i, int j, int c, int *sr, int *cur)
{
	int pl;

	if (headless) {
		for (pl = 0; pl < 4; pl++)
			memset(mem[pl] + y * BPR + i, (c >> pl) & 1 ? 0xFF : 0,
			       j - i);
		return;
	}
	if (!*sr) {
		mapmask(0xF);
		gc(1, 0xF);	/* set/reset on all planes */
		*sr = 1;
	}
	if (c != *cur) {
		gc(0, c);
		*cur = c;
	}
	/* the data doesn't matter: set/reset gives the colour */
	memset((void *)(vga + y * BPR + i), 0xFF, j - i);
}

/*
 * The whole bytes [b0,b1) of rows [y0,y1) from picture p. A 386SX runs
 * this loop for every byte painted, so it looks at four bytes (32
 * pixels) of each plane at a time: a run starts where all four planes
 * are all 0 or all 1 there, and goes on while the next four bytes of
 * each plane are the same.
 */
static void blit_mid(struct pic *p, int y0, int y1, int b0, int b1)
{
	int y, i, j, n = 0, k, pl, sr = 0, cur = -1;

	for (y = y0; y < y1; y++) {
		const u8 *s0, *s1, *s2, *s3;
		int m = -1;		/* start of the mixed run, if any */
		int off = (y - p->y) * p->bpr - p->bx;

		s0 = p->pl[0] + off;
		s1 = p->pl[1] + off;
		s2 = p->pl[2] + off;
		s3 = p->pl[3] + off;
		for (i = b0; i + 4 <= b1; ) {
			uint32_t a = ld32(s0 + i), b = ld32(s1 + i),
				 c = ld32(s2 + i), d = ld32(s3 + i);

			/* each plane all 0 (x + 1 = 1) or all 1 (x + 1 = 0) */
			if (((a + 1) | (b + 1) | (c + 1) | (d + 1)) > 1) {
				if (m < 0)
					m = i;
				i += 4;
				continue;
			}
			for (j = i + 4; j + 4 <= b1 && ld32(s0 + j) == a &&
			     ld32(s1 + j) == b && ld32(s2 + j) == c &&
			     ld32(s3 + j) == d; j += 4)
				;
			if (j + 4 > b1)	/* the last bytes of the row */
				while (j < b1 && s0[j] == (u8)a && s1[j] == (u8)b &&
				       s2[j] == (u8)c && s3[j] == (u8)d)
					j++;
			if (m >= 0) {
				mruns[n++] = (struct mrun){ y, m, i };
				m = -1;
			}
			put_solid(y, i, j, (a & 1) | (b & 1) << 1 |
				  (c & 1) << 2 | (d & 1) << 3, &sr, &cur);
			i = j;
		}
		if (i < b1 && m < 0)
			m = i;
		if (m >= 0)
			mruns[n++] = (struct mrun){ y, m, b1 };
	}
	if (sr)
		gc(1, 0);
	for (pl = 0; pl < 4; pl++) {
		const u8 *src = p->pl[pl] - p->y * p->bpr - p->bx;
		if (!headless)
			mapmask(1 << pl);
		for (k = 0; k < n; k++) {
			struct mrun *r = &mruns[k];
			u8 *d = headless ? mem[pl] + r->y * BPR :
				(u8 *)(vga + r->y * BPR);
			memcpy(d + r->b0, src + r->y * p->bpr + r->b0,
			       r->b1 - r->b0);
		}
	}
}

/* on, off, or (-1) as SXWIN_SOLID says */
void screen_set_solid(int on)
{
	solid_on = on < 0 ? -1 : on != 0;
}

static void blit_band(struct pic *p, int x0, int y0, int x1, int y1)
{
	int b0 = x0 >> 3, b1 = (x1 - 1) >> 3, pl, r;
	u8 lm = 0xFF >> (x0 & 7), rm = (u8)(0xFF << (7 - ((x1 - 1) & 7)));
	int mid0 = b0, mid1 = b1 + 1;	/* bytes copied whole */

	if (lm != 0xFF)
		mid0++;
	if (rm != 0xFF)
		mid1--;
	if (b0 == b1) {
		lm &= rm;
		mid0 = mid1 = b0;
		rm = 0;
		if (lm == 0xFF) {
			mid1 = b0 + 1;
			lm = 0;
		}
	}
	if (solid_on < 0)
		solid_on = getenv("SXWIN_SOLID") && *getenv("SXWIN_SOLID") == '1';
	if (solid_on && mid1 > mid0) {
		blit_mid(p, y0, y1, mid0, mid1);
		mid1 = mid0;	/* done: only the partial bytes are left */
	}
	for (pl = 0; pl < 4; pl++) {
		const u8 *src = p->pl[pl] + (y0 - p->y) * p->bpr - p->bx;
		if (headless) {
			u8 *dst = mem[pl] + y0 * BPR;
			int narrow = mid1 - mid0 < NARROW;
			if (narrow)
				copy_cols(dst + mid0, BPR, src + mid0, p->bpr,
					mid1 - mid0, y1 - y0, 0);
			for (r = y0; r < y1; r++, src += p->bpr, dst += BPR) {
				if (!narrow)
					copy8(dst + mid0, src + mid0, mid1 - mid0);
				if (lm != 0xFF && lm)
					dst[b0] = (dst[b0] & ~lm) | (src[b0] & lm);
				if (rm != 0xFF && rm)
					dst[b1] = (dst[b1] & ~rm) | (src[b1] & rm);
			}
			continue;
		}
		mapmask(1 << pl);
		if (mid1 > mid0 && mid0 == 0 && mid1 == BPR && p->bpr == BPR) {
			/* whole screen rows, picture rows as long: the band is
			 * one run in both, so one copy */
			copy8((void *)(vga + y0 * BPR), src, (y1 - y0) * BPR);
		} else if (mid1 > mid0) {
			const u8 *s = src + mid0;
			volatile u8 *d = vga + y0 * BPR + mid0;
			int n = mid1 - mid0;
			if (n < NARROW)
				copy_cols((void *)d, BPR, s, p->bpr, n, y1 - y0, 0);
			else
				for (r = y0; r < y1; r++, s += p->bpr, d += BPR)
					copy8((void *)d, s, n);
		}
		/* partial bytes: the bit mask keeps the other pixels (from
		 * the latches, loaded by reading the byte first) */
		if (lm != 0xFF && lm) {
			const u8 *s = src;
			volatile u8 *d = vga + y0 * BPR + b0;
			gc(8, lm);
			for (r = y0; r < y1; r++, s += p->bpr, d += BPR) {
				u8 t = *d;
				(void)t;
				*d = s[b0];
			}
			gc(8, 0xFF);
		}
		if (rm != 0xFF && rm) {
			const u8 *s = src;
			volatile u8 *d = vga + y0 * BPR + b1;
			gc(8, rm);
			for (r = y0; r < y1; r++, s += p->bpr, d += BPR) {
				u8 t = *d;
				(void)t;
				*d = s[b1];
			}
			gc(8, 0xFF);
		}
	}
	if (!headless)
		mapmask(0xF);
}

/*
 * Bands of BAND rows, each written in all four planes before the next:
 * plane by plane over a whole window, the screen showed each plane's
 * half-way colours for several frames (tens of milliseconds on the
 * laptop), which looked smeary. A band costs a few more port writes.
 */
#define BAND	16

static void blit(struct pic *p, int x0, int y0, int x1, int y1)
{
	int y;

	for (y = y0; y < y1; y += BAND)
		blit_band(p, x0, y, x1, y + BAND < y1 ? y + BAND : y1);
}

/*
 * Paint [x0,x1) x [y0,y1) from the windows from w down (w: a child of
 * the root, or NULL for the root's picture). Each pixel is written once:
 * the top window there draws its part, the rest is split into up to four
 * pieces for the windows under it.
 */
static void paint(int x0, int y0, int x1, int y1, struct win *w)
{
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > SW) x1 = SW;
	if (y1 > SH) y1 = SH;
	if (x0 >= x1 || y0 >= y1)
		return;
	for (; w; w = w->sib) {
		int ix0, iy0, ix1, iy1, ox, oy, ow, oh;
		if (!w->mapped || w->inputonly || !w->pic.pl[0])
			continue;
		ox = w->x - w->border;
		oy = w->y - w->border;
		ow = w->w + 2 * w->border;
		oh = w->h + 2 * w->border;
		ix0 = x0 > ox ? x0 : ox;
		iy0 = y0 > oy ? y0 : oy;
		ix1 = x1 < ox + ow ? x1 : ox + ow;
		iy1 = y1 < oy + oh ? y1 : oy + oh;
		if (ix0 >= ix1 || iy0 >= iy1)
			continue;
		blit(&w->pic, ix0, iy0, ix1, iy1);
		paint(x0, y0, x1, iy0, w->sib);
		paint(x0, iy1, x1, y1, w->sib);
		paint(x0, iy0, ix0, iy1, w->sib);
		paint(ix1, iy0, x1, iy1, w->sib);
		return;
	}
	blit(&root->pic, x0, y0, x1, y1);
}

void damage(int x0, int y0, int x1, int y1)
{
	int i;

	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > SW) x1 = SW;
	if (y1 > SH) y1 = SH;
	if (x0 >= x1 || y0 >= y1)
		return;
	for (i = 0; i < ndmg; i++) {
		struct rect *d = &dmg[i];
		/* inside one we have, or the same rows/columns next to it */
		if (x0 >= d->x0 && x1 <= d->x1 && y0 >= d->y0 && y1 <= d->y1)
			return;
		if (x0 <= d->x0 && x1 >= d->x1 && y0 <= d->y0 && y1 >= d->y1) {
			*d = (struct rect){ x0, y0, x1, y1 };
			return;
		}
	}
	if (ndmg == MAXDAMAGE) {
		/* too many: one rectangle around them all */
		struct rect *d = &dmg[0];
		for (i = 1; i < ndmg; i++) {
			if (dmg[i].x0 < d->x0) d->x0 = dmg[i].x0;
			if (dmg[i].y0 < d->y0) d->y0 = dmg[i].y0;
			if (dmg[i].x1 > d->x1) d->x1 = dmg[i].x1;
			if (dmg[i].y1 > d->y1) d->y1 = dmg[i].y1;
		}
		ndmg = 1;
	}
	dmg[ndmg++] = (struct rect){ x0, y0, x1, y1 };
}

/* paint what changed and put the pointer where the mouse is */
void screen_update(void)
{
	int i, hide = 0, outline = out_on;

	if (suspended || (!ndmg && !pdirty))
		return;
	for (i = 0; i < ndmg; i++)
		if (ptr_hits(&dmg[i]))
			hide = 1;
	if (pdirty && ptr_stale())
		hide = 1;
	if (hide)
		ptr_hide();
	if (outline && ndmg)
		xor_rect(out_x, out_y, out_w, out_h);
	for (i = 0; i < ndmg; i++)
		paint(dmg[i].x0, dmg[i].y0, dmg[i].x1, dmg[i].y1, root->child);
	if (outline && ndmg)
		xor_rect(out_x, out_y, out_w, out_h);
	ndmg = 0;
	pdirty = 0;
	ptr_show();
}

/* is there damage not yet painted? */
int screen_pending(void)
{
	return suspended ? 0 : ndmg;
}

/* move the pointer only, leaving damage for a later screen_update */
void screen_pointer(void)
{
	if (!pdirty || suspended)
		return;
	if (ptr_stale() || !pvis) {
		ptr_hide();
		ptr_show();
	}
	pdirty = 0;
}

void screen_paint_all(void)
{
	damage(0, 0, SW, SH);
	pdirty = 1;
	screen_update();
}

/* ---- moving a window inside video memory ---- */

static void latch_copy(int sx, int sy, int dx, int dy, int nb, int h)
{
	int back = dy > sy || (dy == sy && dx > sx), r, i, pl;

	if (headless) {
		for (pl = 0; pl < 4; pl++)
			for (r = 0; r < h; r++) {
				int rr = back ? h - 1 - r : r;
				memmove(mem[pl] + (dy + rr) * BPR + dx,
					mem[pl] + (sy + rr) * BPR + sx, nb);
			}
		return;
	}
	/*
	 * One movsb a byte: its read loads the latches with all four
	 * planes and its write puts them back (write mode 1). Not movsw:
	 * a word read would leave only its second byte in the latches.
	 * A C loop here cost twice the bus time on the laptop's 386SX.
	 */
	gc(5, 1);
	mapmask(0xF);
	(void)i;
	for (r = 0; r < h; r++) {
		int rr = back ? h - 1 - r : r;
		void *s = (void *)(vga + (sy + rr) * BPR + sx);
		void *d = (void *)(vga + (dy + rr) * BPR + dx);
		int n = nb;
		if (back) {
			s = (u8 *)s + nb - 1;
			d = (u8 *)d + nb - 1;
			__asm__ volatile ("std; rep movsb; cld"
					  : "+S" (s), "+D" (d), "+c" (n) : : "memory");
		} else {
			__asm__ volatile ("cld; rep movsb"
					  : "+S" (s), "+D" (d), "+c" (n) : : "memory");
		}
	}
	gc(5, 0);
}

/*
 * Top-level window t has just moved; its outer rectangle was at (ox, oy).
 * If it can, copy it on the screen and paint only what changed around
 * it; returns 0 if the caller must repaint both places instead.
 */
int move_top(struct win *t, int ox, int oy)
{
	int w = t->w + 2 * t->border, h = t->h + 2 * t->border;
	int nx = t->x - t->border, ny = t->y - t->border;
	struct win *a;
	int b0, b1;

	if (((nx - ox) & 7) || ndmg || out_on || suspended)
		return 0;
	if (ox < 0 || oy < 0 || ox + w > SW || oy + h > SH ||
	    nx < 0 || ny < 0 || nx + w > SW || ny + h > SH)
		return 0;
	ptr_hide();
	b0 = ox >> 3;
	b1 = (ox + w - 1) >> 3;
	latch_copy(b0, oy, nx >> 3, ny, b1 - b0 + 1, h);
	/* the partial bytes at its sides carried other pixels along */
	if (nx & 7)
		damage(nx & ~7, ny, nx, ny + h);
	if ((nx + w) & 7)
		damage(nx + w, ny, (nx + w + 7) & ~7, ny + h);
	/* what it uncovered */
	if (ny > oy)
		damage(ox, oy, ox + w, ny < oy + h ? ny : oy + h);
	if (ny < oy)
		damage(ox, ny + h > oy ? ny + h : oy, ox + w, oy + h);
	{
		int ty0 = oy > ny ? oy : ny;
		int ty1 = oy + h < ny + h ? oy + h : ny + h;
		if (ty0 < ty1) {
			if (nx > ox)
				damage(ox, ty0, nx < ox + w ? nx : ox + w, ty1);
			if (nx < ox)
				damage(nx + w > ox ? nx + w : ox, ty0, ox + w, ty1);
		}
	}
	/* windows above it: the copy went over them */
	for (a = root->child; a && a != t; a = a->sib) {
		struct rect r;
		if (!a->mapped || a->inputonly)
			continue;
		r.x0 = a->x - a->border;
		r.y0 = a->y - a->border;
		r.x1 = a->x + a->w + a->border;
		r.y1 = a->y + a->h + a->border;
		if (r.x0 < (ox < nx ? ox : nx)) r.x0 = ox < nx ? ox : nx;
		if (r.y0 < (oy < ny ? oy : ny)) r.y0 = oy < ny ? oy : ny;
		if (r.x1 > (ox > nx ? ox : nx) + w) r.x1 = (ox > nx ? ox : nx) + w;
		if (r.y1 > (oy > ny ? oy : ny) + h) r.y1 = (oy > ny ? oy : ny) + h;
		if (r.x0 < r.x1 && r.y0 < r.y1)
			damage(r.x0 & ~7, r.y0, (r.x1 + 7) & ~7, r.y1);
	}
	pdirty = 1;
	return 1;
}

/*
 * A program's GrCopyArea inside top-level window t (a scroll), in screen
 * coordinates: s is copied to d. When t is not covered there, the copy
 * can also be done on the screen, all four planes at once with the
 * latches, instead of painting d again from the picture: 0.78 us a
 * byte on the laptop against 4 x 0.3, and no half-drawn colours.
 * scroll_ok says whether it can (before the picture is copied, so the
 * caller can paint what is waiting first); scroll_copy does it after.
 */
int scroll_ok(struct win *t, const struct rect *s, const struct rect *d)
{
	struct win *a;

	if (suspended || out_on || ((s->x0 - d->x0) & 7))
		return 0;
	if (s->x0 < 0 || s->y0 < 0 || s->x1 > SW || s->y1 > SH ||
	    d->x0 < 0 || d->y0 < 0 || d->x1 > SW || d->y1 > SH)
		return 0;
	if (((d->x0 + 7) >> 3) >= (d->x1 >> 3) || d->y0 >= d->y1)
		return 0;		/* no whole byte to copy */
	/* in t's picture, and nothing above t over either place */
	if (s->x0 < t->x - t->border || s->y0 < t->y - t->border ||
	    s->x1 > t->x + t->w + t->border || s->y1 > t->y + t->h + t->border)
		return 0;
	for (a = root->child; a && a != t; a = a->sib) {
		struct rect r;
		if (!a->mapped || a->inputonly)
			continue;
		r.x0 = a->x - a->border;
		r.y0 = a->y - a->border;
		r.x1 = a->x + a->w + a->border;
		r.y1 = a->y + a->h + a->border;
		if ((r.x0 < s->x1 && r.x1 > s->x0 && r.y0 < s->y1 && r.y1 > s->y0) ||
		    (r.x0 < d->x1 && r.x1 > d->x0 && r.y0 < d->y1 && r.y1 > d->y0))
			return 0;
	}
	return !a ? 0 : 1;	/* t not among the root's children: no */
}

void scroll_copy(const struct rect *s, const struct rect *d)
{
	int b0 = (d->x0 + 7) >> 3, b1 = d->x1 >> 3;
	struct rect u;

	u.x0 = s->x0 < d->x0 ? s->x0 : d->x0;
	u.y0 = s->y0 < d->y0 ? s->y0 : d->y0;
	u.x1 = s->x1 > d->x1 ? s->x1 : d->x1;
	u.y1 = s->y1 > d->y1 ? s->y1 : d->y1;
	if (ptr_hits(&u)) {
		ptr_hide();
		pdirty = 1;
	}
	latch_copy(b0 + ((s->x0 - d->x0) >> 3), s->y0, b0, d->y0, b1 - b0,
		   d->y1 - d->y0);
	/* the partial bytes at the sides come from the picture */
	if (d->x0 < b0 * 8)
		damage(d->x0, d->y0, b0 * 8, d->y1);
	if (d->x1 > b1 * 8)
		damage(b1 * 8, d->y0, d->x1, d->y1);
}

/* ---- screen shots ---- */

void screen_shot(const char *path)
{
	FILE *f = fopen(path, "wb");
	static u8 row[4][BPR];
	int x, y, pl, hid = pvis;
	/* SXWIN_SHOTPTR=1: a headless shot shows the pointer too (tests) */
	int sptr = headless && getenv("SXWIN_SHOTPTR") &&
		*getenv("SXWIN_SHOTPTR") == '1';

	if (!f)
		return;
	if (suspended) {
		fclose(f);
		return;
	}
	ptr_hide();
	fprintf(f, "P6\n%d %d\n255\n", SW, SH);
	for (y = 0; y < SH; y++) {
		for (pl = 0; pl < 4; pl++) {
			if (headless) {
				memcpy(row[pl], mem[pl] + y * BPR, BPR);
			} else {
				gc(4, pl);
				for (x = 0; x < BPR; x++)
					row[pl][x] = vga[y * BPR + x];
			}
		}
		for (x = 0; x < SW; x++) {
			int v = 0;
			for (pl = 0; pl < 4; pl++)
				if (row[pl][x >> 3] & (0x80 >> (x & 7)))
					v |= 1 << pl;
			if (sptr) {
				/* headless: the pointer goes in the picture only */
				const struct shape *s = &shapes[ptr_shape];
				int px, py;
				ptr_place(&px, &py);
				if (x >= px && x < px + s->w && y >= py &&
				    y < py + s->h && s->rows[y - py][x - px] != '.')
					v = s->rows[y - py][x - px] == 'O' ? 15 : 0;
			}
			fwrite(sx_palette[v], 1, 3, f);
		}
	}
	if (!headless)
		gc(4, 0);
	fclose(f);
	if (hid)
		ptr_show();
}
