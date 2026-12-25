/*
 * sxwrite.c - the Word Processor: the window, its menus, the files, the keys
 * and the mouse.
 *
 *	sxwrite [FILE]
 *
 * It opens and saves LibreOffice's .odt, Word's .docx and plain text, and
 * writes PDF files, which is also how it prints. The screen belongs to the
 * document: the tool bar (F2), the side panel (F4) and the bar for finding
 * are only there while they are wanted, and F11 gives the document the whole
 * screen. The three little buttons at the end of the menu bar do the same.
 *
 * What the parts are: write.h, doc.h and office.h.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "nano-X.h"
#include "write.h"
#include "icons.h"

static struct pos kept_at;		/* the caret in the body, while a header
					 * is edited */

/* ---------- what the window says ---------- */

static void show_page(void)
{
	char t[40];

	if (!story[BODY].n)
		return;
	if (cur == BODY)
		snprintf(t, sizeof(t), "Page %d of %d", view_page() + 1, npages);
	else
		strcpy(t, cur == HEADER ? "Header" : "Footer");
	tell(t);
}

static void idle(struct ui *w)
{
	(void)w;
	panel_idle();
}

void moved(int seen)
{
	view_update();
	if (seen)
		view_caret();
	show_page();
	bars_sync();
	if (show_panel(-1))
		ui_after(600, idle, NULL);
}

void changed(void)
{
	moved(1);
	app_title();
}

/* ---------- files ---------- */

/* everything about the window begins anew */
static void new_view(void)
{
	caret = mark = POS(0, 0);
	caret_end = 0;
	typing = -1;
	view_new();
	ui_scroll_to(view, 0, 0);
	bars_new();
	view_update();
	show_page();
	bars_sync();
	panel_idle();
}

static void new_doc(void)
{
	doc_new();
	doc_ready();
}

static void lay_part(int percent)
{
	static int last;
	char t[40];

	if (percent / 5 == last / 5)
		return;
	last = percent;
	snprintf(t, sizeof(t), "Pages... %d%%", percent);
	hold_on(t);
}

/* what is in the file goes by its content, not its name; NULL or what is wrong */
static const char *read_file(const char *path)
{
	const char *e = ending(path);
	struct zip *z = zip_open(path);
	int word;

	if (z) {
		word = zip_has(z, "word/document.xml") || !strcasecmp(e, "docx");
		zip_close(z);
		return (word ? docx_read(path) : odt_read(path)) ? NULL :
			"It is not a document of LibreOffice or Word, or it is damaged.";
	}
	if (!strcasecmp(e, "pdf"))
		return "PDF files open in the PDF Reader.";
	if (!strcasecmp(e, "doc") || !strcasecmp(e, "rtf"))
		return "This is an older kind of document. Save it as .docx or .odt on a PC.";
	return txt_read(path) ? NULL : "It is not a text file, a .odt or a .docx.";
}

static const char *read_doc(const char *path)
{
	const char *why = read_file(path);

	if (why)
		return why;
	if (lie >= 0 && lie != (page.w > page.h)) {
		int w = page.w;

		page.w = page.h;
		page.h = w;
	}
	lay(win ? lay_part : NULL);
	return NULL;
}

static const char *loses(const char *e)
{
	return strcasecmp(e, "txt") ? NULL :
		"A text file keeps the words only: no fonts, no pictures, no tables.";
}

static int write_pdf(const char *path)
{
	int ok = pdf_write(path);

	if (win) {				/* page numbers were counted anew */
		view_new();
		moved(0);
	}
	return ok;
}

static int write_file(const char *path)
{
	const char *e = ending(path);

	return !strcasecmp(e, "docx") ? docx_write(path) : !strcasecmp(e, "txt") ? txt_write(path) :
		!strcasecmp(e, "pdf") ? write_pdf(path) : odt_write(path);
}

/* ---------- the menus ---------- */

static struct ui_item m_file[], m_edit[], m_view[], m_format[], m_table[], m_tools[];

DO(c_undo, do_undo(0))
DO(c_redo, do_undo(1))
DO(c_cut, do_cut())
DO(c_copy, do_copy())
DO(c_paste, do_paste())
DO(c_all, do_select_all())
DO(c_find, find_open(0))
DO(c_replace, find_open(1))
DO(c_next, find_again(0))
DO(c_previous, find_again(1))

