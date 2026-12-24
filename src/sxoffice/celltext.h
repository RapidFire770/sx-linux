/*
 * celltext.h - what a cell shows: its letters, cut into lines, for the window
 * (gridv.c) and for paper (paper.c).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef CELLTEXT_H
#define CELLTEXT_H

#include "sheet.h"

#define CT_MAX	2000			/* letters of a cell that are shown */
#define CT_LINES 200

enum { CT_NONE, CT_TEXT, CT_NUMBER, CT_WORD };	/* CT_WORD: TRUE, #N/A */
struct celltext {
	int kind;
	int align;			/* H_LEFT, H_CENTRE or H_RIGHT */
	int colour;			/* or NO_COLOUR */
	const struct xf *x;
	int family, style;		/* of the letters: pix_get(), face_get() */
	u16 s[CT_MAX + 1];
	int n;
	int breaks;			/* there are ends of lines in it */
	struct { int from, n; } line[CT_LINES];
	int lines;
	int general;			/* a number that may lose digits */
	double v;
};
extern struct celltext ct;

/* fills ct, in one line; what it returns is ct.kind */
int ct_get(const struct sheet *s, int row, int col);
/* A text goes into lines that are no wider than this (PT): at the ends of
 * lines in it, and between words if the cell wraps. */
void ct_lines(int width);
/* A number in this room: with fewer digits, or as ###. wide() says how wide a
 * letter is. */
void ct_fit(int room, int (*wide)(int c));
/* how high the cell would be, twips; width: its own, or its merged area's */
int ct_high(const struct sheet *s, int row, int col, int width);
/* and how wide */
int ct_wide(const struct sheet *s, int row, int col);
#define CT_PAD	30			/* twips beside the letters */
#define CT_INDENT 150			/* a step of indent */

#endif
