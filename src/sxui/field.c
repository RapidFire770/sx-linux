/*
 * field.c - one line of text: a field, a password (stars, and it can't be
 * copied), a number with two small arrows.
 *
 * It behaves like the text boxes of the desktop's other programs
 * (../sxdesk/sxfield.h): Shift with the cursor keys or a drag selects, a
 * double click selects a word, Ctrl+A everything, Ctrl+X, Ctrl+C and Ctrl+V
 * go through the clipboard, and what is typed replaces what is selected.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui.h"

#define FIELD_H		21
#define SPIN_W		15

struct field {
	int max;		/* most bytes of text */
	int cur, anc;		/* the cursor, and where the selection began */
	int off;		/* first letter in sight */
	int secret;
	int number, least, most;
	int spin;		/* an arrow is held: 1 or -1 */
	int dragging;
};
#define F(w)	((struct field *)(w)->more)

/* n bytes of the text from i on, as they are shown */
static const char *shown(struct ui *w, int i)
{
	static char *stars;
	static int size;
	int n = strlen(w->text);

	if (!F(w)->secret)
		return w->text + i;
	if (n >= size) {
		free(stars);
		size = n + 64;
		stars = ui__alloc(size);
	}
	memset(stars, '*', n);
	stars[n] = 0;
	return stars + i;
}

static int box_w(struct ui *w)
{
	return w->size[X] - (F(w)->number ? SPIN_W : 0);
}

static int range(struct ui *w, int *a, int *b)
{
	struct field *f = F(w);

	*a = f->anc < f->cur ? f->anc : f->cur;
	*b = f->anc < f->cur ? f->cur : f->anc;
	return *a < *b;
}

/* the cursor in sight, and no more room at the right than there has to be */
static void scroll(struct ui *w)
{
	struct field *f = F(w);
	int n = strlen(w->text), room = box_w(w) - 9;

	if (f->cur > n)
		f->cur = n;
	if (f->anc > n)
		f->anc = n;
	if (f->off > f->cur)
		f->off = f->cur;
	while (f->off < f->cur && ui__tw(w->font, shown(w, f->off), f->cur - f->off) > room)
		f->off = ui__after(w->text, f->off);
	while (f->off > 0) {
		int i = ui__before(w->text, f->off);

		if (ui__tw(w->font, shown(w, i), n - i) > room)
			break;
		f->off = i;
	}
}

static void draw_spin(struct ui *w)
{
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int x = w->at[X] + w->size[X] - SPIN_W - 2, y = w->at[Y] + 2, k;
	int h = (w->size[Y] - 4) / 2;

	for (k = 0; k < 2; k++) {
		int d = F(w)->spin == (k ? -1 : 1), cy = y + k * h + h / 2;

		if (d)
			ui__box(wid, x, y + k * h, SPIN_W, h, C_DKGRAY, C_DKGRAY);
		else
			ui__box(wid, x, y + k * h, SPIN_W, h, C_WHITE, C_BLACK);
		ui__fill(wid, C_FACE, x + 1, y + k * h + 1, SPIN_W - 2, h - 2);
		ui__fill(wid, C_BLACK, x + 7 - !k, cy - 1, 1 + 2 * !k, 1);
		ui__fill(wid, C_BLACK, x + 6 - !k, cy, 3 + 2 * !k, 1);
		/* a small arrow of three rows: 1, 3, 5 pixels or 5, 3, 1 */
		ui__fill(wid, C_FACE, x + 1, cy - 1, SPIN_W - 2, 3);
		ui__fill(wid, C_BLACK, x + (k ? 5 : 7), cy - 1, k ? 5 : 1, 1);
		ui__fill(wid, C_BLACK, x + 6, cy, 3, 1);
		ui__fill(wid, C_BLACK, x + (k ? 7 : 5), cy + 1, k ? 1 : 5, 1);
	}
}

