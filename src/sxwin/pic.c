/*
 * pic.c: drawing into window pictures (see sxwin.h for the layout).
 *
 * Every call takes a list of clip rectangles, in picture coordinates,
 * worked out by win.c: the parts of the window that are not under its
 * children or the siblings above it. Pixels are set a byte (8 pixels) at
 * a time with masks wherever the shape allows: fills and text are spans
 * of bytes, not single pixels, which matters on a 386SX.
 *
 * Modes: GR_MODE_COPY sets the colour; XOR, OR and AND combine the
 * colour number with the pixel's, plane by plane, as the VGA would.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>

#include "sxwin.h"
#include "common.h"
#include "fast.h"

/* ---- pictures ---- */

static int floor8(int x)
{
	return x >= 0 ? x >> 3 : -((7 - x) >> 3);
}

int pic_alloc(struct pic *p, int sx, int sy, int w, int h)
{
	u8 *b;
	size_t n;
	int i;

	if (w < 1)
		w = 1;
	if (h < 1)
		h = 1;
	p->bx = floor8(sx);
	p->px0 = sx - p->bx * 8;
	p->y = sy;
	p->bpr = floor8(sx + w - 1) - p->bx + 1;
	p->h = h;
	/* the planes one after the other, each at a multiple of 4 */
	n = ((size_t)p->bpr * h + 3) & ~(size_t)3;
	b = calloc(4 * n + 4, 1);	/* +4: row copies may read a byte past */
	if (!b) {
		memset(p, 0, sizeof(*p));
		return -1;
	}
	for (i = 0; i < 4; i++)
		p->pl[i] = b + i * n;
	return 0;
}

void pic_free(struct pic *p)
{
	free(p->pl[0]);
	memset(p, 0, sizeof(*p));
}

/* take n bits starting at bit sb of src into out, starting at bit 0 */
static void bits_get(u8 *out, const u8 *src, int sb, int n)
{
	int s = sb & 7, i, nb = (n + 7) >> 3;

	src += sb >> 3;
	if (!s) {
		memcpy(out, src, nb);
		return;
	}
	for (i = 0; i < nb; i++)
		out[i] = (u8)((src[i] << s) | (src[i + 1] >> (8 - s)));
}

/* put n bits from in (starting at bit 0) at bit db of dst */
static void bits_put(u8 *dst, int db, const u8 *in, int n)
{
	int s = db & 7, k, nb, e;

	dst += db >> 3;
	nb = (s + n + 7) >> 3;
	e = (s + n - 1) & 7;
	for (k = 0; k < nb; k++) {
		unsigned v = ((k > 0 ? in[k - 1] : 0) << (8 - s)) |
			((k < ((n + 7) >> 3)) ? (in[k] >> s) : 0);
		u8 m = 0xFF;
		if (k == 0)
			m &= 0xFF >> s;
		if (k == nb - 1)
			m &= (u8)(0xFF << (7 - e));
		if (!s)
			v = in[k];
		dst[k] = (dst[k] & ~m) | (v & m);
	}
}

/*
 * Copy n bits of one row from bit sb of src to bit db of dst, all
 * planes handled by the caller. When both start at the same bit of a
 * byte (a terminal scrolling up or down, most copies), the middle is a
 * memmove; bits_get/bits_put go a byte at a time with shifts and masks,
 * which made every scrolled line cost a quarter of a second on the
 * laptop. The edge bytes are read before the memmove and written after,
 * so a copy along one row works in either direction.
 */
static void copy_bits(u8 *dst, int db, const u8 *src, int sb, int n, u8 *tmp)
{
	int b0, b1;
	u8 lm, rm, ls, rs;

	if ((db & 7) != (sb & 7)) {
		bits_get(tmp, src, sb, n);
		bits_put(dst, db, tmp, n);
		return;
	}
	b0 = db >> 3;
	b1 = (db + n - 1) >> 3;
	src += (sb >> 3) - b0;		/* now src[i] goes to dst[i] */
	lm = 0xFF >> (db & 7);
	rm = (u8)(0xFF << (7 - ((db + n - 1) & 7)));
	if (b0 == b1) {
		lm &= rm;
		dst[b0] = (dst[b0] & ~lm) | (src[b0] & lm);
		return;
	}
	ls = src[b0];
	rs = src[b1];
	if (b1 - b0 > 1)
		memmove(dst + b0 + 1, src + b0 + 1, b1 - b0 - 1);
	dst[b0] = (dst[b0] & ~lm) | (ls & lm);
	dst[b1] = (dst[b1] & ~rm) | (rs & rm);
}

/* the bits m of a byte column, from s XORed with x */
static void edge_col(u8 *d, int dstep, const u8 *s, int sstep, int rows,
	u8 m, u8 x)
{
	do {
		*d ^= (*d ^ *s ^ x) & m;
		d += dstep;
		s += sstep;
	} while (--rows);
}

/*
 * pic_copy's usual case, a scroll: source and destination start at the
 * same bit of a byte, so each row is its two edge bytes and a run of
 * whole bytes. Worked out once for the block, not for each row and
 * plane: a terminal's scroll is over a thousand rows and planes.
 */
