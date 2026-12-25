/*
 * font.c - the letters: how wide they are and what they look like.
 *
 * The widths come from the TrueType fonts, so that lines and pages break at
 * the same places on the screen, on paper and at any zoom. What the screen
 * shows are ready-made pictures (fonts/ *.sxf, see tools/mkofficefonts.py)
 * up to 26 pixels a letter; bigger ones, and letters that Windows' code page
 * hasn't, are drawn here from the outlines and kept.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "office.h"

#ifndef READ_DIR			/* the PDF Reader's fonts */
#define READ_DIR	"/usr/share/sxread/"
#endif
#ifndef OFFICE_DIR
#define OFFICE_DIR	"/data/lib/office/"
#endif

/* a font of ours, and the ones it stands for: the same letters' widths where
 * there is a free font that has them, else the one that looks most like it */
static const struct {
	const char *file;		/* .sxf */
	uchar styles;			/* which there are: a bit each */
	uchar read;			/* its .ttf is the PDF Reader's */
	uchar kind;
} families[NFAMILY + 1] = {
	[F_SANS] =  { "sans",  15, 1, 0 },
	[F_SERIF] = { "serif", 15, 1, FK_SERIF },
	[F_MONO] =  { "mono",  15, 1, FK_MONO },
	[F_CARL] =  { "carl",  15, 0, 0 },
	[F_CALA] =  { "cala",  15, 0, FK_SERIF },
	[F_GELA] =  { "gela",  15, 0, FK_SERIF },
	[F_VERD] =  { "verd",  15, 0, 0 },
	[F_TAHO] =  { "taho",  15, 0, 0 },
	[F_FIRA] =  { "fira",  15, 0, 0 },
	[F_COMI] =  { "comi",  15, 0, 0 },
	[F_ANTO] =  { "anto",   5, 0, 0 },
	[F_GARA] =  { "gara",  15, 0, FK_SERIF },
	[F_PAGE] =  { "page",  15, 0, FK_SERIF },
	[F_ADVE] =  { "adve",  15, 0, 0 },
	[F_HECN] =  { "hecn",  15, 0, 0 },
	[F_CHOR] =  { "chor",   1, 0, FK_SERIF },
	[F_OPEN] =  { "open",  15, 0, 0 },
	[F_ROBO] =  { "robo",  15, 0, 0 },
	[F_LATO] =  { "lato",  15, 0, 0 },
	[F_MONT] =  { "mont",  15, 0, 0 },
	[F_INCO] =  { "inco",  15, 0, FK_MONO },
	[F_SIGNS] = { "signs",  1, 1, 0 },
};
static const char *const style_name[4] = { "", "b", "i", "bi" };

const char *const font_list[] = {
	"Arial", "Arial Narrow", "Book Antiqua", "Calibri", "Cambria", "Century Gothic",
	"Comic Sans MS", "Consolas", "Courier New", "Garamond", "Georgia", "Impact", "Lato",
	"Liberation Mono", "Liberation Sans", "Liberation Serif", "Monotype Corsiva",
	"Montserrat", "Open Sans", "Palatino Linotype", "Roboto", "Segoe UI", "Tahoma",
	"Times New Roman", "Trebuchet MS", "Verdana", NULL
};

