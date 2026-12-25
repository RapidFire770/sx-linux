/*
 * pdfw.c - writing a PDF file: letters in our own fonts, which go into the
 * file, boxes, lines, pictures and links.
 *
 * The pages are written as they come, packed. What they need, the fonts and
 * the pictures, gets a number when it is first used and is written at the
 * end, when it is known which letters of a font there are. A JPEG goes in as
 * it is, so it costs neither time nor memory.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "office.h"

#define MAXGLYPHS 1024

struct pfont {
	int num, family, style;
	u16 *uni;			/* the letter a glyph stands for, 0 unused */
};
struct ppict {
	int num, w, h;			/* the biggest it is shown, PT */
	struct pict *p;
};
struct plink {
	int x, y, w, h;
	char *url;
};

static FILE *out;
static char *path;
static long at;				/* bytes written */
static int bad;
static long *place;			/* where each object starts */
static int nobj, objcap;
static struct pfont *pfonts;
static int npfonts, pfcap;
static struct ppict *ppicts;
static int nppicts, ppcap;
static struct plink *plinks;		/* of this page */
static int nplinks, plcap;
static int *kids, nkids, kidcap;
static struct buf con;			/* what the page's commands are, so far */
static int page_w, page_h;		/* 0: no page is open */
static int media_w, media_h;		/* the same, but not scaled */
static int ink, pen, font_now, size_now;
static char *title;

static void put(const void *p, size_t n)
{
	if (fwrite(p, 1, n, out) != n)
		bad = 1;
	at += n;
}

static void put_z(const uchar *p, size_t n)
{
	put(p, n);
}

__attribute__((format(printf, 1, 2)))
static void f(const char *fmt, ...)
{
	char s[600];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(s, sizeof(s), fmt, ap);
	va_end(ap);
	put(s, n < (int)sizeof(s) ? n : (int)sizeof(s) - 1);
}

static int obj_num(void)
{
	GROW(place, nobj, objcap);
	place[nobj++] = 0;
	return nobj;			/* they count from 1 */
}

static void obj_start(int num)
{
	place[num - 1] = at;
	f("%d 0 obj\n", num);
}

/* a packed stream: dict is what else its dictionary has */
static void stream(int num, const char *dict, const void *p, size_t n)
{
	int len = obj_num();
	long from;

	obj_start(num);
	f("<<%s/Filter/FlateDecode/Length %d 0 R>>stream\n", dict, len);
	from = at;
	if (z_start(put_z)) {
		z_hint(1, 0);
		z_put(p, n);
		z_end();
	} else {
		bad = 1;
	}
	from = at - from;
	f("\nendstream\nendobj\n");
	obj_start(len);
	f("%ld\nendobj\n", from);
}

/* ---------- a page's commands ---------- */

static void c(const char *s)
{
	buf_add(&con, s, -1);
}

/* a length in points */
static void num(int v)
{
	char s[24], *p = s + sizeof(s);
	unsigned u;
	int neg = v < 0;

	/* thousandths of a point, without the ending zeros */
	u = (unsigned)(((long long)(neg ? -v : v) * 1000 + PT / 2) / PT);
	*--p = 0;
	*--p = ' ';
	if (u % 1000) {
		int d = u % 1000, k, on = 0;

		for (k = 0; k < 3; k++, d /= 10)
			if (d % 10 || on) {
				*--p = '0' + d % 10;
				on = 1;
			}
		*--p = '.';
	}
	u /= 1000;
	do
		*--p = '0' + u % 10;
	while (u /= 10);
	if (neg)
		*--p = '-';
	c(p);
}

static uchar clears[101];		/* which ones pages use */
static int clear_now;

void pdf_clear(int k)
{
	char s[20];

	if (k == clear_now)
		return;
	clear_now = k;
	clears[k] = 1;
	snprintf(s, sizeof(s), "/G%d gs\n", k);
	c(s);
}

static void colour(int rgb, int line)
{
	int *is = line ? &pen : &ink, k;
	char s[8];

	if (*is == rgb)
		return;
	*is = rgb;
	for (k = 16; k >= 0; k -= 8) {
		int v = (rgb >> k & 255) * 100 / 255;

		snprintf(s, sizeof(s), v == 100 ? "1 " : ".%02d ", v);
		c(s);
	}
	c(line ? "RG\n" : "rg\n");
}

