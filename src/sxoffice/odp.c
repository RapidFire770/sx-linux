/*
 * odp.c - reading LibreOffice's presentations (.odp); odpw.c writes them.
 *
 * Text and its styles are odf.c's, as in an .odt; here are the slides, the
 * shapes on them, and how those are drawn, which their styles say too: what
 * a style has beside text is kept in its rough's "more".
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "deck.h"
#include "odf.h"
#include "plot.h"
#include "geopath.h"

/* ---------- reading: styles ---------- */

/* what a style says about drawing */
enum {
	D_FILL = 1, D_COLOUR = 2, D_BLEND = 4, D_PICT = 8, D_SOLID = 16, D_LINE = 32,
	D_LCOLOUR = 64, D_WIDE = 128, D_START = 256, D_END = 512, D_VALIGN = 1024,
	D_LEFT = 1 << 11, D_TOP = 1 << 12, D_RIGHT = 1 << 13, D_BOTTOM = 1 << 14,
	D_GROW = 1 << 15, D_GROWWIDE = 1 << 16, D_SHRINK = 1 << 17, D_WRAP = 1 << 18,
	D_CUT = 1 << 19, D_FLIP = 1 << 20, D_OBJECTS = 1 << 21, D_GROUND = 1 << 22,
	D_NUMBER = 1 << 23, D_DATE = 1 << 24, D_FOOT = 1 << 25, D_HIDDEN = 1 << 26,
	D_DASH = 1 << 27, D_LSOLID = 1 << 28,
	D_HATCH = 1 << 29, D_HSOLID = 1 << 30
};
#define HATCHED	9			/* a kind of fill that only files have */
struct drawn {
	int mask;
	uchar fill;			/* none, one colour, blend, picture */
	uchar solid;			/* percent */
	uchar line, dash, lsolid;
	uchar start, end;
	uchar valign, grow, growwide, shrink, wrap;
	uchar fliph, flipv;
	uchar objects, ground, number, date, foot, hidden;
	int colour, lcolour, wide;
	uchar hsolid;
	const struct ground *blend, *pict, *hatch;
	int in[4];
	int cut[4];			/* top, right, bottom, left; twips */
};

/* the blends, pictures and dashes that have names */
struct ground {
	struct ground *next;
	int kind;			/* 'g' blend, 'i' picture, 'd' dash, 'o' how solid, 'h' hatched */
	char *name;
	struct fill f;
	int dash;
};
static struct ground *grounds;

static const struct ground *ground_find(int kind, const char *name)
{
	const struct ground *g;

	for (g = grounds; g; g = g->next)
		if (g->kind == kind && is(name, g->name))
			return g;
	return NULL;
}

/* the styles of a table's parts, when it names a template */
struct pattern {
	struct pattern *next;
	char *name;
	char *part[7];		/* body, first and last row, first and last column, odd rows, columns */
};
static struct pattern *patterns;
static const char *const parts[7] = {
	"table:body", "table:first-row", "table:last-row", "table:first-column",
	"table:last-column", "table:odd-rows", "table:odd-columns"
};
static const char *const uses[7] = {
	NULL, "table:use-first-row-styles", "table:use-last-row-styles",
	"table:use-first-column-styles", "table:use-last-column-styles",
	"table:use-banding-rows-styles", "table:use-banding-columns-styles"
};

static void read_pattern(struct xml *x)
{
	struct pattern *p = xalloc(sizeof(*p));
	const char *v = att(x, "table:name");
	int d = 1, k, i;

	p->name = xstrdup(v ? v : "");
	p->next = patterns;
	patterns = p;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k != XML_OPEN || !(v = att(x, "table:style-name")))
			continue;
		for (i = 0; i < 7; i++)
			if (IS(x, parts[i]) && !p->part[i])
				p->part[i] = xstrdup(v);
	}
}

static void patterns_free(void)
{
	while (patterns) {
		struct pattern *p = patterns;
		int i;

		patterns = p->next;
		for (i = 0; i < 7; i++)
			free(p->part[i]);
		free(p->name);
		free(p);
	}
}

static void ground(struct xml *x)
{
	const char *v;
	struct ground *g;
	int kind = IS(x, "draw:gradient") ? 'g' : IS(x, "draw:fill-image") ? 'i' :
		IS(x, "draw:stroke-dash") ? 'd' : IS(x, "draw:opacity") ? 'o' :
		IS(x, "draw:hatch") ? 'h' : 0;

	if (IS(x, "table:table-template")) {
		read_pattern(x);
		return;
	}
	if (kind) {
		g = xalloc(sizeof(*g));
		g->kind = kind;
		g->name = xstrdup(att(x, "draw:name") ? att(x, "draw:name") : "");
		g->next = grounds;
		grounds = g;
		if (kind == 'i') {
			g->f.kind = FL_PICT;
			g->f.pict = odf_picture(x);
		} else if (kind == 'g') {
			int deg, a, b;

			v = att(x, "draw:style");
			g->f.kind = FL_BLEND;
			g->f.round = v && !is(v, "linear") && !is(v, "axial");
			a = hex_colour(att(x, "draw:start-color"));
			b = hex_colour(att(x, "draw:end-color"));
			/* 0 is from the top down there, and they turn the other way */
			v = att(x, "draw:angle");
			deg = !v ? 0 : strstr(v, "deg") ? atoi(v) : strstr(v, "rad") ?
				(int)(atof(v) * 180 / M_PI) : atoi(v) / 10;
			g->f.angle = ((90 - deg) % 360 + 360) % 360;
			if (g->f.round) {	/* its start is outside */
				int t = a;

				a = b;
				b = t;
			}
			g->f.a = a < 0 ? 0xFFFFFF : a;
			g->f.b = b < 0 ? 0xFFFFFF : b;
		} else if (kind == 'h') {
			g->f.a = hex_colour(att(x, "draw:color"));
		} else if (kind == 'o') {	/* one number for all of it */
			const char *b = att(x, "draw:end");

			v = att(x, "draw:start");
			g->dash = ((v ? atoi(v) : 0) + (b ? atoi(b) : 0)) / 2;
		} else {
			v = att(x, "draw:dots1-length");
			g->dash = v && (strchr(v, '%') ? atoi(v) >= 200 : points(v) > 45) ? 2 : 1;
		}
	}
	xml_skip(x);
}

static void grounds_free(void)
{
	while (grounds) {
		struct ground *g = grounds;

		grounds = g->next;
		free(g->name);
		free(g);
	}
}

