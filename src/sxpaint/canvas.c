/*
 * canvas.c - Paint's picture in memory.
 *
 * The picture is one block of red, green and blue bytes, or of single
 * grey ones: a scan takes a third of the memory that way, and a page of
 * it fits the laptop. A colour drawn on a grey picture makes it a colour
 * one first (need_colour).
 *
 * Undo: a step keeps the 32 x 32 tiles it is about to change, as they
 * were (touch). A tile of one colour, which is most of a drawing, takes a
 * few bytes. Undo swaps them with the picture's, so the same step is then
 * the redo. A change to all of the picture (turn, resize, ...) makes a new
 * one and the step keeps the old. The oldest steps go when memory runs
 * low (trim).
 *
 * Everything that draws ends in span(): a piece of one row in one colour.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "paint.h"
#include "../sxdesk/sxmem.h"

struct pic P;
int changed, undo_lost;
uchar *tflag;
int tiles_x, tiles_y;
int dx0, dy0, dx1, dy1;
uchar ink[3], from[3];
int only;
struct flt F;
const uchar *look;

#define MAX_STEPS	100
#define SPARE_KB	700		/* free memory the undo steps leave */

struct ut {				/* a tile as it was */
	short tx, ty;
	uchar flat, c[3];		/* all of colour c, no px */
	uchar *px;
};
struct step {
	struct step *next;		/* the one before it */
	int whole;			/* old is the picture before it */
	struct pic old;
	struct ut *t;
	int nt, cap;
	size_t bytes;
};
static struct step *undos, *redos, *cur;
static int cur_lost;

/* ---------- memory ---------- */

static int drop_oldest(void);

void *big_alloc(size_t n)
{
	long kb = n / 1024 + 1;

	while (kb > free_kb())
		if (!drop_oldest())
			return NULL;
	return malloc(n);
}

size_t pic_bytes(const struct pic *p)
{
	return (size_t)p->w * p->h * p->bpp;
}

int pic_new(struct pic *p, int w, int h, int bpp)
{
	p->w = w;
	p->h = h;
	p->bpp = bpp;
	p->px = big_alloc(pic_bytes(p) + 4);	/* 4: rows are read as longs */
	return p->px != NULL;
}

void pic_free(struct pic *p)
{
	free(p->px);
	p->px = NULL;
}

/* ---------- undo ---------- */

static void step_free(struct step *s)
{
	int i;

	for (i = 0; i < s->nt; i++)
		free(s->t[i].px);
	free(s->t);
	pic_free(&s->old);
	free(s);
}

static void list_free(struct step **l)
{
	while (*l) {
		struct step *s = *l;
		*l = s->next;
		step_free(s);
	}
}

/* 1: there was one */
static int drop_oldest(void)
{
	struct step **p = &undos;

	if (!*p) {
		if (!redos)
			return 0;
		list_free(&redos);
		return 1;
	}
	while ((*p)->next)
		p = &(*p)->next;
	step_free(*p);
	*p = NULL;
	return 1;
}

void undo_forget(void)
{
	list_free(&undos);
	list_free(&redos);
	if (cur) {
		step_free(cur);
		cur = NULL;
	}
}

/* keep some memory free: the oldest steps go first */
static void trim(void)
{
	struct step *s;
	long need = SPARE_KB - free_kb();
	int n = 0;

	for (s = undos; s; s = s->next)
		n++;
	while (undos && (need > 0 || n > MAX_STEPS)) {
		for (s = undos; s->next; s = s->next)
			;
		need -= s->bytes / 1024;
		if (s == undos)
			undo_lost = 1;	/* that was the newest */
		drop_oldest();
		n--;
	}
}

/* the tiles belong to a picture of another size now */
static int tiles_setup(void)
{
	free(tflag);
	tiles_x = (P.w + TILE - 1) >> TSH;
	tiles_y = (P.h + TILE - 1) >> TSH;
	tflag = calloc(tiles_x, tiles_y);
	dx0 = dy0 = 1 << 30;
	dx1 = dy1 = -1;
	return tflag != NULL;
}

static uchar *tile_at(int tx, int ty, int *w, int *h)
{
	int x = tx << TSH, y = ty << TSH;

	*w = P.w - x < TILE ? P.w - x : TILE;
	*h = P.h - y < TILE ? P.h - y : TILE;
	return P.px + ((size_t)y * P.w + x) * P.bpp;
}

/* u becomes tile tx, ty as it is now */
static int tile_read(struct ut *u)
{
	size_t row = (size_t)P.w * P.bpp;
	int w, h, y, n;
	const uchar *p = tile_at(u->tx, u->ty, &w, &h);

	n = w * P.bpp;
	u->px = NULL;
	memcpy(u->c, p, P.bpp);
	/* one colour: every byte is the same as the one a pixel before it */
	u->flat = !memcmp(p, p + P.bpp, n - P.bpp);
	for (y = 1; y < h && u->flat; y++)
		u->flat = !memcmp(p, p + y * row, n);
	if (u->flat)
		return 1;
	u->px = malloc((size_t)n * h);
	if (!u->px)
		return 0;
	for (y = 0; y < h; y++)
		memcpy(u->px + (size_t)y * n, p + y * row, n);
	return 1;
}

