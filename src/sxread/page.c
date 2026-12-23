/*
 * page.c - carries out a page's drawing commands (part of the PDF Reader,
 * see pdf.h): colours, lines and shapes, text and pictures.
 *
 * Letters are drawn once for each size and place within a pixel and then
 * copied from a cache. A picture is read at the detail the zoom needs
 * and no more: JPEGs at 1/2, 1/4 or 1/8 (which is also much quicker to
 * unpack), the others by averaging squares of pixels as their rows come
 * in, so even a big scan never is in memory whole. It appears on the page
 * as it is read. The last pictures are kept, because another zoom often
 * needs no more detail.
 *
 * Not done: JBIG2 and JPEG 2000 pictures (a grey box with a cross), mesh
 * shadings, and blending other than Multiply.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "pdf.h"
#include "../sxview/tjpgd.h"

/* only for the JPEGs TJpgDec can't read: progressive and four-colour */
static void *stb_get(size_t n) { return mtry(n); }
static void *stb_grow(void *p, size_t n) { return mgrow(p, n); }
#define STBI_MALLOC(n)		stb_get(n)
#define STBI_REALLOC(p, n)	stb_grow(p, n)
#define STBI_FREE(p)		mfree(p)
#define STBI_ONLY_JPEG
#define STBI_NO_SIMD
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "../sxview/stb_image.h"

int page_missing, page_part;

/* ---------- matrices ---------- */

/* r = a, then b */
static void mul(double r[6], const double a[6], const double b[6])
{
	double t[6];

	t[0] = a[0] * b[0] + a[1] * b[2];
	t[1] = a[0] * b[1] + a[1] * b[3];
	t[2] = a[2] * b[0] + a[3] * b[2];
	t[3] = a[2] * b[1] + a[3] * b[3];
	t[4] = a[4] * b[0] + a[5] * b[2] + b[4];
	t[5] = a[4] * b[1] + a[5] * b[3] + b[5];
	memcpy(r, t, sizeof(t));
}

static int invert(double r[6], const double m[6])
{
	double d = m[0] * m[3] - m[1] * m[2];

	if (fabs(d) < 1e-12)
		return 0;
	r[0] = m[3] / d;
	r[1] = -m[1] / d;
	r[2] = -m[2] / d;
	r[3] = m[0] / d;
	r[4] = -(m[4] * r[0] + m[5] * r[2]);
	r[5] = -(m[4] * r[1] + m[5] * r[3]);
	return 1;
}

static void at(const double m[6], double x, double y, double *ox, double *oy)
{
	*ox = x * m[0] + y * m[2] + m[4];
	*oy = x * m[1] + y * m[3] + m[5];
}

/* ---------- functions: numbers in, numbers out ---------- */

#define FMAX	32

struct func {
	int type, m, n;
	double dom[16], rng[2 * FMAX];
	int has_rng;
	/* 0: a table */
	int size[8], bps;
	uchar *tab;
	size_t tab_len;
	double enc[16], dec[2 * FMAX];
	/* 2: a power */
	double c0[FMAX], c1[FMAX], ex;
	/* 3: parts */
	int k;
	struct func **part;
	double *bounds, *penc;
	/* 4: a small program */
	uchar *prog;
	size_t prog_len;
};

static struct func *func_open(struct ob o, int depth)
{
	struct func *f;
	struct ob d;
	int i, n;

	if (ob_type(o) != T_DICT || depth > 6)
		return NULL;
	f = mget(sizeof(*f));
	f->type = ob_int(dict_get(o, "FunctionType"), -1);
	f->m = arr_nums(dict_get(o, "Domain"), f->dom, 16) / 2;
	n = arr_nums(dict_get(o, "Range"), f->rng, 2 * FMAX) / 2;
	f->has_rng = n > 0;
	f->n = n;
	if (f->m < 1)
		return NULL;
	switch (f->type) {
	case 0: {
		double v[8];
		if (arr_nums(dict_get(o, "Size"), v, 8) < f->m || !n || f->m > 8)
			return NULL;
		for (i = 0; i < f->m; i++) {
			f->size[i] = v[i] < 1 ? 1 : v[i] > 65535 ? 65535 : (int)v[i];
			f->enc[2 * i] = 0;
			f->enc[2 * i + 1] = f->size[i] - 1;
		}
		f->bps = ob_int(dict_get(o, "BitsPerSample"), 8);
		if (f->bps < 1 || f->bps > 32)
			return NULL;
		memcpy(f->dec, f->rng, sizeof(f->dec));
		arr_nums(dict_get(o, "Encode"), f->enc, 2 * f->m);
		arr_nums(dict_get(o, "Decode"), f->dec, 2 * n);
		f->tab = stream_all(o, &f->tab_len);
		return f->tab ? f : NULL;
	}
	case 2:
		f->c1[0] = 1;
		n = arr_nums(dict_get(o, "C0"), f->c0, FMAX);
		i = arr_nums(dict_get(o, "C1"), f->c1, FMAX);
		f->n = n > i ? n : i;
		if (f->n < 1)
			f->n = 1;
		f->ex = ob_num(dict_get(o, "N"), 1);
		return f;
	case 3:
		d = dict_get(o, "Functions");
		f->k = arr_len(d);
		if (f->k < 1 || f->k > 256)
			return NULL;
		f->part = mget(f->k * sizeof(*f->part));
		f->bounds = mget((f->k + 1) * sizeof(double));
		f->penc = mget(2 * f->k * sizeof(double));
		for (i = 0; i < f->k; i++) {
			f->part[i] = func_open(arr_get(d, i), depth + 1);
			if (!f->part[i])
				return NULL;
			f->penc[2 * i + 1] = 1;
		}
		f->n = f->part[0]->n;
		arr_nums(dict_get(o, "Bounds"), f->bounds, f->k - 1);
		f->bounds[f->k - 1] = f->dom[1];
		arr_nums(dict_get(o, "Encode"), f->penc, 2 * f->k);
		return f;
	case 4:
		f->prog = stream_all(o, &f->prog_len);
		return f->prog && n ? f : NULL;
	}
	return NULL;
}

