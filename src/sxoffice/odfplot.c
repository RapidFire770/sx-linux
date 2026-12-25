/*
 * odfplot.c - reading a chart out of an .odp (plot.h). It is a document in
 * the document: its styles, what the chart is made of, and a table with the
 * numbers, at which the chart's parts point by its cells' names.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "odf.h"
#include "plot.h"

#define MOST		60		/* series */

struct cstyle {
	struct cstyle *next;
	char *name;
	int fill, line;			/* colours, or NO_COLOUR */
	int text, size;
	char *font;
	uchar stacked, vertical, numbers, dots, bare;
};
struct span {				/* cells of the table; r0 -1: none */
	int r0, c0, r1, c1;
};
struct one {				/* a series */
	struct span v, name, x;
	const struct cstyle *st;
	int *rgb;			/* of its points */
	int n;
};

static struct cstyle *cstyles;
static struct { char *t; double v; } *cell;
static int rows, cols;
static struct one one[MOST];
static int ns;

static const struct cstyle *style(const char *name)
{
	static const struct cstyle none = { NULL, NULL, NO_COLOUR, NO_COLOUR, NO_COLOUR, 0, NULL,
					   0, 0, 0, 0, 0 };
	const struct cstyle *s;

	for (s = cstyles; s && name; s = s->next)
		if (!strcmp(s->name, name))
			return s;
	return &none;
}

static int colour(const char *v)
{
	return v && *v == '#' ? (int)strtol(v + 1, NULL, 16) & 0xFFFFFF : NO_COLOUR;
}

static struct cstyle *add(const char *name)
{
	struct cstyle *s = xalloc(sizeof(*s));

	s->name = xstrdup(name);
	s->fill = s->line = s->text = NO_COLOUR;
	s->next = cstyles;
	cstyles = s;
	return s;
}

/* the blends have names too, and are in a part of their own: one colour each */
static void read_blends(const char *part)
{
	struct xml *x = zip_has(odf_zip, part) ? xml_open(odf_zip, part) : NULL;
	int k, a, b;

	while (x && (k = xml_next(x)) != XML_END)
		if (k == XML_OPEN && IS(x, "draw:gradient") && att(x, "draw:name")) {
			a = colour(att(x, "draw:start-color"));
			b = colour(att(x, "draw:end-color"));
			if (a != NO_COLOUR && b != NO_COLOUR)
				add(att(x, "draw:name"))->fill = ((a >> 1) & 0x7F7F7F) + ((b >> 1) & 0x7F7F7F);
		}
	if (x)
		xml_close(x);
}

static void read_style(struct xml *x)
{
	struct cstyle *s;
	int d = 1, k;

	if (!att(x, "style:name")) {
		xml_skip(x);
		return;
	}
	s = add(att(x, "style:name"));
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "style:chart-properties")) {
			const char *v = att(x, "chart:data-label-number");

			s->stacked = is(att(x, "chart:percentage"), "true") ? 2 :
				is(att(x, "chart:stacked"), "true");
			s->vertical = is(att(x, "chart:vertical"), "true");
			s->numbers = is(v, "percentage") ? 2 : is(v, "value") || is(v, "value-and-percentage");
			v = att(x, "chart:symbol-type");
			s->dots = v && strcmp(v, "none");
			s->bare = is(att(x, "chart:lines"), "false");
		} else if (IS(x, "style:graphic-properties")) {
			if (!is(att(x, "draw:fill"), "none"))
				s->fill = colour(att(x, "draw:fill-color"));
			if (!att(x, "draw:fill") || is(att(x, "draw:fill"), "gradient")) {
				k = style(att(x, "draw:fill-gradient-name"))->fill;
				if (k != NO_COLOUR)
					s->fill = k;
				k = XML_OPEN;
			}
			if (is(att(x, "draw:stroke"), "none"))
				s->bare = 1;
			else
				s->line = colour(att(x, "svg:stroke-color"));
		} else if (IS(x, "style:text-properties")) {
			const char *f = att(x, "fo:font-family");

			s->text = colour(att(x, "fo:color"));
			if (att(x, "fo:font-size"))
				s->size = (int)(atof(att(x, "fo:font-size")) * 2 + .5);
			if (f && !s->font) {
				s->font = xstrdup(*f == '\'' ? f + 1 : f);
				s->font[strcspn(s->font, "';,")] = 0;
			}
		}
	}
}

/* "local-table.$B$2:.$B$5" */
static struct span span_of(const char *s)
{
	struct span a = { -1, 0, 0, 0 };
	int k, at[2][2];

