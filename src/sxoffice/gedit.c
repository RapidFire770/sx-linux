/*
 * gedit.c - typing into a cell. The text is edited here, and shown in two
 * places: in the cell, in a box that grows with it, and in the formula line
 * above the sheet, if that is in sight. A click works in both.
 *
 * In a formula, a click on a cell (or an arrow key, where a cell may stand)
 * writes its name, and dragging on writes an area; the cells that the formula
 * takes have frames in the colours of their names. Under the cell stands what
 * the function there wants.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nano-X.h"
#include "grid.h"
#include "icons.h"
#include "func.h"

int editing;
int box_x, box_y, box_w, box_h;

#define MOST	8000			/* letters */
static u16 text[MOST + 4];
static uchar tint[MOST + 4];		/* each letter's colour */
static int n, caret, mark;
static struct buf was;			/* the cell's text before */
static int e_sheet, e_row, e_col;	/* the cell; its sheet's id */
static int arrows;			/* they move the caret, not the cell */
static int point_at = -1, point_n;	/* the name that pointing wrote */
static struct area pointed;		/* r1, c1: where the last arrow went */
static int caret_on;

#define MAXLN	40
static struct { int from, n; } ln[MAXLN];
static int lines, line_h, foot_up, hint_h;
static char hint[200];

static struct ui *line_row, *line, *f_place;
static int line_on;

/* ---------- letters ---------- */

static struct pixfont *cell_font(void)
{
	const struct xf *x = &xfs[style_at(by_id[e_sheet], e_row, e_col)];

	return pix_get(xf_family(x), 0, x->size * 96 * grid_zoom() / 14400);
}

static struct pixfont *line_font(void)
{
	return pix_get(F_SANS, 0, 13);
}

static int adv(struct pixfont *f, int c)
{
	struct glyph g;

	pix_glyph(f, c == '\n' ? 0xB6 : c, &g);
	return g.adv;
}

static int wide(struct pixfont *f, int a, int b)
{
	int w = 0;

	while (a < b)
		w += adv(f, u16_get(text, n, &a));
	return w;
}

/* the letter of a to b that x is nearest to */
static int letter_at(struct pixfont *f, int a, int b, int x)
{
	while (a < b) {
		int i = a, w = adv(f, u16_get(text, n, &i));

		if (x < w / 2)
			break;
		x -= w;
		a = i;
	}
	return a;
}

static char *utf8(int a, int b)
{
	char *s = xalloc(3 * (b - a) + 1);

	s[u8_of(text + a, b - a, s)] = 0;
	return s;
}

/* the letters a to b, where x, foot are the first one's, with what is
 * selected and in their colours */
static void write_part(struct ui *c, struct pixfont *f, int a, int b, int x, int y, int w, int h,
		       int foot)
{
	static struct ink ink;
	int k, sel0 = caret < mark ? caret : mark, sel1 = caret < mark ? mark : caret, i, at, seen = 1;
	static u16 one[MOST + 4];
	struct ui *g = grid;

	if (b - a > 2000)
		b = a + 2000;
	for (i = a; i < b; i++)
		seen |= 1 << tint[i];
	grid = c;				/* ink_show() goes there */
	for (k = 0; k < 16; k++) {
		if (!(seen & 1 << k))
			continue;
		ink_start(&ink, w, h);
		for (i = a; i < b; i++) {
			int t = i >= sel0 && i < sel1 ? 0 : tint[i];

			one[i - a] = text[i] == '\n' ? 0xB6 : text[i];
			if (t != k)		/* a letter that takes the same room */
				one[i - a] = 0;
		}
		for (i = a, at = x; i < b && at < w; ) {
			int from = i, c1 = u16_get(text, n, &i);

			if (one[from - a])
				ink_text(&ink, f, one + from - a, i - from, at, foot);
			at += adv(f, c1);
		}
		if (!k && sel0 < sel1 && sel1 > a && sel0 < b) {
			int s0 = x + wide(f, a, sel0 > a ? sel0 : a);

			ink_box(&ink, s0, 0, wide(f, sel0 > a ? sel0 : a, sel1 < b ? sel1 : b), h, 1);
		}
		if (!k && caret_on && caret >= a && caret <= b)
			ink_box(&ink, x + wide(f, a, caret), 1, 1, h - 2, 1);
		ink_show(&ink, 0 + (c == line ? 2 : box_x + 2), y, k, k ? -1 : 15);
	}
	grid = g;
}

/* ---------- the box in the cell ---------- */

