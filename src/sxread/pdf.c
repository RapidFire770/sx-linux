/*
 * pdf.c - a PDF file's objects and pages (part of the PDF Reader, see
 * pdf.h). Also the counted memory and fail().
 *
 * Objects are found through the file's own tables (xref): the old kind,
 * lines of text, is read where it lies in the file; the newer kind, a
 * packed stream, is unpacked once and kept. When a table is missing or
 * points at the wrong place, the whole file is searched for objects
 * instead (rebuild), as other readers do.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "pdf.h"

/* ---------- memory ---------- */

struct blk {
	size_t n;
	int tag;
	struct blk *prev, *next;
};

static struct blk *blocks;
size_t mem_used, mem_max = 6L << 20;
int mem_tag = M_PAGE;
jmp_buf trap;
const char *fail_why;
const char too_large[] = "too large";
const char stopped[] = "stopped";
int tick_n;

void fail(const char *why)
{
	fail_why = why;
	longjmp(trap, 1);
}

size_t mem_left(void)
{
	return mem_used < mem_max ? mem_max - mem_used : 0;
}

void *mtry(size_t n)
{
	struct blk *b;

	if (n > mem_left() || !(b = calloc(1, sizeof(*b) + n)))
		return NULL;
	b->n = n;
	b->tag = mem_tag;
	b->next = blocks;
	if (blocks)
		blocks->prev = b;
	blocks = b;
	mem_used += n + sizeof(*b);
	return b + 1;
}

void *mget(size_t n)
{
	void *p = mtry(n);

	if (!p)
		fail(too_large);
	return p;
}

void mfree(void *p)
{
	struct blk *b = p ? (struct blk *)p - 1 : NULL;

	if (!p)
		return;
	if (b->prev)
		b->prev->next = b->next;
	else
		blocks = b->next;
	if (b->next)
		b->next->prev = b->prev;
	mem_used -= b->n + sizeof(*b);
	free(b);
}

/* bigger or smaller; what is new is not cleared */
void *mgrow(void *p, size_t n)
{
	struct blk *b = p ? (struct blk *)p - 1 : NULL, *q;

	if (!p)
		return mget(n);
	if (n > b->n && n - b->n > mem_left())
		fail(too_large);
	q = realloc(b, sizeof(*b) + n);
	if (!q)
		fail(too_large);
	mem_used += n - q->n;
	q->n = n;
	if (q->prev)
		q->prev->next = q;
	else
		blocks = q;
	if (q->next)
		q->next->prev = q;
	return q + 1;
}

void mem_drop(int tag)
{
	struct blk *b = blocks, *n;

	for (; b; b = n) {
		n = b->next;
		if (b->tag >= tag)
			mfree(b + 1);
	}
	mem_tag = M_PAGE;
}

int mem_begin(void)
{
	return mem_tag = mem_tag >= M_BUILD ? mem_tag + 1 : M_BUILD;
}

void mem_end(int b, int tag)
{
	struct blk *k;

	for (k = blocks; k; k = k->next)
		if (k->tag == b)
			k->tag = tag;
	mem_tag = b > M_BUILD ? b - 1 : M_PAGE;
}

/* ---------- the text of objects ---------- */

#define W C_WS
#define D C_DEL
#define N (C_NUM | C_DIG)
const uchar ctab[256] = {
	[0] = W, ['\t'] = W, ['\n'] = W, ['\f'] = W, ['\r'] = W, [' '] = W,
	['('] = D, [')'] = D, ['<'] = D, ['>'] = D, ['['] = D, [']'] = D,
	['{'] = D, ['}'] = D, ['/'] = D, ['%'] = D,
	['0'] = N, ['1'] = N, ['2'] = N, ['3'] = N, ['4'] = N, ['5'] = N,
	['6'] = N, ['7'] = N, ['8'] = N, ['9'] = N,
	['+'] = C_NUM, ['-'] = C_NUM, ['.'] = C_NUM,
};
#undef W
#undef D
#undef N

const uchar *skip_ws(const uchar *p, const uchar *e)
{
	while (p < e) {
		if (ctab[*p] & C_WS)
			p++;
		else if (*p == '%')
			while (p < e && *p != '\n' && *p != '\r')
				p++;
		else
			break;
	}
	return p;
}

