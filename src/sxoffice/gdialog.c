/*
 * gdialog.c - the Spreadsheet's dialogs.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "grid.h"
#include "book.h"
#include "paper.h"

/* ---------- how cells look ---------- */

static struct ui *f_code, *f_sample;

static const char *const codes[] = {
	"General", "0", "0.00", "#,##0", "#,##0.00", "#,##0.00;[Red]-#,##0.00",
	"$#,##0", "$#,##0.00", "$#,##0.00;[Red]-$#,##0.00", "0%", "0.00%", "0.00E+00",
	"# ?/?", "# ?\?/??", "yyyy-mm-dd", "m/d/yyyy", "d/m/yyyy", "mmm d, yyyy",
	"dddd, mmmm d, yyyy", "mmm yyyy", "h:mm", "h:mm:ss", "h:mm AM/PM", "[h]:mm:ss",
	"yyyy-mm-dd hh:mm", "@"
};
#define NCODES	(int)(sizeof(codes) / sizeof(codes[0]))

/* what the active cell would look like */
static void sample(struct ui *w)
{
	const struct cell *c = cell_at(SH, SH->row, SH->col0);
	char t[200] = "";
	double v = 1234.5;
	struct str *s = NULL;
	int err, colour, type = c ? value_of(c, &v, &s, &err) : C_NONE;
	const char *code = ui_text(f_code);
	int id = fmt_id(code[0] ? code : "General");

	(void)w;
	if (type == C_STR)
		fmt_text(id, s->s, t, sizeof(t));
	else if (type != C_ERR)
		fmt_num(id, type == C_NUM ? v : 1234.5, t, sizeof(t), &colour);
	t[40] = 0;
	ui_set_text(f_sample, t);
}

static void take_code(struct ui *w)
{
	if (ui_value(w) >= 0) {
		ui_set_text(f_code, codes[ui_value(w)]);
		sample(w);
	}
}

