/*
 * sheet.h - the Spreadsheet's document, and what its parts are:
 *
 *   cells.c	the sheets and their cells, looks, undo, inserting and moving
 *   format.c	numbers and dates as text, and what a typed text means
 *   formula.c	formulas: from text to code and back, references that move
 *   calc.c	working them out, and what has to be worked out again
 *   func.c	the functions
 *   book.c, ods.c, xlsx.c, csv.c	files, see book.h
 *   chart.c	charts
 *   paper.c	pages, for a PDF
 *
 * and of its window: grid.h.
 *
 * A sheet keeps the cells of a column in one row of 16-byte structs, in
 * order, so an empty cell costs nothing and a full one little. A formula
 * is kept as code whose references are relative to its cell; formulas that
 * were filled down are all the same code then, and it is kept once.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SHEET_H
#define SHEET_H

#include "office.h"

typedef signed char schar;

#define MAXROW	1048576			/* as LibreOffice and Excel */
#define MAXCOL	16384

/* ---- strings ---- */

struct str {
	int ref;
	int n;				/* bytes of UTF-8; a 0 follows */
	struct str *next;		/* in the table, see str_keep() */
	u32 hash;			/* 0: it isn't in it */
	int num;			/* for a file that is written */
	char s[1];
};
struct str *str_new(const char *s, int n);	/* n -1: all */
struct str *str_room(int n);			/* to be filled */
struct str *str_keep(struct str *s);	/* the same one for all cells with it */
static inline struct str *str_get(struct str *s)
{
	s->ref++;
	return s;
}
void str_put(struct str *s);

/* ---- errors ---- */

enum { ERR_NULL = 1, ERR_DIV0, ERR_VALUE, ERR_REF, ERR_NAME, ERR_NUM, ERR_NA,
	ERR_LOOP, NERR };
extern const char *const err_name[NERR];
int err_of(const char *s, int n);	/* 0: no error's name */

/* ---- looks ---- */

enum { H_USUAL, H_LEFT, H_CENTRE, H_RIGHT };
enum { VA_BOTTOM, VA_MIDDLE, VA_TOP };
enum { B_LEFT, B_RIGHT, B_TOP, B_BOTTOM };
enum { LN_NONE, LN_THIN, LN_MEDIUM, LN_THICK, LN_DOTS, LN_DOUBLE };

struct xf {
	int colour, back;
	int lcol[4];			/* the lines' colours */
	uchar line[4];
	u16 fmt;
	uchar font, size;		/* fontnames[], half points */
	uchar bold, italic, under, strike;
	uchar halign, valign, wrap, indent;
};
extern struct xf *xfs;			/* 0 is the usual look */
extern int nxfs;
int xf_id(const struct xf *x);
void xf_usual(const struct xf *x);	/* 0 looks like this */
extern char *fontnames[];
extern int nfontnames;
int font_num(const char *name);		/* adds it */
int xf_family(const struct xf *x);

/* what of a look is changed */
enum { X_COLOUR = 1, X_BACK = 2, X_FMT = 4, X_FONT = 8, X_SIZE = 16, X_BOLD = 32,
	X_ITALIC = 64, X_UNDER = 128, X_STRIKE = 256, X_HALIGN = 512, X_VALIGN = 1024,
	X_WRAP = 2048, X_INDENT = 4096, X_LINES = 8192, X_ALL = 16383 };

/* ---- cells ---- */

enum { C_NONE, C_NUM, C_STR, C_BOOL, C_ERR, C_FORM };

struct form;
struct cell {
	union {
		double v;		/* C_NUM, C_BOOL */
		struct str *s;
		struct form *f;
		int err;
	};
	int row;
	u16 style;
	uchar type;
	uchar pad;
};

struct code;
struct form {				/* a formula, and what came out */
	union {
		double v;
		struct str *s;
		int err;
	};
	struct code *code;
	int row, at;			/* at: in chain[] */
	u16 sheet, col;			/* sheet: its id */
	uchar type;			/* of the result: C_NONE is no text yet */
	uchar state;
	uchar low;			/* calc.c's */
};
enum { FS_DIRTY = 1, FS_BUSY = 2, FS_WAITS = 4, FS_OPEN = 8 };

struct col {
	struct cell *c;
	int n, cap;
	int width;			/* twips */
	u16 style;			/* of its empty cells */
	uchar hidden;
	int x;				/* the window's: where it ends */
};
struct rowat {				/* a row that is not as usual */
	int row, high;			/* twips */
	u16 style;
	uchar hidden;			/* 1 by the user, 2 by the filter */
	uchar set;			/* the user made it that high */
	int y;				/* the window's */
};
struct area {
	int r0, c0, r1, c1;
};

struct chart {
	struct chart *next;
	int id;
	int kind;			/* CH_... */
	int stacked;
	struct area data;
	int data_sheet;			/* id */
	int by_rows;			/* a series is a row */
	int head, side;			/* the first row, column are names */
	char *title;
	int legend;
	int row, col, dx, dy;		/* its corner: twips in a cell */
	int w, h;			/* twips */
};
enum { CH_COLUMN, CH_BAR, CH_LINE, CH_AREA, CH_PIE, CH_XY, NCHART };

