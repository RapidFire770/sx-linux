/*
 * parts.c - pieces of tool bars and dialogs that the Office programs share:
 * lengths, which the user writes in inches or centimetres, and colours.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nano-X.h"
#include "app.h"

/* ---------- letters on the screen ---------- */

static GR_COLOR rgb(int c)
{
	int v = rgb_of[c & 15];

	return GR_RGB(v >> 16, v >> 8 & 255, v & 255);
}

void letters_show(unsigned long win, int x, int y, int w, int h, unsigned short *bits,
		  unsigned short *more, int fg, int bg, int solid)
{
	GR_GC_ID gc = ui_gc();
	int i, n = ((w + 15) >> 4) * h;

	GrSetGCForeground(gc, rgb(fg));
	GrSetGCUseBackground(gc, solid);
	if (solid)
		GrSetGCBackground(gc, rgb(bg));
	GrBitmap(win, gc, x, y, w, h, bits);
	GrSetGCUseBackground(gc, GR_FALSE);	/* it is the library's GC */
	if (!more)
		return;
	if (solid && !fg && bg == 15) {
		/*
		 * Black on white, nearly everything there is: the two darker
		 * steps are black now, and the bit that makes grey of black
		 * and light grey of white is turned round along the edges. So
		 * it takes two pictures instead of three.
		 */
		for (i = 0; i < n; i++)
			more[i] ^= bits[i];
		GrSetGCMode(gc, GR_MODE_XOR);
		GrSetGCForeground(gc, rgb(8));
		GrBitmap(win, gc, x, y, w, h, more);
		GrSetGCMode(gc, GR_MODE_COPY);
		return;
	}
	for (i = 0; i < n; i++) {
		int v = bits[i];

		bits[i] = v & ~more[i];
		more[i] &= ~v;
	}
	if (step_of(fg, bg, 2) != fg) {
		GrSetGCForeground(gc, rgb(step_of(fg, bg, 2)));
		GrBitmap(win, gc, x, y, w, h, bits);
	}
	if (step_of(fg, bg, 1) != bg) {
		GrSetGCForeground(gc, rgb(step_of(fg, bg, 1)));
		GrBitmap(win, gc, x, y, w, h, more);
	}
}

/* ---------- lengths ---------- */

int metric;

/* "0.5", or "1.2 cm", "0.5 in", "12 pt" whatever the setting is */
int length(const char *s)
{
	int sign = 1, v = 0, k = 1000, any = 0;

	while (*s == ' ')
		s++;
	if (*s == '-') {
		sign = -1;
		s++;
	}
	for (; *s >= '0' && *s <= '9' && v < 100000; s++, any = 1)
		v = v * 10 + *s - '0';
	v *= 1000;
	if (*s == '.' || *s == ',')
		for (s++; *s >= '0' && *s <= '9'; s++, any = 1)
			v += (k /= 10) * (*s - '0');
	while (*s == ' ')
		s++;
	if (!any || v > 100000)
		return -9999;
	/* v is in thousandths */
	if (!strcmp(s, "cm") || (!*s && metric))
		return sign * (int)((v * 1440LL + 1270) / 2540);
	if (!strcmp(s, "mm"))
		return sign * (int)((v * 1440LL + 12700) / 25400);
	if (!strcmp(s, "pt"))
		return sign * v / 50;
	if (!*s || !strcmp(s, "in") || !strcmp(s, "\""))
		return sign * (int)((v * 1440LL + 500) / 1000);
	return -9999;
}

const char *length_of(int t)
{
	static char o[4][16];
	static int k;
	int v = abs(t);

	k = (k + 1) & 3;
	v = metric ? (v * 254 + 720) / 1440 : (v * 100 + 720) / 1440;
	snprintf(o[k], sizeof(o[k]), "%s%d.%02d", t < 0 && v ? "-" : "", v / 100, v % 100);
	return o[k];
}

static const char *unit(void)
{
	return metric ? "cm" : "in";
}

struct ui *asked(struct ui *grid, const char *s, int twips)
{
	struct ui *f, *r;

