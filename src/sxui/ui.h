/*
 * ui.h - inside libsxui: how the parts of the library fit together. A
 * program sees only sxui.h.
 *
 * A window is a tree of struct ui. Each kind of thing has a struct ops with
 * the functions that make it what it is: how big it wants to be, how it is
 * drawn, what a key or a click does. Only the functions that make a thing
 * (ui_list, ui_menu, ...) name its ops, and each lives in its own file, so a
 * program is linked with the kinds it uses and no more.
 *
 *	core.c		windows, events, the keyboard's place, timers, painting
 *	layout.c	rows, columns, grids, groups, tabs: who goes where
 *	draw.c		the drawing calls
 *	basic.c		labels, buttons, check boxes, radio buttons, progress
 *	field.c		one-line text, passwords, numbers
 *	scroll.c	scroll bars
 *	slide.c		a scroll bar on its own
 *	list.c		lists
 *	textbox.c	many lines of text
 *	canvas.c	the program's own drawing, and tray icons
 *	popup.c		menus, drop-down lists, tips: windows without a frame
 *	dialog.c	messages, questions, OK and Cancel
 *	file.c		the Open, Save and folder dialogs
 *	desk.c		settings, the Start menu, sounds, the clipboard
 *
 * Painting: nothing is drawn when it changes, only marked (ui__dirty), and
 * drawn once when the program is about to wait for the next event. An
 * exposure marks a rectangle of the window (ui__expose), and what lies in it
 * is drawn. A thing's draw function paints all of its rectangle, so it
 * doesn't matter what was there; what lies between things has the window's
 * background, and ui__erase() brings that back where something was.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXUI_INSIDE_H
#define SXUI_INSIDE_H

#include <stddef.h>
#include "nano-X.h"
#include "sxui.h"

#define X	0		/* the two directions, as an index */
#define Y	1

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)

#define SCR_W	640
#define SCR_H	452		/* above the taskbar */

/* struct ops.flags */
#define F_BOX	1		/* other things go into it */
#define F_KEYS	2		/* it can have the keyboard */
#define F_WIDE	4		/* grows sideways */
#define F_TALL	8		/* grows in height */
#define F_FILL	16		/* as wide as the column it is in */
#define F_WIN	32		/* a window */
#define F_TRAY	64		/* a tray icon, a window of its own */
#define F_MOUSE	128		/* its press gets every button, and moves */
#define F_RIGHT	256		/* its press gets the right button too */

struct ops {
	const char *name;			/* "a list", for ui__wrong() */
	int flags;
	void (*measure)(struct ui *w);		/* sets want[] and least[] */
	void (*place)(struct ui *w);		/* it has a new place or size */
	void (*draw)(struct ui *w);
	int (*key)(struct ui *w, int key, int keys);	/* 1: used */
	void (*press)(struct ui *w, const struct ui_mouse *m);
	void (*drag)(struct ui *w, int x, int y);
	void (*release)(struct ui *w, int x, int y);
	void (*wheel)(struct ui *w, int d);
	void (*set_text)(struct ui *w, const char *s);
	const char *(*text)(struct ui *w);
	void (*set_value)(struct ui *w, int v);
	int (*edit)(struct ui *w, int what);	/* EDIT_CUT and so on */
	void (*focus)(struct ui *w, int on);
	void (*expose)(struct ui *w, int x, int y, int wd, int ht);
	void (*show)(struct ui *w, int on);	/* after the layout: in sight? */
	void (*free)(struct ui *w);
	/* the rows of a list or a drop-down list: at -1 is the end; s NULL
	 * takes the row away, all of them with at -1 */
	void (*row)(struct ui *w, int at, const char *s, int insert);
	int (*count)(struct ui *w);
	const char *(*row_text)(struct ui *w, int at);
};

enum { EDIT_CUT, EDIT_COPY, EDIT_PASTE, EDIT_ALL, EDIT_UNDO, EDIT_REDO };

