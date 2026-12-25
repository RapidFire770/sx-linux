/*
 * gcmds.c - what the Spreadsheet's commands do to the cells: copying, looks,
 * rows and columns, filling, sorting, the filter, finding.
 *
 * Whole columns and rows are selected with one click, and have a million
 * cells. So a command goes over the cells that there are, and gives a whole
 * column its look as a column.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "celltext.h"
#include "grid.h"
#include "book.h"
#include "func.h"

#define TOO_MANY 60000			/* new cells in one go: 1 MB */

static int too_many(double n)
{
	if (n <= TOO_MANY)
		return 0;
	ui_message(win, "Spreadsheet", "That is too much at once. Select fewer cells, "
		   "or whole columns with a click on their letters.");
	return 1;
}

static int whole_cols(const struct area *a)
{
	return !a->r0 && a->r1 == MAXROW - 1;
}

static int whole_rows(const struct area *a)
{
	return !a->c0 && a->c1 == MAXCOL - 1;
}

static int filled(const struct sheet *s, int row, int col)
{
	const struct cell *c = row < 0 || col < 0 ? NULL : cell_at(s, row, col);

	return c && c->type != C_NONE;
}

/* the last row there is something about, and column */
static int last_row(const struct sheet *s)
{
	int r, c;

	extent(s, &r, &c);
	return s->nrat && s->rat[s->nrat - 1].row >= r ? s->rat[s->nrat - 1].row : r - 1;
}

void do_undo(int redo)
{
	if (editing) {
		edit_key('Z' & 31, UI_CTRL);
		return;
	}
	if (!step_undo(redo))
		return;
	chart_sel = NULL;
	copied_forget();
	changed();
	moved(1);
}

/* ---------- copying ---------- */

static struct {
	struct { int row, col; struct cell c; } *c;	/* counted from the corner */
	int n, cap;
	int rows, cols;
	struct area *merge;
	int nmerge, mergecap;
	int sheet;			/* for a cut: it is moved when it is pasted */
	struct area from;
	int cut;
	u32 sum;			/* of the text on the clipboard */
} held;

static u32 sum_of(const char *s)
{
	u32 h = 5381;

	while (*s)
		h = h * 33 ^ (uchar)*s++;
	return h;
}

/* the frame goes, and what was cut stays where it is */
void copied_forget(void)
{
	held.cut = 0;
	if (nframes && !editing) {
		nframes = 0;
		grid_update();
	}
}

/* another book is opened: nothing in it can be the same */
void clip_drop(void)
{
	int i;

	for (i = 0; i < held.n; i++)
		cell_free(&held.c[i].c);
	held.n = held.nmerge = held.rows = held.cut = 0;
	nframes = 0;
}

static void add_quoted(struct buf *b, const char *s, int n)
{
	int i;

	if (!memchr(s, '\t', n) && !memchr(s, '\n', n) && s[0] != '"') {
		buf_add(b, s, n);
		return;
	}
	buf_add(b, "\"", 1);
	for (i = 0; i < n; i++) {
		if (s[i] == '"')
			buf_add(b, "\"", 1);
		buf_add(b, s + i, 1);
	}
	buf_add(b, "\"", 1);
}

void do_copy(int cut)
{
	struct area a;
	struct sheet *s = SH;
	struct buf b = { 0, 0, 0 };
	int i, k, r;
	char t[4000];

	if (edit_text(cut ? EDT_CUT : EDT_COPY) || chart_sel)
		return;
	clip_drop();
	used(&a);
	if ((double)(a.r1 - a.r0 + 1) * (a.c1 - a.c0 + 1) > 3000)
		hold_on("Copying...");
	held.rows = a.r1 - a.r0 + 1;
	held.cols = a.c1 - a.c0 + 1;
	held.sheet = s->id;
	held.from = a;
	for (i = a.c0; i <= a.c1 && i < s->ncol; i++) {
		struct col *q = &s->col[i];

		for (k = col_first(q, a.r0); k < q->n && q->c[k].row <= a.r1; k++) {
			GROW(held.c, held.n, held.cap);
			held.c[held.n].row = q->c[k].row - a.r0;
			held.c[held.n].col = i - a.c0;
			cell_copy(&held.c[held.n++].c, &q->c[k], s, q->c[k].row, i);
		}
	}
	for (i = 0; i < s->nmerge; i++) {
		struct area *m = &s->merge[i];

		if (m->r0 < a.r0 || m->r1 > a.r1 || m->c0 < a.c0 || m->c1 > a.c1)
			continue;
		GROW(held.merge, held.nmerge, held.mergecap);
		held.merge[held.nmerge++] = (struct area){ m->r0 - a.r0, m->c0 - a.c0,
			m->r1 - a.r0, m->c1 - a.c0 };
	}
	/* and as text, for other programs */
	buf_add(&b, "", 0);
	for (r = a.r0; r <= a.r1; r++) {
		for (i = a.c0; i <= a.c1; i++) {
			if (i > a.c0)
				buf_add(&b, "\t", 1);
			k = cell_text(s, r, i, t, sizeof(t));
			if (k > 0)
				add_quoted(&b, t, k);
		}
		if (a.r0 != a.r1)
			buf_add(&b, "\n", 1);
	}
	held.sum = sum_of(b.s);
	held.cut = cut;
	ui_set_clipboard(b.s);
	buf_free(&b);
	if (is_saying())
		unsay();
	selection(&frames[0].a);
	frames[0].sheet = s->id;
	frames[0].colour = 0;
	frames[0].dots = 1;
	nframes = 1;
	grid_update();
}

/* a table of text: cells between tabs, a row a line */
static void paste_text(char *s)
{
	int row = SH->row, col = SH->col0, r = row, c = col, c1 = col;
	struct sheet *sh = SH;

	if (!strchr(s, '\t') && !strchr(s, '\n') && s[0] != '"') {
		struct area a;

		used(&a);
		step_begin("Paste");
		if (one_cell())
			set_text(sh, row, col, s);
		else if (!too_many((double)(a.r1 - a.r0 + 1) * (a.c1 - a.c0 + 1)))
			for (r = a.r0; r <= a.r1; r++)
				for (c = a.c0; c <= a.c1; c++)
					set_text(sh, r, c, s);
		fit_rows(sh, a.r0, a.r1);
		step_end();
		changed();
		return;
	}
	step_begin("Paste");
	while (*s && r < MAXROW) {
		char *o = s, *e = s, end;

		if (*s == '"') {		/* until the next lone one */
			for (e = s + 1; *e && (*e != '"' || e[1] == '"'); e++) {
				e += *e == '"';
				*o++ = *e;
			}
			if (*e)
				e++;
			while (*e && *e != '\t' && *e != '\n')
				*o++ = *e++;
		} else {
			while (*e && *e != '\t' && *e != '\n')
				e++;
			o = e;
		}
		end = *e;
		if (o > s && o[-1] == '\r')
			o--;
		*o = 0;
		if (c < MAXCOL && (*s || filled(sh, r, c)))
			set_text(sh, r, c, s);
		if (c > c1)
			c1 = c < MAXCOL ? c : MAXCOL - 1;
		if (end == '\t') {
			c++;
		} else {
			r++;
			c = col;
		}
		s = end ? e + 1 : e;
	}
	fit_rows(sh, row, r);
	step_end();
	changed();
	if (r > row)
		r--;
	select_area(&(struct area){ row, col, r < MAXROW ? r : MAXROW - 1, c1 });
}

