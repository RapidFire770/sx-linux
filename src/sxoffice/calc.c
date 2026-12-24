/*
 * calc.c - what the formulas give, and which of them have to be worked out
 * again after a change.
 *
 * A change touches a cell. calc_now() goes through all formulas and marks
 * those that refer to something touched; their cells are touched then too,
 * and it goes through them again, the other way round, until nothing new is
 * found. What is touched is only kept as the first and the last row for each
 * column: a few formulas too many cost less than looking closer. Then the
 * marked ones are worked out. One that needs another marked one works that
 * out first; when they lean on each other too deeply for the stack, the
 * deepest is put on a list and done from there.
 *
 * On the 386's coprocessor the sums are rounded to 53 bits (calc_setup), as
 * on any other computer, so that a sheet has the same last digits here.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "sheet.h"
#include "func.h"

int calc_busy;
int ferr, at_sheet, at_row, at_col;

/* ---------- values ---------- */

/* texts that S() made, until the function returns */
static struct str *pool[600];
static int npool;

void val_free(struct val *a)
{
	if (a->t == V_STR)
		str_put(a->s);
	else if (a->t == V_ARR && !--a->arr->ref) {
		int i, n = a->arr->rows * a->arr->cols;

		for (i = 0; i < n; i++)
			if (a->arr->v[i].t == V_STR)
				str_put(a->arr->v[i].s);
		free(a->arr);
	} else if (a->t == V_LIST && !--a->list->ref) {
		free(a->list);
	}
	a->t = V_NONE;
}

struct arr *arr_new(int rows, int cols)
{
	struct arr *a;

	if ((long long)rows * cols > 200000) {
		bad(ERR_VALUE);		/* there is no memory for more */
		rows = cols = 1;
	}
	a = xalloc(sizeof(*a) + (rows * cols) * sizeof(a->v[0]));
	a->ref = 1;
	a->rows = rows;
	a->cols = cols;
	return a;
}

void set_num(struct val *r, double v)
{
	r->t = V_NUM;
	r->v = v;
}

void set_bool(struct val *r, int v)
{
	r->t = V_BOOL;
	r->v = v != 0;
}

void set_err(struct val *r, int err)
{
	r->t = V_ERR;
	r->err = err;
}

void set_str(struct val *r, const char *s, int n)
{
	r->t = V_STR;
	r->s = str_new(s, n);
}

void val_item(struct val *r, const struct item *i)
{
	r->t = i->t;
	if (i->t == V_STR)
		r->s = str_get(i->s);
	else if (i->t == V_ERR)
		r->err = i->err;
	else
		r->v = i->v;
}

/*
 * Formulas that need each other are all errors, whichever is worked out
 * first and whatever it does with an error. To know which ones they are,
 * each that is worked out (FS_BUSY) has its level, and one that needs a
 * lower one stays open (FS_OPEN) until that is done, too.
 */
#define DEEP	60			/* formulas that wait for each other */
static int level;
static int low[DEEP + 1];		/* the lowest that the one there needs */
static struct form **open;
static int nopen, opencap;
static struct form *wanted;		/* it lies deeper than that */

/* a cell's value; the string isn't taken */
static inline int cell_item(const struct cell *c, struct item *i)
{
	int type;

	if (!c) {
		i->t = V_NONE;
		i->v = 0;
		return 0;
	}
	if (c->type == C_NUM) {
		i->t = V_NUM;
		i->v = c->v;
		return 1;
	}
	i->v = 0;
	type = value_of(c, &i->v, &i->s, &i->err);
	i->t = type == C_NUM ? V_NUM : type == C_STR ? V_STR : type == C_BOOL ? V_BOOL :
		type == C_ERR ? V_ERR : V_NONE;
	if (c->type == C_FORM && c->f->state & (FS_BUSY | FS_OPEN)) {
		if (c->f->low < low[level])
			low[level] = c->f->low;
		i->t = V_ERR;		/* it needs itself */
		i->err = ERR_LOOP;
	}
	return i->t != V_NONE;
}

static struct sheet *sheet_of(int id)
{
	return id >= 0 && id < nids ? by_id[id] : NULL;
}

void size_of(struct val *a, int *rows, int *cols)
{
	*rows = *cols = 1;
	if (a->t == V_AREA) {
		*rows = a->a.r1 - a->a.r0 + 1;
		*cols = a->a.c1 - a->a.c0 + 1;
	} else if (a->t == V_ARR) {
		*rows = a->arr->rows;
		*cols = a->arr->cols;
	}
}

int item_at(struct val *a, int row, int col, struct item *i)
{
	if (a->t == V_AREA) {
		struct sheet *s = sheet_of(a->sheet);

		return cell_item(s ? cell_at(s, a->a.r0 + row, a->a.c0 + col) : NULL, i);
	}
	if (a->t == V_ARR) {
		/* one row or column stands for all */
		if (a->arr->rows == 1)
			row = 0;
		if (a->arr->cols == 1)
			col = 0;
		if (row >= a->arr->rows || col >= a->arr->cols) {
			i->t = V_ERR;
			i->err = ERR_NA;
		} else {
			*i = a->arr->v[row * a->arr->cols + col];
		}
		return i->t != V_NONE;
	}
	i->t = a->t;
	if (a->t == V_STR)
		i->s = a->s;
	else if (a->t == V_ERR)
		i->err = a->err;
	else
		i->v = a->v;
	return a->t != V_NONE;
}

