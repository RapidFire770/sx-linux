/*
 * layout.c - lines and pages: where each letter of the document goes.
 *
 * It works in lengths on paper, not in pixels, so a line breaks at the same
 * word at any zoom and in the PDF. A paragraph's lines are found once and
 * kept until it changes (para_lay). Then the lines get their places on the
 * pages, one after the other (flow), from the first paragraph that changed
 * to the first one after the changes that stays where it was.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "doc.h"

#define TAB_EVERY	(720 * TWIP)		/* half an inch */

int npages = 1;
int lay_from, lay_to;
unsigned lay_serial;				/* another one after each change */
static int all_new = 1;				/* nothing is where it was */
int lay_scale = 100;

/* ---------- letters ---------- */

struct face *look_face(const struct look *l, int *size, int *rise)
{
	int s = lay_scale == 100 ? l->size : (l->size * lay_scale + 50) / 100, r = 0;

	if (l->script) {
		r = l->script == 1 ? s * 640 * 33 / 100 : -s * 640 * 10 / 100;
		s = s * 58 / 100;
	}
	if (s < 2)
		s = 2;
	if (size)
		*size = s;
	if (rise)
		*rise = r;
	return face_get(fonts[l->font].family, l->bold | l->italic << 1, s);
}

int obj_text(const struct obj *o, int page, u16 *s)
{
	char t[60];

	if (o->kind == O_PICT)
		return 0;
	if (o->kind == O_DATE)
		snprintf(t, sizeof(t), "%s", o->text);
	else
		snprintf(t, sizeof(t), "%d", o->kind == O_PAGE ? page : npages);
	return u16_of(t, strlen(t), s);
}

int look_space(const struct look *l)
{
	return l->space * TWIP * lay_scale / 100;
}

/* a letter of so much width with what the user wants after it */
static inline int spaced(int width, int space)
{
	width += space;
	return width > 0 ? width : 0;
}

static int text_width(struct face *f, const u16 *s, int n, int space)
{
	int w = 0, i;

	for (i = 0; i < n; )
		w += spaced(face_width(f, u16_get(s, n, &i)), space);
	return w;
}

static int obj_width(const struct para *p, const struct look *l, struct face *f)
{
	const struct obj *o = &objs[l->obj];
	u16 s[60];

	if (o->kind == O_PICT)
		return o->w * TWIP;
	return text_width(f, s, obj_text(o, p->fpage, s), look_space(l));
}

/* ---------- lists ---------- */

static int roman(char *o, int n, int low)
{
	static const struct { int v; const char *s; } r[] = {
		{ 1000, "M" }, { 900, "CM" }, { 500, "D" }, { 400, "CD" }, { 100, "C" },
		{ 90, "XC" }, { 50, "L" }, { 40, "XL" }, { 10, "X" }, { 9, "IX" },
		{ 5, "V" }, { 4, "IV" }, { 1, "I" }
	};
	char *q = o;
	int i;

	for (i = 0; i < 13; i++)
		for (; n >= r[i].v && q - o < 24; n -= r[i].v)
			q += sprintf(q, "%s", r[i].s);
	for (i = 0; low && o[i]; i++)
		o[i] += 32;
	return q - o;
}

int list_label(const struct para *p, u16 *s, int *x)
{
	static const u16 bullets[] = { 0x2022, 0x25E6, 0x25AA, 0x2013, 0x2713, 0x2794 };
	const struct par *w = &pars[p->par];
	char t[60];
	int n = p->count, k = 0;

	*x = (w->left + w->first) * TWIP;
	if (w->list == N_NONE)
		return 0;
	if (w->list == N_BULLET) {
		s[0] = bullets[w->fmt < 6 ? w->fmt : 0];
		return 1;
	}
	if (w->fmt >= FMT_ALL) {		/* 1.2.3 */
		int l;

		for (l = 0; l < w->level; l++)
			k += snprintf(t + k, sizeof(t) - k, "%d.", p->over[l] % 1000);
		k += snprintf(t + k, sizeof(t) - k, w->fmt > FMT_ALL ? "%d." : "%d",
			      n % 10000);
		return u16_of(t, k, s);
	}
	switch (w->fmt) {			/* two by two: 1. and 1) */
	case 2: case 3: case 4: case 5:
		if (n > 26)
			t[k++] = (w->fmt < 4 ? 'a' : 'A') + (n - 27) / 26 % 26;
		t[k++] = (w->fmt < 4 ? 'a' : 'A') + (n + 25) % 26;
		break;
	case 6: case 7: case 8: case 9:
		k = roman(t, n, w->fmt < 8);
		break;
	default:
		k = snprintf(t, sizeof(t), "%d", n);
	}
	t[k++] = w->fmt & 1 ? ')' : '.';
	return u16_of(t, k, s);
}

