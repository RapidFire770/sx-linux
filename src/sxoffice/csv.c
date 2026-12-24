/*
 * csv.c - tables as plain text: values with commas, semicolons or tabs
 * between them.
 *
 * Nothing in such a file says how it is written, so the first lines are
 * looked at: the sign that they have the same number of is the one between
 * the values. Letters are UTF-8, or else Latin-1.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "book.h"

/* how many values the first lines have with that sign: more is better, the
 * same in each line is best */
static int score(const uchar *p, const uchar *end, int sign)
{
	int lines = 0, first = -1, n = 0, same = 0, quoted = 0;

	for (; p < end && lines < 20; p++) {
		if (*p == '"')
			quoted ^= 1;
		else if (quoted)
			continue;
		else if (*p == sign)
			n++;
		else if (*p == '\n') {
			if (first < 0)
				first = n;
			same += n && n == first;
			lines++;
			n = 0;
		}
	}
	if (!lines && n)
		return n;
	return same * 100 / (lines ? lines : 1) + (first > 0);
}

static int utf8(const uchar *p, const uchar *end)
{
	for (; p < end; p++) {
		int n = *p < 0x80 ? 0 : *p >= 0xC2 && *p < 0xE0 ? 1 : *p >= 0xE0 && *p < 0xF0 ? 2 :
			*p >= 0xF0 && *p < 0xF5 ? 3 : -1;

		if (n < 0 || p + n >= end + (n == 0))
			return 0;
		while (n--)
			if ((*++p & 0xC0) != 0x80)
				return 0;
	}
	return 1;
}

/* takes what is in b */
static void put(struct sheet *s, int row, int col, struct buf *b, int quoted)
{
	double v;
	int fmt = -1, type;
	struct cell *c;

	if (!b->n || col >= MAXCOL)
		return;
	type = quoted ? C_STR : read_input(b->s, &v, &fmt);
	c = cell_make(s, row, col);
	c->type = type;
	if (type == C_STR) {
		c->s = str_keep(str_new(b->s, b->n));
	} else {
		c->v = v;
		if (fmt > 0) {
			struct xf x;

			memcpy(&x, &xfs[0], sizeof(x));
			x.fmt = fmt;
			c->style = xf_id(&x);
		}
	}
	b->n = 0;
}

int csv_read(const char *path)
{
	static const char signs[] = ",;\t|";
	size_t n;
	const uchar *file = map_file(path, &n), *p = file, *end;
	struct buf b = { 0 };
	struct sheet *s;
	const char *name, *dot;
	int i, best = 0, sign = ',', row = 0, col = 0, quoted = 0, was = 0, u8;
	char *t;

	if (!file) {
		if (errno)
			return 0;		/* and not an empty one */
		n = 0;
	}
	end = file ? file + n : NULL;
	if (n && memchr(file, 0, n < 4096 ? n : 4096)) {
		unmap_file(file, n);
		errno = 0;
		return 0;			/* that is no text */
	}
	name = strrchr(path, '/');
	name = name ? name + 1 : path;
	dot = strrchr(name, '.');
	t = xalloc(strlen(name) + 1);
	memcpy(t, name, dot && dot > name ? dot - name : (long)strlen(name));
	if (strlen(t) > 31)
		t[31] = 0;
	s = load_sheet(name_ok(t) ? t : "Sheet1");
	free(t);
	if (n >= 3 && !memcmp(p, "\xEF\xBB\xBF", 3))
		p += 3;
	if (n >= 5 && !memcmp(p, "sep=", 4)) {	/* Excel says it like that */
		sign = p[4];
		while (p < end && *p++ != '\n')
			;
	} else {
		for (i = 0; signs[i]; i++) {
			int k = score(p, end, signs[i]);

			if (k > best) {
				best = k;
				sign = signs[i];
			}
		}
	}
	u8 = utf8(p, end);
	for (; p < end && row < MAXROW; p++) {
		if (*p == '"' && (quoted || !b.n)) {
			if (quoted && p + 1 < end && p[1] == '"') {
				buf_add(&b, "\"", 1);
				p++;
			} else {
				quoted ^= 1;
				was = 1;
			}
		} else if (!quoted && (*p == sign || *p == '\n' || *p == '\r')) {
			put(s, row, col++, &b, was);
			was = 0;
			if (*p == sign)
				continue;
			if (*p == '\r' && p + 1 < end && p[1] == '\n')
				p++;
			row++;
			col = 0;
		} else if (*p == '\r') {
			;
		} else if (u8 || *p < 0x80) {
			buf_add(&b, (const char *)p, 1);
		} else {
			char o[4];

			buf_add(&b, o, u8_put(o, *p));
		}
	}
	if (row < MAXROW)
		put(s, row, col, &b, was);
	else if (p < end)
		lose("lines after the first 1,048,576");
	buf_free(&b);
	unmap_file(file, n);
	return 1;
}

/* what is seen of the sheet in sight */
int csv_write(const char *path)
{
	const char *tmp = safe_open(path);
	FILE *f = tmp ? fopen(tmp, "w") : NULL;
	struct sheet *s = SH;
	struct rows r;
	int sign = book_kind(path) == BF_TSV ? '\t' : ',', rows, cols, row = 0, col, ok;
	struct buf b = { 0 };

	if (!f)
		return 0;
	extent(s, &rows, &cols);
	rows_start(&r, s);
	while (rows_next(&r)) {
		int last = -1;

		if (r.row >= rows)
			continue;
		for (; row < r.row; row++)
			putc('\n', f);
		row++;
		for (col = 0; col < cols; col++) {
			struct cell *c = col < s->ncol ? rows_cell(&r, col) : NULL;
			char t[400];
			double v;
			struct str *str = NULL;
			int err, type = c ? value_of(c, &v, &str, &err) : C_NONE;
			const char *q;

			if (type == C_NONE)
				continue;
			if (type == C_STR) {
				q = str->s;
			} else {
				cell_text(s, r.row, col, t, sizeof(t));
				q = t;
			}
			for (; last < col; last++)
				if (last >= 0)
					putc(sign, f);
			if (!strpbrk(q, "\"\n\r") && !strchr(q, sign) && *q != ' ') {
				fputs(q, f);
				continue;
			}
			putc('"', f);
			for (; *q; q++) {
				if (*q == '"')
					putc('"', f);
				putc(*q, f);
			}
			putc('"', f);
		}
		putc('\n', f);
	}
	buf_free(&b);
	ok = !ferror(f);
	ok = !fclose(f) && ok;
	return safe_done(path, ok);
}
