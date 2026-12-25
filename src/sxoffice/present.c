/*
 * present.c - the show: the slides on the whole screen, one after the other.
 *
 * A slide is put together in memory, and the next one while the user talks:
 * so it is there at once when they go on, which on this processor would take
 * a second or more otherwise. The screen gets only what differs.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "slide.h"

static struct ui *wnd, *screen;
static struct surf *pic, *ahead;	/* what is shown, what may come next */
static int at, cur_is = -2, ahead_is = -2;	/* slides; -1: the end */
static int blank;			/* 0, or that colour + 1 */
static int typed;			/* a number */
static int ex, ey;			/* where the slide begins on the screen */
#define END	(-1)

/* the next one that isn't hidden, d 1 or -1 */
static int beside(int i, int d)
{
	if (i == END) {
		if (d > 0)
			return END;
		i = deck.n;
	}
	for (i += d; i >= 0 && i < deck.n; i += d)
		if (!deck.s[i]->hidden)
			return i;
	return d > 0 ? END : -2;		/* -2: there is none */
}

static int first_slide(void)
{
	int i;

	for (i = 0; i < deck.n - 1 && deck.s[i]->hidden; i++)
		;
	return i;
}

static void sizes(void)
{
	int sw = ui_width_of(screen), sh = ui_height_of(screen), w, h;

	w = sw;
	h = (int)((long long)w * deck.h / deck.w);
	if (h > sh) {
		h = sh;
		w = (int)((long long)h * deck.w / deck.h);
	}
	if (w < 16) w = 16;
	if (h < 16) h = 16;
	if (pic && pic->w == w && pic->h == h)
		return;
	surf_free(pic);
	surf_free(ahead);
	pic = surf_new(w, h);
	ahead = surf_new(w, h);
	cur_is = ahead_is = -2;
	ex = (sw - w) / 2;
	ey = (sh - h) / 2;
}

static void compose(struct surf *s, int i)
{
	if (i == END) {
		memset(s->p, 0, (size_t)s->w * s->h);
		return;
	}
	surf_use(s);
	scene_open = surf_sel = NULL;
	scene_slide(i, &surf_brush);
	pix_trim();
}

static void prepare(struct ui *w)
{
	int i = beside(at, 1);

	(void)w;
	if (!wnd || !pic || i == ahead_is || i == cur_is)
		return;
	compose(ahead, i);
	ahead_is = i;
}

/* what differs from what was there: bands of 16 rows, whole bytes across */
static void send(const uchar *old, const uchar *new, int w, int h)
{
	static uchar out[16 * 1024];
	int y, r, n;

	for (y = 0; y < h; y += n) {
		int a = w, b = 0;

		n = h - y < 16 ? h - y : 16;
		for (r = y; r < y + n; r++) {
			const uchar *p = new + (long)r * w, *q = old + (long)r * w;
			int l = 0, e = w;

			while (l + 4 <= w && *(const u32any *)(p + l) == *(const u32any *)(q + l))
				l += 4;
			while (l < w && p[l] == q[l])
				l++;
			if (l == w)
				continue;
			while (p[e - 1] == q[e - 1])
				e--;
			if (l < a) a = l;
			if (e > b) b = e;
		}
		if (a >= b)
			continue;
		a = (a + ex) / 8 * 8 - ex;
		if (a < 0)
			a = 0;
		for (r = 0; r < n; r++)
			memcpy(out + r * (b - a), new + (long)(y + r) * w + a, b - a);
		ui_pixels(screen, ex + a, ey + y, b - a, n, out);
	}
}

static void over(void)
{
	static const char s[] = "The end. A click or Esc closes the show.";

	ui_print(screen, UI_WHITE, (ui_width_of(screen) - ui_text_width(screen, s)) / 2,
		 ui_height_of(screen) / 2 - 8, s);
}

