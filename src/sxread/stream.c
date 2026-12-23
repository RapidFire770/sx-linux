/*
 * stream.c - the packed data in a PDF (part of the PDF Reader, see pdf.h).
 *
 * A stream is a chain of filters, each a struct st that takes bytes from
 * the one below it when its own run out (fill). So a big picture passes
 * through in pieces and is never in memory whole. Pictures' own formats
 * (JPEG and such) end the chain: page.c reads those.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <string.h>
#include "pdf.h"

/* ---------- the chain ---------- */

static int no_fill(struct st *s)
{
	(void)s;
	return 0;
}

static struct st *st_new(struct st *src, int (*fill)(struct st *), size_t x, size_t y)
{
	struct st *s = mget(sizeof(*s));

	s->src = src;
	s->fill = fill;
	s->x = x ? mget(x) : NULL;
	s->y = y ? mget(y) : NULL;
	return s;
}

struct st *st_mem(const uchar *p, size_t n)
{
	struct st *s = st_new(NULL, no_fill, 0, 0);

	s->p = p;
	s->e = p + n;
	return s;
}

void st_free(struct st *s)
{
	while (s) {
		struct st *n = s->src;
		mfree(s->x);
		mfree(s->y);
		mfree(s);
		s = n;
	}
}

size_t st_read(struct st *s, uchar *buf, size_t n)
{
	size_t got = 0, k;

	while (got < n) {
		if (s->p >= s->e && !s->fill(s))
			break;
		k = s->e - s->p;
		if (k > n - got)
			k = n - got;
		memcpy(buf + got, s->p, k);
		s->p += k;
		got += k;
	}
	return got;
}

uchar *st_all(struct st *s, size_t *n)
{
	uchar *b = NULL;
	size_t cap = 0, len = 0;

	for (;;) {
		size_t k;
		if (s->p >= s->e && !s->fill(s))
			break;
		k = s->e - s->p;
		if (len + k + 1 > cap) {
			cap = len + k + 1 + (cap < 65536 ? cap : cap / 4);
			b = mgrow(b, cap);
		}
		memcpy(b + len, s->p, k);
		len += k;
		s->p = s->e;
		tick();
	}
	if (!b)
		b = mget(1);
	b = mgrow(b, len + 1);
	b[len] = 0;
	*n = len;
	return b;
}

/* ---------- Flate ---------- */

#define WIN	32768u			/* how far back a copy may reach */
#define FBUF	(WIN + 16384u)
#define LBITS	9
#define DBITS	7

struct huff {
	unsigned short count[16], first[16], at[16];	/* the long codes */
};

struct infl {
	unsigned long bits;
	int nbits;
	unsigned pos;
	int state;			/* 0 a block's start, 1 plain, 2 packed, 3 done */
	int last, left;
	struct huff hl, hd;
	unsigned short lsym[288], dsym[32];
	unsigned short lfast[1 << LBITS], dfast[1 << DBITS];	/* symbol << 4 | length */
};

/* the tables for codes of these lengths */
static void huff_make(struct huff *h, unsigned short *sym, unsigned short *fast, int fbits,
		      const uchar *len, int n)
{
	unsigned short next[16];
	int i, code = 0, at = 0;

	memset(h, 0, sizeof(*h));
	memset(fast, 0, sizeof(*fast) << fbits);
	for (i = 0; i < n; i++)
		h->count[len[i]]++;
	h->count[0] = 0;
	for (i = 1; i < 16; i++) {
		code = (code + h->count[i - 1]) << 1;
		h->first[i] = code;
		h->at[i] = at;
		next[i] = code;
		at += h->count[i];
	}
	for (i = 0; i < n; i++) {
		int l = len[i], c, r, k;
		if (!l)
			continue;
		c = next[l]++;
		sym[h->at[l] + c - h->first[l]] = i;
		if (l > fbits)
			continue;
		for (r = 0, k = 0; k < l; k++)	/* they come lowest bit first */
			r |= (c >> k & 1) << (l - 1 - k);
		for (; r < 1 << fbits; r += 1 << l)
			fast[r] = i << 4 | l;
	}
}

static int in_byte(struct st *s)
{
	return st_get(s->src);
}

static int get_bits(struct st *s, struct infl *z, int n)
{
	int v;

	while (z->nbits < n) {
		int c = in_byte(s);
		if (c < 0) {
			z->state = 3;
			c = 0;
		}
		z->bits |= (unsigned long)c << z->nbits;
		z->nbits += 8;
	}
	v = z->bits & ((1ul << n) - 1);
	z->bits >>= n;
	z->nbits -= n;
	return v;
}

