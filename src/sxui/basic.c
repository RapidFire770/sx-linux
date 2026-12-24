/*
 * basic.c - labels, pictures, buttons, check boxes, radio buttons, the
 * progress bar, and the tool bar and status line of a window.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>

#include "ui.h"

#define WID(w)	(WIN((w)->win)->wid)
#define BUTTON_W	75
#define BUTTON_H	23
#define TOOL_H		21
#define CORNER_H	18		/* in the menu bar */

/* ---- labels ---- */

/*
 * The line of a label that starts at s: its length. It ends at a \n, or,
 * with ui_wrap(), after the last word that fits; *next is the next line's
 * start, or NULL.
 */
static int label_line(struct ui *w, const char *s, const char **next)
{
	int n = strcspn(s, "\n"), k, fit;

	*next = s[n] ? s + n + 1 : NULL;
	if (!w->cols)
		return n;
	fit = ui__fit(w->font, s, n, w->cols);
	if (fit == n)
		return n;
	for (k = fit; k > 0 && s[k] != ' '; k--)
		;
	if (!k)			/* one long word */
		k = fit ? fit : 1;
	*next = s + k + (s[k] == ' ');
	return k;
}

static void label_measure(struct ui *w)
{
	const char *s = w->text, *next;
	int lh = ui__font_h(w->font) + 2;

	do {
		int n = label_line(w, s, &next), tw = ui__tw(w->font, s, n);

		if (tw > w->want[X])
			w->want[X] = tw;
		w->want[Y] += lh;
		s = next;
	} while (s);
	w->want[X]++;			/* greyed out, it has a shadow */
	w->least[X] = w->want[X] < 120 ? w->want[X] : 120;
	w->least[Y] = w->want[Y];
}

static void label_draw(struct ui *w)
{
	const char *s = w->text, *next;
	int lh = ui__font_h(w->font) + 2, y = w->at[Y] + 1;

	ui__fill(WID(w), C_FACE, w->at[X], w->at[Y], w->size[X], w->size[Y]);
	do {
		int n = label_line(w, s, &next);

		if (y + lh > w->at[Y] + w->size[Y] + 1)
			break;
		ui__word(WID(w), w, w->at[X], y, s, ui__fit(w->font, s, n, w->size[X] - 1));
		y += lh;
		s = next;
	} while (s);
}

static const struct ops label_ops = {
	.name = "a label",
	.measure = label_measure, .draw = label_draw,
};

struct ui *ui_label(struct ui *in, const char *text)
{
	struct ui *w = ui__new(in, &label_ops, 0);

	w->text = ui__strdup(text ? text : "");
	return w;
}

/* cols: the width at which it is wrapped */
void ui_wrap(struct ui *label, int width)
{
	if (ui__wrong(label, &label_ops, "ui_wrap"))
		return;
	label->cols = width;
	ui__layout(label);
	ui__dirty(label);
}

/* ---- pictures ---- */

static void picture_measure(struct ui *w)
{
	w->want[X] = w->want[Y] = w->least[X] = w->least[Y] = w->cols;
}

static void picture_draw(struct ui *w)
{
	ui__fill(WID(w), C_FACE, w->at[X], w->at[Y], w->size[X], w->size[Y]);
	if (w->art)
		ui__art(WID(w), w->at[X], w->at[Y], w->cols, w->art, !ui__usable(w));
}

static const struct ops picture_ops = {
	.name = "a picture",
	.measure = picture_measure, .draw = picture_draw,
};

struct ui *ui_picture(struct ui *in, int size, const char *art)
{
	struct ui *w = ui__new(in, &picture_ops, 0);

	w->cols = size;
	w->art = art;
	return w;
}

/* ---- buttons: the value is 1 while it is held down ---- */

/* in a tool bar: its height there; or in the menu bar */
static int in_tools(struct ui *w)
{
	while (w->up && w->up != w->win)
		w = w->up;
	return w->order == ORD_TOOLS ? TOOL_H : w->order == ORD_BAR ? CORNER_H : 0;
}

