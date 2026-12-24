/*
 * paper.c - the sheets on pages, as a PDF: every sheet that isn't hidden and
 * has something in it, its cells from top to bottom and then the columns that
 * found no room at the side. Lengths are PT.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "celltext.h"
#include "chart.h"
#include "paper.h"

#define EDGE	(INCH * 3 / 4)		/* the margins */
#define HEAD_W	(480 * TWIP)		/* row numbers, if they are printed */
#define HEAD_H	(260 * TWIP)

static struct sheet *s;
static struct area all;			/* what is printed */
static int *cx, *ry;			/* the columns' and rows' places */
static int *cbreak, *rbreak, nc, nr;	/* the first ones of each page, and the end */
static int scale;			/* thousandths */
static int page_w, page_h;		/* what a page has room for, scaled */
static struct face *face;

static int face_adv(int c)
{
	return face_width(face, c);
}

static int empty(int row, int col)
{
	const struct cell *c = cell_at(s, row, col);

	return (!c || c->type == C_NONE) && !merge_at(s, row, col);
}

/* the pages of a sheet; 0: there is nothing on it */
static int plan(struct sheet *t)
{
	int rows, cols, i, k, w = t->a4 ? 11906 : 12240, h = t->a4 ? 16838 : 15840, room_w, room_h;
	const struct chart *c;
	long long wide = 0;

	s = t;
	if (t->landscape) {
		i = w;
		w = h;
		h = i;
	}
	room_w = w * TWIP - 2 * EDGE;
	room_h = h * TWIP - 2 * EDGE;
	extent(t, &rows, &cols);
	/* cells with nothing in them but lines or a colour count too */
	all = (struct area){ 0, 0, rows - 1, cols - 1 };
	for (c = t->charts; c; c = c->next) {
		int x = c->dx + c->w, y = c->dy + c->h;

		for (i = c->col; x > 0 && i < MAXCOL - 1; i++)
			x -= col_width(t, i);
		for (k = c->row; y > 0 && k < MAXROW - 1; k++)
			y -= row_high(t, k);
		if (i - 1 > all.c1)
			all.c1 = i - 1;
		if (k - 1 > all.r1)
			all.r1 = k - 1;
	}
	for (i = 0; i < t->nmerge; i++)
		if (t->merge[i].r0 <= all.r1 && t->merge[i].c0 <= all.c1) {
			if (t->merge[i].r1 > all.r1)
				all.r1 = t->merge[i].r1;
			if (t->merge[i].c1 > all.c1)
				all.c1 = t->merge[i].c1;
		}
	/* text that goes on over the empty cells behind the last column */
	for (i = 0; i < t->ncol; i++) {
		w = col_width(t, i);
		for (k = 0; k < t->col[i].n; k++) {
			const struct cell *q = &t->col[i].c[k];
			int x, j;

			if (q->type != C_STR || (int)strlen(q->s->s) * 80 < w ||
			    xfs[q->style].wrap || xfs[q->style].halign == H_RIGHT)
				continue;
			x = ct_wide(t, q->row, i) - 40;
			for (j = i; j < MAXCOL - 1 && x > 0; j++) {
				if (j > i && !empty(q->row, j))
					break;
				x -= col_width(t, j);
			}
			if (j - 1 > all.c1)
				all.c1 = j - 1;
		}
	}
	if (t->print.r0 >= 0) {
		all.r0 = t->print.r0;
		all.c0 = t->print.c0;
		all.r1 = t->print.r1 < all.r1 ? t->print.r1 : all.r1;
		all.c1 = t->print.c1 < all.c1 ? t->print.c1 : all.c1;
	}
	if (all.r1 < all.r0 || all.c1 < all.c0)
		return 0;
	for (i = all.c0; i <= all.c1; i++)
		wide += (long long)col_width(t, i) * TWIP;
	if (t->print_heads)
		wide += HEAD_W;
	scale = 1000;
	if (t->fit && wide > room_w)
		scale = (int)((long long)room_w * 1000 / wide);
	if (scale < 100)
		scale = 100;
	page_w = (int)((long long)room_w * 1000 / scale) + 100;
	page_h = (int)((long long)room_h * 1000 / scale) + 100;
	if (t->print_heads) {
		page_w -= HEAD_W;
		page_h -= HEAD_H;
	}
	cx = xrealloc(cx, (all.c1 - all.c0 + 3) * sizeof(int));
	cbreak = xrealloc(cbreak, (all.c1 - all.c0 + 3) * sizeof(int));
	ry = xrealloc(ry, (all.r1 - all.r0 + 3) * sizeof(int));
	rbreak = xrealloc(rbreak, (all.r1 - all.r0 + 3) * sizeof(int));
	/* cx, ry: from the page's corner */
	cbreak[0] = all.c0;
	for (i = all.c0, k = 0, nc = 1; i <= all.c1; i++) {
		w = col_width(t, i) * TWIP;
		if (k && k + w > page_w) {
			cbreak[nc++] = i;
			k = 0;
		}
		cx[i - all.c0] = k;
		k += w;
	}
	cx[i - all.c0] = k;
	cbreak[nc] = i;
	rbreak[0] = all.r0;
	for (i = all.r0, k = 0, nr = 1; i <= all.r1; i++) {
		h = row_high(t, i) * TWIP;
		if (k && k + h > page_h) {
			rbreak[nr++] = i;
			k = 0;
		}
		ry[i - all.r0] = k;
		k += h;
	}
	ry[i - all.r0] = k;
	rbreak[nr] = i;
	return nc * nr;
}

