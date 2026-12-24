/*
 * formula.c - formulas from text to code and back, and what becomes of their
 * references when rows come and go.
 *
 * The code is the formula's tree written down from the top: an operator or a
 * function first, then its parts. So the parts that aren't needed (the other
 * half of an IF) can be stepped over, and the text can be made from it again:
 * the user's brackets are in it too.
 *
 * Three ways of writing are read and written: the user's (which takes ; or ,
 * between arguments, and Sheet2!A1 or Sheet2.A1), that of .ods files
 * ([Sheet2.A1]) and that of .xlsx files.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sheet.h"
#include "func.h"
#include "book.h"

struct name *names;
int nnames;
static int namecap;

/* ---------- code, kept once ---------- */

#define NTABLE 1024
static struct code *table[NTABLE];

struct code *code_get(struct code *c)
{
	c->ref++;
	return c;
}

void code_put(struct code *c)
{
	struct code **q;

	if (!c || --c->ref)
		return;
	for (q = &table[c->hash & (NTABLE - 1)]; *q != c; q = &(*q)->next)
		;
	*q = c->next;
	free(c);
}

int tok_len(const uchar *t)
{
	switch (*t) {
	case T_NUM: return 9;
	case T_INT: return 3;
	case T_STR: return 3 + (t[1] | t[2] << 8);
	case T_ERR: return 2;
	case T_REF: return REFLEN;
	case T_AREA: return AREALEN;
	case T_NAME: return 3;
	case T_ARR: return 7 + (t[4] | t[5] << 8 | t[6] << 16);
	case T_FUNC: return 4;
	case T_UFUNC: return 3 + t[2];
	}
	return 1;
}

/* what the code is made of decides how it is treated */
static int flags_of(const uchar *t, int n)
{
	int i, f = 0;

	for (i = 0; i < n; i += tok_len(t + i))
		switch (t[i]) {
		case T_REF:
		case T_AREA:
			f |= CF_REFS;
			break;
		case T_NAME:
			f |= CF_NAMES;
			break;
		case T_FUNC:
			if (funcs[t[i + 1] | t[i + 2] << 8].flags & FN_VOLATILE)
				f |= CF_VOLATILE;
			break;
		}
	return f;
}

static struct code *keep(const uchar *t, int n, int flags)
{
	u32 h = 5381 + flags;
	struct code *c;
	int i;

	for (i = 0; i < n; i++)
		h = (h << 5) + h + t[i];
	for (c = table[h & (NTABLE - 1)]; c; c = c->next)
		if (c->hash == h && c->n == n && !memcmp(c->t, t, n) &&
		    (c->flags & (CF_RAW | CF_ARRAY)) == flags)
			return code_get(c);
	c = xalloc(sizeof(*c) + n);
	memcpy(c->t, t, n);
	c->n = n;
	c->hash = h;
	c->ref = 1;
	c->flags = flags | (flags & CF_RAW ? 0 : flags_of(t, n));
	c->next = table[h & (NTABLE - 1)];
	table[h & (NTABLE - 1)] = c;
	return c;
}

struct code *code_raw(const char *s)
{
	return keep((const uchar *)s, strlen(s) + 1, CF_RAW);
}

struct code *code_array(struct code *c)
{
	struct code *q = keep(c->t, c->n, CF_ARRAY);

	code_put(c);
	return q;
}

/* ---------- references ---------- */

static void put2(uchar *t, int v)
{
	t[0] = v;
	t[1] = v >> 8;
}

static void put4(uchar *t, int v)
{
	memcpy(t, &v, 4);
}

static int get4(const uchar *t)
{
	int v;

	memcpy(&v, t, 4);
	return v;
}

/* the token: r has absolute places */
static int ref_put(uchar *t, const struct ref *r, int area, int row, int col)
{
	int f = r->flags;

	t[0] = area ? T_AREA : T_REF;
	put2(t + 1, r->sheet);
	put2(t + 3, f);
	put4(t + 5, f & RF_ROW0 ? r->r0 : r->r0 - row);
	put4(t + 9, f & RF_COL0 ? r->c0 : r->c0 - col);
	if (!area)
		return REFLEN;
	put4(t + 13, f & RF_ROW1 ? r->r1 : r->r1 - row);
	put4(t + 17, f & RF_COL1 ? r->c1 : r->c1 - col);
	return AREALEN;
}

int ref_get(const uchar *t, struct ref *r, int row, int col)
{
	int f = r->flags = t[3] | t[4] << 8;

	r->sheet = t[1] | t[2] << 8;
	r->r0 = get4(t + 5) + (f & RF_ROW0 ? 0 : row);
	r->c0 = get4(t + 9) + (f & RF_COL0 ? 0 : col);
	if (*t == T_AREA) {
		r->r1 = get4(t + 13) + (f & RF_ROW1 ? 0 : row);
		r->c1 = get4(t + 17) + (f & RF_COL1 ? 0 : col);
	} else {
		r->r1 = r->r0;
		r->c1 = r->c0;
	}
	return !(f & RF_BAD) && (unsigned)r->r0 < MAXROW && (unsigned)r->r1 < MAXROW &&
		(unsigned)r->c0 < MAXCOL && (unsigned)r->c1 < MAXCOL;
}

