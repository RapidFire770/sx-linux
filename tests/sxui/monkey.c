/*
 * monkey.c - random clicks, drags, keys and wheel turns for whatever runs
 * under a headless sxwin. After each round of them a picture of the screen
 * must be the same as one after every window has drawn all of itself again:
 * whatever differs was drawn wrong, or not drawn, or left behind.
 *
 *	monkey SEED ROUNDS EVENTS FOLDER [write | sheet | slides]
 *
 * With "write" it types more, and uses the Word Processor's keys; with
 * "sheet" those of the Spreadsheet, with "slides" those of the Presentations.
 *
 * The pictures are FOLDER/a.ppm and b.ppm. Ends with 1 when they differ
 * (and prints what it did in that round), 2 when the program has ended.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "nano-X.h"

static unsigned seed;
static char did[8000];
static int ndid;

static int any(int n)
{
	seed = seed * 1103515245u + 12345u;
	return (int)((seed >> 16) % n);
}

#define NOTE(...) (ndid += snprintf(did + ndid, sizeof(did) - ndid, __VA_ARGS__))

static int writes, sheet, slides;

static void type_text(const char *s)
{
	NOTE("type:%s ", *s == '\r' ? "Enter" : *s == '\t' ? "Tab" : s);
	for (; *s; s++) {
		GrInjectKeyboardEvent(0, *s, 0, 0, 1);
		GrInjectKeyboardEvent(0, *s, 0, 0, 0);
	}
}

static void type_key(int key, int mods)
{
	int code = 0;

	if ((mods & MWKMOD_LCTRL) && key >= 'a' && key <= 'z') {
		code = key == 'h' ? 35 : key == 'i' ? 23 : 0;
		key &= 31;
	}
	NOTE("key:%x,%x,%d ", key, mods, code);
	GrInjectKeyboardEvent(0, key, mods, code, 1);
	GrInjectKeyboardEvent(0, key, mods, code, 0);
}

static void sheet_key(void)
{
	static const int fn[] = {
		MWKEY_F2, MWKEY_F2, MWKEY_F3, MWKEY_F4, MWKEY_F4, MWKEY_F5, MWKEY_F6, MWKEY_F7,
		MWKEY_F9, MWKEY_F11
	};
	static const int go[] = {
		MWKEY_LEFT, MWKEY_RIGHT, MWKEY_UP, MWKEY_DOWN, MWKEY_LEFT, MWKEY_RIGHT,
		MWKEY_UP, MWKEY_DOWN, MWKEY_HOME, MWKEY_END, MWKEY_PAGEUP, MWKEY_PAGEDOWN, ' '
	};
	static const char ctrl[] = "bbiuuzzzzyyxxccvvvvvaddrr;1=-0dfhn";
	static const char *const text[] = {
		"12", "3.5", "-1200.25", "=A1+B2", "=SUM(A1:C5)", "=SUM(", "=IF(A1>3,\"yes\",B1)",
		"January", "a longer text than fits", "50%", "$12.50", "2026-12-24", "13:30",
		"=1/0", "=A1", "=B3*$A$1", "1", "Total", "'007", "=TODAY()", "#", "+"
	};
	int k = any(20);

	if (k < 2)
		type_key(fn[any(10)], 0);
	else if (k < 6)
		type_key(ctrl[any(sizeof(ctrl) - 1)], MWKMOD_LCTRL | (any(8) ? 0 : MWKMOD_LSHIFT));
	else if (k < 9)
		type_key(go[any(13)], (any(2) ? MWKMOD_LCTRL : 0) | (any(2) ? MWKMOD_LSHIFT : 0));
	else if (k < 10)
		type_key('=', MWKMOD_LALT);
	else if (k < 14)
		type_text(any(3) ? "\r" : "\t");
	else
		type_text(text[any(sizeof(text) / sizeof(*text))]);
}

/* the Word Processor's: letters with Ctrl are their control codes, and those
 * of H and I come with the keyboard's number, as from a real one */
