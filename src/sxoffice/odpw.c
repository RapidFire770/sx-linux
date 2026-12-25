/*
 * odpw.c - writing LibreOffice's presentations (.odp).
 *
 * Each shape has a style of its own, gr and its number, which says how it is
 * drawn; what its text looks like is all in the styles of its paragraphs and
 * words (odf.c). Titles and texts say too that they are those of the master.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#define _GNU_SOURCE		/* strchrnul */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "deck.h"
#include "odf.h"

#define LOEXT	" xmlns:loext=\"urn:org:documentfoundation:names:experimental:office:xmlns:loext:1.0\""
#define PM	3.14159265358979323846

/* calls f for all shapes: of the masters, or of the slides */
static void all_shapes(int masters, void (*f)(struct shape *s, int master))
{
	int i, k;

	for (i = 0; masters && i < deck.nm; i++)
		for (k = 0; k < deck.m[i]->n; k++)
			f(deck.m[i]->s[k], i);
	for (i = 0; !masters && i < deck.n; i++)
		for (k = 0; k < deck.s[i]->n; k++)
			f(deck.s[i]->s[k], deck.s[i]->master);
}

/* ---------- pictures ---------- */

static struct pict **pics;
static int npics, cpics;

static void use(struct pict *p)
{
	int i;

	for (i = 0; i < npics && pics[i] != p; i++)
		;
	if (!p || i < npics)
		return;
	GROW(pics, npics, cpics);
	pics[npics++] = p;
}

static void use_text(const struct story *t)
{
	int i, k;

	for (i = 0; i < t->n; i++)
		for (k = 0; k < t->p[i]->nr; k++) {
			int o = looks[t->p[i]->r[k].look].obj;

			if (o && t->p[i]->r[k].n && objs[o].kind == O_PICT)
				use(objs[o].pict);
		}
}

static void use_shape(struct shape *s, int master)
{
	int k;

	(void)master;
	use(s->pict);
	use(s->fill.pict);
	use_text(&s->t);
	for (k = 0; s->grid && k < s->grid->rows * s->grid->cols; k++)
		use_text(&s->grid->cell[k].t);
}

/* ---------- grounds ---------- */

static void ground_def(const struct fill *f, int id)
{
	if (f->kind == FL_BLEND)
		xwf("<draw:gradient draw:name=\"G%d\" draw:style=\"%s\" draw:cx=\"50%%\" "
		    "draw:cy=\"50%%\" draw:start-color=\"#%06x\" draw:end-color=\"#%06x\" "
		    "draw:start-intensity=\"100%%\" draw:end-intensity=\"100%%\" "
		    "draw:angle=\"%ddeg\" draw:border=\"0%%\"/>", id,
		    f->round ? "ellipsoid" : "linear", f->round ? f->b : f->a,
		    f->round ? f->a : f->b, f->round ? 0 : (90 - f->angle + 360) % 360);
	else if (f->kind == FL_PICT && f->pict)
		xwf("<draw:fill-image draw:name=\"F%d\" xlink:href=\"Pictures/%d.%s\" "
		    "xlink:type=\"simple\" xlink:show=\"embed\" xlink:actuate=\"onLoad\"/>",
		    id, f->pict->id, f->pict->type);
}

static void shape_ground(struct shape *s, int master)
{
	(void)master;
	ground_def(&s->fill, s->id);
}

static void ground_use(const struct fill *f, int id)
{
	switch (f->kind) {
	case FL_PLAIN:
		xwf(" draw:fill=\"solid\" draw:fill-color=\"#%06x\"", f->a);
		break;
	case FL_BLEND:
		xwf(" draw:fill=\"gradient\" draw:fill-gradient-name=\"G%d\" "
		    "draw:fill-color=\"#%06x\"", id, f->a);
		break;
	case FL_PICT:
		if (f->pict) {
			xwf(" draw:fill=\"bitmap\" draw:fill-image-name=\"F%d\" "
			    "style:repeat=\"stretch\"", id);
			break;
		}
		/* fall through */
	default:
		xw(" draw:fill=\"none\"");
		return;
	}
	if (f->clear)
		xwf(" draw:opacity=\"%d%%\"", 100 - f->clear);
}

