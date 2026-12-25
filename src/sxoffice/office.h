/*
 * office.h - what the Office programs (sxwrite, the Word Processor, and the
 * ones to come) share:
 *
 *   util.c	memory, strings of 16-bit letters, lengths and colours in files
 *   zip.c	reading and writing zip files, which all their documents are
 *   xml.c	reading the XML in them, and writing it
 *   rels.c	which parts of a Word, Excel or PowerPoint file belong together
 *   font.c	the letters: how wide they are, and their pictures
 *   pics.c	pictures (JPEG, PNG, ...) for the screen and for a PDF
 *   pdfw.c	writing a PDF file
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef OFFICE_H
#define OFFICE_H

#include <stddef.h>

typedef unsigned char uchar;
typedef unsigned short u16;		/* a letter: UTF-16 */
typedef unsigned int u32;
/* four bytes at any address: the 386 reads them in one go */
typedef u32 u32any __attribute__((aligned(1), may_alias));

/* ---- util.c ---- */

/* These end the program, after a message, when there is no memory left; a
 * program sets no_memory to save its document first. */
extern void (*no_memory)(void);
void *xalloc(size_t n);			/* zeroed */
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
/* room for one more thing in an array that grows */
#define GROW(p, n, cap) \
	((n) < (cap) ? (void)0 : (void)((p) = xrealloc((p), \
		((cap) = (cap) ? (cap) * 2 : 8) * sizeof(*(p)))))

/* text that grows; s always ends with a 0 */
struct buf {
	char *s;
	int n, cap;
};
void buf_add(struct buf *b, const char *s, int n);	/* n -1: all */
void buf_free(struct buf *b);

/* UTF-8 to 16-bit letters and back */
int u8_get(const char **s, const char *end);		/* -1: the end */
int u8_put(char *o, int c);				/* bytes: 1 to 4 */
int u16_of(const char *s, int n, u16 *o);		/* o: n letters */
int u8_of(const u16 *s, int n, char *o);		/* o: 3 * n bytes */
int u16_get(const u16 *s, int n, int *i);		/* a whole letter */
int upper(int c);					/* also accents */
int is_word(int c);					/* letter or digit */

/* the whole file in memory (not copied): NULL when it can't be read. The file
 * may be replaced by rename() meanwhile. */
const uchar *map_file(const char *path, size_t *n);
void unmap_file(const uchar *p, size_t n);
/* what a document had that this program can't keep, for a warning */
extern struct buf lost;
void lose(const char *what);
#define NO_COLOUR	-1
int points(const char *s);		/* "0.5in" and so on to twips */
int hex_colour(const char *s);		/* "#rrggbb" or "rrggbb" */
int sine(int a);			/* of a / 16 degrees, times 65536 */

/* write a file beside the old one, then put it in its place: safe_open()
 * gives the name to write to, safe_done() renames it (ok) or takes it away.
 * 0: it didn't work, errno says why */
const char *safe_open(const char *path);
int safe_done(const char *path, int ok);

/* ---- zip.c ---- */

struct zip;
struct zip *zip_open(const char *path);		/* NULL: not a zip file */
void zip_close(struct zip *z);
int zip_has(struct zip *z, const char *name);
/* one file in it, piece by piece */
struct zin;
struct zin *zin_open(struct zip *z, const char *name);
int zin_read(struct zin *f, uchar *p, int n);	/* 0: the end */
void zin_close(struct zin *f);
struct zin *zin_pieces(int (*more)(const uchar **p, const uchar **end, void *of), void *of);
uchar *zip_all(struct zip *z, const char *name, size_t *n); /* free() it */
/* where a file lies in it as it is, if it isn't packed; NULL if it is */
const uchar *zip_raw(struct zip *z, const char *name, size_t *n);

/* one zip file is written at a time; an error is kept until zout_end() */
int zout_start(const char *path);
void zout_file(const char *name, int pack);
void zout_put(const void *p, size_t n);
int zout_end(void);				/* 0: it failed */

/* the packing itself, also for PDF: deflate.c is Paint's */
int z_start(void (*out)(const uchar *p, size_t n));
void z_hint(int bpp, long row);
void z_put(const uchar *p, size_t n);
void z_end(void);

/* ---- xml.c ---- */

