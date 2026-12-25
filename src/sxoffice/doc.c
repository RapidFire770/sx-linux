/*
 * doc.c - the Word Processor's document in memory, and every change to it.
 * See doc.h for how it is made up.
 *
 * Undo: nothing that a step of undo knows is ever changed. Before a
 * paragraph is, own() puts a copy in its place and the old one goes into the
 * step; so a step is "here stood these paragraphs", and Undo changes places
 * with what stands there now. The same for tables and the page.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "doc.h"

/* ---------- the pools ---------- */

struct pool {
	char *d;
	int n, cap, size;
	int *hash, nhash;		/* number + 1, 0 free */
};
static struct pool look_pool = { .size = sizeof(struct look) };
static struct pool par_pool = { .size = sizeof(struct par) };
struct look *looks;
struct par *pars;

static unsigned sum_of(const char *d, int n)
{
	unsigned h = 0, v;

	for (; n >= 4; n -= 4, d += 4) {
		memcpy(&v, d, 4);
		h = (h << 5 | h >> 27) ^ v ^ (v >> 13);
	}
	return h ^ h >> 9;
}

static int pool_id(struct pool *p, const void *what)
{
	unsigned h = sum_of(what, p->size), i;

	if (p->n * 2 >= p->nhash) {
		int k, m = p->nhash ? p->nhash * 2 : 64;

		free(p->hash);
		p->hash = xalloc(m * sizeof(int));
		p->nhash = m;
		for (k = 0; k < p->n; k++) {
			i = sum_of(p->d + k * p->size, p->size);
			while (p->hash[i & (m - 1)])
				i++;
			p->hash[i & (m - 1)] = k + 1;
		}
	}
	for (i = h; p->hash[i & (p->nhash - 1)]; i++) {
		int k = p->hash[i & (p->nhash - 1)] - 1;

		if (!memcmp(p->d + k * p->size, what, p->size))
			return k;
	}
	if (p->n == p->cap) {
		p->cap = p->cap ? p->cap * 2 : 32;
		p->d = xrealloc(p->d, p->cap * p->size);
	}
	memcpy(p->d + p->n * p->size, what, p->size);
	p->hash[i & (p->nhash - 1)] = p->n + 1;
	return p->n++;
}

int look_id(const struct look *l)
{
	int id = pool_id(&look_pool, l);

	looks = (struct look *)look_pool.d;
	return id;
}

int space_ok(int twips)
{
	return twips < -200 ? -200 : twips > 2000 ? 2000 : twips;
}

int par_id(const struct par *p)
{
	int id = pool_id(&par_pool, p);

	pars = (struct par *)par_pool.d;
	return id;
}

static void pool_empty(struct pool *p)
{
	p->n = 0;
	if (p->hash)
		memset(p->hash, 0, p->nhash * sizeof(int));
}

struct font *fonts;
int nfonts;
static int cfonts;

int font_id(const char *name)
{
	int i;

	if (!name || !*name)
		name = SERIF;
	for (i = 0; i < nfonts; i++)
		if (!strcasecmp(fonts[i].name, name))
			return i;
	GROW(fonts, nfonts, cfonts);
	fonts[nfonts].name = xstrdup(name);
	fonts[nfonts].family = family_of(name);
	return nfonts++;
}

char **links;
int nlinks;
static int clinks;

int link_id(const char *url)
{
	int i;

	if (!url || !*url)
		return 0;
	for (i = 1; i < nlinks; i++)
		if (!strcmp(links[i], url))
			return i;
	if (nlinks > 65000)
		return 0;
	GROW(links, nlinks, clinks);
	if (!nlinks) {
		links[nlinks++] = NULL;
		GROW(links, nlinks, clinks);
	}
	links[nlinks] = xstrdup(url);
	return nlinks++;
}

struct obj *objs;
int nobjs;
static int cobjs;

int obj_new(int kind, struct pict *p, int w, int h, const char *text)
{
	int i;

	for (i = 1; i < nobjs; i++)
		if (objs[i].kind == kind && objs[i].pict == p && objs[i].w == w &&
		    objs[i].h == h && !text)
			return i;
	if (nobjs > 65000)
		return 1;
	GROW(objs, nobjs, cobjs);
	if (!nobjs) {
		memset(&objs[nobjs++], 0, sizeof(*objs));
		GROW(objs, nobjs, cobjs);
	}
	objs[nobjs] = (struct obj){ kind, p, w, h, text ? xstrdup(text) : NULL };
	return nobjs++;
}

/* ---------- styles ---------- */

struct style styles[MAXSTYLES];
int nstyles;

int style_find(const char *name)
{
	int i;

	for (i = 0; i < nstyles; i++)
		if (!strcasecmp(styles[i].name, name) || !strcasecmp(styles[i].id, name))
			return i;
	return -1;
}

int style_id(const char *name)
{
	int i = style_find(name);

	if (i >= 0)
		return i;
	if (nstyles == MAXSTYLES)
		return S_NORMAL;
	i = nstyles++;
	styles[i] = styles[S_NORMAL];
	styles[i].name = xstrdup(name);
	styles[i].id = xstrdup(name);
	styles[i].p.style = i;
	styles[i].next = i;
	return i;
}