int family_of(const char *name)
{
	/* the first part that is in the name counts: a whole name comes before
	 * a word that many have */
	static const struct { const char *part; int f; } known[] = {
		{ "carlito", F_CARL }, { "calibri", F_CARL }, { "aptos", F_CARL },
		{ "candara", F_CARL }, { "corbel", F_CARL },
		{ "caladea", F_CALA }, { "cambria", F_CALA },
		{ "consola", F_INCO }, { "mono", F_MONO },
		{ "courier", F_MONO }, { "typewriter", F_MONO }, { "code", F_MONO },
		{ "lucida console", F_MONO }, { "menlo", F_MONO }, { "monaco", F_MONO },
		{ "comic", F_COMI },
		{ "impact", F_ANTO }, { "anton", F_ANTO }, { "haettenschweiler", F_ANTO },
		{ "narrow", F_HECN }, { "sans condensed", F_TAHO },
		{ "serif condensed", F_SERIF }, { "condensed", F_HECN },
		{ "tahoma", F_TAHO },
		{ "verdana", F_VERD }, { "dejavu sans", F_VERD }, { "bitstream vera", F_VERD },
		{ "lucida sans", F_VERD }, { "lucida grande", F_VERD }, { "geneva", F_VERD },
		{ "trebuchet", F_FIRA }, { "fira", F_FIRA },
		{ "century gothic", F_ADVE }, { "avant", F_ADVE }, { "adventor", F_ADVE },
		{ "futura", F_ADVE },
		{ "open sans", F_OPEN }, { "segoe ui", F_OPEN }, { "noto sans", F_OPEN },
		{ "droid sans", F_OPEN }, { "source sans", F_OPEN },
		{ "montserrat", F_MONT }, { "poppins", F_MONT }, { "raleway", F_MONT },
		{ "lato", F_LATO },
		{ "georgia", F_GELA }, { "gelasio", F_GELA }, { "constantia", F_GELA },
		{ "schoolbook", F_GELA }, { "bookman", F_GELA },
		{ "garamond", F_GARA }, { "goudy", F_GARA }, { "perpetua", F_GARA },
		{ "baskerville", F_GARA },
		{ "palatino", F_PAGE }, { "palladio", F_PAGE }, { "pagella", F_PAGE },
		{ "antiqua", F_PAGE },
		{ "corsiva", F_CHOR }, { "chancery", F_CHOR }, { "chorus", F_CHOR },
		{ "script", F_CHOR }, { "handwriting", F_CHOR },
		{ "sans", F_SANS }, { "serif", F_SERIF }, { "times", F_SERIF },
		{ "roman", F_SERIF }, { "slab", F_SERIF }, { "book", F_SERIF },
		{ "century", F_SERIF }, { "minion", F_SERIF }, { "merriweather", F_SERIF },
		{ "roboto", F_ROBO },
	};
	unsigned i;

	if (!strncasecmp(name, "monotype", 8))		/* not a "mono" one */
		name += 8;
	for (i = 0; i < sizeof(known) / sizeof(known[0]); i++)
		if (strcasestr(name, known[i].part))
			return known[i].f;
	return F_SANS;
}

const char *family_file(int family)
{
	return families[family].file;
}

int family_kind(int family)
{
	return families[family].kind;
}

int family_style(int family, int style)
{
	if (families[family].styles >> style & 1)
		return style;
	return families[family].styles >> (style & 2) & 1 ? style & 2 : 0;
}

/* ---------- code page 1252 ---------- */

static const u16 high[32] = {
	0x20AC, 0, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030,
	0x160, 0x2039, 0x152, 0, 0x17D, 0, 0, 0x2018, 0x2019, 0x201C, 0x201D,
	0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0, 0x17E, 0x178
};

int slot_of(int c)
{
	int i;

	if (c < 0x7F)
		return c - 32;		/* less than 0: -1 and below */
	if (c >= 0xA0 && c < 0x100)
		return c - 32;
	if (c >= 0x152)
		for (i = 0; i < 32; i++)
			if (high[i] == c)
				return 96 + i;
	return -1;
}

static int letter_of(int slot)
{
	return slot >= 96 && slot < 128 ? high[slot - 96] : slot + 32;
}

/* ---------- the files ---------- */

static u32 le4(const uchar *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}

/* a part of a family's file: the .ttf (0) or the pictures (1) of a style;
 * tools/mkofficefonts.py says what is where */