/* one word, name, string or bracket; always at least a byte */
const uchar *skip_token(const uchar *p, const uchar *e)
{
	int depth = 0;

	if (p >= e)
		return e;
	switch (*p) {
	case '(':
		while (p < e) {
			int c = *p++;
			if (c == '\\')
				p += p < e;
			else if (c == '(')
				depth++;
			else if (c == ')' && --depth == 0)
				break;
		}
		return p;
	case '<':
		if (p + 1 < e && p[1] == '<')
			return p + 2;
		while (p < e && *p != '>')
			p++;
		return p < e ? p + 1 : e;
	case '>':
		return p + (p + 1 < e && p[1] == '>' ? 2 : 1);
	case '[': case ']': case '{': case '}': case ')':
		return p + 1;
	}
	for (p++; p < e && !(ctab[*p] & (C_WS | C_DEL)); p++)
		;
	return p;
}

/* "12 0 R" at p: past it, or NULL */
static const uchar *is_ref(const uchar *p, const uchar *e, int *num)
{
	int i;

	if (num)
		*num = 0;
	for (i = 0; i < 2; i++) {
		if (p >= e || !(ctab[*p] & C_DIG))
			return NULL;
		while (p < e && (ctab[*p] & C_DIG)) {
			if (num && !i && *num < 100000000)
				*num = *num * 10 + *p - '0';
			p++;
		}
		if (p >= e || !(ctab[*p] & C_WS))
			return NULL;
		p = skip_ws(p, e);
	}
	if (p >= e || *p != 'R')
		return NULL;
	p++;
	return p >= e || (ctab[*p] & (C_WS | C_DEL)) ? p : NULL;
}

/* a whole value with everything in it */
const uchar *skip_value(const uchar *p, const uchar *e)
{
	const uchar *r;
	int depth = 0;

	p = skip_ws(p, e);
	if (p < e && (ctab[*p] & C_DIG) && (r = is_ref(p, e, NULL)))
		return r;
	do {
		p = skip_ws(p, e);
		if (p >= e)
			return e;
		if (*p == '[' || (*p == '<' && p + 1 < e && p[1] == '<'))
			depth++;
		else if (*p == ']' || (*p == '>' && p + 1 < e && p[1] == '>'))
			depth--;
		p = skip_token(p, e);
	} while (depth > 0);
	return p;
}

const uchar *get_num(const uchar *p, const uchar *e, double *v)
{
	static const double tens[] = { 1, .1, .01, .001, 1e-4, 1e-5, 1e-6, 1e-7, 1e-8, 1e-9 };
	int neg = 0, n = 0, digits = 0, frac = -1;
	double big = 0;

	while (p < e && (*p == '-' || *p == '+')) {
		neg |= *p == '-';
		p++;
	}
	for (; p < e; p++) {
		if (ctab[*p] & C_DIG) {
			if (frac >= 0 && digits >= 9)
				continue;
			if (digits >= 9) {	/* rare: more than an int holds */
				big = (big + n) * 10 + *p - '0';
				n = 0;
				continue;
			}
			n = n * 10 + *p - '0';
			if (n || frac >= 0)
				digits++;
			if (frac >= 0)
				frac++;
		} else if (*p == '.' && frac < 0) {
			frac = 0;
		} else if (*p != '-') {		/* "12-3": some programs write it */
			break;
		}
	}
	*v = big + n;
	if (frac > 0)
		*v = big + n * tens[frac > 9 ? 9 : frac];
	if (neg)
		*v = -*v;
	return p;
}

int ob_type(struct ob o)
{
	if (!o.p || o.p >= o.e)
		return T_NONE;
	switch (*o.p) {
	case '(':
		return T_STR;
	case '<':
		return o.p + 1 < o.e && o.p[1] == '<' ? T_DICT : T_STR;
	case '[':
		return T_ARR;
	case '/':
		return T_NAME;
	case 't': case 'f':
		return T_BOOL;
	}
	return ctab[*o.p] & C_NUM ? T_NUM : *o.p == 'n' ? T_NONE : T_WORD;
}

int ref_num(struct ob o)
{
	int n = 0;

	return o.p && is_ref(o.p, o.e, &n) ? n : 0;
}

/* does the name at p..e (after the slash) say key? #20 is a space */
static int name_eq(const uchar *p, const uchar *e, const char *key)
{
	for (; p < e; p++, key++) {
		int c = *p;
		if (c == '#' && e - p > 2) {
			int i, v = 0;
			for (i = 1; i <= 2; i++) {
				int d = p[i];
				v = v * 16 + (d <= '9' ? d - '0' : (d | 32) - 'a' + 10);
			}
			c = v & 255;
			p += 2;
		}
		if (c != (uchar)*key)
			return 0;
	}
	return !*key;
}

