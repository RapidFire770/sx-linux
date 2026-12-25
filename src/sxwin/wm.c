/*
 * wm.c: the window manager, inside the server. It puts a Windows 95
 * frame around each program's top-level window, the way SX-ELKS's
 * patched Nano-X window manager did (WIN95UI: patches 0002, 0004, 0008 of
 * SX-ELKS), with the same sizes, so programs place their windows the
 * same way:
 * - a frame is a server window, a child of the root; the program's
 *   window becomes its child. The taskbar finds programs by looking at
 *   the root's children and their first child.
 * - 3D edge 3 pixels, caption 18 pixels with a bold title, a line under
 *   it; minimize, maximize (or restore) and close boxes.
 * - minimize unmaps the frame only (the program's window stays mapped:
 *   that is how the taskbar tells minimized from hidden); maximize fills
 *   the screen above the 28-pixel taskbar.
 * Windows are moved with an outline from the title bar (in steps of 8
 * pixels sideways, so the final copy is whole bytes), and resized with an
 * outline from any edge (the pointer turns into a resize arrow there). A
 * window dragged to the left or right side of the screen fills that half.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sxwin.h"
#include "common.h"

#define CXBORDER	3
#define CYCAPTION	18
#define CXBOX		16
#define CYBOX		14
#define MINW		120
#define MINH		60
#define CORNER		16	/* how far along an edge a corner reaches */
#define UNMAX_MOVE	4	/* pixels a drag goes before a maximized
				 * or snapped window comes back to its size */

enum { NONE, MOVE, SIZE, BOX };
enum { B_CLOSE = 1, B_MAX, B_MIN };

static struct {
	int mode;
	struct win *f;
	int gx, gy;		/* where the button went down */
	int ox, oy, ow, oh;	/* frame then */
	int edges;		/* SIZE: 1 left, 2 right, 4 top, 8 bottom */
	int nx, ny, nw, nh;	/* MOVE and SIZE: the outline */
	int shown;		/* MOVE: the outline is on screen */
	int full;		/* MOVE: the whole window moves (full_drag) */
	int unmax;		/* MOVE: restore the size once the drag starts */
	int snap;		/* MOVE: the pointer is at a side: 1 left, 2 right */
	struct win *partner;	/* SIZE: the other snapped window, which
				 * shares the edge being dragged */
	int box;
} drag;

/*
 * A title-bar drag moves an XOR outline and the window jumps there when
 * the button comes up, as on SX-ELKS. Moving the whole window at every
 * step looked smeared on the laptop's slow LCD panel. Settings can bring
 * the full-contents drag back: each user's desktop says which it is
 * (SxFullDrag). SXWIN_FULLDRAG=1 or 0 in the environment wins over that.
 */
int wm_full_drag;

static int full_drag(void)
{
	const char *e = getenv("SXWIN_FULLDRAG");

	return e && *e ? *e == '1' : wm_full_drag;
}

static GR_WINDOW_ID next_id = 2;
static long last_click;
static int last_cx, last_cy;
int wm_title_font;		/* SxTitleFont: 1 = the large bold font */

struct win *frame_of(struct win *w)
{
	struct win *t;

	if (!w || w == root)
		return NULL;
	t = top_of(w);
	return t->client ? t : NULL;
}

int wm_busy(void)
{
	return drag.mode != NONE;
}

/* where the program's window sits in its frame, and how much bigger the
 * frame is */
static void insets(GR_WM_PROPS style, int *xo, int *yo, int *ew, int *eh)
{
	*xo = *yo = *ew = *eh = 0;
	if (style & GR_WM_PROPS_APPFRAME) {
		*xo = *yo = CXBORDER;
		*ew = *eh = 2 * CXBORDER;
	} else if (style & GR_WM_PROPS_BORDER) {
		*xo = *yo = 1;
		*ew = *eh = 2;
	}
	if (style & GR_WM_PROPS_CAPTION) {
		*eh += CYCAPTION;
		*yo += CYCAPTION;
		if (style & GR_WM_PROPS_APPFRAME) {
			++*eh;
			++*yo;
		}
	}
}