/* a code too long for the quick table */
static int slow_code(unsigned long bits, const struct huff *h, const unsigned short *sym,
		     int *len)
{
	int c = 0, l;

	for (l = 1; l < 16; l++) {
		c = c << 1 | (bits & 1);
		bits >>= 1;
		if (c - h->first[l] < h->count[l] && c >= h->first[l]) {
			*len = l;
			return sym[h->at[l] + c - h->first[l]];
		}
	}
	return -1;
}

static int block_start(struct st *s, struct infl *z)
{
	static const uchar order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2,
					 14, 1, 15 };
	uchar len[320];
	int kind, i;

	if (z->last)
		return 0;
	z->last = get_bits(s, z, 1);
	kind = get_bits(s, z, 2);
	if (z->state == 3 || kind == 3)
		return 0;
	if (kind == 0) {
		int n;
		get_bits(s, z, z->nbits & 7);
		n = get_bits(s, z, 16);
		get_bits(s, z, 16);
		z->left = n;
		z->state = z->state == 3 ? 3 : 1;
		return z->state == 1;
	}
	memset(len, 0, sizeof(len));
	if (kind == 1) {
		for (i = 0; i < 288; i++)
			len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
		huff_make(&z->hl, z->lsym, z->lfast, LBITS, len, 288);
		memset(len, 5, 30);
		huff_make(&z->hd, z->dsym, z->dfast, DBITS, len, 30);
	} else {
		int nl = get_bits(s, z, 5) + 257, nd = get_bits(s, z, 5) + 1;
		int nc = get_bits(s, z, 4) + 4, l;
		for (i = 0; i < nc; i++)
			len[order[i]] = get_bits(s, z, 3);
		huff_make(&z->hd, z->dsym, z->dfast, DBITS, len, 19);
		memset(len, 0, sizeof(len));
		if (nl > 286 || nd > 30)
			return 0;
		for (i = 0; i < nl + nd; ) {
			int c, r, v = 0;
			while (z->nbits < 7) {
				c = in_byte(s);
				if (c < 0)
					return 0;
				z->bits |= (unsigned long)c << z->nbits;
				z->nbits += 8;
			}
			c = z->dfast[z->bits & ((1 << DBITS) - 1)];
			l = c & 15;
			if (!l)
				return 0;
			z->bits >>= l;
			z->nbits -= l;
			c >>= 4;
			if (c < 16) {
				len[i++] = c;
				continue;
			}
			if (c == 16) {
				if (!i)
					return 0;
				v = len[i - 1];
				r = 3 + get_bits(s, z, 2);
			} else if (c == 17) {
				r = 3 + get_bits(s, z, 3);
			} else {
				r = 11 + get_bits(s, z, 7);
			}
			if (i + r > nl + nd)
				return 0;
			memset(len + i, v, r);
			i += r;
		}
		huff_make(&z->hl, z->lsym, z->lfast, LBITS, len, nl);
		huff_make(&z->hd, z->dsym, z->dfast, DBITS, len + nl, nd);
	}
	z->state = z->state == 3 ? 3 : 2;
	return z->state == 2;
}

/*
 * Unpack until the buffer is full. This loop is where the time of a page
 * of text and most pictures goes, so what it uses is in local variables,
 * and the input is read straight from the stream below.
 */
static void packed(struct st *s, struct infl *z)
{
	static const unsigned short lbase[31] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23,
		27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258, 0, 0 };
	static const uchar lext[31] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
		4, 4, 4, 4, 5, 5, 5, 5, 0, 0, 0 };
	static const unsigned short dbase[32] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97,
		129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289,
		16385, 24577, 0, 0 };
	static const uchar dext[32] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
		9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 0, 0 };
	struct st *src = s->src;
	const uchar *p = src->p, *e = src->e;
	unsigned long b = z->bits;
	int n = z->nbits, pad = 0;
	uchar *buf = s->y;
	unsigned pos = z->pos;

