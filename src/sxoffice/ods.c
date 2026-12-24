/*
 * ods.c - reading and writing LibreOffice's spreadsheets (.ods).
 *
 * Such a file is a zip: styles.xml has the usual look and the paper,
 * content.xml the looks of the cells and then the sheets, row by row, and
 * each chart is a small document of its own. A number format is a style too,
 * spelled out as XML; here it becomes a code as Excel writes it, and back.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "book.h"
#include "format.h"

#define INDENT	200			/* twips a step */

static struct zip *z;

static const char *att(struct xml *x, const char *n)
{
	return xml_att(x, n);
}

static int is(const char *a, const char *b)
{
	return a && !strcmp(a, b);
}

static int num_att(struct xml *x, const char *n, int usual)
{
	const char *v = att(x, n);

	int k = v ? atoi(v) : usual;

	return k > 100000000 ? 100000000 : k < -100000000 ? -100000000 : k;
}

/* ---------- looks ---------- */

struct look {				/* a style as the file has it */
	struct look *next;		/* of the same hash */
	char *name, *parent, *data;
	int kind;			/* c cell, k column, r row, t table */
	int mask, id;			/* id: in xfs[], -1 not yet */
	struct xf x;
	int size, best, brk;		/* a width or height */
	int hidden;
	char *page;			/* a table's */
};
#define NLOOK	256
static struct look *looks[NLOOK];
static struct look usual;		/* what the file's default style says */

static struct look **look_slot(int kind, const char *name)
{
	u32 h = kind;

	while (*name)
		h = h * 33 + (uchar)*name++;
	return &looks[h & (NLOOK - 1)];
}

static struct look *look_find(int kind, const char *name)
{
	struct look *l = name ? *look_slot(kind, name) : NULL;

	while (l && (l->kind != kind || strcmp(l->name, name)))
		l = l->next;
	return l;
}

struct numfmt {				/* a number style */
	struct numfmt *next;
	char *name;
	struct buf code;
	int nmap, id;			/* id: -1, it isn't put together yet */
	struct {
		char *cond, *name;
	} map[4];
};
static struct numfmt *numfmts;

static struct numfmt *numfmt_find(const char *name)
{
	struct numfmt *f;

	for (f = numfmts; f && strcmp(f->name, name); f = f->next)
		;
	return f;
}

static struct face_name {
	struct face_name *next;
	char *name, *family;
} *faces;

static struct paper {			/* a page layout or a master page */
	struct paper *next;
	char *name, *layout;
	int landscape, fit, a4, grid, heads;
} *papers;

static void looks_free(void)
{
	struct look *l;
	struct numfmt *f;
	struct face_name *a;
	struct paper *p;
	int i;

	for (i = 0; i < NLOOK; i++)
		while ((l = looks[i])) {
			looks[i] = l->next;
			free(l->name);
			free(l->parent);
			free(l->data);
			free(l->page);
			free(l);
		}
	while ((f = numfmts)) {
		numfmts = f->next;
		for (i = 0; i < f->nmap; i++) {
			free(f->map[i].cond);
			free(f->map[i].name);
		}
		free(f->name);
		buf_free(&f->code);
		free(f);
	}
	while ((a = faces)) {
		faces = a->next;
		free(a->name);
		free(a->family);
		free(a);
	}
	while ((p = papers)) {
		papers = p->next;
		free(p->name);
		free(p->layout);
		free(p);
	}
}

/* ---------- number formats, read ---------- */

static void add_text(struct buf *b, const char *s, int n, int pct)
{
	int i, plain = 1;

	for (i = 0; i < n; i++)
		if (!strchr("$-+/():!^&'~{}<>= ", s[i]) && !(pct && s[i] == '%'))
			plain = 0;
	if (plain && n < 4) {
		buf_add(b, s, n);
	} else if (n == 1 || memchr(s, '"', n)) {
		for (i = 0; i < n; i++) {
			if ((s[i] & 0xC0) != 0x80)
				buf_add(b, "\\", 1);
			buf_add(b, s + i, 1);
		}
	} else if (n) {
		buf_add(b, "\"", 1);
		buf_add(b, s, n);
		buf_add(b, "\"", 1);
	}
}

static void add_many(struct buf *b, const char *s, int n)
{
	/* no more than a damaged file's nonsense */
	for (n = n > 1000 ? 1000 : n; n > 0; n--)
		buf_add(b, s, 1);
}

/* the text up to the element's end; t.s is never NULL */
static void text_in(struct xml *x, struct buf *t)
{
	int d = 1, k;

	t->n = 0;
	buf_add(t, "", 0);
	x->space = 1;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k == XML_TEXT)
			buf_add(t, x->text.s, x->text.n);
	}
	x->space = 0;
}

/* number:number and what is in it */
static void read_number(struct xml *x, struct buf *b, int kind)
{
	const char *v = att(x, "number:decimal-places");
	int places = v ? atoi(v) : -1, least = num_att(x, "number:min-decimal-places", places);
	int whole = num_att(x, "number:min-integer-digits", 0), i, n, k;
	int group = is(att(x, "number:grouping"), "true");
	int edigits = num_att(x, "number:min-exponent-digits", 2);
	int step = num_att(x, "number:exponent-interval", 1);
	int plus = !is(att(x, "number:forced-exponent-sign"), "false");
	double factor = (v = att(x, "number:display-factor")) ? atof(v) : 1;
	struct { int at; struct buf s; } in[4];
	int nin = 0, d = 1;

	memset(in, 0, sizeof(in));
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_OPEN && IS(x, "number:embedded-text") && nin < 4) {
			in[nin].at = num_att(x, "number:position", 0);
			text_in(x, &in[nin++].s);
			continue;
		}
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
	}
	places = places > 20 ? 20 : places;
	whole = whole > 30 ? 30 : whole;
	if (places < 0 && !group && !kind && whole <= 1 && !nin) {
		buf_add(b, "General", 7);
		return;
	}
	n = group && whole < 4 ? 4 : whole ? whole : 1;
	if (step > n)
		n = step > 9 ? 9 : step;
	for (k = 0; k < nin; k++)
		if (in[k].at >= n && in[k].at < 30)
			n = in[k].at + 1;
	for (i = n; i > 0; i--) {
		for (k = 0; k < nin; k++)
			if (in[k].at == i && i < n)
				add_text(b, in[k].s.s, in[k].s.n, 0);
		buf_add(b, i <= whole ? "0" : "#", 1);
		if (group && i > 1 && i % 3 == 1)
			buf_add(b, ",", 1);
	}
	for (k = 0; k < nin; k++)
		buf_free(&in[k].s);
	for (; factor > 1; factor /= 1000)
		buf_add(b, ",", 1);
	if (places > 0) {
		buf_add(b, ".", 1);
		add_many(b, "0", least > places ? places : least);
		add_many(b, "#", places - least);
	}
	if (kind == 'e') {
		buf_add(b, plus ? "E+" : "E-", 2);
		add_many(b, "0", edigits > 5 ? 5 : edigits);
	}
}

static void read_numfmt(struct xml *x)
{
	struct numfmt *f = xalloc(sizeof(*f));
	struct buf t = { 0 }, c = { 0 };
	struct buf *b = &f->code;
	const char *v = att(x, "style:name");
	int pct = IS(x, "number:percentage-style"), i;
	int all = is(att(x, "number:truncate-on-overflow"), "false");
	static const struct { const char *name; int rgb; } colours[] = {
		{ "[Black]", 0 }, { "[Blue]", 0x0000FF }, { "[Cyan]", 0x00FFFF },
		{ "[Green]", 0x00FF00 }, { "[Green]", 0x008000 }, { "[Magenta]", 0xFF00FF },
		{ "[Red]", 0xFF0000 }, { "[White]", 0xFFFFFF }, { "[Yellow]", 0xFFFF00 }
	};

	f->name = xstrdup(v ? v : "");
	f->id = -1;
	f->next = numfmts;
	numfmts = f;
	buf_add(b, "", 0);
	for (;;) {
		int k = xml_next(x), wide;
		const char *n;

		if (k == XML_END || (k == XML_CLOSE && !strncmp(x->name, "number:", 7) &&
				     strstr(x->name, "-style")))
			break;
		if (k != XML_OPEN)
			continue;
		wide = is(att(x, "number:style"), "long");
		if (IS(x, "style:text-properties")) {
			int rgb = hex_colour(att(x, "fo:color"));

			for (i = 0; i < 9; i++)
				if (colours[i].rgb == rgb) {
					buf_add(b, colours[i].name, -1);
					break;
				}
			continue;
		}
		if (IS(x, "style:map")) {
			const char *q = att(x, "style:condition");

			v = att(x, "style:apply-style-name");
			if (q && v && f->nmap < 4 && !strncmp(q, "value()", 7)) {
				f->map[f->nmap].cond = xstrdup(q + 7);
				f->map[f->nmap++].name = xstrdup(v);
			}
			continue;
		}
		if (strncmp(x->name, "number:", 7))
			continue;
		n = x->name + 7;
		if (!strcmp(n, "text")) {
			text_in(x, &t);
			add_text(b, t.s, t.n, pct);
		} else if (!strcmp(n, "fill-character")) {
			xml_skip(x);
		} else if (!strcmp(n, "currency-symbol")) {
			const char *land = att(x, "number:country");
			int us = is(land, "US");

			text_in(x, &t);
			buf_add(&c, "[$", 2);
			buf_add(&c, t.s, t.n);
			buf_add(&c, us ? "-409]" : "]", -1);
			buf_add(b, c.s, c.n);
			c.n = 0;
		} else if (!strcmp(n, "number")) {
			read_number(x, b, 0);
		} else if (!strcmp(n, "scientific-number")) {
			read_number(x, b, 'e');
		} else if (!strcmp(n, "fraction")) {
			int whole = att(x, "number:min-integer-digits") != NULL;
			int above = num_att(x, "number:min-numerator-digits", 1);
			int below = num_att(x, "number:min-denominator-digits", 1);

			if (whole)
				buf_add(b, "# ", 2);
			add_many(b, "?", above);
			buf_add(b, "/", 1);
			if ((v = att(x, "number:denominator-value")))
				buf_add(b, v, -1);
			else
				add_many(b, "?", below);
		} else if (!strcmp(n, "text-content")) {
			buf_add(b, "@", 1);
		} else if (!strcmp(n, "boolean")) {
			buf_add(b, "General", 7);
		} else if (!strcmp(n, "year")) {
			buf_add(b, wide ? "yyyy" : "yy", -1);
		} else if (!strcmp(n, "month")) {
			buf_add(b, is(att(x, "number:textual"), "true") ? wide ? "mmmm" : "mmm" :
				wide ? "mm" : "m", -1);
		} else if (!strcmp(n, "day")) {
			buf_add(b, wide ? "dd" : "d", -1);
		} else if (!strcmp(n, "day-of-week")) {
			buf_add(b, wide ? "dddd" : "ddd", -1);
		} else if (!strcmp(n, "hours") || !strcmp(n, "minutes") || !strcmp(n, "seconds")) {
			char o[8] = { n[0], n[0], 0 };

			if (!wide)
				o[1] = 0;
			if (all)
				buf_add(b, "[", 1);
			buf_add(b, o, -1);
			if (all)
				buf_add(b, "]", 1);
			all = 0;		/* only the first one */
			i = num_att(x, "number:decimal-places", 0);
			if (i > 0) {
				buf_add(b, ".", 1);
				add_many(b, "0", i > 6 ? 6 : i);
			}
		} else if (!strcmp(n, "am-pm")) {
			buf_add(b, "AM/PM", 5);
		}
	}
	buf_free(&t);
	buf_free(&c);
}

