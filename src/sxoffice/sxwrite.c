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
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "nano-X.h"
#include "write.h"
#include "icons.h"

struct ui *win;
static struct ui *place, *b_tools, *b_panel, *b_full;
static char file[1024];			/* "": it has no name yet */
static int full;
static struct pos kept_at;		/* the caret in the body, while a header
					 * is edited */

#define NRECENT	4

/* ---------- what the window says ---------- */

static int saying;			/* a message is there, until the next key */

void say(const char *s)
{
	ui_set_text(place, s);
	saying = 1;
}

static void show_page(void)
{
	char t[40];

	if (saying || !story[BODY].n)
		return;
	if (cur == BODY)
		snprintf(t, sizeof(t), "Page %d of %d", view_page() + 1, npages);
	else
		strcpy(t, cur == HEADER ? "Header" : "Footer");
	if (strcmp(ui_text(place), t))
		ui_set_text(place, t);
}

static void show_title(void)
{
	static char was[200];
	char t[200];
	const char *n = strrchr(file, '/');

	snprintf(t, sizeof(t), "Word Processor - %.150s%s", file[0] ? n ? n + 1 : file : "New document",
		 doc_changed ? " (modified)" : "");
	if (!strcmp(t, was))
		return;
	strcpy(was, t);
	ui_set_text(win, t);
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
	if (panel_on())
		ui_after(600, idle, NULL);
}

void changed(void)
{
	moved(1);
	show_title();
}

/* ---------- files ---------- */

/* something that takes a while: say so before it begins */
static void hold_on(const char *s)
{
	say(s);
	ui_draw_now();
}

static const char *ending(const char *path)
{
	const char *n = strrchr(path, '/'), *e = strrchr(n ? n : path, '.');

	return e ? e + 1 : "";
}

static void remember(const char *path)
{
	char key[20], *s[NRECENT + 1];
	int i, n = 0;

	s[n++] = strdup(path);
	for (i = 1; i <= NRECENT; i++) {
		const char *v;

		snprintf(key, sizeof(key), "recent%d", i);
		v = ui_setting(key, "");
		if (v[0] && strcmp(v, path) && n < NRECENT)
			s[n++] = strdup(v);
	}
	for (i = 1; i <= n; i++) {
		snprintf(key, sizeof(key), "recent%d", i);
		ui_set_setting(key, s[i - 1]);
		free(s[i - 1]);
	}
}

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
	saying = 0;
	show_page();
	show_title();
	bars_sync();
	panel_idle();
}

