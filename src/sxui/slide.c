/*
 * slide.c - a scroll bar as a thing of its own, for a program that moves what
 * a canvas shows by itself: by whole rows, say, or with a part that stays.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include "ui.h"

#define B(w)	((struct bar *)(w)->more)

static void slide_measure(struct ui *w)
{
	int d = B(w)->dir;

	w->want[d] = w->least[d] = 2 * BAR_W + 12;
	w->want[!d] = w->least[!d] = BAR_W;
}

static void slide_place(struct ui *w)
{
	struct bar *b = B(w);

	b->x = w->at[X];
	b->y = w->at[Y];
	b->len = w->size[b->dir];
}

static void slide_draw(struct ui *w)
{
	B(w)->pos = w->value;
	ui__bar_draw(WIN(w->win)->wid, B(w), ui__still);
}

static void moved(struct ui *w, int yes)
{
	if (!yes)
		return;
	w->value = B(w)->pos;
	ui__dirty(w);
	ui__change(w);
}

static void again(struct ui *w)
{
	B(w)->pos = w->value;
	moved(w, ui__bar_repeat(B(w)));
	ui_every(50, again, w);
}

static void slide_press(struct ui *w, const struct ui_mouse *m)
{
	B(w)->pos = w->value;
	moved(w, ui__bar_press(B(w), m->x, m->y));
	if (B(w)->rep)
		ui_after(350, again, w);
}

static void slide_drag(struct ui *w, int x, int y)
{
	B(w)->pos = w->value;
	moved(w, ui__bar_drag(B(w), x, y));
}

static void slide_release(struct ui *w, int x, int y)
{
	(void)x, (void)y;
	ui_stop(again, w);
}

static void slide_value(struct ui *w, int v)
{
	B(w)->pos = w->value;
	ui__bar_set(B(w), v);
	if (w->value != B(w)->pos) {
		w->value = B(w)->pos;
		ui__dirty(w);
	}
}

#define OPS \
	.name = "a scroll bar", \
	.measure = slide_measure, .place = slide_place, .draw = slide_draw, \
	.press = slide_press, .drag = slide_drag, .release = slide_release, \
	.set_value = slide_value

/* each is as long as there is room */
static const struct ops slide_ops[2] = {
	{ OPS, .flags = F_WIDE },
	{ OPS, .flags = F_TALL },
};

struct ui *ui_scrollbar(struct ui *in, int upright, ui_fn moved)
{
	struct ui *w = ui__new(in, &slide_ops[!!upright], sizeof(struct bar));

	B(w)->dir = upright ? Y : X;
	B(w)->step = 1;
	w->fn = moved;
	return w;
}

void ui_range(struct ui *w, int all, int page, int step)
{
	struct bar *b = B(w);

	if (ui__wrong(w, &slide_ops[w->ops == &slide_ops[1]], "ui_range") ||
	    (b->all == all && b->page == page && b->step == step))
		return;
	b->all = all;
	b->page = page;
	b->step = step;
	slide_value(w, w->value);
	ui__dirty(w);
}