int paper_pages(void)
{
	return plan(SH);
}

/* ---------- a page ---------- */

static int ox, oy;			/* the cells' corner on it */
static int r0, c0, r1, c1;		/* the cells on it; r1, c1 aren't */

static int x_at(int col)		/* also a column before the page, or behind */
{
	int x, i;

	if (col >= c0 && col < c1)
		return cx[col - all.c0];
	if (col < c0) {
		for (x = 0, i = col; i < c0; i++)
			x -= col_width(s, i) * TWIP;
		return x;
	}
	for (x = cx[c1 - 1 - all.c0], i = c1 - 1; i < col; i++)
		x += col_width(s, i) * TWIP;
	return x;
}

static int y_at(int row)
{
	int y, i;

	if (row >= r0 && row < r1)
		return ry[row - all.r0];
	if (row < r0) {
		for (y = 0, i = row; i < r0; i++)
			y -= row_high(s, i) * TWIP;
		return y;
	}
	for (y = ry[r1 - 1 - all.r0], i = r1 - 1; i < row; i++)
		y += row_high(s, i) * TWIP;
	return y;
}

/* the text of a cell that has the place x, y, w, h */
static void text(int row, int col, int x, int y, int w, int h, int merged)
{
	int left, right, l, i, lh, top, over = 0, x0 = x, x1 = x + w, rgb, high = 0;
	static int px[CT_MAX + 1];

	if (!ct_get(s, row, col))
		return;
	left = x + CT_PAD * TWIP;
	right = x + w - CT_PAD * TWIP;
	if (ct.x->indent) {
		if (ct.align == H_RIGHT)
			right -= ct.x->indent * CT_INDENT * TWIP;
		else
			left += ct.x->indent * CT_INDENT * TWIP;
	}
	face = face_get(ct.family, ct.style, ct.x->size);
	ct_fit(right - left + 2 * CT_PAD * TWIP, face_adv);
	ct_lines(right - left);
	rgb = ct.colour == NO_COLOUR ? 0 : ct.colour;
	lh = face->up + face->down;
	high = ct.lines * lh;
	top = ct.x->valign == VA_TOP ? y + TWIP * 15 : ct.x->valign == VA_MIDDLE ?
		y + (h - high) / 2 : y + h - high - TWIP * 15;
	if (top < y && ct.lines > 1)
		top = y;
	for (l = 0; l < ct.lines; l++) {
		const u16 *t = ct.s + ct.line[l].from;
		int n = ct.line[l].n, tw = 0, at;

		if (top + l * lh > y + h)
			break;
		while (l + 1 < ct.lines && n > 0 && t[n - 1] == ' ')
			n--;
		for (i = 0; i < n; ) {
			int k = i, a = face_width(face, u16_get(t, n, &i));

			while (k < i)
				px[k++] = tw;
			tw += a;
		}
		px[n] = tw;
		at = ct.align == H_LEFT ? left : ct.align == H_RIGHT ? right - tw :
			left + (right - left - tw) / 2;
		if (!over && (at < x || at + tw > x + w || high > h)) {
			/* over the empty cells beside it, but not further */
			over = 1;
			if (ct.kind == CT_TEXT && !ct.x->wrap && !merged && ct.lines == 1) {
				for (i = col + 1; at + tw > x1 && i < c1 && empty(row, i); i++)
					x1 += col_width(s, i) * TWIP;
				for (i = col - 1; at < x0 && i >= c0 && empty(row, i); i--)
					x0 -= col_width(s, i) * TWIP;
			}
			pdf_clip(x0, y, x1 - x0, h);
		}
		for (i = 0; i <= n; i++)
			px[i] += at;
		pdf_text(ct.family, ct.style, ct.x->size, rgb, t, px, n, top + l * lh + face->up);
		if (ct.x->under)
			pdf_box(at, top + l * lh + face->up + ct.x->size * PT / 20, tw,
				ct.x->size * PT / 32, rgb);
		if (ct.x->strike)
			pdf_box(at, top + l * lh + face->up - ct.x->size * PT / 8, tw,
				ct.x->size * PT / 32, rgb);
	}
	if (over)
		pdf_unclip();
}

