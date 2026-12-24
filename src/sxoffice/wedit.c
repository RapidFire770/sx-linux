/*
 * wedit.c - what the Word Processor's commands do to the document: typing
 * with its corrections, looks, lists, tables, finding, the clipboard.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "nano-X.h"
#include "write.h"

int typing = -1;

int selected(struct pos *a, struct pos *b)
{
	int c = pos_cmp(caret, mark);

	*a = c < 0 ? caret : mark;
	*b = c < 0 ? mark : caret;
	return c != 0;
}

void paras(int *a, int *b)
{
	struct pos p, q;

	selected(&p, &q);
	*a = p.p;
	*b = q.p > p.p && !q.i ? q.p - 1 : q.p;
}

void look_here(struct look *l)
{
	struct pos a, b;

	if (typing >= 0)
		*l = looks[typing];
	else if (selected(&a, &b) && a.i < ST.p[a.p]->n)
		*l = looks[look_at(ST.p[a.p], a.i)];
	else
		*l = looks[look_before(ST.p[a.p], a.i)];
}

void put_caret(struct pos p)
{
	caret = mark = p;
	caret_end = 0;
	typing = -1;
}

void finish(struct pos p)
{
	edit_end(p, p);
	put_caret(p);
	changed();
}

/* ---------- typing ---------- */

/* what is typed at p looks like this */
static int look_typed(struct pos p)
{
	struct look l;

	if (typing >= 0)
		return typing;
	l = looks[look_before(ST.p[p.p], p.i)];
	/* not on with an address behind it, and never a second picture */
	if (l.obj || (l.link && p.i == ST.p[p.p]->n)) {
		if (l.link) {
			l.under = 0;
			l.colour = NO_COLOUR;
		}
		l.obj = l.link = 0;
		return look_id(&l);
	}
	return -1;
}

void type(const u16 *s, int n, int kind)
{
	struct pos a, b;
	int had = selected(&a, &b), look, keep = typing;

	edit_begin(had ? E_OTHER : kind, caret, mark);
	if (had) {
		look = typing >= 0 ? typing : look_at(ST.p[a.p], a.i < ST.p[a.p]->n ? a.i : a.i - 1);
		if (looks[look].obj)
			look = -1;
		a = ed_delete(a, b);
	} else {
		look = look_typed(a);
	}
	a = ed_insert(a, s, n, look);
	finish(a);
	(void)keep;
}

/* change what stands before the caret, as a step of its own, so that Undo
 * brings back what was typed */
static void correct(int n, const u16 *s, int m)
{
	struct pos a = caret;
	int look = look_before(ST.p[a.p], a.i);

	edit_stop();
	edit_begin(E_OTHER, caret, mark);
	a.i -= n;
	a = ed_delete(a, caret);
	a = ed_insert(a, s, m, look);
	edit_end(a, a);
	caret = mark = a;
	edit_stop();
	changed();
}

/* "- ", "* ", "1. " and "a) " at the beginning start a list */
static int start_list(void)
{
	struct para *p = ST.p[caret.p];
	const struct par *w = &pars[p->par];
	int i = caret.i, kind = 0, fmt = 0, start = 0, k;

	if (w->list || i < 2 || i > 4 || p->s[i - 1] != ' ' || styles[w->style].head)
		return 0;
	if (i == 2 && (p->s[0] == '-' || p->s[0] == '*')) {
		kind = N_BULLET;
		fmt = p->s[0] == '-' ? 3 : 0;
	} else if (i > 2 && (p->s[i - 2] == '.' || p->s[i - 2] == ')')) {
		int paren = p->s[i - 2] == ')';

		for (k = 0; k < i - 2 && p->s[k] >= '0' && p->s[k] <= '9'; k++)
			start = start * 10 + p->s[k] - '0';
		if (k == i - 2) {
			kind = N_NUMBER;
			fmt = paren;
		} else if (i == 3 && p->s[0] == 'a') {
			kind = N_NUMBER;
			fmt = 2 + paren;
			start = 1;
		}
	}
	if (!kind)
		return 0;
	edit_stop();
	edit_begin(E_OTHER, caret, mark);
	ed_delete(POS(caret.p, 0), caret);
	caret = mark = POS(caret.p, 0);
	set_list(kind, fmt, start > 1 ? start : 0);
	edit_end(caret, mark);
	edit_stop();
	changed();
	return 1;
}

