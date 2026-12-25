/*
 * odt.c - reading and writing LibreOffice's text documents (.odt).
 *
 * Such a file is a zip with styles.xml (the named styles, the page, header
 * and footer) and content.xml (the text). Most of what a paragraph or a word
 * looks like is in "automatic" styles, one for each combination there is,
 * which stand before the text: they go into roughs too, marked own.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "odf.h"

/* ---------- reading ---------- */

static char *master;			/* the first page's */
/* which page style the first paragraph asks for */
static void find_master(void)
{
	struct xml *x = xml_open(odf_zip, "content.xml");
	struct name { struct name *next; char *a, *b; } *all = NULL, *q;
	int k, text = 0;
	const char *v;

	while (x && !master && (k = xml_next(x)) != XML_END) {
		if (k != XML_OPEN)
			continue;
		if (IS(x, "style:style") && (v = att(x, "style:master-page-name")) && *v) {
			q = xalloc(sizeof(*q));
			q->b = xstrdup(v);
			q->a = xstrdup(att(x, "style:name") ? att(x, "style:name") : "");
			q->next = all;
			all = q;
		} else if (IS(x, "office:text")) {
			text = 1;
		} else if (text && (IS(x, "text:p") || IS(x, "text:h") ||
				    IS(x, "table:table"))) {
			v = att(x, IS(x, "table:table") ? "table:style-name" : "text:style-name");
			for (q = all; q && !is(v, q->a); q = q->next)
				;
			master = xstrdup(q ? q->b : "Standard");
		}
	}
	while ((q = all)) {
		all = q->next;
		free(q->a);
		free(q->b);
		free(q);
	}
	xml_close(x);
	if (!master)
		master = xstrdup("Standard");
}

static void read_page(const char *layout)
{
	struct rough *g = rough_find('g', layout, 2);
	const short *t;

	if (!g || g->p.tab[0] < 1000 || g->p.tab[1] < 1000)
		return;
	t = g->p.tab;
	page.w = t[0];
	page.h = t[1];
	page.left = t[2];
	page.right = t[3];
	page.top = page.head = t[4];
	page.bottom = page.foot = t[5];
}

/* the header and the footer of the page style that is used */
static void read_master(struct xml *x)
{
	char *next = NULL, *layout = NULL;
	int d = 1, k;
	const char *v;

	while (d > 0 && (k = xml_next(x)) != XML_END) {
		if (k == XML_CLOSE)
			d--;
		if (k != XML_OPEN)
			continue;
		if (!IS(x, "style:master-page")) {
			xml_skip(x);
			continue;
		}
		if (!is(master, att(x, "style:name"))) {
			xml_skip(x);
			continue;
		}
		v = att(x, "style:next-style-name");
		if (v && !is(v, att(x, "style:name")))
			next = xstrdup(v);
		if ((v = att(x, "style:page-layout-name"))) {
			struct rough *g;

			free(layout);
			layout = xstrdup(v);
			read_page(v);
			g = rough_find('g', layout, 2);
			if (g) {
				page.top += g->p.tab[6];
				page.bottom += g->p.tab[7];
			}
		}
		if (next) {		/* another one for the pages after it */
			page.titlepage = 1;
			free(master);
			master = next;
			next = NULL;
			xml_skip(x);
			continue;
		}
		d++;
		while (d > 1 && (k = xml_next(x)) != XML_END) {
			if (k == XML_CLOSE)
				d--;
			if (k != XML_OPEN)
				continue;
			v = att(x, "style:display");
			if ((IS(x, "style:header") || IS(x, "style:footer")) &&
			    !is(v, "false")) {
				at = (struct place){ IS(x, "style:header") ? HEADER : FOOTER,
						     0, 0, 0, 0 };
				odf_blocks(x);
				at = (struct place){ BODY, 0, 0, 0, 0 };
			} else {
				if (IS(x, "style:header-first") || IS(x, "style:footer-first"))
					page.titlepage = 1;
				else if (IS(x, "style:header-left") && !is(v, "false"))
					lose("other headers on left pages");
				xml_skip(x);
			}
		}
	}
	free(layout);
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
		if (IS(x, "style:font-face")) {
			odf_font(x);
		} else if (IS(x, "office:styles")) {
			odf_styles(x, 0);
		} else if (IS(x, "office:automatic-styles")) {
			odf_styles(x, 1);
		} else if (IS(x, "office:master-styles")) {
			read_master(x);
		} else if (IS(x, "office:text")) {
			odf_blocks(x);
		} else if (IS(x, "office:scripts") || IS(x, "office:meta") ||
			   IS(x, "office:settings")) {
			xml_skip(x);
		}
	}
	xml_close(x);
}