/* n pixels of colour c */
static void run(uchar *p, int n, const uchar *c)
{
	int have = 3, bytes = n * 3;

	if (P.bpp == 1) {
		memset(p, c[0], n);
		return;
	}
	if (c[0] == c[1] && c[1] == c[2]) {
		memset(p, c[0], bytes);
		return;
	}
	if (n < 1)
		return;
	p[0] = c[0];
	p[1] = c[1];
	p[2] = c[2];
	while (have < bytes) {
		int k = have < bytes - have ? have : bytes - have;
		memcpy(p + have, p, k);
		have += k;
	}
}

static void tile_write(const struct ut *u)
{
	size_t row = (size_t)P.w * P.bpp;
	int w, h, y;
	uchar *p = tile_at(u->tx, u->ty, &w, &h);

	for (y = 0; y < h; y++)
		if (u->flat)
			run(p + y * row, w, u->c);
		else
			memcpy(p + y * row, u->px + (size_t)y * w * P.bpp, w * P.bpp);
}

static void mark_dirty(int x0, int y0, int x1, int y1)
{
	if (x0 < dx0) dx0 = x0;
	if (y0 < dy0) dy0 = y0;
	if (x1 > dx1) dx1 = x1;
	if (y1 > dy1) dy1 = y1;
}

static void tile_dirty(int tx, int ty)
{
	int w, h;

	tile_at(tx, ty, &w, &h);
	tflag[ty * tiles_x + tx] |= T_DIRTY;
	mark_dirty(tx << TSH, ty << TSH, (tx << TSH) + w, (ty << TSH) + h);
}

/* this step can't be taken back, and so none before it */
static void lose(void)
{
	cur_lost = 1;
	if (cur) {
		step_free(cur);
		cur = calloc(1, sizeof(*cur));
	}
	list_free(&undos);
}

static void tile_save(int tx, int ty)
{
	struct ut *u;

	if (!cur || cur_lost)
		return;
	if (cur->nt == cur->cap) {
		int n = cur->cap ? cur->cap * 2 : 16;
		/* a big step: is there still memory for it? */
		if (n > 32 && free_kb() < 300 + n * 3) {
			while (free_kb() < 300 + n * 3)
				if (!drop_oldest())
					break;
			if (free_kb() < 300 + n * 3) {
				lose();
				return;
			}
		}
		u = realloc(cur->t, n * sizeof(*u));
		if (!u) {
			lose();
			return;
		}
		cur->t = u;
		cur->cap = n;
	}
	u = &cur->t[cur->nt];
	u->tx = tx;
	u->ty = ty;
	if (!tile_read(u)) {
		lose();
		return;
	}
	cur->nt++;
	cur->bytes += sizeof(*u) + (u->flat ? 0 : TILE * TILE * P.bpp);
}

/* this part of the picture is about to change */
void touch(int x0, int y0, int x1, int y1)
{
	int tx, ty;

	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > P.w) x1 = P.w;
	if (y1 > P.h) y1 = P.h;
	if (x0 >= x1 || y0 >= y1)
		return;
	mark_dirty(x0, y0, x1, y1);
	for (ty = y0 >> TSH; ty <= (y1 - 1) >> TSH; ty++)
		for (tx = x0 >> TSH; tx <= (x1 - 1) >> TSH; tx++) {
			uchar *f = &tflag[ty * tiles_x + tx];
			if (!(*f & T_SAVED)) {
				tile_save(tx, ty);
				*f |= T_SAVED;
			}
			*f |= T_DIRTY;
		}
}

static void saved_clear(void)
{
	int i;

	for (i = 0; i < tiles_x * tiles_y; i++)
		tflag[i] &= ~T_SAVED;
}

void step_begin(void)
{
	step_end();
	list_free(&redos);
	saved_clear();
	cur_lost = 0;
	cur = calloc(1, sizeof(*cur));
	if (!cur)
		lose();
}

int step_open(void)
{
	return cur != NULL;
}

void step_end(void)
{
	struct step *s = cur;

	cur = NULL;
	if (!s)
		return;
	if (cur_lost) {
		undo_lost = 1;
		changed = 1;
	}
	if (!s->nt) {
		step_free(s);
		return;
	}
	changed = 1;
	s->next = undos;
	undos = s;
	trim();
}

void step_cancel(void)
{
	struct step *s = cur;
	int i;

	cur = NULL;
	if (!s)
		return;
	for (i = 0; i < s->nt; i++) {
		tile_write(&s->t[i]);
		tile_dirty(s->t[i].tx, s->t[i].ty);
	}
	step_free(s);
}

/* put a piece back that was cut out, or forget one that wasn't */
void float_cancel(void)
{
	if (F.on && F.lifted && cur_lost) {
		F.x = F.ox;		/* there was no memory for the step */
		F.y = F.oy;
		F.clear = 0;
		float_drop();
		return;
	}
	if (F.lifted)
		step_cancel();
	float_free();
}

