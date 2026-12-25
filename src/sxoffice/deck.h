/*
 * deck.h - a presentation (sxshow), and what its parts give each other:
 *
 *	deck.c		the slides in memory, every change to them, undo
 *	geo.c		the outlines of the shapes
 *	designs.c	how new presentations look: the designs and the layouts
 *	scene.c		what is to be drawn for a slide, in which order
 *	surf.c		drawing it as pixels, for the window and the show
 *	deckpdf.c	drawing it as a PDF
 *	plot.c		charts, which are made of shapes
 *	odp.c		reading LibreOffice's .odp; odpw.c writes it
 *	pptx.c		reading PowerPoint's .pptx; pptxw.c writes it
 *
 * A slide is a row of shapes, the first one at the bottom: boxes of many
 * outlines with text in them, lines, pictures, tables. What all slides have
 * in common is on a master, which lies under them and knows how the letters
 * of a title and of the lists look. Text is the Word Processor's (doc.h):
 * the text of a shape is a story of its own.
 *
 * A step of undo is a copy of the row of slides. Slides, shapes, tables and
 * paragraphs are kept once and counted: own_slide() and own_shape() make a
 * copy of one that something else has as well, and only then may it be
 * changed. So a step costs next to nothing, and nothing has to know how to
 * take back what.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef DECK_H
#define DECK_H

#include "doc.h"

/* ---- the ground of a shape, or of a slide ---- */

enum { FL_NONE, FL_PLAIN, FL_BLEND, FL_PICT, FL_AS_MASTER };
struct fill {
	uchar kind;
	uchar round;			/* a blend from the middle outwards */
	short angle;			/* its direction: 0 to the right, 90 down */
	int a, b;			/* red, green, blue */
	struct pict *pict;
	int clear;			/* percent of what is under it that shows */
};

/* ---- outlines (geo.c) ---- */

enum {
	G_RECT, G_ROUND, G_OVAL, G_TRIANGLE, G_RIGHT_TRIANGLE, G_DIAMOND,
	G_PARALLEL, G_TRAPEZOID, G_PENTAGON, G_HEXAGON, G_OCTAGON, G_PLUS,
	G_STAR, G_RIGHT, G_LEFT, G_UP, G_DOWN, G_BOTH, G_CHEVRON, G_SIGN,
	G_SPEECH, G_HEART, G_CLOUD, G_DONUT, G_FREE, NGEO
};
extern const struct geo_name {
	const char *shown;		/* in the menu; NULL: not there */
	const char *odf, *ooxml;	/* in files */
} geo_names[NGEO];
/* An outline of its own (G_FREE): points in a square of PATH x PATH, in one
 * or more pieces. A closed piece is filled. */
#define PATH	20000
struct path {
	int refs;
	int n, cap;
	short *x, *y;
	uchar *start;			/* 1: a piece begins; 2: and it is closed */
};
struct path *path_new(void);
void path_add(struct path *p, int x, int y, int start);
/* a curve from the last point, in short lines */
void path_curve(struct path *p, int x1, int y1, int x2, int y2, int x, int y);
/* part of an ellipse, from the last point; degrees, clockwise from the right */
void path_arc(struct path *p, int rx, int ry, int from, int sweep);
void path_free(struct path *p);

/* the outline of a shape w x h big, adj: how round its corners are and the like */
#define MAXPOINTS	1200
struct outline {
	int n, pieces;
	int x[MAXPOINTS], y[MAXPOINTS];
	int from[60];			/* where each piece begins; one more */
	uchar closed[60];
};
struct shape;
void geo_outline(const struct shape *s, int w, int h, struct outline *o);
/* the room for text in it, from its edges */
void geo_room(const struct shape *s, int w, int h, int *left, int *top, int *right, int *bottom);
int geo_usual(int geo);			/* the usual adj */

/* ---- shapes ---- */

enum { SH_BOX, SH_LINE, SH_PICT, SH_TABLE };
/* what it is for: a title and a body are filled in on a new slide */
enum { R_NONE, R_TITLE, R_SUB, R_BODY, R_NUMBER, R_DATE, R_FOOT };

struct gcell {
	struct story t;
	int back;			/* or NO_COLOUR */
	uchar cs, rs;			/* columns and rows it covers; 0: covered */
	uchar valign;
	short high;			/* of its text, twips: scene.c's */
};
struct grid {
	int refs;
	int rows, cols;
	int *width, *height;		/* twips */
	struct gcell *cell;
	int line;			/* the lines' colour, or NO_COLOUR */
	uchar rows_only;		/* no lines between the columns */
};
#define GCELL(g, r, c)	((g)->cell[(r) * (g)->cols + (c)])

