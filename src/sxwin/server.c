/*
 * sxwin: the SX-Linux display server. It owns the screen, the mouse and
 * the keyboard, keeps a picture of every window (see sxwin.h), frames
 * programs' windows the Windows 95 way (wm.c) and serves programs that
 * use the Nano-X calls in nano-X.h over a Unix socket (proto.h).
 *
 * This file: start-up, the main loop, the programs' connections and
 * their requests.
 *
 *   sxwin [-p program [args]]   start, then run program (the desktop);
 *                               the server stops when it ends
 *   SXWIN_HEADLESS=1 sxwin      no screen or input devices (tests)
 *   SXWIN_SOCKET=path           another socket than /tmp/.sxwin
 *
 * Ctrl+Alt+Backspace stops it; the console comes back as it was.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "sxwin.h"
#include "proto.h"
#include "common.h"

struct client *clients;
GR_COLOR syscolor[MAXSYSCOLORS] = {
	GR_RGB(0, 128, 128),	/* desktop */
	GR_RGB(0, 0, 128),	/* active caption */
	GR_RGB(255, 255, 255),	/* active caption text */
	GR_RGB(128, 128, 128),	/* inactive caption */
	GR_RGB(192, 192, 192),	/* inactive caption text */
	GR_RGB(0, 0, 0),	/* 3D frame */
	GR_RGB(128, 128, 128),	/* button shadow */
	GR_RGB(192, 192, 192),	/* 3D light */
	GR_RGB(255, 255, 255),	/* button highlight */
	GR_RGB(192, 192, 192),	/* app window */
	GR_RGB(0, 0, 0),	/* app text */
	GR_RGB(192, 192, 192),	/* button face */
	GR_RGB(0, 0, 0),	/* button text */
	GR_RGB(255, 255, 255),	/* window */
	GR_RGB(0, 0, 0),	/* window text */
	GR_RGB(0, 0, 128),	/* highlight */
	GR_RGB(255, 255, 255),	/* highlight text */
	GR_RGB(128, 128, 128),	/* gray text */
	GR_RGB(0, 0, 0),	/* menu text */
	GR_RGB(192, 192, 192),	/* menu */
	GR_RGB(0, 0, 0),	/* window frame */
	GR_RGB(192, 192, 192),	/* window frame light */
};
int sysclr[MAXSYSCOLORS];

static int lfd = -1;
static const char *sockpath;
static int slots_used[64];
static pid_t child_pid;
static volatile sig_atomic_t got_signal, child_done;

long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

static long now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000L + ts.tv_nsec / 1000;
}

/*
 * Where the server's time goes, for sxwtest bench (SxServerStats):
 * microseconds painting the screen, and handling requests (less the
 * painting done inside a request, SxPaintSync's).
 */
static long st_paint, st_req, st_paint_in_req;
static int in_req;

/* when the last paint was done, and how long it took (ms): SX_FRAME */
static long paint_end, paint_took;

static void put(struct client *c, int type, const void *data, size_t n);

/* the frames programs wait for are on the screen (or not in sight) */
static void answer_frames(void)
{
	struct client *c;

	for (c = clients; c; c = c->next)
		if (c->framed) {
			c->framed = 0;
			put(c, SX_PAINTED, NULL, 0);
		}
}

static void paint_now(void)
{
	long t = now_us();
	struct client *c;

	screen_update();
	t = now_us() - t;
	paint_end = now_ms();
	paint_took = t < 50000 ? t / 1000 : 50;
	st_paint += t;
	if (in_req)
		st_paint_in_req += t;
	for (c = clients; c; c = c->next)
		c->drew = 0;
	answer_frames();
}

/* ---- sending to programs ---- */

static void flush_client(struct client *c)
{
	while (c->outlen && !c->dead) {
		ssize_t n = send(c->fd, c->out, c->outlen, MSG_DONTWAIT | MSG_NOSIGNAL);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno != EAGAIN && errno != EWOULDBLOCK)
				c->dead = 1;
			return;
		}
		memmove(c->out, c->out + n, c->outlen - n);
		c->outlen -= n;
	}
}

static void put(struct client *c, int type, const void *data, size_t n)
{
	struct sx_hdr h;
	size_t need = c->outlen + sizeof(h) + n;

	if (c->dead)
		return;
	if (need > c->outcap) {
		size_t cap = c->outcap ? c->outcap : 4096;
		u8 *nb;
		while (cap < need)
			cap *= 2;
		if (cap > (4u << 20)) {	/* a program that stopped reading */
			c->dead = 1;
			return;
		}
		nb = realloc(c->out, cap);
		if (!nb) {
			c->dead = 1;
			return;
		}
		c->out = nb;
		c->outcap = cap;
	}
	h.type = type;
	h.pad = 0;
	h.len = sizeof(h) + n;
	memcpy(c->out + c->outlen, &h, sizeof(h));
	if (n)
		memcpy(c->out + c->outlen + sizeof(h), data, n);
	c->outlen += sizeof(h) + n;
}