void col_name(char *o, int col)
{
	char t[8];
	int n = 0;

	for (col++; col > 0; col = (col - 1) / 26)
		t[n++] = 'A' + (col - 1) % 26;
	while (n)
		*o++ = t[--n];
	*o = 0;
}

void ref_name(char *o, int row, int col, int flags)
{
	if (flags & RF_COL0)
		*o++ = '$';
	col_name(o, col);
	o += strlen(o);
	sprintf(o, flags & RF_ROW0 ? "$%d" : "%d", row + 1);
}

/* "$A$1", also "A" (row -1) and "1" (col -1). The length, or 0 */
int read_ref(const char *s, const char *end, int *row, int *col, int *flags)
{
	const char *p = s;
	int c = 0, r = 0, n;

	*flags = 0;
	*row = *col = -1;
	if (p < end && *p == '$') {
		p++;
		*flags = RF_COL0;
	}
	for (n = 0; p < end && n < 4 && (*p | 32) >= 'a' && (*p | 32) <= 'z'; p++, n++)
		c = c * 26 + (*p | 32) - 'a' + 1;
	if (n) {
		if (c > MAXCOL)
			return 0;
		*col = c - 1;
		if (p < end && *p == '$' && p + 1 < end && p[1] >= '0' && p[1] <= '9') {
			p++;
			*flags |= RF_ROW0;
		}
	} else if (*flags) {
		*flags = RF_ROW0;
	}
	if (p < end && *p >= '1' && *p <= '9') {
		for (; p < end && *p >= '0' && *p <= '9' && r <= MAXROW; p++)
			r = r * 10 + *p - '0';
		if (r > MAXROW)
			return 0;
		*row = r - 1;
	}
	if (*row < 0 && *col < 0)
		return 0;
	/* not the start of a longer word */
	if (p < end && (is_word((uchar)*p) || *p == '_' || (uchar)*p >= 0x80))
		return 0;
	return p - s;
}

/* one or both ends; 1 cell: r1 is r0. The length, or 0 */
static int read_pair(const char *s, const char *end, struct ref *r, int *area)
{
	int f0, f1, n = read_ref(s, end, &r->r0, &r->c0, &f0), m = 0, k = n;

	*area = 0;
	if (!n)
		return 0;
	if (s + n + 1 < end && s[n] == ':') {
		k = n + 1;
		if (s[k] == '.')		/* [.A1:.B2] */
			k++;
		m = read_ref(s + k, end, &r->r1, &r->c1, &f1);
	}
	if (!m || (r->r0 < 0) != (r->r1 < 0) || (r->c0 < 0) != (r->c1 < 0)) {
		if (r->r0 < 0 || r->c0 < 0)
			return 0;
		r->flags = f0;
		r->r1 = r->r0;
		r->c1 = r->c0;
		return n;
	}
	*area = 1;
	r->flags = f0 | (f1 & RF_ROW0 ? RF_ROW1 : 0) | (f1 & RF_COL0 ? RF_COL1 : 0);
	if (r->r0 < 0) {			/* A:B */
		r->r0 = 0;
		r->r1 = MAXROW - 1;
		r->flags |= RF_ROW0 | RF_ROW1;
	}
	if (r->c0 < 0) {			/* 1:2 */
		r->c0 = 0;
		r->c1 = MAXCOL - 1;
		r->flags |= RF_COL0 | RF_COL1;
	}
	if (r->r0 > r->r1) {
		int t = r->r0, f = r->flags;

		r->r0 = r->r1;
		r->r1 = t;
		r->flags = (f & ~(RF_ROW0 | RF_ROW1)) | (f & RF_ROW0 ? RF_ROW1 : 0) |
			(f & RF_ROW1 ? RF_ROW0 : 0);
	}
	if (r->c0 > r->c1) {
		int t = r->c0, f = r->flags;

		r->c0 = r->c1;
		r->c1 = t;
		r->flags = (f & ~(RF_COL0 | RF_COL1)) | (f & RF_COL0 ? RF_COL1 : 0) |
			(f & RF_COL1 ? RF_COL0 : 0);
	}
	return k + m;
}

/* a sheet's name before a reference: 'My sheet'! or Sheet2. ; the length with
 * the sign, or 0. *id -1: there is none of that name */
