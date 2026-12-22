/*
 * sxpdf - make a PDF file of a text file or a picture, on the laptop
 * itself: "printing" when there is no printer. The Print window (sxprint)
 * runs it for its "PDF file" entry; it works in the Terminal too.
 *
 *   sxpdf [-s letter|a4|legal|picture] [-l | -p] [-f POINTS] FILE [OUT.pdf]
 *
 * -s is the paper (letter if left out; "picture" makes the page as big as
 * the picture, at 96 pixels an inch), -l landscape, -p portrait (a picture
 * turns the paper to its own shape if neither is given), -f the text size
 * (10). Without OUT.pdf the name is FILE's with .pdf at the end. It prints
 * one line, "Saved OUT.pdf (N pages)" or what went wrong, and ends with
 * status 0 or 1.
 *
 * Text: Courier, one of the fonts every PDF reader has, so nothing is
 * embedded. Long lines wrap after a space, tabs go to every 8th column, a
 * form feed starts a page. UTF-8 and Latin-1 both work, for the letters of
 * Windows' code page 1252 (PDF's WinAnsiEncoding); others become "?".
 *
 * Pictures: a PDF can hold a JPEG file as it is, and most PNG files' data
 * too (deflate with PNG's row filters), so those are only copied: a big
 * scan takes no longer than the card needs. Everything else (PNGs with
 * see-through parts or interlacing, BMP, GIF, PNM) is read with stb_image
 * and written with deflate, see z_picture().
 *
 * The file is written as OUT.pdf.part and renamed at the end, so there is
 * never half a PDF under the name asked for.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2. stb_image.h is Sean
 * Barrett's (public domain).
 */
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_PNM
#define STBI_NO_SIMD
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS	(1 << 15)
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define RAW_MAX		(6L << 20)	/* a picture stb_image reads, in memory */
#define MARGIN		50		/* points; 72 are an inch */
#define PIC_MARGIN	28

typedef unsigned char u8;

static FILE *in, *out;
static char part[520];			/* OUT.pdf.part, or "" */
static long *objs;			/* where each object starts */
static int nobjs, aobjs;
static int *pages;			/* the pages' object numbers */
static int npages, apages;
static int page_w = 612, page_h = 792;	/* the paper, in points */

static void die(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	printf("\n");
	if (part[0])
		unlink(part);
	exit(1);
}

static void on_term(int sig)
{
	if (part[0])
		unlink(part);
	_exit(1);
}

/* ---------- the PDF file ---------- */

/* a number for an object that is written later */
static int obj_new(void)
{
	if (nobjs + 1 >= aobjs) {
		aobjs += 64;
		objs = realloc(objs, aobjs * sizeof(*objs));
		if (!objs)
			die("Not enough memory");
	}
	objs[++nobjs] = 0;
	return nobjs;
}

static void obj_start(int n)
{
	objs[n] = ftell(out);
	fprintf(out, "%d 0 obj\n", n);
}

static void page_add(int obj)
{
	if (npages >= apages) {
		apages += 64;
		pages = realloc(pages, apages * sizeof(*pages));
		if (!pages)
			die("Not enough memory");
	}
	pages[npages++] = obj;
}

enum { O_CATALOG = 1, O_PAGES, O_RES };	/* the objects with fixed numbers */

static void pdf_start(void)
{
	/* four bytes over 127 tell programs that copy it it isn't text */
	fputs("%PDF-1.5\n%\342\343\317\323\n", out);
	obj_new();
	obj_new();
	obj_new();
	obj_start(O_CATALOG);
	fprintf(out, "<< /Type /Catalog /Pages %d 0 R >>\nendobj\n", O_PAGES);
}

/* a page with the len bytes of drawing commands at s */
static void pdf_page(const char *s, int len)
{
	int c = obj_new(), p = obj_new();

	obj_start(c);
	fprintf(out, "<< /Length %d >>\nstream\n", len);
	fwrite(s, 1, len, out);
	fputs("\nendstream\nendobj\n", out);
	obj_start(p);
	fprintf(out, "<< /Type /Page /Parent %d 0 R /MediaBox [0 0 %d %d] "
		"/Resources %d 0 R /Contents %d 0 R >>\nendobj\n",
		O_PAGES, page_w, page_h, O_RES, c);
	page_add(p);
}