void wm_frame(struct win *w)
{
	GR_WM_PROPS style = w->props;
	int xo, yo, ew, eh, fx, fy;
	struct win *f;

	if ((style & GR_WM_PROPS_APPMASK) == GR_WM_PROPS_APPWINDOW)
		style |= GR_WM_PROPS_APPFRAME | GR_WM_PROPS_CAPTION |
			GR_WM_PROPS_CLOSEBOX;
	w->props = style;
	insets(style, &xo, &yo, &ew, &eh);
	fx = abs(w->x - xo);
	fy = abs(w->y - yo);
	/* the border is replaced by the frame */
	w->border = 0;
	f = new_win(next_id++, root, NULL, fx, fy, w->w + ew, w->h + eh, 0,
		    syscolor[GR_COLOR_BTNFACE], 0, style, NULL, 0);
	if (!f)
		return;
	/* the program's window moves into the frame */
	{
		struct win **pp;
		for (pp = &root->child; *pp; pp = &(*pp)->sib)
			if (*pp == w) {
				*pp = w->sib;
				break;
			}
	}
	w->parent = f;
	w->sib = NULL;
	f->child = w;
	w->x = xo;
	w->y = yo;
	pic_free(&w->pic);
	f->client = w;
	w->frame = f;
	/* in front of the window it was created over */
	{
		struct win **pp;
		for (pp = &root->child; *pp; pp = &(*pp)->sib)
			if (*pp == f) {
				*pp = f->sib;
				break;
			}
		f->sib = root->child;
		root->child = f;
	}
	map_win(f);
	if (!(style & GR_WM_PROPS_NOFOCUS))
		set_focus(w);
}

/* ---- drawing the frame ---- */

static struct rect fclip[128];
static int nfclip;
static struct pic *fp;
static int fx0;			/* frame's left edge in its picture */

static void f_fill(int x, int y, int w, int h, int col)
{
	pic_fill(fp, fclip, nfclip, fx0 + x, y, w, h, sysclr[col], 0);
}

static void f_line(int x1, int y1, int x2, int y2, int col)
{
	pic_line(fp, fclip, nfclip, fx0 + x1, y1, fx0 + x2, y2, sysclr[col], 0);
}

static void f_rect(int x, int y, int w, int h, int col)
{
	f_line(x, y, x + w - 1, y, col);
	f_line(x, y + h - 1, x + w - 1, y + h - 1, col);
	f_line(x, y, x, y + h - 1, col);
	f_line(x + w - 1, y, x + w - 1, y + h - 1, col);
}

static void f_box3d(int x, int y, int w, int h, int top, int bottom)
{
	f_line(x, y + h - 2, x, y, top);
	f_line(x, y, x + w - 2, y, top);
	f_line(x + w - 1, y, x + w - 1, y + h - 1, bottom);
	f_line(x + w - 2, y + h - 1, x, y + h - 1, bottom);
}

static void f_outset(int x, int y, int w, int h)
{
	f_box3d(x, y, w, h, GR_COLOR_3DLIGHT, GR_COLOR_3DFRAME);
	f_box3d(x + 1, y + 1, w - 2, h - 2, GR_COLOR_BTNHIGHLIGHT, GR_COLOR_BTNSHADOW);
}

static void f_inset(int x, int y, int w, int h)
{
	f_box3d(x, y, w, h, GR_COLOR_3DFRAME, GR_COLOR_BTNHIGHLIGHT);
	f_box3d(x + 1, y + 1, w - 2, h - 2, GR_COLOR_BTNSHADOW, GR_COLOR_3DLIGHT);
}