/* the place in the text that is at the top stays there */
static void again(void)
{
	int end, x, y, h;
	struct pos top = view_at(ui_scroll_x(view) + 20, ui_scroll_y(view) + 20, &end), c = caret;
	struct pos m = mark;
	int e = caret_end;

	view_new();
	caret = top;
	caret_end = 0;
	view_place(&x, &y, &h);
	caret = c;
	mark = m;
	caret_end = e;
	ui_scroll_to(view, 0, y - 20);
	view_update();
	show_page();
}

void set_zoom(int percent)
{
	view_zoom = percent;
	ui_set_setting_int("zoom", percent);
	again();
}

static void step_zoom(int d)
{
	static const short z[] = { 67, 75, 85, 100, 120, 150, 200 };
	int i;

	if (d > 0) {
		for (i = 0; i < 6 && z[i] <= view_scale + 2; i++)
			;
	} else {
		for (i = 6; i > 0 && z[i] >= view_scale - 2; i--)
			;
	}
	set_zoom(z[i]);
}

static void press_paper(struct ui *w)
{
	(void)w;
	if (cur != BODY)
		edit_story(BODY);
	view_paper = !view_paper;
	ui_set_setting_int("paper", view_paper);
	again();
}

void edit_story(int st)
{
	if (st == cur)
		return;
	edit_stop();
	if (cur == BODY)
		kept_at = caret;
	cur = st;
	if (!ST.n) {
		doc_add(st, para_new(par_id(&styles[S_NORMAL].p), look_id(&styles[S_NORMAL].l)));
	} else if (st == BODY) {
		int k;

		/* one that stayed empty isn't there */
		for (k = HEADER; k <= FOOTER; k++)
			if (story[k].n == 1 && !story[k].p[0]->n && !can_undo(0) && !can_undo(1)) {
				para_free(story[k].p[0]);
				story[k].n = 0;
			}
	}
	caret = mark = st == BODY && kept_at.p < ST.n ? kept_at : POS(0, 0);
	if (caret.i > ST.p[caret.p]->n)
		caret.i = mark.i = 0;
	caret_end = 0;
	typing = -1;
	view_new();
	moved(1);
}

DO(c_zoom_in, step_zoom(1))
DO(c_zoom_out, step_zoom(-1))
DO(c_zoom_fit, set_zoom(0))
static void c_smooth(struct ui *w)
{
	(void)w;
	smooth_text = !smooth_text;
	ui_set_setting_int("smooth", smooth_text);
	ui_redraw(view);
}

DO(c_zoom_100, set_zoom(100))
DO(c_header, edit_story(cur == HEADER ? BODY : HEADER))
DO(c_footer, edit_story(cur == FOOTER ? BODY : FOOTER))
DO(c_headings, panel_page(PN_HEADINGS); show_buttons())

static void c_picture(struct ui *w)
{
	static char path[1024];

	(void)w;
	if (!ui_open_file(win, path, sizeof(path), "jpg jpeg png gif bmp"))
		return;
	hold_on("Picture...");
	unsay();
	if (!insert_picture(path))
		ui_message(win, "Picture", "This picture can't be read.");
}

static void c_date(struct ui *w)
{
	time_t now = time(NULL);
	char t[60];
	u16 s[60];
	int n;

	(void)w;
	strftime(t, sizeof(t), "%B %e, %Y", localtime(&now));
	{					/* no two spaces before a small day */
		char *d = strstr(t, "  ");

		if (d)
			memmove(d, d + 1, strlen(d));
	}
	n = u16_of(t, strlen(t), s);
	type(s, n, E_OTHER);
}

DO(c_table, dlg_table())
DO(c_break, insert_break())
DO(c_link, dlg_link())
DO(c_sign, dlg_sign())
DO(c_pageno, insert_obj(O_PAGE))
DO(c_pagecount, insert_obj(O_PAGES))

DO(c_bold, toggle_look(L_BOLD))
DO(c_italic, toggle_look(L_ITALIC))
DO(c_under, toggle_look(L_UNDER))
DO(c_strike, toggle_look(L_STRIKE))

