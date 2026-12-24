/*
 * sheets.c - random changes to a spreadsheet, without a window:
 *
 *	sheets SEED STEPS [FILE]
 *
 * After every change the cells that were worked out again must have the same
 * values as when everything is worked out anew. Undo and Redo must give back
 * the sheets exactly as they were at that step, and at the end so must a
 * file that was written and read again (.ods and .xlsx).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "book.h"

static unsigned long long state;
static const char *what = "start";
static int step_no;

static int rnd(int n)
{
	state = state * 6364136223846793005ULL + 1442695040888963407ULL;
	return (int)((state >> 33) % (unsigned)n);
}

static void put(struct buf *b, const char *f, ...) __attribute__((format(printf, 2, 3)));
static void put(struct buf *b, const char *f, ...)
{
	char t[600];
	va_list ap;

	va_start(ap, f);
	vsnprintf(t, sizeof(t), f, ap);
	va_end(ap);
	buf_add(b, t, strlen(t));
}

static int by_place(const void *a, const void *b)
{
	const struct area *p = a, *q = b;

	return p->r0 != q->r0 ? p->r0 - q->r0 : p->c0 - q->c0;
}

/* the sheets as text: two that are the same give the same */
static char *whole(int looks)
{
	struct buf b = { 0 };
	int i, c, k;

	for (i = 0; i < nsheets; i++) {
		struct sheet *s = sheets[i];

		put(&b, "sheet %s hidden %d freeze %d %d filter %d %d\n", s->name, s->hidden, s->fr,
		    s->fc, s->filt.r0, s->filt.r0 < 0 ? 0 : s->filt.c1);
		if (!looks && s->nmerge)
			qsort(s->merge, s->nmerge, sizeof(*s->merge), by_place);
		for (k = 0; k < s->nmerge; k++)
			put(&b, "merge %d %d %d %d\n", s->merge[k].r0, s->merge[k].c0, s->merge[k].r1,
			    s->merge[k].c1);
		for (c = 0; c < s->ncol; c++) {
			const struct col *q = &s->col[c];

			if (q->hidden || (looks && (q->width != s->width || q->style)))
				put(&b, "col %d: %d %d %d\n", c, looks ? q->width : 0,
				    looks ? q->style : 0, q->hidden);
			for (k = 0; k < q->n; k++) {
				const struct cell *p = &q->c[k];
				struct buf t = { 0 };
				double v = 0;
				struct str *str = NULL;
				int err = 0, type;
				char n[40] = "";

				if (p->type == C_NONE && (!p->style || !looks))
					continue;
				type = value_of(p, &v, &str, &err);
				if (type == C_NUM || type == C_BOOL)	/* no -0 */
					snprintf(n, sizeof(n), "%.11g", v + 0.0);
				cell_edit(s, p->row, c, &t);
				put(&b, "%d,%d look %d type %d %s%.200s err %d: ", c, p->row,
				    looks ? p->style : 0, type, n, type == C_STR ? str->s : "",
				    looks ? err : err == ERR_LOOP ? ERR_NUM : err);
				buf_add(&b, t.s ? t.s : "", t.n);
				put(&b, "\n");
				buf_free(&t);
			}
		}
		for (k = 0; k < s->nrat; k++) {
			const struct rowat *r = &s->rat[k];

			if (r->hidden || (looks && (r->high != s->high || r->style)))
				put(&b, "row %d: %d %d %d %d\n", r->row, looks ? r->high : 0,
				    looks ? r->style : 0, r->hidden != 0, looks ? r->set : 0);
		}
	}
	for (i = 0; i < nnames; i++) {
		struct buf t = { 0 };

		if (!names[i].code)
			continue;
		code_write(names[i].code, P_USER, sheets[0]->id, 0, 0, &t);
		put(&b, "name %s %s\n", names[i].name, t.s);
		buf_free(&t);
	}
	return b.s ? b.s : xstrdup("");
}

static int differ(const char *a, const char *b, const char *why)
{
	const char *p, *q;

	if (!strcmp(a, b))
		return 0;
	for (p = a, q = b; *p && *p == *q; p++, q++)
		;
	while (p > a && p[-1] != '\n')
		p--, q--;
	printf("step %d (%s): %s\n was: %.*s\n  is: %.*s\n", step_no, what, why,
	       (int)strcspn(p, "\n"), p, (int)strcspn(q, "\n"), q);
	return 1;
}