void dlg_format(int page)
{
	struct ui *d = ui_dialog(win, "Cells"), *tabs = ui_tabs(d), *t, *r, *g, *l_codes, *l_font,
		*size, *colour, *back, *bold, *italic, *under, *strike, *ha, *va, *wrap, *ind,
		*where, *kind, *lcol;
	struct xf old = xfs[style_at(SH, SH->row, SH->col0)], x = old;
	const char *code = old.fmt ? fmts[old.fmt].code : "General", *dot;
	char s[16];
	int i, at = 0, mask = 0, ok, li, lk, lc;

	t = ui_tab(tabs, "Number");
	l_codes = ui_list(t, NULL, 9, take_code);
	ui_width(l_codes, 280);
	for (i = 0, at = -1; i < NCODES; i++) {
		ui_add(l_codes, codes[i]);
		if (!strcasecmp(codes[i], code))
			at = i;
	}
	g = ui_grid(t, 2);
	ui_label(g, "Format");
	f_code = ui_field(g, code, 100, sample);
	ui_label(g, "Looks like");
	f_sample = ui_label(g, "");
	ui_width(f_sample, 200);
	ui_set_value(l_codes, at);
	sample(NULL);

	t = ui_tab(tabs, "Letters");
	r = ui_row(t);
	l_font = ui_list(r, NULL, 8, NULL);
	ui_width(l_font, 160);
	for (i = 0, at = -1; i < NFAMILY; i++) {
		ui_add(l_font, family_name[i]);
		if (!strcmp(family_name[i], fontnames[old.font]))
			at = i;
	}
	if (at < 0)
		at = ui_add(l_font, fontnames[old.font]);
	ui_set_value(l_font, at);
	g = ui_col(r);
	r = ui_grid(g, 2);
	ui_label(r, "Size, points");
	snprintf(s, sizeof(s), old.size & 1 ? "%d.5" : "%d", old.size / 2);
	size = ui_field(r, s, 6, NULL);
	ui_width(size, 60);
	ui_label(r, "Colour");
	colour = colour_choice(r, "As usual", old.colour);
	ui_label(r, "Background");
	back = colour_choice(r, "None", old.back);
	bold = ui_check(g, "Bold", old.bold, NULL);
	italic = ui_check(g, "Italic", old.italic, NULL);
	under = ui_check(g, "Underline", old.under, NULL);
	strike = ui_check(g, "Strikethrough", old.strike, NULL);

	t = ui_tab(tabs, "Place");
	g = ui_grid(t, 2);
	ui_label(g, "Across");
	ha = ui_choice(g, "As usual|Left|Centre|Right", old.halign, NULL);
	ui_label(g, "Up and down");
	va = ui_choice(g, "At the bottom|In the middle|At the top", old.valign, NULL);
	ui_label(g, "Indent");
	ind = ui_number(g, old.indent, 0, 15, NULL);
	wrap = ui_check(t, "Several lines: long text goes on in the next line", old.wrap, NULL);

	t = ui_tab(tabs, "Lines");
	g = ui_grid(t, 2);
	ui_label(g, "Where");
	where = ui_choice(g, "Leave them|None|All|Around|Below|Above|Left|Right", 0, NULL);
	ui_label(g, "Line");
	kind = ui_choice(g, "Thin|Medium|Thick|Dots|Double", 0, NULL);
	ui_label(g, "Colour");
	lcol = colour_choice(g, "As usual", NO_COLOUR);

	ui_set_value(tabs, page);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	code = ui_text(f_code);
	if (strcmp(code, old.fmt ? fmts[old.fmt].code : "General")) {
		x.fmt = !code[0] || !strcasecmp(code, "General") ? 0 : fmt_id(code);
		mask |= X_FMT;
	}
	i = ui_value(l_font);
	if (i >= 0 && strcmp(ui_row_text(l_font, i), fontnames[old.font])) {
		x.font = font_num(ui_row_text(l_font, i));
		mask |= X_FONT;
	}
	i = 2 * atoi(ui_text(size));
	dot = strchr(ui_text(size), '.');
	if (dot && dot[1] == '5')
		i++;
	if (i >= 4 && i <= 250)
		x.size = i;
	x.colour = colour_answer(colour, old.colour);
	x.back = colour_answer(back, old.back);
	x.bold = ui_value(bold);
	x.italic = ui_value(italic);
	x.under = ui_value(under);
	x.strike = ui_value(strike);
	x.halign = ui_value(ha);
	x.valign = ui_value(va);
	x.indent = ui_value(ind);
	x.wrap = ui_value(wrap);
	if (x.size != old.size) mask |= X_SIZE;
	if (x.colour != old.colour) mask |= X_COLOUR;
	if (x.back != old.back) mask |= X_BACK;
	if (x.bold != old.bold) mask |= X_BOLD;
	if (x.italic != old.italic) mask |= X_ITALIC;
	if (x.under != old.under) mask |= X_UNDER;
	if (x.strike != old.strike) mask |= X_STRIKE;
	if (x.halign != old.halign) mask |= X_HALIGN;
	if (x.valign != old.valign) mask |= X_VALIGN;
	if (x.indent != old.indent) mask |= X_INDENT;
	if (x.wrap != old.wrap) mask |= X_WRAP;
	li = ui_value(where);
	lk = ui_value(kind);
	lc = colour_answer(lcol, NO_COLOUR);
	ui_close(d);
	f_code = f_sample = NULL;
	if (!ok)
		return;
	if (mask && li)
		step_begin("Cells");
	if (mask)
		set_look(mask, &x);
	if (li)
		set_lines(li - 1, LN_THIN + lk, lc);
	if (mask && li) {
		step_end();
		changed();
	}
}

