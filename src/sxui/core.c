/*
 * core.c - the program, its windows, and what happens to them: events,
 * where the keys go, timers, painting.
 *
 * One pass of ui__step() gives windows that need it their layout, shows new
 * ones, takes one event and calls whoever it is for. Only when no event is
 * waiting, or drawing has waited for DRAW_MS, is what changed drawn. So
 * holding a key down in a list draws the rows it stops at, not each one the
 * laptop is too slow to show.
 *
 * A thing that is closed may be the one whose function is running, or one
 * that function goes on to use. So it only disappears from the screen and
 * from its window, and its memory is freed once no function of the program
 * is running (depth is 0).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

#include "ui.h"

#define DRAW_MS		100
#define DOUBLE_MS	450		/* two clicks this close are a double one */

GR_GC_ID ui__gc;
struct ui *ui__modal;
struct ui *ui__windows;
int (*ui__popup_event)(GR_EVENT *ev);
void (*ui__popup_close)(void);
void (*ui__tip)(struct ui *w, int rootx, int rooty);
int (*ui__menu_key)(struct ui *win, int key, int keys);
void (*ui__context)(struct ui *w, int rootx, int rooty);

static const char *app_icon;
static int is_open, quitting, status, depth;
static struct ui *graves;		/* closed, to be freed */
static int ntrays;

struct timer {
	struct timer *next;
	ui_fn fn;
	struct ui *w;
	long every, due;
	int once, dead;
};
static struct timer *timers;

struct watch {
	struct watch *next;
	int fd;
	void (*fn)(int fd);
};
static struct watch *watches;

/* the windows of canvases and tray icons */
struct extra {
	struct extra *next;
	GR_WINDOW_ID wid;
	struct ui *w;
};
static struct extra *extras;

/* ---- small things ---- */

void *ui__alloc(size_t n)
{
	void *p = calloc(1, n ? n : 1);

	if (!p) {
		fprintf(stderr, "Out of memory\n");
		exit(1);
	}
	return p;
}

char *ui__strdup(const char *s)
{
	size_t n = strlen(s) + 1;

	return memcpy(ui__alloc(n), s, n);
}

/* goes on from 0 when it is full, so compare differences */
long ui__ms(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return (long)((unsigned long)tv.tv_sec * 1000 + tv.tv_usec / 1000);
}

static long since(long then)
{
	return (long)(int)((unsigned)ui__ms() - (unsigned)then);
}

/*
 * Moves a part of a window. Where something has just been uncovered, the
 * server has cleared the window and says so with an exposure, which may still
 * be on its way: then the copy moves the cleared part along, and the exposure
 * tells only where it was before. So an exposure soon after a copy counts for
 * the whole window (after_copy).
 */
static GR_WINDOW_ID copied;
static long copied_at;

void ui__copy(GR_WINDOW_ID wid, int x, int y, int w, int h, int tox, int toy)
{
	GrCopyArea(wid, ui__gc, tox, toy, w, h, wid, x, y, MWROP_COPY);
	copied = wid;
	copied_at = ui__ms();
}

static int after_copy(GR_WINDOW_ID wid)
{
	return copied == wid && since(copied_at) < 2000;
}

void ui__open(void)
{
	if (is_open)
		return;
	is_open = 1;
	if (GrOpen() < 0) {
		fprintf(stderr, "This program needs the desktop.\n");
		exit(1);
	}
	ui__gc = GrNewGC();
	GrSetGCUseBackground(ui__gc, GR_FALSE);
	ui__use_font(0);
	C_SEL = GrGetSysColor(GR_COLOR_HIGHLIGHT);
	C_SELTEXT = GrGetSysColor(GR_COLOR_HIGHLIGHTTEXT);
	C_CAP = GrGetSysColor(GR_COLOR_ACTIVECAPTION);
	C_CAPTEXT = GrGetSysColor(GR_COLOR_ACTIVECAPTIONTEXT);
}

int ui__keys(GR_KEYMOD m)
{
	return (m & MWKMOD_SHIFT ? UI_SHIFT : 0) | (m & MWKMOD_CTRL ? UI_CTRL : 0) |
		(m & MWKMOD_ALT ? UI_ALT : 0);
}

/* ---- the tree ---- */

static struct ui *attach(struct ui *in, const struct ops *ops, size_t more, int order)
{
	struct ui *w = ui__alloc(sizeof(*w)), **p;

	w->ops = ops;
	w->up = in;
	w->win = in ? in->win : w;
	w->share = -1;
	w->order = order;
	w->dirty = 1;
	if (more)
		w->more = ui__alloc(more);
	if (in) {
		for (p = &in->first; *p && (*p)->order <= order; p = &(*p)->next)
			;
		w->next = *p;
		*p = w;
		ui__layout(w);
	}
	return w;
}

/* a call that is for another kind of thing: say so, and do nothing */
int ui__wrong(struct ui *w, const struct ops *ops, const char *call)
{
	if (w && w->ops == ops)
		return 0;
	if (w)
		fprintf(stderr, "sxui: %s() is for %s, not for %s\n", call,
			ops->name, w->ops->name);
	return 1;
}

struct ui *ui__new(struct ui *in, const struct ops *ops, size_t more)
{
	if (in && !(in->ops->flags & F_BOX)) {
		fprintf(stderr, "sxui: %s can't go into %s\n", ops->name, in->ops->name);
		in = in->up;
	}
	if (in && in->ops->flags & F_WIN)
		in = WIN(in)->body;
	return attach(in, ops, more, 0);
}

/* one of the bars around a window's body */
struct ui *ui__part(struct ui *win, const struct ops *ops, size_t more, int order)
{
	return attach(win->win, ops, more, order);
}

