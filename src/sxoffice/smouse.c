/*
 * smouse.c - the mouse on the slide: selecting, moving and sizing shapes, the
 * caret in their texts, drawing new ones.
 *
 * While something is dragged only its outline moves (ghosts[]), and the shape
 * goes there when the button is let go: a slide full of pictures would take
 * too long to draw at each step.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "slide.h"

static enum {
	M_NONE, M_PRESS, M_MOVE, M_SIZE, M_TURN, M_END, M_BAND, M_DRAW,
	M_SELECT, M_WORDS, M_COLUMN, M_ROW
} doing;
struct pos word0, word1;		/* the word a double click took */
static int px0, py0;			/* where the button went down, pixels */
static int lx, ly, lkeys;		/* and where the pointer was last */
static int target;			/* the shape's number */
static int was_picked;			/* it was, before this click */
static int grip;			/* the handle; or the column, the row */
static int next_geo = -100;
/* what is moved: its box, twips, and the places it can snap to */
static int bx0, by0, bx1, by1;
#define NSNAPS	120
static int snap_x[NSNAPS], snap_y[NSNAPS], nsx, nsy;
static struct shape now_as;		/* its place, while it is dragged */
static int go_x, go_y;

#define NEAR	4			/* pixels */

static int twips(int pixels)
{
	return to_x(pixels) - to_x(0);
}

static struct shape *the_shape(void)
{
	int k = shape_find(sl, target);

	return k < 0 ? NULL : SL->s[k];
}

/* ---------- what is under the pointer ---------- */

static int far_from(int x, int y, int x0, int y0, int x1, int y1)
{
	double dx = x1 - x0, dy = y1 - y0, l = dx * dx + dy * dy, t;

	t = l > 0 ? ((x - x0) * dx + (y - y0) * dy) / l : 0;
	t = t < 0 ? 0 : t > 1 ? 1 : t;
	return (int)hypot(x - x0 - t * dx, y - y0 - t * dy);
}

/* 0: it is not there; 1: in its box, where nothing is; 2: on it; 3: at its edge */
static int on_shape(int k, int px, int py)
{
	const struct shape *s = SL->s[k];
	int x = to_x(px), y = to_y(py), near = twips(NEAR), x0, y0, x1, y1, d;

	if (s->kind == SH_LINE) {
		line_ends(s, &x0, &y0, &x1, &y1);
		return far_from(x, y, x0, y0, x1, y1) <= near + s->wide / 2 ? 2 : 0;
	}
	turn_point(-s->turn, s->x + s->w / 2, s->y + s->h / 2, &x, &y);
	x -= s->x;
	y -= s->y;
	if (x < -near || y < -near || x > s->w + near || y > s->h + near)
		return 0;
	d = x < s->w - x ? x : s->w - x;
	if (y < d) d = y;
	if (s->h - y < d) d = s->h - y;
	if (d <= near)
		return 3;
	if (s->kind != SH_BOX || s->fill.kind != FL_NONE || (s->role && !has_text(s)) ||
	    text_under(k, px, py))
		return 2;
	return 1;
}

static int hit(int px, int py)
{
	int k, i;

	/* the one that is selected, then what is drawn there, then empty boxes */
	for (k = SL->n - 1; k >= 0; k--)
		if (is_picked(SL->s[k]->id) && on_shape(k, px, py) >= 2)
			return k;
	for (i = 2; i > 0; i--)
		for (k = SL->n - 1; k >= 0; k--)
			if (on_shape(k, px, py) >= i)
				return k;
	return -1;
}

static int on_handle(const struct shape *s, int x, int y)
{
	int h, hx, hy;

	for (h = NHANDLES - 1; h >= 0; h--)
		if (handle_at(s, h, &hx, &hy) && abs(x - hx) <= HANDLE && abs(y - hy) <= HANDLE)
			return h;
	return H_NONE;
}

/* the cell under it; for a table that was turned there is none */
static int cell_under(const struct shape *s, int px, int py, int *r, int *c)
{
	int x = to_x(px) - s->x, y = to_y(py) - s->y, k;
	const struct grid *g = s->grid;

	if (x < 0 || y < 0)
		return 0;
	for (k = 0; k < g->cols && x >= g->width[k]; k++)
		x -= g->width[k];
	*c = k < g->cols ? k : g->cols - 1;
	for (k = 0; k < g->rows && y >= g->height[k]; k++)
		y -= g->height[k];
	*r = k < g->rows ? k : g->rows - 1;
	grid_anchor(g, r, c);
	return 1;
}

