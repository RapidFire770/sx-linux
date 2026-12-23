/*
 * sxpan.h - a picture bigger than its window: moving it around, with the
 * small overview box in the bottom right corner (the whole picture in
 * white, the part in view as an outline). The Image Viewer, the PDF Reader
 * and whatever else shows a big picture use the same code, so it works the
 * same in all of them.
 *
 * The view is the window under the tool bar (TB_H). It is kept as one
 * colour number a pixel (fb) and sent with GrArea; when the picture moves,
 * what stays is copied on the screen and only the new edges are drawn.
 *
 * The program has sxbar.h (or sxdraw.h and TB_H), and gives these:
 *
 *   disp_w(), disp_h()       the picture's size at this zoom
 *   render(x0, y0, x1, y1)   draw that part of the view into fb
 *   pan_shape(&w, &h)        the picture's proportions
 *   pan_ready()              there is a picture, and it is on the screen
 *
 * and before including this, if it wants more room than none under the
 * picture's end or right of it: PAN_BELOW and PAN_RIGHT, in pixels. With
 * PAN_CORNER a picture smaller than the view sits in its top left corner,
 * not in its middle.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXPAN_H
#define SXPAN_H

#ifndef PAN_BELOW
#define PAN_BELOW	0
#endif
#ifndef PAN_RIGHT
#define PAN_RIGHT	0
#endif

#define PAN_BG		8		/* around the picture: dark grey */
#define OV_SIZE		96		/* the overview: its longer side */
#define OV_PAD		6		/* and the panel around it */
#define JUMP_ROWS	32		/* a view drawn anew is shown in such bands */
#define C_OUTLINE	GR_RGB(0, 0, 255)

static long disp_w(void);
static long disp_h(void);
static void render(int x0, int y0, int x1, int y1);
static void pan_shape(int *w, int *h);
static int pan_ready(void);

static long px, py;		/* the view's corner in the zoomed picture */
static int vw, vh;		/* the view: under the tool bar */
static unsigned char *fb;	/* vw x vh colour numbers */

/* the overview, in the view's bottom right corner */
static int ov_on;		/* the picture doesn't fit the view */
static int ov_x, ov_y;		/* the panel's corner in the view */
static int ov_w, ov_h;		/* the white picture's size in it */
static int ov_rx, ov_ry, ov_rw, ov_rh;	/* the outline as last drawn */
static int ov_drag;		/* the outline is dragged; the view waits */
static long ov_px, ov_py;	/* where it would take the view's corner */

/* one side of it: where a view of v pixels may be on d of them, with room
 * for more pixels after the end */
static long clamp_side(long p, long d, int v, int more)
{
#ifdef PAN_CORNER
	long most = d - v + more > 0 ? d - v + more : 0;
#else
	long most = d - v + more;

	if (d <= v)
		return -(v - d) / 2;
#endif
	return p < 0 ? 0 : p > most ? most : p;
}

/* keep a corner in bounds; a picture smaller than the view sits in its
 * middle */
static void clamp_corner(long *x, long *y)
{
	*x = clamp_side(*x, disp_w(), vw, PAN_RIGHT);
	*y = clamp_side(*y, disp_h(), vh, PAN_BELOW);
}

static void clamp_pan(void)
{
	clamp_corner(&px, &py);
}

/* the view's size: w x h under the tool bar; 0 when there is no memory */
static int pan_size(int w, int h)
{
	vw = w;
	vh = h < 1 ? 1 : h;
	free(fb);
	fb = malloc((size_t)vw * vh);
	return fb != NULL;
}

/* ---------- the overview ---------- */

/* does the picture need one, and how big: after a new zoom, view size or
 * picture. A view with little room keeps all of it for the picture. */
static void ov_layout(void)
{
	long dw = disp_w(), dh = disp_h();
	int img_w, img_h;

	ov_on = 0;
	if (dw <= vw && dh <= vh)
		return;
	pan_shape(&img_w, &img_h);
	if (img_w >= img_h) {
		ov_w = OV_SIZE;
		ov_h = (int)((double)OV_SIZE * img_h / img_w + 0.5);
	} else {
		ov_h = OV_SIZE;
		ov_w = (int)((double)OV_SIZE * img_w / img_h + 0.5);
	}
	if (ov_w < 8) ov_w = 8;
	if (ov_h < 8) ov_h = 8;
	ov_x = vw - ov_w - 2 * OV_PAD;
	ov_y = vh - ov_h - 2 * OV_PAD;
	ov_on = ov_x >= vw / 2 && ov_y >= vh / 4;
}

