/*
 * xlsx.c - reading and writing Excel's workbooks (.xlsx).
 *
 * Such a file is a zip: xl/workbook.xml lists the sheets, each sheet and
 * each chart is a file of its own, all texts are in xl/sharedStrings.xml and
 * all looks in xl/styles.xml. Different programs put different prefixes
 * before the names (x:row, row), so those are not looked at.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "book.h"

#define EMU	635			/* in a twip */
#define CHAR	105			/* twips: a digit of Excel's usual font */

static struct zip *z;

static const char *att(struct xml *x, const char *n)
{
	return xml_att(x, n);
}

static int is(const char *a, const char *b)
{
	return a && !strcmp(a, b);
}

/* the element's name without its prefix */
static const char *nm(const struct xml *x)
{
	const char *c = strchr(x->name, ':');

	return c ? c + 1 : x->name;
}
#define AT(n) (!strcmp(nm(x), n))

static int num_att(struct xml *x, const char *n, int usual)
{
	const char *v = att(x, n);
	double d;

	if (!v)
		return usual;
	d = atof(v);
	return d > 1e8 ? 100000000 : d < -1e8 ? -100000000 : (int)d;
}

static int on_att(struct xml *x, const char *n, int usual)
{
	const char *v = att(x, n);

	return v ? is(v, "1") || is(v, "true") || is(v, "on") : usual;
}

/* "B5" */
static int cell_ref(const char *v, int *row, int *col)
{
	int r, c, f;

	if (!v || !read_ref(v, v + strlen(v), &r, &c, &f) || r < 0 || c < 0)
		return 0;
	*row = r;
	*col = c;
	return 1;
}

/* all text up to the element's end */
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

/* a text with its <t> pieces; those of <rPh> say how it is spoken */
static void rich_in(struct xml *x, struct buf *t)
{
	int d = 1, k, runs = 0, in = 0;
	char *s, *o;

	t->n = 0;
	buf_add(t, "", 0);
	x->space = 1;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_OPEN && AT("rPh")) {
			xml_skip(x);
			continue;
		}
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k == XML_OPEN)
			runs += AT("r");
		if (k != XML_TEXT)
			in = k == XML_OPEN && AT("t");
		else if (in)
			buf_add(t, x->text.s, x->text.n);
	}
	x->space = 0;
	if (runs > 1)
		lose("different letters in one cell");
	for (s = o = t->s; *s; s++) {		/* _x000D_ is a letter, too */
		if (*s == '_' && s[1] == 'x' && strspn(s + 2, "0123456789abcdefABCDEF") == 4 && s[6] == '_') {
			int c = strtol(s + 2, NULL, 16);

			s += 6;
			if (c != '\r' && c)
				o += u8_put(o, c);
		} else if (*s != '\r') {
			*o++ = *s;
		}
	}
	*o = 0;
	t->n = o - t->s;
}

/* ---------- looks ---------- */

static int theme[12];			/* dark 1, light 1, dark 2, light 2, ... */
static int palette[64];
static const int palette8[8] = { 0, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00,
	0xFF00FF, 0x00FFFF };
static const int palette48[48] = {
	0x800000, 0x008000, 0x000080, 0x808000, 0x800080, 0x008080, 0xC0C0C0, 0x808080,
	0x9999FF, 0x993366, 0xFFFFCC, 0xCCFFFF, 0x660066, 0xFF8080, 0x0066CC, 0xCCCCFF,
	0x000080, 0xFF00FF, 0xFFFF00, 0x00FFFF, 0x800080, 0x800000, 0x008080, 0x0000FF,
	0x00CCFF, 0xCCFFFF, 0xCCFFCC, 0xFFFF99, 0x99CCFF, 0xFF99CC, 0xCC99FF, 0xFFCC99,
	0x3366FF, 0x33CCCC, 0x99CC00, 0xFFCC00, 0xFF9900, 0xFF6600, 0x666699, 0x969696,
	0x003366, 0x339966, 0x003300, 0x333300, 0x993300, 0x993366, 0x333399, 0x333333
};

static void read_theme(const char *part)
{
	static const int usual[12] = { 0, 0xFFFFFF, 0x1F497D, 0xEEECE1, 0x4F81BD, 0xC0504D,
		0x9BBB59, 0x8064A2, 0x4BACC6, 0xF79646, 0x0000FF, 0x800080 };
	struct xml *x;
	int k, n = -1;

	memcpy(theme, usual, sizeof(theme));
	x = part ? xml_open(z, part) : NULL;
	while (x && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE && AT("clrScheme"))
			break;
		if (k != XML_OPEN)
			continue;
		if (AT("clrScheme")) {
			n = 0;
		} else if (n >= 0 && (AT("srgbClr") || AT("sysClr"))) {
			const char *v = AT("sysClr") ? att(x, "lastClr") : att(x, "val");

			if (n < 12 && v)
				theme[n] = hex_colour(v);
			n++;
		}
	}
	xml_close(x);
}

static int colour(struct xml *x)
{
	const char *v = att(x, "rgb");
	double tint = 0;
	int c, i, o = 0;

	if (v) {
		c = hex_colour(strlen(v) == 8 ? v + 2 : v);
	} else if ((v = att(x, "theme"))) {
		i = atoi(v);
		c = i < 0 || i > 11 ? NO_COLOUR : theme[i < 4 ? i ^ 1 : i];
	} else if ((v = att(x, "indexed"))) {
		i = atoi(v);
		c = i < 0 || i > 63 ? NO_COLOUR : palette[i];
	} else {
		return NO_COLOUR;
	}
	if (c == NO_COLOUR || !(v = att(x, "tint")))
		return c;
	tint = atof(v);
	for (i = 0; i < 24; i += 8) {
		double p = c >> i & 255;

		p = tint < 0 ? p * (1 + tint) : p + (255 - p) * tint;
		o |= (p < 0 ? 0 : p > 255 ? 255 : (int)(p + 0.5)) << i;
	}
	return o;
}

/* the formats that a file only names by their number */
static const char *known_fmt(int id)
{
	static const char *const a[] = { "General", "0", "0.00", "#,##0", "#,##0.00",
		"$#,##0;-$#,##0", "$#,##0;[Red]-$#,##0", "$#,##0.00;-$#,##0.00",
		"$#,##0.00;[Red]-$#,##0.00", "0%", "0.00%", "0.00E+00", "# ?/?", "# ?\?/?\?",
		"m/d/yyyy", "d-mmm-yy", "d-mmm", "mmm-yy", "h:mm AM/PM", "h:mm:ss AM/PM",
		"h:mm", "h:mm:ss", "m/d/yyyy h:mm" };
	static const char *const b[] = { "#,##0;-#,##0", "#,##0;[Red]-#,##0",
		"#,##0.00;-#,##0.00", "#,##0.00;[Red]-#,##0.00",
		"_(* #,##0_);_(* (#,##0);_(* \"-\"_);_(@_)",
		"_($* #,##0_);_($* (#,##0);_($* \"-\"_);_(@_)",
		"_(* #,##0.00_);_(* (#,##0.00);_(* \"-\"?\?_);_(@_)",
		"_($* #,##0.00_);_($* (#,##0.00);_($* \"-\"?\?_);_(@_)",
		"mm:ss", "[h]:mm:ss", "mm:ss.0", "##0.0E+0", "@" };

	return id >= 0 && id < 23 ? a[id] : id >= 37 && id < 50 ? b[id - 37] : "General";
}

struct line4 {
	uchar line[4];
	int colour[4];
};
static struct xf *xf, *fontv;		/* cellXfs; fonts, as parts of looks */
static int nxf, xfcap, nfont, fontcap;
static int *fill, nfill, fillcap;
static struct line4 *lines;
static int nline, linecap;
static struct { int id, fmt; } *numf;
static int nnumf, numfcap;
static int *style;			/* cellXfs to our looks */

static int line_kind(const char *v)
{
	return !v || is(v, "none") ? LN_NONE : is(v, "thick") ? LN_THICK :
		is(v, "medium") || !strncmp(v, "mediumDash", 10) ? LN_MEDIUM :
		is(v, "double") ? LN_DOUBLE : is(v, "thin") ? LN_THIN : LN_DOTS;
}