void send_event(struct client *c, const GR_EVENT *ev)
{
	if (c) {
		put(c, SX_EVENT, ev, sizeof(*ev));
		/* it may draw again in answer: not idle until it says so */
		c->nev++;
		c->idle = 0;
		if (ev->type == GR_EVENT_TYPE_EXPOSURE) {
			c->exposing = 1;
			c->expose_at = c->nev;
			c->expose_ms = now_ms();
		}
	}
}

static void reply(struct client *c, const void *data, size_t n)
{
	put(c, SX_REPLY, data, n);
}

void kill_client(struct client *c)
{
	c->dead = 1;
}

/* ---- requests ---- */

static struct win *own_win(struct client *c, GR_WINDOW_ID id)
{
	(void)c;
	return find_win(id);
}

static void do_newwin(struct client *c, struct sx_req *r, size_t len)
{
	struct sx_newwin_x *x = (struct sx_newwin_x *)(r + 1);
	struct win *parent;
	char *title = NULL;

	if (len < sizeof(*r) + sizeof(*x))
		return;
	if ((r->id >> SX_IDSHIFT) != (uint32_t)c->slot + 1)
		return;		/* not one of its ids */
	parent = find_win(r->a[7]);
	if (!parent)
		return;
	if (x->titlelen && sizeof(*r) + sizeof(*x) + x->titlelen <= len) {
		title = malloc(x->titlelen + 1);
		if (title) {
			memcpy(title, x + 1, x->titlelen);
			title[x->titlelen] = 0;
		}
	}
	/* over the whole screen, to catch the click that closes a menu */
	if (x->inputonly && parent == root)
		x->props |= SX_WM_PROPS_POPUP;
	new_win(r->id, parent, c, r->a[0], r->a[1], r->a[2], r->a[3], r->a[4],
		r->a[5], r->a[6], x->props, title, x->inputonly);
	free(title);
}

static void do_setprops(struct win *w, struct sx_req *r, size_t len)
{
	struct sx_props *p = (struct sx_props *)(r + 1);
	struct win *f = w->frame;

	if (len < sizeof(*r) + sizeof(*p))
		return;
	win_serial++;
	if (p->flags & GR_WM_FLAGS_PROPS) {
		w->props = (p->props & ~SX_WM_PROPS_OWNED) |
			(w->ownerid ? SX_WM_PROPS_OWNED : 0);
		if (f)
			f->props = p->props;
	}
	if ((p->flags & GR_WM_FLAGS_TITLE) &&
	    sizeof(*r) + sizeof(*p) + p->titlelen <= len) {
		free(w->title);
		w->title = malloc(p->titlelen + 1);
		if (w->title) {
			memcpy(w->title, p + 1, p->titlelen);
			w->title[p->titlelen] = 0;
		}
	}
	if (p->flags & GR_WM_FLAGS_BACKGROUND)
		w->bgcolor = p->background;
	if ((p->flags & GR_WM_FLAGS_BORDERSIZE) && !f)
		w->border = p->bordersize;
	if (p->flags & GR_WM_FLAGS_BORDERCOLOR)
		w->bordercolor = p->bordercolor;
	if (f && (p->flags & (GR_WM_FLAGS_PROPS | GR_WM_FLAGS_TITLE)))
		wm_draw(f);
}

static void do_getprops(struct client *c, struct win *w)
{
	struct sx_props p;
	size_t tl = w && w->title ? strlen(w->title) : 0;
	u8 *buf = malloc(sizeof(p) + tl + 1);

	memset(&p, 0, sizeof(p));
	if (w) {
		p.flags = GR_WM_FLAGS_PROPS | GR_WM_FLAGS_TITLE |
			GR_WM_FLAGS_BACKGROUND | GR_WM_FLAGS_BORDERSIZE |
			GR_WM_FLAGS_BORDERCOLOR;
		p.props = w->props;
		p.background = w->bgcolor;
		p.bordersize = w->border;
		p.bordercolor = w->bordercolor;
		p.titlelen = tl;
	}
	if (!buf) {
		p.titlelen = 0;
		reply(c, &p, sizeof(p));
		return;
	}
	memcpy(buf, &p, sizeof(p));
	if (tl)
		memcpy(buf + sizeof(p), w->title, tl);
	reply(c, buf, sizeof(p) + tl);
	free(buf);
}

static void do_wininfo(struct client *c, struct win *w)
{
	GR_WINDOW_INFO i;
	struct win *s;

	memset(&i, 0, sizeof(i));
	if (w) {
		i.wid = w->id;
		i.parent = w->parent ? w->parent->id : 0;
		i.child = w->child ? w->child->id : 0;
		i.sibling = w->sib ? w->sib->id : 0;
		i.inputonly = w->inputonly;
		i.mapped = w->mapped;
		i.realized = realized(w);
		i.x = w->x;
		i.y = w->y;
		i.width = w->w;
		i.height = w->h;
		i.bordersize = w->border;
		i.bordercolor = w->bordercolor;
		i.background = w->bgcolor;
		i.eventmask = sel_mask(w, c);
		i.props = w->props;
		s = w->client ? w->client : w;
		i.processid = s->owner ? s->owner->pid : getpid();
	}
	reply(c, &i, sizeof(i));
}

