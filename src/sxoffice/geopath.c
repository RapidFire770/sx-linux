/*
 * geopath.c - outlines as files describe them: LibreOffice's shapes, whose
 * points are worked out with formulas, SVG paths, and the names of
 * PowerPoint's shapes.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "deck.h"
#include "geopath.h"

/* ---------- names ---------- */

/* what is drawn for each of PowerPoint's names; the ones without the 1 or 2
 * are only alike */
static const struct { const char *name; uchar geo, exact; int adj; } names[] = {
	{ "rect", G_RECT, 1, -1 }, { "roundRect", G_ROUND, 1, -1 }, { "ellipse", G_OVAL, 1, -1 },
	{ "triangle", G_TRIANGLE, 1, -1 }, { "rtTriangle", G_RIGHT_TRIANGLE, 1, -1 },
	{ "diamond", G_DIAMOND, 1, -1 }, { "parallelogram", G_PARALLEL, 1, -1 },
	{ "trapezoid", G_TRAPEZOID, 1, -1 }, { "pentagon", G_PENTAGON, 1, -1 },
	{ "hexagon", G_HEXAGON, 1, -1 }, { "octagon", G_OCTAGON, 1, -1 }, { "plus", G_PLUS, 1, -1 },
	{ "star5", G_STAR, 1, -1 }, { "rightArrow", G_RIGHT, 1, -1 }, { "leftArrow", G_LEFT, 1, -1 },
	{ "upArrow", G_UP, 1, -1 }, { "downArrow", G_DOWN, 1, -1 }, { "leftRightArrow", G_BOTH, 1, -1 },
	{ "chevron", G_CHEVRON, 1, -1 }, { "homePlate", G_SIGN, 1, -1 },
	{ "wedgeRoundRectCallout", G_SPEECH, 1, -1 }, { "heart", G_HEART, 1, -1 },
	{ "cloud", G_CLOUD, 1, -1 }, { "donut", G_DONUT, 1, -1 },
	{ "flowChartProcess", G_RECT, 0, -1 }, { "flowChartAlternateProcess", G_ROUND, 0, -1 },
	{ "flowChartDecision", G_DIAMOND, 0, -1 }, { "flowChartTerminator", G_ROUND, 0, 50000 },
	{ "flowChartConnector", G_OVAL, 0, -1 }, { "flowChartInputOutput", G_PARALLEL, 0, -1 },
	{ "flowChartPreparation", G_HEXAGON, 0, -1 }, { "flowChartExtract", G_TRIANGLE, 0, -1 },
	{ "wedgeRectCallout", G_SPEECH, 0, -1 }, { "wedgeEllipseCallout", G_SPEECH, 0, -1 },
	{ "cloudCallout", G_CLOUD, 0, -1 }, { "round1Rect", G_ROUND, 0, -1 },
	{ "round2SameRect", G_ROUND, 0, -1 }, { "round2DiagRect", G_ROUND, 0, -1 },
	{ "snip1Rect", G_OCTAGON, 0, 12000 }, { "snip2SameRect", G_OCTAGON, 0, 12000 },
	{ "snip2DiagRect", G_OCTAGON, 0, 12000 }, { "snipRoundRect", G_OCTAGON, 0, 12000 },
	{ "plaque", G_OCTAGON, 0, 16000 }, { "can", G_ROUND, 0, 25000 }, { "cube", G_RECT, 0, -1 },
	{ "bevel", G_RECT, 0, -1 }, { "foldedCorner", G_RECT, 0, -1 }, { "frame", G_RECT, 0, -1 },
	{ "smileyFace", G_OVAL, 0, -1 }, { "noSmoking", G_DONUT, 0, 12000 },
	{ "blockArc", G_DONUT, 0, -1 }, { "star4", G_DIAMOND, 0, -1 }, { "star6", G_STAR, 0, -1 },
	{ "star7", G_STAR, 0, -1 }, { "star8", G_OCTAGON, 0, -1 }, { "star10", G_OVAL, 0, -1 },
	{ "star12", G_OVAL, 0, -1 }, { "star16", G_OVAL, 0, -1 }, { "star24", G_OVAL, 0, -1 },
	{ "star32", G_OVAL, 0, -1 }, { "sun", G_OVAL, 0, -1 }, { "decagon", G_OCTAGON, 0, -1 },
	{ "dodecagon", G_OCTAGON, 0, -1 }, { "heptagon", G_OCTAGON, 0, -1 }, { "teardrop", G_OVAL, 0, -1 },
	{ "notchedRightArrow", G_RIGHT, 0, -1 }, { "stripedRightArrow", G_RIGHT, 0, -1 },
	{ "bentArrow", G_RIGHT, 0, -1 }, { "curvedRightArrow", G_RIGHT, 0, -1 },
	{ "curvedLeftArrow", G_LEFT, 0, -1 }, { "rightArrowCallout", G_SIGN, 0, -1 },
	{ "irregularSeal1", G_STAR, 0, -1 }, { "irregularSeal2", G_STAR, 0, -1 },
	/* LibreOffice's older names, whose numbers are 21600 for the whole */
	{ "rectangle", G_RECT, 2, -1 }, { "round-rectangle", G_ROUND, 2, -1 },
	{ "isosceles-triangle", G_TRIANGLE, 2, -1 }, { "right-triangle", G_RIGHT_TRIANGLE, 2, -1 },
	{ "cross", G_PLUS, 2, -1 }, { "right-arrow", G_RIGHT, 2, -1 }, { "left-arrow", G_LEFT, 2, -1 },
	{ "up-arrow", G_UP, 2, -1 }, { "down-arrow", G_DOWN, 2, -1 }, { "ring", G_DONUT, 2, -1 },
};