/* ---------- the styles of shapes ---------- */

static const char *const middle[] = { "top", "middle", "bottom" };

/* a title and so on; one in the form of an arrow can only be a shape there */
static const char *holder_name(const struct shape *s)
{
	if (s->kind == SH_BOX && s->geo != G_RECT &&
	    (s->t.n > 1 || (s->t.n && s->t.p[0]->n)))
		return NULL;
	return s->role == R_TITLE ? "title" : s->role == R_SUB ? "subtitle" :
		s->role == R_BODY ? "outline" : NULL;
}

static void cell_styles(const struct shape *s)
{
	const struct grid *g = s->grid;
	int r, c;

	for (c = 0; c < g->cols; c++) {
		xwf("<style:style style:name=\"co%d.%d\" style:family=\"table-column\">"
		    "<style:table-column-properties", s->id, c);
		odf_len("style:column-width", g->width[c]);
		xw(" style:use-optimal-column-width=\"false\"/></style:style>");
	}
	for (r = 0; r < g->rows; r++) {
		xwf("<style:style style:name=\"ro%d.%d\" style:family=\"table-row\">"
		    "<style:table-row-properties", s->id, r);
		odf_len("style:row-height", g->height[r]);
		xw(" style:use-optimal-row-height=\"false\"/></style:style>");
	}
	for (r = 0; r < g->rows * g->cols; r++) {
		const struct gcell *q = &g->cell[r];
		char line[40] = "none";

		if (!q->cs)
			continue;
		if (g->line != NO_COLOUR)
			snprintf(line, sizeof(line), "0.5pt solid #%06x", g->line);
		xwf("<style:style style:name=\"ce%d.%d\" style:family=\"table-cell\">"
		    "<loext:graphic-properties", s->id, r);
		if (q->back != NO_COLOUR)
			xwf(" draw:fill=\"solid\" draw:fill-color=\"#%06x\"", q->back);
		else
			xw(" draw:fill=\"none\"");
		xwf(" draw:textarea-vertical-align=\"%s\"", middle[q->valign % 3]);
		odf_len("fo:padding-left", 144);
		odf_len("fo:padding-right", 144);
		odf_len("fo:padding-top", 72);
		odf_len("fo:padding-bottom", 72);
		xwf("/><style:paragraph-properties fo:border-top=\"%s\" fo:border-bottom=\"%s\"",
		    line, line);
		if (g->rows_only)
			strcpy(line, "none");
		xwf(" fo:border-left=\"%s\" fo:border-right=\"%s\"/></style:style>", line, line);
	}
}

/* each story has a number of its own, for its lists */
static void set_list(const struct shape *s, int cell)
{
	odf_list = s->id * 1000 + cell;
}

