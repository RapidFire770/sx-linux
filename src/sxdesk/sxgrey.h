/*
 * sxgrey.h - grey pictures on the 16-colour screen, for the small page
 * pictures the store server sends: Scan's preview of a scanned page and
 * Print's preview of the pages to print. The server sends a PGM (one
 * byte a pixel, 0 black .. 255 white); grey_pgm() turns it into the four
 * greys the screen has (black, dark grey, light grey, white) with a 4x4
 * ordered dither, and grey_draw() draws them with one GrBitmap per grey
 * per 16 rows, so each pixel is drawn once, in its colour.
 */
#ifndef SXGREY_H
#define SXGREY_H

#define GREY_MAXW	640		/* widest picture grey_draw() takes */

static const GR_COLOR grey_cols[4] = {
	GR_RGB(0, 0, 0), GR_RGB(128, 128, 128), GR_RGB(192, 192, 192),
	GR_RGB(255, 255, 255)
};

/* a 4x4 ordered dither between the four greys the screen has */
static const unsigned char grey_bayer[16] = {
	0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5
};

static int grey_level(int g, int x, int y)
{
	static const int lv[4] = { 0, 128, 192, 255 };
	int lo = g < 128 ? 0 : g < 192 ? 1 : 2;

	return (g - lv[lo]) * 16 / (lv[lo + 1] - lv[lo]) >
	       grey_bayer[(y & 3) * 4 + (x & 3)] ? lo + 1 : lo;
}

/*
 * The PGM of len bytes in buf into pix[] as levels 0-3, if it is at most
 * maxw x maxh; 0 and its size in *w, *h, or -1.
 */
static __attribute__((unused)) int grey_pgm(const char *buf, int len,
	unsigned char *pix, int maxw, int maxh, int *w, int *h)
{
	const char *p, *end = buf + len;
	int max, x, y;

	if (len < 8 || sscanf(buf, "P5 %d %d %d", w, h, &max) != 3 || *w < 1 ||
	    *h < 1 || *w > maxw || *h > maxh || *w > GREY_MAXW)
		return -1;
	/* the pixels start after the third number and one space */
	p = buf + 2;
	for (x = 0; x < 3; x++) {
		while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t'))
			p++;
		while (p < end && *p >= '0' && *p <= '9')
			p++;
	}
	p++;
	if (p + (long)*w * *h > end)
		return -1;
	for (y = 0; y < *h; y++)
		for (x = 0; x < *w; x++)
			pix[y * *w + x] = grey_level((unsigned char)p[y * *w + x], x, y);
	return 0;
}

/* w x h levels from pix[] at (x0, y0) */
static __attribute__((unused)) void grey_draw(GR_WINDOW_ID wid, GR_GC_ID g,
	int x0, int y0, const unsigned char *pix, int w, int h)
{
	static GR_BITMAP bits[16 * ((GREY_MAXW + 15) / 16)];
	int words = (w + 15) / 16, y, r, c, x, any;

	for (y = 0; y < h; y += 16) {
		int rows = h - y < 16 ? h - y : 16;

		for (c = 0; c < 4; c++) {
			memset(bits, 0, sizeof(bits));
			any = 0;
			for (r = 0; r < rows; r++)
				for (x = 0; x < w; x++)
					if (pix[(y + r) * w + x] == c) {
						bits[r * words + x / 16] |= 0x8000 >> (x & 15);
						any = 1;
					}
			if (!any)
				continue;
			GrSetGCForeground(g, grey_cols[c]);
			GrBitmap(wid, g, x0, y0 + y, w, rows, bits);
		}
	}
}

#endif