static void script(int v)
{
	struct look l;

	look_here(&l);
	l.script = l.script == v ? 0 : v;
	set_look(L_SCRIPT, &l);
}
DO(c_super, script(1))
DO(c_sub, script(2))
DO(c_font, dlg_font())
DO(c_spacing, dlg_spacing())
DO(c_plain, do_plain())
DO(c_paragraph, dlg_paragraph())
DO(c_list, dlg_list())
DO(c_styles, panel_page(PN_STYLES); show_buttons())
DO(c_page, dlg_page())
DO(c_size, dlg_picture())

static void align(int a)
{
	struct par p;

	memset(&p, 0, sizeof(p));
	p.align = a;
	set_pars(P_ALIGN, &p);
}

DO(c_above, table_do(T_ABOVE))
DO(c_below, table_do(T_BELOW))
DO(c_left, table_do(T_LEFT))
DO(c_right, table_do(T_RIGHT))
DO(c_norow, table_do(T_NOROW))
DO(c_nocol, table_do(T_NOCOL))
DO(c_notable, table_do(T_NOTABLE))
DO(c_lines, table_do(T_LINES))
DO(c_cell, dlg_cell())

DO(c_words, dlg_words())
DO(c_correct, ui_set_setting_int("correct", !ui_setting_int("correct", 1)))
DO(c_keys, dlg_keys())
DO(c_about, ui_message(win, "About", "Word Processor for SX-Linux\n\n"
		       "It opens and saves LibreOffice's .odt, Word's .docx and text files."))

