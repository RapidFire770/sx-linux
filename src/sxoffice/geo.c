/*
 * geo.c - the outlines of shapes: points along the edge, which a surface or
 * a PDF fills and draws lines through.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "deck.h"

const struct geo_name geo_names[NGEO] = {
	[G_RECT] = { "Rectangle", "rectangle", "rect" },
	[G_ROUND] = { "Rounded Rectangle", "round-rectangle", "roundRect" },
	[G_OVAL] = { "Oval", "ellipse", "ellipse" },
	[G_TRIANGLE] = { "Triangle", "isosceles-triangle", "triangle" },
	[G_RIGHT_TRIANGLE] = { "Right Triangle", "right-triangle", "rtTriangle" },
	[G_DIAMOND] = { "Diamond", "diamond", "diamond" },
	[G_PARALLEL] = { "Parallelogram", "parallelogram", "parallelogram" },
	[G_TRAPEZOID] = { "Trapezoid", "trapezoid", "trapezoid" },
	[G_PENTAGON] = { "Pentagon", "pentagon", "pentagon" },
	[G_HEXAGON] = { "Hexagon", "hexagon", "hexagon" },
	[G_OCTAGON] = { "Octagon", "octagon", "octagon" },
	[G_PLUS] = { "Cross", "cross", "plus" },
	[G_STAR] = { "Star", "star5", "star5" },
	[G_RIGHT] = { "Arrow to the Right", "right-arrow", "rightArrow" },
	[G_LEFT] = { "Arrow to the Left", "left-arrow", "leftArrow" },
	[G_UP] = { "Arrow Up", "up-arrow", "upArrow" },
	[G_DOWN] = { "Arrow Down", "down-arrow", "downArrow" },
	[G_BOTH] = { "Arrow Both Ways", "left-right-arrow", "leftRightArrow" },
	[G_CHEVRON] = { "Chevron", "chevron", "chevron" },
	[G_SIGN] = { "Signpost", "pentagon-right", "homePlate" },
	[G_SPEECH] = { "Speech Bubble", "round-rectangular-callout", "wedgeRoundRectCallout" },
	[G_HEART] = { "Heart", "heart", "heart" },
	[G_CLOUD] = { "Cloud", "cloud", "cloud" },
	[G_DONUT] = { "Ring", "ring", "donut" },
	[G_FREE] = { NULL, "non-primitive", NULL },
};

int geo_usual(int geo)
{
	switch (geo) {
	case G_ROUND: return 16667;
	case G_PARALLEL: case G_TRAPEZOID: case G_HEXAGON: case G_PLUS: return 25000;
	case G_OCTAGON: return 29289;
	case G_RIGHT: case G_LEFT: case G_UP: case G_DOWN: case G_BOTH: return 50000;
	case G_CHEVRON: case G_SIGN: return 50000;
	case G_DONUT: return 25000;
	}
	return 0;
}

void turn_point(int deg, int cx, int cy, int *x, int *y)
{
	int s, c, dx = *x - cx, dy = *y - cy;

	if (!deg)
		return;
	s = sine(deg * 16);
	c = sine((deg + 90) * 16);
	*x = cx + (int)(((long long)dx * c - (long long)dy * s) >> 16);
	*y = cy + (int)(((long long)dx * s + (long long)dy * c) >> 16);
}

/* ---------- an outline of its own ---------- */

struct path *path_new(void)
{
	struct path *p = xalloc(sizeof(*p));

	p->refs = 1;
	return p;
}

void path_free(struct path *p)
{
	if (!p || --p->refs)
		return;
	free(p->x);
	free(p->y);
	free(p->start);
	free(p);
}

static short most(int v)
{
	return v < -32000 ? -32000 : v > 32000 ? 32000 : v;
}

void path_add(struct path *p, int x, int y, int start)
{
	if (p->n >= MAXPOINTS - 2)
		return;
	if (p->n == p->cap) {
		p->cap = p->cap ? p->cap * 2 : 16;
		p->x = xrealloc(p->x, p->cap * sizeof(*p->x));
		p->y = xrealloc(p->y, p->cap * sizeof(*p->y));
		p->start = xrealloc(p->start, p->cap);
	}
	p->x[p->n] = most(x);
	p->y[p->n] = most(y);
	p->start[p->n++] = start;
}

