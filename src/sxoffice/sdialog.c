/*
 * sdialog.c - the Presentations' dialogs.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "slide.h"

/* ---------- the size of the slides ---------- */

static const struct { const char *name; int w, h; } paper[] = {
	{ "Screen, 4:3", 14400, 10800 }, { "Wide screen, 16:9", 19200, 10800 },
	{ "Screen, 16:10", 17280, 10800 }, { "Letter paper", 15840, 12240 },
	{ "A4 paper", 16838, 11906 }
};
#define NPAPER	((int)(sizeof(paper) / sizeof(paper[0])))
static struct ui *f_wide, *f_high;

static void take_paper(struct ui *w)
{
	int i = ui_value(w);

	if (i < NPAPER) {
		ui_set_text(f_wide, length_of(paper[i].w));
		ui_set_text(f_high, length_of(paper[i].h));
	}
}

void dlg_size(void)
{
	struct ui *d = ui_dialog(win, "Slide Size"), *g, *c;
	char t[200] = "";
	int i, w, h;

	for (i = 0; i < NPAPER; i++)
		sprintf(t + strlen(t), "%s|", paper[i].name);
	strcat(t, "Another size");
	for (i = 0; i < NPAPER && (abs(paper[i].w - deck.w) > 8 || abs(paper[i].h - deck.h) > 8); i++)
		;
	g = ui_grid(d, 2);
	ui_label(g, "Slides for");
	c = ui_choice(g, t, i, take_paper);
	f_wide = asked(g, "Width", deck.w);
	f_high = asked(g, "Height", deck.h);
	ui_label(d, "What is on the slides grows or shrinks with them.");
	ui_ok_cancel(d);
	i = ui_answer(d);
	w = answer(f_wide, deck.w, 1440, 60000);
	h = answer(f_high, deck.h, 1440, 60000);
	(void)c;
	ui_close(d);
	if (i != 1 || (w == deck.w && h == deck.h))
		return;
	text_close();
	deck_step(0);
	deck_size(w, h);
	all_new();
	slide_new_view();
}

/* ---------- a table ---------- */

void dlg_grid(void)
{
	struct ui *d = ui_dialog(win, "Insert Table"), *g, *r, *c;
	int ok, rows, cols;

	g = ui_grid(d, 2);
	ui_label(g, "Rows");
	r = ui_number(g, 3, 1, 50, NULL);
	ui_label(g, "Columns");
	c = ui_number(g, 3, 1, 20, NULL);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	rows = ui_value(r);
	cols = ui_value(c);
	ui_close(d);
	if (ok)
		insert_table(rows, cols);
}

/* ---------- a chart ---------- */

/*
 * A small table to fill in: a name in each row, and a number in each column.
 * What was there last is there again, since a chart on a slide is made of
 * shapes that don't know their numbers any more. The clipboard may have more
 * than there are fields: then all of that is the chart.
 */
#define NROWS	7
#define NCOLS	5
static char cell[NROWS][NCOLS][24] = {
	{ "", "2024", "2025" }, { "Spring", "12", "15" }, { "Summer", "18", "22" },
	{ "Autumn", "14", "19" }, { "Winter", "9", "13" }
};
static struct ui *f_cell[NROWS][NCOLS], *l_big;
static char *big;			/* the clipboard's text, if it is that */

/* "1,234.5", "12 %", "$ 5"; NAN if there is none */
static double number(const char *s)
{
	char t[40];
	int n = 0;
	char *e;
	double v;

	for (; *s && n < 39; s++)
		if (isdigit((uchar)*s) || *s == '.' || *s == '-' || *s == 'e' || *s == 'E' || *s == '+')
			t[n++] = *s;
		else if (*s != ',' && *s != ' ' && *s != '%' && *s != '$' && (uchar)*s < 0x80)
			return NAN;
	t[n] = 0;
	v = strtod(t, &e);
	return e == t ? NAN : v;
}