static void more(struct xml *x, struct rough *r)
{
	struct drawn *d;
	const char *v;
	int i;
	static const char *const pad[] = { "fo:padding-left", "fo:padding-top",
					   "fo:padding-right", "fo:padding-bottom" };

	if (!IS(x, "style:graphic-properties") && !IS(x, "loext:graphic-properties") &&
	    !IS(x, "style:drawing-page-properties") && !IS(x, "style:table-cell-properties"))
		return;
	d = r->more = r->more ? r->more : xalloc(sizeof(*d));
#define SAYS(name, bit)	((v = att(x, name)) && (d->mask |= (bit)))
	if (SAYS("draw:fill", D_FILL))
		d->fill = is(v, "solid") ? FL_PLAIN : is(v, "gradient") ? FL_BLEND :
			is(v, "bitmap") ? FL_PICT : is(v, "hatch") ? HATCHED : FL_NONE;
	if (SAYS("draw:fill-hatch-name", D_HATCH))
		d->hatch = ground_find('h', v);
	if (SAYS("draw:fill-hatch-solid", D_HSOLID))
		d->hsolid = is(v, "true");
	if (SAYS("draw:fill-color", D_COLOUR))
		d->colour = hex_colour(v);
	if (SAYS("draw:fill-gradient-name", D_BLEND))
		d->blend = ground_find('g', v);
	if (SAYS("draw:fill-image-name", D_PICT))
		d->pict = ground_find('i', v);
	if (SAYS("draw:opacity", D_SOLID))
		d->solid = atoi(v);
	if (SAYS("draw:opacity-name", D_SOLID)) {
		const struct ground *g = ground_find('o', v);

		d->solid = g ? g->dash : 100;
	}
	if (SAYS("svg:stroke-opacity", D_LSOLID))
		d->lsolid = strchr(v, '%') ? atoi(v) : (int)(atof(v) * 100);
	if (SAYS("draw:stroke", D_LINE))
		d->line = is(v, "none") ? 0 : is(v, "dash") ? 2 : 1;
	if (SAYS("draw:stroke-dash", D_DASH)) {
		const struct ground *g = ground_find('d', v);

		d->dash = g ? g->dash : 1;
	}
	if (SAYS("svg:stroke-color", D_LCOLOUR))
		d->lcolour = hex_colour(v);
	if (SAYS("svg:stroke-width", D_WIDE))
		d->wide = points(v);
	if (SAYS("draw:marker-start", D_START))
		d->start = *v != 0;
	if (SAYS("draw:marker-end", D_END))
		d->end = *v != 0;
	if (SAYS("draw:textarea-vertical-align", D_VALIGN))
		d->valign = is(v, "middle") ? 1 : is(v, "bottom") ? 2 : 0;
	if ((v = att(x, "fo:padding")))
		for (i = 0; i < 4; i++) {
			d->in[i] = points(v);
			d->mask |= D_LEFT << i;
		}
	for (i = 0; i < 4; i++)
		if (SAYS(pad[i], D_LEFT << i))
			d->in[i] = points(v);
	if (SAYS("draw:auto-grow-height", D_GROW))
		d->grow = is(v, "true");
	if (SAYS("draw:auto-grow-width", D_GROWWIDE))
		d->growwide = is(v, "true");
	if (SAYS("draw:fit-to-size", D_SHRINK))
		d->shrink = is(v, "shrink-to-fit");
	if (is(att(x, "style:shrink-to-fit"), "true")) {
		d->shrink = 1;
		d->mask |= D_SHRINK;
	}
	if (SAYS("fo:wrap-option", D_WRAP))
		d->wrap = is(v, "wrap");
	if ((v = att(x, "fo:clip")) && !strncmp(v, "rect(", 5)) {
		char t[40];
		int n;

		d->mask |= D_CUT;
		for (v += 5, i = 0; i < 4; i++) {
			while (*v == ' ' || *v == ',')
				v++;
			n = (int)strcspn(v, " ,)");
			snprintf(t, sizeof(t), "%.*s", n, v);
			d->cut[i] = points(t);
			v += n;
		}
	}
	if (SAYS("style:mirror", D_FLIP)) {
		d->fliph = strstr(v, "horizontal") != NULL;
		d->flipv = strstr(v, "vertical") != NULL;
	}
	if (SAYS("presentation:background-objects-visible", D_OBJECTS))
		d->objects = is(v, "true");
	if (SAYS("presentation:background-visible", D_GROUND))
		d->ground = is(v, "true");
	if (SAYS("presentation:display-page-number", D_NUMBER))
		d->number = is(v, "true");
	if (SAYS("presentation:display-date-time", D_DATE))
		d->date = is(v, "true");
	if (SAYS("presentation:display-footer", D_FOOT))
		d->foot = is(v, "true");
	if (SAYS("presentation:visibility", D_HIDDEN))
		d->hidden = is(v, "hidden");
	if ((v = att(x, "smil:type")) || ((v = att(x, "presentation:transition-type")) &&
					  !is(v, "manual")))
		lose("the ways slides come and go");
}

/* what r and its parents say, over o */
static void drawn_deep(const struct rough *r, struct drawn *o, int deep)
{
	const struct drawn *d = r->more;
	const struct rough *p = r->parent ? rough_find(r->kind, r->parent, 0) : NULL;
	int m, i;

	if (p && p != r && deep < 20)
		drawn_deep(p, o, deep + 1);
	if (!d)
		return;
	m = d->mask;
	o->mask |= m;
#define TAKE(bit, field)	if (m & (bit)) o->field = d->field
	TAKE(D_FILL, fill);
	TAKE(D_COLOUR, colour);
	TAKE(D_BLEND, blend);
	TAKE(D_PICT, pict);
	TAKE(D_HATCH, hatch);
	TAKE(D_HSOLID, hsolid);
	TAKE(D_SOLID, solid);
	TAKE(D_LINE, line);
	TAKE(D_LSOLID, lsolid);
	TAKE(D_DASH, dash);
	TAKE(D_LCOLOUR, lcolour);
	TAKE(D_WIDE, wide);
	TAKE(D_START, start);
	TAKE(D_END, end);
	TAKE(D_VALIGN, valign);
	TAKE(D_GROW, grow);
	TAKE(D_GROWWIDE, growwide);
	TAKE(D_SHRINK, shrink);
	TAKE(D_WRAP, wrap);
	TAKE(D_FLIP, fliph);
	TAKE(D_FLIP, flipv);
	TAKE(D_OBJECTS, objects);
	TAKE(D_GROUND, ground);
	TAKE(D_NUMBER, number);
	TAKE(D_DATE, date);
	TAKE(D_FOOT, foot);
	TAKE(D_HIDDEN, hidden);
	for (i = 0; i < 4; i++) {
		TAKE(D_LEFT << i, in[i]);
		TAKE(D_CUT, cut[i]);
	}
}

/* shape: when nobody says anything it has a ground and a line, as there */
static struct drawn drawn_of(const struct rough *r, int shape)
{
	const struct rough *usual = rough_find('G', "/default", 2);
	struct drawn o = { 0 };

	o.solid = o.lsolid = 100;
	o.colour = 0xFFFFFF;
	o.objects = o.ground = 1;
	o.fill = shape ? FL_PLAIN : FL_NONE;
	o.line = shape;
	o.in[0] = o.in[2] = 142;
	o.in[1] = o.in[3] = 71;
	if (r && r->kind != 'D' && usual)
		drawn_deep(usual, &o, 0);
	o.mask = 0;
	if (r)
		drawn_deep(r, &o, 0);
	return o;
}

static const struct fill *under_all;	/* what shows through; NULL: white */

/* about the colour of a ground. Only when it is needed: a picture may have to
 * be read for it */
static int mean(const struct fill *f)
{
	int k, v = 0;

	if (!f)
		return 0xFFFFFF;
	if (f->kind == FL_BLEND) {
		for (k = 0; k < 24; k += 8)
			v |= ((f->a >> k & 255) + (f->b >> k & 255)) / 2 << k;
		return v;
	}
	return f->kind == FL_PICT ? pict_mean(f->pict) : f->a;
}

/* percent of a, the rest b */
static int mix(int a, int b, int percent)
{
	int i, o = 0;

	for (i = 0; i < 24; i += 8)
		o |= (((a >> i & 255) * percent + (b >> i & 255) * (100 - percent)) / 100) << i;
	return o;
}

static int thin(int rgb, int solid)
{
	return rgb == NO_COLOUR || solid >= 100 ? rgb : mix(rgb, mean(under_all), solid);
}