void path_curve(struct path *p, int x1, int y1, int x2, int y2, int x, int y)
{
	int x0, y0, i, n, far;

	if (!p->n)
		path_add(p, x1, y1, 1);
	x0 = p->x[p->n - 1];
	y0 = p->y[p->n - 1];
	far = abs(x1 - x0) + abs(y1 - y0) + abs(x2 - x1) + abs(y2 - y1) + abs(x - x2) + abs(y - y2);
	n = far < 400 ? 2 : far < 3000 ? 5 : far < 12000 ? 8 : 12;
	for (i = 1; i <= n; i++) {
		long long t = i, u = n - i, d = (long long)n * n * n;

		path_add(p, (int)((u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 +
				   t * t * t * x) / d),
			 (int)((u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 +
				t * t * t * y) / d), 0);
	}
}

void path_arc(struct path *p, int rx, int ry, int from, int sweep)
{
	int cx, cy, i, n = abs(sweep) / 12 + 1;

	if (!p->n)
		return;
	cx = p->x[p->n - 1] - (int)((long long)rx * sine((from + 90) * 16) >> 16);
	cy = p->y[p->n - 1] - (int)((long long)ry * sine(from * 16) >> 16);
	for (i = 1; i <= n; i++) {
		int a = from * 16 + sweep * 16 * i / n;

		path_add(p, cx + (int)((long long)rx * sine(a + 90 * 16) >> 16),
			 cy + (int)((long long)ry * sine(a) >> 16), 0);
	}
}

/* ---------- the outlines ---------- */

static struct outline *out;
static int W, H;

static void begin(int closed)
{
	if (out->pieces >= (int)(sizeof(out->from) / sizeof(out->from[0])) - 1)
		return;
	out->closed[out->pieces] = closed;
	out->from[out->pieces++] = out->n;
}

static void at(int x, int y)
{
	if (out->n < MAXPOINTS) {
		out->x[out->n] = x;
		out->y[out->n++] = y;
	}
}

/* in thousandths of the shape */
static void points_of(const short *p, int n)
{
	int i;

	begin(1);
	for (i = 0; i < n; i++)
		at((int)((long long)W * p[2 * i] / 1000), (int)((long long)H * p[2 * i + 1] / 1000));
}

static void arc(int cx, int cy, int rx, int ry, int from, int sweep, int steps)
{
	int i;

	for (i = 0; i <= steps; i++) {
		int a = from * 16 + sweep * 16 * i / steps;

		at(cx + (int)((long long)rx * sine(a + 90 * 16) >> 16),
		   cy + (int)((long long)ry * sine(a) >> 16));
	}
}

/* as many corners as its size needs */
static int corners(int rx, int ry)
{
	int r = (rx > ry ? rx : ry) / (PT * 6);

	return r < 2 ? 4 : r < 8 ? 6 : r < 25 ? 9 : 14;	/* for a quarter */
}

static void oval(int cx, int cy, int rx, int ry)
{
	int k = corners(rx, ry) * 4;

	begin(1);
	arc(cx, cy, rx, ry, 0, 360, k);
	out->n--;				/* the last one is the first */
}

static void round_rect(int w, int h, int r, int tail)
{
	int k = corners(r, r);

	begin(1);
	arc(r, r, r, r, 180, 90, k);
	arc(w - r, r, r, r, 270, 90, k);
	arc(w - r, h - r, r, r, 0, 90, k);
	if (tail) {
		at(w * 5 / 12, h);
		at(w * 7 / 24, h + h / 8);
		at(w / 6, h);
	}
	arc(r, h - r, r, r, 90, 90, k);
}