static int in_sight(void)
{
	return editing && nsheets && SH->id == e_sheet;
}

/* breaks the text into lines, and says how big the box is */
static void lay_box(void)
{
	struct pixfont *f = cell_font();
	const struct xf *x = &xfs[style_at(by_id[e_sheet], e_row, e_col)];
	struct face *q = face_get(xf_family(x), 0, x->size);
	int cx, cy, cw, ch, room, most = 0, i, from, w, last, dpi = 96 * grid_zoom() / 100;
	int sw = ui_width_of(grid), sh = ui_height_of(grid);

	box_w = 0;
	if (!in_sight())
		return;
	grid_place(e_row, e_col, &cx, &cy, &cw, &ch);
	if (cx >= sw - 20 || cy >= sh || cx + cw < 10 || cy + ch < 10)
		return;				/* it was scrolled away */
	if (cx < 0) {
		cw += cx;
		cx = 0;
	}
	foot_up = (int)((long long)q->up * dpi / INCH);
	line_h = (int)((long long)(q->up + q->down) * dpi / INCH) + 1;
	if (sw - cx < 200 && sw > 240)
		room = 200;
	else
		room = sw - cx;
	room -= 7;
	lines = 0;
	last = -1;
	for (i = from = w = 0; i < n && lines < MAXLN - 1; ) {
		int k = i, c = u16_get(text, n, &i), a = adv(f, c);

		if (c == '\n') {
			ln[lines].from = from;
			ln[lines++].n = k - from;
			most = w > most ? w : most;
			from = i;
			w = 0;
			last = -1;
			continue;
		}
		if (w + a > room && k > from) {
			int at = last > from ? last : k;

			ln[lines].from = from;
			ln[lines++].n = at - from;
			most = room;
			w -= wide(f, from, at);
			from = at;
			last = -1;
		}
		w += a;
		if (c == ' ' || c == ',' || c == ';' || c == '+' || c == ')')
			last = i;
	}
	ln[lines].from = from;
	ln[lines++].n = n - from;
	most = w > most ? w : most;
	box_w = most + 7 > cw ? most + 7 : cw;
	hint_h = 0;
	if (hint[0]) {
		int hw = ui_text_width(grid, hint) + 8;

		hint_h = 17;
		if (hw > box_w)
			box_w = hw;
	}
	box_x = cx;
	if (box_x + box_w > sw)
		box_x = sw - box_w > 0 ? sw - box_w : 0;
	box_h = lines * line_h + 2 > ch ? lines * line_h + 2 : ch;
	box_h += hint_h;
	box_y = cy;
	if (box_y + box_h > sh && sh > box_h)
		box_y = sh - box_h;
}

void edit_draw(void)
{
	int l, h = box_h - hint_h, y = box_y + 1;
	struct pixfont *f;

	if (!box_w || !ui_window_id(grid))
		return;
	f = cell_font();
	ui_frame(grid, 0, box_x, box_y, box_w, h);
	grid_fill(15, box_x + 1, box_y + 1, 1, h - 2);
	for (l = 0; l < lines; l++) {
		/* the caret at the end of a line that was broken is at the next one */
		int a = ln[l].from, b = a + ln[l].n, on = caret_on;

		if (l + 1 < lines && caret == b && ln[l + 1].from == b)
			caret_on = 0;
		write_part(grid, f, a, b, 0, y, box_w - 3, line_h, foot_up);
		caret_on = on;
		y += line_h;
	}
	grid_fill(15, box_x + 1, y, box_w - 2, box_y + h - 1 - y);
	if (hint_h) {
		grid_fill(UI_FACE, box_x, box_y + h, box_w, hint_h);
		ui_frame(grid, UI_GREY, box_x, box_y + h, box_w, hint_h);
		ui_print(grid, 0, box_x + 4, box_y + h + 2, hint);
	}
}

/* ---------- the formula line ---------- */

static int line_x;			/* how far it is scrolled */