static void draw(struct ui *c, int x, int y, int w, int h)
{
	int r, n, x1 = x + w, y1 = y + h;
	static uchar out[16 * 1024];

	if (!wnd)
		return;
	sizes();
	if (blank) {
		ui_fill(c, blank - 1, x, y, w, h);
		return;
	}
	if (cur_is != at) {
		compose(pic, at);
		cur_is = at;
		ui_after(100, prepare, screen);
	}
	if (y < ey) ui_fill(c, UI_BLACK, x, y, w, ey - y);
	if (y1 > ey + pic->h) ui_fill(c, UI_BLACK, x, ey + pic->h, w, y1 - ey - pic->h);
	if (x < ex) ui_fill(c, UI_BLACK, x, y, ex - x, h);
	if (x1 > ex + pic->w) ui_fill(c, UI_BLACK, ex + pic->w, y, x1 - ex - pic->w, h);
	if (x < ex) x = ex;
	if (y < ey) y = ey;
	if (x1 > ex + pic->w) x1 = ex + pic->w;
	if (y1 > ey + pic->h) y1 = ey + pic->h;
	w = x1 - x;
	if (w <= 0)
		return;
	for (; y < y1; y += n) {
		n = y1 - y < 16 ? y1 - y : 16;
		for (r = 0; r < n; r++)
			memcpy(out + r * w, pic->p + (long)(y + r - ey) * pic->w + x - ex, w);
		ui_pixels(c, x, y, w, n, out);
	}
	if (at == END)
		over();
}

static void go(int i)
{
	struct surf *t;
	int was = blank;

	if (i < -1 || i >= deck.n)
		return;
	typed = 0;
	blank = 0;
	at = i;
	if (!pic || was || cur_is == i) {
		if (was || cur_is != i)
			ui_redraw(screen);
		return;
	}
	if (ahead_is != i)
		compose(ahead, i);
	send(pic->p, ahead->p, pic->w, pic->h);
	t = pic;
	pic = ahead;
	ahead = t;
	ahead_is = cur_is;			/* that is the one before, for going back */
	cur_is = i;
	if (i == END)
		over();
	else if (ahead_is == END)
		ui_redraw(screen);		/* those words lie over it */
	ui_after(100, prepare, screen);
}

static void stop(void)
{
	int last = at == END ? beside(END, -1) : at;
	struct ui *w = wnd;

	if (!w)
		return;
	wnd = NULL;
	ui_stop(prepare, screen);
	surf_free(pic);
	surf_free(ahead);
	pic = ahead = NULL;
	ui_close(w);
	if (last >= 0 && last < deck.n && last != sl)
		go_slide(last);
	slide_refresh();
	ui_focus(view);
}

static int closing(struct ui *w)
{
	(void)w;
	stop();
	return 0;				/* it is gone already */
}

/* the link at this place of the screen, or 0 */
static int link_at(int px0, int py0)
{
	struct slide *s;
	int k;

	if (at == END || blank || !pic)
		return 0;
	s = deck.s[at];
	surf_use(pic);
	for (k = s->n - 1; k >= 0; k--) {
		struct shape *q = s->s[k];
		int x = (int)((long long)(px0 - ex) * deck.w / pic->w);
		int y = (int)((long long)(py0 - ey) * deck.h / pic->h), ox, oy, i, l, n;

		turn_point(-q->turn, q->x + q->w / 2, q->y + q->h / 2, &x, &y);
		if (x < q->x - 60 || y < q->y - 60 || x > q->x + q->w + 60 || y > q->y + q->h + 60)
			continue;
		if (q->kind == SH_BOX && q->t.n) {
			text_place(q, at + 1, &ox, &oy);
			lay_scale = q->scale;
			for (i = 0; i < q->t.n; i++)
				for (l = 0; l < q->t.p[i]->nl; l++) {
					const struct line *z = &q->t.p[i]->l[l];

					if (y * TWIP < oy + z->y || y * TWIP >= oy + z->y + z->h)
						continue;
					place_line(&q->t, i, l, ox, 0, 0, POS(0, 0), POS(0, 0));
					for (n = 0; n < ln.n; n++)
						if (px(x * TWIP) >= ln.place[n] &&
						    px(x * TWIP) < ln.place[n + 1] &&
						    looks[look_at(q->t.p[i], ln.from + n)].link) {
							lay_scale = 100;
							return looks[look_at(q->t.p[i], ln.from + n)].link;
						}
				}
			lay_scale = 100;
		}
		if (q->link)
			return q->link;
	}
	return 0;
}

