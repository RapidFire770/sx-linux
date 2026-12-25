/*
 * pptx.c - reading PowerPoint's presentations (.pptx); pptxw.c writes them.
 *
 * Such a file is a zip with a part for each slide. A slide lies on a layout
 * and a layout on a master, and each has shapes: those of a slide say only
 * what is different from the shape with the same number, or of the same kind,
 * on its layout, and that one what is different from the master's. So first
 * all that holds for a shape is put together (struct props), and then it
 * becomes one of ours. Here a slide has only a master: a layout that shows
 * something itself becomes a master of its own.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "geopath.h"
#include "import.h"
#include "plot.h"

#define EMU	635			/* in a twip */

static struct zip *z;
static struct rel *rels;		/* of the part that is read now */

static const char *att(struct xml *x, const char *n) { return xml_att(x, n); }
static int is(const char *a, const char *b) { return a && !strcmp(a, b); }

/* the name without what is before the colon */
static const char *nm(const struct xml *x)
{
	const char *c = strchr(x->name, ':');

	return c ? c + 1 : x->name;
}
#define AT(n) (!strcmp(nm(x), n))

/* the next one in the element that is open now; 0: it is closed */
static int child(struct xml *x)
{
	int k;

	while ((k = xml_next(x)) != XML_END) {
		if (k == XML_OPEN)
			return 1;
		if (k == XML_CLOSE)
			return 0;
	}
	return 0;
}

static int num(const char *s, int usual)
{
	double v = s && *s ? atof(s) : usual;

	return v > 2e9 ? 2000000000 : v < -2e9 ? -2000000000 : (int)v;
}

/* 1/1000 percent; newer files write "50%" */
static int percent(const char *s, int usual)
{
	return s && strchr(s, '%') ? (int)(atof(s) * 1000) : num(s, usual);
}

static int on(const char *s, int usual)
{
	return s ? is(s, "1") || is(s, "true") || is(s, "on") : usual;
}

static int twips(const char *s)
{
	int v = num(s, 0) / EMU;

	return v > 200000 ? 200000 : v < -200000 ? -200000 : v;
}

/* ---------- colours ---------- */

/* dark 1, light 1, dark 2, light 2, six accents, links */
static int theme[12];
/* which of them bg1, tx1, bg2, tx2, accent1 ... are on this master */
static const uchar usual_map[12] = { 1, 0, 3, 2, 4, 5, 6, 7, 8, 9, 10, 11 };
static uchar map[12];
static const char *const map_names[12] = {
	"bg1", "tx1", "bg2", "tx2", "accent1", "accent2", "accent3", "accent4", "accent5",
	"accent6", "hlink", "folHlink"
};
static const char *const theme_names[12] = {
	"dk1", "lt1", "dk2", "lt2", "accent1", "accent2", "accent3", "accent4", "accent5",
	"accent6", "hlink", "folHlink"
};

/* A colour as the file says it: another one that is changed in some steps.
 * GIVEN is the one that the shape gives when it names a style. */
#define GIVEN	-2
struct colour {
	int rgb;
	int n;
	struct { uchar kind; int v; } step[8];
};
enum { M_TINT, M_SHADE, M_LUM, M_LUMOFF, M_SAT, M_SATOFF, M_ALPHA, M_GREY, M_OTHER };
static const char *const step_names[] = {
	"tint", "shade", "lumMod", "lumOff", "satMod", "satOff", "alpha", "gray"
};

static int preset_colour(const char *v)
{
	static const struct { const char *name; int rgb; } c[] = {
		{ "black", 0 }, { "white", 0xFFFFFF }, { "red", 0xFF0000 }, { "green", 0x008000 },
		{ "blue", 0x0000FF }, { "yellow", 0xFFFF00 }, { "cyan", 0x00FFFF }, { "aqua", 0x00FFFF },
		{ "magenta", 0xFF00FF }, { "fuchsia", 0xFF00FF }, { "gray", 0x808080 }, { "grey", 0x808080 },
		{ "lime", 0x00FF00 }, { "maroon", 0x800000 }, { "navy", 0x000080 }, { "olive", 0x808000 },
		{ "orange", 0xFFA500 }, { "purple", 0x800080 }, { "silver", 0xC0C0C0 }, { "teal", 0x008080 },
		{ "ltGray", 0xD3D3D3 }, { "lightGray", 0xD3D3D3 }, { "dkGray", 0xA9A9A9 },
		{ "darkGray", 0xA9A9A9 }, { "dkBlue", 0x00008B }, { "darkBlue", 0x00008B },
		{ "dkRed", 0x8B0000 }, { "darkRed", 0x8B0000 }, { "dkGreen", 0x006400 },
		{ "darkGreen", 0x006400 }, { "gold", 0xFFD700 }, { "pink", 0xFFC0CB }, { "brown", 0xA52A2A },
		{ "tomato", 0xFF6347 }, { "ltBlue", 0xADD8E6 }, { "lightBlue", 0xADD8E6 },
	};
	int i;

	for (i = 0; i < (int)(sizeof(c) / sizeof(c[0])); i++)
		if (is(v, c[i].name))
			return c[i].rgb;
	return 0;
}

static int whole_byte(double v)
{
	return v <= 0 ? 0 : v >= 1 ? 255 : (int)(v * 255 + .5);
}

static void to_hsl(const double *c, double *h, double *s, double *l)
{
	double a = fmax(c[0], fmax(c[1], c[2])), b = fmin(c[0], fmin(c[1], c[2])), d = a - b;

	*l = (a + b) / 2;
	*h = *s = 0;
	if (d <= 0)
		return;
	*s = d / (*l > .5 ? 2 - a - b : a + b);
	*h = a == c[0] ? (c[1] - c[2]) / d + (c[1] < c[2] ? 6 : 0) :
		a == c[1] ? (c[2] - c[0]) / d + 2 : (c[0] - c[1]) / d + 4;
}

static double part_of(double p, double q, double t)
{
	t = fmod(t + 6, 6);
	return t < 1 ? p + (q - p) * t : t < 3 ? q : t < 4 ? p + (q - p) * (4 - t) : p;
}

static void to_rgb(double *c, double h, double s, double l)
{
	double q, p;

	l = l < 0 ? 0 : l > 1 ? 1 : l;
	s = s < 0 ? 0 : s > 1 ? 1 : s;
	q = l < .5 ? l * (1 + s) : l + s - l * s;
	p = 2 * l - q;
	c[0] = part_of(p, q, h + 2);
	c[1] = part_of(p, q, h);
	c[2] = part_of(p, q, h - 2);
}

/* given: for GIVEN. clear: percent of what is under it that shows */
static int rgb_now(const struct colour *k, int given, int *clear)
{
	int rgb = k->rgb == GIVEN ? given : k->rgb, i, j;
	double c[3], h, s, l;

	if (rgb < 0)
		return NO_COLOUR;
	for (j = 0; j < 3; j++)
		c[j] = (rgb >> (16 - 8 * j) & 255) / 255.;
	for (i = 0; i < k->n; i++) {
		double v = k->step[i].v / 100000.;

		switch (k->step[i].kind) {
		case M_TINT:		/* as much of it as that, and white; in light */
			for (j = 0; j < 3; j++)
				c[j] = pow(1 - (1 - pow(c[j], 2.3)) * v, 1 / 2.3);
			break;
		case M_SHADE:
			for (j = 0; j < 3; j++)
				c[j] = pow(pow(c[j], 2.3) * v, 1 / 2.3);
			break;
		case M_LUM: case M_LUMOFF: case M_SAT: case M_SATOFF:
			to_hsl(c, &h, &s, &l);
			if (k->step[i].kind == M_LUM)
				l *= v;
			else if (k->step[i].kind == M_LUMOFF)
				l += v;
			else if (k->step[i].kind == M_SAT)
				s *= v;
			else
				s += v;
			to_rgb(c, h, s, l);
			break;
		case M_GREY:
			c[0] = c[1] = c[2] = c[0] * .3 + c[1] * .59 + c[2] * .11;
			break;
		case M_ALPHA:
			if (clear)
				*clear = v >= 1 ? 0 : v <= 0 ? 100 : (int)((1 - v) * 100 + .5);
			break;
		}
		for (j = 0; j < 3; j++)
			c[j] = c[j] < 0 ? 0 : c[j] > 1 ? 1 : c[j];
	}
	return whole_byte(c[0]) << 16 | whole_byte(c[1]) << 8 | whole_byte(c[2]);
}

/* x is at one of the elements that are a colour */
static struct colour read_colour(struct xml *x)
{
	struct colour c = { NO_COLOUR, 0, { { 0, 0 } } };
	const char *v = att(x, "val");
	int i;

	if (AT("srgbClr")) {
		c.rgb = v ? hex_colour(v) : 0;
	} else if (AT("sysClr")) {
		const char *l = att(x, "lastClr");

		c.rgb = l ? hex_colour(l) : is(v, "window") ? 0xFFFFFF : 0;
	} else if (AT("prstClr")) {
		c.rgb = preset_colour(v);
	} else if (AT("scrgbClr")) {
		static const char *const n[3] = { "r", "g", "b" };

		for (c.rgb = i = 0; i < 3; i++)
			c.rgb = c.rgb << 8 | whole_byte(pow(percent(att(x, n[i]), 0) / 100000., 1 / 2.3));
	} else if (AT("hslClr")) {
		double q[3];

		to_rgb(q, num(att(x, "hue"), 0) / 3600000., percent(att(x, "sat"), 0) / 100000.,
		       percent(att(x, "lum"), 0) / 100000.);
		c.rgb = whole_byte(q[0]) << 16 | whole_byte(q[1]) << 8 | whole_byte(q[2]);
	} else if (AT("schemeClr")) {
		if (is(v, "phClr"))
			c.rgb = GIVEN;
		for (i = 0; i < 12; i++) {
			if (is(v, theme_names[i]))
				c.rgb = theme[i];
			if (is(v, map_names[i]))
				c.rgb = theme[map[i]];
		}
	}
	if (c.rgb == NO_COLOUR)
		c.rgb = 0;
	while (child(x)) {
		if (c.n < 8) {
			for (i = 0; i < M_OTHER && !AT(step_names[i]); i++)
				;
			c.step[c.n].kind = i;
			c.step[c.n++].v = percent(att(x, "val"), i == M_GREY ? 0 : 100000);
		}
		xml_skip(x);
	}
	return c;
}

static struct colour colour_in(struct xml *x)
{
	struct colour c = { NO_COLOUR, 0, { { 0, 0 } } };

	while (child(x)) {
		if (strstr(x->name, "Clr"))
			c = read_colour(x);
		else
			xml_skip(x);
	}
	return c;
}

/* ---------- grounds and lines ---------- */

struct ground {
	uchar kind, round;
	short angle;
	struct colour a, b;
	struct pict *pict;
	int clear;
	int half;			/* a pattern: percent of a in b */
};

static struct pict *picture(const char *id)
{
	struct rel *r = rel_find(rels, id);
	struct pict *p = NULL;
	uchar *b;
	size_t n;

	if (r && !r->outside && (b = zip_all(z, r->to, &n))) {
		p = pict_new(b, n);
		free(b);
	}
	if (!p)
		lose("pictures that aren't in the file");
	else if (!p->w)
		lose("pictures of a kind that can't be shown");
	return p;
}

/* a blip: its picture, how clear it is; an .svg has a .png beside it */
static struct pict *read_blip(struct xml *x, int *clear)
{
	struct pict *p = att(x, "r:embed") ? picture(att(x, "r:embed")) : NULL;

	while (child(x)) {
		if (AT("alphaModFix"))
			*clear = 100 - percent(att(x, "amt"), 100000) / 1000;
		xml_skip(x);
	}
	return p;
}

static struct ground group_ground;

static int is_ground(struct xml *x)
{
	return AT("noFill") || AT("solidFill") || AT("gradFill") || AT("blipFill") ||
		AT("pattFill") || AT("grpFill");
}

static struct ground read_ground(struct xml *x)
{
	struct ground g;
	int low = 200000, high = -1, stops = 0;
	struct colour mid = { 0, 0, { { 0, 0 } } };

	memset(&g, 0, sizeof(g));
	g.half = 100;
	if (AT("solidFill")) {
		g.kind = FL_PLAIN;
		g.a = colour_in(x);
	} else if (AT("grpFill")) {
		xml_skip(x);
		return group_ground;
	} else if (AT("gradFill")) {
		g.kind = FL_BLEND;
		while (child(x)) {
			if (AT("gsLst")) {
				while (child(x)) {
					int pos = percent(att(x, "pos"), 0);
					struct colour c = colour_in(x);

					stops++;
					if (pos > 25000 && pos < 75000)
						mid = c;
					if (pos < low) {
						low = pos;
						g.a = c;
					}
					if (pos >= high) {
						high = pos;
						g.b = c;
					}
				}
			} else if (AT("lin")) {
				g.angle = (num(att(x, "ang"), 0) / 60000 % 360 + 360) % 360;
				xml_skip(x);
			} else if (AT("path")) {
				g.round = 1;
				xml_skip(x);
			} else {
				xml_skip(x);
			}
		}
		if (stops < 2)
			g.kind = stops ? FL_PLAIN : FL_NONE;
		else if (stops > 2 && !memcmp(&g.a, &g.b, sizeof(g.a)) && !g.round) {
			g.b = g.a;		/* there and back: from the middle */
			g.a = mid;
			g.round = 1;
		}
	} else if (AT("pattFill")) {
		const char *v = att(x, "prst");

		g.kind = FL_PLAIN;
		g.half = v && !strncmp(v, "pct", 3) ? atoi(v + 3) : v && !strncmp(v, "lt", 2) ? 25 :
			v && !strncmp(v, "dk", 2) ? 70 : 45;
		while (child(x)) {
			if (AT("fgClr"))
				g.a = colour_in(x);
			else if (AT("bgClr"))
				g.b = colour_in(x);
			else
				xml_skip(x);
		}
	} else if (AT("blipFill")) {
		g.kind = FL_PICT;
		while (child(x)) {
			if (AT("blip"))
				g.pict = read_blip(x, &g.clear);
			else
				xml_skip(x);
		}
		if (!g.pict || !g.pict->w)
			g.kind = FL_NONE;
	} else {
		xml_skip(x);
	}
	return g;
}