static void shape_style(struct shape *s, int master)
{
	const char *h = holder_name(s);
	int k, frame = s->kind == SH_PICT || s->kind == SH_TABLE;

	if (s->kind == SH_TABLE)
		cell_styles(s);
	xwf("<style:style style:name=\"gr%d\" style:family=\"%s\"", s->id,
	    h ? "presentation" : "graphic");
	if (h)
		xwf(" style:parent-style-name=\"M%d-%s%s\"", master + 1, h,
		    s->role == R_BODY ? "1" : "");
	else
		xw(" style:parent-style-name=\"standard\"");
	xw("><style:graphic-properties");
	ground_use(&s->fill, s->id);
	if (s->line == NO_COLOUR) {
		xw(" draw:stroke=\"none\"");
	} else {
		xwf(" draw:stroke=\"%s\" svg:stroke-color=\"#%06x\"", s->dash ? "dash" : "solid",
		    s->line);
		odf_len("svg:stroke-width", s->wide);
		if (s->dash)
			xwf(" draw:stroke-dash=\"%s\"", s->dash == 1 ? "Dots" : "Dashes");
	}
	for (k = 0; k < 2; k++)
		if (s->arrow[k]) {
			const char *e = k ? "end" : "start";

			xwf(" draw:marker-%s=\"Arrow\" draw:marker-%s-center=\"false\"", e, e);
			odf_len(k ? "draw:marker-end-width" : "draw:marker-start-width",
				s->wide * 3 > 144 ? s->wide * 3 : 144);
		}
	if (!frame) {
		static const char *const pad[4] = { "fo:padding-left", "fo:padding-top",
						    "fo:padding-right", "fo:padding-bottom" };

		xwf(" draw:textarea-vertical-align=\"%s\" draw:auto-grow-height=\"%s\" "
		    "draw:auto-grow-width=\"%s\" fo:wrap-option=\"%s\"", middle[s->valign % 3],
		    s->grow ? "true" : "false",
		    s->nowrap && s->geo == G_RECT ? "true" : "false", s->nowrap ? "no-wrap" : "wrap");
		xwf(" draw:fit-to-size=\"%s\"", s->shrink ? "shrink-to-fit" : "false");
		for (k = 0; k < 4; k++)
			odf_len(pad[k], s->in[k]);
	}
	if (s->kind == SH_PICT) {
		const char *mirror = s->fliph && s->flipv ? "horizontal vertical" :
			s->fliph ? "horizontal" : s->flipv ? "vertical" : "none";
		int dx, dy;

		xwf(" style:mirror=\"%s\"", mirror);
		if (s->pict && s->pict->w && (s->cut[0] || s->cut[1] || s->cut[2] || s->cut[3])) {
			static const uchar from[4] = { 1, 2, 3, 0 };

			pict_dots(s->pict, &dx, &dy);
			xw(" fo:clip=\"rect(");
			for (k = 0; k < 4; k++) {
				long long v = (long long)s->cut[from[k]] *
					(k & 1 ? s->pict->w : s->pict->h) * 10 / (k & 1 ? dx : dy);

				xwf("%s%d.%04din", k ? ", " : "", (int)(v / 10000), (int)(v % 10000));
			}
			xw(")\"");
		}
	}
	xw("/></style:style>");
	set_list(s, 0);
	odf_text_styles(&s->t);
	odf_lists(&s->t);
	for (k = 0; s->grid && k < s->grid->rows * s->grid->cols; k++) {
		set_list(s, k + 1);
		odf_text_styles(&s->grid->cell[k].t);
		odf_lists(&s->grid->cell[k].t);
	}
}

/* ---------- shapes ---------- */

static struct outline o;

static void number(double v)
{
	xwf("%.6g", v);
}

/* where it is; one that is turned says how its corner gets there */
static void where(const struct shape *s, int high)
{
	odf_len("svg:width", s->w);
	odf_len("svg:height", high);
	if (s->turn) {
		int x = s->x, y = s->y;

		turn_point(s->turn, s->x + s->w / 2, s->y + s->h / 2, &x, &y);
		xw(" draw:transform=\"rotate (");
		number(-s->turn * PM / 180);
		xw(") translate (");
		number(x / 1440.);
		xw("in ");
		number(y / 1440.);
		xw("in)\"");
	} else {
		odf_len("svg:x", s->x);
		odf_len("svg:y", s->y);
	}
}

static void names(const struct shape *s, const char *layer)
{
	const char *h = holder_name(s);

	if (s->name) {
		xw(" draw:name=\"");
		xw_text(s->name, -1);
		xw("\"");
	}
	xwf(" %s:style-name=\"gr%d\" draw:layer=\"%s\"", h ? "presentation" : "draw", s->id, layer);
}