static void paste_cells(int what, int row, int col)
{
	struct sheet *s = SH;
	int i, r, c;
	struct area to = { row, col, row + held.rows - 1, col + held.cols - 1 };

	if (what == PS_ALL || what == PS_VALUES) {	/* empty ones empty what is there */
		for (c = to.c0; c <= to.c1 && c < s->ncol; c++) {
			struct col *q = &s->col[c];

			for (i = col_first(q, to.r1 + 1) - 1; i >= 0 && q->c[i].row >= to.r0; i--) {
				struct cell none;

				memset(&none, 0, sizeof(none));
				if (what == PS_VALUES)
					none.style = q->c[i].style;
				set_cell(s, q->c[i].row, c, &none);
			}
		}
	}
	if (what == PS_ALL)
		for (i = 0; i < s->nmerge; i++)
			if (s->merge[i].r0 <= to.r1 && s->merge[i].r1 >= to.r0 &&
			    s->merge[i].c0 <= to.c1 && s->merge[i].c1 >= to.c0) {
				set_merge(s, &to, 0);
				break;
			}
	for (i = 0; i < held.n; i++) {
		const struct cell *k = &held.c[i].c;
		struct cell n;

		r = row + held.c[i].row;
		c = col + held.c[i].col;
		if (what == PS_TURNED) {
			r = row + held.c[i].col;
			c = col + held.c[i].row;
		}
		if (what == PS_LOOKS) {
			set_style(s, r, c, k->style);
			continue;
		}
		if (what == PS_VALUES || what == PS_TURNED) {
			double v = 0;
			int err = 0;
			struct str *t = NULL;

			memset(&n, 0, sizeof(n));
			n.type = value_of(k, &v, &t, &err);
			if (n.type == C_STR)
				n.s = str_keep(str_new(t->s, t->n));
			else if (n.type == C_ERR)
				n.err = err;
			else
				n.v = v;
		} else {
			cell_copy(&n, k, s, r, c);
		}
		n.style = what == PS_ALL || what == PS_TURNED ? k->style : style_at(s, r, c);
		if (what == PS_VALUES && !xfs[n.style].fmt && xfs[k->style].fmt) {
			struct xf x = xfs[n.style];	/* or a date is a number */

			x.fmt = xfs[k->style].fmt;
			n.style = xf_id(&x);
		}
		set_cell(s, r, c, &n);
	}
	for (i = 0; i < held.nmerge && what == PS_ALL; i++) {
		struct area m = held.merge[i];

		m.r0 += row;
		m.r1 += row;
		m.c0 += col;
		m.c1 += col;
		set_merge(s, &m, 1);
	}
}

void do_paste(int what)
{
	char *s;
	struct area a, to;
	int rows = held.rows, cols = held.cols, r, c, ours;

	if (edit_text(EDT_PASTE))
		return;
	s = ui_clipboard();
	if (!s) {
		say("Nothing to paste");
		return;
	}
	ours = held.rows && sum_of(s) == held.sum;
	if (!ours) {
		if (held.n > 500)
			clip_drop();		/* its memory */
		paste_text(s);
		free(s);
		return;
	}
	free(s);
	selection(&a);
	if (what == PS_TURNED) {
		rows = held.cols;
		cols = held.rows;
	}
	if (a.r0 + rows > MAXROW || a.c0 + cols > MAXCOL) {
		ui_message(win, "Paste", "It doesn't fit there.");
		return;
	}
	to = (struct area){ a.r0, a.c0, a.r0 + rows - 1, a.c0 + cols - 1 };
	step_begin("Paste");
	if (held.cut && what == PS_ALL && sheet_index(held.sheet) >= 0) {
		held.cut = 0;
		move_area(by_id[held.sheet], &held.from, SH, a.r0, a.c0);
	} else {
		/* several times, if more is selected */
		if (!one_cell() && (a.r1 - a.r0 + 1) % rows == 0 && (a.c1 - a.c0 + 1) % cols == 0 &&
		    (double)(a.r1 - a.r0 + 1) * (a.c1 - a.c0 + 1) <= TOO_MANY)
			to = a;
		for (r = to.r0; r <= to.r1; r += rows)
			for (c = to.c0; c <= to.c1; c += cols)
				paste_cells(what, r, c);
	}
	fit_rows(SH, to.r0, to.r1);
	step_end();
	nframes = 0;
	changed();
	select_area(&to);
}

/* ---------- emptying, looks ---------- */

void do_clear(int what)
{
	struct area a;
	struct sheet *s = SH;
	int i, k;

	if (chart_sel) {
		struct chart **q = &s->charts, *c;

		i = chart_sel->id;
		step_begin("Remove Chart");
		keep_charts(s);
		while (*q && (*q)->id != i)
			q = &(*q)->next;
		c = *q;
		if (c) {
			*q = c->next;
			c->next = NULL;
			chart_free(c);
		}
		chart_sel = NULL;
		step_end();
		changed();
		return;
	}
	selection(&a);
	step_begin(what == CL_LOOKS ? "Plain Cells" : "Empty Cells");
	if (what & CL_LOOKS) {
		struct xf x = xfs[0];

		what &= ~CL_LOOKS;
		set_look(X_ALL, &x);
	}
	for (i = a.c0; what && i <= a.c1 && i < s->ncol; i++) {
		struct col *q = &s->col[i];

		for (k = col_first(q, a.r1 + 1) - 1; k >= 0 && q->c[k].row >= a.r0; k--) {
			struct cell n;

			if (q->c[k].type == C_NONE)
				continue;
			memset(&n, 0, sizeof(n));
			n.style = q->c[k].style;
			set_cell(s, q->c[k].row, i, &n);
		}
	}
	fit_rows(s, a.r0, a.r1);
	step_end();
	changed();
}

static struct {				/* old looks and what becomes of them */
	int mask;
	struct xf x;
	int *to, n;
} re;

static int restyle(int old)
{
	struct xf x = xfs[old];
	int m = re.mask, i;

	if (old < re.n && re.to[old] >= 0)
		return re.to[old];
	if (m == X_ALL)
		x = re.x;
	if (m & X_COLOUR) x.colour = re.x.colour;
	if (m & X_BACK) x.back = re.x.back;
	if (m & X_FMT) x.fmt = re.x.fmt;
	if (m & X_FONT) x.font = re.x.font;
	if (m & X_SIZE) x.size = re.x.size;
	if (m & X_BOLD) x.bold = re.x.bold;
	if (m & X_ITALIC) x.italic = re.x.italic;
	if (m & X_UNDER) x.under = re.x.under;
	if (m & X_STRIKE) x.strike = re.x.strike;
	if (m & X_HALIGN) x.halign = re.x.halign;
	if (m & X_VALIGN) x.valign = re.x.valign;
	if (m & X_WRAP) x.wrap = re.x.wrap;
	if (m & X_INDENT) x.indent = re.x.indent;
	if (m & X_LINES) {
		memcpy(x.line, re.x.line, sizeof(x.line));
		memcpy(x.lcol, re.x.lcol, sizeof(x.lcol));
	}
	i = xf_id(&x);
	if (old < re.n)
		re.to[old] = i;
	return i;
}

