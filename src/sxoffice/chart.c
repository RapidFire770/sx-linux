/*
 * chart.c - drawing charts: columns, bars, lines, areas, pies, and points
 * by x and y (chart.h). The numbers are the cells' ones, read anew each time.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "book.h"
#include "chart.h"

#define MOSTP	2000			/* points of a series */

static const struct pen *pen;
static const struct chart *ch;
static struct sheet *ds;		/* where the numbers are */
static int ns, np;			/* series, points */
static double *val, *xs;		/* [series * np + point]; NAN: empty */
static struct area cats;		/* the names below them */
static int has_cats;
static int vfmt;			/* how the numbers look */
static double lo, hi, step;		/* the axis */

#define SMALL	17			/* half points */
#define V(s, i)	val[(s) * np + (i)]

/* ---------- the numbers ---------- */

static double number_at(const struct area *a, int i)
{
	const struct cell *c = a->r0 == a->r1 ? cell_at(ds, a->r0, a->c0 + i) :
		cell_at(ds, a->r0 + i, a->c0);
	double v;
	struct str *s;
	int err;

	return c && value_of(c, &v, &s, &err) == C_NUM ? v : NAN;
}

static int count(const struct area *a)
{
	int rows, cols, n;

	extent(ds, &rows, &cols);
	n = a->r0 == a->r1 ? (a->c1 < cols ? a->c1 : cols - 1) - a->c0 + 1 :
		(a->r1 < rows ? a->r1 : rows - 1) - a->r0 + 1;
	return n < 0 ? 0 : n > MOSTP ? MOSTP : n;
}

static int read_numbers(void)
{
	struct area a, name;
	int s, i;

	ds = ch->data_sheet >= 0 && ch->data_sheet < nids ? by_id[ch->data_sheet] : NULL;
	if (!ds)
		return 0;
	ns = chart_series(ch);
	if (ch->kind == CH_PIE && ns > 1)
		ns = 1;
	if (!ns)
		return 0;
	chart_one(ch, 0, &a, &name);
	np = count(&a);
	if (!np)
		return 0;
	val = xalloc(ns * np * sizeof(*val));
	xs = xalloc(np * sizeof(*xs));
	for (s = 0; s < ns; s++) {
		chart_one(ch, s, &a, &name);
		for (i = 0; i < np; i++)
			V(s, i) = number_at(&a, i);
	}
	has_cats = chart_names(ch, &cats);
	for (i = 0; i < np; i++) {
		xs[i] = has_cats ? number_at(&cats, i) : NAN;
		if (isnan(xs[i]))
			xs[i] = i + 1;
	}
	chart_one(ch, 0, &a, &name);
	vfmt = xfs[style_at(ds, a.r0, a.c0)].fmt;
	if (fmts[vfmt].kind >= K_DATE && fmts[vfmt].kind != K_SCI)
		vfmt = 0;
	return 1;
}

static u32 mix(u32 h, u32 v)
{
	h = (h ^ v) * 0x9E3779B1u;
	return h ^ h >> 15;
}

u32 chart_sum(const struct chart *c)
{
	u32 h = mix(c->kind | c->stacked << 4 | c->by_rows << 5 | c->head << 6 | c->side << 7 |
		    c->legend << 8, c->data_sheet), k[2];
	const char *t;
	const struct sheet *s = c->data_sheet >= 0 && c->data_sheet < nids ?
		by_id[c->data_sheet] : NULL;
	int i, j;

	h = mix(mix(h, c->data.r0), c->data.c0);
	h = mix(mix(h, c->data.r1), c->data.c1);
	for (t = c->title; t && *t; t++)
		h = h * 31 + (uchar)*t;
	for (i = c->data.c0; s && i <= c->data.c1 && i < s->ncol; i++)
		for (j = col_first(&s->col[i], c->data.r0); j < s->col[i].n &&
		     s->col[i].c[j].row <= c->data.r1; j++) {
			const struct cell *q = &s->col[i].c[j];
			double v = 0;
			struct str *p = NULL;
			int err = 0, type = value_of(q, &v, &p, &err);

			h = mix(h, q->row << 3 | type);
			if (type == C_STR) {
				for (t = p->s; *t; t++)
					h = h * 31 + (uchar)*t;
			} else if (type == C_NUM) {
				memcpy(k, &v, 8);
				h = mix(mix(h, k[0]), k[1]);
			}
		}
	return h;
}

