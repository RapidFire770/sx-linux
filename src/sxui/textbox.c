/*
 * textbox.c - many lines of text, wrapped at the box's width, with
 * selecting, the clipboard, and undo.
 *
 * The text is one piece of memory. line[] says where each row on the screen
 * starts; after a change only the rows from the one before it are wrapped
 * again, up to the first that starts where a row started before: typing in
 * the middle of a long text costs a line or two of work.
 *
 * Inside, the text is always UTF-8 (Latin-1 is turned into it), so that a
 * letter never has two forms in one text.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>

#include "ui.h"

#define PAD		3
#define TAB_W		32
#define MAXSTEPS	200
#define MAXKEPT		65536		/* bytes of old text for Undo */

/* a change: len bytes at at are new, and these were there before. Going
 * back swaps the two, so the same step also goes forward again. */
struct step {
	int at, len, oldlen;
	char *old;
};

struct tbox {
	char *t;
	int n, cap;
	int *line, lines, lcap;
	int cur, anc;			/* the cursor; where a selection began */
	int goal;			/* the x that Up and Down keep, or -1 */
	int top;
	struct bar bar;
	int wide, font;			/* what it is wrapped for */
	int all, drawn_top;
	int d0, d1;			/* rows to draw: d0 up to d1 */
	int dragging;
	int keys;			/* drawn as the thing the keys go to */
	struct step step[MAXSTEPS];
	int steps, now, kept;		/* now: steps that are done */
	int run;			/* typing goes on in the last step */
	int appending;
};
#define T(w)	((struct tbox *)(w)->more)

/* ---- places in the text ---- */

static int row_h(struct ui *w)
{
	return ui__font_h(w->font) + 1;
}

static int in_sight(struct ui *w)
{
	int n = (w->size[Y] - 4 - 2) / row_h(w);

	return n < 1 ? 1 : n;
}

/* x after the letter at *i, which goes to the next */
static inline int past(const unsigned char *wd, const char *t, int *i, int x)
{
	unsigned char c = t[*i];

	if (c == '\t') {
		(*i)++;
		return (x / TAB_W + 1) * TAB_W;
	}
	if (c < 0x80) {
		(*i)++;
		return x + wd[c];
	}
	return x + wd[ui__letter(t, i, 1)];
}

/* where the row after the one at p starts, or -1 */
static int wrap(struct ui *w, const unsigned char *wd, int p)
{
	struct tbox *b = T(w);
	int i = p, k, x = 0, space = -1;

	while (i < b->n) {
		if (b->t[i] == '\n')
			return i + 1;
		k = i;
		x = past(wd, b->t, &k, x);
		if (x > b->wide && i > p) {
			if (b->t[i] == ' ')	/* hangs over the edge */
				return k;
			return space > p ? space : i;
		}
		if (b->t[i] == ' ' || b->t[i] == '\t')
			space = k;
		i = k;
	}
	return -1;
}

static int row_of(struct tbox *b, int p)
{
	int lo = 0, hi = b->lines - 1;

	while (lo < hi) {
		int m = (lo + hi + 1) / 2;

		if (b->line[m] <= p)
			lo = m;
		else
			hi = m - 1;
	}
	return lo;
}

/* the end of row r: before its \n, or before the letter that wraps */
static int row_end(struct tbox *b, int r)
{
	int e = r + 1 < b->lines ? b->line[r + 1] : b->n;

	return e > b->line[r] && b->t[e - 1] == '\n' ? e - 1 : e;
}

static int x_of(struct ui *w, int p)
{
	struct tbox *b = T(w);
	const unsigned char *wd = ui__widths(w->font);
	int i = b->line[row_of(b, p)], x = 0;

	while (i < p)
		x = past(wd, b->t, &i, x);
	return x;
}

