/*
 * designs.c - how slides look before anybody has changed something: the
 * designs, which are masters, and the layouts, which say what a new slide
 * has. The designs stick to the colours that the screen has, or the grounds
 * would be made of dots and the letters on them hard to read.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "deck.h"
#include "import.h"

/* ---------- the parts of a design ---------- */

static struct shape *box(struct master *m, int geo, int x, int y, int w, int h, int rgb)
{
	struct shape *s = shape_new(SH_BOX);

	s->geo = geo;
	s->adj = geo_usual(geo);
	s->x = x;
	s->y = y;
	s->w = w;
	s->h = h;
	s->fill.kind = FL_PLAIN;
	s->fill.a = rgb;
	master_add(m, s);
	return s;
}

/* a holder's place, in thousandths of the slide */
static void place(struct holder *h, int x, int y, int w, int hi, int valign)
{
	h->x = deck.w * x / 1000;
	h->y = deck.h * y / 1000;
	h->w = deck.w * w / 1000;
	h->h = deck.h * hi / 1000;
	h->valign = valign;
}

static void letters(struct master *m, int font, int title, int text, int accent)
{
	static const uchar size[5] = { 28, 24, 20, 18, 18 };
	struct look l = { 0 };
	struct par p = { 0 };
	int i;

	l.font = font;
	l.colour = title;
	l.back = NO_COLOUR;
	l.size = 80;
	p.line = 90;
	p.back = NO_COLOUR;
	m->title.v[0].l = l;
	m->title.v[0].p = p;
	l.size = 96;
	p.align = A_CENTRE;
	m->big.v[0].l = l;
	m->big.v[0].p = p;
	l.colour = text;
	for (i = 0; i < 5; i++) {
		struct level_look *b = &m->body.v[i], *s = &m->sub.v[i];

		l.size = size[i] * 2;
		s->l = b->l = l;
		s->p = p;
		s->p.before = i ? 100 : 200;
		s->p.level = i;
		b->p = p;
		b->p.align = A_LEFT;
		b->p.before = i ? 100 : 200;
		b->p.list = N_BULLET;
		b->p.level = i;
		b->p.fmt = i & 1 ? 3 : 0;
		b->p.num = 1;
		b->p.left = 360 + 540 * i;
		b->p.first = -360;
	}
	m->text = text;
	m->accent[0] = accent;
}

static void accents(struct master *m, int b, int c, int d, int e, int f)
{
	m->accent[1] = b;
	m->accent[2] = c;
	m->accent[3] = d;
	m->accent[4] = e;
	m->accent[5] = f;
}

struct master *master_usual(const char *name)
{
	struct master *m = master_new(name);

	letters(m, font_id(family_name[F_CARL]), 0, 0, 0x000080);
	accents(m, 0x008080, 0x800000, 0x808000, 0x008000, 0x800080);
	place(&m->title, 70, 50, 860, 170, 1);
	place(&m->body, 70, 260, 860, 640, 0);
	place(&m->big, 100, 200, 800, 300, 2);
	place(&m->sub, 100, 530, 800, 230, 0);
	return m;
}

/* ---------- the designs ---------- */

const char *const design_names[] = {
	"Plain", "Blue Band", "Navy", "Teal Edge", "Black", "Panel", "Green Line", "Sunset"
};
const int ndesigns = sizeof(design_names) / sizeof(design_names[0]);

struct master *design_make(int i)
{
	struct master *m;
	int w = deck.w, h = deck.h, sans = font_id(family_name[F_SANS]);

