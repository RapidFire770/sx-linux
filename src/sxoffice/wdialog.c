/*
 * wdialog.c - the Word Processor's dialogs.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "write.h"
#include "icons.h"

int metric;

/* "0.5", or "1.2 cm", "0.5 in", "12 pt" whatever the setting is */
int length(const char *s)
{
	int sign = 1, v = 0, k = 1000, any = 0;

	while (*s == ' ')
		s++;
	if (*s == '-') {
		sign = -1;
		s++;
	}
	for (; *s >= '0' && *s <= '9' && v < 100000; s++, any = 1)
		v = v * 10 + *s - '0';
	v *= 1000;
	if (*s == '.' || *s == ',')
		for (s++; *s >= '0' && *s <= '9'; s++, any = 1)
			v += (k /= 10) * (*s - '0');
	while (*s == ' ')
		s++;
	if (!any || v > 100000)
		return -9999;
	/* v is in thousandths */
	if (!strcmp(s, "cm") || (!*s && metric))
		return sign * (int)((v * 1440LL + 1270) / 2540);
	if (!strcmp(s, "mm"))
		return sign * (int)((v * 1440LL + 12700) / 25400);
	if (!strcmp(s, "pt"))
		return sign * v / 50;
	if (!*s || !strcmp(s, "in") || !strcmp(s, "\""))
		return sign * (int)((v * 1440LL + 500) / 1000);
	return -9999;
}

const char *length_of(int t)
{
	static char o[4][16];
	static int k;
	int v = abs(t);

	k = (k + 1) & 3;
	v = metric ? (v * 254 + 720) / 1440 : (v * 100 + 720) / 1440;
	snprintf(o[k], sizeof(o[k]), "%s%d.%02d", t < 0 && v ? "-" : "", v / 100, v % 100);
	return o[k];
}

static const char *unit(void)
{
	return metric ? "cm" : "in";
}

static struct ui *asked(struct ui *grid, const char *s, int twips)
{
	struct ui *f, *r;

	ui_label(grid, s);
	r = ui_row(grid);
	ui_gaps(r, 0, 4);
	f = ui_field(r, length_of(twips), 10, NULL);
	ui_width(f, 60);
	ui_label(r, unit());
	return f;
}

/* what is in it; as it was if it can't be read */
static int answer(struct ui *f, int was, int least, int most)
{
	int v = length(ui_text(f));

	if (v == -9999 || !strcmp(ui_text(f), length_of(was)))
		return was;
	return v < least ? least : v > most ? most : v;
}

static const char colours16[] = "Black|Navy|Green|Teal|Maroon|Purple|Olive|Light grey|"
	"Grey|Blue|Lime|Cyan|Red|Magenta|Yellow|White";

static struct ui *colour_choice(struct ui *in, const char *none, int rgb)
{
	char s[200];

	snprintf(s, sizeof(s), "%s|%s", none, colours16);
	return ui_choice(in, s, rgb == NO_COLOUR ? 0 : colour_of(rgb) + 1, NULL);
}

static int colour_answer(struct ui *c, int was)
{
	int v = ui_value(c);

	if (v == (was == NO_COLOUR ? 0 : colour_of(was) + 1))
		return was;			/* maybe not one of the 16 */
	return v < 1 ? NO_COLOUR : rgb_of[v - 1];
}

/* ---------- letters ---------- */

static struct ui *f_list, *f_size, *f_text, *f_bold, *f_italic, *f_under, *f_strike, *f_script;
static struct ui *f_colour, *f_back;

