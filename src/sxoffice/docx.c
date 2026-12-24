/*
 * docx.c - reading and writing Word's documents (.docx).
 *
 * Such a file is a zip with word/document.xml (the text), styles.xml,
 * numbering.xml (the lists), and a part for each header and footer; which
 * part is which is in the .rels files, by number. What isn't said in the
 * text comes from the paragraph's style, what isn't said there from the
 * table's style, and then from the defaults for the whole document.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "import.h"

#define EMU	635			/* in a twip */

/* ---------- reading: parts and their numbers ---------- */

static struct zip *z;

struct rel {
	struct rel *next;
	char *id, *to;
	int outside;
};
static struct rel *rels;		/* of the part that is read now */

static const char *att(struct xml *x, const char *n) { return xml_att(x, n); }
static const char *val(struct xml *x) { return xml_att(x, "w:val"); }
static int is(const char *a, const char *b) { return a && !strcmp(a, b); }
/* no more than a damaged file's nonsense can be reckoned with */
static int num(const char *s)
{
	int n = s ? atoi(s) : 0;

	return n > 20000000 ? 20000000 : n < -20000000 ? -20000000 : n;
}

/* <w:b/> and so on: on, unless it says it isn't */
static int on(struct xml *x)
{
	const char *v = val(x);

	return !v || !(is(v, "0") || is(v, "false") || is(v, "off") || is(v, "none"));
}

static void rels_free(struct rel *r)
{
	struct rel *n;

	for (; r; r = n) {
		n = r->next;
		free(r->id);
		free(r->to);
		free(r);
	}
}

/* word/document.xml's are in word/_rels/document.xml.rels */
static struct rel *rels_read(const char *part)
{
	char name[200];
	const char *s = strrchr(part, '/');
	struct rel *list = NULL;
	struct xml *x;
	int k, n = s ? s + 1 - part : 0;

	snprintf(name, sizeof(name), "%.*s_rels/%s.rels", n, part, part + n);
	x = xml_open(z, name);
	while (x && (k = xml_next(x)) != XML_END) {
		const char *id, *to;
		struct rel *r;

		if (k != XML_OPEN || !IS(x, "Relationship"))
			continue;
		id = att(x, "Id");
		to = att(x, "Target");
		if (!id || !to)
			continue;
		r = xalloc(sizeof(*r));
		r->id = xstrdup(id);
		r->outside = is(att(x, "TargetMode"), "External");
		if (r->outside || *to == '/') {
			r->to = xstrdup(to + (*to == '/'));
		} else {
			snprintf(name, sizeof(name), "%.*s%s", n, part, to);
			r->to = xstrdup(!strncmp(to, "../", 3) ? to + 3 : name);
		}
		r->next = list;
		list = r;
	}
	xml_close(x);
	return list;
}

static struct rel *rel_find(const char *id)
{
	struct rel *r;

	for (r = rels; r && !is(id, r->id); r = r->next)
		;
	return r;
}

/* ---------- styles ---------- */

static char *minor, *major;		/* the theme's fonts */
static char *normal;			/* the style of paragraphs without one */
static int compat;

static int highlight(const char *v)
{
	static const struct { const char *name; int rgb; } h[] = {
		{ "yellow", 0xFFFF00 }, { "green", 0x00FF00 }, { "cyan", 0x00FFFF },
		{ "magenta", 0xFF00FF }, { "blue", 0x0000FF }, { "red", 0xFF0000 },
		{ "darkBlue", 0x000080 }, { "darkCyan", 0x008080 }, { "darkGreen", 0x008000 },
		{ "darkMagenta", 0x800080 }, { "darkRed", 0x800000 }, { "darkYellow", 0x808000 },
		{ "darkGray", 0x808080 }, { "lightGray", 0xC0C0C0 }, { "black", 0 },
		{ "white", 0xFFFFFF },
	};
	unsigned i;

	for (i = 0; i < sizeof(h) / sizeof(h[0]); i++)
		if (is(v, h[i].name))
			return h[i].rgb;
	return NO_COLOUR;
}

static int shade(struct xml *x)
{
	const char *v = val(x);
	int c = hex_colour(att(x, "w:fill"));

	return is(v, "solid") ? hex_colour(att(x, "w:color")) : c;
}

/* what is in <w:rPr> */
static void run_props(struct xml *x, struct rough *r, char **style)
{
	int d = 1, k;
	const char *v;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		d++;
		if (IS(x, "w:rStyle") && style) {
			free(*style);
			*style = val(x) ? xstrdup(val(x)) : NULL;
		} else if (IS(x, "w:rFonts")) {
			const char *t = att(x, "w:asciiTheme");

			t = t ? t : att(x, "w:hAnsiTheme");
			v = att(x, "w:ascii");
			v = v ? v : att(x, "w:hAnsi");
			if (t)
				v = !strncmp(t, "major", 5) ? major : minor;
			if (v) {
				r->l.font = font_id(v);
				r->lmask |= L_FONT;
			}
		} else if (IS(x, "w:b")) {
			r->l.bold = on(x);
			r->lmask |= L_BOLD;
		} else if (IS(x, "w:i")) {
			r->l.italic = on(x);
			r->lmask |= L_ITALIC;
		} else if (IS(x, "w:u")) {
			r->l.under = val(x) && on(x);
			r->lmask |= L_UNDER;
		} else if (IS(x, "w:strike") || IS(x, "w:dstrike")) {
			r->l.strike = on(x);
			r->lmask |= L_STRIKE;
		} else if (IS(x, "w:caps")) {
			r->caps = on(x) ? 1 : -1;
		} else if (IS(x, "w:vertAlign")) {
			v = val(x);
			r->l.script = is(v, "superscript") ? 1 : is(v, "subscript") ? 2 : 0;
			r->lmask |= L_SCRIPT;
		} else if (IS(x, "w:color")) {
			r->l.colour = hex_colour(val(x));
			r->lmask |= L_COLOUR;
		} else if (IS(x, "w:highlight")) {
			r->l.back = highlight(val(x));
			r->lmask |= L_BACK;
		} else if (IS(x, "w:shd")) {
			if (!(r->lmask & L_BACK) || r->l.back == NO_COLOUR)
				r->l.back = shade(x);
			r->lmask |= L_BACK;
		} else if (IS(x, "w:sz")) {
			if (num(val(x)) > 1) {
				r->l.size = num(val(x));
				r->lmask |= L_SIZE;
			}
		} else if (IS(x, "w:rPrChange")) {	/* how it was before */
			xml_skip(x);
			d--;
		}
	}
}

/* sections: a paragraph in the middle of the text may end one */
struct section {
	int w, h, left, right, top, bottom, head, foot, title, there;
	char *header, *footer;
};
static struct section sect;
static int sect_from;			/* its first paragraph in the body */

static int border_on(struct xml *x)
{
	const char *v = val(x);

	return v && !is(v, "nil") && !is(v, "none");
}

static void section(struct xml *x)
{
	struct section s = sect;
	int d = 1, k, on_page = 1;

	s.title = 0;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		d++;
		if (IS(x, "w:pgSz")) {
			s.w = num(att(x, "w:w"));
			s.h = num(att(x, "w:h"));
		} else if (IS(x, "w:pgMar")) {
			s.left = num(att(x, "w:left")) + num(att(x, "w:gutter"));
			s.right = num(att(x, "w:right"));
			s.top = abs(num(att(x, "w:top")));
			s.bottom = abs(num(att(x, "w:bottom")));
			s.head = num(att(x, "w:header"));
			s.foot = num(att(x, "w:footer"));
		} else if (IS(x, "w:headerReference") || IS(x, "w:footerReference")) {
			const char *t = att(x, "w:type"), *id = att(x, "r:id");
			char **to = IS(x, "w:headerReference") ? &s.header : &s.footer;

			if (is(t, "even"))
				lose("other headers on left pages");
			if (id && (!t || is(t, "default")))
				*to = rel_find(id) ? rel_find(id)->to : NULL;
		} else if (IS(x, "w:titlePg")) {
			s.title = on(x);
		} else if (IS(x, "w:type")) {
			on_page = !is(val(x), "continuous");
		} else if (IS(x, "w:cols") && num(att(x, "w:num")) > 1) {
			lose("columns on the page");
		}
	}
	if (sect.there && (s.w != sect.w || s.h != sect.h))
		lose("pages of different sizes");
	s.there = 1;
	if (on_page && sect_from > 0 && sect_from == story[BODY].n) {
		at.brk = 1;		/* it is one paragraph, still to come */
	} else if (on_page && sect_from > 0) {
		struct para *p = story[BODY].p[sect_from];

		if (!p->tbl) {
			struct par w = pars[p->par];

			w.brk = 1;
			p->par = par_id(&w);
		}
	}
	sect = s;
}

static int sect_ends;			/* the paragraph that is read ends one */