int geo_named(const char *name, const double *m, int n, int *adj)
{
	int i, arrow;

	for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++)
		if (!strcmp(name, names[i].name))
			break;
	if (i == (int)(sizeof(names) / sizeof(names[0])))
		return -1;
	*adj = names[i].adj >= 0 ? names[i].adj : geo_usual(names[i].geo);
	arrow = names[i].geo >= G_RIGHT && names[i].geo <= G_BOTH;
	if (names[i].exact == 1 && geo_usual(names[i].geo) && n > arrow) {
		*adj = (int)m[arrow];
	} else if (names[i].exact == 2) {
		/* the ones that have numbers stay what they were drawn with */
		if (names[i].geo == G_ROUND && n)
			*adj = (int)(m[0] * 100000 / 21600);
		else if (n && names[i].geo != G_RECT && names[i].geo != G_TRIANGLE)
			return -1;
	}
	return names[i].geo;
}

int geo_exact(const char *name)
{
	int i;

	for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++)
		if (!strcmp(name, names[i].name))
			return names[i].exact;
	return 0;
}

/* ---------- formulas ---------- */

static const struct enhanced *E;
static int depth;

static double sum(const char **s);

static double named(int k)
{
	double v = 0;

	if (k < 0 || k >= E->nf || !E->f[k].text || depth > 40)
		return 0;
	if (!E->f[k].done) {
		const char *s = E->f[k].text;

		depth++;
		v = sum(&s);
		depth--;
		E->f[k].value = v;
		E->f[k].done = 1;
	}
	return E->f[k].value;
}

static void blank(const char **s)
{
	while (**s == ' ' || **s == '\t' || **s == '\n')
		++*s;
}

static int find(const char *name, int n)
{
	int k;

	for (k = 0; k < E->nf; k++)
		if ((int)strlen(E->f[k].name) == n && !strncmp(E->f[k].name, name, n))
			return k;
	return -1;
}