static void fill_of(const struct drawn *d, struct fill *f)
{
	memset(f, 0, sizeof(*f));
	if (d->solid < 4)
		return;
	if (d->fill == FL_PLAIN && d->colour != NO_COLOUR) {
		f->kind = FL_PLAIN;
		f->a = f->b = d->colour;
	} else if (d->fill == FL_BLEND && d->blend) {
		*f = d->blend->f;
	} else if (d->fill == HATCHED && d->hatch) {	/* about as dark */
		f->kind = FL_PLAIN;
		f->a = f->b = d->hatch->f.a == NO_COLOUR ? 0 : d->hatch->f.a;
		if (d->hsolid)
			f->a = f->b = mix(f->a, d->colour, 40);
		else
			f->clear = 70;
	} else if (d->fill == FL_PICT && d->pict && d->pict->f.pict) {
		*f = d->pict->f;
	}
	if (d->solid < 97)
		f->clear = 100 - d->solid;
}

/* ---------- reading: shapes ---------- */

static const struct rough *now_style;	/* of the shape whose text is read */
static char outline[200];		/* "NAME-outline": then each level has one */
static int now_master;			/* the shapes are for a master */
static struct master *M;		/* it, or the slide's */
static struct slide *S;
static int S_group;

static void base(int level, struct par *p, struct look *l)
{
	const struct rough *r = rough_find('G', "/default", 2);
	char t[230];

	*l = (struct look){ .font = font_id(family_name[F_SANS]), .size = 36,
			    .colour = NO_COLOUR, .back = NO_COLOUR };
	*p = (struct par){ .line = 100, .back = NO_COLOUR };
	rough_look(r, l);
	rough_par(r, p);
	if (*outline) {
		snprintf(t, sizeof(t), "%s%d", outline, level + 1);
		r = rough_find('S', t, 0);
		rough_look(r, l);
		rough_par(r, p);
		if (now_style && now_style->own) {	/* what it says itself */
			struct rough own = *now_style;

			own.parent = NULL;
			rough_look(&own, l);
			rough_par(&own, p);
		}
		return;
	}
	rough_look(now_style, l);
	rough_par(now_style, p);
}

/* takes what was read into the document's story */
static void take_text(struct story *t)
{
	int i;

	for (i = 0; i < story[BODY].n; i++)
		story_add(t, story[BODY].p[i]);
	story[BODY].n = 0;
}

static void read_text(struct xml *x, struct story *t)
{
	at = (struct place){ BODY, 0, 0, 0, 0 };
	odf_blocks(x);
	take_text(t);
}

/* where a shape is: its size and its draw:transform */
struct where {
	double x, y, w, h;
	double m[6];			/* x' = m0 x + m2 y + m4, y' = m1 x + m3 y + m5 */
	int turned;
};

static double length(const char *s)
{
	char *e;
	double v = s ? strtod(s, &e) : 0;

	if (!s || e == s)
		return 0;
	return !strncmp(e, "cm", 2) ? v * 1440 / 2.54 : !strncmp(e, "mm", 2) ? v * 144 / 2.54 :
		!strncmp(e, "in", 2) ? v * 1440 : !strncmp(e, "pt", 2) ? v * 20 :
		!strncmp(e, "px", 2) ? v * 15 : !strncmp(e, "pc", 2) ? v * 240 : v * 1440 / 2540;
}

static void read_where(struct xml *x, struct where *w)
{
	const char *s = att(x, "draw:transform");
	double *m = w->m;

	w->x = length(att(x, "svg:x"));
	w->y = length(att(x, "svg:y"));
	w->w = length(att(x, "svg:width"));
	w->h = length(att(x, "svg:height"));
	m[0] = m[3] = 1;
	m[1] = m[2] = m[4] = m[5] = 0;
	w->turned = 0;
	while (s && *s) {
		char name[12];
		double v[6] = { 0 }, o[6] = { 1, 0, 0, 1, 0, 0 }, r[6];
		int n = 0, k;

		while (*s == ' ' || *s == ',')
			s++;
		for (k = 0; *s && *s != '(' && *s != ' '; s++)
			if (k < 11)
				name[k++] = *s;
		name[k] = 0;
		while (*s && *s != '(')
			s++;
		if (!*s)
			break;
		for (s++; *s && *s != ')'; ) {
			char *e;

			if (*s == ' ' || *s == ',') {
				s++;
				continue;
			}
			strtod(s, &e);
			if (e == s)
				break;
			if (n < 6) {
				v[n] = (name[0] == 't' || (name[0] == 'm' && n > 3)) ?
					length(s) : strtod(s, &e);
				n++;
			}
			for (s = e; *s && *s != ' ' && *s != ',' && *s != ')'; s++)
				;
		}
		while (*s && *s != ')')
			s++;
		if (*s)
			s++;
		if (!strcmp(name, "rotate")) {
			o[0] = o[3] = cos(v[0]);
			o[1] = -sin(v[0]);
			o[2] = sin(v[0]);
		} else if (!strcmp(name, "translate")) {
			o[4] = v[0];
			o[5] = v[1];
		} else if (!strcmp(name, "scale")) {
			o[0] = v[0];
			o[3] = n > 1 ? v[1] : v[0];
		} else if (!strcmp(name, "skewX")) {
			o[2] = -tan(v[0]);
		} else if (!strcmp(name, "skewY")) {
			o[1] = -tan(v[0]);
		} else if (!strcmp(name, "matrix")) {
			memcpy(o, v, sizeof(o));
		}
		r[0] = o[0] * m[0] + o[2] * m[1];
		r[1] = o[1] * m[0] + o[3] * m[1];
		r[2] = o[0] * m[2] + o[2] * m[3];
		r[3] = o[1] * m[2] + o[3] * m[3];
		r[4] = o[0] * m[4] + o[2] * m[5] + o[4];
		r[5] = o[1] * m[4] + o[3] * m[5] + o[5];
		memcpy(m, r, sizeof(r));
		w->turned = 1;
	}
}

static int whole(double v)
{
	return v < -200000 ? -200000 : v > 200000 ? 200000 : (int)floor(v + .5);
}

/* the same with this program's way: a box, turned around its middle */
static void put_where(const struct where *w, struct shape *s)
{
	const double *m = w->m;
	double cx = w->x + w->w / 2, cy = w->y + w->h / 2;
	/* some files have heights just below 0 */
	double wide = fabs(w->w) * hypot(m[0], m[1]), high = fabs(w->h) * hypot(m[2], m[3]);
	double mx = m[0] * cx + m[2] * cy + m[4], my = m[1] * cx + m[3] * cy + m[5];
	int deg = whole(atan2(m[1], m[0]) * 180 / M_PI);

	s->x = whole(mx - wide / 2);
	s->y = whole(my - high / 2);
	s->w = whole(wide);
	s->h = whole(high);
	s->turn = (deg + 360) % 360;
	if (m[0] * m[3] - m[1] * m[2] < 0)
		s->flipv = 1;
}

static const struct rough *style_of(struct xml *x)
{
	const char *v = att(x, "presentation:style-name");
	int kind = v ? 'S' : 'G', own;
	const struct rough *r = NULL;

	if (!v)
		v = att(x, "draw:style-name");
	for (own = 1; own >= 0 && !r; own--)
		r = rough_find(kind, v, own);
	return r;
}

static void dress(struct shape *s, const struct drawn *d)
{
	int i;

	fill_of(d, &s->fill);
	s->line = d->line && d->lsolid > 4 ? thin(d->lcolour, d->lsolid) : NO_COLOUR;
	s->wide = d->wide;
	s->dash = d->line == 2 ? d->dash ? d->dash : 1 : 0;
	s->arrow[0] = d->start;
	s->arrow[1] = d->end;
	s->valign = d->valign;
	s->shrink = d->shrink;
	for (i = 0; i < 4; i++)
		s->in[i] = d->in[i];
}

