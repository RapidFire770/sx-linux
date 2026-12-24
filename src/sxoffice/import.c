/*
 * import.c - what the readers of .odt and .docx files share, see import.h.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "import.h"

struct buf lost;

void lose(const char *what)
{
	if (lost.s && strstr(lost.s, what))
		return;
	if (lost.n)
		buf_add(&lost, ", ", 2);
	buf_add(&lost, what, -1);
}

/* ---------- styles ---------- */

struct rough *roughs;
struct rough defaults;

struct rough *rough_new(int kind, const char *name)
{
	struct rough *r = xalloc(sizeof(*r));

	r->kind = kind;
	r->name = xstrdup(name ? name : "");
	r->num = -1;
	r->back = NO_COLOUR;
	r->border = -1;
	r->next = roughs;
	return roughs = r;
}

struct rough *rough_find(int kind, const char *name, int own)
{
	struct rough *r;

	if (!name)
		return NULL;
	for (r = roughs; r; r = r->next)
		if (r->kind == kind && (own == 2 || r->own == own) && !strcmp(r->name, name))
			return r;
	return NULL;
}

void roughs_free(void)
{
	struct rough *r;
	struct levels *l;

	while ((r = roughs)) {
		roughs = r->next;
		free(r->name);
		free(r->shown);
		free(r->parent);
		free(r->list);
		free(r->follow);
		free(r);
	}
	while ((l = all_levels)) {
		all_levels = l->next;
		free(l->name);
		free(l);
	}
	memset(&defaults, 0, sizeof(defaults));
}

static const struct rough *parent_of(const struct rough *r)
{
	const struct rough *p = r->parent ? rough_find(r->kind, r->parent, 0) : NULL;

	return p == r ? NULL : p;
}

static void look_one(const struct rough *r, struct look *l)
{
	int size = l->size;

	if (r->lmask & L_FONT) l->font = r->l.font;
	if (r->lmask & L_SIZE) l->size = r->l.size;
	if (r->percent) l->size = size * r->percent / 100;
	if (r->lmask & L_BOLD) l->bold = r->l.bold;
	if (r->lmask & L_ITALIC) l->italic = r->l.italic;
	if (r->lmask & L_UNDER) l->under = r->l.under;
	if (r->lmask & L_STRIKE) l->strike = r->l.strike;
	if (r->lmask & L_SCRIPT) l->script = r->l.script;
	if (r->lmask & L_COLOUR) l->colour = r->l.colour;
	if (r->lmask & L_BACK) l->back = r->l.back;
}

static void par_one(const struct rough *r, struct par *p)
{
	int m = r->pmask, i, k;

	if (m & P_ALIGN) p->align = r->p.align;
	if (m & P_BREAK) p->brk = r->p.brk;
	if (m & P_KEEP) p->keep = r->p.keep;
	if (m & P_LEFT) p->left = r->p.left;
	if (m & P_RIGHT) p->right = r->p.right;
	if (m & P_FIRST) p->first = r->p.first;
	if (m & P_BEFORE) p->before = r->p.before;
	if (m & P_AFTER) p->after = r->p.after;
	if (m & P_LINE) p->line = r->p.line;
	if (m & P_BACK) p->back = r->p.back;
	if (m & P_RULE) p->rule = r->p.rule;
	if (m & P_TIGHT) p->tight = r->p.tight;
	if (m & P_TABS)			/* they add up; kind 9 takes one away */
		for (i = 0; i < r->p.ntab; i++) {
			for (k = 0; k < p->ntab && p->tab[k] != r->p.tab[i]; k++)
				;
			if (r->p.tabkind[i] == 9) {
				if (k < p->ntab) {
					p->ntab--;
					for (; k < p->ntab; k++) {
						p->tab[k] = p->tab[k + 1];
						p->tabkind[k] = p->tabkind[k + 1];
						p->lead[k] = p->lead[k + 1];
					}
					p->tab[k] = p->tabkind[k] = p->lead[k] = 0;
				}
				continue;
			}
			if (k == NTABS)
				continue;
			if (k == p->ntab)
				p->ntab++;
			p->tab[k] = r->p.tab[i];
			p->tabkind[k] = r->p.tabkind[i];
			p->lead[k] = r->p.lead[i];
		}
}

