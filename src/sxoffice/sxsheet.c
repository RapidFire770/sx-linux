/*
 * sxsheet.c - the Spreadsheet's window: its menus, the keys and the mouse,
 * and what is selected. grid.h says what the other files do.
 *
 * As in the other Office programs the tool bar and the side panel come when
 * they are asked for. The formula line is there at first, since much of what
 * it shows can't be seen in the cells; it can be hidden too.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "nano-X.h"
#include "grid.h"
#include "book.h"
#include "paper.h"
#include "icons.h"

/* ---------- what is selected ---------- */

void selection(struct area *a)
{
	struct sheet *s = SH;
	int i, more = s->nmerge;

	*a = (struct area){ s->row, s->col0, s->arow, s->acol };
	area_order(a);
	while (more) {
		more = 0;
		for (i = 0; i < s->nmerge; i++) {
			const struct area *m = &s->merge[i];

			if (m->r0 > a->r1 || m->r1 < a->r0 || m->c0 > a->c1 || m->c1 < a->c0)
				continue;
			if (m->r0 < a->r0) a->r0 = m->r0, more = 1;
			if (m->r1 > a->r1) a->r1 = m->r1, more = 1;
			if (m->c0 < a->c0) a->c0 = m->c0, more = 1;
			if (m->c1 > a->c1) a->c1 = m->c1, more = 1;
		}
	}
}

int one_cell(void)
{
	struct area a;
	const struct area *m;

	selection(&a);
	if (a.r0 == a.r1 && a.c0 == a.c1)
		return 1;
	m = merge_at(SH, a.r0, a.c0);
	return m && !memcmp(m, &a, sizeof(a));
}

void used(struct area *a)
{
	int rows, cols;

	selection(a);
	extent(SH, &rows, &cols);
	if (a->r1 - a->r0 > 300 && a->r1 >= rows)
		a->r1 = rows > a->r0 ? rows - 1 : a->r0;
	if (a->c1 - a->c0 > 60 && a->c1 >= cols)
		a->c1 = cols > a->c0 ? cols - 1 : a->c0;
}

static void where(void)
{
	char t[100];

	if (!nsheets)
		return;
	sum_up(t, sizeof(t));
	tell(t);
}

void moved(int seen)
{
	if (seen)
		grid_see(SH->row, SH->col0);
	grid_update();
	line_sync();
	bars_sync();
	where();
}

void changed(void)
{
	/* a sheet may have gone, or come */
	if (now >= nsheets)
		now = nsheets - 1;
	grid_update();
	line_sync();
	tabs_sync();
	bars_sync();
	where();
	app_title();
}

void go(int row, int col)
{
	const struct area *m;
	struct sheet *s = SH;

	row = row < 0 ? 0 : row >= MAXROW ? MAXROW - 1 : row;
	col = col < 0 ? 0 : col >= MAXCOL ? MAXCOL - 1 : col;
	m = merge_at(s, row, col);
	if (m) {
		row = m->r0;
		col = m->c0;
	}
	s->row = s->arow = row;
	s->col0 = s->acol = col;
	chart_sel = NULL;
	moved(1);
}

void select_area(const struct area *a)
{
	SH->row = a->r0;
	SH->col0 = a->c0;
	SH->arow = a->r1;
	SH->acol = a->c1;
	chart_sel = NULL;
	moved(1);
}

void go_sheet(int i)
{
	if (i < 0 || i >= nsheets || i == now)
		return;
	now = i;
	chart_sel = NULL;
	tabs_sync();
	grid_new();
	moved(0);
}

/* ---------- files ---------- */

static const char *read_sheet(const char *path)
{
	const char *e = ending(path);
	int i;

	if (!strcasecmp(e, "xls"))
		return "This is an older kind of file. Save it as .xlsx or .ods on a PC.";
	if (book_read(path)) {
		for (i = 0; i < nsheets; i++) {
			fit_new(sheets[i]);
			if (lie >= 0)
				sheets[i]->landscape = lie;
		}
		step_forget();
		book_changed = 0;
		return NULL;
	}
	return errno ? strerror(errno) :
		"It is not a file of LibreOffice Calc or Excel, or it is damaged.";
}

static int write_sheet(const char *path)
{
	int kind = book_kind(path);

	if (!strcasecmp(ending(path), "pdf"))
		return paper_write(path);
	return book_write(path, kind == BF_NONE ? BF_ODS : kind);
}

static const char *loses(const char *e)
{
	return strcasecmp(e, "csv") && strcasecmp(e, "tsv") && strcasecmp(e, "txt") ? NULL :
		"This kind of file keeps only the values of the sheet in sight: no formulas, "
		"no looks, no other sheets.";
}

static void before(void)
{
	edit_drop();
	clip_drop();
	chart_sel = NULL;
}

static void after(void)
{
	tabs_sync();
	grid_new();
	line_sync();
	bars_sync();
	where();
}

static int any(void)
{
	return nsheets;
}

static void to_grid(void)
{
	ui_focus(grid);
}

/* ---------- the menus ---------- */

/* what was typed goes in first */
#define DO_IT(name, what) static void name(struct ui *w) { (void)w; if (edit_done()) { what; } }

DO(c_undo, do_undo(0))
DO(c_redo, do_undo(1))
DO(c_cut, do_copy(1))
DO(c_copy, do_copy(0))
DO(c_paste, do_paste(PS_ALL))
DO_IT(c_special, dlg_paste())
DO_IT(c_empty, do_clear(CL_TEXT))
DO_IT(c_find, find_open(0))
DO_IT(c_replace, find_open(1))
DO_IT(c_next, find_again(0))
DO_IT(c_previous, find_again(1))

static void c_all(struct ui *w)
{
	(void)w;
	if (!edit_text(EDT_ALL)) {
		SH->row = SH->col0 = 0;
		SH->arow = MAXROW - 1;
		SH->acol = MAXCOL - 1;
		moved(0);
	}
}

static void set_zoom(int d)
{
	static const uchar z[] = { 50, 65, 75, 90, 100, 125, 150, 200 };
	int i;

	for (i = 0; i < 7 && z[i] < grid_zoom(); i++)
		;
	i = d ? i + d : 4;
	SH->zoom = z[i < 0 ? 0 : i > 7 ? 7 : i];
	grid_see(SH->row, SH->col0);
	grid_new();
}