static int numfmt_id(const char *name)
{
	struct numfmt *f = numfmt_find(name), *m;
	struct buf b = { 0 };
	int i, usual_way;

	if (!f)
		return 0;
	if (f->id >= 0)
		return f->id;
	/* above, below, nothing: then no conditions need to be written */
	usual_way = (f->nmap == 1 && !strcmp(f->map[0].cond, ">=0")) ||
		(f->nmap >= 2 && !strcmp(f->map[0].cond, ">0") && !strcmp(f->map[1].cond, "<0") &&
		 (f->nmap == 2 || (f->nmap == 3 && !strcmp(f->map[2].cond, "=0"))));
	for (i = 0; i < f->nmap; i++) {
		m = numfmt_find(f->map[i].name);
		if (!usual_way) {
			buf_add(&b, "[", 1);
			buf_add(&b, f->map[i].cond, -1);
			buf_add(&b, "]", 1);
		}
		if (m)
			buf_add(&b, m->code.s, m->code.n);
		buf_add(&b, ";", 1);
	}
	buf_add(&b, f->code.s, f->code.n);
	f->id = fmt_id(b.s);
	buf_free(&b);
	return f->id;
}

/* ---------- styles, read ---------- */

static int border(const char *v, int *colour)
{
	const char *c = strchr(v, '#');
	double w = points(v);

	*colour = c ? hex_colour(c) : 0;
	if (*colour == 0)
		*colour = NO_COLOUR;
	if (is(v, "none") || !w || strstr(v, "none"))
		return LN_NONE;
	if (strstr(v, "double"))
		return LN_DOUBLE;
	if (strstr(v, "dotted") || strstr(v, "dash"))
		return LN_DOTS;
	return w >= 45 ? LN_THICK : w >= 28 ? LN_MEDIUM : LN_THIN;
}

static void style_props(struct xml *x, struct look *l)
{
	static const char *const side[] = {
		"fo:border-left", "fo:border-right", "fo:border-top", "fo:border-bottom"
	};
	const char *v;
	int i;

	if (IS(x, "style:text-properties")) {
		struct face_name *f;

		if ((v = att(x, "fo:font-family")) || (v = att(x, "style:font-name"))) {
			char t[80];

			for (f = faces; f && strcmp(f->name, v); f = f->next)
				;
			if (f)
				v = f->family;
			while (*v == '\'' || *v == ' ')
				v++;
			snprintf(t, sizeof(t), "%.*s", (int)strcspn(v, "',;"), v);
			l->x.font = font_num(t);
			l->mask |= X_FONT;
		}
		if ((v = att(x, "fo:font-size")) && !strchr(v, '%') && points(v) > 0) {
			i = (points(v) + 5) / 10;
			l->x.size = i > 200 ? 200 : i;
			l->mask |= X_SIZE;
		}
		if ((v = att(x, "fo:font-weight"))) {
			l->x.bold = is(v, "bold") || atoi(v) >= 600;
			l->mask |= X_BOLD;
		}
		if ((v = att(x, "fo:font-style"))) {
			l->x.italic = !is(v, "normal");
			l->mask |= X_ITALIC;
		}
		if ((v = att(x, "style:text-underline-style"))) {
			l->x.under = !is(v, "none");
			l->mask |= X_UNDER;
		}
		if ((v = att(x, "style:text-line-through-style")) ||
		    (v = att(x, "style:text-line-through-type"))) {
			l->x.strike = !is(v, "none");
			l->mask |= X_STRIKE;
		}
		if ((v = att(x, "fo:color"))) {
			l->x.colour = hex_colour(v);
			if (l->x.colour == 0)
				l->x.colour = NO_COLOUR;
			l->mask |= X_COLOUR;
		}
		if (is(att(x, "style:use-window-font-color"), "true")) {
			l->x.colour = NO_COLOUR;
			l->mask |= X_COLOUR;
		}
	} else if (IS(x, "style:paragraph-properties")) {
		if ((v = att(x, "fo:text-align"))) {
			l->x.halign = is(v, "center") ? H_CENTRE : is(v, "end") || is(v, "right") ?
				H_RIGHT : H_LEFT;
			l->mask |= X_HALIGN;
		}
		if ((v = att(x, "fo:margin-left"))) {
			i = points(v) / INDENT;
			l->x.indent = i < 0 ? 0 : i > 50 ? 50 : i;
			l->mask |= X_INDENT;
		}
	} else if (IS(x, "style:table-cell-properties")) {
		if ((v = att(x, "fo:background-color"))) {
			l->x.back = hex_colour(v);
			l->mask |= X_BACK;
		}
		if ((v = att(x, "style:vertical-align"))) {
			l->x.valign = is(v, "top") ? VA_TOP : is(v, "middle") ? VA_MIDDLE : VA_BOTTOM;
			l->mask |= X_VALIGN;
		}
		if ((v = att(x, "fo:wrap-option"))) {
			l->x.wrap = is(v, "wrap");
			l->mask |= X_WRAP;
		}
		if ((v = att(x, "fo:border"))) {
			for (i = 0; i < 4; i++)
				l->x.line[i] = border(v, &l->x.lcol[i]);
			l->mask |= X_LINES;
		}
		for (i = 0; i < 4; i++)
			if ((v = att(x, side[i]))) {
				l->x.line[i] = border(v, &l->x.lcol[i]);
				l->mask |= X_LINES;
			}
		if (is(att(x, "style:text-align-source"), "value-type"))
			l->brk = 1;		/* the paragraph's place is nothing */
	} else if (IS(x, "style:table-column-properties")) {
		l->size = points(att(x, "style:column-width"));
	} else if (IS(x, "style:table-row-properties")) {
		l->size = points(att(x, "style:row-height"));
		l->best = !is(att(x, "style:use-optimal-row-height"), "false");
	} else if (IS(x, "style:table-properties")) {
		l->hidden = is(att(x, "table:display"), "false");
	}
}

static void read_style(struct xml *x, int plain)
{
	const char *f = att(x, "style:family"), *n = att(x, "style:name"), *v;
	struct look *l, **at;
	int kind = !f ? 0 : !strcmp(f, "table-cell") ? 'c' : !strcmp(f, "table-column") ? 'k' :
		!strcmp(f, "table-row") ? 'r' : !strcmp(f, "table") ? 't' : 0;

	if (plain) {				/* style:default-style */
		if (kind != 'c') {
			xml_skip(x);
			return;
		}
		l = &usual;
	} else if (!kind || !n) {
		xml_skip(x);
		return;
	} else {
		l = xalloc(sizeof(*l));
		l->name = xstrdup(n);
		if ((v = att(x, "style:parent-style-name")))
			l->parent = xstrdup(v);
		if ((v = att(x, "style:data-style-name")))
			l->data = xstrdup(v);
		if ((v = att(x, "style:master-page-name")))
			l->page = xstrdup(v);
		l->kind = kind;
		l->id = -1;
		at = look_slot(kind, n);
		l->next = *at;
		*at = l;
	}
	for (;;) {
		int k = xml_next(x);

		if (k == XML_END || (k == XML_CLOSE && !strncmp(x->name, "style:", 6) &&
				     (IS(x, "style:style") || IS(x, "style:default-style"))))
			break;
		if (k == XML_OPEN) {
			if (IS(x, "style:map")) {
				lose("conditional formats");
				continue;
			}
			style_props(x, l);
		}
	}
	if (l->brk) {
		l->x.halign = H_USUAL;
		l->mask |= X_HALIGN;
	}
}

static void put_over(struct xf *x, const struct look *l)
{
	const struct xf *q = &l->x;
	int m = l->mask, i;

	if (m & X_COLOUR) x->colour = q->colour;
	if (m & X_BACK) x->back = q->back;
	if (m & X_FONT) x->font = q->font;
	if (m & X_SIZE) x->size = q->size;
	if (m & X_BOLD) x->bold = q->bold;
	if (m & X_ITALIC) x->italic = q->italic;
	if (m & X_UNDER) x->under = q->under;
	if (m & X_STRIKE) x->strike = q->strike;
	if (m & X_HALIGN) x->halign = q->halign;
	if (m & X_VALIGN) x->valign = q->valign;
	if (m & X_WRAP) x->wrap = q->wrap;
	if (m & X_INDENT) x->indent = q->indent;
	if (m & X_LINES)
		for (i = 0; i < 4; i++) {
			x->line[i] = q->line[i];
			x->lcol[i] = q->line[i] ? q->lcol[i] : 0;
		}
	if (l->data)
		x->fmt = numfmt_id(l->data);
}

static int look_id(struct look *l, int deep)
{
	struct look *p;
	struct xf x;

	if (!l)
		return 0;
	if (l->id >= 0)
		return l->id;
	p = l->parent && deep < 20 ? look_find('c', l->parent) : NULL;
	memcpy(&x, &xfs[p && p != l ? look_id(p, deep + 1) : 0], sizeof(x));
	put_over(&x, l);
	return l->id = xf_id(&x);
}

static struct paper *paper_find(const char *name)
{
	struct paper *p;

	for (p = papers; p && strcmp(p->name, name); p = p->next)
		;
	return p;
}

/* what stands before the sheets: styles.xml, and the head of content.xml.
 * It ends at where: */