/* does this setting have that value? */
static int setting(const char *s, size_t n, const char *name, const char *value)
{
	const char *t = memmem(s, n, name, strlen(name));
	size_t left = t ? n - (t - s) : 0;

	return t && memmem(t, left < 60 ? left : 60, value, strlen(value));
}

int odt_read(const char *path)
{
	struct rough *r;
	char *s;
	size_t n;

	if (!odf_begin(path))
		return 0;
	doc_new();
	at = (struct place){ BODY, 0, 0, 0, 0 };
	s = (char *)zip_all(odf_zip, "settings.xml", &n);
	if (s) {
		odf_tabs_from_text = setting(s, n, "\"TabsRelativeToIndent\"", ">false");
		page.addgap = !setting(s, n, "\"AddParaTableSpacing\"", ">false");
		free(s);
	}
	find_master();
	read_file("styles.xml");
	/* content.xml has automatic styles of the same names */
	for (r = roughs; r; r = r->next)
		if (r->own == 1)
			r->own = 3;
	read_file("content.xml");
	notes_put();
	if (!story[HEADER].n)		/* for when there will be one */
		page.head = page.top < 720 ? page.top : 720;
	if (!story[FOOTER].n)
		page.foot = page.bottom < 720 ? page.bottom : 720;
	/* the styles that are always there look like this document's, too */
	for (r = roughs; r; r = r->next)
		if (r->kind == 'p' && !r->own && !r->done &&
		    ((style_find(r->shown ? r->shown : r->name) >= 0 &&
		      style_find(r->shown ? r->shown : r->name) < NSTYLES) ||
		     is(r->name, "Standard") || is(r->name, "Quotations")))
			rough_style(r);
	doc_ready();
	odf_end();
	free(master);
	master = NULL;
	return 1;
}

/* ---------- writing ---------- */

static const char *style_shown(int i)
{
	return i == S_NORMAL ? "Default Paragraph Style" : i == S_QUOTE ? "Quotations" :
		i == S_CODE ? "Preformatted Text" : styles[i].name;
}

static void write_named(int i)
{
	const struct style *s = &styles[i], *n = &styles[S_NORMAL];

	xwf("<style:style style:name=\"%s\"", odf_style_name(i));
	xw(" style:display-name=\"");
	xw_text(style_shown(i), -1);
	xw("\" style:family=\"paragraph\"");
	if (i)
		xw(" style:parent-style-name=\"Standard\"");
	if (s->next != i)
		xwf(" style:next-style-name=\"%s\"", odf_style_name(s->next));
	if (s->head)
		xwf(" style:default-outline-level=\"%d\"", s->head);
	xw(" style:class=\"text\">");
	odf_par(&s->p, i ? par_unlike(&s->p, &n->p) :
		  P_ALIGN | P_BEFORE | P_AFTER | P_LINE | P_LEFT | P_RIGHT | P_FIRST |
		  par_unlike(&s->p, &(struct par){ .line = 100, .back = NO_COLOUR }));
	odf_look(&s->l, i ? look_unlike(&s->l, &n->l) :
		   look_unlike(&s->l, &(struct look){ .font = 0xffff, .colour = NO_COLOUR,
						      .back = NO_COLOUR }));
	xw("</style:style>");
}

static void table_styles(int st)
{
	int i, r, c, w;

	for (i = 0; i < story[st].n; i++) {
		int id = story[st].p[i]->tbl;
		struct table *t;

		if (!id || !odf_new(4, id, 0))
			continue;
		t = tables[id];
		for (w = c = 0; c < t->cols; c++)
			w += t->width[c];
		xwf("<style:style style:name=\"Tb%d\" style:family=\"table\">"
		    "<style:table-properties table:align=\"%s\"", id,
		    t->align == 1 ? "center" : t->align == 2 ? "right" : "left");
		odf_len("style:width", w);
		odf_len("fo:margin-left", t->align ? 0 : t->left);
		xw(" table:border-model=\"collapsing\"/></style:style>");
		for (c = 0; c < t->cols; c++) {
			xwf("<style:style style:name=\"Tb%d.%d\" style:family="
			    "\"table-column\"><style:table-column-properties", id, c);
			odf_len("style:column-width", t->width[c]);
			xw("/></style:style>");
		}
		for (r = 0; r < t->rows; r++) {
			if (!t->least[r])
				continue;
			xwf("<style:style style:name=\"Tb%d.r%d\" style:family="
			    "\"table-row\"><style:table-row-properties", id, r);
			odf_len("style:min-row-height", t->least[r]);
			xw("/></style:style>");
		}
		for (r = 0; r < t->rows; r++)
			for (c = 0; c < t->cols; c++) {
				const struct cell *q = &CELL(t, r, c);

				if (!q->cs || !odf_new(id + 10, q->valign, q->back))
					continue;
				xwf("<style:style style:name=\"Tb%d.%d.%x\" style:family="
				    "\"table-cell\"><style:table-cell-properties", id,
				    q->valign, q->back);
				odf_len("fo:padding-left", t->padx);
				odf_len("fo:padding-right", t->padx);
				odf_len("fo:padding-top", t->pady);
				odf_len("fo:padding-bottom", t->pady);
				xwf(" fo:border=\"%s\"", t->border ? "0.5pt solid #000000" :
				    "none");
				if (q->back != NO_COLOUR)
					xwf(" fo:background-color=\"#%06x\"", q->back);
				if (q->valign)
					xwf(" style:vertical-align=\"%s\"",
					    q->valign == 1 ? "middle" : "bottom");
				xw("/></style:style>");
			}
	}
}

