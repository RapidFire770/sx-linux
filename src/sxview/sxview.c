/*
 * sxview - the Image Viewer: shows a picture (JPEG, PNG, BMP, GIF, PGM or
 * PPM), zooms in and out, moves around in it and prints it.
 *
 *   sxview [FILE]      the window, with FILE or with the Open list
 *   sxview -T FILE     no window: read FILE, draw a 640x450 view of it
 *                      and say how long each step took
 *
 * Mouse: drag the picture to move it, the wheel zooms in and out where
 * the pointer is, a double-click zooms in there and the right button
 * zooms out. Keys: + and - zoom, F fits the picture in the window, 1 is
 * 100%, the arrows, Page Up/Down, Home and End move, O opens, P prints.
 * When the picture is bigger than the view, an overview sits in the
 * bottom right corner: the whole picture in white and the part in view
 * as an outline. A click or a drag in it moves the outline, and the view
 * goes there when the button comes up.
 *
 * Pictures: JPEGs go through TJpgDec (tjpgd.c), which decodes a block at
 * a time and can make the picture 2, 4 or 8 times smaller as it goes, so
 * a scan or a photo much bigger than the memory we want to spend is read
 * at the size that fits (BASE_MAX bytes). The rest (and progressive
 * JPEGs, which TJpgDec can't read) go through stb_image, whole, then are
 * made smaller. Below that "base" picture are halved copies of it (each
 * pixel the mean of four), so a zoomed-out view samples a copy close to
 * its own size instead of skipping pixels of a big one.
 *
 * The screen has 16 colours: grey pixels are dithered between its four
 * greys, coloured ones to the nearest of the 16 after an ordered (Bayer)
 * dither. The dither follows the picture, not the window, so a part
 * copied on the screen when the picture moves (GrCopyArea) still fits
 * the newly drawn edge. The view is kept as one colour number a pixel
 * (fb) and sent with GrArea.
 *
 * Print hands the file to the Print window (sxprint), so the PC's printer
 * prints the picture itself, at its own resolution.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2. tjpgd.c is ChaN's
 * TJpgDec R0.03, stb_image.h is Sean Barrett's (public domain).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include "nano-X.h"
#include "common.h"
#include "../sxdesk/sxtheme.h"
#include "tjpgd.h"

#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_PNM
#define STBI_ONLY_JPEG
#define STBI_NO_SIMD
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_MAX_DIMENSIONS	(1 << 15)
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#ifndef BINDIR
#define BINDIR		"/usr/bin/"
#endif
#define SXPRINT		BINDIR "sxprint"

#define BASE_MAX	(3L << 20)	/* bytes for the biggest copy */
#define RAW_MAX		(6L << 20)	/* stb_image: the whole picture */

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define BG_COLOUR	8		/* around the picture: dark grey */

#define TB_H		27		/* the tool bar */
#define BTN_Y		3
#define BTN_H		21
#define OV_SIZE		96		/* the overview: its longer side */
#define OV_PAD		6		/* and the panel around it */
#define JUMP_ROWS	32		/* a view drawn anew is shown in such bands */
#define C_OUTLINE	GR_RGB(0, 0, 255)
#define ROW_H		16		/* the Open list */
#define LIST_TOP	(TB_H + 22)

static GR_WINDOW_ID win;
static GR_GC_ID gc;
static int font_h = 13;
/* a window that leaves room for others on the 640 x 480 screen */
static int win_w = 480, win_h = 340;

/*
 * Zoom steps wait until the wheel (or the + and - keys) stops for
 * ZOOM_WAIT ms: the tool bar shows each new percentage at once, and the
 * picture is drawn (and perhaps read again with more detail) only for
 * the last one. Drawing every step on the way made it hard to see where
 * the zoom would end.
 */
#define ZOOM_WAIT	350
static int zpend;		/* a zoom is waiting */
static double zpend_z;		/* its zoom */
static int zpend_x, zpend_y;	/* the view point it keeps in place */

/* ---------- the picture ---------- */

struct level {
	int w, h;
	unsigned char *px;	/* bpp bytes a pixel */
};

#define MAXLV	12
static struct level lv[MAXLV];
static int nlv;
static int img_w, img_h;	/* the file's own size */
static int bpp;			/* 1 grey, 3 colour */
static double base_s;		/* lv[0] pixels per picture pixel */
static char path[512];		/* the picture shown */
static char msg[96];		/* what the tool bar says */

/* ---------- the view ---------- */

static double zoom = 1;		/* screen pixels per picture pixel */
static int fit = 1;		/* follow the window's size */
static long px, py;		/* the view's corner in the zoomed picture */
static int vw, vh;		/* the view: under the tool bar */
static unsigned char *fb;	/* vw x vh colour numbers */
static int *colx;		/* per view column: x in the level, or -1 */

/* the overview, in the view's bottom right corner */
static int ov_on;		/* the picture doesn't fit the view */
static int ov_x, ov_y;		/* the panel's corner in the view */
static int ov_w, ov_h;		/* the white picture's size in it */
static int ov_rx, ov_ry, ov_rw, ov_rh;	/* the outline as last drawn */
static int ov_drag;		/* the outline is dragged; the view waits */
static long ov_px, ov_py;	/* where it would take the view's corner */

/* ---------- the Open list ---------- */

struct ent {
	char name[256];
	int dir;
};
static int listing;		/* the Open list is showing */
static char ldir[512];
static struct ent *ents;
static int nents, lsel, ltop;

static void draw_all(void);
static void render_all(void);

/* ---------- small drawing helpers ---------- */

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

/* ---------- the tool bar ---------- */

enum { B_OPEN, B_PRINT, B_IN, B_OUT, B_FIT, B_100, NBTN };
static const char *const btn_label[NBTN] = {
	"Open", "Print", "Zoom in", "Zoom out", "Fit", "100%"
};
static int btn_w[NBTN];		/* each label's width plus a margin */

static int btn_x(int i)
{
	int x = 4, k;

	for (k = 0; k < i; k++)
		x += btn_w[k] + (k == B_PRINT ? 12 : 4);
	return x;
}

static int btn_on(int i)
{
	if (i == B_OPEN)
		return 1;
	return nlv > 0 && !listing;
}

static void draw_button(int i)
{
	int x = btn_x(i), wd = btn_w[i], on = btn_on(i);
	const char *l = btn_label[i];

	fill(C_FACE, x, BTN_Y, wd, BTN_H);
	box3d(x, BTN_Y, wd, BTN_H, C_WHITE, C_BLACK);
	box3d(x + 1, BTN_Y + 1, wd - 2, BTN_H - 2, C_FACE, C_DKGRAY);
	if (!on)
		text(C_WHITE, x + (wd - text_width(l)) / 2 + 1,
		     BTN_Y + (BTN_H - font_h) / 2 + 1, l);
	text(on ? C_BLACK : C_DKGRAY, x + (wd - text_width(l)) / 2,
	     BTN_Y + (BTN_H - font_h) / 2, l);
}

