/*
 * func.c - the spreadsheet's functions. func.h says how one gets at its
 * arguments; the table at the end has all of them, with what the panel shows.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "sheet.h"
#include "func.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define F(name)	static void f_##name(struct val *r, struct val *a, int n)
#define UNUSED	(void)r, (void)a, (void)n
/* has it argument i, and is there something in it? */
#define HAS(i)	((i) < n && !a[i].miss)
#define OPT(i, v) (HAS(i) ? N(&a[i]) : (v))

/* ---------- one number in, one out ---------- */

#define F1(name, what) F(name) { double x = N(&a[0]); (void)n; if (!ferr) set_num(r, what); }

F1(abs, fabs(x))
F1(sign, x > 0 ? 1 : x < 0 ? -1 : 0)
F1(exp, exp(x))
F1(int, floor(x * (1 + 1e-16)))
F1(sin, sin(x))
F1(cos, cos(x))
F1(tan, tan(x))
F1(atan, atan(x))
F1(sinh, sinh(x))
F1(cosh, cosh(x))
F1(tanh, tanh(x))
F1(asinh, x < 0 ? -log(-x + sqrt(x * x + 1)) : log(x + sqrt(x * x + 1)))
F1(degrees, x * 180 / M_PI)
F1(radians, x * M_PI / 180)
F1(sqrtpi, x < 0 ? (bad(ERR_NUM), 0) : sqrt(x * M_PI))

#define FD(name, wrong, what) F(name) { double x = N(&a[0]); (void)n; \
	if (wrong) \
		bad(ERR_NUM); \
	if (!ferr) \
		set_num(r, what); \
}
FD(sqrt, x < 0, sqrt(x))
FD(ln, x <= 0, log(x))
FD(log10, x <= 0, log10(x))
FD(asin, x < -1 || x > 1, asin(x))
FD(acos, x < -1 || x > 1, acos(x))
FD(acosh, x < 1, log(x + sqrt(x * x - 1)))
FD(atanh, x <= -1 || x >= 1, log((1 + x) / (1 - x)) / 2)

static double even(double x, int odd)
{
	double y = fabs(x), z = odd ? 2 * ceil((y - 1) / 2) + 1 : 2 * ceil(y / 2);

	if (z < 0)
		z = 1;
	return x < 0 ? -z : z;
}
F1(even, even(x, 0))
F1(odd, even(x, 1))

F(pi) { UNUSED; set_num(r, M_PI); }
F(rand) { UNUSED; set_num(r, (random() + random() / 2147483648.0) / 2147483648.0); }

F(randbetween)
{
	double x = ceil(N(&a[0])), y = floor(N(&a[1]));

	(void)n;
	if (x > y)
		bad(ERR_NUM);
	set_num(r, x + floor((random() + random() / 2147483648.0) / 2147483648.0 * (y - x + 1)));
}

F(power)
{
	double x = N(&a[0]), y = N(&a[1]);

	(void)n;
	if (x == 0 && y < 0)
		bad(ERR_DIV0);
	set_num(r, pow(x, y));
}

F(atan2)
{
	double x = N(&a[0]), y = N(&a[1]);

	(void)n;
	if (x == 0 && y == 0)
		bad(ERR_DIV0);
	set_num(r, atan2(y, x));
}

F(log)
{
	double x = N(&a[0]), b = OPT(1, 10);

	if (x <= 0 || b <= 0 || b == 1)
		bad(ERR_NUM);
	else
		set_num(r, b == 10 ? log10(x) : log(x) / log(b));
}

F(mod)
{
	double x = N(&a[0]), y = N(&a[1]), z;

	(void)n;
	if (y == 0) {
		bad(ERR_DIV0);
		return;
	}
	z = fmod(x, y);
	if (z != 0 && (z < 0) != (y < 0))
		z += y;
	if (fabs(z - y) < fabs(y) * 1e-14)
		z = 0;
	set_num(r, z);
}

F(quotient)
{
	double x = N(&a[0]), y = N(&a[1]);

	(void)n;
	if (y == 0)
		bad(ERR_DIV0);
	else
		set_num(r, trunc(x / y));
}

static int places(struct val *a, int n, int i)
{
	int p = HAS(i) ? I(&a[i]) : 0;

	return p > 20 ? 20 : p < -20 ? -20 : p;
}

F(round) { double x = N(&a[0]); set_num(r, round_to(x, places(a, n, 1))); }

/* away from 0, or towards it; a digit that isn't one is let go first */
static double cut(double x, int p, int up)
{
	double m = pow(10, abs(p)), y = p < 0 ? x / m : x * m, z = round_to(y, 0);

	if (fabs(y - z) > fabs(y) * 1e-14)
		z = up ? x < 0 ? floor(y) : ceil(y) : trunc(y);
	return p < 0 ? z * m : z / m;
}
F(roundup) { double x = N(&a[0]); set_num(r, cut(x, places(a, n, 1), 1)); }
F(rounddown) { double x = N(&a[0]); set_num(r, cut(x, places(a, n, 1), 0)); }

F(mround)
{
	double x = N(&a[0]), y = N(&a[1]);

	(void)n;
	if (y == 0)
		set_num(r, 0);
	else
		set_num(r, round_to(x / y, 0) * y);
}

static double steps(double x, double s, int up, int away)
{
	double q, z;

	if (s == 0)
		return 0;
	s = fabs(s);
	q = x / s;
	z = round_to(q, 0);
	if (fabs(q - z) > fabs(q) * 1e-14)
		z = (up != (away && x < 0)) ? ceil(q) : floor(q);
	return z * s;
}

F(ceiling)
{
	double x = N(&a[0]), s = OPT(1, x < 0 ? -1 : 1);

	if (x > 0 && s < 0)
		bad(ERR_NUM);
	set_num(r, steps(x, s, 1, (x < 0 && s < 0) || (HAS(2) && N(&a[2]))));
}

F(floor)
{
	double x = N(&a[0]), s = OPT(1, x < 0 ? -1 : 1);

	if (x > 0 && s < 0)
		bad(ERR_NUM);
	else if (s == 0 && x != 0)
		bad(ERR_DIV0);
	set_num(r, steps(x, s, 0, (x < 0 && s < 0) || (HAS(2) && N(&a[2]))));
}
F(ceilingmath) { double x = N(&a[0]), s = OPT(1, 1); set_num(r, steps(x, s, 1, OPT(2, 0) != 0)); }
F(floormath) { double x = N(&a[0]), s = OPT(1, 1); set_num(r, steps(x, s, 0, OPT(2, 0) != 0)); }

static double fact(double x)
{
	double f = 1;

	if (x < 0 || x > 170) {
		bad(ERR_NUM);
		return 0;
	}
	for (x = floor(x); x > 1; x--)
		f *= x;
	return f;
}
F1(fact, fact(x))

static double combin(double m, double k)
{
	double c = 1, i;

	m = floor(m);
	k = floor(k);
	if (m < 0 || k < 0 || k > m) {
		bad(ERR_NUM);
		return 0;
	}
	if (k > m - k)
		k = m - k;
	if (k > 1000000) {
		bad(ERR_NUM);
		return 0;
	}
	for (i = 1; i <= k; i++)
		c = c * (m - k + i) / i;
	return round_to(c, 0);
}
F(combin) { double x = N(&a[0]), y = N(&a[1]); (void)n; if (!ferr) set_num(r, combin(x, y)); }

F(permut)
{
	double m = floor(N(&a[0])), k = floor(N(&a[1])), c = 1;

	(void)n;
	if (m < 0 || k < 0 || k > m || k > 200)
		bad(ERR_NUM);
	else
		for (; k > 0; k--)
			c *= m--;
	set_num(r, c);
}

static double gcd(double x, double y)
{
	while (y >= 1) {
		double t = fmod(x, y);

		x = y;
		y = t;
	}
	return x;
}

static void gcd_lcm(struct val *r, struct val *a, int n, int lcm)
{
	struct walk w;
	double g = 0, x;

	walk_start(&w, a, n);
	while (walk(&w)) {
		if (w.it.t == V_ERR)
			bad(w.it.err);
		if (w.it.t != V_NUM)
			continue;
		x = floor(w.it.v);
		if (x < 0)
			bad(ERR_NUM);
		else if (!g)
			g = x;
		else if (lcm)
			g = x ? g / gcd(g, x) * x : 0;
		else
			g = gcd(g, x);
	}
	set_num(r, g);
}
F(gcd) { gcd_lcm(r, a, n, 0); }
F(lcm) { gcd_lcm(r, a, n, 1); }

/* ---------- many numbers ---------- */

/* the next number: those in cells only if they are numbers, one that was
 * written in the formula also if it is a text that looks like one */
static int next_num(struct walk *w, double *v)
{
	while (walk(w)) {
		if (w->it.t == V_NUM) {
			*v = w->it.v;
			return 1;
		}
		if (w->it.t == V_ERR) {
			bad(w->it.err);
			return 0;
		}
		if (w->direct) {
			struct val t;

			memset(&t, 0, sizeof(t));
			if (w->a[w->i].miss) {
				*v = 0;
				return 1;
			}
			val_item(&t, &w->it);
			*v = N(&t);
			val_free(&t);
			return !ferr;
		}
	}
	return 0;
}

static double sum_of(struct val *a, int n, double *count)
{
	struct walk w;
	double s = 0, v, m = 0, c = 0;

	/* what the sum loses is kept beside it (Kahan) */
	walk_start(&w, a, n);
	while (next_num(&w, &v)) {
		double y = v - c, t = s + y;

		c = (t - s) - y;
		s = t;
		m++;
	}
	if (count)
		*count = m;
	return s;
}
F(sum) { set_num(r, sum_of(a, n, NULL)); }

F(average)
{
	double c, s = sum_of(a, n, &c);

	if (!c)
		bad(ERR_DIV0);
	else
		set_num(r, s / c);
}

F(count)
{
	struct walk w;
	double c = 0;

	walk_start(&w, a, n);
	while (walk(&w))
		if (w.it.t == V_NUM)
			c++;
		else if (w.direct && w.it.t != V_NONE && w.it.t != V_ERR) {
			struct val t;

			memset(&t, 0, sizeof(t));
			val_item(&t, &w.it);
			N(&t);
			val_free(&t);
			if (!ferr)
				c++;
			ferr = 0;
		}
	set_num(r, c);
}

F(counta)
{
	struct walk w;
	double c = 0;

	walk_start(&w, a, n);
	while (walk(&w))
		c++;
	set_num(r, c);
}

F(countblank)
{
	struct walk w;
	int h, k;
	double c;

	size_of(&a[0], &h, &k);
	c = (double)h * k;
	walk_start(&w, a, n);
	while (walk(&w))
		if (w.it.t != V_NONE && !(w.it.t == V_STR && !w.it.s->n))
			c--;
	set_num(r, c);
}

static void extreme(struct val *r, struct val *a, int n, int max, int all)
{
	struct walk w;
	double v, m = 0;
	int any = 0;

	walk_start(&w, a, n);
	if (all) {
		while (walk(&w)) {
			if (w.it.t == V_ERR) {
				bad(w.it.err);
				return;
			}
			v = w.it.t == V_STR ? 0 : w.it.v;
			if (!any++ || (max ? v > m : v < m))
				m = v;
		}
	} else {
		while (next_num(&w, &v))
			if (!any++ || (max ? v > m : v < m))
				m = v;
	}
	set_num(r, m);
}
F(max) { extreme(r, a, n, 1, 0); }
F(min) { extreme(r, a, n, 0, 0); }
F(maxa) { extreme(r, a, n, 1, 1); }
F(mina) { extreme(r, a, n, 0, 1); }

F(averagea)
{
	struct walk w;
	double s = 0, c = 0;

	walk_start(&w, a, n);
	while (walk(&w)) {
		if (w.it.t == V_ERR)
			bad(w.it.err);
		s += w.it.t == V_STR ? 0 : w.it.v;
		c++;
	}
	if (!c)
		bad(ERR_DIV0);
	else
		set_num(r, s / c);
}

F(product)
{
	struct walk w;
	double p = 1, v;
	int any = 0;

	walk_start(&w, a, n);
	while (next_num(&w, &v)) {
		p *= v;
		any = 1;
	}
	set_num(r, any ? p : 0);
}

F(sumsq)
{
	struct walk w;
	double s = 0, v;

	walk_start(&w, a, n);
	while (next_num(&w, &v))
		s += v * v;
	set_num(r, s);
}

/* the squares of what they differ from their mean */
static double squares(struct val *a, int n, double *count)
{
	struct walk w;
	double v, mean = 0, s = 0, c = 0, d;

	walk_start(&w, a, n);
	while (next_num(&w, &v)) {
		c++;
		d = v - mean;
		mean += d / c;
		s += d * (v - mean);
	}
	*count = c;
	return s;
}
F(devsq) { double c, s = squares(a, n, &c); set_num(r, s); }

static void spread(struct val *r, struct val *a, int n, int less, int root)
{
	double c, s = squares(a, n, &c);

	if (c <= less) {
		bad(ERR_DIV0);
		return;
	}
	s /= c - less;
	set_num(r, root ? sqrt(s) : s);
}
F(var) { spread(r, a, n, 1, 0); }
F(varp) { spread(r, a, n, 0, 0); }
F(stdev) { spread(r, a, n, 1, 1); }
F(stdevp) { spread(r, a, n, 0, 1); }

/* all numbers in order; free() them */
static int by_size(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return x < y ? -1 : x > y;
}

static double *numbers(struct val *a, int n, int *count, int sort)
{
	struct walk w;
	double *d = NULL, v;
	int m = 0, cap = 0;

	walk_start(&w, a, n);
	while (next_num(&w, &v)) {
		GROW(d, m, cap);
		d[m++] = v;
	}
	if (sort && m)
		qsort(d, m, sizeof(*d), by_size);
	*count = m;
	return d;
}