/* restyle() for all that is selected; NULL: that was too much */
static int style_all(struct area a)
{
	struct sheet *s = SH;
	int i, k, r, cols;

	re.n = nxfs;
	free(re.to);
	re.to = xalloc(re.n * sizeof(int));
	for (i = 0; i < re.n; i++)
		re.to[i] = -1;
	if (whole_cols(&a) || whole_rows(&a)) {
		if (!whole_cols(&a) && too_many(a.r1 - a.r0 + 1))
			return 0;
		/* the whole sheet: not all of its 16384 columns, only those that
		 * may ever be used */
		cols = a.c1 - a.c0 > 1000 ? (s->ncol > 100 ? s->ncol : 100) - 1 : a.c1;
		for (i = a.c0; i <= a.c1 && i < s->ncol; i++) {
			struct col *q = &s->col[i];

			for (k = col_first(q, a.r1 + 1) - 1; k >= 0 && q->c[k].row >= a.r0; k--)
				set_style(s, q->c[k].row, i, restyle(q->c[k].style));
		}
		if (whole_cols(&a)) {
			for (k = s->nrat - 1; k >= 0; k--) {	/* rows with a look come first */
				struct rowat *q = &s->rat[k];

				if (!q->style)
					continue;
				if (whole_rows(&a))
					set_row(s, q->row, q->high, q->hidden, q->set,
						restyle(q->style));
				else
					for (i = a.c0; i <= cols; i++)
						if (!cell_at(s, q->row, i))
							set_style(s, q->row, i, restyle(q->style));
			}
			for (i = a.c0; i <= cols; i++) {
				struct col *q = i < s->ncol ? &s->col[i] : NULL;

				set_col(s, i, q ? q->width : s->width, q ? q->hidden : 0,
					restyle(q ? q->style : 0));
			}
		} else {
			for (r = a.r0; r <= a.r1; r++) {
				struct rowat *q = row_at(s, r);

				set_row(s, r, q ? q->high : s->high, q ? q->hidden : 0,
					q ? q->set : 0, restyle(q ? q->style : 0));
			}
		}
		return 1;
	}
	if (too_many((double)(a.r1 - a.r0 + 1) * (a.c1 - a.c0 + 1)))
		return 0;
	for (i = a.c0; i <= a.c1; i++)
		for (r = a.r0; r <= a.r1; r++) {
			int old = style_at(s, r, i), to = restyle(old);

			if (old != to)
				set_style(s, r, i, to);
		}
	return 1;
}

void set_look(int mask, const struct xf *x)
{
	struct area a;

	if (!edit_done())
		return;
	selection(&a);
	re.mask = mask;
	re.x = *x;
	step_begin("Look");
	style_all(a);
	if (mask & (X_WRAP | X_SIZE | X_FONT))
		fit_rows(SH, a.r0, a.r1);
	step_end();
	changed();
}

void toggle_look(int what)
{
	struct xf x = xfs[style_at(SH, SH->row, SH->col0)];

	x.bold = !x.bold;
	x.italic = !x.italic;
	x.under = !x.under;
	x.strike = !x.strike;
	x.wrap = !x.wrap;
	set_look(what, &x);
}

void set_format(const char *code)
{
	struct xf x = xfs[0];

	x.fmt = fmt_id(code);
	set_look(X_FMT, &x);
}

void more_places(int d)
{
	struct sheet *s = SH;
	struct xf x = xfs[style_at(s, s->row, s->col0)];
	int n = fmt_places(x.fmt);

	if (n < 0) {				/* as many as it shows now */
		char t[200], *p;

		cell_text(s, s->row, s->col0, t, sizeof(t));
		p = strchr(t, '.');
		n = p ? strspn(p + 1, "0123456789") : 0;
	}
	n += d;
	x.fmt = fmt_with(x.fmt, n < 0 ? 0 : n > 15 ? 15 : n);
	set_look(X_FMT, &x);
}

static void set_side(struct sheet *s, int row, int col, int side, int line, int colour)
{
	int old = style_at(s, row, col);
	struct xf x = xfs[old];

	if (x.line[side] == line && (!line || x.lcol[side] == colour))
		return;
	x.line[side] = line;
	x.lcol[side] = line ? colour : NO_COLOUR;
	set_style(s, row, col, xf_id(&x));
}

/* one line of a cell; the cell beside it had maybe one at the same place */
static void put_side(struct sheet *s, int row, int col, int side, int line, int colour)
{
	static const schar dr[] = { 0, 0, -1, 1 }, dc[] = { -1, 1, 0, 0 };
	int r = row + dr[side], c = col + dc[side];

	set_side(s, row, col, side, line, colour);
	if (r >= 0 && c >= 0 && r < MAXROW && c < MAXCOL &&
	    xfs[style_at(s, r, c)].line[side ^ 1])
		set_side(s, r, c, side ^ 1, LN_NONE, 0);
}

void set_lines(int what, int line, int colour)
{
	struct area a;
	struct sheet *s = SH;
	int r, c;

	if (!edit_done())
		return;
	used(&a);
	if (too_many((double)(a.r1 - a.r0 + 1) * (a.c1 - a.c0 + 1)))
		return;
	step_begin("Lines");
	for (r = a.r0; r <= a.r1; r++)
		for (c = a.c0; c <= a.c1; c++) {
			int all = what == LI_ALL, box = what == LI_BOX;

			if (what == LI_NONE) {
				put_side(s, r, c, B_LEFT, LN_NONE, 0);
				put_side(s, r, c, B_RIGHT, LN_NONE, 0);
				put_side(s, r, c, B_TOP, LN_NONE, 0);
				put_side(s, r, c, B_BOTTOM, LN_NONE, 0);
				continue;
			}
			/* a line between two cells belongs to the first one */
			if (c == a.c0 && (all || box || what == LI_LEFT))
				put_side(s, r, c, B_LEFT, line, colour);
			if (r == a.r0 && (all || box || what == LI_TOP))
				put_side(s, r, c, B_TOP, line, colour);
			if (all || (c == a.c1 && (box || what == LI_RIGHT)))
				put_side(s, r, c, B_RIGHT, line, colour);
			if (all || (r == a.r1 && (box || what == LI_BOTTOM)))
				put_side(s, r, c, B_BOTTOM, line, colour);
		}
	step_end();
	changed();
}

/* ---------- rows and columns ---------- */

void do_insert(int cols)
{
	struct sheet *s = SH;
	struct area a;
	int n, i, k, from;

	if (!edit_done())
		return;
	selection(&a);
	n = cols ? a.c1 - a.c0 + 1 : a.r1 - a.r0 + 1;
	from = cols ? a.c0 : a.r0;
	if (n > 5000) {
		too_many(1e9);
		return;
	}
	step_begin(cols ? "Insert Columns" : "Insert Rows");
	if (!set_shift(s, cols, from, n)) {
		step_end();
		ui_message(win, "Insert", "There is no room: the last rows or columns are in use.");
		return;
	}
	/* they look like the ones before them */
	if (from > 0 && cols) {
		struct col *q = from - 1 < s->ncol ? &s->col[from - 1] : NULL;

		for (i = 0; q && i < n; i++) {
			set_col(s, from + i, s->col[from - 1].width, 0, s->col[from - 1].style);
			for (k = 0; k < s->col[from - 1].n && s->col[from - 1].n < 2000; k++)
				if (s->col[from - 1].c[k].style)
					set_style(s, s->col[from - 1].c[k].row, from + i,
						  s->col[from - 1].c[k].style);
		}
	} else if (from > 0) {
		for (i = 0; i < n && n < 200; i++)
			for (k = 0; k < s->ncol; k++) {
				const struct cell *c = cell_at(s, from - 1, k);

				if (c && c->style)
					set_style(s, from + i, k, c->style);
			}
	}
	step_end();
	copied_forget();
	changed();
}

void do_delete(int cols)
{
	struct sheet *s = SH;
	struct area a;
	int n, from, end;

	if (!edit_done())
		return;
	selection(&a);
	from = cols ? a.c0 : a.r0;
	end = cols ? s->ncol - 1 : last_row(s);
	for (n = 0; n < s->nmerge; n++)
		if ((cols ? s->merge[n].c1 : s->merge[n].r1) > end)
			end = cols ? s->merge[n].c1 : s->merge[n].r1;
	if ((cols ? a.c1 : a.r1) < end)
		end = cols ? a.c1 : a.r1;
	n = end - from + 1;
	if (n > 0) {
		step_begin(cols ? "Remove Columns" : "Remove Rows");
		set_shift(s, cols, from, -n);
		step_end();
	}
	copied_forget();
	changed();
	go(cols ? a.r0 && !whole_cols(&a) ? a.r0 : s->top : from,
	   cols ? from : a.c0 && !whole_rows(&a) ? a.c0 : s->left);
}