static void read_styles(const char *part)
{
	struct xml *x = part ? xml_open(z, part) : NULL;
	enum { NONE, FONTS, FILLS, BORDERS, XFS, OTHER } in = NONE;
	int k, side = 0, npal = 0, i;
	const char *v;
	struct xf base;

	memcpy(palette, palette8, sizeof(palette8));
	memcpy(palette + 8, palette8, sizeof(palette8));
	memcpy(palette + 16, palette48, sizeof(palette48));
	memset(&base, 0, sizeof(base));
	base.colour = base.back = NO_COLOUR;
	base.font = font_num("Calibri");
	base.size = 22;
	while (x && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE) {
			if (AT("fonts") || AT("fills") || AT("borders") || AT("cellXfs") ||
			    AT("dxfs") || AT("cellStyleXfs"))
				in = NONE;
			continue;
		}
		if (k != XML_OPEN)
			continue;
		if (AT("fonts")) {
			in = FONTS;
		} else if (AT("fills")) {
			in = FILLS;
		} else if (AT("borders")) {
			in = BORDERS;
		} else if (AT("cellXfs")) {
			in = XFS;
		} else if (AT("dxfs") || AT("cellStyleXfs")) {
			in = OTHER;
		} else if (AT("numFmt") && in == NONE) {
			GROW(numf, nnumf, numfcap);
			numf[nnumf].id = num_att(x, "numFmtId", 0);
			v = att(x, "formatCode");
			numf[nnumf++].fmt = v ? fmt_id(v) : 0;
		} else if (AT("rgbColor") && npal < 64) {
			palette[npal++] = colour(x);
		} else if (in == FONTS) {
			struct xf *f = nfont ? &fontv[nfont - 1] : NULL;

			if (AT("font")) {
				GROW(fontv, nfont, fontcap);
				memcpy(&fontv[nfont++], &base, sizeof(base));
			} else if (!f) {
				continue;
			} else if (AT("name") || AT("rFont")) {
				if ((v = att(x, "val")))
					f->font = font_num(v);
			} else if (AT("sz")) {
				v = att(x, "val");
				i = v ? (int)(atof(v) * 2 + 0.5) : 22;
				f->size = i < 2 ? 2 : i > 200 ? 200 : i;
			} else if (AT("b")) {
				f->bold = on_att(x, "val", 1);
			} else if (AT("i")) {
				f->italic = on_att(x, "val", 1);
			} else if (AT("strike")) {
				f->strike = on_att(x, "val", 1);
			} else if (AT("u")) {
				f->under = !is(att(x, "val"), "none");
			} else if (AT("color")) {
				f->colour = colour(x);
				if (!f->colour)
					f->colour = NO_COLOUR;
			}
		} else if (in == FILLS) {
			if (AT("fill")) {
				GROW(fill, nfill, fillcap);
				fill[nfill++] = NO_COLOUR;
				side = 0;
			} else if (AT("patternFill")) {
				v = att(x, "patternType");
				side = v && !is(v, "none") && nfill > 2;
			} else if (AT("gradientFill")) {
				side = 2;
			} else if (nfill && ((AT("fgColor") && side == 1) || (AT("color") && side == 2))) {
				fill[nfill - 1] = colour(x);
				side = 0;
			}
		} else if (in == BORDERS) {
			struct line4 *l = nline ? &lines[nline - 1] : NULL;

			if (AT("border")) {
				GROW(lines, nline, linecap);
				memset(&lines[nline], 0, sizeof(*lines));
				for (i = 0; i < 4; i++)
					lines[nline].colour[i] = NO_COLOUR;
				nline++;
				side = -1;
			} else if (l && AT("color") && side >= 0) {
				l->colour[side] = colour(x);
				if (!l->colour[side])
					l->colour[side] = NO_COLOUR;
			} else if (l) {
				side = AT("left") || AT("start") ? B_LEFT : AT("right") || AT("end") ?
					B_RIGHT : AT("top") ? B_TOP : AT("bottom") ? B_BOTTOM : -1;
				if (side >= 0)
					l->line[side] = line_kind(att(x, "style"));
			}
		} else if (in == XFS && AT("xf")) {
			struct xf *q;

			GROW(xf, nxf, xfcap);
			q = &xf[nxf++];
			i = num_att(x, "fontId", 0);
			memcpy(q, i >= 0 && i < nfont ? &fontv[i] : &base, sizeof(*q));
			i = num_att(x, "fillId", 0);
			q->back = i >= 0 && i < nfill ? fill[i] : NO_COLOUR;
			i = num_att(x, "borderId", 0);
			if (i >= 0 && i < nline)
				for (k = 0; k < 4; k++) {
					q->line[k] = lines[i].line[k];
					q->lcol[k] = q->line[k] ? lines[i].colour[k] : 0;
				}
			i = num_att(x, "numFmtId", 0);
			for (k = 0; k < nnumf && numf[k].id != i; k++)
				;
			q->fmt = k < nnumf ? numf[k].fmt : fmt_id(known_fmt(i));
		} else if (in == XFS && AT("alignment") && nxf) {
			struct xf *q = &xf[nxf - 1];

			v = att(x, "horizontal");
			q->halign = is(v, "left") || is(v, "justify") || is(v, "fill") ? H_LEFT :
				is(v, "right") ? H_RIGHT : is(v, "center") || is(v, "centerContinuous") ||
				is(v, "distributed") ? H_CENTRE : H_USUAL;
			v = att(x, "vertical");
			q->valign = is(v, "top") ? VA_TOP : v && !is(v, "bottom") ? VA_MIDDLE : VA_BOTTOM;
			q->wrap = on_att(x, "wrapText", 0);
			i = num_att(x, "indent", 0);
			q->indent = i < 0 ? 0 : i > 50 ? 50 : i;
		}
	}
	xml_close(x);
	xf_usual(nxf ? &xf[0] : nfont ? &fontv[0] : &base);
	style = xalloc((nxf + 1) * sizeof(*style));
	for (i = 1; i < nxf; i++)
		style[i] = xf_id(&xf[i]);
	free(fontv);
	free(fill);
	free(lines);
	free(numf);
	fontv = NULL;
	fill = NULL;
	lines = NULL;
	numf = NULL;
	nfont = fontcap = nfill = fillcap = nline = linecap = nnumf = numfcap = 0;
}

static int style_of(struct xml *x)
{
	int i = num_att(x, "s", 0);

	return i > 0 && i < nxf ? style[i] : 0;
}

/* ---------- tables: a formula may say Table1[Price] ---------- */

static struct tab {
	struct tab *next;
	char *name, *sheet;
	struct area a;
	int head, total;
	char **col;
	int ncol, colcap;
} *tabs;

