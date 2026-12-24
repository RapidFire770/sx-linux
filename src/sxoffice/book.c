/*
 * book.c - what the readers and writers of .ods, .xlsx and .csv files share,
 * see book.h.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "book.h"

int book_loading;
static int loaded;			/* sheets that the file had so far */

int book_sheet(const char *name, int n)
{
	char *t = xalloc(n + 1);
	struct sheet *s;

	memcpy(t, name, n);
	s = sheet_new(t, nsheets);
	s->coming = 1;
	free(t);
	return s->id;
}

struct sheet *load_sheet(const char *name)
{
	int id = sheet_find(name, strlen(name)), i;
	struct sheet *s;

	if (id < 0 || !by_id[id]->coming) {
		s = sheet_new(name, loaded);
	} else {
		s = by_id[id];
		for (i = sheet_index(id); i > loaded; i--)
			sheets[i] = sheets[i - 1];
		sheets[loaded] = s;
		s->coming = 0;
	}
	loaded++;
	return s;
}

void load_name(const char *s, int sheet, struct code *c)
{
	int n = strlen(s), k = name_find(s, n, sheet);

	/* one that a formula had before this */
	if (k >= 0 && names[k].sheet < 0 && names[k].code->t[0] == T_ERR) {
		code_put(names[k].code);
		names[k].code = c;
		names[k].sheet = sheet;
	} else {
		name_add(s, n, sheet, c);
	}
}

struct form *load_form(struct sheet *s, struct cell *c, int col, struct code *k)
{
	c->type = C_FORM;
	c->f = form_new(k, s->id, c->row, col);
	form_chain(c->f, 1);
	return c->f;
}

/* ---------- rows ---------- */

static struct run {
	int row, n, high, hidden, set, style;
} *runs;
static int nruns, runcap;

void load_rows(int row, int n, int high, int hidden, int set, int style)
{
	struct run *r = nruns ? &runs[nruns - 1] : NULL;

	if (r && r->row + r->n == row && r->high == high && r->hidden == hidden &&
	    r->set == set && r->style == style) {
		r->n += n;
		return;
	}
	GROW(runs, nruns, runcap);
	runs[nruns++] = (struct run){ row, n, high, hidden, set, style };
}

void load_done(struct sheet *s)
{
	int i, k, best = 0, rows, cols;

	/* the height that most rows have; those that are empty count too */
	for (i = 0; i < nruns; i++) {
		int n = 0;

		if (!runs[i].high)
			continue;
		for (k = 0; k < nruns; k++)
			if (runs[k].high == runs[i].high)
				n += runs[k].n;
		if (n > best) {
			best = n;
			s->high = runs[i].high;
		}
		if (i > 200)
			break;
	}
	extent(s, &rows, &cols);
	for (i = 0; i < nruns; i++) {
		struct run *r = &runs[i];

		if ((!r->high || r->high == s->high) && !r->hidden && !r->style)
			continue;
		/* a million rows that look like something: only those near the cells */
		for (k = 0; k < r->n && (k < 200 || r->row + k < rows); k++) {
			struct rowat *t = row_make(s, r->row + k);

			t->high = r->high ? r->high : s->high;
			t->hidden = r->hidden;
			t->set = r->set;
			t->style = r->style;
		}
	}
	nruns = 0;
}

void rows_start(struct rows *r, struct sheet *s)
{
	r->s = s;
	r->row = -1;
	r->k = 0;
	r->rat = NULL;
	r->at = xalloc((s->ncol + 1) * sizeof(*r->at));
}

int rows_next(struct rows *r)
{
	int i, best = MAXROW;
	struct sheet *s = r->s;

	for (i = 0; i < s->ncol; i++) {
		struct col *q = &s->col[i];

		if (r->at[i] < q->n && q->c[r->at[i]].row == r->row)
			r->at[i]++;
		if (r->at[i] < q->n && q->c[r->at[i]].row < best)
			best = q->c[r->at[i]].row;
	}
	if (r->k < s->nrat && s->rat[r->k].row == r->row)
		r->k++;
	r->rat = NULL;
	if (r->k < s->nrat && s->rat[r->k].row <= best) {
		best = s->rat[r->k].row;
		r->rat = &s->rat[r->k];
	}
	r->row = best;
	if (best < MAXROW)
		return 1;
	free(r->at);
	r->at = NULL;
	return 0;
}

struct cell *rows_cell(struct rows *r, int col)
{
	struct col *q = &r->s->col[col];

	return r->at[col] < q->n && q->c[r->at[col]].row == r->row ? &q->c[r->at[col]] : NULL;
}

/* ---------- charts ---------- */

int chart_series(const struct chart *c)
{
	int n = c->by_rows ? c->data.r1 - c->data.r0 + 1 - c->head :
		c->data.c1 - c->data.c0 + 1 - c->side;

	return n < 0 ? 0 : n > 60 ? 60 : n;
}