/* as high as it has to be, if the user didn't say how high; at: on the way
 * through all rows, or NULL */
static int high_for(struct sheet *s, int row, struct rows *at)
{
	int c, h = s->high, usual = xfs[0].size;

	for (c = 0; c < s->ncol; c++) {
		const struct cell *k = at ? rows_cell(at, c) : cell_at(s, row, c);
		const struct area *m;
		const struct xf *x;
		int need, w, i;

		if (!k)
			continue;
		x = &xfs[k->style];
		if (x->size <= usual && !x->wrap && x->font == xfs[0].font &&
		    (k->type != C_STR || !strchr(k->s->s, '\n')))
			continue;
		m = merge_at(s, row, c);
		if ((k->type == C_NONE && x->size <= usual) || (m && m->r0 != m->r1))
			continue;
		for (w = 0, i = m ? m->c0 : c; i <= (m ? m->c1 : c); i++)
			w += col_width(s, i);
		need = ct_high(s, row, c, w);
		if (need > h)
			h = need;
	}
	return h > 8000 ? 8000 : h;
}

static void fit_row(struct sheet *s, int row, struct rows *at)
{
	struct rowat *q = row_at(s, row);
	int h;

	if (q && q->set)
		return;
	h = high_for(s, row, at);
	if (h != (q ? q->high : s->high))
		set_row(s, row, h, q ? q->hidden : 0, 0, q ? q->style : 0);
}

void fit_rows(struct sheet *s, int r0, int r1)
{
	struct rows all;

	if (r1 - r0 < 30) {
		for (; r0 <= r1 && r0 <= last_row(s); r0++)
			fit_row(s, r0, NULL);
		return;
	}
	rows_start(&all, s);
	while (rows_next(&all))
		if (all.row >= r0 && all.row <= r1)
			fit_row(s, all.row, &all);
}

void fit_new(struct sheet *s)
{
	int c, k, last = -1, usual = xfs[0].size;

	step_begin("");
	for (c = 0; c < s->ncol; c++)
		for (k = 0; k < s->col[c].n; k++) {
			const struct cell *q = &s->col[c].c[k];

			if (q->type != C_NONE && q->row != last &&
			    (xfs[q->style].size > usual || xfs[q->style].wrap) &&
			    !row_at(s, q->row)) {
				last = q->row;
				fit_rows(s, last, last);
			}
		}
	step_end();
}

void do_size(int cols, int from, int to, int size)
{
	struct sheet *s = SH;
	int i, k, end;

	if (from > to) {
		i = from;
		from = to;
		to = i;
	}
	step_begin(cols ? "Column Width" : "Row Height");
	if (cols) {
		if (to - from > 1000)
			to = (s->ncol > 100 ? s->ncol : 100) - 1;
		for (i = from; i <= to; i++) {
			struct col *q = i < s->ncol ? &s->col[i] : NULL;
			int w = size;

			if (size < 0) {
				int least = 0;

				for (k = 0; q && k < q->n; k++)
					if (q->c[k].type != C_NONE && !merge_at(s, q->c[k].row, i)) {
						int t = ct_wide(s, q->c[k].row, i);

						if (t > least)
							least = t;
					}
				w = least ? least : s->width;
				if (w > 9600)
					w = 9600;
			}
			set_col(s, i, w ? w : q ? q->width : s->width, !w,
				i < s->ncol ? s->col[i].style : 0);
		}
		/* wrapped text needs fewer lines, or more */
		if (to < s->ncol)
			fit_rows(s, 0, MAXROW);
	} else {
		end = last_row(s);
		if (to - from > 5000 && to > end)
			to = end > from + 200 ? end : from + 200;
		for (i = from; i <= to; i++) {
			struct rowat *q = row_at(s, i);
			int h = size < 0 ? high_for(s, i, NULL) : size;

			set_row(s, i, h ? h : q ? q->high : s->high,
				(q ? q->hidden & 2 : 0) | !h, size > 0, q ? q->style : 0);
		}
	}
	step_end();
	changed();
}

void do_hide(int cols, int hide)
{
	struct sheet *s = SH;
	struct area a;
	int i, end;

	if (!edit_done())
		return;
	selection(&a);
	step_begin(hide ? "Hide" : "Show");
	if (cols) {
		if (a.c0 == 0 && a.c1 >= MAXCOL - 1)
			a.c1 = s->ncol - 1;
		for (i = a.c0; i <= a.c1 && i < MAXCOL; i++) {
			struct col *q = i < s->ncol ? &s->col[i] : NULL;

			if ((q ? q->hidden : 0) != hide)
				set_col(s, i, q ? q->width : s->width, hide, q ? q->style : 0);
		}
	} else {
		end = last_row(s);
		if (a.r1 - a.r0 > 5000 && a.r1 > end)
			a.r1 = end;
		for (i = a.r0; i <= a.r1; i++) {
			struct rowat *q = row_at(s, i);
			int was = q ? q->hidden : 0;

			if ((was & 1) != hide)
				set_row(s, i, q ? q->high : s->high, (was & 2) | hide,
					q ? q->set : 0, q ? q->style : 0);
		}
	}
	step_end();
	/* the active cell must be in sight */
	i = s->row;
	end = s->col0;
	if (hide) {
		if (cols) {
			next_cell(&i, &end, 0, 1);
			if (end == s->col0)
				next_cell(&i, &end, 0, -1);
		} else {
			next_cell(&i, &end, 1, 0);
			if (i == s->row)
				next_cell(&i, &end, -1, 0);
		}
	}
	changed();
	if (hide)
		go(i, end);
}

void do_merge(int on)
{
	struct sheet *s = SH;
	struct area a;
	int i, k, more = 0;

	if (!edit_done())
		return;
	selection(&a);
	if (on && one_cell())
		return;
	if (on) {
		if (a.r1 - a.r0 > 1000 || a.c1 - a.c0 > 1000) {
			too_many(1e9);
			return;
		}
		for (i = a.c0; i <= a.c1 && i < s->ncol; i++)
			for (k = col_first(&s->col[i], a.r0); k < s->col[i].n &&
			     s->col[i].c[k].row <= a.r1; k++)
				more += s->col[i].c[k].type != C_NONE;
		if (filled(s, a.r0, a.c0))
			more--;
		if (more > 0 && ui_ask(win, "Merge Cells", "Only the first cell's text is kept. "
				       "The others are emptied.", "Merge|Cancel") != 1)
			return;
	}
	step_begin(on ? "Merge Cells" : "Split Cells");
	set_merge(s, &a, on);
	for (i = a.c0; more && i <= a.c1 && i < s->ncol; i++)
		for (k = s->col[i].n - 1; k >= 0; k--) {
			struct cell n, *c = &s->col[i].c[k];

			if (c->row < a.r0 || c->row > a.r1 || c->type == C_NONE ||
			    (c->row == a.r0 && i == a.c0))
				continue;
			memset(&n, 0, sizeof(n));
			n.style = c->style;
			set_cell(s, c->row, i, &n);
		}
	step_end();
	changed();
	go(a.r0, a.c0);
}

/* ---------- filling ---------- */

static void copy_to(struct sheet *s, int r0, int c0, int r, int c)
{
	const struct cell *k = cell_at(s, r0, c0);
	struct cell n;

	memset(&n, 0, sizeof(n));
	if (k)
		cell_copy(&n, k, s, r, c);
	else
		n.style = style_at(s, r0, c0);
	if (!k && !n.style && !cell_at(s, r, c))
		return;
	set_cell(s, r, c, &n);
}

