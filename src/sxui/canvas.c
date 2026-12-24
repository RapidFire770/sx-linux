/*
 * canvas.c - a place where the program draws, with scroll bars if the
 * picture is bigger than its place (ui_extent), and the icon beside the
 * clock, which is a small canvas in the desktop's window.
 *
 * A canvas has a window of its own in the program's window, so whatever is
 * drawn stays inside it. That window only has the exposures; the mouse goes
 * to the program's window (core.c), like everything's.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <string.h>

#include "ui.h"

struct canvas {
	GR_WINDOW_ID wid;
	int asked[2];			/* the size the program asked for */
	int all[2];			/* the whole picture's, or 0 */
	int pos[2];			/* what is at the top left */
	int see[2];			/* the size of what is in sight */
	struct bar bar[2];
	struct box ex;			/* has to be drawn, in its window */
	int button, keys;		/* held down */
	int on_bar;			/* the bar that is dragged, or -1 */
	int mapped;
	ui_fn fn_size;
	int was[2];			/* the size fn_size knows */
};
#define V(w)	((struct canvas *)(w)->more)

/* ---- what has to be drawn ---- */

/* a part of the window, not of the picture */
static void exposed(struct ui *w, int x, int y, int wd, int ht)
{
	struct canvas *c = V(w);
	int x1 = x + wd, y1 = y + ht;

	if (x < 0)
		x = 0;
	if (y < 0)
		y = 0;
	if (x1 > c->see[X])
		x1 = c->see[X];
	if (y1 > c->see[Y])
		y1 = c->see[Y];
	if (x >= x1 || y >= y1)
		return;
	if (c->ex.x0 >= c->ex.x1) {
		c->ex.x0 = x;
		c->ex.y0 = y;
		c->ex.x1 = x1;
		c->ex.y1 = y1;
	} else {
		c->ex.x0 = x < c->ex.x0 ? x : c->ex.x0;
		c->ex.y0 = y < c->ex.y0 ? y : c->ex.y0;
		c->ex.x1 = x1 > c->ex.x1 ? x1 : c->ex.x1;
		c->ex.y1 = y1 > c->ex.y1 ? y1 : c->ex.y1;
	}
	ui__dirty(w);
}

static void canvas_draw(struct ui *w)
{
	struct canvas *c = V(w);
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	struct box e = c->ex;
	int d;

	if (c->all[X] || c->all[Y]) {
		if (!ui__still) {
			ui__sink(wid, w->at[X], w->at[Y], w->size[X], w->size[Y]);
			if (c->bar[X].len && c->bar[Y].len)
				ui__fill(wid, C_FACE, c->bar[Y].x, c->bar[X].y, BAR_W, BAR_W);
		}
		for (d = X; d <= Y; d++)
			if (c->bar[d].len) {
				c->bar[d].pos = c->pos[d];
				ui__bar_draw(wid, &c->bar[d], ui__still);
			}
	}
	if (e.x0 >= e.x1 || !c->wid)
		return;
	memset(&c->ex, 0, sizeof(c->ex));
	ui__use_font(w->font);
	if (w->fn_draw)
		w->fn_draw(w, e.x0 + c->pos[X], e.y0 + c->pos[Y], e.x1 - e.x0, e.y1 - e.y0);
}

/* ---- scrolling ---- */

static void go(struct ui *w, int x, int y)
{
	struct canvas *c = V(w);
	int to[2] = { x, y }, d, dx, dy, wd = c->see[X], ht = c->see[Y];

	for (d = X; d <= Y; d++) {
		if (to[d] > c->all[d] - c->see[d])
			to[d] = c->all[d] - c->see[d];
		if (to[d] < 0)
			to[d] = 0;
	}
	dx = to[X] - c->pos[X];
	dy = to[Y] - c->pos[Y];
	if (!dx && !dy)
		return;
	c->pos[X] = to[X];
	c->pos[Y] = to[Y];
	if (!c->mapped || c->ex.x0 < c->ex.x1 || dx >= wd || dx <= -wd ||
	    dy >= ht || dy <= -ht) {
		exposed(w, 0, 0, wd, ht);
		return;
	}
	/* what stays in sight is copied, the rest is drawn */
	ui__copy(c->wid, dx > 0 ? dx : 0, dy > 0 ? dy : 0,
		 wd - (dx < 0 ? -dx : dx), ht - (dy < 0 ? -dy : dy),
		 dx < 0 ? -dx : 0, dy < 0 ? -dy : 0);
	if (dx)
		exposed(w, dx > 0 ? wd - dx : 0, 0, dx > 0 ? dx : -dx, ht);
	if (dy)
		exposed(w, 0, dy > 0 ? ht - dy : 0, wd, dy > 0 ? dy : -dy);
	ui__dirty(w);
}