static void draw_toolbar(void)
{
	char buf[128];
	int i, x = btn_x(NBTN - 1) + btn_w[NBTN - 1] + 10;

	fill(C_FACE, 0, 0, win_w, TB_H);
	line(C_WHITE, 0, 0, win_w - 1, 0);
	line(C_DKGRAY, 0, TB_H - 2, win_w - 1, TB_H - 2);
	line(C_BLACK, 0, TB_H - 1, win_w - 1, TB_H - 1);
	for (i = 0; i < NBTN; i++)
		draw_button(i);
	if (msg[0])
		snprintf(buf, sizeof(buf), "%s", msg);
	else if (nlv && !listing)
		snprintf(buf, sizeof(buf), "%d%%   %d x %d",
			 (int)((zpend ? zpend_z : zoom) * 100 + 0.5), img_w, img_h);
	else
		buf[0] = 0;
	/* cut to what fits */
	while (buf[0] && x + text_width(buf) > win_w - 4)
		buf[strlen(buf) - 1] = 0;
	text(C_BLACK, x, (TB_H - font_h) / 2, buf);
}

static void say(const char *s)
{
	snprintf(msg, sizeof(msg), "%s", s);
	draw_toolbar();
	GrFlush();
}

static void set_title(void)
{
	char t[300];
	const char *b = strrchr(path, '/');

	if (nlv)
		snprintf(t, sizeof(t), "Image Viewer - %s", b ? b + 1 : path);
	else
		snprintf(t, sizeof(t), "Image Viewer");
	GrSetWindowTitle(win, t);
}

/* ---------- colours ---------- */

static const unsigned char bayer[4][4] = {
	{ 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 }
};
static unsigned char glut[16][256];	/* dither step, grey -> colour */
static unsigned char clut[4096];	/* r>>4, g>>4, b>>4 -> colour */
static unsigned char dlut[16][256];	/* dither step, r, g or b -> its 4 bits */

static void make_luts(void)
{
	/* the screen's greys: black 0, grey 8 (128), silver 7 (192), white 15 */
	static const int gv[4] = { 0, 128, 192, 255 }, gc_[4] = { 0, 8, 7, 15 };
	int v, t, i;

	for (v = 0; v < 256; v++) {
		/* paper in a scan is seldom quite white: without this its
		 * page would be speckled with grey */
		int u = v >= 236 ? 255 : v <= 12 ? 0 : v;
		int k = u < 128 ? 0 : u < 192 ? 1 : 2;
		int f = (u - gv[k]) * 16 / (gv[k + 1] - gv[k]);
		for (t = 0; t < 16; t++)
			glut[t][v] = f > t ? gc_[k + 1] : gc_[k];
	}
	for (i = 0; i < 4096; i++) {
		int r = ((i >> 8) << 4) + 8, g = (((i >> 4) & 15) << 4) + 8;
		int b = ((i & 15) << 4) + 8;
		clut[i] = sx_pixel(GR_RGB(r, g, b));
	}
	for (t = 0; t < 16; t++)
		for (v = 0; v < 256; v++) {
			i = v + (t * 2 - 15) * 4;
			dlut[t][v] = (i < 0 ? 0 : i > 255 ? 255 : i) >> 4;
		}
}

/* ---------- loading ---------- */

static void free_picture(void)
{
	int i;

	for (i = 0; i < nlv; i++)
		free(lv[i].px);
	nlv = 0;
}

/* the halved copies under lv[0] */
static void make_levels(void)
{
	while (nlv < MAXLV) {
		struct level *a = &lv[nlv - 1], *b = &lv[nlv];
		int x, y, c;
		if (a->w <= 64 && a->h <= 64)
			break;
		b->w = (a->w + 1) / 2;
		b->h = (a->h + 1) / 2;
		b->px = malloc((size_t)b->w * b->h * bpp);
		if (!b->px)
			break;
		for (y = 0; y < b->h; y++) {
			int y0 = 2 * y, y1 = 2 * y + 1 < a->h ? 2 * y + 1 : 2 * y;
			const unsigned char *r0 = a->px + (size_t)y0 * a->w * bpp;
			const unsigned char *r1 = a->px + (size_t)y1 * a->w * bpp;
			unsigned char *o = b->px + (size_t)y * b->w * bpp;
			for (x = 0; x < b->w; x++) {
				int x0 = 2 * x, x1 = 2 * x + 1 < a->w ? 2 * x + 1 : 2 * x;
				for (c = 0; c < bpp; c++)
					*o++ = (r0[x0 * bpp + c] + r0[x1 * bpp + c] +
						r1[x0 * bpp + c] + r1[x1 * bpp + c] + 2) >> 2;
			}
		}
		nlv++;
	}
}

/* TJpgDec's input: the file */
static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n)
{
	FILE *f = jd->device;

	if (buf)
		return fread(buf, 1, n, f);
	return fseek(f, (long)n, SEEK_CUR) ? 0 : n;
}

/*
 * A JPEG is read at the reduction it needs (TJpgDec makes 1/2, 1/4 and
 * 1/8 as it decodes, and a smaller one is much quicker on a 386SX): first
 * just enough for the window, then again with more detail when the zoom
 * asks for it. The tool bar shows how far a read is, and Esc stops it.
 */
static int jpg;			/* the picture is a JPEG read by TJpgDec */
static int jpg_sc;		/* lv[0] is 1/(1 << jpg_sc) of it */
static int jpg_minsc;		/* the most detail that fits BASE_MAX */
static struct level *jdst;	/* where the read goes */
static const char *jlabel;	/* tool bar text while reading, or NULL */
static int jlast_top, jstop;
static double jlast_t;
static GR_EVENT pending_size;	/* a resize that came during a read */
static int have_pending_size;

static double now_s(void);
static void expose(GR_EVENT_EXPOSURE *e);

/* events during a read: Esc stops it, the rest waits or is dropped */
static void read_events(void)
{
	GR_EVENT ev;

	for (;;) {
		GrCheckNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_NONE:
			return;
		case GR_EVENT_TYPE_KEY_DOWN:
			if (ev.keystroke.ch == MWKEY_ESCAPE)
				jstop = 1;
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			GrClose();
			exit(0);
		case GR_EVENT_TYPE_EXPOSURE:
			expose(&ev.exposure);
			break;
		case GR_EVENT_TYPE_UPDATE:
			if (ev.update.wid == win && ev.update.utype == GR_UPDATE_SIZE) {
				pending_size = ev;
				have_pending_size = 1;
			}
			break;
		}
	}
}

/* TJpgDec's output: a block of RGB pixels into jdst */
static int jpg_out(JDEC *jd, void *bitmap, JRECT *r)
{
	const unsigned char *s = bitmap;
	struct level *L = jdst;
	int x, y, w = r->right - r->left + 1;

	(void)jd;
	/* once a row of blocks: half a second since the last look? */
	if (jlabel && r->top != jlast_top) {
		double t;
		jlast_top = r->top;
		t = now_s();
		if (t - jlast_t >= 0.5) {
			char b[96];
			jlast_t = t;
			snprintf(b, sizeof(b), "%s %d%%   Esc stops", jlabel,
				 (int)((long)r->top * 100 / L->h));
			say(b);
			read_events();
			if (jstop)
				return 0;
		}
	}
	for (y = r->top; y <= r->bottom; y++) {
		if (y >= L->h) {
			s += w * 3;
			continue;
		}
		for (x = r->left; x <= r->right; x++, s += 3) {
			unsigned char *o;
			if (x >= L->w)
				continue;
			o = L->px + ((size_t)y * L->w + x) * bpp;
			o[0] = s[0];
			if (bpp == 3) {
				o[1] = s[1];
				o[2] = s[2];
			}
		}
	}
	return 1;
}

