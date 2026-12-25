/*
 * sxshow.c - the Presentations: the window, its menus, the files and the keys.
 *
 *	sxshow [FILE]
 *
 * It opens and saves LibreOffice's .odp and PowerPoint's .pptx, and writes PDF
 * files, which is also how it prints. As in the Word Processor the screen
 * belongs to the document: the tool bar (F2), the side panel (F4) and the
 * list of slides (F6) come and go, F11 gives the slide the whole screen, and
 * F5 starts the show.
 *
 * What the parts are: slide.h, deck.h, doc.h and office.h.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "slide.h"
#include "icons.h"

/* ---------- what the window says ---------- */

static void show_slide(void)
{
	char t[40];

	if (!deck.n)
		return;
	snprintf(t, sizeof(t), "Slide %d of %d%s", sl + 1, deck.n, SL->hidden ? " (hidden)" : "");
	tell(t);
}

/* the caret did, or what is selected; wedit.c calls it too */
void moved(int seen)
{
	int x0, y0, x1, y1;

	if (!deck.n)
		return;
	slide_refresh();
	if (seen && view_zoom && text_on() && text_beam(&x0, &y0, &x1, &y1))
		slide_see(to_x(x0), to_y(y0), to_x(x1), to_y(y1));
	show_slide();
	bars_sync();
	list_sync();
	if (deck_changed)
		app_title();
}

void changed_deck(void)
{
	deck_changed = 1;
	deck_stop();
	pick_check();
	moved(0);
}

void all_new(void)
{
	deck_changed = 1;
	deck_stop();
	if (sl >= deck.n)
		sl = deck.n - 1;
	pick_check();
	notes_sync();
	moved(0);
}

void go_slide(int i)
{
	if (i < 0)
		i = 0;
	if (i >= deck.n)
		i = deck.n - 1;
	if (i == sl)
		return;
	text_close();
	mouse_stop();
	pick_none();
	sl = i;
	notes_sync();
	moved(0);
}

/* ---------- files ---------- */

static void new_view(void)
{
	sl = 0;
	pick_none();
	bars_new();
	slide_new_view();
	ui_scroll_to(view, 0, 0);
	moved(0);
}

static void new_deck(void)
{
	deck_new();
	deck.w = 14400;
	deck.h = 10800;
	deck_add_master(design_make(0));
	deck_add(layout_make(LY_TITLE, 0));
}

static const char *read_file(const char *path)
{
	const char *e = ending(path);
	struct zip *z = zip_open(path);
	int power;

	if (!z)
		return !strcasecmp(e, "ppt") || !strcasecmp(e, "pps") ?
			"This is an older kind of presentation. Save it as .pptx or .odp on a PC." :
			!strcasecmp(e, "pdf") ? "PDF files open in the PDF Reader." :
			"It is not a presentation of LibreOffice or PowerPoint.";
	power = zip_has(z, "ppt/presentation.xml") || !strcasecmp(e, "pptx");
	zip_close(z);
	if (!(power ? pptx_read(path) : odp_read(path)) || !deck.n)
		return "It is not a presentation of LibreOffice or PowerPoint, or it is damaged.";
	return NULL;
}

static int write_file(const char *path)
{
	const char *e = ending(path);
	int ok;

	text_pause();
	ok = !strcasecmp(e, "pptx") || !strcasecmp(e, "ppsx") || !strcasecmp(e, "potx") ?
		pptx_write(path) : !strcasecmp(e, "pdf") ? deck_pdf(path) : odp_write(path);
	text_resume();
	if (win)
		slide_refresh();
	return ok;
}

/* another one is about to be read */
static void before(void)
{
	mouse_stop();
	text_close();
	pick_none();
	shapes_forget();
	slide_clip(-1);
	clip_forget();
}

static const char *loses(const char *e)
{
	(void)e;
	return NULL;
}

/* ---------- what is meant: slides, shapes or text ---------- */