void dlg_font(void)
{
	struct ui *d = ui_dialog(win, "Font"), *row, *col, *g;
	struct look l, now;
	int i, at = 0, mask = 0;
	char t[16];
	const char *dot;

	look_here(&now);
	l = now;
	row = ui_row(d);
	ui_gaps(row, 0, 12);
	col = ui_col(row);
	ui_label(col, "Font");
	f_list = ui_list(col, NULL, 9, NULL);
	ui_width(f_list, 180);
	for (i = 0; i < NFAMILY; i++) {
		ui_add(f_list, family_name[i]);
		if (!strcmp(family_name[i], fonts[now.font].name))
			at = i;
	}
	for (i = 0; i < nfonts; i++) {		/* and what the document names */
		int k;

		for (k = 0; k < NFAMILY && strcmp(family_name[k], fonts[i].name); k++)
			;
		if (k < NFAMILY)
			continue;
		k = ui_add(f_list, fonts[i].name);
		if (i == now.font)
			at = k;
	}
	ui_set_value(f_list, at);
	col = ui_col(row);
	g = ui_grid(col, 2);
	ui_label(g, "Size, points");
	snprintf(t, sizeof(t), now.size & 1 ? "%d.5" : "%d", now.size / 2);
	f_size = ui_field(g, t, 6, NULL);
	ui_width(f_size, 60);
	ui_label(g, "Colour");
	f_colour = colour_choice(g, "As usual", now.colour);
	ui_label(g, "Highlight");
	f_back = colour_choice(g, "None", now.back);
	ui_label(g, "Height");
	f_script = ui_choice(g, "Normal|Superscript|Subscript", now.script, NULL);
	f_bold = ui_check(col, "Bold", now.bold, NULL);
	f_italic = ui_check(col, "Italic", now.italic, NULL);
	f_under = ui_check(col, "Underline", now.under, NULL);
	f_strike = ui_check(col, "Strikethrough", now.strike, NULL);
	(void)f_text;
	ui_ok_cancel(d);
	if (ui_answer(d) == 1) {
		i = ui_value(f_list);
		l.font = font_id(ui_row_text(f_list, i < 0 ? 0 : i));
		i = 2 * atoi(ui_text(f_size));
		dot = strchr(ui_text(f_size), '.');
		if (dot && dot[1] == '5')
			i++;
		if (i >= 4 && i <= 800)
			l.size = i;
		l.bold = ui_value(f_bold);
		l.italic = ui_value(f_italic);
		l.under = ui_value(f_under);
		l.strike = ui_value(f_strike);
		l.script = ui_value(f_script);
		l.colour = colour_answer(f_colour, now.colour);
		l.back = colour_answer(f_back, now.back);
		if (l.font != now.font) mask |= L_FONT;
		if (l.size != now.size) mask |= L_SIZE;
		if (l.bold != now.bold) mask |= L_BOLD;
		if (l.italic != now.italic) mask |= L_ITALIC;
		if (l.under != now.under) mask |= L_UNDER;
		if (l.strike != now.strike) mask |= L_STRIKE;
		if (l.script != now.script) mask |= L_SCRIPT;
		if (l.colour != now.colour) mask |= L_COLOUR;
		if (l.back != now.back) mask |= L_BACK;
	}
	ui_close(d);
	if (mask)
		set_look(mask, &l);
}

/* ---------- a paragraph ---------- */

