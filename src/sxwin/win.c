/*
 * win.c: the window tree, where windows show (clipping), what gets
 * repainted, and which program hears about mouse, keyboard and window
 * changes. The rules follow Nano-X's (srvevent.c, srvutil.c), so the
 * SX-ELKS programs behave as they did:
 * - Children are listed top first; a window's x, y are relative to the
 *   inside of its parent; a border is drawn outside the window.
 * - A button press goes to the window under the pointer, or up the tree
 *   to the first that wants it; one that wants both press and release
 *   gets every mouse event until all buttons are up (implicit grab).
 * - Keys go to the window under the pointer if it is inside the focus
 *   window, else to the focus window, then up the tree, never past the
 *   focus window, to one program only.
 * - UPDATE events go to the window that changed, CHLD_UPDATE to its
 *   parent.
 * - When the window with the keyboard goes away, the one behind it gets
 *   it (focus_next), as on Windows 95. Nano-X left it with none.
 * - A dialog in a window of its own (SxSetOwner) stays in front of the
 *   window it belongs to, and is hidden and shown with it.
 * What is different: a top-level window keeps its picture, so it is
 * exposed once, when first shown, not each time something uncovers it.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>

#include "sxwin.h"
#include "common.h"

struct win *root, *focus;
int focus_jumps;		/* grows when focus_next() moves the focus */
long win_serial;			/* grows when any window changes */
int buttons;			/* buttons held now */
GR_KEYMOD modifiers;

static void raise_owned(struct win *f);

static struct win *hash[256];
static struct win *mousewin;	/* window under the pointer */
static struct win *grabwin;	/* implicit grab: gets the mouse */
static struct grab *grabs;	/* GrGrabKey */
static struct client *leaving;	/* its windows are being destroyed */

#define MAXCLIP 128

/* ---- finding windows ---- */

struct win *find_win(GR_WINDOW_ID id)
{
	struct win *w;

	for (w = hash[id & 255]; w; w = w->hashnext)
		if (w->id == id)
			return w;
	return NULL;
}

int abs_x(struct win *w)
{
	int x = 0;

	for (; w && w != root; w = w->parent)
		x += w->x;
	return x;
}

int abs_y(struct win *w)
{
	int y = 0;

	for (; w && w != root; w = w->parent)
		y += w->y;
	return y;
}

struct win *top_of(struct win *w)
{
	while (w != root && w->parent != root)
		w = w->parent;
	return w;
}

static int is_top(struct win *w)
{
	return w == root || w->parent == root;
}

/* a menu, a list or a tip that is open for a moment: not a change that the
 * desktop wants to look at */
static int is_popup(struct win *w)
{
	return w->parent == root &&
		(w->props & SX_WM_PROPS_POPUP) == SX_WM_PROPS_POPUP;
}

/* ---- dialogs and the windows they belong to ---- */

/* the frame of the window that frame f's dialog belongs to, or NULL */
static struct win *owner_frame(struct win *f)
{
	struct win *o = f->client && f->client->ownerid ?
		find_win(f->client->ownerid) : NULL;

	return o && o != f->client ? frame_of(o) : NULL;
}

/* before w is shown: it is a dialog of owner's */
void set_owner(struct win *w, struct win *owner, int modal)
{
	struct win *o = owner, *f;
	int n;

	if (!o || w->frame || w->parent != root)
		return;
	/* two that own each other would send typed_in() round for ever */
	for (n = 0; o; n++) {
		f = frame_of(o);
		if (f)
			o = f->client;
		if (o == w || n >= 8)
			return;
		o = o->ownerid ? find_win(o->ownerid) : NULL;
	}
	w->ownerid = owner->id;
	w->modal = modal != 0;
	w->props |= SX_WM_PROPS_OWNED;
}

/* does frame s belong to f, or to a dialog of f, and so on? */
static int belongs(struct win *s, struct win *f)
{
	int n;

	for (n = 0; n < 8 && s && (s = owner_frame(s)); n++)
		if (s == f)
			return 1;
	return 0;
}

/* the open dialog that keeps frame f from being used, or NULL */
static struct win *modal_of(struct win *f)
{
	struct win *s;

	if (!f->client)
		return NULL;
	for (s = root->child; s; s = s->sib)
		if (s->mapped && s->client && s->client->modal &&
		    owner_frame(s) == f)
			return s;
	return NULL;
}

/* outer rectangle (with the border) in screen coordinates */
static struct rect outer(struct win *w)
{
	struct rect r;
	int ax = abs_x(w), ay = abs_y(w);

	r.x0 = ax - w->border;
	r.y0 = ay - w->border;
	r.x1 = ax + w->w + w->border;
	r.y1 = ay + w->h + w->border;
	return r;
}

static struct rect inner(struct win *w)
{
	struct rect r;

	r.x0 = abs_x(w);
	r.y0 = abs_y(w);
	r.x1 = r.x0 + w->w;
	r.y1 = r.y0 + w->h;
	return r;
}