enum { MF_RECENT = 9 };
static struct ui_item m_file[] = {
	{ "New", "Ctrl+N", c_new, 0, 0 },
	{ "Open...", "Ctrl+O", c_open, 0, 0 },
	{ "Save", "Ctrl+S", c_save, 0, 0 },
	{ "Save As...", 0, c_save_as, 0, 0 },
	UI_LINE,
	{ "Page Setup...", 0, c_page, 0, 0 },
	{ "Save as PDF...", 0, c_pdf, 0, 0 },
	{ "Print...", "Ctrl+P", c_print, 0, 0 },
	UI_LINE,
	/* the files that were open last come in between, see menus() */
	{ "Exit", 0, ui_exit, 0, 0 },
	UI_END, UI_END, UI_END, UI_END, UI_END, UI_END
};
enum { ME_UNDO, ME_REDO, ME_CUT = 3, ME_COPY, ME_PASTE };
static struct ui_item m_edit[] = {
	{ "Undo", "Ctrl+Z", c_undo, 0, 0 },
	{ "Redo", "Ctrl+Y", c_redo, 0, 0 },
	UI_LINE,
	{ "Cut", "Ctrl+X", c_cut, 0, 0 },
	{ "Copy", "Ctrl+C", c_copy, 0, 0 },
	{ "Paste", "Ctrl+V", c_paste, 0, 0 },
	{ "Select All", "Ctrl+A", c_all, 0, 0 },
	UI_LINE,
	{ "Find...", "Ctrl+F", c_find, 0, 0 },
	{ "Find Next", "F3", c_next, 0, 0 },
	{ "Find Previous", "Shift+F3", c_previous, 0, 0 },
	{ "Replace...", "Ctrl+H", c_replace, 0, 0 },
	UI_END
};
enum { MV_TOOLS, MV_PANEL, MV_FULL, MV_PAPER = 4, MV_FIT = 8, MV_SMOOTH = 10, MV_HEADER = 12, MV_FOOTER };
static struct ui_item m_view[] = {
	{ "Tool Bar", "F2", press_tools, 0, 0 },
	{ "Side Panel", "F4", press_panel, 0, 0 },
	{ "Full Screen", "F11", press_full, 0, 0 },
	UI_LINE,
	{ "Whole Pages", "F6", press_paper, 0, 0 },
	UI_LINE,
	{ "Bigger", "Ctrl++", c_zoom_in, 0, 0 },
	{ "Smaller", "Ctrl+-", c_zoom_out, 0, 0 },
	{ "As Wide as the Window", 0, c_zoom_fit, 0, 0 },
	{ "Full Size", 0, c_zoom_100, 0, 0 },
	{ "Smooth Letters", 0, c_smooth, 0, 0 },
	UI_LINE,
	{ "Header", 0, c_header, 0, 0 },
	{ "Footer", 0, c_footer, 0, 0 },
	{ "Headings", "F5", c_headings, 0, 0 },
	UI_END
};
enum { MI_BREAK = 2 };
static struct ui_item m_insert[] = {
	{ "Picture...", 0, c_picture, 0, 0 },
	{ "Table...", 0, c_table, 0, 0 },
	{ "New Page", "Ctrl+Enter", c_break, 0, 0 },
	UI_LINE,
	{ "Link...", "Ctrl+K", c_link, 0, 0 },
	{ "Special Character...", 0, c_sign, 0, 0 },
	{ "Date", 0, c_date, 0, 0 },
	{ "Page Number", 0, c_pageno, 0, 0 },
	{ "Number of Pages", 0, c_pagecount, 0, 0 },
	UI_END
};
static struct ui_item m_format[] = {
	{ "Bold", "Ctrl+B", c_bold, 0, 0 },
	{ "Italic", "Ctrl+I", c_italic, 0, 0 },
	{ "Underline", "Ctrl+U", c_under, 0, 0 },
	{ "Strikethrough", 0, c_strike, 0, 0 },
	{ "Superscript", 0, c_super, 0, 0 },
	{ "Subscript", 0, c_sub, 0, 0 },
	{ "Font...", "Ctrl+D", c_font, 0, 0 },
	{ "Letter Spacing...", 0, c_spacing, 0, 0 },
	{ "Plain Letters", "Ctrl+Space", c_plain, 0, 0 },
	UI_LINE,
	{ "Paragraph...", 0, c_paragraph, 0, 0 },
	{ "Bullets and Numbers...", 0, c_list, 0, 0 },
	{ "Styles", 0, c_styles, 0, 0 },
	UI_LINE,
	{ "Picture...", 0, c_size, 0, 0 },
	UI_END
};
static struct ui_item m_table[] = {
	{ "Insert Table...", 0, c_table, 0, 0 },
	UI_LINE,
	{ "Row Above", 0, c_above, 0, 0 },
	{ "Row Below", 0, c_below, 0, 0 },
	{ "Column Left", 0, c_left, 0, 0 },
	{ "Column Right", 0, c_right, 0, 0 },
	UI_LINE,
	{ "Remove Row", 0, c_norow, 0, 0 },
	{ "Remove Column", 0, c_nocol, 0, 0 },
	{ "Remove Table", 0, c_notable, 0, 0 },
	UI_LINE,
	{ "Cell...", 0, c_cell, 0, 0 },
	{ "Lines", 0, c_lines, 0, 0 },
	UI_END
};
enum { MT_CORRECT = 1 };
static struct ui_item m_tools[] = {
	{ "Word Count", 0, c_words, 0, 0 },
	{ "Correct While Typing", 0, c_correct, 0, 0 },
	UI_LINE,
	{ "Keys", "F1", c_keys, 0, 0 },
	{ "About", 0, c_about, 0, 0 },
	UI_END
};
static struct ui_item m_context[] = {
	{ "Cut", 0, c_cut, 0, 0 },
	{ "Copy", 0, c_copy, 0, 0 },
	{ "Paste", 0, c_paste, 0, 0 },
	UI_LINE,
	{ "Font...", 0, c_font, 0, 0 },
	{ "Paragraph...", 0, c_paragraph, 0, 0 },
	{ "Bullets and Numbers...", 0, c_list, 0, 0 },
	{ "Link...", 0, c_link, 0, 0 },
	{ "Picture...", 0, c_size, 0, 0 },
	{ "Table Cell...", 0, c_cell, 0, 0 },
	UI_END
};

