/*
 * text.c - letters for Paint's text tool, from the TrueType fonts that the
 * PDF Reader brings (/usr/share/sxread: Liberation Sans, Serif and Mono,
 * each plain, bold, italic and both).
 *
 * A text becomes a mask: for each pixel how much of it the letters cover,
 * 0 to 255, so edges are smooth. A letter's outline is turned into lines,
 * and each line adds to a sum for each pixel it goes through what it
 * covers there; summed up along a row that is the letter (the way of
 * Raph Levien's font-rs).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "paint.h"

#ifndef FONT_DIR
#define FONT_DIR	"/usr/share/sxread/"
#endif

const char *const font_name[NFONTS] = { "Sans", "Serif", "Typewriter" };
static const char *const file_name[NFONTS] = { "sans", "serif", "mono" };

typedef unsigned int u32;

static struct {
	int is;				/* font, bold, italic; -1 none */
	uchar *d;
	u32 len;
	u32 loca, glyf, glyf_len, hmtx, cmap;
	int longloca, nglyphs, nhm, upem, up, down;
} f = { .is = -1 };

/* ---------- the font file ---------- */

static int g8(u32 at) { return at < f.len ? f.d[at] : 0; }
static int g16(u32 at) { return g8(at) << 8 | g8(at + 1); }
static int gs16(u32 at) { return (short)g16(at); }
static u32 g32(u32 at) { return (u32)g16(at) << 16 | g16(at + 2); }

static u32 table(const char *tag, u32 *len)
{
	int n = g16(4), i;

	for (i = 0; i < n && i < 100; i++) {
		u32 e = 12 + 16 * i;
		if (e + 16 <= f.len && !memcmp(f.d + e, tag, 4)) {
			if (len)
				*len = g32(e + 12);
			return g32(e + 8);
		}
	}
	return 0;
}

static int font_open(int font, int bold, int italic)
{
	int is = font * 4 + (bold != 0) * 2 + (italic != 0), i, n;
	char path[300];
	u32 head, maxp, hhea, cmap;
	FILE *file;
	long len;

	if (is == f.is)
		return 1;
	free(f.d);
	memset(&f, 0, sizeof(f));
	f.is = -1;
	snprintf(path, sizeof(path), "%s%s%s%s.ttf", FONT_DIR, file_name[font],
		 bold ? "b" : "", italic ? "i" : "");
	file = fopen(path, "rb");
	if (!file)
		return 0;
	fseek(file, 0, SEEK_END);
	len = ftell(file);
	rewind(file);
	if (len < 100 || len > 2000000 || !(f.d = malloc(len)) ||
	    fread(f.d, 1, len, file) != (size_t)len) {
		fclose(file);
		return 0;
	}
	fclose(file);
	f.len = len;
	head = table("head", NULL);
	maxp = table("maxp", NULL);
	hhea = table("hhea", NULL);
	cmap = table("cmap", NULL);
	f.loca = table("loca", NULL);
	f.glyf = table("glyf", &f.glyf_len);
	f.hmtx = table("hmtx", NULL);
	if (!head || !maxp || !hhea || !cmap || !f.loca || !f.glyf || !f.hmtx)
		return 0;
	f.upem = g16(head + 18);
	if (f.upem < 16)
		return 0;
	f.longloca = g16(head + 50);
	f.nglyphs = g16(maxp + 4);
	f.up = gs16(hhea + 4);
	f.down = -gs16(hhea + 6);
	f.nhm = g16(hhea + 34);
	n = g16(cmap + 2);
	for (i = 0; i < n && i < 40; i++) {
		u32 t = cmap + g32(cmap + 8 + 8 * i);
		if (g16(t) == 4)
			f.cmap = t;
	}
	if (!f.cmap || f.nhm < 1)
		return 0;
	f.is = is;
	return 1;
}

static int glyph_of(unsigned u)
{
	u32 ends = f.cmap + 14, starts, d, r;
	int n = g16(f.cmap + 6) / 2, i, k;

	starts = ends + 2 * n + 2;
	d = starts + 2 * n;
	r = d + 2 * n;
	for (i = 0; i < n && (unsigned)g16(ends + 2 * i) < u; i++)
		;
	if (i == n || (unsigned)g16(starts + 2 * i) > u)
		return 0;
	k = g16(r + 2 * i);
	if (!k)
		return (u + g16(d + 2 * i)) & 0xffff;
	k = g16(r + 2 * i + k + 2 * (u - g16(starts + 2 * i)));
	return k ? (k + g16(d + 2 * i)) & 0xffff : 0;
}

static int advance(int g)
{
	return g16(f.hmtx + 4 * (g < f.nhm ? g : f.nhm - 1));
}

