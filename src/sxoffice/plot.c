/*
 * plot.c - charts on slides, made of shapes (plot.h).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "geopath.h"
#include "plot.h"

const char *const plot_names[NPLOT] = {
	"Columns", "Bars", "Lines", "Areas", "Pie", "Points (X, Y)"
};

struct plot *plot_new(int kind, int ns, int np)
{
	struct plot *p = xalloc(sizeof(*p));

	p->kind = kind;
	p->legend = 1;
	p->by_point = kind == PL_PIE;
	plot_bigger(p, ns, np);
	return p;
}

void plot_free(struct plot *p)
{
	int i;

	if (!p)
		return;
	for (i = 0; i < p->ns; i++)
		free(p->name[i]);
	for (i = 0; i < p->np; i++)
		free(p->cat[i]);
	free(p->name);
	free(p->cat);
	free(p->v);
	free(p->x);
	free(p->rgb);
	free(p->title);
	free(p);
}

void plot_bigger(struct plot *p, int ns, int np)
{
	double *v, *x;
	int s, i, n;

	ns = ns < p->ns ? p->ns : ns;
	np = np < p->np ? p->np : np;
	if (ns > 40)
		ns = 40;
	if (ns && np > 4000 / ns)
		np = 4000 / ns;
	if (ns <= p->ns && np <= p->np)
		return;
	v = xalloc((ns * np + 1) * sizeof(*v));
	x = xalloc((ns * np + 1) * sizeof(*x));
	for (i = 0; i < ns * np; i++)
		v[i] = x[i] = NAN;
	for (s = 0; s < p->ns; s++)
		for (i = 0; i < p->np; i++) {
			v[s * np + i] = p->v[s * p->np + i];
			x[s * np + i] = p->x[s * p->np + i];
		}
	free(p->v);
	free(p->x);
	p->v = v;
	p->x = x;
	p->name = xrealloc(p->name, (ns + 1) * sizeof(*p->name));
	p->cat = xrealloc(p->cat, (np + 1) * sizeof(*p->cat));
	for (i = p->ns; i < ns; i++)
		p->name[i] = NULL;
	for (i = p->np; i < np; i++)
		p->cat[i] = NULL;
	n = ns > np ? ns : np;
	p->rgb = xrealloc(p->rgb, (n + 1) * sizeof(int));
	for (i = p->ns > p->np ? p->ns : p->np; i < n; i++)
		p->rgb[i] = NO_COLOUR;
	p->ns = ns;
	p->np = np;
}

/* ---------- shapes ---------- */

static const struct plot *P;
static void (*out)(struct shape *s);
static int size;			/* half points */
static int left, top, wide, high;	/* where the numbers are drawn */
static double lo, hi, step;		/* of the axis */
#define V(s, i) (P->v[(s) * P->np + (i)])

static struct shape *box(int kind, int x, int y, int w, int h, int fill)
{
	struct shape *s = shape_new(kind);

	s->x = x;
	s->y = y;
	s->w = w;
	s->h = h;
	if (fill != NO_COLOUR) {
		s->fill.kind = FL_PLAIN;
		s->fill.a = fill;
	}
	return s;
}

static void line(int x0, int y0, int x1, int y1, int rgb, int thick)
{
	struct shape *s = box(SH_LINE, x0 < x1 ? x0 : x1, y0 < y1 ? y0 : y1, abs(x1 - x0), abs(y1 - y0),
			      NO_COLOUR);

	s->fliph = x1 < x0;
	s->flipv = y1 < y0;
	s->line = rgb;
	s->wide = thick;
	out(s);
}

static struct look letters(int bold, int bigger)
{
	struct look l;

	memset(&l, 0, sizeof(l));
	l.font = P->font;
	l.size = size + bigger;
	l.bold = bold;
	l.colour = P->text;
	l.back = NO_COLOUR;
	return l;
}

static int text_width(const char *t)
{
	struct face *f = face_get(fonts[P->font].family, 0, size);
	const char *s = t, *e = t + strlen(t);
	int c, w = 0;

	while ((c = u8_get(&s, e)) >= 0)
		w += face_width(f, c);
	return w / TWIP + 20;
}

