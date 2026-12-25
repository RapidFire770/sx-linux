/*
 * place.c - where the letters of a line stand on the screen (place.h). The
 * layout is made for paper. Big smooth letters stand where they do there; crisp
 * and small smooth ones are whole pixels wide, and spread() evens out the
 * difference.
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

/* a piece's place in quarters of a pixel */
static int at_x4(int x)
{
	return (int)(((long long)(ln.x0 + x) * px_mul + (1 << 25)) >> 26) + 4 * text_x;
}

/* the letters' height on the screen in 16ths of a pixel */
static int em16_of(int size)
{
	return (int)(((long long)size * (PT / 2) * px_mul + (1 << 23)) >> 24);
}

/* the ready pictures for a piece */
static struct pixfont *crisp(const struct piece *q)
{
	static struct { int family, style, em16, ppem; } had[8];
	int em16 = em16_of(q->size), k = (q->size ^ q->f->family * 3 ^ q->f->style) & 7;

	if (had[k].family != q->f->family || had[k].style != q->f->style ||
	    had[k].em16 != em16) {
		had[k].ppem = pix_fit(q->f->family, q->f->style, em16);
		had[k].family = q->f->family;
		had[k].style = q->f->style;
		had[k].em16 = em16;
	}
	return pix_get(q->f->family, q->f->style, had[k].ppem);
}

static struct pixfont *letters_of(const struct piece *q)
{
	return smooth_text ? pix_smooth(q->f->family, q->f->style, em16_of(q->size)) : crisp(q);
}

static int back_of(const struct piece *q)
{
	return q->look->back == NO_COLOUR ? NO_BACK : colour_of(q->look->back);
}

static int colour_at(const struct piece *q, int k, int own)
{
	int l = q->from < 0 ? -1 : q->from + (own ? k : 0);

	return l >= ln.sel0 && l < ln.sel1 ? SELECTED :
		q->look->colour == NO_COLOUR ? 0 : colour_of(q->look->colour);
}

/*
 * Big smooth letters stand where they do on paper, to a quarter of a pixel. No
 * rounding adds up, so there is nothing to even out.
 */
static void smooth(const struct piece *q, struct pixfont *f)
{
	int own = q->from >= 0 && q->s == q->p->s + q->from;
	int foot = ln.foot - px(q->rise), k, i, back = back_of(q);

	for (k = 0; k < q->n; k = i) {
		int c, x = at_x4(q->x[k]);

		i = k;
		c = u16_get(q->s, q->n, &i);
		if (own) {
			ln.place[q->from + k - ln.from] = (x + 2) >> 2;
			if (i > k + 1)
				ln.place[q->from + k + 1 - ln.from] = (x + 2) >> 2;
		}
		if (c == ' ' || c == 0xA0)
			continue;
		if (ln.draw && ninks < MAXINK) {
			struct ink *o = &ink[ninks++];

			o->x = x >> 2;
			o->quarter = x & 3;
			o->foot = foot;
			o->f = f;
			o->c = c;
			o->hi = c >> 16;
			o->colour = colour_at(q, k, own);
			o->back = back;
		}
	}
}

/*
 * Crisp letters, and small smooth ones, are whole pixels wide, so a text on
 * the screen is never as long as on paper. The layout says where it begins and
 * ends, and what is over or missing goes to the spaces, evenly, for everything between two tabs at
 * once, whatever fonts are in it. Letters that would touch get a dot between
 * them, which the spaces have to do without, too. Only when these would get too
 * narrow to be seen do the letters stand closer, those with room first.
 *
 * So the letters are collected here first (box[]), and spread() gives them
 * their places.
 */
static struct box {
	struct pixfont *f;
	int c;
	short adv;			/* a space: the least it can do with */
	short full;			/* and what it has by itself */
	short foot;
	short at;			/* its place in ln.place, or -1 */
	uchar space, two, colour, back;
	uchar loose;			/* white enough behind it for one dot less */
} box[MAXINK];
static int nbox, box_x0, box_x1;	/* on paper, PT */
static int box_ends;			/* the spaces after them don't count */
static int box_free;			/* a space may be as wide as this, or 0 */

