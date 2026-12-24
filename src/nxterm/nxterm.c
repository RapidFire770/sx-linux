/*
 * SX-Linux: this is SX-ELKS's Terminal: Microwindows' nxterm (commit
 * d2bbf97) with SX-ELKS's patches 0003, 0006, 0008, 0009, 0015, 0016,
 * 0019 and 0022 applied, built against sxwin's Nano-X style library.
 * SX-Linux changes are under #if SXLINUX: Linux sizes and history, the
 * UNIX98 pty with its window size kept up to date (so vi, less and top
 * fit the window), a login shell, TERM=ansi.
 */
/*
 * nxterm - terminal emulator for Nano-X
 *
 * (C) 1994,95,96 by Torsten Scherer (TeSche)
 * itschere@techfak.uni-bielefeld.de
 *
 * - quite some changes for W1R1
 * - yet more changes for W1R2
 *
 * TeSche 01/96:
 * - supports W_ICON & W_CLOSE
 * - supports /etc/utmp logging for SunOS4 and Linux
 * - supports catching of console output for SunOS4
 * Phx 02-06/96:
 * - supports NetBSD-Amiga
 * Eero 11/97:
 * - unsetenv(DISPLAY), setenv(LINES, COLUMNS).
 * - Add new text modes (you need to use terminfo...).
 * Eero 2/98:
 * - Implemented fg/bgcolor setting.  With monochrome server it changes
 *   bgmode variable, which tells in which mode to draw to screen
 *   (M_CLEAR/M_DRAW) and affects F_REVERSE settings.
 * - Added a couple of checks.
 * 1/23/10 ghaerr
 *  added support for UNIX98 ptys (Linux default)
 *  added ngterm terminal type and environment variable
 *
 * TODO:
 * - Allocate and set sensible window palette for fg/bg color setting.
 * - add scroll-region ('cs') command. Fairly many programs
 *   can take advantage of that.
 * - Add xterm like mouse event to terminfo key event conversion... :)
 *
 * Georg 16th Nov 2013:
 * - Added ANSI emulation with color support and scrolling region support
 *   tested the emulation with the Nano editor.
 *   made ANSI the default, select vt52 with -5 command line switch
 * - 8th Dec 2013: improved ANSI emulation and Nano support 
 * - 15th Dec 2013: added reading program from command line for Linux
 *   use double quotes when calling from a script e.g.:
 *   bin/nano-X & bin/nxterm "ls -l *.sh >test.log" & sleep 10000
 */

#define GR_COLOR_WHITESMOKE MWRGB(245, 245, 245)
#define GR_COLOR_GAINSBORO MWRGB(220, 220, 220)
#define GR_COLOR_ANTIQUEWHITE MWRGB(250, 235, 215)
#define GR_COLOR_BLANCHEDALMOND MWRGB(255, 235, 205)
#define GR_COLOR_LAVENDER MWRGB(230, 230, 250)
#define GR_COLOR_WHITE MWRGB(255, 255, 255)

#define _XOPEN_SOURCE 600
#if SXLINUX
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MWINCLUDECOLORS
#include "nano-X.h"
#include "nxterm.h"
#if SXLINUX
#include <unistd.h>
#else
#include "uni_std.h"
#endif

#if UNIX
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <termios.h>
#if SXLINUX
#include <poll.h>
#include <time.h>
#endif
#endif
#if SXLINUX
#include "../sxdesk/sxuser.h"
#include "../sxdesk/sxtheme.h"	/* the right-click menu's selected item */
#endif

/*
 * SX-ELKS: the terminal starts at stdcol x stdrow and can be resized or
 * maximized up to MAXCOL x MAXROW. Lines that scroll off the top go into a
 * history of up to HIST_LINES lines (HIST_BYTES of text, colours dropped),
 * shown with the scroll bar or the mouse wheel.
 */
#if ELKS
#define stdcol 80
#define stdrow 25
#define MAXCOL 106
#define MAXROW 34
#define HIST_LINES 300
#define HIST_BYTES 8192
#define KBDBUF 1024
#elif SXLINUX
/* the same window sizes (106x34 fills the screen; MAXCOL is a multiple of
 * 4 for sh_sync), more history */
#define stdcol 80
#define stdrow 25
#define MAXCOL 108
#define MAXROW 34
#define HIST_LINES 1000
#define HIST_BYTES 65536
#define KBDBUF 4096
#else
#define stdcol 80
#define stdrow 50
#define MAXCOL 160
#define MAXROW 60
#define HIST_LINES 1000
#define HIST_BYTES 60000
#define KBDBUF 10240
#endif

#define TITLE "Terminal"
/*
 * SX-ELKS: the terminal look comes from $NXTERM_LOOK or /etc/nxterm.look
 * (SX-Linux: ~/.nxterm.look, or that one if the user has none: sxuser.h):
 *   white  black text on white (default)
 *   black  white text on black
 *   green  green text on black
 */
#if SXLINUX
#define LOOK_FILE	pref_file("nxterm.look")
#else
#define LOOK_FILE	"/etc/nxterm.look"
#endif
static GR_COLOR stdforeground = BLACK;
static GR_COLOR stdbackground = WHITE;

static void
load_look(void)
{
    char    buf[16];
    char   *s = getenv("NXTERM_LOOK");
    int     fd, n;

    if (!s) {
        fd = open(LOOK_FILE, O_RDONLY);
        if (fd >= 0) {
            n = read(fd, buf, sizeof(buf) - 1);
            close(fd);
            if (n > 0) {
                buf[n] = '\0';
                s = buf;
            }
        }
    }
    if (!s)
        return;
    if (!strncmp(s, "black", 5)) {
        stdforeground = WHITE;
        stdbackground = BLACK;
    } else if (!strncmp(s, "green", 5)) {
        stdforeground = LTGREEN;
        stdbackground = BLACK;
    }
}

#if SXLINUX
/*
 * The text size, from $NXTERM_FONT or ~/.nxterm.font (Settings):
 * "large" is the PC's own 8x16 text font, with 76 columns so the window
 * fits the screen; anything else the usual 6x13.
 */
static int large_font;

static void
load_font(void)
{
    char    buf[16];
    char   *s = getenv("NXTERM_FONT");
    int     fd, n;

    if (!s) {
        fd = open(pref_file("nxterm.font"), O_RDONLY);
        if (fd >= 0) {
            n = read(fd, buf, sizeof(buf) - 1);
            close(fd);
            if (n > 0) {
                buf[n] = '\0';
                s = buf;
            }
        }
    }
    large_font = s && !strncmp(s, "large", 5);
}
#endif
#define LINEBUF MAXCOL

/*
 * globals
 */
GR_WINDOW_ID w1;                /* id for window */
GR_GC_ID gc1;                   /* graphics context */
GR_FONT_ID regFont;
/* GR_FONT_ID boldFont; */
GR_SCREEN_INFO si;              /* screen info */
GR_FONT_INFO fi;                /* Font Info */

#define fonh fi.height
#define fonw fi.maxwidth

GR_WINDOW_INFO wi;
GR_GC_INFO gi;
GR_BOOL havefocus = GR_FALSE;
pid_t   pid;
short   winw, winh;
int     termfd;
int     visualbell;
int     fgcolor[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11};
int     bgcolor[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11};
int     scrolledFlag;           /* set when screen has been scrolled up */
int     isMaximized = 0;

int     scrolltop;
int     scrollbottom;
int     ReverseMode = 0;
int     semicolonflag = 0;
int     nobracket = 0;
int     roundbracket = 0;
int     savex;
int     savey;
char   *startprogram;

/* the terminal code, almost like VT52 */
#define ANSI 0
#define VT52 1
int     termtype = ANSI;
int     bgmode, escstate, curx, cury, curon, curvis;
int     savx, savy, wrap, style;
#if SXLINUX
static int wrapnext;            /* the last column was written: wrap first */
static int wrapcr;              /* ... and then came so many CRs */
static int raw_input(void);
#endif
int     col, row, colmask = 0x7f, rowmask = 0x7f;
int     sbufcnt = 0;
int     sbufx, sbufy;
char    lineBuffer[LINEBUF + 1];
char   *sbuf = lineBuffer;

int     term_init(void);
#if SXLINUX
static void set_winsize(void);
#endif
void    sflush(void);
void    lineRedraw(void);
void    sadd(char c);
void    show_cursor(void);
void    draw_cursor(void);
void    hide_cursor(void);
void    vscrollup(int lines);
void    vscrolldown(int lines);
void    esc5(unsigned char c);
void    esc4(unsigned char c);
void    esc3(unsigned char c);
void    esc2(unsigned char c);
void    esc1(unsigned char c);
void    esc0(unsigned char c);
void    esc100(unsigned char c);
//ANSI codes
void    printc(unsigned char c);
void    init(void);
void    term(void);
void    usage(void);
int     do_special_key(unsigned char *buffer, int key, int modifiers);
int     do_special_key_ansi(unsigned char *buffer, int key, int modifiers);
void    pos_xaxis(int c);       /* cursor position x axis for ansi */
void    pos_yaxis(int c);       /* cursor position x axis for ansi */
void    rendition(int escvalue);

/*
 * SX-ELKS: a copy of the screen as characters and colours, so the text can
 * be painted again when a window that covered the terminal goes away.
 * Every GrText, GrFillRect, GrCopyArea and GrClearWindow on the terminal
 * window also updates this copy (the macros below send the calls through
 * the sh_ functions). Colours are kept as indexes into a small table, so
 * the copy costs about 4 KB.
 */
#define SH_NCOL     16
static unsigned char sh_ch[MAXROW][MAXCOL];
static unsigned char sh_at[MAXROW][MAXCOL];   /* fg index low, bg high */
static GR_COLOR sh_cols[SH_NCOL];
static int sh_ncols;
static GR_COLOR sh_fg, sh_bg;
static int sh_xor;
#if SXLINUX
/*
 * SX-Linux: what the window shows now, cell by cell, in the same form as
 * the copy. While a piece of output is handled (sh_defer), drawing only
 * changes the copy, and sh_sync() then draws just the cells that differ
 * from what is shown. top clears the screen and writes all of it again at
 * every refresh: only the numbers that changed get drawn, and the window
 * never shows the cleared screen.
 */
static unsigned char sh_sch[MAXROW][MAXCOL];
static unsigned char sh_sat[MAXROW][MAXCOL];
static int sh_defer;            /* in a piece of output: draw at the end */
static int sh_pending;          /* the copy may differ from the window */
static int sh_erased;           /* cells erased in this piece of output */
/*
 * SX-Linux: a row whose text goes on in the next one, because the line was
 * longer than the window is wide (which was that many columns); 0 for any
 * other. Copy gives such a line in one piece, or a long command would turn
 * into two when it's pasted.
 */
static unsigned char sh_wr[MAXROW];
static void sh_sync(void);

/*
 * SX-Linux: the steps of an animation (sl, a progress line). When the
 * program is faster than the drawing, one piece of output holds several,
 * and drawing only the last of them made the picture jump. So text that
 * is about to replace other text of the same piece shows what is there
 * first. sh_fr says in which frame a cell was written; frame numbers go
 * from 1 to 255 and round again, 0 is long ago.
 */
/*
 * One step in FRAME_MS on average is shown and the rest left out, so that
 * a counter that runs through hundreds of numbers a second is not slowed
 * down; but FRAME_BURST in a row may come sooner, as two steps that were
 * waiting in the pty do.
 */
#define FRAME_MS    30
#define FRAME_BURST 4
static unsigned char sh_fr[MAXROW][MAXCOL];
static unsigned char sh_frow[MAXROW];   /* the same for the row: any cell */
static unsigned char sh_frame;
static long sh_next;            /* no step is shown before this time (ms) */
static void printn(const unsigned char *s, int n);
static void sh_step(void);

/* start a frame: nothing is written in it yet */
static void
sh_newframe(void)
{
    if (++sh_frame == 0) {
        memset(sh_fr, 0, sizeof(sh_fr));
        memset(sh_frow, 0, sizeof(sh_frow));
        sh_frame = 1;
    }
}

/* n characters s for (r, c): does other text of this frame stand there?
 * A blank doesn't count: a program that erases first is still at it. */
static int
sh_replaces(int r, int c, unsigned char *s, int n)
{
    unsigned char *f = &sh_fr[r][c], *o = &sh_ch[r][c];

    if (sh_frow[r] != sh_frame)
        return 0;
    while (n-- > 0) {
        if (*f++ == sh_frame && *o != *s && *o != ' ')
            return 1;
        o++;
        s++;
    }
    return 0;
}

/* the window now shows cells c0..c1-1 of row r as they are in the copy */
static void
sh_shown(int r, int c0, int c1)
{
    if (r < 0 || r >= MAXROW || c0 >= c1)
        return;
    if (c0 < 0) c0 = 0;
    if (c1 > MAXCOL) c1 = MAXCOL;
    memcpy(&sh_sch[r][c0], &sh_ch[r][c0], c1 - c0);
    memcpy(&sh_sat[r][c0], &sh_at[r][c0], c1 - c0);
}
#endif

static int
sh_colour(GR_COLOR c)
{
    int     i;

    for (i = 0; i < sh_ncols; i++)
        if (sh_cols[i] == c)
            return i;
    if (sh_ncols < SH_NCOL) {
        sh_cols[sh_ncols] = c;
        return sh_ncols++;
    }
    return 0;
}

static void
sh_set(int r, int c, int ch, GR_COLOR fg, GR_COLOR bg)
{
    if (r < 0 || r >= MAXROW || c < 0 || c >= MAXCOL)
        return;
    sh_ch[r][c] = ch;
    sh_at[r][c] = sh_colour(fg) | (sh_colour(bg) << 4);
}

static void
sh_setfg(GR_GC_ID gc, GR_COLOR c)
{
    sh_fg = c;
    GrSetGCForeground(gc, c);
}

static void
sh_setbg(GR_GC_ID gc, GR_COLOR c)
{
    sh_bg = c;
    GrSetGCBackground(gc, c);
}

static void
sh_setmode(GR_GC_ID gc, int mode)
{
    sh_xor = (mode == GR_MODE_XOR);
#if SXLINUX
    if (sh_xor && sh_pending)   /* XOR (cursor, selection) needs the
                                 * real pixels underneath */
        sh_sync();
#endif
    GrSetGCMode(gc, mode);
}

static int sh_dirty;            /* the screen gets painted from the copy */

static void
sh_text(GR_WINDOW_ID w, GR_GC_ID gc, int x, int y, void *str, int n,
    GR_TEXTFLAGS flags)  /* GR_TFTOP is a long: an int loses it on ELKS */
{
    unsigned char *s = str;
    int     r = y / fonh, c = x / fonw, i;

#if SXLINUX
    if (sh_xor) {
        GrText(w, gc, x, y, str, n, flags);
        return;
    }
    if (r >= 0 && r < MAXROW && c >= 0 && c < MAXCOL) {
        i = c + n > MAXCOL ? MAXCOL - c : n;
        if (sh_defer) {
            if (sh_replaces(r, c, s, i))
                sh_step();
            sh_frow[r] = sh_frame;
            memset(&sh_fr[r][c], sh_frame, i);
        }
        memcpy(&sh_ch[r][c], s, i);
        memset(&sh_at[r][c], sh_colour(sh_fg) | (sh_colour(sh_bg) << 4), i);
        if (c + i >= col)
            sh_wr[r] = 0;
    }
    if (sh_defer) {
        sh_pending = 1;
        return;
    }
    GrText(w, gc, x, y, str, n, flags);
    sh_shown(r, c, c + n);
#else
    GrText(w, gc, x, y, str, n, flags);
    if (sh_xor)
        return;
    for (i = 0; i < n; i++)
        sh_set(r, c + i, s[i], sh_fg, sh_bg);
#endif
}

