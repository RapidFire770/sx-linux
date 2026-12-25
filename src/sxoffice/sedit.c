/*
 * sedit.c - what the Presentations' commands do to shapes, tables and slides.
 *
 * What is selected is kept as the numbers of the shapes, which stay the same
 * whatever is copied for Undo. Shapes of a group are selected together. Each
 * command is one step of undo: deck_step(), then own_...() of what it changes.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "nano-X.h"
#include "slide.h"

/* ---------- what is selected ---------- */

int picks[MAXPICKS], npicks;

void pick_none(void)
{
	npicks = 0;
}

int is_picked(int id)
{
	int i;

	for (i = 0; i < npicks; i++)
		if (picks[i] == id)
			return 1;
	return 0;
}

static void add_pick(int id)
{
	if (npicks < MAXPICKS && !is_picked(id))
		picks[npicks++] = id;
}

void pick(int id, int more)
{
	int k = shape_find(sl, id), g, i;

	if (!more)
		npicks = 0;
	if (k < 0)
		return;
	add_pick(id);
	g = SL->s[k]->group;
	for (i = 0; g && i < SL->n; i++)
		if (SL->s[i]->group == g)
			add_pick(SL->s[i]->id);
}

void pick_not(int id)
{
	int k = shape_find(sl, id), g = k < 0 ? 0 : SL->s[k]->group, i, n;

	for (i = n = 0; i < npicks; i++) {
		int j = shape_find(sl, picks[i]);

		if (picks[i] != id && !(g && j >= 0 && SL->s[j]->group == g))
			picks[n++] = picks[i];
	}
	npicks = n;
}

int pick_one(void)
{
	return npicks == 1 ? shape_find(sl, picks[0]) : -1;
}

struct shape *pick_first(void)
{
	int k = npicks ? shape_find(sl, picks[0]) : -1;

	return k < 0 ? NULL : SL->s[k];
}

void pick_all(void)
{
	int k;

	npicks = 0;
	for (k = 0; k < SL->n; k++)
		add_pick(SL->s[k]->id);
}

void pick_check(void)
{
	int i, n;

	for (i = n = 0; i < npicks; i++)
		if (shape_find(sl, picks[i]) >= 0)
			picks[n++] = picks[i];
	npicks = n;
}

void pick_next(int d)
{
	int k = npicks ? shape_find(sl, picks[d < 0 ? 0 : npicks - 1]) : -1, n = SL->n;

	if (!n)
		return;
	if (k < 0)
		k = d < 0 ? 0 : n - 1;
	pick(SL->s[(k + d + n) % n]->id, 0);
}

void each_pick(int kind, void (*f)(struct shape *s))
{
	int k;

	text_close();
	pick_check();
	if (!npicks)
		return;
	deck_step(kind);
	for (k = 0; k < SL->n; k++)
		if (is_picked(SL->s[k]->id))
			f(own_shape(sl, k));
	changed_deck();
}

/* ---------- new shapes ---------- */

void add_shape(struct shape *s)
{
	put_shape(sl, SL->n, s);
	pick(s->id, 0);
}

struct shape *new_box(int geo)
{
	struct shape *s = shape_new(SH_BOX);

	s->geo = geo;
	s->adj = geo_usual(geo);
	s->fill.kind = FL_PLAIN;
	s->fill.a = s->fill.b = deck.m[SL->master]->accent[0];
	s->line = 0;
	s->valign = 1;
	return s;
}

/* Where something new goes: into the place of a text that nobody has written,
 * which it takes, or else into the middle, w x h big at most */
static void room_for(int *x, int *y, int *w, int *h)
{
	int k, shape = text_shape(), best = -1;

	for (k = 0; k < SL->n; k++) {
		const struct shape *s = SL->s[k];

		if (s->role == R_BODY && !has_text(s) && (best < 0 || k == shape))
			best = k;
	}
	if (best >= 0) {
		const struct shape *s = SL->s[best];
		int ww = *w, hh = *h;

		if (ww > s->w) {
			hh = (int)((long long)hh * s->w / ww);
			ww = s->w;
		}
		if (hh > s->h) {
			ww = (int)((long long)ww * s->h / hh);
			hh = s->h;
		}
		*x = s->x + (s->w - ww) / 2;
		*y = s->y + (s->h - hh) / 2;
		*w = ww;
		*h = hh;
		pick_not(s->id);
		take_shape(sl, best);
		return;
	}
	if (*w > deck.w * 8 / 10) {
		*h = (int)((long long)*h * (deck.w * 8 / 10) / *w);
		*w = deck.w * 8 / 10;
	}
	if (*h > deck.h * 8 / 10) {
		*w = (int)((long long)*w * (deck.h * 8 / 10) / *h);
		*h = deck.h * 8 / 10;
	}
	*x = (deck.w - *w) / 2;
	*y = (deck.h - *h) / 2;
}