static int mix(int a, int b, int percent)
{
	int i, o = 0;

	for (i = 0; i < 24; i += 8)
		o |= ((a >> i & 255) * percent + (b >> i & 255) * (100 - percent)) / 100 << i;
	return o;
}

static void ground_now(const struct ground *g, int given, struct fill *f)
{
	int clear = g->clear, other = 0;

	memset(f, 0, sizeof(*f));
	f->kind = g->kind;
	f->round = g->round;
	f->angle = g->angle;
	f->a = rgb_now(&g->a, given, &clear);
	f->b = g->kind == FL_BLEND || g->half < 100 ? rgb_now(&g->b, given, &other) : NO_COLOUR;
	if (g->kind == FL_BLEND)
		clear = (clear + other) / 2;
	if (g->half < 100)			/* what isn't said is white */
		f->a = mix(f->a < 0 ? 0xFFFFFF : f->a, f->b < 0 ? 0xFFFFFF : f->b, g->half);
	f->pict = g->pict;
	f->clear = clear < 0 ? 0 : clear > 100 ? 100 : clear;
	if ((g->kind == FL_PLAIN || g->kind == FL_BLEND) && (f->a < 0 || f->clear > 98))
		f->kind = FL_NONE;
}

struct edge {
	uchar has, dash, arrow[2], said;	/* said: it has a ground of its own */
	int wide;			/* twips; -1: not said */
	struct colour c;
};

static void read_edge(struct xml *x, struct edge *e)
{
	const char *v = att(x, "w");

	if (v)
		e->wide = twips(v);
	while (child(x)) {
		if (is_ground(x)) {
			struct ground g = read_ground(x);

			e->said = 1;
			e->has = g.kind != FL_NONE;
			if (g.kind == FL_PLAIN || g.kind == FL_BLEND)
				e->c = g.a;
			continue;
		}
		if (AT("prstDash")) {
			v = att(x, "val");
			e->dash = !v || is(v, "solid") ? 0 : is(v, "dot") || is(v, "sysDot") ? 1 : 2;
		} else if (AT("headEnd") || AT("tailEnd")) {
			v = att(x, "type");
			e->arrow[AT("tailEnd")] = v && !is(v, "none");
		}
		xml_skip(x);
	}
}

/* ---------- the theme ---------- */

static struct ground grounds[3], backs[3];
static int edges[3];			/* how wide, twips */
static char *major, *minor;		/* the fonts of titles and of the rest */
static char theme_name[60];