void clip(struct val *a)
{
	struct sheet *s;
	int rows, cols;

	if (a->t != V_AREA || (a->a.r1 - a->a.r0 < 64 && a->a.c1 - a->a.c0 < 64) ||
	    !(s = sheet_of(a->sheet)))
		return;
	extent(s, &rows, &cols);
	if (a->a.r1 >= rows)
		a->a.r1 = rows > a->a.r0 ? rows - 1 : a->a.r0;
	if (a->a.c1 >= cols)
		a->a.c1 = cols > a->a.c0 ? cols - 1 : a->a.c0;
}

void scalar(struct val *a)
{
	struct item i;

	if (a->t < V_AREA)
		return;
	if (a->t == V_AREA) {
		struct area *q = &a->a;
		struct sheet *s = sheet_of(a->sheet);
		int r = q->r0, c = q->c0;

		if (r != q->r1 || c != q->c1) {
			/* the one in the formula's own row or column */
			if (c == q->c1 && at_row >= r && at_row <= q->r1)
				r = at_row;
			else if (r == q->r1 && at_col >= c && at_col <= q->c1)
				c = at_col;
			else {
				set_err(a, ERR_VALUE);
				return;
			}
		}
		cell_item(s ? cell_at(s, r, c) : NULL, &i);
		a->t = V_NONE;
		val_item(a, &i);
		return;
	}
	if (a->t == V_ARR) {
		struct val r;

		memset(&r, 0, sizeof(r));
		val_item(&r, &a->arr->v[0]);
		val_free(a);
		*a = r;
		return;
	}
	val_free(a);
	set_err(a, ERR_VALUE);
}

/* 0: it isn't a number */
static int number(struct val *a, double *v)
{
	switch (a->t) {
	case V_NONE:
		*v = 0;
		return 1;
	case V_NUM:
	case V_BOOL:
		*v = a->v;
		return 1;
	case V_STR: {
		int f, t = read_input(a->s->s, v, &f);

		if (a->s->n && t == C_NUM)
			return 1;
		bad(ERR_VALUE);
		return 0;
	}
	case V_ERR:
		bad(a->err);
		return 0;
	}
	bad(ERR_VALUE);
	return 0;
}

double N(struct val *a)
{
	double v = 0;

	scalar(a);
	number(a, &v);
	return v;
}

int I(struct val *a)
{
	double v = floor(N(a));

	if (v > 2000000000 || v < -2000000000) {
		bad(ERR_NUM);
		return 0;
	}
	return (int)v;
}

int B(struct val *a)
{
	scalar(a);
	if (a->t == V_STR) {
		if (!text_cmp(a->s->s, a->s->n, "TRUE", 4))
			return 1;
		if (!text_cmp(a->s->s, a->s->n, "FALSE", 5))
			return 0;
	}
	return N(a) != 0;
}

/* the text of a value that isn't one */
static struct str *as_text(struct val *a)
{
	char t[40];

	switch (a->t) {
	case V_STR:
		return str_get(a->s);
	case V_NUM:
		num_text(a->v, 15, t);
		return str_new(t, -1);
	case V_BOOL:
		return str_new(a->v ? "TRUE" : "FALSE", -1);
	case V_ERR:
		bad(a->err);
	}
	return str_new("", 0);
}

const char *S(struct val *a, int *n)
{
	struct str *s;

	scalar(a);
	s = as_text(a);
	if (npool == sizeof(pool) / sizeof(pool[0])) {
		str_put(s);
		bad(ERR_VALUE);
		if (n)
			*n = 0;
		return "";
	}
	pool[npool++] = s;
	if (n)
		*n = s->n;
	return s->s;
}

/* text without looking at capitals, as numbers that are ordered */
int text_cmp(const char *a, int na, const char *b, int nb)
{
	const char *ea = a + na, *eb = b + nb;

	while (a < ea && b < eb) {
		int c, d;

		if ((uchar)*a < 0x80 && (uchar)*b < 0x80) {
			c = (uchar)*a++;
			d = (uchar)*b++;
			if (c == d)
				continue;
		} else {
			c = u8_get(&a, ea);
			d = u8_get(&b, eb);
		}
		c = upper(c);
		d = upper(d);
		if (c != d)
			return c - d;
	}
	return a < ea ? 1 : b < eb ? -1 : 0;
}

/* numbers come before texts, and those before TRUE and FALSE */
int item_cmp(const struct item *a, const struct item *b)
{
	int ta = a->t, tb = b->t;
	double va = a->v, vb = b->v;

	if (ta == V_NONE) {
		if (tb == V_STR)
			return b->s->n ? -1 : 0;
		ta = tb == V_NONE ? V_NUM : tb;
		va = 0;
	}
	if (tb == V_NONE) {
		if (ta == V_STR)
			return a->s->n ? 1 : 0;
		tb = ta;
		vb = 0;
	}
	if (ta != tb) {
		int ra = ta == V_NUM ? 0 : ta == V_STR ? 1 : 2, rb = tb == V_NUM ? 0 : tb == V_STR ? 1 : 2;

		return ra - rb;
	}
	if (ta == V_STR)
		return a->s == b->s ? 0 : text_cmp(a->s->s, a->s->n, b->s->s, b->s->n);
	if (va == vb)
		return 0;
	/* 0.1 + 0.2 is 0.3 for everybody but a computer */
	if (fabs(va - vb) < fabs(va) * 3.6e-15)
		return 0;
	return va < vb ? -1 : 1;
}