static void write_story(int st)
{
	struct story *s = &story[st];
	int i = 0, k, r, c;

	while (i < s->n) {
		int id = s->p[i]->tbl;
		struct table *t;

		for (k = i; k < s->n && !id && !s->p[k]->tbl; k++)
			;
		if (k > i) {
			odf_paras(s, i, k);
			i = k;
			continue;
		}
		t = tables[id];
		xwf("<table:table table:name=\"Table%d\" table:style-name=\"Tb%d\">", id, id);
		for (c = 0; c < t->cols; c++)
			xwf("<table:table-column table:style-name=\"Tb%d.%d\"/>", id, c);
		for (r = 0; r < t->rows; r++) {
			if (t->least[r])
				xwf("<table:table-row table:style-name=\"Tb%d.r%d\">", id, r);
			else
				xw("<table:table-row>");
			for (c = 0; c < t->cols; c++) {
				const struct cell *q = &CELL(t, r, c);

				if (!q->cs) {
					xw("<table:covered-table-cell/>");
					continue;
				}
				xwf("<table:table-cell table:style-name=\"Tb%d.%d.%x\"", id,
				    q->valign, q->back);
				if (q->cs > 1)
					xwf(" table:number-columns-spanned=\"%d\"", q->cs);
				if (q->rs > 1)
					xwf(" table:number-rows-spanned=\"%d\"", q->rs);
				xw(">");
				for (k = i; k < s->n && s->p[k]->tbl == id &&
				     s->p[k]->row == r && s->p[k]->col == c; k++)
					;
				odf_paras(s, i, k);
				i = k;
				xw("</table:table-cell>");
			}
			xw("</table:table-row>");
		}
		xw("</table:table>");
		while (i < s->n && s->p[i]->tbl == id)	/* there are none */
			i++;
	}
}

/* a header's or a footer's room on the page */
static void hf_style(const char *what, int st, int room)
{
	xwf("<style:%s-style>", what);
	if (story[st].n) {
		int gap = room - hf_lay(st, 1) / TWIP;

		xw("<style:header-footer-properties");
		odf_len("fo:min-height", room > 0 ? room : 0);
		odf_len(st == HEADER ? "fo:margin-bottom" : "fo:margin-top",
			gap > 0 ? gap : 0);
		xw(" style:dynamic-spacing=\"true\"/>");
	}
	xwf("</style:%s-style>", what);
}

