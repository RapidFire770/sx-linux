/*
 * list.c - a list of rows, with columns and headings if the program wants
 * them.
 *
 * The rows are kept here, each a string with \t between its cells, or by
 * the program (ui_rows): then only the cells in sight are asked for, so a
 * list of thousands costs nothing.
 *
 * What a key or a turn of the wheel changes is little: two rows, or a row
 * at the edge after the others were copied. list_draw() draws only that
 * when the rest is still on the screen (ui__still).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>

#include "ui.h"

#define ROW_H	16
#define HEAD_H	18
#define MAXCOLS	12

struct column {
	char *name;
	int width, right;	/* 0: what is left */
	int x, w;		/* in the list */
};

struct list {
	struct column col[MAXCOLS];
	int cols, head;		/* head: the headings' height, or 0 */
	char **row;
	int n, cap;
	int least;		/* rows the program wants in sight */
	int top;		/* the first in sight */
	int all;		/* draw everything */
	int drawn_top, drawn_sel, drawn_focus;	/* what is on the screen */
	int down;		/* heading held down, or -1 */
	struct bar bar;
	const char *(*cell)(struct ui *list, int row, int column);
	const char *(*art)(struct ui *list, int row);
	void (*fn_head)(struct ui *list, int column);
};
#define L(w)	((struct list *)(w)->more)

static int in_sight(struct ui *w)
{
	int n = (w->size[Y] - 4 - L(w)->head) / ROW_H;

	return n < 1 ? 1 : n;
}

/* how wide a row is, without the scroll bar */
static int row_w(struct ui *w)
{
	return w->size[X] - 4 - (L(w)->bar.len ? BAR_W : 0);
}

/* ---- places ---- */

static void list_measure(struct ui *w)
{
	struct list *l = L(w);
	int i, x = 0;

	for (i = 0; i < l->cols; i++)
		x += l->col[i].width ? l->col[i].width : 60;
	w->want[X] = (x > 120 ? x : 120) + 4 + BAR_W;
	w->least[X] = w->want[X] < 120 ? w->want[X] : 120;
	w->want[Y] = 4 + l->head + l->least * ROW_H;
	w->least[Y] = 4 + l->head + (l->least < 3 ? l->least : 3) * ROW_H;
}

/* the scroll bar and the columns, for the size and the number of rows */
static void arrange(struct ui *w)
{
	struct list *l = L(w);
	int i, x = 0, left, rows = in_sight(w), was = l->bar.len;

	l->bar.dir = Y;
	l->bar.x = w->at[X] + w->size[X] - 2 - BAR_W;
	l->bar.y = w->at[Y] + 2;
	l->bar.len = l->n > rows ? w->size[Y] - 4 : 0;
	l->bar.all = l->n;
	l->bar.page = rows;
	l->bar.step = 1;
	if (l->top > l->n - rows)
		l->top = l->n - rows;
	if (l->top < 0)
		l->top = 0;
	if (l->bar.len != was)
		l->all = 1;
	left = row_w(w);
	for (i = 0; i < l->cols; i++) {
		struct column *c = &l->col[i];

		c->x = x;
		c->w = i == l->cols - 1 ? left - x : c->width ? c->width : 60;
		if (c->w > left - x)
			c->w = left - x > 0 ? left - x : 0;
		x += c->w;
	}
}

static void list_place(struct ui *w)
{
	arrange(w);
	L(w)->all = 1;
	ui__dirty(w);
}

/* the selected row in sight */
static void show_row(struct ui *w)
{
	struct list *l = L(w);
	int rows = in_sight(w);

	if (w->value >= 0) {
		if (w->value < l->top)
			l->top = w->value;
		if (w->value >= l->top + rows)
			l->top = w->value - rows + 1;
	}
	arrange(w);
}

/* ---- drawing ---- */

/* cell c of row r: its start, and its length */
static const char *cell(struct ui *w, int r, int c, int *n)
{
	struct list *l = L(w);
	const char *s;

	if (l->cell) {
		s = l->cell(w, r, c);
		s = s ? s : "";
		*n = strlen(s);
		return s;
	}
	for (s = l->row[r]; c > 0; c--) {
		s = strchr(s, '\t');
		if (!s) {
			*n = 0;
			return "";
		}
		s++;
	}
	*n = strcspn(s, "\t");
	return s;
}