F(median)
{
	int m;
	double *d = numbers(a, n, &m, 1);

	if (!m)
		bad(ERR_NUM);
	else
		set_num(r, m & 1 ? d[m / 2] : (d[m / 2 - 1] + d[m / 2]) / 2);
	free(d);
}

F(mode)
{
	int m, i, k, best = 1;
	double *d = numbers(a, n, &m, 0), *s, v = 0;

	s = xalloc((m + 1) * sizeof(*s));
	if (m)
		memcpy(s, d, m * sizeof(*s));
	qsort(s, m, sizeof(*s), by_size);
	/* of several, the one that comes first */
	for (i = 0; i < m; i = k) {
		for (k = i; k < m && s[k] == s[i]; k++)
			;
		if (k - i > best) {
			best = k - i;
			v = s[i];
		} else if (k - i == best && best > 1) {
			int j;

			for (j = 0; d[j] != v && d[j] != s[i]; j++)
				;
			v = d[j];
		}
	}
	if (best < 2)
		bad(ERR_NA);
	set_num(r, v);
	free(d);
	free(s);
}

static void nth(struct val *r, struct val *a, int large)
{
	int m, k = I(&a[1]);
	double *d = numbers(a, 1, &m, 1);

	if (k < 1 || k > m)
		bad(ERR_NUM);
	else
		set_num(r, d[large ? m - k : k - 1]);
	free(d);
}
F(large) { (void)n; nth(r, a, 1); }
F(small) { (void)n; nth(r, a, 0); }

static void percentile(struct val *r, struct val *a, double p)
{
	int m, i;
	double *d = numbers(a, 1, &m, 1), x;

	if (!m || p < 0 || p > 1) {
		bad(ERR_NUM);
	} else {
		x = p * (m - 1);
		i = (int)x;
		set_num(r, i + 1 < m ? d[i] + (x - i) * (d[i + 1] - d[i]) : d[m - 1]);
	}
	free(d);
}
F(percentile) { (void)n; percentile(r, a, N(&a[1])); }
F(quartile) { (void)n; percentile(r, a, I(&a[1]) / 4.0); }

F(rank)
{
	double x = N(&a[0]), v, less = 0, more = 0;
	int up = HAS(2) && N(&a[2]), found = 0;
	struct walk w;

	walk_start(&w, a + 1, 1);
	while (next_num(&w, &v)) {
		less += v < x;
		more += v > x;
		found |= v == x;
	}
	if (!found)
		bad(ERR_NA);
	set_num(r, 1 + (up ? less : more));
}

static void means(struct val *r, struct val *a, int n, int harmonic)
{
	struct walk w;
	double v, s = 0, c = 0;

	walk_start(&w, a, n);
	while (next_num(&w, &v)) {
		if (v <= 0)
			bad(ERR_NUM);
		else
			s += harmonic ? 1 / v : log(v);
		c++;
	}
	if (!c)
		bad(ERR_NUM);
	if (!ferr)
		set_num(r, harmonic ? c / s : exp(s / c));
}
F(geomean) { means(r, a, n, 0); }
F(harmean) { means(r, a, n, 1); }

F(avedev)
{
	double c, m = sum_of(a, n, &c), s = 0, v;
	struct walk w;

	if (!c) {
		bad(ERR_NUM);
		return;
	}
	m /= c;
	walk_start(&w, a, n);
	while (next_num(&w, &v))
		s += fabs(v - m);
	set_num(r, s / c);
}

/* pairs of two columns: their sums */
struct pairs {
	double n, x, y, xx, yy, xy;
};
static void pairs(struct val *y, struct val *x, struct pairs *p)
{
	int h, w, h2, w2, i, k;
	double mx = 0, my = 0;

	memset(p, 0, sizeof(*p));
	size_of(y, &h, &w);
	size_of(x, &h2, &w2);
	if (h != h2 || w != w2) {
		bad(ERR_NA);
		return;
	}
	clip(y);
	clip(x);
	size_of(y, &h, &w);
	size_of(x, &h2, &w2);
	h = h2 < h ? h2 : h;
	for (i = 0; i < h; i++)
		for (k = 0; k < w; k++) {
			struct item a, b;
			double dx, was = my;

			item_at(x, i, k, &a);
			item_at(y, i, k, &b);
			if (a.t == V_ERR || b.t == V_ERR)
				bad(a.t == V_ERR ? a.err : b.err);
			if (a.t != V_NUM || b.t != V_NUM)
				continue;
			p->n++;
			dx = a.v - mx;
			mx += dx / p->n;
			p->xx += dx * (a.v - mx);
			my += (b.v - my) / p->n;
			p->xy += dx * (b.v - my);
			p->yy += (b.v - was) * (b.v - my);
		}
	p->x = mx;
	p->y = my;
}

static double over(double x, double y)
{
	if (y == 0)
		bad(ERR_DIV0);
	return y == 0 ? 0 : x / y;
}
F(slope) { struct pairs p; (void)n; pairs(&a[0], &a[1], &p); set_num(r, over(p.xy, p.xx)); }
F(intercept)
{
	struct pairs p;

	(void)n;
	pairs(&a[0], &a[1], &p);
	set_num(r, p.y - over(p.xy, p.xx) * p.x);
}
F(correl)
{
	struct pairs p;

	(void)n;
	pairs(&a[0], &a[1], &p);
	set_num(r, over(p.xy, sqrt(p.xx * p.yy)));
}
F(rsq)
{
	struct pairs p;

	(void)n;
	pairs(&a[0], &a[1], &p);
	set_num(r, over(p.xy * p.xy, p.xx * p.yy));
}
F(forecast)
{
	struct pairs p;
	double x = N(&a[0]);

	(void)n;
	pairs(&a[1], &a[2], &p);
	set_num(r, p.y + over(p.xy, p.xx) * (x - p.x));
}
F(covar) { struct pairs p; (void)n; pairs(&a[0], &a[1], &p); set_num(r, over(p.xy, p.n)); }

F(sumproduct)
{
	int h, w, i, k, j, h2, w2;
	double s = 0;

	size_of(&a[0], &h, &w);
	for (j = 1; j < n; j++) {
		size_of(&a[j], &h2, &w2);
		if (h2 != h || w2 != w)
			bad(ERR_VALUE);
	}
	for (j = 0; j < n; j++) {
		clip(&a[j]);
		size_of(&a[j], &h2, &w2);
		if (!j || h2 < h)
			h = h2;
		if (!j || w2 < w)
			w = w2;
	}
	for (i = 0; i < h && !ferr; i++)
		for (k = 0; k < w; k++) {
			double p = 1;

			for (j = 0; j < n; j++) {
				struct item x;

				item_at(&a[j], i, k, &x);
				if (x.t == V_ERR)
					bad(x.err);
				/* TRUE and FALSE count when they were worked out */
				p *= x.t == V_NUM || (x.t == V_BOOL && n == 1) ? x.v : 0;
			}
			s += p;
		}
	set_num(r, s);
}

F(mmult)
{
	int h, w, h2, w2, i, k, j;
	struct arr *o;

	(void)n;
	size_of(&a[0], &h, &w);
	size_of(&a[1], &h2, &w2);
	if (w != h2) {
		bad(ERR_VALUE);
		return;
	}
	o = arr_new(h, w2);
	for (i = 0; i < o->rows; i++)
		for (k = 0; k < o->cols; k++) {
			double s = 0;

			for (j = 0; j < w; j++) {
				struct item x, y;

				item_at(&a[0], i, j, &x);
				item_at(&a[1], j, k, &y);
				if (x.t != V_NUM || y.t != V_NUM)
					bad(ERR_VALUE);
				else
					s += x.v * y.v;
			}
			o->v[i * o->cols + k].t = V_NUM;
			o->v[i * o->cols + k].v = s;
		}
	r->t = V_ARR;
	r->arr = o;
}

F(transpose)
{
	int h, w, i, k;
	struct arr *o;

	(void)n;
	clip(&a[0]);
	size_of(&a[0], &h, &w);
	o = arr_new(w, h);
	for (i = 0; i < o->rows; i++)
		for (k = 0; k < o->cols; k++) {
			struct item *z = &o->v[i * o->cols + k];

			item_at(&a[0], k, i, z);
			if (z->t == V_STR)
				str_get(z->s);
		}
	r->t = V_ARR;
	r->arr = o;
}

/* ---------- what fits a condition ---------- */

struct crit {
	int op;				/* T_EQ ... */
	int t;				/* V_NUM, V_STR, V_BOOL; V_NONE: nothing */
	double v;
	const char *s;
	int n, wild;
};

/* * and ? as in file names, ~ before one that is meant */
static int fits_text(const char *p, const char *pe, const char *s, const char *se)
{
	while (p < pe) {
		int c, d;

		if (*p == '*') {
			while (p < pe && *p == '*')
				p++;
			if (p == pe)
				return 1;
			for (; s <= se; s++)
				if (fits_text(p, pe, s, se))
					return 1;
			return 0;
		}
		if (s >= se)
			return 0;
		if (*p == '?') {
			p++;
			u8_get(&s, se);
			continue;
		}
		if (*p == '~' && p + 1 < pe)
			p++;
		c = u8_get(&p, pe);
		d = u8_get(&s, se);
		if (upper(c) != upper(d))
			return 0;
	}
	return s == se;
}

static void crit_make(struct crit *c, struct val *a)
{
	const char *s;
	int n, f;
	double v;

	memset(c, 0, sizeof(*c));
	c->op = T_EQ;
	scalar(a);
	if (a->t != V_STR) {
		c->t = a->t == V_BOOL ? V_BOOL : V_NUM;
		c->v = N(a);
		return;
	}
	s = S(a, &n);
	if (*s == '=') {
		s++;
	} else if (*s == '<' || *s == '>') {
		c->op = *s == '<' ? T_LT : T_GT;
		s++;
		if (*s == '=') {
			c->op++;
			s++;
		} else if (*s == '>' && c->op == T_LT) {
			c->op = T_NE;
			s++;
		}
	}
	c->s = s;
	c->n = strlen(s);
	c->t = V_STR;
	if (!c->n) {
		c->t = V_NONE;
		return;
	}
	f = read_input(s, &v, &f);
	if (f == C_NUM || f == C_BOOL) {
		c->t = f == C_NUM ? V_NUM : V_BOOL;
		c->v = v;
		return;
	}
	c->wild = strpbrk(s, "*?~") != NULL;
}

static int fits(const struct crit *c, const struct item *i)
{
	int d;

	if (c->t == V_NONE) {
		int empty = i->t == V_NONE || (i->t == V_STR && !i->s->n);

		return c->op == T_NE ? i->t != V_NONE : c->op == T_EQ && empty;
	}
	if (c->t == V_STR) {
		if (i->t != V_STR)
			return c->op == T_NE;
		if (c->wild && (c->op == T_EQ || c->op == T_NE))
			return fits_text(c->s, c->s + c->n, i->s->s, i->s->s + i->s->n) ==
				(c->op == T_EQ);
		d = text_cmp(i->s->s, i->s->n, c->s, c->n);
	} else {
		if (i->t != c->t)
			return c->op == T_NE;
		d = i->v < c->v ? -1 : i->v > c->v;
		if (d && fabs(i->v - c->v) < fabs(c->v) * 3.6e-15)
			d = 0;
	}
	switch (c->op) {
	case T_EQ: return !d;
	case T_NE: return d != 0;
	case T_LT: return d < 0;
	case T_LE: return d <= 0;
	case T_GT: return d > 0;
	}
	return d >= 0;
}

enum { A_SUM, A_AVERAGE, A_COUNT, A_MIN, A_MAX };

/* over the values, where all conditions fit; range, condition, range ... */
static void ifs(struct val *r, struct val *value, struct val *a, int n, int what)
{
	struct crit c[32];
	int i, h, w, h2, w2, m = n / 2;
	double s = 0, k = 0, best = 0;
	struct walk q;

	if (m > 32 || n & 1) {
		bad(ERR_VALUE);
		return;
	}
	size_of(value, &h, &w);
	for (i = 0; i < m; i++) {
		crit_make(&c[i], &a[2 * i + 1]);
		size_of(&a[2 * i], &h2, &w2);
		if (h2 != h || w2 != w || (a[2 * i].t != V_AREA && a[2 * i].t != V_ARR))
			bad(ERR_VALUE);
	}
	if (ferr)
		return;
	if (what == A_COUNT) {
		double all = (double)h * w, seen = 0;
		int empty = 1;
		struct item none = { .t = V_NONE };

		for (i = 0; i < m; i++)
			empty &= fits(&c[i], &none);
		if (m == 1) {
			walk_start(&q, a, 1);
			while (walk(&q)) {
				seen++;
				k += fits(&c[0], &q.it);
			}
		} else {
			int x, y;

			for (i = 0; i < m; i++) {
				clip(&a[2 * i]);
				size_of(&a[2 * i], &h2, &w2);
				if (!i || h2 > h)
					h = h2;
				if (!i || w2 > w)
					w = w2;
			}
			for (y = 0; y < h; y++)
				for (x = 0; x < w; x++) {
					struct item t;

					for (i = 0; i < m; i++) {
						/* a clipped one has nothing there */
						size_of(&a[2 * i], &h2, &w2);
						if (y < h2 && x < w2)
							item_at(&a[2 * i], y, x, &t);
						else
							t = none;
						if (!fits(&c[i], &t))
							break;
					}
					k += i == m;
				}
			seen = (double)h * w;
		}
		if (empty)
			k += all - seen;
		set_num(r, k);
		return;
	}
	if (value->t != V_AREA) {
		bad(ERR_VALUE);
		return;
	}
	walk_start(&q, value, 1);
	while (walk(&q)) {
		if (q.it.t != V_NUM && q.it.t != V_ERR)
			continue;
		for (i = 0; i < m; i++) {
			struct item t;

			item_at(&a[2 * i], q.row - value->a.r0, q.col - value->a.c0, &t);
			if (!fits(&c[i], &t))
				break;
		}
		if (i < m)
			continue;
		if (q.it.t == V_ERR) {
			bad(q.it.err);
			return;
		}
		if (!k || (what == A_MIN ? q.it.v < best : q.it.v > best))
			best = q.it.v;
		s += q.it.v;
		k++;
	}
	if (what == A_AVERAGE && !k)
		bad(ERR_DIV0);
	else
		set_num(r, what == A_SUM ? s : what == A_AVERAGE ? s / k : best);
}