static void c_line(struct ui *w)
{
	(void)w;
	show_line(!show_line(-1));
	ui_set_setting_int("line", show_line(-1));
	where();
	ui_focus(grid);
}

static void c_grid(struct ui *w)
{
	(void)w;
	step_begin("Grid Lines");
	keep_sheet(SH);
	SH->nogrid = !SH->nogrid;
	step_end();
	changed();
}

static void c_smooth(struct ui *w)
{
	(void)w;
	smooth_text = !smooth_text;
	ui_set_setting_int("smooth", smooth_text);
	grid_new();
}

DO(c_bigger, set_zoom(1))
DO(c_smaller, set_zoom(-1))
DO(c_normal, set_zoom(0))
static int menu_row, menu_col;		/* where the right click was */
DO_IT(c_freeze, if (SH->row || SH->col0) do_freeze(SH->row, SH->col0);
	else say("Go to the cell below and right of what is to stay"))
DO_IT(c_freeze_top, do_freeze(SH->fr != 1, -1))
DO_IT(c_freeze_first, do_freeze(-1, SH->fc != 1))
DO_IT(c_freeze_row, do_freeze(menu_row + 1, -1))
DO_IT(c_freeze_col, do_freeze(-1, menu_col + 1))
DO_IT(c_thaw, do_freeze(0, 0))
DO_IT(c_thaw_rows, do_freeze(0, -1))
DO_IT(c_thaw_cols, do_freeze(-1, 0))
DO_IT(c_goto, ui_show(win, 1); { char t[60] = "";
	struct area a; int sh = SH->id;
	if (ui_prompt(win, "Go To", "A cell or an area:", t, sizeof(t)) && read_area(t, &a, &sh) &&
	    sheet_index(sh) >= 0) { go_sheet(sheet_index(sh)); select_area(&a); } })

DO_IT(c_rows, do_insert(0))
DO_IT(c_cols, do_insert(1))
DO_IT(c_norows, do_delete(0))
DO_IT(c_nocols, do_delete(1))
DO_IT(c_chart, dlg_chart(chart_sel))
DO(c_function, panel_page(PN_FUNCS); show_buttons())
DO(c_sum, do_sum())

static void stamp(const char *how)
{
	char t[40];
	time_t n = time(NULL);

	strftime(t, sizeof(t), how, localtime(&n));
	if (editing) {
		edit_insert(t);
	} else {
		edit_start(t, 1);
	}
}
DO(c_date, stamp("%Y-%m-%d"))
DO(c_time, stamp("%H:%M"))

DO_IT(c_cells, dlg_format(0))
DO_IT(c_bold, toggle_look(X_BOLD))
DO_IT(c_italic, toggle_look(X_ITALIC))
DO_IT(c_under, toggle_look(X_UNDER))
DO_IT(c_wrap, toggle_look(X_WRAP))
DO_IT(c_number, set_format("#,##0.00"))
DO_IT(c_money, set_format("$#,##0.00"))
DO_IT(c_percent, set_format("0%"))
DO_IT(c_days, set_format("yyyy-mm-dd"))
DO_IT(c_plain, do_clear(CL_LOOKS))
DO_IT(c_width, dlg_size(1))
DO_IT(c_height, dlg_size(0))
DO_IT(c_fit, { struct area a; selection(&a); do_size(1, a.c0, a.c1, -1); })
DO_IT(c_hide_rows, do_hide(0, 1))
DO_IT(c_hide_cols, do_hide(1, 1))
DO_IT(c_unhide, do_hide(0, 0); do_hide(1, 0))

static void c_merge(struct ui *w)
{
	struct area a;

	(void)w;
	if (!edit_done())
		return;
	selection(&a);
	do_merge(!merge_at(SH, a.r0, a.c0));
}

DO_IT(c_up, do_sort(0))
DO_IT(c_down, do_sort(1))
DO_IT(c_sort, dlg_sort())
DO_IT(c_filter, do_filter())
DO_IT(c_fill_down, do_fill(0))
DO_IT(c_fill_right, do_fill(1))
DO_IT(c_names, dlg_names())
DO_IT(c_again, calc_all(); calc_now(); changed())

DO_IT(c_sheet, {
	char t[30]; int i;
	for (i = nsheets + 1; ; i++) {
		snprintf(t, sizeof(t), "Sheet%d", i);
		if (sheet_find(t, strlen(t)) < 0)
			break;
	}
	i = now + 1;
	step_begin("Insert Sheet");
	add_sheet(t, i);
	step_end();
	go_sheet(i);
	changed(); })
DO_IT(c_rename, dlg_sheet())
DO_IT(c_copy_sheet, sheet_double())

static void c_nosheet(struct ui *w)
{
	char t[300];
	int i, seen = 0;

	(void)w;
	if (!edit_done())
		return;
	for (i = 0; i < nsheets; i++)
		seen += !sheets[i]->hidden;
	if (seen < 2) {
		ui_message(win, "Remove Sheet", "It is the only one.");
		return;
	}
	snprintf(t, sizeof(t), "Remove the sheet \"%.100s\" with all that is in it?", SH->name);
	if (ui_ask(win, "Remove Sheet", t, "Remove|Cancel") != 1)
		return;
	chart_sel = NULL;
	copied_forget();
	clip_drop();
	step_begin("Remove Sheet");
	drop_sheet(SH);
	step_end();
	while (SH->hidden)
		now = (now + 1) % nsheets;
	changed();
	grid_new();
	moved(0);
}

static void shift_sheet(int d)
{
	int to = now + d;

	if (!edit_done() || to < 0 || to >= nsheets)
		return;
	step_begin("Move Sheet");
	set_sheet(SH, NULL, to, SH->hidden);
	step_end();
	changed();
}
DO(c_left, shift_sheet(-1))
DO(c_right, shift_sheet(1))