/* caption area and box positions, in frame coordinates */
static void caption(struct win *f, int *cx, int *cy, int *cw)
{
	GR_WM_PROPS p = f->client ? f->client->props : f->props;
	int o = (p & GR_WM_PROPS_APPFRAME) ? CXBORDER :
		(p & GR_WM_PROPS_BORDER) ? 1 : 0;

	*cx = o;
	*cy = o;
	*cw = f->w - 2 * o;
}

/* the last box of a title bar: a dialog has only the close box, since it
 * goes away and comes back with the window it belongs to */
static int last_box(struct win *f)
{
	return f->client && f->client->ownerid ? B_CLOSE : B_MIN;
}

static int box_x(struct win *f, int which)
{
	int cx, cy, cw, bx;

	caption(f, &cx, &cy, &cw);
	bx = cx + cw - CXBOX - 2;
	if (which == B_CLOSE)
		return bx;
	bx -= 2 + CXBOX;
	if (which == B_MAX)
		return bx;
	return bx - CXBOX;
}

static void draw_box(struct win *f, int which, int pressed)
{
	GR_WM_PROPS p = f->client->props;
	int cx, cy, cw, bx = box_x(f, which), by, x, y;

	caption(f, &cx, &cy, &cw);
	by = cy + 2;
	f_fill(bx, by, CXBOX, CYBOX, GR_COLOR_BTNFACE);
	if (pressed)
		f_inset(bx, by, CXBOX, CYBOX);
	else
		f_outset(bx, by, CXBOX, CYBOX);
	x = bx + 4 + pressed;
	y = by + 3 + pressed;
	switch (which) {
	case B_CLOSE:	/* 8x7 X, two pixels thick */
		f_line(x, y, x + 6, y + 6, GR_COLOR_BTNTEXT);
		f_line(x + 1, y, x + 7, y + 6, GR_COLOR_BTNTEXT);
		f_line(x + 6, y, x, y + 6, GR_COLOR_BTNTEXT);
		f_line(x + 7, y, x + 1, y + 6, GR_COLOR_BTNTEXT);
		break;
	case B_MAX:
		x = bx + 3 + pressed;
		y = by + 2 + pressed;
		if (p & GR_WM_PROPS_NORESIZE) {
			f_rect(x + 1, y + 1, 9, 9, GR_COLOR_BTNHIGHLIGHT);
			f_line(x + 1, y + 2, x + 9, y + 2, GR_COLOR_BTNHIGHLIGHT);
			f_rect(x, y, 9, 9, GR_COLOR_GRAYTEXT);
			f_line(x, y + 1, x + 8, y + 1, GR_COLOR_GRAYTEXT);
		} else if (f->maximized) {
			f_rect(x + 3, y, 6, 6, GR_COLOR_BTNTEXT);
			f_line(x + 3, y + 1, x + 8, y + 1, GR_COLOR_BTNTEXT);
			f_fill(x, y + 3, 6, 6, GR_COLOR_BTNFACE);
			f_rect(x, y + 3, 6, 6, GR_COLOR_BTNTEXT);
			f_line(x, y + 4, x + 5, y + 4, GR_COLOR_BTNTEXT);
		} else {
			f_rect(x, y, 9, 9, GR_COLOR_BTNTEXT);
			f_line(x, y + 1, x + 8, y + 1, GR_COLOR_BTNTEXT);
		}
		break;
	case B_MIN:
		f_fill(bx + 4 + pressed, by + 9 + pressed, 6, 2, GR_COLOR_BTNTEXT);
		break;
	}
}

static void frame_begin(struct win *f)
{
	fp = &f->pic;
	fx0 = f->pic.px0;
	nfclip = clip_build(f, fclip, 128, 0);
}

