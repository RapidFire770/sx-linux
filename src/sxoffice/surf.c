/*
 * surf.c - slides as pixels: a byte for each, one of the screen's 16 colours.
 * The window and the show put a slide together here first and send the screen
 * only what looks different from before, so nothing flickers and moving a
 * shape costs what the shape costs.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "deck.h"
#include "place.h"

static struct surf *S;
static int ox, oy;			/* what is at its corner, when it is turned */

const struct story *surf_sel;
struct pos surf_a, surf_b;

#define THROUGH	0xFF			/* a pixel where nothing is */

struct surf *surf_new(int w, int h)
{
	struct surf *s = xalloc(sizeof(*s));

	s->p = xalloc((size_t)w * h);
	s->w = s->x1 = w;
	s->h = s->y1 = h;
	return s;
}

void surf_free(struct surf *s)
{
	if (s) {
		free(s->p);
		free(s);
	}
}

void surf_use(struct surf *s)
{
	S = s;
	px_mul = (int)((((long long)s->w << 28) + deck.w * TWIP / 2) / (deck.w * TWIP));
	text_x = ox = oy = 0;
}

void surf_box(int x, int y, int w, int h, int colour)
{
	int x1 = x + w, y1 = y + h;

	if (x < S->x0)
		x = S->x0;
	if (y < S->y0)
		y = S->y0;
	if (x1 > S->x1)
		x1 = S->x1;
	if (y1 > S->y1)
		y1 = S->y1;
	for (; y < y1 && x < x1; y++)
		memset(S->p + (long)y * S->w + x, colour, x1 - x);
}

static inline void dot(int x, int y, int colour)
{
	if (x >= S->x0 && x < S->x1 && y >= S->y0 && y < S->y1)
		S->p[(long)y * S->w + x] = colour;
}

void surf_frame(int x, int y, int w, int h, int colour, int dots)
{
	int i;

	if (!dots) {
		surf_box(x, y, w, 1, colour);
		surf_box(x, y + h - 1, w, 1, colour);
		surf_box(x, y, 1, h, colour);
		surf_box(x + w - 1, y, 1, h, colour);
		return;
	}
	for (i = 0; i < w; i++)
		if (!((x + i) >> 1 & 1)) {
			dot(x + i, y, colour);
			dot(x + i, y + h - 1, colour);
		}
	for (i = 0; i < h; i++)
		if (!((y + i) >> 1 & 1)) {
			dot(x, y + i, colour);
			dot(x + w - 1, y + i, colour);
		}
}

/* ---------- what an outline is filled with ---------- */

#define STEPS	32			/* the colours of a blend */
static uchar mixes[STEPS + 1][16];
static struct {
	int kind;
	int t0, tx, ty;			/* a blend: at 0, 0, and a step on; times 65536 */
	int cx, cy, rx, ry;		/* from the middle */
	const uchar *d;			/* a picture */
	int x, y, w, h;
	int clear;			/* of 11 pixels, so many stay as they are */
} ground;

static void solid(int rgb)
{
	static int have = -1;

	ground.kind = FL_PLAIN;
	if (rgb == have)
		return;
	have = rgb;
	mix_rgb(rgb, mixes[STEPS]);
}

static void blend(const struct fill *f, int x, int y, int w, int h)
{
	int i, co = sine(f->angle * 16 + 90 * 16), si = sine(f->angle * 16);
	long long all;

	for (i = 0; i < STEPS; i++) {
		int v = 0, k;

		for (k = 0; k < 24; k += 8) {
			int a = f->a >> k & 255, b = f->b >> k & 255;

			v |= (a + (b - a) * i / (STEPS - 1)) << k;
		}
		mix_rgb(v, mixes[i]);
	}
	ground.kind = FL_BLEND;
	ground.rx = 0;
	if (w < 1)
		w = 1;
	if (h < 1)
		h = 1;
	if (f->round) {
		ground.cx = x + w / 2;
		ground.cy = y + h / 2;
		ground.rx = w * 7 / 10 + 1;
		ground.ry = h * 7 / 10 + 1;
		return;
	}
	/* 0 at the first corner that this direction meets, 1 at the last one */
	all = (long long)w * abs(co) + (long long)h * abs(si);
	ground.tx = (int)((long long)co * (STEPS << 16) / (all ? all : 1));
	ground.ty = (int)((long long)si * (STEPS << 16) / (all ? all : 1));
	ground.t0 = (STEPS << 15) - (int)((x + w / 2) * (long long)ground.tx +
					  (y + h / 2) * (long long)ground.ty);
}