static double value(const char **s)
{
	double v = 0, a[3];
	const char *w;
	int n, k;

	blank(s);
	if (**s == '-') {
		++*s;
		return -value(s);
	}
	if (**s == '+') {
		++*s;
		return value(s);
	}
	if (**s == '(') {
		++*s;
		if (++depth < 60)
			v = sum(s);
		depth--;
		blank(s);
		if (**s == ')')
			++*s;
		return v;
	}
	if (**s == '$') {
		k = atoi(++*s);
		while (isdigit((uchar)**s))
			++*s;
		return k >= 0 && k < E->nm ? E->m[k] : 0;
	}
	if (**s == '?') {
		w = ++*s;
		while (isalnum((uchar)**s) || **s == '_')
			++*s;
		return named(find(w, (int)(*s - w)));
	}
	if (isdigit((uchar)**s) || **s == '.') {
		char *e;

		v = strtod(*s, &e);
		*s = e;
		return v;
	}
	w = *s;
	while (isalnum((uchar)**s))
		++*s;
	n = (int)(*s - w);
	if (!n) {
		if (**s)
			++*s;
		return 0;
	}
	blank(s);
#define WORD(t) (n == (int)strlen(t) && !strncmp(w, t, n))
	if (**s != '(') {
		return WORD("logwidth") ? E->lw : WORD("logheight") ? E->lh :
			WORD("width") ? E->vw : WORD("height") ? E->vh :
			WORD("left") ? E->vx : WORD("top") ? E->vy :
			WORD("right") ? E->vx + E->vw : WORD("bottom") ? E->vy + E->vh :
			WORD("pi") ? M_PI : WORD("hasfill") || WORD("hasstroke") ? 1 : 0;
	}
	++*s;
	a[0] = a[1] = a[2] = 0;
	for (k = 0; k < 3; k++) {
		if (++depth < 60)
			a[k] = sum(s);
		depth--;
		blank(s);
		if (**s != ',')
			break;
		++*s;
	}
	if (**s == ')')
		++*s;
	return WORD("if") ? (a[0] > 0 ? a[1] : a[2]) : WORD("min") ? (a[0] < a[1] ? a[0] : a[1]) :
		WORD("max") ? (a[0] > a[1] ? a[0] : a[1]) : WORD("abs") ? fabs(a[0]) :
		WORD("sqrt") ? (a[0] > 0 ? sqrt(a[0]) : 0) : WORD("sin") ? sin(a[0]) :
		WORD("cos") ? cos(a[0]) : WORD("tan") ? tan(a[0]) : WORD("atan") ? atan(a[0]) :
		WORD("atan2") ? atan2(a[0], a[1]) : 0;
}

static double product(const char **s)
{
	double v = value(s);

	for (;;) {
		blank(s);
		if (**s == '*') {
			++*s;
			v *= value(s);
		} else if (**s == '/') {
			double d;

			++*s;
			d = value(s);
			v = d ? v / d : 0;
		} else {
			return v;
		}
	}
}

static double sum(const char **s)
{
	double v = product(s);

	for (;;) {
		blank(s);
		if (**s == '+') {
			++*s;
			v += product(s);
		} else if (**s == '-') {
			++*s;
			v -= product(s);
		} else {
			return v;
		}
	}
}

/* ---------- outlines ---------- */

static struct path *P;
static double px, py, sx, sy, ox, oy;	/* the point; the scale to PATH, the corner */
static int startx, starty, begun;	/* a piece begins there, once it has a line */

static int tox(double x)
{
	x = (x - ox) * sx;
	return x < -32000 ? -32000 : x > 32000 ? 32000 : (int)(x + (x < 0 ? -.5 : .5));
}

static int toy(double y)
{
	y = (y - oy) * sy;
	return y < -32000 ? -32000 : y > 32000 ? 32000 : (int)(y + (y < 0 ? -.5 : .5));
}

static void move(double x, double y)
{
	px = x;
	py = y;
	startx = tox(x);
	starty = toy(y);
	begun = 0;
}

static void need(void)
{
	if (!begun)
		path_add(P, startx, starty, 1);
	begun = 1;
}

static void line(double x, double y)
{
	need();
	path_add(P, tox(x), toy(y), 0);
	px = x;
	py = y;
}

