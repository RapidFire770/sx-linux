/*
 * cells.c - the sheets and what is in them, the looks, and every change to
 * them, which Undo can take back.
 *
 * A change goes into the list of its step as a record of what was there
 * before. Undo goes through the list from its end and swaps each record with
 * what is there now, so the same list is then good for Redo. Rows that go
 * away are emptied first, cell by cell, and only then taken out; so bringing
 * them back is the same work the other way round. What such a move does to a
 * formula can't always be turned back (a reference to a row that is gone), so
 * those are kept as they were: a record that is only read (KEEP).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sheet.h"

/* ---------- strings ---------- */

static struct str **table;
static int ntable, nkept;

struct str *str_room(int n)
{
	struct str *s = xalloc(sizeof(*s) + n);

	s->ref = 1;
	s->n = n;
	return s;
}

struct str *str_new(const char *t, int n)
{
	struct str *s;

	if (n < 0)
		n = strlen(t);
	s = str_room(n);
	memcpy(s->s, t, n);
	return s;
}

static u32 hash_of(const void *p, int n)
{
	const uchar *s = p;
	u32 h = 5381;

	while (n--)
		h = (h << 5) + h + *s++;
	return h ? h : 1;
}

static void table_grow(void)
{
	int n = ntable ? 2 * ntable : 256, i;
	struct str **t = xalloc(n * sizeof(*t)), *s, *next;

	for (i = 0; i < ntable; i++)
		for (s = table[i]; s; s = next) {
			next = s->next;
			s->next = t[s->hash & (n - 1)];
			t[s->hash & (n - 1)] = s;
		}
	free(table);
	table = t;
	ntable = n;
}

struct str *str_keep(struct str *s)
{
	struct str *q;
	u32 h;

	if (s->hash)
		return s;
	h = hash_of(s->s, s->n);
	if (nkept >= ntable)
		table_grow();
	for (q = table[h & (ntable - 1)]; q; q = q->next)
		if (q->hash == h && q->n == s->n && !memcmp(q->s, s->s, s->n)) {
			str_put(s);
			return str_get(q);
		}
	s->hash = h;
	s->next = table[h & (ntable - 1)];
	table[h & (ntable - 1)] = s;
	nkept++;
	return s;
}

void str_put(struct str *s)
{
	struct str **q;

	if (!s || --s->ref)
		return;
	if (s->hash) {
		for (q = &table[s->hash & (ntable - 1)]; *q != s; q = &(*q)->next)
			;
		*q = s->next;
		nkept--;
	}
	free(s);
}

const char *const err_name[NERR] = {
	"", "#NULL!", "#DIV/0!", "#VALUE!", "#REF!", "#NAME?", "#NUM!", "#N/A", "Err:522"
};

int err_of(const char *s, int n)
{
	int i;

	for (i = 1; i < NERR; i++)
		if ((int)strlen(err_name[i]) == n && !strncasecmp(s, err_name[i], n))
			return i;
	return 0;
}

/* ---------- looks ---------- */

struct xf *xfs;
int nxfs;
static int xfcap;
char *fontnames[250];
int nfontnames;

int font_num(const char *name)
{
	int i;

	for (i = 0; i < nfontnames; i++)
		if (!strcasecmp(fontnames[i], name))
			return i;
	if (nfontnames == 250)
		return 0;
	fontnames[nfontnames] = xstrdup(name);
	return nfontnames++;
}

int xf_family(const struct xf *x)
{
	static schar known[250];	/* 1 more than it is */

	if (!known[x->font])
		known[x->font] = 1 + family_of(fontnames[x->font]);
	return known[x->font] - 1;
}

int xf_id(const struct xf *x)
{
	static int last;
	int i;

	if (last < nxfs && !memcmp(&xfs[last], x, sizeof(*x)))
		return last;
	for (i = 0; i < nxfs; i++)
		if (!memcmp(&xfs[i], x, sizeof(*x)))
			return last = i;
	if (nxfs == 65535)
		return 0;
	GROW(xfs, nxfs, xfcap);
	xfs[nxfs] = *x;
	return last = nxfs++;
}

void xf_usual(const struct xf *x)
{
	xfs[0] = *x;
}

/* ---------- sheets ---------- */

struct sheet **sheets, **by_id;
int nsheets, now, nids, book_changed;
static int sheetcap, idcap;

void cell_free(struct cell *c)
{
	if (c->type == C_STR)
		str_put(c->s);
	else if (c->type == C_FORM)
		form_free(c->f);
	c->type = C_NONE;
}

static void crit_free(struct filter *f, int n)
{
	int i;

	for (i = 0; i < n; i++)
		free(f[i].is);
	free(f);
}

void chart_free(struct chart *c)
{
	while (c) {
		struct chart *next = c->next;

		free(c->title);
		free(c);
		c = next;
	}
}

struct chart *chart_new(struct sheet *s)
{
	static int id;
	struct chart **q = &s->charts;

	while (*q)
		q = &(*q)->next;
	*q = xalloc(sizeof(**q));
	(*q)->id = ++id;
	return *q;
}

struct chart *chart_copy(const struct chart *c)
{
	struct chart *first = NULL, **q = &first;

	for (; c; c = c->next) {
		*q = xalloc(sizeof(**q));
		**q = *c;
		(*q)->title = c->title ? xstrdup(c->title) : NULL;
		(*q)->next = NULL;
		q = &(*q)->next;
	}
	return first;
}

static void sheet_free(struct sheet *s)
{
	int i, k;

	for (i = 0; i < s->ncol; i++) {
		for (k = 0; k < s->col[i].n; k++)
			cell_free(&s->col[i].c[k]);
		free(s->col[i].c);
	}
	free(s->col);
	free(s->rat);
	free(s->merge);
	crit_free(s->crit, s->ncrit);
	chart_free(s->charts);
	free(s->name);
	free(s);
}