int ob_name(struct ob o, char *buf, int size)
{
	const uchar *p, *e;
	int n = 0;

	buf[0] = 0;
	if (ob_type(o) != T_NAME)
		return -1;
	e = skip_token(o.p, o.e);
	for (p = o.p + 1; p < e && n < size - 1; p++) {
		if (*p == '#' && e - p > 2) {
			char h[3] = { p[1], p[2], 0 };
			buf[n++] = strtol(h, NULL, 16);
			p += 2;
		} else {
			buf[n++] = *p;
		}
	}
	buf[n] = 0;
	return n;
}

int name_is(struct ob o, const char *s)
{
	return ob_type(o) == T_NAME && name_eq(o.p + 1, skip_token(o.p, o.e), s);
}

/* the start of a dictionary's insides, or NULL */
static const uchar *dict_in(struct ob d)
{
	return ob_type(d) == T_DICT ? d.p + 2 : NULL;
}

struct ob dict_raw(struct ob d, const char *key)
{
	const uchar *p = dict_in(d), *k, *v;
	struct ob r = { 0 };

	if (!p)
		return r;
	for (;;) {
		p = skip_ws(p, d.e);
		if (p >= d.e || *p == '>')
			return r;
		if (*p != '/') {		/* lost its place: go on */
			p = skip_value(p, d.e);
			continue;
		}
		k = p + 1;
		p = skip_token(p, d.e);
		v = skip_ws(p, d.e);
		if (v >= d.e || *v == '>')
			return r;
		if (name_eq(k, p, key)) {
			r = d;
			r.p = v;
			return r;
		}
		p = skip_value(v, d.e);
	}
}

struct ob dict_get(struct ob d, const char *key)
{
	return resolve(dict_raw(d, key));
}

struct ob dict_get2(struct ob d, const char *key, const char *brief)
{
	struct ob o = dict_raw(d, key);

	return resolve(o.p ? o : dict_raw(d, brief));
}

/* the value of a name as it stands in a page's commands; not resolved */
struct ob dict_name(struct ob d, const uchar *name, const uchar *e)
{
	struct ob n = { name, e, 0, 0 };
	char buf[128];

	ob_name(n, buf, sizeof(buf));
	return dict_raw(d, buf);
}

double ob_num(struct ob o, double none)
{
	double v;

	if (ob_type(o) != T_NUM)
		return none;
	get_num(o.p, o.e, &v);
	return v;
}

int ob_int(struct ob o, int none)
{
	double v = ob_num(o, none);

	return v > 2e9 ? 2000000000 : v < -2e9 ? -2000000000 : (int)v;
}

int ob_bool(struct ob o, int none)
{
	return ob_type(o) == T_BOOL ? *o.p == 't' : none;
}

