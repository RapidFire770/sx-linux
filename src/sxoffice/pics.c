/*
 * pics.c - the pictures in a document. The file of each is kept as it is,
 * so nothing is lost when the document is saved again: a big one on the card
 * (in /var/tmp, without a name, so it goes when the program ends), where the
 * kernel can drop it from memory at any time. What the screen shows is made
 * at the size it is shown in, and kept while there is room.
 *
 * JPEGs come through the Image Viewer's tjpgd.c, which makes them smaller as
 * it reads, PNGs a row at a time through png.c, the rest, whole, through
 * stb_image.h.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include "office.h"
#include "tjpgd.h"
#include "../sxdesk/sxmem.h"
#include "../sxdesk/sxmix.h"

#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_PNM
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS	(1 << 15)
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define SMALL	40000			/* bytes that are kept in memory */

const int rgb_of[16] = {
	0x000000, 0x000080, 0x008000, 0x008080, 0x800000, 0x800080, 0x808000, 0xC0C0C0,
	0x808080, 0x0000FF, 0x00FF00, 0x00FFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF
};

/* the nearest one, but rather one of the same kind: orange is red, not olive,
 * and what clearly has a colour isn't grey */
int colour_of(int rgb)
{
	int R = rgb >> 16 & 255, G = rgb >> 8 & 255, B = rgb & 255;
	int hi = R > G ? R : G, lo = R < G ? R : G, c, best = 0;
	long bd = 0x7fffffff;

	hi = B > hi ? B : hi;
	lo = B < lo ? B : lo;

	for (c = 0; c < 16; c++) {
		int r = R - (rgb_of[c] >> 16 & 255);
		int g = G - (rgb_of[c] >> 8 & 255);
		int b = B - (rgb_of[c] & 255);
		long d = 3L * r * r + 4L * g * g + 2L * b * b +
			(long)(r - g) * (r - g) + (long)(g - b) * (g - b);

		if (d < bd && !(hi - lo > 64 && (c == 7 || c == 8))) {
			bd = d;
			best = c;
		}
	}
	return best;
}

/*
 * The edge of a smooth letter of colour fg on bg, a third (1) or two thirds (2)
 * of the way from bg to fg: the nearest of the 16, and above all as light as it
 * should be.
 */
int step_of(int fg, int bg, int step)
{
	static uchar had[2][16][16];
	uchar *h = &had[step - 1][fg][bg];
	int c, best = 0, k, to[3];
	long bd = 0x7fffffff;

	if (*h)
		return *h - 1;
	for (k = 0; k < 3; k++) {
		int a = rgb_of[fg] >> (16 - 8 * k) & 255, b = rgb_of[bg] >> (16 - 8 * k) & 255;

		to[k] = (a * step + b * (3 - step)) / 3;
	}
	for (c = 0; c < 16; c++) {
		int r = to[0] - (rgb_of[c] >> 16 & 255), g = to[1] - (rgb_of[c] >> 8 & 255);
		int b = to[2] - (rgb_of[c] & 255), l = (5 * r + 9 * g + 2 * b) / 16;
		long d = 2L * l * l + (long)r * r + (long)g * g + (long)b * b;

		if (d < bd) {
			bd = d;
			best = c;
		}
	}
	/* a red letter doesn't get a grey edge inside */
	if (step == 2 && (best == 7 || best == 8) && fg != 0 && fg != 7 && fg != 8 && fg != 15)
		best = fg;
	*h = best + 1;
	return best;
}

int pict_through;

static struct pict *all;
static int ids;
static unsigned clock_now;

/* ---------- keeping the file ---------- */