static void copy_rows(struct pic *dst, int dx, int dy, const struct pic *src,
	int sx, int sy, int n, int h, int up)
{
	int b0 = dx >> 3, b1 = (dx + n - 1) >> 3, mid = b1 - b0 - 1, r, pl;
	int so = (sx >> 3) - b0;	/* src byte = dst byte + so */
	int same = src == dst && sy == dy;
	int cols = src != dst || (!so && !same);	/* see below */
	u8 lm = 0xFF >> (dx & 7), rm = (u8)(0xFF << (7 - ((dx + n - 1) & 7)));

	if (b0 == b1) {
		lm &= rm;
		rm = 0;
		mid = 0;
	}
	if (lm == 0xFF) {
		/* a whole first byte joins the run */
		lm = 0;
		b0--;
		mid++;
	}
	if (rm == 0xFF) {
		rm = 0;
		mid++;
	}
	for (pl = 0; pl < 4; pl++) {
		u8 *d = dst->pl[pl] + (up ? dy + h - 1 : dy) * dst->bpr;
		const u8 *s = src->pl[pl] + (up ? sy + h - 1 : sy) * src->bpr + so;
		int dstep = up ? -dst->bpr : dst->bpr;
		int sstep = up ? -src->bpr : src->bpr;
		if (cols) {
			/* a scroll straight up or down, or out of another
			 * picture: no byte goes to another column, so each
			 * column of partial bytes and the run between them
			 * can go one after the other (row by row, all three
			 * in the loop, was 140 instructions a row) */
			if (lm)
				edge_col(d + b0, dstep, s + b0, sstep, h, lm, 0);
			if (rm)
				edge_col(d + b1, dstep, s + b1, sstep, h, rm, 0);
			if (mid > 0)
				copy_run(d + b0 + 1, dstep, s + b0 + 1, sstep,
					 mid, h);
			continue;
		}
		for (r = 0; r < h; r++, d += dstep, s += sstep) {
			u8 ls = lm ? s[b0] : 0, rs = rm ? s[b1] : 0;
			if (mid > 0)
				memmove(d + b0 + 1, s + b0 + 1, mid);
			if (lm)
				d[b0] = (d[b0] & ~lm) | (ls & lm);
			if (rm)
				d[b1] = (d[b1] & ~rm) | (rs & rm);
		}
	}
}

/* n bits of a row, from bit sb to bit db (both less than 8) of an empty one */
static void move_row(u8 *d, int db, const u8 *s, int sb, int n)
{
	int left = sb - db, k = (db + n + 7) >> 3;
	u8 *first = d, *last = d + k - 1;
	unsigned v;

	if (!left) {
		memcpy(d, s, k);
	} else {
		if (left < 0) {
			v = 0;
			left += 8;
		} else {
			v = *s++;
		}
		for (; k; k--) {
			v = v << 8 | *s++;
			*d++ = v >> (8 - left);
		}
	}
	*first &= 0xFF >> db;
	*last &= 0xFF << (7 - ((db + n - 1) & 7));
}

/*
 * Give the picture a new place and size on the screen (a window moved or
 * was resized). keep: keep the pixels, which stay where they were in the
 * window. A move by a multiple of 8 pixels just changes the numbers.
 */
int pic_rebase(struct pic *p, int sx, int sy, int w, int h, int keep)
{
	struct pic n;
	int oldw, r, pl;

	if (w < 1)
		w = 1;
	if (h < 1)
		h = 1;
	if (p->pl[0] && p->px0 == sx - floor8(sx) * 8 && h == p->h &&
	    floor8(sx + w - 1) - floor8(sx) + 1 == p->bpr) {
		p->bx = floor8(sx);
		p->y = sy;
		return 0;
	}
	if (pic_alloc(&n, sx, sy, w, h) < 0)
		return -1;
	if (p->pl[0] && keep) {
		oldw = p->bpr * 8 - p->px0;
		if (oldw > w)
			oldw = w;
		for (pl = 0; pl < 4; pl++)
			for (r = 0; r < h && r < p->h; r++)
				move_row(n.pl[pl] + r * n.bpr, n.px0,
					 p->pl[pl] + r * p->bpr, p->px0, oldw);
	}
	pic_free(p);
	*p = n;
	return 0;
}

int pic_get(struct pic *p, int x, int y)
{
	int pl, v = 0;

	if (x < 0 || y < 0 || x >= p->bpr * 8 || y >= p->h)
		return 0;
	for (pl = 0; pl < 4; pl++)
		if (p->pl[pl][y * p->bpr + (x >> 3)] & (0x80 >> (x & 7)))
			v |= 1 << pl;
	return v;
}

/* ---- the basic operation: some bits of one byte, all planes ---- */

static inline void put8(struct pic *p, int off, u8 m, int col, int mode)
{
	int pl;

	if (!m)
		return;
	if (mode != GR_MODE_XOR && mode != GR_MODE_OR && mode != GR_MODE_AND) {
		/* copy, the usual case, without a branch a plane */
		u8 nm = ~m;
		for (pl = 0; pl < 4; pl++) {
			u8 *b = p->pl[pl] + off;
			*b = (*b & nm) | (m & -((col >> pl) & 1));
		}
		return;
	}
	for (pl = 0; pl < 4; pl++) {
		u8 *b = p->pl[pl] + off;
		int on = (col >> pl) & 1;
		switch (mode) {
		case GR_MODE_XOR:
			if (on)
				*b ^= m;
			break;
		case GR_MODE_OR:
			if (on)
				*b |= m;
			break;
		case GR_MODE_AND:
			if (!on)
				*b &= ~m;
			break;
		}
	}
}

/* bits mf in colour fg and bits mb in colour bg, in one pass when it can */
static inline void put8fb(struct pic *p, int off, u8 mf, int fg, u8 mb,
	int bg, int mode)
{
	int pl;

	if (mode == GR_MODE_XOR || mode == GR_MODE_OR || mode == GR_MODE_AND) {
		put8(p, off, mf, fg, mode);
		put8(p, off, mb, bg, mode);
		return;
	}
	if (!(mf | mb))
		return;
	for (pl = 0; pl < 4; pl++) {
		u8 *b = p->pl[pl] + off;
		*b = (*b & ~(mf | mb)) | (mf & -((fg >> pl) & 1)) |
		     (mb & -((bg >> pl) & 1));
	}
}

/* set (on) or clear the bits m in a column of bytes */
static void fill_edge(u8 *d, int step, u8 m, int on, int rows)
{
	if (on)
		do {
			*d |= m;
			d += step;
		} while (--rows);
	else
		do {
			*d &= ~m;
			d += step;
		} while (--rows);
}

/*
 * Rows [y0,y1) of columns [x0,x1), already clipped, plane by plane: the
 * edge bytes through a mask, the bytes between them filled whole. A
 * menu is hundreds of these; through put8 and a memset call for each
 * row they were about 200 instructions a row (callgrind, 2026-12-19).
 */
