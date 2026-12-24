/*
 * layout.c - who goes where: rows, columns, grids, groups, tabs.
 *
 * It takes two walks through the window. The first (ui__measure) goes from
 * the things up to the window and finds what each wants (want[]: a list,
 * the rows the program asked for) and the least it can do with (least[]).
 * The second (ui__place) goes down again and shares out the room there is:
 * everybody gets what they want and what is left goes to those that grow;
 * when there isn't enough, those that can do with less give some up.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>

#include "ui.h"

#define TITLE_H		14		/* a group's title */
#define TAB_H		22

/* the pages of tabs: only the one in front is there */
int ui__visible(struct ui *w)
{
	return !w->hidden && !w->dead;
}

static struct ui *next_there(struct ui *w)
{
	while (w && !ui__visible(w))
		w = w->next;
	return w;
}

#define EACH(c, box) \
	(c) = next_there((box)->first); (c); (c) = next_there((c)->next)

static int count(struct ui *box)
{
	struct ui *c;
	int n = 0;

	for (EACH(c, box))
		n++;
	return n;
}

/* does it want more room than it asked for in this direction? */
static int grows(struct ui *w, int d)
{
	struct ui *c;

	if (w->set[d])
		return 0;
	if (w->ops->flags & (d == X ? F_WIDE : F_TALL))
		return 1;
	if (w->ops->flags & F_BOX)
		for (EACH(c, w))
			if (c->share != 0 && (grows(c, d) || c->share > 0))
				return 1;
	return 0;
}

/* its share of the room that is left, along the row or column it is in */
static int share(struct ui *w, int d)
{
	return w->share >= 0 ? w->share : grows(w, d);
}

/* with less than this there is no use in drawing it */
static int smallest(struct ui *w, int d)
{
	int k = w->ops->flags & F_WIDE ? 60 : 24;

	if (w->ops->flags & F_BOX)
		return !w->ops->draw ? 0 : w->least[d] < 24 ? w->least[d] : 24;
	return d == Y || w->least[X] < k ? w->least[d] : k;
}

void ui__measure(struct ui *w)
{
	int d, k;

	w->want[X] = w->want[Y] = w->least[X] = w->least[Y] = 0;
	if (w->ops->measure)
		w->ops->measure(w);
	for (d = X; d <= Y; d++) {
		k = smallest(w, d);
		if (w->set[d])
			w->want[d] = w->least[d] = w->set[d] > k ? w->set[d] : k;
		if (w->least[d] > w->want[d])
			w->least[d] = w->want[d];
	}
}

void ui__place(struct ui *w, int x, int y, int wd, int ht)
{
	int cut = wd < smallest(w, X) || ht < smallest(w, Y);

	if (wd < 1)
		wd = 1;
	if (ht < 1)
		ht = 1;
	if (w->at[X] != x || w->at[Y] != y || w->size[X] != wd ||
	    w->size[Y] != ht || w->cut != cut) {
		if (w->ops->draw)
			ui__erase(w->win, w->at[X], w->at[Y], w->size[X], w->size[Y]);
		w->at[X] = x;
		w->at[Y] = y;
		w->size[X] = wd;
		w->size[Y] = ht;
		w->cut = cut;
		if (w->ops->draw)
			ui__expose(w->win, x, y, wd, ht);
	}
	if (w->ops->place)
		w->ops->place(w);
}

/* ---- sharing out ---- */

struct part {
	int want, least, share, size;
};

/* room for n parts, with gap between them */
static void deal(struct part *p, int n, int room, int gap)
{
	int i, want = 0, least = 0, shares = 0, left, given = 0, last = -1;

	room -= n > 1 ? (n - 1) * gap : 0;
	if (room < 0)
		room = 0;
	for (i = 0; i < n; i++) {
		want += p[i].want;
		least += p[i].least;
		shares += p[i].share;
		if (p[i].share)
			last = i;
	}
	if (room >= want) {
		left = room - want;
		for (i = 0; i < n; i++) {
			int more = shares ? (long)left * p[i].share / shares : 0;

			if (i == last)
				more = left - given;
			given += more;
			p[i].size = p[i].want + more;
		}
		return;
	}
	left = room - least;
	if (left < 0) {		/* the last ones go without */
		for (i = 0; i < n; i++) {
			p[i].size = p[i].least < room ? p[i].least : room;
			room -= p[i].size;
		}
		return;
	}
	for (i = 0; i < n; i++)
		p[i].size = p[i].least + (want > least ?
			(int)((long)left * (p[i].want - p[i].least) / (want - least)) : 0);
}

