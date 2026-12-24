/*
 * lib.c: libnano-X.a, the library programs use to talk to sxwin, with
 * the Nano-X calls listed in nano-X.h.
 *
 * Requests are collected in a buffer and sent when the program waits for
 * an event, asks something (a call that returns a value) or calls
 * GrFlush. GCs and fonts live here, in the program: a drawing request
 * carries its colours and font, so drawing never waits for the server.
 * Text sizes are measured here with the same fonts the server draws with.
 *
 * Events that arrive while the program waits for an answer are kept in a
 * queue and handed out by GrGetNextEvent in order.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "nano-X.h"
#include "proto.h"
#include "common.h"

static int sock = -1;
static uint32_t idbase, nextid;
static uint32_t version;		/* the server's SX_VERSION */

static unsigned char *obuf;		/* requests not yet sent */
static size_t olen, ocap;

static unsigned char *ibuf;		/* bytes read, not yet a whole message */
static size_t ilen, icap;

static GR_EVENT *evq;			/* events waiting for the program */
static int evhead, evcount, evcap;

static unsigned char *reply;		/* the last reply */
static size_t replylen;
static int have_reply;

struct gc {
	int used;
	GR_COLOR fgc, bgc;
	int fg, bg, usebg, mode, font;
};
static struct gc *gcs;
static int ngcs;

/* ---- sending ---- */

static void die(const char *why)
{
	fprintf(stderr, "nano-X: %s; the display server has gone\n", why);
	exit(1);
}

static void send_all(const void *p, size_t n)
{
	const unsigned char *b = p;

	while (n) {
		ssize_t k = write(sock, b, n);
		if (k < 0) {
			if (errno == EINTR)
				continue;
			die("write");
		}
		b += k;
		n -= k;
	}
}

void GrFlush(void)
{
	if (sock < 0 || !olen)
		return;
	send_all(obuf, olen);
	olen = 0;
}

static int sent_since_idle;	/* requests since the last SX_IDLE */
static uint32_t events_read;	/* events from the server, for SX_IDLE */
static int frame_out;		/* an SX_FRAME without its SX_PAINTED yet */

/* room for a request of n bytes at the end of the buffer */
static void *req(int type, size_t n)
{
	struct sx_hdr *h;

	if (sock < 0)
		return NULL;
	sent_since_idle = 1;
	n = (n + 3) & ~(size_t)3;
	if (olen + n > ocap) {
		GrFlush();
		if (n > ocap) {
			unsigned char *nb = realloc(obuf, n);
			if (!nb)
				die("out of memory");
			obuf = nb;
			ocap = n;
		}
	}
	h = (struct sx_hdr *)(obuf + olen);
	memset(h, 0, n);
	h->type = type;
	h->len = n;
	olen += n;
	return h;
}

static struct sx_req *simple(int type, GR_ID id)
{
	struct sx_req *r = req(type, sizeof(*r));

	if (r)
		r->id = id;
	return r;
}

/* ---- receiving ---- */

static void push_event(const GR_EVENT *ev)
{
	if (evcount == evcap) {
		int ncap = evcap ? evcap * 2 : 64, i;
		GR_EVENT *nq = malloc(ncap * sizeof(*nq));
		if (!nq)
			die("out of memory");
		for (i = 0; i < evcount; i++)
			nq[i] = evq[(evhead + i) % evcap];
		free(evq);
		evq = nq;
		evcap = ncap;
		evhead = 0;
	}
	evq[(evhead + evcount) % evcap] = *ev;
	evcount++;
}

/* read what has arrived (waiting for it if block); 0 if the socket has
 * nothing more for now */
static int read_some(int block)
{
	ssize_t n;
	size_t off = 0;

	if (icap - ilen < 4096) {
		unsigned char *nb = realloc(ibuf, icap + 16384);
		if (!nb)
			die("out of memory");
		ibuf = nb;
		icap += 16384;
	}
	for (;;) {
		n = recv(sock, ibuf + ilen, icap - ilen, block ? 0 : MSG_DONTWAIT);
		if (n < 0 && errno == EINTR)
			continue;
		break;
	}
	if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
		return 0;
	if (n <= 0)
		die("read");
	ilen += n;
	while (ilen - off >= sizeof(struct sx_hdr)) {
		struct sx_hdr *h = (struct sx_hdr *)(ibuf + off);
		if (h->len < sizeof(*h) || ilen - off < h->len)
			break;
		if (h->type == SX_EVENT) {
			GR_EVENT ev;
			events_read++;
			memset(&ev, 0, sizeof(ev));
			memcpy(&ev, h + 1, h->len - sizeof(*h) < sizeof(ev) ?
			       h->len - sizeof(*h) : sizeof(ev));
			push_event(&ev);
		} else if (h->type == SX_REPLY) {
			size_t rl = h->len - sizeof(*h);
			unsigned char *nr = realloc(reply, rl + 1);
			if (!nr)
				die("out of memory");
			reply = nr;
			memcpy(reply, h + 1, rl);
			reply[rl] = 0;
			replylen = rl;
			have_reply = 1;
		} else if (h->type == SX_PAINTED) {
			frame_out = 0;
		}
		off += h->len;
	}
	memmove(ibuf, ibuf + off, ilen - off);
	ilen -= off;
	return 1;
}

/* send the buffer and wait for the server's answer */
static void *wait_reply(void)
{
	if (sock < 0)
		return NULL;
	GrFlush();
	have_reply = 0;
	while (!have_reply)
		read_some(1);
	return reply;
}

