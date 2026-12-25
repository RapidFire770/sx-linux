/*
 * deck.c - the presentation in memory (deck.h): slides, shapes, masters,
 * every change to them, and undo.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "deck.h"

struct deck deck;
int deck_changed;

static int ids;
static unsigned stamps;

int new_id(void)
{
	return ++ids;
}

/* ---------- text ---------- */

void story_free(struct story *s)
{
	while (s->n > 0)
		para_free(s->p[--s->n]);
	free(s->p);
	s->p = NULL;
	s->cap = 0;
}

void story_share(struct story *to, const struct story *from)
{
	int i;

	*to = (struct story){ 0 };
	if (!from->n)
		return;
	to->n = to->cap = from->n;
	to->p = xalloc(to->n * sizeof(*to->p));
	for (i = 0; i < to->n; i++) {
		to->p[i] = from->p[i];
		to->p[i]->refs++;
	}
}

void story_add(struct story *s, struct para *p)
{
	GROW(s->p, s->n, s->cap);
	s->p[s->n++] = p;
}

/* ---------- tables ---------- */

struct grid *grid_new(int rows, int cols)
{
	struct grid *g = xalloc(sizeof(*g));
	int i;

	g->refs = 1;
	g->rows = rows;
	g->cols = cols;
	g->width = xalloc(cols * sizeof(int));
	g->height = xalloc(rows * sizeof(int));
	g->cell = xalloc(rows * cols * sizeof(struct gcell));
	g->line = 0;
	for (i = 0; i < rows * cols; i++) {
		g->cell[i].cs = g->cell[i].rs = 1;
		g->cell[i].back = NO_COLOUR;
	}
	return g;
}

void grid_free(struct grid *g)
{
	int i;

	if (!g || --g->refs)
		return;
	for (i = 0; i < g->rows * g->cols; i++)
		story_free(&g->cell[i].t);
	free(g->width);
	free(g->height);
	free(g->cell);
	free(g);
}

static struct grid *grid_copy(const struct grid *g)
{
	struct grid *o = grid_new(g->rows, g->cols);
	int i;

	memcpy(o->width, g->width, g->cols * sizeof(int));
	memcpy(o->height, g->height, g->rows * sizeof(int));
	o->line = g->line;
	o->rows_only = g->rows_only;
	for (i = 0; i < g->rows * g->cols; i++) {
		o->cell[i] = g->cell[i];
		story_share(&o->cell[i].t, &g->cell[i].t);
	}
	return o;
}

/* ---------- shapes ---------- */

struct shape *shape_new(int kind)
{
	struct shape *s = xalloc(sizeof(*s));

	s->refs = 1;
	s->id = new_id();
	s->kind = kind;
	s->line = s->fill.a = s->fill.b = NO_COLOUR;
	s->in[0] = s->in[2] = 144;		/* 0.1 and 0.05 inch, as everybody has it */
	s->in[1] = s->in[3] = 72;
	return s;
}

struct shape *shape_copy(const struct shape *s)
{
	struct shape *o = xalloc(sizeof(*o));

	*o = *s;
	o->refs = 1;
	o->scale = 0;
	story_share(&o->t, &s->t);
	if (o->path)
		o->path->refs++;
	if (o->grid)
		o->grid->refs++;
	if (o->name)
		o->name = xstrdup(o->name);
	return o;
}

void shape_free(struct shape *s)
{
	if (!s || --s->refs)
		return;
	story_free(&s->t);
	path_free(s->path);
	grid_free(s->grid);
	free(s->name);
	free(s);
}

static struct shape **shapes_share(struct shape **s, int n)
{
	struct shape **o = xalloc((n + 1) * sizeof(*o));
	int i;

	for (i = 0; i < n; i++) {
		o[i] = s[i];
		o[i]->refs++;
	}
	return o;
}

static void shapes_free(struct shape **s, int n)
{
	while (n > 0)
		shape_free(s[--n]);
	free(s);
}

/* ---------- slides and masters ---------- */

struct slide *slide_new(int master)
{
	struct slide *s = xalloc(sizeof(*s));

	s->refs = 1;
	s->id = new_id();
	s->stamp = ++stamps;
	s->master = master;
	s->back.kind = FL_AS_MASTER;
	return s;
}

/* the same one, but it may be changed */
static struct slide *slide_dup(const struct slide *s)
{
	struct slide *o = xalloc(sizeof(*o));