static void side(const struct xf *x, int b, int x0, int y0, int x1, int y1)
{
	int k = x->line[b], rgb = x->lcol[b] == NO_COLOUR ? 0 : x->lcol[b];
	int wide = k == LN_THICK ? PT * 2 : k == LN_MEDIUM ? PT * 3 / 2 : PT / 2, i;

	if (!k)
		return;
	if (k == LN_DOTS) {
		if (y0 == y1)
			for (i = x0; i < x1; i += 3 * PT)
				pdf_line(i, y0, i + PT < x1 ? i + PT : x1, y1, wide, rgb);
		else
			for (i = y0; i < y1; i += 3 * PT)
				pdf_line(x0, i, x1, i + PT < y1 ? i + PT : y1, wide, rgb);
		return;
	}
	pdf_line(x0, y0, x1, y1, wide, rgb);
	if (k == LN_DOUBLE) {
		i = 3 * PT / 2;
		if (y0 == y1)
			pdf_line(x0, y0 - i, x1, y1 - i, wide, rgb);
		else
			pdf_line(x0 - i, y0, x1 - i, y1, wide, rgb);
	}
}

static void word(const char *t, int x, int y, int where, int size)
{
	static u16 u[300];
	static int px[301];
	struct face *f = face_get(F_SANS, 0, size);
	int n = u16_of(t, strlen(t) > 299 ? 299 : strlen(t), u), i, w = 0;

	for (i = 0; i < n; ) {
		int k = i, a = face_width(f, u16_get(u, n, &i));

		while (k < i)
			px[k++] = w;
		w += a;
	}
	px[n] = w;
	for (i = 0; i <= n; i++)
		px[i] += where < 0 ? x : where ? x - w : x - w / 2;
	pdf_text(F_SANS, 0, size, 0, u, px, n, y);
}

/* ---------- a chart's pen ---------- */

static int chx, chy;

static void p_box(int x, int y, int w, int h, int rgb)
{
	pdf_box(chx + x * TWIP, chy + y * TWIP, w * TWIP, h * TWIP, rgb);
}