static void button_measure(struct ui *w)
{
	int tools = in_tools(w), tw = ui__tw(w->font, w->text, -1);

	w->want[X] = tw + (tools ? 14 : 22) + (w->art ? tw ? 20 : 8 : 0);
	if (w->art && !tw && tools)
		w->want[X] = 22;
	w->want[Y] = tools ? tools : BUTTON_H;
	if (!tools && !w->art && w->want[X] < BUTTON_W)
		w->want[X] = BUTTON_W;
	w->least[X] = w->want[X];
	w->least[Y] = w->want[Y];
}

static void button_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WID(w);
	int x = w->at[X], y = w->at[Y], wd = w->size[X], ht = w->size[Y];
	int d = (w->value | w->cols) != 0, tw, all, n = strlen(w->text), room;

	if (WIN(w->win)->deflt == w) {
		ui__box(wid, x, y, wd, ht, C_BLACK, C_BLACK);
		x++;
		y++;
		wd -= 2;
		ht -= 2;
	}
	if (d) {
		ui__box(wid, x, y, wd, ht, C_DKGRAY, C_DKGRAY);
		ui__box(wid, x + 1, y + 1, wd - 2, ht - 2, C_FACE, C_FACE);
	} else {
		ui__raise(wid, x, y, wd, ht, 0);
	}
	ui__fill(wid, C_FACE, x + 2, y + 2, wd - 4, ht - 4);
	room = wd - 6 - (w->art ? 20 : 0);
	n = ui__fit(w->font, w->text, n, room);
	tw = ui__tw(w->font, w->text, n);
	all = tw + (w->art ? n ? 20 : 16 : 0);
	x += (wd - all) / 2 + d;
	if (w->art) {
		ui__art(wid, x, y + (ht - 16) / 2 + d, 16, w->art, !ui__usable(w));
		x += 20;
	}
	ui__word(wid, w, x, y + (ht - ui__font_h(w->font)) / 2 + d, w->text, n);
	if (ui__has_focus(w))
		ui__dots(wid, w->at[X] + 4, w->at[Y] + 4, w->size[X] - 8, w->size[Y] - 8);
}

static int inside(struct ui *w, int x, int y)
{
	return x >= w->at[X] && y >= w->at[Y] && x < w->at[X] + w->size[X] &&
		y < w->at[Y] + w->size[Y];
}

static void button_down(struct ui *w, int on)
{
	if (w->value != on) {
		w->value = on;
		ui__dirty(w);
	}
}

static void button_press(struct ui *w, const struct ui_mouse *m)
{
	(void)m;
	button_down(w, 1);
}

static void button_drag(struct ui *w, int x, int y)
{
	button_down(w, inside(w, x, y));
}

static void button_release(struct ui *w, int x, int y)
{
	button_down(w, 0);
	if (inside(w, x, y))
		ui__change(w);
}

static int button_key(struct ui *w, int key, int keys)
{
	(void)keys;
	if (key == ' ' || key == UI_KEY_ENTER) {
		ui__change(w);
		return 1;
	}
	if (key == UI_KEY_LEFT || key == UI_KEY_UP)
		return ui__next_focus(w->win, 1);
	if (key == UI_KEY_RIGHT || key == UI_KEY_DOWN)
		return ui__next_focus(w->win, 0);
	return 0;
}

static const struct ops button_ops = {
	.name = "a button",
	.flags = F_KEYS, .measure = button_measure, .draw = button_draw,
	.press = button_press, .drag = button_drag, .release = button_release,
	.key = button_key,
};
/* one in a tool bar leaves the keys where they are */
static const struct ops tool_ops = {
	.name = "a button",
	.measure = button_measure, .draw = button_draw,
	.press = button_press, .drag = button_drag, .release = button_release,
};

struct ui *ui_button(struct ui *in, const char *text, ui_fn pressed)
{
	struct ui *w = ui__new(in, in_tools(in) ? &tool_ops : &button_ops, 0);

	w->text = ui__strdup(text ? text : "");
	w->fn = pressed;
	return w;
}