void dlg_size(int cols)
{
	struct ui *d = ui_dialog(win, cols ? "Column Width" : "Row Height"), *g, *f, *fit;
	struct sheet *s = SH;
	struct area a;
	int was = cols ? col_width(s, s->col0) : row_high(s, s->row), v, ok, need;

	g = ui_grid(d, 2);
	f = asked(g, cols ? "Width" : "Height", was);
	fit = ui_check(d, "As much as the text needs", 0, NULL);
	ui_ok_cancel(d);
	ui_focus(f);
	ui_select_all(d);
	ok = ui_answer(d) == 1;
	v = answer(f, was, 0, 20000);
	need = ui_value(fit);
	ui_close(d);
	if (!ok || (v == was && !need && one_cell()))
		return;
	selection(&a);
	do_size(cols, cols ? a.c0 : a.r0, cols ? a.c1 : a.r1, need ? -1 : v);
}

void dlg_paste(void)
{
	struct ui *d = ui_dialog(win, "Paste Special"), *r;
	static const uchar what[] = { PS_ALL, PS_VALUES, PS_FORMULAS, PS_LOOKS, PS_TURNED };
	int ok, v;

	r = ui_radio(d, "Everything|Values: what the formulas gave|Values and formulas, no looks|"
		     "Looks only|Rows as columns, with the values", 1, NULL);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	v = ui_value(r);
	ui_close(d);
	if (ok && v >= 0)
		do_paste(what[v]);
}

/* ---------- sorting, the filter ---------- */

static void add_columns(struct ui *w, const struct area *a, int head)
{
	int c;

	for (c = a->c0; c <= a->c1 && c < a->c0 + 200; c++) {
		char t[80] = "", n[12], o[100];

		col_name(n, c);
		if (head)
			cell_text(SH, a->r0, c, t, sizeof(t));
		if (t[0])
			snprintf(o, sizeof(o), "%.40s", t);
		else
			snprintf(o, sizeof(o), "Column %s", n);
		for (n[0] = 0; strchr(o, '\t') || strchr(o, '\n'); )
			*(strchr(o, '\t') ? strchr(o, '\t') : strchr(o, '\n')) = ' ';
		ui_add(w, o);
	}
}

static struct ui *k_col[3], *k_head;
static struct area sorted;

static void new_heads(struct ui *w)
{
	int i, v;

	for (i = 0; i < 3; i++) {
		v = ui_value(k_col[i]);
		ui_clear(k_col[i]);
		if (i)
			ui_add(k_col[i], "-");
		add_columns(k_col[i], &sorted, ui_value(w));
		ui_set_value(k_col[i], v);
	}
}

void dlg_sort(void)
{
	struct ui *d, *g, *way[3], *big;
	struct sort_key k[3];
	int i, n = 0, ok, mc;

	if (!block(&sorted) || sorted.r0 == sorted.r1) {
		say("Nothing to sort");
		return;
	}
	d = ui_dialog(win, "Sort");
	g = ui_grid(d, 3);
	for (i = 0; i < 3; i++) {
		ui_label(g, i ? "then by" : "Sort by");
		k_col[i] = ui_choice(g, "", -1, NULL);
		ui_width(k_col[i], 180);
		way[i] = ui_choice(g, "Smallest first|Largest first", 0, NULL);
	}
	k_head = ui_check(d, "The first row has the names of the columns", has_head(&sorted), new_heads);
	big = ui_check(d, "Capitals and small letters are different", 0, NULL);
	new_heads(k_head);
	i = SH->col0 - sorted.c0;
	ui_set_value(k_col[0], i < 0 || i > sorted.c1 - sorted.c0 ? 0 : i);
	ui_set_value(k_col[1], 0);
	ui_set_value(k_col[2], 0);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	for (i = 0; i < 3; i++) {
		int v = ui_value(k_col[i]) - !!i;

		if (v < 0)
			continue;
		k[n].at = sorted.c0 + v;
		k[n++].down = ui_value(way[i]);
	}
	if (ui_value(k_head))
		sorted.r0++;
	mc = ui_value(big);
	ui_close(d);
	if (ok && n)
		sort_area(&sorted, k, n, 0, mc);
}

static int by_text(const void *a, const void *b)
{
	const char *p = *(char *const *)a, *q = *(char *const *)b;
	char *e, *g;
	double v = strtod(p, &e), w = strtod(q, &g);

	/* numbers as numbers */
	if (e > p && !*e && g > q && !*g && v != w)
		return v < w ? -1 : 1;
	return strcasecmp(p, q) ? strcasecmp(p, q) : strcmp(p, q);
}