/* its outline in a square of 21600 x 21600 */
static void geometry(const struct shape *s)
{
	struct shape plain = *s;
	int k, i, l, t, r, b, w = s->w > 0 ? s->w : 1, h = s->h > 0 ? s->h : 1;
	int kind = s->geo == G_OVAL || s->geo == G_RECT;

	plain.fliph = plain.flipv = 0;
	xw("<draw:enhanced-geometry svg:viewBox=\"0 0 21600 21600\"");
	if (s->fliph)
		xw(" draw:mirror-horizontal=\"true\"");
	if (s->flipv)
		xw(" draw:mirror-vertical=\"true\"");
	if (kind)
		xwf(" draw:type=\"%s\"", geo_names[s->geo].odf);
	else if (geo_names[s->geo].ooxml)
		xwf(" draw:type=\"ooxml-%s\"", geo_names[s->geo].ooxml);
	else
		xw(" draw:type=\"non-primitive\"");
	if (geo_usual(s->geo) && s->geo >= G_RIGHT && s->geo <= G_BOTH)
		xwf(" draw:modifiers=\"50000 %d\"", s->adj);
	else if (geo_usual(s->geo))
		xwf(" draw:modifiers=\"%d\"", s->adj);
	geo_room(&plain, w, h, &l, &t, &r, &b);
	xwf(" draw:text-areas=\"%d %d %d %d\"", (int)(21600LL * l / w), (int)(21600LL * t / h),
	    (int)(21600LL * (w - r) / w), (int)(21600LL * (h - b) / h));
	if (s->geo == G_OVAL) {
		xw(" draw:enhanced-path=\"U 10800 10800 10800 10800 0 360 Z N\"/>");
		return;
	}
	geo_outline(&plain, w, h, &o);
	xw(" draw:enhanced-path=\"");
	for (k = 0; k < o.pieces; k++) {
		for (i = o.from[k]; i < o.from[k + 1]; i++)
			xwf("%s%d %d ", i == o.from[k] ? "M " : i == o.from[k] + 1 ? "L " : "",
			    (int)(21600LL * o.x[i] / w), (int)(21600LL * o.y[i] / h));
		if (o.closed[k])
			xw("Z ");
	}
	xw("N\"/>");
}

static void write_table(const struct shape *s)
{
	const struct grid *g = s->grid;
	int r, c;

	xw("<table:table>");
	for (c = 0; c < g->cols; c++)
		xwf("<table:table-column table:style-name=\"co%d.%d\"/>", s->id, c);
	for (r = 0; r < g->rows; r++) {
		xwf("<table:table-row table:style-name=\"ro%d.%d\">", s->id, r);
		for (c = 0; c < g->cols; c++) {
			const struct gcell *q = &GCELL(g, r, c);
			int k = r * g->cols + c;

			if (!q->cs) {
				xw("<table:covered-table-cell/>");
				continue;
			}
			xwf("<table:table-cell table:style-name=\"ce%d.%d\"", s->id, k);
			if (q->cs > 1)
				xwf(" table:number-columns-spanned=\"%d\"", q->cs);
			if (q->rs > 1)
				xwf(" table:number-rows-spanned=\"%d\"", q->rs);
			xw(">");
			set_list(s, k + 1);
			odf_paras(&q->t, 0, q->t.n);
			xw("</table:table-cell>");
		}
		xw("</table:table-row>");
	}
	xw("</table:table>");
}

static int nothing(const struct story *t)
{
	return !t->n || (t->n == 1 && !t->p[0]->n);
}

