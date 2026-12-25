/*
 * wput.c - what the Word Processor's commands do to the document, besides
 * wedit.c's: styles, lists, pictures and other things that are put in,
 * tables.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "write.h"

/* ---------- looks ---------- */

/* there is one text here, so the commands mean the one at the caret */
int text_on(void)
{
	return 1;
}

void look_here(struct look *l)
{
	look_sel_here(l);
}

void par_here(struct par *p)
{
	int a, b;

	paras(&a, &b);
	*p = pars[ST.p[a]->par];
}

void set_look(int mask, const struct look *l)
{
	look_sel(mask, l);
}

void set_pars(int mask, const struct par *p)
{
	pars_sel(mask, p);
}

void do_plain(void)
{
	plain_sel();
}

struct look plain_look(int i)
{
	return styles[pars[ST.p[i]->par].style].l;
}

/* ---------- paragraphs ---------- */

void set_style(int s)
{
	int a, b;

	paras(&a, &b);
	edit_begin(E_OTHER, caret, mark);
	ed_style(a, b, s);
	edit_end(caret, mark);
	typing = -1;
	changed();
}

void set_list(int kind, int fmt, int start)
{
	int a, b, i, num = 0;

	paras(&a, &b);
	if (kind && !start) {			/* on with the list beside it */
		if (a && pars[ST.p[a - 1]->par].list == kind &&
		    pars[ST.p[a - 1]->par].fmt == fmt)
			num = pars[ST.p[a - 1]->par].num;
		else if (b + 1 < ST.n && pars[ST.p[b + 1]->par].list == kind &&
			 pars[ST.p[b + 1]->par].fmt == fmt)
			num = pars[ST.p[b + 1]->par].num;
		else if (pars[ST.p[a]->par].list == kind)
			num = pars[ST.p[a]->par].num;
	}
	if (kind && !num) {
		int st;

		for (st = 0; st < NSTORY; st++)
			for (i = 0; i < story[st].n; i++)
				if (pars[story[st].p[i]->par].num > num)
					num = pars[story[st].p[i]->par].num;
		num++;
	}
	edit_begin(E_OTHER, caret, mark);
	for (i = a; i <= b; i++) {
		struct par w = pars[ST.p[i]->par];

		if (!kind) {
			if (!w.list)
				continue;
			w.list = w.level = w.fmt = w.num = w.start = 0;
			w.left = w.first = 0;
		} else {
			if (!w.list) {
				w.level = 0;
				w.left = 360;
				w.first = -360;
			}
			w.list = kind;
			w.fmt = kind == N_BULLET && fmt < 3 ? (fmt + w.level) % 3 : fmt;
			w.num = num;
			w.start = i == a ? start : 0;
		}
		ed_par(i, i, P_LIST | P_LEVEL | P_LEFT | P_FIRST, &w);
	}
	edit_end(caret, mark);
	changed();
}

void list_level(int d)
{
	int a, b, i;

	paras(&a, &b);
	edit_begin(E_OTHER, caret, mark);
	for (i = a; i <= b; i++) {
		struct par w = pars[ST.p[i]->par];

		if (w.list) {
			if (w.level + d < 0 || w.level + d >= NLEVELS)
				continue;
			if (w.list == N_BULLET && w.fmt < 3)
				w.fmt = (w.fmt + d + 3) % 3;
			w.level += d;
			w.left += d * 360;
			w.start = 0;
		} else {
			w.left += d * 720;
		}
		if (w.left + (w.first < 0 ? w.first : 0) < 0)
			w.left = w.first < 0 ? -w.first : 0;
		if (w.left * TWIP > text_wide() - 2 * INCH)
			continue;
		ed_par(i, i, P_LIST | P_LEVEL | P_LEFT, &w);
	}
	edit_end(caret, mark);
	changed();
}