/* a line between two columns or two rows of a table */
static int border_under(const struct shape *s, int px, int py)
{
	const struct grid *g = s->grid;
	int k, at;

	if (px < from_x(s->x) || px > from_x(s->x + s->w) + 3 || py < from_y(s->y) ||
	    py > from_y(s->y + s->h) + 3)
		return 0;
	for (k = 0, at = s->x; k < g->cols - 1; k++) {
		at += g->width[k];
		if (abs(px - from_x(at)) <= 2) {
			doing = M_COLUMN;
			grip = k;
			return 1;
		}
	}
	for (k = 0, at = s->y; k < g->rows - 1; k++) {
		at += g->height[k];
		if (abs(py - from_y(at)) <= 2) {
			doing = M_ROW;
			grip = k;
			return 1;
		}
	}
	return 0;
}

/* ---------- outlines ---------- */

static void ghost_box(const struct shape *s, int dx, int dy)
{
	struct ghost *g;
	int k;

	if (nghosts == MAXGHOSTS)
		return;
	g = &ghosts[nghosts++];
	if (s->kind == SH_LINE) {
		g->n = 2;
		line_ends(s, &g->x[0], &g->y[0], &g->x[1], &g->y[1]);
	} else {
		g->n = 4;
		for (k = 0; k < 4; k++) {
			g->x[k] = s->x + (k == 1 || k == 2 ? s->w : 0);
			g->y[k] = s->y + (k >= 2 ? s->h : 0);
			turn_point(s->turn, s->x + s->w / 2, s->y + s->h / 2, &g->x[k], &g->y[k]);
		}
	}
	for (k = 0; k < g->n; k++) {
		g->x[k] += dx;
		g->y[k] += dy;
	}
}

static void ghost_rect(int x0, int y0, int x1, int y1)
{
	struct shape s = { .kind = SH_BOX };

	s.x = x0 < x1 ? x0 : x1;
	s.y = y0 < y1 ? y0 : y1;
	s.w = abs(x1 - x0);
	s.h = abs(y1 - y0);
	ghost_box(&s, 0, 0);
}

/* ---------- moving ---------- */

static void add_snap(int *t, int *n, int v)
{
	if (*n < NSNAPS)
		t[(*n)++] = v;
}

static void find_snaps(void)
{
	int k, x0, y0, x1, y1;

	nsx = nsy = 0;
	add_snap(snap_x, &nsx, 0);
	add_snap(snap_x, &nsx, deck.w / 2);
	add_snap(snap_x, &nsx, deck.w);
	add_snap(snap_y, &nsy, 0);
	add_snap(snap_y, &nsy, deck.h / 2);
	add_snap(snap_y, &nsy, deck.h);
	for (k = 0; k < SL->n; k++) {
		if (is_picked(SL->s[k]->id) || SL->s[k]->kind == SH_LINE)
			continue;
		shape_box(SL->s[k], &x0, &y0, &x1, &y1);
		add_snap(snap_x, &nsx, x0);
		add_snap(snap_x, &nsx, x1);
		add_snap(snap_x, &nsx, (x0 + x1) / 2);
		add_snap(snap_y, &nsy, y0);
		add_snap(snap_y, &nsy, y1);
		add_snap(snap_y, &nsy, (y0 + y1) / 2);
	}
}

/* how far v is from the nearest place, if that is near; best: the least so far */
static void try_snap(const int *t, int n, int v, int *best)
{
	int i;

	for (i = 0; i < n; i++)
		if (abs(t[i] - v) < abs(*best))
			*best = t[i] - v;
}

static int snap(const int *t, int n, int a, int b, int all)
{
	int none = twips(NEAR) + 1, best = none;

	try_snap(t, n, a, &best);
	if (all) {
		try_snap(t, n, b, &best);
		try_snap(t, n, (a + b) / 2, &best);
	}
	return best == none ? 0 : best;
}