static void pdf_end(void)
{
	long xref;
	int i;

	obj_start(O_PAGES);
	fprintf(out, "<< /Type /Pages /Count %d /Kids [", npages);
	for (i = 0; i < npages; i++)
		fprintf(out, "%s%d 0 R", i % 10 ? " " : "\n", pages[i]);
	fputs(" ] >>\nendobj\n", out);
	xref = ftell(out);
	fprintf(out, "xref\n0 %d\n0000000000 65535 f \n", nobjs + 1);
	for (i = 1; i <= nobjs; i++)
		fprintf(out, "%010ld 00000 n \n", objs[i]);
	fprintf(out, "trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
		nobjs + 1, O_CATALOG, xref);
}

/* ---------- text ---------- */

/* code page 1252's characters 0x80-0x9f in Unicode */
static const unsigned short cp1252[32] = {
	0x20ac, 0, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
	0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017d, 0,
	0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
	0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0, 0x017e, 0x0178
};

/* the next character in code page 1252, or EOF; 0 is nothing to print */
static int text_char(void)
{
	int c = getc(in), n, i, k;
	long u;

	if (c < 0xc2 || c > 0xf4)	/* EOF, ASCII, or a Latin-1 byte */
		return c;
	n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
	u = c & (0x3f >> n);
	for (i = 0; i < n; i++) {
		k = getc(in);
		if (k == EOF || (k & 0xc0) != 0x80) {
			/* not UTF-8: a Latin-1 letter, and what came after */
			fseek(in, k == EOF ? -i : -(i + 1), SEEK_CUR);
			return c;
		}
		u = u << 6 | (k & 0x3f);
	}
	if (u < 0x100)
		return u;
	for (i = 0; i < 32; i++)
		if (cp1252[i] == u)
			return 0x80 + i;
	return u == 0xfeff ? 0 : '?';	/* a byte order mark is nothing */
}

static char *cont;		/* the page being written */
static int clen, row, rows, cols;
static int fsize = 10, lead;

static void page_open(void)
{
	clen = sprintf(cont, "BT /F1 %d Tf %d TL %d %d Td\n", fsize, lead, MARGIN,
		       page_h - MARGIN - fsize);
	row = 0;
}

static void page_close(void)
{
	clen += sprintf(cont + clen, "ET");
	pdf_page(cont, clen);
}

/* one row of n characters */
static void put_row(const u8 *s, int n)
{
	if (row >= rows) {
		page_close();
		page_open();
	}
	while (n > 0 && s[n - 1] == ' ')
		n--;
	if (n) {
		cont[clen++] = '(';
		for (; n > 0; n--, s++) {
			if (*s == '(' || *s == ')' || *s == '\\')
				cont[clen++] = '\\';
			cont[clen++] = *s;
		}
		cont[clen++] = ')';
		cont[clen++] = 'T';
		cont[clen++] = 'j';
		cont[clen++] = ' ';
	}
	cont[clen++] = 'T';
	cont[clen++] = '*';
	cont[clen++] = '\n';
	row++;
}

/* is it text: no zero bytes and few control characters at its start */
static int is_text(void)
{
	u8 b[2048];
	int n = fread(b, 1, sizeof(b), in), i, bad = 0;

	rewind(in);
	for (i = 0; i < n; i++) {
		if (!b[i])
			return 0;
		if (b[i] < ' ' && !strchr("\t\n\r\f\b\033", b[i]))
			bad++;
	}
	return bad <= n / 50;
}

