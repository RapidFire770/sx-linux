/*
 * pdf.h - what the PDF Reader's parts share (see sxread.c for the window):
 *
 *   pdf.c     memory with a limit, the file's objects, its pages, and
 *             documents locked without a password
 *   stream.c  the packed data in a PDF: Flate, LZW, fax (CCITT) and so on
 *   font.c    the shapes of letters: TrueType, CFF and Type 1 fonts
 *   raster.c  drawing shapes, letters and pictures into a page's pixels
 *   page.c    a page's drawing commands
 *
 * The file is mapped, not read, and its objects are never turned into a
 * tree in memory: a value is a pointer to its text in the file (struct
 * ob) and a look in a dictionary walks over that text. So a 50 MB
 * document costs no more memory than a small one, only the page that is
 * being drawn does.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef PDF_H
#define PDF_H

#include <stddef.h>
#include <setjmp.h>

typedef unsigned char uchar;

/* ---------- memory and errors (pdf.c) ---------- */

/*
 * Every block is counted, and none is given past mem_max: the laptop has
 * 16 MB and no swap, so a document that wants more must fail with a
 * message instead of taking the desktop down. fail() goes back to the
 * nearest TRAP; what was half built is found by its tag and freed there
 * (mem_drop), so nothing on the way has to clean up.
 */
enum { M_DOC, M_CACHE, M_PAGE, M_BUILD };	/* lives as long as this does */

extern size_t mem_used, mem_max;
extern int mem_tag;			/* what new blocks belong to */

void *mget(size_t n);			/* zeroed; fails when there is no room */
void *mtry(size_t n);			/* the same, but NULL instead */
void *mgrow(void *p, size_t n);
void mfree(void *p);
void mem_drop(int tag);			/* free all blocks with this tag or above */
int mem_begin(void);			/* something for a cache is being built: */
void mem_end(int b, int tag);		/* it is complete, its blocks stay */
size_t mem_left(void);

extern jmp_buf trap;
extern const char *fail_why;		/* what the window says */
extern const char too_large[], stopped[];
void fail(const char *why) __attribute__((noreturn));

/* the program's own: called now and then during long work */
void host_tick(void);
extern int tick_n;
#define tick()	do { if ((++tick_n & 63) == 0) host_tick(); } while (0)

/* ---------- objects (pdf.c) ---------- */

struct ob {
	const uchar *p, *e;	/* its text, and the end of what holds it; p NULL: none */
	int num, gen;		/* the object it is in, for the decryption */
};

enum { T_NONE, T_BOOL, T_NUM, T_STR, T_NAME, T_ARR, T_DICT, T_WORD };

extern const uchar ctab[256];
#define C_WS	1		/* white space */
#define C_DEL	2		/* ( ) < > [ ] { } / % */
#define C_NUM	4		/* starts a number */
#define C_DIG	8

const uchar *skip_ws(const uchar *p, const uchar *e);
const uchar *skip_token(const uchar *p, const uchar *e);
const uchar *skip_value(const uchar *p, const uchar *e);
const uchar *get_num(const uchar *p, const uchar *e, double *v);

int ob_type(struct ob o);
struct ob resolve(struct ob o);
int ref_num(struct ob o);		/* the object it points to, or 0 */
struct ob dict_raw(struct ob d, const char *key);
struct ob dict_get(struct ob d, const char *key);
struct ob dict_get2(struct ob d, const char *key, const char *brief);
struct ob dict_name(struct ob d, const uchar *name, const uchar *e);
double ob_num(struct ob o, double none);
int ob_int(struct ob o, int none);
int ob_bool(struct ob o, int none);
int name_is(struct ob o, const char *s);
int ob_name(struct ob o, char *buf, int size);	/* its length, -1 not a name */
int ob_string(struct ob o, uchar *buf, int size);	/* unpacked and decrypted */

/* an array's (or a dictionary's) values one by one */
struct iter { const uchar *p; struct ob o; };
struct iter arr_start(struct ob a);
int arr_next(struct iter *it, struct ob *raw);	/* not resolved */
int arr_len(struct ob a);
struct ob arr_get(struct ob a, int i);
int arr_nums(struct ob a, double *v, int n);	/* how many there were */
int dict_next(struct iter *it, struct ob *key, struct ob *raw);

/* ---------- the document (pdf.c) ---------- */

struct doc_page {
	struct ob dict, res;
	double box[4];			/* x0, y0, x1, y1 in points */
	int rot;			/* 0, 90, 180, 270 */
};

extern int doc_pages;
extern struct ob doc_root;
int doc_open(const char *file);		/* 0, or -1 with fail_why set */
void doc_close(void);
int doc_page(int n, struct doc_page *pg);	/* from 0; 0 there is none */
void doc_trim(void);			/* between pages: old object streams go */

/* ---------- streams (stream.c) ---------- */

struct st {
	const uchar *p, *e;		/* bytes ready to take */
	int (*fill)(struct st *s);	/* get more of them: 0 at the end */
	struct st *src;			/* what it unpacks */
	void *x, *y;			/* its own memory */
};

enum { IM_RAW, IM_DCT, IM_JPX, IM_JBIG2, IM_BAD };