static void put_in(struct sheet *s, int at)
{
	int i;

	GROW(sheets, nsheets, sheetcap);
	if (at > nsheets || at < 0)
		at = nsheets;
	for (i = nsheets++; i > at; i--)
		sheets[i] = sheets[i - 1];
	sheets[at] = s;
}

static int take_out(struct sheet *s)
{
	int i, at = sheet_index(s->id);

	for (i = at; i + 1 < nsheets; i++)
		sheets[i] = sheets[i + 1];
	nsheets--;
	return at;
}

struct sheet *sheet_new(const char *name, int at)
{
	struct sheet *s = xalloc(sizeof(*s));

	s->name = xstrdup(name);
	s->width = 1280;		/* 0.89 inch */
	s->high = 256;			/* 0.18 inch: 17 pixels */
	s->filt.r0 = s->print.r0 = -1;
	s->zoom = 100;
	s->places = 1;
	GROW(by_id, nids, idcap);
	s->id = nids;
	by_id[nids++] = s;
	put_in(s, at);
	return s;
}

int sheet_index(int id)
{
	int i;

	for (i = 0; i < nsheets; i++)
		if (sheets[i]->id == id)
			return i;
	return -1;
}

int sheet_find(const char *name, int n)
{
	int i;

	for (i = 0; i < nsheets; i++)
		if ((int)strlen(sheets[i]->name) == n && !strncasecmp(sheets[i]->name, name, n))
			return sheets[i]->id;
	return -1;
}

int name_ok(const char *s)
{
	return *s && strlen(s) < 100 && !strpbrk(s, "[]*?:/\\") && *s != '\'' &&
		s[strlen(s) - 1] != '\'';
}

void book_clear(void)
{
	struct xf x;
	int i;

	step_forget();
	calc_clear();
	for (i = 0; i < nsheets; i++)
		sheet_free(sheets[i]);
	nsheets = nids = now = 0;
	for (i = 0; i < nnames; i++) {
		free(names[i].name);
		code_put(names[i].code);
	}
	nnames = 0;
	nxfs = 0;
	memset(&x, 0, sizeof(x));
	x.colour = x.back = NO_COLOUR;
	x.font = font_num("Liberation Sans");
	x.size = 20;
	xf_id(&x);
	fmt_id("General");
	book_changed = 0;
}

void book_new(void)
{
	book_clear();
	sheet_new("Sheet1", 0);
}

/* ---------- where things are ---------- */

int col_first(const struct col *k, int row)
{
	int a = 0, b = k->n;

	if (!b || k->c[b - 1].row < row)
		return b;
	/* mostly there are no gaps */
	a = row - k->c[0].row;
	if (a <= 0)
		return 0;
	if (a < b && k->c[a].row == row)
		return a;
	if (a < b)
		b = a;			/* rows only grow: it can't be later */
	a = 0;
	while (a < b) {
		int m = (a + b) >> 1;

		if (k->c[m].row < row)
			a = m + 1;
		else
			b = m;
	}
	return a;
}

struct cell *cell_at(const struct sheet *s, int row, int col)
{
	const struct col *k;
	int i;

	if (col >= s->ncol)
		return NULL;
	k = &s->col[col];
	i = col_first(k, row);
	return i < k->n && k->c[i].row == row ? &k->c[i] : NULL;
}

struct col *col_make(struct sheet *s, int col)
{
	while (s->ncol <= col) {
		struct col *k;

		GROW(s->col, s->ncol, s->colcap);
		k = &s->col[s->ncol++];
		memset(k, 0, sizeof(*k));
		k->width = s->width;
		s->places = 1;
	}
	return &s->col[col];
}

struct cell *cell_make(struct sheet *s, int row, int col)
{
	struct col *k = col_make(s, col);
	int i = col_first(k, row);

	if (i < k->n && k->c[i].row == row)
		return &k->c[i];
	if (k->n == k->cap) {
		k->cap = k->cap < 8 ? 8 : k->cap + k->cap / 2;
		k->c = xrealloc(k->c, k->cap * sizeof(*k->c));
	}
	memmove(k->c + i + 1, k->c + i, (k->n - i) * sizeof(*k->c));
	k->n++;
	memset(&k->c[i], 0, sizeof(*k->c));
	k->c[i].row = row;
	k->c[i].style = k->style;
	return &k->c[i];
}

static void cell_drop(struct sheet *s, int row, int col)
{
	struct col *k = &s->col[col];
	int i = col_first(k, row);

	memmove(k->c + i, k->c + i + 1, (k->n - i - 1) * sizeof(*k->c));
	k->n--;
}

static int rat_first(const struct sheet *s, int row)
{
	int a = 0, b = s->nrat;

	while (a < b) {
		int m = (a + b) >> 1;

		if (s->rat[m].row < row)
			a = m + 1;
		else
			b = m;
	}
	return a;
}

struct rowat *row_at(const struct sheet *s, int row)
{
	int i = rat_first(s, row);

	return i < s->nrat && s->rat[i].row == row ? &s->rat[i] : NULL;
}

struct rowat *row_make(struct sheet *s, int row)
{
	int i = rat_first(s, row);

	if (i < s->nrat && s->rat[i].row == row)
		return &s->rat[i];
	GROW(s->rat, s->nrat, s->ratcap);
	memmove(s->rat + i + 1, s->rat + i, (s->nrat - i) * sizeof(*s->rat));
	s->nrat++;
	memset(&s->rat[i], 0, sizeof(*s->rat));
	s->rat[i].row = row;
	s->rat[i].high = s->high;
	s->places = 1;
	return &s->rat[i];
}

