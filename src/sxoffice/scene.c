/*
 * scene.c - what is to be drawn for a slide, in which order: the window, the
 * show, the little pictures in the list and the PDF all ask it.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include "deck.h"

const struct story *scene_open;

static struct outline o;		/* too big for the stack */

/* ---------- places ---------- */

void line_ends(const struct shape *s, int *x0, int *y0, int *x1, int *y1)
{
	*x0 = s->fliph ? s->x + s->w : s->x;
	*x1 = s->fliph ? s->x : s->x + s->w;
	*y0 = s->flipv ? s->y + s->h : s->y;
	*y1 = s->flipv ? s->y : s->y + s->h;
	turn_point(s->turn, s->x + s->w / 2, s->y + s->h / 2, x0, y0);
	turn_point(s->turn, s->x + s->w / 2, s->y + s->h / 2, x1, y1);
}

void shape_box(const struct shape *s, int *x0, int *y0, int *x1, int *y1)
{
	int k;

	*x0 = *y0 = 1 << 28;
	*x1 = *y1 = -(1 << 28);
	for (k = 0; k < 4; k++) {
		int x = s->x + (k & 1 ? s->w : 0), y = s->y + (k & 2 ? s->h : 0);

		turn_point(s->turn, s->x + s->w / 2, s->y + s->h / 2, &x, &y);
		if (x < *x0) *x0 = x;
		if (y < *y0) *y0 = y;
		if (x > *x1) *x1 = x;
		if (y > *y1) *y1 = y;
	}
}

void text_place(struct shape *s, int number, int *x, int *y)
{
	int l, t, r, b, high = text_fit(s, number), room = s->h - high;

	text_room(s, &l, &t, &r, &b);
	*x = (s->x + l) * TWIP;
	*y = (s->y + t + (s->valign == 1 ? room / 2 : s->valign == 2 ? room : 0)) * TWIP;
	if (s->nowrap && s->t.n) {
		int more = s->t.p[0]->colw - (s->w - l - r) * TWIP;
		int align = pars[s->t.p[0]->par].align;

		*x -= align == A_CENTRE ? more / 2 : align == A_RIGHT ? more : 0;
	}
}

void cell_box(const struct shape *s, int r, int c, int *x, int *y, int *w, int *h)
{
	const struct grid *g = s->grid;
	const struct gcell *q = &GCELL(g, r, c);
	int k;

	*x = s->x;
	*y = s->y;
	for (k = 0; k < c; k++)
		*x += g->width[k];
	for (k = 0; k < r; k++)
		*y += g->height[k];
	for (*w = 0, k = c; k < g->cols && (k < c + q->cs || k == c); k++)
		*w += g->width[k];
	for (*h = 0, k = r; k < g->rows && (k < r + q->rs || k == r); k++)
		*h += g->height[k];
}

void cell_text(const struct shape *s, int r, int c, int *x, int *y)
{
	const struct gcell *q = &GCELL(s->grid, r, c);
	int w, h;

	cell_box(s, r, c, x, y, &w, &h);
	*x = (*x + 144) * TWIP;
	*y = (*y + 72 + (q->valign == 1 ? (h - q->high) / 2 : q->valign == 2 ? h - q->high : 0)) * TWIP;
}

/* ---------- drawing ---------- */

static void place(const struct shape *s)
{
	int i, x = s->x * TWIP, y = s->y * TWIP;
	int cx = x + s->w * TWIP / 2, cy = y + s->h * TWIP / 2;

	for (i = 0; i < o.n; i++) {
		o.x[i] += x;
		o.y[i] += y;
		turn_point(s->turn, cx, cy, &o.x[i], &o.y[i]);
	}
}

static void rect(int x, int y, int w, int h)
{
	o.n = 4;
	o.pieces = 1;
	o.from[0] = 0;
	o.from[1] = 4;
	o.closed[0] = 1;
	o.x[0] = o.x[3] = x;
	o.x[1] = o.x[2] = x + w;
	o.y[0] = o.y[1] = y;
	o.y[2] = o.y[3] = y + h;
}