static int read_sheet(const char *s, const char *end, int how, int *id)
{
	const char *p = s;
	char t[300];
	int n = 0;

	if (p < end && *p == '$')
		p++;
	if (p < end && *p == '\'') {
		for (p++; p < end && n < 290; p++) {
			if (*p == '\'') {
				if (p + 1 == end || p[1] != '\'')
					break;
				p++;
			}
			t[n++] = *p;
		}
		if (p >= end)
			return 0;
		p++;
	} else {
		while (p < end && n < 290 && (is_word((uchar)*p) || *p == '_' || (uchar)*p >= 0x80 ||
					      (*p == '.' && how == P_XLSX)))
			t[n++] = *p++;
	}
	if (!n || p >= end || (*p != '!' && (*p != '.' || how == P_XLSX)))
		return 0;
	*id = sheet_find(t, n);
	if (*id < 0 && book_loading)
		*id = book_sheet(t, n);
	return p + 1 - s;
}

int read_area(const char *s, struct area *a, int *sheet)
{
	const char *end = s + strlen(s);
	struct ref r;
	int n, area, id;

	n = read_sheet(s, end, P_USER, &id);
	if (n) {
		if (id < 0)
			return 0;
		if (sheet)
			*sheet = id;
		s += n;
		/* Sheet1.A1:Sheet1.B2 as files have it */
		if (strchr(s, ':')) {
			char t[60];
			const char *c = strchr(s, ':') + 1;
			int k = read_sheet(c, end, P_USER, &id);

			if (*c == '.')
				k = 1;
			if (k) {
				snprintf(t, sizeof(t), "%.*s%.30s", (int)(c - s), s, c + k);
				return read_area(t, a, NULL);
			}
		}
	}
	if (*s == '.')
		s++;
	n = read_pair(s, end, &r, &area);
	if (!n || s[n])
		return 0;
	*a = (struct area){ r.r0, r.c0, r.r1, r.c1 };
	return 1;
}

/* ---------- names ---------- */

int name_find(const char *s, int n, int sheet)
{
	int i, all = -1;

	for (i = 0; i < nnames; i++)
		if (names[i].code && (int)strlen(names[i].name) == n &&
		    !strncasecmp(names[i].name, s, n)) {
			if (names[i].sheet == sheet)
				return i;
			if (names[i].sheet < 0)
				all = i;
		}
	return all;
}

/* takes c */
int name_add(const char *s, int n, int sheet, struct code *c)
{
	char *t = xalloc(n + 1);

	memcpy(t, s, n);
	GROW(names, nnames, namecap);
	names[nnames].name = t;
	names[nnames].code = c;
	names[nnames].sheet = sheet;
	return nnames++;
}

/* ---------- from text ---------- */

static const char *in, *stop, *wrong;	/* wrong: where, NULL: all is well */
static int way, r_sheet, r_row, r_col, deep;
static uchar *out;
static int nout, outcap;

static void need(int n)
{
	if (nout + n > outcap) {
		outcap = 2 * (nout + n) + 64;
		out = xrealloc(out, outcap);
	}
}

static void emit(int t)
{
	need(1);
	out[nout++] = t;
}

static void emit_num(double v)
{
	if (v >= 0 && v < 32768 && v == (int)v) {
		need(3);
		out[nout] = T_INT;
		put2(out + nout + 1, (int)v);
		nout += 3;
		return;
	}
	need(9);
	out[nout] = T_NUM;
	memcpy(out + nout + 1, &v, 8);
	nout += 9;
}

/* n bytes come in at at */
static void insert(int where, const uchar *t, int n)
{
	need(n);
	memmove(out + where + n, out + where, nout - where);
	memcpy(out + where, t, n);
	nout += n;
}

static void space(void)
{
	while (in < stop && (*in == ' ' || *in == '\n' || *in == '\t' || *in == '\r'))
		in++;
}

static void fail(void)
{
	if (!wrong)
		wrong = in;
}

static void expr(int level);

static int next_is(char c)
{
	space();
	if (in >= stop || *in != c)
		return 0;
	in++;
	return 1;
}

static int is_sep(char c)
{
	return c == ';' || (c == ',' && way != P_ODS);
}

static void string(void)
{
	int n = 0, at0 = nout;

	need(3);
	nout += 3;
	for (in++; in < stop; in++) {
		if (*in == '"') {
			if (in + 1 >= stop || in[1] != '"')
				break;
			in++;
		}
		if (n == 65000)
			break;
		emit(*in);
		n++;
	}
	if (in >= stop)
		fail();
	else
		in++;
	out[at0] = T_STR;
	put2(out + at0 + 1, n);
}

