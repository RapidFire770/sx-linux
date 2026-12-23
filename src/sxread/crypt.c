/*
 * crypt.c - locked PDF documents (part of the PDF Reader, see pdf.h).
 *
 * Many documents (bank statements, forms) are encrypted but open without
 * a password: they only ask the reader not to allow some things. The key
 * is then made from the empty password. One that needs a real password
 * is refused. Handled are RC4 and AES with 128 bits (through MD5) and AES
 * with 256 bits (through SHA-256, 384 and 512).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <string.h>
#include <math.h>
#include "pdf.h"

typedef unsigned int u32;
typedef unsigned long long u64;

/* ---------- MD5 ---------- */

struct md5 { u32 h[4], len; uchar b[64]; };

static u32 rol(u32 x, int n)
{
	return x << n | x >> (32 - n);
}

static void md5_block(struct md5 *m, const uchar *p)
{
	static const uchar rot[16] = { 7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21 };
	static u32 k[64];
	u32 a = m->h[0], b = m->h[1], c = m->h[2], d = m->h[3], w[16], f, t;
	int i, g;

	if (!k[0])
		for (i = 0; i < 64; i++)
			k[i] = (u32)(u64)(fabs(sin(i + 1.0)) * 4294967296.0);
	for (i = 0; i < 16; i++, p += 4)
		w[i] = p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
	for (i = 0; i < 64; i++) {
		if (i < 16) {
			f = (b & c) | (~b & d);
			g = i;
		} else if (i < 32) {
			f = (d & b) | (~d & c);
			g = 5 * i + 1;
		} else if (i < 48) {
			f = b ^ c ^ d;
			g = 3 * i + 5;
		} else {
			f = c ^ (b | ~d);
			g = 7 * i;
		}
		t = d;
		d = c;
		c = b;
		b += rol(a + f + k[i] + w[g & 15], rot[(i >> 4) * 4 + (i & 3)]);
		a = t;
	}
	m->h[0] += a;
	m->h[1] += b;
	m->h[2] += c;
	m->h[3] += d;
}

static void md5_init(struct md5 *m)
{
	m->h[0] = 0x67452301;
	m->h[1] = 0xefcdab89;
	m->h[2] = 0x98badcfe;
	m->h[3] = 0x10325476;
	m->len = 0;
}

static void md5_add(struct md5 *m, const void *data, int n)
{
	const uchar *p = data;

	while (n-- > 0) {
		m->b[m->len++ & 63] = *p++;
		if (!(m->len & 63))
			md5_block(m, m->b);
	}
}

static void md5_end(struct md5 *m, uchar out[16])
{
	u32 bits = m->len * 8;
	uchar z[8] = { bits, bits >> 8, bits >> 16, bits >> 24, m->len >> 29 };
	int i;

	md5_add(m, "\200", 1);
	while ((m->len & 63) != 56)
		md5_add(m, "", 1);
	md5_add(m, z, 8);
	for (i = 0; i < 16; i++)
		out[i] = m->h[i >> 2] >> (i & 3) * 8;
}

/* ---------- SHA-256, 384, 512 ---------- */

static const u64 sha_k[80] = {
	0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full,
	0xe9b5dba58189dbbcull, 0x3956c25bf348b538ull, 0x59f111f1b605d019ull,
	0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull, 0xd807aa98a3030242ull,
	0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
	0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull,
	0xc19bf174cf692694ull, 0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull,
	0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull, 0x2de92c6f592b0275ull,
	0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
	0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full,
	0xbf597fc7beef0ee4ull, 0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull,
	0x06ca6351e003826full, 0x142929670a0e6e70ull, 0x27b70a8546d22ffcull,
	0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
	0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull,
	0x92722c851482353bull, 0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull,
	0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull, 0xd192e819d6ef5218ull,
	0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
	0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull,
	0x34b0bcb5e19b48a8ull, 0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull,
	0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull, 0x748f82ee5defb2fcull,
	0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
	0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull,
	0xc67178f2e372532bull, 0xca273eceea26619cull, 0xd186b8c721c0c207ull,
	0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull, 0x06f067aa72176fbaull,
	0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
	0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull,
	0x431d67c49c100d4cull, 0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull,
	0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull,
};

