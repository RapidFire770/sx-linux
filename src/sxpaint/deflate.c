/*
 * deflate.c - packing for PNG files (RFC 1950 and 1951), small and quick
 * enough for a 386.
 *
 * Bytes that were there before are looked for in three places: where the
 * same three bytes came last (a table of 8192), one row up and one pixel
 * back (z_hint), which is where a picture repeats. What is found is kept
 * until there are SYMS of them; then the block's own Huffman codes are
 * made and it is written. A photo repeats next to nothing but the pixel
 * before, so that is all that is looked at there (z_hint without a row):
 * it takes a third of the time and the file is little bigger.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>
#include "paint.h"

#define WIN	65536			/* 32 K behind, and what comes */
#define HBITS	13
#define SYMS	16000
#define MAXMATCH 258
#define NLIT	286
#define NDIST	30

struct z {
	uchar win[WIN];
	int have, at;			/* bytes in win, packed up to here */
	unsigned short head[1 << HBITS];	/* place + 1, 0 none */
	unsigned short lit[SYMS], dist[SYMS + 1];	/* dist 0: lit is a byte, else a length */
	int n;
	unsigned lf[NLIT], df[NDIST];
	uchar lcode[MAXMATCH + 1];	/* length -> code - 257 */
	uchar dcode[512];
	uchar out[8192];
	int no;
	unsigned acc;
	int nacc;
	unsigned s1, s2;		/* the sum at the end */
	int bpp;
	int row;
	void (*put)(const uchar *p, size_t n);
};
static struct z *z;

