/*
 * gridv.c - the cells on the screen (grid.h).
 *
 * After every change of any kind grid_update() looks at all cells that are in
 * sight and works out a sum over all that decides what each looks like: its
 * value and look, whether a neighbour's text reaches over it, the lines
 * around it, whether it is selected. What has the same sum as when it was
 * drawn stays, so nothing else has to know what a change does to the screen.
 * When the sheet was scrolled, what stays in sight is copied.
 *
 * A value isn't made into text for that; only how wide a text is has to be
 * known, and that is kept with the sum.
 *
 * Every cell is drawn on its own, also when it shows a part of a neighbour's
 * text or of a merged area. The line at its right and the one below belong to
 * it. Letters are put together here, a bit a pixel, and go to the display
 * server together with the ground behind them, so nothing flickers.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nano-X.h"
#include "celltext.h"
#include "grid.h"
#include "chart.h"

struct ui *grid;
struct frame frames[NFRAME];
int nframes;
struct chart *chart_here, *chart_sel;

#define HEAD_H	17			/* the letters above the columns */
#define MAXV	400			/* rows, columns in sight */

struct strip {				/* a row or a column in sight */
	int i, at, size;		/* pixels */
};
struct view {
	struct strip r[MAXV], c[MAXV];
	int nr, nc;
	int fr, fc;			/* so many of them always stay */
	int head;			/* how wide the rows' numbers are */
	int w, h;
	struct sheet *s;
	int dpi;
	u32 hr[MAXV], hc[MAXV];		/* the headings' sums */
	int charts;			/* so many are in sight */
};
static struct view vw, last;

struct spot {
	u32 sum;			/* 0: it has to be drawn */
	u32 own;			/* over the cell's value and look */
	int srow, scol;			/* whose text is seen here; -1 */
	short wide;			/* of its text, pixels, if that may reach
					 * over the next cells */
	u16 style;
	uchar align;
	uchar has;			/* something is in it */
	uchar merged;
	uchar paint, plain;
	uchar right, below;		/* lines: LN_... | colour << 4, or NOLINE */
	uchar back;			/* the ground's colour */
	uchar sel, edges, frame;	/* edges: bits as B_...; frame: a colour */
	uchar extra;			/* EX_... */
};
#define NOLINE	15			/* a line that isn't there: the ground */
enum { EX_CURSOR = 1, EX_HANDLE = 2, EX_FROZEN = 4, EX_FROZENR = 8, EX_FILTER = 16,
	EX_FILTERED = 32, EX_DOTS = 64 };
static struct spot *cell, *old;
static int cells_cap, old_cap;
static struct ui *upright, *across;	/* the scroll bars */
static int all_new = 1;

static int dpi_of(const struct sheet *s)
{
	return 96 * (s->zoom ? s->zoom : 100) / 100;
}

int grid_px(int twips)
{
	int p = (twips * vw.dpi + 720) / 1440;

	return p || twips <= 0 ? p : 1;
}

int grid_zoom(void)
{
	return SH->zoom ? SH->zoom : 100;
}

static u32 mix(u32 h, u32 v)
{
	h = (h ^ v) * 0x9E3779B1u;
	return h ^ h >> 15;
}

/* ---------- how far it is ---------- */

/* the rows from a on, as pixels, to b (not that one) */
static int rows_between(const struct sheet *s, int a, int b)
{
	int i, k = s->nrat, lo = 0, y = (b - a) * grid_px(s->high);

	while (lo < k) {
		int m = (lo + k) >> 1;

		if (s->rat[m].row < a)
			lo = m + 1;
		else
			k = m;
	}
	for (i = lo; i < s->nrat && s->rat[i].row < b; i++)
		y += (s->rat[i].hidden ? 0 : grid_px(s->rat[i].high)) - grid_px(s->high);
	return y;
}

static int cols_between(const struct sheet *s, int a, int b)
{
	int x = 0;

	for (; a < b && a < s->ncol; a++)
		x += grid_px(col_width(s, a));
	return a < b ? x + (b - a) * grid_px(s->width) : x;
}

/* down (up: back) to the next row that isn't hidden, or -1. The filter may
 * hide very many of them in one go. */
static int row_seen(const struct sheet *s, int row, int d)
{
	int lo = 0, k = s->nrat;

	while (lo < k) {
		int m = (lo + k) >> 1;

		if (s->rat[m].row < row)
			lo = m + 1;
		else
			k = m;
	}
	while (row >= 0 && row < MAXROW) {
		if (lo < 0 || lo >= s->nrat || s->rat[lo].row != row || !s->rat[lo].hidden)
			return row;
		row += d;
		lo += d;
	}
	return -1;
}

static int col_seen(const struct sheet *s, int col, int d)
{
	while (col >= 0 && col < MAXCOL) {
		if (col_width(s, col) > 0)
			return col;
		col += d;
	}
	return -1;
}

void next_cell(int *row, int *col, int dr, int dc)
{
	int r = *row, c = *col;
	const struct area *m = merge_at(SH, r, c);

	if (dr) {
		if (m)
			r = dr > 0 ? m->r1 : m->r0;
		r = row_seen(SH, r + dr, dr);
	}
	if (dc) {
		if (m)
			c = dc > 0 ? m->c1 : m->c0;
		c = col_seen(SH, c + dc, dc);
	}
	if (r >= 0)
		*row = r;
	if (c >= 0)
		*col = c;
	m = merge_at(SH, *row, *col);
	if (m) {
		*row = m->r0;
		*col = m->c0;
	}
}

/* ---------- what is in sight ---------- */

static void measure(void)
{
	struct sheet *s = SH;
	int i, x, n;
	char t[16];

	vw.s = s;
	vw.dpi = dpi_of(s);
	vw.w = ui_width_of(grid);
	vw.h = ui_height_of(grid);
	if (s->top < s->fr)
		s->top = s->fr;
	if (s->left < s->fc)
		s->left = s->fc;
	x = HEAD_H;
	for (i = n = 0; i < s->fr && x < vw.h && n < MAXV; i++) {
		int h = grid_px(row_high(s, i));

		if (!h)
			continue;
		vw.r[n++] = (struct strip){ i, x, h };
		x += h;
	}
	vw.fr = n;
	for (i = s->top; x < vw.h && n < MAXV && (i = row_seen(s, i, 1)) >= 0; i++) {
		int h = grid_px(row_high(s, i));

		if (!h)
			continue;
		vw.r[n++] = (struct strip){ i, x, h };
		x += h;
	}
	vw.nr = n;
	snprintf(t, sizeof(t), "%d", n ? vw.r[n - 1].i + 1 : 1);
	x = strlen(t);
	x = vw.head = 10 + 7 * (x < 3 ? 3 : x);
	for (i = n = 0; i < s->fc && x < vw.w && n < MAXV; i++) {
		int w = grid_px(col_width(s, i));

		if (!w)
			continue;
		vw.c[n++] = (struct strip){ i, x, w };
		x += w;
	}
	vw.fc = n;
	for (i = s->left; x < vw.w && n < MAXV && (i = col_seen(s, i, 1)) >= 0; i++) {
		int w = grid_px(col_width(s, i));

		vw.c[n++] = (struct strip){ i, x, w };
		x += w;
	}
	vw.nc = n;
}

/* where a row stands: also one that isn't in sight, as far as that goes */
static int y_of(int row)
{
	const struct strip *a;

	if (row < SH->fr || vw.fr == vw.nr)
		return HEAD_H + rows_between(SH, 0, row);
	a = &vw.r[vw.fr];
	return row >= a->i ? a->at + rows_between(SH, a->i, row) : a->at - rows_between(SH, row, a->i);
}

static int x_of(int col)
{
	const struct strip *a;

	if (col < SH->fc || vw.fc == vw.nc)
		return vw.head + cols_between(SH, 0, col);
	a = &vw.c[vw.fc];
	return col >= a->i ? a->at + cols_between(SH, a->i, col) : a->at - cols_between(SH, col, a->i);
}

