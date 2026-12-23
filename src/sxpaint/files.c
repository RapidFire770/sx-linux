/*
 * files.c - reading and writing Paint's pictures.
 *
 * Reading: JPEGs through TJpgDec, which can make them 1/2, 1/4 or 1/8 as
 * big on the way, so a photo too big for the memory still opens; the rest
 * (PNG, BMP, GIF, PNM and progressive JPEGs) through stb_image. Both are
 * the Image Viewer's (../sxview).
 *
 * Writing: PNG (deflate.c), JPEG (at the end of this file, baseline, the
 * colours at half the detail as cameras do) and BMP. A file is written
 * beside the old one and then renamed, so a full card or a crash doesn't
 * cost the picture that was there.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2. stb_image.h is Sean
 * Barrett's (public domain).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "paint.h"
#include "tjpgd.h"
#include "../sxdesk/sxmem.h"

#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_PNM
#define STBI_ONLY_JPEG
#define STBI_NO_SIMD
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS	(1 << 15)
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

const char *const type_end[NTYPES] = { ".png", ".jpg", ".bmp" };

int type_of(const char *name)
{
	const char *d = strrchr(name, '.');

	if (!d || strchr(d, '/'))
		return -1;
	if (!strcasecmp(d, ".png"))
		return T_PNG;
	if (!strcasecmp(d, ".jpg") || !strcasecmp(d, ".jpeg") || !strcasecmp(d, ".jpe"))
		return T_JPEG;
	if (!strcasecmp(d, ".bmp"))
		return T_BMP;
	return -1;
}

int can_read(const char *name)
{
	static const char *const more[] = { ".gif", ".pnm", ".pgm", ".ppm" };
	const char *d = strrchr(name, '.');
	unsigned i;

	if (type_of(name) >= 0)
		return 1;
	for (i = 0; d && i < sizeof(more) / sizeof(more[0]); i++)
		if (!strcasecmp(d, more[i]))
			return 1;
	return 0;
}

/* ---------- reading ---------- */

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n)
{
	FILE *f = jd->device;

	if (buf)
		return fread(buf, 1, n, f);
	return fseek(f, (long)n, SEEK_CUR) ? 0 : n;
}

static int (*tell_f)(int percent);
static int stopped;

/* how far it is; 0: stop */
static int tell(int percent)
{
	if (tell_f && !stopped && !tell_f(percent))
		stopped = 1;
	return !stopped;
}

static int jpg_rows(JDEC *jd, unsigned y0, unsigned y1)
{
	(void)y0;
	return tell((int)((long)y1 * 100 / jd->ph));
}

/* -1: one that TJpgDec doesn't read */
static int read_jpeg(FILE *f, struct pic *p, long max, int grey, struct pt *full,
		     char *err, size_t errlen)
{
	static uchar pool[32768];
	JDEC jd;
	JRESULT rc;
	int sc, bpp;

	rc = jd_prepare(&jd, jpg_in, pool, sizeof(pool), f);
	if (rc == JDR_FMT3)
		return -1;
	if (rc != JDR_OK) {
		snprintf(err, errlen, "It isn't a JPEG that Paint can read.");
		return 0;
	}
	full->x = jd.width;
	full->y = jd.height;
	bpp = jd.ncomp == 1 || grey ? 1 : 3;
	for (sc = 0; sc < 4; sc++) {
		p->w = (jd.width + (1 << sc) - 1) >> sc;
		p->h = (jd.height + (1 << sc) - 1) >> sc;
		if ((long long)p->w * p->h * bpp <= max)
			break;
	}
	if (sc == 4 || !pic_new(p, p->w, p->h, bpp)) {
		snprintf(err, errlen, "It is too big for the memory (%d x %d).",
			 full->x, full->y);
		return 0;
	}
	memset(p->px, 255, pic_bytes(p));
	jd.px = p->px;
	jd.pw = p->w;
	jd.ph = p->h;
	jd.bpp = bpp;
	rc = jd_decomp(&jd, jpg_rows, sc);
	if (rc != JDR_OK && rc != JDR_INP) {	/* a cut file: what there is */
		pic_free(p);
		if (!stopped)
			snprintf(err, errlen, "The JPEG is damaged.");
		return 0;
	}
	return 1;
}

