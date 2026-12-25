/*
 * edits.c - random changes to a Word Processor document, without a window:
 *
 *	edits SEED STEPS [FILE]
 *
 * After every change the document must hold together, and laying out what
 * changed must give the same lines as laying out everything. Undo and Redo
 * must give back the document exactly as it was at that step. Typing and
 * deleting are compared with the same done on a plain string.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "doc.c"		/* to see the list of steps */

static unsigned long long state;
static const char *what = "start";
static int step_no;

static int rnd(int n)
{
	state = state * 6364136223846793005ULL + 1442695040888963407ULL;
	return (int)((state >> 33) % (unsigned)n);
}

static void bad(const char *why)
{
	printf("step %d (%s): %s\n", step_no, what, why);
	exit(1);
}

/* ---- the document as text: two that are the same give the same ---- */

static void put(struct buf *b, const char *f, ...) __attribute__((format(printf, 2, 3)));
static void put(struct buf *b, const char *f, ...)
{
	char t[400];
	va_list ap;

	va_start(ap, f);
	vsnprintf(t, sizeof(t), f, ap);
	va_end(ap);
	buf_add(b, t, strlen(t));
}

static char *whole(void)
{
	struct buf b = { 0 };
	int st, i, k;

	for (st = 0; st < NSTORY; st++)
		for (i = 0; i < story[st].n; i++) {
			const struct para *p = story[st].p[i];

			put(&b, "%d.%d par%d t%d.%d.%d:", st, i, p->par, p->tbl, p->row, p->col);
			for (k = 0; k < p->nr; k++)
				put(&b, " %d*%d", p->r[k].n, p->r[k].look);
			put(&b, " ");
			for (k = 0; k < p->n; k++)
				put(&b, "%x,", p->s[k]);
			put(&b, "\n");
		}
	for (i = 1; i < ntables; i++) {
		const struct table *t = tables[i];
		int used = 0;

		for (k = 0; k < story[BODY].n; k++)
			used |= story[BODY].p[k]->tbl == i;
		if (!t || !used)
			continue;
		put(&b, "table %d %dx%d %d %d %d", i, t->rows, t->cols, t->border, t->align, t->left);
		for (k = 0; k < t->cols; k++)
			put(&b, " w%d", t->width[k]);
		for (k = 0; k < t->rows; k++)
			put(&b, " h%d", t->least[k]);
		for (k = 0; k < t->rows * t->cols; k++)
			put(&b, " %d.%d.%d", t->cell[k].cs, t->cell[k].rs, t->cell[k].back);
		put(&b, "\n");
	}
	put(&b, "page %d %d %d\n", page.w, page.left, page.top);
	return b.s;
}

/* where everything stands */
static char *places(void)
{
	struct buf b = { 0 };
	int i, k;

	put(&b, "%d pages\n", npages);
	for (i = 0; i < story[BODY].n; i++) {
		const struct para *p = story[BODY].p[i];

		put(&b, "%d c%d %d+%d:", i, p->count, p->colx, p->colw);
		for (k = 0; k < p->nl; k++)
			put(&b, " %d@%d,%d h%d/%d x%d w%d g%d", p->l[k].from, p->l[k].page,
			    p->l[k].y, p->l[k].h, p->l[k].up, p->l[k].x, p->l[k].w,
			    p->l[k].gaps);
		put(&b, "\n");
	}
	for (i = 1; i < ntables; i++) {
		int used = 0;

		for (k = 0; k < story[BODY].n; k++)
			used |= story[BODY].p[k]->tbl == i;
		if (used)
			for (k = 0; k < tables[i]->rows; k++)
				put(&b, "t%d r%d: %d %d %d %d\n", i, k, tables[i]->page[k],
				    tables[i]->y[k], tables[i]->h[k], tables[i]->endpage[k]);
	}
	return b.s;
}

