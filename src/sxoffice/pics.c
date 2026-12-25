/*
 * pics.c - the pictures in a document. The file of each is kept as it is,
 * so nothing is lost when the document is saved again: a big one on the card
 * (in /var/tmp, without a name, so it goes when the program ends), where the
 * kernel can drop it from memory at any time. What the screen shows is made
 * at the size it is shown in, and kept while there is room.
 *
 * JPEGs come through the Image Viewer's tjpgd.c, which makes them smaller as
 * it reads, the rest through stb_image.h.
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
		free(p->pix);
		free(p->tiny);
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
	return o;
}

int pict_through;

/* d becomes w x h pixels of n bytes (1 or 3), on white: the mean of what each
 * one covers, or the nearest where there are more of them than there were.
 * solid, if not NULL, gets how solid each one is; then they aren't on white */
static uchar *shrink(const uchar *d, int pw, int ph, int bpp, int w, int h, int n,
		     uchar *solid)
{
	uchar *o = malloc((size_t)w * h * n + 4), *q = o;
	int x, y, k, *at = malloc((w + 1) * sizeof(*at));

	if (!o || !at) {
		free(o);
		free(at);
		return NULL;
	}
	for (x = 0; x <= w; x++)
		at[x] = (long long)x * pw / w;
	for (y = 0; y < h; y++) {
		int y0 = (long long)y * ph / h, y1 = (long long)(y + 1) * ph / h;

		if (y1 <= y0)
			y1 = y0 + 1;
		for (x = 0; x < w; x++) {
			int x0 = at[x], x1 = at[x + 1], i, j;
			unsigned sum[3] = { 0, 0, 0 }, c = 0, all = 0;

			if (x1 <= x0)
				x1 = x0 + 1;
			for (j = y0; j < y1; j++) {
				const uchar *s = d + ((size_t)j * pw + x0) * bpp;

				for (i = x0; i < x1; i++, s += bpp, c++) {
					int a = bpp == 2 || bpp == 4 ? s[bpp - 1] : 255;

					all += a;
					for (k = 0; k < n; k++) {
						int v = bpp < 3 ? s[0] : s[k];

						sum[k] += a == 255 ? v : solid ? v * a / 255 :
							(v * a + 255 * (255 - a)) / 255;
					}
				}
			}
			if (solid) {
				*solid++ = c ? all / c : 0;
				for (k = 0; k < n; k++) {
					int v = all ? (int)(sum[k] * 255LL / all) : 255;

					*q++ = v > 255 ? 255 : v;
				}
				continue;
			}
			for (k = 0; k < n; k++)
				*q++ = c == 1 ? sum[k] : (sum[k] + c / 2) / c;
		}
	}
	free(at);
	return o;
}

/* ---------- the screen's 16 colours ---------- */

static const uchar *mix_of(int r, int g, int b)
{
	static uchar (*tab)[16];
	static uchar have[512];
	int k, i;
	static uchar grey[16];

	if (r == g && g == b) {
		for (i = 0; i < 16; i++)
			grey[i] = grey_step(r > 250 ? 255 : r, bayer4[i]);
		return grey;
	}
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

/* so small it is for a list of slides, which has it beside the big one */
#define TINY	10000

const uchar *pict_pixels(struct pict *p, int w, int h)
{
	uchar *d, *o, *solid = NULL;
	int pw, ph, bpp, alpha, x, y, n, small;
	struct pict *q;
	long sum = 0;

	p->used = ++clock_now;
	if (p->pix && p->pw == w && p->ph == h)
		return p->pix;
	if (p->tiny && p->tw == w && p->th == h)
		return p->tiny;
	if (w < 1 || h < 1 || (long)w * h > 4000000 || p->bad)
		return NULL;
	small = (long)w * h <= TINY;
	free(small ? p->tiny : p->pix);
	if (small)
		p->tiny = NULL;
	else
		p->pix = NULL;
	/* not more than 1 MB of them: the ones that weren't seen the longest go */
	while (!small) {
		struct pict *old = NULL;

		for (sum = 0, q = all; q; q = q->next)
			if (q->pix) {
				sum += (long)q->pw * q->ph;
				if (!old || q->used < old->used)
					old = q;
			}
		if (!old || sum + (long)w * h < 1000000)
			break;
		free(old->pix);
		old->pix = NULL;
	}
	d = decode(p, w, h, &pw, &ph, &bpp, &alpha);
	if (!d) {
		p->bad = 1;
		return NULL;
	}
	n = bpp < 3 ? 1 : 3;
	if (alpha && pict_through)
		solid = malloc((size_t)w * h);
	o = shrink(d, pw, ph, bpp, w, h, n, solid);
	free(d);
	if (!o) {
		free(solid);
		return NULL;
	}
	if (n == 1)
		for (y = 0; y < h; y++)
			for (x = 0; x < w; x++) {
				int v = o[(long)y * w + x];

				o[(long)y * w + x] = grey_step(v > 250 ? 255 : v,
							       bayer4[(y & 3) * 4 + (x & 3)]);
			}
	else
		for (y = 0; y < h; y++)
			for (x = 0; x < w; x++) {
				const uchar *s = o + ((long)y * w + x) * 3;

				o[(long)y * w + x] =
					mix_of(s[0], s[1], s[2])[(y & 3) * 4 + (x & 3)];
			}
	for (sum = 0; solid && sum < (long)w * h; sum++)
		if (solid[sum] < 128)
			o[sum] = 0xFF;
	free(solid);
	o = xrealloc(o, (size_t)w * h + 4);
	if (small) {
		p->tiny = o;
		p->tw = w;
		p->th = h;
		return o;
	}
	p->pix = o;
	p->pw = w;
	p->ph = h;
	return p->pix;
}

uchar *pict_rgb(struct pict *p, long max, int *w, int *h, uchar **solid)
{
	int pw, ph, bpp, alpha, d = 1;
	uchar *s, *o;

	while ((long)((p->w + d - 1) / d) * ((p->h + d - 1) / d) > max)
		d++;
	*w = (p->w + d - 1) / d;
	*h = (p->h + d - 1) / d;
	s = decode(p, *w, *h, &pw, &ph, &bpp, &alpha);
	if (!s)
		return NULL;
	*solid = alpha && pict_through ? malloc((size_t)*w * *h) : NULL;
	o = shrink(s, pw, ph, bpp, *w, *h, 3, *solid);
	free(s);
	return o;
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