/* a drawing request: the clip list and picture of its window */
static struct pic *draw_target(GR_WINDOW_ID id, struct rect *clip, int *n,
	int *ox, int *oy, struct win **tw)
{
	struct win *w = find_win(id), *t;

	if (!w || !drawable(w))
		return NULL;
	t = top_of(w);
	if (!t->pic.pl[0]) {
		struct rect o;
		o.x0 = t->x - t->border;
		o.y0 = t->y - t->border;
		if (pic_alloc(&t->pic, o.x0, o.y0, t->w + 2 * t->border,
			      t->h + 2 * t->border) < 0)
			return NULL;
	}
	*n = clip_build(w, clip, 128, 0);
	if (!*n)
		return NULL;
	*ox = abs_x(w) - t->pic.bx * 8;
	*oy = abs_y(w) - t->pic.y;
	*tw = t;
	return &t->pic;
}

/* show the part of top-level t that a drawing request touched */
static void drawn(struct win *t, int x0, int y0, int x1, int y1)
{
	int sx = t->pic.bx * 8, sy = t->pic.y;

	top_damage(t, sx + x0, sy + y0, sx + x1, sy + y1);
}

/* Cut a clip list down to the box x0,y0 - x1,y1: returns how many are left */
static int clip_cut(struct rect *clip, int n, int x0, int y0, int x1, int y1)
{
	int i, k = 0;

	for (i = 0; i < n; i++) {
		struct rect r = clip[i];
		if (r.x0 < x0) r.x0 = x0;
		if (r.y0 < y0) r.y0 = y0;
		if (r.x1 > x1) r.x1 = x1;
		if (r.y1 > y1) r.y1 = y1;
		if (r.x0 < r.x1 && r.y0 < r.y1)
			clip[k++] = r;
	}
	return k;
}