void dlg_paragraph(void)
{
	struct ui *d = ui_dialog(win, "Paragraph"), *row, *g, *left, *right, *first, *above,
		*below, *line, *al, *back, *brk, *keep, *rule, *tight;
	int a, b, mask = 0, k;
	struct par w, now;
	static const short sp[] = { 100, 115, 150, 200, 250, 300 };

	paras(&a, &b);
	now = w = pars[ST.p[a]->par];
	row = ui_row(d);
	ui_gaps(row, 0, 14);
	g = ui_grid(row, 2);
	ui_label(g, "Alignment");
	al = ui_choice(g, "Left|Centre|Right|Justified", w.align, NULL);
	left = asked(g, "Left indent", w.left);
	right = asked(g, "Right indent", w.right);
	first = asked(g, "First line", w.first);
	g = ui_grid(row, 2);
	ui_label(g, "Space above, pt");
	above = ui_number(g, w.before / 20, 0, 500, NULL);
	ui_label(g, "Space below, pt");
	below = ui_number(g, w.after / 20, 0, 500, NULL);
	ui_label(g, "Line spacing");
	line = ui_choice(g, "Single|1.15|1.5|Double|2.5|3", 0, NULL);
	for (k = 0; k < 6 && sp[k] != w.line; k++)
		;
	if (k == 6) {				/* one of the document's own */
		char t[24];

		if (w.line < 0)
			snprintf(t, sizeof(t), "%d pt", -w.line / 20);
		else
			snprintf(t, sizeof(t), "%d.%02d", w.line / 100, w.line % 100);
		ui_add(line, t);
	}
	ui_set_value(line, k);
	ui_label(g, "Background");
	back = colour_choice(g, "None", w.back);
	brk = ui_check(d, "Starts a new page", w.brk, NULL);
	keep = ui_check(d, "Stays on the page of the next paragraph", w.keep, NULL);
	tight = ui_check(d, "No space to the next paragraph of the same style", w.tight, NULL);
	rule = ui_check(d, "A line under it", w.rule, NULL);
	ui_ok_cancel(d);
	if (ui_answer(d) == 1) {
		w.align = ui_value(al);
		w.left = answer(left, w.left, -5000, 10000);
		w.right = answer(right, w.right, -5000, 10000);
		w.first = answer(first, w.first, -5000, 10000);
		if (ui_value(above) != w.before / 20)
			w.before = ui_value(above) * 20;
		if (ui_value(below) != w.after / 20)
			w.after = ui_value(below) * 20;
		if (ui_value(line) < 6)
			w.line = sp[ui_value(line)];
		w.back = colour_answer(back, w.back);
		w.brk = ui_value(brk);
		w.keep = ui_value(keep);
		w.rule = ui_value(rule);
		w.tight = ui_value(tight);
		if (w.align != now.align) mask |= P_ALIGN;
		if (w.left != now.left) mask |= P_LEFT;
		if (w.right != now.right) mask |= P_RIGHT;
		if (w.first != now.first) mask |= P_FIRST;
		if (w.before != now.before) mask |= P_BEFORE;
		if (w.after != now.after) mask |= P_AFTER;
		if (w.line != now.line) mask |= P_LINE;
		if (w.back != now.back) mask |= P_BACK;
		if (w.brk != now.brk) mask |= P_BREAK;
		if (w.keep != now.keep) mask |= P_KEEP;
		if (w.rule != now.rule) mask |= P_RULE;
		if (w.tight != now.tight) mask |= P_TIGHT;
	}
	ui_close(d);
	if (mask)
		set_pars(mask, &w);
}

static const char *sign_art(struct ui *l, int row)
{
	static const char *const art[] = {
		art_sign_dot, art_sign_ring, art_sign_box, art_sign_dash,
		art_sign_check, art_sign_arrow
	};

	(void)l;
	return row >= 1 && row <= 6 ? art[row - 1] : NULL;
}

void dlg_list(void)
{
	struct ui *d = ui_dialog(win, "Bullets and Numbers"), *l, *r, *start;
	int a, b, at, ok, n;
	struct par w;
	static const char *const rows[] = {
		"No list",
		"Dots", "Circles", "Squares", "Dashes", "Check marks", "Arrows",
		"1.  2.  3.", "1)  2)  3)", "a.  b.  c.", "a)  b)  c)", "A.  B.  C.", "A)  B)  C)",
		"i.  ii.  iii.", "i)  ii)  iii)", "I.  II.  III.", "I)  II)  III)",
		"1  1.1  1.1.1", "1.  1.1.  1.1.1."
	};

	paras(&a, &b);
	w = pars[ST.p[a]->par];
	l = ui_list(d, NULL, 11, NULL);
	ui_width(l, 220);
	ui_row_art(l, sign_art);
	for (at = 0; at < 19; at++)
		ui_add(l, rows[at]);
	ui_set_value(l, w.list == N_BULLET ? 1 + w.fmt % 6 : w.list ? 7 + w.fmt % 12 : 0);
	r = ui_row(d);
	ui_label(r, "Start at (0: go on with the numbers)");
	start = ui_number(r, w.list == N_NUMBER ? w.start : 0, 0, 9999, NULL);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	at = ui_value(l);
	n = ui_value(start);
	ui_close(d);
	if (!ok || at < 0)
		return;
	if (!at)
		set_list(N_NONE, 0, 0);
	else if (at < 7)
		set_list(N_BULLET, at - 1, 0);
	else
		set_list(N_NUMBER, at - 7, n);
}