/* before a menu opens, and before a key is looked for in them */
static void menus(struct ui *w)
{
	int sel = pos_cmp(caret, mark) != 0, in = table_here() != 0, i;
	struct look l;
	struct pos at;

	(void)w;
	look_here(&l);
	flag(&m_edit[ME_UNDO], !can_undo(0), UI_OFF);
	flag(&m_edit[ME_REDO], !can_undo(1), UI_OFF);
	flag(&m_edit[ME_CUT], !sel, UI_OFF);
	flag(&m_edit[ME_COPY], !sel, UI_OFF);
	flag(&m_context[0], !sel, UI_OFF);
	flag(&m_context[1], !sel, UI_OFF);
	flag(&m_view[MV_TOOLS], show_tools(-1), UI_TICK);
	flag(&m_view[MV_PANEL], show_panel(-1), UI_TICK);
	flag(&m_view[MV_FULL], full, UI_TICK);
	flag(&m_view[MV_PAPER], view_paper, UI_TICK);
	flag(&m_view[MV_FIT], !view_zoom, UI_TICK);
	flag(&m_view[MV_SMOOTH], smooth_text, UI_TICK);
	flag(&m_view[MV_HEADER], cur == HEADER, UI_TICK);
	flag(&m_view[MV_FOOTER], cur == FOOTER, UI_TICK);
	flag(&m_insert[MI_BREAK], in || cur != BODY, UI_OFF);
	flag(&m_format[0], l.bold, UI_TICK);
	flag(&m_format[1], l.italic, UI_TICK);
	flag(&m_format[2], l.under, UI_TICK);
	flag(&m_format[3], l.strike, UI_TICK);
	flag(&m_format[4], l.script == 1, UI_TICK);
	flag(&m_format[5], l.script == 2, UI_TICK);
	for (i = 2; i <= 12; i++)
		flag(&m_table[i], !in, UI_OFF);
	flag(&m_table[12], in && tables[table_here()]->border, UI_TICK);
	flag(&m_context[9], !in, UI_OFF);
	flag(&m_context[8], !picture_here(&at), UI_OFF);
	flag(&m_format[14], !picture_here(&at), UI_OFF);
	flag(&m_tools[MT_CORRECT], ui_setting_int("correct", 1), UI_TICK);

	recent_items(m_file + MF_RECENT);
}

/* ---------- the keys ---------- */

static int goal = -1;			/* going up and down keeps this place */

static void go(struct pos p, int end, int keys)
{
	edit_stop();
	caret = p;
	caret_end = end;
	if (!(keys & UI_SHIFT))
		mark = p;
	typing = -1;
	moved(1);
}

/* one line up or down */
static void go_line(int d, int keys)
{
	int x, y, h, end, i = caret.p, l, n, y0;
	struct para *p = ST.p[i];
	struct pos q;

	view_place(&x, &y, &h);
	if (goal < 0)
		goal = x;
	l = line_of(p, caret.i, caret_end) + d;
	/* in plain text the next line is known; at a table it is looked for */
	if (l < 0 && i > 0 && !ST.p[i - 1]->tbl && !p->tbl) {
		p = ST.p[--i];
		l = p->nl - 1;
	} else if (l >= p->nl && i + 1 < ST.n && !ST.p[i + 1]->tbl && !p->tbl) {
		p = ST.p[++i];
		l = 0;
	}
	if (l >= 0 && l < p->nl) {
		q = view_line(i, l, goal, &end);
		go(q, end, keys);
		return;
	}
	l -= d;
	y0 = d < 0 ? y : y + h;
	for (n = 4; n < 2000; n += 6) {
		q = view_at(goal, y0 + d * n, &end);
		if (y0 + d * n < 0)
			break;
		if (q.p != i || line_of(p, q.i, end) != l) {
			if ((d < 0) == (pos_cmp(q, caret) < 0) || (keys & UI_SHIFT) == 0) {
				/* never the wrong way, as at the end of a table */
				if ((d < 0) != (pos_cmp(q, caret) < 0))
					continue;
				go(q, end, keys);
				return;
			}
		}
	}
	/* the first or the last line there is */
	if (d < 0 && !caret.p)
		go(POS(0, 0), 0, keys);
	else if (d > 0 && caret.p == ST.n - 1)
		go(POS(caret.p, ST.p[caret.p]->n), 0, keys);
}

static void go_page(int d, int keys)
{
	int x, y, h, end, step = view_high() - 30, sy = ui_scroll_y(view);
	struct pos q;

	view_place(&x, &y, &h);
	if (goal < 0)
		goal = x;
	q = view_at(goal, y + h / 2 + d * step, &end);
	if (y + d * step < 0) {
		q = POS(0, 0);
		end = 0;
	}
	ui_scroll_to(view, ui_scroll_x(view), sy + d * step);
	go(q, end, keys);
}