static void curve(double x1, double y1, double x2, double y2, double x, double y)
{
	need();
	path_curve(P, tox(x1), toy(y1), tox(x2), toy(y2), tox(x), toy(y));
	px = x;
	py = y;
}

static void shut(void)
{
	int i;

	if (!begun)
		return;
	for (i = P->n - 1; i > 0 && !P->start[i]; i--)
		;
	/* the last point is the first one again */
	if (P->n - i > 2 && P->x[i] == P->x[P->n - 1] && P->y[i] == P->y[P->n - 1])
		P->n--;
	P->start[i] = 2;
	begun = 0;
	px = startx / sx + ox;
	py = starty / sy + oy;
}

/* round the middle x, y; angles in degrees, clockwise as the screen has it */
static void around(double x, double y, double rx, double ry, double from, double sweep, int join)
{
	int i, n = (int)(fabs(sweep) / 10) + 2;

	if (n > 80)
		n = 80;
	for (i = 0; i <= n; i++) {
		double a = (from + sweep * i / n) * M_PI / 180;
		double qx = x + rx * cos(a), qy = y + ry * sin(a);

		if (!i && !join)
			move(qx, qy);
		else if (i || fabs(qx - px) + fabs(qy - py) > 1e-6)
			line(qx, qy);
	}
}

static double angle(double cx, double cy, double rx, double ry, double x, double y)
{
	return atan2(ry ? (y - cy) / ry : 0, rx ? (x - cx) / rx : 0) * 180 / M_PI;
}

static struct path *done(void)
{
	struct path *p = P;

	P = NULL;
	if (p->n < 2) {
		path_free(p);
		return NULL;
	}
	return p;
}

static void frame(double x, double y, double w, double h)
{
	P = path_new();
	ox = x;
	oy = y;
	sx = w > 0 ? PATH / w : 1;
	sy = h > 0 ? PATH / h : 1;
	px = py = 0;
	startx = starty = begun = 0;
}

struct path *path_enhanced(const struct enhanced *e)
{
	const char *s = e->path;
	int cmd = 0, turn = 0;
	double a[8];

	E = e;
	depth = 0;
	frame(e->vx, e->vy, e->vw > 0 ? e->vw : e->lw, e->vh > 0 ? e->vh : e->lh);
	for (;;) {
		int want, k;

		blank(&s);
		if (*s == ',')
			s++;
		if (!*s)
			break;
		if (isalpha((uchar)*s)) {
			cmd = *s++;
			turn = 0;
			if (cmd == 'Z')
				shut();
			if (strchr("ZNFSHIJK", cmd))
				continue;
		}
		want = strchr("MLXY", cmd) ? 2 : cmd == 'Q' || cmd == 'G' ? 4 : strchr("CUT", cmd) ? 6 :
			strchr("ABWV", cmd) ? 8 : 0;
		if (!cmd || !want) {
			s++;
			continue;
		}
		for (k = 0; k < want; k++) {
			blank(&s);
			if (*s == ',')
				s++;
			blank(&s);
			if (!*s || (isalpha((uchar)*s) && *s != 'l' && *s != 'w' && *s != 'h' &&
				    *s != 'r' && *s != 'b' && *s != 't'))
				break;
			a[k] = value(&s);
		}
		if (k < want) {
			cmd = 0;
			continue;
		}
		switch (cmd) {
		case 'M':
			move(a[0], a[1]);
			cmd = 'L';
			break;
		case 'L':
			line(a[0], a[1]);
			break;
		case 'C':
			curve(a[0], a[1], a[2], a[3], a[4], a[5]);
			break;
		case 'Q':
			curve(px + (a[0] - px) * 2 / 3, py + (a[1] - py) * 2 / 3,
			      a[2] + (a[0] - a[2]) * 2 / 3, a[3] + (a[1] - a[3]) * 2 / 3, a[2], a[3]);
			break;
		case 'T':
		case 'U':
			around(a[0], a[1], a[2], a[3], a[4], a[5] - a[4], cmd == 'T');
			break;
		case 'G':			/* radii, from, sweep */
			around(px - a[0] * cos(a[2] * M_PI / 180), py - a[1] * sin(a[2] * M_PI / 180),
			       a[0], a[1], a[2], a[3], 1);
			break;
		case 'A':
		case 'B':
		case 'W':
		case 'V': {
			double cx = (a[0] + a[2]) / 2, cy = (a[1] + a[3]) / 2;
			double rx = fabs(a[2] - a[0]) / 2, ry = fabs(a[3] - a[1]) / 2;
			double f = angle(cx, cy, rx, ry, a[4], a[5]);
			double t = angle(cx, cy, rx, ry, a[6], a[7]) - f;

			if (cmd == 'W' || cmd == 'V')
				t += t <= 0 ? 360 : 0;
			else
				t -= t >= 0 ? 360 : 0;
			around(cx, cy, rx, ry, f, t, cmd == 'A' || cmd == 'W');
			break;
		}
		default: {			/* a quarter: X begins across, Y down */
			double x = px, y = py, k1 = .5523, dx = a[0] - x, dy = a[1] - y;

			if ((cmd == 'X') != (turn & 1))
				curve(x + dx * k1, y, a[0], a[1] - dy * k1, a[0], a[1]);
			else
				curve(x, y + dy * k1, a[0] - dx * k1, a[1], a[0], a[1]);
			turn++;
		}
		}
	}
	return done();
}