static void first_styles(void)
{
	static const struct { const char *name, *id; int size, bold, before, after; } h[] = {
		{ "Heading 1", "Heading1", 36, 1, 240, 120 },
		{ "Heading 2", "Heading2", 32, 1, 200, 120 },
		{ "Heading 3", "Heading3", 28, 1, 140, 120 },
		{ "Heading 4", "Heading4", 24, 1, 120, 120 },
	};
	int i;

	while (nstyles > 0) {
		nstyles--;
		free(styles[nstyles].name);
		free(styles[nstyles].id);
	}
	memset(styles, 0, sizeof(styles));
	styles[0].name = xstrdup("Normal");
	styles[0].id = xstrdup("Normal");
	styles[0].l = (struct look){ .font = font_id(SERIF), .size = 24,
				     .colour = NO_COLOUR, .back = NO_COLOUR };
	styles[0].p = (struct par){ .line = 100, .back = NO_COLOUR };
	nstyles = 1;
	i = style_id("Title");
	styles[i].l.font = font_id(SANS);
	styles[i].l.size = 56;
	styles[i].l.bold = 1;
	styles[i].p.align = A_CENTRE;
	styles[i].p.before = 240;
	styles[i].p.after = 120;
	styles[i].p.keep = 1;
	i = style_id("Subtitle");
	styles[i].l.font = font_id(SANS);
	styles[i].l.size = 36;
	styles[i].p.align = A_CENTRE;
	styles[i].p.before = 60;
	styles[i].p.after = 120;
	styles[i].p.keep = 1;
	for (i = 0; i < 4; i++) {
		struct style *s = &styles[style_id(h[i].name)];

		free(s->id);
		s->id = xstrdup(h[i].id);
		s->l.font = font_id(SANS);
		s->l.size = h[i].size;
		s->l.bold = h[i].bold;
		s->p.before = h[i].before;
		s->p.after = h[i].after;
		s->p.keep = 1;
		s->head = i + 1;
	}
	i = style_id("Quote");
	styles[i].l.italic = 1;
	styles[i].p.left = styles[i].p.right = 567;
	styles[i].p.after = 283;
	i = style_id("Code");
	styles[i].l.font = font_id(MONO);
	styles[i].l.size = 20;
	for (i = 0; i < NSTYLES; i++)
		styles[i].next = i == S_CODE || i == S_QUOTE ? i : S_NORMAL;
}

/* ---------- paragraphs ---------- */

int pos_cmp(struct pos a, struct pos b)
{
	return a.p != b.p ? (a.p < b.p ? -1 : 1) : a.i < b.i ? -1 : a.i > b.i;
}

struct para *para_new(int par, int look)
{
	struct para *p = xalloc(sizeof(*p));

	p->refs = 1;
	p->par = par;
	GROW(p->r, p->nr, p->rcap);
	p->r[p->nr++] = (struct run){ 0, look };	/* an empty one has a look too */
	return p;
}

struct para *para_copy(const struct para *p)
{
	struct para *q = xalloc(sizeof(*q));

	*q = *p;
	q->refs = 1;
	q->fresh = 0;
	q->cap = p->n + 8;
	q->s = xalloc(q->cap * sizeof(u16));
	memcpy(q->s, p->s ? p->s : q->s, p->n * sizeof(u16));
	q->rcap = p->nr + 1;
	q->r = xalloc(q->rcap * sizeof(struct run));
	memcpy(q->r, p->r, p->nr * sizeof(struct run));
	q->l = NULL;
	q->nl = q->lcap = q->laid = q->had = 0;
	return q;
}

void para_free(struct para *p)
{
	if (!p || --p->refs)
		return;
	free(p->s);
	free(p->r);
	free(p->l);
	free(p);
}

/* the run with letter i, *at: where it starts */
static int run_at(const struct para *p, int i, int *at)
{
	int k, a = 0;

	for (k = 0; k < p->nr - 1 && a + p->r[k].n <= i; k++)
		a += p->r[k].n;
	*at = a;
	return k;
}

int look_at(const struct para *p, int i)
{
	int at;

	return p->r[run_at(p, i, &at)].look;
}

int look_before(const struct para *p, int i)
{
	int id = look_at(p, i > 0 ? i - 1 : 0);

	if (looks[id].obj || (looks[id].link && (i >= p->n ||
	    looks[look_at(p, i)].link != looks[id].link))) {
		struct look l = looks[id];

		l.obj = 0;
		if (l.link) {		/* past its end */
			l.link = 0;
			l.under = 0;
			l.colour = NO_COLOUR;
		}
		id = look_id(&l);
	}
	return id;
}

/* make a run end at i; returns the run that starts there */
static int run_cut(struct para *p, int i)
{
	int at, k = run_at(p, i, &at);

	if (i == at)
		return k;
	if (i >= at + p->r[k].n)
		return p->nr;
	GROW(p->r, p->nr, p->rcap);
	memmove(p->r + k + 1, p->r + k, (p->nr - k) * sizeof(struct run));
	p->nr++;
	p->r[k].n = i - at;
	p->r[k + 1].n -= i - at;
	return k + 1;
}

/* none is empty (but the only one), no two beside each other look the same */
static void runs_tidy(struct para *p)
{
	int i, k = 0;

	for (i = 0; i < p->nr; i++) {
		if (!p->r[i].n && p->n)
			continue;
		if (k && (p->r[k - 1].look == p->r[i].look || !p->n))
			p->r[k - 1].n += p->r[i].n;
		else
			p->r[k++] = p->r[i];
	}
	p->nr = k;
}

void para_insert(struct para *p, int at, const u16 *s, int n, int look)
{
	int k, a;

	if (n <= 0)
		return;
	if (look < 0)
		look = look_before(p, at);
	if (p->n + n > p->cap) {
		p->cap = (p->n + n) * 5 / 4 + 16;
		p->s = xrealloc(p->s, p->cap * sizeof(u16));
	}
	memmove(p->s + at + n, p->s + at, (p->n - at) * sizeof(u16));
	memcpy(p->s + at, s, n * sizeof(u16));
	k = run_at(p, at ? at - 1 : 0, &a);
	if (p->r[k].look == look) {
		p->r[k].n += n;
		p->n += n;
		return;
	}
	k = run_cut(p, at);
	GROW(p->r, p->nr, p->rcap);
	memmove(p->r + k + 1, p->r + k, (p->nr - k) * sizeof(struct run));
	p->nr++;
	p->r[k] = (struct run){ n, look };
	p->n += n;
	runs_tidy(p);
}

