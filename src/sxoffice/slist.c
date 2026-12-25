/*
 * slist.c - the list of slides at the left: a little picture of each. The
 * pictures are drawn one after the other while the program has nothing else
 * to do, and only those that are in sight; one of the slide that is being
 * edited waits until nothing has changed for a moment.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "slide.h"

#define WIDE	80			/* a picture */
#define LEFT	20			/* before it: the number */
#define GAP	8			/* between two of them */

static struct ui *list;
static int shown = 1;
static int count = -1, current = -1;	/* as it was drawn */
static int from = -1, to = -1, press_y;	/* one is dragged to another place */

static int high(void)
{
	int h = deck.w ? (int)((long long)WIDE * deck.h / deck.w) : 60;

	return h < 20 ? 20 : h > 120 ? 120 : h;
}

static int row(void)
{
	return high() + GAP;
}

static void soon(void);

static void draw_row(struct ui *c, int i)
{
	struct slide *s = deck.s[i];
	int y = i * row(), h = high();
	char t[12];

	ui_fill(c, UI_WHITE, 0, y, LEFT + WIDE + 6, GAP / 2 - 2);
	ui_fill(c, UI_WHITE, 0, y + GAP / 2 - 2, LEFT - 2, h + 4);
	ui_fill(c, UI_WHITE, 0, y + GAP / 2 + h + 2, LEFT + WIDE + 6, GAP / 2 - 2);
	ui_fill(c, UI_WHITE, LEFT + WIDE + 2, y + GAP / 2 - 2, 4, h + 4);
	snprintf(t, sizeof(t), "%d", i + 1);
	ui_print(c, s->hidden ? UI_GREY : UI_BLACK, LEFT - 5 - ui_text_width(c, t), y + GAP / 2, t);
	if (s->hidden)
		ui_line(c, UI_RED, 2, y + GAP / 2 + ui_text_height(c), LEFT - 5, y + GAP / 2);
	ui_frame(c, i == sl ? UI_SELECT : UI_WHITE, LEFT - 2, y + GAP / 2 - 2, WIDE + 4, h + 4);
	ui_frame(c, i == sl ? UI_SELECT : UI_GREY, LEFT - 1, y + GAP / 2 - 1, WIDE + 2, h + 2);
	if (s->thumb)
		ui_pixels(c, LEFT, y + GAP / 2, WIDE, h, s->thumb);
	else
		ui_fill(c, UI_FACE, LEFT, y + GAP / 2, WIDE, h);
	if (!s->thumb || s->thumb_of != s->stamp)
		soon();
}

static void mark_at(struct ui *c)	/* where it goes when it is let go */
{
	int y = to * row() - 1;

	if (from >= 0 && to >= 0 && to != from && to != from + 1)
		ui_fill(c, UI_BLACK, 2, y < 0 ? 0 : y, LEFT + WIDE, 2);
}

static void draw(struct ui *c, int x, int y, int w, int h)
{
	int i, end = deck.n * row();

#ifdef MONKEY				/* are the pictures those of now? */
	static int again;

	again = !again && h >= ui_height_of(c) - 20 && w >= ui_width_of(c) - 20;
	for (i = 0; again && i < deck.n; i++)
		deck.s[i]->thumb_of = -1;
#endif
	for (i = y / row(); i < deck.n && i * row() < y + h; i++)
		draw_row(c, i);
	if (x + w > LEFT + WIDE + 6)
		ui_fill(c, UI_WHITE, LEFT + WIDE + 6, y, x + w - LEFT - WIDE - 6, h);
	if (y + h > end)
		ui_fill(c, UI_WHITE, x, y > end ? y : end, w, y + h - (y > end ? y : end));
	mark_at(c);
}

/* ---------- the pictures ---------- */

/* the sizes changed: the old ones don't fit */
static int thumb_high;

static void make_one(struct ui *w)
{
	int i, y = ui_scroll_y(list), h = high(), end = y + ui_height_of(list), k;
	struct surf *s;

	(void)w;
	if (!shown)
		return;
	if (h != thumb_high) {
		for (i = 0; i < deck.n; i++) {
			free(deck.s[i]->thumb);
			deck.s[i]->thumb = NULL;
		}
		thumb_high = h;
	}
	for (i = y / row(); i < deck.n && i * row() < end; i++)
		if (!deck.s[i]->thumb || deck.s[i]->thumb_of != deck.s[i]->stamp)
			break;
	if (i >= deck.n || i * row() >= end)
		return;
	s = surf_new(WIDE, h);
	surf_use(s);
	scene_open = surf_sel = NULL;
	scene_slide(i, &surf_brush);
	free(deck.s[i]->thumb);
	deck.s[i]->thumb = s->p;
	deck.s[i]->thumb_of = deck.s[i]->stamp;
	s->p = NULL;
	surf_free(s);
	pix_trim();
	for (k = 0; k < deck.n; k++)		/* a copy that Undo keeps */
		if (deck.s[k] == deck.s[i])
			ui_redraw_area(list, LEFT, k * row() + GAP / 2, WIDE, h);
	slide_refresh();			/* the caret's text stays open */
	ui_after(10, make_one, list);
}

