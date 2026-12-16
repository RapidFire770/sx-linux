/*
 * sxpaint.h - repaint only what an exposure uncovered.
 *
 * When a menu, a dialog or another window goes away, Nano-X sends the
 * window one exposure event for each uncovered piece. Painting the whole
 * window for each piece was slow on the Book386. Instead the pieces are
 * collected (expose_add) and, once no more events come for a moment,
 * painted together (expose_paint): the draw functions skip the parts
 * outside the collected area (in_paint). At other times the area is the
 * whole window, so in_paint is always true.
 */
#ifndef SXPAINT_H
#define SXPAINT_H

#define PAINT_ALL	30000
static int pa_x0 = -PAINT_ALL, pa_y0 = -PAINT_ALL;	/* the area being painted */
static int pa_x1 = PAINT_ALL, pa_y1 = PAINT_ALL;
static int ex_on, ex_x0, ex_y0, ex_x1, ex_y1;		/* exposures waiting */
#define EXPOSE_WAIT	20L	/* ms with no event before painting them */

/* is any of this rectangle in the area being painted */
static int in_paint(int x, int y, int w, int h)
{
	return x < pa_x1 && x + w > pa_x0 && y < pa_y1 && y + h > pa_y0;
}

static void expose_add(GR_EVENT_EXPOSURE *e)
{
	int x1 = e->x + e->width, y1 = e->y + e->height;

	if (!ex_on) {
		ex_on = 1;
		ex_x0 = e->x;
		ex_y0 = e->y;
		ex_x1 = x1;
		ex_y1 = y1;
		return;
	}
	if (e->x < ex_x0) ex_x0 = e->x;
	if (e->y < ex_y0) ex_y0 = e->y;
	if (x1 > ex_x1) ex_x1 = x1;
	if (y1 > ex_y1) ex_y1 = y1;
}

/* paint the waiting exposures with draw, then paint everything again */
static void expose_paint(void (*draw)(void))
{
	if (!ex_on)
		return;
	ex_on = 0;
	pa_x0 = ex_x0;
	pa_y0 = ex_y0;
	pa_x1 = ex_x1;
	pa_y1 = ex_y1;
	draw();
	pa_x0 = pa_y0 = -PAINT_ALL;
	pa_x1 = pa_y1 = PAINT_ALL;
}

#endif