int grid_page(int cols)
{
	int i, n = 0;

	if (cols) {
		for (i = vw.fc; i < vw.nc; i++)
			n += vw.c[i].at + vw.c[i].size <= vw.w;
	} else {
		for (i = vw.fr; i < vw.nr; i++)
			n += vw.r[i].at + vw.r[i].size <= vw.h;
	}
	return n > 0 ? n : 1;
}

void grid_see(int row, int col)
{
	static struct view drawn;
	struct sheet *s = SH;
	const struct area *m = merge_at(s, row, col);
	int r1 = row, c1 = col, room, i;

	if (m) {
		row = m->r0;
		col = m->c0;
		/* a big one: its first cell is enough */
		r1 = m->r1 - row < 8 ? m->r1 : row;
		c1 = m->c1 - col < 3 ? m->c1 : col;
	}
	drawn = vw;
	measure();
	if (row >= s->fr) {
		if (row < s->top) {
			s->top = row;
		} else {
			room = vw.h - HEAD_H - rows_between(s, 0, s->fr);
			if (rows_between(s, s->top, r1 + 1) > room) {
				int y = 0;

				for (i = r1; i > row || i == r1; i--)
					y += grid_px(row_high(s, i));
				/* as many above it as fit */
				for (i = row; i > s->top; i--) {
					y += i == r1 ? 0 : i == row ? grid_px(row_high(s, i)) : 0;
					if (y + grid_px(row_high(s, i - 1)) > room)
						break;
					y += grid_px(row_high(s, i - 1));
				}
				s->top = i > row ? row : i;
			}
		}
	}
	if (col >= s->fc) {
		if (col < s->left) {
			s->left = col;
		} else {
			room = vw.w - vw.head - cols_between(s, 0, s->fc);
			if (cols_between(s, s->left, c1 + 1) > room) {
				int x = cols_between(s, col, c1 + 1);

				for (i = col; i > s->left; i--) {
					if (x + grid_px(col_width(s, i - 1)) > room)
						break;
					x += grid_px(col_width(s, i - 1));
				}
				s->left = i;
			}
		}
	}
	vw = drawn;	/* it still says what is on the screen */
}

void grid_scroll(int rows, int cols)
{
	struct sheet *s = SH;
	int n;

	for (n = abs(rows); n; n--) {
		int r = row_seen(s, s->top + (rows > 0 ? 1 : -1), rows > 0 ? 1 : -1);

		if (r < s->fr)
			break;
		s->top = r;
	}
	for (n = abs(cols); n; n--) {
		int c = col_seen(s, s->left + (cols > 0 ? 1 : -1), cols > 0 ? 1 : -1);

		if (c < s->fc)
			break;
		s->left = c;
	}
}

int grid_place(int row, int col, int *x, int *y, int *w, int *h)
{
	const struct area *m = merge_at(SH, row, col);
	int r1 = row, c1 = col;

	if (m) {
		row = m->r0;
		col = m->c0;
		r1 = m->r1;
		c1 = m->c1;
	}
	*x = x_of(col);
	*y = y_of(row);
	*w = cols_between(SH, col, c1 + 1);
	*h = rows_between(SH, row, r1 + 1);
	return *x < vw.w && *y < vw.h && *x + *w > vw.head && *y + *h > HEAD_H &&
		(row < SH->fr || r1 >= SH->top) && (col < SH->fc || c1 >= SH->left);
}

/* ---------- letters ---------- */

void ink_start(struct ink *k, int w, int h)
{
	int n;

	k->w = w;
	k->h = h;
	k->words = (w + 15) >> 4;
	k->soft = smooth_text;
	n = 2 * k->words * h + 1;
	if (n > k->cap) {
		k->cap = n;
		k->bits = xrealloc(k->bits, n * sizeof(*k->bits));
	}
	k->more = k->bits + k->words * h;
	memset(k->bits, 0, (k->soft ? n : n / 2) * sizeof(*k->bits));
}

/* a letter's picture; what lies outside is cut off */
static void stamp(struct ink *k, const struct glyph *g, const uchar *s, u16 *d, int x, int y)
{
	int wide = (g->w + 7) >> 3, a = y < 0 ? -y : 0, b = y + g->h > k->h ? k->h - y : g->h;
	int r, j;

	s += a * wide;
	d += (y + a) * k->words;
	if (a >= b || x >= k->w || x + g->w <= 0)
		return;
	if (x >= 0 && wide <= 2 && x + 32 <= k->words * 16) {	/* mostly */
		int sh = x & 15;

		d += x >> 4;
		for (r = a; r < b; r++, d += k->words, s += wide) {
			u32 v = (u32)(s[0] << 8 | (wide == 2 ? s[1] : 0)) << 16 >> sh;

			d[0] |= v >> 16;
			if ((u16)v)
				d[1] |= v;
		}
		return;
	}
	for (r = a; r < b; r++, d += k->words, s += wide)
		for (j = 0; j < wide; j += 2) {
			u32 v = (u32)(s[j] << 8 | (j + 1 < wide ? s[j + 1] : 0));
			int p = x + j * 8, w = p >> 4;

			v = v << 16 >> (p & 15);
			if (w >= 0 && w < k->words)
				d[w] |= v >> 16;
			if (w + 1 >= 0 && w + 1 < k->words)
				d[w + 1] |= v;
		}
}

/* the letters of the grid, size in half points */
struct pixfont *grid_font(int family, int style, int size, int dpi)
{
	return smooth_text ? pix_smooth(family, style, (size * dpi + 4) / 9) :
		pix_get(family, style, (size * dpi + 72) / 144);
}

int ink_text(struct ink *k, struct pixfont *f, const u16 *s, int n, int x, int foot)
{
	struct glyph g;
	int i = 0, was = ' ';

	while (i < n) {
		int c = u16_get(s, n, &i);

		pix_glyph(f, c, &g);
		if (c == ' ')
			g.adv = pix_space(f);
		else
			x += !pix_gap(f, was, c);
		was = c;
		if (c != ' ' && x < k->w && x + g.left + g.w > 0) {
			stamp(k, &g, g.bits, k->bits, x + g.left, foot - g.top);
			if (k->soft)
				stamp(k, &g, g.more ? g.more : g.bits, k->more,
				      x + g.left, foot - g.top);
		}
		x += g.adv;
	}
	return x;
}

void ink_box(struct ink *k, int x, int y, int w, int h, int flip)
{
	int x1 = x + w, y1 = y + h;

	if (x < 0)
		x = 0;
	if (y < 0)
		y = 0;
	if (x1 > k->w)
		x1 = k->w;
	if (y1 > k->h)
		y1 = k->h;
	for (; y < y1 && x < x1; y++) {
		u16 *d = k->bits + y * k->words;
		int j;

		for (j = x >> 4; j <= (x1 - 1) >> 4; j++) {
			u32 m = 0xFFFF;

			if (j == x >> 4)
				m &= 0xFFFF >> (x & 15);
			if (j == (x1 - 1) >> 4)
				m &= 0xFFFF << (15 - ((x1 - 1) & 15));
			if (flip)
				d[j] ^= m;
			else
				d[j] |= m;
			if (k->soft && flip)
				d[k->more - k->bits + j] ^= m;
			else if (k->soft)
				d[k->more - k->bits + j] |= m;
		}
	}
}

/* one of the 16 for ui_fill()'s colours */
static int plain_colour(int c)
{
	GR_COLOR v;

	if (c != UI_SELECT && c != UI_SELECT_TEXT)
		return c & 15;
	v = GrGetSysColor(c == UI_SELECT ? GR_COLOR_ACTIVECAPTION : GR_COLOR_ACTIVECAPTIONTEXT);
	return colour_of((v & 255) << 16 | (v & 0xFF00) | (v >> 16 & 255));
}