	*o = *s;
	o->refs = 1;
	o->stamp = ++stamps;
	o->s = shapes_share(s->s, s->n);
	o->cap = s->n + 1;
	o->name = s->name ? xstrdup(s->name) : NULL;
	o->notes = s->notes ? xstrdup(s->notes) : NULL;
	o->thumb = NULL;
	return o;
}

struct slide *slide_copy(const struct slide *s)
{
	struct slide *o = slide_dup(s);
	int i;

	o->id = new_id();
	free(o->name);
	o->name = NULL;
	for (i = 0; i < o->n; i++) {
		struct shape *q = shape_copy(o->s[i]);

		q->id = new_id();
		shape_free(o->s[i]);
		o->s[i] = q;
	}
	return o;
}

void slide_free(struct slide *s)
{
	if (!s || --s->refs)
		return;
	shapes_free(s->s, s->n);
	free(s->name);
	free(s->notes);
	free(s->thumb);
	free(s);
}

struct master *master_new(const char *name)
{
	struct master *m = xalloc(sizeof(*m));

	m->refs = 1;
	m->id = new_id();
	m->name = xstrdup(name);
	m->back.kind = FL_PLAIN;
	m->back.a = m->back.b = 0xFFFFFF;
	return m;
}

static struct master *master_dup(const struct master *m)
{
	struct master *o = xalloc(sizeof(*o));

	*o = *m;
	o->refs = 1;
	o->name = xstrdup(m->name);
	o->s = shapes_share(m->s, m->n);
	o->cap = m->n + 1;
	return o;
}

void master_free(struct master *m)
{
	if (!m || --m->refs)
		return;
	shapes_free(m->s, m->n);
	free(m->name);
	free(m);
}

void slide_add(struct slide *s, struct shape *q)
{
	GROW(s->s, s->n, s->cap);
	s->s[s->n++] = q;
}

void master_add(struct master *m, struct shape *q)
{
	GROW(m->s, m->n, m->cap);
	m->s[m->n++] = q;
}

void deck_add(struct slide *s)
{
	GROW(deck.s, deck.n, deck.cap);
	deck.s[deck.n++] = s;
}

int deck_add_master(struct master *m)
{
	GROW(deck.m, deck.nm, deck.mcap);
	deck.m[deck.nm] = m;
	return deck.nm++;
}

/* ---------- undo ---------- */

struct step {
	struct step *next;
	struct slide **s;
	struct master **m;
	int n, nm, w, h;
	int kind;
	unsigned serial;		/* of the state it has */
};
static struct step *undos, *redos;
static unsigned serial, serials, saved;
static int going_on;

static void step_free(struct step *t)
{
	int i;

	for (i = 0; i < t->n; i++)
		slide_free(t->s[i]);
	for (i = 0; i < t->nm; i++)
		master_free(t->m[i]);
	free(t->s);
	free(t->m);
	free(t);
}

static void steps_free(struct step **list)
{
	struct step *t;

	while ((t = *list)) {
		*list = t->next;
		step_free(t);
	}
}

void deck_step(int kind)
{
	struct step *t, *q;
	int i;

	steps_free(&redos);
	if (kind && going_on == kind && undos && serial != saved)
		return;
	t = xalloc(sizeof(*t));
	t->n = deck.n;
	t->nm = deck.nm;
	t->w = deck.w;
	t->h = deck.h;
	t->s = xalloc((deck.n + 1) * sizeof(*t->s));
	t->m = xalloc((deck.nm + 1) * sizeof(*t->m));
	for (i = 0; i < deck.n; i++)
		(t->s[i] = deck.s[i])->refs++;
	for (i = 0; i < deck.nm; i++)
		(t->m[i] = deck.m[i])->refs++;
	t->serial = serial;
	t->next = undos;
	undos = t;
	serial = ++serials;
	going_on = kind;
	deck_changed = 1;
	for (i = 0, q = undos; q; q = q->next)
		if (++i >= 200) {
			steps_free(&q->next);
			break;
		}
}

void deck_stop(void)
{
	going_on = 0;
}

int deck_can_undo(int redo)
{
	return (redo ? redos : undos) != NULL;
}

int deck_undo(int redo)
{
	struct step **from = redo ? &redos : &undos, **to = redo ? &undos : &redos;
	struct step *t = *from, now;

	if (!t)
		return 0;
	*from = t->next;
	now = *t;
	t->s = deck.s;
	t->n = deck.n;
	t->m = deck.m;
	t->nm = deck.nm;
	t->w = deck.w;
	t->h = deck.h;
	t->serial = serial;
	deck.s = now.s;
	deck.n = deck.cap = now.n;
	deck.m = now.m;
	deck.nm = deck.mcap = now.nm;
	deck.w = now.w;
	deck.h = now.h;
	serial = now.serial;
	t->next = *to;
	*to = t;
	going_on = 0;
	deck_changed = serial != saved;
	return 1;
}

