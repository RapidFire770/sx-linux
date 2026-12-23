/*
 * paint.h - what the parts of Paint (sxpaint) give each other:
 *
 *   sxpaint.c  the window: tools, menus, colours, dialogs
 *   canvas.c   the picture in memory: drawing on it, undo, the piece that
 *              floats above it (a selection, pasted or text), and changes
 *              to all of it (turn, resize, ...)
 *   files.c    reading and writing picture files
 *   deflate.c  packing for PNG
 *   text.c     letters from the fonts in /usr/share/sxread
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef PAINT_H
#define PAINT_H

#include <stddef.h>
#include <stdio.h>

typedef unsigned char uchar;

struct pic {
	int w, h, bpp;			/* bpp: 1 grey, 3 red, green, blue */
	uchar *px;
};
struct pt { int x, y; };

/* ---------- canvas.c ---------- */

extern struct pic P;			/* the picture */
extern int changed;			/* since it was saved */
extern int undo_lost;			/* there was no memory to undo that */

/* memory: NULL (or 0) when the laptop hasn't that much left, rather than
 * the kernel ending some program later */
void *big_alloc(size_t n);
int pic_new(struct pic *p, int w, int h, int bpp);
void pic_free(struct pic *p);
size_t pic_bytes(const struct pic *p);

/* a step that Undo takes back: every change goes between these two */
void step_begin(void);
void step_end(void);
void step_cancel(void);			/* as if it had never begun */
int step_open(void);
int can_undo(void), can_redo(void);
int undo(int redo);			/* 1: the picture's size changed */
void undo_forget(void);
int pic_replace(struct pic *n);		/* n is the picture now; one step */
int pic_set(struct pic *n);		/* another picture; nothing to undo */

/* what was touched since the last time the window showed it */
#define TSH	5			/* tiles of 32 x 32 */
#define TILE	(1 << TSH)
extern uchar *tflag;			/* for each tile */
extern int tiles_x, tiles_y;
#define T_SAVED	1
#define T_DIRTY	2
extern int dx0, dy0, dx1, dy1;		/* all of it is in here; dx0 >= dx1 none */
void touch(int x0, int y0, int x1, int y1);

/* drawing with the colour in ink */
extern uchar ink[3];
extern int only;			/* change only pixels of colour from[] */
extern uchar from[3];
enum { DOT_ROUND, DOT_SQUARE, DOT_SLASH, DOT_BACK };
void dot_set(int kind, int size);
void draw_line(int x0, int y0, int x1, int y1);
void draw_curve(const struct pt *p);	/* 4 points */
void draw_poly(const struct pt *p, int n, int closed);
void fill_poly(const struct pt *p, int n);
void draw_box(int x0, int y0, int x1, int y1, int rx, int ry, int width,
	      const uchar *edge, const uchar *inside);
void spray(int x, int y, int r);
int flood(int x, int y, int tol);
void get_colour(int x, int y, uchar *c);
int is_grey(const uchar *c);
int need_colour(void);			/* make a grey picture a colour one */

/* the piece that floats above the picture */
struct flt {
	int on;
	int x, y;
	int ox, oy;			/* where it was cut out */
	int lifted;			/* cut out in the step that is open */
	int clear;			/* its pixels of colour key don't show */
	uchar key[3];
	struct pic p;
	uchar *mask;			/* 0..255 for each pixel, or NULL: all */
	int text;			/* only a mask, in the colour key; clear = 0:
					 * on a box of colour back */
	uchar back[3];
};
extern struct flt F;
int lift(int x, int y, int w, int h, uchar *mask, const uchar *bg, int copy);
void float_drop(void);			/* it becomes part of the picture */
void float_free(void);
void float_cancel(void);		/* it goes back where it came from */
int float_fit(void);			/* its pixels as the picture's: grey, colour */
/* columns a..b of row y of the picture with the piece on it */
const uchar *seen_row(int y, int a, int b, uchar *tmp);
extern const uchar *look;		/* a brightness being tried, or NULL */
uchar *poly_mask(const struct pt *p, int n, int x, int y, int w, int h);

/* changes to all of a picture; 0: not enough memory */
int pic_crop(const struct pic *s, struct pic *d, int x, int y, int w, int h,
	     const uchar *bg);
int pic_turn(const struct pic *s, struct pic *d, int right);
void pic_flip(struct pic *p, int upside);
int pic_scale(const struct pic *s, struct pic *d, int w, int h, int smooth);
void pic_table(struct pic *p, const uchar *t);
int pic_to(const struct pic *s, struct pic *d, int bpp);
int pic_copy(const struct pic *s, struct pic *d);

/* ---------- files.c ---------- */

enum { T_PNG, T_JPEG, T_BMP, NTYPES };
extern const char *const type_end[NTYPES];
int type_of(const char *name);		/* by its ending, or -1 */
int can_read(const char *name);
/* full: its size in the file, which can be more than there is memory for;
 * grey: read it as a grey one. progress is called now and then and gives 0
 * to stop. 0: err says why, or is empty when it was stopped */
int pic_read(const char *file, struct pic *p, long max, int grey, struct pt *full,
	     char *err, size_t errlen, int (*progress)(int percent));
int pic_write(const char *file, int type, const struct pic *p, char *err, size_t errlen,
	      int (*progress)(int percent));

/* ---------- deflate.c ---------- */

int z_start(void (*out)(const uchar *p, size_t n));
void z_put(const uchar *p, size_t n);
void z_hint(int bpp, long row);		/* where the same bytes are likely */
void z_end(void);

/* ---------- text.c ---------- */

#define TEXT_MAX	1000
enum { NFONTS = 3 };
extern const char *const font_name[NFONTS];
/* the text as a mask; at[i] is where letter i begins (n + 1 of them) and
 * *line how high a line is. NULL: no font, no memory, or too big */
uchar *text_mask(const uchar *s, int n, int font, int size, int bold, int italic,
		 int *w, int *h, struct pt *at, int *line);

#endif
