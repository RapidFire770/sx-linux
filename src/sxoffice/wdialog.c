/*
 * wdialog.c - the dialogs for letters, paragraphs, lists, links and special
 * characters: the Word Processor's, and those of the text on slides.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "write.h"
#include "icons.h"

/* ---------- letters ---------- */

static struct ui *f_list, *f_size, *f_text, *f_bold, *f_italic, *f_under, *f_strike, *f_script;
static struct ui *f_colour, *f_back, *f_space;

/* the space between letters is kept in twips and shown in points */
static const char *space_text(int twips)
{
	static char t[16];
	int n = abs(twips) * 5;

	snprintf(t, sizeof(t), n % 100 ? "%s%d.%02d" : "%s%d", twips < 0 ? "-" : "",
		 n / 100, n % 100);
	if (n % 100 && n % 10 == 0)
		t[strlen(t) - 1] = 0;
	return t;
}

static int space_answer(struct ui *f, int was)
{
	const char *s = ui_text(f);
	char t[24], *e;
	double v;

	if (!strcmp(s, space_text(was)))
		return was;
	snprintf(t, sizeof(t), "%s", s);
	if ((e = strchr(t, ',')))
		*e = '.';
	v = strtod(t, &e);
	if (e == t)
		return *e ? was : 0;
	if (v < -10 || v > 100)
		v = v < 0 ? -10 : 100;
	return space_ok((int)(v * 20 + (v < 0 ? -.5 : .5)));
}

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
	for (i = 0; font_list[i]; i++) {
		ui_add(f_list, font_list[i]);
		if (!strcmp(font_list[i], fonts[now.font].name))
			at = i;
	}
	for (i = 0; i < nfonts; i++) {		/* and what the document names */
		int k;

		for (k = 0; font_list[k] && strcmp(font_list[k], fonts[i].name); k++)
			;
		if (font_list[k])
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
	ui_label(g, "Letter spacing, pt");
	f_space = ui_field(g, space_text(now.space), 7, NULL);
	ui_width(f_space, 60);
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
		l.space = space_answer(f_space, now.space);
		if (l.font != now.font) mask |= L_FONT;
		if (l.size != now.size) mask |= L_SIZE;
		if (l.bold != now.bold) mask |= L_BOLD;
		if (l.italic != now.italic) mask |= L_ITALIC;
		if (l.under != now.under) mask |= L_UNDER;
		if (l.strike != now.strike) mask |= L_STRIKE;
		if (l.script != now.script) mask |= L_SCRIPT;
		if (l.colour != now.colour) mask |= L_COLOUR;
		if (l.back != now.back) mask |= L_BACK;
		if (l.space != now.space) mask |= L_SPACE;
	}
	ui_close(d);
	if (mask)
		set_look(mask, &l);
}

/* the space between letters: five steps, or a number */
static const short steps[] = { -20, -10, 0, 20, 40 };
#define STEPS "Very tight|Tight|Normal|Loose|Very loose"
#define NSTEP 5

static void step_chosen(struct ui *w)
{
	int k = ui_value(w);

	if (k >= 0 && k < NSTEP)
		ui_set_text(f_space, space_text(steps[k]));
}

void dlg_spacing(void)
{
	struct ui *d = ui_dialog(win, "Letter Spacing"), *g, *how, *all;
	struct look now;
	struct pos a, b, c = caret, m = mark;
	int k, to, sel = text_on() && selected(&a, &b), whole = 0;

	look_here(&now);
	g = ui_grid(d, 2);
	ui_label(g, "Spacing");
	for (k = 0; k < NSTEP && steps[k] != now.space; k++)
		;
	how = ui_choice(g, STEPS "|My own", k, step_chosen);
	ui_label(g, "Points to add");
	f_space = ui_field(g, space_text(now.space), 7, NULL);
	ui_width(f_space, 60);
	all = text_on() ? ui_check(d, "For all of the text", !sel, NULL) : NULL;
	ui_ok_cancel(d);
	ui_focus(how);
	k = ui_answer(d) == 1;
	to = space_answer(f_space, now.space);
	if (all)
		whole = ui_value(all);
	ui_close(d);
	if (!k)
		return;
	now.space = to;
	if (!whole) {
		set_look(L_SPACE, &now);
		return;
	}
	edit_begin(E_OTHER, c, m);		/* and the caret stays */
	ed_look(POS(0, 0), POS(ST.n - 1, ST.p[ST.n - 1]->n), L_SPACE, &now);
	edit_end(c, m);
	if (typing >= 0) {
		struct look t = looks[typing];

		t.space = to;
		typing = look_id(&t);
	}
	changed();
}

/* ---------- a paragraph ---------- */

void dlg_paragraph(void)
{
	struct ui *d = ui_dialog(win, "Paragraph"), *row, *g, *left, *right, *first, *above,
		*below, *line, *al, *back, *brk, *keep, *rule, *tight;
	int mask = 0, k;
	struct par w, now;
	static const short sp[] = { 100, 115, 150, 200, 250, 300 };

	par_here(&now);
	w = now;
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
	int at, ok, n;
	struct par w;
	static const char *const rows[] = {
		"No list",
		"Dots", "Circles", "Squares", "Dashes", "Check marks", "Arrows",
		"1.  2.  3.", "1)  2)  3)", "a.  b.  c.", "a)  b)  c)", "A.  B.  C.", "A)  B)  C)",
		"i.  ii.  iii.", "i)  ii)  iii)", "I.  II.  III.", "I)  II)  III)",
		"1  1.1  1.1.1", "1.  1.1.  1.1.1."
	};

	par_here(&w);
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

/* ---------- links ---------- */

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

/* ---------- signs ---------- */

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