int pdf_start(const char *name, const char *what)
{
	const char *t = safe_open(name);

	out = t ? fopen(t, "wb") : NULL;
	if (!out)
		return 0;
	path = xstrdup(name);
	title = xstrdup(what ? what : "");
	at = 0;
	memset(clears, 0, sizeof(clears));
	bad = nobj = npfonts = nppicts = nplinks = nkids = page_w = 0;
	f("%%PDF-1.5\n%%\xe2\xe3\xcf\xd3\n");
	obj_num();			/* 1: the catalog */
	obj_num();			/* 2: the pages */
	return 1;
}

static void page_end(void)
{
	int page, data, k;

	if (!page_w)
		return;
	data = obj_num();
	page = obj_num();
	stream(data, "", con.s ? con.s : "", con.n);
	con.n = 0;
	obj_start(page);
	f("<</Type/Page/Parent 2 0 R/MediaBox[0 0 %d.%02d %d.%02d]/Contents %d 0 R"
	  "/Resources 3 0 R", media_w / PT, media_w % PT * 100 / PT,
	  media_h / PT, media_h % PT * 100 / PT, data);
	if (nplinks) {
		f("/Annots[");
		for (k = 0; k < nplinks; k++) {
			struct plink *l = &plinks[k];
			const char *s;

			f("\n<</Type/Annot/Subtype/Link/Border[0 0 0]/Rect[%d %d %d %d]"
			  "/A<</S/URI/URI(", l->x / PT, (page_h - l->y - l->h) / PT,
			  (l->x + l->w) / PT, (page_h - l->y) / PT);
			for (s = l->url; *s; s++) {
				if (*s == '(' || *s == ')' || *s == '\\')
					put("\\", 1);
				if ((uchar)*s >= ' ')
					put(s, 1);
			}
			f(")>>>>");
			free(l->url);
		}
		f("]");
		nplinks = 0;
	}
	f(">>\nendobj\n");
	GROW(kids, nkids, kidcap);
	kids[nkids++] = page;
	page_w = 0;
}

void pdf_page(int w, int h)
{
	page_end();
	if (!nkids)
		obj_num();		/* 3: the fonts and pictures */
	page_w = media_w = w;
	page_h = media_h = h;
	ink = pen = clear_now = 0;
	font_now = size_now = -1;
}

void pdf_scale(int k)
{
	char s[40];

	snprintf(s, sizeof(s), "%d.%03d 0 0 %d.%03d 0 0 cm\n", k / 1000, k % 1000, k / 1000, k % 1000);
	c(s);
	page_w = (int)((long long)media_w * 1000 / k);
	page_h = (int)((long long)media_h * 1000 / k);
}

static struct pfont *pfont(int family, int style, int *id)
{
	int i;

	if (family == F_SIGNS)
		style = 0;
	for (i = 0; i < npfonts; i++)
		if (pfonts[i].family == family && pfonts[i].style == style)
			break;
	*id = i;
	if (i == npfonts) {
		GROW(pfonts, npfonts, pfcap);
		npfonts++;
		pfonts[i].family = family;
		pfonts[i].style = style;
		pfonts[i].num = obj_num();
		pfonts[i].uni = xalloc(MAXGLYPHS * sizeof(u16));
	}
	return &pfonts[i];
}

void pdf_text(int family, int style, int size, int rgb, const u16 *s,
	      const int *x, int n, int y)
{
	static const char hex[] = "0123456789ABCDEF";
	char t[40];
	int i = 0;

	if (size <= 0)
		return;
	while (i < n) {
		int id, from = i, pos = 0, open = 0, next;
		int ch = (next = i, u16_get(s, n, &next));
		int fam = real_family(family, ch);
		struct pfont *p = pfont(fam, style, &id);

		colour(rgb, 0);
		c("BT ");
		if (id != font_now || size != size_now) {
			snprintf(t, sizeof(t), "/F%d %d%s Tf ", id, size / 2,
				 size & 1 ? ".5" : "");
			c(t);
			font_now = id;
			size_now = size;
		}
		num(x[i]);
		num(page_h - y);
		c("Td[");
		for (;;) {		/* all that are in the same font */
			int g = ttf_glyph(fam, p->style, ch);
			int want = (int)((long long)(x[i] - x[from]) * 25 / (16 * size));

			if (g < 0 || g >= MAXGLYPHS)
				g = 0;
			if (abs(pos - want) > 1) {
				if (open)
					c(">");
				open = 0;
				snprintf(t, sizeof(t), "%d", pos - want);
				c(t);
				pos = want;
			}
			if (!open)
				c("<");
			open = 1;
			t[0] = hex[g >> 12 & 15];
			t[1] = hex[g >> 8 & 15];
			t[2] = hex[g >> 4 & 15];
			t[3] = hex[g & 15];
			t[4] = 0;
			c(t);
			if (!p->uni[g] || p->uni[g] == 0xA0)
				p->uni[g] = ch < 0x10000 ? ch : 0xFFFD;
			pos += ttf_advance(fam, p->style, g);
			i = next;
			if (i >= n)
				break;
			ch = u16_get(s, n, &next);
			if (real_family(family, ch) != fam)
				break;
		}
		c(open ? ">]TJ ET\n" : "]TJ ET\n");
	}
}