struct filter {				/* of a column of sheet.filter */
	int col;
	char *is;			/* what a cell has to show; NULL: all */
};

struct sheet {
	int id;
	char *name;
	struct col *col;		/* up to the last one that is not as usual */
	int ncol, colcap;
	struct rowat *rat;
	int nrat, ratcap;
	int width, high;		/* usual ones, twips */
	struct area *merge;
	int nmerge, mergecap;
	int fr, fc;			/* rows and columns that stay in sight */
	int nogrid, hidden;
	struct area filt;		/* r0 -1: no filter */
	struct filter *crit;
	int ncrit, critcap;
	struct chart *charts;
	/* where the user is */
	int row, col0, arow, acol;	/* the cursor, and the other end */
	int top, left;
	int zoom;
	/* paper */
	int landscape, fit, a4;		/* fit: as wide as one page */
	int print_grid, print_heads;
	struct area print;		/* r0 -1: all of it */
	int places;			/* the window has to work out x and y */
	int coming;			/* a formula names it, it isn't read yet */
};

extern struct sheet **sheets;		/* as the tabs are */
extern int nsheets, now;		/* now: the one in sight */
extern struct sheet **by_id;		/* NULL: it is gone */
extern int nids;
#define SH	sheets[now]

void book_new(void);			/* one empty sheet */
void book_clear(void);			/* no sheet at all, for a file */
extern int book_changed;
struct sheet *sheet_new(const char *name, int at);
int sheet_find(const char *name, int n);	/* its id, -1 */
int sheet_index(int id);
int name_ok(const char *name);			/* for a sheet */

struct cell *cell_at(const struct sheet *s, int row, int col);
struct cell *cell_make(struct sheet *s, int row, int col);	/* for files */
struct col *col_make(struct sheet *s, int col);
struct rowat *row_at(const struct sheet *s, int row);
struct rowat *row_make(struct sheet *s, int row);
int col_first(const struct col *k, int row);	/* the first cell from there on */
int style_at(const struct sheet *s, int row, int col);	/* also of nothing */
int col_width(const struct sheet *s, int col);	/* twips; 0 when hidden */
int row_high(const struct sheet *s, int row);
void extent(const struct sheet *s, int *rows, int *cols);	/* what is used */
void cell_free(struct cell *c);			/* what is in it */
void cell_copy(struct cell *to, const struct cell *from, struct sheet *s, int row, int col);
struct area *merge_at(const struct sheet *s, int row, int col);
/* the value: a formula's result. type is C_...; the string isn't taken */
int value_of(const struct cell *c, double *v, struct str **s, int *err);

/* ---- changes, which can be undone ---- */

void step_begin(const char *what);
void step_end(void);
int step_undo(int redo);		/* 0: there is none */
const char *step_name(int redo);	/* NULL */
void step_forget(void);
void book_saved(void);

/* takes what is in c */
void set_cell(struct sheet *s, int row, int col, struct cell *c);
void set_text(struct sheet *s, int row, int col, const char *text);
void set_style(struct sheet *s, int row, int col, int style);
void set_col(struct sheet *s, int col, int width, int hidden, int style);
void set_row(struct sheet *s, int row, int high, int hidden, int set, int style);
/* rows (or columns) at at: n more, or -n less. 0: there is no room */
int set_shift(struct sheet *s, int cols, int at, int n);
void set_merge(struct sheet *s, const struct area *a, int on);
void set_sheet(struct sheet *s, const char *name, int at, int hidden);
struct sheet *add_sheet(const char *name, int at);
void drop_sheet(struct sheet *s);
void move_area(struct sheet *s, const struct area *a, struct sheet *t, int row, int col);
/* the sheet's own things (freeze, filter, paper): call it before a change */
void keep_sheet(struct sheet *s);
void keep_charts(struct sheet *s);
/* a name for cells (sheet: only there, or -1); takes c, NULL: it goes */
void set_name(const char *name, int sheet, struct code *c);
struct chart *chart_new(struct sheet *s);	/* at its end */
struct chart *chart_copy(const struct chart *c);
void chart_free(struct chart *c);
void area_order(struct area *a);
int in_area(const struct area *a, int row, int col);

/* ---- format.c ---- */

struct nfmt {
	char *code;			/* as Excel writes it */
	struct sect *sect;
	int nsect;
	int kind;
};
enum { K_GENERAL, K_NUMBER, K_MONEY, K_PERCENT, K_DATE, K_TIME, K_DATETIME, K_SCI,
	K_FRACTION, K_TEXT };