static void write_one(struct shape *s, const char *layer)
{
	const char *h = holder_name(s);
	int x0, y0, x1, y1, i;

	if (s->link) {
		xw("<draw:a xlink:type=\"simple\" xlink:href=\"");
		xw_text(links[s->link], -1);
		xw("\">");
	}
	set_list(s, 0);
	if (s->kind == SH_BOX && s->geo == G_FREE) {
		geo_outline(s, s->w > 0 ? s->w : 1, s->h > 0 ? s->h : 1, &o);
	}
	if (s->kind == SH_LINE) {
		line_ends(s, &x0, &y0, &x1, &y1);
		xw("<draw:line");
		names(s, layer);
		odf_len("svg:x1", x0);
		odf_len("svg:y1", y0);
		odf_len("svg:x2", x1);
		odf_len("svg:y2", y1);
		xw("><text:p/></draw:line>");
	} else if (s->kind == SH_BOX && s->geo == G_FREE && o.pieces == 1 && !o.closed[0] &&
		   nothing(&s->t)) {	/* only these can have arrows */
		xw("<draw:polyline");
		names(s, layer);
		where(s, s->h);
		xwf(" svg:viewBox=\"0 0 %d %d\" draw:points=\"", s->w > 0 ? s->w : 1, s->h > 0 ? s->h : 1);
		for (i = 0; i < o.n; i++)
			xwf("%s%d,%d", i ? " " : "", o.x[i], o.y[i]);
		xw("\"><text:p/></draw:polyline>");
	} else if (s->kind == SH_BOX && !h && !(s->geo == G_RECT && s->fill.kind == FL_NONE &&
						s->line == NO_COLOUR)) {
		xw("<draw:custom-shape");
		names(s, layer);
		where(s, s->h);
		xw(">");
		odf_paras(&s->t, 0, s->t.n);
		geometry(s);
		xw("</draw:custom-shape>");
	} else {
		xw("<draw:frame");
		names(s, layer);
		where(s, s->h);
		if (h)
			xwf(" presentation:class=\"%s\"", h);
		if (h && nothing(&s->t))
			xw(" presentation:placeholder=\"true\"");
		else if (h)
			xw(" presentation:user-transformed=\"true\"");
		xw(">");
		if (s->kind == SH_PICT && s->pict) {
			xwf("<draw:image xlink:href=\"Pictures/%d.%s\" xlink:type=\"simple\" "
			    "xlink:show=\"embed\" xlink:actuate=\"onLoad\"/>", s->pict->id,
			    s->pict->type);
		} else if (s->kind == SH_TABLE) {
			write_table(s);
		} else if (h && nothing(&s->t)) {
			xw("<draw:text-box/>");
		} else {
			xw("<draw:text-box>");
			odf_paras(&s->t, 0, s->t.n);
			xw("</draw:text-box>");
		}
		xw("</draw:frame>");
	}
	if (s->link)
		xw("</draw:a>");
}

static void write_shapes(struct shape **s, int n, const char *layer)
{
	int k, group = 0;

	for (k = 0; k < n; k++) {
		if (s[k]->group != group && group)
			xw("</draw:g>");
		if (s[k]->group != group && s[k]->group)
			xw("<draw:g>");
		group = s[k]->group;
		write_one(s[k], layer);
	}
	if (group)
		xw("</draw:g>");
}

/* ---------- masters ---------- */

/* how a title, or each level of a text, looks; from the second level on each
 * builds on the one before, but says everything */
static void holder_style(int m, const char *name, const struct holder *h, int levels)
{
	static const char *const bullet[] = { "\342\200\242", "\342\227\246", "\342\226\252",
		"\342\200\223", "\342\234\223", "\342\236\224" };
	int v, i;

	for (v = 0; v < (levels ? 9 : 1); v++) {
		const struct level_look *q = &h->v[v < 4 ? v : 4];
		struct par p = q->p;

		p.left = p.first = 0;		/* the list's levels say it */
		xwf("<style:style style:name=\"M%d-%s", m + 1, name);
		if (levels)
			xwf("%d", v + 1);
		xw("\" style:family=\"presentation\"");
		if (v)
			xwf(" style:parent-style-name=\"M%d-%s%d\"", m + 1, name, v);
		xw(">");
		if (!v) {
			xwf("<style:graphic-properties draw:stroke=\"none\" draw:fill=\"none\" "
			    "draw:textarea-vertical-align=\"%s\" draw:auto-grow-height=\"false\" "
			    "draw:fit-to-size=\"shrink-to-fit\"", middle[h->valign % 3]);
			odf_len("fo:padding-left", 144);
			odf_len("fo:padding-right", 144);
			odf_len("fo:padding-top", 72);
			odf_len("fo:padding-bottom", 72);
			xw(">");
			if (levels) {
				xwf("<text:list-style style:name=\"M%d-%s1\">", m + 1, name);
				for (i = 0; i < 9; i++) {
					struct par w = h->v[i < 4 ? i : 4].p;

					if (i > 4)
						w.left += (i - 4) * 540;
					xwf("<text:list-level-style-bullet text:level=\"%d\" "
					    "text:bullet-char=\"%s\"><style:list-level-properties",
					    i + 1, bullet[w.fmt < 6 ? w.fmt : 0]);
					odf_len("text:space-before", w.left + w.first);
					odf_len("text:min-label-width", -w.first);
					xw("/></text:list-level-style-bullet>");
				}
				xw("</text:list-style>");
			}
			xw("</style:graphic-properties>");
		}
		odf_par(&p, P_ALIGN | P_LEFT | P_RIGHT | P_FIRST | P_BEFORE | P_AFTER | P_LINE);
		odf_look(&q->l, L_ALL & ~(L_BACK | L_LINK | L_OBJ));
		xw("</style:style>");
	}
}