struct ui {
	const struct ops *ops;
	struct ui *win;			/* the window it is in */
	struct ui *up, *first, *next;
	int at[2], size[2];		/* its place in the window */
	int want[2], least[2];		/* what it asks for (measure) */
	int set[2];			/* ui_width(), ui_height() */
	int share;			/* ui_grow(), or -1 */
	int edge[2][2], gap;		/* a box: room around and between */
	int cols;			/* a grid */
	char hidden, off, dirty, dead, readonly;
	char held;			/* a button that stays: under the mouse now */
	char cut;			/* no room in the window: not drawn */
	char font;
	char order;			/* in a window: ORD_... */
	char seen;			/* what ops->show was told */
	int value;
	int answer;			/* a dialog's button: what it answers */
	char *text;
	const char *art;
	char *tip;
	ui_fn fn;			/* pressed, changed, selected */
	ui_fn fn_open;
	ui_fn fn_menu;			/* before a menu of it opens */
	int (*fn_key)(struct ui *w, int key, int keys);
	void (*fn_mouse)(struct ui *c, const struct ui_mouse *m);
	void (*fn_draw)(struct ui *c, int x, int y, int w, int h);
	struct ui_item *context;
	void *data;			/* the program's */
	void *more;			/* the kind's own */
};

enum { ORD_BAR, ORD_TOOLS, ORD_BODY, ORD_STATUS };

struct box {
	int x0, y0, x1, y1;
};

/* a window's own things: win->more */
struct window {
	GR_WINDOW_ID wid;		/* 0: not shown yet */
	struct ui *next;		/* the next window */
	struct ui *body;
	struct ui *focus, *grab, *deflt;
	struct ui *owner;		/* a dialog: whose */
	struct ui *bar;			/* the menu bar */
	int wanted, mapped;
	int fixed, active, is_dialog;
	int tips;			/* something in it has a tip */
	int moves;			/* wants the mouse's moves */
	GR_EVENT_MASK mask;
	int need_layout, need_paint;
	int front;			/* bring it to the front */
	int sized;			/* by the user, or ui_size() */
	int full;			/* ui_full() */
	int least[2];			/* told to the server */
	int exposed;
	struct box ex;
	int (*fn_close)(struct ui *win);

	int answer, answered;
};
#define WIN(w)	((struct window *)(w)->more)

/* core.c */
extern GR_GC_ID ui__gc;
/* w x h pixels at x, y go to tox, toy */
void ui__copy(GR_WINDOW_ID wid, int x, int y, int w, int h, int tox, int toy);
extern struct ui *ui__modal;		/* the dialog that is waited for */
extern struct ui *ui__windows;
/* popup.c sets these while a menu, a list or a tip is open: a look at every
 * event first (1: used), and closing it */
extern int (*ui__popup_event)(GR_EVENT *ev);
extern void (*ui__popup_close)(void);
/* the pointer rests or moves over w, or left it: NULL */
extern void (*ui__tip)(struct ui *w, int rootx, int rooty);
extern int (*ui__menu_key)(struct ui *win, int key, int keys);
extern void (*ui__context)(struct ui *w, int rootx, int rooty);

void ui__open(void);
void *ui__alloc(size_t n);
char *ui__strdup(const char *s);
int ui__wrong(struct ui *w, const struct ops *ops, const char *call);
struct ui *ui__new(struct ui *in, const struct ops *ops, size_t more);
struct ui *ui__part(struct ui *win, const struct ops *ops, size_t more, int order);
struct ui *ui__new_window(const char *title, struct ui *owner);
void ui__step(int wait);
void ui__call(ui_fn fn, struct ui *w);
void ui__change(struct ui *w);		/* its value changed: tell the program */
int ui__shown(struct ui *w);
int ui__usable(struct ui *w);
int ui__in(struct ui *w, struct ui *box);
void ui__settle(struct ui *win);	/* its layout, now */
void ui__dirty(struct ui *w);
void ui__layout(struct ui *w);		/* its size may have to change */
void ui__anew(struct ui *w);
void ui__expose(struct ui *win, int x, int y, int w, int h);
void ui__erase(struct ui *win, int x, int y, int w, int h);
int ui__has_focus(struct ui *w);	/* and its window is the active one */
int ui__next_focus(struct ui *win, int back);
int ui__alone(struct ui *w);		/* nothing else takes keys there */
int ui__keys(GR_KEYMOD m);
struct ui *ui__at(struct ui *win, int x, int y);
long ui__ms(void);
int ui__is_quitting(void);
int ui__in_dialog(struct ui *win);
void ui__has_tips(struct ui *w);
extern const char *ui__app_id;
void ui__more_events(struct ui *c, GR_WINDOW_ID wid);
void ui__no_events(GR_WINDOW_ID wid);