static void fill_rect(struct pic *p, int x0, int y0, int x1, int y1,
	int col, int mode)
{
	int b0 = x0 >> 3, b1 = (x1 - 1) >> 3, n = b1 - b0 - 1, pl, r, i;
	u8 lm = 0xFF >> (x0 & 7), rm = (u8)(0xFF << (7 - ((x1 - 1) & 7)));

	if (b0 == b1)
		lm &= rm;
	for (pl = 0; pl < 4; pl++) {
		int on = (col >> pl) & 1, op;
		u8 *row = p->pl[pl] + y0 * p->bpr + b0;

		/* 1: set the bits, 2: clear them, 3: flip them */
		switch (mode) {
		case GR_MODE_XOR:
			op = on ? 3 : 0;
			break;
		case GR_MODE_OR:
			op = on ? 1 : 0;
			break;
		case GR_MODE_AND:
			op = on ? 0 : 2;
			break;
		default:
			op = on ? 1 : 2;
		}
		if (!op)
			continue;
		if (op != 3) {
			fill_edge(row, p->bpr, lm, op == 1, y1 - y0);
			if (b1 > b0)
				fill_edge(row + b1 - b0, p->bpr, rm, op == 1,
					  y1 - y0);
			if (n > 0)
				fill_run(row + 1, p->bpr, op == 1 ? 0xFF : 0, n,
					 y1 - y0);
			continue;
		}
		for (r = y0; r < y1; r++, row += p->bpr) {
			row[0] ^= lm;
			if (b1 > b0) {
				for (i = 1; i <= n; i++)
					row[i] ^= 0xFF;
				row[b1 - b0] ^= rm;
			}
		}
	}
}

/* clip a rectangle to clip rectangle c and the picture */
static int cut(struct pic *p, const struct rect *c, int *x0, int *y0, int *x1,
	int *y1)
{
	if (*x0 < c->x0) *x0 = c->x0;
	if (*y0 < c->y0) *y0 = c->y0;
	if (*x1 > c->x1) *x1 = c->x1;
	if (*y1 > c->y1) *y1 = c->y1;
	if (*x0 < 0) *x0 = 0;
	if (*y0 < 0) *y0 = 0;
	if (*x1 > p->bpr * 8) *x1 = p->bpr * 8;
	if (*y1 > p->h) *y1 = p->h;
	return *x0 < *x1 && *y0 < *y1;
}

void pic_fill(struct pic *p, const struct rect *clip, int nclip, int x, int y,
	int w, int h, int col, int mode)
{
	int i;

	for (i = 0; i < nclip; i++) {
		int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
		if (!cut(p, &clip[i], &x0, &y0, &x1, &y1))
			continue;
		fill_rect(p, x0, y0, x1, y1, col, mode);
	}
}

void pic_hline(struct pic *p, const struct rect *clip, int nclip, int x0,
	int x1, int y, int col, int mode)
{
	if (x1 < x0) {
		int t = x0;
		x0 = x1;
		x1 = t;
	}
	pic_fill(p, clip, nclip, x0, y, x1 - x0 + 1, 1, col, mode);
}

void pic_point(struct pic *p, const struct rect *clip, int nclip, int x, int y,
	int col, int mode)
{
	int i;

	if (x < 0 || y < 0 || x >= p->bpr * 8 || y >= p->h)
		return;
	for (i = 0; i < nclip; i++)
		if (x >= clip[i].x0 && x < clip[i].x1 && y >= clip[i].y0 &&
		    y < clip[i].y1) {
			put8(p, y * p->bpr + (x >> 3), 0x80 >> (x & 7), col, mode);
			return;
		}
}

void pic_line(struct pic *p, const struct rect *clip, int nclip, int x1,
	int y1, int x2, int y2, int col, int mode)
{
	int dx, dy, sx, sy, err;

	if (y1 == y2) {
		pic_hline(p, clip, nclip, x1, x2, y1, col, mode);
		return;
	}
	if (x1 == x2) {
		if (y2 < y1) {
			int t = y1;
			y1 = y2;
			y2 = t;
		}
		pic_fill(p, clip, nclip, x1, y1, 1, y2 - y1 + 1, col, mode);
		return;
	}
	dx = abs(x2 - x1);
	dy = -abs(y2 - y1);
	sx = x1 < x2 ? 1 : -1;
	sy = y1 < y2 ? 1 : -1;
	err = dx + dy;
	for (;;) {
		int e2;
		pic_point(p, clip, nclip, x1, y1, col, mode);
		if (x1 == x2 && y1 == y2)
			break;
		e2 = 2 * err;
		if (e2 >= dy) {
			err += dy;
			x1 += sx;
		}
		if (e2 <= dx) {
			err += dx;
			y1 += sy;
		}
	}
}

/*
 * Up to 16 pixels of one row from a 16-bit pattern (leftmost pixel in bit
 * 15), clipped to columns [cx0, cx1): set bits in fg, clear bits in bg if
 * usebg. valid: how many of the 16 pixels belong to the shape.
 */
static void put16(struct pic *p, int x, int y, unsigned bits, int valid,
	int cx0, int cx1, int fg, int bg, int usebg, int mode)
{
	int left = cx0 - x, right = cx1 - x, i, off;
	unsigned m, f, b;
	uint32_t vf, vb;

	if (left < 0)
		left = 0;
	if (right > valid)
		right = valid;
	if (left >= right)
		return;
	m = (0xFFFFu >> left) & (0xFFFFu << (16 - right)) & 0xFFFF;
	f = bits & m;
	b = usebg ? (~bits & m) : 0;
	vf = (uint32_t)f << (16 - (x & 7));
	vb = (uint32_t)b << (16 - (x & 7));
	off = y * p->bpr + (x >> 3);
	for (i = 0; i < 3; i++) {
		int sh = 24 - 8 * i;
		if ((x >> 3) + i >= p->bpr)
			break;
		put8fb(p, off + i, (u8)(vf >> sh), fg, (u8)(vb >> sh), bg,
		       mode);
	}
}