static void p_line(int x0, int y0, int x1, int y1, int wide, int rgb)
{
	pdf_line(chx + x0 * TWIP, chy + y0 * TWIP, chx + x1 * TWIP, chy + y1 * TWIP,
		 wide * TWIP, rgb);
}

static void p_shape(const int *x, const int *y, int n, int rgb)
{
	int a[80], b[80], i;

	for (i = 0; i < n && i < 80; i++) {
		a[i] = chx + x[i] * TWIP;
		b[i] = chy + y[i] * TWIP;
	}
	pdf_shape(a, b, i, rgb);
}

static int p_wide(const u16 *t, int n, int size, int bold)
{
	struct face *f = face_get(F_SANS, bold, size);
	int i, w = 0;

	for (i = 0; i < n; )
		w += face_width(f, u16_get(t, n, &i));
	return w / TWIP + 1;
}

static void p_text(const u16 *t, int n, int x, int y, int size, int bold, int rgb)
{
	struct face *f = face_get(F_SANS, bold, size);
	int px[402], i, w = 0;

	if (n > 400)
		n = 400;
	for (i = 0; i < n; ) {
		int k = i, a = face_width(f, u16_get(t, n, &i));

		while (k < i)
			px[k++] = chx + x * TWIP + w;
		w += a;
	}
	px[n] = chx + x * TWIP + w;
	pdf_text(F_SANS, bold, size, rgb, t, px, n, chy + y * TWIP);
}

static void charts(void)
{
	static const struct pen pen = { p_box, p_line, p_shape, p_wide, p_text };
	const struct chart *c;
	int w = x_at(c1), h = y_at(r1);

	for (c = s->charts; c; c = c->next) {
		int x = x_at(c->col) + c->dx * TWIP, y = y_at(c->row) + c->dy * TWIP;

		if (x >= w || y >= h || x + c->w * TWIP <= 0 || y + c->h * TWIP <= 0)
			continue;
		chx = ox + x;
		chy = oy + y;
		pdf_clip(ox, oy, w, h);
		chart_draw(c, &pen, c->w, c->h);
		pdf_line(chx, chy, chx + c->w * TWIP, chy, PT / 2, 0x808080);
		pdf_line(chx, chy, chx, chy + c->h * TWIP, PT / 2, 0x808080);
		pdf_line(chx + c->w * TWIP, chy, chx + c->w * TWIP, chy + c->h * TWIP, PT / 2,
			 0x808080);
		pdf_line(chx, chy + c->h * TWIP, chx + c->w * TWIP, chy + c->h * TWIP, PT / 2,
			 0x808080);
		pdf_unclip();
	}
}

/* ---------- all of it ---------- */