enum { XML_END, XML_OPEN, XML_CLOSE, XML_TEXT };
struct xml {
	const char *name;		/* XML_OPEN and XML_CLOSE */
	struct buf text;		/* XML_TEXT, UTF-8; and the names */
	int depth;			/* how many are open, this one too */
	/* the rest is xml.c's */
	struct zin *f;
	const uchar *p, *end;
	uchar in[2048];
	int natt, at[64][2], shut;
	struct buf tag;
	int space;			/* leave spaces and newlines alone */
	int again;			/* what xml_next() gives once more */
};
struct xml *xml_open(struct zip *z, const char *name);
int xml_next(struct xml *x);
const char *xml_att(struct xml *x, const char *name);	/* NULL: has none */
void xml_skip(struct xml *x);		/* to the end of what was opened */
void xml_close(struct xml *x);
#define IS(x, n) (!strcmp((x)->name, n))

/* into the zip file that is being written */
void xw(const char *s);				/* as it is */
void xwf(const char *f, ...) __attribute__((format(printf, 1, 2)));
void xw_text(const char *s, int n);		/* & and < put right */
void xw_flush(void);				/* before zout_file() and zout_end() */
void xw_u16(const u16 *s, int n);

/* ---- rels.c ---- */

struct rel {
	struct rel *next;
	char *id, *to, *type;		/* to: its name in the zip file */
	int outside;			/* no, it is an address */
};
struct rel *rels_read(struct zip *z, const char *part);
struct rel *rel_find(struct rel *r, const char *id);
struct rel *rel_type(struct rel *r, const char *type);
void rels_free(struct rel *r);

/* ---- font.c ---- */

/* Lengths in documents are in 1/1280 of a point: 64 are a twip (1/20 point),
 * and 1/1280 is fine enough for a letter's width. */
#define PT	1280
#define TWIP	64
#define INCH	(72 * PT)

enum { F_SANS, F_SERIF, F_MONO, F_CARL, F_CALA, F_GELA, F_VERD, F_TAHO, F_FIRA, F_COMI,
	F_ANTO, F_GARA, F_PAGE, F_ADVE, F_HECN, F_CHOR, F_OPEN, F_ROBO, F_LATO, F_MONT,
	F_INCO, NFAMILY, F_SIGNS = NFAMILY };
/* what new documents name; LibreOffice has these on every system */
#define SANS	"Liberation Sans"
#define SERIF	"Liberation Serif"
#define MONO	"Liberation Mono"
/* the names to choose from, NULL after the last. Common ones: a document that
 * says Georgia is right on the next computer, one that says Gelasio isn't */
extern const char *const font_list[];
/* the family that looks most like a font of this name */
int family_of(const char *name);
const char *family_file(int family);	/* its files' name */
enum { FK_SERIF = 2, FK_MONO = 1 };
int family_kind(int family);
/* the style there is for one that is asked for: Impact has no bold */
int family_style(int family, int style);

/* letters of one family, in one style and size (half points) */
struct face {
	struct face *next;
	int family, style, size;		/* style: 1 bold, 2 italic */
	int up, down;				/* the line's height, in PT */
	int width[224];				/* of the letters below */
};
struct face *face_get(int family, int style, int size);
int face_width(struct face *f, int c);		/* any letter, in PT */
int slot_of(int c);		/* 0 to 223: in code page 1252; -1 */

/* the same letters as pictures, ppem pixels high */
struct glyph {
	const uchar *bits;		/* rows of whole bytes, black is 1 */
	const uchar *more;		/* smooth letters: the low bits of the steps
					 * 0 to 3 from nothing to black; or NULL */
	short left, top;		/* from the pen's place, up */
	short w, h;			/* pixels */
	short adv;
};
struct pixfont;
struct pixfont *pix_get(int family, int style, int ppem);
void pix_glyph(struct pixfont *f, int c, struct glyph *g);
int pix_fit(int family, int style, int em16);	/* the size that suits text */
/* smooth letters, with greys along their edges, em16 / 16 pixels high. They
 * may stand at a quarter of a pixel; their advance is a whole one all the same */
extern int smooth_text;			/* that is what the user wants */
struct pixfont *pix_smooth(int family, int style, int em16);
void pix_glyph_at(struct pixfont *f, int c, int quarter, struct glyph *g);
int pix_whole(const struct pixfont *f);	/* its letters are whole pixels wide */
/* the white dots between two letters beside each other, at most GAP_WIDE; 0:
 * they touch, and need one more */
