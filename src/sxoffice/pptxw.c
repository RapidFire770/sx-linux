/*
 * pptxw.c - writing PowerPoint's presentations (.pptx).
 *
 * Each master gets a theme and five layouts of its own: the first says how
 * the slide with the title looks, the others are only there so that new
 * slides can be made of them in PowerPoint. What stands in a title or a text
 * says only what the master doesn't say already; all other text says all.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#define _GNU_SOURCE		/* strchrnul */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "deck.h"
#include "import.h"

#define NS	" xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"" \
		" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"" \
		" xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\""
#define REL	"http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
#define EMU(t)	((long)(t) * 635)

/* ---------- parts, and what each of them points at ---------- */

static struct target {
	char *type, *to;
	int outside;
} *to;
static int nto, cto;

static void part(const char *name)
{
	xw_flush();
	zout_file(name, 1);
	xw("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n");
}

/* its number in the part that is written */
static int target(const char *type, const char *name, int outside)
{
	int i;

	for (i = 0; i < nto; i++)
		if (!strcmp(to[i].to, name) && !strcmp(to[i].type, type))
			return i + 1;
	GROW(to, nto, cto);
	to[nto].type = xstrdup(type);
	to[nto].to = xstrdup(name);
	to[nto].outside = outside;
	return ++nto;
}