/* the number of each paragraph in a numbered list */
static void count_lists(struct story *s)
{
	static struct { int num, n[NLEVELS]; } known[64];
	int nk = 0, i, k, j;

	for (i = 0; i < s->n; i++) {
		struct para *p = s->p[i];
		const struct par *w = &pars[p->par];

		if (w->list != N_NUMBER)
			continue;
		for (k = 0; k < nk && known[k].num != w->num; k++)
			;
		if (k == nk) {
			if (nk == 64) {
				memmove(known, known + 1, 63 * sizeof(known[0]));
				nk = k = 63;
			}
			memset(&known[nk++], 0, sizeof(known[0]));
			known[k].num = w->num;
		}
		if (w->start)
			known[k].n[w->level] = w->start;
		else
			known[k].n[w->level]++;
		for (j = w->level + 1; j < NLEVELS; j++)
			known[k].n[j] = 0;
		if (p->count != known[k].n[w->level]) {
			p->count = known[k].n[w->level];
			p->laid = 0;
		}
		for (j = 0; w->fmt >= FMT_ALL && j < w->level; j++) {
			if (!known[k].n[j])
				known[k].n[j] = 1;
			if (p->over[j] != (uchar)known[k].n[j]) {
				p->over[j] = known[k].n[j];
				p->laid = 0;
			}
		}
	}
}

/* bullets are the same in every font, or some would hardly be seen */
static struct face *label_face(const struct para *p, int *size)
{
	const struct look *l = &looks[p->r[0].look];
	struct face *f = look_face(l, size, NULL);

	return pars[p->par].list == N_BULLET ? face_get(F_SANS, 0, *size) : f;
}

/* where the text starts after the bullet or number */
static int label_end(const struct para *p, const struct par *w)
{
	u16 s[60];
	int x, n, size;
	struct face *f;

	n = list_label(p, s, &x);
	if (!n)
		return (w->left + w->first) * TWIP;
	f = label_face(p, &size);
	x += text_width(f, s, n, 0) + face_width(f, ' ') / 2;
	if (x <= w->left * TWIP)
		return w->left * TWIP;
	return (x / TAB_EVERY + 1) * TAB_EVERY;
}

/* ---------- lines ---------- */

/* the next tab stop after x (from the margin); -1: the line's end comes first */
static int tab_stop(const struct par *w, int x, int *kind, int *lead)
{
	int i, best = -1;

	*kind = 0;
	*lead = 0;
	for (i = 0; i < w->ntab; i++) {
		int t = w->tab[i] * TWIP;

		if (t > x + TWIP && (best < 0 || t < best)) {
			best = t;
			*kind = w->tabkind[i];
			*lead = w->lead[i];
		}
	}
	/* a hanging indent is a stop too */
	if (w->first < 0 && w->left * TWIP > x + TWIP &&
	    (best < 0 || best > w->left * TWIP)) {
		*kind = *lead = 0;
		return w->left * TWIP;
	}
	return best >= 0 ? best : (x / TAB_EVERY + 1) * TAB_EVERY;
}

int line_len(const struct para *p, int l)
{
	return (l + 1 < p->nl ? p->l[l + 1].from : p->n) - p->l[l].from;
}

/* go through the letters from..to with their widths */
struct walk {
	const struct para *p;
	int i, run, left;		/* the letter, its run, what is left of that */
	struct face *f;
	int space;			/* after each letter */
	const struct look *look;
};

static void walk_start(struct walk *w, const struct para *p, int i)
{
	int at = 0;

	w->p = p;
	w->i = i;
	for (w->run = 0; w->run < p->nr - 1 && at + p->r[w->run].n <= i; w->run++)
		at += p->r[w->run].n;
	w->left = at + p->r[w->run].n - i;
	w->look = &looks[p->r[w->run].look];
	w->f = look_face(w->look, NULL, NULL);
	w->space = look_space(w->look);
}

static void walk_run(struct walk *w)
{
	while (w->left <= 0 && w->run < w->p->nr - 1) {
		w->left += w->p->r[++w->run].n;
		w->look = &looks[w->p->r[w->run].look];
		w->f = look_face(w->look, NULL, NULL);
		w->space = look_space(w->look);
	}
}