static void field_draw(struct ui *w)
{
	struct field *f = F(w);
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int x = w->at[X], y = w->at[Y], wd = box_w(w), ht = w->size[Y];
	int th = ui__font_h(w->font), ty = y + (ht - th) / 2, usable = ui__usable(w);
	int focus = ui__has_focus(w), a, b, e, i, p[4], cx;
	GR_COLOR paper = usable && !w->readonly ? C_WHITE : C_FACE;

	scroll(w);
	ui__sink(wid, x, y, w->size[X], ht);
	if (f->number)
		draw_spin(w);
	e = f->off + ui__fit(w->font, shown(w, f->off), strlen(w->text) - f->off, wd - 8);
	if (!range(w, &a, &b) || !focus)
		a = b = e;
	p[0] = f->off;
	p[1] = a < f->off ? f->off : a > e ? e : a;
	p[2] = b < f->off ? f->off : b > e ? e : b;
	p[3] = e;
	/* the paper around the letters, then each piece: each pixel once, but
	 * for the letters themselves */
	ui__fill(wid, paper, x + 2, y + 2, wd - 4, ty - y - 3);
	ui__fill(wid, paper, x + 2, ty + th + 1, wd - 4, y + ht - 2 - (ty + th + 1));
	ui__fill(wid, paper, x + 2, ty - 1, 3, th + 2);
	for (i = 0, cx = x + 5; i < 3; i++) {
		int n = p[i + 1] - p[i], pw = ui__tw(w->font, shown(w, p[i]), n);

		if (!n)
			continue;
		ui__fill(wid, i == 1 ? C_SEL : paper, cx, ty - 1, pw, th + 2);
		ui__text(wid, i == 1 ? C_SELTEXT : usable ? C_BLACK : C_DKGRAY,
			 cx, ty, shown(w, p[i]), n);
		cx += pw;
	}
	ui__fill(wid, paper, cx, ty - 1, x + wd - 2 - cx, th + 2);
	if (focus && a == b) {
		cx = x + 5 + ui__tw(w->font, shown(w, f->off), f->cur - f->off);
		if (cx > x + wd - 3)
			cx = x + wd - 3;
		ui__fill(wid, C_BLACK, cx, ty - 1, 1, th + 2);
	}
}

static void field_measure(struct ui *w)
{
	struct field *f = F(w);
	int n = f->max;
	char s[16];

	if (f->number) {
		snprintf(s, sizeof(s), "%d", f->most);
		w->want[X] = ui__tw(w->font, s, -1);
		snprintf(s, sizeof(s), "%d", f->least);
		n = ui__tw(w->font, s, -1);
		w->want[X] = (n > w->want[X] ? n : w->want[X]) + 18 + SPIN_W;
		w->least[X] = w->want[X];
	} else {
		w->want[X] = n * 7 + 12;
		if (w->want[X] > 240 || n <= 0)
			w->want[X] = 240;
		w->least[X] = w->want[X] < 60 ? w->want[X] : 60;
	}
	w->want[Y] = w->least[Y] = ui__font_h(w->font) + FIELD_H - 13;
}

/* ---- changing the text ---- */

/* everything between a and b goes, n bytes of s come */
static void change(struct ui *w, int a, int b, const char *s, int n)
{
	struct field *f = F(w);
	int len = strlen(w->text);
	char *t;

	if (f->max > 0 && len - (b - a) + n > f->max) {
		int room = f->max - (len - (b - a)), i = 0, k;

		/* whole letters only */
		while ((k = ui__after(s, i)) <= room && k > i)
			i = k;
		n = i < n ? i : n;
	}
	t = ui__alloc(len - (b - a) + n + 1);
	memcpy(t, w->text, a);
	memcpy(t + a, s, n);
	strcpy(t + a + n, w->text + b);
	free(w->text);
	w->text = t;
	f->cur = f->anc = a + n;
	ui__dirty(w);
}

static int clamp(struct ui *w, long v)
{
	return v < F(w)->least ? F(w)->least : v > F(w)->most ? F(w)->most : (int)v;
}

/* the program is told, and a number's value follows its text */
static void changed(struct ui *w)
{
	if (F(w)->number) {
		int v = clamp(w, strtol(w->text, NULL, 10));

		if (v == w->value)
			return;
		w->value = v;
	}
	ui__change(w);
}

static void show_number(struct ui *w)
{
	char s[16];

	snprintf(s, sizeof(s), "%d", w->value);
	if (strcmp(s, w->text)) {
		free(w->text);
		w->text = ui__strdup(s);
		F(w)->cur = F(w)->anc = strlen(s);
	}
	ui__dirty(w);
}