static void one_if(struct val *r, struct val *a, int n, int what)
{
	struct val v = HAS(2) ? a[2] : a[0];
	int h, w;

	/* the values are as big as the condition's area, whatever was written */
	size_of(&a[0], &h, &w);
	if (v.t == V_AREA) {
		v.a.r1 = v.a.r0 + h - 1;
		v.a.c1 = v.a.c0 + w - 1;
	}
	ifs(r, &v, a, 2, what);
}
F(sumif) { one_if(r, a, n, A_SUM); }
F(averageif) { one_if(r, a, n, A_AVERAGE); }
F(countif) { (void)n; ifs(r, &a[0], a, 2, A_COUNT); }
F(countifs) { ifs(r, &a[0], a, n, A_COUNT); }
F(sumifs) { ifs(r, &a[0], a + 1, n - 1, A_SUM); }
F(averageifs) { ifs(r, &a[0], a + 1, n - 1, A_AVERAGE); }
F(maxifs) { ifs(r, &a[0], a + 1, n - 1, A_MAX); }
F(minifs) { ifs(r, &a[0], a + 1, n - 1, A_MIN); }

/* over cells in sight, without other subtotals */
F(subtotal)
{
	static void (*const fn[])(struct val *, struct val *, int) = {
		f_average, f_count, f_counta, f_max, f_min, f_product, f_stdev, f_stdevp,
		f_sum, f_var, f_varp
	};
	int k = I(&a[0]), hid = k > 100, m = 0, cap = 0, i;
	struct walk w;
	struct arr *o;
	struct item *v = NULL;
	struct val q;

	k = hid ? k - 100 : k;
	if (k < 1 || k > 11) {
		bad(ERR_VALUE);
		return;
	}
	walk_start(&w, a + 1, n - 1);
	while (walk(&w)) {
		if (w.cell) {
			struct sheet *s = by_id[w.a[w.i].t == V_AREA ? w.a[w.i].sheet : at_sheet];
			struct rowat *t = row_at(s, w.row);

			if (t && (t->hidden & 2 || (t->hidden && hid)))
				continue;
			if (w.cell->type == C_FORM && w.cell->f->code->t[0] == T_FUNC &&
			    funcs[w.cell->f->code->t[1] | w.cell->f->code->t[2] << 8].fn == f_subtotal)
				continue;
		}
		GROW(v, m, cap);
		v[m++] = w.it;
	}
	o = arr_new(m ? m : 1, 1);
	for (i = 0; i < m && i < o->rows; i++) {
		o->v[i] = v[i];
		if (v[i].t == V_STR)
			str_get(v[i].s);
	}
	free(v);
	memset(&q, 0, sizeof(q));
	q.t = V_ARR;
	q.arr = o;
	fn[k - 1](r, &q, 1);
	val_free(&q);
}

/* ---------- logic ---------- */

static void logic(struct val *r, struct val *a, int n, int what)
{
	struct walk w;
	int all = 1, some = 0, odd = 0, any = 0;

	walk_start(&w, a, n);
	while (walk(&w)) {
		int b;

		if (w.it.t == V_ERR) {
			bad(w.it.err);
			return;
		}
		if (w.it.t == V_STR) {
			struct val t;

			if (!w.direct)
				continue;
			memset(&t, 0, sizeof(t));
			val_item(&t, &w.it);
			b = B(&t);
			val_free(&t);
		} else {
			b = w.it.v != 0;
		}
		any = 1;
		all &= b;
		some |= b;
		odd ^= b;
	}
	if (!any)
		bad(ERR_VALUE);
	set_bool(r, what == 0 ? all : what == 1 ? some : odd);
}
F(and) { logic(r, a, n, 0); }
F(or) { logic(r, a, n, 1); }
F(xor) { logic(r, a, n, 2); }
F(not) { int b = B(&a[0]); (void)n; set_bool(r, !b); }
F(true) { UNUSED; set_bool(r, 1); }
F(false) { UNUSED; set_bool(r, 0); }
F(na) { UNUSED; set_err(r, ERR_NA); }

#define IS_A(name, what) F(name) { (void)n; scalar(&a[0]); set_bool(r, what); }
IS_A(isblank, a[0].t == V_NONE)
IS_A(isnumber, a[0].t == V_NUM)
IS_A(istext, a[0].t == V_STR)
IS_A(isnontext, a[0].t != V_STR)
IS_A(islogical, a[0].t == V_BOOL)
IS_A(iserror, a[0].t == V_ERR)
IS_A(iserr, a[0].t == V_ERR && a[0].err != ERR_NA)
IS_A(isna, a[0].t == V_ERR && a[0].err == ERR_NA)
F(isref) { (void)n; set_bool(r, a[0].t == V_AREA); }
F(iseven) { double x = trunc(N(&a[0])); (void)n; set_bool(r, fmod(x, 2) == 0); }
F(isodd) { double x = trunc(N(&a[0])); (void)n; set_bool(r, fmod(x, 2) != 0); }

F(isformula)
{
	struct cell *c = a[0].t == V_AREA ? cell_at(by_id[a[0].sheet], a[0].a.r0, a[0].a.c0) : NULL;

	(void)n;
	set_bool(r, c && c->type == C_FORM);
}

F(formulatext)
{
	struct cell *c = a[0].t == V_AREA ? cell_at(by_id[a[0].sheet], a[0].a.r0, a[0].a.c0) : NULL;
	struct buf b = { 0 };

	(void)n;
	if (!c || c->type != C_FORM) {
		bad(ERR_NA);
		return;
	}
	cell_edit(by_id[a[0].sheet], a[0].a.r0, a[0].a.c0, &b);
	set_str(r, b.s, b.n);
	buf_free(&b);
}

F(n)
{
	(void)n;
	scalar(&a[0]);
	if (a[0].t == V_ERR)
		bad(a[0].err);
	set_num(r, a[0].t == V_NUM || a[0].t == V_BOOL ? a[0].v : 0);
}

F(t)
{
	(void)n;
	scalar(&a[0]);
	if (a[0].t == V_ERR)
		bad(a[0].err);
	if (a[0].t == V_STR)
		set_str(r, a[0].s->s, a[0].s->n);
	else
		set_str(r, "", 0);
}

F(type)
{
	(void)n;
	if (a[0].t == V_ARR) {
		set_num(r, 64);
		return;
	}
	scalar(&a[0]);
	set_num(r, a[0].t == V_STR ? 2 : a[0].t == V_BOOL ? 4 : a[0].t == V_ERR ? 16 : 1);
}

F(errortype)
{
	(void)n;
	scalar(&a[0]);
	if (a[0].t != V_ERR)
		bad(ERR_NA);
	else
		set_num(r, a[0].err);
}

/* ---------- text ---------- */

F(concatenate)
{
	struct buf b = { 0 };
	struct walk w;

	walk_start(&w, a, n);
	while (walk(&w)) {
		struct val t;
		const char *s;
		int k;

		memset(&t, 0, sizeof(t));
		val_item(&t, &w.it);
		s = S(&t, &k);
		buf_add(&b, s, k);
		val_free(&t);
		if (ferr || b.n > 60000)
			break;
	}
	set_str(r, b.s ? b.s : "", b.n);
	buf_free(&b);
}

F(textjoin)
{
	struct buf b = { 0 };
	struct walk w;
	int dn, skip = B(&a[1]), first = 1, i, h, k, x, y;
	const char *d = S(&a[0], &dn);

	(void)w;
	for (i = 2; i < n && !ferr; i++) {
		clip(&a[i]);
		size_of(&a[i], &h, &k);
		for (y = 0; y < h && !ferr && b.n < 60000; y++)
			for (x = 0; x < k; x++) {
				struct item it;
				struct val t;
				const char *s;
				int m;

				item_at(&a[i], y, x, &it);
				memset(&t, 0, sizeof(t));
				val_item(&t, &it);
				s = S(&t, &m);
				if (m || !skip) {
					if (!first)
						buf_add(&b, d, dn);
					buf_add(&b, s, m);
					first = 0;
				}
				val_free(&t);
			}
	}
	set_str(r, b.s ? b.s : "", b.n);
	buf_free(&b);
}

/* the place of letter k, in bytes */
static int byte_of(const char *s, int n, int k)
{
	const char *p = s, *end = s + n;

	while (k-- > 0 && p < end)
		u8_get(&p, end);
	return p - s;
}

static int letters_in(const char *s, int n)
{
	int i, k = 0;

	for (i = 0; i < n; i++)
		k += (s[i] & 0xC0) != 0x80;
	return k;
}

F(len) { int m; const char *s = S(&a[0], &m); (void)n; set_num(r, letters_in(s, m)); }

F(left)
{
	int m, k = HAS(1) ? I(&a[1]) : 1;
	const char *s = S(&a[0], &m);

	if (k < 0)
		bad(ERR_VALUE);
	set_str(r, s, byte_of(s, m, k));
}

F(right)
{
	int m, k = HAS(1) ? I(&a[1]) : 1, at;
	const char *s = S(&a[0], &m);

	if (k < 0)
		bad(ERR_VALUE);
	at = byte_of(s, m, letters_in(s, m) - k);
	set_str(r, s + at, m - at);
}

F(mid)
{
	int m, at = I(&a[1]), k = I(&a[2]), b;
	const char *s = S(&a[0], &m);

	(void)n;
	if (at < 1 || k < 0) {
		bad(ERR_VALUE);
		return;
	}
	b = byte_of(s, m, at - 1);
	set_str(r, s + b, byte_of(s + b, m - b, k));
}

static int lower(int c)
{
	static const int more[] = { 0x178, 0xFF, 0 };

	if (c < 0x80)
		return c >= 'A' && c <= 'Z' ? c + 32 : c;
	if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x391 && c <= 0x3A9) ||
	    (c >= 0x410 && c <= 0x42F))
		return c + 32;
	if (c == more[0])
		return more[1];
	if (c >= 0x100 && c < 0x178 && upper(c + 1) == c)
		return c + 1;
	return c;
}

static void cases(struct val *r, struct val *a, int what)
{
	int m, in = 0;
	const char *s = S(&a[0], &m), *end = s + m;
	struct buf b = { 0 };

	while (s < end) {
		int c = u8_get(&s, end);
		char o[4];

		c = what == 0 ? upper(c) : what == 1 || in ? lower(c) : upper(c);
		in = is_word(c) && !(c >= '0' && c <= '9');
		buf_add(&b, o, u8_put(o, c));
	}
	set_str(r, b.s ? b.s : "", b.n);
	buf_free(&b);
}
F(upper) { (void)n; cases(r, a, 0); }
F(lower) { (void)n; cases(r, a, 1); }
F(proper) { (void)n; cases(r, a, 2); }

F(trim)
{
	int m, i, k = 0;
	const char *s = S(&a[0], &m);
	char *o = xalloc(m + 1);

	(void)n;
	for (i = 0; i < m; i++)
		if (s[i] != ' ' || (k && o[k - 1] != ' '))
			o[k++] = s[i];
	if (k && o[k - 1] == ' ')
		k--;
	set_str(r, o, k);
	free(o);
}

F(clean)
{
	int m, i, k = 0;
	const char *s = S(&a[0], &m);
	char *o = xalloc(m + 1);

	(void)n;
	for (i = 0; i < m; i++)
		if ((uchar)s[i] >= ' ')
			o[k++] = s[i];
	set_str(r, o, k);
	free(o);
}

static void find(struct val *r, struct val *a, int n, int exact)
{
	int m, k, at = HAS(2) ? I(&a[2]) : 1, i;
	const char *p = S(&a[0], &m), *s = S(&a[1], &k);

	if (at < 1 || at > letters_in(s, k) + 1) {
		bad(ERR_VALUE);
		return;
	}
	for (i = byte_of(s, k, at - 1); i <= k; i++, at++) {
		if (i < k && (s[i] & 0xC0) == 0x80) {
			at--;
			continue;
		}
		if (exact) {
			if (i + m <= k && !memcmp(s + i, p, m))
				break;
		} else {
			/* the pattern, and anything after it */
			char t[300];

			if (m > 290) {
				bad(ERR_VALUE);
				return;
			}
			memcpy(t, p, m);
			t[m] = '*';
			if (fits_text(t, t + m + 1, s + i, s + k))
				break;
		}
	}
	if (i > k)
		bad(ERR_VALUE);
	set_num(r, at);
}
F(find) { find(r, a, n, 1); }
F(search) { find(r, a, n, 0); }

F(substitute)
{
	int m, p, q, i, seen = 0, which = HAS(3) ? I(&a[3]) : 0;
	const char *s = S(&a[0], &m), *from = S(&a[1], &p), *to = S(&a[2], &q);
	struct buf b = { 0 };

	for (i = 0; i < m && !ferr; )
		if (p && i + p <= m && !memcmp(s + i, from, p) && (++seen == which || !which)) {
			buf_add(&b, to, q);
			i += p;
		} else {
			buf_add(&b, s + i++, 1);
		}
	set_str(r, b.s ? b.s : "", b.n);
	buf_free(&b);
}