static void differ(const char *a, const char *b, const char *why)
{
	int line = 1;
	const char *la = a, *lb = b;

	if (!strcmp(a, b))
		return;
	while (*a && *a == *b) {
		if (*a == '\n') {
			line++;
			la = a + 1;
			lb = b + 1;
		}
		a++;
		b++;
	}
	printf("line %d\n< %.*s\n> %.*s\n", line, (int)strcspn(la, "\n"), la,
	       (int)strcspn(lb, "\n"), lb);
	bad(why);
}

/* ---- does it hold together? ---- */

static void check(void)
{
	int st, i, k, r, c;

	for (st = 0; st < NSTORY; st++)
		for (i = 0; i < story[st].n; i++) {
			const struct para *p = story[st].p[i];
			int sum = 0;

			if (p->refs < 1)
				bad("a paragraph without an owner");
			if (!p->nr)
				bad("no run");
			for (k = 0; k < p->nr; k++) {
				sum += p->r[k].n;
				if (!p->r[k].n && p->nr > 1)
					bad("an empty run");
				if (k && p->r[k].look == p->r[k - 1].look)
					bad("two runs that are the same");
			}
			if (sum != p->n)
				bad("the runs don't fit the text");
		}
	if (!story[BODY].n)
		bad("nothing in it");
	for (i = 0; i < story[BODY].n; ) {
		int id = story[BODY].p[i]->tbl;
		struct table *t;

		if (!id) {
			i++;
			continue;
		}
		if (id >= ntables || !tables[id])
			bad("a table that isn't there");
		t = tables[id];
		for (r = 0; r < t->rows; r++)
			for (c = 0; c < t->cols; c++) {
				if (!CELL(t, r, c).cs)
					continue;
				if (r + CELL(t, r, c).rs > t->rows || c + CELL(t, r, c).cs > t->cols)
					bad("a cell sticks out");
				if (i >= story[BODY].n || story[BODY].p[i]->tbl != id ||
				    story[BODY].p[i]->row != r || story[BODY].p[i]->col != c)
					bad("a cell is empty or not in its place");
				while (i < story[BODY].n && story[BODY].p[i]->tbl == id &&
				       story[BODY].p[i]->row == r && story[BODY].p[i]->col == c)
					i++;
			}
		if (i < story[BODY].n && story[BODY].p[i]->tbl == id)
			bad("too many paragraphs in a table");
		if (i == story[BODY].n)
			bad("a table is the last thing");
	}
}

static void lay_check(void)
{
	char *a, *b;

	lay(NULL);
	a = places();
	lay_forget();
	lay(NULL);
	b = places();
	if (getenv("SHOW") && strcmp(a, b)) {
		char *w = whole();

		printf("%s\n%s\n%s\n", w, a, b);
		free(w);
	}
	differ(a, b, "laid out in part, it is not the same");
	free(a);
	free(b);
}

/* ---- the changes ---- */

static struct pos any(void)
{
	int p = rnd(ST.n);

	return POS(p, rnd(ST.p[p]->n + 1));
}

/* often near each other, as people do it */
static void two(struct pos *a, struct pos *b)
{
	*a = any();
	*b = rnd(4) ? POS(a->p + rnd(3), 0) : any();
	if (b->p >= ST.n)
		b->p = ST.n - 1;
	b->i = rnd(ST.p[b->p]->n + 1);
	if (pos_cmp(*a, *b) > 0) {
		struct pos t = *a;

		*a = *b;
		*b = t;
	}
}

static int some_text(u16 *s)
{
	static const char *const w[] = { "the ", "laptop ", "a ", "writes ", "letters ",
		"quickly, ", "\t", "\n", "over and over ", "\r", "Ünïcödé ", "supercalifragilistic" };
	int n = 0, k = 1 + rnd(12);

	while (k--) {
		const char *t = w[rnd(12)];

		n += u16_of(t, strlen(t), s + n);
	}
	return n;
}

static struct look any_look(int *mask)
{
	struct look l;

