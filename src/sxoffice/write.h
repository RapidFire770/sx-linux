/*
 * write.h - the Word Processor's window, in parts that know each other:
 *
 *   sxwrite.c	the window, its menus, files, the keys and the mouse
 *   wedit.c	what the commands do to the text at the caret
 *   wput.c	and to the document: styles, lists, tables, pictures
 *   wbars.c	the tool bar, the side panel
 *   finder.c	the Find bar
 *   wdialog.c	the dialogs for letters and paragraphs
 *   wpage.c	the other ones
 *
 * The Presentations (slide.h) have wedit.c, finder.c and wdialog.c too, for the
 * text on slides, and functions of their own with the names of wput.c's.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef WRITE_H
#define WRITE_H

#include "app.h"
#include "view.h"

/* ---- sxwrite.c ---- */

void moved(int seen);			/* the caret did, or what is selected; seen:
					 * and it has to be in sight */
void changed(void);			/* the document did, and the caret */
void set_zoom(int percent);		/* 0: as wide as the window */
void edit_story(int st);		/* BODY, HEADER or FOOTER */

/* ---- wedit.c ---- */

extern int typing;			/* the look of what is typed next, or -1 */
int text_on(void);			/* there is a caret; not always among slides */
int selected(struct pos *a, struct pos *b);	/* 0: nothing is */
void paras(int *a, int *b);		/* the ones that are selected, or the caret's */
void put_caret(struct pos p);		/* and nothing is selected */
/* one step of undo that leaves the caret at p */
void finish(struct pos p);
void type(const u16 *s, int n, int kind);
void type_letter(int c);		/* with the corrections that go along */
void type_enter(int keys);
struct pos step(struct pos a, int d, int word);
void clip_forget(void);			/* the document goes */
void rub(int back, int word);		/* Backspace, Delete */
/* the looks of what is selected in this text */
void look_sel_here(struct look *l);
void look_sel(int mask, const struct look *l);
void pars_sel(int mask, const struct par *p);
void plain_sel(void);
void look_mix(struct look *o, int mask, const struct look *l);
void toggle_look(int what);		/* L_BOLD and the like */
void do_undo(int redo);
void do_cut(void), do_copy(void), do_paste(void), do_select_all(void);
int paste_picture(void);		/* 0: there is none in the clipboard */
/* where s stands in p from letter i on, or before it; -1 */
int para_find(const struct para *p, const u16 *s, int n, int i, int back, int big);
int replace_one(const char *s, const char *with, int big);
void words(int *w, int *letters, int *spaces);

/* ---- wput.c ---- */

/* for what the user means: here it is the selection above, among slides maybe
 * all the text of some shapes */
void look_here(struct look *l);
void par_here(struct par *p);
void set_look(int mask, const struct look *l);
void set_pars(int mask, const struct par *p);
void do_plain(void);			/* no special looks */
struct look plain_look(int i);		/* that is this for paragraph i */
void set_style(int s);
void set_list(int kind, int fmt, int start);	/* start 0: goes on, or 1 */
void list_level(int d);			/* or the indent, where there is no list */
int insert_picture(const char *path);
void insert_obj(int kind);
void insert_break(void);		/* a new page */
void table_do(int what);
enum { T_ABOVE, T_BELOW, T_LEFT, T_RIGHT, T_NOROW, T_NOCOL, T_NOTABLE, T_LINES };
int table_here(void);			/* the caret is in this one, or 0 */
void cell_next(int d);
void style_update(void);		/* the caret's style becomes as the text is */
int style_new(const char *name);
/* the next place where s stands after (before) the caret; 1: selected it */
int find_next(const char *s, int back, int big);
int replace_all(const char *s, const char *with, int big);

/* ---- wbars.c ---- */

void bars_make(struct ui *w);		/* the tool bar */
void panel_make(struct ui *row);
void bars_sync(void);			/* they show what is at the caret */
void bars_new(void);			/* another document */
void panel_idle(void);			/* now and then, after changes */
int show_tools(int on), show_panel(int on);	/* -1: is it there? */
void panel_page(int n);
enum { PN_STYLES, PN_HEADINGS, PN_PARAGRAPH, PN_TABLE };

/* ---- finder.c ---- */

void find_make(struct ui *col);
void find_open(int replace);
int find_close(void);			/* 0: it wasn't open */
void find_again(int back);

/* ---- wdialog.c, wpage.c ---- */

void dlg_font(void), dlg_spacing(void), dlg_paragraph(void), dlg_list(void), dlg_page(void);
void dlg_table(void), dlg_picture(void), dlg_link(void), dlg_sign(void);
int picture_here(struct pos *at);	/* the picture that is selected, or 0 */
void dlg_words(void), dlg_keys(void), dlg_cell(void);

#endif
