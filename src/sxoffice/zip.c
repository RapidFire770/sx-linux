/*
 * zip.c - zip files: a document of LibreOffice or Word is one, with XML and
 * pictures in it. A file in it is unpacked piece by piece (RFC 1951), since
 * the XML of a long document is megabytes.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "office.h"

static int g2(const uchar *p) { return p[0] | p[1] << 8; }
static u32 g4(const uchar *p) { return g2(p) | (u32)g2(p + 2) << 16; }

/* ---------- reading ---------- */

struct member {
	const char *name;		/* not ended with a 0 */
	int len, way;			/* way: 0 as it is, 8 deflate */
	u32 at, packed, size;
};
struct zip {
	const uchar *d;
	size_t n;
	struct member *m;
	int nm;
};

struct zip *zip_open(const char *path)
{
	size_t n, i;
	const uchar *d = map_file(path, &n), *p;
	struct zip *z;
	int k, all;

	if (!d)
		return NULL;
	errno = EINVAL;
	/* the list of the files is at the end */
	for (i = n >= 22 ? n - 22 : 0; i > 0 && n - i < 65600; i--)
		if (d[i] == 'P' && g4(d + i) == 0x06054b50)
			break;
	if (n < 22 || g4(d + i) != 0x06054b50) {
		unmap_file(d, n);
		return NULL;
	}
	all = g2(d + i + 10);
	z = xalloc(sizeof(*z));
	z->d = d;
	z->n = n;
	z->m = xalloc((all + 1) * sizeof(*z->m));
	i = g4(d + i + 16);
	for (k = 0; k < all && i <= n && n - i >= 46; k++) {
		struct member *m = &z->m[z->nm];
		size_t at, l;

		p = d + i;
		if (g4(p) != 0x02014b50)
			break;
		m->len = g2(p + 28);
		l = 46 + m->len + g2(p + 30) + g2(p + 32);
		if (l > n - i)
			break;
		m->name = (const char *)p + 46;
		m->way = g2(p + 10);
		m->packed = g4(p + 20);
		m->size = g4(p + 24);
		at = g4(p + 42);
		i += l;
		if (at > n || n - at < 30 || g4(d + at) != 0x04034b50)
			continue;
		at += 30 + g2(d + at + 26) + g2(d + at + 28);
		if (at > n || m->packed > n - at || (g2(p + 8) & 1) ||
		    (m->way != 0 && m->way != 8))
			continue;
		m->at = at;
		z->nm++;
	}
	return z;
}

void zip_close(struct zip *z)
{
	if (!z)
		return;
	unmap_file(z->d, z->n);
	free(z->m);
	free(z);
}

static struct member *find(struct zip *z, const char *name)
{
	int i, n = strlen(name);

	for (i = 0; i < z->nm; i++)
		if (z->m[i].len == n && !memcmp(z->m[i].name, name, n))
			return &z->m[i];
	return NULL;
}

int zip_has(struct zip *z, const char *name)
{
	return find(z, name) != NULL;
}

const uchar *zip_raw(struct zip *z, const char *name, size_t *n)
{
	struct member *m = find(z, name);

	if (!m || m->way != 0)
		return NULL;
	*n = m->packed;
	return z->d + m->at;
}

/* ---------- unpacking ---------- */

#define FAST	9
struct huff {
	u16 fast[1 << FAST];		/* symbol << 4 | length; 0: longer */
	u16 count[16], sym[288];
};
struct zin {
	const uchar *p, *end;
	/* the next piece, if it comes in pieces; 0: there is none */
	int (*more)(const uchar **p, const uchar **end, void *of);
	void *of;
	int way;
	u32 acc;
	int nacc;
	int last, mode;			/* mode: 0 a block begins, 1 as it is, 2 packed, 3 the end */
	u32 left;			/* of a block that is as it is */
	int len, dist;			/* what is still to be copied */
	struct huff l, d;
	int at;				/* in win */
	uchar win[32768 + 4];
};

