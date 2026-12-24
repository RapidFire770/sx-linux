/*
 * gbars.c - the Spreadsheet's tool bar, its side panel, the bar for finding,
 * and the tabs of the sheets. All but the tabs are out of sight until they
 * are asked for.
 *
 * They show the look of the active cell (bars_sync()); each keeps what it
 * shows and is only drawn when that is something else.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "grid.h"
#include "func.h"
#include "icons.h"

static int busy;			/* the program sets them, not the user */

static void back(void)
{
	ui_focus(grid);
}

/* ---------- the tool bar ---------- */

static struct ui *bar, *c_font, *c_size;
static struct ui *t_bold, *t_italic, *t_under, *t_align[3], *t_wrap, *t_merge;
static int bar_on;

static const char sizes[] = "8|9|10|11|12|14|16|18|20|24|28|36|48|72";

static void pick_font(struct ui *w)
{
	struct xf x = xfs[0];

	if (busy)
		return;
	x.font = font_num(ui_text(w));
	set_look(X_FONT, &x);
	back();
}

static void pick_size(struct ui *w)
{
	struct xf x = xfs[0];
	const char *s = ui_text(w), *dot = strchr(s, '.');

	if (busy || atoi(s) < 1)
		return;
	x.size = 2 * atoi(s) + (dot && dot[1] == '5');
	set_look(X_SIZE, &x);
	back();
}

#define PRESS(name, what) static void name(struct ui *w) { (void)w; if (!busy) { what; back(); } }

PRESS(press_bold, toggle_look(X_BOLD))
PRESS(press_italic, toggle_look(X_ITALIC))
PRESS(press_under, toggle_look(X_UNDER))
PRESS(press_money, set_format("$#,##0.00"))
PRESS(press_percent, set_format("0%"))
PRESS(press_more, more_places(1))
PRESS(press_fewer, more_places(-1))
PRESS(press_sum, do_sum())
PRESS(press_up, do_sort(0))
PRESS(press_down, do_sort(1))
PRESS(press_chart, if (edit_done()) dlg_chart(chart_sel))
PRESS(press_merge, struct area a; if (edit_done()) { selection(&a);
	do_merge(!merge_at(SH, a.r0, a.c0)); bars_sync(); })

static void press_align(struct ui *w)
{
	struct xf x = xfs[0];
	int i;

	if (busy)
		return;
	for (i = 0; i < 3; i++)
		if (t_align[i] == w)
			x.halign = ui_value(w) ? H_LEFT + i : H_USUAL;
	set_look(X_HALIGN, &x);
	bars_sync();
	back();
}

static void take_colour(int rgb)
{
	struct xf x = xfs[0];

	x.colour = rgb;
	set_look(X_COLOUR, &x);
}

static void take_back(int rgb)
{
	struct xf x = xfs[0];

	x.back = rgb;
	set_look(X_BACK, &x);
}

static void press_colour(struct ui *w)
{
	pick_colour(w, "As usual", take_colour);
}

static void press_ground(struct ui *w)
{
	pick_colour(w, "None", take_back);
}

DO(l_none, set_lines(LI_NONE, 0, 0))
DO(l_all, set_lines(LI_ALL, LN_THIN, 0))
DO(l_box, set_lines(LI_BOX, LN_THIN, 0))
DO(l_thick, set_lines(LI_BOX, LN_MEDIUM, 0))
DO(l_bottom, set_lines(LI_BOTTOM, LN_THIN, 0))
DO(l_top, set_lines(LI_TOP, LN_THIN, 0))
DO(l_double, set_lines(LI_BOTTOM, LN_DOUBLE, 0))
DO(l_more, if (edit_done()) dlg_format(3))
static struct ui_item m_lines[] = {
	{ "None", 0, l_none, 0, 0 },
	{ "All", 0, l_all, 0, 0 },
	{ "Around", 0, l_box, 0, 0 },
	{ "Around, thick", 0, l_thick, 0, 0 },
	{ "Below", 0, l_bottom, 0, 0 },
	{ "Below, double", 0, l_double, 0, 0 },
	{ "Above", 0, l_top, 0, 0 },
	UI_LINE,
	{ "More...", 0, l_more, 0, 0 },
	UI_END
};