F(replace)
{
	int m, q, at = I(&a[1]), k = I(&a[2]), b, e;
	const char *s = S(&a[0], &m), *to = S(&a[3], &q);
	struct buf o = { 0 };

	(void)n;
	if (at < 1 || k < 0) {
		bad(ERR_VALUE);
		return;
	}
	b = byte_of(s, m, at - 1);
	e = b + byte_of(s + b, m - b, k);
	buf_add(&o, s, b);
	buf_add(&o, to, q);
	buf_add(&o, s + e, m - e);
	set_str(r, o.s, o.n);
	buf_free(&o);
}

F(rept)
{
	int m, k = I(&a[1]);
	const char *s = S(&a[0], &m);
	struct str *o;

	(void)n;
	if (k < 0 || (long long)k * m > 32767) {
		bad(ERR_VALUE);
		return;
	}
	o = str_room(k * m);
	while (k-- > 0)
		memcpy(o->s + k * m, s, m);
	r->t = V_STR;
	r->s = o;
}

F(text)
{
	char o[400];
	const char *f = S(&a[1], NULL);
	int id = fmt_id(f);

	(void)n;
	scalar(&a[0]);
	if (a[0].t == V_STR) {
		double v;
		int k;

		if (!a[0].s->n || read_input(a[0].s->s, &v, &k) != C_NUM) {
			set_str(r, o, fmt_text(id, a[0].s->s, o, sizeof(o)));
			return;
		}
	}
	set_str(r, o, fmt_num(id, N(&a[0]), o, sizeof(o), NULL));
}

F(value) { double v = N(&a[0]); (void)n; if (a[0].t == V_STR && !a[0].s->n) bad(ERR_VALUE); set_num(r, v); }

F(numbervalue)
{
	int m, i, k = 0;
	const char *s = S(&a[0], &m), *d = HAS(1) ? S(&a[1], NULL) : ".";
	const char *g = HAS(2) ? S(&a[2], NULL) : *d == ',' ? "." : ",";
	char t[100];
	double v = 0;
	int f;

	for (i = 0; i < m && k < 98; i++)
		if (s[i] == *d)
			t[k++] = '.';
		else if (s[i] != ' ' && !strchr(g, s[i]))
			t[k++] = s[i];
	t[k] = 0;
	if (k && read_input(t, &v, &f) != C_NUM)
		bad(ERR_VALUE);
	set_num(r, v);
}

static void fixed(struct val *r, struct val *a, int n, int money)
{
	double x = N(&a[0]);
	int p = HAS(1) ? I(&a[1]) : 2, i;
	int commas = money || !(HAS(2) && B(&a[2]));
	char f[140], o[400];

	x = round_to(x, p);
	i = sprintf(f, "%s%s", money ? "\"$\"" : "", commas ? "#,##0" : "0");
	if (p > 0) {
		f[i++] = '.';
		while (p-- > 0 && i < 40)
			f[i++] = '0';
	}
	f[i] = 0;
	if (money) {
		char m[64];

		strcpy(m, f);
		sprintf(f + i, ";(%s)", m);
	}
	set_str(r, o, fmt_num(fmt_id(f), x, o, sizeof(o), NULL));
}
F(fixed) { fixed(r, a, n, 0); }
F(dollar) { fixed(r, a, n, 1); }

F(char)
{
	int c = I(&a[0]);
	char o[4];

	(void)n;
	if (c < 1 || c > 255)
		bad(ERR_VALUE);
	else
		set_str(r, o, u8_put(o, c));
}

F(unichar)
{
	int c = I(&a[0]);
	char o[4];

	(void)n;
	if (c < 1 || c > 0x10FFFF)
		bad(ERR_VALUE);
	else
		set_str(r, o, u8_put(o, c));
}

F(code)
{
	int m;
	const char *s = S(&a[0], &m);

	(void)n;
	if (!m)
		bad(ERR_VALUE);
	else
		set_num(r, u8_get(&s, s + m));
}

F(exact)
{
	int m, k;
	const char *s = S(&a[0], &m), *t = S(&a[1], &k);

	(void)n;
	set_bool(r, m == k && !memcmp(s, t, m));
}

static void to_base(struct val *r, struct val *a, int n, int base, int least)
{
	double x = floor(N(&a[0]));
	char t[70];
	int i = sizeof(t) - 1, from;

	(void)n;
	if (x < 0 && base != 10) {	/* ten digits' complement */
		x += base == 2 ? 1024 : base == 8 ? 1073741824.0 : 1099511627776.0;
	}
	if (x < 0 || x > 9e15) {
		bad(ERR_NUM);
		return;
	}
	t[i] = 0;
	from = i;
	do {
		int d = (int)fmod(x, base);

		t[--i] = d < 10 ? '0' + d : 'A' + d - 10;
		x = floor(x / base);
	} while (x > 0 && i > 0);
	while (from - i < least && i > 0)
		t[--i] = '0';
	set_str(r, t + i, -1);
}

static void from_base(struct val *r, struct val *a, int base, int sign)
{
	int m, i;
	const char *s = S(&a[0], &m);
	double x = 0;

	for (i = 0; i < m; i++) {
		int c = s[i] | 32, d = s[i] >= '0' && s[i] <= '9' ? s[i] - '0' : c >= 'a' && c <= 'z' ?
			c - 'a' + 10 : 99;

		if (d >= base) {
			bad(ERR_NUM);
			return;
		}
		x = x * base + d;
	}
	if (sign && m == 10 && x >= pow(base, 10) / 2)
		x -= pow(base, 10);
	set_num(r, x);
}
#define PLACES (HAS(1) ? I(&a[1]) : 0)
F(dec2bin) { to_base(r, a, n, 2, PLACES); }
F(dec2oct) { to_base(r, a, n, 8, PLACES); }
F(dec2hex) { to_base(r, a, n, 16, PLACES); }
F(bin2dec) { (void)n; from_base(r, a, 2, 1); }
F(oct2dec) { (void)n; from_base(r, a, 8, 1); }
F(hex2dec) { (void)n; from_base(r, a, 16, 1); }
F(base)
{
	int b = I(&a[1]);

	if (b < 2 || b > 36)
		bad(ERR_NUM);
	else
		to_base(r, a, n, b, HAS(2) ? I(&a[2]) : 0);
}
F(decimal)
{
	int b = I(&a[1]);

	(void)n;
	if (b < 2 || b > 36)
		bad(ERR_NUM);
	else
		from_base(r, a, b, 0);
}

F(roman)
{
	static const struct { int v; const char *s; } d[] = {
		{ 1000, "M" }, { 900, "CM" }, { 500, "D" }, { 400, "CD" }, { 100, "C" },
		{ 90, "XC" }, { 50, "L" }, { 40, "XL" }, { 10, "X" }, { 9, "IX" }, { 5, "V" },
		{ 4, "IV" }, { 1, "I" }
	};
	int x = I(&a[0]), i;
	char o[40] = "";

	(void)n;
	if (x < 0 || x > 3999)
		bad(ERR_VALUE);
	else
		for (i = 0; i < 13; i++)
			for (; x >= d[i].v; x -= d[i].v)
				strcat(o, d[i].s);
	set_str(r, o, -1);
}

/* ---------- dates ---------- */

double seconds_now(void)
{
	time_t t = time(NULL);
	struct tm *m = localtime(&t);

	return date_make(m->tm_year + 1900, m->tm_mon + 1, m->tm_mday) +
		(m->tm_hour * 3600 + m->tm_min * 60 + m->tm_sec) / 86400.0;
}
F(now) { UNUSED; set_num(r, seconds_now()); }
F(today) { UNUSED; set_num(r, floor(seconds_now())); }

/* any month and day: the 13th month is January of the next year */
static double date_any(int y, int m, int d)
{
	m--;
	y += m >= 0 ? m / 12 : -((11 - m) / 12);
	m = ((m % 12) + 12) % 12;
	return date_make(y, m + 1, 1) + d - 1;
}

F(date)
{
	int y = I(&a[0]), m = I(&a[1]), d = I(&a[2]);

	(void)n;
	if (y >= 0 && y < 100)
		y += y < 30 ? 2000 : 1900;
	if (y < 0 || y > 9999)
		bad(ERR_NUM);
	else
		set_num(r, date_any(y, m, d));
}

F(time)
{
	double h = N(&a[0]), m = N(&a[1]), s = N(&a[2]), t = (h * 3600 + m * 60 + s) / 86400;

	(void)n;
	set_num(r, t - floor(t));
}

static void part(struct val *r, struct val *a, int k)
{
	int d[3];
	double v = N(&a[0]);

	if (v < -100000 || v > 3000000) {
		bad(ERR_NUM);
		return;
	}
	date_of(v, &d[0], &d[1], &d[2]);
	set_num(r, d[k]);
}
F(year) { (void)n; part(r, a, 0); }
F(month) { (void)n; part(r, a, 1); }
F(day) { (void)n; part(r, a, 2); }

static void clock_part(struct val *r, struct val *a, int k)
{
	double v = N(&a[0]);
	int s = (int)floor((v - floor(v)) * 86400 + 0.5) % 86400;

	set_num(r, k == 0 ? s / 3600 : k == 1 ? s / 60 % 60 : s % 60);
}
F(hour) { (void)n; clock_part(r, a, 0); }
F(minute) { (void)n; clock_part(r, a, 1); }
F(second) { (void)n; clock_part(r, a, 2); }

F(weekday)
{
	int d = week_day(N(&a[0])), how = HAS(1) ? I(&a[1]) : 1;

	if (how == 1 || how == 17)
		d++;
	else if (how == 2 || how == 11)
		d = d ? d : 7;
	else if (how == 3)
		d = (d + 6) % 7;
	else if (how > 11 && how < 17)
		d = (d + 7 - (how - 10)) % 7 + 1;
	else
		bad(ERR_NUM);
	set_num(r, d);
}

static int iso_week(double v)
{
	int y, m, d;
	double thursday = floor(v) - (week_day(v) + 6) % 7 + 3;

	date_of(thursday, &y, &m, &d);
	return (int)((thursday - date_make(y, 1, 1)) / 7) + 1;
}
F(isoweeknum) { double v = N(&a[0]); (void)n; set_num(r, iso_week(v)); }

F(weeknum)
{
	double v = N(&a[0]), first;
	int y, m, d, how = HAS(1) ? I(&a[1]) : 1, start;

	if (how == 21) {
		set_num(r, iso_week(v));
		return;
	}
	start = how == 1 || how == 17 ? 0 : how == 2 ? 1 : how >= 11 && how < 17 ? how - 10 : 0;
	date_of(v, &y, &m, &d);
	first = date_make(y, 1, 1);
	set_num(r, floor((floor(v) - first + (week_day(first) - start + 7) % 7) / 7) + 1);
}

static void read_when(struct val *r, struct val *a, int day)
{
	double v = 0;
	int f = -1;
	const char *s = S(&a[0], NULL);

	if (!read_date(s, &v, &f))
		bad(ERR_VALUE);
	set_num(r, day ? floor(v) : v - floor(v));
}
F(datevalue) { (void)n; read_when(r, a, 1); }
F(timevalue) { (void)n; read_when(r, a, 0); }

static double month_later(double v, int k, int end)
{
	int y, m, d, z;
	double w;

	date_of(v, &y, &m, &d);
	w = date_any(y, m + k + 1, 0);		/* that month's last day */
	date_of(w, &y, &m, &z);
	return end || d > z ? w : w - z + d;
}
F(edate) { double v = N(&a[0]); int k = I(&a[1]); (void)n; if (!ferr) set_num(r, month_later(v, k, 0)); }
F(eomonth) { double v = N(&a[0]); int k = I(&a[1]); (void)n; if (!ferr) set_num(r, month_later(v, k, 1)); }
F(days) { double x = floor(N(&a[0])), y = floor(N(&a[1])); (void)n; set_num(r, x - y); }

static double days360(double x, double y, int europe)
{
	int y0, m0, d0, y1, m1, d1, z;

	date_of(x, &y0, &m0, &d0);
	date_of(y, &y1, &m1, &d1);
	if (europe) {
		d0 = d0 > 30 ? 30 : d0;
		d1 = d1 > 30 ? 30 : d1;
	} else {
		date_of(month_later(x, 0, 1), &z, &z, &z);
		if (d0 == 31 || (m0 == 2 && d0 == z))
			d0 = 30;
		if (d1 == 31 && d0 >= 30)
			d1 = 30;
	}
	return (y1 - y0) * 360 + (m1 - m0) * 30 + d1 - d0;
}
F(days360) { double x = N(&a[0]), y = N(&a[1]); set_num(r, days360(x, y, HAS(2) && B(&a[2]))); }

F(yearfrac)
{
	double x = floor(N(&a[0])), y = floor(N(&a[1])), t;
	int how = HAS(2) ? I(&a[2]) : 0, y0, y1, m, d;

	if (x > y) {
		t = x;
		x = y;
		y = t;
	}
	switch (how) {
	case 0:
	case 4:
		set_num(r, days360(x, y, how == 4) / 360);
		return;
	case 1:
		date_of(x, &y0, &m, &d);
		date_of(y, &y1, &m, &d);
		if (y0 == y1 || (y1 == y0 + 1 && y <= month_later(x, 12, 0))) {
			/* is there a 29th of February in it? */
			double leap = date_make(y0, 3, 1) - date_make(y0, 2, 28) > 1 ?
				date_make(y0, 2, 29) : date_make(y1, 3, 1) - date_make(y1, 2, 28) > 1 ?
				date_make(y1, 2, 29) : 0;

			t = y0 == y1 ? date_make(y0 + 1, 1, 1) - date_make(y0, 1, 1) :
				leap && leap >= x && leap <= y ? 366 : 365;
		} else {
			t = (date_make(y1 + 1, 1, 1) - date_make(y0, 1, 1)) / (y1 - y0 + 1);
		}
		set_num(r, (y - x) / t);
		return;
	case 2:
		set_num(r, (y - x) / 360);
		return;
	case 3:
		set_num(r, (y - x) / 365);
		return;
	}
	bad(ERR_NUM);
}