static int meet(struct rect *a, const struct rect *b)
{
	if (a->x0 < b->x0) a->x0 = b->x0;
	if (a->y0 < b->y0) a->y0 = b->y0;
	if (a->x1 > b->x1) a->x1 = b->x1;
	if (a->y1 > b->y1) a->y1 = b->y1;
	return a->x0 < a->x1 && a->y0 < a->y1;
}

/* mapped, with all its parents */
int realized(struct win *w)
{
	for (; w && w != root; w = w->parent)
		if (!w->mapped)
			return 0;
	return 1;
}

/* can be drawn into: mapped up to its top-level (which may be hidden) */
int drawable(struct win *w)
{
	if (!w || w->inputonly)
		return 0;
	for (; w != root && w->parent != root; w = w->parent)
		if (!w->mapped)
			return 0;
	return 1;
}

/* ---- pictures of top-level windows ---- */

static int ensure_pic(struct win *t)
{
	struct rect o;

	if (t->pic.pl[0])
		return 0;
	if (t->inputonly)
		return -1;
	o = outer(t);
	return pic_alloc(&t->pic, o.x0, o.y0, o.x1 - o.x0, o.y1 - o.y0);
}

/* part of a top-level changed (screen coordinates): show it */
void top_damage(struct win *t, int x0, int y0, int x1, int y1)
{
	struct rect r = { x0, y0, x1, y1 }, o;

	if (t != root && !t->mapped)
		return;
	o = outer(t);
	if (meet(&r, &o))
		damage(r.x0, r.y0, r.x1, r.y1);
}

/* ---- clipping ---- */

static int sub_rect(struct rect *list, int n, int max, const struct rect *s)
{
	int i, k = n;

	for (i = 0; i < k; ) {
		struct rect a = list[i], c = a;
		if (!meet(&c, s)) {
			i++;
			continue;
		}
		if (n + 4 > max)	/* too many pieces: draw a bit too much */
			return n;
		list[i] = list[--n];	/* a goes; its pieces are added */
		if (k > n)
			k = n;
		if (a.y0 < c.y0)
			list[n++] = (struct rect){ a.x0, a.y0, a.x1, c.y0 };
		if (c.y1 < a.y1)
			list[n++] = (struct rect){ a.x0, c.y1, a.x1, a.y1 };
		if (a.x0 < c.x0)
			list[n++] = (struct rect){ a.x0, c.y0, c.x0, c.y1 };
		if (c.x1 < a.x1)
			list[n++] = (struct rect){ c.x1, c.y0, a.x1, c.y1 };
	}
	return n;
}

/*
 * Where window w shows inside its top-level's picture: its inside (or
 * with outer, its border too), cut to its parents' insides, minus its
 * mapped children (not with outer) and the mapped siblings above it and
 * above each of its parents. In picture coordinates.
 */
int clip_build(struct win *w, struct rect *out, int max, int outer_too)
{
	struct win *t = top_of(w), *n, *s;
	struct rect r = outer_too ? outer(w) : inner(w), a;
	int k, i, ox, oy;

	if (!t->pic.pl[0])
		return 0;
	for (n = w->parent; n && n != root; n = n->parent) {
		a = inner(n);
		if (!meet(&r, &a))
			return 0;
		if (n == t)
			break;
	}
	if (w == t && w != root) {
		a = outer(w);
		if (!meet(&r, &a))
			return 0;
	}
	out[0] = r;
	k = 1;
	if (!outer_too)
		for (s = w->child; s && k; s = s->sib)
			if (s->mapped && !s->inputonly) {
				a = outer(s);
				k = sub_rect(out, k, max, &a);
			}
	for (n = w; n != t && n != root && k; n = n->parent)
		for (s = n->parent->child; s && s != n && k; s = s->sib)
			if (s->mapped && !s->inputonly) {
				a = outer(s);
				k = sub_rect(out, k, max, &a);
			}
	ox = t->pic.bx * 8;
	oy = t->pic.y;
	for (i = 0; i < k; i++) {
		out[i].x0 -= ox;
		out[i].x1 -= ox;
		out[i].y0 -= oy;
		out[i].y1 -= oy;
	}
	return k;
}

/* ---- events ---- */

GR_EVENT_MASK sel_mask(struct win *w, struct client *c)
{
	struct evsel *e;

	for (e = w->sel; e; e = e->next)
		if (e->c == c)
			return e->mask;
	return 0;
}

static GR_EVENT_MASK any_mask(struct win *w)
{
	struct evsel *e;
	GR_EVENT_MASK m = 0;

	for (e = w->sel; e; e = e->next)
		m |= e->mask;
	return m;
}

void select_events(struct win *w, struct client *c, GR_EVENT_MASK mask)
{
	struct evsel *e, **pp;

	for (pp = &w->sel; (e = *pp); pp = &e->next)
		if (e->c == c) {
			if (mask) {
				e->mask = mask;
			} else {
				*pp = e->next;
				free(e);
			}
			return;
		}
	if (!mask || !(e = malloc(sizeof(*e))))
		return;
	e->c = c;
	e->mask = mask;
	e->next = w->sel;
	w->sel = e;
}