static void do_draw(struct client *c, struct sx_draw *d, size_t len)
{
	struct rect clip[128], bb;
	struct win *t;
	struct pic *p;
	int n, ox, oy, i;
	int32_t *a = d->a;

	p = draw_target(d->id, clip, &n, &ox, &oy, &t);
	if (!p)
		return;
	/* what can change: the clip list's outline */
	bb = clip[0];
	for (i = 1; i < n; i++) {
		if (clip[i].x0 < bb.x0) bb.x0 = clip[i].x0;
		if (clip[i].y0 < bb.y0) bb.y0 = clip[i].y0;
		if (clip[i].x1 > bb.x1) bb.x1 = clip[i].x1;
		if (clip[i].y1 > bb.y1) bb.y1 = clip[i].y1;
	}
	switch (d->h.type) {
	case SX_POINTS: {
		int32_t *pt = (int32_t *)(d + 1);
		int k, np = a[0];
		if (len < sizeof(*d) + (size_t)np * 8)
			return;
		for (k = 0; k < np; k++) {
			int x = ox + pt[2 * k], y = oy + pt[2 * k + 1];
			pic_point(p, clip, n, x, y, d->fg, d->mode);
			drawn(t, x, y, x + 1, y + 1);
		}
		return;
	}
	case SX_LINE:
		pic_line(p, clip, n, ox + a[0], oy + a[1], ox + a[2], oy + a[3],
			 d->fg, d->mode);
		bb = (struct rect){ ox + (a[0] < a[2] ? a[0] : a[2]),
			oy + (a[1] < a[3] ? a[1] : a[3]),
			ox + (a[0] > a[2] ? a[0] : a[2]) + 1,
			oy + (a[1] > a[3] ? a[1] : a[3]) + 1 };
		break;
	case SX_RECT:
		if (a[2] <= 0 || a[3] <= 0)
			return;
		pic_fill(p, clip, n, ox + a[0], oy + a[1], a[2], 1, d->fg, d->mode);
		if (a[3] > 1)
			pic_fill(p, clip, n, ox + a[0], oy + a[1] + a[3] - 1, a[2], 1,
				 d->fg, d->mode);
		if (a[3] > 2) {
			pic_fill(p, clip, n, ox + a[0], oy + a[1] + 1, 1, a[3] - 2,
				 d->fg, d->mode);
			if (a[2] > 1)
				pic_fill(p, clip, n, ox + a[0] + a[2] - 1, oy + a[1] + 1,
					 1, a[3] - 2, d->fg, d->mode);
		}
		bb = (struct rect){ ox + a[0], oy + a[1], ox + a[0] + a[2], oy + a[1] + a[3] };
		break;
	case SX_FILLRECT:
		pic_fill(p, clip, n, ox + a[0], oy + a[1], a[2], a[3], d->fg, d->mode);
		bb = (struct rect){ ox + a[0], oy + a[1], ox + a[0] + a[2], oy + a[1] + a[3] };
		break;
	case SX_ELLIPSE:
		pic_ellipse(p, clip, n, ox + a[0], oy + a[1], a[2], a[3], d->fg,
			    d->mode, a[4]);
		bb = (struct rect){ ox + a[0] - a[2], oy + a[1] - a[3],
			ox + a[0] + a[2] + 1, oy + a[1] + a[3] + 1 };
		break;
	case SX_POLY: {
		int np = a[0], k;
		int32_t *pt = (int32_t *)(d + 1), *q;
		if (len < sizeof(*d) + (size_t)np * 8 || np <= 0)
			return;
		q = malloc(np * 8);
		if (!q)
			return;
		bb = (struct rect){ 1 << 30, 1 << 30, -(1 << 30), -(1 << 30) };
		for (k = 0; k < np; k++) {
			q[2 * k] = ox + pt[2 * k];
			q[2 * k + 1] = oy + pt[2 * k + 1];
			if (q[2 * k] < bb.x0) bb.x0 = q[2 * k];
			if (q[2 * k + 1] < bb.y0) bb.y0 = q[2 * k + 1];
			if (q[2 * k] + 1 > bb.x1) bb.x1 = q[2 * k] + 1;
			if (q[2 * k + 1] + 1 > bb.y1) bb.y1 = q[2 * k + 1] + 1;
		}
		pic_poly(p, clip, n, q, np, d->fg, d->mode, a[1]);
		free(q);
		break;
	}
	case SX_TEXT: {
		const char *s = (const char *)(d + 1);
		const struct sxfont *f = sx_font(d->font);
		int w;
		if (len < sizeof(*d) + (size_t)a[2])
			return;
		w = sx_textwidth(f, s, a[2]);
		pic_text(p, clip, n, ox + a[0], oy + a[1], s, a[2], d->font, d->fg,
			 d->bg, d->usebg, d->mode);
		if (a[3])	/* bold: again, one pixel to the right */
			pic_text(p, clip, n, ox + a[0] + 1, oy + a[1], s, a[2],
				 d->font, d->fg, d->bg, 0, d->mode);
		bb = (struct rect){ ox + a[0], oy + a[1], ox + a[0] + w + 1,
			oy + a[1] + f->height };
		break;
	}
	case SX_BITMAP:
		if (a[2] <= 0 || a[3] <= 0 || len < sizeof(*d) +
		    (size_t)GR_BITMAP_SIZE(a[2], a[3]) * sizeof(GR_BITMAP))
			return;
		pic_bitmap(p, clip, n, ox + a[0], oy + a[1], a[2], a[3],
			   (const GR_BITMAP *)(d + 1), d->fg, d->bg, d->usebg, d->mode);
		bb = (struct rect){ ox + a[0], oy + a[1], ox + a[0] + a[2], oy + a[1] + a[3] };
		break;
	case SX_COPYAREA: {
		struct win *sw = find_win(a[4]), *st;
		struct rect s, dr;
		int sx, sy, onscreen = 0;
		if (!sw || sw->inputonly)
			return;
		st = top_of(sw);
		if (!st->pic.pl[0])
			return;
		/*
		 * Only the clip rectangles the copy lands in count. The
		 * editor's text window has a second one below its scroll
		 * area, and with two the copy went through a temporary
		 * picture and could not be done on the screen.
		 */
		n = clip_cut(clip, n, ox + a[0], oy + a[1],
			     ox + a[0] + a[2], oy + a[1] + a[3]);
		if (!n)
			return;
		sx = abs_x(sw) - st->pic.bx * 8 + a[5];
		sy = abs_y(sw) - st->pic.y + a[6];
		/*
		 * A scroll inside one uncovered window: copy on the screen
		 * too (scroll_ok in screen.c), after painting what is
		 * waiting, so the screen matches the picture before both
		 * are copied.
		 */
		if (st == t && n == 1) {
			int px = t->pic.bx * 8, py = t->pic.y;
			dr = (struct rect){ ox + a[0], oy + a[1],
				ox + a[0] + a[2], oy + a[1] + a[3] };
			if (dr.x0 < clip[0].x0) dr.x0 = clip[0].x0;
			if (dr.y0 < clip[0].y0) dr.y0 = clip[0].y0;
			if (dr.x1 > clip[0].x1) dr.x1 = clip[0].x1;
			if (dr.y1 > clip[0].y1) dr.y1 = clip[0].y1;
			s.x0 = dr.x0 + sx - (ox + a[0]) + px;
			s.y0 = dr.y0 + sy - (oy + a[1]) + py;
			s.x1 = s.x0 + (dr.x1 - dr.x0);
			s.y1 = s.y0 + (dr.y1 - dr.y0);
			dr.x0 += px;
			dr.x1 += px;
			dr.y0 += py;
			dr.y1 += py;
			if (dr.x0 < dr.x1 && dr.y0 < dr.y1 &&
			    scroll_ok(t, &s, &dr)) {
				paint_now();
				c->drew = 1;	/* it is still drawing */
				onscreen = 1;
			}
		}
		pic_copy(p, clip, n, ox + a[0], oy + a[1], &st->pic, sx, sy, a[2], a[3]);
		if (onscreen) {
			scroll_copy(t, &s, &dr);
			return;
		}
		bb = (struct rect){ ox + a[0], oy + a[1], ox + a[0] + a[2], oy + a[1] + a[3] };
		break;
	}
	case SX_AREA:
		if (a[2] <= 0 || a[3] <= 0 || a[2] > 4096 || a[3] > 4096 ||
		    len < sizeof(*d) + (size_t)a[2] * a[3])
			return;
		pic_area(p, clip, n, ox + a[0], oy + a[1], a[2], a[3],
			 (const unsigned char *)(d + 1));
		bb = (struct rect){ ox + a[0], oy + a[1], ox + a[0] + a[2], oy + a[1] + a[3] };
		break;
	default:
		return;
	}
	drawn(t, bb.x0, bb.y0, bb.x1, bb.y1);
}