/* one side of the outline: where a view of v pixels at p of d is on a
 * white side of o pixels */
static void ov_side(long p, int v, long d, int o, int *at, int *len)
{
	if (p < 0)
		p = 0;
	if (v > d)
		v = d;
	*len = (int)((double)v * o / d + 0.5);
	if (*len < 4)
		*len = 4;
	*at = (int)((double)p * o / d + 0.5);
	if (*at > o - *len)
		*at = o - *len;
}

/* the outline in colour col where it was last drawn */
static void ov_outline(GR_COLOR col)
{
	int x = ov_x + OV_PAD + ov_rx, y = TB_H + ov_y + OV_PAD + ov_ry;

	fill(col, x, y, ov_rw, 1);
	fill(col, x, y + ov_rh - 1, ov_rw, 1);
	fill(col, x, y + 1, 1, ov_rh - 2);
	fill(col, x + ov_rw - 1, y + 1, 1, ov_rh - 2);
}

/* the outline to where the view is now, or where a drag would take it */
static void ov_place(void)
{
	ov_side(ov_drag ? ov_px : px, vw, disp_w(), ov_w, &ov_rx, &ov_rw);
	ov_side(ov_drag ? ov_py : py, vh, disp_h(), ov_h, &ov_ry, &ov_rh);
}

static void ov_draw(void)
{
	int x = ov_x, y = TB_H + ov_y, w = ov_w + 2 * OV_PAD, h = ov_h + 2 * OV_PAD;

	box3d(x, y, w, h, C_WHITE, C_BLACK);
	fill(C_FACE, x + 1, y + 1, w - 2, OV_PAD - 2);
	fill(C_FACE, x + 1, y + h - OV_PAD + 1, w - 2, OV_PAD - 2);
	fill(C_FACE, x + 1, y + OV_PAD - 1, OV_PAD - 2, ov_h + 2);
	fill(C_FACE, x + w - OV_PAD + 1, y + OV_PAD - 1, OV_PAD - 2, ov_h + 2);
	box3d(x + OV_PAD - 1, y + OV_PAD - 1, ov_w + 2, ov_h + 2, C_DKGRAY, C_WHITE);
	fill(C_WHITE, x + OV_PAD, y + OV_PAD, ov_w, ov_h);
	ov_place();
	ov_outline(C_OUTLINE);
}

/* the view or the drag moved: only the outline changes */
static void ov_move(void)
{
	int x = ov_rx, y = ov_ry;

	if (!ov_on)
		return;
	ov_place();
	if (x == ov_rx && y == ov_ry)
		return;
	{
		int nx = ov_rx, ny = ov_ry;
		ov_rx = x;
		ov_ry = y;
		ov_outline(C_WHITE);
		ov_rx = nx;
		ov_ry = ny;
	}
	ov_outline(C_OUTLINE);
}

/* is this view point on the overview? */
static int ov_hit(int x, int y)
{
	return ov_on && pan_ready() && x >= ov_x && y >= ov_y;
}

/* view rectangle x0..x1, y0..y1 from fb to the window, whatever is there */
static void show_part(int x0, int y0, int x1, int y1)
{
	if (x0 >= x1 || y0 >= y1)
		return;
	if (x0 == 0 && x1 == vw) {
		GrArea(win, gc, 0, TB_H + y0, vw, y1 - y0, fb + (size_t)y0 * vw,
		       MWPF_PALETTE);
	} else {
		int w = x1 - x0, y;
		unsigned char *t = malloc((size_t)w * (y1 - y0));
		if (!t)
			return;
		for (y = y0; y < y1; y++)
			memcpy(t + (size_t)(y - y0) * w, fb + (size_t)y * vw + x0, w);
		GrArea(win, gc, x0, TB_H + y0, w, y1 - y0, t, MWPF_PALETTE);
		free(t);
	}
}

/* the same, but not over the overview */
static void show_pic(int x0, int y0, int x1, int y1)
{
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > vw) x1 = vw;
	if (y1 > vh) y1 = vh;
	if (x0 >= x1 || y0 >= y1 || !fb)
		return;
	if (!ov_on || x1 <= ov_x || y1 <= ov_y) {
		show_part(x0, y0, x1, y1);
		return;
	}
	if (y0 < ov_y) {
		show_part(x0, y0, x1, ov_y);
		y0 = ov_y;
	}
	show_part(x0, y0, ov_x, y1);
}

/* a part of the view, the overview too if it is in it */
static void show(int x0, int y0, int x1, int y1)
{
	show_pic(x0, y0, x1, y1);
	if (ov_on && fb && pan_ready() && x1 > ov_x && y1 > ov_y)
		ov_draw();
}