static void master_styles(int i)
{
	const struct master *m = deck.m[i];

	xwf("<style:style style:name=\"M%d-background\" style:family=\"presentation\">"
	    "<style:graphic-properties draw:stroke=\"none\"", i + 1);
	ground_use(&m->back, m->id);
	xwf("/></style:style><style:style style:name=\"M%d-backgroundobjects\" "
	    "style:family=\"presentation\"><style:graphic-properties draw:stroke=\"none\" "
	    "draw:fill=\"none\"/></style:style>", i + 1);
	xwf("<style:style style:name=\"M%d-notes\" style:family=\"presentation\">"
	    "<style:graphic-properties draw:stroke=\"none\" draw:fill=\"none\"/>"
	    "<style:text-properties fo:font-size=\"14pt\"/></style:style>", i + 1);
	holder_style(i, "title", &m->title, 0);
	holder_style(i, "subtitle", &m->sub, 0);
	holder_style(i, "outline", &m->body, 1);
}

static void master_frame(int m, const char *class, const char *style, const struct holder *h)
{
	xwf("<draw:frame presentation:style-name=\"M%d-%s\" draw:layer=\"backgroundobjects\"",
	    m + 1, style);
	odf_len("svg:x", h->x);
	odf_len("svg:y", h->y);
	odf_len("svg:width", h->w);
	odf_len("svg:height", h->h);
	xwf(" presentation:class=\"%s\" presentation:placeholder=\"true\"><draw:text-box/>"
	    "</draw:frame>", class);
}

static void names_of_grounds(int masters)
{
	int i;

	all_shapes(masters, shape_ground);
	for (i = 0; masters && i < deck.nm; i++)
		ground_def(&deck.m[i]->back, deck.m[i]->id);
	for (i = 0; !masters && i < deck.n; i++)
		if (deck.s[i]->back.kind != FL_AS_MASTER)
			ground_def(&deck.s[i]->back, deck.s[i]->id);
}