int col_width(const struct sheet *s, int col)
{
	return col >= s->ncol ? s->width : s->col[col].hidden ? 0 : s->col[col].width;
}

int row_high(const struct sheet *s, int row)
{
	struct rowat *r = row_at(s, row);

	return !r ? s->high : r->hidden ? 0 : r->high;
}

int style_at(const struct sheet *s, int row, int col)
{
	struct cell *c = cell_at(s, row, col);
	struct rowat *r;

	if (c)
		return c->style;
	r = row_at(s, row);
	if (r && r->style)
		return r->style;
	return col < s->ncol ? s->col[col].style : 0;
}

void extent(const struct sheet *s, int *rows, int *cols)
{
	int i;

	*rows = *cols = 0;
	for (i = 0; i < s->ncol; i++)
		if (s->col[i].n) {
			int r = s->col[i].c[s->col[i].n - 1].row + 1;

			*cols = i + 1;
			if (r > *rows)
				*rows = r;
		}
}

struct area *merge_at(const struct sheet *s, int row, int col)
{
	int i;

	for (i = 0; i < s->nmerge; i++)
		if (in_area(&s->merge[i], row, col))
			return &s->merge[i];
	return NULL;
}

int value_of(const struct cell *c, double *v, struct str **s, int *err)
{
	int type;

	if (!c)
		return C_NONE;
	type = c->type;
	if (type == C_FORM) {
		struct form *f = c->f;

		if (f->state & FS_DIRTY)
			calc_form(f);
		type = f->type;
		if (type == C_STR)
			*s = f->s;
		else if (type == C_ERR)
			*err = f->err;
		else
			*v = f->v;
		return type;
	}
	if (type == C_STR)
		*s = c->s;
	else if (type == C_ERR)
		*err = c->err;
	else
		*v = c->v;
	return type;
}

void area_order(struct area *a)
{
	int t;

	if (a->r0 > a->r1) {
		t = a->r0;
		a->r0 = a->r1;
		a->r1 = t;
	}
	if (a->c0 > a->c1) {
		t = a->c0;
		a->c0 = a->c1;
		a->c1 = t;
	}
}

int in_area(const struct area *a, int row, int col)
{
	return row >= a->r0 && row <= a->r1 && col >= a->c0 && col <= a->c1;
}

/* a copy for another place: the string or the code is the same one */
void cell_copy(struct cell *to, const struct cell *from, struct sheet *s, int row, int col)
{
	*to = *from;
	to->row = row;
	if (from->type == C_STR) {
		str_get(to->s);
	} else if (from->type == C_FORM) {
		to->f = form_new(code_get(from->f->code), s->id, row, col);
		/* what it was, until it is worked out */
		to->f->type = from->f->type;
		if (to->f->type == C_STR)
			to->f->s = str_get(from->f->s);
		else if (to->f->type == C_ERR)
			to->f->err = from->f->err;
		else
			to->f->v = from->f->v;
	}
}

/* ---------- the records ---------- */

struct own {				/* what keep_sheet() keeps */
	struct area *merge;
	int nmerge;
	struct filter *crit;
	int ncrit;
	int fr, fc, nogrid, landscape, fit, a4, print_grid, print_heads, width, high;
	struct area filt, print;
};

struct rec {
	uchar kind, keep;
	int sheet, row, col;
	union {
		struct cell cell;
		struct { int width, style, hidden; } c;
		struct { int high, style; uchar hidden, set, there; } r;
		struct { int cols, n; } shift;
		struct own *own;
		struct chart *charts;
		struct sheet *gone;		/* NULL: it was added */
		struct { char *name; int at, hidden; } tab;
		struct code *code;
	} u;
};
enum { R_CELL, R_COL, R_ROW, R_SHIFT, R_OWN, R_CHARTS, R_SHEET, R_TAB, R_NAME };

struct step {
	const char *what;
	struct rec *r;
	int n, cap;
	/* the cursor, before and after */
	int sheet[2], row[2], col[2];
};
#define MAXSTEPS 60
#define MAXRECS	 40000			/* about 1 MB of them */
static struct step *steps[MAXSTEPS + 1];
static int nsteps, at;			/* at: how many aren't undone */
static int saved;			/* at, when it was saved; -1: never again */
static int deep;
static struct step *cur;

static struct rec *rec(int kind, struct sheet *s, int row, int col)
{
	struct rec *r;

	GROW(cur->r, cur->n, cur->cap);
	r = &cur->r[cur->n++];
	memset(r, 0, sizeof(*r));
	r->kind = kind;
	r->sheet = s ? s->id : 0;
	r->row = row;
	r->col = col;
	return r;
}

static void own_free(struct own *o)
{
	free(o->merge);
	crit_free(o->crit, o->ncrit);
	free(o);
}

static void step_free(struct step *t)
{
	int i;

	for (i = 0; i < t->n; i++) {
		struct rec *r = &t->r[i];

		switch (r->kind) {
		case R_CELL: cell_free(&r->u.cell); break;
		case R_OWN: own_free(r->u.own); break;
		case R_CHARTS: chart_free(r->u.charts); break;
		case R_SHEET:
			if (r->u.gone)
				sheet_free(r->u.gone);
			break;
		case R_TAB: free(r->u.tab.name); break;
		case R_NAME: code_put(r->u.code); break;
		}
	}
	free(t->r);
	free(t);
}

static void where(struct step *t, int k)
{
	if (!nsheets)
		return;
	t->sheet[k] = SH->id;
	t->row[k] = SH->row;
	t->col[k] = SH->col0;
}

void step_begin(const char *what)
{
	if (deep++)
		return;
	cur = xalloc(sizeof(*cur));
	cur->what = what;
	where(cur, 0);
}

