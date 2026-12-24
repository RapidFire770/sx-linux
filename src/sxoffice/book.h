/*
 * book.h - files with sheets: what the readers and writers of .ods, .xlsx
 * and .csv files share (book.c).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef BOOK_H
#define BOOK_H

#include "sheet.h"

/* While a file is read, a formula may name a sheet that comes later:
 * book_sheet() makes it, and load_sheet() finds it there. */
extern int book_loading;
int book_sheet(const char *name, int n);	/* its id */
struct sheet *load_sheet(const char *name);	/* the next one in the file */
void load_name(const char *s, int sheet, struct code *c);	/* takes c */
/* a formula into a cell, with the value that the file has for it */
struct form *load_form(struct sheet *s, struct cell *c, int col, struct code *k);
/* rows from row on are that high: the usual height is found at the end */
void load_rows(int row, int n, int high, int hidden, int set, int style);
void load_done(struct sheet *s);		/* after its last row */

/* a sheet row by row: rows with a cell, or that aren't as usual */
struct rows {
	struct sheet *s;
	int row;
	struct rowat *rat;		/* NULL */
	int *at, k;
};
void rows_start(struct rows *r, struct sheet *s);
int rows_next(struct rows *r);			/* 0: that was all */
struct cell *rows_cell(struct rows *r, int col);	/* NULL */

/* a chart's parts: the series, their names, the names below them */
int chart_series(const struct chart *c);	/* how many */
void chart_one(const struct chart *c, int i, struct area *vals, struct area *name);
int chart_names(const struct chart *c, struct area *a);		/* 0: none */
int chart_colour(int i);			/* of series i, or a pie's piece */
/* and back from a file: areas are put together one by one */
struct chart_parts {
	struct chart *c;
	int n, sheet;			/* -1 */
	struct area names, first;
	int named;
};
void parts_series(struct chart_parts *p, int sheet, const struct area *vals, int has_name);
void parts_end(struct chart_parts *p);

int ods_read(const char *path), ods_write(const char *path);
int xlsx_read(const char *path), xlsx_write(const char *path);
int csv_read(const char *path), csv_write(const char *path);
enum { BF_NONE, BF_ODS, BF_XLSX, BF_CSV, BF_TSV };
int book_kind(const char *path);		/* by its name */
int book_read(const char *path);		/* 0: errno, or 0 for a file that isn't one */
int book_write(const char *path, int kind);

#endif