static void draw_line(struct ui *c, int x, int y, int w, int h)
{
	int all = ui_width_of(line), high = ui_height_of(line), a = 0, at;
	struct pixfont *f = line_font();

	(void)c, (void)x, (void)y, (void)w, (void)h;
	if (!ui_window_id(line) || !nsheets)
		return;
	if (!editing) {			/* what is in the active cell */
		struct buf b = { 0, 0, 0 };

		cell_edit(SH, SH->row, SH->col0, &b);
		if (b.n > MOST)
			b.n = MOST;
		n = u16_of(b.s, b.n, text);
		if (n > 600)
			n = 600;
		buf_free(&b);
		memset(tint, 0, n + 1);
		caret = mark = -1;
		line_x = 0;
	} else {
		at = wide(f, 0, caret);
		if (at - line_x > all - 10)
			line_x = at - all + 60;
		if (at < line_x)
			line_x = at > 40 ? at - 40 : 0;
	}
	/* letters far to the left aren't worked on */
	at = -line_x;
	while (a < n && at < -100) {
		int i = a;

		at += adv(f, u16_get(text, n, &i));
		a = i;
	}
	ui_frame(line, UI_GREY, 0, 0, all, high);
	ui_fill(line, UI_WHITE, 1, 1, 1, high - 2);
	write_part(line, f, a, n, at, 1, all - 3, high - 2, 13);
}

static void line_draw(void)
{
	if (line_on)
		draw_line(line, 0, 0, 0, 0);
}

void line_sync(void)
{
	static struct buf shown;
	struct buf b = { 0, 0, 0 };
	struct area a;
	char t[60], u[30];

	if (!line_on || !nsheets)
		return;
	selection(&a);
	ref_name(t, SH->row, SH->col0, 0);
	if (!one_cell()) {
		if (a.r0 == 0 && a.r1 == MAXROW - 1) {
			col_name(t, a.c0);
			col_name(u, a.c1);
			strcat(strcat(t, ":"), u);
		} else if (a.c0 == 0 && a.c1 == MAXCOL - 1) {
			snprintf(t, sizeof(t), "%d:%d", a.r0 + 1, a.r1 + 1);
		} else {
			ref_name(t, a.r0, a.c0, 0);
			ref_name(u, a.r1, a.c1, 0);
			strcat(strcat(t, ":"), u);
		}
	}
	if (editing)
		ref_name(t, e_row, e_col, 0);
	if (strcmp(ui_text(f_place), t))
		ui_set_text(f_place, t);
	if (editing)
		return;
	cell_edit(SH, SH->row, SH->col0, &b);
	if (!shown.s || strcmp(shown.s, b.s)) {
		ui_redraw(line);
		buf_free(&shown);
		shown = b;
	} else {
		buf_free(&b);
	}
}

/* ---------- names in a formula ---------- */

static int is_formula(void)
{
	return n > 0 && (text[0] == '=' || (text[0] == '{' && text[1] == '='));
}

static int in_name(int c)
{
	return is_word(c) || c == '$' || c == '_' || c == '.' || c == '!' || c == ':' || c == '\'';
}

/* the reference that begins at i, or 0; its length */
static int ref_at(int i, struct area *a, int *sheet)
{
	char s[300];
	int k = i, m = 0, quoted = 0;

	while (k < n && k - i < 90 && (quoted ? text[k] != '\n' : in_name(text[k]))) {
		if (text[k] == '\'')
			quoted = !quoted;
		k++;
	}
	if (k == i || (k < n && text[k] == '('))
		return 0;
	while (k > i && (text[k - 1] == ':' || text[k - 1] == '.' || text[k - 1] == '!'))
		k--;
	m = u8_of(text + i, k - i, s);
	s[m] = 0;
	*sheet = e_sheet;
	return read_area(s, a, sheet) ? k - i : 0;
}