/* is w in box, or box itself? */
int ui__in(struct ui *w, struct ui *box)
{
	for (; w; w = w->up)
		if (w == box)
			return 1;
	return 0;
}

int ui__shown(struct ui *w)
{
	for (; w; w = w->up)
		if (w->hidden || w->dead)
			return 0;
	return 1;
}

int ui__usable(struct ui *w)
{
	for (; w; w = w->up)
		if (w->hidden || w->dead || w->off)
			return 0;
	return 1;
}

/* the deepest thing at this place of the window */
struct ui *ui__at(struct ui *win, int x, int y)
{
	struct ui *w = win, *c;

	for (;;) {
		for (c = w->first; c; c = c->next)
			if (ui__visible(c) && !c->cut && x >= c->at[X] && y >= c->at[Y] &&
			    x < c->at[X] + c->size[X] && y < c->at[Y] + c->size[Y])
				break;
		if (!c)
			return w;
		w = c;
	}
}

/* ---- what has to be drawn, or laid out ---- */

static struct window *win_of(struct ui *w)
{
	return w->win->ops->flags & F_WIN ? WIN(w->win) : NULL;
}

void ui__dirty(struct ui *w)
{
	struct window *v = win_of(w);

	w->dirty = 1;
	if (v)
		v->need_paint = 1;
	else if (w->ops->draw)
		w->ops->draw(w);	/* a tray icon */
}

void ui__layout(struct ui *w)
{
	struct window *v = win_of(w);

	if (v)
		v->need_layout = 1;
}

void ui__expose(struct ui *win, int x, int y, int w, int h)
{
	struct window *v = win_of(win);

	if (!v || w <= 0 || h <= 0)
		return;
	if (!v->exposed) {
		v->ex.x0 = x;
		v->ex.y0 = y;
		v->ex.x1 = x + w;
		v->ex.y1 = y + h;
	} else {
		if (x < v->ex.x0)
			v->ex.x0 = x;
		if (y < v->ex.y0)
			v->ex.y0 = y;
		if (x + w > v->ex.x1)
			v->ex.x1 = x + w;
		if (y + h > v->ex.y1)
			v->ex.y1 = y + h;
	}
	v->exposed = v->need_paint = 1;
}

/* the window's grey there, and then whatever is there now */
void ui__erase(struct ui *win, int x, int y, int w, int h)
{
	struct window *v = win_of(win);

	if (!v || w <= 0 || h <= 0)
		return;
	if (v->mapped)
		GrClearArea(v->wid, x, y, w, h, GR_FALSE);
	ui__expose(win, x, y, w, h);
}

/* all of w and what is in it, not only what has changed */
void ui__anew(struct ui *w)
{
	if (ui__shown(w))
		ui__expose(w->win, w->at[X], w->at[Y], w->size[X], w->size[Y]);
	ui__dirty(w);
}

/* tell those who want to know (canvases have a window) what is in sight */
static void tell_shown(struct ui *w, int on)
{
	struct ui *c;

	on = on && ui__visible(w) && !w->cut;
	if (w->ops->show && (w->seen != on || on)) {
		w->seen = on;
		w->ops->show(w, on);
	}
	for (c = w->first; c; c = c->next)
		tell_shown(c, on);
}

/* ---- windows ---- */

static struct ui *window_at(GR_WINDOW_ID wid)
{
	struct ui *w;

	for (w = ui__windows; w; w = WIN(w)->next)
		if (WIN(w)->wid == wid)
			return w;
	return NULL;
}

static void select_events(struct window *v)
{
	GR_EVENT_MASK m = GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
		GR_EVENT_MASK_FOCUS_IN | GR_EVENT_MASK_FOCUS_OUT |
		GR_EVENT_MASK_UPDATE | GR_EVENT_MASK_CLOSE_REQ |
		GR_EVENT_MASK_WHEEL;

	/* every step of the mouse is an event: only when somebody asks */
	if (v->grab || v->moves || v->tips)
		m |= GR_EVENT_MASK_MOUSE_MOTION | GR_EVENT_MASK_MOUSE_EXIT;
	if (m != v->mask && v->wid)
		GrSelectEvents(v->wid, m);
	v->mask = v->wid ? m : 0;
}

/* its place on the screen: a dialog over its owner */
static void find_place(struct ui *win, int *x, int *y)
{
	struct window *v = WIN(win);
	struct ui *o = v->owner;
	int w = win->size[X], h = win->size[Y];
	static int nth;

	*x = (SCR_W - w) / 2 - 4;
	*y = (SCR_H - h) / 2 - 10;
	if (o && WIN(o)->mapped) {
		GR_WINDOW_INFO wi, fi;

		GrGetWindowInfo(WIN(o)->wid, &wi);
		if (wi.parent != GR_ROOT_WINDOW_ID) {
			GrGetWindowInfo(wi.parent, &fi);
			wi.x += fi.x;
			wi.y += fi.y;
		}
		*x = wi.x + (wi.width - w) / 2;
		*y = wi.y + (wi.height - h) / 3;
	} else if (!v->is_dialog) {
		/* not all windows of all programs in one place */
		int k = (getpid() + nth++) % 6;

		*x += (k - 2) * 16;
		*y += (k - 2) * 12;
	}
	if (*x + w > SCR_W - 6)
		*x = SCR_W - 6 - w;
	if (*y + h > SCR_H - 24)
		*y = SCR_H - 24 - h;
	if (*x < 0)
		*x = 0;
	if (*y < 0)
		*y = 0;
}

