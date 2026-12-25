/*
 * preset.c - the outlines of PowerPoint's shapes that geo.c doesn't have.
 *
 * A file only gives such a shape's name and up to eight numbers; where its
 * points are is in the standard (ECMA-376, presetShapeDefinitions.xml). Both
 * .pptx and .odp files have these names. The outline is kept as a free one.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "geopath.h"

static double W, H, S;			/* its size, and the shorter side */
static const double *num;
static int nnum;

static void M(double x, double y)
{
	double a[2] = { x, y };

	path_to('M', a);
}

static void L(double x, double y)
{
	double a[2] = { x, y };

	path_to('L', a);
}

static void C(double x1, double y1, double x2, double y2, double x, double y)
{
	double a[6] = { x1, y1, x2, y2, x, y };

	path_to('C', a);
}

/* degrees, clockwise from the right */
static void A(double rx, double ry, double from, double sweep)
{
	double a[4] = { rx, ry, from * 60000, sweep * 60000 };

	path_to('A', a);
}

static void Z(void)
{
	path_to('Z', NULL);
}

/* the i-th number, or what it is usually, between two others; 100000: 1 */
static double adj(int i, double usual, double least, double most)
{
	double v = i < nnum ? num[i] : usual;

	return (v < least ? least : v > most ? most : v) / 100000;
}

static double degrees(int i, double usual)
{
	double v = i < nnum ? num[i] : usual;

	return fmod(v / 60000 + 720, 360);
}

static void box(double x0, double y0, double x1, double y1)
{
	M(x0, y0); L(x1, y0); L(x1, y1); L(x0, y1); Z();
}

static void oval(double cx, double cy, double rx, double ry)
{
	M(cx - rx, cy);
	A(rx, ry, 180, 360);
	Z();
}

static void poly(const double *p, int n, double w, double h)
{
	int i;

	for (i = 0; i < n; i++)
		(i ? L : M)(p[2 * i] * W / w, p[2 * i + 1] * H / h);
	Z();
}
#define POLY(w, h, ...) do { static const double p_[] = { __VA_ARGS__ }; \
	poly(p_, sizeof(p_) / sizeof(p_[0]) / 2, w, h); } while (0)

/* a box whose corners are round (how 1), cut off (2) or hollow (3), each as
 * far as it says: from the top left one clockwise */
static void corners(const double *r, int how, int how0)
{
	double x[4] = { 0, W, W, 0 }, y[4] = { 0, 0, H, H };
	int i;

	for (i = 0; i < 4; i++) {
		double a = r[i], in = i & 1 ? 0 : a, up = i & 1 ? a : 0;
		int k = i ? how : how0;
		/* where the corner begins and ends */
		double x0 = x[i] + (i == 0 ? 0 : i == 1 ? -a : i == 2 ? 0 : a);
		double y0 = y[i] + (i == 0 ? a : i == 1 ? 0 : i == 2 ? -a : 0);
		double x1 = x[i] + (i == 0 ? in : i == 2 ? -in : 0);
		double y1 = y[i] + (i == 1 ? up : i == 3 ? -up : 0);

		(i ? L : M)(x0, y0);
		if (a <= 0)
			continue;
		if (k == 1)
			A(a, a, 180 + 90 * i, 90);
		else if (k == 3)
			A(a, a, i == 0 ? 90 : i == 1 ? 180 : i == 2 ? 270 : 0, -90);
		else
			L(x1, y1);
	}
	Z();
}

static void star(int n, double in, double wide, double high)
{
	int i;

	for (i = 0; i < 2 * n; i++) {
		double a = M_PI * i / n - M_PI / 2, r = i & 1 ? in : .5;

		(i ? L : M)(W / 2 + r * W * wide * cos(a), H / 2 + r * H * high * sin(a));
	}
	Z();
}

static void regular(int n, double from)
{
	int i;

	for (i = 0; i < n; i++) {
		double a = 2 * M_PI * i / n + from;

		(i ? L : M)(W / 2 + W / 2 * cos(a), H / 2 + H / 2 * sin(a));
	}
	Z();
}

/* a speech bubble's tip, and the box or ellipse it belongs to */
static void bubble(int round)
{
	double dx = (0 < nnum ? num[0] : -20833) / 100000 * W;
	double dy = (1 < nnum ? num[1] : 62500) / 100000 * H;
	double tx = W / 2 + dx, ty = H / 2 + dy;

	if (round) {
		double a = atan2(dy * W, dx * H), b = 11 * M_PI / 180;
		double from = (a + b) * 180 / M_PI;

		M(tx, ty);
		L(W / 2 + W / 2 * cos(a + b), H / 2 + H / 2 * sin(a + b));
		A(W / 2, H / 2, from, 360 - 22);
		Z();
	} else {
		int side = fabs(dx) * H > fabs(dy) * W ? (dx < 0 ? 3 : 1) : dy < 0 ? 0 : 2;
		double k = (side & 1 ? dy : dx) > 0 ? 7 / 12. : 2 / 12., m = k + 3 / 12.;

		M(0, 0);
		if (side == 0) { L(k * W, 0); L(tx, ty); L(m * W, 0); }
		L(W, 0);
		if (side == 1) { L(W, k * H); L(tx, ty); L(W, m * H); }
		L(W, H);
		if (side == 2) { L(m * W, H); L(tx, ty); L(k * W, H); }
		L(0, H);
		if (side == 3) { L(0, m * H); L(tx, ty); L(0, k * H); }
		Z();
	}
}