int pic_read(const char *file, struct pic *p, long max, int grey, struct pt *full,
	     char *err, size_t errlen, int (*progress)(int percent))
{
	FILE *f = fopen(file, "rb");
	uchar m[3] = { 0, 0, 0 }, *data, *o;
	int w, h, comp, d, x, y, c, r = -1, jpeg;

	p->px = NULL;
	tell_f = progress;
	stopped = 0;
	err[0] = 0;
	if (!f) {
		snprintf(err, errlen, "It can't be opened: %s.", strerror(errno));
		return 0;
	}
	if (fread(m, 1, 3, f) != 3)
		m[0] = 0;
	rewind(f);
	jpeg = m[0] == 0xff && m[1] == 0xd8 && m[2] == 0xff;
	if (jpeg)
		r = read_jpeg(f, p, max, grey, full, err, errlen);
	fclose(f);
	if (r >= 0)
		return r;
	if (!stbi_info(file, &w, &h, &comp)) {
		snprintf(err, errlen, "It isn't a picture that Paint can read.");
		return 0;
	}
	full->x = w;
	full->y = h;
	/* what stb_image needs on the way: the packed file and the unpacked
	 * rows, or a progressive JPEG's numbers: nine tenths of what is free */
	if ((long long)w * h * comp * (jpeg ? 4 : 2) > free_kb() * 922LL) {
		snprintf(err, errlen, "It is too big for the memory (%d x %d).", w, h);
		return 0;
	}
	data = stbi_load(file, &w, &h, &comp, 0);
	if (!data) {
		snprintf(err, errlen, "It can't be read: %s.", stbi_failure_reason());
		return 0;
	}
	/* smaller if it must be, on white where one can see through it */
	c = comp <= 2 || grey ? 1 : 3;
	for (d = 1; (long)((w + d - 1) / d) * ((h + d - 1) / d) * c > max; d++)
		;
	if (d == 1 && comp == c && (p->px = realloc(data, (size_t)w * h * c + 4))) {
		p->w = w;
		p->h = h;
		p->bpp = c;
		return 1;
	}
	if (!pic_new(p, (w + d - 1) / d, (h + d - 1) / d, c)) {
		stbi_image_free(data);
		snprintf(err, errlen, "There isn't enough memory.");
		return 0;
	}
	o = p->px;
	for (y = 0; y < p->h; y++)
		for (x = 0; x < p->w; x++) {
			long sum[3] = { 0, 0, 0 };
			int n = 0, i, j, k;
			for (j = y * d; j < y * d + d && j < h; j++)
				for (i = x * d; i < x * d + d && i < w; i++, n++) {
					const uchar *s = data + ((size_t)j * w + i) * comp;
					int a = comp == 2 || comp == 4 ? s[comp - 1] : 255;
					for (k = 0; k < c; k++) {
						int v = c == 1 && comp > 2 ?
							(s[0] * 77 + s[1] * 150 + s[2] * 29) >> 8 : s[k];
						sum[k] += a == 255 ? v :
							(v * a + 255 * (255 - a)) / 255;
					}
				}
			for (k = 0; k < c; k++)
				*o++ = n == 1 ? sum[k] : (sum[k] + n / 2) / n;
		}
	stbi_image_free(data);
	return 1;
}

/* ---------- PNG ---------- */

static FILE *out;
static unsigned crc_tab[256];

static unsigned crc(unsigned c, const uchar *p, size_t n)
{
	while (n--)
		c = crc_tab[(c ^ *p++) & 255] ^ c >> 8;
	return c;
}