int can_undo(void) { return undos != NULL; }
int can_redo(void) { return redos != NULL; }

int undo(int redo)
{
	struct step **a = redo ? &redos : &undos, **b = redo ? &undos : &redos, *s = *a;
	int i, ok = 1;

	if (!s)
		return 0;
	*a = s->next;
	changed = 1;
	if (s->whole) {
		struct pic t = P;
		P = s->old;
		s->old = t;
		s->next = *b;
		*b = s;
		tiles_setup();
		return 1;
	}
	for (i = 0; i < s->nt; i++) {
		struct ut now = s->t[i];
		if (ok && !tile_read(&now))
			ok = 0;
		if (!ok)
			now.px = NULL;
		tile_write(&s->t[i]);
		tile_dirty(now.tx, now.ty);
		free(s->t[i].px);
		s->t[i] = now;
	}
	if (ok) {
		s->next = *b;
		*b = s;
	} else {			/* no memory to go the other way again */
		step_free(s);
		list_free(b);
	}
	return 0;
}

/* another picture altogether, with nothing to undo yet */
int pic_set(struct pic *n)
{
	undo_forget();
	pic_free(&P);
	P = *n;
	n->px = NULL;
	changed = undo_lost = 0;
	return tiles_setup();
}

int pic_replace(struct pic *n)
{
	struct step *s;

	step_end();
	list_free(&redos);
	s = calloc(1, sizeof(*s));
	if (s) {
		s->whole = 1;
		s->old = P;
		s->bytes = pic_bytes(&P);
		s->next = undos;
		undos = s;
	} else {
		pic_free(&P);
		list_free(&undos);
		undo_lost = 1;
	}
	P = *n;
	changed = 1;
	trim();
	return tiles_setup();
}

/* ---------- drawing ---------- */

int is_grey(const uchar *c)
{
	return c[0] == c[1] && c[1] == c[2];
}

static void span(int y, int a, int b)
{
	uchar *p;

	if (a < 0) a = 0;
	if (b > P.w) b = P.w;
	if (y < 0 || y >= P.h || a >= b)
		return;
	touch(a, y, b, y + 1);
	p = P.px + ((size_t)y * P.w + a) * P.bpp;
	if (!only) {
		run(p, b - a, ink);
		return;
	}
	for (; a < b; a++, p += P.bpp)
		if (!memcmp(p, from, P.bpp))
			memcpy(p, ink, P.bpp);
}

/* the brush: for each row the columns left and right of its middle */
#define DOT_MAX	24
static signed char dot_l[DOT_MAX], dot_r[DOT_MAX];
static int dot_n = 1, dot_y;

void dot_set(int kind, int size)
{
	int i, c;

	if (size < 1) size = 1;
	if (size > DOT_MAX) size = DOT_MAX;
	c = (size - 1) / 2;
	dot_n = size;
	dot_y = -c;
	for (i = 0; i < size; i++) {
		int in = 0;
		if (kind == DOT_ROUND && size > 2) {
			double v = (i + 0.5) * 2 / size - 1;
			in = (int)(size / 2.0 * (1 - sqrt(1 - v * v)) + 0.5);
			if (size == 3)
				in = i != 1;
		}
		if (kind == DOT_ROUND || kind == DOT_SQUARE) {
			dot_l[i] = in - c;
			dot_r[i] = size - in - c;
		} else {
			dot_l[i] = (kind == DOT_BACK ? i : size - 1 - i) - c;
			dot_r[i] = dot_l[i] + 1;
		}
	}
}

/* the brush moved along a row from xa to xb */
static void dots(int xa, int xb, int y)
{
	int i;

	for (i = 0; i < dot_n; i++)
		span(y + dot_y + i, xa + dot_l[i], xb + dot_r[i]);
}

void draw_line(int x0, int y0, int x1, int y1)
{
	int dx, dy, sx, sy = 1, e, xs;

	if (y0 > y1) {			/* down: the runs come row by row */
		int t = x0; x0 = x1; x1 = t;
		t = y0; y0 = y1; y1 = t;
	}
	dx = abs(x1 - x0);
	dy = y1 - y0;
	sx = x1 < x0 ? -1 : 1;
	e = dx - dy;
	xs = x0;
	for (;;) {
		int e2 = 2 * e, nx = x0;
		if (x0 == x1 && y0 == y1)
			break;
		if (e2 > -dy) {
			e -= dy;
			nx += sx;
		}
		if (e2 < dx) {
			e += dx;
			dots(xs < x0 ? xs : x0, xs < x0 ? x0 : xs, y0);
			y0 += sy;
			xs = nx;
		}
		x0 = nx;
	}
	dots(xs < x0 ? xs : x0, xs < x0 ? x0 : xs, y0);
}

void draw_curve(const struct pt *p)
{
	int i, n, ox = p[0].x, oy = p[0].y;
	long len = 0;

	for (i = 0; i < 3; i++)
		len += abs(p[i + 1].x - p[i].x) + abs(p[i + 1].y - p[i].y);
	n = len / 6 + 1;
	if (n > 100)
		n = 100;
	for (i = 1; i <= n; i++) {
		double t = (double)i / n, u = 1 - t;
		double a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
		int x = (int)floor(a * p[0].x + b * p[1].x + c * p[2].x + d * p[3].x + 0.5);
		int y = (int)floor(a * p[0].y + b * p[1].y + c * p[2].y + d * p[3].y + 0.5);
		draw_line(ox, oy, x, y);
		ox = x;
		oy = y;
	}
}

