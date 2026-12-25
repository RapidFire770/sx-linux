/*
 * odf.c - text in LibreOffice's files, read and written: what documents
 * (odt.c) and presentations (odp.c) have in common.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "odf.h"

/* ---------- reading ---------- */

struct zip *odf_zip;
int odf_tabs_from_text;
void (*odf_more)(struct xml *x, struct rough *r);
void (*odf_ground)(struct xml *x);
void (*odf_base)(int level, struct par *p, struct look *l);
int (*odf_inside)(struct xml *x);
struct levels *odf_usual;

struct face_name {
	struct face_name *next;
	char *name, *family;
};
static struct face_name *faces;

/* where numbering goes on */
struct going {
	struct going *next;
	char *style, *id;
	int num;
};
static struct going *goings;
static int nums;

static int font_of(const char *family)
{
	char t[80];
	int n;

	while (*family == '\'' || *family == ' ')
		family++;
	n = strcspn(family, "',;");
	snprintf(t, sizeof(t), "%.*s", n, family);
	return font_id(t);
}

void odf_font(struct xml *x)
{
	const char *n = att(x, "style:name"), *f = att(x, "svg:font-family");
	struct face_name *a;

	if (!n || !f)
		return;
	a = xalloc(sizeof(*a));
	a->name = xstrdup(n);
	a->family = xstrdup(f);
	a->next = faces;
	faces = a;
}

static void text_props(struct xml *x, struct rough *r)
{
	const char *v;
	struct face_name *f;

	if ((v = att(x, "fo:font-family"))) {
		r->l.font = font_of(v);
		r->lmask |= L_FONT;
	} else if ((v = att(x, "style:font-name"))) {
		for (f = faces; f && strcmp(f->name, v); f = f->next)
			;
		r->l.font = font_of(f ? f->family : v);
		r->lmask |= L_FONT;
	}
	if ((v = att(x, "fo:font-size"))) {
		if (strchr(v, '%')) {
			r->percent = atoi(v);
		} else if (points(v) > 0) {
			r->l.size = (points(v) + 5) / 10;
			r->lmask |= L_SIZE;
		}
	}
	if ((v = att(x, "fo:font-weight"))) {
		r->l.bold = is(v, "bold") || atoi(v) >= 600;
		r->lmask |= L_BOLD;
	}
	if ((v = att(x, "fo:font-style"))) {
		r->l.italic = !is(v, "normal");
		r->lmask |= L_ITALIC;
	}
	if ((v = att(x, "style:text-underline-style"))) {
		r->l.under = !is(v, "none");
		r->lmask |= L_UNDER;
	}
	if ((v = att(x, "style:text-line-through-style")) ||
	    (v = att(x, "style:text-line-through-type"))) {
		r->l.strike = !is(v, "none");
		r->lmask |= L_STRIKE;
	}
	if ((v = att(x, "style:text-position"))) {
		int n = atoi(v);

		r->l.script = !strncmp(v, "super", 5) || n > 0 ? 1 :
			!strncmp(v, "sub", 3) || n < 0 ? 2 : 0;
		r->lmask |= L_SCRIPT;
	}
	if ((v = att(x, "fo:letter-spacing"))) {
		r->l.space = is(v, "normal") ? 0 : space_ok(points(v));
		r->lmask |= L_SPACE;
	}
	if ((v = att(x, "fo:color"))) {
		r->l.colour = hex_colour(v);
		r->lmask |= L_COLOUR;
	}
	if (is(att(x, "style:use-window-font-color"), "true")) {
		r->l.colour = NO_COLOUR;
		r->lmask |= L_COLOUR;
	}
	if ((v = att(x, "fo:background-color"))) {
		r->l.back = hex_colour(v);
		r->lmask |= L_BACK;
	}
}

static void par_props(struct xml *x, struct rough *r)
{
	const char *v;

	if ((v = att(x, "fo:text-align"))) {
		r->p.align = is(v, "center") ? A_CENTRE : is(v, "justify") ? A_JUSTIFY :
			is(v, "end") || is(v, "right") ? A_RIGHT : A_LEFT;
		r->pmask |= P_ALIGN;
	}
#define LENGTH(name, field, bit) \
	if ((v = att(x, name)) && !strchr(v, '%')) { \
		r->p.field = points(v); \
		r->pmask |= bit; \
	}
	LENGTH("fo:margin", left, P_LEFT)
	LENGTH("fo:margin", right, P_RIGHT)
	LENGTH("fo:margin", before, P_BEFORE)
	LENGTH("fo:margin", after, P_AFTER)
	LENGTH("fo:margin-left", left, P_LEFT)
	LENGTH("fo:margin-right", right, P_RIGHT)
	LENGTH("fo:margin-top", before, P_BEFORE)
	LENGTH("fo:margin-bottom", after, P_AFTER)
	LENGTH("fo:text-indent", first, P_FIRST)
	if ((v = att(x, "fo:line-height"))) {
		r->p.line = strchr(v, '%') ? atoi(v) : points(v) > 0 ? -points(v) : 100;
		r->pmask |= P_LINE;
	}
	if ((v = att(x, "fo:break-before"))) {
		r->p.brk = is(v, "page");
		r->pmask |= P_BREAK;
	}
	if (is(att(x, "fo:break-after"), "page"))
		r->valign = 1;			/* for paragraphs it means this */
	if ((v = att(x, "fo:keep-with-next"))) {
		r->p.keep = is(v, "always");
		r->pmask |= P_KEEP;
	}
	if ((v = att(x, "style:contextual-spacing"))) {
		r->p.tight = is(v, "true");
		r->pmask |= P_TIGHT;
	}
	if ((v = att(x, "fo:background-color"))) {
		r->p.back = hex_colour(v);
		r->pmask |= P_BACK;
	}
	if ((v = att(x, "fo:border-bottom")) || (v = att(x, "fo:border"))) {
		r->p.rule = !is(v, "none");
		r->pmask |= P_RULE;
	}
}