static double clampd(double v, double lo, double hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static double table_at(const struct func *f, size_t i)
{
	size_t bit = i * f->bps, k;
	double v = 0;

	if (f->bps == 8)
		return i < f->tab_len ? f->tab[i] / 255.0 : 0;
	if ((bit + f->bps + 7) / 8 > f->tab_len)
		return 0;
	for (k = bit; k < bit + f->bps; k++)
		v = v * 2 + (f->tab[k >> 3] >> (7 - (k & 7)) & 1);
	return v / (ldexp(1, f->bps) - 1);
}

/* the program of a type 4 function: its place after the closing brace */
static const uchar *calc(const uchar *p, const uchar *e, double *s, int *np, int run, int depth)
{
	int n = *np, i, j;
	const uchar *a = NULL, *b = NULL;	/* the last two { } parts */

	while (p < e) {
		const uchar *t = skip_ws(p, e);
		char w[12];
		double x, y;
		p = skip_token(t, e);
		if (t >= e || *t == '}')
			break;
		if (*t == '{') {
			if (depth > 20)
				return e;
			a = b;
			b = t + 1;
			p = calc(b, e, s, &n, 0, depth + 1);
			continue;
		}
		if (!run)
			continue;
		if (ctab[*t] & C_NUM) {
			get_num(t, e, &x);
			if (n < 90)
				s[n++] = x;
			continue;
		}
		i = p - t < 11 ? p - t : 11;
		memcpy(w, t, i);
		w[i] = 0;
		x = n > 0 ? s[n - 1] : 0;
		y = n > 1 ? s[n - 2] : 0;
#define ONE(name, val)	else if (!strcmp(w, name)) { if (n > 0) s[n - 1] = (val); }
#define TWO(name, val)	else if (!strcmp(w, name)) { if (n > 1) { n--; s[n - 1] = (val); } }
		if (!strcmp(w, "if")) {
			if (n > 0 && s[--n] != 0 && b)
				calc(b, e, s, &n, 1, depth + 1);
		} else if (!strcmp(w, "ifelse")) {
			if (n > 0 && a && b)
				calc(s[--n] != 0 ? a : b, e, s, &n, 1, depth + 1);
		} else if (!strcmp(w, "dup")) {
			if (n > 0 && n < 90) {
				s[n] = x;
				n++;
			}
		} else if (!strcmp(w, "pop")) {
			n -= n > 0;
		} else if (!strcmp(w, "exch")) {
			if (n > 1) {
				s[n - 1] = y;
				s[n - 2] = x;
			}
		} else if (!strcmp(w, "copy")) {
			i = (int)x;
			n -= n > 0;
			if (i > 0 && i <= n && n + i < 90) {
				memcpy(s + n, s + n - i, i * sizeof(*s));
				n += i;
			}
		} else if (!strcmp(w, "index")) {
			i = (int)x;
			if (n > 0 && i >= 0 && i < n - 1)
				s[n - 1] = s[n - 2 - i];
		} else if (!strcmp(w, "roll")) {
			i = (int)y;
			j = (int)x;
			n -= n > 1 ? 2 : n;
			if (i > 0 && i <= n) {
				double q[90];
				int k;
				j = ((j % i) + i) % i;
				memcpy(q, s + n - i, i * sizeof(*s));
				for (k = 0; k < i; k++)
					s[n - i + (k + j) % i] = q[k];
			}
		} else if (!strcmp(w, "true") || !strcmp(w, "false")) {
			if (n < 90)
				s[n++] = w[0] == 't';
		}
		TWO("add", y + x)
		TWO("sub", y - x)
		TWO("mul", y * x)
		TWO("div", x ? y / x : 0)
		TWO("idiv", (int)x ? (int)y / (int)x : 0)
		TWO("mod", (int)x ? (int)y % (int)x : 0)
		TWO("exp", pow(y, x))
		TWO("atan", fmod(atan2(y, x) * 180 / M_PI + 360, 360))
		TWO("eq", y == x)
		TWO("ne", y != x)
		TWO("gt", y > x)
		TWO("ge", y >= x)
		TWO("lt", y < x)
		TWO("le", y <= x)
		TWO("and", (int)y & (int)x)
		TWO("or", (int)y | (int)x)
		TWO("xor", (int)y ^ (int)x)
		TWO("bitshift", x > 0 ? (int)y << ((int)x & 31) : (int)y >> (-(int)x & 31))
		ONE("neg", -x)
		ONE("abs", fabs(x))
		ONE("ceiling", ceil(x))
		ONE("floor", floor(x))
		ONE("round", floor(x + 0.5))
		ONE("truncate", x < 0 ? ceil(x) : floor(x))
		ONE("cvi", (int)x)
		ONE("cvr", x)
		ONE("sqrt", x > 0 ? sqrt(x) : 0)
		ONE("sin", sin(x * M_PI / 180))
		ONE("cos", cos(x * M_PI / 180))
		ONE("ln", x > 0 ? log(x) : 0)
		ONE("log", x > 0 ? log10(x) : 0)
		ONE("not", x == 0 || x == 1 ? x == 0 : ~(int)x)
#undef ONE
#undef TWO
	}
	*np = n;
	return p;
}

static void func_run(const struct func *f, const double *in, double *out)
{
	double x[8];
	int i, j;

	for (i = 0; i < f->m && i < 8; i++)
		x[i] = clampd(in[i], f->dom[2 * i], f->dom[2 * i + 1]);
	switch (f->type) {
	case 0: {
		/* between the table's points along the first number, the
		 * nearest point along the others */
		size_t pos = 0, step = 1;
		double fr = 0;
		int more = 0;
		for (i = 0; i < f->m; i++) {
			double w = f->dom[2 * i + 1] - f->dom[2 * i], v;
			int k;
			v = f->enc[2 * i] + (w ? (x[i] - f->dom[2 * i]) / w : 0) *
			    (f->enc[2 * i + 1] - f->enc[2 * i]);
			v = clampd(v, 0, f->size[i] - 1);
			k = i ? (int)(v + 0.5) : (int)v;
			if (!i) {
				fr = v - k;
				more = k + 1 < f->size[0];
			}
			pos += k * step;
			step *= f->size[i];
		}
		for (j = 0; j < f->n; j++) {
			double v = table_at(f, pos * f->n + j);
			if (more && fr > 0)
				v += (table_at(f, (pos + 1) * f->n + j) - v) * fr;
			out[j] = f->dec[2 * j] + v * (f->dec[2 * j + 1] - f->dec[2 * j]);
		}
		break;
	}
	case 2: {
		double p = f->ex == 1 ? x[0] : x[0] > 0 ? pow(x[0], f->ex) : f->ex == 0;
		for (j = 0; j < f->n; j++)
			out[j] = f->c0[j] + p * (f->c1[j] - f->c0[j]);
		break;
	}
	case 3: {
		double lo, hi, v;
		for (i = 0; i < f->k - 1 && x[0] >= f->bounds[i]; i++)
			;
		lo = i ? f->bounds[i - 1] : f->dom[0];
		hi = f->bounds[i];
		v = hi > lo ? (x[0] - lo) / (hi - lo) : 0;
		v = f->penc[2 * i] + v * (f->penc[2 * i + 1] - f->penc[2 * i]);
		func_run(f->part[i], &v, out);
		break;
	}
	case 4: {
		double s[100];
		const uchar *p = memchr(f->prog, '{', f->prog_len);
		int n = 0;
		for (i = 0; i < f->m; i++)
			s[n++] = x[i];
		if (p)
			calc(p + 1, f->prog + f->prog_len, s, &n, 1, 0);
		for (j = 0; j < f->n; j++)
			out[j] = n >= f->n ? s[n - f->n + j] : 0;
		break;
	}
	}
	if (f->has_rng)
		for (j = 0; j < f->n; j++)
			out[j] = clampd(out[j], f->rng[2 * j], f->rng[2 * j + 1]);
}

/* ---------- colour spaces ---------- */

enum { S_GREY, S_RGB, S_CMYK, S_LAB, S_INDEX, S_TINT, S_PATTERN };

struct space {
	int kind, n;
	struct space *base;
	uchar *look;			/* S_INDEX: 256 colours, r g b */
	int hival;
	struct func *fn;		/* S_TINT: its colours -> base's */
	int none;			/* S_TINT: a separation called None */
	double rng[4], white[3];	/* S_LAB */
	const uchar *id;		/* where it is written, to find it again */
	struct space *next;
};

static struct space grey_space = { .kind = S_GREY, .n = 1 };
static struct space rgb_space = { .kind = S_RGB, .n = 3 };
static struct space cmyk_space = { .kind = S_CMYK, .n = 4 };
static struct space pat_space = { .kind = S_PATTERN, .n = 0 };
static struct space *spaces;		/* the page's */

static int to8(double v)
{
	return v <= 0 ? 0 : v >= 1 ? 255 : (int)(v * 255 + 0.5);
}

static void space_rgb(const struct space *sp, const double *c, int rgb[3])
{
	switch (sp->kind) {
	case S_GREY:
		rgb[0] = rgb[1] = rgb[2] = to8(c[0]);
		return;
	case S_RGB:
		rgb[0] = to8(c[0]);
		rgb[1] = to8(c[1]);
		rgb[2] = to8(c[2]);
		return;
	case S_CMYK: {
		int k = 255 - to8(c[3]), i;
		for (i = 0; i < 3; i++)
			rgb[i] = (255 - to8(c[i])) * k / 255;
		return;
	}
	case S_LAB: {
		double y = (c[0] + 16) / 116, v[3], x, z, r, g, b;
		int i;
		v[0] = y + c[1] / 500;
		v[1] = y;
		v[2] = y - c[2] / 200;
		for (i = 0; i < 3; i++)
			v[i] = v[i] > 6.0 / 29 ? v[i] * v[i] * v[i] :
			       (v[i] - 4.0 / 29) * 108 / 841;
		x = v[0] * 0.9505;		/* white is white, whatever its light */
		y = v[1];
		z = v[2] * 1.089;
		r = 3.2406 * x - 1.5372 * y - 0.4986 * z;
		g = -0.9689 * x + 1.8758 * y + 0.0415 * z;
		b = 0.0557 * x - 0.2040 * y + 1.0570 * z;
		rgb[0] = to8(r <= 0 ? 0 : pow(r, 1 / 2.2));
		rgb[1] = to8(g <= 0 ? 0 : pow(g, 1 / 2.2));
		rgb[2] = to8(b <= 0 ? 0 : pow(b, 1 / 2.2));
		return;
	}
	case S_INDEX: {
		int i = c[0] < 0 ? 0 : c[0] > sp->hival ? sp->hival : (int)c[0], k;
		for (k = 0; k < 3; k++)
			rgb[k] = sp->look[i * 3 + k];
		return;
	}
	case S_TINT: {
		double out[FMAX] = { 0 };
		if (sp->fn) {
			func_run(sp->fn, c, out);
			space_rgb(sp->base, out, rgb);
		} else {
			rgb[0] = rgb[1] = rgb[2] = 255 - to8(c[0]);
		}
		return;
	}
	}
	rgb[0] = rgb[1] = rgb[2] = 128;
}

static struct space *space_open(struct ob o, struct ob res, int depth)
{
	struct space *s;
	struct ob a, b;
	char name[64];
	int i;

	o = resolve(o);
	if (depth > 8)
		return &grey_space;
	if (ob_type(o) == T_NAME) {
		ob_name(o, name, sizeof(name));
		if (!strcmp(name, "DeviceGray") || !strcmp(name, "G") || !strcmp(name, "CalGray"))
			return &grey_space;
		if (!strcmp(name, "DeviceRGB") || !strcmp(name, "RGB") || !strcmp(name, "CalRGB"))
			return &rgb_space;
		if (!strcmp(name, "DeviceCMYK") || !strcmp(name, "CMYK"))
			return &cmyk_space;
		if (!strcmp(name, "Pattern"))
			return &pat_space;
		a = dict_get(dict_get(res, "ColorSpace"), name);
		return a.p && !name_is(a, name) ? space_open(a, res, depth + 1) : &grey_space;
	}
	if (ob_type(o) != T_ARR)
		return &grey_space;
	for (s = spaces; s; s = s->next)
		if (s->id == o.p)
			return s;
	ob_name(arr_get(o, 0), name, sizeof(name));
	a = arr_get(o, 1);
	if (!name[0])
		return &grey_space;
	if (!strcmp(name, "ICCBased")) {
		i = ob_int(dict_get(a, "N"), 3);
		return i == 1 ? &grey_space : i == 4 ? &cmyk_space : &rgb_space;
	}
	if (strcmp(name, "Lab") && strcmp(name, "Indexed") && strcmp(name, "I") &&
	    strcmp(name, "Separation") && strcmp(name, "DeviceN") && strcmp(name, "Pattern"))
		return space_open(arr_get(o, 0), res, depth + 1);
	s = mget(sizeof(*s));
	s->id = o.p;
	if (!strcmp(name, "Lab")) {
		s->kind = S_LAB;
		s->n = 3;
		s->rng[0] = s->rng[2] = -100;
		s->rng[1] = s->rng[3] = 100;
		arr_nums(dict_get(a, "Range"), s->rng, 4);
	} else if (name[0] == 'I') {
		uchar *t;
		size_t n = 0;
		int bn, k;
		s->kind = S_INDEX;
		s->n = 1;
		s->base = space_open(a, res, depth + 1);
		s->hival = ob_int(arr_get(o, 2), 255);
		if (s->hival < 0 || s->hival > 255)
			s->hival = 255;
		b = arr_get(o, 3);
		if (ob_type(b) == T_DICT) {
			t = stream_all(b, &n);
		} else {
			t = mget(256 * 4);
			n = ob_string(b, t, 256 * 4);
		}
		s->look = mget(256 * 3);
		bn = s->base->n;
		for (i = 0; i <= s->hival && t && bn > 0 && (size_t)(i + 1) * bn <= n; i++) {
			double c[FMAX];
			int rgb[3];
			for (k = 0; k < bn && k < FMAX; k++) {
				c[k] = t[i * bn + k] / 255.0;
				if (s->base->kind == S_LAB)
					c[k] = k ? s->base->rng[2 * k - 2] + c[k] *
					       (s->base->rng[2 * k - 1] - s->base->rng[2 * k - 2]) :
					       c[k] * 100;
			}
			space_rgb(s->base, c, rgb);
			for (k = 0; k < 3; k++)
				s->look[i * 3 + k] = rgb[k];
		}
		mfree(t);
	} else if (!strcmp(name, "Pattern")) {
		s->kind = S_PATTERN;
		s->base = space_open(a, res, depth + 1);
	} else {
		s->kind = S_TINT;
		s->n = ob_type(a) == T_ARR ? arr_len(a) : 1;
		s->none = name_is(a, "None");
		if (s->n > FMAX)
			s->n = FMAX;
		s->base = space_open(arr_get(o, 2), res, depth + 1);
		s->fn = func_open(arr_get(o, 3), 0);
		if (s->fn && (s->fn->m > s->n || s->fn->n < s->base->n))
			s->fn = NULL;
	}
	s->next = spaces;
	spaces = s;
	return s;
}

/* ---------- the state commands change ---------- */

struct ink {
	struct space *sp;
	double c[FMAX];
	struct ob pat;			/* a pattern instead */
	struct paint pt;
	int ready;
};

struct gs {
	double m[6];
	struct clip clip;
	struct mask *soft;		/* a soft mask, or NULL */
	struct clip both;		/* the two together, when it has a mask */
	struct ink fill, stroke;
	double lw, miter, dash[8], dphase;
	int cap, join, ndash;
	double ca, CA, all;		/* all: how solid the group it is in is */
	int mult, all_mult;
	struct font *font;
	double size, tc, tw, tz, tl, rise;
	int mode;
	struct gs *up;
};

static struct gs *g;
static int g_depth;
static double base_m[6];		/* what the page starts with */
static double tm[6], tlm[6];
static int nested;			/* forms in forms */
static int no_colour;			/* in a letter or tile that takes the outer colour */
static int hidden;			/* in a layer that is off */
static struct mask *text_clip;

static void push(void)
{
	struct gs *n;

	if (g_depth > 500)
		fail(too_large);
	n = mget(sizeof(*n));
	*n = *g;
	n->up = g;
	if (n->clip.m)
		n->clip.m->ref++;
	if (n->soft)
		n->soft->ref++;
	n->both.m = NULL;
	g = n;
	g_depth++;
}

static void pop(void)
{
	struct gs *o = g;

	if (!g->up)
		return;
	mask_free(g->clip.m);
	mask_free(g->both.m);
	mask_free(g->soft);
	g = g->up;
	mfree(o);
	g_depth--;
}

static void clip_box(struct clip *c, int x0, int y0, int x1, int y1)
{
	if (x0 > c->x0) c->x0 = x0;
	if (y0 > c->y0) c->y0 = y0;
	if (x1 < c->x1) c->x1 = x1;
	if (y1 < c->y1) c->y1 = y1;
	if (c->x1 < c->x0) c->x1 = c->x0;
	if (c->y1 < c->y0) c->y1 = c->y0;
	if (c->m && (c->x0 >= c->x1 || c->y0 >= c->y1)) {
		mask_free(c->m);
		c->m = NULL;
	}
}

static void area_changed(void);

static void clip_nothing(struct clip *c)
{
	area_changed();
	mask_free(c->m);
	c->m = NULL;
	c->x1 = c->x0;
	c->y1 = c->y0;
}

/* what may be drawn on: the clip and the soft mask */
static const struct clip *area(void)
{
	struct clip *b = &g->both;
	const struct mask *s = g->soft, *c = g->clip.m;
	struct mask *m;
	int x, y;

	if (!s)
		return &g->clip;
	if (b->m)
		return b;
	*b = g->clip;
	b->m = NULL;
	clip_box(b, s->x0, s->y0, s->x1, s->y1);
	if (b->x0 >= b->x1 || b->y0 >= b->y1)
		return b;
	m = mget(sizeof(*m) + (size_t)((b->x1 - b->x0 + 7) >> 3) * (b->y1 - b->y0));
	m->ref = 1;
	m->x0 = b->x0;
	m->y0 = b->y0;
	m->x1 = b->x1;
	m->y1 = b->y1;
	m->stride = (b->x1 - b->x0 + 7) >> 3;
	for (y = m->y0; y < m->y1; y++) {
		uchar *o = m->bits + (size_t)(y - m->y0) * m->stride;
		for (x = m->x0; x < m->x1; x++)
			if (mask_bit(s, x, y) && (!c || mask_bit(c, x, y)))
				o[(x - m->x0) >> 3] |= 0x80 >> ((x - m->x0) & 7);
	}
	b->m = m;
	return b;
}

static void area_changed(void)
{
	mask_free(g->both.m);
	g->both.m = NULL;
}

/* the outline being built becomes part of the clip */
static void clip_outline(struct clip *c, int evenodd)
{
	struct mask *m = ra_mask(evenodd, c);

	area_changed();
	if (!m) {
		clip_nothing(c);
		return;
	}
	mask_free(c->m);
	c->m = m;
	clip_box(c, m->x0, m->y0, m->x1, m->y1);
}

static void space_set(struct ink *k, struct space *sp)
{
	int i;

	k->sp = sp;
	k->pat.p = NULL;
	for (i = 0; i < FMAX; i++)
		k->c[i] = sp->kind == S_TINT ? 1 : 0;
	if (sp->kind == S_CMYK)
		k->c[3] = 1;
	k->ready = 0;
}

static struct paint *ink_paint(struct ink *k, double alpha)
{
	if (!k->ready) {
		int rgb[3];
		const struct space *sp = k->sp;
		if (sp->kind == S_PATTERN)
			sp = sp->base ? sp->base : &grey_space;
		space_rgb(sp, k->c, rgb);
		paint_set(&k->pt, rgb[0], rgb[1], rgb[2],
			  sp->kind == S_TINT && sp->none ? 0 : to8(alpha * g->all),
			  g->mult || g->all_mult);
		k->ready = 1;
	}
	return &k->pt;
}

/* ---------- the path, in pixels ---------- */

struct pt { double x, y; };

static struct pt *pts;
static uchar *ops;			/* M, L, C (takes three points), Z */
static int npts, nops, cap_pts, cap_ops;
static struct pt cur, begin;

static void path_reset(void)
{
	npts = nops = 0;
}

static void path_op(int op, int n, const struct pt *p)
{
	if (nops >= cap_ops) {
		cap_ops = cap_ops ? cap_ops * 2 : 256;
		ops = mgrow(ops, cap_ops);
	}
	if (npts + 3 > cap_pts) {
		cap_pts = cap_pts ? cap_pts * 2 : 256;
		pts = mgrow(pts, cap_pts * sizeof(*pts));
	}
	ops[nops++] = op;
	while (n--)
		pts[npts++] = *p++;
}

static void path_to(int op, double x, double y)
{
	struct pt p;

	at(g->m, x, y, &p.x, &p.y);
	if (op == 'L' && !nops)
		op = 'M';
	path_op(op, 1, &p);
	cur = p;
	if (op == 'M')
		begin = p;
}

static void path_curve(struct pt a, struct pt b, struct pt c)
{
	struct pt p[3] = { a, b, c };

	if (!nops)
		path_op('M', 1, &cur);
	path_op('C', 3, p);
	cur = c;
}

static struct pt dev(double x, double y)
{
	struct pt p;

	at(g->m, x, y, &p.x, &p.y);
	return p;
}

/* does the path consist of upright boxes only, all drawn the same way
 * round? Then each is one box to fill, with sharp edges. */
static int boxes(void)
{
	int i = 0, n = 0, p = 0, way = 0;

	while (i < nops) {
		int k = 0, a;
		const struct pt *q = pts + p;
		if (ops[i] != 'M')
			return 0;
		for (i++; i < nops && ops[i] == 'L'; i++)
			k++;
		if (i < nops && ops[i] == 'Z')
			i++;
		else if (i < nops && ops[i] != 'M')
			return 0;
		p += k + 1;
		if (k == 0 && i >= nops)	/* a move at the end */
			break;
		if (k == 4 && fabs(q[4].x - q[0].x) < 0.01 && fabs(q[4].y - q[0].y) < 0.01)
			k = 3;
		if (k != 3)
			return 0;
		if (!((fabs(q[0].y - q[1].y) < 0.02 && fabs(q[1].x - q[2].x) < 0.02 &&
		       fabs(q[2].y - q[3].y) < 0.02 && fabs(q[3].x - q[0].x) < 0.02) ||
		      (fabs(q[0].x - q[1].x) < 0.02 && fabs(q[1].y - q[2].y) < 0.02 &&
		       fabs(q[2].x - q[3].x) < 0.02 && fabs(q[3].y - q[0].y) < 0.02)))
			return 0;
		a = (q[1].x - q[0].x) * (q[2].y - q[0].y) - (q[1].y - q[0].y) * (q[2].x - q[0].x) > 0 ?
		    1 : -1;
		if (n && a != way)
			return 0;
		way = a;
		n++;
	}
	return n;
}

static int whole(double v)
{
	return v < -30000 ? -30000 : v > 30000 ? 30000 : (int)floor(v + 0.5);
}

/* from a to b in whole pixels, never nothing: a rule stays visible */
static void snap(double a, double b, int *i, int *j)
{
	if (a > b) {
		double t = a; a = b; b = t;
	}
	*i = whole(a);
	*j = whole(b);
	if (*j <= *i) {
		*i = whole(a - 0.5);
		*j = *i + 1;
	}
}

static void path_outline(void)
{
	int i, p = 0;

	ra_begin();
	for (i = 0; i < nops; i++)
		switch (ops[i]) {
		case 'M':
			ra_moved(pts[p].x, pts[p].y);
			p++;
			break;
		case 'L':
			ra_lined(pts[p].x, pts[p].y);
			p++;
			break;
		case 'C':
			ra_cubicd(pts[p].x, pts[p].y, pts[p + 1].x, pts[p + 1].y,
				  pts[p + 2].x, pts[p + 2].y);
			p += 3;
			break;
		}
}

static void paint_pattern(struct ink *k, double alpha, struct ob res);

static void fill_path(int evenodd, struct ob res)
{
	struct paint *pt;
	int n;

	if (!nops || hidden || g->clip.x0 >= g->clip.x1 || g->clip.y0 >= g->clip.y1)
		return;
	if (g->fill.sp->kind == S_PATTERN && g->fill.pat.p) {
		push();
		path_outline();
		clip_outline(&g->clip, evenodd);
		if (g->clip.x0 < g->clip.x1)
			paint_pattern(&g->fill, g->ca, res);
		pop();
		return;
	}
	pt = ink_paint(&g->fill, g->ca);
	n = boxes();
	if (n && (!evenodd || n == 1)) {
		int i, p = 0;
		for (i = 0; i < nops && n > 0; n--) {
			const struct pt *q = pts + p;
			int x0, y0, x1, y1;
			snap(q[0].x, q[2].x, &x0, &x1);
			snap(q[0].y, q[2].y, &y0, &y1);
			fill_box(x0, y0, x1, y1, pt, area());
			for (i++, p++; i < nops && ops[i] == 'L'; i++)
				p++;
			if (i < nops && ops[i] == 'Z')
				i++;
		}
		return;
	}
	path_outline();
	ra_fill(evenodd, pt, area());
}

static void clip_path(int evenodd)
{
	if (nops && boxes() == 1) {
		double x0 = pts[0].x, x1 = pts[2].x, y0 = pts[0].y, y1 = pts[2].y, t;
		if (x0 > x1) {
			t = x0; x0 = x1; x1 = t;
		}
		if (y0 > y1) {
			t = y0; y0 = y1; y1 = t;
		}
		area_changed();
		/* a hair over the edge isn't another pixel */
		clip_box(&g->clip, whole(floor(x0 + 0.05)), whole(floor(y0 + 0.05)),
			 whole(ceil(x1 - 0.05)), whole(ceil(y1 - 0.05)));
		return;
	}
	path_outline();
	clip_outline(&g->clip, evenodd);
}

/* ---------- lines ---------- */

static double sw;			/* half the width, in pixels */
static struct pt round_pt[33];		/* a circle that wide */
static int nround;

static void quad4(struct pt a, struct pt b, struct pt c, struct pt d)
{
	ra_moved(a.x, a.y);
	ra_lined(b.x, b.y);
	ra_lined(c.x, c.y);
	ra_lined(d.x, d.y);
}

static void blob(struct pt p)
{
	int i;

	ra_moved(p.x + round_pt[0].x, p.y + round_pt[0].y);
	for (i = 1; i < nround; i++)
		ra_lined(p.x + round_pt[i].x, p.y + round_pt[i].y);
}

/* to the side of the line from a to b, half a width long */
static struct pt side(struct pt a, struct pt b)
{
	double dx = b.x - a.x, dy = b.y - a.y, l = sqrt(dx * dx + dy * dy);
	struct pt n = { 0, 0 };

	if (l > 0) {
		n.x = -dy * sw / l;
		n.y = dx * sw / l;
	}
	return n;
}

/* where two pieces meet; all parts go round the same way as the pieces, so
 * that they add up instead of making holes */
static void joint(struct pt p, struct pt n0, struct pt n1)
{
	double c = n0.x * n1.y - n0.y * n1.x, d = n0.x * n1.x + n0.y * n1.y, h = sw * sw;
	struct pt a, b, t;

	if (fabs(c) < 1e-6 * h && d > 0)
		return;
	if (g->join == 1) {
		blob(p);
		return;
	}
	if (c > 0) {
		a.x = p.x - n1.x; a.y = p.y - n1.y;
		b.x = p.x - n0.x; b.y = p.y - n0.y;
	} else {
		a.x = p.x + n0.x; a.y = p.y + n0.y;
		b.x = p.x + n1.x; b.y = p.y + n1.y;
	}
	ra_moved(p.x, p.y);
	ra_lined(a.x, a.y);
	/* the tip is 1 / cos(half the turn) away */
	if (g->join == 0 && h + d > 1e-6 * h && 2 * h / (h + d) <= g->miter * g->miter) {
		double k = h / (h + d) * (c > 0 ? -1 : 1);
		t.x = p.x + (n0.x + n1.x) * k;
		t.y = p.y + (n0.y + n1.y) * k;
		ra_lined(t.x, t.y);
	}
	ra_lined(b.x, b.y);
}

/* a run of points as a line with ends */
static void draw_run(const struct pt *p, int n, int closed)
{
	struct pt first = { 0, 0 }, last = { 0, 0 };
	int i, have = 0;

	for (i = 0; i + 1 < n; i++) {
		struct pt a = p[i], b = p[i + 1], s;
		if (a.x == b.x && a.y == b.y)
			continue;
		s = side(a, b);
		if (!closed && g->cap == 2) {	/* square ends stick out */
			if (!have) {
				a.x -= s.y;
				a.y += s.x;
			}
			if (i + 2 == n) {
				b.x += s.y;
				b.y -= s.x;
			}
		}
		quad4((struct pt){ a.x + s.x, a.y + s.y }, (struct pt){ b.x + s.x, b.y + s.y },
		      (struct pt){ b.x - s.x, b.y - s.y }, (struct pt){ a.x - s.x, a.y - s.y });
		if (have && sw > 0.8)
			joint(p[i], last, s);
		if (!have)
			first = s;
		last = s;
		have = 1;
	}
	if (!have) {			/* a point: seen only with round or square ends */
		if (n && g->cap == 1)
			blob(p[0]);
		else if (n && g->cap == 2)
			quad4((struct pt){ p->x - sw, p->y - sw }, (struct pt){ p->x + sw, p->y - sw },
			      (struct pt){ p->x + sw, p->y + sw }, (struct pt){ p->x - sw, p->y + sw });
		return;
	}
	if (closed && sw > 0.8)
		joint(p[0], last, first);
	else if (!closed && g->cap == 1 && sw > 0.8) {
		blob(p[0]);
		blob(p[n - 1]);
	}
}

static struct pt *flat;			/* a part of the path without curves */
static int nflat, cap_flat;

static void flat_add(double x, double y)
{
	if (nflat == cap_flat) {
		cap_flat = cap_flat ? cap_flat * 2 : 256;
		flat = mgrow(flat, cap_flat * sizeof(*flat));
	}
	flat[nflat].x = x;
	flat[nflat++].y = y;
}

/* straight, upright, solid lines: boxes with sharp edges */
static int draw_upright(int closed, struct paint *pt)
{
	int i, w = whole(sw * 2);

	if (pt->a < 255 || pt->mul)
		return 0;
	for (i = 0; i + 1 < nflat; i++)
		if (fabs(flat[i].x - flat[i + 1].x) > 0.02 && fabs(flat[i].y - flat[i + 1].y) > 0.02)
			return 0;
	if (nflat < 2 || (g->join == 1 && sw > 2 && nflat > 2) || (g->cap == 1 && sw > 2 && !closed))
		return 0;
	if (w < 1)
		w = 1;
	for (i = 0; i + 1 < nflat; i++) {
		struct pt a = flat[i], b = flat[i + 1];
		int x0, y0, x1, y1;
		double e0 = closed || i > 0 || g->cap ? sw : 0;
		double e1 = closed || i + 2 < nflat || g->cap ? sw : 0, t;
		if (fabs(a.x - b.x) <= 0.02) {
			if (fabs(a.y - b.y) <= 0.02 && !g->cap)
				continue;
			if (a.y > b.y) {
				t = a.y; a.y = b.y; b.y = t;
				t = e0; e0 = e1; e1 = t;
			}
			x0 = whole(a.x - w / 2.0);
			x1 = x0 + w;
			snap(a.y - e0, b.y + e1, &y0, &y1);
		} else {
			if (a.x > b.x) {
				t = a.x; a.x = b.x; b.x = t;
				t = e0; e0 = e1; e1 = t;
			}
			y0 = whole(a.y - w / 2.0);
			y1 = y0 + w;
			snap(a.x - e0, b.x + e1, &x0, &x1);
		}
		fill_box(x0, y0, x1, y1, pt, area());
	}
	return 1;
}

/* the dashes of the run in flat[] */
static void draw_dashes(double scale)
{
	struct pt run[64];
	double left, total = 0;
	int i, k = 0, on = 1, n = 0, count = 0;

	for (i = 0; i < g->ndash; i++)
		total += g->dash[i] * scale;
	left = g->dphase * scale;
	if (total <= 0.1) {
		draw_run(flat, nflat, 0);
		return;
	}
	left = fmod(left, total * 2);
	if (left < 0)
		left += total * 2;
	while (left >= g->dash[k] * scale) {
		left -= g->dash[k] * scale;
		k = (k + 1) % g->ndash;
		on ^= 1;
	}
	left = g->dash[k] * scale - left;
	if (on)
		run[n++] = flat[0];
	for (i = 0; i + 1 < nflat; i++) {
		struct pt a = flat[i], b = flat[i + 1];
		double dx = b.x - a.x, dy = b.y - a.y, l = sqrt(dx * dx + dy * dy), d = 0;
		if (l > 20000)			/* mostly off the page */
			return;
		while (l - d > left) {
			struct pt q;
			d += left;
			q.x = a.x + dx * d / l;
			q.y = a.y + dy * d / l;
			if (on) {
				run[n++] = q;
				draw_run(run, n, 0);
				n = 0;
			} else {
				run[0] = q;
				n = 1;
			}
			on ^= 1;
			k = (k + 1) % g->ndash;
			left = g->dash[k] * scale;
			if (++count > 20000)
				return;
		}
		left -= l - d;
		if (on) {
			if (n == 63) {
				draw_run(run, n, 0);
				run[0] = run[62];
				n = 1;
			}
			run[n++] = b;
		}
	}
	if (on && n > 1)
		draw_run(run, n, 0);
}

static void stroke_path(struct ob res)
{
	double scale = sqrt(fabs(g->m[0] * g->m[3] - g->m[1] * g->m[2]));
	struct paint *pt;
	int i = 0, p = 0, k, pattern;

	if (!nops || hidden || g->clip.x0 >= g->clip.x1 || g->clip.y0 >= g->clip.y1)
		return;
	sw = g->lw * scale / 2;
	if (sw < 0.5)
		sw = 0.5;		/* thin lines are a pixel wide */
	nround = sw < 2 ? 8 : sw < 6 ? 16 : 32;
	for (k = 0; k < nround; k++) {
		round_pt[k].x = sw * cos(k * 2 * M_PI / nround);
		round_pt[k].y = -sw * sin(k * 2 * M_PI / nround);
	}
	pattern = g->stroke.sp->kind == S_PATTERN && g->stroke.pat.p;
	pt = ink_paint(&g->stroke, g->CA);
	ra_begin();
	while (i < nops) {
		int closed = 0;
		nflat = 0;
		if (ops[i] == 'M') {
			flat_add(pts[p].x, pts[p].y);
			p++;
			i++;
		}
		for (; i < nops && ops[i] != 'M'; i++) {
			if (ops[i] == 'L') {
				flat_add(pts[p].x, pts[p].y);
				p++;
			} else if (ops[i] == 'C') {
				struct pt a = nflat ? flat[nflat - 1] : pts[p];
				const struct pt *q = pts + p;
				double d = fabs(a.x - q[0].x) + fabs(a.y - q[0].y) +
					   fabs(q[0].x - q[1].x) + fabs(q[0].y - q[1].y) +
					   fabs(q[1].x - q[2].x) + fabs(q[1].y - q[2].y);
				int n = d > 4000 ? 64 : 2 + (int)sqrt(d);
				for (k = 1; k <= n; k++) {
					double t = (double)k / n, u = 1 - t;
					double w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t,
					       w3 = t * t * t;
					flat_add(w0 * a.x + w1 * q[0].x + w2 * q[1].x + w3 * q[2].x,
						 w0 * a.y + w1 * q[0].y + w2 * q[1].y + w3 * q[2].y);
				}
				p += 3;
			} else {
				closed = 1;
				i++;
				break;
			}
		}
		if (closed && nflat)
			flat_add(flat[0].x, flat[0].y);
		if (!nflat || (nflat == 1 && !g->cap))
			continue;
		if (g->ndash)
			draw_dashes(scale);
		else if (pattern || !draw_upright(closed, pt))
			draw_run(flat, nflat, closed);
		tick();
	}
	if (pattern) {
		push();
		clip_outline(&g->clip, 0);
		if (g->clip.x0 < g->clip.x1)
			paint_pattern(&g->stroke, g->CA, res);
		pop();
	} else {
		ra_fill(0, pt, area());
	}
}

/* ---------- pictures: reading ---------- */

struct pict {
	struct pict *next;
	int num, mask;			/* its object; read as a stencil */
	int W, H;			/* its own size */
	int w, h, red;			/* here: 1/red of it */
	int bpp;			/* 1 grey (a stencil: how much ink), 3 colour */
	uchar *px;
};

static struct pict *picts;		/* the last used first */

struct place;
static void place_part(struct place *pl, int ready);

static void pict_free(struct pict *p)
{
	if (p) {
		mfree(p->px);
		mfree(p);
	}
}

/* room for n more bytes: the pictures used longest ago go first */
static int picts_trim(size_t n)
{
	while (picts && mem_left() < n) {
		struct pict **pp = &picts, *p;
		while ((*pp)->next)
			pp = &(*pp)->next;
		p = *pp;
		*pp = NULL;
		pict_free(p);
	}
	return mem_left() >= n;
}

#define ROOM	(700L << 10)	/* what a page needs besides a picture */

/* the memory for a picture of this many colours, with less detail if it
 * doesn't fit; two: only 1/2, 1/4 and 1/8 will do */
static struct pict *pict_new(int W, int H, int red, int bpp, int two)
{
	struct pict *p;
	size_t n;

	for (;;) {
		n = (size_t)((W + red - 1) / red) * ((H + red - 1) / red) * bpp;
		if (n < (3L << 20) && picts_trim(n + ROOM))
			break;
		red = two ? red * 2 : red + 1;
		if (red > (two ? 8 : 64))
			return NULL;
	}
	p = mget(sizeof(*p));
	p->W = W;
	p->H = H;
	p->red = red;
	p->w = (W + red - 1) / red;
	p->h = (H + red - 1) / red;
	p->bpp = bpp;
	p->px = mget(n);
	memset(p->px, 255, n);
	return p;
}

/* TJpgDec reads through here */
struct jin {
	struct st *s;
	struct pict *p;
	struct place *pl;
	int done, shown;
	const uchar *look;		/* the colours of one ink, or NULL */
	int flip;			/* 255 is dark */
};

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n)
{
	struct st *s = ((struct jin *)jd->device)->s;
	size_t got = 0;

	if (buf)
		return st_read(s, buf, n);
	while (got < n) {
		size_t k;
		if (s->p >= s->e && !s->fill(s))
			break;
		k = s->e - s->p < (long)(n - got) ? (size_t)(s->e - s->p) : n - got;
		s->p += k;
		got += k;
	}
	return got;
}