void type_letter(int c)
{
	struct para *p;
	u16 s[2];
	int i, before, two;

	s[0] = c;
	if (pos_cmp(caret, mark)) {
		type(s, 1, E_TYPE);
		return;
	}
	p = ST.p[caret.p];
	i = caret.i;
	before = i ? p->s[i - 1] : ' ';
	if (c != ' ' && before == ' ')
		edit_stop();			/* Undo takes back a word at a time */
	type(s, 1, E_TYPE);
	if (!ui_setting_int("correct", 1) || styles[pars[ST.p[caret.p]->par].style].l.font ==
	    styles[S_CODE].l.font)
		return;
	p = ST.p[caret.p];
	two = i > 1 ? p->s[i - 2] : ' ';
	switch (c) {
	case '"':
	case '\'': {
		int open = before == ' ' || before == '\t' || before == BREAK || before == '(' ||
			before == '[' || before == 0xA0 || before == 0x2014 || before == 0x201C ||
			before == 0x2018;

		s[0] = c == '"' ? open ? 0x201C : 0x201D : open ? 0x2018 : 0x2019;
		correct(1, s, 1);
		break;
	}
	case '-':
		if (before == '-' && two != '-' && i > 1) {
			s[0] = 0x2013;		/* two are a dash, */
			correct(2, s, 1);
		} else if (before == 0x2013) {
			s[0] = 0x2014;		/* three a long one */
			correct(2, s, 1);
		}
		break;
	case '.':
		if (before == '.' && two == '.') {
			s[0] = 0x2026;
			correct(3, s, 1);
		}
		break;
	case ' ':
		start_list();
		break;
	}
}

void type_enter(int keys)
{
	struct para *p = ST.p[caret.p];
	struct par w = pars[p->par];
	u16 s[1];

	if (keys & UI_CTRL) {
		insert_break();
		return;
	}
	if (keys & UI_SHIFT) {
		s[0] = BREAK;
		type(s, 1, E_OTHER);
		return;
	}
	if (!pos_cmp(caret, mark) && w.list && !p->n) {	/* an empty one ends the list */
		if (w.level)
			list_level(-1);
		else
			set_list(N_NONE, 0, 0);
		return;
	}
	if (!pos_cmp(caret, mark) && caret.i == 0 && caret.p == 0 && p->tbl && cur == BODY) {
		/* room above a table that begins the document */
		struct para *q = para_new(par_id(&styles[0].p), look_id(&styles[0].l));

		edit_begin(E_OTHER, caret, mark);
		put_paras(0, 0, &q, 1);
		finish(POS(0, 0));
		return;
	}
	s[0] = '\r';
	edit_stop();
	type(s, 1, E_OTHER);
}

static struct pos word_step(struct pos a, int d)
{
	struct para *p = ST.p[a.p];

	if (d < 0) {
		if (!a.i)
			return a.p ? POS(a.p - 1, ST.p[a.p - 1]->n) : a;
		while (a.i && !is_word(p->s[a.i - 1]))
			a.i--;
		while (a.i && is_word(p->s[a.i - 1]))
			a.i--;
		return a;
	}
	if (a.i == p->n)
		return a.p + 1 < ST.n ? POS(a.p + 1, 0) : a;
	while (a.i < p->n && is_word(p->s[a.i]))
		a.i++;
	while (a.i < p->n && !is_word(p->s[a.i]))
		a.i++;
	return a;
}

struct pos step(struct pos a, int d, int word)
{
	struct para *p = ST.p[a.p];