static void from_clipboard(struct ui *w)
{
	char *s = ui_clipboard(), *p;
	int r = 0, c = 0, n = 0, rows, cols = 0;

	if (!s || !strchr(s, '\t')) {
		ui_message(w, "Chart", "Copy some cells in the Spreadsheet first, with the names in "
			   "the first row and the first column.");
		free(s);
		return;
	}
	memset(cell, 0, sizeof(cell));
	for (p = s; *p; p++) {
		if (*p == '\r')
			continue;
		if (*p == '\t' || *p == '\n') {
			if (c >= cols)
				cols = c + 1;
			n = 0;
			if (*p == '\n') {
				r++;
				c = 0;
			} else {
				c++;
			}
			continue;
		}
		if (r < NROWS && c < NCOLS && n < 23)
			cell[r][c][n++] = *p;
	}
	rows = r + (c || n);
	free(big);
	big = NULL;
	if (rows > NROWS || cols > NCOLS)
		big = s;
	else
		free(s);
	for (r = 0; r < NROWS; r++)
		for (c = 0; c < NCOLS; c++) {
			ui_set_text(f_cell[r][c], cell[r][c]);
			ui_enable(f_cell[r][c], !big);
		}
	if (big)
		ui_textf(l_big, "All %d rows and %d columns are taken.", rows, cols);
	else
		ui_set_text(l_big, "");
}

/* the k-th cell of row r in a text with tabs */
static char *nth_cell(const char *s, int r, int k, char *o, int size)
{
	int n = 0;

	for (; r > 0 && (s = strchr(s, '\n')); r--)
		s++;
	for (; k > 0 && s; k--) {
		s += strcspn(s, "\t\n");
		s = *s == '\t' ? s + 1 : NULL;
	}
	for (; s && *s && *s != '\t' && *s != '\n' && n < size - 1; s++)
		if (*s != '\r')
			o[n++] = *s;
	o[n] = 0;
	return o;
}

static char *get(int r, int k, char *o, int size)
{
	if (big)
		return nth_cell(big, r, k, o, size);
	snprintf(o, size, "%s", r < NROWS && k < NCOLS ? cell[r][k] : "");
	return o;
}

static struct plot *make_plot(int kind, const char *title)
{
	int rows = NROWS, cols = NCOLS, r, c, head = 0, ns = 0, np = 0, first;
	char t[100];
	struct plot *p;
	const char *s;

	if (big) {
		for (rows = 1, s = big; (s = strchr(s, '\n')) && s[1]; s++)
			rows++;
		for (cols = 1, s = big; *s && *s != '\n'; s++)
			cols += *s == '\t';
	}
	/* without names above the columns, the first row is numbers too */
	for (c = 1; c < cols; c++)
		if (get(0, c, t, sizeof(t))[0] && isnan(number(t)))
			head = 1;
	if (!get(0, 0, t, sizeof(t))[0])
		head = 1;
	first = head;
	for (r = first; r < rows; r++)
		for (c = 1; c < cols; c++)
			if (!isnan(number(get(r, c, t, sizeof(t))))) {
				if (c > ns) ns = c;
				if (r - first + 1 > np) np = r - first + 1;
			}
	if (!ns || !np)
		return NULL;
	p = plot_new(kind, ns, np);
	ns = p->ns;
	np = p->np;
	if (kind == PL_XY && !p->x)
		p->x = xalloc((ns * np + 1) * sizeof(*p->x));
	for (r = 0; r < np; r++) {
		get(r + first, 0, t, sizeof(t));
		if (t[0]) {
			free(p->cat[r]);
			p->cat[r] = xstrdup(t);
		}
		for (c = 0; c < ns; c++) {
			if (kind == PL_XY)
				p->x[c * np + r] = number(t);
			get(r + first, c + 1, t, sizeof(t));
			p->v[c * np + r] = number(t);
			get(r + first, 0, t, sizeof(t));
		}
	}
	for (c = 0; c < ns; c++) {
		get(0, c + 1, t, sizeof(t));
		if (head && t[0]) {
			free(p->name[c]);
			p->name[c] = xstrdup(t);
		}
	}
	if (title[0])
		p->title = xstrdup(title);
	if (ns == 1 && kind != PL_PIE)
		p->legend = 0;
	for (r = 0; r < (p->by_point ? np : ns); r++) {
		static const int more[] = { 0x808080, 0x0000FF, 0xFF0000, 0x00FFFF, 0xFF00FF, 0xC0C0C0 };

		p->rgb[r] = r < 6 ? deck.m[SL->master]->accent[r] : more[r % 6];
	}
	p->font = deck.m[SL->master]->body.v[0].l.font;
	p->text = deck.m[SL->master]->text;
	p->dots = kind == PL_LINE || kind == PL_XY;
	return p;
}