/* after the part they belong to */
static void write_targets(const char *name)
{
	int i;

	if (nto) {
		part(name);
		xw("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
		for (i = 0; i < nto; i++) {
			xwf("<Relationship Id=\"rId%d\" Type=\"%s%s\" Target=\"", i + 1, REL, to[i].type);
			xw_text(to[i].to, -1);
			xw(to[i].outside ? "\" TargetMode=\"External\"/>" : "\"/>");
			free(to[i].type);
			free(to[i].to);
		}
		xw("</Relationships>");
	}
	nto = 0;
}

static struct pict **pics;
static int npics, cpics;

static int picture(struct pict *p)
{
	char t[40];
	int i;

	for (i = 0; i < npics && pics[i] != p; i++)
		;
	if (i == npics) {
		GROW(pics, npics, cpics);
		pics[npics++] = p;
	}
	snprintf(t, sizeof(t), "../media/image%d.%s", p->id, p->type);
	return target("image", t, 0);
}

/* what is clicked; name is hlinkClick in most places */
static void click(int link)
{
	static const char *const jump[4][2] = { { "#next", "nextslide" }, { "#previous", "previousslide" },
						{ "#first", "firstslide" }, { "#last", "lastslide" } };
	const char *u;
	char t[40];
	int i;

	if (!link)
		return;
	u = links[link];
	if (*u != '#') {
		xwf("<a:hlinkClick r:id=\"rId%d\"/>", target("hyperlink", u, 1));
		return;
	}
	for (i = 0; i < 4; i++)
		if (!strcmp(u, jump[i][0]))
			break;
	if (i < 4 || !strcmp(u, "#end")) {
		xwf("<a:hlinkClick r:id=\"\" action=\"ppaction://hlinkshowjump?jump=%s\"/>",
		    i < 4 ? jump[i][1] : "endshow");
		return;
	}
	i = link_slide(u);
	if (i < 0)
		return;
	snprintf(t, sizeof(t), "slide%d.xml", i + 1);
	xwf("<a:hlinkClick r:id=\"rId%d\" action=\"ppaction://hlinksldjump\"/>", target("slide", t, 0));
}

/* ---------- colours and grounds ---------- */

static void colour(int rgb, int clear)
{
	if (clear)
		xwf("<a:srgbClr val=\"%06X\"><a:alpha val=\"%d\"/></a:srgbClr>", rgb, (100 - clear) * 1000);
	else
		xwf("<a:srgbClr val=\"%06X\"/>", rgb);
}

static void solid(int rgb, int clear)
{
	xw("<a:solidFill>");
	colour(rgb, clear);
	xw("</a:solidFill>");
}

static void ground(const struct fill *f)
{
	switch (f->kind) {
	case FL_PLAIN:
		solid(f->a, f->clear);
		return;
	case FL_BLEND:
		xw("<a:gradFill rotWithShape=\"1\"><a:gsLst><a:gs pos=\"0\">");
		colour(f->a, f->clear);
		xw("</a:gs><a:gs pos=\"100000\">");
		colour(f->b, f->clear);
		xw("</a:gs></a:gsLst>");
		if (f->round)
			xw("<a:path path=\"circle\"><a:fillToRect l=\"50000\" t=\"50000\" r=\"50000\" "
			   "b=\"50000\"/></a:path>");
		else
			xwf("<a:lin ang=\"%d\" scaled=\"0\"/>", (f->angle % 360 + 360) % 360 * 60000);
		xw("</a:gradFill>");
		return;
	case FL_PICT:
		if (f->pict) {
			xwf("<a:blipFill rotWithShape=\"1\"><a:blip r:embed=\"rId%d\"", picture(f->pict));
			if (f->clear)
				xwf("><a:alphaModFix amt=\"%d\"/></a:blip>", (100 - f->clear) * 1000);
			else
				xw("/>");
			xw("<a:stretch><a:fillRect/></a:stretch></a:blipFill>");
			return;
		}
	}
	xw("<a:noFill/>");
}

static void edge(const char *name, int rgb, int wide, int dash, const uchar *arrow)
{
	if (rgb == NO_COLOUR) {
		xwf("<%s><a:noFill/></%s>", name, name);
		return;
	}
	xwf("<%s w=\"%ld\">", name, wide > 0 ? EMU(wide) : 3175L);
	solid(rgb, 0);
	if (dash)
		xwf("<a:prstDash val=\"%s\"/>", dash == 1 ? "sysDot" : "dash");
	if (arrow && arrow[0])
		xw("<a:headEnd type=\"triangle\"/>");
	if (arrow && arrow[1])
		xw("<a:tailEnd type=\"triangle\"/>");
	xwf("</%s>", name);
}

/* ---------- text ---------- */

/* what it says of the letters; h: what holds already, or NULL */
static void look(const char *name, const struct look *l, const struct look *h)
{
	int i;

	xwf("<%s", name);
	if (!strcmp(name, "a:rPr"))
		xw(" lang=\"en-US\"");
	if (!h || l->size != h->size)
		xwf(" sz=\"%d\"", l->size * 50);
	if (!h || l->bold != h->bold)
		xwf(" b=\"%d\"", l->bold);
	if (!h || l->italic != h->italic)
		xwf(" i=\"%d\"", l->italic);
	if (h ? l->under != h->under : l->under)
		xwf(" u=\"%s\"", l->under ? "sng" : "none");
	if (h ? l->strike != h->strike : l->strike)
		xwf(" strike=\"%s\"", l->strike ? "sngStrike" : "noStrike");
	if (h ? l->script != h->script : l->script)
		xwf(" baseline=\"%d\"", l->script == 1 ? 30000 : l->script == 2 ? -25000 : 0);
	if (h ? l->space != h->space : l->space)
		xwf(" spc=\"%d\"", l->space * 5);
	xw(">");
	if (l->colour != NO_COLOUR && (!h || l->colour != h->colour))
		solid(l->colour, 0);
	if (l->back != NO_COLOUR) {
		xw("<a:highlight>");
		colour(l->back, 0);
		xw("</a:highlight>");
	}
	if (!h || l->font != h->font)
		for (i = 0; i < 2; i++) {
			xw(i ? "<a:cs typeface=\"" : "<a:latin typeface=\"");
			xw_text(fonts[l->font].name, -1);
			xw("\"/>");
		}
	click(l->link);
	xwf("</%s>", name);
}

static void space(const char *name, int twips)
{
	xwf("<a:%s><a:spcPts val=\"%d\"/></a:%s>", name, twips * 5, name);
}

/* l: it is one of a list of levels, and these are its letters */
static void par(const char *name, const struct par *p, const struct par *h, const struct look *l)
{
	static const char *const align[] = { "l", "ctr", "r", "just" };
	static const char *const bullet[] = { "\342\200\242", "\342\227\246", "\342\226\252",
		"\342\200\223", "\342\234\223", "\342\236\224" };
	static const char *const number[] = { "arabicPeriod", "arabicParenR", "alphaLcPeriod",
		"alphaLcParenR", "alphaUcPeriod", "alphaUcParenR", "romanLcPeriod", "romanLcParenR",
		"romanUcPeriod", "romanUcParenR" };
	static const char *const tab[] = { "l", "ctr", "r", "dec" };
	int i;

	xwf("<%s", name);
	if (!h || p->left != h->left)
		xwf(" marL=\"%ld\"", EMU(p->left));
	if (h ? p->right != h->right : p->right)
		xwf(" marR=\"%ld\"", EMU(p->right));
	if (!l && p->level)
		xwf(" lvl=\"%d\"", p->level > 8 ? 8 : p->level);
	if (!h || p->first != h->first)
		xwf(" indent=\"%ld\"", EMU(p->first));
	if (!h || p->align != h->align)
		xwf(" algn=\"%s\"", align[p->align & 3]);
	xw(">");
	if (!h || p->line != h->line) {
		if (p->line >= 0)
			xwf("<a:lnSpc><a:spcPct val=\"%d\"/></a:lnSpc>", (p->line ? p->line : 100) * 1000);
		else
			space("lnSpc", -p->line);
	}
	if (!h || p->before != h->before)
		space("spcBef", p->before);
	if (!h || p->after != h->after)
		space("spcAft", p->after);
	if (!h || p->list != h->list || (p->list && (p->fmt != h->fmt || p->start != h->start))) {
		if (p->list == N_BULLET) {
			xwf("<a:buFont typeface=\"Arial\"/><a:buChar char=\"%s\"/>", bullet[p->fmt < 6 ? p->fmt : 0]);
		} else if (p->list == N_NUMBER) {
			xwf("<a:buFont typeface=\"+mj-lt\"/><a:buAutoNum type=\"%s\"", number[p->fmt < 10 ? p->fmt : 0]);
			if (p->start > 1)
				xwf(" startAt=\"%d\"", p->start);
			xw("/>");
		} else {
			xw("<a:buNone/>");
		}
	}
	if (p->ntab) {
		xw("<a:tabLst>");
		for (i = 0; i < p->ntab; i++)
			xwf("<a:tab pos=\"%ld\" algn=\"%s\"/>", EMU(p->tab[i]), tab[p->tabkind[i] & 3]);
		xw("</a:tabLst>");
	}
	if (l)
		look("a:defRPr", l, NULL);
	xwf("</%s>", name);
}

static void letters(const struct para *q, int from, int n, const struct look *l, const struct look *h)
{
	int i, k;

	for (i = from; i < from + n; i = k) {
		if (q->s[i] == BREAK) {
			xw("<a:br>");
			look("a:rPr", l, h);
			xw("</a:br>");
			k = i + 1;
			continue;
		}
		if (q->s[i] == OBJ) {
			const struct obj *o = &objs[l->obj];

			k = i + 1;
			if (!l->obj || o->kind == O_PICT)
				continue;
			if (o->kind == O_PAGES) {
				xw("<a:r>");
				look("a:rPr", l, h);
				xwf("<a:t>%d</a:t></a:r>", deck.n);
				continue;
			}
			xwf("<a:fld id=\"{%s-1111-4111-8111-111111111111}\" type=\"%s\">",
			    o->kind == O_PAGE ? "10000001" : "10000002", o->kind == O_PAGE ? "slidenum" :
			    "datetime1");
			look("a:rPr", l, h);
			xw("<a:t>");
			if (o->kind == O_PAGE)
				xw("\342\200\271#\342\200\272");
			else if (o->text)
				xw_text(o->text, -1);
			xw("</a:t></a:fld>");
			continue;
		}
		for (k = i; k < from + n && q->s[k] != BREAK && q->s[k] != OBJ; k++)
			;
		xw("<a:r>");
		look("a:rPr", l, h);
		xw("<a:t>");
		xw_u16(q->s + i, k - i);
		xw("</a:t></a:r>");
	}
}

/* h: the holder it is in, or NULL */
static void paras(const struct story *t, const struct holder *h, int title)
{
	int i, k, at;

	for (i = 0; i < t->n; i++) {
		const struct para *q = t->p[i];
		struct par p = pars[q->par];
		const struct level_look *v = h ? &h->v[title ? 0 : p.level < 4 ? p.level : 4] : NULL;
		struct par usual;

		if (v) {
			usual = v->p;
			if (p.level > 4)
				usual.left += (p.level - 4) * 540;
		}
		xw("<a:p>");
		par("a:pPr", &p, v ? &usual : NULL, NULL);
		for (k = at = 0; k < q->nr; at += q->r[k++].n)
			letters(q, at, q->r[k].n, &looks[q->r[k].look], v ? &v->l : NULL);
		if (q->nr) {
			struct look l = looks[q->r[q->nr - 1].look];

			l.link = 0;
			look("a:endParaRPr", &l, v ? &v->l : NULL);
		}
		xw("</a:p>");
	}
	if (!t->n)
		xw("<a:p><a:endParaRPr lang=\"en-US\"/></a:p>");
}

/* ---------- shapes ---------- */

static int ids;				/* the last one in this part */

static void frame(const char *name, const struct shape *s, int turn, int fliph, int flipv)
{
	xwf("<%s", name);
	if (turn)
		xwf(" rot=\"%d\"", turn * 60000);
	if (fliph)
		xw(" flipH=\"1\"");
	if (flipv)
		xw(" flipV=\"1\"");
	xwf("><a:off x=\"%ld\" y=\"%ld\"/><a:ext cx=\"%ld\" cy=\"%ld\"/></%s>", EMU(s->x), EMU(s->y),
	    EMU(s->w > 0 ? s->w : 0), EMU(s->h > 0 ? s->h : 0), name);
}

static struct outline o;

/* the outline point by point; mirror: upside down. Pieces that aren't closed
 * have no ground */
static void own_outline(const struct shape *s, int mirror)
{
	int w = s->w > 0 ? s->w : 1, h = s->h > 0 ? s->h : 1, i, k, open;
	struct shape plain = *s;

	plain.fliph = 0;
	plain.flipv = mirror;
	geo_outline(&plain, w, h, &o);
	xw("<a:custGeom><a:avLst/><a:gdLst/><a:ahLst/><a:cxnLst/><a:rect l=\"0\" t=\"0\" r=\"r\" "
	   "b=\"b\"/><a:pathLst>");
	for (open = 0; open < 2; open++) {
		for (i = k = 0; i < o.pieces; i++)
			k += (!o.closed[i]) == open;
		if (!k)
			continue;
		xwf("<a:path w=\"%d\" h=\"%d\"%s>", w, h, open ? " fill=\"none\"" : "");
		for (i = 0; i < o.pieces; i++) {
			if ((!o.closed[i]) != open)
				continue;
			for (k = o.from[i]; k < o.from[i + 1]; k++) {
				const char *n = k == o.from[i] ? "moveTo" : "lnTo";

				xwf("<a:%s><a:pt x=\"%d\" y=\"%d\"/></a:%s>", n, o.x[k], o.y[k], n);
			}
			if (!open)
				xw("<a:close/>");
		}
		xw("</a:path>");
	}
	xw("</a:pathLst></a:custGeom>");
}

static void outline(const struct shape *s, int mirror)
{
	const char *n = geo_names[s->geo].ooxml;

	if (s->geo == G_FREE || !n || (mirror && s->geo != G_RECT)) {
		own_outline(s, mirror);
		return;
	}
	xwf("<a:prstGeom prst=\"%s\"><a:avLst>", n);
	if (geo_usual(s->geo) && s->adj != geo_usual(s->geo)) {
		if (s->geo >= G_RIGHT && s->geo <= G_BOTH)
			xwf("<a:gd name=\"adj1\" fmla=\"val 50000\"/><a:gd name=\"adj2\" fmla=\"val %d\"/>", s->adj);
		else if (s->geo == G_HEXAGON)
			xwf("<a:gd name=\"adj\" fmla=\"val %d\"/><a:gd name=\"vf\" fmla=\"val 115470\"/>", s->adj);
		else
			xwf("<a:gd name=\"adj\" fmla=\"val %d\"/>", s->adj);
	}
	xw("</a:avLst></a:prstGeom>");
}

static void body(const struct shape *s)
{
	static const char *const middle[] = { "t", "ctr", "b" };

	xwf("<a:bodyPr wrap=\"%s\" lIns=\"%ld\" tIns=\"%ld\" rIns=\"%ld\" bIns=\"%ld\" anchor=\"%s\">",
	    s->nowrap ? "none" : "square", EMU(s->in[0]), EMU(s->in[1]), EMU(s->in[2]), EMU(s->in[3]),
	    middle[s->valign % 3]);
	if (s->shrink && s->scale > 0 && s->scale < 100)
		xwf("<a:normAutofit fontScale=\"%d\"/>", s->scale * 1000);
	else
		xw(s->shrink ? "<a:normAutofit/>" : s->grow ? "<a:spAutoFit/>" : "<a:noAutofit/>");
	xw("</a:bodyPr><a:lstStyle/>");
}

static void who(const char *kind, const struct shape *s, const char *usual)
{
	xwf("<p:nv%sPr><p:cNvPr id=\"%d\" name=\"", kind, ++ids);
	if (s->name && *s->name)
		xw_text(s->name, -1);
	else
		xwf("%s %d", usual, ids);
	xw("\">");
	click(s->link);
	xw("</p:cNvPr>");
}

static void table(const struct shape *s)
{
	static const char *const middle[] = { "t", "ctr", "b" }, *const side[] = { "a:lnL", "a:lnR",
		"a:lnT", "a:lnB" };
	const struct grid *g = s->grid;
	int r, c, i, k;

	who("GraphicFrame", s, "Table");
	xw("<p:cNvGraphicFramePr><a:graphicFrameLocks noGrp=\"1\"/></p:cNvGraphicFramePr><p:nvPr/>"
	   "</p:nvGraphicFramePr>");
	frame("p:xfrm", s, 0, 0, 0);
	xw("<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/table\">"
	   "<a:tbl><a:tblPr/><a:tblGrid>");
	for (c = 0; c < g->cols; c++)
		xwf("<a:gridCol w=\"%ld\"/>", EMU(g->width[c]));
	xw("</a:tblGrid>");
	for (r = 0; r < g->rows; r++) {
		xwf("<a:tr h=\"%ld\">", EMU(g->height[r]));
		for (c = 0; c < g->cols; c++) {
			const struct gcell *q = &GCELL(g, r, c), *own = q;
			int across = 0, down = 0;

			/* one that is covered says by what */
			for (i = r; !q->cs && i >= 0 && own == q; i--)
				for (k = c; k >= 0; k--) {
					const struct gcell *e = &GCELL(g, i, k);

					if (e->cs && i + e->rs > r && k + e->cs > c) {
						own = e;
						across = k < c;
						down = i < r;
						break;
					}
				}
			xw("<a:tc");
			if (q->cs > 1 || (down && !across && own->cs > 1))
				xwf(" gridSpan=\"%d\"", own->cs);
			if (q->cs && q->rs > 1)
				xwf(" rowSpan=\"%d\"", q->rs);
			else if (across && !down && own->rs > 1)
				xwf(" rowSpan=\"%d\"", own->rs);
			if (across)
				xw(" hMerge=\"1\"");
			if (down)
				xw(" vMerge=\"1\"");
			xw("><a:txBody><a:bodyPr/><a:lstStyle/>");
			if (q->cs)
				paras(&q->t, NULL, 0);
			else
				xw("<a:p><a:endParaRPr lang=\"en-US\"/></a:p>");
			xwf("</a:txBody><a:tcPr anchor=\"%s\">", middle[own->valign % 3]);
			for (i = 0; i < 4; i++)
				edge(side[i], i < 2 && g->rows_only ? NO_COLOUR : g->line, 15, 0, NULL);
			if (own->back == NO_COLOUR)
				xw("<a:noFill/>");
			else
				solid(own->back, 0);
			xw("</a:tcPr></a:tc>");
		}
		xw("</a:tr>");
	}
	xw("</a:tbl></a:graphicData></a:graphic>");
}

/* l: the slide it is on; NULL: it is a master's */
static void write_one(const struct shape *s, const struct slide *l, int *bodies)
{
	const struct holder *h = l ? holder_of(l, s) : NULL;
	int mirror = 0;

	if (s->kind == SH_TABLE && s->grid) {
		xw("<p:graphicFrame>");
		table(s);
		xw("</p:graphicFrame>");
		return;
	}
	if (s->kind == SH_LINE) {
		xw("<p:cxnSp>");
		who("CxnSp", s, "Line");
		xw("<p:cNvCxnSpPr/><p:nvPr/></p:nvCxnSpPr><p:spPr>");
		frame("a:xfrm", s, 0, s->fliph, s->flipv);
		xw("<a:prstGeom prst=\"line\"><a:avLst/></a:prstGeom>");
		edge("a:ln", s->line, s->wide, s->dash, s->arrow);
		xw("</p:spPr></p:cxnSp>");
		return;
	}
	if (s->kind == SH_PICT && s->pict) {
		xw("<p:pic>");
		who("Pic", s, "Picture");
		xwf("<p:cNvPicPr><a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr><p:nvPr/></p:nvPicPr>"
		    "<p:blipFill><a:blip r:embed=\"rId%d\"/>", picture(s->pict));
		if (s->cut[0] || s->cut[1] || s->cut[2] || s->cut[3])
			xwf("<a:srcRect l=\"%d\" t=\"%d\" r=\"%d\" b=\"%d\"/>", s->cut[0] * 100,
			    s->cut[1] * 100, s->cut[2] * 100, s->cut[3] * 100);
		xw("<a:stretch><a:fillRect/></a:stretch></p:blipFill><p:spPr>");
		frame("a:xfrm", s, s->turn, s->fliph, s->flipv);
		xw("<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom>");
		if (s->fill.kind != FL_NONE)
			ground(&s->fill);
		edge("a:ln", s->line, s->wide, s->dash, NULL);
		xw("</p:spPr></p:pic>");
		return;
	}
	xw("<p:sp>");
	who("Sp", s, h ? s->role == R_BODY ? "Text" : s->role == R_SUB ? "Subtitle" : "Title" : "Shape");
	xwf("<p:cNvSpPr%s>%s</p:cNvSpPr><p:nvPr>", !h && s->geo == G_RECT && s->fill.kind == FL_NONE &&
	    s->line == NO_COLOUR ? " txBox=\"1\"" : "", h ? "<a:spLocks noGrp=\"1\"/>" : "");
	if (h && s->role == R_TITLE) {
		xwf("<p:ph type=\"%s\"/>", h == &deck.m[l->master]->big ? "ctrTitle" : "title");
	} else if (h && s->role == R_SUB) {
		xwf("<p:ph type=\"subTitle\" idx=\"%d\"/>", ++*bodies);
	} else if (h) {
		if (++*bodies > 2)
			xwf("<p:ph type=\"body\" idx=\"%d\"/>", *bodies + 10);
		else
			xwf("<p:ph idx=\"%d\"/>", *bodies);
	}
	xw("</p:nvPr></p:nvSpPr><p:spPr>");
	/* the letters would be upside down with it */
	mirror = s->flipv && s->t.n;
	frame("a:xfrm", s, s->turn, s->fliph, s->flipv && !mirror);
	outline(s, mirror);
	ground(&s->fill);
	edge("a:ln", s->line, s->wide, s->dash, s->arrow);
	xw("</p:spPr>");
	if (s->t.n || h) {
		xw("<p:txBody>");
		body(s);
		paras(&s->t, h, s->role == R_TITLE);
		xw("</p:txBody>");
	}
	xw("</p:sp>");
}

static void write_shapes(struct shape **s, int n, const struct slide *l)
{
	int k, i, group = 0, bodies = 0;

	for (k = 0; k < n; k++) {
		if (s[k]->group != group && group)
			xw("</p:grpSp>");
		if (s[k]->group != group && s[k]->group) {
			struct shape all = { 0 };
			int x0 = 1 << 30, y0 = x0, x1 = -x0, y1 = -x0, b[4];

			for (i = k; i < n && s[i]->group == s[k]->group; i++) {
				shape_box(s[i], &b[0], &b[1], &b[2], &b[3]);
				x0 = b[0] < x0 ? b[0] : x0;
				y0 = b[1] < y0 ? b[1] : y0;
				x1 = b[2] > x1 ? b[2] : x1;
				y1 = b[3] > y1 ? b[3] : y1;
			}
			all.x = x0;
			all.y = y0;
			all.w = x1 - x0;
			all.h = y1 - y0;
			xw("<p:grpSp>");
			who("GrpSp", &all, "Group");
			xwf("<p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr><a:xfrm><a:off x=\"%ld\" "
			    "y=\"%ld\"/><a:ext cx=\"%ld\" cy=\"%ld\"/><a:chOff x=\"%ld\" y=\"%ld\"/>"
			    "<a:chExt cx=\"%ld\" cy=\"%ld\"/></a:xfrm></p:grpSpPr>", EMU(all.x), EMU(all.y),
			    EMU(all.w), EMU(all.h), EMU(all.x), EMU(all.y), EMU(all.w), EMU(all.h));
		}
		group = s[k]->group;
		write_one(s[k], l, &bodies);
	}
	if (group)
		xw("</p:grpSp>");
}

static void tree(const struct fill *back, const char *name)
{
	xw("<p:cSld");
	if (name) {
		xw(" name=\"");
		xw_text(name, -1);
		xw("\"");
	}
	xw(">");
	if (back) {
		xw("<p:bg><p:bgPr>");
		if (back->kind == FL_NONE)
			solid(0xFFFFFF, 0);
		else
			ground(back);
		xw("<a:effectLst/></p:bgPr></p:bg>");
	}
	xw("<p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
	   "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/>"
	   "<a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>");
	ids = 1;
}

/* ---------- masters, layouts, themes ---------- */

/* a place for a title or a text; levels: they are said here too */
static void holder(const char *type, int idx, const struct holder *h, const int *at, int levels)
{
	static const char *const middle[] = { "t", "ctr", "b" };
	const char *what = strstr(type, "itle") ? "title" : "text";
	struct shape s = { 0 };
	char t[20];
	int v;

	s.x = at ? at[0] : h->x;
	s.y = at ? at[1] : h->y;
	s.w = at ? at[2] : h->w;
	s.h = at ? at[3] : h->h;
	who("Sp", &s, strstr(type, "itle") ? "Title" : "Text");
	xw("<p:cNvSpPr><a:spLocks noGrp=\"1\"/></p:cNvSpPr><p:nvPr><p:ph");
	if (*type)
		xwf(" type=\"%s\"", type);
	if (idx)
		xwf(" idx=\"%d\"", idx);
	xw("/></p:nvPr></p:nvSpPr><p:spPr>");
	frame("a:xfrm", &s, 0, 0, 0);
	xwf("<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr><p:txBody><a:bodyPr lIns=\"91440\" "
	    "tIns=\"45720\" rIns=\"91440\" bIns=\"45720\" anchor=\"%s\"><a:normAutofit/></a:bodyPr>",
	    middle[h->valign % 3]);
	xw("<a:lstStyle>");
	for (v = 0; v < levels; v++) {
		snprintf(t, sizeof(t), "a:lvl%dpPr", v + 1);
		par(t, &h->v[v].p, NULL, &h->v[v].l);
	}
	xwf("</a:lstStyle><a:p><a:r><a:rPr lang=\"en-US\"/><a:t>Click to edit the %s</a:t></a:r></a:p>"
	    "</p:txBody>", what);
}

static void hold(const char *type, int idx, const struct holder *h, const int *at, int levels)
{
	xw("<p:sp>");
	holder(type, idx, h, at, levels);
	xw("</p:sp>");
}

static void write_layout(int m, int k)
{
	static const char *const type[NLAYOUT] = { "title", "obj", "twoObj", "titleOnly", "blank" };
	const struct master *q = deck.m[m];
	char t[60];
	int i, at[4];

	snprintf(t, sizeof(t), "ppt/slideLayouts/slideLayout%d.xml", m * NLAYOUT + k + 1);
	part(t);
	xwf("<p:sldLayout" NS " type=\"%s\" preserve=\"1\">", type[k]);
	tree(NULL, layout_names[k]);
	if (k == LY_TITLE) {
		hold("ctrTitle", 0, &q->big, NULL, 1);
		hold("subTitle", 1, &q->sub, NULL, 5);
	} else if (k != LY_BLANK) {
		hold("title", 0, &q->title, NULL, 0);
		for (i = 1; i <= (k == LY_TEXT ? 1 : k == LY_TWO ? 2 : 0); i++) {
			layout_place(k, q, i, at);
			hold("", i, &q->body, at, 0);
		}
	}
	xw("</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>");
	snprintf(t, sizeof(t), "../slideMasters/slideMaster%d.xml", m + 1);
	target("slideMaster", t, 0);
	snprintf(t, sizeof(t), "ppt/slideLayouts/_rels/slideLayout%d.xml.rels", m * NLAYOUT + k + 1);
	write_targets(t);
}

static void map_of(int text)
{
	int light = (text >> 16 & 255) * 3 + (text >> 8 & 255) * 6 + (text & 255) > 1400;

	xwf("<p:clrMap bg1=\"%s\" tx1=\"%s\" bg2=\"%s\" tx2=\"%s\" accent1=\"accent1\" "
	    "accent2=\"accent2\" accent3=\"accent3\" accent4=\"accent4\" accent5=\"accent5\" "
	    "accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>", light ? "dk1" : "lt1",
	    light ? "lt1" : "dk1", light ? "dk2" : "lt2", light ? "lt2" : "dk2");
}

static void write_master(int m)
{
	const struct master *q = deck.m[m];
	struct look l = q->body.v[0].l;
	struct par p = { 0 };
	char t[60];
	int i, v;

	snprintf(t, sizeof(t), "ppt/slideMasters/slideMaster%d.xml", m + 1);
	part(t);
	/* the first ones, for the numbers below */
	for (i = 0; i < NLAYOUT; i++) {
		snprintf(t, sizeof(t), "../slideLayouts/slideLayout%d.xml", m * NLAYOUT + i + 1);
		target("slideLayout", t, 0);
	}
	xw("<p:sldMaster" NS ">");
	tree(&q->back, NULL);
	write_shapes(q->s, q->n, NULL);
	hold("title", 0, &q->title, NULL, 0);
	hold("body", 1, &q->body, NULL, 0);
	xw("</p:spTree></p:cSld>");
	map_of(q->text);
	xwf("<p:sldLayoutIdLst>");
	for (i = 0; i < NLAYOUT; i++)
		xwf("<p:sldLayoutId id=\"%u\" r:id=\"rId%d\"/>", 2147483649u + m * (NLAYOUT + 1) + i, i + 1);
	xw("</p:sldLayoutIdLst><p:txStyles><p:titleStyle>");
	par("a:lvl1pPr", &q->title.v[0].p, NULL, &q->title.v[0].l);
	xw("</p:titleStyle><p:bodyStyle>");
	for (v = 0; v < 9; v++) {
		struct par w = q->body.v[v < 4 ? v : 4].p;

		if (v > 4)
			w.left += (v - 4) * 540;
		snprintf(t, sizeof(t), "a:lvl%dpPr", v + 1);
		par(t, &w, NULL, &q->body.v[v < 4 ? v : 4].l);
	}
	xw("</p:bodyStyle><p:otherStyle>");
	l.size = 36;
	l.bold = l.italic = l.under = l.strike = 0;
	l.colour = q->text;
	p.line = 100;
	par("a:lvl1pPr", &p, NULL, &l);
	xw("</p:otherStyle></p:txStyles></p:sldMaster>");
	snprintf(t, sizeof(t), "../theme/theme%d.xml", m + 1);
	target("theme", t, 0);
	snprintf(t, sizeof(t), "ppt/slideMasters/_rels/slideMaster%d.xml.rels", m + 1);
	write_targets(t);
}

static void write_theme(int n, const struct master *q)
{
	char t[60];
	int i;

	snprintf(t, sizeof(t), "ppt/theme/theme%d.xml", n);
	part(t);
	xw("<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"");
	xw_text(q->name ? q->name : "Default", -1);
	xw("\"><a:themeElements><a:clrScheme name=\"Slides\"><a:dk1><a:srgbClr val=\"000000\"/></a:dk1>"
	   "<a:lt1><a:srgbClr val=\"FFFFFF\"/></a:lt1><a:dk2><a:srgbClr val=\"000080\"/></a:dk2>"
	   "<a:lt2><a:srgbClr val=\"C0C0C0\"/></a:lt2>");
	for (i = 0; i < 6; i++)
		xwf("<a:accent%d><a:srgbClr val=\"%06X\"/></a:accent%d>", i + 1, q->accent[i] & 0xFFFFFF, i + 1);
	xw("<a:hlink><a:srgbClr val=\"0000FF\"/></a:hlink><a:folHlink><a:srgbClr val=\"800080\"/>"
	   "</a:folHlink></a:clrScheme><a:fontScheme name=\"Slides\"><a:majorFont><a:latin typeface=\"");
	xw_text(fonts[q->title.v[0].l.font].name, -1);
	xw("\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:majorFont><a:minorFont><a:latin typeface=\"");
	xw_text(fonts[q->body.v[0].l.font].name, -1);
	xw("\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:minorFont></a:fontScheme>"
	   "<a:fmtScheme name=\"Slides\"><a:fillStyleLst>");
	for (i = 0; i < 3; i++)
		xw("<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>");
	xw("</a:fillStyleLst><a:lnStyleLst>");
	for (i = 0; i < 3; i++)
		xwf("<a:ln w=\"%d\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln>",
		    6350 * (i + 1));
	xw("</a:lnStyleLst><a:effectStyleLst>");
	for (i = 0; i < 3; i++)
		xw("<a:effectStyle><a:effectLst/></a:effectStyle>");
	xw("</a:effectStyleLst><a:bgFillStyleLst>");
	for (i = 0; i < 3; i++)
		xw("<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>");
	xw("</a:bgFillStyleLst></a:fmtScheme></a:themeElements></a:theme>");
}

/* ---------- notes ---------- */

static int has_notes(void)
{
	int i, n = 0;

	for (i = 0; i < deck.n; i++)
		n += deck.s[i]->notes != NULL;
	return n;
}

static void notes_holder(const char *type, int idx, int y, int h)
{
	xwf("<p:nvPr><p:ph type=\"%s\" idx=\"%d\"/></p:nvPr></p:nvSpPr><p:spPr><a:xfrm><a:off x=\"685800\" "
	    "y=\"%d\"/><a:ext cx=\"5486400\" cy=\"%d\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/>"
	    "</a:prstGeom></p:spPr>", type, idx, y, h);
}

static void notes_shapes(const char *t)
{
	const char *e;

	xw("<p:sp><p:nvSpPr><p:cNvPr id=\"2\" name=\"Slide\"/><p:cNvSpPr><a:spLocks noGrp=\"1\" noRot=\"1\" "
	   "noChangeAspect=\"1\"/></p:cNvSpPr>");
	notes_holder("sldImg", 2, 685800, 3429000);
	xw("</p:sp><p:sp><p:nvSpPr><p:cNvPr id=\"3\" name=\"Notes\"/><p:cNvSpPr><a:spLocks noGrp=\"1\"/>"
	   "</p:cNvSpPr>");
	notes_holder("body", 1, 4343400, 4114800);
	xw("<p:txBody><a:bodyPr/><a:lstStyle/>");
	for (; t; t = *e ? e + 1 : NULL) {
		e = strchrnul(t, '\n');
		xw("<a:p>");
		if (e > t) {
			xw("<a:r><a:rPr lang=\"en-US\"/><a:t>");
			xw_text(t, (int)(e - t));
			xw("</a:t></a:r>");
		}
		xw("</a:p>");
	}
	xw("</p:txBody></p:sp></p:spTree></p:cSld>");
}

static void write_notes_master(void)
{
	struct fill white = { FL_PLAIN, 0, 0, 0xFFFFFF, 0, NULL, 0 };
	char t[40];

	part("ppt/notesMasters/notesMaster1.xml");
	xw("<p:notesMaster" NS ">");
	tree(&white, NULL);
	notes_shapes("Notes");
	map_of(0);
	xw("</p:notesMaster>");
	snprintf(t, sizeof(t), "../theme/theme%d.xml", deck.nm + 1);
	target("theme", t, 0);
	write_targets("ppt/notesMasters/_rels/notesMaster1.xml.rels");
	write_theme(deck.nm + 1, deck.m[0]);
}

static void write_notes(int i)
{
	char t[60];

	snprintf(t, sizeof(t), "ppt/notesSlides/notesSlide%d.xml", i + 1);
	part(t);
	xw("<p:notes" NS ">");
	tree(NULL, NULL);
	notes_shapes(deck.s[i]->notes);
	xw("<p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:notes>");
	target("notesMaster", "../notesMasters/notesMaster1.xml", 0);
	snprintf(t, sizeof(t), "../slides/slide%d.xml", i + 1);
	target("slide", t, 0);
	snprintf(t, sizeof(t), "ppt/notesSlides/_rels/notesSlide%d.xml.rels", i + 1);
	write_targets(t);
}

/* ---------- slides ---------- */

static void write_slide(int i)
{
	const struct slide *s = deck.s[i];
	char t[60];

	snprintf(t, sizeof(t), "ppt/slides/slide%d.xml", i + 1);
	part(t);
	xw("<p:sld" NS);
	if (s->bare)
		xw(" showMasterSp=\"0\"");
	if (s->hidden)
		xw(" show=\"0\"");
	xw(">");
	tree(s->back.kind == FL_AS_MASTER ? NULL : &s->back, s->name);
	write_shapes(s->s, s->n, s);
	xw("</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>");
	snprintf(t, sizeof(t), "../slideLayouts/slideLayout%d.xml", s->master * NLAYOUT + layout_of(s) + 1);
	target("slideLayout", t, 0);
	if (s->notes) {
		snprintf(t, sizeof(t), "../notesSlides/notesSlide%d.xml", i + 1);
		target("notesSlide", t, 0);
	}
	snprintf(t, sizeof(t), "ppt/slides/_rels/slide%d.xml.rels", i + 1);
	write_targets(t);
	if (s->notes)
		write_notes(i);
}

static void write_main(int notes)
{
	char t[60];
	int i;

	part("ppt/presentation.xml");
	xw("<p:presentation" NS " saveSubsetFonts=\"1\"><p:sldMasterIdLst>");
	for (i = 0; i < deck.nm; i++) {
		snprintf(t, sizeof(t), "slideMasters/slideMaster%d.xml", i + 1);
		xwf("<p:sldMasterId id=\"%u\" r:id=\"rId%d\"/>", 2147483648u + i * (NLAYOUT + 1),
		    target("slideMaster", t, 0));
	}
	xw("</p:sldMasterIdLst>");
	if (notes)
		xwf("<p:notesMasterIdLst><p:notesMasterId r:id=\"rId%d\"/></p:notesMasterIdLst>",
		    target("notesMaster", "notesMasters/notesMaster1.xml", 0));
	if (deck.n)
		xw("<p:sldIdLst>");
	for (i = 0; i < deck.n; i++) {
		snprintf(t, sizeof(t), "slides/slide%d.xml", i + 1);
		xwf("<p:sldId id=\"%d\" r:id=\"rId%d\"/>", 256 + i, target("slide", t, 0));
	}
	if (deck.n)
		xw("</p:sldIdLst>");
	xwf("<p:sldSz cx=\"%ld\" cy=\"%ld\"/><p:notesSz cx=\"6858000\" cy=\"9144000\"/></p:presentation>",
	    EMU(deck.w), EMU(deck.h));
	target("theme", "theme/theme1.xml", 0);
	write_targets("ppt/_rels/presentation.xml.rels");
}

static void type_of(const char *name, int n, const char *type)
{
	xwf("<Override PartName=\"/ppt/%s%d.xml\" ContentType=\"application/vnd.openxmlformats-"
	    "officedocument.%s+xml\"/>", name, n, type);
}

static void write_types(int notes)
{
	int i, k;

	part("[Content_Types].xml");
	xw("<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
	   "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package."
	   "relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>");
	for (i = 0; i < npics; i++) {
		const char *t = pics[i]->type;

		for (k = 0; k < i && strcmp(pics[k]->type, t); k++)
			;
		if (k == i)
			xwf("<Default Extension=\"%s\" ContentType=\"image/%s\"/>", t, !strcmp(t, "jpg") ? "jpeg" :
			    !strcmp(t, "svg") ? "svg+xml" : !strcmp(t, "emf") || !strcmp(t, "wmf") ? "x-wmf" : t);
	}
	xw("<Override PartName=\"/ppt/presentation.xml\" ContentType=\"application/vnd.openxmlformats-"
	   "officedocument.presentationml.presentation.main+xml\"/>");
	for (i = 0; i < deck.nm; i++) {
		type_of("slideMasters/slideMaster", i + 1, "presentationml.slideMaster");
		for (k = 0; k < NLAYOUT; k++)
			type_of("slideLayouts/slideLayout", i * NLAYOUT + k + 1, "presentationml.slideLayout");
	}
	for (i = 0; i < deck.nm + !!notes; i++)
		type_of("theme/theme", i + 1, "theme");
	if (notes)
		type_of("notesMasters/notesMaster", 1, "presentationml.notesMaster");
	for (i = 0; i < deck.n; i++) {
		type_of("slides/slide", i + 1, "presentationml.slide");
		if (deck.s[i]->notes)
			type_of("notesSlides/notesSlide", i + 1, "presentationml.notesSlide");
	}
	xw("</Types>");
}

int pptx_write(const char *path)
{
	int i, k, notes = has_notes();

	if (!zout_start(path))
		return 0;
	npages = deck.n;
	npics = nto = 0;
	for (i = 0; i < deck.nm; i++) {
		write_master(i);
		for (k = 0; k < NLAYOUT; k++)
			write_layout(i, k);
		write_theme(i + 1, deck.m[i]);
	}
	if (notes)
		write_notes_master();
	for (i = 0; i < deck.n; i++)
		write_slide(i);
	write_main(notes);
	target("officeDocument", "ppt/presentation.xml", 0);
	write_targets("_rels/.rels");
	write_types(notes);
	for (i = 0; i < npics; i++) {
		char t[40];

		xw_flush();
		snprintf(t, sizeof(t), "ppt/media/image%d.%s", pics[i]->id, pics[i]->type);
		zout_file(t, 0);
		zout_put(pics[i]->d, pics[i]->n);
	}
	free(pics);
	free(to);
	pics = NULL;
	to = NULL;
	npics = cpics = cto = 0;
	xw_flush();
	return zout_end();
}