/* these rows of the picture are there */
static int jpg_rows(JDEC *jd, unsigned y0, unsigned y1)
{
	struct jin *j = jd->device;
	struct pict *p = j->p;
	uchar *o = p->px + (size_t)y0 * p->w * p->bpp, *e = p->px + (size_t)y1 * p->w * p->bpp;

	if (j->look) {
		for (; o < e; o += p->bpp)
			memcpy(o, j->look + o[0] * 3, p->bpp);
	} else if (j->flip) {
		for (; o < e; o++)
			*o = 255 - *o;
	}
	j->done = y1;
	page_part = (int)((long)y1 * 100 / p->h);
	if (j->pl && (int)y1 - j->shown >= 16) {
		place_part(j->pl, y1);
		j->shown = y1;
	}
	host_tick();
	return 1;
}

static int adobe_mark(const uchar *p, const uchar *e)
{
	p += 2;
	while (e - p > 16 && p[0] == 0xff) {
		int n = p[2] << 8 | p[3];
		if (p[1] == 0xee && n >= 14 && !memcmp(p + 4, "Adobe", 5))
			return p[15];
		if (p[1] == 0xda || p[1] == 0xc0)
			break;
		p += n + 2;
	}
	return -1;
}

/* how many colours a JPEG has */
static int jpeg_colours(const uchar *p, const uchar *e)
{
	for (p += 2; e - p > 10 && p[0] == 0xff; p += 2 + (p[2] << 8 | p[3]))
		if (p[1] >= 0xc0 && p[1] <= 0xc2)
			return p[9];
	return 0;
}

