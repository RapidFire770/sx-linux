/*
 * sxscroll.h - a Win95 vertical scroll bar for the SX-ELKS programs'
 * lists (the Store; Files and Settings still have their own copies).
 *
 * The program keeps the list's first shown row (top) and calls these with
 * a struct sbar describing the bar: where it is, how many rows the list
 * has and how many show. The arrows move one row, a click in the track
 * above or below the thumb moves a page, and the thumb can be dragged.
 * Holding an arrow or the track repeats: the program waits with a timeout
 * while sb_rep is not 0 and calls its scroll function again each time.
 *
 * Include it after nano-X.h and after the program's drawing helpers:
 *   fill(win, colour, x, y, w, h), raised(win, x, y, w, h),
 *   line(win, colour, x0, y0, x1, y1), C_FACE and C_BLACK.
 */
#ifndef SXSCROLL_H
#define SXSCROLL_H

#define SB_W		16		/* the bar's width, and an arrow's height */
#define SB_TRACK	GR_RGB(255, 255, 255)	/* white, so the grey thumb shows */

struct sbar {
	int x, y, h;		/* where it is; it is SB_W wide */
	int n;			/* rows in the list */
	int shown;		/* rows that fit */
	int top;		/* first row shown */
};

/* what a click hit */
#define SB_NONE		0
#define SB_UP		1
#define SB_DOWN		2
#define SB_PGUP		3
#define SB_PGDN		4
#define SB_THUMB	5

static int sb_rep;		/* rows to move each repeat, 0 = nothing held */
static int sb_drag = -1;	/* thumb dragged: where in it the mouse is */

/* the thumb's place and size; 0 if everything fits (no thumb) */
static int sb_thumb(const struct sbar *b, int *ty, int *th)
{
	int track = b->h - 2 * SB_W;

	if (b->n <= b->shown || track < 8)
		return 0;
	*th = (long)track * b->shown / b->n;
	if (*th < 8)
		*th = 8;
	*ty = b->y + SB_W + (long)(track - *th) * b->top / (b->n - b->shown);
	return 1;
}

static void sb_draw(GR_WINDOW_ID w, const struct sbar *b)
{
	int cx = b->x + SB_W / 2 - 1, k, ty, th;

	fill(w, SB_TRACK, b->x, b->y, SB_W, b->h);
	raised(w, b->x, b->y, SB_W, SB_W);
	raised(w, b->x, b->y + b->h - SB_W, SB_W, SB_W);
	for (k = 0; k < 4; k++) {
		line(w, C_BLACK, cx - k, b->y + 6 + k, cx + k, b->y + 6 + k);
		line(w, C_BLACK, cx - k, b->y + b->h - 7 - k, cx + k, b->y + b->h - 7 - k);
	}
	if (sb_thumb(b, &ty, &th)) {
		fill(w, C_FACE, b->x, ty, SB_W, th);
		raised(w, b->x, ty, SB_W, th);
	}
}

static int sb_hit(const struct sbar *b, int x, int y)
{
	int ty, th;

	if (x < b->x || x >= b->x + SB_W || y < b->y || y >= b->y + b->h)
		return SB_NONE;
	if (y < b->y + SB_W)
		return SB_UP;
	if (y >= b->y + b->h - SB_W)
		return SB_DOWN;
	if (!sb_thumb(b, &ty, &th))
		return SB_NONE;
	if (y < ty)
		return SB_PGUP;
	if (y >= ty + th)
		return SB_PGDN;
	return SB_THUMB;
}

/*
 * A button press at x, y: returns the rows to scroll by (0 for none, or
 * when the thumb was caught: sb_drag is then set). Arrows and the track
 * repeat while held (sb_rep).
 */
static int sb_press(const struct sbar *b, int x, int y)
{
	int ty, th, hit = sb_hit(b, x, y);

	sb_rep = 0;
	switch (hit) {
	case SB_UP:	sb_rep = -1; break;
	case SB_DOWN:	sb_rep = 1; break;
	case SB_PGUP:	sb_rep = -b->shown; break;
	case SB_PGDN:	sb_rep = b->shown; break;
	case SB_THUMB:
		sb_thumb(b, &ty, &th);
		sb_drag = y - ty;
		break;
	}
	return sb_rep;
}

/* the thumb dragged to mouse y: the new top row */
static int sb_drag_top(const struct sbar *b, int y)
{
	int ty, th, track = b->h - 2 * SB_W;

	if (!sb_thumb(b, &ty, &th) || track - th <= 0)
		return b->top;
	return (long)(y - sb_drag - b->y - SB_W) * (b->n - b->shown) / (track - th);
}

#endif
