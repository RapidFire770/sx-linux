/*
 * view.h - the document on the screen (view.c): a canvas that shows the pages
 * at some size, the caret and what is selected, and only draws what changed.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef VIEW_H
#define VIEW_H

#include "../sxui/sxui.h"
#include "doc.h"

extern struct ui *view;			/* the canvas */
extern struct pos caret, mark;		/* what is between them is selected */
extern int caret_end;			/* it is at a line's end, not at the start
					 * of the next one */
extern int view_paper;			/* whole pages with their margins */
extern int view_zoom;			/* percent; 0: as wide as the window */
extern int view_scale;			/* what it is now, percent */

struct ui *view_make(struct ui *in);
void view_new(void);			/* another document, or another zoom */
void view_update(void);			/* it was changed, or the caret moved */
void view_caret(void);			/* the caret comes into sight */
int view_page(void);			/* the caret is on this one, from 0 */
/* where the caret is in the canvas's picture */
void view_place(int *x, int *y, int *h);
struct pos view_at(int x, int y, int *end);	/* what is there */
struct pos view_line(int i, int l, int x, int *end);	/* in line l of paragraph i */
int view_high(void);			/* how much of it is in sight */
/* a picture that x, y is on: its letter, or p -1 */
struct pos view_pict(int x, int y);

#endif