static void step(struct ui *w, int d)
{
	int v = clamp(w, (long)w->value + d);

	if (v == w->value || !ui__usable(w))
		return;
	w->value = v;
	show_number(w);
	F(w)->anc = 0;
	ui__change(w);
}

static int field_edit(struct ui *w, int what)
{
	struct field *f = F(w);
	int a, b, sel = range(w, &a, &b);
	char *t, *p, *q;

	switch (what) {
	case EDIT_ALL:
		f->anc = 0;
		f->cur = strlen(w->text);
		ui__dirty(w);
		return 1;
	case EDIT_CUT:
	case EDIT_COPY:
		if (!sel || f->secret || SxClipPutText(w->text + a, b - a) < 0)
			return 1;
		if (what == EDIT_CUT && !w->readonly) {
			change(w, a, b, "", 0);
			changed(w);
		}
		return 1;
	case EDIT_PASTE:
		if (w->readonly)
			return 1;
		t = SxClipText(8192);
		if (!t)
			return 1;
		/* its first line; no control characters */
		for (p = t; *p == '\n'; p++)
			;
		for (q = t; *p && *p != '\n'; p++) {
			if (*p == '\t')
				*p = ' ';
			if ((unsigned char)*p < ' ' || *p == 127)
				continue;
			if (f->number && !strchr("0123456789-", *p))
				continue;
			*q++ = *p;
		}
		*q = 0;
		if (*t) {
			change(w, a, b, t, strlen(t));
			changed(w);
		}
		free(t);
		return 1;
	}
	return 0;
}

static int field_key(struct ui *w, int key, int keys)
{
	struct field *f = F(w);
	int a, b, sel = range(w, &a, &b), to = -1, shift = keys & UI_SHIFT;
	char c[2] = { 0, 0 };

	switch (key) {
	case UI_KEY_LEFT:
		to = sel && !shift ? a : ui__before(w->text, f->cur);
		break;
	case UI_KEY_RIGHT:
		to = sel && !shift ? b : ui__after(w->text, f->cur);
		break;
	case UI_KEY_HOME:
		to = 0;
		break;
	case UI_KEY_END:
		to = strlen(w->text);
		break;
	case UI_KEY_UP:
	case UI_KEY_DOWN:
		if (!f->number)
			return 0;
		step(w, key == UI_KEY_UP ? 1 : -1);
		return 1;
	case 1:
		return field_edit(w, EDIT_ALL);
	case 3:
		return field_edit(w, EDIT_COPY);
	case 22:
		return field_edit(w, EDIT_PASTE);
	case 24:
		return field_edit(w, EDIT_CUT);
	case UI_KEY_BACKSPACE:
	case UI_KEY_DELETE:
	case 127:
		if (w->readonly)
			return 1;
		if (!sel && key == UI_KEY_BACKSPACE)
			a = ui__before(w->text, b);
		else if (!sel)
			b = ui__after(w->text, a);
		if (a < b) {
			change(w, a, b, "", 0);
			changed(w);
		}
		return 1;
	}
	if (to >= 0) {
		f->cur = to;
		if (!shift)
			f->anc = to;
		ui__dirty(w);
		return 1;
	}
	if (key < ' ' || key > 255 || keys & UI_CTRL || w->readonly ||
	    (f->number && !strchr("0123456789-", key)))
		return 0;
	c[0] = key;
	change(w, a, b, c, 1);
	changed(w);
	return 1;
}

/* ---- the mouse ---- */

static int place_at(struct ui *w, int x)
{
	struct field *f = F(w);
	int i, k, a = 0, b, n = strlen(w->text);

	x -= w->at[X] + 5;
	if (x < 0)
		return ui__before(w->text, f->off);	/* a drag scrolls */
	for (i = f->off; i < n; i = k, a = b) {
		k = ui__after(w->text, i);
		b = ui__tw(w->font, shown(w, f->off), k - f->off);
		if (x < (a + b) / 2)
			break;
	}
	return i;
}

static void spin_again(struct ui *w)
{
	if (!F(w)->spin)
		return;
	step(w, F(w)->spin);
	ui_every(60, spin_again, w);
}

