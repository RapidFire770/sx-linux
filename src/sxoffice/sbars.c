/*
 * sbars.c - the Presentations' tool bar and side panel. Both are out of sight
 * until they are asked for; they show what is selected (bars_sync()).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "slide.h"
#include "icons.h"

static int busy;			/* the program sets them, not the user */

static void back(void)
{
	ui_focus(view);
}

#define PRESS(name, what) static void name(struct ui *w) { (void)w; if (!busy) { what; back(); } }

/* ---------- menus that drop from a button ---------- */

PRESS(n_title, do_slide_new(LY_TITLE))
PRESS(n_text, do_slide_new(LY_TEXT))
PRESS(n_two, do_slide_new(LY_TWO))
PRESS(n_head, do_slide_new(LY_HEAD))
PRESS(n_blank, do_slide_new(LY_BLANK))
struct ui_item layout_items[] = {
	{ "Title Slide", 0, n_title, 0, 0 },
	{ "Title and Text", 0, n_text, 0, 0 },
	{ "Two Texts", 0, n_two, 0, 0 },
	{ "Title Only", 0, n_head, 0, 0 },
	{ "Empty", 0, n_blank, 0, 0 },
	UI_END
};

PRESS(d_rect, draw_next(G_RECT))
PRESS(d_round, draw_next(G_ROUND))
PRESS(d_oval, draw_next(G_OVAL))
PRESS(d_line, draw_next(-2))
PRESS(d_arrow, draw_next(-3))
PRESS(d_right, draw_next(G_RIGHT))
PRESS(d_star, draw_next(G_STAR))
PRESS(d_speech, draw_next(G_SPEECH))
PRESS(d_more, dlg_shapes())
struct ui_item shape_items[] = {
	{ "Rectangle", 0, d_rect, 0, art_rect },
	{ "Rounded Rectangle", 0, d_round, 0, art_round },
	{ "Oval", 0, d_oval, 0, art_oval },
	{ "Line", 0, d_line, 0, art_line },
	{ "Arrow", 0, d_arrow, 0, art_arrow },
	{ "Block Arrow", 0, d_right, 0, art_block },
	{ "Star", 0, d_star, 0, art_star },
	{ "Speech Bubble", 0, d_speech, 0, art_speech },
	UI_LINE,
	{ "More Shapes...", 0, d_more, 0, 0 },
	UI_END
};

/* ---------- the tool bar ---------- */

static struct ui *bar, *c_font, *c_size;
static struct ui *t_bold, *t_italic, *t_under, *t_bullets, *t_numbers, *t_align[3];
static int bar_on;

static void pick_font(struct ui *w)
{
	struct look l;

	if (busy)
		return;
	memset(&l, 0, sizeof(l));
	l.font = font_id(ui_text(w));
	set_look(L_FONT, &l);
	back();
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
	back();
}

PRESS(press_bold, toggle_look(L_BOLD); bars_sync())
PRESS(press_italic, toggle_look(L_ITALIC); bars_sync())
PRESS(press_under, toggle_look(L_UNDER); bars_sync())

static void press_align(struct ui *w)
{
	struct par p;
	int i;

	if (busy)
		return;
	memset(&p, 0, sizeof(p));
	for (i = 0; i < 3; i++)
		if (t_align[i] == w)
			p.align = i;
	set_pars(P_ALIGN, &p);
	bars_sync();
	back();
}

static void press_list(struct ui *w)
{
	int kind = w == t_bullets ? N_BULLET : N_NUMBER;

	if (busy)
		return;
	set_list(ui_value(w) ? kind : N_NONE, 0, 0);
	bars_sync();
	back();
}

PRESS(press_less, list_level(-1))
PRESS(press_more, list_level(1))

static void take_colour(int rgb)
{
	struct look l;

	memset(&l, 0, sizeof(l));
	l.colour = rgb == NO_COLOUR ? deck.m[SL->master]->text : rgb;
	set_look(L_COLOUR, &l);
}

static void press_colour(struct ui *w)
{
	pick_colour(w, "As usual", take_colour);
}