/* what is in <w:pPr>; r->num: the list, 0 none, -1 nothing said */
static void par_props(struct xml *x, struct rough *r, char **style, struct rough *mark)
{
	int d = 1, k, i;
	const char *v;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		d++;
		if (IS(x, "w:pStyle") && style) {
			free(*style);
			*style = val(x) ? xstrdup(val(x)) : NULL;
		} else if (IS(x, "w:jc")) {
			v = val(x);
			r->p.align = is(v, "center") ? A_CENTRE : is(v, "right") ||
				is(v, "end") ? A_RIGHT : is(v, "both") ||
				is(v, "distribute") ? A_JUSTIFY : A_LEFT;
			r->pmask |= P_ALIGN;
		} else if (IS(x, "w:ind")) {
			v = att(x, "w:left");
			if ((v = v ? v : att(x, "w:start"))) {
				r->p.left = num(v);
				r->pmask |= P_LEFT;
			}
			v = att(x, "w:right");
			if ((v = v ? v : att(x, "w:end"))) {
				r->p.right = num(v);
				r->pmask |= P_RIGHT;
			}
			if ((v = att(x, "w:firstLine"))) {
				r->p.first = num(v);
				r->pmask |= P_FIRST;
			}
			if ((v = att(x, "w:hanging"))) {
				r->p.first = -num(v);
				r->pmask |= P_FIRST;
			}
		} else if (IS(x, "w:spacing")) {
			if ((v = att(x, "w:before"))) {
				r->p.before = num(v);
				r->pmask |= P_BEFORE;
			}
			if ((v = att(x, "w:after"))) {
				r->p.after = num(v);
				r->pmask |= P_AFTER;
			}
			if (is(att(x, "w:beforeAutospacing"), "1")) {
				r->p.before = 280;
				r->pmask |= P_BEFORE;
			}
			if (is(att(x, "w:afterAutospacing"), "1")) {
				r->p.after = 280;
				r->pmask |= P_AFTER;
			}
			if ((v = att(x, "w:line")) && num(v)) {
				const char *how = att(x, "w:lineRule");

				i = num(v);
				r->p.line = is(how, "exact") ? -i :
					is(how, "atLeast") ? 100 : (i * 100 + 120) / 240;
				r->pmask |= P_LINE;
			}
		} else if (IS(x, "w:contextualSpacing")) {
			r->p.tight = on(x);
			r->pmask |= P_TIGHT;
		} else if (IS(x, "w:keepNext")) {
			r->p.keep = on(x);
			r->pmask |= P_KEEP;
		} else if (IS(x, "w:pageBreakBefore")) {
			r->p.brk = on(x);
			r->pmask |= P_BREAK;
		} else if (IS(x, "w:shd")) {
			r->p.back = shade(x);
			r->pmask |= P_BACK;
		} else if (IS(x, "w:pBdr")) {
			r->p.rule = 0;
			r->pmask |= P_RULE;
		} else if (IS(x, "w:bottom")) {
			r->p.rule = border_on(x);
		} else if (IS(x, "w:tab")) {
			r->pmask |= P_TABS;
			if (r->p.ntab < NTABS) {
				i = r->p.ntab++;
				v = val(x);
				r->p.tab[i] = num(att(x, "w:pos"));
				r->p.tabkind[i] = is(v, "clear") ? 9 : is(v, "center") ? 1 :
					is(v, "right") || is(v, "end") ? 2 :
					is(v, "decimal") ? 3 : 0;
				v = att(x, "w:leader");
				r->p.lead[i] = v && !is(v, "none");
			}
		} else if (IS(x, "w:outlineLvl")) {
			if (val(x) && num(val(x)) < 9)
				r->head = num(val(x)) + 1;
		} else if (IS(x, "w:ilvl")) {
			r->level = num(val(x));
			if (r->level < 0 || r->level >= NLEVELS)
				r->level = NLEVELS - 1;
		} else if (IS(x, "w:numId")) {
			r->num = num(val(x));
		} else if (IS(x, "w:rPr")) {
			struct rough spare = { .num = -1 };

			run_props(x, mark ? mark : &spare, NULL);
			d--;
		} else if (IS(x, "w:sectPr")) {
			section(x);
			sect_ends = 1;
			d--;
		} else if (IS(x, "w:pPrChange")) {
			xml_skip(x);
			d--;
		}
	}
}

/* <w:tblPr>, of a table or a table style */
static void table_props(struct xml *x, struct rough *r, char **style)
{
	int d = 1, k, part = 0;
	const char *v;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		d++;
		if (IS(x, "w:tblStyle") && style) {
			free(*style);
			*style = val(x) ? xstrdup(val(x)) : NULL;
		} else if (IS(x, "w:jc")) {
			v = val(x);
			r->valign = is(v, "center") ? 1 : is(v, "right") || is(v, "end") ? 2 : 0;
		} else if (IS(x, "w:tblInd")) {
			r->left = num(att(x, "w:w"));
		} else if (IS(x, "w:tblBorders")) {
			part = 1;
			if (r->border < 0)
				r->border = 0;
		} else if (IS(x, "w:tblCellMar")) {
			part = 2;
		} else if (IS(x, "w:tblLook")) {
			v = val(x);
			r->level = v ? (int)strtol(v, NULL, 16) : 0;
			if (att(x, "w:firstRow"))
				r->level = is(att(x, "w:firstRow"), "1") * 0x20 +
					is(att(x, "w:firstColumn"), "1") * 0x80 +
					is(att(x, "w:noHBand"), "1") * 0x200;
		} else if (part == 1 && border_on(x)) {
			r->border = 1;
		} else if (part == 2) {
			if (IS(x, "w:left") || IS(x, "w:start")) {
				r->padx = num(att(x, "w:w")) + 1;
			} else if (IS(x, "w:top")) {
				r->pady = num(att(x, "w:w")) + 1;
			}
		}
	}
}

/* <w:tcPr>: how a cell looks */
struct cell_props {
	int span, merge;		/* 1: goes on from above, 2: begins */
	int back, valign, border;
};

static void cell_props(struct xml *x, struct cell_props *c)
{
	int d = 1, k, part = 0;
	const char *v;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		d++;
		if (IS(x, "w:gridSpan")) {
			c->span = num(val(x));
		} else if (IS(x, "w:vMerge")) {
			c->merge = is(val(x), "restart") ? 2 : 1;
		} else if (IS(x, "w:shd")) {
			c->back = shade(x);
		} else if (IS(x, "w:vAlign")) {
			v = val(x);
			c->valign = is(v, "center") ? 1 : is(v, "bottom") ? 2 : 0;
		} else if (IS(x, "w:tcBorders")) {
			part = 1;
		} else if (part && border_on(x)) {
			c->border = 1;
		}
	}
}

