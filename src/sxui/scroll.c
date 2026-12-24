/*
 * scroll.c - a scroll bar, up and down or sideways, for the lists, text
 * boxes and canvases: arrows, a track that moves a page, a thumb that can
 * be dragged. The thing it belongs to draws it, passes it the mouse, and
 * calls ui__bar_repeat() while an arrow or the track is held.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include "ui.h"

/* the thumb's place in the bar and its size; 0: everything is in sight */
static int thumb(const struct bar *b, int *at, int *size)
{
	int track = b->len - 2 * BAR_W;

	if (b->all <= b->page || track < 12)
		return 0;
	*size = (long long)track * b->page / b->all;
	if (*size < 10)
		*size = 10;
	*at = BAR_W + (long long)(track - *size) * b->pos / (b->all - b->page);
	return 1;
}

/* a piece of the bar, from a to a + n along it */
static void piece(GR_WINDOW_ID wid, struct bar *b, int a, int n, int raised)
{
	int x = b->dir == X ? b->x + a : b->x, y = b->dir == X ? b->y : b->y + a;
	int w = b->dir == X ? n : BAR_W, h = b->dir == X ? BAR_W : n;

	if (n <= 0)
		return;
	if (raised) {
		ui__raise(wid, x, y, w, h, 0);
		ui__fill(wid, C_FACE, x + 2, y + 2, w - 4, h - 4);
	} else {
		ui__fill(wid, C_WHITE, x, y, w, h);
	}
}

/*
 * thumb_only: the bar is there and only its position has changed. Then no
 * pixel is drawn that doesn't change, or it would flicker.
 */
void ui__bar_draw(GR_WINDOW_ID wid, struct bar *b, int thumb_only)
{
	int at = 0, size = 0, there = thumb(b, &at, &size), k;
	int old = b->shown >> 16, oldn = b->shown & 0xFFFF;

	if (thumb_only && (at << 16 | size) == b->shown)
		return;
	b->shown = at << 16 | size;
	if (there != (oldn > 0))
		thumb_only = 0;		/* the arrows look different too */
	if (!thumb_only) {
		for (k = 0; k < 2; k++) {
			int a = k ? b->len - BAR_W : 0;
			int cx = b->x + BAR_W / 2 - 1, cy = b->y + BAR_W / 2 - 1;

			piece(wid, b, a, BAR_W, 1);
			if (b->dir == X)
				ui__arrow(wid, there ? C_BLACK : C_DKGRAY, cx + a, cy + 1, 2 + k);
			else
				ui__arrow(wid, there ? C_BLACK : C_DKGRAY, cx + 1, cy + a, k);
		}
		old = BAR_W;
		oldn = b->len - 2 * BAR_W;
	}
	if (!there) {
		piece(wid, b, old, oldn, 0);
		return;
	}
	/* the track where the old one was and the new one isn't */
	if (at > old)
		piece(wid, b, old, (at < old + oldn ? at : old + oldn) - old, 0);
	if (at + size < old + oldn) {
		int from = at + size > old ? at + size : old;

		piece(wid, b, from, old + oldn - from, 0);
	}
	piece(wid, b, at, size, 1);
}

int ui__bar_set(struct bar *b, int pos)
{
	if (pos > b->all - b->page)
		pos = b->all - b->page;
	if (pos < 0)
		pos = 0;
	if (pos == b->pos)
		return 0;
	b->pos = pos;
	return 1;
}

int ui__bar_hit(struct bar *b, int x, int y)
{
	int w = b->dir == X ? b->len : BAR_W, h = b->dir == X ? BAR_W : b->len;

	return b->len && x >= b->x && y >= b->y && x < b->x + w && y < b->y + h;
}

int ui__bar_press(struct bar *b, int x, int y)
{
	int a = b->dir == X ? x - b->x : y - b->y, at, size;

	b->drag = -1;
	b->rep = 0;
	if (!thumb(b, &at, &size))
		return 0;
	if (a < BAR_W)
		b->rep = -b->step;
	else if (a >= b->len - BAR_W)
		b->rep = b->step;
	else if (a < at)
		b->rep = -b->page;
	else if (a >= at + size)
		b->rep = b->page;
	else
		b->drag = a - at;
	return ui__bar_repeat(b);
}

int ui__bar_drag(struct bar *b, int x, int y)
{
	int a = b->dir == X ? x - b->x : y - b->y, at, size;
	int track = b->len - 2 * BAR_W;

	if (b->drag < 0 || !thumb(b, &at, &size) || track <= size)
		return 0;
	a -= b->drag + BAR_W;
	if (a < 0)
		a = 0;
	return ui__bar_set(b, ((long long)a * (b->all - b->page) + (track - size) / 2) /
			   (track - size));
}

int ui__bar_repeat(struct bar *b)
{
	return b->rep && ui__bar_set(b, b->pos + b->rep);
}
