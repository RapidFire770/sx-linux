/*
 * wbars.c - the Word Processor's tool bar, its side panel and the bar for
 * finding. All of them are out of sight until they are asked for: the screen
 * has 640 x 480 pixels, and they belong to the document.
 *
 * They show what is at the caret (bars_sync()), so each keeps what it shows
 * and is only drawn when that is something else.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "write.h"
#include "icons.h"

/* ---------- the tool bar ---------- */

static struct ui *bar, *c_style, *c_font, *c_size;
static struct ui *t_bold, *t_italic, *t_under, *t_bullets, *t_numbers, *t_align[4];
static int bar_on;
static int busy;			/* the program sets them, not the user */

static const short sizes[] = { 8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 48, 72 };

static void back_to_text(void)
{
	ui_focus(view);
}

static void pick_style(struct ui *w)
{
	int s;

	if (busy)
		return;
	s = style_find(ui_text(w));
	if (s >= 0)
		set_style(s);
	back_to_text();
}

static void pick_font(struct ui *w)
{
	struct look l;

	if (busy)
		return;
	memset(&l, 0, sizeof(l));
	l.font = font_id(ui_text(w));
	set_look(L_FONT, &l);
	back_to_text();
}

static void pick_size(struct ui *w)
{
	struct look l;
	const char *s = ui_text(w), *dot = strchr(s, '.');

	if (busy || atoi(s) < 1)
		return;
	memset(&l, 0, sizeof(l));
	l.size = 2 * atoi(s) + (dot && dot[1] == '5');
	set_look(L_SIZE, &l);
	back_to_text();
}

static void press_bold(struct ui *w)
{
	(void)w;
	toggle_look(L_BOLD);
}

static void press_italic(struct ui *w)
{
	(void)w;
	toggle_look(L_ITALIC);
}

static void press_under(struct ui *w)
{
	(void)w;
	toggle_look(L_UNDER);
}

static void press_align(struct ui *w)
{
	struct par p;
	int i;

	memset(&p, 0, sizeof(p));
	for (i = 0; i < 4; i++)
		if (t_align[i] == w)
			p.align = i;
	set_pars(P_ALIGN, &p);
	bars_sync();
}

static void press_list(struct ui *w)
{
	int kind = w == t_bullets ? N_BULLET : N_NUMBER;

	set_list(ui_value(w) ? kind : N_NONE, 0, 0);
	bars_sync();
}

static void press_less(struct ui *w)
{
	(void)w;
	list_level(-1);
}

static void press_more(struct ui *w)
{
	(void)w;
	list_level(1);
}

static int for_back;
static struct ui_item colours[18];
static char swatch[16][16 * 16 + 1];
static const char *const colour_name[16] = {
	"Black", "Navy", "Green", "Teal", "Maroon", "Purple", "Olive", "Light grey",
	"Grey", "Blue", "Lime", "Cyan", "Red", "Magenta", "Yellow", "White"
};

static void take_colour(int c)
{
	struct look l;

	memset(&l, 0, sizeof(l));
	l.colour = l.back = c < 0 ? NO_COLOUR : rgb_of[c];
	set_look(for_back ? L_BACK : L_COLOUR, &l);
}

/* a menu's functions don't say which item it was */
static void col_none(struct ui *w) { (void)w; take_colour(-1); }
#define COL(n)	static void col_##n(struct ui *w) { (void)w; take_colour(n); }
COL(0) COL(1) COL(2) COL(3) COL(4) COL(5) COL(6) COL(7)
COL(8) COL(9) COL(10) COL(11) COL(12) COL(13) COL(14) COL(15)
static const ui_fn col_fn[16] = {
	col_0, col_1, col_2, col_3, col_4, col_5, col_6, col_7,
	col_8, col_9, col_10, col_11, col_12, col_13, col_14, col_15
};

static void pick_colour(struct ui *under, int back)
{
	static const char letter[] = "kbgtrmoldBGCRMyw";
	int i, k;

	for_back = back;
	colours[0].label = back ? "None" : "As usual";
	colours[0].fn = col_none;
	for (i = 0; i < 16; i++) {
		for (k = 0; k < 256; k++) {
			int x = k & 15, y = k >> 4;

			swatch[i][k] = x < 1 || x > 14 || y < 2 || y > 13 ? '.' :
				x == 1 || x == 14 || y == 2 || y == 13 ? 'k' : letter[i];
		}
		colours[i + 1].label = colour_name[i];
		colours[i + 1].fn = col_fn[i];
		colours[i + 1].art = swatch[i];
	}
	ui_drop(under, colours);
}