/* cells a pixel rectangle covers (more than half of a cell counts) */
static void
sh_cells(int x, int y, int w, int h, int *c0, int *r0, int *c1, int *r1)
{
    *c0 = (x + fonw / 2) / fonw;
    *r0 = (y + fonh / 2) / fonh;
    *c1 = (x + w + fonw / 2) / fonw;
    *r1 = (y + h + fonh / 2) / fonh;
    if (*c0 < 0) *c0 = 0;
    if (*r0 < 0) *r0 = 0;
    if (*c1 > MAXCOL) *c1 = MAXCOL;
    if (*r1 > MAXROW) *r1 = MAXROW;
}

static void
sh_fill(GR_WINDOW_ID w, GR_GC_ID gc, int x, int y, int wd, int ht)
{
    int     c0, r0, c1, r1, r, c;

#if SXLINUX
    if (sh_xor) {
        GrFillRect(w, gc, x, y, wd, ht);
        return;
    }
    sh_cells(x, y, wd, ht, &c0, &r0, &c1, &r1);
    if (c1 > c0) {
        c = sh_colour(sh_fg) * 17;              /* fg on fg */
        for (r = r0; r < r1; r++) {
            memset(&sh_ch[r][c0], ' ', c1 - c0);
            memset(&sh_at[r][c0], c, c1 - c0);
            if (c1 >= col)
                sh_wr[r] = 0;
        }
    }
    if (sh_defer) {
        sh_pending = 1;
        if (r1 > r0 && c1 > c0)
            sh_erased += (r1 - r0) * (c1 - c0);
        return;
    }
    GrFillRect(w, gc, x, y, wd, ht);
    for (r = r0; r < r1; r++)
        sh_shown(r, c0, c1);
#else
    GrFillRect(w, gc, x, y, wd, ht);
    if (sh_xor)
        return;
    sh_cells(x, y, wd, ht, &c0, &r0, &c1, &r1);
    for (r = r0; r < r1; r++)
        for (c = c0; c < c1; c++)
            sh_set(r, c, ' ', sh_fg, sh_fg);
#endif
}

/*
 * SX-ELKS: GrCopyArea copies what is on the screen, so when another
 * window (or the taskbar) covers part of the terminal, a scroll would
 * copy that window's pixels into the text. Then the copy is skipped and
 * the whole terminal is painted from the screen copy at the end of the
 * output (sh_dirty). Whether the terminal is covered is found once per
 * piece of output, and only when it scrolls.
 */
static int cov_state = -1;      /* -1 not known yet, 0 clear, 1 covered */
static int sh_dirty;
#if SXLINUX
/*
 * Jump scroll: after JUMP_SCROLL scrolls in one piece of output, the
 * scrolls only move the screen copy, and sh_sync() draws the changed
 * cells once at the end, instead of moving the window's pixels up for
 * every line. A long listing then costs one repaint per piece instead of
 * one copy of the window per line.
 */
#ifndef JUMP_SCROLL
#define JUMP_SCROLL 8
#endif
static int batch_scrolls;
#endif

static int
term_covered(void)
{
    GR_WINDOW_INFO info;
    GR_WINDOW_ID id, top;
    int     ax = 0, ay = 0, b;

#if SXLINUX
    /* sxwin's GrCopyArea copies the window's own pixels, never what
     * covers it; and each question here is a round trip to the server */
    return 0;
#endif
    if (cov_state >= 0)
        return cov_state;
    cov_state = 1;
    GrGetWindowInfo(w1, &info);
    for (id = info.child; id; id = info.sibling) {     /* the menu */
        GrGetWindowInfo(id, &info);
        if (info.realized && info.x < winw && info.y < winh)
            return 1;
    }
    for (id = w1;; id = info.parent) {                  /* to the screen */
        GrGetWindowInfo(id, &info);
        ax += info.x;
        ay += info.y;
        if (!info.parent || info.parent == GR_ROOT_WINDOW_ID)
            break;
    }
    top = id;
    if (ax < 0 || ay < 0 || ax + winw > si.cols || ay + winh > si.rows)
        return 1;
    GrGetWindowInfo(GR_ROOT_WINDOW_ID, &info);         /* top window first */
    for (id = info.child; id && id != top; id = info.sibling) {
        GrGetWindowInfo(id, &info);
        b = info.bordersize;
        if (info.realized && info.x - b < ax + winw && info.x + info.width + b > ax &&
            info.y - b < ay + winh && info.y + info.height + b > ay)
            return 1;
    }
    cov_state = id != top;
    return cov_state;
}

static void
sh_copy(GR_WINDOW_ID d, GR_GC_ID gc, int x, int y, int wd, int ht,
    GR_WINDOW_ID s, int sx, int sy, int op)
{
    int     c0, r0, c1, r1, dc, dr, r, n;
#if SXLINUX
    int     jump = sh_defer && ++batch_scrolls > JUMP_SCROLL;

    /*
     * The window's pixels move, so what it shows moves with them; cells
     * still waiting to be drawn stay different from it and are drawn at
     * the end. Past JUMP_SCROLL only the copy moves.
     */
    if (!jump)
        GrCopyArea(d, gc, x, y, wd, ht, s, sx, sy, op);
    else
        sh_pending = 1;
#else
    if (term_covered())
        sh_dirty = 1;
    else
        GrCopyArea(d, gc, x, y, wd, ht, s, sx, sy, op);
#endif
    sh_cells(sx, sy, wd, ht, &c0, &r0, &c1, &r1);
    dc = (x - sx) / fonw;
    dr = (y - sy) / fonh;
    /* keep source and destination inside the grid */
    if (c0 + dc < 0) c0 = -dc;
    if (c1 + dc > MAXCOL) c1 = MAXCOL - dc;
    if (r0 + dr < 0) r0 = -dr;
    if (r1 + dr > MAXROW) r1 = MAXROW - dr;
    n = c1 - c0;
    if (n <= 0 || r1 <= r0)
        return;
    if (dr <= 0) {
        for (r = r0; r < r1; r++) {
            memmove(&sh_ch[r + dr][c0 + dc], &sh_ch[r][c0], n);
            memmove(&sh_at[r + dr][c0 + dc], &sh_at[r][c0], n);
#if SXLINUX
            if (!jump) {
                memmove(&sh_sch[r + dr][c0 + dc], &sh_sch[r][c0], n);
                memmove(&sh_sat[r + dr][c0 + dc], &sh_sat[r][c0], n);
            }
            if (c1 + dc >= col)
                sh_wr[r + dr] = dc ? 0 : sh_wr[r];
#endif
        }
    } else {
        for (r = r1 - 1; r >= r0; r--) {
            memmove(&sh_ch[r + dr][c0 + dc], &sh_ch[r][c0], n);
            memmove(&sh_at[r + dr][c0 + dc], &sh_at[r][c0], n);
#if SXLINUX
            if (!jump) {
                memmove(&sh_sch[r + dr][c0 + dc], &sh_sch[r][c0], n);
                memmove(&sh_sat[r + dr][c0 + dc], &sh_sat[r][c0], n);
            }
            if (c1 + dc >= col)
                sh_wr[r + dr] = dc ? 0 : sh_wr[r];
#endif
        }
    }
}

static void
sh_clear(GR_WINDOW_ID w, int exposures)
{
    int     r, c;

#if SXLINUX
    memset(sh_ch, ' ', sizeof(sh_ch));
    memset(sh_at, sh_colour(stdforeground) | (sh_colour(stdbackground) << 4),
           sizeof(sh_at));
    memset(sh_wr, 0, sizeof(sh_wr));
    if (sh_defer) {             /* top: cleared, then written again */
        sh_pending = 1;
        sh_erased += MAXROW * MAXCOL;
        return;
    }
    GrClearWindow(w, exposures);
    for (r = 0; r < MAXROW; r++)
        sh_shown(r, 0, MAXCOL);
#else
    GrClearWindow(w, exposures);
    for (r = 0; r < MAXROW; r++)
        for (c = 0; c < MAXCOL; c++)
            sh_set(r, c, ' ', stdforeground, stdbackground);
#endif
}

/*
 * SX-ELKS: the history. Lines are kept one after another in hbuf (a line
 * takes at least one byte, so each has its own place); when the end is
 * reached the next line starts at the front again and the oldest lines
 * that are in the way are dropped.
 */
static char hbuf[HIST_BYTES];
static unsigned short hoff[HIST_LINES];
static unsigned char hlen[HIST_LINES];
static int hfirst, hcount;              /* oldest line, number of lines */
static unsigned int hhead;              /* where the next line goes */
static int view;                        /* lines scrolled back; 0 = live */
static unsigned char hrow[MAXCOL];
#if SXLINUX
static unsigned char hwrap[HIST_LINES]; /* what sh_wr said */
#endif

static void
hist_drop(void)
{
    hfirst = (hfirst + 1) % HIST_LINES;
    hcount--;
}

static void
hist_add(int r)
{
    unsigned char *s = sh_ch[r];
    int     n = col;
    unsigned int end;
    int     k;

    while (n > 0 && s[n - 1] == ' ')
        n--;
    if (hhead + (n ? n : 1) > HIST_BYTES) {
        /* the lines after hhead are the oldest; they go first */
        while (hcount && hoff[hfirst] >= hhead)
            hist_drop();
        hhead = 0;
    }
    end = hhead + (n ? n : 1);
    while (hcount && (hcount == HIST_LINES ||
           (hoff[hfirst] >= hhead && hoff[hfirst] < end)))
        hist_drop();
    k = (hfirst + hcount) % HIST_LINES;
    hoff[k] = hhead;
    hlen[k] = n;
#if SXLINUX
    hwrap[k] = sh_wr[r];
#endif
    memcpy(hbuf + hhead, s, n);
    hhead = end;
    hcount++;
}

/* the characters shown on row r: a history line or a row of the screen */
static unsigned char *
disp_chars(int r)
{
    int     k, n, c;

    if (r >= view)
        return sh_ch[r - view];
    k = (hfirst + hcount - view + r) % HIST_LINES;
    n = hlen[k];
    for (c = 0; c < MAXCOL; c++)
        hrow[c] = c < n ? hbuf[hoff[k] + c] : ' ';
    return hrow;
}

#if SXLINUX
/* does row r, as shown, go on in the next one: sh_wr */
static int
disp_wrap(int r)
{
    if (r >= view)
        return sh_wr[r - view];
    return hwrap[(hfirst + hcount - view + r) % HIST_LINES];
}
#endif

/* paint the cells in an exposed rectangle from the copy */
static void
sh_expose(int x, int y, int w, int h)
{
    int     r0 = y / fonh, r1 = (y + h + fonh - 1) / fonh;
    int     c0 = x / fonw, c1 = (x + w + fonw - 1) / fonw;
    int     r, c, start;

    if (r1 > row) r1 = row;
    if (c1 > col) c1 = col;
    for (r = r0; r < r1; r++) {
        int     sr = r - view;

        if (sr < 0) {           /* a history line, in the usual colours */
            GrSetGCForeground(gc1, stdforeground);
            GrSetGCBackground(gc1, stdbackground);
            GrText(w1, gc1, c0 * fonw, r * fonh, disp_chars(r) + c0, c1 - c0,
                   GR_TFTOP);
#if SXLINUX
            memcpy(&sh_sch[r][c0], disp_chars(r) + c0, c1 - c0);
            memset(&sh_sat[r][c0], sh_colour(stdforeground) |
                   (sh_colour(stdbackground) << 4), c1 - c0);
#endif
            continue;
        }
        for (c = c0; c < c1; c = start) {
            unsigned char at = sh_at[sr][c];

            for (start = c; start < c1 && sh_at[sr][start] == at; start++)
                continue;
            GrSetGCForeground(gc1, sh_cols[at & 15]);
            GrSetGCBackground(gc1, sh_cols[at >> 4]);
            GrText(w1, gc1, c * fonw, r * fonh, &sh_ch[sr][c], start - c, GR_TFTOP);
        }
#if SXLINUX
        memcpy(&sh_sch[r][c0], &sh_ch[sr][c0], c1 - c0);
        memcpy(&sh_sat[r][c0], &sh_at[sr][c0], c1 - c0);
#endif
    }
    GrSetGCForeground(gc1, sh_fg);
    GrSetGCBackground(gc1, sh_bg);
}

#if SXLINUX
/* does cell (r, c) look on the window as it is in the copy? */
static inline __attribute__((always_inline)) int
sh_same(int r, int c)
{
    if (sh_ch[r][c] != sh_sch[r][c])
        return 0;
    if (sh_ch[r][c] == ' ')     /* a space shows only its background */
        return (sh_at[r][c] >> 4) == (sh_sat[r][c] >> 4);
    return sh_at[r][c] == sh_sat[r][c];
}

/* four cells of a copy as one number */
typedef unsigned int __attribute__((aligned(1), may_alias)) sh_u32;
#define SH4(a, r, c)    (*(const sh_u32 *)&(a)[r][c])

/* is a block of four cells the same in the copy and on the window? */
#define SH4_SAME(r, c)  (SH4(sh_ch, r, c) == SH4(sh_sch, r, c) && \
                         SH4(sh_at, r, c) == SH4(sh_sat, r, c))
#define JOIN    16              /* cells */

/*
 * Draw the cells that differ from what the window shows. Changed cells
 * up to JOIN cells apart go in one GrText: a request costs the display
 * server and this program about as much as drawing twenty characters
 * more. It is cut only where the colours change.
 */
static void
sh_sync(void)
{
    int     r, c, e, n, k;

    sh_pending = 0;
    if (view)                   /* history shown: set_view(0) syncs */
        return;
    for (r = 0; r < row; r++) {
        for (c = 0; c < col;) {
            /* the changed piece, first in blocks of four cells (MAXCOL
             * is a multiple of 4), then to the cell */
            while (c < col && SH4_SAME(r, c))
                c += 4;
            if (c >= col)
                break;
            for (e = n = c + 4; n < col && n < e + JOIN; n += 4)
                if (!SH4_SAME(r, n))
                    e = n + 4;
            if (e > col)
                e = col;
            /* a blank in another text colour looks the same: noted, or
             * every later call would stop at it again */
            while (c < e && sh_same(r, c)) {
                sh_sat[r][c] = sh_at[r][c];
                c++;
            }
            while (e > c && sh_same(r, e - 1)) {
                e--;
                sh_sat[r][e] = sh_at[r][e];
            }
            for (; c < e; c = k) {
                unsigned char at = sh_at[r][c];

                for (k = c; k < e && sh_at[r][k] == at; k++)
                    continue;
                GrSetGCForeground(gc1, sh_cols[at & 15]);
                GrSetGCBackground(gc1, sh_cols[at >> 4]);
                GrText(w1, gc1, c * fonw, r * fonh, &sh_ch[r][c], k - c,
                       GR_TFTOP);
                sh_shown(r, c, k);
            }
            c = n;
        }
    }
    GrSetGCForeground(gc1, sh_fg);
    GrSetGCBackground(gc1, sh_bg);
}

static long
ms_now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

static void
sh_shown_at(long now)
{
    if (sh_next < now - (FRAME_BURST - 1) * FRAME_MS)
        sh_next = now - (FRAME_BURST - 1) * FRAME_MS;
    sh_next += FRAME_MS;
}

/*
 * The text so far is a whole step (see sh_replaces): on the screen with
 * it, unless the last one is only just there, or most of the screen was
 * erased or scrolled in this piece (then what matters is the end of it).
 */