/* to every program that selected the event on w; returns how many */
static int deliver(struct win *w, GR_EVENT *ev)
{
	struct evsel *e;
	int n = 0;

	for (e = w->sel; e; e = e->next)
		if (e->mask & GR_EVENTMASK(ev->type)) {
			send_event(e->c, ev);
			n++;
		}
	return n;
}

static void general(struct win *w, int type, struct win *other)
{
	GR_EVENT ev;

	memset(&ev, 0, sizeof(ev));
	ev.general.type = type;
	ev.general.wid = w->id;
	ev.general.otherid = other ? other->id : 0;
	ev.general.rootx = ptr_x;
	ev.general.rooty = ptr_y;
	ev.general.x = ptr_x - abs_x(w);
	ev.general.y = ptr_y - abs_y(w);
	deliver(w, &ev);
}

void deliver_update(struct win *w, int utype)
{
	GR_EVENT ev;

	memset(&ev, 0, sizeof(ev));
	ev.update.type = GR_EVENT_TYPE_UPDATE;
	ev.update.wid = w->id;
	ev.update.subwid = w->id;
	ev.update.x = w->x;
	ev.update.y = w->y;
	ev.update.width = w->w;
	ev.update.height = w->h;
	ev.update.utype = utype;
	deliver(w, &ev);
	if (w->parent && !is_popup(w)) {
		ev.update.type = GR_EVENT_TYPE_CHLD_UPDATE;
		ev.update.wid = w->parent->id;
		deliver(w->parent, &ev);
	}
}

static void send_expose(struct win *w, struct rect r)
{
	GR_EVENT ev;
	int ax = abs_x(w), ay = abs_y(w);

	memset(&ev, 0, sizeof(ev));
	ev.exposure.type = GR_EVENT_TYPE_EXPOSURE;
	ev.exposure.wid = w->id;
	ev.exposure.x = r.x0 - ax;
	ev.exposure.y = r.y0 - ay;
	ev.exposure.width = r.x1 - r.x0;
	ev.exposure.height = r.y1 - r.y0;
	deliver(w, &ev);
}

/* ---- exposure ---- */

/*
 * Area r (screen coordinates) of window w and the windows in it must be
 * drawn again: fill it with each window's background, draw borders, and
 * ask the programs to draw.
 */
static void expose(struct win *w, struct rect r)
{
	struct rect clip[MAXCLIP], o = outer(w), in = inner(w), x;
	struct win *t = top_of(w), *c;
	int n;

	if (!meet(&o, &r) || w->inputonly)
		return;
	if (ensure_pic(t) < 0)
		return;
	if (w->border) {
		int b = w->border, col = sx_pixel(w->bordercolor);
		struct rect ro = outer(w);
		int ox = t->pic.bx * 8, oy = t->pic.y;
		n = clip_build(w, clip, MAXCLIP, 1);
		pic_fill(&t->pic, clip, n, ro.x0 - ox, ro.y0 - oy, ro.x1 - ro.x0, b, col, 0);
		pic_fill(&t->pic, clip, n, ro.x0 - ox, ro.y1 - b - oy, ro.x1 - ro.x0, b, col, 0);
		pic_fill(&t->pic, clip, n, ro.x0 - ox, ro.y0 - oy, b, ro.y1 - ro.y0, col, 0);
		pic_fill(&t->pic, clip, n, ro.x1 - b - ox, ro.y0 - oy, b, ro.y1 - ro.y0, col, 0);
	}
	x = in;
	if (meet(&x, &r)) {
		if (!(w->props & GR_WM_PROPS_NOBACKGROUND)) {
			int ox = t->pic.bx * 8, oy = t->pic.y;
			n = clip_build(w, clip, MAXCLIP, 0);
			pic_fill(&t->pic, clip, n, x.x0 - ox, x.y0 - oy,
				 x.x1 - x.x0, x.y1 - x.y0, sx_pixel(w->bgcolor), 0);
		}
		if (w->client || (!w->owner && w != root))
			wm_draw(w);		/* a frame draws itself */
		else
			send_expose(w, x);
	}
	for (c = w->child; c; c = c->sib)
		if (c->mapped)
			expose(c, r);
	top_damage(t, r.x0, r.y0, r.x1, r.y1);
}

void clear_area(struct win *w, int x, int y, int wd, int ht, int exp)
{
	struct rect clip[MAXCLIP], r;
	struct win *t;
	int n, ax, ay;

	if (!drawable(w))
		return;
	t = top_of(w);
	if (ensure_pic(t) < 0)
		return;
	if (wd <= 0)
		wd = w->w - x;
	if (ht <= 0)
		ht = w->h - y;
	ax = abs_x(w);
	ay = abs_y(w);
	r = (struct rect){ ax + x, ay + y, ax + x + wd, ay + y + ht };
	{
		struct rect in = inner(w);
		if (!meet(&r, &in))
			return;
	}
	n = clip_build(w, clip, MAXCLIP, 0);
	pic_fill(&t->pic, clip, n, r.x0 - t->pic.bx * 8, r.y0 - t->pic.y,
		 r.x1 - r.x0, r.y1 - r.y0, sx_pixel(w->bgcolor), 0);
	top_damage(t, r.x0, r.y0, r.x1, r.y1);
	if (exp)
		send_expose(w, r);
}