/* the text may be open in the place that is about to go */
static void new_step(void)
{
	text_close();
	deck_step(0);
}

int insert_picture(const char *path)
{
	size_t n;
	const uchar *d = map_file(path, &n);
	struct pict *p;
	struct shape *s;
	int dx, dy;

	if (!d)
		return 0;
	p = pict_new(d, n);
	unmap_file(d, n);
	if (!p || !p->w)
		return 0;
	new_step();
	pict_dots(p, &dx, &dy);
	s = shape_new(SH_PICT);
	s->pict = p;
	s->w = p->w * 1440LL / dx;
	s->h = p->h * 1440LL / dy;
	if (s->w < 60 || s->h < 60) {
		s->w = p->w * 60;
		s->h = p->h * 60;
	}
	room_for(&s->x, &s->y, &s->w, &s->h);
	add_shape(s);
	changed_deck();
	return 1;
}

void insert_table(int rows, int cols)
{
	struct shape *s;
	int i, w = deck.w * 8 / 10, h = rows * 560;

	new_step();
	s = shape_new(SH_TABLE);
	s->grid = grid_new(rows, cols);
	{
		int hh = deck.h * 6 / 10;

		room_for(&s->x, &s->y, &w, &hh);
	}
	s->w = w;
	s->h = h;
	for (i = 0; i < cols; i++)
		s->grid->width[i] = w * (i + 1) / cols - w * i / cols;
	for (i = 0; i < rows; i++)
		s->grid->height[i] = 560;
	for (i = 0; i < rows * cols; i++) {
		struct gcell *q = &s->grid->cell[i];
		struct para *p = plain_para(SL->master, i < cols);

		if (i < cols) {			/* the first row is the headings' */
			struct look l = looks[p->r[0].look];

			l.bold = 1;
			p->r[0].look = look_id(&l);
			q->back = deck.m[SL->master]->accent[0];
		}
		story_add(&q->t, p);
		q->valign = 1;
	}
	add_shape(s);
	text_open(SL->n - 1, 0, 0);
	text_goes_on();
	changed_deck();
}

/* charts: plot.c gives the shapes one after the other */
static int plot_group;

static void take_part(struct shape *s)
{
	if (!s->id)
		s->id = new_id();
	s->group = plot_group;
	put_shape(sl, SL->n, s);
	plot_group = s->group;
}

void insert_chart(const struct plot *p)
{
	int x, y, w = deck.w * 7 / 10, h = deck.h * 6 / 10;

	new_step();
	room_for(&x, &y, &w, &h);
	plot_group = new_id();
	plot_shapes(p, x, y, w, h, take_part);
	pick(SL->s[SL->n - 1]->id, 0);
	changed_deck();
}

/* ---------- away, and once more ---------- */

static void take_picks(void)
{
	int k;

	for (k = SL->n - 1; k >= 0; k--)
		if (is_picked(SL->s[k]->id)) {
			struct shape *s = SL->s[k];

			/* what stands where a text goes: first the text, then it */
			if (s->role >= R_TITLE && s->role <= R_BODY && has_text(s)) {
				s = own_shape(sl, k);
				story_free(&s->t);
				holder_text(SL, s);
			} else {
				take_shape(sl, k);
			}
		}
}

void do_delete(void)
{
	text_close();
	pick_check();
	if (!npicks)
		return;
	deck_step(0);
	take_picks();
	changed_deck();
}

/* put copies on the slide in sight; they are selected then */
static void put_copies(struct shape **s, int n)
{
	int i, k, off = 0, again = 1, from[MAXPICKS], to[MAXPICKS], ng = 0;

	if (n > MAXPICKS)
		n = MAXPICKS;
	while (again && off < 4000) {		/* not right on top of the last ones */
		again = 0;
		for (k = 0; k < SL->n && !again; k++)
			again = n && SL->s[k]->x == s[0]->x + off && SL->s[k]->y == s[0]->y + off &&
				SL->s[k]->w == s[0]->w && SL->s[k]->h == s[0]->h &&
				SL->s[k]->kind == s[0]->kind;
		if (again)
			off += 300;
	}
	npicks = 0;
	for (i = 0; i < n; i++) {
		struct shape *q = shape_copy(s[i]);

		q->id = new_id();
		q->x += off;
		q->y += off;
		if (q->group) {
			for (k = 0; k < ng && from[k] != q->group; k++)
				;
			if (k == ng) {
				from[ng] = q->group;
				to[ng++] = new_id();
			}
			q->group = to[k];
		}
		if (q->role != R_NONE && SL->n) {	/* a slide has one title */
			for (k = 0; k < SL->n && SL->s[k]->role != q->role; k++)
				;
			if (k < SL->n)
				q->role = R_NONE;
		}
		put_shape(sl, SL->n, q);
		add_pick(q->id);
	}
}