/* set (on) or clear the text's bits, the rest of the pixels stay */
static void ink_cols(u8 *d, int dstep, const u8 *s, int sstep, int n,
	int rows, u8 m, int on)
{
	while (n > 0) {
		u8 *q = d;
		const u8 *p = s;
		int r = rows, k = 1;

		if (n >= 4) {
			k = 4;
			if (on)
				do {
					*(uint32_u *)q |= *(const uint32_u *)p;
					q += dstep;
					p += sstep;
				} while (--r);
			else
				do {
					*(uint32_u *)q &= ~*(const uint32_u *)p;
					q += dstep;
					p += sstep;
				} while (--r);
		} else if (on)
			do {
				*q |= *p & m;
				q += dstep;
				p += sstep;
			} while (--r);
		else
			do {
				*q &= ~(*p & m);
				q += dstep;
				p += sstep;
			} while (--r);
		d += k;
		s += k;
		n -= k;
	}
}

/*
 * The Terminal's font, 6 pixels wide, goes together four characters at a
 * time: they are 24 bits, three whole bytes, so each of the four always
 * starts at the same bits of a 32-bit word, and a word of the row is four
 * words from tables ORed together (about 20 instructions a character,
 * against 150 for shifting each glyph's rows into place). A group starts
 * at an even pixel or an odd one: tables for each, whose glyphs are made
 * when first used, so only the pages of characters that appear are ever
 * touched. The rows go G6_STEP bytes apart, a number the compiler knows.
 */
#define G6_W	6
#define G6_H	13
#define G6_STEP	96			/* room for 120 characters */

static uint32_t g6[2][4][256][G6_H];	/* rows, as the bytes in memory */
static const uint32_t *g6_tab[2][4][256];	/* 0: not made yet */
static const uint32_t g6_none[G6_H];

static const uint32_t *g6_make(const struct sxfont *f, int odd, int slot,
	int ch)
{
	uint32_t *t = g6[odd][slot][ch];
	const unsigned short *gb = f->bits + sx_glyph(f, ch) * G6_H;
	int r;

	for (r = 0; r < G6_H; r++) {
		uint32_t v = (uint32_t)(gb[r] & 0xFC00) << 16 >>
			     (odd + slot * G6_W);
		u8 *b = (u8 *)&t[r];
		b[0] = v >> 24;
		b[1] = v >> 16;
		b[2] = v >> 8;
		b[3] = v;
	}
	return g6_tab[odd][slot][ch] = t;
}

/* for each row of a glyph */
#define G6_ROWS(ROW) do { ROW(0); ROW(1); ROW(2); ROW(3); ROW(4); ROW(5); \
		ROW(6); ROW(7); ROW(8); ROW(9); ROW(10); ROW(11); ROW(12); \
	} while (0)

/*
 * The rows of n characters into b (what was in it doesn't matter; it has
 * 2 bytes free before it and 4 after the text), the first at bit `bit`
 * (0-7).
 */
static void g6_text(u8 *b, int bit, const char *str, int n,
	const struct sxfont *f)
{
	int odd = bit & 1, slot = (8 - (bit & 6)) >> 1 & 3, i;
	const u8 *s = (const u8 *)str;
	const uint32_t *(*tab)[256] = g6_tab[odd];
	const uint32_t *t[4] = { g6_none, g6_none, g6_none, g6_none };

	/* the group the first character is in may start before it */
	b += (bit - odd - slot * G6_W) >> 3;
	if (odd)
		for (i = 0; i < G6_H; i++)
			b[i * G6_STEP] = 0;
	for (; n > 0; b += 3, slot = 0) {
		const uint32_t *t0, *t1, *t2, *t3;

		if (slot || n < 4) {		/* the first and the last */
			t[0] = t[1] = t[2] = t[3] = g6_none;
			for (; slot < 4 && n > 0; slot++, n--, s++)
				if (!(t[slot] = tab[slot][*s]))
					t[slot] = g6_make(f, odd, slot, *s);
			t0 = t[0];
			t1 = t[1];
			t2 = t[2];
			t3 = t[3];
		} else {
			if (!(t0 = tab[0][s[0]]))
				t0 = g6_make(f, odd, 0, s[0]);
			if (!(t1 = tab[1][s[1]]))
				t1 = g6_make(f, odd, 1, s[1]);
			if (!(t2 = tab[2][s[2]]))
				t2 = g6_make(f, odd, 2, s[2]);
			if (!(t3 = tab[3][s[3]]))
				t3 = g6_make(f, odd, 3, s[3]);
			s += 4;
			n -= 4;
		}
		/* 24 bits from an odd one on reach into a fourth byte, the
		 * next group's first */
#define EVEN(r)	*(uint32_u *)(b + (r) * G6_STEP) = \
			t0[r] | t1[r] | t2[r] | t3[r]
#define ODD(r)	*(uint32_u *)(b + (r) * G6_STEP) = b[(r) * G6_STEP] | \
			t0[r] | t1[r] | t2[r] | t3[r]
		if (odd)
			G6_ROWS(ODD);
		else
			G6_ROWS(EVEN);
#undef EVEN
#undef ODD
	}
}

/*
 * copy_cols into three planes at once, `off` bytes apart: grey text on
 * black, or black on grey, is the same in planes 0-2, and reading the rows
 * and counting them once for all three is less than half of the work.
 */
