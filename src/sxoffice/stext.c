/*
 * stext.c - the text of a shape, or of a table's cell, while the caret is in
 * it, and finding.
 *
 * The Word Processor's commands (wedit.c) work on story[BODY]. Opening a text
 * puts its paragraphs there. The first change makes a step of undo and a copy
 * of the shape, and from then on the shape has no paragraphs of its own but
 * looks at the story's: whoever draws or saves the shape sees what is typed.
 * text_close() gives them to it.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "slide.h"

static struct {
	int on;
	int slide, id, r, c;		/* slide: its id; r -1: no table */
	int looks_on;			/* the shape looks at the story */
	int stepped;			/* the step of undo is there already */
	int quiet;			/* several texts, one after the other */
	int letters;			/* how much there was the last time */
} open = { .r = -1 };
static struct {
	int on, id, r, c, end;
	struct pos caret, mark;
} pause;
static int goal = -1;			/* going up and down keeps this place */

int text_on(void)
{
	return open.on;
}

int text_shape(void)
{
	return open.on ? shape_find(sl, open.id) : -1;
}

int text_cell(int *r, int *c)
{
	*r = open.r;
	*c = open.c;
	return open.on && open.r >= 0;
}

static struct story *story_of(struct shape *s)
{
	return open.r < 0 ? &s->t : &GCELL(s->grid, open.r, open.c).t;
}

const struct story *text_story(void)
{
	int k = text_shape();

	return k < 0 ? NULL : story_of(SL->s[k]);
}

int may_text(const struct shape *s)
{
	return s->kind == SH_BOX;
}

int has_text(const struct shape *s)
{
	return s->kind == SH_BOX && (s->t.n > 1 || (s->t.n && s->t.p[0]->n));
}

/* ---------- open and close ---------- */

void text_open(int k, int r, int c)
{
	struct shape *s = SL->s[k];

	if (open.on)
		text_close();
	if (s->kind == SH_TABLE) {
		if (r < 0 || r >= s->grid->rows || c < 0 || c >= s->grid->cols)
			r = c = 0;
		grid_anchor(s->grid, &r, &c);
	} else if (!may_text(s)) {
		return;
	} else {
		r = -1;
	}
	memset(&open, 0, sizeof(open));
	open.on = 1;
	open.id = s->id;
	open.slide = SL->id;
	open.r = r;
	open.c = c;
	if (r < 0)
		holder_text(SL, s);
	else if (!story_of(s)->n)
		story_add(story_of(s), plain_para(SL->master, 0));
	doc_text(story_of(s));
	put_caret(POS(ST.n - 1, ST.p[ST.n - 1]->n));
	goal = -1;
	nghosts = 0;
}

void text_goes_on(void)
{
	open.stepped = 1;
}

/* the shape looks at what is in the story now */
static void look_at_it(void)
{
	int k = text_shape();
	struct shape *s;
	struct story *t;

	if (k < 0)
		return;
	if (!open.looks_on) {
		if (!open.stepped)
			deck_step(0);
		s = own_shape(sl, k);
		if (open.r >= 0)
			own_grid(s);
		story_free(story_of(s));
		open.looks_on = 1;
	} else {
		s = SL->s[k];
	}
	t = story_of(s);
	t->p = ST.p;
	t->n = ST.n;
	t->cap = 0;
	deck_touch(sl);
	deck_changed = 1;
	if (open.r >= 0)
		return;
	/* The letters get smaller until it fits, and bigger again: from the scale
	 * that it had, for each try lays all of it out again. */
	if (s->shrink) {
		static const uchar step[] = { 100, 92, 85, 78, 70, 62, 54, 46, 38, 30, 25 };
		int i, was = s->scale, n = 0;

		for (i = 0; i < ST.n; i++)
			n += ST.p[i]->n + 20;
		for (i = 0; i < 10 && step[i] > was && was; i++)
			;
		while (i > 0 && n < open.letters) {
			s->scale = step[i - 1];
			if (text_fit(s, sl + 1) > s->h)
				break;
			i--;
		}
		open.letters = n;
		for (;; i++) {
			s->scale = step[i];
			if (i == 10 || text_fit(s, sl + 1) <= s->h)
				break;
		}
	}
	if (s->grow && !s->turn) {
		int h = text_fit(s, sl + 1);

		if (h > s->h || (s->fill.kind == FL_NONE && s->line == NO_COLOUR && !s->role))
			s->h = h;
	}
}