static void read_styles(void)
{
	struct xml *x = xml_open(z, "word/styles.xml");
	struct rough *r = NULL, *t;
	char name[120];
	int k, kind = 0;
	const char *v;

	while (x && (k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (IS(x, "w:rPrDefault") || IS(x, "w:pPrDefault")) {
			r = &defaults;
			kind = 'p';
		} else if (IS(x, "w:latentStyles")) {
			xml_skip(x);
		} else if (IS(x, "w:style")) {
			v = att(x, "w:type");
			kind = is(v, "character") ? 't' : is(v, "table") ? 'T' :
				is(v, "numbering") ? 'l' : 'p';
			r = rough_new(kind, att(x, "w:styleId"));
			if (kind == 'p' && is(att(x, "w:default"), "1") && !normal)
				normal = xstrdup(r->name);
		} else if (!r) {
			continue;
		} else if (IS(x, "w:name") && !r->shown) {
			r->shown = val(x) ? xstrdup(val(x)) : NULL;
		} else if (IS(x, "w:basedOn")) {
			r->parent = val(x) ? xstrdup(val(x)) : NULL;
		} else if (IS(x, "w:next")) {
			r->follow = val(x) ? xstrdup(val(x)) : NULL;
		} else if (IS(x, "w:pPr")) {
			par_props(x, r, NULL, NULL);
		} else if (IS(x, "w:rPr")) {
			run_props(x, r, NULL);
		} else if (IS(x, "w:tblPr")) {
			table_props(x, r, NULL);
		} else if (IS(x, "w:tcPr")) {
			struct cell_props c = { .back = NO_COLOUR };

			cell_props(x, &c);
			r->back = c.back;
		} else if (IS(x, "w:tblStylePr") && kind == 'T') {
			/* a part of the table: a style of its own here */
			v = att(x, "w:type");
			t = r;
			snprintf(name, sizeof(name), "%.90s/%.20s", t->name, v ? v : "");
			r = rough_new('q', name);
			while ((k = xml_next(x)) != XML_END) {
				if (k == XML_CLOSE && IS(x, "w:tblStylePr"))
					break;
				if (k != XML_OPEN)
					continue;
				if (IS(x, "w:rPr")) {
					run_props(x, r, NULL);
				} else if (IS(x, "w:pPr")) {
					par_props(x, r, NULL, NULL);
				} else if (IS(x, "w:tcPr")) {
					struct cell_props c = { .back = NO_COLOUR };

					cell_props(x, &c);
					r->back = c.back;
				}
			}
			r = t;
		}
	}
	xml_close(x);
}

static void read_theme(void)
{
	struct xml *x = xml_open(z, "word/theme/theme1.xml");
	char **to = NULL;
	int k;

	while (x && (k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (IS(x, "a:majorFont"))
			to = &major;
		else if (IS(x, "a:minorFont"))
			to = &minor;
		else if (IS(x, "a:latin") && to && !*to && att(x, "typeface"))
			*to = xstrdup(att(x, "typeface"));
		else if (IS(x, "a:fmtScheme"))
			break;
	}
	xml_close(x);
	if (!minor)
		minor = xstrdup("Calibri");
	if (!major)
		major = xstrdup("Cambria");
}

/* Lists: a "num" uses the levels of an "abstractNum". Those that use the same
 * one are counted together, unless a num says where it starts. Their levels
 * are kept under the names a1, a2, ... and n1, n2, ... */
static int counts;
struct count {
	struct count *next;
	int id, abstract, num;		/* num: in struct par */
};
static struct count *count_list;

static void read_numbering(void)
{
	struct xml *x = xml_open(z, "word/numbering.xml");
	struct levels *l = NULL;
	struct level *v = NULL;
	struct count *c = NULL, *q;
	int k, in_num = 0;
	char name[24];
	const char *s;
	char fmt[24] = "";

	while (x && (k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (IS(x, "w:abstractNum")) {
			snprintf(name, sizeof(name), "a%d", num(att(x, "w:abstractNumId")));
			l = levels_new(name, 0);
			in_num = 0;
			v = NULL;
		} else if (IS(x, "w:num")) {
			c = xalloc(sizeof(*c));
			c->id = num(att(x, "w:numId"));
			c->abstract = -1;
			c->next = count_list;
			count_list = c;
			snprintf(name, sizeof(name), "n%d", c->id);
			l = levels_new(name, 0);
			in_num = 1;
			v = NULL;
		} else if (IS(x, "w:abstractNumId") && in_num) {
			struct levels *a;

			c->abstract = num(val(x));
			snprintf(name, sizeof(name), "a%d", c->abstract);
			a = levels_find(name, 0);
			if (a)
				memcpy(l->v, a->v, sizeof(l->v));
			for (q = c->next; q && q->abstract != c->abstract; q = q->next)
				;
			c->num = q ? q->num : ++counts;
		} else if ((IS(x, "w:lvl") || IS(x, "w:lvlOverride")) && l) {
			int n = num(att(x, "w:ilvl"));

			v = n >= 0 && n < NLEVELS ? &l->v[n] : NULL;
			if (v && !v->set)
				*v = (struct level){ N_NUMBER, 0, 1, 720 * (n + 1), -360, 1 };
			strcpy(fmt, "decimal");
		} else if (!v) {
			continue;
		} else if (IS(x, "w:startOverride")) {
			v->start = num(val(x));
			if (v == l->v)
				c->num = ++counts;	/* counted by itself */
		} else if (IS(x, "w:start")) {
			v->start = num(val(x));
		} else if (IS(x, "w:numFmt")) {
			snprintf(fmt, sizeof(fmt), "%s", val(x) ? val(x) : "");
			v->list = is(fmt, "bullet") ? N_BULLET : is(fmt, "none") ? N_NONE : N_NUMBER;
		} else if (IS(x, "w:lvlText")) {
			s = val(x);
			if (v->list == N_BULLET) {
				v->fmt = s && *s ? bullet_of(u8_get(&s, s + strlen(s))) : 0;
			} else if (v->list == N_NUMBER) {
				const char *e = s ? strrchr(s, '%') : NULL;

				v->fmt = number_of(fmt, e && e[1] ? e + 2 : NULL,
						   e && strchr(s, '%') != e ? 2 : 1);
				if (!e)
					v->list = N_NONE;
			}
		} else if (IS(x, "w:ind")) {
			s = att(x, "w:left");
			v->left = num(s ? s : att(x, "w:start"));
			s = att(x, "w:hanging");
			v->first = s ? -num(s) : num(att(x, "w:firstLine"));
		}
	}
	xml_close(x);
}

/* ---------- the text ---------- */

static void blocks(struct xml *x);

/* the paragraph that is read */
static struct para *now;
static struct par now_par;
static int now_look;			/* its style's */
static int now_caps;
static int break_waits;			/* a page break came: what follows goes on */

/* fields: what they are, then what they show */
static struct field {
	struct buf code, text;
	int shows, kind;		/* kind: O_... + 1; 0: only its text */
	int link;
	int look;			/* its text's + 1 */
} fields[6];
static int nfields;

/* the table that is read: its style, the row */
static struct in_table {
	struct rough *style, *part[4];
	int look, row;
} tab;

static void goes_on(void)
{
	struct par w = now_par;

	if (!break_waits)
		return;
	break_waits = 0;
	if (at.tbl)
		return;
	if (!now->n && !w.list) {	/* nothing came before it: this one begins a page */
		w = pars[now->par];
		w.brk = 1;
		now->par = par_id(&w);
		return;
	}
	w.brk = at.story == BODY;
	w.list = N_NONE;
	w.start = 0;
	now = add_para(&w, &looks[now_look]);
}

static void put(const char *s, int n, int look)
{
	struct field *f = nfields ? &fields[nfields - 1] : NULL;
	struct look l = looks[look];
	int i;

	for (i = 0; i < nfields; i++)
		if (!fields[i].shows)
			return;
	if (f && f->kind) {
		buf_add(&f->text, s, n);
		f->look = look + 1;
		return;
	}
	for (i = 0; i < nfields; i++)
		if (fields[i].link)
			l.link = fields[i].link;
	goes_on();
	para_add(now, s, n, look_id(&l));
}

static void put_obj(int obj, int look)
{
	struct look l = looks[look];
	u16 c = OBJ;

	goes_on();
	l.obj = obj;
	para_insert(now, now->n, &c, 1, look_id(&l));
}

/* the code of a field is all there */
static void field_kind(struct field *f)
{
	char *s = f->code.s ? f->code.s : "", *e;

	while (*s == ' ')
		s++;
	if (!strncasecmp(s, "PAGE", 4) && (uchar)(s[4] | 32) <= ' ') {
		f->kind = O_PAGE + 1;
	} else if (!strncasecmp(s, "NUMPAGES", 8) || !strncasecmp(s, "SECTIONPAGES", 12)) {
		f->kind = O_PAGES + 1;
	} else if (!strncasecmp(s, "DATE", 4) || !strncasecmp(s, "TIME", 4)) {
		f->kind = O_DATE + 1;
	} else if (!strncasecmp(s, "HYPERLINK", 9) && (s = strchr(s, '"')) &&
		   (e = strchr(s + 1, '"'))) {
		*e = 0;
		if (e > s + 1)
			f->link = link_id(s + 1);
	}
}

static void field_begin(void)
{
	if (nfields < 6) {
		buf_free(&fields[nfields].code);
		buf_free(&fields[nfields].text);
		memset(&fields[nfields], 0, sizeof(fields[0]));
	}
	nfields++;
	if (nfields > 6)
		nfields = 6;
}

static void field_end(int look)
{
	struct field *f;

	if (!nfields)
		return;
	f = &fields[nfields - 1];
	if (!f->shows)
		field_kind(f);
	nfields--;
	if (f->look)
		look = f->look - 1;
	if (f->kind == O_DATE + 1)
		put_obj(obj_new(O_DATE, NULL, 0, 0, f->text.s ? f->text.s : ""), look);
	else if (f->kind)
		put_obj(obj_new(f->kind - 1, NULL, 0, 0, NULL), look);
}

static void picture(const char *id, int w, int h, int look)
{
	struct rel *r = rel_find(id);
	struct pict *p = NULL;
	uchar *b;
	size_t n;

	if (r && !r->outside && (b = zip_all(z, r->to, &n))) {
		p = pict_new(b, n);
		free(b);
	}
	if (!p) {
		lose("pictures that aren't in the file");
		return;
	}
	if (!p->w)
		lose("pictures of a kind that can't be shown");
	if (w < 1 || h < 1) {
		w = p->w ? p->w * 15 : 1440;
		h = p->h ? p->h * 15 : 1440;
	}
	put_obj(obj_new(O_PICT, p, w, h, NULL), look);
}

/* "...width:100pt;height:50pt..." of an old drawing */
static int style_len(const char *s, const char *name)
{
	const char *v = s ? strstr(s, name) : NULL;

	return v ? points(v + strlen(name)) : 0;
}

/* a drawing: the picture in it, or the text of a text box */
static void drawing(struct xml *x, int look)
{
	int d = 1, k, w = 0, h = 0, any = 0;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		d++;
		if (IS(x, "wp:extent")) {
			w = num(att(x, "cx")) / EMU;
			h = num(att(x, "cy")) / EMU;
		} else if (IS(x, "wp:anchor")) {
			lose("the places of pictures that text flows around");
		} else if (IS(x, "a:blip")) {
			const char *id = att(x, "r:embed");

			picture(id ? id : att(x, "r:link"), w, h, look);
			any = 1;
		} else if (IS(x, "v:shape") || IS(x, "v:rect")) {
			w = style_len(att(x, "style"), "width:");
			h = style_len(att(x, "style"), "height:");
		} else if (IS(x, "v:imagedata")) {
			picture(att(x, "r:id"), w, h, look);
			any = 1;
		} else if (IS(x, "w:txbxContent")) {
			struct para *was = now;
			struct par was_par = now_par;
			int was_look = now_look, was_fields = nfields, was_caps = now_caps;

			lose("the places of text boxes");
			nfields = 0;
			blocks(x);
			nfields = was_fields;
			now = was;
			now_par = was_par;
			now_look = was_look;
			now_caps = was_caps;
			d--;
			any = 1;
		} else if (IS(x, "c:chart")) {
			lose("charts");
			any = 1;
		} else if (IS(x, "mc:Fallback")) {
			xml_skip(x);
			d--;
		}
	}
	if (!any)
		lose("drawings");
}

static struct xml *notes_x[2];

/* the text of note id, which is in a part of its own. They come in order
 * nearly always, so the reading goes on where it stopped. */
static void note(int end, int id, int look)
{
	static const char *const part[] = { "word/footnotes.xml", "word/endnotes.xml" };
	struct para *was = now;
	struct par was_par = now_par;
	struct rel *was_rels = rels;
	struct place was_at;
	int was_look = now_look, try, k, found = 0, was_waits = break_waits;
	int was_caps = now_caps;

	for (try = 0; try < 2 && !found; try++) {
		struct xml *x = notes_x[end];

		if (!x)
			x = notes_x[end] = xml_open(z, part[end]);
		if (!x)
			return;
		while (!found && (k = xml_next(x)) != XML_END)
			if (k == XML_OPEN && (IS(x, "w:footnote") || IS(x, "w:endnote"))) {
				if (num(att(x, "w:id")) == id)
					found = 1;
				else
					xml_skip(x);
			}
		if (!found) {
			xml_close(x);
			notes_x[end] = NULL;
		}
	}
	if (!found)
		return;
	rels = rels_read(part[end]);
	note_begin(now, look, &was_at);
	blocks(notes_x[end]);
	note_end(&was_at);
	rels_free(rels);
	rels = was_rels;
	now = was;
	now_par = was_par;
	now_look = was_look;
	now_caps = was_caps;
	break_waits = was_waits;
}

static void trim(struct buf *b)
{
	int i = 0;

	while (b->n && (uchar)b->s[b->n - 1] <= ' ')
		b->n--;
	while (i < b->n && (uchar)b->s[i] <= ' ')
		i++;
	b->n -= i;
	memmove(b->s, b->s + i, b->n);
	b->s[b->n] = 0;
}

static int caps_of(const struct rough *r, int caps)
{
	int deep;

	for (deep = 0; r && deep < 20; deep++) {
		if (r->caps)
			return r->caps > 0;
		r = r->parent ? rough_find(r->kind, r->parent, 0) : NULL;
	}
	return caps;
}

/* one <w:r> */
static void run(struct xml *x, int look)
{
	struct rough own = { .num = -1 };
	char *style = NULL;
	int d = 1, k, caps = now_caps, in_text = 0, in_code = 0;
	int keep = 0;
	const char *v;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_TEXT) {
			if (!keep && in_text)	/* spaces around it don't count */
				trim(&x->text);
			if (in_code && nfields && !fields[nfields - 1].shows) {
				buf_add(&fields[nfields - 1].code, x->text.s, x->text.n);
			} else if (in_text && !caps) {
				put(x->text.s, x->text.n, look);
			} else if (in_text) {
				const char *s = x->text.s, *e = s + x->text.n;
				char t[5];
				int c;

				while ((c = u8_get(&s, e)) >= 0)
					put(t, u8_put(t, upper(c)), look);
			}
			continue;
		}
		if (k == XML_CLOSE) {
			d--;
			in_text = in_code = x->space = 0;
			continue;
		}
		if (IS(x, "w:rPr")) {
			struct look l = looks[look];
			struct rough *r;

			run_props(x, &own, &style);
			r = style ? rough_find('t', style, 0) : NULL;
			if (r) {
				rough_look(r, &l);
				caps = caps_of(r, caps);
			}
			own.kind = 't';
			caps = caps_of(&own, caps);
			rough_look(&own, &l);
			look = look_id(&l);
			free(style);
			style = NULL;
			continue;
		}
		d++;
		if (IS(x, "w:t") || IS(x, "m:t")) {
			in_text = 1;
			keep = is(att(x, "xml:space"), "preserve");
			x->space = 1;
		} else if (IS(x, "w:instrText")) {
			in_code = 1;
			x->space = 1;
		} else if (IS(x, "w:tab") || IS(x, "w:ptab")) {
			put("\t", 1, look);
		} else if (IS(x, "w:br")) {
			v = att(x, "w:type");
			if (is(v, "page")) {
				goes_on();
				break_waits = 1;
			} else if (is(v, "column")) {
				lose("column breaks");
			} else {
				put("\n", 1, look);
			}
		} else if (IS(x, "w:cr")) {
			put("\n", 1, look);
		} else if (IS(x, "w:noBreakHyphen")) {
			put("-", 1, look);
		} else if (IS(x, "w:sym")) {
			char t[8];
			int c = att(x, "w:char") ? (int)strtol(att(x, "w:char"), NULL, 16) : 0;

			/* pictures from a symbol font: what is alike */
			c = c == 0xF0B7 || c == 0xF0A7 ? 0x2022 : c == 0xF0FC ? 0x2713 :
				c == 0xF0E0 ? 0x2192 : c == 0xF04A ? 0x263A : 0x25A1;
			put(t, u8_put(t, c), look);
		} else if (IS(x, "w:drawing") || IS(x, "w:pict") || IS(x, "w:object")) {
			if (IS(x, "w:object"))
				lose("things from other programs, which are only pictures now");
			drawing(x, look);
			d--;
		} else if (IS(x, "w:footnoteReference") || IS(x, "w:endnoteReference")) {
			note(IS(x, "w:endnoteReference"), num(att(x, "w:id")), look);
		} else if (IS(x, "w:commentReference")) {
			lose("comments");
		} else if (IS(x, "w:fldChar")) {
			v = att(x, "w:fldCharType");
			if (is(v, "begin")) {
				field_begin();
			} else if (is(v, "separate") && nfields) {
				field_kind(&fields[nfields - 1]);
				fields[nfields - 1].shows = 1;
			} else if (is(v, "end")) {
				field_end(look);
			}
		} else if (IS(x, "mc:Fallback") || IS(x, "w:delText") || IS(x, "w:rt")) {
			xml_skip(x);
			d--;
		}
	}
}