static int root(unsigned v)
{
	unsigned r = 0, bit;

	for (bit = 1u << 15; bit; bit >>= 1)
		if ((r | bit) * (r | bit) <= v)
			r |= bit;
	return r;
}

static void span_solid(int y, int x0, int x1);

/* One row of the inside: x0 to x1 - 1. Something half see-through leaves
 * out pixels, in a pattern that has nothing to do with the 4 x 4 pixels of
 * the colours: then both can be seen. */
static void span(int y, int x0, int x1)
{
	uchar keep[256], *p;
	int x, k, n;

	if (!ground.clear) {
		span_solid(y, x0, x1);
		return;
	}
	if (x0 < S->x0)
		x0 = S->x0;
	if (x1 > S->x1)
		x1 = S->x1;
	for (; x0 < x1; x0 += n) {
		n = x1 - x0 < 256 ? x1 - x0 : 256;
		p = S->p + (long)y * S->w + x0;
		memcpy(keep, p, n);
		span_solid(y, x0, x0 + n);
		k = (x0 * 4 + y * 7) % 11;
		for (x = 0; x < n; x++) {
			if (k < ground.clear)
				p[x] = keep[x];
			k += k < 7 ? 4 : -7;
		}
	}
}

static void span_solid(int y, int x0, int x1)
{
	uchar *p;
	int x;

	if (x0 < S->x0)
		x0 = S->x0;
	if (x1 > S->x1)
		x1 = S->x1;
	if (x0 >= x1)
		return;
	p = S->p + (long)y * S->w;
	if (ground.kind == FL_PLAIN || (ground.kind == FL_BLEND && !ground.rx && !ground.tx)) {
		const uchar *m;
		int t = STEPS;

		if (ground.kind == FL_BLEND) {
			t = (ground.t0 + y * ground.ty) >> 16;
			t = t < 0 ? 0 : t >= STEPS ? STEPS - 1 : t;
		}
		m = mixes[t] + (y & 3) * 4;
		if (m[0] == m[1] && m[0] == m[2] && m[0] == m[3]) {
			memset(p + x0, m[0], x1 - x0);
			return;
		}
		for (x = x0; x < x1 && x & 3; x++)
			p[x] = m[x & 3];
		for (; x + 4 <= x1; x += 4)
			memcpy(p + x, m, 4);
		for (; x < x1; x++)
			p[x] = m[x & 3];
	} else if (ground.kind == FL_BLEND && ground.rx) {
		int dy = (y - ground.cy) * 4096 / ground.ry;

		if (dy > 30000 || dy < -30000)		/* far outside of a narrow one */
			dy = 30000;
		for (x = x0; x < x1; x++) {
			int dx = (x - ground.cx) * 4096 / ground.rx, t;

			if (dx > 30000 || dx < -30000)
				dx = 30000;
			t = root((unsigned)(dx * dx + dy * dy)) * STEPS >> 12;
			p[x] = mixes[t >= STEPS ? STEPS - 1 : t][(y & 3) * 4 + (x & 3)];
		}
	} else if (ground.kind == FL_BLEND) {
		int t = ground.t0 + y * ground.ty + x0 * ground.tx;

		for (x = x0; x < x1; x++, t += ground.tx) {
			int k = t >> 16;

			p[x] = mixes[k < 0 ? 0 : k >= STEPS ? STEPS - 1 : k][(y & 3) * 4 + (x & 3)];
		}
	} else {
		const uchar *d = ground.d + (long)(y - ground.y) * ground.w - ground.x;

		if (y < ground.y || y >= ground.y + ground.h)
			return;
		if (x0 < ground.x)
			x0 = ground.x;
		if (x1 > ground.x + ground.w)
			x1 = ground.x + ground.w;
		for (x = x0; x < x1; x++)
			if (d[x] != THROUGH)
				p[x] = d[x];
	}
}

/* ---------- the inside of an outline ---------- */