/* at least k bits in b; past the end come zeros, a few are fine */
#define NEED(k) \
	while (n < (k)) { \
		if (p >= e) { \
			src->p = p; \
			if (src->fill(src)) { \
				p = src->p; \
				e = src->e; \
			} else if (++pad > 8) { \
				z->state = 3; \
				goto out; \
			} else { \
				n += 8; \
				continue; \
			} \
		} \
		b |= (unsigned long)*p++ << n; \
		n += 8; \
	}
	while (pos < FBUF - 258) {
		unsigned t, len, d;
		int l, c;

		NEED(15);
		t = z->lfast[b & ((1 << LBITS) - 1)];
		l = t & 15;
		c = t >> 4;
		if (!l && (c = slow_code(b, &z->hl, z->lsym, &l)) < 0) {
			z->state = 3;
			break;
		}
		b >>= l;
		n -= l;
		if (c < 256) {
			buf[pos++] = c;
			continue;
		}
		if (c == 256) {
			z->state = 0;
			break;
		}
		c -= 257;
		len = lbase[c];
		if (lext[c]) {
			NEED(lext[c]);
			len += b & ((1u << lext[c]) - 1);
			b >>= lext[c];
			n -= lext[c];
		}
		NEED(15);
		t = z->dfast[b & ((1 << DBITS) - 1)];
		l = t & 15;
		c = t >> 4;
		if (!l && (c = slow_code(b, &z->hd, z->dsym, &l)) < 0) {
			z->state = 3;
			break;
		}
		b >>= l;
		n -= l;
		d = dbase[c];
		if (dext[c]) {
			NEED(dext[c]);
			d += b & ((1u << dext[c]) - 1);
			b >>= dext[c];
			n -= dext[c];
		}
		if (!d || d > pos || !len) {
			z->state = 3;
			break;
		}
		if (d >= len) {
			memcpy(buf + pos, buf + pos - d, len);
			pos += len;
		} else {
			uchar *o = buf + pos;
			pos += len;
			do {
				*o = *(o - d);
				o++;
			} while (--len);
		}
	}
out:
#undef NEED
	src->p = p;
	z->bits = b;
	z->nbits = n;
	z->pos = pos;
}

static int flate_fill(struct st *s)
{
	struct infl *z = s->x;
	uchar *buf = s->y;
	unsigned from;

	if (z->pos >= FBUF - 258) {
		memmove(buf, buf + z->pos - WIN, WIN);
		z->pos = WIN;
	}
	from = z->pos;
	while (z->pos == from || z->pos < FBUF - 8192) {
		if (z->state == 0 && !block_start(s, z))
			z->state = 3;
		if (z->state == 3)
			break;
		if (z->state == 1) {
			while (z->left > 0 && z->pos < FBUF - 258) {
				int c = z->nbits >= 8 ? get_bits(s, z, 8) : in_byte(s);
				if (c < 0) {
					z->state = 3;
					break;
				}
				buf[z->pos++] = c;
				z->left--;
			}
			if (!z->left && z->state == 1)
				z->state = 0;
			if (z->pos >= FBUF - 258)
				break;
		} else {
			packed(s, z);
		}
	}
	tick();
	s->p = buf + from;
	s->e = buf + z->pos;
	return z->pos > from;
}

static struct st *st_flate(struct st *src)
{
	struct st *s = st_new(src, flate_fill, sizeof(struct infl), FBUF);
	int a, b;

	/* the two bytes of a zlib header; a few files leave them out */
	while (src->e - src->p < 2 && src->fill(src))
		;
	if (src->e - src->p >= 2) {
		a = src->p[0];
		b = src->p[1];
		if ((a & 15) == 8 && (a >> 4) <= 7 && (a << 8 | b) % 31 == 0)
			src->p += 2;
		else if ((a == '\n' || a == '\r') && (b & 15) == 8)
			src->p += 3;	/* a line end too many before the data */
	}
	return s;
}

/* ---------- LZW ---------- */

struct lzw {
	unsigned long bits;
	int nbits, width, next, prev, early, done;
	unsigned short link[4097];
	uchar last[4097], first[4097];
	uchar out[8192 + 4100];
};

