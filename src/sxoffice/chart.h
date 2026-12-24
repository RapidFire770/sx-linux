/*
 * chart.h - drawing charts (chart.c), on the screen and into a PDF.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef CHART_H
#define CHART_H

#include "sheet.h"

/* where the lines and letters go. All lengths are twips from the chart's top
 * left corner; what is drawn later lies over what was drawn before. */
struct pen {
	void (*box)(int x, int y, int w, int h, int rgb);
	void (*line)(int x0, int y0, int x1, int y1, int wide, int rgb);
	void (*shape)(const int *x, const int *y, int n, int rgb);	/* no hollows */
	int (*wide)(const u16 *s, int n, int size, int bold);
	/* x, y: the left end of the letters' foot */
	void (*text)(const u16 *s, int n, int x, int y, int size, int bold, int rgb);
};
void chart_draw(const struct chart *c, const struct pen *p, int w, int h);
u32 chart_sum(const struct chart *c);	/* over all that decides its look */
/* into the window: pixels */
void chart_screen(const struct chart *c, int x, int y, int w, int h, int dpi);

#endif
