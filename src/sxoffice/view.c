/*
 * view.c - the document on the screen (view.h).
 *
 * There are two ways to see it. The usual one leaves out the paper's
 * margins, so that the text fills the window, with a thin line where a page
 * ends; the other one shows sheets of paper. Both have all pages one under
 * the other, a page always as high as the next one, so its place needs no
 * looking for. A header or a footer is edited on its own: then the view shows
 * only that.
 *
 * What is in sight is a row of items: a line of text, a table's line, a
 * ground, each with its place and a sum over all that decides its looks
 * (gather()). After every change of any kind view_update() makes the row again
 * and compares it with the last one. What isn't in both is painted, and lines
 * that only moved are copied. So nothing else has to know what a change does
 * to the screen, and typing a letter costs one line.
 *
 * A line of text is put together here, a bit a pixel, from the ready
 * pictures of its letters, and goes to the display server in one piece, one
 * for each colour. The layout is made for paper; on the screen a word starts
 * at the pixel nearest to its place, and its letters keep the widths that
 * their pictures were made for, or the text would look uneven.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "nano-X.h"
#include "view.h"

struct ui *view;
struct pos caret, mark;
int caret_end;
int view_paper, view_zoom, view_scale = 100;

#define EDGE	8			/* beside the text, and around a sheet */
#define GAP	9			/* between two pages */
#define STRIP	24			/* over a header or a footer */

static int dpi = 96, mul;		/* mul: from PT to pixels, times 2^28 */
static int text_x, sheet_x, pitch, all_w, all_h;
static GR_GC_ID gc;

static inline int px(int u)
{
	return (int)(((long long)u * mul + (1 << 27)) >> 28);
}

/* A line's height, rounded down: wherever it stands, it doesn't reach into the
 * row where the next one begins, and it is the same after it moved. */
static int down(int u)
{
	return (int)((long long)u * mul >> 28);
}

static int pt(int pixels)
{
	return (int)((long long)pixels * INCH / dpi);
}

/* the top of the text of a page */
static int top_of(int pg)
{
	if (cur != BODY)
		return STRIP;
	return view_paper ? EDGE + pg * pitch + px(text_top()) : 6 + pg * pitch;
}

int view_high(void)
{
	return ui_height_of(view) - 4 - (all_w > ui_width_of(view) - 20 ? 16 : 0);
}

static unsigned zoomed;			/* another one after each measure() */

static void measure(void)
{
	int room = ui_width_of(view) - 4 - 16, wide = text_wide(), pages;

	zoomed++;
	if (view_zoom) {
		dpi = 96 * view_zoom / 100;
	} else {
		int all = view_paper && cur == BODY ? page.w * TWIP : wide;

		dpi = (int)((long long)(room - 2 * EDGE) * INCH / all);
		if (dpi < 60)
			dpi = 60;
		if (dpi > 144)
			dpi = 144;
	}
	view_scale = (dpi * 100 + 48) / 96;
	mul = (int)(((long long)dpi << 28) / INCH);
	pages = cur == BODY ? npages : 1;
	if (view_paper && cur == BODY) {
		int w = px(page.w * TWIP);

		sheet_x = w + 2 * EDGE < room ? (room - w) / 2 : EDGE;
		text_x = sheet_x + px(page.left * TWIP);
		pitch = px(page.h * TWIP) + GAP;
		all_w = w + 2 * EDGE;
	} else {
		int w = px(wide);

		text_x = w + 2 * EDGE < room ? (room - w) / 2 : EDGE;
		pitch = px(text_high()) + GAP;
		all_w = w + 2 * EDGE;
	}
	all_h = cur == BODY ? pages * pitch + (view_paper ? EDGE : 0) :
		STRIP + px(hf_lay(cur, 1)) + 40;
	if (all_w < room)
		all_w = room;
	ui_extent(view, all_w, all_h);
}

/* ---------- a line's letters ---------- */

struct ink {
	short x;
	uchar colour;			/* of the 16, or SELECTED */
	u16 c;				/* low half of a letter past 0xFFFF: see hi */
	u16 hi;
	short foot;
	struct pixfont *f;
};
#define SELECTED	16
#define MAXINK		(MAXLINE + 70)
static struct ink ink[MAXINK];
static int ninks;

static struct {				/* the line that is worked out */
	struct para *p;
	int x0;				/* its column's left edge */
	int top, high, foot;
	int from, n;
	int sel0, sel1;			/* letters of the paragraph */
	int place[MAXLINE + 2];		/* where each letter begins */
	int draw;
	int grounds;			/* something was drawn under it */
	int spare;			/* pixels it may get wider by, see letters() */
	int more;			/* how many it is wider so far */
	int asks;			/* only find out how many it wants */
} ln;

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
	struct pixfont *f = pix_get(q->f->family, q->f->style, (q->size * dpi + 72) / 144);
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
					    (q->size * dpi + 72) / 144);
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