void para_add(struct para *p, const char *s, int n, int look)
{
	u16 t[256];

	if (n < 0)
		n = strlen(s);
	while (n > 0) {
		int k = n > 250 ? 250 : n;

		while (k < n && k > 240 && ((uchar)s[k] & 0xC0) == 0x80)
			k--;
		para_insert(p, p->n, t, u16_of(s, k, t), look);
		s += k;
		n -= k;
	}
}

void para_delete(struct para *p, int at, int n)
{
	int i, a = 0, last = look_at(p, at);

	if (n <= 0)
		return;
	memmove(p->s + at, p->s + at + n, (p->n - at - n) * sizeof(u16));
	for (i = 0; i < p->nr; i++) {
		int len = p->r[i].n, x = at > a ? at : a;
		int y = at + n < a + len ? at + n : a + len;

		a += len;
		if (y > x)
			p->r[i].n -= y - x;
	}
	p->n -= n;
	if (!p->n) {			/* what is typed next looks like it did */
		struct look l = looks[last];

		l.obj = l.link = 0;
		p->nr = 1;
		p->r[0] = (struct run){ 0, look_id(&l) };
		return;
	}
	runs_tidy(p);
}

static void look_mix(struct look *o, int mask, const struct look *l)
{
	if (mask & L_FONT) o->font = l->font;
	if (mask & L_SIZE) o->size = l->size;
	if (mask & L_BOLD) o->bold = l->bold;
	if (mask & L_ITALIC) o->italic = l->italic;
	if (mask & L_UNDER) o->under = l->under;
	if (mask & L_STRIKE) o->strike = l->strike;
	if (mask & L_SCRIPT) o->script = l->script;
	if (mask & L_COLOUR) o->colour = l->colour;
	if (mask & L_BACK) o->back = l->back;
	if (mask & L_SPACE) o->space = l->space;
	if (mask & L_LINK) o->link = l->link;
	if (mask & L_OBJ) o->obj = l->obj;
}

void para_look(struct para *p, int a, int b, int mask, const struct look *l)
{
	int i, k;

	if (!p->n) {
		struct look o = looks[p->r[0].look];

		look_mix(&o, mask, l);
		p->r[0].look = look_id(&o);
		return;
	}
	if (a >= b)
		return;
	k = run_cut(p, a);
	i = run_cut(p, b);
	for (; k < i; k++) {
		struct look o = looks[p->r[k].look];

		look_mix(&o, mask, l);
		p->r[k].look = look_id(&o);
	}
	runs_tidy(p);
}

int same_cell(const struct para *a, const struct para *b)
{
	return a->tbl == b->tbl && (!a->tbl || (a->row == b->row && a->col == b->col));
}

/* ---------- tables ---------- */

struct table **tables;
int ntables;
static int ctables;

struct table *table_new(int rows, int cols)
{
	struct table *t = xalloc(sizeof(*t));
	int i;

	t->refs = 1;
	t->rows = rows;
	t->cols = cols;
	t->border = 1;
	t->padx = t->pady = 55;
	t->width = xalloc(cols * sizeof(int));
	t->least = xalloc(rows * sizeof(int));
	t->cell = xalloc(rows * cols * sizeof(struct cell));
	for (i = 0; i < rows * cols; i++)
		t->cell[i] = (struct cell){ 1, 1, 0, 0, NO_COLOUR };
	return t;
}

int table_add(struct table *t)
{
	if (!ntables) {
		GROW(tables, ntables, ctables);
		tables[ntables++] = NULL;
	}
	GROW(tables, ntables, ctables);
	tables[ntables] = t;
	return ntables++;
}

static void table_free(struct table *t)
{
	if (!t || --t->refs)
		return;
	free(t->width);
	free(t->least);
	free(t->cell);
	free(t->page);
	free(t->y);
	free(t->h);
	free(t->endpage);
	free(t);
}

static struct table *table_copy(const struct table *t)
{
	struct table *c = table_new(t->rows, t->cols);

	memcpy(c->width, t->width, t->cols * sizeof(int));
	memcpy(c->least, t->least, t->rows * sizeof(int));
	memcpy(c->cell, t->cell, t->rows * t->cols * sizeof(struct cell));
	c->border = t->border;
	c->align = t->align;
	c->left = t->left;
	c->padx = t->padx;
	c->pady = t->pady;
	return c;
}

/* ---------- the document ---------- */

struct story story[NSTORY];
struct page page;
int cur;
int doc_changed;

int touched_a = 1 << 30, touched_b = -1, numbers_new;

static int numbered(int par)
{
	return pars[par].list == N_NUMBER;
}

static void put_row(struct story *s, int at, int nold, struct para **new, int nnew)
{
	int more = nnew - nold;

	if (s == &story[BODY]) {	/* for lay(): from here to there */
		int k;

		/*
		 * Do the numbers of the lists stay as they are? What counts is
		 * what a paragraph was when they were counted.
		 */
		for (k = 0; k < nold || k < nnew; k++)
			if ((k < nold && numbered(s->p[at + k]->counted) &&
			     (nold != nnew || s->p[at + k]->counted != new[k]->par)) ||
			    (k < nnew && numbered(new[k]->par) &&
			     (nold != nnew || s->p[at + k]->counted != new[k]->par)))
				numbers_new = 1;
		/* one that comes back may have been put away with other numbers */
		for (k = 0; k < nnew && nold == nnew; k++) {
			const struct para *o = s->p[at + k];

			new[k]->counted = o->counted;
			if (new[k]->count != o->count || memcmp(new[k]->over, o->over, sizeof(o->over)))
				new[k]->laid = 0;
			new[k]->count = o->count;
			memcpy(new[k]->over, o->over, sizeof(o->over));
		}
		if (at < touched_a)
			touched_a = at;
		if (touched_b >= at + nold)
			touched_b += more;
		if (touched_b < at + nnew)
			touched_b = at + nnew;
	}

	if (s->n + more > s->cap) {
		s->cap = (s->n + more) * 5 / 4 + 16;
		s->p = xrealloc(s->p, s->cap * sizeof(*s->p));
	}
	memmove(s->p + at + nnew, s->p + at + nold, (s->n - at - nold) * sizeof(*s->p));
	if (nnew)
		memcpy(s->p + at, new, nnew * sizeof(*s->p));
	s->n += more;
}