/* places in 1/256 pixel */
static inline int fine(int u)
{
	return (int)(((long long)u * px_mul + (1 << 19)) >> 20);
}

struct edge {
	int y0, y1;			/* rows it crosses: y0 to y1 - 1 */
	int x, dx;			/* at the middle of a row, 1/65536 pixel */
};
static struct edge edges[MAXPOINTS + 60];
static int nedges;

static void edge(int x0, int y0, int x1, int y1)
{
	struct edge *e = &edges[nedges];
	long long dx;

	if (nedges == MAXPOINTS + 60)
		return;
	if (y0 > y1) {
		int t = y0;

		y0 = y1;
		y1 = t;
		t = x0;
		x0 = x1;
		x1 = t;
	}
	/* the rows whose middle is between the two ends */
	e->y0 = (y0 + 127) >> 8;
	e->y1 = (y1 + 127) >> 8;
	if (e->y0 < S->y0)
		e->y0 = S->y0;
	if (e->y1 > S->y1)
		e->y1 = S->y1;
	if (e->y0 >= e->y1)
		return;
	dx = x1 == x0 ? 0 : ((long long)(x1 - x0) * 65536) / (y1 - y0);
	e->x = x0 * 256 + (int)(dx * (e->y0 * 256 + 128 - y0) >> 8);
	e->dx = (int)dx;
	nedges++;
}

static int first(const void *a, const void *b)
{
	return ((const struct edge *)a)->y0 - ((const struct edge *)b)->y0;
}

static void fill_edges(void)
{
	static int act[MAXPOINTS + 60], cross[MAXPOINTS + 60];
	int n = 0, next = 0, y, i, k;

	if (!nedges)
		return;
	if (nedges > 2)
		qsort(edges, nedges, sizeof(edges[0]), first);
	for (y = edges[0].y0; next < nedges || n; y++) {
		for (; next < nedges && edges[next].y0 <= y; next++)
			act[n++] = next;
		for (i = k = 0; i < n; i++) {
			struct edge *e = &edges[act[i]];
			int x, j;

			if (e->y1 <= y)
				continue;
			x = e->x;
			e->x += e->dx;
			for (j = k; j > 0 && cross[j - 1] > x; j--)
				cross[j] = cross[j - 1];
			cross[j] = x;
			act[k++] = act[i];
		}
		n = k;
		for (i = 0; i + 1 < k; i += 2)
			span(y, (cross[i] + 32767) >> 16, (cross[i + 1] + 32767) >> 16);
	}
}

static void fill(const struct outline *o, const struct fill *f, int x, int y, int w, int h)
{
	int k, i;

	x = px(x) - ox;
	y = px(y) - oy;
	w = px(w);
	h = px(h);
	ground.clear = (f->clear * 11 + 50) / 100;
	switch (f->kind) {
	case FL_BLEND:
		blend(f, x, y, w, h);
		break;
	case FL_PICT:
		ground.d = f->pict ? pict_pixels(f->pict, w, h) : NULL;
		if (!ground.d)
			return;
		ground.kind = FL_PICT;
		ground.x = x;
		ground.y = y;
		ground.w = w;
		ground.h = h;
		break;
	default:
		solid(f->a);
	}
	nedges = 0;
	for (k = 0; k < o->pieces; k++) {
		int a = o->from[k], b = o->from[k + 1], lx, ly;

		if (!o->closed[k] || b - a < 3)
			continue;
		lx = fine(o->x[b - 1]);
		ly = fine(o->y[b - 1]);
		for (i = a; i < b; i++) {
			int nx = fine(o->x[i]), ny = fine(o->y[i]);

			edge(lx, ly, nx, ny);
			lx = nx;
			ly = ny;
		}
	}
	fill_edges();
}

/* ---------- lines ---------- */

/* the thinnest one. dash: how many pixels on, then half as many off */
static void thin(int x0, int y0, int x1, int y1, int c, int dash)
{
	int dx = abs(x1 - x0), dy = abs(y1 - y0), n = dx > dy ? dx : dy, i, e = n / 2, f = n / 2;
	int sx = x1 > x0 ? 1 : -1, sy = y1 > y0 ? 1 : -1;
	int on = dash == 1 ? 1 : 4, all = dash == 1 ? 2 : 7;

	if (n > 20000)
		return;
	for (i = 0; i <= n; i++) {
		if (!dash || (x0 + y0) % all < on)
			dot(x0, y0, c);
		if ((e += dx) >= n) {
			e -= n;
			x0 += sx;
		}
		if ((f += dy) >= n) {
			f -= n;
			y0 += sy;
		}
	}
}