static int read_styles(struct xml *x, const char *where)
{
	struct paper *page = NULL;
	const char *v, *n;
	int k;

	while ((k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (where && IS(x, where))
			return 1;
		if (IS(x, "style:style")) {
			read_style(x, 0);
		} else if (IS(x, "style:default-style")) {
			read_style(x, 1);
		} else if (!strncmp(x->name, "number:", 7) && strstr(x->name, "-style")) {
			read_numfmt(x);
		} else if (IS(x, "style:font-face")) {
			struct face_name *a = xalloc(sizeof(*a));

			v = att(x, "style:name");
			n = att(x, "svg:font-family");
			a->name = xstrdup(v ? v : "");
			a->family = xstrdup(n ? n : a->name);
			a->next = faces;
			faces = a;
		} else if (IS(x, "style:page-layout") || IS(x, "style:master-page")) {
			page = xalloc(sizeof(*page));
			v = att(x, "style:name");
			n = att(x, "style:page-layout-name");
			page->name = xstrdup(v ? v : "");
			if (n)
				page->layout = xstrdup(n);
			page->next = papers;
			papers = page;
		} else if (IS(x, "style:page-layout-properties") && page) {
			int w = points(att(x, "fo:page-width")), h = points(att(x, "fo:page-height"));

			page->landscape = is(att(x, "style:print-orientation"), "landscape");
			if (page->landscape)
				w = h;
			page->a4 = w > 11800 && w < 12000;
			if (is(att(x, "style:scale-to-X"), "1") || is(att(x, "style:scale-to-pages"), "1"))
				page->fit = 1;
			if ((v = att(x, "style:print"))) {
				page->grid = strstr(v, "grid") != NULL;
				page->heads = strstr(v, "headers") != NULL;
			}
		}
	}
	return !where;
}

/* ---------- charts, read ---------- */

static struct wait {			/* until all sheets are there */
	struct wait *next;
	struct sheet *s;
	int row, col, x, y, w, h;	/* row -1: from the sheet's corner */
	char *href;
} *waits;

/* "Sheet1.A1:Sheet1.B2 ..." the first one, from *p on */
static int next_area(const char **p, struct area *a, int *sheet)
{
	const char *s = *p;
	char t[300];
	int n = 0, quoted = 0;

	while (*s == ' ')
		s++;
	for (; *s && (*s != ' ' || quoted) && n < 298; s++) {
		if (*s == '\'')
			quoted ^= 1;
		t[n++] = *s;
	}
	t[n] = 0;
	*p = s;
	return n && read_area(t, a, sheet);
}

static struct cstyle {			/* a chart's styles */
	struct cstyle *next;
	char *name;
	int vertical, stacked, percent, symbols;
} *cstyles;

static void read_chart(struct wait *w)
{
	struct buf name = { 0 }, t = { 0 };
	struct xml *x;
	struct chart c;
	struct chart_parts p;
	struct cstyle *cs;
	const char *v, *h = w->href;
	int k, ok = 0, xy = 0;

	if (!strncmp(h, "./", 2))
		h += 2;
	buf_add(&name, h, -1);
	buf_add(&name, "/content.xml", -1);
	x = xml_open(z, name.s);
	buf_free(&name);
	if (!x) {
		lose("an object of another program");
		return;
	}
	memset(&c, 0, sizeof(c));
	memset(&p, 0, sizeof(p));
	p.c = &c;
	p.sheet = -1;
	p.names.r0 = -1;
	while ((k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (IS(x, "style:style")) {
			cs = xalloc(sizeof(*cs));
			v = att(x, "style:name");
			cs->name = xstrdup(v ? v : "");
			cs->next = cstyles;
			cstyles = cs;
		} else if (IS(x, "style:chart-properties") && cstyles) {
			cstyles->vertical = is(att(x, "chart:vertical"), "true");
			cstyles->stacked = is(att(x, "chart:stacked"), "true");
			cstyles->percent = is(att(x, "chart:percentage"), "true");
		} else if (IS(x, "chart:chart")) {
			v = att(x, "chart:class");
			ok = 1;
			c.kind = is(v, "chart:bar") ? CH_COLUMN : is(v, "chart:line") ? CH_LINE :
				is(v, "chart:area") ? CH_AREA : is(v, "chart:circle") ||
				is(v, "chart:ring") ? CH_PIE : is(v, "chart:scatter") ? CH_XY : -1;
			if (c.kind < 0) {
				lose("a chart of a kind this program doesn't have");
				c.kind = CH_LINE;
			}
			xy = c.kind == CH_XY;
		} else if (IS(x, "chart:title")) {
			text_in(x, &t);
			free(c.title);
			c.title = t.n ? xstrdup(t.s) : NULL;
		} else if (IS(x, "chart:legend")) {
			c.legend = 1;
		} else if (IS(x, "chart:axis")) {
			/* their titles aren't the chart's */
			struct area a;
			int id = -1, d = 1;

			while (d > 0 && (k = xml_next(x)) != XML_END) {
				d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
				if (k == XML_OPEN && IS(x, "chart:categories") &&
				    (v = att(x, "table:cell-range-address")) && next_area(&v, &a, &id))
					p.names = a;
			}
		} else if (IS(x, "chart:plot-area")) {
			v = att(x, "chart:style-name");
			for (cs = cstyles; cs && v && strcmp(cs->name, v); cs = cs->next)
				;
			if (cs && v) {
				if (cs->vertical && c.kind == CH_COLUMN)
					c.kind = CH_BAR;
				c.stacked = cs->stacked || cs->percent;
			}
		} else if (IS(x, "chart:series")) {
			struct area a, b;
			int id = -1, q;
			const char *n = att(x, "chart:label-cell-address");

			v = att(x, "chart:values-cell-range-address");
			if (v && next_area(&v, &a, &id) && id >= 0)
				parts_series(&p, id, &a, n && *n);
			if (xy && p.names.r0 < 0) {
				/* the x values, in a chart:domain */
				while ((q = xml_next(x)) != XML_END && !(q == XML_CLOSE && IS(x, "chart:series")))
					if (q == XML_OPEN && IS(x, "chart:domain") &&
					    (v = att(x, "table:cell-range-address")) &&
					    next_area(&v, &b, &id))
						p.names = b;
			}
		} else if (IS(x, "table:table")) {
			break;
		}
	}
	xml_close(x);
	while ((cs = cstyles)) {
		cstyles = cs->next;
		free(cs->name);
		free(cs);
	}
	buf_free(&t);
	if (ok && p.n) {
		struct chart *n = chart_new(w->s), *next = n->next;
		int id = n->id;

		parts_end(&p);
		*n = c;
		n->next = next;
		n->id = id;
		n->w = w->w > 1000 ? w->w : 7200;
		n->h = w->h > 700 ? w->h : 4000;
		n->row = w->row;
		n->col = w->col;
		n->dx = w->x;
		n->dy = w->y;
		if (w->row < 0) {		/* from the corner: which cell? */
			n->row = n->col = 0;
			while (n->col < MAXCOL - 1 && n->dx >= (k = col_width(w->s, n->col))) {
				n->dx -= k;
				n->col++;
			}
			while (n->row < MAXROW - 1 && n->dy >= (k = row_high(w->s, n->row))) {
				n->dy -= k;
				n->row++;
			}
		}
	} else {
		free(c.title);
		lose("a chart without cells");
	}
}

/* a draw:frame; row -1: it isn't in a cell */
static void read_frame(struct xml *x, struct sheet *s, int row, int col)
{
	struct wait w, **at;
	int k, d = 1;
	const char *v;

	memset(&w, 0, sizeof(w));
	w.s = s;
	w.row = row;
	w.col = col;
	w.x = points(att(x, "svg:x"));
	w.y = points(att(x, "svg:y"));
	w.w = points(att(x, "svg:width"));
	w.h = points(att(x, "svg:height"));
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k == XML_OPEN && IS(x, "draw:object") && (v = att(x, "xlink:href")) && !w.href)
			w.href = xstrdup(v);
	}
	if (!w.href) {
		lose("pictures and drawings");
		return;
	}
	for (at = &waits; *at; at = &(*at)->next)
		;
	*at = xalloc(sizeof(**at));
	**at = w;
}

/* ---------- sheets, read ---------- */

static double read_day(const char *v)
{
	int y = 0, m = 1, d = 1, h = 0, i = 0;
	double s = 0;
	const char *t = strchr(v, 'T');

	sscanf(v, "%d-%d-%d", &y, &m, &d);
	if (m < 1 || m > 12 || d < 1 || d > 31 || y < -9999 || y > 99999)
		return 0;
	if (t) {
		sscanf(t + 1, "%d:%d", &h, &i);
		t = strrchr(t, ':');
		if (t)
			read_num(t + 1, t + strlen(t), &s);
	}
	return date_make(y, m, d) + (h * 3600.0 + i * 60 + s) / 86400;
}

static double read_span(const char *v)		/* PT13H05M00.5S */
{
	double a = 0, all = 0;
	int neg = *v == '-', n;

	for (v += neg; *v; v += n) {
		n = read_num(v, v + strlen(v), &a);
		if (!n) {
			n = 1;
			continue;
		}
		v += n;
		n = *v != 0;
		all += a * (*v == 'H' ? 3600 : *v == 'M' ? 60 : *v == 'D' ? 86400 : *v == 'S');
	}
	return (neg ? -all : all) / 86400;
}

static struct buf words;		/* a cell's text */

/* what is in a cell */
static void read_inside(struct xml *x, struct sheet *s, int row, int col)
{
	int k, had = 0;

	words.n = 0;
	buf_add(&words, "", 0);
	while ((k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE) {
			if (IS(x, "table:table-cell") || IS(x, "table:covered-table-cell"))
				break;
			continue;
		}
		if (k == XML_TEXT) {
			buf_add(&words, x->text.s, x->text.n);
			continue;
		}
		if (IS(x, "text:p") || IS(x, "text:line-break")) {
			if (had || IS(x, "text:line-break"))
				buf_add(&words, "\n", 1);
			had = 1;
		} else if (IS(x, "text:s")) {
			int n = num_att(x, "text:c", 1);

			add_many(&words, " ", n > 1000 ? 1000 : n);
		} else if (IS(x, "text:tab")) {
			buf_add(&words, "\t", 1);
		} else if (IS(x, "text:span")) {
			lose("different letters in one cell");
		} else if (IS(x, "text:a")) {
			lose("links");
		} else if (IS(x, "office:annotation")) {
			lose("comments");
			xml_skip(x);
		} else if (IS(x, "draw:frame")) {
			read_frame(x, s, row, col);
		} else if (!strncmp(x->name, "draw:", 5)) {
			lose("pictures and drawings");
			xml_skip(x);
		} else if (IS(x, "table:detective")) {
			xml_skip(x);
		}
	}
}

struct spot {				/* where the reader is */
	int row, col, rows;		/* rows: the row stands for so many */
	int cols;			/* how many columns are described */
	int rstyle;
};