static void press_lines(struct ui *w)
{
	ui_drop(w, m_lines);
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
	int i;

	bar = ui_toolbar(w);
	ui_gaps(bar, 1, 0);
	c_font = ui_choice(bar, "", -1, pick_font);
	ui_width(c_font, 106);
	ui_tip(c_font, "Font");
	for (i = 0; i < NFAMILY; i++)
		ui_add(c_font, family_name[i]);
	c_size = ui_choice(bar, sizes, -1, pick_size);
	ui_width(c_size, 46);
	ui_tip(c_size, "Size in points");
	t_bold = button(art_bold, "Bold (Ctrl+B)", press_bold, 1);
	t_italic = button(art_italic, "Italic (Ctrl+I)", press_italic, 1);
	t_under = button(art_under, "Underline (Ctrl+U)", press_under, 1);
	button(art_colour, "Colour of the letters", press_colour, 0);
	button(art_marker, "Background", press_ground, 0);
	button(art_lines, "Lines around the cells", press_lines, 0);
	t_align[0] = button(art_left, "Left", press_align, 1);
	t_align[1] = button(art_centre, "Centre", press_align, 1);
	t_align[2] = button(art_right, "Right", press_align, 1);
	t_merge = button(art_merge, "Merge cells", press_merge, 1);
	button(art_money, "Money", press_money, 0);
	button(art_percent, "Percent", press_percent, 0);
	button(art_places, "More digits after the point", press_more, 0);
	button(art_fewer, "Fewer digits", press_fewer, 0);
	button(art_sum, "Sum (Alt+=)", press_sum, 0);
	button(art_sortup, "Sort, smallest first", press_up, 0);
	button(art_sortdown, "Sort, largest first", press_down, 0);
	button(art_chart, "Chart", press_chart, 0);
	ui_show(bar, 0);
}

int show_tools(int on)
{
	if (on >= 0) {
		bar_on = on;
		ui_show(bar, on);
		bars_sync();
	}
	return bar_on;
}

/* ---------- the side panel ---------- */

static struct ui *panel, *pages, *box[2];
static struct ui *l_formats, *c_valign;
static struct ui *c_kind, *l_funcs, *f_help;
static int panel_shown, panel_now;
static short shown[300];		/* the functions in the list */

static const struct { const char *name, *code; } formats[] = {
	{ "General", "General" }, { "1235", "0" }, { "1234.50", "0.00" },
	{ "1,235", "#,##0" }, { "1,234.50", "#,##0.00" },
	{ "$1,234.50", "$#,##0.00" }, { "12%", "0%" }, { "12.34%", "0.00%" },
	{ "1.23E+03", "0.00E+00" }, { "1234 1/2", "# ?/?" },
	{ "2026-12-31", "yyyy-mm-dd" }, { "12/31/2026", "m/d/yyyy" },
	{ "Dec 31, 2026", "mmm d, yyyy" }, { "Thursday", "dddd" },
	{ "13:30", "h:mm" }, { "1:30 PM", "h:mm AM/PM" },
	{ "2026-12-31 13:30", "yyyy-mm-dd hh:mm" }, { "Hours 25:30", "[h]:mm" },
	{ "Text", "@" },
};
#define NFORMATS (int)(sizeof(formats) / sizeof(formats[0]))

static void take_format(struct ui *w)
{
	if (busy || ui_value(w) < 0)
		return;
	set_format(formats[ui_value(w)].code);
	back();
}

static void take_valign(struct ui *w)
{
	struct xf x = xfs[0];

	if (busy)
		return;
	x.valign = ui_value(w);
	set_look(X_VALIGN, &x);
	back();
}

static void press_wrap(struct ui *w)
{
	struct xf x = xfs[0];

	if (busy)
		return;
	x.wrap = ui_value(w);
	set_look(X_WRAP, &x);
	back();
}

static void indent(int d)
{
	struct xf x = xfs[style_at(SH, SH->row, SH->col0)];

	if (d < 0 ? !x.indent : x.indent >= 15)
		return;
	x.indent += d;
	set_look(X_INDENT, &x);
	back();
}
DO(press_in, indent(1))
DO(press_out, indent(-1))
DO(press_all, if (edit_done()) dlg_format(0); back())

static void show_help(struct ui *w)
{
	int i = ui_value(w);
	char t[300];

	if (i < 0) {
		ui_set_text(f_help, "");
		return;
	}
	snprintf(t, sizeof(t), "%s(%s)\n%s", funcs[shown[i]].name, funcs[shown[i]].args,
		 funcs[shown[i]].help);
	ui_set_text(f_help, t);
}

static void fill_funcs(struct ui *w)
{
	int k = ui_value(w), i, n = 0, j;

	for (i = 0; i < nfuncs && n < 300; i++) {
		if (!funcs[i].help || (k && funcs[i].kind != func_kind[k - 1]))
			continue;
		for (j = n++; j > 0 && strcmp(funcs[shown[j - 1]].name, funcs[i].name) > 0; j--)
			shown[j] = shown[j - 1];
		shown[j] = i;
	}
	ui_clear(l_funcs);
	for (i = 0; i < n; i++)
		ui_add(l_funcs, funcs[shown[i]].name);
	ui_set_value(l_funcs, n ? 0 : -1);
	show_help(l_funcs);
}