/* ---- connection ---- */

int GrOpen(void)
{
	struct sockaddr_un sa;
	const char *path = getenv("SXWIN_SOCKET");
	struct sx_req *r;
	uint32_t *rep;
	int tries;

	if (sock >= 0)
		return sock;
	if (!path)
		path = SX_SOCKET;
	signal(SIGPIPE, SIG_IGN);
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	strncpy(sa.sun_path, path, sizeof(sa.sun_path) - 1);
	/* the server may still be starting (the desktop starts it) */
	for (tries = 0; ; tries++) {
		sock = socket(AF_UNIX, SOCK_STREAM, 0);
		if (sock < 0)
			return -1;
		/*
		 * Not for the programs this one starts: Files started the
		 * Text Editor, which kept Files' connection open, so Files'
		 * window stayed on the screen after it had ended until the
		 * editor was closed too.
		 */
		fcntl(sock, F_SETFD, FD_CLOEXEC);
		if (connect(sock, (struct sockaddr *)&sa, sizeof(sa)) == 0)
			break;
		close(sock);
		sock = -1;
		if (tries >= 20)
			return -1;
		usleep(100000);
	}
	ocap = 32768;
	obuf = malloc(ocap);
	if (!obuf) {
		close(sock);
		sock = -1;
		return -1;
	}
	r = simple(SX_HELLO, 0);
	r->a[0] = getpid();
	rep = wait_reply();
	idbase = rep[0];
	version = replylen >= 2 * sizeof(*rep) ? rep[1] : 0;
	nextid = idbase + 1;
	return sock;
}

void GrClose(void)
{
	if (sock < 0)
		return;
	GrFlush();
	close(sock);
	sock = -1;
}

void GrSync(void)
{
	simple(SX_SYNC, 0);
	wait_reply();
}

void GrDelay(GR_TIMEOUT msecs)
{
	GrFlush();
	usleep((useconds_t)msecs * 1000);
}

void GrBell(void)
{
	simple(SX_BELL, 0);
}

void GrGetScreenInfo(GR_SCREEN_INFO *sip)
{
	struct sx_screen *s;

	memset(sip, 0, sizeof(*sip));
	sip->rows = 480;
	sip->cols = 640;
	sip->xdpcm = 27;
	sip->ydpcm = 27;
	sip->planes = 4;
	sip->bpp = 4;
	sip->ncolors = 16;
	sip->fonts = SX_NFONTS;
	sip->buttons = GR_BUTTON_L | GR_BUTTON_R | GR_BUTTON_M;
	sip->modifiers = MWKMOD_SHIFT | MWKMOD_CTRL | MWKMOD_ALT;
	sip->size = 640 * 480 / 2;
	sip->vs_width = sip->ws_width = 640;
	sip->vs_height = sip->ws_height = 480;
	simple(SX_SCREENINFO, 0);
	s = wait_reply();
	if (s) {
		sip->xpos = s->xpos;
		sip->ypos = s->ypos;
	}
}

GR_COLOR GrGetSysColor(int index)
{
	struct sx_req *r = simple(SX_GETSYSCOLOR, 0);
	uint32_t *c;

	if (!r)
		return 0;
	r->a[0] = index;
	c = wait_reply();
	return c ? *c : 0;
}

void GrSetSysColor(int index, GR_COLOR color)
{
	struct sx_req *r = simple(SX_SETSYSCOLOR, 0);

	if (r) {
		r->a[0] = index;
		r->a[1] = color;
	}
}

/* ---- windows ---- */

static GR_WINDOW_ID new_window(GR_WINDOW_ID parent, GR_COORD x, GR_COORD y,
	GR_SIZE w, GR_SIZE h, GR_SIZE border, GR_COLOR bg, GR_COLOR bc,
	GR_WM_PROPS props, const char *title, int inputonly)
{
	size_t tl = title ? strlen(title) : 0;
	struct sx_req *r;
	struct sx_newwin_x *x2;
	GR_WINDOW_ID id;

	if (sock < 0)
		return 0;
	id = nextid++;
	r = req(SX_NEWWIN, sizeof(*r) + sizeof(*x2) + tl + 1);
	r->id = id;
	r->a[0] = x;
	r->a[1] = y;
	r->a[2] = w;
	r->a[3] = h;
	r->a[4] = border;
	r->a[5] = bg;
	r->a[6] = bc;
	r->a[7] = parent;
	x2 = (struct sx_newwin_x *)(r + 1);
	x2->props = props;
	x2->inputonly = inputonly;
	x2->titlelen = tl;
	if (tl)
		memcpy(x2 + 1, title, tl);
	return id;
}

GR_WINDOW_ID GrNewWindow(GR_WINDOW_ID parent, GR_COORD x, GR_COORD y,
	GR_SIZE width, GR_SIZE height, GR_SIZE bordersize,
	GR_COLOR background, GR_COLOR bordercolor)
{
	return new_window(parent, x, y, width, height, bordersize, background,
			  bordercolor, 0, NULL, 0);
}

GR_WINDOW_ID GrNewWindowEx(GR_WM_PROPS props, const char *title,
	GR_WINDOW_ID parent, GR_COORD x, GR_COORD y, GR_SIZE width,
	GR_SIZE height, GR_COLOR background)
{
	return new_window(parent, x, y, width, height, 0, background,
			  GR_RGB(0, 0, 0), props, title, 0);
}