static void copy_cols3(u8 *d, size_t off, int dstep, const u8 *s, int sstep,
	int n, int rows, uint32_t x)
{
#define COLUMN(type) do { \
		u8 *q = d; \
		const u8 *p = s; \
		int r = rows; \
		do { \
			type v = *(const type *)p ^ x; \
			*(type *)q = v; \
			*(type *)(q + off) = v; \
			*(type *)(q + 2 * off) = v; \
			q += dstep; \
			p += sstep; \
		} while (--r); \
		d += sizeof(type); \
		s += sizeof(type); \
		n -= sizeof(type); \
	} while (0)

	if (n > 0 && ((uintptr_t)d & 1))
		COLUMN(u8);
	/* the Terminal's rows (g6_text), all of them: no counting */
	if (sstep == G6_STEP && rows == G6_H)
		for (; n >= 4; d += 4, s += 4, n -= 4) {
			u8 *q = d;
#define ROW(r)	do { \
				uint32_t v = *(const uint32_u *) \
					(s + (r) * G6_STEP) ^ x; \
				*(uint32_u *)q = v; \
				*(uint32_u *)(q + off) = v; \
				*(uint32_u *)(q + 2 * off) = v; \
				q += dstep; \
			} while (0)
			G6_ROWS(ROW);
#undef ROW
		}
	while (n >= 4)
		COLUMN(uint32_u);
	if (n >= 2)
		COLUMN(uint16_u);
	if (n > 0)
		COLUMN(u8);
#undef COLUMN
}

/*
 * One plane of a string's rows (s) into the picture (d): byte column e0
 * through mask lm, the whole bytes [b0, b1), and column e1 through rm
 * (a mask of 0xFF: the column is one of the whole ones). The plane shows
 * the text (its bits set where the text is), the text inverted, or, when
 * on and bon are the same, just one value.
 *
 * Column by column: most of a terminal's text is runs of a few
 * characters, and row by row with the edges in the row's loop was three
 * quarters of drawing them (callgrind with the train, 2026-12-21).
 *
 * three: not 0, and planes at d, d + three and d + 2 * three all show the
 * same.
 */
static void text_plane(u8 *d, size_t three, int dstep, const u8 *s, int sstep, int rows,
	int e0, u8 lm, int b0, int b1, int e1, u8 rm, int on, int bon,
	int usebg)
{
	int n = b1 - b0, r;
	uint32_t x = bon ? 0xFFFFFFFFu : 0;
	static const u8 none[4];

	if (three && usebg && on != bon && b1 > b0) {
		copy_cols3(d + b0, three, dstep, s + b0, sstep, n, rows, x);
		b1 = b0;	/* only the edges are left */
		n = 0;
	}
	if (three) {
		for (r = 0; r < 3; r++)
			text_plane(d + r * three, 0, dstep, s, sstep, rows, e0,
				lm, b0, b1, e1, rm, on, bon, usebg);
		return;
	}
	if (!usebg) {
		if (lm != 0xFF)
			ink_cols(d + e0, dstep, s + e0, sstep, 1, rows, lm, on);
		if (rm != 0xFF && e1 != e0)
			ink_cols(d + e1, dstep, s + e1, sstep, 1, rows, rm, on);
		ink_cols(d + b0, dstep, s + b0, sstep, n, rows, 0xFF, on);
		return;
	}
	if (on == bon) {	/* one value: no text to read */
		if (lm != 0xFF)
			edge_col(d + e0, dstep, none, 0, rows, lm, x);
		if (rm != 0xFF && e1 != e0)
			edge_col(d + e1, dstep, none, 0, rows, rm, x);
		if (n > 0)
			fill_run(d + b0, dstep, x, n, rows);
		return;
	}
	if (lm != 0xFF)
		edge_col(d + e0, dstep, s + e0, sstep, rows, lm, x);
	if (rm != 0xFF && e1 != e0)
		edge_col(d + e1, dstep, s + e1, sstep, rows, rm, x);
	copy_cols(d + b0, dstep, s + b0, sstep, n, rows, x);
}

/*
 * The byte columns 0 to n (n + 1 of them) of a plane are turned round where
 * the rows' bits are set, the first through mask lm, the last through rm. The
 * Office programs' smooth letters get their greys this way, all in one plane.
 */
static void xor_rows(u8 *d, int dstep, const u8 *s, int sstep, int rows, int n,
	u8 lm, u8 rm)
{
	do {
		int k = n - 1;

		d[0] ^= s[0] & lm;
		if (n) {
			u8 *q = d + 1;
			const u8 *t = s + 1;

			for (; k >= 4; k -= 4, q += 4, t += 4) {
				uint32_t v = *(const uint32_u *)t;

				if (v)
					*(uint32_u *)q ^= v;
			}
			while (k-- > 0)
				*q++ ^= *t++;
			*q ^= *t & rm;
		}
		d += dstep;
		s += sstep;
	} while (--rows);
}

/*
 * Rows of bits, w pixels wide, that start at the same bit of a byte as x
 * (nb bytes from one row to the next), into the four planes.
 */
static void put_rows(struct pic *p, const struct rect *clip, int nclip,
	int x, int y, int w, int h, const u8 *buf, int nb, int fg, int bg,
	int usebg, int mode)
{
	int k, r, pl, three;

	for (k = 0; k < nclip; k++) {
		int x0 = x, y0 = y, x1 = x + w, y1 = y + h, b, b0, b1;
		u8 lm, rm;
		if (!cut(p, &clip[k], &x0, &y0, &x1, &y1))
			continue;
		b0 = x0 >> 3;
		b1 = (x1 - 1) >> 3;
		lm = 0xFF >> (x0 & 7);
		rm = (u8)(0xFF << (7 - ((x1 - 1) & 7)));
		if (b0 == b1)
			lm = rm = lm & rm;
		if (mode == GR_MODE_XOR && !usebg) {
			for (pl = 0; pl < 4; pl++)
				if (fg >> pl & 1)
					xor_rows(p->pl[pl] + y0 * p->bpr + b0, p->bpr,
						 buf + (y0 - y) * nb - (x >> 3) + b0,
						 nb, y1 - y0, b1 - b0, lm, rm);
			continue;
		}
		if (mode != GR_MODE_COPY) {
			/* XOR on a ground, OR, AND: rare, the plain way */
			for (r = y0; r < y1; r++) {
				const u8 *row = buf + (r - y) * nb - (x >> 3);
				for (b = b0; b <= b1; b++) {
					u8 m = b == b0 ? lm : b == b1 ? rm : 0xFF;
					put8fb(p, r * p->bpr + b, m & row[b], fg,
					       usebg ? m & ~row[b] : 0, bg, mode);
				}
			}
			continue;
		}
		/* the bytes the text covers whole: [b0, b1) */
		if (b0 == b1 && lm == 0xFF)
			b1++;
		else {
			if (b0 != b1 && rm == 0xFF)
				b1++;
			if (lm != 0xFF)
				b0++;
		}
		/* colours 0, 7, 8 and 15 are the same in planes 0-2 */
		three = ((fg & 7) == 0 || (fg & 7) == 7) &&
			((bg & 7) == 0 || (bg & 7) == 7);
		for (pl = 0; pl < 4; pl += pl == 0 && three ? 3 : 1)
			text_plane(p->pl[pl] + y0 * p->bpr,
				pl == 0 && three ? p->pl[1] - p->pl[0] : 0, p->bpr,
				buf + (y0 - y) * nb - (x >> 3), nb, y1 - y0,
				x0 >> 3, lm, b0, b1, (x1 - 1) >> 3, rm,
				(fg >> pl) & 1, (bg >> pl) & 1, usebg);
	}
}