/* back: the ground's colour, or -1: the letters only, on white */
void ink_show(struct ink *k, int x, int y, int colour, int back)
{
	if (k->w > 0 && k->h > 0)
		letters_show(ui_window_id(grid), x, y, k->w, k->h, k->bits,
			     k->soft ? k->more : NULL, plain_colour(colour),
			     back < 0 ? 15 : plain_colour(back), back >= 0);
}

void grid_fill(int c, int x, int y, int w, int h)
{
	if (w > 0 && h > 0)
		ui_fill(grid, c, x, y, w, h);
}

static struct pixfont *measured;

static int adv(int c)
{
	struct glyph g;

	pix_glyph(measured, c, &g);
	return g.adv;
}

#define WIDEST	(1 << 28)
/* how wide a text is, as ink_text() draws it; past most it isn't looked at */
static int text_wide(const u16 *s, int n, int most)
{
	int i = 0, w = 0, was = ' ';

	while (i < n && w < most) {
		int c = u16_get(s, n, &i);

		w += c == ' ' ? pix_space(measured) : adv(c) + !pix_gap(measured, was, c);
		was = c;
	}
	return w;
}

static int pad(void)
{
	return grid_px(CT_PAD) + 1;
}

/* ---------- a cell's text ---------- */

/* how wide the first n letters are on paper, in the screen's dots */
static int paper_px(struct face *f, int n)
{
	int i, w = 0;

	for (i = 0; i < n; )
		w += face_width(f, u16_get(ct.s, ct.n, &i));
	return (int)(((long long)w * vw.dpi + INCH / 2) / INCH);
}

/*
 * The letters of the screen are a little wider than those on paper, so that a
 * number may fit there and not here. Better a bit narrow than all #: 1 when it
 * has to be drawn that way.
 */
static int squeezed(struct face *f, int room)
{
	return ct.kind == CT_NUMBER && text_wide(ct.s, ct.n, WIDEST) > room &&
		paper_px(f, ct.n) <= room;
}

/*
 * What the source cell (with its area sx, sy, sw, sh) shows of its text in
 * the part x, y, w, h, with the ground. The lines around cells aren't in it.
 */
static void paint_text(int srow, int scol, int sx, int sy, int sw, int sh,
		       int x, int y, int w, int h, int back, int sel, int button)
{
	static struct ink ink;
	struct face *f;
	int l, i, lh, up, top, x0 = 1 << 30, x1 = -(1 << 30), px[CT_LINES], pw[CT_LINES], colour;
	int left, right, first, end, tight;

	if (srow < 0 || !ct_get(SH, srow, scol)) {
		grid_fill(back, x, y, w, h);
		return;
	}
	left = sx + pad();
	right = sx + sw - 1 - pad();
	if (ct.x->indent)
		*(ct.align == H_RIGHT ? &right : &left) +=
			(ct.align == H_RIGHT ? -1 : 1) * grid_px(ct.x->indent * CT_INDENT);
	if (button && right > sx + sw - 16)
		right = sx + sw - 16;
	measured = grid_font(ct.family, ct.style, ct.x->size, vw.dpi);
	f = face_get(ct.family, ct.style, ct.x->size);
	/* a number may use what is left free beside it, before it is all # */
	tight = squeezed(f, right - left + 2 * pad() - 2);
	if (!tight)
		ct_fit(right - left + 2 * pad() - 2, adv);
	if (ct.kind == CT_TEXT) {
		const struct area *m = merge_at(SH, srow, scol);
		int k = scol, tw = 0;

		for (; k <= (m ? m->c1 : scol); k++)
			tw += col_width(SH, k);
		ct_lines((tw - 2 * CT_PAD - ct.x->indent * CT_INDENT) * TWIP);
	}
	up = (int)((long long)f->up * vw.dpi / INCH);
	lh = (int)((long long)(f->up + f->down) * vw.dpi / INCH) + 1;
	top = ct.x->valign == VA_TOP ? sy + 1 : ct.x->valign == VA_MIDDLE ?
		sy + (sh - 1 - ct.lines * lh) / 2 : sy + sh - 1 - ct.lines * lh;
	if (ct.lines > 1 && top < sy)
		top = sy;
	first = (y - top) / lh - 1;
	end = (y + h - top) / lh + 1;
	if (first < 0)
		first = 0;
	if (end > ct.lines)
		end = ct.lines;
	for (l = first; l < end; l++) {
		int n = ct.line[l].n, tw;

		/* a space at a line's end takes no room */
		while (l + 1 < ct.lines && n > 0 && ct.s[ct.line[l].from + n - 1] == ' ')
			n--;
		tw = tight ? paper_px(f, n) : text_wide(ct.s + ct.line[l].from, n, WIDEST);
		pw[l] = tw;
		px[l] = ct.align == H_LEFT ? left : ct.align == H_RIGHT ? right - tw + 1 :
			left + (right - left + 1 - tw) / 2;
		if (ct.kind == CT_NUMBER && px[l] < sx + 1)
			px[l] = sx + 1;
		if (px[l] < x0)
			x0 = px[l];
		if (px[l] + tw > x1)
			x1 = px[l] + tw;
	}
	x0 -= 2;
	x1 += 4;
	if (x0 < x)
		x0 = x;
	if (x1 > x + w)
		x1 = x + w;
	if (x0 >= x1) {
		grid_fill(back, x, y, w, h);
		return;
	}
	ink_start(&ink, x1 - x0, h);
	for (l = first; l < end; l++) {
		int foot = top + l * lh + up - y;

		if (tight)
			for (i = 0; i < ct.n; i++)
				ink_text(&ink, measured, ct.s + i, 1, px[l] - x0 + paper_px(f, i), foot);
		else
			ink_text(&ink, measured, ct.s + ct.line[l].from, ct.line[l].n,
				 px[l] - x0, foot);
		if (ct.x->under)
			ink_box(&ink, px[l] - x0, foot + 1 + up / 14, pw[l], 1 + up / 20, 0);
		if (ct.x->strike)
			ink_box(&ink, px[l] - x0, foot - up / 3, pw[l], 1 + up / 20, 0);
	}
	colour = sel ? UI_SELECT_TEXT : ct.colour == NO_COLOUR ? back == 0 ? 15 : 0 :
		colour_of(ct.colour);
	if (colour == back)			/* never without a trace */
		colour = back == 15 || back == 14 || back == 11 ? 0 : 15;
	grid_fill(back, x, y, x0 - x, h);
	grid_fill(back, x1, y, x + w - x1, h);
	ink_show(&ink, x0, y, colour, back);
}

/* how wide its text is, if it may reach over the next cells; or 0 */
static int reach(int row, int col, uchar *align)
{
	int w;

	if (ct_get(SH, row, col) != CT_TEXT || ct.x->wrap || ct.breaks)
		return 0;
	measured = grid_font(ct.family, ct.style, ct.x->size, vw.dpi);
	w = text_wide(ct.s, ct.n, 4000);
	*align = ct.align;
	return w + 2 * pad() + 1 + (ct.x->indent ? grid_px(ct.x->indent * CT_INDENT) : 0);
}

/* ---------- the sums ---------- */

static u32 own_sum(const struct cell *c)
{
	int type, err = 0;
	double v = 0;
	struct str *t = NULL;
	u32 h, k[2];

	if (!c)
		return 1;
	h = mix(c->style, 0x55);
	if (c->type == C_NONE)
		return h;
	type = value_of(c, &v, &t, &err);
	h = mix(h, type + 1);
	if (type == C_STR) {
		const char *s = t->s, *e = s + t->n;
		u32 g = t->hash;

		if (!g)
			for (g = 1; s < e; s++)
				g = g * 31 + (uchar)*s;
		return mix(mix(h, g), t->n);
	}
	if (type == C_ERR)
		return mix(h, err);
	memcpy(k, &v, 8);
	return mix(mix(h, k[0]), k[1]);
}