void wm_draw(struct win *f)
{
	GR_WM_PROPS p;
	int x = 0, y = 0, w = f->w, h = f->h, active;
	struct win *c = f->client;

	if (!c || !f->pic.pl[0])
		return;
	p = c->props;
	active = focus && frame_of(focus) == f;
	frame_begin(f);
	if (p & GR_WM_PROPS_APPFRAME) {
		f_outset(x, y, w, h);
		x += 2; y += 2; w -= 4; h -= 4;
		f_rect(x, y, w, h, GR_COLOR_BTNFACE);
		x++; y++; w -= 2; h -= 2;
	} else if (p & GR_WM_PROPS_BORDER) {
		f_rect(x, y, w, h, GR_COLOR_WINDOWFRAME);
		x++; y++; w -= 2; h -= 2;
	}
	if (p & GR_WM_PROPS_CAPTION) {
		f_fill(x, y, w, CYCAPTION, active ? GR_COLOR_ACTIVECAPTION :
		       GR_COLOR_INACTIVECAPTION);
		if (c->title) {
			int col = sysclr[active ? GR_COLOR_ACTIVECAPTIONTEXT :
					 GR_COLOR_INACTIVECAPTIONTEXT];
			int n = strlen(c->title);
			struct rect tc[128];
			int i, k = 0, lim = (p & GR_WM_PROPS_CLOSEBOX) ?
				box_x(f, last_box(f)) - 2 : x + w - 2;
			/* the title stops before the boxes */
			for (i = 0; i < nfclip; i++) {
				tc[k] = fclip[i];
				if (tc[k].x1 > fx0 + lim)
					tc[k].x1 = fx0 + lim;
				if (tc[k].x0 < tc[k].x1)
					k++;
			}
			if (wm_title_font)	/* 16 high: 1 pixel each side */
				pic_text(fp, tc, k, fx0 + x + 3, y + 1, c->title,
					 n, 2, col, 0, 0, 0);
			else {		/* System, twice: bold */
				pic_text(fp, tc, k, fx0 + x + 3, y + 2, c->title,
					 n, 0, col, 0, 0, 0);
				pic_text(fp, tc, k, fx0 + x + 4, y + 2, c->title,
					 n, 0, col, 0, 0, 0);
			}
		}
		if (p & GR_WM_PROPS_CLOSEBOX) {
			int which;

			for (which = B_CLOSE; which <= last_box(f); which++)
				draw_box(f, which, drag.mode == BOX &&
					 drag.f == f && drag.box == which);
		}
		y += CYCAPTION;
		if (p & GR_WM_PROPS_APPFRAME)
			f_line(x, y, x + w - 1, y, GR_COLOR_WINDOWFRAMELT);
	}
	top_damage(f, f->x, f->y, f->x + f->w, f->y + f->h);
}

void wm_focus_changed(struct win *oldf, struct win *newf)
{
	if (oldf == newf)
		return;
	if (oldf)
		wm_draw(oldf);
	if (newf)
		wm_draw(newf);
}

/* ---- maximize, restore, resize ---- */

/* give frame f this place and size; the program's window follows */
static void set_frame(struct win *f, int x, int y, int w, int h)
{
	struct win *c = f->client;
	int dw = w - f->w, dh = h - f->h;

	if (x != f->x || y != f->y) {
		win_serial++;
		damage(f->x, f->y, f->x + f->w, f->y + f->h);
		f->x = x;
		f->y = y;
		if (f->pic.pl[0])
			pic_rebase(&f->pic, x, y, f->w, f->h, 1);
		damage(x, y, x + f->w, y + f->h);
		deliver_update(f, GR_UPDATE_MOVE);
	}
	if (dw || dh)
		resize_win(c, c->w + dw, c->h + dh);
}

static void toggle_max(struct win *f)
{
	struct win *c = f->client;
	int xo, yo, ew, eh;

	if ((c->props & GR_WM_PROPS_NORESIZE) || f->full)
		return;
	insets(c->props, &xo, &yo, &ew, &eh);
	if (!f->maximized) {
		/* a snapped window keeps its size from before the snap */
		if (!f->snapped) {
			f->rx = f->x;
			f->ry = f->y;
			f->rw = f->w;
			f->rh = f->h;
		}
		f->snapped = 0;
		f->maximized = 1;
		c->props |= GR_WM_PROPS_MAXIMIZE;
		set_frame(f, 0, 0, SW, SH - BAR_H);
	} else {
		f->maximized = 0;
		c->props &= ~GR_WM_PROPS_MAXIMIZE;
		set_frame(f, f->rx, f->ry, f->rw, f->rh);
	}
	wm_draw(f);
}