/* ---- creating and destroying ---- */

struct win *new_win(GR_WINDOW_ID id, struct win *parent, struct client *owner,
	int x, int y, int w, int h, int border, GR_COLOR bg, GR_COLOR bc,
	GR_WM_PROPS props, const char *title, int inputonly)
{
	struct win *n;

	if (find_win(id) || w <= 0 || h <= 0 || w > 4096 || h > 4096)
		return NULL;
	n = calloc(1, sizeof(*n));
	if (!n)
		return NULL;
	n->id = id;
	n->owner = owner;
	n->x = x;
	n->y = y;
	n->w = w;
	n->h = h;
	n->border = border < 0 ? 0 : border;
	n->bgcolor = bg;
	n->bordercolor = bc;
	n->props = props;
	n->inputonly = inputonly;
	if (title)
		n->title = strdup(title);
	n->parent = parent;
	if (parent) {
		n->sib = parent->child;
		parent->child = n;
	}
	n->hashnext = hash[id & 255];
	hash[id & 255] = n;
	return n;
}

static void unlink_win(struct win *w)
{
	struct win **pp;

	if (!w->parent)
		return;
	for (pp = &w->parent->child; *pp; pp = &(*pp)->sib)
		if (*pp == w) {
			*pp = w->sib;
			break;
		}
	w->sib = NULL;
}

static int inside(struct win *w, struct win *a)
{
	for (; w; w = w->parent)
		if (w == a)
			return 1;
	return 0;
}

void destroy_win(struct win *w)
{
	struct win **pp, *frame = w->frame;
	struct grab **gp, *g;
	struct evsel *e;

	if (!is_popup(w))
		win_serial++;
	if (w == root)
		return;
	while (w->child)
		destroy_win(w->child);
	if (w->mapped)
		unmap_win(w);
	deliver_update(w, GR_UPDATE_DESTROY);
	if (focus && inside(focus, w))
		focus_next();
	if (mousewin && inside(mousewin, w))
		mousewin = NULL;
	if (grabwin && inside(grabwin, w))
		grabwin = NULL;
	for (gp = &grabs; (g = *gp); )
		if (g->wid == w->id) {
			*gp = g->next;
			free(g);
		} else {
			gp = &g->next;
		}
	unlink_win(w);
	for (pp = &hash[w->id & 255]; *pp; pp = &(*pp)->hashnext)
		if (*pp == w) {
			*pp = w->hashnext;
			break;
		}
	while ((e = w->sel)) {
		w->sel = e->next;
		free(e);
	}
	if (w->client)
		w->client->frame = NULL;
	pic_free(&w->pic);
	free(w->title);
	free(w->icon);
	free(w);
	if (frame) {
		frame->client = NULL;
		destroy_win(frame);
	}
}

/* ---- map, unmap, stacking ---- */

void map_win(struct win *w)
{
	struct win *t, *s;

	if (!is_popup(w))
		win_serial++;
	if (w == root || w->mapped)
		return;
	/* a program's top-level window gets a frame when first shown */
	if (w->parent == root && w->owner && !w->inputonly &&
	    !(w->props & GR_WM_PROPS_NODECORATE) && !w->frame) {
		w->mapped = 1;
		deliver_update(w, GR_UPDATE_MAP);
		wm_frame(w);
		return;
	}
	w->mapped = 1;
	t = top_of(w);
	if (w == t) {
		if (!w->inputonly) {
			ensure_pic(w);
			if (!w->shown_once) {
				w->shown_once = 1;
				expose(w, outer(w));
			}
			top_damage(w, -SW, -SH, 2 * SW, 2 * SH);
		}
	} else if (drawable(w) && (t->shown_once || t->client)) {
		expose(w, outer(w));
	}
	deliver_update(w, GR_UPDATE_MAP);
	if (w->frame && !w->frame->mapped)
		map_win(w->frame);
	/* the dialogs that were hidden with it */
	if (w->client) {
		for (s = root->child; s; s = s->sib)
			if (!s->mapped && s->client && s->client->mapped &&
			    owner_frame(s) == w)
				map_win(s);
		raise_owned(w);
	}
	pointer_moved();
}

