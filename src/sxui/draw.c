/*
 * draw.c - the drawing calls: the small ones that the library's own things
 * are made of (ui__), and the ones for a program's canvas (ui_), which
 * take the canvas's scrolling into account.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <string.h>

#include "ui.h"

GR_COLOR ui__scheme[4] = {
	GR_RGB(0, 0, 128), GR_RGB(255, 255, 255),
	GR_RGB(0, 0, 128), GR_RGB(255, 255, 255),
};

static const GR_COLOR colours[16] = {
	GR_RGB(0, 0, 0), GR_RGB(0, 0, 128), GR_RGB(0, 128, 0),
	GR_RGB(0, 128, 128), GR_RGB(128, 0, 0), GR_RGB(128, 0, 128),
	GR_RGB(128, 128, 0), GR_RGB(192, 192, 192), GR_RGB(128, 128, 128),
	GR_RGB(0, 0, 255), GR_RGB(0, 255, 0), GR_RGB(0, 255, 255),
	GR_RGB(255, 0, 0), GR_RGB(255, 0, 255), GR_RGB(255, 255, 0),
	GR_RGB(255, 255, 255),
};

/* ---- fonts and text ---- */

#define NFONTS	4
static GR_FONT_ID fonts[NFONTS];
static GR_FONT_INFO info[NFONTS];
static int font_now;

void ui__use_font(int font)
{
	static const char *const names[NFONTS] = {
		"System", "SystemFixed", "SystemBold", "Fixed8x16"
	};

	if (font < 0 || font >= NFONTS)
		font = 0;
	if (!fonts[font]) {
		fonts[font] = GrCreateFontEx(names[font], 0, 0, NULL);
		GrGetFontInfo(fonts[font], &info[font]);
	}
	if (font != font_now)
		GrSetGCFont(ui__gc, fonts[font]);
	font_now = font;
}

int ui__font_h(int font)
{
	ui__use_font(font);
	return info[font_now].height;
}

/* of the 256 letters of Latin-1 */
const unsigned char *ui__widths(int font)
{
	ui__use_font(font);
	return info[font_now].widths;
}

/* is it UTF-8? Text that isn't is taken for Latin-1. */
int ui__is_utf8(const char *s, int n)
{
	int i, k, any = 0;

	for (i = 0; i < n; i++) {
		unsigned char c = s[i];

		if (c < 0x80)
			continue;
		any = 1;
		k = c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 :
			c >= 0xF0 && c < 0xF5 ? 3 : 0;
		if (!k || i + k >= n)
			return 0;
		while (k--)
			if (((unsigned char)s[++i] & 0xC0) != 0x80)
				return 0;
	}
	return any;
}

/* the letter at s[*i], as the fonts have it (Latin-1); *i goes to the next */
int ui__letter(const char *s, int *i, int utf8)
{
	unsigned char c = s[(*i)++];

	if (!utf8 || c < 0x80)
		return c;
	if (c < 0xC4)		/* U+0080 to U+00FF */
		return (c & 3) << 6 | (s[(*i)++] & 0x3F);
	while (((unsigned char)s[*i] & 0xC0) == 0x80)
		(*i)++;
	return '?';
}

int ui__after(const char *s, int i)
{
	if (!s[i])
		return i;
	if ((unsigned char)s[i++] >= 0xC2)
		while (((unsigned char)s[i] & 0xC0) == 0x80)
			i++;
	return i;
}

int ui__before(const char *s, int i)
{
	if (i > 0)
		i--;
	while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80 &&
	       (unsigned char)s[i - 1] >= 0x80)
		i--;
	return i;
}

/* how wide n characters (bytes; -1: all) are */
int ui__tw(int font, const char *s, int n)
{
	int i, w = 0, u;

	ui__use_font(font);
	if (n < 0)
		n = strlen(s);
	u = ui__is_utf8(s, n);
	for (i = 0; i < n; )
		w += info[font_now].widths[ui__letter(s, &i, u)];
	return w;
}

/* how many of the n bytes fit in room pixels */
int ui__fit(int font, const char *s, int n, int room)
{
	int i, k, w = 0, u = ui__is_utf8(s, n);

	ui__use_font(font);
	for (i = 0; i < n; i = k) {
		k = i;
		w += info[font_now].widths[ui__letter(s, &k, u)];
		if (w > room)
			break;
	}
	return i;
}