static void collect(const struct piece *q)
{
	struct pixfont *f = letters_of(q);
	int own = q->from >= 0 && q->s == q->p->s + q->from;
	int foot = ln.foot - px(q->rise), k, i, back = back_of(q);
	int space = q->from < 0 ? 0 : look_space(q->look);
	int seen = pix_space(f);
	struct glyph g;

	if (!nbox)
		box_x0 = box_x1 = q->x[0];
	for (k = 0; k < q->n && nbox < MAXINK; k = i) {
		struct box *o = &box[nbox++];

		i = k;
		o->c = u16_get(q->s, q->n, &i);
		o->f = f;
		o->foot = foot;
		o->at = own || (!k && q->from >= 0) ? q->from + k - ln.from : -1;
		o->two = i > k + 1;
		o->space = o->c == ' ' || o->c == 0xA0;
		o->colour = colour_at(q, k, own);
		o->back = back;
		pix_glyph(f, o->c, &g);
		if (space && g.adv) {		/* the same for all: the rest goes
						 * to the spaces */
			g.adv += px(space);
			if (g.adv < 1)
				g.adv = 1;
		}
		o->loose = 0;
		if (nbox > 1 && !px(space) && o[-1].f == f) {
			/* letters that stand beside each other don't touch */
			int gap = pix_gap(f, o[-1].c, o->c);

			if (!gap)
				o[-1].full = ++o[-1].adv;
			o[-1].loose = gap > 1;
		}
		o->adv = o->full = g.adv;
		if (o->space) {
			o->adv = g.adv > 5 ? g.adv - 2 : g.adv > 3 ? g.adv - 1 : g.adv;
			if (o->full < seen)
				o->full = seen;
			if (box_free < g.adv + g.adv / 2 + 1)
				box_free = g.adv + g.adv / 2 + 1;
		} else {
			box_ends = nbox;
			box_x1 = q->x[i];
		}
	}
}

/* Takes so many dots from between letters that have some to spare, evenly;
 * returns how many it found. */
static int closer(int want)
{
	int k, all = 0, sum = 0;

	for (k = 0; k < box_ends - 1; k++)
		all += box[k].loose;
	if (want > all)
		want = all;
	for (k = 0; k < box_ends - 1 && want; k++)
		if (box[k].loose && (sum += want) >= all) {
			sum -= all;
			box[k].adv--;
		}
	return want;
}

/*
 * What has been collected gets its places. fixed: it has to end where it does
 * on paper, as in a line that fills its column; spare: it may get so many
 * pixels longer, before its spaces get narrow; move: of what it is longer or shorter, so many halves go to
 * its left (0 it begins where it should, 1 it is in the middle, 2 it ends).
 */