GR_WINDOW_ID GrNewInputWindow(GR_WINDOW_ID parent, GR_COORD x, GR_COORD y,
	GR_SIZE width, GR_SIZE height)
{
	return new_window(parent, x, y, width, height, 0, 0, 0, 0, NULL, 1);
}

void GrDestroyWindow(GR_WINDOW_ID wid) { simple(SX_DESTROY, wid); }
void GrMapWindow(GR_WINDOW_ID wid) { simple(SX_MAP, wid); }
void GrUnmapWindow(GR_WINDOW_ID wid) { simple(SX_UNMAP, wid); }
void GrRaiseWindow(GR_WINDOW_ID wid) { simple(SX_RAISE, wid); }
void GrLowerWindow(GR_WINDOW_ID wid) { simple(SX_LOWER, wid); }
void GrCloseWindow(GR_WINDOW_ID wid) { simple(SX_CLOSEWIN, wid); }
void GrKillWindow(GR_WINDOW_ID wid) { simple(SX_KILLWIN, wid); }
void GrSetFocus(GR_WINDOW_ID wid) { simple(SX_SETFOCUS, wid); }

void GrMoveWindow(GR_WINDOW_ID wid, GR_COORD x, GR_COORD y)
{
	struct sx_req *r = simple(SX_MOVE, wid);

	if (r) {
		r->a[0] = x;
		r->a[1] = y;
	}
}

void GrResizeWindow(GR_WINDOW_ID wid, GR_SIZE width, GR_SIZE height)
{
	struct sx_req *r = simple(SX_RESIZE, wid);

	if (r) {
		r->a[0] = width;
		r->a[1] = height;
	}
}

void GrReparentWindow(GR_WINDOW_ID wid, GR_WINDOW_ID pwid, GR_COORD x,
	GR_COORD y)
{
	struct sx_req *r = simple(SX_REPARENT, wid);

	if (r) {
		r->a[0] = pwid;
		r->a[1] = x;
		r->a[2] = y;
	}
}

void GrGetWindowInfo(GR_WINDOW_ID wid, GR_WINDOW_INFO *infoptr)
{
	void *p;

	memset(infoptr, 0, sizeof(*infoptr));
	simple(SX_WININFO, wid);
	p = wait_reply();
	if (p && replylen >= sizeof(*infoptr))
		memcpy(infoptr, p, sizeof(*infoptr));
}

void GrSetWMProperties(GR_WINDOW_ID wid, GR_WM_PROPERTIES *props)
{
	size_t tl = (props->flags & GR_WM_FLAGS_TITLE) && props->title ?
		strlen(props->title) : 0;
	struct sx_req *r;
	struct sx_props *p;

	r = req(SX_SETPROPS, sizeof(*r) + sizeof(*p) + tl + 1);
	if (!r)
		return;
	r->id = wid;
	p = (struct sx_props *)(r + 1);
	p->flags = props->flags;
	p->props = props->props;
	p->background = props->background;
	p->bordersize = props->bordersize;
	p->bordercolor = props->bordercolor;
	p->titlelen = tl;
	if (tl)
		memcpy(p + 1, props->title, tl);
}

void GrGetWMProperties(GR_WINDOW_ID wid, GR_WM_PROPERTIES *props)
{
	struct sx_props *p;

	memset(props, 0, sizeof(*props));
	simple(SX_GETPROPS, wid);
	p = wait_reply();
	if (!p || replylen < sizeof(*p))
		return;
	props->flags = p->flags;
	props->props = p->props;
	props->background = p->background;
	props->bordersize = p->bordersize;
	props->bordercolor = p->bordercolor;
	props->title = malloc(p->titlelen + 1);
	if (props->title) {
		memcpy(props->title, p + 1, p->titlelen);
		props->title[p->titlelen] = 0;
	}
}

void GrSetWindowTitle(GR_WINDOW_ID wid, const char *title)
{
	GR_WM_PROPERTIES p;

	memset(&p, 0, sizeof(p));
	p.flags = GR_WM_FLAGS_TITLE;
	p.title = (char *)title;
	GrSetWMProperties(wid, &p);
}

void GrSetWindowBackgroundColor(GR_WINDOW_ID wid, GR_COLOR color)
{
	struct sx_req *r = simple(SX_SETBG, wid);

	if (r)
		r->a[0] = color;
}

void GrSetBorderColor(GR_WINDOW_ID wid, GR_COLOR color)
{
	struct sx_req *r = simple(SX_SETBORDERCOLOR, wid);

	if (r)
		r->a[0] = color;
}

void GrClearArea(GR_WINDOW_ID wid, GR_COORD x, GR_COORD y, GR_SIZE width,
	GR_SIZE height, GR_BOOL exposeflag)
{
	struct sx_req *r = simple(SX_CLEAR, wid);

	if (r) {
		r->a[0] = x;
		r->a[1] = y;
		r->a[2] = width;
		r->a[3] = height;
		r->a[4] = exposeflag;
	}
}

GR_WINDOW_ID GrGetFocus(void)
{
	uint32_t *p;

	simple(SX_GETFOCUS, 0);
	p = wait_reply();
	return p ? *p : 0;
}

void GrSelectEvents(GR_WINDOW_ID wid, GR_EVENT_MASK eventmask)
{
	struct sx_req *r = simple(SX_SELECT, wid);

	if (r)
		r->a[0] = eventmask;
}

GR_BOOL GrGrabKey(GR_WINDOW_ID wid, GR_KEY key, int type)
{
	struct sx_req *r = simple(SX_GRABKEY, wid);
	int32_t *p;

	if (!r)
		return GR_FALSE;
	r->a[0] = key;
	r->a[1] = type;
	p = wait_reply();
	return p && *p;
}

