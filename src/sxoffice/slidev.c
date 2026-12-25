/*
 * slidev.c - the slide on the screen. It is put together in memory (surf.c),
 * and the screen gets the pixels that differ from what it shows: so nothing
 * flickers, and nobody has to tell what changed. slide_refresh() finds out
 * itself which shapes look different from the last time (each has a sum over
 * all that decides how it looks) and puts only their places together again.
 *
 * What lies over the slide, such as the frame of what is selected, its handles
 * and the caret, is drawn into the same pixels, which are remembered (over[])
 * and put back before the slide is touched.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "slide.h"

struct ui *view;
struct pos caret, mark;
int caret_end;
int view_zoom, view_scale, view_paper;
int sl;

#define EDGE	4			/* the least room around the slide */

static struct surf *pic;		/* the slide as it is to be */
static uchar *shown;			/* and as the screen has it */
static int ex, ey;			/* its place in the canvas */
static int whole;			/* all of it is new */

/* ---------- places ---------- */

int slide_wide(void)
{
	return pic ? pic->w : 1;
}

int slide_high(void)
{
	return pic ? pic->h : 1;
}

static int scaled(int v, int to, int from)
{
	long long a = (long long)v * to * 2 + (v < 0 ? -from : from);

	return (int)(a / (2 * from));
}

int to_x(int x)
{
	return scaled(x - ex, deck.w, slide_wide());
}

int to_y(int y)
{
	return scaled(y - ey, deck.w, slide_wide());
}

int from_x(int x)
{
	return ex + scaled(x, slide_wide(), deck.w);
}

int from_y(int y)
{
	return ey + scaled(y, slide_wide(), deck.w);
}

/* ---------- to the screen ---------- */

#define TW	32
#define TH	16
static uchar *tiles;			/* 1: something was drawn into it */
static int tx, ty;			/* how many across and down */

static void touch(int x0, int y0, int x1, int y1)
{
	int x, y;

	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > pic->w) x1 = pic->w;
	if (y1 > pic->h) y1 = pic->h;
	if (x0 >= x1 || y0 >= y1)
		return;
	for (y = y0 / TH; y <= (y1 - 1) / TH; y++)
		for (x = x0 / TW; x <= (x1 - 1) / TW; x++)
			tiles[y * tx + x] = 1;
}

/* a part of the slide, in its pixels */
static void send(int x, int y, int w, int h)
{
	static uchar out[16384];
	int r, rows = (int)sizeof(out) / w, n;

	for (; h > 0; h -= n, y += n) {
		n = h > rows ? rows : h;
		for (r = 0; r < n; r++)
			memcpy(out + r * w, shown + (long)(y + r) * pic->w + x, w);
		ui_pixels(view, ex + x, ey + y, w, n, out);
	}
}

/* what differs between x0 and x1 in the rows from y0 to y1 */
static void compare(int x0, int y0, int x1, int y1)
{
	int a = x1, b = x0, top = -1, last = 0, x, y;

	for (y = y0; y < y1; y++) {
		const uchar *p = pic->p + (long)y * pic->w, *q = shown + (long)y * pic->w;
		int l = x0, r = x1;

		while (l + 4 <= x1 && *(const u32any *)(p + l) == *(const u32any *)(q + l))
			l += 4;
		while (l < x1 && p[l] == q[l])
			l++;
		if (l == x1)
			continue;
		while (p[r - 1] == q[r - 1])
			r--;
		if (top < 0)
			top = y;
		last = y;
		if (l < a) a = l;
		if (r > b) b = r;
	}
	if (top < 0)
		return;
	x = a & ~7;				/* whole bytes of the screen */
	b = (b + 7) & ~7;
	if (b > pic->w)
		b = pic->w;
	for (y = top; y <= last; y++)
		memcpy(shown + (long)y * pic->w + x, pic->p + (long)y * pic->w + x, b - x);
	send(x, top, b - x, last + 1 - top);
}