/* ---------- all there is in some arguments ---------- */

void walk_start(struct walk *w, struct val *a, int n)
{
	memset(w, 0, sizeof(*w));
	w->a = a;
	w->n = n;
	w->col = -1;
}

static int walk_area(struct walk *w, int sheet, const struct area *a)
{
	struct sheet *s = sheet_of(sheet);

	if (!s) {
		bad(ERR_REF);
		return 0;
	}
	if (w->col < 0) {
		w->col = a->c0;
		w->k = w->col < s->ncol ? col_first(&s->col[w->col], a->r0) : 0;
	}
	for (; w->col <= a->c1 && w->col < s->ncol; ) {
		struct col *q = &s->col[w->col];

		while (w->k < q->n && q->c[w->k].row <= a->r1) {
			w->cell = &q->c[w->k++];
			if (w->cell->type == C_NONE)
				continue;
			w->row = w->cell->row;
			if (cell_item(w->cell, &w->it))
				return 1;
		}
		if (++w->col < s->ncol && w->col <= a->c1)
			w->k = col_first(&s->col[w->col], a->r0);
	}
	return 0;
}

int walk(struct walk *w)
{
	for (; w->i < w->n; w->i++, w->k = 0, w->col = -1, w->part = 0) {
		struct val *a = &w->a[w->i];

		switch (a->t) {
		case V_AREA:
			w->direct = 0;
			if (walk_area(w, a->sheet, &a->a))
				return 1;
			continue;
		case V_LIST:
			w->direct = 0;
			for (; w->part < a->list->n; w->part++, w->col = -1)
				if (walk_area(w, a->list->v[w->part].sheet, &a->list->v[w->part].a))
					return 1;
			continue;
		case V_ARR:
			w->direct = 0;
			w->cell = NULL;
			while (w->k < a->arr->rows * a->arr->cols) {
				w->it = a->arr->v[w->k++];
				if (w->it.t != V_NONE)
					return 1;
			}
			continue;
		}
		if (w->k++)
			continue;
		w->direct = 1;
		w->cell = NULL;
		item_at(a, 0, 0, &w->it);
		return 1;
	}
	return 0;
}

/* ---------- operators ---------- */

static const uchar *eval(const uchar *t, struct val *r, int table);

static const uchar *skip(const uchar *t)
{
	const uchar *next = t + tok_len(t);
	int n = 0;

	switch (*t) {
	case T_FUNC: n = t[3]; break;
	case T_UFUNC: n = t[1]; break;
	case T_NEG: case T_POS: case T_PCT: case T_PAREN: n = 1; break;
	default:
		if (*t >= T_ADD)
			n = 2;
	}
	while (n--)
		next = skip(next);
	return next;
}

/* a and b are single values and are used up */
static void operate(int op, struct val *r, struct val *a, struct val *b)
{
	double x, y;
	int keep = ferr;

	ferr = 0;
	if (op == T_CAT) {
		struct str *s = NULL, *t, *u;

		if (a->t == V_ERR || b->t == V_ERR) {
			set_err(r, a->t == V_ERR ? a->err : b->err);
		} else {
			t = as_text(a);
			u = as_text(b);
			s = str_room(t->n + u->n);
			memcpy(s->s, t->s, t->n);
			memcpy(s->s + t->n, u->s, u->n);
			str_put(t);
			str_put(u);
			r->t = V_STR;
			r->s = s;
		}
	} else if (op >= T_EQ) {
		if (a->t == V_ERR || b->t == V_ERR) {
			set_err(r, a->t == V_ERR ? a->err : b->err);
		} else {
			struct item i, j;
			int c;

			item_at(a, 0, 0, &i);
			item_at(b, 0, 0, &j);
			c = item_cmp(&i, &j);
			set_bool(r, op == T_EQ ? !c : op == T_NE ? c : op == T_LT ? c < 0 :
				 op == T_LE ? c <= 0 : op == T_GT ? c > 0 : c >= 0);
		}
	} else if (number(a, &x) && number(b, &y)) {
		double z = 0;

		switch (op) {
		case T_ADD: z = x + y; break;
		case T_SUB: z = x - y; break;
		case T_MUL: z = x * y; break;
		case T_DIV:
			if (y == 0)
				bad(ERR_DIV0);
			else
				z = x / y;
			break;
		case T_POW:
			if (y == 2)
				z = x * x;
			else if (x == 0 && y <= 0)
				bad(y == 0 ? ERR_NUM : ERR_DIV0);
			else
				z = pow(x, y);
			break;
		}
		/* what is left of 0.3 - 0.2 - 0.1 */
		if ((op == T_ADD || op == T_SUB) && z != 0 && fabs(z) < fabs(x) * 4e-16)
			z = 0;
		set_num(r, z);
		if (!isfinite(z))
			bad(ERR_NUM);
	}
	if (ferr)
		set_err(r, ferr);
	ferr = keep;
	if (a->t == V_STR)
		str_put(a->s);
	if (b->t == V_STR)
		str_put(b->s);
}

static int many(struct val *a)
{
	return (a->t == V_AREA && (a->a.r0 < a->a.r1 || a->a.c0 < a->a.c1)) || a->t == V_ARR;
}