static void read_theme(const char *part)
{
	static const int usual[12] = { 0, 0xFFFFFF, 0x1F497D, 0xEEECE1, 0x4F81BD, 0xC0504D,
		0x9BBB59, 0x8064A2, 0x4BACC6, 0xF79646, 0x0000FF, 0x800080 };
	struct xml *x = part ? xml_open(z, part) : NULL;
	struct rel *was = rels;
	int k, n, i;

	memcpy(theme, usual, sizeof(theme));
	memset(grounds, 0, sizeof(grounds));
	for (i = 0; i < 3; i++) {
		grounds[i].kind = FL_PLAIN;
		grounds[i].a.rgb = GIVEN;
		grounds[i].half = 100;
		backs[i] = grounds[i];
		edges[i] = 10 + 10 * i;
	}
	free(major);
	free(minor);
	major = minor = NULL;
	*theme_name = 0;
	if (!x)
		return;
	rels = rels_read(z, part);
	while ((k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (AT("theme")) {
			snprintf(theme_name, sizeof(theme_name), "%s", att(x, "name") ? att(x, "name") : "");
		} else if (AT("clrScheme")) {
			while (child(x)) {
				for (n = 0; n < 12 && !AT(theme_names[n]); n++)
					;
				if (n < 12) {
					struct colour c = colour_in(x);

					i = rgb_now(&c, 0, NULL);
					theme[n] = i < 0 ? 0 : i;
				} else {
					xml_skip(x);
				}
			}
		} else if (AT("majorFont") || AT("minorFont")) {
			char **to = AT("majorFont") ? &major : &minor;

			while (child(x)) {
				if (AT("latin") && !*to && att(x, "typeface"))
					*to = xstrdup(att(x, "typeface"));
				xml_skip(x);
			}
		} else if (AT("fillStyleLst") || AT("bgFillStyleLst")) {
			struct ground *to = AT("fillStyleLst") ? grounds : backs;

			for (n = 0; child(x); n++) {
				struct ground g = read_ground(x);

				if (n < 3)
					to[n] = g;
			}
		} else if (AT("lnStyleLst")) {
			for (n = 0; child(x); n++) {
				if (n < 3 && att(x, "w"))
					edges[n] = twips(att(x, "w"));
				xml_skip(x);
			}
		} else if (AT("effectStyleLst") || AT("extraClrSchemeLst") || AT("extLst")) {
			xml_skip(x);
		}
	}
	xml_close(x);
	rels_free(rels);
	rels = was;
}

/* ---------- how text looks ---------- */

struct lev {
	struct look l;
	struct par p;
	int lm, pm;			/* what is said: L_..., P_... */
	short before, after;		/* percent of a line; -1: not that way */
	uchar caps;			/* 1 no, 2 all big letters */
};
struct levs {
	struct lev v[NLEVELS];
};

static void over(struct lev *u, const struct lev *o)
{
	if (o->lm & L_FONT) u->l.font = o->l.font;
	if (o->lm & L_SIZE) u->l.size = o->l.size;
	if (o->lm & L_BOLD) u->l.bold = o->l.bold;
	if (o->lm & L_ITALIC) u->l.italic = o->l.italic;
	if (o->lm & L_UNDER) u->l.under = o->l.under;
	if (o->lm & L_STRIKE) u->l.strike = o->l.strike;
	if (o->lm & L_SCRIPT) u->l.script = o->l.script;
	if (o->lm & L_COLOUR) u->l.colour = o->l.colour;
	if (o->lm & L_BACK) u->l.back = o->l.back;
	if (o->lm & L_SPACE) u->l.space = o->l.space;
	if (o->pm & P_ALIGN) u->p.align = o->p.align;
	if (o->pm & P_LIST) {
		u->p.list = o->p.list;
		u->p.fmt = o->p.fmt;
		u->p.start = o->p.start;
	}
	if (o->pm & P_LEFT) u->p.left = o->p.left;
	if (o->pm & P_RIGHT) u->p.right = o->p.right;
	if (o->pm & P_FIRST) u->p.first = o->p.first;
	if (o->pm & P_LINE) u->p.line = o->p.line;
	if (o->pm & P_BEFORE) {
		u->p.before = o->p.before;
		u->before = o->before;
	}
	if (o->pm & P_AFTER) {
		u->p.after = o->p.after;
		u->after = o->after;
	}
	if (o->pm & P_TABS) {
		u->p.ntab = o->p.ntab;
		memcpy(u->p.tab, o->p.tab, sizeof(u->p.tab));
		memcpy(u->p.tabkind, o->p.tabkind, sizeof(u->p.tabkind));
	}
	if (o->caps)
		u->caps = o->caps;
	u->lm |= o->lm;
	u->pm |= o->pm;
}

static void over_all(struct levs *u, const struct levs *o)
{
	int i;

	for (i = 0; o && i < NLEVELS; i++)
		over(&u->v[i], &o->v[i]);
}

static const char *font_of(const char *v)
{
	if (*v != '+')
		return v;
	v = !strncmp(v, "+mj", 3) ? major : minor;
	return v && *v ? v : "Calibri";
}

static int link_of(struct xml *x);

static void read_look(struct xml *x, struct lev *o)
{
	const char *v;

	if ((v = att(x, "sz"))) {
		int n = num(v, 1800) / 50;

		o->l.size = n < 2 ? 2 : n > 800 ? 800 : n;
		o->lm |= L_SIZE;
	}
	if ((v = att(x, "b"))) {
		o->l.bold = on(v, 0);
		o->lm |= L_BOLD;
	}
	if ((v = att(x, "i"))) {
		o->l.italic = on(v, 0);
		o->lm |= L_ITALIC;
	}
	if ((v = att(x, "u"))) {
		o->l.under = !is(v, "none");
		o->lm |= L_UNDER;
	}
	if ((v = att(x, "strike"))) {
		o->l.strike = !is(v, "noStrike");
		o->lm |= L_STRIKE;
	}
	if ((v = att(x, "baseline"))) {
		int n = percent(v, 0);

		o->l.script = n > 0 ? 1 : n < 0 ? 2 : 0;
		o->lm |= L_SCRIPT;
	}
	if ((v = att(x, "spc"))) {
		o->l.space = space_ok(num(v, 0) / 5);
		o->lm |= L_SPACE;
	}
	if ((v = att(x, "cap")))
		o->caps = is(v, "all") ? 2 : 1;
	while (child(x)) {
		if (AT("ln")) {
			xml_skip(x);
		} else if (is_ground(x)) {
			struct ground g = read_ground(x);
			int c = g.kind == FL_PLAIN || g.kind == FL_BLEND ? rgb_now(&g.a, 0, NULL) : NO_COLOUR;

			if (c != NO_COLOUR) {
				o->l.colour = c;
				o->lm |= L_COLOUR;
			}
		} else if (AT("highlight")) {
			struct colour c = colour_in(x);

			o->l.back = rgb_now(&c, 0, NULL);
			o->lm |= L_BACK;
		} else if (AT("latin")) {
			if ((v = att(x, "typeface")) && *v) {
				o->l.font = font_id(font_of(v));
				o->lm |= L_FONT;
			}
			xml_skip(x);
		} else if (AT("hlinkClick")) {
			o->l.link = link_of(x);
			if (o->l.link) {
				o->lm |= L_LINK;
				if (!(o->lm & L_COLOUR)) {
					o->l.colour = theme[map[10]];
					o->lm |= L_COLOUR;
				}
				o->l.under = 1;
				o->lm |= L_UNDER;
			}
			xml_skip(x);
		} else {
			xml_skip(x);
		}
	}
}

/* a space: percent of a line, or points */
static int read_space(struct xml *x, short *part)
{
	int v = 0;

	*part = -1;
	while (child(x)) {
		if (AT("spcPct")) {
			*part = percent(att(x, "val"), 0) / 1000;
		} else if (AT("spcPts")) {
			v = num(att(x, "val"), 0) / 5;
		}
		xml_skip(x);
	}
	return v < 0 ? 0 : v > 30000 ? 30000 : v;
}

/* Wingdings has its signs at the places of letters */
static int bullet(const char *s, const char *font)
{
	const char *t = s;
	int c = s ? u8_get(&t, s + strlen(s)) : 0x2022;

	if (font && strstr(font, "ings")) {
		switch (c & 255) {
		case 0xA7: case 'n': case 'q': case 'v': case 'o':
			return 2;
		case 0xFC: case 0xFE:
			return 4;
		case 0xD8: case 0xE0: case 0xE8: case 0xC4: case 0xF0:
			return 5;
		}
		return 0;
	}
	return bullet_of(c);
}

static void read_par(struct xml *x, struct lev *o)
{
	const char *v;
	char font[40] = "";

	if ((v = att(x, "algn"))) {
		o->p.align = is(v, "ctr") ? A_CENTRE : is(v, "r") ? A_RIGHT : is(v, "just") ? A_JUSTIFY :
			A_LEFT;
		o->pm |= P_ALIGN;
	}
	if ((v = att(x, "marL"))) {
		o->p.left = twips(v) > 20000 ? 20000 : twips(v) < 0 ? 0 : twips(v);
		o->pm |= P_LEFT;
	}
	if ((v = att(x, "marR"))) {
		o->p.right = twips(v) > 20000 ? 20000 : twips(v) < 0 ? 0 : twips(v);
		o->pm |= P_RIGHT;
	}
	if ((v = att(x, "indent"))) {
		o->p.first = twips(v) > 20000 ? 20000 : twips(v) < -20000 ? -20000 : twips(v);
		o->pm |= P_FIRST;
	}
	while (child(x)) {
		if (AT("lnSpc")) {
			short part;
			int n = read_space(x, &part);

			o->p.line = part >= 0 ? part < 10 ? 10 : part > 1000 ? 1000 : part : -(n < 20 ? 20 : n);
			o->pm |= P_LINE;
		} else if (AT("spcBef")) {
			o->p.before = read_space(x, &o->before);
			o->pm |= P_BEFORE;
		} else if (AT("spcAft")) {
			o->p.after = read_space(x, &o->after);
			o->pm |= P_AFTER;
		} else if (AT("defRPr")) {
			read_look(x, o);
		} else if (AT("tabLst")) {
			o->p.ntab = 0;
			o->pm |= P_TABS;
			while (child(x)) {
				if (o->p.ntab < NTABS) {
					v = att(x, "algn");
					o->p.tabkind[o->p.ntab] = is(v, "ctr") ? 1 : is(v, "r") ? 2 :
						is(v, "dec") ? 3 : 0;
					o->p.tab[o->p.ntab++] = twips(att(x, "pos")) > 30000 ? 30000 :
						twips(att(x, "pos"));
				}
				xml_skip(x);
			}
		} else {
			if (AT("buFont")) {
				snprintf(font, sizeof(font), "%s", att(x, "typeface") ? att(x, "typeface") : "");
			} else if (AT("buNone")) {
				o->p.list = N_NONE;
				o->pm |= P_LIST;
			} else if (AT("buChar") || AT("buBlip")) {
				o->p.list = N_BULLET;
				o->p.fmt = bullet(att(x, "char"), font);
				o->pm |= P_LIST;
			} else if (AT("buAutoNum")) {
				v = att(x, "type");
				o->p.list = N_NUMBER;
				o->p.start = num(att(x, "startAt"), 0);
				o->p.fmt = !v ? 0 : number_of(!strncmp(v, "alphaLc", 7) ? "a" :
					!strncmp(v, "alphaUc", 7) ? "A" : !strncmp(v, "romanLc", 7) ? "i" :
					!strncmp(v, "romanUc", 7) ? "I" : "1",
					strstr(v, "Paren") ? ")" : strstr(v, "Plain") ? "" : ".", 1);
				o->pm |= P_LIST;
			}
			xml_skip(x);
		}
	}
}

/* a lstStyle, or one of a master's three */
static void read_levels(struct xml *x, struct levs *o)
{
	while (child(x)) {
		const char *n = nm(x);

		if (!strncmp(n, "lvl", 3) && n[3] >= '1' && n[3] <= '9') {
			read_par(x, &o->v[n[3] - '1']);
		} else if (!strcmp(n, "defPPr")) {
			struct lev a;
			int i;

			memset(&a, 0, sizeof(a));
			read_par(x, &a);
			for (i = 0; i < NLEVELS; i++)
				over(&o->v[i], &a);
		} else {
			xml_skip(x);
		}
	}
}

/* what holds where nothing is said */
static void levels_usual(struct levs *o)
{
	int i;

	memset(o, 0, sizeof(*o));
	for (i = 0; i < NLEVELS; i++) {
		struct lev *v = &o->v[i];

		v->l.font = font_id(font_of("+mn"));
		v->l.size = 36;
		v->l.colour = theme[map[1]];
		v->l.back = NO_COLOUR;
		v->p.line = 100;
		v->p.back = NO_COLOUR;
		v->before = v->after = -1;
	}
}

/* ---------- all that holds for a shape ---------- */

struct geom {
	char name[36];
	double m[8];
	int n;
	struct path *path;
};
struct props {
	uchar placed, grounded, bodied, fliph, flipv;
	int x, y, w, h, turn;			/* twips; 1/60000 degrees */
	struct geom g;
	struct ground fill;
	int given;				/* for it: the style's colour */
	struct edge edge;
	int egiven;
	uchar valign, wrap, fit, vert;		/* fit: 1 shrink, 2 grow */
	short in[4];
	struct levs t;
};

/* a holder on a master or on a layout */
struct ph {
	struct ph *next;
	char type[12];
	int idx;
	struct props p;
};

static void phs_free(struct ph **list)
{
	struct ph *p;

	while ((p = *list)) {
		*list = p->next;
		path_free(p->p.g.path);
		free(p);
	}
}

static void props_usual(struct props *p, const struct levs *t)
{
	memset(p, 0, sizeof(*p));
	p->edge.wide = -1;
	p->wrap = 1;
	p->in[0] = p->in[2] = 144;
	p->in[1] = p->in[3] = 72;
	p->fill.half = 100;
	if (t)
		p->t = *t;
}

static void read_xfrm(struct xml *x, struct props *p, int *inner)
{
	p->placed = 1;
	p->turn = num(att(x, "rot"), 0);
	p->fliph = on(att(x, "flipH"), 0);
	p->flipv = on(att(x, "flipV"), 0);
	while (child(x)) {
		if (AT("off")) {
			p->x = twips(att(x, "x"));
			p->y = twips(att(x, "y"));
		} else if (AT("ext")) {
			p->w = twips(att(x, "cx"));
			p->h = twips(att(x, "cy"));
		} else if (inner && AT("chOff")) {
			inner[0] = twips(att(x, "x"));
			inner[1] = twips(att(x, "y"));
		} else if (inner && AT("chExt")) {
			inner[2] = twips(att(x, "cx"));
			inner[3] = twips(att(x, "cy"));
		}
		xml_skip(x);
	}
}

/* the formulas of a free shape */
struct guide {
	char name[24];
	double v;
};
static struct guide *guides;
static int nguides, cguides;
static double guide_w, guide_h;

static double guide(const char *s)
{
	static const struct { const char *name; char base; double k; } known[] = {
		{ "w", 'w', 1 }, { "h", 'h', 1 }, { "r", 'w', 1 }, { "b", 'h', 1 }, { "l", 0, 0 },
		{ "t", 0, 0 }, { "hc", 'w', .5 }, { "vc", 'h', .5 }, { "ss", 's', 1 }, { "ls", 'l', 1 },
		{ "wd2", 'w', .5 }, { "wd3", 'w', 1. / 3 }, { "wd4", 'w', .25 }, { "wd5", 'w', .2 },
		{ "wd6", 'w', 1. / 6 }, { "wd8", 'w', .125 }, { "wd10", 'w', .1 }, { "hd2", 'h', .5 },
		{ "hd3", 'h', 1. / 3 }, { "hd4", 'h', .25 }, { "hd5", 'h', .2 }, { "hd6", 'h', 1. / 6 },
		{ "hd8", 'h', .125 }, { "ssd2", 's', .5 }, { "ssd4", 's', .25 }, { "ssd6", 's', 1. / 6 },
		{ "ssd8", 's', .125 }, { "ssd16", 's', .0625 }, { "ssd32", 's', .03125 },
		{ "cd2", 1, 10800000 }, { "cd4", 1, 5400000 }, { "cd8", 1, 2700000 },
		{ "3cd4", 1, 16200000 }, { "3cd8", 1, 8100000 }, { "5cd8", 1, 13500000 },
		{ "7cd8", 1, 18900000 },
	};
	double a = guide_w, b = guide_h;
	int i;
	char *e;
	double v;

	if (!s || !*s)
		return 0;
	v = strtod(s, &e);
	if (!*e)
		return v;
	for (i = nguides - 1; i >= 0; i--)
		if (!strcmp(guides[i].name, s))
			return guides[i].v;
	for (i = 0; i < (int)(sizeof(known) / sizeof(known[0])); i++)
		if (!strcmp(known[i].name, s))
			return known[i].k * (known[i].base == 'w' ? a : known[i].base == 'h' ? b :
					     known[i].base == 's' ? fmin(a, b) :
					     known[i].base == 'l' ? fmax(a, b) : 1);
	return 0;
}

static double formula(const char *s)
{
	char t[4][24];
	double v[3], q;
	int i, n = sscanf(s, "%23s %23s %23s %23s", t[0], t[1], t[2], t[3]);

	for (i = 0; i < 3; i++)
		v[i] = i + 1 < n ? guide(t[i + 1]) : 0;
	s = t[0];
	if (n < 1)
		return 0;
	if (is(s, "*/"))
		return v[2] != 0 ? v[0] * v[1] / v[2] : 0;
	if (is(s, "+-"))
		return v[0] + v[1] - v[2];
	if (is(s, "+/"))
		return v[2] != 0 ? (v[0] + v[1]) / v[2] : 0;
	if (is(s, "?:"))
		return v[0] > 0 ? v[1] : v[2];
	if (is(s, "abs"))
		return fabs(v[0]);
	if (is(s, "at2"))
		return atan2(v[1], v[0]) * 180 / M_PI * 60000;
	if (is(s, "max"))
		return fmax(v[0], v[1]);
	if (is(s, "min"))
		return fmin(v[0], v[1]);
	if (is(s, "mod"))
		return sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (is(s, "pin"))
		return v[1] < v[0] ? v[0] : v[1] > v[2] ? v[2] : v[1];
	if (is(s, "sqrt"))
		return v[0] > 0 ? sqrt(v[0]) : 0;
	q = v[1] / 60000 * M_PI / 180;
	if (is(s, "cos"))
		return v[0] * cos(q);
	if (is(s, "sin"))
		return v[0] * sin(q);
	if (is(s, "tan"))
		return v[0] * tan(q);
	q = atan2(v[2], v[1]);
	if (is(s, "cat2"))
		return v[0] * cos(q);
	if (is(s, "sat2"))
		return v[0] * sin(q);
	return v[0];				/* val */
}

static struct path *read_free(struct xml *x, const struct props *p)
{
	struct path *all = NULL;
	double a[8];
	int n;

	guide_w = p->w > 0 ? p->w * (double)EMU : 1;
	guide_h = p->h > 0 ? p->h * (double)EMU : 1;
	nguides = 0;
	while (child(x)) {
		if (AT("avLst") || AT("gdLst")) {
			while (child(x)) {
				const char *f = att(x, "fmla"), *m = att(x, "name");
				double v = f ? formula(f) : 0;

				if (m && nguides < 3000) {
					GROW(guides, nguides, cguides);
					snprintf(guides[nguides].name, sizeof(guides->name), "%s", m);
					guides[nguides++].v = v;
				}
				xml_skip(x);
			}
		} else if (AT("pathLst")) {
			while (child(x)) {
				struct path *q;
				const char *f = att(x, "fill");
				int i, filled = !is(f, "none");

				if (!AT("path")) {
					xml_skip(x);
					continue;
				}
				a[0] = num(att(x, "w"), 0);
				a[1] = num(att(x, "h"), 0);
				path_start(a[0] > 0 ? a[0] : guide_w, a[1] > 0 ? a[1] : guide_h);
				while (child(x)) {
					int kind = AT("moveTo") ? 'M' : AT("lnTo") ? 'L' :
						AT("cubicBezTo") ? 'C' : AT("quadBezTo") ? 'Q' : 0;

					if (AT("close")) {
						path_to('Z', a);
					} else if (AT("arcTo")) {
						a[0] = guide(att(x, "wR"));
						a[1] = guide(att(x, "hR"));
						a[2] = guide(att(x, "stAng"));
						a[3] = guide(att(x, "swAng"));
						path_to('A', a);
					} else if (kind) {
						memset(a, 0, sizeof(a));
						for (n = 0; child(x); n += 2) {
							if (n < 7) {
								a[n] = guide(att(x, "x"));
								a[n + 1] = guide(att(x, "y"));
							}
							xml_skip(x);
						}
						path_to(kind, a);
						continue;
					}
					xml_skip(x);
				}
				q = path_done();
				if (!q)
					continue;
				/* one that isn't closed is so when it has a ground */
				for (i = 0; i < q->n; i++)
					if (q->start[i])
						q->start[i] = !filled ? 1 : q->start[i] == 1 ? 5 : 2;
				if (!all) {
					all = q;
					continue;
				}
				for (i = 0; i < q->n; i++)
					path_add(all, q->x[i], q->y[i], q->start[i]);
				path_free(q);
			}
		} else {
			xml_skip(x);
		}
	}
	return all;
}

static void read_props(struct xml *x, struct props *p, int *inner)
{
	while (child(x)) {
		if (AT("xfrm")) {
			read_xfrm(x, p, inner);
		} else if (AT("prstGeom")) {
			struct geom *g = &p->g;

			path_free(g->path);
			g->path = NULL;
			g->n = 0;
			snprintf(g->name, sizeof(g->name), "%s", att(x, "prst") ? att(x, "prst") : "rect");
			while (child(x)) {		/* the avLst */
				while (child(x)) {
					const char *f = att(x, "fmla");

					if (f && g->n < 8 && !strncmp(f, "val ", 4))
						g->m[g->n++] = atof(f + 4);
					xml_skip(x);
				}
			}
		} else if (AT("custGeom")) {
			path_free(p->g.path);
			p->g.path = read_free(x, p);
			strcpy(p->g.name, "custom");
		} else if (is_ground(x)) {
			p->fill = read_ground(x);
			p->grounded = 1;
		} else if (AT("ln")) {
			read_edge(x, &p->edge);
		} else {
			if (AT("scene3d") || AT("sp3d"))
				lose("things in three dimensions");
			xml_skip(x);
		}
	}
}

static void read_body(struct xml *x, struct props *p)
{
	static const char *const n[4] = { "lIns", "tIns", "rIns", "bIns" };
	const char *v;
	int i;

	for (i = 0; i < 4; i++)
		if ((v = att(x, n[i])))
			p->in[i] = twips(v) > 20000 ? 20000 : twips(v) < 0 ? 0 : twips(v);
	if ((v = att(x, "anchor")))
		p->valign = is(v, "ctr") ? 1 : is(v, "b") ? 2 : 0;
	if ((v = att(x, "wrap")))
		p->wrap = !is(v, "none");
	if ((v = att(x, "vert")))
		p->vert = is(v, "vert270") ? 2 : is(v, "horz") ? 0 : 1;
	while (child(x)) {
		if (AT("normAutofit"))
			p->fit = 1;
		else if (AT("spAutoFit"))
			p->fit = 2;
		else if (AT("noAutofit"))
			p->fit = 0;
		xml_skip(x);
	}
}

/* the shape names a line and a ground of the theme, and a colour for each */
static void read_style(struct xml *x, struct props *p, struct lev *font)
{
	while (child(x)) {
		int ln = AT("lnRef"), fl = AT("fillRef"), ft = AT("fontRef");
		int i = num(att(x, "idx"), 0), major_one = is(att(x, "idx"), "major"), c;
		struct colour k = colour_in(x);

		c = rgb_now(&k, 0, NULL);
		if (fl) {
			p->given = c;
			if (!p->grounded && i > 0 && i < 4)
				p->fill = grounds[i - 1];
		} else if (ln) {
			p->egiven = c;
			if (i > 0 && i < 4) {
				if (!p->edge.said) {
					p->edge.has = 1;
					p->edge.c.rgb = GIVEN;
					p->edge.c.n = 0;
				}
				if (p->edge.wide < 0)
					p->edge.wide = edges[i - 1];
			}
		} else if (ft) {
			if (c != NO_COLOUR) {
				font->l.colour = c;
				font->lm |= L_COLOUR;
			}
			if (major_one) {
				font->l.font = font_id(font_of("+mj"));
				font->lm |= L_FONT;
			}
		}
	}
}

/* ---------- text ---------- */

static char **order;			/* the slides' parts, one after the other */
static int norder, corder;

/* what a hlinkClick opens, in links[] */
static int link_of(struct xml *x)
{
	const char *id = att(x, "r:id"), *a = att(x, "action");
	struct rel *r = id && *id ? rel_find(rels, id) : NULL;
	char t[24];
	int i;

	if (a && !strncmp(a, "ppaction://hlinkshowjump?jump=", 30)) {
		a += 30;
		return link_id(is(a, "nextslide") ? "#next" : is(a, "previousslide") ? "#previous" :
			       is(a, "firstslide") ? "#first" : is(a, "lastslide") ? "#last" : "#end");
	}
	if (!r)
		return 0;
	if (r->outside)
		return link_id(r->to);
	for (i = 0; i < norder; i++)
		if (!strcmp(order[i], r->to)) {
			snprintf(t, sizeof(t), "#page%d", i + 1);
			return link_id(t);
		}
	return 0;
}

static void put(struct para *p, const char *s, int n, const struct lev *v)
{
	int look = look_id(&v->l), i, a = p->n;

	para_add(p, s, n, look);
	if (v->caps == 2)
		for (i = a; i < p->n; i++)
			p->s[i] = upper(p->s[i]);
}

static void read_text_in(struct xml *x, struct buf *b)
{
	int k, d = 1;

	x->space = 1;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k == XML_TEXT)
			buf_add(b, x->text.s, x->text.n);
	}
	x->space = 0;
}