static int frame_ready(struct client *me, long t);

static void handle(struct client *c, struct sx_hdr *h)
{
	struct sx_req *r = (struct sx_req *)h;
	size_t len = h->len;
	struct win *w = NULL;

	c->idle = 0;
	if (h->type != SX_IDLE && h->type != SX_FRAME)
		c->drew = 1;
	if (h->type >= SX_POINTS && h->type <= SX_AREA) {
		if (len >= sizeof(struct sx_draw))
			do_draw(c, (struct sx_draw *)h, len);
		return;
	}
	if (len < sizeof(*r))
		return;
	if (h->type == SX_IDLE || h->type == SX_FRAME) {
		/*
		 * Idle only if it had read every event sent to it: a new
		 * window's exposure may be on its way, and painting before
		 * the program has drawn in answer shows the empty window
		 * first and paints it twice (a menu, opening).
		 */
		c->idle = r->id == c->nev;
		if (c->exposing && (int32_t)(r->id - c->expose_at) >= 0)
			c->exposing = 0;
		if (h->type == SX_IDLE)
			return;
		c->framed = 1;
		if (!screen_pending())
			answer_frames();
		else if (frame_ready(c, now_ms()))
			paint_now();
		return;
	}
	if (h->type != SX_NEWWIN && h->type != SX_HELLO)
		w = own_win(c, r->id);
	switch (h->type) {
	case SX_HELLO: {
		uint32_t base[2] = { (uint32_t)(c->slot + 1) << SX_IDSHIFT,
			SX_VERSION };
		c->pid = r->a[0];
		reply(c, base, sizeof(base));
		break;
	}
	case SX_NEWWIN:
		do_newwin(c, r, len);
		break;
	case SX_DESTROY:
		if (w)
			destroy_win(w);
		break;
	case SX_MAP:
		if (w)
			map_win(w);
		break;
	case SX_UNMAP:
		if (w)
			unmap_win(w);
		break;
	case SX_RAISE:
		if (w)
			raise_win(w);
		break;
	case SX_LOWER:
		if (w)
			lower_win(w);
		break;
	case SX_MOVE:
		if (w)
			move_win(w, r->a[0], r->a[1]);
		break;
	case SX_RESIZE:
		if (w)
			resize_win(w, r->a[0], r->a[1]);
		break;
	case SX_REPARENT: {
		struct win *np = find_win(r->a[0]);
		if (w && np)
			reparent_win(w, np, r->a[1], r->a[2]);
		break;
	}
	case SX_WININFO:
		do_wininfo(c, w);
		break;
	case SX_SETPROPS:
		if (w)
			do_setprops(w, r, len);
		break;
	case SX_GETPROPS:
		do_getprops(c, w);
		break;
	case SX_SETBG:
		if (w)
			w->bgcolor = r->a[0];
		break;
	case SX_SETBORDERCOLOR:
		if (w)
			w->bordercolor = r->a[0];
		break;
	case SX_CLEAR:
		/*
		 * A frame is the server's: clearing it means "draw it again"
		 * (Settings does that after a new colour scheme), not filling
		 * it with its background, which would wipe the title bar.
		 */
		if (w && w->client)
			wm_draw(w);
		else if (w)
			clear_area(w, r->a[0], r->a[1], r->a[2], r->a[3], r->a[4]);
		break;
	case SX_CLOSEWIN:
		if (w)
			close_req(w);
		break;
	case SX_KILLWIN:
		if (w && w->owner)
			kill_client(w->owner);
		break;
	case SX_SETFOCUS:
		if (w)		/* a frame: the window in it that had it last */
			set_focus(w->client ? typed_in(w) : w);
		break;
	case SX_SERIAL: {
		int32_t n = win_serial;
		reply(c, &n, sizeof(n));
		break;
	}
	case SX_GETFOCUS: {
		uint32_t id = focus ? focus->id : GR_ROOT_WINDOW_ID;
		reply(c, &id, sizeof(id));
		break;
	}
	case SX_SELECT:
		if (w)
			select_events(w, c, r->a[0]);
		break;
	case SX_GRABKEY: {
		int32_t ok = w ? grab_key(w, c, r->a[0], r->a[1]) : 0;
		reply(c, &ok, sizeof(ok));
		break;
	}
	case SX_UNGRABKEY:
		if (w)
			ungrab_key(w, c, r->a[0]);
		break;
	case SX_SCREENINFO: {
		struct sx_screen s = { ptr_x, ptr_y };
		reply(c, &s, sizeof(s));
		break;
	}
	case SX_GETSYSCOLOR: {
		uint32_t col = (r->a[0] >= 0 && r->a[0] < MAXSYSCOLORS) ?
			syscolor[r->a[0]] : 0;
		reply(c, &col, sizeof(col));
		break;
	}
	case SX_SETSYSCOLOR:
		if (r->a[0] >= 0 && r->a[0] < MAXSYSCOLORS) {
			syscolor[r->a[0]] = r->a[1];
			sysclr[r->a[0]] = sx_pixel(r->a[1]);
		}
		break;
	case SX_SYNC:
		if (r->a[0] == 3) {	/* SxServerStats (sxwtest bench) */
			int32_t st[2];
			st[0] = st_paint;
			st[1] = st_req - st_paint_in_req;
			st_paint = st_req = st_paint_in_req = 0;
			reply(c, st, sizeof(st));
			break;
		}
		if (r->a[0] == 2)	/* SxMerge (sxwtest bench) */
			screen_set_merge(r->a[1]);
		else if (r->a[0])	/* SxPaintSync: paint first */
			paint_now();
		reply(c, NULL, 0);
		break;
	case SX_BELL:
		break;
	case SX_TITLEFONT:
		wm_title_font = r->a[0] != 0;
		break;
	case SX_FULLDRAG:
		wm_full_drag = r->a[0] != 0;
		break;
	case SX_OWNER:
		if (w)
			set_owner(w, find_win(r->a[0]), r->a[1]);
		break;
	case SX_GETOWNER: {
		uint32_t id = w ? w->ownerid : 0;
		reply(c, &id, sizeof(id));
		break;
	}
	case SX_MINSIZE:
		if (w) {
			w->minw = r->a[0];
			w->minh = r->a[1];
		}
		break;
	case SX_FULL:
		if (w && w->frame)
			wm_full(w->frame, r->a[0]);
		break;
	case SX_SETICON:
		if (w && len >= sizeof(*r) + SX_ICONSIZE) {
			if (!w->icon)
				w->icon = malloc(SX_ICONSIZE);
			if (w->icon)
				memcpy(w->icon, r + 1, SX_ICONSIZE);
			win_serial++;
		}
		break;
	case SX_GETICON:
		reply(c, w ? w->icon : NULL, w && w->icon ? SX_ICONSIZE : 0);
		break;
	case SX_TRAY: {
		static GR_WINDOW_ID tray;
		uint32_t id;

		if (r->a[0] && w)
			tray = w->id;
		id = find_win(tray) ? tray : 0;
		reply(c, &id, sizeof(id));
		break;
	}
	case SX_INJECTPTR:
		mouse_event(r->a[0] < 0 ? 0 : r->a[0] >= SW ? SW - 1 : r->a[0],
			    r->a[1] < 0 ? 0 : r->a[1] >= SH ? SH - 1 : r->a[1],
			    r->a[2]);
		break;
	case SX_INJECTKEY:
		key_event(r->id, r->a[0], r->a[1], r->a[2], r->a[3]);
		break;
	case SX_SCREENSHOT: {
		char path[256];
		size_t n = r->a[0];
		if (n < sizeof(path) && sizeof(*r) + n <= len) {
			memcpy(path, r + 1, n);
			path[n] = 0;
			paint_now();
			screen_shot(path);
		}
		reply(c, NULL, 0);
		break;
	}
	}
}

