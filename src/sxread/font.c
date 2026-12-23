/*
 * font.c - the letters of a PDF document (part of the PDF Reader, see
 * pdf.h): which shape each byte of its text stands for, how wide it is,
 * and the shape's outline.
 *
 * Fonts come inside the document as TrueType, CFF (Type 1C) or Type 1
 * programs, cut down to the letters used. A document may also only name a
 * font, as our own text documents name Courier: then the nearest of our
 * own is taken (font_dir: sans, serif and mono, and the signs of Symbol
 * and ZapfDingbats), squeezed where the document says a letter is
 * narrower. Type 3 letters are little drawings; page.c draws those.
 *
 * The font files come from who knows where, so every read is checked
 * against the end of the data (g8, g16, g32) and nesting is limited.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "pdf.h"
#include "names.h"

typedef unsigned int u32;

#ifndef FONT_DIR
#define FONT_DIR	"/usr/share/sxread/"
#endif
const char *font_dir = FONT_DIR;

enum { F_NONE, F_TT, F_CFF, F_T1, F_T3 };

struct range { unsigned lo, hi; int to; };

struct cmap {				/* bytes of text -> number of the letter */
	int ncs;
	struct { int n; unsigned lo, hi; } cs[24];	/* how long a code is */
	int nr, cap;
	struct range *r;
};

struct index { u32 at, data; int n, size; };	/* a CFF table of items */

struct t1glyph { const char *name; int nlen; const uchar *p; int len; };

struct font {
	struct font *next;
	int num, kind, ours;		/* ours: not the document's own */
	int size;
	uchar *data;
	size_t len;
	/* the letters of a font with one byte each */
	short gid[256];			/* -2: not looked up yet */
	unsigned short enc[256];	/* the name's number; NONAME */
	char *dname[256];		/* a name we don't know */
	float width[256];
	int symbolic, has_enc, built_in;
	/* a font with longer codes */
	int wide, vertical, two;	/* two: always two bytes, the number itself */
	struct cmap *cm, *uni;
	uchar *c2g;			/* its numbers -> glyphs, or NULL */
	size_t c2g_len;
	short *cw;
	int ncw;
	float dw;
	/* TrueType */
	u32 loca, glyf, glyf_len, hmtx, c31, c30, c10, post, post_len;
	int longloca, nglyphs, nhm;
	double upem;
	/* CFF */
	struct index chars, gsub, strs, fds;
	struct index lsub[32];
	int nfd, cid;
	u32 charset, fdsel, cff_enc;
	double fm[6];			/* the font's own matrix */
	double fdm[32][4];
	/* Type 1 */
	struct t1glyph *t1;
	int nt1, nsubr, leniv;
	struct { const uchar *p; int len; } *subr;
	/* Type 3 */
	struct ob dict;
	double xh;
	int xh_known;
};

#define NONAME	0xffff

static struct font *fonts;

/* ---------- names of letters ---------- */

static int name_find(const char *s, int n)
{
	int lo = 0, hi = NNAMES - 1;

	while (lo <= hi) {
		int m = (lo + hi) / 2, i = name_sorted[m], c;
		const char *t = name_text + name_at[i];
		c = strncmp(s, t, n);
		if (!c && t[n])
			c = -1;
		if (!c)
			return i;
		if (c < 0)
			hi = m - 1;
		else
			lo = m + 1;
	}
	return NONAME;
}

/* the Unicode number a name stands for, 0 unknown */
static int name_unicode(const char *s)
{
	int n = strcspn(s, "."), i = name_find(s, n);

	if (i != NONAME && name_uni[i])
		return name_uni[i];
	if (n >= 7 && !strncmp(s, "uni", 3))
		return strtol(s + 3, NULL, 16) >> (n > 7 ? (n - 7) * 4 : 0);
	if (n >= 5 && s[0] == 'u' && strspn(s + 1, "0123456789ABCDEFabcdef") >= 4)
		return strtol(s + 1, NULL, 16);
	return 0;
}

static const char *code_name(struct font *f, int c)
{
	if (f->dname[c])
		return f->dname[c];
	return f->enc[c] == NONAME ? NULL : name_text + name_at[f->enc[c]];
}

/* ---------- reading a font's data ---------- */

static int g8(const struct font *f, u32 at)
{
	return at < f->len ? f->data[at] : 0;
}

static int g16(const struct font *f, u32 at)
{
	return at + 2 <= f->len && at + 2 > at ? f->data[at] << 8 | f->data[at + 1] : 0;
}

static int gs16(const struct font *f, u32 at)
{
	return (short)g16(f, at);
}

static u32 g32(const struct font *f, u32 at)
{
	return (u32)g16(f, at) << 16 | g16(f, at + 2);
}

/* ---------- the outline's way to the page ---------- */

/* font units with 6 bits of fraction -> 1/256 pixel */
static struct { int a, b, c, d, x, y; } xf;

static int px(int x, int y)
{
	return (int)(((long long)x * xf.a + (long long)y * xf.c) >> 22) + xf.x;
}

static int py(int x, int y)
{
	return (int)(((long long)x * xf.b + (long long)y * xf.d) >> 22) + xf.y;
}

static int fix16(double v)
{
	return v > 32000 ? 32000 << 16 : v < -32000 ? -(32000 << 16) : (int)(v * 65536);
}

static void set_xf(const double m[4], double dx, double dy)
{
	xf.a = fix16(m[0]);
	xf.b = fix16(m[1]);
	xf.c = fix16(m[2]);
	xf.d = fix16(m[3]);
	xf.x = (int)dx;
	xf.y = (int)dy;
}

/* ---------- TrueType ---------- */

static u32 tt_table(const struct font *f, u32 dir, const char *tag, u32 *len)
{
	int n = g16(f, dir + 4), i;

	for (i = 0; i < n && i < 100; i++) {
		u32 e = dir + 12 + 16 * i;
		if (e + 16 <= f->len && !memcmp(f->data + e, tag, 4)) {
			if (len)
				*len = g32(f, e + 12);
			return g32(f, e + 8);
		}
	}
	return 0;
}

/* a glyph's place and length in the glyf table */
static u32 tt_glyph(const struct font *f, int g, u32 *len)
{
	u32 a, b;

	*len = 0;
	if (g < 0 || g >= f->nglyphs)
		return 0;
	if (f->longloca) {
		a = g32(f, f->loca + 4 * g);
		b = g32(f, f->loca + 4 * g + 4);
	} else {
		a = g16(f, f->loca + 2 * g) * 2;
		b = g16(f, f->loca + 2 * g + 2) * 2;
	}
	if (b <= a || a >= f->glyf_len)
		return 0;
	*len = b - a;
	return f->glyf + a;
}

struct tpt { short x, y, on; };