void step_end(void)
{
	int i, n;

	if (--deep)
		return;
	calc_now();
	if (!cur->n) {
		step_free(cur);
		cur = NULL;
		return;
	}
	where(cur, 1);
	while (nsteps > at)
		step_free(steps[--nsteps]);
	if (saved > at)
		saved = -1;
	steps[nsteps++] = cur;
	at = nsteps;
	cur = NULL;
	/* the oldest go when there are too many */
	for (i = nsteps - 1, n = 0; i > 0; i--) {
		n += steps[i]->n;
		if (n + steps[i - 1]->n > MAXRECS || nsteps - i >= MAXSTEPS)
			break;
	}
	if (i > 0) {
		int k;

		for (k = 0; k < i; k++)
			step_free(steps[k]);
		memmove(steps, steps + i, (nsteps - i) * sizeof(*steps));
		nsteps -= i;
		at -= i;
		saved = saved < i ? -1 : saved - i;
	}
	book_changed = at != saved;
}

void step_forget(void)
{
	while (nsteps)
		step_free(steps[--nsteps]);
	at = saved = 0;
	book_changed = 0;
}

void book_saved(void)
{
	saved = at;
	book_changed = 0;
}

const char *step_name(int redo)
{
	return redo ? at < nsteps ? steps[at]->what : NULL : at ? steps[at - 1]->what : NULL;
}

/* ---------- the changes themselves; they don't know of steps ---------- */

static void forms_join(struct sheet *s, int on)
{
	int i, k;

	for (i = 0; i < s->ncol; i++)
		for (k = 0; k < s->col[i].n; k++)
			if (s->col[i].c[k].type == C_FORM)
				form_chain(s->col[i].c[k].f, on);
}

/* what is in *c goes in, and what was there comes out */
static void swap_cell(struct sheet *s, int row, int col, struct cell *c)
{
	struct cell *q = cell_at(s, row, col), old;
	int usual;

	calc_touch(s->id, row, col);
	if (q) {
		old = *q;
	} else {
		memset(&old, 0, sizeof(old));
		old.row = row;
		old.pad = 1;		/* there was none at all */
	}
	usual = c->type == C_NONE && c->pad;
	if (usual) {
		if (q)
			cell_drop(s, row, col);
	} else {
		if (!q)
			q = cell_make(s, row, col);
		*q = *c;
		q->pad = 0;
		q->row = row;
		if (q->type == C_FORM) {
			q->f->row = row;
			q->f->col = col;
			form_chain(q->f, 1);
			q->f->state |= FS_DIRTY;
		}
	}
	if (old.type == C_FORM)
		form_chain(old.f, 0);
	*c = old;
}

static struct own *own_of(const struct sheet *s)
{
	struct own *o = xalloc(sizeof(*o));
	int i;

	o->nmerge = s->nmerge;
	o->merge = xalloc((s->nmerge + 1) * sizeof(*o->merge));
	if (s->nmerge)
		memcpy(o->merge, s->merge, s->nmerge * sizeof(*o->merge));
	o->ncrit = s->ncrit;
	o->crit = xalloc((s->ncrit + 1) * sizeof(*o->crit));
	for (i = 0; i < s->ncrit; i++) {
		o->crit[i].col = s->crit[i].col;
		o->crit[i].is = s->crit[i].is ? xstrdup(s->crit[i].is) : NULL;
	}
	o->fr = s->fr;
	o->fc = s->fc;
	o->nogrid = s->nogrid;
	o->landscape = s->landscape;
	o->a4 = s->a4;
	o->fit = s->fit;
	o->print_grid = s->print_grid;
	o->print_heads = s->print_heads;
	o->filt = s->filt;
	o->print = s->print;
	o->width = s->width;
	o->high = s->high;
	return o;
}

/* takes o */
static void own_back(struct sheet *s, struct own *o)
{
	free(s->merge);
	crit_free(s->crit, s->ncrit);
	s->merge = o->merge;
	s->nmerge = o->nmerge;
	s->mergecap = o->nmerge + 1;
	s->crit = o->crit;
	s->ncrit = o->ncrit;
	s->critcap = o->ncrit + 1;
	s->fr = o->fr;
	s->fc = o->fc;
	s->nogrid = o->nogrid;
	s->landscape = o->landscape;
	s->a4 = o->a4;
	s->fit = o->fit;
	s->print_grid = o->print_grid;
	s->print_heads = o->print_heads;
	s->filt = o->filt;
	s->print = o->print;
	s->width = o->width;
	s->high = o->high;
	s->places = 1;
	free(o);
}

/* where a row or column is after the move; the end of an area goes to the one
 * before a gap, its start to the one after it. -1: it is gone */
static int moved(int v, int from, int n, int end)
{
	if (v < from)
		return v;
	if (n < 0 && v < from - n)
		return end < 0 ? -1 : end ? from - 1 : from;
	return v + n;
}

/* 0: nothing is left of it */
static int area_shift(struct area *a, int cols, int from, int n)
{
	int *p = cols ? &a->c0 : &a->r0, *q = cols ? &a->c1 : &a->r1;
	int most = (cols ? MAXCOL : MAXROW) - 1;

	if (*q == most) {		/* a whole column stays one */
		*p = moved(*p, from, n, 0);
		return *p <= most;
	}
	*p = moved(*p, from, n, 0);
	*q = moved(*q, from, n, 1);
	if (*q > most)
		*q = most;
	return *p <= *q;
}