void draw_poly(const struct pt *p, int n, int closed)
{
	int i;

	for (i = 0; i + 1 < n; i++)
		draw_line(p[i].x, p[i].y, p[i + 1].x, p[i + 1].y);
	if (closed && n > 2)
		draw_line(p[n - 1].x, p[n - 1].y, p[0].x, p[0].y);
}

/* the inside of a closed line, row by row: where the lines cross a row,
 * inside and outside take turns */
static void poly_rows(const struct pt *p, int n, int ya, int yb,
		      void (*row)(int y, int a, int b))
{
	int *xs = malloc(n * sizeof(int)), y, i, k, m;

	if (!xs)
		return;
	for (i = 0, y = 1 << 30, m = -1; i < n; i++) {
		if (p[i].y < y) y = p[i].y;
		if (p[i].y > m) m = p[i].y;
	}
	if (ya < y) ya = y;
	if (yb > m) yb = m;
	for (y = ya; y < yb; y++) {
		for (i = m = 0; i < n; i++) {
			const struct pt *a = &p[i], *b = &p[i + 1 < n ? i + 1 : 0];
			int x;
			if (a->y > b->y) {
				const struct pt *t = a; a = b; b = t;
			}
			if (y < a->y || y >= b->y)
				continue;
			x = a->x + (int)((long long)(y - a->y) * (b->x - a->x) / (b->y - a->y));
			for (k = m++; k > 0 && xs[k - 1] > x; k--)
				xs[k] = xs[k - 1];
			xs[k] = x;
		}
		for (i = 0; i + 1 < m; i += 2)
			row(y, xs[i], xs[i + 1] + 1);
	}
	free(xs);
}

void fill_poly(const struct pt *p, int n)
{
	poly_rows(p, n, 0, P.h, span);
}

static uchar *mk;			/* the mask being made */
static int mk_x, mk_y, mk_w;

static void mask_row(int y, int a, int b)
{
	a -= mk_x;
	b -= mk_x;
	if (a < 0) a = 0;
	if (b > mk_w) b = mk_w;
	if (a < b)
		memset(mk + (size_t)(y - mk_y) * mk_w + a, 255, b - a);
}

uchar *poly_mask(const struct pt *p, int n, int x, int y, int w, int h)
{
	mk = calloc(w, h);
	mk_x = x;
	mk_y = y;
	mk_w = w;
	if (mk)
		poly_rows(p, n, y, y + h, mask_row);
	return mk;
}

/* how far a row of a box with round corners starts from its side; rx and
 * ry are in half pixels, i counts from the top or the bottom */
static int inset(int i, int rx, int ry)
{
	double v;

	if (2 * i >= ry || rx <= 0)
		return 0;
	v = (ry - 2 * i - 1) / (double)ry;
	return v <= 0 ? 0 : (int)(rx / 2.0 * (1 - sqrt(1 - v * v)) + 0.5);
}

/* a box with an edge and a colour inside (NULL: without), its corners cut
 * to a radius of rx, ry half pixels: with all of its width and height an
 * ellipse */
void draw_box(int x0, int y0, int x1, int y1, int rx, int ry, int width,
	      const uchar *edge, const uchar *inside)
{
	int y, ya = y0 < 0 ? 0 : y0, yb = y1 > P.h ? P.h : y1;
	int irx = rx - 2 * width, iry = ry - 2 * width;

	for (y = ya; y < yb; y++) {
		int t = y - y0, b = y1 - 1 - y, i = t < b ? t : b;
		int in = inset(i, rx, ry), a = x0 + in, e = x1 - in, ia, ie;
		if (a >= e) {		/* the ends of a very narrow one */
			a = (x0 + x1 - 1) / 2;
			e = x1 - (a - x0);
		}
		if (edge) {
			ia = ie = e;
			if (i >= width) {
				in = inset(i - width, irx, iry);
				ia = x0 + width + in;
				ie = x1 - width - in;
				if (ia <= a) ia = a + 1;
				if (ie >= e) ie = e - 1;
				if (ia >= ie)
					ia = ie = e;
			}
			memcpy(ink, edge, 3);
			span(y, a, ia);
			if (ie < e)
				span(y, ie, e);
			a = ia;
			e = ie;
		}
		if (inside && a < e) {
			memcpy(ink, inside, 3);
			span(y, a, e);
		}
	}
}

void spray(int x, int y, int r)
{
	int i, n = r + 4;

	for (i = 0; i < n; i++) {
		int a = rand() % (2 * r + 1) - r, b = rand() % (2 * r + 1) - r;
		if (a * a + b * b <= r * r)
			span(y + b, x + a, x + a + 1);
	}
}