static void tab_stop(struct xml *x, struct rough *r)
{
	const char *v = att(x, "style:type"), *l = att(x, "style:leader-style");
	int k = r->p.ntab;

	r->pmask |= P_TABS;
	if (k == NTABS)
		return;
	r->p.tab[k] = points(att(x, "style:position"));
	r->p.tabkind[k] = is(v, "center") ? 1 : is(v, "right") ? 2 : is(v, "char") ? 3 : 0;
	r->p.lead[k] = l && !is(l, "none");
	r->p.ntab++;
}

/* fo:border and the four sides: is there a line */
static int has_border(struct xml *x)
{
	static const char *const side[] = {
		"fo:border", "fo:border-top", "fo:border-bottom", "fo:border-left",
		"fo:border-right"
	};
	int i, any = -1;

	for (i = 0; i < 5; i++) {
		const char *v = att(x, side[i]);

		if (v)
			any = (any > 0) | !is(v, "none");
	}
	return any;
}

static void read_list_style(struct xml *x, const char *name)
{
	struct levels *l = levels_new(IS(x, "text:outline-style") ? "/outline" :
				      name ? name : att(x, "style:name"), 0);
	struct level *v = NULL, spare;
	int d = 1, k;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		const char *a;

		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		d++;
		if (!strncmp(x->name, "text:list-level-style-", 22) ||
		    IS(x, "text:outline-level-style")) {
			int n = (a = att(x, "text:level")) ? (int)(atoi(a) - 1u) : 0;

			v = n >= 0 && n < NLEVELS ? &l->v[n] : &spare;
			v->set = 1;
			if (!is(x->name, "text:list-level-style-bullet") &&
			    !is(x->name, "text:list-level-style-image")) {
				const char *f = att(x, "style:num-format");

				v->list = f && *f ? N_NUMBER : N_NONE;
				a = att(x, "text:display-levels");
				v->fmt = number_of(f, att(x, "style:num-suffix"),
						   a ? atoi(a) : 1);
				a = att(x, "text:start-value");
				v->start = a ? atoi(a) : 1;
			} else {
				const char *s = att(x, "text:bullet-char");

				v->list = N_BULLET;
				v->fmt = s && *s ? bullet_of(u8_get(&s, s + strlen(s))) : 0;
			}
		} else if (v && IS(x, "style:list-level-properties")) {
			int w = points(att(x, "text:min-label-width"));

			v->left = points(att(x, "text:space-before")) + w;
			v->first = -w;
		} else if (v && IS(x, "style:list-level-label-alignment")) {
			v->left = points(att(x, "fo:margin-left"));
			v->first = points(att(x, "fo:text-indent"));
		}
	}
}

/* one <style:style>, which has just been opened */
static void read_style(struct xml *x, int own, int standard)
{
	const char *f = att(x, "style:family"), *v;
	int kind = is(f, "paragraph") ? 'p' : is(f, "text") ? 't' : is(f, "table") ? 'T' :
		is(f, "table-column") ? 'C' : is(f, "table-cell") ? 'c' :
		is(f, "table-row") ? 'R' : is(f, "graphic") ? 'G' :
		is(f, "presentation") ? 'S' : is(f, "drawing-page") ? 'D' : 0;
	struct rough *r;
	int d = 1, k, cell = kind == 'c' && odf_more;

	if (!kind || (standard && kind != 'p' && !(kind == 'G' && odf_more))) {
		xml_skip(x);
		return;
	}
	if (standard && kind == 'p') {
		r = &defaults;
	} else {
		r = rough_new(kind, standard ? "/default" : att(x, "style:name"));
		r->own = own;
		if ((v = att(x, "style:display-name")))
			r->shown = xstrdup(v);
		if ((v = att(x, "style:parent-style-name")))
			r->parent = xstrdup(v);
		if ((v = att(x, "style:list-style-name")))
			r->list = xstrdup(v);
		if ((v = att(x, "style:next-style-name")))
			r->follow = xstrdup(v);
		if ((v = att(x, "style:default-outline-level")))
			r->head = atoi(v);
		if (kind == 'p' && (v = att(x, "style:master-page-name")) && *v)
			r->width = 1;
	}
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		d++;
		if (IS(x, "style:text-properties") && (strchr("ptGS", kind) || cell)) {
			text_props(x, r);
		} else if (IS(x, "style:paragraph-properties") && (strchr("pGS", kind) || cell)) {
			par_props(x, r);
			if (cell) {
				r->border = has_border(x);
				v = att(x, "fo:border");
				v = v ? v : att(x, "fo:border-top");
				v = v ? strchr(v, '#') : NULL;
				r->left = v ? hex_colour(v) : 0;
				r->width = is(att(x, "fo:border-left"), "none") &&
					is(att(x, "fo:border-right"), "none");
			}
		} else if (IS(x, "style:tab-stops")) {
			r->pmask |= P_TABS;
		} else if (IS(x, "style:tab-stop") && kind == 'p') {
			tab_stop(x, r);
		} else if (IS(x, "style:table-properties")) {
			r->width = points(att(x, "style:width"));
			r->left = points(att(x, "fo:margin-left"));
			v = att(x, "table:align");
			r->valign = is(v, "center") ? 1 : is(v, "right") ? 2 : 0;
			if (is(att(x, "fo:break-before"), "page"))
				r->p.brk = 1;
		} else if (IS(x, "style:table-column-properties")) {
			r->width = points(att(x, "style:column-width"));
		} else if (IS(x, "style:table-row-properties")) {
			v = att(x, "style:min-row-height");
			r->width = points(v ? v : att(x, "style:row-height"));
		} else if (IS(x, "style:table-cell-properties")) {
			r->back = hex_colour(att(x, "fo:background-color"));
			r->border = has_border(x);
			v = att(x, "style:vertical-align");
			r->valign = is(v, "middle") ? 1 : is(v, "bottom") ? 2 : 0;
			v = att(x, "fo:padding-left");
			v = v ? v : att(x, "fo:padding");
			r->padx = v ? points(v) + 1 : 0;
			v = att(x, "fo:padding-top");
			v = v ? v : att(x, "fo:padding");
			r->pady = v ? points(v) + 1 : 0;
			if (odf_more)
				odf_more(x, r);
		} else if (IS(x, "text:list-style")) {
			read_list_style(x, r->name);	/* the levels of an outline */
			d--;
		} else if (odf_more) {
			odf_more(x, r);
		}
	}
}