/* an arrow to the right; what: 1 a notch, 2 stripes, 4 a tip at the left
 * too; turned: downwards instead, for up and down */
static void arrow(int what, int turned)
{
	double w = turned ? H : W, h = turned ? W : H, s = S;
	double t = adj(0, 50000, 0, 100000) * h / 2, a = adj(1, 50000, 0, 1e9) * s, p[12][2];
	int n = 0, i;
#define P(x_, y_) (p[n][0] = (x_), p[n++][1] = (y_))

	if (a > w / (what & 4 ? 2 : 1))
		a = w / (what & 4 ? 2 : 1);
	if (what & 4) {
		P(0, h / 2); P(a, 0); P(a, h / 2 - t);
	} else {
		P(what & 2 ? s * 5 / 32 : 0, h / 2 - t);
	}
	P(w - a, h / 2 - t); P(w - a, 0); P(w, h / 2); P(w - a, h); P(w - a, h / 2 + t);
	if (what & 4) {
		P(a, h / 2 + t); P(a, h);
	} else {
		P(what & 2 ? s * 5 / 32 : 0, h / 2 + t);
		if (what & 1)
			P(h > 0 ? t * 2 * a / h : 0, h / 2);
	}
#undef P
	for (i = 0; i < n; i++)
		(i ? L : M)(turned ? p[i][1] : p[i][0], turned ? p[i][0] : p[i][1]);
	Z();
	if (what & 2) {
		box(0, h / 2 - t, s / 32, h / 2 + t);
		box(s / 16, h / 2 - t, s / 8, h / 2 + t);
	}
}

/* a line that waves, from left to right or back */
static void wave(double y, double a, double x0, double x1)
{
	double d = x1 - x0;

	C(x0 + d / 3, y - a * 10 / 3, x0 + d * 2 / 3, y + a * 10 / 3, x1, y);
}