/* ---------- from lines to pixels ---------- */

/* the letter being drawn: aw x ah pixels, each with the sum of what the
 * lines cover in it, 65536 all of it */
static int *acc, aw, ah;

/* points are in 1/256ths of a pixel */
static void line(int x0, int y0, int x1, int y1)
{
	int dir = 1, y, xt;

	if (y0 == y1)
		return;
	if (y0 > y1) {
		int t = x0; x0 = x1; x1 = t;
		t = y0; y0 = y1; y1 = t;
		dir = -1;
	}
	xt = x0;
	for (y = y0 >> 8; y <= (y1 - 1) >> 8; y++) {
		int ya = y << 8 > y0 ? y << 8 : y0;
		int yb = (y + 1) << 8 < y1 ? (y + 1) << 8 : y1, d = (yb - ya) * dir;
		int xe = yb == y1 ? x1 :
			x0 + (int)((long long)(yb - y0) * (x1 - x0) / (y1 - y0));
		int xa = xt < xe ? xt : xe, xb = xt < xe ? xe : xt, i, had = 0, w;
		int *a;
		xt = xe;
		if (y < 0 || y >= ah)
			continue;
		a = acc + (size_t)y * aw;
		if (xa < 0) xa = 0;
		if (xb < 0) xb = 0;
		if (xa > (aw - 2) << 8) xa = (aw - 2) << 8;
		if (xb > (aw - 2) << 8) xb = (aw - 2) << 8;
		w = xb - xa;
		for (i = xa >> 8; ; i++) {
			/* the part of it in column i: how high, and how far in */
			int l = i << 8 > xa ? i << 8 : xa;
			int r = (i + 1) << 8 < xb ? (i + 1) << 8 : xb;
			int part = r >= xb ? d - had : (int)((long long)d * (r - l) / w);
			int in = 512 - (l + r - 2 * (i << 8));	/* 0..512 */
			a[i] += part * in / 2;
			a[i + 1] += part * 256 - part * in / 2;
			had += part;
			if (r >= xb)
				break;
		}
	}
}

static void quad(int x0, int y0, int x1, int y1, int x2, int y2)
{
	int d = abs(x0 - 2 * x1 + x2) + abs(y0 - 2 * y1 + y2), n = 1, i;
	int x = x0, y = y0;

	while (n < 16 && n * n * 100 < d)
		n++;
	for (i = 1; i <= n; i++) {
		int u = n - i, nx, ny;
		nx = (int)((long long)(u * u) * x0 + 2LL * u * i * x1 + (long long)(i * i) * x2) / (n * n);
		ny = (int)((long long)(u * u) * y0 + 2LL * u * i * y1 + (long long)(i * i) * y2) / (n * n);
		line(x, y, nx, ny);
		x = nx;
		y = ny;
	}
}

/* font units and 1/64ths to 1/256ths of a pixel */
static int g_size, g_x, g_y;

static int sc(int v)
{
	return (int)((long long)v * g_size * 256 / f.upem);
}