/* two tables, or a table and a value */
static void operate_all(int op, struct val *r, struct val *a, struct val *b)
{
	int ra, ca, rb, cb, i, k;
	struct arr *o;

	clip(a);
	clip(b);
	size_of(a, &ra, &ca);
	size_of(b, &rb, &cb);
	if (rb > ra)
		ra = rb;
	if (cb > ca)
		ca = cb;
	o = arr_new(ra, ca);
	size_of(a, &ra, &ca);
	size_of(b, &rb, &cb);
	for (i = 0; i < o->rows; i++)
		for (k = 0; k < o->cols; k++) {
			struct item x, y, *z = &o->v[i * o->cols + k];
			struct val p, q, s;

			/* a single row or column goes along all of the other */
			if ((i >= ra && ra > 1) || (k >= ca && ca > 1) || (i >= rb && rb > 1) ||
			    (k >= cb && cb > 1)) {
				z->t = V_ERR;
				z->err = ERR_NA;
				continue;
			}
			item_at(a, ra > 1 ? i : 0, ca > 1 ? k : 0, &x);
			item_at(b, rb > 1 ? i : 0, cb > 1 ? k : 0, &y);
			p.t = q.t = V_NONE;
			val_item(&p, &x);
			val_item(&q, &y);
			operate(op, &s, &p, &q);
			z->t = s.t;
			if (s.t == V_STR)
				z->s = s.s;
			else if (s.t == V_ERR)
				z->err = s.err;
			else
				z->v = s.v;
		}
	val_free(a);
	val_free(b);
	r->t = V_ARR;
	r->arr = o;
}

/* A1:INDEX(...), (A1,B1), A1:A9 A3:C3 */
static void join(int op, struct val *r, struct val *a, struct val *b)
{
	int i, n;
	struct list *l;

	if (a->t == V_ERR || b->t == V_ERR) {
		set_err(r, a->t == V_ERR ? a->err : b->err);
	} else if (op == T_UNION && (a->t == V_AREA || a->t == V_LIST) &&
		   (b->t == V_AREA || b->t == V_LIST)) {
		n = (a->t == V_AREA ? 1 : a->list->n) + (b->t == V_AREA ? 1 : b->list->n);
		l = xalloc(sizeof(*l) + n * sizeof(l->v[0]));
		l->ref = 1;
		for (i = 0; i < 2; i++, a = b)
			if (a->t == V_AREA) {
				l->v[l->n].sheet = a->sheet;
				l->v[l->n++].a = a->a;
			} else {
				memcpy(l->v + l->n, a->list->v, a->list->n * sizeof(l->v[0]));
				l->n += a->list->n;
				val_free(a);
			}
		r->t = V_LIST;
		r->list = l;
		return;
	} else if (a->t != V_AREA || b->t != V_AREA || a->sheet != b->sheet) {
		set_err(r, ERR_VALUE);
	} else if (op == T_RANGE) {
		struct area q = a->a;

		if (b->a.r0 < q.r0)
			q.r0 = b->a.r0;
		if (b->a.c0 < q.c0)
			q.c0 = b->a.c0;
		if (b->a.r1 > q.r1)
			q.r1 = b->a.r1;
		if (b->a.c1 > q.c1)
			q.c1 = b->a.c1;
		*r = *a;
		r->a = q;
		return;
	} else {
		struct area q = a->a;

		if (b->a.r0 > q.r0)
			q.r0 = b->a.r0;
		if (b->a.c0 > q.c0)
			q.c0 = b->a.c0;
		if (b->a.r1 < q.r1)
			q.r1 = b->a.r1;
		if (b->a.c1 < q.c1)
			q.c1 = b->a.c1;
		if (q.r0 > q.r1 || q.c0 > q.c1) {
			set_err(r, ERR_NULL);
			return;
		}
		*r = *a;
		r->a = q;
		return;
	}
	if (a != r)
		val_free(a);
	if (b != r)
		val_free(b);
}

/* ---------- functions ---------- */

static void call_one(const struct func *f, struct val *r, struct val *a, int n)
{
	int keep = ferr, was = npool;

	ferr = 0;
	r->t = V_NONE;
	f->fn(r, a, n);
	while (npool > was)
		str_put(pool[--npool]);
	if (r->t == V_NUM && !isfinite(r->v))
		bad(ERR_NUM);
	if (ferr) {
		val_free(r);
		set_err(r, ferr);
	}
	ferr = keep;
}

/* once for each value in a table */
static void call_each(const struct func *f, struct val *r, struct val *a, int n)
{
	int rows = 1, cols = 1, i, k, j, w, h;
	struct val q[8];
	struct arr *o;

	for (j = 0; j < n; j++) {
		clip(&a[j]);
		size_of(&a[j], &h, &w);
		rows = h > rows ? h : rows;
		cols = w > cols ? w : cols;
	}
	o = arr_new(rows, cols);
	for (i = 0; i < o->rows; i++)
		for (k = 0; k < o->cols; k++) {
			struct val s;
			struct item *z = &o->v[i * o->cols + k];

			memset(q, 0, sizeof(q));
			for (j = 0; j < n; j++) {
				struct item x;

				size_of(&a[j], &h, &w);
				item_at(&a[j], h > 1 ? i : 0, w > 1 ? k : 0, &x);
				val_item(&q[j], &x);
				q[j].miss = a[j].miss;
			}
			memset(&s, 0, sizeof(s));
			call_one(f, &s, q, n);
			for (j = 0; j < n; j++)
				val_free(&q[j]);
			scalar(&s);
			z->t = s.t;
			if (s.t == V_STR)
				z->s = s.s;
			else if (s.t == V_ERR)
				z->err = s.err;
			else
				z->v = s.v;
		}
	r->t = V_ARR;
	r->arr = o;
}