static void look_deep(const struct rough *r, struct look *l, int deep)
{
	const struct rough *p;

	if (deep < 20 && (p = parent_of(r)))
		look_deep(p, l, deep + 1);
	look_one(r, l);
}

static void par_deep(const struct rough *r, struct par *w, int deep)
{
	const struct rough *p;

	if (deep < 20 && (p = parent_of(r)))
		par_deep(p, w, deep + 1);
	par_one(r, w);
}

void rough_look(const struct rough *r, struct look *l) { if (r) look_deep(r, l, 0); }
void rough_par(const struct rough *r, struct par *p) { if (r) par_deep(r, p, 0); }

int rough_style(struct rough *r)
{
	static const struct { const char *theirs; int ours; } same[] = {
		{ "Standard", S_NORMAL }, { "Normal", S_NORMAL },
		{ "Default Paragraph Style", S_NORMAL },
		{ "Quotations", S_QUOTE }, { "Preformatted Text", S_CODE },
		{ "HTML Preformatted", S_CODE }, { "HTML_20_Preformatted", S_CODE },
	};
	const char *name;
	struct style *s;
	struct rough *f;
	int i = -1;
	unsigned k;

	if (!r)
		return S_NORMAL;
	if (r->done)
		return r->done - 1;
	name = r->shown ? r->shown : r->name;
	for (k = 0; k < sizeof(same) / sizeof(same[0]) && i < 0; k++)
		if (!strcasecmp(name, same[k].theirs) || !strcasecmp(r->name, same[k].theirs))
			i = same[k].ours;
	if (i < 0) {
		i = style_id(name);
		if (i >= NSTYLES) {
			free(styles[i].id);
			styles[i].id = xstrdup(r->name);
			styles[i].name[0] = upper((uchar)styles[i].name[0]) & 255;
		}
	}
	r->done = i + 1;
	s = &styles[i];
	s->l = (struct look){ .font = font_id(family_name[F_SERIF]), .size = 24,
			      .colour = NO_COLOUR, .back = NO_COLOUR };
	s->p = (struct par){ .line = 100, .back = NO_COLOUR };
	look_one(&defaults, &s->l);
	par_one(&defaults, &s->p);
	rough_look(r, &s->l);
	rough_par(r, &s->p);
	s->p.style = i;
	s->head = r->head;
	s->next = i;
	f = r->follow ? rough_find('p', r->follow, 0) : NULL;
	if (f && f != r)
		s->next = rough_style(f);
	return i;
}

/* ---------- lists ---------- */

struct levels *all_levels;

struct levels *levels_new(const char *name, int id)
{
	struct levels *l = xalloc(sizeof(*l));

	l->name = xstrdup(name ? name : "");
	l->id = id;
	l->next = all_levels;
	return all_levels = l;
}

struct levels *levels_find(const char *name, int id)
{
	struct levels *l;

	for (l = all_levels; l; l = l->next)
		if (name ? !strcmp(l->name, name) : l->id == id)
			return l;
	return NULL;
}

int bullet_of(int c)
{
	switch (c) {
	case 0x25E6: case 0x25CB: case 'o': case 0x26AC: case 0x274D:
		return 1;
	case 0x25AA: case 0x25A0: case 0xF0A7: case 0x25FC: case 0x25FE: case 0x2756:
		return 2;
	case '-': case 0x2013: case 0x2014: case 0x2212:
		return 3;
	case 0x2713: case 0x2714: case 0xF0FC: case 0x2611:
		return 4;
	case 0x2794: case 0x27A2: case 0x2192: case 0xF0D8: case 0x25BA:
		return 5;
	}
	return 0;
}

