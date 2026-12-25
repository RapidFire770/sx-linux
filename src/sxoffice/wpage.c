/*
 * wpage.c - the dialogs that only the Word Processor has: the paper, tables,
 * pictures in the text, the number of words, the keys.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "write.h"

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

/* ---------- tables and pictures ---------- */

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