static int huff_make(struct huff *h, const uchar *len, int n)
{
	int i, k, code = 0, offs[16], next[16], left = 1;

	memset(h, 0, sizeof(*h));
	for (i = 0; i < n; i++)
		h->count[len[i]]++;
	h->count[0] = 0;
	offs[0] = offs[1] = 0;
	for (i = 1; i < 16; i++) {
		left = (left << 1) - h->count[i];
		if (left < 0)
			return 0;
		next[i] = code;
		code = (code + h->count[i]) << 1;
		if (i < 15)
			offs[i + 1] = offs[i] + h->count[i];
	}
	for (i = 0; i < n; i++) {
		int l = len[i], c, r = 0;

		if (!l)
			continue;
		h->sym[offs[l]++] = i;
		c = next[l]++;
		if (l > FAST)
			continue;
		for (k = 0; k < l; k++, c >>= 1)
			r = r << 1 | (c & 1);
		for (; r < 1 << FAST; r += 1 << l)
			h->fast[r] = i << 4 | l;
	}
	return 1;
}

static inline void need(struct zin *f, int n)
{
	while (f->nacc < n) {
		while (f->p >= f->end && f->more && f->more(&f->p, &f->end, f->of))
			;
		f->acc |= (u32)(f->p < f->end ? *f->p : 0) << f->nacc;
		f->p++;
		f->nacc += 8;
	}
}

static int take(struct zin *f, int n)
{
	int v;

	if (!n)
		return 0;
	need(f, n);
	v = f->acc & ((1u << n) - 1);
	f->acc >>= n;
	f->nacc -= n;
	return v;
}

static inline int symbol(struct zin *f, const struct huff *h)
{
	int e, l, code = 0, first = 0, index = 0;
	u32 a;

	need(f, 15);
	e = h->fast[f->acc & ((1 << FAST) - 1)];
	if (e) {
		l = e & 15;
		f->acc >>= l;
		f->nacc -= l;
		return e >> 4;
	}
	a = f->acc;
	for (l = 1; l < 16; l++) {
		int c = h->count[l];

		code |= a & 1;
		a >>= 1;
		if (code - first < c) {
			f->acc >>= l;
			f->nacc -= l;
			return h->sym[index + code - first];
		}
		index += c;
		first = (first + c) << 1;
		code <<= 1;
	}
	return -1;
}

/* the head of a block; 0: broken */
static int block(struct zin *f)
{
	static const uchar order[19] = {
		16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
	};
	uchar len[320];
	int i, k, nl, nd, nc, t;

	if (f->last || f->p > f->end + 8) {
		f->mode = 3;
		return 1;
	}
	f->last = take(f, 1);
	t = take(f, 2);
	if (t == 0) {
		take(f, f->nacc & 7);
		i = take(f, 16);
		if (take(f, 16) != (i ^ 0xffff))
			return 0;
		f->left = i;
		f->mode = 1;
		return 1;
	}
	if (t == 3)
		return 0;
	f->mode = 2;
	if (t == 1) {
		for (i = 0; i < 288; i++)
			len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
		huff_make(&f->l, len, 288);
		memset(len, 5, 30);
		huff_make(&f->d, len, 30);
		return 1;
	}
	nl = take(f, 5) + 257;
	nd = take(f, 5) + 1;
	nc = take(f, 4) + 4;
	if (nl > 286 || nd > 30)
		return 0;
	memset(len, 0, 19);
	for (i = 0; i < nc; i++)
		len[order[i]] = take(f, 3);
	if (!huff_make(&f->l, len, 19))
		return 0;
	for (i = 0; i < nl + nd; ) {
		int s = symbol(f, &f->l), v = 0;

		if (s < 0)
			return 0;
		if (s < 16) {
			len[i++] = s;
			continue;
		}
		if (s == 16) {
			if (!i)
				return 0;
			v = len[i - 1];
			k = 3 + take(f, 2);
		} else {
			k = s == 17 ? 3 + take(f, 3) : 11 + take(f, 7);
		}
		if (i + k > nl + nd)
			return 0;
		while (k--)
			len[i++] = v;
	}
	return huff_make(&f->l, len, nl) && huff_make(&f->d, len + nl, nd);
}