static struct pict *read_jpeg(struct st *s, int red, struct place *pl, struct pict **shown,
			      int transform, struct ob im, struct space *sp)
{
	static uchar pool[32768];
	struct jin j = { s, NULL, pl, 0, 0, NULL, 0 };
	const uchar *p0 = s->p, *e0 = s->e;
	uchar *own = NULL, *d;
	struct pict *p;
	JDEC jd;
	JRESULT rc;
	int sc, w, h, n, x, y, c, mark, grey = 1, four;
	double dec[2];

	while (s->p < s->e && *s->p != 0xff)	/* line ends before it */
		s->p++;
	mark = adobe_mark(s->p, s->e);
	if (mark < 0)
		mark = transform;
	if (arr_nums(dict_get2(im, "Decode", "D"), dec, 2) == 2 && dec[0] > dec[1])
		j.flip = 1;
	if (sp && sp->n == 1 && sp->kind != S_GREY) {
		uchar *t = mget(256 * 3);
		for (x = 0; x < 256; x++) {
			double v = j.flip ? 255 - x : x;
			int rgb[3];
			if (sp->kind != S_INDEX)
				v /= 255;
			space_rgb(sp, &v, rgb);
			for (y = 0; y < 3; y++)
				t[3 * x + y] = rgb[y];
			grey &= rgb[0] == rgb[1] && rgb[1] == rgb[2];
		}
		j.look = t;
	}
	rc = mark == 0 ? JDR_FMT3 : jd_prepare(&jd, jpg_in, pool, sizeof(pool), &j);
	if (rc == JDR_OK) {
		for (sc = 3; sc > 0 && 1 << sc > red; sc--)
			;
		p = pict_new(jd.width, jd.height, 1 << sc, jd.ncomp == 1 && grey ? 1 : 3, 1);
		if (!p)
			return NULL;
		for (sc = 0; 1 << sc < p->red; sc++)
			;
		j.p = *shown = p;
		jd.px = p->px;
		jd.pw = p->w;
		jd.ph = p->h;
		jd.bpp = p->bpp;
		/* a cut one shows what it has, but not a row jpg_rows()
		 * hasn't given its colours */
		if (jd_decomp(&jd, jpg_rows, sc) != JDR_OK && (j.look || j.flip))
			memset(p->px + (size_t)j.done * p->w * p->bpp, 255,
			       (size_t)(p->h - j.done) * p->w * p->bpp);
		return p;
	}
	if (rc != JDR_FMT3 && rc != JDR_FMT2 && rc != JDR_FMT1)
		return NULL;
	stbi__sx_cmyk = j.flip ? 1 : 2;
	/* the whole file is needed in one piece */
	if (s->src) {
		size_t k;
		if (s->p != p0 || s->e != e0)
			return NULL;	/* the start is gone already */
		own = st_all(s, &k);
		p0 = own;
		e0 = own + k;
	}
	if (!stbi_info_from_memory(p0, e0 - p0, &w, &h, &c))
		return NULL;
	four = jpeg_colours(p0, e0) == 4;
	if (!picts_trim((size_t)w * h * c * 2 + ROOM))
		return NULL;
	d = stbi_load_from_memory(p0, e0 - p0, &w, &h, &c, 0);
	mfree(own);
	if (!d)
		return NULL;
	n = c <= 2 ? 1 : 3;
	p = pict_new(w, h, red, n, 0);
	for (y = 0; p && y < p->h; y++) {
		for (x = 0; x < p->w; x++) {
			long sum[3] = { 0, 0, 0 };
			int k = 0, i, jj;
			for (jj = y * p->red; jj < (y + 1) * p->red && jj < h; jj++)
				for (i = x * p->red; i < (x + 1) * p->red && i < w; i++, k++) {
					const uchar *q = d + ((size_t)jj * w + i) * c;
					int m;
					for (m = 0; m < n; m++)
						sum[m] += q[m];
				}
			for (i = 0; i < n; i++) {
				int v = sum[i] / k;
				if (j.look && n == 1)
					v = j.look[v * 3];
				else if (j.flip && !four)
					v = 255 - v;
				p->px[((size_t)y * p->w + x) * n + i] = v;
			}
		}
		tick();
	}
	mfree(d);
	*shown = p;
	return p;
}

/* a row of samples as bytes: 0..255, or the numbers themselves */
static void unpack(const uchar *r, int n, int bpc, int raw, uchar *o)
{
	int i, mask = (1 << bpc) - 1, up = raw ? 1 : bpc < 8 ? 255 / mask : 1;

	if (bpc == 8) {
		memcpy(o, r, n);
	} else if (bpc == 16) {
		for (i = 0; i < n; i++)
			o[i] = r[2 * i];
	} else {
		int sh = 8 - bpc;
		for (i = 0; i < n; i++) {
			o[i] = (*r >> sh & mask) * up;
			sh -= bpc;
			if (sh < 0) {
				sh = 8 - bpc;
				r++;
			}
		}
	}
}

/*
 * A picture of plain samples: its rows are added up red at a time and the
 * squares' means are kept. Black and white scans get a way of their own,
 * which skips over white paper 32 pixels at a time.
 */
static struct pict *read_rows(struct st *s, struct ob im, int W, int H, int bpc, struct space *sp,
			      int stencil, int red, struct place *pl, struct pict **shown)
{
	int n = stencil ? 1 : sp->n, idx = !stencil && sp->kind == S_INDEX, bpp, nn, i, x, y, k;
	int two = bpc == 1 && n == 1, bg = 1, plain = 1, part = 0;
	double dec[2 * FMAX];
	long bytes;
	uchar *row, *vals, *lut = NULL, *cols = NULL, ones[256], *sum_in = NULL;
	unsigned short *sum_at = NULL;
	unsigned *acc;
	struct pict *p;
	int key[8], nkey = 0;
	struct ob mk = dict_get(im, "Mask");

	if (n < 1 || n > FMAX || (long)W * n > 400000)
		return NULL;
	/* what the smallest and biggest sample mean */
	for (i = 0; i < n; i++) {
		dec[2 * i] = 0;
		dec[2 * i + 1] = 1;
		if (sp->kind == S_LAB && !stencil) {
			dec[2 * i] = i ? sp->rng[2 * i - 2] : 0;
			dec[2 * i + 1] = i ? sp->rng[2 * i - 1] : 100;
			plain = 0;
		}
	}
	{
		double d[2 * FMAX];
		if (arr_nums(dict_get2(im, "Decode", "D"), d, 2 * n) == 2 * n && !idx)
			for (i = 0; i < 2 * n; i++) {
				if (d[i] != dec[i])
					plain = 0;
				dec[i] = d[i];
			}
	}
	/* a stencil paints where the sample is 0 */
	if (two)
		bg = idx ? 1 : dec[1] >= dec[0];
	bpp = 1;
	if (idx) {
		cols = mget(256 * 3);
		for (i = 0; i < 256; i++) {
			const uchar *c = sp->look + 3 * (i > sp->hival ? sp->hival : i);
			memcpy(cols + 3 * i, c, 3);
			if (i <= sp->hival && i < 1 << (bpc > 8 ? 8 : bpc) && (c[0] != c[1] || c[1] != c[2]))
				bpp = 3;
		}
		two = 0;
	} else if (!stencil && sp->kind != S_GREY) {
		if (n == 1) {			/* one ink: all its shades at once */
			cols = mget(256 * 3);
			for (i = 0; i < 256; i++) {
				double c = dec[0] + (dec[1] - dec[0]) * i / 255;
				int rgb[3];
				space_rgb(sp, &c, rgb);
				for (k = 0; k < 3; k++)
					cols[3 * i + k] = rgb[k];
				if (rgb[0] != rgb[1] || rgb[1] != rgb[2])
					bpp = 3;
			}
			plain = 1;
			two = 0;
		} else {
			bpp = 3;
		}
	}
	if (ob_type(mk) == T_ARR && !stencil) {		/* colours to see through */
		double d[8];
		nkey = arr_nums(mk, d, 8) / 2;
		if (nkey != n)
			nkey = 0;
		for (i = 0; i < 2 * nkey; i++)
			key[i] = (int)d[i] * (idx || bpc >= 8 ? 1 : 255 / ((1 << bpc) - 1));
		two = 0;
	}
	p = pict_new(W, H, red, bpp, 0);
	if (!p)
		return NULL;
	*shown = p;
	red = p->red;
	bytes = ((long)W * n * bpc + 7) / 8;
	row = mget(bytes + 8);
	nn = cols ? bpp : n;			/* sums for each square */
	acc = mget((size_t)p->w * nn * sizeof(*acc));
	if (two) {			/* which square each byte begins in, and where */
		vals = NULL;
		sum_at = mget(bytes * sizeof(*sum_at));
		sum_in = mget(bytes);
		for (i = x = k = 0; i < bytes; i++) {
			sum_at[i] = x;
			sum_in[i] = k;
			for (k += 8; k >= red; k -= red)
				x++;
		}
		for (ones[0] = 0, i = 1; i < 256; i++)
			ones[i] = ones[i >> 1] + (i & 1);
	} else {
		vals = mget((size_t)W * n + 8);
	}
	if (!plain && !cols) {
		lut = mget(256 * n);
		for (i = 0; i < n; i++)
			for (k = 0; k < 256; k++)
				lut[i * 256 + k] = sp->kind == S_LAB ? k :
					to8(dec[2 * i] + (dec[2 * i + 1] - dec[2 * i]) * k / 255);
	}
	for (y = 0; y < H; ) {
		int rows = 0, got;
		uchar *o = p->px + (size_t)(y / red) * p->w * bpp;
		for (; rows < red && y < H; rows++, y++) {
			got = st_read(s, row, bytes);
			if (got <= 0) {
				if (!rows)
					goto done;
				y = H;		/* the rest is missing */
				break;
			}
			if (got < bytes)
				memset(row + got, bg ? 255 : 0, bytes - got);
			if (two) {
				uchar white = bg ? 255 : 0;
				int b;
				if (W & 7)	/* what is after the last pixel */
					row[bytes - 1] = bg ? row[bytes - 1] | 255 >> (W & 7) :
							 row[bytes - 1] & ~(255 >> (W & 7));
				for (b = 0; b < bytes; b++) {
					int v, at_;
					/* white paper goes by quickly */
					while (b + 4 <= bytes && row[b] == white &&
					       row[b + 1] == white && row[b + 2] == white &&
					       row[b + 3] == white)
						b += 4;
					if (b >= bytes)
						break;
					v = row[b] ^ white;
					if (!v)
						continue;
					/* the 8 pixels go into one or more sums */
					for (x = sum_at[b], k = red - sum_in[b], at_ = 8; v; k = red) {
						if (k >= at_) {
							acc[x] += ones[v];
							break;
						}
						at_ -= k;
						acc[x++] += ones[v >> at_];
						v &= (1 << at_) - 1;
					}
				}
				continue;
			}
			unpack(row, W * n, bpc, idx, vals);
			if (nkey) {
				uchar *v = vals;
				for (x = 0; x < W; x++, v += n) {
					for (i = 0; i < n; i++)
						if (v[i] < key[2 * i] || v[i] > key[2 * i + 1])
							break;
					if (i == n) {
						if (idx) {	/* white, as the paper */
							acc[x / red * nn] += 255;
							if (nn == 3) {
								acc[x / red * 3 + 1] += 255;
								acc[x / red * 3 + 2] += 255;
							}
						} else {
							memset(v, sp->kind == S_CMYK ? 0 : 255, n);
						}
					} else if (idx) {
						for (i = 0; i < nn; i++)
							acc[x / red * nn + i] += cols[3 * v[0] + i];
					}
				}
				if (idx)
					continue;
			}
			{
				unsigned *a = acc, *end = acc + (size_t)p->w * nn;
				const uchar *v = vals, *ve = vals + (size_t)W * n;
				if (cols && nn == 1) {
					for (; a < end; a++)
						for (k = red; k && v < ve; k--)
							*a += cols[3 * *v++];
				} else if (cols) {
					for (; a < end; a += 3)
						for (k = red; k && v < ve; k--) {
							const uchar *c = cols + 3 * *v++;
							a[0] += c[0];
							a[1] += c[1];
							a[2] += c[2];
						}
				} else if (n == 1) {
					for (; a < end; a++)
						for (k = red; k && v < ve; k--)
							*a += *v++;
				} else if (n == 3) {
					for (; a < end; a += 3)
						for (k = red; k && v < ve; k--, v += 3) {
							a[0] += v[0];
							a[1] += v[1];
							a[2] += v[2];
						}
				} else {
					for (; a < end; a += n)
						for (k = red; k && v < ve; k--, v += n)
							for (i = 0; i < n; i++)
								a[i] += v[i];
				}
			}
		}
		if (!rows)
			break;
		for (x = 0; x < p->w; x++) {
			int cnt = rows * (x < p->w - 1 || W % red == 0 ? red : W % red);
			unsigned *a = acc + (size_t)x * nn;
			int v[FMAX];
			if (two) {
				k = a[0] * 255 / cnt;
				/* a stencil keeps the ink, a picture the light */
				*o++ = stencil ? k : 255 - k;
				a[0] = 0;
				continue;
			}
			for (i = 0; i < nn; i++) {
				v[i] = a[i] / cnt;
				if (lut)
					v[i] = lut[i * 256 + v[i]];
				a[i] = 0;
			}
			if (stencil) {
				*o++ = 255 - v[0];
			} else if (cols || sp->kind == S_GREY || sp->kind == S_RGB) {
				for (i = 0; i < bpp; i++)
					*o++ = v[i];
			} else if (sp->kind == S_CMYK) {
				k = 255 - v[3];
				for (i = 0; i < 3; i++)
					*o++ = (255 - v[i]) * k / 255;
			} else {
				double c[FMAX];
				int rgb[3];
				for (i = 0; i < n; i++)
					c[i] = sp->kind == S_LAB ? dec[2 * i] +
					       (dec[2 * i + 1] - dec[2 * i]) * v[i] / 255 : v[i] / 255.0;
				space_rgb(sp, c, rgb);
				for (i = 0; i < 3; i++)
					*o++ = rgb[i];
			}
		}
		k = (y + red - 1) / red;
		page_part = (int)((long)y * 100 / H);
		if (pl && k - part >= 16) {
			place_part(pl, k);
			part = k;
		}
		tick();
	}
done:
	mfree(row);
	mfree(vals);
	mfree(acc);
	mfree(sum_at);
	mfree(sum_in);
	mfree(lut);
	mfree(cols);
	return p;
}

/* ---------- pictures: drawing ---------- */

struct place {
	double m[6];			/* pixels -> the unit square */
	int x0, y0, x1, y1;
	struct pict **p, *soft;		/* the picture; how solid it is */
	struct paint *pt;		/* the ink of a stencil */
	int a, mult, from;
};

/* the x for which lo <= s + d * x < hi, within *a .. *b */
static void between(double s, double d, double lo, double hi, int *a, int *b)
{
	double p, q;

	if (fabs(d) < 1e-9) {
		if (s < lo || s >= hi)
			*b = *a;
		return;
	}
	p = (lo - s) / d;
	q = (hi - s) / d;
	if (p > q) {
		double t = p; p = q; q = t;
	}
	p = ceil(p);
	q = ceil(q);
	if (p > *a)
		*a = p > *b ? *b : (int)p;
	if (q < *b)
		*b = q < *a ? *a : (int)q;
}