static void be32(uchar *b, unsigned v)
{
	b[0] = v >> 24;
	b[1] = v >> 16;
	b[2] = v >> 8;
	b[3] = v;
}

static void chunk(const char *name, const uchar *p, size_t n)
{
	uchar b[8], e[4];

	be32(b, n);
	memcpy(b + 4, name, 4);
	fwrite(b, 1, 8, out);
	fwrite(p, 1, n, out);
	be32(e, ~crc(crc(~0u, b + 4, 4), p, n));
	fwrite(e, 1, 4, out);
}

static void idat(const uchar *p, size_t n)
{
	chunk("IDAT", p, n);
}

/* does nearly every pixel differ from the next? */
static int is_photo(const struct pic *p)
{
	long n = 0, diff = 0;
	int y, x, step = p->h / 40 + 1;

	for (y = 0; y < p->h; y += step) {
		const uchar *s = p->px + (size_t)y * p->w * p->bpp;
		for (x = 1; x < p->w; x++, s += p->bpp, n++)
			diff += memcmp(s, s + p->bpp, p->bpp) != 0;
	}
	return diff * 3 > n;
}

static int write_png(const struct pic *p)
{
	static const uchar sig[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
	size_t n = (size_t)p->w * p->bpp, i;
	int y, k, photo = is_photo(p);
	uchar h[13], *row;

	row = malloc(n + 1);
	if (!row)
		return 0;
	for (i = 0; i < 256; i++) {
		unsigned c = i;
		for (k = 0; k < 8; k++)
			c = c & 1 ? 0xedb88320u ^ c >> 1 : c >> 1;
		crc_tab[i] = c;
	}
	fwrite(sig, 1, 8, out);
	be32(h, p->w);
	be32(h + 4, p->h);
	h[8] = 8;
	h[9] = p->bpp == 1 ? 0 : 2;
	h[10] = h[11] = h[12] = 0;
	chunk("IHDR", h, 13);
	if (!z_start(idat)) {
		free(row);
		return 0;
	}
	z_hint(p->bpp, photo ? 0 : n + 1);
	/* a photo's rows as the difference to the pixel before, which are
	 * small numbers; a drawing's as they are, which repeat more */
	for (y = 0; y < p->h; y++) {
		const uchar *s = p->px + y * n;
		row[0] = photo;
		if (photo) {
			const uchar *t = s - p->bpp;
			memcpy(row + 1, s, p->bpp);
			for (i = p->bpp; i + 4 <= n; i += 4) {
				/* four subtractions in one */
				unsigned a, b;
				memcpy(&a, s + i, 4);
				memcpy(&b, t + i, 4);
				a = ((a | 0x80808080) - (b & 0x7f7f7f7f)) ^ (~(a ^ b) & 0x80808080);
				memcpy(row + 1 + i, &a, 4);
			}
			for (; i < n; i++)
				row[i + 1] = s[i] - t[i];
		} else {
			memcpy(row + 1, s, n);
		}
		z_put(row, n + 1);
		if (!(y & 15) && !tell((int)((long)y * 100 / p->h)))
			break;
	}
	z_end();
	chunk("IEND", h, 0);
	free(row);
	return 1;
}

/* ---------- BMP ---------- */

static void le(uchar *b, unsigned v, int n)
{
	for (; n; n--, v >>= 8)
		*b++ = v;
}

static int write_bmp(const struct pic *p)
{
	size_t n = (size_t)p->w * p->bpp, pad = (4 - n % 4) % 4, i;
	unsigned at = 54 + (p->bpp == 1 ? 1024 : 0);
	uchar h[54] = { 'B', 'M' }, *row = calloc(n + 4, 1);
	int y;

	if (!row)
		return 0;
	le(h + 2, at + (n + pad) * p->h, 4);
	le(h + 10, at, 4);
	le(h + 14, 40, 4);
	le(h + 18, p->w, 4);
	le(h + 22, p->h, 4);
	le(h + 26, 1, 2);
	le(h + 28, p->bpp * 8, 2);
	le(h + 34, (n + pad) * p->h, 4);
	le(h + 38, 3780, 4);		/* 96 dots an inch */
	le(h + 42, 3780, 4);
	fwrite(h, 1, 54, out);
	if (p->bpp == 1)
		for (i = 0; i < 256; i++) {
			uchar c[4] = { i, i, i, 0 };
			fwrite(c, 1, 4, out);
		}
	for (y = p->h - 1; y >= 0; y--) {
		const uchar *s = p->px + y * n;
		if (p->bpp == 1)
			memcpy(row, s, n);
		else
			for (i = 0; i < n; i += 3) {
				row[i] = s[i + 2];
				row[i + 1] = s[i + 1];
				row[i + 2] = s[i];
			}
		fwrite(row, 1, n + pad, out);
		if (!(y & 31) && !tell((int)((long)(p->h - y) * 100 / p->h)))
			break;
	}
	free(row);
	return 1;
}

/* ---------- JPEG ---------- */

/* the standard's tables (ITU T.81, annex K): how coarse each of the 64
 * numbers of a block is kept, and the codes */
static const uchar q_std[2][64] = {
	{ 16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55,
	  14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
	  18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92,
	  49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99 },
	{ 17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
	  24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
	  99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
	  99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99 }
};
static const uchar zig[64] = {
	0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
	12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};
static const uchar dc_n[2][16] = {
	{ 0, 1, 5, 1, 1, 1, 1, 1, 1 }, { 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1 }
};
static const uchar dc_v[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const uchar ac_n[2][16] = {
	{ 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d },
	{ 0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77 }
};
static const uchar ac_v[2][162] = {
	{ 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06,
	  0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08,
	  0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72,
	  0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
	  0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45,
	  0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
	  0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75,
	  0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
	  0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3,
	  0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
	  0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9,
	  0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
	  0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4,
	  0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa },
	{ 0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41,
	  0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91,
	  0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1,
	  0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
	  0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44,
	  0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
	  0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74,
	  0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
	  0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a,
	  0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
	  0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7,
	  0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
	  0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4,
	  0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa }
};

struct code { unsigned short c; uchar n; };
static struct code dc_c[2][12], ac_c[2][256];
static uchar qt[2][64];			/* 1.., in rows */
static struct { short at, half; unsigned recip; } qz[2][64];	/* in the file's order: where it
					 * is, below what it is 0, 2^17 / (8 * q) */
static unsigned jacc;
static int jn;

static void jbits(unsigned v, int n)
{
	jacc = jacc << n | v;
	jn += n;
	while (jn >= 8) {
		int b = jacc >> (jn - 8) & 255;
		putc(b, out);
		if (b == 255)
			putc(0, out);
		jn -= 8;
	}
}

static void codes(const uchar *n, const uchar *v, struct code *c)
{
	int i, k, code = 0;

	for (i = 0; i < 16; i++, code <<= 1)
		for (k = 0; k < n[i]; k++, v++) {
			c[*v].c = code++;
			c[*v].n = i + 1;
		}
}

/* The numbers behind a block of 8 x 8 pixels (a DCT), 8 times too big:
 * the way of Loeffler, Ligtenberg and Moschytz (1989), first the rows,
 * then the columns. */
#define M(x, k)	((x) * (int)((k) * 8192 + 0.5))
static void dct(short *b)
{
	int pass, i;

	for (pass = 0; pass < 2; pass++) {
		short *p = b;
		int s = pass ? 8 : 1, dn = pass ? 15 : 11, r = 1 << (dn - 1);
		for (i = 0; i < 8; i++, p += pass ? 1 : 8) {
			int a0 = p[0] + p[7 * s], a7 = p[0] - p[7 * s];
			int a1 = p[s] + p[6 * s], a6 = p[s] - p[6 * s];
			int a2 = p[2 * s] + p[5 * s], a5 = p[2 * s] - p[5 * s];
			int a3 = p[3 * s] + p[4 * s], a4 = p[3 * s] - p[4 * s];
			int e0 = a0 + a3, e3 = a0 - a3, e1 = a1 + a2, e2 = a1 - a2;
			int z1, z2, z3, z4, z5;
			if (!(a7 | a6 | a5 | a4 | e3 | e2)) {	/* flat, often */
				p[0] = pass ? (e0 + e1 + 2) >> 2 : (e0 + e1) * 4;
				p[4 * s] = pass ? (e0 - e1 + 2) >> 2 : (e0 - e1) * 4;
				p[s] = p[2 * s] = p[3 * s] = 0;
				p[5 * s] = p[6 * s] = p[7 * s] = 0;
				continue;
			}
			if (pass) {
				p[0] = (e0 + e1 + 2) >> 2;
				p[4 * s] = (e0 - e1 + 2) >> 2;
			} else {
				p[0] = (e0 + e1) * 4;
				p[4 * s] = (e0 - e1) * 4;
			}
			z1 = M(e2 + e3, 0.541196100);
			p[2 * s] = (z1 + M(e3, 0.765366865) + r) >> dn;
			p[6 * s] = (z1 - M(e2, 1.847759065) + r) >> dn;
			z1 = a4 + a7;
			z2 = a5 + a6;
			z3 = a4 + a6;
			z4 = a5 + a7;
			z5 = M(z3 + z4, 1.175875602);
			z1 = -M(z1, 0.899976223);
			z2 = -M(z2, 2.562915447);
			z3 = z5 - M(z3, 1.961570560);
			z4 = z5 - M(z4, 0.390180644);
			p[7 * s] = (M(a4, 0.298631336) + z1 + z3 + r) >> dn;
			p[5 * s] = (M(a5, 2.053119869) + z2 + z4 + r) >> dn;
			p[3 * s] = (M(a6, 3.072711026) + z2 + z3 + r) >> dn;
			p[s] = (M(a7, 1.501321110) + z1 + z4 + r) >> dn;
		}
	}
}

static int width_of(int v)
{
	int n = 0;

	for (; v; v >>= 1)
		n++;
	return n;
}

/* one block; flat: all of it is as b[0] */
static void jblock(short *b, int t, int *dc, int flat)
{
	int i, run = 0, v, a, n;

	if (flat)
		b[0] *= 64;
	else
		dct(b);
	v = b[0];
	a = ((v < 0 ? -v : v) + qz[t][0].half) * qz[t][0].recip >> 17;
	v = v < 0 ? -a : a;
	a = v - *dc;
	*dc = v;
	n = width_of(a < 0 ? -a : a);
	jbits(dc_c[t][n].c, dc_c[t][n].n);
	if (n)
		jbits((unsigned)(a < 0 ? a - 1 : a) & ((1 << n) - 1), n);
	for (i = flat ? 64 : 1; i < 64; i++) {
		int h = qz[t][i].half;
		v = b[qz[t][i].at];
		if (v < h && v > -h)
			continue;
		a = ((v < 0 ? -v : v) + h) * qz[t][i].recip >> 17;
		for (run = i - run - 1; run > 15; run -= 16)
			jbits(ac_c[t][0xf0].c, ac_c[t][0xf0].n);
		n = width_of(a);
		jbits(ac_c[t][run << 4 | n].c, ac_c[t][run << 4 | n].n);
		jbits((v < 0 ? ~a : a) & ((1 << n) - 1), n);
		run = i;			/* the last one that wasn't 0 */
	}
	if (run != 63)
		jbits(ac_c[t][0].c, ac_c[t][0].n);
}

/* 16 x 16 pixels, rows of them n bytes apart, as four blocks of
 * brightness and two of colour. 1: they are all the same, and only the
 * first number of each block is there. */
static int to_ycc(const uchar *s, size_t n, short *b)
{
	static int yr[256], yg[256], yb[256];
	short *c = b + 256;
	int i, j;

	if (!yr[1])
		for (i = 0; i < 256; i++) {
			yr[i] = i * 77;
			yg[i] = i * 150;
			yb[i] = i * 29 + 128 - (128 << 8);
		}
	for (i = 3; i < 48 && s[i] == s[i - 3]; i++)
		;
	for (j = 1; i == 48 && j < 16 && !memcmp(s, s + j * n, 48); j++)
		;
	if (i == 48 && j == 16) {
		b[0] = b[64] = b[128] = b[192] = (yr[s[0]] + yg[s[1]] + yb[s[2]]) >> 8;
		c[0] = (s[2] * 128 - s[0] * 43 - s[1] * 85 + 128) >> 8;
		c[64] = (s[0] * 128 - s[1] * 107 - s[2] * 21 + 128) >> 8;
		return 1;
	}
	for (j = 0; j < 8; j++, s += 2 * n - 48) {
		short *y = b + (j >> 2) * 128 + (j & 3) * 16;
		for (i = 0; i < 8; i++, s += 6, y += 2, c++) {
			const uchar *t = s + n;
			int R, G, B, r, g, v;
			if (i == 4)
				y += 56;
			r = s[0], g = s[1], v = s[2];
			R = r, G = g, B = v;
			y[0] = (yr[r] + yg[g] + yb[v]) >> 8;
			r = s[3], g = s[4], v = s[5];
			R += r, G += g, B += v;
			y[1] = (yr[r] + yg[g] + yb[v]) >> 8;
			r = t[0], g = t[1], v = t[2];
			R += r, G += g, B += v;
			y[8] = (yr[r] + yg[g] + yb[v]) >> 8;
			r = t[3], g = t[4], v = t[5];
			R += r, G += g, B += v;
			y[9] = (yr[r] + yg[g] + yb[v]) >> 8;
			/* four pixels' colour together */
			c[0] = (B * 128 - R * 43 - G * 85 + 512) >> 10;
			c[64] = (R * 128 - G * 107 - B * 21 + 512) >> 10;
		}
	}
	return 0;
}

static void mark(int m, int len)
{
	putc(255, out);
	putc(m, out);
	if (len) {
		putc(len >> 8, out);
		putc(len & 255, out);
	}
}

static int write_jpeg(const struct pic *p)
{
	enum { QUALITY = 90 };
	static const uchar app0[14] = "JFIF\0\1\1\1\0\140\0\140";
	int nc = p->bpp, m = nc == 1 ? 8 : 16;	/* one block, or 2 x 2 and 1 + 1 */
	int x, y, i, k, j, dc[3] = { 0, 0, 0 };
	static short b[6 * 64];		/* four of brightness, two of colour */

	mark(0xd8, 0);
	mark(0xe0, 16);
	fwrite(app0, 1, 14, out);
	for (k = 0; k < (nc == 1 ? 1 : 2); k++) {
		mark(0xdb, 67);
		putc(k, out);
		for (i = 0; i < 64; i++) {
			int q = (q_std[k][i] * (200 - 2 * QUALITY) + 50) / 100;
			if (q < 1) q = 1;
			qt[k][i] = q;
		}
		for (i = 0; i < 64; i++) {
			int q = qt[k][zig[i]];
			qz[k][i].at = zig[i];
			qz[k][i].half = q * 4;
			/* (a + 4q) / 8q as a product; a + 4q < 2^15 */
			qz[k][i].recip = ((1 << 17) + 8 * q - 1) / (8 * q);
			putc(q, out);
		}
	}
	mark(0xc0, 8 + 3 * nc);
	putc(8, out);
	putc(p->h >> 8, out);
	putc(p->h & 255, out);
	putc(p->w >> 8, out);
	putc(p->w & 255, out);
	putc(nc, out);
	for (i = 0; i < nc; i++) {
		putc(i + 1, out);
		putc(nc == 3 && !i ? 0x22 : 0x11, out);
		putc(i > 0, out);
	}
	for (k = 0; k < (nc == 1 ? 1 : 2); k++) {
		mark(0xc4, 19 + 12);
		putc(k, out);
		fwrite(dc_n[k], 1, 16, out);
		fwrite(dc_v, 1, 12, out);
		mark(0xc4, 19 + 162);
		putc(16 + k, out);
		fwrite(ac_n[k], 1, 16, out);
		fwrite(ac_v[k], 1, 162, out);
		codes(dc_n[k], dc_v, dc_c[k]);
		codes(ac_n[k], ac_v[k], ac_c[k]);
	}
	mark(0xda, 6 + 2 * nc);
	putc(nc, out);
	for (i = 0; i < nc; i++) {
		putc(i + 1, out);
		putc(i ? 0x11 : 0, out);
	}
	putc(0, out);
	putc(63, out);
	putc(0, out);
	jacc = jn = 0;
	for (y = 0; y < p->h; y += m) {
		for (x = 0; x < p->w; x += m) {
			static uchar edge[16 * 16 * 3];
			const uchar *s = p->px + ((size_t)y * p->w + x) * nc;
			size_t n = (size_t)p->w * nc;
			int flat;
			if (x + m > p->w || y + m > p->h) {
				/* over the edge: its last pixels again */
				for (j = 0; j < m; j++)
					for (i = 0; i < m; i++) {
						int ex = x + i < p->w ? i : p->w - 1 - x;
						int ey = y + j < p->h ? j : p->h - 1 - y;
						for (k = 0; k < nc; k++)
							edge[(j * m + i) * nc + k] =
								s[ey * n + ex * nc + k];
					}
				s = edge;
				n = m * nc;
			}
			if (nc == 1) {
				for (flat = 1, j = 0; j < 8; j++, s += n)
					for (i = 0; i < 8; i++) {
						b[j * 8 + i] = s[i] - 128;
						flat &= b[j * 8 + i] == b[0];
					}
				jblock(b, 0, &dc[0], flat);
				continue;
			}
			flat = to_ycc(s, n, b);
			for (k = 0; k < 4; k++)
				jblock(b + k * 64, 0, &dc[0], flat);
			jblock(b + 256, 1, &dc[1], flat);
			jblock(b + 320, 1, &dc[2], flat);
		}
		if (!tell((int)((long)y * 100 / p->h)))
			break;
	}
	if (jn)
		jbits((1 << (8 - jn)) - 1, 8 - jn);
	mark(0xd9, 0);
	return 1;
}

int pic_write(const char *file, int type, const struct pic *p, char *err, size_t errlen,
	      int (*progress)(int percent))
{
	char part[600];
	struct stat st;
	int ok, had = stat(file, &st) == 0;

	tell_f = progress;
	stopped = 0;
	err[0] = 0;
	snprintf(part, sizeof(part), "%s.part", file);
	out = fopen(part, "wb");
	if (!out) {
		snprintf(err, errlen, "It can't be saved there: %s.", strerror(errno));
		return 0;
	}
	setvbuf(out, NULL, _IOFBF, 16384);
	errno = 0;
	ok = type == T_JPEG ? write_jpeg(p) : type == T_BMP ? write_bmp(p) : write_png(p);
	if (!ok)
		errno = ENOMEM;
	if (ferror(out) || stopped)
		ok = 0;
	if (fclose(out))
		ok = 0;
	if (ok && had)
		chmod(part, st.st_mode & 0777);
	if (ok && rename(part, file) < 0)
		ok = 0;
	if (!ok) {
		int e = errno;
		unlink(part);
		if (!stopped)
			snprintf(err, errlen, "It couldn't be saved: %s.",
				 e ? strerror(e) : "is the card full?");
	}
	return ok;
}