static const u16 lbase[31] = {
	3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51,
	59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const uchar lbits[31] = {
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
	4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const u16 dbase[30] = {
	1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
	513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};

typedef u16 u16any __attribute__((aligned(1), may_alias));

/* four at a time: up to 3 more than n are written */
static inline void copy4(uchar *to, const uchar *from, int n)
{
	for (; n > 0; n -= 4, to += 4, from += 4)
		*(u32any *)to = *(const u32any *)from;
}

/*
 * The same as zin_read()'s loop, but for the last bytes of o and of what is
 * read: so it need not look at each byte whether there is more, and win gets
 * the last 32 KB only at the end. Pictures are megabytes.
 */
__attribute__((optimize("O2")))
static int run(struct zin *f, uchar *o, int done, int n)
{
	const uchar *p = f->p, *stop = f->end - 8;
	uchar *q = o + done, *from = q, *full = o + n - 4;
	u32 acc = f->acc;
	int nacc = f->nacc, k;

#define FILL	if (nacc < 16) { acc |= (u32)*(const u16any *)p << nacc; p += 2; nacc += 16; }
	while (q < full && p < stop) {
		int s, len, dist;

		FILL
		s = f->l.fast[acc & ((1 << FAST) - 1)];
		if (s) {
			acc >>= s & 15;
			nacc -= s & 15;
			s >>= 4;
		} else {
			f->acc = acc;
			f->nacc = nacc;
			s = symbol(f, &f->l);	/* there are 16 bits: it reads nothing */
			acc = f->acc;
			nacc = f->nacc;
		}
		if ((unsigned)s < 256) {
			*q++ = s;
			continue;
		}
		if (s == 256) {
			f->mode = 0;
			break;
		}
		if (s < 0 || s > 285) {
			f->mode = 3;
			break;
		}
		FILL
		s -= 257;
		k = lbits[s];
		len = lbase[s] + (acc & ((1 << k) - 1));
		acc >>= k;
		nacc -= k;
		FILL
		f->acc = acc;
		f->nacc = nacc;
		s = symbol(f, &f->d);
		acc = f->acc;
		nacc = f->nacc;
		if (s < 0 || s > 29) {
			f->mode = 3;
			break;
		}
		dist = dbase[s];
		if (s >= 4) {
			FILL
			k = s / 2 - 1;
			dist += acc & ((1 << k) - 1);
			acc >>= k;
			nacc -= k;
		}
		if (dist > f->at + (q - from) && f->at < 32768) {
			f->mode = 3;
			break;
		}
		if (len > full - q + 1) {		/* the rest next time */
			f->len = len - (full - q + 1);
			f->dist = dist;
			len = full - q + 1;
		}
		k = dist - (q - from);
		if (k > 0) {			/* it begins in what came before */
			int at = (f->at - k) & 32767;

			k = k > len ? len : k;
			if (at + k > 32768) {
				len -= 32768 - at;
				k -= 32768 - at;
				while (at < 32768)
					*q++ = f->win[at++];
				at = 0;
			}
			copy4(q, f->win + at, k);
			q += k;
			len -= k;
			if (!len)
				continue;
		}
		while (dist < 4 && len > 0) {	/* until what repeats has four bytes */
			for (k = 0; k < dist && len; k++, len--, q++)
				*q = q[-dist];
			dist *= 2;
		}
		copy4(q, q - dist, len);
		q += len;
	}
#undef FILL
	f->p = p;
	f->acc = acc;
	f->nacc = nacc;
	k = q - from;
	for (n = k > 32768 ? k - 32768 : 0; n < k; ) {
		int at = (f->at + n) & 32767, m = 32768 - at < k - n ? 32768 - at : k - n;

		memcpy(f->win + at, from + n, m);
		n += m;
	}
	f->at += k;
	return done + k;
}

int zin_read(struct zin *f, uchar *o, int n)
{
	int done = 0, at = f->at;

	if (!f->way) {
		done = f->end - f->p < n ? f->end - f->p : n;
		memcpy(o, f->p, done);
		f->p += done;
		return done;
	}
	while (done < n) {
		int s;

		if (f->mode == 2 && !f->len && n - done > 8 && f->end - f->p > 8) {
			f->at = at;
			done = run(f, o, done, n);
			at = f->at;
		}
		if (f->len) {
			while (f->len && done < n) {
				uchar c = f->win[(at - f->dist) & 32767];

				f->win[at++ & 32767] = c;
				o[done++] = c;
				f->len--;
			}
			continue;
		}
		if (f->mode == 0 && !block(f))
			f->mode = 3;
		if (f->mode == 3)
			break;
		if (f->mode == 1) {
			while (f->left && f->nacc < 8 && f->p >= f->end && f->more && f->more(&f->p, &f->end, f->of))
				;
			if (!f->left || (f->nacc < 8 && f->p >= f->end)) {
				f->mode = f->left ? 3 : 0;
				continue;
			}
			/* first what was read ahead */
			f->win[at++ & 32767] = o[done++] = f->nacc >= 8 ? take(f, 8) : *f->p++;
			f->left--;
			continue;
		}
		if (f->mode != 2)
			continue;
		s = symbol(f, &f->l);
		if (s >= 0 && s < 256) {
			f->win[at++ & 32767] = o[done++] = s;
			if (f->p > f->end + 8)
				f->mode = 3;
		} else if (s == 256) {
			f->mode = 0;
		} else if (s < 0 || s > 285) {
			f->mode = 3;
		} else {
			int d;

			s -= 257;
			f->len = lbase[s] + take(f, lbits[s]);
			d = symbol(f, &f->d);
			if (d < 0 || d > 29) {
				f->mode = 3;
				f->len = 0;
				break;
			}
			f->dist = dbase[d];
			if (d >= 4)
				f->dist += take(f, d / 2 - 1);
			if (f->dist > at && at < 32768) {
				f->mode = 3;
				f->len = 0;
			}
		}
	}
	f->at = at < 1 << 30 ? at : (at & 32767) + 32768;
	return done;
}

struct zin *zin_open(struct zip *z, const char *name)
{
	struct member *m = find(z, name);
	struct zin *f;

	if (!m)
		return NULL;
	f = xalloc(sizeof(*f));
	f->p = z->d + m->at;
	f->end = f->p + m->packed;
	f->way = m->way;
	return f;
}

/* what is packed the same way, but in a PNG picture */
struct zin *zin_pieces(int (*more)(const uchar **p, const uchar **end, void *of), void *of)
{
	struct zin *f = xalloc(sizeof(*f));

	f->way = 8;
	f->more = more;
	f->of = of;
	take(f, 16);			/* zlib's head */
	return f;
}

void zin_close(struct zin *f)
{
	free(f);
}

uchar *zip_all(struct zip *z, const char *name, size_t *n)
{
	struct member *m = find(z, name);
	struct zin *f;
	uchar *p;

	if (!m || m->size > 0x3000000 || !(p = malloc(m->size + 1)))
		return NULL;
	f = zin_open(z, name);
	*n = zin_read(f, p, m->size);
	p[*n] = 0;
	zin_close(f);
	return p;
}

/* ---------- writing ---------- */

static struct {
	FILE *f;
	const char *path;
	int bad, open, pack, skip, keep;
	uchar tail[4];			/* the last bytes: see packed() */
	u32 crc, size, packed, at;	/* of the file that is open */
	char name[100];
	struct buf list;		/* for the end of the zip file */
	int n;
} o;

static u32 crc_of(u32 c, const uchar *p, size_t n)
{
	static u32 t[256];
	int i, k;

	if (!t[1])
		for (i = 0; i < 256; i++) {
			u32 v = i;

			for (k = 0; k < 8; k++)
				v = v & 1 ? v >> 1 ^ 0xedb88320u : v >> 1;
			t[i] = v;
		}
	c = ~c;
	while (n--)
		c = c >> 8 ^ t[(c ^ *p++) & 255];
	return ~c;
}

static void raw(const void *p, size_t n)
{
	if (!o.bad && fwrite(p, 1, n, o.f) != n)
		o.bad = 1;
	o.packed += n;
}

/* what z_put() makes: two bytes in front and four at the end are for zlib's
 * format, not for a zip file */
static void packed(const uchar *p, size_t n)
{
	while (o.skip && n) {
		o.skip--;
		p++;
		n--;
	}
	while (n) {
		if (n >= 4) {
			raw(o.tail, o.keep);
			raw(p, n - 4);
			memcpy(o.tail, p + n - 4, 4);
			o.keep = 4;
			return;
		}
		if (o.keep == 4) {
			raw(o.tail, 1);
			memmove(o.tail, o.tail + 1, 3);
			o.keep = 3;
		}
		o.tail[o.keep++] = *p++;
		n--;
	}
}

static void p2(uchar *p, int v) { p[0] = v; p[1] = v >> 8; }
static void p4(uchar *p, u32 v) { p2(p, v); p2(p + 2, v >> 16); }

int zout_start(const char *path)
{
	memset(&o, 0, sizeof(o));
	o.path = path;
	o.f = fopen(safe_open(path), "wb+");
	return o.f != NULL;
}

/* 1 January 2026: the same document gives the same file */
#define DOSDATE	((2026 - 1980) << 9 | 1 << 5 | 1)

static void head(uchar *h)		/* what both lists have in common */
{
	p2(h, 20);
	p2(h + 2, 0x800);		/* the name is UTF-8 */
	p2(h + 4, o.pack ? 8 : 0);
	p2(h + 6, 0);
	p2(h + 8, DOSDATE);
	p4(h + 10, o.crc);
	p4(h + 14, o.packed);
	p4(h + 18, o.size);
	p2(h + 22, strlen(o.name));
}

static void file_end(void)
{
	uchar h[46] = { 0 };

	if (!o.open)
		return;
	o.open = 0;
	if (o.pack)
		z_end();
	if (o.bad)
		return;
	/* the sizes go in the head, now that they are known */
	head(h);
	if (fseek(o.f, o.at + 4, SEEK_SET) || fwrite(h, 1, 24, o.f) != 24 ||
	    fseek(o.f, 0, SEEK_END))
		o.bad = 1;
	memset(h, 0, sizeof(h));
	p4(h, 0x02014b50);
	p2(h + 4, 20);
	head(h + 6);
	p4(h + 42, o.at);
	buf_add(&o.list, (char *)h, 46);
	buf_add(&o.list, o.name, -1);
	o.n++;
}

void zout_file(const char *name, int pack)
{
	uchar h[30] = { 0 };

	file_end();
	if (o.bad)
		return;
	o.at = ftell(o.f);
	o.crc = o.size = 0;
	snprintf(o.name, sizeof(o.name), "%s", name);
	p4(h, 0x04034b50);
	raw(h, 30);
	raw(o.name, strlen(o.name));
	o.packed = 0;
	o.skip = 2;
	o.keep = 0;
	o.pack = pack && z_start(packed);
	if (pack && !o.pack) {
		o.bad = 1;
		return;
	}
	if (o.pack)
		z_hint(1, 32768);
	o.open = 1;
}

void zout_put(const void *p, size_t n)
{
	if (o.bad || !o.open)
		return;
	o.crc = crc_of(o.crc, p, n);
	o.size += n;
	if (o.pack)
		z_put(p, n);
	else
		raw(p, n);
}

int zout_end(void)
{
	uchar h[22] = { 0 };
	int ok, e;

	file_end();
	if (!o.bad) {
		p4(h, 0x06054b50);
		p2(h + 8, o.n);
		p2(h + 10, o.n);
		p4(h + 12, o.list.n);
		p4(h + 16, ftell(o.f));
		raw(o.list.s, o.list.n);
		raw(h, 22);
	}
	e = errno;
	ok = fclose(o.f) == 0 && !o.bad;
	if (o.bad)
		errno = e;
	buf_free(&o.list);
	return safe_done(o.path, ok);
}