F(datedif)
{
	double x = floor(N(&a[0])), y = floor(N(&a[1]));
	const char *u = S(&a[2], NULL);
	int y0, m0, d0, y1, m1, d1, k;

	(void)n;
	if (x > y) {
		bad(ERR_NUM);
		return;
	}
	date_of(x, &y0, &m0, &d0);
	date_of(y, &y1, &m1, &d1);
	k = (y1 - y0) * 12 + m1 - m0 - (d1 < d0);
	if (!strcasecmp(u, "d"))
		set_num(r, y - x);
	else if (!strcasecmp(u, "m"))
		set_num(r, k);
	else if (!strcasecmp(u, "y"))
		set_num(r, k / 12);
	else if (!strcasecmp(u, "ym"))
		set_num(r, k % 12);
	else if (!strcasecmp(u, "md"))
		set_num(r, y - month_later(x, k, 0));
	else if (!strcasecmp(u, "yd"))
		set_num(r, y - month_later(x, k / 12 * 12, 0));
	else
		bad(ERR_NUM);
}

static int is_free(double v, struct val *off)
{
	int d = week_day(v);
	struct walk w;

	if (d == 0 || d == 6)
		return 1;
	if (!off)
		return 0;
	walk_start(&w, off, 1);
	while (walk(&w))
		if (w.it.t == V_NUM && floor(w.it.v) == v)
			return 1;
	return 0;
}

F(networkdays)
{
	double x = floor(N(&a[0])), y = floor(N(&a[1])), t, c = 0;
	int back = x > y;

	if (back) {
		t = x;
		x = y;
		y = t;
	}
	if (y - x > 200000)
		bad(ERR_NUM);
	for (; x <= y && !ferr; x++)
		c += !is_free(x, HAS(2) ? &a[2] : NULL);
	set_num(r, back ? -c : c);
}

F(workday)
{
	double x = floor(N(&a[0]));
	int k = I(&a[1]), d = k < 0 ? -1 : 1;

	if (k > 100000 || k < -100000)
		bad(ERR_NUM);
	for (k = abs(k); k > 0 && !ferr; ) {
		x += d;
		k -= !is_free(x, HAS(2) ? &a[2] : NULL);
	}
	set_num(r, x);
}

F(easter)
{
	int y = I(&a[0]), g, c, h, i, j;

	(void)n;
	if (y < 1583 || y > 9956) {
		bad(ERR_NUM);
		return;
	}
	g = y % 19;
	c = y / 100;
	h = (c - c / 4 - (8 * c + 13) / 25 + 19 * g + 15) % 30;
	i = h - h / 28 * (1 - 29 / (h + 1) * ((21 - g) / 11));
	j = (y + y / 4 + i + 2 - c + c / 4) % 7;
	set_num(r, date_make(y, 3, 28) + i - j);
}

/* ---------- looking up ---------- */

/* where in the first row or column it is; how 0: exactly, 1: the last one that
 * isn't bigger, -1: the last one that isn't smaller; by its order */
static int look(struct val *what, struct val *in, int down, int len, int how)
{
	struct item x, y;
	int i, lo, hi, best = -1;
	struct crit c;

	scalar(what);
	if (what->t == V_ERR) {
		bad(what->err);
		return -1;
	}
	item_at(what, 0, 0, &x);
	if (x.t == V_NONE) {
		x.t = V_NUM;
		x.v = 0;
	}
	if (!how) {
		c.wild = 0;
		if (x.t == V_STR && strpbrk(x.s->s, "*?~")) {
			c.op = T_EQ;
			c.t = V_STR;
			c.s = x.s->s;
			c.n = x.s->n;
			c.wild = 1;
		}
		if (down && in->t == V_AREA) {	/* only cells that are there */
			struct val one = *in;
			struct walk w;

			one.a.c1 = one.a.c0;
			one.a.r1 = one.a.r0 + len - 1;
			walk_start(&w, &one, 1);
			while (walk(&w))
				if (w.it.t == x.t && w.it.t != V_ERR &&
				    (c.wild ? fits(&c, &w.it) : !item_cmp(&x, &w.it)))
					return w.row - in->a.r0;
			return -1;
		}
		for (i = 0; i < len; i++) {
			if (!item_at(in, down ? i : 0, down ? 0 : i, &y) || y.t != x.t || y.t == V_ERR)
				continue;
			if (c.wild ? fits(&c, &y) : !item_cmp(&x, &y))
				return i;
		}
		return -1;
	}
	for (lo = 0, hi = len - 1; lo <= hi; ) {
		int m = (lo + hi) / 2, k = m, d;

		/* cells of another kind are stepped over */
		while (k <= hi && (!item_at(in, down ? k : 0, down ? 0 : k, &y) || y.t != x.t))
			k++;
		if (k > hi) {
			hi = m - 1;
			continue;
		}
		d = item_cmp(&y, &x) * how;
		if (d <= 0) {
			best = k;
			lo = k + 1;
		} else {
			hi = m - 1;
		}
	}
	return best;
}

/* the cell itself, or its value from a table */
static void give(struct val *r, struct val *from, int row, int col)
{
	struct item i;

	if (from->t == V_AREA) {
		*r = *from;
		r->a.r0 = r->a.r1 = from->a.r0 + row;
		r->a.c0 = r->a.c1 = from->a.c0 + col;
		return;
	}
	item_at(from, row, col, &i);
	val_item(r, &i);
}

static void xlook(struct val *r, struct val *a, int n, int down)
{
	int h, w, k = I(&a[2]), i, near = !HAS(3) ? n < 4 : B(&a[3]);

	size_of(&a[1], &h, &w);
	if (k < 1)
		bad(ERR_VALUE);
	else if (k > (down ? w : h))
		bad(ERR_REF);
	if (ferr)
		return;
	{
		struct val t = a[1];

		clip(&t);
		size_of(&t, &h, &w);
		i = look(&a[0], &t, down, down ? h : w, near);
	}
	if (i < 0)
		bad(ERR_NA);
	else
		give(r, &a[1], down ? i : k - 1, down ? k - 1 : i);
}
F(vlookup) { xlook(r, a, n, 1); }
F(hlookup) { xlook(r, a, n, 0); }

F(match)
{
	int h, w, i, how = HAS(2) ? I(&a[2]) : 1;

	size_of(&a[1], &h, &w);
	if (h > 1 && w > 1) {
		bad(ERR_NA);
		return;
	}
	clip(&a[1]);
	i = w == 1;
	size_of(&a[1], &h, &w);
	i = look(&a[0], &a[1], i, h > w ? h : w, how > 0 ? 1 : how < 0 ? -1 : 0);
	if (i < 0)
		bad(ERR_NA);
	set_num(r, i + 1);
}

F(lookup)
{
	int h, w, i, down;
	struct val *res = &a[1];

	size_of(&a[1], &h, &w);
	down = h >= w;
	clip(&a[1]);
	size_of(&a[1], &h, &w);
	i = look(&a[0], &a[1], down, down ? h : w, 1);
	if (i < 0) {
		bad(ERR_NA);
		return;
	}
	if (HAS(2)) {
		res = &a[2];
		size_of(res, &h, &w);
		down = h >= w;
		give(r, res, down ? i : 0, down ? 0 : i);
	} else {
		give(r, res, down ? i : h - 1, down ? w - 1 : i);
	}
}

F(xlookup)
{
	int h, w, i, down, how = HAS(4) ? I(&a[4]) : 0, h2, w2;
	struct val t = a[1];

	size_of(&a[1], &h, &w);
	size_of(&a[2], &h2, &w2);
	down = h >= w;
	if (down ? h != h2 : w != w2) {
		bad(ERR_VALUE);
		return;
	}
	clip(&t);
	size_of(&t, &h, &w);
	i = look(&a[0], &t, down, down ? h : w, 0);
	if (i < 0 && (how == 1 || how == -1) && !ferr) {
		/* the next bigger or smaller one, in any order */
		struct item x, y, best = { .t = V_NONE };
		int k;

		item_at(&a[0], 0, 0, &x);
		for (k = 0; k < (down ? h : w); k++) {
			if (!item_at(&t, down ? k : 0, down ? 0 : k, &y) || y.t != x.t ||
			    item_cmp(&y, &x) * how < 0)
				continue;
			if (i < 0 || item_cmp(&y, &best) * how < 0) {
				i = k;
				best = y;
			}
		}
	}
	if (ferr)
		return;
	if (i < 0) {
		if (HAS(3))
			give(r, &a[3], 0, 0);
		else
			bad(ERR_NA);
	} else {
		give(r, &a[2], down ? i : 0, down ? 0 : i);
		if (a[2].t == V_AREA) {		/* the whole row of the result */
			if (down)
				r->a.c1 = a[2].a.c1;
			else
				r->a.r1 = a[2].a.r1;
		}
	}
}

F(index)
{
	int h, w, row = HAS(1) ? I(&a[1]) : 0, col = HAS(2) ? I(&a[2]) : 0;

	size_of(&a[0], &h, &w);
	if (n < 3 && h == 1 && w > 1) {
		col = row;
		row = 1;
	}
	if (row < 0 || col < 0 || row > h || col > w) {
		bad(ERR_REF);
		return;
	}
	if (a[0].t == V_AREA) {
		*r = a[0];
		if (row)
			r->a.r0 = r->a.r1 = a[0].a.r0 + row - 1;
		if (col)
			r->a.c0 = r->a.c1 = a[0].a.c0 + col - 1;
		return;
	}
	if ((row || h == 1) && (col || w == 1)) {
		give(r, &a[0], row ? row - 1 : 0, col ? col - 1 : 0);
	} else {
		struct arr *o = arr_new(row ? 1 : h, col ? 1 : w);
		int i, k;

		for (i = 0; i < o->rows; i++)
			for (k = 0; k < o->cols; k++) {
				struct item *z = &o->v[i * o->cols + k];

				item_at(&a[0], row ? row - 1 : i, col ? col - 1 : k, z);
				if (z->t == V_STR)
					str_get(z->s);
			}
		r->t = V_ARR;
		r->arr = o;
	}
}

F(offset)
{
	int dr = I(&a[1]), dc = I(&a[2]), h, w;

	if (a[0].t != V_AREA) {
		bad(ERR_VALUE);
		return;
	}
	size_of(&a[0], &h, &w);
	if (HAS(3))
		h = I(&a[3]);
	if (HAS(4))
		w = I(&a[4]);
	*r = a[0];
	r->a.r0 += dr;
	r->a.c0 += dc;
	r->a.r1 = r->a.r0 + h - 1;
	r->a.c1 = r->a.c0 + w - 1;
	if (h < 1 || w < 1 || r->a.r0 < 0 || r->a.c0 < 0 || r->a.r1 >= MAXROW || r->a.c1 >= MAXCOL) {
		r->t = V_NONE;
		bad(ERR_REF);
	}
}

F(indirect)
{
	const char *s = S(&a[0], NULL);

	(void)n;
	r->sheet = at_sheet;
	if (read_area(s, &r->a, &r->sheet)) {
		r->t = V_AREA;
	} else {
		int k = name_find(s, strlen(s), at_sheet);
		struct ref f;

		if (k >= 0 && (names[k].code->t[0] == T_AREA || names[k].code->t[0] == T_REF) &&
		    ref_get(names[k].code->t, &f, 0, 0)) {
			r->t = V_AREA;
			r->a = (struct area){ f.r0, f.c0, f.r1, f.c1 };
			if (f.sheet != OWN)
				r->sheet = f.sheet;
		} else {
			bad(ERR_REF);
		}
	}
}

static void place(struct val *r, struct val *a, int n, int col)
{
	int i, k;

	if (!n) {
		set_num(r, (col ? at_col : at_row) + 1);
	} else if (a[0].t != V_AREA) {
		bad(ERR_VALUE);
	} else if (col ? a[0].a.c1 > a[0].a.c0 : a[0].a.r1 > a[0].a.r0) {
		struct arr *o;

		clip(&a[0]);
		size_of(&a[0], &i, &k);
		o = arr_new(col ? 1 : i, col ? k : 1);
		for (i = 0; i < o->rows * o->cols; i++) {
			o->v[i].t = V_NUM;
			o->v[i].v = (col ? a[0].a.c0 : a[0].a.r0) + i + 1;
		}
		r->t = V_ARR;
		r->arr = o;
	} else {
		set_num(r, (col ? a[0].a.c0 : a[0].a.r0) + 1);
	}
}
F(row) { place(r, a, n, 0); }
F(column) { place(r, a, n, 1); }
F(rows) { int h, w; (void)n; size_of(&a[0], &h, &w); set_num(r, h); }
F(columns) { int h, w; (void)n; size_of(&a[0], &h, &w); set_num(r, w); }

F(sheet)
{
	set_num(r, sheet_index(n && a[0].t == V_AREA ? a[0].sheet : at_sheet) + 1);
}
F(sheets) { UNUSED; set_num(r, nsheets); }