	for (k = 0; s && k < 2; k++) {
		int c = 0, r = 0;

		if (strchr(s, '.'))
			s = strchr(s, '.') + 1;
		s += *s == '$';
		for (; *s >= 'A' && *s <= 'Z'; s++)
			c = c * 26 + *s - 'A' + 1;
		s += *s == '$';
		for (; *s >= '0' && *s <= '9' && r < 100000; s++)
			r = r * 10 + *s - '0';
		if (!c || !r || c > 1000)
			return a;
		at[k][0] = r - 1;
		at[k][1] = c - 1;
		if (!k && *s != ':') {
			at[1][0] = at[0][0];
			at[1][1] = at[0][1];
			break;
		}
		s++;
	}
	if (s) {
		a.r0 = at[0][0];
		a.c0 = at[0][1];
		a.r1 = at[1][0];
		a.c1 = at[1][1];
	}
	return a;
}

static int count(const struct span *a)
{
	return a->r0 < 0 || a->r1 < a->r0 || a->c1 < a->c0 ? 0 :
		a->r1 > a->r0 ? a->r1 - a->r0 + 1 : a->c1 - a->c0 + 1;
}

/* which cell is the i-th one, or -1 */
static int nth(const struct span *a, int i)
{
	int r = a->r0, c = a->c0;

	if (i >= count(a))
		return -1;
	*(a->r1 > a->r0 ? &r : &c) += i;
	return r < rows && c < cols ? r * cols + c : -1;
}

static void read_text(struct xml *x, struct buf *b)
{
	int d = 1, k;

	b->n = 0;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k == XML_TEXT)
			buf_add(b, x->text.s, x->text.n);
		else if (k == XML_OPEN && IS(x, "text:p") && b->n)
			buf_add(b, " ", 1);
	}
	buf_add(b, "", 1);
}

static void read_series(struct xml *x)
{
	int d = 1, k;
	struct one *o = &one[ns++];

	memset(o, 0, sizeof(*o));
	o->st = style(att(x, "chart:style-name"));
	o->v = span_of(att(x, "chart:values-cell-range-address"));
	o->name = span_of(att(x, "chart:label-cell-address"));
	o->x.r0 = -1;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "chart:domain") && o->x.r0 < 0) {
			o->x = span_of(att(x, "table:cell-range-address"));
		} else if (IS(x, "chart:data-point")) {
			const char *v = att(x, "chart:repeated");
			int n = v ? atoi(v) : 1;

			for (; n > 0 && o->n < 1000; n--) {
				if (!(o->n & 31))
					o->rgb = xrealloc(o->rgb, (o->n + 32) * sizeof(int));
				o->rgb[o->n++] = style(att(x, "chart:style-name"))->fill;
			}
		}
	}
}

struct plot *odf_plot(const char *folder)
{
	static const int usual[12] = {
		0x004586, 0xFF420E, 0xFFD320, 0x579D1C, 0x7E0021, 0x83CAFF,
		0x314004, 0xAECF00, 0x4B1F6F, 0xFF950E, 0xC5000B, 0x0084D1
	};
	char name[200];
	struct xml *x;
	struct plot *p;
	const struct cstyle *look = NULL;
	struct span cats = { -1, 0, 0, 0 };
	struct buf b = { 0 };
	int k, i, s, c = 0, np = 0, table = 0, cap = 0, wide = 0, letters = NO_COLOUR;