/* the place in row r nearest to x */
static int at_x(struct ui *w, int r, int x)
{
	struct tbox *b = T(w);
	const unsigned char *wd = ui__widths(w->font);
	int i, k, a = 0, c, e;

	if (r < 0)
		return 0;
	if (r >= b->lines)
		return b->n;
	e = row_end(b, r);
	for (i = b->line[r]; i < e; i = k, a = c) {
		k = i;
		c = past(wd, b->t, &k, a);
		if (x < (a + c) / 2)
			return i;
	}
	/* the end of a wrapped row is the start of the next */
	if (r + 1 < b->lines && e == b->line[r + 1])
		e = ui__before(b->t, e);
	return e;
}

/* ---- what has to be drawn ---- */

static void mark_rows(struct tbox *b, int p, int q)
{
	int a = row_of(b, p < q ? p : q), e = row_of(b, p < q ? q : p) + 1;

	if (b->d0 >= b->d1) {
		b->d0 = a;
		b->d1 = e;
	} else {
		b->d0 = a < b->d0 ? a : b->d0;
		b->d1 = e > b->d1 ? e : b->d1;
	}
}

static void mark(struct ui *w, int p, int q)
{
	mark_rows(T(w), p, q);
	ui__dirty(w);
}

static void set_bar(struct ui *w)
{
	struct tbox *b = T(w);
	int rows = in_sight(w);

	b->bar.dir = Y;
	b->bar.x = w->at[X] + w->size[X] - 2 - BAR_W;
	b->bar.y = w->at[Y] + 2;
	b->bar.len = w->size[Y] - 4;
	b->bar.all = b->lines;
	b->bar.page = rows;
	b->bar.step = 1;
	if (b->top > b->lines - rows)
		b->top = b->lines - rows;
	if (b->top < 0)
		b->top = 0;
	b->bar.pos = b->top;
}

static void show_cursor(struct ui *w)
{
	struct tbox *b = T(w);
	int r = row_of(b, b->cur), rows = in_sight(w);

	if (r < b->top)
		b->top = r;
	if (r >= b->top + rows)
		b->top = r - rows + 1;
	set_bar(w);
	ui__dirty(w);
}

/* ---- wrapping ---- */

static void room_for_rows(struct tbox *b, int n)
{
	if (n <= b->lcap)
		return;
	b->lcap = n + n / 2 + 32;
	b->line = realloc(b->line, b->lcap * sizeof(*b->line));
	if (!b->line)
		b->line = ui__alloc(b->lcap * sizeof(*b->line));	/* ends it */
}

static void wrap_all(struct ui *w)
{
	struct tbox *b = T(w);
	const unsigned char *wd = ui__widths(w->font);
	int p = 0;

	b->lines = 0;
	do {
		room_for_rows(b, b->lines + 1);
		b->line[b->lines++] = p;
		p = wrap(w, wd, p);
	} while (p >= 0);
	b->all = 1;
	ui__dirty(w);
}

/* what was between a and e is n bytes now */
static void wrap_again(struct ui *w, int a, int e, int n)
{
	struct tbox *b = T(w);
	const unsigned char *wd = ui__widths(w->font);
	int d = n - (e - a), first = row_of(b, a), k, p, fresh = 0, cap = 0, i;
	int *neu = NULL, more;

	/* a word may go back to the row before, unless a \n ends that */
	if (first > 0 && b->t[b->line[first] - 1] != '\n')
		first--;
	k = first + 1;
	for (p = wrap(w, wd, b->line[first]); p >= 0; p = wrap(w, wd, p)) {
		while (k < b->lines && (b->line[k] < e || b->line[k] + d < p))
			k++;
		if (p >= a + n && k < b->lines && b->line[k] + d == p)
			break;
		if (fresh == cap) {
			cap = cap * 2 + 32;
			neu = realloc(neu, cap * sizeof(*neu));
			if (!neu)
				neu = ui__alloc(cap * sizeof(*neu));
		}
		neu[fresh++] = p;
	}
	if (p < 0)
		k = b->lines;
	/* the rows first + 1 up to k are fresh ones now */
	more = fresh - (k - first - 1);
	room_for_rows(b, b->lines + more);
	memmove(b->line + k + more, b->line + k, (b->lines - k) * sizeof(*b->line));
	if (fresh)
		memcpy(b->line + first + 1, neu, fresh * sizeof(*neu));
	free(neu);
	b->lines += more;
	for (i = first + 1 + fresh; i < b->lines; i++)
		b->line[i] += d;
	i = more ? b->lines + abs(more) : first + 1 + fresh;
	if (b->d0 >= b->d1) {
		b->d0 = first;
		b->d1 = i;
	} else {
		b->d0 = first < b->d0 ? first : b->d0;
		b->d1 = i > b->d1 ? i : b->d1;
	}
	ui__dirty(w);
}