/* ---------- the paper ---------- */

static const struct { const char *name; int w, h; } papers[] = {
	{ "Letter", 12240, 15840 }, { "Legal", 12240, 20160 }, { "A4", 11906, 16838 },
	{ "A5", 8391, 11906 }, { "Envelope 10", 5940, 13680 },
};
#define NPAPERS	5

void dlg_page(void)
{
	struct ui *d = ui_dialog(win, "Page Setup"), *row, *g, *paper, *turn, *left, *right, *top,
		*bottom, *plain, *units, *f_w = NULL, *f_h = NULL;
	struct page p = page;
	int i, wide = p.w > p.h, s = wide ? p.h : p.w, l = wide ? p.w : p.h, m;

	for (i = 0; i < NPAPERS; i++)
		if (abs(papers[i].w - s) < 40 && abs(papers[i].h - l) < 40)
			break;
	row = ui_row(d);
	ui_gaps(row, 0, 14);
	g = ui_grid(row, 2);
	ui_label(g, "Paper");
	paper = ui_choice(g, "Letter|Legal|A4|A5|Envelope 10|Other size", i, NULL);
	ui_label(g, "Turned");
	turn = ui_choice(g, "Upright|Sideways", wide, NULL);
	f_w = asked(g, "Width", p.w);
	f_h = asked(g, "Height", p.h);
	ui_label(g, "Units");
	units = ui_choice(g, "Inches|Centimetres", metric, NULL);
	g = ui_grid(row, 2);
	left = asked(g, "Left margin", p.left);
	right = asked(g, "Right margin", p.right);
	top = asked(g, "Top margin", p.top);
	bottom = asked(g, "Bottom margin", p.bottom);
	plain = ui_check(d, "No header and footer on the first page", p.titlepage, NULL);
	ui_ok_cancel(d);
	if (ui_answer(d) != 1) {
		ui_close(d);
		return;
	}
	if (ui_value(paper) != i && ui_value(paper) < NPAPERS) {
		i = ui_value(paper);
		p.w = papers[i].w;
		p.h = papers[i].h;
	} else if (ui_value(paper) == i && i < NPAPERS) {
		p.w = wide ? l : s;
		p.h = wide ? s : l;
	} else {
		p.w = answer(f_w, p.w, 2880, 31680);
		p.h = answer(f_h, p.h, 2880, 31680);
	}
	if (ui_value(turn) != (p.w > p.h)) {
		int t = p.w;

		p.w = p.h;
		p.h = t;
	}
	m = p.w / 2 - 720;
	p.left = answer(left, p.left, 0, m);
	p.right = answer(right, p.right, 0, m);
	m = p.h / 2 - 720;
	p.top = answer(top, p.top, 0, m);
	p.bottom = answer(bottom, p.bottom, 0, m);
	if (p.head > p.top)
		p.head = p.top / 2;
	if (p.foot > p.bottom)
		p.foot = p.bottom / 2;
	p.titlepage = ui_value(plain);
	if (ui_value(units) != metric) {
		metric = ui_value(units);
		ui_set_setting_int("metric", metric);
	}
	ui_close(d);
	if (memcmp(&p, &page, sizeof(p))) {
		edit_begin(E_OTHER, caret, mark);
		own_page();
		page = p;
		edit_end(caret, mark);
		lay_forget();
		view_new();
		changed();
	}
	bars_sync();
}

/* ---------- tables, pictures, links, signs ---------- */

void dlg_table(void)
{
	struct ui *d, *g, *r, *c;
	int rows, cols, ok;

	if (cur != BODY || table_here()) {
		ui_message(win, "Table", table_here() ? "A table can't stand in another one." :
			   "A header can't hold a table.");
		return;
	}
	d = ui_dialog(win, "Insert Table");
	g = ui_grid(d, 2);
	ui_label(g, "Columns");
	c = ui_number(g, 3, 1, 20, NULL);
	ui_label(g, "Rows");
	r = ui_number(g, 3, 1, 200, NULL);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	rows = ui_value(r);
	cols = ui_value(c);
	ui_close(d);
	if (ok) {
		edit_begin(E_OTHER, caret, mark);
		finish(ed_table(caret, rows, cols, text_wide() / TWIP));
	}
}