void geo_outline(const struct shape *s, int w, int h, struct outline *o)
{
	static const short star[] = {
		500, 0, 618, 382, 1000, 382, 691, 618, 809, 1000, 500, 764, 191, 1000,
		309, 618, 0, 382, 382, 382
	};
	static const short penta[] = { 500, 0, 1000, 382, 809, 1000, 191, 1000, 0, 382 };
	int side = w < h ? w : h, a, i;

	out = o;
	o->n = o->pieces = 0;
	W = w;
	H = h;
	a = (int)((long long)side * (s->adj < 0 ? 0 : s->adj > 100000 ? 100000 : s->adj) / 100000);
	switch (s->geo) {
	case G_ROUND:
		round_rect(w, h, a > side / 2 ? side / 2 : a, 0);
		break;
	case G_SPEECH:
		round_rect(w, h, side / 6, 1);
		break;
	case G_OVAL:
		oval(w / 2, h / 2, w / 2, h / 2);
		break;
	case G_DONUT:
		oval(w / 2, h / 2, w / 2, h / 2);
		oval(w / 2, h / 2, w / 2 > a ? w / 2 - a : 0, h / 2 > a ? h / 2 - a : 0);
		break;
	case G_TRIANGLE:
		points_of((const short[]){ 500, 0, 1000, 1000, 0, 1000 }, 3);
		break;
	case G_RIGHT_TRIANGLE:
		points_of((const short[]){ 0, 0, 1000, 1000, 0, 1000 }, 3);
		break;
	case G_DIAMOND:
		points_of((const short[]){ 500, 0, 1000, 500, 500, 1000, 0, 500 }, 4);
		break;
	case G_PENTAGON:
		points_of(penta, 5);
		break;
	case G_STAR:
		points_of(star, 10);
		break;
	case G_PARALLEL:
		begin(1);
		at(a, 0); at(w, 0); at(w - a, h); at(0, h);
		break;
	case G_TRAPEZOID:
		begin(1);
		at(a, 0); at(w - a, 0); at(w, h); at(0, h);
		break;
	case G_HEXAGON:
		begin(1);
		at(a, 0); at(w - a, 0); at(w, h / 2); at(w - a, h); at(a, h); at(0, h / 2);
		break;
	case G_OCTAGON:
		begin(1);
		at(a, 0); at(w - a, 0); at(w, a); at(w, h - a);
		at(w - a, h); at(a, h); at(0, h - a); at(0, a);
		break;
	case G_PLUS:
		begin(1);
		at(a, 0); at(w - a, 0); at(w - a, a); at(w, a); at(w, h - a); at(w - a, h - a);
		at(w - a, h); at(a, h); at(a, h - a); at(0, h - a); at(0, a); at(a, a);
		break;
	case G_RIGHT:
	case G_LEFT:
		if (a > w)
			a = w;
		begin(1);
		at(0, h / 4); at(w - a, h / 4); at(w - a, 0); at(w, h / 2);
		at(w - a, h); at(w - a, h - h / 4); at(0, h - h / 4);
		for (i = 0; s->geo == G_LEFT && i < o->n; i++)
			o->x[i] = w - o->x[i];
		break;
	case G_UP:
	case G_DOWN:
		if (a > h)
			a = h;
		begin(1);
		at(w / 4, 0); at(w / 4, h - a); at(0, h - a); at(w / 2, h);
		at(w, h - a); at(w - w / 4, h - a); at(w - w / 4, 0);
		for (i = 0; s->geo == G_UP && i < o->n; i++)
			o->y[i] = h - o->y[i];
		break;
	case G_BOTH:
		if (a > w / 2)
			a = w / 2;
		begin(1);
		at(0, h / 2); at(a, 0); at(a, h / 4); at(w - a, h / 4); at(w - a, 0);
		at(w, h / 2); at(w - a, h); at(w - a, h - h / 4); at(a, h - h / 4); at(a, h);
		break;
	case G_CHEVRON:
		if (a > w)
			a = w;
		begin(1);
		at(0, 0); at(w - a, 0); at(w, h / 2); at(w - a, h); at(0, h); at(a, h / 2);
		break;
	case G_SIGN:
		if (a > w)
			a = w;
		begin(1);
		at(0, 0); at(w - a, 0); at(w, h / 2); at(w - a, h); at(0, h);
		break;
	case G_HEART:
	case G_CLOUD: {
		static struct path *made[2];
		struct path **p = &made[s->geo == G_CLOUD];

		if (!*p) {
			*p = path_new();
			if (s->geo == G_HEART) {
				path_add(*p, 10000, 5000, 2);
				path_curve(*p, 14200, -6500, 30500, 5000, 10000, 20000);
				path_curve(*p, -10500, 5000, 5800, -6500, 10000, 5000);
			} else {
				path_add(*p, 1900, 12300, 2);
				path_curve(*p, -1200, 10600, 0, 6600, 1900, 6500);
				path_curve(*p, 1800, 2200, 5600, 700, 6800, 2300);
				path_curve(*p, 8000, -300, 10200, 0, 10700, 1500);
				path_curve(*p, 11800, -500, 14000, -300, 14600, 1200);
				path_curve(*p, 16600, -400, 18700, 1500, 18100, 3700);
				path_curve(*p, 20500, 5300, 20600, 8600, 19300, 9900);
				path_curve(*p, 20300, 13600, 17700, 14700, 17200, 14200);
				path_curve(*p, 17000, 17900, 13900, 18300, 13000, 17000);
				path_curve(*p, 11600, 21000, 8300, 20300, 7600, 18200);
				path_curve(*p, 5000, 20300, 2700, 18100, 2700, 16300);
				path_curve(*p, 0, 16500, -200, 13500, 1900, 12300);
			}
		}
		begin(1);
		for (i = 0; i < (*p)->n; i++)
			at((int)((long long)w * (*p)->x[i] / PATH), (int)((long long)h * (*p)->y[i] / PATH));
		break;
	}
	case G_FREE:
		for (i = 0; s->path && i < s->path->n; i++) {
			if (s->path->start[i] || !i)
				begin(s->path->start[i] == 2);
			at((int)((long long)w * s->path->x[i] / PATH),
			   (int)((long long)h * s->path->y[i] / PATH));
		}
		break;
	default:
		begin(1);
		at(0, 0); at(w, 0); at(w, h); at(0, h);
	}
	o->from[o->pieces] = o->n;
	for (i = 0; s->fliph && i < o->n; i++)
		o->x[i] = w - o->x[i];
	for (i = 0; s->flipv && i < o->n; i++)
		o->y[i] = h - o->y[i];
}