static void move_to(int x, int y, int keys)
{
	int k;

	go_x = twips(x - px0);
	go_y = twips(y - py0);
	if (keys & UI_SHIFT) {
		if (abs(go_x) > abs(go_y))
			go_y = 0;
		else
			go_x = 0;
	}
	if (go_x)
		go_x += snap(snap_x, nsx, bx0 + go_x, bx1 + go_x, 1);
	if (go_y)
		go_y += snap(snap_y, nsy, by0 + go_y, by1 + go_y, 1);
	nghosts = 0;
	if (npicks > MAXGHOSTS)
		ghost_rect(bx0 + go_x, by0 + go_y, bx1 + go_x, by1 + go_y);
	else
		for (k = 0; k < SL->n; k++)
			if (is_picked(SL->s[k]->id))
				ghost_box(SL->s[k], go_x, go_y);
}

static void start_move(void)
{
	int k, x0, y0, x1, y1;

	bx0 = by0 = 1 << 28;
	bx1 = by1 = -bx0;
	for (k = 0; k < SL->n; k++) {
		if (!is_picked(SL->s[k]->id))
			continue;
		shape_box(SL->s[k], &x0, &y0, &x1, &y1);
		if (x0 < bx0) bx0 = x0;
		if (y0 < by0) by0 = y0;
		if (x1 > bx1) bx1 = x1;
		if (y1 > by1) by1 = y1;
	}
	find_snaps();
	doing = M_MOVE;
}

/* ---------- sizing ---------- */

static void size_to(int px, int py, int keys)
{
	const struct shape *s = the_shape();
	static const signed char side[8][2] = {
		{ -1, -1 }, { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 }
	};
	int x = to_x(px), y = to_y(py), cx, cy, x0, y0, x1, y1, h = grip, keep;

	if (!s)
		return;
	if (!s->turn) {
		x += snap(snap_x, nsx, x, x, 0);
		y += snap(snap_y, nsy, y, y, 0);
	}
	cx = s->x + s->w / 2;
	cy = s->y + s->h / 2;
	turn_point(-s->turn, cx, cy, &x, &y);
	x0 = s->x;
	y0 = s->y;
	x1 = x0 + s->w;
	y1 = y0 + s->h;
	if (side[h][0] < 0) x0 = x < x1 - 60 ? x : x1 - 60;
	if (side[h][0] > 0) x1 = x > x0 + 60 ? x : x0 + 60;
	if (side[h][1] < 0) y0 = y < y1 - 60 ? y : y1 - 60;
	if (side[h][1] > 0) y1 = y > y0 + 60 ? y : y0 + 60;
	keep = (s->kind == SH_PICT) != ((keys & UI_SHIFT) != 0);
	if (keep && side[h][0] && side[h][1] && s->w > 0 && s->h > 0) {
		int w = x1 - x0, hh = y1 - y0;

		if ((long long)w * s->h > (long long)hh * s->w)
			hh = (int)((long long)w * s->h / s->w);
		else
			w = (int)((long long)hh * s->w / s->h);
		if (side[h][0] < 0) x0 = x1 - w; else x1 = x0 + w;
		if (side[h][1] < 0) y0 = y1 - hh; else y1 = y0 + hh;
	}
	/* it turns around another middle now */
	x = (x0 + x1) / 2;
	y = (y0 + y1) / 2;
	turn_point(s->turn, cx, cy, &x, &y);
	now_as = *s;
	now_as.w = x1 - x0;
	now_as.h = y1 - y0;
	now_as.x = x - now_as.w / 2;
	now_as.y = y - now_as.h / 2;
	nghosts = 0;
	ghost_box(&now_as, 0, 0);
}

static void turn_to(int px, int py, int keys)
{
	const struct shape *s = the_shape();
	int cx, cy, d;
	char t[20];

	if (!s)
		return;
	cx = s->x + s->w / 2;
	cy = s->y + s->h / 2;
	d = (int)lround(atan2(to_x(px) - cx, cy - to_y(py)) * 180 / M_PI);
	if (from_y(s->y) - from_y(0) < TURN_AT && !s->turn && py0 > from_y(cy))
		d += 180;			/* that handle stands below */
	d = (d + 720) % 360;
	if (keys & UI_SHIFT)
		d = (d + 7) / 15 * 15 % 360;
	else if ((d + 3) % 90 <= 6)
		d = (d + 3) / 90 * 90 % 360;
	now_as = *s;
	now_as.turn = d;
	nghosts = 0;
	ghost_box(&now_as, 0, 0);
	snprintf(t, sizeof(t), "%d degrees", d);
	tell(t);
}