void dlg_cell(void)
{
	struct ui *d, *g, *c, *al;
	int id = table_here(), row, col, v, a, ok;
	struct table *t;

	if (!id)
		return;
	row = ST.p[caret.p]->row;
	col = ST.p[caret.p]->col;
	t = tables[id];
	d = ui_dialog(win, "Cell");
	g = ui_grid(d, 2);
	ui_label(g, "Background");
	c = colour_choice(g, "None", CELL(t, row, col).back);
	ui_label(g, "Text stands");
	al = ui_choice(g, "At the top|In the middle|At the bottom", CELL(t, row, col).valign, NULL);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	v = colour_answer(c, CELL(t, row, col).back);
	a = ui_value(al);
	ui_close(d);
	if (ok) {
		struct pos x, y;
		int i;

		selected(&x, &y);
		edit_begin(E_OTHER, caret, mark);
		t = own_table(id);
		for (i = x.p; i <= y.p; i++)
			if (ST.p[i]->tbl == id) {
				CELL(t, ST.p[i]->row, ST.p[i]->col).back = v;
				CELL(t, ST.p[i]->row, ST.p[i]->col).valign = a;
			}
		edit_end(caret, mark);
		lay_forget();
		changed();
	}
}

/* the picture that is selected or stands before the caret: its letter */
int picture_here(struct pos *at)
{
	struct pos a, b;
	int k;

	selected(&a, &b);
	for (k = a.i; k >= a.i - 1; k--)
		if (k >= 0 && k < ST.p[a.p]->n && ST.p[a.p]->s[k] == OBJ) {
			int o = looks[look_at(ST.p[a.p], k)].obj;

			if (o && objs[o].kind == O_PICT) {
				*at = POS(a.p, k);
				return o;
			}
		}
	return 0;
}

static struct ui *p_w, *p_h, *p_both;
static int p_wide, p_high;

static void size_typed(struct ui *w)
{
	int v = length(ui_text(w));

	if (v < 15 || !ui_value(p_both))
		return;
	if (w == p_w && length(ui_text(p_h)) != (long long)v * p_high / p_wide)
		ui_set_text(p_h, length_of((long long)v * p_high / p_wide));
	else if (w == p_h && length(ui_text(p_w)) != (long long)v * p_wide / p_high)
		ui_set_text(p_w, length_of((long long)v * p_wide / p_high));
}

void dlg_picture(void)
{
	struct ui *d, *g;
	struct pos at;
	int o = picture_here(&at), w, h, ok;
	char t[80];

	if (!o) {
		ui_message(win, "Picture", "Click a picture first.");
		return;
	}
	p_wide = objs[o].w;
	p_high = objs[o].h;
	d = ui_dialog(win, "Picture");
	g = ui_grid(d, 2);
	p_w = asked(g, "Width", p_wide);
	p_h = asked(g, "Height", p_high);
	p_both = ui_check(d, "Keep its shape", 1, NULL);
	if (objs[o].pict) {
		snprintf(t, sizeof(t), "The file has %d x %d pixels, %d KB.", objs[o].pict->w,
			 objs[o].pict->h, (int)(objs[o].pict->n + 1023) / 1024);
		ui_label(d, t);
	}
	ui_ok_cancel(d);
	(void)size_typed;
	ok = ui_answer(d) == 1;
	w = answer(p_w, p_wide, 60, 31680);
	h = answer(p_h, p_high, 60, 31680);
	if (ui_value(p_both)) {			/* the one that was changed counts */
		if (w != p_wide)
			h = (long long)w * p_high / p_wide;
		else if (h != p_high)
			w = (long long)h * p_wide / p_high;
	}
	ui_close(d);
	if (ok && (w != p_wide || h != p_high)) {
		struct look l = looks[look_at(ST.p[at.p], at.i)];

		l.obj = obj_new(O_PICT, objs[o].pict, w, h, NULL);
		edit_begin(E_OTHER, caret, mark);
		ed_look(at, POS(at.p, at.i + 1), L_OBJ, &l);
		edit_end(caret, mark);
		changed();
	}
}