#define MOSTV	2000			/* values to choose from */

void dlg_filter(int col)
{
	struct sheet *s = SH;
	struct ui *d, *l;
	char **v = xalloc(MOSTV * sizeof(*v)), t[600];
	const char *is = NULL;
	int i, r, n = 0, at, ok;

	for (i = 0; i < s->ncrit; i++)
		if (s->crit[i].col == col)
			is = s->crit[i].is;
	for (r = s->filt.r0 + 1; r <= s->filt.r1 && n < MOSTV; r++) {
		t[0] = 0;
		cell_text(s, r, col, t, sizeof(t));
		if (n && !strcmp(v[n - 1], t))
			continue;
		v[n++] = xstrdup(t);
		if (n == MOSTV || r == s->filt.r1) {	/* each only once */
			int k = 0;

			qsort(v, n, sizeof(*v), by_text);
			for (i = 0; i < n; i++)
				if (k && !strcmp(v[k - 1], v[i]))
					free(v[i]);
				else
					v[k++] = v[i];
			n = k;
		}
	}
	/* the last ones may have been skipped, and nothing sorted yet */
	qsort(v, n, sizeof(*v), by_text);
	for (i = r = 0; i < n; i++)
		if (r && !strcmp(v[r - 1], v[i]))
			free(v[i]);
		else
			v[r++] = v[i];
	n = r;
	col_name(t, col);
	d = ui_dialog(win, "Filter");
	ui_textf(ui_label(d, "Show only the rows with this in column AAAA:"),
		 "Show only the rows with this in column %s:", t);
	l = ui_list(d, NULL, 10, NULL);
	ui_width(l, 260);
	ui_add(l, "(All)");
	at = 0;
	for (i = 0; i < n; i++) {
		char *q, o[80];

		if (is && !strcmp(v[i], is))
			at = i + 1;
		snprintf(o, sizeof(o), "%.70s", v[i][0] ? v[i] : "(Empty)");
		for (q = o; *q; q++)
			if (*q == '\n' || *q == '\t')
				*q = ' ';
		ui_add(l, o);
	}
	ui_set_value(l, at);
	ui_on_open(l, NULL);
	ui_ok_cancel(d);
	ui_focus(l);
	ok = ui_answer(d) == 1;
	at = ui_value(l);
	ui_close(d);
	if (ok && at >= 0) {
		int k;

		step_begin("Filter");
		keep_sheet(s);
		for (i = k = 0; i < s->ncrit; i++) {
			if (s->crit[i].col == col)
				free(s->crit[i].is);
			else
				s->crit[k++] = s->crit[i];
		}
		s->ncrit = k;
		if (at > 0) {
			GROW(s->crit, s->ncrit, s->critcap);
			s->crit[s->ncrit].col = col;
			s->crit[s->ncrit++].is = xstrdup(v[at - 1]);
		}
		filter_apply(s);
		step_end();
		changed();
	}
	for (i = 0; i < n; i++)
		free(v[i]);
	free(v);
}

/* ---------- the paper ---------- */

static void area_text(char *o, const struct area *a)
{
	char t[20];

	ref_name(o, a->r0, a->c0, 0);
	ref_name(t, a->r1, a->c1, 0);
	strcat(strcat(o, ":"), t);
}