/* ---- changing the text ---- */

/* n bytes of s go in for what is between a and e */
static void splice(struct ui *w, int a, int e, const char *s, int n)
{
	struct tbox *b = T(w);
	int len = b->n - (e - a) + n;

	if (len + 1 > b->cap) {
		int cap = len + len / 4 + 256;
		char *t = ui__alloc(cap);

		if (b->n)
			memcpy(t, b->t, b->n);
		free(b->t);
		b->t = t;
		b->cap = cap;
	}
	memmove(b->t + a + n, b->t + e, b->n - e);
	memcpy(b->t + a, s, n);
	b->n = len;
	b->t[len] = 0;
	if (b->wide)
		wrap_again(w, a, e, n);
}

static void drop_step(struct tbox *b, int i)
{
	b->kept -= b->step[i].oldlen;
	free(b->step[i].old);
	memmove(b->step + i, b->step + i + 1, (--b->steps - i) * sizeof(b->step[0]));
	if (b->now > i)
		b->now--;
}

/* remember what is about to go, for Undo */
static void remember(struct ui *w, int a, int e, int n, int typed)
{
	struct tbox *b = T(w);
	struct step *s;

	while (b->steps > b->now)
		drop_step(b, b->steps - 1);
	/* letters typed one after the other are one step */
	if (typed && b->run && b->now) {
		s = &b->step[b->now - 1];
		if (a == e && s->at + s->len == a) {
			s->len += n;
			return;
		}
	}
	while (b->steps && (b->steps == MAXSTEPS || b->kept + e - a > MAXKEPT))
		drop_step(b, 0);
	s = &b->step[b->steps++];
	b->now = b->steps;
	s->at = a;
	s->len = n;
	s->oldlen = e - a;
	s->old = ui__alloc(e - a + 1);
	memcpy(s->old, b->t + a, e - a);
	b->kept += e - a;
}

/* go over step i: back or forward */
static void swap(struct ui *w, int i)
{
	struct tbox *b = T(w);
	struct step *s = &b->step[i];
	char *neu = ui__alloc(s->len + 1);
	int len = s->len;

	memcpy(neu, b->t + s->at, len);
	splice(w, s->at, s->at + len, s->old, s->oldlen);
	b->kept += len - s->oldlen;
	free(s->old);
	s->old = neu;
	s->len = s->oldlen;
	s->oldlen = len;
	b->cur = b->anc = s->at + s->len;
}

/* what the user types, deletes or pastes */
static void put(struct ui *w, const char *s, int n, int typed)
{
	struct tbox *b = T(w);
	int a = b->anc < b->cur ? b->anc : b->cur, e = b->anc < b->cur ? b->cur : b->anc;

	if (w->readonly || (a == e && !n))
		return;
	remember(w, a, e, n, typed);
	b->run = typed && s[0] != ' ' && s[0] != '\n';
	splice(w, a, e, s, n);
	b->cur = b->anc = a + n;
	b->goal = -1;
	show_cursor(w);
	ui__change(w);
}

/* a copy of s as UTF-8 without \r */
static char *clean(const char *s, int *n)
{
	int len = strlen(s), i, k = 0, u = ui__is_utf8(s, len);
	char *t = ui__alloc(2 * len + 1);

	for (i = 0; i < len; i++) {
		unsigned char c = s[i];

		if (c == '\r')
			continue;
		if (c >= 0x80 && !u) {
			t[k++] = 0xC0 | c >> 6;
			t[k++] = 0x80 | (c & 0x3F);
		} else {
			t[k++] = c;
		}
	}
	*n = k;
	return t;
}