int pix_gap(struct pixfont *f, int a, int b);
#define GAP_WIDE	3
int pix_space(struct pixfont *f);	/* how wide a space should be at least */
void pix_trim(void);		/* between two drawings: not too much kept */

/* for PDF: the font file, and the letters in it. A letter that a family
 * hasn't is taken from F_SIGNS, which has no styles */
int real_family(int family, int c);
const uchar *ttf_file(int family, int style, size_t *n);
int ttf_glyph(int family, int style, int c);
int ttf_advance(int family, int style, int g);	/* in 1/1000 em */
void ttf_box(int family, int style, int *up, int *down);

/* ---- pics.c ---- */

struct pict {
	struct pict *next;
	int id;
	const uchar *d;			/* the file as it is */
	size_t n;
	int w, h;			/* pixels; 0: can't be shown */
	char type[5];			/* "jpg", "png", ... */
	int refs;
	char name[24];			/* in the file that is written */
	/* as the screen shows it */
	struct pix {			/* the last two sizes it was shown in */
		uchar *d;
		int w, h;
		unsigned used;
	} pix[2];
	uchar *base;			/* a big one as large as the screen, to make them of */
	int mean;			/* 1 + its mean colour, once it was asked for */
	int bw, bh, bbpp;		/* bytes a pixel, or see pics.c */
	unsigned used;
	uchar mapped, bad;
};
struct pict *pict_new(const uchar *d, size_t n);	/* a copy; or the same one */
void pict_clear(void);			/* all of them */
/* the rows of a PNG file from the top, bpp bytes a pixel: 1 or 3, and one more
 * for how solid it is. 0: it is another file, or a kind that this can't read */
struct png;
struct png *png_open(const uchar *d, size_t n, int *w, int *h, int *bpp);
const uchar *png_row(struct png *g);	/* the next one; NULL: no more */
void png_close(struct png *g);

/* the picture w x h pixels big, the numbers of the 16 colours; NULL: there
 * is no memory, or it is broken */
const uchar *pict_pixels(struct pict *p, int w, int h);
/* red, green, blue, for a PDF; at most max pixels. free() it, and what solid
 * gets: how solid each pixel is, or NULL when all of them are */
uchar *pict_rgb(struct pict *p, long max, int *w, int *h, uchar **solid);
int pict_mean(struct pict *p);
/* 1: what is see-through in a picture stays so (0xFF in pict_pixels());
 * 0: it becomes white, as on paper */
extern int pict_through;
void pict_dots(const struct pict *p, int *x, int *y);	/* an inch */
/* 4 x 4 pixels of the 16 colours that look like this one together */
void mix_rgb(int rgb, uchar out[16]);
int colour_of(int rgb);			/* the nearest of the 16 */
int step_of(int fg, int bg, int step);	/* a smooth letter's edge */
extern const int rgb_of[16];

/* ---- pdfw.c ---- */

int pdf_start(const char *path, const char *title);
void pdf_page(int w, int h);			/* PT */
/* all on this page is k / 1000 of its size, and the page that much bigger
 * for it; without links. Right after pdf_page() */
void pdf_scale(int k);
/* n letters, each with its place (PT, from the page's top left corner) */
void pdf_text(int family, int style, int size, int rgb, const u16 *s,
	      const int *x, int n, int y);
void pdf_box(int x, int y, int w, int h, int rgb);
void pdf_line(int x0, int y0, int x1, int y1, int wide, int rgb);
void pdf_shape(const int *x, const int *y, int n, int rgb);	/* filled */
/* what is drawn until pdf_unclip() is cut off at these edges; not twice */
void pdf_clip(int x, int y, int w, int h), pdf_unclip(void);
/* the same with any outline, and with what is turned around a place, after it
 * was flipped there */
void pdf_clip_shape(const int *x, const int *y, const int *from, int pieces);
void pdf_turn(int degrees, int cx, int cy, int fliph, int flipv);
/* pieces of an outline: piece i has the points from[i] to from[i + 1] */
void pdf_shapes(const int *x, const int *y, const int *from, int pieces, int rgb);
void pdf_stroke(const int *x, const int *y, int n, int closed, int wide, int dash, int rgb);
/* shapes and pictures from now on: percent of what is under them that shows */
void pdf_clear(int percent);
void pdf_pict(struct pict *p, int x, int y, int w, int h);
/* a place that opens an address */
void pdf_link(int x, int y, int w, int h, const char *url);
int pdf_end(void);				/* 0: it failed */

#endif