static void read_para(struct xml *x, const struct levs *t, struct story *to)
{
	struct lev own, v;
	struct para *p = NULL;
	int look;

	memset(&own, 0, sizeof(own));
	own.before = own.after = -1;
	v = t->v[0];
	while (child(x)) {
		if (AT("pPr")) {
			int n = num(att(x, "lvl"), 0);

			n = n < 0 ? 0 : n >= NLEVELS ? NLEVELS - 1 : n;
			v = t->v[n];
			v.p.level = n;
			read_par(x, &own);
			over(&v, &own);
			continue;
		}
		if (!p)
			p = para_new(0, 0);
		if (AT("r") || AT("br") || AT("fld")) {
			int br = AT("br");
			const char *kind = AT("fld") ? att(x, "type") : NULL;
			int number = is(kind, "slidenum"), date = kind && !strncmp(kind, "datetime", 8);
			struct lev run = v;
			struct buf b = { 0 };

			while (child(x)) {
				if (AT("rPr")) {
					struct lev o;

					memset(&o, 0, sizeof(o));
					read_look(x, &o);
					if (o.lm & L_LINK)
						run.l.link = o.l.link;
					over(&run, &o);
				} else if (AT("t")) {
					read_text_in(x, &b);
				} else {
					xml_skip(x);
				}
			}
			if (br) {
				put(p, "\n", 1, &run);
			} else if (number || (date && b.n)) {
				static const u16 one = OBJ;
				struct look l = run.l;

				l.obj = obj_new(number ? O_PAGE : O_DATE, NULL, 0, 0, number ? NULL : b.s);
				para_insert(p, p->n, &one, 1, look_id(&l));
			} else if (b.n) {
				put(p, b.s, b.n, &run);
			}
			buf_free(&b);
		} else if (AT("endParaRPr")) {
			struct lev o, run = v;

			memset(&o, 0, sizeof(o));
			read_look(x, &o);
			over(&run, &o);
			run.l.link = 0;
			if (!p->n)
				p->r[0].look = look_id(&run.l);
		} else {
			if (AT("m") || AT("oMathPara"))
				lose("formulas");
			xml_skip(x);
		}
	}
	if (!p)
		p = para_new(0, 0);
	look = p->r[0].look;
	if (!p->n && !look)
		p->r[0].look = look = look_id(&v.l);
	v.p.num = v.p.list != N_NONE;
	/* a line is a fifth higher than its letters */
	if (v.before >= 0)
		v.p.before = looks[look].size * 12 * v.before / 100;
	if (v.after >= 0)
		v.p.after = looks[look].size * 12 * v.after / 100;
	p->par = par_id(&v.p);
	story_add(to, p);
}

/* a txBody; t is what it is like before it says something */
static void read_words(struct xml *x, struct props *p, const struct lev *font, struct story *to)
{
	while (child(x)) {
		if (AT("bodyPr")) {
			read_body(x, p);
		} else if (AT("lstStyle")) {
			struct levs *o = xalloc(sizeof(*o));

			read_levels(x, o);
			over_all(&p->t, o);
			free(o);
		} else if (AT("p")) {
			if (font) {
				int i;

				for (i = 0; i < NLEVELS; i++)
					over(&p->t.v[i], font);
				font = NULL;
			}
			read_para(x, &p->t, to);
		} else {
			xml_skip(x);
		}
	}
}

/* ---------- groups ---------- */

/* how places in the group that is open come to be on the slide */
struct group {
	double m[6];
};
static struct group now = { { 1, 0, 0, 1, 0, 0 } };

static void times(double *m, const double *o)	/* o is done before m */
{
	double r[6];

	r[0] = m[0] * o[0] + m[2] * o[1];
	r[1] = m[1] * o[0] + m[3] * o[1];
	r[2] = m[0] * o[2] + m[2] * o[3];
	r[3] = m[1] * o[2] + m[3] * o[3];
	r[4] = m[0] * o[4] + m[2] * o[5] + m[4];
	r[5] = m[1] * o[4] + m[3] * o[5] + m[5];
	memcpy(m, r, sizeof(r));
}

/* turned, and flipped, around the middle of its box */
static void times_box(double *m, const struct props *p)
{
	double a = p->turn / 60000. * M_PI / 180, cx = p->x + p->w / 2., cy = p->y + p->h / 2.;
	double fh = p->fliph ? -1 : 1, fv = p->flipv ? -1 : 1;
	double r[6] = { cos(a) * fh, sin(a) * fh, -sin(a) * fv, cos(a) * fv, 0, 0 };

	r[4] = cx - r[0] * cx - r[2] * cy;
	r[5] = cy - r[1] * cx - r[3] * cy;
	times(m, r);
}

static int whole(double v)
{
	return v < -200000 ? -200000 : v > 200000 ? 200000 : (int)floor(v + .5);
}

static void put_place(struct shape *s, const struct props *p)
{
	struct props q = *p;
	double m[6], cx = p->x + p->w / 2., cy = p->y + p->h / 2., wide, high, mx, my;
	int turn;

	q.fliph = q.flipv = 0;
	memcpy(m, now.m, sizeof(m));
	times_box(m, &q);
	wide = fabs(p->w) * hypot(m[0], m[1]);
	high = fabs(p->h) * hypot(m[2], m[3]);
	mx = m[0] * cx + m[2] * cy + m[4];
	my = m[1] * cx + m[3] * cy + m[5];
	s->fliph = p->fliph;
	s->flipv = p->flipv;
	turn = whole(atan2(m[1], m[0]) * 180 / M_PI);
	if (m[0] * m[3] - m[1] * m[2] < 0) {	/* the group is flipped */
		if (turn > 90 || turn < -90) {
			turn += 180;
			s->fliph ^= 1;
		} else {
			s->flipv ^= 1;
		}
	}
	s->x = whole(mx - wide / 2);
	s->y = whole(my - high / 2);
	s->w = whole(wide);
	s->h = whole(high);
	s->turn = (turn % 360 + 360) % 360;
}

/* ---------- from all that to a shape ---------- */

static struct master *M;		/* one of them is what is read now */
static struct slide *S;

static void done(struct shape *s)
{
	if (s->kind == SH_LINE ? !s->w && !s->h : s->w <= 0 && s->h <= 0) {
		shape_free(s);
		return;
	}
	if (S)
		slide_add(S, s);
	else
		master_add(M, s);
}

static void dress(struct shape *s, const struct props *p)
{
	int c = 0, i;

	ground_now(&p->fill, p->given, &s->fill);
	if (p->edge.has) {
		s->line = rgb_now(&p->edge.c, p->egiven, &c);
		if (c > 95)
			s->line = NO_COLOUR;
	}
	s->wide = p->edge.wide < 0 ? 15 : p->edge.wide;
	s->dash = p->edge.dash;
	for (i = 0; i < 2; i++)
		s->arrow[i] = p->edge.arrow[i];
	s->valign = p->valign;
	s->shrink = p->fit == 1;
	s->grow = p->fit == 2;
	s->nowrap = !p->wrap;
	for (i = 0; i < 4; i++)
		s->in[i] = p->in[i];
}

static int is_line(const char *n)
{
	return is(n, "line") || is(n, "straightConnector1") || is(n, "lineInv");
}

/* the lines that go around corners, from the top left to the bottom right */
static struct path *connector(const struct geom *g)
{
	double a[8], v[3];
	int i, curved = !strncmp(g->name, "curved", 6);
	int n = atoi(g->name + strcspn(g->name, "2345")), k;

	for (i = 0; i < 3; i++)
		v[i] = (i < g->n ? g->m[i] : 50000) / 100000;
	path_start(1, 1);
	a[0] = a[1] = 0;
	path_to('M', a);
	if (curved && n == 2) {
		static const double c[6] = { .5, 0, 1, .5, 1, 1 };

		path_to('C', c);
		return path_done();
	}
	if (curved && n == 3) {
		double c[6] = { v[0] / 2, 0, v[0], .25, v[0], .5 };
		double d[6] = { v[0], .75, (1 + v[0]) / 2, 1, 1, 1 };

		path_to('C', c);
		path_to('C', d);
		return path_done();
	}
	/* corners by turns: across, down, across ... */
	for (k = 0; k < n - 1; k++) {
		if (k & 1)
			a[1] = k == n - 2 ? 1 : v[k];
		else
			a[0] = k == n - 2 ? 1 : v[k];
		path_to('L', a);
	}
	a[0] = a[1] = 1;
	path_to('L', a);
	return path_done();
}

/* what the numbers of a shape with this name make of its room for text */
static void outline(struct shape *s, struct props *p)
{
	const char *n = p->g.name;
	int adj = 0, geo;

	if (!*n || is(n, "rect"))
		return;
	if (p->g.path) {
		const struct path *q = p->g.path;
		int i;

		s->path = path_new();
		for (i = 0; i < q->n; i++)
			path_add(s->path, q->x[i], q->y[i], q->start[i] < 5 ? q->start[i] :
				 s->fill.kind == FL_NONE ? 1 : 2);
		s->geo = G_FREE;
		return;
	}
	if (strstr(n, "Connector") && strncmp(n, "flow", 4)) {
		s->path = connector(&p->g);
		s->geo = G_FREE;
		s->fill.kind = FL_NONE;
		return;
	}
	geo = geo_named(n, p->g.m, p->g.n, &adj);
	/* an arrow whose shaft isn't half as wide as it is */
	if (geo >= G_RIGHT && geo <= G_BOTH && p->g.n && (int)p->g.m[0] != 50000)
		geo = -1;
	if (geo < 0 || !geo_exact(n)) {
		s->path = path_preset(n, p->g.m, p->g.n, s->w, s->h);
		if (s->path) {
			static const char *const open[] = { "arc", "leftBracket", "rightBracket",
				"leftBrace", "rightBrace", "bracketPair", "bracePair" };
			int i;

			geo = G_FREE;
			for (i = 0; i < 7; i++)
				if (is(n, open[i]))
					s->fill.kind = FL_NONE;
		}
	}
	if (geo < 0) {
		geo = strstr(n, "Arrow") ? *n == 'l' ? G_LEFT : G_RIGHT : G_RECT;
		adj = geo_usual(geo);
	}
	s->geo = geo;
	s->adj = adj < 0 ? 0 : adj > 50000 && geo != G_CHEVRON && geo != G_SIGN ? 50000 : adj;
	if (geo == G_FREE && !strncmp(n, "round2Same", 10))
		return;
	/* text in the middle of these has less room */
	if (geo == G_FREE && (!strncmp(n, "star", 4) || is(n, "teardrop") || strstr(n, "Ellipse") ||
			      is(n, "smileyFace") || strstr(n, "gon"))) {
		s->in[0] += s->w / 7;
		s->in[2] += s->w / 7;
		s->in[1] += s->h / 7;
		s->in[3] += s->h / 7;
	}
}