static int keep(struct pict *p, const uchar *d, size_t n)
{
	char name[] = "/var/tmp/sxofficeXXXXXX";
	size_t k = 0;
	uchar *m;
	int fd;

	p->n = n;
	if (n > SMALL && (fd = mkstemp(name)) >= 0) {
		unlink(name);
		while (k < n) {
			ssize_t r = write(fd, d + k, n - k > 65536 ? 65536 : n - k);

			if (r <= 0)
				break;
			k += r;
		}
		m = k == n ? mmap(NULL, n, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
		close(fd);
		if (m != MAP_FAILED) {
			p->d = m;
			p->mapped = 1;
			return 1;
		}
	}
	if (!(m = malloc(n)))
		return 0;
	memcpy(m, d, n);
	p->d = m;
	return 1;
}

static int be16(const uchar *d) { return d[0] << 8 | d[1]; }

/* the size a JPEG says it has, without the tables a reader makes */
static int jpeg_size(const uchar *d, size_t n, int *w, int *h)
{
	size_t i = 2;

	while (i + 9 < n) {
		int m = d[i + 1];

		if (d[i] != 0xff)
			return 0;
		if (m == 0xff) {
			i++;
			continue;
		}
		if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) {
			*h = be16(d + i + 5);
			*w = be16(d + i + 7);
			return *w && *h;
		}
		if (m == 0xd8 || (m >= 0xd0 && m <= 0xd7) || m == 1)
			i += 2;
		else
			i += 2 + be16(d + i + 2);
	}
	return 0;
}

struct pict *pict_new(const uchar *d, size_t n)
{
	struct pict *p;
	int c;

	for (p = all; p; p = p->next)
		if (p->n == n && !memcmp(p->d, d, n))
			return p;
	if (!n || n > 60000000)
		return NULL;
	p = xalloc(sizeof(*p));
	if (!keep(p, d, n)) {
		free(p);
		return NULL;
	}
	d = p->d;
	if (n > 10 && d[0] == 0xff && d[1] == 0xd8) {
		strcpy(p->type, "jpg");
		jpeg_size(d, n, &p->w, &p->h);
	} else {
		strcpy(p->type, n > 4 && !memcmp(d + 1, "PNG", 3) ? "png" :
		       n > 4 && !memcmp(d, "GIF8", 4) ? "gif" :
		       n > 2 && !memcmp(d, "BM", 2) ? "bmp" :
		       n > 4 && (!memcmp(d, "II*", 3) || !memcmp(d, "MM", 2)) ? "tif" :
		       n > 4 && !memcmp(d, "\327\315\306\232", 4) ? "wmf" :
		       n > 44 && !memcmp(d + 40, " EMF", 4) ? "emf" :
		       n > 5 && (!memcmp(d, "<?xml", 5) || !memcmp(d, "<svg", 4)) ? "svg" :
		       "bin");
		if (!stbi_info_from_memory(d, n, &p->w, &p->h, &c))
			p->w = p->h = 0;
	}
	p->id = ++ids;
	p->next = all;
	all = p;
	return p;
}

void pict_clear(void)
{
	struct pict *p;

	while ((p = all)) {
		all = p->next;
		if (p->mapped)
			munmap((void *)p->d, p->n);
		else
			free((void *)p->d);
		free(p->pix[0].d);
		free(p->pix[1].d);
		free(p->base);
		free(p);
	}
}

/* ---------- reading ---------- */

struct from {
	const uchar *d;
	size_t n, at;
};

static size_t jpg_in(JDEC *jd, uint8_t *b, size_t n)
{
	struct from *f = jd->device;

	if (n > f->n - f->at)
		n = f->n - f->at;
	if (b)
		memcpy(b, f->d + f->at, n);
	f->at += n;
	return n;
}

static int jpg_rows(JDEC *jd, unsigned a, unsigned b)
{
	(void)jd; (void)a; (void)b;
	return 1;
}

/* its pixels, 1 or 3 bytes each, at least w x h of them where it has as many.
 * free() them */