/* the reduction for a zoom: the smallest with at least 1/1.25 of a
 * pixel per screen pixel, but no more detail than BASE_MAX allows */
static int want_sc(double z)
{
	int sc;

	for (sc = 3; sc > jpg_minsc; sc--)
		if (1.25 / (1 << sc) >= z)
			break;
	return sc;
}

/* read the JPEG at 1/(1 << sc) into *out: 1 done, 0 failed (err says
 * why), -1 not one TJpgDec reads (progressive), -2 stopped with Esc */
static int jpeg_read(const char *file, int sc, struct level *out,
		     const char *label, char *err, size_t errlen)
{
	static unsigned char pool[32768];
	JDEC jd;
	JRESULT rc;
	FILE *f = fopen(file, "rb");

	if (!f) {
		snprintf(err, errlen, "Can't open it");
		return 0;
	}
	rc = jd_prepare(&jd, jpg_in, pool, sizeof(pool), f);
	if (rc != JDR_OK) {
		fclose(f);
		if (rc == JDR_FMT3)
			return -1;
		snprintf(err, errlen, "It isn't a JPEG this viewer can read");
		return 0;
	}
	out->w = (jd.width + (1 << sc) - 1) >> sc;
	out->h = (jd.height + (1 << sc) - 1) >> sc;
	out->px = calloc((size_t)out->w * out->h, bpp);
	if (!out->px) {
		fclose(f);
		snprintf(err, errlen, "Not enough memory");
		return 0;
	}
	jdst = out;
	jlabel = win ? label : NULL;
	jstop = 0;
	jlast_top = -1;
	jlast_t = now_s();
	rc = jd_decomp(&jd, jpg_out, sc);
	jlabel = NULL;
	fclose(f);
	if (rc == JDR_INTR && jstop) {
		free(out->px);
		out->px = NULL;
		return -2;
	}
	if (rc != JDR_OK && rc != JDR_INP) {	/* a cut file shows what it has */
		free(out->px);
		out->px = NULL;
		snprintf(err, errlen, "The JPEG is damaged");
		return 0;
	}
	return 1;
}

/* a JPEG through TJpgDec, with just enough detail for the window */
static int load_jpeg(const char *file, const char *label, char *err, size_t errlen)
{
	static unsigned char pool[32768];
	JDEC jd;
	JRESULT rc;
	FILE *f = fopen(file, "rb");
	double z;
	int sc, r;

	if (!f) {
		snprintf(err, errlen, "Can't open it");
		return 0;
	}
	rc = jd_prepare(&jd, jpg_in, pool, sizeof(pool), f);
	fclose(f);
	if (rc != JDR_OK) {
		if (rc == JDR_FMT3)
			return -1;
		snprintf(err, errlen, "It isn't a JPEG this viewer can read");
		return 0;
	}
	img_w = jd.width;
	img_h = jd.height;
	bpp = jd.ncomp == 1 ? 1 : 3;
	for (sc = 0; sc <= 3; sc++) {
		long w = (img_w + (1 << sc) - 1) >> sc, h = (img_h + (1 << sc) - 1) >> sc;
		if (w * h * bpp <= BASE_MAX)
			break;
	}
	if (sc > 3) {
		snprintf(err, errlen, "The picture is too big (%d x %d)", img_w, img_h);
		return 0;
	}
	jpg_minsc = sc;
	z = (double)vw / img_w < (double)vh / img_h ? (double)vw / img_w :
		(double)vh / img_h;
	sc = want_sc(z > 1 ? 1 : z);
	r = jpeg_read(file, sc, &lv[0], label, err, errlen);
	if (r != 1)
		return r;
	nlv = 1;
	jpg = 1;
	jpg_sc = sc;
	base_s = 1.0 / (1 << sc);
	return 1;
}

/* the rest through stb_image, made smaller to fit BASE_MAX */
static int load_stb(const char *file, char *err, size_t errlen)
{
	int w, h, comp, d, x, y, c;
	unsigned char *data;

	if (!stbi_info(file, &w, &h, &comp)) {
		snprintf(err, errlen, "It isn't a picture this viewer can show");
		return 0;
	}
	if ((long)w * h * comp > RAW_MAX) {
		snprintf(err, errlen, "The picture is too big (%d x %d)", w, h);
		return 0;
	}
	data = stbi_load(file, &w, &h, &comp, 0);
	if (!data) {
		snprintf(err, errlen, "It can't be read (%s)", stbi_failure_reason());
		return 0;
	}
	img_w = w;
	img_h = h;
	bpp = comp <= 2 ? 1 : 3;
	for (d = 1; (long)((w + d - 1) / d) * ((h + d - 1) / d) * bpp > BASE_MAX; d++)
		;
	lv[0].w = (w + d - 1) / d;
	lv[0].h = (h + d - 1) / d;
	lv[0].px = malloc((size_t)lv[0].w * lv[0].h * bpp);
	if (!lv[0].px) {
		stbi_image_free(data);
		snprintf(err, errlen, "Not enough memory");
		return 0;
	}
	/* each pixel the mean of its d x d, over white where there is
	 * transparency */
	for (y = 0; y < lv[0].h; y++)
		for (x = 0; x < lv[0].w; x++) {
			long sum[3] = { 0, 0, 0 };
			int n = 0, i, j;
			for (j = y * d; j < y * d + d && j < h; j++)
				for (i = x * d; i < x * d + d && i < w; i++) {
					const unsigned char *s = data + ((size_t)j * w + i) * comp;
					int a = (comp == 2 || comp == 4) ? s[comp - 1] : 255;
					for (c = 0; c < bpp; c++) {
						int v = s[comp <= 2 ? 0 : c];
						sum[c] += (v * a + 255 * (255 - a)) / 255;
					}
					n++;
				}
			for (c = 0; c < bpp; c++)
				lv[0].px[((size_t)y * lv[0].w + x) * bpp + c] = sum[c] / n;
		}
	stbi_image_free(data);
	nlv = 1;
	base_s = 1.0 / d;
	return 1;
}

static int is_jpeg(const char *file)
{
	unsigned char m[3] = { 0, 0, 0 };
	FILE *f = fopen(file, "rb");

	if (!f)
		return 0;
	if (fread(m, 1, 3, f) != 3)
		m[0] = 0;
	fclose(f);
	return m[0] == 0xFF && m[1] == 0xD8 && m[2] == 0xFF;
}

static void open_picture(const char *file)
{
	char err[96], note[120];
	const char *b = strrchr(file, '/');
	int ok;

	snprintf(note, sizeof(note), "Opening %s...", b ? b + 1 : file);
	listing = 0;
	say(note);
	free_picture();
	jpg = 0;
	err[0] = 0;
	ok = is_jpeg(file) ? load_jpeg(file, note, err, sizeof(err)) : 0;
	if (ok == -2)
		snprintf(err, sizeof(err), "stopped");
	else if (ok < 0 || (!ok && !err[0]))
		ok = load_stb(file, err, sizeof(err));
	if (ok != 1) {
		snprintf(msg, sizeof(msg), "%s: %s", b ? b + 1 : file, err);
		path[0] = 0;
		set_title();
		draw_all();
		return;
	}
	make_levels();
	snprintf(path, sizeof(path), "%s", file);
	msg[0] = 0;
	fit = 1;
	set_title();
	render_all();
	draw_all();
}