static void flush(void)
{
	int x, y, n;

	for (y = 0; y < ty; y++)
		for (x = 0; x < tx; x += n) {
			uchar *t = tiles + y * tx + x;

			for (n = 1; *t && x + n < tx && n < 8 && t[n]; n++)
				;
			if (!*t)
				continue;
			memset(t, 0, n);
			compare(x * TW, y * TH, (x + n) * TW > pic->w ? pic->w : (x + n) * TW,
				(y + 1) * TH > pic->h ? pic->h : (y + 1) * TH);
		}
}

/* ---------- what lies over the slide ---------- */

static struct { int at; uchar was; } *over;
static int nover, over_cap;
struct ghost ghosts[MAXGHOSTS];
int nghosts;
static int beam = 1, beats;		/* the caret is seen now */

static void dot(int x, int y, int colour)
{
	int at;

	if (x < 0 || y < 0 || x >= pic->w || y >= pic->h)
		return;
	at = y * pic->w + x;
	GROW(over, nover, over_cap);
	over[nover].at = at;
	over[nover++].was = pic->p[at];
	pic->p[at] = colour < 0 ? pic->p[at] ^ 15 : colour;
	tiles[y / TH * tx + x / TW] = 1;
}

static void over_off(void)
{
	while (nover > 0) {
		int at = over[--nover].at;

		pic->p[at] = over[nover].was;
		tiles[at / pic->w / TH * tx + at % pic->w / TW] = 1;
	}
}

enum { L_SOLID, L_DOTS, L_GHOST };

/* a line in pixels of the slide */
static void line(int x0, int y0, int x1, int y1, int kind)
{
	int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
	int e = dx + dy, e2, i;

	for (i = 0; i < 8000; i++) {
		if (kind == L_SOLID)
			dot(x0, y0, -1);
		else if (kind == L_DOTS)
			dot(x0, y0, i & 4 ? 15 : 8);
		else
			dot(x0, y0, i & 4 ? 15 : 0);
		if (x0 == x1 && y0 == y1)
			break;
		e2 = 2 * e;
		if (e2 >= dy) {
			e += dy;
			x0 += sx;
		}
		if (e2 <= dx) {
			e += dx;
			y0 += sy;
		}
	}
}

static void lines(const int *x, const int *y, int n, int kind)
{
	int i;

	for (i = 0; i < (n == 2 ? 1 : n); i++) {
		int k = (i + 1) % n;

		line(from_x(x[i]) - ex, from_y(y[i]) - ey, from_x(x[k]) - ex, from_y(y[k]) - ey, kind);
	}
}

static void corners(const struct shape *s, int x0, int y0, int w, int h, int *x, int *y)
{
	int k;

	for (k = 0; k < 4; k++) {
		x[k] = x0 + (k == 1 || k == 2 ? w : 0);
		y[k] = y0 + (k >= 2 ? h : 0);
		turn_point(s->turn, s->x + s->w / 2, s->y + s->h / 2, &x[k], &y[k]);
	}
}