void enhanced_area(const struct enhanced *e, const char *s, double *r)
{
	int k;

	E = e;
	depth = 0;
	for (k = 0; k < 4; k++)
		r[k] = value(&s);
}

static double number(const char **s, int flag)
{
	char *e;
	double v;

	while (**s == ' ' || **s == ',' || **s == '\n' || **s == '\t')
		++*s;
	if (flag && (**s == '0' || **s == '1'))
		return *(*s)++ - '0';
	v = strtod(*s, &e);
	*s = e;
	return v;
}

/* SVG's arc from here to x, y */
static void svg_arc(double rx, double ry, double tilt, int large, int way, double x, double y)
{
	double c = cos(tilt * M_PI / 180), s = sin(tilt * M_PI / 180);
	double dx = (px - x) / 2, dy = (py - y) / 2, x1 = c * dx + s * dy, y1 = -s * dx + c * dy;
	double l, k, cx, cy, mx, my, a, b;
	int i, n;

	rx = fabs(rx);
	ry = fabs(ry);
	if (rx < 1e-9 || ry < 1e-9) {
		line(x, y);
		return;
	}
	l = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry);
	if (l > 1) {
		rx *= sqrt(l);
		ry *= sqrt(l);
	}
	k = (rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1) /
		(rx * rx * y1 * y1 + ry * ry * x1 * x1 + 1e-30);
	k = k > 0 ? sqrt(k) : 0;
	if (large == way)
		k = -k;
	cx = k * rx * y1 / ry;
	cy = -k * ry * x1 / rx;
	mx = c * cx - s * cy + (px + x) / 2;
	my = s * cx + c * cy + (py + y) / 2;
	a = atan2((y1 - cy) / ry, (x1 - cx) / rx);
	b = atan2((-y1 - cy) / ry, (-x1 - cx) / rx) - a;
	if (way && b < 0)
		b += 2 * M_PI;
	if (!way && b > 0)
		b -= 2 * M_PI;
	n = (int)(fabs(b) * 6) + 2;
	for (i = 1; i <= n; i++) {
		double t = a + b * i / n, ex = rx * cos(t), ey = ry * sin(t);

		line(mx + c * ex - s * ey, my + s * ex + c * ey);
	}
}

struct path *path_svg(const char *s, double x, double y, double w, double h)
{
	int cmd = 0, last = 0;
	double cx = 0, cy = 0;			/* the last curve's second point */