static void undo(int redo)
{

	mouse_stop();
	if (text_on()) {
		if (can_undo(redo)) {
			do_undo(redo);
			return;
		}
		if (redo)
			return;
		text_close();
	}
	if (!deck_undo(redo)) {
		say(redo ? "Nothing to do again" : "Nothing to undo");
		return;
	}
	if (sl >= deck.n)
		sl = deck.n - 1;
	pick_check();
	notes_sync();
	slide_new_view();
	moved(0);
}

static void cut_or_copy(int cut)
{
	struct pos a, b;

	if (text_on()) {
		if (selected(&a, &b)) {
			if (cut)
				do_cut();
			else
				do_copy();
		}
	} else if (list_has_keys() || !npicks) {
		slide_clip(cut);
	} else {
		shapes_copy(cut);
	}
}

static void paste(void)
{
	if (text_on())
		do_paste();
	else
		shapes_paste();
}

static void select_all(void)
{
	if (text_on()) {
		do_select_all();
	} else {
		pick_all();
		moved(0);
	}
}

static void delete(void)
{
	if (list_has_keys())
		do_slide_delete();
	else
		do_delete();
}

/* ---------- the menus ---------- */

DO(c_undo, undo(0))
DO(c_redo, undo(1))
DO(c_cut, cut_or_copy(1))
DO(c_copy, cut_or_copy(0))
DO(c_paste, paste())
DO(c_all, select_all())
DO(c_double, if (list_has_keys() || (!npicks && !text_on())) do_slide_copy(); else do_duplicate())
DO(c_delete, delete())
DO(c_find, find_open(0))
DO(c_replace, find_open(1))
DO(c_next, find_again(0))
DO(c_previous, find_again(1))

DO(c_size, dlg_size())
DO(c_list_on, show_list(!show_list(-1)); ui_set_setting_int("list", show_list(-1)); ui_focus(view))
DO(c_zoom_in, zoom_step(1))
DO(c_zoom_out, zoom_step(-1))
DO(c_zoom_fit, set_zoom(0))
static void c_smooth(struct ui *w)
{
	(void)w;
	smooth_text = !smooth_text;
	ui_set_setting_int("smooth", smooth_text);
	slide_new_view();
}

DO(c_zoom_100, set_zoom(100))
DO(c_notes, panel_page(PS_NOTES); show_buttons())

void ask_picture(void)
{
	static char path[1024];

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
	char t[60], *d;
	u16 s[60];

	(void)w;
	if (!text_on())
		return;
	strftime(t, sizeof(t), "%B %e, %Y", localtime(&now));
	d = strstr(t, "  ");			/* before a small day */
	if (d)
		memmove(d, d + 1, strlen(d));
	type(s, u16_of(t, strlen(t), s), E_OTHER);
}

DO(c_box, draw_next(-1))
DO(c_picture, ask_picture())
DO(c_line, draw_next(-2))
DO(c_arrow, draw_next(-3))
DO(c_shapes, dlg_shapes())
DO(c_table, dlg_grid())
DO(c_chart, dlg_chart())
DO(c_link, if (text_on()) dlg_link(); else dlg_shape_link())
DO(c_sign, if (text_on()) dlg_sign())
DO(c_pageno, if (text_on()) {
	struct look l;

	look_here(&l);
	l.obj = obj_new(O_PAGE, NULL, 0, 0, NULL);
	edit_begin(E_OTHER, caret, mark);
	finish(ed_insert(caret, (const u16[]){ OBJ }, 1, look_id(&l)));
})

DO(c_bold, toggle_look(L_BOLD); bars_sync())
DO(c_italic, toggle_look(L_ITALIC); bars_sync())
DO(c_under, toggle_look(L_UNDER); bars_sync())
DO(c_font, dlg_font())
DO(c_spacing, dlg_spacing())
DO(c_plain, do_plain())
DO(c_paragraph, dlg_paragraph())
DO(c_list, dlg_list())
DO(c_shape, panel_page(PS_SHAPE); show_buttons())

