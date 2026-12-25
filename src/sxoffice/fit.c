/*
 * fit.c - puts the strokes of a small letter on whole pixels (fit.h).
 *
 * On paper the upright strokes of a small letter are about a pixel wide and
 * stand anywhere, so most of them fall on two pixels, and both get grey: the
 * text looks blurred, on the laptop's screen above all. So the strokes are
 * looked up in the outline, made a whole number of pixels wide and moved to
 * the nearest whole pixel. What lies between two of them is stretched or
 * pressed a little. Only curves and slants have grey edges then. The same is
 * done from below to the top, for the bars of e, t and H.
 *
 * It is a small version of what FreeType's autofitter does.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "fit.h"

struct edge {				/* a straight piece of an outline, or */
	int at;				/* where a curve turns round */
	int a, b;			/* from there to there, the other way */
	int way;
};
#define MAXEDGE	80
#define MAXPOINT	1000			/* no letter has more in one outline */
static struct edge edges[2][MAXEDGE];
static int nedges[2], em;
static int skip;			/* accents: see fit_start() */
static long long area;			/* its sign: which way outlines turn */

void fit_start(int upem, int top)
{
	em = upem;
	skip = top;
	nedges[0] = nedges[1] = 0;
	area = 0;
}

/* which way the outline goes to the next point, if it is straight enough */
static int way_of(int along, int across)
{
	if (!along || abs(across) * 14 > abs(along))
		return 0;
	return along > 0 ? 1 : -1;
}

#define ACROSS(p)	(up ? (p)->y : (p)->x)
#define ALONG(p)	(up ? (p)->x : (p)->y)

void fit_add(const struct point *t, int n)
{
	static signed char way[2][MAXPOINT + 1];
	int up, i;

	if (n < 3 || n > MAXPOINT)
		return;
	for (i = 0; i < n; i++) {
		const struct point *a = &t[i], *b = &t[i + 1 < n ? i + 1 : 0];

		/* the first one is taken away, or it would be too much */
		area += (a->x - t->x) * (b->y - t->y) - (b->x - t->x) * (a->y - t->y);
		way[0][i] = way_of(b->y - a->y, b->x - a->x);
		way[1][i] = way_of(b->x - a->x, b->y - a->y);
	}
	for (up = 0; up < 2; up++) {
		const signed char *w = way[up];
		int start = 0, k, m;

		/* not in the middle of an edge */
		while (start < n && w[start] && w[start] == w[start ? start - 1 : n - 1])
			start++;
		for (i = 0; i < n; i = k) {
			const struct point *p;
			int at = start + i, lo, hi, a, b;

			if (at >= n)
				at -= n;
			k = i + 1;
			if (!w[at])
				continue;
			lo = hi = ACROSS(&t[at]);
			a = b = ALONG(&t[at]);
			for (m = at; ; k++) {
				if (++m == n)
					m = 0;
				p = &t[m];
				if (ACROSS(p) < lo) lo = ACROSS(p);
				if (ACROSS(p) > hi) hi = ACROSS(p);
				if (ALONG(p) < a) a = ALONG(p);
				if (ALONG(p) > b) b = ALONG(p);
				if (k >= n || w[m] != w[at])
					break;
			}
			if (!up && (a >= skip || b <= 0))
				continue;
			if (nedges[up] < MAXEDGE && (b - a) * 25 > em)
				edges[up][nedges[up]++] =
					(struct edge){ (lo + hi) / 2, a, b, w[at] };
		}
	}
}

/* there are few, and mostly they are in order already */
static void sort(struct edge *e, int n)
{
	int i, k;

	for (i = 1; i < n; i++) {
		struct edge x = e[i];

		for (k = i; k && (e[k - 1].at > x.at || (e[k - 1].at == x.at && e[k - 1].a > x.a)); k--)
			e[k] = e[k - 1];
		e[k] = x;
	}
}

static int scale(int v, int mul)
{
	return (int)(((long long)v * mul + 32768) >> 16);
}

static int whole(int v)
{
	return (v + 128) & ~255;
}

/* the edge, at least so long, that is nearest on the other side of the ink */
static int other_side(const struct edge *e, int n, int i, int low, int least)
{
	int step = e[i].way == low ? 1 : -1, k;

	for (k = i + step; k >= 0 && k < n; k += step) {
		int a = e[k].a > e[i].a ? e[k].a : e[i].a;
		int b = e[k].b < e[i].b ? e[k].b : e[i].b;

		if (e[k].way != e[i].way && e[k].at != e[i].at && e[k].b - e[k].a >= least &&
		    (b - a) * 25 >= em)
			return k;
	}
	return -1;
}

int fit_at(const struct fit *f, int v)
{
	const struct knot *k = f->k;
	int i;

	if (!f->n)
		return scale(v, f->mul);
	if (v <= k[0].from)
		return k[0].to + scale(v - k[0].from, f->mul);
	for (i = 1; i < f->n; i++)
		if (v <= k[i].from)
			return k[i - 1].to + (int)((long long)(v - k[i - 1].from) *
				(k[i].to - k[i - 1].to) / (k[i].from - k[i - 1].from));
	return k[i - 1].to + scale(v - k[i - 1].from, f->mul);
}

/* a knot more, in its place; one that is there already stays as it is */
static void tie(struct fit *f, int from, int to)
{
	int i, k;

	for (i = 0; i < f->n && f->k[i].from < from; i++)
		;
	if (f->n == MAXKNOT || (i < f->n && f->k[i].from == from))
		return;
	/* the order must stay the same */
	if (i > 0 && to < f->k[i - 1].to)
		to = f->k[i - 1].to;
	if (i < f->n && to > f->k[i].to)
		to = f->k[i].to;
	for (k = f->n++; k > i; k--)
		f->k[k] = f->k[k - 1];
	f->k[i] = (struct knot){ from, to };
}