void do_fill(int way)
{
	struct area a;
	int r, c;

	if (!edit_done())
		return;
	used(&a);
	if (way ? a.c0 == a.c1 : a.r0 == a.r1) {	/* from the one before */
		if (way ? !a.c0 : !a.r0)
			return;
		if (way)
			a.c0--;
		else
			a.r0--;
	}
	if (too_many((double)(a.r1 - a.r0 + 1) * (a.c1 - a.c0 + 1)))
		return;
	step_begin("Fill");
	for (r = a.r0 + !way; r <= a.r1; r++)
		for (c = a.c0 + way; c <= a.c1; c++)
			copy_to(SH, way ? r : a.r0, way ? a.c0 : c, r, c);
	fit_rows(SH, a.r0, a.r1);
	step_end();
	changed();
}

static const char *const words[4][12] = {
	{ "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday" },
	{ "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" },
	{ "January", "February", "March", "April", "May", "June", "July", "August",
	  "September", "October", "November", "December" },
	{ "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" }
};

/* how a row of cells goes on */
struct series {
	enum { SR_COPY, SR_ADD, SR_MONTHS, SR_WORDS, SR_COUNT } how;
	double from, step;
	int day;
	int list, len;
	char head[200];			/* "Item " */
	int digits;
};

static int word_of(const char *s, int *list)
{
	int l, i;

	for (l = 0; l < 4; l++)
		for (i = 0; i < 12 && words[l][i]; i++)
			if (!strcasecmp(words[l][i], s)) {
				*list = l;
				return i;
			}
	return -1;
}

/* cells n of them, from r, c on by dr, dc */
static void find_series(struct series *q, struct sheet *s, int r, int c, int dr, int dc, int n)
{
	int i, y, m, d, y1, m1, d1, k;
	const struct cell *a = cell_at(s, r, c), *b;

	memset(q, 0, sizeof(*q));
	if (!a)
		return;
	if (a->type == C_NUM) {
		int kind = fmts[xfs[a->style].fmt].kind;

		q->from = a->v;
		q->step = 1;
		for (i = 1; i < n; i++) {
			b = cell_at(s, r + i * dr, c + i * dc);
			if (!b || b->type != C_NUM)
				return;
			if (i == 1)
				q->step = b->v - a->v;
			else if (fabs(a->v + i * q->step - b->v) > 1e-9 * (fabs(b->v) + 1))
				break;
		}
		if (i == n) {
			q->how = SR_ADD;
			if (n == 1 && kind == K_PERCENT)
				q->step = 0.01;
			if (n == 1 && kind == K_TIME)
				q->step = 1.0 / 24;
		}
		if (kind != K_DATE || n < 2)
			return;
		/* the first of each month */
		b = cell_at(s, r + dr, c + dc);
		date_of(a->v, &y, &m, &d);
		date_of(b->v, &y1, &m1, &d1);
		k = (y1 - y) * 12 + m1 - m;
		if (!k || d != d1)
			return;
		for (i = 2; i < n; i++) {
			b = cell_at(s, r + i * dr, c + i * dc);
			date_of(b->v, &y1, &m1, &d1);
			if ((y1 - y) * 12 + m1 - m != k * i || d1 != d)
				return;
		}
		q->how = SR_MONTHS;
		q->step = k;
		q->day = d;
		return;
	}
	if (a->type != C_STR)
		return;
	k = word_of(a->s->s, &q->list);
	if (k >= 0) {
		q->from = k;
		q->step = 1;
		q->len = q->list < 2 ? 7 : 12;
		for (i = 1; i < n; i++) {
			int l, w;

			b = cell_at(s, r + i * dr, c + i * dc);
			w = b && b->type == C_STR ? word_of(b->s->s, &l) : -1;
			if (w < 0 || (l != q->list && w != 4))
				return;
			if (i == 1)
				q->step = w - k;
			else if (((int)(k + i * q->step) % q->len + q->len) % q->len != w)
				return;
		}
		q->how = SR_WORDS;
		return;
	}
	/* a number at its end */
	k = a->s->n;
	while (k > 0 && a->s->s[k - 1] >= '0' && a->s->s[k - 1] <= '9')
		k--;
	if (k == a->s->n || a->s->n - k > 9 || k >= (int)sizeof(q->head))
		return;
	q->from = atof(a->s->s + k);
	q->step = 1;
	q->digits = a->s->s[k] == '0' ? a->s->n - k : 0;
	memcpy(q->head, a->s->s, k);
	for (i = 1; i < n; i++) {
		b = cell_at(s, r + i * dr, c + i * dc);
		if (!b || b->type != C_STR || strncmp(b->s->s, q->head, k) ||
		    strspn(b->s->s + k, "0123456789") != strlen(b->s->s + k) || b->s->n == k)
			return;
		if (i == 1)
			q->step = atof(b->s->s + k) - q->from;
		else if (atof(b->s->s + k) != q->from + i * q->step)
			return;
	}
	q->how = SR_COUNT;
}

static void next_of(const struct series *q, struct sheet *s, int i, int r, int c)
{
	struct cell n;
	char t[240];
	double v = q->from + i * q->step;

	memset(&n, 0, sizeof(n));
	n.style = style_at(s, r, c);
	switch (q->how) {
	case SR_ADD:
		n.type = C_NUM;
		/* 0.1 + 0.2 is to be 0.3 */
		if (fabs(v) < 1e9 && fabs(v) > 1e-6)
			v = round_to(v, 12);
		n.v = v;
		break;
	case SR_MONTHS: {
		int y, m, d, k = i * (int)q->step;

		date_of(q->from, &y, &m, &d);
		m += k - 1;
		y += m >= 0 ? m / 12 : -((11 - m) / 12);
		m = (m % 12 + 12) % 12 + 1;
		n.type = C_NUM;
		for (d = q->day; d > 28; d--) {	/* the 31st of February */
			int y1, m1, d1;

			date_of(date_make(y, m, d), &y1, &m1, &d1);
			if (m1 == m)
				break;
		}
		n.v = date_make(y, m, d);
		break;
	}
	case SR_WORDS: {
		int k = ((int)v % q->len + q->len) % q->len;

		n.type = C_STR;
		n.s = str_keep(str_new(words[q->list][k], -1));
		break;
	}
	default:
		if (v < 0)
			v = -v;
		snprintf(t, sizeof(t), "%s%0*d", q->head, q->digits, (int)v);
		n.type = C_STR;
		n.s = str_keep(str_new(t, -1));
	}
	set_cell(s, r, c, &n);
}

void fill_to(const struct area *from, const struct area *to)
{
	struct sheet *s = SH;
	struct area a = *from;
	int down = to->r0 != a.r0 || to->r1 != a.r1, n = down ? a.r1 - a.r0 + 1 : a.c1 - a.c0 + 1;
	int k, i, k0 = down ? a.c0 : a.r0, k1 = down ? a.c1 : a.r1;
	int first = down ? to->r0 : to->c0, last = down ? to->r1 : to->c1, at = down ? a.r0 : a.c0;
	struct series q;

	if (whole_cols(&a) || whole_rows(&a) ||
	    too_many((double)(last - first + 1) * (k1 - k0 + 1)))
		return;
	step_begin("Fill");
	for (k = k0; k <= k1; k++) {
		find_series(&q, s, down ? at : k, down ? k : at, down, !down, n);
		for (i = first; i <= last; i++) {
			int j = ((i - at) % n + n) % n;

			if (i >= at && i < at + n)
				continue;
			copy_to(s, down ? at + j : k, down ? k : at + j, down ? i : k, down ? k : i);
			if (q.how != SR_COPY)
				next_of(&q, s, i - at, down ? i : k, down ? k : i);
		}
	}
	fit_rows(s, to->r0, to->r1);
	step_end();
	changed();
}

/* ---------- a sum ---------- */