static int no_text(const struct story *t)
{
	return !t->n || (t->n == 1 && !t->p[0]->n);
}

static int role_of(const char *t)
{
	return is(t, "title") || is(t, "ctrTitle") ? R_TITLE : is(t, "subTitle") ? R_SUB :
		is(t, "body") || is(t, "obj") || !*t ? R_BODY : is(t, "sldNum") ? R_NUMBER :
		is(t, "dt") ? R_DATE : is(t, "ftr") ? R_FOOT : R_NONE;
}

/* the text stands on its side: the box does so instead */
static void on_side(struct shape *s, int how)
{
	int i, w = s->w, h = s->h;
	short in[4];

	if (!how || no_text(&s->t) || s->geo != G_RECT)
		return;
	memcpy(in, s->in, sizeof(in));
	for (i = 0; i < 4; i++)
		s->in[i] = in[(i + (how == 1 ? 1 : 3)) & 3];
	s->x += (w - h) / 2;
	s->y += (h - w) / 2;
	s->w = h;
	s->h = w;
	s->turn = (s->turn + (how == 1 ? 90 : 270)) % 360;
	if (s->fill.kind == FL_BLEND)
		s->fill.angle = (s->fill.angle + (how == 1 ? 270 : 90)) % 360;
}

static struct shape *make(struct props *p, const char *name, int link, int role, struct story *t)
{
	struct shape *s = shape_new(is_line(p->g.name) ? SH_LINE : SH_BOX);

	put_place(s, p);
	dress(s, p);
	s->role = role;
	s->link = link;
	if (name && *name)
		s->name = xstrdup(name);
	if (s->kind == SH_LINE) {
		int x[2] = { s->x, s->x + s->w }, y[2] = { s->y, s->y + s->h }, i;

		if (is(p->g.name, "lineInv"))
			s->flipv ^= 1;
		if (s->fliph) { i = x[0]; x[0] = x[1]; x[1] = i; }
		if (s->flipv) { i = y[0]; y[0] = y[1]; y[1] = i; }
		for (i = 0; s->turn && i < 2; i++)
			turn_point(s->turn, s->x + s->w / 2, s->y + s->h / 2, &x[i], &y[i]);
		s->turn = 0;
		s->fliph = x[1] < x[0];
		s->flipv = y[1] < y[0];
		s->x = s->fliph ? x[1] : x[0];
		s->y = s->flipv ? y[1] : y[0];
		s->w = abs(x[1] - x[0]);
		s->h = abs(y[1] - y[0]);
		s->fill.kind = FL_NONE;
		if (!no_text(t))
			lose("text on lines");
		story_free(t);
		return s;
	}
	outline(s, p);
	s->t = *t;
	memset(t, 0, sizeof(*t));
	if (no_text(&s->t) && role == R_NONE)
		story_free(&s->t);
	else if (s->flipv) {		/* it turns the text around, but fliph doesn't */
		s->turn = (s->turn + 180) % 360;
		s->flipv = 0;
		s->fliph ^= 1;
	}
	on_side(s, p->vert);
	return s;
}

/* ---------- parts: masters, layouts ---------- */

struct mast {
	struct mast *next;
	char *part;
	int theme[12];			/* what the statics above are for it */
	uchar map[12];
	char *major, *minor;
	struct ground grounds[3], backs[3];
	int edges[3];
	struct levs *title, *body, *other;
	struct ph *phs;
	struct fill back;
	struct shape **s;		/* its own, which slides show */
	int n, cap;
	int deck;			/* in deck.m, or -1 */
	char *name;
	char *first;			/* its first layout: the one for a title */
};
static struct mast *masts, *mast;	/* mast: the one of what is read now */
struct lay {
	struct lay *next;
	char *part;
	struct mast *m;
	struct ph *phs;
	struct shape **s;
	int n, cap;
	uchar own, bare;		/* own: a master of its own */
	struct fill back;
	char *name, *type;
	int deck;
};
static struct lay *lays, *under;

enum { ON_SLIDE, ON_LAYOUT, ON_MASTER, ON_NOTES };
static int where;
static struct levs *texts;		/* the presentation's own */
static struct shape ***list;		/* shapes go here, on a layout or a master */
static int *nlist, *clist;

static int group_no;			/* of what is read now; 0: in none */

static void keep(struct shape *s)
{
	s->group = group_no;
	if (S) {
		done(s);
		return;
	}
	if (s->kind == SH_LINE ? !s->w && !s->h : s->w <= 0 && s->h <= 0) {
		shape_free(s);
		return;
	}
	if (*nlist >= *clist)
		*list = xrealloc(*list, (*clist = *clist ? *clist * 2 : 8) * sizeof(**list));
	(*list)[(*nlist)++] = s;
}

static struct ph *ph_find(struct ph *l, const char *type, int idx, int by_idx)
{
	int role = role_of(type);
	struct ph *p;

	if (by_idx)
		for (p = l; p; p = p->next)
			if (p->idx == idx && (role_of(p->type) == role || role == R_BODY || role == R_NONE))
				return p;
	for (p = l; p; p = p->next)
		if (is(p->type, type))
			return p;
	for (p = l; p; p = p->next)
		if (role_of(p->type) == role && role != R_NONE)
			return p;
	if (role == R_SUB || role == R_NONE)
		for (p = l; p; p = p->next)
			if (role_of(p->type) == R_BODY)
				return p;
	return NULL;
}

/* what holds for a holder before it says something itself */
static void inherit(struct props *p, const char *type, int idx)
{
	const struct ph *u = NULL;
	int role = role_of(type);

	if (where == ON_SLIDE && under)
		u = ph_find(under->phs, type, idx, role != R_TITLE);
	if (!u && where != ON_MASTER && mast)
		u = ph_find(mast->phs, type, idx, 0);
	if (u) {
		*p = u->p;
		if (p->g.path)
			p->g.path->refs++;
		return;
	}
	props_usual(p, !mast ? texts : role == R_TITLE ? mast->title :
		    role == R_BODY || role == R_SUB || role == R_NONE ? mast->body : mast->other);
	if (role == R_TITLE)
		p->valign = 1;
}

/* nvSpPr and its brothers */
struct who {
	char type[12];
	int idx, holder, hidden, link, film;
	char *name;
};

static void read_who(struct xml *x, struct who *w)
{
	const char *v;

	memset(w, 0, sizeof(*w));
	while (child(x)) {
		if (AT("cNvPr")) {
			w->name = (v = att(x, "name")) ? xstrdup(v) : NULL;
			w->hidden = on(att(x, "hidden"), 0);
			while (child(x)) {
				if (AT("hlinkClick"))
					w->link = link_of(x);
				xml_skip(x);
			}
		} else if (AT("nvPr")) {
			while (child(x)) {
				if (AT("ph")) {
					w->holder = 1;
					snprintf(w->type, sizeof(w->type), "%s", (v = att(x, "type")) ? v : "");
					w->idx = num(att(x, "idx"), 0);
				} else if (AT("videoFile") || AT("audioFile") || AT("wavAudioFile")) {
					w->film = 1;
				}
				xml_skip(x);
			}
		} else {
			xml_skip(x);
		}
	}
	if (w->film)
		lose("films and sounds");
}

static void read_sp(struct xml *x)
{
	struct who w = { "", 0, 0, 0, 0, 0, NULL };
	struct props *p = xalloc(sizeof(*p));
	struct lev font;
	struct story t = { 0 };
	int role, plain = 1;

	memset(&font, 0, sizeof(font));
	props_usual(p, mast ? mast->other : texts);
	while (child(x)) {
		if (!strncmp(nm(x), "nv", 2)) {
			free(w.name);
			read_who(x, &w);
			if (w.holder)
				inherit(p, w.type, w.idx);
		} else if (AT("spPr")) {
			read_props(x, p, NULL);
		} else if (AT("style")) {
			read_style(x, p, &font);
			plain = 0;
		} else if (AT("txBody")) {
			story_free(&t);
			read_words(x, p, plain ? NULL : &font, &t);
		} else if (AT("txXfrm")) {
			xml_skip(x);
		} else {
			xml_skip(x);
		}
	}
	role = w.holder ? role_of(w.type) : R_NONE;
	if (w.holder && where != ON_SLIDE) {
		struct ph *q = xalloc(sizeof(*q)), **e = where == ON_MASTER ? &mast->phs : &under->phs;

		strcpy(q->type, w.type);
		q->idx = w.idx;
		q->p = *p;
		while (*e)
			e = &(*e)->next;
		*e = q;
		p->g.path = NULL;
	} else if (!w.hidden && !(role == R_NONE && w.holder && no_text(&t))) {
		keep(make(p, w.name, w.link, role, &t));
	}
	story_free(&t);
	path_free(p->g.path);
	free(p);
	free(w.name);
}

static void read_pic(struct xml *x, const struct props *frame)
{
	struct who w = { "", 0, 0, 0, 0, 0, NULL };
	struct props *p = xalloc(sizeof(*p));
	struct pict *q = NULL;
	struct shape *s;
	int cut[4] = { 0 }, clear = 0, i;
	struct lev font;

	props_usual(p, NULL);
	while (child(x)) {
		if (!strncmp(nm(x), "nv", 2)) {
			free(w.name);
			read_who(x, &w);
			if (w.holder)
				inherit(p, w.type, w.idx);
			p->grounded = p->edge.has = 0;
			p->fill.kind = FL_NONE;
		} else if (AT("blipFill")) {
			while (child(x)) {
				if (AT("blip")) {
					q = read_blip(x, &clear);
					continue;
				}
				if (AT("srcRect")) {
					static const char *const n[4] = { "l", "t", "r", "b" };

					for (i = 0; i < 4; i++)
						cut[i] = percent(att(x, n[i]), 0) / 100;
				}
				xml_skip(x);
			}
		} else if (AT("spPr")) {
			read_props(x, p, NULL);
		} else if (AT("style")) {
			read_style(x, p, &font);
		} else {
			xml_skip(x);
		}
	}
	if (frame) {
		p->x = frame->x;
		p->y = frame->y;
		p->w = frame->w;
		p->h = frame->h;
		p->turn = frame->turn;
	}
	if (q && !w.hidden) {
		s = shape_new(SH_PICT);
		put_place(s, p);
		dress(s, p);
		s->pict = q;
		s->fill.clear = 0;
		for (i = 0; i < 4; i++)
			s->cut[i] = cut[i] < 0 ? 0 : cut[i] > 990 ? 990 : cut[i];
		for (i = 0; i < 2; i++)
			if (s->cut[i] + s->cut[i + 2] > 990)
				s->cut[i] = s->cut[i + 2] = 0;
		s->link = w.link;
		s->name = w.name && *w.name ? xstrdup(w.name) : NULL;
		s->geo = G_RECT;
		keep(s);
	}
	path_free(p->g.path);
	free(p);
	free(w.name);
}

/* ---------- tables ---------- */

struct tpart {
	uchar said, bold, bolded;
	int back, colour;		/* or NO_COLOUR */
	int line, between;		/* 1: there are some; -1: not said */
	int rgb;
};
enum { T_WHOLE, T_BAND1, T_BAND2, T_COL1, T_COL2, T_LASTC, T_FIRSTC, T_LASTR, T_FIRSTR, NTPART };
static const char *const tnames[NTPART] = {
	"wholeTbl", "band1H", "band2H", "band1V", "band2V", "lastCol", "firstCol", "lastRow",
	"firstRow"
};

/* the styles PowerPoint has itself needn't be in the file */
static void table_usual(const char *id, struct tpart *t)
{
	static const struct { const char *id; int accent; } medium[] = {
		{ "{5C22544A", 4 }, { "{073A0DAA", 0 }, { "{21E4AEA4", 5 }, { "{F5AB1C69", 6 },
		{ "{00A15C55", 7 }, { "{7DF18680", 8 }, { "{93296810", 9 },
	};
	struct colour c = { 0, 1, { { M_TINT, 40000 } } };
	int i, a = -1;

	for (i = 0; id && i < 7; i++)
		if (!strncmp(id, medium[i].id, 9))
			a = medium[i].accent;
	if (a < 0) {
		t[T_WHOLE].said = 1;
		t[T_WHOLE].line = t[T_WHOLE].between = !id || strncmp(id, "{2D5ABB26", 9);
		t[T_WHOLE].rgb = theme[map[1]];
		t[T_FIRSTR].said = t[T_FIRSTR].bold = t[T_FIRSTR].bolded = 1;
		return;
	}
	a = a ? theme[a] : theme[map[1]];
	for (i = 0; i < NTPART; i++)
		t[i].said = i != T_BAND2 && i != T_COL2;
	c.step[0].v = 20000;
	t[T_WHOLE].back = rgb_now((c.rgb = a, &c), 0, NULL);
	t[T_WHOLE].colour = theme[map[1]];
	t[T_WHOLE].line = t[T_WHOLE].between = 1;
	t[T_WHOLE].rgb = theme[map[0]];
	c.step[0].v = 40000;
	t[T_BAND1].back = t[T_COL1].back = rgb_now(&c, 0, NULL);
	for (i = T_LASTC; i < NTPART; i++) {
		t[i].back = a;
		t[i].colour = theme[map[0]];
		t[i].bold = t[i].bolded = 1;
	}
}

