/*
 * sxwin.h: the parts of the sxwin display server (server.c, win.c, wm.c,
 * pic.c, screen.c, input.c) and how they fit together.
 *
 * sxwin owns the screen (vga16fb, 640x480, 16 colours, 4 planes) and
 * draws everything on it. Each top-level window (a child of the root:
 * an application's frame, the desktop, the taskbar, a menu) has a
 * picture: its pixels kept in memory in the VGA's own layout (4 planes,
 * 8 pixels a byte, rows lined up with screen bytes). Programs draw into
 * pictures; the screen is made from the pictures of the windows in
 * stacking order. So a window that comes to the front, a menu that
 * closes or a window that is moved needs no help from its program: the
 * server copies it from the picture, or, for a move, inside video memory
 * with the VGA latches (4 planes, 8 pixels per byte read and written).
 *
 * Child windows have no picture of their own: they draw into their
 * top-level's, clipped to where they show.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXWIN_H
#define SXWIN_H

#include <stdint.h>
#include "nano-X.h"

#define SW	640
#define SH	480
#define BPR	80		/* bytes per screen row and plane */
#define BAR_H	28		/* the desktop's taskbar: maximize stops above it */

typedef unsigned char u8;

struct rect {
	int x0, y0, x1, y1;	/* x1, y1 exclusive */
};

/*
 * A picture. Pixel (X, Y) of the screen, if the window is there, is bit
 * 7 - (X & 7) of byte (Y - y) * bpr + (X >> 3) - bx of each plane. Pictures
 * are addressed in their own coordinates: px = X - bx * 8, py = Y - y.
 */
struct pic {
	int bx;			/* screen byte column of byte 0 */
	int px0;		/* the window's left edge in the picture (0-7) */
	int y;			/* screen row of row 0 */
	int bpr, h;
	u8 *pl[4];
};

struct client;

struct evsel {			/* a program's interest in a window */
	struct client *c;
	GR_EVENT_MASK mask;
	struct evsel *next;
};

struct win {
	GR_WINDOW_ID id;
	struct win *parent;
	struct win *child;	/* top child */
	struct win *sib;	/* next sibling below */
	struct client *owner;	/* NULL: the server's (root, frames) */
	int x, y, w, h;		/* inside, relative to the parent's inside */
	int border;
	GR_COLOR bordercolor, bgcolor;
	int mapped, inputonly, shown_once;
	GR_WM_PROPS props;
	char *title;
	struct evsel *sel;
	struct pic pic;		/* top-level windows and the root only */

	/* window manager */
	struct win *frame;	/* a program's top-level window: its frame */
	struct win *client;	/* a frame: the program's window in it */
	int maximized;
	int full;		/* it covers the screen; before that it was at */
	int fx, fy, fw, fh;
	int snapped;		/* 1 left half, 2 right half of the screen */
	int rx, ry, rw, rh;	/* frame before it was maximized or snapped */
	GR_WINDOW_ID keys;	/* a frame: the window in it last typed into */
	GR_WINDOW_ID ownerid;	/* a dialog: the window it belongs to */
	int modal;		/* and which can't be used while it is open */
	int minw, minh;		/* the user can't make it smaller */
	char *icon;		/* SX_ICONSIZE art letters for the taskbar */
	struct win *hashnext;
};

struct grab {
	GR_WINDOW_ID wid;
	struct client *c;
	GR_KEY key;
	int type;
	struct grab *next;
};

struct client {
	int fd;
	int pid;
	int slot;
	u8 *in;
	size_t inlen, incap;
	u8 *out;
	size_t outlen, outcap;
	int dead;
	int busy;		/* whole requests left over from a time slice */
	int drew;		/* sent requests since the last paint */
	int idle;		/* and then said it waits for events (SX_IDLE) */
	int framed;		/* waits for SX_PAINTED (SX_FRAME) */
	uint32_t nev;		/* events sent to it, which SX_IDLE counts too */
	int exposing;		/* sent an exposure it has not drawn yet */
	uint32_t expose_at;	/* nev of that exposure */
	long expose_ms;		/* and when */
	struct client *next;
};

/* server.c */
extern struct client *clients;
extern int sysclr[MAXSYSCOLORS];	/* system colours as pixels */
extern GR_COLOR syscolor[MAXSYSCOLORS];
void send_event(struct client *c, const GR_EVENT *ev);
void kill_client(struct client *c);
long now_ms(void);

/* pic.c: drawing into pictures, clipped to a list of rectangles */
int pic_alloc(struct pic *p, int sx, int sy, int w, int h);
void pic_free(struct pic *p);
int pic_rebase(struct pic *p, int sx, int sy, int w, int h, int keep);
void pic_fill(struct pic *p, const struct rect *clip, int nclip,
	int x, int y, int w, int h, int col, int mode);
void pic_hline(struct pic *p, const struct rect *clip, int nclip,
	int x0, int x1, int y, int col, int mode);
void pic_point(struct pic *p, const struct rect *clip, int nclip,
	int x, int y, int col, int mode);