/* a glyph through m2 + (ox, oy), all in font units */
static int tt_outline(struct font *f, int g, int depth, const double m2[4], double ox, double oy)
{
	u32 len, p = tt_glyph(f, g, &len);
	int nc, i, j, n, start;
	int unit = m2[0] == 1 && m2[1] == 0 && m2[2] == 0 && m2[3] == 1;
	struct tpt *t;

	if (!p || depth > 6)
		return 0;
	nc = gs16(f, p);
	if (nc < 0) {
		int flags;
		p += 10;
		do {
			double a, b, m[4] = { 1, 0, 0, 1 }, k[4];
			int sub;
			flags = g16(f, p);
			sub = g16(f, p + 2);
			p += 4;
			if (flags & 1) {
				a = gs16(f, p);
				b = gs16(f, p + 2);
				p += 4;
			} else {
				a = (signed char)g8(f, p);
				b = (signed char)g8(f, p + 1);
				p += 2;
			}
			if (!(flags & 2))	/* fits points together: very rare */
				a = b = 0;
			if (flags & 8) {
				m[0] = m[3] = gs16(f, p) / 16384.0;
				p += 2;
			} else if (flags & 0x40) {
				m[0] = gs16(f, p) / 16384.0;
				m[3] = gs16(f, p + 2) / 16384.0;
				p += 4;
			} else if (flags & 0x80) {
				for (i = 0; i < 4; i++)
					m[i] = gs16(f, p + 2 * i) / 16384.0;
				p += 8;
			}
			k[0] = m[0] * m2[0] + m[1] * m2[2];
			k[1] = m[0] * m2[1] + m[1] * m2[3];
			k[2] = m[2] * m2[0] + m[3] * m2[2];
			k[3] = m[2] * m2[1] + m[3] * m2[3];
			tt_outline(f, sub, depth + 1, k, ox + a * m2[0] + b * m2[2],
				   oy + a * m2[1] + b * m2[3]);
			tick();
		} while ((flags & 0x20) && p < f->len);
		return 1;
	}
	if (nc == 0 || nc > 2000)
		return 0;
	n = g16(f, p + 10 + 2 * (nc - 1)) + 1;
	if (n > 20000 || (u32)n > len * 256)
		return 0;
	t = mget(n * sizeof(*t));
	{
		u32 ends = p + 10, q = ends + 2 * nc;
		int v = 0;
		q += 2 + g16(f, q);		/* over the hints */
		for (i = 0; i < n; ) {
			int fl = g8(f, q++), rep = fl & 8 ? g8(f, q++) : 0;
			for (; rep >= 0 && i < n; rep--)
				t[i++].on = fl;
		}
		for (i = 0; i < n; i++) {
			int fl = t[i].on;
			if (fl & 2) {
				j = g8(f, q++);
				v += fl & 16 ? j : -j;
			} else if (!(fl & 16)) {
				v += gs16(f, q);
				q += 2;
			}
			t[i].x = v;
		}
		for (v = i = 0; i < n; i++) {
			int fl = t[i].on;
			if (fl & 4) {
				j = g8(f, q++);
				v += fl & 32 ? j : -j;
			} else if (!(fl & 32)) {
				v += gs16(f, q);
				q += 2;
			}
			t[i].y = v;
		}
		for (start = i = 0; i < nc; i++) {
			int end = g16(f, ends + 2 * i), k, cx = 0, cy = 0, have = 0;
			int x0, y0, first;
			if (end >= n || end < start)
				break;
#define TX(k) (unit ? ((int)(t[k].x + ox) << 6) : (int)((t[k].x * m2[0] + t[k].y * m2[2] + ox) * 64))
#define TY(k) (unit ? ((int)(t[k].y + oy) << 6) : (int)((t[k].x * m2[1] + t[k].y * m2[3] + oy) * 64))
			/* start on a point of the outline itself */
			if (t[start].on & 1) {
				first = start;
				x0 = TX(start);
				y0 = TY(start);
			} else if (t[end].on & 1) {
				first = end;
				x0 = TX(end);
				y0 = TY(end);
			} else {
				first = -1;
				x0 = (TX(start) + TX(end)) / 2;
				y0 = (TY(start) + TY(end)) / 2;
			}
			ra_move(px(x0, y0), py(x0, y0));
			for (k = first == start ? start + 1 : start;
			     k <= (first == end ? end - 1 : end); k++) {
				int x = TX(k), y = TY(k);
				if (t[k].on & 1) {
					if (have)
						ra_quad(px(cx, cy), py(cx, cy), px(x, y), py(x, y));
					else
						ra_line(px(x, y), py(x, y));
					have = 0;
				} else {
					if (have) {
						int mx = (cx + x) / 2, my = (cy + y) / 2;
						ra_quad(px(cx, cy), py(cx, cy), px(mx, my), py(mx, my));
					}
					cx = x;
					cy = y;
					have = 1;
				}
			}
			if (have)
				ra_quad(px(cx, cy), py(cx, cy), px(x0, y0), py(x0, y0));
			ra_close();
			start = end + 1;
		}
	}
	mfree(t);
	return 1;
}

static int tt_lookup(const struct font *f, u32 t, unsigned u)
{
	int fmt, i, n;

	if (!t)
		return 0;
	fmt = g16(f, t);
	switch (fmt) {
	case 0:
		return u < 256 ? g8(f, t + 6 + u) : 0;
	case 4: {
		u32 ends = t + 14, starts, d, r;
		int lo = 0, hi;
		n = g16(f, t + 6) / 2;
		if (u > 0xffff)
			return 0;
		starts = ends + 2 * n + 2;
		d = starts + 2 * n;
		r = d + 2 * n;
		hi = n - 1;
		while (lo < hi) {
			int m = (lo + hi) / 2;
			if ((unsigned)g16(f, ends + 2 * m) < u)
				lo = m + 1;
			else
				hi = m;
		}
		i = lo;
		if (i >= n || (unsigned)g16(f, starts + 2 * i) > u || (unsigned)g16(f, ends + 2 * i) < u)
			return 0;
		if (!g16(f, r + 2 * i))
			return (u + g16(f, d + 2 * i)) & 0xffff;
		n = g16(f, r + 2 * i + g16(f, r + 2 * i) + 2 * (u - g16(f, starts + 2 * i)));
		return n ? (n + g16(f, d + 2 * i)) & 0xffff : 0;
	}
	case 6:
		i = u - g16(f, t + 6);
		return i >= 0 && i < g16(f, t + 8) ? g16(f, t + 10 + 2 * i) : 0;
	case 12: {
		u32 k, cnt = g32(f, t + 12);
		for (k = 0; k < cnt && k < 20000; k++) {
			u32 g = t + 16 + 12 * k;
			if (u < g32(f, g))
				break;
			if (u <= g32(f, g + 4))
				return g32(f, g + 8) + u - g32(f, g);
		}
	}
	}
	return 0;
}

static void cff_open(struct font *f, u32 at);

/* what is where in a TrueType (or OpenType) font; 0: it can't be used */
static int tt_open(struct font *f)
{
	u32 dir = 0, head, maxp, hhea, cmap, cff;
	int i, n;

	if (f->len < 12)
		return 0;
	if (!memcmp(f->data, "ttcf", 4))
		dir = g32(f, 12);
	head = tt_table(f, dir, "head", NULL);
	maxp = tt_table(f, dir, "maxp", NULL);
	hhea = tt_table(f, dir, "hhea", NULL);
	f->loca = tt_table(f, dir, "loca", NULL);
	f->glyf = tt_table(f, dir, "glyf", &f->glyf_len);
	f->hmtx = tt_table(f, dir, "hmtx", NULL);
	f->post = tt_table(f, dir, "post", &f->post_len);
	f->upem = head ? g16(f, head + 18) : 1000;
	if (f->upem < 16)
		f->upem = 1000;
	f->longloca = head && g16(f, head + 50);
	f->nglyphs = maxp ? g16(f, maxp + 4) : 0;
	f->nhm = hhea ? g16(f, hhea + 34) : 0;
	cmap = tt_table(f, dir, "cmap", NULL);
	n = cmap ? g16(f, cmap + 2) : 0;
	for (i = 0; i < n && i < 40; i++) {
		int pl = g16(f, cmap + 4 + 8 * i), en = g16(f, cmap + 6 + 8 * i);
		u32 t = cmap + g32(f, cmap + 8 + 8 * i);
		if (pl == 3 && (en == 1 || en == 10))
			f->c31 = t;
		else if (pl == 3 && en == 0)
			f->c30 = t;
		else if (pl == 1 && en == 0)
			f->c10 = t;
		else if (pl == 0 && !f->c31 && g16(f, t) != 14)
			f->c31 = t;
	}
	cff = tt_table(f, dir, "CFF ", NULL);
	if (cff) {
		cff_open(f, cff);
		return f->kind == F_CFF;
	}
	if (!f->loca || !f->glyf || !f->nglyphs)
		return 0;
	f->kind = F_TT;
	return 1;
}

static double tt_advance(const struct font *f, int g)
{
	if (!f->nhm)
		return 0;
	return g16(f, f->hmtx + 4 * (g < f->nhm ? g : f->nhm - 1)) / f->upem;
}

/* a glyph by the name the font itself gives it */
static int tt_by_name(const struct font *f, const char *name)
{
	u32 p = f->post, end;
	int n, i, k, want = -1, len = strlen(name);

	if (!p || g32(f, p) != 0x20000)
		return 0;
	n = g16(f, p + 32);
	end = p + f->post_len;
	p += 34 + 2 * n;
	for (k = 0; p < end && p < f->len; k++) {
		int l = g8(f, p);
		if (l == len && p + 1 + l <= f->len && !memcmp(f->data + p + 1, name, l)) {
			want = 258 + k;
			break;
		}
		p += l + 1;
	}
	if (want < 0)
		return 0;
	for (i = 0; i < n; i++)
		if (g16(f, f->post + 34 + 2 * i) == want)
			return i;
	return 0;
}

/* ---------- CFF ---------- */