static void open_window(struct ui *win)
{
	struct window *v = WIN(win);
	GR_WM_PROPS props = GR_WM_PROPS_APPFRAME | GR_WM_PROPS_CAPTION |
		GR_WM_PROPS_CLOSEBOX | (v->fixed ? GR_WM_PROPS_NORESIZE : 0);
	int x, y;

	if (!v->is_dialog && !v->fixed)
		props |= GR_WM_PROPS_MAXIMIZE;
	find_place(win, &x, &y);
	v->wid = GrNewWindowEx(props, win->text, GR_ROOT_WINDOW_ID, x, y,
			       win->size[X], win->size[Y], C_FACE);
	if (v->owner && WIN(v->owner)->wid)
		SxSetOwner(v->wid, WIN(v->owner)->wid, 1);
	if (app_icon)
		SxSetIcon(v->wid, app_icon);
	select_events(v);
}

/* sizes and places, when something that matters to them has changed */
void ui__settle(struct ui *win)
{
	struct window *v = WIN(win);
	int d, size[2];
	static const int most[2] = { SCR_W - 8, SCR_H - 26 };

	if (!v->need_layout)
		return;
	v->need_layout = 0;
	ui__measure(win);
	for (d = X; d <= Y; d++) {
		int want = win->want[d];

		size[d] = win->size[d];
		if (!v->sized && (v->fixed || !v->mapped || size[d] < want))
			size[d] = want;
		if (size[d] < win->least[d])
			size[d] = win->least[d];
		if (size[d] > most[d] && !(v->mapped && size[d] <= win->size[d]))
			size[d] = most[d];
	}
	if (size[X] != win->size[X] || size[Y] != win->size[Y]) {
		win->size[X] = size[X];
		win->size[Y] = size[Y];
		if (v->wid)
			GrResizeWindow(v->wid, size[X], size[Y]);
	}
	ui__place(win, 0, 0, size[X], size[Y]);
	if (!v->wid && v->wanted)
		open_window(win);
	if (v->wid && !v->fixed && (v->least[X] != win->least[X] ||
				    v->least[Y] != win->least[Y])) {
		v->least[X] = win->least[X];
		v->least[Y] = win->least[Y];
		SxSetMinSize(v->wid, v->least[X] < most[X] ? v->least[X] : most[X],
			     v->least[Y] < most[Y] ? v->least[Y] : most[Y]);
	}
	if (v->wid)
		tell_shown(win, 1);
}

/* before all others, with the keyboard, and not minimized */
static void to_front(struct window *v)
{
	GR_WINDOW_INFO info;

	GrGetWindowInfo(v->wid, &info);
	if (info.parent != GR_ROOT_WINDOW_ID)
		GrMapWindow(info.parent);	/* its frame */
	GrRaiseWindow(v->wid);
	GrSetFocus(v->wid);
	v->front = 0;
}

static void show_windows(void)
{
	struct ui *w;

	for (w = ui__windows; w; w = WIN(w)->next) {
		struct window *v = WIN(w);

		if (v->wanted && !v->wid)
			v->need_layout = 1;
		if (v->wid || v->wanted)
			ui__settle(w);
		if (v->wanted && !v->mapped) {
			v->mapped = 1;
			if (!v->focus)
				ui__next_focus(w, 0);
			/* not the tabs, but what is on the page */
			if (v->focus && v->focus->ops->flags & F_BOX)
				ui__next_focus(w, 0);
			GrMapWindow(v->wid);
			if (v->full)		/* only now it has a frame */
				SxFullScreen(v->wid, 1);
			if (v->front)
				to_front(v);
		} else if (v->wanted && v->front) {
			to_front(v);
		} else if (!v->wanted && v->mapped) {
			v->mapped = 0;
			GrUnmapWindow(v->wid);
		}
	}
}

static void paint(struct ui *win)
{
	struct window *v = WIN(win);
	struct box ex = v->ex;
	int exposed = v->exposed;

	if (!v->need_paint || !v->mapped)
		return;
	v->need_paint = v->exposed = 0;
	ui__draw_tree(win, exposed ? &ex : NULL);
}

/* the window: menu bar, tool bar, body and status line, one under the other */
static void window_measure(struct ui *w)
{
	int wide;

	ui__col_ops.measure(w);
	/* the title and the buttons beside it */
	wide = ui__tw(UI_BOLD, w->text, -1) + (WIN(w)->fixed ? 30 : 66);
	if (wide > 300)
		wide = 300;
	if (w->want[X] < wide)
		w->want[X] = wide;
}

static void window_place(struct ui *w) { ui__col_ops.place(w); }

static const struct ops window_ops = {
	.name = "a window",
	.flags = F_BOX | F_WIN, .measure = window_measure, .place = window_place,
};

struct ui *ui__new_window(const char *title, struct ui *owner)
{
	struct ui *w, **p;
	struct window *v;

	ui__open();
	w = attach(NULL, &window_ops, sizeof(*v), 0);
	v = WIN(w);
	w->text = ui__strdup(title);
	v->body = attach(w, &ui__col_ops, 0, ORD_BODY);
	v->body->share = 1;
	v->body->gap = 6;
	v->body->edge[X][0] = v->body->edge[X][1] =
		v->body->edge[Y][0] = v->body->edge[Y][1] = 8;
	v->owner = owner;
	v->need_layout = 1;
	for (p = &ui__windows; *p; p = &WIN(*p)->next)
		;
	*p = w;
	return w;
}

struct ui *ui_window(const char *title)
{
	struct ui *w = ui__new_window(title, NULL);

	WIN(w)->wanted = 1;
	return w;
}

void ui_size(struct ui *win, int width, int height)
{
	struct window *v = WIN(win->win);

	win = win->win;
	if (win->size[X] == width && win->size[Y] == height)
		return;
	v->sized = 1;
	win->size[X] = width;
	win->size[Y] = height;
	if (v->wid)
		GrResizeWindow(v->wid, width, height);
	v->need_layout = 1;
}

