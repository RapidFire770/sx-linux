/*
 * png.c - reads a PNG picture a row at a time. A picture as large as a big
 * screen is 6 MB of pixels, which a computer with 16 MB doesn't have to spare;
 * this needs two rows of them and 32 KB. Those that are stored interlaced (few
 * are) are left to stb_image.h.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "office.h"

struct png {
	const uchar *at, *end;		/* the next chunk */
	struct zin *z;
	int w, h, y;
	int depth, type;
	int step, bytes;		/* of a pixel, at least 1; of a row */
	int bpp;			/* what comes out */
	uchar *row, *above;		/* a byte for the filter, then the pixels */
	uchar *out;
	uchar pal[256][4];
	int key[3];			/* a colour that is see-through, or -1 */
};

static u32 be32(const uchar *p)
{
	return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static int more(const uchar **p, const uchar **end, void *of)
{
	struct png *g = of;
	u32 n;

	if (g->end - g->at < 12)
		return 0;
	n = be32(g->at);
	if (memcmp(g->at + 4, "IDAT", 4) || n > (u32)(g->end - g->at) - 12)
		return 0;
	*p = g->at + 8;
	*end = *p + n;
	g->at += n + 12;
	return 1;
}

struct png *png_open(const uchar *d, size_t n, int *w, int *h, int *bpp)
{
	static const uchar parts[7] = { 1, 0, 3, 1, 2, 0, 4 };
	struct png *g;
	int i, clear = 0;

	if (n < 57 || memcmp(d, "\211PNG\r\n\032\n", 8) || memcmp(d + 12, "IHDR", 4) ||
	    be32(d + 8) != 13 || d[26] || d[27] || d[28])
		return NULL;
	g = xalloc(sizeof(*g));
	g->w = be32(d + 16);
	g->h = be32(d + 20);
	g->depth = d[24];
	g->type = d[25];
	g->key[0] = -1;
	g->at = d + 33;
	g->end = d + n;
	if (g->w < 1 || g->h < 1 || g->w > 32768 || g->h > 32768 || g->type > 6 ||
	    !parts[g->type] || (g->depth != 1 && g->depth != 2 && g->depth != 4 &&
				g->depth != 8 && g->depth != 16) ||
	    (g->depth < 8 && g->type != 0 && g->type != 3) || (g->depth > 8 && g->type == 3)) {
		free(g);
		return NULL;
	}
	for (i = 0; i < 256; i++)
		g->pal[i][3] = 255;
	while (g->end - g->at >= 12) {		/* what comes before the pixels */
		u32 len = be32(g->at), k;
		const uchar *p = g->at + 8;

		if (len > (u32)(g->end - g->at) - 12 || !memcmp(g->at + 4, "IDAT", 4))
			break;
		if (!memcmp(g->at + 4, "PLTE", 4)) {
			for (k = 0; k < 256 && k * 3 + 2 < len; k++)
				memcpy(g->pal[k], p + k * 3, 3);
		} else if (!memcmp(g->at + 4, "tRNS", 4)) {
			if (g->type == 3)
				for (k = 0; k < 256 && k < len; k++) {
					g->pal[k][3] = p[k];
					clear |= p[k] != 255;
				}
			else if (g->type == 0 && len >= 2)
				g->key[0] = p[0] << 8 | p[1];
			else if (g->type == 2 && len >= 6)
				for (k = 0; k < 3; k++)
					g->key[k] = p[k * 2] << 8 | p[k * 2 + 1];
		}
		g->at += len + 12;
	}
	i = g->type == 3 ? 3 : parts[g->type];
	g->bpp = i + (clear || g->key[0] >= 0);
	i = parts[g->type] * g->depth;
	g->step = i < 8 ? 1 : i / 8;
	g->bytes = (g->w * i + 7) / 8;
	/* 4 more on each side: they are read and written in fours */
	g->row = xalloc(g->bytes + 16);
	g->above = xalloc(g->bytes + 16);
	g->out = g->type == 3 || g->depth != 8 || g->key[0] >= 0 ?
		xalloc(g->w * g->bpp + 8) : NULL;
	g->z = zin_pieces(more, g);
	*w = g->w;
	*h = g->h;
	*bpp = g->bpp;
	return g;
}

void png_close(struct png *g)
{
	if (!g)
		return;
	zin_close(g->z);
	free(g->row);
	free(g->above);
	free(g->out);
	free(g);
}

/* four sums, four means of bytes at a time */
static inline u32 add4(u32 x, u32 y)
{
	return ((x & 0x7f7f7f7f) + (y & 0x7f7f7f7f)) ^ ((x ^ y) & 0x80808080);
}

static inline u32 mean4(u32 x, u32 y)
{
	return (x & y) + (((x ^ y) & 0xfefefefe) >> 1);
}

static inline int guess(int a, int b, int c)
{
	int da = b - c, db = a - c, dc = da + db;

	if (!da)
		return a;
	da = da < 0 ? -da : da;
	db = db < 0 ? -db : db;
	dc = dc < 0 ? -dc : dc;
	return da <= db && da <= dc ? a : db <= dc ? b : c;
}

/*
 * Each byte is told as the difference from the ones beside and above it. A
 * picture has millions of bytes: so four at a time wherever that goes, above
 * all where nothing changes. Up to 3 bytes behind the end are written, too.
 */
__attribute__((optimize("O2")))
static void unfilter(int kind, uchar *p, const uchar *up, int n, int step)
{
	const uchar *end = p + n;
	int i;

#define AT(q)	(*(u32any *)(q))
#define UP(q)	(*(const u32any *)(q))
	switch (kind) {
	case 1:
		if (step == 4) {
			u32 v = 0;

			for (; p < end; p += 4)
				AT(p) = v = add4(v, AT(p));
		} else if (step == 3) {
			u32 v = 0;

			for (; p < end; p += 3) {
				u32 d = AT(p);

				v = add4(v, d & 0xffffff);
				AT(p) = (v & 0xffffff) | (d & 0xff000000);
			}
		} else {
			for (p += step; p < end; p++)
				*p += p[-step];
		}
		break;
	case 2:
		for (; p < end; p += 4, up += 4)
			AT(p) = add4(AT(p), UP(up));
		break;
	case 3:
		if (step == 4) {
			u32 v = 0;

			for (; p < end; p += 4, up += 4)
				AT(p) = v = add4(mean4(v, UP(up)), AT(p));
		} else if (step == 3) {
			u32 v = 0;

			for (; p < end; p += 3, up += 3) {
				u32 d = AT(p);

				v = add4(mean4(v, UP(up)) & 0xffffff, d & 0xffffff);
				v &= 0xffffff;
				AT(p) = v | (d & 0xff000000);
			}
		} else {
			for (i = 0; i < step; i++)
				p[i] += up[i] >> 1;
			for (; i < n; i++)
				p[i] += (p[i - step] + up[i]) >> 1;
		}
		break;
	case 4:
		for (i = 0; i < step; i++)
			p[i] += up[i];
		p += step;
		up += step;
		while (p < end) {
			if (step >= 3 && !AT(p)) {	/* as it was guessed */
				u32 u = UP(up), c = UP(up - step), a = AT(p - step);

				if (step == 3)
					a = (a & 0xffffff) | a << 24;
				if (u == c) {
					AT(p) = a;
					p += 4;
					up += 4;
					continue;
				}
				/* the fourth of 3 is the first one of this pixel */
				if (((AT(p - step) ^ c) & (step == 3 ? 0xffffff : ~0u)) == 0) {
					AT(p) = u;
					p += 4;
					up += 4;
					continue;
				}
			}
			p[0] += guess(p[-step], up[0], up[-step]);
			p[1] += guess(p[1 - step], up[1], up[1 - step]);
			p[2] += guess(p[2 - step], up[2], up[2 - step]);
			p[3] += guess(p[3 - step], up[3], up[3 - step]);
			p += 4;
			up += 4;
		}
		break;
	}
#undef AT
#undef UP
}

/* other kinds of pixels as bytes */
static void expand(struct png *g, const uchar *s)
{
	uchar *q = g->out;
	int i, k, n = g->type == 3 ? 1 : (g->type & 2) + 1, d = g->depth;

	if (g->type == 3 && d == 8) {
		const uchar *end = s + g->w;
		int step = g->bpp;

		for (; s < end; q += step)
			*(u32any *)q = *(const u32any *)g->pal[*s++];
		return;
	}
	if (g->type == 3 || d < 8) {
		int mask = (1 << d) - 1, shift = 8 - d;

		for (i = 0; i < g->w; i++) {
			int v = *s >> shift & mask;

			if (!shift) {
				s++;
				shift = 8 - d;
			} else {
				shift -= d;
			}
			if (g->type == 3) {
				memcpy(q, g->pal[v], 4);
				q += g->bpp;
			} else {
				*q++ = v * 255 / mask;
				if (g->bpp == 2)
					*q++ = v == g->key[0] ? 0 : 255;
			}
		}
		return;
	}
	n += g->type >= 4;
	for (i = 0; i < g->w; i++) {
		int same = g->key[0] >= 0;

		for (k = 0; k < n; k++, s += d / 8) {
			*q++ = *s;
			same &= k < 3 && (d == 8 ? *s : s[0] << 8 | s[1]) == g->key[k];
		}
		if (g->key[0] >= 0)
			*q++ = same ? 0 : 255;
	}
}

const uchar *png_row(struct png *g)
{
	uchar *t = g->above;

	if (g->y >= g->h)
		return NULL;
	g->y++;
	g->above = g->row;
	g->row = t;
	/* the pixels begin at t + 4, on an address that four of them divides */
	if (zin_read(g->z, t + 3, g->bytes + 1) != g->bytes + 1) {
		g->y = g->h;		/* it was cut off */
		return NULL;
	}
	unfilter(t[3], t + 4, g->above + 4, g->bytes, g->step);
	if (!g->out)
		return t + 4;
	expand(g, t + 4);
	return g->out;
}