int handle_at(const struct shape *s, int h, int *x, int *y)
{
	static const struct { signed char x, y; } side[8] = {
		{ 0, 0 }, { 1, 0 }, { 2, 0 }, { 2, 1 }, { 2, 2 }, { 1, 2 }, { 0, 2 }, { 0, 1 }
	};
	int w = slide_wide(), hi = slide_high(), a, b;

	if (s->kind == SH_LINE) {
		int x0, y0, x1, y1;

		if (h != H_NW && h != H_SE)
			return 0;
		line_ends(s, &x0, &y0, &x1, &y1);
		a = h == H_NW ? x0 : x1;
		b = h == H_NW ? y0 : y1;
	} else if (h == H_TURN) {
		if (s->kind == SH_TABLE)
			return 0;
		a = s->x + s->w / 2;
		b = s->y - scaled(TURN_AT, deck.w, w);
		if (!s->turn && from_y(b) < ey + HANDLE)	/* no room above it */
			b = s->y + s->h + scaled(TURN_AT, deck.w, w);
		turn_point(s->turn, s->x + s->w / 2, s->y + s->h / 2, &a, &b);
	} else {
		/* the ones in the middle only where there is room */
		if ((h == H_N || h == H_S) && from_x(s->w) - ex < 5 * HANDLE)
			return 0;
		if ((h == H_E || h == H_W) && from_y(s->h) - ey < 5 * HANDLE)
			return 0;
		a = s->x + s->w * side[h].x / 2;
		b = s->y + s->h * side[h].y / 2;
		turn_point(s->turn, s->x + s->w / 2, s->y + s->h / 2, &a, &b);
	}
	/* what is outside of the slide could not be reached */
	a = from_x(a) - ex;
	b = from_y(b) - ey;
	*x = ex + (a < HANDLE ? HANDLE : a >= w - HANDLE ? w - 1 - HANDLE : a);
	*y = ey + (b < HANDLE ? HANDLE : b >= hi - HANDLE ? hi - 1 - HANDLE : b);
	return 1;
}

static void handles(const struct shape *s)
{
	int h, x, y, i, k;

	for (h = 0; h < NHANDLES; h++) {
		if (!handle_at(s, h, &x, &y))
			continue;
		x -= ex;
		y -= ey;
		for (k = -HANDLE + 1; k < HANDLE; k++)
			for (i = -HANDLE + 1; i < HANDLE; i++) {
				int far = abs(i) > abs(k) ? abs(i) : abs(k);

				if (h == H_TURN && abs(i) + abs(k) > HANDLE + 1)
					continue;
				if (h == H_TURN)
					far = abs(i) + abs(k) == HANDLE + 1 ? HANDLE - 1 : far;
				dot(x + i, y + k, far == HANDLE - 1 ? 0 : h == H_TURN ? 10 : 15);
			}
	}
}

static void over_on(void)
{
	int k, x[4], y[4], n = 0, r, c, open = text_shape();
	struct slide *s = SL;

	if (open >= 0) {
		struct shape *q = s->s[open];

		corners(q, q->x, q->y, q->w, q->h, x, y);
		lines(x, y, 4, L_DOTS);
		if (text_cell(&r, &c)) {
			int cx, cy, w, h;

			cell_box(q, r, c, &cx, &cy, &w, &h);
			corners(q, cx, cy, w, h, x, y);
			lines(x, y, 4, L_GHOST);
		}
	}
	for (k = 0; k < s->n && npicks; k++) {
		struct shape *q = s->s[k];

		if (k == open || !is_picked(q->id))
			continue;
		n++;
		if (q->kind == SH_LINE) {
			line_ends(q, &x[0], &y[0], &x[1], &y[1]);
			lines(x, y, 2, L_GHOST);
		} else {
			corners(q, q->x, q->y, q->w, q->h, x, y);
			lines(x, y, 4, L_GHOST);
		}
	}
	k = open >= 0 ? open : n == 1 ? pick_one() : -1;
	if (k >= 0 && !nghosts)
		handles(s->s[k]);
	for (k = 0; k < nghosts; k++)
		lines(ghosts[k].x, ghosts[k].y, ghosts[k].n, L_GHOST);
	if (beam && open >= 0 && text_beam(&x[0], &y[0], &x[1], &y[1])) {
		x[0] -= ex;
		x[1] -= ex;
		y[0] -= ey;
		y[1] -= ey;
		line(x[0], y[0], x[1], y[1], L_SOLID);
		if (abs(y[1] - y[0]) + abs(x[1] - x[0]) > 26) {	/* big letters */
			int up = abs(y[1] - y[0]) > abs(x[1] - x[0]);

			line(x[0] + up, y[0] + !up, x[1] + up, y[1] + !up, L_SOLID);
		}
	}
}