int number_of(const char *f, const char *after, int levels)
{
	int n = 0;

	if (levels > 1 || (levels && (!after || !*after) && f &&
			   (!strcmp(f, "1") || !strcmp(f, "decimal"))))
		return FMT_ALL + (after && *after == '.');

	if (f && (!strcmp(f, "a") || !strcmp(f, "lowerLetter")))
		n = 2;
	else if (f && (!strcmp(f, "A") || !strcmp(f, "upperLetter")))
		n = 4;
	else if (f && (!strcmp(f, "i") || !strcmp(f, "lowerRoman")))
		n = 6;
	else if (f && (!strcmp(f, "I") || !strcmp(f, "upperRoman")))
		n = 8;
	return n + (after && strchr(after, ')') != NULL);
}

/* ---------- putting it together ---------- */

/* Footnotes become numbered paragraphs at the document's end: those are
 * kept here until the text is all there. */
static struct para **notes;
static int nnotes, cnotes, note_no, note_new;

struct place at;

struct para *add_para(const struct par *w, const struct look *l)
{
	struct par p = *w;
	struct para *q;

	if (at.brk && !at.tbl)
		p.brk = 1;
	if (!at.tbl)
		at.brk = 0;
	q = para_new(par_id(&p), look_id(l));
	q->tbl = at.tbl;
	q->row = at.row;
	q->col = at.col;
	if (at.story != NOTES) {
		doc_add(at.story, q);
		return q;
	}
	GROW(notes, nnotes, cnotes);
	notes[nnotes++] = q;
	if (note_new) {
		char t[20];

		snprintf(t, sizeof(t), "%d. ", note_no);
		para_add(q, t, -1, -1);
	}
	note_new = 0;
	return q;
}

void table_begin(int cols, struct place *was)
{
	struct table *t = table_new(1, cols < 1 ? 1 : cols > 60 ? 60 : cols);
	struct story *s = &story[at.story];

	*was = at;
	t->rows = 0;
	t->border = 0;
	/* two tables in a row would be one */
	if (s->n && s->p[s->n - 1]->tbl)
		add_para(&styles[0].p, &styles[0].l);
	at.tbl = table_add(t);
	at.row = -1;
	at.col = 0;
}

void table_row(void)
{
	struct table *t = tables[at.tbl];
	int c;

	t->rows++;
	at.row = t->rows - 1;
	at.col = 0;
	t->cell = xrealloc(t->cell, t->rows * t->cols * sizeof(struct cell));
	t->least = xrealloc(t->least, t->rows * sizeof(int));
	t->least[at.row] = 0;
	/* covered until a cell comes for it */
	for (c = 0; c < t->cols; c++)
		CELL(t, at.row, c) = (struct cell){ 0, 1, 0, 0, NO_COLOUR };
}

void table_end(struct place *was)
{
	struct table *t = tables[at.tbl];
	int r, c, i, k, sum = 0, none = 0;

	at.story = was->story;
	at.tbl = was->tbl;
	at.row = was->row;
	at.col = was->col;
	if (!t->rows) {
		t->rows = 1;
		return;			/* nobody is in it */
	}
	/* what is covered by nothing becomes a cell; what reaches too far is cut */
	for (r = 0; r < t->rows; r++)
		for (c = 0; c < t->cols; c++) {
			struct cell *q = &CELL(t, r, c);

			if (q->cs > t->cols - c)
				q->cs = t->cols - c;
			if (q->rs > t->rows - r)
				q->rs = t->rows - r;
			if (q->cs)
				continue;
			for (i = 0, k = 0; i <= r && !k; i++) {
				int j;

				for (j = 0; j <= c && !k; j++) {
					struct cell *o = &CELL(t, i, j);

					k = o->cs && i + o->rs > r && j + o->cs > c;
				}
			}
			if (!k)
				*q = (struct cell){ 1, 1, 0, 0, NO_COLOUR };
		}
	for (c = 0; c < t->cols; c++) {
		sum += t->width[c];
		none += !t->width[c];
	}
	for (c = 0; c < t->cols; c++)
		if (!t->width[c]) {
			int left = page.w - page.left - page.right - sum;

			t->width[c] = left > 300 * none ? left / none : 1000;
		}
}