static void rule(int x0, int y0, int x1, int y1, int wide, int dash, int rgb, const struct brush *b)
{
	o.n = 2;
	o.pieces = 1;
	o.from[0] = 0;
	o.from[1] = 2;
	o.closed[0] = 0;
	o.x[0] = x0;
	o.y[0] = y0;
	o.x[1] = x1;
	o.y[1] = y1;
	b->stroke(&o, wide, dash, rgb);
}

static void lines(struct story *t, int x, int y, const struct brush *b)
{
	int i, k;

	if (t != scene_open && t->n == 1 && !t->p[0]->n)
		return;
	for (i = 0; i < t->n; i++)
		if (t->p[i]->n || t == scene_open)
			for (k = 0; k < t->p[i]->nl; k++)
				b->text(t, i, k, x, y + t->p[i]->l[k].y);
}

static int root(long long v)
{
	unsigned r = 0, bit;

	for (bit = 1u << 30; bit; bit >>= 1)
		if ((long long)(r | bit) * (r | bit) <= v)
			r |= bit;
	return r;
}

/* an arrow's head at x1, y1; the line then ends inside it */
static void head(int x0, int y0, int *x1, int *y1, int wide, int rgb, const struct brush *b)
{
	struct fill f = { FL_PLAIN, 0, 0, rgb, rgb, NULL, 0 };
	int dx = *x1 - x0, dy = *y1 - y0;
	int len = root((long long)dx * dx + (long long)dy * dy), l, w, bx, by;

	l = 4 * wide > 9 * PT ? 4 * wide : 9 * PT;
	w = l * 2 / 5;
	if (len < PT / 4)
		return;
	if (l > len)
		l = len;
	bx = *x1 - (int)((long long)dx * l / len);
	by = *y1 - (int)((long long)dy * l / len);
	o.n = 3;
	o.pieces = 1;
	o.from[0] = 0;
	o.from[1] = 3;
	o.closed[0] = 1;
	o.x[0] = *x1;
	o.y[0] = *y1;
	o.x[1] = bx - (int)((long long)dy * w / len);
	o.y[1] = by + (int)((long long)dx * w / len);
	o.x[2] = bx + (int)((long long)dy * w / len);
	o.y[2] = by - (int)((long long)dx * w / len);
	b->fill(&o, &f, bx, by, l, l);
	*x1 -= (int)((long long)dx * (l * 3 / 4) / len);
	*y1 -= (int)((long long)dy * (l * 3 / 4) / len);
}

/* the line around it, or along it: then there may be arrows at its ends */
static void edge(const struct shape *s, const struct brush *b)
{
	int wide = s->wide * TWIP, n = o.n, x[4], y[4], k;

	if (!(s->arrow[0] || s->arrow[1]) || o.pieces != 1 || o.closed[0] || n < 2) {
		b->stroke(&o, wide, s->dash, s->line);
		return;
	}
	for (k = 0; k < 4; k++) {	/* the first two points and the last two */
		static const uchar back[4] = { 0, 0, 2, 1 };
		int i = k < 2 ? k : n - back[k];

		x[k] = o.x[i];
		y[k] = o.y[i];
	}
	b->stroke(&o, wide, s->dash, s->line);
	if (s->arrow[0])
		head(x[1], y[1], &x[0], &y[0], wide, s->line, b);
	if (s->arrow[1])
		head(x[2], y[2], &x[3], &y[3], wide, s->line, b);
}

static void draw_table(struct shape *s, int number, const struct brush *b)
{
	struct grid *g = s->grid;
	int r, c, x, y, w, h, pass;

	s->h = grid_fit(g, number);
	for (pass = 0; pass < 3; pass++)
		for (r = 0; r < g->rows; r++)
			for (c = 0; c < g->cols; c++) {
				struct gcell *q = &GCELL(g, r, c);

				if (!q->cs)
					continue;
				if (pass == 2) {
					cell_text(s, r, c, &x, &y);
					lines(&q->t, x, y, b);
					continue;
				}
				cell_box(s, r, c, &x, &y, &w, &h);
				x *= TWIP;
				y *= TWIP;
				w *= TWIP;
				h *= TWIP;
				if (!pass && q->back != NO_COLOUR) {
					struct fill f = { FL_PLAIN, 0, 0, q->back, q->back, NULL, 0 };

					rect(x, y, w, h);
					b->fill(&o, &f, x, y, w, h);
				} else if (pass && g->line != NO_COLOUR) {
					rule(x, y, x + w, y, PT / 2, 0, g->line, b);
					if (!g->rows_only)
						rule(x, y, x, y + h, PT / 2, 0, g->line, b);
					if (r + q->rs >= g->rows)
						rule(x, y + h, x + w, y + h, PT / 2, 0, g->line, b);
					if (c + q->cs >= g->cols && !g->rows_only)
						rule(x + w, y, x + w, y + h, PT / 2, 0, g->line, b);
				}
			}
}

