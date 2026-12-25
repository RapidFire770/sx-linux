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
#include "fit.h"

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
	int xhigh, capital, round;	/* how high x and H are, and how far an o
					 * reaches past the line; -1: not looked up */
	int stroke[2];			/* an o's: its sides, its top */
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
	f->xhigh = -1;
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
	struct glyph g[];		/* smooth ones: at each quarter of a pixel */
};
struct pixfont {
	struct pixfont *next;
	int family, style, ppem;	/* ppem: 16ths of a pixel if smooth */
	int smooth;			/* so many places in a pixel, 1 or 4; or 0 */
	int fitted;			/* its strokes are on whole pixels (fit.c) */
	int mx;				/* 1/256 pixels to a unit, times 65536, from
					 * side to side; only for fitted ones */
	short from[2], to[2];		/* heights that come to a whole pixel, in
					 * the font's units and in 1/256 pixel */
	const uchar *table;		/* the ready-made ones, or NULL */
	struct drawn *drawn[32];
};
static struct pixfont *pixfonts;
int smooth_text = 1;

/* up to this size (pixels) the strokes of smooth letters are put on whole
 * pixels; in bigger ones grey edges don't matter */
#define FITTED	26
#define NARROW	5			/* ways to make them narrower */

/* so much of a pixel (65536) has to be covered for each step to black */
#define CUT1	10800
#define CUT2	30000
#define CUT3	50000
static long kept;			/* bytes in drawn letters */

static int l2(const uchar *p) { return p[0] | p[1] << 8; }

/* the font, new or not: a new one has no table yet */
static struct pixfont *pix_find(int family, int style, int ppem, int smooth, int *new)
{
	struct pixfont *p, **pp;

	*new = 0;
	for (pp = &pixfonts; (p = *pp); pp = &p->next)
		if (p->ppem == ppem && p->family == family && p->style == style &&
		    p->smooth == smooth) {
			*pp = p->next;
			p->next = pixfonts;
			return pixfonts = p;
		}
	*new = 1;
	p = xalloc(sizeof(*p));
	p->family = family;
	p->style = style;
	p->ppem = ppem;
	p->smooth = smooth;
	p->next = pixfonts;
	return pixfonts = p;
}

struct pixfont *pix_get(int family, int style, int ppem)
{
	struct pixfont *p;
	const uchar *d;
	size_t n;
	int i, new;

	style = family_style(family, style);
	if (ppem < 2)
		ppem = 2;
	if (ppem > 400)
		ppem = 400;
	p = pix_find(family, style, ppem, 0, &new);
	if (new && family < NFAMILY) {
		d = part(family, style, 1, &n);
		for (i = 0; d && i < l2(d + 4) && 16u + 8 * i <= n; i++) {
			const uchar *e = d + 8 + 8 * i;
			u32 at = l2(e + 4) | (u32)l2(e + 6) << 16;

			if (e[0] == ppem && at + 224 * 7 <= n)
				p->table = d + at;
		}
	}
	return p;
}

/* how often each is there in a piece of English text */
static const char often[] = " etaoinshrdlucmfwygpb";
static const uchar times[] = { 44, 25, 18, 16, 15, 14, 14, 13, 12, 12, 9, 8, 6, 6, 5, 4,
	5, 4, 4, 4, 3 };

/*
 * The ready pictures' letters are whole pixels wide, and at some sizes most
 * of them are wider than on paper: then the words run into each other. This
 * is the size to take instead, a pixel smaller, where the letters of ordinary
 * text find room. em16 is the size on paper in 16ths of a pixel.
 */
int pix_fit(int family, int style, int em16)
{
	int size = (em16 + 8) >> 4, i, pix = 0, paper = 0;
	struct pixfont *p = pix_get(family, style, size);
	struct glyph g;

	if (size < 7)
		return size;
	for (i = 0; often[i]; i++) {
		pix_glyph(p, often[i], &g);
		/* a space should be seen as one */
		pix += (i || g.adv > (size + 1) / 3 ? g.adv : (size + 1) / 3) * times[i];
	}
	use(family, p->style);
	for (i = 0; often[i]; i++)
		paper += advance(glyph_of(often[i])) * times[i];
	if ((long long)pix * 16 * f->upem > (long long)paper * em16)
		size--;
	return size;
}