static void read_cell(struct xml *x, struct sheet *s, struct spot *p)
{
	const char *v = att(x, "table:style-name"), *t = att(x, "office:value-type");
	int n = num_att(x, "table:number-columns-repeated", 1);
	int style = v ? look_id(look_find('c', v), 0) : -1, i, k, type = C_NONE, err = 0;
	int down = num_att(x, "table:number-rows-spanned", 1);
	int over = num_att(x, "table:number-columns-spanned", 1), many = 0;
	double val = 0;
	struct code *code = NULL;
	struct str *str = NULL;

	if (n < 1)
		n = 1;
	if (n > MAXCOL - p->col)
		n = MAXCOL - p->col;
	if (n <= 0) {
		xml_skip(x);
		return;
	}
	if ((v = att(x, "table:formula"))) {
		const char *f = v;
		int how = P_ODS, bad;

		if (!strncmp(v, "msoxl:", 6))
			how = P_XLSX;
		if ((f = strchr(v, '=')))
			f++;
		else
			f = v;
		code = code_read(f, -1, how, s->id, p->row, p->col, &bad);
		if (!code) {
			code = code_raw(f);
			lose("a formula that this program doesn't understand");
		}
		if ((v = att(x, "table:number-matrix-columns-spanned"))) {
			many = atoi(v) > 1 || num_att(x, "table:number-matrix-rows-spanned", 1) > 1;
			if (!(code->flags & CF_RAW))
				code = code_array(code);
			if (many)
				lose("a formula that fills several cells");
		}
	}
	if (t) {
		v = att(x, "office:value");
		if (!strcmp(t, "string")) {
			type = C_STR;
			if (is(att(x, "calcext:value-type"), "error"))
				type = C_ERR;
			else if ((v = att(x, "office:string-value")))
				str = str_new(v, -1);
		} else if (!strcmp(t, "date")) {
			type = C_NUM;
			if ((v = att(x, "office:date-value")))
				val = read_day(v);
		} else if (!strcmp(t, "time")) {
			type = C_NUM;
			if ((v = att(x, "office:time-value")))
				val = read_span(v);
		} else if (!strcmp(t, "boolean")) {
			type = C_BOOL;
			val = is(att(x, "office:boolean-value"), "true");
		} else if (v) {
			type = C_NUM;
			k = *v == '-';
			read_num(v + k, v + strlen(v), &val);
			if (k)
				val = -val;
		}
	}
	read_inside(x, s, p->row, p->col);
	if (type == C_STR && !str)
		str = str_new(words.s, words.n);
	else if (type == C_ERR)
		err = err_of(words.s, words.n);
	if (type == C_ERR && !err)
		err = !strncmp(words.s, "Err:", 4) ? atoi(words.s + 4) == 522 ? ERR_LOOP : ERR_NUM : ERR_VALUE;
	if (str)
		str = str_keep(str);
	if (type == C_NONE && !code) {
		/* nothing but a look: of the row, or of these cells */
		if (style >= 0 && n > 1 && p->col + n >= 1024 && p->col + n >= p->cols) {
			if (style != p->rstyle && p->rows < 1000)
				p->rstyle = style;
			p->col += n;
			return;
		}
		for (i = 0; i < n && p->rows < 1000; i++) {
			int own = p->col + i < s->ncol ? s->col[p->col + i].style : 0;

			if (style >= 0 && style != own)
				for (k = 0; k < p->rows; k++)
					cell_make(s, p->row + k, p->col + i)->style = style;
		}
	} else {
		int rows = p->rows > 5000 ? 5000 : p->rows;

		for (i = 0; i < n && p->col + i < MAXCOL; i++)
			for (k = 0; k < rows; k++) {
				struct cell *c = cell_make(s, p->row + k, p->col + i);

				if (style >= 0)
					c->style = style;
				if (code && !many) {
					struct form *f = load_form(s, c, p->col + i, code_get(code));

					if (type != C_NONE)
						f->state &= ~FS_DIRTY;
					f->type = type;
					if (type == C_STR)
						f->s = str_get(str);
					else if (type == C_ERR)
						f->err = err;
					else
						f->v = val;
					continue;
				}
				c->type = type;
				if (type == C_STR)
					c->s = str_get(str);
				else if (type == C_ERR)
					c->err = err;
				else
					c->v = val;
			}
	}
	if (code)
		code_put(code);
	if (str)
		str_put(str);
	if (down > 1 || over > 1) {
		GROW(s->merge, s->nmerge, s->mergecap);
		s->merge[s->nmerge++] = (struct area){ p->row, p->col, p->row + down - 1, p->col + over - 1 };
	}
	p->col += n;
}

static void read_table(struct xml *x)
{
	const char *v = att(x, "table:name");
	struct look *l;
	struct sheet *s = load_sheet(v ? v : "Sheet");
	struct spot p;
	struct look *row = NULL;
	int k, hidden = 0, mark = 0, w0 = 0, i;

	memset(&p, 0, sizeof(p));
	if ((l = look_find('t', att(x, "table:style-name")))) {
		struct paper *q = l->page ? paper_find(l->page) : NULL;

		s->hidden = l->hidden;
		if (q && q->layout && (q = paper_find(q->layout))) {
			s->landscape = q->landscape;
			s->fit = q->fit;
			s->a4 = q->a4;
			s->print_grid = q->grid;
			s->print_heads = q->heads;
		}
	}
	if ((v = att(x, "table:print-ranges")) && !next_area(&v, &s->print, NULL))
		s->print.r0 = -1;
	while ((k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE) {
			if (IS(x, "table:table"))
				break;
			if (IS(x, "table:table-row")) {
				load_rows(p.row, p.rows, row ? row->size : 0, hidden, row ? !row->best : 0,
					  p.rstyle < 0 ? 0 : p.rstyle);
				p.row += p.rows;
			}
			continue;
		}
		if (k != XML_OPEN)
			continue;
		if (IS(x, "table:table-cell") || IS(x, "table:covered-table-cell")) {
			if (p.row < MAXROW)
				read_cell(x, s, &p);
			else
				xml_skip(x);
		} else if (IS(x, "table:table-row")) {
			p.rows = num_att(x, "table:number-rows-repeated", 1);
			if (p.rows > MAXROW - p.row)
				p.rows = MAXROW - p.row;
			if (p.rows < 1)
				p.rows = 1;
			p.col = 0;
			row = look_find('r', att(x, "table:style-name"));
			v = att(x, "table:default-cell-style-name");
			p.rstyle = v ? look_id(look_find('c', v), 0) : -1;
			v = att(x, "table:visibility");
			hidden = is(v, "collapse") ? 1 : is(v, "filter") ? 2 : 0;
		} else if (IS(x, "table:table-column")) {
			int n = num_att(x, "table:number-columns-repeated", 1), style;
			struct look *q = look_find('k', att(x, "table:style-name"));

			v = att(x, "table:default-cell-style-name");
			style = v ? look_id(look_find('c', v), 0) : 0;
			v = att(x, "table:visibility");
			hidden = is(v, "collapse") || is(v, "filter");
			if (n < 1 || n > MAXCOL - p.cols)
				n = MAXCOL - p.cols;
			/* the last ones, or most, are the usual width */
			if (q && q->size && (n > 200 || (!mark && !w0))) {
				w0 = q->size;
				if (n > 200)
					mark = 1;
				s->width = w0;
			}
			if (n > 200 && !style && !hidden) {
				p.cols += n;
				continue;
			}
			for (i = 0; i < n && i < 1024; i++) {
				struct col *c = col_make(s, p.cols + i);

				c->width = q && q->size ? q->size : s->width;
				c->style = style;
				c->hidden = hidden;
			}
			p.cols += n;
		} else if (IS(x, "table:shapes")) {
			int d = 1;

			while (d > 0 && (k = xml_next(x)) != XML_END) {
				if (k == XML_OPEN && IS(x, "draw:frame")) {
					read_frame(x, s, -1, 0);
					continue;
				}
				if (k == XML_OPEN)
					lose("pictures and drawings");
				d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
			}
		} else if (IS(x, "table:table-source") || IS(x, "office:forms") ||
			   IS(x, "table:title") || IS(x, "table:desc")) {
			xml_skip(x);
		} else if (IS(x, "calcext:conditional-formats")) {
			lose("conditional formats");
			xml_skip(x);
		} else if (IS(x, "calcext:sparkline-groups")) {
			lose("sparklines");
			xml_skip(x);
		}
	}
	load_done(s);
}

static void read_filter(struct xml *x)
{
	const char *v = att(x, "table:target-range-address");
	struct area a;
	int id = -1, on = is(att(x, "table:display-filter-buttons"), "true"), k, d = 1;
	struct sheet *s = v && next_area(&v, &a, &id) && id >= 0 && on ? by_id[id] : NULL;

	if (s)
		s->filt = a;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k == XML_OPEN && s && IS(x, "table:filter-condition")) {
			const char *q = att(x, "table:value");

			if (q && is(att(x, "table:operator"), "=")) {
				GROW(s->crit, s->ncrit, s->critcap);
				s->crit[s->ncrit].col = a.c0 + num_att(x, "table:field-number", 0);
				s->crit[s->ncrit++].is = xstrdup(q);
			} else {
				lose("a filter with conditions");
			}
		}
	}
}

static void read_names(struct xml *x, int sheet)
{
	int k, bad;

	while ((k = xml_next(x)) != XML_END && !(k == XML_CLOSE && IS(x, "table:named-expressions"))) {
		const char *n, *v;
		struct buf b = { 0 };
		struct code *c;

		if (k != XML_OPEN || !(n = att(x, "table:name")))
			continue;
		if (IS(x, "table:named-range") && (v = att(x, "table:cell-range-address"))) {
			buf_add(&b, "[", 1);
			buf_add(&b, v, -1);
			buf_add(&b, "]", 1);
		} else if (IS(x, "table:named-expression") && (v = att(x, "table:expression"))) {
			const char *e = strchr(v, '=');

			buf_add(&b, e && e < v + 8 ? e + 1 : v, -1);
		} else {
			continue;
		}
		c = code_read(b.s, b.n, P_ODS, 0, 0, 0, &bad);
		if (c)
			load_name(n, sheet, c);
		else
			lose("a name that this program doesn't understand");
		buf_free(&b);
	}
}