/* the letters' colours, the frames around the cells, and the hint */
static void look_over(void)
{
	static const char colours[] = { 9, 4, 2, 5, 3, 12, 6 };
	int i, k, quoted = 0, sheet, nc = 0, fn = -1, depth[40], d = 0;
	struct area a;

	memset(tint, 0, n + 1);
	nframes = 0;
	hint[0] = 0;
	if (!is_formula())
		return;
	for (i = 1; i < n; i++) {
		if (text[i] == '"')
			quoted = !quoted;
		if (quoted || (i && in_name(text[i - 1]) && text[i - 1] != '\''))
			continue;
		k = in_name(text[i]) ? ref_at(i, &a, &sheet) : 0;
		if (!k)
			continue;
		if (nframes < NFRAME) {
			frames[nframes].a = a;
			frames[nframes].sheet = sheet;
			frames[nframes].dots = 0;
			frames[nframes].colour = colours[nc];
			nframes++;
			memset(tint + i, colours[nc], k);
			nc = (nc + 1) % 7;
		}
		i += k - 1;
	}
	/* the function whose brackets the caret is in */
	for (i = 1, quoted = 0; i < caret; i++) {
		if (text[i] == '"')
			quoted = !quoted;
		if (quoted)
			continue;
		if (text[i] == '(' && d < 40) {
			for (k = i; k > 0 && (is_word(text[k - 1]) || text[k - 1] == '.'); k--)
				;
			depth[d++] = k < i ? k : -1;
		} else if (text[i] == ')' && d > 0) {
			d--;
		}
	}
	if (d > 0 && depth[d - 1] >= 0) {
		char s[100];

		k = depth[d - 1];
		for (i = k; text[i] != '('; i++)
			;
		if (i - k < 30) {
			int m = u8_of(text + k, i - k, s);

			fn = func_find(s, m, P_USER);
		}
		if (fn >= 0)
			snprintf(hint, sizeof(hint), "%s(%s)", funcs[fn].name, funcs[fn].args);
		return;
	}
	/* or the names of functions that begin like this */
	for (k = caret; k > 0 && is_word(text[k - 1]); k--)
		;
	if (caret - k >= 2 && caret - k < 20 && !(text[k] < 128 && text[k] >= '0' && text[k] <= '9')) {
		int m = 0, len = 0;

		for (i = 0; i < nfuncs; i++) {
			const char *f = funcs[i].name;

			for (d = 0; d < caret - k && f[d] && upper(text[k + d]) == f[d]; d++)
				;
			if (d < caret - k)
				continue;
			if (len > 90) {
				strcpy(hint + len, " ...");
				break;
			}
			len += snprintf(hint + len, sizeof(hint) - len, "%s%s", m++ ? "  " : "", f);
		}
	}
}

/* after every change of the text or the caret */
static void show(void)
{
	int x = box_x, y = box_y, w = box_w, h = box_h;

	if (editing)
		look_over();
	if (caret_on < 1)
		caret_on = 1;
	lay_box();
	if (w && (!box_w || x != box_x || y != box_y || w > box_w || h > box_h)) {
		/* what was under it */
		grid_uncover(x, y, w, h);
	}
	grid_update();
	edit_draw();
	line_draw();
}

#ifdef MONKEY				/* tests/sxoffice compares pictures */
#define REST	0
#else
#define REST	40
#endif
static int beats;

static void blink(struct ui *w)
{
	(void)w;
	if (!editing) {
		ui_stop(blink, grid);
		return;
	}
	caret_on = ++beats > REST ? 1 : !caret_on;
	edit_draw();
	line_draw();
}

/* ---------- changing the text ---------- */

static void insert(const u16 *s, int m)
{
	int a = caret < mark ? caret : mark, b = caret < mark ? mark : caret;

	if (n - (b - a) + m > MOST)
		m = MOST - (n - (b - a));
	memmove(text + a + m, text + b, (n - b) * 2);
	memcpy(text + a, s, m * 2);
	n += m - (b - a);
	caret = mark = a + m;
}

static void put8(const char *s)
{
	int k = strlen(s);
	u16 *t = xalloc((k + 1) * 2);

	insert(t, u16_of(s, k, t));
	free(t);
}

static void rub(int a, int b)
{
	mark = a;
	caret = b;
	insert(text, 0);
}

void edit_start(const char *with, int at_end)
{
	struct buf b = { 0, 0, 0 };

	if (editing)
		return;
	copied_forget();
	chart_sel = NULL;
	e_sheet = SH->id;
	e_row = SH->row;
	e_col = SH->col0;
	{
		const struct area *m = merge_at(SH, e_row, e_col);

		if (m) {
			e_row = m->r0;
			e_col = m->c0;
		}
	}
	cell_edit(SH, e_row, e_col, &b);
	buf_free(&was);
	was = b;
	if (with) {
		n = 0;
	} else {
		n = u16_of(b.s, b.n > MOST ? MOST : b.n, text);
	}
	editing = 1;
	arrows = !with;
	caret = mark = at_end ? n : 0;
	point_at = -1;
	line_x = 0;
	caret_on = 1;
	beats = 0;
	if (with)
		put8(with);
	grid_see(e_row, e_col);
	ui_every(530, blink, grid);
	show();
	line_sync();
	ui_focus(grid);
}

static void leave(void)
{
	int i = sheet_index(e_sheet);

	editing = 0;
	nframes = 0;
	hint[0] = 0;
	caret_on = 0;
	ui_stop(blink, grid);
	if (box_w)
		grid_uncover(box_x, box_y, box_w, box_h);
	box_w = 0;
	if (i >= 0 && i != now)
		go_sheet(i);
	ui_redraw(line);
}

void edit_drop(void)
{
	if (!editing)
		return;
	leave();
	moved(1);
}

