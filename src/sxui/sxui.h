/*
 * sxui.h - windows for programs on the SX-Linux desktop: buttons, text
 * boxes, lists, menus, dialogs, an icon by the clock, a Start menu entry.
 *
 *	#include <sxui.h>
 *
 *	static struct ui *name, *greeting;
 *
 *	static void greet(struct ui *button)
 *	{
 *		ui_textf(greeting, "Hello, %s!", ui_text(name));
 *	}
 *
 *	int main(void)
 *	{
 *		struct ui *win = ui_window("Hello");
 *
 *		name = ui_field(win, "", 40, NULL);
 *		ui_button(win, "Say hello", greet);
 *		greeting = ui_label(win, "What is your name?");
 *		return ui_run();
 *	}
 *
 * A program makes a window, puts things in it from top to bottom, and
 * calls ui_run(), which calls the program's functions when something
 * happens. Nothing has a position: the library places everything, gives
 * the window the size that needs, and does it again when the user resizes
 * it. Rows (ui_row), columns and grids go into one another.
 *
 * Everything in a window, and the window itself, is a struct ui *. Text is
 * UTF-8 or Latin-1; the screen's fonts have the letters of Latin-1.
 *
 * docs/Programming.md is the guide, with examples; src/sxui/examples has
 * whole programs. Link with -lsxui -lnano-X.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXUI_H
#define SXUI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ui;				/* a window, or a thing in one */
typedef void (*ui_fn)(struct ui *w);	/* something happened to w */

/* ---- the program ---- */

/* The program's short name (letters and digits; its settings are kept in
 * ~/.ID.conf) and its icon for the taskbar: 16 x 16 letters, see ui_art().
 * Both may be NULL. Call it first, if at all. */
void		ui_app(const char *id, const char *icon);

/* Until the last window is closed or ui_quit() is called; returns the exit
 * status. A program with a tray icon goes on without windows. */
int		ui_run(void);
void		ui_quit(int status);
/* for an Exit item in a menu: closes the window as its close button does.
 * In a tray icon's menu it ends the program. */
void		ui_exit(struct ui *w);

/* In a long piece of work, call this often: it keeps the windows painted
 * and the buttons working. 0: the user closed the window, stop. */
int		ui_tick(void);

/* Draws what was changed, now, and doesn't look at the mouse and the keyboard:
 * for "Opening..." before work that can't be interrupted. */
void		ui_draw_now(void);

/* call fn(w) every so often, or once; w may be NULL. ui_stop() ends both */
void		ui_every(long ms, ui_fn fn, struct ui *w);
void		ui_after(long ms, ui_fn fn, struct ui *w);
void		ui_stop(ui_fn fn, struct ui *w);

/* call fn(fd) when there is something to read from a file: a socket, a pipe */
void		ui_watch(int fd, void (*fn)(int fd));
void		ui_unwatch(int fd);

/* ---- windows ---- */

struct ui	*ui_window(const char *title);
void		ui_size(struct ui *win, int width, int height);
void		ui_fixed(struct ui *win);	/* it can't be resized */
/* the whole screen for it, without its title and the taskbar, and back.
 * Leave the user a way out of it, such as Esc */
void		ui_full(struct ui *win, int on);
void		ui_close(struct ui *win);	/* gone, with all in it */
/* before the user closes it: return 0 to keep it open */
void		ui_on_close(struct ui *win, int (*fn)(struct ui *win));

/* ---- places for other things ---- */

struct ui	*ui_row(struct ui *in);		/* side by side */
struct ui	*ui_col(struct ui *in);		/* one under the other */
struct ui	*ui_grid(struct ui *in, int columns);
struct ui	*ui_group(struct ui *in, const char *title);	/* a frame */
struct ui	*ui_tabs(struct ui *in);
struct ui	*ui_tab(struct ui *tabs, const char *title);
struct ui	*ui_toolbar(struct ui *win);	/* under the menu bar */
struct ui	*ui_status(struct ui *win, const char *text); /* the bottom line */
void		ui_space(struct ui *in);	/* takes the room that is left */
void		ui_rule(struct ui *in);		/* a line across */
void		ui_gaps(struct ui *in, int edge, int between);

/* Lists, text boxes and canvases grow with the window, fields in width. This
 * says it for w: its share of the room that is left, 0 for none. */
void		ui_grow(struct ui *w, int share);
void		ui_width(struct ui *w, int pixels);
void		ui_height(struct ui *w, int pixels);

/* ---- things ---- */