F(address)
{
	int row = I(&a[0]), col = I(&a[1]), how = HAS(2) ? I(&a[2]) : 1;
	char t[24];
	const char *s = HAS(4) ? S(&a[4], NULL) : NULL;
	struct buf o = { 0 };

	if (row < 1 || row > MAXROW || col < 1 || col > MAXCOL || how < 1 || how > 4) {
		bad(ERR_VALUE);
		return;
	}
	if (HAS(3) && !N(&a[3]))
		snprintf(t, sizeof(t), "R%dC%d", row, col);
	else
		ref_name(t, row - 1, col - 1, (how < 3 ? RF_ROW0 : 0) | (how & 1 ? RF_COL0 : 0));
	if (s) {
		sheet_quote(s, &o);
		buf_add(&o, "!", 1);
	}
	buf_add(&o, t, -1);
	set_str(r, o.s, o.n);
	buf_free(&o);
}

F(hyperlink)
{
	struct val *q = HAS(1) ? &a[1] : &a[0];

	scalar(q);
	*r = *q;
	if (q->t == V_STR)
		str_get(q->s);
}

/* ---------- money ---------- */

/* what is paid each time for pv now and fv at the end */
static double pmt(double rate, double k, double pv, double fv, int start)
{
	double q;

	if (rate == 0)
		return over(-(pv + fv), k);
	q = pow(1 + rate, k);
	return -(pv * q + fv) * rate / ((q - 1) * (start ? 1 + rate : 1));
}

static double fv(double rate, double k, double p, double pv, int start)
{
	double q;

	if (rate == 0)
		return -(pv + p * k);
	q = pow(1 + rate, k);
	return -(pv * q + p * (start ? 1 + rate : 1) * (q - 1) / rate);
}

F(pmt)
{
	double rate = N(&a[0]), k = N(&a[1]), pv = N(&a[2]);

	set_num(r, pmt(rate, k, pv, OPT(3, 0), OPT(4, 0) != 0));
}
F(fv)
{
	double rate = N(&a[0]), k = N(&a[1]), p = OPT(2, 0);

	set_num(r, fv(rate, k, p, OPT(3, 0), OPT(4, 0) != 0));
}
F(pv)
{
	double rate = N(&a[0]), k = N(&a[1]), p = OPT(2, 0), f = OPT(3, 0), q;
	int start = OPT(4, 0) != 0;

	if (rate == 0) {
		set_num(r, -(f + p * k));
		return;
	}
	q = pow(1 + rate, k);
	set_num(r, -(f + p * (start ? 1 + rate : 1) * (q - 1) / rate) / q);
}
F(nper)
{
	double rate = N(&a[0]), p = N(&a[1]), pv = N(&a[2]), f = OPT(3, 0);
	int start = OPT(4, 0) != 0;

	if (rate == 0) {
		set_num(r, over(-(pv + f), p));
		return;
	}
	p *= start ? 1 + rate : 1;
	pv = (p - f * rate) / (p + pv * rate);
	if (!(pv > 0))
		bad(ERR_NUM);
	else
		set_num(r, log(pv) / log(1 + rate));
}

static double ipmt(double rate, double at, double k, double pv, double f, int start)
{
	double p = pmt(rate, k, pv, f, start), v;

	if (at < 1 || at > k) {
		bad(ERR_NUM);
		return 0;
	}
	if (start && at == 1)
		return 0;
	v = fv(rate, at - 1, p, pv, start) * rate;
	return start ? v / (1 + rate) : v;
}
F(ipmt)
{
	double rate = N(&a[0]), at = N(&a[1]), k = N(&a[2]), pv = N(&a[3]);

	set_num(r, ipmt(rate, at, k, pv, OPT(4, 0), OPT(5, 0) != 0));
}
F(ppmt)
{
	double rate = N(&a[0]), at = N(&a[1]), k = N(&a[2]), pv = N(&a[3]), f = OPT(4, 0);
	int start = OPT(5, 0) != 0;

	set_num(r, pmt(rate, k, pv, f, start) - ipmt(rate, at, k, pv, f, start));
}

static void cumulated(struct val *r, struct val *a, int interest)
{
	double rate = N(&a[0]), k = N(&a[1]), pv = N(&a[2]), s = 0, i, p;
	int from = I(&a[3]), to = I(&a[4]), start = N(&a[5]) != 0;

	if (rate <= 0 || from < 1 || to < from || to > k || pv <= 0) {
		bad(ERR_NUM);
		return;
	}
	p = pmt(rate, k, pv, 0, start);
	for (; from <= to; from++) {
		i = ipmt(rate, from, k, pv, 0, start);
		s += interest ? i : p - i;
	}
	set_num(r, s);
}
F(cumipmt) { (void)n; cumulated(r, a, 1); }
F(cumprinc) { (void)n; cumulated(r, a, 0); }

F(rate)
{
	double k = N(&a[0]), p = N(&a[1]), pv = N(&a[2]), f = OPT(3, 0), x = OPT(5, 0.1);
	int start = OPT(4, 0) != 0, i;

	if (k <= 0)
		bad(ERR_NUM);
	for (i = 0; i < 100 && !ferr; i++) {
		double y = -fv(x, k, p, pv, start) + f, h = fabs(x) * 1e-6 + 1e-9;
		double d = (-fv(x + h, k, p, pv, start) + f - y) / h, z;

		if (d == 0)
			break;
		z = x - y / d;
		if (z <= -1)
			z = (x - 1) / 2;
		if (fabs(z - x) < 1e-11) {
			set_num(r, z);
			return;
		}
		x = z;
	}
	bad(ERR_NUM);
}

F(npv)
{
	double rate = N(&a[0]), v, s = 0, q = 1;
	struct walk w;

	if (rate == -1)
		bad(ERR_DIV0);
	walk_start(&w, a + 1, n - 1);
	while (next_num(&w, &v)) {
		q *= 1 + rate;
		s += v / q;
	}
	set_num(r, s);
}

/* the rate at which it all comes to nothing; when[] in years, or NULL */
static double zero_rate(const double *d, const double *when, int m, double x)
{
	int i, t;

	for (t = 0; t < 100; t++) {
		double y = 0, s = 0, z;

		for (i = 0; i < m; i++) {
			double e = when ? when[i] : i, q = pow(1 + x, e);

			y += d[i] / q;
			s -= e * d[i] / (q * (1 + x));
		}
		if (s == 0)
			break;
		z = x - y / s;
		if (z <= -1)
			z = (x - 1) / 2;
		if (fabs(z - x) < 1e-10)
			return z;
		x = z;
	}
	bad(ERR_NUM);
	return 0;
}

F(irr)
{
	int m;
	double x = OPT(1, 0.1), *d = numbers(a, 1, &m, 0);

	set_num(r, m ? zero_rate(d, NULL, m, x) : (bad(ERR_NUM), 0));
	free(d);
}

static void dated(struct val *r, struct val *a, double x, int find)
{
	int m, k, i;
	double *d = numbers(a, 1, &m, 0), *t = numbers(a + 1, 1, &k, 0), s = 0;

	if (m != k || !m) {
		bad(ERR_NUM);
	} else {
		for (i = m - 1; i >= 0; i--)
			t[i] = (t[i] - t[0]) / 365;
		if (find) {
			s = zero_rate(d, t, m, x);
		} else {
			for (i = 0; i < m; i++)
				s += d[i] / pow(1 + x, t[i]);
		}
		set_num(r, s);
	}
	free(d);
	free(t);
}
F(xirr) { dated(r, a, OPT(2, 0.1), 1); }
F(xnpv) { double x = N(&a[0]); (void)n; dated(r, a + 1, x, 0); }

F(effect) { double x = N(&a[0]), k = floor(N(&a[1])); (void)n; set_num(r, pow(1 + over(x, k), k) - 1); }
F(nominal) { double x = N(&a[0]), k = floor(N(&a[1])); (void)n; set_num(r, k * (pow(1 + x, over(1, k)) - 1)); }
F(sln) { double c = N(&a[0]), s = N(&a[1]), l = N(&a[2]); (void)n; set_num(r, over(c - s, l)); }
F(syd)
{
	double c = N(&a[0]), s = N(&a[1]), l = N(&a[2]), p = N(&a[3]);

	(void)n;
	set_num(r, over((c - s) * (l - p + 1) * 2, l * (l + 1)));
}
F(ddb)
{
	double c = N(&a[0]), s = N(&a[1]), l = N(&a[2]), p = N(&a[3]), f = OPT(4, 2), v = c, d = 0;
	int i;

	if (l <= 0 || p < 1 || p > l)
		bad(ERR_NUM);
	for (i = 1; i <= p && !ferr; i++) {
		d = v * f / l;
		if (v - d < s)
			d = v > s ? v - s : 0;
		v -= d;
	}
	set_num(r, d);
}

/* ---------- how likely ---------- */

static double below(double x)			/* the normal distribution */
{
	return erfc(-x / sqrt(2)) / 2;
}
static double bell(double x)
{
	return exp(-x * x / 2) / sqrt(2 * M_PI);
}

static double below_inverse(double p)
{
	double x, lo = -40, hi = 40;
	int i;

	if (p <= 0 || p >= 1) {
		bad(ERR_NUM);
		return 0;
	}
	for (i = 0; i < 30; i++) {		/* near it, then Newton */
		x = (lo + hi) / 2;
		if (below(x) < p)
			lo = x;
		else
			hi = x;
	}
	x = (lo + hi) / 2;
	for (i = 0; i < 4 && bell(x) > 0; i++)
		x -= (below(x) - p) / bell(x);
	return x;
}
F(normdist)
{
	double x = N(&a[0]), m = N(&a[1]), s = N(&a[2]);
	int all = B(&a[3]);

	(void)n;
	if (s <= 0)
		bad(ERR_NUM);
	else
		set_num(r, all ? below((x - m) / s) : bell((x - m) / s) / s);
}
F(normsdist) { double x = N(&a[0]); set_num(r, HAS(1) && !B(&a[1]) ? bell(x) : below(x)); }
F(norminv) { double p = N(&a[0]), m = N(&a[1]), s = N(&a[2]); (void)n; set_num(r, m + s * below_inverse(p)); }
F(normsinv) { double p = N(&a[0]); (void)n; set_num(r, below_inverse(p)); }

F(binomdist)
{
	double k = floor(N(&a[0])), m = floor(N(&a[1])), p = N(&a[2]), s = 0, i;
	int all = B(&a[3]);

	(void)n;
	if (k < 0 || k > m || p < 0 || p > 1)
		bad(ERR_NUM);
	for (i = all ? 0 : k; i <= k && !ferr; i++)
		s += combin(m, i) * pow(p, i) * pow(1 - p, m - i);
	set_num(r, s);
}
F(poisson)
{
	double k = floor(N(&a[0])), m = N(&a[1]), t, s, i;
	int all = B(&a[2]);

	(void)n;
	if (k < 0 || m < 0) {
		bad(ERR_NUM);
		return;
	}
	t = s = exp(-m);
	for (i = 1; i <= k; i++) {
		t *= m / i;
		s += t;
	}
	set_num(r, all ? s : t);
}
F(expondist)
{
	double x = N(&a[0]), l = N(&a[1]);
	int all = B(&a[2]);

	(void)n;
	if (x < 0 || l <= 0)
		bad(ERR_NUM);
	set_num(r, all ? 1 - exp(-l * x) : l * exp(-l * x));
}
F(standardize) { double x = N(&a[0]), m = N(&a[1]), s = N(&a[2]); (void)n; set_num(r, over(x - m, s)); }

/* ---------- all of them ---------- */

const char func_kind[] = "mslrtdfi";
const char *const func_kinds[] = {
	"Math", "Statistics", "Logic", "Look Up", "Text", "Date and Time", "Money", "Information"
};

#define VOL	FN_VOLATILE
#define TAB	FN_ARRAY
#define MAP	FN_MAP
#define MS	FN_MS
#define NEW	FN_NEW