/*
 * Text, the fast way: each row of the whole string is first put together
 * as bits (glyphs side by side, in the picture's byte alignment), then
 * written to the four planes (text_plane). Drawing glyph by glyph
 * cost about 4000 instructions a character, most of a terminal's time.
 */
static int text_rows(struct pic *p, const struct rect *clip, int nclip,
	int x, int y, const char *s, int n, const struct sxfont *f, int fg,
	int bg, int usebg, int mode)
{
	int i, r, w, nb, h = f->height;
	int six = !f->width && f->maxwidth == G6_W && h == G6_H;
	u8 stackbuf[2048], *mem, *buf;

	w = sx_textwidth(f, s, n);
	if (w <= 0)
		return 1;
	/* 4 bytes before (g6_text uses 2) and 3 or 4 after */
	nb = (((x & 7) + w + 7) / 8 + 4 + 3) & ~3;
	six = six && nb <= G6_STEP;
	if (six)
		nb = G6_STEP;
	if ((size_t)nb * h + 4 <= sizeof(stackbuf))
		mem = stackbuf;
	else if (!(mem = malloc((size_t)nb * h + 4)))
		return 0;
	buf = mem + 4;
	if (six) {
		g6_text(buf, x & 7, s, n, f);
	} else {
		fill8(mem, 0, nb * h + 4);
		int pos = x & 7;
		for (i = 0; i < n; i++) {
			int ch = (unsigned char)s[i];
			int cw = sx_charwidth(f, ch);
			const unsigned short *gb = f->bits + sx_glyph(f, ch) * f->height;
			unsigned vm = cw >= 16 ? 0xFFFF : (0xFFFFu << (16 - cw)) & 0xFFFF;
			u8 *b = buf + (pos >> 3);
			int sh = 16 - (pos & 7);
			if (cw <= sh) {
				/* the usual case: the glyph's row lands in two
				 * bytes, so no 32-bit shift and one byte less */
				int rs = pos & 7;
				r = h;
				do {
					unsigned v = (*gb++ & vm) >> rs;
					b[0] |= v >> 8;
					b[1] |= v;
					b += nb;
				} while (--r);
			} else
				for (r = 0; r < f->height; r++, b += nb) {
					uint32_t v = (uint32_t)(*gb++ & vm) << sh;
					b[0] |= v >> 24;
					b[1] |= v >> 16;
					b[2] |= v >> 8;
				}
			pos += cw;
		}
	}
	put_rows(p, clip, nclip, x, y, w, h, buf, nb, fg, bg, usebg, mode);
	if (mem != stackbuf)
		free(mem);
	return 1;
}

void pic_text(struct pic *p, const struct rect *clip, int nclip, int x, int y,
	const char *s, int n, int font, int fg, int bg, int usebg, int mode)
{
	const struct sxfont *f = sx_font(font);
	int i, k, r;

	if (n > 0 && text_rows(p, clip, nclip, x, y, s, n, f, fg, bg, usebg,
			       mode))
		return;

	for (k = 0; k < nclip; k++) {
		int cx0 = clip[k].x0, cx1 = clip[k].x1;
		int cy0 = clip[k].y0, cy1 = clip[k].y1, xx = x;
		if (cx0 < 0) cx0 = 0;
		if (cy0 < 0) cy0 = 0;
		if (cx1 > p->bpr * 8) cx1 = p->bpr * 8;
		if (cy1 > p->h) cy1 = p->h;
		if (y >= cy1 || y + f->height <= cy0)
			continue;
		for (i = 0; i < n; i++) {
			int ch = (unsigned char)s[i];
			int g = sx_glyph(f, ch), cw = sx_charwidth(f, ch);
			const unsigned short *gb = f->bits + g * f->height;
			if (xx >= cx1)
				break;
			if (xx + cw > cx0)
				for (r = 0; r < f->height; r++) {
					if (y + r < cy0 || y + r >= cy1)
						continue;
					put16(p, xx, y + r, gb[r], cw, cx0, cx1,
					      fg, bg, usebg, mode);
				}
			xx += cw;
		}
	}
}