#ifdef MONKEY				/* tests/sxoffice compares pictures */
#define REST	0
#else
#define REST	40
#endif

static void blink(struct ui *w)
{
	(void)w;
	if (!pic || !text_on()) {
		ui_stop(blink, view);
		beam = 1;
		return;
	}
	if (++beats > REST && beam) {		/* nobody is there */
		ui_stop(blink, view);
		return;
	}
	beam = !beam;
	surf_use(pic);
	over_off();
	over_on();
	flush();
}

/* ---------- what looks different ---------- */

struct rect {
	int x0, y0, x1, y1;		/* pixels of the slide */
};
struct item {				/* a shape as it was drawn last */
	unsigned sum, base;		/* base: without its text */
	int open;
	struct rect at;
	struct shape *s;
};
static struct item *items, *before;
static int nitems, nbefore, items_cap, before_cap;
struct row {				/* a line of the text that is open */
	unsigned sum;
	int y0, y1;
};
static struct row *rows, *rows_before;
static int nrows, nrows_before, rows_cap, rows_before_cap;
static unsigned ground;			/* the slide's own look */

static unsigned sum;

static inline void add(unsigned v)
{
	sum = ((sum << 5 | sum >> 27) ^ v) + 0x9E3779B9u;
}

static void add_fill(const struct fill *f)
{
	add(f->kind | f->round << 8 | f->clear << 16);
	if (f->kind == FL_NONE)
		return;
	add(f->angle);
	add(f->a);
	add(f->b);
	add((unsigned)(size_t)f->pict);
}

static void add_letters(const struct para *p, int from, int to)
{
	const u16 *s = p->s + from, *e = p->s + to;
	int k, at = 0;

	add(p->par);
	add(p->count);
	for (; s + 1 < e; s += 2)
		add(s[0] | (unsigned)s[1] << 16);
	if (s < e)
		add(*s);
	for (k = 0; k < p->nr; at += p->r[k++].n)
		if (at < to || !p->n) {
			add(at + p->r[k].n > from ? p->r[k].look : -1);
			add(at > from ? at : from);
		}
}

static void add_story(const struct story *t)
{
	int i;

	add(t->n);
	for (i = 0; i < t->n; i++) {
		add(t->p[i]->n);
		add_letters(t->p[i], 0, t->p[i]->n);
	}
}

static void put_in(struct rect *r, int x, int y)
{
	if (x < r->x0) r->x0 = x;
	if (y < r->y0) r->y0 = y;
	if (x > r->x1) r->x1 = x;
	if (y > r->y1) r->y1 = y;
}

/* a box, in PT, turned as the shape is */
static void box_in(struct rect *r, const struct shape *s, int x0, int y0, int x1, int y1)
{
	int k;

	for (k = 0; k < 4; k++) {
		int x = k & 1 ? x1 : x0, y = k & 2 ? y1 : y0;

		turn_point(s->turn, (s->x + s->w / 2) * TWIP, (s->y + s->h / 2) * TWIP, &x, &y);
		put_in(r, px(x), px(y));
	}
}

/* where the text of a box stands: it may be more than fits */
static void text_in(struct rect *r, struct shape *s, int number)
{
	const struct story *t = &s->t;
	const struct para *p;
	int x, y, i, k, x0 = 0, x1;

	text_place(s, number, &x, &y);
	x1 = s->nowrap ? 0 : t->p[0]->colw;
	if (s->nowrap)
		x0 = 1 << 30;
	for (i = 0; i < t->n; i++) {
		p = t->p[i];
		k = (pars[p->par].left + pars[p->par].first) * TWIP;
		if (k < x0)
			x0 = k;
		for (k = 0; k < p->nl && s->nowrap; k++) {
			if (p->l[k].x < x0)
				x0 = p->l[k].x;
			if (p->l[k].x + p->l[k].w * 6 / 5 > x1)
				x1 = p->l[k].x + p->l[k].w * 6 / 5;
		}
	}
	p = t->p[t->n - 1];
	box_in(r, s, x + x0 - 6 * PT, y - 6 * PT, x + x1 + 6 * PT,
	       y + p->l[p->nl - 1].y + p->l[p->nl - 1].h + 6 * PT);
}