/* ---------- the axis ---------- */

static double nice(double v)
{
	double p = pow(10, floor(log10(v))), m = v / p;

	return (m <= 1.0001 ? 1 : m <= 2.0001 ? 2 : m <= 5.0001 ? 5 : 10) * p;
}

/* from a to b, with about n steps between them */
static void scale(double a, double b, int n)
{
	if (!(a < b))
		b = a + (a ? fabs(a) : 1);
	step = nice((b - a) / (n < 1 ? 1 : n));
	lo = floor(a / step + 1e-9) * step;
	hi = ceil(b / step - 1e-9) * step;
	if (!(hi > lo) || !(step > 0) || (hi - lo) / step > 100) {
		lo = 0;
		hi = step = 1;
	}
}

/* no digits after the point for an axis that has only whole steps */
static void short_format(void)
{
	double s = fmts[vfmt].kind == K_PERCENT ? step * 100 : step;

	if (vfmt && fmt_places(vfmt) > 0 && fabs(s - floor(s + 0.5)) < 1e-9)
		vfmt = fmt_with(vfmt, 0);
}

static void value_range(double *a, double *b)
{
	int s, i, zero = ch->kind != CH_LINE && ch->kind != CH_XY;

	*a = 1e308;
	*b = -1e308;
	for (i = 0; i < np; i++) {
		double up = 0, down = 0;

		for (s = 0; s < ns; s++) {
			double v = V(s, i);

			if (isnan(v))
				continue;
			if (ch->stacked && ch->kind != CH_XY) {
				if (v > 0)
					up += v;
				else
					down += v;
				v = v > 0 ? up : down;
			}
			if (v < *a) *a = v;
			if (v > *b) *b = v;
		}
	}
	if (*a > *b) {
		*a = 0;
		*b = 1;
	}
	/* from 0, unless that would hide what a line is about */
	if (*a > 0 && (zero || ch->stacked || *a < *b * 0.7))
		*a = 0;
	if (*b < 0 && (zero || ch->stacked || *b > *a * 0.7))
		*b = 0;
}

/* ---------- letters ---------- */

static u16 text[400];

static int text_of(const char *s)
{
	int n = strlen(s);

	return u16_of(s, n > 399 ? 399 : n, text);
}

static int number_text(double v)
{
	char t[120];
	int colour, n;

	if (fabs(v) < step * 1e-6)
		v = 0;
	if (vfmt)
		n = fmt_num(vfmt, v, t, sizeof(t), &colour);
	else
		n = num_text(v, 6, t);
	t[n < 119 ? n : 119] = 0;
	return text_of(t);
}

static int cat_text(int i)
{
	char t[200] = "";

	if (!has_cats)
		snprintf(t, sizeof(t), "%d", i + 1);
	else
		cell_text(ds, cats.r0 == cats.r1 ? cats.r0 : cats.r0 + i,
			  cats.r0 == cats.r1 ? cats.c0 + i : cats.c0, t, sizeof(t));
	return text_of(t);
}

static int series_text(int s)
{
	struct area a, name;
	char t[200] = "";

	chart_one(ch, s, &a, &name);
	if (name.r0 >= 0)
		cell_text(ds, name.r0, name.c0, t, sizeof(t));
	if (!t[0])
		snprintf(t, sizeof(t), "Row %d", s + 1);
	return text_of(t);
}

/* where: -1 x is its left end, 0 its middle, 1 its right end. No wider than
 * most, or it is cut off */
static void print(int n, int x, int y, int where, int size, int bold, int most)
{
	int w = pen->wide(text, n, size, bold);

	if (w > most) {
		while (n > 1 && w > most - 100)
			w = pen->wide(text, --n, size, bold);
		text[n++] = '.';
		text[n++] = '.';
		w = pen->wide(text, n, size, bold);
	}
	pen->text(text, n, where < 0 ? x : where ? x - w : x - w / 2, y, size, bold, 0);
}