static inline int walk_width(struct walk *w, int c)
{
	int s = c - 32;

	if (s >= 0 && s < 95)
		return spaced(w->f->width[s], w->space);
	if (c == OBJ && w->look->obj)
		return obj_width(w->p, w->look, w->f);
	if (c >= 0xD800 && c < 0xE000)		/* two for one letter */
		return c < 0xDC00 ? spaced(face_width(w->f, 0xFFFD), w->space) : 0;
	return spaced(face_width(w->f, c), w->space);
}

/* how wide the text after a tab is: up to the next one, or to a point */
static int after_tab(const struct para *p, int i, int end, int kind)
{
	struct walk w;
	int x = 0;

	if (i >= end)
		return 0;
	walk_start(&w, p, i);
	for (; w.i < end; w.i++, w.left--) {
		int c = p->s[w.i];

		walk_run(&w);
		if (c == '\t' || c == BREAK || (kind == 3 && c == '.'))
			break;
		x += walk_width(&w, c);
	}
	return x;
}

/*
 * How far a centred line, or one on the right, was moved: its tab stops go
 * along, or it would come out longer than it was when its place was chosen.
 */
static int line_slid(const struct para *p, int l)
{
	const struct par *w = &pars[p->par];

	if (w->align != A_CENTRE && w->align != A_RIGHT)
		return 0;
	return p->l[l].x - (l ? w->left * TWIP : label_end(p, w));
}

int line_x(struct para *p, int l, int *o)
{
	const struct par *w = &pars[p->par];
	const struct line *ln = &p->l[l];
	int n = line_len(p, l), i, x = ln->x, gaps = ln->gaps, extra = 0, kind, lead;
	int right = p->colw - w->right * TWIP, tab = 0;
	struct walk k;

	if (n > MAXLINE)
		n = MAXLINE;
	if (gaps) {
		extra = right - (ln->x + ln->w);
		for (tab = n; tab > 0 && p->s[ln->from + tab - 1] != '\t'; tab--)
			;
	}
	walk_start(&k, p, ln->from);
	for (i = 0; i < n; i++, k.i++, k.left--) {
		int c = p->s[k.i];

		o[i] = x;
		walk_run(&k);
		if (c == '\t') {
			int slid = line_slid(p, l);
			int t = tab_stop(w, x - slid, &kind, &lead) + slid;

			if (kind) {
				int a = after_tab(p, k.i + 1, ln->from + n, kind);

				t -= kind == 1 ? a / 2 : a;
			}
			if (t > right && !kind)
				t = right;
			if (t > x)
				x = t;
			continue;
		}
		if (c == BREAK)
			continue;
		x += walk_width(&k, c);
		if (c == ' ' && gaps && i >= tab) {		/* its part of what is left */
			int e = extra / gaps;

			x += e;
			extra -= e;
			gaps--;
		}
	}
	o[n] = x;
	return n;
}

void line_pieces(struct para *p, int l, void (*f)(const struct piece *q))
{
	const struct par *w = &pars[p->par];
	int x[MAXLINE + 1], n = line_x(p, l, x), from = p->l[l].from, i, k;
	int at = 0, run, left;
	struct piece q;
	u16 t[60];
	int tx[61];

	memset(&q, 0, sizeof(q));
	q.p = p;
	if (l == 0 && w->list) {
		q.from = -1;
		q.look = &looks[p->r[0].look];
		q.f = label_face(p, &q.size);
		q.n = list_label(p, t, &tx[0]);
		tx[0] += x[0] - label_end(p, w);	/* goes along with a centred line */
		for (i = 0; i < q.n; i++)
			tx[i + 1] = tx[i] + face_width(q.f, t[i]);
		q.kind = PC_TEXT;
		q.s = t;
		q.x = tx;
		f(&q);
	}
	for (run = 0; run < p->nr - 1 && at + p->r[run].n <= from; run++)
		at += p->r[run].n;
	left = at + p->r[run].n - from;
	for (i = 0; i < n; i = k) {
		int c = p->s[from + i];

		while (left <= 0 && run < p->nr - 1)
			left += p->r[++run].n;
		q.look = &looks[p->r[run].look];
		q.f = look_face(q.look, &q.size, &q.rise);
		q.from = from + i;
		q.s = p->s + from + i;
		q.x = x + i;
		k = i + 1;
		if (c == BREAK)
			break;
		if (c == '\t') {
			int kind;

			q.kind = PC_TAB;
			tab_stop(w, x[i] - line_slid(p, l), &kind, &q.lead);
		} else if (c == OBJ && q.look->obj) {
			q.obj = &objs[q.look->obj];
			q.kind = PC_PICT;
			if (q.obj->kind != O_PICT) {
				int j;

				q.kind = PC_TEXT;
				q.n = obj_text(q.obj, p->fpage, t);
				q.s = t;
				q.x = tx;
				tx[0] = x[i];
				for (j = 0; j < q.n; j++)
					tx[j + 1] = tx[j] + spaced(face_width(q.f, t[j]),
								   look_space(q.look));
				f(&q);
				q.obj = NULL;
				left--;
				continue;
			}
		} else {
			q.kind = PC_TEXT;
			while (k < n && k - i < left && p->s[from + k] != '\t' &&
			       p->s[from + k] != BREAK && p->s[from + k] != OBJ)
				k++;
		}
		q.n = k - i;
		f(&q);
		q.obj = NULL;
		left -= k - i;
	}
}