/* what is in a paragraph */
static void inside(struct xml *x, int look)
{
	int d = 1, k;
	const char *v;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "w:r") || IS(x, "m:r")) {
			if (IS(x, "m:r"))
				lose("formulas, which are only text now");
			run(x, look);
		} else if (IS(x, "w:hyperlink")) {
			struct rel *r = rel_find(att(x, "r:id"));
			struct look l = looks[look];
			char t[200];

			v = att(x, "w:anchor");
			if (r) {
				l.link = link_id(r->to);
			} else if (v) {
				snprintf(t, sizeof(t), "#%s", v);
				l.link = link_id(t);
			}
			inside(x, look_id(&l));
		} else if (IS(x, "w:fldSimple")) {
			field_begin();
			v = att(x, "w:instr");
			buf_add(&fields[nfields - 1].code, v ? v : "", -1);
			field_kind(&fields[nfields - 1]);
			fields[nfields - 1].shows = 1;
			inside(x, look);
			field_end(look);
		} else if (IS(x, "w:del") || IS(x, "w:moveFrom")) {
			lose("the record of changes");
			xml_skip(x);
		} else if (IS(x, "w:pPr") || IS(x, "w:sdtPr") || IS(x, "mc:Fallback") ||
			   IS(x, "w:sdtEndPr") || IS(x, "w:rt")) {
			xml_skip(x);
		} else {
			if (IS(x, "w:ins"))
				lose("the record of changes");
			d++;
		}
	}
}

/* what a style and the ones it is based on say themselves */
static void masks(const struct rough *r, int *l, int *p)
{
	int deep;

	for (deep = 0; r && deep < 20; deep++) {
		*l |= r->lmask;
		*p |= r->pmask;
		r = r->parent ? rough_find(r->kind, r->parent, 0) : NULL;
	}
}

/* the parts of r that aren't said in lm and pm, over l and p */
static void under(const struct rough *r, int lm, int pm, struct look *l, struct par *p)
{
	struct rough t;

	if (!r)
		return;
	t = *r;
	t.parent = NULL;
	t.lmask &= ~lm;
	t.pmask &= ~pm;
	rough_look(&t, l);
	rough_par(&t, p);
}