/* lay() has to find all its rows' places */
static void touch_table(int id)
{
	struct story *s = &story[BODY];
	int i;

	for (i = 0; i < s->n; i++) {
		if (s->p[i]->tbl != id)
			continue;
		if (i < touched_a)
			touched_a = i;
		if (i >= touched_b)
			touched_b = i + 1;
	}
}

void doc_add(int st, struct para *p)
{
	put_row(&story[st], story[st].n, 0, &p, 1);
}

static void forget_undo(void);

void doc_new(void)
{
	int i, k;

	forget_undo();
	for (i = 0; i < NSTORY; i++) {
		for (k = 0; k < story[i].n; k++)
			para_free(story[i].p[k]);
		story[i].n = 0;
	}
	for (i = 1; i < ntables; i++)
		table_free(tables[i]);
	ntables = 0;
	for (i = 1; i < nlinks; i++)
		free(links[i]);
	nlinks = 0;
	for (i = 1; i < nobjs; i++)
		free(objs[i].text);
	nobjs = 0;
	pict_clear();
	pool_empty(&look_pool);
	pool_empty(&par_pool);
	first_styles();
	/* US Letter, an inch all round but a little less at the sides */
	page = (struct page){ 12240, 15840, 1134, 1134, 1134, 1134, 720, 720, 0, 0 };
	cur = BODY;
	doc_changed = 0;
	lay_forget();
}

/* a document that was read may lack things that everything here relies on:
 * a paragraph in every cell, one after each table */
void doc_ready(void)
{
	int st, i;

	for (st = 0; st < NSTORY; st++) {
		struct story *s = &story[st];

		if (!s->n) {
			if (st != BODY)
				continue;
			doc_add(st, para_new(par_id(&styles[0].p), look_id(&styles[0].l)));
		}
		if (s->p[s->n - 1]->tbl)
			doc_add(st, para_new(par_id(&styles[0].p), look_id(&styles[0].l)));
		for (i = 0; i < s->n; ) {
			int id = s->p[i]->tbl, r, c;
			struct table *t;

			if (!id) {
				i++;
				continue;
			}
			t = tables[id];
			for (r = 0; r < t->rows; r++)
				for (c = 0; c < t->cols; c++) {
					int from = i;

					while (i < s->n && s->p[i]->tbl == id &&
					       s->p[i]->row == r && s->p[i]->col == c)
						i++;
					if (i == from && CELL(t, r, c).cs) {
						struct para *p = para_new(par_id(&styles[0].p),
									  look_id(&styles[0].l));
						p->tbl = id;
						p->row = r;
						p->col = c;
						put_row(s, i++, 0, &p, 1);
					}
				}
			/* never: a paragraph that is in no cell */
			while (i < s->n && s->p[i]->tbl == id)
				s->p[i++]->tbl = 0;
		}
	}
}

/* ---------- undo ---------- */

struct change {
	struct change *next;
	int story, at, n;		/* n paragraphs stand there now */
	int nold;
	struct para **old;
	int tbl;			/* or a table */
	struct table *t;
	struct page *page;		/* or the page */
};
struct step {
	struct step *next;		/* the one before it */
	struct change *c;		/* the last one first */
	int story, kind;
	unsigned serial;
	struct pos at[2], mark[2];	/* before and after */
	long size;
};
static struct step *undos, *redos;
static unsigned serial = 1, saved = 1;
static int open_step, going_on;

static void change_free(struct change *c)
{
	int i;

	for (i = 0; i < c->nold; i++)
		para_free(c->old[i]);
	table_free(c->t);
	free(c->old);
	free(c->page);
	free(c);
}

static void steps_free(struct step **list)
{
	struct step *s;
	struct change *c;

	while ((s = *list)) {
		*list = s->next;
		while ((c = s->c)) {
			s->c = c->next;
			change_free(c);
		}
		free(s);
	}
}

static void forget_undo(void)
{
	steps_free(&undos);
	steps_free(&redos);
	open_step = going_on = 0;
	saved = 0;
}

void doc_text(const struct story *t)
{
	struct story *s = &story[BODY];
	int i;

	forget_undo();
	for (i = 0; i < s->n; i++)
		para_free(s->p[i]);
	s->n = 0;
	for (i = 0; t && i < t->n; i++) {
		t->p[i]->refs++;
		doc_add(BODY, t->p[i]);
	}
	cur = BODY;
	doc_changed = 0;
}

static unsigned now(void)
{
	return undos ? undos->serial : 0;
}

void doc_saved(void)
{
	saved = now();
	doc_changed = 0;
	going_on = 0;
}

void edit_begin(int kind, struct pos at, struct pos mark)
{
	struct step *s;

	if (open_step++)
		return;
	if (going_on && undos && kind != E_OTHER && undos->kind == kind &&
	    undos->story == cur && !pos_cmp(undos->at[1], at) && undos->serial != saved)
		return;
	steps_free(&redos);
	s = xalloc(sizeof(*s));
	s->serial = ++serial;
	s->kind = kind;
	s->story = cur;
	s->at[0] = s->at[1] = at;
	s->mark[0] = s->mark[1] = mark;
	s->next = undos;
	undos = s;
}

void edit_end(struct pos at, struct pos mark)
{
	struct step *s = undos, *q;
	long size = 0;
	int n = 0;

	if (--open_step)
		return;
	going_on = 1;
	if (!s->c) {			/* it changed nothing */
		undos = s->next;
		free(s);
		return;
	}
	s->at[1] = at;
	s->mark[1] = mark;
	doc_changed = 1;
	/* the oldest ones go when there are many */
	for (q = undos; q; q = q->next) {
		size += q->size;
		if (++n >= 300 || size > 1500000) {
			steps_free(&q->next);
			break;
		}
	}
}