static void draw_row(struct ui *w, int r)
{
	struct list *l = L(w);
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int y = w->at[Y] + 2 + l->head + (r - l->top) * ROW_H, x = w->at[X] + 2;
	int sel = r == w->value, c, focus = ui__has_focus(w), usable = ui__usable(w);
	/* without the keyboard the selection is grey */
	GR_COLOR paper = !sel ? usable ? C_WHITE : C_FACE : focus ? C_SEL : C_FACE;
	GR_COLOR ink = !usable ? C_DKGRAY : sel && focus ? C_SELTEXT : C_BLACK;

	ui__fill(wid, paper, x, y, row_w(w), ROW_H);
	if (r >= l->n)
		return;
	for (c = 0; c < l->cols; c++) {
		struct column *k = &l->col[c];
		int n, tx = k->x + 4, room = k->w - 7;
		const char *s;

		if (!c && l->art) {
			const char *a = l->art(w, r);

			if (a)
				ui__art(wid, x + 2, y, 16, a, 0);
			tx += 17;
			room -= 17;
		}
		s = cell(w, r, c, &n);
		n = ui__fit(w->font, s, n, room);
		if (k->right)
			tx = k->x + k->w - 6 - ui__tw(w->font, s, n);
		ui__text(wid, ink, x + tx, y + (ROW_H - ui__font_h(w->font)) / 2, s, n);
	}
}

static void draw_heads(struct ui *w)
{
	struct list *l = L(w);
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int i, x = w->at[X] + 2, y = w->at[Y] + 2;

	for (i = 0; i < l->cols; i++) {
		struct column *k = &l->col[i];
		int d = l->down == i, n = ui__fit(0, k->name, strlen(k->name), k->w - 8);
		int tx = k->right ? k->w - 6 - ui__tw(0, k->name, n) : 5;

		if (k->w < 5) {
			if (k->w > 0)		/* too narrow for a button */
				ui__fill(wid, C_FACE, x + k->x, y, k->w, HEAD_H);
			continue;
		}
		ui__raise(wid, x + k->x, y, k->w, HEAD_H, d);
		ui__fill(wid, C_FACE, x + k->x + 2, y + 2, k->w - 4, HEAD_H - 4);
		ui__use_font(0);
		ui__text(wid, C_BLACK, x + k->x + tx + d, y + 3 + d, k->name, n);
	}
}

static void list_draw(struct ui *w)
{
	struct list *l = L(w);
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int rows = in_sight(w), focus = ui__has_focus(w), i, first = l->top;
	int last = l->top + rows - 1, d = l->top - l->drawn_top;
	int x = w->at[X] + 2, y = w->at[Y] + 2 + l->head;

	if (!ui__still || l->all) {
		int end = rows * ROW_H + l->head;

		ui__sink(wid, w->at[X], w->at[Y], w->size[X], w->size[Y]);
		if (l->head)
			draw_heads(w);
		if (l->bar.len) {
			l->bar.pos = l->top;
			ui__bar_draw(wid, &l->bar, 0);
		}
		/* less than a row is left at the bottom */
		ui__fill(wid, ui__usable(w) ? C_WHITE : C_FACE, x, w->at[Y] + 2 + end,
			 row_w(w), w->size[Y] - 4 - end);
	} else {
		if (l->bar.len) {
			l->bar.pos = l->top;
			ui__bar_draw(wid, &l->bar, 1);
		}
		if (d && abs(d) < rows) {
			int keep = (rows - abs(d)) * ROW_H;

			ui__copy(wid, x, y + (d > 0 ? d * ROW_H : 0), row_w(w), keep,
				 x, y + (d < 0 ? -d * ROW_H : 0));
			if (d > 0)
				first = last - d + 1;
			else
				last = first - d - 1;
		} else if (!d) {
			last = first - 1;
		}
		if (w->value != l->drawn_sel || focus != l->drawn_focus)
			for (i = l->top; i < l->top + rows; i++)
				if ((i < first || i > last) &&
				    (i == w->value || i == l->drawn_sel))
					draw_row(w, i);
	}
	for (i = first; i <= last; i++)
		draw_row(w, i);
	l->all = 0;
	l->drawn_top = l->top;
	l->drawn_sel = w->value;
	l->drawn_focus = focus;
}

/* ---- keys and the mouse ---- */

static void select_row(struct ui *w, int r)
{
	if (r >= L(w)->n)
		r = L(w)->n - 1;
	if (r < 0 || r == w->value) {
		show_row(w);
		ui__dirty(w);
		return;
	}
	w->value = r;
	show_row(w);
	ui__dirty(w);
	ui__change(w);
}