void text_close(void)
{
	int k = text_shape(), empty;
	struct shape *s;

	if (!open.on)
		return;
	edit_stop();
	if (k >= 0) {
		s = SL->s[k];
		empty = ST.n == 1 && !ST.p[0]->n;
		if (open.looks_on) {
			struct story t;

			story_share(&t, &ST);
			*story_of(s) = t;
			s->scale = 0;
		}
		/* a text box without a text is nothing at all */
		if (open.r < 0 && empty && !s->role && s->fill.kind == FL_NONE &&
		    s->line == NO_COLOUR) {
			if (!open.looks_on && !open.stepped)
				deck_step(0);
			pick_not(s->id);
			take_shape(sl, k);
		} else if (open.looks_on && !open.stepped && !can_undo(0)) {
			deck_drop();		/* all of it was taken back */
		}
	}
	open.on = 0;
	open.r = -1;
	doc_text(NULL);
	caret = mark = POS(0, 0);
	typing = -1;
}

void text_pause(void)
{
	pause.on = open.on;
	pause.id = open.id;
	pause.r = open.r;
	pause.c = open.c;
	pause.caret = caret;
	pause.mark = mark;
	pause.end = caret_end;
	text_close();
}

static struct pos inside(struct pos p)
{
	if (p.p >= ST.n)
		p = POS(ST.n - 1, 1 << 20);
	if (p.i > ST.p[p.p]->n)
		p.i = ST.p[p.p]->n;
	return p;
}

void text_resume(void)
{
	int k = pause.on ? shape_find(sl, pause.id) : -1;

	pause.on = 0;
	if (k < 0)
		return;
	text_open(k, pause.r, pause.c);
	caret = inside(pause.caret);
	mark = inside(pause.mark);
	caret_end = pause.end;
}

/* ---------- what wedit.c tells ---------- */

void changed(void)
{
	if (!open.on)
		return;
	look_at_it();
	if (!open.quiet)
		moved(1);
}

void edit_story(int st)			/* there are no headers here */
{
	(void)st;
}

void insert_break(void)
{
}

/* ---------- several texts at once ---------- */

/* do it with what is selected in the open text, or with all the text of the
 * shapes that are selected */
static void each_text(void (*f)(void))
{
	int k, i, had = 0;

	if (open.on) {
		f();
		return;
	}
	for (k = 0; k < SL->n; k++) {
		struct shape *s = SL->s[k];
		int cells = s->kind == SH_TABLE ? s->grid->rows * s->grid->cols : 1;

		if (!is_picked(s->id) || (!may_text(s) && s->kind != SH_TABLE))
			continue;
		if (!had++)
			deck_step(0);
		for (i = 0; i < cells; i++) {
			int c = 0;

			s = SL->s[k];
			if (s->kind == SH_TABLE) {
				c = s->grid->cols;
				if (!s->grid->cell[i].cs)
					continue;
			}
			text_open(k, c ? i / c : -1, c ? i % c : 0);
			open.stepped = 1;
			open.quiet = 1;
			mark = POS(0, 0);
			f();
			/* a text box that is empty stays here */
			open.stepped = 1;
			if (ST.n == 1 && !ST.p[0]->n && open.looks_on) {
				struct story t;

				story_share(&t, &ST);
				*story_of(SL->s[k]) = t;
				open.on = 0;
				doc_text(NULL);
			} else {
				text_close();
			}
		}
	}
	if (had)
		changed_deck();
}

static struct look the_look;
static struct par the_par;
static int the_mask, the_kind, the_fmt, the_start, the_d;

static void f_look(void)
{
	if (!open.quiet) {
		look_sel(the_mask, &the_look);
		return;
	}
	/* an empty paragraph keeps the look for what is typed there */
	edit_begin(E_OTHER, caret, mark);
	ed_look(mark, caret, the_mask, &the_look);
	edit_end(caret, mark);
	changed();
}