/* break the paragraph into lines for a column that is wide */
static void para_lay(struct para *p, int colx, int colw)
{
	const struct par *w = &pars[p->par];
	int from = 0, l = 0, right = colw - w->right * TWIP, old = p->nl;
	int same = p->had, size, rise;

	p->colx = colx;
	p->colw = colw;
	p->laid = lay_scale;
	lay_serial++;
	if (right < (w->left + 50) * TWIP)
		right = (w->left + 50) * TWIP;
	do {
		int x0 = l ? w->left * TWIP : label_end(p, w);
		int x = x0, brk = -1, bx = 0, bgaps = 0, gaps = 0, i, end = -1, tabs = 0;
		int up = 0, down = 0, bup = 0, bdown = 0, run = -1, lim = right, ends = 0;
		int slack = 0, sk = 0, last = x0, h, wide;
		struct walk k;
		struct line *ln;

		walk_start(&k, p, from);
		for (i = from; i < p->n; i++, k.i++, k.left--) {
			int c = p->s[i], cw;

			walk_run(&k);
			if (run != k.run) {
				run = k.run;
				look_face(k.look, &size, &rise);
				if (k.f->up + rise > up)
					up = k.f->up + rise;
				if (k.f->down - rise > down)
					down = k.f->down - rise;
			}
			if (c == ' ') {
				if (brk != i || brk < 0) {	/* the first of some */
					bx = x;
					bgaps = gaps;
				}
				x += spaced(k.f->width[0], k.space);
				gaps++;
				brk = i + 1;
				bup = up;
				bdown = down;
				if (i - from > MAXLINE - 10) {
					end = brk;
					break;
				}
				continue;
			}
			if (c == BREAK) {
				end = i + 1;
				ends = 1;
				last = x;
				break;
			}
			if (c == '\t') {
				int kind, lead, t = tab_stop(w, x, &kind, &lead);

				if (t > lim && kind != 2 && kind != 3 && i > from) {
					/* it goes on the next line */
					end = i;
					last = x;
					break;
				}
				/* only what comes after it is stretched */
				gaps = kind ? -MAXLINE : 0;
				brk = i + 1;
				bx = x;
				bgaps = gaps;
				bup = up;
				bdown = down;
				tabs = 1;
				slack = 0;
				if (kind) {	/* what follows goes left of it first */
					slack = t - x;
					sk = kind;
				} else {
					x = t;
				}
				continue;
			}
			cw = walk_width(&k, c);
			if (c == OBJ && k.look->obj && objs[k.look->obj].kind == O_PICT) {
				int ph = objs[k.look->obj].h * TWIP;

				if (ph > up)
					up = ph;
			}
			if (slack > 0) {
				int t = sk == 1 ? cw / 2 : cw;

				t = t < slack ? t : slack;
				slack -= t;
				cw -= t;
			}
			if (x + cw > lim && i > from) {
				if (brk > from) {
					end = brk;
					last = bx;
					gaps = bgaps;
					up = bup;
					down = bdown;
				} else {	/* one long word */
					end = i;
					last = x;
				}
				break;
			}
			x += cw;
			if (i - from > MAXLINE - 10) {
				end = i + 1;
				last = x;
				break;
			}
			if ((c == '-' && i + 1 < p->n && i > from && is_word(p->s[i + 1]) &&
			     is_word(p->s[i - 1])) || c == 0x2013 || c == 0x2014 ||
			    c == 0x200B || (c >= 0x3000 && c < 0xD800)) {
				brk = i + 1;
				bx = x;
				bgaps = gaps;
				bup = up;
				bdown = down;
			}
		}
		if (end < 0) {
			end = p->n;
			ends = 1;
			last = x;
			/* spaces at the end don't count, but for the caret */
		}
		if (!up) {
			struct face *f = look_face(&looks[look_before(p, from)], NULL, &rise);

			up = f->up;
			down = f->down;
		}
		GROW(p->l, l, p->lcap);
		ln = &p->l[l];
		h = up + down;
		if (w->line < 0) {
			up += -w->line * TWIP - h;
			h = -w->line * TWIP;
		} else if (w->line != 100) {
			int m = (int)((long long)h * w->line / 100);

			if (m < h)	/* what is more comes below the letters */
				up += m - h;
			h = m;
		}
		wide = last - x0;
		if (l >= old || ln->h != h)
			same = 0;
		ln->from = from;
		ln->h = h;
		ln->up = up;
		ln->x = x0;
		ln->w = wide;
		ln->gaps = 0;
		l++;
		if (tabs && w->align != A_LEFT) {
			/* only the widths of all of it tell */
			int xs[MAXLINE + 1], n;

			p->nl = l + (end < p->n);
			GROW(p->l, l, p->lcap);
			ln = &p->l[l - 1];
			p->l[l].from = end;
			n = line_x(p, l - 1, xs);
			while (n > 0 && p->s[from + n - 1] == ' ')
				n--;
			ln->w = wide = xs[n] - x0;
		}
		if (w->align == A_CENTRE || w->align == A_RIGHT) {
			int room = right - x0 - wide;

			if (room > 0)
				ln->x += w->align == A_CENTRE ? room / 2 : room;
		} else if (w->align == A_JUSTIFY && !ends && gaps > 0) {
			ln->gaps = gaps;
		}
		from = end;
		if (from >= p->n && !(p->n && p->s[p->n - 1] == BREAK && end == p->n &&
				      ln->from < p->n))
			break;
	} while (1);
	if (l != old)
		same = 0;
	p->nl = l;
	p->had = same;
}

