/*
 * sxbar.h - a tool bar of text buttons across the top of a window, with a
 * line of text to the right of them. The Image Viewer and the PDF Reader
 * have one.
 *
 * The program has win, gc, win_w and win_h, an enum of its buttons ending
 * in NBTN, btn_label[NBTN], and gives btn_on(i): can button i be used now?
 * BAR_WIDE(i), if it is defined, puts a wider gap after button i.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXBAR_H
#define SXBAR_H

#include "sxdraw.h"

#define TB_H		27		/* the tool bar */
#define BTN_Y		3
#define BTN_H		21

#ifndef BAR_WIDE
#define BAR_WIDE(i)	0
#endif

static int btn_w[NBTN];		/* each label's width plus a margin */

static int btn_on(int i);

/* once there is a gc: the font's height and the buttons' widths */
static void bar_init(int least)
{
	GR_SIZE w, h, b;
	int i;

	GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
	font_h = h;
	for (i = 0; i < NBTN; i++) {
		btn_w[i] = text_width(btn_label[i]) + 14;
		if (btn_w[i] < least)
			btn_w[i] = least;
	}
}

static int btn_x(int i)
{
	int x = 4, k;

	for (k = 0; k < i; k++)
		x += btn_w[k] + (BAR_WIDE(k) ? 12 : 4);
	return x;
}

/* the button at a point of the window, or -1 */
static int btn_at(int x, int y)
{
	int i;

	if (y < BTN_Y || y >= BTN_Y + BTN_H)
		return -1;
	for (i = 0; i < NBTN; i++)
		if (x >= btn_x(i) && x < btn_x(i) + btn_w[i])
			return i;
	return -1;
}

static void draw_button(int i)
{
	int x = btn_x(i), wd = btn_w[i], on = btn_on(i);
	const char *l = btn_label[i];

	fill(C_FACE, x, BTN_Y, wd, BTN_H);
	box3d(x, BTN_Y, wd, BTN_H, C_WHITE, C_BLACK);
	box3d(x + 1, BTN_Y + 1, wd - 2, BTN_H - 2, C_FACE, C_DKGRAY);
	if (!on)
		text(C_WHITE, x + (wd - text_width(l)) / 2 + 1,
		     BTN_Y + (BTN_H - font_h) / 2 + 1, l);
	text(on ? C_BLACK : C_DKGRAY, x + (wd - text_width(l)) / 2,
	     BTN_Y + (BTN_H - font_h) / 2, l);
}

static void bar_draw(void)
{
	int i;

	fill(C_FACE, 0, 0, win_w, TB_H);
	line(C_WHITE, 0, 0, win_w - 1, 0);
	line(C_DKGRAY, 0, TB_H - 2, win_w - 1, TB_H - 2);
	line(C_BLACK, 0, TB_H - 1, win_w - 1, TB_H - 1);
	for (i = 0; i < NBTN; i++)
		draw_button(i);
}

/* the text right of the buttons, cut to what fits; what was there is
 * already cleared. buf is changed. */
static void bar_text(char *buf)
{
	int x = btn_x(NBTN - 1) + btn_w[NBTN - 1] + 10;

	while (buf[0] && x + text_width(buf) > win_w - 4)
		buf[strlen(buf) - 1] = 0;
	text(C_BLACK, x, (TB_H - font_h) / 2, buf);
}

#endif