struct shape {
	int refs;
	int id;				/* its copies in older steps have it too */
	uchar kind, geo, role;
	uchar fliph, flipv;
	int x, y, w, h;			/* twips, before it is turned; w, h of a
					 * line: to its end, which flips say */
	int turn;			/* degrees, clockwise */
	int adj;			/* 0 to 50000, of the shorter side */
	struct fill fill;
	int line;			/* its colour, or NO_COLOUR */
	int wide;			/* twips; 0: as thin as can be */
	uchar dash;			/* 1 dots, 2 dashes */
	uchar arrow[2];			/* at its start, at its end */
	/* the text in it; n 0: none */
	struct story t;
	uchar valign;			/* 0 top, 1 middle, 2 bottom */
	uchar shrink;			/* the letters get smaller until it fits */
	uchar grow;			/* the box is as high as its text */
	uchar nowrap;
	short in[4];			/* room at its edges: left, top, right, bottom */
	int scale;			/* text_fit()'s; 0: not known */
	struct pict *pict;
	int cut[4];			/* what isn't shown of it, 1/1000 of its size */
	struct path *path;		/* G_FREE */
	struct grid *grid;
	char *name;			/* may be NULL */
	int link;			/* in links[] */
	int group;			/* those with the same number are one; or 0 */
};

/* how the letters and paragraphs of a list's levels look */
struct level_look {
	struct look l;
	struct par p;
};
struct holder {				/* where a title, a text goes */
	int x, y, w, h;
	uchar valign;
	struct level_look v[5];		/* a title has only the first */
};
struct master {
	int refs;
	int id;
	char *name;
	struct fill back;
	struct shape **s;
	int n, cap;
	struct holder title, body;	/* on most slides */
	struct holder big, sub;		/* on the first one */
	int accent[6];			/* the colours for shapes and charts */
	int text;			/* letters in shapes without a ground */
};

struct slide {
	int refs;
	int id;
	unsigned stamp;			/* another one after each change */
	char *name;
	int master;			/* in deck.m */
	struct fill back;
	uchar bare;			/* without the master's shapes */
	uchar hidden;			/* not in the show */
	struct shape **s;
	int n, cap;
	char *notes;			/* UTF-8, or NULL */
	/* the picture of it in the list */
	uchar *thumb;
	unsigned thumb_of;		/* the stamp when it was made */
};

struct deck {
	struct slide **s;
	int n, cap;
	struct master **m;
	int nm, mcap;
	int w, h;			/* the slides, twips */
};
extern struct deck deck;

/* ---- deck.c ---- */

extern int deck_changed;
void deck_new(void);			/* with nothing in it */
struct shape *shape_new(int kind);
struct shape *shape_copy(const struct shape *s);	/* id 0: give it one */
void shape_free(struct shape *s);
struct grid *grid_new(int rows, int cols);
void grid_free(struct grid *g);
struct slide *slide_new(int master);
struct slide *slide_copy(const struct slide *s);	/* a new one */
void slide_free(struct slide *s);
struct master *master_new(const char *name);
void master_free(struct master *m);
int new_id(void);
void slide_add(struct slide *s, struct shape *q);	/* on top */
void master_add(struct master *m, struct shape *q);
void deck_add(struct slide *s);				/* at the end */
int deck_add_master(struct master *m);
void story_free(struct story *s);
void story_share(struct story *to, const struct story *from);	/* the same paragraphs */
void story_add(struct story *s, struct para *p);

/* A change: deck_step(), then own_...() of what is changed, or the rows below.
 * Steps of the same kind (not 0) in a row are one. */
void deck_step(int kind);
void deck_stop(void);			/* the next one is a new step */
int deck_undo(int redo);		/* 0: nothing */
int deck_can_undo(int redo);
void deck_drop(void);			/* the last step never was */
void deck_saved(void);
struct slide *own_slide(int i);
struct shape *own_shape(int slide, int k);
struct grid *own_grid(struct shape *s);	/* of an own_shape() */
struct master *own_master(int m);
void put_slide(int at, struct slide *s);
void take_slide(int at);
void move_slide(int from, int to);
void put_shape(int slide, int at, struct shape *s);
void take_shape(int slide, int k);
void move_shape(int slide, int from, int to);
int shape_find(int slide, int id);	/* or -1 */
/* the slide that "#page3" or "#its name" means, or -1 */
int link_slide(const char *url);
void deck_size(int w, int h);		/* other slides; what is on them goes along */
void deck_touch(int i);			/* its picture in the list is old */