static u64 ror(u64 x, int n, int w)
{
	return w == 32 ? (u32)(x >> n | x << (32 - n)) : x >> n | x << (64 - n);
}

/* bits 256, 384 or 512; the sums are the same, only in 32 or 64 bits */
static void sha(int bits, const uchar *p, size_t len, uchar *out)
{
	static const u64 h0[3][8] = {
		{ 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
		  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 },
		{ 0xcbbb9d5dc1059ed8ull, 0x629a292a367cd507ull, 0x9159015a3070dd17ull,
		  0x152fecd8f70e5939ull, 0x67332667ffc00b31ull, 0x8eb44a8768581511ull,
		  0xdb0c2e0d64f98fa7ull, 0x47b5481dbefa4fa4ull },
		{ 0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull,
		  0xa54ff53a5f1d36f1ull, 0x510e527fade682d1ull, 0x9b05688c2b3e6c1full,
		  0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull }
	};
	static const uchar rot[2][12] = {
		{ 7, 18, 3, 17, 19, 10, 6, 11, 25, 2, 13, 22 },
		{ 1, 8, 7, 19, 61, 6, 14, 18, 41, 28, 34, 39 }
	};
	int big = bits != 256, ws = big ? 8 : 4, bl = ws * 16, n = big ? 80 : 64, W = ws * 8;
	const uchar *r = rot[big];
	u64 h[8], v[8], w[80], a, b;
	size_t pos, total = (len + 1 + ws * 2 + bl - 1) / bl * bl;
	int i, j;

	memcpy(h, h0[bits == 256 ? 0 : bits == 384 ? 1 : 2], sizeof(h));
	for (pos = 0; pos < total; pos += bl) {
		for (i = 0; i < 16; i++) {
			w[i] = 0;
			for (j = 0; j < ws; j++) {
				size_t q = pos + i * ws + j;
				int c = q < len ? p[q] : q == len ? 0x80 :
					q >= total - 4 ? (len * 8) >> (total - 1 - q) * 8 & 255 : 0;
				w[i] = w[i] << 8 | c;
			}
		}
		for (; i < n; i++) {
			a = w[i - 15];
			b = w[i - 2];
			w[i] = w[i - 16] + w[i - 7] +
			       (ror(a, r[0], W) ^ ror(a, r[1], W) ^ a >> r[2]) +
			       (ror(b, r[3], W) ^ ror(b, r[4], W) ^ b >> r[5]);
			if (!big)
				w[i] = (u32)w[i];
		}
		memcpy(v, h, sizeof(v));
		for (i = 0; i < n; i++) {
			a = v[7] + (ror(v[4], r[6], W) ^ ror(v[4], r[7], W) ^ ror(v[4], r[8], W)) +
			    ((v[4] & v[5]) ^ (~v[4] & v[6])) +
			    (big ? sha_k[i] : sha_k[i] >> 32) + w[i];
			b = (ror(v[0], r[9], W) ^ ror(v[0], r[10], W) ^ ror(v[0], r[11], W)) +
			    ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
			memmove(v + 1, v, 7 * sizeof(v[0]));
			v[4] += a;
			v[0] = a + b;
			if (!big) {
				v[4] = (u32)v[4];
				v[0] = (u32)v[0];
			}
		}
		for (i = 0; i < 8; i++) {
			h[i] += v[i];
			if (!big)
				h[i] = (u32)h[i];
		}
	}
	for (i = 0; i < bits / 8; i++)
		out[i] = h[i / ws] >> (ws - 1 - i % ws) * 8;
}

/* ---------- AES ---------- */

struct aes { u32 k[60]; int rounds; };