/* what stands before the text: the end of what is open now */
void odf_styles(struct xml *x, int own)
{
	int d = 1, k;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "style:style")) {
			read_style(x, own, 0);
		} else if (IS(x, "style:default-style")) {
			read_style(x, own, 1);
		} else if (IS(x, "text:list-style")) {
			read_list_style(x, NULL);
		} else if (IS(x, "style:page-layout")) {
			struct rough *r = rough_new('g', att(x, "style:name"));
			int e = 1, part = 0;

			while (e > 0 && (k = xml_next(x)) != XML_END) {
				const char *v;

				e += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
				if (k != XML_OPEN)
					continue;
				if (IS(x, "style:page-layout-properties")) {
					v = att(x, "fo:margin");
#define SIDE(name)	points(att(x, name) ? att(x, name) : v)
					r->p.tab[0] = points(att(x, "fo:page-width"));
					r->p.tab[1] = points(att(x, "fo:page-height"));
					r->p.tab[2] = SIDE("fo:margin-left");
					r->p.tab[3] = SIDE("fo:margin-right");
					r->p.tab[4] = SIDE("fo:margin-top");
					r->p.tab[5] = SIDE("fo:margin-bottom");
				} else if (IS(x, "style:columns")) {
					v = att(x, "fo:column-count");
					if (v && atoi(v) > 1)
						lose("columns on the page");
				} else if (IS(x, "style:header-style")) {
					part = 1;
				} else if (IS(x, "style:footer-style")) {
					part = 2;
				} else if (IS(x, "style:header-footer-properties") && part) {
					int h, gap = points(att(x, part == 1 ?
						"fo:margin-bottom" : "fo:margin-top"));

					/* the height has the space to the text in
					 * it; a line of text is about 240 */
					v = att(x, "fo:min-height");
					h = points(v ? v : att(x, "svg:height"));
					if (!is(att(x, "style:dynamic-spacing"), "true") &&
					    h < gap + 240)
						h = gap + 240;
					r->p.tab[5 + part] = h;
				}
			}
		} else if (IS(x, "text:outline-style")) {
			read_list_style(x, NULL);
		} else if (odf_ground && (!strncmp(x->name, "draw:", 5) ||
					  IS(x, "table:table-template"))) {
			odf_ground(x);
		} else {
			d++;
		}
	}
}

/* the letters of a paragraph: runs of spaces are one, there are elements for
 * the others */
static int spaced;

static void put_text(struct para *p, const char *s, int n, int look)
{
	char t[256];
	int k = 0;

	while (n-- > 0) {
		char c = *s++;

		if (c == '\n' || c == '\r' || c == '\t')
			c = ' ';
		if (c == ' ' && spaced)
			continue;
		spaced = c == ' ';
		t[k++] = c;
		if (k > 250 && (*s & 0xC0) != 0x80) {
			para_add(p, t, k, look);
			k = 0;
		}
	}
	if (k)
		para_add(p, t, k, look);
}

static void put_obj(struct para *p, int obj, int look)
{
	struct look l = looks[look];
	u16 c = OBJ;

	l.obj = obj;
	para_insert(p, p->n, &c, 1, look_id(&l));
	spaced = 0;
}

/* the text up to the end of what is open, put together: a field */
static void field_text(struct xml *x, struct buf *b)
{
	int d = 1, k;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k == XML_TEXT)
			buf_add(b, x->text.s, x->text.n);
	}
	buf_add(b, "", 0);
}

struct pict *odf_picture(struct xml *x)
{
	const char *name = att(x, "xlink:href");
	struct pict *q = NULL;
	uchar *b;
	size_t n;

	if (name && !strncmp(name, "./", 2))
		name += 2;
	if (name && (b = zip_all(odf_zip, name, &n))) {
		q = pict_new(b, n);
		free(b);
	}
	return q;
}

static void frame(struct xml *x, struct para *p, int look)
{
	int w = points(att(x, "svg:width")), h = points(att(x, "svg:height"));
	int d = 1, k, done = 0;
	struct pict *best = NULL;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		d++;
		if (IS(x, "draw:image")) {
			struct pict *q = odf_picture(x);

			if (q && (!best || (!best->w && q->w)))
				best = q;
		} else if (IS(x, "draw:text-box")) {
			struct para *was = p;

			lose("the places of text boxes");
			spaced = 1;
			odf_blocks(x);
			d--;
			spaced = 0;
			p = was;
			done = 1;
		} else if (IS(x, "draw:object") || IS(x, "draw:object-ole")) {
			lose("things from other programs, which are only pictures now");
		} else if (IS(x, "svg:title") || IS(x, "svg:desc")) {
			xml_skip(x);
			d--;
		}
	}
	if (best) {
		if (!w || !h) {
			w = best->w * 15;
			h = best->h * 15;
		}
		if (!best->w)
			lose("pictures of a kind that can't be shown");
		put_obj(p, obj_new(O_PICT, best, w ? w : 1440, h ? h : 1440, NULL), look);
	} else if (!done) {
		lose("drawings");
	}
}

static int span_look(int look, const char *name)
{
	struct rough *r = rough_find('t', name, 1);
	struct look l = looks[look];

	if (!r)
		r = rough_find('t', name, 0);
	if (!r)
		return look;
	rough_look(r, &l);
	return look_id(&l);
}