/* c in the cell x, y, w x h: filling it, or its own size */
static void put(struct ui *c, int x, int y, int w, int h)
{
	int cw = w, ch = h, f = c->ops->flags;

	if (c->set[X] || !((f & (F_BOX | F_WIDE | F_FILL)) || c->share > 0))
		cw = c->want[X] < w ? c->want[X] : w;
	if (c->set[Y] || !(f & (F_BOX | F_TALL)))
		ch = c->want[Y] < h ? c->want[Y] : h;
	/* beside something small in the middle, beside something big at the top */
	if (ch < h)
		y += h > 2 * ch + 8 ? 3 : (h - ch) / 2;
	ui__place(c, x, y, cw, ch);
}

/* ---- rows and columns ---- */

static void line_measure(struct ui *w, int d)
{
	struct ui *c;
	int o = !d, n = 0, k;

	for (EACH(c, w)) {
		ui__measure(c);
		w->want[d] += c->want[d];
		w->least[d] += c->least[d];
		if (c->want[o] > w->want[o])
			w->want[o] = c->want[o];
		if (c->least[o] > w->least[o])
			w->least[o] = c->least[o];
		n++;
	}
	k = n > 1 ? (n - 1) * w->gap : 0;
	w->want[d] += k;
	w->least[d] += k;
	for (k = X; k <= Y; k++) {
		w->want[k] += w->edge[k][0] + w->edge[k][1];
		w->least[k] += w->edge[k][0] + w->edge[k][1];
	}
}

static void line_place(struct ui *w, int d)
{
	struct ui *c;
	int o = !d, n = count(w), i = 0, pos, cross, room;
	struct part *p;

	if (!n)
		return;
	p = ui__alloc(n * sizeof(*p));
	for (EACH(c, w)) {
		p[i].want = c->want[d];
		p[i].least = c->least[d];
		p[i++].share = share(c, d);
	}
	deal(p, n, w->size[d] - w->edge[d][0] - w->edge[d][1], w->gap);
	pos = w->at[d] + w->edge[d][0];
	cross = w->at[o] + w->edge[o][0];
	room = w->size[o] - w->edge[o][0] - w->edge[o][1];
	i = 0;
	for (EACH(c, w)) {
		if (d == X)
			put(c, pos, cross, p[i].size, room);
		else
			put(c, cross, pos, room, p[i].size);
		pos += p[i++].size + w->gap;
	}
	free(p);
}

static void col_measure(struct ui *w) { line_measure(w, Y); }
static void col_place(struct ui *w) { line_place(w, Y); }
static void row_measure(struct ui *w) { line_measure(w, X); }
static void row_place(struct ui *w) { line_place(w, X); }

const struct ops ui__col_ops = {
	.name = "a column",
	.flags = F_BOX, .measure = col_measure, .place = col_place,
};
const struct ops ui__row_ops = {
	.name = "a row",
	.flags = F_BOX, .measure = row_measure, .place = row_place,
};

struct ui *ui_col(struct ui *in)
{
	struct ui *w = ui__new(in, &ui__col_ops, 0);

	w->gap = 6;
	return w;
}

struct ui *ui_row(struct ui *in)
{
	struct ui *w = ui__new(in, &ui__row_ops, 0);

	w->gap = 6;
	return w;
}

/* ---- a grid: columns as wide as the widest thing in them ---- */

/* the parts of a grid in direction d: its columns or its rows */
static struct part *grid_parts(struct ui *w, int d, int *n)
{
	int all = count(w), rows = (all + w->cols - 1) / w->cols, i = 0;
	struct part *p;
	struct ui *c;

