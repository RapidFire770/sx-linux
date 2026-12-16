/*
 * sxwtest: tries out sxwin, the SX-Linux display server.
 *
 *   sxwtest            a window with text, colours and shapes, a button
 *                      (a child window) and the keys you type; "New"
 *                      opens another window
 *   sxwtest bench      measures moving a window, showing and hiding a
 *                      menu and repainting the whole screen, and prints it
 *   sxwtest shot FILE  writes the screen to FILE (PPM)
 *   sxwtest click X Y [B]  / key CODE / move X Y   (for tests)
 *
 * It uses only nano-X.h calls, as the desktop programs will.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "nano-X.h"

#define W 360
#define H 220

static GR_GC_ID gc;
static int nwin;

struct tw {
	GR_WINDOW_ID win, button;
	char keys[40];
	int nkeys, clicks, pressed;
};

static struct tw tws[8];

static void draw(struct tw *t)
{
	static const GR_COLOR cols[16] = {
		GR_RGB(0, 0, 0), GR_RGB(0, 0, 128), GR_RGB(0, 128, 0),
		GR_RGB(0, 128, 128), GR_RGB(128, 0, 0), GR_RGB(128, 0, 128),
		GR_RGB(128, 128, 0), GR_RGB(192, 192, 192), GR_RGB(128, 128, 128),
		GR_RGB(0, 0, 255), GR_RGB(0, 255, 0), GR_RGB(0, 255, 255),
		GR_RGB(255, 0, 0), GR_RGB(255, 0, 255), GR_RGB(255, 255, 0),
		GR_RGB(255, 255, 255),
	};
	GR_POINT tri[3] = { { 250, 150 }, { 300, 200 }, { 200, 200 } };
	char buf[64];
	int i;

	GrSetGCUseBackground(gc, GR_FALSE);
	GrSetGCForeground(gc, GR_RGB(0, 0, 0));
	GrSetGCFont(gc, GrCreateFont(GR_FONT_SYSTEM_VAR, 0, NULL));
	GrText(t->win, gc, 8, 6, "sxwin: windows kept as pictures", -1,
	       GR_TFASCII | GR_TFTOP);
	GrSetGCFont(gc, GrCreateFont(GR_FONT_SYSTEM_FIXED, 0, NULL));
	GrText(t->win, gc, 8, 22, "Fixed font: 0123456789 ABCabc", -1,
	       GR_TFASCII | GR_TFTOP);
	GrSetGCFont(gc, GrCreateFont(GR_FONT_SYSTEM_VAR, 0, NULL));
	for (i = 0; i < 16; i++) {
		GrSetGCForeground(gc, cols[i]);
		GrFillRect(t->win, gc, 8 + i * 21, 42, 20, 20);
	}
	GrSetGCForeground(gc, GR_RGB(0, 0, 0));
	GrRect(t->win, gc, 7, 41, 16 * 21 + 1, 22);
	GrSetGCForeground(gc, GR_RGB(255, 0, 0));
	GrLine(t->win, gc, 8, 70, 180, 140);
	GrSetGCForeground(gc, GR_RGB(0, 0, 255));
	GrEllipse(t->win, gc, 100, 110, 60, 30);
	GrSetGCForeground(gc, GR_RGB(0, 128, 0));
	GrFillPoly(t->win, gc, 3, tri);
	GrSetGCForeground(gc, GR_RGB(255, 255, 255));
	GrFillRect(t->win, gc, 8, H - 26, W - 16, 18);
	GrSetGCForeground(gc, GR_RGB(0, 0, 0));
	snprintf(buf, sizeof(buf), "Keys: %s", t->keys);
	GrText(t->win, gc, 12, H - 24, buf, -1, GR_TFASCII | GR_TFTOP);
}

static void draw_button(struct tw *t)
{
	char buf[32];
	int p = t->pressed;
	GR_SIZE w, h, b;

	GrSetGCForeground(gc, GR_RGB(192, 192, 192));
	GrFillRect(t->button, gc, 0, 0, 80, 24);
	GrSetGCForeground(gc, p ? GR_RGB(0, 0, 0) : GR_RGB(255, 255, 255));
	GrLine(t->button, gc, 0, 0, 79, 0);
	GrLine(t->button, gc, 0, 0, 0, 23);
	GrSetGCForeground(gc, p ? GR_RGB(255, 255, 255) : GR_RGB(0, 0, 0));
	GrLine(t->button, gc, 79, 0, 79, 23);
	GrLine(t->button, gc, 0, 23, 79, 23);
	GrSetGCForeground(gc, GR_RGB(0, 0, 0));
	if (t->clicks)
		snprintf(buf, sizeof(buf), "New (%d)", t->clicks);
	else
		snprintf(buf, sizeof(buf), "New");
	GrGetGCTextSize(gc, buf, -1, GR_TFASCII, &w, &h, &b);
	GrText(t->button, gc, (80 - w) / 2 + p, 6 + p, buf, -1, GR_TFASCII | GR_TFTOP);
}

static void open_window(void)
{
	struct tw *t;
	char title[32];

	if (nwin == 8)
		return;
	t = &tws[nwin];
	memset(t, 0, sizeof(*t));
	snprintf(title, sizeof(title), "sxwin test %d", nwin + 1);
	t->win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, title, GR_ROOT_WINDOW_ID,
		40 + nwin * 32, 40 + nwin * 24, W, H, GR_RGB(192, 192, 192));
	t->button = GrNewWindow(t->win, W - 96, 140, 80, 24, 0,
		GR_RGB(192, 192, 192), 0);
	GrSelectEvents(t->win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_KEY_DOWN |
		GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_UPDATE);
	GrSelectEvents(t->button, GR_EVENT_MASK_EXPOSURE |
		GR_EVENT_MASK_BUTTON_DOWN | GR_EVENT_MASK_BUTTON_UP);
	GrMapWindow(t->button);
	GrMapWindow(t->win);
	nwin++;
}

static struct tw *find(GR_WINDOW_ID id)
{
	int i;

	for (i = 0; i < nwin; i++)
		if (tws[i].win == id || tws[i].button == id)
			return &tws[i];
	return NULL;
}

static long ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

static double us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}

/* the same measurements as sxdemo bench, through the server */
static int bench(void)
{
	GR_WINDOW_ID desk, files, menu;
	GR_EVENT ev;
	double t0, a, tmin = 1e9, tmax = 0, total;
	int i, n = 48;
	long full, mo = 0, mc = 0;

	desk = GrNewWindowEx(GR_WM_PROPS_NODECORATE, "desktop", GR_ROOT_WINDOW_ID,
		0, 0, 640, 480 - 28, GR_RGB(0, 128, 128));
	GrMapWindow(desk);
	files = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, "Files", GR_ROOT_WINDOW_ID,
		48 + 3, 40 + 22, 320 - 6, 224 - 25, GR_RGB(255, 255, 255));
	GrSelectEvents(files, GR_EVENT_MASK_EXPOSURE);
	GrMapWindow(files);
	GrSync();
	while (GrQueueLength())
		GrGetNextEvent(&ev);
	for (i = 0; i < 9; i++) {
		GrSetGCForeground(gc, (i & 1) ? GR_RGB(128, 128, 0) : GR_RGB(0, 0, 128));
		GrFillRect(files, gc, 16 + (i % 3) * 100, 12 + (i / 3) * 60, 32, 28);
		GrSetGCForeground(gc, GR_RGB(0, 0, 0));
		GrText(files, gc, 8 + (i % 3) * 100, 44 + (i / 3) * 60,
		       i < 3 ? "Folder" : "File.txt", -1, GR_TFTOP);
	}
	GrSync();
	t0 = us();
	for (i = 0; i < n; i++) {
		int k = i % 24 < 12 ? i % 12 : 12 - i % 12;
		a = us();
		GrMoveWindow(files, 51 + 8 * k, 62 + 3 * k);
		GrSync();
		a = us() - a;
		if (a < tmin) tmin = a;
		if (a > tmax) tmax = a;
	}
	total = us() - t0;
	/* whole screen: a full-screen window shown and hidden */
	t0 = us();
	for (i = 0; i < 5; i++) {
		GrUnmapWindow(desk);
		GrSync();
		GrMapWindow(desk);
		GrRaiseWindow(desk);
		GrSync();
	}
	full = (long)((us() - t0) / 10);
	GrLowerWindow(desk);
	menu = GrNewWindowEx(GR_WM_PROPS_NODECORATE, "menu", GR_ROOT_WINDOW_ID,
		0, 480 - 28 - 220, 184, 220, GR_RGB(192, 192, 192));
	GrMapWindow(menu);
	GrSync();
	GrUnmapWindow(menu);
	GrSync();
	for (i = 0; i < 5; i++) {
		a = us();
		GrMapWindow(menu);
		GrRaiseWindow(menu);
		GrSync();
		mo += (long)(us() - a);
		a = us();
		GrUnmapWindow(menu);
		GrSync();
		mc += (long)(us() - a);
	}
	printf("sxwin benchmark (640x480, 16 colours, through the server)\n");
	printf("  Drag (clear): %.1f ms a step\n", total / n / 1000);
	printf("    fastest %.1f, slowest %.1f ms\n", tmin / 1000, tmax / 1000);
	printf("  Whole screen: %.1f ms\n", full / 1000.0);
	printf("  Menu open %.1f, close %.1f ms\n", mo / 5000.0, mc / 5000.0);
	printf("  Steps/second: %.0f\n", total > 0 ? n * 1e6 / total : 0);
	GrDestroyWindow(menu);
	GrDestroyWindow(files);
	GrDestroyWindow(desk);
	GrSync();
	return 0;
}