void dlg_page(void)
{
	struct ui *d = ui_dialog(win, "Page Setup"), *g, *paper, *way, *fit, *lines, *heads, *what;
	struct sheet *s = SH;
	struct area a, p = s->print;
	char t[60] = "";
	int ok, sheet = s->id, bad = 0;

	if (p.r0 >= 0)
		area_text(t, &p);
	g = ui_grid(d, 2);
	ui_label(g, "Paper");
	paper = ui_choice(g, "Letter|A4", s->a4 != 0, NULL);
	ui_label(g, "Way round");
	way = ui_choice(g, "Upright|Sideways", s->landscape != 0, NULL);
	ui_label(g, "Print only");
	what = ui_field(g, t, 40, NULL);
	ui_width(what, 120);
	ui_tip(what, "Such as A1:F40. Empty: all of the sheet");
	fit = ui_check(d, "Smaller, so that all columns fit on a page", s->fit != 0, NULL);
	lines = ui_check(d, "Print the grid lines", s->print_grid != 0, NULL);
	heads = ui_check(d, "Print the row numbers and column letters", s->print_heads != 0, NULL);
	ok = paper_pages();
	ui_textf(ui_label(d, "This sheet takes 10000 pages now."), ok == 1 ?
		 "This sheet takes one page now." : "This sheet takes %d pages now.", ok);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	if (ok) {
		p.r0 = -1;
		if (ui_text(what)[0]) {
			if (read_area(ui_text(what), &a, &sheet) && sheet == s->id)
				p = a;
			else
				bad = 1;
		}
		step_begin("Page Setup");
		keep_sheet(s);
		s->a4 = ui_value(paper);
		s->landscape = ui_value(way);
		s->fit = ui_value(fit);
		s->print_grid = ui_value(lines);
		s->print_heads = ui_value(heads);
		if (!bad)
			s->print = p;
		step_end();
	}
	ui_close(d);
	if (ok)
		changed();
	if (bad)
		ui_message(win, "Page Setup", "That is no area of this sheet. Write one like A1:F40.");
}

/* ---------- names ---------- */

static struct ui *l_names, *f_name, *f_area;
static int *name_at;

static void list_names(void)
{
	int i, n = 0;

	ui_clear(l_names);
	name_at = xrealloc(name_at, (nnames + 1) * sizeof(int));
	for (i = 0; i < nnames; i++) {
		struct buf b = { 0, 0, 0 };

		if (!names[i].code || (names[i].sheet >= 0 && names[i].sheet != SH->id))
			continue;
		buf_add(&b, names[i].name, -1);
		buf_add(&b, "\t", 1);
		code_write(names[i].code, P_USER, OWN, 0, 0, &b);
		ui_add(l_names, b.s);
		buf_free(&b);
		name_at[n++] = i;
	}
}

static void pick_name(struct ui *w)
{
	int i = ui_value(w);
	struct buf b = { 0, 0, 0 };

	if (i < 0)
		return;
	i = name_at[i];
	code_write(names[i].code, P_USER, OWN, 0, 0, &b);
	ui_set_text(f_name, names[i].name);
	ui_set_text(f_area, b.s ? b.s : "");
	buf_free(&b);
}

static int good_name(const char *s)
{
	int r, c, f, i = 0;
	const char *e = s + strlen(s);

	if (!*s || (*s >= '0' && *s <= '9') || read_ref(s, e, &r, &c, &f) == e - s)
		return 0;
	for (; s[i]; i++)
		if (!((s[i] & 0x80) || (s[i] >= '0' && s[i] <= '9') || s[i] == '_' ||
		      s[i] == '.' || (upper(s[i]) >= 'A' && upper(s[i]) <= 'Z')))
			return 0;
	return 1;
}

static void press_set(struct ui *w)
{
	const char *n = ui_text(f_name), *a = ui_text(f_area);
	struct code *c;
	int bad;

	if (!good_name(n)) {
		ui_message(ui_window_of(w), "Names", "A name is one word that begins with a letter, "
			   "such as Prices, and not like a cell's.");
		return;
	}
	c = code_read(a + (*a == '='), -1, P_USER, OWN, 0, 0, &bad);
	if (!c) {
		ui_message(ui_window_of(w), "Names", "What it stands for is written like "
			   "$A$1:$A$20, or as a formula.");
		return;
	}
	step_begin("Name");
	set_name(n, -1, c);
	step_end();
	list_names();
	changed();
}

static int name_key(struct ui *w, int key, int keys)
{
	(void)keys;
	if (key != UI_KEY_ENTER)
		return 0;
	press_set(w);
	return 1;
}