static void look_at_shape(struct shape *s, int number)
{
	struct item *o;
	int k, pad;

	GROW(items, nitems, items_cap);
	o = &items[nitems++];
	o->s = s;
	o->open = 0;
	o->at = (struct rect){ 1 << 28, 1 << 28, -(1 << 28), -(1 << 28) };
	if (s->kind == SH_TABLE)
		s->h = grid_fit(s->grid, number);
	else if (s->kind == SH_BOX && s->t.n)
		text_fit(s, number);
	sum = 1;
	add(s->kind | s->geo << 8 | s->role << 16 | s->fliph << 24 | s->flipv << 25);
	add(s->x);
	add(s->y);
	add(s->w);
	add(s->h);
	add(s->turn);
	add(s->adj);
	add_fill(&s->fill);
	add(s->line);
	add(s->wide);
	add(s->dash | s->arrow[0] << 8 | s->arrow[1] << 16);
	add(s->valign | s->nowrap << 8 | s->scale << 16);
	add((unsigned short)s->in[0] | s->in[1] << 16);
	add((unsigned short)s->in[2] | s->in[3] << 16);
	for (k = 0; k < 4; k++)
		add(s->cut[k]);
	add((unsigned)(size_t)s->pict);
	add((unsigned)(size_t)s->path);
	if (s->path)
		add(s->path->n);
	o->base = sum;
	pad = 2 * TWIP * (s->wide + (s->arrow[0] || s->arrow[1] ? s->wide * 2 + 120 : 0)) + 2 * PT;
	box_in(&o->at, s, s->x * TWIP - pad, s->y * TWIP - pad, (s->x + s->w) * TWIP + pad,
	       (s->y + s->h) * TWIP + pad);
	if (s->kind == SH_TABLE) {
		const struct grid *g = s->grid;

		add(g->line);
		add(g->rows_only);
		for (k = 0; k < g->cols; k++)
			add(g->width[k]);
		for (k = 0; k < g->rows; k++)
			add(g->height[k]);
		for (k = 0; k < g->rows * g->cols; k++) {
			const struct gcell *q = &g->cell[k];

			add(q->back);
			add(q->cs | q->rs << 8 | q->valign << 16);
			if (q->cs)
				add_story(&q->t);
			if (&q->t == surf_sel) {
				add(surf_a.p << 16 | surf_a.i);
				add(surf_b.p << 16 | surf_b.i);
			}
			if (&q->t == scene_open)
				add(1);
		}
		o->sum = sum;
	} else if (s->t.n) {
		add_story(&s->t);
		add(number);			/* of the slide: a page number */
		o->sum = sum;
		if (&s->t == scene_open) {
			struct rect r = { 1 << 28, 1 << 28, -(1 << 28), -(1 << 28) };
			int x, y, i;

			o->open = 1;
			text_in(&r, s, number);
			text_place(s, number, &x, &y);
			for (i = nrows = 0; i < s->t.n; i++) {
				const struct para *p = s->t.p[i];

				for (k = 0; k < p->nl; k++) {
					const struct line *l = &p->l[k];
					int n = line_len(p, k), a = 0, b = 0, high;
					struct row *w;

					GROW(rows, nrows, rows_cap);
					w = &rows[nrows++];
					sum = 1;
					add_letters(p, l->from, l->from + n);
					add(l->x);
					add(l->w);
					add(l->gaps);
					add(k == 0);
					add(k == p->nl - 1);
					if (pos_cmp(surf_a, surf_b) && i >= surf_a.p && i <= surf_b.p) {
						a = i == surf_a.p ? surf_a.i : 0;
						b = i == surf_b.p ? surf_b.i : p->n + 1;
						if (a < l->from)
							a = l->from;
						if (b > l->from + n + 1)
							b = l->from + n + 1;
						if (b < a)
							a = b = 0;
					}
					add(a);
					add(b);
					w->sum = sum;
					high = px(l->h) / 4 + 2;
					w->y0 = px(y + l->y) - high;
					w->y1 = px(y + l->y + l->h) + high;
				}
			}
			put_in(&o->at, r.x0, r.y0);
			put_in(&o->at, r.x1, r.y1);
		} else {
			text_in(&o->at, s, number);
		}
	} else {
		o->sum = sum;
	}
	o->at.x0 -= 2;
	o->at.y0 -= 2;
	o->at.x1 += 3;
	o->at.y1 += 3;
}