static void follow(int link)
{
	const char *u = links[link];
	int i = link_slide(u);

	if (i >= 0)
		go(i);
	else if (!strcmp(u, "#next"))
		go(beside(at, 1));
	else if (!strcmp(u, "#previous"))
		go(beside(at, -1));
	else if (!strcmp(u, "#first"))
		go(first_slide());
	else if (!strcmp(u, "#last"))
		go(beside(END, -1));
	else if (!strcmp(u, "#end"))
		stop();
	else if (*u != '#')
		go(beside(at, 1));		/* there is nothing here that opens it */
}

static void forward(void)
{
	if (blank)
		go(at);
	else if (at == END)
		stop();
	else
		go(beside(at, 1));
}

static void mouse(struct ui *w, const struct ui_mouse *m)
{
	int l;

	(void)w;
	if (!wnd)				/* it has just been closed */
		return;
	if (m->what == UI_WHEEL) {
		if (m->wheel > 0 && at != END)
			forward();
		else if (m->wheel < 0)
			go(beside(at, -1));
	} else if (m->what == UI_PRESS && m->button == 1) {
		l = link_at(m->x, m->y);
		if (l)
			follow(l);
		else
			forward();
	} else if (m->what == UI_PRESS) {
		go(beside(at, -1));
	}
}

static int key(struct ui *w, int k, int keys)
{
	(void)w;
	(void)keys;
	if (!wnd)
		return 0;
	if (k >= '0' && k <= '9') {
		typed = typed > 9999 ? 0 : typed * 10 + k - '0';
		return 1;
	}
	switch (k) {
	case UI_KEY_ESC:
	case 'q':
		stop();
		return 1;
	case UI_KEY_ENTER:
		if (typed > 0 && typed <= deck.n) {
			go(typed - 1);
			return 1;
		}
		typed = 0;
		/* fall through */
	case ' ':
	case 'n':
	case UI_KEY_RIGHT:
	case UI_KEY_DOWN:
	case UI_KEY_PAGEDOWN:
		forward();
		return 1;
	case UI_KEY_LEFT:
	case UI_KEY_UP:
	case UI_KEY_PAGEUP:
	case UI_KEY_BACKSPACE:
	case 'p':
		go(blank ? at : beside(at, -1));
		return 1;
	case UI_KEY_HOME:
		go(first_slide());
		return 1;
	case UI_KEY_END:
		go(beside(END, -1));
		return 1;
	case 'b':
	case 'B':
	case '.':
	case 'w':
	case 'W':
	case ',':
		if (blank) {
			go(at);
		} else {
			blank = 1 + (k == 'w' || k == 'W' || k == ',' ? UI_WHITE : UI_BLACK);
			ui_redraw(screen);
		}
		return 1;
	}
	return 0;
}

void present(int from)
{
	if (wnd || !deck.n)
		return;
	text_close();
	slide_refresh();
	at = from < 0 ? first_slide() : from;
	cur_is = ahead_is = -2;
	blank = typed = 0;
	wnd = ui_window("Show");
	ui_gaps(wnd, 0, 0);
	ui_size(wnd, 600, 420);
	screen = ui_canvas(wnd, 320, 240, draw);
	ui_on_mouse(screen, mouse);
	ui_on_key(screen, key);
	ui_on_close(wnd, closing);
	ui_focus(screen);
	ui_full(wnd, 1);
	ui_show(wnd, 1);
}