void GrUngrabKey(GR_WINDOW_ID wid, GR_KEY key)
{
	struct sx_req *r = simple(SX_UNGRABKEY, wid);

	if (r)
		r->a[0] = key;
}

/* ---- events ---- */

static GR_KEYMOD last_mods;	/* of the last key or click */
static GR_BUTTON last_down;	/* the button of that click */

static int pop_event(GR_EVENT *ep)
{
	if (!evcount)
		return 0;
	*ep = evq[evhead];
	evhead = (evhead + 1) % evcap;
	evcount--;
	if (ep->type == GR_EVENT_TYPE_KEY_DOWN)
		last_mods = ep->keystroke.modifiers;
	if (ep->type == GR_EVENT_TYPE_BUTTON_DOWN) {
		last_mods = ep->button.modifiers;
		last_down = ep->button.changebuttons;
	}
	return 1;
}

/* were Shift, Ctrl or Alt down (MWKMOD_...) at the key or click that the
 * program got last: for a part of it that only gets the key itself */
GR_KEYMOD SxKeyMods(void)
{
	return last_mods;
}

/*
 * A drag that began with a click in wid, which has to select
 * BUTTON_DOWN and BUTTON_UP. Waits until the mouse has moved, puts where
 * it is into x and y and returns 1, or returns 0 once the button is up.
 * The program doesn't get that release: a drag that ends over its OK
 * button didn't press it. Everything else that happens meanwhile stays
 * in the queue for GrGetNextEvent. So a text box can select text with
 * the mouse without help from the program it is in.
 */
int SxTrackMouse(GR_WINDOW_ID wid, GR_COORD *x, GR_COORD *y)
{
	static GR_WINDOW_ID on;
	static GR_EVENT_MASK mask;
	static int up, loose;
	int i, k, got = 0;

	if (sock < 0)
		return 0;
	if (on != wid) {
		GR_WINDOW_INFO wi;

		if (last_down & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN))
			return 0;	/* the wheel is never let go */
		GrGetWindowInfo(wid, &wi);
		mask = wi.eventmask;
		if (!(mask & GR_EVENT_MASK_BUTTON_UP))
			return 0;	/* it would wait for ever */
		on = wid;
		up = loose = 0;
		GrSelectEvents(wid, mask | GR_EVENT_MASK_MOUSE_MOTION);
	}
	for (;;) {
		for (i = k = 0; i < evcount; i++) {
			GR_EVENT *ev = &evq[(evhead + i) % evcap];

			if (!up && ev->type == GR_EVENT_TYPE_MOUSE_MOTION &&
			    ev->mouse.wid == wid) {
				/* a move and the release at once: that comes
				 * next. If it doesn't, it got lost (the screen
				 * was at another console) */
				if (!ev->mouse.buttons && ++loose > 1)
					up = 1;
				*x = ev->mouse.x;
				*y = ev->mouse.y;
				got = 1;
				continue;	/* out of the queue */
			}
			if (!up && ev->type == GR_EVENT_TYPE_BUTTON_UP) {
				up = 1;
				continue;
			}
			evq[(evhead + k++) % evcap] = *ev;
		}
		evcount = k;
		if (got)
			return 1;
		if (up) {
			on = 0;
			GrSelectEvents(wid, mask);
			return 0;
		}
		simple(SX_IDLE, events_read);	/* show what was drawn */
		GrFlush();
		sent_since_idle = 0;
		read_some(1);
	}
}

/*
 * Other files the program waits on with GrRegisterInput (a terminal's
 * pty): GrGetNextEvent returns GR_EVENT_TYPE_FDINPUT when one can be read.
 * Server events go first, so a busy pty can't starve the keyboard.
 */
#define MAXFDS	16
static int infds[MAXFDS], ninfds;

void GrRegisterInput(int fd)
{
	if (ninfds < MAXFDS && fd >= 0)
		infds[ninfds++] = fd;
}

void GrUnregisterInput(int fd)
{
	int i;

	for (i = 0; i < ninfds; i++)
		if (infds[i] == fd) {
			infds[i] = infds[--ninfds];
			return;
		}
}