static struct shape **kept;
static int nkept;
static char *kept_text;

static int picked_shapes(struct shape ***o)
{
	int k, n = 0;

	*o = xalloc((SL->n + 1) * sizeof(**o));
	for (k = 0; k < SL->n; k++)
		if (is_picked(SL->s[k]->id))
			(*o)[n++] = shape_copy(SL->s[k]);
	return n;
}

void do_duplicate(void)
{
	struct shape **s;
	int n;

	text_close();
	pick_check();
	if (!npicks)
		return;
	n = picked_shapes(&s);
	deck_step(0);
	put_copies(s, n);
	while (n > 0)
		shape_free(s[--n]);
	free(s);
	changed_deck();
}

void shapes_forget(void)
{
	while (nkept > 0)
		shape_free(kept[--nkept]);
	free(kept);
	kept = NULL;
	free(kept_text);
	kept_text = NULL;
}

static void put_text(struct buf *b, const struct story *t)
{
	int i;

	for (i = 0; i < t->n; i++) {
		char *s = xalloc(t->p[i]->n * 3 + 1);

		buf_add(b, s, u8_of(t->p[i]->s, t->p[i]->n, s));
		buf_add(b, "\n", 1);
		free(s);
	}
}

void shapes_copy(int cut)
{
	struct buf b = { 0 };
	int k, i;

	text_close();
	pick_check();
	if (!npicks)
		return;
	shapes_forget();
	slide_clip(-1);
	clip_forget();
	nkept = picked_shapes(&kept);
	for (k = 0; k < nkept; k++) {
		if (has_text(kept[k]))
			put_text(&b, &kept[k]->t);
		for (i = 0; kept[k]->grid && i < kept[k]->grid->rows * kept[k]->grid->cols; i++)
			put_text(&b, &kept[k]->grid->cell[i].t);
	}
	if (!b.n)				/* other programs have to get something */
		buf_add(&b, "Shape\n", -1);
	kept_text = b.s;
	SxClipNew();
	SxClipAdd(SX_CLIP_TEXT, kept_text, strlen(kept_text));
	if (SxClipDone() < 0)
		say("No room to copy it");
	if (cut) {
		deck_step(0);
		for (k = SL->n - 1; k >= 0; k--)
			if (is_picked(SL->s[k]->id))
				take_shape(sl, k);
	}
	changed_deck();
}

static int still_there(const char *text)
{
	char *s;
	int ok;

	if (!text || !SxClipHas(SX_CLIP_TEXT))
		return 0;
	s = SxClipText(2000000);
	ok = s && !strcmp(s, text);
	free(s);
	return ok;
}

int can_paste(void)
{
	return slide_clipped() || SxClipHas(SX_CLIP_TEXT) || SxClipHas(SX_CLIP_PICTURE) ||
		SxClipHas(SX_CLIP_FILES);
}

/* a box for text, w wide or as it is usual */
static struct shape *text_box(int x, int y, int w)
{
	struct shape *s = shape_new(SH_BOX);

	s->x = x;
	s->y = y;
	s->w = w;
	s->grow = 1;
	holder_text(SL, s);
	s->h = text_fit(s, sl + 1);
	return s;
}

void insert_text(int x, int y, int w)
{
	new_step();
	add_shape(text_box(x, y, w));
	text_open(SL->n - 1, -1, 0);
	text_goes_on();
	changed_deck();
}

void shapes_paste(void)
{
	if (slide_clipped() && still_there("Slide\n")) {
		slide_paste();
		return;
	}
	if (nkept && still_there(kept_text)) {
		new_step();
		put_copies(kept, nkept);
		changed_deck();
		return;
	}
	if (SxClipHas(SX_CLIP_TEXT) && !SxClipHas(SX_CLIP_FILES)) {
		insert_text(deck.w * 15 / 100, deck.h * 40 / 100, deck.w * 70 / 100);
		do_paste();
	} else if (!paste_picture()) {
		say("This can't be pasted here");
	}
}

/* ---------- order, groups, places ---------- */

void do_order(int how)
{
	int k, n = SL->n, m = 0;

	text_close();
	pick_check();
	if (!npicks)
		return;
	deck_step(0);
	if (how == 2)
		for (k = 0; k < n - m; )
			if (is_picked(SL->s[k]->id)) {
				move_shape(sl, k, n - 1);
				m++;
			} else {
				k++;
			}
	else if (how == -2)
		for (k = n - 1; k >= m; )
			if (is_picked(SL->s[k]->id)) {
				move_shape(sl, k, 0);
				m++;
			} else {
				k--;
			}
	else if (how > 0)
		for (k = n - 2; k >= 0; k--) {
			if (is_picked(SL->s[k]->id) && !is_picked(SL->s[k + 1]->id))
				move_shape(sl, k, k + 1);
		}
	else
		for (k = 1; k < n; k++)
			if (is_picked(SL->s[k]->id) && !is_picked(SL->s[k - 1]->id))
				move_shape(sl, k, k - 1);
	changed_deck();
}