static int commit(int array)
{
	char *s;
	int bad = 0, i, lone = 1;
	struct sheet *sh = by_id[e_sheet];
	struct code *k = NULL;

	if (!editing)
		return 1;
	s = utf8(0, n);
	if (!strcmp(s, was.s ? was.s : "") && !array) {
		free(s);
		edit_drop();
		return 1;
	}
	i = strlen(s);
	if (s[0] == '{' && s[1] == '=' && s[i - 1] == '}') {
		array = 1;
		memmove(s, s + 1, i);
		s[i - 2] = 0;
	}
	if (s[0] == '=' && s[1]) {
		k = code_read(s + 1, -1, P_USER, e_sheet, e_row, e_col, &bad);
		/* brackets that were left open */
		for (i = 0; !k && i < 8; i++) {
			int b2;

			s = xrealloc(s, strlen(s) + 2);
			strcat(s, ")");
			k = code_read(s + 1, -1, P_USER, e_sheet, e_row, e_col, &b2);
		}
		if (!k) {
			char t[200], part[40];

			s[strlen(s) - 8] = 0;
			i = bad + 1 < (int)strlen(s) ? bad + 1 : (int)strlen(s);
			snprintf(part, sizeof(part), "%.24s", s + i);
			while (lone && part[0] && (part[strlen(part) - 1] & 0x80))
				part[strlen(part) - 1] = 0;
			if (part[0])
				snprintf(t, sizeof(t), "This formula isn't right here:\n\n%s\n\n"
					 "To write a text that begins with =, put ' before it.", part);
			else
				strcpy(t, "Something is missing at the end of this formula.");
			caret = mark = u16_of(s, i, text);
			n = u16_of(s, strlen(s), text);
			free(s);
			show();
			ui_message(win, "Formula", t);
			ui_focus(grid);
			return 0;
		}
	}
	leave();
	step_begin("Typing");
	if (k && array) {
		struct cell c;

		memset(&c, 0, sizeof(c));
		c.style = style_at(sh, e_row, e_col);
		c.type = C_FORM;
		c.f = form_new(code_array(k), e_sheet, e_row, e_col);
		set_cell(sh, e_row, e_col, &c);
	} else {
		code_put(k);
		set_text(sh, e_row, e_col, s);
	}
	calc_now();
	fit_rows(sh, e_row, e_row);
	step_end();
	free(s);
	changed();
	return 1;
}

int edit_done(void)
{
	return commit(0);
}

/* ---------- pointing at cells ---------- */

/* may a cell's name stand at the caret? */
static int place_for_ref(void)
{
	int i = caret;

	if (!is_formula() || caret != mark)
		return 0;
	if (point_at >= 0 && caret == point_at + point_n)
		return 1;
	while (i > 0 && text[i - 1] == ' ')
		i--;
	return i > 0 && text[i - 1] < 128 && strchr("=(+-*/^&<>,;:{", text[i - 1]) &&
		(caret == n || !in_name(text[caret]));
}

static void write_ref(void)
{
	struct buf b = { 0, 0, 0 };
	struct area a = pointed;
	char t[40];
	u16 *s;

	area_order(&a);
	if (SH->id != e_sheet) {
		sheet_quote(SH->name, &b);
		buf_add(&b, "!", 1);
	}
	if (a.r0 == 0 && a.r1 == MAXROW - 1) {
		col_name(t, a.c0);
		buf_add(&b, t, -1);
		buf_add(&b, ":", 1);
		col_name(t, a.c1);
		buf_add(&b, t, -1);
	} else {
		ref_name(t, a.r0, a.c0, 0);
		buf_add(&b, t, -1);
		if (a.r0 != a.r1 || a.c0 != a.c1) {
			ref_name(t, a.r1, a.c1, 0);
			buf_add(&b, ":", 1);
			buf_add(&b, t, -1);
		}
	}
	if (point_at >= 0) {
		mark = point_at;
		caret = point_at + point_n;
	} else {
		point_at = caret;
	}
	s = xalloc((b.n + 1) * 2);
	point_n = u16_of(b.s, b.n, s);
	insert(s, point_n);
	free(s);
	buf_free(&b);
}

int edit_point(int what, int row, int col)
{
	const struct area *m;

	if (!editing)
		return 0;
	if (what == UI_PRESS) {
		if (!place_for_ref())
			return 0;
		if (point_at >= 0 && caret != point_at + point_n)
			point_at = -1;
		pointed = (struct area){ row, col, row, col };
		m = merge_at(SH, row, col);
		if (m)
			pointed = (struct area){ m->r0, m->c0, m->r0, m->c0 };
		if (row < 0)
			pointed = (struct area){ 0, col, MAXROW - 1, col };
	} else if (point_at < 0) {
		return 0;
	} else {
		if (row >= 0)
			pointed.r1 = row;
		pointed.c1 = col;
	}
	write_ref();
	show();
	return 1;
}