/*
 * The whole screen for the program's window: its frame lies outside, and the
 * desktop keeps its taskbar below it (SX_WM_PROPS_FULL).
 */
void wm_full(struct win *f, int on)
{
	struct win *c = f->client;
	int xo, yo, ew, eh;

	if (!c || !on == !f->full)
		return;
	f->full = on != 0;
	if (on) {
		f->fx = f->x;
		f->fy = f->y;
		f->fw = f->w;
		f->fh = f->h;
		f->props |= SX_WM_PROPS_FULL;
		c->props |= SX_WM_PROPS_FULL;
		insets(c->props, &xo, &yo, &ew, &eh);
		set_frame(f, -xo, -yo, SW + ew, SH + eh);
		raise_win(f);
		pointer_rest();
	} else {
		f->props &= ~SX_WM_PROPS_FULL;
		c->props &= ~SX_WM_PROPS_FULL;
		set_frame(f, f->fx, f->fy, f->fw, f->fh);
	}
	win_serial++;
	wm_draw(f);
}

/* ---- halves of the screen ("snapped" windows) ---- */

/*
 * A window dragged by its title until the pointer touches the left or
 * right side of the screen fills that half (above the taskbar). Its old
 * place and size are kept, as for maximize, and a drag of its title puts
 * it back to that size. Two windows snapped side by side share the edge
 * between them: dragging it resizes both.
 */
static void half_rect(int side, int *x, int *y, int *w, int *h)
{
	*x = side == 2 ? SW / 2 : 0;
	*y = 0;
	*w = SW / 2;
	*h = SH - BAR_H;
}

/* is f still on its half? (a resize of the edge between two snapped
 * windows keeps them snapped; anything else that moves it ends it) */
static int is_snapped(struct win *f)
{
	if (!f->snapped)
		return 0;
	if (f->y == 0 && f->h == SH - BAR_H && !f->maximized &&
	    (f->snapped == 1 ? f->x == 0 : f->x + f->w == SW))
		return 1;
	f->snapped = 0;
	return 0;
}

static void snap_to(struct win *f, int side, int ox, int oy)
{
	int x, y, w, h;

	if (!is_snapped(f)) {
		f->rx = ox;
		f->ry = oy;
		f->rw = f->w;
		f->rh = f->h;
	}
	f->snapped = side;
	half_rect(side, &x, &y, &w, &h);
	set_frame(f, x, y, w, h);
	wm_draw(f);
}

/* the snapped window on the other side of f's inner edge, if any */
static struct win *snap_partner(struct win *f)
{
	struct win *g;

	if (!is_snapped(f))
		return NULL;
	for (g = root->child; g; g = g->sib)
		if (g != f && g->client && g->mapped && is_snapped(g) &&
		    g->snapped != f->snapped &&
		    (f->snapped == 1 ? g->x == f->x + f->w : g->x + g->w == f->x))
			return g;
	return NULL;
}

/* back to the size from before maximize or snap, under the pointer at x, y:
 * the pointer keeps its place along the title, in proportion */
static void restore_under(struct win *f, int x, int y)
{
	struct win *c = f->client;
	int lx = x - f->x, ly = y - f->y;
	int nw = f->rw, nh = f->rh, nx, ny;

	nx = x - (int)((long)lx * nw / f->w);
	ny = y - ly;
	if (nx + nw > SW)
		nx = SW - nw;
	if (nx < 0)
		nx = 0;
	f->maximized = 0;
	f->snapped = 0;
	c->props &= ~GR_WM_PROPS_MAXIMIZE;
	set_frame(f, nx, ny, nw, nh);
	wm_draw(f);
}