static const uchar *part(int family, int style, int which, size_t *n)
{
	static struct { const uchar *d; size_t n; int tried; } file[NFAMILY];
	char path[300];
	const uchar *d;
	u32 at, len;

	*n = 0;
	if (family >= NFAMILY)
		return NULL;
	if (!file[family].tried) {
		file[family].tried = 1;
		snprintf(path, sizeof(path), "%s%s.sxf", OFFICE_DIR, families[family].file);
		file[family].d = map_file(path, &file[family].n);
		if (!file[family].d)
			fprintf(stderr, "No font %s\n", path);
	}
	d = file[family].d;
	if (!d || file[family].n < 68 || memcmp(d, "SXF2", 4))
		return NULL;
	at = le4(d + 4 + 16 * style + 8 * which);
	len = le4(d + 8 + 16 * style + 8 * which);
	if (!len || at > file[family].n || len > file[family].n - at)
		return NULL;
	*n = len;
	return d + at;
}

/* ---------- the TrueType fonts ---------- */

struct ttf {
	const uchar *d;
	size_t len;
	int tried;
	u32 loca, glyf, glyf_len, hmtx, cmap;
	int longloca, nglyphs, nhm, upem, up, down, gap;
};
static struct ttf ttfs[NFAMILY + 1][4];
static struct ttf *f;			/* the one that is used now */

static int g8(u32 at) { return at < f->len ? f->d[at] : 0; }
static int g16(u32 at) { return g8(at) << 8 | g8(at + 1); }
static int gs16(u32 at) { return (short)g16(at); }
static u32 g32(u32 at) { return (u32)g16(at) << 16 | g16(at + 2); }

static u32 table(const char *tag, u32 *len)
{
	int n = g16(4), i;

	for (i = 0; i < n && i < 100; i++) {
		u32 e = 12 + 16 * i;

		if (e + 16 <= f->len && !memcmp(f->d + e, tag, 4)) {
			if (len)
				*len = g32(e + 12);
			return g32(e + 8);
		}
	}
	return 0;
}

/* f is that font; 0: it isn't there, and has no letters */
static int use(int family, int style)
{
	char path[300];
	u32 head, maxp, hhea, cmap;
	int i, n;

	style = family_style(family, style);
	f = &ttfs[family][style];
	if (f->tried)
		return f->d != NULL;
	f->tried = 1;
	f->upem = 1000;
	f->up = 900;
	f->down = 250;
	if (families[family].read) {
		snprintf(path, sizeof(path), "%s%s%s.ttf", READ_DIR, families[family].file,
			 style_name[style]);
		f->d = map_file(path, &f->len);
		if (!f->d)
			fprintf(stderr, "No font %s\n", path);
	} else {
		f->d = part(family, style, 0, &f->len);
	}
	if (!f->d)
		return 0;
	head = table("head", NULL);
	maxp = table("maxp", NULL);
	hhea = table("hhea", NULL);
	cmap = table("cmap", NULL);
	f->loca = table("loca", NULL);
	f->glyf = table("glyf", &f->glyf_len);
	f->hmtx = table("hmtx", NULL);
	if (g16(head + 18) >= 16)
		f->upem = g16(head + 18);
	f->longloca = g16(head + 50);
	f->nglyphs = g16(maxp + 4);
	f->up = gs16(hhea + 4);
	f->down = -gs16(hhea + 6);
	f->gap = gs16(hhea + 8);
	f->nhm = g16(hhea + 34);
	n = g16(cmap + 2);
	for (i = 0; i < n && i < 40; i++) {
		u32 t = cmap + g32(cmap + 8 + 8 * i);

		if (g16(t) == 4)
			f->cmap = t;
	}
	if (!f->cmap || f->nhm < 1 || !f->loca || !f->glyf || !f->hmtx) {
		f->d = NULL;
		return 0;
	}
	return 1;
}

