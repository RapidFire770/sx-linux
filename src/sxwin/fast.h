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

#endif