static int box_edit(struct ui *w, int what)
{
	struct tbox *b = T(w);
	int a = b->anc < b->cur ? b->anc : b->cur, e = b->anc < b->cur ? b->cur : b->anc, n;
	char *s, *t;

	switch (what) {
	case EDIT_ALL:
		b->anc = 0;
		b->cur = b->n;
		mark(w, 0, b->n);
		return 1;
	case EDIT_CUT:
	case EDIT_COPY:
		if (a < e && SxClipPutText(b->t + a, e - a) == 0 && what == EDIT_CUT)
			put(w, "", 0, 0);
		return 1;
	case EDIT_PASTE:
		s = w->readonly ? NULL : SxClipText(1L << 20);
		if (s) {
			t = clean(s, &n);
			put(w, t, n, 0);
			free(t);
		}
		free(s);
		return 1;
	case EDIT_UNDO:
	case EDIT_REDO:
		if (w->readonly || (what == EDIT_UNDO ? !b->now : b->now == b->steps))
			return 1;
		mark(w, a, e);
		swap(w, what == EDIT_UNDO ? --b->now : b->now++);
		b->run = 0;
		b->goal = -1;
		show_cursor(w);
		ui__change(w);
		return 1;
	}
	return 0;
}

/* ---- keys ---- */

static int is_word(struct tbox *b, int i)
{
	unsigned char c = b->t[i];

	return c >= 0x80 || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') ||
		c == '_';
}

static void move_to(struct ui *w, int p, int shift)
{
	struct tbox *b = T(w);

	mark(w, b->cur, p);
	if (!shift) {
		if (b->anc != b->cur)
			mark(w, b->anc, b->cur);
		b->anc = p;
	}
	b->cur = p;
	b->run = 0;
	show_cursor(w);
}

static int box_key(struct ui *w, int key, int keys)
{
	struct tbox *b = T(w);
	int shift = keys & UI_SHIFT, ctrl = keys & UI_CTRL, to = b->cur, r, x;
	int a = b->anc < b->cur ? b->anc : b->cur, e = b->anc < b->cur ? b->cur : b->anc;
	int rows = in_sight(w);
	char c[2] = { 0, 0 };

	switch (key) {
	case UI_KEY_UP:
	case UI_KEY_DOWN:
	case UI_KEY_PAGEUP:
	case UI_KEY_PAGEDOWN:
		r = row_of(b, b->cur);
		x = b->goal >= 0 ? b->goal : x_of(w, b->cur);
		r += key == UI_KEY_UP ? -1 : key == UI_KEY_DOWN ? 1 :
			key == UI_KEY_PAGEUP ? -rows : rows;
		if (key == UI_KEY_PAGEUP || key == UI_KEY_PAGEDOWN)
			b->top += key == UI_KEY_PAGEUP ? -rows : rows;
		if (r < 0)
			r = 0;
		if (r >= b->lines)
			r = b->lines - 1;
		move_to(w, at_x(w, r, x), shift);
		b->goal = x;
		return 1;
	case UI_KEY_LEFT:
		if (a < e && !shift) {
			to = a;
		} else if (ctrl) {
			while (to > 0 && !is_word(b, to - 1))
				to--;
			while (to > 0 && is_word(b, to - 1))
				to--;
		} else {
			to = ui__before(b->t, to);
		}
		break;
	case UI_KEY_RIGHT:
		if (a < e && !shift) {
			to = e;
		} else if (ctrl) {
			while (to < b->n && is_word(b, to))
				to++;
			while (to < b->n && !is_word(b, to))
				to++;
		} else {
			to = ui__after(b->t, to);
		}
		break;
	case UI_KEY_HOME:
		to = ctrl ? 0 : b->line[row_of(b, to)];
		break;
	case UI_KEY_END:
		to = ctrl ? b->n : at_x(w, row_of(b, to), 1 << 20);
		break;
	case 1:
		return box_edit(w, EDIT_ALL);
	case 3:
		return box_edit(w, EDIT_COPY);
	case 22:
		return box_edit(w, EDIT_PASTE);
	case 24:
		return box_edit(w, EDIT_CUT);
	case 25:
		return box_edit(w, EDIT_REDO);
	case 26:
		return box_edit(w, shift ? EDIT_REDO : EDIT_UNDO);
	case UI_KEY_BACKSPACE:
	case UI_KEY_DELETE:
	case 127:
		if (w->readonly)
			return 1;
		if (a == e) {
			if (key == UI_KEY_BACKSPACE)
				b->anc = ui__before(b->t, b->cur);
			else
				b->anc = ui__after(b->t, b->cur);
		}
		put(w, "", 0, 0);
		return 1;
	case UI_KEY_TAB:
		/* otherwise it goes to the next thing in the window */
		if (keys || w->readonly || !ui__alone(w))
			return 0;
		put(w, "\t", 1, 1);
		return 1;
	case UI_KEY_ENTER:
		if (w->readonly)
			return 0;
		put(w, "\n", 1, 1);
		return 1;
	default:
		if (key < ' ' || key > 255 || ctrl || w->readonly)
			return 0;
		c[0] = key;
		if (key < 128) {
			put(w, c, 1, 1);
		} else {
			char *t = clean(c, &r);

			put(w, t, r, 1);
			free(t);
		}
		return 1;
	}
	move_to(w, to, shift);
	b->goal = -1;
	return 1;
}

