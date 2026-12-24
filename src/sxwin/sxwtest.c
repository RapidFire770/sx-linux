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
 *   sxwtest remote     reads what the mouse and the keyboard do from its
 *                      input, for the preview on a PC (tools/sdk/sxpreview)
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

/* the server's painting and request time (ms) since the last call,
 * divided by n */
static void server_time(double *st, int n)
{
	long p, q;

	SxServerStats(&p, &q);
	st[0] = p / 1000.0 / n;
	st[1] = q / 1000.0 / n;
}

/* show and hide window w five times; ms for one show or hide */
static double show_hide(GR_WINDOW_ID w)
{
	double t0 = us();
	int i;

	for (i = 0; i < 5; i++) {
		GrUnmapWindow(w);
		SxPaintSync();
		GrMapWindow(w);
		GrRaiseWindow(w);
		SxPaintSync();
	}
	return (us() - t0) / 10 / 1000;
}

/*
 * One run of the measurements: r[0] drag step, r[1] fastest, r[2]
 * slowest, r[3] whole screen, r[4] screen of text, r[5] menu open,
 * r[6] menu close (ms). SxPaintSync makes each wait for the paint.
 * st[k] is the server's painting and request time in r[k] (k 0, 3-6).
 */
static void bench_pass(GR_WINDOW_ID desk, GR_WINDOW_ID tdesk,
		       GR_WINDOW_ID files, GR_WINDOW_ID menu, double *r,
		       double st[7][2])
{
	double t0, a, mo = 0, mc = 0, so[2] = { 0, 0 }, sc[2] = { 0, 0 };
	int i, n = 48;

	r[1] = 1e9;
	r[2] = 0;
	GrRaiseWindow(files);
	SxPaintSync();
	server_time(st[0], 1);
	t0 = us();
	for (i = 0; i < n; i++) {
		int k = i % 24 < 12 ? i % 12 : 12 - i % 12;
		a = us();
		GrMoveWindow(files, 51 + 8 * k, 62 + 3 * k);
		SxPaintSync();
		a = us() - a;
		if (a < r[1]) r[1] = a;
		if (a > r[2]) r[2] = a;
	}
	r[0] = (us() - t0) / n / 1000;
	server_time(st[0], n);
	r[1] /= 1000;
	r[2] /= 1000;
	r[3] = show_hide(desk);		/* one colour */
	server_time(st[3], 10);
	GrLowerWindow(desk);
	r[4] = show_hide(tdesk);	/* lines of text */
	server_time(st[4], 10);
	GrLowerWindow(tdesk);
	SxPaintSync();
	for (i = 0; i < 5; i++) {
		double s[2];
		server_time(s, 1);
		a = us();
		GrMapWindow(menu);
		GrRaiseWindow(menu);
		SxPaintSync();
		mo += us() - a;
		server_time(s, 1);
		so[0] += s[0] / 5;
		so[1] += s[1] / 5;
		a = us();
		GrUnmapWindow(menu);
		SxPaintSync();
		mc += us() - a;
		server_time(s, 1);
		sc[0] += s[0] / 5;
		sc[1] += s[1] / 5;
	}
	r[5] = mo / 5000;
	r[6] = mc / 5000;
	st[5][0] = so[0];
	st[5][1] = so[1];
	st[6][0] = sc[0];
	st[6][1] = sc[1];
}

/*
 * The same measurements as sxdemo bench, through the server, twice:
 * with planes that are the same written in one pass (sxwin's way) and
 * with each plane written by itself, to compare.
 */