int pix_whole(const struct pixfont *p)
{
	return !p->smooth || p->fitted;
}

/* the pictures drawn here */
static void pix_drop(struct pixfont *p)
{
	struct drawn *d;
	int i;

	for (i = 0; i < 32; i++)
		while ((d = p->drawn[i])) {
			p->drawn[i] = d->next;
			free(d);
		}
}

void pix_trim(void)
{
	struct pixfont *p;

	if (kept < 400000)
		return;
	while ((p = pixfonts)) {
		pixfonts = p->next;
		pix_drop(p);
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
	int dir = 1, y, xt, small;

	if (y0 == y1)
		return;
	small = abs(y1 - y0) < 1 << 15 && abs(x1 - x0) < 1 << 16;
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
			x0 + (small ? (yb - y0) * (x1 - x0) / (y1 - y0) :
			      (int)((long long)(yb - y0) * (x1 - x0) / (y1 - y0)));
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
			int part = r >= xb ? d - had : d * (r - l) / w;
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

		nx = (u * u * x0 + 2 * u * i * x1 + i * i * x2) / (n * n);
		ny = (u * u * y0 + 2 * u * i * y1 + i * i * y2) / (n * n);
		line(x, y, nx, ny);
		x = nx;
		y = ny;
	}
}

static int g_x, g_y;			/* where the pen is */
static int g_mx, g_my;			/* 1/256 pixels to a unit, times 65536 */
static const struct pixfont *g_snap;	/* a smooth font: see height() */
static const struct fit *g_fit;		/* or a fitted letter's: across and up */
static int g_look;			/* only have fit.c look at the outline */
static int g_first;			/* the first of its heights that counts */

/* v wide pixels are 256 v, for letters of em (1/256 pixels) */
static int units_to(int em)
{
	return (int)(((long long)em << 16) / f->upem);
}

static int sc(int v, int m)
{
	return (int)(((long long)v * m + 32768) >> 16);
}

/*
 * How high a point is. The line that letters stand on, the top of an x and
 * that of a capital come to whole pixels, and what is round doesn't reach past
 * them, or every letter had a grey shadow above and below.
 */
static int height(int v)
{
	const struct pixfont *p = g_snap;
	int i, a = 0, at = 0;

	if (g_fit)
		return fit_at(&g_fit[1], v);
	if (!p)
		return sc(v, g_my);
	if (v <= 0)
		return v >= -f->round ? 0 : sc(v, g_my);
	for (i = g_first; i < 2; i++) {
		int b = p->from[i];

		if (b <= a)
			continue;
		if (v < b)
			return at + (v - a) * (p->to[i] - at) / (b - a);
		if (v <= b + f->round)
			return p->to[i];
		a = b + f->round;
		at = p->to[i];
	}
	return at + sc(v - a, g_my);
}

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
	if (g_look) {
		for (i = 0; i < n; i++) {
			t[i].x += dx;
			t[i].y += dy;
		}
		for (i = 0; i < nc; start = g16(p + 2 * i++) + 1)
			if (g16(p + 2 * i) < n)
				fit_add(t + start, g16(p + 2 * i) + 1 - start);
		free(t);
		return;
	}
#define X(k)	(g_x + (g_fit ? fit_at(&g_fit[0], t[k].x + dx) : sc(t[k].x + dx, g_mx)))
#define Y(k)	(g_y - height(t[k].y + dy))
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
	g_mx = g_my = units_to(size << 8);
	g_snap = NULL;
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
	d = xalloc(sizeof(*d) + sizeof(d->g[0]) + (size_t)wide * (y1 - y0) + 1);
	kept += sizeof(*d) + sizeof(d->g[0]) + wide * (y1 - y0);
	o = (uchar *)(d->g + 1);
	d->c = c;
	d->g[0].bits = o;
	d->g[0].left = x0 - (size / 2 + 2);
	d->g[0].top = up - y0;
	d->g[0].w = x1 - x0;
	d->g[0].h = y1 - y0;
	d->g[0].adv = (advance(g) * size + f->upem / 2) / f->upem;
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

	if (p->smooth) {
		pix_glyph_at(p, c, 0, g);
		return;
	}
	if (p->table && (s >= 0 || (c = other(c), s = slot_of(c)) >= 0)) {
		const uchar *e = p->table + 7 * s;

		g->bits = p->table + 224 * 7 + l2(e);
		g->more = NULL;
		g->adv = e[2];
		g->left = (signed char)e[3];
		g->top = (signed char)e[4];
		g->w = e[5];
		g->h = e[6];
		return;
	}
	for (d = p->drawn[c & 31]; d; d = d->next)
		if (d->c == c) {
			*g = d->g[0];
			return;
		}
	d = draw(p, c);
	d->next = p->drawn[c & 31];
	p->drawn[c & 31] = d;
	*g = d->g[0];
}