static int line_code(int style, int side)
{
	const struct xf *x = &xfs[style];
	int l = x->line[side];

	return l ? l | (x->lcol[side] == NO_COLOUR ? 0 : colour_of(x->lcol[side])) << 4 : 0;
}

#define AT(p, i, j)	(&(p)[(i) * vw.nc + (j)])

/* the values and looks, row by row */
static void gather(const short *or, const short *oc)
{
	int i, j, at[MAXV];
	struct sheet *s = vw.s;
	struct xf *x;

	for (i = 0; i < vw.nr; i++) {
		struct rowat *ra = row_at(s, vw.r[i].i);
		int row = vw.r[i].i;

		for (j = 0; j < vw.nc; j++) {
			struct spot *p = AT(cell, i, j);
			const struct spot *was = NULL;
			const struct cell *c = NULL;
			int col = vw.c[j].i;

			if (col < s->ncol) {
				struct col *k = &s->col[col];

				if (!i || i == vw.fr)
					at[j] = col_first(k, row);
				while (at[j] < k->n && k->c[at[j]].row < row)
					at[j]++;
				if (at[j] < k->n && k->c[at[j]].row == row)
					c = &k->c[at[j]];
			}
			if (or[i] >= 0 && oc[j] >= 0)
				was = &old[or[i] * last.nc + oc[j]];
			p->style = c ? c->style : ra && ra->style ? ra->style :
				col < s->ncol ? s->col[col].style : 0;
			p->has = c && c->type != C_NONE;
			p->own = own_sum(c);
			p->srow = p->has ? row : -1;
			p->scol = col;
			p->wide = p->align = p->merged = p->extra = p->edges = 0;
			x = &xfs[p->style];
			p->back = x->back == NO_COLOUR ? 15 : colour_of(x->back);
			if (!p->has || (c->type != C_STR && c->type != C_FORM) || x->wrap)
				continue;
			if (was && was->own == p->own) {
				p->wide = was->wide;
				p->align = was->align;
			} else {
				p->wide = reach(row, col, &p->align);
			}
		}
	}
}

/* are these two columns in sight next to each other? */
static int touch(int j)
{
	return j + 1 < vw.nc && col_seen(vw.s, vw.c[j].i + 1, 1) == vw.c[j + 1].i;
}

static void spread(int i, int j, int d, int need, int row, int col)
{
	for (; need > 0; ) {
		struct spot *q;

		if (d > 0 ? !touch(j) : j <= 0 || !touch(j - 1))
			return;
		j += d;
		q = AT(cell, i, j);
		if (q->has || q->merged || q->srow >= 0)
			return;
		q->srow = row;
		q->scol = col;
		need -= vw.c[j].size;
	}
}

/* texts that reach over empty cells beside them */
static void overlaps(void)
{
	int i, j, k, j0 = vw.fc;
	struct sheet *s = vw.s;

	for (i = 0; i < vw.nr; i++) {
		for (j = 0; j < vw.nc; j++) {
			struct spot *p = AT(cell, i, j);
			int over = p->wide - vw.c[j].size;

			if (!p->wide || over <= 0 || p->merged)
				continue;
			if (p->align == H_LEFT)
				spread(i, j, 1, over, vw.r[i].i, vw.c[j].i);
			else if (p->align == H_RIGHT)
				spread(i, j, -1, over, vw.r[i].i, vw.c[j].i);
			else {
				spread(i, j, 1, over / 2 + 1, vw.r[i].i, vw.c[j].i);
				spread(i, j, -1, over / 2 + 1, vw.r[i].i, vw.c[j].i);
			}
		}
		/* one that begins left of what is in sight */
		if (j0 >= vw.nc || AT(cell, i, j0)->has || AT(cell, i, j0)->merged ||
		    vw.c[j0].i == 0)
			continue;
		for (k = vw.c[j0].i - 1; k >= 0 && k > vw.c[j0].i - 40; k--) {
			const struct cell *c;
			uchar al = 0;
			int w, far;

			if (k >= s->ncol) {
				k = s->ncol;
				if (vw.c[j0].i - k >= 40)
					break;
				continue;
			}
			c = cell_at(s, vw.r[i].i, k);
			if (!c || c->type == C_NONE)
				continue;
			if ((c->type != C_STR && c->type != C_FORM) || !col_width(s, k) ||
			    merge_at(s, vw.r[i].i, k))
				break;
			far = cols_between(s, k, vw.c[j0].i);
			w = far < 4000 ? reach(vw.r[i].i, k, &al) : 0;
			if (al == H_CENTRE)
				w = (w + grid_px(col_width(s, k))) / 2 + 1;
			if (w > far && al != H_RIGHT) {
				struct spot *q = AT(cell, i, j0);

				q->srow = vw.r[i].i;
				q->scol = k;
				spread(i, j0, 1, w - far - vw.c[j0].size, vw.r[i].i, k);
			}
			break;
		}
	}
}

static void merges(void)
{
	int m, i, j;
	const struct sheet *s = vw.s;

	for (m = 0; m < s->nmerge; m++) {
		const struct area *a = &s->merge[m];

		if (!vw.nr || a->r0 > vw.r[vw.nr - 1].i || a->c0 > vw.c[vw.nc - 1].i)
			continue;
		for (i = 0; i < vw.nr; i++) {
			if (vw.r[i].i < a->r0 || vw.r[i].i > a->r1)
				continue;
			for (j = 0; j < vw.nc; j++) {
				struct spot *p;

				if (vw.c[j].i < a->c0 || vw.c[j].i > a->c1)
					continue;
				p = AT(cell, i, j);
				p->merged = 1;
				p->has = 0;
				p->srow = a->r0;
				p->scol = a->c0;
				{
					const struct xf *x = &xfs[style_at(s, a->r0, a->c0)];

					p->back = x->back == NO_COLOUR ? 15 : colour_of(x->back);
				}
			}
		}
	}
}

/* what a frame around a does in the cell */
static int edges_of(const struct area *a, int row, int col)
{
	if (!in_area(a, row, col))
		return 0;
	return (col == a->c0) << B_LEFT | (col == a->c1) << B_RIGHT |
		(row == a->r0) << B_TOP | (row == a->r1) << B_BOTTOM;
}

