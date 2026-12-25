/*
 * odf.h - text in LibreOffice's files (odf.c), for documents and slides.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef ODF_H
#define ODF_H

#include <string.h>
#include "import.h"

static inline const char *att(struct xml *x, const char *n)
{
	return xml_att(x, n);
}

static inline int is(const char *a, const char *b)
{
	return a && !strcmp(a, b);
}

/* ---- reading ---- */

extern struct zip *odf_zip;		/* the file that is read */
int odf_begin(const char *path);	/* 0: it isn't one */
void odf_end(void);
extern int odf_tabs_from_text;		/* tab stops count from the margin */
/* what odt.c doesn't know: an element in a style of a shape or a page ('G',
 * 'S' for presentation, 'D'), and one beside the styles */
extern void (*odf_more)(struct xml *x, struct rough *r);
extern void (*odf_ground)(struct xml *x);
/* how text looks before its style says something; NULL: as the named style */
extern void (*odf_base)(int level, struct par *p, struct look *l);
/* what stands among paragraphs and isn't one: 1 when it has read it */
extern int (*odf_inside)(struct xml *x);
extern struct levels *odf_usual;	/* for lists that say nothing; may be NULL */

void odf_font(struct xml *x);		/* a style:font-face */
void odf_styles(struct xml *x, int own);	/* to the end of what is open */
/* paragraphs, lists and tables, up to the end of what is open, to the story
 * that at says */
void odf_blocks(struct xml *x);
struct pict *odf_picture(struct xml *x);	/* what its xlink:href has, or NULL */

/* ---- writing ---- */

#define ODF_NAMES \
	" xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\"" \
	" xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\"" \
	" xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\"" \
	" xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\"" \
	" xmlns:draw=\"urn:oasis:names:tc:opendocument:xmlns:drawing:1.0\"" \
	" xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\"" \
	" xmlns:xlink=\"http://www.w3.org/1999/xlink\"" \
	" xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\"" \
	" xmlns:presentation=\"urn:oasis:names:tc:opendocument:xmlns:presentation:1.0\"" \
	" office:version=\"1.3\">"

void odf_part(const char *name);	/* the next XML file in it */
void odf_len(const char *name, int twips);
void odf_fonts(void);
void odf_look(const struct look *l, int mask);
void odf_par(const struct par *p, int mask);
const char *odf_style_name(int i);
/* whether these numbers come for the first time since odf_none() */
int odf_new(unsigned a, unsigned b, unsigned c);
void odf_none(void);
void odf_text_styles(const struct story *s);
void odf_lists(const struct story *s);
void odf_paras(const struct story *s, int a, int b);	/* a to b - 1 */
extern int odf_slides;			/* it is a presentation */
extern int odf_list;			/* then: another number for each story */
const char *odf_mime(const char *type);

#endif