int line_of(const struct para *p, int i, int end)
{
	int a = 0, b = p->nl - 1;

	while (a < b) {			/* the last one that starts at or before i */
		int m = (a + b + 1) / 2;

		if (p->l[m].from <= i)
			a = m;
		else
			b = m - 1;
	}
	if (end && a > 0 && p->l[a].from == i && p->s[i - 1] != BREAK)
		a--;
	return a;
}

/* ---------- the paper ---------- */

int text_wide(void)
{
	int w = page.w - page.left - page.right;

	return (w < 200 ? 200 : w) * TWIP;
}

static int hf_high[NSTORY];

int hf_top(int st)
{
	return st == HEADER ? page.head * TWIP :
		(page.h - page.foot) * TWIP - hf_high[FOOTER];
}

int text_top(void)
{
	int t = page.top * TWIP, h = hf_high[HEADER];

	if (h && page.head * TWIP + h + 100 * TWIP > t)
		t = page.head * TWIP + h + 100 * TWIP;
	return t;
}

int text_high(void)
{
	int b = page.bottom * TWIP, h = hf_high[FOOTER];

	if (h && page.foot * TWIP + h + 100 * TWIP > b)
		b = page.foot * TWIP + h + 100 * TWIP;
	b = page.h * TWIP - text_top() - b;
	return b < 1000 * TWIP ? 1000 * TWIP : b;
}

/* two of the same style that say so have no space between them */
static int tight(const struct para *a, const struct para *b)
{
	return pars[a->par].style == pars[b->par].style && same_cell(a, b);
}

static int after(struct story *s, int i)
{
	const struct par *w = &pars[s->p[i]->par];

	return w->tight && i + 1 < s->n && tight(s->p[i], s->p[i + 1]) ? 0 :
		w->after * TWIP * lay_scale / 100;
}

int rule_under(struct story *s, int i)
{
	return pars[s->p[i]->par].rule && !(i + 1 < s->n && same_cell(s->p[i], s->p[i + 1]) &&
					    pars[s->p[i + 1]->par].rule);
}

int space_below(struct story *s, int i)
{
	return after(s, i) + (rule_under(s, i) ? RULE_GAP : 0);
}

/* the space above paragraph i of a story, below what the one before it left:
 * of the two only the bigger one counts, or both (page.addgap) */
static int above(struct story *s, int i)
{
	const struct par *w = &pars[s->p[i]->par];
	int gap = w->tight && i > 0 && tight(s->p[i - 1], s->p[i]) ? 0 :
		w->before * TWIP * lay_scale / 100;

	if (!page.addgap && i > 0 && same_cell(s->p[i - 1], s->p[i])) {
		gap -= after(s, i - 1);
		if (gap < 0)
			gap = 0;
	}
	return gap;
}