/* IF and the others that don't need all their arguments */
static const uchar *lazy(int which, const uchar *t, int n, struct val *r, int table)
{
	const uchar *end = t;
	struct val c, d;
	struct item x, y;
	int i, k, keep = ferr;

	for (i = 0; i < n; i++)
		end = skip(end);
	memset(&c, 0, sizeof(c));
	r->t = V_NONE;
	ferr = 0;
	switch (which) {
	case L_IF:
		t = eval(t, &c, table);
		if (table && many(&c)) {
			/* one half or the other for each value */
			struct val a, b;
			int rows, cols, h, w;
			struct arr *o;

			memset(&a, 0, sizeof(a));
			memset(&b, 0, sizeof(b));
			set_bool(&a, 1);
			set_bool(&b, 0);
			if (n > 1)
				t = eval(t, &a, 1);
			if (n > 2)
				eval(t, &b, 1);
			clip(&c);
			size_of(&c, &rows, &cols);
			o = arr_new(rows, cols);
			for (i = 0; i < o->rows; i++)
				for (k = 0; k < o->cols; k++) {
					struct item *z = &o->v[i * o->cols + k];
					struct val *s;

					item_at(&c, i, k, &x);
					if (x.t == V_ERR || x.t == V_STR) {
						z->t = V_ERR;
						z->err = x.t == V_ERR ? x.err : ERR_VALUE;
						continue;
					}
					s = x.t != V_NONE && x.v ? &a : &b;
					size_of(s, &h, &w);
					item_at(s, h > 1 ? i : 0, w > 1 ? k : 0, z);
					if (z->t == V_STR)
						str_get(z->s);
				}
			val_free(&c);
			val_free(&a);
			val_free(&b);
			r->t = V_ARR;
			r->arr = o;
			break;
		}
		k = B(&c);
		if (ferr)
			break;
		if (!k) {
			if (n > 1)
				t = skip(t);
			if (n < 3)
				set_bool(r, 0);
			else
				eval(t, r, table);
		} else if (n < 2) {
			set_bool(r, 1);
		} else {
			eval(t, r, table);
		}
		if (r->miss)
			set_num(r, 0);
		break;
	case L_IFERROR:
	case L_IFNA:
		t = eval(t, r, table);
		if (many(r) && table) {
			struct arr *o;
			int rows, cols;

			clip(r);
			size_of(r, &rows, &cols);
			eval(t, &c, 1);
			o = arr_new(rows, cols);
			for (i = 0; i < o->rows; i++)
				for (k = 0; k < o->cols; k++) {
					struct item *z = &o->v[i * o->cols + k];

					item_at(r, i, k, z);
					if (z->t == V_ERR && (which == L_IFERROR || z->err == ERR_NA))
						item_at(&c, i, k, z);
					if (z->t == V_STR)
						str_get(z->s);
				}
			val_free(r);
			val_free(&c);
			r->t = V_ARR;
			r->arr = o;
			break;
		}
		scalar(r);
		if (r->t == V_ERR && (which == L_IFERROR || r->err == ERR_NA))
			eval(t, r, table);
		break;
	case L_CHOOSE:
		t = eval(t, &c, 0);
		i = I(&c);
		if (ferr)
			break;
		if (i < 1 || i >= n) {
			bad(ERR_VALUE);
			break;
		}
		while (--i)
			t = skip(t);
		eval(t, r, table);
		break;
	case L_IFS:
		for (i = 0; i + 1 < n; i += 2) {
			t = eval(t, &c, 0);
			k = B(&c);
			val_free(&c);
			if (ferr)
				break;
			if (k) {
				eval(t, r, table);
				break;
			}
			t = skip(t);
		}
		if (!ferr && i + 1 >= n)
			bad(ERR_NA);
		break;
	case L_SWITCH:
		memset(&d, 0, sizeof(d));
		t = eval(t, &c, 0);
		scalar(&c);
		if (c.t == V_ERR) {
			bad(c.err);
			break;
		}
		item_at(&c, 0, 0, &x);
		for (i = 1; i + 1 < n; i += 2) {
			t = eval(t, &d, 0);
			scalar(&d);
			item_at(&d, 0, 0, &y);
			k = y.t != V_ERR && !item_cmp(&x, &y);
			val_free(&d);
			if (k) {
				eval(t, r, table);
				break;
			}
			t = skip(t);
		}
		if (i + 1 == n)
			eval(t, r, table);	/* what is left is for all others */
		else if (i >= n)
			bad(ERR_NA);
		break;
	}
	val_free(&c);
	if (ferr) {
		val_free(r);
		set_err(r, ferr);
	}
	ferr = keep;
	return end;
}

static int depth;			/* functions in functions */

