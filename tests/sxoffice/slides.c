/*
 * slides.c - random changes to a presentation, without a window:
 *
 *	slides SEED STEPS [FILE]
 *
 * After every change the presentation must hold together, and Undo and Redo
 * must give it back exactly as it was at that step, though the steps share
 * all that is the same. Slides are drawn now and then. At the end it is saved
 * and read again, in both kinds: the slides, what is written on them and the
 * notes must be the same.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "deck.h"

static unsigned long long state;
static const char *what = "start";
static int step_no;

static int rnd(int n)
{
	state = state * 6364136223846793005ULL + 1442695040888963407ULL;
	return (int)((state >> 33) % (unsigned)n);
}

static void bad(const char *why)
{
	printf("step %d (%s): %s\n", step_no, what, why);
	exit(1);
}

/* ---- all of it as text: two that are the same give the same ---- */

static void put(struct buf *b, const char *f, ...) __attribute__((format(printf, 2, 3)));
static void put(struct buf *b, const char *f, ...)
{
	char t[400];
	va_list ap;

	va_start(ap, f);
	vsnprintf(t, sizeof(t), f, ap);
	va_end(ap);
	buf_add(b, t, strlen(t));
}

static void put_story(struct buf *b, const struct story *t)
{
	int i, k;

	for (i = 0; i < t->n; i++) {
		const struct para *p = t->p[i];

		put(b, " [%d", p->par);
		for (k = 0; k < p->nr; k++)
			put(b, " %d*%d", p->r[k].n, p->r[k].look);
		put(b, ":");
		for (k = 0; k < p->n; k++)
			put(b, "%x,", p->s[k]);
		put(b, "]");
	}
}

static void put_fill(struct buf *b, const struct fill *f)
{
	put(b, " f%d.%d.%d.%x.%x.%d.%d", f->kind, f->round, f->angle, f->a, f->b,
	    f->pict ? f->pict->id : 0, f->clear);
}

static void put_one(struct buf *b, const struct shape *s)
{
	int i;

	/* drawing a table makes its rows as high as the text needs */
	put(b, "  #%d k%d g%d r%d %d,%d %dx%d t%d %d%d a%d l%x.%d.%d.%d%d v%d%d%d%d in%d,%d,%d,%d p%d"
	    " cut%d,%d,%d,%d grp%d %s", s->id, s->kind, s->geo, s->role, s->x, s->y, s->w,
	    s->grid ? 0 : s->h, s->turn, s->fliph, s->flipv, s->adj, s->line, s->wide, s->dash,
	    s->arrow[0], s->arrow[1], s->valign, s->shrink, s->grow, s->nowrap, s->in[0],
	    s->in[1], s->in[2], s->in[3], s->pict ? s->pict->id : 0, s->cut[0], s->cut[1],
	    s->cut[2], s->cut[3], s->group, s->name ? s->name : "");
	put_fill(b, &s->fill);
	put_story(b, &s->t);
	if (s->grid) {
		const struct grid *g = s->grid;

		put(b, " table %dx%d %x %d", g->rows, g->cols, g->line, g->rows_only);
		for (i = 0; i < g->cols; i++)
			put(b, " w%d", g->width[i]);
		for (i = 0; i < g->rows * g->cols; i++) {
			put(b, " (%d.%d %x %d", g->cell[i].cs, g->cell[i].rs, g->cell[i].back,
			    g->cell[i].valign);
			put_story(b, &g->cell[i].t);
			put(b, ")");
		}
	}
	put(b, "\n");
}

static char *whole(void)
{
	struct buf b = { 0 };
	int i, k;

	put(&b, "%dx%d\n", deck.w, deck.h);
	for (i = 0; i < deck.nm; i++) {
		put(&b, "master %d %s", deck.m[i]->id, deck.m[i]->name ? deck.m[i]->name : "");
		put_fill(&b, &deck.m[i]->back);
		put(&b, "\n");
		for (k = 0; k < deck.m[i]->n; k++)
			put_one(&b, deck.m[i]->s[k]);
	}
	for (i = 0; i < deck.n; i++) {
		const struct slide *s = deck.s[i];

		put(&b, "slide %d m%d %d%d %s: %.300s", s->id, s->master, s->bare, s->hidden,
		    s->name ? s->name : "", s->notes ? s->notes : "");
		put_fill(&b, &s->back);
		put(&b, "\n");
		for (k = 0; k < s->n; k++)
			put_one(&b, s->s[k]);
	}
	return b.s;
}