static void do_text(void)
{
	u8 *line;
	int c, n = 0, i, k;
	int wrapped = 0;	/* this row goes on with a long line */
	int feeds = 0;		/* pages to start before the next character */

	lead = (fsize * 12 + 5) / 10;
	cols = (page_w - 2 * MARGIN) * 10 / (fsize * 6);  /* Courier: 0.6 em */
	rows = (page_h - 2 * MARGIN) / lead;
	line = malloc(cols + 2);
	/* every character may need a backslash */
	cont = malloc((size_t)rows * (2 * cols + 10) + 80);
	if (!line || !cont)
		die("Not enough memory");
	obj_start(O_RES);
	fputs("<< /Font << /F1 << /Type /Font /Subtype /Type1 /BaseFont /Courier "
	      "/Encoding /WinAnsiEncoding >> >> >>\nendobj\n", out);
	page_open();
	while ((c = text_char()) != EOF) {
		for (; feeds; feeds--) {
			page_close();
			page_open();
		}
		if (c == '\n' || c == '\f') {
			if (n || (c == '\n' && !wrapped))
				put_row(line, n);
			n = wrapped = 0;
			feeds = c == '\f';
			continue;
		}
		k = 1;
		if (c == '\t') {
			k = 8 - n % 8;
			c = ' ';
		} else if (c < ' ') {
			continue;	/* CR and the like */
		}
		while (k-- > 0) {
			if (c == ' ' && wrapped && !n)
				break;		/* spaces a wrap ate */
			if (n >= cols) {	/* full: break after a space */
				for (i = n; i > 0 && line[i - 1] != ' '; i--)
					;
				/* a word that ends here, one long word, or
				 * only the indent before it */
				if (c == ' ' || i <= (int)strspn((char *)line, " "))
					i = n;
				put_row(line, i);
				memmove(line, line + i, n - i);
				n -= i;
				wrapped = 1;
				if (c == ' ')
					break;
			}
			line[n++] = c;
			line[n] = '\0';
		}
	}
	if (n)
		put_row(line, n);
	page_close();
}

/* ---------- pictures ---------- */

static int pic_w, pic_h;

/* the paper turned to the picture's shape, or cut to it */
static void pic_page(int same, int turn)
{
	if (same) {		/* 96 pixels an inch */
		page_w = (int)(pic_w * 0.75 + 0.5);
		page_h = (int)(pic_h * 0.75 + 0.5);
		if (page_w < 3) page_w = 3;
		if (page_h < 3) page_h = 3;
	} else if (turn && (pic_w > pic_h) != (page_w > page_h)) {
		int t = page_w;
		page_w = page_h;
		page_h = t;
	}
}

/* the resources and the page that shows picture object im */
static void pic_end(int im, int same)
{
	char s[128];
	double z, zy, w, h;
	int m = same ? 0 : PIC_MARGIN;

	obj_start(O_RES);
	fprintf(out, "<< /XObject << /Im %d 0 R >> >>\nendobj\n", im);
	z = (double)(page_w - 2 * m) / pic_w;
	zy = (double)(page_h - 2 * m) / pic_h;
	if (zy < z)
		z = zy;
	/* a small picture isn't blown up past 4 screen pixels a pixel */
	if (!same && z > 3)
		z = 3;
	w = same ? page_w : pic_w * z;
	h = same ? page_h : pic_h * z;
	pdf_page(s, sprintf(s, "q %.2f 0 0 %.2f %.2f %.2f cm /Im Do Q", w, h,
			    (page_w - w) / 2, (page_h - h) / 2));
}

static void pic_dict(int im, const char *space, int depth)
{
	obj_start(im);
	fprintf(out, "<< /Type /XObject /Subtype /Image /Width %d /Height %d "
		"/ColorSpace %s /BitsPerComponent %d", pic_w, pic_h, space, depth);
}

/* n bytes of the file as they are */
static void copy_bytes(long n)
{
	static char buf[8192];
	int k;

	while (n > 0) {
		k = fread(buf, 1, n < (long)sizeof(buf) ? n : (long)sizeof(buf), in);
		if (k <= 0)
			die("The picture's file is cut off");
		if (fwrite(buf, 1, k, out) != (size_t)k)
			return;		/* the check at the end says so */
		n -= k;
	}
}

static unsigned be16(void)
{
	unsigned a = getc(in) & 255;

	return a << 8 | (getc(in) & 255);
}

static unsigned long be32(void)
{
	unsigned long a = be16();

	return a << 16 | be16();
}

