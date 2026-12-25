/*
 * util.c - memory, growing text, letters in UTF-8 and UTF-16, and writing a
 * file without losing the old one when it goes wrong.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "office.h"

void (*no_memory)(void);

static void out_of_memory(void)
{
	void (*f)(void) = no_memory;

	no_memory = NULL;		/* not again from in there */
	if (f)
		f();
	fprintf(stderr, "Out of memory\n");
	_exit(1);
}

void *xalloc(size_t n)
{
	void *p = calloc(1, n ? n : 1);

	if (!p)
		out_of_memory();
	return p;
}

void *xrealloc(void *p, size_t n)
{
	p = realloc(p, n ? n : 1);
	if (!p)
		out_of_memory();
	return p;
}

char *xstrdup(const char *s)
{
	size_t n = strlen(s) + 1;

	return memcpy(xalloc(n), s, n);
}

void buf_add(struct buf *b, const char *s, int n)
{
	if (n < 0)
		n = strlen(s);
	if (b->n + n + 1 > b->cap) {
		b->cap = (b->n + n + 64) * 3 / 2;
		b->s = xrealloc(b->s, b->cap);
	}
	memcpy(b->s + b->n, s, n);
	b->n += n;
	b->s[b->n] = 0;
}

void buf_free(struct buf *b)
{
	free(b->s);
	memset(b, 0, sizeof(*b));
}

/* ---- letters ---- */

/* what isn't UTF-8 is taken for Windows' code page, near enough */
int u8_get(const char **s, const char *end)
{
	const uchar *p = (const uchar *)*s;
	int c, n, k;

	if (*s >= end)
		return -1;
	c = *p;
	n = c < 0xC2 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : c < 0xF5 ? 3 : 0;
	if (!n || end - *s <= n) {
		(*s)++;
		return c;
	}
	for (k = 1; k <= n; k++)
		if ((p[k] & 0xC0) != 0x80) {
			(*s)++;
			return c;
		}
	c &= 0x3F >> n;
	for (k = 1; k <= n; k++)
		c = c << 6 | (p[k] & 0x3F);
	*s += n + 1;
	return c;
}

int u8_put(char *o, int c)
{
	if (c < 0x80) {
		o[0] = c;
		return 1;
	}
	if (c < 0x800) {
		o[0] = 0xC0 | c >> 6;
		o[1] = 0x80 | (c & 0x3F);
		return 2;
	}
	if (c < 0x10000) {
		o[0] = 0xE0 | c >> 12;
		o[1] = 0x80 | (c >> 6 & 0x3F);
		o[2] = 0x80 | (c & 0x3F);
		return 3;
	}
	o[0] = 0xF0 | c >> 18;
	o[1] = 0x80 | (c >> 12 & 0x3F);
	o[2] = 0x80 | (c >> 6 & 0x3F);
	o[3] = 0x80 | (c & 0x3F);
	return 4;
}

int u16_of(const char *s, int n, u16 *o)
{
	const char *end = s + n;
	int c, k = 0;

	while ((c = u8_get(&s, end)) >= 0) {
		if (c >= 0x10000) {
			c -= 0x10000;
			o[k++] = 0xD800 | c >> 10;
			c = 0xDC00 | (c & 0x3FF);
		}
		o[k++] = c;
	}
	return k;
}

int u16_get(const u16 *s, int n, int *i)
{
	int c = s[(*i)++];

	if (c >= 0xD800 && c < 0xDC00 && *i < n && s[*i] >= 0xDC00 && s[*i] < 0xE000)
		c = 0x10000 + ((c & 0x3FF) << 10) + (s[(*i)++] & 0x3FF);
	return c;
}

int u8_of(const u16 *s, int n, char *o)
{
	char *q = o;
	int i = 0;

	while (i < n) {
		int c = u16_get(s, n, &i);

		if (c >= 0xD800 && c < 0xE000)
			c = 0xFFFD;		/* half a letter */
		q += u8_put(q, c);
	}
	return q - o;
}

int upper(int c)
{
	if (c < 0x80)
		return c >= 'a' && c <= 'z' ? c - 32 : c;
	if (c >= 0xE0 && c <= 0xFE && c != 0xF7)
		return c - 32;
	if (c == 0xFF)
		return 0x178;
	if (c >= 0x100 && c < 0x178 && c != 0x131 && c != 0x138 && c != 0x149) {
		/* pairs, but the capital is odd in the middle of them */
		if (c >= 0x139 && c <= 0x148)
			return c & 1 ? c : c - 1;
		return c & ~1;
	}
	if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2)
		return c - 32;
	if (c >= 0x430 && c <= 0x44F)
		return c - 32;
	return c;
}