static void read_tstyle(const char *id, struct tpart *t)
{
	struct xml *x = id ? xml_open(z, "ppt/tableStyles.xml") : NULL;
	int k, i, in = -1, found = 0;

	for (i = 0; i < NTPART; i++)
		t[i] = (struct tpart){ 0, 0, 0, NO_COLOUR, NO_COLOUR, -1, -1, 0 };
	while (x && (k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (AT("tblStyle")) {
			if (found)
				break;
			if (!is(att(x, "styleId"), id))
				xml_skip(x);
			else
				found = 1;
			continue;
		}
		if (!found)
			continue;
		for (i = 0; i < NTPART; i++)
			if (AT(tnames[i])) {
				in = i;
				t[i].said = 1;
			}
		if (in < 0)
			continue;
		if (AT("tcTxStyle")) {
			const char *v = att(x, "b");

			t[in].bold = is(v, "on");
			t[in].bolded = v && !is(v, "def");
			while (child(x)) {
				if (strstr(x->name, "Clr")) {
					struct colour c = read_colour(x);

					t[in].colour = rgb_now(&c, 0, NULL);
				} else {
					xml_skip(x);
				}
			}
		} else if (AT("fill")) {
			while (child(x)) {
				struct ground g = read_ground(x);
				struct fill f;

				ground_now(&g, 0, &f);
				t[in].back = f.kind == FL_PLAIN || f.kind == FL_BLEND ? f.a : NO_COLOUR;
			}
		} else if (AT("fillRef")) {
			struct colour c = colour_in(x);

			t[in].back = rgb_now(&c, 0, NULL);
		} else if (AT("tcBdr")) {
			while (child(x)) {
				int v = AT("insideV"), h = AT("insideH");

				while (child(x)) {
					struct edge e;

					if (!AT("ln")) {
						if (AT("lnRef")) {
							struct colour c = colour_in(x);

							if (v || h) {
								t[in].line = t[in].line == 1 || h;
								t[in].between = t[in].between == 1 || v;
								t[in].rgb = rgb_now(&c, 0, NULL);
							}
							continue;
						}
						xml_skip(x);
						continue;
					}
					memset(&e, 0, sizeof(e));
					read_edge(x, &e);
					if (!v && !h)
						continue;
					if (h)
						t[in].line = e.has;
					else
						t[in].between = e.has;
					if (e.has)
						t[in].rgb = rgb_now(&e.c, 0, NULL);
				}
			}
		}
	}
	xml_close(x);
	if (!found)
		table_usual(id, t);
	for (i = 0; i < NTPART; i++)
		if (t[i].rgb < 0)
			t[i].rgb = 0;
}

static void read_table(struct xml *x, const struct props *frame, const struct who *w)
{
	struct tpart *t = xalloc(NTPART * sizeof(*t));
	int use[NTPART] = { 1 }, widths[60], n = 0, r = -1, c, i, k, lines = 0, none = 0, sides = 0;
	struct grid *g = NULL;
	struct shape *s;
	char *id = NULL;

	while (child(x)) {
		if (AT("tblPr")) {
			use[T_FIRSTR] = on(att(x, "firstRow"), 0);
			use[T_LASTR] = on(att(x, "lastRow"), 0);
			use[T_FIRSTC] = on(att(x, "firstCol"), 0);
			use[T_LASTC] = on(att(x, "lastCol"), 0);
			use[T_BAND1] = use[T_BAND2] = on(att(x, "bandRow"), 0);
			use[T_COL1] = use[T_COL2] = on(att(x, "bandCol"), 0);
			while (child(x)) {
				if (AT("tableStyleId")) {
					struct buf b = { 0 };

					read_text_in(x, &b);
					free(id);
					id = b.s ? xstrdup(b.s) : NULL;
					buf_free(&b);
				} else {
					xml_skip(x);
				}
			}
			read_tstyle(id, t);
			lines = id != NULL;
		} else if (AT("tblGrid")) {
			while (child(x)) {
				if (AT("gridCol") && n < 60)
					widths[n++] = twips(att(x, "w"));
				xml_skip(x);
			}
		} else if (AT("tr") && n && r < 500) {
			if (!g) {
				g = grid_new(1, n);
				g->rows = 0;
				g->line = NO_COLOUR;
				memcpy(g->width, widths, n * sizeof(int));
			}
			r = g->rows++;
			g->height = xrealloc(g->height, g->rows * sizeof(int));
			g->cell = xrealloc(g->cell, g->rows * n * sizeof(*g->cell));
			memset(g->cell + r * n, 0, n * sizeof(*g->cell));
			g->height[r] = twips(att(x, "h"));
			c = 0;
			while (child(x)) {
				struct gcell *q;
				struct props *p;
				struct lev font;
				int covered;

				if (!AT("tc") || c >= n) {
					xml_skip(x);
					continue;
				}
				q = &GCELL(g, r, c);
				q->back = NO_COLOUR;
				covered = on(att(x, "hMerge"), 0) || on(att(x, "vMerge"), 0);
				q->cs = covered ? 0 : num(att(x, "gridSpan"), 1) > 1 ?
					num(att(x, "gridSpan"), 1) > n - c ? n - c : num(att(x, "gridSpan"), 1) : 1;
				q->rs = covered ? 0 : num(att(x, "rowSpan"), 1) > 1 ?
					num(att(x, "rowSpan"), 1) > 200 ? 200 : num(att(x, "rowSpan"), 1) : 1;
				p = xalloc(sizeof(*p));
				props_usual(p, mast ? mast->other : texts);
				memset(&font, 0, sizeof(font));
				for (i = 0; i < NTPART; i++) {
					/* the last row isn't known yet: it is only lines then */
					int first = use[T_FIRSTR], here = i == T_WHOLE ||
						(i == T_BAND1 && r >= first && !((r - first) & 1)) ||
						(i == T_BAND2 && r >= first && ((r - first) & 1)) ||
						(i == T_COL1 && !((c - use[T_FIRSTC]) & 1)) ||
						(i == T_COL2 && ((c - use[T_FIRSTC]) & 1)) ||
						(i == T_FIRSTC && !c) || (i == T_LASTC && c == n - 1) ||
						(i == T_FIRSTR && !r);

					if (!use[i] || !here || !t[i].said)
						continue;
					if (t[i].back != NO_COLOUR)
						q->back = t[i].back;
					if (t[i].colour != NO_COLOUR) {
						font.l.colour = t[i].colour;
						font.lm |= L_COLOUR;
					}
					if (t[i].bolded) {
						font.l.bold = t[i].bold;
						font.lm |= L_BOLD;
					}
				}
				while (child(x)) {
					if (AT("txBody")) {
						struct story u = { 0 };

						read_words(x, p, &font, covered ? &u : &q->t);
						story_free(&u);
					} else if (AT("tcPr")) {
						const char *v = att(x, "anchor");

						q->valign = is(v, "ctr") ? 1 : is(v, "b") ? 2 : 0;
						while (child(x)) {
							if (is_ground(x)) {
								struct ground f = read_ground(x);
								struct fill o;

								ground_now(&f, 0, &o);
								q->back = o.kind == FL_PLAIN || o.kind == FL_BLEND ?
									o.a : NO_COLOUR;
							} else if (!strncmp(nm(x), "ln", 2) && nm(x)[3] == 0) {
								struct edge e;
								int side = nm(x)[2] == 'L' || nm(x)[2] == 'R';

								memset(&e, 0, sizeof(e));
								read_edge(x, &e);
								if (e.said && !e.has)
									none++;
								if (!e.has)
									continue;
								lines = 2;
								sides |= side;
								k = rgb_now(&e.c, 0, NULL);
								if (k != NO_COLOUR)
									g->line = k;
							} else {
								xml_skip(x);
							}
						}
					} else {
						xml_skip(x);
					}
				}
				if (!q->t.n)
					story_add(&q->t, para_new(par_id(&p->t.v[0].p), look_id(&p->t.v[0].l)));
				free(p);
				c++;
			}
		} else {
			xml_skip(x);
		}
	}
	if (g && lines == 1 && !none) {
		if (t[T_WHOLE].line == 1 || t[T_WHOLE].between == 1)
			g->line = t[T_WHOLE].rgb;
		g->rows_only = t[T_WHOLE].between != 1;
	} else if (g && lines == 2) {
		g->rows_only = !sides;
	}
	free(t);
	free(id);
	if (!g)
		return;
	for (r = 0; r < g->rows; r++)
		for (c = 0; c < n; c++) {
			struct gcell *q = &GCELL(g, r, c);
			int seen = 0, j;

			if (q->rs > g->rows - r)
				q->rs = g->rows - r;
			for (i = 0; i <= r && !seen && !q->cs; i++)
				for (j = 0; j <= c && !seen; j++) {
					const struct gcell *o = &GCELL(g, i, j);

					seen = o->cs && i + o->rs > r && j + o->cs > c;
				}
			if (!q->cs && !seen)
				q->cs = q->rs = 1;
			if (!q->t.n) {
				q->back = NO_COLOUR;
				story_add(&q->t, para_new(0, 0));
			}
		}
	s = shape_new(SH_TABLE);
	put_place(s, frame);
	for (k = i = 0; i < n; i++)
		k += g->width[i];
	for (i = 0; i < n && k < 100; i++)
		g->width[i] = s->w / n;
	for (r = s->h = 0; r < g->rows; r++)
		s->h += g->height[r];
	if (k >= 100)
		s->w = k;
	s->grid = g;
	s->fill.kind = FL_NONE;
	s->line = NO_COLOUR;
	s->name = w->name && *w->name ? xstrdup(w->name) : NULL;
	keep(s);
}

/* ---------- a row of shapes ---------- */

static void read_tree(struct xml *x);

/* SmartArt: PowerPoint keeps the shapes it was drawn with in another part */
static int read_smart(const char *data, const struct props *frame)
{
	struct rel *r = rel_find(rels, data), *q, *was = rels;
	struct xml *x = r ? xml_open(z, r->to) : NULL;
	char *id = NULL;
	struct group old = now;
	double m[6] = { 1, 0, 0, 1, frame->x, frame->y };
	int k, found = 0;

	while (x && (k = xml_next(x)) != XML_END)
		if (k == XML_OPEN && AT("dataModelExt") && att(x, "relId")) {
			id = xstrdup(att(x, "relId"));
			break;
		}
	xml_close(x);
	q = id ? rel_find(rels, id) : NULL;
	free(id);
	x = q ? xml_open(z, q->to) : NULL;
	if (!x)
		return 0;
	rels = rels_read(z, q->to);
	times(now.m, m);
	while ((k = xml_next(x)) != XML_END)
		if (k == XML_OPEN && AT("spTree")) {
			read_tree(x);
			found = 1;
		}
	now = old;
	xml_close(x);
	rels_free(rels);
	rels = was;
	return found;
}

/* ---------- charts ---------- */

static struct buf ct;			/* a word of it */

/* a day, counted from the end of 1899 */
static const char *date_text(int day)
{
	static char t[40];
	time_t s = (time_t)(day - 25569) * 86400;
	struct tm *m = gmtime(&s);

	if (m)
		snprintf(t, sizeof(t), "%d/%d/%02d", m->tm_mon + 1, m->tm_mday, m->tm_year % 100);
	return m ? t : "";
}

/* the points of a series: names or numbers. x is at what holds them */
static void read_points(struct xml *x, struct plot *p, int s, int kind)
{
	int d = 1, k, at = -1, level = 0, dates = 0;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (AT("formatCode")) {
			ct.n = 0;
			read_text_in(x, &ct);
			buf_add(&ct, "", 1);
			if (kind == 1 && strchr(ct.s, '%'))
				p->percent = 1;
			dates = kind == 2 && strstr(ct.s, "yy");
			continue;
		}
		if (AT("v")) {
			ct.n = 0;
			read_text_in(x, &ct);
			buf_add(&ct, "", 1);
			if (at < 0 || level > 1)
				continue;
			if (kind == 0) {
				if (!p->name[s])
					p->name[s] = xstrdup(ct.s);
				continue;
			}
			plot_bigger(p, 0, at + 1);
			if (at >= p->np)
				continue;
			if (kind == 1 || kind == 3)
				(kind == 1 ? p->v : p->x)[s * p->np + at] = *ct.s == '#' ? NAN : atof(ct.s);
			else if (!p->cat[at])
				p->cat[at] = xstrdup(dates ? date_text(atoi(ct.s)) : ct.s);
			continue;
		}
		level += AT("lvl");
		if (AT("pt"))
			at = num(att(x, "idx"), -1);
		else if (AT("ptCount") && kind)
			plot_bigger(p, 0, num(att(x, "val"), 0));
		d++;
	}
}