/* a JPEG: only its size and colours are looked up, then it goes in whole */
static void do_jpeg(int same, int turn)
{
	int m, comps = 0, adobe = 0, im;
	long len, at, total;

	fseek(in, 0, SEEK_END);
	total = ftell(in);
	fseek(in, 2, SEEK_SET);
	while (!comps) {
		do
			m = getc(in);
		while (m != EOF && m != 0xff);
		while (m == 0xff)
			m = getc(in);
		if (m == EOF || m == 0xda || m == 0xd9)
			die("This JPEG is damaged");
		if (m == 0 || m == 1 || (m >= 0xd0 && m <= 0xd8))
			continue;	/* markers without data */
		len = be16();
		at = ftell(in);
		if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) {
			getc(in);
			pic_h = be16();
			pic_w = be16();
			comps = getc(in);
		} else if (m == 0xee) {
			adobe = 1;
		}
		if (len < 2 || fseek(in, at + len - 2, SEEK_SET) < 0)
			die("This JPEG is damaged");
	}
	if (pic_w < 1 || pic_h < 1 || (comps != 1 && comps != 3 && comps != 4))
		die("This JPEG is damaged");
	pic_page(same, turn);
	im = obj_new();
	pic_dict(im, comps == 1 ? "/DeviceGray" : comps == 3 ? "/DeviceRGB" :
		 "/DeviceCMYK", 8);
	if (comps == 4 && adobe)	/* Photoshop stores CMYK upside down */
		fputs(" /Decode [1 0 1 0 1 0 1 0]", out);
	fprintf(out, " /Filter /DCTDecode /Length %ld >>\nstream\n", total);
	rewind(in);
	copy_bytes(total);
	fputs("\nendstream\nendobj\n", out);
	pic_end(im, same);
}

/* a PNG a PDF can hold as it is; 0 if it isn't one */
static int do_png(int same, int turn)
{
	static char space[64 + 256 * 6];
	int depth, type, lace, im, n = 0, i, end = 0;
	unsigned long len, tag, idat = 0;
	long next;

	fseek(in, 16, SEEK_SET);
	pic_w = be32();
	pic_h = be32();
	depth = getc(in);
	type = getc(in);
	be16();
	lace = getc(in);
	if (pic_w < 1 || pic_h < 1 || pic_w > 32768 || pic_h > 32768)
		die("This PNG is damaged");
	if (lace || (type != 0 && type != 2 && type != 3))
		return 0;
	strcpy(space, type == 0 ? "/DeviceGray" : "/DeviceRGB");
	for (next = 8; !end; next += len + 12) {	/* the data's length first */
		if (fseek(in, next, SEEK_SET) < 0)
			break;
		len = be32();
		tag = be32();
		if (feof(in) || len > 0x7fffffffUL)
			break;
		if (tag == 0x74524e53UL)		/* tRNS: see-through */
			return 0;
		if (tag == 0x504c5445UL && type == 3) {	/* PLTE: the colours */
			n = len / 3 > 256 ? 256 : (int)(len / 3);
			i = sprintf(space, "[/Indexed /DeviceRGB %d <", n - 1);
			for (n *= 3; n > 0; n--)
				i += sprintf(space + i, "%02x", getc(in) & 255);
			strcpy(space + i, ">]");
		}
		if (tag == 0x49444154UL)
			idat += len;
		end = tag == 0x49454e44UL;
	}
	if (!idat || (type == 3 && space[0] != '['))
		die("This PNG is damaged");
	pic_page(same, turn);
	im = obj_new();
	pic_dict(im, space, depth);
	fprintf(out, "\n/Filter /FlateDecode /DecodeParms << /Predictor 15 /Colors %d "
		"/BitsPerComponent %d /Columns %d >> /Length %lu >>\nstream\n",
		type == 2 ? 3 : 1, depth, pic_w, idat);
	for (next = 8; idat; next += len + 12) {
		fseek(in, next, SEEK_SET);
		len = be32();
		tag = be32();
		if (tag == 0x49444154UL) {
			copy_bytes(len);
			idat -= len;
		}
	}
	fputs("\nendstream\nendobj\n", out);
	pic_end(im, same);
	return 1;
}