/* ---- buttons that stay pressed; cols is 1 while the mouse holds one ---- */

static void toggle_hold(struct ui *w, int on)
{
	if (w->cols != on) {
		w->cols = on;
		ui__dirty(w);
	}
}

static void toggle_press(struct ui *w, const struct ui_mouse *m)
{
	(void)m;
	toggle_hold(w, 1);
}

static void toggle_drag(struct ui *w, int x, int y)
{
	toggle_hold(w, inside(w, x, y));
}

static void toggle_release(struct ui *w, int x, int y)
{
	toggle_hold(w, 0);
	if (!inside(w, x, y))
		return;
	w->value = !w->value;
	ui__dirty(w);
	ui__change(w);
}

static int toggle_key(struct ui *w, int key, int keys)
{
	if (key != ' ' && key != UI_KEY_ENTER)
		return button_key(w, key, keys);
	w->value = !w->value;
	ui__dirty(w);
	ui__change(w);
	return 1;
}

static void toggle_value(struct ui *w, int on)
{
	if (w->value != !!on) {
		w->value = !!on;
		ui__dirty(w);
	}
}

static const struct ops toggle_ops = {
	.name = "a button that stays pressed",
	.flags = F_KEYS, .measure = button_measure, .draw = button_draw,
	.press = toggle_press, .drag = toggle_drag, .release = toggle_release,
	.key = toggle_key, .set_value = toggle_value,
};
static const struct ops tool_toggle_ops = {
	.name = "a button that stays pressed",
	.measure = button_measure, .draw = button_draw,
	.press = toggle_press, .drag = toggle_drag, .release = toggle_release,
	.set_value = toggle_value,
};

struct ui *ui_toggle(struct ui *in, const char *text, int on, ui_fn changed)
{
	struct ui *w = ui__new(in, in_tools(in) ? &tool_toggle_ops : &toggle_ops, 0);

	w->text = ui__strdup(text ? text : "");
	w->value = !!on;
	w->fn = changed;
	return w;
}

/* ---- check boxes ---- */

static void check_measure(struct ui *w)
{
	w->want[X] = 21 + ui__tw(w->font, w->text, -1);
	w->want[Y] = 17;
	w->least[X] = w->want[X];
	w->least[Y] = w->want[Y];
}

static void check_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WID(w);
	int x = w->at[X], y = w->at[Y] + (w->size[Y] - 13) / 2, k;
	int n = ui__fit(w->font, w->text, strlen(w->text), w->size[X] - 21);

	ui__fill(wid, C_FACE, w->at[X], w->at[Y], w->size[X], w->size[Y]);
	ui__fill(wid, ui__usable(w) ? C_WHITE : C_FACE, x + 2, y + 2, 9, 9);
	ui__sink(wid, x, y, 13, 13);
	if (w->value)
		for (k = 0; k < 7; k++)
			ui__fill(wid, ui__usable(w) ? C_BLACK : C_DKGRAY, x + 3 + k,
				 y + (k < 3 ? 5 + k : 9 - k), 1, 3);
	k = w->at[Y] + (w->size[Y] - ui__font_h(w->font)) / 2;
	ui__word(wid, w, x + 19, k, w->text, n);
	if (ui__has_focus(w) && n)
		ui__dots(wid, x + 17, w->at[Y] + 1, ui__tw(w->font, w->text, n) + 4,
			 w->size[Y] - 2);
}

static void check_turn(struct ui *w)
{
	w->value = !w->value;
	ui__dirty(w);
	ui__change(w);
}

static void check_press(struct ui *w, const struct ui_mouse *m)
{
	(void)m;
	check_turn(w);
}

static int check_key(struct ui *w, int key, int keys)
{
	(void)keys;
	if (key != ' ')
		return 0;
	check_turn(w);
	return 1;
}

static const struct ops check_ops = {
	.name = "a check box",
	.flags = F_KEYS, .measure = check_measure, .draw = check_draw,
	.press = check_press, .key = check_key,
};