	*n = d == X ? w->cols : rows;
	p = ui__alloc((*n + 1) * sizeof(*p));
	for (EACH(c, w)) {
		struct part *q = &p[d == X ? i % w->cols : i / w->cols];
		int s = share(c, d);

		if (c->want[d] > q->want)
			q->want = c->want[d];
		if (c->least[d] > q->least)
			q->least = c->least[d];
		if (s > q->share)
			q->share = s;
		i++;
	}
	return p;
}

static void grid_measure(struct ui *w)
{
	struct ui *c;
	int d, i, n;

	for (EACH(c, w))
		ui__measure(c);
	for (d = X; d <= Y; d++) {
		struct part *p = grid_parts(w, d, &n);

		w->want[d] = w->least[d] = w->edge[d][0] + w->edge[d][1] +
			(n > 1 ? (n - 1) * w->gap : 0);
		for (i = 0; i < n; i++) {
			w->want[d] += p[i].want;
			w->least[d] += p[i].least;
		}
		free(p);
	}
}

static void grid_place(struct ui *w)
{
	struct part *p[2];
	struct ui *c;
	int d, n[2], i = 0, x = 0, y = w->at[Y] + w->edge[Y][0];

	for (d = X; d <= Y; d++) {
		p[d] = grid_parts(w, d, &n[d]);
		deal(p[d], n[d], w->size[d] - w->edge[d][0] - w->edge[d][1], w->gap);
	}
	for (EACH(c, w)) {
		int col = i % w->cols, row = i / w->cols;

		if (!col) {
			x = w->at[X] + w->edge[X][0];
			if (row)
				y += p[Y][row - 1].size + w->gap;
		}
		put(c, x, y, p[X][col].size, p[Y][row].size);
		x += p[X][col].size + w->gap;
		i++;
	}
	free(p[X]);
	free(p[Y]);
}

static const struct ops grid_ops = {
	.name = "a grid",
	.flags = F_BOX, .measure = grid_measure, .place = grid_place,
};

struct ui *ui_grid(struct ui *in, int columns)
{
	struct ui *w = ui__new(in, &grid_ops, 0);

	w->cols = columns < 1 ? 1 : columns;
	w->gap = 6;
	return w;
}

/* ---- a group: a column in a frame with a title ---- */

static void group_measure(struct ui *w)
{
	int t = ui__tw(w->font, w->text, -1) + 24;

	line_measure(w, Y);
	if (w->want[X] < t)
		w->want[X] = t;
	if (w->least[X] < t)
		w->least[X] = t;
}

static void group_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int x = w->at[X], y = w->at[Y] + TITLE_H / 2, h = w->size[Y] - TITLE_H / 2;
	int n = ui__fit(w->font, w->text, strlen(w->text), w->size[X] - 22);
	int tw = ui__tw(w->font, w->text, n);

	ui__box(wid, x + 1, y + 1, w->size[X] - 1, h - 1, C_WHITE, C_WHITE);
	ui__box(wid, x, y, w->size[X] - 1, h - 1, C_DKGRAY, C_DKGRAY);
	if (!n)
		return;
	ui__fill(wid, C_FACE, x + 8, w->at[Y], tw + 6, TITLE_H);
	ui__word(wid, w, x + 11, w->at[Y], w->text, n);
}

static const struct ops group_ops = {
	.name = "a group",
	.flags = F_BOX, .measure = group_measure, .place = col_place,
	.draw = group_draw,
};

struct ui *ui_group(struct ui *in, const char *title)
{
	struct ui *w = ui__new(in, &group_ops, 0);

	w->text = ui__strdup(title ? title : "");
	w->edge[X][0] = w->edge[X][1] = 10;
	w->edge[Y][0] = TITLE_H + 6;
	w->edge[Y][1] = 10;
	w->gap = 6;
	return w;
}

/* ---- tabs: pages in one place, one of them in front ---- */

static const char *tab_name(struct ui *c)
{
	return c->text ? c->text : "";
}

static struct ui *page(struct ui *w, int i)
{
	struct ui *c = w->first;