static int usual, bold;			/* a stroke's width, 1/256 pixel */

/* How wide a stroke gets: 1 pixel as long as it can be, but 2 in bold letters.
 * Those that are about as wide as the font's usual one get what that gets, or
 * some letters looked bold and others not. */
static int stroke(int w)
{
	if (!usual)			/* no room for more */
		return 256;
	if (abs(w - usual) * 3 < usual)
		w = usual;
	else if (bold && w * 3 < usual * 2)	/* a thin one of a bold letter */
		return w < 256 + 166 ? 256 : whole(w);
	if (bold && w < 512)
		return 512;
	return w < 256 + 166 ? 256 : whole(w);
}

int fit_stroke(int up)
{
	struct fit f;
	int i;

	fit_knots(&f, up, 65536, NULL, 0, 0, 0);	/* sorts the edges */
	/* the first one that isn't as wide as the letter */
	for (i = 0; i < nedges[up]; i++) {
		int way = area > 0 ? -1 : 1, k;

		if (edges[up][i].way != (up ? -way : way))
			continue;
		k = other_side(edges[up], nedges[up], i, up ? -way : way, em / 10);
		if (k >= 0 && (edges[up][k].at - edges[up][i].at) * 4 < em)
			return edges[up][k].at - edges[up][i].at;
	}
	return 0;
}

static const struct zone *zone_of(const struct zone *z, int nz, int v)
{
	int i;

	for (i = 0; i < nz; i++)
		if (z[i].round < 0 ? v <= z[i].from && v >= z[i].from + z[i].round :
		    v >= z[i].from && v <= z[i].from + z[i].round)
			return &z[i];
	return NULL;
}

/* what is open stays open: the least place for an edge at from, a pixel past
 * the one below or left of it */
static int apart(const struct fit *f, int from, int to)
{
	int i;

	for (i = f->n - 1; i >= 0 && f->k[i].from >= from; i--)
		;
	if (i >= 0 && scale(from - f->k[i].from, f->mul) > 100 && to < f->k[i].to + 256)
		to = f->k[i].to + 256;
	return to;
}

void fit_knots(struct fit *f, int up, int mul, const struct zone *z, int nz, int std, int heavy)
{
	struct edge *e = edges[up];
	struct { int l, r, w, c, to; } s[MAXEDGE / 2];
	int a = -em, b = 2 * em;		/* where all of them are */
	int n = nedges[up], low = area > 0 ? -1 : 1, ns = 0, i, k, shift = 0;
	int least = em / 10;
	struct fit base;

	if (up)
		low = -low;
	usual = std ? scale(std, mul) : 256;
	bold = heavy;
	f->n = 0;
	f->mul = mul;
	for (i = 0; i < nz; i++) {
		tie(f, z[i].from, z[i].to);
		tie(f, z[i].from + z[i].round, z[i].to);
	}
	base = *f;
	sort(e, n);
	for (i = 0; i < n && !up; i++)		/* a full stop has only short ones */
		if (e[i].b - e[i].a >= least)
			break;
	if (up || i == n)
		least = em / 25;
	for (i = 0; i < n; i++) {
		if (e[i].way != low || e[i].b - e[i].a < least)
			continue;
		k = other_side(e, n, i, low, least);
		if (k < 0 || other_side(e, n, k, low, least) != i)
			continue;
		if (ns && s[ns - 1].l == e[i].at && s[ns - 1].r == e[k].at)
			continue;
		if (ns == MAXEDGE / 2)
			break;
		s[ns].l = e[i].at;
		s[ns].r = e[k].at;
		s[ns].w = scale(e[k].at - e[i].at, mul);
		if (e[i].a > a) a = e[i].a;
		if (e[i].b < b) b = e[i].b;
		s[ns].c = (fit_at(&base, e[i].at) + fit_at(&base, e[k].at)) / 2;
		ns++;
	}
	/* no room for so many wide ones, as in the m of a typewriter's bold */
	if (!up && ns > 2 && a < b && ns * stroke(s[1].w) + (ns - 1) * 256 >
	    scale(s[ns - 1].r - s[0].l, mul) + 128)
		usual = bold = 0;
	for (i = 0; i < ns; i++) {
		const struct zone *lo = zone_of(z, nz, s[i].l), *hi = zone_of(z, nz, s[i].r);
		int w = stroke(s[i].w), to;

		if (lo && hi)			/* as high as the letter: no bar */
			continue;
		if (lo || hi) {
			int far = lo ? s[i].r : s[i].l;

			if (s[i].w >= 3 * 256)	/* the other end by itself */
				to = whole(fit_at(&base, far));
			else
				to = lo ? lo->to + w : hi->to - w;
			if (hi)
				to = apart(f, far, to);
			tie(f, far, to);
			continue;
		}
		to = whole(s[i].c + shift - w / 2);
		if (f->n)
			to = apart(f, s[i].l, to);
		if (!i && !up)
			shift = to + w / 2 - s[i].c;
		/* an m: both of its arches are as wide */
		if (i == 2 && ns == 3 && !up && a < b &&
		    abs((s[2].c - s[1].c) - (s[1].c - s[0].c)) < 50) {
			int d = whole((s[2].c - s[0].c) / 2);

			s[1].to = s[0].to + d;
			to = s[1].to + d;
			f->n = 0;
			tie(f, s[0].l, s[0].to);
			tie(f, s[0].r, s[0].to + stroke(s[0].w));
			tie(f, s[1].l, s[1].to);
			tie(f, s[1].r, s[1].to + stroke(s[1].w));
		}
		s[i].to = to;
		tie(f, s[i].l, to);
		tie(f, s[i].r, to + w);
	}
}