void deck_drop(void)
{
	if (deck_undo(0))
		steps_free(&redos);
}

void deck_saved(void)
{
	saved = serial;
	deck_changed = 0;
	going_on = 0;
}

void deck_new(void)
{
	steps_free(&undos);
	steps_free(&redos);
	while (deck.n > 0)
		slide_free(deck.s[--deck.n]);
	while (deck.nm > 0)
		master_free(deck.m[--deck.nm]);
	doc_new();
	page.addgap = 1;
	deck.w = 14400;			/* 4 to 3, as the screen */
	deck.h = 10800;
	serial = ++serials;
	deck_saved();
}

/* ---------- changes ---------- */

struct slide *own_slide(int i)
{
	struct slide *s = deck.s[i];

	if (s->refs > 1) {
		deck.s[i] = slide_dup(s);
		s->refs--;
		return deck.s[i];
	}
	s->stamp = ++stamps;
	return s;
}

void deck_touch(int i)
{
	deck.s[i]->stamp = ++stamps;
}

struct shape *own_shape(int i, int k)
{
	struct slide *s = own_slide(i);
	struct shape *q = s->s[k];

	if (q->refs > 1) {
		s->s[k] = shape_copy(q);
		q->refs--;
	}
	s->s[k]->scale = 0;
	return s->s[k];
}

struct grid *own_grid(struct shape *s)
{
	struct grid *g = s->grid;

	if (g->refs > 1) {
		s->grid = grid_copy(g);
		g->refs--;
	}
	return s->grid;
}

struct master *own_master(int k)
{
	struct master *m = deck.m[k];
	int i;

	if (m->refs > 1) {
		deck.m[k] = master_dup(m);
		m->refs--;
	}
	for (i = 0; i < deck.n; i++)
		if (deck.s[i]->master == k)
			own_slide(i);
	return deck.m[k];
}

void put_slide(int at, struct slide *s)
{
	GROW(deck.s, deck.n, deck.cap);
	memmove(deck.s + at + 1, deck.s + at, (deck.n - at) * sizeof(*deck.s));
	deck.s[at] = s;
	deck.n++;
}

void take_slide(int at)
{
	slide_free(deck.s[at]);
	deck.n--;
	memmove(deck.s + at, deck.s + at + 1, (deck.n - at) * sizeof(*deck.s));
}

void move_slide(int from, int to)
{
	struct slide *s = deck.s[from];

	memmove(deck.s + from, deck.s + from + 1, (deck.n - 1 - from) * sizeof(*deck.s));
	memmove(deck.s + to + 1, deck.s + to, (deck.n - 1 - to) * sizeof(*deck.s));
	deck.s[to] = s;
}

void put_shape(int i, int at, struct shape *q)
{
	struct slide *s = own_slide(i);

	GROW(s->s, s->n, s->cap);
	memmove(s->s + at + 1, s->s + at, (s->n - at) * sizeof(*s->s));
	s->s[at] = q;
	s->n++;
}

void take_shape(int i, int k)
{
	struct slide *s = own_slide(i);

	shape_free(s->s[k]);
	s->n--;
	memmove(s->s + k, s->s + k + 1, (s->n - k) * sizeof(*s->s));
}

void move_shape(int i, int from, int to)
{
	struct slide *s = own_slide(i);
	struct shape *q = s->s[from];

	memmove(s->s + from, s->s + from + 1, (s->n - 1 - from) * sizeof(*s->s));
	memmove(s->s + to + 1, s->s + to, (s->n - 1 - to) * sizeof(*s->s));
	s->s[to] = q;
}

int shape_find(int i, int id)
{
	int k;

	for (k = 0; i >= 0 && i < deck.n && k < deck.s[i]->n; k++)
		if (deck.s[i]->s[k]->id == id)
			return k;
	return -1;
}