static void write_key(void)
{
	static const int fn[] = {
		MWKEY_F2, MWKEY_F3, MWKEY_F4, MWKEY_F5, MWKEY_F6, MWKEY_F11
	};
	static const char ctrl[] = "bbiuuzzzzyyxxccvvvvaflerjk0123=dfhn";
	static const char *const text[] = {
		"The quick brown fox ", "jumps ", "over the lazy dog. ", "- one", "1. first",
		"\"so\" ", "it's... ", "a--b ", "Supercalifragilistic", "\r", "\r", "\t"
	};
	int k = any(10);

	if (k < 1)
		type_key(fn[any(6)], 0);
	else if (k < 5)
		type_key(ctrl[any(sizeof(ctrl) - 1)], MWKMOD_LCTRL);
	else
		type_text(text[any(12)]);
}

/* the Presentations' */
static void slide_key(void)
{
	static const int fn[] = {
		MWKEY_F2, MWKEY_F3, MWKEY_F4, MWKEY_F5, MWKEY_F6, MWKEY_F11
	};
	static const int go[] = {
		MWKEY_LEFT, MWKEY_RIGHT, MWKEY_UP, MWKEY_DOWN, MWKEY_LEFT, MWKEY_RIGHT,
		MWKEY_UP, MWKEY_DOWN, MWKEY_HOME, MWKEY_END, MWKEY_PAGEUP, MWKEY_PAGEDOWN
	};
	static const char ctrl[] = "bbiuuzzzzzzyyyxxccvvvvvvaagdddmmflerjk0=-hn";
	static const char *const text[] = {
		"A title ", "with words ", "- one", "1. two", "\r", "\r", "\t", "\t", "\033",
		"Supercalifragilistic", "it's... ", "50%"
	};
	int k = any(20);

	if (k < 2)
		type_key(fn[any(6)], 0);
	else if (k < 8)
		type_key(ctrl[any(sizeof(ctrl) - 1)], MWKMOD_LCTRL | (any(8) ? 0 : MWKMOD_LSHIFT));
	else if (k < 11)
		type_key(go[any(12)], (any(3) ? 0 : MWKMOD_LCTRL) | (any(3) ? 0 : MWKMOD_LSHIFT));
	else if (k < 12)
		type_key(MWKEY_DELETE, 0);
	else
		type_text(text[any(12)]);
}

static void mouse(int x, int y, int buttons)
{
	GrInjectPointerEvent(x, y, buttons, 1);
}

/* the place of the window with the keyboard */
static void focus_place(int *x, int *y, int *w, int *h)
{
	GR_WINDOW_INFO wi;
	GR_WINDOW_ID id = GrGetFocus();
	int first = 1;

	*x = *y = 0;
	*w = 640;
	*h = 480;
	while (id && id != GR_ROOT_WINDOW_ID) {
		memset(&wi, 0, sizeof(wi));
		GrGetWindowInfo(id, &wi);
		if (!wi.wid)
			return;
		if (first) {
			*w = wi.width;
			*h = wi.height;
			first = 0;
		}
		*x += wi.x;
		*y += wi.y;
		id = wi.parent;
	}
}

static void one_thing(void)
{
	static const int keys[] = {
		9, 9, 13, 27, MWKEY_LEFT, MWKEY_RIGHT, MWKEY_UP, MWKEY_DOWN,
		MWKEY_LEFT, MWKEY_RIGHT, MWKEY_UP, MWKEY_DOWN, MWKEY_HOME,
		MWKEY_END, MWKEY_PAGEUP, MWKEY_PAGEDOWN, 8, MWKEY_DELETE,
		1, 3, 24, 22, 26, 25, 32, 32, MWKEY_F1, MWKEY_F6, MWKEY_F7,
		MWKEY_F10, 15, 19, 14, 'a', 'B', 'z', 0xe9
	};
	int fx, fy, fw, fh, x, y, i, k = any(100);

	focus_place(&fx, &fy, &fw, &fh);
	x = fx + any(fw + 8) - 4;
	y = fy + any(fh + 8) - 4;
	if (!any(20)) {
		x = any(640);
		y = any(480);
	}
	if (k < 35) {
		int b = any(5) ? GR_BUTTON_L : GR_BUTTON_R;

		NOTE("click:%d,%d,%d ", x, y, b);
		mouse(x, y, 0);
		for (i = any(4) ? 1 : 2; i; i--) {
			mouse(x, y, b);
			mouse(x, y, 0);
		}
	} else if (k < 50) {
		int dx = any(200) - 100, dy = any(200) - 100;

		NOTE("drag:%d,%d,%d,%d ", x, y, dx, dy);
		mouse(x, y, 0);
		mouse(x, y, GR_BUTTON_L);
		for (i = 1; i <= 4; i++) {
			mouse(x + dx * i / 4, y + dy * i / 4, GR_BUTTON_L);
			if (!any(3))
				usleep(15000);
		}
		mouse(x + dx, y + dy, 0);
	} else if (k < 58) {
		int b = any(2) ? GR_BUTTON_SCROLLUP : GR_BUTTON_SCROLLDN;

		NOTE("wheel:%d,%d,%d ", x, y, b);
		mouse(x, y, 0);
		for (i = 1 + any(4); i; i--) {
			mouse(x, y, b);
			mouse(x, y, 0);
		}
	} else if (k < 62) {
		NOTE("move:%d,%d ", x, y);
		mouse(x, y, 0);
	} else if (writes && any(3)) {
		if (sheet)
			sheet_key();
		else if (slides)
			slide_key();
		else
			write_key();
	} else {
		int key = keys[any(sizeof(keys) / sizeof(*keys))];
		int mods = (any(4) ? 0 : MWKMOD_LSHIFT) | (any(12) ? 0 : MWKMOD_LALT);

		NOTE("key:%x,%x ", key, mods);
		GrInjectKeyboardEvent(0, key, mods, 0, 1);
		GrInjectKeyboardEvent(0, key, mods, 0, 0);
	}
	GrSync();
	if (!any(3))
		usleep(8000);
}