static void press_colour(struct ui *w)
{
	pick_colour(w, 0);
}

static void press_marker(struct ui *w)
{
	pick_colour(w, 1);
}

static struct ui *button(const char *art, const char *tip, ui_fn fn, int stays)
{
	struct ui *w = stays ? ui_toggle(bar, "", 0, fn) : ui_button(bar, "", fn);

	ui_set_art(w, art);
	ui_tip(w, tip);
	return w;
}

void bars_make(struct ui *w)
{
	bar = ui_toolbar(w);
	ui_gaps(bar, 1, 1);
	c_style = ui_choice(bar, "", -1, pick_style);
	ui_width(c_style, 104);
	ui_tip(c_style, "Style of the paragraph");
	c_font = ui_choice(bar, "", -1, pick_font);
	ui_width(c_font, 124);
	ui_tip(c_font, "Font");
	c_size = ui_choice(bar, "", -1, pick_size);
	ui_width(c_size, 50);
	ui_tip(c_size, "Size in points");
	t_bold = button(art_bold, "Bold (Ctrl+B)", press_bold, 1);
	t_italic = button(art_italic, "Italic (Ctrl+I)", press_italic, 1);
	t_under = button(art_under, "Underline (Ctrl+U)", press_under, 1);
	button(art_colour, "Colour of the letters", press_colour, 0);
	button(art_marker, "Highlight", press_marker, 0);
	t_align[0] = button(art_left, "Left (Ctrl+L)", press_align, 1);
	t_align[1] = button(art_centre, "Centre (Ctrl+E)", press_align, 1);
	t_align[2] = button(art_right, "Right (Ctrl+R)", press_align, 1);
	t_align[3] = button(art_justify, "Justify (Ctrl+J)", press_align, 1);
	t_bullets = button(art_bullets, "Bullets", press_list, 1);
	t_numbers = button(art_numbers, "Numbers", press_list, 1);
	button(art_less, "Less indent", press_less, 0);
	button(art_more, "More indent", press_more, 0);
	ui_show(bar, 0);
}

int tools_on(void)
{
	return bar_on;
}

void show_tools(int on)
{
	bar_on = on;
	ui_show(bar, on);
	bars_sync();
}

/* the row of a choice with this text, which is added if there is none */
static void choose(struct ui *w, const char *s, int by_number)
{
	int i, n = ui_count(w);

	if (!strcmp(ui_text(w), s))
		return;
	for (i = 0; i < n; i++)
		if (!strcmp(ui_row_text(w, i), s))
			break;
	if (i == n) {
		for (i = 0; by_number && i < n && atof(ui_row_text(w, i)) < atof(s); i++)
			;
		if (by_number && i < n)
			ui_insert(w, i, s);
		else
			i = ui_add(w, s);
	}
	ui_set_value(w, i);
}

/* ---------- the side panel ---------- */

static struct ui *panel, *pages, *box[4];
static struct ui *l_styles, *l_heads;
static struct ui *n_above, *n_below, *c_line, *f_left, *f_right, *f_first, *k_break, *k_keep;
static struct ui *k_lines, *f_width;
static int panel_shown, panel_now;
static int *head_at, nheads, heads_cap;

int panel_on(void)
{
	return panel_shown;
}

static void turn_page(struct ui *w)
{
	int i;

	panel_now = ui_value(w);
	for (i = 0; i < 4; i++)
		ui_show(box[i], i == panel_now);
	panel_idle();
	bars_sync();
	back_to_text();
}

void panel_page(int n)
{
	if (panel_now != n) {
		ui_set_value(pages, n);
		turn_page(pages);
	}
	if (!panel_shown)
		show_panel(1);
}

void show_panel(int on)
{
	panel_shown = on;
	ui_show(panel, on);
	panel_idle();
	bars_sync();
}

static void take_style(struct ui *w)
{
	int s;

	if (busy || ui_value(w) < 0)
		return;
	s = style_find(ui_row_text(w, ui_value(w)));
	if (s >= 0)
		set_style(s);
	back_to_text();
}

static void press_update(struct ui *w)
{
	(void)w;
	style_update();
	say("Style changed");
	back_to_text();
}