int odt_write(const char *path)
{
	static const char type[] = "application/vnd.oasis.opendocument.text";
	/* without these LibreOffice lays the text out as its first versions did */
	static const char *const set[] = {
		"-TabsRelativeToIndent", "+AddParaTableSpacingAtStart",
		"+AddParaSpacingToTableCells", "+AddParaLineSpacingToTableCells",
		"-IgnoreFirstLineIndentInNumbering", "-UseFormerLineSpacing",
		"+AddExternalLeading", "-UseFormerObjectPositioning", "-UseFormerTextWrapping",
		"-ConsiderTextWrapOnObjPos", "-UseOldNumbering", "+AlignTabStopPosition",
		"-TabAtLeftIndentForParagraphsInList", "+PropLineSpacingShrinksFirstLine",
		"-DoNotResetParaAttrsForNumFont", "+TabOverflow",
		"-OutlineLevelYieldsNumbering", "-StylesNoDefault",
	};
	struct pict **pics;
	int i, npics;

	if (!zout_start(path))
		return 0;
	zout_file("mimetype", 0);
	zout_put(type, strlen(type));

	odf_part("styles.xml");
	odf_none();
	xw("<office:document-styles" ODF_NAMES);
	odf_fonts();
	xw("<office:styles><style:default-style style:family=\"paragraph\">"
	   "<style:paragraph-properties style:tab-stop-distance=\"0.5in\"/>"
	   "<style:text-properties fo:language=\"en\" fo:country=\"US\"/>"
	   "</style:default-style>");
	for (i = 0; i < nstyles; i++)
		write_named(i);
	xw("</office:styles><office:automatic-styles>"
	   "<style:page-layout style:name=\"pm1\"><style:page-layout-properties");
	odf_len("fo:page-width", page.w);
	odf_len("fo:page-height", page.h);
	odf_len("fo:margin-left", page.left);
	odf_len("fo:margin-right", page.right);
	odf_len("fo:margin-top", story[HEADER].n ? page.head : page.top);
	odf_len("fo:margin-bottom", story[FOOTER].n ? page.foot : page.bottom);
	xwf(" style:print-orientation=\"%s\" style:num-format=\"1\"/>",
	    page.w > page.h ? "landscape" : "portrait");
	hf_style("header", HEADER, page.top - page.head);
	hf_style("footer", FOOTER, page.bottom - page.foot);
	xw("</style:page-layout>");
	odf_text_styles(&story[HEADER]);
	odf_text_styles(&story[FOOTER]);
	odf_lists(&story[HEADER]);
	odf_lists(&story[FOOTER]);
	table_styles(HEADER);
	table_styles(FOOTER);
	xw("</office:automatic-styles><office:master-styles>"
	   "<style:master-page style:name=\"Standard\" style:page-layout-name=\"pm1\">");
	for (i = HEADER; i <= FOOTER; i++) {
		const char *n = i == HEADER ? "header" : "footer";

		if (!story[i].n)
			continue;
		xwf("<style:%s>", n);
		write_story(i);
		xwf("</style:%s>", n);
		if (page.titlepage)
			xwf("<style:%s-first><text:p/></style:%s-first>", n, n);
	}
	xw("</style:master-page></office:master-styles></office:document-styles>");

	odf_part("content.xml");
	odf_none();
	xw("<office:document-content" ODF_NAMES);
	odf_fonts();
	xw("<office:automatic-styles>");
	odf_text_styles(&story[BODY]);
	odf_lists(&story[BODY]);
	table_styles(BODY);
	xw("</office:automatic-styles><office:body><office:text>");
	write_story(BODY);
	xw("</office:text></office:body></office:document-content>");
	odf_none();

	odf_part("settings.xml");
	xw("<office:document-settings xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:"
	   "office:1.0\" xmlns:config=\"urn:oasis:names:tc:opendocument:xmlns:config:1.0\" "
	   "xmlns:ooo=\"http://openoffice.org/2004/office\" office:version=\"1.3\">"
	   "<office:settings><config:config-item-set "
	   "config:name=\"ooo:configuration-settings\">");
	for (i = 0; i < (int)(sizeof(set) / sizeof(set[0])); i++)
		xwf("<config:config-item config:name=\"%s\" config:type=\"boolean\">%s"
		    "</config:config-item>", set[i] + 1, set[i][0] == '+' ? "true" : "false");
	xwf("<config:config-item config:name=\"AddParaTableSpacing\" config:type=\"boolean\">"
	    "%s</config:config-item>", page.addgap ? "true" : "false");
	xw("</config:config-item-set></office:settings></office:document-settings>");

	odf_part("meta.xml");
	xw("<office:document-meta xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:"
	   "office:1.0\" xmlns:meta=\"urn:oasis:names:tc:opendocument:xmlns:meta:1.0\" "
	   "office:version=\"1.3\"><office:meta><meta:generator>SX-Linux Office"
	   "</meta:generator></office:meta></office:document-meta>");

	pics = picts_used(&npics);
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
	   "<manifest:file-entry manifest:full-path=\"settings.xml\" manifest:media-type=\"text/xml\"/>"
	   "<manifest:file-entry manifest:full-path=\"meta.xml\" manifest:media-type=\"text/xml\"/>");
	for (i = 0; i < npics; i++)
		xwf("<manifest:file-entry manifest:full-path=\"Pictures/%d.%s\" "
		    "manifest:media-type=\"%s\"/>", pics[i]->id, pics[i]->type,
		    odf_mime(pics[i]->type));
	free(pics);
	xw("</manifest:manifest>");
	xw_flush();
	return zout_end();
}
