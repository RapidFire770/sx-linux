/*
 * show.c - what is to be drawn on a page: the grounds of paragraphs and
 * cells, the lines of tables, and the lines of text, in that order. The
 * window and the PDF both ask it, so they can't come to differ.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include "doc.h"

int row_on(const struct table *t, int r, int pg, int *y0, int *y1)
{
	if (!t->page || pg < t->page[r] || pg > t->endpage[r])
		return 0;
	*y0 = pg == t->page[r] ? t->y[r] : 0;
	*y1 = pg < t->endpage[r] ? text_high() :
		t->endpage[r] > t->page[r] ? t->h[r] : t->y[r] + t->h[r];
	return 1;
}

static void show_table(const struct table *t, int pg, int y0, int y1,
		       const struct pencil *d)
{
	int left = table_x(t), r, c, k, pass, a, b;

	for (pass = 0; pass < 2; pass++) {	/* grounds, then lines */
		if (pass && !t->border)
			break;
		for (r = 0; r < t->rows; r++) {
			int x = left;

			if (t->page[r] > pg)
				break;
			for (c = 0; c < t->cols; x += t->width[c++] * TWIP) {
				const struct cell *q = &CELL(t, r, c);
				int w = 0;

				if (!q->cs || (!pass && q->back == NO_COLOUR))
					continue;
				if (q->rs == 1 && t->endpage[r] < pg)
					continue;
				for (k = c; k < c + q->cs && k < t->cols; k++)
					w += t->width[k] * TWIP;
				for (k = r; k < r + q->rs && k < t->rows; k++) {
					int first, last, e, g;

					if (!row_on(t, k, pg, &a, &b) || a > y1 || b < y0)
						continue;
					if (!pass) {
						d->box(x, a, w, b - a, q->back);
						continue;
					}
					first = k == r || !row_on(t, k - 1, pg, &e, &g);
					last = k + 1 == t->rows || !row_on(t, k + 1, pg, &e, &g);
					d->rule(x, a, x, b);
					if (c + q->cs >= t->cols)
						d->rule(x + w, a, x + w, b);
					if (first)
						d->rule(x, a, x + w, a);
					if (last)
						d->rule(x, b, x + w, b);
				}
			}
		}
	}
}

/* does all of paragraph i end before this place? */
static int before(struct story *s, int st, int i, int pg, int y)
{
	const struct para *p = s->p[i];
	const struct line *l;

	if (p->tbl && st == BODY) {
		const struct table *t = tables[p->tbl];
		int a, b, r = p->row + CELL(t, p->row, p->col).rs - 1;

		if (r >= t->rows)
			r = t->rows - 1;
		if (t->endpage[r] != pg)
			return t->endpage[r] < pg;
		return row_on(t, r, pg, &a, &b) && b < y;
	}
	l = &p->l[p->nl - 1];
	/* with what may stand under it: a line, its ground */
	return l->page < pg || (l->page == pg && l->y + l->h + space_below(s, i) < y);
}

/*
 * How far the letters of a line may reach past it, up and down: lines that are
 * closer than their letters are high. So a line may be in sight only by that.
 */
#define FAR	(100 * PT)		/* no line reaches farther */

static int reach(const struct para *p, const struct line *l)
{
	int sp = pars[p->par].line;

	return sp < 0 || sp < 100 ? l->h / 3 + 2 * PT : 0;
}

void show(int st, int pg, int y0, int y1, const struct pencil *d)
{
	struct story *s = &story[st];
	int a = 0, b = s->n, i, k, table = 0, pass, from;

	while (a < b) {
		int m = (a + b) / 2;

		if (before(s, st, m, pg, y0 - FAR))
			a = m + 1;
		else
			b = m;
	}
	/* a cell over several rows may stand before it */
	while (a > 0 && a < s->n && s->p[a]->tbl && s->p[a - 1]->tbl == s->p[a]->tbl)
		a--;
	from = a;
	for (pass = 0; pass < 2; pass++) {
		for (i = from; i < s->n; i++) {
			struct para *p = s->p[i];
			const struct par *w = &pars[p->par];
			int wide = p->colw - (w->right + (w->first < 0 ? w->left + w->first : w->left)) * TWIP;
			int x = p->colx + (w->first < 0 ? w->left + w->first : w->left) * TWIP;

			if (p->tbl && st == BODY) {
				const struct table *t = tables[p->tbl];

				if (t->page[p->row] > pg ||
				    (t->page[p->row] == pg && t->y[p->row] > y1 + FAR))
					break;
				if (!pass && p->tbl != table)
					show_table(t, pg, y0, y1, d);
				table = p->tbl;
			} else if (p->l[0].page > pg || (p->l[0].page == pg && p->l[0].y > y1 + FAR)) {
				break;
			}
			if (!pass && w->back != NO_COLOUR) {
				int top = -1, end = 0;

				for (k = 0; k < p->nl; k++)
					if (p->l[k].page == pg) {
						if (top < 0)
							top = p->l[k].y;
						end = p->l[k].y + p->l[k].h;
					}
				/* the space to the next one of this colour too */
				if (top >= 0 && i + 1 < s->n && same_cell(p, s->p[i + 1]) &&
				    pars[s->p[i + 1]->par].back == w->back &&
				    s->p[i + 1]->l[0].page == pg && p->l[p->nl - 1].page == pg)
					end = s->p[i + 1]->l[0].y;
				if (top >= 0 && end >= y0 && top <= y1)
					d->box(x, top, wide, end - top, w->back);
			}
			if (!pass)
				continue;
			for (k = 0; k < p->nl; k++) {
				struct line *l = &p->l[k];
				int o = reach(p, l);

				if (l->page == pg && l->y - o <= y1 && l->y + l->h + o >= y0)
					d->line(s, i, k, p->colx, l->y);
			}
			if (rule_under(s, i) && p->l[p->nl - 1].page == pg) {
				struct line *l = &p->l[p->nl - 1];
				int y = l->y + l->h + RULE_GAP / 2;

				d->rule(x, y, x + wide, y);
			}
		}
	}
}