void dlg_chart(void)
{
	static int kind, numbers, stacked;
	static char title[80];
	struct ui *d = ui_dialog(win, "Insert Chart"), *g, *r, *c_kind, *f_title, *k_num, *k_stack;
	struct plot *p;
	char t[120] = "";
	int i, k, ok;

	free(big);
	big = NULL;
	for (i = 0; i < NPLOT; i++)
		sprintf(t + strlen(t), "%s%s", i ? "|" : "", plot_names[i]);
	r = ui_row(d);
	ui_label(r, "Kind");
	c_kind = ui_choice(r, t, kind, NULL);
	ui_label(r, "Title");
	f_title = ui_field(r, title, 79, NULL);
	g = ui_grid(d, NCOLS);
	ui_gaps(g, 0, 2);
	for (i = 0; i < NROWS; i++)
		for (k = 0; k < NCOLS; k++) {
			f_cell[i][k] = ui_field(g, cell[i][k], 23, NULL);
			ui_width(f_cell[i][k], 72);
		}
	l_big = ui_label(d, "");
	ui_width(l_big, 300);
	r = ui_row(d);
	ui_button(r, "Take Cells from the Clipboard", from_clipboard);
	k_num = ui_check(r, "Numbers", numbers, NULL);
	ui_tip(k_num, "Write each number at its place");
	k_stack = ui_check(r, "Stacked", stacked, NULL);
	ui_ok_cancel(d);
	ui_focus(f_cell[0][1]);
	ok = ui_answer(d) == 1;
	kind = ui_value(c_kind);
	numbers = ui_value(k_num);
	stacked = ui_value(k_stack);
	snprintf(title, sizeof(title), "%s", ui_text(f_title));
	for (i = 0; i < NROWS; i++)
		for (k = 0; k < NCOLS; k++)
			snprintf(cell[i][k], sizeof(cell[i][k]), "%s", ui_text(f_cell[i][k]));
	ui_close(d);
	if (!ok)
		return;
	p = make_plot(kind, title);
	if (!p) {
		ui_message(win, "Chart", "There are no numbers to draw.");
		return;
	}
	p->numbers = numbers;
	p->stacked = stacked && kind != PL_PIE && kind != PL_XY;
	insert_chart(p);
	plot_free(p);
}

/* ---------- the ground ---------- */

void dlg_back(void)
{
	static char path[1024];
	struct ui *d = ui_dialog(win, "Background"), *g, *how, *a, *b, *all, *way;
	struct fill f = SL->back.kind == FL_AS_MASTER ? deck.m[SL->master]->back : SL->back;
	int ok, k, rest;

	k = SL->back.kind == FL_AS_MASTER ? 0 : f.kind == FL_BLEND ? 2 : f.kind == FL_PICT ? 3 : 1;
	g = ui_grid(d, 2);
	ui_label(g, "It is");
	how = ui_choice(g, "As in the design|One colour|A blend|A picture...", k, NULL);
	ui_label(g, "Colour");
	a = colour_choice(g, "White", f.kind == FL_PICT ? 0xFFFFFF : f.a);
	ui_label(g, "Blends into");
	b = colour_choice(g, "White", f.kind == FL_PICT ? 0xFFFFFF : f.b);
	ui_label(g, "Direction");
	way = ui_choice(g, "Down|To the right|From the middle", f.round ? 2 : f.angle == 0 && f.kind == FL_BLEND,
			NULL);
	all = ui_check(d, "All slides of this design", 0, NULL);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	k = ui_value(how);
	rest = ui_value(all);
	f.a = colour_answer(a, f.a);
	f.b = colour_answer(b, f.b);
	f.round = ui_value(way) == 2;
	f.angle = ui_value(way) == 1 ? 0 : 90;
	ui_close(d);
	if (!ok)
		return;
	if (f.a == NO_COLOUR)
		f.a = 0xFFFFFF;
	if (f.b == NO_COLOUR)
		f.b = 0xFFFFFF;
	f.kind = k == 0 ? FL_AS_MASTER : k == 1 ? FL_PLAIN : k == 2 ? FL_BLEND : FL_PICT;
	f.clear = 0;
	if (k != 3) {
		f.pict = NULL;
	} else {
		size_t n;
		const uchar *m;

		if (!ui_open_file(win, path, sizeof(path), "jpg jpeg png gif bmp"))
			return;
		m = map_file(path, &n);
		f.pict = m ? pict_new(m, n) : NULL;
		if (m)
			unmap_file(m, n);
		if (!f.pict || !f.pict->w) {
			ui_message(win, "Background", "This picture can't be read.");
			return;
		}
	}
	do_back(&f, rest);
}

