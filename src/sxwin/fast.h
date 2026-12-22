/*
 * fast.h: filling and copying runs of bytes, 4 bytes an instruction.
 *
 * The server's drawing and painting are mostly short runs: a row of a
 * menu is 20-odd bytes a plane. gcc's own memset/memcpy at -Os are a
 * byte at a time (rep stosb / movsb), and musl's are a function call
 * that costs as much as a short run. These are inline: bytes up to a
 * 4-byte boundary, then rep stosl / movsl, then the rest. Into video
 * memory the dwords go over the ISA bus as two word writes, 0.27 us a
 * byte against 0.51 for byte writes on the laptop (sxdemo bus).
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SX_FAST_H
#define SX_FAST_H

#include <stdint.h>
#include <string.h>

/* 4 and 2 bytes at any address, in anything */
typedef uint32_t __attribute__((aligned(1), may_alias)) uint32_u;
typedef uint16_t __attribute__((aligned(1), may_alias)) uint16_u;

static inline void fill8(unsigned char *d, int v, int n)
{
#ifdef __i386__
	if (n >= 8) {
		uint32_t v4 = (uint32_t)(unsigned char)v * 0x01010101u;
		int k;

		while ((uintptr_t)d & 3) {
			*d++ = v;
			n--;
		}
		k = n >> 2;
		n &= 3;
		__asm__ volatile ("rep stosl" : "+D" (d), "+c" (k) : "a" (v4)
				  : "memory");
	}
	while (n-- > 0)
		*d++ = v;
#else
	memset(d, v, n);
#endif
}

/* forwards only: d and s must not overlap */
static inline void copy8(void *dst, const void *src, int n)
{
#ifdef __i386__
	unsigned char *d = dst;
	const unsigned char *s = src;

	if (n >= 8) {
		int k;

		while ((uintptr_t)d & 3) {
			*d++ = *s++;
			n--;
		}
		k = n >> 2;
		n &= 3;
		__asm__ volatile ("rep movsl" : "+D" (d), "+S" (s), "+c" (k)
				  : : "memory");
	}
	while (n-- > 0)
		*d++ = *s++;
#else
	memcpy(dst, src, n);
#endif
}

/*
 * The same few bytes in each of many rows (a run of text, a narrow
 * window part): column by column, four bytes wide while they fit, so a
 * column is one short loop. A copy8 for each row costs more to start
 * than a few bytes take to copy. d is made even first: video memory is
 * 16 bits wide, and its rows are all an even number of bytes apart.
 * x is XORed into what is copied.
 */
#define NARROW	16	/* bytes; from here on row by row is quicker */

static inline void copy_cols(unsigned char *d, int dstep,
	const unsigned char *s, int sstep, int n, int rows, uint32_t x)
{
	while (n > 0) {
		unsigned char *q = d;
		const unsigned char *p = s;
		int r = rows, k;

		if (n >= 4 && !((uintptr_t)d & 1)) {
			do {
				*(uint32_u *)q = *(const uint32_u *)p ^ x;
				q += dstep;
				p += sstep;
			} while (--r);
			k = 4;
		} else if (n >= 2 && !((uintptr_t)d & 1)) {
			do {
				*(uint16_u *)q = *(const uint16_u *)p ^ x;
				q += dstep;
				p += sstep;
			} while (--r);
			k = 2;
		} else {
			do {
				*q = *p ^ x;
				q += dstep;
				p += sstep;
			} while (--r);
			k = 1;
		}
		d += k;
		s += k;
		n -= k;
	}
}

#endif