static uchar *decode(struct pict *p, int w, int h, int *pw, int *ph, int *bpp, int *alpha)
{
	long long have = free_kb() * 900LL;
	uchar *o;
	int c;

	*alpha = 0;
	if (!p->w)
		return NULL;
	if (!strcmp(p->type, "jpg")) {
		uchar *pool = xalloc(32768);
		struct from f = { p->d, p->n, 0 };
		JDEC jd;
		JRESULT rc;

		rc = jd_prepare(&jd, jpg_in, pool, 32768, &f);
		if (rc == JDR_OK) {
			int sc = 3;

			while (sc && ((p->w >> sc) < w || (p->h >> sc) < h))
				sc--;
			for (*bpp = jd.ncomp == 1 ? 1 : 3; sc < 4; sc++) {
				*pw = (p->w + (1 << sc) - 1) >> sc;
				*ph = (p->h + (1 << sc) - 1) >> sc;
				if ((long long)*pw * *ph * *bpp < have)
					break;
			}
			o = sc < 4 ? malloc((size_t)*pw * *ph * *bpp + 4) : NULL;
			if (o) {
				memset(o, 255, (size_t)*pw * *ph * *bpp);
				jd.px = o;
				jd.pw = *pw;
				jd.ph = *ph;
				jd.bpp = *bpp;
				rc = jd_decomp(&jd, jpg_rows, sc);
				if (rc != JDR_OK && rc != JDR_INP) {
					free(o);
					o = NULL;
				}
			}
			free(pool);
			return o;
		}
		free(pool);
		if (rc != JDR_FMT3)
			return NULL;
	}
	if ((long long)p->w * p->h * (p->type[0] == 'j' ? 12 : 8) > have)
		return NULL;
	o = stbi_load_from_memory(p->d, p->n, pw, ph, &c, 0);
	if (!o)
		return NULL;
	*bpp = c;
	*alpha = c == 2 || c == 4;
	return xrealloc(o, (size_t)*pw * *ph * c + 4);	/* see scale_row() */
}

/*
 * Makes a picture smaller or larger, a row of it after the other, so the whole
 * of it need not be in memory. Each pixel becomes the mean of what it covers,
 * or the nearest one where there are more of them than there were. What covers
 * more than 8 x 8 is looked at in steps: some 4 to 8 each way are enough.
 */
struct scale {
	int pw, ph, bpp;		/* what comes in */
	int w, h, n;			/* what goes out: 1 or 3 bytes of colour */
	int keep;			/* and one for how solid it is; or it is on white */
	int sx, sy;			/* the steps */
	int y, oy, y0, y1;		/* the row that comes, the one it goes to */
	int rows;			/* that were looked at for it */
	int *at;
	u32 *sum;			/* red and blue, green (or grey); how solid */
	uchar *o;
	u32 part[82];			/* 2^22 / n, to divide with */
};

static int scale_begin(struct scale *z, int pw, int ph, int bpp, int w, int h, int n,
		       int keep)
{
	int x;

	memset(z, 0, sizeof(*z));
	z->pw = pw;
	z->ph = ph;
	z->bpp = bpp;
	z->w = w;
	z->h = h;
	z->n = n;
	z->keep = keep;
	z->sx = pw / w / 4 ? pw / w / 4 : 1;
	z->sy = ph / h / 4 ? ph / h / 4 : 1;
	z->o = malloc((size_t)w * h * (n + keep) + 4);
	z->at = malloc((w + 1) * sizeof(*z->at));
	z->sum = calloc(w, 3 * sizeof(*z->sum));
	if (!z->o || !z->at || !z->sum) {
		free(z->o);
		free(z->at);
		free(z->sum);
		z->o = NULL;
		return 0;
	}
	memset(z->o, keep ? 0 : 255, (size_t)w * h * (n + keep));
	for (x = 0; x <= w; x++)
		z->at[x] = (long long)x * pw / w;
	for (x = 1; x < 82; x++)
		z->part[x] = (1u << 22) / x + 1;
	z->y1 = ph / h > 1 ? ph / h : 1;
	return 1;
}

#define PACKED	15			/* bbpp: 5 bits of each colour */

/* x / 255 */
static inline u32 by255(u32 x) { return (x + 1 + (x >> 8)) >> 8; }