static void
sh_step(void)
{
    long    now;

    sh_newframe();
    if (batch_scrolls || view || sh_erased >= row * col / 4)
        return;
    now = ms_now();
    if (now < sh_next)
        return;
    sh_shown_at(now);
    SxFrameWait();
    sh_sync();
    SxFrame();
}

/*
 * The end of a piece of output: draw what it changed. Output that scrolls
 * is a flood: the display server decides how often that is painted.
 *
 * A long piece that doesn't scroll (HOLD_MIN) probably goes on: the pty
 * holds about 4 KB, and its writer has to wait for this program to read
 * them. Its end is then in the middle of a step, and drawing it there
 * showed half of the next step for a moment. So it is held: if no more
 * comes within HOLD_MS, or something else happens, sh_release() draws it.
 */
#define HOLD_MIN    2048
#define HOLD_MS     10L
static int sh_held;
static void sb_draw(int force);

static void
sh_release(void)
{
    sh_held = 0;
    SxFrameWait();
    sh_sync();
    sb_draw(0);
    if (!batch_scrolls)
        SxFrame();
    sh_shown_at(ms_now());
}

/*
 * The pty is empty. A program that erased much of the screen (top,
 * clear, a full-screen editor) is usually still writing the new screen,
 * a line at a time; drawing now would show the erased screen for a
 * moment. So wait for more while it keeps coming within 20 ms, for at
 * most 150 ms after the erase. Typing never waits.
 */
static long sh_since;           /* the first wait in this piece, or 0 */

static int
more_output(void)
{
    struct pollfd p;
    long    now;

    if (sh_erased < row * col / 4)
        return 0;
    now = ms_now();
    if (!sh_since)
        sh_since = now;
    if (now - sh_since >= 150)
        return 0;
    p.fd = termfd;
    p.events = POLLIN;
    return poll(&p, 1, 20) > 0;
}

/*
 * Before the window is first drawn: the shell's first output (the
 * prompt), if it comes within 250 ms, goes into the copy, so the window
 * appears once, with its text. Drawing the empty window first showed it
 * being painted top to bottom on the laptop and then the prompt after
 * it. The display server waits up to 300 ms for a new window's drawing.
 */
static void
first_output(void)
{
    struct pollfd p;
    char    b[512];
    int     n;

    p.fd = termfd;
    p.events = POLLIN;
    if (poll(&p, 1, 250) <= 0)
        return;
    sh_defer = 1;
    batch_scrolls = 0;
    sh_erased = 0;
    sh_since = 0;
    do {
        if ((n = read(termfd, b, sizeof(b))) <= 0)
            break;
        printn((unsigned char *)b, n);
    } while (poll(&p, 1, 20) > 0);
    sflush();
    batch_scrolls = 0;
    sh_defer = 0;
}
#endif

#define GrText(w, g, x, y, s, n, f)         sh_text(w, g, x, y, s, n, f)
#define GrFillRect(w, g, x, y, wd, ht)      sh_fill(w, g, x, y, wd, ht)
#define GrCopyArea(d, g, x, y, w, h, s, sx, sy, op) \
                                            sh_copy(d, g, x, y, w, h, s, sx, sy, op)
#undef GrClearWindow                 /* SX-Linux: a macro in sxwin's nano-X.h */
#define GrClearWindow(w, e)                 sh_clear(w, e)
#define GrSetGCForeground(g, c)             sh_setfg(g, c)
#define GrSetGCBackground(g, c)             sh_setbg(g, c)
#define GrSetGCMode(g, m)                   sh_setmode(g, m)

/* ************************************************************************* */

void
sflush(void)
{
    if (sbufcnt) {
        GrText(w1, gc1, sbufx * fonw, sbufy * fonh, sbuf, sbufcnt, GR_TFTOP);
        sbufcnt = 0;
    }
}

void
lineRedraw(void)
{
    GrSetGCForeground(gc1, gi.background);
    GrFillRect(w1, gc1, curx * fonw, cury * fonh, (col - curx) * fonw, fonh);
    GrSetGCForeground(gc1, gi.foreground);

    if (sbufcnt) {
        sbuf[sbufcnt] = 0;
        GrText(w1, gc1, sbufx * fonw, sbufy * fonh, sbuf, sbufcnt, GR_TFTOP);
    }
}

void
sadd(char c)
{
    if (sbufcnt == LINEBUF)
        sflush();

    if (!sbufcnt) {
        sbufx = curx;
        sbufy = cury;
    }
    sbuf[sbufcnt++] = c;
}

void
show_cursor(void)
{
    GrSetGCMode(gc1, GR_MODE_XOR);
    GrSetGCForeground(gc1, WHITE);
    GrFillRect(w1, gc1, curx * fonw, cury * fonh + 1, fonw, fonh - 1);
    GrSetGCForeground(gc1, gi.foreground);
    GrSetGCMode(gc1, GR_MODE_COPY);
}

void
draw_cursor(void)
{
    if (curon)
        if (!curvis) {
            curvis = 1;
            show_cursor();
        }
}
void
hide_cursor(void)
{
    if (curvis) {
        curvis = 0;
        show_cursor();
    }
}

void
vscrollup(int lines)
{
    int     r;

    hide_cursor();
    if (scrolltop == 0)         /* SX-ELKS: off the top: into the history */
        for (r = 0; r < lines && r < row; r++)
            hist_add(r);
    GrCopyArea(w1, gc1, 0, scrolltop * fonh, winw,
               (scrollbottom - (scrolltop - 1) - lines - 1) * fonh, w1, 0,
               (scrolltop + lines) * fonh, MWROP_COPY);
    GrSetGCForeground(gc1, gi.background);
    GrFillRect(w1, gc1, 0, (scrollbottom - lines) * fonh, winw, lines * fonh);
    GrSetGCForeground(gc1, gi.foreground);
}

void
vscrolldown(int lines)
{
    hide_cursor();
    //FIXME add for loop
    GrCopyArea(w1, gc1, 0, (scrolltop + lines) * fonh, winw,
         (scrollbottom - scrolltop - lines) * fonh, w1, 0, scrolltop * fonh, MWROP_COPY);
    GrSetGCForeground(gc1, gi.background);
    GrFillRect(w1, gc1, 0, scrolltop * fonh, winw, lines * fonh);
    GrSetGCForeground(gc1, gi.foreground);
}

void
esc5(unsigned char c)
{                               /* setting background color */
    GrSetGCBackground(gc1, c);
    GrGetGCInfo(gc1, &gi);
    escstate = 0;
}

void
esc4(unsigned char c)
{                               /* setting foreground color */
    GrSetGCForeground(gc1, c);
    GrGetGCInfo(gc1, &gi);
    escstate = 0;
}

void
esc3(unsigned char c)
{                               /* cursor position x axis */
    curx = (c - 32) & colmask;
    if (curx >= col)
        curx = col - 1;
    else if (curx < 0)
        curx = 0;
    escstate = 0;
}

void
esc2(unsigned char c)
{                               /* cursor position y axis */
    cury = (c - 32) & rowmask;
    if (cury >= row)
        cury = row - 1;
    else if (cury < 0)
        cury = 0;
    escstate = 3;
}

/* various control codes */
void
esc1(unsigned char c)
{
    escstate = 0;

    /* detect ANSI / VT100 codes */
    if (c == '[') {
        escstate = 10;
        return;
    }
    if (c == '(') {
        escstate = 10;
        roundbracket = 1;
        return;
    }
    if (termtype == ANSI) {
        /*
         * no bracket code - just ESC+letter so read no further char just do
         * esc100 and terminate ESC state to read new sequence or unescaped
         * chars.
         */
        nobracket = 1;
        esc100(c);
        escstate = 0;
        return;
    }
    //now vt52 codes
    switch (c) {
    case 'A':                  /* cursor up */
        hide_cursor();
        if ((cury -= 1) < 0)
            cury = 0;
        break;

    case 'B':                  /* cursor down */
        hide_cursor();
        if ((cury += 1) >= row)
            cury = row - 1;
        break;

    case 'C':                  /* cursor right */
        hide_cursor();
        if ((curx += 1) >= col)
            curx = col - 1;
        break;

    case 'D':                  /* cursor left */
        hide_cursor();
        if ((curx -= 1) < 0)
            curx = 0;
        break;

    case 'E':                  /* clear screen & home */
        GrClearWindow(w1, 0);
        curx = 0;
        cury = 0;
        break;

    case 'H':                  /* cursor home */
        curx = 0;
        cury = 0;
        break;

    case 'I':                  /* reverse index */
        scrolledFlag = 1;
        if ((cury -= 1) < 0) {
            cury = 0;
            vscrollup(1);
        }
        break;

    case 'J':                  /* erase to end of page */
        if (cury < row - 1) {
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, 0, (cury + 1) * fonh, winw, (row - 1 - cury) * fonh);
            GrSetGCForeground(gc1, gi.foreground);
        }
        GrSetGCForeground(gc1, gi.background);
        GrFillRect(w1, gc1, curx * fonw, cury * fonh, (col - curx) * fonw, fonh);
        GrSetGCForeground(gc1, gi.foreground);
        break;

    case 'K':                  /* erase to end of line */
        GrSetGCForeground(gc1, gi.background);
        GrFillRect(w1, gc1, curx * fonw, cury * fonh, (col - curx) * fonw, fonh);
        GrSetGCForeground(gc1, gi.foreground);
        break;

    case 'L':                  /* insert line */
        if (cury < row - 1)
            vscrollup(1);
        curx = 0;
        break;

    case 'M':                  /* delete line */
        if (cury < row - 1)
            vscrollup(1);
        curx = 0;
        break;

    case 'Y':                  /* position cursor */
        escstate = 2;
        break;

    case 'b':                  /* set foreground color */
        escstate = 4;
        break;

    case 'c':                  /* set background color */
        escstate = 5;
        break;

    case 'd':                  /* erase beginning of display */
        /* w_setmode(win, bgmode); */
        if (cury > 0) {
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, 0, 0, winw, cury * fonh);
            GrSetGCForeground(gc1, gi.foreground);
        }
        if (curx > 0) {
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, 0, cury * fonh, curx * fonw, fonh);
            GrSetGCForeground(gc1, gi.foreground);
        }
        break;

    case 'e':                  /* enable cursor */
        curon = 1;
        break;

    case 'f':                  /* disable cursor */
        curon = 0;
        break;

    case 'j':                  /* save cursor position */
        savx = curx;
        savy = cury;
        break;

    case 'k':                  /* restore cursor position */
        curx = savx;
        cury = savy;
        break;

    case 'l':                  /* erase entire line */
        GrSetGCForeground(gc1, gi.background);
        GrFillRect(w1, gc1, 0, cury * fonh, winw, fonh);
        GrSetGCForeground(gc1, gi.foreground);
        curx = 0;
        break;

    case 'o':                  /* erase beginning of line */
        if (curx > 0) {
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, 0, cury * fonh, curx * fonw, fonh);
            GrSetGCForeground(gc1, gi.foreground);
        }
        break;

    case 'p':                  /* enter reverse video mode */
        if (!ReverseMode) {
            GrSetGCForeground(gc1, gi.background);
            GrSetGCBackground(gc1, gi.foreground);
            ReverseMode = 1;
        }
        break;

    case 'q':                  /* exit reverse video mode */
        if (ReverseMode) {
            GrSetGCForeground(gc1, gi.foreground);
            GrSetGCBackground(gc1, gi.background);
            ReverseMode = 0;
        }
        break;

    case 'v':                  /* enable wrap at end of line */
        wrap = 1;
        break;

    case 'w':                  /* disable wrap at end of line */
        wrap = 0;
        break;

#if UNUSED
        /* and these are the extentions not in VT52 */
    case 'G':                  /* clear all attributes */
        break;

    case 'g':                  /* enter bold mode */
        /* GrSetGCFont(gc1, boldFont); */
        break;

    case 'h':                  /* exit bold mode */
        /* GrSetGCFont(gc1, regFont); */
        break;

    case 'i':                  /* enter underline mode */
        break;

    case 'm':                  /* exit underline mode */
        break;

    case 'n':                  /* enter italic mode */
        break;

    case 'r':                  /* exit italic mode */
        break;

    case 's':                  /* enter light mode */
        break;

    case 't':                  /* exit ligth mode */
        break;
#endif

    default:                   /* unknown escape sequence */
        break;
    }
}

/*
 * SX-Linux: no "& colmask" (127) here: with numbers of any size it would
 * turn column 200 into column 72 instead of the last one.
 */
void
pos_xaxis(int c)
{
    curx = c;
    if (curx >= col)
        curx = col - 1;
    else if (curx < 0)
        curx = 0;
}

void
pos_yaxis(int c)
{
    cury = c;
    if (cury >= scrollbottom)
        cury = scrollbottom - 1;
    else if (cury < scrolltop)
        cury = scrolltop - 1;
}

/*
 * SX-ELKS: colours work as on the ELKS text console, which is what ELKS
 * programs (ttyclock, fm, ...) are written for: 30-37 and 40-47 set the
 * text and background colours, 90-97 bright text, 1 makes the text
 * bright, 7 swaps text and background, 8 hides the text, and 0, 39, 49
 * and anything else go back to the terminal's own colours (the console
 * resets both colours on 39 and 49, and ttyclock relies on that).
 */
static const GR_COLOR ansicolor[16] = {
    BLACK, RED, GREEN, BROWN, BLUE, MAGENTA, CYAN, LTGRAY,
    GRAY, LTRED, LTGREEN, YELLOW, LTBLUE, LTMAGENTA, LTCYAN, WHITE
};

void
rendition(int escvalue)
{
    GR_COLOR fg = sh_fg, bg = sh_bg;
    int     i;

    if (escvalue >= 30 && escvalue <= 37)
        fg = ansicolor[escvalue - 30];
    else if (escvalue >= 40 && escvalue <= 47)
        bg = ansicolor[escvalue - 40];
    else if (escvalue >= 90 && escvalue <= 97)
        fg = ansicolor[escvalue - 90 + 8];
    else if (escvalue == 1) {           /* bold: the bright colour */
        for (i = 0; i < 8; i++)
            if (fg == ansicolor[i] && fg != stdforeground) {
                fg = ansicolor[i + 8];
                break;
            }
    } else if (escvalue == 4 || escvalue == 5) {
        return;                         /* underline, blink: not shown */
    } else if (escvalue == 7) {         /* inverse */
        if (ReverseMode)
            return;
        fg = sh_bg;
        bg = sh_fg;
        ReverseMode = 1;
    } else if (escvalue == 27) {        /* inverse off */
        if (!ReverseMode)
            return;
        fg = sh_bg;
        bg = sh_fg;
        ReverseMode = 0;
    } else if (escvalue == 8) {         /* hidden */
        fg = bg;
    } else {                            /* 0, 39, 49, others: the default */
        fg = stdforeground;
        bg = stdbackground;
        ReverseMode = 0;
    }
    GrSetGCForeground(gc1, fg);
    GrSetGCBackground(gc1, bg);
}