void unmap_win(struct win *w)
{
	struct win *t, *s;
	struct rect o;

	if (!is_popup(w))
		win_serial++;
	if (w == root || !w->mapped)
		return;
	if (w->client)
		for (s = root->child; s; s = s->sib)
			if (s->mapped && owner_frame(s) == w)
				unmap_win(s);
	o = outer(w);
	w->mapped = 0;
	t = top_of(w);
	if (w->inputonly)
		;		/* it has no pixels: nothing to paint */
	else if (w == t)
		damage(o.x0, o.y0, o.x1, o.y1);
	else if (drawable(w->parent))
		expose(w->parent, o);
	if (focus && inside(focus, w)) {
		if (w->parent == root || w->frame)
			focus_next();
		else
			set_focus(w->parent);
	}
	if (grabwin && inside(grabwin, w))
		grabwin = NULL;
	deliver_update(w, GR_UPDATE_UNMAP);
	/* a program hiding its window hides the frame too */
	if (w->frame && w->frame->mapped)
		unmap_win(w->frame);
	pointer_moved();
}

/* the dialogs of frame f go in front of it, those of a dialog last */
static void raise_owned(struct win *f)
{
	struct win *s, *d[16];
	int n = 0;

	for (s = f->sib; s && n < 16; s = s->sib)
		if (s->mapped && owner_frame(s) == f)
			d[n++] = s;
	while (n > 0)		/* from the back, so they keep their order */
		raise_win(d[--n]);
}

void raise_win(struct win *w)
{
	struct win *p, *top;

	if (!is_popup(w))
		win_serial++;
	if (w->frame)
		w = w->frame;
	p = w->parent;
	/* already in front, but for its own dialogs */
	for (top = p ? p->child : NULL; top && top != w && w->client &&
	     belongs(top, w); top = top->sib)
		;
	if (!p || top == w)
		return;
	if (p == root && w->mapped && !w->inputonly) {
		/*
		 * Only what the windows above it covered changes: a menu
		 * raised as it opens, or a window already in front, isn't
		 * painted again (a whole window is tens of ms on the laptop).
		 */
		struct rect o = outer(w), a;
		struct win *s;
		for (s = p->child; s && s != w; s = s->sib) {
			if (!s->mapped || s->inputonly)
				continue;
			a = outer(s);
			if (meet(&a, &o))
				damage(a.x0, a.y0, a.x1, a.y1);
		}
	}
	unlink_win(w);
	w->sib = p->child;
	p->child = w;
	if (w->client)
		raise_owned(w);
	if (!w->mapped || p == root)
		return;
	if (drawable(w)) {
		expose(w, outer(w));
	}
}

void lower_win(struct win *w)
{
	struct win *p, **pp, *s;

	win_serial++;
	if (w->frame)
		w = w->frame;
	p = w->parent;
	if (!p || !w->sib)
		return;
	if (p == root && w->mapped && !w->inputonly) {
		/* only where the windows that were under it overlap it */
		struct rect o = outer(w), a;
		for (s = w->sib; s; s = s->sib) {
			if (!s->mapped || s->inputonly)
				continue;
			a = outer(s);
			if (meet(&a, &o))
				damage(a.x0, a.y0, a.x1, a.y1);
		}
	}
	unlink_win(w);
	for (pp = &p->child; *pp; pp = &(*pp)->sib)
		;
	*pp = w;
	w->sib = NULL;
	if (!w->mapped || p == root)
		return;
	if (drawable(p))
		expose(p, outer(w));
}

/* a top-level's picture follows the window; returns the old outer rect */
static void top_moved(struct win *t, struct rect old)
{
	struct rect o = outer(t);

	if (t->pic.pl[0])
		pic_rebase(&t->pic, o.x0, o.y0, o.x1 - o.x0, o.y1 - o.y0, 1);
	if (!t->mapped)
		return;
	if (!move_top(t, old.x0, old.y0)) {
		damage(old.x0, old.y0, old.x1, old.y1);
		damage(o.x0, o.y0, o.x1, o.y1);
	}
}

void move_win(struct win *w, int x, int y)
{
	struct rect old;

	win_serial++;
	if (w == root)
		return;
	if (w->frame) {
		/* move the frame so the window lands at x, y */
		move_win(w->frame, x - w->x, y - w->y);
		return;
	}
	if (x == w->x && y == w->y)
		return;
	old = outer(w);
	w->x = x;
	w->y = y;
	if (is_top(w)) {
		top_moved(w, old);
	} else if (w->mapped && drawable(w->parent)) {
		expose(w->parent, old);
		expose(w, outer(w));
	}
	deliver_update(w, GR_UPDATE_MOVE);
	pointer_moved();
}

void resize_win(struct win *w, int wd, int ht)
{
	struct rect old;

	win_serial++;
	if (w == root || wd <= 0 || ht <= 0 || wd > 4096 || ht > 4096)
		return;
	if (w->frame && w->frame->client == w && w->frame->w - w->w + wd > 0) {
		struct win *f = w->frame;
		int fw = f->w - w->w + wd, fh = f->h - w->h + ht;
		if (wd == w->w && ht == w->h)
			return;
		w->w = wd;
		w->h = ht;
		resize_win(f, fw, fh);	/* exposes the window too */
		deliver_update(w, GR_UPDATE_SIZE);
		return;
	}
	if (wd == w->w && ht == w->h)
		return;
	old = outer(w);
	w->w = wd;
	w->h = ht;
	if (is_top(w)) {
		struct rect o = outer(w);
		if (w->pic.pl[0])
			pic_rebase(&w->pic, o.x0, o.y0, o.x1 - o.x0, o.y1 - o.y0, 1);
		if (w->shown_once || w->client)
			expose(w, o);
		if (w->mapped)
			damage(old.x0, old.y0, old.x1, old.y1);
	} else if (w->mapped && drawable(w->parent)) {
		expose(w->parent, old);
		expose(w, outer(w));
	}
	if (!w->client)
		deliver_update(w, GR_UPDATE_SIZE);
	pointer_moved();
}