/* the ground of what it is at, or its line; bare: it has no line */
static int read_paint(struct xml *x, int *bare)
{
	int rgb = NO_COLOUR, line = NO_COLOUR;

	while (child(x)) {
		if (is_ground(x)) {
			struct ground g = read_ground(x);

			if (g.kind == FL_PLAIN || g.kind == FL_BLEND)
				rgb = rgb_now(&g.a, 0, NULL);
		} else if (AT("ln")) {
			struct edge e;

			memset(&e, 0, sizeof(e));
			read_edge(x, &e);
			if (e.has)
				line = rgb_now(&e.c, 0, NULL);
			else if (e.said && bare)
				*bare = 1;
		} else {
			xml_skip(x);
		}
	}
	return rgb != NO_COLOUR ? rgb : line;
}

static void read_labels(struct xml *x, struct plot *p)
{
	while (child(x)) {
		if (on(att(x, "val"), 1)) {
			if (AT("showVal"))
				p->numbers = 1;
			else if (AT("showPercent"))
				p->numbers = 2;
		}
		xml_skip(x);
	}
}

static void read_series(struct xml *x, struct plot *p, int s)
{
	int i;

	plot_bigger(p, s + 1, 0);
	if (s >= p->ns) {
		xml_skip(x);
		return;
	}
	while (child(x)) {
		if (AT("tx")) {
			read_points(x, p, s, 0);
			/* without the points around it */
			if (!p->name[s] && ct.n > 1)
				p->name[s] = xstrdup(ct.s);
		} else if (AT("val") || AT("yVal")) {
			read_points(x, p, s, 1);
		} else if (AT("cat")) {
			read_points(x, p, s, 2);
		} else if (AT("xVal")) {
			read_points(x, p, s, 3);
		} else if (AT("spPr")) {
			int bare = 0, rgb = read_paint(x, &bare);

			if (bare)
				p->joined = 0;

			for (i = p->by_point ? 0 : s; rgb != NO_COLOUR && !(p->kind == PL_PIE) &&
			     i < (p->by_point ? p->np : s + 1); i++)
				p->rgb[i] = rgb;
		} else if (AT("dPt")) {
			int at = -1;

			while (child(x)) {
				if (AT("idx"))
					at = num(att(x, "val"), -1);
				if (AT("spPr") && !s && p->kind != PL_XY && at >= 0) {
					plot_bigger(p, 0, at + 1);
					for (i = 1; !p->by_point && i < p->np; i++)
						p->rgb[i] = p->rgb[0];
					p->by_point = 1;
					if (at < p->np) {
						p->rgb[at] = read_paint(x, NULL);
						continue;
					}
				}
				xml_skip(x);
			}
		} else if (AT("marker")) {
			while (child(x)) {
				if (AT("symbol") && !is(att(x, "val"), "none"))
					p->dots = 1;
				xml_skip(x);
			}
		} else if (AT("dLbls")) {
			read_labels(x, p);
		} else {
			xml_skip(x);
		}
	}
}

/* how the letters look, somewhere in it */
static void read_letters(struct xml *x, struct plot *p)
{
	while (child(x)) {
		if (AT("defRPr")) {
			if (att(x, "sz"))
				p->size = num(att(x, "sz"), 0) / 50;
			while (child(x)) {
				if (AT("solidFill")) {
					struct colour c = colour_in(x);

					p->text = rgb_now(&c, 0, NULL);
				} else {
					xml_skip(x);
				}
			}
		} else if (AT("title") || AT("spPr") || AT("t")) {
			xml_skip(x);
		} else {
			read_letters(x, p);
		}
	}
}

static void read_plot(struct xml *x, struct plot *p)
{
	int s = 0, first = 1, n;

	while (child(x)) {
		n = (int)strlen(nm(x));
		if (n < 6 || strcmp(nm(x) + n - 5, "Chart")) {
			if (AT("catAx") || AT("valAx") || AT("dateAx"))
				read_letters(x, p);
			else
				xml_skip(x);
			continue;
		}
		if (first)
			p->kind = !strncmp(nm(x), "bar", 3) ? PL_COLUMN : !strncmp(nm(x), "area", 4) ? PL_AREA :
				!strncmp(nm(x), "pie", 3) || AT("ofPieChart") || AT("doughnutChart") ? PL_PIE :
				AT("scatterChart") || AT("bubbleChart") ? PL_XY : PL_LINE;
		if (AT("doughnutChart"))
			p->hollow = 1;
		p->by_point |= p->kind == PL_PIE;
		while (child(x)) {
			if (AT("barDir")) {
				if (first && is(att(x, "val"), "bar"))
					p->kind = PL_BAR;
			} else if (AT("grouping")) {
				p->stacked = is(att(x, "val"), "stacked") ? 1 :
					is(att(x, "val"), "percentStacked") ? 2 : 0;
			} else if (AT("scatterStyle")) {
				p->joined = !is(att(x, "val"), "marker");
			} else if (AT("ser")) {
				read_series(x, p, s++);
				continue;
			} else if (AT("dLbls")) {
				read_labels(x, p);
				continue;
			} else if (AT("marker") && on(att(x, "val"), 1)) {
				p->dots = 1;
			}
			xml_skip(x);
		}
		first = 0;
	}
}

/* it becomes shapes: from the numbers PowerPoint keeps beside the sheet */
static int read_chart(const char *id, const struct props *frame)
{
	struct rel *r = rel_find(rels, id);
	struct xml *x = r ? xml_open(z, r->to) : NULL;
	struct plot *p;
	struct shape *at;
	int k, was = group_no, title = 0, ok;

	if (!x)
		return 0;
	p = plot_new(PL_COLUMN, 0, 0);
	p->legend = 0;
	p->text = theme[map[1]];
	p->font = font_id(font_of("+mn"));
	while ((k = xml_next(x)) != XML_END && !(k == XML_OPEN && AT("chart")))
		;
	while (k != XML_END && child(x)) {
		if (AT("title")) {
			int d = 1;

			title = 1;
			ct.n = 0;
			while (d > 0 && (k = xml_next(x)) != XML_END) {
				d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
				if (k == XML_OPEN && (AT("t") || AT("v"))) {
					read_text_in(x, &ct);
					d--;
				}
			}
			buf_add(&ct, "", 1);
			if (*ct.s)
				p->title = xstrdup(ct.s);
		} else if (AT("plotArea")) {
			read_plot(x, p);
		} else {
			if (AT("legend"))
				p->legend = 1;
			xml_skip(x);
		}
	}
	while (child(x)) {
		if (AT("txPr"))
			read_letters(x, p);
		else
			xml_skip(x);
	}
	xml_close(x);
	if (title && !p->title && p->ns == 1 && p->name[0])
		p->title = xstrdup(p->name[0]);
	for (k = 0; k < (p->by_point ? p->np : p->ns); k++)
		if (p->rgb[k] == NO_COLOUR)
			p->rgb[k] = theme[4 + (p->kind == PL_PIE || !p->by_point ? k % 6 : 0)];
	at = shape_new(SH_BOX);
	put_place(at, frame);
	if (!group_no)
		group_no = new_id();
	ok = p->ns > 0 && p->np > 0;
	plot_shapes(p, at->x, at->y, at->w, at->h, keep);
	group_no = was;
	shape_free(at);
	plot_free(p);
	return ok;
}

static void read_frame(struct xml *x)
{
	struct who w = { "", 0, 0, 0, 0, 0, NULL };
	struct props *p = xalloc(sizeof(*p));

	props_usual(p, NULL);
	while (child(x)) {
		if (!strncmp(nm(x), "nv", 2)) {
			free(w.name);
			read_who(x, &w);
			if (w.holder)
				inherit(p, w.type, w.idx);
		} else if (AT("xfrm")) {
			read_xfrm(x, p, NULL);
		} else if (AT("graphic")) {
			while (child(x)) {
				if (!AT("graphicData")) {
					xml_skip(x);
					continue;
				}
				while (child(x)) {
					if (AT("tbl")) {
						read_table(x, p, &w);
					} else if (AT("relIds")) {
						const char *v = att(x, "r:dm");

						if (!v || !read_smart(v, p))
							lose("SmartArt");
						xml_skip(x);
					} else if (AT("chart")) {
						const char *v = att(x, "r:id");

						if (v && read_chart(v, p))
							lose("the numbers of charts, which are drawings now");
						else
							lose("charts of a kind that can't be shown");
						xml_skip(x);
					} else {
						int d = 1, k, seen = 0;

						/* a thing of another program has its picture inside */
						while (d > 0 && (k = xml_next(x)) != XML_END) {
							d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
							if (k == XML_OPEN && AT("pic")) {
								read_pic(x, p);
								d--;
								seen = 1;
							}
						}
						lose(seen ? "things from other programs, which are only pictures now" :
						     "things from other programs");
					}
				}
			}
		} else {
			xml_skip(x);
		}
	}
	path_free(p->g.path);
	free(p);
	free(w.name);
}

static void read_group(struct xml *x)
{
	struct group old = now;
	struct ground was = group_ground;
	struct who w = { "", 0, 0, 0, 0, 0, NULL };
	int in[4] = { 0 }, group = group_no;
	struct props *p = xalloc(sizeof(*p));

	if (!group)
		group_no = new_id();
	props_usual(p, NULL);
	while (child(x)) {
		if (AT("nvGrpSpPr")) {
			free(w.name);
			read_who(x, &w);
		} else if (AT("grpSpPr")) {
			read_props(x, p, in);
			if (p->grounded)
				group_ground = p->fill;
			if (p->placed) {
				double m[6] = { 1, 0, 0, 1, p->x, p->y };

				times_box(now.m, p);
				m[0] = in[2] > 0 ? (double)p->w / in[2] : 1;
				m[3] = in[3] > 0 ? (double)p->h / in[3] : 1;
				m[4] -= in[0] * m[0];
				m[5] -= in[1] * m[3];
				times(now.m, m);
			}
			/* the rest of it are shapes */
			if (!w.hidden)
				read_tree(x);
			else
				while (child(x))
					xml_skip(x);
			break;
		} else {
			xml_skip(x);
		}
	}
	now = old;
	group_no = group;
	group_ground = was;
	path_free(p->g.path);
	free(p);
	free(w.name);
}

/* up to the end of what is open */
static void read_tree(struct xml *x)
{
	while (child(x)) {
		if (AT("sp") || AT("cxnSp")) {
			read_sp(x);
		} else if (AT("pic")) {
			read_pic(x, NULL);
		} else if (AT("graphicFrame")) {
			read_frame(x);
		} else if (AT("grpSp")) {
			read_group(x);
		} else if (AT("AlternateContent")) {
			while (child(x)) {
				if (AT("Fallback"))
					read_tree(x);
				else
					xml_skip(x);
			}
		} else {
			xml_skip(x);
		}
	}
}

/* ---------- grounds of slides ---------- */

static void read_back(struct xml *x, struct fill *f)
{
	while (child(x)) {
		if (AT("bgPr")) {
			while (child(x)) {
				if (is_ground(x)) {
					struct ground g = read_ground(x);

					ground_now(&g, 0, f);
				} else {
					xml_skip(x);
				}
			}
		} else if (AT("bgRef")) {
			int i = num(att(x, "idx"), 0);
			struct colour c = colour_in(x);
			const struct ground *g = i > 1000 && i < 1004 ? &backs[i - 1001] :
				i > 0 && i < 4 ? &grounds[i - 1] : NULL;

			if (g)
				ground_now(g, rgb_now(&c, 0, NULL), f);
		} else {
			xml_skip(x);
		}
	}
	if (f->kind == FL_NONE) {
		f->kind = FL_PLAIN;
		f->a = theme[map[0]];
	}
	f->clear = 0;
}

/* a cSld: its ground and its shapes */
static void read_sheet(struct xml *x, struct fill *back)
{
	while (child(x)) {
		if (AT("bg"))
			read_back(x, back);
		else if (AT("spTree"))
			read_tree(x);
		else
			xml_skip(x);
	}
}

/* 1: these are other colours than the ones it was read with */
static int read_map(struct xml *x)
{
	uchar was[12];
	int i, k;
	const char *v;

	memcpy(was, map, sizeof(was));
	for (i = 0; i < 12; i++)
		if ((v = att(x, map_names[i])))
			for (k = 0; k < 12; k++)
				if (is(v, theme_names[k]))
					map[i] = k;
	return memcmp(was, map, sizeof(was)) != 0;
}

static void shapes_drop(struct shape **s, int *n)
{
	while (*n > 0)
		shape_free(s[--*n]);
}

/* the theme's things that hold for what is read now */
static void theme_of(struct mast *m)
{
	mast = m;
	memcpy(theme, m->theme, sizeof(theme));
	memcpy(map, m->map, sizeof(map));
	memcpy(grounds, m->grounds, sizeof(grounds));
	memcpy(backs, m->backs, sizeof(backs));
	memcpy(edges, m->edges, sizeof(edges));
	free(major);
	free(minor);
	major = m->major ? xstrdup(m->major) : NULL;
	minor = m->minor ? xstrdup(m->minor) : NULL;
}

static struct levs *levels_make(const struct levs *a, const struct levs *b)
{
	struct levs *o = xalloc(sizeof(*o));

	levels_usual(o);
	over_all(o, a);
	over_all(o, b);
	return o;
}

static struct lay *lay_get(const char *part);