void pdf_box(int x, int y, int w, int h, int rgb)
{
	colour(rgb, 0);
	num(x);
	num(page_h - y - h);
	num(w);
	num(h);
	c("re f\n");
}

void pdf_line(int x0, int y0, int x1, int y1, int wide, int rgb)
{
	colour(rgb, 1);
	num(wide);
	c("w ");
	num(x0);
	num(page_h - y0);
	c("m ");
	num(x1);
	num(page_h - y1);
	c("l S\n");
}

void pdf_shape(const int *x, const int *y, int n, int rgb)
{
	int i;

	colour(rgb, 0);
	for (i = 0; i < n; i++) {
		num(x[i]);
		num(page_h - y[i]);
		c(i ? "l " : "m ");
	}
	c("f\n");
}

void pdf_clip(int x, int y, int w, int h)
{
	c("q ");
	num(x);
	num(page_h - y - h);
	num(w);
	num(h);
	c("re W n\n");
}

static void outline(const int *x, const int *y, const int *from, int pieces)
{
	int i, k;

	for (k = 0; k < pieces; k++) {
		for (i = from[k]; i < from[k + 1]; i++) {
			num(x[i]);
			num(page_h - y[i]);
			c(i > from[k] ? "l " : "m ");
		}
		c("h ");
	}
}

void pdf_clip_shape(const int *x, const int *y, const int *from, int pieces)
{
	c("q ");
	outline(x, y, from, pieces);
	c("W* n\n");
}

void pdf_shapes(const int *x, const int *y, const int *from, int pieces, int rgb)
{
	colour(rgb, 0);
	outline(x, y, from, pieces);
	c("f*\n");
}

void pdf_stroke(const int *x, const int *y, int n, int closed, int wide, int dash, int rgb)
{
	int i;

	colour(rgb, 1);
	if (wide < PT / 4)
		wide = PT / 4;
	num(wide);
	c("w ");
	if (dash) {
		c("[");
		num(dash == 1 ? wide : 4 * wide);
		num(dash == 1 ? wide : 3 * wide);
		c("]0 d ");
	}
	for (i = 0; i < n; i++) {
		num(x[i]);
		num(page_h - y[i]);
		c(i ? "l " : "m ");
	}
	c(closed ? "s\n" : "S\n");
	if (dash)
		c("[]0 d\n");
}

void pdf_turn(int degrees, int cx, int cy, int fliph, int flipv)
{
	int co = sine((degrees + 90) * 16), si = sine(degrees * 16);
	int m0 = fliph ? -co : co, m1 = fliph ? si : -si;
	int m2 = flipv ? -si : si, m3 = flipv ? -co : co;

	cy = page_h - cy;
	c("q ");
	num((int)((long long)m0 * PT / 65536));
	num((int)((long long)m1 * PT / 65536));
	num((int)((long long)m2 * PT / 65536));
	num((int)((long long)m3 * PT / 65536));
	num(cx - (int)(((long long)cx * m0 + (long long)cy * m2) >> 16));
	num(cy - (int)(((long long)cx * m1 + (long long)cy * m3) >> 16));
	c("cm\n");
}

void pdf_unclip(void)
{
	c("Q\n");
	ink = pen = -2;				/* it has forgotten them */
	font_now = size_now = -1;
}

void pdf_pict(struct pict *p, int x, int y, int w, int h)
{
	char t[24];
	int i;

	if (p->w <= 0 || p->bad)
		return;
	for (i = 0; i < nppicts && ppicts[i].p != p; i++)
		;
	if (i == nppicts) {
		GROW(ppicts, nppicts, ppcap);
		nppicts++;
		ppicts[i].p = p;
		ppicts[i].num = obj_num();
		ppicts[i].w = ppicts[i].h = 0;
	}
	if (w > ppicts[i].w)
		ppicts[i].w = w;
	if (h > ppicts[i].h)
		ppicts[i].h = h;
	c("q ");
	num(w);
	c("0 0 ");
	num(h);
	num(x);
	num(page_h - y - h);
	snprintf(t, sizeof(t), "cm /P%d Do Q\n", i);
	c(t);
}

void pdf_link(int x, int y, int w, int h, const char *url)
{
	struct plink *l;

	GROW(plinks, nplinks, plcap);
	l = &plinks[nplinks++];
	l->x = x;
	l->y = y;
	l->w = w;
	l->h = h;
	l->url = xstrdup(url);
}