void do_group(int on)
{
	int k, g = on ? new_id() : 0, top = -1;

	text_close();
	pick_check();
	if (npicks < 1 + on)
		return;
	deck_step(0);
	for (k = 0; k < SL->n; k++)
		if (is_picked(SL->s[k]->id)) {
			own_shape(sl, k)->group = g;
			top = k;
		}
	/* they stand one after the other then, under the highest one */
	for (k = top - 1; on && k >= 0; k--)
		if (SL->s[k]->group == g)
			move_shape(sl, k, --top);
	changed_deck();
}

struct unit {				/* a group, or a shape on its own */
	int key;
	int x0, y0, x1, y1, dx, dy;
};

static int unit_of(const struct shape *s)
{
	return s->group ? -s->group : s->id;
}

static int by_x(const void *a, const void *b)
{
	const struct unit *p = a, *q = b;

	return p->x0 + p->x1 - q->x0 - q->x1;
}

static int by_y(const void *a, const void *b)
{
	const struct unit *p = a, *q = b;

	return p->y0 + p->y1 - q->y0 - q->y1;
}

void do_align(int how)
{
	struct unit *u;
	int n = 0, k, i, x0 = 1 << 28, y0 = 1 << 28, x1 = -x0, y1 = -y0, all = 0;

	text_close();
	pick_check();
	if (!npicks)
		return;
	u = xalloc((npicks + 1) * sizeof(*u));
	for (k = 0; k < SL->n; k++) {
		const struct shape *s = SL->s[k];
		int a, b, c, d;

		if (!is_picked(s->id))
			continue;
		for (i = 0; i < n && u[i].key != unit_of(s); i++)
			;
		shape_box(s, &a, &b, &c, &d);
		if (i == n)
			u[n++] = (struct unit){ unit_of(s), a, b, c, d, 0, 0 };
		if (a < u[i].x0) u[i].x0 = a;
		if (b < u[i].y0) u[i].y0 = b;
		if (c > u[i].x1) u[i].x1 = c;
		if (d > u[i].y1) u[i].y1 = d;
		if (a < x0) x0 = a;
		if (b < y0) y0 = b;
		if (c > x1) x1 = c;
		if (d > y1) y1 = d;
	}
	if (n == 1) {				/* one: on the slide */
		x0 = y0 = 0;
		x1 = deck.w;
		y1 = deck.h;
	}
	if (how == AL_ACROSS || how == AL_DOWN) {
		int room, at;

		if (n < 3) {
			free(u);
			return;
		}
		qsort(u, n, sizeof(*u), how == AL_ACROSS ? by_x : by_y);
		for (i = 0; i < n; i++)
			all += how == AL_ACROSS ? u[i].x1 - u[i].x0 : u[i].y1 - u[i].y0;
		room = (how == AL_ACROSS ? x1 - x0 : y1 - y0) - all;
		at = how == AL_ACROSS ? x0 : y0;
		for (i = 0; i < n; i++)
			if (how == AL_ACROSS) {
				u[i].dx = at + room * i / (n - 1) - u[i].x0;
				at += u[i].x1 - u[i].x0;
			} else {
				u[i].dy = at + room * i / (n - 1) - u[i].y0;
				at += u[i].y1 - u[i].y0;
			}
	} else {
		for (i = 0; i < n; i++)
			switch (how) {
			case AL_LEFT:	u[i].dx = x0 - u[i].x0; break;
			case AL_MIDDLE:	u[i].dx = (x0 + x1 - u[i].x0 - u[i].x1) / 2; break;
			case AL_RIGHT:	u[i].dx = x1 - u[i].x1; break;
			case AL_TOP:	u[i].dy = y0 - u[i].y0; break;
			case AL_CENTRE:	u[i].dy = (y0 + y1 - u[i].y0 - u[i].y1) / 2; break;
			case AL_BOTTOM:	u[i].dy = y1 - u[i].y1; break;
			}
	}
	deck_step(0);
	for (k = 0; k < SL->n; k++) {
		if (!is_picked(SL->s[k]->id))
			continue;
		for (i = 0; i < n && u[i].key != unit_of(SL->s[k]); i++)
			;
		if (i < n && (u[i].dx || u[i].dy)) {
			struct shape *s = own_shape(sl, k);

			s->x += u[i].dx;
			s->y += u[i].dy;
		}
	}
	free(u);
	changed_deck();
}