static uchar sbox[256], inv[256];
static u32 td[256];		/* one column of a decryption round; the others are it turned */

static int xt(int x)
{
	return (x << 1 ^ (x & 128 ? 0x1b : 0)) & 255;
}

static void aes_tables(void)
{
	int p = 1, q = 1, i;

	if (sbox[0])
		return;
	do {			/* p runs over all bytes, q is 1 / p */
		int x;
		p ^= xt(p);
		q ^= q << 1;
		q ^= q << 2;
		q ^= q << 4;
		q &= 255;
		if (q & 128)
			q ^= 9;
		x = q ^ (q << 1 | q >> 7) ^ (q << 2 | q >> 6) ^ (q << 3 | q >> 5) ^
		    (q << 4 | q >> 4);
		sbox[p] = (x ^ 0x63) & 255;
	} while (p != 1);
	sbox[0] = 0x63;
	for (i = 0; i < 256; i++)
		inv[sbox[i]] = i;
	for (i = 0; i < 256; i++) {
		int s = inv[i], s2 = xt(s), s4 = xt(s2), s8 = xt(s4);
		td[i] = (u32)(s8 ^ s4 ^ s2) << 24 | (s8 ^ s) << 16 | (s8 ^ s4 ^ s) << 8 |
			(s8 ^ s2 ^ s);
	}
}

static u32 subw(u32 x)
{
	return (u32)sbox[x >> 24] << 24 | sbox[x >> 16 & 255] << 16 |
	       sbox[x >> 8 & 255] << 8 | sbox[x & 255];
}

/* dec: ready for aes_dec(), which runs the rounds backwards */
static void aes_key(struct aes *a, const uchar *key, int len, int dec)
{
	int nk = len / 4, n, i, rc = 1;

	aes_tables();
	a->rounds = nk + 6;
	n = (a->rounds + 1) * 4;
	for (i = 0; i < nk; i++)
		a->k[i] = (u32)key[4 * i] << 24 | key[4 * i + 1] << 16 |
			  key[4 * i + 2] << 8 | key[4 * i + 3];
	for (; i < n; i++) {
		u32 t = a->k[i - 1];
		if (i % nk == 0) {
			t = subw(rol(t, 8)) ^ (u32)rc << 24;
			rc = xt(rc);
		} else if (nk > 6 && i % nk == 4) {
			t = subw(t);
		}
		a->k[i] = a->k[i - nk] ^ t;
	}
	if (dec)
		for (i = 4; i < n - 4; i++) {
			u32 t = subw(a->k[i]);
			a->k[i] = td[t >> 24] ^ rol(td[t >> 16 & 255], 24) ^
				  rol(td[t >> 8 & 255], 16) ^ rol(td[t & 255], 8);
		}
}

static void aes_dec(const struct aes *a, const uchar in[16], uchar out[16])
{
	const u32 *k = a->k + a->rounds * 4;
	u32 s[4], t[4];
	int i, r;

	for (i = 0; i < 4; i++)
		s[i] = ((u32)in[4 * i] << 24 | in[4 * i + 1] << 16 | in[4 * i + 2] << 8 |
			in[4 * i + 3]) ^ k[i];
	for (r = a->rounds - 1; r > 0; r--) {
		k -= 4;
		for (i = 0; i < 4; i++)
			t[i] = td[s[i] >> 24] ^ rol(td[s[(i + 3) & 3] >> 16 & 255], 24) ^
			       rol(td[s[(i + 2) & 3] >> 8 & 255], 16) ^
			       rol(td[s[(i + 1) & 3] & 255], 8) ^ k[i];
		memcpy(s, t, sizeof(s));
	}
	k -= 4;
	for (i = 0; i < 4; i++) {
		u32 x = ((u32)inv[s[i] >> 24] << 24 | inv[s[(i + 3) & 3] >> 16 & 255] << 16 |
			 inv[s[(i + 2) & 3] >> 8 & 255] << 8 | inv[s[(i + 1) & 3] & 255]) ^ k[i];
		out[4 * i] = x >> 24;
		out[4 * i + 1] = x >> 16;
		out[4 * i + 2] = x >> 8;
		out[4 * i + 3] = x;
	}
}

