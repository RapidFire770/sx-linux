/*
 * paper.h - the sheets on pages, as a PDF (paper.c).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef PAPER_H
#define PAPER_H

#include "sheet.h"

int paper_write(const char *path);	/* 0: errno */
int paper_pages(void);			/* how many the sheet in sight takes */

#endif