static int lzw_fill(struct st *s)
{
	struct lzw *z = s->x;
	int pos = 0;

	while (pos < 8192 && !z->done) {
		int code, c, n;
		uchar *o;
		while (z->nbits < z->width) {
			c = st_get(s->src);
			if (c < 0) {
				z->done = 1;
				goto out;
			}
			z->bits = z->bits << 8 | c;
			z->nbits += 8;
		}
		code = z->bits >> (z->nbits - z->width) & ((1 << z->width) - 1);
		z->nbits -= z->width;
		if (code == 256) {
			z->width = 9;
			z->next = 258;
			z->prev = -1;
			continue;
		}
		if (code == 257 || code > z->next || (code == z->next && z->prev < 0)) {
			z->done = 1;
			break;
		}
		if (z->prev >= 0 && z->next < 4096) {
			/* the word before this one plus this one's first letter */
			z->link[z->next] = z->prev;
			z->first[z->next] = z->first[z->prev];
			z->last[z->next] = code == z->next ? z->first[z->prev] : z->first[code];
			z->next++;
		} else if (code >= z->next) {
			z->done = 1;
			break;
		}
		z->prev = code;
		for (n = 1, c = code; c >= 258; c = z->link[c])
			n++;
		o = z->out + pos + n;
		for (c = code; c >= 258; c = z->link[c])
			*--o = z->last[c];
		*--o = c;
		pos += n;
		if (z->next + z->early >= 1 << z->width && z->width < 12)
			z->width++;
	}
out:
	tick();
	s->p = z->out;
	s->e = z->out + pos;
	return pos > 0;
}

static struct st *st_lzw(struct st *src, struct ob parms)
{
	struct st *s = st_new(src, lzw_fill, sizeof(struct lzw), 0);
	struct lzw *z = s->x;
	int i;

	z->early = ob_int(dict_get(parms, "EarlyChange"), 1);
	z->width = 9;
	z->next = 258;
	z->prev = -1;
	for (i = 0; i < 256; i++)
		z->first[i] = z->last[i] = i;
	return s;
}

/* ---------- predictors: rows kept as differences ---------- */

struct pred {
	int kind, bpp, len, colors, bpc;
	uchar *row, *prev;		/* each with bpp zeros before it */
};

static int pred_fill(struct st *s)
{
	struct pred *z = s->x;
	uchar *r, *u;
	int tag = 0, i, n, bpp = z->bpp, len = z->len;

	r = z->prev;
	z->prev = z->row;
	z->row = r;
	u = z->prev;
	if (z->kind >= 10 && (tag = st_get(s->src)) < 0)
		return 0;
	n = st_read(s->src, r, len);
	if (n <= 0)
		return 0;
	if (n < len)
		memset(r + n, 0, len - n);
	switch (tag) {
	case 1:
		for (i = 0; i < len; i++)
			r[i] += r[i - bpp];
		break;
	case 2:
		for (i = 0; i < len; i++)
			r[i] += u[i];
		break;
	case 3:
		for (i = 0; i < len; i++)
			r[i] += (r[i - bpp] + u[i]) >> 1;
		break;
	case 4:
		for (i = 0; i < len; i++) {
			int a = r[i - bpp], b = u[i], c = u[i - bpp];
			int pa = b - c, pb = a - c, pc = pa + pb;
			if (pa < 0) pa = -pa;
			if (pb < 0) pb = -pb;
			if (pc < 0) pc = -pc;
			r[i] += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
		}
		break;
	}
	if (z->kind == 2) {
		if (z->bpc == 8) {
			for (i = bpp; i < len; i++)
				r[i] += r[i - bpp];
		} else if (z->bpc == 16) {
			for (i = bpp; i + 1 < len; i += 2) {
				int v = (r[i] << 8 | r[i + 1]) + (r[i - bpp] << 8 | r[i - bpp + 1]);
				r[i] = v >> 8;
				r[i + 1] = v;
			}
		} else {
			int bits = z->bpc, k, m = (1 << bits) - 1, cnt = len * 8 / bits;
			for (k = z->colors; k < cnt; k++) {
				int at = k * bits, b4 = (k - z->colors) * bits, sh = 8 - bits - (at & 7);
				int v = (r[at >> 3] >> sh) + (r[b4 >> 3] >> (8 - bits - (b4 & 7)));
				r[at >> 3] = (r[at >> 3] & ~(m << sh)) | (v & m) << sh;
			}
		}
	}
	s->p = r;
	s->e = r + len;
	return 1;
}

static struct st *st_pred(struct st *src, struct ob parms)
{
	int kind = ob_int(dict_get(parms, "Predictor"), 1);
	int colors = ob_int(dict_get(parms, "Colors"), 1);
	int bpc = ob_int(dict_get(parms, "BitsPerComponent"), 8);
	int cols = ob_int(dict_get(parms, "Columns"), 1);
	struct st *s;
	struct pred *z;