/* ---------- the end: fonts, pictures, the list of all there is ---------- */

static void put_font(struct pfont *p)
{
	static const char *const names[NFAMILY + 1] = {
		"Sans", "Serif", "Mono", "Carl", "Cala", "Signs"
	};
	static const char *const styles[4] = { "", "-Bold", "-Italic", "-BoldItalic" };
	int cid = obj_num(), desc = obj_num(), file = obj_num(), map = obj_num();
	int up, down, g, k;
	char name[40], t[80];
	const uchar *d;
	struct buf b = { 0 };
	size_t n;

	/* six letters and a plus: a part of a font, so nobody takes another
	 * one of this name for it */
	snprintf(name, sizeof(name), "SXOFFI+SX%s%s", names[p->family], styles[p->style]);
	obj_start(p->num);
	f("<</Type/Font/Subtype/Type0/BaseFont/%s/Encoding/Identity-H"
	  "/DescendantFonts[%d 0 R]/ToUnicode %d 0 R>>\nendobj\n", name, cid, map);
	obj_start(cid);
	f("<</Type/Font/Subtype/CIDFontType2/BaseFont/%s/CIDSystemInfo"
	  "<</Registry(Adobe)/Ordering(Identity)/Supplement 0>>"
	  "/FontDescriptor %d 0 R/CIDToGIDMap/Identity/DW 0/W[", name, desc);
	for (g = 0; g < MAXGLYPHS; g++) {
		if (!p->uni[g])
			continue;
		f("%d[", g);
		for (; g < MAXGLYPHS && p->uni[g]; g++)
			f("%d ", ttf_advance(p->family, p->style, g));
		f("]\n");
	}
	f("]>>\nendobj\n");
	ttf_box(p->family, p->style, &up, &down);
	obj_start(desc);
	f("<</Type/FontDescriptor/FontName/%s/Flags %d/FontBBox[-300 %d 1300 %d]"
	  "/ItalicAngle %d/Ascent %d/Descent %d/CapHeight 700/StemV %d"
	  "/FontFile2 %d 0 R>>\nendobj\n", name,
	  4 | (p->family == F_MONO) | (p->style & 2 ? 64 : 0) |
	  (p->family == F_SERIF || p->family == F_CALA ? 2 : 0), -down, up,
	  p->style & 2 ? -12 : 0, up, -down, p->style & 1 ? 140 : 80, file);
	d = ttf_file(p->family, p->style, &n);
	snprintf(t, sizeof(t), "/Length1 %lu", (unsigned long)(d ? n : 0));
	stream(file, t, d ? (const char *)d : "", d ? n : 0);
	/* which letters they are, for copying and finding */
	buf_add(&b, "/CIDInit/ProcSet findresource begin 12 dict begin begincmap\n"
		"/CIDSystemInfo<</Registry(Adobe)/Ordering(UCS)/Supplement 0>>def\n"
		"/CMapName/SX def/CMapType 2 def 1 begincodespacerange\n"
		"<0000><FFFF> endcodespacerange\n", -1);
	for (g = 0; g < MAXGLYPHS; ) {
		int g0 = g, many = 0;

		for (; g < MAXGLYPHS && many < 100; g++)
			many += p->uni[g] != 0;
		if (!many)
			break;
		snprintf(t, sizeof(t), "%d beginbfchar\n", many);
		buf_add(&b, t, -1);
		for (k = g0; k < g; k++)
			if (p->uni[k]) {
				snprintf(t, sizeof(t), "<%04X><%04X>\n", k, p->uni[k]);
				buf_add(&b, t, -1);
			}
		buf_add(&b, "endbfchar\n", -1);
	}
	buf_add(&b, "endcmap CMapName currentdict/CMap defineresource pop end end\n", -1);
	stream(map, "", b.s, b.n);
	buf_free(&b);
}

/* how many colours a JPEG has: 0 when it is not an ordinary one */
static int jpeg_colours(const uchar *d, size_t n, int *adobe)
{
	size_t i = 2;

	*adobe = 0;
	while (i + 10 < n && d[i] == 0xFF) {
		int m = d[i + 1], len = d[i + 2] << 8 | d[i + 3];

		if (m == 0xFF) {
			i++;
			continue;
		}
		if (m == 0xEE && len >= 14 && i + 9 < n && !memcmp(d + i + 4, "Adobe", 5))
			*adobe = 1;
		if (m >= 0xC0 && m <= 0xC2)
			return d[i + 4] == 8 ? d[i + 9] : 0;
		if (m == 0xDA || m == 0xD9)
			break;
		i += 2 + len;
	}
	return 0;
}