const struct func funcs[] = {
	/* calc.c does these itself: their order is that of L_IF and so on */
	{ "IF", 1, 3, FN_LAZY, NULL, 'l', "condition, then, else", "One or the other value" },
	{ "IFERROR", 2, 2, FN_LAZY, NULL, 'l', "value, instead", "Something else when it is an error" },
	{ "IFNA", 2, 2, FN_LAZY | NEW, NULL, 'l', "value, instead", "Something else when it is #N/A" },
	{ "CHOOSE", 2, 250, FN_LAZY, NULL, 'r', "number, value 1, value 2, ...", "The value with that number" },
	{ "IFS", 2, 250, FN_LAZY | MS, NULL, 'l', "condition, value, ...", "The value of the first condition that is true" },
	{ "SWITCH", 3, 250, FN_LAZY | MS, NULL, 'l', "value, case, result, ..., otherwise", "The result of the case that is equal" },

	{ "SUM", 1, 250, 0, f_sum, 'm', "numbers, ...", "Adds them up" },
	{ "SUMIF", 2, 3, 0, f_sumif, 'm', "area, condition, numbers", "Adds up where the condition is met, such as \">5\"" },
	{ "SUMIFS", 3, 250, 0, f_sumifs, 'm', "numbers, area, condition, ...", "Adds up where all conditions are met" },
	{ "SUMPRODUCT", 1, 250, TAB, f_sumproduct, 'm', "area, area, ...", "Multiplies the areas cell by cell and adds that up" },
	{ "SUMSQ", 1, 250, 0, f_sumsq, 'm', "numbers, ...", "The sum of the squares" },
	{ "PRODUCT", 1, 250, 0, f_product, 'm', "numbers, ...", "Multiplies them" },
	{ "SUBTOTAL", 2, 250, 0, f_subtotal, 'm', "function, area", "9 is the sum, 1 the average: only of rows in sight" },
	{ "ABS", 1, 1, MAP, f_abs, 'm', "number", "Without its sign" },
	{ "SIGN", 1, 1, MAP, f_sign, 'm', "number", "1, 0 or -1" },
	{ "INT", 1, 1, MAP, f_int, 'm', "number", "Down to a whole number" },
	{ "TRUNC", 1, 2, MAP, f_rounddown, 'm', "number, places", "Cuts off the digits" },
	{ "ROUND", 1, 2, MAP, f_round, 'm', "number, places", "Rounds to so many places" },
	{ "ROUNDUP", 1, 2, MAP, f_roundup, 'm', "number, places", "Rounds away from 0" },
	{ "ROUNDDOWN", 1, 2, MAP, f_rounddown, 'm', "number, places", "Rounds towards 0" },
	{ "MROUND", 2, 2, MAP, f_mround, 'm', "number, step", "Rounds to a multiple of the step" },
	{ "CEILING", 1, 3, MAP, f_ceiling, 'm', "number, step", "Up to the next multiple of the step" },
	{ "FLOOR", 1, 3, MAP, f_floor, 'm', "number, step", "Down to the next multiple of the step" },
	{ "CEILING.MATH", 1, 3, MAP | MS, f_ceilingmath, 'm', "number, step", "Up to the next multiple of the step" },
	{ "FLOOR.MATH", 1, 3, MAP | MS, f_floormath, 'm', "number, step", "Down to the next multiple of the step" },
	{ "EVEN", 1, 1, MAP, f_even, 'm', "number", "Away from 0 to an even number" },
	{ "ODD", 1, 1, MAP, f_odd, 'm', "number", "Away from 0 to an odd number" },
	{ "MOD", 2, 2, MAP, f_mod, 'm', "number, divisor", "What is left after dividing" },
	{ "QUOTIENT", 2, 2, MAP, f_quotient, 'm', "number, divisor", "The whole part of a division" },
	{ "SQRT", 1, 1, MAP, f_sqrt, 'm', "number", "The square root" },
	{ "SQRTPI", 1, 1, MAP, f_sqrtpi, 'm', "number", "The square root of it times pi" },
	{ "POWER", 2, 2, MAP, f_power, 'm', "number, exponent", "Also number^exponent" },
	{ "EXP", 1, 1, MAP, f_exp, 'm', "number", "e to that power" },
	{ "LN", 1, 1, MAP, f_ln, 'm', "number", "The natural logarithm" },
	{ "LOG", 1, 2, MAP, f_log, 'm', "number, base", "The logarithm to a base; 10 if there is none" },
	{ "LOG10", 1, 1, MAP, f_log10, 'm', "number", "The logarithm to the base 10" },
	{ "FACT", 1, 1, MAP, f_fact, 'm', "number", "The factorial" },
	{ "COMBIN", 2, 2, MAP, f_combin, 'm', "number, chosen", "How many ways to choose some of them" },
	{ "PERMUT", 2, 2, MAP, f_permut, 'm', "number, chosen", "The same, when their order counts" },
	{ "GCD", 1, 250, 0, f_gcd, 'm', "numbers, ...", "The greatest common divisor" },
	{ "LCM", 1, 250, 0, f_lcm, 'm', "numbers, ...", "The least common multiple" },
	{ "PI", 0, 0, 0, f_pi, 'm', "", "3.14159..." },
	{ "SIN", 1, 1, MAP, f_sin, 'm', "angle", "The angle is in radians: SIN(RADIANS(30))" },
	{ "COS", 1, 1, MAP, f_cos, 'm', "angle", "" },
	{ "TAN", 1, 1, MAP, f_tan, 'm', "angle", "" },
	{ "ASIN", 1, 1, MAP, f_asin, 'm', "number", "The angle in radians" },
	{ "ACOS", 1, 1, MAP, f_acos, 'm', "number", "The angle in radians" },
	{ "ATAN", 1, 1, MAP, f_atan, 'm', "number", "The angle in radians" },
	{ "ATAN2", 2, 2, MAP, f_atan2, 'm', "x, y", "The angle to that place" },
	{ "SINH", 1, 1, MAP, f_sinh, 'm', "number", "" },
	{ "COSH", 1, 1, MAP, f_cosh, 'm', "number", "" },
	{ "TANH", 1, 1, MAP, f_tanh, 'm', "number", "" },
	{ "ASINH", 1, 1, MAP, f_asinh, 'm', "number", "" },
	{ "ACOSH", 1, 1, MAP, f_acosh, 'm', "number", "" },
	{ "ATANH", 1, 1, MAP, f_atanh, 'm', "number", "" },
	{ "DEGREES", 1, 1, MAP, f_degrees, 'm', "radians", "" },
	{ "RADIANS", 1, 1, MAP, f_radians, 'm', "degrees", "" },
	{ "RAND", 0, 0, VOL, f_rand, 'm', "", "A random number from 0 to 1" },
	{ "RANDBETWEEN", 2, 2, VOL, f_randbetween, 'm', "from, to", "A random whole number" },
	{ "MMULT", 2, 2, TAB, f_mmult, 'm', "area, area", "The product of two matrices" },
	{ "DEC2BIN", 1, 2, MAP, f_dec2bin, 'm', "number, digits", "" },
	{ "DEC2OCT", 1, 2, MAP, f_dec2oct, 'm', "number, digits", "" },
	{ "DEC2HEX", 1, 2, MAP, f_dec2hex, 'm', "number, digits", "" },
	{ "BIN2DEC", 1, 1, MAP, f_bin2dec, 'm', "digits", "" },
	{ "OCT2DEC", 1, 1, MAP, f_oct2dec, 'm', "digits", "" },
	{ "HEX2DEC", 1, 1, MAP, f_hex2dec, 'm', "digits", "" },
	{ "BASE", 2, 3, MAP | NEW, f_base, 'm', "number, base, digits", "The number to that base" },
	{ "DECIMAL", 2, 2, MAP | NEW, f_decimal, 'm', "digits, base", "The number that is written to that base" },
	{ "ROMAN", 1, 2, MAP, f_roman, 'm', "number", "In Roman digits" },

	{ "AVERAGE", 1, 250, 0, f_average, 's', "numbers, ...", "Their mean" },
	{ "AVERAGEA", 1, 250, 0, f_averagea, 's', "values, ...", "Their mean; a text counts as 0" },
	{ "AVERAGEIF", 2, 3, 0, f_averageif, 's', "area, condition, numbers", "The mean where the condition is met" },
	{ "AVERAGEIFS", 3, 250, 0, f_averageifs, 's', "numbers, area, condition, ...", "The mean where all conditions are met" },
	{ "COUNT", 1, 250, 0, f_count, 's', "values, ...", "How many are numbers" },
	{ "COUNTA", 1, 250, 0, f_counta, 's', "values, ...", "How many aren't empty" },
	{ "COUNTBLANK", 1, 1, 0, f_countblank, 's', "area", "How many are empty" },
	{ "COUNTIF", 2, 2, 0, f_countif, 's', "area, condition", "How many meet the condition, such as \"yes\"" },
	{ "COUNTIFS", 2, 250, 0, f_countifs, 's', "area, condition, ...", "How many meet all conditions" },
	{ "MIN", 1, 250, 0, f_min, 's', "numbers, ...", "The smallest" },
	{ "MAX", 1, 250, 0, f_max, 's', "numbers, ...", "The biggest" },
	{ "MINA", 1, 250, 0, f_mina, 's', "values, ...", "The smallest; a text counts as 0" },
	{ "MAXA", 1, 250, 0, f_maxa, 's', "values, ...", "The biggest; a text counts as 0" },
	{ "MINIFS", 3, 250, MS, f_minifs, 's', "numbers, area, condition, ...", "The smallest where all conditions are met" },
	{ "MAXIFS", 3, 250, MS, f_maxifs, 's', "numbers, area, condition, ...", "The biggest where all conditions are met" },
	{ "MEDIAN", 1, 250, 0, f_median, 's', "numbers, ...", "The one in the middle" },
	{ "MODE", 1, 250, 0, f_mode, 's', "numbers, ...", "The one that is there most often" },
	{ "MODE.SNGL", 1, 250, MS, f_mode, 's', "numbers, ...", "The one that is there most often" },
	{ "LARGE", 2, 2, 0, f_large, 's', "numbers, n", "The biggest but n - 1" },
	{ "SMALL", 2, 2, 0, f_small, 's', "numbers, n", "The smallest but n - 1" },
	{ "RANK", 2, 3, 0, f_rank, 's', "number, numbers, up", "Its place among them" },
	{ "RANK.EQ", 2, 3, MS, f_rank, 's', "number, numbers, up", "Its place among them" },
	{ "PERCENTILE", 2, 2, 0, f_percentile, 's', "numbers, part", "Below it is that part of them" },
	{ "PERCENTILE.INC", 2, 2, MS, f_percentile, 's', "numbers, part", "Below it is that part of them" },
	{ "QUARTILE", 2, 2, 0, f_quartile, 's', "numbers, 1 to 3", "Below it is that many quarters of them" },
	{ "QUARTILE.INC", 2, 2, MS, f_quartile, 's', "numbers, 1 to 3", "Below it is that many quarters of them" },
	{ "STDEV", 1, 250, 0, f_stdev, 's', "numbers, ...", "The standard deviation, from a sample" },
	{ "STDEV.S", 1, 250, MS, f_stdev, 's', "numbers, ...", "The standard deviation, from a sample" },
	{ "STDEVP", 1, 250, 0, f_stdevp, 's', "numbers, ...", "The standard deviation, of all there are" },
	{ "STDEV.P", 1, 250, MS, f_stdevp, 's', "numbers, ...", "The standard deviation, of all there are" },
	{ "VAR", 1, 250, 0, f_var, 's', "numbers, ...", "The variance, from a sample" },
	{ "VAR.S", 1, 250, MS, f_var, 's', "numbers, ...", "The variance, from a sample" },
	{ "VARP", 1, 250, 0, f_varp, 's', "numbers, ...", "The variance, of all there are" },
	{ "VAR.P", 1, 250, MS, f_varp, 's', "numbers, ...", "The variance, of all there are" },
	{ "AVEDEV", 1, 250, 0, f_avedev, 's', "numbers, ...", "How far they are from their mean" },
	{ "DEVSQ", 1, 250, 0, f_devsq, 's', "numbers, ...", "The squares of that, added up" },
	{ "GEOMEAN", 1, 250, 0, f_geomean, 's', "numbers, ...", "The geometric mean" },
	{ "HARMEAN", 1, 250, 0, f_harmean, 's', "numbers, ...", "The harmonic mean" },
	{ "CORREL", 2, 2, TAB, f_correl, 's', "area, area", "How much they go together, -1 to 1" },
	{ "COVAR", 2, 2, TAB, f_covar, 's', "area, area", "The covariance" },
	{ "SLOPE", 2, 2, TAB, f_slope, 's', "y, x", "Of the straight line through them" },
	{ "INTERCEPT", 2, 2, TAB, f_intercept, 's', "y, x", "Where that line is at 0" },
	{ "RSQ", 2, 2, TAB, f_rsq, 's', "y, x", "How well the line fits, 0 to 1" },
	{ "FORECAST", 3, 3, TAB, f_forecast, 's', "x, y, x", "Where that line is at x" },
	{ "STANDARDIZE", 3, 3, MAP, f_standardize, 's', "number, mean, deviation", "" },
	{ "NORMDIST", 4, 4, MAP, f_normdist, 's', "x, mean, deviation, all below", "The normal distribution" },
	{ "NORM.DIST", 4, 4, MAP | MS, f_normdist, 's', "x, mean, deviation, all below", "The normal distribution" },
	{ "NORMSDIST", 1, 1, MAP, f_normsdist, 's', "x", "The same for mean 0 and deviation 1" },
	{ "NORM.S.DIST", 2, 2, MAP | MS, f_normsdist, 's', "x, all below", "The same for mean 0 and deviation 1" },
	{ "NORMINV", 3, 3, MAP, f_norminv, 's', "part, mean, deviation", "x, when that part is below it" },
	{ "NORM.INV", 3, 3, MAP | MS, f_norminv, 's', "part, mean, deviation", "x, when that part is below it" },
	{ "NORMSINV", 1, 1, MAP, f_normsinv, 's', "part", "" },
	{ "NORM.S.INV", 1, 1, MAP | MS, f_normsinv, 's', "part", "" },
	{ "BINOMDIST", 4, 4, MAP, f_binomdist, 's', "hits, tries, chance, up to", "How likely that many hits are" },
	{ "BINOM.DIST", 4, 4, MAP | MS, f_binomdist, 's', "hits, tries, chance, up to", "How likely that many hits are" },
	{ "POISSON", 3, 3, MAP, f_poisson, 's', "number, mean, up to", "" },
	{ "POISSON.DIST", 3, 3, MAP | MS, f_poisson, 's', "number, mean, up to", "" },
	{ "EXPONDIST", 3, 3, MAP, f_expondist, 's', "x, lambda, up to", "" },
	{ "EXPON.DIST", 3, 3, MAP | MS, f_expondist, 's', "x, lambda, up to", "" },

	{ "AND", 1, 250, TAB, f_and, 'l', "condition, ...", "Are all of them true?" },
	{ "OR", 1, 250, TAB, f_or, 'l', "condition, ...", "Is one of them true?" },
	{ "XOR", 1, 250, TAB | NEW, f_xor, 'l', "condition, ...", "Is an odd number of them true?" },
	{ "NOT", 1, 1, MAP, f_not, 'l', "condition", "The opposite" },
	{ "TRUE", 0, 0, 0, f_true, 'l', "", "" },
	{ "FALSE", 0, 0, 0, f_false, 'l', "", "" },

	{ "VLOOKUP", 3, 4, TAB, f_vlookup, 'r', "value, area, column, near", "Finds the value in the area's first column and gives that column of its row. FALSE at the end: only the same" },
	{ "HLOOKUP", 3, 4, TAB, f_hlookup, 'r', "value, area, row, near", "The same with the first row" },
	{ "XLOOKUP", 3, 6, TAB | MS, f_xlookup, 'r', "value, area, results, if none", "The result beside the value" },
	{ "LOOKUP", 2, 3, TAB, f_lookup, 'r', "value, area, results", "The same in an area that is in order" },
	{ "MATCH", 2, 3, TAB, f_match, 'r', "value, area, 0", "The value's place in the area. 0: only the same" },
	{ "INDEX", 1, 3, TAB, f_index, 'r', "area, row, column", "The cell at that place in the area" },
	{ "OFFSET", 3, 5, VOL, f_offset, 'r', "cell, rows, columns, height, width", "The area so far from the cell" },
	{ "INDIRECT", 1, 2, VOL, f_indirect, 'r', "text", "The cell with that name: \"A1\"" },
	{ "ROW", 0, 1, 0, f_row, 'r', "cell", "Its row's number" },
	{ "COLUMN", 0, 1, 0, f_column, 'r', "cell", "Its column's number" },
	{ "ROWS", 1, 1, 0, f_rows, 'r', "area", "How many rows it has" },
	{ "COLUMNS", 1, 1, 0, f_columns, 'r', "area", "How many columns it has" },
	{ "ADDRESS", 2, 5, 0, f_address, 'r', "row, column, 1 to 4, 1, sheet", "The cell's name as a text" },
	{ "TRANSPOSE", 1, 1, TAB, f_transpose, 'r', "area", "Rows become columns" },
	{ "HYPERLINK", 1, 2, 0, f_hyperlink, 'r', "address, text", "" },
	{ "SHEET", 0, 1, NEW, f_sheet, 'r', "cell", "Its sheet's number" },
	{ "SHEETS", 0, 0, NEW, f_sheets, 'r', "", "How many sheets there are" },

	{ "CONCATENATE", 1, 250, 0, f_concatenate, 't', "text, ...", "Puts them together; also text&text" },
	{ "CONCAT", 1, 250, MS, f_concatenate, 't', "text, ...", "Puts them together, areas too" },
	{ "TEXTJOIN", 3, 250, MS, f_textjoin, 't', "between, skip empty, text, ...", "Puts them together with something between" },
	{ "LEFT", 1, 2, MAP, f_left, 't', "text, letters", "Its first letters" },
	{ "RIGHT", 1, 2, MAP, f_right, 't', "text, letters", "Its last letters" },
	{ "MID", 3, 3, MAP, f_mid, 't', "text, from, letters", "Letters from the middle" },
	{ "LEN", 1, 1, MAP, f_len, 't', "text", "How many letters it has" },
	{ "FIND", 2, 3, MAP, f_find, 't', "what, text, from", "Where it stands in the text" },
	{ "SEARCH", 2, 3, MAP, f_search, 't', "what, text, from", "The same; capitals don't matter, * and ? stand for any" },
	{ "SUBSTITUTE", 3, 4, MAP, f_substitute, 't', "text, old, new, which", "Another text in place of the old one" },
	{ "REPLACE", 4, 4, MAP, f_replace, 't', "text, from, letters, new", "Another text at that place" },
	{ "UPPER", 1, 1, MAP, f_upper, 't', "text", "IN CAPITALS" },
	{ "LOWER", 1, 1, MAP, f_lower, 't', "text", "in small letters" },
	{ "PROPER", 1, 1, MAP, f_proper, 't', "text", "Each Word With A Capital" },
	{ "TRIM", 1, 1, MAP, f_trim, 't', "text", "Without spaces around and between" },
	{ "CLEAN", 1, 1, MAP, f_clean, 't', "text", "Without letters that can't be seen" },
	{ "REPT", 2, 2, MAP, f_rept, 't', "text, times", "Again and again" },
	{ "TEXT", 2, 2, MAP, f_text, 't', "number, format", "The number as a text, such as \"0.00\"" },
	{ "VALUE", 1, 1, MAP, f_value, 't', "text", "The number that the text is" },
	{ "NUMBERVALUE", 1, 3, MAP | NEW, f_numbervalue, 't', "text, point, comma", "The same, with other signs" },
	{ "FIXED", 1, 3, MAP, f_fixed, 't', "number, places, no commas", "The number as a text with so many places" },
	{ "DOLLAR", 1, 2, MAP, f_dollar, 't', "number, places", "The number as an amount" },
	{ "CHAR", 1, 1, MAP, f_char, 't', "number", "The letter with that number" },
	{ "CODE", 1, 1, MAP, f_code, 't', "text", "The first letter's number" },
	{ "UNICHAR", 1, 1, MAP | NEW, f_unichar, 't', "number", "" },
	{ "UNICODE", 1, 1, MAP | NEW, f_code, 't', "text", "" },
	{ "EXACT", 2, 2, MAP, f_exact, 't', "text, text", "Are they the same, capitals too?" },
	{ "T", 1, 1, MAP, f_t, 't', "value", "The value if it is a text" },

	{ "TODAY", 0, 0, VOL | FN_DATE, f_today, 'd', "", "The date" },
	{ "NOW", 0, 0, VOL | FN_DATE | FN_TIME, f_now, 'd', "", "The date and the time" },
	{ "DATE", 3, 3, MAP | FN_DATE, f_date, 'd', "year, month, day", "That day" },
	{ "TIME", 3, 3, MAP | FN_TIME, f_time, 'd', "hour, minute, second", "That time" },
	{ "YEAR", 1, 1, MAP, f_year, 'd', "date", "" },
	{ "MONTH", 1, 1, MAP, f_month, 'd', "date", "1 to 12" },
	{ "DAY", 1, 1, MAP, f_day, 'd', "date", "1 to 31" },
	{ "HOUR", 1, 1, MAP, f_hour, 'd', "time", "" },
	{ "MINUTE", 1, 1, MAP, f_minute, 'd', "time", "" },
	{ "SECOND", 1, 1, MAP, f_second, 'd', "time", "" },
	{ "WEEKDAY", 1, 2, MAP, f_weekday, 'd', "date, 2", "1 is Sunday; with 2, Monday" },
	{ "WEEKNUM", 1, 2, MAP, f_weeknum, 'd', "date, 1", "The number of its week" },
	{ "ISOWEEKNUM", 1, 1, MAP | NEW, f_isoweeknum, 'd', "date", "The same as in Europe" },
	{ "DATEVALUE", 1, 1, MAP | FN_DATE, f_datevalue, 'd', "text", "The date that the text is" },
	{ "TIMEVALUE", 1, 1, MAP | FN_TIME, f_timevalue, 'd', "text", "The time that the text is" },
	{ "EDATE", 2, 2, MAP | FN_DATE, f_edate, 'd', "date, months", "So many months later" },
	{ "EOMONTH", 2, 2, MAP | FN_DATE, f_eomonth, 'd', "date, months", "That month's last day" },
	{ "DAYS", 2, 2, MAP | NEW, f_days, 'd', "end, start", "The days between" },
	{ "DAYS360", 2, 3, MAP, f_days360, 'd', "start, end", "The same with months of 30 days" },
	{ "DATEDIF", 3, 3, MAP, f_datedif, 'd', "start, end, unit", "\"y\", \"m\" or \"d\": the years, months or days between" },
	{ "YEARFRAC", 2, 3, MAP, f_yearfrac, 'd', "start, end, 1", "The years between, with a part" },
	{ "NETWORKDAYS", 2, 3, 0, f_networkdays, 'd', "start, end, days off", "The working days between" },
	{ "WORKDAY", 2, 3, FN_DATE, f_workday, 'd', "start, days, days off", "So many working days later" },
	{ "EASTERSUNDAY", 1, 1, MAP | FN_DATE, f_easter, 'd', "year", "" },

	{ "PMT", 3, 5, MAP | FN_MONEY, f_pmt, 'f', "rate, times, loan", "What has to be paid each time. The rate is for one time: 5%/12" },
	{ "PV", 2, 5, MAP | FN_MONEY, f_pv, 'f', "rate, times, payment", "What the payments are worth now" },
	{ "FV", 2, 5, MAP | FN_MONEY, f_fv, 'f', "rate, times, payment, now", "What it will be worth at the end" },
	{ "NPER", 3, 5, MAP, f_nper, 'f', "rate, payment, loan", "How many times have to be paid" },
	{ "RATE", 3, 6, MAP | FN_PCT, f_rate, 'f', "times, payment, loan", "The rate for one time" },
	{ "IPMT", 4, 6, MAP | FN_MONEY, f_ipmt, 'f', "rate, which, times, loan", "The interest in that payment" },
	{ "PPMT", 4, 6, MAP | FN_MONEY, f_ppmt, 'f', "rate, which, times, loan", "What that payment takes off the loan" },
	{ "CUMIPMT", 6, 6, FN_MONEY, f_cumipmt, 'f', "rate, times, loan, from, to, 0", "The interest in several payments" },
	{ "CUMPRINC", 6, 6, FN_MONEY, f_cumprinc, 'f', "rate, times, loan, from, to, 0", "What several take off the loan" },
	{ "NPV", 2, 250, FN_MONEY, f_npv, 'f', "rate, amounts, ...", "What later amounts are worth now" },
	{ "IRR", 1, 2, FN_PCT, f_irr, 'f', "amounts", "The rate at which they come to nothing" },
	{ "XNPV", 3, 3, FN_MONEY, f_xnpv, 'f', "rate, amounts, dates", "NPV with the days of the amounts" },
	{ "XIRR", 2, 3, FN_PCT, f_xirr, 'f', "amounts, dates", "IRR with the days of the amounts" },
	{ "EFFECT", 2, 2, MAP | FN_PCT, f_effect, 'f', "rate, times a year", "The rate with interest on interest" },
	{ "NOMINAL", 2, 2, MAP | FN_PCT, f_nominal, 'f', "rate, times a year", "And back" },
	{ "SLN", 3, 3, MAP | FN_MONEY, f_sln, 'f', "cost, rest, life", "What it loses each year" },
	{ "SYD", 4, 4, MAP | FN_MONEY, f_syd, 'f', "cost, rest, life, year", "The same, more at first" },
	{ "DDB", 4, 5, MAP | FN_MONEY, f_ddb, 'f', "cost, rest, life, year", "The same, a part of what is left" },

	{ "ISBLANK", 1, 1, MAP, f_isblank, 'i', "cell", "Is it empty?" },
	{ "ISNUMBER", 1, 1, MAP, f_isnumber, 'i', "value", "Is it a number?" },
	{ "ISTEXT", 1, 1, MAP, f_istext, 'i', "value", "Is it a text?" },
	{ "ISNONTEXT", 1, 1, MAP, f_isnontext, 'i', "value", "" },
	{ "ISLOGICAL", 1, 1, MAP, f_islogical, 'i', "value", "Is it TRUE or FALSE?" },
	{ "ISERROR", 1, 1, MAP, f_iserror, 'i', "value", "Is it an error?" },
	{ "ISERR", 1, 1, MAP, f_iserr, 'i', "value", "Is it an error but not #N/A?" },
	{ "ISNA", 1, 1, MAP, f_isna, 'i', "value", "Is it #N/A?" },
	{ "ISREF", 1, 1, 0, f_isref, 'i', "value", "Is it a cell?" },
	{ "ISEVEN", 1, 1, MAP, f_iseven, 'i', "number", "" },
	{ "ISODD", 1, 1, MAP, f_isodd, 'i', "number", "" },
	{ "ISFORMULA", 1, 1, NEW, f_isformula, 'i', "cell", "Is there a formula in it?" },
	{ "FORMULATEXT", 1, 1, NEW, f_formulatext, 'i', "cell", "Its formula as a text" },
	{ "NA", 0, 0, 0, f_na, 'i', "", "#N/A, for something that isn't known" },
	{ "N", 1, 1, MAP, f_n, 'i', "value", "The value if it is a number" },
	{ "TYPE", 1, 1, 0, f_type, 'i', "value", "1 a number, 2 a text, 4 TRUE or FALSE, 16 an error" },
	{ "ERROR.TYPE", 1, 1, 0, f_errortype, 'i', "error", "The error's number" },
};
const int nfuncs = sizeof(funcs) / sizeof(funcs[0]);