/* formulas and all else go along; the rows that go away are empty */
static void do_shift(struct sheet *s, int cols, int from, int n)
{
	struct shift h = { s->id, cols, from, n, NULL, 0, 0, 0 };
	struct chart *c;
	int i, k, m, lost;

	/* the references first, when the cells are still at their old places */
	for (i = 0; i < nchain; i++) {
		struct form *f = chain[i];
		struct code *q;
		int r1, c1;

		if (!f)
			continue;
		r1 = f->row;
		c1 = f->col;
		if (f->sheet == s->id) {
			if (cols)
				c1 = moved(c1, from, n, -1);
			else
				r1 = moved(r1, from, n, -1);
		}
		if (!(f->code->flags & CF_REFS))
			continue;
		q = code_shift(f->code, &h, f->sheet, f->row, f->col, r1, c1, &lost);
		if (q != f->code) {
			code_put(f->code);
			f->code = q;
			if (lost)
				f->state |= FS_DIRTY;
		} else {
			code_put(q);
		}
	}
	for (i = 0; i < nnames; i++)
		if (names[i].code) {
			struct code *q = code_shift(names[i].code, &h, OWN, 0, 0, 0, 0, &lost);

			code_put(names[i].code);
			names[i].code = q;
		}
	if (cols) {
		m = -n;
		if (n < 0) {
			for (i = from; i < from + m && i < s->ncol; i++)
				free(s->col[i].c);
			if (from + m < s->ncol)
				memmove(s->col + from, s->col + from + m,
					(s->ncol - from - m) * sizeof(*s->col));
			s->ncol = s->ncol > from + m ? s->ncol - m : s->ncol > from ? from : s->ncol;
		} else if (from < s->ncol) {
			k = s->ncol;
			col_make(s, k + n - 1);
			memmove(s->col + from + n, s->col + from, (k - from) * sizeof(*s->col));
			for (i = from; i < from + n; i++) {
				memset(&s->col[i], 0, sizeof(*s->col));
				s->col[i].width = s->width;
			}
		}
		for (i = from; i < s->ncol; i++)
			for (k = 0; k < s->col[i].n; k++)
				if (s->col[i].c[k].type == C_FORM)
					s->col[i].c[k].f->col = i;
	} else {
		for (i = 0; i < s->ncol; i++) {
			struct col *q = &s->col[i];

			for (k = col_first(q, from); k < q->n; k++) {
				q->c[k].row += n;
				if (q->c[k].type == C_FORM)
					q->c[k].f->row += n;
			}
		}
		for (i = rat_first(s, from); i < s->nrat; i++)
			s->rat[i].row += n;
	}
	for (i = k = 0; i < s->nmerge; i++) {
		struct area a = s->merge[i];

		if (area_shift(&a, cols, from, n) && (a.r0 < a.r1 || a.c0 < a.c1))
			s->merge[k++] = a;
	}
	s->nmerge = k;
	if (s->filt.r0 >= 0) {
		if (!area_shift(&s->filt, cols, from, n)) {
			s->filt.r0 = -1;
			crit_free(s->crit, s->ncrit);
			s->crit = NULL;
			s->ncrit = s->critcap = 0;
		} else if (cols) {
			for (i = k = 0; i < s->ncrit; i++) {
				struct filter f = s->crit[i];

				f.col = moved(f.col, from, n, -1);
				if (f.col < 0)
					free(f.is);
				else
					s->crit[k++] = f;
			}
			s->ncrit = k;
		}
	}
	if (s->print.r0 >= 0 && !area_shift(&s->print, cols, from, n))
		s->print.r0 = -1;
	for (i = 0; i < nsheets; i++)
		for (c = sheets[i]->charts; c; c = c->next) {
			if (sheets[i] == s) {
				if (cols)
					c->col = moved(c->col, from, n, 0);
				else
					c->row = moved(c->row, from, n, 0);
			}
			if (c->data_sheet == s->id && c->data.r0 >= 0 &&
			    !area_shift(&c->data, cols, from, n))
				c->data.r0 = -1;
		}
	s->places = 1;
	/* an area that lost its last rows ends just before the place now */
	if (n < 0 && from)
		from--;
	if (cols)
		calc_area(s->id, &(struct area){ 0, from, MAXROW - 1, MAXCOL - 1 });
	else
		calc_area(s->id, &(struct area){ from, 0, MAXROW - 1, MAXCOL - 1 });
}

static void row_swap(struct sheet *s, struct rec *r)
{
	struct rowat *q = row_at(s, r->row), old = { 0 };
	int there = q != NULL;

	if (q)
		old = *q;
	if (r->u.r.there) {
		q = row_make(s, r->row);
		q->high = r->u.r.high;
		q->style = r->u.r.style;
		q->hidden = r->u.r.hidden;
		q->set = r->u.r.set;
	} else if (q) {
		int i = rat_first(s, r->row);

		memmove(s->rat + i, s->rat + i + 1, (s->nrat - i - 1) * sizeof(*s->rat));
		s->nrat--;
	}
	r->u.r.high = old.high;
	r->u.r.style = old.style;
	r->u.r.hidden = old.hidden;
	r->u.r.set = old.set;
	r->u.r.there = there;
	s->places = 1;
}