/* the part of the picture that has been read and not drawn yet */
static void place_part(struct place *pl, int ready)
{
	const struct pict *p = *pl->p, *soft = pl->soft;
	const struct clip *c = area();
	const struct mask *m = c->m;
	int x0 = pl->x0, y0 = pl->y0, x1 = pl->x1, y1 = pl->y1, y, from = pl->from;
	double ux, uy, u0, vx, vy, v0;

	if (ready > p->h)
		ready = p->h;
	if (ready <= from)
		return;
	pl->from = ready;
	if (x0 < c->x0) x0 = c->x0;
	if (y0 < c->y0) y0 = c->y0;
	if (x1 > c->x1) x1 = c->x1;
	if (y1 > c->y1) y1 = c->y1;
	if (x0 >= x1)
		return;
	/* pixel centres -> places in the picture; its first row is the top */
	ux = pl->m[0] * p->W / p->red;
	uy = pl->m[2] * p->W / p->red;
	u0 = pl->m[4] * p->W / p->red + (ux + uy) / 2;
	vx = -pl->m[1] * p->H / p->red;
	vy = -pl->m[3] * p->H / p->red;
	v0 = (1 - pl->m[5]) * p->H / p->red + (vx + vy) / 2;
	if (fabs(vx) < 1e-9)			/* upright: only these rows of ours */
		between(v0, vy, from, ready, &y0, &y1);
	for (y = y0; y < y1; y++) {
		double u = u0 + uy * y, v = v0 + vy * y;
		int a = x0, b = x1, x, i, du, dv, fu, fv, t = (y & 3) << 2;
		uchar *o = T.px + (size_t)y * T.w;
		between(v, vx, from, ready, &a, &b);
		between(u, ux, 0, p->w, &a, &b);
		if (a >= b)
			continue;
		if (y < dirty0) dirty0 = y;
		if (y + 1 > dirty1) dirty1 = y + 1;
		du = (int)(ux * 65536);
		dv = (int)(vx * 65536);
		fu = (int)((u + ux * a) * 65536);
		fv = (int)((v + vx * a) * 65536);
		/* rounding must not leave the picture */
#define OUT(k)	((unsigned)((fu + du * (k)) >> 16) >= (unsigned)p->w || \
		 (unsigned)((fv + dv * (k)) >> 16) >= (unsigned)p->h)
		while (a < b && OUT(0)) {
			a++;
			fu += du;
			fv += dv;
		}
		while (a < b && OUT(b - 1 - a))
			b--;
#undef OUT
		if (p->bpp == 1 && !pl->pt && !soft && !m && pl->a == 255 && !pl->mult && !dv && !T.grey) {
			const uchar *r = p->px + (size_t)(fv >> 16) * p->w;
			for (x = a; x < b && (x & 3); x++, fu += du)
				o[x] = dith_grey[t | (x & 3)][r[fu >> 16]];
			for (o += x, i = (b - x) >> 2; i > 0; i--, o += 4) {
				o[0] = dith_grey[t][r[fu >> 16]];
				fu += du;
				o[1] = dith_grey[t | 1][r[fu >> 16]];
				fu += du;
				o[2] = dith_grey[t | 2][r[fu >> 16]];
				fu += du;
				o[3] = dith_grey[t | 3][r[fu >> 16]];
				fu += du;
			}
			for (i = 0; i < ((b - x) & 3); i++, fu += du)
				o[i] = dith_grey[t | i][r[fu >> 16]];
			continue;
		}
		if (p->bpp == 3 && !soft && !m && pl->a == 255 && !pl->mult && !dv && !T.grey) {
			const uchar *r = p->px + (size_t)(fv >> 16) * p->w * 3;
			static unsigned short hr[256], hg[256], hb[256];
			if (!hb[255])		/* each colour's part of a place in cube[] */
				for (i = 0; i < 256; i++) {
					hr[i] = (i & 0xf0) << 8;
					hg[i] = (i & 0xf0) << 4;
					hb[i] = i & 0xf0;
				}
			for (x = a; x < b; x++, fu += du) {
				const uchar *s = r + (fu >> 16) * 3, *q = cube + (t | (x & 3));
				int c = q[hr[s[0]] + hg[s[1]] + hb[s[2]]];
				if (!c)
					c = dith_rgb(q - cube, s[0], s[1], s[2]);
				o[x] = c & 15;
			}
			continue;
		}
		for (x = a; x < b; x++, fu += du, fv += dv) {
			const uchar *s = p->px + ((size_t)(fv >> 16) * p->w + (fu >> 16)) * p->bpp;
			int al = pl->a, c[3];
			if (m && !mask_bit(m, x, y))
				continue;
			if (pl->pt) {			/* ink through a stencil */
				int l = (s[0] * 7 + 127) / 255;
				if (!l)
					continue;
				if (T.grey) {
					const struct paint *q = pl->pt;
					o[x] += (grey_of(q->r, q->g, q->b) - o[x]) * (l * al / 7) / 255;
				} else if (l == 7 && al == 255) {
					o[x] = paint_pat(pl->pt)[t | (x & 3)];
				} else {
					l = (l * al + 127) / 255;
					o[x] = ink_mix(pl->pt->solid)[l][o[x]];
				}
				continue;
			}
			if (soft) {
				/* its own size: from the place in the square */
				int sx = (int)((long long)(fu >> 8) * soft->w / p->w >> 8);
				int sy = (int)((long long)(fv >> 8) * soft->h / p->h >> 8);
				if (sx >= soft->w) sx = soft->w - 1;
				if (sy >= soft->h) sy = soft->h - 1;
				al = al * soft->px[(size_t)sy * soft->w + sx] / 255;
				if (!al)
					continue;
			}
			if (T.grey) {
				i = p->bpp == 1 ? grey_of(s[0], s[0], s[0]) : grey_of(s[0], s[1], s[2]);
				o[x] += (i - o[x]) * al / 255;
				continue;
			}
			if (al == 255 && !pl->mult) {
				if (p->bpp == 1 || (s[0] == s[1] && s[1] == s[2]))
					o[x] = dith_grey[t | (x & 3)][s[0]];
				else
					o[x] = dith_rgb(t | (x & 3), s[0], s[1], s[2]);
				continue;
			}
			for (i = 0; i < 3; i++) {
				int under = pal[o[x]][i], w = s[p->bpp == 3 ? i : 0];
				if (pl->mult)
					w = w * under / 255;
				c[i] = under + (w - under) * al / 255;
			}
			o[x] = dith_rgb(t | (x & 3), c[0], c[1], c[2]);
		}
	}
}

/* a picture that can't be shown: a grey box with a cross */
static void cross_box(int x0, int y0, int x1, int y1)
{
	struct paint p;

	page_missing++;
	paint_set(&p, 192, 192, 192, 255, 0);
	fill_box(x0, y0, x1, y1, &p, area());
	paint_set(&p, 128, 128, 128, 255, 0);
	sw = 0.5;
	ra_begin();
	draw_run((struct pt[2]){ { x0, y0 }, { x1, y1 } }, 2, 0);
	draw_run((struct pt[2]){ { x0, y1 }, { x1, y0 } }, 2, 0);
	ra_fill(0, &p, area());
}

/* how many of the picture's pixels go into one of ours */
static int want_red(int W, int H, const double m[6])
{
	double sx = sqrt(m[0] * m[0] + m[1] * m[1]), sy = sqrt(m[2] * m[2] + m[3] * m[3]);
	double r = W / (sx > 1 ? sx : 1), q = H / (sy > 1 ? sy : 1);

	if (q < r)
		r = q;
	r *= 1.25;
	return r < 1 ? 1 : r > 64 ? 64 : (int)r;
}

/* read it, or find it read already with enough detail */
static struct pict *pict_get(struct ob im, int num, struct st *data, struct ob res, int stencil,
			     const double m[6], struct place *pl)
{
	struct pict **pp, *p = NULL;
	struct ob parms;
	struct space *sp;
	struct st *s = data;
	int kind = IM_RAW, W, H, bpc, red, b;

	W = ob_int(dict_get2(im, "Width", "W"), 0);
	H = ob_int(dict_get2(im, "Height", "H"), 0);
	if (W < 1 || H < 1 || W > 100000 || H > 100000)
		return NULL;
	red = want_red(W, H, m);
	for (pp = &picts; num && *pp; pp = &(*pp)->next)
		if ((*pp)->num == num && (*pp)->mask == stencil) {
			p = *pp;
			*pp = p->next;
			if (p->red <= red || p->red == 1) {
				p->next = picts;	/* the last used first */
				picts = p;
				return p;
			}
			pict_free(p);
			p = NULL;
			break;
		}
	if (!s)
		s = st_open(im, &kind, &parms);
	else
		s = st_filters(s, im, &kind, &parms);
	if (!s || kind == IM_JPX || kind == IM_JBIG2 || kind == IM_BAD)
		return NULL;
	bpc = ob_int(dict_get2(im, "BitsPerComponent", "BPC"), stencil ? 1 : 8);
	if (stencil)
		bpc = 1;
	page_part = 0;
	b = mem_begin();
	sp = stencil ? &grey_space : space_open(dict_raw(im, "ColorSpace").p ?
		dict_raw(im, "ColorSpace") : dict_raw(im, "CS"), res, 0);
	if (kind == IM_DCT) {
		p = read_jpeg(s, red, pl, pl ? pl->p : &p, ob_int(dict_get(parms, "ColorTransform"), -1),
			      im, sp);
	} else if (bpc == 1 || bpc == 2 || bpc == 4 || bpc == 8 || bpc == 16) {
		p = read_rows(s, im, W, H, bpc, sp, stencil, red, pl, pl ? pl->p : &p);
	}
	page_part = 0;
	if (p) {
		p->num = num;
		p->mask = stencil;
		if (num) {
			p->next = picts;
			picts = p;
		}
	}
	mem_end(b, num ? M_CACHE : M_PAGE);
	st_free(s);
	return p;
}

static void draw_picture(struct ob im, int num, struct st *data, struct ob res)
{
	struct place pl;
	struct pict *p = NULL, *soft = NULL;
	struct ob sm;
	double m[6], inv[6], x[4], y[4], t;
	int stencil = ob_bool(dict_get2(im, "ImageMask", "IM"), 0), i;

	if (hidden || g->clip.x0 >= g->clip.x1 || g->clip.y0 >= g->clip.y1)
		return;
	memcpy(m, g->m, sizeof(m));
	for (i = 0; i < 4; i++)
		at(m, i & 1, i >> 1, &x[i], &y[i]);
	memset(&pl, 0, sizeof(pl));
	if ((fabs(m[1]) < 0.01 && fabs(m[2]) < 0.01) || (fabs(m[0]) < 0.01 && fabs(m[3]) < 0.01)) {
		/* upright: whole pixels, so strips of one picture meet */
		snap(x[0], x[3], &pl.x0, &pl.x1);
		snap(y[0], y[3], &pl.y0, &pl.y1);
		if (fabs(m[0]) > fabs(m[1])) {
			m[0] = m[0] < 0 ? pl.x0 - pl.x1 : pl.x1 - pl.x0;
			m[3] = m[3] < 0 ? pl.y0 - pl.y1 : pl.y1 - pl.y0;
			m[1] = m[2] = 0;
			m[4] = m[0] < 0 ? pl.x1 : pl.x0;
			m[5] = m[3] < 0 ? pl.y1 : pl.y0;
		} else {
			m[1] = m[1] < 0 ? pl.y0 - pl.y1 : pl.y1 - pl.y0;
			m[2] = m[2] < 0 ? pl.x0 - pl.x1 : pl.x1 - pl.x0;
			m[0] = m[3] = 0;
			m[4] = m[2] < 0 ? pl.x1 : pl.x0;
			m[5] = m[1] < 0 ? pl.y1 : pl.y0;
		}
	} else {
		double lo[2] = { x[0], y[0] }, hi[2] = { x[0], y[0] };
		for (i = 1; i < 4; i++) {
			if (x[i] < lo[0]) lo[0] = x[i];
			if (x[i] > hi[0]) hi[0] = x[i];
			if (y[i] < lo[1]) lo[1] = y[i];
			if (y[i] > hi[1]) hi[1] = y[i];
		}
		pl.x0 = whole(floor(lo[0]));
		pl.y0 = whole(floor(lo[1]));
		pl.x1 = whole(ceil(hi[0]));
		pl.y1 = whole(ceil(hi[1]));
	}
	/* nothing of it in sight: don't read it */
	if (pl.x1 <= g->clip.x0 || pl.x0 >= g->clip.x1 || pl.y1 <= g->clip.y0 ||
	    pl.y0 >= g->clip.y1 || !invert(inv, m))
		return;
	memcpy(pl.m, inv, sizeof(inv));
	t = g->ca * g->all;
	pl.a = to8(t);
	pl.mult = g->mult || g->all_mult;
	if (!pl.a)
		return;
	if (stencil) {
		if (g->fill.sp->kind == S_PATTERN && g->fill.pat.p)
			g->fill.ready = 0;
		pl.pt = ink_paint(&g->fill, g->ca);
	} else {
		sm = dict_raw(im, "SMask");
		if (ob_type(resolve(sm)) == T_DICT) {
			soft = pict_get(resolve(sm), ref_num(sm), NULL, res, 0, m, NULL);
		} else {
			sm = dict_raw(im, "Mask");
			if (ob_type(resolve(sm)) == T_DICT)
				soft = pict_get(resolve(sm), ref_num(sm), NULL, res, 1, m, NULL);
		}
		if (soft && soft->bpp != 1)
			soft = NULL;
		if (soft && soft == picts)	/* reading the picture must not push it out */
			picts = picts->next;
	}
	pl.soft = soft;
	pl.p = &p;
	p = pict_get(im, num, data, res, stencil, m, &pl);
	if (p)
		place_part(&pl, p->h);
	else
		cross_box(pl.x0, pl.y0, pl.x1, pl.y1);
	if (soft && soft->num) {
		soft->next = picts;
		picts = soft;
	}
}

/* ---------- letters ---------- */

struct glyph {
	struct glyph *next;
	int strike, id;
	short x, y, w, h;
	uchar lev[];
};

struct strike { struct font *f; int t3; float m[4]; };

#define NHASH	512
#define NSTRIKE	64

static struct glyph *hash[NHASH];
static struct strike strikes[NSTRIKE];
static int nstrikes, cur_strike;
static size_t glyph_bytes;

static void glyphs_flush(void)
{
	int i;

	for (i = 0; i < NHASH; i++)
		while (hash[i]) {
			struct glyph *n = hash[i]->next;
			mfree(hash[i]);
			hash[i] = n;
		}
	nstrikes = 0;
	cur_strike = -1;
	glyph_bytes = 0;
}

static int strike_get(struct font *f, const double m[4])
{
	int i, k;

	for (i = 0; i < nstrikes; i++) {
		struct strike *s = &strikes[i];
		if (s->f != f)
			continue;
		for (k = 0; k < 4; k++)
			if (fabs(s->m[k] - m[k]) > 0.02)
				break;
		if (k == 4)
			return i;
	}
	if (nstrikes == NSTRIKE || glyph_bytes > (400L << 10))
		glyphs_flush();
	strikes[nstrikes].f = f;
	for (k = 0; k < 4; k++)
		strikes[nstrikes].m[k] = m[k];
	return nstrikes++;
}

static struct glyph *glyph_find(int strike, int id)
{
	struct glyph *k;

	for (k = hash[(id * 7 + strike * 31) & (NHASH - 1)]; k; k = k->next)
		if (k->id == id && k->strike == strike)
			return k;
	return NULL;
}

static struct glyph *glyph_new(int strike, int id, int w, int h)
{
	struct glyph *k;
	int b = mem_begin(), at_ = (id * 7 + strike * 31) & (NHASH - 1);

	k = mget(sizeof(*k) + (size_t)w * h);
	mem_end(b, M_CACHE);
	k->strike = strike;
	k->id = id;
	k->w = w;
	k->h = h;
	k->next = hash[at_];
	hash[at_] = k;
	glyph_bytes += sizeof(*k) + (size_t)w * h;
	return k;
}

/* the letters shown while clipping to text: their pixels are kept */
static void add_text_clip(int x, int y, int w, int h, const uchar *lev)
{
	struct mask *m = text_clip;
	int i, j;

	if (!m) {
		int cw = g->clip.x1 - g->clip.x0, ch = g->clip.y1 - g->clip.y0;
		if (cw <= 0 || ch <= 0)
			return;
		m = text_clip = mget(sizeof(*m) + (size_t)((cw + 7) >> 3) * ch);
		m->ref = 1;
		m->x0 = g->clip.x0;
		m->y0 = g->clip.y0;
		m->x1 = g->clip.x1;
		m->y1 = g->clip.y1;
		m->stride = (cw + 7) >> 3;
	}
	for (j = 0; j < h; j++)
		for (i = 0; i < w; i++) {
			int X = x + i, Y = y + j;
			if (*lev++ < 4 || X < m->x0 || Y < m->y0 || X >= m->x1 || Y >= m->y1 ||
			    (g->clip.m && !mask_bit(g->clip.m, X, Y)))
				continue;
			m->bits[(size_t)(Y - m->y0) * m->stride + ((X - m->x0) >> 3)] |=
				0x80 >> ((X - m->x0) & 7);
		}
}

static void run_type3(struct font *f, int code, const double m[4], double x, double y);