__attribute__((optimize("O2")))
static void scale_add(struct scale *z, const uchar *row)
{
	const int *at = z->at;
	int x = z->w, step = z->sx, go = step * z->bpp, i;
	u32 *t = z->sum;

	switch (z->bpp) {
	case 1:
		for (; x; x--, at++, t += 3) {
			const uchar *s = row + at[0];
			u32 v = *s;

			for (i = at[1] - at[0]; (i -= step) > 0; )
				v += *(s += go);
			t[0] += v;
		}
		break;
	case 3:
		for (; x; x--, at++, t += 3) {
			const uchar *s = row + at[0] * 3;
			u32 v = *(const u32any *)s, rb = v & 0xff00ff, g = v >> 8 & 0xff;

			for (i = at[1] - at[0]; (i -= step) > 0; ) {
				s += go;
				v = *(const u32any *)s;
				rb += v & 0xff00ff;
				g += v >> 8 & 0xff;
			}
			t[0] += rb;
			t[1] += g;
		}
		break;
	default:			/* 2 and 4 */
		for (; x; x--, at++, t += 3) {
			const uchar *s = row + at[0] * z->bpp;

			for (i = at[1] - at[0]; ; s += go) {
				u32 a = s[z->bpp - 1], b = z->keep ? 0 : 255 - a;
				u32 v = z->bpp == 2 ? s[0] : *(const u32any *)s & 0xffffff;

				t[2] += a;
				if (a == 255) {
					t[0] += v & 0xff00ff;
					t[1] += v >> 8 & 0xff;
				} else if (a || b) {
					b *= 255;
					t[0] += by255((v & 0xff) * a + b) |
						by255((v >> 16) * a + b) << 16;
					t[1] += by255((v >> 8 & 0xff) * a + b);
				}
				if ((i -= step) <= 0)
					break;
			}
		}
	}
}

/* the sums become a row of the picture */
__attribute__((optimize("O2")))
static void scale_out(struct scale *z)
{
	int m = z->n + z->keep, x, y = z->oy;
	uchar *q = z->o + (size_t)y * z->w * m, *first = q;
	u32 *t = z->sum;

	for (x = 0; x < z->w; x++, t += 3, q += m) {
		int c = (z->at[x + 1] - z->at[x] + z->sx - 1) / z->sx;
		u32 r = t[0] & 0xffff, b = t[0] >> 16, g = t[1], f, half;

		c = (c > 0 ? c : 1) * z->rows;
		if (z->keep) {
			u32 a = t[2];

			q[z->n] = a / c;
			if (a != 255u * c) {
				if (!a)
					a = r = g = b = 1;
				else if (z->bpp < 3)
					g = b = r;
				r = r * 255 / a;
				g = g * 255 / a;
				b = b * 255 / a;
				q[0] = r > 255 ? 255 : r;
				if (z->n == 3) {
					q[1] = g > 255 ? 255 : g;
					q[2] = b > 255 ? 255 : b;
				}
				continue;
			}
		}
		half = c / 2;
		f = z->part[c];
		q[0] = (r + half) * f >> 22;
		if (z->n == 3 && z->bpp < 3) {
			q[1] = q[2] = q[0];
		} else if (z->n == 3) {
			q[1] = (g + half) * f >> 22;
			q[2] = (b + half) * f >> 22;
		}
	}
	memset(z->sum, 0, z->w * 3 * sizeof(*z->sum));
	z->rows = 0;
	/* the next one, which may be of the same row */
	while (++z->oy < z->h) {
		z->y0 = (long long)z->oy * z->ph / z->h;
		z->y1 = (long long)(z->oy + 1) * z->ph / z->h;
		if (z->y1 <= z->y0)
			z->y1 = z->y0 + 1;
		if (z->y0 > z->y)
			break;
		memcpy(z->o + (size_t)z->oy * z->w * m, first, z->w * m);
	}
}

/* the next row; up to 3 bytes behind its end are read */
static void scale_row(struct scale *z, const uchar *row)
{
	if (z->oy < z->h && z->y >= z->y0) {
		if ((z->y - z->y0) % z->sy == 0) {
			scale_add(z, row);
			z->rows++;
		}
		if (z->y == z->y1 - 1)
			scale_out(z);
	}
	z->y++;
}