/* ---------- the parts ---------- */

static int px, py, pw, ph;		/* where the drawing itself is */

static int at_value(double v)
{
	double f = (v - lo) / (hi - lo);

	f = f < 0 ? 0 : f > 1 ? 1 : f;
	return ch->kind == CH_BAR ? px + (int)(f * pw + 0.5) : py + ph - (int)(f * ph + 0.5);
}

static void legend(int *w, int h, int top)
{
	int i, n = ch->kind == CH_PIE ? np : ns, most = 0, y, fit = (h - top - 150) / 230;

	if (n > fit)
		n = fit;
	for (i = 0; i < n; i++) {
		int k = pen->wide(text, ch->kind == CH_PIE ? cat_text(i) : series_text(i), SMALL, 0);

		if (k > most)
			most = k;
	}
	/* the drawing needs its room too */
	if (most > *w / 3)
		most = *w / 3;
	if (n < 1 || *w < 2200)
		return;
	*w -= most + 330;
	y = top + (h - top - n * 230) / 2;
	for (i = 0; i < n; i++, y += 230) {
		pen->box(*w + 60, y + 50, 120, 120, chart_colour(i));
		print(ch->kind == CH_PIE ? cat_text(i) : series_text(i), *w + 230, y + 175, -1,
		      SMALL, 0, most + 10);
	}
}

static void pie(int w, int h, int top)
{
	double sum = 0, at = -M_PI / 2;
	int i, k, cx = w / 2, cy = top + (h - top) / 2, r = (w < h - top ? w : h - top) / 2 - 330;
	int x[70], y[70];

	for (i = 0; i < np; i++)
		if (V(0, i) > 0)
			sum += V(0, i);
	if (!(sum > 0) || r < 100)
		return;
	for (i = 0; i < np; i++) {
		double part = V(0, i) > 0 ? V(0, i) / sum : 0, to = at + part * 2 * M_PI, mid;
		int n = (int)(part * 60) + 2;
		char t[16];

		if (part <= 0)
			continue;
		x[0] = cx;
		y[0] = cy;
		for (k = 0; k <= n; k++) {
			double a = at + (to - at) * k / n;

			x[k + 1] = cx + (int)lrint(r * cos(a));
			y[k + 1] = cy + (int)lrint(r * sin(a));
		}
		pen->shape(x, y, n + 2, chart_colour(i));
		mid = (at + to) / 2;
		at = to;
		if (part < 0.03)
			continue;
		snprintf(t, sizeof(t), "%.0f%%", part * 100);
		print(text_of(t), cx + (int)(cos(mid) * (r + 200)),
		      cy + (int)(sin(mid) * (r + 160)) + 60, 0, SMALL, 0, 1000);
	}
	/* white lines between the pieces */
	for (i = 0, at = -M_PI / 2; i < np; i++) {
		double part = V(0, i) > 0 ? V(0, i) / sum : 0;

		if (part <= 0 || part > 0.999)
			continue;
		pen->line(cx, cy, cx + (int)(cos(at) * r), cy + (int)(sin(at) * r), 15, 0xFFFFFF);
		at += part * 2 * M_PI;
	}
}

/* the middle of a point's place along the names */
static int at_cat(int i)
{
	int len = ch->kind == CH_BAR ? ph : pw;

	if (ch->kind == CH_AREA && np > 1)	/* from edge to edge */
		return px + (int)((long long)len * i / (np - 1));
	return (ch->kind == CH_BAR ? py : px) + (int)((long long)len * (2 * i + 1) / (2 * np));
}