	if (!folder || strlen(folder) > 150)
		return NULL;
	if (!strncmp(folder, "./", 2))
		folder += 2;
	snprintf(name, sizeof(name), "%s/content.xml", folder);
	x = zip_has(odf_zip, name) ? xml_open(odf_zip, name) : NULL;
	if (!x)
		return NULL;
	snprintf(name, sizeof(name), "%s/styles.xml", folder);
	read_blends(name);
	p = NULL;
	ns = rows = cols = 0;
	while ((k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE && IS(x, "table:table"))
			table = 0;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "style:style")) {
			read_style(x);
		} else if (IS(x, "chart:chart")) {
			const char *v = att(x, "chart:class");

			if (!v)
				break;
			v = strchr(v, ':') ? strchr(v, ':') + 1 : v;
			p = plot_new(!strcmp(v, "bar") ? PL_COLUMN : !strcmp(v, "area") ? PL_AREA :
				     !strcmp(v, "circle") || !strcmp(v, "ring") ? PL_PIE :
				     !strcmp(v, "scatter") || !strcmp(v, "bubble") ? PL_XY : PL_LINE, 0, 0);
			p->hollow = !strcmp(v, "ring");
			p->joined = !strcmp(v, "scatter");
			p->legend = 0;
		} else if (!p) {
			continue;
		} else if (IS(x, "chart:title")) {
			read_text(x, &b);
			free(p->title);
			p->title = xstrdup(b.s);
		} else if (IS(x, "chart:legend")) {
			p->legend = 1;
			look = style(att(x, "chart:style-name"));
		} else if (IS(x, "chart:plot-area")) {
			const struct cstyle *t = style(att(x, "chart:style-name"));

			if (p->kind == PL_COLUMN && t->vertical)
				p->kind = PL_BAR;
			p->stacked = t->stacked;
			p->dots = t->dots;
			p->joined = p->joined && !t->bare;
			p->numbers = t->numbers;
		} else if (IS(x, "chart:categories")) {
			cats = span_of(att(x, "table:cell-range-address"));
		} else if (IS(x, "chart:axis") && (!look || !look->size)) {
			look = style(att(x, "chart:style-name"));
		} else if (IS(x, "chart:series") && ns < MOST) {
			read_series(x);
		} else if (IS(x, "table:table")) {
			table = 1;
			rows = 0;
		} else if (table && IS(x, "table:table-row")) {
			if (rows > 2000)
				break;
			rows++;
			c = 0;
		} else if (table && rows && IS(x, "table:table-cell")) {
			double v = att(x, "office:value") ? atof(att(x, "office:value")) : NAN;
			int pc = is(att(x, "office:value-type"), "percentage");

			if (rows == 1)
				wide = cols = c + 1;
			read_text(x, &b);
			if (c >= wide || c > 200)
				continue;
			if (rows * wide > cap) {
				i = cap;
				cap = (rows + 20) * wide + 200;
				cell = xrealloc(cell, cap * sizeof(*cell));
				for (; i < cap; i++) {
					cell[i].t = NULL;
					cell[i].v = NAN;
				}
			}
			/* the first row says how wide it is: those cells come one by one */
			i = (rows - 1) * wide + c++;
			free(cell[i].t);
			cell[i].t = xstrdup(b.s);
			cell[i].v = v;
			if (pc)
				p->percent = 1;
		}
	}
	xml_close(x);
	for (s = 0; s < ns; s++)
		if (count(&one[s].v) > np)
			np = count(&one[s].v);
	if (p && ns && np) {
		plot_bigger(p, ns, np);
		for (i = 0; ns == 1 && i < one[0].n; i++)
			p->by_point |= one[0].rgb[i] != NO_COLOUR && one[0].rgb[i] != one[0].st->fill;
		p->by_point |= p->kind == PL_PIE;
		for (s = 0; s < p->ns; s++) {
			const struct one *o = &one[s];
			const struct span *q = o->x.r0 >= 0 ? &o->x : &one[0].x;

			i = nth(&o->name, 0);
			p->name[s] = i >= 0 && cell[i].t ? xstrdup(cell[i].t) : NULL;
			for (i = 0; i < p->np; i++) {
				k = nth(&o->v, i);
				p->v[s * p->np + i] = k < 0 ? NAN : cell[k].v;
				k = nth(q, i);
				p->x[s * p->np + i] = k < 0 ? NAN : cell[k].v;
			}
			if (!p->by_point)
				p->rgb[s] = (p->kind == PL_LINE || p->kind == PL_XY) &&
					o->st->line != NO_COLOUR ? o->st->line : o->st->fill;
			p->dots |= o->st->dots;
			if (o->st->numbers)
				p->numbers = o->st->numbers;
			if (letters == NO_COLOUR)
				letters = o->st->text;
		}
		for (i = 0; i < p->np; i++) {
			k = nth(&cats, i);
			p->cat[i] = k >= 0 && cell[k].t ? xstrdup(cell[k].t) : NULL;
			if (p->by_point)
				p->rgb[i] = i < one[0].n && one[0].rgb[i] != NO_COLOUR ? one[0].rgb[i] :
					p->kind == PL_PIE ? NO_COLOUR : one[0].st->fill;
		}
		for (i = 0; i < (p->by_point ? p->np : p->ns); i++)
			if (p->rgb[i] == NO_COLOUR)
				p->rgb[i] = usual[i % 12];
		p->text = look && look->text != NO_COLOUR ? look->text : 0;
		p->size = look ? look->size : 0;
		p->font = font_id(look && look->font ? look->font : family_name[F_SANS]);
	} else {
		plot_free(p);
		p = NULL;
	}
	for (i = 0; i < cap; i++)
		free(cell[i].t);
	free(cell);
	cell = NULL;
	for (s = 0; s < ns; s++)
		free(one[s].rgb);
	while (cstyles) {
		struct cstyle *t = cstyles;

		cstyles = t->next;
		free(t->name);
		free(t->font);
		free(t);
	}
	buf_free(&b);
	return p;
}