/* ---- drawing ---- */

/* the text from i to e, at x (from the row's start), with its tabs */
static int draw_run(struct ui *w, GR_COLOR paper, GR_COLOR ink, int i, int e,
		    int x, int y)
{
	struct tbox *b = T(w);
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	const unsigned char *wd = ui__widths(w->font);
	int left = w->at[X] + 2 + PAD, rh = row_h(w), from, x0, k;
	int end = w->size[X] - 4 - BAR_W - PAD;	/* spaces may go past it */

	while (i < e) {
		from = i;
		x0 = x;
		while (i < e && b->t[i] != '\t')
			x = past(wd, b->t, &i, x);
		k = i;
		if (i < e)
			x = past(wd, b->t, &i, x);
		ui__fill(wid, paper, left + x0, y, (x < end ? x : end) - x0, rh);
		ui__text(wid, ink, left + x0, y, b->t + from, k - from);
	}
	return x;
}

static void draw_row(struct ui *w, int r)
{
	struct tbox *b = T(w);
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int rh = row_h(w), y = w->at[Y] + 3 + (r - b->top) * rh, x = 0;
	int left = w->at[X] + 2, wide = w->size[X] - 4 - BAR_W, s, e, a, z;
	int focus = ui__has_focus(w), usable = ui__usable(w);
	GR_COLOR paper = usable && !w->readonly ? C_WHITE : C_FACE;
	GR_COLOR ink = usable ? C_BLACK : C_DKGRAY;

	if (r >= b->lines) {
		ui__fill(wid, paper, left, y, wide, rh);
		return;
	}
	s = b->line[r];
	e = row_end(b, r);
	a = b->anc < b->cur ? b->anc : b->cur;
	z = b->anc < b->cur ? b->cur : b->anc;
	ui__fill(wid, paper, left, y, PAD, rh);
	if (!focus || a == z || z <= s || a > e) {
		x = draw_run(w, paper, ink, s, e, 0, y);
	} else {
		int on = a > s ? a : s, off = z < e ? z : e;

		x = draw_run(w, paper, ink, s, on, 0, y);
		x = draw_run(w, C_SEL, C_SELTEXT, on, off, x, y);
		x = draw_run(w, paper, ink, off, e, x, y);
		/* the end of the line is selected too */
		if (z > e && b->t[e] == '\n' && x < wide - PAD) {
			int more = wide - PAD - x < 5 ? wide - PAD - x : 5;

			ui__fill(wid, C_SEL, left + PAD + x, y, more, rh);
			x += more;
		}
	}
	x += PAD;
	if (x > wide)
		x = wide;
	ui__fill(wid, paper, left + x, y, wide - x, rh);
	if (focus && a == z && !w->readonly && row_of(b, b->cur) == r) {
		x = PAD + x_of(w, b->cur);
		if (x > wide - 1)
			x = wide - 1;
		ui__fill(wid, ink, left + x, y, 1, rh);
	}
}