void ui__text(GR_WINDOW_ID wid, GR_COLOR c, int x, int y, const char *s, int n)
{
	if (n < 0)
		n = strlen(s);
	if (!n)
		return;
	GrSetGCForeground(ui__gc, c);
	GrText(wid, ui__gc, x, y, s, n, (ui__is_utf8(s, n) ? GR_TFUTF8 : GR_TFASCII) |
	       GR_TFTOP);
}

/* the text of a thing, grey in relief when it can't be used */
void ui__word(GR_WINDOW_ID wid, struct ui *w, int x, int y, const char *s, int n)
{
	int usable = ui__usable(w);

	ui__use_font(w->font);
	if (!usable)
		ui__text(wid, C_WHITE, x + 1, y + 1, s, n);
	ui__text(wid, usable ? C_BLACK : C_DKGRAY, x, y, s, n);
}

/* ---- shapes ---- */

void ui__fill(GR_WINDOW_ID wid, GR_COLOR c, int x, int y, int w, int h)
{
	if (w <= 0 || h <= 0)
		return;
	GrSetGCForeground(ui__gc, c);
	GrFillRect(wid, ui__gc, x, y, w, h);
}

/* a box one pixel wide: top and left in one colour, bottom and right */
void ui__box(GR_WINDOW_ID wid, int x, int y, int w, int h, GR_COLOR tl, GR_COLOR br)
{
	GrSetGCForeground(ui__gc, tl);
	GrFillRect(wid, ui__gc, x, y, w - 1, 1);
	GrFillRect(wid, ui__gc, x, y, 1, h - 1);
	GrSetGCForeground(ui__gc, br);
	GrFillRect(wid, ui__gc, x, y + h - 1, w, 1);
	GrFillRect(wid, ui__gc, x + w - 1, y, 1, h);
}

/* a button's edge, or a pressed one's */
void ui__raise(GR_WINDOW_ID wid, int x, int y, int w, int h, int down)
{
	if (down) {
		ui__box(wid, x, y, w, h, C_BLACK, C_WHITE);
		ui__box(wid, x + 1, y + 1, w - 2, h - 2, C_DKGRAY, C_FACE);
	} else {
		ui__box(wid, x, y, w, h, C_WHITE, C_BLACK);
		ui__box(wid, x + 1, y + 1, w - 2, h - 2, C_FACE, C_DKGRAY);
	}
}

/* the edge of a box one writes in, or a list */
void ui__sink(GR_WINDOW_ID wid, int x, int y, int w, int h)
{
	ui__box(wid, x, y, w, h, C_DKGRAY, C_WHITE);
	ui__box(wid, x + 1, y + 1, w - 2, h - 2, C_BLACK, C_FACE);
}

/* a dotted box: the keys go here */
void ui__dots(GR_WINDOW_ID wid, int x, int y, int w, int h)
{
	GR_POINT p[256];
	int n = 0, i;

	for (i = 0; i < w && n < 250; i += 2) {
		p[n].x = x + i;
		p[n++].y = y;
		p[n].x = x + i;
		p[n++].y = y + h - 1;
	}
	for (i = 0; i < h && n < 250; i += 2) {
		p[n].x = x;
		p[n++].y = y + i;
		p[n].x = x + w - 1;
		p[n++].y = y + i;
	}
	GrSetGCForeground(ui__gc, C_BLACK);
	GrPoints(wid, ui__gc, n, p);
}

/* a small arrow around cx, cy: 0 up, 1 down, 2 left, 3 right */
void ui__arrow(GR_WINDOW_ID wid, GR_COLOR c, int cx, int cy, int way)
{
	int k;

	GrSetGCForeground(ui__gc, c);
	for (k = 0; k < 4; k++) {
		int d = way & 1 ? 1 - k : k - 2;

		if (way < 2)
			GrFillRect(wid, ui__gc, cx - k, cy + d, 2 * k + 1, 1);
		else
			GrFillRect(wid, ui__gc, cx + d, cy - k, 1, 2 * k + 1);
	}
}

/*
 * A picture of letters, one bitmap for each colour in it. off: only its
 * outline in relief, for something that can't be used.
 */