static int list_key(struct ui *w, int key, int keys)
{
	struct list *l = L(w);
	int rows = in_sight(w), i, r = w->value, n;

	switch (key) {
	case UI_KEY_UP:		select_row(w, r < 0 ? 0 : r - 1 < 0 ? 0 : r - 1); return 1;
	case UI_KEY_DOWN:	select_row(w, r + 1); return 1;
	case UI_KEY_PAGEUP:	select_row(w, r - rows < 0 ? 0 : r - rows); return 1;
	case UI_KEY_PAGEDOWN:	select_row(w, r + rows); return 1;
	case UI_KEY_HOME:	select_row(w, 0); return 1;
	case UI_KEY_END:	select_row(w, l->n - 1); return 1;
	case UI_KEY_ENTER:
		if (!w->fn_open || r < 0)
			return 0;
		ui__call(w->fn_open, w);
		return 1;
	}
	/* a letter goes to the next row that begins with it */
	if (key > ' ' && key < 127 && !(keys & UI_CTRL))
		for (i = 1; i <= l->n && i < 5000; i++) {
			const char *s = cell(w, (r + i + l->n) % l->n, 0, &n);

			if (n && (s[0] | 32) == (key | 32)) {
				select_row(w, (r + i + l->n) % l->n);
				return 1;
			}
		}
	return 0;
}

static void bar_moved(struct ui *w)
{
	L(w)->top = L(w)->bar.pos;
	ui__dirty(w);
}

static void bar_again(struct ui *w)
{
	if (ui__bar_repeat(&L(w)->bar))
		bar_moved(w);
	ui_every(50, bar_again, w);
}

static int head_at(struct ui *w, int x, int y)
{
	struct list *l = L(w);
	int i;

	x -= w->at[X] + 2;
	if (y >= w->at[Y] + 2 + l->head || y < w->at[Y])
		return -1;
	for (i = 0; i < l->cols; i++)
		if (x >= l->col[i].x && x < l->col[i].x + l->col[i].w)
			return i;
	return -1;
}

static int row_at(struct ui *w, int y)
{
	y -= w->at[Y] + 2 + L(w)->head;
	return L(w)->top + (y < 0 ? -1 : y / ROW_H);
}

static void list_press(struct ui *w, const struct ui_mouse *m)
{
	struct list *l = L(w);
	int r;

	l->bar.drag = -1;
	l->bar.rep = 0;
	l->down = -1;
	if (ui__bar_hit(&l->bar, m->x, m->y)) {
		if (m->button != 1)
			return;
		l->bar.pos = l->top;
		if (ui__bar_press(&l->bar, m->x, m->y))
			bar_moved(w);
		if (l->bar.rep)
			ui_after(350, bar_again, w);
		l->down = -2;		/* a drag doesn't select */
		return;
	}
	if (l->head && m->y < w->at[Y] + 2 + l->head) {
		l->down = m->button == 1 && l->fn_head ? head_at(w, m->x, m->y) : -2;
		l->all |= l->down >= 0;
		if (l->down < 0)
			l->down = -2;
		ui__dirty(w);
		return;
	}
	r = row_at(w, m->y);
	if (r < l->n) {
		/* the program hears of a click on the selected row, too: it is
		 * highlighted at first without anybody having chosen it */
		int again = r >= 0 && r == w->value && m->clicks < 2;

		select_row(w, r);
		if (again)
			ui__change(w);
	}
	if (m->clicks == 2 && m->button == 1 && r == w->value && r < l->n)
		ui__call(w->fn_open, w);
}

static void list_drag(struct ui *w, int x, int y)
{
	struct list *l = L(w);
	int r;

	if (l->bar.drag >= 0) {
		if (ui__bar_drag(&l->bar, x, y))
			bar_moved(w);
		return;
	}
	if (l->down != -1 || l->bar.rep)
		return;
	r = row_at(w, y);
	if (r < 0)
		r = 0;
	if (r < l->n && r != w->value)
		select_row(w, r);
}

static void list_release(struct ui *w, int x, int y)
{
	struct list *l = L(w);
	int c = l->down;

	ui_stop(bar_again, w);
	l->bar.rep = 0;
	l->bar.drag = -1;
	l->down = -1;
	if (c >= 0) {
		l->all = 1;
		ui__dirty(w);
		if (head_at(w, x, y) == c)
			l->fn_head(w, c);
	}
}

static void list_wheel(struct ui *w, int d)
{
	L(w)->bar.pos = L(w)->top;
	if (L(w)->bar.len && ui__bar_set(&L(w)->bar, L(w)->top + 3 * d))
		bar_moved(w);
}

/* ---- the rows ---- */

static void rows_changed(struct ui *w)
{
	arrange(w);
	L(w)->all = 1;
	ui__dirty(w);
}

