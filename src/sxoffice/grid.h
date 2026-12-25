/*
 * grid.h - the Spreadsheet's window, in parts that know each other:
 *
 *   sxsheet.c	the window, its menus, files, the keys and the mouse
 *   gridv.c	the cells on the screen
 *   gedit.c	typing into a cell, the formula line, pointing at cells
 *   gcmds.c	what the commands do to the cells
 *   gbars.c	the tool bar, the side panel, the sheets' tabs, finding
 *   gdialog.c	the dialogs
 *
 * The sheet keeps where the user is: row, col0 is the active cell, which is
 * typed into, and arow, acol the opposite corner of what is selected.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef GRID_H
#define GRID_H

#include "app.h"
#include "sheet.h"

/* ---- sxsheet.c ---- */

void moved(int seen);			/* what is selected is another place;
					 * seen: and it has to be in sight */
void changed(void);			/* a step was made: work it out, show it */
void go(int row, int col);		/* the active cell, nothing else selected */
void select_area(const struct area *a);	/* the active cell is its first one */
void go_sheet(int i);
void selection(struct area *a);		/* in order, with whole merged areas */
void used(struct area *a);		/* the same, but not past the last cell
					 * there is: whole columns are long */
int one_cell(void);			/* only the active one is selected */
/* the block of cells with something in them around the active one, or what
 * is selected; 0: there is nothing */
int block(struct area *a);
void next_cell(int *row, int *col, int dr, int dc);	/* one on, not a hidden one */

/* ---- gridv.c ---- */

extern struct ui *grid;			/* the canvas */
void grid_make(struct ui *in);
struct ui *grid_bar(struct ui *in);	/* its scroll bar sideways */
void grid_uncover(int x, int y, int w, int h);	/* at the next grid_update() */
void grid_new(void);			/* another sheet, or zoom: all of it */
void grid_update(void);			/* it draws what looks different now */
void grid_see(int row, int col);	/* it comes into sight */
void grid_scroll(int rows, int cols);
int grid_page(int cols);		/* how many rows (columns) are in sight */
int grid_zoom(void);
/* the place of a cell (all of a merged one) in the canvas. 0: out of sight */
int grid_place(int row, int col, int *x, int *y, int *w, int *h);
int grid_px(int twips);
enum { Z_NONE, Z_CELL, Z_COLS, Z_ROWS, Z_CORNER, Z_COLEDGE, Z_ROWEDGE, Z_FILL, Z_FILTER,
	Z_CHART, Z_CHARTEDGE };
int grid_at(int x, int y, int *row, int *col);	/* nearest cell; what is there */
extern struct chart *chart_here;	/* that one, after Z_CHART */
extern struct chart *chart_sel;		/* the one that is selected */
/* frames around cells: what a formula being typed takes, the copied ones */
struct frame {
	struct area a;
	int sheet, colour;		/* a sheet's id; one of ui_fill()'s */
	int dots;
};
#define NFRAME	10
extern struct frame frames[NFRAME];
extern int nframes;
/* letters into the canvas, for gedit.c and the charts */
struct ink {
	u16 *bits;			/* rows of whole words */
	u16 *more;			/* after them, the low bits of smooth letters */
	int words, w, h, cap;
	int soft;			/* there are some */
};
void ink_start(struct ink *k, int w, int h);
struct pixfont *grid_font(int family, int style, int size, int dpi);
int ink_text(struct ink *k, struct pixfont *f, const u16 *s, int n, int x, int foot);
void ink_box(struct ink *k, int x, int y, int w, int h, int flip);
void ink_show(struct ink *k, int x, int y, int colour, int back);
void grid_fill(int colour, int x, int y, int w, int h);

/* ---- gedit.c ---- */

struct ui *line_make(struct ui *w);	/* the formula line */
int show_line(int on);			/* -1: is it there? */
extern int editing;			/* a cell is being typed into */
void edit_start(const char *with, int at_end);	/* NULL: with what is there */
int edit_done(void);			/* takes it. 0: it is no formula, go on */
void edit_drop(void);			/* it stays as it was */
int edit_key(int key, int keys);	/* 1: used */
int edit_mouse(const struct ui_mouse *m);	/* 1: it was in there */
int edit_point(int what, int row, int col);	/* cells are pointed at with the
						 * mouse. 0: not now */
void edit_insert(const char *s);
int edit_text(int what);		/* EDT_...: 1: used */
enum { EDT_CUT, EDT_COPY, EDT_PASTE, EDT_ALL };
void edit_draw(void);
extern int box_x, box_y, box_w, box_h;	/* where it stands; w 0: nowhere */
void line_sync(void);			/* it shows the active cell */

/* ---- gcmds.c ---- */

void do_undo(int redo);
void do_copy(int cut), do_paste(int what);
enum { PS_ALL, PS_VALUES, PS_LOOKS, PS_FORMULAS, PS_TURNED };
void copied_forget(void);		/* the frame around it goes */
void clip_drop(void);
void do_clear(int what);		/* CL_... */
enum { CL_TEXT = 1, CL_LOOKS = 2, CL_ALL = 3 };
void set_look(int mask, const struct xf *x);	/* X_...; of what is selected */
void toggle_look(int what);
void set_format(const char *code);
void more_places(int d);
enum { LI_NONE, LI_ALL, LI_BOX, LI_BOTTOM, LI_TOP, LI_LEFT, LI_RIGHT };
void set_lines(int what, int line, int colour);
void do_insert(int cols), do_delete(int cols);
void do_size(int cols, int from, int to, int size);	/* twips; -1: as needed */
void do_hide(int cols, int hide);
void do_merge(int on);
void do_fill(int way);			/* 0 down, 1 right */
void fill_to(const struct area *from, const struct area *to);	/* by the handle */
void do_sum(void);
void do_sort(int down);
int has_head(const struct area *a);	/* its first row is one of names */
struct sort_key {
	int at, down;			/* a column (or row) of the sheet */
};
void sort_area(const struct area *a, const struct sort_key *k, int n, int by_cols, int big);
void do_freeze(int rows, int cols);	/* -1: as it is */
void sheet_double(void);
void do_filter(void);			/* on or off */
void filter_apply(struct sheet *s);
void fit_rows(struct sheet *s, int r0, int r1);	/* as high as they need */
void fit_new(struct sheet *s);	/* from a file that doesn't say how high */
int find_next(const char *s, int back, int big, int formulas);
int replace_one(const char *s, const char *with, int big);
int replace_all(const char *s, const char *with, int big);
void sum_up(char *o, int size);		/* "Sum 12  Average 3": the selected ones */

/* ---- gbars.c ---- */

void bars_make(struct ui *w), panel_make(struct ui *row), find_make(struct ui *col);
void tabs_make(struct ui *in);
void bars_sync(void);			/* they show the active cell's look */
void tabs_sync(void);
int show_tools(int on), show_panel(int on);
void panel_page(int n);
enum { PN_LOOK, PN_FUNCS, PN_CHART };
void find_open(int replace);
int find_close(void);			/* 0: it wasn't open */
void find_again(int back);

/* ---- gdialog.c ---- */

void dlg_format(int page), dlg_sort(void), dlg_filter(int col), dlg_page(void);
void dlg_names(void), dlg_size(int cols), dlg_paste(void), dlg_keys(void);
void dlg_chart(struct chart *c);	/* NULL: a new one */
void dlg_sheet(void);			/* its name */

#endif