/* {1,2;3,4}: in .ods files ; stands between columns and | between rows */
static void array(void)
{
	int at0 = nout, rows = 1, cols = 0, c = 0, body;
	char col = way == P_ODS ? ';' : ',', row = way == P_ODS ? '|' : ';';

	in++;
	need(7);
	nout += 7;
	body = nout;
	for (;;) {
		int neg = 0, e;

		space();
		if (in < stop && (*in == '-' || *in == '+'))
			neg = *in++ == '-';
		if (in < stop && *in == '"') {
			string();
		} else if (in < stop && *in == '#') {
			const char *q = in;

			while (q < stop && *q != col && *q != row && *q != '}')
				q++;
			e = err_of(in, q - in);
			emit(T_ERR);
			emit(e ? e : ERR_NA);
			in = q;
		} else if (stop - in > 4 && !strncasecmp(in, "true", 4)) {
			emit(T_TRUE);
			in += 4;
		} else if (stop - in > 5 && !strncasecmp(in, "false", 5)) {
			emit(T_FALSE);
			in += 5;
		} else {
			double v;
			int n = read_num(in, stop, &v);

			if (!n) {
				fail();
				return;
			}
			in += n;
			need(9);
			v = neg ? -v : v;
			out[nout] = T_NUM;
			memcpy(out + nout + 1, &v, 8);
			nout += 9;
		}
		c++;
		space();
		if (in < stop && *in == col) {
			in++;
			continue;
		}
		if (rows == 1)
			cols = c;
		if (c != cols || c > 255) {
			fail();
			return;
		}
		c = 0;
		if (in < stop && *in == row) {
			in++;
			rows++;
			continue;
		}
		if (in < stop && *in == '}') {
			in++;
			break;
		}
		fail();
		return;
	}
	out[at0] = T_ARR;
	out[at0 + 1] = cols;
	put2(out + at0 + 2, rows);
	put2(out + at0 + 4, nout - body);
	out[at0 + 6] = (nout - body) >> 16;
}

static void emit_ref(struct ref *r, int area)
{
	need(AREALEN);
	nout += ref_put(out + nout, r, area, r_row, r_col);
}

/* [.A1], [Sheet2.A1:.B2], [$'My sheet'.$A$1:$'My sheet'.B2], [.#REF!] */
static void ods_ref(void)
{
	const char *end, *p, *c;
	struct ref r;
	char t[80];
	int id = OWN, n, area, k = 0, quoted = 0;

	for (end = in; end < stop && (*end != ']' || quoted); end++)
		if (*end == '\'')
			quoted = !quoted;
	if (end >= stop) {
		fail();
		return;
	}
	memset(&r, 0, sizeof(r));
	p = in + 1;
	if (p < end && *p != '.') {
		n = read_sheet(p, end, P_ODS, &id);
		if (!n || id < 0) {
			/* a file, or a sheet that is gone */
			r.sheet = OWN;
			r.flags = RF_BAD;
			emit_ref(&r, 0);
			in = end + 1;
			return;
		}
		p += n;
	} else {
		p++;
	}
	/* the second one's sheet is the same: three-dimensional ones aren't read */
	for (c = p; c < end && *c != ':'; c++)
		;
	if (c < end && c[1] != '.' && (n = read_sheet(c + 1, end, P_ODS, &k))) {
		if (k != (id == OWN ? r_sheet : id)) {
			fail();
			return;
		}
		snprintf(t, sizeof(t), "%.*s:%.*s", (int)(c - p < 30 ? c - p : 30), p,
			 (int)(end - c - 1 - n < 30 ? end - c - 1 - n : 30), c + 1 + n);
		if (!read_pair(t, t + strlen(t), &r, &area))
			r.flags = RF_BAD;
	} else {
		n = read_pair(p, end, &r, &area);
		if (!n || p + n != end) {
			memset(&r, 0, sizeof(r));
			r.flags = RF_BAD;
			area = 0;
		}
	}
	r.sheet = id;
	emit_ref(&r, area);
	in = end + 1;
}

/* the arguments, after the ( ; how many */
static int arguments(void)
{
	int n = 0;

	space();
	if (next_is(')'))
		return 0;
	for (;;) {
		space();
		if (in < stop && (is_sep(*in) || *in == ')'))
			emit(T_MISS);
		else
			expr(0);
		if (wrong)
			return 0;
		n++;
		space();
		if (in < stop && *in == ')') {
			in++;
			break;
		}
		if (in >= stop || !is_sep(*in) || n == 250) {
			if (in >= stop && way == P_USER)
				break;		/* a bracket that wasn't closed */
			fail();
			return 0;
		}
		in++;
	}
	return n;
}