int text_lay(struct story *s, int wide, int pg, int edges)
{
	int i, k, y = 0;

	count_lists(s);
	for (i = 0; i < s->n; i++) {
		struct para *p = s->p[i];

		if (p->laid != lay_scale || p->fpage != pg || p->colw != wide) {
			p->fpage = pg;
			para_lay(p, 0, wide);
		}
		if (i || edges)
			y += above(s, i);
		for (k = 0; k < p->nl; k++) {
			p->l[k].page = 0;
			p->l[k].y = y;
			y += p->l[k].h;
		}
		if (i + 1 < s->n || edges)
			y += space_below(s, i);
	}
	return y;
}

int hf_lay(int st, int pg)
{
	return hf_high[st] = text_lay(&story[st], text_wide(), pg, 1);
}

void lay_forget(void)
{
	all_new = 1;
}

/* ---------- pages ---------- */

static int H;				/* text_high() */
static int moved;			/* the paragraph isn't where it was */

struct at {
	int page, y;
};

static void line_put(struct line *l, struct at *a)
{
	if (l->page != a->page || l->y != a->y)
		moved = 1;
	l->page = a->page;
	l->y = a->y;
	a->y += l->h;
}

/*
 * Its lines from here on. free: not in a table, so the first and the last
 * line of a paragraph don't stand alone on a page. Returns 0 when it should
 * rather begin on the next page as a whole.
 */
static int lines_put(struct para *p, struct at *a, int alone)
{
	int k;

	for (k = 0; k < p->nl; k++) {
		if (a->y + p->l[k].h > H && a->y > 0) {
			if (alone && k == 0)
				return 0;
			if (alone && k == 1 && p->l[0].y > 0)
				return 0;
			if (alone && k == p->nl - 1 && k > 2 && p->l[k - 1].y > 0) {
				k--;
				moved = 1;
			}
			a->page++;
			a->y = 0;
		}
		line_put(&p->l[k], a);
	}
	return 1;
}

/* above the text of a row: the line there must stay in sight */
static int over_cell(const struct table *t)
{
	int h = t->pady * TWIP;

	return t->border && h < PT ? PT : h;
}

static int cell_high(struct story *s, int *i, int id, int r, int c)
{
	int h = over_cell(tables[id]) + tables[id]->pady * TWIP, k;

	for (; *i < s->n; ++*i) {
		struct para *p = s->p[*i];

		if (p->tbl != id || p->row != r || p->col != c)
			break;
		h += above(s, *i) + space_below(s, *i);
		for (k = 0; k < p->nl; k++)
			h += p->l[k].h;
	}
	return h;
}

/* the table whose first paragraph is i; returns the one after it */
static int table_put(struct story *s, int i, struct at *a)
{
	int id = s->p[i]->tbl, r, k, first = i;
	struct table *t = tables[id];

	t->page = xrealloc(t->page, t->rows * sizeof(int));
	t->y = xrealloc(t->y, t->rows * sizeof(int));
	t->h = xrealloc(t->h, t->rows * sizeof(int));
	t->endpage = xrealloc(t->endpage, t->rows * sizeof(int));
	for (r = 0; r < t->rows; r++)
		t->h[r] = t->least[r] * TWIP;
	while (i < s->n && s->p[i]->tbl == id) {	/* how high each row is */
		int row = s->p[i]->row, c = s->p[i]->col, h, last;

		h = cell_high(s, &i, id, row, c);
		last = row + CELL(t, row, c).rs - 1;
		if (last >= t->rows)
			last = t->rows - 1;
		for (k = row; k < last; k++)
			h -= t->h[k];
		if (h > t->h[last])
			t->h[last] = h;
	}
	i = first;
	for (r = 0; r < t->rows; r++) {
		struct at end;
		int together = t->h[r];

		if (together < t->least[r] * TWIP || together < 100 * TWIP)
			together = t->h[r] = (t->least[r] > 100 ? t->least[r] : 100) * TWIP;
		/* a cell over several rows: they stay together if they fit */
		for (k = i; k < s->n && s->p[k]->tbl == id && s->p[k]->row == r; k++) {
			int m, sum = 0, rs = CELL(t, r, s->p[k]->col).rs;

			for (m = r; m < r + rs && m < t->rows; m++)
				sum += t->h[m];
			if (sum > together)
				together = sum;
		}
		if (a->y > 0 && a->y + together > H &&
		    (together <= H || a->y + t->h[r] > H)) {
			a->page++;
			a->y = 0;
		}
		t->page[r] = a->page;
		t->y[r] = a->y;
		end = (struct at){ a->page, a->y + t->h[r] };
		while (i < s->n && s->p[i]->tbl == id && s->p[i]->row == r) {
			int c = s->p[i]->col;
			struct at b = { a->page, a->y + over_cell(t) };

			if (CELL(t, r, c).valign && t->h[r] <= H) {
				int j = i, h = cell_high(s, &j, id, r, c), all = 0;

				for (k = r; k < r + CELL(t, r, c).rs && k < t->rows; k++)
					all += t->h[k];
				if (all > h)
					b.y += (all - h) / (CELL(t, r, c).valign == 1 ? 2 : 1);
			}
			for (; i < s->n && s->p[i]->tbl == id && s->p[i]->row == r &&
			       s->p[i]->col == c; i++) {
				struct para *p = s->p[i];

				b.y += above(s, i);
				lines_put(p, &b, 0);
				b.y += space_below(s, i);
				p->had = 1;
			}
			if (b.page > end.page && CELL(t, r, c).rs == 1)
				end = (struct at){ b.page, b.y + t->pady * TWIP };
			else if (b.page == end.page && b.page > a->page &&
				 b.y + t->pady * TWIP > end.y)
				end.y = b.y + t->pady * TWIP;
		}
		t->endpage[r] = end.page;
		if (end.page > a->page)
			t->h[r] = end.y;	/* on the last page of it */
		*a = end;
	}
	return i;
}