static void take_func(struct ui *w)
{
	int i = ui_value(l_funcs);
	char t[60];

	(void)w;
	if (i < 0)
		return;
	snprintf(t, sizeof(t), "%s()", funcs[shown[i]].name);
	edit_insert(t);
	back();
}

static void turn_page(struct ui *w)
{
	int i;

	panel_now = ui_value(w);
	for (i = 0; i < 2; i++)
		ui_show(box[i], i == panel_now);
	if (panel_now == PN_FUNCS && !ui_count(l_funcs))
		fill_funcs(c_kind);
	bars_sync();
	back();
}

void panel_page(int n)
{
	if (!panel_shown)
		show_panel(1);
	if (panel_now != n) {
		ui_set_value(pages, n);
		turn_page(pages);
	}
}

int show_panel(int on)
{
	if (on >= 0) {
		panel_shown = on;
		ui_show(panel, on);
		bars_sync();
	}
	return panel_shown;
}

void panel_make(struct ui *row)
{
	struct ui *r;
	int i;

	panel = ui_col(row);
	ui_grow(panel, 0);
	ui_width(panel, 150);
	ui_gaps(panel, 2, 4);
	pages = ui_choice(panel, "Look|Functions", 0, turn_page);

	box[0] = ui_col(panel);
	ui_gaps(box[0], 0, 4);
	l_formats = ui_list(box[0], NULL, 5, take_format);
	ui_tip(l_formats, "How the numbers look");
	for (i = 0; i < NFORMATS; i++)
		ui_add(l_formats, formats[i].name);
	c_valign = ui_choice(box[0], "At the bottom|In the middle|At the top", 0, take_valign);
	t_wrap = ui_check(box[0], "Several lines", 0, press_wrap);
	r = ui_row(box[0]);
	ui_label(r, "Indent");
	ui_set_art(ui_button(r, "", press_out), art_less);
	ui_set_art(ui_button(r, "", press_in), art_more);
	ui_button(box[0], "All of It...", press_all);

	box[1] = ui_col(panel);
	ui_gaps(box[1], 0, 4);
	c_kind = ui_choice(box[1], "All", 0, fill_funcs);
	for (i = 0; func_kind[i]; i++)
		ui_add(c_kind, func_kinds[i]);
	l_funcs = ui_list(box[1], NULL, 4, show_help);
	ui_on_open(l_funcs, take_func);
	f_help = ui_label(box[1], "");
	ui_wrap(f_help, 142);
	ui_height(f_help, 92);
	ui_button(box[1], "Insert", take_func);
	ui_show(box[1], 0);
	ui_show(panel, 0);
}

/* ---------- what they show ---------- */

void bars_sync(void)
{
	const struct xf *x;
	int i;

	if (!nsheets || (!bar_on && !panel_shown))
		return;
	busy++;
	x = &xfs[style_at(SH, SH->row, SH->col0)];
	if (bar_on) {
		char t[12];

		choose(c_font, fontnames[x->font], 0);
		snprintf(t, sizeof(t), x->size & 1 ? "%d.5" : "%d", x->size / 2);
		choose(c_size, t, 1);
		ui_set_value(t_bold, x->bold);
		ui_set_value(t_italic, x->italic);
		ui_set_value(t_under, x->under);
		for (i = 0; i < 3; i++)
			ui_set_value(t_align[i], x->halign == H_LEFT + i);
		ui_set_value(t_merge, merge_at(SH, SH->row, SH->col0) != NULL);
	}
	if (panel_shown && panel_now == PN_LOOK) {
		const char *code = x->fmt ? fmts[x->fmt].code : "General";

		for (i = NFORMATS - 1; i >= 0 && strcasecmp(formats[i].code, code); i--)
			;
		ui_set_value(l_formats, i);
		ui_set_value(c_valign, x->valign);
		ui_set_value(t_wrap, x->wrap);
	}
	busy--;
}

/* ---------- finding ---------- */

static struct ui *finder, *with_row, *f_what, *f_with, *k_big, *k_forms;
static int find_on;

static void do_next(struct ui *w)
{
	(void)w;
	find_next(ui_text(f_what), 0, ui_value(k_big), ui_value(k_forms));
}

static void do_last(struct ui *w)
{
	(void)w;
	find_next(ui_text(f_what), 1, ui_value(k_big), ui_value(k_forms));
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
	k_forms = ui_check(r, "In formulas", 0, NULL);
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
	back();
	return 1;
}

void find_again(int backwards)
{
	if (!ui_text(f_what)[0])
		find_open(0);
	else
		find_next(ui_text(f_what), backwards, ui_value(k_big), ui_value(k_forms));
}

/* ---------- the tabs ---------- */

static struct ui *tabs;
static int first;			/* the first one in sight */

static int tab_wide(int i)
{
	int w = ui_text_width(tabs, sheets[i]->name) + 14;

	return w > 160 ? 160 : w;
}