static uchar *scale_end(struct scale *z)
{
	free(z->at);
	free(z->sum);
	return z->o;
}

/* pixels that are in memory */
static uchar *scale_all(const uchar *d, int pw, int ph, int bpp, int w, int h, int n,
			int keep)
{
	struct scale z;
	int y;

	if (!scale_begin(&z, pw, ph, bpp, w, h, n, keep))
		return NULL;
	for (y = 0; y < ph; y++)
		scale_row(&z, d + (size_t)y * pw * bpp);
	return scale_end(&z);
}

/* the picture w x h pixels big: 1 or 3 bytes (n) for each, and one for how
 * solid it is (*keep; asked for by the caller, 0 when all of it is). screen:
 * it needn't be exact */
static uchar *scaled(struct pict *p, int w, int h, int *n, int *keep, int screen)
{
	int pw, ph, bpp, alpha, y = 0;
	struct scale z;
	uchar *d, *o;

	if (p->base && screen && w <= p->bw && h <= p->bh) {
		const u16 *s = (const u16 *)p->base;
		int x;

		*keep = *keep && !(p->bbpp & 1);
		if (!*n)
			*n = p->bbpp < 3 ? 1 : 3;
		if (p->bbpp != PACKED)
			return scale_all(p->base, p->bw, p->bh, p->bbpp, w, h, *n, *keep);
		d = malloc(p->bw * 3 + 4);
		if (!d || !scale_begin(&z, p->bw, p->bh, 3, w, h, *n, *keep)) {
			free(d);
			return NULL;
		}
		for (; y < p->bh; y++) {
			for (o = d, x = p->bw; x; x--, o += 3) {
				u32 v = *s++;

				v = (v & 31) << 3 | (v & 31 << 5) << 6 | (v & 31 << 10) << 9;
				*(u32any *)o = v | (v >> 5 & 0x070707);
			}
			scale_row(&z, d);
		}
		free(d);
		return scale_end(&z);
	}
	if (!strcmp(p->type, "png")) {
		struct png *g = png_open(p->d, p->n, &pw, &ph, &bpp);
		const uchar *row;

		if (g) {
			*keep = *keep && !(bpp & 1);
			if (!*n)
				*n = bpp < 3 ? 1 : 3;
			if (!scale_begin(&z, pw, ph, bpp, w, h, *n, *keep)) {
				png_close(g);
				return NULL;
			}
			for (; (row = png_row(g)); y++)
				scale_row(&z, row);
			png_close(g);
			o = scale_end(&z);
			if (!y) {
				free(o);
				o = NULL;
			}
			return o;
		}
	}
	d = decode(p, w, h, &pw, &ph, &bpp, &alpha);
	if (!d)
		return NULL;
	*keep = *keep && alpha;
	if (!*n)
		*n = bpp < 3 ? 1 : 3;
	o = scale_all(d, pw, ph, bpp, w, h, *n, *keep);
	free(d);
	return o;
}

/*
 * A big picture takes seconds to read, and it is wanted in several sizes: in
 * the window, on the full screen, in the list of slides. So it is kept as large
 * as the screen can show it, as long as there is room, and they are made of it.
 * 5 bits are enough of each colour, as the screen has 16 of them.
 */
static long base_size(const struct pict *p)
{
	return (long)p->bw * p->bh * (p->bbpp == PACKED ? 2 : p->bbpp);
}