static void align(int a)
{
	struct par p;

	memset(&p, 0, sizeof(p));
	p.align = a;
	set_pars(P_ALIGN, &p);
}

DO(c_front, do_order(2))
DO(c_up, do_order(1))
DO(c_down, do_order(-1))
DO(c_back, do_order(-2))
DO(c_group, do_group(1))
DO(c_ungroup, do_group(0))
DO(c_al_left, do_align(AL_LEFT))
DO(c_al_middle, do_align(AL_MIDDLE))
DO(c_al_right, do_align(AL_RIGHT))
DO(c_al_top, do_align(AL_TOP))
DO(c_al_centre, do_align(AL_CENTRE))
DO(c_al_bottom, do_align(AL_BOTTOM))
DO(c_across, do_align(AL_ACROSS))
DO(c_downwards, do_align(AL_DOWN))
DO(c_fliph, do_flip(0))
DO(c_flipv, do_flip(1))
DO(c_turn, do_turn(90))

DO(c_above, grid_do(T_ABOVE))
DO(c_below, grid_do(T_BELOW))
DO(c_left, grid_do(T_LEFT))
DO(c_right, grid_do(T_RIGHT))
DO(c_norow, grid_do(T_NOROW))
DO(c_nocol, grid_do(T_NOCOL))
DO(c_merge, grid_merge())
DO(c_lines, grid_do(T_LINES))
static void c_cell(struct ui *w)
{
	(void)w;
	pick_colour(view, "None", grid_colour);
}

DO(c_slide, do_slide_new(-1))
DO(c_slide_double, do_slide_copy())
DO(c_slide_delete, do_slide_delete())
DO(c_slide_hide, do_slide_hide())
DO(c_slide_up, do_slide_move(sl - 1))
DO(c_slide_down, do_slide_move(sl + 1))
DO(c_design, panel_page(PS_SLIDE); show_buttons())
DO(c_ground, dlg_back())
DO(c_slide_cut, slide_clip(1))
DO(c_slide_copy, slide_clip(0))
DO(c_slide_paste, shapes_paste())

DO(c_show, present(-1))
DO(c_show_here, present(sl))
DO(c_keys, dlg_show_keys())
DO(c_correct, ui_set_setting_int("correct", !ui_setting_int("correct", 1)))
DO(c_about, ui_message(win, "About", "Presentations for SX-Linux\n\n"
		       "It opens and saves LibreOffice's .odp and PowerPoint's .pptx."))