/* ---------- where a click on a shape goes in the show ---------- */

void dlg_shape_link(void)
{
	static const char *const where[] = { "", "#next", "#previous", "#first", "#last", "#end" };
	const struct shape *s = pick_first();
	struct ui *d, *g, *how, *num, *addr;
	const char *u;
	char t[500];
	int k, n = 1, ok, i;

	if (!s)
		return;
	u = s->link ? links[s->link] : "";
	for (k = 0; k < 6 && strcmp(u, where[k]); k++)
		;
	if (k == 6 && link_slide(u) >= 0)
		n = link_slide(u) + 1;
	else if (k == 6)
		k = 7;
	d = ui_dialog(win, "Link");
	g = ui_grid(d, 2);
	ui_label(g, "A click in the show goes to");
	how = ui_choice(g, "Nothing|The next slide|The slide before|The first slide|The last slide|"
			"The end of the show|Slide number:|An address:", k, NULL);
	ui_label(g, "Slide");
	num = ui_number(g, n, 1, deck.n, NULL);
	ui_label(g, "Address");
	addr = ui_field(g, k == 7 ? u : "https://", 400, NULL);
	ui_width(addr, 220);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	k = ui_value(how);
	n = ui_value(num);
	snprintf(t, sizeof(t), "%s", ui_text(addr));
	ui_close(d);
	if (!ok)
		return;
	if (k < 6)
		strcpy(t, where[k]);
	else if (k == 6)
		snprintf(t, sizeof(t), "#page%d", n);
	k = t[0] ? link_id(t) : 0;
	text_close();
	deck_step(0);
	for (i = 0; i < SL->n; i++)
		if (is_picked(SL->s[i]->id))
			own_shape(sl, i)->link = k;
	changed_deck();
}

/* ---------- all the shapes ---------- */

#define ACROSS	8
#define SIZE	44
static int geo_at;
static struct ui *geo_name;

static void draw_shapes(struct ui *c, int x, int y, int w, int h)
{
	static struct outline o;
	static uchar px[(SIZE - 2) * (SIZE - 2)];
	int i, k, n = SIZE - 2;

	ui_fill(c, UI_WHITE, x, y, w, h);
	for (i = 0; i < G_FREE; i++) {
		int cx = i % ACROSS * SIZE, cy = i / ACROSS * SIZE, r, q;
		struct shape s = { .kind = SH_BOX, .geo = i, .adj = geo_usual(i) };

		if (cx >= x + w || cx + SIZE < x || cy >= y + h || cy + SIZE < y)
			continue;
		memset(px, i == geo_at ? 1 : 15, sizeof(px));
		s.w = 4000;
		s.h = i == G_OVAL || i == G_STAR || i == G_DONUT || i == G_HEART ? 4000 : 3000;
		geo_outline(&s, s.w, s.h, &o);
		/* its inside: which points have an odd number of edges beside them */
		for (r = 0; r < n; r++)
			for (q = 0; q < n; q++) {
				int fx = (q - 5) * 4000 / (n - 10), fy = (r - 5) * 4000 / (n - 10) -
					(4000 - s.h) / 2, in = 0, piece, a, b;

				for (piece = 0; piece < o.pieces; piece++)
					for (a = o.from[piece]; a < o.from[piece + 1]; a++) {
						b = a + 1 < o.from[piece + 1] ? a + 1 : o.from[piece];
						if ((o.y[a] > fy) != (o.y[b] > fy) &&
						    fx < o.x[a] + (o.x[b] - o.x[a]) * (long long)(fy - o.y[a]) /
						    (o.y[b] - o.y[a]))
							in ^= 1;
					}
				if (in)
					px[r * n + q] = i == geo_at ? 15 : 9;
			}
		for (k = 0; k < 1; k++)
			ui_pixels(c, cx + 1, cy + 1, n, n, px);
		ui_frame(c, UI_FACE, cx, cy, SIZE, SIZE);
	}
}