static void sum_up_all(void)
{
	struct sheet *s = vw.s;
	struct area sel, act = { s->row, s->col0, s->row, s->col0 };
	const struct area *m = merge_at(s, s->row, s->col0);
	int i, j, k, single, grey = s->nogrid ? NOLINE : LN_THIN | 7 << 4;

	selection(&sel);
	if (m)
		act = *m;
	single = !memcmp(&sel, &act, sizeof(sel));
	for (i = 0; i < vw.nr; i++) {
		int row = vw.r[i].i, below = i + 1 < vw.nr;

		for (j = 0; j < vw.nc; j++) {
			struct spot *p = AT(cell, i, j), *q;
			int col = vw.c[j].i, a;
			u32 h;

			/* the line at the right: this cell's or the next one's */
			a = line_code(p->style, B_RIGHT);
			q = j + 1 < vw.nc ? p + 1 : NULL;
			if (!a && q)
				a = line_code(q->style, B_LEFT);
			if (q && p->srow >= 0 && q->srow == p->srow && q->scol == p->scol)
				a = NOLINE;
			p->right = a ? a : p->back != 15 ? NOLINE : grey;
			a = line_code(p->style, B_BOTTOM);
			q = below ? p + vw.nc : NULL;
			if (!a && q)
				a = line_code(q->style, B_TOP);
			if (q && p->merged && q->merged && q->srow == p->srow && q->scol == p->scol)
				a = NOLINE;
			p->below = a ? a : p->back != 15 ? NOLINE : grey;

			p->sel = !single && in_area(&sel, row, col) && !in_area(&act, row, col);
			if (chart_sel)
				p->sel = 0;
			p->edges = p->frame = 0;
			for (k = 0; k < nframes; k++)
				if (frames[k].sheet == s->id &&
				    (a = edges_of(&frames[k].a, row, col))) {
					p->edges = a;
					p->frame = frames[k].colour;
					if (frames[k].dots)
						p->extra |= EX_DOTS;
				}
			if (!chart_sel && (a = edges_of(&act, row, col))) {
				p->edges = a;
				p->frame = 0;
				p->extra = (p->extra & ~EX_DOTS) | EX_CURSOR;
			}
			if (row == sel.r1 && col == sel.c1 && !chart_sel && !editing)
				p->extra |= EX_HANDLE;
			if (i == vw.fr - 1)
				p->extra |= EX_FROZEN;
			if (j == vw.fc - 1)
				p->extra |= EX_FROZENR;
			if (s->filt.r0 == row && col >= s->filt.c0 && col <= s->filt.c1) {
				p->extra |= EX_FILTER;
				for (k = 0; k < s->ncrit; k++)
					if (s->crit[k].col == col)
						p->extra |= EX_FILTERED;
			}
			if (p->sel)
				p->back = UI_SELECT;

			h = mix(p->own, p->style << 8 | p->back);
			if (p->srow >= 0 && (p->srow != row || p->scol != col)) {
				/* the neighbour's text, and where it stands */
				h = mix(h, own_sum(cell_at(s, p->srow, p->scol)));
				h = mix(h, cols_between(s, p->scol, col) + 7);
				h = mix(h, grid_px(col_width(s, p->scol)));
				if (p->merged) {
					h = mix(h, rows_between(s, p->srow, row) + 7);
					h = mix(h, style_at(s, p->srow, p->scol));
				}
			}
			if (p->merged) {
				const struct area *g = merge_at(s, row, col);

				h = mix(h, cols_between(s, g->c0, g->c1 + 1));
				h = mix(h, rows_between(s, g->r0, g->r1 + 1));
			}
			h = mix(h, vw.c[j].size << 16 | vw.r[i].size);
			h = mix(h, p->right | p->below << 8 | p->edges << 16 | p->sel << 24);
			h = mix(h, p->extra | p->frame << 8);
			p->sum = h ? h : 1;
			p->plain = p->srow < 0 && !p->edges && !p->extra &&
				p->right == grey && p->below == grey;
		}
	}
}

/* ---------- drawing ---------- */

/* a line at the end of a cell: upright at x (its last pixel), or across */
static void paint_line(int code, int back, int x, int y, int len, int upright)
{
	int kind = code & 15, c = code >> 4, i, n = 1;

	if (code == NOLINE) {
		grid_fill(back, x, y, upright ? 1 : len, upright ? len : 1);
		return;
	}
	if (kind == LN_MEDIUM)
		n = 2;
	else if (kind == LN_THICK)
		n = 3;
	if (kind == LN_DOTS) {
		grid_fill(back, x, y, upright ? 1 : len, upright ? len : 1);
		for (i = 0; i < len; i += 4)
			grid_fill(c, upright ? x : x + i, upright ? y + i : y,
				  upright ? 1 : 2, upright ? 2 : 1);
		return;
	}
	grid_fill(c, upright ? x - n + 1 : x, upright ? y : y - n + 1, upright ? n : len,
		  upright ? len : n);
	if (kind == LN_DOUBLE)
		grid_fill(c, upright ? x - 2 : x, upright ? y : y - 2, upright ? 1 : len,
			  upright ? len : 1);
}

static void paint_edges(const struct spot *p, int x, int y, int w, int h)
{
	int c = p->frame, k, i;

	for (k = 0; k < 4; k++) {
		int ex = k == B_RIGHT ? x + w - 2 : x, ey = k == B_BOTTOM ? y + h - 2 : y;
		int up = k == B_LEFT || k == B_RIGHT, len = up ? h : w;

		if (!(p->edges & 1 << k))
			continue;
		if (!(p->extra & EX_DOTS)) {
			grid_fill(c, ex, ey, up ? 2 : w, up ? h : 2);
			continue;
		}
		for (i = 0; i < len; i += 6)
			grid_fill(c, up ? ex : ex + i, up ? ey + i : ey, up ? 2 : len - i < 3 ? len - i : 3,
				  up ? (len - i < 3 ? len - i : 3) : 2);
	}
}

static void paint_button(int x, int y, int w, int h, int on)
{
	int s = h - 2 < 14 ? h - 2 : 14, cx, cy, i;

	if (s < 6 || w < s + 2)
		return;
	x += w - 1 - s;
	y += h - 1 - s;
	ui_raised(grid, x, y, s, s);
	grid_fill(UI_FACE, x + 2, y + 2, s - 4, s - 4);
	cx = x + s / 2 - 1;
	cy = y + s / 2 - 1;
	for (i = 0; i < 4 && i < s / 2 - 1; i++)
		grid_fill(on ? 9 : 0, cx - 3 + i, cy + i, 7 - 2 * i, 1);
}

static void paint_cells(void)
{
	int i, j, k, y0;

	/* empty ones: a row's together, and then the lines between them */
	for (i = 0; i < vw.nr; i++) {
		int y = vw.r[i].at, h = vw.r[i].size;

		for (j = 0; j < vw.nc; j = k) {
			struct spot *p = AT(cell, i, j);
			int x, w;

			k = j + 1;
			if (!p->paint || !p->plain)
				continue;
			while (k < vw.nc && AT(cell, i, k)->paint && AT(cell, i, k)->plain &&
			       AT(cell, i, k)->back == p->back)
				k++;
			x = vw.c[j].at;
			w = vw.c[k - 1].at + vw.c[k - 1].size - x;
			grid_fill(p->back, x, y, w, h - 1);
			paint_line(p->below, p->back, x, y + h - 1, w, 0);
		}
	}
	for (j = 0; j < vw.nc; j++)
		for (i = 0; i < vw.nr; i = k) {
			struct spot *p = AT(cell, i, j);

			k = i + 1;
			if (!p->paint || !p->plain)
				continue;
			while (k < vw.nr && AT(cell, k, j)->paint && AT(cell, k, j)->plain)
				k++;
			y0 = vw.r[i].at;
			if (p->right == NOLINE)
				continue;	/* white is there already, or the selection */
			paint_line(p->right, p->back, vw.c[j].at + vw.c[j].size - 1, y0,
				   vw.r[k - 1].at + vw.r[k - 1].size - y0, 1);
		}
	for (i = 0; i < vw.nr; i++) {
		int y = vw.r[i].at, h = vw.r[i].size;

		for (j = 0; j < vw.nc; j = k) {
			struct spot *p = AT(cell, i, j), *q;
			int x = vw.c[j].at, w = vw.c[j].size, sx = x, sy = y, sw = w, sh = h, x1;

			k = j + 1;
			if (!p->paint || p->plain)
				continue;
			/* one text over several cells is drawn in one go */
			while (k < vw.nc && !p->edges && !p->extra && p->srow >= 0) {
				q = AT(cell, i, k);
				if (!q->paint || q->srow != p->srow || q->scol != p->scol ||
				    q->edges || q->extra || q->sel != p->sel || q->back != p->back ||
				    AT(cell, i, k - 1)->right != NOLINE || q->below != p->below)
					break;
				w += vw.c[k++].size;
			}
			q = AT(cell, i, k - 1);
			if (p->merged) {
				const struct area *m = merge_at(vw.s, vw.r[i].i, vw.c[j].i);

				sx = x - cols_between(vw.s, m->c0, vw.c[j].i);
				sy = y - rows_between(vw.s, m->r0, vw.r[i].i);
				sw = cols_between(vw.s, m->c0, m->c1 + 1);
				sh = rows_between(vw.s, m->r0, m->r1 + 1);
			} else if (p->srow >= 0) {
				sw = grid_px(col_width(vw.s, p->scol));
				sx = p->scol <= vw.c[j].i ? x - cols_between(vw.s, p->scol, vw.c[j].i) :
					x + cols_between(vw.s, vw.c[j].i, p->scol);
			}
			x1 = q->right == NOLINE ? x + w : x + w - 1;
			paint_text(p->srow, p->scol, sx, sy, sw, sh, x, y, x1 - x,
				   p->below == NOLINE ? h : h - 1, p->back, p->sel,
				   p->extra & EX_FILTER);
			if (p->below != NOLINE)
				paint_line(p->below, p->back, x, y + h - 1, w, 0);
			if (q->right != NOLINE)
				paint_line(q->right, p->back, x + w - 1, y, h, 1);
			if (p->extra & EX_FROZEN)
				grid_fill(0, x, y + h - 1, w, 1);
			if (p->extra & EX_FROZENR)
				grid_fill(0, x + w - 1, y, 1, h);
			if (p->extra & EX_FILTER)
				paint_button(x, y, w, h, p->extra & EX_FILTERED);
			if (p->edges)
				paint_edges(p, x, y, w, h);
			if (p->extra & EX_HANDLE && h > 8 && w > 8) {
				grid_fill(15, x + w - 7, y + h - 7, 7, 1);
				grid_fill(15, x + w - 7, y + h - 7, 1, 7);
				grid_fill(0, x + w - 6, y + h - 6, 6, 6);
			}
		}
	}
}