void edit_stop(void)
{
	going_on = 0;
}

static struct change *change_new(void)
{
	struct change *c = xalloc(sizeof(*c));

	c->next = undos->c;
	undos->c = c;
	return c;
}

void put_paras(int at, int nold, struct para **new, int nnew)
{
	struct change *c = change_new();
	int i;

	c->story = cur;
	c->at = at;
	c->n = nnew;
	c->nold = nold;
	c->old = xalloc((nold + 1) * sizeof(*c->old));
	memcpy(c->old, ST.p + at, nold * sizeof(*c->old));
	for (i = 0; i < nold; i++)
		undos->size += c->old[i]->n * 2 + 120;
	for (i = 0; i < nnew; i++)
		new[i]->fresh = undos->serial;
	put_row(&ST, at, nold, new, nnew);
}

struct para *own(int i)
{
	struct para *p = ST.p[i];

	if (p->fresh == undos->serial && p->refs == 1) {
		p->laid = 0;
		if (cur == BODY) {
			if (i < touched_a)
				touched_a = i;
			if (i >= touched_b)
				touched_b = i + 1;
		}
		return p;
	}
	p = para_copy(p);
	/* where its lines were: layout.c looks whether that changes */
	if (ST.p[i]->nl) {
		p->l = xalloc(ST.p[i]->nl * sizeof(*p->l));
		memcpy(p->l, ST.p[i]->l, ST.p[i]->nl * sizeof(*p->l));
		p->nl = p->lcap = ST.p[i]->nl;
		p->had = ST.p[i]->had;
	}
	put_paras(i, 1, &p, 1);
	return p;
}

struct table *own_table(int id)
{
	struct change *c;

	if (tables[id]->fresh == undos->serial)
		return tables[id];
	c = change_new();
	c->tbl = id;
	c->t = tables[id];
	tables[id] = table_copy(c->t);
	tables[id]->fresh = undos->serial;
	touch_table(id);
	return tables[id];
}

void own_page(void)
{
	struct change *c = change_new();

	c->page = xalloc(sizeof(page));
	*c->page = page;
}

int can_undo(int redo)
{
	return (redo ? redos : undos) != NULL;
}

/* change places with what stands there now */
static void swap(struct change *c)
{
	if (c->page) {
		struct page t = page;

		page = *c->page;
		*c->page = t;
		lay_forget();
	} else if (c->tbl) {
		struct table *t = tables[c->tbl];

		tables[c->tbl] = c->t;
		c->t = t;
	} else {
		struct story *s = &story[c->story];
		struct para **now = xalloc((c->n + 1) * sizeof(*now));
		int k = c->n;

		memcpy(now, s->p + c->at, k * sizeof(*now));
		put_row(s, c->at, k, c->old, c->nold);
		free(c->old);
		c->old = now;
		c->n = c->nold;
		c->nold = k;
	}
}

int edit_undo(int redo, struct pos *at, struct pos *mark)
{
	struct step **from = redo ? &redos : &undos, **to = redo ? &undos : &redos;
	struct step *s = *from;
	struct change *c, *back = NULL;

	if (!s || open_step)
		return 0;
	*from = s->next;
	while ((c = s->c)) {		/* and the list turned round */
		s->c = c->next;
		swap(c);
		c->next = back;
		back = c;
	}
	s->c = back;
	for (c = back; c; c = c->next)
		if (c->tbl)
			touch_table(c->tbl);
	s->next = *to;
	*to = s;
	cur = s->story;
	*at = s->at[redo];
	*mark = s->mark[redo];
	going_on = 0;
	doc_changed = now() != saved;
	return 1;
}

/* ---------- the changes ---------- */

struct pos ed_insert(struct pos at, const u16 *s, int n, int look)
{
	int k;

	for (;;) {
		for (k = 0; k < n && s[k] != '\r'; k++)
			;
		if (k) {
			para_insert(own(at.p), at.i, s, k, look);
			at.i += k;
		}
		if (k == n)
			return at;
		at = ed_split(at);
		s += k + 1;
		n -= k + 1;
	}
}

/* a new paragraph from here on; \r in ed_insert() */
struct pos ed_split(struct pos at)
{
	struct para *p = own(at.p), *q;
	struct par w = pars[p->par];
	int look = look_before(p, at.i), end = at.i == p->n;

	q = para_copy(p);
	para_delete(q, 0, at.i);
	para_delete(p, at.i, p->n - at.i);
	if (!p->n)
		p->r[0].look = look;
	w.brk = 0;
	w.start = 0;
	w.rule = 0;
	if (end && styles[w.style].next != w.style) {
		/* after a heading comes text */
		int s = styles[w.style].next;

		w = styles[s].p;
		q->r[0].look = look_id(&styles[s].l);
	} else if (end) {
		q->r[0].look = look;
	}
	q->par = par_id(&w);
	put_paras(at.p + 1, 0, &q, 1);
	return POS(at.p + 1, 0);
}

/* the second paragraph's text goes on in the first */
static void join(struct para *a, const struct para *b, int from)
{
	int k, i = 0;

	if (!a->n && b->n > from) {	/* nothing left of a: it becomes b */
		a->r[0].look = look_at(b, from);
		a->par = b->par;
	}
	for (k = 0; k < b->nr; k++) {
		int x = i > from ? i : from, y = i + b->r[k].n;

		if (y > x)
			para_insert(a, a->n, b->s + x, y - x, b->r[k].look);
		i = y;
	}
}

struct pos ed_delete(struct pos a, struct pos b)
{
	struct para *pa, *pb;
	int i, ta, tb;