/* only what a file must keep: how it is spelled there may be another way */
static void put_words(struct buf *b, const struct story *t)
{
	int i, k, n = b->n;

	for (i = 0; i < t->n; i++) {
		for (k = 0; k < t->p[i]->n; k++)
			put(b, "%x,", t->p[i]->s[k]);
		if (t->p[i]->n)
			put(b, "/");
	}
	if (b->n != n)
		put(b, "\n");
}

static char *words(void)
{
	struct buf b = { 0 };
	int i, k, j;

	put(&b, "%d slides\n", deck.n);		/* a covered cell isn't kept */
	for (i = 0; i < deck.n; i++) {
		const struct slide *s = deck.s[i];

		put(&b, "slide %d: %s\n", s->hidden, s->notes ? s->notes : "");
		for (k = 0; k < s->n; k++) {
			const struct shape *q = s->s[k];

			put_words(&b, &q->t);
			for (j = 0; q->grid && j < q->grid->rows * q->grid->cols; j++)
				if (q->grid->cell[j].cs)
					put_words(&b, &q->grid->cell[j].t);
		}
	}
	return b.s;
}

static void differ(const char *a, const char *b, const char *why)
{
	int line = 1;
	const char *la = a, *lb = b;

	if (!strcmp(a, b))
		return;
	while (*a && *a == *b) {
		if (*a == '\n') {
			line++;
			la = a + 1;
			lb = b + 1;
		}
		a++;
		b++;
	}
	printf("line %d\n< %.*s\n> %.*s\n", line, (int)strcspn(la, "\n"), la,
	       (int)strcspn(lb, "\n"), lb);
	bad(why);
}

/* ---- does it hold together? ---- */

static void check_shape(const struct shape *s)
{
	int i, r, c;

	if (s->refs < 1)
		bad("a shape without an owner");
	if (s->w < 0 || s->h < 0)
		bad("a shape turned inside out");
	for (i = 0; i < s->t.n; i++)
		if (s->t.p[i]->refs < 1 || !s->t.p[i]->nr)
			bad("a broken paragraph");
	if (!s->grid != (s->kind != SH_TABLE))
		bad("a table without cells");
	for (r = 0; s->grid && r < s->grid->rows; r++)
		for (c = 0; c < s->grid->cols; c++) {
			const struct gcell *q = &GCELL(s->grid, r, c);

			if (q->cs && (r + q->rs > s->grid->rows || c + q->cs > s->grid->cols))
				bad("a cell sticks out");
		}
}

static void check(void)
{
	int i, k, j;

	if (!deck.n || !deck.nm)
		bad("nothing in it");
	for (i = 0; i < deck.n; i++) {
		const struct slide *s = deck.s[i];

		if (s->refs < 1 || s->master < 0 || s->master >= deck.nm)
			bad("a slide without a master");
		for (k = 0; k < s->n; k++) {
			check_shape(s->s[k]);
			for (j = 0; j < k; j++)
				if (s->s[j]->id == s->s[k]->id)
					bad("two shapes with one number");
			if (shape_find(i, s->s[k]->id) != k)
				bad("a shape isn't found");
		}
	}
	for (i = 0; i < deck.nm; i++)
		for (k = 0; k < deck.m[i]->n; k++)
			check_shape(deck.m[i]->s[k]);
}

/* ---- the changes ---- */

static struct pict *some_pict(void)
{
	/* 2 x 2 pixels, a BMP */
	static uchar b[70] = { 'B', 'M', 70, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0,
		2, 0, 0, 0, 2, 0, 0, 0, 1, 0, 24 };

	b[54] = rnd(4) * 60;
	return pict_new(b, sizeof(b));
}

static void some_words(struct para *p)
{
	static const char *const w[] = { "the ", "laptop ", "a ", "writes ", "letters ",
		"quickly, ", "Ünïcödé ", "<&> ", "supercalifragilistic", "\"so\" " };
	int n = 1 + rnd(8);

	while (n--)
		para_add(p, w[rnd(10)], -1, look_at(p, p->n));
}