/* room for the line under a table, or the next text would cover it */
static int table_edge(int id)
{
	return tables[id]->border ? PT * 3 / 2 : 0;
}

static void flow(struct story *s, int i, int dirty)
{
	struct at a = { 0, 0 };
	int rest = 0, forced = -1, start;

	/* the start of the table, or of what stays together */
	if (i > s->n)
		i = s->n;
	while (i > 0 && ((i < s->n && s->p[i]->tbl && s->p[i - 1]->tbl == s->p[i]->tbl) ||
			 (!s->p[i - 1]->tbl && pars[s->p[i - 1]->par].keep)))
		i--;
	if (i > 0) {
		struct para *p = s->p[i - 1];

		if (p->tbl) {
			struct table *t = tables[p->tbl];
			int r = t->rows - 1;

			a.page = t->endpage[r];
			a.y = t->endpage[r] > t->page[r] ? t->h[r] : t->y[r] + t->h[r];
			a.y += table_edge(p->tbl);
		} else {
			a.page = p->l[p->nl - 1].page;
			a.y = p->l[p->nl - 1].y + p->l[p->nl - 1].h;
			rest = space_below(s, i - 1);
		}
	}
	start = i;
	lay_from = i;
	while (i < s->n) {
		struct para *p = s->p[i];
		const struct par *w = &pars[p->par];
		struct at was;
		int was_had = p->had;

		moved = 0;
		if (p->tbl) {
			int from = i;

			a.y += rest;
			rest = 0;
			if (a.y > H) {
				a.page++;
				a.y = 0;
			}
			i = table_put(s, i, &a);
			a.y += table_edge(p->tbl);
			if (from > dirty && !moved && was_had) {
				lay_to = from - 1;
				return;
			}
			continue;
		}
		if ((w->brk && i > 0 && (a.y > 0 || (i > 0 && !s->p[i - 1]->tbl))) ||
		    i == forced) {
			if (i > 0)
				a.page++;
			a.y = w->brk ? w->before * TWIP : 0;
		} else if (a.y > 0 || !i) {
			a.y += rest + above(s, i);
		}
		was = a;
		if (a.y + p->l[0].h > H && a.y > 0) {
			a.y = H;	/* before it is no room for a line */
		}
		if (!lines_put(p, &a, 1)) {
			/* it begins on the next page, and with it the headings
			 * that belong to it */
			int j = i;

			while (j > start && j - 1 > forced && !s->p[j - 1]->tbl &&
			       pars[s->p[j - 1]->par].keep && s->p[j - 1]->l[0].y > 0 &&
			       s->p[j - 1]->l[0].page == was.page)
				j--;
			if (forced == i)
				j = i;
			if (forced != j) {
				forced = j;
				a = (struct at){ was.page, 0 };
				rest = 0;
				i = j;
				if (j < lay_from)
					lay_from = j;
				continue;
			}
			a = (struct at){ was.page + 1, 0 };
			lines_put(p, &a, 0);
		}
		p->had = 1;
		rest = space_below(s, i);
		if (i > dirty && !moved && was_had) {
			lay_to = i - 1;
			return;
		}
		i++;
	}
	lay_to = 0x7fffffff;
	npages = a.page + 1;
}