	if (pos_cmp(a, b) >= 0)
		return a;
	pa = ST.p[a.p];
	pb = ST.p[b.p];
	if (a.p == b.p) {
		para_delete(own(a.p), a.i, b.i - a.i);
		return a;
	}
	if (same_cell(pa, pb)) {
		pa = own(a.p);
		pb = ST.p[b.p];
		para_delete(pa, a.i, pa->n - a.i);
		join(pa, pb, b.i);
		put_paras(a.p + 1, b.p - a.p, NULL, 0);
		return a;
	}
	/* it begins or ends in a table: that one's cells are emptied but stay,
	 * tables in between go */
	ta = pa->tbl;
	tb = pb->tbl;
	for (i = b.p; i >= a.p; i--) {
		struct para *p = ST.p[i];
		int from = i == a.p ? a.i : 0, to = i == b.p ? b.i : p->n;

		if (p->tbl && (p->tbl == ta || p->tbl == tb)) {
			if (to > from)
				para_delete(own(i), from, to - from);
			if (i > a.p && i < b.p && same_cell(ST.p[i - 1], ST.p[i]))
				put_paras(i, 1, NULL, 0);
		} else if (i == a.p || i == b.p) {
			if (to > from)
				para_delete(own(i), from, to - from);
		} else {
			put_paras(i, 1, NULL, 0);
		}
	}
	return a;
}

void ed_look(struct pos a, struct pos b, int mask, const struct look *l)
{
	int i;

	for (i = a.p; i <= b.p; i++) {
		struct para *p = ST.p[i];
		int from = i == a.p ? a.i : 0, to = i == b.p ? b.i : p->n;

		if (from < to || !p->n)
			para_look(own(i), from, to, mask, l);
	}
}

static void par_mix(struct par *o, int mask, const struct par *p)
{
	if (mask & P_STYLE) o->style = p->style;
	if (mask & P_ALIGN) o->align = p->align;
	if (mask & P_LIST) {
		o->list = p->list;
		o->fmt = p->fmt;
		o->num = p->num;
		o->start = p->start;
	}
	if (mask & P_LEVEL) o->level = p->level;
	if (mask & P_BREAK) o->brk = p->brk;
	if (mask & P_KEEP) o->keep = p->keep;
	if (mask & P_TABS) {
		o->ntab = p->ntab;
		memcpy(o->tab, p->tab, sizeof(o->tab));
		memcpy(o->tabkind, p->tabkind, sizeof(o->tabkind));
		memcpy(o->lead, p->lead, sizeof(o->lead));
	}
	if (mask & P_LEFT) o->left = p->left;
	if (mask & P_RIGHT) o->right = p->right;
	if (mask & P_FIRST) o->first = p->first;
	if (mask & P_BEFORE) o->before = p->before;
	if (mask & P_AFTER) o->after = p->after;
	if (mask & P_LINE) o->line = p->line;
	if (mask & P_BACK) o->back = p->back;
	if (mask & P_RULE) o->rule = p->rule;
	if (mask & P_TIGHT) o->tight = p->tight;
}

void ed_par(int a, int b, int mask, const struct par *p)
{
	for (; a <= b; a++) {
		struct par w = pars[ST.p[a]->par];
		int id;

		par_mix(&w, mask, p);
		id = par_id(&w);
		if (id != ST.p[a]->par)
			own(a)->par = id;
	}
}

/* what is different from the style stays: a bold word in a heading */
static int look_diff(const struct look *a, const struct look *b)
{
	return (a->font != b->font ? L_FONT : 0) | (a->size != b->size ? L_SIZE : 0) |
		(a->bold != b->bold ? L_BOLD : 0) | (a->italic != b->italic ? L_ITALIC : 0) |
		(a->under != b->under ? L_UNDER : 0) | (a->strike != b->strike ? L_STRIKE : 0) |
		(a->colour != b->colour ? L_COLOUR : 0) | (a->back != b->back ? L_BACK : 0) |
		(a->space != b->space ? L_SPACE : 0);
}

void ed_style(int a, int b, int style)
{
	for (; a <= b; a++) {
		struct para *p = own(a);
		struct par w = pars[p->par], new = styles[style].p;
		const struct style *was = &styles[w.style], *s = &styles[style];
		int k;

		new.style = style;
		new.brk = w.brk;
		if (w.list) {			/* it stays in its list */
			new.list = w.list;
			new.fmt = w.fmt;
			new.num = w.num;
			new.level = w.level;
			new.start = w.start;
			new.left = w.left;
			new.first = w.first;
		}
		p->par = par_id(&new);
		for (k = 0; k < p->nr; k++) {
			struct look l = looks[p->r[k].look];
			int keep = p->nr == 1 ? look_diff(&l, &was->l) &
				(L_COLOUR | L_BACK) : look_diff(&l, &was->l);

			look_mix(&l, L_FONT | L_SIZE | L_BOLD | L_ITALIC | L_UNDER |
				 L_STRIKE | L_COLOUR | L_BACK | L_SPACE, &s->l);
			look_mix(&l, keep, &looks[p->r[k].look]);
			p->r[k].look = look_id(&l);
		}
		runs_tidy(p);
	}
}

/* ---------- copies ---------- */

int copy_paras(struct pos a, struct pos b, struct para ***out)
{
	int i, n = b.p - a.p + 1;
	struct para **o = xalloc(n * sizeof(*o));

	for (i = 0; i < n; i++) {
		struct para *p = o[i] = para_copy(ST.p[a.p + i]);

		if (i == n - 1)
			para_delete(p, b.i, p->n - b.i);
		if (i == 0)
			para_delete(p, 0, a.i);
		/* cells of a table that isn't all there are only paragraphs */
	}
	*out = o;
	return n;
}

/* a table that is all in the n paragraphs: a new one like it */
static int table_again(struct para **p, int n, int i)
{
	int id = p[i]->tbl, k, r = 0, c = 0, cells = 0, have = 0;
	struct table *t = tables[id];

	for (r = 0; r < t->rows; r++)
		for (c = 0; c < t->cols; c++)
			cells += CELL(t, r, c).cs != 0;
	for (k = i; k < n && p[k]->tbl == id; k++)
		have += k == i || !same_cell(p[k], p[k - 1]);
	return have == cells ? table_add(table_copy(t)) : 0;
}