/* the table of items at p; where it ends */
static u32 cff_index(const struct font *f, u32 p, struct index *x)
{
	u32 end;
	int i;

	memset(x, 0, sizeof(*x));
	x->n = g16(f, p);
	if (!x->n)
		return p + 2;
	x->size = g8(f, p + 2);
	x->at = p + 3;
	if (x->size < 1 || x->size > 4) {
		x->n = 0;
		return f->len;
	}
	x->data = p + 3 + (x->n + 1) * x->size - 1;
	for (end = 0, i = 0; i < x->size; i++)
		end = end << 8 | g8(f, x->at + x->n * x->size + i);
	return x->data + end;
}

/* item i: its place and length */
static u32 cff_item(const struct font *f, const struct index *x, int i, int *len)
{
	u32 a = 0, b = 0, at = x->at + i * x->size;
	int k;

	*len = 0;
	if (i < 0 || i >= x->n)
		return 0;
	for (k = 0; k < x->size; k++) {
		a = a << 8 | g8(f, at + k);
		b = b << 8 | g8(f, at + x->size + k);
	}
	if (b < a || a > f->len || x->data + b > f->len || x->data + b < x->data)
		return 0;
	*len = b - a;
	return x->data + a;
}

/* the numbers before operator op (two bytes: 0xc00 + the second) in the
 * dictionary at p; how many */
static int cff_dict(const struct font *f, u32 p, int len, int op, double *v, int max)
{
	u32 e = p + len;
	int n = 0;

	while (p < e) {
		int b = g8(f, p++);
		double x = 0;
		if (b <= 21) {
			if (b == 12)
				b = 0xc00 | g8(f, p++);
			if (b == op)
				return n;
			n = 0;
			continue;
		}
		if (b == 28) {
			x = gs16(f, p);
			p += 2;
		} else if (b == 29) {
			x = (int)g32(f, p);
			p += 4;
		} else if (b == 30) {
			char s[40];
			int k = 0, done = 0;
			while (!done && p < e) {
				int c = g8(f, p++), h;
				for (h = 4; h >= 0; h -= 4) {
					int d = c >> h & 15;
					if (d == 15) {
						done = 1;
						break;
					}
					if (k < 36) {
						if (d < 10)
							s[k++] = '0' + d;
						else if (d == 10)
							s[k++] = '.';
						else if (d == 11)
							s[k++] = 'e';
						else if (d == 12) {
							s[k++] = 'e';
							s[k++] = '-';
						} else if (d == 14)
							s[k++] = '-';
					}
				}
			}
			s[k] = 0;
			x = strtod(s, NULL);
		} else if (b >= 32 && b <= 246) {
			x = b - 139;
		} else if (b >= 247 && b <= 250) {
			x = (b - 247) * 256 + g8(f, p++) + 108;
		} else if (b >= 251 && b <= 254) {
			x = -(b - 251) * 256 - g8(f, p++) - 108;
		}
		if (n < max)
			v[n++] = x;
	}
	return -1;
}

/* the subroutines a private dictionary points to */
static void cff_private(struct font *f, u32 base, u32 p, int len, struct index *subrs)
{
	double v[4];
	u32 at;

	if (cff_dict(f, p, len, 18, v, 4) < 2)
		return;
	at = base + (u32)v[1];
	len = (int)v[0];
	if (cff_dict(f, at, len, 19, v, 4) >= 1)
		cff_index(f, at + (u32)v[0], subrs);
}

static void cff_open(struct font *f, u32 base)
{
	struct index names, tops;
	u32 p, top;
	int len, i;
	double v[8];

	if (g8(f, base) != 1)
		return;
	p = cff_index(f, base + g8(f, base + 2), &names);
	p = cff_index(f, p, &tops);
	p = cff_index(f, p, &f->strs);
	cff_index(f, p, &f->gsub);
	top = cff_item(f, &tops, 0, &len);
	if (!top || cff_dict(f, top, len, 17, v, 1) < 1)
		return;
	cff_index(f, base + (u32)v[0], &f->chars);
	if (!f->chars.n)
		return;
	f->nglyphs = f->chars.n;
	if (cff_dict(f, top, len, 15, v, 1) > 0)
		f->charset = v[0] > 2 ? base + (u32)v[0] : (u32)v[0];
	if (cff_dict(f, top, len, 16, v, 1) > 0)
		f->cff_enc = v[0] > 1 ? base + (u32)v[0] : (u32)v[0];
	f->fm[0] = f->fm[3] = 0.001;
	f->fm[1] = f->fm[2] = f->fm[4] = f->fm[5] = 0;
	i = cff_dict(f, top, len, 0xc07, v, 6);
	if (i == 6 && v[0] != 0)
		memcpy(f->fm, v, sizeof(f->fm));
	if (cff_dict(f, top, len, 0xc1e, v, 3) >= 0) {
		int topm = i == 6;
		f->cid = 1;
		if (cff_dict(f, top, len, 0xc24, v, 1) > 0)
			cff_index(f, base + (u32)v[0], &f->fds);
		if (cff_dict(f, top, len, 0xc25, v, 1) > 0)
			f->fdsel = base + (u32)v[0];
		f->nfd = f->fds.n > 32 ? 32 : f->fds.n;
		for (i = 0; i < f->nfd; i++) {
			double *m = f->fdm[i];
			p = cff_item(f, &f->fds, i, &len);
			cff_private(f, base, p, len, &f->lsub[i]);
			m[0] = m[3] = 1;
			if (cff_dict(f, p, len, 0xc07, v, 6) == 6 && v[0] != 0) {
				int k;
				/* one of the two matrices makes it 1/1000, not both */
				for (k = 0; k < 4; k++)
					m[k] = topm ? v[k] : v[k] * 1000;
			}
		}
	} else {
		cff_private(f, base, top, len, &f->lsub[0]);
	}
	f->kind = F_CFF;
}

/* the glyph with this name number (or, with long codes, letter's number) */
static int cff_by_sid(const struct font *f, int sid)
{
	u32 p = f->charset;
	int fmt, at = 1, g;

	if (sid == 0)
		return 0;
	if (p <= 2)
		return sid < f->nglyphs ? sid : 0;
	fmt = g8(f, p++);
	if (fmt == 0) {
		for (g = 1; g < f->nglyphs; g++, p += 2)
			if (g16(f, p) == sid)
				return g;
		return 0;
	}
	while (at < f->nglyphs && p < f->len) {
		int first = g16(f, p), left = fmt == 1 ? g8(f, p + 2) : g16(f, p + 2);
		if (sid >= first && sid <= first + left)
			return at + sid - first < f->nglyphs ? at + sid - first : 0;
		at += left + 1;
		p += fmt == 1 ? 3 : 4;
	}
	return 0;
}

static int cff_by_name(const struct font *f, const char *name)
{
	int len = strlen(name), i = name_find(name, len), l;

	if (i < 391)
		return cff_by_sid(f, i);
	for (i = 0; i < f->strs.n; i++) {
		u32 p = cff_item(f, &f->strs, i, &l);
		if (l == len && !memcmp(f->data + p, name, l))
			return cff_by_sid(f, 391 + i);
	}
	return 0;
}

/* the glyph for a code in the font's own encoding */
static int cff_builtin(const struct font *f, int code)
{
	u32 p = f->cff_enc;
	int fmt, n, i, g;

	if (p == 0)
		return enc_std[code] ? cff_by_sid(f, enc_std[code]) : 0;
	if (p == 1)
		return 0;
	fmt = g8(f, p);
	n = g8(f, p + 1);
	p += 2;
	if ((fmt & 127) == 0) {
		for (i = 0; i < n; i++)
			if (g8(f, p + i) == code)
				return i + 1;
		p += n;
	} else {
		for (g = 1, i = 0; i < n; i++, p += 2) {
			int first = g8(f, p), left = g8(f, p + 1);
			if (code >= first && code <= first + left)
				return g + code - first;
			g += left + 1;
		}
	}
	if (fmt & 128) {
		n = g8(f, p++);
		for (i = 0; i < n; i++, p += 3)
			if (g8(f, p) == code)
				return cff_by_sid(f, g16(f, p + 1));
	}
	return 0;
}

/* ---------- running a letter's program ---------- */

struct cs {			/* a charstring being run */
	struct font *f;
	int x, y;		/* 1/64 of a font unit */
	int st[64], sp;
	int hints, open, wide, steps, done, depth;
	const struct index *lsub;
	/* Type 1 */
	int flex, fx[7], fy[7], nflex, ps[8], nps, sbx, lsb;
};

static int cff_run(struct cs *c, u32 p, int len);
static int t1_run(struct cs *c, const uchar *p, int len);

static void cs_move(struct cs *c, int dx, int dy)
{
	c->x += dx;
	c->y += dy;
	ra_move(px(c->x, c->y), py(c->x, c->y));
}