/* ---------- putting it together ---------- */

#define NRECTS	6
static struct rect dirty[NRECTS];
static int ndirty;

static int meet(const struct rect *a, const struct rect *b)
{
	return a->x0 < b->x1 && b->x0 < a->x1 && a->y0 < b->y1 && b->y0 < a->y1;
}

static void spoil(struct rect r)
{
	int i;

	if (r.x0 < 0) r.x0 = 0;
	if (r.y0 < 0) r.y0 = 0;
	if (r.x1 > pic->w) r.x1 = pic->w;
	if (r.y1 > pic->h) r.y1 = pic->h;
	if (r.x0 >= r.x1 || r.y0 >= r.y1)
		return;
	for (i = 0; i < ndirty; i++)
		if (meet(&dirty[i], &r) || ndirty == NRECTS) {
			struct rect o = dirty[i];

			dirty[i] = dirty[--ndirty];
			put_in(&o, r.x0, r.y0);
			put_in(&o, r.x1, r.y1);
			spoil(o);		/* it may meet another one now */
			return;
		}
	dirty[ndirty++] = r;
}

static void find_changes(void)
{
	int a = 0, b = 0, i;

	/* the same ones at the beginning and at the end */
	while (a < nitems && a < nbefore && items[a].sum == before[a].sum &&
	       !items[a].open && !before[a].open)
		a++;
	while (b < nitems - a && b < nbefore - a &&
	       items[nitems - 1 - b].sum == before[nbefore - 1 - b].sum &&
	       !items[nitems - 1 - b].open && !before[nbefore - 1 - b].open)
		b++;
	/* the text that is typed into: only the lines that changed */
	if (nitems - a - b == 1 && nbefore - a - b == 1 && items[a].open && before[a].open &&
	    items[a].base == before[a].base && !items[a].s->turn) {
		struct rect r = items[a].at;

		put_in(&r, before[a].at.x0, before[a].at.y0);
		put_in(&r, before[a].at.x1, before[a].at.y1);
		for (i = 0; i < nrows || i < nrows_before; i++) {
			struct rect q = r;

			if (i < nrows && i < nrows_before && rows[i].sum == rows_before[i].sum &&
			    rows[i].y0 == rows_before[i].y0 && rows[i].y1 == rows_before[i].y1)
				continue;
			q.y0 = 1 << 28;
			q.y1 = 0;
			if (i < nrows) {
				q.y0 = rows[i].y0;
				q.y1 = rows[i].y1;
			}
			if (i < nrows_before) {
				if (rows_before[i].y0 < q.y0) q.y0 = rows_before[i].y0;
				if (rows_before[i].y1 > q.y1) q.y1 = rows_before[i].y1;
			}
			spoil(q);
		}
		return;
	}
	for (i = a; i < nitems - b; i++)
		spoil(items[i].at);
	for (i = a; i < nbefore - b; i++)
		spoil(before[i].at);
}