void get_colour(int x, int y, uchar *c)
{
	const uchar *p;

	if (x < 0 || y < 0 || x >= P.w || y >= P.h)
		return;
	p = P.px + ((size_t)y * P.w + x) * P.bpp;
	c[0] = p[0];
	c[1] = P.bpp == 1 ? p[0] : p[1];
	c[2] = P.bpp == 1 ? p[0] : p[2];
}

/* ---------- filling ---------- */

/* The area around a point: rows of it are filled one after the other, and
 * the ones above and below wait on a stack (Paul Heckbert's way, Graphics
 * Gems, 1990). With a tolerance the new colour may be as near as the old
 * one, so what is done is kept in done, a bit for each pixel. */

struct seg { short y, l, r, d; };
static struct seg *segs;
static int nsegs, segs_cap;
static uchar *done;
static int f_tol;
static uchar f_c[3];

static int seg_push(int y, int l, int r, int d)
{
	if (y + d < 0 || y + d >= P.h)
		return 1;
	if (nsegs == segs_cap) {
		int n = segs_cap ? segs_cap * 2 : 256;
		struct seg *s = realloc(segs, n * sizeof(*s));
		if (!s)
			return 0;
		segs = s;
		segs_cap = n;
	}
	segs[nsegs].y = y;
	segs[nsegs].l = l;
	segs[nsegs].r = r;
	segs[nsegs++].d = d;
	return 1;
}

static int near_c(const uchar *p, int x, int y)
{
	int i;

	for (i = 0; i < P.bpp; i++)
		if (abs(p[i] - f_c[i]) > f_tol)
			return 0;
	if (done) {
		size_t k = (size_t)y * P.w + x;
		return !(done[k >> 3] >> (k & 7) & 1);
	}
	return 1;
}

/* from x on, in steps of d, while it is (want 1) or isn't (0) the colour:
 * the first x that is different */
static int go(int x, int y, int d, int end, int want)
{
	const uchar *p = P.px + ((size_t)y * P.w + x) * P.bpp;
	int step = d * P.bpp;

	if (done) {
		while (x != end && near_c(p, x, y) == want)
			x += d, p += step;
	} else if (P.bpp == 1) {
		while (x != end && (*p == f_c[0]) == want)
			x += d, p += step;
	} else {
		unsigned c = f_c[0] | f_c[1] << 8, b = f_c[2];
		if (want)
			while (x != end && (p[0] | p[1] << 8) == (int)c && p[2] == b)
				x += d, p += step;
		else
			while (x != end && !((p[0] | p[1] << 8) == (int)c && p[2] == b))
				x += d, p += step;
	}
	return x;
}

static void fill_row(int y, int a, int b)
{
	span(y, a, b);
	if (done) {
		size_t k = (size_t)y * P.w + a;
		for (; a < b; a++, k++)
			done[k >> 3] |= 1 << (k & 7);
	}
}

/* 0: there was no memory for all of it */
int flood(int x, int y, int tol)
{
	int ok = 1;

	if (x < 0 || y < 0 || x >= P.w || y >= P.h)
		return 1;
	memcpy(f_c, P.px + ((size_t)y * P.w + x) * P.bpp, P.bpp);
	f_tol = tol;
	done = NULL;
	if (tol) {
		done = calloc((size_t)P.w * P.h / 8 + 1, 1);
		if (!done)
			return 0;
	} else if (!memcmp(f_c, ink, P.bpp)) {
		return 1;
	}
	only = 0;
	nsegs = 0;
	seg_push(y, x, x, 1);
	seg_push(y + 1, x, x, -1);
	while (nsegs && ok) {
		struct seg s = segs[--nsegs];
		int l, r;
		y = s.y + s.d;
		x = go(s.l, y, -1, -1, 1);
		if (x < s.l) {
			l = x + 1;
			if (l < s.l)
				ok &= seg_push(y, l, s.l - 1, -s.d);
			x = s.l + 1;
			r = x < P.w ? go(x, y, 1, P.w, 1) : x;
			fill_row(y, l, r);
		} else {
			x = s.l + 1;
			l = r = x > s.r ? s.r + 1 : go(x, y, 1, s.r + 1, 0);
			if (l > s.r)
				continue;
			r = go(l, y, 1, P.w, 1);
			fill_row(y, l, r);
		}
		for (;;) {
			ok &= seg_push(y, l, r - 1, s.d);
			if (r > s.r + 1)
				ok &= seg_push(y, s.r + 1, r - 1, -s.d);
			if (r > s.r)
				break;
			l = go(r, y, 1, s.r + 1, 0);
			if (l > s.r)
				break;
			r = go(l, y, 1, P.w, 1);
			fill_row(y, l, r);
		}
	}
	free(done);
	done = NULL;
	free(segs);
	segs = NULL;
	segs_cap = 0;
	return ok;
}

/* ---------- the piece that floats ---------- */

void float_free(void)
{
	pic_free(&F.p);
	free(F.mask);
	memset(&F, 0, sizeof(F));
}