static void read_tab(const char *part, const char *sheet)
{
	struct xml *x = xml_open(z, part);
	struct tab *t = NULL;
	const char *v;
	int k;

	while (x && (k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (AT("table") && !t) {
			t = xalloc(sizeof(*t));
			v = att(x, "displayName");
			t->name = xstrdup(v ? v : "");
			t->sheet = xstrdup(sheet);
			v = att(x, "ref");
			if (!v || !read_area(v, &t->a, NULL))
				t->a.r0 = -1;
			t->head = num_att(x, "headerRowCount", 1);
			t->total = num_att(x, "totalsRowCount", 0);
			t->next = tabs;
			tabs = t;
		} else if (AT("tableColumn") && t) {
			v = att(x, "name");
			GROW(t->col, t->ncol, t->colcap);
			t->col[t->ncol++] = xstrdup(v ? v : "");
		}
	}
	xml_close(x);
}

static void put_ref(struct buf *o, const struct tab *t, int r0, int c0, int r1, int c1)
{
	char a[24];
	const char *s;

	buf_add(o, "'", 1);
	for (s = t->sheet; *s; s++) {
		if (*s == '\'')
			buf_add(o, "'", 1);
		buf_add(o, s, 1);
	}
	buf_add(o, "'!", 2);
	ref_name(a, r0, c0, RF_ROW0 | RF_COL0);
	buf_add(o, a, -1);
	if (r0 != r1 || c0 != c1) {
		buf_add(o, ":", 1);
		ref_name(a, r1, c1, RF_ROW0 | RF_COL0);
		buf_add(o, a, -1);
	}
}

/* what is in the brackets after a table's name; the length, 0: not known */
static int tab_part(const struct tab *t, const char *s, int row, struct buf *o)
{
	const char *p = s;
	int deep = 0, c0 = -1, c1 = -1, what = 0, i, r0, r1;	/* what: 1 all 2 head 4 total 8 row 16 data */
	char w[300];
	int n = 0;

	if (*p != '[')
		return 0;
	for (;; p++) {
		if (!*p)
			return 0;
		if (*p == '\'' && p[1]) {		/* the next one means nothing */
			if (n < 298)
				w[n++] = *++p;
			continue;
		}
		if (*p == '[') {
			deep++;
			n = 0;
			continue;
		}
		if (*p == ']' || (*p == ',' && deep == 1) || (*p == ':' && deep == 1)) {
			w[n] = 0;
			if (n && deep > (p[0] != ']')) {
				if (*w == '#') {
					what |= !strcmp(w, "#All") ? 1 : !strcmp(w, "#Headers") ? 2 :
						!strcmp(w, "#Totals") ? 4 : !strcmp(w, "#Data") ? 16 :
						!strcmp(w, "#This Row") ? 8 : 0;
				} else {
					for (i = 0; i < t->ncol && strcmp(t->col[i], w); i++)
						;
					if (i == t->ncol)
						return 0;
					if (c0 < 0)
						c0 = i;
					c1 = i;
				}
			}
			n = 0;
			if (*p == ']' && !--deep)
				break;
			continue;
		}
		if (n < 298 && !(deep == 1 && *p == ' ' && p[1] == '['))
			w[n++] = *p;
	}
	r0 = t->a.r0 + t->head;
	r1 = t->a.r1 - t->total;
	if (what & 1) {
		r0 = t->a.r0;
		r1 = t->a.r1;
	} else if (what & 8) {
		r0 = r1 = row;
	} else if (what) {
		if (what & 2)
			r0 = t->a.r0;
		if (what == 2)
			r1 = r0;
		if (what & 4)
			r1 = t->a.r1;
		if (what == 4)
			r0 = r1;
	}
	if (c0 < 0) {
		c0 = 0;
		c1 = t->a.c1 - t->a.c0;
	}
	if (c1 < c0)
		return 0;
	put_ref(o, t, r0, t->a.c0 + c0, r1, t->a.c0 + c1);
	return p + 1 - s;
}

/* a formula with the tables' names as areas; NULL: there are none in it */
static char *no_tabs(const char *s, int row, int col)
{
	struct buf o = { 0 };
	int in = 0, any = 0, word = 0;
	const char *p, *from = s;

	if (!tabs || !strpbrk(s, "[") )
		return NULL;
	for (p = s; *p; p++) {
		struct tab *t = NULL;
		int n = 0;

		if (*p == '"' || *p == '\'') {
			if (!in)
				in = *p;
			else if (in == *p)
				in = 0;
		}
		if (in)
			continue;
		if (*p == '[' && !word) {		/* in the table itself: [Price] */
			for (t = tabs; t && !in_area(&t->a, row, col); t = t->next)
				;
		} else if (!word) {
			for (t = tabs; t; t = t->next) {
				n = strlen(t->name);
				if (n && !strncmp(p, t->name, n) && p[n] == '[')
					break;
			}
		}
		if (t) {
			int was = o.n, k;

			buf_add(&o, from, p - from);
			k = tab_part(t, p + n, row, &o);
			if (!k) {
				o.n = was;
				buf_free(&o);
				return NULL;
			}
			any = 1;
			from = p + n + k;
			p = from - 1;
			word = 0;
			continue;
		}
		word = is_word((uchar)*p) || *p == '_' || *p == '.' || (uchar)*p >= 0x80;
	}
	if (!any)
		return NULL;
	buf_add(&o, from, -1);
	return o.s;
}

static void tabs_free(void)
{
	struct tab *t;
	int i;

	while ((t = tabs)) {
		tabs = t->next;
		for (i = 0; i < t->ncol; i++)
			free(t->col[i]);
		free(t->col);
		free(t->name);
		free(t->sheet);
		free(t);
	}
}

/* ---------- charts ---------- */

static void read_chart(struct chart *c, const char *part)
{
	struct xml *x = xml_open(z, part);
	struct chart_parts p;
	struct chart own;
	struct buf t = { 0 }, title = { 0 };
	int k, kind = -1, ser = 0, tx = 0, cat = 0, val = 0, plot = 0, named = 0, id = -1, axis = 0;
	int in_title = 0, two = 0;
	struct area a, v;
	const char *w;

	if (!x)
		return;
	memset(&p, 0, sizeof(p));
	memcpy(&own, c, sizeof(own));
	p.c = &own;
	p.sheet = -1;
	p.names.r0 = -1;
	v.r0 = -1;
	while ((k = xml_next(x)) != XML_END) {
		const char *n = nm(x);
		int open = k == XML_OPEN;

		if (k == XML_TEXT)
			continue;
		if (!strcmp(n, "plotArea")) {
			plot = open;
		} else if (!strcmp(n, "title")) {
			in_title = open && !plot;
		} else if (open && !strcmp(n, "t") && in_title) {
			text_in(x, &t);
			buf_add(&title, t.s, t.n);
		} else if (open && !strcmp(n, "legend")) {
			own.legend = 1;
		} else if (!strcmp(n, "ser")) {
			if (open) {
				named = 0;
				v.r0 = -1;
			} else if (v.r0 >= 0) {
				parts_series(&p, id, &v, named);
			}
			ser = open;
		} else if (plot && !ser && open && strlen(n) > 5 && !strcmp(n + strlen(n) - 5, "Chart")) {
			int was = kind;

			kind = !strncmp(n, "bar", 3) ? CH_COLUMN : !strncmp(n, "line", 4) ? CH_LINE :
				!strncmp(n, "area", 4) ? CH_AREA : !strncmp(n, "pie", 3) ||
				!strcmp(n, "ofPieChart") || !strcmp(n, "doughnutChart") ? CH_PIE :
				!strcmp(n, "scatterChart") ? CH_XY : -1;
			if (kind < 0) {
				lose("a chart of a kind this program doesn't have");
				kind = CH_LINE;
			}
			if (was >= 0) {
				two = was != kind;
				kind = was;
			}
		} else if (open && !strcmp(n, "barDir")) {
			if (is(att(x, "val"), "bar") && kind == CH_COLUMN)
				kind = CH_BAR;
		} else if (open && !strcmp(n, "grouping")) {
			w = att(x, "val");
			own.stacked = is(w, "stacked") || is(w, "percentStacked");
		} else if (!strcmp(n, "tx") && ser) {
			tx = open;
		} else if (!strcmp(n, "cat") || !strcmp(n, "xVal")) {
			cat = open;
		} else if (!strcmp(n, "val") || !strcmp(n, "yVal")) {
			val = open;
		} else if (!strcmp(n, "valAx")) {
			axis += open;
		} else if (open && !strcmp(n, "f") && ser) {
			int q = -1;

			text_in(x, &t);
			if (t.n > 290 || !read_area(t.s, &a, &q) || q < 0)
				continue;
			if (val) {
				v = a;
				id = q;
			} else if (tx) {
				named = 1;
			} else if (cat) {
				p.names = a;
			}
		}
	}
	xml_close(x);
	if (two)
		lose("a chart of two kinds in one");
	if (title.n)
		own.title = xstrdup(title.s);
	own.kind = kind < 0 ? CH_COLUMN : kind;
	if (p.n)
		parts_end(&p);
	else
		lose("a chart without cells");
	own.next = c->next;
	if (p.n)
		memcpy(c, &own, sizeof(own));
	else
		c->w = 0;			/* not to be kept */
	buf_free(&t);
	buf_free(&title);
}

static void read_drawing(struct sheet *s, const char *part)
{
	struct xml *x = xml_open(z, part);
	struct rel *rels = rels_read(z, part), *r;
	int k, to = 0, i, at[2][4], w = 0, h = 0;	/* col, off, row, off */
	static const char *const what[] = { "col", "colOff", "row", "rowOff" };
	struct buf t = { 0 };
	struct chart *c;

	memset(at, 0, sizeof(at));
	while (x && (k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (AT("from")) {
			to = 0;
			memset(at, 0, sizeof(at));
			w = h = 0;
		} else if (AT("to")) {
			to = 1;
		} else if (AT("ext") && att(x, "cx") && !w) {
			w = num_att(x, "cx", 0) / EMU;
			h = num_att(x, "cy", 0) / EMU;
		} else if (AT("pic") || AT("sp") || AT("cxnSp")) {
			lose("pictures and drawings");
			xml_skip(x);
		} else if (AT("chart") && (r = rel_find(rels, att(x, "r:id")))) {
			c = chart_new(s);
			for (i = 0; i < 2; i++) {
				at[i][0] = at[i][0] < 0 ? 0 : at[i][0] >= MAXCOL ? MAXCOL - 1 : at[i][0];
				at[i][2] = at[i][2] < 0 ? 0 : at[i][2] >= MAXROW ? MAXROW - 1 : at[i][2];
			}
			c->col = at[0][0];
			c->dx = at[0][1] / EMU;
			c->row = at[0][2];
			c->dy = at[0][3] / EMU;
			if (to) {
				w = at[1][1] / EMU - c->dx;
				for (i = c->col; i < at[1][0] && i < c->col + 200; i++)
					w += col_width(s, i);
				h = at[1][3] / EMU - c->dy;
				for (i = c->row; i < at[1][2] && i < c->row + 200; i++)
					h += row_high(s, i);
			}
			c->w = w < 1000 ? 7200 : w > 30000 ? 30000 : w;
			c->h = h < 700 ? 4000 : h > 30000 ? 30000 : h;
			read_chart(c, r->to);
			if (!c->w) {
				struct chart **q;

				for (q = &s->charts; *q != c; q = &(*q)->next)
					;
				*q = NULL;
				chart_free(c);
			}
		} else {
			for (i = 0; i < 4 && !AT(what[i]); i++)
				;
			if (i < 4) {
				text_in(x, &t);
				at[to][i] = atoi(t.s);
			}
		}
	}
	buf_free(&t);
	rels_free(rels);
	xml_close(x);
}

/* ---------- sheets ---------- */

static struct str **words;		/* sharedStrings.xml */
static int nwords, wordcap;
static int d1904;

static void read_words(const char *part)
{
	struct xml *x = part ? xml_open(z, part) : NULL;
	struct buf t = { 0 };
	int k;

	while (x && (k = xml_next(x)) != XML_END)
		if (k == XML_OPEN && AT("si")) {
			rich_in(x, &t);
			GROW(words, nwords, wordcap);
			words[nwords++] = str_keep(str_new(t.s, t.n));
		}
	xml_close(x);
	buf_free(&t);
}

static struct code **shared;		/* formulas that several cells have */
static int nshared;

static struct code *read_code(struct sheet *s, const char *f, int row, int col)
{
	int bad;
	char *t = no_tabs(f, row, col);
	struct code *c = code_read(t ? t : f, -1, P_XLSX, s->id, row, col, &bad);

	free(t);
	if (!c) {
		c = code_raw(f);
		lose("a formula that this program doesn't understand");
	}
	return c;
}

static void read_cell(struct xml *x, struct sheet *s, int row, int *next, int rstyle)
{
	static struct buf v, f;
	const char *a = att(x, "r"), *t = att(x, "t");
	int col = *next, r = row, k, st = att(x, "s") ? style_of(x) : 0, type = C_NUM, has = 0;
	struct code *code = NULL;
	struct cell *c;
	struct str *str = NULL;
	double val = 0;
	int err = 0, many = 0;

	cell_ref(a, &r, &col);
	*next = col + 1;
	if (col >= MAXCOL || row >= MAXROW) {
		xml_skip(x);
		return;
	}
	if (t)
		type = is(t, "s") ? -1 : is(t, "str") || is(t, "inlineStr") ? C_STR : is(t, "b") ? C_BOOL :
			is(t, "e") ? C_ERR : is(t, "d") ? -2 : C_NUM;
	v.n = f.n = 0;
	while ((k = xml_next(x)) != XML_END && !(k == XML_CLOSE && AT("c"))) {
		if (k != XML_OPEN)
			continue;
		if (AT("v")) {
			text_in(x, &v);
			has = v.n > 0 || type == C_STR;
		} else if (AT("is")) {
			rich_in(x, &v);
			has = 1;
		} else if (AT("f")) {
			const char *ft = att(x, "t"), *ref = att(x, "ref"), *si = att(x, "si");
			int sh = is(ft, "shared") && si ? atoi(si) : -1, arr = is(ft, "array");
			struct area q;

			if (is(ft, "dataTable"))
				lose("what-if tables");
			many = arr && ref && read_area(ref, &q, NULL) && (q.r0 != q.r1 || q.c0 != q.c1);
			text_in(x, &f);
			if (sh >= 0 && sh < 1000000) {
				if (f.n) {
					code = read_code(s, f.s, row, col);
					if (sh >= nshared) {
						shared = xrealloc(shared, (sh + 64) * sizeof(*shared));
						memset(shared + nshared, 0, (sh + 64 - nshared) * sizeof(*shared));
						nshared = sh + 64;
					}
					if (shared[sh])
						code_put(shared[sh]);
					shared[sh] = code_get(code);
				} else if (sh < nshared && shared[sh]) {
					code = code_get(shared[sh]);
				}
			} else if (f.n) {
				code = read_code(s, f.s, row, col);
			}
			if (code && arr && !(code->flags & CF_RAW))
				code = code_array(code);
		} else if (AT("extLst")) {
			xml_skip(x);
		}
	}
	if (many) {
		lose("a formula that fills several cells");
		code_put(code);
		code = NULL;
	}
	if (!has && !code) {
		if (st != (rstyle ? rstyle : col < s->ncol ? s->col[col].style : 0))
			cell_make(s, row, col)->style = st;
		return;
	}
	if (has) {
		if (type == -1) {
			k = atoi(v.s);
			type = C_STR;
			str = k >= 0 && k < nwords ? str_get(words[k]) : str_keep(str_new("", 0));
		} else if (type == C_STR) {
			str = str_keep(str_new(v.s, v.n));
		} else if (type == C_ERR) {
			err = err_of(v.s, v.n);
			if (!err)
				err = ERR_VALUE;
		} else if (type == -2) {
			int y = 1900, m = 1, d = 1, h = 0, i = 0;
			double sec = 0;

			sscanf(v.s, "%d-%d-%dT%d:%d:%lf", &y, &m, &d, &h, &i, &sec);
			type = C_NUM;
			val = date_make(y, m < 1 || m > 12 ? 1 : m, d) + (h * 3600.0 + i * 60 + sec) / 86400;
		} else {
			k = *v.s == '-';
			read_num(v.s + k, v.s + v.n, &val);
			if (k)
				val = -val;
			if (d1904 && type == C_NUM) {
				int kind = fmts[xfs[st].fmt].kind;

				if (kind == K_DATE || kind == K_DATETIME)
					val += 1462;
			}
		}
	}
	c = cell_make(s, row, col);
	c->style = st;
	if (code) {
		struct form *q = load_form(s, c, col, code);

		if (!has)
			return;
		q->state &= ~FS_DIRTY;
		q->type = type;
		if (type == C_STR)
			q->s = str;
		else if (type == C_ERR)
			q->err = err;
		else
			q->v = val;
		return;
	}
	c->type = type;
	if (type == C_STR)
		c->s = str;
	else if (type == C_ERR)
		c->err = err;
	else
		c->v = val;
}

static int twips(const char *v)			/* a height in points */
{
	double d = v ? atof(v) : 0;

	return d <= 0 || d > 1600 ? 0 : (int)(d * 20 + 0.5);
}

static void read_view(struct xml *x, struct sheet *s)
{
	const char *v = att(x, "topLeftCell");
	int k, r, c;

	s->nogrid = !on_att(x, "showGridLines", 1);
	k = num_att(x, "zoomScale", 100);
	s->zoom = k < 20 ? 20 : k > 400 ? 400 : k;
	if (cell_ref(v, &r, &c)) {
		s->top = r;
		s->left = c;
	}
	while ((k = xml_next(x)) != XML_END && !(k == XML_CLOSE && AT("sheetView"))) {
		if (k != XML_OPEN)
			continue;
		if (AT("pane")) {
			if (!is(att(x, "state"), "frozen") && !is(att(x, "state"), "frozenSplit"))
				continue;
			s->fc = num_att(x, "xSplit", 0);
			s->fr = num_att(x, "ySplit", 0);
			s->fc = s->fc < 0 || s->fc > 1000 ? 0 : s->fc;
			s->fr = s->fr < 0 || s->fr > 1000 ? 0 : s->fr;
			v = att(x, "topLeftCell");
			if (cell_ref(v, &r, &c)) {
				s->top = r;
				s->left = c;
			}
		} else if (AT("selection")) {
			v = att(x, "activeCell");
			if (cell_ref(v, &r, &c)) {
				s->row = s->arow = r;
				s->col0 = s->acol = c;
			}
		}
	}
	if (s->top < s->fr)
		s->top = s->fr;
	if (s->left < s->fc)
		s->left = s->fc;
}

static void read_filter(struct xml *x, struct sheet *s)
{
	const char *v = att(x, "ref");
	int k, col = 0, n = 0, d = 1;

	if (!v || !read_area(v, &s->filt, NULL))
		s->filt.r0 = -1;
	while (d > 0 && (k = xml_next(x)) != XML_END) {
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
		if (k != XML_OPEN || s->filt.r0 < 0)
			continue;
		if (AT("filterColumn")) {
			col = s->filt.c0 + num_att(x, "colId", 0);
			n = 0;
		} else if (AT("filter") && (v = att(x, "val"))) {
			if (n++) {
				lose("a filter for several values");
				continue;
			}
			GROW(s->crit, s->ncrit, s->critcap);
			s->crit[s->ncrit].col = col;
			s->crit[s->ncrit++].is = xstrdup(v);
		} else if (AT("customFilter") || AT("top10") || AT("dynamicFilter") || AT("colorFilter")) {
			lose("a filter with conditions");
		}
	}
}

static void read_sheet(struct sheet *s, const char *part)
{
	struct xml *x = xml_open(z, part);
	struct rel *rels = rels_read(z, part), *r;
	int k, row = -1, col = 0, high = 0, hidden = 0, set = 0, rstyle = 0, i;
	const char *v, *draw = NULL;

	s->width = 960;
	s->high = 300;
	for (r = rels; r; r = r->next)
		if (is(r->type, "comments"))
			lose("comments");
	while (x && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE) {
			if (AT("row"))
				load_rows(row, 1, high, hidden, set, rstyle);
			continue;
		}
		if (k != XML_OPEN)
			continue;
		if (AT("c")) {
			read_cell(x, s, row, &col, rstyle);
		} else if (AT("row")) {
			row = num_att(x, "r", row + 2) - 1;
			if (row < 0 || row >= MAXROW)
				row = MAXROW - 1;
			col = 0;
			high = twips(att(x, "ht"));
			set = on_att(x, "customHeight", 0);
			hidden = on_att(x, "hidden", 0);
			rstyle = on_att(x, "customFormat", 0) ? style_of(x) : 0;
		} else if (AT("col")) {
			int a = num_att(x, "min", 1) - 1, b = num_att(x, "max", 1) - 1, w, st, hid;

			v = att(x, "width");
			w = !v ? s->width : atof(v) > 190 ? 20000 : atof(v) < 0 ? 0 : (int)(atof(v) * CHAR + 0.5);
			i = num_att(x, "style", 0);
			st = i > 0 && i < nxf ? style[i] : 0;
			hid = on_att(x, "hidden", 0);
			if (hid && !w)
				w = s->width;
			if (a < 0 || b >= MAXCOL || b < a)
				continue;
			if (b - a > 200 && !hid && !st) {
				s->width = w;
				b = s->ncol - 1;
			}
			for (i = a; i <= b && i < a + 1024; i++) {
				struct col *c = col_make(s, i);

				c->width = w;
				c->style = st;
				c->hidden = hid;
			}
		} else if (AT("sheetFormatPr")) {
			double w = (v = att(x, "defaultColWidth")) ? atof(v) * CHAR :
				(v = att(x, "baseColWidth")) ?
				((int)(atof(v) * 7 + 12) & ~7) * 15 : 960;

			s->width = w < 100 || w > 20000 ? 960 : (int)(w + 0.5);
			i = twips(att(x, "defaultRowHeight"));
			if (i)
				s->high = i;
		} else if (AT("sheetView")) {
			read_view(x, s);
		} else if (AT("mergeCell")) {
			struct area a;

			if ((v = att(x, "ref")) && read_area(v, &a, NULL)) {
				GROW(s->merge, s->nmerge, s->mergecap);
				s->merge[s->nmerge++] = a;
			}
		} else if (AT("autoFilter")) {
			read_filter(x, s);
		} else if (AT("pageSetUpPr")) {
			s->fit = on_att(x, "fitToPage", 0);
		} else if (AT("printOptions")) {
			s->print_grid = on_att(x, "gridLines", 0);
			s->print_heads = on_att(x, "headings", 0);
		} else if (AT("pageSetup")) {
			s->landscape = is(att(x, "orientation"), "landscape");
			s->a4 = num_att(x, "paperSize", 1) == 9;
		} else if (AT("conditionalFormatting") || AT("conditionalFormattings")) {
			lose("conditional formats");
			xml_skip(x);
		} else if (AT("dataValidations")) {
			lose("rules for what may be typed");
			xml_skip(x);
		} else if (AT("hyperlinks")) {
			lose("links");
			xml_skip(x);
		} else if (AT("sheetProtection")) {
			lose("the sheets' protection");
		} else if (AT("sparklineGroups")) {
			lose("sparklines");
			xml_skip(x);
		} else if (AT("drawing") && (r = rel_find(rels, att(x, "r:id")))) {
			draw = r->to;
		} else if (AT("tablePart") && (r = rel_find(rels, att(x, "r:id")))) {
			lose("the look of tables");
		}
	}
	xml_close(x);
	load_done(s);
	for (i = 0; s->ncrit && i < s->nrat; i++)
		if (s->rat[i].hidden && in_area(&s->filt, s->rat[i].row, s->filt.c0))
			s->rat[i].hidden = 2;
	for (i = 0; i < nshared; i++)
		if (shared[i])
			code_put(shared[i]);
	free(shared);
	shared = NULL;
	nshared = 0;
	if (draw)
		read_drawing(s, draw);
	rels_free(rels);
}

struct sheetin {
	char *name, *part;
	int hidden, id;
};

static void define(struct xml *x, struct sheetin *in, int n)
{
	const char *v = att(x, "name");
	char *name = xstrdup(v ? v : "");
	int k = num_att(x, "localSheetId", -1), hid = on_att(x, "hidden", 0), bad;
	int id = k >= 0 && k < n ? in[k].id : -1;
	struct buf t = { 0 };
	struct code *c;

	text_in(x, &t);
	if (!strcmp(name, "_xlnm.Print_Area") && id >= 0) {
		if (t.n > 290 || !read_area(t.s, &by_id[id]->print, NULL))
			by_id[id]->print.r0 = -1;
	} else if (!strcmp(name, "_xlnm.Print_Titles")) {
		lose("rows that are printed on each page");
	} else if (strncmp(name, "_xlnm.", 6) && *name) {
		c = code_read(t.s, t.n, P_XLSX, id < 0 ? in[0].id : id, 0, 0, &bad);
		if (c)
			load_name(name, id, c);
		else if (!hid)
			lose("a name that this program doesn't understand");
	}
	free(name);
	buf_free(&t);
}

int xlsx_read(const char *path)
{
	struct sheetin *in = NULL;
	int n = 0, cap = 0, k, i, active = 0;
	char *book = NULL;
	struct rel *rels, *r;
	struct xml *x;
	const char *v;

	z = zip_open(path);
	if (!z)
		return 0;
	rels = rels_read(z, "");
	r = rel_type(rels, "officeDocument");
	book = xstrdup(r ? r->to : "xl/workbook.xml");
	rels_free(rels);
	rels = rels_read(z, book);
	x = xml_open(z, book);
	if (!x) {
		free(book);
		rels_free(rels);
		zip_close(z);
		return 0;
	}
	r = rel_type(rels, "theme");
	read_theme(r ? r->to : NULL);
	r = rel_type(rels, "styles");
	read_styles(r ? r->to : NULL);
	r = rel_type(rels, "sharedStrings");
	read_words(r ? r->to : NULL);
	d1904 = 0;
	while ((k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (AT("workbookPr")) {
			d1904 = on_att(x, "date1904", 0);
		} else if (AT("workbookView")) {
			active = num_att(x, "activeTab", 0);
		} else if (AT("sheet")) {
			struct sheetin s;

			v = att(x, "name");
			s.name = xstrdup(v ? v : "Sheet");
			v = att(x, "state");
			s.hidden = v && !is(v, "visible");
			r = rel_find(rels, att(x, "r:id"));
			if (r && is(r->type, "chartsheet")) {
				lose("a chart that fills a sheet of its own");
				r = NULL;
			}
			s.part = xstrdup(r ? r->to : "");
			s.id = book_sheet(s.name, strlen(s.name));
			GROW(in, n, cap);
			in[n++] = s;
		} else if (AT("definedName") && n) {
			define(x, in, n);
		} else if (AT("externalReferences")) {
			lose("values from other files");
		} else if (AT("pivotCaches")) {
			lose("pivot tables");
		}
	}
	xml_close(x);
	rels_free(rels);
	for (i = 0; i < n; i++) {		/* their tables, before any formula */
		rels = rels_read(z, in[i].part);
		for (r = rels; r; r = r->next)
			if (is(r->type, "table"))
				read_tab(r->to, in[i].name);
		rels_free(rels);
	}
	for (i = 0; i < n; i++) {
		struct sheet *s = load_sheet(by_id[in[i].id]->name);

		s->hidden = in[i].hidden;
		read_sheet(s, in[i].part);
	}
	now = active;
	for (i = 0; i < n; i++) {
		free(in[i].name);
		free(in[i].part);
	}
	free(in);
	for (i = 0; i < nwords; i++)
		str_put(words[i]);
	free(words);
	free(xf);
	free(style);
	words = NULL;
	xf = NULL;
	style = NULL;
	nwords = wordcap = nxf = xfcap = 0;
	tabs_free();
	free(book);
	zip_close(z);
	z = NULL;
	return 1;
}

/* ---------- writing ---------- */

#define MAIN	" xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"" \
	" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
#define RELS	"http://schemas.openxmlformats.org/officeDocument/2006/relationships/"

static void part(const char *name)
{
	xw_flush();
	zout_file(name, 1);
	xw("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
}

static void put_att(const char *name, const char *v)
{
	xwf(" %s=\"", name);
	xw_text(v, -1);
	xw("\"");
}

/* a number with a few digits after its point, whatever printf() does */
static const char *short_num(double v)
{
	static char t[4][32];
	static int k;

	k = (k + 1) & 3;
	num_full(floor(v * 10000 + 0.5) / 10000, t[k]);
	return t[k];
}

static void put_area(const struct area *a, int fixed)
{
	char t[24];

	ref_name(t, a->r0, a->c0, fixed ? RF_ROW0 | RF_COL0 : 0);
	xw(t);
	if (a->r0 != a->r1 || a->c0 != a->c1) {
		ref_name(t, a->r1, a->c1, fixed ? RF_ROW0 | RF_COL0 : 0);
		xwf(":%s", t);
	}
}

static void sheet_area(int sheet, const struct area *a)
{
	const char *s;

	xw("'");
	for (s = by_id[sheet]->name; *s; s++) {
		if (*s == '\'')
			xw("'");
		xw_text(s, 1);
	}
	xw("'!");
	put_area(a, 1);
}

static int same_font(const struct xf *a, const struct xf *b)
{
	return a->font == b->font && a->size == b->size && a->bold == b->bold &&
		a->italic == b->italic && a->under == b->under && a->strike == b->strike &&
		a->colour == b->colour;
}

static int same_line(const struct xf *a, const struct xf *b)
{
	return !memcmp(a->line, b->line, 4) && !memcmp(a->lcol, b->lcol, sizeof(a->lcol));
}

static u16 *xfnum;			/* our looks to the file's */

static void write_colour(const char *name, int c)
{
	if (c == NO_COLOUR)
		xwf("<%s indexed=\"64\"/>", name);
	else
		xwf("<%s rgb=\"FF%06X\"/>", name, c);
}

static void write_styles(const uchar *used)
{
	static const char *const kind[] = { "", "thin", "medium", "thick", "dotted", "double" };
	/* as the file has the sides */
	static const char *const side[] = { "left", "right", "top", "bottom" };
	static const char *const hal[] = { "", "left", "center", "right" };
	int *of = xalloc(nxfs * sizeof(int)), *font = xalloc(nxfs * sizeof(int));
	int *back = xalloc(nxfs * sizeof(int)), *line = xalloc(nxfs * sizeof(int));
	int n = 0, i, k, nf, nb, nl;

	xfnum = xalloc((nxfs + 1) * sizeof(*xfnum));
	for (i = 0; i < nxfs; i++)
		if (!i || used[i]) {
			xfnum[i] = n;
			of[n++] = i;
		}
	part("xl/styles.xml");
	xw("<styleSheet" MAIN);
	for (i = k = 0; i < n; i++) {
		int f = xfs[of[i]].fmt, j;

		for (j = 0; j < i && xfs[of[j]].fmt != f; j++)
			;
		if (!f || j < i)
			continue;
		if (!k++)
			xw("<numFmts>");
		xwf("<numFmt numFmtId=\"%d\"", 164 + f);
		put_att("formatCode", fmts[f].code);
		xw("/>");
	}
	xw(k ? "</numFmts><fonts>" : "<fonts>");
	for (i = nf = 0; i < n; i++) {
		const struct xf *q = &xfs[of[i]];

		for (k = 0; k < i && !same_font(q, &xfs[of[k]]); k++)
			;
		font[i] = k < i ? font[k] : nf;
		if (k < i)
			continue;
		nf++;
		xw("<font>");
		if (q->bold)
			xw("<b/>");
		if (q->italic)
			xw("<i/>");
		if (q->strike)
			xw("<strike/>");
		if (q->under)
			xw("<u/>");
		xwf("<sz val=\"%s\"/>", short_num(q->size / 2.0));
		if (q->colour != NO_COLOUR)
			write_colour("color", q->colour);
		xw("<name");
		put_att("val", fontnames[q->font]);
		xw("/></font>");
	}
	xw("</fonts><fills><fill><patternFill patternType=\"none\"/></fill>"
	   "<fill><patternFill patternType=\"gray125\"/></fill>");
	for (i = 0, nb = 2; i < n; i++) {
		int c = xfs[of[i]].back;

		for (k = 0; k < i && xfs[of[k]].back != c; k++)
			;
		back[i] = c == NO_COLOUR ? 0 : k < i ? back[k] : nb;
		if (c == NO_COLOUR || k < i)
			continue;
		nb++;
		xw("<fill><patternFill patternType=\"solid\">");
		write_colour("fgColor", c);
		xw("<bgColor indexed=\"64\"/></patternFill></fill>");
	}
	xw("</fills><borders><border><left/><right/><top/><bottom/><diagonal/></border>");
	for (i = 0, nl = 1; i < n; i++) {
		const struct xf *q = &xfs[of[i]];

		for (k = 0; k < i && !same_line(q, &xfs[of[k]]); k++)
			;
		line[i] = !(q->line[0] | q->line[1] | q->line[2] | q->line[3]) ? 0 : k < i ? line[k] : nl;
		if (line[i] < nl)
			continue;
		nl++;
		xw("<border>");
		for (k = 0; k < 4; k++) {
			if (!q->line[k]) {
				xwf("<%s/>", side[k]);
				continue;
			}
			xwf("<%s style=\"%s\">", side[k], kind[q->line[k]]);
			write_colour("color", q->lcol[k]);
			xwf("</%s>", side[k]);
		}
		xw("<diagonal/></border>");
	}
	xw("</borders><cellStyleXfs><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/>"
	   "</cellStyleXfs><cellXfs>");
	for (i = 0; i < n; i++) {
		const struct xf *q = &xfs[of[i]];

		xwf("<xf numFmtId=\"%d\" fontId=\"%d\" fillId=\"%d\" borderId=\"%d\" xfId=\"0\"%s%s%s%s",
		    q->fmt ? 164 + q->fmt : 0, font[i], back[i], line[i],
		    q->fmt ? " applyNumberFormat=\"1\"" : "", font[i] ? " applyFont=\"1\"" : "",
		    back[i] ? " applyFill=\"1\"" : "", line[i] ? " applyBorder=\"1\"" : "");
		if (!q->halign && !q->valign && !q->wrap && !q->indent) {
			xw("/>");
			continue;
		}
		xw(" applyAlignment=\"1\"><alignment");
		if (q->halign)
			xwf(" horizontal=\"%s\"", hal[q->halign]);
		if (q->valign)
			xwf(" vertical=\"%s\"", q->valign == VA_TOP ? "top" : "center");
		if (q->wrap)
			xw(" wrapText=\"1\"");
		if (q->indent)
			xwf(" indent=\"%d\"", q->indent);
		xw("/></xf>");
	}
	xw("</cellXfs><cellStyles><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles>"
	   "</styleSheet>");
	free(of);
	free(font);
	free(back);
	free(line);
}

static struct str **out;		/* the texts, in the order they came */
static int nout, outcap;

static int word_num(struct str *s)
{
	if (!s->num) {
		GROW(out, nout, outcap);
		out[nout++] = s;
		s->num = nout;
	}
	return s->num - 1;
}

static void put_words(const char *s, int n)
{
	int i, from = 0;

	xw(n && (s[0] <= ' ' || s[n - 1] <= ' ' || memchr(s, '\n', n)) ?
	   "<t xml:space=\"preserve\">" : "<t>");
	/* what looks like _x000D_ has to say that it isn't */
	for (i = 0; i + 6 < n; i++)
		if (s[i] == '_' && s[i + 1] == 'x' && s[i + 6] == '_' &&
		    strspn(s + i + 2, "0123456789abcdefABCDEF") == 4) {
			xw_text(s + from, i - from);
			xw("_x005F_");
			from = i + 1;
		}
	xw_text(s + from, n - from);
	xw("</t>");
}

static void write_cell(const struct sheet *s, const struct cell *c, int col)
{
	char t[40];
	double v = 0;
	struct str *w = NULL;
	int err = 0, type = c->type == C_NONE ? C_NONE : value_of(c, &v, &w, &err);
	struct buf b = { 0 };

	ref_name(t, c->row, col, 0);
	xwf("<c r=\"%s\"", t);
	if (c->style)
		xwf(" s=\"%d\"", xfnum[c->style]);
	if (type == C_NONE && c->type != C_FORM) {
		xw("/>");
		return;
	}
	if (type == C_STR)
		xw(c->type == C_FORM ? " t=\"str\"" : " t=\"s\"");
	else if (type == C_BOOL)
		xw(" t=\"b\"");
	else if (type == C_ERR)
		xw(" t=\"e\"");
	xw(">");
	if (c->type == C_FORM) {
		const struct code *k = c->f->code;

		if (k->flags & CF_RAW)
			buf_add(&b, (const char *)k->t, -1);
		else
			code_write(k, P_XLSX, s->id, c->row, col, &b);
		/* one that LibreOffice wrote and this program didn't understand */
		if (!(k->flags & CF_RAW) || !strstr(b.s, "[.")) {
			if (k->flags & CF_ARRAY)
				xwf("<f t=\"array\" ref=\"%s\">", t);
			else
				xw("<f>");
			xw_text(b.s, b.n);
			xw("</f>");
		}
		buf_free(&b);
	}
	switch (type) {
	case C_NUM:
		num_full(v, t);
		xwf("<v>%s</v>", t);
		break;
	case C_BOOL:
		xw(v ? "<v>1</v>" : "<v>0</v>");
		break;
	case C_ERR:
		xwf("<v>%s</v>", err_name[err == ERR_LOOP ? ERR_NUM : err]);
		break;
	case C_STR:
		if (c->type == C_FORM) {
			xw("<v>");
			xw_text(w->s, w->n);
			xw("</v>");
		} else {
			xwf("<v>%d</v>", word_num(w));
		}
		break;
	}
	xw("</c>");
}

static void write_sheet(int i)
{
	struct sheet *s = sheets[i];
	char t[40];
	struct rows r;
	int k, n, rows, cols;

	sprintf(t, "xl/worksheets/sheet%d.xml", i + 1);
	part(t);
	xw("<worksheet" MAIN);
	if (s->fit)
		xw("<sheetPr><pageSetUpPr fitToPage=\"1\"/></sheetPr>");
	extent(s, &rows, &cols);
	xw("<dimension ref=\"");
	put_area(&(struct area){ 0, 0, rows ? rows - 1 : 0, cols ? cols - 1 : 0 }, 0);
	xwf("\"/><sheetViews><sheetView%s%s", s->nogrid ? " showGridLines=\"0\"" : "",
	    i == now ? " tabSelected=\"1\"" : "");
	ref_name(t, s->top, s->left, 0);
	if (!s->fr && !s->fc && (s->top || s->left))
		xwf(" topLeftCell=\"%s\"", t);
	xwf(" zoomScale=\"%d\" workbookViewId=\"0\">", s->zoom);
	if (s->fr || s->fc) {
		const char *at = s->fr && s->fc ? "bottomRight" : s->fr ? "bottomLeft" : "topRight";

		ref_name(t, s->top < s->fr ? s->fr : s->top, s->left < s->fc ? s->fc : s->left, 0);
		xw("<pane");
		if (s->fc)
			xwf(" xSplit=\"%d\"", s->fc);
		if (s->fr)
			xwf(" ySplit=\"%d\"", s->fr);
		xwf(" topLeftCell=\"%s\" activePane=\"%s\" state=\"frozen\"/><selection pane=\"%s\"",
		    t, at, at);
	} else {
		xw("<selection");
	}
	ref_name(t, s->row, s->col0, 0);
	xwf(" activeCell=\"%s\" sqref=\"%s\"/></sheetView></sheetViews>", t, t);
	xwf("<sheetFormatPr defaultColWidth=\"%s\" defaultRowHeight=\"%s\"/>",
	    short_num(s->width / (double)CHAR), short_num(s->high / 20.0));
	for (k = n = 0; k < s->ncol; k++) {
		const struct col *a = &s->col[k];
		int from = k;

		while (k + 1 < s->ncol && a[1].width == a->width && a[1].style == a->style &&
		       a[1].hidden == a->hidden) {
			a++;
			k++;
		}
		if (a->width == s->width && !a->style && !a->hidden)
			continue;
		if (!n++)
			xw("<cols>");
		xwf("<col min=\"%d\" max=\"%d\" width=\"%s\" customWidth=\"1\"", from + 1, k + 1,
		    short_num(a->width / (double)CHAR));
		if (a->style)
			xwf(" style=\"%d\"", xfnum[a->style]);
		xw(a->hidden ? " hidden=\"1\"/>" : "/>");
	}
	xw(n ? "</cols><sheetData>" : "<sheetData>");
	rows_start(&r, s);
	while (rows_next(&r)) {
		xwf("<row r=\"%d\"", r.row + 1);
		if (r.rat) {
			if (r.rat->style)
				xwf(" s=\"%d\" customFormat=\"1\"", xfnum[r.rat->style]);
			if (r.rat->high != s->high || r.rat->set)
				xwf(" ht=\"%s\"%s", short_num(r.rat->high / 20.0),
				    r.rat->set ? " customHeight=\"1\"" : "");
			if (r.rat->hidden)
				xw(" hidden=\"1\"");
		}
		xw(">");
		for (k = 0; k < s->ncol; k++) {
			struct cell *c = rows_cell(&r, k);

			if (c)
				write_cell(s, c, k);
		}
		xw("</row>");
	}
	xw("</sheetData>");
	if (s->filt.r0 >= 0) {
		xw("<autoFilter ref=\"");
		put_area(&s->filt, 0);
		xw("\">");
		for (k = 0; k < s->ncrit; k++) {
			xwf("<filterColumn colId=\"%d\"><filters><filter", s->crit[k].col - s->filt.c0);
			put_att("val", s->crit[k].is);
			xw("/></filters></filterColumn>");
		}
		xw("</autoFilter>");
	}
	if (s->nmerge) {
		xwf("<mergeCells count=\"%d\">", s->nmerge);
		for (k = 0; k < s->nmerge; k++) {
			xw("<mergeCell ref=\"");
			put_area(&s->merge[k], 0);
			xw("\"/>");
		}
		xw("</mergeCells>");
	}
	if (s->print_grid || s->print_heads)
		xwf("<printOptions%s%s/>", s->print_heads ? " headings=\"1\"" : "",
		    s->print_grid ? " gridLines=\"1\"" : "");
	xw("<pageMargins left=\"0.5\" right=\"0.5\" top=\"0.5\" bottom=\"0.5\" header=\"0.3\" "
	   "footer=\"0.3\"/>");
	xwf("<pageSetup paperSize=\"%d\"%s orientation=\"%s\"/>", s->a4 ? 9 : 1,
	    s->fit ? " fitToHeight=\"0\"" : "", s->landscape ? "landscape" : "portrait");
	if (s->charts)
		xw("<drawing r:id=\"rId1\"/>");
	xw("</worksheet>");
}

static void write_rels(const char *name, const char *type, const char *to, int from, int n)
{
	int i;

	part(name);
	xw("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
	for (i = 0; i < n; i++) {
		xwf("<Relationship Id=\"rId%d\" Type=\"" RELS "%s\" Target=\"", i + 1, type);
		xwf(to, from + i);
		xw("\"/>");
	}
	xw("</Relationships>");
}

#define DRAW	"http://schemas.openxmlformats.org/drawingml/2006/"

static void write_drawing(const struct sheet *s, int num)
{
	const struct chart *c;
	char t[60];
	int n = 0;

	sprintf(t, "xl/drawings/drawing%d.xml", num);
	part(t);
	xw("<xdr:wsDr xmlns:xdr=\"" DRAW "spreadsheetDrawing\" xmlns:a=\"" DRAW "main\">");
	for (c = s->charts; c; c = c->next) {
		n++;
		xwf("<xdr:oneCellAnchor><xdr:from><xdr:col>%d</xdr:col><xdr:colOff>%d</xdr:colOff>"
		    "<xdr:row>%d</xdr:row><xdr:rowOff>%d</xdr:rowOff></xdr:from>"
		    "<xdr:ext cx=\"%d\" cy=\"%d\"/>", c->col, c->dx * EMU, c->row, c->dy * EMU,
		    c->w * EMU, c->h * EMU);
		xwf("<xdr:graphicFrame macro=\"\"><xdr:nvGraphicFramePr><xdr:cNvPr id=\"%d\" "
		    "name=\"Chart %d\"/><xdr:cNvGraphicFramePr/></xdr:nvGraphicFramePr><xdr:xfrm>"
		    "<a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/></xdr:xfrm><a:graphic>", n + 1, n);
		xwf("<a:graphicData uri=\"" DRAW "chart\"><c:chart xmlns:c=\"" DRAW "chart\" "
		    "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
		    "r:id=\"rId%d\"/></a:graphicData></a:graphic></xdr:graphicFrame><xdr:clientData/>"
		    "</xdr:oneCellAnchor>", n);
	}
	xw("</xdr:wsDr>");
}

static void write_f(const char *what, const char *kind, int sheet, const struct area *a)
{
	xwf("<c:%s><c:%s><c:f>", what, kind);
	sheet_area(sheet, a);
	xwf("</c:f></c:%s></c:%s>", kind, what);
}

static void write_chart(const struct chart *c, int num)
{
	static const char *const el[] = { "barChart", "barChart", "lineChart", "areaChart",
		"pieChart", "scatterChart" };
	char t[60];
	struct area v, n, names;
	int i, k = chart_series(c), side = chart_names(c, &names), xy = c->kind == CH_XY, j;
	int bars = c->kind == CH_COLUMN || c->kind == CH_BAR, solid = bars || c->kind == CH_AREA;

	sprintf(t, "xl/charts/chart%d.xml", num);
	part(t);
	xw("<c:chartSpace xmlns:c=\"" DRAW "chart\" xmlns:a=\"" DRAW "main\" "
	   "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><c:chart>");
	if (c->title) {
		xw("<c:title><c:tx><c:rich><a:bodyPr/><a:p><a:r><a:rPr lang=\"en-US\" sz=\"1300\"/><a:t>");
		xw_text(c->title, -1);
		xw("</a:t></a:r></a:p></c:rich></c:tx><c:overlay val=\"0\"/></c:title>");
	}
	xwf("<c:autoTitleDeleted val=\"%d\"/><c:plotArea><c:layout/><c:%s>", !c->title, el[c->kind]);
	if (bars)
		xwf("<c:barDir val=\"%s\"/>", c->kind == CH_BAR ? "bar" : "col");
	if (bars || c->kind == CH_LINE || c->kind == CH_AREA)
		xwf("<c:grouping val=\"%s\"/>", c->stacked ? "stacked" : bars ? "clustered" : "standard");
	if (xy)
		xw("<c:scatterStyle val=\"lineMarker\"/>");
	xwf("<c:varyColors val=\"%d\"/>", c->kind == CH_PIE);
	for (i = 0; i < k; i++) {
		chart_one(c, i, &v, &n);
		xwf("<c:ser><c:idx val=\"%d\"/><c:order val=\"%d\"/>", i, i);
		if (n.r0 >= 0)
			write_f("tx", "strRef", c->data_sheet, &n);
		if (solid)
			xwf("<c:spPr><a:solidFill><a:srgbClr val=\"%06X\"/></a:solidFill></c:spPr>",
			    chart_colour(i));
		else if (c->kind != CH_PIE)
			xwf("<c:spPr><a:ln w=\"25400\"><a:solidFill><a:srgbClr val=\"%06X\"/></a:solidFill>"
			    "</a:ln></c:spPr>", chart_colour(i));
		if (c->kind == CH_LINE)
			xw("<c:marker><c:symbol val=\"none\"/></c:marker>");
		if (c->kind == CH_PIE)
			for (j = 0; j < (v.r1 - v.r0 + 1) * (v.c1 - v.c0 + 1) && j < 100; j++)
				xwf("<c:dPt><c:idx val=\"%d\"/><c:spPr><a:solidFill><a:srgbClr val=\"%06X\"/>"
				    "</a:solidFill></c:spPr></c:dPt>", j, chart_colour(j));
		if (side)
			write_f(xy ? "xVal" : "cat", xy ? "numRef" : "strRef", c->data_sheet, &names);
		write_f(xy ? "yVal" : "val", "numRef", c->data_sheet, &v);
		if (xy)
			xw("<c:smooth val=\"0\"/>");
		xw("</c:ser>");
	}
	if (bars)
		xwf("<c:gapWidth val=\"100\"/>%s", c->stacked ? "<c:overlap val=\"100\"/>" : "");
	if (c->kind == CH_LINE)
		xw("<c:marker val=\"1\"/>");
	if (c->kind != CH_PIE)
		xw("<c:axId val=\"1\"/><c:axId val=\"2\"/>");
	xwf("</c:%s>", el[c->kind]);
	if (c->kind != CH_PIE) {
		const char *x = xy ? "valAx" : "catAx";

		xwf("<c:%s><c:axId val=\"1\"/><c:scaling><c:orientation val=\"minMax\"/></c:scaling>"
		    "<c:delete val=\"0\"/><c:axPos val=\"%s\"/><c:numFmt formatCode=\"General\" "
		    "sourceLinked=\"1\"/><c:tickLblPos val=\"low\"/><c:crossAx val=\"2\"/></c:%s>",
		    x, c->kind == CH_BAR ? "l" : "b", x);
		xwf("<c:valAx><c:axId val=\"2\"/><c:scaling><c:orientation val=\"minMax\"/></c:scaling>"
		    "<c:delete val=\"0\"/><c:axPos val=\"%s\"/><c:majorGridlines/><c:numFmt "
		    "formatCode=\"General\" sourceLinked=\"1\"/><c:tickLblPos val=\"nextTo\"/>"
		    "<c:crossAx val=\"1\"/></c:valAx>", c->kind == CH_BAR ? "b" : "l");
	}
	xw("</c:plotArea>");
	if (c->legend)
		xw("<c:legend><c:legendPos val=\"r\"/><c:overlay val=\"0\"/></c:legend>");
	xw("<c:plotVisOnly val=\"1\"/></c:chart></c:chartSpace>");
}

static void write_names(void)
{
	int i, any = 0;

	for (i = 0; i < nnames; i++) {
		const struct code *c = names[i].code;
		struct buf b = { 0 };

		if (!c || c->t[0] == T_ERR)
			continue;
		if (!any++)
			xw("<definedNames>");
		xw("<definedName");
		put_att("name", names[i].name);
		if (names[i].sheet >= 0)
			xwf(" localSheetId=\"%d\"", sheet_index(names[i].sheet));
		xw(">");
		code_write(c, P_XLSX, sheets[0]->id, 0, 0, &b);
		xw_text(b.s, b.n);
		xw("</definedName>");
		buf_free(&b);
	}
	for (i = 0; i < nsheets; i++) {
		if (sheets[i]->print.r0 >= 0) {
			if (!any++)
				xw("<definedNames>");
			xwf("<definedName name=\"_xlnm.Print_Area\" localSheetId=\"%d\">", i);
			sheet_area(sheets[i]->id, &sheets[i]->print);
			xw("</definedName>");
		}
		if (sheets[i]->filt.r0 >= 0) {
			if (!any++)
				xw("<definedNames>");
			xwf("<definedName name=\"_xlnm._FilterDatabase\" localSheetId=\"%d\" hidden=\"1\">", i);
			sheet_area(sheets[i]->id, &sheets[i]->filt);
			xw("</definedName>");
		}
	}
	if (any)
		xw("</definedNames>");
}

static void type_of(const char *name, int n, const char *type)
{
	xw("<Override PartName=\"/xl/");
	xwf(name, n);
	xwf("\" ContentType=\"application/vnd.openxmlformats-officedocument.%s+xml\"/>", type);
}

int xlsx_write(const char *path)
{
	uchar *used = xalloc(nxfs + 1);
	struct chart *c;
	int i, k, j, ndraw = 0, nchart = 0;
	char t[60];

	if (!zout_start(path)) {
		free(used);
		return 0;
	}
	for (i = 0; i < nsheets; i++) {
		const struct sheet *s = sheets[i];

		for (k = 0; k < s->ncol; k++) {
			used[s->col[k].style] = 1;
			for (j = 0; j < s->col[k].n; j++)
				used[s->col[k].c[j].style] = 1;
		}
		for (k = 0; k < s->nrat; k++)
			used[s->rat[k].style] = 1;
		ndraw += s->charts != NULL;
		for (c = s->charts; c; c = c->next)
			nchart++;
	}
	part("[Content_Types].xml");
	xw("<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
	   "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package."
	   "relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>");
	type_of("workbook.xml", 0, "spreadsheetml.sheet.main");
	type_of("styles.xml", 0, "spreadsheetml.styles");
	type_of("sharedStrings.xml", 0, "spreadsheetml.sharedStrings");
	for (i = 1; i <= nsheets; i++)
		type_of("worksheets/sheet%d.xml", i, "spreadsheetml.worksheet");
	for (i = 1; i <= ndraw; i++)
		type_of("drawings/drawing%d.xml", i, "drawing");
	for (i = 1; i <= nchart; i++)
		type_of("charts/chart%d.xml", i, "drawingml.chart");
	xw("</Types>");
	write_rels("_rels/.rels", "officeDocument", "xl/workbook.xml", 0, 1);
	part("xl/_rels/workbook.xml.rels");
	xw("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
	for (i = 1; i <= nsheets; i++)
		xwf("<Relationship Id=\"rId%d\" Type=\"" RELS "worksheet\" "
		    "Target=\"worksheets/sheet%d.xml\"/>", i, i);
	xwf("<Relationship Id=\"rId%d\" Type=\"" RELS "styles\" Target=\"styles.xml\"/>", i);
	xwf("<Relationship Id=\"rId%d\" Type=\"" RELS "sharedStrings\" Target=\"sharedStrings.xml\"/>"
	    "</Relationships>", i + 1);
	part("xl/workbook.xml");
	xwf("<workbook" MAIN "<workbookPr/><bookViews><workbookView activeTab=\"%d\"/></bookViews><sheets>",
	    now);
	for (i = 0; i < nsheets; i++) {
		xw("<sheet");
		put_att("name", sheets[i]->name);
		xwf(" sheetId=\"%d\"%s r:id=\"rId%d\"/>", i + 1, sheets[i]->hidden ? " state=\"hidden\"" : "",
		    i + 1);
	}
	xw("</sheets>");
	write_names();
	xw("</workbook>");
	write_styles(used);
	free(used);
	for (i = ndraw = nchart = 0; i < nsheets; i++) {
		int n = 0;

		write_sheet(i);
		if (!sheets[i]->charts)
			continue;
		ndraw++;
		sprintf(t, "xl/worksheets/_rels/sheet%d.xml.rels", i + 1);
		write_rels(t, "drawing", "../drawings/drawing%d.xml", ndraw, 1);
		write_drawing(sheets[i], ndraw);
		for (c = sheets[i]->charts; c; c = c->next)
			write_chart(c, nchart + ++n);
		sprintf(t, "xl/drawings/_rels/drawing%d.xml.rels", ndraw);
		write_rels(t, "chart", "../charts/chart%d.xml", nchart + 1, n);
		nchart += n;
	}
	part("xl/sharedStrings.xml");
	xw("<sst" MAIN);
	for (i = 0; i < nout; i++) {
		xw("<si>");
		put_words(out[i]->s, out[i]->n);
		xw("</si>");
		out[i]->num = 0;
	}
	xw("</sst>");
	free(out);
	out = NULL;
	nout = outcap = 0;
	free(xfnum);
	xfnum = NULL;
	xw_flush();
	return zout_end();
}
