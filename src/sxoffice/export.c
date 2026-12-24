/*
 * export.c - the document as a PDF, and plain text in and out.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "doc.h"

/* ---------- PDF ---------- */

static int ox, oy;			/* where the text's corner is on the paper */
static int line_y, line_foot, line_h, line_colx;

static void box(int x, int y, int w, int h, int rgb)
{
	pdf_box(ox + x, oy + y, w, h, rgb);
}

static void rule(int x0, int y0, int x1, int y1)
{
	pdf_line(ox + x0, oy + y0, ox + x1, oy + y1, PT / 2, 0);
}

static void piece(const struct piece *q)
{
	const struct look *l = q->look;
	int x[MAXLINE + 1], left = ox + line_colx, n = q->n, i, foot = line_foot - q->rise;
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

static void line(struct story *s, int i, int l, int x, int y)
{
	struct para *p = s->p[i];

	line_colx = x;
	line_y = oy + y;
	line_h = p->l[l].h;
	line_foot = line_y + p->l[l].up;
	line_pieces(p, l, piece);
}

int pdf_write(const char *path)
{
	static const struct pencil pencil = { box, rule, line };
	const char *t = strrchr(path, '/');
	char *title = NULL;
	int pg, i, st;

	lay(NULL);
	/* its title: the first one there is */
	for (i = 0; i < story[BODY].n && i < 20 && !title; i++) {
		struct para *p = story[BODY].p[i];
		int s = pars[p->par].style;

		if (p->n && p->n < 200 && (s == S_TITLE || styles[s].head == 1)) {
			title = xalloc(3 * p->n + 1);
			u8_of(p->s, p->n, title);
		}
	}
	if (!pdf_start(path, title ? title : t ? t + 1 : path)) {
		free(title);
		return 0;
	}
	free(title);
	for (pg = 0; pg < npages; pg++) {
		pdf_page(page.w * TWIP, page.h * TWIP);
		ox = page.left * TWIP;
		for (st = HEADER; st <= FOOTER; st++) {
			if (!story[st].n || (page.titlepage && !pg))
				continue;
			hf_lay(st, pg + 1);
			oy = hf_top(st);
			show(st, 0, 0, 1 << 30, &pencil);
		}
		oy = text_top();
		show(BODY, pg, 0, 1 << 30, &pencil);
	}
	return pdf_end();
}

/* ---------- plain text ---------- */

/* what Windows wrote where Latin-1 has nothing */
static const u16 cp1252[32] = {
	0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030,
	0x0160, 0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD, 0xFFFD, 0x2018, 0x2019, 0x201C,
	0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD,
	0x017E, 0x0178
};

static int is_utf8(const uchar *d, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		int more = d[i] < 0x80 ? 0 : d[i] >= 0xC2 && d[i] < 0xE0 ? 1 :
			(d[i] & 0xF0) == 0xE0 ? 2 : d[i] >= 0xF0 && d[i] < 0xF5 ? 3 : -1;

		if (more < 0)
			return 0;
		for (; more && i + 1 < n; more--)
			if ((d[++i] & 0xC0) != 0x80)
				return 0;
	}
	return 1;
}

int txt_read(const char *path)
{
	size_t n, i, k;
	const uchar *d = map_file(path, &n);
	int utf8, par, look;
	FILE *f;

	if (!d) {			/* one with nothing in it can't be mapped */
		f = fopen(path, "rb");
		if (!f)
			return 0;
		n = fread(&par, 1, 1, f);
		fclose(f);
		if (n)
			return 0;
	}
	for (i = 0; i < n && i < 4096; i++)
		if (!d[i]) {
			unmap_file(d, n);	/* it isn't text */
			return 0;
		}
	doc_new();
	utf8 = is_utf8(d, n);
	par = par_id(&styles[S_NORMAL].p);
	look = look_id(&styles[S_NORMAL].l);
	i = utf8 && n >= 3 && !memcmp(d, "\xEF\xBB\xBF", 3) ? 3 : 0;
	for (; i < n; i = k + 1) {
		struct para *p = para_new(par, look);
		size_t e;

		for (k = i; k < n && d[k] != '\n'; k++)
			;
		e = k > i && d[k - 1] == '\r' ? k - 1 : k;
		while (i < e) {
			char t[4 * 256];
			int m = 0;

			if (utf8) {
				size_t part = e - i > 1000 ? 1000 : e - i;

				while (part > 990 && (d[i + part] & 0xC0) == 0x80)
					part--;
				para_add(p, (const char *)d + i, part, look);
				i += part;
				continue;
			}
			for (; i < e && m < (int)sizeof(t) - 4; i++)
				m += u8_put(t + m, d[i] >= 0x80 && d[i] < 0xA0 ?
					    cp1252[d[i] - 0x80] : d[i]);
			para_add(p, t, m, look);
		}
		doc_add(BODY, p);
	}
	unmap_file(d, n);
	doc_ready();
	return 1;
}

int txt_write(const char *path)
{
	struct story *s = &story[BODY];
	const char *t = safe_open(path);
	FILE *f = t ? fopen(t, "wb") : NULL;
	int i, k, from, m, ok;
	char o[3 * 256];

	if (!f)
		return 0;
	for (i = 0; i < s->n; i++) {
		struct para *p = s->p[i];
		u16 b[60];
		int x, n;

		n = list_label(p, b, &x);
		if (n) {
			for (k = 0; k < pars[p->par].level; k++)
				fputs("    ", f);
			m = u8_of(b, n, o);
			fwrite(o, 1, m, f);
			putc(' ', f);
		}
		for (k = from = 0; k <= p->n; k++) {
			int ob = k < p->n && p->s[k] == OBJ ? looks[look_at(p, k)].obj : 0;

			/* not between the two halves of a letter */
			if (k < p->n && !(p->s[k] == OBJ) &&
			    (k - from < 250 || (p->s[k] >= 0xDC00 && p->s[k] < 0xE000)))
				continue;
			m = u8_of(p->s + from, k - from, o);
			fwrite(o, 1, m, f);
			from = k;
			if (k < p->n && p->s[k] == OBJ) {
				from++;
				if (ob) {
					n = obj_text(&objs[ob], p->fpage, b);
					m = u8_of(b, n, o);
					fwrite(o, 1, m, f);
				}
			}
		}
		/* the cells of a row stand on one line */
		putc(p->tbl && i + 1 < s->n && s->p[i + 1]->tbl == p->tbl &&
		     s->p[i + 1]->row == p->row && s->p[i + 1]->col != p->col ?
		     '\t' : '\n', f);
	}
	ok = !fflush(f) && !ferror(f);
	if (fclose(f))
		ok = 0;
	return safe_done(path, ok);
}