static int in_view(int key, int keys)
{
	struct pos a, b;
	int ctrl = keys & UI_CTRL;

	if (is_saying() && key != UI_KEY_F1 + 2)
		unsay();
	if (key != UI_KEY_UP && key != UI_KEY_DOWN && key != UI_KEY_PAGEUP && key != UI_KEY_PAGEDOWN)
		goal = -1;
	if (keys & UI_ALT)
		return 0;
	switch (key) {
	case UI_KEY_LEFT:
	case UI_KEY_RIGHT:
		if (!(keys & UI_SHIFT) && !ctrl && selected(&a, &b))
			go(key == UI_KEY_LEFT ? a : b, 0, 0);
		else
			go(step(caret, key == UI_KEY_LEFT ? -1 : 1, ctrl), 0, keys);
		return 1;
	case UI_KEY_UP:
		if (ctrl)
			go(caret.i || !caret.p ? POS(caret.p, 0) : POS(caret.p - 1, 0), 0, keys);
		else
			go_line(-1, keys);
		return 1;
	case UI_KEY_DOWN:
		if (ctrl)
			go(caret.p + 1 < ST.n ? POS(caret.p + 1, 0) :
			   POS(caret.p, ST.p[caret.p]->n), 0, keys);
		else
			go_line(1, keys);
		return 1;
	case UI_KEY_HOME:
	case UI_KEY_END: {
		struct para *p = ST.p[caret.p];
		int l = line_of(p, caret.i, caret_end), end;

		if (ctrl)
			go(key == UI_KEY_HOME ? POS(0, 0) : POS(ST.n - 1, ST.p[ST.n - 1]->n), 0, keys);
		else if (key == UI_KEY_HOME)
			go(POS(caret.p, p->l[l].from), 0, keys);
		else {
			a = view_line(caret.p, l, 1 << 20, &end);
			go(a, end, keys);
		}
		return 1;
	}
	case UI_KEY_PAGEUP:
	case UI_KEY_PAGEDOWN:
		go_page(key == UI_KEY_PAGEUP ? -1 : 1, keys);
		return 1;
	case UI_KEY_BACKSPACE:
		rub(1, ctrl);
		return 1;
	case UI_KEY_DELETE:
		if (keys & UI_SHIFT)
			do_cut();
		else
			rub(0, ctrl);
		return 1;
	case UI_KEY_INSERT:
		if (keys & UI_SHIFT)
			do_paste();
		else if (ctrl)
			do_copy();
		return 1;
	case UI_KEY_ENTER:
		type_enter(keys);
		return 1;
	case UI_KEY_TAB:
		if (ctrl)
			return 0;
		if (table_here()) {
			cell_next(keys & UI_SHIFT ? -1 : 1);
		} else if ((pars[ST.p[caret.p]->par].list && !caret.i) || pos_cmp(caret, mark) ||
			   (keys & UI_SHIFT)) {
			list_level(keys & UI_SHIFT ? -1 : 1);
		} else {
			u16 t = '\t';

			type(&t, 1, E_OTHER);
		}
		return 1;
	case UI_KEY_ESC:
		if (find_close())
			return 1;
		if (cur != BODY)
			edit_story(BODY);
		else if (full)
			press_full(NULL);
		else if (pos_cmp(caret, mark))
			go(caret, caret_end, 0);
		return 1;
	}
	if (ctrl) {
		switch (key) {
		case 'L' & 31: align(A_LEFT); return 1;
		case 'E' & 31: align(A_CENTRE); return 1;
		case 'R' & 31: align(A_RIGHT); return 1;
		case 'J' & 31: align(A_JUSTIFY); return 1;
		case '0': case '1': case '2': case '3':
			set_style(key == '0' ? S_NORMAL : S_HEAD1 + key - '1');
			return 1;
		case '=': step_zoom(1); return 1;
		}
		return 0;
	}
	if (key >= ' ' && key != 127 && key < 0xE000) {
		type_letter(key);
		return 1;
	}
	return 0;
}

static int view_key(struct ui *w, int key, int keys)
{
	(void)w;
	return in_view(key, keys);
}

/* Esc somewhere else */
static int win_key(struct ui *w, int key, int keys)
{
	(void)w;
	(void)keys;
	if (key != UI_KEY_ESC)
		return 0;
	ui_focus(view);
	return in_view(key, 0);
}

/* ---------- the mouse ---------- */

static enum { M_NONE, M_SELECT, M_WORDS, M_SIZE } doing;
static struct pos word0, word1;		/* the word a double click took */
static int mouse_x, mouse_y;
static struct {				/* a picture that is made bigger */
	struct pos at;
	int obj, x, y, w, h, shown;
} grip;