static int is_number(struct sheet *s, int row, int col)
{
	const struct cell *c = row < 0 || col < 0 ? NULL : cell_at(s, row, col);
	double v;
	struct str *t;
	int e;

	return c && value_of(c, &v, &t, &e) == C_NUM;
}

void do_sum(void)
{
	struct sheet *s = SH;
	struct area a;
	char t[60], p[20], q[20];
	int r, c, r0, c0;

	if (editing) {
		edit_insert("SUM()");
		return;
	}
	used(&a);
	if (!one_cell() && a.r1 + 1 < MAXROW && !whole_cols(&a)) {
		/* below each column, or in its last row if that is empty */
		for (c = a.c0, r = a.r1 + 1; c <= a.c1; c++)
			if (filled(s, a.r1, c))
				break;
		if (c > a.c1 && a.r1 > a.r0)
			r = a.r1--;
		step_begin("Sum");
		for (c = a.c0; c <= a.c1; c++) {
			for (r0 = a.r0; r0 <= a.r1 && !is_number(s, r0, c); r0++)
				;
			if (r0 > a.r1)
				continue;
			ref_name(p, a.r0, c, 0);
			ref_name(q, a.r1, c, 0);
			snprintf(t, sizeof(t), "=SUM(%s:%s)", p, q);
			set_text(s, r, c, t);
		}
		step_end();
		changed();
		select_area(&(struct area){ a.r0, a.c0, r, a.c1 });
		return;
	}
	/* the numbers above it, or else the ones at its left */
	r = r0 = s->row;
	c = c0 = s->col0;
	while (r0 > 0 && is_number(s, r0 - 1, c))
		r0--;
	if (r0 == r)
		while (c0 > 0 && is_number(s, r, c0 - 1))
			c0--;
	if (r0 == r && c0 == c) {
		edit_start("=SUM()", 1);
		edit_key(UI_KEY_LEFT, UI_CTRL);
		edit_key(UI_KEY_END, 0);
		edit_key(UI_KEY_BACKSPACE, 0);
		return;
	}
	ref_name(p, r0, c0, 0);
	ref_name(q, r0 < r ? r - 1 : r, r0 < r ? c : c - 1, 0);
	snprintf(t, sizeof(t), "=SUM(%s:%s)", p, q);
	edit_start(t, 1);
}

/* what is selected, in a few words */
void sum_up(char *o, int size)
{
	struct area a, b;
	struct sheet *s = SH;
	int i, k, n = 0, any = 0;
	double sum = 0;
	char t[40], u[40];

	o[0] = 0;
	if (one_cell()) {
		if (!show_line(-1))
			ref_name(o, s->row, s->col0, 0);
		return;
	}
	selection(&a);
	used(&b);
	for (i = b.c0; i <= b.c1 && i < s->ncol; i++)
		for (k = col_first(&s->col[i], b.r0); k < s->col[i].n &&
		     s->col[i].c[k].row <= b.r1; k++) {
			double v;
			struct str *q;
			int e, type = value_of(&s->col[i].c[k], &v, &q, &e);

			any += type != C_NONE;
			if (type == C_NUM) {
				sum += v;
				n++;
			}
		}
	if (n > 1) {
		num_text(sum, 9, t);
		num_text(sum / n, 6, u);
		snprintf(o, size, "Sum %s  Avg %s", t, u);
	} else if (whole_cols(&a) || whole_rows(&a)) {
		snprintf(o, size, "%d filled", any);
	} else {
		snprintf(o, size, "%d x %d cells", a.r1 - a.r0 + 1, a.c1 - a.c0 + 1);
	}
}

/* ---------- the block of cells around one ---------- */

/* the last of the full cells that follow one another from here on, or row - 1 */
static int run_down(const struct sheet *s, int row, int col)
{
	const struct col *q;
	int k;

	if (col < 0 || col >= s->ncol)
		return row - 1;
	q = &s->col[col];
	for (k = col_first(q, row); k < q->n && q->c[k].row == row && q->c[k].type != C_NONE; k++)
		row++;
	return row - 1;
}

static int run_up(const struct sheet *s, int row, int col)
{
	const struct col *q;
	int k;

	if (row < 0 || col < 0 || col >= s->ncol)
		return row + 1;
	q = &s->col[col];
	for (k = col_first(q, row + 1) - 1; k >= 0 && q->c[k].row == row &&
	     q->c[k].type != C_NONE; k--)
		row--;
	return row + 1;
}

static int any_in(const struct sheet *s, int col, int r0, int r1)
{
	const struct col *q;
	int k;

	if (col < 0 || col >= s->ncol)
		return 0;
	q = &s->col[col];
	for (k = col_first(q, r0 < 0 ? 0 : r0); k < q->n && q->c[k].row <= r1; k++)
		if (q->c[k].type != C_NONE)
			return 1;
	return 0;
}

int block(struct area *a)
{
	struct sheet *s = SH;
	int c, more = 1;

	if (!one_cell()) {
		used(a);
		return 1;
	}
	*a = (struct area){ s->row, s->col0, s->row, s->col0 };
	if (!filled(s, s->row, s->col0)) {	/* the cells beside it, then */
		static const signed char way[4][2] = { { 1, 0 }, { 0, -1 }, { -1, 0 }, { 0, 1 } };

		for (c = 0; c < 4; c++) {
			int r = s->row + way[c][0], k = s->col0 + way[c][1];

			if (r >= 0 && k >= 0 && r < MAXROW && k < MAXCOL && filled(s, r, k)) {
				*a = (struct area){ r, k, r, k };
				break;
			}
		}
	}
	while (more) {
		more = 0;
		for (c = a->c0 - 1; c <= a->c1 + 1; c++) {
			int r = run_down(s, a->r1 + 1, c);

			if (r > a->r1) {
				a->r1 = r;
				more = 1;
			}
			r = run_up(s, a->r0 - 1, c);
			if (r < a->r0) {
				a->r0 = r;
				more = 1;
			}
		}
		while (any_in(s, a->c1 + 1, a->r0 - 1, a->r1 + 1)) {
			a->c1++;
			more = 1;
		}
		while (any_in(s, a->c0 - 1, a->r0 - 1, a->r1 + 1)) {
			a->c0--;
			more = 1;
		}
	}
	/* an empty cell beside it was where it began */
	while (a->r0 < a->r1) {
		for (c = a->c0; c <= a->c1 && !filled(s, a->r0, c); c++)
			;
		if (c <= a->c1)
			break;
		a->r0++;
	}
	return a->r0 < a->r1 || a->c0 < a->c1 || filled(s, a->r0, a->c0);
}

/* is its first row one of names? */
int has_head(const struct area *a)
{
	int c, names1 = 0, other = 0;

	if (a->r0 == a->r1)
		return 0;
	for (c = a->c0; c <= a->c1; c++) {
		const struct cell *p = cell_at(SH, a->r0, c), *q = cell_at(SH, a->r0 + 1, c);

		if (!p || p->type == C_NONE)
			continue;
		if (p->type != C_STR)
			return 0;
		names1++;
		other += (q && q->type != C_STR && q->type != C_NONE) || (p->style != (q ? q->style : 0));
	}
	return names1 && other;
}

/* ---------- sorting ---------- */

static struct {
	struct sheet *s;
	const struct sort_key *k;
	int n, by_cols, big;
} so;