void reparent_win(struct win *w, struct win *np, int x, int y)
{
	int was_mapped = w->mapped;

	win_serial++;
	if (w == root || inside(np, w))
		return;
	if (was_mapped)
		unmap_win(w);
	unlink_win(w);
	w->parent = np;
	w->sib = np->child;
	np->child = w;
	w->x = x;
	w->y = y;
	if (np != root)
		pic_free(&w->pic);
	deliver_update(w, GR_UPDATE_REPARENT);
	if (was_mapped)
		map_win(w);
}

/* ---- focus ---- */

void set_focus(struct win *w)
{
	struct win *old = focus;

	win_serial++;
	if (!w)
		w = root;
	if (w != root && (!realized(w) || w->inputonly))
		return;
	if (w == focus)
		return;
	focus = w;
	if (frame_of(w))
		frame_of(w)->keys = w->id;
	if (old)
		general(old, GR_EVENT_TYPE_FOCUS_OUT, w);
	general(w, GR_EVENT_TYPE_FOCUS_IN, old);
	wm_focus_changed(old ? frame_of(old) : NULL, frame_of(w));
}

/*
 * Frame f becomes the active window: which window in it gets the keyboard.
 * The one that had it last, such as an open dialog, or the program's.
 */
struct win *typed_in(struct win *f)
{
	struct win *t = modal_of(f);

	if (t)			/* a dialog that has to be answered first */
		return typed_in(t);
	t = find_win(f->keys);

	return t && inside(t, f->client) && realized(t) ? t : f->client;
}

/*
 * The window with the keyboard is closed, minimized or hidden: the next
 * one behind it becomes the active one, and the keyboard goes where it
 * was in there (a dialog, say). With none left on the screen the desktop
 * gets it, the window at the very bottom.
 */
void focus_next(void)
{
	struct win *f, *w, *bottom = root;

	focus_jumps++;
	for (f = root->child; f; f = f->sib) {	/* top to bottom */
		if (!f->mapped || f->inputonly)
			continue;
		w = f->client;
		if (!w) {		/* a menu, the taskbar, the desktop */
			if (!leaving || f->owner != leaving)
				bottom = f;
			continue;
		}
		/* a program that ends is losing its other windows too */
		if (!w->mapped || (leaving && w->owner == leaving) ||
		    (w->props & GR_WM_PROPS_NOFOCUS))
			continue;
		set_focus(typed_in(f));
		return;
	}
	set_focus(bottom);
}

void close_req(struct win *w)
{
	GR_EVENT ev;

	memset(&ev, 0, sizeof(ev));
	ev.general.type = GR_EVENT_TYPE_CLOSE_REQ;
	ev.general.wid = w->id;
	/* a program that doesn't listen for it is stopped */
	if (!deliver(w, &ev) && w->owner)
		kill_client(w->owner);
}

/* ---- the mouse ---- */

static struct win *win_at(int x, int y)
{
	struct win *w = root, *c;

	for (;;) {
		for (c = w->child; c; c = c->sib) {
			struct rect o;
			if (!c->mapped)
				continue;
			o = outer(c);
			if (x >= o.x0 && x < o.x1 && y >= o.y0 && y < o.y1)
				break;
		}
		if (!c)
			return w;
		w = c;
	}
}

static void fill_button(GR_EVENT *ev, int type, struct win *w, struct win *sub,
	int changed)
{
	memset(ev, 0, sizeof(*ev));
	ev->button.type = type;
	ev->button.wid = w->id;
	ev->button.subwid = sub->id;
	ev->button.rootx = ptr_x;
	ev->button.rooty = ptr_y;
	ev->button.x = ptr_x - abs_x(w);
	ev->button.y = ptr_y - abs_y(w);
	ev->button.buttons = buttons;
	ev->button.changebuttons = changed;
	ev->button.modifiers = modifiers;
	ev->button.time = now_ms();
}