/* the scroll bars, and what is left between them */
static void arrange(struct ui *w)
{
	struct canvas *c = V(w);
	int d, in = c->all[X] || c->all[Y] ? 2 : 0, need[2], pass;

	c->see[X] = w->size[X] - 2 * in;
	c->see[Y] = w->size[Y] - 2 * in;
	need[X] = need[Y] = 0;
	/* a bar takes room, which may make the other one necessary */
	for (pass = 0; pass < 2; pass++)
		for (d = X; d <= Y; d++)
			if (!need[d] && c->all[d] > c->see[d]) {
				need[d] = 1;
				c->see[!d] -= BAR_W;
			}
	for (d = X; d <= Y; d++) {
		struct bar *b = &c->bar[d];

		if (c->see[d] < 1)
			c->see[d] = 1;
		b->dir = d;
		b->len = need[d] ? c->see[d] : 0;
		b->all = c->all[d];
		b->page = c->see[d];
		b->step = 16;
		if (c->pos[d] > c->all[d] - c->see[d])
			c->pos[d] = c->all[d] - c->see[d];
		if (c->pos[d] < 0)
			c->pos[d] = 0;
	}
	c->bar[X].x = w->at[X] + in;
	c->bar[X].y = w->at[Y] + in + c->see[Y];
	c->bar[Y].x = w->at[X] + in + c->see[X];
	c->bar[Y].y = w->at[Y] + in;
	if (c->wid) {
		GrMoveWindow(c->wid, w->at[X] + in, w->at[Y] + in);
		GrResizeWindow(c->wid, c->see[X], c->see[Y]);
	}
	exposed(w, 0, 0, c->see[X], c->see[Y]);
}

static void bar_again(struct ui *w)
{
	struct canvas *c = V(w);
	int d = c->on_bar;

	if (d >= 0 && ui__bar_repeat(&c->bar[d]))
		go(w, c->bar[X].len ? c->bar[X].pos : c->pos[X],
		   c->bar[Y].len ? c->bar[Y].pos : c->pos[Y]);
	ui_every(50, bar_again, w);
}

/* ---- the mouse and the keys ---- */

static void tell(struct ui *w, int what, int x, int y, int clicks, int wheel)
{
	struct canvas *c = V(w);
	int in = c->all[X] || c->all[Y] ? 2 : 0;
	struct ui_mouse m = { what, x - w->at[X] - in + c->pos[X],
			      y - w->at[Y] - in + c->pos[Y],
			      c->button, clicks, c->keys, wheel };

	if (w->fn_mouse)
		w->fn_mouse(w, &m);
}

static void canvas_press(struct ui *w, const struct ui_mouse *m)
{
	struct canvas *c = V(w);
	int d;

	if (m->what == UI_MOVE) {
		c->button = 0;
		c->keys = m->keys;
		tell(w, UI_MOVE, m->x, m->y, 0, 0);
		return;
	}
	for (d = X; d <= Y; d++)
		if (ui__bar_hit(&c->bar[d], m->x, m->y)) {
			c->on_bar = d;
			if (m->button != 1)
				return;
			c->bar[X].pos = c->pos[X];
			c->bar[Y].pos = c->pos[Y];
			if (ui__bar_press(&c->bar[d], m->x, m->y))
				go(w, c->bar[X].pos, c->bar[Y].pos);
			if (c->bar[d].rep)
				ui_after(350, bar_again, w);
			return;
		}
	c->on_bar = -1;
	c->button = m->button;
	c->keys = m->keys;
	tell(w, UI_PRESS, m->x, m->y, m->clicks, 0);
}

static void canvas_drag(struct ui *w, int x, int y)
{
	struct canvas *c = V(w);

	if (c->on_bar >= 0) {
		if (ui__bar_drag(&c->bar[c->on_bar], x, y))
			go(w, c->bar[X].pos, c->bar[Y].pos);
		return;
	}
	tell(w, UI_DRAG, x, y, 0, 0);
}

static void canvas_release(struct ui *w, int x, int y)
{
	struct canvas *c = V(w);

	ui_stop(bar_again, w);
	if (c->on_bar < 0)
		tell(w, UI_RELEASE, x, y, 0, 0);
	c->on_bar = -1;
}