#define st_get(s)	((s)->p < (s)->e || (s)->fill(s) ? *(s)->p++ : -1)
int stream_raw(struct ob dict, const uchar **p, size_t *n);
struct st *st_mem(const uchar *p, size_t n);
/* the stream unpacked, up to a picture format if there is one (*im, *parms) */
struct st *st_open(struct ob dict, int *im, struct ob *parms);
struct st *st_filters(struct st *s, struct ob dict, int *im, struct ob *parms);
void st_free(struct st *s);
size_t st_read(struct st *s, uchar *buf, size_t n);
uchar *st_all(struct st *s, size_t *n);	/* the rest of it in memory */
uchar *stream_all(struct ob dict, size_t *n);	/* NULL: not a stream */

/* ---------- locked documents (crypt.c) ---------- */

int crypt_open(struct ob enc, struct ob id);	/* 1 readable, 0 needs a password */
void crypt_none(void);
struct st *crypt_stream(struct st *s, struct ob dict);
int crypt_string(uchar *s, int n, int num, int gen);	/* its new length */

/* ---------- drawing (raster.c) ---------- */

/* the pixels being drawn into: one of the screen's 16 colours in a byte,
 * or, for masks and letters that are drawings, how light it is: grey 1, or
 * 2 when everything counts as white */
struct target { uchar *px; int w, h, grey; };
extern struct target T;
extern int dirty0, dirty1;		/* rows drawn since the last look */

struct clip {
	int x0, y0, x1, y1;
	struct mask *m;			/* finer than the rectangle, or NULL */
};
struct mask { int ref, x0, y0, x1, y1, stride; uchar bits[]; };

struct paint {
	uchar r, g, b, a;
	uchar mul;			/* a highlighter: Multiply */
	uchar solid;			/* nearest colour, for thin things */
	uchar ready, plain;		/* pat is made; it is one colour */
	uchar pat[16];			/* the 4 x 4 dither: paint_pat() */
	unsigned short seen;		/* see-through: which of these are made */
	uchar over[16][16];		/* the dither for each colour under it */
};

void ra_init(void);
int near16(int r, int g, int b);
int grey_of(int r, int g, int b);
#include "../sxdesk/sxmix.h"		/* pal[], mix() */
const uchar (*ink_mix(int ink))[16];	/* [coverage 0..7][paper] */
extern uchar dith_grey[16][256];	/* for pictures: nearly white is white */
int dith_rgb(int k, int r, int g, int b);	/* k: place in the 4 x 4 dither */
extern uchar cube[65536];		/* its answers + 16: r g b k, 4 bits each; 0 not made */
void paint_set(struct paint *p, int r, int g, int b, int a, int mul);
const uchar *paint_pat(struct paint *p);

/* the outline being built, in 1/256 of a pixel */
void ra_begin(void);
void ra_move(int x, int y);
void ra_line(int x, int y);
void ra_quad(int x1, int y1, int x2, int y2);
void ra_cubic(int x1, int y1, int x2, int y2, int x3, int y3);
void ra_close(void);
/* the same in pixels, for points any distance away */
void ra_moved(double x, double y);
void ra_lined(double x, double y);
void ra_cubicd(double x1, double y1, double x2, double y2, double x3, double y3);
int ra_bounds(int *x0, int *y0, int *x1, int *y1);	/* whole pixels */
void ra_fill(int evenodd, struct paint *pt, const struct clip *c);
struct mask *ra_mask(int evenodd, const struct clip *c);	/* NULL: nothing inside */
void ra_levels(int x0, int y0, int x1, int y1, uchar *out);	/* a letter */
void fill_box(int x0, int y0, int x1, int y1, struct paint *pt, const struct clip *c);
void draw_levels(int x, int y, int w, int h, const uchar *lev, struct paint *pt,
		 const struct clip *c);
void mask_free(struct mask *m);
static inline int mask_bit(const struct mask *m, int x, int y)
{
	return m->bits[(size_t)(y - m->y0) * m->stride + ((x - m->x0) >> 3)] &
	       (0x80 >> ((x - m->x0) & 7));
}

/* ---------- fonts (font.c) ---------- */

struct font;
struct font *font_get(struct ob dict, int num);	/* num: its object, or 0 */
void font_flush(void);
/* the next letter of a string: its glyph, its width / 1000 and whether it
 * is a one-byte space; the number of bytes it took */
int font_next(struct font *f, const uchar *s, const uchar *e, int *gid, double *w, int *space);
int font_vertical(struct font *f);
/* the outline of a glyph through m (font units / em to 1/256 pixel) into
 * the outline being built; 0 when it has none */
int font_outline(struct font *f, int gid, const double m[4], double dx, double dy, double w);
int font_type3(struct font *f, double fm[6], struct ob *res);
struct ob font_proc(struct font *f, int code);
extern const char *font_dir;

/* ---------- a page (page.c) ---------- */

/* draw page pg so that point (0, 0) of its box is at pixel (-x0, -y0) of
 * T, s pixels a point, turned by rot more degrees */
void page_draw(struct doc_page *pg, double s, int rot, int x0, int y0);
void page_size(const struct doc_page *pg, int rot, double *w, double *h);
void page_flush(void);			/* forget pictures and letters */
extern int page_missing;		/* pictures it could not show */
extern int page_part;			/* how far the picture being read is, % */

#endif