static int arg_a, arg_b;
static int all_x, all_y;		/* the middle of what is selected, twice */

static void find_middle(void)
{
	int x0 = 1 << 28, y0 = 1 << 28, x1 = -x0, y1 = -y0, k;

	for (k = 0; k < SL->n; k++) {
		int a, b, c, d;

		if (!is_picked(SL->s[k]->id))
			continue;
		shape_box(SL->s[k], &a, &b, &c, &d);
		if (a < x0) x0 = a;
		if (b < y0) y0 = b;
		if (c > x1) x1 = c;
		if (d > y1) y1 = d;
	}
	all_x = x0 + x1;
	all_y = y0 + y1;
}

static void f_move(struct shape *s)
{
	s->x += arg_a;
	s->y += arg_b;
}

void do_move(int dx, int dy)
{
	arg_a = dx;
	arg_b = dy;
	each_pick(1, f_move);
}

static void f_flip(struct shape *s)
{
	if (arg_a) {
		s->flipv = !s->flipv;
		s->y = all_y - s->y - s->h;
	} else {
		s->fliph = !s->fliph;
		s->x = all_x - s->x - s->w;
	}
	s->turn = (360 - s->turn) % 360;
}

void do_flip(int down)
{
	text_close();
	find_middle();
	arg_a = down;
	each_pick(0, f_flip);
}

static void f_turn(struct shape *s)
{
	int x = s->x * 2 + s->w, y = s->y * 2 + s->h;

	if (s->kind == SH_TABLE)
		return;
	turn_point(arg_a, all_x, all_y, &x, &y);
	s->x = (x - s->w) / 2;
	s->y = (y - s->h) / 2;
	s->turn = ((s->turn + arg_a) % 360 + 360) % 360;
}

void do_turn(int degrees)
{
	text_close();
	find_middle();
	arg_a = degrees;
	each_pick(0, f_turn);
}

void shape_place(struct shape *s, int x, int y, int w, int h)
{
	int i, at = 0, was = 0;

	if (w < 0)
		w = 0;
	if (h < 0)
		h = 0;
	s->x = x;
	s->y = y;
	if (s->kind == SH_TABLE) {
		struct grid *g = own_grid(s);

		if (w < g->cols * 150)
			w = g->cols * 150;
		if (w != s->w && s->w > 0)
			for (i = 0; i < g->cols; i++) {
				int to;

				was += g->width[i];
				to = i == g->cols - 1 ? w : (int)((long long)was * w / s->w);
				g->width[i] = to - at < 100 ? 100 : to - at;
				at += g->width[i];
			}
		else
			at = s->w;
		if (h != s->h && s->h > 0)
			for (i = 0; i < g->rows; i++)
				g->height[i] = (int)((long long)g->height[i] * h / s->h);
		w = at;
		h = grid_fit(g, sl + 1);
	} else if (s->kind != SH_LINE) {
		if (w < 60)
			w = 60;
		if (h < 60)
			h = 60;
	}
	s->w = w;
	s->h = h;
	s->scale = 0;
	if (s->grow && s->kind == SH_BOX && s->t.n && !s->turn) {
		h = text_fit(s, sl + 1);
		if (h > s->h || (s->fill.kind == FL_NONE && s->line == NO_COLOUR))
			s->h = h;
	}
}

/* ---------- looks ---------- */

static void f_fill(struct shape *s)
{
	if (s->kind == SH_LINE || s->kind == SH_PICT)
		return;
	if (s->kind == SH_TABLE) {
		struct grid *g = own_grid(s);
		int i;

		for (i = 0; i < g->rows * g->cols; i++)
			g->cell[i].back = arg_a;
		return;
	}
	s->fill.kind = arg_a == NO_COLOUR ? FL_NONE : FL_PLAIN;
	s->fill.a = s->fill.b = arg_a;
	s->fill.pict = NULL;
	s->fill.clear = 0;
}

void set_fill(int rgb)
{
	int r, c;

	if (text_cell(&r, &c)) {
		grid_colour(rgb);
		return;
	}
	arg_a = rgb;
	each_pick(0, f_fill);
}

static void f_line(struct shape *s)
{
	if (s->kind == SH_TABLE)
		own_grid(s)->line = arg_a;
	else if (s->kind != SH_LINE || arg_a != NO_COLOUR)
		s->line = arg_a;
}

void set_line(int rgb)
{
	arg_a = rgb;
	each_pick(0, f_line);
}

static void f_width(struct shape *s)
{
	s->wide = arg_a;
	if (s->line == NO_COLOUR && s->kind != SH_TABLE)
		s->line = 0;
}

void set_width(int twips)
{
	arg_a = twips;
	each_pick(0, f_width);
}

static void f_dash(struct shape *s)
{
	s->dash = arg_a;
}