void ui_fixed(struct ui *win)
{
	WIN(win->win)->fixed = 1;
}

void ui_full(struct ui *win, int on)
{
	struct window *v = WIN(win->win);

	v->full = on;
	if (v->wid)
		SxFullScreen(v->wid, on);
}

void ui_on_close(struct ui *win, int (*fn)(struct ui *win))
{
	WIN(win->win)->fn_close = fn;
}

struct ui *ui_window_of(struct ui *w)
{
	return w->win;
}

/* ---- closing ---- */

static void free_tree(struct ui *w)
{
	struct ui *c;

	while ((c = w->first)) {
		w->first = c->next;
		free_tree(c);
	}
	if (w->ops->free)
		w->ops->free(w);
	free(w->more);
	free(w->text);
	free(w->tip);
	free(w);
}

static void bury(void)
{
	struct ui *w;
	struct timer **p, *t;

	if (depth)
		return;
	while ((w = graves)) {
		graves = w->next;
		free_tree(w);
	}
	for (p = &timers; (t = *p); ) {
		if (t->dead) {
			*p = t->next;
			free(t);
		} else {
			p = &t->next;
		}
	}
}

/* its timers and windows stop at once */
static void silence(struct ui *w)
{
	struct ui *c;
	struct timer *t;

	w->dead = 1;
	for (t = timers; t; t = t->next)
		if (t->w == w)
			t->dead = 1;
	if (w->ops->show && w->seen) {
		w->seen = 0;
		w->ops->show(w, 0);
	}
	for (c = w->first; c; c = c->next)
		silence(c);
}

void ui_close(struct ui *w)
{
	struct window *v;
	struct ui **p, *o;

	if (!w || w->dead)
		return;
	v = win_of(w);
	if (ui__popup_close)
		ui__popup_close();
	if (ui__tip)
		ui__tip(NULL, 0, 0);
	if (w->ops->flags & F_WIN) {
		/* its dialogs first */
		for (o = ui__windows; o; o = WIN(o)->next)
			if (WIN(o)->owner == w && !o->dead) {
				ui_close(o);
				o = ui__windows;
				if (!o)
					break;
			}
		silence(w);
		for (p = &ui__windows; *p != w; p = &WIN(*p)->next)
			;
		*p = v->next;
		if (v->wid)
			GrDestroyWindow(v->wid);
		v->wid = 0;
	} else {
		int next = v && ui__in(v->focus, w);

		silence(w);
		if (w->ops->flags & F_TRAY)
			ntrays--;
		if (w->up) {
			for (p = &w->up->first; *p != w; p = &(*p)->next)
				;
			*p = w->next;
		}
		if (v) {
			if (v->grab && ui__in(v->grab, w))
				v->grab = NULL;
			if (v->deflt && ui__in(v->deflt, w))
				v->deflt = NULL;
			if (next) {
				v->focus = NULL;
				ui__next_focus(w->win, 0);
			}
			ui__erase(w->win, w->at[X], w->at[Y], w->size[X], w->size[Y]);
			v->need_layout = 1;
		}
	}
	w->next = graves;
	graves = w;
}

/* ---- the program's functions ---- */

void ui__call(ui_fn fn, struct ui *w)
{
	if (!fn)
		return;
	depth++;
	fn(w);
	depth--;
}

void ui__change(struct ui *w)
{
	ui__call(w->fn, w);
}

/* ---- timers and files ---- */

static void add_timer(long ms, ui_fn fn, struct ui *w, int once)
{
	struct timer *t;

	ui_stop(fn, w);
	t = ui__alloc(sizeof(*t));
	t->fn = fn;
	t->w = w;
	t->every = ms < 1 ? 1 : ms;
	t->due = ui__ms() + ms;
	t->once = once;
	t->next = timers;
	timers = t;
}

void ui_every(long ms, ui_fn fn, struct ui *w)
{
	add_timer(ms, fn, w, 0);
}

void ui_after(long ms, ui_fn fn, struct ui *w)
{
	add_timer(ms, fn, w, 1);
}

void ui_stop(ui_fn fn, struct ui *w)
{
	struct timer *t;

	for (t = timers; t; t = t->next)
		if (t->fn == fn && t->w == w)
			t->dead = 1;
}

/* call those that are due; how long until the next, or -1 */
static long run_timers(void)
{
	struct timer *t;
	long next = -1;

	for (t = timers; t; t = t->next) {
		long left;

		if (t->dead)
			continue;
		left = -since(t->due);
		/* the clock was set (NTP): not hours of waiting, or of calls */
		if (left > t->every) {
			t->due = ui__ms() + t->every;
			left = t->every;
		}
		if (left <= 0) {
			if (t->once) {
				t->dead = 1;
			} else {
				t->due += t->every;
				if (since(t->due) > 0)
					t->due = ui__ms() + t->every;
				left = -since(t->due);
			}
			ui__call(t->fn, t->w);
			if (t->dead)
				continue;
			if (left < 1)
				left = 1;
		}
		if (next < 0 || left < next)
			next = left;
	}
	return next;
}

void ui_watch(int fd, void (*fn)(int fd))
{
	struct watch *a = ui__alloc(sizeof(*a));

	ui__open();
	ui_unwatch(fd);
	a->fd = fd;
	a->fn = fn;
	a->next = watches;
	watches = a;
	GrRegisterInput(fd);
}

void ui_unwatch(int fd)
{
	struct watch **p, *a;

	for (p = &watches; (a = *p); p = &a->next)
		if (a->fd == fd) {
			*p = a->next;
			free(a);
			GrUnregisterInput(fd);
			return;
		}
}