static struct mast *mast_get(const char *part)
{
	struct mast *m;
	struct rel *was = rels, *r;
	struct xml *x;
	struct levs *said[3] = { NULL };
	struct lay *old_lay = under;
	int k, i, again;

	for (m = masts; m; m = m->next)
		if (!strcmp(m->part, part)) {
			theme_of(m);
			return m;
		}
	m = xalloc(sizeof(*m));
	m->part = xstrdup(part);
	m->deck = -1;
	rels = rels_read(z, part);
	r = rel_type(rels, "theme");
	read_theme(r ? r->to : NULL);
	m->name = xstrdup(*theme_name ? theme_name : "Master");
	memcpy(map, usual_map, sizeof(map));
	/* What the letters and shapes are like is said before the shapes are, but
	 * stands behind them in the file: so it is read twice. */
	mast = m;
	S = NULL;
	where = ON_MASTER;
	under = NULL;
	for (i = 0; i < 3; i++)
		said[i] = xalloc(sizeof(struct levs));
	for (again = 0; again < 2; again++) {
		x = xml_open(z, part);
		while (x && (k = xml_next(x)) != XML_END) {
			if (k != XML_OPEN || AT("sldMaster"))
				continue;
			if (!again && AT("clrMap")) {
				read_map(x);
				xml_skip(x);
			} else if (!again && AT("txStyles")) {
				while (child(x))
					read_levels(x, said[AT("titleStyle") ? 0 : AT("bodyStyle") ? 1 : 2]);
			} else if (!again && AT("sldLayoutIdLst")) {
				while (child(x)) {
					r = rel_find(rels, att(x, "r:id"));
					if (!m->first && r)
						m->first = xstrdup(r->to);
					xml_skip(x);
				}
			} else if (again && AT("cSld")) {
				list = &m->s;
				nlist = &m->n;
				clist = &m->cap;
				read_sheet(x, &m->back);
			} else {
				xml_skip(x);
			}
		}
		xml_close(x);
		if (!again) {
			m->title = levels_make(texts, said[0]);
			m->body = levels_make(texts, said[1]);
			m->other = levels_make(said[2], texts);
		}
	}
	for (i = 0; i < 3; i++)
		free(said[i]);
	if (m->back.kind == FL_NONE) {
		m->back.kind = FL_PLAIN;
		m->back.a = theme[map[0]];
	}
	memcpy(m->theme, theme, sizeof(theme));
	memcpy(m->map, map, sizeof(map));
	memcpy(m->grounds, grounds, sizeof(grounds));
	memcpy(m->backs, backs, sizeof(backs));
	memcpy(m->edges, edges, sizeof(edges));
	m->major = major ? xstrdup(major) : NULL;
	m->minor = minor ? xstrdup(minor) : NULL;
	m->next = masts;
	masts = m;
	rels_free(rels);
	rels = was;
	under = old_lay;
	theme_of(m);
	return m;
}

static struct lay *lay_get(const char *part)
{
	struct lay *l;
	struct rel *was = rels, *r;
	struct xml *x;
	int k, again = 0;

	for (l = lays; l; l = l->next)
		if (!strcmp(l->part, part)) {
			theme_of(l->m);
			under = l;
			return l;
		}
	l = xalloc(sizeof(*l));
	l->part = xstrdup(part);
	l->deck = -1;
	l->next = lays;
	lays = l;
	rels = rels_read(z, part);
	r = rel_type(rels, "slideMaster");
	l->m = mast_get(r ? r->to : "");
	under = l;
	S = NULL;
	where = ON_LAYOUT;
	list = &l->s;
	nlist = &l->n;
	clist = &l->cap;
	do {
		x = xml_open(z, part);
		while (x && (k = xml_next(x)) != XML_END) {
			if (k != XML_OPEN)
				continue;
			if (AT("sldLayout")) {
				free(l->type);
				l->type = xstrdup(att(x, "type") ? att(x, "type") : "");
				l->bare = !on(att(x, "showMasterSp"), 1);
			} else if (AT("cSld")) {
				free(l->name);
				l->name = xstrdup(att(x, "name") ? att(x, "name") : "");
				read_sheet(x, &l->back);
			} else if (AT("overrideClrMapping") && !again && read_map(x)) {
				shapes_drop(l->s, &l->n);	/* all once more, in other colours */
				phs_free(&l->phs);
				again = 2;
			} else if (!AT("clrMapOvr") && !AT("masterClrMapping")) {
				xml_skip(x);
			}
		}
		xml_close(x);
	} while (again-- > 1);
	l->own = l->n || l->back.kind != FL_NONE || (l->bare && l->m->n) ||
		memcmp(map, l->m->map, sizeof(map));
	rels_free(rels);
	rels = was;
	theme_of(l->m);
	return l;
}

/* a holder's place and letters, for new slides */
static void hold(struct holder *h, const struct ph *p, int title)
{
	int i;

	if (!p)
		return;
	if (p->p.w > 0 && p->p.h > 0) {
		h->x = p->p.x;
		h->y = p->p.y;
		h->w = p->p.w;
		h->h = p->p.h;
	}
	h->valign = p->p.valign;
	for (i = 0; i < 5; i++) {
		struct lev v = p->p.t.v[i];

		if (v.before >= 0)
			v.p.before = v.l.size * 12 * v.before / 100;
		if (v.after >= 0)
			v.p.after = v.l.size * 12 * v.after / 100;
		v.p.level = i;
		v.p.num = v.p.list != N_NONE;
		h->v[i].l = v.l;
		h->v[i].p = v.p;
		if (title)
			break;
	}
}

static int master_make(struct mast *m, struct lay *l)
{
	struct master *o = master_usual(l && *l->name ? l->name : m->name);
	struct ph *from[3] = { l ? l->phs : NULL, m->phs, NULL }, *p, *big = NULL;
	int i, k, role;
	static const char *const types[4] = { "title", "body", "ctrTitle", "subTitle" };
	struct holder *to[4] = { &o->title, &o->body, &o->big, &o->sub };

	if (m->first) {
		const struct lay *t = lay_get(m->first);

		big = is(t->type, "title") ? t->phs : NULL;
	}
	for (i = 0; i < 4; i++) {
		role = role_of(types[i]);
		from[2] = NULL;
		for (k = 0; k < 2; k++) {
			for (p = k ? i > 1 ? big : m->phs : from[0]; p; p = p->next)
				if (is(p->type, types[i]) || (i < 2 && role_of(p->type) == role &&
							      !is(p->type, types[i + 2])))
					break;
			if (p) {
				hold(to[i], p, !(i & 1));
				break;
			}
		}
	}
	for (i = 0; i < 6; i++)
		o->accent[i] = m->theme[4 + i];
	o->text = m->other->v[0].l.colour;
	o->back = l && l->back.kind != FL_NONE ? l->back : m->back;
	if (!l || !l->bare)
		for (i = 0; i < m->n; i++) {
			struct shape *s = shape_copy(m->s[i]);

			s->id = new_id();
			master_add(o, s);
		}
	for (i = 0; l && i < l->n; i++) {
		struct shape *s = shape_copy(l->s[i]);

		s->id = new_id();
		master_add(o, s);
	}
	return deck_add_master(o);
}

/* ---------- slides ---------- */

static char *read_notes(const char *part)
{
	struct xml *x = xml_open(z, part);
	struct buf b = { 0 };
	int k, body = 0, in = 0;

	while (x && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE && AT("p") && in)
			buf_add(&b, "\n", 1);
		if (k == XML_CLOSE && AT("txBody"))
			in = 0;
		if (k != XML_OPEN)
			continue;
		if (AT("sp"))
			body = 0;
		else if (AT("ph"))
			body = is(att(x, "type"), "body");
		else if (AT("txBody"))
			in = body;
		else if (AT("t") && in)
			read_text_in(x, &b);
		else if (AT("br") && in)
			buf_add(&b, "\n", 1);
	}
	xml_close(x);
	while (b.n && (b.s[b.n - 1] == '\n' || b.s[b.n - 1] == ' '))
		b.s[--b.n] = 0;
	if (!b.n)
		buf_free(&b);
	return b.s;
}

static void read_slide(const char *part)
{
	struct slide *s = slide_new(0);
	struct rel *r;
	struct xml *x;
	struct lay *l;
	int k, i, again = 0;

	rels = rels_read(z, part);
	r = rel_type(rels, "slideLayout");
	l = r ? lay_get(r->to) : NULL;
	if (l) {
		int *d = l->own ? &l->deck : &l->m->deck;

		if (*d < 0)
			*d = master_make(l->m, l->own ? l : NULL);
		s->master = *d;
	} else if (!deck.nm) {
		deck_add_master(master_usual("Default"));
	}
	do {
		S = s;
		where = ON_SLIDE;
		under = l;
		x = xml_open(z, part);
		while (x && (k = xml_next(x)) != XML_END) {
			if (k != XML_OPEN)
				continue;
			if (AT("sld")) {
				s->hidden = !on(att(x, "show"), 1);
				s->bare = !on(att(x, "showMasterSp"), 1);
			} else if (AT("cSld")) {
				const char *v = att(x, "name");
				struct fill f;

				memset(&f, 0, sizeof(f));
				free(s->name);
				s->name = v && *v ? xstrdup(v) : NULL;
				read_sheet(x, &f);
				if (f.kind != FL_NONE)
					s->back = f;
			} else if (AT("overrideClrMapping") && !again && read_map(x)) {
				shapes_drop(s->s, &s->n);
				s->back.kind = FL_AS_MASTER;
				again = 2;
			} else if (AT("clrMapOvr") || AT("masterClrMapping") || AT("AlternateContent") ||
				   AT("Choice")) {
				;
			} else {
				if (AT("transition"))
					lose("the ways slides come and go");
				if (AT("timing"))
					lose("animations");
				xml_skip(x);
			}
		}
		xml_close(x);
	} while (again-- > 1);
	if (!x)
		lose("slides that can't be read");
	if ((r = rel_type(rels, "notesSlide")))
		s->notes = read_notes(r->to);
	if (rel_type(rels, "comments"))
		lose("comments");
	/* a title is a title, but two of them are not */
	for (i = k = 0; i < s->n; i++)
		if (s->s[i]->role == R_TITLE && k++)
			s->s[i]->role = R_NONE;
	S = NULL;
	deck_add(s);
	rels_free(rels);
	rels = NULL;
}

int pptx_read(const char *path)
{
	struct rel *r, *main;
	struct xml *x;
	char *part;
	int k, i;

	z = zip_open(path);
	if (!z)
		return 0;
	main = rels_read(z, "");
	r = rel_type(main, "officeDocument");
	part = xstrdup(r ? r->to : "ppt/presentation.xml");
	rels_free(main);
	x = xml_open(z, part);
	if (!x || !strstr(part, "present")) {
		xml_close(x);
		zip_close(z);
		free(part);
		return 0;
	}
	deck_new();
	masts = NULL;
	lays = NULL;
	mast = NULL;
	under = NULL;
	S = NULL;
	memset(&group_ground, 0, sizeof(group_ground));
	main = rels_read(z, part);
	r = rel_type(main, "theme");
	read_theme(r ? r->to : NULL);
	memcpy(map, usual_map, sizeof(map));
	texts = xalloc(sizeof(*texts));
	rels = main;
	while ((k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (AT("sldSz")) {
			int w = twips(att(x, "cx")), h = twips(att(x, "cy"));

			if (w >= 1000 && h >= 1000) {
				deck.w = w;
				deck.h = h;
			}
			xml_skip(x);
		} else if (AT("sldIdLst")) {
			while (child(x)) {
				r = rel_find(main, att(x, "r:id"));
				if (r && !r->outside) {
					GROW(order, norder, corder);
					order[norder++] = xstrdup(r->to);
				}
				xml_skip(x);
			}
		} else if (AT("defaultTextStyle")) {
			read_levels(x, texts);
		} else if (!AT("presentation")) {
			xml_skip(x);
		}
	}
	xml_close(x);
	for (i = 0; i < norder; i++)
		read_slide(order[i]);
	if (!deck.nm && (r = rel_type(main, "slideMaster"))) {	/* a template */
		struct mast *m;

		rels = NULL;
		m = mast_get(r->to);
		m->deck = master_make(m, NULL);
	}
	if (!deck.nm)
		deck_add_master(master_usual("Default"));
	if (!deck.n)
		deck_add(layout_make(LY_TITLE, 0));
	while (lays) {
		struct lay *l = lays;

		lays = l->next;
		shapes_drop(l->s, &l->n);
		phs_free(&l->phs);
		free(l->s);
		free(l->part);
		free(l->name);
		free(l->type);
		free(l);
	}
	while (masts) {
		struct mast *m = masts;

		masts = m->next;
		shapes_drop(m->s, &m->n);
		phs_free(&m->phs);
		free(m->s);
		free(m->part);
		free(m->name);
		free(m->major);
		free(m->minor);
		free(m->first);
		free(m->title);
		free(m->body);
		free(m->other);
		free(m);
	}
	while (norder > 0)
		free(order[--norder]);
	free(order);
	order = NULL;
	corder = 0;
	free(guides);
	guides = NULL;
	cguides = nguides = 0;
	free(texts);
	free(major);
	free(minor);
	major = minor = NULL;
	texts = NULL;
	rels = NULL;
	rels_free(main);
	free(part);
	zip_close(z);
	return 1;
}