	if (word)
		return word_step(a, d);
	if (d < 0) {
		if (!a.i)
			return a.p ? POS(a.p - 1, ST.p[a.p - 1]->n) : a;
		a.i--;
		if (a.i && p->s[a.i] >= 0xDC00 && p->s[a.i] < 0xE000)
			a.i--;
	} else {
		if (a.i == p->n)
			return a.p + 1 < ST.n ? POS(a.p + 1, 0) : a;
		a.i++;
		if (a.i < p->n && p->s[a.i] >= 0xDC00 && p->s[a.i] < 0xE000)
			a.i++;
	}
	return a;
}

void rub(int back, int word)
{
	struct pos a, b;
	struct para *p = ST.p[caret.p], *q;
	const struct par *w = &pars[p->par];

	if (selected(&a, &b)) {
		edit_begin(E_OTHER, caret, mark);
		finish(ed_delete(a, b));
		return;
	}
	if (back && !caret.i) {
		if (w->list) {			/* first the bullet goes */
			set_list(N_NONE, 0, 0);
			return;
		}
		if (w->left + w->first > 0 || w->first > 0) {
			struct par v = *w;

			v.left = v.first = 0;
			set_pars(P_LEFT | P_FIRST, &v);
			return;
		}
	}
	a = b = caret;
	if (back)
		a = step(a, -1, word);
	else
		b = step(b, 1, word);
	if (!pos_cmp(a, b))
		return;
	q = ST.p[a.p];
	if (a.p != b.p && !same_cell(q, ST.p[b.p])) {
		/* a table's edge: an empty paragraph beside it can go */
		int i = back ? b.p : a.p;

		if (ST.p[i]->n || ST.p[i]->tbl || i == ST.n - 1 ||
		    (i && ST.p[i - 1]->tbl && ST.p[i + 1]->tbl)) {
			put_caret(back ? a : b);
			moved(1);
			return;
		}
		edit_begin(E_OTHER, caret, mark);
		put_paras(i, 1, NULL, 0);
		finish(back ? a : POS(i, 0));
		return;
	}
	edit_begin(word ? E_OTHER : back ? E_BACK : E_DELETE, caret, mark);
	if (a.p != b.p && !q->n && !back) {
		/* the empty one goes, the other one stays as it is */
		put_paras(a.p, 1, NULL, 0);
		finish(a);
		return;
	}
	if (a.p != b.p && !q->n) {
		put_paras(a.p, 1, NULL, 0);
		finish(POS(a.p, 0));
		return;
	}
	finish(ed_delete(a, b));
}

/* ---------- looks ---------- */

static void mix(struct look *o, int mask, const struct look *l)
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
	if (mask & L_LINK) o->link = l->link;
}

void set_look(int mask, const struct look *l)
{
	struct pos a, b;

	if (!selected(&a, &b)) {
		struct look now;
		struct para *p = ST.p[caret.p];

		look_here(&now);
		mix(&now, mask, l);
		now.obj = 0;
		if (!p->n) {			/* it is kept there */
			edit_begin(E_OTHER, caret, mark);
			ed_look(caret, caret, mask, l);
			edit_end(caret, mark);
			changed();
		}
		typing = look_id(&now);
		bars_sync();
		return;
	}
	edit_begin(E_OTHER, caret, mark);
	ed_look(a, b, mask, l);
	edit_end(caret, mark);
	changed();
}

void toggle_look(int what)
{
	struct look l;

	look_here(&l);
	switch (what) {
	case L_BOLD:	l.bold = !l.bold; break;
	case L_ITALIC:	l.italic = !l.italic; break;
	case L_UNDER:	l.under = !l.under; break;
	case L_STRIKE:	l.strike = !l.strike; break;
	}
	set_look(what, &l);
}

void do_plain(void)
{
	struct pos a, b;
	int i;

	if (!selected(&a, &b)) {
		struct look l = styles[pars[ST.p[caret.p]->par].style].l;

		set_look(L_ALL & ~(L_OBJ | L_LINK), &l);
		return;
	}
	edit_begin(E_OTHER, caret, mark);
	for (i = a.p; i <= b.p; i++) {
		struct pos x = POS(i, i == a.p ? a.i : 0), y = POS(i, i == b.p ? b.i : ST.p[i]->n);

		ed_look(x, y, L_ALL & ~(L_OBJ | L_LINK), &styles[pars[ST.p[i]->par].style].l);
	}
	edit_end(caret, mark);
	changed();
}