static void word(void)
{
	const char *p = in;
	int n, id, area, k;
	struct ref r;

	/* a sheet's name goes before a reference */
	if (way != P_ODS && (k = read_sheet(in, stop, way, &id))) {
		n = read_pair(in + k, stop, &r, &area);
		if (n) {
			if (id < 0) {
				if (way == P_USER) {
					fail();
					return;
				}
				r.flags = RF_BAD;
			}
			r.sheet = id < 0 ? OWN : id;
			emit_ref(&r, area);
			in += k + n;
			return;
		}
		if (stop - in - k >= 5 && !strncasecmp(in + k, "#REF!", 5)) {
			memset(&r, 0, sizeof(r));
			r.sheet = OWN;
			r.flags = RF_BAD;
			emit_ref(&r, 0);
			in += k + 5;
			return;
		}
		if (in[k - 1] == '!' && id >= 0) {
			/* a name of that sheet */
			in += k;
			p = in;
		}
	}
	while (p < stop && (is_word((uchar)*p) || *p == '_' || *p == '.' || (uchar)*p >= 0x80 ||
			    *p == '\\' || *p == '?'))
		p++;
	n = p - in;
	if (p < stop && *p == '(' && n) {
		k = func_find(in, n, way);
		if (k >= 0) {
			int at0 = nout;

			emit(T_FUNC);
			emit(k);
			emit(k >> 8);
			emit(0);
			in = p + 1;
			n = arguments();
			if (wrong)
				return;
			if (n < funcs[k].least || n > funcs[k].most) {
				if (way == P_USER) {
					in = p;
					fail();
					return;
				}
				if (n < funcs[k].least)
					fail();
			}
			out[at0 + 3] = n;
			/* TRUE() is TRUE */
			if (!n && (!strcmp(funcs[k].name, "TRUE") || !strcmp(funcs[k].name, "FALSE"))) {
				out[at0] = *funcs[k].name == 'T' ? T_TRUE : T_FALSE;
				nout = at0 + 1;
			}
		} else {
			int at0 = nout;

			if (n > 200) {
				fail();
				return;
			}
			emit(T_UFUNC);
			emit(0);
			emit(n);
			need(n);
			memcpy(out + nout, in, n);
			nout += n;
			in = p + 1;
			n = arguments();
			out[at0 + 1] = n;
		}
		return;
	}
	if (way != P_ODS && (k = read_pair(in, stop, &r, &area)) &&
	    (area || k >= n || in[0] == '$')) {
		r.sheet = OWN;
		emit_ref(&r, area);
		in += k;
		return;
	}
	if (n == 4 && !strncasecmp(in, "true", 4)) {
		emit(T_TRUE);
		in = p;
		return;
	}
	if (n == 5 && !strncasecmp(in, "false", 5)) {
		emit(T_FALSE);
		in = p;
		return;
	}
	k = n ? name_find(in, n, r_sheet) : -1;
	if (k < 0) {
		/* one that isn't known yet, so that it can be written back */
		if (!n || way == P_USER) {
			fail();
			return;
		}
		k = name_add(in, n, -1, keep((const uchar[]){ T_ERR, ERR_NAME }, 2, 0));
	}
	emit(T_NAME);
	emit(k);
	emit(k >> 8);
	in = p;
}

static void operand(void)
{
	int at0 = nout;

	space();
	if (in >= stop || deep > 200) {
		fail();
		return;
	}
	deep++;
	if ((*in >= '0' && *in <= '9') || (*in == '.' && in + 1 < stop && in[1] >= '0' &&
					    in[1] <= '9')) {
		double v;
		struct ref r;
		int area, n;

		/* 1:2 are rows */
		if (way != P_ODS && (n = read_pair(in, stop, &r, &area)) && area) {
			r.sheet = OWN;
			emit_ref(&r, area);
			in += n;
		} else {
			in += read_num(in, stop, &v);
			emit_num(v);
		}
	} else if (*in == '"') {
		string();
	} else if (*in == '{') {
		array();
	} else if (*in == '(') {
		in++;
		emit(T_PAREN);
		expr(0);
		/* (A1,B1) is one operand of several areas */
		while (!wrong && way != P_ODS && in < stop && *in == ',') {
			in++;
			insert(at0 + 1, (const uchar[]){ T_UNION }, 1);
			expr(0);
		}
		if (!wrong && !next_is(')') && (way != P_USER || in < stop))
			fail();
	} else if (*in == '[' && way == P_ODS) {
		ods_ref();
	} else if (*in == '-' || *in == '+') {
		emit(*in == '-' ? T_NEG : T_POS);
		in++;
		operand();
		deep--;
		return;			/* its % and : are inside */
	} else if (*in == '#') {
		const char *q = in + 1;
		int e;

		while (q < stop && (is_word((uchar)*q) || *q == '/' || *q == '!' || *q == '?'))
			q++;
		e = err_of(in, q - in);
		if (!e) {
			fail();
			return;
		}
		emit(T_ERR);
		emit(e);
		in = q;
	} else {
		word();
	}
	while (!wrong) {
		const char *p = in;
		int t;

		space();
		if (in >= stop) {
			break;
		} else if (*in == '%') {
			t = T_PCT;
		} else if (*in == ':') {
			t = T_RANGE;
		} else if (*in == '~' || (*in == '!' && way == P_ODS)) {
			t = *in == '~' ? T_UNION : T_CROSS;
		} else {
			/* two areas with only a space between them */
			if (in > p && way != P_ODS && (is_word((uchar)*in) || *in == '$') &&
			    (out[at0] == T_REF || out[at0] == T_AREA || out[at0] == T_NAME)) {
				insert(at0, (const uchar[]){ T_CROSS }, 1);
				operand();
				continue;
			}
			break;
		}
		in++;
		insert(at0, (const uchar[]){ t }, 1);
		if (t != T_PCT) {
			int d = deep;

			operand();
			deep = d;
		}
	}
	deep--;
}