static void c_hide_sheet(struct ui *w)
{
	struct sheet *s = SH;
	int i, seen = 0;

	(void)w;
	if (!edit_done())
		return;
	for (i = 0; i < nsheets; i++)
		seen += !sheets[i]->hidden;
	if (seen < 2)
		return;
	step_begin("Hide Sheet");
	set_sheet(s, NULL, now, 1);
	step_end();
	for (i = 1; i < nsheets && sheets[(now + i) % nsheets]->hidden; i++)
		;
	go_sheet((now + i) % nsheets);
	changed();
}

static void c_show_sheets(struct ui *w)
{
	int i;

	(void)w;
	if (!edit_done())
		return;
	step_begin("Show Sheets");
	for (i = 0; i < nsheets; i++)
		if (sheets[i]->hidden)
			set_sheet(sheets[i], NULL, i, 0);
	step_end();
	changed();
}

DO_IT(c_page, dlg_page())
DO(c_keys, dlg_keys())
DO(c_about, ui_message(win, "About", "Spreadsheet for SX-Linux\n\n"
		       "It opens and saves LibreOffice's .ods, Excel's .xlsx and .csv files."))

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
	{ "Exit", 0, ui_exit, 0, 0 },
	UI_END, UI_END, UI_END, UI_END, UI_END, UI_END
};
static struct ui_item m_edit[] = {
	{ "Undo", "Ctrl+Z", c_undo, 0, 0 },
	{ "Redo", "Ctrl+Y", c_redo, 0, 0 },
	UI_LINE,
	{ "Cut", "Ctrl+X", c_cut, 0, 0 },
	{ "Copy", "Ctrl+C", c_copy, 0, 0 },
	{ "Paste", "Ctrl+V", c_paste, 0, 0 },
	{ "Paste Special...", 0, c_special, 0, 0 },
	{ "Empty the Cells", 0, c_empty, 0, 0 },
	{ "Select All", "Ctrl+A", c_all, 0, 0 },
	UI_LINE,
	{ "Fill Down", "Ctrl+D", c_fill_down, 0, 0 },
	{ "Fill Right", "Ctrl+R", c_fill_right, 0, 0 },
	UI_LINE,
	{ "Find...", "Ctrl+F", c_find, 0, 0 },
	{ "Find Next", "F3", c_next, 0, 0 },
	{ "Find Previous", "Shift+F3", c_previous, 0, 0 },
	{ "Replace...", "Ctrl+H", c_replace, 0, 0 },
	{ "Go To...", "F5", c_goto, 0, 0 },
	UI_END
};
enum { MV_TOOLS, MV_LINE, MV_PANEL, MV_FULL, MV_TOP = 5, MV_FIRST, MV_THAW = 8, MV_GRID = 10, MV_SMOOTH };
static struct ui_item m_view[] = {
	{ "Tool Bar", "F6", press_tools, 0, 0 },
	{ "Formula Line", "F7", c_line, 0, 0 },
	{ "Side Panel", "F4", press_panel, 0, 0 },
	{ "Full Screen", "F11", press_full, 0, 0 },
	UI_LINE,
	{ "Freeze Top Row", 0, c_freeze_top, 0, 0 },
	{ "Freeze First Column", 0, c_freeze_first, 0, 0 },
	{ "Freeze Above and Left of the Cell", 0, c_freeze, 0, 0 },
	{ "Unfreeze", 0, c_thaw, 0, 0 },
	UI_LINE,
	{ "Grid Lines", 0, c_grid, 0, 0 },
	{ "Smooth Letters", 0, c_smooth, 0, 0 },
	UI_LINE,
	{ "Bigger", "Ctrl++", c_bigger, 0, 0 },
	{ "Smaller", "Ctrl+-", c_smaller, 0, 0 },
	{ "Full Size", 0, c_normal, 0, 0 },
	UI_END
};
static struct ui_item m_insert[] = {
	{ "Rows Above", 0, c_rows, 0, 0 },
	{ "Columns Left", 0, c_cols, 0, 0 },
	{ "Remove Rows", 0, c_norows, 0, 0 },
	{ "Remove Columns", 0, c_nocols, 0, 0 },
	UI_LINE,
	{ "Chart...", 0, c_chart, 0, 0 },
	{ "Function...", 0, c_function, 0, 0 },
	{ "Sum", "Alt+=", c_sum, 0, 0 },
	{ "Date", "Ctrl+;", c_date, 0, 0 },
	{ "Time", 0, c_time, 0, 0 },
	UI_END
};
enum { MO_BOLD = 1, MO_ITALIC, MO_UNDER, MO_WRAP, MO_MERGE };
static struct ui_item m_format[] = {
	{ "Cells...", "Ctrl+1", c_cells, 0, 0 },
	{ "Bold", "Ctrl+B", c_bold, 0, 0 },
	{ "Italic", "Ctrl+I", c_italic, 0, 0 },
	{ "Underline", "Ctrl+U", c_under, 0, 0 },
	{ "Several Lines", 0, c_wrap, 0, 0 },
	{ "Merge Cells", 0, c_merge, 0, 0 },
	{ "Plain Cells", 0, c_plain, 0, 0 },
	UI_LINE,
	{ "Number", 0, c_number, 0, 0 },
	{ "Money", 0, c_money, 0, 0 },
	{ "Percent", 0, c_percent, 0, 0 },
	{ "Date", 0, c_days, 0, 0 },
	UI_LINE,
	{ "Column Width...", 0, c_width, 0, 0 },
	{ "Fit the Columns", 0, c_fit, 0, 0 },
	{ "Row Height...", 0, c_height, 0, 0 },
	{ "Hide Rows", 0, c_hide_rows, 0, 0 },
	{ "Hide Columns", 0, c_hide_cols, 0, 0 },
	{ "Show Hidden Ones", 0, c_unhide, 0, 0 },
	UI_END
};
enum { MD_FILTER = 3 };
static struct ui_item m_data[] = {
	{ "Sort Up", 0, c_up, 0, 0 },
	{ "Sort Down", 0, c_down, 0, 0 },
	{ "Sort...", 0, c_sort, 0, 0 },
	{ "Filter", "Ctrl+Shift+L", c_filter, 0, 0 },
	UI_LINE,
	{ "Names...", 0, c_names, 0, 0 },
	{ "Calculate Again", "F9", c_again, 0, 0 },
	UI_END
};
enum { MS_LEFT = 5, MS_RIGHT, MS_HIDE, MS_SHOW };
struct ui_item m_sheet[] = {
	{ "Insert Sheet", 0, c_sheet, 0, 0 },
	{ "Rename...", 0, c_rename, 0, 0 },
	{ "Copy Sheet", 0, c_copy_sheet, 0, 0 },
	{ "Remove Sheet", 0, c_nosheet, 0, 0 },
	UI_LINE,
	{ "Move Left", 0, c_left, 0, 0 },
	{ "Move Right", 0, c_right, 0, 0 },
	{ "Hide", 0, c_hide_sheet, 0, 0 },
	{ "Show Hidden Ones", 0, c_show_sheets, 0, 0 },
	UI_END
};
static struct ui_item m_help[] = {
	{ "Keys", "F1", c_keys, 0, 0 },
	{ "About", 0, c_about, 0, 0 },
	UI_END
};
/* what a right click opens: on a cell, a row's number, a column's letter */
static char freeze_row[32], freeze_col[32];
enum { MC_ROW = 11, MC_COL, MC_THAW };
static struct ui_item m_context[] = {
	{ "Cut", 0, c_cut, 0, 0 },
	{ "Copy", 0, c_copy, 0, 0 },
	{ "Paste", 0, c_paste, 0, 0 },
	{ "Paste Special...", 0, c_special, 0, 0 },
	{ "Empty", 0, c_empty, 0, 0 },
	UI_LINE,
	{ "Insert Rows", 0, c_rows, 0, 0 },
	{ "Insert Columns", 0, c_cols, 0, 0 },
	{ "Remove Rows", 0, c_norows, 0, 0 },
	{ "Remove Columns", 0, c_nocols, 0, 0 },
	UI_LINE,
	{ freeze_row, 0, c_freeze_row, 0, 0 },
	{ freeze_col, 0, c_freeze_col, 0, 0 },
	{ "Unfreeze", 0, c_thaw, 0, 0 },
	UI_LINE,
	{ "Cells...", 0, c_cells, 0, 0 },
	{ "Column Width...", 0, c_width, 0, 0 },
	{ "Chart...", 0, c_chart, 0, 0 },
	UI_END
};