/* ---- connections ---- */

static void new_client(void)
{
	int fd = accept(lfd, NULL, NULL), slot;
	struct client *c;

	if (fd < 0)
		return;
	for (slot = 0; slot < 64 && slots_used[slot]; slot++)
		;
	c = slot < 64 ? calloc(1, sizeof(*c)) : NULL;
	if (!c) {
		close(fd);
		return;
	}
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	fcntl(fd, F_SETFD, FD_CLOEXEC);
	slots_used[slot] = 1;
	c->fd = fd;
	c->slot = slot;
	c->next = clients;
	clients = c;
}

/*
 * Pacing, so one program that draws a lot (a terminal printing a long
 * listing) doesn't freeze the pointer and everything else:
 * - requests are handled in slices of at most SLICE_MS; what is left
 *   waits for the next round, after the mouse and keyboard;
 * - damage is painted once programs have been quiet for PAINT_IDLE_MS,
 *   or PAINT_MAX_MS after it first came, not after every batch: each
 *   paint of a whole window is tens of milliseconds of VGA writes on
 *   the laptop, and a terminal scroll damages the whole window;
 * - but at once when every program that drew since the last paint has
 *   said it is waiting for events (SX_IDLE, sent by the library before
 *   it blocks): its drawing is done, so a key or a click shows without
 *   the 20 ms (30 with the kernel's 10 ms ticks) of waiting;
 * - at once too when a program that goes on drawing says that a frame is
 *   complete (SX_FRAME: the Terminal, for each piece of output), and it
 *   gets its SX_PAINTED then. But the screen rests for as long as the
 *   last paint took (50 ms at most), so painting leaves time to work, and
 *   what a program draws faster than that goes into fewer frames. By
 *   the rules above alone, an animation in the Terminal was painted
 *   every 320 ms on the laptop, several of its steps at a time;
 * - the pointer moves at once in every round.
 */