static const uchar *eval(const uchar *t, struct val *r, int table)
{
	const uchar *next = t + tok_len(t);
	int i;

	r->miss = 0;
	switch (*t) {
	case T_NUM:
		r->t = V_NUM;
		memcpy(&r->v, t + 1, 8);
		return next;
	case T_INT:
		r->t = V_NUM;
		r->v = t[1] | t[2] << 8;
		return next;
	case T_STR:
		set_str(r, (const char *)t + 3, t[1] | t[2] << 8);
		return next;
	case T_TRUE:
	case T_FALSE:
		set_bool(r, *t == T_TRUE);
		return next;
	case T_ERR:
		set_err(r, t[1]);
		return next;
	case T_MISS:
		r->t = V_NONE;
		r->v = 0;
		r->miss = 1;
		return next;
	case T_REF:
	case T_AREA: {
		struct ref f;

		if (!ref_get(t, &f, at_row, at_col) || (f.sheet != OWN && !sheet_of(f.sheet))) {
			set_err(r, ERR_REF);
			return next;
		}
		r->t = V_AREA;
		r->sheet = f.sheet == OWN ? at_sheet : f.sheet;
		r->a = (struct area){ f.r0, f.c0, f.r1, f.c1 };
		return next;
	}
	case T_NAME: {
		struct name *n = &names[t[1] | t[2] << 8];

		if (!n->code || n->code->flags & CF_RAW || depth > 40) {
			set_err(r, ERR_NAME);
		} else {
			int row = at_row, col = at_col;

			depth++;
			at_row = at_col = 0;
			eval(n->code->t, r, table);
			at_row = row;
			at_col = col;
			depth--;
		}
		return next;
	}
	case T_ARR: {
		int rows = t[2] | t[3] << 8, cols = t[1], n = rows * cols;
		const uchar *q = t + 7;
		struct arr *o = arr_new(rows, cols);

		for (i = 0; i < n && i < o->rows * o->cols; i++) {
			struct val v;

			memset(&v, 0, sizeof(v));
			q = eval(q, &v, 0);
			o->v[i].t = v.t;
			if (v.t == V_STR)
				o->v[i].s = v.s;
			else if (v.t == V_ERR)
				o->v[i].err = v.err;
			else
				o->v[i].v = v.v;
		}
		r->t = V_ARR;
		r->arr = o;
		return next;
	}
	case T_FUNC: {
		int k = t[1] | t[2] << 8, n = t[3], all, m = 0;
		const struct func *f = &funcs[k];

		if (f->flags & FN_LAZY)
			return lazy(k, next, n, r, table);
		all = table || f->flags & FN_ARRAY;
		{
			struct val a[n ? n : 1];

			memset(a, 0, sizeof(a));
			for (i = 0; i < n; i++) {
				next = eval(next, &a[i], all);
				m |= many(&a[i]);
			}
			if (m && table && f->flags & FN_MAP && n <= 8)
				call_each(f, r, a, n);
			else
				call_one(f, r, a, n);
			for (i = 0; i < n; i++)
				val_free(&a[i]);
		}
		return next;
	}
	case T_UFUNC:
		for (i = 0; i < t[1]; i++)
			next = skip(next);
		set_err(r, ERR_NAME);
		return next;
	case T_PAREN:
		return eval(next, r, table);
	case T_POS:
		return eval(next, r, table);
	case T_NEG:
	case T_PCT: {
		struct val a, b;

		memset(&a, 0, sizeof(a));
		next = eval(next, &a, table);
		memset(&b, 0, sizeof(b));
		set_num(&b, *t == T_NEG ? -1 : 100);
		if (table && many(&a)) {
			operate_all(*t == T_NEG ? T_MUL : T_DIV, r, &a, &b);
		} else {
			scalar(&a);
			if (*t == T_NEG && a.t == V_NUM)
				set_num(r, a.v ? -a.v : 0);
			else
				operate(*t == T_NEG ? T_MUL : T_DIV, r, &a, &b);
		}
		return next;
	}
	default: {
		struct val a, b;

		memset(&a, 0, sizeof(a));
		memset(&b, 0, sizeof(b));
		next = eval(next, &a, table);
		if (*t >= T_RANGE) {
			next = eval(next, &b, table);
			join(*t, r, &a, &b);
			return next;
		}
		if (table) {
			next = eval(next, &b, table);
			if (many(&a) || many(&b)) {
				operate_all(*t, r, &a, &b);
				return next;
			}
		} else {
			scalar(&a);
			next = eval(next, &b, 0);
		}
		scalar(&a);
		scalar(&b);
		operate(*t, r, &a, &b);
		return next;
	}
	}
}

/* ---------- how a result is shown ---------- */

/* the format that a formula's cell gets when it has none: a date if it is one
 * day and some more, an amount if it adds amounts; 0: nothing special */