/* various ANSI control codes */
void
esc100(unsigned char c)
{
    int     y, yy;
    char    buf[32];
    //leave escstate = 10 till done.This states gets this function called.
    static int escvalue1, escvalue2, escvalue3;
    static int sgr[8], nsgr;    /* SX-ELKS: every value, for 'm' */
    /*
     * The number being read. SX-Linux: any size; it was two digits, so in
     * a window wider than 99 columns "column 103" went to column 13.
     */
    static int value;

    if (c == '?')
        return;

    if (nobracket == 1) {
    } else if (roundbracket == 1) {         // just remove ESC(B for set US ASCII
    } else if ((c > 0x2F) && (c < ':')) {   //is it a number ?
        if (value < 1000)               /* more than any screen: enough */
            value = value * 10 + c - '0';
        return;
    } else if (c == ';') {
        if (semicolonflag == 0)
            nsgr = 0;
        if (nsgr < 8)
            sgr[nsgr++] = value;
        if (semicolonflag >= 2) {       /* more values than three */
            value = 0;
            return;
        }
        if (semicolonflag == 0) {
            escvalue1 = value;
            semicolonflag++;
            value = 0;
            return;
        } else if (semicolonflag == 1) {
            escvalue2 = value;
            semicolonflag++;
            value = 0;
            return;
        }
    } else if (((c > '@') && (c < '[')) ||
               ((c > 0x60) && (c < '{'))) { //is it a letter ?
        if (semicolonflag == 0)
            nsgr = 0;
        if (nsgr < 8)
            sgr[nsgr++] = value;
        if (semicolonflag == 0) {
            escvalue1 = value;
            escvalue2 = 0;
            escvalue3 = 0;
        } else if (semicolonflag == 1) {
            escvalue2 = value;
            escvalue3 = 0;
        } else if (semicolonflag == 2) {
            escvalue3 = value;
        }
        escstate = 0;
        value = 0;
    } else
        return;
    // letter received, now interpret the ESC sequence
    /*
     * the cursor positions: cury,curx are zero based, so 0,0 is home
     * position also if command asks to position to 5 this has to be 4 y
     * is the row/line position, x is the column position fonh =
     * fi.height = height of character or line in pixel fonw =
     * fi.maxwidth = width of character in pixel winw = width of line in
     * pixel winh = height of screen in pixel col = number of columns for
     * current screen width row = number of lines for current screen
     * height scrolltop, scrollbottom = upper and lower scroll region
     * limit in lines/rows
     */
    // GrError("\n\nC:%c,val1:%d,val2:%d,val3:%d,scflag:%d,curx:%d,cury:%d,nobracket:%d\n", c, escvalue1, escvalue2, escvalue3, semicolonflag, curx, cury, nobracket);

    if (nobracket == 1) {
        if (c == '8') {
            //Restore cursor
            // HOME will reduce by one below, so add here !
            escvalue1 = savey + 1;
            escvalue2 = savex + 1;
            c = 'H';                    //position cursor
        } else if (c == '7') {          //save cursor
            savex = curx;
            savey = cury;
            c = '!';                    //done, so invalid code
        } else if (c == 'M') {
            // reverse index, same as cursor up but scroll display at top
            if (cury <= scrolltop) {
                escvalue1 = 1;
                c = 'L';
                //insert line
                //cury--;
                //vscrolldown(1);
                //c = '!';
            } else {
                cury--;
                pos_yaxis(cury);
                c = '!';                //invalid code
            }

        } else if (c == 'D') {
            //index, same as cursor down but scroll display at bottom
            if ((cury + 1) > scrollbottom) {
                escvalue1 = 1;
                c = 'M';
                //delete line
                //vscrollup(1);
                //c = '!';
            } else {
                cury++;
                pos_yaxis(cury);
                c = '!';                //invalid code
            }
        }
    }
    nobracket = 0;
    if (roundbracket == 1) {    /* remove ESC(B for set to US ASCII */
        c = 0;
        roundbracket = 0;
    }
    switch (c) {
    case 'A':                  /* cursor up */
        if (escvalue1 == 0)
            escvalue1 = 1;
        hide_cursor();
        if ((cury -= escvalue1) < 0)
            cury = 0;           /* SX-ELKS: was scrolltop - 1, i.e. row -1 */
        break;

    case 'B':                  /* cursor down */
        if (escvalue1 == 0)
            escvalue1 = 1;
        hide_cursor();
        if ((cury += escvalue1) >= row)
            cury = scrollbottom - 1;
        break;

    case 'C':                  /* cursor right */
        if (escvalue1 == 0)
            escvalue1 = 1;
        hide_cursor();
        if ((curx += escvalue1) >= col)
            curx = col - 1;
        break;

    case 'D':                  /* cursor left */
        if (escvalue1 == 0)
            escvalue1 = 1;
        hide_cursor();
        if ((curx -= escvalue1) < 0)
            curx = 0;
        break;

    case 'J':
        if (escvalue1 == 0) {
            //erase from current cursor to end of page / scrollbottom
            if (cury < scrollbottom - 1) {
                //erase area below current line
                GrSetGCForeground(gc1, gi.background);
                GrFillRect(w1, gc1, 0, (cury + 1) * fonh, winw,
                           (scrollbottom - 1 - cury) * fonh);
                GrSetGCForeground(gc1, gi.foreground);
            }
            //erase from cursor to end of line
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, curx * fonw, cury * fonh, (col - curx) * fonw, fonh);
            GrSetGCForeground(gc1, gi.foreground);
            break;
        } else if (escvalue1 == 1) {
            //erase from home / scrolltop to cursor
            if (cury < scrollbottom - 1) {
                //erase area from top to line above current line
                GrSetGCForeground(gc1, gi.background);
                GrFillRect(w1, gc1, 0, scrolltop, winw, (cury + 1) * fonh);
                GrSetGCForeground(gc1, gi.foreground);
            }
            //erase from beginning of line to cursor position
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, 0, cury * fonh, curx * fonw, fonh);
            GrSetGCForeground(gc1, gi.foreground);
            break;
        } else if (escvalue1 == 2) {
            //erase entire page - leave cursor untouched
            //GrClearWindow(w1, 0);
            //erase just the scrolling area
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, 0, scrolltop, winw, (scrollbottom) * fonh);
            GrSetGCForeground(gc1, gi.foreground);
            break;
        }
        break;

    case 'K':                  /* erase to end of line */
        if (escvalue1 == 0) {
            //erase from current cursor to end of line
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, curx * fonw, cury * fonh, (col - curx) * fonw, fonh);
            GrSetGCForeground(gc1, gi.foreground);
            break;
        } else if (escvalue1 == 1) {
            //erase from beginning of line to cursor
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, 0, cury * fonh, curx * fonw, fonh);
            GrSetGCForeground(gc1, gi.foreground);
            break;
        } else if (escvalue1 == 2) {
            //erase entire line - leave cursor untouched
            GrSetGCForeground(gc1, gi.background);
            GrFillRect(w1, gc1, 0, cury * fonh, winw, fonh);
            GrSetGCForeground(gc1, gi.foreground);
            break;
        }
        break;

    case 'P':                  /* erase after and including the cursor */
        if (escvalue1 == 0)
            escvalue1 = 1;
        if (escvalue1 > col - curx)     /* only up to the end of the line */
            escvalue1 = col - curx;
        GrSetGCForeground(gc1, gi.background);
        //copy remaining chars on line to cursor position
        GrCopyArea(w1, gc1, curx * fonw, cury * fonh,
                   (col - curx - escvalue1) * fonw, fonh, w1,
                   (curx + escvalue1) * fonw, cury * fonh, MWROP_COPY);
        //clear space at end of line
        GrFillRect(w1, gc1, (col - escvalue1) * fonw, cury * fonh, (escvalue1) * fonw,
                    fonh);
        GrSetGCForeground(gc1, gi.foreground);
        break;

    case 'L':                  /* insert lines */
        if (escvalue1 == 0)
            escvalue1 = 1;
        y = cury;
        yy = row - 1;
        hide_cursor();
        //copy from cursor the number of lines down
        while (--yy >= y) {
            GrCopyArea(w1, gc1, 0, (yy+escvalue1)*fonh, winw-0, fonh,
                w1, 0, yy*fonh, MWROP_COPY);
        }
        //clear number of lines starting at cursor position
        GrSetGCForeground(gc1,gi.background);
        GrFillRect(w1, gc1, 0, cury*fonh, winw, escvalue1*fonh);
        GrSetGCForeground(gc1,gi.foreground);
        break;

    case 'M':                   /* delete lines */
        if (escvalue1 == 0)
            escvalue1 = 1;
        if (cury >= scrollbottom)
            break;
        if (escvalue1 > scrollbottom - cury)
            escvalue1 = scrollbottom - cury;
        GrCopyArea(w1, gc1, 0, cury * fonh, winw,
                   (scrollbottom - cury - escvalue1) * fonh, w1, 0,
                   (cury + escvalue1) * fonh, MWROP_COPY);

        //clear number of lines starting from scrollbottom up
        GrSetGCForeground(gc1, gi.background);
        GrFillRect(w1, gc1, 0, (scrollbottom - escvalue1) * fonh, winw, escvalue1 * fonh);
        GrSetGCForeground(gc1, gi.foreground);
        break;

    case 'S':                  /* scroll page up number of lines */
        if (escvalue1 == 0)
            escvalue1 = 1;
        if (escvalue1 > scrollbottom - scrolltop)
            escvalue1 = scrollbottom - scrolltop;
        vscrollup(escvalue1);
        break;

    case 'T':                  /* scroll page down number of lines */
        if (escvalue1 == 0)
            escvalue1 = 1;
        if (escvalue1 > scrollbottom - scrolltop)
            escvalue1 = scrollbottom - scrolltop;
        vscrolldown(escvalue1);
        break;

    case 'H':                  /* position cursor */
    case 'f':                  /* position cursor */
        if (escvalue1 > 0)
            escvalue1--;
        if (escvalue2 > 0)
            escvalue2--;
        pos_yaxis(escvalue1);
        pos_xaxis(escvalue2);
        break;

    case 'E':                  /* lines down, col=1 */
        if (escvalue1 == 0)
            escvalue1 = 1;
        hide_cursor();
        if ((cury += escvalue1) >= scrollbottom)
            cury = scrollbottom - 1;
        curx = 0;
        break;

    case 'F':                  /* lines up, col=1 */
        if (escvalue1 == 0)
            escvalue1 = 1;
        hide_cursor();
        if ((cury -= escvalue1) < 0)
            cury = 0;
        curx = 0;
        break;

    case 'd':                  /* position cursor to row */
        if (escvalue1 > 0)
            escvalue1--;
        pos_yaxis(escvalue1);
        break;

    case '`':                  /* position cursor to col */
    case 'G':                  /* position cursor to col */
        if (escvalue1 > 0)
            escvalue1--;
        pos_xaxis(escvalue1);
        break;

    case 'e':                  /* move cursor down rows */
        if (escvalue1 > 0)
            escvalue1--;
        pos_yaxis(escvalue1 + cury);
        break;

    case 'a':                  /* move cursor right columns */
        if (escvalue1 > 0)
            escvalue1--;
        pos_xaxis(escvalue1 + curx);
        break;

    case 'm':                  /* Set graphics rendition */
        /*
         * may be more values, do just up to three here foreground colors run
         * from 30 to 37, background from 40 to 47
         */
        /*
         * SX-ELKS: every value in order, 0 too ("ESC[1;0;0m" is a reset,
         * which ELKS curses sends before each character). The colours are
         * kept here instead of asking the server for them each time.
         */
        for (y = 0; y < nsgr; y++)
            rendition(sgr[y]);
        nsgr = 0;
        escvalue1 = 0;
        escvalue2 = 0;
        escvalue3 = 0;
        gi.foreground = sh_fg;
        gi.background = sh_bg;
        break;

    case 's':                  /* save cursor position */
        savx = curx;
        savy = cury;
        break;

    case 'u':                  /* restore cursor position */
        curx = savx;
        cury = savy;
        break;

    case 'r':                  /* set scrolling region */
        /*
         * SX-Linux: lines count from 1, no numbers (ESC[r) is the whole
         * window, and never past it. ESC[r used to leave a region of no
         * lines, after which nothing showed any more.
         */
        if (escvalue1 > 0)
            escvalue1--;
        if (escvalue2 == 0 || escvalue2 > row)
            escvalue2 = row;
        if (escvalue1 < escvalue2) {
            scrolltop = escvalue1;
            scrollbottom = escvalue2;
            hide_cursor();
            curx = cury = 0;            /* as on every other terminal */
        }
        break;

    case 'h':                  /* enable private modes - e.g. wrap at end of line */
        if (escvalue1 == 7)
            wrap = 1;
        if (escvalue1 == 25)    /* SX-ELKS: the cursor on again */
            curon = 1;
        break;

    case 'l':                  /* disable private modes - e.g. wrap at end of line */
        if (escvalue1 == 7)
            wrap = 0;
        if (escvalue1 == 25) {  /* SX-ELKS: off until ESC[?25h */
            hide_cursor();
            curon = 0;
        }
        break;

    case 'n':                  /* DSR device status report */
#if ELKS
        strcpy(buf, "\033[");
        strcat(buf, itoa(cury + 1));
        strcat(buf, ";");
        strcat(buf, itoa(curx + 1));
        strcat(buf, "R");
#else
        sprintf(buf, "\033[%d;%dR", cury + 1, curx + 1);
#endif
        write(termfd, buf, strlen(buf));
        break;
    default:                   /* unknown escape sequence */
        break;
    }
    //GrError("end-C:%c,val1:%d,val2:%d,val3:%d,scflag:%d,curx:%d,cury:%d\n", c,escvalue1,escvalue2,escvalue3,semicolonflag,curx,cury);
}

/*
 * un-escaped character print routine
 */

void
esc0(unsigned char c)
{
#if SXLINUX
    /*
     * A character in the last column leaves the cursor there and the next
     * character wraps, as on a VT100 and the Linux console. Without it a
     * line exactly as wide as the window, then a newline, left a blank
     * line (top, less, ls -l).
     */
    if (c >= ' ' && c != 127) {
        if (wrapnext) {
            wrapnext = 0;
            sh_wr[cury] = col;
            curx = 0;
            if (++cury >= scrollbottom) {
                vscrollup(1);
                cury = scrollbottom - 1;
            }
        }
    } else if (c != 0 && c != 7) {
        /*
         * While a long command is typed, the shell ends a full row with a
         * CR and a newline, which arrive as CR CR LF. After a line of a
         * program just as wide as the window there is only one CR (two
         * for a DOS text file, but then the keys aren't read one by one).
         */
        if (c == 10 && wrapcr == 2 && curx == 0 && raw_input())
            sh_wr[cury] = col;
        wrapcr = c == 13 && (wrapnext || wrapcr) ? wrapcr + 1 : 0;
        wrapnext = 0;
    }
#endif
    switch (c) {
    case 0:
        /*
         * printing \000 on a terminal means "do nothing". But since we use
         * \000 as string terminator none of the characters that follow were
         * printed.
         * 
         * perl -e 'printf("a%ca", 0);'
         * 
         * said 'a' in a wterm, but should say 'aa'. This bug screwed up most
         * ncurses programs.
         */
        break;

    case 7:                    /* bell */
        if (visualbell) {
            /* w_setmode(win, M_INVERS); */
            /* w_pbox(win, 0, 0, winw, winh); */
            /* w_test(win, 0, 0); */
            /* w_pbox(win, 0, 0, winw, winh); */
        } else
            GrBell();
        break;

    case 8:                    /* backspace */
#if SXLINUX
        sflush();               /* or what follows goes after the text
                                 * before it instead of over it */
#endif
        hide_cursor();
        if (--curx < 0)
            curx = 0;
        pos_xaxis(curx);
        break;

    case 9:                    /* tab */
        {
            int     borg, i;

            borg = (((curx >> 3) + 1) << 3);
            if (borg >= col)
                borg = col - 1;
            borg = borg - curx;
            for (i = 0; i < borg; ++i)
                sadd(' ');
            if ((curx = ((curx >> 3) + 1) << 3) >= col)
                curx = col - 1;
            pos_xaxis(curx);
        }
        break;

    case 10:                   /* line feed */
        sflush();
        //have to scroll before moving cursor, so reduce and add again
        if (++cury >= scrollbottom) {
            cury--;
            vscrollup(1);
            cury++;
            cury = scrollbottom - 1;
        }
        pos_yaxis(cury);
        break;

    case 13:                   /* carriage return */
        sflush();
        curx = 0;
        pos_xaxis(curx);
        break;

    case 27:                   /* escape */
        sflush();
        semicolonflag = 0;
        escstate = 1;
        break;

    case 127:                  /* delete */
        break;

    default:                   /* any printable char */
        sadd(c);
        if (++curx >= col) {
            sflush();
#if SXLINUX
            curx = col - 1;
            if (wrap)
                wrapnext = 1;
            break;
#endif
            if (!wrap)
                curx = col - 1;
            else {
                curx = 0;
                if (++cury >= scrollbottom) {
                    vscrollup(1);
                    cury = scrollbottom - 1;    /* SX-ELKS: stay on screen */
                }
            }
        }
        break;
    }
}