static void make_base(struct pict *p)
{
	int w = p->w, h = p->h, c = 0, keep = 1;
	struct pict *q, *old = NULL;
	long most, sum = 0, n, i;
	const uchar *s;
	u16 *t;

	if (w > 640) {
		h = (long)h * 640 / w;
		w = 640;
	}
	if (h > 480) {
		w = (long)w * 480 / h;
		h = 480;
	}
	if (w < 1 || h < 1)
		return;
	n = (long)w * h;
	for (q = all; q; q = q->next)
		if (q->base)
			sum += base_size(q);
	most = free_kb() / 4 + sum / 1024;
	most = most > 2000 ? 2000000 : most * 1000;
	if (n * 4 > most)
		return;
	for (;;) {
		for (old = NULL, sum = 0, q = all; q; q = q->next)
			if (q->base) {
				sum += base_size(q);
				if (!old || q->used < old->used)
					old = q;
			}
		if (!old || sum + n * 2 <= most)
			break;
		free(old->base);
		old->base = NULL;
	}
	p->base = scaled(p, w, h, &c, &keep, 1);
	p->bw = w;
	p->bh = h;
	p->bbpp = c + keep;
	if (!p->base || p->bbpp != 3)
		return;
	for (s = p->base, t = (u16 *)p->base, i = 0; i < n; i++, s += 3)
		*t++ = s[0] >> 3 | (s[1] >> 3) << 5 | (s[2] >> 3) << 10;
	p->base = xrealloc(p->base, n * 2);
	p->bbpp = PACKED;
}

/* a small one of a JPEG is read quickly by itself */
static void want_base(struct pict *p, int small)
{
	if (!p->base && (long)p->w * p->h > 60000 &&
	    (!strcmp(p->type, "png") || (!strcmp(p->type, "jpg") && !small)))
		make_base(p);
}

/* ---------- the screen's 16 colours ---------- */

static inline const uchar *mix_of(int r, int g, int b)
{
	static uchar (*tab)[16];
	static uchar have[512];
	int k;

	if (!tab)
		tab = xalloc(4096 * 16);
	k = r >> 4 << 8 | g >> 4 << 4 | b >> 4;
	if (!(have[k >> 3] & 1 << (k & 7))) {
		have[k >> 3] |= 1 << (k & 7);
		mix((r >> 4) * 17, (g >> 4) * 17, (b >> 4) * 17, tab[k]);
	}
	return tab[k];
}

void mix_rgb(int rgb, uchar out[16])
{
	int r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255, i;

	if (r == g && g == b)
		for (i = 0; i < 16; i++)
			out[i] = grey_step(r, bayer4[i]);
	else if (rgb_of[i = colour_of(rgb)] == rgb)
		memset(out, i, 16);
	else
		mix(r, g, b, out);
}

/* so small it is for a list of slides, or as good as nothing */
#define TINY	10000

const uchar *pict_pixels(struct pict *p, int w, int h)
{
	static uchar (*greys)[256];
	struct pix *o = p->pix, *old;
	struct pict *q;
	uchar *t;
	const uchar *s;
	int x, y, n = 0, keep = pict_through, small = (long)w * h <= TINY;
	long sum;

	p->used = ++clock_now;
	for (x = 0; x < 2; x++)
		if (o[x].d && o[x].w == w && o[x].h == h) {
			o[x].used = clock_now;
			return o[x].d;
		}
	if (w < 1 || h < 1 || (long)w * h > 4000000 || p->bad)
		return NULL;
	/* the one that wasn't used the longest makes room */
	if (o[0].d && (!o[1].d || o[1].used < o[0].used))
		o++;
	free(o->d);
	o->d = NULL;
	/* not more than 1 MB of them, but for the tiny ones */
	while (!small) {
		for (old = NULL, sum = 0, q = all; q; q = q->next)
			for (x = 0; x < 2; x++) {
				struct pix *i = &q->pix[x];

				if (!i->d || (long)i->w * i->h <= TINY)
					continue;
				sum += (long)i->w * i->h;
				if (!old || i->used < old->used)
					old = i;
			}
		if (!old || sum + (long)w * h < 1000000)
			break;
		free(old->d);
		old->d = NULL;
	}
	want_base(p, small);
	o->d = scaled(p, w, h, &n, &keep, 1);
	if (!o->d) {
		p->bad = 1;
		return NULL;
	}
	if (!greys) {
		greys = xalloc(16 * 256);
		for (y = 0; y < 16; y++)
			for (x = 0; x < 256; x++)
				greys[y][x] = grey_step(x > 250 ? 255 : x, bayer4[y]);
	}
	for (s = t = o->d, y = 0; y < h; y++)
		for (x = 0; x < w; x++, s += n + keep) {
			int k = (y & 3) * 4 + (x & 3);

			/* t may be s: look first, then write */
			if (keep && s[n] < 128)
				*t++ = 0xFF;
			else if (n == 1 || (s[0] == s[1] && s[0] == s[2]))
				*t++ = greys[k][s[0]];
			else
				*t++ = mix_of(s[0], s[1], s[2])[k];
		}
	o->d = xrealloc(o->d, (size_t)w * h + 4);
	o->w = w;
	o->h = h;
	o->used = clock_now;
	return o->d;
}