/* another text, of new paragraphs or of the ones that are there */
static void write_in(struct story *t, int master, int filled)
{
	int n = 1 + rnd(4);

	if (t->n && rnd(3) == 0) {		/* a paragraph less */
		int k = rnd(t->n);

		para_free(t->p[k]);
		memmove(t->p + k, t->p + k + 1, (--t->n - k) * sizeof(*t->p));
		if (t->n)
			return;
	}
	while (n--) {
		struct para *p = rnd(2) ? plain_para(master, filled) :
			holder_para(&deck.m[master]->body, rnd(5));

		some_words(p);
		story_add(t, p);
	}
}

static struct fill some_fill(void)
{
	struct fill f = { .kind = rnd(4), .round = rnd(2), .angle = rnd(360),
		.a = rnd(0x1000000), .b = rnd(0x1000000), .clear = rnd(3) ? 0 : rnd(101) };

	if (f.kind == FL_PICT)
		f.pict = some_pict();
	return f;
}

static struct shape *some_shape(int m)
{
	int kind = rnd(4), i;
	struct shape *q = shape_new(kind);

	q->x = rnd(deck.w);
	q->y = rnd(deck.h);
	q->w = 100 + rnd(6000);
	q->h = 100 + rnd(4000);
	q->turn = rnd(3) ? 0 : rnd(360);
	q->line = rnd(3) ? rnd(0x1000000) : NO_COLOUR;
	q->wide = rnd(4) * 20;
	q->dash = rnd(3);
	if (kind == SH_BOX) {
		q->geo = rnd(G_FREE);
		q->adj = geo_usual(q->geo);
		q->fill = some_fill();
		if (rnd(2))
			write_in(&q->t, m, q->fill.kind != FL_NONE);
	} else if (kind == SH_LINE) {
		q->line = 0;
		q->fliph = rnd(2);
		q->flipv = rnd(2);
		q->arrow[rnd(2)] = 1;
	} else if (kind == SH_PICT) {
		q->pict = some_pict();
	} else {
		q->turn = 0;
		q->grid = grid_new(1 + rnd(5), 1 + rnd(5));
		q->w = 0;
		for (i = 0; i < q->grid->cols; i++)
			q->w += q->grid->width[i] = 500 + rnd(3000);
		for (i = 0; i < q->grid->rows * q->grid->cols; i++) {
			struct para *p = plain_para(m, 0);

			some_words(p);
			story_add(&q->grid->cell[i].t, p);
		}
		q->h = grid_fit(q->grid, 1);
	}
	return q;
}

static void change(void)
{
	int i = rnd(deck.n), n = deck.s[i]->n, k = n ? rnd(n) : -1, m = deck.s[i]->master;
	struct shape *q;

	switch (rnd(20)) {
	case 0:
		what = "a new slide";
		put_slide(rnd(deck.n + 1), layout_make(rnd(NLAYOUT), rnd(deck.nm)));
		return;
	case 1:
		what = "a slide twice";
		put_slide(i + 1, slide_copy(deck.s[i]));
		return;
	case 2:
		what = "a slide less";
		if (deck.n > 1)
			take_slide(i);
		return;
	case 3:
		what = "a slide moved";
		move_slide(i, rnd(deck.n));
		return;
	case 4:
		what = "layout";
		layout_set(i, rnd(NLAYOUT));
		return;
	case 5:
		what = "design";
		if (rnd(3) == 0)
			deck_design(rnd(2) ? i : -1, design_make(rnd(ndesigns)));
		return;
	case 6: {
		struct slide *s = own_slide(i);
		char t[40];

		what = "ground and notes";
		s->back = some_fill();
		if (s->back.kind == FL_NONE)
			s->back.kind = FL_AS_MASTER;
		s->hidden = rnd(4) == 0;
		sprintf(t, "Notes & such %d", rnd(1000));
		free(s->notes);
		s->notes = xstrdup(t);
		return;
	}
	case 7:
		what = "slide size";
		if (rnd(4) == 0)
			deck_size(rnd(2) ? 14400 : 19200, 10800);
		return;
	case 8:
		what = "the master";
		if (deck.m[m]->n && rnd(4) == 0)
			own_master(m)->back = (struct fill){ .kind = FL_PLAIN, .a = rnd(0x1000000) };
		return;
	case 9: case 10: case 11:
		what = "a new shape";
		if (n < 30)
			put_shape(i, rnd(n + 1), some_shape(m));
		return;
	}
	if (k < 0)
		return;
	switch (rnd(8)) {
	case 0:
		what = "a shape less";
		take_shape(i, k);
		return;
	case 1:
		what = "a shape in another order";
		move_shape(i, k, rnd(n));
		return;
	case 2:
		what = "a shape on another slide";
		q = shape_copy(deck.s[i]->s[k]);
		q->id = new_id();
		i = rnd(deck.n);
		put_shape(i, deck.s[i]->n, q);
		return;
	case 3: case 4:
		what = "text";
		q = own_shape(i, k);
		if (q->grid) {
			struct grid *g = own_grid(q);

			write_in(&g->cell[rnd(g->rows * g->cols)].t, m, 0);
			q->h = grid_fit(g, i + 1);
		} else if (q->kind == SH_BOX) {
			write_in(&q->t, m, q->fill.kind != FL_NONE);
			q->scale = 0;
		}
		return;
	case 5:
		what = "a shape's look";
		q = own_shape(i, k);
		if (q->kind == SH_BOX)
			q->fill = some_fill();
		q->line = rnd(0x1000000);
		q->wide = rnd(100);
		return;
	default:
		what = "a shape's place";
		q = own_shape(i, k);
		q->x += rnd(2000) - 1000;
		q->y += rnd(2000) - 1000;
		if (q->kind != SH_TABLE) {
			q->w = rnd(8000);
			q->h = rnd(6000);
			q->turn = rnd(360);
		}
		q->scale = 0;
		return;
	}
}