void
printc(unsigned char c)
{
    switch (escstate) {
    case 0:
        esc0(c);
        break;

    case 1:
        sflush();
#if SXLINUX
        wrapnext = 0;           /* any escape sequence ends a pending wrap */
#endif
        esc1(c);
        break;

    case 2:
        sflush();
        esc2(c);
        break;

    case 3:
        sflush();
        esc3(c);
        break;

    case 4:
        sflush();
        esc4(c);
        break;

    case 5:
        sflush();
        esc5(c);
        break;

    case 10:
        sflush();
        esc100(c);
        break;

    default:
        escstate = 0;
        break;
    }
}

#if SXLINUX
/* ESC [ row ; column H at s: do it and return its length, or 0 if this is
 * not one, or not all of it is there */
static int
cursor_to(const unsigned char *s, int n)
{
    int     v[2], i = 2, k;

    if (n < 6 || s[1] != '[')
        return 0;
    for (k = 0; k < 2; k++) {
        if (i >= n || s[i] < '0' || s[i] > '9')
            return 0;
        v[k] = s[i++] - '0';
        if (i < n && s[i] >= '0' && s[i] <= '9')
            v[k] = v[k] * 10 + s[i++] - '0';
        if (i >= n || s[i++] != (k ? 'H' : ';'))
            return 0;
    }
    sflush();
    wrapnext = 0;
    pos_yaxis(v[0] ? v[0] - 1 : 0);
    pos_xaxis(v[1] ? v[1] - 1 : 0);
    return i;
}

/*
 * A piece of output. Runs of plain characters and cursor moves are nearly
 * all of what a full-screen program writes, and printc() takes them a
 * character at a time through the states of an escape sequence, which was
 * a third of the Terminal's work. All the rest still goes there, with the
 * character for the last column, which may wrap.
 */
static void
printn(const unsigned char *s, int n)
{
    int     k, m;

    while (n > 0) {
        if (escstate == 0 && !wrapnext && *s >= ' ' && *s != 127) {
            m = col - 1 - curx;
            if (m > n)
                m = n;
            for (k = 0; k < m && s[k] >= ' ' && s[k] != 127; k++)
                continue;
            if (k > 0) {
                if (sbufcnt + k > LINEBUF)
                    sflush();
                if (!sbufcnt) {
                    sbufx = curx;
                    sbufy = cury;
                }
                memcpy(sbuf + sbufcnt, s, k);
                sbufcnt += k;
                curx += k;
                s += k;
                n -= k;
                continue;
            }
        } else if (escstate == 0 && *s == 27 && (k = cursor_to(s, n)) > 0) {
            s += k;
            n -= k;
            continue;
        }
        printc(*s++);
        n--;
    }
}
#endif

void
init(void)
{
    curx = savx = 0;
    cury = savy = 0;
    wrap = 1;
    curon = 1;
    curvis = 0;
    escstate = 0;
}

/*
 * SX-ELKS: select text with the mouse (drag), and a right-click menu with
 * Copy and Paste. The clipboard is a file the Text Editor shares.
 * SX-Linux: Shift and the cursor keys select too, and the clipboard is the
 * one of all programs (clip.c in ../sxwin), with Ctrl+Shift+C and
 * Ctrl+Shift+V, since Ctrl+C stops a program. A selection shows inverted;
 * output to the terminal or any other key drops it.
 * The menu window is drawn with the real Gr calls, written as (GrText)
 * etc., so it doesn't go into the screen copy.
 */
#if !SXLINUX
#define CLIP_FILE "/tmp/clipboard"
#endif
static int sel_on, sel_drag;            /* a selection shows; being dragged */
static int sel_r0, sel_c0, sel_r1, sel_c1;      /* anchor and other end */
static GR_WINDOW_ID pmenu;              /* the right-click menu */
static GR_GC_ID pgc;
static int pm_sel = -1;
#if SXLINUX
#define PM_W    158
#else
#define PM_W    96
#endif
#define PM_IH   18
#if SXLINUX
enum { PM_CUT, PM_COPY, PM_PASTE, PM_N };
static const char *const pm_label[PM_N] = { "Cut", "Copy", "Paste" };
static const char *const pm_accel[PM_N] = {
    "Ctrl+Shift+X", "Ctrl+Shift+C", "Ctrl+Shift+V"
};
static int pm_on[PM_N];                 /* can it be done now */
#else
enum { PM_COPY, PM_PASTE, PM_N };
static const char *const pm_label[PM_N] = { "Copy", "Paste" };
#endif
#define PM_H    (PM_N * PM_IH + 6)
#define DRAG_EVENTS (GR_EVENT_MASK_BUTTON_DOWN | GR_EVENT_MASK_BUTTON_UP | \
        GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_KEY_DOWN | \
        GR_EVENT_MASK_FOCUS_IN | GR_EVENT_MASK_FOCUS_OUT | \
        GR_EVENT_MASK_UPDATE | GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_WHEEL)

/* the selection in reading order, end cell not included; 0 if empty */
static int
sel_order(int *r0, int *c0, int *r1, int *c1)
{
    if (!sel_on)
        return 0;
    if (sel_r0 < sel_r1 || (sel_r0 == sel_r1 && sel_c0 <= sel_c1)) {
        *r0 = sel_r0; *c0 = sel_c0; *r1 = sel_r1; *c1 = sel_c1;
    } else {
        *r0 = sel_r1; *c0 = sel_c1; *r1 = sel_r0; *c1 = sel_c0;
    }
    return !(*r0 == *r1 && *c0 == *c1);
}

/* invert the selected cells inside a pixel rectangle (again puts them back) */
static void
sel_invert_in(int x, int y, int w, int h)
{
    int     r0, c0, r1, c1, r, a, b, px, px2, py, py2;

    if (!sel_order(&r0, &c0, &r1, &c1))
        return;
    GrSetGCMode(gc1, GR_MODE_XOR);
    GrSetGCForeground(gc1, WHITE);
    for (r = r0; r <= r1; r++) {
        a = r == r0 ? c0 : 0;
        b = r == r1 ? c1 : col;
        px = a * fonw; px2 = b * fonw;
        py = r * fonh; py2 = py + fonh;
        if (px < x) px = x;
        if (px2 > x + w) px2 = x + w;
        if (py < y) py = y;
        if (py2 > y + h) py2 = y + h;
        if (px2 > px && py2 > py)
            GrFillRect(w1, gc1, px, py, px2 - px, py2 - py);
    }
    GrSetGCForeground(gc1, gi.foreground);
    GrSetGCMode(gc1, GR_MODE_COPY);
}

/*
 * After sh_expose: it paints whole cells, also those only partly in the
 * exposed rectangle, so invert the selection over the same whole cells.
 */
static void
sel_expose(int x, int y, int w, int h)
{
    int     r0 = y / fonh, r1 = (y + h + fonh - 1) / fonh;
    int     c0 = x / fonw, c1 = (x + w + fonw - 1) / fonw;

    sel_invert_in(c0 * fonw, r0 * fonh, (c1 - c0) * fonw, (r1 - r0) * fonh);
}

static void
sel_invert(void)
{
    sel_invert_in(0, 0, winw, winh);
}

/* drop the selection */
static void
sel_clear(void)
{
    if (sel_on) {
        hide_cursor();
        sel_invert();
        sel_on = 0;
    }
    sel_drag = 0;
}

/* the cell boundary nearest x, y */
static void
sel_pos(int x, int y, int *r, int *c)
{
    *r = y / fonh;
    *c = (x + fonw / 2) / fonw;
    if (y < 0) *r = 0;
    if (*r >= row) *r = row - 1;
    if (x < 0) *c = 0;
    if (*c > col) *c = col;
}

static void
sel_start(int x, int y)
{
    sel_clear();
    hide_cursor();
    sel_on = 1;
    sel_drag = 1;
    sel_pos(x, y, &sel_r0, &sel_c0);
    sel_r1 = sel_r0;
    sel_c1 = sel_c0;
    GrSelectEvents(w1, DRAG_EVENTS | GR_EVENT_MASK_MOUSE_MOTION);
}

static void
sel_move(int x, int y)
{
    int     r, c;

    sel_pos(x, y, &r, &c);
    if (r == sel_r1 && c == sel_c1)
        return;
    hide_cursor();
    sel_invert();               /* the old selection off, the new one on */
    sel_r1 = r;
    sel_c1 = c;
    sel_invert();
}

static void
sel_end(void)
{
    int     r0, c0, r1, c1;

    sel_drag = 0;
    GrSelectEvents(w1, DRAG_EVENTS);
    if (!sel_order(&r0, &c0, &r1, &c1))
        sel_on = 0;
}

#if SXLINUX
/* where the text of a row ends */
static int
sel_len(int r)
{
    unsigned char *ch = disp_chars(r);
    int     n = col, w = disp_wrap(r);

    while (n > 0 && ch[n - 1] == ' ')
        n--;
    return n > w ? n : w < col ? w : col;
}

/*
 * Shift with a cursor key, Home or End: select from the cursor, or go on
 * with what is selected. Left and Right go from line to line where the
 * text ends, as in the Text Editor. Returns 0 for any other key.
 */
static int
sel_key(int ch)
{
    int     r, c;

    if (ch != MWKEY_LEFT && ch != MWKEY_RIGHT && ch != MWKEY_UP &&
        ch != MWKEY_DOWN && ch != MWKEY_HOME && ch != MWKEY_END)
        return 0;
    if (sel_drag)
        return 1;
    hide_cursor();
    if (!sel_on) {
        sel_r0 = view ? row - 1 : cury;
        sel_c0 = view ? sel_len(row - 1) : curx;
        sel_r1 = sel_r0;
        sel_c1 = sel_c0;
        sel_on = 1;
    }
    r = sel_r1;
    c = sel_c1;
    switch (ch) {
    case MWKEY_LEFT:
        if (c > 0)
            c--;
        else if (r > 0) {
            r--;
            /* where a long line goes on is no place of its own */
            c = sel_len(r) - (disp_wrap(r) != 0);
        }
        break;
    case MWKEY_RIGHT:
        if (c < sel_len(r) && !(disp_wrap(r) && c + 1 == sel_len(r)))
            c++;
        else if (r < row - 1) {
            r++;
            c = 0;
        }
        break;
    case MWKEY_UP:
        if (r > 0)
            r--;
        else
            c = 0;
        break;
    case MWKEY_DOWN:
        if (r < row - 1)
            r++;
        else
            c = sel_len(r);
        break;
    case MWKEY_HOME:
        c = 0;
        break;
    case MWKEY_END:
        c = sel_len(r);
        break;
    }
    sel_invert();                       /* the old one off, the new one on */
    sel_r1 = r;
    sel_c1 = c;
    sel_invert();
    return 1;
}
#endif

/* write the selected text to the clipboard, spaces at line ends dropped */
static void
sel_copy(void)
{
    int     r0, c0, r1, c1, r, a, b;
#if !SXLINUX
    FILE   *f;
#endif

    if (!sel_order(&r0, &c0, &r1, &c1))
        return;
#if SXLINUX
    SxClipNew();
#else
    f = fopen(CLIP_FILE, "w");
    if (f == NULL)
        return;
#endif
    for (r = r0; r <= r1; r++) {
        a = r == r0 ? c0 : 0;
        unsigned char *ch = disp_chars(r);

        b = r == r1 ? c1 : col;
#if SXLINUX
        if (b > sel_len(r))
            b = sel_len(r);
        if (b > a)
            SxClipAdd(SX_CLIP_TEXT, ch + a, b - a);
        if (r != r1 && !disp_wrap(r))
            SxClipAdd(SX_CLIP_TEXT, "\n", 1);
    }
    SxClipDone();
#else
        while (b > a && ch[b - 1] == ' ')
            b--;
        if (b > a)
            fwrite(ch + a, 1, b - a, f);
        if (r != r1)
            fputc('\n', f);
    }
    fclose(f);
#endif
}

#if SXLINUX
/* does the program get each key at once, and shows what is typed itself: the
 * shell while a command is typed, vi, less. Not one that reads whole lines */
static int
raw_input(void)
{
    struct termios t;

    return tcgetattr(termfd, &t) == 0 && !(t.c_lflag & (ICANON | ECHO));
}

/* is the shell waiting for a command, with the line being typed? */
static int
at_shell(void)
{
    char    b[40], name[16];
    int     fd, n;
    pid_t   g;

    if (!raw_input() || (g = tcgetpgrp(termfd)) <= 0)
        return 0;
    snprintf(b, sizeof(b), "/proc/%d/comm", (int)g);
    if ((fd = open(b, O_RDONLY)) < 0)
        return 0;
    n = read(fd, name, sizeof(name) - 1);
    close(fd);
    name[n > 0 ? n : 0] = '\0';
    name[strcspn(name, "\n")] = '\0';
    return !strcmp(name, "sh") || !strcmp(name, "ash") || !strcmp(name, "bash");
}

/*
 * Is the selection in the command that is being typed? Then the shell can
 * take it out: its cursor has to go 'move' characters to the left (or, if
 * less than 0, to the right), then 'n' Backspaces. The Terminal doesn't
 * know where the prompt ends, but the shell does and stops there.
 */
static int
sel_typed(int *move, int *n)
{
    int     r0, c0, r1, c1, r;

    if (view || sel_drag || !sel_order(&r0, &c0, &r1, &c1))
        return 0;
    /* on the cursor's line, all rows of it */
    for (r = r0 < cury ? r0 : cury; r < r1 || r < cury; r++)
        if (sh_wr[r] != col)
            return 0;
    r = sel_len(r1);
    if (r1 == cury && r < curx)         /* spaces at the end */
        r = curx;
    if (c1 > r)
        c1 = r;
    *n = (r1 - r0) * col + c1 - c0;
    *move = (cury - r1) * col + curx - c1;
    return *n > 0 && at_shell();
}

/*
 * What is being pasted: the shell gets it a piece at a time while its
 * output is read, since the pty takes only so much. All at once lost the
 * rest of a long text. A key stops it.
 */
#define PASTE_MS        20      /* between two pieces */
#define PASTE_PIECE     510     /* a multiple of 3: see sel_delete */
static char *paste_buf;
static long paste_len, paste_at, paste_t;

static void
paste_stop(void)
{
    free(paste_buf);
    paste_buf = NULL;
}