static int draw(const char *n)
{
	double a, b, c, r[4] = { 0 };
	int i;
#define N(s_) (!strcmp(n, s_))

	if (N("arc") || N("chord") || N("pie") || N("flowChartDelay")) {
		a = degrees(0, N("arc") ? 16200000 : N("chord") ? 2700000 : 0);
		b = degrees(1, N("arc") ? 0 : 16200000);
		if (N("flowChartDelay")) {
			M(0, 0); L(W / 2, 0); A(W / 2, H / 2, 270, 180); L(0, H); Z();
			return 1;
		}
		c = fmod(b - a + 720, 360);
		if (c <= 0)
			c = 360;
		/* the angles are those of the place, not of the circle */
		b = atan2(W * sin(a * M_PI / 180), H * cos(a * M_PI / 180));
		M(W / 2 + W / 2 * cos(b), H / 2 + H / 2 * sin(b));
		a += c;
		c = atan2(W * sin(a * M_PI / 180), H * cos(a * M_PI / 180)) - b;
		if (c <= 1e-6)
			c += 2 * M_PI;
		A(W / 2, H / 2, b * 180 / M_PI, c * 180 / M_PI);
		if (N("pie"))
			L(W / 2, H / 2);
		if (!N("arc"))
			Z();
	} else if (N("blockArc")) {
		a = degrees(0, 10800000);
		b = degrees(1, 0);
		c = adj(2, 25000, 0, 50000) * S;
		b = fmod(b - a + 720, 360);
		if (b <= 0)
			b = 360;
		M(W / 2 + W / 2 * cos(a * M_PI / 180), H / 2 + H / 2 * sin(a * M_PI / 180));
		A(W / 2, H / 2, a, b);
		a += b;
		L(W / 2 + (W / 2 - c) * cos(a * M_PI / 180), H / 2 + (H / 2 - c) * sin(a * M_PI / 180));
		A(W / 2 - c, H / 2 - c, a, -b);
		Z();
	} else if (N("leftBracket") || N("rightBracket")) {
		a = adj(0, 8333, 0, 50000 * H / S) * S;
		if (*n == 'l') {
			M(W, H); A(W, a, 90, 90); L(0, a); A(W, a, 180, 90);
		} else {
			M(0, 0); A(W, a, 270, 90); L(W, H - a); A(W, a, 0, 90);
		}
	} else if (N("bracketPair")) {
		a = adj(0, 16667, 0, 50000) * S;
		M(a, H); A(a, a, 90, 90); L(0, a); A(a, a, 180, 90);
		M(W - a, 0); A(a, a, 270, 90); L(W, H - a); A(a, a, 0, 90);
	} else if (N("leftBrace") || N("rightBrace")) {
		a = adj(0, 8333, 0, 25000 * H / S) * S;
		b = adj(1, 50000, 0, 100000) * H;
		if (b < 2 * a)
			b = 2 * a;
		if (b > H - 2 * a)
			b = H - 2 * a;
		if (*n == 'l') {
			M(W, H); A(W / 2, a, 90, 90); L(W / 2, b + a); A(W / 2, a, 0, -90);
			A(W / 2, a, 90, -90); L(W / 2, a); A(W / 2, a, 180, 90);
		} else {
			M(0, 0); A(W / 2, a, 270, 90); L(W / 2, b - a); A(W / 2, a, 180, -90);
			A(W / 2, a, 270, -90); L(W / 2, H - a); A(W / 2, a, 0, 90);
		}
	} else if (N("bracePair")) {
		a = adj(0, 8333, 0, 25000) * S;
		M(2 * a, H); A(a, a, 90, 90); L(a, H / 2 + a); A(a, a, 0, -90);
		A(a, a, 90, -90); L(a, a); A(a, a, 180, 90);
		M(W - 2 * a, 0); A(a, a, 270, 90); L(W - a, H / 2 - a); A(a, a, 180, -90);
		A(a, a, 270, -90); L(W - a, H - a); A(a, a, 0, 90);
	} else if (N("round1Rect") || N("snip1Rect")) {
		r[1] = adj(0, 16667, 0, 50000) * S;
		corners(r, *n == 'r' ? 1 : 2, 1);
	} else if (N("round2SameRect") || N("snip2SameRect")) {
		r[0] = r[1] = adj(0, 16667, 0, 50000) * S;
		r[2] = r[3] = adj(1, 0, 0, 50000) * S;
		corners(r, *n == 'r' ? 1 : 2, *n == 'r' ? 1 : 2);
	} else if (N("round2DiagRect") || N("snip2DiagRect")) {
		r[0] = r[2] = adj(0, *n == 'r' ? 16667 : 0, 0, 50000) * S;
		r[1] = r[3] = adj(1, *n == 'r' ? 0 : 16667, 0, 50000) * S;
		corners(r, *n == 'r' ? 1 : 2, *n == 'r' ? 1 : 2);
	} else if (N("snipRoundRect")) {
		r[0] = adj(0, 16667, 0, 50000) * S;
		r[1] = adj(1, 16667, 0, 50000) * S;
		corners(r, 2, 1);
	} else if (N("plaque")) {
		r[0] = r[1] = r[2] = r[3] = adj(0, 16667, 0, 50000) * S;
		corners(r, 3, 3);
	} else if (N("frame")) {
		a = adj(0, 12500, 0, 50000) * S;
		box(0, 0, W, H);
		M(a, a); L(a, H - a); L(W - a, H - a); L(W - a, a); Z();
	} else if (N("halfFrame")) {
		b = adj(1, 33333, 0, 100000 * W / S) * S;
		a = adj(0, 33333, 0, 1e9) * S;
		if (a > H - H * b / W)
			a = H - H * b / W;
		M(0, 0); L(W, 0); L(W - W * a / H, a); L(b, a); L(b, H - H * b / W); L(0, H); Z();
	} else if (N("corner")) {
		a = adj(0, 50000, 0, 100000 * H / S) * S;
		b = adj(1, 50000, 0, 100000 * W / S) * S;
		M(0, 0); L(b, 0); L(b, H - a); L(W, H - a); L(W, H); L(0, H); Z();
	} else if (N("diagStripe")) {
		a = adj(0, 50000, 0, 100000);
		M(0, H * a); L(W * a, 0); L(W, 0); L(0, H); Z();
	} else if (N("can") || N("flowChartMagneticDisk")) {
		a = *n == 'c' ? adj(0, 25000, 0, 50000 * H / S) * S / 2 : H / 6;
		M(0, a); A(W / 2, a, 180, 180); L(W, H - a); A(W / 2, a, 0, 180); Z();
		M(W, a); A(W / 2, a, 0, 180);
	} else if (N("flowChartMagneticDrum")) {
		M(W / 6, 0); L(W * 5 / 6, 0); A(W / 6, H / 2, 270, 180); L(W / 6, H);
		A(W / 6, H / 2, 90, 180); Z();
		M(W * 5 / 6, H); A(W / 6, H / 2, 90, 180);
	} else if (N("cube")) {
		a = adj(0, 25000, 0, 100000) * S;
		M(0, a); L(a, 0); L(W, 0); L(W, H - a); L(W - a, H); L(0, H); Z();
		M(0, a); L(W - a, a); L(W, 0);
		M(W - a, a); L(W - a, H);
	} else if (N("bevel")) {
		a = adj(0, 12500, 0, 50000) * S;
		box(0, 0, W, H);
		M(a, a); L(W - a, a); L(W - a, H - a); L(a, H - a); L(a, a);
		M(0, 0); L(a, a); M(W, 0); L(W - a, a);
		M(W, H); L(W - a, H - a); M(0, H); L(a, H - a);
	} else if (N("foldedCorner")) {
		a = adj(0, 16667, 0, 50000) * S;
		M(0, 0); L(W, 0); L(W, H - a); L(W - a, H); L(0, H); Z();
		M(W - a, H); L(W - a * .8, H - a * .8); L(W, H - a);
	} else if (N("moon")) {
		a = adj(0, 50000, 0, 87500) * W;
		M(W, H); A(W, H / 2, 90, 180);
		A(W - a > W / 8 ? W - a : W / 8, H / 2, 270, -180); Z();
	} else if (N("lightningBolt")) {
		POLY(21600, 21600, 8472, 0, 12860, 6080, 11050, 6797, 16577, 12007, 14767, 12877,
		     21600, 21600, 10012, 14915, 12222, 13987, 5022, 9705, 7602, 8382, 0, 3890);
	} else if (N("sun")) {
		a = adj(0, 25000, 12500, 46875);
		for (i = 0; i < 8; i++) {
			double t = i * M_PI / 4, q = t + .19, p = t - .19, o = .5 - a + .035;

			M(W * (.5 + .5 * cos(t)), H * (.5 + .5 * sin(t)));
			L(W * (.5 + (o + .02) * cos(q)), H * (.5 + (o + .02) * sin(q)));
			L(W * (.5 + (o + .02) * cos(p)), H * (.5 + (o + .02) * sin(p)));
			Z();
		}
		oval(W / 2, H / 2, W * (.5 - a), H * (.5 - a));
	} else if (N("smileyFace")) {
		oval(W / 2, H / 2, W / 2, H / 2);
		a = (0 < nnum ? num[0] : 4653) / 100000 * H;
		for (i = 0; i < 2; i++) {
			M(W * (i ? .6137 : .3392) - W * .052, H * .351);
			A(W * .052, H * .052, 180, 360);
		}
		b = H * 16515 / 21600 - a;
		c = H * 16515 / 21600 + a * 3;
		M(W * 4969 / 21600, b);
		C(W * .40, c, W * .60, c, W * 16640 / 21600, b);
	} else if (N("mathPlus")) {
		a = adj(0, 23520, 0, 73490) * S / 2;
		b = W * .1325;
		c = H * .1325;
		M(b, H / 2 - a); L(W / 2 - a, H / 2 - a); L(W / 2 - a, c); L(W / 2 + a, c);
		L(W / 2 + a, H / 2 - a); L(W - b, H / 2 - a); L(W - b, H / 2 + a);
		L(W / 2 + a, H / 2 + a); L(W / 2 + a, H - c); L(W / 2 - a, H - c);
		L(W / 2 - a, H / 2 + a); L(b, H / 2 + a); Z();
	} else if (N("mathMinus")) {
		a = adj(0, 23520, 0, 100000) * H / 2;
		box(W * .1325, H / 2 - a, W * .8675, H / 2 + a);
	} else if (N("mathEqual") || N("mathNotEqual")) {
		a = adj(0, 23520, 0, 36745) * H;
		b = adj(*n && N("mathEqual") ? 1 : 2, 11760, 0, 100000) * H / 2;
		box(W * .1325, H / 2 - b - a, W * .8675, H / 2 - b);
		box(W * .1325, H / 2 + b, W * .8675, H / 2 + b + a);
		if (N("mathNotEqual")) {
			M(W * .60, H * .1); L(W * .70, H * .13); L(W * .40, H * .9); L(W * .30, H * .87); Z();
		}
	} else if (N("mathDivide")) {
		a = adj(0, 23520, 1000, 36745) * H / 2;
		b = adj(2, 11760, 1000, 36745) * H;
		c = adj(1, 5880, 0, 36745) * H;
		box(W * .1325, H / 2 - a, W * .8675, H / 2 + a);
		oval(W / 2, H / 2 - a - c - b, b, b);
		oval(W / 2, H / 2 + a + c + b, b, b);
	} else if (N("mathMultiply")) {
		double l = sqrt(W * W + H * H), x = W / l, y = H / l, m = l * .51965 / 2;

		a = adj(0, 23520, 0, 51965) * S / 2;
#define X(p_, q_) (W / 2 + (p_) * x - (q_) * y)
#define Y(p_, q_) (H / 2 + (p_) * y + (q_) * x)
		/* the two bars cross where their edges meet */
		b = a * (y / x < 1e-3 ? 0 : (1 - (x * x - y * y)) / (2 * x * y));
		c = a * (x / y < 1e-3 ? 0 : (1 + (x * x - y * y)) / (2 * x * y));
		M(X(-m, -a), Y(-m, -a)); L(X(-c, -a), Y(-c, -a));
		L(W - X(-m, -a), Y(-m, -a)); L(W - X(-m, a), Y(-m, a));
		L(X(b, -a), Y(b, -a)); L(X(m, -a), Y(m, -a)); L(X(m, a), Y(m, a));
		L(X(c, a), Y(c, a)); L(W - X(m, a), Y(m, a)); L(W - X(m, -a), Y(m, -a));
		L(X(-b, a), Y(-b, a)); L(X(-m, a), Y(-m, a)); Z();
#undef X
#undef Y
	} else if (N("star4") || N("star8") || N("star12") || N("star16") || N("star24") || N("star32")) {
		star(atoi(n + 4), adj(0, n[4] == '4' ? 12500 : 37500, 0, 50000), 1, 1);
	} else if (N("star6")) {
		star(6, adj(0, 28868, 0, 50000), 1.1547, 1);
	} else if (N("star7")) {
		star(7, adj(0, 34601, 0, 50000), 1.02572, 1.0521);
	} else if (N("star10")) {
		star(10, adj(0, 42533, 0, 50000), 1.05146, 1);
	} else if (N("heptagon")) {
		regular(7, -M_PI / 2);
	} else if (N("decagon")) {
		regular(10, 0);
	} else if (N("dodecagon")) {
		regular(12, M_PI / 12);
	} else if (N("rightArrow")) {
		arrow(0, 0);
	} else if (N("downArrow")) {
		arrow(0, 1);
	} else if (N("notchedRightArrow")) {
		arrow(1, 0);
	} else if (N("stripedRightArrow")) {
		arrow(2, 0);
	} else if (N("leftRightArrow") || N("leftRightRibbon")) {
		arrow(4, 0);
	} else if (N("upDownArrow")) {
		arrow(4, 1);
	} else if (N("leftArrow") || N("upArrow")) {
		double t = adj(0, 50000, 0, 100000) / 2;

		if (*n == 'l') {
			a = adj(1, 50000, 0, 100000 * W / S) * S;
			t *= H;
			M(0, H / 2); L(a, 0); L(a, H / 2 - t); L(W, H / 2 - t); L(W, H / 2 + t);
			L(a, H / 2 + t); L(a, H); Z();
		} else {
			a = adj(1, 50000, 0, 100000 * H / S) * S;
			t *= W;
			M(W / 2, 0); L(W, a); L(W / 2 + t, a); L(W / 2 + t, H); L(W / 2 - t, H);
			L(W / 2 - t, a); L(0, a); Z();
		}
	} else if (N("quadArrow")) {
		b = adj(1, 22500, 0, 50000) * S;
		a = adj(0, 22500, 0, 100000) * S / 2;
		c = adj(2, 22500, 0, 50000) * S;
		if (a > b)
			a = b;
		M(0, H / 2); L(c, H / 2 - b); L(c, H / 2 - a); L(W / 2 - a, H / 2 - a);
		L(W / 2 - a, c); L(W / 2 - b, c); L(W / 2, 0); L(W / 2 + b, c); L(W / 2 + a, c);
		L(W / 2 + a, H / 2 - a); L(W - c, H / 2 - a); L(W - c, H / 2 - b); L(W, H / 2);
		L(W - c, H / 2 + b); L(W - c, H / 2 + a); L(W / 2 + a, H / 2 + a); L(W / 2 + a, H - c);
		L(W / 2 + b, H - c); L(W / 2, H); L(W / 2 - b, H - c); L(W / 2 - a, H - c);
		L(W / 2 - a, H / 2 + a); L(c, H / 2 + a); L(c, H / 2 + b); Z();
	} else if (N("bentUpArrow")) {
		a = adj(0, 25000, 0, 50000) * S;
		b = adj(1, 25000, 0, 50000) * S;
		c = adj(2, 25000, 0, 50000) * S;
		M(0, H - a); L(W - b - a / 2, H - a); L(W - b - a / 2, c); L(W - 2 * b, c);
		L(W - b, 0); L(W, c); L(W - b + a / 2, c); L(W - b + a / 2, H); L(0, H); Z();
	} else if (N("bentArrow")) {
		a = adj(0, 25000, 0, 50000) * S;
		b = adj(1, 25000, 0, 50000) * S;
		c = adj(2, 25000, 0, 50000) * S;
		r[0] = adj(3, 43750, 0, 100000) * S;
		if (r[0] < a)
			r[0] = a;
		r[1] = r[0] - a;
		M(0, H); L(0, b - a / 2 + r[0]); A(r[0], r[0], 180, 90); L(W - c, b - a / 2);
		L(W - c, 0); L(W, b); L(W - c, 2 * b); L(W - c, b + a / 2); L(r[0], b + a / 2);
		if (r[1] > 0)
			A(r[1], r[1], 270, -90);
		L(a, H); Z();
	} else if (N("uturnArrow")) {
		a = adj(0, 25000, 0, 50000) * S;
		b = adj(1, 25000, 0, 50000) * S;
		c = adj(2, 25000, 0, 50000) * S;
		r[0] = adj(3, 43750, 0, 100000) * S;
		r[2] = adj(4, 75000, 0, 100000) * H;
		if (r[0] < a)
			r[0] = a;
		r[1] = r[0] - a;
		r[3] = W - b + a / 2;		/* the arm's right edge */
		M(0, H); L(0, r[0]); A(r[0], r[0], 180, 90); L(r[3] - r[0], 0);
		A(r[0], r[0], 270, 90); L(r[3], r[2] - c); L(W, r[2] - c); L(W - b, r[2]);
		L(W - 2 * b, r[2] - c); L(r[3] - a, r[2] - c); L(r[3] - a, r[0]);
		if (r[1] > 0)
			A(r[1], r[1], 0, -90);
		L(r[0], a);
		if (r[1] > 0)
			A(r[1], r[1], 270, -90);
		L(a, H); Z();
	} else if (N("leftUpArrow")) {
		a = adj(0, 25000, 0, 50000) * S;
		b = adj(1, 25000, 0, 50000) * S;
		c = adj(2, 25000, 0, 50000) * S;
		M(0, H - b); L(c, H - 2 * b); L(c, H - b - a / 2); L(W - b - a / 2, H - b - a / 2);
		L(W - b - a / 2, c); L(W - 2 * b, c); L(W - b, 0); L(W, c); L(W - b + a / 2, c);
		L(W - b + a / 2, H - b + a / 2); L(c, H - b + a / 2); L(c, H); Z();
	} else if (N("flowChartInputOutput")) {
		POLY(5, 5, 1, 0, 5, 0, 4, 5, 0, 5);
	} else if (N("flowChartPreparation")) {
		POLY(10, 10, 0, 5, 2, 0, 8, 0, 10, 5, 8, 10, 2, 10);
	} else if (N("flowChartManualInput")) {
		POLY(5, 5, 0, 1, 5, 0, 5, 5, 0, 5);
	} else if (N("flowChartManualOperation")) {
		POLY(5, 5, 0, 0, 5, 0, 4, 5, 1, 5);
	} else if (N("flowChartMerge") || N("flowChartOfflineStorage")) {
		POLY(2, 2, 0, 0, 2, 0, 1, 2);
	} else if (N("flowChartExtract")) {
		POLY(2, 2, 0, 2, 1, 0, 2, 2);
	} else if (N("flowChartOffpageConnector")) {
		POLY(10, 10, 0, 0, 10, 0, 10, 8, 5, 10, 0, 8);
	} else if (N("flowChartPunchedCard")) {
		POLY(5, 5, 0, 1, 1, 0, 5, 0, 5, 5, 0, 5);
	} else if (N("flowChartCollate")) {
		POLY(2, 2, 0, 0, 2, 0, 1, 1, 2, 2, 0, 2, 1, 1);
	} else if (N("flowChartSort")) {
		POLY(2, 2, 0, 1, 1, 0, 2, 1, 1, 2);
		M(0, H / 2); L(W, H / 2);
	} else if (N("flowChartPredefinedProcess")) {
		box(0, 0, W, H);
		M(W / 8, 0); L(W / 8, H); M(W * 7 / 8, 0); L(W * 7 / 8, H);
	} else if (N("flowChartInternalStorage")) {
		box(0, 0, W, H);
		M(W / 8, 0); L(W / 8, H); M(0, H / 8); L(W, H / 8);
	} else if (N("flowChartSummingJunction") || N("flowChartOr")) {
		oval(W / 2, H / 2, W / 2, H / 2);
		a = N("flowChartOr") ? 0 : .35355;
		if (a > 0) {
			M(W * (.5 - a), H * (.5 - a)); L(W * (.5 + a), H * (.5 + a));
			M(W * (.5 + a), H * (.5 - a)); L(W * (.5 - a), H * (.5 + a));
		} else {
			M(W / 2, 0); L(W / 2, H); M(0, H / 2); L(W, H / 2);
		}
	} else if (N("flowChartOnlineStorage")) {
		M(W / 6, 0); L(W, 0); A(W / 6, H / 2, 270, -180); L(W / 6, H);
		A(W / 6, H / 2, 90, 180); Z();
	} else if (N("flowChartDisplay")) {
		M(0, H / 2); L(W / 6, 0); L(W * 5 / 6, 0); A(W / 6, H / 2, 270, 180); L(W / 6, H); Z();
	} else if (N("flowChartMagneticTape")) {
		M(W / 2, H); A(W / 2, H / 2, 90, 322); L(W, H * .813); L(W, H); Z();
	} else if (N("flowChartDocument")) {
		M(0, 0); L(W, 0); L(W, H * 17322 / 21600);
		C(W / 2, H * 17322 / 21600, W / 2, H * 23922 / 21600, 0, H * 20172 / 21600); Z();
	} else if (N("flowChartMultidocument")) {
		a = W * 18595 / 21600;
		b = H * 3675 / 21600;
		M(0, b); L(W * 1532 / 21600, b); L(W * 1532 / 21600, b / 2); L(W * 2972 / 21600, b / 2);
		L(W * 2972 / 21600, 0); L(W, 0); L(W, H * 14392 / 21600); L(W * 20000 / 21600, H * 14467 / 21600);
		L(W * 20000 / 21600, H * 16252 / 21600); L(a, H * 16352 / 21600); L(a, H * 18022 / 21600);
		C(W * 9298 / 21600, H * 18022 / 21600, W * 9298 / 21600, H * 23542 / 21600, 0, H * 20782 / 21600);
		Z();
		M(W * 1532 / 21600, b); L(a, b); L(a, H * 18022 / 21600);
		M(W * 2972 / 21600, b / 2); L(W * 20000 / 21600, b / 2); L(W * 20000 / 21600, H * 16252 / 21600);
	} else if (N("wave") || N("doubleWave") || N("flowChartPunchedTape")) {
		int two = N("doubleWave");

		a = N("flowChartPunchedTape") ? H / 10 : adj(0, two ? 6250 : 12500, 0, two ? 12500 : 20000) * H;
		M(0, a);
		if (two) {
			wave(a, a, 0, W / 2);
			wave(a, a, W / 2, W);
		} else {
			wave(a, a, 0, W);
		}
		L(W, H - a);
		if (two) {
			C(W * 5 / 6, H - a + a * 10 / 3, W * 4 / 6, H - a - a * 10 / 3, W / 2, H - a);
			C(W * 2 / 6, H - a + a * 10 / 3, W * 1 / 6, H - a - a * 10 / 3, 0, H - a);
		} else {
			C(W * 2 / 3, H - a + a * 10 / 3, W / 3, H - a - a * 10 / 3, 0, H - a);
		}
		Z();
	} else if (N("teardrop")) {
		a = adj(0, 100000, 0, 200000);
		M(0, H / 2); A(W / 2, H / 2, 180, 90);
		C(W / 2 + W / 6 * a, 0, W / 2 + W / 3 * a, H / 2 - H / 2 * a, W / 2 + W / 2 * a, H / 2 - H / 2 * a);
		C(W / 2 + W / 2 * a, H / 2 - H / 3 * a, W, H / 2 - H / 6 * a, W, H / 2);
		A(W / 2, H / 2, 0, 180); Z();
	} else if (N("noSmoking")) {
		a = adj(0, 18750, 0, 50000) * S;
		oval(W / 2, H / 2, W / 2, H / 2);
		/* two halves are left out */
		for (i = 0; i < 2; i++) {
			double rx = W / 2 - a, ry = H / 2 - a, m = rx < ry ? rx : ry;
			double t = m > 0 && a / 2 < m ? asin(a / 2 / m) * 180 / M_PI : 90;
			double f = 45 + 180 * i;

			if (rx <= 0 || ry <= 0)
				break;
			M(W / 2 + rx * cos((f + t) * M_PI / 180), H / 2 + ry * sin((f + t) * M_PI / 180));
			A(rx, ry, f + t, 180 - 2 * t); Z();
		}
	} else if (N("wedgeRectCallout")) {
		bubble(0);
	} else if (N("wedgeEllipseCallout")) {
		bubble(1);
	} else if (!strncmp(n, "borderCallout", 13) || !strncmp(n, "accentBorderCallout", 19) ||
		   !strncmp(n, "callout", 7) || !strncmp(n, "accentCallout", 13)) {
		int k = n[strlen(n) - 1] - '0', q = k < 1 ? 2 : k > 3 ? 4 : k + 1;
		static const double usual[3][8] = {
			{ 18750, -8333, 112500, -38333 }, { 18750, -8333, 18750, -16667, 112500, -46667 },
			{ 18750, -8333, 18750, -16667, 100000, -16667, 112963, -8333 }
		};

		box(0, 0, W, H);
		for (i = 0; i < q; i++) {
			const double *u = nnum >= 2 * q ? num : usual[q - 2];

			(i ? L : M)(W * u[2 * i + 1] / 100000, H * u[2 * i] / 100000);
		}
	} else if (N("pieWedge")) {
		M(0, H); A(W, H, 180, 90); L(W, H); Z();
	} else if (N("irregularSeal1")) {
		POLY(21600, 21600, 10800, 5800, 14522, 0, 14155, 5325, 18380, 4457, 16702, 7315,
		     21097, 8137, 17607, 10475, 21600, 13290, 16837, 12942, 18145, 18095, 14020, 14457,
		     13247, 19737, 10532, 14935, 8485, 21600, 7715, 15627, 4762, 17617, 5667, 13937,
		     135, 14587, 3722, 11775, 0, 8615, 4627, 7617, 370, 2295, 7312, 6320, 8352, 2295);
	} else if (N("irregularSeal2")) {
		POLY(21600, 21600, 11462, 4342, 14790, 0, 14525, 5777, 18007, 3172, 16380, 6532,
		     21600, 6645, 16985, 9402, 18270, 11290, 16380, 12310, 18877, 15632, 14640, 14350,
		     14942, 17370, 12180, 15935, 11612, 18842, 9872, 17370, 8700, 19712, 7527, 18125,
		     4917, 21600, 4805, 18240, 1285, 17825, 3330, 15370, 0, 12877, 3935, 11592,
		     1172, 8270, 5372, 7817, 4502, 3625, 8550, 6382, 9722, 1887);
	} else if (N("nonIsoscelesTrapezoid")) {
		a = adj(0, 25000, 0, 50000 * W / S) * S;
		b = adj(1, 25000, 0, 50000 * W / S) * S;
		M(a, 0); L(W - b, 0); L(W, H); L(0, H); Z();
	} else if (N("funnel")) {
		M(0, H / 4); A(W / 2, H / 4, 180, 180); L(W * .62, H * .93);
		A(W * .12, H * .07, 0, 180); Z();
		M(W * .04, H / 4); A(W * .46, H * .2, 180, 360); Z();
	} else if (N("gear6") || N("gear9")) {
		int teeth = n[4] - '0';

		for (i = 0; i < 4 * teeth; i++) {
			double q = (i - .5) * M_PI / (2 * teeth) - M_PI / 2 + (i & 1 ? .04 : -.04) *
				(i & 2 ? -1 : 1), o = (i & 2) ? .37 : .5;

			(i ? L : M)(W / 2 + W * o * cos(q), H / 2 + H * o * sin(q));
		}
		Z();
	} else if (N("rightArrowCallout") || N("leftArrowCallout") || N("upArrowCallout") ||
		   N("downArrowCallout")) {
		int side = *n == 'r' ? 0 : *n == 'd' ? 1 : *n == 'l' ? 2 : 3;
		double w = side & 1 ? H : W, h = side & 1 ? W : H, p[11][2];

		a = adj(0, 25000, 0, 100000) * S / 2;
		b = adj(1, 25000, 0, 50000) * S;
		c = w - adj(2, 25000, 0, 100000) * S;
		r[0] = adj(3, 64977, 0, 100000) * w;
		if (r[0] > c)
			r[0] = c;
		p[0][0] = p[10][0] = 0;
		p[1][0] = p[2][0] = p[8][0] = p[9][0] = r[0];
		p[3][0] = p[4][0] = p[6][0] = p[7][0] = c;
		p[5][0] = w;
		p[0][1] = p[1][1] = 0;
		p[2][1] = p[3][1] = h / 2 - a;
		p[4][1] = h / 2 - b;
		p[5][1] = h / 2;
		for (i = 6; i < 11; i++)
			p[i][1] = h - p[10 - i][1];
		for (i = 0; i < 11; i++) {
			double x = side > 1 ? w - p[i][0] : p[i][0], y = p[i][1];

			(i ? L : M)(side & 1 ? y : x, side & 1 ? x : y);
		}
		Z();
	} else if (N("leftRightUpArrow")) {
		a = adj(0, 25000, 0, 50000) * S;
		b = adj(1, 25000, 0, 50000) * S;
		c = adj(2, 25000, 0, 50000) * S;
		M(0, H - b); L(c, H - 2 * b); L(c, H - b - a / 2); L(W / 2 - a / 2, H - b - a / 2);
		L(W / 2 - a / 2, c); L(W / 2 - b, c); L(W / 2, 0); L(W / 2 + b, c); L(W / 2 + a / 2, c);
		L(W / 2 + a / 2, H - b - a / 2); L(W - c, H - b - a / 2); L(W - c, H - 2 * b);
		L(W, H - b); L(W - c, H); L(W - c, H - b + a / 2); L(c, H - b + a / 2); L(c, H); Z();
	} else if (N("circularArrow") || N("leftCircularArrow")) {
		double t = adj(0, 12500, 1000, 25000) * S, h = adj(4, 12500, 0, 25000) * S;
		double k = *n == 'l' ? -1 : 1;	/* the other way round */
		double to = degrees(2, k < 0 ? 1142319 : 20457681) * M_PI / 180;
		double from = degrees(3, 10800000), rx, ry;

		rx = W / 2 - h;
		ry = H / 2 - h;
		b = fmod(k * (to * 180 / M_PI - from) + 720, 360) * k;
		from *= M_PI / 180;
		M(W / 2 + (rx + t / 2) * cos(from), H / 2 + (ry + t / 2) * sin(from));
		A(rx + t / 2, ry + t / 2, from * 180 / M_PI, b);
		L(W / 2 + (rx + h) * cos(to), H / 2 + (ry + h) * sin(to));
		c = to + k * .35;
		L(W / 2 + rx * cos(c), H / 2 + ry * sin(c));
		L(W / 2 + (rx - h) * cos(to), H / 2 + (ry - h) * sin(to));
		L(W / 2 + (rx - t / 2) * cos(to), H / 2 + (ry - t / 2) * sin(to));
		A(rx - t / 2, ry - t / 2, to * 180 / M_PI, -b); Z();
	} else if (!strncmp(n, "curved", 6) && strstr(n, "Arrow")) {
		/* a band bent to the side its name says, with its head at the end */
		int side = n[6] == 'R' ? 0 : n[6] == 'L' ? 1 : n[6] == 'D' ? 2 : 3;
		double w = side > 1 ? H : W, h = side > 1 ? W : H, q[14][2];
		static const double way[14][2] = {	/* from where it comes; six Bezier points */
			{ 1, 0 }, { .45, 0 }, { 0, .17 }, { 0, .4 }, { 0, .61 }, { .28, .78 }, { .75, .82 },
			{ .75, .7 }, { 1, .87 }, { .75, 1 }, { .75, .93 },
			{ .28, .9 }, { 0, .7 }, { 0, .5 }
		};

		for (i = 0; i < 14; i++) {
			double x = way[i][0] * w, y = way[i][1] * h;

			if (side == 1 || side == 3)
				x = w - x;
			q[i][0] = side > 1 ? y : x;
			q[i][1] = side > 1 ? x : y;
		}
		M(q[0][0], q[0][1]);
		C(q[1][0], q[1][1], q[2][0], q[2][1], q[3][0], q[3][1]);
		C(q[4][0], q[4][1], q[5][0], q[5][1], q[6][0], q[6][1]);
		for (i = 7; i < 11; i++)
			L(q[i][0], q[i][1]);
		C(q[11][0], q[11][1], q[12][0], q[12][1], q[13][0], q[13][1]);
		L(q[3][0], q[3][1]);
		C(side > 1 ? .05 * W : q[3][0], side > 1 ? q[3][1] : .05 * H, q[0][0], q[0][1],
		  q[0][0], q[0][1]);
		Z();
	} else if (N("ribbon2") || N("ribbon") || N("ellipseRibbon") || N("ellipseRibbon2")) {
		int up = n[strlen(n) - 1] == '2';		/* the middle is higher */
		double y, g;

		a = adj(0, 16667, 0, 33333) * H;
		b = adj(1, 50000, 25000, 75000) * W / 2;
		g = W / 32;
#define V(y_) (up ? (y_) : H - (y_))
		y = H - a;			/* the ends' foot is at H */
		M(0, V(H)); L(W / 8, V((a + H) / 2)); L(0, V(a)); L(W / 2 - b, V(a));
		L(W / 2 - b, V(0)); L(W / 2 + b, V(0)); L(W / 2 + b, V(a)); L(W, V(a));
		L(W * 7 / 8, V((a + H) / 2)); L(W, V(H)); L(W / 2 + b - 4 * g, V(H));
		L(W / 2 + b - 4 * g, V(y)); L(W / 2 - b + 4 * g, V(y)); L(W / 2 - b + 4 * g, V(H)); Z();
		M(W / 2 - b, V(a)); L(W / 2 - b, V(y)); L(W / 2 - b + 4 * g, V(H));
		M(W / 2 + b, V(a)); L(W / 2 + b, V(y)); L(W / 2 + b - 4 * g, V(H));
#undef V
	} else if (N("horizontalScroll") || N("verticalScroll")) {
		a = adj(0, 12500, 0, 25000) * S;
		if (*n == 'h') {
			M(0, 1.5 * a); A(a / 2, a / 2, 180, 90); L(W - a, a); L(W - a, a / 2);
			A(a / 2, a / 2, 180, 180); L(W, H - 1.5 * a); A(a / 2, a / 2, 0, 90);
			L(a, H - a); L(a, H - a / 2); A(a / 2, a / 2, 0, 180); Z();
			M(W - a, a); L(W - a / 2, a); A(a / 2, a / 2, 90, -90);
			M(a, H - a); L(a, 1.5 * a); A(a / 2, a / 2, 0, -90);
		} else {
			M(a / 2, H); A(a / 2, a / 2, 90, 180); L(a, H - a); L(a, a / 2);
			A(a / 2, a / 2, 180, 90); L(W - a / 2, 0); A(a / 2, a / 2, 270, 180);
			L(W - a, a); L(W - a, H - a / 2); A(a / 2, a / 2, 0, 90); Z();
			M(W - a, a); L(1.5 * a, a); A(a / 2, a / 2, 90, -90);
			M(a, H - a); L(a, H - a / 2); A(a / 2, a / 2, 0, 90);
		}
	} else {
		return 0;
	}
	return 1;
#undef N
}

struct path *path_preset(const char *name, const double *m, int n, double w, double h)
{
	W = w > 1 ? w : 1;
	H = h > 1 ? h : 1;
	S = W < H ? W : H;
	num = m;
	nnum = n;
	path_start(W, H);
	if (draw(name))
		return path_done();
	path_free(path_done());
	return NULL;
}