/* ---- the keyboard's place ---- */

int ui__has_focus(struct ui *w)
{
	struct window *v = win_of(w);

	return v && v->focus == w && v->active;
}

static void set_focus(struct ui *win, struct ui *w)
{
	struct window *v = WIN(win);
	struct ui *old = v->focus;

	if (old == w)
		return;
	v->focus = w;
	if (old) {
		if (old->ops->focus)
			old->ops->focus(old, 0);
		ui__dirty(old);
	}
	if (w) {
		if (w->ops->focus)
			w->ops->focus(w, 1);
		ui__dirty(w);
	}
}

/* a canvas only when the program asked for its keys */
static int can_focus(struct ui *w)
{
	return (w->ops->flags & F_KEYS) && ui__usable(w) && !w->cut &&
		(!(w->ops->flags & F_MOUSE) || w->fn_key);
}

/* the next thing in the tree after w, into its children */
static struct ui *walk(struct ui *win, struct ui *w)
{
	if (w->first)
		return w->first;
	while (w != win && !w->next)
		w = w->up;
	return w == win ? win : w->next;
}

/* does the Tab key go to it? Not into the tool bar */
static int tab_stops(struct ui *w)
{
	struct ui *p = w;

	while (p->up && p->up != p->win)
		p = p->up;
	return can_focus(w) && p->order != ORD_TOOLS;
}

/* the next thing that takes keys, or the one before; 0: there is no other */
int ui__next_focus(struct ui *win, int back)
{
	struct window *v = WIN(win);
	struct ui *w, *from = v->focus ? v->focus : win, *last = NULL;

	for (w = walk(win, from); ; w = walk(win, w)) {
		if (w == from)
			break;
		if (tab_stops(w)) {
			last = w;
			if (!back)
				break;
		}
	}
	if (!last)
		return 0;
	set_focus(win, last);
	return 1;
}

int ui__alone(struct ui *w)
{
	struct ui *c;

	for (c = walk(w->win, w); c != w; c = walk(w->win, c))
		if (tab_stops(c))
			return 0;
	return 1;
}

void ui_focus(struct ui *w)
{
	struct window *v = win_of(w);

	if (!v)
		return;
	if (w->ops->flags & F_WIN) {
		if (v->mapped) {
			GrRaiseWindow(v->wid);
			GrSetFocus(v->wid);
		}
		return;
	}
	set_focus(w->win, w);
}

struct ui *ui_focused(struct ui *win)
{
	struct window *v = win_of(win);

	return v ? v->focus : NULL;
}

/* Ctrl+H, Ctrl+I and Ctrl+M make the same characters as Backspace, Tab and
 * Enter: here they are the letters, with UI_CTRL, so that a program can tell */
static int which_key(const GR_EVENT *ev)
{
	int c = ev->keystroke.ch, code = ev->keystroke.scancode;

	return (c == 8 && code == 35) || (c == 9 && code == 23) || (c == 13 && code == 50) ?
		c + 96 : c;
}

/* the thing itself, then menus, then what the window does with it */
static void key_down(struct ui *win, int key, int keys)
{
	struct window *v = WIN(win);
	struct ui *f = v->focus;
	int used = 0;

	if (f && !ui__usable(f)) {
		ui__next_focus(win, 0);
		f = v->focus;
		if (f && !ui__usable(f))
			f = NULL;
	}
	if (f && f->fn_key) {
		depth++;
		used = f->fn_key(f, key, keys);
		depth--;
	}
	if (!used && !win->dead && f && f->ops->key && !(keys & UI_ALT))
		used = f->ops->key(f, key, keys);
	if (!used && !win->dead && ui__menu_key)
		used = ui__menu_key(win, key, keys);
	if (used || win->dead)
		return;
	if (key == UI_KEY_TAB && !(keys & (UI_CTRL | UI_ALT))) {
		ui__next_focus(win, keys & UI_SHIFT);
		return;
	}
	if (key == UI_KEY_ENTER && v->deflt && ui__usable(v->deflt)) {
		ui__change(v->deflt);
		return;
	}
	if (key == UI_KEY_ESC && v->is_dialog) {
		ui_done(win, 0);
		return;
	}
	if (win->fn_key) {
		depth++;
		win->fn_key(win, key, keys);
		depth--;
	}
}

/* ---- the mouse ---- */

static void mouse_to(struct ui *w, const struct ui_mouse *in,
		     void (*fn)(struct ui *w, const struct ui_mouse *m))
{
	struct ui_mouse m = *in;

	depth++;
	fn(w, &m);
	depth--;
}

static int buttons(GR_BUTTON b)
{
	return b & GR_BUTTON_L ? 1 : b & GR_BUTTON_R ? 2 : 3;
}