struct pos ed_paste(struct pos at, struct para **p, int n)
{
	struct para *first = own(at.p), *tail, **mid;
	int i, k = 0, in = first->tbl, row = first->row, col = first->col, id = 0, new = 0;

	if (!n)
		return at;
	if (n == 1) {
		int len = p[0]->n, pos = 0, r;

		if (!first->n && !p[0]->tbl)
			first->par = p[0]->par;
		for (r = 0; r < p[0]->nr; r++) {
			para_insert(first, at.i + pos, p[0]->s + pos, p[0]->r[r].n,
				    p[0]->r[r].look);
			pos += p[0]->r[r].n;
		}
		return POS(at.p, at.i + len);
	}
	tail = para_copy(first);
	para_delete(tail, 0, at.i);
	para_delete(first, at.i, first->n - at.i);
	mid = xalloc((n + 2) * sizeof(*mid));
	i = 0;
	if (!p[0]->tbl) {
		join(first, p[0], 0);
		i = 1;
	}
	for (; i < n; i++) {
		struct para *q = para_copy(p[i]);

		if (q->tbl != id) {
			id = q->tbl;
			new = id && !in ? table_again(p, n, i) : 0;
		}
		q->tbl = new;
		if (in) {
			q->tbl = in;
			q->row = row;
			q->col = col;
		}
		mid[k++] = q;
	}
	if (k && !mid[k - 1]->tbl == !in && (in || !mid[k - 1]->tbl)) {
		/* the text after it goes on in the last one */
		at = POS(at.p + k, mid[k - 1]->n);
		join(mid[k - 1], tail, 0);
		para_free(tail);
	} else {
		mid[k++] = tail;
		at = POS(at.p + k, 0);
	}
	put_paras(at.p - k + 1, 0, mid, k);
	free(mid);
	return at;
}

char *text_of(struct pos a, struct pos b)
{
	struct buf o = { 0 };
	int i;

	for (i = a.p; i <= b.p; i++) {
		struct para *p = ST.p[i];
		int from = i == a.p ? a.i : 0, to = i == b.p ? b.i : p->n;

		while (from < to) {
			char t[3 * 64];
			u16 s[64];
			int k, n = 0;

			for (k = from; k < to && n < 60; k++)
				if (p->s[k] != OBJ)
					s[n++] = p->s[k];
			buf_add(&o, t, u8_of(s, n, t));
			from = k;
		}
		if (i < b.p)
			buf_add(&o, p->tbl && ST.p[i + 1]->tbl == p->tbl &&
				ST.p[i + 1]->row == p->row &&
				ST.p[i + 1]->col != p->col ? "\t" : "\n", 1);
	}
	buf_add(&o, "", 0);
	return o.s;
}

/* ---------- changes to tables ---------- */

int cell_paras(int tbl, int row, int col, int *a, int *b)
{
	int i;

	*a = *b = -1;
	for (i = 0; i < ST.n; i++) {
		struct para *p = ST.p[i];

		if (p->tbl != tbl || (row >= 0 && p->row != row) ||
		    (col >= 0 && p->col != col))
			continue;
		if (*a < 0)
			*a = i;
		*b = i;
	}
	return *a >= 0;
}

static struct para *cell_para(int tbl, int row, int col, const struct para *like)
{
	struct para *p = like ? para_new(like->par, look_at(like, 0)) :
		para_new(par_id(&styles[0].p), look_id(&styles[0].l));

	p->tbl = tbl;
	p->row = row;
	p->col = col;
	return p;
}

struct pos ed_table(struct pos at, int rows, int cols, int width)
{
	struct table *t = table_new(rows, cols);
	struct para **new = xalloc((rows * cols + 2) * sizeof(*new));
	int id, r, c, n = 0, where;

	for (c = 0; c < cols; c++)
		t->width[c] = width / cols;
	id = table_add(t);
	if (at.i > 0)
		at = ed_split(at);
	where = at.p;
	for (r = 0; r < rows; r++)
		for (c = 0; c < cols; c++)
			new[n++] = cell_para(id, r, c, NULL);
	put_paras(where, 0, new, n);
	free(new);
	/* a table can't be right above another one, or they would be one */
	return POS(where, 0);
}

void ed_table_delete(int tbl)
{
	int a, b;

	if (cell_paras(tbl, -1, -1, &a, &b))
		put_paras(a, b - a + 1, NULL, 0);
}

/* its paragraphs go cell by cell, row by row; taking away a row or a column
 * that a big cell began in may have mixed them up */
static void table_order(int tbl)
{
	int a, b, i, k, bad = 0;
	struct para **p;

	if (!cell_paras(tbl, -1, -1, &a, &b))
		return;
#define PLACE(q)	((q)->row * 1000 + (q)->col)
	for (i = a; i < b; i++)
		bad |= PLACE(ST.p[i]) > PLACE(ST.p[i + 1]);
	if (!bad)
		return;
	p = xalloc((b - a + 1) * sizeof(*p));
	for (i = a; i <= b; i++) {
		struct para *q = para_copy(ST.p[i]);

		for (k = i - a; k > 0 && PLACE(p[k - 1]) > PLACE(q); k--)
			p[k] = p[k - 1];
		p[k] = q;
	}
	put_paras(a, b - a + 1, p, b - a + 1);
	free(p);
}