static void stretch(struct shape **s, int n, double x, double y)
{
	int k, i;

	for (k = 0; k < n; k++) {
		struct shape *q = s[k];

		if (q->refs > 1) {
			s[k] = shape_copy(q);
			q->refs--;
			q = s[k];
		}
		q->x = (int)(q->x * x);
		q->y = (int)(q->y * y);
		q->w = (int)(q->w * x);
		q->h = (int)(q->h * y);
		q->scale = 0;
		if (q->kind == SH_TABLE) {
			struct grid *g = own_grid(q);

			for (i = 0; i < g->cols; i++)
				g->width[i] = (int)(g->width[i] * x);
			for (i = 0; i < g->rows; i++)
				g->height[i] = (int)(g->height[i] * y);
		}
	}
}

void deck_size(int w, int h)
{
	double x = (double)w / deck.w, y = (double)h / deck.h;
	int i, k;

	for (i = 0; i < deck.n; i++) {
		struct slide *s = own_slide(i);

		stretch(s->s, s->n, x, y);
	}
	for (i = 0; i < deck.nm; i++) {
		struct master *m = own_master(i);
		struct holder *o[4] = { &m->title, &m->body, &m->big, &m->sub };

		stretch(m->s, m->n, x, y);
		for (k = 0; k < 4; k++) {
			o[k]->x = (int)(o[k]->x * x);
			o[k]->y = (int)(o[k]->y * y);
			o[k]->w = (int)(o[k]->w * x);
			o[k]->h = (int)(o[k]->h * y);
		}
	}
	deck.w = w;
	deck.h = h;
}

/* ---------- how much room text takes ---------- */

void text_room(const struct shape *s, int *l, int *t, int *r, int *b)
{
	geo_room(s, s->w, s->h, l, t, r, b);
	*l += s->in[0];
	*t += s->in[1];
	*r += s->in[2];
	*b += s->in[3];
}

/* a text that isn't broken into lines has a column of this size */
#define NO_END	(200 * INCH)

static int wide_of(const struct shape *s, int l, int r)
{
	int w = (s->w - l - r) * TWIP;

	if (s->nowrap && s->kind == SH_BOX)
		return NO_END;
	return w < 100 * TWIP ? 100 * TWIP : w;
}

int text_fit(struct shape *s, int number)
{
	static const uchar step[] = { 100, 92, 85, 78, 70, 62, 54, 46, 38, 30, 25 };
	int l, t, r, b, h, i, wide;

	text_room(s, &l, &t, &r, &b);
	if (!s->t.n)
		return t + b;
	wide = wide_of(s, l, r);
	lay_scale = s->scale ? s->scale : 100;
	h = text_lay(&s->t, wide, number, 0);
	if (!s->scale && s->shrink) {
		for (i = 1; i < (int)sizeof(step) && h > (s->h - t - b) * TWIP; i++) {
			lay_scale = step[i];
			h = text_lay(&s->t, wide, number, 0);
		}
	}
	s->scale = lay_scale;
	lay_scale = 100;
	return (h + TWIP - 1) / TWIP + t + b;
}

/* cells have the same room at their edges everywhere */
int grid_fit(struct grid *g, int number)
{
	int r, c, k, all = 0;

	for (r = 0; r < g->rows; r++)
		for (c = 0; c < g->cols; c++) {
			struct gcell *q = &GCELL(g, r, c);
			int w = -288;

			if (!q->cs)
				continue;
			for (k = c; k < c + q->cs && k < g->cols; k++)
				w += g->width[k];
			lay_scale = 100;
			k = q->t.n ? text_lay(&q->t, (w < 100 ? 100 : w) * TWIP, number, 0) : 0;
			q->high = k / TWIP + 144 > 32000 ? 32000 : k / TWIP + 144;
			if (q->rs == 1 && q->high > g->height[r])
				g->height[r] = q->high;
		}
	/* one over several rows makes the last one of them higher */
	for (r = 0; r < g->rows; r++)
		for (c = 0; c < g->cols; c++) {
			struct gcell *q = &GCELL(g, r, c);
			int h = 0;

			if (!q->cs || q->rs < 2)
				continue;
			for (k = r; k < r + q->rs && k < g->rows; k++)
				h += g->height[k];
			if (q->high > h)
				g->height[k - 1] += q->high - h;
		}
	for (r = 0; r < g->rows; r++)
		all += g->height[r];
	return all;
}

int link_slide(const char *url)
{
	int i;

	if (!url || *url != '#')
		return -1;
	if (!strncmp(url, "#page", 5) && (i = atoi(url + 5)) > 0 && i <= deck.n)
		return i - 1;
	for (i = 0; i < deck.n; i++)
		if (deck.s[i]->name && !strcmp(deck.s[i]->name, url + 1))
			return i;
	return -1;
}
