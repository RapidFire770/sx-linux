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
#include <unistd.h>
#include <signal.h>
#include <limits.h>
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

#define PICK_HINT	"Double-click a picture to open it"
#define PICK_NONE	"No pictures or folders here."

static GR_WINDOW_ID win;
static GR_GC_ID gc;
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
static int *colx;		/* per view column: x in the level, or -1 */

static void draw_all(void);
static void draw_toolbar(void);
static void render_all(void);

/* ---------- the tool bar ---------- */

enum { B_OPEN, B_COPY, B_PRINT, B_IN, B_OUT, B_FIT, B_100, NBTN };
static const char *const btn_label[NBTN] = {
	"Open", "Copy", "Print", "Zoom in", "Zoom out", "Fit", "100%"
};
#define BAR_WIDE(i)	((i) == B_PRINT)
#include "../sxdesk/sxbar.h"

#include "../sxdesk/sxpan.h"
#include "../sxdesk/sxpick.h"

static int btn_on(int i)
{
	if (i == B_OPEN)
		return 1;
	return nlv > 0 && !listing;
}

static void draw_toolbar(void)
{
	char buf[128];

	bar_draw();
	if (msg[0])
		snprintf(buf, sizeof(buf), "%s", msg);
	else if (nlv && !listing)
		snprintf(buf, sizeof(buf), "%d%%   %d x %d",
			 (int)((zpend ? zpend_z : zoom) * 100 + 0.5), img_w, img_h);
	else
		buf[0] = 0;
	bar_text(buf);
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
static const char *jlabel;	/* tool bar text while reading, or NULL */
static int jstop;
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

/* a row of blocks is done: half a second since the last look? */
static int jpg_rows(JDEC *jd, unsigned y0, unsigned y1)
{
	double t;
	char b[96];

	(void)y0;
	if (!jlabel)
		return 1;
	t = now_s();
	if (t - jlast_t < 0.5)
		return 1;
	jlast_t = t;
	snprintf(b, sizeof(b), "%s %d%%   Esc stops", jlabel, (int)((long)y1 * 100 / jd->ph));
	say(b);
	read_events();
	return !jstop;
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
	jd.px = out->px;
	jd.pw = out->w;
	jd.ph = out->h;
	jd.bpp = bpp;
	jlabel = win ? label : NULL;
	jstop = 0;
	jlast_t = now_s();
	rc = jd_decomp(&jd, jpg_rows, sc);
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

static void pick_open(const char *file)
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
static int pan_ready(void) { return nlv && !listing; }

static void pan_shape(int *w, int *h)
{
	*w = img_w;
	*h = img_h;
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
			memset(o + x0, PAN_BG, x1 - x0);
			continue;
		}
		ly = (int)((Y + 0.5) * s);
		if (ly >= L->h)
			ly = L->h - 1;
		row = L->px + (size_t)ly * L->w * bpp;
		memset(o + x0, PAN_BG, xa - x0);
		memset(o + xb, PAN_BG, x1 - xb);
		for (i = xa; i < xa + 4; i++)
			(bpp == 1 ? render_grey : render_colour)(o + i,
				colx + i, colx + xb, row, bt[(px + i) & 3]);
	}
}

static void render_all(void)
{
	if (!fb)
		return;
	if (!nlv) {
		ov_on = 0;
		memset(fb, PAN_BG, (size_t)vw * vh);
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
	free(colx);
	pan_size(win_w, win_h - TB_H);
	colx = malloc(sizeof(int) * vw);
	if (!fb || !colx) {
		free(fb);
		free(colx);
		fb = NULL;
		colx = NULL;
	}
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
		i = btn_at(b->x, b->y);
		return i == B_IN || i == B_OUT;
	}
	return 0;
}

/* ---------- the Open list ---------- */

static int pick_wanted(const char *n)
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

/* ---------- copying ---------- */

/* the picture's file, as Files copies one: whole, whatever the zoom, and
 * with no memory needed. Paint pastes the picture, Files makes a copy */
static void copy_picture(void)
{
	char f[PATH_MAX], *n;

	if (!nlv || !path[0])
		return;
	if (!realpath(path, f) || !(n = strrchr(f, '/'))) {
		say("The file isn't there any more");
		return;
	}
	SxClipNew();
	SxClipAdd(SX_CLIP_FILES, "copy\n", 5);
	SxClipAdd(SX_CLIP_FILES, f, n > f ? n - f : 1);
	SxClipAdd(SX_CLIP_FILES, "\n", 1);
	SxClipAdd(SX_CLIP_FILES, n + 1, strlen(n + 1));
	SxClipAdd(SX_CLIP_FILES, "\n", 1);
	SxClipAdd(SX_CLIP_TEXT, f, strlen(f));
	say(SxClipDone() < 0 ? "There is no room to copy it" : "Copied");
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
		memset(fb, PAN_BG, (size_t)vw * vh);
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
		memset(fb, PAN_BG, (size_t)vw * vh);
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
	case B_COPY:
		copy_picture();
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
	case 3:			press(B_COPY); break;	/* Ctrl+C */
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
	make_luts();
	bar_init(32);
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
		pick_open(argv[1]);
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
					list_wheel(up);
				} else if (ov_hit(b->x, b->y - TB_H)) {
					zoom_step(up, vw / 2, vh / 2);
				} else if (b->y >= TB_H) {
					zoom_step(up, b->x, b->y - TB_H);
				}
				break;
			}
			if (b->y < TB_H) {
				i = btn_at(b->x, b->y);
				if (i >= 0)
					press(i);
				break;
			}
			dbl = b->time - last_time < 500 && abs(b->x - last_x) < 5 &&
			      abs(b->y - last_y) < 5;
			last_time = b->time;
			last_x = b->x;
			last_y = b->y;
			if (listing) {
				if (list_click(b->y, dbl && (b->changebuttons & GR_BUTTON_L)))
					last_time = 0;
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