struct ui *ui_check(struct ui *in, const char *text, int on, ui_fn changed)
{
	struct ui *w = ui__new(in, &check_ops, 0);

	w->text = ui__strdup(text ? text : "");
	w->value = !!on;
	w->fn = changed;
	return w;
}

/* ---- radio buttons: "Red|Green|Blue", one thing ---- */

#define RADIO_H	17

static const char radio_art[] =
	"....dddd...."
	"..ddkkkkdd.."
	".dkkwwwwkkw."
	".dkwwwwwwlw."
	"dkwwwwwwwwlw"
	"dkwwwwwwwwlw"
	"dkwwwwwwwwlw"
	"dkwwwwwwwwlw"
	".dkwwwwwwlw."
	".dllwwwwllw."
	"..wwllllww.."
	"....wwww....";

/* choice i: its length, or -1; *s goes to its start */
static int nth(const char **s, int i)
{
	while (i-- > 0) {
		*s = strchr(*s, '|');
		if (!*s)
			return -1;
		(*s)++;
	}
	return strcspn(*s, "|");
}

static int radio_wide(struct ui *w, int i)
{
	const char *s = w->text;
	int n = nth(&s, i);

	return n < 0 ? -1 : 18 + ui__tw(w->font, s, n) + (w->cols ? 12 : 0);
}

/* in a row they stand side by side: cols */
static void radio_measure(struct ui *w)
{
	int i, wd;

	for (i = 0; (wd = radio_wide(w, i)) >= 0; i++) {
		if (w->cols) {
			w->want[X] += wd;
			w->want[Y] = RADIO_H;
		} else {
			if (wd > w->want[X])
				w->want[X] = wd;
			w->want[Y] += RADIO_H;
		}
	}
	w->want[X] += 3;
	w->least[X] = w->want[X];
	w->least[Y] = w->want[Y];
}

static void radio_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WID(w);
	int i, n, x = w->at[X], y = w->at[Y], fh = ui__font_h(w->font);
	int end = x + w->size[X];
	const char *s;

	ui__fill(wid, C_FACE, x, y, w->size[X], w->size[Y]);
	for (i = 0; s = w->text, (n = nth(&s, i)) >= 0; i++) {
		if (x + 12 > end)
			break;
		n = ui__fit(w->font, s, n, end - x - 19);
		ui__art(wid, x, y + 2, 12, radio_art, 0);
		if (i == w->value) {
			GR_COLOR c = ui__usable(w) ? C_BLACK : C_DKGRAY;

			ui__fill(wid, c, x + 5, y + 6, 2, 4);
			ui__fill(wid, c, x + 4, y + 7, 4, 2);
		}
		ui__word(wid, w, x + 17, y + (RADIO_H - fh) / 2, s, n);
		if (i == w->value && ui__has_focus(w))
			ui__dots(wid, x + 15, y + 1, ui__tw(w->font, s, n) + 4,
				 RADIO_H - 2);
		if (w->cols)
			x += radio_wide(w, i);
		else
			y += RADIO_H;
	}
}

static void radio_to(struct ui *w, int i)
{
	if (i == w->value || i < 0 || radio_wide(w, i) < 0)
		return;
	w->value = i;
	ui__dirty(w);
	ui__change(w);
}

static void radio_press(struct ui *w, const struct ui_mouse *m)
{
	int i = 0, wd, x = w->at[X];

	if (!w->cols) {
		radio_to(w, (m->y - w->at[Y]) / RADIO_H);
		return;
	}
	for (; (wd = radio_wide(w, i)) >= 0; x += wd, i++)
		if (m->x < x + wd) {
			radio_to(w, i);
			return;
		}
}

static int radio_key(struct ui *w, int key, int keys)
{
	(void)keys;
	if (key == UI_KEY_UP || key == UI_KEY_LEFT)
		radio_to(w, w->value - 1);
	else if (key == UI_KEY_DOWN || key == UI_KEY_RIGHT)
		radio_to(w, w->value + 1);
	else
		return 0;
	return 1;
}