struct ui	*ui_label(struct ui *in, const char *text);
struct ui	*ui_picture(struct ui *in, int size, const char *art);
struct ui	*ui_button(struct ui *in, const char *text, ui_fn pressed);
/* a button that stays pressed until the next click */
struct ui	*ui_toggle(struct ui *in, const char *text, int on, ui_fn changed);
struct ui	*ui_check(struct ui *in, const char *text, int on, ui_fn changed);
/* one of several: "Red|Green|Blue". The value is 0, 1, 2 ... */
struct ui	*ui_radio(struct ui *in, const char *choices, int now, ui_fn changed);
struct ui	*ui_choice(struct ui *in, const char *choices, int now, ui_fn changed);
/* a line of text, up to max characters */
struct ui	*ui_field(struct ui *in, const char *text, int max, ui_fn changed);
struct ui	*ui_password(struct ui *in, int max, ui_fn changed);
struct ui	*ui_number(struct ui *in, int now, int least, int most, ui_fn changed);
struct ui	*ui_progress(struct ui *in);	/* the value is 0 to 100 */
/* a scroll bar on its own, up and down or sideways, for a canvas that the
 * program scrolls itself; one with ui_extent() has its own. The value is
 * what comes first in sight, of all, with page of them in sight. An arrow
 * moves step. */
struct ui	*ui_scrollbar(struct ui *in, int upright, ui_fn moved);
void		ui_range(struct ui *scrollbar, int all, int page, int step);

/* many lines of text, which come back as UTF-8 */
struct ui	*ui_textbox(struct ui *in, const char *text, ui_fn changed);
void		ui_append(struct ui *textbox, const char *text);
void		ui_readonly(struct ui *w, int on);

/*
 * A list of rows, "rows" of them in sight. columns is NULL, or the
 * headings and widths: "Name:160|Size:60>|Date" (> puts it to the right; the
 * last one takes what is left). The cells of a row are separated by \t.
 * The value is the row that is selected, from 0, or -1.
 */
struct ui	*ui_list(struct ui *in, const char *columns, int rows, ui_fn selected);
int		ui_add(struct ui *w, const char *row);	/* a ui_choice() too */
void		ui_insert(struct ui *list, int at, const char *row);
void		ui_replace(struct ui *list, int at, const char *row);
void		ui_remove(struct ui *list, int at);
void		ui_clear(struct ui *w);
int		ui_count(struct ui *w);
const char	*ui_row_text(struct ui *w, int at);
/* a picture before each row, 16 x 16 letters (see ui_art()), or NULL */
void		ui_row_art(struct ui *list,
			const char *(*art)(struct ui *list, int row));
/* a double click or Enter on a row; a click on a heading */
void		ui_on_open(struct ui *list, ui_fn fn);
void		ui_on_heading(struct ui *list, void (*fn)(struct ui *list, int column));
/* for a long list: the program keeps the rows and is asked for the cells
 * that are in sight. Call it again when the number of rows changes. */
void		ui_rows(struct ui *list, int rows,
			const char *(*cell)(struct ui *list, int row, int column));

/* ---- what they hold ---- */

/* the text of a field, text box, label, button or window title */
const char	*ui_text(struct ui *w);
void		ui_set_text(struct ui *w, const char *text);
void		ui_textf(struct ui *w, const char *format, ...)
			__attribute__((format(printf, 2, 3)));
/* on or off, which choice, the number, the selected row, which tab */
int		ui_value(struct ui *w);
void		ui_set_value(struct ui *w, int value);

void		ui_enable(struct ui *w, int on);	/* or greyed out */
void		ui_show(struct ui *w, int on);	/* a window comes to the front */
void		ui_focus(struct ui *w);			/* the keys go there */
struct ui	*ui_focused(struct ui *win);		/* the thing they go to, or NULL */
void		ui_default(struct ui *button);		/* Enter presses it */
void		ui_tip(struct ui *w, const char *text);	/* under the pointer */
void		ui_set_art(struct ui *w, const char *art);
void		ui_wrap(struct ui *label, int width);
void		ui_set_data(struct ui *w, void *data);	/* yours */
void		*ui_data(struct ui *w);
struct ui	*ui_window_of(struct ui *w);

enum { UI_NORMAL, UI_FIXED, UI_BOLD, UI_LARGE };
void		ui_font(struct ui *w, int font);	/* text boxes, labels, canvases */

/* ---- menus ---- */

struct ui_item {
	const char *label;	/* "-": a line between two groups */
	const char *key;	/* "Ctrl+S", "F5", "Del": shown, and it works */
	ui_fn fn;		/* gets the window (ui_context: the thing) */
	int flags;		/* change them whenever you like */
	const char *art;	/* 16 x 16 letters before the label, or NULL */
};
#define UI_OFF		1	/* greyed out */
#define UI_TICK		2	/* with a check mark */
#define UI_LINE		{ "-", 0, 0, 0, 0 }
#define UI_END		{ 0, 0, 0, 0, 0 }