static void cs_line(struct cs *c, int dx, int dy)
{
	c->x += dx;
	c->y += dy;
	ra_line(px(c->x, c->y), py(c->x, c->y));
}

static void cs_curve(struct cs *c, int a, int b, int d, int e, int g, int h)
{
	int x1 = c->x + a, y1 = c->y + b, x2 = x1 + d, y2 = y1 + e;

	c->x = x2 + g;
	c->y = y2 + h;
	ra_cubic(px(x1, y1), py(x1, y1), px(x2, y2), py(x2, y2), px(c->x, c->y), py(c->x, c->y));
}

static int cff_glyph(struct font *f, int g, int depth, int ox, int oy)
{
	struct cs c;
	int len;
	u32 p = cff_item(f, &f->chars, g, &len);

	if (!p || depth > 2)
		return 0;
	memset(&c, 0, sizeof(c));
	c.f = f;
	c.x = ox;
	c.y = oy;
	c.depth = depth;
	c.lsub = &f->lsub[0];
	if (f->cid && f->fdsel) {
		int fd = 0;
		if (g8(f, f->fdsel) == 0) {
			fd = g8(f, f->fdsel + 1 + g);
		} else {
			int n = g16(f, f->fdsel + 1), i;
			u32 q = f->fdsel + 3;
			for (i = 0; i < n; i++, q += 3)
				if (g >= g16(f, q) && g < g16(f, q + 3)) {
					fd = g8(f, q + 2);
					break;
				}
		}
		c.lsub = &f->lsub[fd < f->nfd ? fd : 0];
	}
	cff_run(&c, p, len);
	ra_close();
	return 1;
}

/* 0: the letter is finished */
static int cff_run(struct cs *c, u32 p, int len)
{
	struct font *f = c->f;
	const uchar *s = f->data + p, *e = s + len;
	int *a = c->st, i, n;

	if (++c->depth > 12)
		return 0;
	while (s < e) {
		int b = *s++;
		if (++c->steps > 200000)
			return 0;
		if (b >= 32 || b == 28) {
			int v;
			if (b == 28) {
				if (e - s < 2)
					return 0;
				v = (short)(s[0] << 8 | s[1]) * 64;
				s += 2;
			} else if (b <= 246) {
				v = (b - 139) * 64;
			} else if (b <= 250) {
				if (s >= e)
					return 0;
				v = ((b - 247) * 256 + *s++ + 108) * 64;
			} else if (b <= 254) {
				if (s >= e)
					return 0;
				v = (-(b - 251) * 256 - *s++ - 108) * 64;
			} else {
				if (e - s < 4)
					return 0;
				v = (int)((u32)s[0] << 24 | s[1] << 16 | s[2] << 8 | s[3]) >> 10;
				s += 4;
			}
			if (c->sp < 60)
				a[c->sp++] = v;
			continue;
		}
		n = c->sp;
		i = 0;
		switch (b) {
		case 1: case 3: case 18: case 23:	/* stems: only counted */
			c->hints += n / 2;
			c->wide = 1;
			break;
		case 19: case 20:
			c->hints += n / 2;
			c->wide = 1;
			s += (c->hints + 7) / 8;
			break;
		case 21:
			if (n >= 2)
				cs_move(c, a[n - 2], a[n - 1]);
			break;
		case 22:
			if (n >= 1)
				cs_move(c, a[n - 1], 0);
			break;
		case 4:
			if (n >= 1)
				cs_move(c, 0, a[n - 1]);
			break;
		case 5:
			for (; i + 1 < n; i += 2)
				cs_line(c, a[i], a[i + 1]);
			break;
		case 6: case 7:
			for (; i < n; i++)
				if ((b == 6) ^ (i & 1))
					cs_line(c, a[i], 0);
				else
					cs_line(c, 0, a[i]);
			break;
		case 8:
			for (; i + 5 < n; i += 6)
				cs_curve(c, a[i], a[i + 1], a[i + 2], a[i + 3], a[i + 4], a[i + 5]);
			break;
		case 24:
			for (; i + 7 < n; i += 6)
				cs_curve(c, a[i], a[i + 1], a[i + 2], a[i + 3], a[i + 4], a[i + 5]);
			if (i + 1 < n)
				cs_line(c, a[i], a[i + 1]);
			break;
		case 25:
			for (; i + 7 < n; i += 2)
				cs_line(c, a[i], a[i + 1]);
			if (i + 5 < n)
				cs_curve(c, a[i], a[i + 1], a[i + 2], a[i + 3], a[i + 4], a[i + 5]);
			break;
		case 26: {
			int d = 0;
			if (n & 1)
				d = a[i++];
			for (; i + 3 < n; i += 4, d = 0)
				cs_curve(c, d, a[i], a[i + 1], a[i + 2], 0, a[i + 3]);
			break;
		}
		case 27: {
			int d = 0;
			if (n & 1)
				d = a[i++];
			for (; i + 3 < n; i += 4, d = 0)
				cs_curve(c, a[i], d, a[i + 1], a[i + 2], a[i + 3], 0);
			break;
		}
		case 30: case 31: {
			int across = b == 31;
			for (; i + 3 < n; i += 4, across ^= 1) {
				int last = n - i == 5 ? a[i + 4] : 0;
				if (across)
					cs_curve(c, a[i], 0, a[i + 1], a[i + 2], last, a[i + 3]);
				else
					cs_curve(c, 0, a[i], a[i + 1], a[i + 2], a[i + 3], last);
			}
			break;
		}
		case 10: case 29: {
			const struct index *x = b == 10 ? c->lsub : &f->gsub;
			int bias = x->n < 1240 ? 107 : x->n < 33900 ? 1131 : 32768, l, r;
			u32 q;
			if (n < 1)
				return 0;
			c->sp--;
			q = cff_item(f, x, (a[n - 1] >> 6) + bias, &l);
			if (q) {
				r = cff_run(c, q, l);
				if (!r)
					return 0;
			}
			continue;		/* the stack stays */
		}
		case 11:
			c->depth--;
			return 1;
		case 14:
			if (n >= 4) {		/* a letter and its accent */
				int bc = a[n - 2] >> 6, ac = a[n - 1] >> 6;
				int ax = a[n - 4], ay = a[n - 3];
				ra_close();
				cff_glyph(f, cff_by_sid(f, enc_std[bc & 255]), c->depth, 0, 0);
				cff_glyph(f, cff_by_sid(f, enc_std[ac & 255]), c->depth, ax, ay);
			}
			return 0;
		case 12:
			b = s < e ? *s++ : 0;
			if (b == 35 && n >= 12) {
				cs_curve(c, a[0], a[1], a[2], a[3], a[4], a[5]);
				cs_curve(c, a[6], a[7], a[8], a[9], a[10], a[11]);
			} else if (b == 34 && n >= 7) {
				cs_curve(c, a[0], 0, a[1], a[2], a[3], 0);
				cs_curve(c, a[4], 0, a[5], -a[2], a[6], 0);
			} else if (b == 36 && n >= 9) {
				cs_curve(c, a[0], a[1], a[2], a[3], a[4], 0);
				cs_curve(c, a[5], 0, a[6], a[7], a[8], -(a[1] + a[3] + a[7]));
			} else if (b == 37 && n >= 11) {
				int dx = a[0] + a[2] + a[4] + a[6] + a[8];
				int dy = a[1] + a[3] + a[5] + a[7] + a[9];
				cs_curve(c, a[0], a[1], a[2], a[3], a[4], a[5]);
				if (abs(dx) > abs(dy))
					cs_curve(c, a[6], a[7], a[8], a[9], a[10], -dy);
				else
					cs_curve(c, a[6], a[7], a[8], a[9], -dx, a[10]);
			}
			break;
		}
		c->sp = 0;
	}
	c->depth--;
	return 1;
}

/* ---------- Type 1 ---------- */

/* Type 1 text is locked with a running key */
static void t1_unlock(uchar *p, size_t n, unsigned r)
{
	while (n--) {
		uchar c = *p;
		*p++ = c ^ (r >> 8);
		r = ((c + r) * 52845 + 22719) & 0xffff;
	}
}

static const uchar *find(const uchar *p, const uchar *e, const char *s)
{
	size_t n = strlen(s);

	for (; p && e - p >= (long)n; p++) {
		p = memchr(p, s[0], e - p);
		if (!p || e - p < (long)n)
			return NULL;
		if (!memcmp(p, s, n))
			return p;
	}
	return NULL;
}