#define ROWS	14
#define COLS	7

static void random_ref(struct buf *b, int area)
{
	char t[30];
	int r = rnd(ROWS), c = rnd(COLS);

	if (nsheets > 1 && !rnd(5)) {
		sheet_quote(sheets[rnd(nsheets)]->name, b);
		buf_add(b, "!", 1);
	}
	ref_name(t, r, c, rnd(4) ? 0 : rnd(4));
	buf_add(b, t, -1);
	if (area) {
		ref_name(t, r + rnd(6), c + rnd(3), rnd(6) ? 0 : 3);
		put(b, ":%s", t);
	}
}

static void random_formula(struct buf *b, int deep)
{
	static const char *const one[] = { "SUM", "MAX", "COUNT", "COUNTA", "AVERAGE", "PRODUCT", "MIN" };
	static const char op[] = "+-*/&=<>";

	switch (rnd(deep > 3 ? 3 : 10)) {
	case 0:
		put(b, "%d", rnd(20));
		break;
	case 1:
	case 2:
		random_ref(b, 0);
		break;
	case 3:
		put(b, "\"t%d\"", rnd(5));
		break;
	case 4:
		put(b, "IF(");
		random_formula(b, deep + 1);
		put(b, ">%d,", rnd(9));
		random_formula(b, deep + 1);
		put(b, ",");
		random_formula(b, deep + 1);
		put(b, ")");
		break;
	case 5:
		put(b, "SUMIF(");
		random_ref(b, 1);
		put(b, ",\">%d\")", rnd(9));
		break;
	case 6:
		put(b, "IFERROR(VLOOKUP(%d,", rnd(9));
		random_ref(b, 1);
		put(b, ",1,FALSE),-1)");
		break;
	case 7:
		random_formula(b, deep + 1);
		put(b, "%c", op[rnd(8)]);
		random_formula(b, deep + 1);
		break;
	default:
		put(b, "%s(", one[rnd(7)]);
		random_ref(b, 1);
		put(b, ")");
	}
}

static struct area random_area(void)
{
	struct area a;

	a.r0 = rnd(ROWS);
	a.c0 = rnd(COLS);
	a.r1 = a.r0 + rnd(4);
	a.c1 = a.c0 + rnd(3);
	return a;
}

static void change(void)
{
	struct sheet *s = sheets[rnd(nsheets)];
	struct buf b = { 0 };
	struct area a = random_area();
	char t[40];
	int k;

	switch (rnd(24)) {
	default:
		what = "a formula";
		buf_add(&b, "=", 1);
		random_formula(&b, 0);
		set_text(s, a.r0, a.c0, b.s);
		break;
	case 0: case 1: case 2: case 3: case 4:
		what = "a value";
		if (rnd(6))
			sprintf(t, rnd(3) ? "%d" : "%d.25", rnd(30) - 5);
		else
			strcpy(t, rnd(3) ? "some text" : rnd(2) ? "TRUE" : "2026-12-24");
		set_text(s, a.r0, a.c0, t);
		break;
	case 5:
		what = "empty";
		for (k = a.r0; k <= a.r1; k++)
			set_text(s, k, a.c0, "");
		break;
	case 6:
	case 7:
		what = "rows come";
		set_shift(s, 0, rnd(ROWS), 1 + rnd(3));
		break;
	case 8:
		what = "rows go";
		set_shift(s, 0, rnd(ROWS), -1 - rnd(3));
		break;
	case 9:
		what = "columns come";
		set_shift(s, 1, rnd(COLS), 1 + rnd(2));
		break;
	case 10:
	case 11:
		what = "columns go";
		set_shift(s, 1, rnd(COLS), -1 - rnd(2));
		break;
	case 12:
	case 13:
		what = "an area moves";
		move_area(s, &a, sheets[rnd(nsheets)], rnd(ROWS), rnd(COLS));
		break;
	case 14:
		what = "a merge";
		keep_sheet(s);
		set_merge(s, &a, rnd(3) != 0);
		break;
	case 15:
		what = "a new sheet";
		sprintf(t, rnd(2) ? "New %d" : "N%d", step_no);
		if (nsheets < 5)
			add_sheet(t, rnd(nsheets + 1));
		break;
	case 16:
		what = "a sheet goes";
		if (nsheets > 2)
			drop_sheet(s);
		break;
	case 17: {
		struct xf x;

		what = "looks";
		memcpy(&x, &xfs[style_at(s, a.r0, a.c0)], sizeof(x));
		x.bold ^= 1;
		x.back = rnd(3) ? 0xFFFF00 : NO_COLOUR;
		k = xf_id(&x);
		set_style(s, a.r0, a.c0, k);
		if (!rnd(3))
			set_col(s, a.c0, 1000 + rnd(500), rnd(5) == 0, k);
		if (!rnd(3))
			set_row(s, a.r0, 300 + rnd(200), rnd(5) == 0, 1, k);
		break;
	}
	case 18:
		what = "another name";
		sprintf(t, "Sheet of %d", step_no);
		set_sheet(s, t, rnd(nsheets), 0);
		break;
	}
	buf_free(&b);
}