static const unsigned short lbase[29] = {
	3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
	67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const uchar lbits[29] = {
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
	4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const unsigned short dbase[30] = {
	1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513,
	769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const uchar dbits[30] = {
	0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
	9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static void byte(int c)
{
	if (z->no == sizeof(z->out)) {	/* two_bytes() leaves it full */
		z->put(z->out, z->no);
		z->no = 0;
	}
	z->out[z->no++] = c;
}

/* the lower half of acc */
static void two_bytes(void)
{
	if (z->no > (int)sizeof(z->out) - 2) {
		z->put(z->out, z->no);
		z->no = 0;
	}
	memcpy(z->out + z->no, &z->acc, 2);
	z->no += 2;
}

/* at most 16 */
static inline void bits(unsigned v, int n)
{
	z->acc |= v << z->nacc;
	z->nacc += n;
	if (z->nacc >= 16) {
		two_bytes();
		z->acc >>= 16;
		z->nacc -= 16;
	}
}

static int dist_code(int d)
{
	return --d < 256 ? z->dcode[d] : z->dcode[256 + (d >> 7)];
}

int z_start(void (*out)(const uchar *p, size_t n))
{
	int i, k;

	z = calloc(1, sizeof(*z));
	if (!z)
		return 0;
	z->put = out;
	z->s1 = 1;
	for (i = 0; i < 29; i++)
		for (k = lbase[i]; k <= MAXMATCH && k < (i < 28 ? lbase[i + 1] : 259); k++)
			z->lcode[k] = i;
	for (i = 0; i < 30; i++)
		for (k = dbase[i]; k < dbase[i] + (1 << dbits[i]); k++) {
			if (k <= 256)
				z->dcode[k - 1] = i;
			else
				z->dcode[256 + ((k - 1) >> 7)] = i;
		}
	byte(0x78);
	byte(0x5e);
	return 1;
}

void z_hint(int bpp, long row)
{
	z->bpp = bpp;
	z->row = row <= 32768 ? row : 0;
}

/* ---------- the codes ---------- */

struct sf { unsigned f; short sym; };

static int sf_cmp(const void *a, const void *b)
{
	const struct sf *x = a, *y = b;

	return x->f != y->f ? (x->f < y->f ? -1 : 1) : x->sym - y->sym;
}

/* how long each symbol's code is, at most max bits, and the codes with
 * their bits turned round, as deflate writes them */
static void make_code(const unsigned *freq, int n, int max, uchar *len, unsigned short *code)
{
	struct sf s[NLIT];
	int m = 0, i, k, count[33] = { 0 }, next[17], c, total;

	memset(len, 0, n);
	for (i = 0; i < n; i++)
		if (freq[i]) {
			s[m].f = freq[i];
			s[m++].sym = i;
		}
	if (m == 0)
		return;
	if (m == 1) {
		count[1] = 1;
	} else {
		/* Moffat and Katajainen: the lengths in place, from the sorted
		 * numbers */
		unsigned *a = malloc(m * sizeof(*a));
		int root = 0, leaf = 2, avail, used, depth;
		qsort(s, m, sizeof(*s), sf_cmp);
		if (!a)			/* never: a few KB */
			exit(1);
		for (i = 0; i < m; i++)
			a[i] = s[i].f;
		a[0] += a[1];
		for (k = 1; k < m - 1; k++) {
			if (leaf >= m || a[root] < a[leaf]) {
				a[k] = a[root];
				a[root++] = k;
			} else {
				a[k] = a[leaf++];
			}
			if (leaf >= m || (root < k && a[root] < a[leaf])) {
				a[k] += a[root];
				a[root++] = k;
			} else {
				a[k] += a[leaf++];
			}
		}
		a[m - 2] = 0;
		for (k = m - 3; k >= 0; k--)
			a[k] = a[a[k]] + 1;
		avail = 1;
		used = depth = 0;
		root = m - 2;
		k = m - 1;
		while (avail > 0) {
			while (root >= 0 && (int)a[root] == depth) {
				used++;
				root--;
			}
			while (avail > used) {
				a[k--] = depth;
				avail--;
			}
			avail = 2 * used;
			depth++;
			used = 0;
		}
		for (i = 0; i < m; i++)
			count[a[i] > 32 ? 32 : a[i]]++;
		free(a);
		/* none longer than max: the long ones move up, and a shorter
		 * one goes down to make room */
		for (i = max + 1; i <= 32; i++) {
			count[max] += count[i];
			count[i] = 0;
		}
		for (total = 0, i = max; i > 0; i--)
			total += count[i] << (max - i);
		while (total != 1 << max) {
			count[max]--;
			for (i = max - 1; i > 0; i--)
				if (count[i]) {
					count[i]--;
					count[i + 1] += 2;
					break;
				}
			total--;
		}
	}
	/* the rarest get the longest */
	for (i = max, k = 0; i > 0; i--)
		for (c = count[i]; c > 0; c--)
			len[s[k++].sym] = i;
	for (c = 0, i = 1; i <= max; i++) {
		next[i] = c;
		c = (c + count[i]) << 1;
	}
	for (i = 0; i < n; i++) {
		int l = len[i], v, r = 0;
		if (!l)
			continue;
		for (v = next[l]++, k = 0; k < l; k++, v >>= 1)
			r = r << 1 | (v & 1);
		code[i] = r;
	}
}

static void block(int last)
{
	static const uchar order[19] = {
		16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
	};
	uchar ll[NLIT + NDIST], cl[19], seq[NLIT + NDIST], ext[NLIT + NDIST];
	uchar *dl;
	unsigned short lc[NLIT], dc[NDIST], cc[19];
	unsigned cf[19] = { 0 };
	int nl = NLIT, nd = NDIST, nc = 19, n = 0, i, k;
	static uchar dlen[NDIST];

	z->lf[256]++;
	make_code(z->lf, NLIT, 15, ll, lc);
	if (!memcmp(z->df, (unsigned[NDIST]){ 0 }, sizeof(z->df)))
		z->df[0] = 1;		/* some readers want one */
	make_code(z->df, NDIST, 15, dlen, dc);
	while (nl > 257 && !ll[nl - 1])
		nl--;
	while (nd > 1 && !dlen[nd - 1])
		nd--;
	dl = ll + nl;
	memmove(dl, dlen, nd);
	/* the lengths themselves, runs of the same ones shortened */
	for (i = 0; i < nl + nd; i += k) {
		int v = ll[i];
		for (k = 1; i + k < nl + nd && ll[i + k] == v; k++)
			;
		if (!v && k >= 3) {
			if (k > 138)
				k = 138;
			seq[n] = k <= 10 ? 17 : 18;
			ext[n++] = k <= 10 ? k - 3 : k - 11;
		} else if (v && k >= 4) {
			seq[n] = v;
			ext[n++] = 0;
			if (--k > 6)
				k = 6;
			seq[n] = 16;
			ext[n++] = k - 3;
			k++;
		} else {
			k = 1;
			seq[n] = v;
			ext[n++] = 0;
		}
	}
	for (i = 0; i < n; i++)
		cf[seq[i]]++;
	make_code(cf, 19, 7, cl, cc);
	while (nc > 4 && !cl[order[nc - 1]])
		nc--;
	bits(last | 2 << 1, 3);
	bits(nl - 257, 5);
	bits(nd - 1, 5);
	bits(nc - 4, 4);
	for (i = 0; i < nc; i++)
		bits(cl[order[i]], 3);
	for (i = 0; i < n; i++) {
		bits(cc[seq[i]], cl[seq[i]]);
		if (seq[i] >= 16)
			bits(ext[i], seq[i] == 16 ? 2 : seq[i] == 17 ? 3 : 7);
	}
	for (i = 0; i < z->n; i++) {
		int v, d = z->dist[i], c;
		if (!d) {
			/* bits() with its numbers at hand, since most of a
			 * photo is this */
			const unsigned short *l = z->lit + i, *e = z->dist + i;
			unsigned acc = z->acc;
			int nacc = z->nacc;
			z->dist[z->n] = 1;		/* the end */
			do {
				acc |= (unsigned)lc[*l] << nacc;
				nacc += ll[*l++];
				if (nacc >= 16) {
					z->acc = acc;
					two_bytes();
					acc >>= 16;
					nacc -= 16;
				}
			} while (!*++e);
			i = e - z->dist - 1;
			z->acc = acc;
			z->nacc = nacc;
			continue;
		}
		v = z->lit[i];
		c = z->lcode[v];
		bits(lc[c + 257], ll[c + 257]);
		bits(v - lbase[c], lbits[c]);
		c = dist_code(d);
		bits(dc[c], dlen[c]);
		bits(d - dbase[c], dbits[c]);
	}
	bits(lc[256], ll[256]);
	z->n = 0;
	memset(z->lf, 0, sizeof(z->lf));
	memset(z->df, 0, sizeof(z->df));
}

/* ---------- looking for what was there before ---------- */

/* no multiplication: that is up to 38 clocks on a 386 */
static inline unsigned rd4(const uchar *p) { unsigned v; memcpy(&v, p, 4); return v; }
static inline unsigned hash(unsigned w)
{
	return (w ^ w >> 6 ^ w >> 11) & ((1 << HBITS) - 1);
}
#define THREE	0xffffff

/* how many bytes are the same; the first three are */
static int match(const uchar *p, const uchar *q, int max)
{
	int n = 3;

	while (n + 4 <= max && rd4(p + n) == rd4(q + n))
		n += 4;
	while (n < max && p[n] == q[n])
		n++;
	return n;
}

static void found(int len, int d)
{
	z->lit[z->n] = len;
	z->dist[z->n++] = d;
	z->lf[257 + z->lcode[len]]++;
	z->df[dist_code(d)]++;
	z->at += len;
}

/* pack() for a photo */
static void pack_quick(int all)
{
	int bpp = z->bpp;

	while (z->at < z->have) {
		const uchar *p = z->win + z->at, *q = p;
		int left = z->have - z->at, max = left < MAXMATCH ? left : MAXMATCH, k;

		if (!all && left <= MAXMATCH)
			break;
		k = left > 4 ? left - 4 : left;		/* the last ones as they are */
		if (k > SYMS - z->n)
			k = SYMS - z->n;
		if (left > 4 && z->at >= bpp) {
			const uchar *end = p + k;
			for (; q < end; q++)
				if (rd4(q) == rd4(q - bpp))
					break;
			k = q - p;
		}
		if (k > 0) {
			unsigned short *l = z->lit + z->n;
			unsigned *lf = z->lf;
			memset(z->dist + z->n, 0, k * 2);
			z->n += k;
			z->at += k;
			for (; k > 0; k--) {
				unsigned c = *p++;
				lf[c]++;
				*l++ = c;
			}
		} else {
			found(match(p, p - bpp, max), bpp);
		}
		if (z->n == SYMS)
			block(0);
	}
}

/* pack what is in the window, but keep room to look ahead */
static void pack(int all)
{
	uchar *const win = z->win;

	if (!z->row) {
		pack_quick(all);
		return;
	}
	while (z->at < z->have) {
		const uchar *p = win + z->at;
		int left = z->have - z->at, max = left < MAXMATCH ? left : MAXMATCH;
		int len = 0, d = 0, k, i;

		if (!all && left <= MAXMATCH)
			break;
		if (max > 3) {
			unsigned w = rd4(p), h = hash(w & THREE);
			k = z->head[h];
			z->head[h] = z->at + 1;
			if (z->at >= z->bpp && !((w ^ rd4(p - z->bpp)) & THREE)) {
				len = match(p, p - z->bpp, max);
				d = z->bpp;
			}
			if (len < max && z->at >= z->row &&
			    !((w ^ rd4(p - z->row)) & THREE)) {
				i = match(p, p - z->row, max);
				if (i > len) {
					len = i;
					d = z->row;
				}
			}
			if (len < 32 && k-- && z->at - k <= 32768 && !((w ^ rd4(win + k)) & THREE)) {
				i = match(p, win + k, max);
				if (i > len) {
					len = i;
					d = z->at - k;
				}
			}
			if (len == 3 && d > 4096)
				len = 0;	/* not worth it */
		}
		if (len < 3) {
			z->lit[z->n] = *p;
			z->dist[z->n++] = 0;
			z->lf[*p]++;
			z->at++;
		} else {
			/* a few of the places inside it can be found again */
			for (i = 1; i < len && i < 8 && z->at + i + 4 <= z->have; i++)
				z->head[hash(rd4(p + i) & THREE)] = z->at + i + 1;
			found(len, d);
		}
		if (z->n == SYMS)
			block(0);
	}
}

void z_put(const uchar *p, size_t n)
{
	while (n) {
		size_t k = WIN - z->have, i;
		unsigned s1 = z->s1, s2 = z->s2;
		if (k > n)
			k = n;
		if (k > 3800)
			k = 3800;	/* the sums stay in 32 bits */
		memcpy(z->win + z->have, p, k);
		z->have += k;
		for (i = k; i >= 4; i -= 4, p += 4) {
			s2 += s1 += p[0];
			s2 += s1 += p[1];
			s2 += s1 += p[2];
			s2 += s1 += p[3];
		}
		for (; i > 0; i--)
			s2 += s1 += *p++;
		z->s1 = s1 % 65521;
		z->s2 = s2 % 65521;
		n -= k;
		if (z->have == WIN) {
			pack(0);
			/* the last 32 K of what is packed stay */
			k = z->at - 32768;
			memmove(z->win, z->win + k, WIN - k);
			z->have -= k;
			z->at -= k;
			for (i = 0; i < 1 << HBITS; i++)
				z->head[i] = z->head[i] > k ? z->head[i] - k : 0;
		}
	}
}

void z_end(void)
{
	pack(1);
	block(1);
	for (; z->nacc > 0; z->nacc -= 8, z->acc >>= 8)
		byte(z->acc & 255);
	byte(z->s2 >> 8);
	byte(z->s2 & 255);
	byte(z->s1 >> 8);
	byte(z->s1 & 255);
	if (z->no)
		z->put(z->out, z->no);
	free(z);
	z = NULL;
}