enum { MF_RECENT = 9 };
static struct ui_item m_file[] = {
	{ "New", "Ctrl+N", c_new, 0, 0 },
	{ "Open...", "Ctrl+O", c_open, 0, 0 },
	{ "Save", "Ctrl+S", c_save, 0, 0 },
	{ "Save As...", 0, c_save_as, 0, 0 },
	UI_LINE,
	{ "Slide Size...", 0, c_size, 0, 0 },
	{ "Save as PDF...", 0, c_pdf, 0, 0 },
	{ "Print...", "Ctrl+P", c_print, 0, 0 },
	UI_LINE,
	/* the files that were open last come in between, see menus() */
	{ "Exit", 0, ui_exit, 0, 0 },
	UI_END, UI_END, UI_END, UI_END, UI_END, UI_END
};
enum { ME_UNDO, ME_REDO, ME_CUT = 3, ME_COPY, ME_PASTE, ME_DOUBLE = 7, ME_DELETE };
static struct ui_item m_edit[] = {
	{ "Undo", "Ctrl+Z", c_undo, 0, 0 },
	{ "Redo", "Ctrl+Y", c_redo, 0, 0 },
	UI_LINE,
	{ "Cut", "Ctrl+X", c_cut, 0, 0 },
	{ "Copy", "Ctrl+C", c_copy, 0, 0 },
	{ "Paste", "Ctrl+V", c_paste, 0, 0 },
	{ "Select All", "Ctrl+A", c_all, 0, 0 },
	{ "Duplicate", "Ctrl+D", c_double, 0, 0 },
	{ "Delete", 0, c_delete, 0, 0 },
	UI_LINE,
	{ "Find...", "Ctrl+F", c_find, 0, 0 },
	{ "Find Next", "F3", c_next, 0, 0 },
	{ "Find Previous", "Shift+F3", c_previous, 0, 0 },
	{ "Replace...", "Ctrl+H", c_replace, 0, 0 },
	UI_END
};
enum { MV_TOOLS, MV_PANEL, MV_LIST, MV_FULL, MV_FIT = 7, MV_SMOOTH = 9 };
static struct ui_item m_view[] = {
	{ "Tool Bar", "F2", press_tools, 0, 0 },
	{ "Side Panel", "F4", press_panel, 0, 0 },
	{ "List of Slides", "F6", c_list_on, 0, 0 },
	{ "Full Screen", "F11", press_full, 0, 0 },
	UI_LINE,
	{ "Bigger", "Ctrl++", c_zoom_in, 0, 0 },
	{ "Smaller", "Ctrl+-", c_zoom_out, 0, 0 },
	{ "Whole Slide", 0, c_zoom_fit, 0, 0 },
	{ "Full Size", 0, c_zoom_100, 0, 0 },
	{ "Smooth Letters", 0, c_smooth, 0, 0 },
	UI_LINE,
	{ "Speaker's Notes", 0, c_notes, 0, 0 },
	UI_END
};
enum { MI_LINK = 8, MI_SIGN, MI_DATE, MI_NUMBER };
static struct ui_item m_insert[] = {
	{ "Text Box", 0, c_box, 0, art_textbox },
	{ "Picture...", 0, c_picture, 0, art_picture },
	{ "Line", 0, c_line, 0, art_line },
	{ "Arrow", 0, c_arrow, 0, art_arrow },
	{ "Shape...", 0, c_shapes, 0, art_shapes },
	{ "Table...", 0, c_table, 0, art_lines },
	{ "Chart...", 0, c_chart, 0, art_chart },
	UI_LINE,
	{ "Link...", "Ctrl+K", c_link, 0, 0 },
	{ "Special Character...", 0, c_sign, 0, 0 },
	{ "Date", 0, c_date, 0, 0 },
	{ "Slide Number", 0, c_pageno, 0, 0 },
	UI_END
};
static struct ui_item m_format[] = {
	{ "Bold", "Ctrl+B", c_bold, 0, 0 },
	{ "Italic", "Ctrl+I", c_italic, 0, 0 },
	{ "Underline", "Ctrl+U", c_under, 0, 0 },
	{ "Font...", 0, c_font, 0, 0 },
	{ "Letter Spacing...", 0, c_spacing, 0, 0 },
	{ "Paragraph...", 0, c_paragraph, 0, 0 },
	{ "Bullets and Numbers...", 0, c_list, 0, 0 },
	{ "Plain Letters", "Ctrl+Space", c_plain, 0, 0 },
	UI_LINE,
	{ "Shape", 0, c_shape, 0, 0 },
	UI_LINE,
	{ "Row Above", 0, c_above, 0, 0 },
	{ "Row Below", 0, c_below, 0, 0 },
	{ "Column Left", 0, c_left, 0, 0 },
	{ "Column Right", 0, c_right, 0, 0 },
	{ "Remove Row", 0, c_norow, 0, 0 },
	{ "Remove Column", 0, c_nocol, 0, 0 },
	{ "Join or Split Cells", 0, c_merge, 0, 0 },
	{ "Lines of the Table", 0, c_lines, 0, 0 },
	UI_END
};
enum { MF_TABLE = 11, MF_MERGE = 17, MF_END = 19 };
enum { MA_GROUP = 5, MA_UNGROUP, MA_ACROSS = 14, MA_DOWN };
static struct ui_item m_arrange[] = {
	{ "To the Front", 0, c_front, 0, 0 },
	{ "Forward", 0, c_up, 0, 0 },
	{ "Backward", 0, c_down, 0, 0 },
	{ "To the Back", 0, c_back, 0, 0 },
	UI_LINE,
	{ "Group", "Ctrl+G", c_group, 0, 0 },
	{ "Take the Group Apart", "Ctrl+Shift+G", c_ungroup, 0, 0 },
	UI_LINE,
	{ "Align Left", 0, c_al_left, 0, 0 },
	{ "Align Centre", 0, c_al_middle, 0, 0 },
	{ "Align Right", 0, c_al_right, 0, 0 },
	{ "Align Top", 0, c_al_top, 0, 0 },
	{ "Align Middle", 0, c_al_centre, 0, 0 },
	{ "Align Bottom", 0, c_al_bottom, 0, 0 },
	{ "Even Gaps Across", 0, c_across, 0, 0 },
	{ "Even Gaps Down", 0, c_downwards, 0, 0 },
	UI_LINE,
	{ "Flip Left to Right", 0, c_fliph, 0, 0 },
	{ "Flip Top to Bottom", 0, c_flipv, 0, 0 },
	{ "Turn by 90 Degrees", 0, c_turn, 0, 0 },
	UI_END
};
enum { MS_DELETE = 2, MS_HIDE, MS_UP, MS_DOWN };
static struct ui_item m_slide[] = {
	{ "New Slide", "Ctrl+M", c_slide, 0, 0 },
	{ "Duplicate Slide", 0, c_slide_double, 0, 0 },
	{ "Remove Slide", 0, c_slide_delete, 0, 0 },
	{ "Hidden in the Show", 0, c_slide_hide, 0, 0 },
	{ "Move Up", 0, c_slide_up, 0, 0 },
	{ "Move Down", 0, c_slide_down, 0, 0 },
	UI_LINE,
	{ "Layout and Design", 0, c_design, 0, 0 },
	{ "Background...", 0, c_ground, 0, 0 },
	UI_LINE,
	{ "Show from the Start", "F5", c_show, 0, art_play },
	{ "Show from Here", "Shift+F5", c_show_here, 0, 0 },
	UI_END
};
static struct ui_item m_help[] = {
	{ "Keys", "F1", c_keys, 0, 0 },
	{ "Correct While Typing", 0, c_correct, 0, 0 },
	{ "About", 0, c_about, 0, 0 },
	UI_END
};
/* a right click in the list of slides */
struct ui_item m_slides[] = {
	{ "New Slide", 0, c_slide, 0, 0 },
	{ "Duplicate", 0, c_slide_double, 0, 0 },
	{ "Cut", 0, c_slide_cut, 0, 0 },
	{ "Copy", 0, c_slide_copy, 0, 0 },
	{ "Paste", 0, c_slide_paste, 0, 0 },
	{ "Remove", 0, c_slide_delete, 0, 0 },
	UI_LINE,
	{ "Hide or Show", 0, c_slide_hide, 0, 0 },
	{ "Show from Here", 0, c_show_here, 0, 0 },
	UI_END
};
/* and on the slide: which one depends on what is there (menus()) */
static struct ui_item m_text[] = {
	{ "Cut", 0, c_cut, 0, 0 },
	{ "Copy", 0, c_copy, 0, 0 },
	{ "Paste", 0, c_paste, 0, 0 },
	UI_LINE,
	{ "Font...", 0, c_font, 0, 0 },
	{ "Paragraph...", 0, c_paragraph, 0, 0 },
	{ "Bullets and Numbers...", 0, c_list, 0, 0 },
	{ "Link...", 0, c_link, 0, 0 },
	UI_END
};
static struct ui_item m_cell[] = {
	{ "Cut", 0, c_cut, 0, 0 },
	{ "Copy", 0, c_copy, 0, 0 },
	{ "Paste", 0, c_paste, 0, 0 },
	UI_LINE,
	{ "Font...", 0, c_font, 0, 0 },
	{ "Colour of the Cell...", 0, c_cell, 0, 0 },
	{ "Join or Split Cells", 0, c_merge, 0, 0 },
	UI_LINE,
	{ "Row Above", 0, c_above, 0, 0 },
	{ "Row Below", 0, c_below, 0, 0 },
	{ "Column Left", 0, c_left, 0, 0 },
	{ "Column Right", 0, c_right, 0, 0 },
	{ "Remove Row", 0, c_norow, 0, 0 },
	{ "Remove Column", 0, c_nocol, 0, 0 },
	UI_END
};
static struct ui_item m_shape[] = {
	{ "Cut", 0, c_cut, 0, 0 },
	{ "Copy", 0, c_copy, 0, 0 },
	{ "Paste", 0, c_paste, 0, 0 },
	{ "Duplicate", 0, c_double, 0, 0 },
	{ "Delete", 0, c_delete, 0, 0 },
	UI_LINE,
	{ "To the Front", 0, c_front, 0, 0 },
	{ "To the Back", 0, c_back, 0, 0 },
	{ "Group", 0, c_group, 0, 0 },
	{ "Take the Group Apart", 0, c_ungroup, 0, 0 },
	UI_LINE,
	{ "Link...", 0, c_link, 0, 0 },
	{ "Shape...", 0, c_shape, 0, 0 },
	UI_END
};
static struct ui_item m_ground[] = {
	{ "Paste", 0, c_paste, 0, 0 },
	{ "Select All", 0, c_all, 0, 0 },
	UI_LINE,
	{ "New Slide", 0, c_slide, 0, 0 },
	{ "Layout and Design", 0, c_design, 0, 0 },
	{ "Background...", 0, c_ground, 0, 0 },
	{ "Show from Here", 0, c_show_here, 0, 0 },
	UI_END
};
static struct ui_item m_context[20];