static void paint_corner(void)
{
	grid_fill(UI_FACE, 0, 0, vw.head, HEAD_H);
	grid_fill(UI_GREY, vw.head - 1, 0, 1, HEAD_H);
	grid_fill(UI_GREY, 0, HEAD_H - 1, vw.head, 1);
}

static void paint_heads(int anew)
{
	struct area sel;
	int i, at, end;
	char t[16];

	selection(&sel);
	if (anew) {
		paint_corner();
	}
	for (i = 0; i < vw.nc; i++) {
		int on = vw.c[i].i >= sel.c0 && vw.c[i].i <= sel.c1 && !chart_sel;
		int x = vw.c[i].at, w = vw.c[i].size, back = on ? UI_SELECT : UI_FACE;
		u32 h = mix(mix(vw.c[i].i, x << 16 | w), on + 1);

		if (h == vw.hc[i] && !anew)
			continue;
		vw.hc[i] = h;
		col_name(t, vw.c[i].i);
		grid_fill(back, x, 0, w - 1, HEAD_H - 1);
		at = ui_text_width(grid, t);
		if (at < w)
			ui_print(grid, on ? UI_SELECT_TEXT : UI_BLACK, x + (w - at) / 2, 2, t);
		grid_fill(UI_GREY, x + w - 1, 0, 1, HEAD_H);
		grid_fill(UI_GREY, x, HEAD_H - 1, w - 1, 1);
	}
	for (i = 0; i < vw.nr; i++) {
		int on = vw.r[i].i >= sel.r0 && vw.r[i].i <= sel.r1 && !chart_sel;
		int y = vw.r[i].at, hi = vw.r[i].size, back = on ? UI_SELECT : UI_FACE;
		u32 h = mix(mix(vw.r[i].i, y << 16 | hi), on + 1);

		if (h == vw.hr[i] && !anew)
			continue;
		vw.hr[i] = h;
		snprintf(t, sizeof(t), "%d", vw.r[i].i + 1);
		grid_fill(back, 0, y, vw.head - 1, hi - 1);
		if (hi >= 11)
			ui_print(grid, on ? UI_SELECT_TEXT : UI_BLACK,
				 (vw.head - ui_text_width(grid, t)) / 2, y + (hi - 14) / 2, t);
		grid_fill(UI_GREY, 0, y + hi - 1, vw.head, 1);
		grid_fill(UI_GREY, vw.head - 1, y, 1, hi - 1);
	}
	/* past the last column and row */
	end = vw.nc ? vw.c[vw.nc - 1].at + vw.c[vw.nc - 1].size : vw.head;
	grid_fill(UI_GREY, end, 0, vw.w - end, vw.h);
	at = vw.nr ? vw.r[vw.nr - 1].at + vw.r[vw.nr - 1].size : HEAD_H;
	grid_fill(UI_GREY, 0, at, end, vw.h - at);
}

/* ---------- charts ---------- */

static struct { int x, y, w, h, dpi; } cv;	/* the one that is drawn */

static int cpx(int twips)
{
	return (int)(((long long)twips * cv.dpi + 720) / 1440);
}

static void c_box(int x, int y, int w, int h, int c)
{
	int x0 = cpx(x), y0 = cpx(y), x1 = cpx(x + w), y1 = cpx(y + h);

	/* a column of nearly nothing is a line */
	grid_fill(colour_of(c), cv.x + x0, cv.y + y0, x1 > x0 ? x1 - x0 : 1, y1 > y0 ? y1 - y0 : 1);
}

static GR_COLOR rgb_here(int c)
{
	return GR_RGB(rgb_of[c] >> 16, rgb_of[c] >> 8 & 255, rgb_of[c] & 255);
}

static void c_line(int x0, int y0, int x1, int y1, int wide, int c)
{
	GR_GC_ID gc = ui_gc();
	int up, k;

	x0 = cv.x + cpx(x0);
	x1 = cv.x + cpx(x1);
	y0 = cv.y + cpx(y0);
	y1 = cv.y + cpx(y1);
	up = abs(y1 - y0) > abs(x1 - x0);
	GrSetGCForeground(gc, rgb_here(colour_of(c)));
	for (k = 0; k < (wide > 20 ? 2 : 1); k++)
		GrLine(ui_window_id(grid), gc, x0 + (up ? k : 0), y0 + (up ? 0 : k),
		       x1 + (up ? k : 0), y1 + (up ? 0 : k));
}

static void c_shape(const int *x, const int *y, int n, int c)
{
	GR_POINT p[80];
	GR_GC_ID gc = ui_gc();
	int i;

	for (i = 0; i < n && i < 80; i++) {
		p[i].x = cv.x + cpx(x[i]);
		p[i].y = cv.y + cpx(y[i]);
	}
	GrSetGCForeground(gc, rgb_here(colour_of(c)));
	GrFillPoly(ui_window_id(grid), gc, i, p);
}

static struct pixfont *c_font(int size, int bold)
{
	/* 6 pixels at least */
	return grid_font(F_SANS, bold, size * cv.dpi < 6 * 144 ? 6 * 144 / cv.dpi + 1 : size,
			 cv.dpi);
}

static int c_wide(const u16 *s, int n, int size, int bold)
{
	measured = c_font(size, bold);
	return text_wide(s, n, WIDEST) * 1440 / cv.dpi;
}

static void c_text(const u16 *s, int n, int x, int y, int size, int bold, int c)
{
	static struct ink ink;
	struct pixfont *f = c_font(size, bold);
	int w = cpx(c_wide(s, n, size, bold)) + 6, up = size * cv.dpi / 144 + 3;

	ink_start(&ink, w, up + up / 3);
	ink_text(&ink, f, s, n, 2, up);
	ink_show(&ink, cv.x + cpx(x) - 2, cv.y + cpx(y) - up, colour_of(c), -1);
}

void chart_screen(const struct chart *c, int x, int y, int w, int h, int dpi)
{
	static const struct pen pen = { c_box, c_line, c_shape, c_wide, c_text };

	cv.x = x;
	cv.y = y;
	cv.w = w;
	cv.h = h;
	cv.dpi = dpi;
	chart_draw(c, &pen, c->w, c->h);
	ui_frame(grid, UI_GREY, x, y, w, h);
}

/* where a chart is; 0: out of sight */
static int chart_place(const struct chart *c, int *x, int *y, int *w, int *h)
{
	*x = x_of(c->col) + grid_px(c->dx);
	*y = y_of(c->row) + grid_px(c->dy);
	*w = grid_px(c->w);
	*h = grid_px(c->h);
	return *x < vw.w && *y < vw.h && *x + *w > vw.head && *y + *h > HEAD_H;
}

static u32 chart_was;