	while (c && i-- > 0)
		c = c->next;
	return c;
}

static void tabs_measure(struct ui *w)
{
	struct ui *c;
	int d, x = 4;

	for (c = w->first; c; c = c->next) {
		int was = c->hidden;

		c->hidden = 0;		/* as big as the biggest page */
		ui__measure(c);
		c->hidden = was;
		for (d = X; d <= Y; d++) {
			if (c->want[d] > w->want[d])
				w->want[d] = c->want[d];
			if (c->least[d] > w->least[d])
				w->least[d] = c->least[d];
		}
		x += ui__tw(0, tab_name(c), -1) + 17;
	}
	w->want[X] += 4;
	w->least[X] += 4;
	if (w->want[X] < x)
		w->want[X] = x;
	if (w->least[X] < x)
		w->least[X] = x;
	w->want[Y] += TAB_H + 4;
	w->least[Y] += TAB_H + 4;
}

static void tabs_place(struct ui *w)
{
	struct ui *c = page(w, w->value);

	if (c)
		ui__place(c, w->at[X] + 2, w->at[Y] + TAB_H + 1, w->size[X] - 4,
			  w->size[Y] - TAB_H - 3);
}

static void tabs_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int x = w->at[X], y = w->at[Y], i = 0, tx = x + 2, fx = 0, fw = 0;
	struct ui *c;

	ui__fill(wid, C_FACE, x, y, w->size[X], TAB_H);
	ui__raise(wid, x, y + TAB_H - 1, w->size[X], w->size[Y] - TAB_H + 1, 0);
	for (c = w->first; c; c = c->next, i++) {
		int cw = ui__tw(0, tab_name(c), -1) + 16, front = i == w->value;
		int bx = tx - (front ? 2 : 0), by = y + (front ? 0 : 2);
		int bw = cw + (front ? 4 : 0), bh = TAB_H - (front ? 0 : 3);

		if (front) {
			ui__fill(wid, C_FACE, bx, by, bw, bh);
			fx = tx + 4;
			fw = cw - 8;
		}
		ui__fill(wid, C_WHITE, bx, by + 2, 1, bh - 2);
		ui__fill(wid, C_WHITE, bx + 1, by + 1, 1, 1);
		ui__fill(wid, C_WHITE, bx + 2, by, bw - 4, 1);
		ui__fill(wid, C_BLACK, bx + bw - 1, by + 2, 1, bh - 2);
		ui__fill(wid, C_BLACK, bx + bw - 2, by + 1, 1, 1);
		ui__fill(wid, C_DKGRAY, bx + bw - 2, by + 2, 1, bh - 2);
		ui__use_font(0);
		ui__text(wid, c->off || !ui__usable(w) ? C_DKGRAY : C_BLACK, tx + 8,
			 by + 5, tab_name(c), -1);
		tx += cw + 1;
	}
	if (ui__has_focus(w))
		ui__dots(wid, fx, y + 3, fw, TAB_H - 6);
}

static void tabs_set(struct ui *w, int v)
{
	struct ui *c, *now = page(w, v);

	if (!now || v < 0)
		return;
	w->value = v;
	for (c = w->first; c; c = c->next)
		c->hidden = c != now;
	ui__layout(w);
	ui__erase(w->win, w->at[X], w->at[Y], w->size[X], w->size[Y]);
}

static int tabs_key(struct ui *w, int key, int keys)
{
	int v = w->value + (key == UI_KEY_LEFT ? -1 : 1);

	(void)keys;
	if (key != UI_KEY_LEFT && key != UI_KEY_RIGHT)
		return 0;
	if (v >= 0 && page(w, v)) {
		tabs_set(w, v);
		ui__change(w);
	}
	return 1;
}

static void tabs_press(struct ui *w, const struct ui_mouse *m)
{
	struct ui *c;
	int i = 0, tx = w->at[X] + 2;

	if (m->y >= w->at[Y] + TAB_H)
		return;
	for (c = w->first; c; c = c->next, i++) {
		int cw = ui__tw(0, tab_name(c), -1) + 17;

		if (m->x >= tx && m->x < tx + cw && i != w->value) {
			tabs_set(w, i);
			ui__change(w);
			return;
		}
		tx += cw;
	}
}