/* the smallest a frame may be: some programs say what they need */
static int min_w(struct win *f)
{
	int m = f->client ? f->client->minw + f->w - f->client->w : 0;

	return m > MINW ? m : MINW;
}

static int min_h(struct win *f)
{
	int m = f->client ? f->client->minh + f->h - f->client->h : 0;

	return m > MINH ? m : MINH;
}

/* ---- the edges of a frame ---- */

/* which edges of frame f the frame-relative point lx, ly is on (1 left,
 * 2 right, 4 top, 8 bottom), 0 if none or the window can't be resized.
 * Near a corner (CORNER pixels along the edge) it is both edges. Between
 * two snapped windows it is only the shared edge, and *partner (if not
 * NULL) is the other window. */
static int frame_edges(struct win *f, int lx, int ly, struct win **partner)
{
	GR_WM_PROPS p;
	struct win *g;
	int e = 0, inner;

	if (partner)
		*partner = NULL;
	if (!f->client)
		return 0;
	p = f->client->props;
	if (!(p & GR_WM_PROPS_APPFRAME) || (p & GR_WM_PROPS_NORESIZE) ||
	    f->maximized || f->full)
		return 0;
	if (lx < CXBORDER)
		e |= 1;
	else if (lx >= f->w - CXBORDER)
		e |= 2;
	if (ly < CXBORDER)
		e |= 4;
	else if (ly >= f->h - CXBORDER)
		e |= 8;
	if ((e & 3) && !(e & 12)) {
		if (ly < CORNER)
			e |= 4;
		else if (ly >= f->h - CORNER)
			e |= 8;
	} else if ((e & 12) && !(e & 3)) {
		if (lx < CORNER)
			e |= 1;
		else if (lx >= f->w - CORNER)
			e |= 2;
	}
	inner = f->snapped == 1 ? 2 : 1;
	if (f->snapped && (e & inner) && (g = snap_partner(f))) {
		e = inner;
		if (partner)
			*partner = g;
	}
	return e;
}

static int edge_shape(int e)
{
	if ((e & 3) && (e & 12))
		return (e & 5) == 5 || (e & 10) == 10 ? PTR_NWSE : PTR_NESW;
	if (e & 3)
		return PTR_WE;
	if (e & 12)
		return PTR_NS;
	return PTR_ARROW;
}

/* the pointer's shape with the mouse at x, y over top-level window t
 * (NULL: not over a frame): a resize arrow on an edge or while resizing */
int wm_pointer(struct win *t, int x, int y)
{
	if (drag.mode == SIZE)
		return edge_shape(drag.edges);
	if (drag.mode != NONE || !t || !t->client)
		return PTR_ARROW;
	return edge_shape(frame_edges(t, x - t->x, y - t->y, NULL));
}

void wm_resized(struct win *c)
{
	(void)c;
}

/* ---- the mouse on a frame ---- */