static void button_down(struct ui *win, GR_EVENT_BUTTON *ev)
{
	struct window *v = WIN(win);
	struct ui *w = ui__at(win, ev->x, ev->y), *c;
	struct ui_mouse m = { UI_PRESS, ev->x, ev->y, buttons(ev->changebuttons),
			      1, ui__keys(ev->modifiers), 0 };
	static struct ui *last;
	static GR_TIMEOUT last_time;
	static int last_x, last_y, last_button, clicks;

	if (ui__tip)
		ui__tip(NULL, 0, 0);
	if (ev->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		m.what = UI_WHEEL;
		m.wheel = ev->changebuttons & GR_BUTTON_SCROLLUP ? -1 : 1;
		for (; w && !w->ops->wheel; w = w->up)
			;
		if (w && ui__usable(w))
			w->ops->wheel(w, m.wheel);
		return;
	}
	if (w == last && m.button == last_button && ev->time - last_time < DOUBLE_MS &&
	    abs(ev->x - last_x) < 5 && abs(ev->y - last_y) < 5)
		clicks++;
	else
		clicks = 1;
	last = w;
	last_time = ev->time;
	last_x = ev->x;
	last_y = ev->y;
	last_button = m.button;
	m.clicks = clicks;
	if (!ui__usable(w))
		return;
	if (v->grab)
		return;		/* a second button during a drag */
	if (can_focus(w))
		set_focus(win, w);
	if (w->ops->press && (m.button == 1 || w->ops->flags & F_MOUSE ||
			      (m.button == 2 && w->ops->flags & F_RIGHT))) {
		v->grab = w;
		if (w->ops->drag)
			select_events(v);
		mouse_to(w, &m, w->ops->press);
	}
	if (m.button != 2 || win->dead || w->dead)
		return;
	for (c = w; c && !c->context; c = c->up)
		;
	if (c && ui__context) {
		/* the menu gets the release */
		if (v->grab && w->ops->release) {
			depth++;
			w->ops->release(w, ev->x, ev->y);
			depth--;
		}
		v->grab = NULL;
		select_events(v);
		ui__context(c, ev->rootx, ev->rooty);
	}
}

static void button_up(struct ui *win, GR_EVENT_BUTTON *ev)
{
	struct window *v = WIN(win);
	struct ui *w = v->grab;

	if (!w || ev->buttons)
		return;
	v->grab = NULL;
	select_events(v);
	if (w->ops->release) {
		depth++;
		w->ops->release(w, ev->x, ev->y);
		depth--;
	}
}

static void mouse_move(struct ui *win, GR_EVENT_MOUSE *ev)
{
	struct window *v = WIN(win);
	struct ui *w = v->grab;

	if (w) {
		if (!ev->buttons) {	/* its release got lost */
			GR_EVENT_BUTTON up = { .x = ev->x, .y = ev->y };

			button_up(win, &up);
		} else if (w->ops->drag) {
			depth++;
			w->ops->drag(w, ev->x, ev->y);
			depth--;
		}
		return;
	}
	w = ui__at(win, ev->x, ev->y);
	if (v->moves && w->fn_mouse && (w->ops->flags & F_MOUSE) && w->ops->press) {
		struct ui_mouse m = { UI_MOVE, ev->x, ev->y, 0, 0,
				      ui__keys(ev->modifiers), 0 };

		mouse_to(w, &m, w->ops->press);
	}
	if (v->tips && ui__tip && !win->dead) {
		while (w && !w->tip)
			w = w->up;
		ui__tip(w, ev->rootx, ev->rooty);
	}
}

/* ---- events ---- */

static GR_EVENT ahead;			/* read too far */
static int have_ahead;

static void next_event(GR_EVENT *ev, GR_TIMEOUT t)
{
	if (have_ahead) {
		*ev = ahead;
		have_ahead = 0;
	} else {
		GrGetNextEventTimeout(ev, t);
	}
	/* of a row of moves only the last matters */
	while (ev->type == GR_EVENT_TYPE_MOUSE_MOTION) {
		GrCheckNextEvent(&ahead);
		if (ahead.type != GR_EVENT_TYPE_MOUSE_MOTION ||
		    ahead.mouse.wid != ev->mouse.wid ||
		    ahead.mouse.buttons != ev->mouse.buttons) {
			have_ahead = ahead.type != GR_EVENT_TYPE_NONE;
			return;
		}
		*ev = ahead;
	}
}

void ui__more_events(struct ui *w, GR_WINDOW_ID wid)
{
	struct extra *e = ui__alloc(sizeof(*e));

	e->wid = wid;
	e->w = w;
	e->next = extras;
	extras = e;
	if (w->ops->flags & F_TRAY)
		ntrays++;
}

void ui__no_events(GR_WINDOW_ID wid)
{
	struct extra **p, *e;

	for (p = &extras; (e = *p); p = &e->next)
		if (e->wid == wid) {
			*p = e->next;
			free(e);
			return;
		}
}

/* the user closes a window: the program may say no */
static void close_wanted(struct ui *win)
{
	struct window *v = WIN(win);
	int go = 1;

	if (v->fn_close) {
		depth++;
		go = v->fn_close(win);
		depth--;
	}
	if (!go || win->dead)
		return;
	if (v->is_dialog)
		ui_done(win, 0);
	else
		ui_close(win);
}

/* a canvas's window, or a tray icon */
static void extra_event(struct ui *w, GR_EVENT *ev)
{
	struct ui_mouse m = { 0 };

	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (w->ops->expose && after_copy(ev->exposure.wid))
			w->ops->expose(w, 0, 0, 4096, 4096);	/* a full screen has more than SCR_H */
		else if (w->ops->expose)
			w->ops->expose(w, ev->exposure.x, ev->exposure.y,
				       ev->exposure.width, ev->exposure.height);
		return;
	case GR_EVENT_TYPE_BUTTON_DOWN:
		if (ui__tip)
			ui__tip(NULL, 0, 0);
		if (ui__modal)
			return;
		m.what = UI_PRESS;
		m.button = buttons(ev->button.changebuttons);
		m.x = ev->button.x;
		m.y = ev->button.y;
		if (m.button == 2 && w->context && ui__context)
			ui__context(w, ev->button.rootx, ev->button.rooty);
		else if (w->ops->press)
			mouse_to(w, &m, w->ops->press);
		return;
	case GR_EVENT_TYPE_MOUSE_ENTER:
	case GR_EVENT_TYPE_MOUSE_EXIT:
		if (ui__tip && w->tip)
			ui__tip(ev->type == GR_EVENT_TYPE_MOUSE_ENTER ? w : NULL,
				ev->general.rootx, ev->general.rooty);
		return;
	}
}