static struct shape *begin(struct xml *x, int kind)
{
	const char *v = att(x, "draw:name");
	struct shape *s = shape_new(kind);
	struct drawn d;
	struct where w;
	const struct rough *r = style_of(x);

	now_style = r;
	*outline = 0;
	odf_usual = NULL;
	d = drawn_of(r, !IS(x, "draw:frame"));
	dress(s, &d);
	if (v && *v)
		s->name = xstrdup(v);
	read_where(x, &w);
	put_where(&w, s);
	return s;
}

static int link_now;

static int group_no;			/* of what is read now; 0: in none */

static void done(struct shape *s)
{
	s->group = group_no;
	if (s->kind == SH_LINE ? !s->w && !s->h : s->w <= 0 && s->h <= 0) {
		shape_free(s);
		return;
	}
	s->link = link_now;
	if (now_master)
		master_add(M, s);
	else
		slide_add(S, s);
}

/* "NAME-outline1" is one of the styles r comes from: the levels are there */
static void find_outline(const struct rough *r)
{
	int i, n;

	for (i = 0; r && i < 20; i++) {
		n = (int)strlen(r->name);
		if (n > 8 && n < 190 && !strncmp(r->name + n - 8, "outline", 7)) {
			memcpy(outline, r->name, n - 1);
			outline[n - 1] = 0;
			odf_usual = levels_find(r->name, 0);
			return;
		}
		r = r->parent ? rough_find(r->kind, r->parent, 0) : NULL;
	}
}

/* ---------- reading: tables ---------- */

static void read_table(struct xml *x, struct shape *s)
{
	const struct pattern *pt;
	const char *v = att(x, "table:template-name");
	int use[7], widths[60], n = 0, i, d = 1, k, r = -1, c = 0, cells = 0, k2;
	struct grid *g = NULL;
	char *row_style = NULL;
	struct cellname { struct rough *style; } *named = NULL;

	for (pt = patterns; pt && !is(v, pt->name); pt = pt->next)
		;
	use[0] = 1;
	for (i = 1; i < 7; i++)
		use[i] = is(att(x, uses[i]), "true");
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "table:table-column")) {
			struct rough *q = rough_find('C', att(x, "table:style-name"), 2);

			v = att(x, "table:number-columns-repeated");
			for (i = v ? atoi(v) : 1; i > 0 && n < 60; i--)
				widths[n++] = q ? q->width : 0;
			xml_skip(x);
		} else if (IS(x, "table:table-row") && n) {
			struct rough *q = rough_find('R', att(x, "table:style-name"), 2);

			d++;
			if (!g) {
				g = grid_new(1, n);
				g->rows = 0;
				g->line = NO_COLOUR;
				memcpy(g->width, widths, n * sizeof(int));
			}
			r = g->rows++;
			g->height = xrealloc(g->height, g->rows * sizeof(int));
			g->cell = xrealloc(g->cell, g->rows * n * sizeof(*g->cell));
			named = xrealloc(named, g->rows * n * sizeof(*named));
			memset(g->cell + r * n, 0, n * sizeof(*g->cell));
			g->height[r] = q ? q->width : 0;
			free(row_style);
			v = att(x, "table:default-cell-style-name");
			row_style = v ? xstrdup(v) : NULL;
			c = 0;
		} else if (IS(x, "table:table-cell") && r >= 0) {
			struct gcell *q;
			struct rough *st = rough_find('c', att(x, "table:style-name"), 2);
			struct drawn w;
			struct fill f;

			if (c >= n) {
				xml_skip(x);
				continue;
			}
			if (!st)
				st = rough_find('c', row_style, 2);
			if (!st && pt)		/* the last one that is meant */
				for (i = 6; i >= 0 && !st; i--) {
					static const uchar order[7] = { 0, 6, 5, 4, 3, 2, 1 };
					int part = order[i];

					if (!use[part] || (part == 1 && r) || (part == 2) ||
					    (part == 3 && c) || (part == 4 && c < n - 1) ||
					    (part == 5 && !(r & 1) == !use[1]) ||
					    (part == 6 && (c & 1)))
						continue;
					st = rough_find('c', pt->part[part], 2);
				}
			q = &GCELL(g, r, c);
			q->back = NO_COLOUR;
			v = att(x, "table:number-columns-spanned");
			q->cs = v && atoi(v) > 1 ? atoi(v) > n - c ? n - c : atoi(v) : 1;
			v = att(x, "table:number-rows-spanned");
			q->rs = v && atoi(v) > 1 ? atoi(v) > 200 ? 200 : atoi(v) : 1;
			now_style = st;
			*outline = 0;
			odf_usual = NULL;
			if (st) {
				memset(&w, 0, sizeof(w));
				w.solid = 100;
				w.colour = st->back == NO_COLOUR ? 0xFFFFFF : st->back;
				w.fill = st->back == NO_COLOUR ? FL_NONE : FL_PLAIN;
				drawn_deep(st, &w, 0);
				fill_of(&w, &f);
				q->back = f.kind == FL_NONE || f.kind == FL_PICT ? NO_COLOUR : f.a;
				q->valign = w.mask & D_VALIGN ? w.valign : st->valign;
				if (st->border > 0 && g->line == NO_COLOUR) {
					g->line = st->left;
					g->rows_only = st->width;
				}
			}
			read_text(x, &q->t);
			if (!q->t.n) {
				struct par p;
				struct look l;

				base(0, &p, &l);
				story_add(&q->t, para_new(par_id(&p), look_id(&l)));
			}
			c++;
			cells++;
		} else if (IS(x, "table:covered-table-cell") && r >= 0) {
			c++;
			xml_skip(x);
		} else {
			d++;
		}
	}
	free(row_style);
	free(named);
	if (!g || !cells) {
		grid_free(g);
		return;
	}
	/* what nobody covers is a cell; and none reaches over the edge */
	for (r = 0; r < g->rows; r++)
		for (c = 0; c < n; c++) {
			struct gcell *q = &GCELL(g, r, c);
			int seen = 0;

			if (q->rs > g->rows - r)
				q->rs = g->rows - r;
			if (q->cs)
				continue;
			for (i = 0; i <= r && !seen; i++)
				for (k2 = 0; k2 <= c && !seen; k2++) {
					struct gcell *o = &GCELL(g, i, k2);

					seen = o->cs && i + o->rs > r && k2 + o->cs > c;
				}
			if (!seen) {
				q->cs = q->rs = 1;
				q->back = NO_COLOUR;
			}
			if (!q->t.n)
				story_add(&q->t, para_new(0, 0));
		}
	for (k = 0, i = 0; i < n; i++)
		k += g->width[i];
	for (i = 0; i < n && k < 100; i++)
		g->width[i] = s->w / n;
	s->kind = SH_TABLE;
	s->grid = g;
	s->fill.kind = FL_NONE;
	s->line = NO_COLOUR;
}

/* ---------- reading: what is on a slide ---------- */

static void read_shapes(struct xml *x, int d);

static struct holder *master_holder(const char *class)
{
	return is(class, "title") ? &M->title : is(class, "outline") ? &M->body :
		is(class, "subtitle") ? &M->sub : NULL;
}