void set_dash(int dash)
{
	arg_a = dash;
	each_pick(0, f_dash);
}

static void f_arrows(struct shape *s)
{
	if (s->kind == SH_LINE || (s->kind == SH_BOX && s->geo == G_FREE)) {
		s->arrow[0] = arg_a & 1;
		s->arrow[1] = arg_a >> 1 & 1;
	}
}

void set_arrows(int which)
{
	arg_a = which;
	each_pick(0, f_arrows);
}

static void f_valign(struct shape *s)
{
	if (s->kind == SH_TABLE) {
		struct grid *g = own_grid(s);
		int i;

		for (i = 0; i < g->rows * g->cols; i++)
			g->cell[i].valign = arg_a;
	}
	s->valign = arg_a;
}

void set_valign(int v)
{
	arg_a = v;
	each_pick(0, f_valign);
}

/* ---------- tables ---------- */

struct shape *grid_here(int *k)
{
	int i = text_shape();

	if (i < 0)
		i = pick_one();
	if (i < 0 || SL->s[i]->kind != SH_TABLE)
		return NULL;
	*k = i;
	return SL->s[i];
}

/* the cell that covers this place */
void grid_anchor(const struct grid *g, int *r, int *c)
{
	int i, k;

	for (i = *r; i >= 0; i--)
		for (k = *c; k >= 0; k--) {
			const struct gcell *q = &GCELL(g, i, k);

			if (q->cs && i + q->rs > *r && k + q->cs > *c) {
				*r = i;
				*c = k;
				return;
			}
		}
}

/* a new cell looks as the one that it was made from */
static void cell_like(struct gcell *q, const struct gcell *o)
{
	const struct para *p = o->t.n ? o->t.p[0] : NULL;

	*q = (struct gcell){ .cs = 1, .rs = 1, .back = o->back, .valign = o->valign };
	story_add(&q->t, p ? para_new(p->par, look_before(p, 0)) : plain_para(SL->master, 0));
}

static void swap_cells(struct grid *g, struct gcell *new, int rows, int cols)
{
	free(g->cell);
	g->cell = new;
	g->rows = rows;
	g->cols = cols;
}

static void row_new(struct grid *g, int at)
{
	int r, c, from = at ? at - 1 : 0;
	struct gcell *o = xalloc((g->rows + 1) * g->cols * sizeof(*o));

	for (r = 0; r < g->rows; r++)
		for (c = 0; c < g->cols; c++)
			o[(r + (r >= at)) * g->cols + c] = GCELL(g, r, c);
	for (c = 0; c < g->cols; c++) {
		struct gcell *q = &o[at * g->cols + c];
		int k;

		/* is there a cell that goes on through this place? */
		for (r = at - 1; r >= 0; r--) {
			struct gcell *u;

			for (k = c; k >= 0; k--) {
				u = &o[r * g->cols + k];
				if (u->cs && k + u->cs > c && r + u->rs > at)
					break;
			}
			if (k < 0)
				continue;
			q->back = NO_COLOUR;
			if (k == c)
				u->rs++;
			break;
		}
		if (r >= 0)
			continue;
		cell_like(q, &o[(from + (from >= at)) * g->cols + c]);
	}
	g->height = xrealloc(g->height, (g->rows + 1) * sizeof(int));
	memmove(g->height + at + 1, g->height + at, (g->rows - at) * sizeof(int));
	g->height[at] = g->height[at ? at - 1 : 1 < g->rows ? 1 : 0];
	if (g->height[at] > 1000)
		g->height[at] = 560;
	swap_cells(g, o, g->rows + 1, g->cols);
}

static void col_new(struct grid *g, int at)
{
	int r, c, from = at ? at - 1 : 0, w = 0, i, was = 0, now = 0, k;
	struct gcell *o = xalloc(g->rows * (g->cols + 1) * sizeof(*o));

	for (r = 0; r < g->rows; r++)
		for (c = 0; c < g->cols; c++)
			o[r * (g->cols + 1) + c + (c >= at)] = GCELL(g, r, c);
	for (r = 0; r < g->rows; r++) {
		struct gcell *q = &o[r * (g->cols + 1) + at];

		for (c = at - 1; c >= 0; c--) {
			struct gcell *u;

			for (k = r; k >= 0; k--) {
				u = &o[k * (g->cols + 1) + c];
				if (u->cs && k + u->rs > r && c + u->cs > at)
					break;
			}
			if (k < 0)
				continue;
			q->back = NO_COLOUR;
			if (k == r)
				u->cs++;
			break;
		}
		if (c >= 0)
			continue;
		cell_like(q, &o[r * (g->cols + 1) + from + (from >= at)]);
	}
	for (i = 0; i < g->cols; i++)
		w += g->width[i];
	g->width = xrealloc(g->width, (g->cols + 1) * sizeof(int));
	memmove(g->width + at + 1, g->width + at, (g->cols - at) * sizeof(int));
	g->width[at] = w / g->cols;
	for (i = 0; i <= g->cols; i++) {	/* the table stays as wide as it was */
		int to;

		was += g->width[i];
		to = (int)((long long)was * w / (w + w / g->cols));
		g->width[i] = to - now < 100 ? 100 : to - now;
		now += g->width[i];
	}
	swap_cells(g, o, g->rows, g->cols + 1);
}

