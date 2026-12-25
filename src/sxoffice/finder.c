/*
 * finder.c - the bar for finding and replacing, at the foot of the Word
 * Processor's and the Presentations' window. find_next() and its like do it.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include "write.h"

static void back_to_text(void)
{
	app->focus();
}

static struct ui *finder, *with_row, *f_what, *f_with, *k_big;
static int find_on;

static void do_next(struct ui *w)
{
	(void)w;
	find_next(ui_text(f_what), 0, ui_value(k_big));
}

static void do_last(struct ui *w)
{
	(void)w;
	find_next(ui_text(f_what), 1, ui_value(k_big));
}

static void do_one(struct ui *w)
{
	(void)w;
	replace_one(ui_text(f_what), ui_text(f_with), ui_value(k_big));
}

static void do_all(struct ui *w)
{
	char t[60];
	int n = replace_all(ui_text(f_what), ui_text(f_with), ui_value(k_big));

	(void)w;
	snprintf(t, sizeof(t), "%d replaced", n);
	say(t);
}

static void do_close(struct ui *w)
{
	(void)w;
	find_close();
}

static int find_key(struct ui *w, int key, int keys)
{
	if (key == UI_KEY_ESC) {
		find_close();
		return 1;
	}
	if (key == UI_KEY_ENTER) {
		if (w == f_with)
			do_one(w);
		else if (keys & UI_SHIFT)
			do_last(w);
		else
			do_next(w);
		return 1;
	}
	return 0;
}

void find_make(struct ui *col)
{
	struct ui *r;

	finder = ui_col(col);
	ui_grow(finder, 0);
	ui_gaps(finder, 3, 3);
	r = ui_row(finder);
	ui_width(ui_label(r, "Find"), 74);
	f_what = ui_field(r, "", 120, NULL);
	ui_on_key(f_what, find_key);
	ui_button(r, "Next", do_next);
	ui_button(r, "Previous", do_last);
	k_big = ui_check(r, "Match case", 0, NULL);
	ui_button(r, "Close", do_close);
	with_row = ui_row(finder);
	ui_width(ui_label(with_row, "Replace with"), 74);
	f_with = ui_field(with_row, "", 120, NULL);
	ui_on_key(f_with, find_key);
	ui_button(with_row, "Replace", do_one);
	ui_button(with_row, "Replace All", do_all);
	ui_show(finder, 0);
}

void find_open(int replace)
{
	struct pos a, b;

	if (selected(&a, &b) && a.p == b.p && b.i - a.i < 60) {
		char *s = text_of(a, b);

		ui_set_text(f_what, s);
		free(s);
	}
	find_on = 1;
	ui_show(with_row, replace);
	ui_show(finder, 1);
	ui_focus(f_what);
	ui_select_all(win);
}

int find_close(void)
{
	if (!find_on)
		return 0;
	find_on = 0;
	ui_show(finder, 0);
	back_to_text();
	return 1;
}

void find_again(int back)
{
	if (!ui_text(f_what)[0])
		find_open(0);
	else
		find_next(ui_text(f_what), back, ui_value(k_big));
}