static const uchar *look_of(const uchar *t, int sheet, int row, int col, int *fmt)
{
	const uchar *next = t + tok_len(t);
	struct ref f;
	int a = 0, b = 0, i;

	*fmt = 0;
	switch (*t) {
	case T_REF:
	case T_AREA:
		if (ref_get(t, &f, row, col)) {
			struct sheet *s = sheet_of(f.sheet == OWN ? sheet : f.sheet);
			int k = s ? xfs[style_at(s, f.r0, f.c0)].fmt : 0;

			if (fmts[k].kind >= K_MONEY && fmts[k].kind <= K_DATETIME)
				*fmt = k;
		}
		return next;
	case T_FUNC: {
		static const char *const same[] = { "SUM", "MIN", "MAX", "AVERAGE", "MEDIAN", "ROUND",
			"ABS", "SUMIF", "AVERAGEIF", "SMALL", "LARGE", "MODE", "INT", "TRUNC", "ROUNDUP",
			"ROUNDDOWN", "SUBTOTAL", "IFERROR" };
		const struct func *q = &funcs[t[1] | t[2] << 8];
		int n = t[3], own = 0;

		for (i = 0; i < 18; i++)
			own |= !strcmp(q->name, same[i]);
		if (own && !strcmp(q->name, "SUBTOTAL"))
			own = 2;
		if (q->fn == NULL && !strcmp(q->name, "IF"))
			own = 2;
		for (i = 0; i < n; i++) {
			next = look_of(next, sheet, row, col, &a);
			if (i + 1 == own)
				*fmt = a;
			else if (own && !*fmt && i + 1 > own && strcmp(q->name, "ROUND"))
				*fmt = a;
		}
		if (q->flags & FN_DATE)
			*fmt = fmt_id(q->flags & FN_TIME ? "yyyy-mm-dd h:mm" : "yyyy-mm-dd");
		else if (q->flags & FN_TIME)
			*fmt = fmt_id("h:mm");
		else if (q->flags & FN_MONEY)
			*fmt = fmt_id("[$$-409]#,##0.00;[Red]-[$$-409]#,##0.00");
		else if (q->flags & FN_PCT)
			*fmt = fmt_id("0.00%");
		return next;
	}
	case T_PAREN:
	case T_NEG:
	case T_POS:
		return look_of(next, sheet, row, col, fmt);
	case T_PCT:
		return skip(t);
	case T_ADD:
	case T_SUB:
	case T_MUL:
	case T_DIV:
		next = look_of(next, sheet, row, col, &a);
		next = look_of(next, sheet, row, col, &b);
		if (fmts[a].kind >= K_DATE || fmts[b].kind >= K_DATE) {
			int da = fmts[a].kind == K_DATE || fmts[a].kind == K_DATETIME;
			int db = fmts[b].kind == K_DATE || fmts[b].kind == K_DATETIME;

			if (*t == T_ADD || (*t == T_SUB && !db))
				*fmt = da || !db ? a : b;
			else if (*t == T_SUB && fmts[a].kind == K_TIME)
				*fmt = a;
			return next;
		}
		/* an amount by a percentage is an amount, by an amount a number */
		if (*t == T_DIV)
			*fmt = fmts[b].kind == K_MONEY ? 0 : fmts[a].kind == K_MONEY ? a : 0;
		else if (fmts[a].kind == K_MONEY || fmts[b].kind == K_MONEY)
			*fmt = fmts[a].kind == K_MONEY ? a : b;
		else if (*t != T_MUL && a && b)
			*fmt = a;
		return next;
	}
	return skip(t);
}

int calc_look(const struct code *c, int sheet, int row, int col)
{
	int fmt = 0;

	if (!(c->flags & CF_RAW))
		look_of(c->t, sheet, row, col, &fmt);
	return fmt;
}

/* ---------- a formula ---------- */

void calc_form(struct form *f)
{
	int s, r, c, e, first, need;
	struct val v;

	if (f->state & (FS_BUSY | FS_OPEN) || wanted)
		return;
	if (f->code->flags & CF_RAW) {	/* only its last value is known */
		f->state &= ~FS_DIRTY;
		return;
	}
	if (level >= DEEP) {
		wanted = f;
		return;
	}
	s = at_sheet;
	r = at_row;
	c = at_col;
	e = ferr;
	level++;
	f->state |= FS_BUSY;
	f->low = level;
	low[level] = DEEP + 1;
	first = nopen;
	at_sheet = f->sheet;
	at_row = f->row;
	at_col = f->col;
	ferr = 0;
	memset(&v, 0, sizeof(v));
	eval(f->code->t, &v, f->code->flags & CF_ARRAY);
	if (!wanted)
		scalar(&v);
	f->state &= ~FS_BUSY;
	at_sheet = s;
	at_row = r;
	at_col = c;
	ferr = e;
	need = low[level--];
	if (wanted) {
		val_free(&v);
		while (nopen > first) {		/* once more, later */
			open[--nopen]->state &= ~FS_OPEN;
			open[nopen]->state |= FS_DIRTY;
		}
		return;
	}
	if (need <= DEEP) {
		val_free(&v);
		memset(&v, 0, sizeof(v));
		v.t = V_ERR;
		v.err = ERR_LOOP;
		if (need <= level) {
			f->state |= FS_OPEN;
			f->low = need;
			GROW(open, nopen, opencap);
			open[nopen++] = f;
			if (need < low[level])
				low[level] = need;
		} else {
			while (nopen > first)
				open[--nopen]->state &= ~FS_OPEN;
		}
	}
	if (f->type == C_STR)
		str_put(f->s);
	switch (v.t) {
	case V_STR:
		f->type = C_STR;
		f->s = v.s;
		break;
	case V_ERR:
		f->type = C_ERR;
		f->err = v.err;
		break;
	case V_BOOL:
		f->type = C_BOOL;
		f->v = v.v;
		break;
	default:
		f->type = C_NUM;
		f->v = v.t == V_NUM ? v.v : 0;
	}
	f->state &= ~FS_DIRTY;
}

static struct form **waits;
static int nwaits, waitcap;

/* one, and first all that it needs */
static void calc_deep(struct form *f)
{
	nwaits = 0;
	for (;;) {
		wanted = NULL;
		calc_form(f);
		if (!wanted) {
			f->state &= ~FS_WAITS;
			if (!nwaits)
				return;
			f = waits[--nwaits];
			continue;
		}
		if (wanted->state & FS_WAITS || wanted == f) {
			/* it waits for itself */
			if (wanted->type == C_STR)
				str_put(wanted->s);
			wanted->type = C_ERR;
			wanted->err = ERR_LOOP;
			wanted->state &= ~FS_DIRTY;
			continue;
		}
		GROW(waits, nwaits, waitcap);
		waits[nwaits++] = f;
		f->state |= FS_WAITS;
		f = wanted;
	}
}