void		ui_menu(struct ui *win, const char *title, struct ui_item *items);
/* a place for small buttons at the right end of the menu bar, which stay in
 * sight when the tool bar is hidden */
struct ui	*ui_corner(struct ui *win);
void		ui_context(struct ui *w, struct ui_item *items); /* right click */
void		ui_popup(struct ui *w, struct ui_item *items);	/* at the pointer */
void		ui_drop(struct ui *w, struct ui_item *items);	/* right under w, a button */
/* fn is called before a menu of w opens or a key is tried, to set the flags;
 * w is a window, or the thing with the ui_context() */
void		ui_on_menu(struct ui *w, ui_fn fn);

/* ready for an Edit menu: they work on the text the keys go to */
void		ui_cut(struct ui *win);
void		ui_copy(struct ui *win);
void		ui_paste(struct ui *win);
void		ui_select_all(struct ui *win);
void		ui_undo(struct ui *win);	/* text boxes only */
void		ui_redo(struct ui *win);

/* ---- dialogs ---- */

/* These wait for the user. win may be NULL. */
void		ui_message(struct ui *win, const char *title, const char *text);
/* buttons: "Save|Don't Save|Cancel"; 1, 2, 3, or 0 for Esc */
int		ui_ask(struct ui *win, const char *title, const char *text,
			const char *buttons);
int		ui_prompt(struct ui *win, const char *title, const char *label,
			char *buf, int size);		/* 1: OK */
/* kinds: "txt md" or NULL for any; path is where it starts, and the answer */
int		ui_open_file(struct ui *win, char *path, int size, const char *kinds);
int		ui_save_file(struct ui *win, char *path, int size, const char *kinds);
int		ui_open_folder(struct ui *win, char *path, int size);

/* your own: make it, fill it, wait for the answer, read it, close it */
struct ui	*ui_dialog(struct ui *win, const char *title);
void		ui_ok_cancel(struct ui *dialog);	/* the answers 1 and 0 */
int		ui_answer(struct ui *dialog);
void		ui_done(struct ui *w, int answer);	/* ends ui_answer() */

/* ---- drawing ---- */

/* the 16 colours, then the ones of the user's colour scheme */
enum {
	UI_BLACK, UI_NAVY, UI_GREEN, UI_TEAL, UI_MAROON, UI_PURPLE, UI_OLIVE,
	UI_FACE, UI_GREY, UI_BLUE, UI_LIME, UI_CYAN, UI_RED, UI_MAGENTA,
	UI_YELLOW, UI_WHITE, UI_SELECT, UI_SELECT_TEXT, UI_TITLE, UI_TITLE_TEXT
};

/*
 * A place to draw. draw() is called when the part x, y, w, h of it has to be
 * drawn; draw all of that part. ui_redraw() asks for it. Coordinates start at
 * the canvas's top left corner; with ui_extent(), at that of the whole
 * picture, however it is scrolled.
 */
struct ui	*ui_canvas(struct ui *in, int width, int height,
			void (*draw)(struct ui *c, int x, int y, int w, int h));
void		ui_redraw(struct ui *w);
void		ui_redraw_area(struct ui *c, int x, int y, int w, int h);
/* moves what is on the screen: w x h pixels at x, y go to tox, toy. Ask
 * ui_undrawn() first which part isn't there yet: the one that the canvas's
 * function will soon be called for (0: everything is there). */
void		ui_copy_area(struct ui *c, int x, int y, int w, int h,
			     int tox, int toy);
int		ui_undrawn(struct ui *c, int *x, int *y, int *w, int *h);
int		ui_width_of(struct ui *w);
int		ui_height_of(struct ui *w);
/* the picture is this big: scroll bars and the wheel move it */
void		ui_extent(struct ui *c, int width, int height);
void		ui_scroll_to(struct ui *c, int x, int y);
/* its place has another size now; before it is drawn */
void		ui_on_resize(struct ui *c, ui_fn fn);
int		ui_scroll_x(struct ui *c);
int		ui_scroll_y(struct ui *c);