static int glyph_of(unsigned u)
{
	u32 ends = f->cmap + 14, starts, d, r;
	int n = g16(f->cmap + 6) / 2, i, k;

	if (!f->d || u > 0xFFFF)
		return 0;
	starts = ends + 2 * n + 2;
	d = starts + 2 * n;
	r = d + 2 * n;
	for (i = 0; i < n && (unsigned)g16(ends + 2 * i) < u; i++)
		;
	if (i == n || (unsigned)g16(starts + 2 * i) > u)
		return 0;
	k = g16(r + 2 * i);
	if (!k)
		return (u + g16(d + 2 * i)) & 0xffff;
	k = g16(r + 2 * i + k + 2 * (u - g16(starts + 2 * i)));
	return k ? (k + g16(d + 2 * i)) & 0xffff : 0;
}

static int advance(int g)
{
	return f->d ? g16(f->hmtx + 4 * (g < f->nhm ? g : f->nhm - 1)) : 500;
}

/* letters that look like others we have, or take no room */
static int other(int c)
{
	switch (c) {
	case 0xA0: case 0x2002: case 0x2003: case 0x2007: case 0x2009: case 0x202F:
		return ' ';
	case 0xAD: case 0x2010: case 0x2011:
		return '-';
	case 0x2212:
		return 0x2013;
	case 0xF0B7: case 0xF0A7: case 0x25CF: case 0x2219:	/* Word's bullets */
		return 0x2022;
	case 0x25E6:
		return 0x25CB;
	}
	return c;
}

int real_family(int family, int c)
{
	if (slot_of(c) >= 0)
		return family;
	use(family, 0);
	if (glyph_of(c) || glyph_of(other(c)))
		return family;
	use(F_SIGNS, 0);
	return glyph_of(c) ? F_SIGNS : family;
}

int ttf_glyph(int family, int style, int c)
{
	int g;

	use(family, style);
	g = glyph_of(c);
	return g ? g : glyph_of(other(c));
}

int ttf_advance(int family, int style, int g)
{
	use(family, style);
	return (advance(g) * 1000 + f->upem / 2) / f->upem;
}

const uchar *ttf_file(int family, int style, size_t *n)
{
	use(family, style);
	*n = f->len;
	return f->d;
}

void ttf_box(int family, int style, int *up, int *down)
{
	use(family, style);
	*up = f->up * 1000 / f->upem;
	*down = f->down * 1000 / f->upem;
}

/* ---------- widths ---------- */

static struct face *faces;

/* font units to PT's: PT / 2 to a half point, 640 */
static int units(int v, int size)
{
	return (int)(((long long)v * size * 640 + f->upem / 2) / f->upem);
}

struct face *face_get(int family, int style, int size)
{
	struct face *a, **pp;
	int i;

	for (pp = &faces; (a = *pp); pp = &a->next)
		if (a->size == size && a->family == family && a->style == style) {
			*pp = a->next;		/* the last one used first */
			a->next = faces;
			return faces = a;
		}
	a = xalloc(sizeof(*a));
	a->family = family;
	a->style = style;
	a->size = size;
	use(family, style);
	a->up = units(f->up + f->gap, size);
	a->down = units(f->down, size);
	for (i = 0; i < 224; i++) {
		int g = glyph_of(letter_of(i));

		a->width[i] = units(advance(g ? g : glyph_of(other(letter_of(i)))), size);
	}
	a->next = faces;
	return faces = a;
}

int face_width(struct face *a, int c)
{
	int s = slot_of(c), fam;

	if (s >= 0)
		return a->width[s];
	if (c < 32 || (c >= 0x200B && c <= 0x200F) || c == 0xFEFF)
		return 0;
	fam = real_family(a->family, c);
	return units(advance(ttf_glyph(fam, a->style, c)), a->size);
}

/* ---------- pictures ---------- */

struct drawn {				/* one that was drawn here */
	struct drawn *next;
	int c;
	struct glyph g;
};
struct pixfont {
	struct pixfont *next;
	int family, style, ppem;
	const uchar *table;		/* the ready-made ones, or NULL */
	struct drawn *drawn[32];
};
static struct pixfont *pixfonts;
static long kept;			/* bytes in drawn letters */

static int l2(const uchar *p) { return p[0] | p[1] << 8; }