/* an arrow key where a cell may stand */
static void point_key(int key, int shift)
{
	int dr = key == UI_KEY_UP ? -1 : key == UI_KEY_DOWN, dc = key == UI_KEY_LEFT ? -1 :
		key == UI_KEY_RIGHT;

	if (point_at < 0 || caret != point_at + point_n) {
		point_at = -1;
		pointed.r1 = SH->id == e_sheet ? e_row : SH->row;
		pointed.c1 = SH->id == e_sheet ? e_col : SH->col0;
		shift = 0;
	}
	next_cell(&pointed.r1, &pointed.c1, dr, dc);
	if (!shift) {
		pointed.r0 = pointed.r1;
		pointed.c0 = pointed.c1;
	}
	write_ref();
	grid_see(pointed.r1, pointed.c1);
	show();
}

/* F4: A1, $A$1, A$1, $A1 */
static void turn_ref(void)
{
	int i, k, m, sheet;
	struct area a;
	char s[320], o[340];

	for (i = caret; i > 0 && in_name(text[i - 1]); i--)
		;
	k = ref_at(i, &a, &sheet);
	if (!k || !is_formula())
		return;
	m = u8_of(text + i, k, s);
	s[m] = 0;
	{
		char *p = strrchr(s, '!'), *q = o;
		int col, row;

		p = p ? p + 1 : s;
		col = *p == '$';
		row = strchr(p + 1, '$') && strchr(p + 1, '$') != strchr(p, ':') + 1;
		/* which one comes next */
		m = !col && !row ? 3 : col && row ? 2 : row ? 1 : 0;
		memcpy(q, s, p - s);
		q += p - s;
		while (*p && q < o + sizeof(o) - 4) {
			if (*p == ':') {
				*q++ = *p++;
				continue;
			}
			if (*p == '$')
				p++;
			if (*p >= 'A') {
				if (m & 1)
					*q++ = '$';
				while (*p >= 'A')
					*q++ = *p++;
				continue;
			}
			if (m & 2)
				*q++ = '$';
			while (*p >= '0' && *p <= '9')
				*q++ = *p++;
			if (*p && *p != ':')
				p++;
		}
		*q = 0;
	}
	mark = i;
	caret = i + k;
	put8(o);
	point_at = -1;
	show();
}

/* ---------- the keys ---------- */

static int word_step(int d)
{
	int i = caret;

	if (d < 0) {
		while (i > 0 && !is_word(text[i - 1]))
			i--;
		while (i > 0 && is_word(text[i - 1]))
			i--;
	} else {
		while (i < n && is_word(text[i]))
			i++;
		while (i < n && !is_word(text[i]))
			i++;
	}
	return i;
}

static void put_caret(int i, int keys)
{
	caret = i < 0 ? 0 : i > n ? n : i;
	if (caret > 0 && caret < n && text[caret] >= 0xDC00 && text[caret] < 0xE000)
		caret += i < caret ? -1 : 1;	/* not in the middle of one */
	if (!(keys & UI_SHIFT))
		mark = caret;
	point_at = -1;
	beats = 0;
	show();
}

/* one line up or down in the box; -1: there is none */
static int line_step(int d)
{
	int l;
	struct pixfont *f = cell_font();

	if (!box_w)
		return -1;
	for (l = lines - 1; l > 0 && caret < ln[l].from; l--)
		;
	if (l + d < 0 || l + d >= lines)
		return -1;
	return letter_at(f, ln[l + d].from, ln[l + d].from + ln[l + d].n,
			 wide(f, ln[l].from, caret));
}

static int finish(int dr, int dc)
{
	int r, c;

	if (!edit_done())
		return 1;
	r = SH->row;
	c = SH->col0;
	next_cell(&r, &c, dr, dc);
	go(r, c);
	return 1;
}