static void box_draw(struct ui *w)
{
	struct tbox *b = T(w);
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int rows = in_sight(w), rh = row_h(w), i, d = b->top - b->drawn_top;
	int first = b->top, last = b->top + rows - 1, still = ui__still && !b->all;

	b->bar.pos = b->top;
	if (b->keys != ui__has_focus(w)) {	/* the cursor or the selection */
		b->keys = !b->keys;
		mark_rows(b, b->anc, b->cur);
	}
	if (!still) {
		GR_COLOR paper = ui__usable(w) && !w->readonly ? C_WHITE : C_FACE;
		int left = w->at[X] + 2, wide = w->size[X] - 4 - BAR_W;

		ui__sink(wid, w->at[X], w->at[Y], w->size[X], w->size[Y]);
		ui__fill(wid, paper, left, w->at[Y] + 2, wide, 1);
		ui__fill(wid, paper, left, w->at[Y] + 3 + rows * rh, wide,
			 w->size[Y] - 5 - rows * rh);
	} else if (abs(d) < rows) {
		int x = w->at[X] + 2, y = w->at[Y] + 3, keep = rows - abs(d);

		if (d)
			GrCopyArea(wid, ui__gc, x, y + (d < 0 ? -d * rh : 0),
				   w->size[X] - 4 - BAR_W, keep * rh, wid, x,
				   y + (d > 0 ? d * rh : 0), MWROP_COPY);
		if (d > 0)
			first = last - d + 1;
		else
			last = first - d - 1;
		for (i = b->top; i < b->top + rows; i++)
			if ((i < first || i > last) && i >= b->d0 && i < b->d1)
				draw_row(w, i);
	}
	for (i = first; i <= last; i++)
		draw_row(w, i);
	ui__bar_draw(wid, &b->bar, still);
	b->all = b->d0 = b->d1 = 0;
	b->drawn_top = b->top;
}

static void box_measure(struct ui *w)
{
	w->want[X] = 240;
	w->want[Y] = 8 * row_h(w) + 6;
	w->least[X] = 80;
	w->least[Y] = 2 * row_h(w) + 6;
}

static void box_place(struct ui *w)
{
	struct tbox *b = T(w);
	int wide = w->size[X] - 4 - BAR_W - 2 * PAD, first = b->line ? b->line[b->top] : 0;

	if (wide < 16)
		wide = 16;
	if (wide != b->wide || w->font != b->font) {
		b->wide = wide;
		b->font = w->font;
		wrap_all(w);
		b->top = row_of(b, first);
	}
	b->all = 1;
	set_bar(w);
	ui__dirty(w);
}

static void box_focus(struct ui *w, int on)
{
	(void)on;
	if (T(w)->lines)
		mark(w, T(w)->anc, T(w)->cur);
	T(w)->run = 0;
}

/* ---- the mouse ---- */

static void moved(struct ui *w)
{
	T(w)->top = T(w)->bar.pos;
	ui__dirty(w);
}

static void bar_again(struct ui *w)
{
	if (ui__bar_repeat(&T(w)->bar))
		moved(w);
	ui_every(50, bar_again, w);
}

static int spot(struct ui *w, int x, int y)
{
	y -= w->at[Y] + 3;
	return at_x(w, T(w)->top + (y < 0 ? -1 : y / row_h(w)), x - w->at[X] - 2 - PAD);
}