int main(int argc, char **argv)
{
	GR_EVENT ev;

	if (GrOpen() < 0) {
		fprintf(stderr, "sxwtest: no display server (start sxwin)\n");
		return 1;
	}
	gc = GrNewGC();
	if (argc > 1 && !strcmp(argv[1], "bench"))
		return bench();
	if (argc > 2 && !strcmp(argv[1], "shot")) {
		SxScreenShot(argv[2]);
		return 0;
	}
	if (argc > 3 && !strcmp(argv[1], "click")) {
		int b = argc > 4 ? atoi(argv[4]) : GR_BUTTON_L;
		GrInjectPointerEvent(atoi(argv[2]), atoi(argv[3]), 0, 1);
		GrInjectPointerEvent(atoi(argv[2]), atoi(argv[3]), b, 1);
		GrInjectPointerEvent(atoi(argv[2]), atoi(argv[3]), 0, 1);
		GrSync();
		return 0;
	}
	if (argc > 3 && !strcmp(argv[1], "move")) {
		GrInjectPointerEvent(atoi(argv[2]), atoi(argv[3]),
				     argc > 4 ? atoi(argv[4]) : 0, 1);
		GrSync();
		return 0;
	}
	if (argc > 2 && !strcmp(argv[1], "key")) {
		const char *s = argv[2];
		for (; *s; s++) {
			GrInjectKeyboardEvent(0, (unsigned char)*s, 0, 0, 1);
			GrInjectKeyboardEvent(0, (unsigned char)*s, 0, 0, 0);
		}
		GrSync();
		return 0;
	}
	open_window();
	for (;;) {
		struct tw *t;
		GrGetNextEventTimeout(&ev, 1000);
		switch (ev.type) {
		case GR_EVENT_TYPE_EXPOSURE:
			t = find(ev.exposure.wid);
			if (t && ev.exposure.wid == t->win)
				draw(t);
			else if (t)
				draw_button(t);
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			t = find(ev.button.wid);
			if (t) {
				t->pressed = 1;
				draw_button(t);
			}
			break;
		case GR_EVENT_TYPE_BUTTON_UP:
			t = find(ev.button.wid);
			if (t) {
				t->pressed = 0;
				t->clicks++;
				draw_button(t);
				if (ev.button.x >= 0 && ev.button.x < 80 &&
				    ev.button.y >= 0 && ev.button.y < 24)
					open_window();
			}
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			t = find(ev.keystroke.wid);
			if (t && ev.keystroke.ch >= 32 && ev.keystroke.ch < 127) {
				if (t->nkeys >= (int)sizeof(t->keys) - 1)
					t->nkeys = 0;
				t->keys[t->nkeys++] = ev.keystroke.ch;
				t->keys[t->nkeys] = 0;
				draw(t);
			} else if (t && ev.keystroke.ch == MWKEY_BACKSPACE && t->nkeys) {
				t->keys[--t->nkeys] = 0;
				draw(t);
			}
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			t = find(ev.general.wid);
			if (t) {
				GrDestroyWindow(t->win);
				t->win = t->button = 0;
				if (t == &tws[0])
					return 0;
			}
			break;
		}
	}
	(void)ms;
	return 0;
}