/* ---------- smooth ones ---------- */

/* the box around a letter: left, down, right, up */
static int box_of(int g, int *b)
{
	u32 at, end;
	int i;

	if (!f->d || g < 0 || g >= f->nglyphs)
		return 0;
	at = f->longloca ? g32(f->loca + 4 * g) : (u32)g16(f->loca + 2 * g) * 2;
	end = f->longloca ? g32(f->loca + 4 * g + 4) : (u32)g16(f->loca + 2 * g + 2) * 2;
	if (end <= at || at >= f->glyf_len)
		return 0;
	for (i = 0; i < 4; i++)
		b[i] = gs16(f->glyf + at + 2 + 2 * i);
	return b[0] <= b[2] && b[1] <= b[3];
}

static void look_at(int g, int top)
{
	fit_start(f->upem, top);
	g_look = 1;
	outline(g, 0, 0, 0);
	g_look = 0;
}

static void look_at_letter(int c, int g)
{
	look_at(g, c < 0xC0 ? 2 * f->upem : (c < 0xE0 ? f->capital : f->xhigh) + f->round);
}

/*
 * Where the upright strokes go of letter c, glyph g of the font in use, which
 * was just looked at. mx: how wide a unit is. Returns how wide the letter is,
 * in whole pixels.
 */
static int fit_across(const struct pixfont *p, int c, int g, struct fit *fit, int mx)
{
	int wide = advance(g), adv = (sc(wide, mx) + 128) >> 8, b[4], i, over, last;

	fit->n = 0;
	fit->mul = mx;
	if ((p->style & 2) || !box_of(g, b))	/* italic ones have none */
		return adv;
	fit_knots(fit, 0, mx, NULL, 0, f->stroke[0], p->style & 1);
	if (!fit->n)
		return adv;
	if ((c >= '0' && c <= '9') || (family_kind(p->family) & FK_MONO)) {
		/* digits stand below each other: this one has only so much room */
		for (i = 95; i > 80 && sc(wide - b[2], mx) > 60 &&
		     fit_at(fit, b[2]) > adv * 256 - 160; i -= 5)
			fit_knots(fit, 0, (int)((long long)mx * i / 100), NULL, 0,
				  f->stroke[0], p->style & 1);
		return adv;
	}
	last = fit->k[fit->n - 1].from;
	over = fit_at(fit, last) - sc(last, mx);
	i = (sc(wide, mx) + over + 128) >> 8;
	/* not without a gap to the next letter, if there is one */
	if (sc(wide - b[2], mx) > 100 && i * 256 < fit_at(fit, b[2]) + 160)
		i++;
	return i > 0 ? i : adv;
}

/* and where the level ones go */
static void fit_up(const struct pixfont *p, int c, struct fit *fit)
{
	struct zone z[3];
	int i, nz = 0;

	z[nz++] = (struct zone){ 0, -f->round, 0 };
	for (i = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); i < 2; i++)
		if (p->from[i])
			z[nz++] = (struct zone){ p->from[i], f->round, p->to[i] };
	fit_knots(fit, 1, units_to(p->ppem << 4), z, nz, f->stroke[1], 0);
}

/* the last dot of a row of the picture, or the first one, times 4, and how dark
 * it is: 1 to 3; -1: none */