static void inside(struct xml *x, struct para *p, int look)
{
	int d = 1, k, n;		/* d: open elements without a look of their own */
	const char *v;

	while (d > 0) {
		x->space = 1;		/* one alone between two spans counts */
		if ((k = xml_next(x)) == XML_END)
			break;
		if (k == XML_TEXT) {
			put_text(p, x->text.s, x->text.n, look);
			continue;
		}
		if (k == XML_CLOSE) {
			d--;
			continue;
		}
		if (IS(x, "text:span")) {
			inside(x, p, span_look(look, att(x, "text:style-name")));
		} else if (IS(x, "text:s")) {
			v = att(x, "text:c");
			for (n = v ? atoi(v) : 1, n = n > 500 ? 500 : n; n > 0; n--)
				para_add(p, " ", 1, look);
			spaced = 0;
			xml_skip(x);
		} else if (IS(x, "text:tab")) {
			para_add(p, "\t", 1, look);
			spaced = 0;
			xml_skip(x);
		} else if (IS(x, "text:line-break")) {
			para_add(p, "\n", 1, look);
			spaced = 0;
			xml_skip(x);
		} else if (IS(x, "text:a")) {
			struct look l = looks[span_look(look, att(x, "text:style-name"))];

			v = att(x, "xlink:href");
			l.link = v ? link_id(v) : 0;
			inside(x, p, look_id(&l));
		} else if (IS(x, "text:note")) {
			struct place was;
			int e = 1, sp;

			while (e > 0 && (k = xml_next(x)) != XML_END) {
				e += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
				if (k == XML_OPEN && IS(x, "text:note-citation")) {
					xml_skip(x);
					e--;
				} else if (k == XML_OPEN && IS(x, "text:note-body")) {
					note_begin(p, look, &was);
					sp = spaced;
					odf_blocks(x);
					spaced = sp;
					note_end(&was);
					e--;
				}
			}
		} else if (IS(x, "draw:frame")) {
			frame(x, p, look);
		} else if (IS(x, "draw:a")) {
			d++;
		} else if (IS(x, "text:page-number") || IS(x, "text:page-count")) {
			n = IS(x, "text:page-number") ? O_PAGE : O_PAGES;
			xml_skip(x);
			put_obj(p, obj_new(n, NULL, 0, 0, NULL), look);
		} else if (IS(x, "text:date")) {
			struct buf b = { 0 };

			field_text(x, &b);
			put_obj(p, obj_new(O_DATE, NULL, 0, 0, b.s), look);
			buf_free(&b);
		} else if (IS(x, "office:annotation")) {
			lose("comments");
			xml_skip(x);
		} else if (IS(x, "text:change-start") || IS(x, "text:change")) {
			lose("the record of changes");
			xml_skip(x);
		} else if (IS(x, "text:ruby-text")) {
			xml_skip(x);
		} else if (!strncmp(x->name, "draw:", 5) || !strncmp(x->name, "dr3d:", 5)) {
			lose("drawings");
			xml_skip(x);
		} else {
			d++;		/* a field: its text; a bookmark */
		}
	}
}

static int list_now, level_now, item_new, item_start;
static int outline_num;
static struct levels *list_style;

static void paragraph(struct xml *x)
{
	const char *name = att(x, "text:style-name"), *v;
	struct rough *r = rough_find('p', name, 1), *named = r;
	struct par w;
	struct look l;
	struct para *p;
	int style, after = 0;

	if (!r)
		named = r = rough_find('p', name, 0);
	else
		named = r->parent ? rough_find('p', r->parent, 0) : NULL;
	if (named && !named->head && IS(x, "text:h") &&
	    (v = att(x, "text:outline-level")))
		named->head = atoi(v);
	style = odf_base ? 0 : rough_style(named);
	w = styles[style].p;
	l = styles[style].l;
	w.style = style;
	if (odf_base) {
		named = NULL;
		odf_base(list_now ? level_now : 0, &w, &l);
	}
	if (r != named) {
		rough_look(r, &l);
		rough_par(r, &w);
		after = r->valign;
		if (r->width && !odf_base && at.story == BODY && story[BODY].n)
			w.brk = 1;
	}
	if (list_now) {
		const struct level *q = &list_style->v[level_now];
		int own = r != named && r->pmask & P_LEFT;

		if (odf_base) {		/* there both count */
			w.left = q->left + (own ? r->p.left : 0);
			w.first = q->first + (own ? r->p.first : 0);
		} else if (!own) {
			w.left = q->left;
			w.first = q->first;
		}
		if (item_new) {
			w.list = q->list;
			w.fmt = q->fmt;
			w.level = level_now;
			w.num = list_now;
			w.start = item_start ? item_start : q->start > 1 && item_new == 2 ?
				q->start : 0;
		} else if (!own || odf_base) {
			w.first = 0;
		}
		item_new = 0;
	} else if (IS(x, "text:h") && (v = att(x, "text:outline-level")) &&
		   atoi(v) > 0 && atoi(v) <= NLEVELS && !w.list) {
		/* the numbers of chapters */
		struct levels *o = levels_find("/outline", 0);
		const struct level *q = o ? &o->v[atoi(v) - 1] : NULL;

		if (q && q->set && q->list && !is(att(x, "text:is-list-header"), "true")) {
			w.list = q->list;
			w.fmt = q->fmt;
			w.level = atoi(v) - 1;
			w.num = outline_num ? outline_num : (outline_num = ++nums);
			if (q->left || q->first) {
				w.left = q->left;
				w.first = q->first;
			} else if (!w.left && !w.first) {
				w.left = 360 + 180 * w.level;
				w.first = -w.left;
			}
		}
	}
	if (!odf_tabs_from_text) {
		int i;

		for (i = 0; i < w.ntab; i++)
			w.tab[i] += w.left;
	}
	if (at.story != BODY)
		w.brk = 0;
	if (at.brk && !at.tbl)
		w.brk = 1;
	w.start = w.list == N_NUMBER ? w.start : 0;
	p = add_para(&w, &l);
	spaced = 1;
	inside(x, p, look_id(&l));
	x->space = 0;
	if (p->n && p->s[p->n - 1] == ' ' && spaced)
		para_delete(p, p->n - 1, 1);
	if (after && at.story == BODY)
		at.brk = 1;
}

