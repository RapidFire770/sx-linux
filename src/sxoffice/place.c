/*
 * place.c - where the letters of a line stand on the screen (place.h). The
 * layout is made for paper; on the screen a word starts at the pixel nearest
 * to its place, and its letters keep the widths that their pictures were
 * made for, or the text would look uneven.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include "place.h"

int px_mul, text_x;
struct ink ink[MAXINK];
int ninks;
struct placed ln;

static int at_x(int x)
{
	return px(ln.x0 + x) + text_x;
}

/*
 * A piece's letters: their places, and what has to be drawn. The layout says
 * where the piece begins and ends, in very small units; the letters are whole
 * pixels wide, so what is over or missing goes to the spaces, evenly, and to
 * the letters themselves only when the spaces would get too narrow to be seen.
 *
 * Small bold letters are up to a fifth wider in whole pixels than on paper.
 * Where the line ends before the column does it may get longer instead
 * (ln.spare), or its words would run into each other.
 */
static void letters(const struct piece *q)
{
	struct pixfont *f = pix_get(q->f->family, q->f->style, ppem_of(q->size));
	int own = q->from >= 0 && q->s == q->p->s + q->from;
	int colour = q->look->colour == NO_COLOUR ? 0 : colour_of(q->look->colour);
	int foot = ln.foot - px(q->rise), k, i, n = 0, x = at_x(q->x[0]);
	int room = at_x(q->x[q->n]) - x, wide = 0, spaces = 0, rest, least, off = 0, soff = 0, d;
	short adv[MAXLINE];
	struct glyph g;

	pix_glyph(f, ' ', &g);
	least = g.adv > 5 ? g.adv - 2 : g.adv > 3 ? g.adv - 1 : g.adv;
	for (k = 0; k < q->n; k = i, n++) {
		i = k;
		pix_glyph(f, u16_get(q->s, q->n, &i), &g);
		if (q->s[k] == ' ' || q->s[k] == 0xA0) {
			spaces++;
			adv[n] = 0;
		} else {
			adv[n] = g.adv;
			wide += g.adv;
		}
	}
	d = wide + spaces * least - room;
	if (ln.asks) {
		if (d > 0 && q->from >= 0)
			ln.more += d;
		return;
	}
	x += ln.more;
	if (d > ln.spare - ln.more)
		d = ln.spare - ln.more;
	if (d > 0 && q->from >= 0) {
		ln.more += d;
		room += d;
	}
	rest = room - wide;			/* for the spaces */
	if (spaces && rest < spaces * least) {
		off = rest - spaces * least;	/* the letters stand closer */
		if (off < -(n - spaces) / 2)
			off = -(n - spaces) / 2;
		rest -= off;
	} else if (!spaces && (rest < -1 || rest > 2)) {
		off = rest;
	}
	for (k = n = wide = 0; k < q->n; k = i, n++) {
		int c, here = x + wide + soff;

		i = k;
		c = u16_get(q->s, q->n, &i);
		if (off)
			here += off * n / q->n;
		if (own) {
			ln.place[q->from + k - ln.from] = here;
			if (i > k + 1)
				ln.place[q->from + k + 1 - ln.from] = here;
		}
		if (!adv[n] && (c == ' ' || c == 0xA0)) {
			soff += rest / spaces;
			rest -= rest / spaces;
			spaces--;
			continue;
		}
		wide += adv[n];
		if (ln.draw && ninks < MAXINK) {
			struct ink *o = &ink[ninks++];
			int l = q->from < 0 ? -1 : q->from + (own ? k : 0);

			o->x = here;
			o->foot = foot;
			o->f = f;
			o->c = c;
			o->hi = c >> 16;
			o->colour = l >= ln.sel0 && l < ln.sel1 ? SELECTED : colour;
		}
	}
}

static void piece(const struct piece *q)
{
	int x = at_x(q->x[0]) + ln.more;

	if (ln.asks) {
		if (q->kind == PC_TEXT)
			letters(q);
		return;
	}
	if (q->kind == PC_TEXT) {
		if (q->from >= 0)
			ln.place[q->from - ln.from] = x;
		letters(q);
		return;
	}
	ln.place[q->from - ln.from] = x;
	if (q->kind == PC_TAB && q->lead && ln.draw) {
		struct pixfont *f = pix_get(q->f->family, q->f->style,
					    ppem_of(q->size));
		struct glyph g;
		int w, k, end = at_x(q->x[1]);

		pix_glyph(f, '.', &g);
		w = g.adv * 3 / 2 + 1;
		for (k = (x / w + 1) * w; k + w <= end && ninks < MAXINK; k += w) {
			struct ink *o = &ink[ninks++];

			o->x = k;
			o->foot = ln.foot;
			o->f = f;
			o->c = '.';
			o->hi = 0;
			o->colour = 0;
		}
	}
}

void place_line(struct story *s, int i, int l, int x, int top, int draw,
		struct pos a, struct pos b)
{
	struct para *p = s->p[i];
	const struct line *q = &p->l[l];
	int o[MAXLINE + 1], n, k;

	ln.p = p;
	ln.x0 = x;
	ln.top = top;
	ln.high = down(q->h);
	ln.foot = top + px(q->up);
	ln.from = q->from;
	ln.n = line_len(p, l);
	ln.draw = draw;
	ln.sel0 = ln.sel1 = 0;
	if (pos_cmp(a, b)) {
		if (pos_cmp(a, b) > 0) {
			struct pos t = a;

			a = b;
			b = t;
		}
		if (i >= a.p && i <= b.p) {
			ln.sel0 = i == a.p ? a.i : 0;
			ln.sel1 = i == b.p ? b.i : p->n + 1;
			if (ln.sel0 < q->from)
				ln.sel0 = q->from;
			if (ln.sel1 > q->from + ln.n + (l == p->nl - 1))
				ln.sel1 = q->from + ln.n + (l == p->nl - 1);
			if (ln.sel1 < ln.sel0)
				ln.sel1 = ln.sel0;
		}
	}
	ninks = 0;
	n = line_x(p, l, o);
	/* a line's break has no piece of its own */
	for (k = 0; k < n; k++)
		ln.place[k] = at_x(o[k]);
	/* a line that is as long as its column, or has places to keep to, stays */
	ln.more = ln.spare = ln.asks = 0;
	for (k = 0; k < n && p->s[q->from + k] != '\t'; k++)
		;
	if (k == n && !q->gaps) {
		const struct par *w = &pars[p->par];
		int spare = px(p->colw - w->right * TWIP - q->w) - (w->align == A_CENTRE ||
			w->align == A_RIGHT ? px(w->left * TWIP) : px(q->x)), left = 0;

		if (spare > 0 && (w->align == A_CENTRE || w->align == A_RIGHT)) {
			ln.asks = 1;
			line_pieces(p, l, piece);
			ln.asks = 0;
			if (ln.more > spare)
				ln.more = spare;
			spare = ln.more;
			left = w->align == A_CENTRE ? spare / 2 : spare;
		}
		ln.more = -left;
		ln.spare = spare > 0 ? spare - left : 0;
	}
	line_pieces(p, l, piece);
	ln.place[ln.n] = at_x(o[n]) + ln.more;
	/* the sign at a paragraph's end, only seen when it is selected */
	ln.place[ln.n + 1] = ln.place[ln.n] + 5;
}
