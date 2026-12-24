/*
 * kit.c - a window with one of everything that sxui has, for tests/sxui/run.sh
 * and to look at a change. With KIT_STILL set nothing moves by itself and it
 * doesn't end, so two pictures of it can be compared.
 */
#include <stdio.h>
#include <stdlib.h>
#include <sxui.h>

static struct ui *status, *progress, *colours;
static int still;

static void say(const char *s)
{
	ui_set_text(status, s);
	printf("%s\n", s);
	fflush(stdout);
}

static void changed(struct ui *w)
{
	char b[200];

	snprintf(b, sizeof(b), "value %d text %.80s", ui_value(w), ui_text(w));
	say(b);
}

static void nothing(struct ui *w) { (void)w; say("chosen"); }
static void quit(struct ui *w) { (void)w; if (!still) ui_quit(0); }

static void open_file(struct ui *w)
{
	char p[500] = "";

	say(ui_open_file(w, p, sizeof(p), NULL) ? p : "cancelled");
}

static void save_file(struct ui *w)
{
	char p[500] = "note.txt";

	say(ui_save_file(w, p, sizeof(p), "txt md") ? p : "cancelled");
}

static void open_folder(struct ui *w)
{
	char p[500] = "";

	say(ui_open_folder(w, p, sizeof(p)) ? p : "cancelled");
}

static void about(struct ui *w)
{
	ui_message(w, "About Kit", "A window with one of everything, to see that "
		   "it all works and that long text is wrapped at the end of a line.");
}

static void ask(struct ui *w)
{
	char b[50];

	snprintf(b, sizeof(b), "answer %d", ui_ask(w, "Kit",
		 "Save the changes to note.txt?", "Save|Don't Save|Cancel"));
	say(b);
}

static void prompt(struct ui *w)
{
	char b[60] = "old name";

	say(ui_prompt(w, "Rename", "New name:", b, sizeof(b)) ? b : "cancelled");
}

static struct ui_item file_menu[] = {
	{ "New", "Ctrl+N", nothing },
	{ "Open...", "Ctrl+O", open_file },
	{ "Save As...", "Ctrl+S", save_file },
	{ "Folder...", 0, open_folder },
	UI_LINE,
	{ "Exit", "Ctrl+Q", quit },
	UI_END
};
static struct ui_item edit_menu[] = {
	{ "Undo", "Ctrl+Z", ui_undo },
	{ "Redo", "Ctrl+Y", ui_redo },
	UI_LINE,
	{ "Cut", "Ctrl+X", ui_cut },
	{ "Copy", "Ctrl+C", ui_copy },
	{ "Paste", "Ctrl+V", ui_paste },
	{ "Select All", "Ctrl+A", ui_select_all },
	UI_END
};
static struct ui_item help_menu[] = {
	{ "Tick", 0, nothing, UI_TICK },
	{ "Off", "F5", nothing, UI_OFF },
	{ "Ask", "F6", ask },
	{ "Prompt", "F7", prompt },
	UI_LINE,
	{ "About Kit", "F1", about },
	UI_END
};
/* a 16 x 16 picture before a menu's words */
#define ART16	"................" "................" "..RRRRRRRRRRRR.." \
		"..RRRRRRRRRRRR.." "..RRKKKKKKKKRR.." "..RRKYYYYYYKRR.." \
		"..RRKYYYYYYKRR.." "..RRKYYYYYYKRR.." "..RRKYYYYYYKRR.." \
		"..RRKYYYYYYKRR.." "..RRKYYYYYYKRR.." "..RRKKKKKKKKRR.." \
		"..RRRRRRRRRRRR.." "..RRRRRRRRRRRR.." "................" "................"

static struct ui *bar;
static void bar_off(struct ui *w) { ui_show(bar, ui_value(w)); }
static void full(struct ui *w) { ui_full(ui_window_of(w), ui_value(w)); }

static struct ui_item right_click[] = {
	{ "Remove", 0, nothing, 0, ART16 },
	{ "Add", 0, nothing },
	UI_END
};

static void more(struct ui *w) { ui_drop(w, right_click); }

static void draw(struct ui *c, int x, int y, int w, int h)
{
	int i;

	ui_fill(c, UI_WHITE, x, y, w, h);
	for (i = 0; i < 600; i += 40) {
		ui_line(c, UI_GREY, i, 0, i, 500);
		ui_line(c, UI_GREY, 0, i, 600, i);
	}
	ui_disc(c, UI_RED, 100, 100, 60, 40);
	ui_ring(c, UI_BLUE, 200, 160, 60, 60);
	ui_print(c, UI_NAVY, 30, 200, "Draw here \xc3\xa9");
}