/* letter id of font f with its origin at pixel (x, y); m: em -> pixels */
static void draw_letter(struct font *f, int id, const double m[4], double big, double x, double y,
			double w, struct paint *pt)
{
	struct glyph *k;
	double fx = floor(x), fy = floor(y);
	int ix, iy, sx, sy, key;
	double m8[4];
	int i;

	if (x < -2000 || y < -2000 || x > T.w + 2000 || y > T.h + 2000)
		return;
	/* a quarter of a pixel is close enough; upright text sits on whole
	 * rows, which keeps its feet sharp */
	ix = (int)fx;
	iy = (int)fy;
	sx = (int)((x - fx) * 4);
	sy = (int)((y - fy) * 4);
	if (m[1] == 0 && m[2] == 0) {
		iy = (int)floor(y + 0.5);
		sy = 0;
	} else if (m[0] == 0 && m[3] == 0) {
		ix = (int)floor(x + 0.5);
		sx = 0;
	}
	for (i = 0; i < 4; i++)
		m8[i] = m[i] * 256;
	/* too big to keep, or big enough for a colour of mixed pixels */
	if (big > 100 || (big > 26 && pt && (pt->a < 255 || (paint_pat(pt), !pt->plain)))) {
		int x0, y0, x1, y1;
		ra_begin();
		if (!font_outline(f, id, m8, x * 256, y * 256, w))
			return;
		if (g->mode >= 4 && ra_bounds(&x0, &y0, &x1, &y1) && x1 > x0 && y1 > y0 &&
		    x1 - x0 < 4000 && y1 - y0 < 4000) {
			uchar *l = mget((size_t)(x1 - x0) * (y1 - y0));
			ra_levels(x0, y0, x1, y1, l);
			add_text_clip(x0, y0, x1 - x0, y1 - y0, l);
			mfree(l);
		}
		if (pt)
			ra_fill(0, pt, area());
		return;
	}
	key = id << 4 | sx << 2 | sy;
	if (cur_strike < 0)
		cur_strike = strike_get(f, m);
	k = glyph_find(cur_strike, key);
	if (!k) {
		int x0, y0, x1, y1;
		ra_begin();
		if (!font_outline(f, id, m8, sx * 64 + 32, m[1] == 0 && m[2] == 0 ? 0 : sy * 64 + 32,
				  w) || !ra_bounds(&x0, &y0, &x1, &y1) || x1 - x0 > 1000 ||
		    y1 - y0 > 1000 || x1 <= x0 || y1 <= y0) {
			glyph_new(cur_strike, key, 0, 0);
			return;
		}
		k = glyph_new(cur_strike, key, x1 - x0, y1 - y0);
		k->x = x0;
		k->y = y0;
		ra_levels(x0, y0, x1, y1, k->lev);
	}
	if (!k->w)
		return;
	if (g->mode >= 4)
		add_text_clip(ix + k->x, iy + k->y, k->w, k->h, k->lev);
	if (pt)
		draw_levels(ix + k->x, iy + k->y, k->w, k->h, k->lev, pt, area());
}

static void show(const uchar *s, int n)
{
	const uchar *e = s + n;
	struct font *f = g->font;
	double t[6], m[4], dx, dy, big, x, y, sum = 0, fm[6], unit = 0.001;
	struct paint *pt = NULL;
	struct ob res;
	int vert, mode = g->mode & 3, t3;

	if (!f || !n)
		return;
	mul(t, tm, g->m);
	m[0] = t[0] * g->size * g->tz;
	m[1] = t[1] * g->size * g->tz;
	m[2] = t[2] * g->size;
	m[3] = t[3] * g->size;
	if (fabs(m[1]) < 1e-4 && fabs(m[2]) < 1e-4)
		m[1] = m[2] = 0;
	if (fabs(m[0]) < 1e-4 && fabs(m[3]) < 1e-4)
		m[0] = m[3] = 0;
	big = sqrt(fabs(m[0] * m[3] - m[1] * m[2]));
	vert = font_vertical(f);
	/* along the line for each unit of text */
	dx = vert ? t[2] : t[0];
	dy = vert ? t[3] : t[1];
	x = t[4] + g->rise * t[2];
	y = t[5] + g->rise * t[3];
	t3 = font_type3(f, fm, &res);
	if (t3)
		unit = fm[0];
	cur_strike = -1;
	if (mode != 3 && !hidden && big > 0.3 && g->clip.x0 < g->clip.x1) {
		if (mode == 1)
			pt = ink_paint(&g->stroke, g->CA);
		else
			pt = ink_paint(&g->fill, g->ca);
	}
	while (s < e) {
		int id, space;
		double w, adv;
		s += font_next(f, s, e, &id, &w, &space);
		w *= unit;
		if (vert)
			adv = -g->size + g->tc + (space ? g->tw : 0);
		else
			adv = (w * g->size + g->tc + (space ? g->tw : 0)) * g->tz;
		if (id >= 0 && (pt || g->mode >= 4)) {
			double X = x + sum * dx, Y = y + sum * dy;
			if (vert) {		/* the letter hangs from its middle */
				X -= w / 2 * m[0] + 0.88 * m[2];
				Y -= w / 2 * m[1] + 0.88 * m[3];
			}
			if (Y > g->clip.y0 - 2 * big && Y < g->clip.y1 + 2 * big) {
				if (t3)
					run_type3(f, id, m, X, Y);
				else
					draw_letter(f, id, m, big, X, Y, w, pt);
			}
		}
		sum += adv;
		tick();
	}
	if (vert) {
		tm[4] += sum * tm[2];
		tm[5] += sum * tm[3];
	} else {
		tm[4] += sum * tm[0];
		tm[5] += sum * tm[1];
	}
}

static void show_ob(struct ob o)
{
	uchar small[256], *b = small;
	int n = skip_token(o.p, o.e) - o.p;

	if (ob_type(o) != T_STR)
		return;
	if (n > (int)sizeof(small))
		b = mget(n);
	show(b, ob_string(o, b, n > (int)sizeof(small) ? n : (int)sizeof(small)));
	if (b != small)
		mfree(b);
}

/* ---------- shadings and patterns ---------- */

static void shade(struct ob sh, const double m[6], double alpha, struct ob res)
{
	struct space *sp = space_open(dict_raw(sh, "ColorSpace"), res, 0);
	struct ob fo = dict_get(sh, "Function");
	int type = ob_int(dict_get(sh, "ShadingType"), 0), nf = 0, i, k, x, y, ext[2] = { 0, 0 };
	struct func *fn[FMAX];
	double c[6], dom[2] = { 0, 1 }, inv[6];
	uchar (*lut)[3];
	const struct clip *cl = area();
	int a = to8(alpha * g->all), mult = g->mult || g->all_mult;

	if (hidden || !invert(inv, m) || (type != 2 && type != 3)) {
		if (type >= 4 && type <= 7)
			page_missing++;
		return;
	}
	if (ob_type(fo) == T_ARR) {
		for (; nf < FMAX && nf < sp->n; nf++)
			if (!(fn[nf] = func_open(arr_get(fo, nf), 0)))
				return;
	} else if ((fn[0] = func_open(fo, 0))) {
		nf = 1;
	}
	if (!nf || arr_nums(dict_get(sh, "Coords"), c, 6) < (type == 2 ? 4 : 6))
		return;
	arr_nums(dict_get(sh, "Domain"), dom, 2);
	ext[0] = ob_bool(arr_get(dict_get(sh, "Extend"), 0), 0);
	ext[1] = ob_bool(arr_get(dict_get(sh, "Extend"), 1), 0);
	lut = mget(256 * 3);
	for (i = 0; i < 256; i++) {
		double t = dom[0] + (dom[1] - dom[0]) * i / 255, out[FMAX] = { 0 };
		int rgb[3];
		if (nf == 1 && fn[0]->n <= FMAX)
			func_run(fn[0], &t, out);
		else
			for (k = 0; k < nf; k++) {
				double o[FMAX] = { 0 };
				func_run(fn[k], &t, o);
				out[k] = o[0];
			}
		space_rgb(sp, out, rgb);
		for (k = 0; k < 3; k++)
			lut[i][k] = rgb[k];
	}
	for (y = cl->y0; y < cl->y1; y++) {
		uchar *o = T.px + (size_t)y * T.w;
		for (x = cl->x0; x < cl->x1; x++) {
			double X, Y, t;
			int at_;
			if (cl->m && !mask_bit(cl->m, x, y))
				continue;
			at(inv, x + 0.5, y + 0.5, &X, &Y);
			if (type == 2) {
				double dx = c[2] - c[0], dy = c[3] - c[1], l = dx * dx + dy * dy;
				t = l ? ((X - c[0]) * dx + (Y - c[1]) * dy) / l : 0;
			} else {
				/* the biggest circle through the point */
				double dx = c[3] - c[0], dy = c[4] - c[1], dr = c[5] - c[2];
				double qx = X - c[0], qy = Y - c[1];
				double A = dx * dx + dy * dy - dr * dr;
				double B = qx * dx + qy * dy + c[2] * dr;
				double C = qx * qx + qy * qy - c[2] * c[2], t2, d;
				if (fabs(A) < 1e-9) {
					if (fabs(B) < 1e-12)
						continue;
					t = t2 = C / (2 * B);
				} else {
					d = B * B - A * C;
					if (d < 0)
						continue;
					d = sqrt(d);
					t = (B + d) / A;
					t2 = (B - d) / A;
					if (t < t2) {
						d = t; t = t2; t2 = d;
					}
				}
				if ((t > 1 && !ext[1]) || (t < 0 && !ext[0]) || c[2] + t * dr < 0)
					t = t2;
				if (c[2] + t * dr < 0)
					continue;
			}
			if ((t < 0 && !ext[0]) || (t > 1 && !ext[1]))
				continue;
			at_ = to8(t);
			k = (y & 3) << 2 | (x & 3);
			if (T.grey) {
				k = grey_of(lut[at_][0], lut[at_][1], lut[at_][2]);
				o[x] += (k - o[x]) * a / 255;
			} else if (a == 255 && !mult) {
				o[x] = dith_rgb(k, lut[at_][0], lut[at_][1], lut[at_][2]);
			} else {
				int v[3];
				for (i = 0; i < 3; i++) {
					int u = pal[o[x]][i], w = lut[at_][i];
					if (mult)
						w = w * u / 255;
					v[i] = u + (w - u) * a / 255;
				}
				o[x] = dith_rgb(k, v[0], v[1], v[2]);
			}
		}
		if (y < dirty0) dirty0 = y;
		if (y + 1 > dirty1) dirty1 = y + 1;
		tick();
	}
	mfree(lut);
}

static void run_stream(struct ob o, struct ob res);
static void draw_form(struct ob o, struct ob res);

/* the state for a drawing of its own, w x h pixels big */
static void fresh(int w, int h)
{
	mask_free(g->clip.m);
	mask_free(g->both.m);
	mask_free(g->soft);
	g->clip.m = g->both.m = g->soft = NULL;
	g->clip.x0 = g->clip.y0 = 0;
	g->clip.x1 = w;
	g->clip.y1 = h;
	g->ca = g->CA = g->all = 1;
	g->mult = g->all_mult = 0;
	space_set(&g->fill, &grey_space);
	space_set(&g->stroke, &grey_space);
}

/*
 * A soft mask is a drawing whose light parts let through what is drawn
 * next (shadows, things that fade out). With 16 colours in-between is a
 * pattern of dots anyway, so it becomes a clip mask with dots in it.
 */
static void soft_mask(struct ob sm, struct ob res)
{
	static const uchar order[16] = { 5, 12, 0, 9, 11, 2, 14, 7, 1, 8, 4, 13, 15, 6, 10, 3 };
	struct ob form = dict_get(sm, "G"), bc = dict_get(sm, "BC"), tr = dict_get(sm, "TR");
	struct target page = T, tmp;
	struct clip c = g->clip;
	struct mask *m;
	struct func *f;
	double box[4], fm[6] = { 1, 0, 0, 1, 0, 0 }, v[8] = { 0 }, x, y;
	uchar lev[256];
	int i, j, back = 0, d0 = dirty0, d1 = dirty1, kh = hidden;

	mask_free(g->soft);
	g->soft = NULL;
	area_changed();
	if (ob_type(sm) != T_DICT || ob_type(form) != T_DICT || nested > 6)
		return;
	tmp.grey = name_is(dict_get(sm, "S"), "Alpha") ? 2 : 1;
	if (tmp.grey == 1 && arr_nums(bc, v, 8) > 0) {
		struct space *sp = space_open(dict_raw(dict_get(form, "Group"), "CS"), res, 0);
		int rgb[3];
		space_rgb(sp, v, rgb);
		back = grey_of(rgb[0], rgb[1], rgb[2]);
	}
	f = ob_type(tr) == T_DICT ? func_open(tr, 0) : NULL;
	for (i = 0; i < 256; i++) {
		double in = i / 255.0, out[FMAX];
		lev[i] = i;
		if (f) {
			func_run(f, &in, out);
			lev[i] = to8(out[0]);
		}
	}
	if (!lev[back] && arr_nums(dict_get(form, "BBox"), box, 4) == 4) {
		/* nothing shows outside it */
		double lo[2] = { 0, 0 }, hi[2] = { 0, 0 };
		arr_nums(dict_get(form, "Matrix"), fm, 6);
		mul(fm, fm, g->m);
		for (i = 0; i < 4; i++) {
			at(fm, box[i & 1 ? 2 : 0], box[i & 2 ? 3 : 1], &x, &y);
			if (!i || x < lo[0]) lo[0] = x;
			if (!i || x > hi[0]) hi[0] = x;
			if (!i || y < lo[1]) lo[1] = y;
			if (!i || y > hi[1]) hi[1] = y;
		}
		c.m = NULL;
		clip_box(&c, whole(floor(lo[0])), whole(floor(lo[1])), whole(ceil(hi[0])),
			 whole(ceil(hi[1])));
	}
	tmp.w = c.x1 - c.x0;
	tmp.h = c.y1 - c.y0;
	if (tmp.w <= 0 || tmp.h <= 0) {
		tmp.w = tmp.h = 1;
		c.x1 = c.x0 + 1;
		c.y1 = c.y0 + 1;
	}
	if (!picts_trim((size_t)tmp.w * tmp.h + ROOM))
		return;				/* no room: as if there were none */
	tmp.px = mget((size_t)tmp.w * tmp.h);
	memset(tmp.px, back, (size_t)tmp.w * tmp.h);
	push();
	fresh(tmp.w, tmp.h);
	g->m[4] -= c.x0;
	g->m[5] -= c.y0;
	base_m[4] -= c.x0;
	base_m[5] -= c.y0;
	hidden = 0;
	T = tmp;
	draw_form(form, res);
	T = page;
	hidden = kh;
	base_m[4] += c.x0;
	base_m[5] += c.y0;
	pop();
	dirty0 = d0;
	dirty1 = d1;
	m = mget(sizeof(*m) + (size_t)((tmp.w + 7) >> 3) * tmp.h);
	m->ref = 1;
	m->x0 = c.x0;
	m->y0 = c.y0;
	m->x1 = c.x1;
	m->y1 = c.y1;
	m->stride = (tmp.w + 7) >> 3;
	for (j = 0; j < tmp.h; j++)
		for (i = 0; i < tmp.w; i++)
			if (lev[tmp.px[(size_t)j * tmp.w + i]] > order[(j & 3) << 2 | (i & 3)] * 16 + 7)
				m->bits[(size_t)j * m->stride + (i >> 3)] |= 0x80 >> (i & 7);
	mfree(tmp.px);
	g->soft = m;
}