/* where the letters of line l stand; draw: and what is to be drawn */
static void work_out(struct story *s, int i, int l, int x, int top, int draw)
{
	struct para *p = s->p[i];
	const struct line *q = &p->l[l];
	struct pos a = caret, b = mark;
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
	if (s == &ST && pos_cmp(a, b)) {
		if (pos_cmp(a, b) > 0) {
			a = mark;
			b = caret;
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

/* ---------- drawing ---------- */

/* the part that is painted, in the canvas's picture */
static int ax, ay, aw, ah;
static int scx, scy;			/* what is at the window's corner */
static int over;			/* lines under one another touch */

static GR_COLOR rgb(int c)
{
	int v = rgb_of[c];

	return GR_RGB(v >> 16, v >> 8 & 255, v & 255);
}

/* a box of one of ui_fill()'s colours, only in the part that is painted */
static void fill(int c, int x, int y, int w, int h)
{
	int x1 = x + w, y1 = y + h;

	if (x < ax)
		x = ax;
	if (y < ay)
		y = ay;
	if (x1 > ax + aw)
		x1 = ax + aw;
	if (y1 > ay + ah)
		y1 = ay + ah;
	if (x < x1 && y < y1)
		ui_fill(view, c, x, y, x1 - x, y1 - y);
}

static u16 *bits;
static int bits_cap;

/* the letters of one colour; solid: with the ground, one colour too */
static void blot(int colour, int solid)
{
	int x0 = 1 << 30, x1 = -(1 << 30), i, words, r;
	int y0 = ln.top - over, high = ln.high + 2 * over;
	struct glyph g;

	for (i = 0; i < ninks; i++) {
		struct ink *o = &ink[i];

		if (o->colour != colour)
			continue;
		pix_glyph(o->f, o->c | o->hi << 16, &g);
		if (o->x + g.left < x0)
			x0 = o->x + g.left;
		if (o->x + g.left + g.w > x1)
			x1 = o->x + g.left + g.w;
	}
	if (x0 < scx - 200)
		x0 = scx - 200;
	if (x1 > scx + 900)
		x1 = scx + 900;
	if (x0 >= x1 || high < 1)
		return;
	words = (x1 - x0 + 15) >> 4;
	if (words * high + 1 > bits_cap) {
		bits_cap = words * high + 1;
		bits = xrealloc(bits, bits_cap * sizeof(*bits));
	}
	memset(bits, 0, words * high * sizeof(*bits));
	for (i = 0; i < ninks; i++) {
		struct ink *o = &ink[i];
		const uchar *s;
		int x, y, wide, sh, a, b;
		u16 *d;

		if (o->colour != colour)
			continue;
		pix_glyph(o->f, o->c | o->hi << 16, &g);
		x = o->x + g.left - x0;
		y = o->foot - g.top - y0;
		if (x < 0 || x + g.w > x1 - x0)
			continue;
		wide = (g.w + 7) >> 3;
		s = g.bits;
		a = 0;
		b = g.h;
		if (y < 0)
			a = -y;
		if (y + b > high)
			b = high - y;
		s += a * wide;
		d = bits + (y + a) * words + (x >> 4);
		sh = x & 15;
		if (wide <= 2) {
			for (r = a; r < b; r++, d += words, s += wide) {
				u32 v = (u32)(s[0] << 8 | (wide == 2 ? s[1] : 0)) << 16 >> sh;

				d[0] |= v >> 16;
				if ((u16)v)
					d[1] |= v;
			}
		} else {
			for (r = a; r < b; r++, d += words, s += wide) {
				int k;

				for (k = 0; k < wide; k += 2) {
					u32 v = (u32)(s[k] << 8 | (k + 1 < wide ? s[k + 1] : 0))
						<< 16 >> sh;

					d[k >> 1] |= v >> 16;
					if ((u16)v)
						d[(k >> 1) + 1] |= v;
				}
			}
		}
	}
	GrSetGCForeground(gc, colour == SELECTED ? GrGetSysColor(GR_COLOR_ACTIVECAPTIONTEXT) :
			  rgb(colour));
	GrSetGCUseBackground(gc, solid >= 0);
	if (solid >= 0)
		GrSetGCBackground(gc, rgb(solid));
	GrBitmap(ui_window_id(view), gc, x0 - scx, y0 - scy, x1 - x0, high, bits);
	GrSetGCUseBackground(gc, GR_FALSE);	/* the library's GC */
}

static int ground_of(const struct para *p)
{
	int c = pars[p->par].back;

	if (c == NO_COLOUR && p->tbl)
		c = CELL(tables[p->tbl], p->row, p->col).back;
	return c == NO_COLOUR ? 15 : colour_of(c);
}

/* the colours behind letters, lines through and under them, pictures */
static int pass;

static void extras(const struct piece *q)
{
	const struct look *l = q->look;
	int n = q->from < 0 ? 0 : q->s == q->p->s + q->from ? q->n : 1;
	int a = q->from - ln.from, x0, x1, c, foot, thick;

	if (!n)
		return;
	x0 = ln.place[a];
	x1 = ln.place[a + n];
	if (!pass) {
		if (l->back != NO_COLOUR) {
			fill(colour_of(l->back), x0, ln.top, x1 - x0, ln.high);
			ln.grounds = 1;
		}
		return;
	}
	c = l->colour == NO_COLOUR ? 0 : colour_of(l->colour);
	if (q->from >= ln.sel0 && q->from < ln.sel1)
		c = UI_SELECT_TEXT;
	if (q->kind == PC_PICT) {
		int w = px(q->obj->w * TWIP), h = px(q->obj->h * TWIP), top = ln.foot - h;
		int r0 = ay > top ? ay - top : 0, r1 = ay + ah < top + h ? ay + ah - top : h;
		const uchar *d;

		if (r0 >= r1 || w < 1)
			return;
		d = q->obj->pict ? pict_pixels(q->obj->pict, w, h) : NULL;
		if (d) {
			ui_pixels(view, x0, top + r0, w, r1 - r0, d + (long)r0 * w);
		} else {
			fill(UI_FACE, x0, top, w, h);
			ui_frame(view, UI_GREY, x0, top, w, h);
		}
		if (q->from >= ln.sel0 && q->from < ln.sel1) {
			ui_frame(view, UI_SELECT, x0, top, w, h);
			ui_frame(view, UI_SELECT, x0 + 1, top + 1, w - 2, h - 2);
		}
		return;
	}
	if (!l->under && !l->strike)
		return;
	foot = ln.foot - px(q->rise);
	thick = (q->size * dpi + 72) / 144 / 16;
	if (thick < 1)
		thick = 1;
	if (l->under) {
		int y = foot + (thick > 1 ? 2 : 1);

		if (y + thick > ln.top + ln.high)
			y = ln.top + ln.high - thick;
		fill(c, x0, y, x1 - x0, thick);
	}
	if (l->strike)
		fill(c, x0, foot - (q->size * dpi + 72) / 144 * 3 / 10, x1 - x0, thick);
}

/* anything but letters in it? */
static int plain(const struct para *p, int from, int n)
{
	int k, at = 0;

	for (k = 0; k < p->nr && at < from + n; at += p->r[k++].n)
		if (at + p->r[k].n > from) {
			const struct look *l = &looks[p->r[k].look];

			if (l->back != NO_COLOUR || l->under || l->strike || l->obj)
				return 0;
		}
	return 1;
}

static int origin;			/* the top of the page's text */

static void draw_line(struct story *s, int i, int l, int x, int y)
{
	struct para *p = s->p[i];
	int top = origin + px(y), high = down(p->l[l].h), sp = pars[p->par].line, k, c, only;
	int rx = ax, ry = ay, rw = aw, rh = ah;
	unsigned done = 0;

	over = sp < 0 || sp < 100 ? high / 3 + 1 : 0;
	if (top + high + over <= ay || top - over >= ay + ah)
		return;
	work_out(s, i, l, x, top, 1);
	ln.grounds = 0;
	/* the letters are drawn as a whole, so what is under them must be too */
	ax = scx;
	aw = 1000;
	ay = top - over;
	ah = high + 2 * over + 2;
	only = plain(p, ln.from, ln.n);
	if (!only) {
		pass = 0;
		line_pieces(p, l, extras);
	}
	if (ln.sel0 < ln.sel1) {
		int x0 = ln.place[ln.sel0 - ln.from], x1 = ln.place[ln.sel1 - ln.from];

		/* down to the next line, so that there are no gaps */
		fill(UI_SELECT, x0, top, x1 - x0, origin + px(y + p->l[l].h) - top);
		ln.grounds = 1;
	}
	c = ground_of(p);
	for (k = 0; k < ninks; k++)
		if (!(done >> ink[k].colour & 1)) {
			blot(ink[k].colour, done || ln.grounds || over ? -1 : c);
			done |= 1u << ink[k].colour;
		}
	if (!only) {
		pass = 1;
		line_pieces(p, l, extras);
	}
	over = 0;
	ax = rx;
	ay = ry;
	aw = rw;
	ah = rh;
}

static void draw_box(int x, int y, int w, int h, int c)
{
	int x0 = text_x + px(x), y0 = origin + px(y);

	fill(colour_of(c), x0, y0, text_x + px(x + w) - x0, origin + px(y + h) - y0);
}

static void draw_rule(int x0, int y0, int x1, int y1)
{
	int x = text_x + px(x0), y = origin + px(y0);

	fill(UI_BLACK, x, y, text_x + px(x1) - x + 1, origin + px(y1) - y + 1);
}

static const struct pencil brush = { draw_box, draw_rule, draw_line };

/* ---------- which pages, and what stands on them ---------- */

/* the header and the footer of page pg, on paper */
static void head_foot(int pg, int y0, int y1, const struct pencil *d)
{
	int st, top = EDGE + pg * pitch;

	if (!view_paper || cur != BODY || (page.titlepage && !pg))
		return;
	for (st = HEADER; st <= FOOTER; st++) {
		int high;

		if (!story[st].n)
			continue;
		high = hf_lay(st, pg + 1);
		origin = top + px(hf_top(st));
		if (origin <= y1 && origin + px(high) >= y0)
			show(st, 0, pt(y0 - origin) - PT, pt(y1 - origin) + PT, d);
	}
}

/* everything between the heights y0 and y1 */
static void pages(int y0, int y1, const struct pencil *d)
{
	int pg, last;

	if (cur != BODY) {
		origin = STRIP;
		show(cur, 0, pt(y0 - origin) - PT, pt(y1 - origin) + PT, d);
		return;
	}
	pg = y0 / pitch;
	last = y1 / pitch;
	if (pg < 0)
		pg = 0;
	for (; pg <= last && pg < npages; pg++) {
		head_foot(pg, y0, y1, d);
		origin = top_of(pg);
		show(BODY, pg, pt(y0 - origin) - PT, pt(y1 - origin) + PT, d);
	}
}

/* ---------- the caret ---------- */

static struct {
	int on, x, y, h;		/* on: it is on the screen */
	int beats;			/* it stops blinking after a while */
} beam;

#ifdef MONKEY				/* tests/sxoffice compares pictures */
#define REST	0
#else
#define REST	60
#endif

static void beam_flip(void)
{
	GrSetGCMode(gc, GR_MODE_XOR);
	GrSetGCForeground(gc, GR_RGB(255, 255, 255));
	GrFillRect(ui_window_id(view), gc, beam.x - ui_scroll_x(view),
		   beam.y - ui_scroll_y(view), 2, beam.h);
	GrSetGCMode(gc, GR_MODE_COPY);
	beam.on = !beam.on;
}

static void beam_off(void)
{
	if (beam.on)
		beam_flip();
}

static void beam_on(void)
{
	if (beam.on || pos_cmp(caret, mark))
		return;
	view_place(&beam.x, &beam.y, &beam.h);
	beam_flip();
}

static void blink(struct ui *w)
{
	(void)w;
	if (!ui_window_id(view))
		return;
	if (++beam.beats > REST) {	/* it rests, and so does the processor */
		beam_on();
		ui_stop(blink, view);
		return;
	}
	if (beam.on)
		beam_off();
	else
		beam_on();
}

/* ---------- painting a part ---------- */

static void paint(int x, int y, int w, int h)
{
	int pg;

	beam_off();
	ax = x;
	ay = y;
	aw = w;
	ah = h;
	scx = ui_scroll_x(view);
	scy = ui_scroll_y(view);
	if (cur != BODY) {
		fill(UI_FACE, x, 0, w, STRIP - 5);
		if (y < STRIP - 5)
			ui_print(view, UI_BLACK, EDGE, 3, cur == HEADER ?
				 "The header, on top of every page. Esc: back to the document" :
				 "The footer, at the end of every page. Esc: back to the document");
		fill(UI_GREY, x, STRIP - 5, w, 1);
		fill(UI_WHITE, x, STRIP - 4, w, y + h);
	} else if (view_paper) {
		int pw = px(page.w * TWIP), ph = pitch - GAP;

		for (pg = y / pitch; pg <= (y + h) / pitch; pg++) {
			int top = EDGE + pg * pitch;

			if (pg >= npages) {
				fill(UI_FACE, x, top - (pg ? GAP - 1 : EDGE), w, y + h);
				break;
			}
			/* the frame's lower edge is in the gap */
			fill(UI_FACE, x, top - (pg ? GAP - 1 : EDGE), w, pg ? GAP - 1 : EDGE);
			fill(UI_FACE, x, top, sheet_x - x, ph + 1);
			fill(UI_FACE, sheet_x + pw, top, x + w, ph + 1);
			fill(UI_WHITE, sheet_x, top, pw, ph);
			ui_frame(view, UI_GREY, sheet_x - 1, top - 1, pw + 2, ph + 2);
		}
	} else {
		fill(UI_WHITE, x, y, w, h);
		for (pg = y / pitch; pg <= (y + h) / pitch; pg++)
			if (pg + 1 < npages)
				fill(UI_GREY, x, 6 + (pg + 1) * pitch - GAP / 2 - 1, w, 1);
	}
	pages(y, y + h, &brush);
}

/* ---------- what is in sight ---------- */

struct item {
	int x, y, w, h;
	unsigned sum;			/* 0 it is gone */
	int line;			/* a line that may be moved */
};
static struct item *items, *old;
static int nitems, items_cap, nold, old_cap;
static int items_x, items_y;		/* where the view was */
static unsigned items_lay;		/* and lay_serial */
static int items_sel;			/* and whether something was selected */

static void item(int x, int y, int w, int h, unsigned sum, int line)
{
	struct item *t;

	GROW(items, nitems, items_cap);
	t = &items[nitems++];
	t->x = x;
	t->y = y;
	t->w = w < 1 ? 1 : w;
	t->h = h < 1 ? 1 : h;
	t->sum = sum | 1;
	t->line = line;
}

static void item_box(int x, int y, int w, int h, int c)
{
	int x0 = text_x + px(x), y0 = origin + px(y);

	item(x0, y0, text_x + px(x + w) - x0, origin + px(y + h) - y0, c * 2654435761u, 0);
}

static void item_rule(int x0, int y0, int x1, int y1)
{
	int x = text_x + px(x0), y = origin + px(y0);

	item(x, y, text_x + px(x1) - x + 1, origin + px(y1) - y + 1, 77, 0);
}

#define MIX(v)	(u = (u ^ (unsigned)(v)) * 16777619u, u ^= u >> 15)

static void item_line(struct story *s, int i, int l, int x, int y)
{
	struct para *p = s->p[i];
	const struct line *q = &p->l[l];
	const struct par *w = &pars[p->par];
	int n = line_len(p, l), k, at = 0, a = 0, b = 0, left = x, wide = p->colw;
	int top = origin + px(y), high = down(q->h), sel = 0;
	unsigned u = 2166136261u;

	MIX(p->par);
	MIX(q->x);
	MIX(q->gaps ? q->w : 0);
	MIX(q->gaps);
	MIX(px(q->up));
	MIX(n);
	if (l == 0 && w->list) {
		MIX(p->r[0].look);
		MIX(p->count);
		for (k = 0; k < NLEVELS - 1; k++)
			MIX(p->over[k]);
	}
	for (k = 0; k < p->nr && at < q->from + n; at += p->r[k++].n)
		if (at + p->r[k].n > q->from) {
			int o = looks[p->r[k].look].obj;

			MIX(p->r[k].look);
			MIX(at > q->from ? at - q->from : 0);
			if (o && objs[o].kind != O_PICT) {
				MIX(p->fpage);
				MIX(npages);
			}
		}
	/* a paragraph with a tab: its place decides where the next one goes */
	for (k = 0; k < n; k++)
		MIX(p->s[q->from + k]);
	if (s == &ST && pos_cmp(caret, mark)) {
		struct pos f = caret, t = mark;

		if (pos_cmp(f, t) > 0) {
			f = mark;
			t = caret;
		}
		if (i >= f.p && i <= t.p) {
			a = i == f.p ? f.i - q->from : 0;
			b = i == t.p ? t.i - q->from : 1 << 20;
			if (a < 0)
				a = 0;
			if (b > n + 1)
				b = n + 1;
			if (b > n && l < p->nl - 1)
				b = n;
			if (a < b) {
				sel = 1;
				MIX(a);
				MIX(b);
				high = origin + px(y + q->h) - top;
			}
		}
	}
	/* what stands out to the left, or closer than the line is high */
	k = (w->first < 0 ? w->left + w->first : w->left) * TWIP;
	if (k < 0) {
		left += k;
		wide -= k;
	}
	if (q->x < 0 && q->x < k) {
		left += q->x - (k < 0 ? k : 0);
		wide -= q->x - (k < 0 ? k : 0);
	}
	if (x + q->x + q->w > left + wide)	/* a tab, or a long word */
		wide = x + q->x + q->w - left;
	if (sel && n && p->s[q->from + n - 1] == ' ') {
		int o[MAXLINE + 1];	/* selected spaces show past its end */

		k = x + o[line_x(p, l, o)] - left;
		if (k > wide)
			wide = k;
	}
	k = w->line < 100 ? down(q->h) / 3 + 1 : 0;
	if (!p->tbl && cur == BODY && w->back == NO_COLOUR && !sel && !k)
		sel = 2;
	item(text_x + px(left) - 4, top - k, px(wide) + 12, high + 2 * k, u, sel == 2);
}

static const struct pencil gatherer = { item_box, item_rule, item_line };

static void gather(void)
{
	nitems = 0;
	items_x = ui_scroll_x(view);
	items_y = ui_scroll_y(view);
	items_lay = lay_serial;
	items_sel = pos_cmp(caret, mark) != 0;
	pages(items_y, items_y + view_high(), &gatherer);
}

static void draw(struct ui *c, int x, int y, int w, int h)
{
	(void)c;
	paint(x, y, w, h);
	gather();
	beam_on();
}

/* ---------- after a change ---------- */

struct rect {
	int x0, y0, x1, y1;
};
#define MAXRECT	12
static struct rect todo[MAXRECT + 1];
static int ntodo;

static void dirty(int x, int y, int w, int h)
{
	struct rect r = { x, y, x + w, y + h };
	int i;

	if (h <= 0 || w <= 0)
		return;
	for (i = 0; i < ntodo; i++) {
		struct rect *t = &todo[i];

		if (r.y0 > t->y1 || r.y1 < t->y0 || r.x0 > t->x1 || r.x1 < t->x0)
			continue;
		if (t->x0 < r.x0) r.x0 = t->x0;
		if (t->y0 < r.y0) r.y0 = t->y0;
		if (t->x1 > r.x1) r.x1 = t->x1;
		if (t->y1 > r.y1) r.y1 = t->y1;
		todo[i] = todo[--ntodo];
		i = -1;				/* it may touch others now */
	}
	todo[ntodo++] = r;
	if (ntodo > MAXRECT) {			/* too many: all in one */
		for (i = 1; i < ntodo; i++) {
			struct rect *t = &todo[0], *q = &todo[i];

			if (q->x0 < t->x0) t->x0 = q->x0;
			if (q->y0 < t->y0) t->y0 = q->y0;
			if (q->x1 > t->x1) t->x1 = q->x1;
			if (q->y1 > t->y1) t->y1 = q->y1;
		}
		ntodo = 1;
	}
}

static int same_line(const struct item *a, const struct item *b)
{
	return a->line && b->line && a->sum == b->sum && a->x == b->x &&
		a->w == b->w && a->h == b->h;
}

/*
 * Lines that are still there, but higher or lower, are copied on the screen.
 * i and j are the first items that differ.
 */
static void move_lines(int i, int j, int y0, int y1)
{
	int a, b, k, n = 0, up, wid = ui_window_id(view);
	int o0, o1, n0, n1, x, w;

	for (b = j; b < nitems && b < j + 6 && !n; b++)
		for (a = i; a < nold && a < i + 6; a++)
			if (same_line(&old[a], &items[b]) && old[a].y != items[b].y &&
			    old[a].y >= y0 && old[a].y + old[a].h <= y1) {
				i = a;
				j = b;
				n = 1;
				break;
			}
	if (!n)
		return;
	up = items[j].y < old[i].y;
	for (n = 0; i + n < nold && j + n < nitems; n++) {
		struct item *p = &old[i + n], *q = &items[j + n];

		if (!same_line(p, q) || p->y < y0 || p->y + p->h > y1 ||
		    p->x != old[i].x || p->w != old[i].w ||
		    /* white between two of them: not over the end of a page */
		    q->y / pitch != items[j].y / pitch ||
		    (up ? q->y >= p->y : q->y <= p->y))
			break;
	}
	if (n < 2)
		return;
	x = old[i].x;
	w = old[i].w;
	o0 = old[i].y;
	n0 = items[j].y;
	for (k = 0; k < n; k++) {
		int m = up ? k : n - 1 - k;
		struct item *p = &old[i + m], *q = &items[j + m];

		GrCopyArea(wid, gc, x - scx, q->y - scy, w, q->h, wid, x - scx,
			   p->y - scy, MWROP_COPY);
	}
	o1 = old[i + n - 1].y + old[i + n - 1].h;
	n1 = items[j + n - 1].y + items[j + n - 1].h;
	/* what the lines left, and the room between two of them */
	if (up)
		dirty(x, n1, w, o1 - n1);
	else
		dirty(x, o0, w, n0 - o0);
	ax = x;
	aw = w;
	ay = y0;
	ah = y1 - y0;
	for (k = 0; k + 1 < n; k++) {
		int e = items[j + k].y + items[j + k].h;

		fill(UI_WHITE, x, e, w, items[j + k + 1].y - e);
	}
	for (k = 0; k < n; k++)
		old[i + k].y = items[j + k].y;
	/* other lines that lay where these are now are gone */
	for (k = 0; k < nold; k++)
		if ((k < i || k >= i + n) && old[k].y < n1 && old[k].y + old[k].h > n0 &&
		    old[k].sum) {
			dirty(old[k].x, old[k].y, old[k].w,
			      (old[k].y + old[k].h > n1 ? n1 : old[k].y + old[k].h) - old[k].y);
			old[k].sum = 0;
		}
}

static void compare(void)
{
	int y0, y1, i, j, k, from = 0, x = ui_scroll_x(view);
	struct item *t = old;
	int c = old_cap;
	int still = items_x == x && items_y == ui_scroll_y(view);

	/* only the caret moved */
	if (still && items_lay == lay_serial && !items_sel && !pos_cmp(caret, mark))
		return;
	old = items;
	nold = nitems;
	old_cap = items_cap;
	items = t;
	items_cap = c;
	y0 = items_y;
	y1 = y0 + view_high();
	gather();
	scx = x;
	scy = ui_scroll_y(view);
	ntodo = 0;
	for (i = 0; i < nold && i < nitems; i++)
		if (old[i].sum != items[i].sum || old[i].y != items[i].y ||
		    old[i].x != items[i].x || old[i].w != items[i].w || old[i].h != items[i].h)
			break;
	if (i == nold && i == nitems)
		return;
	beam_off();
	/* not after a scroll: the lines to copy may be out of sight by now */
	if (still && i < nold && i < nitems)
		move_lines(i, i, y0, y1);
	for (j = 0; j < nitems; j++) {
		struct item *q = &items[j];

		for (k = 0; k < nold; k++) {
			struct item *p = &old[(from + k) % nold];

			if (p->sum == q->sum && p->y == q->y && p->x == q->x &&
			    p->w == q->w && p->h == q->h)
				break;
		}
		if (k < nold) {
			from = (from + k) % nold;
			old[from].sum = 0;
			from++;
		} else {
			dirty(q->x, q->y, q->w, q->h);
		}
	}
	for (k = 0; k < nold; k++)
		if (old[k].sum)
			dirty(old[k].x, old[k].y, old[k].w, old[k].h);
	for (i = 0; i < ntodo; i++) {
		struct rect *r = &todo[i];

		if (r->x0 < x)
			r->x0 = x;
		if (r->x1 > x + ui_width_of(view) - 4)
			r->x1 = x + ui_width_of(view) - 4;
		if (r->y0 < y0)
			r->y0 = y0;
		if (r->y1 > y1)
			r->y1 = y1;
		if (r->x0 < r->x1 && r->y0 < r->y1)
			paint(r->x0, r->y0, r->x1 - r->x0, r->y1 - r->y0);
	}
}

static int shown_pages, shown_story, shown_high;

/* the document's size on the screen, if it is another one */
static void sizes(void)
{
	int n = cur == BODY ? npages : 1, h = cur == BODY ? text_high() : hf_lay(cur, 1);

	if (n == shown_pages && cur == shown_story && h == shown_high)
		return;
	shown_pages = n;
	if (cur != shown_story || h != shown_high) {
		shown_story = cur;
		shown_high = h;
		measure();
		ui_redraw(view);
		return;
	}
	measure();
}

void view_update(void)
{
	lay(NULL);
	beam_off();
	sizes();
	compare();
	pix_trim();
	beam.beats = 0;
	ui_every(530, blink, view);
	beam_on();
}

void view_new(void)
{
	lay(NULL);
	beam_off();
	shown_pages = 0;
	shown_story = -1;
	sizes();
	pix_trim();
	ui_redraw(view);
}

static void resized(struct ui *w)
{
	(void)w;
	beam_off();
	if (story[BODY].n)
		measure();
}

struct ui *view_make(struct ui *in)
{
	view = ui_canvas(in, 200, 100, draw);
	ui_extent(view, 1, 1);
	ui_on_resize(view, resized);
	gc = GrNewGC();
	return view;
}

/* ---------- places ---------- */

int view_page(void)
{
	struct para *p = ST.p[caret.p];

	return cur == BODY ? p->l[line_of(p, caret.i, caret_end)].page : 0;
}

void view_place(int *x, int *y, int *h)
{
	static struct {
		struct pos at;
		int end, cur, x, y, h, origin;
		unsigned lay, zoom;
	} was;
	struct para *p = ST.p[caret.p];
	int l, i;

	if (was.lay == lay_serial && was.zoom == zoomed && was.cur == cur &&
	    was.end == caret_end && !pos_cmp(was.at, caret)) {
		*x = was.x;		/* it is asked for several times */
		*y = was.y;
		*h = was.h;
		origin = was.origin;
		return;
	}
	l = line_of(p, caret.i, caret_end);
	origin = top_of(cur == BODY ? p->l[l].page : 0);
	*y = origin + px(p->l[l].y);
	*h = px(p->l[l].h);
	work_out(&ST, caret.p, l, p->colx, *y, 0);
	i = caret.i - ln.from;
	if (i > ln.n)
		i = ln.n;
	*x = ln.place[i];
	was.at = caret;
	was.end = caret_end;
	was.cur = cur;
	was.x = *x;
	was.y = *y;
	was.h = *h;
	was.origin = origin;
	was.lay = lay_serial;
	was.zoom = zoomed;
}

void view_caret(void)
{
	int x, y, h, sx = ui_scroll_x(view), sy = ui_scroll_y(view);
	int high = view_high(), wide = ui_width_of(view) - 20;

	view_place(&x, &y, &h);
	if (x < sx + 8)
		sx = x < 60 ? 0 : x - 60;
	else if (x > sx + wide - 8)
		sx = x - wide + 60;
	if (y < sy + 2)
		sy = y - 2;
	else if (y + h > sy + high - 4)
		sy = y + h + 4 - high;
	if (sx != ui_scroll_x(view) || sy != ui_scroll_y(view)) {
		beam_off();
		ui_scroll_to(view, sx, sy);
	}
}

/* the cell of the table that is at this place of a page */
static int cell_at(int id, int pg, int x, int y, int *a, int *b)
{
	const struct table *t = tables[id];
	int r, c, k, y0, y1, best = 1 << 30, br = -1, bc = -1;

	for (r = 0; r < t->rows; r++)
		for (c = 0; c < t->cols; c++) {
			const struct cell *q = &CELL(t, r, c);
			int x0 = table_x(t), x1, d;

			if (!q->cs)
				continue;
			for (k = 0; k < c; k++)
				x0 += t->width[k] * TWIP;
			for (x1 = x0; k < c + q->cs && k < t->cols; k++)
				x1 += t->width[k] * TWIP;
			for (k = r; k < r + q->rs && k < t->rows; k++) {
				if (!row_on(t, k, pg, &y0, &y1))
					continue;
				d = (x < x0 ? x0 - x : x >= x1 ? x - x1 + 1 : 0) / 16 +
					(y < y0 ? y0 - y : y >= y1 ? y - y1 + 1 : 0);
				if (d < best) {
					best = d;
					br = r;
					bc = c;
				}
			}
		}
	return br >= 0 && cell_paras(id, br, bc, a, b);
}

/* the letter of a line whose left edge is the nearest */
struct pos view_line(int i, int l, int x, int *end)
{
	struct para *p = ST.p[i];
	int n = 0, best = 1 << 30, last, k;

	work_out(&ST, i, l, p->colx, 0, 0);
	last = ln.n;
	/* not behind what ends the line: a new line that was typed */
	if (last && p->s[ln.from + last - 1] == BREAK)
		last--;
	for (k = 0; k <= last; k++) {
		int d = abs(ln.place[k] - x);

		if (k < last && p->s[ln.from + k] >= 0xDC00 && p->s[ln.from + k] < 0xE000)
			continue;		/* a letter's second half */
		if (d < best) {
			best = d;
			n = k;
		}
	}
	*end = n == last && l < p->nl - 1 && last == ln.n && n > 0;
	return POS(i, ln.from + n);
}

struct pos view_at(int x, int y, int *end)
{
	struct story *s = &ST;
	int pg = 0, a = 0, b = s->n - 1, i, l, best = 1 << 30, bp = 0, bl = 0, ux, uy, k;

	*end = 0;
	if (cur == BODY) {
		pg = (view_paper ? y - EDGE : y - 6) / pitch;
		if (y < 0 || pg < 0)
			pg = 0;
		if (pg >= npages)
			pg = npages - 1;
		/* the first paragraph that reaches this page */
		while (a < b) {
			int m = (a + b) / 2, last;
			struct para *p = s->p[m];

			last = p->l[p->nl - 1].page;
			if (p->tbl)
				last = tables[p->tbl]->endpage[p->row];
			if (last < pg)
				a = m + 1;
			else
				b = m;
		}
		b = s->n - 1;
	}
	uy = pt(y - top_of(pg));
	ux = pt(x - text_x);
	for (i = a; i <= b; i++) {
		struct para *p = s->p[i];

		if (cur == BODY && p->l[0].page > pg)
			break;
		if (p->tbl && cur == BODY) {
			const struct table *t = tables[p->tbl];
			int r0, r1, in = 0, near = 1 << 30, d;

			for (k = 0; k < t->rows; k++)
				if (row_on(t, k, pg, &r0, &r1)) {
					d = uy < r0 ? r0 - uy : uy >= r1 ? uy - r1 : 0;
					if (d < near)
						near = d;
					in = 1;
				}
			if (in && near < best) {
				int ca, cb;

				if (cell_at(p->tbl, pg, ux, uy, &ca, &cb)) {
					int nb = 1 << 30;

					best = near;
					bp = ca;
					bl = 0;
					for (k = ca; k <= cb; k++)
						for (l = 0; l < s->p[k]->nl; l++) {
							struct line *q = &s->p[k]->l[l];

							d = uy < q->y ? q->y - uy : uy >= q->y + q->h ?
								uy - q->y - q->h : 0;
							if (q->page != pg)
								d += 1 << 28;
							if (d < nb) {
								nb = d;
								bp = k;
								bl = l;
							}
						}
				}
			}
			while (i < b && s->p[i + 1]->tbl == p->tbl)
				i++;
			continue;
		}
		for (l = 0; l < p->nl; l++) {
			struct line *q = &p->l[l];
			int d = uy < q->y ? q->y - uy : uy >= q->y + q->h ? uy - q->y - q->h + 1 : 0;

			if ((cur == BODY && q->page != pg) || d >= best)
				continue;
			best = d;
			bp = i;
			bl = l;
		}
	}
	return view_line(bp, bl, x, end);
}

struct pos view_pict(int x, int y)
{
	int end, l, k;
	struct pos p = view_at(x, y, &end);
	struct para *q = ST.p[p.p];

	for (k = p.i - 1; k <= p.i; k++) {
		int o, top;

		if (k < 0 || k >= q->n || q->s[k] != OBJ)
			continue;
		o = looks[look_at(q, k)].obj;
		if (!o || objs[o].kind != O_PICT)
			continue;
		l = line_of(q, k, 0);
		top = top_of(cur == BODY ? q->l[l].page : 0) + px(q->l[l].y);
		work_out(&ST, p.p, l, q->colx, top, 0);
		if (x >= ln.place[k - ln.from] && x < ln.place[k - ln.from + 1] &&
		    y < ln.foot && y >= ln.foot - px(objs[o].h * TWIP))
			return POS(p.p, k);
	}
	return POS(-1, 0);
}