static void f_pars(void)
{
	pars_sel(the_mask, &the_par);
}

static void f_plain(void)
{
	plain_sel();
}

void set_look(int mask, const struct look *l)
{
	the_mask = mask;
	the_look = *l;
	each_text(f_look);
}

void set_pars(int mask, const struct par *p)
{
	the_mask = mask;
	the_par = *p;
	each_text(f_pars);
}

void do_plain(void)
{
	each_text(f_plain);
}

/* the first text that is meant */
static const struct para *first_para(void)
{
	const struct shape *s = pick_first();
	const struct story *t = !s ? NULL : s->kind == SH_TABLE ? &s->grid->cell[0].t : &s->t;

	return t && t->n ? t->p[0] : NULL;
}

void look_here(struct look *l)
{
	const struct para *p;

	if (open.on) {
		look_sel_here(l);
		return;
	}
	p = first_para();
	*l = p ? looks[p->r[0].look] : deck.m[SL->master]->body.v[0].l;
}

void par_here(struct par *o)
{
	const struct para *p = open.on ? NULL : first_para();
	int a, b;

	if (open.on) {
		paras(&a, &b);
		p = ST.p[a];
	}
	*o = p ? pars[p->par] : deck.m[SL->master]->body.v[0].p;
}

/* how the master has a paragraph of this shape */
static const struct level_look *master_look(int level)
{
	int k = text_shape();
	const struct holder *h = k < 0 || open.r >= 0 ? NULL : holder_of(SL, SL->s[k]);

	if (!h)
		return NULL;
	if (h == &deck.m[SL->master]->title || h == &deck.m[SL->master]->big)
		level = 0;
	return &h->v[level > 4 ? 4 : level];
}

struct look plain_look(int i)
{
	const struct level_look *v = master_look(pars[ST.p[i]->par].level);
	struct look l;
	struct para *p;

	if (v)
		return v->l;
	p = plain_para(SL->master, open.r < 0 && SL->s[text_shape()]->fill.kind != FL_NONE);
	l = looks[p->r[0].look];
	para_free(p);
	return l;
}

/* ---------- lists ---------- */

static void f_list(void)
{
	int a, b, i;

	paras(&a, &b);
	edit_begin(E_OTHER, caret, mark);
	for (i = a; i <= b; i++) {
		struct par w = pars[ST.p[i]->par];
		const struct level_look *v = master_look(w.level);
		int size = looks[ST.p[i]->r[0].look].size, room;

		if (!the_kind) {
			if (!w.list)
				continue;
			w.list = w.fmt = w.num = w.start = 0;
			w.left += w.first;
			w.first = 0;
			if (w.left < 0)
				w.left = 0;
		} else {
			if (!w.list) {
				/* as the master has it, or room for the sign */
				room = size * 10 * 3 / 4;
				if (v && v->p.list) {
					w.left = v->p.left;
					w.first = v->p.first;
				} else {
					w.left += room < 360 ? 360 : room;
					w.first = -(room < 360 ? 360 : room);
				}
			}
			w.list = the_kind;
			w.fmt = the_fmt;
			w.num = the_kind == N_NUMBER ? 2 : 1;
			w.start = i == a ? the_start : 0;
		}
		ed_par(i, i, P_LIST | P_LEVEL | P_LEFT | P_FIRST, &w);
	}
	edit_end(caret, mark);
	changed();
}

void set_list(int kind, int fmt, int start)
{
	the_kind = kind;
	the_fmt = fmt;
	the_start = start;
	each_text(f_list);
}

/* A level more or less: in a text of the layout it then looks as the master
 * says, where it looked so before. */