	m = master_usual(design_names[i]);
	switch (i) {
	case 1:
		letters(m, sans, 0xFFFFFF, 0, 0x000080);
		box(m, G_RECT, 0, 0, w, h * 19 / 100, 0x000080);
		box(m, G_RECT, 0, h * 19 / 100, w, h / 100, 0x008080);
		place(&m->title, 50, 15, 900, 160, 1);
		place(&m->body, 50, 240, 900, 680, 0);
		m->big.v[0].l.colour = 0x000080;
		break;
	case 2:
		letters(m, sans, 0xFFFF00, 0xFFFFFF, 0x008080);
		m->back = (struct fill){ FL_BLEND, 0, 90, 0x000080, 0x000000, NULL, 0 };
		accents(m, 0x0000FF, 0xC0C0C0, 0x800080, 0x808000, 0x008000);
		break;
	case 3:
		letters(m, sans, 0x008080, 0, 0x008080);
		box(m, G_RECT, 0, 0, w * 7 / 100, h, 0x008080);
		box(m, G_RECT, w * 7 / 100, 0, w / 100, h, 0xC0C0C0);
		place(&m->title, 115, 40, 845, 170, 1);
		place(&m->body, 115, 240, 845, 680, 0);
		place(&m->big, 150, 200, 780, 300, 2);
		place(&m->sub, 150, 530, 780, 230, 0);
		accents(m, 0x000080, 0x800000, 0x808000, 0x008000, 0x800080);
		break;
	case 4:
		letters(m, sans, 0x00FFFF, 0xFFFFFF, 0x0000FF);
		m->back.a = 0;
		accents(m, 0x008080, 0x800080, 0x800000, 0x808000, 0x808080);
		break;
	case 5: {
		struct shape *s;

		letters(m, sans, 0x000080, 0, 0x000080);
		m->back.a = 0xC0C0C0;
		box(m, G_RECT, w * 38 / 1000, h * 50 / 1000, w * 934 / 1000, h * 912 / 1000, 0x808080);
		s = box(m, G_RECT, w * 30 / 1000, h * 40 / 1000, w * 934 / 1000, h * 912 / 1000, 0xFFFFFF);
		s->line = 0;
		place(&m->title, 60, 55, 880, 150, 1);
		place(&m->body, 60, 230, 880, 690, 0);
		break;
	}
	case 6:
		letters(m, sans, 0x008000, 0, 0x008000);
		box(m, G_RECT, w * 6 / 100, h * 20 / 100, w * 88 / 100, h / 100, 0x008000);
		box(m, G_RECT, w * 6 / 100, h * 95 / 100, w * 88 / 100, h * 4 / 1000, 0x808080);
		place(&m->title, 60, 40, 880, 155, 2);
		place(&m->body, 60, 240, 880, 680, 0);
		m->title.v[0].p.align = A_LEFT;
		accents(m, 0x808000, 0x008080, 0x000080, 0x800000, 0x808080);
		break;
	case 7:
		letters(m, sans, 0xFFFF00, 0xFFFFFF, 0x808000);
		m->back = (struct fill){ FL_BLEND, 0, 90, 0x800080, 0x800000, NULL, 0 };
		accents(m, 0x000080, 0xC0C0C0, 0x008080, 0x808080, 0x000000);
		break;
	}
	return m;
}

/* ---------- layouts ---------- */

const char *const layout_names[NLAYOUT] = {
	"Title Slide", "Title and Text", "Two Texts", "Title Only", "Empty"
};

static const struct { uchar n, role[3]; } layouts[NLAYOUT] = {
	{ 2, { R_TITLE, R_SUB } }, { 2, { R_TITLE, R_BODY } }, { 3, { R_TITLE, R_BODY, R_BODY } },
	{ 1, { R_TITLE } }, { 0, { 0 } }
};

int layout_of(const struct slide *s)
{
	int k, n[8] = { 0 };

	for (k = 0; k < s->n; k++)
		n[s->s[k]->role & 7]++;
	return n[R_SUB] ? LY_TITLE : n[R_BODY] > 1 ? LY_TWO : n[R_BODY] ? LY_TEXT :
		n[R_TITLE] ? LY_HEAD : LY_BLANK;
}

/* the holder of the k-th shape of a layout, and its place there */
const struct holder *layout_place(int layout, const struct master *m, int k, int *r)
{
	int role = layouts[layout].role[k];
	const struct holder *h = role == R_SUB ? &m->sub : role == R_BODY ? &m->body :
		layout == LY_TITLE ? &m->big : &m->title;

	r[0] = h->x;
	r[1] = h->y;
	r[2] = h->w;
	r[3] = h->h;
	if (layout == LY_TWO && k) {
		r[2] = h->w * 49 / 100;
		if (k == 2)
			r[0] += h->w - r[2];
	}
	return h;
}