	ui_label(grid, s);
	r = ui_row(grid);
	ui_gaps(r, 0, 4);
	f = ui_field(r, length_of(twips), 10, NULL);
	ui_width(f, 60);
	ui_label(r, unit());
	return f;
}

/* what is in it; as it was if it can't be read */
int answer(struct ui *f, int was, int least, int most)
{
	int v = length(ui_text(f));

	if (v == -9999 || !strcmp(ui_text(f), length_of(was)))
		return was;
	return v < least ? least : v > most ? most : v;
}

static const char colours16[] = "Black|Navy|Green|Teal|Maroon|Purple|Olive|Light grey|"
	"Grey|Blue|Lime|Cyan|Red|Magenta|Yellow|White";

struct ui *colour_choice(struct ui *in, const char *none, int rgb)
{
	char s[200];

	snprintf(s, sizeof(s), "%s|%s", none, colours16);
	return ui_choice(in, s, rgb == NO_COLOUR ? 0 : colour_of(rgb) + 1, NULL);
}

struct ui *colour_box(struct ui *in, const char *none, ui_fn taken)
{
	char s[200];

	snprintf(s, sizeof(s), "%s|%s", none, colours16);
	return ui_choice(in, s, 0, taken);
}

int colour_answer(struct ui *c, int was)
{
	int v = ui_value(c);

	if (v == (was == NO_COLOUR ? 0 : colour_of(was) + 1))
		return was;			/* maybe not one of the 16 */
	return v < 1 ? NO_COLOUR : rgb_of[v - 1];
}

/* ---------- a menu of colours ---------- */

static void (*take_it)(int rgb);
static struct ui_item colours[18];
static char swatch[16][16 * 16 + 1];
static const char *const colour_name[16] = {
	"Black", "Navy", "Green", "Teal", "Maroon", "Purple", "Olive", "Light grey",
	"Grey", "Blue", "Lime", "Cyan", "Red", "Magenta", "Yellow", "White"
};

static void take_colour(int c)
{
	take_it(c < 0 ? NO_COLOUR : rgb_of[c]);
}

/* a menu's functions don't say which item it was */
static void col_none(struct ui *w) { (void)w; take_colour(-1); }
#define COL(n)	static void col_##n(struct ui *w) { (void)w; take_colour(n); }
COL(0) COL(1) COL(2) COL(3) COL(4) COL(5) COL(6) COL(7)
COL(8) COL(9) COL(10) COL(11) COL(12) COL(13) COL(14) COL(15)
static const ui_fn col_fn[16] = {
	col_0, col_1, col_2, col_3, col_4, col_5, col_6, col_7,
	col_8, col_9, col_10, col_11, col_12, col_13, col_14, col_15
};

void pick_colour(struct ui *under, const char *none, void (*take)(int rgb))
{
	static const char letter[] = "kbgtrmoldBGCRMyw";
	int i, k;

	take_it = take;
	colours[0].label = none;
	colours[0].fn = col_none;
	for (i = 0; i < 16; i++) {
		for (k = 0; k < 256; k++) {
			int x = k & 15, y = k >> 4;

			swatch[i][k] = x < 1 || x > 14 || y < 2 || y > 13 ? '.' :
				x == 1 || x == 14 || y == 2 || y == 13 ? 'k' : letter[i];
		}
		colours[i + 1].label = colour_name[i];
		colours[i + 1].fn = col_fn[i];
		colours[i + 1].art = swatch[i];
	}
	ui_drop(under, colours);
}

/* ---------- choices ---------- */

/* the row of a choice with this text, which is added if there is none */
void choose(struct ui *w, const char *s, int by_number)
{
	int i, n = ui_count(w);

	if (!strcmp(ui_text(w), s))
		return;
	for (i = 0; i < n; i++)
		if (!strcmp(ui_row_text(w, i), s))
			break;
	if (i == n) {
		for (i = 0; by_number && i < n && atof(ui_row_text(w, i)) < atof(s); i++)
			;
		if (by_number && i < n)
			ui_insert(w, i, s);
		else
			i = ui_add(w, s);
	}
	ui_set_value(w, i);
}