static int by_keys(const void *x, const void *y)
{
	int a = *(const int *)x, b = *(const int *)y, i, d;

	for (i = 0; i < so.n; i++) {
		int at = so.k[i].at, ta, tb, err;
		struct item p, q;
		const struct cell *c;

		c = so.by_cols ? cell_at(so.s, at, a) : cell_at(so.s, a, at);
		ta = c ? value_of(c, &p.v, &p.s, &err) : C_NONE;
		p.t = ta == C_NUM ? V_NUM : ta == C_STR ? V_STR : ta == C_BOOL ? V_BOOL : V_ERR;
		if (ta == C_ERR)
			p.err = err;
		c = so.by_cols ? cell_at(so.s, at, b) : cell_at(so.s, b, at);
		tb = c ? value_of(c, &q.v, &q.s, &err) : C_NONE;
		q.t = tb == C_NUM ? V_NUM : tb == C_STR ? V_STR : tb == C_BOOL ? V_BOOL : V_ERR;
		if (tb == C_ERR)
			q.err = err;
		if (ta == C_NONE || tb == C_NONE) {	/* empty ones are always last */
			if (ta != tb)
				return ta == C_NONE ? 1 : -1;
			continue;
		}
		if (ta == C_ERR || tb == C_ERR) {
			if (ta != tb)
				return ta == C_ERR ? 1 : -1;
			continue;
		}
		d = so.big && ta == C_STR && tb == C_STR ? strcmp(p.s->s, q.s->s) : item_cmp(&p, &q);
		if (d)
			return so.k[i].down ? -d : d;
	}
	return a - b;
}

void sort_area(const struct area *a, const struct sort_key *k, int n, int by_cols, int big)
{
	struct sheet *s = SH;
	int i, j, m = by_cols ? a->c1 - a->c0 + 1 : a->r1 - a->r0 + 1, first = by_cols ? a->c0 : a->r0;
	int *order = xalloc((m + 1) * sizeof(int)), cap = 0, nc = 0;
	struct { int row, col; struct cell c; } *put = NULL;

	for (i = 0; i < s->nmerge; i++)
		if (s->merge[i].r0 <= a->r1 && s->merge[i].r1 >= a->r0 &&
		    s->merge[i].c0 <= a->c1 && s->merge[i].c1 >= a->c0) {
			free(order);
			ui_message(win, "Sort", "There are merged cells here. Split them first.");
			return;
		}
	if (m > 500)
		hold_on("Sorting...");
	for (i = 0; i < m; i++)
		order[i] = first + i;
	so.s = s;
	so.k = k;
	so.n = n;
	so.by_cols = by_cols;
	so.big = big;
	qsort(order, m, sizeof(int), by_keys);
	step_begin("Sort");
	for (i = 0; i < m; i++) {		/* the ones that go elsewhere */
		if (order[i] == first + i)
			continue;
		for (j = by_cols ? a->r0 : a->c0; j <= (by_cols ? a->r1 : a->c1); j++) {
			int r0 = by_cols ? j : order[i], c0 = by_cols ? order[i] : j;
			int r = by_cols ? j : first + i, c = by_cols ? first + i : j;
			const struct cell *q = cell_at(s, r0, c0);

			if (!q && !cell_at(s, r, c))
				continue;
			GROW(put, nc, cap);
			memset(&put[nc], 0, sizeof(*put));
			put[nc].row = r;
			put[nc].col = c;
			if (q)
				cell_copy(&put[nc].c, q, s, r, c);
			nc++;
		}
	}
	for (i = 0; i < nc; i++)
		set_cell(s, put[i].row, put[i].col, &put[i].c);
	free(put);
	free(order);
	if (!by_cols)
		fit_rows(s, a->r0, a->r1);
	step_end();
	if (is_saying())
		unsay();
	changed();
}

void do_sort(int down)
{
	struct area a;
	struct sort_key k = { SH->col0, down };

	if (!edit_done())
		return;
	if (!block(&a) || a.r0 == a.r1) {
		say("Nothing to sort");
		return;
	}
	if (has_head(&a))
		a.r0++;
	sort_area(&a, &k, 1, 0, 0);
}

/* ---------- the filter; rows that stay in sight ---------- */

void filter_apply(struct sheet *s)
{
	int r, i, last = s->filt.r1, n = 0;
	char t[600];

	if (s->filt.r0 < 0)
		return;
	for (r = s->filt.r0 + 1; r <= last; r++) {
		struct rowat *q = row_at(s, r);
		int hide = 0, was = q ? q->hidden : 0;

		for (i = 0; i < s->ncrit && !hide; i++) {
			if (!s->crit[i].is)
				continue;
			t[0] = 0;
			cell_text(s, r, s->crit[i].col, t, sizeof(t));
			hide = strcmp(t, s->crit[i].is) != 0;
		}
		n += !hide;
		if (((was & 2) != 0) != hide)
			set_row(s, r, q ? q->high : s->high, (was & 1) | hide << 1, q ? q->set : 0,
				q ? q->style : 0);
	}
	if (s->ncrit) {
		snprintf(t, sizeof(t), "%d of %d rows", n, last - s->filt.r0);
		say(t);
	}
}

void do_filter(void)
{
	struct sheet *s = SH;
	struct area a;
	int i;

	if (!edit_done())
		return;
	if (s->filt.r0 >= 0) {
		step_begin("Filter");
		keep_sheet(s);
		for (i = 0; i < s->ncrit; i++)
			free(s->crit[i].is);
		s->ncrit = 0;
		filter_apply(s);
		s->filt = (struct area){ -1, 0, 0, 0 };
		step_end();
		changed();
		return;
	}
	if (!block(&a) || a.r0 == a.r1) {
		say("Nothing to filter");
		return;
	}
	step_begin("Filter");
	keep_sheet(s);
	s->filt = a;
	step_end();
	changed();
}

/* the first fr rows and fc columns stay in sight; -1: as many as now */
void do_freeze(int fr, int fc)
{
	struct sheet *s = SH;
	int i, h = 0, w = 0, off = 0;

	if (!edit_done() || s != SH)
		return;
	if (fr < 0)
		fr = s->fr, off = 1;
	if (fc < 0)
		fc = s->fc, off |= 2;
	if (fr == s->fr && fc == s->fc)
		return;
	for (i = 0; i < fr && h < 10000; i++)
		h += grid_px(row_high(s, i));
	for (i = 0; i < fc && w < 10000; i++)
		w += grid_px(col_width(s, i));
	if ((!(off & 1) && h > ui_height_of(grid) * 2 / 3) ||
	    (!(off & 2) && w > ui_width_of(grid) * 2 / 3)) {
		ui_message(win, "Freeze", "All rows from the first one on, or all columns, stay in "
			   "sight. These are so many that there would be no room left for the "
			   "rest. Choose fewer.");
		return;
	}
	step_begin(fr || fc ? "Freeze" : "Unfreeze");
	keep_sheet(s);
	/* who hadn't scrolled sees the start of the sheet again */
	if (s->top <= s->fr)
		s->top = fr;
	if (s->left <= s->fc)
		s->left = fc;
	s->fr = fr;
	s->fc = fc;
	step_end();
	changed();
	moved(0);
}

/* ---------- finding ---------- */

static u16 *pat;
static int npat;

static void pattern(const char *s, int big)
{
	int i;

	free(pat);
	pat = xalloc((strlen(s) + 1) * 2);
	npat = u16_of(s, strlen(s), pat);
	for (i = 0; i < npat && !big; i++)
		pat[i] = upper(pat[i]);
}

/* where it is in the letters, from i on; -1 */
static int found(const u16 *t, int n, int i, int big)
{
	int k;

	for (; npat && i + npat <= n; i++) {
		for (k = 0; k < npat && (big ? t[i + k] : upper(t[i + k])) == pat[k]; k++)
			;
		if (k == npat)
			return i;
	}
	return -1;
}