static void soon(void)
{
	ui_stop(make_one, list);
#ifdef MONKEY
	ui_after(20, make_one, list);
#else
	ui_after(700, make_one, list);
#endif
}

static void redraw_row(int i)
{
	if (i >= 0 && i < deck.n)
		ui_redraw_area(list, 0, i * row(), LEFT + WIDE + 6, row());
}

void list_see(void)
{
	int y = sl * row(), sy = ui_scroll_y(list), h = ui_height_of(list) - 4;

	if (current != sl) {
		redraw_row(current);
		redraw_row(sl);
		current = sl;
	}
	if (shown && h > row()) {
		if (y < sy)
			ui_scroll_to(list, 0, y);
		else if (y + row() > sy + h)
			ui_scroll_to(list, 0, y + row() - h);
	}
}

void list_sync(void)
{
	static unsigned *stamps;
	static int cap;
	int i, new = count != deck.n;

	if (!shown || !deck.n)
		return;
	if (new) {
		count = deck.n;
		ui_extent(list, 1, count * row());
		ui_redraw(list);
	}
	if (cap < deck.n) {
		stamps = xrealloc(stamps, deck.n * sizeof(*stamps));
		memset(stamps + cap, 0, (deck.n - cap) * sizeof(*stamps));
		cap = deck.n;
	}
	for (i = 0; i < deck.n; i++)
		if (stamps[i] != deck.s[i]->stamp) {
			stamps[i] = deck.s[i]->stamp;
			/* a moved one has its picture already */
			if (!new && deck.s[i]->thumb && deck.s[i]->thumb_of == deck.s[i]->stamp)
				redraw_row(i);
			soon();
		}
	list_see();
}

int show_list(int on)
{
	if (on >= 0) {
		shown = on;
		ui_show(list, on);
		if (on) {
			count = -1;
			list_sync();
		}
	}
	return shown;
}

int list_has_keys(void)
{
	return shown && ui_focused(win) == list;
}

/* ---------- mouse and keys ---------- */

static void list_mouse(struct ui *w, const struct ui_mouse *m)
{
	int i = m->y / row();

	(void)w;
	switch (m->what) {
	case UI_PRESS:
		from = to = -1;
		if (m->y < 0 || i >= deck.n)
			return;
		if (i != sl)
			go_slide(i);
		if (m->button == 1) {
			from = i;
			press_y = m->y;
			if (m->clicks == 2)
				ui_focus(view);
		}
		break;
	case UI_DRAG:
		if (from < 0 || (to < 0 && abs(m->y - press_y) < 6))
			return;
		i = (m->y + row() / 2) / row();
		if (m->y < 0)
			i = 0;
		if (i > deck.n)
			i = deck.n;
		if (i != to) {
			int o = to;

			to = i;
			if (o >= 0) {
				redraw_row(o - 1);
				redraw_row(o);
			}
			redraw_row(to - 1);
			redraw_row(to);
			if (to * row() < ui_scroll_y(list))
				ui_scroll_to(list, 0, to * row());
			else if (to * row() > ui_scroll_y(list) + ui_height_of(list))
				ui_scroll_to(list, 0, to * row() - ui_height_of(list) + 4);
		}
		break;
	case UI_RELEASE:
		i = to;
		if (i >= 0 && from >= 0) {
			to = from = -1;
			ui_redraw(list);
			do_slide_move(i > sl ? i - 1 : i);
		}
		from = to = -1;
		break;
	}
}

static int list_key(struct ui *w, int key, int keys)
{
	(void)w;
	if (is_saying())
		unsay();
	switch (key) {
	case UI_KEY_UP:
	case UI_KEY_DOWN:
		if (keys & UI_CTRL)
			do_slide_move(sl + (key == UI_KEY_UP ? -1 : 1));
		else
			go_slide(sl + (key == UI_KEY_UP ? -1 : 1));
		return 1;
	case UI_KEY_HOME:
		go_slide(0);
		return 1;
	case UI_KEY_END:
		go_slide(deck.n - 1);
		return 1;
	case UI_KEY_PAGEUP:
	case UI_KEY_PAGEDOWN:
		go_slide(sl + (key == UI_KEY_PAGEUP ? -1 : 1) * (ui_height_of(list) / row()));
		return 1;
	case UI_KEY_DELETE:
	case UI_KEY_BACKSPACE:
		do_slide_delete();
		return 1;
	case UI_KEY_ENTER:
	case UI_KEY_ESC:
		ui_focus(view);
		return 1;
	}
	return 0;
}

void list_make(struct ui *in)
{
	list = ui_canvas(in, LEFT + WIDE + 24, 60, draw);
	ui_width(list, LEFT + WIDE + 24);
	ui_grow(list, 0);
	ui_on_mouse(list, list_mouse);
	ui_on_key(list, list_key);
	ui_context(list, m_slides);
}