enum { MH_FREEZE, MH_THAW };
static struct ui_item m_rowhead[] = {
	{ freeze_row, 0, c_freeze_row, 0, 0 },
	{ "Unfreeze Rows", 0, c_thaw_rows, 0, 0 },
	UI_LINE,
	{ "Cut", 0, c_cut, 0, 0 },
	{ "Copy", 0, c_copy, 0, 0 },
	{ "Paste", 0, c_paste, 0, 0 },
	{ "Empty", 0, c_empty, 0, 0 },
	UI_LINE,
	{ "Insert Rows", 0, c_rows, 0, 0 },
	{ "Remove Rows", 0, c_norows, 0, 0 },
	UI_LINE,
	{ "Row Height...", 0, c_height, 0, 0 },
	{ "Hide Rows", 0, c_hide_rows, 0, 0 },
	{ "Cells...", 0, c_cells, 0, 0 },
	UI_END
};
static struct ui_item m_colhead[] = {
	{ freeze_col, 0, c_freeze_col, 0, 0 },
	{ "Unfreeze Columns", 0, c_thaw_cols, 0, 0 },
	UI_LINE,
	{ "Cut", 0, c_cut, 0, 0 },
	{ "Copy", 0, c_copy, 0, 0 },
	{ "Paste", 0, c_paste, 0, 0 },
	{ "Empty", 0, c_empty, 0, 0 },
	UI_LINE,
	{ "Insert Columns", 0, c_cols, 0, 0 },
	{ "Remove Columns", 0, c_nocols, 0, 0 },
	UI_LINE,
	{ "Column Width...", 0, c_width, 0, 0 },
	{ "Hide Columns", 0, c_hide_cols, 0, 0 },
	{ "Cells...", 0, c_cells, 0, 0 },
	UI_END
};

/* the menu for a right click there */
static void menu_for(int zone, int row, int col)
{
	char s[8];

	menu_row = row;
	menu_col = col;
	snprintf(freeze_row, sizeof(freeze_row), row ? "Freeze Rows 1 to %d" : "Freeze Row 1",
		 row + 1);
	col_name(s, col);
	snprintf(freeze_col, sizeof(freeze_col), col ? "Freeze Columns A to %s" :
		 "Freeze Column %s", s);
	ui_context(grid, zone == Z_ROWS || zone == Z_ROWEDGE ? m_rowhead :
		   zone == Z_COLS || zone == Z_COLEDGE ? m_colhead : m_context);
}

void menus(struct ui *w)
{
	const struct xf *x;
	int i, hidden = 0;

	(void)w;
	if (!nsheets)
		return;
	x = &xfs[style_at(SH, SH->row, SH->col0)];
	flag(&m_edit[0], !editing && !step_name(0), UI_OFF);
	flag(&m_edit[1], editing || !step_name(1), UI_OFF);
	flag(&m_view[MV_TOOLS], show_tools(-1), UI_TICK);
	flag(&m_view[MV_LINE], show_line(-1), UI_TICK);
	flag(&m_view[MV_PANEL], show_panel(-1), UI_TICK);
	flag(&m_view[MV_FULL], full, UI_TICK);
	flag(&m_view[MV_TOP], SH->fr == 1, UI_TICK);
	flag(&m_view[MV_FIRST], SH->fc == 1, UI_TICK);
	flag(&m_view[MV_THAW], !SH->fr && !SH->fc, UI_OFF);
	flag(&m_context[MC_ROW], SH->fr == menu_row + 1, UI_OFF);
	flag(&m_context[MC_COL], SH->fc == menu_col + 1, UI_OFF);
	flag(&m_context[MC_THAW], !SH->fr && !SH->fc, UI_OFF);
	flag(&m_rowhead[MH_FREEZE], SH->fr == menu_row + 1, UI_OFF);
	flag(&m_rowhead[MH_THAW], !SH->fr, UI_OFF);
	flag(&m_colhead[MH_FREEZE], SH->fc == menu_col + 1, UI_OFF);
	flag(&m_colhead[MH_THAW], !SH->fc, UI_OFF);
	flag(&m_view[MV_GRID], !SH->nogrid, UI_TICK);
	flag(&m_view[MV_SMOOTH], smooth_text, UI_TICK);
	flag(&m_format[MO_BOLD], x->bold, UI_TICK);
	flag(&m_format[MO_ITALIC], x->italic, UI_TICK);
	flag(&m_format[MO_UNDER], x->under, UI_TICK);
	flag(&m_format[MO_WRAP], x->wrap, UI_TICK);
	flag(&m_format[MO_MERGE], merge_at(SH, SH->row, SH->col0) != NULL, UI_TICK);
	flag(&m_data[MD_FILTER], SH->filt.r0 >= 0, UI_TICK);
	for (i = 0; i < nsheets; i++)
		hidden += sheets[i]->hidden != 0;
	flag(&m_sheet[MS_LEFT], !now, UI_OFF);
	flag(&m_sheet[MS_RIGHT], now == nsheets - 1, UI_OFF);
	flag(&m_sheet[MS_HIDE], nsheets - hidden < 2, UI_OFF);
	flag(&m_sheet[MS_SHOW], !hidden, UI_OFF);
	recent_items(m_file + MF_RECENT);
}