static void put_pict(struct ppict *q)
{
	struct pict *p = q->p;
	int adobe, nc = 0, w, h;
	uchar *d, *solid = NULL;
	long max;
	char t[240];

	if (!strcmp(p->type, "jpg"))
		nc = jpeg_colours(p->d, p->n, &adobe);
	if (nc == 1 || nc == 3 || nc == 4) {
		obj_start(q->num);
		f("<</Type/XObject/Subtype/Image/Width %d/Height %d/BitsPerComponent 8"
		  "/ColorSpace/%s%s/Filter/DCTDecode/Length %lu>>stream\n", p->w, p->h,
		  nc == 1 ? "DeviceGray" : nc == 3 ? "DeviceRGB" : "DeviceCMYK",
		  nc == 4 && adobe ? "/Decode[1 0 1 0 1 0 1 0]" : "", (unsigned long)p->n);
		put(p->d, p->n);
		f("\nendstream\nendobj\n");
		return;
	}
	/* no more of it than a printer shows, and what the memory takes */
	max = (long)((long long)(q->w / PT + 1) * (q->h / PT + 1) * 9);
	if (max < 10000)
		max = 10000;
	if (max > 1000000)
		max = 1000000;
	d = pict_rgb(p, max, &w, &h, &solid);
	if (!d) {
		w = h = 1;
		d = xalloc(3);
		memset(d, 0xC0, 3);
	}
	if (solid) {
		int mask = obj_num();

		snprintf(t, sizeof(t), "/Type/XObject/Subtype/Image/Width %d/Height %d"
			 "/BitsPerComponent 8/ColorSpace/DeviceGray", w, h);
		stream(mask, t, solid, (size_t)w * h);
		snprintf(t, sizeof(t), "/Type/XObject/Subtype/Image/Width %d/Height %d"
			 "/BitsPerComponent 8/ColorSpace/DeviceRGB/SMask %d 0 R", w, h, mask);
		free(solid);
	} else {
		snprintf(t, sizeof(t), "/Type/XObject/Subtype/Image/Width %d/Height %d"
			 "/BitsPerComponent 8/ColorSpace/DeviceRGB", w, h);
	}
	stream(q->num, t, d, (size_t)w * h * 3);
	free(d);
}

int pdf_end(void)
{
	int k, info;
	const char *s, *e;
	long xref;

	page_end();
	obj_start(3);
	f("<</ProcSet[/PDF/Text/ImageB/ImageC]/Font<<");
	for (k = 0; k < npfonts; k++)
		f("/F%d %d 0 R ", k, pfonts[k].num);
	f(">>/XObject<<");
	for (k = 0; k < nppicts; k++)
		f("/P%d %d 0 R ", k, ppicts[k].num);
	f(">>/ExtGState<<");
	for (k = 0; k <= 100; k++)
		if (clears[k])
			f("/G%d<</ca %d.%02d>> ", k, (100 - k) / 100, (100 - k) % 100);
	f(">>>>\nendobj\n");
	for (k = 0; k < npfonts; k++) {
		put_font(&pfonts[k]);
		free(pfonts[k].uni);
	}
	for (k = 0; k < nppicts; k++)
		put_pict(&ppicts[k]);
	obj_start(1);
	f("<</Type/Catalog/Pages 2 0 R>>\nendobj\n");
	obj_start(2);
	f("<</Type/Pages/Count %d/Kids[", nkids);
	for (k = 0; k < nkids; k++)
		f("%d 0 R\n", kids[k]);
	f("]>>\nendobj\n");
	info = obj_num();
	obj_start(info);
	f("<</Producer(SX-Linux Office)/Title<FEFF");
	for (s = title, e = s + strlen(s); s < e; ) {
		int ch = u8_get(&s, e);

		if (ch < 0)
			break;
		if (ch < 0x10000)
			f("%04X", ch);
	}
	f(">>>\nendobj\n");
	xref = at;
	f("xref\n0 %d\n0000000000 65535 f \n", nobj + 1);
	for (k = 0; k < nobj; k++)
		f("%010ld 00000 n \n", place[k]);
	f("trailer\n<</Size %d/Root 1 0 R/Info %d 0 R>>\nstartxref\n%ld\n%%%%EOF\n",
	  nobj + 1, info, xref);
	if (fflush(out) || ferror(out))
		bad = 1;
	if (fclose(out))
		bad = 1;
	out = NULL;
	buf_free(&con);
	k = safe_done(path, !bad);
	free(path);
	free(title);
	return k;
}