static void list(struct xml *x)
{
	const char *name = att(x, "text:style-name"), *id = att(x, "xml:id");
	const char *on = att(x, "text:continue-list");
	int was_list = list_now, was_level = level_now, d = 1, k, first = 1;
	struct levels *was_style = list_style, *l = name ? levels_find(name, 0) : NULL;
	static struct levels plain;

	if (list_now) {
		if (level_now < NLEVELS - 1)
			level_now++;
		if (l)
			list_style = l;
	} else {
		struct going *g;
		int num = 0;

		for (g = goings; g && !num; g = g->next)
			if (on ? is(g->id, on) :
			    is(att(x, "text:continue-numbering"), "true") &&
			    (!name || is(g->style, name)))
				num = g->num;
		if (num)
			first = 0;
		else
			num = ++nums;
		g = xalloc(sizeof(*g));
		g->num = num;
		g->id = xstrdup(id ? id : "");
		g->style = xstrdup(name ? name : "");
		g->next = goings;
		goings = g;
		list_now = num;
		level_now = 0;
		if (!plain.v[0].set)
			for (k = 0; k < NLEVELS; k++)
				plain.v[k] = (struct level){ N_BULLET, 0, 1, 360 * (k + 2),
							     -360, 1 };
		list_style = l ? l : odf_usual ? odf_usual : &plain;
	}
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "text:list-item") || IS(x, "text:list-header")) {
			const char *v = att(x, "text:start-value");

			item_new = IS(x, "text:list-item") ? 1 + first : 0;
			item_start = v ? atoi(v) : 0;
			first = 0;
			odf_blocks(x);
		} else {
			d++;
		}
	}
	list_now = was_list;
	level_now = was_level;
	list_style = was_style;
	item_new = 0;
}

static void table(struct xml *x)
{
	struct rough *r = rough_find('T', att(x, "table:style-name"), 2), *c;
	struct place was;
	struct table *t = NULL;
	int width[60], n = 0, d = 1, k, i, col = 0, nest = at.tbl != 0;
	int was_list = list_now;
	const char *v;

	list_now = 0;
	if (nest || odf_base)
		lose(odf_base ? "tables in text" : "tables in tables");
	nest |= odf_base != NULL;
	if (r && r->p.brk && at.story == BODY && story[BODY].n)
		at.brk = 1;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "table:table-column")) {
			v = att(x, "table:number-columns-repeated");
			c = rough_find('C', att(x, "table:style-name"), 2);
			for (i = v ? atoi(v) : 1; i > 0 && n < 60; i--)
				width[n++] = c ? c->width : 0;
			xml_skip(x);
		} else if (IS(x, "table:table-row")) {
			d++;
			if (!t && !nest) {
				if (at.brk)	/* a table has no break of its own */
					add_para(&styles[0].p, &styles[0].l);
				table_begin(n, &was);
				t = tables[at.tbl];
				for (i = 0; i < n; i++)
					t->width[i] = width[i];
				t->left = r ? r->left : 0;
				t->align = r ? r->valign : 0;
			}
			if (!nest) {
				struct rough *h = rough_find('R', att(x, "table:style-name"), 2);

				table_row();
				t->least[at.row] = h ? h->width : 0;
			}
			col = 0;
		} else if (IS(x, "table:table-cell")) {
			if (!nest && col < t->cols) {
				struct cell *q = &CELL(t, at.row, col);

				c = rough_find('c', att(x, "table:style-name"), 2);
				v = att(x, "table:number-columns-spanned");
				q->cs = v && atoi(v) > 1 ? atoi(v) > 60 ? 60 : atoi(v) : 1;
				v = att(x, "table:number-rows-spanned");
				q->rs = v && atoi(v) > 1 ? atoi(v) > 250 ? 250 : atoi(v) : 1;
				if (c) {
					q->back = c->back;
					q->valign = c->valign;
					if (c->border > 0)
						t->border = 1;
					if (c->padx)
						t->padx = c->padx - 1;
					if (c->pady)
						t->pady = c->pady - 1;
				}
				at.col = col;
			}
			col++;
			odf_blocks(x);
		} else if (IS(x, "table:covered-table-cell")) {
			col++;
			xml_skip(x);
		} else {
			d++;		/* groups of rows or columns */
		}
	}
	if (t)
		table_end(&was);
	list_now = was_list;
}

/* paragraphs, lists and tables, up to the end of what is open */
void odf_blocks(struct xml *x)
{
	int d = 1, k;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "text:p") || IS(x, "text:h")) {
			paragraph(x);
		} else if (IS(x, "text:list")) {
			list(x);
		} else if (odf_inside && odf_inside(x)) {
			;
		} else if (IS(x, "table:table")) {
			table(x);
		} else if (IS(x, "text:tracked-changes")) {
			lose("the record of changes");
			xml_skip(x);
		} else if (IS(x, "draw:frame")) {
			struct para *p = add_para(&styles[0].p, &styles[0].l);

			spaced = 1;
			frame(x, p, p->r[0].look);
		} else if (!strncmp(x->name, "draw:", 5)) {
			lose("drawings");
			xml_skip(x);
		} else if (IS(x, "office:forms") || IS(x, "text:sequence-decls") ||
			   IS(x, "text:variable-decls") || IS(x, "text:user-field-decls") ||
			   (strlen(x->name) > 7 &&
			    is(x->name + strlen(x->name) - 7, "-source"))) {
			xml_skip(x);
		} else {
			d++;		/* a section, a table of contents, ... */
		}
	}
}

int odf_begin(const char *path)
{
	odf_zip = zip_open(path);
	if (odf_zip && !zip_has(odf_zip, "content.xml")) {
		zip_close(odf_zip);
		odf_zip = NULL;
	}
	nums = outline_num = list_now = item_new = 0;
	odf_tabs_from_text = 0;
	return odf_zip != NULL;
}