static void again(struct rec *r, int redo)
{
	struct sheet *s = r->kind == R_SHEET || r->kind == R_NAME ? NULL : by_id[r->sheet];

	switch (r->kind) {
	case R_CELL:
		if (r->keep) {
			struct cell c;

			if (redo)
				return;
			cell_copy(&c, &r->u.cell, s, r->row, r->col);
			c.pad = r->u.cell.pad;
			swap_cell(s, r->row, r->col, &c);
			cell_free(&c);
			return;
		}
		swap_cell(s, r->row, r->col, &r->u.cell);
		return;
	case R_COL: {
		struct col *k = col_make(s, r->col);
		int w = k->width, h = k->hidden, y = k->style;

		k->width = r->u.c.width;
		k->hidden = r->u.c.hidden;
		k->style = r->u.c.style;
		r->u.c.width = w;
		r->u.c.hidden = h;
		r->u.c.style = y;
		s->places = 1;
		return;
	}
	case R_ROW:
		row_swap(s, r);
		return;
	case R_SHIFT:
		do_shift(s, r->u.shift.cols, r->row, redo ? r->u.shift.n : -r->u.shift.n);
		return;
	case R_OWN: {
		struct own *o;

		if (r->keep) {
			if (redo)
				return;
			o = own_of(s);
			own_back(s, r->u.own);
			r->u.own = own_of(s);
			own_free(o);
			return;
		}
		o = own_of(s);
		own_back(s, r->u.own);
		r->u.own = o;
		return;
	}
	case R_CHARTS: {
		struct chart *c = s->charts;

		if (r->keep) {
			if (redo)
				return;
			chart_free(c);
			s->charts = chart_copy(r->u.charts);
			return;
		}
		s->charts = r->u.charts;
		r->u.charts = c;
		return;
	}
	case R_SHEET:
		s = r->u.gone;
		if (s) {
			by_id[s->id] = s;
			put_in(s, r->row);
			forms_join(s, 1);
			r->u.gone = NULL;
		} else {
			s = by_id[r->sheet];
			r->row = take_out(s);
			forms_join(s, 0);
			by_id[s->id] = NULL;
			r->u.gone = s;
		}
		calc_area(r->sheet, &(struct area){ 0, 0, MAXROW - 1, MAXCOL - 1 });
		return;
	case R_TAB: {
		char *n = s->name;
		int a = take_out(s), h = s->hidden;

		s->name = r->u.tab.name;
		s->hidden = r->u.tab.hidden;
		put_in(s, r->u.tab.at);
		r->u.tab.name = n;
		r->u.tab.at = a;
		r->u.tab.hidden = h;
		return;
	}
	case R_NAME: {
		struct code *c = names[r->row].code;

		if (r->keep) {
			if (redo)
				return;
			names[r->row].code = r->u.code ? code_get(r->u.code) : NULL;
			code_put(c);
			return;
		}
		names[r->row].code = r->u.code;
		r->u.code = c;
		return;
	}
	}
}

int step_undo(int redo)
{
	struct step *t;
	int i;

	if (redo ? at == nsteps : !at)
		return 0;
	t = redo ? steps[at++] : steps[--at];
	if (redo)
		for (i = 0; i < t->n; i++)
			again(&t->r[i], 1);
	else
		for (i = t->n - 1; i >= 0; i--)
			again(&t->r[i], 0);
	i = sheet_index(t->sheet[redo]);
	if (i >= 0) {
		now = i;
		SH->row = SH->arow = t->row[redo];
		SH->col0 = SH->acol = t->col[redo];
	}
	if (now >= nsheets)
		now = nsheets - 1;
	for (i = 0; i < t->n; i++)		/* in any formula */
		if (t->r[i].kind == R_NAME) {
			calc_all();
			break;
		}
	calc_now();
	book_changed = at != saved;
	return 1;
}

/* ---------- changes ---------- */

/* a cell as it is, for Undo only */
static void keep_cell(struct sheet *s, int row, int col)
{
	struct cell *c = cell_at(s, row, col);
	struct rec *r;

	if (!c)
		return;
	r = rec(R_CELL, s, row, col);
	r->keep = 1;
	cell_copy(&r->u.cell, c, s, row, col);
}

void set_cell(struct sheet *s, int row, int col, struct cell *c)
{
	struct rec *r = rec(R_CELL, s, row, col);

	c->pad = 0;
	r->u.cell = *c;
	c->type = C_NONE;
	/* one without anything in it that looks like the empty ones isn't there */
	if (r->u.cell.type == C_NONE) {
		struct rowat *q = row_at(s, row);
		int usual = q && q->style ? q->style : col < s->ncol ? s->col[col].style : 0;

		r->u.cell.pad = r->u.cell.style == usual;
	}
	swap_cell(s, row, col, &r->u.cell);
}

void set_text(struct sheet *s, int row, int col, const char *text)
{
	struct cell c;
	int fmt = -1, bad;
	struct code *k;

	memset(&c, 0, sizeof(c));
	c.style = style_at(s, row, col);
	if (text[0] == '=' && text[1] &&
	    (k = code_read(text + 1, -1, P_USER, s->id, row, col, &bad))) {
		c.type = C_FORM;
		c.f = form_new(k, s->id, row, col);
		if (xfs[c.style].fmt == 0 && (fmt = calc_look(k, s->id, row, col))) {
			struct xf x = xfs[c.style];

			x.fmt = fmt;
			c.style = xf_id(&x);
		}
	} else if (xfs[c.style].fmt && fmts[xfs[c.style].fmt].kind == K_TEXT && *text) {
		c.type = C_STR;
		c.s = str_keep(str_new(text, -1));
	} else {
		c.type = *text ? read_input(text, &c.v, &fmt) : C_NONE;
		if (c.type == C_ERR)
			c.err = c.v;
		if (c.type == C_STR)
			c.s = str_keep(str_new(text + (text[0] == '\''), -1));
		/* 5% in a cell that has no format yet makes it one of percents;
		 * and a date in one for numbers is still a date */
		if (fmt > 0) {
			int k0 = fmts[xfs[c.style].fmt].kind, k1 = fmts[fmt].kind;

			if (k0 == K_GENERAL || (k1 >= K_DATE && k1 <= K_DATETIME && k0 < K_DATE)) {
				struct xf x = xfs[c.style];

				x.fmt = fmt;
				c.style = xf_id(&x);
			}
		}
	}
	set_cell(s, row, col, &c);
}