static int bench(void)
{
	GR_WINDOW_ID desk, tdesk, files, menu;
	GR_EVENT ev;
	double r[2][7], st[2][7][2];
	int i;

	desk = GrNewWindowEx(GR_WM_PROPS_NODECORATE, "desktop", GR_ROOT_WINDOW_ID,
		0, 0, 640, 480 - 28, GR_RGB(0, 128, 128));
	tdesk = GrNewWindowEx(GR_WM_PROPS_NODECORATE, "text", GR_ROOT_WINDOW_ID,
		0, 0, 640, 480 - 28, GR_RGB(255, 255, 255));
	GrMapWindow(tdesk);
	GrMapWindow(desk);
	files = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, "Files", GR_ROOT_WINDOW_ID,
		48 + 3, 40 + 22, 320 - 6, 224 - 25, GR_RGB(255, 255, 255));
	GrSelectEvents(files, GR_EVENT_MASK_EXPOSURE);
	GrMapWindow(files);
	menu = GrNewWindowEx(GR_WM_PROPS_NODECORATE, "menu", GR_ROOT_WINDOW_ID,
		0, 480 - 28 - 220, 184, 220, GR_RGB(192, 192, 192));
	SxPaintSync();
	while (GrQueueLength())
		GrGetNextEvent(&ev);
	for (i = 0; i < 9; i++) {
		GrSetGCForeground(gc, (i & 1) ? GR_RGB(128, 128, 0) : GR_RGB(0, 0, 128));
		GrFillRect(files, gc, 16 + (i % 3) * 100, 12 + (i / 3) * 60, 32, 28);
		GrSetGCForeground(gc, GR_RGB(0, 0, 0));
		GrText(files, gc, 8 + (i % 3) * 100, 44 + (i / 3) * 60,
		       i < 3 ? "Folder" : "File.txt", -1, GR_TFTOP);
	}
	/* a screen of text, as a terminal or an editor has */
	GrSetGCForeground(gc, GR_RGB(0, 0, 0));
	GrSetGCBackground(gc, GR_RGB(255, 255, 255));
	for (i = 0; i < 34; i++)
		GrText(tdesk, gc, 4, i * 13, "drwxr-xr-x  2 root root  4096 Dec 19 "
		       "01:44 sxwin benchmark text line", -1, GR_TFTOP);
	for (i = 0; i < 2; i++) {
		SxMerge(!i);
		bench_pass(desk, tdesk, files, menu, r[i], st[i]);
	}
	SxMerge(-1);		/* back to the server's own setting */
	printf("sxwin benchmark (640x480, 16 colours, through the server)\n");
	printf("                    sxwin  plane by plane\n");
	printf("  Drag (clear):   %6.1f  %6.1f  ms a step\n", r[0][0], r[1][0]);
	printf("    fastest       %6.1f  %6.1f\n", r[0][1], r[1][1]);
	printf("    slowest       %6.1f  %6.1f\n", r[0][2], r[1][2]);
	printf("  Whole screen:   %6.1f  %6.1f  ms\n", r[0][3], r[1][3]);
	printf("  Screen of text: %6.1f  %6.1f\n", r[0][4], r[1][4]);
	printf("  Menu open:      %6.1f  %6.1f\n", r[0][5], r[1][5]);
	printf("  Menu close:     %6.1f  %6.1f\n", r[0][6], r[1][6]);
	/* what the server spent of it, the rest is the kernel, the round
	 * trips and other programs */
	printf("The first column, of which the server spent (ms):\n");
	printf("                 painting  requests  rest\n");
	{
		static const char *nm[7] = { "Drag step", "", "", "Whole screen",
			"Screen of text", "Menu open", "Menu close" };
		int k;
		for (k = 0; k < 7; k++)
			if (*nm[k])
				printf("  %-15s %6.1f  %8.1f  %6.1f\n", nm[k],
				       st[0][k][0], st[0][k][1],
				       r[0][k] - st[0][k][0] - st[0][k][1]);
	}
	GrDestroyWindow(menu);
	GrDestroyWindow(files);
	GrDestroyWindow(tdesk);
	GrDestroyWindow(desk);
	SxPaintSync();
	return 0;
}

/*
 * One line of input for each thing that happened: "p X Y BUTTONS" (the mouse),
 * "k KEY MODIFIERS [CODE]" (a key pressed and let go; CODE is the keyboard's
 * number for it), "s FILE" (write the screen to FILE, then answer "ok").
 */
static int remote(void)
{
	char line[300], path[260];
	int a, b, c;

	while (fgets(line, sizeof(line), stdin)) {
		if (sscanf(line, "p %d %d %d", &a, &b, &c) == 3) {
			GrInjectPointerEvent(a, b, c, 1);
			GrFlush();
		} else if ((c = 0, sscanf(line, "k %d %d %d", &a, &b, &c)) >= 2) {
			GrInjectKeyboardEvent(0, a, b, c, 1);
			GrInjectKeyboardEvent(0, a, b, c, 0);
			GrFlush();
		} else if (sscanf(line, "s %259[^\n]", path) == 1) {
			SxScreenShot(path);
			puts("ok");
			fflush(stdout);
		}
	}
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
	if (argc > 1 && !strcmp(argv[1], "remote"))
		return remote();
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