void pic_bitmap(struct pic *p, const struct rect *clip, int nclip, int x,
	int y, int w, int h, const GR_BITMAP *bits, int fg, int bg, int usebg,
	int mode)
{
	int words = (w + 15) / 16, k, r, c;
	int nb = (words * 2 + 2 + 3) & ~3, sh = x & 7, last, rows;
	u8 buf[2048];

	/* The usual way: the rows are moved to the picture's bytes first, as
	 * for text. The Word Processor draws its lines with this. */
	if (w > 0 && nb <= (int)sizeof(buf) / 8) {
		last = 0xFFFF << (words * 16 - w) & 0xFFFF;
		for (; h > 0; h -= rows, y += rows) {
			u8 *b = buf;

			rows = (int)sizeof(buf) / nb < h ? (int)sizeof(buf) / nb : h;
			for (r = 0; r < rows; r++, b += nb) {
				uint32_t v = 0;
				uint16_u *q = (uint16_u *)b;

				for (c = words; --c; ) {
					v = v << 16 | *bits++;
					*q++ = __builtin_bswap16(v >> sh);
				}
				v = v << 16 | (*bits++ & last);
				*q++ = __builtin_bswap16(v >> sh);
				*q = __builtin_bswap16(v << 16 >> sh);
			}
			put_rows(p, clip, nclip, x, y, w, rows, buf, nb, fg,
				 bg, usebg, mode);
		}
		return;
	}
	for (k = 0; k < nclip; k++) {
		int cx0 = clip[k].x0, cx1 = clip[k].x1;
		int cy0 = clip[k].y0, cy1 = clip[k].y1;
		if (cx0 < 0) cx0 = 0;
		if (cy0 < 0) cy0 = 0;
		if (cx1 > p->bpr * 8) cx1 = p->bpr * 8;
		if (cy1 > p->h) cy1 = p->h;
		for (r = 0; r < h; r++) {
			if (y + r < cy0 || y + r >= cy1)
				continue;
			for (c = 0; c < words; c++) {
				int valid = w - c * 16;
				if (valid > 16)
					valid = 16;
				put16(p, x + c * 16, y + r, bits[r * words + c],
				      valid, cx0, cx1, fg, bg, usebg, mode);
			}
		}
	}
}

/* a colour number's four bits, one in each byte: plane 0's in the lowest */
#define A1(c)	(((c) & 1u) | ((c) & 2u) << 7 | ((c) & 4u) << 14 | ((c) & 8u) << 21)
static const unsigned area_bits[16] = {
	A1(0), A1(1), A1(2), A1(3), A1(4), A1(5), A1(6), A1(7),
	A1(8), A1(9), A1(10), A1(11), A1(12), A1(13), A1(14), A1(15),
};
#undef A1

/* pixels lo to hi of one row, all in byte b of the planes */
static void area_edge(struct pic *p, int at, int lo, int hi, const u8 *src)
{
	unsigned v = 0;
	u8 m = 0;
	int i;

	for (i = lo; i < hi; i++) {
		v |= area_bits[src[i] & 15] << (~i & 7);
		m |= 0x80 >> (i & 7);
	}
	for (i = 0; i < 4; i++, v >>= 8)
		p->pl[i][at] = (p->pl[i][at] & ~m) | (u8)v;
}

/*
 * A picture: w x h colour numbers (0-15), one byte each, row by row.
 * Eight pixels at a time become one byte in each plane: v holds the four
 * bytes, and moves up one bit for each pixel. The Image Viewer sends its
 * whole view this way, so every instruction here counts 150,000 times.
 */
void pic_area(struct pic *p, const struct rect *clip, int nclip, int x,
	int y, int w, int h, const unsigned char *pix)
{
	int k, r, i;

	for (k = 0; k < nclip; k++) {
		int cx0 = clip[k].x0, cx1 = clip[k].x1;
		int cy0 = clip[k].y0, cy1 = clip[k].y1;
		int b0, b1;
		if (cx0 < x) cx0 = x;
		if (cy0 < y) cy0 = y;
		if (cx1 > x + w) cx1 = x + w;
		if (cy1 > y + h) cy1 = y + h;
		if (cx0 < 0) cx0 = 0;
		if (cy0 < 0) cy0 = 0;
		if (cx1 > p->bpr * 8) cx1 = p->bpr * 8;
		if (cy1 > p->h) cy1 = p->h;
		if (cx0 >= cx1 || cy0 >= cy1)
			continue;
		b0 = (cx0 + 7) >> 3;		/* the whole bytes: b0 to b1 */
		b1 = cx1 >> 3;
		for (r = cy0; r < cy1; r++) {
			const u8 *src = pix + (long)(r - y) * w - x, *s;
			int off = r * p->bpr;
			u8 *o0, *o1, *o2, *o3;

			if (b0 > b1) {		/* all in one byte */
				area_edge(p, off + b1, cx0, cx1, src);
				continue;
			}
			if (cx0 < b0 * 8)
				area_edge(p, off + b0 - 1, cx0, b0 * 8, src);
			if (cx1 > b1 * 8)
				area_edge(p, off + b1, b1 * 8, cx1, src);
			o0 = p->pl[0] + off + b0;
			o1 = p->pl[1] + off + b0;
			o2 = p->pl[2] + off + b0;
			o3 = p->pl[3] + off + b0;
			s = src + b0 * 8;
			for (i = b1 - b0; i > 0; i--, s += 8) {
				unsigned v = area_bits[s[0] & 15];
				v = v * 2 + area_bits[s[1] & 15];
				v = v * 2 + area_bits[s[2] & 15];
				v = v * 2 + area_bits[s[3] & 15];
				v = v * 2 + area_bits[s[4] & 15];
				v = v * 2 + area_bits[s[5] & 15];
				v = v * 2 + area_bits[s[6] & 15];
				v = v * 2 + area_bits[s[7] & 15];
				*o0++ = v;
				*o1++ = v >> 8;
				*o2++ = v >> 16;
				*o3++ = v >> 24;
			}
		}
	}
}