static void paragraph(struct xml *x)
{
	struct rough own = { .kind = 'p', .num = -1 }, mark = { .kind = 't', .num = -1 }, *r;
	char *style = NULL;
	struct par w;
	struct look l;
	int k, id, list = -1, level = 0, i, started = 0, sect_was = sect_ends;
	struct para *p;

	sect_ends = 0;
	/* its properties are the first thing in it, or there are none */
	k = xml_next(x);
	if (k == XML_OPEN && IS(x, "w:pPr")) {
		started = 1;
		par_props(x, &own, &style, &mark);
	}
	r = rough_find('p', style ? style : normal, 0);
	if (!r)
		r = rough_find('p', normal, 0);
	id = rough_style(r);
	w = styles[id].p;
	l = styles[id].l;
	w.style = id;
	if (tab.style && at.tbl) {
		int lm = 0, pm = 0;

		masks(r, &lm, &pm);
		under(tab.style, lm, pm, &l, &w);
		for (i = 3; i >= 0; i--)
			under(tab.part[i], lm, pm, &l, &w);
	}
	/* the list: its own, or its style's */
	if (own.num >= 0) {
		list = own.num;
		level = own.level;
	} else {
		const struct rough *q = r;

		for (i = 0; q && i < 20 && list < 0; i++) {
			if (q->num >= 0) {
				list = q->num;
				level = q->level;
			}
			q = q->parent ? rough_find('p', q->parent, 0) : NULL;
		}
	}
	if (list > 0) {
		struct count *c;
		struct levels *v;
		char name[24];

		for (c = count_list; c && c->id != list; c = c->next)
			;
		snprintf(name, sizeof(name), "n%d", list);
		v = levels_find(name, 0);
		if (c && v) {
			const struct level *q = &v->v[level];
			int lm = 0, pm = 0;

			w.list = q->list;
			w.fmt = q->fmt;
			w.level = level;
			w.num = c->num;
			w.start = 0;
			if (q->list == N_NUMBER && q->start > 1)
				w.start = -q->start;	/* if it is the first one */
			if (own.num < 0)
				masks(r, &lm, &pm);
			if (!(pm & P_LEFT)) {
				w.left = q->left;
				w.first = q->first;
			}
		}
	}
	own.parent = NULL;
	rough_par(&own, &w);
	if (at.story != BODY || at.tbl)
		w.brk = 0;
	if (w.start < 0) {
		/* the first of its level: the list begins at another number */
		struct story *s = &story[at.story];

		for (i = s->n - 1; i >= 0; i--)
			if (pars[s->p[i]->par].num == w.num && pars[s->p[i]->par].list &&
			    pars[s->p[i]->par].level == w.level)
				break;
		w.start = i >= 0 ? 0 : -w.start;
	}
	p = now = add_para(&w, &l);
	now_par = w;
	now_look = look_id(&l);
	now_caps = caps_of(r, 0);
	break_waits = 0;
	if (k != XML_CLOSE) {
		if (!started)
			x->again = k;
		inside(x, now_look);
	}
	if (!p->n && now == p && mark.lmask) {	/* how high an empty one is */
		rough_look(&mark, &l);
		p->r[0].look = look_id(&l);
	}
	if (break_waits && at.story == BODY)
		at.brk = 1;
	break_waits = 0;
	if (sect_ends)
		sect_from = story[BODY].n;
	sect_ends = sect_was;
	free(style);
}

static void row(struct xml *x, struct table *t)
{
	int d = 1, k, i, r, col = 0, head;

	if (t)
		table_row();
	head = tab.row == 0 && tab.look & 0x20;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		struct cell_props c = { 1, 0, NO_COLOUR, 0, 0 };
		struct cell *q;

		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "w:trHeight") && t) {
			t->least[at.row] = num(val(x));
		} else if (IS(x, "w:gridBefore")) {
			col = num(val(x));
		} else if (IS(x, "w:tblPrEx") || IS(x, "w:trPrChange")) {
			xml_skip(x);
			continue;
		}
		if (!IS(x, "w:tc")) {
			d++;
			continue;
		}
		k = xml_next(x);
		if (k == XML_OPEN && IS(x, "w:tcPr"))
			cell_props(x, &c);
		else
			x->again = k;
		if (!t) {
			blocks(x);
			continue;
		}
		if (c.span < 1)
			c.span = 1;
		if (col >= t->cols) {		/* the grid was too small */
			if (t->cols >= 60) {
				xml_skip(x);
				continue;
			}
			col = t->cols - 1;	/* with the last one */
			c.merge = 0;
			blocks(x);
			continue;
		}
		at.col = col;
		q = &CELL(t, at.row, col);
		if (c.merge == 1) {		/* part of the one above */
			for (r = at.row - 1; r >= 0 && !CELL(t, r, col).cs; r--)
				;
			if (r >= 0) {
				if (CELL(t, r, col).rs < 250)
					CELL(t, r, col).rs++;
				xml_skip(x);
				col += c.span;
				continue;
			}
		}
		q->cs = c.span > t->cols - col ? t->cols - col : c.span;
		q->rs = 1;
		q->valign = c.valign;
		/* what the style says of the first row, the first column, stripes */
		memset(tab.part, 0, sizeof(tab.part));
		for (i = 0; tab.style && i < 3; i++) {
			static const char *const part[] = { "firstRow", "firstCol", "band1Horz" };
			const struct rough *s = tab.style;
			char name[120];
			int deep;

			if (i == 0 ? !head : i == 1 ? col > 0 || !(tab.look & 0x80) :
			    head || tab.look & 0x200 ||
			    (tab.row - !!(tab.look & 0x20)) % 2)
				continue;
			for (deep = 0; s && !tab.part[i] && deep < 20; deep++) {
				snprintf(name, sizeof(name), "%.90s/%s", s->name, part[i]);
				tab.part[i] = rough_find('q', name, 0);
				s = s->parent ? rough_find('T', s->parent, 0) : NULL;
			}
		}
		q->back = c.back;
		for (i = 0; i < 3 && q->back == NO_COLOUR; i++)
			if (tab.part[i])
				q->back = tab.part[i]->back;
		if (c.border)
			t->border = 1;
		blocks(x);
		col += c.span;
	}
	tab.row++;
}

static void table(struct xml *x)
{
	struct in_table was_tab = tab;
	struct rough own = { .num = -1, .border = -1 };
	struct place was;
	struct table *t = NULL;
	char *style = NULL;
	int width[60], n = 0, d = 1, k, i, nest = at.tbl != 0;

	if (nest)
		lose("tables in tables");
	own.level = 0x20 | 0x80;
	tab.style = NULL;
	tab.row = 0;
	memset(tab.part, 0, sizeof(tab.part));
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "w:tblPr")) {
			table_props(x, &own, &style);
		} else if (IS(x, "w:gridCol")) {
			if (n < 60)
				width[n++] = num(att(x, "w:w"));
			xml_skip(x);
		} else if (IS(x, "w:tblPrChange") || IS(x, "w:tblGridChange")) {
			xml_skip(x);
		} else if (IS(x, "w:tr")) {
			if (!t && !nest) {
				const struct rough *q;
				int padx = 108, pady = 0, border = own.border;

				tab.style = style ? rough_find('T', style, 0) : NULL;
				tab.look = own.level;
				for (q = tab.style, i = 0; q && i < 20; i++) {
					if (border < 0)
						border = q->border;
					if (!own.padx)
						own.padx = q->padx;
					if (!own.pady)
						own.pady = q->pady;
					q = q->parent ? rough_find('T', q->parent, 0) : NULL;
				}
				if (own.padx)
					padx = own.padx - 1;
				if (own.pady)
					pady = own.pady - 1;
				if (at.brk)
					add_para(&styles[0].p, &styles[0].l);
				table_begin(n, &was);
				t = tables[at.tbl];
				for (i = 0; i < n; i++)
					t->width[i] = width[i];
				t->border = border > 0;
				t->align = own.valign;
				t->padx = padx;
				t->pady = pady;
				t->left = own.left - (compat < 15 ? padx : 0);
			}
			row(x, t);
		} else {
			d++;
		}
	}
	if (t)
		table_end(&was);
	tab = was_tab;
	free(style);
}

static void blocks(struct xml *x)
{
	int d = 1, k;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (IS(x, "w:p")) {
			paragraph(x);
		} else if (IS(x, "w:tbl")) {
			table(x);
		} else if (IS(x, "w:sectPr")) {
			section(x);
		} else if (IS(x, "w:sdtPr") || IS(x, "w:sdtEndPr") || IS(x, "mc:Fallback") ||
			   IS(x, "w:del") || IS(x, "w:moveFrom")) {
			xml_skip(x);
		} else {
			d++;		/* w:sdtContent, w:customXml, w:ins, ... */
		}
	}
}

static void read_part(const char *name, int st)
{
	struct xml *x = xml_open(z, name);
	int k;

	if (!x)
		return;
	rels = rels_read(name);
	at = (struct place){ st, 0, 0, 0, 0 };
	nfields = 0;
	while ((k = xml_next(x)) != XML_END)
		if (k == XML_OPEN && (IS(x, "w:body") || IS(x, "w:hdr") || IS(x, "w:ftr")))
			blocks(x);
	xml_close(x);
	if (st != BODY) {
		rels_free(rels);
		rels = NULL;
	}
}