static void f_level(void)
{
	int a, b, i, k;

	paras(&a, &b);
	edit_begin(E_OTHER, caret, mark);
	for (i = a; i <= b; i++) {
		struct par w = pars[ST.p[i]->par];
		int to = w.level + the_d;
		const struct level_look *o, *n;

		if (to < 0 || to > 4)
			continue;
		o = master_look(w.level);
		n = master_look(to);
		w.level = to;
		if (o && n) {
			struct par was = pars[ST.p[i]->par];
			struct para *p;

			w.left += n->p.left - o->p.left;
			if (was.first == o->p.first)
				w.first = n->p.first;
			if (was.before == o->p.before)
				w.before = n->p.before;
			if (was.list && was.list == o->p.list && was.fmt == o->p.fmt)
				w.fmt = n->p.fmt;
			ed_par(i, i, P_LIST | P_LEVEL | P_LEFT | P_FIRST | P_BEFORE, &w);
			p = own(i);
			for (k = 0; k < p->nr; k++) {
				struct look l = looks[p->r[k].look];

				if (l.size == o->l.size)
					l.size = n->l.size;
				if (l.colour == o->l.colour)
					l.colour = n->l.colour;
				p->r[k].look = look_id(&l);
			}
			continue;
		}
		w.left += the_d * 540;
		if (w.left + (w.first < 0 ? w.first : 0) < 0)
			w.left = w.first < 0 ? -w.first : 0;
		ed_par(i, i, P_LIST | P_LEVEL | P_LEFT, &w);
	}
	edit_end(caret, mark);
	changed();
}

void list_level(int d)
{
	the_d = d;
	each_text(f_level);
}

/* ---------- places ---------- */

/* where the text begins, before it is turned: PT */
static struct shape *text_from(int *x, int *y)
{
	int k = text_shape();
	struct shape *s;

	if (k < 0)
		return NULL;
	s = SL->s[k];
	if (open.r >= 0) {
		s->h = grid_fit(s->grid, sl + 1);
		cell_text(s, open.r, open.c, x, y);
	} else {
		text_place(s, sl + 1, x, y);
		lay_scale = s->scale;
	}
	px_mul = (int)((((long long)slide_wide() << 28) + deck.w * TWIP / 2) / (deck.w * TWIP));
	text_x = 0;
	return s;
}

static int beam_at(int *x, int *y0, int *y1, struct shape **s)
{
	int ox, oy, l, i;
	struct para *p;

	*s = text_from(&ox, &oy);
	if (!*s)
		return 0;
	p = ST.p[caret.p];
	l = line_of(p, caret.i, caret_end);
	*y0 = px(oy + p->l[l].y);
	*y1 = *y0 + px(p->l[l].h);
	place_line(&ST, caret.p, l, ox, *y0, 0, POS(0, 0), POS(0, 0));
	lay_scale = 100;
	i = caret.i - ln.from;
	*x = ln.place[i > ln.n ? ln.n : i];
	return 1;
}

int text_beam(int *x0, int *y0, int *x1, int *y1)
{
	struct shape *s;
	int cx, cy;

	if (!beam_at(x0, y0, y1, &s))
		return 0;
	*x1 = *x0;
	--*y1;
	cx = from_x(s->x + s->w / 2) - from_x(0);
	cy = from_y(s->y + s->h / 2) - from_y(0);
	turn_point(s->turn, cx, cy, x0, y0);
	turn_point(s->turn, cx, cy, x1, y1);
	*x0 += from_x(0);
	*x1 += from_x(0);
	*y0 += from_y(0);
	*y1 += from_y(0);
	return 1;
}

/* the letter of a line whose left edge is the nearest */
static struct pos in_line(int i, int l, int x, int ox, int *end)
{
	struct para *p = ST.p[i];
	int n = 0, best = 1 << 30, last, k;

	place_line(&ST, i, l, ox, 0, 0, POS(0, 0), POS(0, 0));
	last = ln.n;
	/* not behind what ends the line: a new line that was typed */
	if (last && p->s[ln.from + last - 1] == BREAK)
		last--;
	for (k = 0; k <= last; k++) {
		int d = abs(ln.place[k] - x);

		if (k < last && p->s[ln.from + k] >= 0xDC00 && p->s[ln.from + k] < 0xE000)
			continue;		/* a letter's second half */
		if (d < best) {
			best = d;
			n = k;
		}
	}
	*end = n == last && l < p->nl - 1 && last == ln.n && n > 0;
	return POS(i, ln.from + n);
}