static void compose(const struct rect *r)
{
	const struct slide *s = SL;
	int i;

	pic->x0 = r->x0;
	pic->y0 = r->y0;
	pic->x1 = r->x1;
	pic->y1 = r->y1;
	scene_ground(s->back.kind == FL_AS_MASTER ? &deck.m[s->master]->back : &s->back, &surf_hints);
	for (i = 0; i < nitems; i++)
		if (meet(&items[i].at, r))
			scene_shape(items[i].s, sl + 1, &surf_hints);
	pic->x0 = pic->y0 = 0;
	pic->x1 = pic->w;
	pic->y1 = pic->h;
	touch(r->x0, r->y0, r->x1, r->y1);
}

void slide_refresh(void)
{
	struct slide *s;
	const struct master *m;
	struct item *t = before;
	struct row *w = rows_before;
	unsigned old = ground;
	int k = before_cap, i;

	if (!pic || sl >= deck.n)
		return;
	s = SL;
	m = deck.m[s->master];
	before = items;
	before_cap = items_cap;
	nbefore = nitems;
	items = t;
	items_cap = k;
	nitems = 0;
	k = rows_before_cap;
	rows_before = rows;
	rows_before_cap = rows_cap;
	nrows_before = nrows;
	rows = w;
	rows_cap = k;
	nrows = 0;

	surf_use(pic);
	scene_open = surf_sel = text_story();
	surf_a = surf_b = POS(0, 0);
	if (scene_open)
		selected(&surf_a, &surf_b);
	sum = 1;
	add_fill(s->back.kind == FL_AS_MASTER ? &m->back : &s->back);
	ground = sum;
	for (k = 0; k < m->n && !s->bare; k++)
		look_at_shape(m->s[k], sl + 1);
	for (k = 0; k < s->n; k++)
		look_at_shape(s->s[k], sl + 1);
	over_off();
	ndirty = 0;
	if (whole || ground != old)
		spoil((struct rect){ 0, 0, pic->w, pic->h });
	else
		find_changes();
	for (i = 0; i < ndirty; i++)
		compose(&dirty[i]);
	beam = 1;
	beats = 0;
	if (text_on())
		ui_every(530, blink, view);
	over_on();
	if (whole) {
		whole = 0;
		memset(tiles, 0, tx * ty);
		memcpy(shown, pic->p, (size_t)pic->w * pic->h);
		ui_redraw(view);
	} else {
		flush();
	}
	pix_trim();
}

/* ---------- the canvas ---------- */

static void draw(struct ui *c, int x, int y, int w, int h)
{
	int x1 = x + w, y1 = y + h, r = ex, b = ey;

	if (!pic || sl >= deck.n) {
		ui_fill(c, UI_GREY, x, y, w, h);
		return;
	}
#ifdef MONKEY				/* what came bit by bit must be what all of it is */
	{
		static int again;

		again = !again && w >= ui_width_of(c) - 20 && h >= ui_height_of(c) - 20;
		whole |= again;
	}
#endif
	if (whole)
		slide_refresh();
	r += pic->w;
	b += pic->h;
	/* around it, with a line at its edge */
	if (y < ey - 1)
		ui_fill(c, UI_GREY, x, y, w, ey - 1 - y);
	if (y1 > b + 1)
		ui_fill(c, UI_GREY, x, b + 1, w, y1 - b - 1);
	if (x < ex - 1)
		ui_fill(c, UI_GREY, x, ey - 1, ex - 1 - x, b + 2 - ey);
	if (x1 > r + 1)
		ui_fill(c, UI_GREY, r + 1, ey - 1, x1 - r - 1, b + 2 - ey);
	ui_frame(c, UI_BLACK, ex - 1, ey - 1, pic->w + 2, pic->h + 2);
	if (x < ex) x = ex;
	if (y < ey) y = ey;
	if (x1 > r) x1 = r;
	if (y1 > b) y1 = b;
	if (x < x1 && y < y1)
		send(x - ex, y - ey, x1 - x, y1 - y);
}