static void field_press(struct ui *w, const struct ui_mouse *m)
{
	struct field *f = F(w);
	int n = strlen(w->text);

	f->dragging = 0;
	if (f->number && m->x >= w->at[X] + w->size[X] - SPIN_W - 2) {
		f->spin = m->y < w->at[Y] + w->size[Y] / 2 ? 1 : -1;
		ui__dirty(w);
		step(w, f->spin);
		ui_after(400, spin_again, w);
		return;
	}
	f->cur = place_at(w, m->x);
	if (!(m->keys & UI_SHIFT))
		f->anc = f->cur;
	if (m->clicks == 2 && !f->secret) {
		while (f->anc > 0 && w->text[f->anc - 1] != ' ')
			f->anc--;
		while (f->cur < n && w->text[f->cur] != ' ')
			f->cur++;
	} else if (m->clicks > 1) {
		f->anc = 0;
		f->cur = n;
	} else {
		f->dragging = 1;
	}
	ui__dirty(w);
}

static void field_drag(struct ui *w, int x, int y)
{
	int i;

	(void)y;
	if (!F(w)->dragging)
		return;
	i = place_at(w, x);
	if (i != F(w)->cur) {
		F(w)->cur = i;
		ui__dirty(w);
	}
}

static void field_release(struct ui *w, int x, int y)
{
	(void)x;
	(void)y;
	if (F(w)->spin) {
		F(w)->spin = 0;
		ui_stop(spin_again, w);
		ui__dirty(w);
	}
}

static void field_wheel(struct ui *w, int d)
{
	if (F(w)->number)
		step(w, -d);
}

/* ---- the rest ---- */

static void field_focus(struct ui *w, int on)
{
	struct field *f = F(w);

	if (!on && f->number)
		show_number(w);
	/* with the Tab key everything is selected; a click moves the cursor */
	f->anc = on ? 0 : f->cur;
	if (on)
		f->cur = strlen(w->text);
}

static void field_set_text(struct ui *w, const char *s)
{
	if (!strcmp(s, w->text))
		return;
	s = ui__strdup(s);
	change(w, 0, strlen(w->text), s, strlen(s));
	free((char *)s);
	if (F(w)->number)
		w->value = clamp(w, strtol(w->text, NULL, 10));
}

static void field_set_value(struct ui *w, int v)
{
	if (!F(w)->number)
		return;
	w->value = clamp(w, v);
	show_number(w);
}

static const struct ops field_ops = {
	.name = "a field",
	.flags = F_KEYS | F_WIDE, .measure = field_measure, .draw = field_draw,
	.key = field_key, .press = field_press, .drag = field_drag,
	.release = field_release, .edit = field_edit, .focus = field_focus,
	.set_text = field_set_text,
};
static const struct ops number_ops = {
	.name = "a number",
	.flags = F_KEYS, .measure = field_measure, .draw = field_draw,
	.key = field_key, .press = field_press, .drag = field_drag,
	.release = field_release, .wheel = field_wheel, .edit = field_edit,
	.focus = field_focus, .set_text = field_set_text,
	.set_value = field_set_value,
};

struct ui *ui_field(struct ui *in, const char *text, int max, ui_fn changed_fn)
{
	struct ui *w = ui__new(in, &field_ops, sizeof(struct field));

	w->text = ui__strdup("");
	F(w)->max = max;
	w->fn = changed_fn;
	field_set_text(w, text ? text : "");
	return w;
}

struct ui *ui_password(struct ui *in, int max, ui_fn changed_fn)
{
	struct ui *w = ui_field(in, "", max, changed_fn);

	F(w)->secret = 1;
	return w;
}

struct ui *ui_number(struct ui *in, int now, int least, int most, ui_fn changed_fn)
{
	struct ui *w = ui__new(in, &number_ops, sizeof(struct field));

	F(w)->number = 1;
	F(w)->least = least;
	F(w)->most = most;
	F(w)->max = 11;
	w->fn = changed_fn;
	w->text = ui__strdup("");
	field_set_value(w, now);
	return w;
}

void ui_readonly(struct ui *w, int on)
{
	w->readonly = on;
	ui__anew(w);
}