/* how high its text is (twips), with the room at the edges; and the scale */
int text_fit(struct shape *s, int number);
void text_room(const struct shape *s, int *left, int *top, int *right, int *bottom);
/* the places of a table's rows; how high it is */
int grid_fit(struct grid *g, int number);

/* ---- designs.c ---- */

extern const char *const design_names[];
extern const int ndesigns;
struct master *design_make(int i);
/* no master, only what a file says: black on white, the usual places */
struct master *master_usual(const char *name);
void deck_design(int slide, struct master *m);	/* slide -1: all of them */
enum { LY_TITLE, LY_TEXT, LY_TWO, LY_HEAD, LY_BLANK, NLAYOUT };
extern const char *const layout_names[NLAYOUT];
/* the holder of its k-th shape, and where that is there: x, y, w, h */
const struct holder *layout_place(int layout, const struct master *m, int k, int *at);
struct slide *layout_make(int layout, int master);
int layout_of(const struct slide *s);
/* give the slide another layout; what is written stays */
void layout_set(int slide, int layout);
/* a paragraph of a holder: v is the level */
struct para *holder_para(const struct holder *h, int v);
struct holder *holder_of(const struct slide *l, const struct shape *s);	/* or NULL */
/* its first paragraph, if it has none */
void holder_text(const struct slide *l, struct shape *s);
struct para *plain_para(int master, int filled);	/* for a new shape */

/* ---- scene.c ---- */

/* Who draws. Lengths are PT, from the slide's top left corner. */
struct brush {
	/* the inside of closed pieces; x, y, w, h: the shape's box, for a blend */
	void (*fill)(const struct outline *o, const struct fill *f,
		     int x, int y, int w, int h);
	void (*stroke)(const struct outline *o, int wide, int dash, int rgb);
	/* line l of paragraph p; x is its column's left edge, y its top */
	void (*text)(struct story *s, int p, int l, int x, int y);
	void (*pict)(struct pict *p, int x, int y, int w, int h, const int *cut,
		     int fliph, int flipv);
	/* what is drawn from now on is turned around the middle of this box;
	 * 0: that was all */
	void (*turn)(int degrees, int x, int y, int w, int h);
	/* a holder nobody has written into; may be NULL */
	void (*hint)(const struct shape *s, int x, int y, int w, int h);
};
void scene_slide(int i, const struct brush *b);
void scene_ground(const struct fill *f, const struct brush *b);
void scene_shape(struct shape *s, int number, const struct brush *b);
extern const struct story *scene_open;	/* it is being edited: all of it is shown */
/* the smallest box around it as it is drawn, twips */
void shape_box(const struct shape *s, int *x0, int *y0, int *x1, int *y1);
/* the ends of a line, twips */
void line_ends(const struct shape *s, int *x0, int *y0, int *x1, int *y1);
/* where the text of a shape begins, before it is turned: PT */
void text_place(struct shape *s, int number, int *x, int *y);
/* a cell of a table, twips; and where its text begins, PT */
void cell_box(const struct shape *s, int r, int c, int *x, int *y, int *w, int *h);
void cell_text(const struct shape *s, int r, int c, int *x, int *y);
void turn_point(int degrees, int cx, int cy, int *x, int *y);

/* ---- surf.c ---- */

struct surf {
	uchar *p;			/* a byte a pixel, one of the 16 colours */
	int w, h;
	int x0, y0, x1, y1;		/* only this part is drawn into */
};
struct surf *surf_new(int w, int h);
void surf_free(struct surf *s);
/* what follows goes to s, on which a slide is as wide as s->w */
void surf_use(struct surf *s);
extern const struct brush surf_brush, surf_hints;	/* with the empty holders */
/* the text that shows a selection, and from where to where */
extern const struct story *surf_sel;
extern struct pos surf_a, surf_b;
void surf_frame(int x, int y, int w, int h, int colour, int dots);	/* pixels */
void surf_box(int x, int y, int w, int h, int colour);

/* ---- files ---- */

int odp_read(const char *path), odp_write(const char *path);
int pptx_read(const char *path), pptx_write(const char *path);
int deck_pdf(const char *path);

#endif