static void show_geo(struct ui *c, int i)
{
	int old = geo_at;

	if (i < 0 || i >= G_FREE || i == old)
		return;
	geo_at = i;
	ui_redraw_area(c, old % ACROSS * SIZE, old / ACROSS * SIZE, SIZE, SIZE);
	ui_redraw_area(c, i % ACROSS * SIZE, i / ACROSS * SIZE, SIZE, SIZE);
	ui_set_text(geo_name, geo_names[i].shown);
}

static void shapes_mouse(struct ui *c, const struct ui_mouse *m)
{
	if (m->what != UI_PRESS || m->x < 0 || m->x >= ACROSS * SIZE || m->y < 0)
		return;
	show_geo(c, m->y / SIZE * ACROSS + m->x / SIZE);
	if (m->clicks == 2)
		ui_done(c, 1);
}

static int shapes_key(struct ui *c, int key, int keys)
{
	(void)keys;
	switch (key) {
	case UI_KEY_LEFT:	show_geo(c, geo_at - 1); return 1;
	case UI_KEY_RIGHT:	show_geo(c, geo_at + 1); return 1;
	case UI_KEY_UP:		show_geo(c, geo_at - ACROSS); return 1;
	case UI_KEY_DOWN:	show_geo(c, geo_at + ACROSS); return 1;
	}
	return 0;
}

void dlg_shapes(void)
{
	struct ui *d = ui_dialog(win, "Shapes"), *c;
	int ok;

	c = ui_canvas(d, ACROSS * SIZE, (G_FREE + ACROSS - 1) / ACROSS * SIZE, draw_shapes);
	ui_on_mouse(c, shapes_mouse);
	ui_on_key(c, shapes_key);
	geo_name = ui_label(d, geo_names[geo_at].shown);
	ui_width(geo_name, 200);
	ui_ok_cancel(d);
	ui_focus(c);
	ok = ui_answer(d) == 1;
	ui_close(d);
	if (ok)
		draw_next(geo_at);
}

/* ---------- help ---------- */

void dlg_show_keys(void)
{
	ui_message(win, "Keys",
		"F2  the tool bar comes and goes\n"
		"F4  the side panel; F6  the list of slides\n"
		"F11  the whole screen for the slide; Esc goes back\n"
		"F5  the show, from the start; Shift+F5  from this slide\n"
		"F3, Shift+F3  find the next one, the one before\n"
		"\n"
		"Page Up, Page Down  another slide; Ctrl+M  a new one\n"
		"Tab, Shift+Tab  select the next shape, the one before\n"
		"Arrow keys  move it; with Ctrl only a little\n"
		"Enter  write in it; Esc  stop that, then select nothing\n"
		"Ctrl+G  make a group; Ctrl+Shift+G  take it apart\n"
		"Ctrl and the mouse wheel, Ctrl++, Ctrl+-  bigger and smaller\n"
		"\n"
		"Dragging with Shift keeps the proportions, or goes straight; "
		"with Ctrl it makes a copy.\n"
		"In a list, Tab and Shift+Tab change the level. In a table, Tab goes to "
		"the next cell; behind the last one it adds a row.\n"
		"\n"
		"In the show: Space, Right or a click goes on, Left goes back, a number "
		"and Enter goes to that slide, B makes the screen black, W white, Esc ends it.");
}