/* before a menu opens, and before a key is looked for in them */
static void menus(struct ui *w)
{
	struct pos a, b;
	struct look l;
	int on = text_on(), sel = on ? selected(&a, &b) : 1, i, k, r, c, group = 0;
	struct shape *t = grid_here(&k);
	const struct ui_item *m;

	(void)w;
	look_here(&l);
	for (i = 0; i < npicks; i++)
		if ((k = shape_find(sl, picks[i])) >= 0 && SL->s[k]->group)
			group = 1;
	flag(&m_edit[ME_UNDO], !(on && can_undo(0)) && !deck_can_undo(0), UI_OFF);
	flag(&m_edit[ME_REDO], on ? !can_undo(1) : !deck_can_undo(1), UI_OFF);
	flag(&m_edit[ME_CUT], !sel, UI_OFF);
	flag(&m_edit[ME_COPY], !sel, UI_OFF);
	flag(&m_edit[ME_DELETE], !list_has_keys() && !npicks, UI_OFF);
	flag(&m_view[MV_TOOLS], show_tools(-1), UI_TICK);
	flag(&m_view[MV_PANEL], show_panel(-1), UI_TICK);
	flag(&m_view[MV_LIST], show_list(-1), UI_TICK);
	flag(&m_view[MV_FULL], full, UI_TICK);
	flag(&m_view[MV_FIT], !view_zoom, UI_TICK);
	flag(&m_view[MV_SMOOTH], smooth_text, UI_TICK);
	flag(&m_insert[MI_LINK], !on && !npicks, UI_OFF);
	for (i = MI_SIGN; i <= MI_NUMBER; i++)
		flag(&m_insert[i], !on, UI_OFF);
	flag(&m_format[0], l.bold, UI_TICK);
	flag(&m_format[1], l.italic, UI_TICK);
	flag(&m_format[2], l.under, UI_TICK);
	for (i = 0; i <= 9; i++)
		flag(&m_format[i], !on && !npicks, UI_OFF);
	for (i = MF_TABLE; i < MF_END; i++)
		flag(&m_format[i], !t, UI_OFF);
	flag(&m_format[MF_MERGE], !text_cell(&r, &c), UI_OFF);
	for (i = 0; m_arrange[i].label; i++)
		flag(&m_arrange[i], !npicks, UI_OFF);
	flag(&m_arrange[MA_GROUP], npicks < 2, UI_OFF);
	flag(&m_arrange[MA_UNGROUP], !group, UI_OFF);
	flag(&m_arrange[MA_ACROSS], npicks < 3, UI_OFF);
	flag(&m_arrange[MA_DOWN], npicks < 3, UI_OFF);
	flag(&m_slide[MS_HIDE], SL->hidden, UI_TICK);
	flag(&m_slide[MS_UP], !sl, UI_OFF);
	flag(&m_slide[MS_DOWN], sl == deck.n - 1, UI_OFF);
	flag(&m_help[1], ui_setting_int("correct", 1), UI_TICK);
	flag(&m_text[0], !sel, UI_OFF);
	flag(&m_text[1], !sel, UI_OFF);
	flag(&m_cell[0], !sel, UI_OFF);
	flag(&m_cell[1], !sel, UI_OFF);
	flag(&m_shape[8], npicks < 2, UI_OFF);
	flag(&m_shape[9], !group, UI_OFF);

	m = text_cell(&r, &c) ? m_cell : on ? m_text : npicks ? m_shape : m_ground;
	for (i = 0; m[i].label; i++)
		m_context[i] = m[i];
	m_context[i] = m[i];
	recent_items(m_file + MF_RECENT);
}

