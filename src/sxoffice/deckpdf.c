/*
 * deckpdf.c - slides as a PDF, a page for each; and, for handing out, several
 * on a page or each with its notes.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "deck.h"

/* a blend is drawn in strips */
#define STRIPS	48

static int between(int a, int b, int i)
{
	int v = 0, k;

	for (k = 0; k < 24; k += 8)
		v |= ((a >> k & 255) + ((b >> k & 255) - (a >> k & 255)) * i / (STRIPS - 1)) << k;
	return v;
}

static void blend(const struct fill *f, int x, int y, int w, int h)
{
	int cx = x + w / 2, cy = y + h / 2, i, k, px[24], py[24], from[2] = { 0, 4 };

	if (f->round && f->clear) {	/* they would lie over one another */
		pdf_box(x, y, w, h, between(f->a, f->b, STRIPS / 2));
		return;
	}
	if (f->round) {
		pdf_box(x, y, w, h, f->b);
		from[1] = 24;
		for (i = STRIPS - 1; i >= 0; i--) {
			for (k = 0; k < 24; k++) {
				long long r = (long long)(i + 1) * 7 * w / 10 / STRIPS;

				px[k] = cx + (int)(r * sine((k * 15 + 90) * 16) >> 16);
				r = (long long)(i + 1) * 7 * h / 10 / STRIPS;
				py[k] = cy + (int)(r * sine(k * 15 * 16) >> 16);
			}
			pdf_shapes(px, py, from, 1, between(f->a, f->b, i));
		}
		return;
	}
	{
		int co = sine((f->angle + 90) * 16), si = sine(f->angle * 16);
		/* half as long as the box in this direction */
		int len = (int)(((long long)w * abs(co) + (long long)h * abs(si)) >> 17);
		int wide = w + h;

		for (i = 0; i < STRIPS; i++) {
			/* to the end, so that nothing shows between two */
			int a = -len + (int)(2LL * len * i / STRIPS), b = len;

			if (f->clear)
				b = -len + (int)(2LL * len * (i + 1) / STRIPS);

			px[0] = a; py[0] = -wide;
			px[1] = b; py[1] = -wide;
			px[2] = b; py[2] = wide;
			px[3] = a; py[3] = wide;
			for (k = 0; k < 4; k++) {
				long long u = px[k], v = py[k];

				px[k] = cx + (int)((u * co - v * si) >> 16);
				py[k] = cy + (int)((u * si + v * co) >> 16);
			}
			pdf_shapes(px, py, from, 1, between(f->a, f->b, i));
		}
	}
}

/* only the closed pieces have an inside */
static int inside(const struct outline *o, int *x, int *y, int *from)
{
	int k, i, n = 0, pieces = 0;

	for (k = 0; k < o->pieces; k++) {
		if (!o->closed[k])
			continue;
		from[pieces++] = n;
		for (i = o->from[k]; i < o->from[k + 1]; i++, n++) {
			x[n] = o->x[i];
			y[n] = o->y[i];
		}
	}
	from[pieces] = n;
	return pieces;
}

static void fill(const struct outline *o, const struct fill *f, int x, int y, int w, int h)
{
	static int px[MAXPOINTS], py[MAXPOINTS], from[60];
	int pieces = inside(o, px, py, from);

	if (!pieces)
		return;
	if (f->clear)
		pdf_clear(f->clear);
	if (f->kind == FL_PLAIN) {
		pdf_shapes(px, py, from, pieces, f->a);
		pdf_clear(0);
		return;
	}
	pdf_clip_shape(px, py, from, pieces);
	if (f->kind == FL_BLEND)
		blend(f, x, y, w, h);
	else if (f->kind == FL_PICT && f->pict)
		pdf_pict(f->pict, x, y, w, h);
	pdf_unclip();		/* that also ends the clearness */
	pdf_clear(0);
}

static void stroke(const struct outline *o, int wide, int dash, int rgb)
{
	int k;

	for (k = 0; k < o->pieces; k++)
		pdf_stroke(o->x + o->from[k], o->y + o->from[k], o->from[k + 1] - o->from[k],
			   o->closed[k], wide, dash, rgb);
}

static void text(struct story *s, int p, int l, int x, int y)
{
	pdf_words(s->p[p], l, x, y);
}

static void pict(struct pict *p, int x, int y, int w, int h, const int *cut, int fliph, int flipv)
{
	int left = 1000 - cut[0] - cut[2], high = 1000 - cut[1] - cut[3];
	int cutting = (cut[0] || cut[1] || cut[2] || cut[3]) && left > 0 && high > 0;

	if (!p)
		return;
	if (fliph || flipv)
		pdf_turn(0, x + w / 2, y + h / 2, fliph, flipv);
	if (cutting) {
		int aw = (int)((long long)w * 1000 / left), ah = (int)((long long)h * 1000 / high);

		pdf_clip(x, y, w, h);
		pdf_pict(p, x - (int)((long long)aw * cut[0] / 1000),
			 y - (int)((long long)ah * cut[1] / 1000), aw, ah);
		pdf_unclip();
	} else {
		pdf_pict(p, x, y, w, h);
	}
	if (fliph || flipv)
		pdf_unclip();
}

static void turn(int degrees, int x, int y, int w, int h)
{
	if (degrees)
		pdf_turn(degrees, x + w / 2, y + h / 2, 0, 0);
	else
		pdf_unclip();
}

int deck_pdf(const char *path)
{
	static const struct brush brush = { fill, stroke, text, pict, turn, NULL };
	const char *t = strrchr(path, '/');
	int i;

	npages = deck.n;
	if (!pdf_start(path, t ? t + 1 : path))
		return 0;
	for (i = 0; i < deck.n; i++) {
		if (deck.s[i]->hidden)
			continue;
		pdf_page(deck.w * TWIP, deck.h * TWIP);
		scene_slide(i, &brush);
	}
	return pdf_end();
}