static int edge_dot(const struct glyph *g, int row, int last)
{
	int wide = (g->w + 7) >> 3, i, k;
	const uchar *b = g->bits + row * wide, *m = g->more ? g->more + row * wide : b;

	for (i = last ? wide - 1 : 0; i >= 0 && i < wide; i += last ? -1 : 1) {
		int v = b[i] | m[i];

		if (!v)
			continue;
		if (last)
			for (k = 7; !(v & 0x80 >> k); k--)
				;
		else
			for (k = 0; !(v & 0x80 >> k); k++)
				;
		return (i * 8 + k) * 4 + (b[i] >> (7 - k) & 1) * 2 + (m[i] >> (7 - k) & 1);
	}
	return -1;
}

static int is_letter(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		(c >= 0xC0 && c < 0x250 && c != 0xD7 && c != 0xF7) || (c >= 0x370 && c < 0x590) ||
		(c >= 0x1E00 && c < 0x2000);
}

/* the white dots between a and b behind it where they come nearest, 0 to
 * GAP_WIDE */
static int nearest(struct pixfont *p, int a, int b)
{
	struct glyph l, r;
	int y, y1, gap = GAP_WIDE;

	pix_glyph(p, a, &l);
	pix_glyph(p, b, &r);
	y = l.top < r.top ? l.top : r.top;
	y1 = l.top - l.h > r.top - r.h ? l.top - l.h : r.top - r.h;
	for (; y > y1; y--) {
		int m = edge_dot(&l, l.top - y, 1), n = edge_dot(&r, r.top - y, 0), d;

		if (m < 0 || n < 0)
			continue;
		d = l.adv + r.left + (n >> 2) - l.left - (m >> 2) - 1;
		/* two light greys beside each other still look open */
		if (!d && (m & 3) + (n & 3) < 3)
			d = 1;
		if (d < gap)
			gap = d;
	}
	return gap < 0 ? 0 : gap;
}

/* what the dots between letters that would touch come to in ordinary text, in
 * the measure of times[] and in 1/256 pixel */
static int touching(struct pixfont *p)
{
	/* the pairs there are most of, and how many of 1000 are that one */
	static const char pair[] = "thheinerannderenonatouedhatoorithiisngesstartealntitvelerttt";
	static const uchar many[] = { 39, 31, 24, 21, 20, 19, 19, 18, 17, 16, 15, 15, 14, 13, 13,
		12, 12, 11, 11, 11, 11, 11, 11, 11, 11, 11, 9, 9, 4, 4 };
	int i, n = 0, all = 0, fam = p->family;

	if ((families[fam].kind & FK_MONO) || fam == F_CHOR)
		return 0;
	p->fitted = 1;
	for (i = 0; pair[2 * i]; i++) {
		all += many[i];
		if (!nearest(p, pair[2 * i], pair[2 * i + 1]))
			n += many[i];
	}
	use(fam, p->style);
	return n * 154 / all * 256;
}

/*
 * Fitted letters are whole pixels wide, and at some sizes most of them are
 * wider than on paper: then the words run into each other. So they are made a
 * little narrower, as much as it takes for the letters of ordinary text to
 * find room.
 */
static void fit_width(struct pixfont *p, int em16)
{
	int mul = units_to(em16 << 4), i, k, paper, wide[NARROW], best = -1, least = 0;
	struct fit fit;

	/* a space should be seen as one */
	paper = sc(advance(glyph_of(' ')), mul);
	for (k = 0; k < NARROW; k++)
		wide[k] = ((paper + 255) >> 8) * times[0];
	paper *= times[0];
	for (i = 1; often[i]; i++) {
		int g = glyph_of(often[i]);

		paper += sc(advance(g), mul) * times[i];
		look_at_letter(often[i], g);
		for (k = 0; k < NARROW; k++)
			wide[k] += times[i] * fit_across(p, often[i], g, &fit,
							 (int)((long long)mul * (100 - 3 * k) / 100));
	}
	/* The dots that keep letters apart (pix_gap) take room too. They need the
	 * pictures: those of the size that is taken are needed anyway. */
	for (k = 0; k < NARROW; k++) {
		if (k < NARROW - 1 && wide[k] * 256 > paper)
			continue;
		p->mx = (int)((long long)mul * (100 - 3 * k) / 100);
		pix_drop(p);
		i = wide[k] * 256 + touching(p);
		if (best < 0 || i < least) {
			best = k;
			least = i;
		}
		if (i <= paper)
			break;
	}
	if (k > best) {
		p->mx = (int)((long long)mul * (100 - 3 * best) / 100);
		pix_drop(p);
	}
}