/* deflate, fixed codes: bits go out lowest first, codes highest first */
static unsigned long z_acc;
static int z_n;

static void z_bits(unsigned v, int n)
{
	z_acc |= (unsigned long)v << z_n;
	for (z_n += n; z_n >= 8; z_n -= 8) {
		putc(z_acc & 255, out);
		z_acc >>= 8;
	}
}

static void z_code(unsigned v, int n)
{
	unsigned r = 0;
	int i;

	for (i = 0; i < n; i++)
		r |= (v >> i & 1) << (n - 1 - i);
	z_bits(r, n);
}

static void z_sym(int s)
{
	if (s < 144)
		z_code(0x30 + s, 8);
	else if (s < 256)
		z_code(0x190 + s - 144, 9);
	else if (s < 280)
		z_code(s - 256, 7);
	else
		z_code(0xc0 + s - 280, 8);
}

/* a copy of n (3-258) bytes from dist back */
static void z_match(int n, long dist)
{
	int b, e;

	if (n == 258) {
		z_sym(285);
	} else if (n < 11) {
		z_sym(257 + n - 3);
	} else {
		n -= 3;
		for (e = 1; n >> (e + 3); e++)
			;
		z_sym(261 + e * 4 + ((n >> e) & 3));
		z_bits(n & ((1 << e) - 1), e);
	}
	dist--;
	if (dist < 4) {
		z_code(dist, 5);
		return;
	}
	for (b = 1; dist >> (b + 2); b++)
		;
	z_code(b * 2 + 2 + ((dist >> b) & 1), 5);
	z_bits(dist & ((1L << b) - 1), b);
}

/*
 * The picture's rows with deflate. Instead of searching for matches it
 * tries the two that pay in pictures, the pixel to the left (a run) and
 * the row above, and takes the longer. That is a byte compare or two for
 * each byte, which a 386 can do, and drawings and screen shots still
 * shrink 10 to 50 times.
 */
static void z_picture(const u8 *p, int comps)
{
	long n = (long)pic_w * pic_h * comps, i = 0, row = (long)pic_w * comps;
	unsigned long a = 1, b = 0;
	int k, best;
	long dist;

	putc(0x78, out);
	putc(0x01, out);
	z_acc = z_n = 0;
	z_bits(1, 1);			/* the last block */
	z_bits(1, 2);			/* with fixed codes */
	while (i < n) {
		int max = n - i > 258 ? 258 : (int)(n - i);

		best = 0;
		dist = comps;
		if (i >= comps && p[i] == p[i - comps])
			for (best = 1; best < max && p[i + best] == p[i + best - comps]; best++)
				;
		if (best < max && i >= row && row <= 32768 && p[i] == p[i - row]) {
			for (k = 1; k < max && p[i + k] == p[i + k - row]; k++)
				;
			if (k > best) {
				best = k;
				dist = row;
			}
		}
		if (best < 3) {
			best = 1;
			z_sym(p[i]);
		} else {
			z_match(best, dist);
		}
		for (k = 0; k < best; k++) {
			a += p[i + k];
			b += a;
		}
		a %= 65521;
		b %= 65521;
		i += best;
	}
	z_sym(256);
	if (z_n)
		z_bits(0, 8 - z_n);
	fprintf(out, "%c%c%c%c", (int)(b >> 8), (int)(b & 255), (int)(a >> 8), (int)(a & 255));
}