struct pixfont *pix_get(int family, int style, int ppem)
{
	struct pixfont *p, **pp;
	const uchar *d;
	size_t n;
	int i;

	style = family_style(family, style);
	if (ppem < 2)
		ppem = 2;
	if (ppem > 400)
		ppem = 400;
	for (pp = &pixfonts; (p = *pp); pp = &p->next)
		if (p->ppem == ppem && p->family == family && p->style == style) {
			*pp = p->next;
			p->next = pixfonts;
			return pixfonts = p;
		}
	p = xalloc(sizeof(*p));
	p->family = family;
	p->style = style;
	p->ppem = ppem;
	if (family < NFAMILY) {
		d = part(family, style, 1, &n);
		for (i = 0; d && i < l2(d + 4) && 16u + 8 * i <= n; i++) {
			const uchar *e = d + 8 + 8 * i;
			u32 at = l2(e + 4) | (u32)l2(e + 6) << 16;

			if (e[0] == ppem && at + 224 * 7 <= n)
				p->table = d + at;
		}
	}
	p->next = pixfonts;
	return pixfonts = p;
}

void pix_trim(void)
{
	struct pixfont *p;
	struct drawn *d;
	int i;

	if (kept < 200000)
		return;
	while ((p = pixfonts)) {
		pixfonts = p->next;
		for (i = 0; i < 32; i++)
			while ((d = p->drawn[i])) {
				p->drawn[i] = d->next;
				free(d);
			}
		free(p);
	}
	kept = 0;
}

/* ---------- from outlines to pixels: as Paint's text.c does it ---------- */

/* the letter being drawn: aw x ah pixels, each with the sum of what the
 * lines cover in it, 65536 all of it */
static int *acc, aw, ah;

/* points are in 1/256ths of a pixel */
static void line(int x0, int y0, int x1, int y1)
{
	int dir = 1, y, xt;

	if (y0 == y1)
		return;
	if (y0 > y1) {
		int t = x0; x0 = x1; x1 = t;
		t = y0; y0 = y1; y1 = t;
		dir = -1;
	}
	xt = x0;
	for (y = y0 >> 8; y <= (y1 - 1) >> 8; y++) {
		int ya = y * 256 > y0 ? y * 256 : y0;
		int yb = (y + 1) * 256 < y1 ? (y + 1) * 256 : y1, d = (yb - ya) * dir;
		int xe = yb == y1 ? x1 :
			x0 + (int)((long long)(yb - y0) * (x1 - x0) / (y1 - y0));
		int xa = xt < xe ? xt : xe, xb = xt < xe ? xe : xt, i, had = 0, w;
		int *a;

		xt = xe;
		if (y < 0 || y >= ah)
			continue;
		a = acc + (size_t)y * aw;
		if (xa < 0) xa = 0;
		if (xb < 0) xb = 0;
		if (xa > (aw - 2) << 8) xa = (aw - 2) << 8;
		if (xb > (aw - 2) << 8) xb = (aw - 2) << 8;
		w = xb - xa;
		for (i = xa >> 8; ; i++) {
			/* the part of it in column i: how high, and how far in */
			int l = i << 8 > xa ? i << 8 : xa;
			int r = (i + 1) << 8 < xb ? (i + 1) << 8 : xb;
			int part = r >= xb ? d - had : (int)((long long)d * (r - l) / w);
			int in = 512 - (l + r - 2 * (i << 8));	/* 0..512 */

			a[i] += part * in / 2;
			a[i + 1] += part * 256 - part * in / 2;
			had += part;
			if (r >= xb)
				break;
		}
	}
}

static void quad(int x0, int y0, int x1, int y1, int x2, int y2)
{
	int d = abs(x0 - 2 * x1 + x2) + abs(y0 - 2 * y1 + y2), n = 1, i;
	int x = x0, y = y0;

	while (n < 16 && n * n * 100 < d)
		n++;
	for (i = 1; i <= n; i++) {
		int u = n - i, nx, ny;

		nx = (int)((long long)(u * u) * x0 + 2LL * u * i * x1 + (long long)(i * i) * x2) / (n * n);
		ny = (int)((long long)(u * u) * y0 + 2LL * u * i * y1 + (long long)(i * i) * y2) / (n * n);
		line(x, y, nx, ny);
		x = nx;
		y = ny;
	}
}