/* a line from one place to another */
static void line_as(struct shape *s, int x0, int y0, int x1, int y1)
{
	s->turn = 0;
	s->x = x0 < x1 ? x0 : x1;
	s->y = y0 < y1 ? y0 : y1;
	s->w = abs(x1 - x0);
	s->h = abs(y1 - y0);
	s->fliph = x1 < x0;
	s->flipv = y1 < y0;
}

/* level, upright, or half way between */
static void straight(int x0, int y0, int *x, int *y)
{
	int dx = *x - x0, dy = *y - y0;

	if (abs(dx) > 2 * abs(dy))
		*y = y0;
	else if (abs(dy) > 2 * abs(dx))
		*x = x0;
	else
		*y = y0 + (dy < 0 ? -abs(dx) : abs(dx));
}

static void end_to(int px, int py, int keys)
{
	const struct shape *s = the_shape();
	int x0, y0, x1, y1, x = to_x(px), y = to_y(py);

	if (!s)
		return;
	line_ends(s, &x0, &y0, &x1, &y1);
	x += snap(snap_x, nsx, x, x, 0);
	y += snap(snap_y, nsy, y, y, 0);
	now_as = *s;
	if (grip == H_NW) {
		if (keys & UI_SHIFT)
			straight(x1, y1, &x, &y);
		line_as(&now_as, x, y, x1, y1);
	} else {
		if (keys & UI_SHIFT)
			straight(x0, y0, &x, &y);
		line_as(&now_as, x0, y0, x, y);
	}
	nghosts = 0;
	ghost_box(&now_as, 0, 0);
}

static void border_to(int px, int py)
{
	const struct shape *s = the_shape();
	int k, at;

	if (!s || !s->grid)
		return;
	nghosts = 0;
	if (doing == M_COLUMN) {
		for (at = s->x, k = 0; k < grip; k++)
			at += s->grid->width[k];
		k = at + s->grid->width[grip] + s->grid->width[grip + 1] - 150;
		go_x = to_x(px);
		if (go_x > k) go_x = k;
		if (go_x < at + 150) go_x = at + 150;
		now_as = (struct shape){ .kind = SH_LINE, .x = go_x, .y = s->y, .h = s->h };
		go_x -= at;
	} else {
		for (at = s->y, k = 0; k < grip; k++)
			at += s->grid->height[k];
		go_y = to_y(py);
		if (go_y < at + 150) go_y = at + 150;
		now_as = (struct shape){ .kind = SH_LINE, .x = s->x, .y = go_y, .w = s->w };
		go_y -= at;
	}
	ghost_box(&now_as, 0, 0);
}

/* ---------- drawing new ones ---------- */

void draw_next(int geo)
{
	text_close();
	next_geo = geo;
	say(geo == -1 ? "Click, or drag it open" : "Drag it open");
	slide_refresh();
}

int drawing_next(void)
{
	return next_geo != -100;
}

static void draw_to(int px, int py, int keys)
{
	int x0 = to_x(px0), y0 = to_y(py0), x = to_x(px), y = to_y(py);

	nghosts = 0;
	if (next_geo <= -2) {
		if (keys & UI_SHIFT)
			straight(x0, y0, &x, &y);
		now_as = (struct shape){ .kind = SH_LINE };
		line_as(&now_as, x0, y0, x, y);
		ghost_box(&now_as, 0, 0);
		return;
	}
	x += snap(snap_x, nsx, x, x, 0);
	y += snap(snap_y, nsy, y, y, 0);
	if ((keys & UI_SHIFT) && next_geo >= 0) {
		int d = abs(x - x0) > abs(y - y0) ? abs(x - x0) : abs(y - y0);

		x = x < x0 ? x0 - d : x0 + d;
		y = y < y0 ? y0 - d : y0 + d;
	}
	now_as = (struct shape){ .kind = SH_BOX };
	now_as.x = x < x0 ? x : x0;
	now_as.y = y < y0 ? y : y0;
	now_as.w = abs(x - x0);
	now_as.h = abs(y - y0);
	ghost_box(&now_as, 0, 0);
}