/* ---------- the keys ---------- */

static int filled(int row, int col)
{
	const struct cell *c = row < 0 || col < 0 || row >= MAXROW || col >= MAXCOL ? NULL :
		cell_at(SH, row, col);

	return c && c->type != C_NONE;
}

/* Ctrl and an arrow key: to the end of the full cells, or over the empty
 * ones to the next full one */
static void jump(int *row, int *col, int dr, int dc)
{
	struct sheet *s = SH;
	int r = *row, c = *col, rows, cols;

	extent(s, &rows, &cols);
	if (dc) {
		int end = dc > 0 ? (c < cols - 1 ? cols - 1 : MAXCOL - 1) : 0;

		if (c == end)
			return;
		if (filled(r, c) && filled(r, c + dc)) {
			while (c != end && filled(r, c + dc))
				c += dc;
		} else {
			for (c += dc; c != end && c < cols && !filled(r, c); c += dc)
				;
			if (dc > 0 && !filled(r, c))
				c = MAXCOL - 1;
		}
	} else {
		const struct col *q = c < s->ncol ? &s->col[c] : NULL;
		int k = q ? col_first(q, r) : 0, n = q ? q->n : 0;

		if (dr > 0) {
			if (filled(r, c) && filled(r + 1, c)) {
				while (k + 1 < n && q->c[k + 1].row == r + 1 &&
				       q->c[k + 1].type != C_NONE)
					k++, r++;
			} else {
				while (k < n && (q->c[k].row <= r || q->c[k].type == C_NONE))
					k++;
				r = k < n ? q->c[k].row : MAXROW - 1;
			}
		} else {
			if (filled(r, c) && filled(r - 1, c)) {
				while (k > 0 && q->c[k - 1].row == r - 1 &&
				       q->c[k - 1].type != C_NONE)
					k--, r--;
			} else {
				for (k--; k >= 0 && q->c[k].type == C_NONE; k--)
					;
				r = k >= 0 ? q->c[k].row : 0;
			}
		}
	}
	*row = r;
	*col = c;
}

static int tab_from = -1;		/* where a row of Tabs began */

/* the active cell, or with Shift the other end of what is selected */
static void go_to(int row, int col, int keys)
{
	if (!(keys & UI_SHIFT)) {
		go(row, col);
		return;
	}
	SH->arow = row < 0 ? 0 : row >= MAXROW ? MAXROW - 1 : row;
	SH->acol = col < 0 ? 0 : col >= MAXCOL ? MAXCOL - 1 : col;
	chart_sel = NULL;
	grid_see(SH->arow, SH->acol);
	moved(0);
}

static void next_sheet(int d)
{
	int i = now;

	do
		i += d;
	while (i >= 0 && i < nsheets && sheets[i]->hidden);
	if (i >= 0 && i < nsheets)
		go_sheet(i);
}