void set_style(struct sheet *s, int row, int col, int style)
{
	struct cell *q = cell_at(s, row, col), c;
	struct rec *r;

	if ((q ? q->style : style_at(s, row, col)) == style)
		return;
	if (!q || q->type == C_NONE) {
		memset(&c, 0, sizeof(c));
		c.style = style;
		set_cell(s, row, col, &c);
		return;
	}
	r = rec(R_CELL, s, row, col);
	cell_copy(&r->u.cell, q, s, row, col);
	r->u.cell.style = style;
	if (q->type == C_FORM) {
		/* the same formula, already worked out */
		struct cell t = *q;

		t.f->state = q->f->state;
		*q = r->u.cell;
		form_chain(q->f, 1);
		q->f->state = t.f->state;
		form_chain(t.f, 0);
		r->u.cell = t;
	} else {
		struct cell t = *q;

		*q = r->u.cell;
		r->u.cell = t;
	}
}

void set_col(struct sheet *s, int col, int width, int hidden, int style)
{
	struct col *k = col_make(s, col);
	struct rec *r;

	if (k->width == width && k->hidden == hidden && k->style == style)
		return;
	r = rec(R_COL, s, 0, col);
	r->u.c.width = width;
	r->u.c.hidden = hidden;
	r->u.c.style = style;
	again(r, 1);
}

void set_row(struct sheet *s, int row, int high, int hidden, int set, int style)
{
	struct rowat *q = row_at(s, row);
	struct rec *r;

	if (q ? q->high == high && q->hidden == hidden && q->set == set && q->style == style :
	    high == s->high && !hidden && !set && !style)
		return;
	r = rec(R_ROW, s, row, 0);
	r->u.r.high = high;
	r->u.r.hidden = hidden;
	r->u.r.set = set;
	r->u.r.style = style;
	r->u.r.there = 1;
	again(r, 1);
}

void keep_sheet(struct sheet *s)
{
	rec(R_OWN, s, 0, 0)->u.own = own_of(s);
}

void keep_charts(struct sheet *s)
{
	rec(R_CHARTS, s, 0, 0)->u.charts = chart_copy(s->charts);
}

void set_name(const char *name, int sheet, struct code *c)
{
	int i, n = strlen(name);

	for (i = 0; i < nnames; i++)
		if (names[i].sheet == sheet && !strcasecmp(names[i].name, name))
			break;
	if (i == nnames)
		name_add(name, n, sheet, NULL);
	rec(R_NAME, NULL, i, 0)->u.code = names[i].code;
	names[i].code = c;
	calc_all();
}

/* what the move h does to formulas and can't be turned back is kept */
static void keep_lost(const struct shift *h)
{
	int i, lost;

	for (i = 0; i < nchain; i++) {
		struct form *f = chain[i];
		struct code *q;

		if (!f || !(f->code->flags & CF_REFS))
			continue;
		q = code_shift(f->code, h, f->sheet, f->row, f->col, f->row, f->col, &lost);
		if (lost)
			keep_cell(by_id[f->sheet], f->row, f->col);
		code_put(q);
	}
	for (i = 0; i < nnames; i++)
		if (names[i].code) {
			struct code *q = code_shift(names[i].code, h, OWN, 0, 0, 0, 0, &lost);

			if (lost) {
				struct rec *r = rec(R_NAME, NULL, i, 0);

				r->keep = 1;
				r->u.code = code_get(names[i].code);
			}
			code_put(q);
		}
}

int set_shift(struct sheet *s, int cols, int from, int n)
{
	int i, k, rows, ncols;
	struct cell none;
	struct rec *r;

	extent(s, &rows, &ncols);
	if (n > 0 && (cols ? ncols > from && ncols + n > MAXCOL : rows > from && rows + n > MAXROW))
		return 0;
	for (i = 0; i < nsheets; i++)
		if (sheets[i]->charts) {
			keep_charts(sheets[i]);
			cur->r[cur->n - 1].keep = 1;
		}
	keep_sheet(s);
	cur->r[cur->n - 1].keep = 1;
	if (n < 0) {
		struct shift h = { s->id, cols, from, n, NULL, 0, 0, 0 };
		int m = -n;

		/* the cells that go; from the end, they are taken out one by one */
		for (i = cols ? from : 0; i < s->ncol && (!cols || i < from + m); i++) {
			struct col *q = &s->col[i];

			for (k = q->n - 1; k >= 0; k--) {
				int row = q->c[k].row;

				if (!cols && row >= from + m)
					continue;
				if (!cols && row < from)
					break;
				r = rec(R_CELL, s, row, i);
				memset(&none, 0, sizeof(none));
				none.pad = 1;
				r->u.cell = none;
				swap_cell(s, row, i, &r->u.cell);
			}
			if (cols)
				set_col(s, i, s->width, 0, 0);
		}
		if (!cols)
			for (i = s->nrat - 1; i >= 0; i--)
				if (s->rat[i].row >= from && s->rat[i].row < from + m) {
					r = rec(R_ROW, s, s->rat[i].row, 0);
					row_swap(s, r);
				}
		keep_lost(&h);
	}
	r = rec(R_SHIFT, s, from, 0);
	r->u.shift.cols = cols;
	r->u.shift.n = n;
	do_shift(s, cols, from, n);
	return 1;
}

void set_merge(struct sheet *s, const struct area *a, int on)
{
	int i, k;

	keep_sheet(s);
	for (i = k = 0; i < s->nmerge; i++) {
		struct area *m = &s->merge[i];

		if (m->r0 > a->r1 || m->r1 < a->r0 || m->c0 > a->c1 || m->c1 < a->c0)
			s->merge[k++] = *m;
	}
	s->nmerge = k;
	if (on && (a->r0 < a->r1 || a->c0 < a->c1)) {
		GROW(s->merge, s->nmerge, s->mergecap);
		s->merge[s->nmerge++] = *a;
	}
}