static void grip_flip(void)
{
	GR_GC_ID gc = ui_gc();
	int x = grip.x - ui_scroll_x(view), y = grip.y - ui_scroll_y(view);

	GrSetGCMode(gc, GR_MODE_XOR);
	GrSetGCForeground(gc, GR_RGB(255, 255, 255));
	GrRect(ui_window_id(view), gc, x, y, grip.w, grip.h);
	GrRect(ui_window_id(view), gc, x + 1, y + 1, grip.w - 2, grip.h - 2);
	GrSetGCMode(gc, GR_MODE_COPY);
	grip.shown = !grip.shown;
}

static void word_at(struct pos p, struct pos *a, struct pos *b)
{
	struct para *q = ST.p[p.p];

	*a = *b = p;
	if (p.i < q->n && !is_word(q->s[p.i]) && (!p.i || !is_word(q->s[p.i - 1]))) {
		b->i++;
		return;
	}
	while (a->i > 0 && is_word(q->s[a->i - 1]))
		a->i--;
	while (b->i < q->n && is_word(q->s[b->i]))
		b->i++;
}

static void drag_to(int x, int y)
{
	int end;
	struct pos p = view_at(x, y, &end), a, b;

	if (doing == M_WORDS) {
		word_at(p, &a, &b);
		if (pos_cmp(a, word0) < 0) {
			mark = word1;
			p = a;
		} else {
			mark = word0;
			p = pos_cmp(b, word1) > 0 ? b : word1;
		}
		end = 0;
	}
	if (!pos_cmp(p, caret) && end == caret_end)
		return;
	caret = p;
	caret_end = end;
	moved(0);
}

/* the mouse is held outside: the document goes on */
static void drag_on(struct ui *w)
{
	int sy = ui_scroll_y(view), high = view_high();

	(void)w;
	if (doing != M_SELECT && doing != M_WORDS)
		return;
	if (mouse_y < sy)
		sy -= 24;
	else if (mouse_y > sy + high)
		sy += 24;
	else
		return;
	mouse_y += sy - ui_scroll_y(view);
	ui_scroll_to(view, ui_scroll_x(view), sy);
	drag_to(mouse_x, mouse_y);
	ui_after(80, drag_on, view);
}

