/*
 * raster.c - draws shapes and letters into a page's pixels (part of the
 * PDF Reader, see pdf.h).
 *
 * A page is kept as one of the screen's 16 colours in each byte, so what
 * is drawn is mixed and dithered once and scrolling only copies. The
 * edges of letters and shapes are smoothed with the greys in between: how
 * much of a pixel a shape covers comes in 8 steps, and a table says which
 * of the 16 colours is nearest to that much ink on the colour that is
 * there (ink_mix).
 *
 * Shapes are outlines of straight edges (curves are cut into them) and
 * are filled row by row: each edge adds what it covers to a row of sums,
 * and running along the row gives every pixel's share. Only whole
 * numbers, in 1/256 of a pixel: the 387 is no quicker than that.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "pdf.h"

struct target T;
int dirty0, dirty1;

static void dirty(int y0, int y1)
{
	if (y0 < dirty0)
		dirty0 = y0;
	if (y1 > dirty1)
		dirty1 = y1;
}

/* ---------- colours ---------- */

/* the screen's colours, as sx_palette in ../sxwin/common.h */
const uchar pal[16][3] = {
	{   0,   0,   0 }, {   0,   0, 128 }, {   0, 128,   0 }, {   0, 128, 128 },
	{ 128,   0,   0 }, { 128,   0, 128 }, { 128, 128,   0 }, { 192, 192, 192 },
	{ 128, 128, 128 }, {   0,   0, 255 }, {   0, 255,   0 }, {   0, 255, 255 },
	{ 255,   0,   0 }, { 255,   0, 255 }, { 255, 255,   0 }, { 255, 255, 255 },
};
static const uchar bayer4[16] = {
	0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5
};
/* the same: 0, 128, 192, 255 */
static const uchar pal_step[16][3] = {
	{ 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, { 0, 1, 1 }, { 1, 0, 0 }, { 1, 0, 1 },
	{ 1, 1, 0 }, { 2, 2, 2 }, { 1, 1, 1 }, { 0, 0, 3 }, { 0, 3, 0 }, { 0, 3, 3 },
	{ 3, 0, 0 }, { 3, 0, 3 }, { 3, 3, 0 }, { 3, 3, 3 },
};
uchar dith_grey[16][256];
static uchar near_tab[4096];		/* 0 not known yet, else 16 + the colour */
static uchar mixes[16][8][16], mixes_ok[16];
static uchar level_of[257];		/* covered 1/256ths -> 0..7 */
uchar cube[65536];			/* mixes for pictures */

int near16(int r, int g, int b)
{
	int at = (r >> 4) << 8 | (g >> 4) << 4 | b >> 4, i, best = 0;
	long bd = 1L << 30;

	if (near_tab[at])
		return near_tab[at] & 15;
	r = (r & 0xf0) + 8;
	g = (g & 0xf0) + 8;
	b = (b & 0xf0) + 8;
	for (i = 0; i < 16; i++) {
		int dr = r - pal[i][0], dg = g - pal[i][1], db = b - pal[i][2];
		long d = (long)dr * dr + (long)dg * dg + (long)db * db;
		if (d < bd) {
			bd = d;
			best = i;
		}
	}
	near_tab[at] = 16 + best;
	return best;
}

static int grey_step(int v, int t)
{
	static const uchar gv[5] = { 0, 128, 192, 255, 255 }, gc[5] = { 0, 8, 7, 15, 15 };
	int k = v < 128 ? 0 : v < 192 ? 1 : 2;

	return (v - gv[k]) * 16 / (gv[k + 1] - gv[k]) > t ? gc[k + 1] : gc[k];
}

void ra_init(void)
{
	int v, t;

	for (v = 0; v < 256; v++) {
		/* paper in a scan is seldom quite white: without this its
		 * page would be speckled with grey */
		int u = v >= 236 ? 255 : v <= 12 ? 0 : v;
		for (t = 0; t < 16; t++)
			dith_grey[t][v] = grey_step(u, bayer4[t]);
	}
	for (v = 0; v <= 256; v++)
		level_of[v] = (v * 7 + 128) >> 8;
}

/*
 * Sixteen of the screen's colours that look like r, g, b together: one
 * after the other the one that brings the mean nearest, but rather one
 * near the colour itself, which gives a calmer pattern. Then in the order
 * of their brightness into the 4 x 4 dither. (The nearest colour to a
 * dithered r, g, b makes most light colours grey and orange olive.)
 */
static void mix(int r, int g, int b, uchar out[16])
{
	static const uchar order[16] = { 0, 1, 9, 4, 5, 2, 12, 3, 13, 6, 8, 10, 11, 7, 14, 15 };
	static const uchar weight[3] = { 3, 4, 3 };
	int want[3] = { r, g, b }, miss[3] = { 0, 0, 0 }, i, k, c, n[16] = { 0 };
	long far[16];
	uchar line[16];

	for (c = 0; c < 16; c++) {
		far[c] = 0;
		for (k = 0; k < 3; k++) {
			long p = pal[c][k], d = want[k] - p;
			far[c] += (p * p + d * d / 2) * weight[k];
		}
	}
	for (i = 0; i < 16; i++) {
		long w[3][4], bd = 0;	/* what is missing times each brightness there is */
		int best = -1;
		for (k = 0; k < 3; k++) {
			miss[k] += want[k];
			w[k][0] = 0;
			w[k][1] = (long)miss[k] * (weight[k] * 2) * 128;
			w[k][2] = w[k][1] + w[k][1] / 2;		/* 192 */
			w[k][3] = w[k][1] * 2 - w[k][1] / 128;		/* 255 */
		}
		for (c = 0; c < 16; c++) {
			long d = far[c] - w[0][pal_step[c][0]] - w[1][pal_step[c][1]] -
				 w[2][pal_step[c][2]];
			if (best < 0 || d < bd) {
				bd = d;
				best = c;
			}
		}
		n[best]++;
		for (k = 0; k < 3; k++)
			miss[k] -= pal[best][k];
	}
	for (i = k = 0; i < 16; i++)
		for (c = order[i]; n[c] > 0; n[c]--)
			line[k++] = c;
	for (i = 0; i < 16; i++)
		out[i] = line[bayer4[i]];
}

/* the colour for r, g, b at place k of the 4 x 4 dither: from 4096 mixes,
 * each made when it is first needed */
int dith_rgb(int k, int r, int g, int b)
{
	uchar *m = cube + ((r & 0xf0) << 8 | (g & 0xf0) << 4 | (b & 0xf0));
	int i;

	if (r == g && g == b)
		return dith_grey[k][r];
	if (!m[0]) {
		if (r >= 224 && g >= 224 && b >= 224)
			memset(m, 15, 16);		/* paper */
		else
			mix((r >> 4) * 17, (g >> 4) * 17, (b >> 4) * 17, m);
		for (i = 0; i < 16; i++)
			m[i] |= 16;
	}
	return m[k] & 15;
}

const uchar (*ink_mix(int ink))[16]
{
	int l, p, c, m[3];

	if (!mixes_ok[ink]) {
		for (l = 0; l < 8; l++)
			for (p = 0; p < 16; p++) {
				for (c = 0; c < 3; c++)
					m[c] = pal[p][c] + (pal[ink][c] - pal[p][c]) * l / 7;
				mixes[ink][l][p] = l == 0 ? p : l == 7 ? ink :
						   near16(m[0], m[1], m[2]);
			}
		mixes_ok[ink] = 1;
	}
	return (const uchar (*)[16])mixes[ink];
}

void paint_set(struct paint *p, int r, int g, int b, int a, int mul)
{
	p->r = r;
	p->g = g;
	p->b = b;
	p->a = a;
	p->mul = mul;
	p->ready = 0;
	p->seen = 0;
	p->solid = near16(r, g, b);
}

/* its dither, made only when something bigger than a letter needs it */
const uchar *paint_pat(struct paint *p)
{
	int k;

	if (!p->ready) {
		if (p->r == p->g && p->g == p->b) {
			for (k = 0; k < 16; k++)
				p->pat[k] = p->r > 250 ? 15 : grey_step(p->r, bayer4[k]);
		} else if (p->r > 243 && p->g > 243 && p->b > 243) {
			memset(p->pat, 15, 16);
		} else {
			mix(p->r, p->g, p->b, p->pat);
		}
		p->plain = 1;
		for (k = 1; k < 16; k++)
			p->plain &= p->pat[k] == p->pat[0];
		p->ready = 1;
	}
	return p->pat;
}

/* a see-through ink on top of colour u */
static const uchar *paint_over(struct paint *p, int u)
{
	const uchar *ink = &p->r;
	int k, c, m[3];

	if (!(p->seen & 1 << u)) {
		for (c = 0; c < 3; c++) {
			int v = p->mul ? pal[u][c] * ink[c] / 255 : ink[c];
			m[c] = pal[u][c] + (v - pal[u][c]) * p->a / 255;
		}
		for (k = 0; k < 16; k++)
			p->over[u][k] = dith_rgb(k, m[0], m[1], m[2]);
		p->seen |= 1 << u;
	}
	return p->over[u];
}

/* how light a colour is, when the page's part being drawn is a mask */
int grey_of(int r, int g, int b)
{
	return T.grey == 2 ? 255 : (r * 77 + g * 151 + b * 28) >> 8;
}

/* n pixels from (x, y) on, all covered lev sevenths; inside T */
static void run(int x, int y, int n, int lev, struct paint *pt, const struct mask *m)
{
	uchar *d = T.px + (size_t)y * T.w + x;
	int k = (y & 3) << 2, i, thru = pt->a < 255 || pt->mul;
	const uchar *p;

	if (T.grey) {
		int v = grey_of(pt->r, pt->g, pt->b), a = pt->a * lev / 7;
		for (i = 0; i < n; i++)
			if (!m || mask_bit(m, x + i, y))
				d[i] += (v - d[i]) * a / 255;
		return;
	}
	if (lev < 7 && (!pt->mul || lev < 4)) {	/* an edge */
		if (pt->mul)
			return;
		p = ink_mix(pt->solid)[thru ? (lev * pt->a + 127) / 255 : lev];
		for (i = 0; i < n; i++, d++)
			if (!m || mask_bit(m, x + i, y))
				*d = p[*d];
	} else if (thru) {
		for (i = 0; i < n; i++, d++)
			if (!m || mask_bit(m, x + i, y))
				*d = paint_over(pt, *d)[k | ((x + i) & 3)];
	} else {
		p = paint_pat(pt) + k;
		if (m) {
			for (i = 0; i < n; i++)
				if (mask_bit(m, x + i, y))
					d[i] = p[(x + i) & 3];
		} else if (pt->plain) {
			memset(d, p[0], n);
		} else {
			for (i = 0; i < n; i++)
				d[i] = p[(x + i) & 3];
		}
	}
}

/* ---------- the outline ---------- */

struct edge { int x0, y0, x1, y1, next; };	/* y0 < y1; next: see scan() */

static struct edge *ed;
static int ned, ed_cap;
static int cx, cy, sx, sy;		/* where it is, where it began */
static double dx0, dy0, dsx, dsy;	/* the same for the _d calls */
static int bx0, by0, bx1, by1;

void ra_begin(void)
{
	ned = 0;
	bx0 = by0 = 1 << 30;
	bx1 = by1 = -(1 << 30);
	cx = cy = sx = sy = 0;
	dx0 = dy0 = dsx = dsy = 0;
}

static void edge(int x0, int y0, int x1, int y1)
{
	struct edge *e;

	if (x0 < bx0) bx0 = x0;
	if (x0 > bx1) bx1 = x0;
	if (x1 < bx0) bx0 = x1;
	if (x1 > bx1) bx1 = x1;
	if (y0 == y1)
		return;
	if (ned == ed_cap) {
		int n = ed_cap ? ed_cap * 2 : 512;
		if (n > 32768 && n * sizeof(*ed) > mem_left())
			fail(too_large);
		e = realloc(ed, n * sizeof(*ed));
		if (!e)
			fail(too_large);
		ed = e;
		ed_cap = n;
	}
	e = &ed[ned++];
	if (y0 < y1) {
		e->x0 = x0;
		e->y0 = y0;
		e->x1 = x1;
		e->y1 = y1;
		e->next = 1;	/* its lowest bit: it went down */
	} else {
		e->x0 = x1;
		e->y0 = y1;
		e->x1 = x0;
		e->y1 = y0;
		e->next = 0;
	}
	if (e->y0 < by0) by0 = e->y0;
	if (e->y1 > by1) by1 = e->y1;
}

void ra_close(void)
{
	if (cx != sx || cy != sy)
		edge(cx, cy, sx, sy);
	cx = sx;
	cy = sy;
}

void ra_move(int x, int y)
{
	ra_close();
	cx = sx = x;
	cy = sy = y;
}

void ra_line(int x, int y)
{
	edge(cx, cy, x, y);
	cx = x;
	cy = y;
}

/* curves are halved until they are flat: only additions and shifts */
void ra_quad(int x1, int y1, int x2, int y2)
{
	int px[2 * 7 + 3], py[2 * 7 + 3], lev[8], n = 0, l, dx, dy;

	dx = abs(cx - 2 * x1 + x2);
	dy = abs(cy - 2 * y1 + y2);
	if (dy > dx)
		dx = dy;
	for (l = 0; dx > 64 && l < 7; l++)
		dx >>= 2;
	/* px[n*2 .. n*2+2]: end, middle, start of the part to do next */
	px[0] = x2; py[0] = y2;
	px[1] = x1; py[1] = y1;
	px[2] = cx; py[2] = cy;
	lev[0] = l;
	while (n >= 0) {
		int *X = px + n * 2, *Y = py + n * 2;
		if (lev[n]) {
			int a = X[1], b = Y[1];
			X[4] = X[2];
			Y[4] = Y[2];
			X[3] = (X[2] + a) >> 1;
			Y[3] = (Y[2] + b) >> 1;
			X[1] = (X[0] + a) >> 1;
			Y[1] = (Y[0] + b) >> 1;
			X[2] = (X[1] + X[3]) >> 1;
			Y[2] = (Y[1] + Y[3]) >> 1;
			lev[n + 1] = --lev[n];
			n++;
			continue;
		}
		ra_line(X[0], Y[0]);
		n--;
	}
}

void ra_cubic(int x1, int y1, int x2, int y2, int x3, int y3)
{
	int px[3 * 7 + 4], py[3 * 7 + 4], lev[8], n = 0, l, d, t;

	d = abs(cx - 2 * x1 + x2);
	if ((t = abs(cy - 2 * y1 + y2)) > d) d = t;
	if ((t = abs(x1 - 2 * x2 + x3)) > d) d = t;
	if ((t = abs(y1 - 2 * y2 + y3)) > d) d = t;
	for (l = 0; d > 48 && l < 7; l++)
		d >>= 2;
	px[0] = x3; py[0] = y3;
	px[1] = x2; py[1] = y2;
	px[2] = x1; py[2] = y1;
	px[3] = cx; py[3] = cy;
	lev[0] = l;
	while (n >= 0) {
		int *X = px + n * 3, *Y = py + n * 3, i;
		if (!lev[n]) {
			ra_line(X[0], Y[0]);
			n--;
			continue;
		}
		for (i = 0; i < 2; i++) {
			int *P = i ? Y : X;
			int p0 = P[3], p1 = P[2], p2 = P[1], p3 = P[0];
			int a = (p0 + p1) >> 1, b = (p1 + p2) >> 1, c = (p2 + p3) >> 1;
			P[6] = p0;
			P[5] = a;
			P[4] = (a + b) >> 1;
			P[1] = c;
			P[2] = (b + c) >> 1;
			P[3] = (P[4] + P[2]) >> 1;
		}
		lev[n + 1] = --lev[n];
		n++;
	}
}

/* ---------- the same for points that may be far away ---------- */

#define FAR	7000.0		/* pixels: 1/256ths of it still fit everywhere */

static int fix(double v)
{
	return (int)(v * 256 + (v < 0 ? -0.5 : 0.5));
}

static int near_by(double x, double y)
{
	return x > -FAR && x < FAR && y > -FAR && y < FAR;
}

/* an edge cut to where it matters: above and below nothing is seen, and
 * left and right only how high it is */
static void far_edge(double x0, double y0, double x1, double y1)
{
	double q[4], t;
	int i, up = y0 > y1;

	if (!(x0 == x0 && y0 == y0 && x1 == x1 && y1 == y1))
		return;			/* not a number */
	if (up) {
		t = x0; x0 = x1; x1 = t;
		t = y0; y0 = y1; y1 = t;
	}
	if (y1 <= -FAR || y0 >= FAR || y0 == y1)
		return;
	if (y0 < -FAR) {
		x0 += (x1 - x0) * (-FAR - y0) / (y1 - y0);
		y0 = -FAR;
	}
	if (y1 > FAR) {
		x1 = x0 + (x1 - x0) * (FAR - y0) / (y1 - y0);
		y1 = FAR;
	}
	q[0] = y0;
	q[1] = y0;
	q[2] = y1;
	q[3] = y1;
	if (x0 != x1) {
		double a = y0 + (y1 - y0) * (-FAR - x0) / (x1 - x0);
		double b = y0 + (y1 - y0) * (FAR - x0) / (x1 - x0);
		if (a > b) {
			t = a; a = b; b = t;
		}
		if (a > y0 && a < y1)
			q[1] = a;
		if (b > y0 && b < y1)
			q[2] = b;
	}
	for (i = 0; i < 3; i++) {
		double xa, xb;
		if (q[i + 1] <= q[i])
			continue;
		xa = x0 + (x1 - x0) * (q[i] - y0) / (y1 - y0);
		xb = x0 + (x1 - x0) * (q[i + 1] - y0) / (y1 - y0);
		xa = xa < -FAR ? -FAR : xa > FAR ? FAR : xa;
		xb = xb < -FAR ? -FAR : xb > FAR ? FAR : xb;
		if (up)
			edge(fix(xb), fix(q[i + 1]), fix(xa), fix(q[i]));
		else
			edge(fix(xa), fix(q[i]), fix(xb), fix(q[i + 1]));
	}
}

void ra_moved(double x, double y)
{
	if (dx0 != dsx || dy0 != dsy)
		ra_lined(dsx, dsy);
	dx0 = dsx = x;
	dy0 = dsy = y;
}

void ra_lined(double x, double y)
{
	if (near_by(dx0, dy0) && near_by(x, y))
		edge(fix(dx0), fix(dy0), fix(x), fix(y));
	else
		far_edge(dx0, dy0, x, y);
	dx0 = x;
	dy0 = y;
}

void ra_cubicd(double x1, double y1, double x2, double y2, double x3, double y3)
{
	if (near_by(dx0, dy0) && near_by(x1, y1) && near_by(x2, y2) && near_by(x3, y3)) {
		int kx = sx, ky = sy;
		cx = fix(dx0);
		cy = fix(dy0);
		ra_cubic(fix(x1), fix(y1), fix(x2), fix(y2), fix(x3), fix(y3));
		cx = sx = kx;
		cy = sy = ky;
	} else {
		double x0 = dx0, y0 = dy0;
		int i;
		for (i = 1; i <= 24; i++) {
			double t = i / 24.0, u = 1 - t;
			double a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
			far_edge(dx0, dy0, a * x0 + b * x1 + c * x2 + d * x3,
				 a * y0 + b * y1 + c * y2 + d * y3);
			dx0 = a * x0 + b * x1 + c * x2 + d * x3;
			dy0 = a * y0 + b * y1 + c * y2 + d * y3;
		}
	}
	dx0 = x3;
	dy0 = y3;
}

static void finish(void)
{
	ra_close();
	if (dx0 != dsx || dy0 != dsy)
		ra_lined(dsx, dsy);
}

int ra_bounds(int *x0, int *y0, int *x1, int *y1)
{
	finish();
	if (!ned)
		return 0;
	*x0 = bx0 >> 8;
	*y0 = by0 >> 8;
	*x1 = (bx1 + 255) >> 8;
	*y1 = (by1 + 255) >> 8;
	return 1;
}

/* ---------- filling ---------- */

struct act { int x, y1, x1, q, r, rem, dy, dir; };	/* an edge the row is in */

static int *acc, acc_w, acc_cap;	/* the row's sums, all 0 between rows */
static int row_a = 1 << 30, row_b = -1;	/* the pixels that have one */
static int *heads, heads_n;		/* the first edge that begins in each row */
static struct act *act;
static int act_cap;

/* what a part of an edge covers: from xa to xb, d high (up or down) */
static void cover(int xa, int xb, int d)
{
	int i, m, k, w = acc_w << 8;

	if (xa > xb) {
		i = xa; xa = xb; xb = i;
	}
	if (xa < 0) {		/* left of it: all of the row's pixels */
		int o = xb <= 0 ? d : (int)((long long)d * -xa / (xb - xa));
		acc[0] += o * 512;
		row_a = 0;
		if (row_b < 0)
			row_b = 0;
		d -= o;
		if (xb <= 0)
			return;
		xa = 0;
	}
	if (xb > w) {
		if (xa >= w)
			return;
		d = (int)((long long)d * (w - xa) / (xb - xa));
		xb = w;
	}
	i = xa >> 8;
	if (i < row_a)
		row_a = i;
	k = xb >> 8;
	if (k + 1 > row_b)
		row_b = k + 1;
	if (i == k) {
		m = d * (512 - (xa & 255) - (xb & 255));
		acc[i] += m;
		acc[i + 1] += d * 512 - m;
	} else {
		int x = xa, had = 0, dx = xb - xa;
		for (; x < xb; i++) {
			int xe = (i + 1) << 8, now;
			if (xe > xb)
				xe = xb;
			now = d * (xe - xa) / dx;
			m = (now - had) * (512 - (x - (i << 8)) - (xe - (i << 8)));
			acc[i] += m;
			acc[i + 1] += (now - had) * 512 - m;
			had = now;
			x = xe;
		}
	}
}

typedef void (*emit_fn)(void *arg, int x, int y, int n, int lev);

static void scan(int evenodd, int x0, int y0, int x1, int y1, emit_fn emit, void *arg)
{
	int i, y, nact = 0, w = x1 - x0, off = x0 << 8;

	finish();
	if (!ned || by1 <= y0 << 8 || by0 >= y1 << 8 || w <= 0)
		return;
	if (by0 >> 8 > y0)
		y0 = by0 >> 8;
	if ((by1 + 255) >> 8 < y1)
		y1 = (by1 + 255) >> 8;
	if (w + 3 > acc_cap || y1 - y0 > heads_n) {
		if (w + 3 > acc_cap) {
			free(acc);
			acc_cap = w + 3;
			acc = calloc(acc_cap, sizeof(*acc));
		}
		if (y1 - y0 > heads_n) {
			free(heads);
			heads_n = y1 - y0 + 64;
			heads = malloc(heads_n * sizeof(*heads));
		}
		if (!acc || !heads) {
			free(acc);
			free(heads);
			acc = heads = NULL;
			acc_cap = heads_n = 0;
			fail(too_large);
		}
	}
	acc_w = w;
	memset(heads, 255, (y1 - y0) * sizeof(*heads));
	for (i = 0; i < ned; i++) {
		struct edge *e = &ed[i];
		int r = (e->y0 >> 8) - y0;
		if (r < 0)
			r = 0;
		if (e->y1 <= y0 << 8 || r >= y1 - y0)
			continue;
		e->next = heads[r] * 2 + (e->next & 1);
		heads[r] = i;
	}
	for (y = y0; y < y1; y++) {
		int top = y << 8, bot = top + 256, s = 0, x;
		int before = nact;

		for (i = heads[y - y0]; i >= 0; ) {
			struct edge *e = &ed[i];
			struct act *a;
			if (nact == act_cap) {
				int n = act_cap ? act_cap * 2 : 64;
				a = realloc(act, n * sizeof(*act));
				if (!a) {
					memset(acc, 0, acc_cap * sizeof(*acc));
					fail(too_large);
				}
				act = a;
				act_cap = n;
			}
			a = &act[nact++];
			a->dir = e->next & 1 ? 1 : -1;
			a->y1 = e->y1;
			a->x1 = e->x1 - off;
			a->dy = e->y1 - e->y0;
			i = e->next >> 1;
			{	/* where it is at the row's top (or its start) and
				 * bottom, and how far it goes in a row */
				int dx = e->x1 - e->x0, ys = e->y0 > top ? e->y0 : top, nx;
				long long t;
				a->x = e->x0 - off;
				if (ys > e->y0) {
					t = (long long)dx * (ys - e->y0);
					a->x += (int)(t / a->dy) - (t % a->dy < 0);
				}
				if (dx < 1 << 22 && dx > -(1 << 22)) {
					a->q = dx * 256 / a->dy;
					a->r = dx * 256 % a->dy;
				} else {	/* far outside the page */
					a->q = (int)(dx * 256LL / a->dy);
					a->r = (int)(dx * 256LL % a->dy);
				}
				if (a->r < 0) {
					a->r += a->dy;
					a->q--;
				}
				if (e->y1 <= bot) {
					cover(a->x, a->x1, (e->y1 - ys) * a->dir);
					nact--;		/* done already */
					continue;
				}
				t = (long long)dx * (bot - e->y0);
				nx = (int)(t / a->dy);
				a->rem = (int)(t % a->dy);
				if (a->rem < 0) {
					a->rem += a->dy;
					nx--;
				}
				nx += e->x0 - off;
				cover(a->x, nx, (bot - ys) * a->dir);
				a->x = nx;
			}
		}
		for (i = 0; i < before; i++) {
			struct act *a = &act[i];
			if (a->y1 <= bot) {
				cover(a->x, a->x1, (a->y1 - top) * a->dir);
				a->dir = 0;
			} else {
				int nx = a->x + a->q;
				a->rem += a->r;
				if (a->rem >= a->dy) {
					a->rem -= a->dy;
					nx++;
				}
				cover(a->x, nx, a->dir * 256);
				a->x = nx;
			}
		}
		for (i = x = 0; i < nact; i++)
			if (act[i].dir)
				act[x++] = act[i];
		nact = x;
		/* along the row */
		for (x = row_a; x < w; ) {
			int n = 1, c;
			if (x <= row_b) {
				s += acc[x];
				acc[x] = 0;
				while (x + n <= row_b && !acc[x + n])
					n++;
			}
			if (x + n > row_b)
				n = w - x;
			c = (s < 0 ? -s : s) >> 9;
			if (evenodd) {
				c &= 511;
				if (c > 256)
					c = 512 - c;
			} else if (c > 256) {
				c = 256;
			}
			if (level_of[c])
				emit(arg, x + x0, y, n, level_of[c]);
			x += n;
		}
		acc[w] = acc[w + 1] = 0;
		row_a = 1 << 30;
		row_b = -1;
	}
}

struct fill_arg { struct paint *pt; const struct mask *m; };

static void emit_paint(void *arg, int x, int y, int n, int lev)
{
	struct fill_arg *f = arg;

	run(x, y, n, lev, f->pt, f->m);
}

void ra_fill(int evenodd, struct paint *pt, const struct clip *c)
{
	struct fill_arg f = { pt, c->m };
	int x0, y0, x1, y1;

	if (!pt->a || !ra_bounds(&x0, &y0, &x1, &y1))
		return;
	if (x0 < c->x0) x0 = c->x0;
	if (y0 < c->y0) y0 = c->y0;
	if (x1 > c->x1) x1 = c->x1;
	if (y1 > c->y1) y1 = c->y1;
	if (x0 >= x1 || y0 >= y1)
		return;
	dirty(y0, y1);
	scan(evenodd, x0, y0, x1, y1, emit_paint, &f);
}

struct mask_arg { struct mask *m; const struct mask *old; };

static void emit_mask(void *arg, int x, int y, int n, int lev)
{
	struct mask_arg *a = arg;
	struct mask *m = a->m;
	uchar *o = m->bits + (size_t)(y - m->y0) * m->stride;

	if (lev < 4)
		return;
	for (; n > 0; n--, x++)
		if (!a->old || mask_bit(a->old, x, y))
			o[(x - m->x0) >> 3] |= 0x80 >> ((x - m->x0) & 7);
}

struct mask *ra_mask(int evenodd, const struct clip *c)
{
	struct mask_arg a;
	struct mask *m;
	int x0, y0, x1, y1;

	if (!ra_bounds(&x0, &y0, &x1, &y1))
		return NULL;
	if (x0 < c->x0) x0 = c->x0;
	if (y0 < c->y0) y0 = c->y0;
	if (x1 > c->x1) x1 = c->x1;
	if (y1 > c->y1) y1 = c->y1;
	if (x0 >= x1 || y0 >= y1)
		return NULL;
	m = mget(sizeof(*m) + (size_t)((x1 - x0 + 7) >> 3) * (y1 - y0));
	m->ref = 1;
	m->x0 = x0;
	m->y0 = y0;
	m->x1 = x1;
	m->y1 = y1;
	m->stride = (x1 - x0 + 7) >> 3;
	a.m = m;
	a.old = c->m;
	scan(evenodd, x0, y0, x1, y1, emit_mask, &a);
	return m;
}

void mask_free(struct mask *m)
{
	if (m && --m->ref == 0)
		mfree(m);
}

struct lev_arg { uchar *o; int x0, y0, w; };

static void emit_level(void *arg, int x, int y, int n, int lev)
{
	struct lev_arg *a = arg;

	memset(a->o + (size_t)(y - a->y0) * a->w + x - a->x0, lev, n);
}

void ra_levels(int x0, int y0, int x1, int y1, uchar *out)
{
	struct lev_arg a = { out, x0, y0, x1 - x0 };

	scan(0, x0, y0, x1, y1, emit_level, &a);
}

void fill_box(int x0, int y0, int x1, int y1, struct paint *pt, const struct clip *c)
{
	if (x0 < c->x0) x0 = c->x0;
	if (y0 < c->y0) y0 = c->y0;
	if (x1 > c->x1) x1 = c->x1;
	if (y1 > c->y1) y1 = c->y1;
	if (x0 >= x1 || y0 >= y1 || !pt->a)
		return;
	dirty(y0, y1);
	for (; y0 < y1; y0++)
		run(x0, y0, x1 - x0, 7, pt, c->m);
}

/* a letter's picture: w x h coverages at (x, y) */
void draw_levels(int x, int y, int w, int h, const uchar *lev, struct paint *pt,
		 const struct clip *c)
{
	const uchar (*mx)[16] = ink_mix(pt->solid);
	int x0 = 0, x1 = w, i, a = pt->mul ? 255 : pt->a, v = grey_of(pt->r, pt->g, pt->b);

	if (x < c->x0)
		x0 = c->x0 - x;
	if (x + x1 > c->x1)
		x1 = c->x1 - x;
	if (y < c->y0) {
		lev += (size_t)(c->y0 - y) * w;
		h -= c->y0 - y;
		y = c->y0;
	}
	if (y + h > c->y1)
		h = c->y1 - y;
	if (x0 >= x1 || h <= 0 || !a)
		return;
	dirty(y, y + h);
	for (; h > 0; h--, y++, lev += w) {
		uchar *d = T.px + (size_t)y * T.w + x;
		for (i = x0; i < x1; i++) {
			int l = lev[i];
			if (!l || (c->m && !mask_bit(c->m, x + i, y)))
				continue;
			if (a < 255)
				l = (l * a + 127) / 255;
			if (T.grey)
				d[i] += (v - d[i]) * l / 7;
			else
				d[i] = mx[l][d[i]];
		}
	}
}