/* ---------- drawing the picture ---------- */

/* the zoom that shows all of it, never bigger than 100% */
static double fit_zoom(void)
{
	double zx = (double)vw / img_w, zy = (double)vh / img_h, z = zx < zy ? zx : zy;

	return z > 1 ? 1 : z;
}

static long disp_w(void) { return (long)(img_w * zoom + 0.5); }
static long disp_h(void) { return (long)(img_h * zoom + 0.5); }

/* keep a corner in bounds; a picture smaller than the view sits in its
 * middle */
static void clamp_corner(long *x, long *y)
{
	long dw = disp_w(), dh = disp_h();

	if (dw <= vw)
		*x = -(vw - dw) / 2;
	else if (*x < 0)
		*x = 0;
	else if (*x > dw - vw)
		*x = dw - vw;
	if (dh <= vh)
		*y = -(vh - dh) / 2;
	else if (*y < 0)
		*y = 0;
	else if (*y > dh - vh)
		*y = dh - vh;
}

static void clamp_pan(void)
{
	clamp_corner(&px, &py);
}

/* the copy to sample: the smallest that still has a pixel per screen pixel */
static int pick_level(void)
{
	int l = 0;

	while (l + 1 < nlv && base_s / (1 << (l + 1)) >= zoom)
		l++;
	return l;
}

/* every 4th pixel of a row up to end, all with the same dither step t: on
 * the 386 the table's address then stays in a register */
static void render_grey(unsigned char *o, const int *cx, const int *end,
			const unsigned char *row, int t)
{
	const unsigned char *g = glut[t];

	for (; cx < end; cx += 4, o += 4)
		*o = g[row[*cx]];
}

static void render_colour(unsigned char *o, const int *cx, const int *end,
			  const unsigned char *row, int t)
{
	const unsigned char *d = dlut[t];

	for (; cx < end; cx += 4, o += 4) {
		const unsigned char *p = row + *cx;
		unsigned c = p[0];
		if (c == p[1] && c == p[2])
			*o = glut[t][c];
		else
			*o = clut[(d[c] << 4 | d[p[1]]) << 4 | d[p[2]]];
	}
}

/* view rows y0..y1, columns x0..x1 into fb. This is most of what a jump to
 * another part of the picture costs: check a change with callgrind. */
static void render(int x0, int y0, int x1, int y1)
{
	int l = pick_level(), x, y, xa, xb;
	const struct level *L = &lv[l];
	double s = base_s / (1 << l) / zoom;	/* level pixels per screen pixel */
	long dw = disp_w(), dh = disp_h();

	/* the columns that have picture in them */
	xa = px < -x0 ? (int)-px : x0;
	xb = px + x1 > dw ? (int)(dw - px) : x1;
	if (xa > x1)
		xa = x1;
	if (xb < xa)
		xb = xa;
	for (x = xa; x < xb; x++) {
		int lx = (int)((px + x + 0.5) * s);
		colx[x] = (lx >= L->w ? L->w - 1 : lx) * bpp;
	}
	for (y = y0; y < y1; y++) {
		long Y = py + y;
		unsigned char *o = fb + (size_t)y * vw;
		const unsigned char *bt = bayer[Y & 3];
		const unsigned char *row;
		int ly, i;
		if (Y < 0 || Y >= dh) {
			memset(o + x0, BG_COLOUR, x1 - x0);
			continue;
		}
		ly = (int)((Y + 0.5) * s);
		if (ly >= L->h)
			ly = L->h - 1;
		row = L->px + (size_t)ly * L->w * bpp;
		memset(o + x0, BG_COLOUR, xa - x0);
		memset(o + xb, BG_COLOUR, x1 - xb);
		for (i = xa; i < xa + 4; i++)
			(bpp == 1 ? render_grey : render_colour)(o + i,
				colx + i, colx + xb, row, bt[(px + i) & 3]);
	}
}

/* ---------- the overview ---------- */

/* does the picture need one, and how big: after a new zoom, view size or
 * picture. A view with little room keeps all of it for the picture. */
static void ov_layout(void)
{
	long dw = disp_w(), dh = disp_h();

	ov_on = 0;
	if (dw <= vw && dh <= vh)
		return;
	if (img_w >= img_h) {
		ov_w = OV_SIZE;
		ov_h = (int)((double)OV_SIZE * img_h / img_w + 0.5);
	} else {
		ov_h = OV_SIZE;
		ov_w = (int)((double)OV_SIZE * img_w / img_h + 0.5);
	}
	if (ov_w < 8) ov_w = 8;
	if (ov_h < 8) ov_h = 8;
	ov_x = vw - ov_w - 2 * OV_PAD;
	ov_y = vh - ov_h - 2 * OV_PAD;
	ov_on = ov_x >= vw / 2 && ov_y >= vh / 4;
}

/* one side of the outline: where a view of v pixels at p of d is on a
 * white side of o pixels */
static void ov_side(long p, int v, long d, int o, int *at, int *len)
{
	if (p < 0)
		p = 0;
	if (v > d)
		v = d;
	*len = (int)((double)v * o / d + 0.5);
	if (*len < 4)
		*len = 4;
	*at = (int)((double)p * o / d + 0.5);
	if (*at > o - *len)
		*at = o - *len;
}

/* the outline in colour col where it was last drawn */
static void ov_outline(GR_COLOR col)
{
	int x = ov_x + OV_PAD + ov_rx, y = TB_H + ov_y + OV_PAD + ov_ry;

	fill(col, x, y, ov_rw, 1);
	fill(col, x, y + ov_rh - 1, ov_rw, 1);
	fill(col, x, y + 1, 1, ov_rh - 2);
	fill(col, x + ov_rw - 1, y + 1, 1, ov_rh - 2);
}

/* the outline to where the view is now, or where a drag would take it */
static void ov_place(void)
{
	ov_side(ov_drag ? ov_px : px, vw, disp_w(), ov_w, &ov_rx, &ov_rw);
	ov_side(ov_drag ? ov_py : py, vh, disp_h(), ov_h, &ov_ry, &ov_rh);
}

static void ov_draw(void)
{
	int x = ov_x, y = TB_H + ov_y, w = ov_w + 2 * OV_PAD, h = ov_h + 2 * OV_PAD;

	box3d(x, y, w, h, C_WHITE, C_BLACK);
	fill(C_FACE, x + 1, y + 1, w - 2, OV_PAD - 2);
	fill(C_FACE, x + 1, y + h - OV_PAD + 1, w - 2, OV_PAD - 2);
	fill(C_FACE, x + 1, y + OV_PAD - 1, OV_PAD - 2, ov_h + 2);
	fill(C_FACE, x + w - OV_PAD + 1, y + OV_PAD - 1, OV_PAD - 2, ov_h + 2);
	box3d(x + OV_PAD - 1, y + OV_PAD - 1, ov_w + 2, ov_h + 2, C_DKGRAY, C_WHITE);
	fill(C_WHITE, x + OV_PAD, y + OV_PAD, ov_w, ov_h);
	ov_place();
	ov_outline(C_OUTLINE);
}

