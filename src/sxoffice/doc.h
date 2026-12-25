/*
 * doc.h - the Word Processor's document (sxwrite), and what its parts give
 * each other:
 *
 *   doc.c	the document in memory, every change to it, undo
 *   layout.c	lines and pages: where each letter goes
 *   odt.c	reading and writing LibreOffice's .odt
 *   docx.c	reading and writing Word's .docx
 *   show.c	what is to be drawn on a page, for the window and for a PDF
 *   export.c	plain text in and out, and PDF
 *   sxwrite.c	the window
 *
 * A document is a row of paragraphs; a second and a third row are the header
 * and the footer. How letters look (struct look) and how a paragraph stands
 * (struct par) are kept once each and named by a number, so a paragraph is
 * its letters, the runs of letters that look alike, and a number.
 *
 * A table isn't something apart: its paragraphs stand in the same row, one
 * cell after the other, and say which cell they are in. So moving, selecting,
 * finding, copying and undo need to know next to nothing about tables. Every
 * cell has at least one paragraph.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef DOC_H
#define DOC_H

#include "office.h"

/* ---- how letters look ---- */


struct look {
	u16 font;			/* in fonts[] */
	u16 size;			/* half points */
	uchar bold, italic, under, strike;
	uchar script;			/* 1 superscript, 2 subscript */
	uchar zero;
	short space;			/* more between the letters, twips; less */
	int colour, back;		/* red, green, blue, or NO_COLOUR */
	u16 link;			/* in links[], 0 none */
	u16 obj;			/* what an OBJ letter stands for, in objs[] */
};
/* which of them are meant */
enum {
	L_FONT = 1, L_SIZE = 2, L_BOLD = 4, L_ITALIC = 8, L_UNDER = 16,
	L_STRIKE = 32, L_SCRIPT = 64, L_COLOUR = 128, L_BACK = 256, L_LINK = 512,
	L_OBJ = 1024, L_SPACE = 2048, L_ALL = 4095
};

struct font {
	char *name;
	int family;			/* the letters that show it */
};
extern struct font *fonts;
extern int nfonts;
int font_id(const char *name);

extern char **links;
extern int nlinks;
int link_id(const char *url);

/* a picture, or something that is worked out: one letter in the text */
#define OBJ	0xFFFC
#define BREAK	'\n'			/* a new line in the paragraph */
enum { O_PICT, O_PAGE, O_PAGES, O_DATE };
struct obj {
	int kind;
	struct pict *pict;
	int w, h;			/* twips */
	char *text;			/* a date, as it is shown */
};
extern struct obj *objs;
extern int nobjs;
int obj_new(int kind, struct pict *p, int w, int h, const char *text);

/* ---- how a paragraph stands ---- */

enum { A_LEFT, A_CENTRE, A_RIGHT, A_JUSTIFY };
enum { N_NONE, N_BULLET, N_NUMBER };
#define NTABS	8
#define NLEVELS	9

struct par {
	uchar style;			/* in styles[] */
	uchar align;
	uchar list, level, fmt;		/* N_..., 0 to 8, which bullet or number */
#define FMT_ALL	10			/* 1.2.3, and 11: 1.2.3. */
	uchar brk;			/* starts a new page */
	uchar keep;			/* on the page of the next one */
	uchar ntab;
	u16 num;			/* which list: they are counted apart */
	short start;			/* the list's first number, or 0 */
	short left, right, first;	/* twips */
	short before, after;		/* twips */
	short line;			/* percent; below 0: twips, exactly */
	short tab[NTABS];		/* twips from the left margin */
	uchar tabkind[NTABS];		/* 0 left, 1 centre, 2 right, 3 decimal */
	uchar lead[NTABS];		/* 1: dots up to it */
	int back;			/* the ground, or NO_COLOUR */
	uchar rule;			/* 1: a line under it */
	uchar tight;			/* no space to the next one of its style */
	uchar zero[2];
};
enum {
	P_ALIGN = 1, P_LIST = 2, P_LEVEL = 4, P_BREAK = 8, P_KEEP = 16, P_TABS = 32,
	P_LEFT = 64, P_RIGHT = 128, P_FIRST = 256, P_BEFORE = 512, P_AFTER = 1024,
	P_LINE = 2048, P_BACK = 4096, P_STYLE = 8192, P_RULE = 16384,
	P_TIGHT = 32768, P_ALL = 65535
};

/* the pools: the same values give the same number */
int look_id(const struct look *l);
int space_ok(int twips);		/* no more than makes sense between letters */
int par_id(const struct par *p);
extern struct look *looks;
extern struct par *pars;