void odf_end(void)
{
	roughs_free();
	while (faces) {
		struct face_name *f = faces;

		faces = f->next;
		free(f->name);
		free(f->family);
		free(f);
	}
	while (goings) {
		struct going *g = goings;

		goings = g->next;
		free(g->id);
		free(g->style);
		free(g);
	}
	zip_close(odf_zip);
	odf_zip = NULL;
}

/* ---------- writing ---------- */

void odf_len(const char *name, int twips)
{
	int v = (int)((long long)twips * 10000 / 1440);

	xwf(" %s=\"%s%d.%04din\"", name, v < 0 ? "-" : "", abs(v) / 10000, abs(v) % 10000);
}

void odf_fonts(void)
{
	int i;

	xw("<office:font-face-decls>");
	for (i = 0; i < nfonts; i++) {
		xw("<style:font-face style:name=\"");
		xw_text(fonts[i].name, -1);
		xw("\" svg:font-family=\"&apos;");
		xw_text(fonts[i].name, -1);
		xw("&apos;\"/>");
	}
	xw("</office:font-face-decls>");
}

void odf_look(const struct look *l, int m)
{
	if (!(m & ~(L_LINK | L_OBJ)))
		return;
	xw("<style:text-properties");
	if (m & L_FONT) {
		xw(" style:font-name=\"");
		xw_text(fonts[l->font].name, -1);
		xw("\"");
	}
	if (m & L_SIZE)
		xwf(" fo:font-size=\"%d%spt\"", l->size / 2, l->size & 1 ? ".5" : "");
	if (m & L_BOLD)
		xwf(" fo:font-weight=\"%s\"", l->bold ? "bold" : "normal");
	if (m & L_ITALIC)
		xwf(" fo:font-style=\"%s\"", l->italic ? "italic" : "normal");
	if (m & L_UNDER)
		xw(l->under ? " style:text-underline-style=\"solid\""
		   " style:text-underline-width=\"auto\""
		   " style:text-underline-color=\"font-color\"" :
		   " style:text-underline-style=\"none\"");
	if (m & L_STRIKE)
		xwf(" style:text-line-through-style=\"%s\"", l->strike ? "solid" : "none");
	if (m & L_SCRIPT)
		xwf(" style:text-position=\"%s\"", l->script == 1 ? "super 58%" :
		    l->script ? "sub 58%" : "0% 100%");
	if (m & L_SPACE) {
		if (l->space)
			xwf(" fo:letter-spacing=\"%s%d.%02dpt\"", l->space < 0 ? "-" : "",
			    abs(l->space) / 20, abs(l->space) % 20 * 5);
		else
			xw(" fo:letter-spacing=\"normal\"");
	}
	if (m & L_COLOUR) {
		if (l->colour == NO_COLOUR)
			xw(" style:use-window-font-color=\"true\"");
		else
			xwf(" fo:color=\"#%06x\"", l->colour);
	}
	if (m & L_BACK) {
		if (l->back == NO_COLOUR)
			xw(" fo:background-color=\"transparent\"");
		else
			xwf(" fo:background-color=\"#%06x\"", l->back);
	}
	xw("/>");
}

void odf_par(const struct par *p, int m)
{
	static const char *const align[] = { "start", "center", "end", "justify" };
	int i;

	if (!m)
		return;
	/* LibreOffice keeps these together: one alone sets the others to 0 */
	if (m & (P_BEFORE | P_AFTER | P_TIGHT))
		m |= P_BEFORE | P_AFTER | P_TIGHT;
	if (m & (P_LEFT | P_RIGHT | P_FIRST))
		m |= P_LEFT | P_RIGHT | P_FIRST;
	xw("<style:paragraph-properties");
	if (m & P_ALIGN)
		xwf(" fo:text-align=\"%s\"", align[p->align & 3]);
	if (m & P_LEFT) odf_len("fo:margin-left", p->left);
	if (m & P_RIGHT) odf_len("fo:margin-right", p->right);
	if (m & P_FIRST) odf_len("fo:text-indent", p->first);
	if (m & P_BEFORE) odf_len("fo:margin-top", p->before);
	if (m & P_AFTER) odf_len("fo:margin-bottom", p->after);
	if (m & P_LINE) {
		if (p->line < 0)
			odf_len("fo:line-height", -p->line);
		else
			xwf(" fo:line-height=\"%d%%\"", p->line);
	}
	if (m & P_BREAK) xwf(" fo:break-before=\"%s\"", p->brk ? "page" : "auto");
	if (m & P_KEEP) xwf(" fo:keep-with-next=\"%s\"", p->keep ? "always" : "auto");
	if (m & P_TIGHT) xwf(" style:contextual-spacing=\"%s\"", p->tight ? "true" : "false");
	if (m & P_BACK) {
		if (p->back == NO_COLOUR)
			xw(" fo:background-color=\"transparent\"");
		else
			xwf(" fo:background-color=\"#%06x\"", p->back);
	}
	if (m & P_RULE)
		xw(p->rule ? " fo:border-top=\"none\" fo:border-left=\"none\""
		   " fo:border-right=\"none\" fo:border-bottom=\"0.74pt solid #000000\""
		   " fo:padding=\"0in\" fo:padding-bottom=\"0.0555in\"" : " fo:border=\"none\"");
	if (!(m & P_TABS)) {
		xw("/>");
		return;
	}
	xw("><style:tab-stops>");
	for (i = 0; i < p->ntab; i++) {
		static const char *const kind[] = { "left", "center", "right", "char" };

		xw("<style:tab-stop");
		odf_len("style:position", p->tab[i]);
		xwf(" style:type=\"%s\"", kind[p->tabkind[i] & 3]);
		if (p->tabkind[i] == 3)
			xw(" style:char=\".\"");
		if (p->lead[i])
			xw(" style:leader-style=\"dotted\" style:leader-text=\".\"");
		xw("/>");
	}
	xw("</style:tab-stops></style:paragraph-properties>");
}

