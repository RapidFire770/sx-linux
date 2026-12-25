/*
 * app.h - what the windows of the Office programs have in common (app.c): the
 * file that is open and all that is done with it, the last ones that were
 * open, the PDF for printing, and the three buttons that bring the tool bar,
 * the side panel and the full screen.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef APP_H
#define APP_H

#include "../sxui/sxui.h"
#include "office.h"

struct app {
	const char *id, *name;		/* "sxwrite", "Word Processor" */
	const char *thing;		/* "document" */
	const char *kinds;		/* "odt docx txt": the first is the usual one */
	const char *art;		/* its icon, 16 x 16 */
	const char *tools_key;		/* "F2", or NULL: that one */
	int (*any)(void);		/* there is one: reading may fail half way */
	int *changed;			/* it has to be saved */
	void (*fresh)(void);		/* make an empty one */
	const char *(*read)(const char *path);	/* NULL, or what is wrong */
	int (*write)(const char *path);	/* also a .pdf; 0: errno */
	void (*before)(void);		/* another one is about to be read */
	void (*after)(void);		/* and is there: show it */
	void (*saved)(void);
	void (*where)(void);		/* say where the user is, with tell() */
	const char *(*loses)(const char *ending);	/* what that kind of
					 * file can't keep, a question; or NULL */
	void (*full)(void);		/* NULL; the window has another size */
	int (*tools)(int on);		/* show it (1), hide it (0); -1: is it? */
	int (*panel)(int on);
	void (*focus)(void);		/* the keys go back to the document */
	int turns;			/* read() follows lie: see below */
};
extern const struct app *app;
extern struct ui *win;
extern char file[1024];			/* "": it has no name yet */
extern int full;
/* How the pages of what is read shall lie, whatever the file says: 0 upright,
 * 1 sideways; -1: as they are. The Print window asks for it (-cu, -cl). */
extern int lie;

/* the line of text beside the buttons */
void tell(const char *s);		/* only drawn when it is another one */
void say(const char *s);		/* until the next key: see unsay() */
void unsay(void);
int is_saying(void);
void hold_on(const char *s);		/* before something that takes a while */

void app_title(void);			/* after a change */
const char *ending(const char *path);	/* "odt" */
void open_file(const char *path);
int may_go(void);			/* 0: the user wants to go on with it */

/* for the menus */
void c_new(struct ui *w), c_open(struct ui *w), c_save(struct ui *w), c_save_as(struct ui *w);
void c_pdf(struct ui *w), c_print(struct ui *w);
void press_tools(struct ui *w), press_panel(struct ui *w), press_full(struct ui *w);
void show_buttons(void);		/* tools() or panel() changed otherwise */
/* The File menu's end: the files that were open last, and Exit. m has room
 * for 6 items and UI_END. */
void recent_items(struct ui_item *m);
void flag(struct ui_item *it, int on, int f);
#define DO(name, what)	static void name(struct ui *w) { (void)w; what; }

/* First of all in main(): 1 means that it was asked for something without a
 * window (-c, -p), and *status is how it went. */
int app_start(const struct app *a, int argc, char **argv, int *status);
void app_window(int w, int h);		/* makes win */
void app_buttons(int wide);		/* in the menu bar, after its menus */
int app_run(int argc, char **argv);	/* the file it was started with, and on */
/* ---- parts.c ---- */

/* Rows of whole words with letters, on the screen: bits, and more after them
 * for smooth ones, or NULL. fg and bg are of the 16; solid: the ground too, or
 * bg only says what is there already. The words are changed. */
void letters_show(unsigned long window, int x, int y, int w, int h, unsigned short *bits,
		  unsigned short *more, int fg, int bg, int solid);

extern int metric;			/* centimetres, not inches */
int length(const char *s);		/* twips; -9999: that is no length */
const char *length_of(int twips);
struct ui *asked(struct ui *grid, const char *s, int twips);	/* a field for one */
int answer(struct ui *f, int was, int least, int most);	/* and what is in it */
/* one of the 16 colours, or none */
struct ui *colour_choice(struct ui *in, const char *none, int rgb);
int colour_answer(struct ui *c, int was);
struct ui *colour_box(struct ui *in, const char *none, ui_fn taken);
void pick_colour(struct ui *under, const char *none, void (*take)(int rgb));	/* a menu */
/* a choice shows this text; it is added if there is none */
void choose(struct ui *w, const char *s, int by_number);

/* the test with random clicks must not write over files */
#ifdef MONKEY
const char *tame(const char *path);
#else
#define tame(path)	(path)
#endif

#endif