struct pixfont *pix_smooth(int family, int style, int em16)
{
	struct pixfont *p;
	int new, i, b[4], fitted;

	style = family_style(family, style);
	if (em16 < 2 * 16)
		em16 = 2 * 16;
	if (em16 > 400 * 16)
		em16 = 400 * 16;
	/* big ones needn't stand so exactly */
	fitted = em16 <= FITTED * 16;
	p = pix_find(family, style, em16, fitted || em16 > 40 * 16 ? 1 : 4, &new);
	if (!new || em16 > 60 * 16)
		return p;
	use(family, style);
	if (f->xhigh < 0) {
		f->xhigh = box_of(glyph_of('x'), b) ? b[3] : 0;
		f->capital = box_of(glyph_of('H'), b) ? b[3] : 0;
		f->round = box_of(glyph_of('o'), b) ? b[3] - f->xhigh : 0;
		if (f->round < -b[1])
			f->round = -b[1];
		if (f->round < 0 || f->round > f->upem / 30)
			f->round = f->upem / 60;
		look_at(glyph_of('o'), f->upem);
		f->stroke[0] = fit_stroke(0);
		f->stroke[1] = fit_stroke(1);
	}
	p->from[0] = f->xhigh;
	p->from[1] = f->capital;
	for (i = 0; i < 2; i++) {
		p->to[i] = (sc(p->from[i], units_to(em16 << 4)) + 128) & ~255;
		if (p->to[i] < 256)
			p->from[i] = 0;
	}
	p->fitted = fitted;
	if (fitted)
		fit_width(p, em16);
	return p;
}

/*
 * A letter in four steps from nothing to black, at each quarter of a pixel:
 * two bits for each pixel, the high ones in bits and the low ones in more. It
 * is drawn once, four times as wide, and each picture adds up other fours.
 */
static struct drawn *draw_smooth(struct pixfont *p, int c)
{
	int n = p->smooth, fam = real_family(p->family, c), g = ttf_glyph(fam, p->style, c);
	int b[4], x, y, k, left = 0, w = 0, h = 0, up = 0, wide = 0, size = 0, i, y0 = -1, y1 = 0;
	int cut1 = CUT1 * n, cut2 = CUT2 * n, cut3 = CUT3 * n;
	struct drawn *d;
	struct fit fit[2];
	int fitted = p->fitted && fam == p->family;
	uchar *o;

	g_my = units_to(p->ppem << 4);
	g_mx = g_my * n;
	k = (sc(advance(g), g_my) + 128) >> 8;
	if (fitted) {
		look_at_letter(c, g);
		k = fit_across(p, c, g, &fit[0], p->mx);
		fit_up(p, c, &fit[1]);
	}
	if (box_of(g, b)) {
		if (fitted)
			for (i = 0; i < 4; i++)
				b[i] = fit_at(&fit[i & 1], b[i]);
		else
			for (i = 0; i < 4; i++)
				b[i] = sc(b[i], g_my);
		left = (b[0] >> 8) - 1;
		w = (b[2] >> 8) + 2 - left + 1;
		up = (b[3] >> 8) + 2;
		h = up - (b[1] >> 8) + 1;
		if (w > 1200)
			w = 1200;
		if (h > 1200)
			h = 1200;
		wide = (w + 7) >> 3;
		size = 2 * wide * h;
	}
	i = sizeof(*d) + n * (sizeof(d->g[0]) + size);
	d = xalloc(i + 1);
	kept += i;
	d->c = c;
	for (i = 0; i < n; i++)
		d->g[i].adv = k;
	if (!size)
		return d;
	aw = (w + 1) * n + 2;
	ah = h;
	acc = xalloc((size_t)aw * ah * sizeof(*acc));
	g_x = -left * n * 256;
	g_y = up * 256;
	g_snap = fam == p->family ? p : NULL;
	g_first = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
	g_fit = fitted ? fit : NULL;
	outline(g, 0, 0, 0);
	g_fit = NULL;
	o = (uchar *)(d->g + n);
	for (k = 0; k < n; k++, o += 2 * wide * h) {
		d->g[k].bits = o;
		d->g[k].more = o + wide * h;
		d->g[k].left = left;
		d->g[k].top = up;
		d->g[k].w = w;
		d->g[k].h = h;
	}
	for (y = 0; y < h; y++) {
		int *a = acc + (size_t)y * aw, sum = 0, all = 0;

		/* a[x]: all that is covered left of x */
		for (x = 0; x < aw; x++) {
			int v = sum += a[x];

			a[x] = all;
			all += v < 0 ? -v : v;
		}
		if (!all)
			continue;
		if (y0 < 0)
			y0 = y;
		y1 = y + 1;
		for (k = 0; k < n; k++) {
			uchar *hi = (uchar *)d->g[k].bits + y * wide;
			uchar *lo = (uchar *)d->g[k].more + y * wide;
			const int *q = a + n - k, *e = a + aw;
			int was = 0, m = 0x80;

			for (x = 0; x < w && q < e; x++, q += n) {
				int v = *q - was;

				was = *q;
				if (v >= cut1) {
					if (v < cut2)
						*lo |= m;
					else
						*hi |= m;
					if (v >= cut3)
						*lo |= m;
				}
				if (!(m >>= 1)) {
					m = 0x80;
					hi++;
					lo++;
				}
			}
		}
	}
	/* without the empty rows */
	for (k = 0; k < n; k++) {
		struct glyph *q = &d->g[k];

		q->h = y1 > y0 && y0 >= 0 ? y1 - y0 : 0;
		q->bits += y0 > 0 ? y0 * wide : 0;
		q->more += y0 > 0 ? y0 * wide : 0;
		q->top -= y0 > 0 ? y0 : 0;
	}
	free(acc);
	acc = NULL;
	return d;
}

