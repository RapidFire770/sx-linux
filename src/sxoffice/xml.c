/*
 * xml.c - reading XML piece by piece: what opens, the text, what closes. It
 * reads what the office programs write and doesn't check it. Names keep the
 * short prefix they have in the file (text:p, w:r); every program uses the
 * same ones.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "office.h"

struct xml *xml_open(struct zip *z, const char *name)
{
	struct zin *f = zin_open(z, name);
	struct xml *x;

	if (!f)
		return NULL;
	x = xalloc(sizeof(*x));
	x->f = f;
	x->p = x->end = x->in;
	x->name = "";
	return x;
}

void xml_close(struct xml *x)
{
	if (!x)
		return;
	zin_close(x->f);
	buf_free(&x->text);
	buf_free(&x->tag);
	free(x);
}

static int fill(struct xml *x)
{
	int n = zin_read(x->f, x->in, sizeof(x->in));

	x->p = x->in;
	x->end = x->in + n;
	return n;
}

static inline int get(struct xml *x)
{
	return x->p < x->end || fill(x) ? *x->p++ : -1;
}

/* &amp; and the like, in place; the new length */
static int entities(char *s, int n)
{
	char *q = memchr(s, '&', n), *o = q, *end = s + n;

	if (!q)
		return n;
	while (q < end) {
		char *e;
		int c = 0;

		if (*q != '&' || !(e = memchr(q, ';', end - q > 12 ? 12 : end - q))) {
			*o++ = *q++;
			continue;
		}
		*e = 0;
		if (q[1] == '#')
			c = q[2] == 'x' || q[2] == 'X' ? strtol(q + 3, NULL, 16) : atoi(q + 2);
		else if (!strcmp(q + 1, "amp"))
			c = '&';
		else if (!strcmp(q + 1, "lt"))
			c = '<';
		else if (!strcmp(q + 1, "gt"))
			c = '>';
		else if (!strcmp(q + 1, "quot"))
			c = '"';
		else if (!strcmp(q + 1, "apos"))
			c = '\'';
		if (c > 0 && c < 0x110000)
			o += u8_put(o, c);
		q = e + 1;
	}
	return o - s;
}

/* a tag: its name and the places of its attributes in x->tag */
static int tag(struct xml *x)
{
	struct buf *b = &x->tag;
	int c, q = 0, i, n;

	b->n = 0;
	for (;;) {
		char k;

		/* up to the end of the piece at once */
		while (x->p < x->end && (c = *x->p, q ? c != q : c != '>' && c != '"' && c != '\'')) {
			const uchar *s = x->p;

			while (x->p < x->end && (c = *x->p, q ? c != q : c != '>' && c != '"' && c != '\''))
				x->p++;
			buf_add(b, (const char *)s, x->p - s);
		}
		c = get(x);
		if (c < 0)
			return 0;
		if (c == '>' && !q) {
			/* a comment ends with --> */
			if (b->n >= 3 && !memcmp(b->s, "!--", 3) &&
			    (b->n < 5 || memcmp(b->s + b->n - 2, "--", 2))) {
				buf_add(b, ">", 1);
				continue;
			}
			break;
		}
		k = c;
		buf_add(b, &k, 1);
		if (q ? c == q : c == '"' || c == '\'') {	/* not the other sort inside */
			if (b->n >= 3 && !memcmp(b->s, "!--", 3))
				q = 0;
			else
				q = q ? 0 : c;
		}
	}
	buf_add(b, "", 0);
	x->natt = 0;
	n = b->n;
	if (n && b->s[n - 1] == '/' && b->s[0] != '/') {
		x->shut = 1;
		b->s[--n] = 0;
	}
	for (i = 0; i < n && (uchar)b->s[i] > ' '; i++)
		;
	while (i < n) {
		int a, v;

		b->s[i++] = 0;
		while (i < n && (uchar)b->s[i] <= ' ')
			i++;
		a = i;
		while (i < n && b->s[i] != '=' && (uchar)b->s[i] > ' ')
			i++;
		if (i >= n)
			break;
		v = i;
		while (i < n && b->s[i] != '"' && b->s[i] != '\'')
			i++;
		if (i >= n)
			break;
		b->s[v] = 0;
		q = b->s[i++];
		v = i;
		while (i < n && b->s[i] != q)
			i++;
		b->s[v + entities(b->s + v, i - v)] = 0;
		if (x->natt < 64) {
			x->at[x->natt][0] = a;
			x->at[x->natt++][1] = v;
		}
	}
	return 1;
}