#define KEEP 50
int main(int argc, char **argv)
{
	static char *was[KEEP + 1];
	static const char mark[1000];
	int n, i, steps, at = 0, bad = 0;
	char file[60], *now_is, *back;

	if (argc < 3)
		return 2;
	state = atoi(argv[1]) * 7919 + 13;
	for (i = 0; i < 10; i++)
		rnd(2);
	steps = atoi(argv[2]);
	calc_setup();
	book_new();
	if (argc > 3 && !book_read(argv[3])) {
		printf("%s can't be read\n", argv[3]);
		return 1;
	}
	for (i = 0; i < 5; i++) {
		step_begin("");
		change();
		step_end();
	}
	step_forget();
	was[0] = whole(1);
	for (step_no = 1; step_no <= steps && !bad; step_no++) {
		step_begin(&mark[step_no % 1000]);
		for (i = rnd(4) ? 1 : 3; i; i--)
			change();
		step_end();
		if (step_name(0) != &mark[step_no % 1000])	/* that changed nothing */
			continue;
		now_is = whole(1);
		calc_all();
		back = whole(1);
		bad = differ(back, now_is, "not everything was worked out");
		if (bad && getenv("SHEETS_ALL"))
			printf("%s\n---\n%s", back, now_is);
		free(back);
		if (at < KEEP) {
			at++;
		} else {
			free(was[0]);
			memmove(was, was + 1, KEEP * sizeof(*was));
			was[KEEP] = NULL;
		}
		free(was[at]);
		was[at] = now_is;
		if (bad || rnd(6))
			continue;
		/* some way back, and some of it forth */
		n = 1 + rnd(at < 12 ? at : 12);
		for (i = 1; i <= n && !bad; i++) {
			if (!step_undo(0))
				break;
			back = whole(1);
			bad = differ(was[at - i], back, "after an Undo it isn't as it was");
			free(back);
		}
		n = i - 1;
		at -= n;
		for (i = rnd(n + 1); i > 0 && !bad; i--) {
			step_undo(1);
			at++;
			back = whole(1);
			bad = differ(was[at], back, "after a Redo it isn't as it was");
			free(back);
		}
	}
	for (i = 0; i < 2 && !bad; i++) {
		what = i ? "an .xlsx file" : "an .ods file";
		now_is = whole(0);
		snprintf(file, sizeof(file), "/tmp/sheets-%d.%s", (int)getpid(), i ? "xlsx" : "ods");
		if (!book_write(file, book_kind(file)) || !book_read(file)) {
			printf("%s can't be written and read\n", file);
			return 1;
		}
		calc_all();
		back = whole(0);
		bad = differ(now_is, back, "read again it isn't the same");
		if (bad && getenv("SHEETS_ALL"))
			printf("%s\n---\n%s", now_is, back);
		free(now_is);
		free(back);
		if (!bad)
			unlink(file);
	}
	for (i = 0; i <= KEEP; i++)
		free(was[i]);
	return bad;
}