	if (kind < 2 || colors < 1 || colors > 32 || cols < 1 || cols > 200000 ||
	    (bpc != 1 && bpc != 2 && bpc != 4 && bpc != 8 && bpc != 16))
		return src;
	s = st_new(src, pred_fill, sizeof(*z), 0);
	z = s->x;
	z->kind = kind;
	z->colors = colors;
	z->bpc = bpc;
	z->bpp = (colors * bpc + 7) / 8;
	z->len = (cols * colors * bpc + 7) / 8;
	s->y = mget(2 * (size_t)(z->len + z->bpp));
	z->row = (uchar *)s->y + z->bpp;
	z->prev = z->row + z->len + z->bpp;
	return s;
}

/* ---------- the small ones ---------- */

static int a85_fill(struct st *s)
{
	uchar *o = s->x;
	int n = 0;

	while (n < 1000) {
		unsigned long v = 0;
		int i = 0, c;
		while (i < 5) {
			c = st_get(s->src);
			if (c < 0 || c == '~')
				break;
			if (c == 'z' && i == 0) {
				memset(o + n, 0, 4);
				n += 4;
				break;
			}
			if (c < '!' || c > 'u')
				continue;
			v = v * 85 + c - '!';
			i++;
		}
		if (i == 0 && c == 'z')
			continue;
		if (i < 5) {
			int k, left = i - 1;
			if (i > 1) {
				for (k = i; k < 5; k++)
					v = v * 85 + 84;
				for (k = 0; k < left; k++)
					o[n++] = v >> (24 - 8 * k);
			}
			s->src->p = s->src->e;
			s->src->fill = no_fill;
			break;
		}
		o[n++] = v >> 24;
		o[n++] = v >> 16;
		o[n++] = v >> 8;
		o[n++] = v;
	}
	s->p = o;
	s->e = o + n;
	return n > 0;
}

static int hex_fill(struct st *s)
{
	uchar *o = s->x;
	int n = 0, hi = -1, c;

	while (n < 1000 && (c = st_get(s->src)) >= 0 && c != '>') {
		c = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ?
		    (c | 32) - 'a' + 10 : -1;
		if (c < 0)
			continue;
		if (hi < 0) {
			hi = c;
		} else {
			o[n++] = hi << 4 | c;
			hi = -1;
		}
	}
	if (hi >= 0)
		o[n++] = hi << 4;
	s->p = o;
	s->e = o + n;
	return n > 0;
}

static int run_fill(struct st *s)
{
	uchar *o = s->x;
	int n = 0, c, k;

	while (n < 800 && (c = st_get(s->src)) >= 0 && c != 128) {
		if (c < 128) {
			n += st_read(s->src, o + n, c + 1);
		} else {
			k = st_get(s->src);
			if (k < 0)
				break;
			memset(o + n, k, 257 - c);
			n += 257 - c;
		}
	}
	s->p = o;
	s->e = o + n;
	return n > 0;
}

/* ---------- fax: CCITT group 3 and 4 ---------- */

