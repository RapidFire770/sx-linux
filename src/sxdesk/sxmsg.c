/*
 * sxmsg - a message box: sxmsg TITLE TEXT
 *
 * Shows TEXT (lines split at \n) in a Windows 95 style window with an
 * OK button, and ends when OK, Enter, Esc or the close box is used. The
 * desktop's Help uses it; SX-ELKS used Nano-X's nxmsg for the same job.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nano-X.h"

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)

#define MAXLINES	30
#define LINE_H		15
#define BTN_W		75
#define BTN_H		23

static GR_WINDOW_ID win;
static GR_GC_ID gc;
static const char *lines[MAXLINES];
static int lens[MAXLINES], nlines;
static int win_w, win_h, btn_x, btn_y, pressed;

static void line(int x1, int y1, int x2, int y2, GR_COLOR c)
{
	GrSetGCForeground(gc, c);
	GrLine(win, gc, x1, y1, x2, y2);
}

static void draw_button(void)
{
	int x = btn_x, y = btn_y, d = pressed;

	GrSetGCForeground(gc, C_FACE);
	GrFillRect(win, gc, x, y, BTN_W, BTN_H);
	GrSetGCForeground(gc, C_BLACK);
	GrRect(win, gc, x, y, BTN_W, BTN_H);	/* the default button */
	if (d) {
		GrSetGCForeground(gc, C_DKGRAY);
		GrRect(win, gc, x + 1, y + 1, BTN_W - 2, BTN_H - 2);
	} else {
		line(x + 1, y + 1, x + BTN_W - 3, y + 1, C_WHITE);
		line(x + 1, y + 1, x + 1, y + BTN_H - 3, C_WHITE);
		line(x + 2, y + BTN_H - 3, x + BTN_W - 3, y + BTN_H - 3, C_DKGRAY);
		line(x + BTN_W - 3, y + 2, x + BTN_W - 3, y + BTN_H - 3, C_DKGRAY);
		line(x + 1, y + BTN_H - 2, x + BTN_W - 2, y + BTN_H - 2, C_BLACK);
		line(x + BTN_W - 2, y + 1, x + BTN_W - 2, y + BTN_H - 2, C_BLACK);
	}
	GrSetGCForeground(gc, C_BLACK);
	GrText(win, gc, x + (BTN_W - 13) / 2 + d, y + 5 + d, "OK", 2, GR_TFTOP);
}

/* the "i" of an information box, drawn: no icon file needed */
static void draw_icon(int x, int y)
{
	GrSetGCForeground(gc, C_WHITE);
	GrFillEllipse(win, gc, x + 15, y + 15, 14, 14);
	GrSetGCForeground(gc, C_BLACK);
	GrEllipse(win, gc, x + 15, y + 15, 14, 14);
	GrSetGCForeground(gc, GR_RGB(0, 0, 255));
	GrFillRect(win, gc, x + 13, y + 6, 4, 4);
	GrFillRect(win, gc, x + 13, y + 12, 4, 12);
}

static void draw(void)
{
	int i;

	draw_icon(12, 12);
	GrSetGCForeground(gc, C_BLACK);
	for (i = 0; i < nlines; i++)
		GrText(win, gc, 56, 14 + i * LINE_H, (void *)lines[i], lens[i], GR_TFTOP);
	draw_button();
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	char *text, *p;
	int i, w, h, b, tw = 0;

	if (argc < 3) {
		fprintf(stderr, "usage: sxmsg TITLE TEXT\n");
		return 2;
	}
	if (GrOpen() < 0) {
		fprintf(stderr, "sxmsg: no display server\n");
		return 1;
	}
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);

	text = strdup(argv[2]);
	for (p = text; p && nlines < MAXLINES; nlines++) {
		lines[nlines] = p;
		p = strchr(p, '\n');
		if (p)
			*p++ = '\0';
		lens[nlines] = strlen(lines[nlines]);
		GrGetGCTextSize(gc, (void *)lines[nlines], lens[nlines], GR_TFTOP, &w, &h, &b);
		if (w > tw)
			tw = w;
	}
	win_w = 56 + tw + 20;
	if (win_w < 200)
		win_w = 200;
	win_h = 14 + nlines * LINE_H + 16 + BTN_H + 12;
	if (win_h < 100)
		win_h = 100;
	btn_x = (win_w - BTN_W) / 2;
	btn_y = win_h - BTN_H - 12;

	win = GrNewWindowEx(GR_WM_PROPS_APPFRAME | GR_WM_PROPS_CAPTION |
		GR_WM_PROPS_CLOSEBOX | GR_WM_PROPS_NORESIZE, argv[1],
		GR_ROOT_WINDOW_ID, (640 - win_w) / 2, (452 - win_h) / 2,
		win_w, win_h, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
		GR_EVENT_MASK_CLOSE_REQ);
	GrMapWindow(win);
	GrSetFocus(win);

	for (;;) {
		GrGetNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_EXPOSURE:
			draw();
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			GrSetFocus(win);
			if (ev.button.x >= btn_x && ev.button.x < btn_x + BTN_W &&
			    ev.button.y >= btn_y && ev.button.y < btn_y + BTN_H) {
				pressed = 1;
				draw_button();
			}
			break;
		case GR_EVENT_TYPE_BUTTON_UP:
			if (pressed && ev.button.x >= btn_x && ev.button.x < btn_x + BTN_W &&
			    ev.button.y >= btn_y && ev.button.y < btn_y + BTN_H)
				goto done;
			if (pressed) {
				pressed = 0;
				draw_button();
			}
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			i = ev.keystroke.ch;
			if (i == '\r' || i == '\n' || i == 27 || i == ' ')
				goto done;
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			goto done;
		}
	}
done:
	GrClose();
	return 0;
}