void pix_glyph_at(struct pixfont *p, int c, int quarter, struct glyph *g)
{
	struct drawn *d;

	if (!p->smooth) {
		pix_glyph(p, c, g);
		return;
	}
	for (d = p->drawn[c & 31]; d && d->c != c; d = d->next)
		;
	if (!d) {
		d = draw_smooth(p, c);
		d->next = p->drawn[c & 31];
		p->drawn[c & 31] = d;
	}
	*g = d->g[p->smooth == 1 ? 0 : quarter];
}

/*
 * How many white dots are between letter a and letter b behind it: 0 when they
 * touch, GAP_WIDE at most. On paper no two letters
 * touch, but where they come near each other, as in tt, ff and rm, nothing is
 * left of that on whole pixels. Not for what has to keep its width: digits
 * and typewriter fonts; nor for signs that are meant to touch, and the script
 * font, whose letters do.
 */
int pix_gap(struct pixfont *p, int a, int b)
{
	static struct { u32 font, ab; } had[2048];
	/* the lowest two bits are for the gap */
	u32 font = (u32)(p->ppem << 8 | p->family << 3 | p->style << 1 | !!p->smooth) << 2;
	u32 ab = (u32)a << 16 | (u32)b, k;
	int gap = GAP_WIDE;

	if (a == ' ' || b == ' ' || a > 0xFFFF || b > 0xFFFF)
		return GAP_WIDE;
	k = (ab ^ font * 0x9E35u) * 0x9E3779B1u >> 21;
	if (had[k].ab == ab && (had[k].font & ~3u) == font)
		return had[k].font & 3;
	/* the older one of two that want the same place */
	if (had[k ^ 1].ab == ab && (had[k ^ 1].font & ~3u) == font)
		return had[k ^ 1].font & 3;
	if ((is_letter(a) || is_letter(b)) && !(families[p->family].kind & FK_MONO) &&
	    p->family != F_CHOR)
		gap = nearest(p, a, b);
	had[k ^ 1] = had[k];
	had[k].ab = ab;
	had[k].font = font | gap;
	return gap;
}

/* A space so wide that it is seen as one: some fonts' are 2 or 3 dots, and one
 * is between the letters already. */
int pix_space(struct pixfont *p)
{
	int size = p->smooth ? (p->ppem + 8) >> 4 : p->ppem;
	int least = size < 11 ? 3 : size < 17 ? 4 : (size + 3) >> 2;
	struct glyph g;

	pix_glyph(p, ' ', &g);
	return g.adv > least ? g.adv : least;
}