/* where: 0 x, y is the middle of its left edge, 1 its middle, 2 of the right */
static void text(const char *t, int x, int y, int where, int bold, int bigger, int most)
{
	struct look l = letters(bold, bigger);
	struct par p;
	struct shape *s;
	int h = (size + bigger) * 12 + 40, w = most;

	if (!t || !*t)
		return;
	s = box(SH_BOX, where == 0 ? x : where == 1 ? x - w / 2 : x - w, y - h / 2, w, h, NO_COLOUR);
	memset(&p, 0, sizeof(p));
	p.align = where == 0 ? A_LEFT : where == 1 ? A_CENTRE : A_RIGHT;
	p.line = 100;
	p.back = NO_COLOUR;
	memset(s->in, 0, sizeof(s->in));
	s->valign = 1;
	story_add(&s->t, para_new(par_id(&p), look_id(&l)));
	para_add(s->t.p[0], t, -1, look_id(&l));
	out(s);
}

static const char *number(double v)
{
	static char t[40];

	if (P->percent)
		snprintf(t, sizeof(t), "%.*f%%", fabs(v * 100 - floor(v * 100 + .5)) > .01, v * 100);
	else if (fabs(v) >= 1e9)
		snprintf(t, sizeof(t), "%.4g", v);
	else
		snprintf(t, sizeof(t), "%.*f", fabs(v - floor(v + .5)) < 1e-6 ? 0 :
			 fabs(v * 10 - floor(v * 10 + .5)) < 1e-5 ? 1 : 2, v);
	return t;
}

/* ---------- the axis ---------- */

/* the next bigger one of 1, 2, 5, 10, 20 ... */
static double nice(double v)
{
	double p = pow(10, floor(log10(v)));

	v /= p;
	return p * (v <= 1.0001 ? 1 : v <= 2.0001 ? 2 : v <= 5.0001 ? 5 : 10);
}

static void scale(double a, double b, int most)
{
	if (a > 0 && a > (b - a) / 5 * 4)
		a = a > (b - a) * 5 ? a : 0;
	else if (a > 0)
		a = 0;
	if (b < 0)
		b = 0;
	if (b <= a)
		b = a + 1;
	step = nice((b - a) / (most < 2 ? 2 : most));
	lo = floor(a / step + 1e-6) * step;
	hi = ceil(b / step - 1e-6) * step;
	if (hi <= lo)
		hi = lo + step;
}

static double sum_at(int i)
{
	double t = 0;
	int s;

	for (s = 0; s < P->ns; s++)
		t += isnan(V(s, i)) ? 0 : fabs(V(s, i));
	return t;
}

/* how much of it is drawn: of a stack of 100 percent only its part */
static double part(int s, int i)
{
	double v = V(s, i), t;

	if (P->stacked != 2)
		return v;
	t = sum_at(i);
	return t > 0 ? v / t : 0;
}

static void range(double *a, double *b)
{
	int s, i;

	*a = 1e300;
	*b = -1e300;
	for (i = 0; i < P->np; i++) {
		double up = 0, down = 0;

		for (s = 0; s < P->ns; s++) {
			double v = part(s, i);

			if (isnan(v))
				continue;
			if (P->stacked) {
				*(v < 0 ? &down : &up) += v;
				v = v < 0 ? down : up;
			}
			if (v < *a)
				*a = v;
			if (v > *b)
				*b = v;
		}
	}
	if (*a > *b) {
		*a = 0;
		*b = 1;
	}
}

static int at_value(double v)		/* twips from the axis' beginning */
{
	return (int)((v - lo) / (hi - lo) * (P->kind == PL_BAR ? wide : high) + .5);
}

/* ---------- the kinds ---------- */

