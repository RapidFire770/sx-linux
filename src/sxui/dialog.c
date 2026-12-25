/*
 * dialog.c - windows that ask something and wait for the answer.
 *
 * A dialog is a window whose owner is the program's window: it stays in
 * front of it, and while the program waits in ui_answer(), clicks and keys
 * for the other windows are dropped (core.c looks at ui__modal), but they
 * are still painted and timers still run.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui.h"

#define TEXT_W		340		/* messages are wrapped here */
#define MOST_LINES	20		/* a longer one gets a scroll bar */

/* the dialog that is open, or the window the user works in */
static struct ui *front(struct ui *win)
{
	struct ui *w;

	if (win)
		win = win->win;
	if (win && win->ops->flags & F_WIN)
		return win;
	if (ui__modal)
		return ui__modal;
	for (w = ui__windows; w; w = WIN(w)->next)
		if (WIN(w)->active)
			return w;
	for (w = ui__windows; w; w = WIN(w)->next)
		if (WIN(w)->wanted)
			return w;
	return NULL;
}

struct ui *ui_dialog(struct ui *win, const char *title)
{
	struct ui *d;

	ui__open();
	d = ui__new_window(title, front(win));
	WIN(d)->is_dialog = 1;
	WIN(d)->fixed = 1;
	ui_gaps(d, 12, 8);
	return d;
}

void ui_done(struct ui *w, int answer)
{
	struct window *v = WIN(w->win);

	v->answer = answer;
	v->answered = 1;
}

int ui_answer(struct ui *d)
{
	struct window *v = WIN(d->win);
	struct ui *before = ui__modal;

	d = d->win;
	v->answered = v->answer = 0;
	v->wanted = 1;
	ui__modal = d;
	while (!v->answered && !d->dead && !ui__is_quitting())
		ui__step(1);
	ui__modal = before;
	if (d->dead)
		return 0;
	/* off the screen now, not after what the program does next */
	v->wanted = 0;
	if (v->mapped)
		GrUnmapWindow(v->wid);
	v->mapped = 0;
	GrFlush();
	return v->answered ? v->answer : 0;
}

/* ---- buttons that answer ---- */

static void answer(struct ui *b)
{
	ui_done(b, b->answer);
}

/* a row of them, "Yes|No": the answers are 1, 2, ...; the first is the
 * default */
struct ui *ui__buttons(struct ui *d, const char *names)
{
	struct ui *row = ui_row(d), *b;
	char *s = ui__strdup(names), *p = s, *e;
	int n = 0;

	ui_space(row);
	while (p) {
		e = strchr(p, '|');
		if (e)
			*e++ = 0;
		b = ui_button(row, p, answer);
		b->answer = ++n;
		if (n == 1)
			ui_default(b);
		p = e;
	}
	free(s);
	return row;
}

void ui_ok_cancel(struct ui *d)
{
	struct ui *row = ui__buttons(d, "OK|Cancel"), *c = row->first;

	while (c->next)
		c = c->next;
	c->answer = 0;		/* Cancel is 0, as Esc is */
}

/* ---- messages ---- */

/* a white disc with an i, ? or !; value: the letter */
static void sign_measure(struct ui *w)
{
	w->want[X] = w->want[Y] = w->least[X] = w->least[Y] = 32;
}

static void sign_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int x = w->at[X], y = w->at[Y];
	GR_COLOR blue = GR_RGB(0, 0, 255);

	GrSetGCForeground(ui__gc, C_DKGRAY);
	GrFillEllipse(wid, ui__gc, x + 17, y + 17, 14, 14);
	GrSetGCForeground(ui__gc, C_WHITE);
	GrFillEllipse(wid, ui__gc, x + 15, y + 15, 14, 14);
	GrSetGCForeground(ui__gc, C_BLACK);
	GrEllipse(wid, ui__gc, x + 15, y + 15, 14, 14);
	if (w->value == '?') {
		ui__fill(wid, blue, x + 11, y + 7, 9, 3);
		ui__fill(wid, blue, x + 9, y + 9, 4, 4);
		ui__fill(wid, blue, x + 18, y + 9, 4, 5);
		ui__fill(wid, blue, x + 15, y + 13, 5, 3);
		ui__fill(wid, blue, x + 14, y + 15, 4, 4);
		ui__fill(wid, blue, x + 14, y + 21, 4, 4);
	} else {
		ui__fill(wid, blue, x + 14, y + 6, 4, 4);
		ui__fill(wid, blue, x + 12, y + 12, 6, 2);
		ui__fill(wid, blue, x + 14, y + 12, 4, 11);
		ui__fill(wid, blue, x + 12, y + 22, 8, 2);
	}
}

static const struct ops sign_ops = {
	.name = "a sign",
	.measure = sign_measure, .draw = sign_draw,
};

static int show(struct ui *win, const char *title, const char *text,
		const char *buttons, int sign)
{
	struct ui *d = ui_dialog(win, title), *row = ui_row(d), *t, *col;
	int a, lines = 0;
	const char *p;

	ui__new(row, &sign_ops, 0)->value = sign;
	ui_gaps(row, 0, 14);
	for (p = text; p; p = strchr(p, '\n'), p = p ? p + 1 : NULL)
		lines += 1 + ui__tw(0, p, strcspn(p, "\n")) / TEXT_W;
	if (lines > MOST_LINES) {
		t = ui_textbox(row, text, NULL);
		ui_readonly(t, 1);
		ui_width(t, TEXT_W + 60);
		ui_height(t, 270);
	} else {
		/* a column, so that a single line is not at the very top */
		col = ui_col(row);
		ui_gaps(col, lines < 2 ? 8 : 0, 0);
		ui_wrap(ui_label(col, text), TEXT_W);
	}
	row = ui__buttons(d, buttons);
	ui_space(row);			/* in the middle */
	if (WIN(d)->deflt)
		ui_focus(WIN(d)->deflt);
	a = ui_answer(d);
	ui_close(d);
	return a;
}

void ui_message(struct ui *win, const char *title, const char *text)
{
	show(win, title, text, "OK", 'i');
}

int ui_ask(struct ui *win, const char *title, const char *text, const char *buttons)
{
	return show(win, title, text, buttons, '?');
}

int ui_prompt(struct ui *win, const char *title, const char *label, char *buf, int size)
{
	struct ui *d = ui_dialog(win, title), *f;
	int ok;

	ui_label(d, label);
	f = ui_field(d, buf, size - 1, NULL);
	ui_width(f, 260);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	if (ok)
		snprintf(buf, size, "%s", ui_text(f));
	ui_close(d);
	return ok;
}