static void read_settings(void)
{
	struct xml *x = xml_open(z, "settings.xml");
	struct buf t = { 0 };
	int k, deep = 0;
	struct sheet *s = NULL;
	char active[300] = "", item[40];
	int right = 0, bottom = 0, fh = 0, fv = 0, hs = 0, vs = 0;
	const char *v;

	if (!x)
		return;
	while ((k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE && IS(x, "config:config-item-map-entry") && s && deep) {
			s->fc = fh ? hs : 0;
			s->fr = fv ? vs : 0;
			s->left = right;
			s->top = bottom;
			if (s->left < s->fc)
				s->left = s->fc;
			if (s->top < s->fr)
				s->top = s->fr;
			s = NULL;
			continue;
		}
		if (k != XML_OPEN)
			continue;
		if (IS(x, "config:config-item-map-named"))
			deep = is(att(x, "config:name"), "Tables");
		if (IS(x, "config:config-item-map-entry") && deep) {
			int id = (v = att(x, "config:name")) ? sheet_find(v, strlen(v)) : -1;

			s = id >= 0 ? by_id[id] : NULL;
			right = bottom = fh = fv = hs = vs = 0;
		}
		if (!IS(x, "config:config-item"))
			continue;
		v = att(x, "config:name");
		snprintf(item, sizeof(item), "%s", v ? v : "");
		text_in(x, &t);
		k = atoi(t.s);
		k = k < 0 ? 0 : k;
		if (!strcmp(item, "ActiveTable"))
			snprintf(active, sizeof(active), "%s", t.s);
		if (!s)
			continue;
		if (!strcmp(item, "CursorPositionX") && k < MAXCOL)
			s->col0 = s->acol = k;
		else if (!strcmp(item, "CursorPositionY") && k < MAXROW)
			s->row = s->arow = k;
		else if (!strcmp(item, "HorizontalSplitMode"))
			fh = k == 2;
		else if (!strcmp(item, "VerticalSplitMode"))
			fv = k == 2;
		else if (!strcmp(item, "HorizontalSplitPosition") && k < 1000)
			hs = k;
		else if (!strcmp(item, "VerticalSplitPosition") && k < 1000)
			vs = k;
		else if (!strcmp(item, "PositionRight") && k < MAXCOL)
			right = k;
		else if (!strcmp(item, "PositionLeft") && !fh && k < MAXCOL)
			right = k;
		else if (!strcmp(item, "PositionBottom") && k < MAXROW)
			bottom = k;
		else if (!strcmp(item, "PositionTop") && !fv && k < MAXROW)
			bottom = k > bottom ? k : bottom;
		else if (!strcmp(item, "ZoomValue") && k >= 20 && k <= 400)
			s->zoom = k;
		else if (!strcmp(item, "ShowGrid"))
			s->nogrid = !strcmp(t.s, "false");
	}
	xml_close(x);
	buf_free(&t);
	if (*active && (k = sheet_find(active, strlen(active))) >= 0)
		now = sheet_index(k);
}