static void spread(int fixed, int spare, int move)
{
	int x = at_x(box_x0), room = at_x(box_x1) - x, wide = 0, gap = 0, k;
	int spaces = 0, off = 0, each = 0, narrow = 0, rest, letters;

	if (!nbox)
		return;
	for (k = 0; k < box_ends; k++)
		if (box[k].space) {
			gap += box[k].adv;
			narrow += box[k].full - box[k].adv;
			spaces++;
		} else {
			wide += box[k].adv;
		}
	letters = box_ends - spaces;
	rest = room - wide - gap;		/* more for the spaces */
	if (rest < (spare ? narrow : 0)) {
		int d = narrow - rest < spare ? narrow - rest : spare;

		rest += d;
		x -= d * move / 2;
		if (rest < 0) {			/* the letters stand closer */
			rest += closer(-rest);
			off = -rest < letters / 2 ? rest : -(letters / 2);
			rest = 0;
		}
	} else if (!spaces) {
		x += rest * move / 2;
		rest = 0;
	} else if (!fixed && rest > spaces * box_free - gap) {
		int d = rest - (spaces * box_free - gap);

		if (spaces * box_free < gap)
			d = rest;
		x += d * move / 2;
		rest -= d;
	}
	for (k = 0; k < nbox; k++) {
		struct box *q = &box[k];
		int here = x + (off ? off * (k < box_ends ? k : box_ends) / box_ends : 0);

		if (q->at >= 0) {
			ln.place[q->at] = here;
			if (q->two)
				ln.place[q->at + 1] = here;
		}
		if (k >= box_ends) {
			x += q->full;
			continue;
		}
		x += q->adv;
		if (q->space) {
			each = rest / spaces--;
			rest -= each;
			x += each;
			continue;
		}
		if (ln.draw && ninks < MAXINK) {
			struct ink *o = &ink[ninks++];

			o->x = here;
			o->quarter = 0;
			o->foot = q->foot;
			o->f = q->f;
			o->c = q->c;
			o->hi = q->c >> 16;
			o->colour = q->colour;
			o->back = q->back;
		}
	}
	ln.end = x + off;
	nbox = box_ends = box_free = 0;
}

static int after;			/* what stands before the next letters */
enum { AT_START, AT_LABEL, AT_TAB, AT_LEAD };

static void dots(const struct piece *q, int x)
{
	int w, k, end = at_x(q->x[1]);
	struct pixfont *f = letters_of(q);
	struct glyph g;

	if (!pix_whole(f)) {
		w = px(face_width(q->f, '.')) * 3 / 2 + 1;
	} else {
		pix_glyph(f, '.', &g);
		w = g.adv * 3 / 2 + 1;
	}
	for (k = (x / w + 1) * w; k + w <= end && ninks < MAXINK; k += w) {
		struct ink *o = &ink[ninks++];

		o->x = k;
		o->quarter = 0;
		o->foot = ln.foot;
		o->f = f;
		o->c = '.';
		o->hi = 0;
		o->colour = 0;
		o->back = NO_BACK;
	}
}

static void piece(const struct piece *q)
{
	if (q->kind == PC_TEXT) {
		struct pixfont *l = letters_of(q);

		if (!pix_whole(l)) {
			/* where it is on paper; what is before it ends there */
			if (nbox)
				spread(1, 0, 0);
			after = AT_TAB;
		}
		if (q->from >= 0)
			ln.place[q->from - ln.from] = at_x(q->x[0]);
		if (!pix_whole(l)) {
			smooth(q, l);
			return;
		}
		collect(q);
		if (q->from < 0)		/* a bullet or a number */
			spread(0, 0, 0);
		return;
	}
	if (nbox)
		spread(q->kind != PC_TAB || ln.fixed, 0, after == AT_LEAD ? 2 : 0);
	ln.place[q->from - ln.from] = at_x(q->x[0]);
	if (q->kind == PC_TAB) {
		after = q->lead ? AT_LEAD : AT_TAB;
		if (q->lead && ln.draw)
			dots(q, at_x(q->x[0]));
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
	ln.end = at_x(o[n]);
	ln.fixed = q->gaps != 0;
	after = AT_START;
	line_pieces(p, l, piece);
	if (nbox) {
		const struct par *w = &pars[p->par];
		int move = 0, spare = 0;

		if (after == AT_LEAD) {
			move = 2;
		} else if (after == AT_START && !ln.fixed) {
			/* a line that ends before its column does may get longer */
			move = w->align == A_CENTRE ? 1 : w->align == A_RIGHT ? 2 : 0;
			spare = px(p->colw - w->right * TWIP - q->w) -
				px(move ? w->left * TWIP : q->x);
			if (spare < 0)
				spare = 0;
		}
		spread(ln.fixed, spare, move);
	}
	ln.place[ln.n] = ln.end;
	/* the sign at a paragraph's end, only seen when it is selected */
	ln.place[ln.n + 1] = ln.place[ln.n] + 5;
}