void ui__art(GR_WINDOW_ID wid, int x, int y, int size, const char *art, int off)
{
	static const char keys[] = "kbgtrmoldBGCRMyw";	/* as colours[] */
	GR_BITMAP bits[64 * 4];
	int c, i, px, py, words = (size + 15) / 16;
	unsigned seen = 0;

	if (size < 1 || size > 64)
		return;
	for (i = 0; i < size * size; i++) {
		const char *k = art[i] == '.' ? NULL : strchr(keys, art[i]);

		if (k && *k)
			seen |= 1u << (k - keys);
	}
	for (c = 0; c < 16; c++) {
		if (!(seen & 1u << c))
			continue;
		/* greyed out: the dark parts only */
		if (off && c != 0 && c != 8 && c != 1 && c != 4)
			continue;
		memset(bits, 0, size * words * sizeof(bits[0]));
		for (py = i = 0; py < size; py++)
			for (px = 0; px < size; px++, i++)
				if (art[i] == keys[c])
					bits[py * words + px / 16] |= 0x8000 >> (px & 15);
		if (off) {
			GrSetGCForeground(ui__gc, C_WHITE);
			GrBitmap(wid, ui__gc, x + 1, y + 1, size, size, bits);
			GrSetGCForeground(ui__gc, C_DKGRAY);
		} else {
			GrSetGCForeground(ui__gc, colours[c]);
		}
		GrBitmap(wid, ui__gc, x, y, size, size, bits);
	}
}

/* ---- the program's ---- */

static GR_COLOR colour(int c)
{
	switch (c) {
	case UI_SELECT:		return C_SEL;
	case UI_SELECT_TEXT:	return C_SELTEXT;
	case UI_TITLE:		return C_CAP;
	case UI_TITLE_TEXT:	return C_CAPTEXT;
	}
	return colours[c & 15];
}

/* c's window, and its place in it */
static GR_WINDOW_ID where(struct ui *c, int *x, int *y)
{
	*x -= ui_scroll_x(c);
	*y -= ui_scroll_y(c);
	return ui_window_id(c);
}

void ui_fill(struct ui *c, int col, int x, int y, int w, int h)
{
	GR_WINDOW_ID wid = where(c, &x, &y);

	ui__fill(wid, colour(col), x, y, w, h);
}

void ui_frame(struct ui *c, int col, int x, int y, int w, int h)
{
	GR_WINDOW_ID wid = where(c, &x, &y);

	ui__box(wid, x, y, w, h, colour(col), colour(col));
}

void ui_line(struct ui *c, int col, int x0, int y0, int x1, int y1)
{
	int dx = x1 - x0, dy = y1 - y0;
	GR_WINDOW_ID wid = where(c, &x0, &y0);

	GrSetGCForeground(ui__gc, colour(col));
	GrLine(wid, ui__gc, x0, y0, x0 + dx, y0 + dy);
}

void ui_disc(struct ui *c, int col, int x, int y, int rx, int ry)
{
	GR_WINDOW_ID wid = where(c, &x, &y);

	GrSetGCForeground(ui__gc, colour(col));
	GrFillEllipse(wid, ui__gc, x, y, rx, ry);
}

void ui_ring(struct ui *c, int col, int x, int y, int rx, int ry)
{
	GR_WINDOW_ID wid = where(c, &x, &y);

	GrSetGCForeground(ui__gc, colour(col));
	GrEllipse(wid, ui__gc, x, y, rx, ry);
}

void ui_print(struct ui *c, int col, int x, int y, const char *s)
{
	GR_WINDOW_ID wid = where(c, &x, &y);

	ui__use_font(c->font);
	ui__text(wid, colour(col), x, y, s, -1);
}

void ui_raised(struct ui *c, int x, int y, int w, int h)
{
	GR_WINDOW_ID wid = where(c, &x, &y);

	ui__raise(wid, x, y, w, h, 0);
}

void ui_sunken(struct ui *c, int x, int y, int w, int h)
{
	GR_WINDOW_ID wid = where(c, &x, &y);

	ui__sink(wid, x, y, w, h);
}

int ui_text_width(struct ui *c, const char *s)
{
	return ui__tw(c->font, s, -1);
}

int ui_text_height(struct ui *c)
{
	return ui__font_h(c->font);
}

void ui_art(struct ui *c, int x, int y, int size, const char *art)
{
	GR_WINDOW_ID wid = where(c, &x, &y);

	ui__art(wid, x, y, size, art, 0);
}

void ui_pixels(struct ui *c, int x, int y, int w, int h, const unsigned char *pix)
{
	GR_WINDOW_ID wid = where(c, &x, &y);

	GrArea(wid, ui__gc, x, y, w, h, (void *)pix, MWPF_PALETTE);
}

unsigned ui_gc(void)
{
	ui__open();
	ui__use_font(0);
	return ui__gc;
}