static void handle(GR_EVENT *ev)
{
	struct ui *win;
	struct window *v;
	struct extra *e;
	struct watch *a;

	if (ev->type == GR_EVENT_TYPE_NONE || ev->type == GR_EVENT_TYPE_TIMEOUT)
		return;
	if (ev->type == GR_EVENT_TYPE_FDINPUT) {
		for (a = watches; a; a = a->next)
			if (a->fd == ev->fdinput.fd) {
				depth++;
				a->fn(a->fd);
				depth--;
				return;
			}
		return;
	}
	if (ui__popup_event && ui__popup_event(ev))
		return;
	for (e = extras; e; e = e->next)
		if (e->wid == ev->general.wid) {
			extra_event(e->w, ev);
			return;
		}
	win = window_at(ev->general.wid);
	if (!win)
		return;
	v = WIN(win);
	/* while a dialog waits for an answer, the others are only painted */
	if (ui__modal && win != ui__modal && !ui__in_dialog(win))
		switch (ev->type) {
		case GR_EVENT_TYPE_BUTTON_DOWN:
		case GR_EVENT_TYPE_KEY_DOWN:
		case GR_EVENT_TYPE_CLOSE_REQ:
			return;
		}
	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (after_copy(ev->exposure.wid))
			ui__expose(win, 0, 0, win->size[X], win->size[Y]);
		else
			ui__expose(win, ev->exposure.x, ev->exposure.y,
				   ev->exposure.width, ev->exposure.height);
		break;
	case GR_EVENT_TYPE_UPDATE:
		if (ev->update.utype == GR_UPDATE_SIZE && ev->update.subwid == v->wid &&
		    (win->size[X] != ev->update.width || win->size[Y] != ev->update.height)) {
			win->size[X] = ev->update.width;
			win->size[Y] = ev->update.height;
			v->sized = v->need_layout = 1;
		}
		break;
	case GR_EVENT_TYPE_FOCUS_IN:
	case GR_EVENT_TYPE_FOCUS_OUT:
		v->active = ev->type == GR_EVENT_TYPE_FOCUS_IN;
		if (v->focus)
			ui__dirty(v->focus);
		if (v->deflt)
			ui__dirty(v->deflt);
		break;
	case GR_EVENT_TYPE_KEY_DOWN:
		if (ui__tip)
			ui__tip(NULL, 0, 0);
		if (ev->keystroke.ch && (ev->keystroke.ch < MWKEY_NUMLOCK ||
					 ev->keystroke.ch > MWKEY_ALTGR))
			key_down(win, which_key(ev), ui__keys(ev->keystroke.modifiers));
		break;
	case GR_EVENT_TYPE_BUTTON_DOWN:
		button_down(win, &ev->button);
		break;
	case GR_EVENT_TYPE_BUTTON_UP:
		button_up(win, &ev->button);
		break;
	case GR_EVENT_TYPE_MOUSE_MOTION:
		mouse_move(win, &ev->mouse);
		break;
	case GR_EVENT_TYPE_MOUSE_EXIT:
		if (ui__tip)
			ui__tip(NULL, 0, 0);
		break;
	case GR_EVENT_TYPE_CLOSE_REQ:
		if (ui__popup_close)
			ui__popup_close();
		close_wanted(win);
		break;
	}
}

/* ---- the loop ---- */

static long waiting;		/* since when something waits to be drawn */

static int to_draw(void)
{
	struct ui *w;

	for (w = ui__windows; w; w = WIN(w)->next)
		if (WIN(w)->need_paint && WIN(w)->mapped)
			return 1;
	return 0;
}

static void draw_all(void)
{
	struct ui *w;

	for (w = ui__windows; w; w = WIN(w)->next)
		paint(w);
	waiting = 0;
}

/* one event, or none when wait is 0 and there is none */
void ui__step(int wait)
{
	GR_EVENT ev;
	long left;

	bury();
	show_windows();
	if (to_draw()) {
		if (!waiting)
			waiting = ui__ms() | 1;
		if ((!have_ahead && !GrQueueLength()) || since(waiting) >= DRAW_MS)
			draw_all();
	}
	left = run_timers();
	/* a timer's function may have changed something, or closed it all */
	if (to_draw() || quitting)
		wait = 0;
	next_event(&ev, !wait ? GR_TIMEOUT_POLL : left < 0 ? GR_TIMEOUT_BLOCK :
		   (GR_TIMEOUT)left);
	handle(&ev);
}

static int anything(void)
{
	return ui__windows || ntrays;
}

int ui_run(void)
{
	ui__open();
	while (!quitting && anything())
		ui__step(1);
	bury();
	GrClose();
	return status;
}

void ui_quit(int st)
{
	quitting = 1;
	status = st;
}

void ui_exit(struct ui *w)
{
	if (w && w->win->ops->flags & F_WIN)
		close_wanted(w->win);
	else
		ui_quit(0);
}

int ui_tick(void)
{
	static long last;
	int n;

	if (quitting || !anything())
		return 0;
	if (last && since(last) < 50 && since(last) >= 0)
		return 1;
	depth++;		/* the caller goes on using its things */
	n = GrQueueLength();
	do {
		ui__step(0);
	} while (!quitting && --n > 0);
	show_windows();
	draw_all();
	GrFlush();
	depth--;
	last = ui__ms();
	return !quitting && anything();
}

void ui_draw_now(void)
{
	if (quitting)
		return;
	show_windows();
	draw_all();
	GrFlush();
}

/* ---- dialogs that are waited for ---- */