/* every window that was minimized is wanted back: map all frames */
static void map_frames(void)
{
	GR_WINDOW_INFO wi;
	GR_WINDOW_ID id;

	GrGetWindowInfo(GR_ROOT_WINDOW_ID, &wi);
	for (id = wi.child; id; id = wi.sibling) {
		memset(&wi, 0, sizeof(wi));
		GrGetWindowInfo(id, &wi);
		if (id < 1 << 20)		/* the server's own: a frame */
			GrMapWindow(id);
	}
}

/* clear a window and all in it, and have it drawn again; how many */
static int draw_again(GR_WINDOW_ID id)
{
	GR_WINDOW_INFO wi, ci;
	GR_WINDOW_ID c;
	int n = 0;

	memset(&wi, 0, sizeof(wi));
	GrGetWindowInfo(id, &wi);
	if (!wi.wid)
		return 0;
	if (id != GR_ROOT_WINDOW_ID) {
		GrClearArea(id, 0, 0, 0, 0, GR_TRUE);
		n++;
	}
	for (c = wi.child; c; c = ci.sibling) {
		memset(&ci, 0, sizeof(ci));
		GrGetWindowInfo(c, &ci);
		n += draw_again(c);
	}
	return n;
}

static void shot(const char *folder, const char *name, char *path)
{
	snprintf(path, 300, "%s/%s", folder, name);
	GrSync();
	SxPaintSync();
	SxScreenShot(path);
}

int main(int argc, char **argv)
{
	char a[300], b[300], cmp[700];
	int round, i, n;

	sheet = argc == 6 && !strcmp(argv[5], "sheet");
	slides = argc == 6 && !strcmp(argv[5], "slides");
	writes = sheet || slides || (argc == 6 && !strcmp(argv[5], "write"));
	if (argc != 5 && !writes) {
		fprintf(stderr, "usage: monkey SEED ROUNDS EVENTS FOLDER [write | sheet | slides]\n");
		return 3;
	}
	seed = atoi(argv[1]);
	if (GrOpen() < 0)
		return 3;
	for (round = 0; round < atoi(argv[2]); round++) {
		unsigned was = seed;

		ndid = 0;
		for (i = 0; i < atoi(argv[3]); i++)
			one_thing();
		map_frames();
		usleep(slides ? 1500000 : 900000);	/* the text cursor, tips */
		shot(argv[4], "a.ppm", a);
		n = draw_again(GR_ROOT_WINDOW_ID);
		GrSync();
		usleep(slides ? 1500000 : 300000);	/* their list takes a while */
		shot(argv[4], "b.ppm", b);
		snprintf(cmp, sizeof(cmp), "cmp -s '%s' '%s'", a, b);
		if (n < 2 || system(cmp)) {
			printf("%s in round %d (seed %u): %s\n",
			       n < 2 ? "the program ended" : "drawn wrong",
			       round, was, did);
			return n < 2 ? 2 : 1;
		}
	}
	printf("%d rounds, all drawn right\n", round);
	return 0;
}