struct ui_mouse {
	int what;		/* one of these */
	int x, y;
	int button;		/* 1 left, 2 right, 3 middle */
	int clicks;		/* UI_PRESS: 2 for a double click */
	int keys;		/* UI_SHIFT | UI_CTRL | UI_ALT */
	int wheel;		/* UI_WHEEL: -1 up, 1 down; when there is
				 * nothing to scroll, or with Ctrl, to zoom */
};
enum { UI_PRESS, UI_DRAG, UI_RELEASE, UI_MOVE, UI_WHEEL };
enum { UI_SHIFT = 1, UI_CTRL = 2, UI_ALT = 4 };
void		ui_on_mouse(struct ui *c, void (*fn)(struct ui *c,
			const struct ui_mouse *m));
/* also UI_MOVE, with no button held (it costs time: every step is an event) */
void		ui_on_move(struct ui *c, int on);
/* a key for w, or for a window: one that nothing in it used. 1: used. */
void		ui_on_key(struct ui *w, int (*fn)(struct ui *w, int key, int keys));
/* a letter (Ctrl+S is 19, but Ctrl+H, Ctrl+I and Ctrl+M are 'h', 'i' and 'm'
 * with UI_CTRL), or one of these */
enum {
	UI_KEY_BACKSPACE = 8, UI_KEY_TAB = 9, UI_KEY_ENTER = 13, UI_KEY_ESC = 27,
	UI_KEY_LEFT = 0xF800, UI_KEY_RIGHT, UI_KEY_UP, UI_KEY_DOWN,
	UI_KEY_INSERT, UI_KEY_DELETE, UI_KEY_HOME, UI_KEY_END,
	UI_KEY_PAGEUP, UI_KEY_PAGEDOWN, UI_KEY_F1 = 0xF81B
};

void		ui_fill(struct ui *c, int colour, int x, int y, int w, int h);
void		ui_frame(struct ui *c, int colour, int x, int y, int w, int h);
void		ui_line(struct ui *c, int colour, int x0, int y0, int x1, int y1);
void		ui_disc(struct ui *c, int colour, int cx, int cy, int rx, int ry);
void		ui_ring(struct ui *c, int colour, int cx, int cy, int rx, int ry);
void		ui_print(struct ui *c, int colour, int x, int y, const char *text);
void		ui_raised(struct ui *c, int x, int y, int w, int h);
void		ui_sunken(struct ui *c, int x, int y, int w, int h);
int		ui_text_width(struct ui *c, const char *text);
int		ui_text_height(struct ui *c);
/* size x size letters, one a pixel: . nothing, k black, b navy, g green,
 * t teal, r maroon, m purple, o olive, l light grey, d dark grey, B blue,
 * G lime, C cyan, R red, M magenta, y yellow, w white */
void		ui_art(struct ui *c, int x, int y, int size, const char *art);
/* w * h bytes, the numbers of the first 16 colours */
void		ui_pixels(struct ui *c, int x, int y, int w, int h,
			const unsigned char *pixels);
/* for the calls of nano-X.h, whose coordinates don't scroll */
unsigned	ui_window_id(struct ui *c);
unsigned	ui_gc(void);

/* ---- the desktop ---- */

/* An icon beside the clock, 16 x 16 letters. NULL: there is no desktop. A
 * right click opens its ui_context() menu; ui_close() takes it away. */
struct ui	*ui_tray(const char *art, const char *tip, ui_fn clicked);
/* or draw it yourself, as a canvas of 16 x 16 */
void		ui_on_draw(struct ui *tray, void (*draw)(struct ui *c, int x,
			int y, int w, int h));

/*
 * The Start menu of the user who runs the program. (A program from the
 * Store has its entry from the package, for everybody.) Returns -1 when it
 * can't be written.
 */
struct ui_entry {
	const char *id;		/* up to 30 letters and digits */
	const char *name;	/* as it is shown */
	const char *run;	/* the command */
	const char *category;	/* "accessories", "development", "games",
				 * "graphics", "internet", "office", "sound",
				 * "system" or NULL */
	const char *icon;	/* 32 x 32 letters, or NULL */
	int terminal;		/* 1: a text program */
};
int		ui_start_menu(const struct ui_entry *e);
int		ui_start_menu_remove(const char *id);

/* the program's settings: ~/.ID.conf, one "key=value" a line */
const char	*ui_setting(const char *key, const char *otherwise);
int		ui_setting_int(const char *key, int otherwise);
int		ui_set_setting(const char *key, const char *value);	/* NULL: none */
int		ui_set_setting_int(const char *key, int value);

/* one of the desktop's: "ding", "question", "error", "start", "stop" */
void		ui_sound(const char *name);
/* start a program, a command line for the shell */
int		ui_start(const char *command);

/* the clipboard's text (free it), or NULL */
char		*ui_clipboard(void);
int		ui_set_clipboard(const char *text);

#ifdef __cplusplus
}
#endif

#endif