int wm_button_down(struct win *f, int x, int y, int b)
{
	struct win *c = f->client;
	GR_WM_PROPS p;
	int lx = x - f->x, ly = y - f->y, cx, cy, cw, which, e;
	long t = now_ms();

	if (!c || !(b & GR_BUTTON_L))
		return 1;
	p = c->props;
	e = frame_edges(f, lx, ly, &drag.partner);
	if (e) {
		drag.mode = SIZE;
		drag.f = f;
		drag.edges = e;
		drag.gx = x;
		drag.gy = y;
		drag.ox = drag.nx = f->x;
		drag.oy = drag.ny = f->y;
		drag.ow = drag.nw = f->w;
		drag.oh = drag.nh = f->h;
		scr_outline(f->x, f->y, f->w, f->h);
		return 1;
	}
	caption(f, &cx, &cy, &cw);
	if ((p & GR_WM_PROPS_CAPTION) && ly >= cy && ly < cy + CYCAPTION) {
		if (p & GR_WM_PROPS_CLOSEBOX)
			for (which = B_CLOSE; which <= last_box(f); which++) {
				int bx = box_x(f, which);
				if (lx >= bx && lx < bx + CXBOX && ly >= cy + 2 &&
				    ly < cy + 2 + CYBOX) {
					if (which == B_MAX && (p & GR_WM_PROPS_NORESIZE))
						return 1;
					drag.mode = BOX;
					drag.f = f;
					drag.box = which;
					wm_draw(f);
					return 1;
				}
			}
		/* double click on the title: maximize or restore */
		if (t - last_click < 500 && abs(x - last_cx) < 4 && abs(y - last_cy) < 4) {
			last_click = 0;
			toggle_max(f);
			return 1;
		}
		last_click = t;
		last_cx = x;
		last_cy = y;
		if (p & GR_WM_PROPS_NOMOVE)
			return 1;
		drag.mode = MOVE;
		drag.f = f;
		drag.gx = x;
		drag.gy = y;
		drag.ox = drag.nx = f->x;
		drag.oy = drag.ny = f->y;
		drag.shown = 0;
		drag.snap = 0;
		/* a maximized or snapped window gets its own size back when
		 * the drag starts (not on a plain click or double click) */
		drag.unmax = f->maximized || is_snapped(f);
		drag.full = full_drag();
		/* no outline yet: a plain click on the title must not flash one */
		return 1;
	}
	return 1;
}


void wm_motion(int x, int y)
{
	struct win *f = drag.f;
	int dx = x - drag.gx, dy = y - drag.gy;

	if (!f || !find_win(f->id)) {
		/* the window went away under the drag */
		scr_outline(0, 0, 0, 0);
		drag.mode = NONE;
		drag.f = NULL;
		return;
	}
	if (drag.mode == MOVE) {
		int nx, ny, side;

		if (drag.unmax) {
			if (abs(dx) < UNMAX_MOVE && abs(dy) < UNMAX_MOVE)
				return;
			/* restored under the point where the button went down,
			 * so the whole drag still moves it */
			drag.unmax = 0;
			restore_under(f, drag.gx, drag.gy);
			drag.ox = drag.nx = f->x;
			drag.oy = drag.ny = f->y;
		}
		/* the pointer at a side of the screen: the outline shows the
		 * half the window will fill (a whole-window drag stops there:
		 * a latch copy under the XOR outline would copy it too) */
		side = (f->client->props & GR_WM_PROPS_NORESIZE) ? 0 :
			x <= 0 ? 1 : x >= SW - 1 ? 2 : 0;
		if (side) {
			if (side != drag.snap) {
				int hx, hy, hw, hh;
				half_rect(side, &hx, &hy, &hw, &hh);
				drag.snap = side;
				drag.shown = 0;
				scr_outline(hx, hy, hw, hh);
			}
			return;
		}
		if (drag.snap) {
			drag.snap = 0;
			drag.nx = -SW;	/* the outline goes back under the pointer */
			if (drag.full)
				scr_outline(0, 0, 0, 0);
		}
		/* sideways in whole bytes, so the copy is a byte copy */
		nx = drag.ox + ((dx + (dx < 0 ? -4 : 4)) / 8) * 8;
		ny = drag.oy + dy;
		if (ny < 0)
			ny = 0;
		if (ny > SH - 24)
			ny = SH - 24;
		if (nx < 40 - f->w)
			nx += ((40 - f->w - nx + 7) / 8) * 8;
		if (nx > SW - 40)
			nx -= ((nx - (SW - 40) + 7) / 8) * 8;
		if (drag.full) {
			if (nx != f->x || ny != f->y)
				move_win(f, nx, ny);
		} else if (nx != drag.nx || ny != drag.ny ||
			   (!drag.shown && (dx || dy))) {
			drag.shown = 1;
			drag.nx = nx;
			drag.ny = ny;
			scr_outline(nx, ny, f->w, f->h);
		}
	} else if (drag.mode == SIZE) {
		int nx = drag.ox, ny = drag.oy, nw = drag.ow, nh = drag.oh;
		if (drag.edges & 1) {
			if (dx > drag.ow - min_w(f))
				dx = drag.ow - min_w(f);
			nx += dx;
			nw -= dx;
		}
		if (drag.edges & 2) {
			nw += dx;
			if (nw < min_w(f))
				nw = min_w(f);
		}
		/* the snapped window beside it keeps at least MINW */
		if (drag.partner && find_win(drag.partner->id)) {
			struct win *g = drag.partner;
			if ((drag.edges & 2) && nw > drag.ow + g->w - MINW)
				nw = drag.ow + g->w - MINW;
			if ((drag.edges & 1) && nx < g->x + MINW) {
				nw -= g->x + MINW - nx;
				nx = g->x + MINW;
			}
		}
		if (drag.edges & 4) {
			if (dy > drag.oh - min_h(f))
				dy = drag.oh - min_h(f);
			ny += dy;
			nh -= dy;
		}
		if (drag.edges & 8) {
			nh += dy;
			if (nh < min_h(f))
				nh = min_h(f);
		}
		drag.nx = nx;
		drag.ny = ny;
		drag.nw = nw;
		drag.nh = nh;
		scr_outline(nx, ny, nw, nh);
	} else if (drag.mode == BOX) {
		/* the box looks pressed only while the pointer is on it */
		int lx = x - f->x, ly = y - f->y, cx, cy, cw, bx = box_x(f, drag.box);
		int on;
		caption(f, &cx, &cy, &cw);
		on = lx >= bx && lx < bx + CXBOX && ly >= cy + 2 && ly < cy + 2 + CYBOX;
		frame_begin(f);
		draw_box(f, drag.box, on);
		top_damage(f, f->x + bx, f->y + cy + 2, f->x + bx + CXBOX,
			   f->y + cy + 2 + CYBOX);
	}
}