static void bars(void)
{
	int across = P->kind == PL_BAR, room = across ? high : wide, s, i;
	double each = (double)room / P->np;
	int n = P->stacked ? 1 : P->ns;
	double one = each * .7 / n;

	for (i = 0; i < P->np; i++) {
		double up = 0, down = 0;

		for (s = 0; s < P->ns; s++) {
			double v = part(s, i), from = 0;
			int a, b, at, x, y;
			struct shape *q;

			if (isnan(v))
				continue;
			if (P->stacked) {
				from = v < 0 ? down : up;
				*(v < 0 ? &down : &up) += v;
				v += from;
			}
			if (from < lo)
				from = lo;
			a = at_value(from);
			b = at_value(v);
			at = (int)(each * i + each * .15 + (P->stacked ? 0 : one * s));
			if (across)
				q = box(SH_BOX, left + (a < b ? a : b), top + high - at - (int)one, abs(b - a),
					(int)one, P->rgb[P->by_point ? i : s]);
			else
				q = box(SH_BOX, left + at, top + high - (a > b ? a : b), (int)one, abs(b - a),
					P->rgb[P->by_point ? i : s]);
			x = q->x + q->w / 2;
			y = q->y + q->h / 2;
			if (!P->stacked && across)
				x = q->x + q->w + (int)size * 12;
			else if (!P->stacked)
				y = q->y - size * 7;
			if (q->w > 0 && q->h > 0)
				out(q);
			else
				shape_free(q);
			if (P->numbers)
				text(number(V(s, i)), x, y, 1, 0, 0, 1200);
		}
	}
}

static int at_cat(int i)
{
	return P->kind == PL_AREA && P->np > 1 ? (int)((double)wide * i / (P->np - 1)) :
		(int)(wide * (i + .5) / P->np);
}

static void curves(void)
{
	double *base = xalloc((P->np + 1) * sizeof(*base)), a[2];
	int s, i, n;

	for (s = P->kind == PL_AREA && !P->stacked ? P->ns - 1 : 0; s >= 0 && s < P->ns;
	     s += P->kind == PL_AREA && !P->stacked ? -1 : 1) {
		struct shape *q = box(SH_BOX, left, top, wide, high, P->kind == PL_AREA ? P->rgb[s] :
				      NO_COLOUR);
		int on = 0;

		path_start(wide, high);
		if (P->kind == PL_AREA) {
			for (i = P->np - 1; i >= 0; i--) {
				double v = base[i] < lo ? lo : base[i];

				a[0] = at_cat(i);
				a[1] = high - at_value(v);
				path_to(on ? 'L' : 'M', a);
				on = 1;
			}
		}
		for (i = n = 0; i < P->np; i++) {
			double v = part(s, i);

			if (isnan(v)) {
				if (P->kind != PL_AREA) {
					on = 0;
					continue;
				}
				v = 0;
			}
			v += P->stacked ? base[i] : 0;
			base[i] = P->stacked ? v : 0;
			a[0] = at_cat(i);
			a[1] = high - at_value(v);
			path_to(on ? 'L' : 'M', a);
			on = 1;
			n++;
			if (P->numbers)
				text(number(V(s, i)), left + (int)a[0], top + (int)a[1] - size * 8, 1, 0, 0, 1200);
		}
		if (P->kind == PL_AREA)
			path_to('Z', a);
		else {
			q->line = P->rgb[s];
			q->wide = 45;
		}
		q->geo = G_FREE;
		q->path = path_done();
		if (q->path)
			out(q);
		else
			shape_free(q);
		for (i = 0; P->kind == PL_LINE && (P->dots || n < 2) && i < P->np; i++) {
			if (isnan(V(s, i)))
				continue;
			q = box(SH_BOX, left + at_cat(i) - 60, top + high - at_value(P->stacked ? base[i] :
				V(s, i)) - 60, 120, 120, P->rgb[s]);
			q->geo = G_OVAL;
			out(q);
		}
	}
	free(base);
}