/* ---------- paragraphs ---------- */

void set_pars(int mask, const struct par *p)
{
	int a, b;

	paras(&a, &b);
	edit_begin(E_OTHER, caret, mark);
	ed_par(a, b, mask, p);
	edit_end(caret, mark);
	changed();
}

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
				mix(&l, m, &new->l);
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

/* ---------- undo ---------- */

void do_undo(int redo)
{
	struct pos a, m;
	int was = cur;

	if (!edit_undo(redo, &a, &m)) {
		say(redo ? "Nothing to redo" : "Nothing to undo");
		return;
	}
	caret = a;
	mark = m;
	caret_end = 0;
	typing = -1;
	if (cur != was) {
		int now = cur;

		cur = was;
		edit_story(now);
		caret = a;
		mark = m;
	}
	changed();
}

/* ---------- the clipboard ---------- */

/* what was copied last here, with its looks; it counts as long as the
 * clipboard still has its text */
static struct para **kept;
static int nkept;
static char *kept_text;

void clip_forget(void)
{
	while (nkept > 0)
		para_free(kept[--nkept]);
	free(kept);
	kept = NULL;
	free(kept_text);
	kept_text = NULL;
}

void do_copy(void)
{
	struct pos a, b;
	int i, ok;

	if (!selected(&a, &b))
		return;
	clip_forget();
	nkept = copy_paras(a, b, &kept);
	for (i = 0; i < nkept && cur != BODY; i++)
		kept[i]->tbl = 0;
	kept_text = text_of(a, b);
	SxClipNew();
	SxClipAdd(SX_CLIP_TEXT, kept_text, strlen(kept_text));
	ok = SxClipDone();
	if (ok < 0)
		say("No room to copy it");
}

void do_cut(void)
{
	struct pos a, b;

	if (!selected(&a, &b))
		return;
	do_copy();
	edit_begin(E_OTHER, caret, mark);
	finish(ed_delete(a, b));
}

/* a picture file, or pixels that Paint put there */
static int paste_picture(void)
{
	char tmp[80], *s;
	struct sx_clip_pic h;
	int fd, ok = 0, i;
	FILE *f, *o;

	if (SxClipHas(SX_CLIP_FILES)) {
		char line[3][512];

		fd = SxClipOpen(SX_CLIP_FILES);
		f = fd < 0 ? NULL : fdopen(fd, "r");
		if (!f)
			return 0;
		for (i = 0; i < 3 && fgets(line[i], sizeof(line[i]), f); i++)
			line[i][strcspn(line[i], "\n")] = 0;
		fclose(f);
		if (i < 3)
			return 0;
		{
			char path[1100];

			snprintf(path, sizeof(path), "%s/%s", line[1], line[2]);
			s = strrchr(line[2], '.');
			if (!s || (strcasecmp(s, ".png") && strcasecmp(s, ".jpg") &&
				   strcasecmp(s, ".jpeg") && strcasecmp(s, ".gif") &&
				   strcasecmp(s, ".bmp")))
				return 0;
			return insert_picture(path);
		}
	}
	if (!SxClipHas(SX_CLIP_PICTURE))
		return 0;
	fd = SxClipOpen(SX_CLIP_PICTURE);
	f = fd < 0 ? NULL : fdopen(fd, "rb");
	if (!f)
		return 0;
	snprintf(tmp, sizeof(tmp), "/var/tmp/paste%d.pnm", (int)getpid());
	o = fopen(tmp, "wb");
	if (o && fread(&h, sizeof(h), 1, f) == 1 && !memcmp(h.id, "SXP1", 4) &&
	    (h.bpp == 1 || h.bpp == 3)) {
		char buf[4096];
		long left = (long)h.w * h.h * h.bpp;

		fprintf(o, "P%d\n%d %d\n255\n", h.bpp == 1 ? 5 : 6, h.w, h.h);
		while (left > 0) {
			size_t n = fread(buf, 1, left < (long)sizeof(buf) ? left : (long)sizeof(buf), f);

			if (!n)
				break;
			fwrite(buf, 1, n, o);
			left -= n;
		}
		ok = !left;
	}
	fclose(f);
	if (o)
		fclose(o);
	if (ok)
		ok = insert_picture(tmp);
	remove(tmp);
	return ok;
}