static void row_away(struct grid *g, int at)
{
	int r, c, k;
	struct gcell *o;

	for (c = 0; c < g->cols; c++) {
		struct gcell *q = &GCELL(g, at, c);

		if (q->cs && q->rs > 1) {	/* it goes on below: it moves there */
			struct gcell *b = &GCELL(g, at + 1, c);

			story_free(&b->t);
			*b = *q;
			b->rs--;
			memset(q, 0, sizeof(*q));
			continue;
		}
		if (!q->cs)
			for (r = at - 1, k = 0; r >= 0 && !k; r--) {
				struct gcell *u = &GCELL(g, r, c);

				if (u->cs && r + u->rs > at) {
					u->rs--;
					k = 1;
				} else if (u->cs) {
					break;
				}
			}
		story_free(&q->t);
	}
	o = xalloc((g->rows - 1) * g->cols * sizeof(*o));
	for (r = 0; r < g->rows; r++)
		for (c = 0; c < g->cols && r != at; c++)
			o[(r - (r > at)) * g->cols + c] = GCELL(g, r, c);
	memmove(g->height + at, g->height + at + 1, (g->rows - 1 - at) * sizeof(int));
	swap_cells(g, o, g->rows - 1, g->cols);
}

static void col_away(struct grid *g, int at)
{
	int r, c, k;
	struct gcell *o;

	for (r = 0; r < g->rows; r++) {
		struct gcell *q = &GCELL(g, r, at);

		if (q->cs > 1) {
			struct gcell *b = &GCELL(g, r, at + 1);

			story_free(&b->t);
			*b = *q;
			b->cs--;
			memset(q, 0, sizeof(*q));
			continue;
		}
		if (!q->cs)
			for (c = at - 1, k = 0; c >= 0 && !k; c--) {
				struct gcell *u = &GCELL(g, r, c);

				if (u->cs && c + u->cs > at) {
					u->cs--;
					k = 1;
				} else if (u->cs) {
					break;
				}
			}
		story_free(&q->t);
	}
	o = xalloc(g->rows * (g->cols - 1) * sizeof(*o));
	for (r = 0; r < g->rows; r++)
		for (c = 0; c < g->cols; c++)
			if (c != at)
				o[r * (g->cols - 1) + c - (c > at)] = GCELL(g, r, c);
	memmove(g->width + at, g->width + at + 1, (g->cols - 1 - at) * sizeof(int));
	swap_cells(g, o, g->rows, g->cols - 1);
}

void grid_do(int what)
{
	int k, r, c, in, i;
	struct shape *s = grid_here(&k);
	struct grid *g;

	if (!s)
		return;
	in = text_cell(&r, &c);
	if (!in) {
		r = what == T_ABOVE ? 0 : s->grid->rows - 1;
		c = what == T_LEFT ? 0 : s->grid->cols - 1;
	}
	text_close();
	deck_step(0);
	if (what == T_NOTABLE || (what == T_NOROW && s->grid->rows == 1) ||
	    (what == T_NOCOL && s->grid->cols == 1)) {
		pick_not(SL->s[k]->id);
		take_shape(sl, k);
		changed_deck();
		return;
	}
	s = own_shape(sl, k);
	g = own_grid(s);
	switch (what) {
	case T_BELOW:
		r += GCELL(g, r, c).cs ? GCELL(g, r, c).rs : 1;
		/* fall through */
	case T_ABOVE:
		if (g->rows < 200)
			row_new(g, r);
		break;
	case T_RIGHT:
		c += GCELL(g, r, c).cs ? GCELL(g, r, c).cs : 1;
		/* fall through */
	case T_LEFT:
		if (g->cols < 60)
			col_new(g, c);
		break;
	case T_NOROW:
		row_away(g, r);
		break;
	case T_NOCOL:
		col_away(g, c);
		break;
	case T_LINES:
		g->line = g->line == NO_COLOUR ? 0 : NO_COLOUR;
		break;
	}
	for (s->w = i = 0; i < g->cols; i++)
		s->w += g->width[i];
	s->h = grid_fit(g, sl + 1);
	if (r >= g->rows)
		r = g->rows - 1;
	if (c >= g->cols)
		c = g->cols - 1;
	if (in)
		text_open(k, r, c);
	changed_deck();
}