/* the other kinds, through stb_image; see-through parts become white */
static void do_stb(const char *file, int same, int turn)
{
	int comps, im, len;
	long start, i, n;
	u8 *p, *s, *d;

	if (!stbi_info(file, &pic_w, &pic_h, &comps))
		die("Can't read this picture: %s", stbi_failure_reason());
	if ((double)pic_w * pic_h * comps > RAW_MAX)
		die("The picture is too big for this kind of file (%d x %d)", pic_w, pic_h);
	p = stbi_load(file, &pic_w, &pic_h, &im, comps);
	if (!p)
		die("Can't read this picture: %s", stbi_failure_reason());
	n = (long)pic_w * pic_h;
	if (comps == 2 || comps == 4) {
		int k, c = comps - 1;

		for (s = d = p, i = 0; i < n; i++, s += comps)
			for (k = 0; k < c; k++)
				*d++ = 255 - (255 - s[k]) * s[c] / 255;
		comps = c;
	}
	pic_page(same, turn);
	im = obj_new();
	len = obj_new();
	pic_dict(im, comps == 1 ? "/DeviceGray" : "/DeviceRGB", 8);
	fprintf(out, " /Filter /FlateDecode /Length %d 0 R >>\nstream\n", len);
	start = ftell(out);
	z_picture(p, comps);
	n = ftell(out) - start;
	fputs("\nendstream\nendobj\n", out);
	obj_start(len);
	fprintf(out, "%ld\nendobj\n", n);
	free(p);
	pic_end(im, same);
}

/* ---------- main ---------- */

static void usage(void)
{
	fprintf(stderr, "usage: sxpdf [-s letter|a4|legal|picture] [-l | -p] [-f POINTS]"
		" FILE [OUT.pdf]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	const char *file, *paper = "letter";
	static char name[512];
	int c, way = 0, same, turn;
	static u8 b[8];

	while ((c = getopt(argc, argv, "s:lpf:")) != -1) {
		switch (c) {
		case 's': paper = optarg; break;
		case 'l': case 'p': way = c; break;
		case 'f': fsize = atoi(optarg); break;
		default: usage();
		}
	}
	if (optind >= argc || optind + 2 < argc || fsize < 4 || fsize > 36)
		usage();
	file = argv[optind];
	if (!strcmp(paper, "a4")) {
		page_w = 595;
		page_h = 842;
	} else if (!strcmp(paper, "legal")) {
		page_h = 1008;
	} else if (strcmp(paper, "letter") && strcmp(paper, "picture")) {
		usage();
	}
	if (way == 'l') {
		int t = page_w;
		page_w = page_h;
		page_h = t;
	}
	same = !strcmp(paper, "picture");
	turn = !way;

	in = fopen(file, "rb");
	if (!in || (fread(b, 1, sizeof(b), in) == 0 && ferror(in)))
		die("Can't read %s", file);
	rewind(in);
	if (!memcmp(b, "%PDF", 4))
		die("That is a PDF file already");
	if (optind + 1 < argc) {
		snprintf(name, sizeof(name), "%s", argv[optind + 1]);
	} else {
		const char *base = strrchr(file, '/'), *dot;

		base = base ? base + 1 : file;
		dot = strrchr(base, '.');
		if (!dot || dot == base)
			dot = base + strlen(base);
		snprintf(name, sizeof(name), "%.*s.pdf", (int)(dot - file), file);
	}
	snprintf(part, sizeof(part), "%s.part", name);
	out = fopen(part, "wb");
	if (!out) {
		int e = errno;

		part[0] = '\0';
		die("Can't write %s: %s", name, strerror(e));
	}
	signal(SIGTERM, on_term);
	signal(SIGINT, on_term);
	signal(SIGHUP, on_term);

	pdf_start();
	if (b[0] == 0xff && b[1] == 0xd8)
		do_jpeg(same, turn);
	else if (!memcmp(b, "\211PNG\r\n\032\n", 8)) {
		if (!do_png(same, turn))
			do_stb(file, same, turn);
	} else if ((!memcmp(b, "BM", 2) && !b[6] && !b[7]) || !memcmp(b, "GIF8", 4) ||
		   (b[0] == 'P' && (b[1] == '5' || b[1] == '6') && b[2] <= ' ')) {
		do_stb(file, same, turn);
	} else if (is_text()) {
		do_text();
	} else {
		die("Only text files and pictures can become a PDF");
	}
	pdf_end();
	if (ferror(in))
		die("Can't read %s", file);
	if (fflush(out) || ferror(out) || fclose(out))
		die("The disk is full: not saved");
	if (rename(part, name) < 0)
		die("Can't write %s: %s", name, strerror(errno));
	printf("Saved %s (%d page%s)\n", name, npages, npages == 1 ? "" : "s");
	return 0;
}