static void quad(const int *x, const int *y, int n)
{
	int i;

	nedges = 0;
	for (i = 0; i < n; i++)
		edge(x[i], y[i], x[(i + 1) % n], y[(i + 1) % n]);
	fill_edges();
}

/* from one place to the other, w wide, longer by more at both ends; all in
 * 1/256 pixel */
static void bar(int x0, int y0, int x1, int y1, int w, int more)
{
	int dx = x1 - x0, dy = y1 - y0, len, hx, hy, qx[4], qy[4];
	int big = (abs(dx) | abs(dy)) >> 14, sh = 0;

	while (big >> sh)
		sh++;
	len = root((unsigned)((dx >> sh) * (dx >> sh) + (dy >> sh) * (dy >> sh))) << sh;
	if (!len)
		return;
	hx = (int)((long long)dx * w / 2 / len);
	hy = (int)((long long)dy * w / 2 / len);
	if (more) {
		x0 -= hx;
		y0 -= hy;
		x1 += hx;
		y1 += hy;
	}
	qx[0] = x0 - hy; qy[0] = y0 + hx;
	qx[1] = x1 - hy; qy[1] = y1 + hx;
	qx[2] = x1 + hy; qy[2] = y1 - hx;
	qx[3] = x0 + hy; qy[3] = y0 - hx;
	quad(qx, qy, 4);
}

static void joint(int x, int y, int w)
{
	int r = w / 2, k = r * 53 / 128, qx[8], qy[8];

	qx[0] = x - k; qy[0] = y - r;
	qx[1] = x + k; qy[1] = y - r;
	qx[2] = x + r; qy[2] = y - k;
	qx[3] = x + r; qy[3] = y + k;
	qx[4] = x + k; qy[4] = y + r;
	qx[5] = x - k; qy[5] = y + r;
	qx[6] = x - r; qy[6] = y + k;
	qx[7] = x - r; qy[7] = y - k;
	quad(qx, qy, 8);
}

static int dashed;			/* how far the pattern has come, around corners */

static void dashes(int x0, int y0, int x1, int y1, int w, int dash)
{
	int len = root((unsigned)(((x1 - x0) >> 4) * ((x1 - x0) >> 4) +
				  ((y1 - y0) >> 4) * ((y1 - y0) >> 4))) << 4;
	int on = dash == 1 ? w : 4 * w, all = dash == 1 ? 2 * w : 7 * w, at;

	if (!len)
		return;
	for (at = -dashed; at < len; at += all) {
		int e = at + on < len ? at + on : len, a = at > 0 ? at : 0;

		if (e <= a)
			continue;
		bar(x0 + (int)((long long)(x1 - x0) * a / len), y0 + (int)((long long)(y1 - y0) * a / len),
		    x0 + (int)((long long)(x1 - x0) * e / len), y0 + (int)((long long)(y1 - y0) * e / len),
		    w, 0);
	}
	dashed = (dashed + len) % all;
}

static void stroke(const struct outline *o, int wide, int dash, int rgb)
{
	int k, i, c = colour_of(rgb), w = fine(wide);

	for (k = 0; k < o->pieces; k++) {
		int a = o->from[k], b = o->from[k + 1], n = b - a, last = o->closed[k] ? n : n - 1;

		dashed = 0;
		for (i = 0; i < last; i++) {
			int p = a + i, q = a + (i + 1) % n;

			if (w <= 384) {
				thin(px(o->x[p]) - ox, px(o->y[p]) - oy, px(o->x[q]) - ox,
				     px(o->y[q]) - oy, c, dash);
				continue;
			}
			solid(rgb);
			if (dash) {
				dashes(fine(o->x[p]), fine(o->y[p]), fine(o->x[q]), fine(o->y[q]),
				       w, dash);
				continue;
			}
			/* straight ones make square corners */
			bar(fine(o->x[p]), fine(o->y[p]), fine(o->x[q]), fine(o->y[q]), w,
			    last > 1 && (o->x[p] == o->x[q] || o->y[p] == o->y[q]));
			if (w > 600 && last > 1 && (o->closed[k] || i) &&
			    !(o->x[p] == o->x[q] || o->y[p] == o->y[q]))
				joint(fine(o->x[p]), fine(o->y[p]), w);
		}
	}
}