int docx_read(const char *path)
{
	struct rough *r;
	struct count *c;
	char *s, *header, *footer, main[120] = "word/document.xml";
	size_t n;
	int i;

	z = zip_open(path);
	if (!z)
		return 0;
	if (!zip_has(z, main)) {	/* it may have another name */
		rels = rels_read("");
		for (struct rel *q = rels; q; q = q->next)
			if (strstr(q->to, "document") && zip_has(z, q->to))
				snprintf(main, sizeof(main), "%s", q->to);
		rels_free(rels);
		rels = NULL;
	}
	if (!zip_has(z, main)) {
		zip_close(z);
		return 0;
	}
	doc_new();
	page = (struct page){ 12240, 15840, 1440, 1440, 1440, 1440, 720, 720, 0, 0 };
	at = (struct place){ BODY, 0, 0, 0, 0 };
	memset(&sect, 0, sizeof(sect));
	memset(&tab, 0, sizeof(tab));
	sect.w = page.w;
	sect.h = page.h;
	sect.left = sect.right = sect.top = sect.bottom = 1440;
	sect.head = sect.foot = 720;
	sect_from = sect_ends = 0;
	counts = 0;
	compat = 12;
	s = (char *)zip_all(z, "word/settings.xml", &n);
	if (s) {
		char *t = memmem(s, n, "\"compatibilityMode\"", 19);
		char *v = t ? memmem(t, n - (t - s), "w:val=\"", 7) : NULL;

		if (v && v - s + 12 < (long)n)
			compat = atoi(v + 7);
		free(s);
	}
	defaults.l.font = font_id("Times New Roman");
	defaults.l.size = 20;
	defaults.lmask = L_FONT | L_SIZE;
	read_theme();
	read_styles();
	if (!normal) {
		rough_new('p', "Normal");
		normal = xstrdup("Normal");
	}
	read_numbering();
	read_part(main, BODY);
	notes_put();
	if (sect.w > 1000 && sect.h > 1000)
		page = (struct page){ sect.w, sect.h, sect.left, sect.right, sect.top,
				      sect.bottom, sect.head, sect.foot, sect.title, 0 };
	header = sect.header ? xstrdup(sect.header) : NULL;
	footer = sect.footer ? xstrdup(sect.footer) : NULL;
	rels_free(rels);
	rels = NULL;
	if (header)
		read_part(header, HEADER);
	if (footer)
		read_part(footer, FOOTER);
	for (r = roughs; r; r = r->next)
		if (r->kind == 'p' && !r->done && r->shown &&
		    ((i = style_find(r->shown)) >= 0 && i < NSTYLES))
			rough_style(r);
	doc_ready();
	roughs_free();
	while ((c = count_list)) {
		count_list = c->next;
		free(c);
	}
	for (i = 0; i < 6; i++) {
		buf_free(&fields[i].code);
		buf_free(&fields[i].text);
	}
	for (i = 0; i < 2; i++) {
		xml_close(notes_x[i]);
		notes_x[i] = NULL;
	}
	free(header);
	free(footer);
	free(minor);
	free(major);
	free(normal);
	minor = major = normal = NULL;
	zip_close(z);
	return 1;
}

/* ---------- writing ---------- */

#define NAMESPACES \
	" xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"" \
	" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"" \
	" xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\"" \
	" xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"" \
	" xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"

/* Windows has other names for the fonts that are drawn with ours */
static const char *font_out(int i)
{
	static const char *const same[][2] = {
		{ "Liberation Sans", "Arial" }, { "Liberation Serif", "Times New Roman" },
		{ "Liberation Mono", "Courier New" }, { "Carlito", "Calibri" },
		{ "Caladea", "Cambria" },
	};
	unsigned k;

	for (k = 0; k < sizeof(same) / sizeof(same[0]); k++)
		if (!strcasecmp(fonts[i].name, same[k][0]))
			return same[k][1];
	return fonts[i].name;
}

static void toggle(const char *name, int v)
{
	xwf(v ? "<w:%s/>" : "<w:%s w:val=\"0\"/>", name);
}

/* the order of these is laid down, and Word minds */
static void write_look(const struct look *l, int m)
{
	if (l->link)
		m |= L_LINK;
	if (!(m & ~(L_OBJ | L_LINK)))
		return;
	xw("<w:rPr>");
	if (m & L_FONT) {
		static const char *const at[] = { "ascii", "hAnsi", "cs", "eastAsia" };
		int i;

		xw("<w:rFonts");
		for (i = 0; i < 4; i++) {
			xwf(" w:%s=\"", at[i]);
			xw_text(font_out(l->font), -1);
			xw("\"");
		}
		xw("/>");
	}
	if (m & L_BOLD)
		toggle("b", l->bold);
	if (m & L_ITALIC)
		toggle("i", l->italic);
	if (m & L_STRIKE)
		toggle("strike", l->strike);
	if (m & L_COLOUR) {
		if (l->colour == NO_COLOUR)
			xw("<w:color w:val=\"auto\"/>");
		else
			xwf("<w:color w:val=\"%06X\"/>", l->colour);
	}
	if (m & L_SIZE)
		xwf("<w:sz w:val=\"%d\"/><w:szCs w:val=\"%d\"/>", l->size, l->size);
	if (m & L_UNDER)
		xwf("<w:u w:val=\"%s\"/>", l->under ? "single" : "none");
	if (m & L_BACK) {
		if (l->back == NO_COLOUR)
			xw("<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"auto\"/>");
		else
			xwf("<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"%06X\"/>", l->back);
	}
	if (m & L_SCRIPT)
		xwf("<w:vertAlign w:val=\"%s\"/>", l->script == 1 ? "superscript" :
		    l->script ? "subscript" : "baseline");
	xw("</w:rPr>");
}

/* a style's name in the file: only letters and digits */
static const char *style_ref(int i)
{
	static char t[80];
	const char *s;
	int n = 0;

	if (i == S_CODE)
		return "HTMLPreformatted";
	for (s = styles[i].name; *s && n < 70; s++)
		if ((*s & 0x80) || (*s >= '0' && *s <= '9') ||
		    ((*s | 32) >= 'a' && (*s | 32) <= 'z'))
			t[n++] = *s;
	/* two names may come out the same */
	for (int k = 0; k < i && n; k++) {
		const char *a = styles[k].name;
		int j = 0;

		for (; *a; a++)
			if ((*a & 0x80) || (*a >= '0' && *a <= '9') ||
			    ((*a | 32) >= 'a' && (*a | 32) <= 'z')) {
				if (j >= n || t[j] != *a)
					break;
				j++;
			}
		if (!*a && j == n) {
			n += sprintf(t + n, "x%d", i);
			break;
		}
	}
	t[n] = 0;
	return t;
}

/* the inside of <w:pPr>. what: 1 the paragraph's style, 2 its list */
static void write_par(const struct par *p, int m, int what, const struct par *under)
{
	static const char *const align[] = { "left", "center", "right", "both" };
	int i, k;

	if (what & 1 && p->style != S_NORMAL)
		xwf("<w:pStyle w:val=\"%s\"/>", style_ref(p->style));
	if (m & P_KEEP)
		toggle("keepNext", p->keep);
	if (m & P_BREAK)
		toggle("pageBreakBefore", p->brk);
	if (what & 2 && p->list)
		xwf("<w:numPr><w:ilvl w:val=\"%d\"/><w:numId w:val=\"%d\"/></w:numPr>",
		    p->level, p->num);
	if (m & P_RULE)
		xwf("<w:pBdr><w:bottom w:val=\"%s\" w:sz=\"6\" w:space=\"1\" w:color=\"auto\"/>"
		    "</w:pBdr>", p->rule ? "single" : "nil");
	if (m & P_BACK) {
		if (p->back == NO_COLOUR)
			xw("<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"auto\"/>");
		else
			xwf("<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"%06X\"/>", p->back);
	}
	if (m & P_TABS && (p->ntab || (under && under->ntab))) {
		static const char *const kind[] = { "left", "center", "right", "decimal" };

		xw("<w:tabs>");
		for (i = 0; under && i < under->ntab; i++) {	/* what the style has */
			for (k = 0; k < p->ntab && p->tab[k] != under->tab[i]; k++)
				;
			if (k == p->ntab)
				xwf("<w:tab w:val=\"clear\" w:pos=\"%d\"/>", under->tab[i]);
		}
		for (i = 0; i < p->ntab; i++)
			xwf("<w:tab w:val=\"%s\"%s w:pos=\"%d\"/>", kind[p->tabkind[i] & 3],
			    p->lead[i] ? " w:leader=\"dot\"" : "", p->tab[i]);
		xw("</w:tabs>");
	}
	if (m & (P_BEFORE | P_AFTER | P_LINE)) {
		xw("<w:spacing");
		if (m & P_BEFORE)
			xwf(" w:before=\"%d\"", p->before);
		if (m & P_AFTER)
			xwf(" w:after=\"%d\"", p->after);
		if (m & P_LINE) {
			if (p->line < 0)
				xwf(" w:line=\"%d\" w:lineRule=\"exact\"", -p->line);
			else
				xwf(" w:line=\"%d\" w:lineRule=\"auto\"",
				    (p->line * 240 + 50) / 100);
		}
		xw("/>");
	}
	if (m & (P_LEFT | P_RIGHT | P_FIRST)) {
		xw("<w:ind");
		if (m & P_LEFT)
			xwf(" w:left=\"%d\"", p->left);
		if (m & P_RIGHT)
			xwf(" w:right=\"%d\"", p->right);
		if (m & P_FIRST)
			xwf(p->first < 0 ? " w:hanging=\"%d\"" : " w:firstLine=\"%d\"",
			    abs(p->first));
		xw("/>");
	}
	if (m & P_TIGHT)
		toggle("contextualSpacing", p->tight);
	if (m & P_ALIGN)
		xwf("<w:jc w:val=\"%s\"/>", align[p->align & 3]);
}