/* the clip, filled with a pattern */
static void paint_pattern(struct ink *k, double alpha, struct ob res)
{
	struct ob pat = k->pat, r;
	double m[6] = { 1, 0, 0, 1, 0, 0 }, box[4], inv[6], xs, ys, x[4], y[4];
	double lo[2] = { 0, 0 }, hi[2] = { 0, 0 };
	struct clip c = g->clip;
	int i, j, i0, i1, j0, j1, keep = no_colour;

	arr_nums(dict_get(pat, "Matrix"), m, 6);
	mul(m, m, base_m);
	if (ob_int(dict_get(pat, "PatternType"), 1) == 2) {
		shade(dict_get(pat, "Shading"), m, alpha, res);
		return;
	}
	xs = fabs(ob_num(dict_get(pat, "XStep"), 0));
	ys = fabs(ob_num(dict_get(pat, "YStep"), 0));
	if (arr_nums(dict_get(pat, "BBox"), box, 4) != 4 || !invert(inv, m) || nested > 8)
		return;
	if (xs <= 0)
		xs = box[2] - box[0];
	if (ys <= 0)
		ys = box[3] - box[1];
	/* which tiles the clip needs */
	for (i = 0; i < 4; i++) {
		at(inv, i & 1 ? c.x1 : c.x0, i & 2 ? c.y1 : c.y0, &x[i], &y[i]);
		if (!i || x[i] < lo[0]) lo[0] = x[i];
		if (!i || x[i] > hi[0]) hi[0] = x[i];
		if (!i || y[i] < lo[1]) lo[1] = y[i];
		if (!i || y[i] > hi[1]) hi[1] = y[i];
	}
	if (!(xs > 0) || !(ys > 0) || (hi[0] - lo[0]) / xs * ((hi[1] - lo[1]) / ys) > 4000) {
		/* too fine to see: about half of its ink */
		struct paint p;
		int rgb[3] = { 128, 128, 128 };
		if (k->sp->base)
			space_rgb(k->sp->base, k->c, rgb);
		paint_set(&p, rgb[0], rgb[1], rgb[2], to8(alpha * 0.5 * g->all), 0);
		fill_box(c.x0, c.y0, c.x1, c.y1, &p, area());
		return;
	}
	i0 = (int)floor((lo[0] - box[2]) / xs);
	i1 = (int)ceil((hi[0] - box[0]) / xs);
	j0 = (int)floor((lo[1] - box[3]) / ys);
	j1 = (int)ceil((hi[1] - box[1]) / ys);
	r = dict_get(pat, "Resources");
	nested++;
	for (j = j0; j <= j1; j++)
		for (i = i0; i <= i1; i++) {
			struct ink ink = *k;
			double t[6] = { 1, 0, 0, 1, i * xs, j * ys };
			double bx[2] = { 0, 0 }, by[2] = { 0, 0 }, q[2];
			int n;
			mul(t, t, m);
			push();
			memcpy(g->m, t, sizeof(t));
			for (n = 0; n < 4; n++) {
				at(t, box[n & 1 ? 2 : 0], box[n & 2 ? 3 : 1], &q[0], &q[1]);
				if (!n || q[0] < bx[0]) bx[0] = q[0];
				if (!n || q[0] > bx[1]) bx[1] = q[0];
				if (!n || q[1] < by[0]) by[0] = q[1];
				if (!n || q[1] > by[1]) by[1] = q[1];
			}
			clip_box(&g->clip, whole(bx[0]), whole(by[0]), whole(bx[1]), whole(by[1]));
			area_changed();
			if (g->clip.x0 < g->clip.x1 && g->clip.y0 < g->clip.y1) {
				if (ob_int(dict_get(pat, "PaintType"), 1) == 2) {
					ink.sp = k->sp->base ? k->sp->base : &grey_space;
					ink.pat.p = NULL;
					ink.ready = 0;
					g->fill = g->stroke = ink;
					no_colour = 1;
				} else {
					space_set(&g->fill, &grey_space);
					space_set(&g->stroke, &grey_space);
				}
				g->lw = 1;
				g->ndash = g->cap = g->join = 0;
				path_reset();
				run_stream(pat, r.p ? r : res);
			}
			no_colour = keep;
			pop();
		}
	nested--;
}

/* ---------- layers ---------- */

/* is this layer (or group of layers) off when the document opens? */
static int layer_off(struct ob raw)
{
	struct ob d = resolve(raw), v;
	struct iter it;
	int n = ref_num(raw);

	if (name_is(dict_get(d, "Type"), "OCMD")) {
		struct ob o = dict_raw(d, "OCGs");
		if (ob_type(resolve(o)) == T_DICT)
			return layer_off(o);
		it = arr_start(resolve(o));
		if (!it.p)
			return 0;
		while (arr_next(&it, &v))	/* seen when any of them is */
			if (ref_num(v) != n && !layer_off(v))
				return 0;
		return 1;
	}
	if (!n)
		return 0;
	it = arr_start(dict_get(dict_get(dict_get(doc_root, "OCProperties"), "D"), "OFF"));
	while (arr_next(&it, &v))
		if (ref_num(v) == n)
			return 1;
	return 0;
}

/* ---------- the commands ---------- */

static void set_gs(struct ob d, struct ob res)
{
	struct iter it = arr_start(d);
	struct ob k, raw, v;
	char n[16];

	while (dict_next(&it, &k, &raw)) {
		ob_name(k, n, sizeof(n));
		v = resolve(raw);
		if (!strcmp(n, "LW")) {
			g->lw = ob_num(v, 1);
		} else if (!strcmp(n, "LC")) {
			g->cap = ob_int(v, 0);
		} else if (!strcmp(n, "LJ")) {
			g->join = ob_int(v, 0);
		} else if (!strcmp(n, "ML")) {
			g->miter = ob_num(v, 10);
		} else if (!strcmp(n, "D")) {
			g->ndash = arr_nums(arr_get(v, 0), g->dash, 8);
			g->dphase = ob_num(arr_get(v, 1), 0);
		} else if (!strcmp(n, "ca")) {
			g->ca = ob_num(v, 1);
			g->fill.ready = 0;
		} else if (!strcmp(n, "CA")) {
			g->CA = ob_num(v, 1);
			g->stroke.ready = 0;
		} else if (!strcmp(n, "BM")) {
			if (ob_type(v) == T_ARR)
				v = arr_get(v, 0);
			g->mult = name_is(v, "Multiply") || name_is(v, "Darken");
			g->fill.ready = g->stroke.ready = 0;
		} else if (!strcmp(n, "SMask")) {
			soft_mask(v, res);
		} else if (!strcmp(n, "Font")) {
			struct ob f = { 0 };
			struct iter i2 = arr_start(v);
			if (arr_next(&i2, &f)) {
				g->font = font_get(resolve(f), ref_num(f));
				g->size = ob_num(arr_get(v, 1), 1);
			}
		}
	}
}

static void draw_form(struct ob o, struct ob res)
{
	double m[6] = { 1, 0, 0, 1, 0, 0 }, box[4];
	struct ob r = dict_get(o, "Resources");
	double ktm[6], ktlm[6];

	if (nested > 14)
		return;
	nested++;
	memcpy(ktm, tm, sizeof(tm));
	memcpy(ktlm, tlm, sizeof(tlm));
	push();
	arr_nums(dict_get(o, "Matrix"), m, 6);
	mul(g->m, m, g->m);
	if (dict_get(o, "Group").p) {	/* see-through as a whole */
		g->all *= g->ca;
		g->all_mult |= g->mult;
		g->ca = g->CA = 1;
		g->mult = 0;
		g->fill.ready = g->stroke.ready = 0;
	}
	path_reset();
	if (arr_nums(dict_get(o, "BBox"), box, 4) == 4) {
		path_to('M', box[0], box[1]);
		path_to('L', box[2], box[1]);
		path_to('L', box[2], box[3]);
		path_to('L', box[0], box[3]);
		path_op('Z', 0, NULL);
		clip_path(0);
		path_reset();
	}
	if (g->clip.x0 < g->clip.x1 && g->clip.y0 < g->clip.y1)
		run_stream(o, r.p ? r : res);
	pop();
	path_reset();
	memcpy(tm, ktm, sizeof(tm));
	memcpy(tlm, ktlm, sizeof(tlm));
	nested--;
}

static void draw_object(const uchar *name, const uchar *e, struct ob res)
{
	struct ob raw = dict_name(dict_get(res, "XObject"), name, e), o = resolve(raw);
	struct ob oc = dict_raw(o, "OC"), sub = dict_get(o, "Subtype");

	if (ob_type(o) != T_DICT || (oc.p && layer_off(oc)))
		return;
	if (name_is(sub, "Image"))
		draw_picture(o, ref_num(raw), NULL, res);
	else if (name_is(sub, "Form") || dict_raw(o, "BBox").p)
		draw_form(o, res);
}

struct arg { double v; const uchar *p; };	/* p: not a number, its text */

#define MAXARG	40

/* the colour commands with any number of numbers, or a pattern's name */
static void set_colour(struct ink *k, const struct arg *a, int n, const uchar *e, struct ob res)
{
	int i;

	if (n && a[n - 1].p) {
		if (*a[n - 1].p == '/') {
			k->pat = resolve(dict_name(dict_get(res, "Pattern"), a[n - 1].p, e));
			if (k->sp->kind != S_PATTERN)
				k->sp = &pat_space;
		}
		n--;
	} else {
		k->pat.p = NULL;
	}
	for (i = 0; i < n && i < FMAX; i++)
		k->c[i] = a[i].v;
	k->ready = 0;
}

static void device_colour(struct ink *k, struct space *sp, const struct arg *a, int n)
{
	int i;

	space_set(k, sp);
	for (i = 0; i < sp->n; i++)
		k->c[i] = i < n ? a[i].v : 0;
}

/* a picture written in the commands themselves; where they go on */
static const uchar *inline_picture(const uchar *p, const uchar *e, struct ob res)
{
	const uchar *d = p, *q, *data;
	struct ob im = { 0 };
	uchar *t;
	size_t n;

	/* its keys, up to ID, as a dictionary of its own */
	for (;;) {
		p = skip_ws(p, e);
		if (p >= e)
			return e;
		if (*p != '/')
			break;
		p = skip_value(skip_token(p, e), e);
	}
	n = p - d;
	t = mget(n + 8);
	memcpy(t, "<<", 2);
	memcpy(t + 2, d, n);
	memcpy(t + 2 + n, " >>", 3);
	im.p = t;
	im.e = t + n + 5;
	p = skip_token(p, e);		/* ID */
	if (p < e)
		p++;
	data = p;
	/* without filters its size is known */
	if (!dict_get2(im, "Filter", "F").p) {
		int W = ob_int(dict_get2(im, "Width", "W"), 0), H = ob_int(dict_get2(im, "Height", "H"), 0);
		int bpc = ob_bool(dict_get2(im, "ImageMask", "IM"), 0) ? 1 :
			  ob_int(dict_get2(im, "BitsPerComponent", "BPC"), 8);
		struct ob cs = dict_raw(im, "ColorSpace").p ? dict_raw(im, "ColorSpace") :
			       dict_raw(im, "CS");
		int k = cs.p ? space_open(cs, res, 0)->n : 1;
		double len = ((double)W * bpc * k + 7) / 8;
		len = floor(len) * H;
		if (len > 0 && len < e - p)
			p += (size_t)len;
	}
	/* the end: "EI" by itself, with commands after it and not more data */
	for (q = p; q + 1 < e; q++) {
		const uchar *k;
		if (q[0] != 'E' || q[1] != 'I' || (q > data && !(ctab[q[-1]] & C_WS)) ||
		    (q + 2 < e && !(ctab[q[2]] & C_WS)))
			continue;
		for (k = q + 2; k < e && k < q + 12; k++)
			if (*k > 126 || (*k < 32 && !(ctab[*k] & C_WS)))
				break;
		if (k == e || k == q + 12)
			break;
	}
	if (q + 1 >= e)
		q = e;
	draw_picture(im, 0, st_mem(data, q - data), res);
	mfree(t);
	return q + 2 < e ? q + 2 : e;
}

static void text_end(void)
{
	if (text_clip) {
		area_changed();
		mask_free(g->clip.m);
		g->clip.m = text_clip;
		text_clip = NULL;
	}
}

#define O1(a)		(a)
#define O2(a, b)	((a) << 8 | (b))
#define O3(a, b, c)	((a) << 16 | (b) << 8 | (c))

