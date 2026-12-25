/*
 * place.h - where the letters of a line stand on the screen, in whole
 * pixels: for the Word Processor's window and for slides.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef PLACE_H
#define PLACE_H

#include "doc.h"

extern int px_mul;			/* from PT to pixels, times 2^28 */
extern int text_x;			/* where the text's left edge is */

static inline int px(int u)
{
	return (int)(((long long)u * px_mul + (1 << 27)) >> 28);
}

/* A line's height, rounded down: wherever it stands, it doesn't reach into the
 * row where the next one begins, and it is the same after it moved. */
static inline int down(int u)
{
	return (int)((long long)u * px_mul >> 28);
}

/* so many pixels high are letters of this size (half points) */
static inline int ppem_of(int size)
{
	return (int)(((long long)size * (PT / 2) * px_mul + (1 << 27) + (1 << 18)) >> 28);
}

struct ink {
	short x;
	uchar colour;			/* of the 16, or SELECTED */
	uchar quarter;			/* of a pixel, to the right of x */
	uchar back;			/* the ground, one of the 16, or NO_BACK */
	u16 c;				/* low half of a letter past 0xFFFF: see hi */
	u16 hi;
	short foot;
	struct pixfont *f;
};
#define SELECTED	16
#define NO_BACK		255		/* the paper's, or the cell's */
#define MAXINK		(MAXLINE + 70)
extern struct ink ink[MAXINK];
extern int ninks;

struct placed {				/* the line that is worked out */
	struct para *p;
	int x0;				/* its column's left edge */
	int top, high, foot;
	int from, n;
	int sel0, sel1;			/* letters of the paragraph */
	int place[MAXLINE + 2];		/* where each letter begins */
	int draw;
	int grounds;			/* something was drawn under it */
	int fixed;			/* it fills its column */
	int end;			/* where it ends on the screen */
};
extern struct placed ln;

static inline void ink_glyph(const struct ink *o, struct glyph *g)
{
	pix_glyph_at(o->f, o->c | o->hi << 16, o->quarter, g);
}

/* Works out line l of paragraph i: ln.place, and with draw the letters in
 * ink[]. x is its column's left edge (PT), top a pixel; from a to b is
 * selected, when they aren't the same. */
void place_line(struct story *s, int i, int l, int x, int top, int draw,
		struct pos a, struct pos b);

#endif