/* a chart that is partly scrolled away was drawn over the headings, or the
 * rows and columns that stay */
static void over_chart(const struct chart *c, int x, int y, int w, int h)
{
	int fx = vw.fc ? vw.c[vw.fc - 1].at + vw.c[vw.fc - 1].size : vw.head;
	int fy = vw.fr ? vw.r[vw.fr - 1].at + vw.r[vw.fr - 1].size : HEAD_H;
	int i, j, again = 0;

	for (j = 0; j < vw.nc && y < HEAD_H; j++)
		if (vw.c[j].at < x + w && vw.c[j].at + vw.c[j].size > x)
			vw.hc[j] = 0;
	for (i = 0; i < vw.nr && x < vw.head; i++)
		if (vw.r[i].at < y + h && vw.r[i].at + vw.r[i].size > y)
			vw.hr[i] = 0;
	if (x < vw.head && y < HEAD_H)
		paint_corner();
	if (c->col < vw.fc || x >= fx)
		fx = 0;
	if (c->row < vw.fr || y >= fy)
		fy = 0;
	for (i = 0; i < vw.nr; i++)
		for (j = 0; j < vw.nc; j++) {
			struct spot *p = AT(cell, i, j);

			p->paint = ((i < vw.fr && fy) || (j < vw.fc && fx)) &&
				vw.r[i].at < y + h && vw.r[i].at + vw.r[i].size > y &&
				vw.c[j].at < x + w && vw.c[j].at + vw.c[j].size > x;
			again |= p->paint;
		}
	if (again)
		paint_cells();
}

static int paint_charts(void)		/* did it? */
{
	struct chart *c;
	int x, y, w, h, i, j;
	u32 sum = 1;

	if (!vw.charts) {
		chart_was = 0;
		return 0;
	}
	/* a cell under one was drawn */
	for (c = SH->charts; c; c = c->next) {
		if (!chart_place(c, &x, &y, &w, &h))
			continue;
		sum = mix(mix(sum, chart_sum(c)), (u32)x << 16 ^ (u32)y);
		sum = mix(mix(sum, w << 16 | h), c == chart_sel);
		for (i = 0; i < vw.nr; i++)
			for (j = 0; j < vw.nc; j++)
				if (AT(cell, i, j)->paint && vw.r[i].at < y + h &&
				    vw.r[i].at + vw.r[i].size > y && vw.c[j].at < x + w &&
				    vw.c[j].at + vw.c[j].size > x)
					chart_was = 0;
	}
	if (sum == chart_was)
		return 0;
	chart_was = sum;
	for (c = SH->charts; c; c = c->next) {
		if (!chart_place(c, &x, &y, &w, &h))
			continue;
		chart_screen(c, x, y, w, h, vw.dpi);
		if (c == chart_sel)
			for (i = 0; i < 9; i++) {
				if (i == 4)
					continue;
				grid_fill(0, x + (i % 3) * (w - 6) / 2, y + i / 3 * (h - 6) / 2, 6, 6);
			}
		over_chart(c, x, y, w, h);
	}
	return 1;
}

/* a chart that isn't where it was: what it covered has to be drawn */
static void charts_moved(void)
{
	static struct { int id, x, y, w, h; } was[40];
	static int nwas;
	struct chart *c;
	int i, j, k, n = 0, x, y, w, h, keep[40];

	for (k = 0; k < nwas; k++)
		keep[k] = 0;
	vw.charts = 0;
	for (c = SH->charts; c; c = c->next) {
		if (!chart_place(c, &x, &y, &w, &h))
			continue;
		vw.charts++;
		for (k = 0; k < nwas; k++)
			if (was[k].id == c->id && was[k].x == x && was[k].y == y &&
			    was[k].w == w && was[k].h == h)
				keep[k] = 1;
	}
	for (k = 0; k < nwas; k++) {
		if (keep[k])
			continue;
		for (i = 0; i < vw.nr; i++)
			for (j = 0; j < vw.nc; j++)
				if (vw.r[i].at < was[k].y + was[k].h &&
				    vw.r[i].at + vw.r[i].size > was[k].y &&
				    vw.c[j].at < was[k].x + was[k].w &&
				    vw.c[j].at + vw.c[j].size > was[k].x)
					AT(cell, i, j)->paint = 1;
	}
	for (c = SH->charts; c && n < 40; c = c->next)
		if (chart_place(c, &x, &y, &w, &h)) {
			was[n].id = c->id;
			was[n].x = x;
			was[n].y = y;
			was[n].w = w;
			was[n++].h = h;
		}
	nwas = n;
}

/* ---------- putting it together ---------- */

/* which of the last rows (columns) is this one now, or -1; how far it moved */
static int match(const struct strip *a, int na, const struct strip *b, int nb, int nfix,
		 int fixb, short *to, int *by)
{
	int i, k = 0, any = 0;

	for (i = 0; i < na; i++) {
		if (i == nfix && k < fixb)
			k = fixb;
		while (k < nb && b[k].i < a[i].i)
			k++;
		to[i] = -1;
		if (k < nb && b[k].i == a[i].i && b[k].size == a[i].size && (i < nfix) == (k < fixb)) {
			to[i] = k;
			if (i >= nfix && !any) {
				any = 1;
				*by = a[i].at - b[k].at;
			}
		}
	}
	return any;
}

static void scroll_area(int x, int y, int dx, int dy)
{
	int w = vw.w - x, h = vw.h - y;
	int sx = dx < 0 ? -dx : 0, sy = dy < 0 ? -dy : 0;

	if (w - abs(dx) <= 0 || h - abs(dy) <= 0)
		return;
	ui_copy_area(grid, x + sx, y + sy, w - abs(dx), h - abs(dy),
		     x + (dx > 0 ? dx : 0), y + (dy > 0 ? dy : 0));
}

static void bars(void)
{
	struct sheet *s = SH;
	int rows, cols, page = grid_page(0), wide = grid_page(1), all;

	extent(s, &rows, &cols);
	all = rows > s->row + 1 ? rows : s->row + 1;
	all = (all > s->top + page ? all : s->top + page) + (page > 10 ? 10 : page);
	if (all > MAXROW)
		all = MAXROW;
	ui_range(upright, all - s->fr, page, 1);
	ui_set_value(upright, s->top - s->fr);
	all = cols > s->col0 + 1 ? cols : s->col0 + 1;
	all = (all > s->left + wide ? all : s->left + wide) + 3;
	if (all > MAXCOL)
		all = MAXCOL;
	ui_range(across, all - s->fc, wide, 1);
	ui_set_value(across, s->left - s->fc);
}