static void box_press(struct ui *w, const struct ui_mouse *m)
{
	struct tbox *b = T(w);
	int p, a, e;

	b->dragging = 0;
	b->bar.drag = -1;
	b->bar.rep = 0;
	if (ui__bar_hit(&b->bar, m->x, m->y)) {
		if (ui__bar_press(&b->bar, m->x, m->y))
			moved(w);
		if (b->bar.rep)
			ui_after(350, bar_again, w);
		return;
	}
	p = spot(w, m->x, m->y);
	b->goal = -1;
	if (m->clicks == 1) {
		b->dragging = 1;
		move_to(w, p, m->keys & UI_SHIFT);
		return;
	}
	/* twice: the word; three times: up to the \n */
	for (a = p; a > 0 && (m->clicks == 2 ? is_word(b, a - 1) : b->t[a - 1] != '\n'); a--)
		;
	for (e = p; e < b->n && (m->clicks == 2 ? is_word(b, e) : b->t[e] != '\n'); e++)
		;
	move_to(w, a, 0);
	move_to(w, e, 1);
}

static void box_drag(struct ui *w, int x, int y)
{
	struct tbox *b = T(w);
	int p;

	if (b->bar.drag >= 0) {
		if (ui__bar_drag(&b->bar, x, y))
			moved(w);
		return;
	}
	if (!b->dragging)
		return;
	/* above the first row in sight, or below the last: it scrolls */
	if (y > w->at[Y] + w->size[Y])
		y = w->at[Y] + 3 + in_sight(w) * row_h(w);
	p = spot(w, x, y);
	if (p != b->cur)
		move_to(w, p, 1);
}

static void box_release(struct ui *w, int x, int y)
{
	(void)x;
	(void)y;
	ui_stop(bar_again, w);
	T(w)->bar.drag = -1;
	T(w)->bar.rep = 0;
	T(w)->dragging = 0;
}

static void box_wheel(struct ui *w, int d)
{
	T(w)->bar.pos = T(w)->top;
	if (ui__bar_set(&T(w)->bar, T(w)->top + 3 * d))
		moved(w);
}

/* ---- the program's calls ---- */

static const char *box_text(struct ui *w)
{
	return T(w)->t;
}

static void box_set_text(struct ui *w, const char *s)
{
	struct tbox *b = T(w);
	int n;
	char *t = clean(s, &n);

	while (b->steps)
		drop_step(b, b->steps - 1);
	b->now = b->run = 0;
	free(b->t);
	b->t = t;
	b->n = n;
	b->cap = n + 1;
	b->cur = b->anc = b->top = 0;
	b->goal = -1;
	if (b->wide) {
		wrap_all(w);
		set_bar(w);
	}
	ui__dirty(w);
}

static void box_free(struct ui *w)
{
	struct tbox *b = T(w);

	while (b->steps)
		drop_step(b, b->steps - 1);
	free(b->t);
	free(b->line);
}

static const struct ops box_ops = {
	.name = "a text box",
	.flags = F_KEYS | F_WIDE | F_TALL,
	.measure = box_measure, .place = box_place, .draw = box_draw,
	.key = box_key, .press = box_press, .drag = box_drag,
	.release = box_release, .wheel = box_wheel, .edit = box_edit,
	.focus = box_focus, .text = box_text, .set_text = box_set_text,
	.free = box_free,
};

struct ui *ui_textbox(struct ui *in, const char *text, ui_fn changed)
{
	struct ui *w = ui__new(in, &box_ops, sizeof(struct tbox));

	T(w)->bar.drag = -1;
	box_set_text(w, text ? text : "");
	w->fn = changed;
	return w;
}

/* more at the end, as for a log: it stays in sight if the end was */
void ui_append(struct ui *w, const char *text)
{
	struct tbox *b = T(w);
	int n, end, low;
	char *t;

	if (ui__wrong(w, &box_ops, "ui_append"))
		return;
	end = b->n;
	low = b->top + in_sight(w) >= b->lines;
	t = clean(text, &n);
	splice(w, b->n, b->n, t, n);
	free(t);
	b->run = 0;
	if (b->cur == end && b->anc == end)
		b->cur = b->anc = b->n;
	if (b->wide) {
		if (low)
			b->top = b->lines;
		set_bar(w);
	}
	ui__dirty(w);
}
