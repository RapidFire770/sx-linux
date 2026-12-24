/*
 * format.h - a number format cut into its pieces: format.c makes them and
 * shows numbers with them, ods.c writes them in LibreOffice's way.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef FORMAT_H
#define FORMAT_H

#include "sheet.h"

enum {
	P_LIT,				/* n bytes at at; none: a space */
	P_INT, P_DEC,			/* a digit's place: n is 0, # or ? */
	P_POINT, P_PCT, P_EXP,		/* n: digits; at: 1 with a + */
	P_GENERAL, P_TEXT,
	P_YEAR, P_MONTH, P_DAY, P_HOUR, P_MIN, P_SEC, P_AMPM, P_TENTH,
	P_HOURS, P_MINS, P_SECS,	/* all of them: [h] */
	P_FRACTION			/* n digits below; at: this number below */
};
struct piece {
	uchar op, n;
	short at;
};
struct sect {
	struct piece *p;
	int n, cap;
	int ni, nd;			/* places before and after the point */
	int commas, thousands;		/* 1,000 and in thousands */
	int pct, exp, am, date, tenths;
	int colour;
	int cond;			/* T_EQ ..., 0: none */
	double than;
};
/* musl's printf() and strtod() need all bits of the coprocessor, which
 * calc_setup() rounds to 53 */
void all_bits(int on);

#endif