void GrGetNextEventTimeout(GR_EVENT *ep, GR_TIMEOUT timeout)
{
	struct timeval end, now;

	memset(ep, 0, sizeof(*ep));
	if (sock < 0) {
		ep->type = GR_EVENT_TYPE_NONE;
		return;
	}
	GrFlush();
	if (pop_event(ep))
		return;
	if (timeout == GR_TIMEOUT_POLL) {
		read_some(0);
		if (!pop_event(ep))
			ep->type = GR_EVENT_TYPE_NONE;
		return;
	}
	gettimeofday(&end, NULL);
	end.tv_sec += timeout / 1000;
	end.tv_usec += (timeout % 1000) * 1000L;
	if (end.tv_usec >= 1000000) {
		end.tv_sec++;
		end.tv_usec -= 1000000;
	}
	for (;;) {
		struct pollfd pf[1 + MAXFDS];
		int ms = -1, k, i;

		if (timeout != GR_TIMEOUT_BLOCK) {
			gettimeofday(&now, NULL);
			ms = (end.tv_sec - now.tv_sec) * 1000 +
				(end.tv_usec - now.tv_usec) / 1000;
			if (ms <= 0) {
				ep->type = GR_EVENT_TYPE_TIMEOUT;
				return;
			}
		}
		pf[0].fd = sock;
		pf[0].events = POLLIN;
		pf[0].revents = 0;
		for (i = 0; i < ninfds; i++) {
			pf[1 + i].fd = infds[i];
			pf[1 + i].events = POLLIN;
			pf[1 + i].revents = 0;
		}
		/*
		 * About to wait after drawing: tell the server, which can
		 * then paint at once instead of waiting to see whether more
		 * drawing comes. Not when something is ready to read already
		 * (a terminal with more output), since more drawing follows.
		 */
		k = 0;
		if (sent_since_idle && ms != 0) {
			k = poll(pf, 1 + ninfds, 0);
			if (k == 0) {
				simple(SX_IDLE, events_read);
				GrFlush();
				sent_since_idle = 0;
			}
		}
		if (k == 0)
			k = poll(pf, 1 + ninfds, ms);
		if (k < 0 && errno == EINTR) {
			/* a signal: let the program look at it */
			ep->type = GR_EVENT_TYPE_NONE;
			return;
		}
		if (k > 0 && pf[0].revents)
			read_some(0);
		if (pop_event(ep))
			return;
		for (i = 0; k > 0 && i < ninfds; i++)
			if (pf[1 + i].revents) {
				/* POLLHUP too: the read then tells the program */
				ep->type = GR_EVENT_TYPE_FDINPUT;
				ep->fdinput.fd = infds[i];
				return;
			}
	}
}

void GrGetNextEvent(GR_EVENT *ep)
{
	GrGetNextEventTimeout(ep, GR_TIMEOUT_BLOCK);
}

void GrCheckNextEvent(GR_EVENT *ep)
{
	GrGetNextEventTimeout(ep, GR_TIMEOUT_POLL);
}

int GrQueueLength(void)
{
	if (sock >= 0)
		read_some(0);
	return evcount;
}

void GrPrepareSelect(int *maxfd, void *rfdset)
{
	GrFlush();
	if (sock < 0)
		return;
	FD_SET(sock, (fd_set *)rfdset);
	if (sock > *maxfd)
		*maxfd = sock;
}

void GrServiceSelect(void *rfdset, GR_FNCALLBACKEVENT fncb)
{
	GR_EVENT ev;

	if (sock >= 0 && FD_ISSET(sock, (fd_set *)rfdset))
		read_some(0);
	while (pop_event(&ev))
		fncb(&ev);
}