static void outline(int g, int dx, int dy, int depth)
{
	u32 a, b, p, q;
	int nc, n, i, v, start = 0;
	struct { short x, y, on; } *t;

	if (g < 0 || g >= f.nglyphs || depth > 4)
		return;
	a = f.longloca ? g32(f.loca + 4 * g) : (u32)g16(f.loca + 2 * g) * 2;
	b = f.longloca ? g32(f.loca + 4 * g + 4) : (u32)g16(f.loca + 2 * g + 2) * 2;
	if (b <= a || a >= f.glyf_len)
		return;
	p = f.glyf + a;
	nc = gs16(p);
	p += 10;
	if (nc < 0) {			/* made of other letters: e and an accent */
		int fl;
		do {
			int sub, x, y;
			fl = g16(p);
			sub = g16(p + 2);
			p += 4;
			if (fl & 1) {
				x = gs16(p);
				y = gs16(p + 2);
				p += 4;
			} else {
				x = (signed char)g8(p);
				y = (signed char)g8(p + 1);
				p += 2;
			}
			p += fl & 8 ? 2 : fl & 0x40 ? 4 : fl & 0x80 ? 8 : 0;
			outline(sub, dx + (fl & 2 ? x : 0), dy + (fl & 2 ? y : 0), depth + 1);
		} while ((fl & 0x20) && p < f.len);
		return;
	}
	if (!nc)
		return;
	n = g16(p + 2 * (nc - 1)) + 1;
	if (n > 4000 || !(t = malloc(n * sizeof(*t))))
		return;
	q = p + 2 * nc;
	q += 2 + g16(q);		/* over the hints */
	for (i = 0; i < n; ) {
		int fl = g8(q++), rep = fl & 8 ? g8(q++) : 0;
		for (; rep >= 0 && i < n; rep--)
			t[i++].on = fl;
	}
	for (v = i = 0; i < n; i++) {
		int fl = t[i].on;
		if (fl & 2) {
			v += fl & 16 ? g8(q) : -g8(q);
			q++;
		} else if (!(fl & 16)) {
			v += gs16(q);
			q += 2;
		}
		t[i].x = v;
	}
	for (v = i = 0; i < n; i++) {
		int fl = t[i].on;
		if (fl & 4) {
			v += fl & 32 ? g8(q) : -g8(q);
			q++;
		} else if (!(fl & 32)) {
			v += gs16(q);
			q += 2;
		}
		t[i].y = v;
	}
#define X(k)	(g_x + sc(t[k].x + dx))
#define Y(k)	(g_y - sc(t[k].y + dy))
	for (i = 0; i < nc; i++) {
		int end = g16(p + 2 * i), k, m, x0, y0, x, y, cx = 0, cy = 0, have = 0;
		if (end >= n || end < start)
			break;
		/* begin on a point of the line, or half way between two */
		if (t[start].on & 1) {
			x0 = X(start);
			y0 = Y(start);
		} else if (t[end].on & 1) {
			x0 = X(end);
			y0 = Y(end);
		} else {
			x0 = (X(start) + X(end)) / 2;
			y0 = (Y(start) + Y(end)) / 2;
		}
		x = x0;
		y = y0;
		for (k = start, m = end - start + 1; m > 0; m--, k++) {
			int nx = X(k), ny = Y(k);
			if (t[k].on & 1) {
				if (have)
					quad(x, y, cx, cy, nx, ny);
				else
					line(x, y, nx, ny);
				x = nx;
				y = ny;
				have = 0;
				continue;
			}
			if (have) {
				int mx = (cx + nx) / 2, my = (cy + ny) / 2;
				quad(x, y, cx, cy, mx, my);
				x = mx;
				y = my;
			}
			cx = nx;
			cy = ny;
			have = 1;
		}
		if (have)
			quad(x, y, cx, cy, x0, y0);
		else
			line(x, y, x0, y0);
		start = end + 1;
	}
	free(t);
}

uchar *text_mask(const uchar *s, int n, int font, int size, int bold, int italic,
		 int *w, int *h, struct pt *at, int *lh)
{
	int up, down, x = 0, y, wide = 0, lines = 1, i, pad = size / 4 + 1;
	uchar *m;

	if (!font_open(font, bold, italic))
		return NULL;
	up = (f.up * size + f.upem - 1) / f.upem;
	down = (f.down * size + f.upem - 1) / f.upem;
	*lh = up + down;
	g_size = size;
	/* where each letter goes: a letter's width in 1/256ths */
	for (i = 0; i <= n; i++) {
		at[i].x = pad + (x >> 8);
		at[i].y = (lines - 1) * *lh;
		if (x > wide)
			wide = x;
		if (i == n)
			break;
		if (s[i] == '\n') {
			x = 0;
			lines++;
		} else {
			x += sc(advance(glyph_of(s[i])));
		}
	}
	*w = (wide >> 8) + 2 * pad + 1;
	*h = lines * *lh;
	if (*w > 8000 || *h > 8000 || (long)*w * *h > 3000000)
		return NULL;
	m = big_alloc((size_t)*w * *h);
	if (!m)
		return NULL;
	memset(m, 0, (size_t)*w * *h);
	aw = size * 2 + 2 * pad + 4;
	ah = *lh + 2;
	acc = malloc((size_t)aw * ah * sizeof(*acc));
	if (!acc) {
		free(m);
		return NULL;
	}
	for (x = y = i = 0; i < n; i++) {
		int g, j, k, left;
		if (s[i] == '\n') {
			x = 0;
			y += *lh;
			continue;
		}
		g = glyph_of(s[i]);
		if (s[i] == ' ') {
			x += sc(advance(g));
			continue;
		}
		memset(acc, 0, (size_t)aw * ah * sizeof(*acc));
		g_x = (pad << 8) + (x & 255);
		g_y = up << 8;
		outline(g, 0, 0, 0);
		left = x >> 8;
		for (j = 0; j < *lh; j++) {
			const int *a = acc + (size_t)j * aw;
			uchar *o = m + (size_t)(y + j) * *w + left;
			int sum = 0, e = aw < *w - left ? aw : *w - left;
			for (k = 0; k < e; k++) {
				int v;
				sum += a[k];
				v = abs(sum) >> 8;
				if (v) {
					v += o[k];
					o[k] = v > 255 ? 255 : v;
				}
			}
		}
		x += sc(advance(g));
	}
	free(acc);
	acc = NULL;
	return m;
}