struct para *holder_para(const struct holder *h, int v)
{
	return para_new(par_id(&h->v[v].p), look_id(&h->v[v].l));
}

struct holder *holder_of(const struct slide *l, const struct shape *s)
{
	struct master *m = deck.m[l->master];
	int k;

	switch (s->role) {
	case R_SUB:
		return &m->sub;
	case R_BODY:
		return &m->body;
	case R_TITLE:
		for (k = 0; k < l->n; k++)
			if (l->s[k]->role == R_SUB)
				return &m->big;
		return &m->title;
	}
	return NULL;
}

struct para *plain_para(int master, int filled)
{
	struct look l = deck.m[master]->body.v[0].l;
	struct par p = { 0 };

	l.size = 36;
	l.colour = filled ? 0xFFFFFF : deck.m[master]->text;
	l.bold = l.italic = l.under = 0;
	p.line = 100;
	p.back = NO_COLOUR;
	p.align = filled ? A_CENTRE : A_LEFT;
	return para_new(par_id(&p), look_id(&l));
}

void holder_text(const struct slide *l, struct shape *s)
{
	const struct holder *h = holder_of(l, s);

	if (s->t.n)
		return;
	story_add(&s->t, h ? holder_para(h, 0) : plain_para(l->master, s->fill.kind != FL_NONE));
}

static struct shape *holder_shape(int layout, const struct master *m, int k)
{
	struct shape *s = shape_new(SH_BOX);
	int r[4];
	const struct holder *h = layout_place(layout, m, k, r);

	s->role = layouts[layout].role[k];
	s->x = r[0];
	s->y = r[1];
	s->w = r[2];
	s->h = r[3];
	s->valign = h->valign;
	s->shrink = 1;
	story_add(&s->t, holder_para(h, 0));
	return s;
}

struct slide *layout_make(int layout, int master)
{
	struct slide *s = slide_new(master);
	int k;

	for (k = 0; k < layouts[layout].n; k++)
		slide_add(s, holder_shape(layout, deck.m[master], k));
	return s;
}

/* ---------- from one look to another ---------- */

static int written(const struct shape *s)
{
	return s->t.n > 1 || (s->t.n && s->t.p[0]->n);
}

/* what is as the old one says becomes as the new one does */
static void restyle(struct story *t, const struct holder *a, const struct holder *b)
{
	int i, k;

	for (i = 0; i < t->n; i++) {
		struct para *p = para_copy(t->p[i]);
		struct par w = pars[p->par];
		int v = w.level > 4 ? 4 : w.level, same;
		const struct level_look *o = &a->v[v], *n = &b->v[v];

		same = ~par_unlike(&w, &o->p);
		if (same & P_ALIGN) w.align = n->p.align;
		if (same & P_LEFT) w.left = n->p.left;
		if (same & P_FIRST) w.first = n->p.first;
		if (same & P_BEFORE) w.before = n->p.before;
		if (same & P_AFTER) w.after = n->p.after;
		if (same & P_LINE) w.line = n->p.line;
		if (w.list == o->p.list && w.fmt == o->p.fmt) {
			w.list = n->p.list;
			w.fmt = n->p.fmt;
			w.num = n->p.num;
		}
		p->par = par_id(&w);
		for (k = 0; k < p->nr; k++) {
			struct look l = looks[p->r[k].look];

			same = ~look_unlike(&l, &o->l);
			if (same & L_FONT) l.font = n->l.font;
			if (same & L_SIZE) l.size = n->l.size;
			if (same & L_BOLD) l.bold = n->l.bold;
			if (same & L_ITALIC) l.italic = n->l.italic;
			if (same & L_UNDER) l.under = n->l.under;
			if (same & L_COLOUR) l.colour = n->l.colour;
			p->r[k].look = look_id(&l);
		}
		para_free(t->p[i]);
		t->p[i] = p;
	}
}