static void mouse(struct ui *c, const struct ui_mouse *m)
{
	char b[100];

	(void)c;
	snprintf(b, sizeof(b), "mouse %d at %d,%d button %d clicks %d keys %d wheel %d",
		 m->what, m->x, m->y, m->button, m->clicks, m->keys, m->wheel);
	say(b);
}

static const char *cell(struct ui *l, int row, int column)
{
	static char s[40];

	(void)l;
	snprintf(s, sizeof(s), column ? "%d" : "Row number %d", column ? row * 7 : row);
	return s;
}

static void heading(struct ui *l, int column)
{
	(void)l;
	say(column ? "a heading" : "the first heading");
}

static void step(struct ui *w) { (void)w; ui_set_value(progress, (ui_value(progress) + 7) % 101); }
static void on_off(struct ui *w) { ui_enable(colours, ui_value(w)); }

static int closing(struct ui *w)
{
	return ui_ask(w, "Kit", "Really close?", "Yes|No") == 1 && !still;
}

static void basics(struct ui *p)
{
	struct ui *r = ui_row(p), *g;

	colours = ui_group(r, "Colour");
	ui_radio(colours, "Red|Green|Blue", 1, changed);
	g = ui_group(r, "Options");
	ui_check(g, "Bold", 1, changed);
	ui_check(g, "Colour can be chosen", 1, on_off);
	ui_radio(ui_row(g), "A|B|C", 0, changed);

	g = ui_grid(p, 2);
	ui_label(g, "Name:");
	ui_tip(ui_field(g, "Amy", 40, changed), "Your name");
	ui_label(g, "Password:");
	ui_password(g, 20, changed);
	ui_label(g, "Copies:");
	ui_number(g, 5, 1, 99, changed);
	ui_label(g, "Month:");
	ui_choice(g, "January|February|March|April|May|June|July|August|"
		  "September|October|November|December", 3, changed);

	progress = ui_progress(p);
	if (!still)
		ui_every(500, step, NULL);
	r = ui_row(p);
	ui_space(r);
	ui_button(r, "OK", changed);
	ui_button(r, "Cancel", quit);
}

int main(void)
{
	struct ui *win, *t, *p, *w, *r;
	char b[100];
	int i;

	still = getenv("KIT_STILL") != NULL;
	ui_app("kit", NULL);
	win = ui_window("Kit");
	ui_on_close(win, closing);
	ui_menu(win, "File", file_menu);
	ui_menu(win, "Edit", edit_menu);
	ui_menu(win, "Help", help_menu);
	t = ui_corner(win);
	ui_tip(ui_toggle(t, "Bar", 1, bar_off), "Shows and hides the tool bar");
	ui_toggle(t, "Full", 0, full);
	bar = t = ui_toolbar(win);
	ui_tip(ui_button(t, "New", nothing), "Start again");
	ui_button(t, "Open", open_file);
	ui_choice(t, "50%|100%|200%", 1, changed);
	ui_button(t, "More", more);
	status = ui_status(win, "Ready");

	t = ui_tabs(win);
	basics(ui_tab(t, "Basics"));
	p = ui_tab(t, "List");
	w = ui_list(p, "Name:160|Size:60>|Date", 8, changed);
	ui_on_open(w, changed);
	ui_on_heading(w, heading);
	ui_context(w, right_click);
	for (i = 0; i < 40; i++) {
		snprintf(b, sizeof(b), "File %d.txt\t%d\t2026-12-%02d", i, i * i, i % 28 + 1);
		ui_add(w, b);
	}
	p = ui_tab(t, "Long list");
	ui_rows(ui_list(p, "Row:200|Times seven>", 8, changed), 5000, cell);
	p = ui_tab(t, "Text");
	ui_textbox(p, "The quick brown fox jumps over the lazy dog. The quick brown "
		   "fox jumps over the lazy dog.\n\n\tTabbed\tline\nCaf\xe9 and "
		   "\xc3\xa9.\n", changed);
	p = ui_tab(t, "Bars");
	r = ui_row(p);
	ui_list(r, "One|Two|Three", 5, changed);
	ui_range(ui_scrollbar(r, 1, changed), 5000, 20, 1);
	ui_range(ui_scrollbar(p, 0, changed), 50, 10, 1);
	p = ui_tab(t, "Canvas");
	w = ui_canvas(p, 300, 150, draw);
	ui_extent(w, 600, 500);
	ui_on_mouse(w, mouse);
	ui_context(w, right_click);
	return ui_run();
}