uchar *pict_rgb(struct pict *p, long max, int *w, int *h, uchar **solid)
{
	int d = 1, n = 3, keep = pict_through;
	uchar *o;
	long i, all;

	*solid = NULL;
	while ((long)((p->w + d - 1) / d) * ((p->h + d - 1) / d) > max)
		d++;
	*w = (p->w + d - 1) / d;
	*h = (p->h + d - 1) / d;
	o = scaled(p, *w, *h, &n, &keep, 0);
	if (!o || !keep)
		return o;
	all = (long)*w * *h;
	*solid = xalloc(all);
	for (i = 0; i < all; i++) {
		(*solid)[i] = o[i * 4 + 3];
		memmove(o + i * 3, o + i * 4, 3);
	}
	return o;
}

/* about its colour. Of a big PNG only the upper quarter is looked at: it takes
 * seconds to read all of it, and maybe nobody ever looks at that slide */
int pict_mean(struct pict *p)
{
	int w = p->w < 40 ? p->w : 40, h = p->h < 40 ? p->h : 40;
	int n = 3, keep = 0, i, k, v = 0, y, bpp;
	long sum[3] = { 0 };
	uchar *o = NULL;
	struct png *g;

	if (p->mean)
		return p->mean - 1;
	if (!p->base && !strcmp(p->type, "png") && (long)p->w * p->h > 250000 &&
	    (g = png_open(p->d, p->n, &w, &h, &bpp))) {
		struct scale z;
		const uchar *row;

		h /= 4;
		if (scale_begin(&z, w, h, bpp, 40, 40, 3, 0)) {
			for (y = 0; y < h && (row = png_row(g)); y++)
				scale_row(&z, row);
			o = scale_end(&z);
		}
		png_close(g);
		w = h = 40;
	} else if (w && h) {
		o = scaled(p, w, h, &n, &keep, 1);
	}
	for (i = 0; o && i < w * h * 3; i++)
		sum[i % 3] += o[i];
	for (k = 0; k < 3; k++)
		v = v << 8 | (o ? (int)(sum[k] / (w * h)) : 255);
	free(o);
	p->mean = v + 1;
	return v;
}

/* how many dots an inch a picture says it has */
void pict_dots(const struct pict *p, int *x, int *y)
{
	const uchar *d = p->d;
	size_t i;

	*x = *y = 96;
	if (p->n > 40 && d[0] == 0x89 && d[1] == 'P') {
		for (i = 8; i + 21 < p->n && i < 4096; ) {
			u32 n = (u32)d[i] << 24 | d[i + 1] << 16 | d[i + 2] << 8 | d[i + 3];

			if (!memcmp(d + i + 4, "pHYs", 4) && d[i + 16] == 1) {
				*x = (int)((d[i + 9] << 16 | d[i + 10] << 8 | d[i + 11]) * .0254 + .5);
				*y = (int)((d[i + 13] << 16 | d[i + 14] << 8 | d[i + 15]) * .0254 + .5);
			}
			if (n > p->n || !memcmp(d + i + 4, "IDAT", 4))
				break;
			i += n + 12;
		}
	} else if (p->n > 20 && d[0] == 0xFF && d[1] == 0xD8 && !memcmp(d + 6, "JFIF", 4)) {
		if (d[13]) {
			*x = d[14] << 8 | d[15];
			*y = d[16] << 8 | d[17];
			if (d[13] == 2) {
				*x = *x * 254 / 100;
				*y = *y * 254 / 100;
			}
		}
	}
	if (*x < 5 || *y < 5)
		*x = *y = 96;
}