/* only for the 256-bit key's sums: short, not quick */
static void aes_enc(const struct aes *a, const uchar in[16], uchar out[16])
{
	uchar s[16], t[16];
	int r, i;

	for (i = 0; i < 16; i++)
		s[i] = in[i] ^ a->k[i >> 2] >> (24 - (i & 3) * 8);
	for (r = 1; r <= a->rounds; r++) {
		for (i = 0; i < 16; i++)
			t[i] = sbox[s[(i + (i & 3) * 4) & 15]];
		for (i = 0; i < 16; i += 4) {
			const uchar *c = t + i;
			int all = c[0] ^ c[1] ^ c[2] ^ c[3], j;
			for (j = 0; j < 4; j++)
				s[i + j] = r == a->rounds ? c[j] :
					   c[j] ^ all ^ xt(c[j] ^ c[(j + 1) & 3]);
		}
		for (i = 0; i < 16; i++)
			s[i] ^= a->k[r * 4 + (i >> 2)] >> (24 - (i & 3) * 8);
	}
	memcpy(out, s, 16);
}

/* ---------- RC4 ---------- */

struct rc4 { uchar s[256], i, j; };

static void rc4_key(struct rc4 *r, const uchar *key, int len)
{
	int i, j = 0;

	for (i = 0; i < 256; i++)
		r->s[i] = i;
	for (i = 0; i < 256; i++) {
		uchar t = r->s[i];
		j = (j + t + key[i % len]) & 255;
		r->s[i] = r->s[j];
		r->s[j] = t;
	}
	r->i = r->j = 0;
}

static void rc4_run(struct rc4 *r, const uchar *in, uchar *out, int n)
{
	while (n-- > 0) {
		uchar a = r->s[++r->i], b;
		r->j += a;
		b = r->s[r->j];
		r->s[r->i] = b;
		r->s[r->j] = a;
		*out++ = *in++ ^ r->s[(uchar)(a + b)];
	}
}

/* ---------- the document's key ---------- */

enum { C_NONE, C_RC4, C_AES };

static uchar dkey[32];
static int dkey_len;		/* 0: the document isn't locked */
static int how_streams, how_strings, v5;

void crypt_none(void)
{
	dkey_len = 0;
}

/* the 256-bit kind's hash of an empty password (revision 5 and 6) */
static void hash5(int rev, const uchar *salt, uchar out[32])
{
	uchar k[64], e[64 * 64], *p;
	int round, i, n = 32, bits = 256;

	sha(256, salt, 8, k);
	if (rev >= 6) {
		for (round = 0; round < 64 || e[n * 64 - 1] > round - 32; round++) {
			struct aes a;
			uchar iv[16];
			int sum = 0;
			n = bits / 8;
			for (i = 0; i < 64; i++)
				memcpy(e + i * n, k, n);
			aes_key(&a, k, 16, 0);
			memcpy(iv, k + 16, 16);
			for (p = e; p < e + n * 64; p += 16) {
				for (i = 0; i < 16; i++)
					iv[i] ^= p[i];
				aes_enc(&a, iv, p);
				memcpy(iv, p, 16);
			}
			for (i = 0; i < 16; i++)
				sum += e[i];
			bits = 256 + sum % 3 * 128;
			sha(bits, e, n * 64, k);
			tick();
		}
	}
	memcpy(out, k, 32);
}

/* what a crypt filter does */
static int filter_kind(struct ob cf, struct ob name, int none)
{
	char b[64];
	struct ob m;

	if (ob_name(name, b, sizeof(b)) < 0 || !strcmp(b, "Identity"))
		return C_NONE;
	m = dict_get(dict_get(cf, b), "CFM");
	return name_is(m, "V2") ? C_RC4 :
	       name_is(m, "AESV2") || name_is(m, "AESV3") ? C_AES :
	       name_is(m, "None") ? C_NONE : none;
}

