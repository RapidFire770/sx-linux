/*
 * pdftext.c - a line of text in a PDF: a document's, a slide's.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include "doc.h"

static int line_y, line_foot, line_h, line_colx;

static void piece(const struct piece *q)
{
	const struct look *l = q->look;
	int x[MAXLINE + 1], left = line_colx, n = q->n, i, foot = line_foot - q->rise;
	int wide = q->x[n] - q->x[0], rgb = l->colour == NO_COLOUR ? 0 : l->colour;
	int family = q->f->family, style = q->f->style;

	if (q->from >= 0 && l->back != NO_COLOUR)
		pdf_box(left + q->x[0], line_y, wide, line_h, l->back);
	if (q->kind == PC_PICT) {
		pdf_pict(q->obj->pict, left + q->x[0], line_foot - q->obj->h * TWIP,
			 q->obj->w * TWIP, q->obj->h * TWIP);
		return;
	}
	if (q->kind == PC_TAB) {
		static const u16 dot[] = { '.' };
		int w = face_width(q->f, '.') * 3 / 2, at;

		if (q->lead)
			for (at = (q->x[0] / w + 1) * w; at + w <= q->x[1]; at += w) {
				x[0] = left + at;
				pdf_text(family, style, q->size, rgb, dot, x, 1, foot);
			}
	} else {
		for (i = 0; i <= n; i++)
			x[i] = left + q->x[i];
		pdf_text(family, style, q->size, rgb, q->s, x, n, foot);
	}
	if (q->from < 0)
		return;
	if (l->under)
		pdf_box(left + q->x[0], foot + q->size * PT / 20, wide,
			q->size * PT / 32, rgb);
	if (l->strike)
		pdf_box(left + q->x[0], foot - q->size * PT / 8, wide,
			q->size * PT / 32, rgb);
	if (l->link)
		pdf_link(left + q->x[0], line_y, wide, line_h, links[l->link]);
}

void pdf_words(struct para *p, int l, int x, int y)
{
	line_colx = x;
	line_y = y;
	line_h = p->l[l].h;
	line_foot = y + p->l[l].up;
	line_pieces(p, l, piece);
}