static void canvas_wheel(struct ui *w, int d)
{
	struct canvas *c = V(w);

	if ((SxKeyMods() & MWKMOD_CTRL) && w->fn_mouse) {	/* to zoom */
		c->button = 0;
		c->keys = UI_CTRL;
		tell(w, UI_WHEEL, w->at[X], w->at[Y], 0, d);
	} else if (c->bar[Y].len) {
		go(w, c->pos[X], c->pos[Y] + d * 48);
	} else {
		c->button = c->keys = 0;
		tell(w, UI_WHEEL, w->at[X], w->at[Y], 0, d);
	}
}

/* keys the program didn't use move the picture */
static int canvas_key(struct ui *w, int key, int keys)
{
	struct canvas *c = V(w);
	int x = c->pos[X], y = c->pos[Y], page = c->see[Y] - 16;

	(void)keys;
	switch (key) {
	case UI_KEY_LEFT:	x -= 16; break;
	case UI_KEY_RIGHT:	x += 16; break;
	case UI_KEY_UP:		y -= 16; break;
	case UI_KEY_DOWN:	y += 16; break;
	case UI_KEY_PAGEUP:	y -= page; break;
	case UI_KEY_PAGEDOWN:	y += page; break;
	case UI_KEY_HOME:	x = y = 0; break;
	case UI_KEY_END:	y = c->all[Y]; break;
	default:
		return 0;
	}
	if (!c->bar[X].len && !c->bar[Y].len)
		return 0;
	go(w, x, y);
	return 1;
}

/* ---- the rest ---- */

static void canvas_measure(struct ui *w)
{
	struct canvas *c = V(w);
	int d, big = c->all[X] || c->all[Y];

	for (d = X; d <= Y; d++) {
		w->want[d] = c->asked[d];
		w->least[d] = big && c->asked[d] > 64 ? 64 : c->asked[d];
	}
}

static void canvas_place(struct ui *w)
{
	struct canvas *c = V(w);

	arrange(w);
	if (c->fn_size && (w->size[X] != c->was[X] || w->size[Y] != c->was[Y])) {
		c->was[X] = w->size[X];
		c->was[Y] = w->size[Y];
		c->fn_size(w);
	}
}

static void canvas_show(struct ui *w, int on)
{
	struct canvas *c = V(w);
	int in = c->all[X] || c->all[Y] ? 2 : 0;

	if (on && !c->wid) {
		c->wid = GrNewWindow(WIN(w->win)->wid, w->at[X] + in, w->at[Y] + in,
				     c->see[X], c->see[Y], 0, C_FACE, 0);
		GrSelectEvents(c->wid, GR_EVENT_MASK_EXPOSURE);
		ui__more_events(w, c->wid);
	}
	if (on && !c->mapped)
		GrMapWindow(c->wid);
	if (!on && c->mapped)
		GrUnmapWindow(c->wid);
	c->mapped = on;
}

static void canvas_free(struct ui *w)
{
	struct canvas *c = V(w);

	if (!c->wid)
		return;
	ui__no_events(c->wid);
	GrDestroyWindow(c->wid);	/* it may have gone with its window */
}

static const struct ops canvas_ops = {
	.name = "a canvas",
	.flags = F_KEYS | F_WIDE | F_TALL | F_MOUSE,
	.measure = canvas_measure, .place = canvas_place, .draw = canvas_draw,
	.expose = exposed, .show = canvas_show, .key = canvas_key,
	.press = canvas_press, .drag = canvas_drag, .release = canvas_release,
	.wheel = canvas_wheel, .free = canvas_free,
};

struct ui *ui_canvas(struct ui *in, int width, int height,
		     void (*draw)(struct ui *c, int x, int y, int w, int h))
{
	struct ui *w = ui__new(in, &canvas_ops, sizeof(struct canvas));

	V(w)->asked[X] = width;
	V(w)->asked[Y] = height;
	V(w)->on_bar = -1;
	w->fn_draw = draw;
	return w;
}

void ui_extent(struct ui *w, int width, int height)
{
	struct canvas *c = V(w);
	int edge;

	if (ui__wrong(w, &canvas_ops, "ui_extent"))
		return;
	edge = !c->all[X] && !c->all[Y];
	if (c->all[X] == width && c->all[Y] == height)
		return;
	c->all[X] = width;
	c->all[Y] = height;
	if (w->size[X])
		arrange(w);
	if (edge)
		ui__layout(w);
	ui__expose(w->win, w->at[X], w->at[Y], w->size[X], w->size[Y]);
}

void ui_on_resize(struct ui *w, ui_fn fn)
{
	if (!ui__wrong(w, &canvas_ops, "ui_on_resize"))
		V(w)->fn_size = fn;
}