#define SLICE_MS	40
#define PAINT_IDLE_MS	20
#define PAINT_MAX_MS	100
#define PAINT_EXPOSE_MS	300

/*
 * A program that was sent an exposure (a window of its own appeared or
 * was uncovered) and has not drawn it yet: until then, for at most
 * PAINT_EXPOSE_MS, damage waits for it, whatever the other rules say.
 * The library keeps a program's requests until it waits for events,
 * so the server hears nothing while a menu is drawn, and painting after
 * PAINT_IDLE_MS of quiet showed the Start menu as an empty grey box
 * before its items. Returns when the wait ends (0: none).
 */
static long expose_until(long t)
{
	struct client *c;
	long until = 0;

	for (c = clients; c; c = c->next)
		if (!c->dead && c->exposing &&
		    t - c->expose_ms < PAINT_EXPOSE_MS &&
		    c->expose_ms + PAINT_EXPOSE_MS > until)
			until = c->expose_ms + PAINT_EXPOSE_MS;
	return until;
}

/* has every program (but `me`) that drew since the last paint finished? */
static int all_waiting(struct client *me)
{
	struct client *c;

	for (c = clients; c; c = c->next)
		if (!c->dead && c != me &&
		    (c->busy || c->inlen || (c->drew && !c->idle)))
			return 0;
	return 1;
}

/* may a frame of program `me` (0: whichever is waiting) be painted? */
static int frame_ready(struct client *me, long t)
{
	return t - paint_end >= paint_took && !expose_until(t) &&
	       all_waiting(me);
}

static int frame_waiting(void)
{
	struct client *c;

	for (c = clients; c; c = c->next)
		if (c->framed && !c->dead)
			return 1;
	return 0;
}

/* handle whole requests until the deadline; returns how many */
static int run_client(struct client *c, long deadline)
{
	size_t off = 0;
	int done = 0;

	c->busy = 0;
	while (c->inlen - off >= sizeof(struct sx_hdr)) {
		struct sx_hdr *h = (struct sx_hdr *)(c->in + off);
		if (h->len < sizeof(*h) || h->len > (64u << 20)) {
			c->dead = 1;
			return done;
		}
		if (c->inlen - off < h->len)
			break;
		if ((done & 15) == 15 && now_ms() >= deadline) {
			c->busy = 1;
			break;
		}
		handle(c, h);
		off += h->len;
		done++;
		if (c->dead)
			break;
	}
	memmove(c->in, c->in + off, c->inlen - off);
	c->inlen -= off;
	return done;
}

static void read_client(struct client *c)
{

	for (;;) {
		ssize_t n;
		if (c->incap - c->inlen < 4096) {
			size_t cap = c->incap ? c->incap * 2 : 16384;
			u8 *nb = realloc(c->in, cap);
			if (!nb) {
				c->dead = 1;
				return;
			}
			c->in = nb;
			c->incap = cap;
		}
		n = recv(c->fd, c->in + c->inlen, c->incap - c->inlen, MSG_DONTWAIT);
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
			break;
		if (n <= 0) {
			c->dead = 1;
			break;
		}
		c->inlen += n;
		if ((size_t)n < 4096)
			break;
	}
}

static void drop_dead(void)
{
	struct client **pp, *c;

	for (pp = &clients; (c = *pp); ) {
		if (!c->dead) {
			pp = &c->next;
			continue;
		}
		*pp = c->next;
		client_gone(c);
		close(c->fd);
		slots_used[c->slot] = 0;
		free(c->in);
		free(c->out);
		free(c);
	}
}

/* ---- start and stop ---- */

static void on_signal(int s)
{
	got_signal = s;
}

static void on_child(int s)
{
	(void)s;
	child_done = 1;
}

static void stop(void)
{
	/* text mode back first, then the console: it redraws its text
	 * only once the VGA is in text mode again */
	screen_close();
	input_close();
	if (lfd >= 0) {
		close(lfd);
		unlink(sockpath);
	}
}

static void on_crash(int s)
{
	/* give the console back even if something went badly wrong */
	stop();
	signal(s, SIG_DFL);
	raise(s);
}