int table_x(const struct table *t)
{
	int c, w = 0;

	if (!t->align)
		return t->left * TWIP;
	for (c = 0; c < t->cols; c++)
		w += t->width[c] * TWIP;
	return (text_wide() - w) / (t->align == 1 ? 2 : 1);
}

/* the column of paragraph i */
static void column(const struct para *p, int *x, int *w)
{
	const struct table *t;
	int c;

	*x = 0;
	*w = text_wide();
	if (!p->tbl)
		return;
	t = tables[p->tbl];
	*x = table_x(t) + t->padx * TWIP;
	for (c = 0; c < p->col; c++)
		*x += t->width[c] * TWIP;
	*w = -2 * t->padx * TWIP;
	for (c = p->col; c < p->col + CELL(t, p->row, p->col).cs && c < t->cols; c++)
		*w += t->width[c] * TWIP;
	if (*w < 200 * TWIP)
		*w = 200 * TWIP;
}

void lay(void (*progress)(int percent))
{
	static int wide;
	struct story *s = &story[BODY];
	int i, first = -1, last = -1, high = H, count = 0, k, a, b;

	hf_lay(HEADER, 1);
	hf_lay(FOOTER, 1);
	H = text_high();
	if (H != high || text_wide() != wide)
		all_new = 1;
	wide = text_wide();
	/*
	 * Only what was touched is looked at, or each letter typed would take
	 * longer the longer the document is.
	 */
	a = all_new ? 0 : touched_a > 0 ? touched_a - 1 : 0;
	b = all_new || touched_b >= s->n ? s->n : touched_b + 1;
	for (i = a; i < b && !numbers_new; i++)
		if (s->p[i]->par != s->p[i]->counted &&
		    (pars[s->p[i]->par].list == N_NUMBER ||
		     pars[s->p[i]->counted].list == N_NUMBER))
			numbers_new = 1;
	if (all_new || numbers_new) {
		count_lists(s);
		a = 0;
		b = s->n;
	}
	numbers_new = 0;
	for (i = a; i < b; i++) {
		struct para *p = s->p[i];
		int x, w;

		if (all_new)
			p->had = 0;
		p->counted = p->par;
		if (p->laid && !p->tbl && !all_new && p->colw == text_wide() && p->had)
			continue;
		column(p, &x, &w);
		if (p->laid && p->colw == w && p->colx == x && p->had)
			continue;
		if (first < 0)
			first = i;
		last = i;
		if (!p->laid || p->colw != w) {
			p->fpage = p->nl && p->had ? p->l[0].page + 1 : 1;
			para_lay(p, x, w);
			if (progress && !(++count & 63))
				progress((int)((long long)i * 100 / s->n));
		}
		p->colx = x;
	}
	if (touched_b >= 0) {
		/* the end of the table above it may have been taken away */
		if (touched_a > 0 && touched_a <= s->n && s->p[touched_a - 1]->tbl)
			touched_a--;
		if (first < 0 || touched_a < first)
			first = touched_a;
		if (touched_b > last)
			last = touched_b;
	}
	touched_a = 1 << 30;
	touched_b = -1;
	if (first < 0) {
		lay_from = 1;
		lay_to = 0;
		return;
	}
	lay_serial++;
	flow(s, all_new ? 0 : first, last);
	if (all_new) {
		lay_from = 0;
		lay_to = 0x7fffffff;
	}
	all_new = 0;
	/* page numbers in the text itself */
	for (i = 1; i < nobjs && objs[i].kind != O_PAGE && objs[i].kind != O_PAGES; i++)
		;
	if (i >= nobjs)
		return;
	for (i = 0; i < s->n; i++) {
		struct para *p = s->p[i];

		for (k = 0; k < p->nr; k++) {
			int o = looks[p->r[k].look].obj;

			if (o && (objs[o].kind == O_PAGE || objs[o].kind == O_PAGES) &&
			    p->fpage != p->l[0].page + 1) {
				struct line *l = xalloc(p->nl * sizeof(*l));
				int n = p->nl;

				memcpy(l, p->l, n * sizeof(*l));
				p->fpage = l[0].page + 1;
				para_lay(p, p->colx, p->colw);
				for (k = 0; k < p->nl; k++) {
					p->l[k].page = l[k < n ? k : n - 1].page;
					p->l[k].y = l[k < n ? k : n - 1].y;
				}
				p->had = 1;
				free(l);
				break;
			}
		}
	}
}