/* the view or the drag moved: only the outline changes */
static void ov_move(void)
{
	int x = ov_rx, y = ov_ry;

	if (!ov_on)
		return;
	ov_place();
	if (x == ov_rx && y == ov_ry)
		return;
	{
		int nx = ov_rx, ny = ov_ry;
		ov_rx = x;
		ov_ry = y;
		ov_outline(C_WHITE);
		ov_rx = nx;
		ov_ry = ny;
	}
	ov_outline(C_OUTLINE);
}

/* is this view point on the overview? */
static int ov_hit(int x, int y)
{
	return ov_on && !listing && nlv && x >= ov_x && y >= ov_y;
}

/* view rectangle x0..x1, y0..y1 from fb to the window, whatever is there */
static void show_part(int x0, int y0, int x1, int y1)
{
	if (x0 >= x1 || y0 >= y1)
		return;
	if (x0 == 0 && x1 == vw) {
		GrArea(win, gc, 0, TB_H + y0, vw, y1 - y0, fb + (size_t)y0 * vw,
		       MWPF_PALETTE);
	} else {
		int w = x1 - x0, y;
		unsigned char *t = malloc((size_t)w * (y1 - y0));
		if (!t)
			return;
		for (y = y0; y < y1; y++)
			memcpy(t + (size_t)(y - y0) * w, fb + (size_t)y * vw + x0, w);
		GrArea(win, gc, x0, TB_H + y0, w, y1 - y0, t, MWPF_PALETTE);
		free(t);
	}
}

/* the same, but not over the overview */
static void show_pic(int x0, int y0, int x1, int y1)
{
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > vw) x1 = vw;
	if (y1 > vh) y1 = vh;
	if (x0 >= x1 || y0 >= y1 || !fb)
		return;
	if (!ov_on || x1 <= ov_x || y1 <= ov_y) {
		show_part(x0, y0, x1, y1);
		return;
	}
	if (y0 < ov_y) {
		show_part(x0, y0, x1, ov_y);
		y0 = ov_y;
	}
	show_part(x0, y0, ov_x, y1);
}

/* a part of the view, the overview too if it is in it */
static void show(int x0, int y0, int x1, int y1)
{
	show_pic(x0, y0, x1, y1);
	if (ov_on && fb && nlv && x1 > ov_x && y1 > ov_y)
		ov_draw();
}

static void render_all(void)
{
	if (!fb)
		return;
	if (!nlv) {
		ov_on = 0;
		memset(fb, BG_COLOUR, (size_t)vw * vh);
		return;
	}
	if (fit)
		zoom = fit_zoom();
	ov_layout();
	clamp_pan();
	render(0, 0, vw, vh);
}

/* the view's size follows the window */
static void layout(void)
{
	vw = win_w;
	vh = win_h - TB_H;
	if (vh < 1)
		vh = 1;
	free(fb);
	free(colx);
	fb = malloc((size_t)vw * vh);
	colx = malloc(sizeof(int) * vw);
	if (!fb || !colx) {
		free(fb);
		free(colx);
		fb = NULL;
		colx = NULL;
	}
}

/* copy a part of the view on the screen: w x h pixels to (x, y) from
 * (x + dx, y + dy) */
static void copy_part(int x, int y, int w, int h, int dx, int dy)
{
	if (w > 0 && h > 0)
		GrCopyArea(win, gc, x, TB_H + y, w, h, win, x + dx,
			   TB_H + y + dy, MWROP_COPY);
}

/*
 * The view moved by (dx, dy): copy what stays on the screen. The overview
 * stays where it is, so the copy is done in two parts, the rows above it
 * and the columns left of it, in the order that doesn't overwrite what
 * the second still has to read; what was hidden under it comes from fb.
 */
static void copy_view(int dx, int dy)
{
	int x = dx < 0 ? -dx : 0, y = dy < 0 ? -dy : 0;
	int w = vw - abs(dx), h = vh - abs(dy), right = dx > 0 ? dx : 0, cut;

	if (!ov_on) {
		copy_part(x, y, w, h, dx, dy);
		return;
	}
	cut = dy > 0 ? ov_y - dy : ov_y;	/* first row of the lower part */
	if (cut < y)
		cut = y;
	if (dy < 0) {
		copy_part(x, cut, ov_x - right - x, y + h - cut, dx, dy);
		copy_part(x, y, w, cut - y, dx, dy);
	} else {
		copy_part(x, y, w, cut - y, dx, dy);
		copy_part(x, cut, ov_x - right - x, y + h - cut, dx, dy);
	}
	show_pic(ov_x - right > x ? ov_x - right : x, cut, x + w, y + h);
}

/* move the view to corner (nx, ny): copy what stays on the screen, draw
 * only the new edges */
static void pan_to(long nx, long ny)
{
	long ox = px, oy = py;
	int dx, dy, y;

	px = nx;
	py = ny;
	clamp_pan();
	dx = px - ox;
	dy = py - oy;
	if (!dx && !dy)
		return;
	if (dx >= vw || -dx >= vw || dy >= vh || -dy >= vh) {
		/* all new, about a second's work: show it as it comes */
		ov_move();
		for (y = 0; y < vh; y += JUMP_ROWS) {
			int y1 = y + JUMP_ROWS < vh ? y + JUMP_ROWS : vh;
			render(0, y, vw, y1);
			show_pic(0, y, vw, y1);
			GrFlush();
		}
		return;
	}
	/* fb and the window: the part that is still in view */
	if (dy > 0)
		memmove(fb, fb + (size_t)dy * vw, (size_t)(vh - dy) * vw);
	else if (dy < 0)
		memmove(fb + (size_t)-dy * vw, fb, (size_t)(vh + dy) * vw);
	if (dx)
		for (y = 0; y < vh; y++) {
			unsigned char *r = fb + (size_t)y * vw;
			if (dx > 0)
				memmove(r, r + dx, vw - dx);
			else
				memmove(r - dx, r, vw + dx);
		}
	copy_view(dx, dy);
	/* the new rows, then the new columns */
	if (dy > 0) {
		render(0, vh - dy, vw, vh);
		show_pic(0, vh - dy, vw, vh);
	} else if (dy < 0) {
		render(0, 0, vw, -dy);
		show_pic(0, 0, vw, -dy);
	}
	{
		int r0 = dy > 0 ? 0 : -dy, r1 = dy > 0 ? vh - dy : vh;
		if (dx > 0) {
			render(vw - dx, r0, vw, r1);
			show_pic(vw - dx, r0, vw, r1);
		} else if (dx < 0) {
			render(0, r0, -dx, r1);
			show_pic(0, r0, -dx, r1);
		}
	}
	ov_move();
}

/*
 * A press or drag in the overview, at view point (x, y): the outline's
 * middle goes there at once. The picture follows only when the button comes
 * up (ov_drop): drawing it takes the laptop a second or so, and doing that
 * at every step of the drag left the outline behind the pointer.
 */