void grid_update(void)
{
	short or[MAXV], oc[MAXV];
	int i, j, n, dx = 0, dy = 0, keep, by_r, by_c, boxed = 0;
	struct spot *t;

	if (!grid || !ui_window_id(grid) || !nsheets)
		return;
	if (ui_undrawn(grid, &i, &j, &dx, &dy))
		grid_uncover(i, j, dx, dy);	/* before it is moved about */
	dx = dy = 0;
	last = vw;
	t = old;
	old = cell;
	cell = t;
	i = old_cap;
	old_cap = cells_cap;
	cells_cap = i;
	measure();
	n = vw.nr * vw.nc;
	if (n + 1 > cells_cap) {
		cells_cap = n + 200;
		free(cell);
		cell = xalloc(cells_cap * sizeof(*cell));
	}
	keep = !all_new && last.s == vw.s && last.dpi == vw.dpi && last.head == vw.head &&
		last.w == vw.w && last.h == vw.h;
	by_r = by_c = 0;
	for (i = 0; i < MAXV; i++)
		or[i] = oc[i] = -1;
	if (keep || (!all_new && last.s == vw.s && last.dpi == vw.dpi)) {
		by_r = match(vw.r, vw.nr, last.r, last.nr, vw.fr, last.fr, or, &dy);
		by_c = match(vw.c, vw.nc, last.c, last.nc, vw.fc, last.fc, oc, &dx);
	}
	if (vw.nr && vw.nc) {
		gather(or, oc);
		merges();
		overlaps();
		sum_up_all();
	}
	if (last.fr != vw.fr || last.fc != vw.fc || !by_r || !by_c || (dx && dy) ||
	    ((dx || dy) && (last.charts || box_w)))
		keep = 0;
	/* what stays in sight */
	if (keep && dy)
		scroll_area(0, vw.fr ? vw.r[vw.fr - 1].at + vw.r[vw.fr - 1].size : HEAD_H, 0, dy);
	if (keep && dx)
		scroll_area(vw.fc ? vw.c[vw.fc - 1].at + vw.c[vw.fc - 1].size : vw.head, 0, dx, 0);
	for (i = 0; i < vw.nr; i++) {
		/* it was moved, but only part of it was there */
		int r = keep ? or[i] : -1;

		if (r >= 0 && last.r[r].at + (i < vw.fr ? 0 : dy) != vw.r[i].at)
			r = -1;
		if (r >= 0 && dy && i >= vw.fr && last.r[r].at + last.r[r].size > last.h)
			r = -1;
		vw.hr[i] = r >= 0 ? last.hr[r] : 0;
		/* a heading's sum has its place in it */
		if (r >= 0 && dy && i >= vw.fr && last.hr[r]) {
			int k, on = -1;

			for (k = 0; k < 2; k++)
				if (last.hr[r] == mix(mix(last.r[r].i, last.r[r].at << 16 |
							  last.r[r].size), k + 1))
					on = k;
			vw.hr[i] = on < 0 ? 0 : mix(mix(vw.r[i].i, vw.r[i].at << 16 |
							vw.r[i].size), on + 1);
		}
		for (j = 0; j < vw.nc; j++) {
			int c = oc[j];
			struct spot *p = AT(cell, i, j);

			if (r < 0 || c < 0 || last.c[c].at + (j < vw.fc ? 0 : dx) != vw.c[j].at ||
			    (dx && j >= vw.fc && last.c[c].at + last.c[c].size > last.w))
				p->paint = 1;
			else
				p->paint = old[r * last.nc + c].sum != p->sum;
		}
	}
	for (j = 0; j < vw.nc; j++) {
		int c = keep ? oc[j] : -1;

		if (c >= 0 && (last.c[c].at + (j < vw.fc ? 0 : dx) != vw.c[j].at ||
			       (dx && j >= vw.fc && last.c[c].at + last.c[c].size > last.w)))
			c = -1;
		vw.hc[j] = 0;
		if (c >= 0) {
			int k;

			for (k = 0; k < 2; k++)
				if (last.hc[c] == mix(mix(last.c[c].i, last.c[c].at << 16 |
							  last.c[c].size), k + 1))
					vw.hc[j] = mix(mix(vw.c[j].i, vw.c[j].at << 16 |
							   vw.c[j].size), k + 1);
		}
	}
	charts_moved();
	if (box_w)				/* is something drawn under it? */
		for (i = 0; i < vw.nr; i++)
			for (j = 0; j < vw.nc; j++)
				if (AT(cell, i, j)->paint && vw.r[i].at < box_y + box_h &&
				    vw.r[i].at + vw.r[i].size > box_y && vw.c[j].at < box_x + box_w &&
				    vw.c[j].at + vw.c[j].size > box_x)
					boxed = 1;
	paint_cells();
	if (paint_charts() && box_w)
		boxed = 1;
	paint_heads(!keep);
	if (boxed || (box_w && !keep))
		edit_draw();
	all_new = 0;
	pix_trim();
	bars();
}

void grid_new(void)
{
	all_new = 1;
	grid_update();
}

/* what is there has to be drawn again: at the next grid_update(), which may
 * also move it */
void grid_uncover(int x, int y, int w, int h)
{
	int i, j;

	if (vw.w != ui_width_of(grid) || vw.h != ui_height_of(grid) || !cell || vw.s != SH) {
		all_new = 1;
		return;
	}
	for (i = 0; i < vw.nr; i++) {
		if (vw.r[i].at >= y + h || vw.r[i].at + vw.r[i].size <= y)
			continue;
		if (x < vw.head)
			vw.hr[i] = 0;
		for (j = 0; j < vw.nc; j++)
			if (vw.c[j].at < x + w && vw.c[j].at + vw.c[j].size > x)
				AT(cell, i, j)->sum = 0;
	}
	for (j = 0; j < vw.nc; j++)
		if (y < HEAD_H && vw.c[j].at < x + w && vw.c[j].at + vw.c[j].size > x)
			vw.hc[j] = 0;
	if (x < vw.head && y < HEAD_H)
		all_new = 1;
	/* on a chart */
	chart_was = 0;
}

static void draw(struct ui *c, int x, int y, int w, int h)
{
	(void)c;
	if (!nsheets)
		return;
	grid_uncover(x, y, w, h);
	grid_update();
	if (box_w && box_x < x + w && box_x + box_w > x && box_y < y + h && box_y + box_h > y)
		edit_draw();
}

static void slid(struct ui *w)
{
	if (w == upright)
		SH->top = SH->fr + ui_value(w);
	else
		SH->left = SH->fc + ui_value(w);
	grid_update();
}

struct ui *grid_bar(struct ui *in)
{
	across = ui_scrollbar(in, 0, slid);
	return across;
}

void grid_make(struct ui *in)
{
	grid = ui_canvas(in, 200, 80, draw);
	ui_grow(grid, 1);
	upright = ui_scrollbar(in, 1, slid);
}

/* ---------- the mouse ---------- */

int grid_at(int x, int y, int *row, int *col)
{
	int i, j, zone = Z_CELL, k;
	struct chart *c;

	chart_here = NULL;
	*row = *col = 0;
	if (!vw.nr || !vw.nc)
		return Z_NONE;
	for (i = 0; i < vw.nr - 1 && y >= vw.r[i].at + vw.r[i].size; i++)
		;
	for (j = 0; j < vw.nc - 1 && x >= vw.c[j].at + vw.c[j].size; j++)
		;
	*row = vw.r[i].i;
	*col = vw.c[j].i;
	if (x < 0 || y < 0 || x >= vw.w || y >= vw.h)
		return Z_NONE;
	if (y < HEAD_H && x < vw.head)
		return Z_CORNER;
	if (y < HEAD_H) {
		k = vw.c[j].at + vw.c[j].size;
		if (x >= k - 3 && x < k + 4)
			return Z_COLEDGE;
		if (j && x < vw.c[j].at + 3) {
			*col = vw.c[j - 1].i;
			return Z_COLEDGE;
		}
		return Z_COLS;
	}
	if (x < vw.head) {
		k = vw.r[i].at + vw.r[i].size;
		if (y >= k - 3 && y < k + 3)
			return Z_ROWEDGE;
		if (i && y < vw.r[i].at + 2) {
			*row = vw.r[i - 1].i;
			return Z_ROWEDGE;
		}
		return Z_ROWS;
	}
	for (c = SH->charts; c; c = c->next) {
		int cx, cy, cw, ch;

		if (chart_place(c, &cx, &cy, &cw, &ch) && x >= cx && x < cx + cw && y >= cy &&
		    y < cy + ch) {
			chart_here = c;
			zone = x >= cx + cw - 9 && y >= cy + ch - 9 ? Z_CHARTEDGE : Z_CHART;
		}
	}
	if (chart_here)
		return zone;
	{
		const struct spot *p = AT(cell, i, j);
		int ex = vw.c[j].at + vw.c[j].size, ey = vw.r[i].at + vw.r[i].size;

		if (p->extra & EX_HANDLE && x >= ex - 8 && y >= ey - 8)
			return Z_FILL;
		if (p->extra & EX_FILTER && x >= ex - 16 && y >= ey - 16)
			return Z_FILTER;
	}
	return Z_CELL;
}