/* it is there now; no place given: around x, y, as big as usual */
static void drawn(int sized, int x, int y)
{
	int geo = next_geo, w = deck.w / 5, h = deck.w / 7;
	struct shape *s;

	next_geo = -100;
	unsay();
	if (geo == -1) {
		if (sized)
			insert_text(now_as.x, now_as.y, now_as.w);
		else
			insert_text(x, y - 250, x + deck.w * 4 / 10 > deck.w && x < deck.w - 600 ?
				    deck.w - x : deck.w * 4 / 10);
		return;
	}
	deck_step(0);
	if (geo <= -2) {
		s = shape_new(SH_LINE);
		s->line = deck.m[SL->master]->text;
		s->wide = 30;
		s->arrow[1] = geo == -3;
		if (sized) {
			line_as(s, now_as.fliph ? now_as.x + now_as.w : now_as.x,
				now_as.flipv ? now_as.y + now_as.h : now_as.y,
				now_as.fliph ? now_as.x : now_as.x + now_as.w,
				now_as.flipv ? now_as.y : now_as.y + now_as.h);
		} else {
			line_as(s, x - w / 2, y, x + w / 2, y);
		}
	} else {
		s = new_box(geo);
		if (!sized && (geo == G_OVAL || geo == G_STAR || geo == G_DONUT || geo == G_PLUS ||
			       geo == G_HEART || geo == G_DIAMOND || geo == G_OCTAGON))
			w = h;
		s->x = sized ? now_as.x : x - w / 2;
		s->y = sized ? now_as.y : y - h / 2;
		s->w = sized ? now_as.w : w;
		s->h = sized ? now_as.h : h;
	}
	add_shape(s);
	changed_deck();
}

void draw_here(void)
{
	mouse_stop();
	drawn(0, next_geo == -1 ? deck.w * 3 / 10 : deck.w / 2, deck.h / 2);
}

/* ---------- the caret ---------- */

static void text_to(int x, int y)
{
	int end;
	struct pos p = text_at(x, y, &end), a, b;

	if (doing == M_WORDS) {
		text_word(p, &a, &b);
		if (pos_cmp(a, word0) < 0) {
			mark = word1;
			p = a;
		} else {
			mark = word0;
			p = pos_cmp(b, word1) > 0 ? b : word1;
		}
		end = 0;
	}
	if (!pos_cmp(p, caret) && end == caret_end)
		return;
	caret = p;
	caret_end = end;
	moved(0);
}

static void put_down(int x, int y, const struct ui_mouse *m)
{
	int end;
	struct pos p;

	edit_stop();
	typing = -1;
	p = text_at(x, y, &end);
	if (m->clicks == 2) {
		text_word(p, &word0, &word1);
		mark = word0;
		caret = word1;
		caret_end = 0;
		doing = M_WORDS;
	} else if (m->clicks >= 3) {
		mark = POS(p.p, 0);
		caret = p.p + 1 < ST.n ? POS(p.p + 1, 0) : POS(p.p, ST.p[p.p]->n);
		caret_end = 0;
		doing = M_NONE;
	} else {
		caret = p;
		caret_end = end;
		if (!(m->keys & UI_SHIFT))
			mark = p;
		doing = M_SELECT;
	}
	moved(0);
}

static void open_at(int k, int x, int y)
{
	struct shape *s = SL->s[k];
	int r = -1, c = 0, end;

	if (s->kind == SH_TABLE)
		cell_under(s, x, y, &r, &c);
	else if (!may_text(s))
		return;
	text_open(k, r, c);
	caret = mark = text_at(x, y, &end);
	caret_end = end;
	moved(0);
}

/* ---------- press, drag, let go ---------- */

static void drag_to(int x, int y, int keys)
{
	switch (doing) {
	case M_SELECT:
	case M_WORDS:
		text_to(x, y);
		return;
	case M_PRESS:
		if (abs(x - px0) < 4 && abs(y - py0) < 4)
			return;
		start_move();
		/* fall through */
	case M_MOVE:
		move_to(x, y, keys);
		break;
	case M_SIZE:
		size_to(x, y, keys);
		break;
	case M_TURN:
		turn_to(x, y, keys);
		break;
	case M_END:
		end_to(x, y, keys);
		break;
	case M_BAND:
		nghosts = 0;
		ghost_rect(to_x(px0), to_y(py0), to_x(x), to_y(y));
		break;
	case M_DRAW:
		if (nghosts || abs(x - px0) >= 4 || abs(y - py0) >= 4)
			draw_to(x, y, keys);
		break;
	case M_COLUMN:
	case M_ROW:
		border_to(x, y);
		break;
	default:
		return;
	}
	slide_refresh();
}