static int in_grid(int key, int keys)
{
	struct sheet *s;
	int ctrl = keys & UI_CTRL, shift = keys & UI_SHIFT, r, c, r0, c0, rows, cols, from = tab_from;

	if (!nsheets)
		return 0;
	if (is_saying() && key != UI_KEY_F1 + 2)
		unsay();
	if (editing && edit_key(key, keys)) {
		if (key == UI_KEY_TAB && !shift && from < 0)
			tab_from = SH->col0 - 1;
		else if (key == UI_KEY_ENTER && !keys && !editing && from >= 0) {
			tab_from = -1;
			go(SH->row, from);
		}
		return 1;
	}
	if (keys & UI_ALT) {
		if (key == '=') {
			do_sum();
			return 1;
		}
		return 0;
	}
	s = SH;
	r = r0 = shift ? s->arow : s->row;
	c = c0 = shift ? s->acol : s->col0;
	if (key != UI_KEY_TAB)
		tab_from = -1;
	switch (key) {
	case UI_KEY_LEFT:
	case UI_KEY_RIGHT:
		if (ctrl)
			jump(&r, &c, 0, key == UI_KEY_LEFT ? -1 : 1);
		else
			next_cell(&r, &c, 0, key == UI_KEY_LEFT ? -1 : 1);
		go_to(r, c, keys);
		return 1;
	case UI_KEY_UP:
	case UI_KEY_DOWN:
		if (ctrl)
			jump(&r, &c, key == UI_KEY_UP ? -1 : 1, 0);
		else
			next_cell(&r, &c, key == UI_KEY_UP ? -1 : 1, 0);
		go_to(r, c, keys);
		return 1;
	case UI_KEY_HOME:
		go_to(ctrl ? s->fr : r, s->fc, keys);
		return 1;
	case UI_KEY_END:
		extent(s, &rows, &cols);
		if (!ctrl)
			for (; cols > 1 && !filled(r, cols - 1); cols--)
				;
		go_to(ctrl ? rows - 1 : r, cols - 1, keys);
		return 1;
	case UI_KEY_PAGEUP:
	case UI_KEY_PAGEDOWN:
		if (ctrl) {
			next_sheet(key == UI_KEY_PAGEUP ? -1 : 1);
			return 1;
		}
		{
			int n = grid_page(0) - 1, d = key == UI_KEY_PAGEUP ? -1 : 1, top = s->top;

			if (n < 1)
				n = 1;
			grid_scroll(d * n, 0);
			r += s->top - top;
			if (s->top == top)	/* at the first row */
				r = d < 0 ? s->fr : r + n;
			go_to(r, c, keys);
		}
		return 1;
	case UI_KEY_TAB:
		if (ctrl)
			return 0;
		if (!shift && tab_from < 0)
			tab_from = s->col0;
		r = s->row;
		c = s->col0;
		next_cell(&r, &c, 0, shift ? -1 : 1);
		go(r, c);
		return 1;
	case UI_KEY_ENTER:
		r = s->row;
		c = from >= 0 ? from : s->col0;
		if (chart_sel) {
			dlg_chart(chart_sel);
			return 1;
		}
		next_cell(&r, &c, shift ? -1 : 1, 0);
		go(r, c);
		return 1;
	case UI_KEY_F1 + 1:
		edit_start(NULL, 1);
		return 1;
	case UI_KEY_DELETE:
		if (shift)
			do_copy(1);
		else
			do_clear(CL_TEXT);
		return 1;
	case UI_KEY_BACKSPACE:
		if (chart_sel)
			do_clear(CL_TEXT);
		else
			edit_start("", 1);
		return 1;
	case UI_KEY_INSERT:
		if (shift)
			do_paste(PS_ALL);
		else if (ctrl)
			do_copy(0);
		return 1;
	case UI_KEY_ESC:
		if (find_close())
			return 1;
		if (chart_sel) {
			chart_sel = NULL;
			moved(0);
		} else if (nframes) {
			copied_forget();
		} else if (full) {
			press_full(NULL);
		} else {
			go(s->row, s->col0);
		}
		return 1;
	case ' ':
		if (!ctrl && !shift)
			break;
		if (ctrl) {			/* the whole column, row */
			s->row = 0;
			s->arow = MAXROW - 1;
		}
		if (shift) {
			s->col0 = 0;
			s->acol = MAXCOL - 1;
		}
		moved(0);
		return 1;
	}
	if (ctrl) {
		if (key == '=') {
			set_zoom(1);
			return 1;
		}
		return 0;
	}
	if (key >= ' ' && key != 127 && key < 0xE000) {
		char t[8];
		u16 u = key;

		t[u8_of(&u, 1, t)] = 0;
		edit_start(t, 1);
		return 1;
	}
	(void)r0;
	(void)c0;
	return 0;
}

static int grid_key(struct ui *w, int key, int keys)
{
	(void)w;
	return in_grid(key, keys);
}

/* Esc somewhere else */
static int win_key(struct ui *w, int key, int keys)
{
	(void)w;
	(void)keys;
	if (key != UI_KEY_ESC)
		return 0;
	ui_focus(grid);
	return in_grid(key, 0);
}

/* ---------- the mouse ---------- */

static enum { M_NONE, M_CELLS, M_COLS, M_ROWS, M_POINT, M_COLSIZE, M_ROWSIZE, M_FILL, M_CHART,
	M_CHARTSIZE } doing;
static int mouse_x, mouse_y, grip_at, grip_from, first_at;
static struct area fill_from, fill_now;
static struct { int x, y, w, h, x0, y0, on; } frame;

static void flip(int x, int y, int w, int h)
{
	GR_GC_ID gc = ui_gc();

	GrSetGCMode(gc, GR_MODE_XOR);
	GrSetGCForeground(gc, GR_RGB(255, 255, 255));
	GrFillRect(ui_window_id(grid), gc, x, y, w, h);
	GrSetGCMode(gc, GR_MODE_COPY);
}

static void flip_line(void)
{
	if (doing == M_COLSIZE)
		flip(grip_at, 0, 1, ui_height_of(grid));
	else
		flip(0, grip_at, ui_width_of(grid), 1);
}

static void flip_frame(void)
{
	flip(frame.x, frame.y, frame.w, 2);
	flip(frame.x, frame.y + frame.h - 2, frame.w, 2);
	flip(frame.x, frame.y + 2, 2, frame.h - 4);
	flip(frame.x + frame.w - 2, frame.y + 2, 2, frame.h - 4);
	frame.on = !frame.on;
}

/* the handle was dragged to this cell: down or to the side, whichever is
 * further */
static void fill_frame(int row, int col)
{
	struct area a = fill_from;
	int d = row > a.r1 ? row - a.r1 : row < a.r0 ? a.r0 - row : 0;
	int e = col > a.c1 ? col - a.c1 : col < a.c0 ? a.c0 - col : 0;

	if (d && d >= e) {
		if (row > a.r1)
			a.r1 = row;
		else
			a.r0 = row;
	} else if (e) {
		if (col > a.c1)
			a.c1 = col;
		else
			a.c0 = col;
	}
	if (!memcmp(&a, &fill_now, sizeof(a)))
		return;
	fill_now = a;
	frames[0].a = a;
	frames[0].sheet = SH->id;
	frames[0].colour = 8;
	frames[0].dots = 1;
	nframes = 1;
	grid_update();
}

static void drag_to(int x, int y)
{
	int row, col;

	grid_at(x, y, &row, &col);
	switch (doing) {
	case M_CELLS:
		if (row == SH->arow && col == SH->acol)
			return;
		SH->arow = row;
		SH->acol = col;
		break;
	case M_COLS:
		if (col == SH->acol)
			return;
		SH->acol = col;
		break;
	case M_ROWS:
		if (row == SH->arow)
			return;
		SH->arow = row;
		break;
	case M_POINT:
		edit_point(UI_DRAG, row, col);
		return;
	case M_FILL:
		fill_frame(row, col);
		return;
	default:
		return;
	}
	moved(0);
}