/* ---------- footnotes ---------- */


void note_begin(struct para *in, int look, struct place *was)
{
	struct look l = looks[look];
	char t[20];

	*was = at;
	l.script = 1;
	l.obj = 0;
	snprintf(t, sizeof(t), "%d", ++note_no);
	para_add(in, t, -1, look_id(&l));
	at = (struct place){ NOTES, 0, 0, 0, 0 };
	note_new = 1;
}

void note_end(struct place *was)
{
	at = *was;
	note_new = 0;
}

void notes_put(void)
{
	struct par p = styles[0].p;
	struct para *q;
	int i;

	if (nnotes) {
		lose("the notes at the foot of the page, which are at the end now");
		p.rule = 1;
		doc_add(BODY, para_new(par_id(&p), look_id(&styles[0].l)));
	}
	for (i = 0; i < nnotes; i++) {
		q = notes[i];
		doc_add(BODY, q);
	}
	free(notes);
	notes = NULL;
	nnotes = cnotes = note_no = 0;
}

/* ---------- small things ---------- */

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

int look_unlike(const struct look *a, const struct look *b)
{
	return (a->font != b->font ? L_FONT : 0) | (a->size != b->size ? L_SIZE : 0) |
		(a->bold != b->bold ? L_BOLD : 0) | (a->italic != b->italic ? L_ITALIC : 0) |
		(a->under != b->under ? L_UNDER : 0) | (a->strike != b->strike ? L_STRIKE : 0) |
		(a->script != b->script ? L_SCRIPT : 0) |
		(a->colour != b->colour ? L_COLOUR : 0) | (a->back != b->back ? L_BACK : 0);
}

int par_unlike(const struct par *a, const struct par *b)
{
	return (a->align != b->align ? P_ALIGN : 0) | (a->brk != b->brk ? P_BREAK : 0) |
		(a->keep != b->keep ? P_KEEP : 0) | (a->left != b->left ? P_LEFT : 0) |
		(a->right != b->right ? P_RIGHT : 0) | (a->first != b->first ? P_FIRST : 0) |
		(a->before != b->before ? P_BEFORE : 0) | (a->after != b->after ? P_AFTER : 0) |
		(a->line != b->line ? P_LINE : 0) | (a->back != b->back ? P_BACK : 0) |
		(a->rule != b->rule ? P_RULE : 0) | (a->tight != b->tight ? P_TIGHT : 0) |
		(a->ntab != b->ntab || memcmp(a->tab, b->tab, sizeof(a->tab)) ||
		 memcmp(a->tabkind, b->tabkind, sizeof(a->tabkind)) ||
		 memcmp(a->lead, b->lead, sizeof(a->lead)) ? P_TABS : 0);
}

struct pict **picts_used(int *n)
{
	struct pict **o = xalloc((nobjs + 1) * sizeof(*o));
	int st, i, k, j;

	*n = 0;
	for (st = 0; st < NSTORY; st++)
		for (i = 0; i < story[st].n; i++)
			for (k = 0; k < story[st].p[i]->nr; k++) {
				int id = looks[story[st].p[i]->r[k].look].obj;

				if (!id || !story[st].p[i]->r[k].n || objs[id].kind != O_PICT)
					continue;
				for (j = 0; j < *n && o[j] != objs[id].pict; j++)
					;
				if (j == *n)
					o[(*n)++] = objs[id].pict;
			}
	return o;
}