/* the mouse is held outside, and the slide is bigger than the window */
static void drag_on(struct ui *w)
{
	int sx = ui_scroll_x(view), sy = ui_scroll_y(view), ox = sx, oy = sy;

	(void)w;
	if (doing == M_NONE || !view_zoom)
		return;
	if (lx < sx) sx -= 24;
	else if (lx > sx + ui_width_of(view)) sx += 24;
	if (ly < sy) sy -= 24;
	else if (ly > sy + ui_height_of(view)) sy += 24;
	ui_scroll_to(view, sx, sy);
	sx = ui_scroll_x(view);
	sy = ui_scroll_y(view);
	if (sx == ox && sy == oy)
		return;
	lx += sx - ox;
	ly += sy - oy;
	drag_to(lx, ly, lkeys);
	ui_after(80, drag_on, view);
}

static void press(const struct ui_mouse *m)
{
	int k, r, c, open, o, x = m->x, y = m->y;
	struct shape *s;

	px0 = x;
	py0 = y;
	doing = M_NONE;
	if (drawing_next()) {
		find_snaps();
		doing = M_DRAW;
		return;
	}
	open = text_shape();
	k = open >= 0 ? open : pick_one();
	if (k >= 0) {
		s = SL->s[k];
		target = s->id;
		grip = on_handle(s, x, y);
		if (grip != H_NONE) {
			doing = grip == H_TURN ? M_TURN : s->kind == SH_LINE ? M_END : M_SIZE;
			find_snaps();
			return;
		}
		if (s->kind == SH_TABLE && border_under(s, x, y))
			return;
	}
	if (open >= 0) {
		s = SL->s[open];
		o = on_shape(open, x, y);
		if (o == 1 || o == 2) {
			if (text_cell(&r, &c)) {
				int nr = r, nc = c;

				cell_under(s, x, y, &nr, &nc);
				if (nr != r || nc != c)
					open_at(open, x, y);
			}
			put_down(x, y, m);
			return;
		}
	}
	k = hit(x, y);
	target = k < 0 ? 0 : SL->s[k]->id;
	text_close();
	k = target ? shape_find(sl, target) : -1;
	if (k < 0) {
		if (!(m->keys & UI_SHIFT))
			pick_none();
		doing = M_BAND;
		moved(0);
		return;
	}
	was_picked = is_picked(target);
	if (m->clicks == 2 && !(m->keys & UI_SHIFT)) {
		pick(target, 0);
		open_at(k, x, y);
		if (text_on())
			put_down(x, y, m);
		return;
	}
	if (m->keys & UI_SHIFT) {
		if (was_picked)
			pick_not(target);
		else
			pick(target, 1);
		if (is_picked(target))
			doing = M_PRESS;
	} else {
		if (!was_picked)
			pick(target, 0);
		doing = M_PRESS;
	}
	moved(0);
}

/* what lies in the box that was drawn open is selected */
static void take_band(int x, int y)
{
	int x0 = to_x(px0 < x ? px0 : x), x1 = to_x(px0 < x ? x : px0);
	int y0 = to_y(py0 < y ? py0 : y), y1 = to_y(py0 < y ? y : py0), k, a, b, c, d;

	for (k = 0; k < SL->n; k++) {
		shape_box(SL->s[k], &a, &b, &c, &d);
		if (a >= x0 && c <= x1 && b >= y0 && d <= y1)
			pick(SL->s[k]->id, 1);
	}
}

static void take_place(void)		/* the shape is as now_as says */
{
	int k = shape_find(sl, target), on = text_on();
	struct shape *s;

	if (k < 0)
		return;
	if (on)
		text_pause();
	deck_step(0);
	s = own_shape(sl, k);
	if (s->kind == SH_LINE) {
		line_as(s, 0, 0, 0, 0);
		s->x = now_as.x;
		s->y = now_as.y;
		s->w = now_as.w;
		s->h = now_as.h;
		s->fliph = now_as.fliph;
		s->flipv = now_as.flipv;
	} else {
		if (now_as.w != s->w || now_as.h != s->h)
			shape_place(s, now_as.x, now_as.y, now_as.w, now_as.h);
		s->turn = now_as.turn;
	}
	if (on)
		text_resume();
	changed_deck();
}

static void take_border(void)
{
	int k = shape_find(sl, target), on = text_on(), d;
	struct shape *s;
	struct grid *g;

	if (k < 0)
		return;
	if (on)
		text_pause();
	deck_step(0);
	s = own_shape(sl, k);
	g = own_grid(s);
	if (doing == M_COLUMN) {
		d = go_x - g->width[grip];
		g->width[grip] += d;
		g->width[grip + 1] -= d;
	} else {
		g->height[grip] = go_y;
	}
	s->h = grid_fit(g, sl + 1);
	if (on)
		text_resume();
	changed_deck();
}