int is_word(int c)
{
	if (c < 0x80)
		return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
			(c >= 'A' && c <= 'Z');
	return (c >= 0xC0 && c != 0xD7 && c != 0xF7 && c < 0x2000) ||
		c == 0xAA || c == 0xBA || c == 0x2019 || (c > 0x2C00 && c < 0xE000);
}

/* ---- files ---- */

const uchar *map_file(const char *path, size_t *n)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	void *p;

	if (fd < 0)
		return NULL;
	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || !st.st_size ||
	    st.st_size > 0x7000000) {
		if (!errno || S_ISDIR(st.st_mode))
			errno = EINVAL;
		close(fd);
		return NULL;
	}
	*n = st.st_size;
	p = mmap(NULL, *n, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	return p == MAP_FAILED ? NULL : p;
}

void unmap_file(const uchar *p, size_t n)
{
	if (p)
		munmap((void *)p, n);
}

/* the file a link stands for, so that the link stays; and the name beside it */
static char real[4096], beside[4200];

const char *safe_open(const char *path)
{
	if (!realpath(path, real))
		snprintf(real, sizeof(real), "%s", path);
	snprintf(beside, sizeof(beside), "%s.new~", real);
	return beside;
}

int safe_done(const char *path, int ok)
{
	struct stat st;
	int e, fd;

	(void)path;
	if (ok) {
		if (stat(real, &st) == 0)
			chmod(beside, st.st_mode & 07777);
		/* on the card before it takes the old one's place */
		fd = open(beside, O_RDONLY);
		if (fd >= 0) {
			if (fsync(fd) < 0 && errno != EINVAL)
				ok = 0;
			close(fd);
		}
		if (ok && rename(beside, real) == 0)
			return 1;
	}
	e = errno;
	unlink(beside);
	errno = e;
	return 0;
}

/* ---- what files have in common ---- */

struct buf lost;

void lose(const char *what)
{
	if (lost.s && strstr(lost.s, what))
		return;
	if (lost.n)
		buf_add(&lost, ", ", 2);
	buf_add(&lost, what, -1);
}

int points(const char *s)
{
	char *e;
	double v;

	if (!s)
		return 0;
	v = strtod(s, &e);
	if (!strncmp(e, "in", 2))
		v *= 1440;
	else if (!strncmp(e, "cm", 2))
		v *= 1440 / 2.54;
	else if (!strncmp(e, "mm", 2))
		v *= 1440 / 25.4;
	else if (!strncmp(e, "pt", 2))
		v *= 20;
	else if (!strncmp(e, "pc", 2))
		v *= 240;
	else if (!strncmp(e, "px", 2))
		v *= 15;
	return v > 31000 ? 31000 : v < -31000 ? -31000 : (int)(v < 0 ? v - .5 : v + .5);
}

int hex_colour(const char *s)
{
	char *e;
	long v;

	if (!s)
		return NO_COLOUR;
	if (*s == '#')
		s++;
	v = strtol(s, &e, 16);
	return e - s == 6 && !*e ? (int)v : NO_COLOUR;
}

int sine(int a16)
{
	static const int q[19] = {	/* every 5 degrees */
		0, 5712, 11380, 16962, 22415, 27697, 32768, 37590, 42126, 46341,
		50203, 53684, 56756, 59396, 61584, 63303, 64540, 65287, 65536
	};
	int neg = 0, k, r, y, d2;

	a16 %= 360 * 16;
	if (a16 < 0)
		a16 += 360 * 16;
	if (a16 >= 180 * 16) {
		a16 -= 180 * 16;
		neg = 1;
	}
	if (a16 > 90 * 16)
		a16 = 180 * 16 - a16;
	k = a16 / 80;
	r = a16 % 80;
	if (k >= 18)
		return neg ? -65536 : 65536;
	y = q[k] + (q[k + 1] - q[k]) * r / 80;
	/* it bulges over the straight line between two: h * h / 8 * sin at most */
	d2 = (int)((long long)y * r * (80 - r) / 1681000);
	y += d2;
	return neg ? -y : y;
}