static void dotted(double xlo, double xhi)
{
	int s, i;

	for (s = 0; s < P->ns; s++) {
		double a[2];
		int on = 0;

		path_start(wide, high);
		for (i = 0; i < P->np; i++) {
			double x = P->x[s * P->np + i], y = V(s, i);
			struct shape *q;

			if (isnan(y))
				continue;
			if (isnan(x))
				x = i + 1;
			a[0] = (x - xlo) / (xhi - xlo) * wide;
			a[1] = high - at_value(y);
			path_to(on ? 'L' : 'M', a);
			on = 1;
			if (P->joined && !P->dots)
				continue;
			q = box(SH_BOX, left + (int)a[0] - 60, top + (int)a[1] - 60, 120, 120, P->rgb[s]);
			q->geo = G_OVAL;
			out(q);
		}
		{
			struct path *t = path_done();
			struct shape *q;

			if (!t || !P->joined) {
				path_free(t);
				continue;
			}
			q = box(SH_BOX, left, top, wide, high, NO_COLOUR);
			q->geo = G_FREE;
			q->path = t;
			q->line = P->rgb[s];
			q->wide = 45;
			out(q);
		}
	}
}

static void pie(void)
{
	int d = wide < high ? wide : high, i, x, y;
	double all = 0, from = -90, a[4];

	for (i = 0; i < P->np; i++)
		all += V(0, i) > 0 ? V(0, i) : 0;
	d = d * 9 / 10;
	x = left + (wide - d) / 2;
	y = top + (high - d) / 2;
	for (i = 0; i < P->np && all > 0; i++) {
		double v = V(0, i), sweep = v > 0 ? v / all * 360 : 0, k = P->hollow ? .75 : .65, m;
		struct shape *q;

		if (sweep <= 0)
			continue;
		q = box(SH_BOX, x, y, d, d, P->rgb[i]);
		path_start(2, 2);
		if (sweep > 359.9) {
			q->geo = G_OVAL;
			path_free(path_done());
		} else {
			a[0] = 1 + cos(from * M_PI / 180);
			a[1] = 1 + sin(from * M_PI / 180);
			path_to('M', a);
			a[0] = a[1] = 1;
			a[2] = from * 60000;
			a[3] = sweep * 60000;
			path_to('A', a);
			if (P->hollow) {
				m = (from + sweep) * M_PI / 180;
				a[0] = 1 + .5 * cos(m);
				a[1] = 1 + .5 * sin(m);
				path_to('L', a);
				a[0] = a[1] = .5;
				a[2] = (from + sweep) * 60000;
				a[3] = -sweep * 60000;
				path_to('A', a);
			} else {
				a[0] = a[1] = 1;
				path_to('L', a);
			}
			path_to('Z', a);
			q->path = path_done();
			q->geo = G_FREE;
		}
		q->line = 0xFFFFFF;
		q->wide = 15;
		out(q);
		if (P->numbers) {
			char t[40];

			m = (from + sweep / 2) * M_PI / 180;
			if (P->numbers == 2)
				snprintf(t, sizeof(t), "%.0f%%", v / all * 100);
			text(P->numbers == 2 ? t : number(v), x + d / 2 + (int)(d / 2 * k * cos(m)),
			     y + d / 2 + (int)(d / 2 * k * sin(m)), 1, 0, 0, 1200);
		}
		from += sweep;
	}
}

/* ---------- all of it ---------- */

static void legend(int *w, int h)
{
	int n = P->kind == PL_PIE ? P->np : P->ns, i, most = 0, each = size * 15, x, y, some = 0;
	char **t = P->kind == PL_PIE ? P->cat : P->name;

	for (i = 0; i < n; i++)
		if (t[i] && *t[i]) {
			int k = text_width(t[i]);

			some = 1;
			if (k > most)
				most = k;
		}
	if (!some)
		return;
	if (most > *w * 2 / 5)
		most = *w * 2 / 5;
	if (n * each > h)
		n = h / each;
	x = left + *w - most - size * 12;
	y = top + (h - n * each) / 2;
	for (i = 0; i < n; i++) {
		out(box(SH_BOX, x, y + each * i + each / 4, each / 2, each / 2, P->rgb[i]));
		text(t[i], x + size * 11, y + each * i + each / 2, 0, 0, 0, most);
	}
	*w -= most + size * 16;
}