void style_update(void)
{
	int s = pars[ST.p[caret.p]->par].style, st, i, was = cur;
	struct style old = styles[s], *new = &styles[s];
	struct pos a, b;

	selected(&a, &b);
	new->l = looks[ST.p[a.p]->n ? look_at(ST.p[a.p], a.i < ST.p[a.p]->n ? a.i : a.i - 1) :
		       ST.p[a.p]->r[0].look];
	new->l.obj = new->l.link = 0;
	new->p = pars[ST.p[a.p]->par];
	new->p.brk = new->p.list = new->p.level = new->p.start = 0;
	if (pars[ST.p[a.p]->par].list) {
		new->p.left = old.p.left;
		new->p.first = old.p.first;
	}
	edit_begin(E_OTHER, caret, mark);
	for (st = 0; st < NSTORY; st++) {
		cur = st;
		for (i = 0; i < ST.n; i++) {
			struct para *p = ST.p[i];
			struct par w = pars[p->par];
			int k, all = 1;

			if (w.style != s)
				continue;
			for (k = 0; k < p->nr; k++) {
				struct look l = looks[p->r[k].look];
				int m = 0;

				if (l.font == old.l.font) m |= L_FONT;
				if (l.size == old.l.size) m |= L_SIZE;
				if (l.bold == old.l.bold) m |= L_BOLD;
				if (l.italic == old.l.italic) m |= L_ITALIC;
				if (l.under == old.l.under) m |= L_UNDER;
				if (l.strike == old.l.strike) m |= L_STRIKE;
				if (l.colour == old.l.colour) m |= L_COLOUR;
				if (l.back == old.l.back) m |= L_BACK;
				if (l.space == old.l.space) m |= L_SPACE;
				look_mix(&l, m, &new->l);
				if (look_id(&l) != p->r[k].look) {
					own(i)->r[k].look = look_id(&l);
					p = ST.p[i];
					all = 0;
				}
			}
			(void)all;
			k = P_ALIGN | P_RIGHT | P_BEFORE | P_AFTER | P_LINE | P_BACK | P_KEEP |
				P_RULE | P_TABS | P_TIGHT;
			if (!w.list)
				k |= P_LEFT | P_FIRST;
			ed_par(i, i, k, &new->p);
		}
	}
	cur = was;
	edit_end(caret, mark);
	doc_changed = 1;
	changed();
}

int style_new(const char *name)
{
	int s = style_find(name), was = pars[ST.p[caret.p]->par].style;

	if (s >= 0 || nstyles >= MAXSTYLES)
		return -1;
	s = style_id(name);
	styles[s].next = s;
	styles[s].head = styles[was].head;
	styles[s].l = styles[was].l;
	styles[s].p = styles[was].p;
	styles[s].p.style = s;
	{
		int a, b;
		struct par w = pars[ST.p[caret.p]->par];

		w.style = s;
		paras(&a, &b);
		edit_begin(E_OTHER, caret, mark);
		ed_par(a, b, P_STYLE, &w);
		edit_end(caret, mark);
	}
	style_update();
	return s;
}

/* ---------- things that are put in ---------- */

static void insert_one(int obj)
{
	struct look l;
	u16 s[1] = { OBJ };
	struct pos a, b;

	look_here(&l);
	l.obj = obj;
	l.link = 0;
	edit_begin(E_OTHER, caret, mark);
	if (selected(&a, &b))
		a = ed_delete(a, b);
	finish(ed_insert(a, s, 1, look_id(&l)));
}

int insert_picture(const char *path)
{
	size_t n;
	const uchar *d = map_file(path, &n);
	struct pict *p;
	int w, h, room, high = text_high() / TWIP * 9 / 10;
	struct para *q = ST.p[caret.p];

	if (!d)
		return 0;
	p = pict_new(d, n);
	unmap_file(d, n);
	if (!p || !p->w)
		return 0;
	/* 96 pixels are an inch, but it has to fit */
	room = (q->colw ? q->colw : text_wide()) / TWIP;
	w = p->w * 15;
	h = p->h * 15;
	if (w > room) {
		h = (long long)h * room / w;
		w = room;
	}
	if (h > high) {
		w = (long long)w * high / h;
		h = high;
	}
	insert_one(obj_new(O_PICT, p, w < 15 ? 15 : w, h < 15 ? 15 : h, NULL));
	return 1;
}

void insert_obj(int kind)
{
	insert_one(obj_new(kind, NULL, 0, 0, NULL));
}

void insert_break(void)
{
	struct pos a, b;
	struct par w;

	if (cur != BODY || ST.p[caret.p]->tbl)
		return;
	edit_begin(E_OTHER, caret, mark);
	if (selected(&a, &b))
		a = ed_delete(a, b);
	if (a.i)
		a = ed_split(a);
	else if (!ST.p[a.p]->n && a.p == ST.n - 1)
		a = ed_split(a);
	w = pars[ST.p[a.p]->par];
	w.brk = 1;
	ed_par(a.p, a.p, P_BREAK, &w);
	finish(a);
}

/* ---------- tables ---------- */

int table_here(void)
{
	return cur == BODY ? ST.p[caret.p]->tbl : 0;
}