static void list_row(struct ui *w, int at, const char *s, int insert)
{
	struct list *l = L(w);

	if (l->cell)
		return;
	if (!s && at < 0) {
		while (l->n)
			free(l->row[--l->n]);
		w->value = -1;
		l->top = 0;
	} else if (!s) {
		free(l->row[at]);
		memmove(l->row + at, l->row + at + 1, (--l->n - at) * sizeof(*l->row));
		if (w->value > at || w->value >= l->n)
			w->value--;
	} else if (!insert) {
		char *t = ui__strdup(s);	/* s may be the row itself */

		free(l->row[at]);
		l->row[at] = t;
	} else {
		if (l->n == l->cap) {
			char **t = ui__alloc((l->cap = l->cap * 2 + 16) * sizeof(*t));

			if (l->n)
				memcpy(t, l->row, l->n * sizeof(*t));
			free(l->row);
			l->row = t;
		}
		if (at < 0)
			at = l->n;
		memmove(l->row + at + 1, l->row + at, (l->n++ - at) * sizeof(*l->row));
		l->row[at] = ui__strdup(s);
		if (w->value >= at)
			w->value++;
	}
	rows_changed(w);
}

static int list_count(struct ui *w)
{
	return L(w)->n;
}

static const char *list_row_text(struct ui *w, int at)
{
	return L(w)->cell ? "" : L(w)->row[at];
}

/* the selected row's */
static const char *list_text(struct ui *w)
{
	return w->value >= 0 ? list_row_text(w, w->value) : "";
}

static void list_set_value(struct ui *w, int v)
{
	w->value = v < -1 || v >= L(w)->n ? -1 : v;
	show_row(w);
	ui__dirty(w);
}

static int list_edit(struct ui *w, int what)
{
	const char *s = list_text(w);

	if (what != EDIT_COPY || !*s)
		return 0;
	SxClipPutText(s, strlen(s));
	return 1;
}

static void list_free(struct ui *w)
{
	struct list *l = L(w);
	int i;

	if (!l->cell)
		while (l->n)
			free(l->row[--l->n]);
	free(l->row);
	for (i = 0; i < l->cols; i++)
		free(l->col[i].name);
}

static const struct ops list_ops = {
	.name = "a list",
	.flags = F_KEYS | F_WIDE | F_TALL | F_RIGHT,
	.measure = list_measure, .place = list_place, .draw = list_draw,
	.key = list_key, .press = list_press, .drag = list_drag,
	.release = list_release, .wheel = list_wheel, .text = list_text,
	.set_value = list_set_value, .edit = list_edit, .free = list_free,
	.row = list_row, .count = list_count, .row_text = list_row_text,
};

/* take c off the end of s: was it there? */
static int chop(char *s, char c)
{
	size_t n = strlen(s);

	if (!n || s[n - 1] != c)
		return 0;
	s[n - 1] = 0;
	return 1;
}

struct ui *ui_list(struct ui *in, const char *columns, int rows, ui_fn selected)
{
	struct ui *w = ui__new(in, &list_ops, sizeof(struct list));
	struct list *l = L(w);
	char *s, *p, *e, *k;

	w->value = -1;
	w->fn = selected;
	l->least = rows < 1 ? 5 : rows;
	l->down = -1;
	l->all = 1;
	if (!columns) {
		l->col[0].name = ui__strdup("");
		l->cols = 1;
		return w;
	}
	l->head = HEAD_H;
	s = ui__strdup(columns);
	for (p = s; p && l->cols < MAXCOLS; p = e) {
		struct column *c = &l->col[l->cols++];

		e = strchr(p, '|');
		if (e)
			*e++ = 0;
		c->right = chop(p, '>');
		k = strrchr(p, ':');
		if (k) {
			*k++ = 0;
			c->width = atoi(k);
			c->right |= chop(p, '>');	/* "Size>:60" too */
		}
		c->name = ui__strdup(p);
	}
	free(s);
	return w;
}

void ui_on_open(struct ui *w, ui_fn fn)
{
	w->fn_open = fn;
}

void ui_on_heading(struct ui *w, void (*fn)(struct ui *list, int column))
{
	if (!ui__wrong(w, &list_ops, "ui_on_heading"))
		L(w)->fn_head = fn;
}

void ui_row_art(struct ui *w, const char *(*art)(struct ui *list, int row))
{
	if (ui__wrong(w, &list_ops, "ui_row_art"))
		return;
	L(w)->art = art;
	rows_changed(w);
}

void ui_rows(struct ui *w, int rows,
	     const char *(*fn)(struct ui *list, int row, int column))
{
	struct list *l = L(w);

	if (ui__wrong(w, &list_ops, "ui_rows"))
		return;
	if (!l->cell)
		ui_clear(w);
	l->cell = fn;
	l->n = rows;
	if (w->value >= rows)
		w->value = rows - 1;
	rows_changed(w);
}