static void
paste_feed(void)
{
    long    n = paste_len - paste_at;

    if (n > PASTE_PIECE)
        n = PASTE_PIECE;
    paste_t = ms_now();
    n = write(termfd, paste_buf + paste_at, n);
    if (n > 0)
        paste_at += n;
    if (paste_at >= paste_len || (n < 0 && errno != EAGAIN && errno != EINTR))
        paste_stop();
}

/* delete the selection from the command; 0 if it isn't in there */
static int
sel_delete(void)
{
    int     move, n, k, m;

    if (!sel_typed(&move, &n))
        return 0;
    sel_clear();
    paste_stop();
    m = move > 0 ? move : -move;
    if ((paste_buf = malloc(3 * m + n)) == NULL)
        return 1;
    for (k = 0; k < m; k++)
        memcpy(paste_buf + 3 * k, move > 0 ? "\033[D" : "\033[C", 3);
    memset(paste_buf + 3 * m, '\b', n);
    paste_len = 3 * m + n;
    paste_at = 0;
    paste_feed();
    return 1;
}

/* the files on the clipboard as words for the shell: their full names, in
 * quotes where they need it; NULL if there are none */
static char *
paste_files(void)
{
    static const char plain[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "0123456789/._-+,:@%=";
    int     fd = SxClipOpen(SX_CLIP_FILES);
    char    dir[512], name[512], path[1026], *out = NULL, *p;
    size_t  n = 0;
    FILE   *f, *o;

    if (fd < 0 || (f = fdopen(fd, "r")) == NULL)
        return NULL;
    o = open_memstream(&out, &n);
    if (o && fgets(dir, sizeof(dir), f) && fgets(dir, sizeof(dir), f)) {
        dir[strcspn(dir, "\n")] = '\0';
        while (fgets(name, sizeof(name), f)) {
            name[strcspn(name, "\n")] = '\0';
            snprintf(path, sizeof(path), "%s/%s", strcmp(dir, "/") ? dir : "", name);
            if (ftell(o) > 0)
                fputc(' ', o);
            if (path[strspn(path, plain)] == '\0') {
                fputs(path, o);
                continue;
            }
            fputc('\'', o);
            for (p = path; *p; p++)
                if (*p == '\'')
                    fputs("'\\''", o);
                else
                    fputc(*p, o);
            fputc('\'', o);
        }
    }
    fclose(f);
    if (o)
        fclose(o);
    return out;
}

/* type the clipboard into the terminal, line ends as Enter */
static void
clip_paste(void)
{
    long    i, k = 0;

    paste_stop();
    paste_buf = paste_files();
    if (!paste_buf)
        paste_buf = SxClipText(1024 * 1024L);
    if (!paste_buf)
        return;
    /* no control characters: an Esc or a Ctrl+D hidden in a text from
     * somewhere could do anything */
    for (i = 0; paste_buf[i]; i++) {
        unsigned char c = paste_buf[i];

        if (c == '\n')
            c = '\r';
        else if ((c < ' ' && c != '\t') || c == 127)
            continue;
        paste_buf[k++] = c;
    }
    paste_len = k;
    paste_at = 0;
    paste_feed();
}
#else
/* type the clipboard into the terminal, line ends as Enter */
static void
clip_paste(void)
{
    FILE   *f;
    int     ch;
    char    c;

    f = fopen(CLIP_FILE, "r");
    if (f == NULL)
        return;
    while ((ch = fgetc(f)) != EOF) {
        if (ch == '\n')
            ch = '\r';
        c = (char)ch;
        write(termfd, &c, 1);
    }
    fclose(f);
}
#endif

static void
pm_draw_item(int i)
{
    int     y = 3 + i * PM_IH;
#if SXLINUX
    int     on = pm_on[i];
#else
    int     r0, c0, r1, c1;
    int     on = (i == 0) ? sel_order(&r0, &c0, &r1, &c1) : 1;
#endif

#if SXLINUX
    (GrSetGCForeground)(pgc, i == pm_sel && on ? C_SEL : MWRGB(192, 192, 192));
    (GrFillRect)(pmenu, pgc, 3, y, PM_W - 6, PM_IH);
    (GrSetGCForeground)(pgc, !on ? MWRGB(128, 128, 128) :
                        i == pm_sel ? C_SELTEXT : MWRGB(0, 0, 0));
#else
    (GrSetGCForeground)(pgc, i == pm_sel && on ? MWRGB(0, 0, 128) : MWRGB(192, 192, 192));
    (GrFillRect)(pmenu, pgc, 3, y, PM_W - 6, PM_IH);
    (GrSetGCForeground)(pgc, !on ? MWRGB(128, 128, 128) :
                        i == pm_sel ? MWRGB(255, 255, 255) : MWRGB(0, 0, 0));
#endif
    (GrText)(pmenu, pgc, 18, y + 3, (void *)pm_label[i], strlen(pm_label[i]),
            GR_TFASCII | GR_TFTOP);
#if SXLINUX
    (GrText)(pmenu, pgc, 72, y + 3, (void *)pm_accel[i], strlen(pm_accel[i]),
            GR_TFASCII | GR_TFTOP);
#endif
}

static void
pm_draw(void)
{
    int     i;

    (GrSetGCForeground)(pgc, MWRGB(192, 192, 192));
    (GrFillRect)(pmenu, pgc, 0, 0, PM_W, PM_H);
    (GrSetGCForeground)(pgc, MWRGB(255, 255, 255));
    GrLine(pmenu, pgc, 1, 1, PM_W - 2, 1);
    GrLine(pmenu, pgc, 1, 1, 1, PM_H - 2);
    (GrSetGCForeground)(pgc, MWRGB(128, 128, 128));
    GrLine(pmenu, pgc, 1, PM_H - 2, PM_W - 2, PM_H - 2);
    GrLine(pmenu, pgc, PM_W - 2, 1, PM_W - 2, PM_H - 2);
    (GrSetGCForeground)(pgc, MWRGB(0, 0, 0));
    GrLine(pmenu, pgc, 0, PM_H - 1, PM_W - 1, PM_H - 1);
    GrLine(pmenu, pgc, PM_W - 1, 0, PM_W - 1, PM_H - 1);
    for (i = 0; i < PM_N; i++)
        pm_draw_item(i);
}

static void
pm_close(void)
{
    if (pmenu) {
        GrDestroyWindow(pmenu);
        pmenu = 0;
    }
}

static void
pm_open(int x, int y)
{
#if SXLINUX
    int     r0, c0, r1, c1;

#endif
    pm_close();
    if (!pgc) {
        pgc = GrNewGC();
        (GrSetGCUseBackground)(pgc, GR_FALSE);
    }
    if (x + PM_W > winw)
        x = winw - PM_W;
    if (y + PM_H > winh)
        y -= PM_H;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    pm_sel = -1;
#if SXLINUX
    pm_on[PM_CUT] = sel_typed(&r0, &c0);
    pm_on[PM_COPY] = sel_order(&r0, &c0, &r1, &c1);
    pm_on[PM_PASTE] = SxClipHas(SX_CLIP_TEXT) || SxClipHas(SX_CLIP_FILES);
#endif
    pmenu = GrNewWindow(w1, x, y, PM_W, PM_H, 0, MWRGB(192, 192, 192), 0);
    GrSelectEvents(pmenu, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
                   GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_MOTION);
    GrMapWindow(pmenu);
}

static int
pm_hit(int y)
{
    int     i = (y - 3) / PM_IH;

    return (y < 3 || i >= PM_N) ? -1 : i;
}

static void
pm_choose(int i)
{
    pm_close();
#if SXLINUX
    if (i < 0 || !pm_on[i])
        return;
    if (i == PM_CUT) {
        sel_copy();
        sel_delete();
        return;
    }
#endif
    if (i == PM_COPY)
        sel_copy();
    else if (i == PM_PASTE) {
        sel_clear();
        clip_paste();
    }
}

/* a mouse button went down in the terminal or its menu */
static void
mouse_down(GR_EVENT_BUTTON *e)
{
    if (pmenu && e->wid == pmenu) {
        pm_choose(pm_hit(e->y));
        return;
    }
    if (pmenu) {
        pm_close();
        return;
    }
    if (e->changebuttons & GR_BUTTON_R)
        pm_open(e->x, e->y);
    else if (e->changebuttons & GR_BUTTON_L)
        sel_start(e->x, e->y);
}

/*
 * SX-ELKS: the scroll bar right of the text shows where the view is in
 * the history; the arrows and the track repeat while held and the thumb
 * can be dragged. The mouse wheel scrolls three lines. A key or new
 * output goes back to the live screen. The bar is drawn with the real Gr
 * calls, written as (GrFillRect) etc., so it doesn't go into the screen
 * copy.
 */
#define SB_W        16
static GR_WINDOW_ID sbar;
static GR_GC_ID sgc;
static int sb_h;
static int sb_drag = -1;        /* dragging the thumb: where it was taken */
static int sb_rep;              /* an arrow or the track held: lines a step */
static int sb_rep_count;
#define SB_EVENTS   (GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN | \
                     GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_WHEEL)

static void
sb_thumb(int *ty, int *th)
{
    int     track = sb_h - 2 * SB_W;

    *th = 0;
    *ty = SB_W;
    if (hcount <= 0 || track < 8)
        return;
    *th = (long)track * row / (hcount + row);
    if (*th < 8)
        *th = 8;
    *ty = SB_W + (long)(track - *th) * (hcount - view) / hcount;
}

/*
 * SX-Linux: each pixel of the scroll bar is drawn once, in its final
 * colour. The server may paint the screen between two requests, so a
 * thumb drawn as a grey block and then its edges, or a track cleared and
 * then the thumb drawn on it, flickered (the thumb vanished) while the
 * wheel scrolled.
 */
static void
sb_raised(int x, int y, int w, int h)
{
    (GrSetGCForeground)(sgc, MWRGB(192, 192, 192));
    (GrFillRect)(sbar, sgc, x + 1, y + 1, w - 3, h - 3);
    (GrSetGCForeground)(sgc, MWRGB(255, 255, 255));
    GrLine(sbar, sgc, x, y, x + w - 2, y);
    GrLine(sbar, sgc, x, y, x, y + h - 2);
    (GrSetGCForeground)(sgc, MWRGB(0, 0, 0));
    GrLine(sbar, sgc, x, y + h - 1, x + w - 1, y + h - 1);
    GrLine(sbar, sgc, x + w - 1, y, x + w - 1, y + h - 1);
    (GrSetGCForeground)(sgc, MWRGB(128, 128, 128));
    GrLine(sbar, sgc, x + 1, y + h - 2, x + w - 2, y + h - 2);
    GrLine(sbar, sgc, x + w - 2, y + 1, x + w - 2, y + h - 2);
}

/* draw it; unless forced, only when the thumb has moved or changed size */
static void
sb_draw(int force)
{
    static int last_ty = -1, last_th = -1, last_on = -1;
    int     ty, th, k, c = SB_W / 2 - 1, bot = sb_h - SB_W;
    int     oty = last_ty, oth = last_th;

    if (!sbar || sb_h < 2 * SB_W)
        return;
    sb_thumb(&ty, &th);
    if (!force && ty == last_ty && th == last_th)
        return;
    last_ty = ty;
    last_th = th;
    /* the track around the thumb */
    (GrSetGCForeground)(sgc, MWRGB(224, 224, 224));
    if (!force && oth > 0 && th > 0 && last_on == (hcount != 0)) {
        /*
         * Only the thumb moved: the track where it was, then the thumb.
         * The whole track for each turn of the wheel was about a fifth
         * of a scroll's time on the laptop.
         */
        int     a = oty, b = oty + oth;

        if (a < ty)
            (GrFillRect)(sbar, sgc, 0, a, SB_W, (b < ty ? b : ty) - a);
        if (b > ty + th) {
            a = a > ty + th ? a : ty + th;
            (GrFillRect)(sbar, sgc, 0, a, SB_W, b - a);
        }
        sb_raised(0, ty, SB_W, th);
        return;
    }
    if (!th)
        (GrFillRect)(sbar, sgc, 0, SB_W, SB_W, bot - SB_W);
    else {
        if (ty > SB_W)
            (GrFillRect)(sbar, sgc, 0, SB_W, SB_W, ty - SB_W);
        if (ty + th < bot)
            (GrFillRect)(sbar, sgc, 0, ty + th, SB_W, bot - ty - th);
        sb_raised(0, ty, SB_W, th);
    }
    /* the arrows only change when the history starts */
    if (!force && last_on == (hcount != 0))
        return;
    last_on = hcount != 0;
    sb_raised(0, 0, SB_W, SB_W);
    sb_raised(0, bot, SB_W, SB_W);
    (GrSetGCForeground)(sgc, hcount ? MWRGB(0, 0, 0) : MWRGB(128, 128, 128));
    for (k = 0; k < 4; k++) {
        GrLine(sbar, sgc, c - k, 6 + k, c + k, 6 + k);
        GrLine(sbar, sgc, c - k, sb_h - 7 - k, c + k, sb_h - 7 - k);
    }
}

/* show the text 'v' lines back in the history (0: the live screen) */
static void
set_view(int v)
{
    int     d;

    if (v > hcount)
        v = hcount;
    if (v < 0)
        v = 0;
    if (v == view)
        return;
    pm_close();
    sel_clear();
    hide_cursor();
    d = v - view;
    view = v;
    cov_state = -1;
    if (term_covered())
        sh_expose(0, 0, winw, winh);
    else if (d > 0 && d < row) {     /* down by d rows, then the new top rows */
        (GrCopyArea)(w1, gc1, 0, d * fonh, winw, (row - d) * fonh,
                     w1, 0, 0, MWROP_COPY);
#if SXLINUX
        memmove(sh_sch[d], sh_sch[0], (row - d) * MAXCOL);
        memmove(sh_sat[d], sh_sat[0], (row - d) * MAXCOL);
#endif
        sh_expose(0, 0, winw, d * fonh);
    } else if (d < 0 && -d < row) {
        d = -d;
        (GrCopyArea)(w1, gc1, 0, 0, winw, (row - d) * fonh,
                     w1, 0, d * fonh, MWROP_COPY);
#if SXLINUX
        memmove(sh_sch[0], sh_sch[d], (row - d) * MAXCOL);
        memmove(sh_sat[0], sh_sat[d], (row - d) * MAXCOL);
#endif
        sh_expose(0, (row - d) * fonh, winw, d * fonh);
    } else
        sh_expose(0, 0, winw, winh);
#if SXLINUX
    if (!view)                  /* rows moved back may be out of date */
        sh_sync();
#endif
    sb_draw(0);
}

static void
sb_button_down(int y)
{
    int     ty, th;

    sb_rep_count = 0;
    sb_thumb(&ty, &th);
    if (y < SB_W)
        sb_rep = 1;
    else if (y >= sb_h - SB_W)
        sb_rep = -1;
    else if (th && y < ty)
        sb_rep = row - 1;
    else if (th && y >= ty + th)
        sb_rep = -(row - 1);
    else if (th) {
        sb_drag = y - ty;       /* motion events only while dragging */
        GrSelectEvents(sbar, SB_EVENTS | GR_EVENT_MASK_MOUSE_MOTION);
        return;
    } else
        return;
    set_view(view + sb_rep);
}

static void
sb_motion(int y)
{
    int     ty, th, track = sb_h - 2 * SB_W;

    sb_thumb(&ty, &th);
    if (hcount <= 0 || track - th <= 0)
        return;
    set_view(hcount - (int)((long)(y - sb_drag - SB_W) * hcount / (track - th)));
}