static void write_styles(void)
{
	int i;

	odf_part("styles.xml");
	odf_none();
	xw("<office:document-styles" LOEXT ODF_NAMES);
	odf_fonts();
	xw("<office:styles>");
	names_of_grounds(1);
	names_of_grounds(0);		/* they may only stand here */
	xw("<draw:marker draw:name=\"Arrow\" svg:viewBox=\"0 0 20 30\" svg:d=\"M10 0l-10 30h20z\"/>"
	   "<draw:stroke-dash draw:name=\"Dots\" draw:style=\"rect\" draw:dots1=\"1\" "
	   "draw:dots1-length=\"100%\" draw:distance=\"100%\"/>"
	   "<draw:stroke-dash draw:name=\"Dashes\" draw:style=\"rect\" draw:dots1=\"1\" "
	   "draw:dots1-length=\"300%\" draw:distance=\"200%\"/>"
	   "<style:default-style style:family=\"graphic\"><style:graphic-properties "
	   "draw:stroke=\"none\" draw:fill=\"none\"/><style:paragraph-properties "
	   "style:tab-stop-distance=\"0.5in\"/><style:text-properties fo:font-size=\"18pt\" "
	   "fo:language=\"en\" fo:country=\"US\"/></style:default-style>"
	   "<style:style style:name=\"standard\" style:family=\"graphic\"/>");
	for (i = 0; i < deck.nm; i++)
		master_styles(i);
	xw("</office:styles><office:automatic-styles>"
	   "<style:page-layout style:name=\"PM1\"><style:page-layout-properties "
	   "fo:margin=\"0in\"");
	odf_len("fo:page-width", deck.w);
	odf_len("fo:page-height", deck.h);
	xwf(" style:print-orientation=\"%s\"/></style:page-layout>",
	    deck.w > deck.h ? "landscape" : "portrait");
	xw("<style:page-layout style:name=\"PM2\"><style:page-layout-properties "
	   "fo:margin=\"0in\" fo:page-width=\"8.5in\" fo:page-height=\"11in\" "
	   "style:print-orientation=\"portrait\"/></style:page-layout>");
	for (i = 0; i < deck.nm; i++) {
		xwf("<style:style style:name=\"Mdp%d\" style:family=\"drawing-page\">"
		    "<style:drawing-page-properties draw:background-size=\"border\"", i + 1);
		ground_use(&deck.m[i]->back, deck.m[i]->id);
		xw("/></style:style>");
	}
	all_shapes(1, shape_style);
	xw("</office:automatic-styles><office:master-styles><draw:layer-set>"
	   "<draw:layer draw:name=\"layout\"/><draw:layer draw:name=\"background\"/>"
	   "<draw:layer draw:name=\"backgroundobjects\"/><draw:layer draw:name=\"controls\"/>"
	   "<draw:layer draw:name=\"measurelines\"/></draw:layer-set>");
	for (i = 0; i < deck.nm; i++) {
		const struct master *m = deck.m[i];

		xwf("<style:master-page style:name=\"M%d\" style:display-name=\"", i + 1);
		xw_text(m->name, -1);
		xwf("\" style:page-layout-name=\"PM1\" draw:style-name=\"Mdp%d\">", i + 1);
		write_shapes(m->s, m->n, "backgroundobjects");
		master_frame(i, "title", "title", &m->title);
		master_frame(i, "outline", "outline1", &m->body);
		xw("<presentation:notes style:page-layout-name=\"PM2\"/></style:master-page>");
	}
	xw("</office:master-styles></office:document-styles>");
}

/* ---------- slides ---------- */

static void write_notes(const struct slide *s, int i)
{
	const char *t = s->notes, *e;

	xwf("<presentation:notes><draw:page-thumbnail draw:layer=\"layout\" "
	    "svg:x=\"1in\" svg:y=\"0.8in\" svg:width=\"6.5in\" svg:height=\"4.5in\" "
	    "draw:page-number=\"%d\" presentation:class=\"page\"/>"
	    "<draw:frame presentation:style-name=\"M%d-notes\" draw:layer=\"layout\" "
	    "svg:x=\"1in\" svg:y=\"5.6in\" svg:width=\"6.5in\" svg:height=\"4.6in\" "
	    "presentation:class=\"notes\"%s><draw:text-box>", i + 1, s->master + 1,
	    t ? "" : " presentation:placeholder=\"true\"");
	for (; t; t = *e ? e + 1 : NULL) {
		e = strchrnul(t, '\n');
		xw("<text:p>");
		xw_text(t, (int)(e - t));
		xw("</text:p>");
	}
	xw("</draw:text-box></draw:frame></presentation:notes>");
}