static void columns(void)
{
	int i, s, len = ch->kind == CH_BAR ? ph : pw;
	int zero = at_value(lo > 0 ? lo : hi < 0 ? hi : 0);
	int each = len * 3 / 4 / np, w = ch->stacked ? each : each / ns;

	if (w < 15)
		w = 15;
	for (i = 0; i < np; i++) {
		double up = 0, down = 0;
		int from = at_cat(i) - (ch->stacked ? w : w * ns) / 2;

		for (s = 0; s < ns; s++) {
			double v = V(s, i);
			int a = zero, b, c = from + (ch->stacked ? 0 : s * w);

			if (isnan(v))
				continue;
			if (ch->stacked) {
				double *q = v > 0 ? &up : &down;

				a = at_value(*q);
				*q += v;
				v = *q;
			}
			b = at_value(v);
			if (ch->kind == CH_BAR)
				pen->box(a < b ? a : b, c, abs(b - a), w, chart_colour(s));
			else
				pen->box(c, a < b ? a : b, w, abs(b - a), chart_colour(s));
		}
	}
}

static void lines_and_dots(void)
{
	int i, s;
	double *base = xalloc(np * sizeof(*base));

	for (s = 0; s < ns; s++) {
		int x = 0, y = 0, was = 0;

		for (i = 0; i < np; i++) {
			double v = V(s, i);
			int x1 = at_cat(i), y1;

			if (isnan(v)) {
				was = 0;
				continue;
			}
			if (ch->stacked)
				v = base[i] += v;
			y1 = at_value(v);
			if (was)
				pen->line(x, y, x1, y1, 30, chart_colour(s));
			if (np <= 40)
				pen->box(x1 - 40, y1 - 40, 80, 80, chart_colour(s));
			x = x1;
			y = y1;
			was = 1;
		}
	}
	free(base);
}

#define AREA	36			/* points in one shape */

static void areas(void)
{
	int i, s, *y0 = xalloc(np * sizeof(int)), *y1 = xalloc(np * sizeof(int));
	int zero = at_value(lo > 0 ? lo : hi < 0 ? hi : 0);
	double *base = xalloc(np * sizeof(*base));

	for (i = 0; i < np; i++)
		y0[i] = zero;
	for (s = 0; s < ns; s++) {
		for (i = 0; i < np; i++) {
			double v = isnan(V(s, i)) ? 0 : V(s, i);

			if (ch->stacked)
				v = base[i] += v;
			y1[i] = at_value(v);
		}
		/* in few pieces, or a PDF shows where they meet */
		for (i = 0; i + 1 < np; i += AREA - 1) {
			int x[2 * AREA], y[2 * AREA], k, n = np - i < AREA ? np - i : AREA;

			for (k = 0; k < n; k++) {
				x[k] = x[2 * n - 1 - k] = at_cat(i + k);
				y[k] = y1[i + k];
				y[2 * n - 1 - k] = y0[i + k];
			}
			pen->shape(x, y, 2 * n, chart_colour(s));
		}
		if (ch->stacked)
			memcpy(y0, y1, np * sizeof(int));
	}
	free(y0);
	free(y1);
	free(base);
}

static void dots(double xlo, double xhi)
{
	int s, i;

	for (s = 0; s < ns; s++)
		for (i = 0; i < np; i++) {
			int x, y;

			if (isnan(V(s, i)))
				continue;
			x = px + (int)((xs[i] - xlo) / (xhi - xlo) * pw);
			y = at_value(V(s, i));
			pen->box(x - 45, y - 45, 90, 90, chart_colour(s));
		}
}