/* 0: comparing, 1: &, 2: + -, 3: * /, 4: ^ */
static void expr(int level)
{
	int at0 = nout, t;

	if (level == 5) {
		operand();
		return;
	}
	expr(level + 1);
	while (!wrong) {
		int n = 1;

		space();
		if (in >= stop)
			return;
		t = 0;
		switch (level) {
		case 0:
			if (*in == '=') {
				t = T_EQ;
			} else if (*in == '<') {
				t = T_LT;
				if (in + 1 < stop && (in[1] == '=' || in[1] == '>')) {
					t = in[1] == '=' ? T_LE : T_NE;
					n = 2;
				}
			} else if (*in == '>') {
				t = T_GT;
				if (in + 1 < stop && in[1] == '=') {
					t = T_GE;
					n = 2;
				}
			}
			break;
		case 1: t = *in == '&' ? T_CAT : 0; break;
		case 2: t = *in == '+' ? T_ADD : *in == '-' ? T_SUB : 0; break;
		case 3: t = *in == '*' ? T_MUL : *in == '/' ? T_DIV : 0; break;
		case 4: t = *in == '^' ? T_POW : 0; break;
		}
		if (!t)
			return;
		in += n;
		insert(at0, (const uchar[]){ t }, 1);
		expr(level + 1);
	}
}

struct code *code_read(const char *s, int n, int how, int sheet, int row, int col, int *bad)
{
	in = s;
	stop = s + (n < 0 ? (int)strlen(s) : n);
	wrong = NULL;
	way = how;
	r_sheet = sheet;
	r_row = row;
	r_col = col;
	nout = deep = 0;
	expr(0);
	space();
	if (!wrong && in < stop)
		fail();
	if (wrong) {
		if (bad)
			*bad = wrong - s;
		return NULL;
	}
	return keep(out, nout, 0);
}

/* ---------- to text ---------- */

static struct buf *to;

static void add(const char *s)
{
	buf_add(to, s, -1);
}

void sheet_quote(const char *s, struct buf *o)
{
	const char *p;
	int plain = !(*s >= '0' && *s <= '9'), r, c, f;

	for (p = s; *p; p++)
		if (!is_word((uchar)*p) && *p != '_' && (uchar)*p < 0x80)
			plain = 0;
	if (plain && read_ref(s, p, &r, &c, &f) && r >= 0)
		plain = 0;		/* one that looks like a cell */
	if (!plain)
		buf_add(o, "'", 1);
	for (p = s; *p; p++)
		buf_add(o, *p == '\'' ? "''" : p, *p == '\'' ? 2 : 1);
	if (!plain)
		buf_add(o, "'", 1);
}

static void add_ref(const uchar *t)
{
	struct ref r;
	char a[24];
	int area = *t == T_AREA, k;
	int ok = ref_get(t, &r, r_row, r_col);
	struct sheet *s = r.sheet == OWN ? NULL : r.sheet < nids ? by_id[r.sheet] : NULL;

	if (r.sheet != OWN && !s)
		ok = 0;
	if (!ok) {
		add(way == P_ODS ? "[.#REF!]" : "#REF!");
		return;
	}
	if (way == P_ODS)
		add("[");
	if (s) {
		if (way == P_ODS)
			add("$");
		sheet_quote(s->name, to);
		if (way != P_ODS)
			add("!");
	}
	for (k = 0; k <= area; k++) {
		int row = k ? r.r1 : r.r0, col = k ? r.c1 : r.c0;
		int f = k ? (r.flags & RF_ROW1 ? RF_ROW0 : 0) | (r.flags & RF_COL1 ? RF_COL0 : 0) :
			r.flags & (RF_ROW0 | RF_COL0);

		if (k)
			add(":");
		if (way == P_ODS)
			add(".");
		if (area && !r.r0 && r.r1 == MAXROW - 1 && way != P_ODS) {
			if (f & RF_COL0)
				add("$");
			col_name(a, col);
		} else if (area && !r.c0 && r.c1 == MAXCOL - 1 && way != P_ODS) {
			snprintf(a, sizeof(a), f & RF_ROW0 && 0 ? "$%d" : "%d", row + 1);
			if (f & RF_ROW0)
				add("$");
		} else {
			ref_name(a, row, col, f);
		}
		add(a);
	}
	if (way == P_ODS)
		add("]");
}

static const uchar *write_tok(const uchar *t);

static const uchar *write_args(const uchar *t, int n)
{
	int i;

	add("(");
	for (i = 0; i < n; i++) {
		if (i)
			add(way == P_ODS ? ";" : ",");
		t = write_tok(t);
	}
	add(")");
	return t;
}

static void add_num(double v)
{
	char s[40];

	num_full(v, s);
	add(s);
}