int ui__is_quitting(void)
{
	return quitting;
}

/* a dialog of the dialog that is waited for, shown without waiting */
int ui__in_dialog(struct ui *win)
{
	for (; win; win = WIN(win)->owner)
		if (win == ui__modal)
			return 1;
	return 0;
}

/* ---- what things hold ---- */

void ui_app(const char *id, const char *icon)
{
	ui__app_id = id;
	app_icon = icon;
}

const char *ui__app_id;

const char *ui_text(struct ui *w)
{
	const char *s = w->ops->text ? w->ops->text(w) : w->text;

	return s ? s : "";
}

void ui_set_text(struct ui *w, const char *text)
{
	int wide, high;

	if (w->ops->set_text) {
		w->ops->set_text(w, text);
		return;
	}
	if (w->text && !strcmp(w->text, text))
		return;
	text = ui__strdup(text);	/* it may be a piece of the old one */
	free(w->text);
	w->text = (char *)text;
	if (w->ops->flags & F_WIN) {
		if (WIN(w)->wid)
			GrSetWindowTitle(WIN(w)->wid, text);
		return;
	}
	/* the window has to be laid out again only for another size */
	wide = w->want[X];
	high = w->want[Y];
	ui__measure(w);
	if (w->want[X] != wide || w->want[Y] != high)
		ui__layout(w);
	if (w->ops->flags & F_BOX) {	/* a group's title, or a tab's */
		if (!w->ops->draw)
			w = w->up;
		if (ui__shown(w))
			ui__erase(w->win, w->at[X], w->at[Y], w->size[X], w->size[Y]);
	}
	ui__dirty(w);
}

void ui_textf(struct ui *w, const char *format, ...)
{
	va_list ap;
	char small[256], *s = small;
	int n;

	va_start(ap, format);
	n = vsnprintf(small, sizeof(small), format, ap);
	va_end(ap);
	if (n >= (int)sizeof(small)) {
		s = ui__alloc(n + 1);
		va_start(ap, format);
		vsnprintf(s, n + 1, format, ap);
		va_end(ap);
	}
	ui_set_text(w, s);
	if (s != small)
		free(s);
}

int ui_value(struct ui *w)
{
	return w->value;
}

void ui_set_value(struct ui *w, int value)
{
	if (w->ops->set_value) {
		w->ops->set_value(w, value);
	} else if (w->value != value) {
		w->value = value;
		ui__dirty(w);
	}
}

void ui_enable(struct ui *w, int on)
{
	if (w->off == !on)
		return;
	w->off = !on;
	ui__anew(w);
}

void ui_show(struct ui *w, int on)
{
	if (w->ops->flags & F_WIN) {
		WIN(w)->wanted = on;
		WIN(w)->front = on;
		return;
	}
	if (w->hidden == !on)
		return;
	w->hidden = !on;
	ui__erase(w->win, w->at[X], w->at[Y], w->size[X], w->size[Y]);
	ui__layout(w);
}

void ui_default(struct ui *button)
{
	struct window *v = win_of(button);

	if (v->deflt)
		ui__dirty(v->deflt);
	v->deflt = button;
	ui__dirty(button);
}

void ui_set_art(struct ui *w, const char *art)
{
	if (!w)
		return;
	w->art = art;
	ui__layout(w);
	ui__dirty(w);
}

void ui_set_data(struct ui *w, void *data)
{
	w->data = data;
}

void *ui_data(struct ui *w)
{
	return w->data;
}

void ui_font(struct ui *w, int font)
{
	if (w->font == font)
		return;
	w->font = font;
	ui__layout(w);
	if (w->ops->flags & F_BOX && ui__shown(w))
		ui__erase(w->win, w->at[X], w->at[Y], w->size[X], w->size[Y]);
	ui__anew(w);
}

void ui_on_key(struct ui *w, int (*fn)(struct ui *w, int key, int keys))
{
	w->fn_key = fn;
}

void ui_on_move(struct ui *w, int on)
{
	WIN(w->win)->moves = on;
	select_events(WIN(w->win));
}

/* for popup.c: something in the window has a tip */
void ui__has_tips(struct ui *w)
{
	struct window *v = win_of(w);

	if (v && !v->tips) {
		v->tips = 1;
		select_events(v);
	}
}

int ui_width_of(struct ui *w)
{
	if (win_of(w))
		ui__settle(w->win);
	return w->size[X];
}

int ui_height_of(struct ui *w)
{
	if (win_of(w))
		ui__settle(w->win);
	return w->size[Y];
}

/* ---- the rows of lists and choices ---- */

int ui_count(struct ui *w)
{
	return w->ops->count ? w->ops->count(w) : 0;
}

/* is there a row at? */
static int is_row(struct ui *w, int at)
{
	return w->ops->row && at >= 0 && at < ui_count(w);
}

int ui_add(struct ui *w, const char *row)
{
	if (w->ops->row)
		w->ops->row(w, -1, row, 1);
	return ui_count(w) - 1;
}

void ui_insert(struct ui *w, int at, const char *row)
{
	if (w->ops->row)
		w->ops->row(w, is_row(w, at) ? at : -1, row, 1);
}

void ui_replace(struct ui *w, int at, const char *row)
{
	if (is_row(w, at))
		w->ops->row(w, at, row, 0);
}

void ui_remove(struct ui *w, int at)
{
	if (is_row(w, at))
		w->ops->row(w, at, NULL, 0);
}

void ui_clear(struct ui *w)
{
	if (w->ops->row)
		w->ops->row(w, -1, NULL, 0);
}

const char *ui_row_text(struct ui *w, int at)
{
	return is_row(w, at) && w->ops->row_text ? w->ops->row_text(w, at) : "";
}