/* a style's name in the file: what isn't a letter or digit as _20_ */
const char *odf_style_name(int i)
{
	static char t[200];
	static const char *const own[NSTYLES] = {
		[S_NORMAL] = "Standard", [S_QUOTE] = "Quotations",
		[S_CODE] = "Preformatted_20_Text",
	};
	const char *s;
	int n = 0;

	if (i < NSTYLES && own[i])
		return own[i];
	for (s = styles[i].name; *s && n < 190; s++)
		if ((*s & 0x80) || (*s >= '0' && *s <= '9') || ((*s | 32) >= 'a' && (*s | 32) <= 'z'))
			t[n++] = *s;
		else
			n += sprintf(t + n, "_%02x_", (uchar)*s);
	t[n] = 0;
	return t;
}

/* The automatic styles of some stories: P... for each paragraph's look and
 * place, T... for each look in a paragraph of a style. Names are made of the
 * numbers in the pools, so nothing has to be looked up. Which ones have been
 * written is kept in a small table of numbers. */
static unsigned *seen;
static int nseen, cseen;

int odf_new(unsigned a, unsigned b, unsigned c)
{
	unsigned v = (a * 40503u + b) * 40503u + c, h;
	int i;

	if (!v)
		v = 1;
	if (nseen * 2 >= cseen) {
		unsigned *old = seen;
		int n = cseen;

		cseen = cseen ? cseen * 2 : 256;
		seen = xalloc(cseen * sizeof(*seen));
		for (i = 0; i < n; i++)
			if (old[i]) {
				for (h = old[i] % cseen; seen[h]; h = (h + 1) % cseen)
					;
				seen[h] = old[i];
			}
		free(old);
	}
	for (h = v % cseen; seen[h]; h = (h + 1) % cseen)
		if (seen[h] == v)
			return 0;
	seen[h] = v;
	nseen++;
	return 1;
}

/* a slide's text has no named styles: all of it is said. And each text of a
 * slide has lists of its own */
int odf_slides, odf_list;

static const char *list_name(int num)
{
	static char t[30];

	snprintf(t, sizeof(t), odf_slides ? "%d_%d" : "%d", num, odf_list);
	return t;
}

/* the look the paragraph's style has in the file: its own when all of it
 * looks alike */
static int base_look(const struct para *p)
{
	struct look l = looks[p->r[0].look];

	if (p->nr > 1 && !odf_slides)
		l = styles[pars[p->par].style].l;
	l.obj = l.link = 0;
	return look_id(&l);
}

static struct look plain_look(int look)
{
	struct look l = looks[look];

	l.obj = l.link = 0;
	return l;
}

void odf_text_styles(const struct story *s)
{
	int i, k;

	for (i = 0; i < s->n; i++) {
		const struct para *p = s->p[i];
		const struct par *w = &pars[p->par];
		int base = base_look(p);

		if (odf_new(1, p->par, base)) {
			xwf("<style:style style:name=\"P%d_%d\" style:family="
			    "\"paragraph\"", p->par, base);
			if (odf_slides) {
				struct par q = *w;

				if (w->list)	/* the list says it */
					q.left = q.first = 0;
				xw(">");
				odf_par(&q, P_ALL & ~(P_BREAK | P_KEEP | P_RULE |
					P_TIGHT | P_BACK | (w->ntab ? 0 : P_TABS)));
				odf_look(&looks[base], L_ALL &
					 ~(looks[base].back == NO_COLOUR ? L_BACK : 0));
			} else {
				xwf(" style:parent-style-name=\"%s\"", odf_style_name(w->style));
				if (w->list)
					xwf(" style:list-style-name=\"L%d\"", w->num);
				xw(">");
				odf_par(w, par_unlike(w, &styles[w->style].p));
				odf_look(&looks[base],
					 look_unlike(&looks[base], &styles[w->style].l));
			}
			xw("</style:style>");
		}
		for (k = 0; k < p->nr; k++) {
			struct look l = plain_look(p->r[k].look);
			int id = look_id(&l);

			if (id == base || !odf_new(2, id, base))
				continue;
			xwf("<style:style style:name=\"T%d_%d\" "
			    "style:family=\"text\">", id, base);
			odf_look(&l, look_unlike(&l, &looks[base]));
			xw("</style:style>");
		}
	}
}

void odf_lists(const struct story *s)
{
	static const char *const bullet[] = { "\342\200\242", "\342\227\246", "\342\226\252",
		"\342\200\223", "\342\234\223", "\342\236\224" };
	static const char *const format[] = { "1", "a", "A", "i", "I" };
	int i, k, v;

	for (i = 0; i < s->n; i++) {
		int num = pars[s->p[i]->par].num;

		if (!pars[s->p[i]->par].list || !odf_new(3, num, odf_list))
			continue;
		xwf("<text:list-style style:name=\"L%s\">", list_name(num));
		for (v = 0; v < NLEVELS; v++) {
			struct par w = pars[s->p[i]->par];

			w.left = 360 * (v + 2);
			w.first = -360;
			w.level = v;
			for (k = i; k < s->n; k++) {
				const struct par *q = &pars[s->p[k]->par];

				if (q->list && q->num == num && q->level == v) {
					w = *q;
					break;
				}
			}
			if (w.list == N_BULLET)
				xwf("<text:list-level-style-bullet text:level=\"%d\" "
				    "text:bullet-char=\"%s\">", v + 1,
				    bullet[w.fmt < 6 ? w.fmt : 0]);
			else
				xwf("<text:list-level-style-number text:level=\"%d\" "
				    "style:num-suffix=\"%s\" style:num-format=\"%s\" "
				    "text:display-levels=\"%d\">", v + 1,
				    w.fmt == FMT_ALL ? "" : w.fmt == FMT_ALL + 1 ||
				    !(w.fmt & 1) ? "." : ")",
				    format[w.fmt < FMT_ALL ? w.fmt / 2 : 0],
				    w.fmt < FMT_ALL ? 1 : v + 1);
			if (odf_slides) {
				xw("<style:list-level-properties");
				odf_len("text:space-before", w.left + w.first);
				odf_len("text:min-label-width", -w.first);
				xw(w.list == N_BULLET ? "/></text:list-level-style-bullet>" :
				   "/></text:list-level-style-number>");
				continue;
			}
			xw("<style:list-level-properties text:list-level-position-and-"
			   "space-mode=\"label-alignment\"><style:list-level-label-"
			   "alignment text:label-followed-by=\"listtab\"");
			odf_len("text:list-tab-stop-position", w.left);
			odf_len("fo:margin-left", w.left);
			odf_len("fo:text-indent", w.first);
			xw("/></style:list-level-properties>");
			xw(w.list == N_BULLET ? "</text:list-level-style-bullet>" :
			   "</text:list-level-style-number>");
		}
		xw("</text:list-style>");
	}
}