/* the window was resized or maximized: w x h pixels */
static void
term_resize(int w, int h)
{
    int     nc = (w - SB_W) / fonw, nr = h / fonh, k, r, c, keep;

    if (nc > MAXCOL) nc = MAXCOL;
    if (nr > MAXROW) nr = MAXROW;
    if (nc < 10) nc = 10;
    if (nr < 2) nr = 2;
    pm_close();
    sel_clear();
    hide_cursor();
    sflush();
    view = 0;
    keep = row;
    if (cury >= nr) {           /* fewer rows: the top ones go to the history */
        k = cury - nr + 1;
        for (r = 0; r < k; r++)
            hist_add(r);
        memmove(sh_ch[0], sh_ch[k], (MAXROW - k) * MAXCOL);
        memmove(sh_at[0], sh_at[k], (MAXROW - k) * MAXCOL);
#if SXLINUX
        memmove(sh_wr, sh_wr + k, MAXROW - k);
#endif
        cury -= k;
        keep -= k;
        savy -= k;
        if (savy < 0)
            savy = 0;
    }
    /* cells that weren't shown before start blank */
    for (r = 0; r < MAXROW; r++)
        for (c = 0; c < MAXCOL; c++)
            if (r >= keep || c >= col)
                sh_set(r, c, ' ', stdforeground, stdbackground);
#if SXLINUX
    memset(sh_wr + keep, 0, MAXROW - keep);
#endif
    if (nr > row && hcount > 0 && scrolltop == 0) {
        /* more rows: the newest history lines come back at the top */
        k = nr - row;
        if (k > hcount)
            k = hcount;
        memmove(sh_ch[k], sh_ch[0], (MAXROW - k) * MAXCOL);
        memmove(sh_at[k], sh_at[0], (MAXROW - k) * MAXCOL);
#if SXLINUX
        memmove(sh_wr + k, sh_wr, MAXROW - k);
#endif
        for (r = k - 1; r >= 0; r--) {
            int     last = (hfirst + hcount - 1) % HIST_LINES;

            for (c = 0; c < MAXCOL; c++)
                sh_set(r, c, c < hlen[last] ? hbuf[hoff[last] + c] : ' ',
                       stdforeground, stdbackground);
#if SXLINUX
            sh_wr[r] = hwrap[last];
#endif
            hhead = hoff[last];
            hcount--;
        }
        cury += k;
        savy += k;
    }
    if (scrollbottom >= row || scrollbottom > nr)
        scrollbottom = nr;
    if (scrolltop >= scrollbottom)
        scrolltop = 0;
    col = nc;
    row = nr;
    winw = col * fonw;
    winh = row * fonh;
    if (curx >= col)
        curx = col - 1;
    if (savx >= col)
        savx = col - 1;
#if SXLINUX
    set_winsize();              /* the kernel sends the shell SIGWINCH */
#endif
    sb_h = h;
    GrMoveWindow(sbar, w - SB_W, 0);
    GrResizeWindow(sbar, SB_W, sb_h);
    GrClearArea(w1, 0, 0, 0, 0, GR_TRUE);       /* the exposure paints it all */
    sb_draw(1);
}

/*
 * general code...
 */
void
term(void)
{
    long    in, l;
    GR_EVENT_KEYSTROKE *kp;
    int     bufflen;
    int     gotexpose = 0;
    GR_EVENT wevent;
    unsigned char buf[KBDBUF];

    if (startprogram) {
        usleep(1000);
        write(termfd, startprogram, strlen(startprogram));
        write(termfd, "\r", 1);
    }
    while (42) {
#if SXLINUX
        if (sh_held) {          /* more output first, if it comes soon */
            GrGetNextEventTimeout(&wevent, HOLD_MS);
            if (wevent.type != GR_EVENT_TYPE_FDINPUT)
                sh_release();
            if (wevent.type == GR_EVENT_TYPE_TIMEOUT)
                continue;
            goto got_event;
        }
#endif
#if SXLINUX
        if (paste_buf) {        /* the next piece, soon */
            if (ms_now() - paste_t >= PASTE_MS)
                paste_feed();
            GrGetNextEventTimeout(&wevent, PASTE_MS);
            if (wevent.type == GR_EVENT_TYPE_TIMEOUT)
                continue;
            goto got_event;
        }
#endif
        if (havefocus && !view)
            draw_cursor();

        if (sb_rep)             /* SX-ELKS: a scroll arrow held: repeat */
            GrGetNextEventTimeout(&wevent, sb_rep_count ? 60L : 350L);
        else
            GrGetNextEvent(&wevent);

#if SXLINUX
got_event:
#endif
        switch (wevent.type) {
        case GR_EVENT_TYPE_CLOSE_REQ:
            GrClose();
            exit(0);
            break;

        case GR_EVENT_TYPE_KEY_DOWN:
            /* deal with special keys */
            kp = (GR_EVENT_KEYSTROKE *) & wevent;
#if SXLINUX
            if ((kp->modifiers & MWKMOD_CTRL) && (kp->modifiers & MWKMOD_SHIFT) &&
                (kp->ch == 3 || kp->ch == 22 || kp->ch == 24)) {
                pm_close();
                if (kp->ch == 3) {      /* Ctrl+Shift+C */
                    sel_copy();
                } else if (kp->ch == 24) {      /* Ctrl+Shift+X */
                    int     m, n;

                    if (sel_typed(&m, &n)) {
                        sel_copy();
                        sel_delete();
                    }
                } else {                /* Ctrl+Shift+V */
                    sel_clear();
                    set_view(0);
                    clip_paste();
                }
                break;
            }
            if ((kp->modifiers & MWKMOD_SHIFT) &&
                !(kp->modifiers & (MWKMOD_CTRL | MWKMOD_ALT)) && sel_key(kp->ch)) {
                pm_close();
                break;
            }
            if ((kp->ch == MWKEY_DELETE || kp->ch == MWKEY_BACKSPACE ||
                 kp->ch == 127) && sel_delete()) {
                pm_close();
                break;
            }
            paste_stop();
#endif
            if (kp->ch & MWKEY_NONASCII_MASK)
                if (termtype == ANSI) {
                    bufflen = do_special_key_ansi(buf, kp->ch, kp->modifiers);
                } else {
                    bufflen = do_special_key(buf, kp->ch, kp->modifiers);
                }
            else {
                *buf = kp->ch & 0xff;
                bufflen = 1;
            }
            if (bufflen > 0) {
                pm_close();
                sel_clear();
                set_view(0);
                write(termfd, buf, bufflen);
            }
            break;

        case GR_EVENT_TYPE_FOCUS_IN:
            havefocus = GR_TRUE;
            break;

        case GR_EVENT_TYPE_BUTTON_DOWN:
            if (wevent.button.changebuttons &
                (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
                /* SX-ELKS: the wheel: three lines at a time */
                if (!pmenu && !sel_drag)
                    set_view(view + ((wevent.button.changebuttons &
                        GR_BUTTON_SCROLLUP) ? 3 : -3));
                break;
            }
            /* SX-ELKS: a click in the window makes it the active one */
            GrSetFocus(w1);
            if (wevent.button.wid == sbar) {
                pm_close();
                sb_button_down(wevent.button.y);
            } else
                mouse_down(&wevent.button);
            break;

        case GR_EVENT_TYPE_BUTTON_UP:
            sb_rep = 0;
            if (sb_drag >= 0) {
                sb_drag = -1;
                GrSelectEvents(sbar, SB_EVENTS);
            }
            if (sel_drag)
                sel_end();
            break;

        case GR_EVENT_TYPE_MOUSE_MOTION:
            if (pmenu && wevent.mouse.wid == pmenu) {
                int     i = pm_hit(wevent.mouse.y), old = pm_sel;

                if (i != old) {
                    pm_sel = i;
                    if (old >= 0)
                        pm_draw_item(old);
                    if (i >= 0)
                        pm_draw_item(i);
                }
            } else if (sel_drag && wevent.mouse.wid == w1)
                sel_move(wevent.mouse.x, wevent.mouse.y);
            else if (sb_drag >= 0 && wevent.mouse.wid == sbar)
                sb_motion(wevent.mouse.y);
            break;

        case GR_EVENT_TYPE_FOCUS_OUT:
            havefocus = GR_FALSE;
            hide_cursor();
            break;

        case GR_EVENT_TYPE_UPDATE:
            /*
             * if we get temporarily unmapped (moved), set cursor state off.
             */
            if (wevent.update.utype == GR_UPDATE_UNMAPTEMP)
                hide_cursor();
            /* SX-ELKS: resized or maximized by the window manager */
            if (wevent.update.wid == w1 && wevent.update.utype == GR_UPDATE_SIZE)
                term_resize(wevent.update.width, wevent.update.height);
            break;

        case GR_EVENT_TYPE_EXPOSURE:
            if (!gotexpose) {
                GrRegisterInput(termfd);
                gotexpose = GR_TRUE;
#if SXLINUX
                first_output();
#endif
            }
            if (pmenu && wevent.exposure.wid == pmenu) {
                pm_draw();
                break;
            }
            if (wevent.exposure.wid == sbar) {
                sb_draw(1);
                break;
            }
            /* SX-ELKS: paint back what was under a closed window */
            hide_cursor();
            sh_expose(wevent.exposure.x, wevent.exposure.y,
                      wevent.exposure.width, wevent.exposure.height);
            sel_expose(wevent.exposure.x, wevent.exposure.y,
                       wevent.exposure.width, wevent.exposure.height);
            break;

        case GR_EVENT_TYPE_FDINPUT:
            if (!gotexpose)
                break;          /* wait until mapped before reading */
            hide_cursor();
            if ((in = read(termfd, buf, sizeof(buf))) > 0) {
                sel_clear();
                set_view(0);
                cov_state = -1;
#if SXLINUX
                batch_scrolls = 0;
                sh_defer = 1;
                /*
                 * Whatever more is waiting goes into the same piece (up
                 * to 32 KB, so Ctrl+C still gets through a flood): fast
                 * output then jump-scrolls instead of moving the window
                 * once per line.
                 */
                sh_erased = 0;
                sh_since = 0;
                if (!sh_held)
                    sh_newframe();
                for (bufflen = 0;;) {
                    printn((unsigned char *)buf, in);
                    bufflen += in;
                    if (bufflen >= (batch_scrolls ? 32768 : 4096))
                        break;
                    if ((in = read(termfd, buf, sizeof(buf))) <= 0 &&
                        !more_output())
                        break;
                    if (in <= 0 && (in = read(termfd, buf, sizeof(buf))) <= 0)
                        break;
                }
#else
                for (l = 0; l < in; l++) {
                    printc(buf[l]);
                }
#endif
                sflush();
#if SXLINUX
                sh_defer = 0;
                if (bufflen >= HOLD_MIN && !batch_scrolls)
                    sh_held = 1;
                else
                    sh_release();
                batch_scrolls = 0;
#else
                if (sh_dirty) {         /* scrolled while covered */
                    sh_dirty = 0;
                    sh_expose(0, 0, winw, winh);
                }
                sb_draw(0);
#endif
            }
            break;
        case GR_EVENT_TYPE_TIMEOUT:
            if (sb_rep) {
                sb_rep_count++;
                set_view(view + sb_rep);
            }
            break;
        case GR_EVENT_TYPE_NONE:
            break;
        default:
            hide_cursor();
            break;
        }
    }
}

//handle vt52 keys here
int 
do_special_key(unsigned char *buffer, int key, int modifier)
{
    int     len;
    char   *str, locbuff[32];

    switch (key) {
    case MWKEY_LEFT:
        str = "\033D";
        len = 2;
        break;
    case MWKEY_RIGHT:
        str = "\033C";
        len = 2;
        break;
    case MWKEY_UP:
        if (scrolledFlag) {
            str = "";
            len = 0;
            scrolledFlag = 0;
        } else {
            str = "\033A";
            len = 2;
        }
        break;
    case MWKEY_DOWN:
        str = "\033B";
        len = 2;
        break;
    case MWKEY_KP0:
        str = "\033\077\160";
        len = 3;
        break;
    case MWKEY_KP1:
        str = "\033\077\161";
        len = 3;
        break;
    case MWKEY_KP2:
        str = "\033\077\162";
        len = 3;
        break;
    case MWKEY_KP3:
        str = "\033\077\163";
        len = 3;
        break;
    case MWKEY_KP4:
        str = "\033\077\164";
        len = 3;
        break;
    case MWKEY_KP5:
        str = "\033\077\165";
        len = 3;
        break;
    case MWKEY_KP6:
        str = "\033\077\166";
        len = 3;
        break;
    case MWKEY_KP7:
        str = "\033\077\167";
        len = 3;
        break;
    case MWKEY_KP8:
        str = "\033\077\170";
        len = 3;
        break;
    case MWKEY_KP9:
        str = "\033\077\161";
        len = 3;
        break;
    case MWKEY_KP_PERIOD:
        str = "\033\077\156";
        len = 3;
        break;
    case MWKEY_KP_ENTER:
        str = "\033\077\115";
        len = 3;
        break;
    case MWKEY_DELETE:
        str = "\033C\177";
        len = 3;
        break;
    case MWKEY_F1...MWKEY_F12:
        if (modifier & MWKMOD_LMETA) {
            /* we set background color */
            locbuff[0] = 033;
            locbuff[1] = 'c';
            locbuff[2] = (char)bgcolor[key - MWKEY_F1];
            locbuff[3] = '\0';
            str = locbuff;
            len = 3;
        } else if (modifier & MWKMOD_RMETA) {
            /* we set foreground color */
            locbuff[0] = 033;
            locbuff[1] = 'b';
            locbuff[2] = (char)fgcolor[key - MWKEY_F1];
            locbuff[3] = '\0';
            str = locbuff;
            len = 3;
        } else {
            switch (key) {
            case MWKEY_F1:
                str = "\033Y";
                len = 2;
                break;
            case MWKEY_F2:
                str = "\033P";
                len = 2;
                break;
            case MWKEY_F3:
                str = "\033Q";
                len = 2;
                break;
            case MWKEY_F4:
                str = "\033R";
                len = 2;
                break;
            case MWKEY_F5:
                str = "\033S";
                len = 2;
                break;
            case MWKEY_F6:
                str = "\033T";
                len = 2;
                break;
            case MWKEY_F7:
                str = "\033U";
                len = 2;
                break;
            case MWKEY_F8:
                str = "\033V";
                len = 2;
                break;
            case MWKEY_F9:
                str = "\033W";
                len = 2;
                break;
            case MWKEY_F10:
                str = "\033X";
                len = 2;
                break;
            }
        }
        /* fall thru */
    default:
        len = 0;
    }
    buffer[0] = '\0';
    if (len > 0)
        strcpy((char *)buffer, str);
    return len;
}

int 
do_special_key_ansi(unsigned char *buffer, int key, int modifier)
{
    int     len;
    char   *str, locbuff[32];

    switch (key) {
    case MWKEY_LEFT:
        str = "\033[D";
        len = 3;
        break;
    case MWKEY_RIGHT:
        str = "\033[C";
        len = 3;
        break;
    case MWKEY_UP:
        if (scrolledFlag) {
            str = "";
            len = 0;
            scrolledFlag = 0;
        } else {
            str = "\033[A";
            len = 3;
        }
        break;
    case MWKEY_DOWN:
        str = "\033[B";
        len = 3;
        break;
    case MWKEY_HOME:
        str = "\033[H";
        len = 3;
        break;
    case MWKEY_INSERT:
        str = "\033[2~";
        len = 4;
        break;
    case MWKEY_KP0:
        str = "\033Op";
        len = 3;
        break;
    case MWKEY_END:
        str = "\033[F";
        len = 3;
        break;
    case MWKEY_KP1:
        str = "\033Oq";
        len = 3;
        break;
    case MWKEY_KP2:
        str = "\033Or";
        len = 3;
        break;
    case MWKEY_PAGEDOWN:
        str = "\033[6~";
        len = 4;
        break;
    case MWKEY_KP3:
        str = "\033Os";
        len = 3;
        break;
    case MWKEY_KP4:
        str = "\033Ot";
        len = 3;
        break;
    case MWKEY_KP5:
        str = "\033Ou";
        len = 3;
        break;
    case MWKEY_KP6:
        str = "\033Ov";
        len = 3;
        break;
    case MWKEY_KP7:
        str = "\033Ow";
        len = 3;
        break;
    case MWKEY_KP8:
        str = "\033Ox";
        len = 3;
        break;
    case MWKEY_PAGEUP:
        str = "\033[5~";
        len = 4;
        break;
    case MWKEY_KP9:
        str = "\033Oy";
        len = 3;
        break;
        /*
         * case MWKEY_KP_PERIOD: str="\033On"; len=3; break;
         */
    case MWKEY_KP_ENTER:
        str = "\033OM";
        len = 3;
        break;
    case MWKEY_KP_PERIOD:
    case MWKEY_DELETE:
        str = "\033[3~";
        len = 4;
        break;
    case MWKEY_F1...MWKEY_F12:
        if (modifier & MWKMOD_LMETA) {
            /* we set background color */
            locbuff[0] = 033;
            locbuff[1] = 'c';
            locbuff[2] = (char)bgcolor[key - MWKEY_F1];
            locbuff[3] = '\0';
            str = locbuff;
            len = 3;
        } else if (modifier & MWKMOD_RMETA) {
            /* we set foreground color */
            locbuff[0] = 033;
            locbuff[1] = 'b';
            locbuff[2] = (char)fgcolor[key - MWKEY_F1];
            locbuff[3] = '\0';
            str = locbuff;
            len = 3;
        } else {
            switch (key) {
            case MWKEY_F1:
                str = "\033OP";
                len = 3;
                break;
            case MWKEY_F2:
                str = "\033OQ";
                len = 3;
                break;
            case MWKEY_F3:
                str = "\033OR";
                len = 3;
                break;
            case MWKEY_F4:
                str = "\033OS";
                len = 3;
                break;
            case MWKEY_F5:
                str = "\033[15~";
                len = 5;
                break;
            case MWKEY_F6:
                str = "\033[17~";
                //this is correct
                    len = 5;
                break;
            case MWKEY_F7:
                str = "\033[18~";
                len = 5;
                break;
            case MWKEY_F8:
                str = "\033[19~";
                len = 5;
                break;
            case MWKEY_F9:
                str = "\033[20~";
                len = 5;
                break;
            case MWKEY_F10:
                str = "\033[21~";
                len = 5;
                break;
            case MWKEY_F11:
                str = "\033[22~";
                len = 5;
                break;
            case MWKEY_F12:
                str = "\033[23~";
                len = 5;
                break;
            }
        }
        /* fall thru */
    default:
        len = 0;
    }
    buffer[0] = '\0';
    if (len > 0)
        strcpy((char *)buffer, str);
    return len;
}

void
usage(void)
{
    GrError("usage: nxterm [-v5] [command]]\n");
    exit(1);
}

static void *
mysignal(int signum, void *handler)
{
    struct sigaction sa, so;

    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(signum, &sa, &so);

    return so.sa_handler;
}

#if UNUSED
void
maximize(void)
{
    static short x0, y0, w, h, w_max, h_max;

    if (!isMaximized) {
        w_max = si.cols - wi.bordersize;
        h_max = si.rows - wi.bordersize;
        GrMoveWindow(w1, 0, 0);
        GrResizeWindow(w1, w_max, h_max);
        isMaximized = 1;
    } else {
        GrResizeWindow(w1, w, h);
        GrMoveWindow(w1, x0, y0);
        isMaximized = 0;
    }
}

#endif

static void
sigpipe(int sig)
{
    GrClose();
    kill(-pid, SIGHUP);
    _exit(sig);
}

static void
sigchild(int sig)
{
    GrClose();
    _exit(sig);
}

static void
sigquit(int sig)
{
    signal(sig, SIG_IGN);
    GrClose();
    kill(-pid, SIGHUP);
}

int 
main(int argc, char **argv)
{
    GR_CURSOR_ID c1;
    GR_BITMAP bitmap1fg[7];     /* mouse cursor */
    GR_BITMAP bitmap1bg[7];

    argv++;
    while (*argv && **argv == '-')
        switch (*(*argv + 1)) {
        case '5':
            termtype = VT52;
            argv++;
            break;

        case 'v':
            visualbell = 1;
            argv++;
            break;

        default:
            usage();
        }

    /*
     * now *argv either points to a program to start or is zero
     */
    if (*argv)
        startprogram = *argv++;

#if UNUSED
    char   *shell = NULL, *cptr;
    struct passwd *pw;
    char    thesh[128];
    pw = getpwuid(getuid());
    if (!shell)
        shell = getenv("SHELL=");
    if (!shell && pw)
        shell = pw->pw_shell;
    if (!shell)
        shell = "/bin/sh";

    if (!*argv) {
        /*
         * the '-' makes the shell think it is a login shell, we leave
         * argv[0] alone if it isn`t a shell (ie. the user specified the
         * program to run as an argument.
         */
        cptr = strrchr(shell, '/');
        sprintf(thesh, "-%s", cptr ? cptr + 1 : shell);
        *--argv = thesh;
    }
#endif

    load_look();
    if (GrOpen() < 0) {
        GrError("cannot open graphics\n");
        exit(1);
    }
    GrGetScreenInfo(&si);

    col = stdcol;
    row = stdrow;
#if SXLINUX
    theme_load();
    load_font();
    if (large_font)
        col = 76;
#endif
    scrolltop = 0;
    scrollbottom = row;

#if SXLINUX
    regFont = GrCreateFontEx(large_font ? "Fixed8x16" : GR_FONT_SYSTEM_FIXED,
                             0, 0, NULL);
#else
    regFont = GrCreateFontEx(GR_FONT_SYSTEM_FIXED, 0, 0, NULL);
#endif
    /* regFont = GrCreateFontEx(GR_FONT_OEM_FIXED, 0, 0, NULL); */
    /* boldFont = GrCreateFontEx(GR_FONT_SYSTEM_FIXED, 0, 0, NULL); */
    GrGetFontInfo(regFont, &fi);
    winw = col * fi.maxwidth;
    winh = row * fi.height;
    /* SX-ELKS: resizable, with a scroll bar for the history on the right */
    w1 = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, TITLE, GR_ROOT_WINDOW_ID, -1, -1,
                       winw + SB_W, winh, stdbackground);
    sb_h = winh;
    sbar = GrNewWindow(w1, winw, 0, SB_W, sb_h, 0, MWRGB(192, 192, 192), 0);
    sgc = GrNewGC();

    /* SX-ELKS: BUTTON_UP too, so a drag stays with the terminal */
    GrSelectEvents(w1, DRAG_EVENTS);
    GrSelectEvents(sbar, SB_EVENTS);
    GrMapWindow(sbar);
    GrMapWindow(w1);

    gc1 = GrNewGC();
    GrSetGCFont(gc1, regFont);

#define _ ((unsigned)0)         /* off bits */
#define X ((unsigned)1)         /* on bits */
#define MASK7(a, b, c, d, e, f, g)                                             \
  (((((((((((((a * 2) + b) * 2) + c) * 2) + d) * 2) + e) * 2) + f) * 2) + g) << 9)
    bitmap1fg[0] = MASK7(_, _, X, _, X, _, _);
    bitmap1fg[1] = MASK7(_, _, _, X, _, _, _);
    bitmap1fg[2] = MASK7(_, _, _, X, _, _, _);
    bitmap1fg[3] = MASK7(_, _, _, X, _, _, _);
    bitmap1fg[4] = MASK7(_, _, _, X, _, _, _);
    bitmap1fg[5] = MASK7(_, _, _, X, _, _, _);
    bitmap1fg[6] = MASK7(_, _, X, _, X, _, _);

    bitmap1bg[0] = MASK7(_, X, X, X, X, X, _);
    bitmap1bg[1] = MASK7(_, _, X, X, X, _, _);
    bitmap1bg[2] = MASK7(_, _, X, X, X, _, _);
    bitmap1bg[3] = MASK7(_, _, X, X, X, _, _);
    bitmap1bg[4] = MASK7(_, _, X, X, X, _, _);
    bitmap1bg[5] = MASK7(_, _, X, X, X, _, _);
    bitmap1bg[6] = MASK7(_, X, X, X, X, X, _);

    c1 = GrNewCursor(7, 7, 3, 3, stdforeground, stdbackground, bitmap1fg, bitmap1bg);
    GrSetWindowCursor(w1, c1);
    GrSetGCForeground(gc1, stdforeground);
    GrSetGCBackground(gc1, stdbackground);
    {
        int r, c;               /* SX-ELKS: the screen copy starts blank */
        for (r = 0; r < MAXROW; r++)
            for (c = 0; c < MAXCOL; c++)
                sh_set(r, c, ' ', stdforeground, stdbackground);
    }
    GrGetWindowInfo(w1, &wi);
    GrGetGCInfo(gc1, &gi);

#if UNIX && !ELKS
    /* set TERM and TERMCAP for vt52 only - default is ANSI or "linux" */
    if (termtype == VT52) {
        putenv(termtype_string);/* TERM=ngterm for Linux */

        /*
         * this one should enable us to get rid of an /etc/termcap entry for
         * both curses and ncurses, hopefully...
         */
        if (termcap_string[0]) {/* TERMCAP= string */
            sprintf(termcap_string + strlen(termcap_string), "li#%d:co#%d:", row, col);
            putenv(termcap_string);
        }
    }
    /*
     * in case program absolutely needs terminfo entry, these 'should'
     * transmit the screen size of correctly (at least xterm sets these and
     * everything seems to work correctly...). Unlike putenv(), setenv()
     * allocates also the given string not just a pointer.
     */
#if SXLINUX
    /* programs ask the pty for the size, which follows the window */
    if (termtype == ANSI)
        setenv("TERM", "ansi", 1);
    unsetenv("COLUMNS");
    unsetenv("LINES");
#else
    sprintf(sbuf, "%d", col);
    setenv("COLUMNS", sbuf, 1);
    sprintf(sbuf, "%d", row);
    setenv("LINES", sbuf, 1);
#endif
#endif

    /* create pty, SIGCHLD handler set afterwards in case of grantpt() called */
    termfd = term_init();       /* create pty */
    if (termfd < 0) {
        GrClose();
        exit(1);
    }
    mysignal(SIGTERM, sigquit);
    mysignal(SIGHUP, sigquit);
    mysignal(SIGQUIT, sigquit);
    mysignal(SIGPIPE, sigpipe);
    mysignal(SIGCHLD, sigchild);
    mysignal(SIGINT, SIG_IGN);
#ifdef SIGTTOU
    signal(SIGTTOU, SIG_IGN);   /* just in case we're started in the
                                 * background */
#endif

    init();
    term();
    return 0;
}