void chart_one(const struct chart *c, int i, struct area *vals, struct area *name)
{
	const struct area *d = &c->data;

	if (c->by_rows) {
		int r = d->r0 + c->head + i;

		*vals = (struct area){ r, d->c0 + c->side, r, d->c1 };
		*name = (struct area){ c->side ? r : -1, d->c0, r, d->c0 };
	} else {
		int k = d->c0 + c->side + i;

		*vals = (struct area){ d->r0 + c->head, k, d->r1, k };
		*name = (struct area){ c->head ? d->r0 : -1, k, d->r0, k };
	}
}

int chart_names(const struct chart *c, struct area *a)
{
	const struct area *d = &c->data;

	if (c->by_rows)
		*a = (struct area){ d->r0, d->c0 + c->side, d->r0, d->c1 };
	else
		*a = (struct area){ d->r0 + c->head, d->c0, d->r1, d->c0 };
	return c->by_rows ? c->head : c->side;
}

/* those of the 16 colours that are easy to tell apart */
int chart_colour(int i)
{
	static const int c[] = { 0x000080, 0xFF0000, 0x008000, 0xFFFF00, 0x800080, 0x00FFFF,
		0x808000, 0x0000FF, 0x800000, 0x00FF00, 0x808080, 0xFF00FF };

	return c[i % 12];
}

static void join(struct area *a, const struct area *b)
{
	if (b->r0 < a->r0)
		a->r0 = b->r0;
	if (b->c0 < a->c0)
		a->c0 = b->c0;
	if (b->r1 > a->r1)
		a->r1 = b->r1;
	if (b->c1 > a->c1)
		a->c1 = b->c1;
}

void parts_series(struct chart_parts *p, int sheet, const struct area *vals, int has_name)
{
	if (p->sheet >= 0 && p->sheet != sheet)
		return;
	p->sheet = sheet;
	if (!p->n++) {
		p->first = p->c->data = *vals;
		p->named = has_name;
		p->c->by_rows = vals->r0 == vals->r1 && vals->c0 < vals->c1;
	} else {
		join(&p->c->data, vals);
	}
}

/* the names have to stand beside the values, or they are left out */
void parts_end(struct chart_parts *p)
{
	struct chart *c = p->c;

	if (!p->n)
		return;
	c->data_sheet = p->sheet;
	if (p->names.r0 >= 0) {
		const struct area *a = &p->names;

		if (c->by_rows ? a->r0 == a->r1 && a->r1 < c->data.r0 : a->c0 == a->c1 && a->c1 < c->data.c0) {
			if (c->by_rows)
				c->data.r0 = a->r0;
			else
				c->data.c0 = a->c0;
			*(c->by_rows ? &c->head : &c->side) = 1;
		}
	}
	if (p->named) {
		if (c->by_rows && c->data.c0 > 0) {
			c->data.c0--;
			c->side = 1;
		} else if (!c->by_rows && c->data.r0 > 0) {
			c->data.r0--;
			c->head = 1;
		}
	}
	if (chart_series(c) > p->n && p->n > 0)
		lose("a chart of columns that aren't side by side");
}

/* ---------- any file ---------- */

int book_kind(const char *path)
{
	const char *e = strrchr(path, '.');

	if (!e)
		return BF_NONE;
	return !strcasecmp(e, ".ods") || !strcasecmp(e, ".ots") ? BF_ODS :
		!strcasecmp(e, ".xlsx") || !strcasecmp(e, ".xlsm") ? BF_XLSX :
		!strcasecmp(e, ".csv") ? BF_CSV : !strcasecmp(e, ".tsv") ||
		!strcasecmp(e, ".tab") || !strcasecmp(e, ".txt") ? BF_TSV : BF_NONE;
}

int book_read(const char *path)
{
	struct zip *z;
	int ok, i, kind;

	errno = 0;
	z = zip_open(path);
	if (!z && errno != EINVAL)
		return 0;
	kind = !z ? BF_CSV : zip_has(z, "xl/workbook.xml") ? BF_XLSX :
		zip_has(z, "content.xml") ? BF_ODS : BF_NONE;
	if (z)
		zip_close(z);
	if (kind == BF_NONE)
		return 0;
	book_clear();
	buf_free(&lost);
	loaded = nruns = 0;
	book_loading = 1;
	ok = kind == BF_ODS ? ods_read(path) : kind == BF_XLSX ? xlsx_read(path) : csv_read(path);
	book_loading = 0;
	if (!loaded)
		load_sheet("Sheet1");
	if (now < 0 || now >= nsheets)
		now = 0;
	/* sheets that aren't there after all */
	step_begin("");
	for (i = nsheets - 1; i >= 0; i--)
		if (sheets[i]->coming)
			drop_sheet(sheets[i]);
	step_end();
	if (now >= nsheets || now < 0 || sheets[now]->hidden)
		for (now = 0; now < nsheets - 1 && sheets[now]->hidden; now++)
			;
	calc_new();
	step_forget();
	book_changed = 0;
	return ok;
}

int book_write(const char *path, int kind)
{
	return kind == BF_XLSX ? xlsx_write(path) : kind == BF_CSV || kind == BF_TSV ?
		csv_write(path) : ods_write(path);
}