void pic_line(struct pic *p, const struct rect *clip, int nclip,
	int x1, int y1, int x2, int y2, int col, int mode);
void pic_text(struct pic *p, const struct rect *clip, int nclip,
	int x, int y, const char *s, int n, int font, int fg, int bg,
	int usebg, int mode);
void pic_bitmap(struct pic *p, const struct rect *clip, int nclip,
	int x, int y, int w, int h, const GR_BITMAP *bits, int fg, int bg,
	int usebg, int mode);
void pic_area(struct pic *p, const struct rect *clip, int nclip,
	int x, int y, int w, int h, const unsigned char *pix);
void pic_ellipse(struct pic *p, const struct rect *clip, int nclip,
	int cx, int cy, int rx, int ry, int col, int mode, int fill);
void pic_poly(struct pic *p, const struct rect *clip, int nclip,
	const int32_t *pts, int n, int col, int mode, int fill);
void pic_copy(struct pic *dst, const struct rect *clip, int nclip,
	int dx, int dy, struct pic *src, int sx, int sy, int w, int h);
int pic_get(struct pic *p, int x, int y);

/* screen.c */
extern int headless;
int screen_open(void);
void screen_child(void);
void screen_close(void);
void screen_suspend(void);
void screen_resume(void);
int screen_suspended(void);
void damage(int x0, int y0, int x1, int y1);
void screen_update(void);
int screen_pending(void);
void screen_pointer(void);
void screen_paint_all(void);
void pointer_moved(void);
void pointer_rest(void);		/* a key: it may go away, see win.c */
int pointer_away(void);
void screen_shot(const char *path);
void scr_outline(int x, int y, int w, int h);	/* XOR, call twice */
/* pointer shapes: the arrow, and the resize arrows over a window's edge */
enum { PTR_ARROW, PTR_WE, PTR_NS, PTR_NWSE, PTR_NESW, PTR_COUNT };
void screen_set_merge(int on);
void screen_set_pointer(int shape);
int move_top(struct win *t, int nx, int ny);	/* latch copy if it can */
int scroll_ok(struct win *t, const struct rect *s, const struct rect *d);
void scroll_copy(struct win *t, const struct rect *s, const struct rect *d);
extern int ptr_x, ptr_y;

/* win.c */
extern struct win *root, *focus;
extern int focus_jumps;
extern long win_serial;
extern int buttons;
extern GR_KEYMOD modifiers;
struct win *find_win(GR_WINDOW_ID id);
struct win *new_win(GR_WINDOW_ID id, struct win *parent, struct client *owner,
	int x, int y, int w, int h, int border, GR_COLOR bg, GR_COLOR bc,
	GR_WM_PROPS props, const char *title, int inputonly);
void destroy_win(struct win *w);
void map_win(struct win *w);
void unmap_win(struct win *w);
void raise_win(struct win *w);
void lower_win(struct win *w);
void move_win(struct win *w, int x, int y);
void resize_win(struct win *w, int wd, int ht);
void reparent_win(struct win *w, struct win *np, int x, int y);
struct win *top_of(struct win *w);
int abs_x(struct win *w);
int abs_y(struct win *w);
int drawable(struct win *w);
int realized(struct win *w);
int clip_build(struct win *w, struct rect *out, int max, int outer);
void clear_area(struct win *w, int x, int y, int wd, int ht, int expose);
void select_events(struct win *w, struct client *c, GR_EVENT_MASK mask);
GR_EVENT_MASK sel_mask(struct win *w, struct client *c);
void deliver_update(struct win *w, int utype);
void set_focus(struct win *w);
struct win *typed_in(struct win *f);
void set_owner(struct win *w, struct win *owner, int modal);
void focus_next(void);
void mouse_event(int x, int y, int newbuttons);
void key_event(GR_WINDOW_ID wid, GR_KEY key, GR_KEYMOD mods, int scancode,
	int pressed);
int grab_key(struct win *w, struct client *c, GR_KEY key, int type);
void ungrab_key(struct win *w, struct client *c, GR_KEY key);
void client_gone(struct client *c);
void close_req(struct win *w);
void top_damage(struct win *t, int x0, int y0, int x1, int y1);
void win_init(void);

/* wm.c */
void wm_frame(struct win *w);
void wm_draw(struct win *f);
void wm_full(struct win *f, int on);
extern int wm_title_font;		/* 1: title bars in SystemBold */
extern int wm_full_drag;		/* 1: a drag moves the whole window */
int wm_button_down(struct win *f, int x, int y, int b);
int wm_busy(void);
void wm_motion(int x, int y);
void wm_button_up(int x, int y);
int wm_pointer(struct win *t, int x, int y);
void wm_focus_changed(struct win *oldf, struct win *newf);
struct win *frame_of(struct win *w);
void wm_resized(struct win *client);

/* input.c */
int input_open(void);
void input_close(void);
int input_fds(int *fds, int max);
void input_read(int fd);
extern int quit_wanted;

#endif