/* on a master, a title and an outline are where theirs go, and how they look */
static void read_holder(struct shape *s, struct holder *h)
{
	const struct levels *q;
	int i;

	h->x = s->x;
	h->y = s->y;
	h->w = s->w;
	h->h = s->h;
	h->valign = s->valign;
	find_outline(now_style);
	q = odf_usual;
	for (i = 0; i < 5; i++) {
		struct level_look *v = &h->v[i];

		base(i, &v->p, &v->l);
		v->p.level = i;
		if (q && q->v[i].set && *outline) {
			v->p.list = q->v[i].list;
			v->p.fmt = q->v[i].fmt;
			v->p.left += q->v[i].left;
			v->p.first += q->v[i].first;
			v->p.num = 1;
		}
	}
	if (h == &M->title) {
		M->big = *h;
	} else if (h == &M->body) {
		M->sub = *h;
		for (i = 0; i < 5; i++) {
			struct par *p = &M->sub.v[i].p;

			p->list = N_NONE;
			p->left = p->first = 0;
			p->align = A_CENTRE;
		}
	}
}

static int only_number(const struct story *t)
{
	int obj = t->n == 1 && t->p[0]->n == 1 ? looks[t->p[0]->r[0].look].obj : 0;

	return obj && objs[obj].kind == O_PAGE;
}

static void frame(struct xml *x)
{
	const char *class = att(x, "presentation:class"), *v;
	int empty = is(att(x, "presentation:placeholder"), "true"), d = 1, k, object = 0;
	struct shape *s = begin(x, SH_BOX);
	struct drawn w = drawn_of(now_style, 0);
	struct holder *h = class ? master_holder(class) : NULL;
	struct plot *plot = NULL;
	int text = 0;

	s->grow = !(w.mask & D_GROW) || w.grow;
	s->nowrap = w.growwide || (w.mask & D_WRAP && !w.wrap);
	if (class && !now_master && !S_group)
		s->role = is(class, "title") ? R_TITLE : is(class, "subtitle") ? R_SUB :
			is(class, "outline") ? R_BODY : R_NONE;
	if (now_master && class)
		s->role = is(class, "page-number") ? R_NUMBER : is(class, "date-time") ? R_DATE :
			is(class, "footer") ? R_FOOT : R_NONE;
	if (s->role >= R_TITLE && s->role <= R_BODY)
		s->grow = 0;
	find_outline(now_style);
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "draw:text-box")) {
			if ((v = att(x, "fo:min-height")) && length(v) > s->h)
				s->h = whole(length(v));
			if (att(x, "draw:corner-radius") && length(att(x, "draw:corner-radius")) > 20)
				s->geo = G_ROUND;
			read_text(x, &s->t);
			text = 1;
		} else if (IS(x, "draw:image")) {
			struct pict *q = s->kind == SH_TABLE ? NULL : odf_picture(x);

			if (q && (!s->pict || (!s->pict->w && q->w))) {
				s->pict = q;
				s->kind = SH_PICT;
			}
			xml_skip(x);
		} else if (IS(x, "table:table")) {
			read_table(x, s);
			text = 1;
		} else if (IS(x, "draw:object") || IS(x, "draw:object-ole") ||
			   IS(x, "draw:applet") || IS(x, "draw:floating-frame")) {
			object = 1;
			if (IS(x, "draw:object") && !plot)
				plot = odf_plot(att(x, "xlink:href"));
			xml_skip(x);
		} else if (IS(x, "draw:plugin")) {
			lose("films and sounds");
			xml_skip(x);
		} else {
			if (IS(x, "office:event-listeners"))
				lose("what happens when something on a slide is clicked");
			xml_skip(x);
		}
	}
	if (plot) {
		int was = group_no;

		lose("the numbers of charts, which are drawings now");
		group_no = was ? was : new_id();
		plot_shapes(plot, s->x, s->y, s->w, s->h, done);
		group_no = was;
		plot_free(plot);
		shape_free(s);
		return;
	}
	if (now_master && h) {
		read_holder(s, h);
		shape_free(s);
		return;
	}
	if (empty && !s->role) {
		shape_free(s);
		return;
	}
	if (object && !empty)
		lose("things from other programs, which are only pictures now");
	if (s->kind == SH_PICT) {
		int dx, dy, i;

		s->fill.kind = FL_NONE;
		s->role = R_NONE;
		if (!s->pict->w)
			lose("pictures of a kind that can't be shown");
		if (w.mask & D_CUT && s->pict->w && s->pict->h) {
			static const uchar to[4] = { 1, 2, 3, 0 };

			pict_dots(s->pict, &dx, &dy);
			for (i = 0; i < 4; i++) {
				double full = i & 1 ? s->pict->w * 1440. / dx : s->pict->h * 1440. / dy;

				k = whole(w.cut[i] * 1000 / full);
				s->cut[to[i]] = k < 0 ? 0 : k > 990 ? 990 : k;
			}
			if (s->cut[0] + s->cut[2] > 990)
				s->cut[0] = s->cut[2] = 0;
			if (s->cut[1] + s->cut[3] > 990)
				s->cut[1] = s->cut[3] = 0;
		}
		s->fliph ^= w.fliph;
		s->flipv ^= w.flipv;
	} else if (s->kind != SH_TABLE && !text && !s->role) {
		shape_free(s);
		return;
	}
	if (s->role && s->role <= R_BODY)
		holder_text(S, s);
	else if (!now_master && only_number(&s->t))
		s->role = R_NUMBER;
	done(s);
}

/* the outline and the text of a drawn shape, which stand mixed */
static struct {
	char type[60], *path, *areas;
	double m[12], box[4];
	int nm;
	struct formula_of *f;
	int nf, cap;
	int fliph, flipv, has;
	double turn;
} G;

static void geometry(struct xml *x)
{
	const char *v;
	int d = 1, k;

	G.has = 1;
	v = att(x, "draw:type");
	snprintf(G.type, sizeof(G.type), "%s", v ? v : "");
	v = att(x, "drawooo:enhanced-path");
	v = v ? v : att(x, "draw:enhanced-path");
	free(G.path);
	G.path = v ? xstrdup(v) : NULL;
	v = att(x, "draw:text-areas");
	free(G.areas);
	G.areas = v ? xstrdup(v) : NULL;
	G.fliph = is(att(x, "draw:mirror-horizontal"), "true");
	G.flipv = is(att(x, "draw:mirror-vertical"), "true");
	memset(G.box, 0, sizeof(G.box));
	if ((v = att(x, "svg:viewBox")))
		sscanf(v, "%lf %lf %lf %lf", &G.box[0], &G.box[1], &G.box[2], &G.box[3]);
	G.nm = 0;
	for (v = att(x, "draw:modifiers"); v && *v && G.nm < 12; ) {
		char *e;

		while (*v == ' ' || *v == ',')
			v++;
		G.m[G.nm] = strtod(v, &e);
		if (e == v)
			break;
		G.nm++;
		v = e;
	}
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k != XML_OPEN || !IS(x, "draw:equation"))
			continue;
		GROW(G.f, G.nf, G.cap);
		memset(&G.f[G.nf], 0, sizeof(*G.f));
		v = att(x, "draw:name");
		G.f[G.nf].name = xstrdup(v ? v : "");
		v = att(x, "draw:formula");
		G.f[G.nf++].text = xstrdup(v ? v : "0");
	}
}

static int inside(struct xml *x)
{
	if (IS(x, "draw:enhanced-geometry"))
		geometry(x);
	else if (IS(x, "table:table"))
		return 0;
	else if (IS(x, "office:event-listeners")) {
		lose("what happens when something on a slide is clicked");
		xml_skip(x);
	} else if (!strncmp(x->name, "svg:", 4) || IS(x, "draw:glue-point"))
		xml_skip(x);
	else
		return 0;
	return 1;
}

static void forget_geometry(void)
{
	while (G.nf > 0) {
		free(G.f[--G.nf].name);
		free(G.f[G.nf].text);
	}
	free(G.path);
	free(G.areas);
	G.path = G.areas = NULL;
	G.has = 0;
	*G.type = 0;
}