static void press_new(struct ui *w)
{
	char name[40] = "";

	(void)w;
	if (ui_prompt(win, "New Style", "Its name. It looks like the text at the cursor:",
		      name, sizeof(name)) && name[0]) {
		if (style_new(name) < 0)
			ui_message(win, "New Style", "There is a style of that name already.");
		bars_new();
		bars_sync();
	}
	back_to_text();
}

static void go_heading(struct ui *w)
{
	int i = ui_value(w), x, y, h;

	if (busy || i < 0 || i >= nheads || cur != BODY || head_at[i] >= ST.n)
		return;
	put_caret(POS(head_at[i], 0));
	moved(1);
	view_place(&x, &y, &h);
	ui_scroll_to(view, 0, y - 6);
	back_to_text();
}

static void one_par(int mask, short *f, int v, struct par *p)
{
	if (busy)
		return;
	*f = v;
	set_pars(mask, p);
}

static void set_above(struct ui *w)
{
	struct par p;

	one_par(P_BEFORE, &p.before, ui_value(w) * 20, &p);
}

static void set_below(struct ui *w)
{
	struct par p;

	one_par(P_AFTER, &p.after, ui_value(w) * 20, &p);
}

static const short spacing[] = { 100, 115, 150, 200, 250, 300 };

static void set_line(struct ui *w)
{
	struct par p;

	if (ui_value(w) < 6)
		one_par(P_LINE, &p.line, spacing[ui_value(w)], &p);
	back_to_text();
}

static void set_indents(struct ui *w)
{
	struct par p;
	int l = length(ui_text(f_left)), r = length(ui_text(f_right)), f = length(ui_text(f_first));

	(void)w;
	if (busy)
		return;
	if (l == -9999 || r == -9999 || f == -9999) {
		ui_message(win, "Paragraph", "An indent is a number, such as 0.5.");
		return;
	}
	p.left = l;
	p.right = r;
	p.first = f;
	set_pars(P_LEFT | P_RIGHT | P_FIRST, &p);
	back_to_text();
}

static void set_checks(struct ui *w)
{
	struct par p;

	if (busy)
		return;
	p.brk = ui_value(k_break);
	p.keep = ui_value(k_keep);
	set_pars(w == k_break ? P_BREAK : P_KEEP, &p);
	back_to_text();
}

#define T(name, what) static void name(struct ui *w) { (void)w; table_do(what); back_to_text(); }
T(t_above, T_ABOVE) T(t_below, T_BELOW) T(t_left, T_LEFT) T(t_right, T_RIGHT)
T(t_norow, T_NOROW) T(t_nocol, T_NOCOL)

static void set_lines(struct ui *w)
{
	(void)w;
	if (!busy)
		table_do(T_LINES);
	back_to_text();
}

static void set_width(struct ui *w)
{
	int id = table_here(), v = length(ui_text(f_width));
	struct table *t;

	(void)w;
	if (!id || v < 150)
		return;
	edit_begin(E_OTHER, caret, mark);
	t = own_table(id);
	t->width[ST.p[caret.p]->col] = v;
	edit_end(caret, mark);
	changed();
	back_to_text();
}

static struct ui *labelled(struct ui *grid, const char *s, int wide)
{
	struct ui *f;

	ui_label(grid, s);
	f = ui_field(grid, "", 8, NULL);
	ui_width(f, wide);
	return f;
}