void scene_shape(struct shape *s, int number, const struct brush *b)
{
	int x = s->x * TWIP, y = s->y * TWIP, w = s->w * TWIP, h = s->h * TWIP;

	switch (s->kind) {
	case SH_LINE: {
		int x0, y0, x1, y1, wide = s->wide * TWIP;

		if (s->line == NO_COLOUR)
			break;
		line_ends(s, &x0, &y0, &x1, &y1);
		x0 *= TWIP;
		y0 *= TWIP;
		x1 *= TWIP;
		y1 *= TWIP;
		if (s->arrow[1])
			head(x0, y0, &x1, &y1, wide, s->line, b);
		if (s->arrow[0])
			head(x1, y1, &x0, &y0, wide, s->line, b);
		rule(x0, y0, x1, y1, wide, s->dash, s->line, b);
		break;
	}
	case SH_PICT:
		if (s->turn)
			b->turn(s->turn, x, y, w, h);
		b->pict(s->pict, x, y, w, h, s->cut, s->fliph, s->flipv);
		if (s->turn)
			b->turn(0, x, y, w, h);
		if (s->line != NO_COLOUR) {
			rect(0, 0, w, h);
			place(s);
			b->stroke(&o, s->wide * TWIP, s->dash, s->line);
		}
		break;
	case SH_TABLE:
		draw_table(s, number, b);
		break;
	default:
		/* what nobody has written into is only there while it is edited */
		if (s->role >= R_TITLE && s->role <= R_BODY && !b->hint && &s->t != scene_open &&
		    s->t.n < 2 && (!s->t.n || !s->t.p[0]->n))
			break;
		if (s->fill.kind != FL_NONE || s->line != NO_COLOUR) {
			geo_outline(s, w, h, &o);
			place(s);
			if (s->fill.kind != FL_NONE)
				b->fill(&o, &s->fill, x, y, w, h);
			if (s->line != NO_COLOUR)
				edge(s, b);
		}
		if (!s->t.n)
			break;
		if (b->hint && s->role >= R_TITLE && s->role <= R_BODY && &s->t != scene_open &&
		    s->t.n == 1 && !s->t.p[0]->n) {
			b->hint(s, x, y, w, h);
			break;
		}
		if (s->t.n == 1 && !s->t.p[0]->n && &s->t != scene_open)
			break;
		text_place(s, number, &x, &y);
		if (s->turn)
			b->turn(s->turn, s->x * TWIP, s->y * TWIP, w, h);
		lay_scale = s->scale;
		lines(&s->t, x, y, b);
		lay_scale = 100;
		if (s->turn)
			b->turn(0, x, y, w, h);
	}
}

void scene_ground(const struct fill *f, const struct brush *b)
{
	static const struct fill white = { FL_PLAIN, 0, 0, 0xFFFFFF, 0xFFFFFF, NULL, 0 };
	int w = deck.w * TWIP, h = deck.h * TWIP;

	if (f->kind == FL_PICT || f->kind == FL_NONE || f->kind == FL_AS_MASTER) {
		rect(0, 0, w, h);
		b->fill(&o, &white, 0, 0, w, h);
	}
	if (f->kind != FL_NONE && f->kind != FL_AS_MASTER) {
		rect(0, 0, w, h);
		b->fill(&o, f, 0, 0, w, h);
	}
}

void scene_slide(int i, const struct brush *b)
{
	const struct slide *s = deck.s[i];
	const struct master *m = deck.m[s->master];
	int k;

	scene_ground(s->back.kind == FL_AS_MASTER ? &m->back : &s->back, b);
	for (k = 0; k < m->n && !s->bare; k++)
		scene_shape(m->s[k], i + 1, b);
	for (k = 0; k < s->n; k++)
		scene_shape(s->s[k], i + 1, b);
}