static int hexval(int c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
	       c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

int ob_string(struct ob o, uchar *buf, int size)
{
	const uchar *p = o.p, *e;
	int n = 0;

	if (ob_type(o) != T_STR)
		return 0;
	e = skip_token(p, o.e);
	if (*p == '<') {
		int hi = -1;
		for (p++; p < e && n < size; p++) {
			int h = hexval(*p);
			if (h < 0)
				continue;
			if (hi < 0) {
				hi = h;
			} else {
				buf[n++] = hi << 4 | h;
				hi = -1;
			}
		}
		if (hi >= 0 && n < size)
			buf[n++] = hi << 4;
	} else {
		int depth = 0;
		for (p++; p < e && n < size; p++) {
			int c = *p;
			if (c == '(') {
				depth++;
			} else if (c == ')') {
				if (depth-- == 0)
					break;
			} else if (c == '\r') {
				if (p + 1 < e && p[1] == '\n')
					p++;
				c = '\n';
			} else if (c == '\\' && p + 1 < e) {
				c = *++p;
				if (c >= '0' && c <= '7') {
					int i, v = 0;
					for (i = 0; i < 3 && p < e && *p >= '0' && *p <= '7'; i++)
						v = v * 8 + *p++ - '0';
					p--;
					c = v & 255;
				} else if (c == '\n') {
					continue;
				} else if (c == '\r') {
					if (p + 1 < e && p[1] == '\n')
						p++;
					continue;
				} else {
					static const char f[] = "nrtbf", t[] = "\n\r\t\b\f";
					const char *q = strchr(f, c);
					if (c && q)
						c = t[q - f];
				}
			}
			buf[n++] = c;
		}
	}
	return o.num ? crypt_string(buf, n, o.num, o.gen) : n;
}

/* ---------- arrays ---------- */

struct iter arr_start(struct ob a)
{
	struct iter it = { NULL, a };

	if (ob_type(a) == T_ARR)
		it.p = a.p + 1;
	else if (ob_type(a) == T_DICT)
		it.p = a.p + 2;
	return it;
}

int arr_next(struct iter *it, struct ob *raw)
{
	if (!it->p)
		return 0;
	it->p = skip_ws(it->p, it->o.e);
	if (it->p >= it->o.e || *it->p == ']' || *it->p == '>') {
		it->p = NULL;
		return 0;
	}
	*raw = it->o;
	raw->p = it->p;
	it->p = skip_value(it->p, it->o.e);
	return 1;
}

int dict_next(struct iter *it, struct ob *key, struct ob *raw)
{
	do {
		if (!arr_next(it, key))
			return 0;
	} while (*key->p != '/');
	return arr_next(it, raw);
}

int arr_len(struct ob a)
{
	struct iter it = arr_start(a);
	struct ob v;
	int n = 0;

	while (arr_next(&it, &v))
		n++;
	return n;
}

struct ob arr_get(struct ob a, int i)
{
	struct iter it = arr_start(a);
	struct ob v, none = { 0 };

	while (arr_next(&it, &v))
		if (i-- == 0)
			return resolve(v);
	return none;
}

int arr_nums(struct ob a, double *v, int n)
{
	struct iter it = arr_start(a);
	struct ob o;
	int i = 0;

	while (i < n && arr_next(&it, &o))
		v[i++] = ob_num(resolve(o), 0);
	return i;
}

/* ---------- where the objects are ---------- */

struct xsec {			/* one run of numbers in a table */
	int first, n;
	const uchar *tab;
	int w[3], len;		/* a packed table's fields; len 0: text lines */
	struct xsec *next;
};

struct ostm {			/* an unpacked object stream */
	int num, n, first;
	uchar *buf;
	size_t len;
	struct ostm *next;
};

static const uchar *map, *map_end;	/* the file */
static const uchar *base;		/* its %PDF, which places count from */
static size_t map_len;
static struct xsec *secs, **sec_tail;
static struct ostm *ostms;
static struct ob trailer;
static unsigned *found;			/* rebuild(): where each object is */
static int nfound;
int doc_pages;
struct ob doc_root;

#define IN_STREAM	0x80000000u	/* found[]: in this object stream */

static void rebuild(void);
static struct ob obj_load(int num);

/* "num gen obj" at p: what comes after it, or NULL */
static const uchar *obj_head(const uchar *p, int num, int *gen)
{
	double a, b;

	p = skip_ws(p, map_end);
	if (p >= map_end || !(ctab[*p] & C_DIG))
		return NULL;
	p = skip_ws(get_num(p, map_end, &a), map_end);
	if (p >= map_end || !(ctab[*p] & C_DIG))
		return NULL;
	p = skip_ws(get_num(p, map_end, &b), map_end);
	if (map_end - p < 3 || memcmp(p, "obj", 3) || (num >= 0 && a != num))
		return NULL;
	*gen = (int)b;
	return skip_ws(p + 3, map_end);
}

static struct ob obj_at(size_t off, int num)
{
	struct ob o = { 0 };

	if (off < (size_t)(map_end - base)) {
		o.p = obj_head(base + off, num, &o.gen);
		o.e = map_end;
		o.num = num;
	}
	return o;
}

/* object num, number i (or wherever it is) in object stream s */
static struct ob obj_in_stream(int s, int num, int i)
{
	struct ob d, o = { 0 };
	struct ostm *t;
	const uchar *p, *e;
	int k, where = -1;

	for (t = ostms; t && t->num != s; t = t->next)
		;
	if (!t) {
		int b;
		d = obj_load(s);
		if (ob_type(d) != T_DICT)
			return o;
		b = mem_begin();
		t = mget(sizeof(*t));
		t->num = s;
		t->n = ob_int(dict_get(d, "N"), 0);
		t->first = ob_int(dict_get(d, "First"), 0);
		t->buf = stream_all(d, &t->len);
		mem_end(b, M_CACHE);
		if (!t->buf || t->first < 0 || (size_t)t->first > t->len) {
			t->n = 0;
			t->first = 0;
			t->len = 0;
		}
		t->next = ostms;
		ostms = t;
	}
	p = t->buf;
	e = p + t->first;
	for (k = 0; k < t->n && p < e; k++) {
		double a = -1, b = -1;
		p = get_num(skip_ws(p, e), e, &a);
		p = get_num(skip_ws(p, e), e, &b);
		if (a < 0)
			break;		/* not a number */
		if (a == num && b >= 0 && b < t->len - t->first) {
			where = (int)b;
			if (k == i || i < 0)
				break;
		}
	}
	if (where >= 0) {
		o.e = t->buf + t->len;
		o.p = skip_ws(t->buf + t->first + where, o.e);
	}
	return o;	/* num 0: nothing in it is locked by itself */
}

static struct ob obj_load(int num)
{
	struct ob o = { 0 };
	static int depth;
	struct xsec *s;

	if (num <= 0 || depth > 8)
		return o;
	if (found) {
		if (num >= nfound || !found[num])
			return o;
		if (!(found[num] & IN_STREAM))
			return obj_at(found[num], num);
		depth++;
		o = obj_in_stream(found[num] & ~IN_STREAM, num, -1);
		depth--;
		return o;
	}
	for (s = secs; s; s = s->next) {
		int i;
		const uchar *t;
		if (num < s->first || s->first < 0 || num - s->first >= s->n)
			continue;
		i = num - s->first;
		if (!s->len) {
			double off;
			t = s->tab + (size_t)i * 20;
			if (t[17] == 'f')
				continue;
			get_num(t, t + 10, &off);
			if (off <= 0)
				continue;
			o = obj_at((size_t)off, num);
		} else {
			unsigned f[3] = { 1, 0, 0 };
			int k, j;
			t = s->tab + (size_t)i * s->len;
			for (k = 0; k < 3; k++) {
				if (s->w[k])
					f[k] = 0;
				for (j = 0; j < s->w[k]; j++)
					f[k] = f[k] << 8 | *t++;
			}
			if (f[0] == 1) {
				o = obj_at(f[1], num);
			} else if (f[0] == 2) {
				depth++;
				o = obj_in_stream(f[1], num, f[2]);
				depth--;
				if (!o.p)
					return o;
			} else {
				continue;
			}
		}
		if (o.p)
			return o;
		rebuild();		/* the table is wrong */
		return obj_load(num);
	}
	return o;
}

struct ob resolve(struct ob o)
{
	struct ob none = { 0 };
	int n, depth = 0;

	while ((n = ref_num(o)) > 0) {
		if (++depth > 16)
			return none;
		o = obj_load(n);
	}
	return o;
}

static void add_sec(struct xsec *s)
{
	*sec_tail = s;
	sec_tail = &s->next;
	s->next = NULL;
}

/* a trailer's keys; the first (newest) one counts */
static void take_trailer(struct ob t)
{
	if (!trailer.p && ob_type(t) == T_DICT && dict_raw(t, "Root").p)
		trailer = t;
}

/* a packed table: the stream object at o */
static int xref_stream(struct ob o)
{
	struct ob idx;
	struct iter it;
	double w[3] = { 0, 0, 0 }, r[2];
	const uchar *tab;
	size_t n;
	int i, len = 0, pair = 0;

	if (ob_type(o) != T_DICT || arr_nums(dict_get(o, "W"), w, 3) != 3)
		return 0;
	for (i = 0; i < 3; i++) {
		if (w[i] < 0 || w[i] > 8)
			return 0;
		len += (int)w[i];
	}
	if (!len)
		return 0;
	o.num = 0;			/* never locked */
	mem_tag = M_DOC;
	tab = stream_all(o, &n);
	if (!tab)
		return 0;
	idx = dict_get(o, "Index");
	it = arr_start(idx);
	for (;;) {
		struct xsec *s;
		if (idx.p) {
			struct ob v;
			for (i = 0; i < 2 && arr_next(&it, &v); i++)
				r[i] = ob_num(resolve(v), 0);
			if (i < 2)
				break;
		} else {
			if (pair)
				break;
			r[0] = 0;
			r[1] = ob_num(dict_get(o, "Size"), 0);
		}
		pair++;
		if (r[0] < 0 || r[1] < 1 || r[0] > 1e8 || r[1] > 1e8)
			continue;
		s = mget(sizeof(*s));
		s->first = (int)r[0];
		s->n = (int)r[1];
		if ((size_t)s->n > n / len)
			s->n = n / len;
		s->tab = tab;
		for (i = 0; i < 3; i++)
			s->w[i] = (int)w[i];
		s->len = len;
		tab += (size_t)s->n * len;
		n -= (size_t)s->n * len;
		add_sec(s);
	}
	mem_tag = M_PAGE;
	return 1;
}

/* the table at p and the older ones it points to: 0 something is wrong */
static int read_xref(size_t off)
{
	int turns;

	for (turns = 0; turns < 200; turns++) {
		const uchar *p;
		struct ob t = { 0 };
		double prev;

		if (off >= (size_t)(map_end - base))
			return turns > 0 && trailer.p;
		p = skip_ws(base + off, map_end);
		if (map_end - p > 4 && !memcmp(p, "xref", 4)) {
			p = skip_ws(p + 4, map_end);
			while (p < map_end && (ctab[*p] & C_DIG)) {
				double a, b;
				struct xsec *s;
				p = skip_ws(get_num(p, map_end, &a), map_end);
				p = get_num(p, map_end, &b);
				p = skip_ws(p, map_end);
				if (b == 0)
					continue;
				if (a < 0 || b < 0 || b > (map_end - p) / 20 + 1)
					return 0;
				/* lines must be 20 bytes, or it can't be read in place */
				if (map_end - p < 19 || p[10] != ' ' ||
				    (p[17] != 'n' && p[17] != 'f') ||
				    (b > 1 && (map_end - p < 40 || !(ctab[p[20]] & C_DIG) ||
					       p[30] != ' ')))
					return 0;
				/* some files count from 1 but list object 0 first */
				if (a == 1 && p[17] == 'f' && !memcmp(p + 11, "65535", 5))
					a = 0;
				mem_tag = M_DOC;
				s = mget(sizeof(*s));
				mem_tag = M_PAGE;
				s->first = (int)a;
				s->n = (int)b;
				s->tab = p;
				add_sec(s);
				p += (size_t)b * 20;
				if (p > map_end)
					return 0;
				p = skip_ws(p - 1, map_end);
			}
			if (map_end - p < 7 || memcmp(p, "trailer", 7))
				return 0;
			t.p = skip_ws(p + 7, map_end);
			t.e = map_end;
			take_trailer(t);
			prev = ob_num(dict_raw(t, "XRefStm"), -1);
			if (prev > 0 && prev < map_end - base)
				xref_stream(obj_at((size_t)prev, -1));
		} else {
			t = obj_at(off, -1);
			if (!t.p || !xref_stream(t))
				return 0;
			t.num = 0;
			take_trailer(t);
		}
		prev = ob_num(dict_raw(t, "Prev"), -1);
		if (prev <= 0 || prev == off)
			break;
		off = (size_t)prev;
		tick();
	}
	return trailer.p != NULL;
}

static void note(int num, unsigned where)
{
	if (num <= 0 || num > 8000000)
		return;
	if (num >= nfound) {
		int n = num + num / 2 + 256;
		int t = mem_tag;
		mem_tag = M_DOC;
		found = mgrow(found, n * sizeof(*found));
		mem_tag = t;
		memset(found + nfound, 0, (n - nfound) * sizeof(*found));
		nfound = n;
	}
	found[num] = where;
}

/* no usable table: look at the whole file for objects */
static void rebuild(void)
{
	const uchar *p, *e = map_end;
	struct ob old = trailer;
	int i, n;

	if (found)
		return;
	base = map;
	trailer.p = NULL;
	note(1, 0);
	for (p = map; p < e; p++) {
		const uchar *q;
		int num, gen, k;
		/* every "obj" with two numbers before it */
		p = memchr(p, 'o', e - p);
		if (!p)
			break;
		tick();
		if (e - p < 4 || p[1] != 'b' || p[2] != 'j' || p == map ||
		    !(ctab[p[-1]] & (C_WS | C_DIG)))
			continue;
		q = p;
		for (k = 0; k < 2; k++) {
			while (q > map && (ctab[q[-1]] & C_WS))
				q--;
			if (q == map || !(ctab[q[-1]] & C_DIG))
				break;
			while (q > map && (ctab[q[-1]] & C_DIG))
				q--;
		}
		if (k < 2)
			continue;
		num = atoi((const char *)q);	/* ends at the space after it */
		if (obj_head(q, num, &gen))
			note(num, q - map);
	}
	/* trailers, the last one first */
	for (p = e - 7; p > map && !trailer.p; p--) {
		struct ob t = { 0 };
		if (!((size_t)p & 1023))
			tick();
		if (*p != 't' || memcmp(p, "trailer", 7))
			continue;
		t.p = skip_ws(p + 7, e);
		t.e = e;
		take_trailer(t);
	}
	/* what is in object streams, and a catalog or a packed table's keys */
	n = nfound;
	for (i = 1; i < n; i++) {
		struct ob o, t;
		size_t len;
		uchar *b;
		const uchar *s;
		int k, cnt;
		if (!found[i] || (found[i] & IN_STREAM))
			continue;
		o = obj_at(found[i], i);
		t = dict_raw(o, "Type");
		if (!trailer.p && name_is(t, "XRef"))
			take_trailer(o);
		if (!name_is(t, "ObjStm"))
			continue;
		b = stream_all(o, &len);
		cnt = ob_int(dict_get(o, "N"), 0);
		for (s = b, k = 0; b && k < cnt && s < b + len; k++) {
			double a = 0, w = 0;
			const uchar *was = s;
			s = get_num(skip_ws(s, b + len), b + len, &a);
			s = get_num(skip_ws(s, b + len), b + len, &w);
			if (s == was)
				break;		/* not a number */
			if (a > 0 && a < 8000000 && (a >= nfound || !found[(int)a]))
				note((int)a, IN_STREAM | i);
		}
		mfree(b);
		tick();
	}
	if (!trailer.p)
		trailer = old;
	if (!trailer.p || ob_type(dict_get(trailer, "Root")) != T_DICT) {
		static uchar root[40];
		for (i = 1; i < nfound; i++)
			if (found[i] && name_is(dict_raw(obj_load(i), "Type"), "Catalog")) {
				n = snprintf((char *)root, sizeof(root), "<</Root %d 0 R>>", i);
				trailer.p = root;
				trailer.e = root + n;
				trailer.num = 0;
			}
	}
}

void doc_trim(void)
{
	size_t n = 0;
	struct ostm *t, *x;

	for (t = ostms; t; t = t->next)
		n += t->len;
	if (n < (512L << 10))
		return;
	for (t = ostms; t; t = x) {
		x = t->next;
		mfree(t->buf);
		mfree(t);
	}
	ostms = NULL;
}

/* ---------- pages ---------- */

/* the pages under a node, by its /Count or by looking */
static int count_pages(struct ob node, int depth)
{
	struct iter it;
	struct ob k;
	int n = ob_int(dict_get(node, "Count"), -1), sum = 0;

	if (n > 0 && n < 1000000)
		return n;
	if (depth > 20)
		return 0;
	it = arr_start(dict_get(node, "Kids"));
	while (arr_next(&it, &k)) {
		k = resolve(k);
		sum += dict_raw(k, "Kids").p ? count_pages(k, depth + 1) : ob_type(k) == T_DICT;
		tick();
	}
	return sum;
}

static void inherit(struct ob node, struct doc_page *pg, struct ob *mbox, struct ob *cbox)
{
	struct ob o;

	if ((o = dict_get(node, "Resources")).p)
		pg->res = o;
	if ((o = dict_get(node, "MediaBox")).p)
		*mbox = o;
	if ((o = dict_get(node, "CropBox")).p)
		*cbox = o;
	if ((o = dict_get(node, "Rotate")).p)
		pg->rot = ob_int(o, 0);
}

static int get_box(struct ob o, double b[4])
{
	double v[4], t;
	int i;

	if (arr_nums(o, v, 4) != 4)
		return 0;
	for (i = 0; i < 2; i++)
		if (v[i] > v[i + 2]) {
			t = v[i];
			v[i] = v[i + 2];
			v[i + 2] = t;
		}
	if (v[2] - v[0] < 1 || v[3] - v[1] < 1)
		return 0;
	memcpy(b, v, sizeof(v));
	return 1;
}

int doc_page(int n, struct doc_page *pg)
{
	struct ob node = dict_get(doc_root, "Pages"), mbox = { 0 }, cbox = { 0 }, k;
	double c[4];
	int depth, i;

	memset(pg, 0, sizeof(*pg));
	if (n < 0)
		return 0;
	for (depth = 0; depth < 40; depth++) {
		struct iter it = arr_start(dict_get(node, "Kids"));
		inherit(node, pg, &mbox, &cbox);
		if (!it.p) {		/* a page */
			if (ob_type(node) != T_DICT || n)
				return 0;
			break;
		}
		for (;;) {
			if (!arr_next(&it, &k))
				return 0;
			k = resolve(k);
			if (ob_type(k) != T_DICT)
				continue;
			i = dict_raw(k, "Kids").p ? count_pages(k, depth) : 1;
			if (n < i)
				break;
			n -= i;
		}
		node = k;
	}
	pg->dict = node;
	if (!get_box(mbox, pg->box)) {
		pg->box[0] = pg->box[1] = 0;
		pg->box[2] = 612;
		pg->box[3] = 792;
	}
	if (get_box(cbox, c)) {
		/* only what the sheet has too */
		for (i = 0; i < 2; i++) {
			if (c[i] < pg->box[i])
				c[i] = pg->box[i];
			if (c[i + 2] > pg->box[i + 2])
				c[i + 2] = pg->box[i + 2];
		}
		if (c[2] - c[0] >= 1 && c[3] - c[1] >= 1)
			memcpy(pg->box, c, sizeof(c));
	}
	pg->rot = ((pg->rot % 360) + 360) % 360 / 90 * 90;
	return 1;
}

/* ---------- opening ---------- */

void doc_close(void)
{
	mem_drop(M_DOC);
	if (map)
		munmap((void *)map, map_len);
	map = map_end = base = NULL;
	secs = NULL;
	sec_tail = &secs;
	ostms = NULL;
	found = NULL;
	nfound = 0;
	trailer.p = doc_root.p = NULL;
	doc_pages = 0;
	crypt_none();
}

static int root_ok(void)
{
	doc_root = dict_get(trailer, "Root");
	return ob_type(dict_get(doc_root, "Pages")) == T_DICT;
}

int doc_open(const char *file)
{
	struct stat sb;
	const uchar *p, *lo;
	struct ob enc;
	int fd;
	volatile int ok = 0;

	doc_close();
	fail_why = NULL;
	fd = open(file, O_RDONLY | O_CLOEXEC);
	if (fd < 0 || fstat(fd, &sb) < 0) {
		fail_why = "The file can't be read.";
		if (fd >= 0)
			close(fd);
		return -1;
	}
	map_len = sb.st_size;
	if (sb.st_size < 32 || (sb.st_size >> 30)) {
		fail_why = sb.st_size < 32 ? "This is not a PDF document." : too_large;
		close(fd);
		return -1;
	}
	map = mmap(NULL, map_len, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (map == MAP_FAILED) {
		map = NULL;
		fail_why = too_large;
		return -1;
	}
	if (setjmp(trap)) {
		const char *why = fail_why;
		doc_close();
		fail_why = why;
		return -1;
	}
	map_end = map + map_len;
	base = map;
	for (p = map; p < map + 1024 && p + 5 < map_end; p++)
		if (!memcmp(p, "%PDF-", 5)) {
			base = p;
			break;
		}
	lo = map_len > 2048 ? map_end - 2048 : map;
	for (p = map_end - 9; p >= lo; p--)
		if (!memcmp(p, "startxref", 9)) {
			double off;
			get_num(skip_ws(p + 9, map_end), map_end, &off);
			ok = off > 0 && read_xref((size_t)off);
			if (!ok && base != map) {
				/* places counted from the file's start */
				secs = NULL;
				sec_tail = &secs;
				trailer.p = NULL;
				base = map;
				ok = off > 0 && read_xref((size_t)off);
			}
			break;
		}
	if (!ok)
		rebuild();
	enc = dict_raw(trailer, "Encrypt");
	if (enc.p) {
		struct ob id = arr_get(dict_get(trailer, "ID"), 0);
		enc = resolve(enc);
		if (enc.p && !crypt_open(enc, id))
			fail("It is locked with a password.");
	}
	if (!root_ok()) {
		rebuild();
		if (!root_ok())
			fail(p >= lo || base != map || found[1] ? "The document is damaged." :
			     "This is not a PDF document.");
	}
	doc_pages = count_pages(dict_get(doc_root, "Pages"), 0);
	if (doc_pages < 1)
		fail("There are no pages in it.");
	return 0;
}