int func_find(const char *s, int n, int how)
{
	static const char *const before[] = {
		"_xlfn.", "_xlws.", "COM.MICROSOFT.", "ORG.LIBREOFFICE.", "ORG.OPENOFFICE.", "COM.SUN.STAR.",
		"LEGACY."
	};
	static short place[64];		/* where a search begins, by the hash */
	static short next[sizeof(funcs) / sizeof(funcs[0])];
	static int ready;
	unsigned i, h;
	int k;

	if (!ready) {
		for (i = 0; i < 64; i++)
			place[i] = -1;
		for (k = nfuncs - 1; k >= 0; k--) {
			const char *q = funcs[k].name;

			h = (q[0] * 5 + q[strlen(q) - 1] * 3 + strlen(q)) & 63;
			next[k] = place[h];
			place[h] = k;
		}
		ready = 1;
	}
	if (how != P_USER || (n > 6 && *s == '_'))
		for (i = 0; i < sizeof(before) / sizeof(before[0]); i++) {
			int m = strlen(before[i]);

			if (n > m && !strncasecmp(s, before[i], m)) {
				s += m;
				n -= m;
			}
		}
	if (n < 1)
		return -1;
	h = ((s[0] & 0xDF) * 5 + (s[n - 1] >= 'a' ? s[n - 1] & 0xDF : s[n - 1]) * 3 + n) & 63;
	for (k = place[h]; k >= 0; k = next[k])
		if (!strncasecmp(funcs[k].name, s, n) && !funcs[k].name[n])
			return k;
	return -1;
}