void wm_button_up(int x, int y)
{
	struct win *f = drag.f;
	int mode = drag.mode;

	drag.mode = NONE;
	drag.f = NULL;
	if (mode == MOVE || mode == SIZE)
		scr_outline(0, 0, 0, 0);
	if (!f || !find_win(f->id))
		return;
	if (mode == MOVE && drag.snap) {
		/* dropped at a side: the window fills that half; the place it
		 * came back to is the one before the drag */
		snap_to(f, drag.snap, drag.ox, drag.oy);
	} else if (mode == MOVE && !drag.full) {
		/* the window jumps to where the outline was (a whole-window
		 * drag has already put it there) */
		if (drag.nx != f->x || drag.ny != f->y)
			move_win(f, drag.nx, drag.ny);
	} else if (mode == SIZE) {
		struct win *g = drag.partner;
		int side = f->snapped;

		scr_outline(0, 0, 0, 0);
		set_frame(f, drag.nx, drag.ny, drag.nw, drag.nh);
		f->snapped = side;	/* is_snapped() checks it is still true */
		wm_draw(f);
		if (g && find_win(g->id) && g->client) {
			/* the window on the other side of the shared edge */
			if (drag.edges & 2)
				set_frame(g, f->x + f->w, g->y, g->x + g->w -
					  (f->x + f->w), g->h);
			else
				set_frame(g, g->x, g->y, f->x - g->x, g->h);
			wm_draw(g);
		}
		drag.partner = NULL;
	} else if (mode == BOX) {
		int lx = x - f->x, ly = y - f->y, cx, cy, cw, bx = box_x(f, drag.box);
		caption(f, &cx, &cy, &cw);
		wm_draw(f);
		if (!(lx >= bx && lx < bx + CXBOX && ly >= cy + 2 && ly < cy + 2 + CYBOX))
			return;
		switch (drag.box) {
		case B_CLOSE:
			close_req(f->client);
			break;
		case B_MAX:
			toggle_max(f);
			break;
		case B_MIN:
			/* the frame only: the taskbar brings it back */
			unmap_win(f);
			break;
		}
	}
}
