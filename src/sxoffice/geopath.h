/*
 * geopath.h - outlines as files describe them (geopath.c).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef GEOPATH_H
#define GEOPATH_H

#include "deck.h"

/* the shape with this name in a file, or -1; m: the numbers the file gives for
 * it, from which adj comes */
int geo_named(const char *name, const double *m, int n, int *adj);
int geo_exact(const char *name);	/* 0: it only looks like that one */

/* a shape of LibreOffice's: a path of numbers and names of formulas */
struct formula_of {
	char *name, *text;
	double value;
	int done;
};
struct enhanced {
	const char *path;
	double vx, vy, vw, vh;		/* the box that its numbers are in; 0: lw x lh */
	double lw, lh;			/* its real size, 1/100 mm */
	struct formula_of *f;
	int nf;
	const double *m;		/* the numbers $0, $1, ... */
	int nm;
};
/* these give an outline in PATH x PATH, or NULL */
struct path *path_enhanced(const struct enhanced *e);
void enhanced_area(const struct enhanced *e, const char *s, double *r);	/* four numbers */
struct path *path_svg(const char *s, double x, double y, double w, double h);
struct path *path_points(const char *s, double x, double y, double w, double h, int closed);

/* piece by piece: M, L, C, Q as in SVG, A radii and angles, Z */
void path_start(double w, double h);
void path_to(int kind, const double *a);
struct path *path_done(void);

/* one of PowerPoint's shapes by its name (preset.c), or NULL */
struct path *path_preset(const char *name, const double *m, int n, double w, double h);

#endif