void GrError(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

/*
 * The pointer is always the arrow: a program's own cursor is accepted
 * and not shown.
 */
GR_CURSOR_ID GrNewCursor(GR_SIZE width, GR_SIZE height, GR_COORD hotx,
			 GR_COORD hoty, GR_COLOR fg, GR_COLOR bg,
			 GR_BITMAP *fgbitmap, GR_BITMAP *bgbitmap)
{
	return 1;
}

void GrSetWindowCursor(GR_WINDOW_ID wid, GR_CURSOR_ID cid)
{
}

void GrDestroyCursor(GR_CURSOR_ID cid)
{
}

/* ---- GCs ---- */

static struct gc *getgc(GR_GC_ID id)
{
	static struct gc none = { 1, 0, 0, 0, 15, 0, 0, 0 };

	if (id >= 1 && (int)id <= ngcs && gcs[id - 1].used)
		return &gcs[id - 1];
	return &none;
}

GR_GC_ID GrNewGC(void)
{
	int i;

	for (i = 0; i < ngcs; i++)
		if (!gcs[i].used)
			break;
	if (i == ngcs) {
		struct gc *n = realloc(gcs, (ngcs + 16) * sizeof(*n));
		if (!n)
			return 0;
		memset(n + ngcs, 0, 16 * sizeof(*n));
		gcs = n;
		ngcs += 16;
	}
	memset(&gcs[i], 0, sizeof(gcs[i]));
	gcs[i].used = 1;
	gcs[i].fgc = GR_RGB(255, 255, 255);
	gcs[i].fg = 15;
	gcs[i].bgc = GR_RGB(0, 0, 0);
	gcs[i].bg = 0;
	gcs[i].usebg = 1;
	return i + 1;
}

GR_GC_ID GrCopyGC(GR_GC_ID gc)
{
	struct gc old = *getgc(gc);
	GR_GC_ID n = GrNewGC();

	if (n)
		gcs[n - 1] = old;
	return n;
}

void GrDestroyGC(GR_GC_ID gc)
{
	if (gc >= 1 && (int)gc <= ngcs)
		gcs[gc - 1].used = 0;
}

void GrGetGCInfo(GR_GC_ID gc, GR_GC_INFO *gcip)
{
	struct gc *g = getgc(gc);

	memset(gcip, 0, sizeof(*gcip));
	gcip->gcid = gc;
	gcip->mode = g->mode;
	gcip->font = g->font + 1;
	gcip->foreground = g->fgc;
	gcip->background = g->bgc;
	gcip->usebackground = g->usebg;
}

/*
 * sx_pixel's search of the palette for each colour change was a good
 * part of the desktop's time drawing a menu (callgrind): programs set
 * the same few colours over and over, so remember the last ones.
 */
static int pixel_of(GR_COLOR c)
{
	static GR_COLOR cc[4];
	static int cp[4], next, used;
	int i;

	for (i = 0; i < used; i++)
		if (cc[i] == c)
			return cp[i];
	i = next;
	next = (next + 1) & 3;
	if (used < 4)
		used++;
	cc[i] = c;
	cp[i] = sx_pixel(c);
	return cp[i];
}

void GrSetGCForeground(GR_GC_ID gc, GR_COLOR c)
{
	struct gc *g = getgc(gc);

	g->fgc = c;
	g->fg = pixel_of(c);
}

void GrSetGCBackground(GR_GC_ID gc, GR_COLOR c)
{
	struct gc *g = getgc(gc);

	g->bgc = c;
	g->bg = pixel_of(c);
}

void GrSetGCUseBackground(GR_GC_ID gc, GR_BOOL flag) { getgc(gc)->usebg = flag; }
void GrSetGCMode(GR_GC_ID gc, int mode) { getgc(gc)->mode = mode & GR_MODE_DRAWMASK; }

/*
 * ---- fonts: 1 = System (sans), 2 = SystemFixed, 3 = SystemBold (14x16),
 * 4 = Fixed8x16 (the PC's text font); the id is sx_fonts[] + 1 ----
 */

GR_FONT_ID GrCreateFontEx(const char *name, GR_COORD height, GR_COORD width,
	void *plogfont)
{
	(void)height;
	(void)width;
	(void)plogfont;
	if (!name)
		return 1;
	if (strstr(name, "8x16"))
		return 4;
	if (strstr(name, "Bold") || strstr(name, "14x16"))
		return 3;
	if (strstr(name, "Fixed") || strstr(name, "fixed") ||
	    strstr(name, "6x13") || strstr(name, "mono"))
		return 2;
	return 1;
}

void GrDestroyFont(GR_FONT_ID fontid) { (void)fontid; }

void GrSetGCFont(GR_GC_ID gc, GR_FONT_ID font)
{
	getgc(gc)->font = font >= 1 && font <= SX_NFONTS ? font - 1 : 0;
}

void GrGetFontInfo(GR_FONT_ID font, GR_FONT_INFO *fip)
{
	const struct sxfont *f = sx_font((int)font - 1);
	int i;

	memset(fip, 0, sizeof(*fip));
	fip->maxwidth = f->maxwidth;
	fip->height = f->height;
	fip->baseline = f->ascent;
	fip->descent = f->height - f->ascent;
	fip->maxascent = f->ascent;
	fip->maxdescent = f->height - f->ascent;
	fip->linespacing = f->height;
	fip->firstchar = f->firstchar;
	fip->lastchar = f->firstchar + f->size - 1;
	fip->fixed = f->width == NULL;
	for (i = 0; i < 256; i++)
		fip->widths[i] = sx_charwidth(f, i);
}

/* the string as Latin-1 bytes: UTF-8 is decoded, other code points
 * become '?' */
static int get_text(const void *str, int count, GR_TEXTFLAGS flags,
	char *out, int outsize)
{
	const unsigned char *s = str;
	int n = 0, i;

	if (count < 0)
		count = strlen(str);
	for (i = 0; i < count && n < outsize; i++) {
		unsigned c = s[i];
		if ((flags & GR_TFPACKMASK) == GR_TFUTF8 && c >= 0x80) {
			if ((c & 0xE0) == 0xC0 && i + 1 < count) {
				c = ((c & 0x1F) << 6) | (s[++i] & 0x3F);
			} else {
				while (i + 1 < count && (s[i + 1] & 0xC0) == 0x80)
					i++;
				c = '?';
			}
			if (c > 255)
				c = '?';
		}
		out[n++] = c;
	}
	return n;
}

static int text_width(const struct sxfont *f, const char *s, int n)
{
	int w = 0, i;

	for (i = 0; i < n; i++)
		w += sx_charwidth(f, (unsigned char)s[i]);
	return w;
}

void GrGetGCTextSize(GR_GC_ID gc, const void *str, int count,
	GR_TEXTFLAGS flags, GR_SIZE *retwidth, GR_SIZE *retheight,
	GR_SIZE *retbase)
{
	const struct sxfont *f = sx_font(getgc(gc)->font);
	char buf[1024];
	int n = get_text(str, count, flags, buf, sizeof(buf));

	*retwidth = text_width(f, buf, n);
	*retheight = f->height;
	*retbase = f->ascent;
}

/* ---- drawing ---- */

static struct sx_draw *draw(int type, GR_DRAW_ID id, GR_GC_ID gc, size_t extra)
{
	struct gc *g = getgc(gc);
	struct sx_draw *d = req(type, sizeof(*d) + extra);

	if (!d)
		return NULL;
	d->id = id;
	d->fg = g->fg;
	d->bg = g->bg;
	d->usebg = g->usebg;
	d->mode = g->mode;
	d->font = g->font;
	return d;
}

void GrPoints(GR_DRAW_ID id, GR_GC_ID gc, GR_COUNT count, GR_POINT *pts)
{
	struct sx_draw *d;

	if (count <= 0)
		return;
	d = draw(SX_POINTS, id, gc, count * sizeof(int32_t) * 2);
	if (d) {
		int32_t *p = (int32_t *)(d + 1);
		int i;
		d->a[0] = count;
		for (i = 0; i < count; i++) {
			p[2 * i] = pts[i].x;
			p[2 * i + 1] = pts[i].y;
		}
	}
}

void GrPoint(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y)
{
	GR_POINT p = { x, y };

	GrPoints(id, gc, 1, &p);
}

static void four(int type, GR_DRAW_ID id, GR_GC_ID gc, int a, int b, int c,
	int e)
{
	struct sx_draw *d = draw(type, id, gc, 0);

	if (d) {
		d->a[0] = a;
		d->a[1] = b;
		d->a[2] = c;
		d->a[3] = e;
	}
}

void GrLine(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x1, GR_COORD y1,
	GR_COORD x2, GR_COORD y2)
{
	four(SX_LINE, id, gc, x1, y1, x2, y2);
}

void GrRect(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y, GR_SIZE w,
	GR_SIZE h)
{
	four(SX_RECT, id, gc, x, y, w, h);
}

void GrFillRect(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
	GR_SIZE w, GR_SIZE h)
{
	four(SX_FILLRECT, id, gc, x, y, w, h);
}

static void ellipse(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
	GR_SIZE rx, GR_SIZE ry, int fill)
{
	struct sx_draw *d = draw(SX_ELLIPSE, id, gc, 0);

	if (d) {
		d->a[0] = x;
		d->a[1] = y;
		d->a[2] = rx;
		d->a[3] = ry;
		d->a[4] = fill;
	}
}

void GrEllipse(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
	GR_SIZE rx, GR_SIZE ry)
{
	ellipse(id, gc, x, y, rx, ry, 0);
}

void GrFillEllipse(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
	GR_SIZE rx, GR_SIZE ry)
{
	ellipse(id, gc, x, y, rx, ry, 1);
}

static void poly(GR_DRAW_ID id, GR_GC_ID gc, GR_COUNT count, GR_POINT *pts,
	int fill)
{
	struct sx_draw *d;

	if (count <= 0)
		return;
	d = draw(SX_POLY, id, gc, count * sizeof(int32_t) * 2);
	if (d) {
		int32_t *p = (int32_t *)(d + 1);
		int i;
		d->a[0] = count;
		d->a[1] = fill;
		for (i = 0; i < count; i++) {
			p[2 * i] = pts[i].x;
			p[2 * i + 1] = pts[i].y;
		}
	}
}

void GrPoly(GR_DRAW_ID id, GR_GC_ID gc, GR_COUNT count, GR_POINT *pts)
{
	poly(id, gc, count, pts, 0);
}

void GrFillPoly(GR_DRAW_ID id, GR_GC_ID gc, GR_COUNT count, GR_POINT *pts)
{
	poly(id, gc, count, pts, 1);
}

void GrText(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
	const void *str, GR_COUNT count, GR_TEXTFLAGS flags)
{
	const struct sxfont *f = sx_font(getgc(gc)->font);
	char buf[1024];
	int n = get_text(str, count, flags, buf, sizeof(buf));
	struct sx_draw *d;

	if (n <= 0)
		return;
	/* the server wants the top of the text; Nano-X's default is the
	 * baseline */
	if (flags & GR_TFTOP)
		;
	else if (flags & GR_TFBOTTOM)
		y -= f->height;
	else
		y -= f->ascent;
	d = draw(SX_TEXT, id, gc, n);
	if (d) {
		d->a[0] = x;
		d->a[1] = y;
		d->a[2] = n;
		d->a[3] = (flags & GR_TFBOLD) != 0;
		memcpy(d + 1, buf, n);
	}
}

void GrBitmap(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
	GR_SIZE width, GR_SIZE height, GR_BITMAP *imagebits)
{
	size_t n;
	struct sx_draw *d;

	if (width <= 0 || height <= 0)
		return;
	n = (size_t)GR_BITMAP_SIZE(width, height) * sizeof(GR_BITMAP);
	d = draw(SX_BITMAP, id, gc, n);
	if (d) {
		d->a[0] = x;
		d->a[1] = y;
		d->a[2] = width;
		d->a[3] = height;
		memcpy(d + 1, imagebits, n);
	}
}

/*
 * A picture in the 16 colours: MWPF_PALETTE only, one byte a pixel, the
 * colour numbers of sx_palette in common.h. Sent in bands of rows, so a
 * big picture doesn't hold up the server's other programs.
 */
void GrArea(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
	GR_SIZE width, GR_SIZE height, void *pixels, int pixtype)
{
	const unsigned char *pix = pixels;
	int band, r;

	if (width <= 0 || height <= 0 || pixtype != MWPF_PALETTE)
		return;
	band = 16384 / width;
	if (band < 1)
		band = 1;
	for (r = 0; r < height; r += band) {
		int n = height - r < band ? height - r : band;
		struct sx_draw *d = draw(SX_AREA, id, gc, (size_t)width * n);
		if (!d)
			return;
		d->a[0] = x;
		d->a[1] = y + r;
		d->a[2] = width;
		d->a[3] = n;
		memcpy(d + 1, pix + (size_t)r * width, (size_t)width * n);
	}
}

void GrCopyArea(GR_DRAW_ID id, GR_GC_ID gc, GR_COORD x, GR_COORD y,
	GR_SIZE width, GR_SIZE height, GR_DRAW_ID srcid, GR_COORD srcx,
	GR_COORD srcy, int op)
{
	struct sx_draw *d = draw(SX_COPYAREA, id, gc, 0);

	(void)op;
	if (d) {
		d->a[0] = x;
		d->a[1] = y;
		d->a[2] = width;
		d->a[3] = height;
		d->a[4] = srcid;
		d->a[5] = srcx;
		d->a[6] = srcy;
	}
}

/* ---- testing ---- */

void GrInjectPointerEvent(GR_COORD x, GR_COORD y, int button, int visible)
{
	struct sx_req *r = simple(SX_INJECTPTR, 0);

	if (r) {
		r->a[0] = x;
		r->a[1] = y;
		r->a[2] = button;
		r->a[3] = visible;
	}
}

void GrInjectKeyboardEvent(GR_WINDOW_ID wid, GR_KEY keyvalue,
	GR_KEYMOD modifiers, GR_SCANCODE scancode, GR_BOOL pressed)
{
	struct sx_req *r = simple(SX_INJECTKEY, wid);

	if (r) {
		r->a[0] = keyvalue;
		r->a[1] = modifiers;
		r->a[2] = scancode;
		r->a[3] = pressed;
	}
}

/* paint what is waiting now, then answer: for timing a paint (bench) */
void SxPaintSync(void)
{
	struct sx_req *r = simple(SX_SYNC, 0);

	if (r)
		r->a[0] = 1;
	wait_reply();
}

/* the server's time painting and handling requests since the last call,
 * in microseconds (sxwtest bench) */
void SxServerStats(long *paint, long *reqs)
{
	struct sx_req *r = simple(SX_SYNC, 0);
	int32_t *st;

	if (r)
		r->a[0] = 3;
	st = wait_reply();
	*paint = st ? st[0] : 0;
	*reqs = st ? st[1] : 0;
}

/*
 * For a program that draws again and again without waiting for events in
 * between (the Terminal, while a program writes to it). SxFrame() says
 * that what it has drawn so far is complete: the server paints it, and
 * SxFrameWait() returns when it has. In between the program can do
 * something else, but not draw, or the screen gets half of the next
 * frame. Without them the server only knows that more keeps coming, and
 * paints when its longest wait is over (PAINT_MAX_MS).
 */
void SxFrame(void)
{
	if (sock < 0 || !sent_since_idle)
		return;		/* the server knows already */
	SxFrameWait();
	simple(SX_FRAME, events_read);
	GrFlush();
	sent_since_idle = 0;
	frame_out = 1;
}

void SxFrameWait(void)
{
	while (sock >= 0 && frame_out)
		read_some(1);
}

/*
 * A number that changes when any window does: opened, closed, shown,
 * hidden, moved, raised, renamed, focused. The taskbar asks for it
 * instead of asking about every window again.
 */
long SxWindowSerial(void)
{
	int32_t *p;

	simple(SX_SERIAL, 0);
	p = wait_reply();
	return p ? *p : -1;
}

/* equal planes written in one pass (1) or each by itself (0), to compare */
void SxMerge(int on)
{
	struct sx_req *r = simple(SX_SYNC, 0);

	if (r) {
		r->a[0] = 2;
		r->a[1] = on;
	}
	wait_reply();
}

void SxScreenShot(const char *path)
{
	size_t n = strlen(path);
	struct sx_req *r = req(SX_SCREENSHOT, sizeof(*r) + n + 1);

	if (!r)
		return;
	r->a[0] = n;
	memcpy(r + 1, path, n);
	wait_reply();
}

/* a title-bar drag moves the whole window (1) or an outline (0) */
void SxFullDrag(int on)
{
	struct sx_req *r = simple(SX_FULLDRAG, 0);

	if (r)
		r->a[0] = on;
}

/* title bars in the large bold font (1) or the normal one (0) */
void SxTitleFont(int large)
{
	struct sx_req *r = simple(SX_TITLEFONT, 0);

	if (r)
		r->a[0] = large;
}

/* ---- dialogs, icons, the tray ---- */

/* Questions only a server that knows them answers: see SX_VERSION. */
static uint32_t ask_id(int type, GR_WINDOW_ID wid, int a0)
{
	struct sx_req *r;
	uint32_t *rep;

	if (version < 1 || !(r = simple(type, wid)))
		return 0;
	r->a[0] = a0;
	rep = wait_reply();
	return rep && replylen >= sizeof(*rep) ? *rep : 0;
}

void SxSetOwner(GR_WINDOW_ID wid, GR_WINDOW_ID owner, int modal)
{
	struct sx_req *r = simple(SX_OWNER, wid);

	if (r) {
		r->a[0] = owner;
		r->a[1] = modal;
	}
}

GR_WINDOW_ID SxGetOwner(GR_WINDOW_ID wid)
{
	return ask_id(SX_GETOWNER, wid, 0);
}

void SxSetMinSize(GR_WINDOW_ID wid, GR_SIZE width, GR_SIZE height)
{
	struct sx_req *r = simple(SX_MINSIZE, wid);

	if (r) {
		r->a[0] = width;
		r->a[1] = height;
	}
}

/* 0: this server can't */
int SxFullScreen(GR_WINDOW_ID wid, int on)
{
	struct sx_req *r;

	if (version < 2 || !(r = simple(SX_FULL, wid)))
		return 0;
	r->a[0] = on;
	return 1;
}

void SxSetIcon(GR_WINDOW_ID wid, const char *art)
{
	struct sx_req *r = req(SX_SETICON, sizeof(*r) + SX_ICONSIZE);

	if (r) {
		r->id = wid;
		memcpy(r + 1, art, SX_ICONSIZE);
	}
}

/* the icon goes into art (16 x 16 letters); 0: the window has none */
int SxGetIcon(GR_WINDOW_ID wid, char *art)
{
	void *rep;

	if (version < 1 || !simple(SX_GETICON, wid))
		return 0;
	rep = wait_reply();
	if (!rep || replylen < SX_ICONSIZE)
		return 0;
	memcpy(art, rep, SX_ICONSIZE);
	return 1;
}

GR_WINDOW_ID SxTray(void)
{
	return ask_id(SX_TRAY, 0, 0);
}

void SxSetTray(GR_WINDOW_ID wid)
{
	ask_id(SX_TRAY, wid, 1);
}