void ed_table_row(int tbl, int row, int add)
{
	struct table *t = own_table(tbl);
	int a, b, c, i, r, rows = t->rows + (add ? 1 : -1), *least;
	struct cell *cell;

	if (!rows) {
		ed_table_delete(tbl);
		return;
	}
	cell = xalloc(rows * t->cols * sizeof(*cell));
	least = xalloc(rows * sizeof(int));
	for (r = 0; r < rows; r++) {
		int from = add ? (r > row ? r - 1 : r == row ? -1 : r) : r >= row ? r + 1 : r;

		least[r] = t->least[from < 0 ? (row ? row - 1 : 0) : from];
		for (c = 0; c < t->cols; c++)
			cell[r * t->cols + c] = from < 0 ?
				(struct cell){ 1, 1, 0, 0, NO_COLOUR } : CELL(t, from, c);
	}
	/* cells over several rows: one that the row goes through is one longer
	 * or shorter; when its first row goes, the next one has it */
	for (r = 0; r < t->rows; r++)
		for (c = 0; c < t->cols; c++) {
			struct cell k = CELL(t, r, c);
			int j, m = r + k.rs;

			if (k.rs < 2 || !k.cs)
				continue;
			if (add && r < row && m > row) {
				cell[r * t->cols + c].rs++;
				for (j = 0; j < k.cs; j++)
					cell[row * t->cols + c + j].cs = 0;
			} else if (!add && r < row && m > row) {
				cell[r * t->cols + c].rs--;
			} else if (!add && r == row) {
				cell[r * t->cols + c] = k;
				cell[r * t->cols + c].rs--;
			}
		}
	if (add) {
		struct para **new = xalloc(t->cols * sizeof(*new));
		int n = 0, at;

		if (row < t->rows) {
			for (r = row, at = -1; r < t->rows && at < 0; r++)
				cell_paras(tbl, r, -1, &at, &b);
			if (at < 0)
				cell_paras(tbl, -1, -1, &a, &at), at++;
		} else {
			cell_paras(tbl, -1, -1, &a, &at);
			at++;
		}
		for (i = at; i < ST.n && ST.p[i]->tbl == tbl; i++)
			own(i)->row++;
		for (c = 0; c < t->cols; c++)
			if (cell[row * t->cols + c].cs) {
				int from = row ? row - 1 : 1;

				new[n++] = cell_para(tbl, row, c,
					cell_paras(tbl, from, c, &a, &b) ? ST.p[a] : NULL);
			}
		put_paras(at, 0, new, n);
		free(new);
	} else {
		for (i = ST.n - 1; i >= 0; i--) {
			struct para *p = ST.p[i];

			if (p->tbl != tbl || p->row < row)
				continue;
			if (p->row > row || CELL(t, row, p->col).rs > 1) {
				if (p->row > row)
					own(i)->row--;
			} else {
				put_paras(i, 1, NULL, 0);
			}
		}
	}
	free(t->cell);
	free(t->least);
	t->cell = cell;
	t->least = least;
	t->rows = rows;
	table_order(tbl);
}

void ed_table_col(int tbl, int col, int add)
{
	struct table *t = own_table(tbl);
	int a, b, c, r, i, cols = t->cols + (add ? 1 : -1), sum = 0, new = 0;
	struct cell *cell;
	int *width;

	if (!cols) {
		ed_table_delete(tbl);
		return;
	}
	if (cols > 60)
		return;
	width = xalloc(cols * sizeof(int));
	cell = xalloc(t->rows * cols * sizeof(*cell));
	for (c = 0; c < t->cols; c++)
		sum += t->width[c];
	for (c = 0; c < cols; c++) {
		int from = add ? (c > col ? c - 1 : c == col ? -1 : c) : c >= col ? c + 1 : c;

		width[c] = from < 0 ? sum / t->cols : t->width[from];
		new += width[c];
		for (r = 0; r < t->rows; r++)
			cell[r * cols + c] = from < 0 ?
				(struct cell){ 1, 1, 0, 0, NO_COLOUR } : CELL(t, r, from);
	}
	for (c = 0; c < cols; c++)	/* the table stays as wide as it was */
		width[c] = (int)((long long)width[c] * sum / (new ? new : 1));
	for (r = 0; r < t->rows; r++)
		for (c = 0; c < t->cols; c++) {
			struct cell k = CELL(t, r, c);
			int j, m = c + k.cs;

			if (k.cs < 2)
				continue;
			if (add && c < col && m > col) {
				cell[r * cols + c].cs++;
				for (j = 0; j < k.rs; j++)
					cell[(r + j) * cols + col].cs = 0;
			} else if (!add && c < col && m > col) {
				cell[r * cols + c].cs--;
			} else if (!add && c == col) {
				cell[r * cols + c] = k;
				cell[r * cols + c].cs--;
			}
		}
	for (i = ST.n - 1; i >= 0; i--) {
		struct para *p = ST.p[i];

		if (p->tbl != tbl)
			continue;
		if (add) {
			if (p->col >= col)
				own(i)->col++;
		} else if (p->col > col) {
			own(i)->col--;
		} else if (p->col == col && CELL(t, p->row, col).cs < 2) {
			put_paras(i, 1, NULL, 0);
		}
	}
	free(t->cell);
	free(t->width);
	t->cell = cell;
	t->width = width;
	c = t->cols;
	t->cols = cols;
	if (!add) {
		table_order(tbl);
		return;
	}
	for (r = 0; r < t->rows; r++) {
		struct para *p;
		int at = -1, k;

		if (!cell[r * cols + col].cs)
			continue;
		/* before the next cell there is in the row, or the next row */
		for (k = col + 1; k < cols && at < 0; k++)
			if (cell_paras(tbl, r, k, &a, &b))
				at = a;
		for (k = col - 1; k >= 0 && at < 0; k--)
			if (cell_paras(tbl, r, k, &a, &b))
				at = b + 1;
		if (at < 0) {		/* all its cells belong to rows above */
			for (k = r - 1; k >= 0 && at < 0; k--)
				if (cell_paras(tbl, k, -1, &a, &b))
					at = b + 1;
		}
		if (at < 0)
			continue;
		p = cell_para(tbl, r, col, at > 0 && ST.p[at - 1]->tbl == tbl ?
			      ST.p[at - 1] : NULL);
		put_paras(at, 0, &p, 1);
	}
}