int ods_read(const char *path)
{
	struct xml *x;
	struct wait *w;
	struct xf base;
	int k;

	z = zip_open(path);
	if (!z)
		return 0;
	memset(&usual, 0, sizeof(usual));
	if ((x = xml_open(z, "styles.xml"))) {
		read_styles(x, NULL);
		xml_close(x);
	}
	/* the usual look: the family's, then the style named Default */
	memcpy(&base, &xfs[0], sizeof(base));
	put_over(&base, &usual);
	{
		struct look *l = look_find('c', "Default");

		if (l) {
			put_over(&base, l);
			l->id = 0;
		}
	}
	xf_usual(&base);
	x = xml_open(z, "content.xml");
	if (!x || !read_styles(x, "office:spreadsheet")) {
		xml_close(x);
		zip_close(z);
		looks_free();
		return 0;
	}
	while ((k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (IS(x, "table:table")) {
			read_table(x);
		} else if (IS(x, "table:named-expressions")) {
			read_names(x, -1);
		} else if (IS(x, "table:database-range")) {
			read_filter(x);
		} else if (IS(x, "table:content-validations")) {
			lose("rules for what may be typed");
			xml_skip(x);
		} else if (IS(x, "table:data-pilot-tables")) {
			lose("pivot tables");
			xml_skip(x);
		} else if (IS(x, "table:tracked-changes")) {
			lose("tracked changes");
			xml_skip(x);
		}
	}
	xml_close(x);
	read_settings();
	while ((w = waits)) {
		waits = w->next;
		read_chart(w);
		free(w->href);
		free(w);
	}
	buf_free(&words);
	looks_free();
	zip_close(z);
	z = NULL;
	return 1;
}

/* ---------- writing ---------- */

#define NAMESPACES \
	" xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\"" \
	" xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\"" \
	" xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\"" \
	" xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\"" \
	" xmlns:draw=\"urn:oasis:names:tc:opendocument:xmlns:drawing:1.0\"" \
	" xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\"" \
	" xmlns:xlink=\"http://www.w3.org/1999/xlink\"" \
	" xmlns:number=\"urn:oasis:names:tc:opendocument:xmlns:datastyle:1.0\"" \
	" xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\"" \
	" xmlns:chart=\"urn:oasis:names:tc:opendocument:xmlns:chart:1.0\"" \
	" xmlns:of=\"urn:oasis:names:tc:opendocument:xmlns:of:1.2\"" \
	" xmlns:calcext=\"urn:org:documentfoundation:names:experimental:calc:xmlns:calcext:1.0\"" \
	" office:version=\"1.3\">"

static void part(const char *name)
{
	xw_flush();
	zout_file(name, 1);
	xw("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
}

/* twips as points */
static void put_len(const char *name, int v)
{
	xwf(" %s=\"%s%d.%02dpt\"", name, v < 0 ? "-" : "", abs(v) / 20, abs(v) % 20 * 5);
}

static void put_att(const char *name, const char *v)
{
	xwf(" %s=\"", name);
	xw_text(v, -1);
	xw("\"");
}

static void fonts(void)
{
	int i;

	xw("<office:font-face-decls>");
	for (i = 0; i < nfontnames; i++) {
		xw("<style:font-face");
		put_att("style:name", fontnames[i]);
		xw(" svg:font-family=\"&apos;");
		xw_text(fontnames[i], -1);
		xw("&apos;\"/>");
	}
	xw("</office:font-face-decls>");
}

static void words_of(const char *code, const struct piece *p, int money)
{
	const char *s = code + p->at;
	int n = p->n;

	if (!n) {
		xw("<number:text> </number:text>");
		return;
	}
	if (money && p->at > 1 && code[p->at - 1] == '$' && code[p->at - 2] == '[') {
		xwf("<number:currency-symbol%s>", !strncmp(s + n, "-409", 4) ?
		    " number:language=\"en\" number:country=\"US\"" : "");
		xw_text(s, n);
		xw("</number:currency-symbol>");
		return;
	}
	xw("<number:text>");
	xw_text(s, n);
	xw("</number:text>");
}

/* one section of a format as a style */
static void write_section(int fmt, int k, const char *name, int hidden)
{
	const struct nfmt *f = &fmts[fmt];
	const struct sect *s = &f->sect[k];
	const char *kind = "number";
	int i, done = 0, text = 0, all = 0, money = 0;

	for (i = 0; i < s->n; i++) {
		text |= s->p[i].op == P_TEXT;
		all |= s->p[i].op >= P_HOURS && s->p[i].op <= P_SECS;
		money |= s->p[i].op == P_LIT && s->p[i].at > 1 && s->p[i].n &&
			f->code[s->p[i].at - 1] == '$' && f->code[s->p[i].at - 2] == '[';
	}
	if (s->date) {
		kind = "time";
		for (i = 0; i < s->n; i++)
			if (s->p[i].op >= P_YEAR && s->p[i].op <= P_DAY)
				kind = "date";
	} else if (s->pct) {
		kind = "percentage";
	} else if (text) {
		kind = "text";
	} else if (money && f->nsect < 3) {
		kind = "currency";
	}
	xwf("<number:%s-style style:name=\"%s\"%s%s>", kind, name, hidden ? " style:volatile=\"true\"" : "",
	    all ? " number:truncate-on-overflow=\"false\"" : "");
	if (s->colour != NO_COLOUR)
		xwf("<style:text-properties fo:color=\"#%06x\"/>", s->colour);
	for (i = 0; i < s->n; i++) {
		const struct piece *p = &s->p[i];
		const char *wide = p->n > 1 ? " number:style=\"long\"" : "";
		int j, z0 = 0, z1 = 0, left;

		switch (p->op) {
		case P_LIT:
			words_of(f->code, p, !strcmp(kind, "currency"));
			break;
		case P_GENERAL:
			xw("<number:number number:min-integer-digits=\"1\"/>");
			break;
		case P_TEXT:
			xw("<number:text-content/>");
			break;
		case P_PCT:
			xw("<number:text>%</number:text>");
			break;
		case P_YEAR:
			xwf("<number:year%s/>", p->n > 2 ? " number:style=\"long\"" : "");
			break;
		case P_MONTH:
			xwf("<number:month%s%s/>", p->n == 2 || p->n >= 4 ? " number:style=\"long\"" : "",
			    p->n > 2 ? " number:textual=\"true\"" : "");
			break;
		case P_DAY:
			if (p->n > 2)
				xwf("<number:day-of-week%s/>", p->n > 3 ? " number:style=\"long\"" : "");
			else
				xwf("<number:day%s/>", wide);
			break;
		case P_HOUR:
		case P_HOURS:
			xwf("<number:hours%s/>", wide);
			break;
		case P_MIN:
		case P_MINS:
			xwf("<number:minutes%s/>", wide);
			break;
		case P_SEC:
		case P_SECS:
			xwf("<number:seconds%s", wide);
			if (s->tenths)
				xwf(" number:decimal-places=\"%d\"", s->tenths);
			xw("/>");
			break;
		case P_AMPM:
			xw("<number:am-pm/>");
			break;
		case P_FRACTION:
			xwf("<number:fraction%s number:min-numerator-digits=\"%d\" ",
			    s->ni ? " number:min-integer-digits=\"0\"" : "", p->n);
			if (p->at)
				xwf("number:denominator-value=\"%d\"/>", p->at);
			else
				xwf("number:min-denominator-digits=\"%d\"/>", p->n);
			break;
		case P_INT:
		case P_POINT:
		case P_DEC:
			if (done || s->date)
				break;
			for (j = 0; j < s->n; j++)
				if (s->p[j].op == P_FRACTION)
					done = 1;
			if (done)		/* its whole part: it says so itself */
				break;
			done = 1;
			for (j = 0; j < s->n; j++) {
				z0 += s->p[j].op == P_INT && s->p[j].n == '0';
				z1 += s->p[j].op == P_DEC && s->p[j].n == '0';
			}
			xwf("<number:%s number:decimal-places=\"%d\" number:min-decimal-places=\"%d\" "
			    "number:min-integer-digits=\"%d\"", s->exp ? "scientific-number" : "number",
			    s->nd, z1, z0);
			if (s->commas)
				xw(" number:grouping=\"true\"");
			if (s->thousands)
				xwf(" number:display-factor=\"1%s\"", s->thousands > 1 ? "000000" : "000");
			if (s->exp) {
				for (j = 0; s->p[j].op != P_EXP; j++)
					;
				xwf(" number:min-exponent-digits=\"%d\" number:exponent-interval=\"%d\" "
				    "number:forced-exponent-sign=\"%s\"", s->p[j].n, s->ni > 1 ? s->ni : 1,
				    s->p[j].at ? "true" : "false");
			}
			/* what stands between the digits: 000-0000 */
			for (j = i, left = s->ni; j < s->n && s->p[j].op != P_INT; j++)
				;
			for (z0 = 0; j < s->n && left > 0; j++) {
				if (s->p[j].op == P_INT) {
					left--;
				} else if (s->p[j].op == P_LIT && s->p[j].n) {
					xwf("%s<number:embedded-text number:position=\"%d\">",
					    z0++ ? "" : ">", left);
					xw_text(f->code + s->p[j].at, s->p[j].n);
					xw("</number:embedded-text>");
				}
			}
			if (z0)
				xwf("</number:%s>", s->exp ? "scientific-number" : "number");
			else
				xw("/>");
			/* and don't write those again */
			for (j = s->n - 1; j > i && s->p[j].op != P_INT && s->p[j].op != P_DEC; j--)
				;
			if (j > i)
				i = j;
			break;
		}
	}
	/* the last section is the style itself, the others are chosen by these */
	if (!hidden && f->nsect > 1) {
		static const char *const usual2[] = { "&gt;=0" }, *const usual3[] = { "&gt;0", "&lt;0", "=0" };
		static const char *const op[] = { "=", "!=", "&lt;", "&lt;=", "&gt;", "&gt;=" };

		for (i = 0; i < f->nsect - 1; i++) {
			const struct sect *q = &f->sect[i];

			xw("<style:map style:condition=\"value()");
			if (q->cond) {
				char v[40];

				num_full(q->than, v);
				xwf("%s%s", op[q->cond - T_EQ], v);
			} else {
				xw(f->nsect == 2 ? usual2[0] : usual3[i]);
			}
			xwf("\" style:apply-style-name=\"%sP%d\"/>", name, i);
		}
	}
	xwf("</number:%s-style>", kind);
}

static void write_fmt(int fmt)
{
	char n[24];
	int i;

	for (i = 0; i < fmts[fmt].nsect - 1; i++) {
		sprintf(n, "N%dP%d", 100 + fmt, i);
		write_section(fmt, i, n, 1);
	}
	sprintf(n, "N%d", 100 + fmt);
	write_section(fmt, i, n, 0);
}

static void rgb_att(const char *name, int c)
{
	if (c == NO_COLOUR)
		return;
	xwf(" %s=\"#%06x\"", name, c);
}

/* the properties; all: also what is as usual */
static void write_look(const struct xf *x, int all)
{
	static const char *const side[] = { "left", "right", "top", "bottom" };
	static const char *const kind[] = { "", "0.75pt solid", "1.75pt solid", "2.5pt solid",
		"0.75pt dotted", "2.5pt double" };
	const struct xf *u = &xfs[0];
	int i;

	xw("<style:table-cell-properties");
	if (x->back != NO_COLOUR)
		rgb_att("fo:background-color", x->back);
	else if (u->back != NO_COLOUR)
		xw(" fo:background-color=\"transparent\"");
	for (i = 0; i < 4; i++)
		if (x->line[i])
			xwf(" fo:border-%s=\"%s #%06x\"", side[i], kind[x->line[i]],
			    x->lcol[i] == NO_COLOUR ? 0 : x->lcol[i]);
		else if (u->line[i])
			xwf(" fo:border-%s=\"none\"", side[i]);
	xwf(" style:text-align-source=\"%s\"", x->halign ? "fix" : "value-type");
	if (all || x->valign != u->valign)
		xwf(" style:vertical-align=\"%s\"", x->valign == VA_TOP ? "top" :
		    x->valign == VA_MIDDLE ? "middle" : "bottom");
	if (x->wrap != u->wrap)
		xwf(" fo:wrap-option=\"%s\"", x->wrap ? "wrap" : "no-wrap");
	xw("/>");
	if (x->halign || x->indent || u->halign || u->indent) {
		xw("<style:paragraph-properties");
		if (x->halign)
			xwf(" fo:text-align=\"%s\"", x->halign == H_CENTRE ? "center" :
			    x->halign == H_RIGHT ? "end" : "start");
		put_len("fo:margin-left", x->indent * INDENT);
		xw("/>");
	}
	xw("<style:text-properties");
	if (all || x->font != u->font)
		put_att("style:font-name", fontnames[x->font]);
	if (all || x->size != u->size)
		put_len("fo:font-size", x->size * 10);
	if (x->bold != u->bold)
		xwf(" fo:font-weight=\"%s\"", x->bold ? "bold" : "normal");
	if (x->italic != u->italic)
		xwf(" fo:font-style=\"%s\"", x->italic ? "italic" : "normal");
	if (x->under != u->under)
		xw(x->under ? " style:text-underline-style=\"solid\" style:text-underline-width=\"auto\" "
		   "style:text-underline-color=\"font-color\"" : " style:text-underline-style=\"none\"");
	if (x->strike != u->strike)
		xwf(" style:text-line-through-style=\"%s\"", x->strike ? "solid" : "none");
	if (x->colour != u->colour) {
		if (x->colour == NO_COLOUR)
			xw(" style:use-window-font-color=\"true\"");
		else
			rgb_att("fo:color", x->colour);
	}
	xw("/>");
}

static void sheet_name(const char *n)		/* as in 'My sheet'.A1 */
{
	struct buf b = { 0 };

	sheet_quote(n, &b);
	xw_text(b.s, b.n);
	buf_free(&b);
}

static void write_area(int sheet, const struct area *a)
{
	char t[24];

	sheet_name(by_id[sheet]->name);
	ref_name(t, a->r0, a->c0, 0);
	xwf(".%s:", t);
	sheet_name(by_id[sheet]->name);
	ref_name(t, a->r1, a->c1, 0);
	xwf(".%s", t);
}

static void write_words(const char *s, int n)
{
	int i, from = 0;

	xw("<text:p>");
	for (i = 0; i <= n; i++) {
		int k = 0;

		if (i < n && s[i] == ' ') {
			while (i + k < n && s[i + k] == ' ')
				k++;
			if (k == 1 && i && i + 1 < n && s[i - 1] != '\n' && s[i + 1] != '\n')
				continue;	/* one between words */
		} else if (i < n && s[i] != '\n' && s[i] != '\t') {
			continue;
		}
		xw_text(s + from, i - from);
		if (i == n)
			break;
		if (k) {
			xwf("<text:s text:c=\"%d\"/>", k);
			i += k - 1;
		} else if (s[i] == '\n') {
			xw("</text:p><text:p>");
		} else {
			xw("<text:tab/>");
		}
		from = i + 1;
	}
	xw("</text:p>");
}

static void write_value(const struct cell *c)
{
	double v = 0;
	struct str *s = NULL;
	int err = 0, type = value_of(c, &v, &s, &err), kind = fmts[xfs[c->style].fmt].kind;
	char t[400], n[40];

	switch (type) {
	case C_NUM:
		if ((kind == K_DATE || kind == K_DATETIME) && v >= 0 && v < 2958466) {
			int y, m, d;
			double day = floor(v), sec = (v - day) * 86400;
			long ms = (long)(sec * 1000 + 0.5);

			date_of(day, &y, &m, &d);
			if (ms < 86400000 && fabs(sec - ms / 1000.0) < 1e-5) {
				xwf(" office:value-type=\"date\" office:date-value=\"%04d-%02d-%02d", y, m, d);
				if (ms) {
					xwf("T%02d:%02d:%02d", (int)(ms / 3600000), (int)(ms / 60000 % 60),
					    (int)(ms / 1000 % 60));
					if (ms % 1000)
						xwf(".%03d", (int)(ms % 1000));
				}
				xw("\">");
				break;
			}
		} else if (kind == K_TIME && v >= 0 && v < 20000) {
			long long ms = (long long)(v * 86400000.0 + 0.5);

			if (fabs(v * 86400 - ms / 1000.0) < 1e-5) {
				xwf(" office:value-type=\"time\" office:time-value=\"PT%02dH%02dM%02d",
				    (int)(ms / 3600000), (int)(ms / 60000 % 60), (int)(ms / 1000 % 60));
				if (ms % 1000)
					xwf(".%03d", (int)(ms % 1000));
				xw("S\">");
				break;
			}
		}
		num_full(v, n);
		xwf(" office:value-type=\"%s\" office:value=\"%s\">", kind == K_PERCENT ? "percentage" :
		    kind == K_MONEY ? "currency" : "float", n);
		break;
	case C_BOOL:
		xwf(" office:value-type=\"boolean\" office:boolean-value=\"%s\"><text:p>%s</text:p>",
		    v ? "true" : "false", v ? "TRUE" : "FALSE");
		return;
	case C_STR:
		xw(" office:value-type=\"string\">");
		write_words(s->s, s->n);
		return;
	case C_ERR:
		xwf(" office:value-type=\"string\" office:string-value=\"\" "
		    "calcext:value-type=\"error\"><text:p>%s</text:p>", err_name[err]);
		return;
	default:
		xw(">");
		return;
	}
	fmt_num(xfs[c->style].fmt, v, t, sizeof(t), NULL);
	xw("<text:p>");
	xw_text(t, -1);
	xw("</text:p>");
}

static void write_formula(const struct sheet *s, const struct cell *c, int col)
{
	struct buf b = { 0 };
	const struct code *k = c->f->code;

	if (k->flags & CF_RAW) {
		buf_add(&b, (const char *)k->t, -1);
	} else {
		code_write(k, P_ODS, s->id, c->row, col, &b);
	}
	xw(" table:formula=\"of:=");
	xw_text(b.s, b.n);
	xw("\"");
	if (k->flags & CF_ARRAY)
		xw(" table:number-matrix-columns-spanned=\"1\" table:number-matrix-rows-spanned=\"1\"");
	buf_free(&b);
}

static void style_name(int style, int col)	/* unless it is the column's */
{
	if (style == col)
		return;
	if (style)
		xwf(" table:style-name=\"ce%d\"", style);
	else
		xw(" table:style-name=\"Default\"");
}

static void gap(int n, int style, int col, int covered)
{
	if (!n)
		return;
	xwf("<table:%stable-cell", covered ? "covered-" : "");
	style_name(style, col);
	if (n > 1)
		xwf(" table:number-columns-repeated=\"%d\"", n);
	xw("/>");
}

struct height {
	int high, set;
};
static struct height *heights;		/* row styles */
static int nheights, heightcap;

static int height_id(int high, int set)
{
	int i;

	for (i = 0; i < nheights; i++)
		if (heights[i].high == high && heights[i].set == set)
			return i;
	GROW(heights, nheights, heightcap);
	heights[nheights] = (struct height){ high, set };
	return nheights++;
}

static void open_row(const struct sheet *s, const struct rowat *r, int n)
{
	xwf("<table:table-row table:style-name=\"ro%d\"", height_id(r ? r->high : s->high, r ? r->set : 0));
	if (n > 1)
		xwf(" table:number-rows-repeated=\"%d\"", n);
	if (r && r->hidden)
		xwf(" table:visibility=\"%s\"", r->hidden & 2 ? "filter" : "collapse");
	xw(">");
}

static void write_row(struct sheet *s, struct rows *r)
{
	int col, n = 0, was = 0, colst = 0, hid = 0;
	int rs = r->rat ? r->rat->style : 0;

	open_row(s, r->rat, 1);
	for (col = 0; col < s->ncol; col++) {
		struct cell *c = rows_cell(r, col);
		struct area *m = s->nmerge ? merge_at(s, r->row, col) : NULL;
		int under = m && (m->r0 != r->row || m->c0 != col);
		int style = c ? c->style : rs ? rs : s->col[col].style;

		if (!c || c->type == C_NONE) {
			if (m && !under)
				goto cell;
			if (n && (was != style || colst != s->col[col].style || hid != under)) {
				gap(n, was, colst, hid);
				n = 0;
			}
			n++;
			was = style;
			colst = s->col[col].style;
			hid = under;
			continue;
		}
cell:
		gap(n, was, colst, hid);
		n = 0;
		xwf("<table:%stable-cell", under ? "covered-" : "");
		style_name(style, s->col[col].style);
		if (m && !under)
			xwf(" table:number-columns-spanned=\"%d\" table:number-rows-spanned=\"%d\"",
			    m->c1 - m->c0 + 1, m->r1 - m->r0 + 1);
		if (!c || c->type == C_NONE) {
			xw("/>");
			continue;
		}
		if (c->type == C_FORM)
			write_formula(s, c, col);
		write_value(c);
		xwf("</table:%stable-cell>", under ? "covered-" : "");
	}
	if (n && !was && !colst && !hid && s->ncol > n)
		n = 0;				/* nothing at the end */
	gap(n, was, colst, hid);
	if (rs && s->ncol < MAXCOL)
		gap(MAXCOL - s->ncol, rs, 0, 0);
	else if (!s->ncol)
		xw("<table:table-cell/>");
	xw("</table:table-row>");
}

static int *widths, nwidths, widthcap;

static int width_id(int w)
{
	int i;

	for (i = 0; i < nwidths; i++)
		if (widths[i] == w)
			return i;
	GROW(widths, nwidths, widthcap);
	widths[nwidths] = w;
	return nwidths++;
}

static void write_col(const struct sheet *s, const struct col *k, int n)
{
	xwf("<table:table-column table:style-name=\"co%d\"", width_id(k ? k->width : s->width));
	if (n > 1)
		xwf(" table:number-columns-repeated=\"%d\"", n);
	if (k && k->hidden)
		xw(" table:visibility=\"collapse\"");
	if (k && k->style)
		xwf(" table:default-cell-style-name=\"ce%d\"/>", k->style);
	else
		xw(" table:default-cell-style-name=\"Default\"/>");
}

static void write_charts(const struct sheet *s, int *num)
{
	const struct chart *c;

	xw("<table:shapes>");
	for (c = s->charts; c; c = c->next) {
		int x = c->dx, y = c->dy, i;

		for (i = 0; i < c->col; i++)
			x += col_width(s, i);
		for (i = 0; i < c->row; i++)
			y += row_high(s, i);
		++*num;
		xw("<draw:frame");
		put_len("svg:x", x);
		put_len("svg:y", y);
		put_len("svg:width", c->w);
		put_len("svg:height", c->h);
		xwf("><draw:object xlink:href=\"./Object %d\" xlink:type=\"simple\" xlink:show=\"embed\" "
		    "xlink:actuate=\"onLoad\"/></draw:frame>", *num);
	}
	xw("</table:shapes>");
}

static void write_sheet(int i, int *num)
{
	struct sheet *s = sheets[i];
	struct rows r;
	int k, n = 0, next = 0;

	/* a merged cell has to be in a row that is written */
	for (k = 0; k < s->nmerge; k++) {
		row_make(s, s->merge[k].r0);
		col_make(s, s->merge[k].c1);
	}
	xw("<table:table");
	put_att("table:name", s->name);
	xwf(" table:style-name=\"ta%d\"", i + 1);
	if (s->print.r0 >= 0) {
		xw(" table:print-ranges=\"");
		write_area(s->id, &s->print);
		xw("\"");
	}
	xw(">");
	if (s->charts)
		write_charts(s, num);
	for (k = 0; k < s->ncol; k++) {
		const struct col *a = &s->col[k];

		n++;
		if (k + 1 < s->ncol && a[1].width == a->width && a[1].style == a->style &&
		    a[1].hidden == a->hidden)
			continue;
		write_col(s, a, n);
		n = 0;
	}
	if (s->ncol < MAXCOL)
		write_col(s, NULL, MAXCOL - s->ncol);
	rows_start(&r, s);
	while (rows_next(&r)) {
		if (r.row > next) {
			open_row(s, NULL, r.row - next);
			xw("<table:table-cell/></table:table-row>");
		}
		write_row(s, &r);
		next = r.row + 1;
	}
	if (!next) {
		open_row(s, NULL, 1);
		xw("<table:table-cell/></table:table-row>");
	}
	xw("</table:table>");
}

static void write_names(void)
{
	int i;

	xw("<table:named-expressions>");
	for (i = 0; i < nnames; i++) {
		const struct code *c = names[i].code;
		struct buf b = { 0 };
		struct ref r;

		if (!c || c->t[0] == T_ERR)
			continue;
		if ((c->t[0] == T_REF || c->t[0] == T_AREA) && ref_get(c->t, &r, 0, 0) && r.sheet != OWN &&
		    r.sheet < nids && by_id[r.sheet]) {
			struct area a = { r.r0, r.c0, r.r1, r.c1 };
			char t[24];

			xw("<table:named-range");
			put_att("table:name", names[i].name);
			xw(" table:base-cell-address=\"$");
			sheet_name(by_id[r.sheet]->name);
			xw(".$A$1\" table:cell-range-address=\"$");
			sheet_name(by_id[r.sheet]->name);
			ref_name(t, a.r0, a.c0, r.flags);
			xwf(".%s", t);
			if (c->t[0] == T_AREA) {
				ref_name(t, a.r1, a.c1, r.flags >> 2);
				xwf(":.%s", t);
			}
			xw("\"/>");
			continue;
		}
		xw("<table:named-expression");
		put_att("table:name", names[i].name);
		xw(" table:base-cell-address=\"$");
		sheet_name(sheets[0]->name);
		xw(".$A$1\" table:expression=\"");
		code_write(c, P_ODS, sheets[0]->id, 0, 0, &b);
		xw_text(b.s, b.n);
		xw("\"/>");
		buf_free(&b);
	}
	xw("</table:named-expressions>");
}

static void write_filters(void)
{
	int i, k, any = 0;

	for (i = 0; i < nsheets; i++) {
		struct sheet *s = sheets[i];

		if (s->filt.r0 < 0)
			continue;
		if (!any++)
			xw("<table:database-ranges>");
		xwf("<table:database-range table:name=\"__Anonymous_Sheet_DB__%d\" "
		    "table:target-range-address=\"", i);
		write_area(s->id, &s->filt);
		xw("\" table:display-filter-buttons=\"true\"");
		if (!s->ncrit) {
			xw("/>");
			continue;
		}
		xw("><table:filter>");
		if (s->ncrit > 1)
			xw("<table:filter-and>");
		for (k = 0; k < s->ncrit; k++) {
			xwf("<table:filter-condition table:field-number=\"%d\" table:operator=\"=\"",
			    s->crit[k].col - s->filt.c0);
			put_att("table:value", s->crit[k].is);
			xw("/>");
		}
		if (s->ncrit > 1)
			xw("</table:filter-and>");
		xw("</table:filter></table:database-range>");
	}
	if (any)
		xw("</table:database-ranges>");
}

static void write_content(void)
{
	uchar *used = xalloc(nxfs + 1), *fused = xalloc(nfmts + 1);
	int i, k, j, num = 0;

	for (i = 0; i < nsheets; i++) {
		const struct sheet *s = sheets[i];

		for (k = 0; k < s->ncol; k++) {
			used[s->col[k].style] = 1;
			width_id(s->col[k].width);
			for (j = 0; j < s->col[k].n; j++)
				used[s->col[k].c[j].style] = 1;
		}
		width_id(s->width);
		height_id(s->high, 0);
		for (k = 0; k < s->nrat; k++) {
			used[s->rat[k].style] = 1;
			height_id(s->rat[k].high, s->rat[k].set);
		}
	}
	part("content.xml");
	xw("<office:document-content" NAMESPACES);
	fonts();
	xw("<office:automatic-styles>");
	for (i = 0; i < nwidths; i++) {
		xwf("<style:style style:name=\"co%d\" style:family=\"table-column\">"
		    "<style:table-column-properties", i);
		put_len("style:column-width", widths[i]);
		xw("/></style:style>");
	}
	for (i = 0; i < nheights; i++) {
		xwf("<style:style style:name=\"ro%d\" style:family=\"table-row\">"
		    "<style:table-row-properties", i);
		put_len("style:row-height", heights[i].high);
		xwf(" style:use-optimal-row-height=\"%s\"/></style:style>", heights[i].set ? "false" : "true");
	}
	for (i = 0; i < nsheets; i++)
		xwf("<style:style style:name=\"ta%d\" style:family=\"table\" style:master-page-name=\"PS%d\">"
		    "<style:table-properties table:display=\"%s\"/></style:style>", i + 1, i + 1,
		    sheets[i]->hidden ? "false" : "true");
	for (i = 1; i < nxfs; i++)
		if (used[i])
			fused[xfs[i].fmt] = 1;
	for (i = 1; i < nfmts; i++)
		if (fused[i])
			write_fmt(i);
	for (i = 1; i < nxfs; i++)
		if (used[i]) {
			xwf("<style:style style:name=\"ce%d\" style:family=\"table-cell\" "
			    "style:parent-style-name=\"Default\"", i);
			if (xfs[i].fmt)
				xwf(" style:data-style-name=\"N%d\"", 100 + xfs[i].fmt);
			xw(">");
			write_look(&xfs[i], 0);
			xw("</style:style>");
		}
	free(used);
	free(fused);
	xw("</office:automatic-styles><office:body><office:spreadsheet>"
	   "<table:calculation-settings table:case-sensitive=\"false\" "
	   "table:automatic-find-labels=\"false\" table:use-regular-expressions=\"false\" "
	   "table:use-wildcards=\"true\"/>");
	for (i = 0; i < nsheets; i++)
		write_sheet(i, &num);
	write_names();
	write_filters();
	xw("</office:spreadsheet></office:body></office:document-content>");
	free(widths);
	free(heights);
	widths = NULL;
	heights = NULL;
	nwidths = widthcap = nheights = heightcap = 0;
}

static void write_styles(void)
{
	int i;

	part("styles.xml");
	xw("<office:document-styles" NAMESPACES);
	fonts();
	xw("<office:styles><number:number-style style:name=\"N0\"><number:number "
	   "number:min-integer-digits=\"1\"/></number:number-style>");
	if (xfs[0].fmt)
		write_fmt(xfs[0].fmt);
	xw("<style:style style:name=\"Default\" style:family=\"table-cell\"");
	if (xfs[0].fmt)
		xwf(" style:data-style-name=\"N%d\"", 100 + xfs[0].fmt);
	xw(">");
	write_look(&xfs[0], 1);
	xw("</style:style></office:styles><office:automatic-styles>");
	for (i = 0; i < nsheets; i++) {
		const struct sheet *s = sheets[i];
		int w = s->a4 ? 11906 : 12240, h = s->a4 ? 16838 : 15840;

		xwf("<style:page-layout style:name=\"pm%d\"><style:page-layout-properties", i + 1);
		put_len("fo:page-width", s->landscape ? h : w);
		put_len("fo:page-height", s->landscape ? w : h);
		xwf(" style:print-orientation=\"%s\" fo:margin-top=\"36pt\" fo:margin-bottom=\"36pt\" "
		    "fo:margin-left=\"36pt\" fo:margin-right=\"36pt\"%s "
		    "style:print=\"objects charts drawings zero-values%s%s\"/>",
		    s->landscape ? "landscape" : "portrait",
		    s->fit ? " style:scale-to-X=\"1\" style:scale-to-Y=\"0\"" : "",
		    s->print_grid ? " grid" : "", s->print_heads ? " headers" : "");
		xw("<style:header-style/><style:footer-style><style:header-footer-properties "
		   "fo:min-height=\"18pt\" fo:margin-top=\"6pt\"/></style:footer-style>"
		   "</style:page-layout>");
	}
	xw("</office:automatic-styles><office:master-styles>");
	for (i = 0; i < nsheets; i++)
		xwf("<style:master-page style:name=\"PS%d\" style:page-layout-name=\"pm%d\">"
		    "<style:header style:display=\"false\"/><style:footer><text:p>Page "
		    "<text:page-number>1</text:page-number></text:p></style:footer></style:master-page>",
		    i + 1, i + 1);
	xw("</office:master-styles></office:document-styles>");
}

static void item(const char *name, const char *type, int v)
{
	xwf("<config:config-item config:name=\"%s\" config:type=\"%s\">", name, type);
	if (*type == 'b')
		xw(v ? "true" : "false");
	else
		xwf("%d", v);
	xw("</config:config-item>");
}

static void write_settings(void)
{
	int i;

	part("settings.xml");
	xw("<office:document-settings xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:"
	   "office:1.0\" xmlns:config=\"urn:oasis:names:tc:opendocument:xmlns:config:1.0\" "
	   "xmlns:ooo=\"http://openoffice.org/2004/office\" office:version=\"1.3\">"
	   "<office:settings><config:config-item-set config:name=\"ooo:view-settings\">"
	   "<config:config-item-map-indexed config:name=\"Views\"><config:config-item-map-entry>"
	   "<config:config-item config:name=\"ViewId\" config:type=\"string\">view1</config:config-item>"
	   "<config:config-item-map-named config:name=\"Tables\">");
	for (i = 0; i < nsheets; i++) {
		const struct sheet *s = sheets[i];

		xw("<config:config-item-map-entry");
		put_att("config:name", s->name);
		xw(">");
		item("CursorPositionX", "int", s->col0);
		item("CursorPositionY", "int", s->row);
		item("HorizontalSplitMode", "short", s->fc ? 2 : 0);
		item("VerticalSplitMode", "short", s->fr ? 2 : 0);
		item("HorizontalSplitPosition", "int", s->fc);
		item("VerticalSplitPosition", "int", s->fr);
		item("ActiveSplitRange", "short", s->fc ? s->fr ? 3 : 1 : 2);
		item("PositionLeft", "int", s->fc ? 0 : s->left);
		item("PositionRight", "int", s->left);
		item("PositionTop", "int", 0);
		item("PositionBottom", "int", s->top);
		item("ZoomType", "short", 0);
		item("ZoomValue", "int", s->zoom);
		item("PageViewZoomValue", "int", 60);
		item("ShowGrid", "boolean", !s->nogrid);
		xw("</config:config-item-map-entry>");
	}
	xw("</config:config-item-map-named><config:config-item config:name=\"ActiveTable\" "
	   "config:type=\"string\">");
	xw_text(sheets[now]->name, -1);
	xw("</config:config-item></config:config-item-map-entry></config:config-item-map-indexed>"
	   "</config:config-item-set></office:settings></office:document-settings>");
}

static void write_chart(const struct chart *c, int num)
{
	static const char *const class[] = { "bar", "bar", "line", "area", "circle", "scatter" };
	char t[40];
	struct area v, n, names;
	int i, k = chart_series(c), side = chart_names(c, &names);

	sprintf(t, "Object %d/content.xml", num);
	part(t);
	xw("<office:document-content" NAMESPACES "<office:automatic-styles>"
	   "<style:style style:name=\"c1\" style:family=\"chart\"><style:chart-properties "
	   "chart:auto-position=\"true\"/></style:style>"
	   "<style:style style:name=\"c2\" style:family=\"chart\"><style:chart-properties "
	   "chart:auto-position=\"true\" chart:auto-size=\"true\"");
	xwf(" chart:vertical=\"%s\" chart:stacked=\"%s\"/></style:style>",
	    c->kind == CH_BAR ? "true" : "false", c->stacked ? "true" : "false");
	xw("<style:style style:name=\"c3\" style:family=\"chart\"><style:chart-properties "
	   "chart:display-label=\"true\" chart:link-data-style-to-source=\"true\"/></style:style>"
	   "<style:style style:name=\"c4\" style:family=\"chart\"><style:graphic-properties "
	   "draw:stroke=\"none\" draw:fill=\"none\"/></style:style>");
	for (i = 0; i < k; i++) {
		xwf("<style:style style:name=\"s%d\" style:family=\"chart\"><style:chart-properties "
		    "chart:symbol-type=\"%s\"/><style:graphic-properties draw:stroke=\"%s\" "
		    "svg:stroke-width=\"2pt\" svg:stroke-color=\"#%06x\" draw:fill-color=\"#%06x\"/>"
		    "</style:style>", i, c->kind == CH_XY ? "automatic" : "none",
		    c->kind == CH_LINE || c->kind == CH_XY ? "solid" : "none",
		    chart_colour(i), chart_colour(i));
	}
	if (c->kind == CH_PIE)
		for (i = 0; i < 16; i++)
			xwf("<style:style style:name=\"p%d\" style:family=\"chart\">"
			    "<style:graphic-properties draw:fill-color=\"#%06x\"/></style:style>", i,
			    chart_colour(i));
	xw("</office:automatic-styles><office:body><office:chart><chart:chart");
	put_len("svg:width", c->w);
	put_len("svg:height", c->h);
	xwf(" xlink:href=\"..\" xlink:type=\"simple\" chart:class=\"chart:%s\" "
	    "chart:style-name=\"c1\">", class[c->kind]);
	if (c->title) {
		xw("<chart:title chart:style-name=\"c1\"><text:p>");
		xw_text(c->title, -1);
		xw("</text:p></chart:title>");
	}
	if (c->legend)
		xw("<chart:legend chart:legend-position=\"end\" chart:style-name=\"c1\"/>");
	xw("<chart:plot-area chart:style-name=\"c2\" table:cell-range-address=\"");
	write_area(c->data_sheet, &c->data);
	xwf("\" chart:data-source-has-labels=\"%s\">", c->head ? c->side ? "both" :
	    c->by_rows ? "column" : "row" : c->side ? c->by_rows ? "row" : "column" : "none");
	xw("<chart:axis chart:dimension=\"x\" chart:name=\"primary-x\" chart:style-name=\"c3\">");
	if (side && c->kind != CH_XY) {
		xw("<chart:categories table:cell-range-address=\"");
		write_area(c->data_sheet, &names);
		xw("\"/>");
	}
	xw("</chart:axis><chart:axis chart:dimension=\"y\" chart:name=\"primary-y\" "
	   "chart:style-name=\"c3\"><chart:grid chart:class=\"major\"/></chart:axis>");
	for (i = 0; i < k; i++) {
		chart_one(c, i, &v, &n);
		xwf("<chart:series chart:style-name=\"s%d\" chart:values-cell-range-address=\"", i);
		write_area(c->data_sheet, &v);
		xw("\"");
		if (n.r0 >= 0) {
			xw(" chart:label-cell-address=\"");
			write_area(c->data_sheet, &n);
			xw("\"");
		}
		xwf(" chart:class=\"chart:%s\">", class[c->kind]);
		if (c->kind == CH_XY && side && !i) {
			xw("<chart:domain table:cell-range-address=\"");
			write_area(c->data_sheet, &names);
			xw("\"/>");
		}
		if (c->kind == CH_PIE) {
			int j, all = (v.r1 - v.r0 + 1) * (v.c1 - v.c0 + 1);

			for (j = 0; j < all && j < 100; j++)
				xwf("<chart:data-point chart:style-name=\"p%d\"/>", j % 16);
		}
		xw("</chart:series>");
	}
	xw("<chart:wall chart:style-name=\"c4\"/><chart:floor/></chart:plot-area></chart:chart></office:chart></office:body>"
	   "</office:document-content>");
	sprintf(t, "Object %d/styles.xml", num);
	part(t);
	xw("<office:document-styles" NAMESPACES "<office:styles/></office:document-styles>");
}

int ods_write(const char *path)
{
	static const char type[] = "application/vnd.oasis.opendocument.spreadsheet";
	static const char entry[] = "<manifest:file-entry manifest:full-path=\"%s\" "
		"manifest:media-type=\"text/xml\"/>";
	struct chart *c;
	int i, num = 0;

	if (!zout_start(path))
		return 0;
	zout_file("mimetype", 0);
	zout_put(type, strlen(type));
	write_styles();
	write_content();
	write_settings();
	part("meta.xml");
	xw("<office:document-meta xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:"
	   "office:1.0\" xmlns:meta=\"urn:oasis:names:tc:opendocument:xmlns:meta:1.0\" "
	   "office:version=\"1.3\"><office:meta><meta:generator>SX-Linux Office"
	   "</meta:generator></office:meta></office:document-meta>");
	for (i = 0; i < nsheets; i++)
		for (c = sheets[i]->charts; c; c = c->next)
			write_chart(c, ++num);
	part("META-INF/manifest.xml");
	xwf("<manifest:manifest xmlns:manifest=\"urn:oasis:names:tc:opendocument:xmlns:"
	    "manifest:1.0\" manifest:version=\"1.3\"><manifest:file-entry "
	    "manifest:full-path=\"/\" manifest:version=\"1.3\" manifest:media-type=\"%s\"/>", type);
	xwf(entry, "styles.xml");
	xwf(entry, "content.xml");
	xwf(entry, "settings.xml");
	xwf(entry, "meta.xml");
	for (i = 1; i <= num; i++) {
		char t[40];

		xwf("<manifest:file-entry manifest:full-path=\"Object %d/\" manifest:media-type="
		    "\"application/vnd.oasis.opendocument.chart\"/>", i);
		sprintf(t, "Object %d/content.xml", i);
		xwf(entry, t);
		sprintf(t, "Object %d/styles.xml", i);
		xwf(entry, t);
	}
	xw("</manifest:manifest>");
	xw_flush();
	return zout_end();
}