int lift(int x, int y, int w, int h, uchar *mask, const uchar *bg, int copy)
{
	int i;

	float_free();
	if (!pic_new(&F.p, w, h, P.bpp)) {
		memset(&F, 0, sizeof(F));
		free(mask);
		return 0;
	}
	F.on = 1;
	F.x = F.ox = x;
	F.y = F.oy = y;
	F.mask = mask;
	for (i = 0; i < h; i++)
		memcpy(F.p.px + (size_t)i * w * P.bpp,
		       P.px + ((size_t)(y + i) * P.w + x) * P.bpp, w * P.bpp);
	if (copy)
		return 1;
	F.lifted = 1;
	step_begin();
	touch(x, y, x + w, y + h);
	for (i = 0; i < h; i++) {
		uchar *p = P.px + ((size_t)(y + i) * P.w + x) * P.bpp;
		const uchar *m = mask + (size_t)i * w;
		int a, b;
		if (!mask) {
			run(p, w, bg);
			continue;
		}
		for (a = 0; a < w; a = b) {
			for (; a < w && !m[a]; a++)
				;
			for (b = a; b < w && m[b]; b++)
				;
			if (b > a)
				run(p + a * P.bpp, b - a, bg);
		}
	}
	return 1;
}

/* the piece over columns a..b of row y, which are at d */
static void merge_row(int y, int a, int b, uchar *d)
{
	int x = a > F.x ? a : F.x, e = b < F.x + F.p.w ? b : F.x + F.p.w, k, bpp = P.bpp;
	const uchar *m, *s;

	if (x >= e)
		return;
	d += (x - a) * bpp;
	m = F.mask ? F.mask + (size_t)(y - F.y) * F.p.w + (x - F.x) : NULL;
	if (F.text) {
		for (; x < e; x++, d += bpp, m++) {
			int v = *m + (*m >> 7);		/* 0..256 */
			if (!F.clear)
				memcpy(d, F.back, bpp);
			if (v)
				for (k = 0; k < bpp; k++)
					d[k] += ((F.key[k] - d[k]) * v) >> 8;
		}
		return;
	}
	s = F.p.px + ((size_t)(y - F.y) * F.p.w + (x - F.x)) * bpp;
	if (!m && !F.clear && !look) {
		memcpy(d, s, (e - x) * bpp);
		return;
	}
	for (; x < e; x++, d += bpp, s += bpp) {
		if (m && !*m++)
			continue;
		if (F.clear && !memcmp(s, F.key, bpp))
			continue;
		for (k = 0; k < bpp; k++)
			d[k] = look ? look[s[k]] : s[k];
	}
}

const uchar *seen_row(int y, int a, int b, uchar *tmp)
{
	const uchar *s = P.px + ((size_t)y * P.w + a) * P.bpp;
	int n = (b - a) * P.bpp, over, i;

	over = F.on && y >= F.y && y < F.y + F.p.h && a < F.x + F.p.w && b > F.x;
	if (!over && (!look || F.on))
		return s;
	if (look && !F.on)
		for (i = 0; i < n; i++)
			tmp[i] = look[s[i]];
	else
		memcpy(tmp, s, n);
	if (over)
		merge_row(y, a, b, tmp);
	return tmp;
}

void float_drop(void)
{
	int x0, y0, x1, y1, y;

	if (!F.on)
		return;
	x0 = F.x > 0 ? F.x : 0;
	y0 = F.y > 0 ? F.y : 0;
	x1 = F.x + F.p.w < P.w ? F.x + F.p.w : P.w;
	y1 = F.y + F.p.h < P.h ? F.y + F.p.h : P.h;
	if (!cur)
		step_begin();
	if (x0 < x1 && y0 < y1) {
		touch(x0, y0, x1, y1);
		for (y = y0; y < y1; y++)
			merge_row(y, x0, x1, P.px + ((size_t)y * P.w + x0) * P.bpp);
	}
	step_end();
	float_free();
}

int need_colour(void)
{
	struct pic n;

	if (P.bpp == 3)
		return 1;
	if (!pic_to(&P, &n, 3))
		return 0;
	return pic_replace(&n);
}

int float_fit(void)
{
	struct pic n;

	if (!F.on || F.text || F.p.bpp == P.bpp)
		return 1;
	if (P.bpp == 1 && need_colour())
		return 1;
	if (!pic_to(&F.p, &n, P.bpp))
		return 0;
	pic_free(&F.p);
	F.p = n;
	return 1;
}

/* ---------- changes to all of a picture ---------- */

int pic_copy(const struct pic *s, struct pic *d)
{
	if (!pic_new(d, s->w, s->h, s->bpp))
		return 0;
	memcpy(d->px, s->px, pic_bytes(s));
	return 1;
}

int pic_crop(const struct pic *s, struct pic *d, int x, int y, int w, int h,
	     const uchar *bg)
{
	int i, k, a = x < 0 ? -x : 0, b = s->w - x < w ? s->w - x : w;

	if (!pic_new(d, w, h, s->bpp))
		return 0;
	for (i = 0; i < h; i++) {
		uchar *o = d->px + (size_t)i * w * d->bpp;
		if (a > 0 || b < w || y + i < 0 || y + i >= s->h)
			for (k = 0; k < w * d->bpp; k++)
				o[k] = bg[d->bpp == 1 ? 0 : k % 3];
		if (y + i >= 0 && y + i < s->h && a < b)
			memcpy(o + a * d->bpp, s->px + ((size_t)(y + i) * s->w + x + a) * s->bpp,
			       (b - a) * s->bpp);
	}
	return 1;
}