/* the mouse is held outside: the sheet goes on */
static void drag_on(struct ui *w)
{
	int dx = 0, dy = 0, top = SH->top, left = SH->left;

	(void)w;
	if (doing < M_CELLS || (doing > M_POINT && doing != M_FILL))
		return;
	if (doing != M_COLS)
		dy = mouse_y < 17 ? -1 : mouse_y >= ui_height_of(grid) ? 1 : 0;
	if (doing != M_ROWS)
		dx = mouse_x < 20 ? -1 : mouse_x >= ui_width_of(grid) ? 1 : 0;
	if (!dx && !dy)
		return;
	grid_scroll(dy, dx);
	if (SH->top == top && SH->left == left && !(dx > 0 || dy > 0))
		return;
	grid_update();
	drag_to(mouse_x, mouse_y);
	ui_after(90, drag_on, grid);
}

static struct chart *see_chart(void)
{
	struct chart *c;

	for (c = SH->charts; c && c != chart_sel; c = c->next)
		;
	return c;
}

/* twips from the sheet's corner to a cell and what is left */
static void chart_corner(struct chart *c, int x, int y)
{
	int row, col, cx, cy, cw, ch, dpi = 96 * grid_zoom() / 100;

	grid_at(x < 0 ? 0 : x, y < 0 ? 0 : y, &row, &col);
	grid_place(row, col, &cx, &cy, &cw, &ch);
	c->row = row;
	c->col = col;
	c->dx = x > cx ? (x - cx) * 1440 / dpi : 0;
	c->dy = y > cy ? (y - cy) * 1440 / dpi : 0;
}

static void press(const struct ui_mouse *m)
{
	int row, col, zone = grid_at(m->x, m->y, &row, &col), shift = m->keys & UI_SHIFT, x, y, w, h;
	struct sheet *s = SH;
	struct area a;

	tab_from = -1;
	doing = M_NONE;
	first_at = 0;
	if (is_saying())
		unsay();
	if (edit_mouse(m)) {
		doing = M_NONE;
		return;
	}
	if (editing && m->button == 1 && (zone == Z_CELL || zone == Z_COLS) &&
	    edit_point(UI_PRESS, zone == Z_COLS ? -1 : row, col)) {
		doing = M_POINT;
		return;
	}
	if (editing && !edit_done())
		return;
	if (s != SH) {				/* the formula was for another sheet */
		return;
	}
	if (m->button == 2) {			/* the menu; what is selected stays */
		menu_for(zone, row, col);
		if (zone == Z_ROWEDGE)
			zone = Z_ROWS;
		if (zone == Z_COLEDGE)
			zone = Z_COLS;
		selection(&a);
		if (zone == Z_CHART || zone == Z_CHARTEDGE) {
			chart_sel = chart_here;
			moved(0);
		} else if (zone == Z_COLS && (a.r1 != MAXROW - 1 || col < a.c0 || col > a.c1)) {
			select_area(&(struct area){ s->top, col, s->top, col });
			s->row = 0;
			s->arow = MAXROW - 1;
			moved(0);
		} else if (zone == Z_ROWS && (a.c1 != MAXCOL - 1 || row < a.r0 || row > a.r1)) {
			s->row = s->arow = row;
			s->col0 = 0;
			s->acol = MAXCOL - 1;
			chart_sel = NULL;
			moved(0);
		} else if (zone >= Z_CELL && !in_area(&a, row, col) && zone != Z_CORNER &&
			   zone != Z_COLS && zone != Z_ROWS) {
			go(row, col);
		}
		return;
	}
	if (m->button != 1)
		return;
	switch (zone) {
	case Z_CHART:
	case Z_CHARTEDGE:
		if (m->clicks == 2) {
			chart_sel = chart_here;
			dlg_chart(chart_here);
			return;
		}
		doing = zone == Z_CHARTEDGE && chart_sel == chart_here ? M_CHARTSIZE : M_CHART;
		if (chart_sel != chart_here) {
			chart_sel = chart_here;
			moved(0);
		}
		grid_place(chart_here->row, chart_here->col, &x, &y, &w, &h);
		frame.x = x + grid_px(chart_here->dx);
		frame.y = y + grid_px(chart_here->dy);
		frame.w = grid_px(chart_here->w);
		frame.h = grid_px(chart_here->h);
		frame.x0 = m->x;
		frame.y0 = m->y;
		frame.on = 0;
		return;
	case Z_CORNER:
		c_all(NULL);
		return;
	case Z_COLEDGE:
	case Z_ROWEDGE:
		if (m->clicks == 2) {
			selection(&a);
			if (zone == Z_COLEDGE && a.r1 == MAXROW - 1 && col >= a.c0 && col <= a.c1)
				do_size(1, a.c0, a.c1, -1);
			else
				do_size(zone == Z_COLEDGE, zone == Z_COLEDGE ? col : row,
					zone == Z_COLEDGE ? col : row, -1);
			return;
		}
		grid_place(row, col, &x, &y, &w, &h);
		doing = zone == Z_COLEDGE ? M_COLSIZE : M_ROWSIZE;
		first_at = doing == M_COLSIZE ? col : row;
		grip_from = doing == M_COLSIZE ? m->x - grid_px(col_width(s, col)) :
			m->y - grid_px(row_high(s, row));
		grip_at = doing == M_COLSIZE ? m->x : m->y;
		flip_line();
		return;
	case Z_COLS:
		if (!shift)
			s->col0 = col;
		s->row = 0;
		s->arow = MAXROW - 1;
		s->acol = col;
		doing = M_COLS;
		break;
	case Z_ROWS:
		if (!shift)
			s->row = row;
		s->col0 = 0;
		s->acol = MAXCOL - 1;
		s->arow = row;
		doing = M_ROWS;
		break;
	case Z_FILL:
		selection(&fill_from);
		fill_now = fill_from;
		doing = M_FILL;
		return;
	case Z_FILTER:
		go(row, col);
		dlg_filter(col);
		return;
	case Z_CELL:
		if (m->clicks == 2) {
			edit_start(NULL, 1);
			return;
		}
		if (!shift) {
			go(row, col);
			doing = M_CELLS;
			return;
		}
		s->arow = row;
		s->acol = col;
		doing = M_CELLS;
		break;
	default:
		return;
	}
	chart_sel = NULL;
	moved(0);
}