/* n bytes of a locked charstring after "RD ": ready to run, or NULL */
static const uchar *t1_string(struct font *f, const uchar **pp, const uchar *e, int *len)
{
	const uchar *p = *pp;
	uchar *q;
	double n;

	p = skip_ws(get_num(skip_ws(p, e), e, &n), e);
	p = skip_token(p, e);			/* RD or -| */
	p++;
	if (n < 0 || n > e - p || n > 65535)
		return NULL;
	*pp = p + (int)n;
	q = (uchar *)p;				/* our own copy of the font */
	*len = (int)n;
	if (f->leniv >= 0) {
		t1_unlock(q, *len, 4330);
		if (*len < f->leniv)
			return NULL;
		q += f->leniv;
		*len -= f->leniv;
	}
	return q;
}

static int t1_open(struct font *f)
{
	uchar *d = f->data, *e = d + f->len, *w;
	const uchar *p, *q;
	double v;
	int i;

	/* a PC file has a mark and a length before each part: take them out */
	if (f->len > 6 && d[0] == 0x80) {
		uchar *o = d;
		for (w = d; e - w > 6 && w[0] == 0x80 && w[1] != 3; ) {
			size_t n = w[2] | w[3] << 8 | w[4] << 16 | (size_t)w[5] << 24;
			w += 6;
			if (n > (size_t)(e - w))
				n = e - w;
			memmove(o, w, n);
			o += n;
			w += n;
		}
		f->len = o - d;
		e = o;
	}
	p = find(d, e, "eexec");
	if (!p)
		return 0;
	p += 5;
	while (p < e && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
		p++;
	w = (uchar *)p;
	/* the locked part may be written in hex */
	for (i = 0; i < 4 && p + i < e; i++)
		if (!((p[i] >= '0' && p[i] <= '9') || ((p[i] | 32) >= 'a' && (p[i] | 32) <= 'f')))
			break;
	if (i == 4) {
		uchar *o = w;
		int hi = -1;
		for (; p < e; p++) {
			int c = *p;
			c = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ?
			    (c | 32) - 'a' + 10 : -1;
			if (c < 0)
				continue;
			if (hi < 0) {
				hi = c;
			} else {
				*o++ = hi << 4 | c;
				hi = -1;
			}
		}
		e = o;
	}
	t1_unlock(w, e - w, 55665);
	/* the open part: the matrix and which letter each byte is */
	f->fm[0] = f->fm[3] = 0.001;
	if ((p = find(d, w, "/FontMatrix"))) {
		p = skip_ws(p + 11, w);
		if (p < w && (*p == '[' || *p == '{'))
			for (p++, i = 0; i < 6; i++)
				p = get_num(skip_ws(p, w), w, &f->fm[i]);
		if (f->fm[0] == 0)
			f->fm[0] = f->fm[3] = 0.001;
	}
	if (f->built_in && (p = find(d, w, "/Encoding"))) {
		p = skip_ws(p + 9, w);
		if (w - p > 8 && !memcmp(p, "Standard", 8)) {
			for (i = 0; i < 256; i++)
				if (f->enc[i] == NONAME && !f->dname[i] && enc_std[i])
					f->enc[i] = enc_std[i];
		} else {
			while (p < w) {
				const uchar *t = skip_ws(p, w);
				p = skip_token(t, w);
				if (p - t == 3 && !memcmp(t, "def", 3))
					break;
				if (p - t == 8 && !memcmp(t, "readonly", 8))
					break;
				if (p - t != 3 || memcmp(t, "dup", 3))
					continue;
				p = skip_ws(get_num(skip_ws(p, w), w, &v), w);
				if (p >= w || *p != '/' || v < 0 || v > 255)
					continue;
				t = p + 1;
				p = skip_token(p, w);
				i = (int)v;
				if (f->enc[i] != NONAME || f->dname[i])
					continue;
				f->enc[i] = name_find((const char *)t, p - t);
				if (f->enc[i] == NONAME) {
					f->dname[i] = mget(p - t + 1);
					memcpy(f->dname[i], t, p - t);
				}
			}
		}
	}
	f->leniv = 4;
	if ((p = find(w, e, "/lenIV"))) {
		get_num(skip_ws(p + 6, e), e, &v);
		f->leniv = (int)v;
	}
	q = find(w, e, "/CharStrings");
	if (!q)
		return 0;
	if ((p = find(w, e, "/Subrs")) && p < q) {
		p = get_num(skip_ws(p + 6, e), e, &v);
		if (v > 0 && v < 20000) {
			f->nsubr = (int)v;
			f->subr = mget(f->nsubr * sizeof(*f->subr));
			while (p < e) {
				const uchar *t = skip_ws(p, e);
				const uchar *s;
				int n;
				p = skip_token(t, e);
				if (*t == '/' || (p - t == 2 && !memcmp(t, "ND", 2)) ||
				    (p - t == 3 && !memcmp(t, "def", 3)))
					break;
				if (p - t != 3 || memcmp(t, "dup", 3))
					continue;
				p = get_num(skip_ws(p, e), e, &v);
				s = t1_string(f, &p, e, &n);
				if (!s)
					break;
				if (v >= 0 && v < f->nsubr) {
					f->subr[(int)v].p = s;
					f->subr[(int)v].len = n;
				}
			}
			q = find(p, e, "/CharStrings");
			if (!q)
				return 0;
		}
	}
	p = get_num(skip_ws(q + 12, e), e, &v);
	if (v < 1 || v > 20000)
		return 0;
	i = (int)v + 1;
	f->t1 = mget(i * sizeof(*f->t1));
	while (p < e && f->nt1 < i) {
		const uchar *t = skip_ws(p, e);
		struct t1glyph *g = &f->t1[f->nt1];
		p = skip_token(t, e);
		if (*t != '/') {
			if (p - t == 3 && !memcmp(t, "end", 3) && f->nt1)
				break;
			continue;
		}
		g->name = (const char *)t + 1;
		g->nlen = p - t - 1;
		g->p = t1_string(f, &p, e, &g->len);
		if (!g->p)
			break;
		f->nt1++;
	}
	if (!f->nt1)
		return 0;
	f->nglyphs = f->nt1;
	f->kind = F_T1;
	return 1;
}

static int t1_by_name(const struct font *f, const char *name)
{
	int i, n = strlen(name);

	for (i = 0; i < f->nt1; i++)
		if (f->t1[i].nlen == n && !memcmp(f->t1[i].name, name, n))
			return i;
	return -1;
}

static int t1_glyph(struct font *f, int g, int depth, int ox, int oy)
{
	struct cs c;

	if (g < 0 || g >= f->nt1 || depth > 2)
		return 0;
	memset(&c, 0, sizeof(c));
	c.f = f;
	c.x = c.sbx = ox;
	c.y = oy;
	c.depth = depth;
	t1_run(&c, f->t1[g].p, f->t1[g].len);
	ra_close();
	return 1;
}

static int t1_run(struct cs *c, const uchar *s, int len)
{
	struct font *f = c->f;
	const uchar *e = s + len;
	int *a = c->st, n;

	if (!s || ++c->depth > 12)
		return 0;
	while (s < e) {
		int b = *s++, v;
		if (++c->steps > 200000)
			return 0;
		if (b >= 32) {
			if (b <= 246) {
				v = b - 139;
			} else if (b <= 250) {
				if (s >= e)
					return 0;
				v = (b - 247) * 256 + *s++ + 108;
			} else if (b <= 254) {
				if (s >= e)
					return 0;
				v = -(b - 251) * 256 - *s++ - 108;
			} else {
				if (e - s < 4)
					return 0;
				v = (int)((u32)s[0] << 24 | s[1] << 16 | s[2] << 8 | s[3]);
				s += 4;
			}
			if (c->sp < 60)		/* big ones are divided next: keep them whole */
				a[c->sp++] = v > 30000000 || v < -30000000 ? v : v * 64;
			continue;
		}
		n = c->sp;
		switch (b) {
		case 13:			/* where it starts and its width */
			if (n >= 2) {
				c->x += a[0];
				c->lsb = a[0];
			}
			break;
		case 21: case 22: case 4: {
			int dx = b == 4 ? 0 : b == 22 ? (n > 0 ? a[n - 1] : 0) : n > 1 ? a[n - 2] : 0;
			int dy = b == 22 ? 0 : n > 0 ? a[n - 1] : 0;
			if (c->flex) {		/* a point of a flex, not a move */
				c->x += dx;
				c->y += dy;
			} else {
				cs_move(c, dx, dy);
			}
			break;
		}
		case 5:
			if (n >= 2)
				cs_line(c, a[0], a[1]);
			break;
		case 6:
			if (n >= 1)
				cs_line(c, a[0], 0);
			break;
		case 7:
			if (n >= 1)
				cs_line(c, 0, a[0]);
			break;
		case 8:
			if (n >= 6)
				cs_curve(c, a[0], a[1], a[2], a[3], a[4], a[5]);
			break;
		case 30:
			if (n >= 4)
				cs_curve(c, 0, a[0], a[1], a[2], a[3], 0);
			break;
		case 31:
			if (n >= 4)
				cs_curve(c, a[0], 0, a[1], a[2], 0, a[3]);
			break;
		case 9:
			ra_close();
			break;
		case 10:
			if (n < 1)
				return 0;
			v = a[--c->sp] >> 6;
			if (v < 0 || v >= f->nsubr)
				continue;
			if (!t1_run(c, f->subr[v].p, f->subr[v].len))
				return 0;
			continue;
		case 11:
			c->depth--;
			return 1;
		case 14:
			return 0;
		case 12:
			b = s < e ? *s++ : 0;
			if (b == 12) {			/* div */
				if (n >= 2 && a[n - 1]) {
					double q = (double)a[n - 2] / a[n - 1];
					if (a[n - 2] > 1920000000 || a[n - 2] < -1920000000)
						q = q * 64;
					a[n - 2] = (int)(q * 64);
					c->sp--;
				}
				continue;
			}
			if (b == 16) {			/* call a PostScript routine */
				int k, cnt;
				if (n < 2)
					return 0;
				v = a[n - 1] >> 6;
				cnt = a[n - 2] >> 6;
				c->sp -= 2;
				if (cnt < 0 || cnt > c->sp)
					cnt = c->sp;
				c->nps = 0;
				for (k = 0; k < cnt && k < 8; k++)
					c->ps[c->nps++] = a[--c->sp];
				if (v == 1) {
					c->flex = 1;
					c->nflex = 0;
				} else if (v == 2) {
					if (c->nflex < 7) {
						c->fx[c->nflex] = c->x;
						c->fy[c->nflex++] = c->y;
					}
				} else if (v == 0) {
					if (c->nflex == 7) {
						int *X = c->fx, *Y = c->fy;
						ra_cubic(px(X[1], Y[1]), py(X[1], Y[1]),
							 px(X[2], Y[2]), py(X[2], Y[2]),
							 px(X[3], Y[3]), py(X[3], Y[3]));
						ra_cubic(px(X[4], Y[4]), py(X[4], Y[4]),
							 px(X[5], Y[5]), py(X[5], Y[5]),
							 px(X[6], Y[6]), py(X[6], Y[6]));
					}
					c->flex = 0;
					/* gives back where it ended */
					c->nps = 2;
					c->ps[0] = c->x;
					c->ps[1] = c->y;
				} else if (v == 3) {
					c->nps = 1;
					c->ps[0] = 3 * 64;
				}
				continue;
			}
			if (b == 17) {			/* pop */
				if (c->sp < 60)
					a[c->sp++] = c->nps > 0 ? c->ps[--c->nps] : 0;
				continue;
			}
			if (b == 7 && n >= 4) {		/* sbw */
				c->x += a[0];
				c->y += a[1];
				c->lsb = a[0];
			}
			if (b == 6 && n >= 5) {		/* a letter and its accent */
				int ax = a[1] - a[0] + c->lsb, ay = a[2];
				int bc = a[3] >> 6, ac = a[4] >> 6;
				int d = c->depth, ox = c->sbx;
				t1_glyph(f, t1_by_name(f, name_text + name_at[enc_std[bc & 255]]),
					 d, ox, 0);
				t1_glyph(f, t1_by_name(f, name_text + name_at[enc_std[ac & 255]]),
					 d, ox + ax, ay);
				return 0;
			}
			break;
		}
		c->sp = 0;
	}
	c->depth--;
	return 1;
}

/* ---------- codes longer than a byte ---------- */

static unsigned hex_code(const uchar *p, const uchar *e, int *n)
{
	struct ob o = { p, e, 0, 0 };
	uchar b[8];
	unsigned v = 0;
	int i, k = ob_string(o, b, sizeof(b));

	for (i = 0; i < k && i < 4; i++)
		v = v << 8 | b[i];
	if (n)
		*n = k;
	return v;
}

static void cm_add(struct cmap *m, unsigned lo, unsigned hi, int to)
{
	if (m->nr == m->cap) {
		if (m->cap > 60000)
			return;
		m->cap = m->cap ? m->cap * 2 : 64;
		m->r = mgrow(m->r, m->cap * sizeof(*m->r));
	}
	m->r[m->nr].lo = lo;
	m->r[m->nr].hi = hi;
	m->r[m->nr++].to = to;
}

static int range_cmp(const void *a, const void *b)
{
	const struct range *x = a, *y = b;

	return x->lo < y->lo ? -1 : x->lo > y->lo;
}

/* a CMap's text: cid or (for ToUnicode) bf ranges */
static struct cmap *cm_parse(const uchar *p, size_t len)
{
	const uchar *e = p + len, *t[3];
	struct cmap *m = mget(sizeof(*m));
	int mode = 0, k = 0;

	while (p < e) {
		const uchar *s = skip_ws(p, e);
		int n;
		if (s >= e)
			break;
		p = *s == '[' && mode ? skip_value(s, e) : skip_token(s, e);
		if (*s == 'b' || *s == 'e' || *s == 'u') {
			static const struct { const char *s; int mode; } w[] = {
				{ "begincodespacerange", 1 }, { "begincidrange", 2 },
				{ "beginbfrange", 2 }, { "begincidchar", 3 }, { "beginbfchar", 3 },
			};
			unsigned i;
			mode = 0;
			for (i = 0; i < sizeof(w) / sizeof(w[0]); i++)
				if ((size_t)(p - s) == strlen(w[i].s) && !memcmp(s, w[i].s, p - s))
					mode = w[i].mode;
			k = 0;
			continue;
		}
		if (!mode)
			continue;
		t[k++] = s;
		if (mode == 1 && k == 2) {
			if (m->ncs < 24) {
				m->cs[m->ncs].lo = hex_code(t[0], e, &m->cs[m->ncs].n);
				m->cs[m->ncs].hi = hex_code(t[1], e, NULL);
				m->ncs++;
			}
			k = 0;
		} else if ((mode == 2 && k == 3) || (mode == 3 && k == 2)) {
			unsigned lo = hex_code(t[0], e, &n);
			unsigned hi = mode == 2 ? hex_code(t[1], e, NULL) : lo;
			const uchar *q = t[k - 1];
			k = 0;
			if (*q == '[') {
				struct ob a = { q, e, 0, 0 }, v;
				struct iter it = arr_start(a);
				for (; lo <= hi && arr_next(&it, &v); lo++)
					cm_add(m, lo, lo, hex_code(v.p, e, NULL));
			} else if (*q == '<') {
				int kn;
				unsigned u = hex_code(q, e, &kn);
				if (kn > 2)	/* several letters: the first will do */
					u >>= (kn > 4 ? 4 : kn) * 8 - 16;
				cm_add(m, lo, hi, u);
			} else {
				double v;
				get_num(q, e, &v);
				cm_add(m, lo, hi, (int)v);
			}
		}
		tick();
	}
	if (m->nr)
		qsort(m->r, m->nr, sizeof(*m->r), range_cmp);
	return m;
}

static int cm_find(const struct cmap *m, unsigned c)
{
	int lo = 0, hi = m->nr - 1;

	while (lo <= hi) {
		int k = (lo + hi) / 2;
		if (c < m->r[k].lo)
			hi = k - 1;
		else if (c > m->r[k].hi)
			lo = k + 1;
		else
			return m->r[k].to + c - m->r[k].lo;
	}
	return -1;
}

/* ---------- opening a document's font ---------- */

static int has(const char *s, const char *words)
{
	char w[24];
	int n;

	for (; *words; words += n + (words[n] != 0)) {
		const char *p;
		n = strcspn(words, "|");
		memcpy(w, words, n);
		w[n] = 0;
		for (p = s; *p; p++)
			if (!strncasecmp(p, w, n))
				return 1;
	}
	return 0;
}

/* one of our own fonts instead of the document's */
static void own_font(struct font *f, const char *name, int flags)
{
	char file[300];
	const char *fam;
	struct stat sb;
	int fd, bold = has(name, "bold|black|heavy|demi") || (flags & 0x40000);
	int italic = has(name, "italic|oblique") || (flags & 0x40);

	f->ours = 1;
	if (has(name, "symbol|dingbat|wingding")) {
		fam = "signs";
		bold = italic = 0;
	} else if (has(name, "courier|mono|consol|typewriter|fixed|lucidacon") || (flags & 1))
		fam = "mono";
	else if (has(name, "arial|helvetica|sans|verdana|tahoma|calibri"))
		fam = "sans";
	else if (has(name, "times|serif|roman|georgia|garamond|cambria|palatino|bookman|century|minion")
		 || (flags & 2))
		fam = "serif";
	else
		fam = "sans";
	snprintf(file, sizeof(file), "%s%s%s%s.ttf", font_dir, fam, bold ? "b" : "", italic ? "i" : "");
	f->kind = F_NONE;
	mfree(f->data);
	f->data = NULL;
	f->len = 0;
	fd = open(file, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return;
	if (fstat(fd, &sb) == 0 && sb.st_size > 0 && sb.st_size < 400000) {
		f->data = mget(sb.st_size);
		if (read(fd, f->data, sb.st_size) == sb.st_size)
			f->len = sb.st_size;
	}
	close(fd);
	if (f->len)
		tt_open(f);
}

static void set_encoding(struct font *f, struct ob dict, const char *name, int embedded)
{
	struct ob enc = dict_get(dict, "Encoding"), base = enc, d, v;
	const unsigned short *t = NULL;
	struct iter it;
	int i, code = 0;

	for (i = 0; i < 256; i++)
		f->enc[i] = NONAME;
	if (ob_type(enc) == T_DICT)
		base = dict_get(enc, "BaseEncoding");
	if (name_is(base, "WinAnsiEncoding"))
		t = enc_win;
	else if (name_is(base, "MacRomanEncoding"))
		t = enc_mac;
	else if (name_is(base, "StandardEncoding"))
		t = enc_std;
	f->has_enc = t != NULL;
	if (!t && !embedded)
		t = has(name, "dingbat") ? enc_zapf : has(name, "symbol") ? enc_sym :
		    name_is(dict_get(dict, "Subtype"), "TrueType") ? enc_win : enc_std;
	f->built_in = !t;
	if (t)
		for (i = 0; i < 256; i++)
			if (t[i])
				f->enc[i] = t[i];
	d = dict_get(enc, "Differences");
	if (!d.p)
		return;
	it = arr_start(d);
	while (arr_next(&it, &v)) {
		v = resolve(v);
		if (ob_type(v) == T_NUM) {
			code = ob_int(v, 0);
		} else if (ob_type(v) == T_NAME) {
			if (code >= 0 && code < 256) {
				char b[64];
				int n = ob_name(v, b, sizeof(b));
				f->enc[code] = name_find(b, n);
				if (f->enc[code] == NONAME && n > 0) {
					f->dname[code] = mget(n + 1);
					memcpy(f->dname[code], b, n);
				}
			}
			code++;
		}
	}
	f->has_enc = 1;
}

/* the font program inside the document, or nothing */
static void embedded_font(struct font *f, struct ob desc)
{
	static const char *const key[3] = { "FontFile", "FontFile2", "FontFile3" };
	int i;

	for (i = 0; i < 3; i++) {
		struct ob o = dict_get(desc, key[i]);
		if (ob_type(o) != T_DICT)
			continue;
		f->data = stream_all(o, &f->len);
		if (!f->data)
			continue;
		/* what it really is, whatever the key says */
		if (f->len > 4 && f->data[0] == 1 && f->data[1] == 0 && f->data[2] <= 16 &&
		    f->data[2] >= 4)
			cff_open(f, 0);
		if (f->kind == F_NONE && f->len > 12 &&
		    (g32(f, 0) == 0x10000 || !memcmp(f->data, "true", 4) ||
		     !memcmp(f->data, "OTTO", 4) || !memcmp(f->data, "ttcf", 4)))
			tt_open(f);
		if (f->kind == F_NONE && f->len > 100 && (f->data[0] == '%' || f->data[0] == 0x80))
			t1_open(f);
		if (f->kind != F_NONE)
			return;
		mfree(f->data);
		f->data = NULL;
		f->len = 0;
	}
}

static void wide_font(struct font *f, struct ob dict)
{
	struct ob d = arr_get(dict_get(dict, "DescendantFonts"), 0), o, w;
	struct ob enc = dict_get(dict, "Encoding"), desc = dict_get(d, "FontDescriptor");
	char name[128];
	int pass;
	size_t n;

	f->wide = 1;
	ob_name(dict_get(dict, "BaseFont"), name, sizeof(name));
	f->dw = ob_num(dict_get(d, "DW"), 1000);
	/* its widths: "first [w w w]" or "first last w"; first how many */
	w = dict_get(d, "W");
	for (pass = 0; pass < 2 && w.p; pass++) {
		struct iter it = arr_start(w);
		struct ob a, b, c;
		int top = 0;
		while (arr_next(&it, &a) && arr_next(&it, &b)) {
			int first = ob_int(resolve(a), 0), k;
			b = resolve(b);
			if (ob_type(b) == T_ARR) {
				struct iter i2 = arr_start(b);
				for (k = first; arr_next(&i2, &c); k++)
					if (pass && k >= 0 && k < f->ncw)
						f->cw[k] = ob_num(resolve(c), 0);
				k--;
			} else {
				int last = ob_int(b, 0);
				double v;
				if (!arr_next(&it, &c))
					break;
				v = ob_num(resolve(c), 0);
				for (k = first; pass && k <= last && k < f->ncw; k++)
					if (k >= 0)
						f->cw[k] = v;
				k = last;
			}
			if (k > top)
				top = k;
			tick();
		}
		if (!pass) {
			int k;
			f->ncw = top > 65535 ? 65536 : top + 1;
			f->cw = mget(f->ncw * sizeof(*f->cw));
			for (k = 0; k < f->ncw; k++)
				f->cw[k] = -1;
		}
	}
	o = dict_get(d, "CIDToGIDMap");
	if (ob_type(o) == T_DICT)
		f->c2g = stream_all(o, &f->c2g_len);
	if (ob_type(enc) == T_NAME) {
		char b[64];
		n = ob_name(enc, b, sizeof(b));
		f->vertical = n > 2 && !strcmp(b + n - 2, "-V");
		f->two = 1;
	} else if (ob_type(enc) == T_DICT) {
		uchar *t = stream_all(enc, &n);
		if (t)
			f->cm = cm_parse(t, n);
		mfree(t);
		f->vertical = ob_int(dict_get(enc, "WMode"), 0);
		if (!f->cm || !f->cm->nr || !f->cm->ncs)
			f->two = 1;
	} else {
		f->two = 1;
	}
	embedded_font(f, desc);
	if (f->kind == F_NONE) {
		uchar *t;
		o = dict_get(dict, "ToUnicode");
		t = ob_type(o) == T_DICT ? stream_all(o, &n) : NULL;
		if (t)
			f->uni = cm_parse(t, n);
		mfree(t);
		own_font(f, name, ob_int(dict_get(desc, "Flags"), 0));
	}
}

static void plain_font(struct font *f, struct ob dict)
{
	struct ob desc = dict_get(dict, "FontDescriptor"), w = dict_get(dict, "Widths");
	int flags = ob_int(dict_get(desc, "Flags"), 0), first, i;
	double miss = ob_num(dict_get(desc, "MissingWidth"), 0);
	char name[128];

	ob_name(dict_get(dict, "BaseFont"), name, sizeof(name));
	f->symbolic = flags & 4;
	if (name_is(dict_get(dict, "Subtype"), "Type3")) {
		f->kind = F_T3;
		set_encoding(f, dict, "", 1);
	} else {
		int emb = dict_raw(desc, "FontFile").p || dict_raw(desc, "FontFile2").p ||
			  dict_raw(desc, "FontFile3").p;
		set_encoding(f, dict, name, emb);
		embedded_font(f, desc);
		if (f->kind == F_NONE) {
			if (emb)
				set_encoding(f, dict, name, 0);
			own_font(f, name, flags);
		}
	}
	for (i = 0; i < 256; i++) {
		f->gid[i] = -2;
		f->width[i] = w.p ? miss : -1;
	}
	if (w.p) {
		struct iter it = arr_start(w);
		struct ob v;
		first = ob_int(dict_get(dict, "FirstChar"), 0);
		for (i = first; i < 256 && arr_next(&it, &v); i++)
			if (i >= 0)
				f->width[i] = ob_num(resolve(v), 0);
	}
}

static void font_free(struct font *f)
{
	int i;

	mfree(f->data);
	for (i = 0; i < 256; i++)
		mfree(f->dname[i]);
	if (f->cm)
		mfree(f->cm->r);
	mfree(f->cm);
	if (f->uni)
		mfree(f->uni->r);
	mfree(f->uni);
	mfree(f->c2g);
	mfree(f->cw);
	mfree(f->t1);
	mfree(f->subr);
	mfree(f);
}

void font_flush(void)
{
	while (fonts) {
		struct font *n = fonts->next;
		font_free(fonts);
		fonts = n;
	}
}

struct font *font_get(struct ob dict, int num)
{
	struct font *volatile f;
	const uchar *id = dict.p;
	jmp_buf outer;
	int b;

	for (f = fonts; f; f = f->next)
		if (num ? f->num == num : f->dict.p == id) {
			f->dict = dict;
			return f;
		}
	b = mem_begin();
	f = mget(sizeof(*f));
	f->dict = dict;
	f->num = num;
	memcpy(outer, trap, sizeof(trap));
	if (setjmp(trap) == 0) {
		if (name_is(dict_get(dict, "Subtype"), "Type0"))
			wide_font(f, dict);
		else
			plain_font(f, dict);
	} else {			/* too big: without its own letters */
		memcpy(trap, outer, sizeof(trap));
		if (fail_why == stopped)
			fail(stopped);
		mem_drop(b);
		b = mem_begin();
		f = mget(sizeof(*f));
		f->dict = dict;
		f->num = num;
	}
	memcpy(trap, outer, sizeof(trap));
	mem_end(b, M_CACHE);
	f->next = fonts;
	fonts = f;
	return f;
}

/* ---------- from text to glyphs ---------- */

static int simple_gid(struct font *f, int c)
{
	const char *name = code_name(f, c);
	int g = 0, u;

	switch (f->kind) {
	case F_T3:
		return c;
	case F_T1:
		return name ? t1_by_name(f, name) : -1;
	case F_CFF:
		if (f->cid)
			return c < f->nglyphs ? c : -1;
		g = name ? cff_by_name(f, name) : 0;
		if (!g && (f->built_in || !name))
			g = cff_builtin(f, c);
		return g ? g : -1;
	case F_TT:
		u = name ? name_unicode(name) : 0;
		if (f->ours) {
			if (!name || !u)
				return -1;
			g = tt_lookup(f, f->c31, u);
			if (!g && u == 0xa0)
				g = tt_lookup(f, f->c31, ' ');
			return g ? g : -1;
		}
		if (f->has_enc && name && (!f->symbolic || !f->c30)) {
			if (u)
				g = tt_lookup(f, f->c31, u);
			if (!g && f->c10) {
				int k, i = f->enc[c];
				for (k = 0; k < 256 && i != NONAME; k++)
					if (enc_mac[k] == i) {
						g = tt_lookup(f, f->c10, k);
						break;
					}
			}
			if (!g)
				g = tt_by_name(f, name);
			if (g)
				return g;
		}
		if (f->c30) {
			int hi;
			g = tt_lookup(f, f->c30, c);
			for (hi = 0xf000; !g && hi <= 0xf200; hi += 0x100)
				g = tt_lookup(f, f->c30, hi + c);
		}
		if (!g)
			g = tt_lookup(f, f->c10, c);
		if (!g && f->c31) {
			u = enc_win[c] ? name_uni[enc_win[c]] : c;
			g = tt_lookup(f, f->c31, u);
			if (!g)
				g = tt_lookup(f, f->c31, 0xf000 + c);
		}
		if (!g && name)
			g = tt_by_name(f, name);
		if (!g && !f->c30 && !f->c10 && !f->c31)
			g = c;
		return g ? g : -1;
	}
	return -1;
}

int font_next(struct font *f, const uchar *s, const uchar *e, int *gid, double *w, int *space)
{
	int n = 1, c = *s, cid;

	*space = 0;
	if (!f->wide) {
		*space = c == ' ';
		if (f->gid[c] == -2) {
			f->gid[c] = simple_gid(f, c);
			if (f->width[c] < 0)		/* the document doesn't say */
				f->width[c] = f->kind == F_TT && f->gid[c] >= 0 ?
					      tt_advance(f, f->gid[c]) * 1000 : 0;
		}
		*gid = f->gid[c];
		*w = f->width[c];
		return 1;
	}
	if (f->two) {
		if (e - s < 2) {
			*gid = -1;
			*w = 0;
			return e - s;
		}
		n = 2;
		cid = c = s[0] << 8 | s[1];
	} else {
		int i, k = 0;
		unsigned v = 0;
		/* the shortest code that is in one of the ranges */
		for (n = 0; !k && n < 4 && s + n < e; ) {
			v = v << 8 | s[n++];
			for (i = 0; i < f->cm->ncs; i++)
				if (f->cm->cs[i].n == n && v >= f->cm->cs[i].lo && v <= f->cm->cs[i].hi)
					k = 1;
		}
		if (!k) {
			n = f->cm->cs[0].n;
			if (n < 1 || n > e - s)
				n = 1;
		}
		c = v;
		cid = cm_find(f->cm, v);
		if (cid < 0)
			cid = 0;
		*space = n == 1 && c == ' ';
	}
	*w = cid < f->ncw && f->cw[cid] >= 0 ? f->cw[cid] : f->dw;
	if (f->ours) {
		int u = f->uni ? cm_find(f->uni, c) : -1;
		*gid = u > 0 ? tt_lookup(f, f->c31, u) : -1;
		if (!*gid)
			*gid = -1;
	} else if (f->kind == F_CFF) {
		if (f->cid) {
			*gid = cff_by_sid(f, cid);
		} else {
			*gid = cid;
			if (f->c2g && (size_t)cid * 2 + 1 < f->c2g_len)
				*gid = f->c2g[cid * 2] << 8 | f->c2g[cid * 2 + 1];
		}
	} else {
		*gid = cid;
		if (f->c2g)
			*gid = (size_t)cid * 2 + 1 < f->c2g_len ?
			       f->c2g[cid * 2] << 8 | f->c2g[cid * 2 + 1] : 0;
	}
	return n;
}

int font_vertical(struct font *f)
{
	return f->vertical;
}

int font_outline(struct font *f, int g, const double m[4], double dx, double dy, double w)
{
	static const double one[4] = { 1, 0, 0, 1 };
	double k[4];
	int i;

	if (g < 0)
		return 0;
	switch (f->kind) {
	case F_TT:
		for (i = 0; i < 4; i++)
			k[i] = m[i] / f->upem;
		if (f->ours && w > 0) {
			double a = tt_advance(f, g);
			if (a > w * 1.01) {
				k[0] *= w / a;
				k[1] *= w / a;
			}
		}
		set_xf(k, dx, dy);
		return tt_outline(f, g, 0, one, 0, 0);
	case F_CFF:
	case F_T1: {
		const double *a = f->fm;
		double q[4] = { a[0], a[1], a[2], a[3] };
		if (f->kind == F_CFF && f->cid && f->nfd) {
			const double *b = f->fdm[0];
			q[0] = b[0] * a[0] + b[1] * a[2];
			q[1] = b[0] * a[1] + b[1] * a[3];
			q[2] = b[2] * a[0] + b[3] * a[2];
			q[3] = b[2] * a[1] + b[3] * a[3];
		}
		k[0] = q[0] * m[0] + q[1] * m[2];
		k[1] = q[0] * m[1] + q[1] * m[3];
		k[2] = q[2] * m[0] + q[3] * m[2];
		k[3] = q[2] * m[1] + q[3] * m[3];
		set_xf(k, dx + a[4] * m[0] + a[5] * m[2], dy + a[4] * m[1] + a[5] * m[3]);
		return f->kind == F_CFF ? cff_glyph(f, g, 0, 0, 0) : t1_glyph(f, g, 0, 0, 0);
	}
	}
	return 0;
}

int font_type3(struct font *f, double fm[6], struct ob *res)
{
	if (f->kind != F_T3)
		return 0;
	if (arr_nums(dict_get(f->dict, "FontMatrix"), fm, 6) != 6) {
		fm[0] = fm[3] = 0.001;
		fm[1] = fm[2] = fm[4] = fm[5] = 0;
	}
	*res = dict_get(f->dict, "Resources");
	return 1;
}

struct ob font_proc(struct font *f, int code)
{
	const char *n = code_name(f, code & 255);
	struct ob none = { 0 };

	return n ? dict_get(dict_get(f->dict, "CharProcs"), n) : none;
}