void panel_make(struct ui *row)
{
	struct ui *g, *r;

	panel = ui_col(row);
	ui_grow(panel, 0);
	ui_width(panel, 150);
	ui_gaps(panel, 2, 4);
	pages = ui_choice(panel, "Styles|Headings|Paragraph|Table", 0, turn_page);
	box[0] = ui_col(panel);
	ui_gaps(box[0], 0, 4);
	l_styles = ui_list(box[0], NULL, 6, take_style);
	ui_tip(l_styles, "Click one: the paragraph takes it");
	r = ui_button(box[0], "Update to Match", press_update);
	ui_tip(r, "The style becomes like the text at the cursor, everywhere");
	ui_button(box[0], "New Style...", press_new);
	box[1] = ui_col(panel);
	ui_gaps(box[1], 0, 4);
	l_heads = ui_list(box[1], NULL, 6, go_heading);
	ui_tip(l_heads, "Click one to go there");

	box[2] = ui_col(panel);
	ui_gaps(box[2], 0, 5);
	g = ui_grid(box[2], 2);
	ui_gaps(g, 0, 4);
	ui_label(g, "Above, pt");
	n_above = ui_number(g, 0, 0, 200, set_above);
	ui_label(g, "Below, pt");
	n_below = ui_number(g, 0, 0, 200, set_below);
	ui_label(g, "Lines");
	c_line = ui_choice(g, "Single|1.15|1.5|Double|2.5|3", 0, set_line);
	ui_width(c_line, 72);
	f_left = labelled(g, "Left", 72);
	f_right = labelled(g, "Right", 72);
	f_first = labelled(g, "First line", 72);
	ui_button(box[2], "Set the Indents", set_indents);
	k_break = ui_check(box[2], "Starts a page", 0, set_checks);
	k_keep = ui_check(box[2], "Stays with next", 0, set_checks);

	box[3] = ui_col(panel);
	ui_gaps(box[3], 0, 5);
	ui_width(ui_button(box[3], "Row Above", t_above), 110);
	ui_width(ui_button(box[3], "Row Below", t_below), 110);
	ui_width(ui_button(box[3], "Column Left", t_left), 110);
	ui_width(ui_button(box[3], "Column Right", t_right), 110);
	ui_width(ui_button(box[3], "Remove Row", t_norow), 110);
	ui_width(ui_button(box[3], "Remove Column", t_nocol), 110);
	k_lines = ui_check(box[3], "Lines", 0, set_lines);
	r = ui_row(box[3]);
	ui_label(r, "Width");
	f_width = ui_field(r, "", 8, NULL);
	ui_width(f_width, 50);
	ui_button(r, "Set", set_width);
	turn_page(pages);
	ui_show(panel, 0);
}

/* the list of headings: only when it is in sight, and not at every letter */
void panel_idle(void)
{
	int i, k, n = 0, at = -1;
	char t[200], o[260];
	struct story *s = &story[BODY];

	if (!panel_shown || panel_now != PN_HEADINGS)
		return;
	busy++;
	for (i = 0; i < s->n; i++) {
		struct para *p = s->p[i];
		int h = styles[pars[p->par].style].head, m;

		if (pars[p->par].style == S_TITLE)
			h = 1;
		if (!h || !p->n)
			continue;
		m = u8_of(p->s, p->n > 60 ? 60 : p->n, t);
		t[m] = 0;
		for (k = 0; k < m; k++)
			if (t[k] == '\t' || t[k] == '\n')
				t[k] = ' ';
		snprintf(o, sizeof(o), "%*s%s", 2 * (h > 6 ? 5 : h - 1), "", t);
		GROW(head_at, n, heads_cap);
		head_at[n] = i;
		if (n < ui_count(l_heads)) {
			if (strcmp(ui_row_text(l_heads, n), o))
				ui_replace(l_heads, n, o);
		} else {
			ui_add(l_heads, o);
		}
		if (cur == BODY && i <= caret.p)
			at = n;
		n++;
	}
	while (ui_count(l_heads) > n)
		ui_remove(l_heads, ui_count(l_heads) - 1);
	nheads = n;
	ui_set_value(l_heads, at);
	busy--;
}

/* ---------- what they show ---------- */

void bars_new(void)
{
	int i;
	char t[12];

	busy++;
	ui_clear(c_style);
	ui_clear(l_styles);
	for (i = 0; i < nstyles; i++) {
		ui_add(c_style, styles[i].name);
		ui_add(l_styles, styles[i].name);
	}
	ui_clear(c_font);
	for (i = 0; i < NFAMILY; i++)
		ui_add(c_font, family_name[i]);
	ui_clear(c_size);
	for (i = 0; i < (int)(sizeof(sizes) / sizeof(sizes[0])); i++) {
		snprintf(t, sizeof(t), "%d", sizes[i]);
		ui_add(c_size, t);
	}
	busy--;
}

static void set_field(struct ui *w, int twips)
{
	const char *s = length_of(twips);

	if (strcmp(ui_text(w), s))
		ui_set_text(w, s);
}