int crypt_open(struct ob enc, struct ob id)
{
	static const uchar pad[33] =
		"\x28\xBF\x4E\x5E\x4E\x75\x8A\x41\x64\x00\x4E\x56\xFF\xFA\x01\x08"
		"\x2E\x2E\x00\xB6\xD0\x68\x3E\x80\x2F\x0C\xA9\xFE\x64\x53\x69\x7A";
	uchar o[48], u[48], k[32], x[32], idb[64];
	int v = ob_int(dict_get(enc, "V"), 0), rev = ob_int(dict_get(enc, "R"), 2);
	int len = ob_int(dict_get(enc, "Length"), 40) / 8, idn, i, j;
	double perm = ob_num(dict_get(enc, "P"), 0);
	u32 p = perm < 0 ? (u32)(int)perm : (u32)perm;
	struct ob cf = dict_get(enc, "CF");
	struct md5 m;

	dkey_len = 0;		/* these strings are not locked themselves */
	if (!name_is(dict_get(enc, "Filter"), "Standard"))
		return 0;
	memset(o, 0, sizeof(o));
	memset(u, 0, sizeof(u));
	ob_string(dict_get(enc, "O"), o, 48);
	ob_string(dict_get(enc, "U"), u, 48);
	idn = ob_string(id, idb, sizeof(idb));
	how_streams = how_strings = C_RC4;
	v5 = v >= 5;
	if (v >= 4) {
		how_streams = filter_kind(cf, dict_get(enc, "StmF"), C_RC4);
		how_strings = filter_kind(cf, dict_get(enc, "StrF"), C_RC4);
		len = 16;
	}
	if (v5) {
		uchar ue[32], perms[16];
		struct aes a;
		if (ob_string(dict_get(enc, "UE"), ue, 32) != 32)
			return 0;
		hash5(rev, u + 40, k);
		aes_key(&a, k, 32, 1);
		aes_dec(&a, ue, dkey);
		aes_dec(&a, ue + 16, dkey + 16);
		for (i = 0; i < 16; i++)
			dkey[i + 16] ^= ue[i];
		/* the right key makes the permissions readable */
		if (ob_string(dict_get(enc, "Perms"), perms, 16) == 16) {
			aes_key(&a, dkey, 32, 1);
			aes_dec(&a, perms, x);
			if (memcmp(x + 9, "adb", 3))
				return 0;
		}
		dkey_len = 32;
		return 1;
	}
	if (len < 5 || len > 16 || v < 2)
		len = v < 2 ? 5 : 16;
	md5_init(&m);
	md5_add(&m, pad, 32);
	md5_add(&m, o, 32);
	x[0] = p;
	x[1] = p >> 8;
	x[2] = p >> 16;
	x[3] = p >> 24;
	md5_add(&m, x, 4);
	md5_add(&m, idb, idn);
	if (rev >= 4 && !ob_bool(dict_get(enc, "EncryptMetadata"), 1))
		md5_add(&m, "\377\377\377\377", 4);
	md5_end(&m, k);
	if (rev >= 3)
		for (i = 0; i < 50; i++) {
			md5_init(&m);
			md5_add(&m, k, len);
			md5_end(&m, k);
		}
	/* is it the right one? */
	{
		struct rc4 r;
		if (rev < 3) {
			rc4_key(&r, k, len);
			rc4_run(&r, pad, x, 32);
			i = !memcmp(x, u, 32);
		} else {
			md5_init(&m);
			md5_add(&m, pad, 32);
			md5_add(&m, idb, idn);
			md5_end(&m, x);
			for (i = 0; i < 20; i++) {
				uchar t[16];
				for (j = 0; j < len; j++)
					t[j] = k[j] ^ i;
				rc4_key(&r, t, len);
				rc4_run(&r, x, x, 16);
			}
			i = !memcmp(x, u, 16);
		}
	}
	if (!i)
		return 0;
	memcpy(dkey, k, len);
	dkey_len = len;
	return 1;
}