int pic_turn(const struct pic *s, struct pic *d, int right)
{
	int x, y, bpp = s->bpp;
	long step;

	if (!pic_new(d, s->h, s->w, bpp))
		return 0;
	step = right ? (long)d->w * bpp : -(long)d->w * bpp;
	for (y = 0; y < s->h; y++) {
		const uchar *p = s->px + (size_t)y * s->w * bpp;
		uchar *o = right ? d->px + (size_t)(d->w - 1 - y) * bpp :
			d->px + ((size_t)(d->h - 1) * d->w + y) * bpp;
		if (bpp == 1)
			for (x = s->w; x > 0; x--, o += step)
				*o = *p++;
		else
			for (x = s->w; x > 0; x--, o += step, p += 3) {
				o[0] = p[0];
				o[1] = p[1];
				o[2] = p[2];
			}
	}
	return 1;
}

void pic_flip(struct pic *p, int upside)
{
	size_t n = (size_t)p->w * p->bpp;
	int y, k;

	if (upside) {
		uchar *t = malloc(n);
		if (!t)
			return;
		for (y = 0; y < p->h / 2; y++) {
			uchar *a = p->px + y * n, *b = p->px + (p->h - 1 - y) * n;
			memcpy(t, a, n);
			memcpy(a, b, n);
			memcpy(b, t, n);
		}
		free(t);
		return;
	}
	for (y = 0; y < p->h; y++) {
		uchar *a = p->px + y * n, *b = a + n - p->bpp;
		for (; a < b; a += p->bpp, b -= p->bpp)
			for (k = 0; k < p->bpp; k++) {
				uchar t = a[k];
				a[k] = b[k];
				b[k] = t;
			}
	}
}

/* where each column of the new row comes from: its first one, and either
 * how far (of 256) it is to the next one, or that it is the mean of all
 * up to the next entry's */
struct col { int x, f; };

static struct col *make_cols(int sw, int w, int smooth)
{
	struct col *c = malloc((w + 1) * sizeof(*c));
	int i;

	for (i = 0; c && i <= w; i++) {
		c[i].f = 0;
		if (!smooth) {
			c[i].x = (int)((2LL * i + 1) * sw / (2 * w));
		} else if (w <= sw) {
			c[i].x = (int)((long long)i * sw / w);
		} else {
			long long at = ((2LL * i + 1) * sw * 128) / w - 128;
			if (at < 0)
				at = 0;
			c[i].x = (int)(at >> 8);
			c[i].f = (int)(at & 255);
			if (c[i].x >= sw - 1) {
				c[i].x = sw - 1;
				c[i].f = 0;
			}
		}
	}
	return c;
}

static inline unsigned rd4(const uchar *p) { unsigned v; memcpy(&v, p, 4); return v; }

/* f of 256 from a to b, for four bytes at once */
static inline unsigned between(unsigned a, unsigned b, int f)
{
	unsigned l = (a & 0xff00ff) * (256 - f) + (b & 0xff00ff) * f + 0x800080;
	unsigned h = (a >> 8 & 0xff00ff) * (256 - f) + (b >> 8 & 0xff00ff) * f + 0x800080;

	return (l >> 8 & 0xff00ff) | (h & 0xff00ff00);
}

/* one row of s, w pixels wide */
static void scale_row(const uchar *s, int sw, uchar *o, int w, int bpp, const struct col *c,
		      int smooth)
{
	int i, k;

	for (i = 0; i < w; i++, c++) {
		const uchar *p = s + c->x * bpp;
		if (smooth && w <= sw) {	/* the mean of what falls in it */
			int n = c[1].x - c->x, j;
			for (k = 0; k < bpp; k++) {
				unsigned sum = n / 2;
				for (j = 0; j < n; j++)
					sum += p[j * bpp + k];
				*o++ = sum / n;
			}
		} else if (!c->f) {
			for (k = 0; k < bpp; k++)
				*o++ = p[k];
		} else if (bpp == 3 && c->x + 2 < sw) {
			unsigned v = between(rd4(p), rd4(p + 3), c->f);
			*o++ = v;
			*o++ = v >> 8;
			*o++ = v >> 16;
		} else {
			for (k = 0; k < bpp; k++)
				*o++ = p[k] + (((p[k + bpp] - p[k]) * c->f + 128) >> 8);
		}
	}
}

/* smaller both ways: each pixel is the mean of a box. The rows of the box
 * are added up first, in sum, then its columns. */