static const struct ops radio_ops = {
	.name = "radio buttons",
	.flags = F_KEYS, .measure = radio_measure, .draw = radio_draw,
	.press = radio_press, .key = radio_key,
};

struct ui *ui_radio(struct ui *in, const char *choices, int now, ui_fn changed)
{
	struct ui *w = ui__new(in, &radio_ops, 0);

	w->text = ui__strdup(choices);
	w->value = now;
	w->fn = changed;
	w->cols = in->ops == &ui__row_ops;
	return w;
}

/* ---- the progress bar ---- */

static void progress_measure(struct ui *w)
{
	w->want[X] = 150;
	w->least[X] = 40;
	w->want[Y] = w->least[Y] = 18;
}

/* cols: how many blocks are lit, on the screen */
static int progress_lit(struct ui *w)
{
	return (w->size[X] - 6) / 10 * w->value / 100;
}

static void progress_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WID(w);
	int i, x = w->at[X], y = w->at[Y], all = (w->size[X] - 6) / 10;

	w->cols = progress_lit(w);
	ui__sink(wid, x, y, w->size[X], w->size[Y]);
	ui__fill(wid, C_WHITE, x + 2, y + 2, w->size[X] - 4, w->size[Y] - 4);
	for (i = 0; i < w->cols && i < all; i++)
		ui__fill(wid, C_SEL, x + 4 + i * 10, y + 4, 8, w->size[Y] - 8);
}

static void progress_set(struct ui *w, int v)
{
	w->value = v < 0 ? 0 : v > 100 ? 100 : v;
	if (progress_lit(w) != w->cols)
		ui__dirty(w);
}

static const struct ops progress_ops = {
	.name = "a progress bar",
	.flags = F_WIDE, .measure = progress_measure, .draw = progress_draw,
	.set_value = progress_set,
};

struct ui *ui_progress(struct ui *in)
{
	return ui__new(in, &progress_ops, 0);
}

/* ---- the tool bar and the status line ---- */

static void tools_measure(struct ui *w) { ui__row_ops.measure(w); }
static void tools_place(struct ui *w) { ui__row_ops.place(w); }

static void tools_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WID(w);
	int y = w->at[Y], h = w->size[Y];

	ui__fill(wid, C_WHITE, w->at[X], y, w->size[X], 1);
	ui__fill(wid, C_DKGRAY, w->at[X], y + h - 2, w->size[X], 1);
	ui__fill(wid, C_WHITE, w->at[X], y + h - 1, w->size[X], 1);
}

static const struct ops tools_ops = {
	.name = "a tool bar",
	.flags = F_BOX, .measure = tools_measure, .place = tools_place,
	.draw = tools_draw,
};

struct ui *ui_toolbar(struct ui *win)
{
	struct ui *w = ui__part(win, &tools_ops, 0, ORD_TOOLS);

	w->edge[X][0] = w->edge[X][1] = 4;
	w->edge[Y][0] = 3;
	w->edge[Y][1] = 4;
	w->gap = 4;
	return w;
}

static void status_measure(struct ui *w)
{
	w->want[X] = 60;
	w->want[Y] = w->least[Y] = ui__font_h(w->font) + 8;
}

static void status_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WID(w);
	int x = w->at[X], y = w->at[Y], wd = w->size[X], ht = w->size[Y];

	ui__fill(wid, C_FACE, x + 3, y + 2, wd - 6, ht - 4);
	ui__box(wid, x + 2, y + 1, wd - 4, ht - 2, C_DKGRAY, C_WHITE);
	ui__word(wid, w, x + 7, y + (ht - ui__font_h(w->font)) / 2, w->text,
		 ui__fit(w->font, w->text, strcspn(w->text, "\n"), wd - 14));
}

static const struct ops status_ops = {
	.name = "a status line",
	.flags = F_FILL, .measure = status_measure, .draw = status_draw,
};

struct ui *ui_status(struct ui *win, const char *text)
{
	struct ui *w = ui__part(win, &status_ops, 0, ORD_STATUS);

	w->text = ui__strdup(text ? text : "");
	return w;
}