/* ---------- the keys ---------- */

/* a letter with nothing open: into the shape that is selected, or into the
 * first place that waits for a text */
static int start_typing(int key)
{
	int k = pick_one(), i;

	if (k >= 0 && !may_text(SL->s[k]) && SL->s[k]->kind != SH_TABLE)
		return 0;
	for (i = 0; i < SL->n && k < 0 && !npicks; i++)
		if (SL->s[i]->role && SL->s[i]->role <= R_BODY && !has_text(SL->s[i]))
			k = i;
	if (k < 0)
		return 0;
	pick(SL->s[k]->id, 0);
	text_open(k, SL->s[k]->kind == SH_TABLE ? 0 : -1, 0);
	if (key)
		type_letter(key);
	else
		moved(1);
	return 1;
}

static int slide_key(struct ui *w, int key, int keys)
{
	int ctrl = keys & UI_CTRL, d;

	(void)w;
	if (is_saying() && key != UI_KEY_F1 + 2 && !drawing_next())
		unsay();
	if (keys & UI_ALT)
		return 0;
	if (key == UI_KEY_ESC) {
		if (drawing_next()) {
			draw_next(-100);
			unsay();
			nghosts = 0;
			mouse_stop();
			slide_refresh();
		} else if (find_close()) {
			;
		} else if (nghosts) {
			mouse_stop();
			slide_refresh();
		} else if (text_on()) {
			int k = text_shape(), id = k < 0 ? 0 : SL->s[k]->id;

			text_close();
			pick(id, 0);
			moved(0);
		} else if (npicks) {
			pick_none();
			moved(0);
		} else if (full) {
			press_full(NULL);
		}
		return 1;
	}
	if (key == UI_KEY_PAGEUP || key == UI_KEY_PAGEDOWN) {
		go_slide(sl + (key == UI_KEY_PAGEUP ? -1 : 1));
		return 1;
	}
	if (ctrl) {
		switch (key) {
		case 'L' & 31: align(A_LEFT); return 1;
		case 'E' & 31: align(A_CENTRE); return 1;
		case 'R' & 31: align(A_RIGHT); return 1;
		case 'J' & 31: align(A_JUSTIFY); return 1;
		case '=': zoom_step(1); return 1;
		}
	}
	if (text_on())
		return text_key(key, keys);
	switch (key) {
	case UI_KEY_ENTER:
		if (drawing_next())
			draw_here();
		else
			start_typing(0);
		return 1;
	case UI_KEY_TAB:
		if (ctrl || !SL->n)
			return 0;
		pick_next(keys & UI_SHIFT ? -1 : 1);
		moved(0);
		return 1;
	case UI_KEY_BACKSPACE:
	case UI_KEY_DELETE:
		do_delete();
		return 1;
	case UI_KEY_HOME:
		go_slide(0);
		return 1;
	case UI_KEY_END:
		go_slide(deck.n - 1);
		return 1;
	case UI_KEY_LEFT:
	case UI_KEY_RIGHT:
	case UI_KEY_UP:
	case UI_KEY_DOWN:
		if (!npicks) {
			go_slide(sl + (key == UI_KEY_LEFT || key == UI_KEY_UP ? -1 : 1));
			return 1;
		}
		d = ctrl ? 15 : 120;
		do_move(key == UI_KEY_LEFT ? -d : key == UI_KEY_RIGHT ? d : 0,
			key == UI_KEY_UP ? -d : key == UI_KEY_DOWN ? d : 0);
		return 1;
	}
	if (!ctrl && key > ' ' && key != 127 && key < 0xE000)
		return start_typing(key);
	return 0;
}