/* ---------- text ---------- */

static int bg_pass;

static void extras(const struct piece *q)
{
	const struct look *l = q->look;
	int n = q->from < 0 ? 0 : q->s == q->p->s + q->from ? q->n : 1;
	int x0, x1, c, foot, thick;

	if (!n)
		return;
	x0 = ln.place[q->from - ln.from];
	x1 = ln.place[q->from - ln.from + n];
	if (bg_pass) {
		if (l->back != NO_COLOUR)
			surf_box(x0, ln.top, x1 - x0, ln.high, colour_of(l->back));
		return;
	}
	c = l->colour == NO_COLOUR ? 0 : colour_of(l->colour);
	if (q->kind == PC_PICT) {
		struct pict *p = q->obj->pict;
		int w = px(q->obj->w * TWIP), h = px(q->obj->h * TWIP), y;

		ground.d = p ? pict_pixels(p, w, h) : NULL;
		ground.kind = FL_PICT;
		ground.x = x0;
		ground.y = ln.foot - h;
		ground.w = w;
		ground.h = h;
		for (y = ln.foot - h; ground.d && y < ln.foot; y++)
			if (y >= S->y0 && y < S->y1)
				span(y, x0, x0 + w);
		return;
	}
	foot = ln.foot - px(q->rise);
	thick = ppem_of(q->size) / 16;
	if (thick < 1)
		thick = 1;
	if (l->under)
		surf_box(x0, foot + (thick > 1 ? 2 : 1), x1 - x0, thick, c);
	if (l->strike)
		surf_box(x0, foot - ppem_of(q->size) * 3 / 10, x1 - x0, thick, c);
}

/* letters too small to be read are grey bars, as long as the words */
static int small_x, small_foot;

static void bars(const struct piece *q)
{
	int k, from = 0, c = q->look->colour == NO_COLOUR ? 0 : colour_of(q->look->colour);
	int ppem = ppem_of(q->size);

	if (q->kind != PC_TEXT)
		return;
	for (k = 0; k <= q->n; k++)
		if (k == q->n || q->s[k] == ' ') {
			int x0 = px(small_x + q->x[from]) + text_x, x1 = px(small_x + q->x[k]) + text_x;

			if (k > from) {
				surf_box(x0, small_foot - 1, x1 - x0, 1, c);
				if (ppem > 4)
					surf_box(x0, small_foot - 3, x1 - x0, 1, c);
			}
			from = k + 1;
		}
}

/* a smooth letter: its edges go by what is under each pixel */
static void soft(const struct glyph *g, int x, int y, int c)
{
	int wide = (g->w + 7) >> 3, r, i, b;

	for (r = 0; r < g->h; r++) {
		const uchar *s = g->bits + r * wide, *t = g->more + r * wide;
		uchar *p;

		if (y + r < S->y0 || y + r >= S->y1)
			continue;
		p = S->p + (long)(y + r) * S->w + x;
		for (i = 0; i < wide; i++, p += 8) {
			int hi = s[i], lo = t[i];

			for (b = 0; hi | lo; hi = hi << 1 & 255, lo = lo << 1 & 255, b++) {
				int k = (hi >> 6 & 2) | lo >> 7, at = x + 8 * i + b;

				if (!k || at < S->x0 || at >= S->x1)
					continue;
				if (k == 3)
					p[b] = c;
				else if (p[b] != THROUGH)
					p[b] = step_of(c, p[b], k);
				else if (k == 2)
					p[b] = c;
			}
		}
	}
}