void set_sheet(struct sheet *s, const char *name, int to, int hidden)
{
	struct sheet *see = SH;
	struct rec *r = rec(R_TAB, s, 0, 0);

	r->u.tab.name = xstrdup(name ? name : s->name);
	r->u.tab.at = to;
	r->u.tab.hidden = hidden;
	again(r, 1);
	now = sheet_index(see->id);
}

struct sheet *add_sheet(const char *name, int to)
{
	struct sheet *s = sheet_new(name, to);

	rec(R_SHEET, s, 0, 0);
	return s;
}

void drop_sheet(struct sheet *s)
{
	struct rec *r;
	int i;

	for (i = 0; i < nchain; i++) {
		struct form *f = chain[i];
		struct code *q;

		if (!f || f->sheet == s->id || !(f->code->flags & CF_REFS))
			continue;
		q = code_drop(f->code, s->id);
		if (q != f->code) {
			struct cell c;

			memset(&c, 0, sizeof(c));
			c.type = C_FORM;
			c.style = cell_at(by_id[f->sheet], f->row, f->col)->style;
			c.f = form_new(q, f->sheet, f->row, f->col);
			set_cell(by_id[f->sheet], f->row, f->col, &c);
		} else {
			code_put(q);
		}
	}
	for (i = 0; i < nnames; i++)
		if (names[i].code) {
			struct code *q = code_drop(names[i].code, s->id);

			if (q != names[i].code) {
				r = rec(R_NAME, NULL, i, 0);
				r->u.code = names[i].code;
				names[i].code = q;
			} else {
				code_put(q);
			}
		}
	r = rec(R_SHEET, s, 0, 0);
	again(r, 1);
	if (now >= nsheets)
		now = nsheets - 1;
}

/* cut and paste: what stands in formulas goes along */
void move_area(struct sheet *s, const struct area *a, struct sheet *t, int row, int col)
{
	struct shift h = { s->id, 0, 0, 0, a, t->id, row - a->r0, col - a->c0 };
	struct moving { int col; struct cell c; } *m = NULL;
	int n = 0, cap = 0, i, k, j, lost;
	struct area to = { row, col, row + a->r1 - a->r0, col + a->c1 - a->c0 };

	/* they are picked up */
	for (i = a->c0; i <= a->c1 && i < s->ncol; i++) {
		struct col *q = &s->col[i];

		for (k = col_first(q, a->r0); k < q->n && q->c[k].row <= a->r1; k++) {
			GROW(m, n, cap);
			m[n].col = i;
			cell_copy(&m[n].c, &q->c[k], t, q->c[k].row + h.dr, i + h.dc);
			if (m[n].c.type == C_FORM) {
				struct form *f = m[n].c.f;
				struct code *c = code_shift(f->code, &h, s->id, q->c[k].row, i,
							    f->row, f->col, &lost);

				code_put(f->code);
				f->code = c;
			}
			n++;
		}
	}
	/* what refers to them, from cells that stay */
	for (i = 0; i < nchain; i++) {
		struct form *f = chain[i];
		struct code *q;

		if (!f || !(f->code->flags & CF_REFS) ||
		    (f->sheet == s->id && in_area(a, f->row, f->col)) ||
		    (f->sheet == t->id && in_area(&to, f->row, f->col)))
			continue;
		q = code_shift(f->code, &h, f->sheet, f->row, f->col, f->row, f->col, &lost);
		if (q != f->code) {
			struct cell c;

			memset(&c, 0, sizeof(c));
			c.type = C_FORM;
			c.style = cell_at(by_id[f->sheet], f->row, f->col)->style;
			c.f = form_new(q, f->sheet, f->row, f->col);
			set_cell(by_id[f->sheet], f->row, f->col, &c);
		} else {
			code_put(q);
		}
	}
	for (i = 0; i < nnames; i++)
		if (names[i].code) {
			struct code *q = code_shift(names[i].code, &h, OWN, 0, 0, 0, 0, &lost);

			if (q != names[i].code) {
				rec(R_NAME, NULL, i, 0)->u.code = names[i].code;
				names[i].code = q;
			} else {
				code_put(q);
			}
		}
	/* both places are emptied, then they are put down */
	for (j = 0; j < 2; j++) {
		struct sheet *w = j ? t : s;
		const struct area *b = j ? &to : a;

		for (i = b->c0; i <= b->c1 && i < w->ncol; i++)
			for (k = col_first(&w->col[i], b->r1 + 1) - 1;
			     k >= 0 && w->col[i].c[k].row >= b->r0; k--) {
				struct cell none;

				memset(&none, 0, sizeof(none));
				set_cell(w, w->col[i].c[k].row, i, &none);
			}
	}
	for (i = 0; i < n; i++)
		set_cell(t, m[i].c.row, m[i].col + h.dc, &m[i].c);
	free(m);
	/* cells that are one go along */
	for (i = 0; i < s->nmerge; i++) {
		struct area g = s->merge[i];

		if (g.r0 < a->r0 || g.r1 > a->r1 || g.c0 < a->c0 || g.c1 > a->c1)
			continue;
		if (s == t && !h.dr && !h.dc)
			break;
		set_merge(s, &g, 0);
		g.r0 += h.dr;
		g.r1 += h.dr;
		g.c0 += h.dc;
		g.c1 += h.dc;
		set_merge(t, &g, 1);
		i = -1;
		if (s == t && g.r0 >= a->r0 && g.r1 <= a->r1 && g.c0 >= a->c0 && g.c1 <= a->c1)
			break;		/* it would move for ever */
	}
}