/*
 * pty create/open routines
 */
#if DOS_DJGPP
char   *nargv[2] = {"bash", NULL};

#else
char   *nargv[2] = {"/bin/sh", NULL};

#endif

#if ELKS
int 
term_init(void)
{
    int     tfd;
    pid_t   pid;
    int     n = 0;
    char    pty_name[12];

again:
    strcpy(pty_name, "/dev/ptyp");      /* master side (PTY) /dev/ptyp0 = 2,8 */
    strcat(pty_name, itoa(n));
    if ((tfd = open(pty_name, O_RDWR | O_NONBLOCK)) < 0) {
        if (errno == EBUSY && n++ < 3)
            goto again;
        GrError("Can't create %s\n", pty_name);
        return -1;
    }
    if ((pid = vfork()) == -1) {
        GrError("No processes\n");
        return -1;
    }
    if (!pid) {
        setsid();
        close(tfd);
        close(STDIN_FILENO);
        close(STDOUT_FILENO);
        pty_name[5] = 't';      /* slave side (TTY) /dev/ttyp0 = 4,8 */
        if ((tfd = open(pty_name, O_RDWR)) < 0) {
            GrError("Can't open %s\n", pty_name);
            return -1;
        }
        close(STDERR_FILENO);
        dup2(tfd, STDIN_FILENO);
        dup2(tfd, STDOUT_FILENO);
        dup2(tfd, STDERR_FILENO);
        execv(nargv[0], nargv);
        exit(1);
    }
    return tfd;
}

#elif defined(__FreeBSD__)

#include <libutil.h>
int 
term_init(void)
{
    int     master, slave;
    struct winsize winsz;

    winsz.ws_col = col;
    winsz.ws_row = row;
    if (openpty(&master, &slave, NULL, NULL, &winsz) < 0) {
        GrError("Can't create pty\n");
        return -1;
    }
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
    if (!fork()) {
#if UNUSED
        for (i = _NSIG; --i >= 0;)      /* SIG_IGN are not reset on exec() */
            signal(i, SIG_DFL);
        for (i = getdtablesize(); --i >= 3;)
            close(i);
#endif
        setsid();
        close(master);
        close(STDIN_FILENO);
        close(STDOUT_FILENO);
        close(STDERR_FILENO);
        dup2(slave, STDIN_FILENO);
        dup2(slave, STDOUT_FILENO);
        dup2(slave, STDERR_FILENO);
        if (slave > STDERR_FILENO)
            close(slave);
        execv(nargv[0], nargv);
        exit(1);
    }
    close(slave);
    return master;
}

#else                           /* Linux / UNIX98 */

/* new-style /dev/ptmx, /dev/pts/0 */
#if SXLINUX
static void
set_winsize(void)
{
    struct winsize ws;

    memset(&ws, 0, sizeof(ws));
    ws.ws_col = col;
    ws.ws_row = row;
    ws.ws_xpixel = col * fonw;
    ws.ws_ypixel = row * fonh;
    ioctl(termfd, TIOCSWINSZ, &ws);
}
#endif

int 
term_init(void)
{
    int     tfd;
#if !SXLINUX
    pid_t   pid;
#endif
    char    ptyname[50];

    tfd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (tfd < 0) {
        GrError("Can't create pty /dev/ptmx\n");
        return -1;
    }
    strcpy(ptyname, ptsname(tfd));

    signal(SIGCHLD, SIG_DFL);   /* required before grantpt() */
    grantpt(tfd);
    unlockpt(tfd);
#if SXLINUX
    termfd = tfd;               /* the shell starts with the right size */
    set_winsize();
#endif

    if ((pid = fork()) == -1) {
        GrError("No processes\n");
        return -1;
    }
    if (!pid) {
        close(STDIN_FILENO);
        close(STDOUT_FILENO);
        close(tfd);

        setsid();
        if ((tfd = open(ptyname, O_RDWR)) < 0) {
            GrError("Can't open %s\n", ptyname);
            exit(1);
        }
        close(STDERR_FILENO);
        dup2(tfd, STDIN_FILENO);
        dup2(tfd, STDOUT_FILENO);
        dup2(tfd, STDERR_FILENO);
        if (tfd > STDERR_FILENO)
            close(tfd);
#if SXLINUX
        /* a login shell, so /etc/profile sets the prompt and the folder */
        execl("/bin/sh", "-sh", (char *)NULL);
#else
        execv(nargv[0], nargv);
#endif
        exit(1);
    }
    return tfd;
}

#endif