static void press_fill(struct ui *w)
{
	pick_colour(w, "None", set_fill);
}

static void press_line(struct ui *w)
{
	pick_colour(w, "None", set_line);
}

static void press_new(struct ui *w)
{
	ui_drop(w, layout_items);
}

static void press_shape(struct ui *w)
{
	ui_drop(w, shape_items);
}

PRESS(press_box, draw_next(-1))
PRESS(press_picture, ask_picture())
PRESS(press_play, present(sl))

static struct ui *button(const char *art, const char *tip, ui_fn fn, int stays)
{
	struct ui *w = stays ? ui_toggle(bar, "", 0, fn) : ui_button(bar, "", fn);

	ui_set_art(w, art);
	ui_tip(w, tip);
	return w;
}

void bars_make(struct ui *w)
{
	static const short size[] = { 10, 12, 14, 16, 18, 20, 24, 28, 32, 36, 40, 44, 54, 60, 72, 96 };
	int i;
	char t[12];

	bar = ui_toolbar(w);
	ui_gaps(bar, 1, 1);
	button(art_newslide, "New slide", press_new, 0);
	c_font = ui_choice(bar, "", -1, pick_font);
	ui_width(c_font, 110);
	ui_tip(c_font, "Font");
	for (i = 0; i < NFAMILY; i++)
		ui_add(c_font, family_name[i]);
	c_size = ui_choice(bar, "", -1, pick_size);
	ui_width(c_size, 46);
	ui_tip(c_size, "Size in points");
	for (i = 0; i < (int)(sizeof(size) / sizeof(size[0])); i++) {
		snprintf(t, sizeof(t), "%d", size[i]);
		ui_add(c_size, t);
	}
	t_bold = button(art_bold, "Bold (Ctrl+B)", press_bold, 1);
	t_italic = button(art_italic, "Italic (Ctrl+I)", press_italic, 1);
	t_under = button(art_under, "Underline (Ctrl+U)", press_under, 1);
	button(art_colour, "Colour of the letters", press_colour, 0);
	t_align[0] = button(art_left, "Left (Ctrl+L)", press_align, 1);
	t_align[1] = button(art_centre, "Centre (Ctrl+E)", press_align, 1);
	t_align[2] = button(art_right, "Right (Ctrl+R)", press_align, 1);
	t_bullets = button(art_bullets, "Bullets", press_list, 1);
	t_numbers = button(art_numbers, "Numbers", press_list, 1);
	button(art_less, "A level less", press_less, 0);
	button(art_more, "A level more", press_more, 0);
	button(art_textbox, "Text box", press_box, 0);
	button(art_picture, "Picture", press_picture, 0);
	button(art_shapes, "Shapes", press_shape, 0);
	button(art_fill, "Colour of the shape", press_fill, 0);
	button(art_pen, "Colour of its line", press_line, 0);
	button(art_play, "Show, from this slide (Shift+F5)", press_play, 0);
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

static struct ui *panel, *pages, *box[3];
static struct ui *c_fill, *c_line, *c_width, *c_dash, *c_arrows, *c_valign;
static struct ui *f_x, *f_y, *f_w, *f_h, *f_turn;
static struct ui *l_layout, *l_design, *k_one, *k_hidden;
static struct ui *t_notes;
static int panel_shown, panel_now;
static int notes_of;			/* that slide's are there: its number */
static const short widths[] = { 0, 10, 20, 30, 45, 60, 90, 120 };	/* twips */

static void put_page(int n)
{
	int i;

	panel_now = n;
	for (i = 0; i < 3; i++)
		ui_show(box[i], i == n);
}

static void turn_page(struct ui *w)
{
	put_page(ui_value(w));
	notes_sync();
	bars_sync();
	if (panel_now == PS_NOTES)
		ui_focus(t_notes);
	else
		back();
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

int show_panel(int on)
{
	if (on >= 0) {
		panel_shown = on;
		ui_show(panel, on);
		notes_sync();
		bars_sync();
	}
	return panel_shown;
}

PRESS(take_fill, set_fill(ui_value(w) < 1 ? NO_COLOUR : rgb_of[ui_value(w) - 1]))
PRESS(take_line, set_line(ui_value(w) < 1 ? NO_COLOUR : rgb_of[ui_value(w) - 1]))
PRESS(take_width, if (ui_value(w) < 8) set_width(widths[ui_value(w)]))
PRESS(take_dash, set_dash(ui_value(w)))
PRESS(take_arrows, set_arrows(ui_value(w)))
PRESS(take_valign, set_valign(ui_value(w)))

static void set_place(struct ui *w)
{
	int k = text_shape(), x, y, wide, high, turn;
	struct shape *s;

	(void)w;
	if (k < 0)
		k = pick_one();
	if (busy || k < 0)
		return;
	s = SL->s[k];
	x = answer(f_x, s->x, -deck.w * 2, deck.w * 3);
	y = answer(f_y, s->y, -deck.h * 2, deck.h * 3);
	wide = answer(f_w, s->w, 0, deck.w * 4);
	high = answer(f_h, s->h, 0, deck.h * 4);
	turn = (atoi(ui_text(f_turn)) % 360 + 360) % 360;
	if (x == s->x && y == s->y && wide == s->w && high == s->h && turn == s->turn) {
		back();
		return;
	}
	text_close();
	k = pick_one();
	if (k < 0)
		return;
	deck_step(0);
	s = own_shape(sl, k);
	if (wide != s->w || high != s->h) {
		shape_place(s, x, y, wide, high);
	} else {
		s->x = x;
		s->y = y;
	}
	if (s->kind != SH_TABLE)
		s->turn = turn;
	changed_deck();
	back();
}

static int place_key(struct ui *w, int key, int keys)
{
	(void)keys;
	if (key == UI_KEY_ENTER) {
		set_place(w);
		return 1;
	}
	if (key == UI_KEY_ESC) {
		back();
		return 1;
	}
	return 0;
}

PRESS(o_front, do_order(2))
PRESS(o_up, do_order(1))
PRESS(o_down, do_order(-1))
PRESS(o_back, do_order(-2))

static void take_layout(struct ui *w)
{
	if (busy || ui_value(w) < 0)
		return;
	do_layout(ui_value(w));
	back();
}

static void take_design(struct ui *w)
{
	if (busy || ui_value(w) < 0)
		return;
	do_design(ui_value(w), !ui_value(k_one));
	back();
}

PRESS(take_hidden, do_slide_hide())
PRESS(press_back, dlg_back())

static void take_notes(struct ui *w)
{
	const char *s;
	struct slide *o;

	if (busy || !deck.n || notes_of != SL->id)
		return;
	text_close();
	deck_step(77);
	s = ui_text(w);
	o = own_slide(sl);
	free(o->notes);
	o->notes = s[0] ? xstrdup(s) : NULL;
	if (!deck_changed) {
		deck_changed = 1;
		app_title();
	}
	list_sync();
}

/* the notes of the slide in sight are there */
void notes_sync(void)
{
	const char *s;

	if (!panel_shown || panel_now != PS_NOTES || !deck.n)
		return;
	s = SL->notes ? SL->notes : "";
	if (notes_of == SL->id && ui_focused(win) == t_notes && !strcmp(ui_text(t_notes), s))
		return;
	busy++;
	if (strcmp(ui_text(t_notes), s))
		ui_set_text(t_notes, s);
	notes_of = SL->id;
	busy--;
}

static struct ui *place_field(struct ui *row, const char *tip)
{
	struct ui *f = ui_field(row, "", 6, NULL);

	ui_width(f, 46);
	ui_tip(f, tip);
	ui_on_key(f, place_key);
	return f;
}

static struct ui *small(struct ui *row, const char *art, const char *tip, ui_fn fn)
{
	struct ui *w = ui_button(row, "", fn);

	ui_set_art(w, art);
	ui_tip(w, tip);
	return w;
}

static const char art_front[] =
	"................"
	"................"
	"...kkkkkkkk....."
	"...kBBBBBBk....."
	"...kBBBBBBk....."
	"...kBBBBBBkddd.."
	"...kBBBBBBkwwd.."
	"...kBBBBBBkwwd.."
	"...kkkkkkkkwwd.."
	"......dwwwwwwd.."
	"......dwwwwwwd.."
	"......dwwwwwwd.."
	"......dddddddd.."
	"................"
	"................"
	"................";
static const char art_back[] =
	"................"
	"................"
	"...kkkkkkkk....."
	"...kBBBBBBk....."
	"...kBBBBBBk....."
	"...kBBdddddddd.."
	"...kBBdwwwwwwd.."
	"...kBBdwwwwwwd.."
	"...kkkdwwwwwwd.."
	"......dwwwwwwd.."
	"......dwwwwwwd.."
	"......dwwwwwwd.."
	"......dddddddd.."
	"................"
	"................"
	"................";
static const char art_up[] =
	"................"
	"................"
	".......k........"
	"......kkk......."
	".....kkkkk......"
	"....kkkkkkk....."
	"...kkkkkkkkk...."
	"......kkk......."
	"......kkk......."
	"......kkk......."
	"......kkk......."
	"......kkk......."
	"......kkk......."
	"................"
	"................"
	"................";
static const char art_down[] =
	"................"
	"................"
	"......kkk......."
	"......kkk......."
	"......kkk......."
	"......kkk......."
	"......kkk......."
	"......kkk......."
	"...kkkkkkkkk...."
	"....kkkkkkk....."
	".....kkkkk......"
	"......kkk......."
	".......k........"
	"................"
	"................"
	"................";

void panel_make(struct ui *row)
{
	struct ui *g, *r;
	int i;

	panel = ui_col(row);
	ui_grow(panel, 0);
	ui_width(panel, 150);
	ui_gaps(panel, 2, 4);
	pages = ui_choice(panel, "Shape|Slide|Notes", PS_SLIDE, turn_page);

	box[0] = ui_col(panel);
	ui_gaps(box[0], 0, 4);
	g = ui_grid(box[0], 2);
	ui_gaps(g, 0, 3);
	ui_label(g, "Fill");
	c_fill = colour_box(g, "None", take_fill);
	ui_label(g, "Line");
	c_line = colour_box(g, "None", take_line);
	ui_label(g, "Width");
	c_width = ui_choice(g, "Thin|0.5 pt|1 pt|1.5 pt|2.25 pt|3 pt|4.5 pt|6 pt", 0, take_width);
	ui_label(g, "Style");
	c_dash = ui_choice(g, "Solid|Dots|Dashes", 0, take_dash);
	ui_label(g, "Arrows");
	c_arrows = ui_choice(g, "None|Start|End|Both", 0, take_arrows);
	ui_label(g, "Text");
	c_valign = ui_choice(g, "Top|Middle|Bottom", 0, take_valign);
	for (i = 0; i < 6; i++)
		ui_width((struct ui *[]){ c_fill, c_line, c_width, c_dash, c_arrows, c_valign }[i], 98);
	g = ui_grid(box[0], 3);
	ui_gaps(g, 0, 3);
	ui_label(g, "At");
	f_x = place_field(g, "From the left edge");
	f_y = place_field(g, "From the top");
	ui_label(g, "Size");
	f_w = place_field(g, "How wide");
	f_h = place_field(g, "How high");
	ui_label(g, "Turn");
	f_turn = place_field(g, "Degrees, clockwise");
	ui_width(ui_button(g, "Set", set_place), 50);
	r = ui_row(box[0]);
	ui_gaps(r, 0, 2);
	small(r, art_front, "In front of all", o_front);
	small(r, art_up, "One further to the front", o_up);
	small(r, art_down, "One further to the back", o_down);
	small(r, art_back, "Behind all", o_back);

	box[1] = ui_col(panel);
	ui_gaps(box[1], 0, 3);
	ui_label(box[1], "Layout");
	l_layout = ui_list(box[1], NULL, NLAYOUT, take_layout);
	ui_grow(l_layout, 0);
	for (i = 0; i < NLAYOUT; i++)
		ui_add(l_layout, layout_names[i]);
	ui_label(box[1], "Design");
	l_design = ui_list(box[1], NULL, 4, take_design);
	ui_grow(l_design, 1);
	for (i = 0; i < ndesigns; i++)
		ui_add(l_design, design_names[i]);
	k_one = ui_check(box[1], "This slide only", 0, NULL);
	ui_button(box[1], "Background...", press_back);
	k_hidden = ui_check(box[1], "Hidden in the show", 0, take_hidden);

	box[2] = ui_col(panel);
	ui_gaps(box[2], 0, 3);
	ui_label(box[2], "For the speaker:");
	t_notes = ui_textbox(box[2], "", take_notes);
	ui_width(t_notes, 146);
	turn_page(pages);
	ui_show(panel, 0);
}

/* ---------- what they show ---------- */

static void set_field(struct ui *w, const char *s)
{
	if (strcmp(ui_text(w), s))
		ui_set_text(w, s);
}

static int choice_of(int rgb)
{
	return rgb == NO_COLOUR ? 0 : colour_of(rgb) + 1;
}

void bars_new(void)
{
	notes_of = 0;
	notes_sync();
}

void bars_sync(void)
{
	static int had;
	struct look l;
	struct par p;
	char t[12];
	int i, k;

	if (!deck.n || (!bar_on && !panel_shown))
		return;
	busy++;
	k = text_on() || npicks > 0;
	if (panel_shown && k != had) {		/* the page for what is selected */
		had = k;
		if (panel_now != PS_NOTES && panel_now != (k ? PS_SHAPE : PS_SLIDE)) {
			put_page(k ? PS_SHAPE : PS_SLIDE);
			ui_set_value(pages, panel_now);
		}
	}
	if (bar_on) {
		look_here(&l);
		par_here(&p);
		choose(c_font, fonts[l.font].name, 0);
		snprintf(t, sizeof(t), l.size & 1 ? "%d.5" : "%d", l.size / 2);
		choose(c_size, t, 1);
		ui_set_value(t_bold, l.bold);
		ui_set_value(t_italic, l.italic);
		ui_set_value(t_under, l.under);
		for (i = 0; i < 3; i++)
			ui_set_value(t_align[i], p.align == i);
		ui_set_value(t_bullets, p.list == N_BULLET);
		ui_set_value(t_numbers, p.list == N_NUMBER);
	}
	if (panel_shown && panel_now == PS_SHAPE) {
		const struct shape *s;

		k = text_shape();
		s = k >= 0 ? SL->s[k] : pick_first();
		ui_enable(box[0], s != NULL);
		if (s) {
			int r, c, fill = s->fill.kind == FL_NONE ? NO_COLOUR : s->fill.a;

			if (s->kind == SH_TABLE)
				fill = text_cell(&r, &c) ? GCELL(s->grid, r, c).back :
					s->grid->cell[0].back;
			ui_set_value(c_fill, choice_of(fill));
			ui_set_value(c_line, choice_of(s->kind == SH_TABLE ? s->grid->line : s->line));
			for (i = 0; i < 7 && widths[i] < s->wide; i++)
				;
			ui_set_value(c_width, i);
			ui_set_value(c_dash, s->dash);
			ui_set_value(c_arrows, s->arrow[0] | s->arrow[1] << 1);
			ui_set_value(c_valign, s->valign);
			set_field(f_x, length_of(s->x));
			set_field(f_y, length_of(s->y));
			set_field(f_w, length_of(s->w));
			set_field(f_h, length_of(s->h));
			snprintf(t, sizeof(t), "%d", s->turn);
			set_field(f_turn, t);
		}
	}
	if (panel_shown && panel_now == PS_SLIDE) {
		ui_set_value(l_layout, layout_of(SL));
		for (i = 0; i < ndesigns; i++)
			if (deck.m[SL->master]->name && !strcmp(deck.m[SL->master]->name, design_names[i]))
				break;
		ui_set_value(l_design, i < ndesigns ? i : -1);
		ui_set_value(k_hidden, SL->hidden);
	}
	busy--;
}