static int g_size, g_x, g_y;

static int sc(int v)
{
	return (int)((long long)v * g_size * 256 / f->upem);
}

struct point { short x, y, on; };

static void outline(int g, int dx, int dy, int depth)
{
	u32 a, b, p, q;
	int nc, n, i, v, start = 0;
	struct point *t;

	if (!f->d || g < 0 || g >= f->nglyphs || depth > 4)
		return;
	a = f->longloca ? g32(f->loca + 4 * g) : (u32)g16(f->loca + 2 * g) * 2;
	b = f->longloca ? g32(f->loca + 4 * g + 4) : (u32)g16(f->loca + 2 * g + 2) * 2;
	if (b <= a || a >= f->glyf_len)
		return;
	p = f->glyf + a;
	nc = gs16(p);
	p += 10;
	if (nc < 0) {			/* made of other letters: e and an accent */
		int fl;

		do {
			int sub, x, y;

			fl = g16(p);
			sub = g16(p + 2);
			p += 4;
			if (fl & 1) {
				x = gs16(p);
				y = gs16(p + 2);
				p += 4;
			} else {
				x = (signed char)g8(p);
				y = (signed char)g8(p + 1);
				p += 2;
			}
			p += fl & 8 ? 2 : fl & 0x40 ? 4 : fl & 0x80 ? 8 : 0;
			outline(sub, dx + (fl & 2 ? x : 0), dy + (fl & 2 ? y : 0), depth + 1);
		} while ((fl & 0x20) && p < f->len);
		return;
	}
	if (!nc)
		return;
	n = g16(p + 2 * (nc - 1)) + 1;
	if (n > 4000 || !(t = calloc(n, sizeof(*t))))
		return;
	q = p + 2 * nc;
	q += 2 + g16(q);		/* over the hints */
	for (i = 0; i < n; ) {
		int fl = g8(q++), rep = fl & 8 ? g8(q++) : 0;

		for (; rep >= 0 && i < n; rep--)
			t[i++].on = fl;
	}
	for (v = i = 0; i < n; i++) {
		int fl = t[i].on;

		if (fl & 2) {
			v += fl & 16 ? g8(q) : -g8(q);
			q++;
		} else if (!(fl & 16)) {
			v += gs16(q);
			q += 2;
		}
		t[i].x = v;
	}
	for (v = i = 0; i < n; i++) {
		int fl = t[i].on;

		if (fl & 4) {
			v += fl & 32 ? g8(q) : -g8(q);
			q++;
		} else if (!(fl & 32)) {
			v += gs16(q);
			q += 2;
		}
		t[i].y = v;
	}
#define X(k)	(g_x + sc(t[k].x + dx))
#define Y(k)	(g_y - sc(t[k].y + dy))
	for (i = 0; i < nc; i++) {
		int end = g16(p + 2 * i), k, m, x0, y0, x, y, cx = 0, cy = 0, have = 0;

		if (end >= n || end < start)
			break;
		/* begin on a point of the line, or half way between two */
		if (t[start].on & 1) {
			x0 = X(start);
			y0 = Y(start);
		} else if (t[end].on & 1) {
			x0 = X(end);
			y0 = Y(end);
		} else {
			x0 = (X(start) + X(end)) / 2;
			y0 = (Y(start) + Y(end)) / 2;
		}
		x = x0;
		y = y0;
		for (k = start, m = end - start + 1; m > 0; m--, k++) {
			int nx = X(k), ny = Y(k);

			if (t[k].on & 1) {
				if (have)
					quad(x, y, cx, cy, nx, ny);
				else
					line(x, y, nx, ny);
				x = nx;
				y = ny;
				have = 0;
				continue;
			}
			if (have) {
				int mx = (cx + nx) / 2, my = (cy + ny) / 2;

				quad(x, y, cx, cy, mx, my);
				x = mx;
				y = my;
			}
			cx = nx;
			cy = ny;
			have = 1;
		}
		if (have)
			quad(x, y, cx, cy, x0, y0);
		else
			line(x, y, x0, y0);
		start = end + 1;
	}
#undef X
#undef Y
	free(t);
}