static void let_go(const struct ui_mouse *m)
{
	int did = doing, k, had = nghosts;
	struct shape *s;

	nghosts = 0;
	switch (did) {
	case M_MOVE:
		if (!go_x && !go_y)
			break;
		if (m->keys & UI_CTRL) {
			do_duplicate();
			/* the copies stand a little beside their originals */
			for (k = 0; k < SL->n && !is_picked(SL->s[k]->id); k++)
				;
			if (k < SL->n) {
				int x0 = 1 << 28, y0 = x0, a, b, c, d;

				for (; k < SL->n; k++)
					if (is_picked(SL->s[k]->id)) {
						shape_box(SL->s[k], &a, &b, &c, &d);
						if (a < x0) x0 = a;
						if (b < y0) y0 = b;
					}
				go_x += bx0 - x0;
				go_y += by0 - y0;
				for (k = 0; k < SL->n; k++)
					if (is_picked(SL->s[k]->id)) {
						s = own_shape(sl, k);
						s->x += go_x;
						s->y += go_y;
					}
				changed_deck();
			}
		} else {
			do_move(go_x, go_y);
			deck_stop();
		}
		break;
	case M_SIZE:
	case M_TURN:
	case M_END:
		if (had)
			take_place();
		moved(0);
		break;
	case M_COLUMN:
	case M_ROW:
		if (had) {
			take_border();
		} else if ((k = shape_find(sl, target)) >= 0) {
			doing = M_NONE;
			open_at(k, px0, py0);
			return;
		}
		break;
	case M_BAND:
		if (had)
			take_band(m->x, m->y);
		moved(0);
		break;
	case M_DRAW:
		drawn(had, to_x(m->x), to_y(m->y));
		break;
	case M_PRESS:
		k = shape_find(sl, target);
		if (k < 0 || (m->keys & UI_SHIFT))
			break;
		s = SL->s[k];
		/* a click on letters puts the caret there; one on a group only when
		 * it was selected before */
		if ((!s->group || was_picked) &&
		    ((s->kind == SH_TABLE && on_shape(k, px0, py0) < 3) ||
		     (s->kind == SH_BOX && (text_under(k, px0, py0) ||
					    (s->role && !has_text(s) && on_shape(k, px0, py0) < 3))))) {
			pick(target, 0);
			open_at(k, px0, py0);
		} else if (was_picked && npicks > 1) {
			pick(target, 0);
		}
		moved(0);
		break;
	default:
		break;
	}
	doing = M_NONE;
	slide_refresh();
}

void mouse_stop(void)
{
	if (doing == M_NONE && !nghosts)
		return;
	doing = M_NONE;
	nghosts = 0;
}

void slide_mouse(struct ui *w, const struct ui_mouse *m)
{
	(void)w;
	if (m->what == UI_WHEEL) {
		if (m->keys & UI_CTRL)
			zoom_step(-m->wheel);
		else if (doing == M_NONE && sl + m->wheel >= 0 && sl + m->wheel < deck.n)
			go_slide(sl + m->wheel);
		return;
	}
	lx = m->x;
	ly = m->y;
	lkeys = m->keys;
	if (m->what == UI_PRESS) {
		if (is_saying() && !drawing_next())
			unsay();
		if (m->button == 1) {
			press(m);
		} else if (m->button == 2) {	/* the menu is for what is there */
			int k = hit(m->x, m->y), id = k < 0 ? 0 : SL->s[k]->id;

			mouse_stop();
			if (text_on() && k == text_shape()) {
				struct pos a, b, p;
				int end;

				p = text_at(m->x, m->y, &end);
				if (!selected(&a, &b) || pos_cmp(p, a) < 0 || pos_cmp(p, b) > 0) {
					caret = mark = p;
					caret_end = end;
				}
			} else {
				text_close();
				if (!id)
					pick_none();
				else if (!is_picked(id))
					pick(id, 0);
			}
			moved(0);
		}
	} else if (m->what == UI_DRAG) {
		drag_to(m->x, m->y, m->keys);
		if (view_zoom)
			ui_after(80, drag_on, view);
	} else if (m->what == UI_RELEASE) {
		let_go(m);
	}
}