static void add_str(const uchar *s, int n)
{
	int i, from = 0;

	add("\"");
	for (i = 0; i <= n; i++)
		if (i == n || s[i] == '"') {
			buf_add(to, (const char *)s + from, i - from + (i < n));
			from = i;
		}
	add("\"");
}

/* the value of a T_NUM, wherever it lies */
static double num_at(const uchar *t)
{
	double v;

	memcpy(&v, t + 1, 8);
	return v;
}

static const uchar *write_tok(const uchar *t)
{
	static const char *const sign[] = {
		"+", "-", "*", "/", "^", "&", "=", "<>", "<", "<=", ">", ">="
	};
	const uchar *next = t + tok_len(t);
	int i;

	switch (*t) {
	case T_NUM:
		add_num(num_at(t));
		return next;
	case T_INT:
		add_num(t[1] | t[2] << 8);
		return next;
	case T_STR:
		add_str(t + 3, t[1] | t[2] << 8);
		return next;
	case T_TRUE:
	case T_FALSE:
		add(*t == T_TRUE ? "TRUE" : "FALSE");
		if (way == P_ODS)
			add("()");
		return next;
	case T_ERR:
		add(err_name[t[1] < NERR ? t[1] : ERR_NA]);
		return next;
	case T_REF:
	case T_AREA:
		add_ref(t);
		return next;
	case T_NAME:
		add(names[t[1] | t[2] << 8].name);
		return next;
	case T_MISS:
		return next;
	case T_ARR: {
		const uchar *q = t + 7;

		add("{");
		for (i = 0; i < t[1] * (t[2] | t[3] << 8); i++, q += tok_len(q)) {
			if (i)
				add(i % t[1] ? way == P_ODS ? ";" : "," : way == P_ODS ? "|" : ";");
			if (*q == T_TRUE || *q == T_FALSE)
				add(*q == T_TRUE ? "TRUE" : "FALSE");
			else
				write_tok(q);
		}
		add("}");
		return next;
	}
	case T_FUNC: {
		const struct func *f = &funcs[t[1] | t[2] << 8];

		/* as LibreOffice names them */
		if (way == P_ODS && (f->flags & FN_MS || !strcmp(f->name, "CEILING") ||
				     !strcmp(f->name, "FLOOR")))
			add("COM.MICROSOFT.");
		if (way == P_ODS && !strncmp(f->name, "NORMS", 5))
			add("LEGACY.");
		if (way == P_XLSX && f->flags & (FN_MS | FN_NEW))
			add("_xlfn.");
		add(f->name);
		return write_args(next, t[3]);
	}
	case T_UFUNC:
		buf_add(to, (const char *)t + 3, t[2]);
		return write_args(next, t[1]);
	case T_NEG:
	case T_POS:
		add(*t == T_NEG ? "-" : "+");
		return write_tok(next);
	case T_PCT:
		next = write_tok(next);
		add("%");
		return next;
	case T_PAREN:
		add("(");
		next = write_tok(next);
		add(")");
		return next;
	case T_RANGE:
	case T_UNION:
	case T_CROSS:
		next = write_tok(next);
		add(*t == T_RANGE ? ":" : *t == T_UNION ? way == P_ODS ? "~" : "," :
		    way == P_ODS ? "!" : " ");
		return write_tok(next);
	}
	next = write_tok(next);
	add(sign[*t - T_ADD]);
	return write_tok(next);
}

void code_write(const struct code *c, int how, int sheet, int row, int col, struct buf *o)
{
	if (c->flags & CF_RAW) {
		buf_add(o, (const char *)c->t, -1);
		return;
	}
	way = how;
	r_sheet = sheet;
	r_row = row;
	r_col = col;
	to = o;
	write_tok(c->t);
}

/* ---------- references that move ---------- */

/* one end of an area, or both of a cell; 0: it is gone */
static int end_shift(int *v, const struct shift *h, int most, int end)
{
	if (*v < h->at)
		return 1;
	if (h->n < 0 && *v < h->at - h->n) {
		if (end < 0)
			return 0;
		*v = end ? h->at - 1 : h->at;
		return 2;
	}
	*v += h->n;
	if (*v >= most) {
		if (end <= 0)
			return 0;
		*v = most - 1;
		return 2;
	}
	return 1;
}