/* an object's own key; its length */
static int obj_key(int num, int gen, int aes, uchar k[32])
{
	struct md5 m;
	uchar x[5] = { num, num >> 8, num >> 16, gen, gen >> 8 };

	if (v5) {
		memcpy(k, dkey, 32);
		return 32;
	}
	md5_init(&m);
	md5_add(&m, dkey, dkey_len);
	md5_add(&m, x, 5);
	if (aes)
		md5_add(&m, "sAlT", 4);
	md5_end(&m, k);
	return dkey_len + 5 > 16 ? 16 : dkey_len + 5;
}

int crypt_string(uchar *s, int n, int num, int gen)
{
	uchar k[32], iv[16], t[16];
	int len, i, out = 0;

	if (!dkey_len || how_strings == C_NONE)
		return n;
	len = obj_key(num, gen, how_strings == C_AES, k);
	if (how_strings == C_RC4) {
		struct rc4 r;
		rc4_key(&r, k, len);
		rc4_run(&r, s, s, n);
		return n;
	} else {
		struct aes a;
		aes_key(&a, k, len, 1);
		if (n < 32)
			return 0;
		memcpy(iv, s, 16);
		for (i = 16; i + 16 <= n; i += 16) {
			int j;
			memcpy(t, s + i, 16);
			aes_dec(&a, t, s + out);
			for (j = 0; j < 16; j++)
				s[out + j] ^= iv[j];
			memcpy(iv, t, 16);
			out += 16;
		}
		if (s[out - 1] >= 1 && s[out - 1] <= 16)
			out -= s[out - 1];
		return out;
	}
}

/* ---------- streams ---------- */

#define CBUF	1024

struct cst {
	struct rc4 r;
	struct aes a;
	uchar iv[16], out[CBUF];
};

static int rc4_fill(struct st *s)
{
	struct cst *c = s->x;
	int n;

	if (s->src->p >= s->src->e && !s->src->fill(s->src))
		return 0;
	n = s->src->e - s->src->p < CBUF ? s->src->e - s->src->p : CBUF;
	rc4_run(&c->r, s->src->p, c->out, n);
	s->src->p += n;
	s->p = c->out;
	s->e = c->out + n;
	return 1;
}

static int aes_fill(struct st *s)
{
	struct cst *c = s->x;
	uchar in[16];
	int i, n = 0;

	while (n < CBUF && st_read(s->src, in, 16) == 16) {
		aes_dec(&c->a, in, c->out + n);
		for (i = 0; i < 16; i++)
			c->out[n + i] ^= c->iv[i];
		memcpy(c->iv, in, 16);
		n += 16;
	}
	/* the last block says how much of it is filling */
	if (n && s->src->p >= s->src->e && !s->src->fill(s->src) &&
	    c->out[n - 1] >= 1 && c->out[n - 1] <= 16)
		n -= c->out[n - 1];
	s->p = c->out;
	s->e = c->out + n;
	return n > 0;
}

struct st *crypt_stream(struct st *src, struct ob dict)
{
	struct ob f = dict_get(dict, "Filter");
	struct st *s;
	struct cst *c;
	uchar k[32];
	int len;

	if (!dkey_len || !dict.num || how_streams == C_NONE)
		return src;
	if (ob_type(f) == T_ARR)
		f = arr_get(f, 0);
	if (name_is(f, "Crypt"))	/* its own filter: only Identity is used */
		return src;
	s = mget(sizeof(*s));
	c = s->x = mget(sizeof(*c));
	s->src = src;
	len = obj_key(dict.num, dict.gen, how_streams == C_AES, k);
	if (how_streams == C_RC4) {
		rc4_key(&c->r, k, len);
		s->fill = rc4_fill;
	} else {
		aes_key(&c->a, k, len, 1);
		st_read(src, c->iv, 16);
		s->fill = aes_fill;
	}
	return s;
}