int calc_once(struct code *c, int sheet, int row, int col, double *v, struct str **s, int *err)
{
	struct form *f = form_new(code_get(c), sheet, row, col);
	int type;

	calc_deep(f);
	type = f->type;
	if (type == C_STR)
		*s = str_get(f->s);
	else if (type == C_ERR)
		*err = f->err;
	else
		*v = f->v;
	form_free(f);
	return type;
}

/* ---------- what is touched ---------- */

struct span {
	int lo, hi;			/* rows */
};
struct touched {
	struct span *col;
	int n, cap;
	struct area all;		/* and this, if r0 >= 0 */
};
static struct touched *touch;		/* by the sheets' ids */
static int ntouch, any;

static struct touched *touched_of(int sheet)
{
	if (sheet >= ntouch) {
		int n = nids + 4, i;

		touch = xrealloc(touch, n * sizeof(*touch));
		for (i = ntouch; i < n; i++) {
			memset(&touch[i], 0, sizeof(*touch));
			touch[i].all.r0 = -1;
		}
		ntouch = n;
	}
	return &touch[sheet];
}

void calc_touch(int sheet, int row, int col)
{
	struct touched *t = touched_of(sheet);

	while (t->n <= col) {
		GROW(t->col, t->n, t->cap);
		t->col[t->n].lo = MAXROW;
		t->col[t->n++].hi = -1;
	}
	if (row < t->col[col].lo)
		t->col[col].lo = row;
	if (row > t->col[col].hi)
		t->col[col].hi = row;
	any = 1;
}

void calc_area(int sheet, const struct area *a)
{
	struct touched *t = touched_of(sheet);

	if (t->all.r0 < 0) {
		t->all = *a;
	} else {
		if (a->r0 < t->all.r0)
			t->all.r0 = a->r0;
		if (a->c0 < t->all.c0)
			t->all.c0 = a->c0;
		if (a->r1 > t->all.r1)
			t->all.r1 = a->r1;
		if (a->c1 > t->all.c1)
			t->all.c1 = a->c1;
	}
	any = 1;
}

static int refers(const struct code *c, int sheet, int row, int col, int deeper)
{
	int i, k;

	if (c->flags & CF_RAW)
		return 0;
	for (i = 0; i < c->n; i += tok_len(c->t + i)) {
		const uchar *t = c->t + i;
		const struct touched *q;
		struct ref r;

		if (*t == T_NAME && deeper < 5) {
			struct code *n = names[t[1] | t[2] << 8].code;

			if (n && (n->flags & CF_VOLATILE || refers(n, sheet, 0, 0, deeper + 1)))
				return 1;
			continue;
		}
		if ((*t != T_REF && *t != T_AREA) || !ref_get(t, &r, row, col))
			continue;
		k = r.sheet == OWN ? sheet : r.sheet;
		if (k >= ntouch)
			continue;
		q = &touch[k];
		if (q->all.r0 >= 0 && r.r0 <= q->all.r1 && r.r1 >= q->all.r0 &&
		    r.c0 <= q->all.c1 && r.c1 >= q->all.c0)
			return 1;
		for (k = r.c0; k <= r.c1 && k < q->n; k++)
			if (r.r0 <= q->col[k].hi && r.r1 >= q->col[k].lo)
				return 1;
	}
	return 0;
}

void calc_now(void)
{
	int i, k, found, pass = 0;

	if (!any)
		return;
	/* new formulas, and those whose references changed, are marked already */
	for (k = 0; k < nchain; k++)
		if (chain[k] && chain[k]->state & FS_DIRTY)
			calc_touch(chain[k]->sheet, chain[k]->row, chain[k]->col);
	do {
		found = 0;
		for (k = 0; k < nchain; k++) {
			struct form *f = chain[pass & 1 ? nchain - 1 - k : k];

			if (!f || f->state & FS_DIRTY)
				continue;
			if ((!pass && f->code->flags & CF_VOLATILE) ||
			    (f->code->flags & (CF_REFS | CF_NAMES) &&
			     refers(f->code, f->sheet, f->row, f->col, 0))) {
				f->state |= FS_DIRTY;
				calc_touch(f->sheet, f->row, f->col);
				found = 1;
			}
		}
		pass++;
	} while (found);
	calc_busy = 1;
	for (i = 0; i < nchain; i++)
		if (chain[i] && chain[i]->state & FS_DIRTY)
			calc_deep(chain[i]);
	calc_busy = 0;
	for (i = 0; i < ntouch; i++) {
		touch[i].n = 0;
		touch[i].all.r0 = -1;
	}
	any = 0;
}

void calc_all(void)
{
	int i;

	for (i = 0; i < nchain; i++)
		if (chain[i])
			chain[i]->state |= FS_DIRTY;
	any = 1;
	calc_now();
}

/* after a file was read: only those whose values it didn't have */
void calc_new(void)
{
	any = 1;
	calc_now();
}

void calc_clear(void)
{
	int i;

	for (i = 0; i < ntouch; i++) {
		touch[i].n = 0;
		touch[i].all.r0 = -1;
	}
	any = 0;
}

void calc_setup(void)
{
#ifdef __i386__
	unsigned short w;

	__asm__ volatile ("fnstcw %0" : "=m" (w));
	w = (w & ~0x300) | 0x200;
	__asm__ volatile ("fldcw %0" : : "m" (w));
#endif
}