/* the codes for runs of 0..63, then 64, 128 .. 1728: length, code */
static const uchar white_len[91] = {
	8, 6, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 8, 8,
	8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8,
	8, 8, 5, 5, 6, 7, 8, 8, 8, 8, 8, 8, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 6, 9
};
static const unsigned short white_code[91] = {
	0x35, 0x7, 0x7, 0x8, 0xB, 0xC, 0xE, 0xF, 0x13, 0x14, 0x7, 0x8, 0x8, 0x3, 0x34, 0x35, 0x2A,
	0x2B, 0x27, 0xC, 0x8, 0x17, 0x3, 0x4, 0x28, 0x2B, 0x13, 0x24, 0x18, 0x2, 0x3, 0x1A, 0x1B,
	0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x4, 0x5, 0xA, 0xB,
	0x52, 0x53, 0x54, 0x55, 0x24, 0x25, 0x58, 0x59, 0x5A, 0x5B, 0x4A, 0x4B, 0x32, 0x33, 0x34,
	0x1B, 0x12, 0x17, 0x37, 0x36, 0x37, 0x64, 0x65, 0x68, 0x67, 0xCC, 0xCD, 0xD2, 0xD3, 0xD4,
	0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xDB, 0x98, 0x99, 0x9A, 0x18, 0x9B
};
static const uchar black_len[91] = {
	10, 3, 2, 2, 3, 4, 4, 5, 6, 6, 7, 7, 7, 8, 8, 9, 10, 10, 10, 11, 11, 11, 11, 11, 11, 11, 12,
	12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12,
	12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 10, 12, 12, 12, 12, 12, 12, 13, 13,
	13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13
};
static const unsigned short black_code[91] = {
	0x37, 0x2, 0x3, 0x2, 0x3, 0x3, 0x2, 0x3, 0x5, 0x4, 0x4, 0x5, 0x7, 0x4, 0x7, 0x18, 0x17, 0x18,
	0x8, 0x67, 0x68, 0x6C, 0x37, 0x28, 0x17, 0x18, 0xCA, 0xCB, 0xCC, 0xCD, 0x68, 0x69, 0x6A,
	0x6B, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0x6C, 0x6D, 0xDA, 0xDB, 0x54, 0x55, 0x56, 0x57,
	0x64, 0x65, 0x52, 0x53, 0x24, 0x37, 0x38, 0x27, 0x28, 0x58, 0x59, 0x2B, 0x2C, 0x5A, 0x66,
	0x67, 0xF, 0xC8, 0xC9, 0x5B, 0x33, 0x34, 0x35, 0x6C, 0x6D, 0x4A, 0x4B, 0x4C, 0x4D, 0x72,
	0x73, 0x74, 0x75, 0x76, 0x77, 0x52, 0x53, 0x54, 0x55, 0x5A, 0x5B, 0x64, 0x65
};
/* 1792 .. 2560, the same for both */
static const uchar long_len[13] = { 11, 11, 11, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12 };
static const uchar long_code[13] = { 0x8, 0xC, 0xD, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x1C, 0x1D,
				     0x1E, 0x1F };

#define FBITS	13			/* the longest code */

struct fax {
	unsigned long bits;
	int nbits, ended;
	int k, cols, rows, blackis1, align, row, bytes;
	int *ref, *cur;			/* where the colour changes in a row */
	uchar *out;
	unsigned short tab[2][1 << FBITS];	/* run + 1 << 4 | length; 0 no code */
};

/* the next 13 bits, zeros after the end */
static unsigned fax_peek(struct st *s, struct fax *z)
{
	while (z->nbits < 24) {
		int c = z->ended ? -1 : st_get(s->src);
		if (c < 0) {
			z->ended++;
			c = 0;
		}
		z->bits = z->bits << 8 | c;
		z->nbits += 8;
	}
	return z->bits >> (z->nbits - FBITS) & ((1 << FBITS) - 1);
}

/* a whole run: long parts, then the rest; -1 a wrong code */
static int fax_run(struct st *s, struct fax *z, int black)
{
	int run = 0;

	for (;;) {
		int t = z->tab[black][fax_peek(s, z)], r = (t >> 4) - 1;
		if (!t)
			return -1;
		z->nbits -= t & 15;
		run += r;
		if (r < 64)
			return run;
	}
}