static void press_drop(struct ui *w)
{
	int i = ui_value(l_names);

	(void)w;
	if (i < 0)
		return;
	step_begin("Remove Name");
	set_name(names[name_at[i]].name, names[name_at[i]].sheet, NULL);
	step_end();
	list_names();
	changed();
}

static void press_done(struct ui *w)
{
	ui_done(w, 1);
}

void dlg_names(void)
{
	struct ui *d = ui_dialog(win, "Names"), *g, *r;
	struct area a;
	struct buf b = { 0, 0, 0 };
	char t[30], u[30];

	ui_wrap(ui_label(d, "A name can be used in formulas in place of the cells: =SUM(Prices)"), 300);
	l_names = ui_list(d, "Name:110|Stands for", 6, pick_name);
	ui_width(l_names, 320);
	g = ui_grid(d, 2);
	ui_label(g, "Name");
	f_name = ui_field(g, "", 40, NULL);
	ui_label(g, "Stands for");
	selection(&a);
	sheet_quote(SH->name, &b);
	ref_name(t, a.r0, a.c0, 3);
	ref_name(u, a.r1, a.c1, 3);
	buf_add(&b, "!", 1);
	buf_add(&b, t, -1);
	if (strcmp(t, u)) {
		buf_add(&b, ":", 1);
		buf_add(&b, u, -1);
	}
	f_area = ui_field(g, b.s, 300, NULL);
	buf_free(&b);
	ui_on_key(f_name, name_key);
	ui_on_key(f_area, name_key);
	list_names();
	r = ui_row(d);
	ui_button(r, "Set", press_set);
	ui_button(r, "Remove", press_drop);
	ui_space(r);
	ui_button(r, "Close", press_done);
	ui_focus(f_name);
	ui_answer(d);
	ui_close(d);
}

/* ---------- charts, sheets, the keys ---------- */