void chart_draw(const struct chart *c, const struct pen *p, int w, int h)
{
	int top = 120, i, most, right, bottom, every;
	double a, b, v, xlo = 0, xhi = 1;

	pen = p;
	ch = c;
	pen->box(0, 0, w, h, 0xFFFFFF);
	if (c->title && c->title[0]) {
		print(text_of(c->title), w / 2, 330, 0, 24, 1, w - 200);
		top = 480;
	}
	val = xs = NULL;
	if (!read_numbers()) {
		print(text_of("No numbers"), w / 2, h / 2, 0, SMALL, 0, w - 200);
		return;
	}
	right = w - 150;
	if (c->legend && (ns > 1 || c->kind == CH_PIE || chart_series(c) > 1))
		legend(&right, h, top);
	if (c->kind == CH_PIE) {
		pie(right, h, top);
		goto out;
	}
	bottom = h - 340;
	/* the axis with the numbers */
	value_range(&a, &b);
	py = top;
	ph = bottom - top;
	scale(a, b, (c->kind == CH_BAR ? right - 700 : ph) / (c->kind == CH_BAR ? 1000 : 450));
	short_format();
	most = 0;
	if (c->kind == CH_BAR) {
		for (i = 0; i < np; i++) {
			int k = pen->wide(text, cat_text(i), SMALL, 0);

			if (k > most)
				most = k;
		}
	} else {
		for (v = lo; v < hi + step / 2; v += step) {
			int k = pen->wide(text, number_text(v), SMALL, 0);

			if (k > most)
				most = k;
		}
	}
	if (most > w / 3)
		most = w / 3;
	px = 150 + most + 60;
	pw = right - px;
	if (pw < 200 || ph < 200)
		goto out;
	for (v = lo; v < hi + step / 2; v += step) {
		int k = at_value(v);

		if (c->kind == CH_BAR) {
			pen->line(k, py, k, py + ph, 10, 0xC0C0C0);
			print(number_text(v), k, bottom + 210, 0, SMALL, 0, 3000);
		} else {
			pen->line(px, k, px + pw, k, 10, 0xC0C0C0);
			print(number_text(v), px - 60, k + 55, 1, SMALL, 0, most + 10);
		}
	}
	/* and the one with the names */
	if (c->kind == CH_XY) {
		double l = lo, u = hi, st = step;
		int f = vfmt;

		xlo = xhi = xs[0];
		for (i = 1; i < np; i++) {
			if (xs[i] < xlo) xlo = xs[i];
			if (xs[i] > xhi) xhi = xs[i];
		}
		if (xlo > 0 && xlo < xhi * 0.5)
			xlo = 0;
		scale(xlo, xhi, pw / 1000);
		vfmt = has_cats ? xfs[style_at(ds, cats.r0, cats.c0)].fmt : 0;
		short_format();
		xlo = lo;
		xhi = hi;
		for (v = lo; v < hi + step / 2; v += step) {
			int k = px + (int)((v - lo) / (hi - lo) * pw);

			pen->line(k, bottom, k, bottom + 50, 10, 0);
			print(number_text(v), k, bottom + 210, 0, SMALL, 0, 3000);
		}
		lo = l;
		hi = u;
		step = st;
		vfmt = f;
	} else {
		int room = c->kind == CH_BAR ? ph / np : pw / np, need = 200;

		if (c->kind != CH_BAR)
			for (i = 0; i < np && i < 200; i++) {
				int k = pen->wide(text, cat_text(i), SMALL, 0) + 100;

				if (k > need)
					need = k;
			}
		if (need > pw / 3)
			need = pw / 3;
		every = (need + room - 1) / (room > 0 ? room : 1);
		if (every < 1)
			every = 1;
		/* short of room by a little: cut them off instead */
		if (every == 2 && need < room * 3 / 2)
			every = 1;
		for (i = 0; i < np; i += every) {
			if (c->kind == CH_BAR)
				print(cat_text(i), px - 60, at_cat(i) + 60, 1, SMALL, 0, most + 10);
			else
				print(cat_text(i), at_cat(i), bottom + 210, 0, SMALL, 0,
				      every * room - 40);
		}
	}
	switch (c->kind) {
	case CH_COLUMN:
	case CH_BAR:
		columns();
		break;
	case CH_LINE:
		lines_and_dots();
		break;
	case CH_AREA:
		areas();
		break;
	case CH_XY:
		dots(xlo, xhi);
		break;
	}
	/* the axes over it */
	v = lo > 0 ? lo : hi < 0 ? hi : 0;
	if (c->kind == CH_BAR) {
		pen->line(at_value(v), py, at_value(v), py + ph, 10, 0);
	} else {
		pen->line(px, at_value(v), px + pw, at_value(v), 10, 0);
		pen->line(px, py, px, py + ph, 10, 0);
	}
out:
	free(val);
	free(xs);
}