static void outline_of(struct shape *s)
{
	int theirs = !strncmp(G.type, "ooxml-", 6);
	const char *name = theirs ? G.type + 6 : G.type;
	struct enhanced e = { G.path, G.box[0], G.box[1], G.box[2], G.box[3],
			      s->w * 2540. / 1440, s->h * 2540. / 1440, G.f, G.nf, G.m, G.nm };
	int adj = 0, geo = geo_named(name, G.m, G.nm, &adj);
	double r[4];

	/* LibreOffice's own shape of the same name takes other numbers */
	if (geo < 0 || !geo_exact(name) || (geo_exact(name) == 1 && !theirs &&
					    (G.nm || geo == G_TRAPEZOID))) {
		s->path = G.path && *G.path ? path_enhanced(&e) : NULL;
		if (s->path)
			geo = G_FREE;
	}
	if (!strcmp(G.type, "mso-spt202") || geo < 0)
		geo = G_RECT;
	s->geo = geo;
	s->adj = adj < 0 ? 0 : adj > 50000 && geo != G_CHEVRON && geo != G_SIGN ? 50000 : adj;
	s->fliph ^= G.fliph;
	s->flipv ^= G.flipv;
	if (geo == G_FREE && G.areas) {
		double w = e.vw > 0 ? e.vw : e.lw, h = e.vh > 0 ? e.vh : e.lh;

		enhanced_area(&e, G.areas, r);
		if (r[2] > r[0] && r[3] > r[1] && w > 0 && h > 0) {
			int in[4] = { (int)((r[0] - e.vx) / w * s->w), (int)((r[1] - e.vy) / h * s->h),
				(int)((e.vx + w - r[2]) / w * s->w), (int)((e.vy + h - r[3]) / h * s->h) };
			int i;

			for (i = 0; i < 4; i++)
				if (in[i] > 0 && in[i] < 20000)
					s->in[i] += in[i];
		}
	}
}

static int no_text(const struct story *t)
{
	return !t->n || (t->n == 1 && !t->p[0]->n);
}

/* rectangles, ellipses and all the others that can have text */
static void drawn_shape(struct xml *x)
{
	int custom = IS(x, "draw:custom-shape"), oval = IS(x, "draw:ellipse") || IS(x, "draw:circle");
	int free_one = IS(x, "draw:path"), points_only = IS(x, "draw:polygon") || IS(x, "draw:polyline");
	int closed = IS(x, "draw:polygon");
	char *data = NULL;
	const char *v;
	double box[4] = { 0 }, radius = length(att(x, "draw:corner-radius"));
	double a0 = 0, a1 = 0;
	int cutoff = 0;
	struct shape *s = begin(x, SH_BOX);
	struct drawn w = drawn_of(now_style, 1);

	if ((v = att(x, "svg:viewBox")))
		sscanf(v, "%lf %lf %lf %lf", &box[0], &box[1], &box[2], &box[3]);
	if (free_one && (v = att(x, "svg:d")))
		data = xstrdup(v);
	if (points_only && (v = att(x, "draw:points")))
		data = xstrdup(v);
	if (oval && (v = att(x, "draw:kind")) && !is(v, "full")) {
		cutoff = is(v, "arc") ? 1 : is(v, "cut") ? 2 : 3;
		a0 = att(x, "draw:start-angle") ? atof(att(x, "draw:start-angle")) : 0;
		a1 = att(x, "draw:end-angle") ? atof(att(x, "draw:end-angle")) : 0;
	}
	if (oval && !s->w && (v = att(x, "svg:r"))) {
		s->w = s->h = whole(2 * length(v));
		s->x = whole(length(att(x, "svg:cx"))) - s->w / 2;
		s->y = whole(length(att(x, "svg:cy"))) - s->h / 2;
	}
	s->grow = custom ? w.grow : 0;
	s->nowrap = custom && !w.wrap;
	forget_geometry();
	read_text(x, &s->t);
	if (custom && G.has) {
		outline_of(s);
	} else if (oval && cutoff) {
		double p[4], from = -a0, sweep = -(a1 - a0);

		if (sweep >= 0)
			sweep -= 360;
		path_start(PATH, PATH);
		p[0] = PATH / 2 + PATH / 2 * cos(from * M_PI / 180);
		p[1] = PATH / 2 + PATH / 2 * sin(from * M_PI / 180);
		path_to('M', p);
		p[0] = p[1] = PATH / 2;
		p[2] = from * 60000;
		p[3] = sweep * 60000;
		path_to('A', p);
		if (cutoff == 3) {
			p[0] = p[1] = PATH / 2;
			path_to('L', p);
		}
		if (cutoff > 1)
			path_to('Z', p);
		s->path = path_done();
		s->geo = s->path ? G_FREE : G_OVAL;
		if (cutoff == 1)
			s->fill.kind = FL_NONE;
	} else if (oval) {
		s->geo = G_OVAL;
	} else if (data) {
		s->path = free_one ? path_svg(data, box[0], box[1], box[2], box[3]) :
			path_points(data, box[0], box[1], box[2], box[3], closed);
		s->geo = s->path ? G_FREE : G_RECT;
	} else if (radius > 10 && s->w && s->h) {
		s->geo = G_ROUND;
		s->adj = (int)(radius * 100000 / (s->w < s->h ? s->w : s->h));
		if (s->adj > 50000)
			s->adj = 50000;
	}
	free(data);
	forget_geometry();
	done(s);
}

/* lines, and what connects two shapes */
static void line(struct xml *x)
{
	const char *v = att(x, "draw:type"), *d = att(x, "svg:d");
	int bent = IS(x, "draw:connector") && d && !is(v, "line");
	double p[4] = { length(att(x, "svg:x1")), length(att(x, "svg:y1")),
			length(att(x, "svg:x2")), length(att(x, "svg:y2")) }, q[4];
	char *data = bent ? xstrdup(d) : NULL;
	struct shape *s = begin(x, SH_LINE);
	struct where w;
	int i;

	read_where(x, &w);
	for (i = 0; i < 4; i += 2) {
		q[i] = w.m[0] * p[i] + w.m[2] * p[i + 1] + w.m[4];
		q[i + 1] = w.m[1] * p[i] + w.m[3] * p[i + 1] + w.m[5];
	}
	s->turn = s->fliph = s->flipv = 0;
	s->x = whole(q[0] < q[2] ? q[0] : q[2]);
	s->y = whole(q[1] < q[3] ? q[1] : q[3]);
	s->w = whole(fabs(q[2] - q[0]));
	s->h = whole(fabs(q[3] - q[1]));
	s->fliph = q[2] < q[0];
	s->flipv = q[3] < q[1];
	s->fill.kind = FL_NONE;
	if (bent) {			/* its places are 1/100 mm on the slide */
		double k = 1440. / 2540, r[4] = { 1e9, 1e9, -1e9, -1e9 };
		struct path *t = path_svg(data, 0, 0, PATH, PATH);

		for (i = 0; t && i < t->n; i++) {
			if (t->x[i] < r[0]) r[0] = t->x[i];
			if (t->y[i] < r[1]) r[1] = t->y[i];
			if (t->x[i] > r[2]) r[2] = t->x[i];
			if (t->y[i] > r[3]) r[3] = t->y[i];
		}
		if (t && t->n > 2) {
			double bw = r[2] - r[0] > 1 ? r[2] - r[0] : 1, bh = r[3] - r[1] > 1 ? r[3] - r[1] : 1;

			s->path = path_svg(data, r[0], r[1], bw, bh);
			s->kind = SH_BOX;
			s->geo = G_FREE;
			s->fliph = s->flipv = 0;
			s->x = whole(r[0] * k);
			s->y = whole(r[1] * k);
			s->w = whole(bw * k);
			s->h = whole(bh * k);
		}
		path_free(t);
	}
	free(data);
	read_text(x, &s->t);
	if (s->kind == SH_LINE) {
		if (!no_text(&s->t))
			lose("text on lines");
		story_free(&s->t);
	}
	done(s);
}