void table_do(int what)
{
	int id = table_here(), r, c, a, b;
	struct table *t;
	struct pos to = caret;

	if (!id)
		return;
	r = ST.p[caret.p]->row;
	c = ST.p[caret.p]->col;
	t = tables[id];
	edit_begin(E_OTHER, caret, mark);
	switch (what) {
	case T_ABOVE:
		ed_table_row(id, r, 1);
		break;
	case T_BELOW:
		r += CELL(t, r, c).rs;
		ed_table_row(id, r, 1);
		break;
	case T_LEFT:
		ed_table_col(id, c, 1);
		break;
	case T_RIGHT:
		c += CELL(t, r, c).cs;
		ed_table_col(id, c, 1);
		break;
	case T_NOROW:
		if (t->rows == 1)
			what = T_NOTABLE;
		else
			ed_table_row(id, r, 0);
		break;
	case T_NOCOL:
		if (t->cols == 1)
			what = T_NOTABLE;
		else
			ed_table_col(id, c, 0);
		break;
	case T_LINES:
		t = own_table(id);
		t->border = !t->border;
		break;
	}
	if (what == T_NOTABLE) {
		cell_paras(id, -1, -1, &a, &b);
		ed_table_delete(id);
		to = POS(a, 0);
	} else if (what != T_LINES) {
		t = tables[id];
		if (r >= t->rows)
			r = t->rows - 1;
		if (c >= t->cols)
			c = t->cols - 1;
		while (c > 0 && !cell_paras(id, r, c, &a, &b))
			c--;
		if (cell_paras(id, r, c, &a, &b) || cell_paras(id, -1, -1, &a, &b))
			to = POS(a, 0);
	}
	finish(to);
}

/* Tab and Shift+Tab: the next cell; behind the last one comes a new row */
void cell_next(int d)
{
	int id = table_here(), i = caret.p, a, b;
	struct para *p = ST.p[i];

	while (i >= 0 && i < ST.n && ST.p[i]->tbl == id && ST.p[i]->row == p->row &&
	       ST.p[i]->col == p->col)
		i += d;
	if (i < 0 || (ST.p[i]->tbl != id && d < 0))
		return;
	if (ST.p[i]->tbl != id) {
		int r = tables[id]->rows;

		edit_begin(E_OTHER, caret, mark);
		ed_table_row(id, r, 1);
		cell_paras(id, r, -1, &a, &b);
		finish(POS(a, 0));
		return;
	}
	cell_paras(id, ST.p[i]->row, ST.p[i]->col, &a, &b);
	mark = POS(a, 0);			/* what is in it is selected */
	caret = POS(b, ST.p[b]->n);
	caret_end = 0;
	typing = -1;
	moved(1);
}

/* ---------- finding ---------- */

int find_next(const char *what, int back, int big)
{
	u16 *s = xalloc((strlen(what) + 1) * sizeof(*s));
	int n = u16_of(what, strlen(what), s), i, k = -1, tried, from;
	struct pos a, b;

	if (!n) {
		free(s);
		return 0;
	}
	selected(&a, &b);
	i = back ? a.p : b.p;
	from = back ? a.i - 1 : b.i;
	for (tried = 0; tried <= ST.n; tried++) {
		if (back && from > ST.p[i]->n - n)
			from = ST.p[i]->n - n;
		k = para_find(ST.p[i], s, n, from, back, big);
		if (k >= 0)
			break;
		i = (i + (back ? ST.n - 1 : 1)) % ST.n;
		from = back ? 1 << 30 : 0;
	}
	free(s);
	if (k < 0) {
		say("Not found");
		return 0;
	}
	mark = POS(i, k);
	caret = POS(i, k + n);
	caret_end = 0;
	typing = -1;
	moved(1);
	return 1;
}

int replace_all(const char *what, const char *with, int big)
{
	int n = strlen(what), m = strlen(with), i, k, count = 0;
	u16 *s = xalloc((n + 1) * sizeof(*s)), *t = xalloc((m + 1) * sizeof(*t));
	struct pos to = caret;

	n = u16_of(what, n, s);
	m = u16_of(with, m, t);
	if (n) {
		edit_begin(E_OTHER, caret, mark);
		for (i = 0; i < ST.n; i++)
			for (k = 0; (k = para_find(ST.p[i], s, n, k, 0, big)) >= 0; k += m) {
				struct para *p = own(i);
				int look = look_at(p, k);

				para_insert(p, k + n, t, m, look);
				para_delete(p, k, n);
				to = POS(i, k + m);
				count++;
			}
		finish(to);
	}
	free(s);
	free(t);
	return count;
}