/* ---- */

static void draw(int i)
{
	static struct surf *s;

	if (s && rnd(8) == 0) {
		surf_free(s);
		s = NULL;
	}
	if (!s)
		s = surf_new(80 + rnd(300), 60 + rnd(200));
	surf_use(s);
	scene_slide(i, rnd(2) ? &surf_brush : &surf_hints);
}

static void saved_and_read(const char *ext, int (*save)(const char *), int (*get)(const char *))
{
	char name[60], *a = words(), *b;

	what = ext;
	snprintf(name, sizeof(name), "/tmp/slides-test-%d.%s", (int)getpid(), ext);
	if (!save(name))
		bad("not saved");
	if (!get(name))
		bad("not read");
	unlink(name);
	check();
	b = words();
	differ(a, b, "not what was saved");
	free(a);
	free(b);
}

#define KEEP 5000

int main(int argc, char **argv)
{
	static char *then[KEEP];	/* the presentation at each step */
	int seed = argc > 1 ? atoi(argv[1]) : 1, steps = argc > 2 ? atoi(argv[2]) : 500;
	int at = 0, n = 0, i, undone = 0;

	state = seed * 7919ULL + 3;
	for (i = 0; i < 5; i++)
		rnd(2);
	pict_through = 1;
	if (argc > 3) {
		if (!odp_read(argv[3]) && !pptx_read(argv[3])) {
			printf("can't read %s\n", argv[3]);
			return 1;
		}
	} else {
		deck_new();
		deck_add_master(design_make(rnd(ndesigns)));
		deck_add(layout_make(LY_TITLE, 0));
	}
	deck_saved();
	check();
	then[0] = whole();
	for (step_no = 1; step_no <= steps; step_no++) {
		if (rnd(5) == 0) {		/* some steps back and on again */
			int redo = rnd(3) == 0, k = 1 + rnd(6);
			char *w;

			what = redo ? "redo" : "undo";
			while (k--) {
				int could = deck_can_undo(redo);

				if (could != deck_undo(redo))
					bad("could and couldn't");
				if (!could) {
					if (redo ? at != n : at && n - at < 40)
						bad("nothing to go back to");
					break;
				}
				at += redo ? 1 : -1;
				if (at < 0 || at > n)
					bad("too many steps");
				w = whole();
				differ(then[at], w, "not what it was");
				free(w);
				undone++;
			}
		} else {
			deck_step(0);
			change();
			for (i = at + 1; i <= n; i++)
				free(then[i]);
			if (++at == KEEP)
				break;
			then[at] = whole();
			n = at;
		}
		check();
		if (rnd(3) == 0) {
			char *w;

			draw(rnd(deck.n));
			w = whole();
			differ(then[at], w, "drawing changed it");
			free(w);
		}
	}
	saved_and_read("odp", odp_write, odp_read);
	saved_and_read("pptx", pptx_write, pptx_read);
	printf("seed %d: %d changes, %d taken back, %d slides: all right\n",
	       seed, steps, undone, deck.n);
	return 0;
}