void layout_set(int i, int layout)
{
	struct slide *s = own_slide(i);
	const struct master *m = deck.m[s->master];
	uchar *used;
	int k, j, want = layouts[layout].n;

	/* the ones nobody has written into go */
	for (k = s->n - 1; k >= 0; k--)
		if (s->s[k]->role >= R_TITLE && s->s[k]->role <= R_BODY && !written(s->s[k]))
			take_shape(i, k);
	used = xalloc(s->n + 1);
	for (j = 0; j < want; j++) {
		int role = layouts[layout].role[j], r[4], best = -1;
		const struct holder *h = layout_place(layout, m, j, r);

		for (k = 0; k < s->n && best < 0; k++)
			if (!used[k] && (s->s[k]->role == role ||
					 (role == R_SUB && s->s[k]->role == R_BODY) ||
					 (role == R_BODY && s->s[k]->role == R_SUB)))
				best = k;
		if (best >= 0) {
			const struct holder *old = holder_of(s, s->s[best]);
			struct shape *q = own_shape(i, best);

			restyle(&q->t, old, h);
			used[best] = 1;
			q->role = role;
			q->x = r[0];
			q->y = r[1];
			q->w = r[2];
			q->h = r[3];
			q->valign = h->valign;
		} else {
			slide_add(s, holder_shape(layout, m, j));
			used = xrealloc(used, s->n + 1);
			used[s->n - 1] = 1;
			used[s->n] = 0;
		}
	}
	free(used);
}

static int other_colour(int rgb, const struct master *a, const struct master *b)
{
	int i;

	if (rgb == NO_COLOUR)
		return rgb;
	for (i = 0; i < 6; i++)
		if (a->accent[i] == rgb)
			return b->accent[i];
	return rgb;
}

static int same_place(const struct shape *s, const int *r)
{
	return abs(s->x - r[0]) < 8 && abs(s->y - r[1]) < 8 && abs(s->w - r[2]) < 8 &&
		abs(s->h - r[3]) < 8;
}

void deck_design(int slide, struct master *m)
{
	int i, k, j, id;

	id = deck_add_master(m);
	for (i = 0; i < deck.n; i++) {
		struct slide *s;
		const struct master *old;
		int layout;

		if (slide >= 0 && i != slide)
			continue;
		s = own_slide(i);
		old = deck.m[s->master];
		layout = layout_of(s);
		for (k = 0; k < s->n; k++) {
			struct shape *q = own_shape(i, k);
			const struct holder *a = holder_of(s, q);
			int r[4], n[4];

			if (a) {
				const struct holder *b = a == &old->title ? &m->title :
					a == &old->big ? &m->big : a == &old->sub ? &m->sub : &m->body;

				restyle(&q->t, a, b);
				for (j = 0; j < layouts[layout].n; j++) {
					if (layouts[layout].role[j] != q->role)
						continue;
					layout_place(layout, old, j, r);
					if (same_place(q, r)) {
						layout_place(layout, m, j, n);
						q->x = n[0];
						q->y = n[1];
						q->w = n[2];
						q->h = n[3];
						q->valign = b->valign;
						break;
					}
				}
				continue;
			}
			q->line = other_colour(q->line, old, m);
			q->fill.a = other_colour(q->fill.a, old, m);
			q->fill.b = other_colour(q->fill.b, old, m);
			if (q->fill.kind == FL_NONE && old->text != m->text) {
				struct holder x = old->body, y = m->body;

				x.v[0].l.colour = old->text;	/* only the colour */
				for (j = 0; j < 5; j++) {
					y.v[j] = x.v[j];
					y.v[j].l.colour = m->text;
				}
				restyle(&q->t, &x, &y);
			}
		}
		s->master = id;
		s->back.kind = FL_AS_MASTER;
	}
	/* the ones no slide has any more go */
	for (k = deck.nm - 1; k >= 0; k--) {
		for (i = 0; i < deck.n && deck.s[i]->master != k; i++)
			;
		if (i < deck.n || deck.nm == 1)
			continue;
		master_free(deck.m[k]);
		deck.nm--;
		memmove(deck.m + k, deck.m + k + 1, (deck.nm - k) * sizeof(*deck.m));
		for (i = 0; i < deck.n; i++)
			if (deck.s[i]->master > k)
				own_slide(i)->master--;
	}
}