void dlg_link(void)
{
	char t[500] = "https://";
	struct look l;
	struct pos a, b;
	int had;

	look_here(&l);
	if (l.link)
		snprintf(t, sizeof(t), "%s", links[l.link]);
	had = selected(&a, &b);
	if (!ui_prompt(win, "Link", "Address (nothing: no link any more)", t, sizeof(t)))
		return;
	l.link = t[0] && strcmp(t, "https://") ? link_id(t) : 0;
	l.under = l.link != 0;
	l.colour = l.link ? rgb_of[1] : NO_COLOUR;
	l.obj = 0;
	edit_begin(E_OTHER, caret, mark);
	if (!had && l.link) {
		u16 s[500];
		int n = u16_of(t, strlen(t), s);

		finish(ed_insert(caret, s, n, look_id(&l)));
		return;
	}
	if (!had) {				/* the whole link the caret is in */
		struct para *p = ST.p[caret.p];

		a = b = caret;
		while (a.i > 0 && looks[look_at(p, a.i - 1)].link)
			a.i--;
		while (b.i < p->n && looks[look_at(p, b.i)].link)
			b.i++;
	}
	if (pos_cmp(a, b))
		ed_look(a, b, L_LINK | L_UNDER | L_COLOUR, &l);
	edit_end(caret, mark);
	changed();
}

/* signs that aren't on the keys */
static const u16 signs[] = {
	0xE0, 0xE2, 0xE4, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xEE, 0xEF, 0xF1, 0xF4, 0xF6, 0xF9, 0xFB,
	0xFC, 0xFF, 0xDF, 0x153, 0xC0, 0xC2, 0xC4, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCE, 0xCF, 0xD1,
	0xD4, 0xD6, 0xD9, 0xDB, 0xDC, 0x152, 0xD8, 0xF8, 0xC5, 0xE5, 0xAB, 0xBB, 0x2018, 0x2019, 0x201C, 0x201D,
	0x2013, 0x2014, 0x2026, 0x2022, 0xB7, 0xA7, 0xB6, 0x2020, 0xA9, 0xAE, 0x2122, 0xB0, 0xBA, 0xAA, 0xB9, 0xB2,
	0xB3, 0xBC, 0xBD, 0xBE, 0xD7, 0xF7, 0xB1, 0x2212, 0x2260, 0x2264, 0x2265, 0x221E, 0x221A, 0x2211, 0x222B, 0xB5,
	0x3C0, 0x3B1, 0x3B2, 0x3B3, 0x3B4, 0x3BB, 0x3A9, 0x394, 0xA2, 0xA3, 0x20AC, 0xA5, 0xBF, 0xA1, 0x2713, 0x25A0,
	0x25CF, 0x25CB, 0x25AA, 0x2190, 0x2191, 0x2192, 0x2193, 0x2194, 0x2794
};
#define NSIGNS	((int)(sizeof(signs) / sizeof(signs[0])))
#define ACROSS	16
#define SIZE	24
static int sign_at;
static struct ui *sign_name;

static void draw_signs(struct ui *c, int x, int y, int w, int h)
{
	struct pixfont *f = pix_get(F_SANS, 0, 16);
	int i, r, k;

	ui_fill(c, UI_WHITE, x, y, w, h);
	for (i = 0; i < NSIGNS; i++) {
		int cx = i % ACROSS * SIZE, cy = i / ACROSS * SIZE;
		struct glyph g;

		if (cx >= x + w || cx + SIZE < x || cy >= y + h || cy + SIZE < y)
			continue;
		ui_frame(c, UI_FACE, cx, cy, SIZE + 1, SIZE + 1);
		if (i == sign_at)
			ui_fill(c, UI_SELECT, cx + 1, cy + 1, SIZE - 1, SIZE - 1);
		pix_glyph(f, signs[i], &g);
		for (r = 0; r < g.h; r++)
			for (k = 0; k < g.w; k++)
				if (g.bits[r * ((g.w + 7) >> 3) + (k >> 3)] >> (7 - (k & 7)) & 1)
					ui_fill(c, i == sign_at ? UI_SELECT_TEXT : UI_BLACK,
						cx + (SIZE - g.w) / 2 + k, cy + 17 - g.top + r, 1, 1);
	}
}