	frame(x, y, w, h);
	for (;;) {
		const char *was;
		int low, i;
		double a[7], bx, by;

		while (*s == ' ' || *s == ',' || *s == '\n' || *s == '\t')
			s++;
		if (!*s)
			break;
		if (isalpha((uchar)*s)) {
			last = cmd;
			cmd = *s++;
			if ((cmd | 32) == 'z') {
				shut();
				continue;
			}
		} else {
			last = cmd;
			if ((cmd | 32) == 'm')
				cmd = cmd == 'm' ? 'l' : 'L';
		}
		low = cmd >= 'a';
		bx = low ? px : 0;
		by = low ? py : 0;
		was = s;
#define N(k) for (i = 0; i < (k); i++) a[i] = number(&s, (cmd | 32) == 'a' && (i == 3 || i == 4))
		switch (cmd | 32) {
		case 'm': N(2); move(a[0] + bx, a[1] + by); break;
		case 'l': N(2); line(a[0] + bx, a[1] + by); break;
		case 'h': N(1); line(a[0] + bx, py); break;
		case 'v': N(1); line(px, a[0] + by); break;
		case 'c':
			N(6);
			cx = a[2] + bx;
			cy = a[3] + by;
			curve(a[0] + bx, a[1] + by, cx, cy, a[4] + bx, a[5] + by);
			break;
		case 's': {
			double ax = strchr("cCsS", last) && last ? 2 * px - cx : px;
			double ay = strchr("cCsS", last) && last ? 2 * py - cy : py;

			N(4);
			cx = a[0] + bx;
			cy = a[1] + by;
			curve(ax, ay, cx, cy, a[2] + bx, a[3] + by);
			break;
		}
		case 'q':
		case 't':
			if ((cmd | 32) == 't') {
				N(2);
				a[2] = a[0];
				a[3] = a[1];
				cx = strchr("qQtT", last) && last ? 2 * px - cx : px;
				cy = strchr("qQtT", last) && last ? 2 * py - cy : py;
			} else {
				N(4);
				cx = a[0] + bx;
				cy = a[1] + by;
			}
			a[2] += bx;
			a[3] += by;
			curve(px + (cx - px) * 2 / 3, py + (cy - py) * 2 / 3,
			      a[2] + (cx - a[2]) * 2 / 3, a[3] + (cy - a[3]) * 2 / 3, a[2], a[3]);
			break;
		case 'a':
			N(7);
			svg_arc(a[0], a[1], a[2], a[3] != 0, a[4] != 0, a[5] + bx, a[6] + by);
			break;
		default:
			s++;
		}
		if (s == was)			/* not what it should be */
			break;
	}
	return done();
}

struct path *path_points(const char *s, double x, double y, double w, double h, int closed)
{
	const char *was;
	int first = 1;

	frame(x, y, w, h);
	for (;;) {
		double a, b;

		was = s;
		a = number(&s, 0);
		if (s == was)
			break;
		b = number(&s, 0);
		if (first)
			move(a, b);
		else
			line(a, b);
		first = 0;
	}
	if (closed)
		shut();
	return done();
}

/* ---------- PowerPoint's own outlines ---------- */

void path_start(double w, double h)
{
	frame(0, 0, w, h);
}

void path_to(int kind, const double *a)
{
	switch (kind) {
	case 'M': move(a[0], a[1]); break;
	case 'L': line(a[0], a[1]); break;
	case 'C': curve(a[0], a[1], a[2], a[3], a[4], a[5]); break;
	case 'Q':
		curve(px + (a[0] - px) * 2 / 3, py + (a[1] - py) * 2 / 3,
		      a[2] + (a[0] - a[2]) * 2 / 3, a[3] + (a[1] - a[3]) * 2 / 3, a[2], a[3]);
		break;
	case 'A':				/* radii, from, sweep: 1/60000 degrees */
		around(px - a[0] * cos(a[2] / 60000 * M_PI / 180),
		       py - a[1] * sin(a[2] / 60000 * M_PI / 180),
		       a[0], a[1], a[2] / 60000, a[3] / 60000, 1);
		break;
	case 'Z': shut(); break;
	}
}

struct path *path_done(void)
{
	return done();
}
