/*
 * func.h - inside the calculation: values on their way through a formula
 * (calc.c), and how the functions (func.c) get at theirs.
 *
 * A function is called with its arguments' values and puts its own into r.
 * It takes a number with N(a), a text with S(a, &n), and says what is wrong
 * with bad(ERR_...): the first error becomes the result, whatever r is.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef FUNC_H
#define FUNC_H

#include "sheet.h"

enum { V_NONE, V_NUM, V_BOOL, V_STR, V_ERR, V_AREA, V_ARR, V_LIST };

struct item {				/* one cell's worth */
	union {
		double v;
		struct str *s;
		int err;
	};
	int t;				/* V_NONE to V_ERR */
};
struct arr {				/* a table that no cells have */
	int ref, rows, cols;
	struct item v[1];
};
struct list {				/* several areas */
	int ref, n;
	struct { int sheet; struct area a; } v[1];
};
struct val {
	union {
		double v;
		struct str *s;
		int err;
		struct arr *arr;
		struct list *list;
	};
	int t;
	int sheet;
	struct area a;			/* V_AREA */
	int miss;			/* an argument that was left out: f(1,) */
};

struct func {
	const char *name;
	uchar least, most;
	u16 flags;
	void (*fn)(struct val *r, struct val *a, int n);
	char kind;			/* one of func_kind[] */
	const char *args, *help;
};
extern const char func_kind[];		/* "l" ... */
extern const char *const func_kinds[];	/* "Logic" ... */
enum {
	FN_VOLATILE = 1,		/* another result each time */
	FN_ARRAY = 2,			/* its arguments may be whole tables */
	FN_MAP = 4,			/* takes single values: a table's one by one */
	FN_LAZY = 8,			/* calc.c does it: IF and the like */
	FN_MS = 16,			/* the names in files begin with this */
	FN_NEW = 32,
	FN_DATE = 64, FN_TIME = 128, FN_MONEY = 256, FN_PCT = 512
};
extern const struct func funcs[];
extern const int nfuncs;
int func_find(const char *s, int n, int how);
enum { L_IF, L_IFERROR, L_IFNA, L_CHOOSE, L_IFS, L_SWITCH };	/* the first ones */

/* ---- calc.c ---- */

extern int ferr;
extern int at_sheet, at_row, at_col;	/* the formula's cell */
static inline void bad(int err)
{
	if (!ferr)
		ferr = err;
}
double N(struct val *a);
int I(struct val *a);			/* cut off to an integer */
int B(struct val *a);			/* true? */
const char *S(struct val *a, int *n);	/* until the function returns */
void scalar(struct val *a);		/* a single value, whatever it was */
void val_free(struct val *a);
void val_item(struct val *r, const struct item *i);	/* gets the string */
void set_num(struct val *r, double v);
void set_bool(struct val *r, int v);
void set_str(struct val *r, const char *s, int n);
void set_err(struct val *r, int err);
void size_of(struct val *a, int *rows, int *cols);
/* one of its values; the string isn't taken. 0: there is nothing */
int item_at(struct val *a, int row, int col, struct item *i);
/* a table that isn't bigger than what is used of the sheet */
void clip(struct val *a);
struct arr *arr_new(int rows, int cols);
int item_cmp(const struct item *a, const struct item *b);	/* text without case */
int text_cmp(const char *a, int na, const char *b, int nb);

struct walk {				/* over all there is in the arguments */
	struct val *a;
	int n, i, k, row, col, part;
	int direct;			/* it was written in the formula itself */
	struct item it;
	const struct cell *cell;
};
void walk_start(struct walk *w, struct val *a, int n);
int walk(struct walk *w);		/* 0: that was all */

#endif