void plot_shapes(const struct plot *p, int x, int y, int w, int h, void (*put)(struct shape *s))
{
	double a, b, v, xlo = 0, xhi = 1, xstep = 1;
	int i, s, room, grid = 0xC0C0C0, axis = 0x808080, foot, side = 0, every = 1;
	int across = p->kind == PL_BAR;

	P = p;
	out = put;
	/* not too big for a small chart */
	size = p->size >= 12 && p->size <= h / 150 ? p->size : h / 190 < 16 ? 16 : h / 190 > 32 ? 32 : h / 190;
	if (p->np < 1 || p->ns < 1)
		return;
	left = x;
	top = y;
	if (p->title && *p->title) {
		text(p->title, x + w / 2, y + size * 9, 1, 1, size / 4, w);
		top += size * 20;
		h -= size * 20;
	}
	if (p->legend)
		legend(&w, h);
	wide = w;
	high = h;
	if (p->kind == PL_PIE) {
		pie();
		return;
	}
	range(&a, &b);
	if (p->stacked == 2) {
		a = a < 0 ? -1 : 0;
		b = 1;
	}
	scale(a, b, (across ? wide : high) / (size * (across ? 45 : 22)));
	foot = size * 17;
	if (across) {
		for (i = 0; i < p->np; i++)
			if (p->cat[i] && text_width(p->cat[i]) > side)
				side = text_width(p->cat[i]);
		if (side > w / 3)
			side = w / 3;
	} else {
		for (v = lo; v < hi + step / 2; v += step) {
			i = text_width(number(p->stacked == 2 && !p->percent ? v * 100 : v));
			if (i > side)
				side = i;
		}
	}
	side += 120;
	left += side;
	top += size * 6;
	wide = w - side - size * 6;
	high = h - foot - size * 6;
	if (wide < 200 || high < 200)
		return;
	for (v = lo; v < hi + step / 2; v += step) {
		int at = at_value(v), zero = fabs(v) < step / 1000;
		char t[48];

		snprintf(t, sizeof(t), "%s%s", number(zero ? 0 : p->stacked == 2 && !p->percent ? v * 100 : v),
			 p->stacked == 2 && !p->percent ? "%" : "");
		if (across) {
			line(left + at, top, left + at, top + high, zero ? axis : grid, 10);
			text(t, left + at, top + high + foot / 2, 1, 0, 0, 1600);
		} else {
			line(left, top + high - at, left + wide, top + high - at, zero ? axis : grid, 10);
			text(t, left - 80, top + high - at, 2, 0, 0, side);
		}
	}
	if (p->kind == PL_XY) {
		double keep[3];

		a = 1e300;
		b = -1e300;
		for (i = 0; i < p->ns * p->np; i++) {
			v = isnan(p->x[i]) ? i % p->np + 1 : p->x[i];
			if (isnan(p->v[i]))
				continue;
			a = v < a ? v : a;
			b = v > b ? v : b;
		}
		keep[0] = lo;
		keep[1] = hi;
		keep[2] = step;
		scale(a > b ? 0 : a, a > b ? 1 : b, wide / (size * 45));
		xlo = lo;
		xhi = hi;
		xstep = step;
		lo = keep[0];
		hi = keep[1];
		step = keep[2];
		for (v = xlo; v < xhi + xstep / 2; v += xstep)
			text(number(fabs(v) < xstep / 1000 ? 0 : v), left + (int)((v - xlo) / (xhi - xlo) * wide),
			     top + high + foot / 2, 1, 0, 0, 1600);
		line(left, top, left, top + high, axis, 10);
		dotted(xlo, xhi);
		return;
	}
	/* the names, as many as there is room for */
	room = (across ? high : wide) / p->np;
	for (i = s = 0; i < p->np; i++)
		if (p->cat[i] && text_width(p->cat[i]) > s)
			s = text_width(p->cat[i]);
	if (across)
		s = size * 12;
	while (every * room < s && every < p->np && (across || every * room < 900))
		every++;
	for (i = 0; i < p->np; i += every) {
		if (across)
			text(p->cat[i], left - 80, top + high - (int)((i + .5) * high / p->np), 2, 0, 0, side);
		else
			text(p->cat[i], left + at_cat(i), top + high + foot / 2, 1, 0, 0,
			     every * room < 900 ? 900 : every * room);
	}
	if (p->kind == PL_COLUMN || across)
		bars();
	else
		curves();
	if (across)
		line(left, top, left, top + high, axis, 10);
}