static void ov_aim(int x, int y)
{
	x -= ov_x + OV_PAD;
	y -= ov_y + OV_PAD;
	ov_px = (long)((double)x * disp_w() / ov_w) - vw / 2;
	ov_py = (long)((double)y * disp_h() / ov_h) - vh / 2;
	clamp_corner(&ov_px, &ov_py);
	ov_drag = 1;
	ov_move();
}

/* the drag ends: the picture goes there, or the outline comes back */
static void ov_drop(int go)
{
	if (!ov_drag)
		return;
	ov_drag = 0;
	if (go)
		pan_to(ov_px, ov_py);
	ov_move();
}

/* a JPEG read smaller than the zoom wants: read it again with more
 * detail (the view at the old detail stays until the new one is in) */
static void more_detail(void)
{
	struct level n;
	char err[96], label[96];
	int sc, r;

	if (!jpg || !nlv || listing || !path[0])
		return;
	sc = want_sc(zoom);
	if (sc >= jpg_sc)
		return;
	snprintf(label, sizeof(label), "Reading more detail...");
	say(label);
	r = jpeg_read(path, sc, &n, label, err, sizeof(err));
	if (r != 1) {
		if (r == -2)
			msg[0] = 0;
		else
			snprintf(msg, sizeof(msg), "More detail: %s", err);
		draw_toolbar();
		return;
	}
	free_picture();
	lv[0] = n;
	nlv = 1;
	jpg_sc = sc;
	base_s = 1.0 / (1 << sc);
	make_levels();
	msg[0] = 0;
	render_all();
	show(0, 0, vw, vh);
	draw_toolbar();
}

/* a new zoom, keeping the picture point under view point (vx, vy) */
static void zoom_at(double nz, int vx, int vy)
{
	double X, Y;

	if (!nlv)
		return;
	if (nz > 16)
		nz = 16;
	if (nz < 1.0 / 64)
		nz = 1.0 / 64;
	zpend = 0;		/* this one wins over a waiting step */
	X = (px + vx) / zoom;
	Y = (py + vy) / zoom;
	zoom = nz;
	fit = 0;
	px = (long)(X * zoom) - vx;
	py = (long)(Y * zoom) - vy;
	render_all();
	show(0, 0, vw, vh);
	draw_toolbar();
	more_detail();
}

static const double steps[] = {
	1.0 / 16, 1.0 / 12, 1.0 / 8, 1.0 / 6, 1.0 / 4, 1.0 / 3, 1.0 / 2, 2.0 / 3,
	1, 1.5, 2, 3, 4, 6, 8, 12, 16
};
#define NSTEPS	(int)(sizeof(steps) / sizeof(steps[0]))

/* one step in or out from the zoom shown; drawn after ZOOM_WAIT */
static void zoom_step(int in, int vx, int vy)
{
	double z = zpend ? zpend_z : zoom;
	int i;

	if (!nlv)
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
	draw_toolbar();
}

/* draw the zoom that was waiting */
static void zoom_apply(void)
{
	if (zpend)
		zoom_at(zpend_z, zpend_x, zpend_y);
}

/* an event that is itself a zoom step, so the waiting zoom keeps waiting */
static int is_zoom_event(const GR_EVENT *ev)
{
	const GR_EVENT_BUTTON *b = &ev->button;
	int i;

	switch (ev->type) {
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
			return 1;
		for (i = B_IN; i <= B_OUT; i++)
			if (b->y >= BTN_Y && b->y < BTN_Y + BTN_H &&
			    b->x >= btn_x(i) && b->x < btn_x(i) + btn_w[i])
				return 1;
		return 0;
	}
	return 0;
}

/* ---------- the Open list ---------- */

static int is_picture_name(const char *n)
{
	static const char *const ext[] = {
		".jpg", ".jpeg", ".jpe", ".png", ".bmp", ".gif", ".pgm", ".ppm",
		".pbm", ".pnm"
	};
	const char *dot = strrchr(n, '.');
	unsigned i;

	if (!dot)
		return 0;
	for (i = 0; i < sizeof(ext) / sizeof(ext[0]); i++)
		if (!strcasecmp(dot, ext[i]))
			return 1;
	return 0;
}

static int ent_cmp(const void *a, const void *b)
{
	const struct ent *x = a, *y = b;

	if (x->dir != y->dir)
		return y->dir - x->dir;
	if (!strcmp(x->name, ".."))
		return -1;
	if (!strcmp(y->name, ".."))
		return 1;
	return strcasecmp(x->name, y->name);
}

static void read_dir(void)
{
	DIR *d = opendir(ldir);
	struct dirent *de;
	int cap = 0;

	free(ents);
	ents = NULL;
	nents = lsel = ltop = 0;
	if (!d)
		return;
	while ((de = readdir(d))) {
		char full[800];
		struct stat st;
		int dir;
		if (!strcmp(de->d_name, ".") || (!strcmp(de->d_name, "..") && !strcmp(ldir, "/")))
			continue;
		if (de->d_name[0] == '.' && strcmp(de->d_name, ".."))
			continue;
		snprintf(full, sizeof(full), "%s/%s", strcmp(ldir, "/") ? ldir : "", de->d_name);
		if (stat(full, &st) < 0)
			continue;
		dir = S_ISDIR(st.st_mode);
		if (!dir && !is_picture_name(de->d_name))
			continue;
		if (nents == cap) {
			struct ent *n = realloc(ents, sizeof(*ents) * (cap = cap ? cap * 2 : 64));
			if (!n)
				break;
			ents = n;
		}
		snprintf(ents[nents].name, sizeof(ents[nents].name), "%s", de->d_name);
		ents[nents].dir = dir;
		nents++;
	}
	closedir(d);
	qsort(ents, nents, sizeof(*ents), ent_cmp);
	/* start on the first picture */
	while (lsel < nents - 1 && ents[lsel].dir)
		lsel++;
	if (lsel < nents && ents[lsel].dir)
		lsel = 0;
}

static int list_rows(void)
{
	int n = (win_h - LIST_TOP - 4) / ROW_H;

	return n < 1 ? 1 : n;
}

static void draw_list(void)
{
	int i, rows = list_rows();
	char buf[600];

	fill(C_FACE, 0, TB_H, win_w, win_h - TB_H);
	snprintf(buf, sizeof(buf), "Look in: %s", ldir);
	text(C_BLACK, 6, TB_H + 4, buf);
	fill(C_WHITE, 4, LIST_TOP, win_w - 8, win_h - LIST_TOP - 4);
	box3d(3, LIST_TOP - 1, win_w - 6, win_h - LIST_TOP - 2, C_DKGRAY, C_WHITE);
	if (!nents) {
		text(C_DKGRAY, 10, LIST_TOP + 4, "No pictures or folders here.");
		return;
	}
	for (i = 0; i < rows && ltop + i < nents; i++) {
		const struct ent *e = &ents[ltop + i];
		int y = LIST_TOP + 2 + i * ROW_H, sel = ltop + i == lsel;
		if (sel)
			fill(C_SEL, 6, y, win_w - 12, ROW_H);
		if (!strcmp(e->name, ".."))
			snprintf(buf, sizeof(buf), "[Up one folder]");
		else
			snprintf(buf, sizeof(buf), e->dir ? "[%s]" : "%s", e->name);
		text(sel ? C_SELTEXT : C_BLACK, 10, y + (ROW_H - font_h) / 2, buf);
	}
}