void pic_ellipse(struct pic *p, const struct rect *clip, int nclip, int cx,
	int cy, int rx, int ry, int col, int mode, int fill)
{
	long a2 = (long)rx * rx, b2 = (long)ry * ry;
	long x = 0, y = ry, px = 0, py = 2 * a2 * y, d;
	int lasty = -1;

	if (rx < 0 || ry < 0)
		return;
	if (rx == 0 || ry == 0) {
		pic_line(p, clip, nclip, cx - rx, cy - ry, cx + rx, cy + ry, col, mode);
		return;
	}
	/* midpoint ellipse; in XOR mode each pixel must be set once, so the
	 * filled version draws each row once */
#define PLOT4() do { \
		if (fill) { \
			if (y != lasty) { \
				pic_hline(p, clip, nclip, cx - x, cx + x, cy - y, col, mode); \
				if (y) pic_hline(p, clip, nclip, cx - x, cx + x, cy + y, col, mode); \
				lasty = y; \
			} \
		} else { \
			pic_point(p, clip, nclip, cx + x, cy + y, col, mode); \
			if (x) pic_point(p, clip, nclip, cx - x, cy + y, col, mode); \
			if (y) pic_point(p, clip, nclip, cx + x, cy - y, col, mode); \
			if (x && y) pic_point(p, clip, nclip, cx - x, cy - y, col, mode); \
		} \
	} while (0)

	d = b2 - a2 * ry + a2 / 4;
	while (px < py) {
		long nx = x + 1, ny = y;
		px += 2 * b2;
		if (d < 0) {
			d += b2 + px;
		} else {
			ny--;
			py -= 2 * a2;
			d += b2 + px - py;
		}
		/* for fills, a row is final once y is about to change */
		if (!fill || ny != y)
			PLOT4();
		x = nx;
		y = ny;
	}
	d = b2 * (2 * x + 1) * (2 * x + 1) / 4 + a2 * (y - 1) * (y - 1) - a2 * b2;
	while (y >= 0) {
		PLOT4();
		y--;
		py -= 2 * a2;
		if (d > 0) {
			d += a2 - py;
		} else {
			x++;
			px += 2 * b2;
			d += a2 - py + px;
		}
	}
#undef PLOT4
}

static int cmpint(const void *a, const void *b)
{
	return *(const int *)a - *(const int *)b;
}

void pic_poly(struct pic *p, const struct rect *clip, int nclip,
	const int32_t *pts, int n, int col, int mode, int fill)
{
	int i, y, ymin, ymax, *xs;

	if (n < 2)
		return;
	if (!fill) {
		for (i = 0; i + 1 < n; i++)
			pic_line(p, clip, nclip, pts[2 * i], pts[2 * i + 1],
				 pts[2 * i + 2], pts[2 * i + 3], col, mode);
		return;
	}
	ymin = ymax = pts[1];
	for (i = 1; i < n; i++) {
		if (pts[2 * i + 1] < ymin) ymin = pts[2 * i + 1];
		if (pts[2 * i + 1] > ymax) ymax = pts[2 * i + 1];
	}
	xs = malloc(n * sizeof(int));
	if (!xs)
		return;
	/* even-odd scan lines through pixel centres */
	for (y = ymin; y <= ymax; y++) {
		int k = 0;
		for (i = 0; i < n; i++) {
			int j = (i + 1) % n;
			int x1 = pts[2 * i], y1 = pts[2 * i + 1];
			int x2 = pts[2 * j], y2 = pts[2 * j + 1];
			if (y1 == y2)
				continue;
			if ((y >= y1 && y < y2) || (y >= y2 && y < y1))
				xs[k++] = x1 + (int)((long)(y - y1) * (x2 - x1) / (y2 - y1));
		}
		qsort(xs, k, sizeof(int), cmpint);
		for (i = 0; i + 1 < k; i += 2)
			pic_hline(p, clip, nclip, xs[i], xs[i + 1], y, col, mode);
	}
	free(xs);
}

/*
 * Copy a w x h block from src (at sx, sy) to dst (at dx, dy), clipped
 * to dst's clip list. src and dst may be the same picture and overlap.
 */
void pic_copy(struct pic *dst, const struct rect *clip, int nclip, int dx,
	int dy, struct pic *src, int sx, int sy, int w, int h)
{
	int k, r, pl;
	u8 *tmp;

	/* keep the source inside its picture */
	if (sx < 0) { dx -= sx; w += sx; sx = 0; }
	if (sy < 0) { dy -= sy; h += sy; sy = 0; }
	if (sx + w > src->bpr * 8) w = src->bpr * 8 - sx;
	if (sy + h > src->h) h = src->h - sy;
	if (w <= 0 || h <= 0)
		return;
	if (src == dst && nclip > 1) {
		/* a later piece must not read what an earlier one wrote. The
		 * copy in t starts at the same bit of a byte as the source,
		 * so both copies are byte moves for a scroll (bits_put a
		 * byte at a time was most of an editor's scroll) */
		struct pic t;
		int o = sx & 7;
		struct rect all = { 0, 0, w + o, h };
		if (pic_alloc(&t, 0, 0, w + o, h) < 0)
			return;
		pic_copy(&t, &all, 1, o, 0, src, sx, sy, w, h);
		pic_copy(dst, clip, nclip, dx, dy, &t, o, 0, w, h);
		pic_free(&t);
		return;
	}
	tmp = malloc((w + 7) / 8 + 4);
	if (!tmp)
		return;
	for (k = 0; k < nclip; k++) {
		int x0 = dx, y0 = dy, x1 = dx + w, y1 = dy + h, n, up;
		if (!cut(dst, &clip[k], &x0, &y0, &x1, &y1))
			continue;
		n = x1 - x0;
		/* copying down within one picture: start at the bottom */
		up = src == dst && y0 > sy + (y0 - dy);
		if (((sx + (x0 - dx)) & 7) == (x0 & 7)) {
			copy_rows(dst, x0, y0, src, sx + (x0 - dx),
				  sy + (y0 - dy), n, y1 - y0, up);
			continue;
		}
		for (r = 0; r < y1 - y0; r++) {
			int rr = up ? y1 - y0 - 1 - r : r;
			int srow = sy + (y0 - dy) + rr, scol = sx + (x0 - dx);
			for (pl = 0; pl < 4; pl++)
				copy_bits(dst->pl[pl] + (y0 + rr) * dst->bpr, x0,
					  src->pl[pl] + srow * src->bpr, scol, n,
					  tmp);
		}
	}
	free(tmp);
}