void ui_scroll_to(struct ui *w, int x, int y)
{
	if (!ui__wrong(w, &canvas_ops, "ui_scroll_to"))
		go(w, x, y);
}

int ui_scroll_x(struct ui *w)
{
	return w->ops == &canvas_ops ? V(w)->pos[X] : 0;
}

int ui_scroll_y(struct ui *w)
{
	return w->ops == &canvas_ops ? V(w)->pos[Y] : 0;
}

void ui_redraw(struct ui *w)
{
	if (!w)
		return;
	if (w->ops == &canvas_ops)
		exposed(w, 0, 0, V(w)->see[X], V(w)->see[Y]);
	else
		ui__dirty(w);
}

int ui_undrawn(struct ui *w, int *x, int *y, int *wd, int *ht)
{
	struct canvas *c = V(w);

	if (ui__wrong(w, &canvas_ops, "ui_undrawn") || c->ex.x0 >= c->ex.x1)
		return 0;
	*x = c->ex.x0 + c->pos[X];
	*y = c->ex.y0 + c->pos[Y];
	*wd = c->ex.x1 - c->ex.x0;
	*ht = c->ex.y1 - c->ex.y0;
	return 1;
}

void ui_copy_area(struct ui *w, int x, int y, int wd, int ht, int tox, int toy)
{
	struct canvas *c = V(w);

	if (!ui__wrong(w, &canvas_ops, "ui_copy_area") && c->wid)
		ui__copy(c->wid, x - c->pos[X], y - c->pos[Y], wd, ht,
			 tox - c->pos[X], toy - c->pos[Y]);
}

void ui_redraw_area(struct ui *w, int x, int y, int wd, int ht)
{
	if (w->ops == &canvas_ops)
		exposed(w, x - V(w)->pos[X], y - V(w)->pos[Y], wd, ht);
	else
		ui__dirty(w);
}

void ui_on_mouse(struct ui *w, void (*fn)(struct ui *c, const struct ui_mouse *m))
{
	w->fn_mouse = fn;
}

void ui_on_draw(struct ui *w, void (*draw)(struct ui *c, int x, int y, int wd, int ht))
{
	if (!w)
		return;
	w->fn_draw = draw;
	ui_redraw(w);
}

/* ---- the icon beside the clock ---- */

struct tray {
	GR_WINDOW_ID wid;
};
#define R(w)	((struct tray *)(w)->more)

unsigned ui_window_id(struct ui *w)
{
	if (w->ops == &canvas_ops)
		return V(w)->wid;
	if (w->ops->flags & F_TRAY)
		return R(w)->wid;
	return WIN(w->win)->wid;
}

static void tray_draw(struct ui *w)
{
	if (!R(w)->wid)
		return;
	if (w->fn_draw) {
		w->fn_draw(w, 0, 0, 16, 16);
	} else if (w->art) {
		ui__fill(R(w)->wid, C_FACE, 0, 0, 16, 16);
		ui__art(R(w)->wid, 0, 0, 16, w->art, 0);
	}
}

static void tray_expose(struct ui *w, int x, int y, int wd, int ht)
{
	(void)x, (void)y, (void)wd, (void)ht;
	tray_draw(w);
}

static void tray_press(struct ui *w, const struct ui_mouse *m)
{
	if (m->button == 1)
		ui__change(w);
}

static void tray_show(struct ui *w, int on)
{
	if (on || !R(w)->wid)
		return;
	ui__no_events(R(w)->wid);
	GrDestroyWindow(R(w)->wid);
	R(w)->wid = 0;
}

static const struct ops tray_ops = {
	.name = "a tray icon",
	.flags = F_TRAY, .draw = tray_draw, .expose = tray_expose,
	.press = tray_press, .show = tray_show,
};

struct ui *ui_tray(const char *art, const char *text, ui_fn clicked)
{
	GR_WINDOW_ID bar;
	struct ui *w;

	ui__open();
	bar = SxTray();
	if (!bar)
		return NULL;
	w = ui__new(NULL, &tray_ops, sizeof(struct tray));
	w->art = art;
	w->fn = clicked;
	w->size[X] = w->size[Y] = 16;
	w->seen = 1;
	/* out of sight: the desktop gives it its place */
	R(w)->wid = GrNewWindow(bar, -20, 0, 16, 16, 0, C_FACE, 0);
	GrSelectEvents(R(w)->wid, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_ENTER |
		       GR_EVENT_MASK_MOUSE_EXIT);
	ui__more_events(w, R(w)->wid);
	GrMapWindow(R(w)->wid);
	if (text)
		ui_tip(w, text);
	return w;
}