static void letter(const struct ink *k)
{
	struct glyph g;
	int x, y, r, wide, c = k->colour;
	const uchar *s;

	ink_glyph(k, &g);
	x = k->x + g.left;
	y = k->foot - g.top;
	wide = (g.w + 7) >> 3;
	s = g.bits;
	if (g.more) {
		soft(&g, x, y, c);
		return;
	}
	if (x < S->x0 || x + g.w > S->x1) {	/* cut off at a side */
		for (r = 0; r < g.h; r++, s += wide) {
			int i;

			for (i = 0; i < g.w; i++)
				if (s[i >> 3] & 0x80 >> (i & 7))
					dot(x + i, y + r, c);
		}
		return;
	}
	for (r = 0; r < g.h; r++, s += wide) {
		uchar *p;
		int i;

		if (y + r < S->y0 || y + r >= S->y1)
			continue;
		p = S->p + (long)(y + r) * S->w + x;
		for (i = 0; i < wide; i++, p += 8) {
			int v = s[i], b;

			for (b = 0; v; v = v << 1 & 255, b++)
				if (v & 128)
					p[b] = c;
		}
	}
}

static void text(struct story *s, int i, int l, int x, int y)
{
	struct para *p = s->p[i];
	int top = px(y) - oy, size, rise, k;

	if (top >= S->y1 || top + px(p->l[l].h) + 1 < S->y0)
		return;
	look_face(&looks[look_at(p, p->l[l].from)], &size, &rise);
	if (ppem_of(size) < 6) {
		small_x = x;
		small_foot = top + px(p->l[l].up);
		line_pieces(p, l, bars);
		return;
	}
	place_line(s, i, l, x, top, 1, s == surf_sel ? surf_a : POS(0, 0),
		   s == surf_sel ? surf_b : POS(0, 0));
	bg_pass = 1;
	line_pieces(p, l, extras);
	bg_pass = 0;
	for (k = 0; k < ninks; k++) {
		if (ink[k].colour == SELECTED) {	/* turned round below */
			int look = look_at(p, ln.from);
			int n = 0, at = p->l[l].from;

			while (n < ln.n && ln.place[n + 1] <= ink[k].x)
				n++;
			if (n < ln.n)
				look = look_at(p, at + n);
			ink[k].colour = looks[look].colour == NO_COLOUR ? 0 : colour_of(looks[look].colour);
		}
		letter(&ink[k]);
	}
	line_pieces(p, l, extras);
	if (ln.sel0 < ln.sel1) {
		int x0 = ln.place[ln.sel0 - ln.from], x1 = ln.place[ln.sel1 - ln.from], r;

		if (x0 < S->x0)
			x0 = S->x0;
		if (x1 > S->x1)
			x1 = S->x1;
		for (r = top < S->y0 ? S->y0 : top; r < top + ln.high && r < S->y1; r++) {
			uchar *d = S->p + (long)r * S->w;

			for (k = x0; k < x1; k++)
				if (d[k] != THROUGH)
					d[k] ^= 15;
				else
					d[k] = 0;
		}
	}
}

/* ---------- pictures ---------- */

static void picture(struct pict *p, int x, int y, int w, int h, const int *cut,
		    int fliph, int flipv)
{
	int x1 = px(x + w) - ox, y1 = px(y + h) - oy, left = 1000 - cut[0] - cut[2];
	int high = 1000 - cut[1] - cut[3], aw, ah, cx, cy, i, r;
	const uchar *d;

	x = px(x) - ox;
	y = px(y) - oy;
	w = x1 - x;
	h = y1 - y;
	if (w < 1 || h < 1)
		return;
	/* the whole of it, so big that what is shown fits */
	aw = left > 0 && left < 1000 ? (int)((long long)w * 1000 / left) : w;
	ah = high > 0 && high < 1000 ? (int)((long long)h * 1000 / high) : h;
	if (aw > 8 * w || ah > 8 * h)
		aw = w, ah = h;
	cx = (int)((long long)aw * cut[0] / 1000);
	cy = (int)((long long)ah * cut[1] / 1000);
	d = p ? pict_pixels(p, aw, ah) : NULL;
	if (!d) {
		surf_box(x, y, w, h, 7);
		surf_frame(x, y, w, h, 8, 0);
		return;
	}
	for (r = y < S->y0 ? S->y0 : y; r < y1 && r < S->y1; r++) {
		int sy = (flipv ? y1 - 1 - r : r - y) + cy;
		int a = x < S->x0 ? S->x0 : x, b = x1 > S->x1 ? S->x1 : x1;
		uchar *o = S->p + (long)r * S->w;
		const uchar *s = d + (long)sy * aw + cx;

		if (sy < 0 || sy >= ah)
			continue;
		for (i = a; i < b; i++) {
			int k = fliph ? x1 - 1 - i : i - x, c;

			if (k + cx >= aw || k + cx < 0)
				continue;
			c = s[k];
			if (c != THROUGH)
				o[i] = c;
		}
	}
}