/*
 * Draw c: a pixel is black when the letter covers half of it, or less of it
 * when most of a letter with thin lines, such as an arrow, would be lost.
 */
static struct drawn *draw(struct pixfont *p, int c)
{
	int size = p->ppem, fam = real_family(p->family, c), g, x, y, up, wide;
	int x0, x1, y0, y1, least = 65536, black;
	unsigned ink = 0;		/* all it covers, in 256ths of a pixel */
	struct drawn *d;
	uchar *o;

	g = ttf_glyph(fam, p->style, c);
	up = size + size / 4 + 1;
	aw = 2 * size + 8;
	ah = up + size / 2 + 2;
	acc = xalloc((size_t)aw * ah * sizeof(*acc));
	g_size = size;
	g_x = (size / 2 + 2) << 8;
	g_y = up << 8;
	outline(g, 0, 0, 0);
	for (y = 0; y < ah; y++) {
		int *a = acc + (size_t)y * aw, sum = 0;

		for (x = 0; x < aw; x++) {
			sum += a[x];
			a[x] = abs(sum);
			ink += a[x] >> 8;
		}
	}
	do {
		least -= least == 65536 ? 32768 : 6000;
		for (black = x = 0; x < aw * ah; x++)
			black += acc[x] >= least;
	} while (black * 320u < ink && least > 12000);
	x0 = aw;
	y0 = ah;
	x1 = y1 = 0;
	for (y = 0; y < ah; y++) {
		int *a = acc + (size_t)y * aw;

		for (x = 0; x < aw; x++) {
			a[x] = a[x] >= least;
			if (!a[x])
				continue;
			if (x < x0) x0 = x;
			if (x >= x1) x1 = x + 1;
			if (y < y0) y0 = y;
			y1 = y + 1;
		}
	}
	if (x0 >= x1)
		x0 = x1 = y0 = y1 = 0;
	wide = (x1 - x0 + 7) / 8;
	d = xalloc(sizeof(*d) + (size_t)wide * (y1 - y0) + 1);
	kept += sizeof(*d) + wide * (y1 - y0);
	o = (uchar *)(d + 1);
	d->c = c;
	d->g.bits = o;
	d->g.left = x0 - (size / 2 + 2);
	d->g.top = up - y0;
	d->g.w = x1 - x0;
	d->g.h = y1 - y0;
	d->g.adv = (advance(g) * size + f->upem / 2) / f->upem;
	for (y = y0; y < y1; y++, o += wide)
		for (x = x0; x < x1; x++)
			if (acc[(size_t)y * aw + x])
				o[(x - x0) >> 3] |= 0x80 >> ((x - x0) & 7);
	free(acc);
	acc = NULL;
	return d;
}

void pix_glyph(struct pixfont *p, int c, struct glyph *g)
{
	struct drawn *d;
	int s = slot_of(c);

	if (p->table && (s >= 0 || (c = other(c), s = slot_of(c)) >= 0)) {
		const uchar *e = p->table + 7 * s;

		g->bits = p->table + 224 * 7 + l2(e);
		g->adv = e[2];
		g->left = (signed char)e[3];
		g->top = (signed char)e[4];
		g->w = e[5];
		g->h = e[6];
		return;
	}
	for (d = p->drawn[c & 31]; d; d = d->next)
		if (d->c == c) {
			*g = d->g;
			return;
		}
	d = draw(p, c);
	d->next = p->drawn[c & 31];
	p->drawn[c & 31] = d;
	*g = d->g;
}
