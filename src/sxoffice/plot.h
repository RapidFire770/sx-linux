/*
 * plot.h - charts on slides (plot.c). A chart becomes shapes that belong
 * together: what draws, turns, saves and prints shapes does so with charts.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef PLOT_H
#define PLOT_H

#include "deck.h"

enum { PL_COLUMN, PL_BAR, PL_LINE, PL_AREA, PL_PIE, PL_XY, NPLOT };
extern const char *const plot_names[NPLOT];
#define PL_MOST	200			/* series times points */

struct plot {
	uchar kind;
	uchar stacked;			/* 2: each stack is 100 percent */
	uchar legend;
	uchar numbers;			/* at each point; 2: percent, of a pie */
	uchar percent;			/* the numbers are shown so */
	uchar by_point;			/* rgb is: always for a pie */
	uchar hollow;			/* a pie with a hole */
	uchar joined;			/* points by x and y: with lines */
	uchar dots;			/* a line with a dot at each point */
	int ns, np;
	double *v;			/* [series * np + point]; NAN: none */
	double *x;			/* the same, for PL_XY; or NULL */
	char **name;			/* of each series; may be NULL */
	char **cat;			/* of each point; may be NULL */
	int *rgb;			/* of each series, or point */
	char *title;			/* or NULL */
	int font, text;			/* of the letters: in fonts[], and their colour */
	int size;			/* half points; 0: as it fits */
};
struct plot *plot_new(int kind, int ns, int np);
void plot_free(struct plot *p);
void plot_bigger(struct plot *p, int ns, int np);	/* at least so many */
/* gives the shapes to put, one after the other, the first one lowest */
void plot_shapes(const struct plot *p, int x, int y, int w, int h, void (*put)(struct shape *s));

struct plot *odf_plot(const char *folder);	/* a chart in odf_zip, or NULL (odfplot.c) */

#endif