static int cell_has(struct sheet *s, int row, int col, int big, int formulas)
{
	static u16 t[4002];
	static char o[4002];
	const struct cell *c = cell_at(s, row, col);
	const char *p = o;
	int n;

	if (!c || c->type == C_NONE)
		return 0;
	if (c->type == C_STR && !xfs[c->style].fmt) {
		p = c->s->s;
		n = c->s->n;
	} else {
		n = cell_text(s, row, col, o, sizeof(o));
	}
	if (n > 4000)
		n = 4000;
	if (found(t, u16_of(p, n, t), 0, big) >= 0)
		return 1;
	if (formulas && c->type == C_FORM) {
		struct buf b = { 0, 0, 0 };

		cell_edit(s, row, col, &b);
		n = found(t, u16_of(b.s, b.n > 4000 ? 4000 : b.n, t), 0, big) >= 0;
		buf_free(&b);
		return n;
	}
	return 0;
}

/*
 * The next cell that has something, row by row: only the cells there are, or
 * one far down would take the time of all the empty ones above it. at[] says
 * where it is in each column; the last cell was at row, col (row -1: none).
 */
static int next_filled(const struct sheet *s, int back, int *at, int *row, int *col)
{
	int i, d = back ? -1 : 1, best = -1;

	if (*row >= 0)				/* more in this row? */
		for (i = *col + d; i >= 0 && i < s->ncol; i += d)
			if (at[i] >= 0 && at[i] < s->col[i].n && s->col[i].c[at[i]].row == *row)
				goto here;
	for (i = 0; i < s->ncol; i++)
		if (at[i] >= 0 && at[i] < s->col[i].n) {
			int r = s->col[i].c[at[i]].row;

			if (best < 0 || (back ? r > best : r < best))
				best = r;
		}
	if (best < 0)
		return 0;
	for (i = back ? s->ncol - 1 : 0; at[i] < 0 || at[i] >= s->col[i].n ||
	     s->col[i].c[at[i]].row != best; i += d)
		;
	*row = best;
here:
	*col = i;
	at[i] += d;
	return 1;
}

int find_next(const char *s, int back, int big, int formulas)
{
	struct sheet *sh = SH;
	int r = -1, c = -1, i, round, *at;

	if (!s[0] || !edit_done())
		return 0;
	pattern(s, big);
	at = xalloc((sh->ncol + 1) * sizeof(*at));
	for (i = 0; i < sh->ncol; i++)		/* the first one after this cell */
		at[i] = back ? col_first(&sh->col[i], sh->row + (i < sh->col0)) - 1 :
			col_first(&sh->col[i], sh->row + (i <= sh->col0));
	for (round = 0; round < 2; round++) {	/* and then from the start */
		while (next_filled(sh, back, at, &r, &c)) {
			if (cell_has(sh, r, c, big, formulas)) {
				free(at);
				go(r, c);
				return 1;
			}
			if (round && r == sh->row && c == sh->col0)
				break;
		}
		for (i = 0; i < sh->ncol; i++)
			at[i] = back ? sh->col[i].n - 1 : 0;
		r = -1;
	}
	free(at);
	say("Not found");
	return 0;
}

/* in one cell: how many */
static int replace_in(struct sheet *s, int row, int col, const u16 *with, int nw, int big)
{
	struct buf b = { 0, 0, 0 };
	u16 *t, *o;
	int n, i = 0, k, m = 0, done = 0, form;
	char *q;

	cell_edit(s, row, col, &b);
	t = xalloc((b.n + 1) * 2);
	n = u16_of(b.s, b.n, t);
	o = xalloc((n + 1 + (npat ? n / npat + 1 : 0) * (size_t)nw) * 2);
	form = b.s[0] == '=';
	if (b.s[0] == '{')
		n = 0;				/* one for a whole table */
	while ((k = found(t, n, i, big)) >= 0) {
		memcpy(o + m, t + i, (k - i) * 2);
		m += k - i;
		memcpy(o + m, with, nw * 2);
		m += nw;
		i = k + npat;
		done++;
	}
	memcpy(o + m, t + i, (n - i) * 2);
	m += n - i;
	if (done) {
		int bad;
		struct code *c = NULL;

		q = xalloc(3 * m + 1);
		q[u8_of(o, m, q)] = 0;
		if (form && q[0] == '=')
			c = code_read(q + 1, -1, P_USER, s->id, row, col, &bad);
		if (form && !c)
			done = 0;		/* it would be no formula any more */
		else
			set_text(s, row, col, q);
		if (c)
			code_put(c);
		free(q);
	}
	free(o);
	free(t);
	buf_free(&b);
	return done;
}

int replace_one(const char *s, const char *with, int big)
{
	u16 *w;
	int n;

	if (!s[0] || !edit_done())
		return 0;
	pattern(s, big);
	w = xalloc((strlen(with) + 1) * 2);
	n = u16_of(with, strlen(with), w);
	step_begin("Replace");
	n = replace_in(SH, SH->row, SH->col0, w, n, big);
	step_end();
	free(w);
	if (n)
		changed();
	find_next(s, 0, big, 1);
	return n;
}

int replace_all(const char *s, const char *with, int big)
{
	u16 *w;
	int n = 0, nw, i, k;
	struct sheet *sh = SH;
	struct area a = { 0, 0, MAXROW - 1, MAXCOL - 1 };

	if (!s[0] || !edit_done())
		return 0;
	if (!one_cell())
		selection(&a);
	pattern(s, big);
	w = xalloc((strlen(with) + 1) * 2);
	nw = u16_of(with, strlen(with), w);
	step_begin("Replace All");
	for (i = a.c0; i <= a.c1 && i < sh->ncol; i++)
		for (k = col_first(&sh->col[i], a.r0); k < sh->col[i].n &&
		     sh->col[i].c[k].row <= a.r1; k++)
			if (sh->col[i].c[k].type != C_NONE)
				n += replace_in(sh, sh->col[i].c[k].row, i, w, nw, big);
	step_end();
	free(w);
	changed();
	return n;
}

/* the sheet in sight once more */
void sheet_double(void)
{
	struct sheet *s = SH, *t;
	char name[80];
	struct chart *c;
	int i, k;

	for (i = 2; ; i++) {
		snprintf(name, sizeof(name), "%.*s %d",
			 (int)(strlen(s->name) > 60 ? 0 : strlen(s->name)), s->name, i);
		if (sheet_find(name, strlen(name)) < 0)
			break;
	}
	if (!name_ok(name))
		snprintf(name, sizeof(name), "Copy %d", nids + 1);
	step_begin("Copy Sheet");
	t = add_sheet(name, now + 1);
	t->width = s->width;
	t->high = s->high;
	for (i = 0; i < s->ncol; i++) {
		set_col(t, i, s->col[i].width, s->col[i].hidden, s->col[i].style);
		for (k = 0; k < s->col[i].n; k++) {
			struct cell n;

			cell_copy(&n, &s->col[i].c[k], t, s->col[i].c[k].row, i);
			set_cell(t, n.row, i, &n);
		}
	}
	for (i = 0; i < s->nrat; i++)
		set_row(t, s->rat[i].row, s->rat[i].high, s->rat[i].hidden & 1, s->rat[i].set,
			s->rat[i].style);
	for (i = 0; i < s->nmerge; i++)
		set_merge(t, &s->merge[i], 1);
	t->fr = s->fr;
	t->fc = s->fc;
	t->nogrid = s->nogrid;
	t->landscape = s->landscape;
	t->fit = s->fit;
	t->a4 = s->a4;
	t->print_grid = s->print_grid;
	t->print_heads = s->print_heads;
	t->print = s->print;
	t->zoom = s->zoom;
	for (c = s->charts; c; c = c->next) {
		struct chart *q = chart_new(t);
		int id = q->id;

		*q = *c;
		q->next = NULL;
		q->id = id;
		q->title = c->title ? xstrdup(c->title) : NULL;
		if (q->data_sheet == s->id)
			q->data_sheet = t->id;
	}
	step_end();
	go_sheet(sheet_index(t->id));
	changed();
}