static int fax_fill(struct st *s)
{
	struct fax *z = s->x;
	int *ref = z->ref, *cur = z->cur, cols = z->cols;
	int a0 = 0, colour = 0, n = 0, b = 0, two = z->k < 0, i, x;
	unsigned v;

	if (z->ended > 4 || (z->rows && z->row >= z->rows))
		return 0;
	if (z->align)
		z->nbits -= z->nbits & 7;
	/* end-of-line marks, with any zeros before them */
	for (i = 0; ; i++) {
		v = fax_peek(s, z);
		if (v >> 1 == 1) {
			z->nbits -= 12;
			if (z->k > 0) {
				two = !(fax_peek(s, z) >> 12);
				z->nbits--;
			}
			if (i && z->k <= 0)	/* two in a row: the end */
				goto end;
			if (i > 1)
				goto end;
			if (z->k < 0)
				continue;
			if (fax_peek(s, z) >> 1 == 1)
				continue;
			break;
		}
		if (v >> 1 || z->ended || z->k < 0)
			break;
		z->nbits--;
		i--;
	}
	if (z->ended && z->nbits <= 24 && !z->bits)
		goto end;
	a0 = -1;			/* just before the row */
	while (a0 < cols && n < cols + 4) {
		if (!two) {
			int r = fax_run(s, z, colour);
			if (r < 0)
				goto wrong;
			a0 = (a0 < 0 ? 0 : a0) + r;
			if (a0 > cols)
				a0 = cols;
			cur[n++] = a0;
			colour ^= 1;
			continue;
		}
		/* the first change right of a0 to the other colour; the changes
		 * to black are the even ones */
		while (b > 0 && ref[b - 1] > a0)
			b--;
		while (ref[b] < cols && (ref[b] <= a0 || (b & 1) != colour))
			b++;
		v = fax_peek(s, z);
		if (v >> 12) {
			i = 0;
			z->nbits -= 1;
		} else if (v >> 10 == 1) {	/* two runs as they are */
			int r1, r2;
			z->nbits -= 3;
			r1 = fax_run(s, z, colour);
			if (r1 < 0 || (r2 = fax_run(s, z, colour ^ 1)) < 0)
				goto wrong;
			a0 = (a0 < 0 ? 0 : a0) + r1;
			cur[n++] = a0 > cols ? cols : a0;
			a0 += r2;
			if (a0 > cols)
				a0 = cols;
			cur[n++] = a0;
			continue;
		} else if (v >> 10) {
			z->nbits -= 3;
			i = v >> 10 == 3 ? 1 : -1;
		} else if (v >> 9) {		/* pass: over the two changes */
			z->nbits -= 4;
			a0 = ref[b] < cols ? ref[b + 1] : cols;
			continue;
		} else if (v >> 8) {
			z->nbits -= 6;
			i = v >> 7 & 1 ? 2 : -2;
		} else if (v >> 7) {
			z->nbits -= 7;
			i = v >> 6 & 1 ? 3 : -3;
		} else {
			goto wrong;
		}
		x = ref[b] + i;
		if (x < a0)
			x = a0;
		if (x < 0)
			x = 0;
		if (x > cols)
			x = cols;
		a0 = x;
		cur[n++] = x;
		colour ^= 1;
		continue;
wrong:
		/* rows that begin with a mark: go on at the next one */
		while (z->k >= 0 && !z->ended && fax_peek(s, z) >> 1 != 1)
			z->nbits--;
		if (z->k < 0)
			z->ended = 9;
		break;
	}
	if (n == 0 && z->ended)
		goto end;
	/* what is missing is white */
	cur[n] = cur[n + 1] = cur[n + 2] = cols;
	memset(z->out, z->blackis1 ? 0 : 255, z->bytes);
	for (i = 0; i < n; i += 2) {
		int x0 = cur[i], x1 = cur[i + 1];
		uchar *o = z->out;
		if (x1 > cols)
			x1 = cols;
		for (x = x0; x < x1 && (x & 7); x++)
			o[x >> 3] ^= 0x80 >> (x & 7);
		for (; x + 8 <= x1; x += 8)
			o[x >> 3] ^= 255;
		for (; x < x1; x++)
			o[x >> 3] ^= 0x80 >> (x & 7);
	}
	z->ref = cur;
	z->cur = ref;
	z->row++;
	s->p = z->out;
	s->e = z->out + z->bytes;
	tick();
	return 1;
end:
	z->ended = 9;
	return 0;
}

static void fax_code(struct fax *z, int black, int code, int len, int run)
{
	int i = code << (FBITS - len), n = 1 << (FBITS - len);

	while (n--)
		z->tab[black][i++] = (run + 1) << 4 | len;
}

static struct st *st_fax(struct st *src, struct ob parms, struct ob dict)
{
	struct st *s = st_new(src, fax_fill, sizeof(struct fax), 0);
	struct fax *z = s->x;
	int i, *r;

	z->k = ob_int(dict_get(parms, "K"), 0);
	z->cols = ob_int(dict_get(parms, "Columns"), 1728);
	z->rows = ob_int(dict_get2(dict, "Height", "H"), 0);
	z->blackis1 = ob_bool(dict_get(parms, "BlackIs1"), 0);
	z->align = ob_bool(dict_get(parms, "EncodedByteAlign"), 0);
	if (z->cols < 1 || z->cols > 60000)
		z->cols = 1728;
	z->bytes = (z->cols + 7) / 8;
	s->y = r = mget((2 * (z->cols + 8)) * sizeof(int) + z->bytes);
	z->ref = r;
	z->cur = r + z->cols + 8;
	z->out = (uchar *)(z->cur + z->cols + 8);
	for (i = 0; i < 4; i++)
		r[i] = z->cols;
	for (i = 0; i < 91; i++) {
		int run = i < 64 ? i : (i - 63) * 64;
		fax_code(z, 0, white_code[i], white_len[i], run);
		fax_code(z, 1, black_code[i], black_len[i], run);
	}
	for (i = 0; i < 13; i++) {
		fax_code(z, 0, long_code[i], long_len[i], 1792 + 64 * i);
		fax_code(z, 1, long_code[i], long_len[i], 1792 + 64 * i);
	}
	return s;
}