void do_paste(void)
{
	struct pos a, b;
	char *s;
	u16 *t;
	int n, i, k;

	if (!SxClipHas(SX_CLIP_TEXT) || SxClipHas(SX_CLIP_FILES)) {
		if (paste_picture())
			return;
	}
	s = SxClipText(2000000);
	if (!s)
		return;
	if (kept && kept_text && !strcmp(s, kept_text)) {
		edit_begin(E_OTHER, caret, mark);
		a = caret;
		if (selected(&a, &b))
			a = ed_delete(a, b);
		a = ed_paste(a, kept, nkept);
		free(s);
		finish(a);
		return;
	}
	n = strlen(s);
	t = xalloc((n + 1) * sizeof(*t));
	n = u16_of(s, n, t);
	for (i = k = 0; i < n; i++)		/* a line is a paragraph */
		if (t[i] == '\n')
			t[k++] = '\r';
		else if (t[i] >= ' ' || t[i] == '\t')
			t[k++] = t[i];
	free(s);
	if (k)
		type(t, k, E_OTHER);
	free(t);
}

void do_select_all(void)
{
	mark = POS(0, 0);
	caret = POS(ST.n - 1, ST.p[ST.n - 1]->n);
	caret_end = 0;
	typing = -1;
	moved(0);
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

/* where s stands in p from letter i on, or before it; -1 */
static int stands(const struct para *p, const u16 *s, int n, int i, int back, int big)
{
	int k;

	for (; i >= 0 && i + n <= p->n; i += back ? -1 : 1) {
		for (k = 0; k < n; k++) {
			int c = p->s[i + k];

			/* a straight quote finds a curly one too */
			if (c == s[k] || (!big && upper(c) == upper(s[k])) ||
			    (s[k] == '\'' && (c == 0x2018 || c == 0x2019)) ||
			    (s[k] == '"' && (c == 0x201C || c == 0x201D)))
				continue;
			break;
		}
		if (k == n)
			return i;
	}
	return -1;
}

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
		k = stands(ST.p[i], s, n, from, back, big);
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

/* is what is selected the one that was looked for? */
static int is_found(const char *what, int big)
{
	struct pos a, b;
	u16 *s;
	int n, ok = 0;

	if (!selected(&a, &b) || a.p != b.p)
		return 0;
	s = xalloc((strlen(what) + 1) * sizeof(*s));
	n = u16_of(what, strlen(what), s);
	if (n == b.i - a.i)
		ok = stands(ST.p[a.p], s, n, a.i, 0, big) == a.i;
	free(s);
	return ok;
}

int replace_one(const char *what, const char *with, int big)
{
	if (is_found(what, big)) {
		int n = strlen(with);
		u16 *s = xalloc((n + 1) * sizeof(*s));

		n = u16_of(with, n, s);
		if (n)
			type(s, n, E_OTHER);
		else
			rub(0, 0);
		free(s);
	}
	return find_next(what, 0, big);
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
			for (k = 0; (k = stands(ST.p[i], s, n, k, 0, big)) >= 0; k += m) {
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

void words(int *w, int *letters, int *spaces)
{
	struct pos a, b;
	int i, k;

	*w = *letters = *spaces = 0;
	if (!selected(&a, &b)) {
		a = POS(0, 0);
		b = POS(ST.n - 1, ST.p[ST.n - 1]->n);
	}
	for (i = a.p; i <= b.p; i++) {
		struct para *p = ST.p[i];
		int from = i == a.p ? a.i : 0, to = i == b.p ? b.i : p->n, in = 0;

		for (k = from; k < to; k++) {
			int c = p->s[k], sp = c <= ' ' || c == 0xA0 || c == OBJ;

			if (sp)
				(*spaces)++;
			else
				(*letters)++;
			if (!sp && !in)
				(*w)++;
			in = !sp;
		}
	}
}