static void run_code(const uchar *p, const uchar *e, struct ob res)
{
	struct arg a[MAXARG];
	int n = 0, clip = 0, depth0 = g_depth, marks[32], nmarks = 0;
	struct ob o = { 0 };

	while (p < e) {
		const uchar *t = p;
		int op, i;
		if (ctab[*p] & C_WS) {
			p++;
			continue;
		}
		if (ctab[*p] & C_NUM) {
			if (n < MAXARG) {
				p = get_num(p, e, &a[n].v);
				a[n++].p = NULL;
			}
			if (p == t)
				p = skip_token(p, e);
			else if (n >= MAXARG && p > t && (ctab[*p] & C_NUM))
				p = skip_token(p, e);
			continue;
		}
		switch (*p) {
		case '%':
			p = skip_ws(p, e);
			continue;
		case '/': case '(': case '<': case '[':
			p = skip_value(p, e);
			if (n < MAXARG) {
				a[n].v = 0;
				a[n++].p = t;
			}
			continue;
		case ']': case '>': case ')': case '{': case '}':
			p++;
			continue;
		}
		p = skip_token(p, e);
		for (op = 0, i = 0; i < 3 && t + i < p; i++)
			op = op << 8 | t[i];
		if (p - t > 3)
			op = 0;
		tick();
#define V(i)	(a[i].v)
#define NEED(k)	if (n < (k)) break
#define ARG(i)	(o.p = a[i].p, o.e = e, o)
		switch (op) {
		/* state */
		case O1('q'):
			push();
			break;
		case O1('Q'):
			if (g_depth > depth0)
				pop();
			break;
		case O2('c', 'm'): {
			double m[6];
			NEED(6);
			for (i = 0; i < 6; i++)
				m[i] = V(i);
			mul(g->m, m, g->m);
			break;
		}
		case O1('w'):
			NEED(1);
			g->lw = fabs(V(0));
			break;
		case O1('J'):
			NEED(1);
			g->cap = (int)V(0);
			break;
		case O1('j'):
			NEED(1);
			g->join = (int)V(0);
			break;
		case O1('M'):
			NEED(1);
			g->miter = V(0);
			break;
		case O1('d'):
			NEED(2);
			g->ndash = arr_nums(ARG(0), g->dash, 8);
			g->dphase = V(1);
			for (i = 0; i < g->ndash; i++)
				if (g->dash[i] < 0)
					g->ndash = 0;
			break;
		case O2('g', 's'):
			NEED(1);
			if (a[0].p)
				set_gs(resolve(dict_name(dict_get(res, "ExtGState"), a[0].p, e)), res);
			break;
		/* paths */
		case O1('m'):
			NEED(2);
			path_to('M', V(n - 2), V(n - 1));
			break;
		case O1('l'):
			NEED(2);
			path_to('L', V(n - 2), V(n - 1));
			break;
		case O1('c'):
			NEED(6);
			path_curve(dev(V(0), V(1)), dev(V(2), V(3)), dev(V(4), V(5)));
			break;
		case O1('v'):
			NEED(4);
			path_curve(cur, dev(V(0), V(1)), dev(V(2), V(3)));
			break;
		case O1('y'):
			NEED(4);
			path_curve(dev(V(0), V(1)), dev(V(2), V(3)), dev(V(2), V(3)));
			break;
		case O1('h'):
			if (nops) {
				path_op('Z', 0, NULL);
				cur = begin;
			}
			break;
		case O2('r', 'e'):
			NEED(4);
			path_to('M', V(0), V(1));
			path_to('L', V(0) + V(2), V(1));
			path_to('L', V(0) + V(2), V(1) + V(3));
			path_to('L', V(0), V(1) + V(3));
			path_op('Z', 0, NULL);
			cur = begin;
			break;
		case O1('W'):
			clip = 1;
			break;
		case O2('W', '*'):
			clip = 2;
			break;
		case O1('s'):
		case O1('b'):
		case O2('b', '*'):
			if (nops)
				path_op('Z', 0, NULL);
			/* fall through */
		case O1('S'):
		case O1('f'):
		case O1('F'):
		case O2('f', '*'):
		case O1('B'):
		case O2('B', '*'):
		case O1('n'): {
			int ch = op > 255 ? op >> 8 : op, star = op > 255;
			if (ch == 'f' || ch == 'F' || ch == 'B' || ch == 'b')
				fill_path(star, res);
			if (ch == 's' || ch == 'S' || ch == 'B' || ch == 'b')
				stroke_path(res);
			if (clip) {
				if (nops)
					clip_path(clip == 2);
				else
					clip_nothing(&g->clip);
			}
			clip = 0;
			path_reset();
			break;
		}
		/* colours */
		case O1('g'):
		case O1('G'):
			if (!no_colour)
				device_colour(op == 'g' ? &g->fill : &g->stroke, &grey_space, a, n);
			break;
		case O2('r', 'g'):
		case O2('R', 'G'):
			if (!no_colour)
				device_colour(t[0] == 'r' ? &g->fill : &g->stroke, &rgb_space, a, n);
			break;
		case O1('k'):
		case O1('K'):
			if (!no_colour)
				device_colour(op == 'k' ? &g->fill : &g->stroke, &cmyk_space, a, n);
			break;
		case O2('c', 's'):
		case O2('C', 'S'):
			NEED(1);
			if (!no_colour && a[0].p)
				space_set(t[0] == 'c' ? &g->fill : &g->stroke, space_open(ARG(0), res, 0));
			break;
		case O2('s', 'c'):
		case O3('s', 'c', 'n'):
			if (!no_colour)
				set_colour(&g->fill, a, n, e, res);
			break;
		case O2('S', 'C'):
		case O3('S', 'C', 'N'):
			if (!no_colour)
				set_colour(&g->stroke, a, n, e, res);
			break;
		case O2('s', 'h'):
			NEED(1);
			if (a[0].p)
				shade(resolve(dict_name(dict_get(res, "Shading"), a[0].p, e)), g->m,
				      g->ca, res);
			break;
		/* text */
		case O2('B', 'T'):
			for (i = 0; i < 6; i++)
				tm[i] = tlm[i] = i == 0 || i == 3;
			break;
		case O2('E', 'T'):
			text_end();
			break;
		case O2('T', 'f'):
			NEED(2);
			g->size = V(1);
			if (a[0].p) {
				struct ob raw = dict_name(dict_get(res, "Font"), a[0].p, e);
				struct ob d = resolve(raw);
				g->font = ob_type(d) == T_DICT ? font_get(d, ref_num(raw)) : NULL;
			}
			break;
		case O2('T', 'c'):
			NEED(1);
			g->tc = V(0);
			break;
		case O2('T', 'w'):
			NEED(1);
			g->tw = V(0);
			break;
		case O2('T', 'z'):
			NEED(1);
			g->tz = V(0) / 100;
			break;
		case O2('T', 'L'):
			NEED(1);
			g->tl = V(0);
			break;
		case O2('T', 's'):
			NEED(1);
			g->rise = V(0);
			break;
		case O2('T', 'r'):
			NEED(1);
			g->mode = (int)V(0) & 7;
			break;
		case O2('T', 'D'):
			NEED(2);
			g->tl = -V(1);
			/* fall through */
		case O2('T', 'd'): {
			double m[6] = { 1, 0, 0, 1, 0, 0 };
			NEED(2);
			m[4] = V(0);
			m[5] = V(1);
			mul(tlm, m, tlm);
			memcpy(tm, tlm, sizeof(tm));
			break;
		}
		case O2('T', 'm'):
			NEED(6);
			for (i = 0; i < 6; i++)
				tm[i] = tlm[i] = V(i);
			break;
		case O1('"'):
			NEED(3);
			g->tw = V(0);
			g->tc = V(1);
			/* fall through */
		case O1('\''):
		case O2('T', '*'): {
			double m[6] = { 1, 0, 0, 1, 0, -g->tl };
			mul(tlm, m, tlm);
			memcpy(tm, tlm, sizeof(tm));
			if (op == O2('T', '*'))
				break;
		}
			/* fall through */
		case O2('T', 'j'):
			NEED(1);
			if (a[n - 1].p)
				show_ob(ARG(n - 1));
			break;
		case O2('T', 'J'): {
			struct iter it;
			struct ob v;
			NEED(1);
			if (!a[0].p)
				break;
			it = arr_start(ARG(0));
			while (arr_next(&it, &v)) {
				if (ob_type(v) == T_STR) {
					show_ob(v);
				} else {
					double k = -ob_num(v, 0) / 1000 * g->size;
					if (g->font && font_vertical(g->font)) {
						tm[4] += k * tm[2];
						tm[5] += k * tm[3];
					} else {
						k *= g->tz;
						tm[4] += k * tm[0];
						tm[5] += k * tm[1];
					}
				}
			}
			break;
		}
		/* pictures and forms */
		case O2('D', 'o'):
			NEED(1);
			if (a[0].p && !hidden)
				draw_object(a[0].p, e, res);
			break;
		case O2('B', 'I'):
			p = inline_picture(p, e, res);
			break;
		/* layers */
		case O3('B', 'M', 'C'):
		case O3('B', 'D', 'C'): {
			int off = 0;
			if (op == O3('B', 'D', 'C') && n > 1 && a[0].p && a[1].p && *a[1].p == '/' &&
			    name_is(ARG(0), "OC"))
				off = layer_off(dict_name(dict_get(res, "Properties"), a[1].p, e));
			if (nmarks < 32)
				marks[nmarks] = off;
			else
				off = 0;
			nmarks++;
			hidden += off;
			break;
		}
		case O3('E', 'M', 'C'):
			if (nmarks > 0 && --nmarks < 32)
				hidden -= marks[nmarks];
			break;
		/* a letter that is a drawing: this one takes the text's colour */
		case O2('d', '1'):
			no_colour = 1;
			break;
		}
		n = 0;
#undef V
#undef NEED
#undef ARG
	}
	while (nmarks > 0)
		if (--nmarks < 32)
			hidden -= marks[nmarks];
	while (g_depth > depth0)
		pop();
}

static void run_stream(struct ob o, struct ob res)
{
	size_t n;
	uchar *b = stream_all(o, &n);

	if (b)
		run_code(b, b + n, res);
	mfree(b);
}

/*
 * A letter of a Type 3 font, itself a small drawing (LaTeX documents with
 * bitmap fonts have only those). When it takes the text's colour it is
 * drawn once in black on a piece of white paper of its own, and the greys
 * that gives are kept like any other letter's coverage.
 */
static void run_type3(struct font *f, int code, const double m[4], double x, double y)
{
	double fm[6], t[6], full[6] = { m[0], m[1], m[2], m[3], x, y }, ktm[6], ktlm[6];
	struct ob res, proc = font_proc(f, code);
	int keep = no_colour;
	uchar *b;
	size_t n;

	font_type3(f, fm, &res);
	if (ob_type(proc) != T_DICT || nested > 4)
		return;
	memcpy(ktm, tm, sizeof(tm));
	memcpy(ktlm, tlm, sizeof(tlm));
	mul(t, fm, full);
	nested++;
	if (m[1] == 0 && m[2] == 0 && g->mode < 4 && !text_clip) {
		int ix = (int)floor(x), iy = (int)floor(y + 0.5), sx = (int)((x - ix) * 2);
		int key = code << 1 | sx, s = cur_strike < 0 ? strike_get(f, m) : cur_strike;
		struct glyph *k;
		double d[6];
		const uchar *p;
		int i;
		cur_strike = s;
		k = glyph_find(s, key);
		if (k)
			goto have;
		b = stream_all(proc, &n);
		if (!b)
			goto out;
		for (p = b, i = 0; i < 6; i++) {
			p = skip_ws(p, b + n);
			if (p >= b + n || !(ctab[*p] & C_NUM))
				break;
			p = get_num(p, b + n, &d[i]);
		}
		p = skip_ws(p, b + n);
		if (i == 6 && b + n - p > 2 && p[0] == 'd' && p[1] == '1') {
			double q[4], lo[2] = { 1e9, 1e9 }, hi[2] = { -1e9, -1e9 };
			int w, h, x0, y0, d0 = dirty0, d1 = dirty1;
			struct target page = T;
			t[4] -= x - sx * 0.5 - 0.25;	/* its origin near 0, 0 */
			t[5] -= y;
			for (i = 0; i < 4; i++) {
				at(t, d[i & 1 ? 4 : 2], d[i & 2 ? 5 : 3], &q[0], &q[1]);
				if (q[0] < lo[0]) lo[0] = q[0];
				if (q[0] > hi[0]) hi[0] = q[0];
				if (q[1] < lo[1]) lo[1] = q[1];
				if (q[1] > hi[1]) hi[1] = q[1];
			}
			if (lo[0] > -300 && hi[0] < 300 && lo[1] > -300 && hi[1] < 300 &&
			    hi[0] > lo[0] && hi[1] > lo[1]) {
				struct target tmp;
				x0 = (int)floor(lo[0]) - 1;
				y0 = (int)floor(lo[1]) - 1;
				w = (int)ceil(hi[0]) + 1 - x0;
				h = (int)ceil(hi[1]) + 1 - y0;
				tmp.w = w;
				tmp.h = h;
				tmp.grey = 1;
				tmp.px = mget((size_t)w * h);
				memset(tmp.px, 255, (size_t)w * h);
				push();
				fresh(w, h);
				memcpy(g->m, t, sizeof(t));
				g->m[4] -= x0;
				g->m[5] -= y0;
				T = tmp;
				path_reset();
				run_code(b, b + n, res);
				T = page;
				pop();
				dirty0 = d0;
				dirty1 = d1;
				/* a letter drawn with letters may have cleared them */
				if (cur_strike != s || nstrikes <= s)
					cur_strike = s = strike_get(f, m);
				k = glyph_new(s, key, w, h);
				k->x = x0;
				k->y = y0;
				for (i = 0; i < w * h; i++)
					k->lev[i] = ((255 - tmp.px[i]) * 7 + 127) / 255;
				mfree(tmp.px);
			}
		}
		mfree(b);
have:
		if (k) {
			if (k->w)
				draw_levels(ix + k->x, iy + k->y, k->w, k->h, k->lev,
					    ink_paint(&g->fill, g->ca), area());
			goto out;
		}
		mul(t, fm, full);
	}
	push();
	memcpy(g->m, t, sizeof(t));
	g->lw = 1;
	path_reset();
	run_stream(proc, res);
	pop();
	cur_strike = -1;
out:
	no_colour = keep;
	nested--;
	memcpy(tm, ktm, sizeof(tm));
	memcpy(tlm, ktlm, sizeof(tlm));
}

/* ---------- a page ---------- */

void page_size(const struct doc_page *pg, int rot, double *w, double *h)
{
	double a = pg->box[2] - pg->box[0], b = pg->box[3] - pg->box[1];

	if ((pg->rot + rot) % 180) {
		*w = b;
		*h = a;
	} else {
		*w = a;
		*h = b;
	}
}

/* filled-in forms and notes are kept beside the page, each with its own
 * little drawing */
static void draw_notes(struct doc_page *pg)
{
	struct iter it = arr_start(dict_get(pg->dict, "Annots"));
	struct ob v;

	while (arr_next(&it, &v)) {
		struct ob a = resolve(v), n = dict_get(dict_get(a, "AP"), "N"), oc = dict_raw(a, "OC");
		int fl = ob_int(dict_get(a, "F"), 0), i;
		double r[4], b[4], m[6] = { 1, 0, 0, 1, 0, 0 }, t[6], x, y;
		double lo[2] = { 1e30, 1e30 }, hi[2] = { -1e30, -1e30 };
		if (ob_type(n) != T_DICT || (fl & (2 | 32)) || (oc.p && layer_off(oc)) ||
		    name_is(dict_get(a, "Subtype"), "Popup"))
			continue;
		if (!dict_raw(n, "BBox").p) {		/* one for each state */
			char s[64];
			if (ob_name(dict_get(a, "AS"), s, sizeof(s)) <= 0)
				continue;
			n = dict_get(n, s);
		}
		if (arr_nums(dict_get(a, "Rect"), r, 4) != 4 || arr_nums(dict_get(n, "BBox"), b, 4) != 4)
			continue;
		arr_nums(dict_get(n, "Matrix"), m, 6);
		for (i = 0; i < 4; i++) {
			at(m, b[i & 1 ? 2 : 0], b[i & 2 ? 3 : 1], &x, &y);
			if (x < lo[0]) lo[0] = x;
			if (x > hi[0]) hi[0] = x;
			if (y < lo[1]) lo[1] = y;
			if (y > hi[1]) hi[1] = y;
		}
		if (hi[0] <= lo[0] || hi[1] <= lo[1])
			continue;
		if (r[0] > r[2]) {
			x = r[0]; r[0] = r[2]; r[2] = x;
		}
		if (r[1] > r[3]) {
			x = r[1]; r[1] = r[3]; r[3] = x;
		}
		t[0] = (r[2] - r[0]) / (hi[0] - lo[0]);
		t[3] = (r[3] - r[1]) / (hi[1] - lo[1]);
		t[1] = t[2] = 0;
		t[4] = r[0] - lo[0] * t[0];
		t[5] = r[1] - lo[1] * t[3];
		push();
		mul(g->m, t, base_m);
		draw_form(n, pg->res);
		pop();
	}
}

void page_draw(struct doc_page *pg, double s, int rot, int x0, int y0)
{
	struct ob c = dict_get(pg->dict, "Contents"), v;
	double w, h, r[6] = { 1, 0, 0, 1, 0, 0 };
	size_t n = 0, k;
	uchar *b = NULL;

	page_size(pg, rot, &w, &h);
	/* points, y up -> pixels, y down, turned */
	switch ((pg->rot + rot) % 360) {
	case 0:
		r[0] = 1; r[3] = -1;
		r[4] = -pg->box[0];
		r[5] = pg->box[3];
		break;
	case 90:
		r[0] = r[3] = 0;
		r[1] = 1; r[2] = 1;
		r[4] = -pg->box[1];
		r[5] = -pg->box[0];
		break;
	case 180:
		r[0] = -1; r[3] = 1;
		r[4] = pg->box[2];
		r[5] = -pg->box[1];
		break;
	default:
		r[0] = r[3] = 0;
		r[1] = -1; r[2] = -1;
		r[4] = pg->box[3];
		r[5] = pg->box[2];
	}
	for (k = 0; k < 6; k++)
		base_m[k] = r[k] * s;
	base_m[4] -= x0;
	base_m[5] -= y0;

	path_reset();
	pts = NULL;
	ops = NULL;
	flat = NULL;
	cap_pts = cap_ops = cap_flat = 0;
	spaces = NULL;
	text_clip = NULL;
	nested = no_colour = hidden = page_missing = page_part = 0;
	cur_strike = -1;
	g_depth = 0;
	dirty0 = T.h;
	dirty1 = 0;
	g = mget(sizeof(*g));
	memcpy(g->m, base_m, sizeof(base_m));
	g->clip.x1 = T.w;
	g->clip.y1 = T.h;
	space_set(&g->fill, &grey_space);
	space_set(&g->stroke, &grey_space);
	g->lw = 1;
	g->miter = 10;
	g->ca = g->CA = g->all = 1;
	g->tz = 1;
	/* only the paper: the page may be smaller than T */
	clip_box(&g->clip, whole(floor(-x0)), whole(floor(-y0)), whole(ceil(w * s - 0.01) - x0),
		 whole(ceil(h * s - 0.01) - y0));

	if (ob_type(c) == T_ARR) {		/* the pieces are one text */
		struct iter it = arr_start(c);
		while (arr_next(&it, &v)) {
			uchar *q = stream_all(resolve(v), &k);
			if (!q)
				continue;
			b = mgrow(b, n + k + 1);
			memcpy(b + n, q, k);
			n += k;
			b[n++] = '\n';
			mfree(q);
		}
	} else {
		b = stream_all(c, &n);
	}
	if (b)
		run_code(b, b + n, pg->res);
	mfree(b);
	path_reset();
	draw_notes(pg);
	text_end();
	mask_free(g->clip.m);
	mask_free(g->both.m);
	mask_free(g->soft);
	mfree(g);
	g = NULL;
}

void page_flush(void)
{
	while (picts) {
		struct pict *n = picts->next;
		pict_free(picts);
		picts = n;
	}
	glyphs_flush();
	font_flush();
}