static void write_styles(void)
{
	static const struct par no_par = { .line = 100, .back = NO_COLOUR };
	const struct style *n = &styles[S_NORMAL];
	int i;

	xw("<w:styles" NAMESPACES "<w:docDefaults><w:rPrDefault>");
	write_look(&n->l, L_FONT | L_SIZE);
	xw("</w:rPrDefault><w:pPrDefault/></w:docDefaults>");
	for (i = 0; i < nstyles; i++) {
		const struct style *s = &styles[i];

		xwf("<w:style w:type=\"paragraph\"%s w:styleId=\"%s\"><w:name w:val=\"",
		    i ? "" : " w:default=\"1\"", style_ref(i));
		if (i == S_CODE)
			xw("HTML Preformatted");
		else if (s->head && i < NSTYLES)
			xwf("heading %d", s->head);
		else
			xw_text(s->name, -1);
		xw("\"/>");
		if (i)
			xw("<w:basedOn w:val=\"Normal\"/>");
		if (s->next != i)
			xwf("<w:next w:val=\"%s\"/>", style_ref(s->next));
		xw("<w:qFormat/><w:pPr>");
		write_par(&s->p, par_unlike(&s->p, i ? &n->p : &no_par), 0, i ? &n->p : NULL);
		if (s->head)
			xwf("<w:outlineLvl w:val=\"%d\"/>", s->head - 1);
		xw("</w:pPr>");
		write_look(&s->l, i ? look_unlike(&s->l, &n->l) :
			   look_unlike(&s->l, &(struct look){ .font = s->l.font, .size = s->l.size,
							      .colour = NO_COLOUR,
							      .back = NO_COLOUR }));
		xw("</w:style>");
	}
	xw("</w:styles>");
}

/* the lists there are, with each level as its first paragraph has it */
static void write_numbering(void)
{
	static const char *const format[] = { "decimal", "lowerLetter", "upperLetter",
					      "lowerRoman", "upperRoman" };
	static const char *const bullet[] = { "\342\200\242", "\342\227\246", "\342\226\252",
		"\342\200\223", "\342\234\223", "\342\236\224" };
	int st, i, k, v, max = 0, pass;
	char *have;

	for (st = 0; st < NSTORY; st++)
		for (i = 0; i < story[st].n; i++)
			if (pars[story[st].p[i]->par].num > max)
				max = pars[story[st].p[i]->par].num;
	have = xalloc(max + 1);
	xw("<w:numbering" NAMESPACES);
	for (pass = 0; pass < 2; pass++) {
		memset(have, 0, max + 1);
		for (st = 0; st < NSTORY; st++)
			for (i = 0; i < story[st].n; i++) {
				struct par w = pars[story[st].p[i]->par];
				int num = w.num, l;

				if (!w.list || have[num])
					continue;
				have[num] = 1;
				if (pass) {
					xwf("<w:num w:numId=\"%d\"><w:abstractNumId w:val=\"%d\"/>"
					    "</w:num>", num, num);
					continue;
				}
				xwf("<w:abstractNum w:abstractNumId=\"%d\">"
				    "<w:multiLevelType w:val=\"hybridMultilevel\"/>", num);
				for (l = 0; l < NLEVELS; l++) {
					struct par q = w;

					q.left = 360 * (l + 2);
					q.first = -360;
					q.start = 1;
					for (k = i; k < story[st].n; k++) {
						const struct par *o = &pars[story[st].p[k]->par];

						if (o->list && o->num == num && o->level == l) {
							q = *o;
							break;
						}
					}
					v = q.fmt < FMT_ALL ? q.fmt / 2 : 0;
					xwf("<w:lvl w:ilvl=\"%d\"><w:start w:val=\"%d\"/>"
					    "<w:numFmt w:val=\"%s\"/>", l, q.start ? q.start : 1,
					    q.list == N_BULLET ? "bullet" : format[v]);
					if (q.list == N_BULLET)
						xwf("<w:lvlText w:val=\"%s\"/>",
						    bullet[q.fmt < 6 ? q.fmt : 0]);
					else if (q.fmt < FMT_ALL)
						xwf("<w:lvlText w:val=\"%%%d%s\"/>", l + 1,
						    q.fmt & 1 ? ")" : ".");
					else {
						int up;

						xw("<w:lvlText w:val=\"");
						for (up = 0; up < l; up++)
							xwf("%%%d.", up + 1);
						xwf("%%%d%s\"/>", l + 1,
						    q.fmt > FMT_ALL ? "." : "");
					}
					xwf("<w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"%d\" "
					    "w:%s=\"%d\"/></w:pPr></w:lvl>", q.left,
					    q.first < 0 ? "hanging" : "firstLine", abs(q.first));
				}
				xw("</w:abstractNum>");
			}
	}
	xw("</w:numbering>");
	free(have);
}

/* the parts' numbers: pictures are rIdP..., links rIdL... */
static void write_object(const struct obj *o, const struct look *l, int m)
{
	static int count;
	static const char *const code[] = { "", "PAGE", "NUMPAGES", "DATE" };
	long long cx, cy;

	if (o->kind != O_PICT) {
		xwf("<w:fldSimple w:instr=\" %s \"%s><w:r>", code[o->kind],
		    o->kind == O_DATE ? " w:fldLock=\"1\"" : "");
		write_look(l, m);
		xw("<w:t xml:space=\"preserve\">");
		if (o->kind == O_DATE)
			xw_text(o->text ? o->text : "", -1);
		else
			xwf("%d", o->kind == O_PAGE ? 1 : npages);
		xw("</w:t></w:r></w:fldSimple>");
		return;
	}
	cx = (long long)o->w * EMU;
	cy = (long long)o->h * EMU;
	count++;
	xw("<w:r>");
	write_look(l, m);
	xwf("<w:drawing><wp:inline distT=\"0\" distB=\"0\" distL=\"0\" distR=\"0\">"
	    "<wp:extent cx=\"%lld\" cy=\"%lld\"/><wp:docPr id=\"%d\" name=\"Picture %d\"/>",
	    cx, cy, count, count);
	xwf("<a:graphic><a:graphicData "
	    "uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><pic:pic>"
	    "<pic:nvPicPr><pic:cNvPr id=\"%d\" name=\"%d.%s\"/><pic:cNvPicPr/></pic:nvPicPr>"
	    "<pic:blipFill><a:blip r:embed=\"rIdP%d\"/><a:stretch><a:fillRect/></a:stretch>"
	    "</pic:blipFill>", count, o->pict->id, o->pict->type, o->pict->id);
	xwf("<pic:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"%lld\" cy=\"%lld\"/></a:xfrm>"
	    "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></pic:spPr></pic:pic>"
	    "</a:graphicData></a:graphic></wp:inline></w:drawing></w:r>", cx, cy);
}

static void write_run(const u16 *s, int n, const struct look *l, int m)
{
	int i, from = 0;

	xw("<w:r>");
	write_look(l, m);
	for (i = 0; i <= n; i++) {
		if (i < n && s[i] != '\t' && s[i] != BREAK)
			continue;
		if (i > from) {
			xw("<w:t xml:space=\"preserve\">");
			xw_u16(s + from, i - from);
			xw("</w:t>");
		}
		if (i < n)
			xw(s[i] == '\t' ? "<w:tab/>" : "<w:br/>");
		from = i + 1;
	}
	xw("</w:r>");
}

static void write_para(struct story *s, int at)
{
	const struct para *p = s->p[at];
	const struct par *w = &pars[p->par], *u = &styles[w->style].p;
	const struct look *base = &styles[w->style].l;
	int k, i = 0, m = par_unlike(w, u);

	/* a list's place is the numbering's, unless it is said here */
	if (w->list)
		m |= P_LEFT | P_FIRST;
	xw("<w:p><w:pPr>");
	write_par(w, m, 3, u);
	/* the paragraph's end: how high an empty one is */
	write_look(&looks[look_at(p, p->n ? p->n - 1 : 0)],
		   look_unlike(&looks[look_at(p, p->n ? p->n - 1 : 0)], base));
	xw("</w:pPr>");
	for (k = 0; k < p->nr; k++) {
		const struct look *l = &looks[p->r[k].look];
		int n = p->r[k].n, d = look_unlike(l, base);

		if (!n)
			continue;
		if (l->link) {
			if (links[l->link][0] == '#') {
				xw("<w:hyperlink w:anchor=\"");
				xw_text(links[l->link] + 1, -1);
				xw("\">");
			} else {
				xwf("<w:hyperlink r:id=\"rIdL%d\">", l->link);
			}
		}
		if (l->obj)
			write_object(&objs[l->obj], l, d);
		else
			write_run(p->s + i, n, l, d);
		if (l->link)
			xw("</w:hyperlink>");
		i += n;
	}
	xw("</w:p>");
}