int xml_next(struct xml *x)
{
	int c;

	if (x->again) {
		c = x->again;
		x->again = 0;
		return c;
	}
	if (x->shut) {
		x->shut = 0;
		return XML_CLOSE;	/* depth goes down at the next one */
	}
	if (x->name == NULL)
		return XML_END;
	for (;;) {
		x->text.n = 0;
		c = get(x);
		if (c < 0) {
			x->name = NULL;
			return XML_END;
		}
		if (c != '<') {
			int blank = 1;

			x->p--;
			do {
				const uchar *s = x->p, *e = memchr(s, '<', x->end - s);

				if (!e)
					e = x->end;
				for (; blank && x->p < e; x->p++)
					blank = *x->p <= ' ';
				buf_add(&x->text, (const char *)s, e - s);
				x->p = e;
			} while (x->p >= x->end && fill(x));
			if (blank && !x->space)
				continue;
			x->text.n = entities(x->text.s, x->text.n);
			x->text.s[x->text.n] = 0;
			return XML_TEXT;
		}
		if (!tag(x)) {
			x->name = NULL;
			return XML_END;
		}
		x->name = x->tag.s;
		if (*x->name == '?' || *x->name == '!')
			continue;
		if (*x->name == '/') {
			x->name++;
			x->depth--;
			return XML_CLOSE;
		}
		x->depth++;
		if (x->shut)
			x->depth--;	/* it is closed at once */
		return XML_OPEN;
	}
}

const char *xml_att(struct xml *x, const char *name)
{
	int i;

	for (i = 0; i < x->natt; i++)
		if (!strcmp(x->tag.s + x->at[i][0], name))
			return x->tag.s + x->at[i][1];
	return NULL;
}

void xml_skip(struct xml *x)
{
	int d = 1, k;

	while (d > 0 && (k = xml_next(x)) != XML_END)
		d += k == XML_OPEN ? 1 : k == XML_CLOSE ? -1 : 0;
}

/* ---------- writing ---------- */

/* small pieces are put together first */
static char pile[2048];
static int npile;

void xw_flush(void)
{
	if (npile)
		zout_put(pile, npile);
	npile = 0;
}

static void add(const char *s, int n)
{
	if (npile + n > (int)sizeof(pile))
		xw_flush();
	if (n > (int)sizeof(pile)) {
		zout_put(s, n);
		return;
	}
	memcpy(pile + npile, s, n);
	npile += n;
}

void xw(const char *s)
{
	add(s, strlen(s));
}

void xwf(const char *f, ...)
{
	char t[600];
	va_list a;

	va_start(a, f);
	vsnprintf(t, sizeof(t), f, a);
	va_end(a);
	xw(t);
}

void xw_text(const char *s, int n)
{
	int i, from = 0;

	if (n < 0)
		n = strlen(s);
	for (i = 0; i <= n; i++) {
		const char *e = NULL;

		if (i < n) {
			switch (s[i]) {
			case '&': e = "&amp;"; break;
			case '<': e = "&lt;"; break;
			case '>': e = "&gt;"; break;
			case '"': e = "&quot;"; break;
			default:
				if ((uchar)s[i] >= ' ' || s[i] == '\t' || s[i] == '\n')
					continue;
				e = "";		/* not allowed in XML */
			}
		}
		if (i > from)
			add(s + from, i - from);
		if (e)
			xw(e);
		from = i + 1;
	}
}

void xw_u16(const u16 *s, int n)
{
	char t[3 * 128];
	int k;

	while (n > 0) {
		k = n > 127 ? 127 : n;
		if (k < n && s[k - 1] >= 0xD800 && s[k - 1] < 0xDC00)
			k++;		/* both halves of a letter */
		xw_text(t, u8_of(s, k, t));
		s += k;
		n -= k;
	}
}