/* the cell takes the one beside it, or gives all of them back */
void grid_merge(void)
{
	int k, r, c, i, j;
	struct shape *s = grid_here(&k);
	struct grid *g;
	struct gcell *q, *o;

	if (!s || !text_cell(&r, &c))
		return;
	q = &GCELL(s->grid, r, c);
	if (q->cs == 1 && q->rs == 1) {
		o = c + 1 < s->grid->cols ? &GCELL(s->grid, r, c + 1) : NULL;
		if (!o || !o->cs || o->rs != 1) {
			say("There is no cell to its right to take");
			return;
		}
	}
	text_close();
	deck_step(0);
	g = own_grid(own_shape(sl, k));
	q = &GCELL(g, r, c);
	if (q->cs > 1 || q->rs > 1) {
		for (i = 0; i < q->rs; i++)
			for (j = 0; j < q->cs; j++)
				if (i || j) {
					o = &GCELL(g, r + i, c + j);
					story_free(&o->t);
					cell_like(o, q);
				}
		q->cs = q->rs = 1;
	} else {
		o = &GCELL(g, r, c + 1);
		for (i = 0; i < o->t.n; i++)
			if (o->t.p[i]->n || o->t.n > 1) {
				o->t.p[i]->refs++;
				story_add(&q->t, o->t.p[i]);
			}
		story_free(&o->t);
		q->cs = 1 + o->cs;
		o->cs = o->rs = 0;
	}
	text_open(k, r, c);
	changed_deck();
}

void grid_colour(int rgb)
{
	int k, r, c;
	struct shape *s = grid_here(&k);

	if (!s || !text_cell(&r, &c))
		return;
	text_pause();
	deck_step(0);
	s = own_shape(sl, k);
	GCELL(own_grid(s), r, c).back = rgb;
	text_resume();
	changed_deck();
}

/* ---------- slides ---------- */

void do_slide_new(int layout)
{
	new_step();
	if (layout < 0) {
		layout = layout_of(SL);
		if (layout == LY_TITLE)
			layout = LY_TEXT;
	}
	put_slide(sl + 1, layout_make(layout, SL->master));
	go_slide(sl + 1);
	all_new();
}

void do_slide_copy(void)
{
	new_step();
	put_slide(sl + 1, slide_copy(SL));
	go_slide(sl + 1);
	all_new();
}

void do_slide_delete(void)
{
	new_step();
	pick_none();
	if (deck.n == 1)
		put_slide(1, layout_make(layout_of(SL), SL->master));
	take_slide(sl);
	go_slide(sl < deck.n ? sl : deck.n - 1);
	all_new();
}

void do_slide_hide(void)
{
	new_step();
	own_slide(sl)->hidden = !SL->hidden;
	all_new();
}

void do_slide_move(int to)
{
	if (to < 0 || to >= deck.n || to == sl)
		return;
	new_step();
	move_slide(sl, to);
	sl = to;
	all_new();
}

static struct slide *kept_slide;
static struct master *kept_master;

/* cut -1: only forget it */
void slide_clip(int cut)
{
	if (kept_slide) {
		slide_free(kept_slide);
		master_free(kept_master);
		kept_slide = NULL;
	}
	if (cut < 0)
		return;
	text_close();
	shapes_forget();
	clip_forget();
	kept_slide = slide_copy(SL);
	kept_master = deck.m[SL->master];
	kept_master->refs++;
	SxClipPutText("Slide\n", 6);
	if (cut)
		do_slide_delete();
	else
		say("Slide copied");
}

int slide_clipped(void)
{
	return kept_slide != NULL;
}

void slide_paste(void)
{
	struct slide *s;
	int k;

	if (!kept_slide)
		return;
	new_step();
	for (k = 0; k < deck.nm && deck.m[k]->id != kept_master->id; k++)
		;
	if (k == deck.nm) {
		kept_master->refs++;
		deck_add_master(kept_master);
	}
	s = slide_copy(kept_slide);
	s->master = k;
	put_slide(sl + 1, s);
	go_slide(sl + 1);
	all_new();
}

void do_layout(int layout)
{
	new_step();
	layout_set(sl, layout);
	changed_deck();
}

void do_design(int i, int all)
{
	new_step();
	deck_design(all ? -1 : sl, design_make(i));
	all_new();
}

void do_back(const struct fill *f, int all)
{
	int i;

	new_step();
	if (all) {
		if (f->kind != FL_AS_MASTER)
			own_master(SL->master)->back = *f;
		for (i = 0; i < deck.n; i++)
			if (deck.s[i]->master == SL->master)
				own_slide(i)->back.kind = FL_AS_MASTER;
	} else {
		own_slide(sl)->back = *f;
	}
	all_new();
}