#define ARROWS	30			/* two of them at the left */

static int all_fit(void)
{
	int i, w = 24;

	for (i = 0; i < nsheets; i++)
		w += sheets[i]->hidden ? 0 : tab_wide(i);
	return w <= ui_width_of(tabs);
}

static void draw_tabs(struct ui *c, int x, int y, int w, int h)
{
	int i, all = ui_width_of(tabs), at = 2, k, bold;

	(void)c, (void)x, (void)y, (void)w, (void)h;
	if (!nsheets)
		return;
	ui_font(tabs, UI_NORMAL);
	ui_fill(tabs, UI_FACE, 0, 0, all, 17);
	if (all_fit()) {
		first = 0;
	} else {
		for (k = 0; k < 2; k++) {
			ui_raised(tabs, 15 * k, 1, 15, 15);
			for (i = 0; i < 4; i++)
				ui_fill(tabs, 0, k ? 21 + i : 8 - i, 8 - (k ? 3 - i : i), 1,
					2 * (k ? 3 - i : i) + 1);
		}
		at = ARROWS + 2;
	}
	ui_fill(tabs, UI_GREY, 0, 0, all, 1);
	for (i = first; i < nsheets && at < all; i++) {
		if (sheets[i]->hidden)
			continue;
		k = tab_wide(i);
		bold = i == now;
		ui_fill(tabs, bold ? UI_WHITE : UI_FACE, at, bold ? 0 : 1, k - 1, bold ? 16 : 15);
		ui_fill(tabs, UI_BLACK, at + k - 1, 0, 1, 16);
		ui_fill(tabs, bold ? UI_BLACK : UI_GREY, at, bold ? 16 : 15, k, 1);
		if (i == first)
			ui_fill(tabs, UI_BLACK, at - 1, 0, 1, 16);
		if (k < 160) {
			ui_print(tabs, UI_BLACK, at + 6, 1, sheets[i]->name);
		} else {
			char t[60];

			snprintf(t, sizeof(t), "%.18s...", sheets[i]->name);
			ui_print(tabs, UI_BLACK, at + 6, 1, t);
		}
		at += k;
	}
	if (at < all)
		ui_print(tabs, UI_BLACK, at + 7, 1, "+");
}

extern struct ui_item m_sheet[];
void menus(struct ui *w);

static void tabs_mouse(struct ui *w, const struct ui_mouse *m)
{
	int i, at = 2;

	(void)w;
	if (!nsheets)
		return;
	if (m->what == UI_WHEEL || (m->what == UI_PRESS && !all_fit() && m->x < ARROWS)) {
		int d = m->what == UI_WHEEL ? m->wheel : m->x < 15 ? -1 : 1;

		if (all_fit())
			return;
		for (i = first + d; i >= 0 && i < nsheets && sheets[i]->hidden; i += d)
			;
		if (i >= 0 && i < nsheets) {
			first = i;
			ui_redraw(tabs);
		}
		return;
	}
	if (m->what != UI_PRESS || m->button > 2)
		return;
	if (!all_fit())
		at += ARROWS;
	for (i = first; i < nsheets; i++) {
		if (sheets[i]->hidden)
			continue;
		if (m->x < at + tab_wide(i))
			break;
		at += tab_wide(i);
	}
	if (i == nsheets) {
		if (m->x < at + 22 && m->button == 1)
			m_sheet[0].fn(win);
		back();
		return;
	}
	/* a formula may take cells from there; anything else goes in first */
	if (i != now && editing && !edit_point(-1, 0, 0) && !edit_done())
		return;
	go_sheet(i);
	back();
	if (m->clicks == 2 && !editing)
		dlg_sheet();
}

void tabs_sync(void)
{
	static u32 was;
	u32 h = 7 + now + 31 * first;
	const char *s;
	int i, at;

	for (i = 0; i < nsheets; i++) {
		h = h * 31 + sheets[i]->hidden + sheets[i]->id;
		for (s = sheets[i]->name; *s; s++)
			h = h * 31 + (uchar)*s;
	}
	if (h == was)
		return;
	/* the one that is open is in sight */
	if (now < first)
		first = now;
	ui_font(tabs, UI_NORMAL);
	for (;;) {
		for (at = ARROWS + 2, i = first; i <= now; i++)
			at += sheets[i]->hidden ? 0 : tab_wide(i);
		if (first >= now || at < ui_width_of(tabs))
			break;
		first++;
	}
	was = h;
	ui_redraw(tabs);
}

void tabs_make(struct ui *in)
{
	tabs = ui_canvas(in, 60, 17, draw_tabs);
	ui_height(tabs, 17);
	ui_grow(tabs, 3);
	ui_on_mouse(tabs, tabs_mouse);
	ui_context(tabs, m_sheet);
	ui_on_menu(tabs, menus);
}