struct style {
	char *name;			/* as it is shown */
	char *id;			/* in a file */
	struct look l;
	struct par p;
	int next;			/* the paragraph after one of these */
	int head;			/* 1 to 9: a heading's level */
};
/* the first ones are always there */
enum {
	S_NORMAL, S_TITLE, S_SUBTITLE, S_HEAD1, S_HEAD2, S_HEAD3, S_HEAD4,
	S_QUOTE, S_CODE, NSTYLES
};
#define MAXSTYLES 250
extern struct style styles[MAXSTYLES];
extern int nstyles;
int style_id(const char *name);		/* a new one if there is none */
int style_find(const char *name);	/* or -1 */

/* ---- paragraphs ---- */

struct run {
	int n;
	int look;
};
struct line {
	int from;			/* the first letter */
	int page, y;			/* its top; on the page, in PT */
	int h, up;			/* height; from the top to the letters' foot */
	int x, w;			/* where it starts in its column, how wide */
	int gaps;			/* a justified line's spaces, else 0 */
};
struct para {
	int refs;			/* the document, and steps of undo */
	unsigned fresh;			/* the step that made this copy */
	int n, cap;
	u16 *s;
	int nr, rcap;
	struct run *r;
	int par;
	u16 tbl, row, col;		/* the cell it is in; tbl 0: none */
	int count;			/* its number in a list */
	int counted;			/* its par when the lists were counted */
	uchar over[NLEVELS - 1];	/* the numbers above it, for 1.2.3 */
	/* layout.c's */
	int nl, lcap;
	struct line *l;
	int laid;			/* for which width, 0: not */
	int colx, colw;			/* the column: from the text's left edge */
	int had;			/* its lines have places, from before */
	int fpage;			/* the page its page number shows */
};

/* ---- tables ---- */

struct cell {
	uchar cs, rs;			/* columns and rows it covers; 0: covered */
	uchar valign;
	uchar zero;
	int back;
};
struct table {
	int refs;
	unsigned fresh;
	int rows, cols;
	int *width;			/* twips */
	int *least;			/* how high a row is at least, twips */
	struct cell *cell;		/* rows * cols */
	uchar border, align;		/* align: as a paragraph's; then no left */
	int left;			/* twips */
	short padx, pady;		/* from the lines to the text, twips */
	/* layout.c's: each row's place */
	int *page, *y, *h, *endpage;
};
extern struct table **tables;
extern int ntables;			/* 1 to ntables - 1 */
#define CELL(t, r, c)	((t)->cell[(r) * (t)->cols + (c)])
struct table *table_new(int rows, int cols);	/* not in the document yet */
int table_add(struct table *t);

/* ---- the document ---- */

enum { BODY, HEADER, FOOTER, NSTORY };
struct story {
	struct para **p;
	int n, cap;
};
extern struct story story[NSTORY];

struct page {				/* twips */
	int w, h, left, right, top, bottom;
	int head, foot;			/* from the paper's edge */
	int titlepage;			/* none of them on the first page */
	int addgap;			/* a paragraph's space after and the next one's
					 * before are added; else the bigger counts */
};
extern struct page page;

struct pos {
	int p, i;
};
#define POS(a, b)	((struct pos){ (a), (b) })
int pos_cmp(struct pos a, struct pos b);

struct para *para_new(int par, int look);	/* empty */
struct para *para_copy(const struct para *p);	/* without its layout */
void para_free(struct para *p);			/* one reference less */
/* on a paragraph that isn't shared; look -1: as the letter before */
void para_insert(struct para *p, int at, const u16 *s, int n, int look);
void para_add(struct para *p, const char *s, int n, int look);	/* UTF-8, at the end */
void para_delete(struct para *p, int at, int n);
void para_look(struct para *p, int a, int b, int mask, const struct look *l);
int look_at(const struct para *p, int i);	/* a letter's */
int look_before(const struct para *p, int i);	/* what is typed there has it */
int same_cell(const struct para *a, const struct para *b);

/* building a new document: at the end of a story */
void doc_new(void);
void doc_add(int st, struct para *p);
/* the body becomes this text (NULL: none), and Undo begins anew: a slide's text
 * while it is edited */
void doc_text(const struct story *t);
void doc_ready(void);		/* everything is there: mend what doesn't fit */

/* ---- changes, which Undo takes back ---- */

extern int cur;				/* the story that is edited */
#define ST	(story[cur])
extern int doc_changed;			/* since it was saved */

enum { E_OTHER, E_TYPE, E_DELETE, E_BACK, E_LOOK };
/* everything between these two is one step. Steps of the same kind (not
 * E_OTHER) go on in one while edit_stop() isn't called. at: the caret */
void edit_begin(int kind, struct pos at, struct pos mark);
void edit_end(struct pos at, struct pos mark);
void edit_stop(void);
int edit_undo(int redo, struct pos *at, struct pos *mark);	/* 0: nothing */
int can_undo(int redo);
void doc_saved(void);

struct para *own(int i);		/* paragraph i of cur, to be changed */
void put_paras(int at, int nold, struct para **new, int nnew);
struct table *own_table(int id);
void own_page(void);			/* before page is changed */