static const struct ops tabs_ops = {
	.name = "tabs",
	.flags = F_BOX | F_KEYS, .measure = tabs_measure, .place = tabs_place,
	.draw = tabs_draw, .key = tabs_key, .press = tabs_press,
	.set_value = tabs_set,
};

struct ui *ui_tabs(struct ui *in)
{
	return ui__new(in, &tabs_ops, 0);
}

struct ui *ui_tab(struct ui *tabs, const char *title)
{
	struct ui *w = ui__new(tabs, &ui__col_ops, 0);

	ui__wrong(tabs, &tabs_ops, "ui_tab");
	w->text = ui__strdup(title);
	w->edge[X][0] = w->edge[X][1] = w->edge[Y][0] = w->edge[Y][1] = 10;
	w->gap = 6;
	w->hidden = tabs->ops == &tabs_ops && tabs->first != w;
	return w;
}

/* ---- room, and a line ---- */

static const struct ops space_ops = {
	.name = "room", .flags = F_WIDE | F_TALL,
};

void ui_space(struct ui *in)
{
	ui__new(in, &space_ops, 0);
}

static void rule_measure(struct ui *w)
{
	w->want[X] = w->want[Y] = w->least[X] = w->least[Y] = 2;
}

static void rule_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int x = w->at[X], y = w->at[Y];

	if (w->size[X] >= w->size[Y]) {
		ui__fill(wid, C_DKGRAY, x, y, w->size[X], 1);
		ui__fill(wid, C_WHITE, x, y + 1, w->size[X], 1);
	} else {
		ui__fill(wid, C_DKGRAY, x, y, 1, w->size[Y]);
		ui__fill(wid, C_WHITE, x + 1, y, 1, w->size[Y]);
	}
}

/* in a column across it, in a row from top to bottom */
static const struct ops rule_ops = {
	.name = "a line",
	.flags = F_FILL, .measure = rule_measure, .draw = rule_draw,
};
static const struct ops upright_ops = {
	.name = "a line",
	.flags = F_TALL, .measure = rule_measure, .draw = rule_draw,
};

void ui_rule(struct ui *in)
{
	ui__new(in, in->ops == &ui__row_ops ? &upright_ops : &rule_ops, 0);
}

/* ---- what the program can say about it ---- */

void ui_gaps(struct ui *in, int edge, int between)
{
	if (in->ops->flags & F_WIN)
		in = WIN(in)->body;
	in->edge[X][0] = in->edge[X][1] = in->edge[Y][1] = edge;
	in->edge[Y][0] = edge + (in->ops == &group_ops ? TITLE_H : 0);
	if (in->order == ORD_TOOLS) {		/* its lines: one above, two below */
		if (in->edge[Y][0] < 1)
			in->edge[Y][0] = 1;
		if (in->edge[Y][1] < 2)
			in->edge[Y][1] = 2;
	}
	in->gap = between;
	ui__layout(in);
}

void ui_grow(struct ui *w, int s)
{
	w->share = s;
	ui__layout(w);
}

void ui_width(struct ui *w, int pixels)
{
	w->set[X] = pixels;
	ui__layout(w);
}

void ui_height(struct ui *w, int pixels)
{
	w->set[Y] = pixels;
	ui__layout(w);
}

/* ---- drawing ---- */

int ui__still;

/* what is marked, or lies in ex */
void ui__draw_tree(struct ui *w, const struct box *ex)
{
	struct ui *c;

	for (EACH(c, w)) {
		int x = c->at[X], y = c->at[Y];
		int hit = ex && x < ex->x1 && x + c->size[X] > ex->x0 &&
			y < ex->y1 && y + c->size[Y] > ex->y0;

		ui__still = !hit;
		if ((c->dirty || hit) && c->ops->draw && !c->cut)
			c->ops->draw(c);
		c->dirty = 0;
		if (c->ops->flags & F_BOX)
			ui__draw_tree(c, ex);
	}
}