static void shape(struct xml *x)
{
	if (IS(x, "draw:frame")) {
		frame(x);
	} else if (IS(x, "draw:custom-shape") || IS(x, "draw:rect") || IS(x, "draw:ellipse") ||
		   IS(x, "draw:circle") || IS(x, "draw:path") || IS(x, "draw:polygon") ||
		   IS(x, "draw:polyline") || IS(x, "draw:caption")) {
		drawn_shape(x);
	} else if (IS(x, "draw:line") || IS(x, "draw:connector")) {
		line(x);
	} else if (IS(x, "draw:g")) {
		int was = group_no;

		if (!was)
			group_no = new_id();
		S_group++;
		read_shapes(x, 1);
		S_group--;
		group_no = was;
	} else if (IS(x, "draw:a")) {
		const char *v = att(x, "xlink:href");
		int was = link_now;

		link_now = v ? link_id(v) : 0;
		read_shapes(x, 1);
		link_now = was;
	} else {
		if (!strncmp(x->name, "dr3d:", 5))
			lose("things in three dimensions");
		else if (IS(x, "draw:control"))
			lose("buttons and fields to fill in");
		else if (IS(x, "draw:measure"))
			lose("lines with their length");
		else if (!strncmp(x->name, "anim:", 5))
			lose("animations");
		else if (IS(x, "office:annotation"))
			lose("comments");
		xml_skip(x);
	}
}

/* up to the end of what is open */
static void read_shapes(struct xml *x, int d)
{
	int k;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		else if (k == XML_OPEN)
			shape(x);
	}
}

/* letters as they are, a line for each paragraph */
static char *plain(const struct story *t)
{
	struct buf b = { 0 };
	char *u;
	int i, n;

	for (i = 0; i < t->n; i++) {
		if (i)
			buf_add(&b, "\n", 1);
		u = xalloc(t->p[i]->n * 3 + 1);
		n = u8_of(t->p[i]->s, t->p[i]->n, u);
		buf_add(&b, u, n);
		free(u);
	}
	while (b.n && b.s[b.n - 1] == '\n')
		b.s[--b.n] = 0;
	if (!b.n) {
		buf_free(&b);
		return NULL;
	}
	return b.s;
}

static void read_notes(struct xml *x)
{
	int d = 1, k;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "draw:frame")) {
			int mine = is(att(x, "presentation:class"), "notes") || !S->notes;
			struct story t = { 0 };
			int e = 1;

			while (e > 0 && (k = xml_next(x)) != XML_END) {
				if (k == XML_CLOSE)
					e--;
				if (k != XML_OPEN)
					continue;
				if (IS(x, "draw:text-box") && mine)
					read_text(x, &t);
				else
					xml_skip(x);
			}
			if (t.n) {
				char *s = plain(&t);

				if (s) {
					free(S->notes);
					S->notes = s;
				}
			}
			story_free(&t);
		} else {
			xml_skip(x);
		}
	}
}

/* the texts of footers and dates, which slides name */
struct decl {
	struct decl *next;
	int kind;
	char *name, *text;
};
static struct decl *decls;

static void read_decl(struct xml *x, int kind)
{
	struct decl *q = xalloc(sizeof(*q));
	struct buf b = { 0 };
	const char *v = att(x, "presentation:name");
	int d = 1, k;

	q->kind = kind;
	q->name = xstrdup(v ? v : "");
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k == XML_TEXT)
			buf_add(&b, x->text.s, x->text.n);
	}
	q->text = xstrdup(b.n ? b.s : "");
	buf_free(&b);
	q->next = decls;
	decls = q;
}

static char *used;			/* "\nNAME\n...": the masters that slides have */

static int is_used(const char *name)
{
	const char *s = used;
	size_t n = strlen(name);

	while (s && (s = strstr(s, name))) {
		if (s[-1] == '\n' && s[n] == '\n')
			return 1;
		s++;
	}
	return 0;
}

static void find_used(void)
{
	struct xml *x = xml_open(odf_zip, "content.xml");
	struct buf b = { 0 };
	const char *v;
	int k;

	buf_add(&b, "\n", 1);
	used = b.s;
	while (x && (k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN || !IS(x, "draw:page") || !(v = att(x, "draw:master-page-name")))
			continue;
		if (is_used(v))
			continue;
		buf_add(&b, v, -1);
		buf_add(&b, "\n", 1);
		used = b.s;
	}
	xml_close(x);
	if (b.n == 1) {
		buf_free(&b);
		used = NULL;
	}
}

struct mastername {
	struct mastername *next;
	char *name;
	int m;
};
static struct mastername *masternames;
/* the ones a slide shows only when it says so */
static struct shape *feet[200];
static int foot_of[200], nfeet;

static void read_master(struct xml *x)
{
	const char *name = att(x, "style:name"), *v;
	struct mastername *q;
	const struct rough *r;
	struct drawn d;
	struct rough *g;
	char t[230];
	int k, i;

	if (!name || (used && !is_used(name))) {
		xml_skip(x);
		return;
	}
	g = rough_find('g', att(x, "style:page-layout-name"), 2);
	if (g && g->p.tab[0] > 1000 && g->p.tab[1] > 1000 && !deck.nm) {
		deck.w = g->p.tab[0];
		deck.h = g->p.tab[1];
	}
	v = att(x, "style:display-name");
	M = master_usual(v ? v : name);
	r = rough_find('D', att(x, "draw:style-name"), 2);
	d = drawn_of(r, 0);
	if (!(d.mask & D_FILL) || d.fill == FL_NONE) {
		snprintf(t, sizeof(t), "%s-background", name);
		if ((r = rough_find('S', t, 0)))
			d = drawn_of(r, 0);
	}
	fill_of(&d, &M->back);
	if (M->back.kind == FL_NONE) {
		M->back.kind = FL_PLAIN;
		M->back.a = 0xFFFFFF;
	}
	under_all = &M->back;
	q = xalloc(sizeof(*q));
	q->name = xstrdup(name);
	q->next = masternames;
	q->m = deck.nm;
	masternames = q;
	/* what the styles say, for a master without a subtitle's place */
	now_master = 1;
	while ((k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			break;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "presentation:notes"))
			xml_skip(x);
		else
			shape(x);
	}
	now_master = 0;
	snprintf(t, sizeof(t), "%s-subtitle", q->name);
	if ((now_style = rough_find('S', t, 0))) {
		*outline = 0;
		odf_usual = NULL;
		for (k = 0; k < 5; k++) {
			base(0, &M->sub.v[k].p, &M->sub.v[k].l);
			M->sub.v[k].p.level = k;
		}
	}
	M->text = M->body.v[0].l.colour;
	/* one of the designs here: what no .odp can say */
	for (k = 0; k < ndesigns; k++)
		if (!strcmp(M->name, design_names[k])) {
			struct master *own = design_make(k);

			memcpy(M->accent, own->accent, sizeof(M->accent));
			M->text = own->text;
			for (i = 0; i < 2; i++) {
				struct holder *to = i ? &M->sub : &M->big, *h = i ? &own->sub : &own->big;

				*to = *h;
			}
			master_free(own);
		}
	/* number, date and footer */
	for (k = 0; k < M->n; k++) {
		struct shape *s = M->s[k];

		if (s->role < R_NUMBER)
			continue;
		if (nfeet < 200) {
			feet[nfeet] = s;
			foot_of[nfeet++] = deck.nm;
		} else {
			shape_free(s);
		}
		memmove(M->s + k, M->s + k + 1, (--M->n - k) * sizeof(*M->s));
		k--;
	}
	deck_add_master(M);
}