/* copy a part of the view on the screen: w x h pixels to (x, y) from
 * (x + dx, y + dy) */
static void copy_part(int x, int y, int w, int h, int dx, int dy)
{
	if (w > 0 && h > 0)
		GrCopyArea(win, gc, x, TB_H + y, w, h, win, x + dx,
			   TB_H + y + dy, MWROP_COPY);
}

/*
 * The view moved by (dx, dy): copy what stays on the screen. The overview
 * stays where it is, so the copy is done in two parts, the rows above it
 * and the columns left of it, in the order that doesn't overwrite what
 * the second still has to read; what was hidden under it comes from fb.
 */
static void copy_view(int dx, int dy)
{
	int x = dx < 0 ? -dx : 0, y = dy < 0 ? -dy : 0;
	int w = vw - abs(dx), h = vh - abs(dy), right = dx > 0 ? dx : 0, cut;

	if (!ov_on) {
		copy_part(x, y, w, h, dx, dy);
		return;
	}
	cut = dy > 0 ? ov_y - dy : ov_y;	/* first row of the lower part */
	if (cut < y)
		cut = y;
	if (dy < 0) {
		copy_part(x, cut, ov_x - right - x, y + h - cut, dx, dy);
		copy_part(x, y, w, cut - y, dx, dy);
	} else {
		copy_part(x, y, w, cut - y, dx, dy);
		copy_part(x, cut, ov_x - right - x, y + h - cut, dx, dy);
	}
	show_pic(ov_x - right > x ? ov_x - right : x, cut, x + w, y + h);
}

/* move the view to corner (nx, ny): copy what stays on the screen, draw
 * only the new edges */
static void pan_to(long nx, long ny)
{
	long ox = px, oy = py;
	int dx, dy, y;

	px = nx;
	py = ny;
	clamp_pan();
	dx = px - ox;
	dy = py - oy;
	if (!dx && !dy)
		return;
	if (dx >= vw || -dx >= vw || dy >= vh || -dy >= vh) {
		/* all new, about a second's work: show it as it comes */
		ov_move();
		for (y = 0; y < vh; y += JUMP_ROWS) {
			int y1 = y + JUMP_ROWS < vh ? y + JUMP_ROWS : vh;
			render(0, y, vw, y1);
			show_pic(0, y, vw, y1);
			GrFlush();
		}
		return;
	}
	/* fb and the window: the part that is still in view */
	if (dy > 0)
		memmove(fb, fb + (size_t)dy * vw, (size_t)(vh - dy) * vw);
	else if (dy < 0)
		memmove(fb + (size_t)-dy * vw, fb, (size_t)(vh + dy) * vw);
	if (dx)
		for (y = 0; y < vh; y++) {
			unsigned char *r = fb + (size_t)y * vw;
			if (dx > 0)
				memmove(r, r + dx, vw - dx);
			else
				memmove(r - dx, r, vw + dx);
		}
	copy_view(dx, dy);
	/* the new rows, then the new columns */
	if (dy > 0) {
		render(0, vh - dy, vw, vh);
		show_pic(0, vh - dy, vw, vh);
	} else if (dy < 0) {
		render(0, 0, vw, -dy);
		show_pic(0, 0, vw, -dy);
	}
	{
		int r0 = dy > 0 ? 0 : -dy, r1 = dy > 0 ? vh - dy : vh;
		if (dx > 0) {
			render(vw - dx, r0, vw, r1);
			show_pic(vw - dx, r0, vw, r1);
		} else if (dx < 0) {
			render(0, r0, -dx, r1);
			show_pic(0, r0, -dx, r1);
		}
	}
	ov_move();
}

/*
 * A press or drag in the overview, at view point (x, y): the outline's
 * middle goes there at once. The picture follows only when the button comes
 * up (ov_drop): drawing it takes the laptop a second or so, and doing that
 * at every step of the drag left the outline behind the pointer.
 */
static void ov_aim(int x, int y)
{
	x -= ov_x + OV_PAD;
	y -= ov_y + OV_PAD;
	ov_px = (long)((double)x * disp_w() / ov_w) - vw / 2;
	ov_py = (long)((double)y * disp_h() / ov_h) - vh / 2;
	clamp_corner(&ov_px, &ov_py);
	ov_drag = 1;
	ov_move();
}

/* the drag ends: the picture goes there, or the outline comes back */
static void ov_drop(int go)
{
	if (!ov_drag)
		return;
	ov_drag = 0;
	if (go)
		pan_to(ov_px, ov_py);
	ov_move();
}

#endif