static void release(const struct ui_mouse *m)
{
	int was = doing, dpi = 96 * grid_zoom() / 100, d;
	struct chart *c;

	if (doing == M_COLSIZE || doing == M_ROWSIZE)
		flip_line();
	if (frame.on)
		flip_frame();
	doing = M_NONE;
	switch (was) {
	case M_COLSIZE:
	case M_ROWSIZE: {
		struct area a;
		int from = first_at, to = first_at;

		d = grip_at - grip_from;
		if (d < 0)
			d = 0;
		if (d == grid_px(was == M_COLSIZE ? col_width(SH, from) : row_high(SH, from)))
			return;
		selection(&a);			/* all that are selected */
		if (was == M_COLSIZE && a.r1 == MAXROW - 1 && from >= a.c0 && from <= a.c1) {
			from = a.c0;
			to = a.c1;
		}
		if (was == M_ROWSIZE && a.c1 == MAXCOL - 1 && from >= a.r0 && from <= a.r1) {
			from = a.r0;
			to = a.r1;
		}
		do_size(was == M_COLSIZE, from, to, d * 1440 / dpi);
		return;
	}
	case M_FILL:
		nframes = 0;
		if (memcmp(&fill_now, &fill_from, sizeof(fill_now))) {
			fill_to(&fill_from, &fill_now);
			select_area(&fill_now);
		} else {
			grid_update();
		}
		return;
	case M_CHART:
	case M_CHARTSIZE:
		c = see_chart();
		if (!c || (abs(m->x - frame.x0) < 3 && abs(m->y - frame.y0) < 3))
			return;
		d = c->id;
		step_begin(was == M_CHART ? "Move Chart" : "Chart Size");
		keep_charts(SH);
		for (c = SH->charts; c && c->id != d; c = c->next)
			;
		if (was == M_CHART) {
			chart_corner(c, frame.x, frame.y);
		} else {
			c->w = frame.w * 1440 / dpi;
			c->h = frame.h * 1440 / dpi;
		}
		chart_sel = c;
		step_end();
		changed();
		return;
	}
}

static void grid_mouse(struct ui *w, const struct ui_mouse *m)
{
	(void)w;
	if (!nsheets)
		return;
	if (m->what == UI_WHEEL) {
		if (doing != M_NONE && doing != M_CELLS)
			return;
		if (m->keys & UI_CTRL) {
			set_zoom(-m->wheel);
			return;
		}
		if (m->keys & UI_SHIFT)
			grid_scroll(0, m->wheel);
		else
			grid_scroll(3 * m->wheel, 0);
		grid_update();
		return;
	}
	mouse_x = m->x;
	mouse_y = m->y;
	if (m->what == UI_PRESS) {
		if (doing != M_NONE)
			release(m);
		press(m);
	} else if (m->what == UI_DRAG) {
		if (doing == M_NONE) {
			edit_mouse(m);
			return;
		}
		if (doing == M_COLSIZE || doing == M_ROWSIZE) {
			int at = doing == M_COLSIZE ? m->x : m->y;

			if (at < grip_from)
				at = grip_from;
			if (at != grip_at) {
				flip_line();
				grip_at = at;
				flip_line();
			}
			return;
		}
		if (doing == M_CHART || doing == M_CHARTSIZE) {
			static int lx, ly;
			struct chart *c = see_chart();

			if (!c)
				return;
			if (!frame.on) {
				if (abs(m->x - frame.x0) < 3 && abs(m->y - frame.y0) < 3)
					return;
				lx = frame.x0;
				ly = frame.y0;
			} else {
				flip_frame();
			}
			if (doing == M_CHART) {
				frame.x += m->x - lx;
				frame.y += m->y - ly;
			} else {
				frame.w += m->x - lx;
				frame.h += m->y - ly;
				if (frame.w < 60)
					frame.w = 60;
				if (frame.h < 50)
					frame.h = 50;
			}
			lx = m->x;
			ly = m->y;
			flip_frame();
			return;
		}
		if (m->x < 20 || m->y < 17 || m->x >= ui_width_of(grid) || m->y >= ui_height_of(grid))
			ui_after(90, drag_on, grid);
		else
			drag_to(m->x, m->y);
	} else if (m->what == UI_RELEASE) {
		edit_mouse(m);
		release(m);
	}
}

/* ---------- the start ---------- */

static const struct app sheet = {
	.id = "sxsheet", .name = "Spreadsheet", .thing = "sheet",
	.kinds = "ods xlsx csv", .art = art_sheet, .tools_key = "F6", .any = any,
	.changed = &book_changed, .fresh = book_new, .read = read_sheet, .write = write_sheet,
	.before = before, .after = after, .saved = book_saved, .where = where, .loses = loses,
	.tools = show_tools, .panel = show_panel, .focus = to_grid, .turns = 1,
};

int main(int argc, char **argv)
{
	struct ui *row, *low;
	int status;

	calc_setup();
	if (app_start(&sheet, argc, argv, &status))
		return status;
	metric = ui_setting_int("metric", 0);
	smooth_text = ui_setting_int("smooth", 1);
	app_window(620, 400);
	ui_menu(win, "File", m_file);
	ui_menu(win, "Edit", m_edit);
	ui_menu(win, "View", m_view);
	ui_menu(win, "Insert", m_insert);
	ui_menu(win, "Format", m_format);
	ui_menu(win, "Data", m_data);
	ui_menu(win, "Sheet", m_sheet);
	ui_menu(win, "Help", m_help);
	ui_on_menu(win, menus);
	ui_on_key(win, win_key);
	app_buttons(150);
	bars_make(win);
	line_make(win);
	row = ui_row(win);
	ui_gaps(row, 0, 0);
	ui_grow(row, 1);
	grid_make(row);
	ui_on_mouse(grid, grid_mouse);
	ui_on_key(grid, grid_key);
	ui_context(grid, m_context);
	ui_on_menu(grid, menus);
	panel_make(row);
	low = ui_row(win);
	ui_gaps(low, 0, 0);
	ui_grow(low, 0);
	tabs_make(low);
	grid_bar(low);
	find_make(win);
	if (ui_setting_int("line", 1))
		show_line(1);
	ui_focus(grid);
	return app_run(argc, argv);
}