/* ---------- turned ---------- */

/* It is drawn straight on a surface of its own, then each pixel of the slide
 * looks up which one of those is there. */
static struct surf *under;
static int turned;

static void turn(int deg, int x, int y, int w, int h)
{
	int x0, y0, ww, hh, mx, my;

	if (deg) {
		if (under)
			return;
		x0 = px(x);
		y0 = px(y);
		ww = px(x + w) - x0;
		hh = px(y + h) - y0;
		mx = 8 + ww / 8;		/* text may stand out */
		my = 8 + hh / 2;
		if (my > 100)
			my = 100;
		under = S;
		turned = deg;
		S = surf_new(ww + 2 * mx, hh + 2 * my);
		memset(S->p, THROUGH, (size_t)S->w * S->h);
		ox = x0 - mx;
		oy = y0 - my;
		text_x = -ox;
		return;
	}
	if (under) {
		struct surf *t = S;
		int co = sine((turned + 90) * 16), si = sine(turned * 16);
		int cx = 2 * ox + t->w, cy = 2 * oy + t->h;	/* twice the middle */
		int rx = (int)(((long long)t->w * abs(co) + (long long)t->h * abs(si)) >> 17) + 1;
		int ry = (int)(((long long)t->w * abs(si) + (long long)t->h * abs(co)) >> 17) + 1;

		S = under;
		under = NULL;
		for (y = cy / 2 - ry; y <= cy / 2 + ry; y++) {
			uchar *o;

			if (y < S->y0 || y >= S->y1)
				continue;
			o = S->p + (long)y * S->w;
			for (x = cx / 2 - rx; x <= cx / 2 + rx; x++) {
				int dx = 2 * x + 1 - cx, dy = 2 * y + 1 - cy, sx, sy;

				if (x < S->x0 || x >= S->x1)
					continue;
				/* from the middle, 1/2 pixels, times 65536 */
				sx = (int)(((long long)dx * co + (long long)dy * si) >> 16);
				sy = (int)((-(long long)dx * si + (long long)dy * co) >> 16);
				sx = (sx + t->w) >> 1;
				sy = (sy + t->h) >> 1;
				if (sx >= 0 && sx < t->w && sy >= 0 && sy < t->h) {
					int c = t->p[(long)sy * t->w + sx];

					if (c != THROUGH)
						o[x] = c;
				}
			}
		}
		surf_free(t);
		ox = oy = text_x = 0;
	}
}

/* ---------- a holder without text ---------- */

static void hint(const struct shape *s, int x, int y, int w, int h)
{
	static struct story t;
	static const char *const say[] = { "", "Click to add a title", "Click to add a subtitle",
		"Click to add text" };
	struct look l;
	struct par p;
	int k;

	x = px(x);
	y = px(y);
	surf_frame(x, y, px(w), px(h), 8, 1);
	if (px(w) < 200)
		return;
	story_free(&t);
	l = looks[look_at(s->t.p[0], 0)];
	p = pars[s->t.p[0]->par];
	l.colour = 0x808080;
	p.list = N_NONE;
	story_add(&t, para_new(par_id(&p), look_id(&l)));
	para_add(t.p[0], say[s->role], -1, look_id(&l));
	k = text_lay(&t, (s->w - s->in[0] - s->in[2]) * TWIP, 1, 0);
	k = s->h * TWIP - k - (s->in[1] + s->in[3]) * TWIP;
	k = s->valign == 1 ? k / 2 : s->valign == 2 ? k : 0;
	text(&t, 0, 0, (s->x + s->in[0]) * TWIP, (s->y + s->in[1]) * TWIP + k);
}

const struct brush surf_brush = { fill, stroke, text, picture, turn, NULL };
const struct brush surf_hints = { fill, stroke, text, picture, turn, hint };