int edit_key(int key, int keys)
{
	int ctrl = keys & UI_CTRL, shift = keys & UI_SHIFT, i;

	if (!editing || (keys & UI_ALT && key != UI_KEY_ENTER))
		return 0;
	switch (key) {
	case UI_KEY_ENTER:
		if (ctrl && shift)
			return commit(1);
		if (ctrl || keys & UI_ALT) {
			static const u16 nl = '\n';

			insert(&nl, 1);
			show();
			return 1;
		}
		return finish(shift ? -1 : 1, 0);
	case UI_KEY_TAB:
		if (ctrl)
			return 0;
		return finish(0, shift ? -1 : 1);
	case UI_KEY_ESC:
		edit_drop();
		return 1;
	case UI_KEY_F1 + 1:
		arrows = !arrows;
		return 1;
	case UI_KEY_F1 + 3:
		turn_ref();
		return 1;
	case UI_KEY_LEFT:
	case UI_KEY_RIGHT:
	case UI_KEY_UP:
	case UI_KEY_DOWN:
		if (!arrows && place_for_ref()) {
			point_key(key, shift);
			return 1;
		}
		i = key == UI_KEY_LEFT || key == UI_KEY_UP ? -1 : 1;
		if (!arrows && !is_formula() && !shift && !ctrl)
			return key == UI_KEY_UP || key == UI_KEY_DOWN ? finish(i, 0) : finish(0, i);
		if (key == UI_KEY_UP || key == UI_KEY_DOWN) {
			int to = line_step(i);

			put_caret(to < 0 ? i < 0 ? 0 : n : to, keys);
		} else if (caret != mark && !shift && !ctrl) {
			put_caret(i < 0 ? caret < mark ? caret : mark : caret > mark ? caret : mark, 0);
		} else {
			put_caret(ctrl ? word_step(i) : caret + i, keys);
		}
		return 1;
	case UI_KEY_HOME:
		put_caret(0, keys);
		return 1;
	case UI_KEY_END:
		put_caret(n, keys);
		return 1;
	case UI_KEY_BACKSPACE:
	case UI_KEY_DELETE:
		if (key == UI_KEY_DELETE && shift)
			return edit_text(EDT_CUT);
		if (caret != mark)
			insert(text, 0);
		else if (key == UI_KEY_BACKSPACE && caret > 0) {
			i = ctrl ? word_step(-1) : caret - 1;
			if (i > 0 && text[i] >= 0xDC00 && text[i] < 0xE000)
				i--;
			rub(i, caret);
		} else if (key == UI_KEY_DELETE && caret < n) {
			i = ctrl ? word_step(1) : caret + 1;
			if (i < n && text[i] >= 0xDC00 && text[i] < 0xE000)
				i++;
			rub(caret, i);
		}
		point_at = -1;
		show();
		return 1;
	case UI_KEY_INSERT:
		return edit_text(shift ? EDT_PASTE : EDT_COPY);
	case UI_KEY_PAGEUP:
	case UI_KEY_PAGEDOWN:
		return !(ctrl && is_formula());		/* to another sheet, to point there */
	case 'Z' & 31:				/* as it was */
		n = u16_of(was.s, was.n > MOST ? MOST : was.n, text);
		put_caret(n, 0);
		return 1;
	}
	if (ctrl)
		return 0;
	if (key >= ' ' && key != 127 && key < 0xE000) {
		u16 c = key;

		insert(&c, 1);
		point_at = -1;
		beats = 0;
		show();
		return 1;
	}
	return 1;
}

int edit_text(int what)
{
	int a = caret < mark ? caret : mark, b = caret < mark ? mark : caret;
	char *s;

	if (!editing)
		return 0;
	if (what == EDT_ALL) {
		mark = 0;
		caret = n;
	} else if (what == EDT_PASTE) {
		s = ui_clipboard();
		if (s) {
			size_t k = strlen(s);

			/* a cell that was copied ends its line */
			while (k && (s[k - 1] == '\n' || s[k - 1] == '\r'))
				s[--k] = 0;
			for (k = 0; s[k]; k++)
				if (s[k] == '\t' || s[k] == '\r')
					s[k] = ' ';
			put8(s);
			free(s);
		}
	} else if (a < b) {
		s = utf8(a, b);
		ui_set_clipboard(s);
		free(s);
		if (what == EDT_CUT)
			insert(text, 0);
	}
	point_at = -1;
	show();
	return 1;
}

void edit_insert(const char *s)
{
	if (!editing)
		edit_start("=", 1);
	put8(s);
	/* into its brackets */
	if (s[0] && s[strlen(s) - 1] == ')')
		caret = --mark;
	point_at = -1;
	arrows = 0;
	show();
}

/* ---------- the mouse ---------- */

static int dragging;