static void new_doc(void)
{
	clip_forget();
	doc_new();
	doc_ready();
	doc_changed = 0;
	file[0] = 0;
	new_view();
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

	buf_free(&lost);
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

static int write_file(const char *path)
{
	const char *e = ending(path);

	errno = 0;
	return !strcasecmp(e, "docx") ? docx_write(path) : !strcasecmp(e, "txt") ? txt_write(path) :
		!strcasecmp(e, "pdf") ? pdf_write(path) : odt_write(path);
}

void open_file(const char *path)
{
	const char *why = NULL, *n = strrchr(path, '/');
	struct stat st;
	char t[1400];

	if (stat(path, &st) < 0) {
		why = strerror(errno);
	} else if (S_ISDIR(st.st_mode)) {
		why = "It is a folder.";
	} else if (access(path, R_OK) < 0) {
		why = "You may not read it.";
	}
	if (!why) {
		hold_on("Opening...");
		clip_forget();
		why = read_file(path);
	}
	if (why) {
		snprintf(t, sizeof(t), "%s can't be opened.\n%s", n ? n + 1 : path, why);
		if (!story[BODY].n)
			new_doc();
		ui_message(win, "Open", t);
		return;
	}
	if (path != file)
		snprintf(file, sizeof(file), "%s", path);
	doc_saved();
	lay(lay_part);
	new_view();
	remember(path);
	if (lost.n) {
		snprintf(t, sizeof(t), "This document has something the Word Processor can't keep: %s.\n\n"
			 "If you save it, that is gone. Save it under another name to keep the "
			 "original.", lost.s);
		ui_message(win, "Open", t);
	}
}

/* the test with random clicks (tests/sxoffice) must not write over files */
#ifdef MONKEY
static const char *tame(const char *path)
{
	static char t[300];

	snprintf(t, sizeof(t), "%s/monkey.%.8s", getenv("HOME"), ending(path));
	return t;
}
#else
#define tame(path)	(path)
#endif

/* 1: it is saved */
static int save_to(const char *path)
{
	const char *e = ending(path);
	int ok;
	char t[1400];

	if (!strcasecmp(e, "txt") && strcasecmp(ending(file), "txt") &&
	    ui_ask(win, "Save", "A text file keeps the words only: no fonts, no pictures, no tables.",
		   "Save|Cancel") != 1)
		return 0;
	hold_on("Saving...");
	ok = write_file(tame(path));
	saying = 0;
	show_page();
	if (!ok) {
		snprintf(t, sizeof(t), "It could not be saved: %s.\n%s", strerror(errno ? errno : EIO),
			 errno == ENOSPC ? "The card is full." : "Try another folder or name.");
		ui_sound("error");
		ui_message(win, "Save", t);
		return 0;
	}
	if (path != file)
		snprintf(file, sizeof(file), "%s", path);
	doc_saved();
	show_title();
	remember(file);
	return 1;
}

static int save_as(void)
{
	char path[1024];
	const char *e;

	snprintf(path, sizeof(path), "%s", file[0] ? file : "Document.odt");
	if (!ui_save_file(win, path, sizeof(path) - 5, "odt docx txt"))
		return 0;
	e = ending(path);
	if (strcasecmp(e, "odt") && strcasecmp(e, "docx") && strcasecmp(e, "txt")) {
		struct stat st;

		strcat(path, ".odt");
		if (!stat(path, &st) && ui_ask(win, "Save", "There is a document of that name. "
					       "Replace it?", "Replace|Cancel") != 1)
			return 0;
	}
	return save_to(path);
}

static int save(void)
{
	const char *e = ending(file);

	if (!file[0] || (strcasecmp(e, "odt") && strcasecmp(e, "docx") && strcasecmp(e, "txt")))
		return save_as();
	return save_to(file);
}

/* 0: the user wants to go on with this one */
static int may_go(void)
{
	int a;

	if (!doc_changed)
		return 1;
	a = ui_ask(win, "Word Processor", "The document was changed. Save it?",
		   "Save|Don't Save|Cancel");
	return a == 1 ? save() : a == 2;
}

static int closing(struct ui *w)
{
	(void)w;
#ifdef MONKEY
	may_go();
	return 0;
#endif
	return may_go();
}

/* there is no memory left: what is written goes to a file of its own */
static void rescue(void)
{
	static int once;
	char path[1100];
	const char *home = getenv("HOME");

	if (once++ || !doc_changed)
		return;
	snprintf(path, sizeof(path), "%s/Rescued.odt", home ? home : "/var/tmp");
	fprintf(stderr, "sxwrite: no memory left; %s %s\n", path,
		odt_write(path) ? "has the document" : "could not be written");
}

static int write_pdf(const char *path)
{
	int ok;

	hold_on("Making the PDF...");
	errno = 0;
	ok = pdf_write(tame(path));
	saying = 0;
	view_new();				/* page numbers were counted anew */
	moved(0);
	if (!ok) {
		char t[300];

		snprintf(t, sizeof(t), "The PDF could not be written: %s.",
			 strerror(errno ? errno : EIO));
		ui_message(win, "PDF", t);
	}
	return ok;
}

/* the file's name with another ending, for a PDF */
static void pdf_name(char *o, int size, const char *dir)
{
	const char *n = file[0] ? strrchr(file, '/') : "Document";
	char *e;

	if (!n)
		n = file;
	else if (*n == '/')
		n++;
	if (dir)
		snprintf(o, size - 4, "%s/%.300s", dir, n);
	else
		snprintf(o, size - 4, "%.900s", file[0] ? file : n);
	e = strrchr(o, '.');
	if (e && !strchr(e, '/'))
		*e = 0;
	strcat(o, ".pdf");
}

/* ---------- the menus ---------- */

static struct ui_item m_file[], m_edit[], m_view[], m_format[], m_table[], m_tools[];

#define DO(name, what)	static void name(struct ui *w) { (void)w; what; }

DO(c_new, if (may_go()) new_doc())

static void c_open(struct ui *w)
{
	char path[1024];

	(void)w;
	if (!may_go())
		return;
	snprintf(path, sizeof(path), "%s", file);
	if (ui_open_file(win, path, sizeof(path), "odt docx txt"))
		open_file(path);
}

DO(c_save, save())
DO(c_save_as, save_as())

static void c_pdf(struct ui *w)
{
	char path[1024];

	(void)w;
	pdf_name(path, sizeof(path), NULL);
	if (!ui_save_file(win, path, sizeof(path) - 5, "pdf"))
		return;
	if (strcasecmp(ending(path), "pdf"))
		strcat(path, ".pdf");
	if (write_pdf(path))
		say("The PDF is saved");
}

/*
 * The Print window gets a PDF in a folder of its own, and the shell takes it
 * away afterwards: make() writes it.
 */
static void print(int (*make)(const char *path))
{
	char dir[60], path[400], cmd[1000], *o;
	const char *s;

	snprintf(dir, sizeof(dir), "/var/tmp/print%d", (int)getpid());
	mkdir(dir, 0700);
	pdf_name(path, sizeof(path), dir);
	if (!make(path)) {
		rmdir(dir);
		return;
	}
	o = cmd + sprintf(cmd, "sxprint '");
	for (s = path; *s && o < cmd + sizeof(cmd) - 100; s++)
		if (*s == '\'')
			o += sprintf(o, "'\\''");
		else
			*o++ = *s;
	sprintf(o, "'; rm -r %s", dir);
	ui_start(cmd);
}

static void c_print(struct ui *w)
{
	(void)w;
	print(write_pdf);
}

static void open_recent(int i)
{
	char key[20], path[1024];

	snprintf(key, sizeof(key), "recent%d", i);
	snprintf(path, sizeof(path), "%s", ui_setting(key, ""));
	if (path[0] && may_go())
		open_file(path);
}
DO(c_recent1, open_recent(1))
DO(c_recent2, open_recent(2))
DO(c_recent3, open_recent(3))
DO(c_recent4, open_recent(4))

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

static void press_tools(struct ui *w)
{
	(void)w;
	show_tools(!tools_on());
	ui_set_value(b_tools, tools_on());
	ui_set_setting_int("tools", tools_on());
	ui_focus(view);
}

static void press_panel(struct ui *w)
{
	(void)w;
	show_panel(!panel_on());
	ui_set_value(b_panel, panel_on());
	ui_set_setting_int("panel", panel_on());
	ui_focus(view);
}

static void press_full(struct ui *w)
{
	(void)w;
	full = !full;
	ui_set_value(b_full, full);
	ui_full(win, full);
	ui_focus(view);
}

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
DO(c_zoom_100, set_zoom(100))
DO(c_header, edit_story(cur == HEADER ? BODY : HEADER))
DO(c_footer, edit_story(cur == FOOTER ? BODY : FOOTER))
DO(c_headings, panel_page(PN_HEADINGS); ui_set_value(b_panel, 1))

static void c_picture(struct ui *w)
{
	static char path[1024];

	(void)w;
	if (!ui_open_file(win, path, sizeof(path), "jpg jpeg png gif bmp"))
		return;
	hold_on("Picture...");
	saying = 0;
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
DO(c_plain, do_plain())
DO(c_paragraph, dlg_paragraph())
DO(c_list, dlg_list())
DO(c_styles, panel_page(PN_STYLES); ui_set_value(b_panel, 1))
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
enum { MV_TOOLS, MV_PANEL, MV_FULL, MV_PAPER = 4, MV_FIT = 8, MV_HEADER = 11, MV_FOOTER };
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

static void flag(struct ui_item *it, int on, int f)
{
	if (on)
		it->flags |= f;
	else
		it->flags &= ~f;
}

/* before a menu opens, and before a key is looked for in them */
static void menus(struct ui *w)
{
	static const ui_fn fn[] = { c_recent1, c_recent2, c_recent3, c_recent4 };
	static char name[NRECENT][44];
	int sel = pos_cmp(caret, mark) != 0, in = table_here() != 0, i, n = MF_RECENT;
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
	flag(&m_view[MV_TOOLS], tools_on(), UI_TICK);
	flag(&m_view[MV_PANEL], panel_on(), UI_TICK);
	flag(&m_view[MV_FULL], full, UI_TICK);
	flag(&m_view[MV_PAPER], view_paper, UI_TICK);
	flag(&m_view[MV_FIT], !view_zoom, UI_TICK);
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
	flag(&m_format[13], !picture_here(&at), UI_OFF);
	flag(&m_tools[MT_CORRECT], ui_setting_int("correct", 1), UI_TICK);

	for (i = 0; i < NRECENT; i++) {
		char key[20];
		const char *v, *s;

		snprintf(key, sizeof(key), "recent%d", i + 1);
		v = ui_setting(key, "");
		if (!v[0])
			break;
		s = strrchr(v, '/');
		snprintf(name[i], sizeof(name[i]), "%s", s ? s + 1 : v);
		m_file[n++] = (struct ui_item){ name[i], 0, fn[i], 0, 0 };
	}
	if (i)
		m_file[n++] = (struct ui_item)UI_LINE;
	m_file[n++] = (struct ui_item){ "Exit", 0, ui_exit, 0, 0 };
	m_file[n] = (struct ui_item)UI_END;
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

	if (saying && key != UI_KEY_F1 + 2) {
		saying = 0;
		show_page();
	}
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
		if (saying) {
			saying = 0;
			show_page();
		}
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

static struct ui *corner(const char *art, const char *tip, ui_fn fn)
{
	struct ui *w = ui_toggle(ui_corner(win), "", 0, fn);

	ui_set_art(w, art);
	ui_tip(w, tip);
	return w;
}

static char first[1024];		/* the file it was started with */

/* once the window is there, so that it says "Opening..." */
static void open_first(struct ui *w)
{
	(void)w;
	open_file(first);
}

/*
 * Without a window: sxwrite -c DOCUMENT NEW makes a .odt, .docx, .pdf or .txt
 * of it, sxwrite -p DOCUMENT opens the Print window for it (Files does).
 */
static int no_window(int argc, char **argv)
{
	const char *why;
	int out = argv[1][1] == 'c';

	if (argc != 3 + out || (!out && argv[1][1] != 'p')) {
		fprintf(stderr, "usage: sxwrite [DOCUMENT]\n"
			"       sxwrite -c DOCUMENT NEW.odt|.docx|.pdf|.txt\n"
			"       sxwrite -p DOCUMENT\n");
		return 1;
	}
	why = access(argv[2], R_OK) < 0 ? strerror(errno) : read_file(argv[2]);
	if (why) {
		fprintf(stderr, "%s: %s\n", argv[2], why);
		return 1;
	}
	lay(NULL);
	if (!out) {
		snprintf(file, sizeof(file), "%s", argv[2]);
		print(write_file);
	} else if (!write_file(argv[3])) {
		fprintf(stderr, "%s: %s\n", argv[3], strerror(errno ? errno : EIO));
		return 1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct ui *row;

	if (argc > 1 && argv[1][0] == '-')
		return no_window(argc, argv);
	no_memory = rescue;
	ui_app("sxwrite", art_write);
	metric = ui_setting_int("metric", 0);
	view_zoom = ui_setting_int("zoom", 0);
	view_paper = ui_setting_int("paper", 0);
	win = ui_window("Word Processor");
	ui_size(win, 620, 400);
	ui_gaps(win, 0, 0);
	ui_menu(win, "File", m_file);
	ui_menu(win, "Edit", m_edit);
	ui_menu(win, "View", m_view);
	ui_menu(win, "Insert", m_insert);
	ui_menu(win, "Format", m_format);
	ui_menu(win, "Table", m_table);
	ui_menu(win, "Tools", m_tools);
	ui_on_menu(win, menus);
	ui_on_close(win, closing);
	ui_on_key(win, win_key);
	place = ui_label(ui_corner(win), "");
	ui_width(place, 130);
	b_tools = corner(art_tools, "Tool bar (F2)", press_tools);
	b_panel = corner(art_panel, "Side panel (F4)", press_panel);
	b_full = corner(art_full, "Full screen (F11)", press_full);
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
	if (ui_setting_int("tools", 0))
		press_tools(NULL);
	if (ui_setting_int("panel", 0))
		press_panel(NULL);
	new_doc();
	if (argc > 1) {
		if (argv[1][0] == '/' || !getcwd(first, sizeof(first) - 2)) {
			snprintf(first, sizeof(first), "%s", argv[1]);
		} else {
			size_t n = strlen(first);

			snprintf(first + n, sizeof(first) - n, "/%s", argv[1]);
		}
		if (access(first, F_OK) < 0 && errno == ENOENT) {
			snprintf(file, sizeof(file), "%s", first);	/* a new one */
			show_title();
		} else {
			ui_after(1, open_first, NULL);
		}
	}
	return ui_run();
}