struct pos text_at(int x, int y, int *end)
{
	int ox, oy, i, l, best = 1 << 30, bp = 0, bl = 0;
	struct shape *s = text_from(&ox, &oy);
	struct pos a;

	*end = 0;
	if (!s)
		return POS(0, 0);
	x -= from_x(0);
	y -= from_y(0);
	turn_point(-s->turn, from_x(s->x + s->w / 2) - from_x(0),
		   from_y(s->y + s->h / 2) - from_y(0), &x, &y);
	for (i = 0; i < ST.n; i++)
		for (l = 0; l < ST.p[i]->nl; l++) {
			const struct line *q = &ST.p[i]->l[l];
			int y0 = px(oy + q->y), y1 = px(oy + q->y + q->h);
			int d = y < y0 ? y0 - y : y >= y1 ? y - y1 + 1 : 0;

			if (d < best) {
				best = d;
				bp = i;
				bl = l;
			}
		}
	a = in_line(bp, bl, x, ox, end);
	lay_scale = 100;
	return a;
}

int text_under(int k, int x, int y)
{
	struct shape *s = SL->s[k];
	const struct story *t = &s->t;
	int ox, oy, i, l, near = 4 * PT;

	if (!has_text(s))
		return 0;
	text_place(s, sl + 1, &ox, &oy);
	x = to_x(x);
	y = to_y(y);
	turn_point(-s->turn, s->x + s->w / 2, s->y + s->h / 2, &x, &y);
	x = x * TWIP - ox;
	y = y * TWIP - oy;
	for (i = 0; i < t->n; i++)
		for (l = 0; l < t->p[i]->nl; l++) {
			const struct line *q = &t->p[i]->l[l];

			if (y >= q->y - near && y < q->y + q->h + near && x >= q->x - near &&
			    x < q->x + q->w + near)
				return 1;
		}
	return 0;
}

void text_word(struct pos p, struct pos *a, struct pos *b)
{
	struct para *q = ST.p[p.p];

	*a = *b = p;
	if (p.i < q->n && !is_word(q->s[p.i]) && (!p.i || !is_word(q->s[p.i - 1]))) {
		b->i++;
		return;
	}
	while (a->i > 0 && is_word(q->s[a->i - 1]))
		a->i--;
	while (b->i < q->n && is_word(q->s[b->i]))
		b->i++;
}

/* ---------- the keys ---------- */

static void go(struct pos p, int end, int keys)
{
	edit_stop();
	caret = p;
	caret_end = end;
	if (!(keys & UI_SHIFT))
		mark = p;
	typing = -1;
	moved(1);
}

static void go_line(int d, int keys)
{
	int x, y0, y1, ox, oy, end = 0, i = caret.p, l;
	struct shape *s;
	struct pos q;

	if (!beam_at(&x, &y0, &y1, &s))
		return;
	if (goal < 0)
		goal = x;
	l = line_of(ST.p[i], caret.i, caret_end) + d;
	if (l < 0) {
		if (!i) {
			go(POS(0, 0), 0, keys);
			return;
		}
		l = ST.p[--i]->nl - 1;
	} else if (l >= ST.p[i]->nl) {
		if (i + 1 == ST.n) {
			go(POS(i, ST.p[i]->n), 0, keys);
			return;
		}
		i++;
		l = 0;
	}
	text_from(&ox, &oy);
	q = in_line(i, l, goal, ox, &end);
	lay_scale = 100;
	go(q, end, keys);
}

/* the next cell of the table; behind the last one comes a new row */
void cell_next(int d)
{
	int k = text_shape(), r = open.r, c = open.c;
	struct grid *g;

	if (k < 0 || r < 0)
		return;
	g = SL->s[k]->grid;
	do {
		c += d;
		if (c < 0) {
			c = g->cols - 1;
			r--;
		} else if (c >= g->cols) {
			c = 0;
			r++;
		}
		if (r < 0)
			return;
		if (r == g->rows) {
			grid_do(T_BELOW);
			k = text_shape();
			if (k < 0)
				return;
			g = SL->s[k]->grid;
			r = open.r;
			c = 0;
			break;
		}
	} while (!GCELL(g, r, c).cs);
	text_open(k, r, c);
	do_select_all();
}