	memset(&l, 0, sizeof(l));
	l.font = rnd(nfonts);
	l.size = 12 + rnd(40);
	l.bold = rnd(2);
	l.italic = rnd(2);
	l.under = rnd(2);
	l.script = rnd(3);
	l.colour = rnd(2) ? NO_COLOUR : 0xFF0000;
	l.back = rnd(2) ? NO_COLOUR : 0xFFFF00;
	l.space = rnd(80) - 30;
	*mask = rnd(7) ? 1 << rnd(6) : L_SPACE;
	return l;
}

static int table_at(struct pos p)
{
	return cur == BODY ? ST.p[p.p]->tbl : 0;
}

static struct pos change(void)
{
	struct pos a, b;
	u16 s[400];
	int n, mask, look;
	struct look l;
	struct par w;

	a = any();
	switch (rnd(18)) {
	case 0: case 1: case 2: case 3: case 4: {
		char *before, *after, *t;
		size_t at;

		what = "insert";
		n = some_text(s);
		look = rnd(3) ? -1 : 0;
		before = text_of(POS(0, 0), a);
		at = strlen(before);
		free(before);
		before = text_of(POS(0, 0), POS(ST.n - 1, ST.p[ST.n - 1]->n));
		b = ed_insert(a, s, n, look);
		t = text_of(a, b);
		after = text_of(POS(0, 0), POS(ST.n - 1, ST.p[ST.n - 1]->n));
		if (strncmp(before, after, at) || strncmp(after + at, t, strlen(t)) ||
		    strcmp(before + at, after + at + strlen(t)))
			bad("the text isn't right");
		free(before);
		free(after);
		free(t);
		return b;
	}
	case 5: case 6: case 7: {
		char *t0, *t1, *t2;
		int plain = 1, i;

		what = "delete";
		two(&a, &b);
		for (i = a.p; i <= b.p; i++)
			plain &= same_cell(ST.p[a.p], ST.p[i]);
		t0 = text_of(POS(0, 0), a);
		t1 = text_of(b, POS(ST.n - 1, ST.p[ST.n - 1]->n));
		a = ed_delete(a, b);
		t2 = text_of(POS(0, 0), POS(ST.n - 1, ST.p[ST.n - 1]->n));
		if (plain && (strncmp(t2, t0, strlen(t0)) || strcmp(t2 + strlen(t0), t1)))
			bad("the text isn't right");
		free(t0);
		free(t1);
		free(t2);
		return a;
	}
	case 8:
		what = "split";
		return ed_split(a);
	case 9: case 10:
		what = "look";
		two(&a, &b);
		l = any_look(&mask);
		ed_look(a, b, mask, &l);
		return b;
	case 11: case 12:
		what = "paragraph";
		two(&a, &b);
		w = pars[0];
		w.align = rnd(4);
		w.list = rnd(3);
		w.level = rnd(3);
		w.fmt = rnd(3);
		w.brk = !rnd(6);
		w.keep = rnd(2);
		w.left = rnd(4) * 360;
		w.first = rnd(3) * 360 - 360;
		w.before = rnd(3) * 120;
		w.after = rnd(3) * 120;
		w.line = 100 + rnd(3) * 50;
		w.rule = rnd(2);
		ed_par(a.p, b.p, 1 << rnd(16), &w);
		return b;
	case 13:
		what = "style";
		two(&a, &b);
		ed_style(a.p, b.p, rnd(nstyles));
		return b;
	case 14: {
		struct para **p;

		what = "paste";
		two(&a, &b);
		if (b.p - a.p > 20)
			return a;
		n = copy_paras(a, b, &p);
		a = ed_paste(any(), p, n);
		while (n--)
			para_free(p[n]);
		free(p);
		return a;
	}
	case 15:
		what = "table";
		if (cur != BODY || table_at(a))
			return a;
		return ed_table(a, 1 + rnd(4), 1 + rnd(4), 9000);
	default: {
		int id = table_at(a), i;

		for (i = 0; !id && i < 30; i++) {
			a = any();
			id = table_at(a);
		}
		if (!id)
			return a;
		what = "a table's rows";
		switch (rnd(9)) {
		case 0: case 1:
			ed_table_row(id, rnd(tables[id]->rows + 1), 1);
			break;
		case 2:
			ed_table_row(id, rnd(tables[id]->rows), 0);
			break;
		case 3: case 4:
			what = "a table's columns";
			ed_table_col(id, rnd(tables[id]->cols + 1), 1);
			break;
		case 5:
			what = "a table's columns";
			ed_table_col(id, rnd(tables[id]->cols), 0);
			break;
		case 6:
			what = "no table";
			ed_table_delete(id);
			break;
		default: {
			struct table *t;

			what = "a table's look";
			t = own_table(id);
			t->border = rnd(2);
			t->width[rnd(t->cols)] = 500 + rnd(5000);
			t->least[rnd(t->rows)] = rnd(3) * 400;
			lay_forget();
		}
		}
		return POS(0, 0);
	}
	}
}