static void write_content(void)
{
	int i;

	odf_part("content.xml");
	odf_none();
	xw("<office:document-content" LOEXT ODF_NAMES);
	odf_fonts();
	xw("<office:automatic-styles>");
	for (i = 0; i < deck.n; i++) {
		const struct slide *s = deck.s[i];

		xwf("<style:style style:name=\"dp%d\" style:family=\"drawing-page\">"
		    "<style:drawing-page-properties presentation:background-visible=\"true\" "
		    "presentation:background-objects-visible=\"%s\" "
		    "presentation:display-footer=\"false\" presentation:display-page-number="
		    "\"false\" presentation:display-date-time=\"false\"", i + 1,
		    s->bare ? "false" : "true");
		if (s->back.kind != FL_AS_MASTER)
			ground_use(&s->back, s->id);
		if (s->hidden)
			xw(" presentation:visibility=\"hidden\"");
		xw("/></style:style>");
	}
	all_shapes(0, shape_style);
	xw("</office:automatic-styles><office:body><office:presentation>");
	for (i = 0; i < deck.n; i++) {
		const struct slide *s = deck.s[i];

		xw("<draw:page draw:name=\"");
		if (s->name)
			xw_text(s->name, -1);
		else
			xwf("page%d", i + 1);
		xwf("\" draw:style-name=\"dp%d\" draw:master-page-name=\"M%d\">", i + 1, s->master + 1);
		write_shapes(s->s, s->n, "layout");
		write_notes(s, i);
		xw("</draw:page>");
	}
	xw("</office:presentation></office:body></office:document-content>");
	odf_none();
}

int odp_write(const char *path)
{
	static const char type[] = "application/vnd.oasis.opendocument.presentation";
	int i;

	if (!zout_start(path))
		return 0;
	npages = deck.n;
	odf_slides = 1;
	/* a shape has its number in its styles' names; copies may lack one */
	npics = 0;
	all_shapes(1, use_shape);
	all_shapes(0, use_shape);
	for (i = 0; i < deck.nm; i++)
		use(deck.m[i]->back.pict);
	for (i = 0; i < deck.n; i++)
		use(deck.s[i]->back.pict);
	zout_file("mimetype", 0);
	zout_put(type, strlen(type));
	write_styles();
	write_content();
	odf_part("meta.xml");
	xw("<office:document-meta xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:"
	   "office:1.0\" xmlns:meta=\"urn:oasis:names:tc:opendocument:xmlns:meta:1.0\" "
	   "office:version=\"1.3\"><office:meta><meta:generator>SX-Linux Office"
	   "</meta:generator></office:meta></office:document-meta>");
	for (i = 0; i < npics; i++) {
		char t[40];

		xw_flush();
		snprintf(t, sizeof(t), "Pictures/%d.%s", pics[i]->id, pics[i]->type);
		zout_file(t, 0);
		zout_put(pics[i]->d, pics[i]->n);
	}
	odf_part("META-INF/manifest.xml");
	xwf("<manifest:manifest xmlns:manifest=\"urn:oasis:names:tc:opendocument:xmlns:"
	    "manifest:1.0\" manifest:version=\"1.3\"><manifest:file-entry "
	    "manifest:full-path=\"/\" manifest:version=\"1.3\" manifest:media-type=\"%s\"/>",
	    type);
	xw("<manifest:file-entry manifest:full-path=\"styles.xml\" manifest:media-type=\"text/xml\"/>"
	   "<manifest:file-entry manifest:full-path=\"content.xml\" manifest:media-type=\"text/xml\"/>"
	   "<manifest:file-entry manifest:full-path=\"meta.xml\" manifest:media-type=\"text/xml\"/>");
	for (i = 0; i < npics; i++)
		xwf("<manifest:file-entry manifest:full-path=\"Pictures/%d.%s\" "
		    "manifest:media-type=\"%s\"/>", pics[i]->id, pics[i]->type,
		    odf_mime(pics[i]->type));
	xw("</manifest:manifest>");
	free(pics);
	pics = NULL;
	npics = cpics = 0;
	odf_slides = 0;
	xw_flush();
	return zout_end();
}