static void click(int at, const struct ui_mouse *m)
{
	if (m->what == UI_PRESS && m->clicks >= 2) {
		mark = at;
		while (mark > 0 && in_name(text[mark - 1]))
			mark--;
		for (caret = at; caret < n && in_name(text[caret]); caret++)
			;
		if (m->clicks > 2) {
			mark = 0;
			caret = n;
		}
		dragging = 0;
		arrows = 1;
		point_at = -1;
		show();
		return;
	}
	dragging = 1;
	arrows = 1;
	if (m->what == UI_DRAG && at == caret)
		return;
	put_caret(at, m->what == UI_DRAG ? UI_SHIFT : m->keys);
}

int edit_mouse(const struct ui_mouse *m)
{
	int l;
	struct pixfont *f;

	if (!editing || !box_w)
		return 0;
	if (m->what == UI_RELEASE) {
		l = dragging;
		dragging = 0;
		return l;
	}
	if (m->what == UI_PRESS && (m->x < box_x || m->y < box_y || m->x >= box_x + box_w ||
				    m->y >= box_y + box_h))
		return 0;
	if (m->what == UI_DRAG && !dragging)
		return 0;
	if (m->button != 1)
		return m->what == UI_PRESS;
	f = cell_font();
	l = (m->y - box_y - 1) / line_h;
	if (l >= lines)
		l = lines - 1;
	if (l < 0)
		l = 0;
	click(letter_at(f, ln[l].from, ln[l].from + ln[l].n, m->x - box_x - 2), m);
	return 1;
}

static void line_mouse(struct ui *w, const struct ui_mouse *m)
{
	(void)w;
	if (m->what == UI_RELEASE) {
		dragging = 0;
		return;
	}
	if (m->button != 1 || (m->what != UI_PRESS && m->what != UI_DRAG))
		return;
	if (!editing) {
		if (m->what == UI_DRAG)
			return;
		edit_start(NULL, 1);
	}
	click(letter_at(line_font(), 0, n, m->x - 2 + line_x), m);
	ui_focus(grid);
}

/* ---------- the line itself ---------- */

/* a cell, an area, a name or a sheet's name with one of them */
static int go_place(struct ui *w, int key, int keys)
{
	char s[300];
	struct area a;
	int sheet = SH->id, i;

	(void)keys;
	snprintf(s, sizeof(s), "%s", ui_text(w));	/* edit_done() changes it */
	if (key == UI_KEY_ESC) {
		ui_focus(grid);
		line_sync();
		return 1;
	}
	if (key != UI_KEY_ENTER)
		return 0;
	if (!edit_done())
		return 1;
	i = name_find(s, strlen(s), SH->id);
	if (i >= 0 && names[i].code) {
		struct buf b = { 0, 0, 0 };

		code_write(names[i].code, P_USER, SH->id, 0, 0, &b);
		if (read_area(b.s, &a, &sheet)) {
			go_sheet(sheet_index(sheet));
			select_area(&a);
			buf_free(&b);
			ui_focus(grid);
			return 1;
		}
		buf_free(&b);
	}
	if (read_area(s, &a, &sheet) && sheet_index(sheet) >= 0) {
		go_sheet(sheet_index(sheet));
		select_area(&a);
		ui_focus(grid);
	} else {
		ui_message(win, "Go To", "Write a cell, such as C12, an area, such as A1:B20, or a name.");
	}
	return 1;
}

static void press_sum(struct ui *w)
{
	(void)w;
	do_sum();
}

static void press_fx(struct ui *w)
{
	(void)w;
	panel_page(PN_FUNCS);
	show_buttons();
	ui_focus(grid);
}

struct ui *line_make(struct ui *w)
{
	struct ui *b;

	line_row = ui_row(w);
	ui_grow(line_row, 0);
	ui_gaps(line_row, 2, 2);
	f_place = ui_field(line_row, "", 60, NULL);
	ui_width(f_place, 88);
	ui_grow(f_place, 0);
	ui_tip(f_place, "The active cell. Write another one to go there");
	ui_on_key(f_place, go_place);
	b = ui_button(line_row, "", press_sum);
	ui_set_art(b, art_sum);
	ui_tip(b, "Sum (Alt+=)");
	b = ui_button(line_row, "fx", press_fx);
	ui_width(b, 26);
	ui_tip(b, "Functions");
	line = ui_canvas(line_row, 100, 20, draw_line);
	ui_height(line, 20);
	ui_grow(line, 1);
	ui_on_mouse(line, line_mouse);
	ui_show(line_row, 0);
	return line_row;
}

int show_line(int on)
{
	if (on >= 0) {
		line_on = on;
		ui_show(line_row, on);
		line_sync();
	}
	return line_on;
}