static void write_story(int st)
{
	static const char *const side[] = { "top", "left", "bottom", "right", "insideH",
					    "insideV" };
	struct story *s = &story[st];
	int i = 0, k, r, c, w;

	while (i < s->n) {
		int id = s->p[i]->tbl;
		struct table *t;

		if (!id) {
			write_para(s, i++);
			continue;
		}
		t = tables[id];
		for (w = c = 0; c < t->cols; c++)
			w += t->width[c];
		xwf("<w:tbl><w:tblPr><w:tblW w:w=\"%d\" w:type=\"dxa\"/>", w);
		if (t->align)
			xwf("<w:jc w:val=\"%s\"/>", t->align == 1 ? "center" : "right");
		xwf("<w:tblInd w:w=\"%d\" w:type=\"dxa\"/>", t->left);
		xw("<w:tblBorders>");
		for (k = 0; k < 6; k++)
			xwf("<w:%s w:val=\"%s\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/>",
			    side[k], t->border ? "single" : "nil");
		xwf("</w:tblBorders><w:tblLayout w:type=\"fixed\"/><w:tblCellMar>"
		    "<w:top w:w=\"%d\" w:type=\"dxa\"/><w:left w:w=\"%d\" w:type=\"dxa\"/>"
		    "<w:bottom w:w=\"%d\" w:type=\"dxa\"/><w:right w:w=\"%d\" w:type=\"dxa\"/>"
		    "</w:tblCellMar></w:tblPr><w:tblGrid>", t->pady, t->padx, t->pady, t->padx);
		for (c = 0; c < t->cols; c++)
			xwf("<w:gridCol w:w=\"%d\"/>", t->width[c]);
		xw("</w:tblGrid>");
		for (r = 0; r < t->rows; r++) {
			xw("<w:tr>");
			if (t->least[r])
				xwf("<w:trPr><w:trHeight w:val=\"%d\"/></w:trPr>", t->least[r]);
			for (c = 0; c < t->cols; ) {
				const struct cell *q = &CELL(t, r, c);
				int up = r, merged = 0, cw = 0;

				if (!q->cs) {	/* a cell above goes on here */
					while (up > 0 && !CELL(t, up, c).cs)
						up--;
					q = &CELL(t, up, c);
					merged = 1;
					if (!q->cs) {
						c++;
						continue;
					}
				}
				for (k = c; k < c + q->cs && k < t->cols; k++)
					cw += t->width[k];
				xwf("<w:tc><w:tcPr><w:tcW w:w=\"%d\" w:type=\"dxa\"/>", cw);
				if (q->cs > 1)
					xwf("<w:gridSpan w:val=\"%d\"/>", q->cs);
				if (merged)
					xw("<w:vMerge/>");
				else if (q->rs > 1)
					xw("<w:vMerge w:val=\"restart\"/>");
				if (q->back != NO_COLOUR)
					xwf("<w:shd w:val=\"clear\" w:color=\"auto\" "
					    "w:fill=\"%06X\"/>", q->back);
				if (q->valign)
					xwf("<w:vAlign w:val=\"%s\"/>",
					    q->valign == 1 ? "center" : "bottom");
				xw("</w:tcPr>");
				if (merged)
					xw("<w:p/>");
				while (!merged && i < s->n && s->p[i]->tbl == id &&
				       s->p[i]->row == r && s->p[i]->col == c)
					write_para(s, i++);
				xw("</w:tc>");
				c += q->cs;
			}
			xw("</w:tr>");
		}
		xw("</w:tbl>");
		while (i < s->n && s->p[i]->tbl == id)	/* there are none */
			i++;
	}
}

static void part(const char *name)
{
	xw_flush();
	zout_file(name, 1);
	xw("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
}

#define REL	"http://schemas.openxmlformats.org/officeDocument/2006/relationships/"

/* what a story links to, and the pictures in it */
static void write_rels(int st, const char *name, struct pict **pics, int npics)
{
	int i;

	part(name);
	xw("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
	if (st == BODY) {
		xw("<Relationship Id=\"rId1\" Type=\"" REL "styles\" Target=\"styles.xml\"/>"
		   "<Relationship Id=\"rId2\" Type=\"" REL "numbering\" Target=\"numbering.xml\"/>"
		   "<Relationship Id=\"rId3\" Type=\"" REL "settings\" Target=\"settings.xml\"/>");
		if (story[HEADER].n)
			xw("<Relationship Id=\"rId4\" Type=\"" REL "header\" Target=\"header1.xml\"/>");
		if (story[FOOTER].n)
			xw("<Relationship Id=\"rId5\" Type=\"" REL "footer\" Target=\"footer1.xml\"/>");
	}
	for (i = 0; i < npics; i++)
		xwf("<Relationship Id=\"rIdP%d\" Type=\"" REL "image\" Target=\"media/image%d.%s\"/>",
		    pics[i]->id, pics[i]->id, pics[i]->type);
	for (i = 1; i < nlinks; i++) {
		if (links[i][0] == '#')
			continue;
		xwf("<Relationship Id=\"rIdL%d\" Type=\"" REL "hyperlink\" Target=\"", i);
		xw_text(links[i], -1);
		xw("\" TargetMode=\"External\"/>");
	}
	xw("</Relationships>");
}

int docx_write(const char *path)
{
#define MAIN	"application/vnd.openxmlformats-officedocument.wordprocessingml."
	static const char *const type[][2] = {
		{ "jpg", "image/jpeg" }, { "png", "image/png" }, { "gif", "image/gif" },
		{ "bmp", "image/bmp" }, { "tif", "image/tiff" }, { "wmf", "image/x-wmf" },
		{ "emf", "image/x-emf" }, { "svg", "image/svg+xml" },
		{ "bin", "application/octet-stream" },
	};
	struct pict **pics = NULL;
	int i, npics;

	if (!zout_start(path))
		return 0;
	part("[Content_Types].xml");
	xw("<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
	   "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package."
	   "relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>");
	for (i = 0; i < (int)(sizeof(type) / sizeof(type[0])); i++)
		xwf("<Default Extension=\"%s\" ContentType=\"%s\"/>", type[i][0], type[i][1]);
	xw("<Override PartName=\"/word/document.xml\" ContentType=\"" MAIN "document.main+xml\"/>"
	   "<Override PartName=\"/word/styles.xml\" ContentType=\"" MAIN "styles+xml\"/>"
	   "<Override PartName=\"/word/numbering.xml\" ContentType=\"" MAIN "numbering+xml\"/>"
	   "<Override PartName=\"/word/settings.xml\" ContentType=\"" MAIN "settings+xml\"/>");
	if (story[HEADER].n)
		xw("<Override PartName=\"/word/header1.xml\" ContentType=\"" MAIN "header+xml\"/>");
	if (story[FOOTER].n)
		xw("<Override PartName=\"/word/footer1.xml\" ContentType=\"" MAIN "footer+xml\"/>");
	xw("</Types>");
	part("_rels/.rels");
	xw("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
	   "<Relationship Id=\"rId1\" Type=\"" REL "officeDocument\" Target=\"word/document.xml\"/>"
	   "</Relationships>");
	pics = picts_used(&npics);
	write_rels(BODY, "word/_rels/document.xml.rels", pics, npics);
	part("word/document.xml");
	xw("<w:document" NAMESPACES "<w:body>");
	write_story(BODY);
	xw("<w:sectPr>");
	if (story[HEADER].n)
		xw("<w:headerReference w:type=\"default\" r:id=\"rId4\"/>");
	if (story[FOOTER].n)
		xw("<w:footerReference w:type=\"default\" r:id=\"rId5\"/>");
	xwf("<w:pgSz w:w=\"%d\" w:h=\"%d\"%s/><w:pgMar w:top=\"%d\" w:right=\"%d\" "
	    "w:bottom=\"%d\" w:left=\"%d\" w:header=\"%d\" w:footer=\"%d\" w:gutter=\"0\"/>%s"
	    "</w:sectPr></w:body></w:document>", page.w, page.h,
	    page.w > page.h ? " w:orient=\"landscape\"" : "", page.top, page.right,
	    page.bottom, page.left, page.head, page.foot,
	    page.titlepage ? "<w:titlePg/>" : "");
	for (i = HEADER; i <= FOOTER; i++) {
		if (!story[i].n)
			continue;
		write_rels(i, i == HEADER ? "word/_rels/header1.xml.rels" :
			   "word/_rels/footer1.xml.rels", pics, npics);
		part(i == HEADER ? "word/header1.xml" : "word/footer1.xml");
		xwf("<w:%s" , i == HEADER ? "hdr" : "ftr");
		xw(NAMESPACES);
		write_story(i);
		xw(i == HEADER ? "</w:hdr>" : "</w:ftr>");
	}
	part("word/styles.xml");
	write_styles();
	part("word/numbering.xml");
	write_numbering();
	part("word/settings.xml");
	xw("<w:settings" NAMESPACES "<w:defaultTabStop w:val=\"720\"/><w:compat>"
	   "<w:compatSetting w:name=\"compatibilityMode\" "
	   "w:uri=\"http://schemas.microsoft.com/office/word\" w:val=\"15\"/></w:compat>"
	   "</w:settings>");
	for (i = 0; i < npics; i++) {
		char t[48];

		xw_flush();
		snprintf(t, sizeof(t), "word/media/image%d.%s", pics[i]->id, pics[i]->type);
		zout_file(t, 0);
		zout_put(pics[i]->d, pics[i]->n);
	}
	free(pics);
	xw_flush();
	return zout_end();
}
