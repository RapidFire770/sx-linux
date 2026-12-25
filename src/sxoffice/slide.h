/*
 * slide.h - the Presentations' window (sxshow), in parts that know each other:
 *
 *	sxshow.c	the window, its menus, files, the keys
 *	slidev.c	the slide on the screen, and what is drawn over it
 *	smouse.c	the mouse on the slide
 *	stext.c		the text of a shape while it is edited, and finding
 *	sedit.c		what the commands do to shapes, tables and slides
 *	slist.c		the list of slides
 *	sbars.c		the tool bar and the side panel
 *	sdialog.c	the dialogs
 *	present.c	the show
 *
 * The text of one shape (or of one cell of a table) at a time is the
 * document of the Word Processor's text commands (wedit.c, write.h): it
 * stands in story[BODY], the shape shares it, and while the caret is in it
 * Undo takes back what was typed. When the caret leaves, all of that is one
 * step among those of the presentation (deck.c).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SLIDE_H
#define SLIDE_H

#include "write.h"
#include "place.h"
#include "deck.h"
#include "plot.h"

extern int sl;				/* the slide in sight */
#define SL	(deck.s[sl])

/* ---- sxshow.c ---- */

void go_slide(int i);			/* that one comes into sight */
void all_new(void);			/* anything may have changed: slides too */
void changed_deck(void);		/* after a command: the slide in sight did */
void ask_picture(void);

/* ---- slidev.c ---- */

void slide_make(struct ui *in);		/* view: the canvas */
void slide_new_view(void);		/* another size, another presentation */
void slide_refresh(void);		/* draws what looks different now */
int slide_wide(void), slide_high(void);	/* pixels */
/* between pixels of the canvas and twips of the slide */
int to_x(int px), to_y(int px), from_x(int twips), from_y(int twips);
void slide_see(int x0, int y0, int x1, int y1);	/* twips: comes into sight */
void zoom_step(int d);
/* lines over the slide while the mouse drags something: twips, closed ones */
#define MAXGHOSTS	24
extern struct ghost {
	int x[4], y[4], n;		/* 2: a line, 4: a box */
} ghosts[MAXGHOSTS];
extern int nghosts;
#define HANDLE	4			/* pixels from its middle to its edge */
#define TURN_AT	18			/* the round one stands so far above */
enum { H_NONE = -1, H_NW, H_N, H_NE, H_E, H_SE, H_S, H_SW, H_W, H_TURN, NHANDLES };
/* where the handles of a shape are, pixels of the canvas; 0: it has not this one */
int handle_at(const struct shape *s, int h, int *x, int *y);

/* ---- stext.c ---- */

int text_on(void);			/* the caret is in a text */
/* open the text of the k-th shape, or of its cell r, c */
void text_open(int k, int r, int c);
void text_close(void);			/* the caret leaves it */
void text_goes_on(void);		/* what is typed belongs to the last step */
void text_pause(void), text_resume(void);	/* closed for a while */
int text_shape(void);			/* the shape it is in; -1 */
int text_cell(int *r, int *c);		/* 0: it is no table */
const struct story *text_story(void);	/* the shape's; it is drawn as open */
/* the caret's line in the canvas, or 0 */
int text_beam(int *x0, int *y0, int *x1, int *y1);
struct pos text_at(int x, int y, int *end);	/* pixels of the canvas */
int text_under(int k, int x, int y);	/* are there letters of that shape? */
void text_word(struct pos p, struct pos *a, struct pos *b);
int text_key(int key, int keys);
int has_text(const struct shape *s);
int may_text(const struct shape *s);

/* ---- sedit.c ---- */

#define MAXPICKS	500
extern int picks[MAXPICKS], npicks;	/* the numbers of the shapes that are selected */
void pick_none(void);
void pick(int id, int more);		/* and those of its group; more: also */
void pick_not(int id);
int is_picked(int id);
int pick_one(void);			/* its place on the slide if it is one, or -1 */
void pick_all(void);
void pick_next(int d);
void pick_check(void);			/* those that are gone, after Undo */
struct shape *pick_first(void);		/* or NULL */
/* f does something to each of them, in one step */
void each_pick(int kind, void (*f)(struct shape *s));

void add_shape(struct shape *s);	/* on top, selected */
struct shape *new_box(int geo);
void insert_text(int x, int y, int w);	/* a box, with the caret in it */
void insert_table(int rows, int cols);
void insert_chart(const struct plot *p);
void do_delete(void), do_duplicate(void);
void do_order(int how);			/* 2 to the front, 1 up, -1 down, -2 to the back */
void do_group(int on);
enum { AL_LEFT, AL_MIDDLE, AL_RIGHT, AL_TOP, AL_CENTRE, AL_BOTTOM, AL_ACROSS, AL_DOWN };
void do_align(int how);
void do_flip(int down);
void do_turn(int degrees);
void do_move(int dx, int dy);
void set_fill(int rgb), set_line(int rgb);	/* or NO_COLOUR */
void set_width(int twips), set_dash(int dash), set_arrows(int which);
void set_valign(int v);
void shape_place(struct shape *s, int x, int y, int w, int h);	/* a table's cells too */
int can_paste(void);
void shapes_copy(int cut), shapes_paste(void);
void shapes_forget(void);
/* tables: at the caret, or the one that is selected */
void grid_do(int what);			/* write.h's T_... */
void grid_anchor(const struct grid *g, int *r, int *c);	/* what covers that place */
void grid_merge(void);
void grid_colour(int rgb);
struct shape *grid_here(int *k);	/* or NULL */
/* slides */
void do_slide_new(int layout);		/* -1: as the one before */
void do_slide_copy(void), do_slide_delete(void), do_slide_hide(void);
void do_slide_move(int to);
void slide_clip(int cut), slide_paste(void);
int slide_clipped(void);
void do_layout(int layout);
void do_design(int i, int all);
void do_back(const struct fill *f, int all);

/* ---- smouse.c ---- */

void slide_mouse(struct ui *w, const struct ui_mouse *m);
/* the next press or drag on the slide makes one of these; geo -1: a text, -2: a
 * line, -3: with an arrow */
void draw_next(int geo);
int drawing_next(void);
void draw_here(void);			/* in the middle, for the keyboard */
void mouse_stop(void);			/* what is being dragged stays as it was */
extern struct pos word0, word1;

/* ---- slist.c ---- */

void list_make(struct ui *in);
int show_list(int on);
void list_sync(void);			/* slides came, went, moved, changed */
void list_see(void);			/* the slide in sight is another one */
int list_has_keys(void);		/* Copy, Delete and so on are for slides */
extern struct ui_item m_slides[];	/* its menu, sxshow.c's */

/* ---- sbars.c ---- */

void notes_sync(void);			/* they are those of the slide in sight */
extern struct ui_item shape_items[], layout_items[];
enum { PS_SHAPE, PS_SLIDE, PS_NOTES };

/* ---- sdialog.c ---- */

void dlg_size(void), dlg_grid(void), dlg_chart(void), dlg_back(void), dlg_shape_link(void);
void dlg_shapes(void), dlg_show_keys(void);

/* ---- present.c ---- */

void present(int from);			/* comes back when the show is over */

#endif