#define KEEP 5000

int main(int argc, char **argv)
{
	static char *then[KEEP];	/* the document at each step */
	int seed = argc > 1 ? atoi(argv[1]) : 1, steps = argc > 2 ? atoi(argv[2]) : 1000;
	int at = 0, n = 0, i, undone = 0;
	struct pos a = { 0, 0 }, m = { 0, 0 };

	state = seed * 7919ULL + 3;
	for (i = 0; i < 5; i++)
		rnd(2);
	if (argc > 3) {
		if (!odt_read(argv[3]) && !docx_read(argv[3])) {
			printf("can't read %s\n", argv[3]);
			return 1;
		}
	} else {
		doc_new();
		doc_ready();
	}
	doc_saved();
	check();
	lay_check();
	then[0] = whole();
	for (step_no = 1; step_no <= steps; step_no++) {
		if (rnd(5) == 0) {		/* some steps back and on again */
			int redo = rnd(3) == 0, k = 1 + rnd(6);

			what = redo ? "redo" : "undo";
			while (k--) {
				int could = can_undo(redo);

				if (could != edit_undo(redo, &a, &m))
					bad("could and couldn't");
				if (!could) {
					if (redo ? at != n : at && n - at < 40)
						bad("nothing to go back to");
					break;
				}
				at += redo ? 1 : -1;
				if (at < 0 || at > n)
					bad("too many steps");
				{
					char *w = whole();

					differ(then[at], w, "not what it was");
					free(w);
				}
				if (a.p >= ST.n || a.i > ST.p[a.p]->n || m.p >= ST.n ||
				    m.i > ST.p[m.p]->n)
					bad("the caret is nowhere");
				undone++;
			}
		} else {
			struct step *was = undos;

			edit_begin(E_OTHER, a, m);
			a = change();
			if (a.p >= ST.n || a.i > ST.p[a.p]->n)
				bad("the caret is nowhere");
			m = a;
			edit_end(a, m);
			for (i = at + 1; i <= n; i++)
				free(then[i]);
			if (undos != was) {
				if (++at == KEEP)
					break;
				then[at] = whole();
			}
			n = at;
		}
		check();
		if (ST.n > 400) {		/* small enough to be quick */
			edit_begin(E_OTHER, a, m);
			a = m = ed_delete(POS(20, 0), POS(ST.n - 1, 0));
			edit_end(a, m);
			for (i = at + 1; i <= n; i++)
				free(then[i]);
			n = ++at;
			then[at] = whole();
		}
		if (rnd(3) == 0)
			lay_check();
		else if (rnd(3))
			lay(NULL);
	}
	printf("seed %d: %d changes, %d taken back, %d paragraphs, %d pages: all right\n",
	       seed, steps, undone, ST.n, npages);
	return 0;
}