void geo_room(const struct shape *s, int w, int h, int *l, int *t, int *r, int *b)
{
	int side = w < h ? w : h, a = 0;

	*l = *t = *r = *b = 0;
	if (s->kind != SH_BOX)
		return;
	switch (s->geo) {
	case G_ROUND:
		a = (int)((long long)side * (s->adj > 50000 ? 50000 : s->adj) / 100000 * 293 / 1000);
		break;
	case G_SPEECH:
		a = side / 20;
		break;
	case G_OVAL: case G_DONUT: case G_CLOUD: case G_HEART:
		*l = *r = w * 146 / 1000;
		*t = *b = h * 146 / 1000;
		return;
	case G_TRIANGLE:
		*l = *r = w / 4;
		*t = h / 2;
		return;
	case G_RIGHT_TRIANGLE:
		*l = w / 12;
		*r = w * 5 / 12;
		*t = h * 7 / 12;
		*b = h / 12;
		return;
	case G_DIAMOND:
		*l = *r = w / 4;
		*t = *b = h / 4;
		return;
	case G_STAR:
		*l = *r = w * 309 / 1000;
		*t = h * 382 / 1000;
		*b = h * 236 / 1000;
		return;
	case G_RIGHT: case G_LEFT: case G_BOTH:
		*t = *b = h / 4;
		return;
	case G_UP: case G_DOWN:
		*l = *r = w / 4;
		return;
	case G_CHEVRON:
		*l = *r = side / 4;
		return;
	case G_PARALLEL: case G_TRAPEZOID: case G_HEXAGON: case G_OCTAGON:
		a = side / 8;
		break;
	case G_PLUS:
		*t = *b = (int)((long long)side * s->adj / 100000);
		return;
	}
	*l = *t = *r = *b = a;
}