static void list_show_sel(void)
{
	int rows = list_rows();

	if (lsel < 0)
		lsel = 0;
	if (lsel >= nents)
		lsel = nents - 1;
	if (lsel < 0)
		lsel = 0;
	if (lsel < ltop)
		ltop = lsel;
	if (lsel >= ltop + rows)
		ltop = lsel - rows + 1;
	if (ltop < 0)
		ltop = 0;
}

static void open_list(void)
{
	struct stat st;

	if (path[0]) {
		char *s;
		snprintf(ldir, sizeof(ldir), "%s", path);
		s = strrchr(ldir, '/');
		if (s && s != ldir)
			*s = 0;
		else
			strcpy(ldir, "/");
	} else if (!ldir[0]) {
		static char hs[200], hh[200];
		const char *start[] = { "/data/scans", "/data", hs, hh };
		const char *h = getenv("HOME");	/* whoever signed in */
		unsigned i;
		struct stat root;
		if (!h || h[0] != '/')
			h = "/root";
		snprintf(hs, sizeof(hs), "%s/scans", h);
		snprintf(hh, sizeof(hh), "%s", h);
		stat("/", &root);
		snprintf(ldir, sizeof(ldir), "%s", h);
		for (i = 0; i < sizeof(start) / sizeof(start[0]); i++)
			if (stat(start[i], &st) == 0 && S_ISDIR(st.st_mode) &&
			    (strncmp(start[i], "/data", 5) || st.st_dev != root.st_dev)) {
				strcpy(ldir, start[i]);
				break;
			}
	}
	listing = 1;
	msg[0] = 0;
	snprintf(msg, sizeof(msg), "Double-click a picture to open it");
	read_dir();
	draw_toolbar();
	draw_list();
}

static void close_list(void)
{
	if (!listing)
		return;
	listing = 0;
	msg[0] = 0;
	draw_all();
}

/* Enter or a double-click on entry i */
static void list_open(int i)
{
	char full[800];
	const struct ent *e;

	if (i < 0 || i >= nents)
		return;
	e = &ents[i];
	if (!strcmp(e->name, "..")) {
		char *s = strrchr(ldir, '/'), from[256];
		snprintf(from, sizeof(from), "%s", s ? s + 1 : "");
		if (s && s != ldir)
			*s = 0;
		else
			strcpy(ldir, "/");
		read_dir();
		/* on the folder we came out of */
		for (i = 0; i < nents; i++)
			if (ents[i].dir && !strcmp(ents[i].name, from))
				lsel = i;
		list_show_sel();
		draw_list();
		return;
	} else {
		snprintf(full, sizeof(full), "%s/%s", strcmp(ldir, "/") ? ldir : "", e->name);
		if (!e->dir) {
			open_picture(full);
			return;
		}
		snprintf(ldir, sizeof(ldir), "%s", full);
	}
	read_dir();
	draw_list();
}

static void list_key(GR_KEY k)
{
	int rows = list_rows();

	switch (k) {
	case MWKEY_UP:		lsel--; break;
	case MWKEY_DOWN:	lsel++; break;
	case MWKEY_PAGEUP:	lsel -= rows; break;
	case MWKEY_PAGEDOWN:	lsel += rows; break;
	case MWKEY_HOME:	lsel = 0; break;
	case MWKEY_END:		lsel = nents - 1; break;
	case MWKEY_ENTER:
	case '\n':
		list_open(lsel);
		return;
	case '\b':
		if (nents && !strcmp(ents[0].name, ".."))
			list_open(0);
		return;
	case MWKEY_ESCAPE:
		if (nlv)
			close_list();
		return;
	default:
		return;
	}
	list_show_sel();
	draw_list();
}

/* ---------- printing ---------- */

static void print_picture(void)
{
	pid_t p;

	if (!nlv || !path[0])
		return;
	if (access(SXPRINT, X_OK) != 0) {
		say("Printing isn't on this card");
		return;
	}
	p = fork();
	if (p == 0) {
		execl(SXPRINT, "sxprint", path, (char *)NULL);
		_exit(127);
	}
}

/* ---------- the window ---------- */

static void draw_all(void)
{
	draw_toolbar();
	if (listing) {
		draw_list();
		return;
	}
	if (fb && !nlv) {
		memset(fb, BG_COLOUR, (size_t)vw * vh);
		show(0, 0, vw, vh);
		text(C_WHITE, 12, TB_H + 12, "Open a picture with the Open button (or O).");
		return;
	}
	show(0, 0, vw, vh);
}

/* a part of the window to draw again */
static void expose(GR_EVENT_EXPOSURE *e)
{
	if (e->wid != win)
		return;
	if (e->y < TB_H)
		draw_toolbar();
	if (listing)
		draw_list();
	else if (nlv)
		show(e->x, e->y - TB_H, e->x + e->width, e->y + e->height - TB_H);
	else if (e->y + e->height > TB_H && fb) {
		memset(fb, BG_COLOUR, (size_t)vw * vh);
		show(0, 0, vw, vh);
	}
}

static void press(int b)
{
	if (!btn_on(b))
		return;
	switch (b) {
	case B_OPEN:
		if (listing && nlv)
			close_list();
		else
			open_list();
		break;
	case B_PRINT:
		print_picture();
		break;
	case B_IN:
		zoom_step(1, vw / 2, vh / 2);
		break;
	case B_OUT:
		zoom_step(0, vw / 2, vh / 2);
		break;
	case B_FIT:
		fit = 1;
		render_all();
		show(0, 0, vw, vh);
		draw_toolbar();
		more_detail();
		break;
	case B_100:
		zoom_at(1, vw / 2, vh / 2);
		break;
	}
}

static void key(GR_KEY k)
{
	int step = vw / 8 > 8 ? vw / 8 : 8;

	if (listing) {
		if (k == 'o' || k == 'O')
			press(B_OPEN);
		else
			list_key(k);
		return;
	}
	switch (k) {
	case '+': case '=':	press(B_IN); break;
	case '-': case '_':	press(B_OUT); break;
	case 'f': case 'F':	press(B_FIT); break;
	case '1':		press(B_100); break;
	case 'o': case 'O':	press(B_OPEN); break;
	case 'p': case 'P':	press(B_PRINT); break;
	case MWKEY_LEFT:	pan_to(px - step, py); break;
	case MWKEY_RIGHT:	pan_to(px + step, py); break;
	case MWKEY_UP:		pan_to(px, py - step); break;
	case MWKEY_DOWN:	pan_to(px, py + step); break;
	case MWKEY_PAGEUP:	pan_to(px, py - vh * 7 / 8); break;
	case MWKEY_PAGEDOWN:	pan_to(px, py + vh * 7 / 8); break;
	case MWKEY_HOME:	pan_to(0, 0); break;
	case MWKEY_END:		pan_to(px, disp_h()); break;
	}
}