/* layout.c */
extern const struct ops ui__col_ops, ui__row_ops;
int ui__visible(struct ui *w);		/* not hidden, nor on a tab behind */
void ui__measure(struct ui *w);
void ui__place(struct ui *w, int x, int y, int wd, int ht);
void ui__draw_tree(struct ui *w, const struct box *ex);
/* for a draw function: the thing is on the screen as it drew itself last,
 * so it only has to draw what is different */
extern int ui__still;

/* draw.c */
extern GR_COLOR ui__scheme[4];		/* selection, its text, title, its text */
#define C_SEL		ui__scheme[0]
#define C_SELTEXT	ui__scheme[1]
#define C_CAP		ui__scheme[2]
#define C_CAPTEXT	ui__scheme[3]
void ui__use_font(int font);
int ui__font_h(int font);
int ui__tw(int font, const char *s, int n);
int ui__is_utf8(const char *s, int n);
int ui__letter(const char *s, int *i, int utf8);
const unsigned char *ui__widths(int font);
void ui__fill(GR_WINDOW_ID wid, GR_COLOR c, int x, int y, int w, int h);
void ui__text(GR_WINDOW_ID wid, GR_COLOR c, int x, int y, const char *s, int n);
int ui__fit(int font, const char *s, int n, int room);
int ui__after(const char *s, int i);	/* the next letter's place, */
int ui__before(const char *s, int i);	/* and the one before: UTF-8 */
void ui__box(GR_WINDOW_ID wid, int x, int y, int w, int h, GR_COLOR tl, GR_COLOR br);
void ui__raise(GR_WINDOW_ID wid, int x, int y, int w, int h, int down);
void ui__sink(GR_WINDOW_ID wid, int x, int y, int w, int h);
void ui__dots(GR_WINDOW_ID wid, int x, int y, int w, int h);
void ui__arrow(GR_WINDOW_ID wid, GR_COLOR c, int cx, int cy, int way);
void ui__art(GR_WINDOW_ID wid, int x, int y, int size, const char *art, int off);
void ui__word(GR_WINDOW_ID wid, struct ui *w, int x, int y, const char *s, int n);

/* scroll.c: a bar at x, y, len long, along the direction dir */
struct bar {
	int dir, x, y, len;
	int all, page, pos;		/* of the content: its size, in sight, first */
	int step;
	int drag;			/* where in the thumb the mouse has it */
	int shown;			/* the thumb drawn: place << 16 | size */
	int rep;			/* repeats while it is held */
};
#define BAR_W	16
void ui__bar_draw(GR_WINDOW_ID wid, struct bar *b, int thumb_only);
int ui__bar_hit(struct bar *b, int x, int y);
int ui__bar_press(struct bar *b, int x, int y);	/* 1: pos changed */
int ui__bar_drag(struct bar *b, int x, int y);
int ui__bar_repeat(struct bar *b);
int ui__bar_set(struct bar *b, int pos);

/* popup.c */
GR_WINDOW_ID ui__popup(int x, int y, int w, int h, int catch);

/* dialog.c */
struct ui *ui__buttons(struct ui *dialog, const char *names);

#endif