void bars_sync(void)
{
	struct look l;
	const struct par *w;
	int a, b, i;

	if (!story[BODY].n || (!bar_on && !panel_shown))
		return;
	busy++;
	paras(&a, &b);
	w = &pars[ST.p[a]->par];
	if (bar_on) {
		char t[12];

		look_here(&l);
		choose(c_style, styles[w->style].name, 0);
		choose(c_font, fonts[l.font].name, 0);
		snprintf(t, sizeof(t), l.size & 1 ? "%d.5" : "%d", l.size / 2);
		choose(c_size, t, 1);
		ui_set_value(t_bold, l.bold);
		ui_set_value(t_italic, l.italic);
		ui_set_value(t_under, l.under);
		for (i = 0; i < 4; i++)
			ui_set_value(t_align[i], w->align == i);
		ui_set_value(t_bullets, w->list == N_BULLET);
		ui_set_value(t_numbers, w->list == N_NUMBER);
	}
	if (panel_shown && panel_now == PN_STYLES && w->style < ui_count(l_styles))
		ui_set_value(l_styles, w->style);
	if (panel_shown && panel_now == PN_PARAGRAPH) {
		ui_set_value(n_above, w->before / 20);
		ui_set_value(n_below, w->after / 20);
		for (i = 0; i < 5 && spacing[i] < w->line; i++)
			;
		ui_set_value(c_line, w->line < 0 ? 0 : i);
		set_field(f_left, w->left);
		set_field(f_right, w->right);
		set_field(f_first, w->first);
		ui_set_value(k_break, w->brk);
		ui_set_value(k_keep, w->keep);
	}
	if (panel_shown && panel_now == PN_TABLE) {
		int id = table_here();
		struct ui *c;

		(void)c;
		ui_enable(box[3], id != 0);
		if (id) {
			ui_set_value(k_lines, tables[id]->border);
			set_field(f_width, tables[id]->width[ST.p[caret.p]->col]);
		}
	}
	busy--;
}

/* ---------- finding ---------- */

static struct ui *finder, *with_row, *f_what, *f_with, *k_big;
static int find_on;

static void do_next(struct ui *w)
{
	(void)w;
	find_next(ui_text(f_what), 0, ui_value(k_big));
}

static void do_last(struct ui *w)
{
	(void)w;
	find_next(ui_text(f_what), 1, ui_value(k_big));
}

static void do_one(struct ui *w)
{
	(void)w;
	replace_one(ui_text(f_what), ui_text(f_with), ui_value(k_big));
}

static void do_all(struct ui *w)
{
	char t[60];
	int n = replace_all(ui_text(f_what), ui_text(f_with), ui_value(k_big));

	(void)w;
	snprintf(t, sizeof(t), "%d replaced", n);
	say(t);
}

static void do_close(struct ui *w)
{
	(void)w;
	find_close();
}

static int find_key(struct ui *w, int key, int keys)
{
	if (key == UI_KEY_ESC) {
		find_close();
		return 1;
	}
	if (key == UI_KEY_ENTER) {
		if (w == f_with)
			do_one(w);
		else if (keys & UI_SHIFT)
			do_last(w);
		else
			do_next(w);
		return 1;
	}
	return 0;
}

void find_make(struct ui *col)
{
	struct ui *r;

	finder = ui_col(col);
	ui_grow(finder, 0);
	ui_gaps(finder, 3, 3);
	r = ui_row(finder);
	ui_width(ui_label(r, "Find"), 74);
	f_what = ui_field(r, "", 120, NULL);
	ui_on_key(f_what, find_key);
	ui_button(r, "Next", do_next);
	ui_button(r, "Previous", do_last);
	k_big = ui_check(r, "Match case", 0, NULL);
	ui_button(r, "Close", do_close);
	with_row = ui_row(finder);
	ui_width(ui_label(with_row, "Replace with"), 74);
	f_with = ui_field(with_row, "", 120, NULL);
	ui_on_key(f_with, find_key);
	ui_button(with_row, "Replace", do_one);
	ui_button(with_row, "Replace All", do_all);
	ui_show(finder, 0);
}

void find_open(int replace)
{
	struct pos a, b;

	if (selected(&a, &b) && a.p == b.p && b.i - a.i < 60) {
		char *s = text_of(a, b);

		ui_set_text(f_what, s);
		free(s);
	}
	find_on = 1;
	ui_show(with_row, replace);
	ui_show(finder, 1);
	ui_focus(f_what);
	ui_select_all(win);
}

int find_close(void)
{
	if (!find_on)
		return 0;
	find_on = 0;
	ui_show(finder, 0);
	back_to_text();
	return 1;
}

void find_again(int back)
{
	if (!ui_text(f_what)[0])
		find_open(0);
	else
		find_next(ui_text(f_what), back, ui_value(k_big));
}