static void shrink(const struct pic *s, struct pic *d, const struct col *cols, unsigned *sum)
{
	int bpp = s->bpp, sn = s->w * bpp, y, i, b = 0;
	const uchar *p = s->px;
	uchar *o = d->px;

	for (y = 0; y < d->h; y++) {
		int a = b, rows, last = 0;
		unsigned f = 0;
		const unsigned *q = sum;
		b = (int)((long long)(y + 1) * s->h / d->h);
		rows = b - a;
		for (; a < b; a++) {
			unsigned *t = sum;
			if (a == b - rows)
				for (i = sn; i > 0; i--)
					*t++ = *p++;
			else
				for (i = sn; i > 0; i--)
					*t++ += *p++;
		}
		for (i = 0; i < d->w; i++) {
			int n = cols[i + 1].x - cols[i].x, k, j;
			unsigned v[3] = { 0, 0, 0 };
			if (n != last) {	/* two widths there are, at most */
				last = n;
				f = n * rows <= 4096 ? (1 << 24) / (n * rows) + 1 : 0;
			}
			if (bpp == 1)
				for (k = n; k > 0; k--)
					v[0] += *q++;
			else
				for (k = n; k > 0; k--, q += 3) {
					v[0] += q[0];
					v[1] += q[1];
					v[2] += q[2];
				}
			/* divided, but a product is quicker: it stays in 32 bits,
			 * and equal pixels come out as they were */
			for (j = 0; j < bpp; j++)
				*o++ = f ? (v[j] * f + 0x7fffff) >> 24 : v[j] / (n * rows);
		}
	}
}

int pic_scale(const struct pic *s, struct pic *d, int w, int h, int smooth)
{
	int bpp = s->bpp, n = w * bpp, y, i, have0 = -1, have1 = -1;
	uchar *r0, *r1;
	unsigned *sum;
	struct col *cols;

	r0 = malloc(n);
	r1 = malloc(n);
	sum = malloc((w > s->w ? w : s->w) * bpp * sizeof(*sum));
	cols = make_cols(s->w, w, smooth);
	d->px = NULL;
	if (!r0 || !r1 || !sum || !cols || !pic_new(d, w, h, bpp)) {
		free(r0);
		free(r1);
		free(sum);
		free(cols);
		return 0;
	}
	if (smooth && w <= s->w && h <= s->h) {
		shrink(s, d, cols, sum);
		h = 0;
	}
#define SROW(y)	(s->px + (size_t)(y) * s->w * bpp)
	for (y = 0; y < h; y++) {
		uchar *o = d->px + (size_t)y * n;
		if (h < s->h && smooth) {
			int a = (int)((long long)y * s->h / h);
			int b = (int)((long long)(y + 1) * s->h / h), c = b - a;
			memset(sum, 0, n * sizeof(*sum));
			for (; a < b; a++) {
				scale_row(SROW(a), s->w, r0, w, bpp, cols, 1);
				for (i = 0; i < n; i++)
					sum[i] += r0[i];
			}
			for (i = 0; i < n; i++)
				o[i] = (sum[i] + c / 2) / c;
		} else if (smooth) {
			long long at = ((2LL * y + 1) * s->h * 128) / h - 128;
			int a, f;
			uchar *t;
			if (at < 0)
				at = 0;
			a = (int)(at >> 8);
			f = (int)(at & 255);
			if (a >= s->h - 1) {
				a = s->h - 1;
				f = 0;
			}
			if (have1 == a) {	/* the lower row is the upper one now */
				t = r0; r0 = r1; r1 = t;
				i = have0; have0 = have1; have1 = i;
			}
			if (have0 != a) {
				scale_row(SROW(a), s->w, r0, w, bpp, cols, 1);
				have0 = a;
			}
			if (f && have1 != a + 1) {
				scale_row(SROW(a + 1), s->w, r1, w, bpp, cols, 1);
				have1 = a + 1;
			}
			if (!f) {
				memcpy(o, r0, n);
				continue;
			}
			for (i = 0; i + 4 <= n; i += 4) {
				unsigned v = between(rd4(r0 + i), rd4(r1 + i), f);
				memcpy(o + i, &v, 4);
			}
			for (; i < n; i++)
				o[i] = r0[i] + (((r1[i] - r0[i]) * f + 128) >> 8);
		} else {
			int a = (int)((2LL * y + 1) * s->h / (2 * h));
			if (y && have0 == a)
				memcpy(o, o - n, n);
			else
				scale_row(SROW(a), s->w, o, w, bpp, cols, 0);
			have0 = a;
		}
	}
	free(r0);
	free(r1);
	free(sum);
	free(cols);
	return 1;
}

void pic_table(struct pic *p, const uchar *t)
{
	uchar *a = p->px, *e = a + pic_bytes(p);

	for (; a < e; a++)
		*a = t[*a];
}

int pic_to(const struct pic *s, struct pic *d, int bpp)
{
	const uchar *a = s->px, *e = a + pic_bytes(s);
	uchar *o;

	if (!pic_new(d, s->w, s->h, bpp))
		return 0;
	o = d->px;
	if (bpp == s->bpp)
		memcpy(o, a, pic_bytes(s));
	else if (bpp == 3)
		for (; a < e; a++, o += 3)
			o[0] = o[1] = o[2] = *a;
	else
		for (; a < e; a += 3)
			*o++ = (a[0] * 77 + a[1] * 150 + a[2] * 29 + 128) >> 8;
	return 1;
}