static void one_page(void)
{
	int r, c, w = x_at(c1), h = y_at(r1), k;
	char t[20];

	/* the grounds first, then letters, which may reach over other cells */
	for (r = r0; r < r1; r++) {
		if (!row_high(s, r))
			continue;
		for (c = c0; c < c1; c = k) {
			int back = xfs[style_at(s, r, c)].back;

			k = c + 1;
			if (back == NO_COLOUR)
				continue;
			while (k < c1 && xfs[style_at(s, r, k)].back == back)
				k++;
			pdf_box(ox + x_at(c), oy + y_at(r), x_at(k) - x_at(c),
				row_high(s, r) * TWIP, back);
		}
	}
	if (s->print_grid) {
		for (r = r0; r <= r1; r++)
			pdf_line(ox, oy + y_at(r), ox + w, oy + y_at(r), PT / 4, 0x808080);
		for (c = c0; c <= c1; c++)
			pdf_line(ox + x_at(c), oy, ox + x_at(c), oy + h, PT / 4, 0x808080);
	}
	if (s->print_heads) {
		for (r = r0; r < r1; r++)
			if (row_high(s, r)) {
				snprintf(t, sizeof(t), "%d", r + 1);
				word(t, ox - 100 * TWIP, oy + y_at(r + 1) - 70 * TWIP, 1, 18);
			}
		for (c = c0; c < c1; c++)
			if (col_width(s, c)) {
				col_name(t, c);
				word(t, ox + (x_at(c) + x_at(c + 1)) / 2, oy - 70 * TWIP, 0, 18);
			}
	}
	for (k = 0; k < s->nmerge; k++) {
		const struct area *m = &s->merge[k];
		const struct xf *x;
		int x0, y0, mw, mh;

		if (m->r0 >= r1 || m->r1 < r0 || m->c0 >= c1 || m->c1 < c0)
			continue;
		x0 = x_at(m->c0);
		y0 = y_at(m->r0);
		mw = x_at(m->c1 + 1) - x0;
		mh = y_at(m->r1 + 1) - y0;
		x = &xfs[style_at(s, m->r0, m->c0)];
		pdf_clip(ox, oy, w, h);
		pdf_box(ox + x0 + PT / 4, oy + y0 + PT / 4, mw - PT / 2, mh - PT / 2,
			x->back == NO_COLOUR ? 0xFFFFFF : x->back);
		pdf_unclip();
		text(m->r0, m->c0, ox + x0, oy + y0, mw, mh, 1);
	}
	for (c = c0; c < c1 && c < s->ncol; c++) {
		const struct col *q = &s->col[c];

		if (!col_width(s, c))
			continue;
		for (k = col_first(q, r0); k < q->n && q->c[k].row < r1; k++) {
			r = q->c[k].row;
			if (q->c[k].type != C_NONE && row_high(s, r) && !merge_at(s, r, c))
				text(r, c, ox + x_at(c), oy + y_at(r), col_width(s, c) * TWIP,
				     row_high(s, r) * TWIP, 0);
		}
	}
	for (c = c0; c < c1 && c < s->ncol; c++) {	/* lines */
		const struct col *q = &s->col[c];

		for (k = col_first(q, r0); k < q->n && q->c[k].row < r1; k++) {
			const struct xf *x = &xfs[q->c[k].style];
			int x0 = ox + x_at(c), y0 = oy + y_at(q->c[k].row), x1, y1;

			if (!x->line[0] && !x->line[1] && !x->line[2] && !x->line[3])
				continue;
			x1 = x0 + col_width(s, c) * TWIP;
			y1 = y0 + row_high(s, q->c[k].row) * TWIP;
			side(x, B_LEFT, x0, y0, x0, y1);
			side(x, B_RIGHT, x1, y0, x1, y1);
			side(x, B_TOP, x0, y0, x1, y0);
			side(x, B_BOTTOM, x0, y1, x1, y1);
		}
	}
	charts();
}

int paper_write(const char *path)
{
	const char *t = strrchr(path, '/');
	int i, a, b, any = 0;
	char foot[200];

	if (!pdf_start(path, t ? t + 1 : path))
		return 0;
	for (i = 0; i < nsheets; i++) {
		int w, h, n;

		if (sheets[i]->hidden || !(n = plan(sheets[i])))
			continue;
		w = (s->a4 ? 11906 : 12240) * TWIP;
		h = (s->a4 ? 16838 : 15840) * TWIP;
		if (s->landscape) {
			a = w;
			w = h;
			h = a;
		}
		for (a = 0; a < nc; a++)
			for (b = 0; b < nr; b++) {
				pdf_page(w, h);
				any = 1;
				if (n > 1) {
					snprintf(foot, sizeof(foot), "%.100s - %d of %d", s->name,
						 a * nr + b + 1, n);
					word(foot, w / 2, h - EDGE / 2, 0, 18);
				}
				if (scale != 1000)
					pdf_scale(scale);
				ox = (int)((long long)EDGE * 1000 / scale);
				oy = ox;
				if (s->print_heads) {
					ox += HEAD_W;
					oy += HEAD_H;
				}
				c0 = cbreak[a];
				c1 = cbreak[a + 1];
				r0 = rbreak[b];
				r1 = rbreak[b + 1];
				one_page();
			}
	}
	if (!any)
		pdf_page(12240 * TWIP, 15840 * TWIP);
	return pdf_end();
}