/* the changes themselves, between edit_begin() and edit_end() */
struct pos ed_insert(struct pos at, const u16 *s, int n, int look);
struct pos ed_split(struct pos at);
struct pos ed_delete(struct pos a, struct pos b);
void ed_look(struct pos a, struct pos b, int mask, const struct look *l);
void ed_par(int a, int b, int mask, const struct par *p);	/* a to b, both */
void ed_style(int a, int b, int style);
struct pos ed_paste(struct pos at, struct para **p, int n);
struct pos ed_table(struct pos at, int rows, int cols, int width);
void ed_table_row(int tbl, int row, int add);	/* add: before row; or take row away */
void ed_table_col(int tbl, int col, int add);
void ed_table_delete(int tbl);
/* the paragraphs of the body that were put there since lay() */
extern int touched_a, touched_b, numbers_new;
/* the first and the last paragraph of a cell, a row (col -1), a table (-1, -1) */
int cell_paras(int tbl, int row, int col, int *a, int *b);

/* a copy of a part of the document */
int copy_paras(struct pos a, struct pos b, struct para ***out);
char *text_of(struct pos a, struct pos b);	/* UTF-8, free() it */

/* ---- layout.c ---- */

extern int npages;
/* Lays out what changed since the last time. Then the paragraphs lay_from to
 * lay_to of the body look different from before (lay_to 0x7fffffff: and all
 * after them); nothing does when lay_from > lay_to. progress may be NULL */
void lay(void (*progress)(int percent));
extern int lay_from, lay_to;
extern unsigned lay_serial;		/* another one when any place changed */
void lay_forget(void);			/* the paper or its margins changed */
int text_wide(void), text_high(void);	/* the room between the margins, PT */
int text_top(void);			/* where it begins on the paper */

/* the x of each letter of a line, from its column's left edge, PT; one more
 * than there are letters. Returns how many letters. */
#define MAXLINE	1000			/* letters in a line, at most */
int line_x(struct para *p, int l, int *x);
int line_len(const struct para *p, int l);	/* with the space at the end */
int obj_text(const struct obj *o, int page, u16 *s);	/* less than 60 letters */
/* the bullet or number, and where it stands: from the column's left edge */
int list_label(const struct para *p, u16 *s, int *x);
/* the line with letter i. end: the place is at a line's end, not at the start
 * of the next one */
int line_of(const struct para *p, int i, int end);
/* the header or the footer, for this page; how high it is, and its top on
 * the paper */
int hf_lay(int st, int page);
/* any text on its own, like a page without an end, this wide; how high it is.
 * edges: with the space above the first paragraph and below the last one */
int text_lay(struct story *s, int wide, int page, int edges);
extern int lay_scale;			/* percent: letters are this much smaller.
					 * It has to be so again when they are drawn */
int hf_top(int st);
/* is there a line under it? Not when the next one has one too. It is in the
 * middle of RULE_GAP, which comes after the letters */
int rule_under(struct story *s, int i);
#define RULE_GAP	(100 * TWIP)
int space_below(struct story *s, int i);	/* after a paragraph, PT */
int table_x(const struct table *t);	/* its left edge, from the text's; PT */
struct face *look_face(const struct look *l, int *size, int *rise);
int look_space(const struct look *l);	/* what comes after each letter, PT */

/* A line in pieces, each of letters that look alike, in the order they stand. */
enum { PC_TEXT, PC_TAB, PC_PICT };
struct piece {
	int kind;
	struct para *p;
	int from;			/* its first letter in p; -1: a list's label */
	int n;
	const u16 *s;			/* not always p's: a page number */
	const int *x;			/* n + 1 of them, from the column's left edge */
	const struct look *look;
	struct face *f;
	int size, rise;			/* of the letters; PT above the line's foot */
	int lead;			/* a tab: dots */
	const struct obj *obj;
};
void line_pieces(struct para *p, int l, void (*f)(const struct piece *q));

/* ---- show.c ---- */

/* Who draws. The places are in PT, from the text's left edge and the top of
 * the text on the page (of the story, for a header) */
struct pencil {
	void (*box)(int x, int y, int w, int h, int rgb);
	void (*rule)(int x0, int y0, int x1, int y1);	/* across or down */
	/* line l of paragraph i of the story; x is its column's left edge */
	void (*line)(struct story *s, int i, int l, int x, int y);
};
/* what stands on this page between the heights y0 and y1 */
void show(int st, int page, int y0, int y1, const struct pencil *d);
/* a table's row on a page; 0: it isn't there */
int row_on(const struct table *t, int r, int page, int *y0, int *y1);

/* ---- files ---- */

int odt_read(const char *path), odt_write(const char *path);
int docx_read(const char *path), docx_write(const char *path);
int txt_read(const char *path), txt_write(const char *path);
int pdf_write(const char *path);
/* pdftext.c: line l of a paragraph; its column's left edge and the line's top on
 * the paper */
void pdf_words(struct para *p, int l, int x, int y);

#endif