static void read_page(struct xml *x)
{
	const char *v = att(x, "draw:master-page-name");
	struct mastername *q;
	struct drawn d = drawn_of(rough_find('D', att(x, "draw:style-name"), 1), 0);
	struct decl *f;
	char *foot = NULL, *date = NULL;
	int k, i, first = 1;

	for (q = masternames; q && !is(v, q->name); q = q->next)
		;
	if (!deck.nm)
		deck_add_master(master_usual("Default"));
	S = slide_new(q ? q->m : 0);
	M = deck.m[S->master];
	v = att(x, "draw:name");
	S->name = v && *v && strncmp(v, "page", 4) ? xstrdup(v) : NULL;
	under_all = &M->back;
	if (d.mask & D_FILL && d.fill != FL_NONE) {
		fill_of(&d, &S->back);
		if (S->back.kind == FL_NONE)
			S->back.kind = FL_AS_MASTER;
		else
			under_all = &S->back;
	} else if (!d.ground) {
		S->back.kind = FL_PLAIN;
		S->back.a = 0xFFFFFF;
	}
	S->bare = !d.objects;
	S->hidden = d.hidden;
	for (f = decls; f; f = f->next) {
		if (f->kind == 'f' && is(att(x, "presentation:use-footer-name"), f->name))
			foot = f->text;
		if (f->kind == 'd' && is(att(x, "presentation:use-date-time-name"), f->name))
			date = f->text;
	}
	while ((k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			break;
		if (k != XML_OPEN)
			continue;
		if (first && d.objects) {	/* under the slide's own */
			first = 0;
			for (i = 0; i < nfeet; i++) {
				struct shape *s;
				int role = feet[i]->role;
				char *t = role == R_FOOT ? foot : role == R_DATE ? date : NULL;

				if (foot_of[i] != S->master ||
				    !(role == R_NUMBER ? d.number : role == R_DATE ? d.date : d.foot) ||
				    (role != R_NUMBER && (!t || !*t)))
					continue;
				s = shape_copy(feet[i]);
				s->id = new_id();
				if (t && s->t.n) {
					struct para *p = para_new(s->t.p[0]->par, s->t.p[0]->r[0].look);
					struct look l = looks[p->r[0].look];

					l.obj = l.link = 0;
					p->r[0].look = look_id(&l);
					para_add(p, t, -1, p->r[0].look);
					story_free(&s->t);
					story_add(&s->t, p);
				}
				slide_add(S, s);
			}
		}
		if (IS(x, "presentation:notes"))
			read_notes(x);
		else
			shape(x);
	}
	deck_add(S);
	S = NULL;
}

static void read_file(const char *name)
{
	struct xml *x = xml_open(odf_zip, name);
	int k;

	if (!x)
		return;
	while ((k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (IS(x, "style:font-face"))
			odf_font(x);
		else if (IS(x, "office:styles"))
			odf_styles(x, 0);
		else if (IS(x, "office:automatic-styles"))
			odf_styles(x, 1);
		else if (IS(x, "style:master-page"))
			read_master(x);
		else if (IS(x, "draw:page"))
			read_page(x);
		else if (IS(x, "presentation:footer-decl"))
			read_decl(x, 'f');
		else if (IS(x, "presentation:date-time-decl"))
			read_decl(x, 'd');
		else if (IS(x, "office:scripts") || IS(x, "office:meta") ||
			 IS(x, "office:settings") || IS(x, "style:handout-master") ||
			 IS(x, "presentation:settings") || IS(x, "draw:layer-set"))
			xml_skip(x);
	}
	xml_close(x);
}

/* Letters without a colour of their own are black or white, whichever can be
 * read on what is under them. */
static int light(int rgb)
{
	return (rgb >> 16 & 255) * 3 + (rgb >> 8 & 255) * 6 + (rgb & 255) > 1280;
}

static void colour_text(struct story *t, const struct fill *on)
{
	int i, k;

	for (i = 0; i < t->n; i++)
		for (k = 0; k < t->p[i]->nr; k++) {
			struct look l = looks[t->p[i]->r[k].look];

			if (l.colour != NO_COLOUR)
				continue;
			l.colour = light(mean(on)) ? 0 : 0xFFFFFF;
			t->p[i]->r[k].look = look_id(&l);
		}
}

static void colour_shapes(struct shape **s, int n, const struct fill *on)
{
	int i, k;

	for (i = 0; i < n; i++) {
		const struct fill *f = &s[i]->fill;

		colour_text(&s[i]->t, f->kind == FL_NONE || f->clear > 50 ? on : f);
		for (k = 0; s[i]->grid && k < s[i]->grid->rows * s[i]->grid->cols; k++) {
			struct gcell *q = &s[i]->grid->cell[k];

			struct fill own = { .kind = FL_PLAIN, .a = q->back };

			colour_text(&q->t, q->back == NO_COLOUR ? on : &own);
		}
	}
}

static void colours(void)
{
	int i, k;

	for (i = 0; i < deck.nm; i++) {
		struct master *m = deck.m[i];
		int c = -1;

		colour_shapes(m->s, m->n, &m->back);
		for (k = 0; k < 5; k++) {
			struct look *l[4] = { &m->title.v[k].l, &m->body.v[k].l, &m->big.v[k].l, &m->sub.v[k].l };
			int j;

			for (j = 0; j < 4; j++) {
				if (l[j]->colour != NO_COLOUR)
					continue;
				if (c < 0)
					c = light(mean(&m->back)) ? 0 : 0xFFFFFF;
				l[j]->colour = c;
			}
		}
		if (m->text == NO_COLOUR)
			m->text = light(mean(&m->back)) ? 0 : 0xFFFFFF;
	}
	for (i = 0; i < deck.n; i++) {
		struct slide *s = deck.s[i];

		colour_shapes(s->s, s->n, s->back.kind == FL_AS_MASTER ?
			      &deck.m[s->master]->back : &s->back);
	}
}

int odp_read(const char *path)
{
	int i;

	if (!odf_begin(path))
		return 0;
	deck_new();
	odf_more = more;
	odf_ground = ground;
	odf_base = base;
	odf_inside = inside;
	nfeet = 0;
	link_now = 0;
	find_used();
	read_file("styles.xml");
	read_file("content.xml");
	odf_more = NULL;
	odf_ground = NULL;
	odf_base = NULL;
	odf_inside = NULL;
	odf_usual = NULL;
	now_style = NULL;
	for (i = 0; i < nfeet; i++)
		shape_free(feet[i]);
	while (masternames) {
		struct mastername *q = masternames;

		masternames = q->next;
		free(q->name);
		free(q);
	}
	while (decls) {
		struct decl *q = decls;

		decls = q->next;
		free(q->name);
		free(q->text);
		free(q);
	}
	free(used);
	used = NULL;
	free(G.f);
	memset(&G, 0, sizeof(G));
	grounds_free();
	patterns_free();
	odf_end();
	if (!deck.nm)
		deck_add_master(master_usual("Default"));
	colours();
	if (!deck.n)
		deck_add(layout_make(LY_TITLE, 0));
	return 1;
}