static void view_mouse(struct ui *w, const struct ui_mouse *m)
{
	int end;
	struct pos p, a, b;

	(void)w;
	if (m->what == UI_WHEEL) {
		if (m->keys & UI_CTRL)
			step_zoom(-m->wheel);
		return;
	}
	mouse_x = m->x;
	mouse_y = m->y;
	if (m->what == UI_PRESS) {
		goal = -1;
		if (is_saying())
			unsay();
		edit_stop();
		typing = -1;
		p = view_at(m->x, m->y, &end);
		if (m->button == 2) {		/* the menu; what is selected stays */
			if (!selected(&a, &b) || pos_cmp(p, a) < 0 || pos_cmp(p, b) > 0) {
				caret = mark = p;
				caret_end = end;
				moved(0);
			}
			return;
		}
		if (m->button != 1)
			return;
		a = view_pict(m->x, m->y);
		if (a.p >= 0) {
			int o = looks[look_at(ST.p[a.p], a.i)].obj, x, y, h;

			if (m->clicks == 2) {
				doing = M_NONE;
				dlg_picture();
				return;
			}
			/* its corner, if it was selected before */
			if (pos_cmp(mark, a) == 0 && caret.p == a.p && caret.i == a.i + 1) {
				struct pos c = caret;
				int x1;

				caret_end = 1;
				view_place(&x1, &y, &h);
				caret = a;
				caret_end = 0;
				view_place(&x, &y, &h);
				caret = c;
				grip.h = (int)((long long)(x1 - x) * objs[o].h / objs[o].w);
				if (m->x > x1 - 14) {
					doing = M_SIZE;
					grip.at = a;
					grip.obj = o;
					grip.x = x;
					grip.w = x1 - x;
					/* it stands on the line's foot */
					grip.y = m->y - grip.h;
					{
						struct para *q = ST.p[a.p];
						struct line *l = &q->l[line_of(q, a.i, 0)];

						grip.y = y + (int)((long long)l->up * h / l->h) - grip.h;
					}
					grip_flip();
					return;
				}
			}
			mark = a;
			caret = POS(a.p, a.i + 1);
			caret_end = 1;
			doing = M_NONE;
			moved(0);
			return;
		}
		if (m->clicks == 2) {
			word_at(p, &word0, &word1);
			mark = word0;
			caret = word1;
			caret_end = 0;
			doing = M_WORDS;
			moved(0);
			return;
		}
		if (m->clicks >= 3) {
			mark = POS(p.p, 0);
			caret = p.p + 1 < ST.n && same_cell(ST.p[p.p], ST.p[p.p + 1]) ?
				POS(p.p + 1, 0) : POS(p.p, ST.p[p.p]->n);
			caret_end = 0;
			doing = M_NONE;
			moved(0);
			return;
		}
		caret = p;
		caret_end = end;
		if (!(m->keys & UI_SHIFT))
			mark = p;
		doing = M_SELECT;
		moved(0);
	} else if (m->what == UI_DRAG) {
		if (doing == M_SIZE) {
			int nw = m->x - grip.x;

			if (nw < 12)
				nw = 12;
			if (nw != grip.w) {
				grip_flip();
				grip.w = nw;
				grip.h = (int)((long long)nw * objs[grip.obj].h / objs[grip.obj].w);
				grip_flip();
			}
			return;
		}
		if (doing != M_SELECT && doing != M_WORDS)
			return;
		if (m->y < ui_scroll_y(view) || m->y > ui_scroll_y(view) + view_high())
			ui_after(80, drag_on, view);
		else
			drag_to(m->x, m->y);
	} else if (m->what == UI_RELEASE) {
		if (doing == M_SIZE) {
			struct look l = looks[look_at(ST.p[grip.at.p], grip.at.i)];
			int nw = (int)((long long)grip.w * INCH / (96 * view_scale / 100) / TWIP);

			grip_flip();
			if (abs(nw - objs[grip.obj].w) > 30) {
				l.obj = obj_new(O_PICT, objs[grip.obj].pict, nw,
						(int)((long long)nw * objs[grip.obj].h /
						      objs[grip.obj].w), NULL);
				edit_begin(E_OTHER, caret, mark);
				ed_look(grip.at, POS(grip.at.p, grip.at.i + 1), L_OBJ, &l);
				edit_end(caret, mark);
				changed();
			}
		}
		doing = M_NONE;
	}
}

/* ---------- the start ---------- */

static int any(void)
{
	return story[BODY].n;
}

static void to_text(void)
{
	ui_focus(view);
}

static const struct app writer = {
	.id = "sxwrite", .name = "Word Processor", .thing = "document",
	.kinds = "odt docx txt", .art = art_write, .any = any, .changed = &doc_changed,
	.fresh = new_doc, .read = read_doc, .write = write_file, .before = clip_forget,
	.after = new_view, .saved = doc_saved, .where = show_page, .loses = loses,
	.tools = show_tools, .panel = show_panel, .focus = to_text, .turns = 1,
};

int main(int argc, char **argv)
{
	struct ui *row;
	int status;

	if (app_start(&writer, argc, argv, &status))
		return status;
	metric = ui_setting_int("metric", 0);
	view_zoom = ui_setting_int("zoom", 0);
	smooth_text = ui_setting_int("smooth", 1);
	view_paper = ui_setting_int("paper", 0);
	app_window(620, 400);
	ui_menu(win, "File", m_file);
	ui_menu(win, "Edit", m_edit);
	ui_menu(win, "View", m_view);
	ui_menu(win, "Insert", m_insert);
	ui_menu(win, "Format", m_format);
	ui_menu(win, "Table", m_table);
	ui_menu(win, "Tools", m_tools);
	ui_on_menu(win, menus);
	ui_on_key(win, win_key);
	app_buttons(130);
	bars_make(win);
	row = ui_row(win);
	ui_gaps(row, 0, 0);
	ui_grow(row, 1);
	view_make(row);
	ui_grow(view, 1);
	ui_on_mouse(view, view_mouse);
	ui_on_key(view, view_key);
	ui_context(view, m_context);
	ui_on_menu(view, menus);
	panel_make(row);
	find_make(win);
	ui_focus(view);
	return app_run(argc, argv);
}
