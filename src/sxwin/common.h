/*
 * common.h: what the server and the library both need: the 16 colours
 * and the two fonts.
 *
 * Colours: the screen shows 16 colours, the Windows 16 colour palette in
 * VGA order (sxwin loads it into the VGA's colour table). A GR_COLOR is
 * shown as the nearest of them; the SX-ELKS programs only use these 16
 * (components 0, 128, 192, 255), so they look as they were meant to.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXWIN_COMMON_H
#define SXWIN_COMMON_H

#include <stdint.h>

static const unsigned char sx_palette[16][3] = {
	{   0,   0,   0 }, {   0,   0, 128 }, {   0, 128,   0 }, {   0, 128, 128 },
	{ 128,   0,   0 }, { 128,   0, 128 }, { 128, 128,   0 }, { 192, 192, 192 },
	{ 128, 128, 128 }, {   0,   0, 255 }, {   0, 255,   0 }, {   0, 255, 255 },
	{ 255,   0,   0 }, { 255,   0, 255 }, { 255, 255,   0 }, { 255, 255, 255 },
};

/* nearest palette entry to a 0xAABBGGRR colour */
static inline int sx_pixel(uint32_t c)
{
	int r = c & 0xFF, g = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF;
	int i, best = 0;
	long bd = 1L << 30;

	/*
	 * SX-ELKS programs call colour 6 (128, 64, 0), the EGA's brown,
	 * which is as near maroon as olive: it is colour 6 here too.
	 */
	if (r == 128 && g == 64 && b == 0)
		return 6;
	for (i = 0; i < 16; i++) {
		long dr = r - sx_palette[i][0];
		long dg = g - sx_palette[i][1];
		long db = b - sx_palette[i][2];
		long d = dr * dr + dg * dg + db * db;
		if (d < bd) {
			bd = d;
			best = i;
		}
	}
	return best;
}

static inline uint32_t sx_color(int pixel)
{
	const unsigned char *p = sx_palette[pixel & 15];

	return 0xFF000000u | p[0] | (p[1] << 8) | ((uint32_t)p[2] << 16);
}

/* a bitmap font: one 16-bit word per glyph row, leftmost pixel in bit 15 */
struct sxfont {
	const char *name;
	int maxwidth, height, ascent, firstchar, size;
	const unsigned short *bits;
	const unsigned char *width;	/* 0: all maxwidth */
};

#include "fonts.h"

/* font numbers in requests: System, SystemFixed, SystemBold, Fixed8x16 */
#define SX_NFONTS	4
static const struct sxfont *const sx_fonts[SX_NFONTS] = {
	&font_sans, &font_fixed, &font_bold, &font_fixed16
};

static inline const struct sxfont *sx_font(int i)
{
	return sx_fonts[i >= 0 && i < SX_NFONTS ? i : 0];
}

static inline int sx_glyph(const struct sxfont *f, int ch)
{
	ch &= 0xFF;
	if (ch < f->firstchar || ch >= f->firstchar + f->size)
		ch = f->firstchar;
	return ch - f->firstchar;
}

static inline int sx_charwidth(const struct sxfont *f, int ch)
{
	int g = sx_glyph(f, ch);

	return f->width ? f->width[g] : f->maxwidth;
}

static inline int sx_textwidth(const struct sxfont *f, const char *s, int n)
{
	int w = 0;

	if (!f->width)
		return n > 0 ? n * f->maxwidth : 0;
	while (n-- > 0)
		w += sx_charwidth(f, (unsigned char)*s++);
	return w;
}

#endif