extern struct nfmt *fmts;		/* 0 is General */
extern int nfmts;
int fmt_id(const char *code);
/* as text; the length. colour is changed when the format has one */
int fmt_num(int fmt, double v, char *o, int size, int *colour);
int fmt_text(int fmt, const char *s, char *o, int size);
int num_text(double v, int digits, char *o);	/* General, so many digits */
int num_full(double v, char *o);		/* it can be read back exactly */
int num_edit(double v, int fmt, char *o);	/* as it is typed */
/* what a text means: C_NUM with a format of its own (or -1), C_BOOL, C_STR */
int read_input(const char *s, double *v, int *fmt);
int read_num(const char *s, const char *end, double *v);	/* plain: 1.5e3 */
int read_date(const char *s, double *v, int *fmt);
void date_of(double v, int *y, int *m, int *d);
double date_make(int y, int m, int d);
int week_day(double v);			/* 0 Sunday */
double round_to(double v, int places);
double seconds_now(void);		/* the date and time as a number */
/* a cell as it is shown, not looking at its width */
int cell_text(const struct sheet *s, int row, int col, char *o, int size);
/* and as it is edited */
void cell_edit(const struct sheet *s, int row, int col, struct buf *o);
int fmt_places(int fmt);		/* digits after the point, -1: General */
int fmt_with(int fmt, int places);	/* the same one with others */

/* ---- formula.c ---- */

enum {
	T_NUM = 1, T_INT, T_STR, T_TRUE, T_FALSE, T_ERR, T_REF, T_AREA, T_NAME, T_MISS,
	T_ARR, T_FUNC, T_UFUNC,
	T_NEG, T_POS, T_PCT, T_PAREN,
	T_ADD, T_SUB, T_MUL, T_DIV, T_POW, T_CAT, T_EQ, T_NE, T_LT, T_LE, T_GT, T_GE,
	T_RANGE, T_UNION, T_CROSS
};
/* a reference in code: rows and columns relative to the cell, or absolute */
enum { RF_ROW0 = 1, RF_COL0 = 2, RF_ROW1 = 4, RF_COL1 = 8, RF_BAD = 16 };
struct ref {
	u16 sheet;			/* its id, or OWN */
	u16 flags;
	int r0, c0, r1, c1;		/* T_REF has only the first two */
};
#define OWN	0xFFFF
#define REFLEN	(1 + 12)		/* the bytes of T_REF, of T_AREA */
#define AREALEN	(1 + 20)

struct code {
	int ref;
	u32 hash;
	struct code *next;
	int n;
	int flags;
	uchar t[1];
};
enum { CF_VOLATILE = 1, CF_ARRAY = 2, CF_REFS = 4, CF_RAW = 8, CF_NAMES = 16 };

struct name {
	char *name;
	struct code *code;		/* NULL: it is gone */
	int sheet;			/* only there, or -1 */
};
extern struct name *names;
extern int nnames;
int name_find(const char *s, int n, int sheet);
int name_add(const char *s, int n, int sheet, struct code *c);

enum { P_USER, P_ODS, P_XLSX };
/* without the =. NULL: it is no formula; *bad is where it went wrong */
struct code *code_read(const char *s, int n, int how, int sheet, int row, int col, int *bad);
struct code *code_array(struct code *c);	/* {=...}: takes c */
void code_write(const struct code *c, int how, int sheet, int row, int col, struct buf *o);
struct code *code_raw(const char *s);
struct code *code_get(struct code *c);
void code_put(struct code *c);
int tok_len(const uchar *t);			/* of this one, without its parts */
int ref_get(const uchar *t, struct ref *r, int row, int col);	/* absolute; 0: bad */
/* the code when rows or columns come or go, or an area moves; from r0, c0 to
 * r1, c1 is the cell's own move. The same one if nothing changes; *lost: it
 * can't be brought back by the opposite */
struct shift {
	int sheet, cols, at, n;		/* n rows, or an area that moves: */
	const struct area *area;
	int to_sheet, dr, dc;
};
struct code *code_shift(struct code *c, const struct shift *h, int sheet, int r0, int c0,
			int r1, int c1, int *lost);
struct code *code_drop(struct code *c, int sheet);	/* that sheet is gone */
void sheet_quote(const char *name, struct buf *o);	/* 'My sheet' */
void ref_name(char *o, int row, int col, int flags);	/* "$A$1" */
void col_name(char *o, int col);
int read_ref(const char *s, const char *end, int *row, int *col, int *flags);
int read_area(const char *s, struct area *a, int *sheet);	/* "A1:B2" */
struct form *form_new(struct code *c, int sheet, int row, int col);
void form_free(struct form *f);
void form_chain(struct form *f, int on);	/* it takes part, or not */
extern struct form **chain;		/* all formulas; NULL between them */
extern int nchain;

/* ---- calc.c ---- */

void calc_touch(int sheet, int row, int col);	/* its value is another one */
void calc_area(int sheet, const struct area *a);
void calc_all(void);			/* everything is worked out anew */
void calc_now(void);			/* what the touched ones change */
void calc_form(struct form *f);
void calc_clear(void);
extern int calc_busy;
/* a formula's value on its own, for a dialog */
int calc_once(struct code *c, int sheet, int row, int col, double *v, struct str **s, int *err);
void calc_new(void);			/* a file was read: what it had no value for */
int calc_look(const struct code *c, int sheet, int row, int col);	/* a format; 0 */
void calc_setup(void);			/* first of all */

#endif