static int listen_socket(void)
{
	struct sockaddr_un sa;

	sockpath = getenv("SXWIN_SOCKET");
	if (!sockpath)
		sockpath = SX_SOCKET;
	lfd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (lfd < 0)
		return -1;
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	strncpy(sa.sun_path, sockpath, sizeof(sa.sun_path) - 1);
	/* a socket that answers belongs to a server that is running: a
	 * second one would fight it for the screen. One that doesn't is
	 * left over from a server that was killed. */
	if (connect(lfd, (struct sockaddr *)&sa, sizeof(sa)) == 0) {
		fprintf(stderr, "sxwin: already running (%s)\n", sockpath);
		close(lfd);
		lfd = -1;
		return -1;
	}
	close(lfd);
	lfd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (lfd < 0)
		return -1;
	unlink(sockpath);
	if (bind(lfd, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
	    listen(lfd, 16) < 0) {
		perror("sxwin: socket");
		return -1;
	}
	chmod(sockpath, 0777);
	fcntl(lfd, F_SETFD, FD_CLOEXEC);
	return 0;
}

int main(int argc, char **argv)
{
	int i;
	long last_data = 0, dmg_since = 0;

	headless = getenv("SXWIN_HEADLESS") != NULL;
	for (i = 0; i < MAXSYSCOLORS; i++)
		sysclr[i] = sx_pixel(syscolor[i]);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGHUP, on_signal);
	signal(SIGSEGV, on_crash);
	signal(SIGBUS, on_crash);
	signal(SIGFPE, on_crash);
	signal(SIGABRT, on_crash);
	signal(SIGCHLD, on_child);

	if (listen_socket() < 0)
		return 1;
	/* the console first: on KD_GRAPHICS it saves its text, which must
	 * still be there (in graphics mode the text memory reads 0xFF) */
	input_open();
	if (screen_open() < 0) {
		stop();
		return 1;
	}
	win_init();
	screen_paint_all();

	if (argc > 2 && !strcmp(argv[1], "-p")) {
		child_pid = fork();
		if (child_pid == 0) {
			screen_child();
			execvp(argv[2], argv + 2);
			perror(argv[2]);
			_exit(127);
		}
	}

	while (!quit_wanted && !got_signal) {
		struct pollfd pf[80];
		struct client *cl[80];
		int n = 0, k, ifds[4], ni, timeout = -1, busy = 0, did = 0;
		long t;

		if (child_done) {
			int st;
			pid_t p;
			child_done = 0;
			while ((p = waitpid(-1, &st, WNOHANG)) > 0)
				if (p == child_pid)
					quit_wanted = 1;
			if (quit_wanted)
				break;
		}
		pf[n].fd = lfd;
		pf[n].events = POLLIN;
		cl[n++] = NULL;
		ni = input_fds(ifds, 4);
		for (k = 0; k < ni; k++) {
			pf[n].fd = ifds[k];
			pf[n].events = POLLIN;
			cl[n++] = NULL;
		}
		{
			struct client *c;
			for (c = clients; c && n < 80; c = c->next) {
				pf[n].fd = c->fd;
				pf[n].events = POLLIN | (c->outlen ? POLLOUT : 0);
				cl[n++] = c;
			}
		}
		{
			struct client *c;
			for (c = clients; c; c = c->next)
				busy |= c->busy;
		}
		if (busy) {
			timeout = 0;
		} else if (screen_pending()) {
			long tn = now_ms(), due = expose_until(tn);
			if (!due) {
				due = last_data + PAINT_IDLE_MS;
				if (due > dmg_since + PAINT_MAX_MS)
					due = dmg_since + PAINT_MAX_MS;
				if (frame_waiting() && all_waiting(NULL) &&
				    due > paint_end + paint_took)
					due = paint_end + paint_took;
			}
			timeout = due - tn;
			if (timeout < 0)
				timeout = 0;
		}
		if (poll(pf, n, timeout) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		/* the mouse and keyboard first */
		for (k = 0; k < n; k++)
			if (pf[k].revents && !cl[k] && pf[k].fd != lfd)
				input_read(pf[k].fd);
		for (k = 0; k < n; k++) {
			if (!pf[k].revents)
				continue;
			if (cl[k]) {
				if (pf[k].revents & (POLLIN | POLLHUP | POLLERR))
					read_client(cl[k]);
				if (pf[k].revents & POLLOUT)
					flush_client(cl[k]);
			} else if (pf[k].fd == lfd) {
				new_client();
			}
		}
		{
			struct client *c;
			long deadline = now_ms() + SLICE_MS, t0 = now_us();
			in_req = 1;
			for (c = clients; c; c = c->next)
				if (!c->dead && c->inlen)
					did += run_client(c, deadline);
			in_req = 0;
			st_req += now_us() - t0;
		}
		drop_dead();
		t = now_ms();
		if (did)
			last_data = t;
		if (!screen_pending()) {
			dmg_since = 0;
			answer_frames();	/* another console is shown */
		} else if (!dmg_since)
			dmg_since = t;
		busy = 0;
		{
			struct client *c;
			for (c = clients; c; c = c->next)
				busy |= c->busy;
		}
		if (screen_pending() && expose_until(t)) {
			/* a window is being drawn: wait for it (see above) */
			screen_pointer();
		} else if (screen_pending() &&
		    ((!busy && ((frame_waiting() ? frame_ready(NULL, t) :
				 all_waiting(NULL)) ||
				t - last_data >= PAINT_IDLE_MS)) ||
		     t - dmg_since >= PAINT_MAX_MS)) {
			paint_now();
			dmg_since = 0;
		} else {
			screen_pointer();
		}
		{
			struct client *c;
			for (c = clients; c; c = c->next)
				flush_client(c);
		}
		drop_dead();
	}
	if (child_pid > 0)
		kill(child_pid, SIGHUP);
	stop();
	return 0;
}
