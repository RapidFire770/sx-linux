/*
 * celltext.c - what a cell shows, see celltext.h.
 *
 * Lines are broken by the widths that the letters have on paper, so a text
 * has the same lines on the screen, at every zoom, and in a PDF.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <string.h>
#include "celltext.h"

struct celltext ct;

static void put(const char *s, int n)
{
	/* one byte is one letter at least */
	if (n > CT_MAX) {
		n = CT_MAX;
		while (n > 0 && (s[n] & 0xC0) == 0x80)
			n--;
	}
	ct.n = u16_of(s, n, ct.s);
	ct.breaks = memchr(s, '\n', n) != NULL;
	ct.lines = 1;
	ct.line[0].from = 0;
	ct.line[0].n = ct.n;
}

int ct_get(const struct sheet *s, int row, int col)
{
	const struct cell *c = cell_at(s, row, col);
	const struct xf *x = &xfs[c ? c->style : 0];
	int type, err = 0, n = 0;
	double v = 0;
	struct str *t = NULL;
	char o[1100];

	ct.kind = CT_NONE;
	ct.n = 0;
	ct.lines = 0;
	if (!c || c->type == C_NONE)
		return 0;
	ct.x = x;
	ct.family = xf_family(x);
	ct.style = (x->bold ? 1 : 0) | (x->italic ? 2 : 0);
	ct.colour = x->colour;
	ct.general = 0;
	type = value_of(c, &v, &t, &err);
	ct.align = x->halign;
	switch (type) {
	case C_NUM:
		ct.kind = CT_NUMBER;
		ct.v = v;
		ct.general = !x->fmt || fmts[x->fmt].kind == K_GENERAL;
		n = fmt_num(x->fmt, v, o, sizeof(o), &ct.colour);
		put(o, n);
		if (!ct.align)
			ct.align = H_RIGHT;
		break;
	case C_STR:
		ct.kind = CT_TEXT;
		if (!x->fmt) {
			put(t->s, t->n);
		} else {
			n = fmt_text(x->fmt, t->s, o, sizeof(o));
			/* a very long one doesn't fit there */
			if (n >= (int)sizeof(o) - 1)
				put(t->s, t->n);
			else
				put(o, n);
		}
		if (!ct.align)
			ct.align = H_LEFT;
		break;
	case C_BOOL:
	case C_ERR:
		ct.kind = CT_WORD;
		strcpy(o, type == C_ERR ? err_name[err] : v ? "TRUE" : "FALSE");
		put(o, strlen(o));
		if (!ct.align)
			ct.align = H_CENTRE;
		break;
	}
	if (!ct.n)
		ct.kind = CT_NONE;
	return ct.kind;
}

static void add_line(int from, int to)
{
	if (ct.lines == CT_LINES)
		return;
	ct.line[ct.lines].from = from;
	ct.line[ct.lines++].n = to - from;
}

void ct_lines(int width)
{
	struct face *f = NULL;
	int i = 0, from = 0, w = 0, last = -1, lastw = 0;

	if (ct.kind != CT_TEXT)
		return;
	if (ct.x->wrap)
		f = face_get(ct.family, ct.style, ct.x->size);
	else if (!ct.breaks)
		return;
	ct.lines = 0;
	while (i < ct.n) {
		int k = i, c = u16_get(ct.s, ct.n, &i), cw;

		if (c == '\n') {
			add_line(from, k);
			from = i;
			w = 0;
			last = -1;
			continue;
		}
		if (!f)
			continue;
		cw = face_width(f, c);
		if (c == ' ') {			/* it may stand past the edge */
			w += cw;
			last = i;
			lastw = w;
			continue;
		}
		if (w + cw > width && k > from) {
			if (last > from) {
				add_line(from, last);
				from = last;
				w -= lastw;
			} else {
				add_line(from, k);
				from = k;
				w = 0;
			}
			last = -1;
		}
		w += cw;
	}
	add_line(from, ct.n);
}

static int total(int (*wide)(int c))
{
	int i, w = 0;

	for (i = 0; i < ct.n; i++)
		w += wide(ct.s[i]);
	return w;
}

void ct_fit(int room, int (*wide)(int c))
{
	int n, w;
	char o[64];

	if (ct.kind != CT_NUMBER || total(wide) <= room)
		return;
	if (ct.general)
		for (n = 9; n > 0; n--) {
			put(o, num_text(ct.v, n, o));
			if (total(wide) <= room)
				return;
		}
	w = wide('#');
	n = w > 0 ? room / w : 1;
	if (n < 1)
		n = 1;
	if (n > 60)
		n = 60;
	memset(o, '#', n);
	put(o, n);
	ct.align = H_LEFT;
}

int ct_high(const struct sheet *s, int row, int col, int width)
{
	const struct xf *x = &xfs[style_at(s, row, col)];
	int lines = 1;
	struct face *f;

	if (ct_get(s, row, col)) {
		ct_lines((width - 2 * CT_PAD - x->indent * CT_INDENT) * TWIP);
		lines = ct.lines;
	}
	if (!lines)
		lines = 1;
	f = face_get(xf_family(x), (x->bold ? 1 : 0) | (x->italic ? 2 : 0), x->size);
	return (lines * (f->up + f->down) + TWIP - 1) / TWIP + 30;
}

int ct_wide(const struct sheet *s, int row, int col)
{
	struct face *f;
	int i, l, most = 0;

	if (!ct_get(s, row, col))
		return 0;
	f = face_get(ct.family, ct.style, ct.x->size);
	ct_lines(1 << 30);
	for (l = 0; l < ct.lines; l++) {
		int w = 0;

		for (i = ct.line[l].from; i < ct.line[l].from + ct.line[l].n; )
			w += face_width(f, u16_get(ct.s, ct.n, &i));
		if (w > most)
			most = w;
	}
	return most / TWIP + 2 * CT_PAD + 40 + ct.x->indent * CT_INDENT;
}