/* keys that nothing else took */
static int win_key(struct ui *w, int key, int keys)
{
	(void)w;
	if (key != UI_KEY_ESC && key != UI_KEY_PAGEUP && key != UI_KEY_PAGEDOWN)
		return 0;
	if (key == UI_KEY_ESC && ui_focused(win) != view) {
		ui_focus(view);
		return 1;
	}
	return slide_key(w, key, keys);
}

/* ---------- the start ---------- */

static int any(void)
{
	return deck.n;
}

static void to_slide(void)
{
	ui_focus(view);
}

static void saved(void)
{
	deck_saved();
}

static const struct app shower = {
	.id = "sxshow", .name = "Presentations", .thing = "presentation",
	.kinds = "odp pptx", .art = art_show, .any = any, .changed = &deck_changed,
	.fresh = new_deck, .read = read_file, .write = write_file, .before = before,
	.after = new_view, .saved = saved, .where = show_slide, .loses = loses,
	.tools = show_tools, .panel = show_panel, .focus = to_slide,
};

int main(int argc, char **argv)
{
	struct ui *row;
	int status;

	if (app_start(&shower, argc, argv, &status))
		return status;
	metric = ui_setting_int("metric", 0);
	view_zoom = ui_setting_int("zoom", 0);
	smooth_text = ui_setting_int("smooth", 1);
	app_window(620, 400);
	ui_menu(win, "File", m_file);
	ui_menu(win, "Edit", m_edit);
	ui_menu(win, "View", m_view);
	ui_menu(win, "Insert", m_insert);
	ui_menu(win, "Format", m_format);
	ui_menu(win, "Arrange", m_arrange);
	ui_menu(win, "Slide", m_slide);
	ui_menu(win, "Help", m_help);
	ui_on_menu(win, menus);
	ui_on_key(win, win_key);
	app_buttons(130);
	bars_make(win);
	row = ui_row(win);
	ui_gaps(row, 0, 0);
	ui_grow(row, 1);
	list_make(row);
	slide_make(row);
	ui_grow(view, 1);
	ui_on_mouse(view, slide_mouse);
	ui_on_key(view, slide_key);
	ui_context(view, m_context);
	ui_on_menu(view, menus);
	panel_make(row);
	find_make(win);
	show_list(ui_setting_int("list", 1));
	ui_focus(view);
	return app_run(argc, argv);
}
