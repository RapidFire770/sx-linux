/*
 * fit.h - puts the strokes of a small letter on whole pixels, for font.c.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef FIT_H
#define FIT_H

struct point { short x, y, on; };

struct knot { int from, to; };		/* font units; 1/256 pixel */
#define MAXKNOT	48
struct fit {
	struct knot k[MAXKNOT];		/* from left to right, or from below */
	int n;
	int mul;			/* 1/256 pixels to a unit, times 65536 */
};
/* a height that every letter of the font keeps: from and what is up to
 * round past it come to to */
struct zone { int from, round, to; };

/* what is above top doesn't count from side to side: accents */
void fit_start(int upem, int top);
void fit_add(const struct point *t, int n);	/* an outline of the letter */
/* The letter's strokes: from side to side (up 0) or from below to the top (1).
 * std: how wide the font's strokes are, fit_stroke() of an o. */
void fit_knots(struct fit *f, int up, int mul, const struct zone *z, int nz, int std, int heavy);
int fit_stroke(int up);
int fit_at(const struct fit *f, int v);

#endif