static void show_sign(struct ui *c, int i)
{
	int old = sign_at;

	if (i < 0 || i >= NSIGNS || i == old)
		return;
	sign_at = i;
	ui_redraw_area(c, old % ACROSS * SIZE, old / ACROSS * SIZE, SIZE, SIZE);
	ui_redraw_area(c, i % ACROSS * SIZE, i / ACROSS * SIZE, SIZE, SIZE);
	ui_textf(sign_name, signs[i] == 0xA0 ? "A space where no line ends" : "Letter U+%04X",
		 signs[i]);
}

static void sign_mouse(struct ui *c, const struct ui_mouse *m)
{
	if (m->what == UI_PRESS && m->x >= 0 && m->x < ACROSS * SIZE && m->y >= 0) {
		show_sign(c, m->y / SIZE * ACROSS + m->x / SIZE);
		if (m->clicks == 2)
			ui_done(c, 1);
	}
}

static int sign_key(struct ui *c, int key, int keys)
{
	(void)keys;
	switch (key) {
	case UI_KEY_LEFT:	show_sign(c, sign_at - 1); return 1;
	case UI_KEY_RIGHT:	show_sign(c, sign_at + 1); return 1;
	case UI_KEY_UP:		show_sign(c, sign_at - ACROSS); return 1;
	case UI_KEY_DOWN:	show_sign(c, sign_at + ACROSS); return 1;
	}
	return 0;
}

void dlg_sign(void)
{
	struct ui *d = ui_dialog(win, "Special Character"), *c;
	int ok;

	c = ui_canvas(d, ACROSS * SIZE + 1, (NSIGNS + ACROSS - 1) / ACROSS * SIZE + 1, draw_signs);
	ui_on_mouse(c, sign_mouse);
	ui_on_key(c, sign_key);
	sign_name = ui_label(d, "Click one, or go there with the arrow keys");
	ui_width(sign_name, 260);
	ui_ok_cancel(d);
	ui_focus(c);
	ok = ui_answer(d) == 1;
	ui_close(d);
	if (ok)
		type(&signs[sign_at], 1, E_OTHER);
}

/* ---------- to read ---------- */

void dlg_words(void)
{
	int w, l, s;
	struct pos a, b;
	char t[200];

	words(&w, &l, &s);
	snprintf(t, sizeof(t), "%s\n\nWords: %d\nLetters: %d\nWith spaces: %d\nParagraphs: %d\n"
		 "Pages: %d", selected(&a, &b) ? "What is selected:" : "The whole document:",
		 w, l, l + s, selected(&a, &b) ? b.p - a.p + 1 : ST.n, npages);
	ui_message(win, "Word Count", t);
}

void dlg_keys(void)
{
	ui_message(win, "Keys",
		"F2  the tool bar comes and goes\n"
		"F4  the side panel\n"
		"F11  the whole screen for the document; Esc goes back\n"
		"F3, Shift+F3  find the next one, the one before\n"
		"\n"
		"Ctrl+B, I, U  bold, italic, underline\n"
		"Ctrl+L, E, R, J  left, centre, right, justified\n"
		"Ctrl+0 to Ctrl+3  normal text, heading 1 to 3\n"
		"Ctrl and the mouse wheel, Ctrl++, Ctrl+-  bigger and smaller\n"
		"Ctrl+Enter  a new page; Shift+Enter  a new line\n"
		"Ctrl+Left, Right  a word; Ctrl+Home, End  the ends of the document\n"
		"Shift with any of them selects\n"
		"Ctrl+Backspace, Delete  a word less\n"
		"\n"
		"In a list, Tab and Shift+Tab change the level; Enter on an empty line "
		"ends it. \"- \", \"1. \" or \"a) \" at a line's beginning starts one.\n"
		"In a table, Tab goes to the next cell; behind the last one it adds a row.\n"
		"A double click on a picture opens its size; drag its corner to change it.");
}