/* ---------- a stream in the file ---------- */

/* its bytes as they are in the file; 0 when dict isn't a stream's */
int stream_raw(struct ob dict, const uchar **pp, size_t *n)
{
	const uchar *p = skip_ws(skip_value(dict.p, dict.e), dict.e), *e = dict.e, *q;
	double len;

	if (ob_type(dict) != T_DICT || e - p < 8 || memcmp(p, "stream", 6))
		return 0;
	p += 6;
	if (*p == '\r')
		p++;
	if (p < e && *p == '\n')
		p++;
	*pp = p;
	len = ob_num(dict_get(dict, "Length"), -1);
	if (len >= 0 && len <= e - p) {
		q = p + (size_t)len;
		while (q < e && (ctab[*q] & C_WS))
			q++;
		if (e - q >= 9 && !memcmp(q, "endstream", 9)) {
			*n = (size_t)len;
			return 1;
		}
	}
	/* a wrong length: up to the word itself */
	for (q = p; (q = memchr(q, 'e', e - q)) && e - q >= 6; q++)
		if ((e - q >= 9 && !memcmp(q, "endstream", 9)) || !memcmp(q, "endobj", 6)) {
			if (q > p && q[-1] == '\n')
				q--;
			if (q > p && q[-1] == '\r')
				q--;
			*n = q - p;
			return 1;
		}
	*n = e - p;
	return 1;
}

/* the filters a dictionary asks for, on top of s */
struct st *st_filters(struct st *s, struct ob dict, int *im, struct ob *parms)
{
	struct ob f = dict_get2(dict, "Filter", "F"), dp = dict_get2(dict, "DecodeParms", "DP");
	int i, many = ob_type(f) == T_ARR;
	struct ob none = { 0 };

	*im = IM_RAW;
	if (parms)
		*parms = none;
	for (i = 0; i < 8; i++) {
		struct ob a = many ? arr_get(f, i) : f, p;
		char b[32];
		if (ob_name(a, b, sizeof(b)) < 0)
			break;
		p = ob_type(dp) == T_ARR ? arr_get(dp, i) : dp;
		if (!strcmp(b, "FlateDecode") || !strcmp(b, "Fl"))
			s = st_pred(st_flate(s), p);
		else if (!strcmp(b, "LZWDecode") || !strcmp(b, "LZW"))
			s = st_pred(st_lzw(s, p), p);
		else if (!strcmp(b, "ASCII85Decode") || !strcmp(b, "A85"))
			s = st_new(s, a85_fill, 1024, 0);
		else if (!strcmp(b, "ASCIIHexDecode") || !strcmp(b, "AHx"))
			s = st_new(s, hex_fill, 1024, 0);
		else if (!strcmp(b, "RunLengthDecode") || !strcmp(b, "RL"))
			s = st_new(s, run_fill, 1024, 0);
		else if (!strcmp(b, "CCITTFaxDecode") || !strcmp(b, "CCF"))
			s = st_fax(s, p, dict);
		else if (!strcmp(b, "Crypt"))
			;
		else {
			*im = !strcmp(b, "DCTDecode") || !strcmp(b, "DCT") ? IM_DCT :
			      !strcmp(b, "JPXDecode") ? IM_JPX :
			      !strcmp(b, "JBIG2Decode") ? IM_JBIG2 : IM_BAD;
			if (parms)
				*parms = p;
			break;
		}
		if (!many)
			break;
	}
	return s;
}

struct st *st_open(struct ob dict, int *im, struct ob *parms)
{
	const uchar *p;
	size_t n;

	if (!stream_raw(dict, &p, &n))
		return NULL;
	return st_filters(crypt_stream(st_mem(p, n), dict), dict, im, parms);
}

uchar *stream_all(struct ob dict, size_t *n)
{
	int im;
	struct st *s = st_open(dict, &im, NULL);
	uchar *b;

	*n = 0;
	if (!s)
		return NULL;
	if (im != IM_RAW) {
		st_free(s);
		return NULL;
	}
	b = st_all(s, n);
	st_free(s);
	return b;
}
