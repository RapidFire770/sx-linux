/*
 * import.h - what the readers of .odt and .docx files have in common: the
 * file's own styles, which build on one another, and putting paragraphs
 * into the document one by one.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef IMPORT_H
#define IMPORT_H

#include "doc.h"

/* A style as it is in the file: only what it says itself. */
struct rough {
	struct rough *next;
	char *name, *shown, *parent;
	char *list;			/* an .odt's list style */
	char *follow;			/* the style of the next paragraph */
	int kind;			/* 'p' paragraph, 't' text, 'l' list, others */
	int own;			/* made for one place, not a named one */
	int lmask, pmask;
	struct look l;
	struct par p;
	int percent;			/* the size, of the parent's */
	int head;			/* a heading's level */
	int caps;			/* all big letters: 1 yes, -1 no */
	int num, level;			/* a .docx's list; num -1: says nothing */
	/* tables, columns, cells */
	int width, left, back, border, valign;
	int padx, pady;			/* + 1; 0: says nothing */
	int done;			/* its number in styles[] + 1 */
};
extern struct rough *roughs;
struct rough *rough_new(int kind, const char *name);
struct rough *rough_find(int kind, const char *name, int own);	/* own 2: any */
void roughs_free(void);
/* what r says goes over l and p, after what its parents say */
void rough_look(const struct rough *r, struct look *l);
void rough_par(const struct rough *r, struct par *p);
int rough_style(struct rough *r);	/* its number in styles[], made if need be */
extern struct rough defaults;		/* for the whole document */

/* lists: how each level of one is counted */
struct level {
	uchar list, fmt;		/* N_..., as in struct par */
	short start, left, first;
	uchar set;
};
struct levels {
	struct levels *next;
	char *name;
	int id;
	struct level v[NLEVELS];
};
extern struct levels *all_levels;
struct levels *levels_new(const char *name, int id);
struct levels *levels_find(const char *name, int id);
int bullet_of(int c);			/* which of ours looks like it */
/* 1, a, i, ... and what is after it; how many levels it shows, as in 1.2.3 */
int number_of(const char *format, const char *after, int levels);

/* where the next paragraph goes */
struct place {
	int story;
	int tbl, row, col;
	int brk;			/* it starts a new page */
};
extern struct place at;
struct para *add_para(const struct par *p, const struct look *l);

/* a table that grows row by row */
void table_begin(int cols, struct place *was);
void table_row(void);
void table_end(struct place *was);

/* footnotes: a number in the text, and the text at the document's end */
#define NOTES	99			/* at.story while one is read */
void note_begin(struct para *in, int look, struct place *was);
void note_end(struct place *was);
void notes_put(void);

int points(const char *s);		/* "0.5in" and so on to twips */
int hex_colour(const char *s);		/* "#rrggbb" or "rrggbb" */

/* writing: which looks and paragraphs a story uses */
int look_unlike(const struct look *a, const struct look *b);	/* L_... */
int par_unlike(const struct par *a, const struct par *b);	/* P_... */
struct pict **picts_used(int *n);	/* in the document; free() it */

#endif