static void button_event(int type, int changed)
{
	struct win *w = grabwin ? grabwin : mousewin, *sub = mousewin;
	GR_EVENT_MASK m = GR_EVENTMASK(type);
	int wheel = changed & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN);
	GR_EVENT ev;

	if (!w)
		return;
	if (wheel)
		w = mousewin;	/* the wheel never grabs */
	for (;;) {
		GR_EVENT_MASK am = any_mask(w);
		if ((am & m) && (!wheel || (am & GR_EVENT_MASK_WHEEL))) {
			struct evsel *e;
			fill_button(&ev, type, w, sub, changed);
			for (e = w->sel; e; e = e->next) {
				if (!(e->mask & m))
					continue;
				if (wheel && !(e->mask & GR_EVENT_MASK_WHEEL))
					continue;
				if (type == GR_EVENT_TYPE_BUTTON_DOWN && !grabwin &&
				    !wheel && (e->mask & GR_EVENT_MASK_BUTTON_UP))
					grabwin = w;
				send_event(e->c, &ev);
			}
			break;
		}
		if (grabwin && !wheel)
			break;
		if (w == root)
			break;
		w = w->parent;
	}
	if (grabwin && !(buttons & GR_BUTTON_ANY))
		grabwin = NULL;
}

static void motion_event(void)
{
	struct win *w = grabwin ? grabwin : mousewin;
	GR_EVENT ev;
	int type;

	for (type = GR_EVENT_TYPE_MOUSE_MOTION; type <= GR_EVENT_TYPE_MOUSE_POSITION; type++) {
		struct win *v = w;
		GR_EVENT_MASK m = GR_EVENTMASK(type);
		while (v) {
			if (any_mask(v) & m) {
				memset(&ev, 0, sizeof(ev));
				ev.mouse.type = type;
				ev.mouse.wid = v->id;
				ev.mouse.subwid = mousewin ? mousewin->id : v->id;
				ev.mouse.rootx = ptr_x;
				ev.mouse.rooty = ptr_y;
				ev.mouse.x = ptr_x - abs_x(v);
				ev.mouse.y = ptr_y - abs_y(v);
				ev.mouse.buttons = buttons;
				ev.mouse.modifiers = modifiers;
				deliver(v, &ev);
				break;
			}
			if (grabwin || v == root)
				break;
			v = v->parent;
		}
	}
}

/* a resize arrow over a frame's edge (or while resizing), else the arrow */
static void pointer_shape(struct win *mw, int x, int y)
{
	struct win *t = mw ? top_of(mw) : NULL;

	screen_set_pointer(wm_pointer(!grabwin && t && t == mw && t != root ?
				      t : NULL, x, y));
}

/*
 * In a window that has the whole screen (a slide show, a page being typed)
 * the pointer goes away with the next key and is back when the mouse is used.
 */
static int ptr_rest;

void pointer_rest(void)
{
	if (!ptr_rest)
		pointer_moved();
	ptr_rest = 1;
}

int pointer_away(void)
{
	struct win *w;

	if (!ptr_rest)
		return 0;
	for (w = root->child; w && !w->mapped; w = w->sib)
		;
	return w && w->full;	/* not with a menu or a dialog over it */
}

/* the pointer moved to x, y and the buttons are now newb */
void mouse_event(int x, int y, int newb)
{
	int moved = x != ptr_x || y != ptr_y;
	int down = newb & ~buttons & GR_BUTTON_ANY;
	int up = buttons & ~newb & GR_BUTTON_ANY;
	int wheel = newb & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN);
	struct win *mw;

	ptr_x = x;
	ptr_y = y;
	if (moved || newb) {
		if (moved || ptr_rest)
			pointer_moved();
		ptr_rest = 0;
	}
	if (wm_busy()) {
		buttons = newb & GR_BUTTON_ANY;
		if (moved)
			wm_motion(x, y);
		if (up && !(buttons & GR_BUTTON_ANY))
			wm_button_up(x, y);
		if (wm_busy())
			return;
		/* the drag is over: the pointer's shape for where it is now */
		pointer_shape(win_at(x, y), x, y);
		return;
	}
	mw = win_at(x, y);
	pointer_shape(mw, x, y);
	if (mw != mousewin) {
		struct win *old = mousewin;
		mousewin = mw;
		if (old)
			general(old, GR_EVENT_TYPE_MOUSE_EXIT, mw);
		general(mw, GR_EVENT_TYPE_MOUSE_ENTER, old);
	}
	if (moved)
		motion_event();
	if (wheel)
		button_event(GR_EVENT_TYPE_BUTTON_DOWN, wheel);
	if (down) {
		buttons |= down;
		if (!grabwin) {
			/* a click anywhere in a window brings it to the front */
			struct win *t = top_of(mw);
			if (t != root && t->client) {
				raise_win(t);
				if (!focus || !inside(focus, t))
					set_focus(typed_in(t));
				if (mw == t && wm_button_down(t, x, y, down)) {
					pointer_shape(mw, x, y);
					return;
				}
			}
		}
		button_event(GR_EVENT_TYPE_BUTTON_DOWN, down);
	}
	if (up) {
		buttons &= ~up;
		button_event(GR_EVENT_TYPE_BUTTON_UP, up);
	}
}

/* ---- the keyboard ---- */