/* 0: nothing changes, 1: it does, 2: and can't be turned back */
static int ref_shift(struct ref *r, int area, const struct shift *h, int sheet)
{
	int lost = 0, k;
	int id = r->sheet == OWN ? sheet : r->sheet;

	if (h->area) {
		const struct area *a = h->area;

		if (id != h->sheet || r->r0 < a->r0 || r->r1 > a->r1 || r->c0 < a->c0 ||
		    r->c1 > a->c1)
			return 0;
		r->r0 += h->dr;
		r->r1 += h->dr;
		r->c0 += h->dc;
		r->c1 += h->dc;
		if (h->to_sheet != h->sheet)
			r->sheet = h->to_sheet;
		return 1;
	}
	if (id != h->sheet)
		return 0;
	if (h->cols) {
		int most = MAXCOL;

		if (area && r->c1 == most - 1 && r->flags & RF_COL1)
			return 0;		/* whole rows */
		if (!area) {
			k = end_shift(&r->c0, h, most, -1);
			r->c1 = r->c0;
		} else {
			k = end_shift(&r->c0, h, most, 0);
			lost |= k == 2;
			if (k)
				k = end_shift(&r->c1, h, most, 1);
		}
		lost |= k == 2;
		if (k && r->c0 > r->c1)
			k = 0;
	} else {
		int most = MAXROW;

		if (area && r->r1 == most - 1 && r->flags & RF_ROW1)
			return 0;
		if (!area) {
			k = end_shift(&r->r0, h, most, -1);
			r->r1 = r->r0;
		} else {
			k = end_shift(&r->r0, h, most, 0);
			lost |= k == 2;
			if (k)
				k = end_shift(&r->r1, h, most, 1);
		}
		lost |= k == 2;
		if (k && r->r0 > r->r1)
			k = 0;
	}
	if (!k) {
		r->flags |= RF_BAD;
		r->r0 = r->r1 = r->c0 = r->c1 = 0;
		return 2;
	}
	return lost ? 2 : 1;
}

struct code *code_shift(struct code *c, const struct shift *h, int sheet, int r0, int c0,
			int r1, int c1, int *lost)
{
	uchar *t = NULL;
	int i, k;

	*lost = 0;
	if (!(c->flags & CF_REFS))
		return code_get(c);
	for (i = 0; i < c->n; i += tok_len(c->t + i)) {
		struct ref r;
		uchar o[AREALEN];
		int area = c->t[i] == T_AREA;

		if (!area && c->t[i] != T_REF)
			continue;
		if (!ref_get(c->t + i, &r, r0, c0))
			continue;
		k = ref_shift(&r, area, h, sheet);
		if (k == 2)
			*lost = 1;
		if (h->area && in_area(h->area, r0, c0) && sheet == h->sheet &&
		    h->to_sheet != sheet) {
			/* the cell goes to another sheet: what stays is named */
			if (r.sheet == OWN)
				r.sheet = sheet;
			else if (r.sheet == h->to_sheet && k)
				r.sheet = OWN;
		}
		k = ref_put(o, &r, area, r1, c1);
		if (!memcmp(o, c->t + i, k))
			continue;
		if (!t) {
			t = xalloc(c->n);
			memcpy(t, c->t, c->n);
		}
		memcpy(t + i, o, k);
	}
	if (!t)
		return code_get(c);
	c = keep(t, c->n, c->flags & CF_ARRAY);
	free(t);
	return c;
}

struct code *code_drop(struct code *c, int sheet)
{
	uchar *t = NULL;
	int i;

	for (i = 0; i < c->n && c->flags & CF_REFS; i += tok_len(c->t + i)) {
		if ((c->t[i] != T_AREA && c->t[i] != T_REF) ||
		    (c->t[i + 1] | c->t[i + 2] << 8) != sheet)
			continue;
		if (!t) {
			t = xalloc(c->n);
			memcpy(t, c->t, c->n);
		}
		t[i + 3] |= RF_BAD;
	}
	if (!t)
		return code_get(c);
	c = keep(t, c->n, c->flags & CF_ARRAY);
	free(t);
	return c;
}

/* ---------- the formulas ---------- */

struct form **chain;
int nchain;
static int chaincap, nholes;

/* they are all of one size, so they come from blocks of their own */
#define NBLOCK 64
static struct form *unused;

struct form *form_new(struct code *c, int sheet, int row, int col)
{
	struct form *f;
	int i;

	if (!unused) {
		f = xalloc(NBLOCK * sizeof(*f));
		for (i = 0; i < NBLOCK; i++) {
			f[i].code = (struct code *)unused;
			unused = &f[i];
		}
	}
	f = unused;
	unused = (struct form *)f->code;
	memset(f, 0, sizeof(*f));
	f->code = c;
	f->row = row;
	f->col = col;
	f->sheet = sheet;
	f->at = -1;
	f->state = FS_DIRTY;
	return f;
}

void form_chain(struct form *f, int on)
{
	int i, k;

	if (on == (f->at >= 0))
		return;
	if (!on) {
		chain[f->at] = NULL;
		f->at = -1;
		nholes++;
		return;
	}
	if (nholes > 100 && nholes > nchain / 4) {
		for (i = k = 0; i < nchain; i++)
			if (chain[i]) {
				chain[i]->at = k;
				chain[k++] = chain[i];
			}
		nchain = k;
		nholes = 0;
	}
	GROW(chain, nchain, chaincap);
	f->at = nchain;
	chain[nchain++] = f;
}

void form_free(struct form *f)
{
	if (f->at >= 0)
		form_chain(f, 0);
	if (f->type == C_STR)
		str_put(f->s);
	code_put(f->code);
	f->code = (struct code *)unused;
	unused = f;
}