void dlg_chart(struct chart *c)
{
	struct ui *d, *g, *kind, *data, *by, *head, *side, *title, *legend, *stack;
	struct sheet *s = SH;
	struct chart n;
	struct area a;
	char t[400] = "";
	int ok, sheet, id = c ? c->id : 0, bad = 0, i;

	memset(&n, 0, sizeof(n));
	if (c) {
		n = *c;
		a = c->data;
		sheet = c->data_sheet;
	} else {
		if (!block(&a) || (a.r0 == a.r1 && a.c0 == a.c1)) {
			ui_message(win, "Chart", "Select the cells with the numbers first, "
				   "with the names beside and above them.");
			return;
		}
		sheet = s->id;
		n.head = has_head(&a);
		for (i = a.r0 + n.head; i <= a.r1; i++) {
			const struct cell *q = cell_at(s, i, a.c0);

			if (q && q->type == C_STR && a.c0 < a.c1) {
				n.side = 1;
				break;
			}
			if (q && q->type == C_NUM && fmts[xfs[q->style].fmt].kind == K_DATE &&
			    a.c0 < a.c1)
				n.side = 1;
		}
		if (!n.head && n.side && a.r0 < a.r1) {	/* names above, none at the corner */
			const struct cell *q = cell_at(s, a.r0, a.c0 + 1);

			n.head = q && q->type == C_STR;
		}
		n.by_rows = a.c1 - a.c0 > a.r1 - a.r0;
		n.legend = 1;
	}
	if (sheet != s->id && sheet >= 0 && sheet < nids && by_id[sheet]) {
		struct buf b = { 0, 0, 0 };

		sheet_quote(by_id[sheet]->name, &b);
		snprintf(t, sizeof(t) - 60, "%s!", b.s);
		buf_free(&b);
	}
	area_text(t + strlen(t), &a);
	d = ui_dialog(win, "Chart");
	g = ui_grid(d, 2);
	ui_label(g, "Kind");
	kind = ui_choice(g, "Columns|Bars|Lines|Areas|Pie|Points (x and y)", n.kind, NULL);
	ui_label(g, "Title");
	title = ui_field(g, n.title ? n.title : "", 100, NULL);
	ui_width(title, 200);
	ui_label(g, "Cells");
	data = ui_field(g, t, 300, NULL);
	ui_label(g, "One colour is");
	by = ui_choice(g, "A column of them|A row of them", n.by_rows, NULL);
	head = ui_check(d, "The first row has names", n.head, NULL);
	side = ui_check(d, "The first column has names (or the x of points)", n.side, NULL);
	legend = ui_check(d, "Say what the colours are", n.legend, NULL);
	stack = ui_check(d, "One on top of the other", n.stacked, NULL);
	ui_ok_cancel(d);
	ok = ui_answer(d) == 1;
	n.kind = ui_value(kind);
	n.by_rows = ui_value(by);
	n.head = ui_value(head);
	n.side = ui_value(side);
	n.legend = ui_value(legend);
	n.stacked = ui_value(stack);
	n.data_sheet = s->id;
	if (!read_area(ui_text(data), &n.data, &n.data_sheet))
		bad = 1;
	snprintf(t, sizeof(t), "%s", ui_text(title));
	ui_close(d);
	if (!ok)
		return;
	if (bad) {
		ui_message(win, "Chart", "The cells are written like A1:C12.");
		return;
	}
	step_begin(id ? "Chart" : "Insert Chart");
	keep_charts(s);
	for (c = s->charts; c && c->id != id; c = c->next)
		;
	if (!c) {
		c = chart_new(s);
		n.next = NULL;
		n.id = c->id;
		/* beside the numbers, if that is in sight, or else in the middle */
		n.row = a.r0 > s->top ? a.r0 : s->top;
		n.col = a.c1 + 1;
		n.dx = n.dy = 200;
		n.w = 5400;
		n.h = 3600;
		{
			int x, y, w, h;

			if (n.col >= MAXCOL - 10 || !grid_place(n.row, n.col, &x, &y, &w, &h) ||
			    x + grid_px(3000) > ui_width_of(grid)) {
				n.col = s->left;
				n.row = s->top + 2;
				if (n.row < a.r1 + 1 && a.r1 + 1 - s->top < grid_page(0) / 2)
					n.row = a.r1 + 1;
			}
		}
	} else {
		n.next = c->next;
		n.id = c->id;
		free(c->title);
	}
	*c = n;
	c->title = t[0] ? xstrdup(t) : NULL;
	step_end();
	chart_sel = c;
	changed();
	ui_focus(grid);
}

void dlg_sheet(void)
{
	char t[100];
	struct sheet *s = SH;

	snprintf(t, sizeof(t), "%.99s", s->name);
	if (!ui_prompt(win, "Rename Sheet", "Name:", t, sizeof(t)) || !strcmp(t, s->name))
		return;
	if (!name_ok(t) || (sheet_find(t, strlen(t)) >= 0 && sheet_find(t, strlen(t)) != s->id)) {
		ui_message(win, "Rename Sheet", "This name can't be used: it is taken, or it has one "
			   "of these in it: [ ] * ? : / \\");
		return;
	}
	step_begin("Rename Sheet");
	set_sheet(s, t, now, s->hidden);
	step_end();
	changed();
}

void dlg_keys(void)
{
	ui_message(win, "Keys",
		"F2\tedit the cell\t\tF4\tin a formula: A1, $A$1, ...\n"
		"Enter, Tab\tto the next cell\t\tAlt+Enter\ta new line in the cell\n"
		"Ctrl+arrows\tto the end of the data\t\tShift+arrows\tselect\n"
		"Ctrl+Space\tthe whole column\t\tShift+Space\tthe whole row\n"
		"Ctrl+Home, End\tthe first, last cell\t\tCtrl+PgUp, PgDn\tother sheets\n"
		"Alt+=\ta sum\t\tCtrl+;\tthe date\n"
		"F4\tside panel\t\tF6\ttool bar\n"
		"F7\tformula line\t\tF11\tfull screen\n\n"
		"In a formula, click cells or use the arrow keys to write their names.");
}