int grab_key(struct win *w, struct client *c, GR_KEY key, int type)
{
	struct grab *g, **gp;

	for (g = grabs; g; g = g->next)
		if (g->key == key && g->type != GR_GRAB_HOTKEY &&
		    type != GR_GRAB_HOTKEY && g->c != c)
			return 0;	/* someone else has it */
	g = calloc(1, sizeof(*g));
	if (!g)
		return 0;
	g->wid = w->id;
	g->c = c;
	g->key = key;
	g->type = type;
	/* exclusive grabs first */
	for (gp = &grabs; *gp && (*gp)->type != GR_GRAB_HOTKEY; gp = &(*gp)->next)
		;
	if (type == GR_GRAB_HOTKEY)
		while (*gp)
			gp = &(*gp)->next;
	g->next = *gp;
	*gp = g;
	return 1;
}

void ungrab_key(struct win *w, struct client *c, GR_KEY key)
{
	struct grab **gp, *g;

	for (gp = &grabs; (g = *gp); )
		if (g->wid == w->id && g->c == c && g->key == key) {
			*gp = g->next;
			free(g);
		} else {
			gp = &g->next;
		}
}

void key_event(GR_WINDOW_ID wid, GR_KEY key, GR_KEYMOD mods, int scancode,
	int pressed)
{
	int type = pressed ? GR_EVENT_TYPE_KEY_DOWN : GR_EVENT_TYPE_KEY_UP;
	GR_EVENT_MASK m = GR_EVENTMASK(type);
	struct win *kw, *w, *t;
	struct grab *g;
	GR_EVENT ev;

	if (pressed)
		pointer_rest();
	memset(&ev, 0, sizeof(ev));
	ev.keystroke.type = type;
	ev.keystroke.rootx = ptr_x;
	ev.keystroke.rooty = ptr_y;
	ev.keystroke.buttons = buttons;
	ev.keystroke.modifiers = mods;
	ev.keystroke.ch = key;
	ev.keystroke.scancode = scancode;
	ev.keystroke.time = now_ms();

	for (g = grabs; g; g = g->next) {
		if (g->key != key)
			continue;
		if (g->type == GR_GRAB_HOTKEY || g->type == GR_GRAB_HOTKEY_EXCLUSIVE) {
			ev.keystroke.wid = ev.keystroke.subwid = g->wid;
			ev.keystroke.x = ptr_x;
			ev.keystroke.y = ptr_y;
			ev.keystroke.hotkey = GR_TRUE;
			send_event(g->c, &ev);
			if (g->type == GR_GRAB_HOTKEY_EXCLUSIVE)
				return;
		} else {
			/* exclusive: only if the focus is inside its window */
			w = find_win(g->wid);
			if (!w)
				return;
			for (t = focus; t && t != w && t != root; t = t->parent)
				;
			if (t != w && (g->type != GR_GRAB_EXCLUSIVE_MOUSE || w != mousewin))
				return;
			ev.keystroke.wid = ev.keystroke.subwid = w->id;
			ev.keystroke.x = ptr_x - abs_x(w);
			ev.keystroke.y = ptr_y - abs_y(w);
			send_event(g->c, &ev);
			return;
		}
	}
	ev.keystroke.hotkey = GR_FALSE;
	kw = wid ? find_win(wid) : focus;
	if (!kw)
		kw = root;
	w = mousewin ? mousewin : kw;
	if (!inside(w, kw))
		w = kw;
	ev.keystroke.subwid = w->id;
	for (;;) {
		struct evsel *e;
		for (e = w->sel; e; e = e->next)
			if (e->mask & m) {
				ev.keystroke.wid = w->id;
				ev.keystroke.x = ptr_x - abs_x(w);
				ev.keystroke.y = ptr_y - abs_y(w);
				send_event(e->c, &ev);
				return;
			}
		if (w == root || w == kw)
			return;
		w = w->parent;
	}
}

/* ---- a program went away ---- */

void client_gone(struct client *c)
{
	struct win *w, *n;
	struct grab **gp, *g;
	int i, again = 1;

	for (gp = &grabs; (g = *gp); )
		if (g->c == c) {
			*gp = g->next;
			free(g);
		} else {
			gp = &g->next;
		}
	/* its windows: destroying one can free others, so start over */
	leaving = c;
	while (again) {
		again = 0;
		for (i = 0; i < 256 && !again; i++)
			for (w = hash[i]; w; w = n) {
				n = w->hashnext;
				if (w->owner == c) {
					destroy_win(w);
					again = 1;
					break;
				}
			}
	}
	leaving = NULL;
	/* and its interest in other programs' windows */
	for (i = 0; i < 256; i++)
		for (w = hash[i]; w; w = w->hashnext)
			select_events(w, c, 0);
}

void win_init(void)
{
	root = new_win(GR_ROOT_WINDOW_ID, NULL, NULL, 0, 0, SW, SH, 0,
		       syscolor[GR_COLOR_DESKTOP], 0, 0, NULL, 0);
	root->mapped = 1;
	root->shown_once = 1;
	ensure_pic(root);
	pic_fill(&root->pic, &(struct rect){ 0, 0, SW, SH }, 1, 0, 0, SW, SH,
		 sx_pixel(root->bgcolor), 0);
	focus = root;
	mousewin = root;
}