/* how big it is, and where it stands */
static void sizes(void)
{
	int cw = ui_width_of(view), ch = ui_height_of(view), w, h;

	if (!deck.n)
		return;
	if (!view_zoom) {
		w = cw - 2 * EDGE;
		h = scaled(w, deck.h, deck.w);
		if (h > ch - 2 * EDGE) {
			h = ch - 2 * EDGE;
			w = scaled(h, deck.w, deck.h);
		}
	} else {
		w = scaled(deck.w, view_zoom, 1500);
		h = scaled(w, deck.h, deck.w);
	}
	while ((long)w * h > 1600000) {
		w = w * 9 / 10;
		h = h * 9 / 10;
	}
	if (w < 32)
		w = 32;
	h = scaled(w, deck.h, deck.w);
	if (h < 8)
		h = 8;
	view_scale = scaled(w, 1500, deck.w);
	if (!pic || pic->w != w || pic->h != h) {
		surf_free(pic);
		free(shown);
		free(tiles);
		pic = surf_new(w, h);
		shown = xalloc((size_t)w * h);
		tx = (w + TW - 1) / TW;
		ty = (h + TH - 1) / TH;
		tiles = xalloc(tx * ty);
		nover = 0;
		whole = 1;
	}
	if (view_zoom)
		ui_extent(view, w + 2 * EDGE, h + 2 * EDGE);
	else
		ui_extent(view, 0, 0);
	if (view_zoom) {
		cw -= 4;
		ch -= 4;
	}
	ex = (cw - w) / 2;
	ey = (ch - h) / 2;
	if (ex < EDGE)
		ex = EDGE;
	if (ey < EDGE)
		ey = EDGE;
}

static void resized(struct ui *w)
{
	(void)w;
	sizes();
}

void slide_make(struct ui *in)
{
	view = ui_canvas(in, 200, 100, draw);
	ui_on_resize(view, resized);
}

void slide_new_view(void)
{
	if (pic)
		over_off();
	whole = 1;
	nitems = nrows = 0;
	sizes();
	slide_refresh();
	ui_redraw(view);
}

void slide_see(int x0, int y0, int x1, int y1)
{
	int sx = ui_scroll_x(view), sy = ui_scroll_y(view);
	int wide = ui_width_of(view) - 20, high = ui_height_of(view) - 20;

	if (!view_zoom)
		return;
	x0 = from_x(x0);
	y0 = from_y(y0);
	x1 = from_x(x1);
	y1 = from_y(y1);
	if (x1 > sx + wide - 8)
		sx = x1 - wide + 40;
	if (x0 < sx + 8)
		sx = x0 - 40;
	if (y1 > sy + high - 8)
		sy = y1 - high + 24;
	if (y0 < sy + 8)
		sy = y0 - 24;
	if (sx < 0) sx = 0;
	if (sy < 0) sy = 0;
	ui_scroll_to(view, sx, sy);
}

void set_zoom(int percent)
{
	int cx = to_x(ui_scroll_x(view) + ui_width_of(view) / 2);
	int cy = to_y(ui_scroll_y(view) + ui_height_of(view) / 2);

	view_zoom = percent;
	ui_set_setting_int("zoom", percent);
	slide_new_view();
	if (view_zoom)				/* the middle stays there */
		ui_scroll_to(view, from_x(cx) - ui_width_of(view) / 2,
			     from_y(cy) - ui_height_of(view) / 2);
}

void zoom_step(int d)
{
	static const short z[] = { 25, 33, 50, 67, 85, 100, 125 };
	int i;

	if (d > 0) {
		for (i = 0; i < 6 && z[i] <= view_scale + 2; i++)
			;
	} else {
		for (i = 6; i > 0 && z[i] >= view_scale - 2; i--)
			;
	}
	set_zoom(z[i]);
}