int text_key(int key, int keys)
{
	struct pos a, b;
	int ctrl = keys & UI_CTRL, r, c;

	if (key != UI_KEY_UP && key != UI_KEY_DOWN)
		goal = -1;
	switch (key) {
	case UI_KEY_LEFT:
	case UI_KEY_RIGHT:
		if (!(keys & UI_SHIFT) && !ctrl && selected(&a, &b))
			go(key == UI_KEY_LEFT ? a : b, 0, 0);
		else
			go(step(caret, key == UI_KEY_LEFT ? -1 : 1, ctrl), 0, keys);
		return 1;
	case UI_KEY_UP:
		if (ctrl)
			go(caret.i || !caret.p ? POS(caret.p, 0) : POS(caret.p - 1, 0), 0, keys);
		else
			go_line(-1, keys);
		return 1;
	case UI_KEY_DOWN:
		if (ctrl)
			go(caret.p + 1 < ST.n ? POS(caret.p + 1, 0) :
			   POS(caret.p, ST.p[caret.p]->n), 0, keys);
		else
			go_line(1, keys);
		return 1;
	case UI_KEY_HOME:
	case UI_KEY_END: {
		struct para *p = ST.p[caret.p];
		int l = line_of(p, caret.i, caret_end), end = 0, ox, oy;

		if (ctrl) {
			go(key == UI_KEY_HOME ? POS(0, 0) : POS(ST.n - 1, ST.p[ST.n - 1]->n), 0, keys);
		} else if (key == UI_KEY_HOME) {
			go(POS(caret.p, p->l[l].from), 0, keys);
		} else {
			if (!text_from(&ox, &oy))
				return 1;
			a = in_line(caret.p, l, 1 << 20, ox, &end);
			lay_scale = 100;
			go(a, end, keys);
		}
		return 1;
	}
	case UI_KEY_BACKSPACE:
		rub(1, ctrl);
		return 1;
	case UI_KEY_DELETE:
		if (keys & UI_SHIFT)
			do_cut();
		else
			rub(0, ctrl);
		return 1;
	case UI_KEY_INSERT:
		if (keys & UI_SHIFT)
			do_paste();
		else if (ctrl)
			do_copy();
		return 1;
	case UI_KEY_ENTER:
		type_enter(keys & ~UI_CTRL);
		return 1;
	case UI_KEY_TAB:
		if (ctrl)
			return 0;
		if (text_cell(&r, &c)) {
			cell_next(keys & UI_SHIFT ? -1 : 1);
		} else if ((pars[ST.p[caret.p]->par].list && !caret.i) || pos_cmp(caret, mark) ||
			   (keys & UI_SHIFT)) {
			list_level(keys & UI_SHIFT ? -1 : 1);
		} else {
			u16 t = '\t';

			type(&t, 1, E_OTHER);
		}
		return 1;
	}
	if (!ctrl && key >= ' ' && key != 127 && key < 0xE000) {
		type_letter(key);
		return 1;
	}
	return 0;
}

/* ---------- finding, on all slides ---------- */

/* the texts of a slide have numbers: shape * 4096 + cell */
#define CELLS	4096

static struct story *nth_text(int i, long *n)
{
	const struct slide *s = deck.s[i];

	for (; *n / CELLS < s->n; *n = (*n / CELLS + 1) * CELLS) {
		struct shape *q = s->s[*n / CELLS];
		int k = *n % CELLS;

		if (q->kind == SH_BOX && !k && q->t.n)
			return &q->t;
		for (; q->kind == SH_TABLE && k < q->grid->rows * q->grid->cols && k < CELLS; k++, ++*n)
			if (q->grid->cell[k].cs && q->grid->cell[k].t.n)
				return &q->grid->cell[k].t;
	}
	return NULL;
}