void odf_none(void)
{
	free(seen);
	seen = NULL;
	nseen = cseen = 0;
}

static void write_object(const struct obj *o)
{
	static int count;

	switch (o->kind) {
	case O_PAGE:
		xw("<text:page-number text:select-page=\"current\">1</text:page-number>");
		break;
	case O_PAGES:
		xwf("<text:page-count>%d</text:page-count>", npages);
		break;
	case O_DATE:
		xw("<text:date text:fixed=\"true\">");
		xw_text(o->text ? o->text : "", -1);
		xw("</text:date>");
		break;
	case O_PICT:
		xwf("<draw:frame draw:name=\"Image%d\" text:anchor-type=\"as-char\"", ++count);
		odf_len("svg:width", o->w);
		odf_len("svg:height", o->h);
		xwf("><draw:image xlink:href=\"Pictures/%d.%s\" xlink:type=\"simple\" "
		    "xlink:show=\"embed\" xlink:actuate=\"onLoad\"/></draw:frame>",
		    o->pict->id, o->pict->type);
	}
}

static void write_letters(const u16 *s, int n, int *space)
{
	int i, from = 0;

	for (i = 0; i <= n; i++) {
		int c = i < n ? s[i] : 0, k;

		if (i < n && c != '\t' && c != BREAK && (c != ' ' || !*space)) {
			*space = c == ' ';
			continue;
		}
		xw_u16(s + from, i - from);
		if (c == '\t')
			xw("<text:tab/>");
		else if (c == BREAK)
			xw("<text:line-break/>");
		else if (c == ' ') {
			for (k = 1; i + k < n && s[i + k] == ' '; k++)
				;
			xwf("<text:s text:c=\"%d\"/>", k);
			i += k - 1;
		}
		if (i < n)
			*space = 0;
		from = i + 1;
	}
}

static void write_para(const struct para *p)
{
	const struct par *w = &pars[p->par];
	int head = odf_slides ? 0 : styles[w->style].head, base = base_look(p), k, i = 0, space = 1;
	int nstay = p->n;

	/* a space at the very end would be lost */
	if (nstay && p->s[nstay - 1] == ' ')
		nstay--;
	if (head)
		xwf("<text:h text:style-name=\"P%d_%d\" text:outline-level=\"%d\">",
		    p->par, base, head);
	else
		xwf("<text:p text:style-name=\"P%d_%d\">", p->par, base);
	for (k = 0; k < p->nr; k++) {
		/* a copy: look_id() may move them */
		struct look own = looks[p->r[k].look], q = plain_look(p->r[k].look);
		const struct look *l = &own;
		int id = look_id(&q), n = p->r[k].n;

		if (!n)
			continue;
		if (l->link) {
			xw("<text:a xlink:type=\"simple\" xlink:href=\"");
			xw_text(links[l->link], -1);
			xw("\">");
		}
		if (id != base)
			xwf("<text:span text:style-name=\"T%d_%d\">", id, base);
		if (l->obj) {
			write_object(&objs[l->obj]);
			space = 0;
		} else if (i + n > nstay) {
			write_letters(p->s + i, n - 1, &space);
			xw("<text:s/>");
		} else {
			write_letters(p->s + i, n, &space);
		}
		if (id != base)
			xw("</text:span>");
		if (l->link)
			xw("</text:a>");
		i += n;
	}
	xw(head ? "</text:h>" : "</text:p>");
}

/* paragraphs a to b - 1, which are in no table or in one cell */
void odf_paras(const struct story *s, int a, int b)
{
	int open = 0, num = 0, i, k;	/* how many lists are open */

	for (i = a; i < b; i++) {
		const struct par *w = &pars[s->p[i]->par];
		int want = w->list ? w->level + 1 : 0;

		if (open && (!want || w->num != num)) {
			for (; open; open--)
				xw("</text:list-item></text:list>");
		}
		if (want) {
			while (open > want) {
				xw("</text:list-item></text:list>");
				open--;
			}
			if (open == want)
				xw("</text:list-item>");
			for (k = open; k < want; k++) {
				if (!k) {
					num = w->num;
					xwf("<text:list text:style-name=\"L%s\"", list_name(num));
					if (odf_new(5, num, odf_list))
						xwf(" xml:id=\"list%s\">", list_name(num));
					else
						xwf(" text:continue-list=\"list%s\">", list_name(num));
				} else {
					xw("<text:list>");
				}
				if (k < want - 1)
					xw("<text:list-item>");
			}
			open = want;
			if (w->start && w->list == N_NUMBER)
				xwf("<text:list-item text:start-value=\"%d\">", w->start);
			else
				xw("<text:list-item>");
		}
		write_para(s->p[i]);
	}
	for (; open; open--)
		xw("</text:list-item></text:list>");
}

const char *odf_mime(const char *t)
{
	return !strcmp(t, "jpg") ? "image/jpeg" : !strcmp(t, "png") ? "image/png" :
		!strcmp(t, "gif") ? "image/gif" : !strcmp(t, "bmp") ? "image/bmp" :
		!strcmp(t, "svg") ? "image/svg+xml" : "";
}

void odf_part(const char *name)
{
	xw_flush();
	zout_file(name, 1);
	xw("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
}