static double now_s(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

/* sxview -T FILE [ZOOM%]: the time each step takes, without the window:
 * the read for a 640 x 450 view, then the read with more detail for the
 * zoom given */
static int time_test(const char *file, int pct)
{
	char err[96] = "";
	double t0 = now_s(), t1, t2, t3;
	int ok;

	make_luts();
	win_h = 450 + TB_H;
	win_w = 640;
	layout();
	ok = is_jpeg(file) ? load_jpeg(file, NULL, err, sizeof(err)) : 0;
	if (ok < 0 || (!ok && !err[0]))
		ok = load_stb(file, err, sizeof(err));
	if (ok != 1) {
		printf("%s: %s\n", file, err);
		return 1;
	}
	t1 = now_s();
	make_levels();
	t2 = now_s();
	render_all();
	t3 = now_s();
	printf("%s: %d x %d, read at %d x %d (%s)\n", file, img_w, img_h,
	       lv[0].w, lv[0].h, bpp == 1 ? "grey" : "colour");
	printf("read %.2f s, smaller copies %.2f s, view at %d%% %.2f s\n",
	       t1 - t0, t2 - t1, (int)(zoom * 100 + 0.5), t3 - t2);
	if (pct > 0 && jpg) {
		struct level n;
		int sc = want_sc(pct / 100.0);
		if (sc >= jpg_sc) {
			printf("%d%%: no more detail needed\n", pct);
			return 0;
		}
		t0 = now_s();
		if (jpeg_read(file, sc, &n, NULL, err, sizeof(err)) != 1) {
			printf("%s: %s\n", file, err);
			return 1;
		}
		printf("%d%%: read again at %d x %d, %.2f s\n", pct, n.w, n.h,
		       now_s() - t0);
	}
	return 0;
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	int dragging = 0;
	long drag_x = 0, drag_y = 0, drag_px = 0, drag_py = 0;
	GR_TIMEOUT last_time = 0;
	int last_x = -100, last_y = -100;

	if (argc > 2 && !strcmp(argv[1], "-T"))
		return time_test(argv[2], argc > 3 ? atoi(argv[3]) : 0);
	signal(SIGCHLD, SIG_IGN);	/* sxprint: no zombies */
	if (GrOpen() < 0) {
		fprintf(stderr, "sxview: no display server\n");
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
	make_luts();
	{
		int i;

		for (i = 0; i < NBTN; i++) {
			btn_w[i] = text_width(btn_label[i]) + 14;
			if (btn_w[i] < 32)
				btn_w[i] = 32;
		}
	}
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, "Image Viewer", GR_ROOT_WINDOW_ID,
			    -1, -1, win_w, win_h, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_MOTION |
		       GR_EVENT_MASK_KEY_DOWN | GR_EVENT_MASK_CLOSE_REQ |
		       GR_EVENT_MASK_UPDATE | GR_EVENT_MASK_WHEEL);
	layout();
	GrMapWindow(win);
	GrSetFocus(win);
	if (argc > 1)
		open_picture(argv[1]);
	else
		open_list();

	for (;;) {
		/* a resize that came while a JPEG was being read goes first */
		if (have_pending_size) {
			ev = pending_size;
			have_pending_size = 0;
		} else if (zpend) {
			GrGetNextEventTimeout(&ev, ZOOM_WAIT);
			if (ev.type == GR_EVENT_TYPE_TIMEOUT) {
				zoom_apply();
				continue;
			}
		} else {
			GrGetNextEvent(&ev);
		}
		if (zpend && !is_zoom_event(&ev))
			zoom_apply();	/* anything else sees the new zoom */
		switch (ev.type) {
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.wid == win && !listing && !nlv)
				draw_all();
			else
				expose(&ev.exposure);
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN: {
			GR_EVENT_BUTTON *b = &ev.button;
			int i, dbl;
			GrSetFocus(win);
			if (b->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
				ov_drop(0);
				int up = (b->changebuttons & GR_BUTTON_SCROLLUP) != 0;
				if (listing) {
					ltop += up ? -3 : 3;
					if (ltop > nents - list_rows())
						ltop = nents - list_rows();
					if (ltop < 0)
						ltop = 0;
					draw_list();
				} else if (ov_hit(b->x, b->y - TB_H)) {
					zoom_step(up, vw / 2, vh / 2);
				} else if (b->y >= TB_H) {
					zoom_step(up, b->x, b->y - TB_H);
				}
				break;
			}
			if (b->y < TB_H) {
				for (i = 0; i < NBTN; i++)
					if (b->x >= btn_x(i) && b->x < btn_x(i) + btn_w[i] &&
					    b->y >= BTN_Y && b->y < BTN_Y + BTN_H)
						press(i);
				break;
			}
			dbl = b->time - last_time < 500 && abs(b->x - last_x) < 5 &&
			      abs(b->y - last_y) < 5;
			last_time = b->time;
			last_x = b->x;
			last_y = b->y;
			if (listing) {
				int r = (b->y - LIST_TOP - 2) / ROW_H;
				if (b->y < LIST_TOP || r >= list_rows() || ltop + r >= nents)
					break;
				lsel = ltop + r;
				draw_list();
				if (dbl && (b->changebuttons & GR_BUTTON_L)) {
					last_time = 0;
					list_open(lsel);
				}
				break;
			}
			if (!nlv)
				break;
			if (ov_hit(b->x, b->y - TB_H)) {
				last_time = 0;	/* no double-click zoom here */
				if (b->changebuttons & GR_BUTTON_L) {
					dragging = 2;
					ov_aim(b->x, b->y - TB_H);
				}
				break;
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
			break;
		}
		case GR_EVENT_TYPE_BUTTON_UP:
			dragging = 0;
			if (ov_drag)
				ov_aim(ev.button.x, ev.button.y - TB_H);
			ov_drop(1);
			break;
		case GR_EVENT_TYPE_MOUSE_MOTION:
			/* only the last of a run of moves is drawn */
			if (dragging && !(ev.mouse.buttons & GR_BUTTON_L))
				dragging = 0;	/* its release went during a read */
			if (!dragging)
				ov_drop(1);
			else if (dragging == 2 && !ov_drag)
				;		/* Esc or another key ended it */
			else if (dragging == 2 && GrQueueLength() == 0)
				ov_aim(ev.mouse.x, ev.mouse.y - TB_H);
			else if (dragging == 1 && GrQueueLength() == 0)
				pan_to(drag_px - (ev.mouse.x - drag_x),
				       drag_py - (ev.mouse.y - drag_y));
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			ov_drop(0);
			key(ev.keystroke.ch);
			break;
		case GR_EVENT_TYPE_UPDATE:
			if (ev.update.wid == win && ev.update.utype == GR_UPDATE_SIZE &&
			    (ev.update.width != win_w || ev.update.height != win_h)) {
				ov_drop(0);
				/* keep the middle of the view in the middle */
				double cx = nlv ? (px + vw / 2.0) / zoom : 0;
				double cy = nlv ? (py + vh / 2.0) / zoom : 0;
				win_w = ev.update.width;
				win_h = ev.update.height;
				layout();
				px = (long)(cx * zoom - vw / 2.0);
				py = (long)(cy * zoom - vh / 2.0);
				if (listing)
					list_show_sel();
				else
					render_all();
				draw_all();
				if (fit)
					more_detail();
			}
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			GrClose();
			return 0;
		}
	}
}