static int first_in(const struct story *t, const u16 *s, int n, struct pos from, int back,
		    int big, struct pos *at)
{
	int i = from.p, k = from.i, d = back ? -1 : 1;

	for (; i >= 0 && i < t->n; i += d) {
		if (back && k > t->p[i]->n - n)
			k = t->p[i]->n - n;
		k = para_find(t->p[i], s, n, k, back, big);
		if (k >= 0) {
			*at = POS(i, k);
			return 1;
		}
		k = back ? 1 << 30 : 0;
	}
	return 0;
}

static void show_found(int i, long n, struct pos at, int len)
{
	int k = n / CELLS, c = n % CELLS;

	if (i != sl)
		go_slide(i);
	if (text_shape() != k || (open.r >= 0 && open.r * SL->s[k]->grid->cols + open.c != c)) {
		text_close();
		pick(SL->s[k]->id, 0);
		text_open(k, SL->s[k]->kind == SH_TABLE ? c / SL->s[k]->grid->cols : -1,
			  SL->s[k]->kind == SH_TABLE ? c % SL->s[k]->grid->cols : 0);
	}
	mark = at;
	caret = POS(at.p, at.i + len);
	caret_end = 0;
	typing = -1;
	moved(1);
}

int find_next(const char *what, int back, int big)
{
	u16 *s = xalloc((strlen(what) + 1) * sizeof(*s));
	int len = u16_of(what, strlen(what), s), i = sl, tried, k = text_shape();
	long n, here = -1;
	struct pos a, b, at;
	const struct story *t;

	if (!len) {
		free(s);
		return 0;
	}
	if (k >= 0) {
		here = (long)k * CELLS + (open.r >= 0 ? open.r * SL->s[k]->grid->cols + open.c : 0);
		selected(&a, &b);
		if (back)
			a.i--;
		if (first_in(&ST, s, len, back ? a : b, back, big, &at)) {
			free(s);
			show_found(sl, here, at, len);
			return 1;
		}
	}
	for (tried = 0; tried <= deck.n; tried++) {
		long found = -1;

		for (n = 0; (t = nth_text(i, &n)); n++) {
			struct pos q;

			/* on the slide it began on: only what comes after it, and at
			 * the very end what was before */
			if (!tried && (back ? n >= here && here >= 0 : n <= here))
				continue;
			if (first_in(t, s, len, back ? POS(t->n - 1, 1 << 30) : POS(0, 0), back, big, &q)) {
				found = n;
				at = q;
				if (!back)
					break;
			}
		}
		if (found >= 0) {
			free(s);
			show_found(i, found, at, len);
			return 1;
		}
		i = (i + (back ? deck.n - 1 : 1)) % deck.n;
	}
	free(s);
	say("Not found");
	return 0;
}

int replace_all(const char *what, const char *with, int big)
{
	int n = strlen(what), m = strlen(with), i, p, k, count = 0;
	u16 *s = xalloc((n + 1) * sizeof(*s)), *t = xalloc((m + 1) * sizeof(*t));
	const struct story *q;
	struct pos at;
	long j;

	n = u16_of(what, n, s);
	m = u16_of(with, m, t);
	text_close();
	for (i = 0; n && i < deck.n; i++)
		for (j = 0; (q = nth_text(i, &j)); j++) {
			struct shape *o;
			struct story *w;

			if (!first_in(q, s, n, POS(0, 0), 0, big, &at))
				continue;
			if (!count)
				deck_step(0);
			o = own_shape(i, j / CELLS);
			w = o->kind == SH_TABLE ? &own_grid(o)->cell[j % CELLS].t : &o->t;
			for (p = at.p; p < w->n; p++)
				for (k = 0; (k = para_find(w->p[p], s, n, k, 0, big)) >= 0; k += m) {
					struct para *d = w->p[p];

					if (d->refs > 1) {
						w->p[p] = para_copy(d);
						para_free(d);
						d = w->p[p];
					}
					d->laid = 0;
					para_insert(d, k + n, t, m, look_at(d, k));
					para_delete(d, k, n);
					count++;
				}
		}
	free(s);
	free(t);
	if (count)
		all_new();
	return count;
}
