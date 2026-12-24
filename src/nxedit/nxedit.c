/*
 * NXEDIT - ELKS/Nano-X swap-backed text editor
 *
 * This version is designed for ELKS-class 16-bit systems using Nano-X.
 *
 * Contributors: Anton Andreev (@toncho11), Greg Haerr (@ghaerr)
 *
 * The editor keeps a small editable RAM cache. Dirty lines remain in RAM.
 * A dirty line is appended to the swap file only when:
 *
 *   1. the cache is full and that dirty slot must be reused,
 *   2. Ctrl-S saves the document,
 *   3. the editor quits,
 *   4. a structural edit such as split/merge needs stable line data.
 *
 * Normal typing, Backspace/Delete inside a line, cursor movement, redraw,
 * Home/End, and moving between cached lines do not write to disk.
 *
 * CONTROL VARIABLES / TUNING
 * --------------------------
 *   SWAP_COUNTER_TRIES  Retry count for FAT-safe per-instance swap file.
 *   MAX_LINES       Maximum logical lines.
 *   MAX_LINE_LEN    Maximum bytes in one logical line.
 *   CACHE_LINES     Editable RAM line cache. Increase this to reduce writes.
 *   TAB_WIDTH       Spaces inserted for Tab.
 *
 * HOW STORAGE WORKS
 * -----------------
 * line_table[] stores the latest flushed location of each logical line.
 * cache[] stores recently used lines and may contain dirty newer versions.
 *
 * If a cache line is dirty, it is newer than line_table[] and is authoritative.
 * When flushed, it is appended to a per-instance swap file and line_table[] is updated.
 *
 * Old swap blocks are never deleted, overwritten, compressed, or compacted.
 * They simply become unreachable. This is done to gain speed as we often
 * have enough disk space, but not enough RAM and CPU.
 *
 * BASIC CONTROLS
 * --------------
 *   Text keys       insert character
 *   Arrows          move cursor
 *   Home / End      line start / line end
 *   Page Up/Down    scroll
 *   Backspace       delete left, or merge with previous line at column zero
 *   Delete          delete under cursor, or merge next line at EOL
 *   Enter           split line
 *   Tab             insert spaces
 *   Ctrl-S          save
 *   Ctrl-X/C/V      cut, copy, paste (SX-ELKS; drag the mouse to select,
 *                   right-click for a menu; the clipboard is /tmp/clipboard,
 *                   on SX-Linux the one of all programs)
 *   Ctrl-Z, Ctrl-Y  undo, redo (SX-Linux; undo.c)
 *   Escape          quit
 *
 * SX-ELKS: lines longer than the window scroll sideways. The view follows
 * the cursor in jumps of HSTEP columns, and the scroll bar at the bottom
 * moves it with the mouse.
 *
 * SX-Linux: Edit > Word Wrap shows long lines on several rows instead,
 * broken after a space where there is one (wrap_split). The file is not
 * changed. The window starts at line scroll_y / LINE_HEIGHT and, in that
 * line, at row scroll_row. The scroll bar counts lines and parts of them
 * (sb_numbers); everything else works in rows. Ctrl+W; the choice
 * is kept in /etc/sxedit.wrap ("on" or "off").
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>

#if SXLINUX
#define MWINCLUDECOLORS         /* BLACK, WHITE, ... from nano-X.h */
#endif
#include <nano-X.h>

/* ---------- user-tunable limits ---------- */

#define SWAP_COUNTER_TRIES 10
#if SXLINUX
/* SX-Linux has megabytes to spare: longer files, fewer swap writes */
#define MAX_LINES       16000
#define CACHE_LINES     64
#else
#define MAX_LINES       512
#define CACHE_LINES     8
#endif
#if SXLINUX
/* config files: long lines, and tabs at every 8th column as everywhere */
#define MAX_LINE_LEN    1000
#define TAB_WIDTH       8
#else
#define MAX_LINE_LEN    240
#define TAB_WIDTH       5
#endif

#define TITLE           "Text Editor"
#define COLS            80
#define LINES           25

#define FGCOLOR         BLACK
#define BGCOLOR         WHITE

#define LEFT_MARGIN     6
#define TOP_MARGIN      14

#define BLOCK_MAGIC     0xBA57U
#define BLOCK_VALID     0x0001U

/* ---------- compatibility fallbacks ---------- */

#ifndef MWKEY_ESCAPE
#define MWKEY_ESCAPE    27
#endif
#ifndef MWKEY_ENTER
#define MWKEY_ENTER     13
#endif
#ifndef MWKEY_BACKSPACE
#define MWKEY_BACKSPACE 8
#endif
#ifndef MWKEY_TAB
#define MWKEY_TAB       9
#endif
#ifndef MWKEY_DELETE
#define MWKEY_DELETE    127
#endif

#ifndef MWKMOD_CTRL
#define MWKMOD_CTRL     0x0004
#endif

/* ---------- internal key codes ---------- */

#define K_NONE      0
#define K_TEXT      1
#define K_ESC       2
#define K_LEFT      3
#define K_RIGHT     4
#define K_UP        5
#define K_DOWN      6
#define K_HOME      7
#define K_END       8
#define K_PGUP      9
#define K_PGDN      10
#define K_BS        11
#define K_DEL       12
#define K_ENTER     13
#define K_TAB       14
#define K_SAVE      15
#define K_NEW       16
#define K_OPEN      17
#define K_CUT       18
#define K_COPY      19
#define K_PASTE     20
#define K_SELALL    21
#define K_UNDO      22
#define K_REDO      23

/* ---------- repaint actions ---------- */

#define PAINT_NONE       0
#define PAINT_CURSOR     1
#define PAINT_LINE_TAIL  2
#define PAINT_FROM_LINE  3
#define PAINT_FULL       4
#define PAINT_STATUS     5

/* ---------- cursor repaint policy ---------- */

/*
 * Cursor movement uses the default small repair path only:
 * erase the old vertical cursor line with BGCOLOR, then retype the
 * single character at the old cursor column, without clearing a rectangle.
 */

typedef struct {
    int mode;
    unsigned short line;
    unsigned short col;
} PaintAction;

/* ---------- swap structures ---------- */

typedef unsigned long disk_off_t;

typedef struct {
    unsigned short magic;
    unsigned short len;
    unsigned short flags;
    unsigned short gen;
} BlockHeader;

typedef struct {
    disk_off_t off;
    unsigned short len;
    unsigned short gen;
    unsigned char valid;
#if SXLINUX
    unsigned char tabs;     /* the line had tabs: Save puts them back */
#endif
} LineRef;

typedef struct {
    unsigned short line_no;
    unsigned short gen;
    unsigned char valid;
    char text[MAX_LINE_LEN + 1];
} LineCache;

/* ---------- globals kept deliberately small ---------- */

static int WIN_W, WIN_H;
static int CHAR_WIDTH, LINE_HEIGHT;
#if SXLINUX
static int text_ascent;         /* pixels above a row's baseline */
/* the top of the row with its baseline at y; LINE_HEIGHT from there is
 * the whole row, with the tails of g, j and y, and nothing of the next */
#define ROW_TOP(y)  ((y) - text_ascent)
#else
#define ROW_TOP(y)  ((y) - LINE_HEIGHT + 1)
#endif

static LineRef line_table[MAX_LINES];
static LineCache cache[CACHE_LINES];

static char current_file[128];
static char editbuf[MAX_LINE_LEN + 1];
static char scratch[MAX_LINE_LEN + 1];

static unsigned short line_count = 1;
static unsigned short edit_line = 0;
static unsigned short edit_len = 0;
static unsigned char edit_dirty = 0;

static unsigned short cx = 0;
static unsigned short cy = 0;
static int scroll_y = 0;
static int scroll_row;          /* SX-Linux: with word wrap, how many rows of
                                 * the window's first line are above it */
/* SX-ELKS: the first column shown (lines longer than the window scroll
   sideways), the one the text was last drawn with, and the longest line
   seen on screen (for the bottom scroll bar) */
static int scroll_x = 0;
static int wrap_on;             /* SX-Linux: Edit > Word Wrap */
static int drawn_x = 0;
static int long_len = 0;
#define COL_X(c)    (LEFT_MARGIN + ((int)(c) - scroll_x) * CHAR_WIDTH)
#define HSTEP       8           /* columns per arrow click; edges jump this much */

static int swap_fd = -1;
static char swap_path[32];
#if SXLINUX
/*
 * SX-Linux: /tmp is memory, 2 MB for all programs together, and Undo
 * needs the old text of the lines too. So /tmp gets the first SWAP_TMP
 * bytes, and what comes after that goes to a file on the card (or all of
 * it, while /tmp is full). ON_CARD in a line's place says which file.
 */
#define SWAP_TMP    (512L * 1024)
#define ON_CARD     0x80000000UL
static int card_fd = -1;
#endif

static GR_WINDOW_ID win;
static GR_GC_ID gc;

static PaintAction paint_action;

/*
 * SX-ELKS: a selection runs from (sel_line, sel_col) to the cursor.
 * Mouse drag or Edit > Select All make one; Cut, Copy and Paste use the
 * clipboard: on SX-Linux the one all programs share (clip.c in ../sxwin),
 * on SX-ELKS a file that the Terminal reads and writes too.
 */
#if !SXLINUX
#define CLIP_FILE       "/tmp/clipboard"
#endif
#if SXLINUX
/* the colour scheme's selection and title bar colours */
#include "../sxdesk/sxtheme.h"
#else
#define C_SEL           GR_RGB(0, 0, 128)
#define C_SELTEXT       GR_RGB(255, 255, 255)
#define C_CAP           GR_RGB(0, 0, 128)
#define C_CAPTEXT       GR_RGB(255, 255, 255)
#endif
static unsigned char sel_on;
static unsigned short sel_line, sel_col;
static unsigned char dragging;
static unsigned char doc_dirty;
#if SXLINUX
/*
 * SX-Linux, for config files: the editor works in spaces, so a file's
 * tabs become spaces at the next 8th column when it opens, and each
 * line that had one is marked; Save turns the spaces that end at a tab
 * stop on those lines back into tabs (Makefiles and fstab keep theirs).
 * Tab typed in a file that has tabs marks its line too. A file whose
 * lines end in CR LF is saved that way. A line longer than MAX_LINE_LEN
 * is cut when it opens, and so is a file of more than MAX_LINES, so Save
 * then refuses to write over the file.
 */
static unsigned char doc_tabs, doc_crlf, doc_cut;
#define CUT_LINE    1
#define CUT_END     2
/* Edit > Markdown Preview (mdview.c) */
static int md_on, md_first;
static void md_draw(void);
static void md_set(int on);
static void md_layout(void);
#endif

/* ---------- small utilities ---------- */

static unsigned short c_strlen_u(const char *s)
{
    unsigned short n;

    n = 0;
    while (s[n] != '\0' && n < MAX_LINE_LEN) {
        n++;
    }
    return n;
}

static void cache_invalidate_all(void)
{
    unsigned short i;

    for (i = 0; i < CACHE_LINES; i++) {
        cache[i].valid = 0;
    }
}

static void line_set_empty(unsigned short n)
{
    line_table[n].off = 0L;
    line_table[n].len = 0;
    line_table[n].gen = 0;
    line_table[n].valid = 1;
#if SXLINUX
    line_table[n].tabs = 0;
#endif
}

static void paint_set(int mode, unsigned short line, unsigned short col)
{
    paint_action.mode = mode;
    paint_action.line = line;
    paint_action.col = col;
}

/* ---------- append-only swap file ---------- */

static int swap_open_file(void)
{
    unsigned short attempt;
    unsigned int pid_part;

    swap_path[0] = '\0';
    pid_part = (unsigned int)(getpid() % 100000);

    for (attempt = 0; attempt < SWAP_COUNTER_TRIES; attempt++) {
        sprintf(swap_path, "/tmp/NX%05u%c.SWP",
                pid_part, (char)('0' + attempt));

        swap_fd = open(swap_path,
                       O_RDWR | O_CREAT | O_EXCL | O_TRUNC,
                       0600);
        if (swap_fd >= 0) {
            return 0;
        }
    }

    swap_path[0] = '\0';
    return -1;
}

static void swap_close_file(void)
{
    if (swap_fd >= 0) {
        close(swap_fd);
        swap_fd = -1;
    }

    if (swap_path[0] != '\0') {
        unlink(swap_path);
        swap_path[0] = '\0';
    }
}

#if SXLINUX
/* the file on the card; it has no name, so nothing is left of it even
 * after a power cut */
static int card_open(void)
{
    char name[] = "/var/tmp/NXXXXXXX";

    if (card_fd < 0 && (card_fd = mkstemp(name)) >= 0) {
        unlink(name);
        fcntl(card_fd, F_SETFD, FD_CLOEXEC);
    }
    return card_fd;
}

static int swap_append_line(const char *buf, unsigned short len,
                            unsigned short gen, disk_off_t *out_off)
{
    static char block[sizeof(BlockHeader) + MAX_LINE_LEN];
    BlockHeader h;
    long pos;
    int n, card;

    if (len > MAX_LINE_LEN) {
        len = MAX_LINE_LEN;
    }
    h.magic = BLOCK_MAGIC;
    h.len = len;
    h.flags = BLOCK_VALID;
    h.gen = gen;
    memcpy(block, &h, sizeof(h));
    memcpy(block + sizeof(h), buf, len);
    n = sizeof(h) + len;

    for (card = 0; card < 2; card++) {
        int fd = card ? card_open() : swap_fd;

        pos = fd < 0 ? -1 : lseek(fd, 0L, SEEK_END);
        if (pos < 0 || (!card && pos + n > SWAP_TMP)) {
            continue;
        }
        if (write(fd, block, n) == n) {
            *out_off = (disk_off_t)pos | (card ? ON_CARD : 0);
            return 0;
        }
        ftruncate(fd, pos);     /* full: not half a line */
    }
    return -1;
}

/* another document: nothing needs the old text any more */
static void swap_empty(void)
{
    ftruncate(swap_fd, 0);
    if (card_fd >= 0) {
        close(card_fd);
        card_fd = -1;
    }
}
#else
static int swap_append_line(const char *buf, unsigned short len,
                            unsigned short gen, disk_off_t *out_off)
{
    BlockHeader h;
    long pos;
    int wr;

    if (swap_fd < 0) {
        return -1;
    }

    if (len > MAX_LINE_LEN) {
        len = MAX_LINE_LEN;
    }

    pos = lseek(swap_fd, 0L, SEEK_END);
    if (pos < 0L) {
        return -1;
    }

    h.magic = BLOCK_MAGIC;
    h.len = len;
    h.flags = BLOCK_VALID;
    h.gen = gen;

    wr = write(swap_fd, (char *)&h, sizeof(h));
    if (wr != (int)sizeof(h)) {
        return -1;
    }

    if (len != 0) {
        wr = write(swap_fd, buf, len);
        if (wr != (int)len) {
            return -1;
        }
    }

    *out_off = (disk_off_t)pos;
    return 0;
}
#endif

static int swap_read_line(disk_off_t off, char *buf, unsigned short maxlen)
{
    BlockHeader h;
    unsigned short n;
    int rd, fd = swap_fd;

#if SXLINUX
    if (off & ON_CARD) {
        fd = card_fd;
        off &= ~ON_CARD;
    }
#endif
    if (fd < 0 || maxlen == 0) {
        return -1;
    }

    if (lseek(fd, (long)off, SEEK_SET) < 0L) {
        return -1;
    }

    rd = read(fd, (char *)&h, sizeof(h));
    if (rd != (int)sizeof(h)) {
        return -1;
    }

    if (h.magic != BLOCK_MAGIC) {
        return -1;
    }

    n = h.len;
    if (n >= maxlen) {
        n = maxlen - 1;
    }

    if (n != 0) {
        rd = read(fd, buf, n);
        if (rd != (int)n) {
            return -1;
        }
    }

    buf[n] = '\0';
    return (int)n;
}

static int line_write_new(unsigned short n, const char *buf, unsigned short len)
{
    disk_off_t off;
    unsigned short gen;

    if (n >= MAX_LINES) {
        return -1;
    }

    gen = line_table[n].gen + 1;

    if (swap_append_line(buf, len, gen, &off) < 0) {
        return -1;
    }

    line_table[n].off = off;
    line_table[n].len = len;
    line_table[n].gen = gen;
    line_table[n].valid = 1;

    cache_invalidate_all();
    return 0;
}

static int line_read(unsigned short n, char *buf, unsigned short maxlen)
{
    if (n >= line_count || !line_table[n].valid) {
        if (maxlen != 0) {
            buf[0] = '\0';
        }
        return 0;
    }

    if (line_table[n].len == 0) {
        if (maxlen != 0) {
            buf[0] = '\0';
        }
        return 0;
    }

    return swap_read_line(line_table[n].off, buf, maxlen);
}

/* ---------- edit buffer ---------- */

static int flush_edit_line(void)
{
    if (!edit_dirty) {
        return 0;
    }

    editbuf[edit_len] = '\0';
    if (line_write_new(edit_line, editbuf, edit_len) < 0) {
        return -1;
    }

    edit_dirty = 0;
    return 0;
}

static int load_edit_line(unsigned short n)
{
    int r;

    if (n >= line_count) {
        return -1;
    }

    if (flush_edit_line() < 0) {
        return -1;
    }

    r = line_read(n, editbuf, sizeof(editbuf));
    if (r < 0) {
        editbuf[0] = '\0';
        edit_len = 0;
    } else {
        edit_len = (unsigned short)r;
    }

    edit_line = n;
    edit_dirty = 0;

    if (cx > edit_len) {
        cx = edit_len;
    }

    return 0;
}

static void ensure_edit_current(void)
{
    if (edit_line != cy) {
        load_edit_line(cy);
    }
}

static char *cache_get_line(unsigned short n)
{
    unsigned short i;
    unsigned short slot;

    if (n == edit_line) {
        return editbuf;
    }

    for (i = 0; i < CACHE_LINES; i++) {
        if (cache[i].valid &&
            cache[i].line_no == n &&
            cache[i].gen == line_table[n].gen) {
            return cache[i].text;
        }
    }

    slot = n % CACHE_LINES;
    cache[slot].line_no = n;
    cache[slot].gen = line_table[n].gen;
    cache[slot].valid = 1;

    if (line_read(n, cache[slot].text, sizeof(cache[slot].text)) < 0) {
        cache[slot].text[0] = '\0';
    }

    return cache[slot].text;
}

#if SXLINUX
#include "undo.c"
#endif

/* ---------- document loading/saving ---------- */

static void doc_new_empty(void)
{
#if SXLINUX
    undo_clear(0);
    swap_empty();
    doc_tabs = doc_crlf = doc_cut = 0;
#endif
    sel_on = 0;
    line_count = 1;
    line_set_empty(0);
    edit_line = 0;
    edit_len = 0;
    edit_dirty = 0;
    editbuf[0] = '\0';
    cx = 0;
    cy = 0;
    cache_invalidate_all();

    line_write_new(0, "", 0);
    load_edit_line(0);
}

static void load_file(const char *name)
{
    FILE *f;
    char inbuf[MAX_LINE_LEN + 8];
    unsigned short len;
    char *p;

    if (name != current_file) {
        strncpy(current_file, name, sizeof(current_file) - 1);
        current_file[sizeof(current_file) - 1] = '\0';
    }

    /* SX-ELKS: forget the previous document (File > Open) */
    sel_on = 0;
#if SXLINUX
    md_on = 0;
#endif
    edit_dirty = 0;
    cache_invalidate_all();
    cx = 0;
    cy = 0;

    f = fopen(name, "r");
    if (f == NULL) {
        doc_new_empty();
        return;
    }

    line_count = 0;
#if SXLINUX
    undo_clear(0);
    swap_empty();
    doc_tabs = doc_crlf = doc_cut = 0;
#endif

    while (line_count < MAX_LINES && fgets(inbuf, sizeof(inbuf), f) != NULL) {
#if SXLINUX
        int had_tab = 0;
#endif
        p = inbuf;
        len = 0;

        while (*p != '\0' && *p != '\n' && *p != '\r' && len < MAX_LINE_LEN) {
            if (*p == '\t') {
                unsigned short k;
#if SXLINUX
                had_tab = 1;    /* to the next tab stop */
                for (k = len % TAB_WIDTH; k < TAB_WIDTH && len < MAX_LINE_LEN; k++) {
#else
                for (k = 0; k < TAB_WIDTH && len < MAX_LINE_LEN; k++) {
#endif
                    scratch[len++] = ' ';
                }
            } else {
                scratch[len++] = *p;
            }
            p++;
        }
#if SXLINUX
        if (*p == '\r') {
            doc_crlf = 1;
        } else if (*p != '\n' && *p != '\0') {
            doc_cut |= CUT_LINE;        /* too long: */
        }
        if (!strchr(p, '\n') && !feof(f)) {
            int ch;             /* skip the rest of it, it isn't a new line */

            doc_cut |= CUT_LINE;
            while ((ch = fgetc(f)) != EOF && ch != '\n')
                ;
        }
#endif

        scratch[len] = '\0';
        line_set_empty(line_count);
#if SXLINUX
        if (line_write_new(line_count, scratch, len) < 0) {
            doc_cut |= CUT_END;         /* no room for the rest */
            break;
        }
#else
        line_write_new(line_count, scratch, len);
#endif
#if SXLINUX
        line_table[line_count].tabs = had_tab;
        doc_tabs |= had_tab;
#endif
        line_count++;
    }

#if SXLINUX
    if (line_count == MAX_LINES && fgetc(f) != EOF) {
        doc_cut |= CUT_END;
    }
#endif
    fclose(f);

    if (line_count == 0) {
        doc_new_empty();
    } else {
        cx = 0;
        cy = 0;
        edit_line = 0;
        edit_dirty = 0;
        load_edit_line(0);
    }
}

#if SXLINUX
/* write s with the spaces that end at a tab stop (two or more) as tabs */
static void put_tabbed(const char *s, FILE *f)
{
    int col = 0, sp = 0;

    for (; *s; s++, col++) {
        if (*s == ' ') {
            sp++;
            if ((col + 1) % TAB_WIDTH == 0) {
                if (sp > 1) {
                    fputc('\t', f);
                } else {
                    fputc(' ', f);
                }
                sp = 0;
            }
            continue;
        }
        for (; sp; sp--) {
            fputc(' ', f);
        }
        fputc(*s, f);
    }
    for (; sp; sp--) {
        fputc(' ', f);
    }
}
#endif

static int save_file(void)
{
    FILE *f;
    unsigned short i;
    char *s;

    if (current_file[0] == '\0') {
        return -1;
    }
#if SXLINUX
    if (doc_cut) {
        return -2;      /* the caller says why */
    }
#endif

    if (flush_edit_line() < 0) {
        return -1;
    }

    f = fopen(current_file, "w");
    if (f == NULL) {
        return -1;
    }

    for (i = 0; i < line_count; i++) {
        if (i == edit_line) {
            s = editbuf;
        } else {
            if (line_read(i, scratch, sizeof(scratch)) < 0) {
                scratch[0] = '\0';
            }
            s = scratch;
        }

#if SXLINUX
        if (line_table[i].tabs) {
            put_tabbed(s, f);
        } else {
            fputs(s, f);
        }
        if (doc_crlf) {
            fputc('\r', f);
        }
#else
        fputs(s, f);
#endif
        fputc('\n', f);
    }

#if SXLINUX
    /* a full disk must not pass for a saved file */
    if (ferror(f) | fclose(f)) {
        return -1;
    }
#else
    fclose(f);
#endif
#if SXLINUX
    undo_mark_saved();
#endif
    return 0;
}

static void message_box(const char *msg);
static int save_rc;

/* why a Save didn't work */
static void save_failed(void)
{
#if SXLINUX
    if (save_rc == -2 && (doc_cut & CUT_END)) {
        message_box("The file is too long: only the start of it\n"
                    "is open here, so it isn't saved over.\n"
                    "Use Save As to save it under another name.");
        return;
    }
    if (save_rc == -2) {
        message_box("Lines over 1000 characters were cut when\n"
                    "this file opened, so it isn't saved over.\n"
                    "Use Save As to save it under another name.");
        return;
    }
#endif
    message_box("Could not save the file.");
}

/* ---------- editing operations ---------- */

static void insert_char(int ch)
{
    unsigned short i;

    ensure_edit_current();

    if (edit_len >= MAX_LINE_LEN) {
        return;
    }

    if (cx > edit_len) {
        cx = edit_len;
    }

    for (i = edit_len; i > cx; i--) {
        editbuf[i] = editbuf[i - 1];
    }

    editbuf[cx] = (char)ch;
    edit_len++;
    cx++;
    editbuf[edit_len] = '\0';
    edit_dirty = 1;
}

static void insert_tab(void)
{
    unsigned short i;

#if SXLINUX
    ensure_edit_current();
    if (doc_tabs) {
        line_table[cy].tabs = 1;
    }
    for (i = cx % TAB_WIDTH; i < TAB_WIDTH; i++) {
#else
    for (i = 0; i < TAB_WIDTH; i++) {
#endif
        insert_char(' ');
    }
}

static void backspace_key(void)
{
    unsigned short i;
    unsigned short prev_len;
    unsigned short cur_len;

    ensure_edit_current();

    if (cx > 0) {
        for (i = cx - 1; i < edit_len; i++) {
            editbuf[i] = editbuf[i + 1];
        }
        edit_len--;
        cx--;
        edit_dirty = 1;
        return;
    }

    if (cy == 0) {
        return;
    }

    /* Merge current line into previous line. */
    cur_len = edit_len;

    flush_edit_line();

    line_read((unsigned short)(cy - 1), scratch, sizeof(scratch));
    prev_len = c_strlen_u(scratch);

    if ((unsigned short)(prev_len + cur_len) > MAX_LINE_LEN) {
        return;
    }

    for (i = 0; i < cur_len && prev_len + i < MAX_LINE_LEN; i++) {
        scratch[prev_len + i] = editbuf[i];
    }
    scratch[prev_len + cur_len] = '\0';

    line_write_new((unsigned short)(cy - 1), scratch,
                   (unsigned short)(prev_len + cur_len));
#if SXLINUX
    line_table[cy - 1].tabs |= line_table[cy].tabs;
#endif

    for (i = cy; i + 1 < line_count; i++) {
        line_table[i] = line_table[i + 1];
    }

    line_count--;
    cy--;
    cx = prev_len;
    cache_invalidate_all();
    load_edit_line(cy);
}

static void delete_key(void)
{
    unsigned short i;
    unsigned short next_len;

    ensure_edit_current();

    if (cx < edit_len) {
        for (i = cx; i < edit_len; i++) {
            editbuf[i] = editbuf[i + 1];
        }
        edit_len--;
        edit_dirty = 1;
        return;
    }

    if (cy + 1 >= line_count) {
        return;
    }

    /* Merge next line into current line. */
    line_read((unsigned short)(cy + 1), scratch, sizeof(scratch));
    next_len = c_strlen_u(scratch);

    if ((unsigned short)(edit_len + next_len) > MAX_LINE_LEN) {
        return;
    }

    for (i = 0; i < next_len; i++) {
        editbuf[edit_len + i] = scratch[i];
    }
    edit_len += next_len;
    editbuf[edit_len] = '\0';
    edit_dirty = 1;
#if SXLINUX
    line_table[cy].tabs |= line_table[cy + 1].tabs;
#endif

    for (i = cy + 1; i + 1 < line_count; i++) {
        line_table[i] = line_table[i + 1];
    }

    line_count--;
    cache_invalidate_all();
}

static void enter_key(void)
{
    unsigned short i;
    unsigned short tail_len;

    ensure_edit_current();

    if (line_count >= MAX_LINES) {
        return;
    }

    if (cx > edit_len) {
        cx = edit_len;
    }

    tail_len = edit_len - cx;

    for (i = 0; i < tail_len; i++) {
        scratch[i] = editbuf[cx + i];
    }
    scratch[tail_len] = '\0';

    edit_len = cx;
    editbuf[edit_len] = '\0';
    edit_dirty = 1;
    flush_edit_line();

    for (i = line_count; i > cy + 1; i--) {
        line_table[i] = line_table[i - 1];
    }

    line_set_empty((unsigned short)(cy + 1));
    line_write_new((unsigned short)(cy + 1), scratch, tail_len);
#if SXLINUX
    line_table[cy + 1].tabs = line_table[cy].tabs;
#endif
    line_count++;

    cy++;
    cx = 0;
    cache_invalidate_all();
    load_edit_line(cy);
}

static void move_left(void)
{
    if (cx > 0) {
        cx--;
    } else if (cy > 0) {
        load_edit_line((unsigned short)(cy - 1));
        cy--;
        cx = edit_len;
    }
}

static void move_right(void)
{
    ensure_edit_current();

    if (cx < edit_len) {
        cx++;
    } else if (cy + 1 < line_count) {
        cy++;
        cx = 0;
        load_edit_line(cy);
    }
}

static void wrap_move(int down);

static void move_up(void)
{
    unsigned short oldx;

    if (wrap_on) {
        wrap_move(0);
        return;
    }
    if (cy == 0) {
        return;
    }

    oldx = cx;
    cy--;
    load_edit_line(cy);
    if (oldx < edit_len) {
        cx = oldx;
    } else {
        cx = edit_len;
    }
}

static void move_down(void)
{
    unsigned short oldx;

    if (wrap_on) {
        wrap_move(1);
        return;
    }
    if (cy + 1 >= line_count) {
        return;
    }

    oldx = cx;
    cy++;
    load_edit_line(cy);
    if (oldx < edit_len) {
        cx = oldx;
    } else {
        cx = edit_len;
    }
}

/* ---------- Nano-X drawing ---------- */

static int visible_rows_count(void);
static int visible_cols_count(void);

/* ---------- SX-Linux: word wrap ---------- */

/* root's is /etc/sxedit.wrap, a user's ~/.sxedit.wrap (sxdesk/sxuser.h) */
#define WRAP_FILE   wrap_file()
static const char *wrap_file(void)
{
    static char path[200];
    const char *h = getenv("HOME");

    if (getuid() != 0 && h && h[0] == '/')
        snprintf(path, sizeof(path), "%s/.sxedit.wrap", h);
    else
        strcpy(path, "/etc/sxedit.wrap");
    return path;
}
#define WRAP_MAXR   (MAX_LINE_LEN / 8 + 2)  /* rows a line can take */
static int key_old_rows;        /* the cursor line's rows before a key */

/* columns a row holds: one is left for the cursor after a full row */
static int wrap_cols(void)
{
    int w = visible_cols_count() - 1;

    return w < 8 ? 8 : w;
}

/*
 * Where each row of the text s (len characters) starts; returns the
 * number of rows. A row that is too long ends after its last space, or,
 * with no space in it, where the window ends. Without word wrap a line
 * is one row.
 */
static int wrap_split(const char *s, int len, unsigned short *st)
{
    int n = 0, start = 0, w = wrap_cols(), j;

    if (wrap_on) {
        while (len - start > w && n < WRAP_MAXR - 1) {
            st[n++] = (unsigned short)start;
            for (j = start + w; j > start && s[j] != ' '; j--)
                ;
            start = j > start ? j + 1 : start + w;
        }
    }
    st[n++] = (unsigned short)start;
    return n;
}

/* the row (of a line split by wrap_split) that column col is on */
static int wrap_row_of(const unsigned short *st, int n, int col)
{
    int r = n - 1;

    while (r > 0 && (int)st[r] > col) {
        r--;
    }
    return r;
}

/* the last column the cursor can have on row r */
static int wrap_row_end(const unsigned short *st, int n, int r, int len)
{
    return r + 1 < n ? st[r + 1] - 1 : len;
}

static char *cache_get_line(unsigned short n);

static int line_rows(unsigned short line_no)
{
    unsigned short st[WRAP_MAXR];
    char *s;

    if (!wrap_on) {
        return 1;
    }
    s = cache_get_line(line_no);
    return wrap_split(s, c_strlen_u(s), st);
}

/* split line_no; its length in *len */
static int line_split(unsigned short line_no, unsigned short *st, int *len)
{
    char *s = cache_get_line(line_no);

    *len = c_strlen_u(s);
    return wrap_split(s, *len, st);
}

/* Up and Down by one row of a wrapped line */
static void wrap_move(int down)
{
    unsigned short st[WRAP_MAXR];
    int len, n, r, vcol;

    ensure_edit_current();
    n = line_split(cy, st, &len);
    r = wrap_row_of(st, n, cx);
    vcol = cx - st[r];
    if (down ? r + 1 < n : r > 0) {
        r += down ? 1 : -1;
    } else {
        if (down ? cy + 1 >= line_count : cy == 0) {
            return;
        }
        cy += down ? 1 : -1;
        load_edit_line(cy);
        n = line_split(cy, st, &len);
        r = down ? 0 : n - 1;
    }
    cx = st[r] + vcol;
    if ((int)cx > wrap_row_end(st, n, r, len)) {
        cx = wrap_row_end(st, n, r, len);
    }
}

/* Home and End: the start or the end of the cursor's row */
static void wrap_home_end(int end)
{
    unsigned short st[WRAP_MAXR];
    int len, n, r;

    ensure_edit_current();
    n = line_split(cy, st, &len);
    r = wrap_row_of(st, n, cx);
    cx = end ? wrap_row_end(st, n, r, len) : st[r];
}

static int visible_rows_count(void)
{
    int visible_rows;

    /* SX-ELKS: above the status line and the bottom scroll bar (16) */
    visible_rows = (WIN_H - TOP_MARGIN - LINE_HEIGHT - 4 - 16) / LINE_HEIGHT;
    if (visible_rows < 1) {
        visible_rows = 1;
    }

    return visible_rows;
}

/* SX-ELKS: whole columns that fit beside the vertical scroll bar */
static int visible_cols_count(void)
{
    int n = (WIN_W - LEFT_MARGIN) / CHAR_WIDTH;

    return n < 1 ? 1 : n;
}

static int first_visible_line(void)
{
    int first_line;

    first_line = scroll_y / LINE_HEIGHT;
    if (first_line < 0) {
        first_line = 0;
    }

    return first_line;
}

/*
 * The window row line_no starts on (0 = the top). With word wrap the first
 * line's can be less than 0, when the window starts in the middle of it.
 * ABOVE: the line is above the window; the number of rows or more: below.
 */
#define ABOVE       (-10000)
static int line_row(unsigned short line_no)
{
    int first = first_visible_line(), rows = visible_rows_count(), l;
    int r = -scroll_row;

    if ((int)line_no < first) {
        return ABOVE;
    }
    if (!wrap_on || (int)line_no - first + r >= rows) {
        return (int)line_no - first + r;
    }
    for (l = first; l < (int)line_no && r < rows; l++) {
        r += line_rows((unsigned short)l);
    }
    return r;
}

/*
 * Move a place (a line and one of its rows) by d rows, up if d < 0, and no
 * further than the first or the last row of the text.
 */
static void row_move(int *line, int *row, int d)
{
    int left;

    while (d < 0) {
        if (*row >= -d) {
            *row += d;
            return;
        }
        d += *row;
        *row = 0;
        if (*line == 0) {
            return;
        }
        (*line)--;
        *row = line_rows((unsigned short)*line) - 1;
        d++;
    }
    while (d > 0) {
        left = line_rows((unsigned short)*line) - 1 - *row;
        if (d <= left || *line + 1 >= (int)line_count) {
            *row += d < left ? d : left;
            return;
        }
        d -= left + 1;
        (*line)++;
        *row = 0;
    }
}

/* the furthest down the window goes: the last row of the text at its bottom */
static void last_top(int *line, int *row)
{
    *line = line_count - 1;
    *row = line_rows((unsigned short)*line) - 1;
    row_move(line, row, 1 - visible_rows_count());
}

/* the window starts at this line and row, or where the text's end shows */
static void top_set(int line, int row)
{
    int l, r;

    last_top(&l, &r);
    if (line > l || (line == l && row > r)) {
        line = l;
        row = r;
    }
    scroll_y = line * LINE_HEIGHT;
    scroll_row = row;
}

/* PgUp and PgDn: the window moves a page, less a row, and the cursor too */
static void page_move(int down)
{
    unsigned short st[WRAP_MAXR];
    int len, n, vcol, d = visible_rows_count() - 1;
    int line = cy, row, first = first_visible_line(), l;

    if (d < 1) {
        d = 1;
    }
    if (!down) {
        d = -d;
    }
    ensure_edit_current();
    n = line_split(cy, st, &len);
    row = wrap_row_of(st, n, cx);
    vcol = cx - st[row];
    row_move(&line, &row, d);
    cy = (unsigned short)line;
    load_edit_line(cy);
    n = line_split(cy, st, &len);
    cx = st[row] + vcol;
    if ((int)cx > wrap_row_end(st, n, row, len)) {
        cx = wrap_row_end(st, n, row, len);
    }

    l = scroll_row;
    row_move(&first, &l, d);
    top_set(first, l);
}

static int line_is_visible(unsigned short line_no)
{
    int r = line_row(line_no);

    return r != ABOVE && r < visible_rows_count();
}

static int line_baseline_y(unsigned short line_no)
{
    return TOP_MARGIN + line_row(line_no) * LINE_HEIGHT;
}

/* where the cursor at (line_no, col) goes: 0 if it isn't in the window */
static int text_xy(unsigned short line_no, unsigned short col, int *x, int *y)
{
    unsigned short st[WRAP_MAXR];
    int r0 = line_row(line_no), r = 0, n, len;

    if (r0 == ABOVE || r0 >= visible_rows_count()) {
        return 0;
    }
    if (wrap_on) {
        n = line_split(line_no, st, &len);
        r = wrap_row_of(st, n, col);
        col -= st[r];
        if (r0 + r < 0 || r0 + r >= visible_rows_count()) {
            return 0;
        }
    } else if ((int)col < scroll_x) {
        return 0;
    }
    *x = COL_X(col);
    *y = TOP_MARGIN + (r0 + r) * LINE_HEIGHT;
    return 1;
}

static void set_fg(MWCOLORVAL color)
{
    GrSetGCForeground(gc, color);
}

static void clear_rect(int x, int y, int w, int h)
{
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x >= WIN_W || y >= WIN_H) {
        return;
    }
    if (x + w > WIN_W) {
        w = WIN_W - x;
    }
    if (y + h > WIN_H) {
        h = WIN_H - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }

    set_fg(BGCOLOR);
    GrFillRect(win, gc, x, y, w, h);
    set_fg(FGCOLOR);
}

static void clear_text_row_y(int y)
{
    /* Stay inside one text row. Using LINE_HEIGHT + 3 can touch the next row. */
    clear_rect(0, ROW_TOP(y), WIN_W, LINE_HEIGHT);
}

/* the selection, start to end (end not included); 0 if there is none */
static int sel_range(unsigned short *l1, unsigned short *c1,
                     unsigned short *l2, unsigned short *c2)
{
    if (!sel_on || (sel_line == cy && sel_col == cx)) {
        return 0;
    }
    if (sel_line < cy || (sel_line == cy && sel_col < cx)) {
        *l1 = sel_line; *c1 = sel_col; *l2 = cy; *c2 = cx;
    } else {
        *l1 = cy; *c1 = cx; *l2 = sel_line; *c2 = sel_col;
    }
    return 1;
}

/*
 * Draw a line's text from column col at baseline y, the selected part
 * white on blue. A selected line break shows as one blue cell.
 */
/*
 * Draw columns col..end of a line (s, len characters) at baseline y; the
 * row starts at column base (0 without word wrap). The selected part is
 * white on blue; on the line's last row (last), a selected line break
 * shows as one blue cell.
 */
static void draw_seg(unsigned short line_no, const char *s, unsigned short len,
                     unsigned short col, unsigned short end, unsigned short base,
                     int y, int last)
{
    unsigned short l1, c1, l2, c2, a, b;

    if (col < end) {
        GrText(win, gc, COL_X(col - base), y,
               (void *)(s + col), end - col, GR_TFASCII);
    }
    if (!sel_range(&l1, &c1, &l2, &c2) || line_no < l1 || line_no > l2) {
        return;
    }
    a = line_no == l1 ? c1 : 0;
    b = line_no == l2 ? c2 : len + 1;
    if (a < col) {
        a = col;
    }
    if (b > (last ? len + 1 : end)) {
        b = last ? len + 1 : end;
    }
    if (a >= b) {
        return;
    }
    set_fg(C_SEL);
    GrFillRect(win, gc, COL_X(a - base), ROW_TOP(y),
               (int)(b - a) * CHAR_WIDTH, LINE_HEIGHT);
    if (b > end) {
        b = end;
    }
    if (a < b) {
        GrSetGCForeground(gc, C_SELTEXT);
        GrSetGCBackground(gc, C_SEL);
        GrText(win, gc, COL_X(a - base), y,
               (void *)(s + a), b - a, GR_TFASCII);
        GrSetGCBackground(gc, BGCOLOR);
    }
    set_fg(FGCOLOR);
}

/*
 * Draw a line's text from column col; its first row is window row r0. With
 * word wrap, only the rows that are on window rows a to b-1.
 */
static void draw_rows(unsigned short line_no, unsigned short col, int r0,
                      int a, int b)
{
    unsigned short st[WRAP_MAXR], end;
    char *s;
    unsigned short len;
    int n, r;

    s = cache_get_line(line_no);
    len = c_strlen_u(s);
    if (len > long_len) {
        long_len = len;
    }
    if (!wrap_on) {
        if (col < scroll_x) {
            col = scroll_x;     /* SX-ELKS: scrolled sideways */
        }
        draw_seg(line_no, s, len, col, len, 0, TOP_MARGIN + r0 * LINE_HEIGHT, 1);
        return;
    }
    n = wrap_split(s, len, st);
    r = wrap_row_of(st, n, col);
    if (r < a - r0) {
        r = a - r0;
    }
    for (; r < n && r0 + r < b; r++) {
        end = r + 1 < n ? st[r + 1] : len;
        draw_seg(line_no, s, len, col > st[r] ? col : st[r], end, st[r],
                 TOP_MARGIN + (r0 + r) * LINE_HEIGHT, r == n - 1);
    }
}

/* the same, as far as the window goes */
static void draw_text_from(unsigned short line_no, unsigned short col, int r0)
{
    draw_rows(line_no, col, r0, 0, visible_rows_count());
}

/* clear the window rows of a line (all of them, as far as the window goes) */
static void clear_line_rows(unsigned short line_no)
{
    int r = line_row(line_no), n = line_rows(line_no), rows = visible_rows_count();

    if (r == ABOVE || r >= rows) {
        return;
    }
    if (r < 0) {
        n += r;
        r = 0;
    }
    if (r + n > rows) {
        n = rows - r;
    }
    clear_rect(0, ROW_TOP(TOP_MARGIN + r * LINE_HEIGHT), WIN_W,
               n * LINE_HEIGHT);
}

static void draw_text_line_no_clear(unsigned short line_no)
{
    if (!line_is_visible(line_no)) {
        return;
    }
    draw_text_from(line_no, 0, line_row(line_no));
}

static void draw_line_tail(unsigned short line_no, unsigned short col)
{
    int x;
    int y;

    if (!line_is_visible(line_no)) {
        return;
    }
    if (wrap_on) {              /* a change can move words between rows */
        clear_line_rows(line_no);
        draw_text_from(line_no, 0, line_row(line_no));
        return;
    }

    if (col < scroll_x) {
        col = scroll_x;
    }
    x = COL_X(col);
    y = line_baseline_y(line_no);

    clear_rect(x, ROW_TOP(y), WIN_W - x, LINE_HEIGHT);
    draw_text_from(line_no, col, line_row(line_no));
}

static void draw_from_line(unsigned short start_line)
{
    int first_line;
    int visible_rows;
    int end_line;
    int i;
    int y;

    first_line = first_visible_line();
    visible_rows = visible_rows_count();
    end_line = first_line + visible_rows;

    if ((int)start_line < first_line) {
        start_line = (unsigned short)first_line;
    }
    if (wrap_on) {
        int r = line_row(start_line);

        if (r >= visible_rows) {
            return;
        }
        i = r < 0 ? 0 : r;
        clear_rect(0, ROW_TOP(TOP_MARGIN + i * LINE_HEIGHT), WIN_W,
                   (visible_rows - i) * LINE_HEIGHT);
        for (i = (int)start_line; i < (int)line_count && r < visible_rows; i++) {
            draw_text_from((unsigned short)i, 0, r);
            r += line_rows((unsigned short)i);
        }
        return;
    }

    for (i = (int)start_line; i < end_line; i++) {
        y = TOP_MARGIN + (i - first_line) * LINE_HEIGHT;
        clear_text_row_y(y);
        if (i >= 0 && i < (int)line_count) {
            draw_text_line_no_clear((unsigned short)i);
        }
    }
}

static void draw_cursor_at(unsigned short line_no, unsigned short col, MWCOLORVAL color)
{
    int cursor_x;
    int cursor_y;

    if (!text_xy(line_no, col, &cursor_x, &cursor_y)) {
        return;
    }

    set_fg(color);
    GrLine(win, gc,
           cursor_x, cursor_y - LINE_HEIGHT + 2,
           cursor_x, cursor_y);
    set_fg(FGCOLOR);
}

static void erase_cursor_only(unsigned short line_no, unsigned short col)
{
    draw_cursor_at(line_no, col, BGCOLOR);
}

static void retype_cursor_char_no_rect(unsigned short line_no, unsigned short col)
{
    char *s;
    unsigned short len;
    int x;
    int y;

    if (!line_is_visible(line_no)) {
        return;
    }

    /*
     * No rectangle clear here. This mode is for cursor movement only:
     * erase the old vertical cursor line, then redraw the character that
     * may have been crossed by that cursor line.
     */
    erase_cursor_only(line_no, col);

    s = cache_get_line(line_no);
    len = c_strlen_u(s);

    if (col < len && text_xy(line_no, col, &x, &y)) {
        GrText(win, gc, x, y, s + col, 1, GR_TFASCII);
    }
}

static void draw_cursor(void)
{
    ensure_edit_current();
    draw_cursor_at(cy, cx, FGCOLOR);
}

/* SX-ELKS: a grey status bar with the file name and "Modified" */
/* SX-ELKS: the scroll bar right of the text (see sb_draw) */
#define SB_W        16
static GR_WINDOW_ID sbar;
static void sb_draw(int force);
static void hb_draw(int force);

static void draw_status(void)
{
    char status[96];
    int y;

    y = WIN_H - LINE_HEIGHT - 3;
    set_fg(GR_RGB(192, 192, 192));
    GrFillRect(win, gc, 0, y, WIN_W, WIN_H - y);
    set_fg(GR_RGB(128, 128, 128));
    GrLine(win, gc, 0, y, WIN_W - 1, y);
    set_fg(GR_RGB(255, 255, 255));
    GrLine(win, gc, 0, y + 1, WIN_W - 1, y + 1);
    set_fg(FGCOLOR);

    status[0] = '\0';
    if (current_file[0] != '\0') {
        strncat(status, current_file, sizeof(status) - 1);
    } else {
        strcat(status, "Untitled");
    }
    if (doc_dirty) {
        strncat(status, "  (modified)", sizeof(status) - strlen(status) - 1);
    }
#if SXLINUX
    if (md_on) {
        strncat(status, "  - Preview, Esc to edit", sizeof(status) - strlen(status) - 1);
    }
#endif

    GrSetGCBackground(gc, GR_RGB(192, 192, 192));
    GrText(win, gc, LEFT_MARGIN, WIN_H - 3, status, strlen(status), GR_TFASCII);
    GrSetGCBackground(gc, BGCOLOR);
}

static void redraw(void)
{
    int r;
    unsigned short line_no;
    int visible_rows;
    int cursor_x;
    int cursor_y;

#if SXLINUX
    if (md_on) {
        md_draw();
        draw_status();
        sb_draw(0);
        GrFlush();
        return;
    }
#endif
    GrClearWindow(win, GR_FALSE);

    visible_rows = visible_rows_count();
    drawn_x = scroll_x;
    long_len = 0;

    r = -scroll_row;
    for (line_no = (unsigned short)first_visible_line();
         line_no < line_count && r < visible_rows; line_no++) {
        draw_text_from(line_no, 0, r);
        r += line_rows(line_no);
    }

    ensure_edit_current();

    if (text_xy(cy, cx, &cursor_x, &cursor_y)) {

        /* SX-ELKS: as tall as draw_cursor_at's, or moving it leaves a dot */
        GrLine(win, gc,
               cursor_x, cursor_y - LINE_HEIGHT + 2,
               cursor_x, cursor_y);
    }

    draw_status();
    sb_draw(0);
    hb_draw(0);
    GrFlush();
}

#if SXLINUX
/*
 * SX-Linux: the window started at row old_row of line old_first and starts
 * at the current first line and row now. The rows that stay are copied (GrCopyArea copies the window's
 * own pixels in the server) and only the new rows are drawn, instead of
 * clearing the window and drawing every line, which is most of the work
 * of a scroll on a 386SX. Returns 0 if the whole window must be drawn.
 */
static int scroll_copy(int old_first, int old_row)
{
    int first = first_visible_line(), rows = visible_rows_count();
    int d = scroll_row - old_row, l, r, n, a, b, y0 = ROW_TOP(TOP_MARGIN);

    if (scroll_x != drawn_x) {
        return 0;
    }
    /* how many rows the text moved up (down if < 0) */
    for (l = old_first; l < first && d < rows; l++) {
        d += line_rows((unsigned short)l);
    }
    for (l = first; l < old_first && -d < rows; l++) {
        d -= line_rows((unsigned short)l);
    }
    if (d >= rows || -d >= rows) {
        return 0;
    }
    if (d == 0) {
        return 1;
    }
    if (d > 0) {
        GrCopyArea(win, gc, 0, y0, WIN_W, (rows - d) * LINE_HEIGHT,
                   win, 0, y0 + d * LINE_HEIGHT, MWROP_COPY);
        a = rows - d;
        b = rows;
    } else {
        GrCopyArea(win, gc, 0, y0 - d * LINE_HEIGHT, WIN_W,
                   (rows + d) * LINE_HEIGHT, win, 0, y0, MWROP_COPY);
        a = 0;
        b = -d;
    }
    /* the new rows a..b-1: every line that has a row there */
    clear_rect(0, y0 + a * LINE_HEIGHT, WIN_W, (b - a) * LINE_HEIGHT);
    for (l = first, r = -scroll_row; l < (int)line_count && r < b; l++, r += n) {
        n = line_rows((unsigned short)l);
        if (r + n > a) {
            draw_rows((unsigned short)l, 0, r, a, b);
        }
    }
    /* the bottom scroll bar goes by the longest line in the window, as
     * after redraw() */
    if (!wrap_on) {
        long_len = 0;
        for (l = first; l < (int)line_count && l < first + rows; l++) {
            n = c_strlen_u(cache_get_line((unsigned short)l));
            if (n > long_len) {
                long_len = n;
            }
        }
    }
    return 1;
}
#endif

static void repaint_after_key(unsigned short old_cx, unsigned short old_cy,
                              int old_scroll_y, int old_row)
{
    int moved = scroll_y != old_scroll_y || scroll_row != old_row;

#if SXLINUX
    /* the cursor moved and the text scrolled: copy what stays */
    if (moved && scroll_x == drawn_x &&
        (paint_action.mode == PAINT_CURSOR || paint_action.mode == PAINT_NONE)) {
        int now = scroll_y, now_row = scroll_row;

        scroll_y = old_scroll_y;    /* the old cursor, where it is now */
        scroll_row = old_row;
        retype_cursor_char_no_rect(old_cy, old_cx);
        scroll_y = now;
        scroll_row = now_row;
        if (!scroll_copy(old_scroll_y / LINE_HEIGHT, old_row)) {
            redraw();
            return;
        }
        draw_cursor();
        sb_draw(0);
        hb_draw(0);
        GrFlush();
        return;
    }
#endif
    if (moved || scroll_x != drawn_x || paint_action.mode == PAINT_FULL) {
        redraw();
        return;
    }
    /* SX-Linux: a line that got more or fewer rows moves those below */
    if (wrap_on && paint_action.mode == PAINT_LINE_TAIL &&
        paint_action.line == old_cy && line_rows(old_cy) != key_old_rows) {
        paint_action.mode = PAINT_FROM_LINE;
    }

    switch (paint_action.mode) {
    case PAINT_CURSOR:
        /*
         * Default cursor movement repair:
         * erase/retype only the old cursor character, then draw new cursor.
         */
        retype_cursor_char_no_rect(old_cy, old_cx);
        draw_cursor();
        break;

    case PAINT_LINE_TAIL:
        draw_line_tail(paint_action.line, paint_action.col);
        draw_cursor();
        break;

    case PAINT_FROM_LINE:
        draw_from_line(paint_action.line);
        draw_cursor();
        break;

    case PAINT_STATUS:
        draw_status();
        draw_cursor();
        break;

    case PAINT_NONE:
    default:
        break;
    }

    sb_draw(0);         /* the thumb, if the number of lines changed */
    if (edit_len > long_len && (int)cy == edit_line) {
        long_len = edit_len;
    }
    hb_draw(0);
    GrFlush();
}

static void keep_cursor_visible(void)
{
    int top_line;
    int visible_rows;

    visible_rows = visible_rows_count();

    if (wrap_on) {              /* SX-Linux: rows, and never sideways */
        unsigned short st[WRAP_MAXR];
        int first = first_visible_line(), line = cy, row, len, n;

        scroll_x = 0;
        n = line_split(cy, st, &len);
        row = wrap_row_of(st, n, cx);
        if (first >= (int)line_count) {
            first = line_count - 1;
        }
        n = line_rows((unsigned short)first);   /* it may have fewer now */
        if (scroll_row >= n) {
            scroll_row = n - 1;
        }
        if (line < first || (line == first && row < scroll_row)) {
            first = line;       /* above the window: its row at the top */
            scroll_row = row;
        } else {
            row_move(&line, &row, 1 - visible_rows);
            if (first < line || (first == line && scroll_row < row)) {
                first = line;   /* below it: its row at the bottom */
                scroll_row = row;
            }
        }
        scroll_y = first * LINE_HEIGHT;
        return;
    }
    scroll_row = 0;

    /* SX-ELKS: and sideways, in jumps, as each move redraws the window */
    if ((int)cx < scroll_x) {
        scroll_x = (int)cx - visible_cols_count() / 2;
    } else if ((int)cx >= scroll_x + visible_cols_count()) {
        scroll_x = (int)cx - visible_cols_count() + HSTEP;
    }
    if (scroll_x < 0 || (int)cx < visible_cols_count() - HSTEP) {
        scroll_x = 0;           /* near the start: show it from column 0 */
    }

    top_line = scroll_y / LINE_HEIGHT;

    if ((int)cy < top_line) {
        scroll_y = (int)cy * LINE_HEIGHT;
    } else if ((int)cy >= top_line + visible_rows) {
        scroll_y = ((int)cy - visible_rows + 1) * LINE_HEIGHT;
    }

    if (scroll_y < 0) {
        scroll_y = 0;
    }
}

/* ---------- key translation ---------- */

typedef struct {
    int code;
    int ch;
    int ctrl;
    int shift;      /* SX-Linux: Shift+cursor keys select */
} KeyInfo;

static KeyInfo translate_key(GR_EVENT_KEYSTROKE *ks)
{
    KeyInfo k;
    int key;
    int ch;
    int mods;

    k.code = K_NONE;
    k.ch = 0;
    k.ctrl = 0;
    k.shift = 0;

    key = (int)ks->ch;
    ch = (int)ks->ch;
    mods = (int)ks->modifiers;

    if (mods & MWKMOD_CTRL) {
        k.ctrl = 1;
    }
#ifdef MWKMOD_SHIFT
    if (mods & MWKMOD_SHIFT) {
        k.shift = 1;
    }
#endif

    /* Ctrl+letter may come as the letter with Ctrl, or as a control code */
    if ((k.ctrl && (ch == 's' || ch == 'S')) || ch == 19) {
        k.code = K_SAVE;
        return k;
    }
    if ((k.ctrl && (ch == 'o' || ch == 'O')) || ch == 15) {
        k.code = K_OPEN;
        return k;
    }
    if ((k.ctrl && (ch == 'n' || ch == 'N')) || ch == 14) {
        k.code = K_NEW;
        return k;
    }
    if ((k.ctrl && (ch == 'x' || ch == 'X')) || ch == 24) {
        k.code = K_CUT;
        return k;
    }
    if ((k.ctrl && (ch == 'c' || ch == 'C')) || ch == 3) {
        k.code = K_COPY;
        return k;
    }
    if ((k.ctrl && (ch == 'v' || ch == 'V')) || ch == 22) {
        k.code = K_PASTE;
        return k;
    }

    if (ch == 1) {
        k.code = K_SELALL;
        return k;
    }
#if SXLINUX
    if (ch == 26) {             /* Ctrl+Z; with Shift too it is Redo */
        k.code = k.shift ? K_REDO : K_UNDO;
        return k;
    }
    if (ch == 25) {
        k.code = K_REDO;
        return k;
    }
#endif

    /*
     * Special key names vary slightly between Nano-X versions. These #ifdefs
     * allow the same file to compile against common trees.
     */
#ifdef MWKEY_LEFT
    if (key == MWKEY_LEFT) { k.code = K_LEFT; return k; }
#endif
#ifdef MWKEY_RIGHT
    if (key == MWKEY_RIGHT) { k.code = K_RIGHT; return k; }
#endif
#ifdef MWKEY_UP
    if (key == MWKEY_UP) { k.code = K_UP; return k; }
#endif
#ifdef MWKEY_DOWN
    if (key == MWKEY_DOWN) { k.code = K_DOWN; return k; }
#endif
#ifdef MWKEY_HOME
    if (key == MWKEY_HOME) { k.code = K_HOME; return k; }
#endif
#ifdef MWKEY_END
    if (key == MWKEY_END) { k.code = K_END; return k; }
#endif
#ifdef MWKEY_PAGEUP
    if (key == MWKEY_PAGEUP) { k.code = K_PGUP; return k; }
#endif
#ifdef MWKEY_PAGEDOWN
    if (key == MWKEY_PAGEDOWN) { k.code = K_PGDN; return k; }
#endif

    if (key == MWKEY_ESCAPE || ch == 27) {
        k.code = K_ESC;
    } else if (key == MWKEY_BACKSPACE || ch == 8) {
        k.code = K_BS;
    } else if (key == MWKEY_DELETE || ch == 127) {
        k.code = K_DEL;
    } else if (key == MWKEY_ENTER || ch == '\n' || ch == '\r') {
        k.code = K_ENTER;
    } else if (key == MWKEY_TAB || ch == '\t') {
        k.code = K_TAB;
    } else if (ch >= 32 && ch < 127) {
        k.code = K_TEXT;
        k.ch = ch;
    }

    return k;
}

static void file_command(int cmd);
enum { M_NEW, M_OPEN, M_SAVE, M_SAVEAS, M_SEP, M_PRINT, M_SEP2, M_EXIT, M_COUNT };
#if SXLINUX
enum { E_UNDO, E_REDO, E_SEP0, E_CUT, E_COPY, E_PASTE, E_SEP, E_SELALL, E_SEP2,
       E_WRAP, E_PREVIEW, E_COUNT };
#else
enum { E_CUT, E_COPY, E_PASTE, E_SEP, E_SELALL, E_SEP2, E_WRAP, E_COUNT };
#endif
static void edit_command(int cmd);

/* ---------- SX-ELKS: selection, clipboard ---------- */

/* write the selection to the clipboard file; -1 if it can't */
static int copy_selection(void)
{
    unsigned short l1, c1, l2, c2, l, a, b, len;
    char *t;
#if !SXLINUX
    FILE *f;
#endif

    if (!sel_range(&l1, &c1, &l2, &c2)) {
        return -1;
    }
#if SXLINUX
    SxClipNew();
#else
    f = fopen(CLIP_FILE, "w");
    if (f == NULL) {
        return -1;
    }
#endif
    for (l = l1; l <= l2; l++) {
        t = cache_get_line(l);
        len = c_strlen_u(t);
        a = l == l1 ? c1 : 0;
        b = l == l2 ? c2 : len;
        if (b > len) {
            b = len;
        }
#if SXLINUX
        if (a < b) {
            SxClipAdd(SX_CLIP_TEXT, t + a, b - a);
        }
        if (l != l2) {
            SxClipAdd(SX_CLIP_TEXT, "\n", 1);
        }
    }
    if (SxClipDone() < 0) {
        message_box("There isn't enough room to copy that.");
        return -1;
    }
    return 0;
#else
        if (a < b) {
            fwrite(t + a, 1, b - a, f);
        }
        if (l != l2) {
            fputc('\n', f);
        }
    }
    fclose(f);
    return 0;
#endif
}

/* delete the selected text; the cursor goes to where it started */
static void delete_selection(void)
{
    unsigned short l1, c1, l2, c2, i, n, len, tail;

    if (!sel_range(&l1, &c1, &l2, &c2)) {
        sel_on = 0;
        return;
    }
    sel_on = 0;
    if (l1 == l2) {
        load_edit_line(l1);
        if (c2 > edit_len) {
            c2 = edit_len;
        }
        for (i = c2; i <= edit_len; i++) {
            editbuf[c1 + i - c2] = editbuf[i];
        }
        edit_len -= c2 - c1;
        edit_dirty = 1;
        cy = l1;
        cx = c1;
        return;
    }
    flush_edit_line();
    line_read(l2, scratch, sizeof(scratch));
    len = c_strlen_u(scratch);
    tail = c2 < len ? len - c2 : 0;
    cy = l1;
    load_edit_line(l1);
    if (c1 > edit_len) {
        c1 = edit_len;
    }
    if (c1 + tail > MAX_LINE_LEN) {
        tail = MAX_LINE_LEN - c1;
    }
    for (i = 0; i < tail; i++) {
        editbuf[c1 + i] = scratch[c2 + i];
    }
    edit_len = c1 + tail;
    editbuf[edit_len] = '\0';
    edit_dirty = 1;
    n = l2 - l1;                /* lines l1 + 1 to l2 go */
    for (i = l1 + 1; i + n < line_count; i++) {
        line_table[i] = line_table[i + n];
    }
    line_count -= n;
    cache_invalidate_all();
    cx = c1;
}

#if SXLINUX
/* n empty lines before line 'at' (or less when the file gets too long:
 * the number is returned) */
static int open_gap(unsigned short at, int n)
{
    int i;

    if (n > MAX_LINES - line_count) {
        n = MAX_LINES - line_count;
    }
    if (n <= 0) {
        return 0;
    }
    memmove(&line_table[at + n], &line_table[at],
            (line_count - at) * sizeof(line_table[0]));
    for (i = 0; i < n; i++) {
        line_set_empty(at + i);
        line_table[at + i].tabs = 0;
    }
    line_count += n;
    cache_invalidate_all();
    return n;
}

static int clip_byte(int fd, unsigned char *buf, int *n, int *at)
{
    if (*at == *n) {
        *n = read(fd, buf, 1024);
        *at = 0;
        if (*n <= 0) {
            *n = 0;
            return -1;
        }
    }
    return buf[(*at)++];
}

/*
 * Insert the clipboard at the cursor. All lines at once: moving the rest
 * of the line table down again for each of them made a long paste into a
 * long file crawl. A line that is too long goes on in the next one.
 */
static void paste_clipboard(void)
{
    static char tail[MAX_LINE_LEN + 1];
    unsigned char buf[1024];
    int fd = SxClipOpen(SX_CLIP_TEXT), ch, n = 0, at = 0, lines = 0, gap;
    int full = 0, tail_len, tabs;

    if (fd < 0) {
        return;
    }
    delete_selection();
    ensure_edit_current();
    if (cx > edit_len) {
        cx = edit_len;
    }
    while ((ch = clip_byte(fd, buf, &n, &at)) >= 0) {
        lines += ch == '\n';
    }
    lseek(fd, 0, SEEK_SET);
    n = at = 0;

    tail_len = edit_len - cx;           /* what is after the cursor waits */
    memcpy(tail, editbuf + cx, tail_len);
    edit_len = cx;
    edit_dirty = 1;
    tabs = line_table[cy].tabs;
    gap = open_gap(cy + 1, lines);

    for (;;) {
        int fits;

        ch = clip_byte(fd, buf, &n, &at);
        if (ch < 0 && !tail_len) {
            break;
        }
        /* the end: the rest of the line comes back, in one piece */
        fits = ch < 0 ? edit_len + tail_len <= MAX_LINE_LEN :
            edit_len < MAX_LINE_LEN;
        if (ch == '\n' || (!fits && ch != '\r')) {
            if ((gap == 0 && open_gap(cy + 1, 1) == 0) || flush_edit_line() < 0) {
                full = 1;
                break;
            }
            gap -= gap > 0;
            cy++;
            edit_line = cy;             /* an empty line of the gap */
            edit_len = 0;
            edit_dirty = 1;
            line_table[cy].tabs = tabs;
        }
        if (ch < 0) {
            break;
        }
        if (ch == '\t') {
            do {
                editbuf[edit_len++] = ' ';
            } while (edit_len % TAB_WIDTH && edit_len < MAX_LINE_LEN);
            if (doc_tabs) {
                line_table[cy].tabs = 1;
            }
        } else if (ch >= 32 && ch != 127) {
            editbuf[edit_len++] = ch;
        }
    }
    close(fd);
    cx = edit_len;
    if (edit_len + tail_len > MAX_LINE_LEN) {
        tail_len = MAX_LINE_LEN - edit_len;     /* only when it's full */
    }
    memcpy(editbuf + edit_len, tail, tail_len);
    edit_len += tail_len;
    editbuf[edit_len] = '\0';
    edit_dirty = 1;
    if (gap > 0) {                      /* lines that weren't needed */
        memmove(&line_table[cy + 1], &line_table[cy + 1 + gap],
                (line_count - cy - 1 - gap) * sizeof(line_table[0]));
        line_count -= gap;
    }
    if (flush_edit_line() < 0) {
        full = 1;
    }
    cache_invalidate_all();
    if (full) {
        message_box("There isn't enough room for all of that.");
    }
}
#else
/* insert the clipboard at the cursor */
static void paste_clipboard(void)
{
    FILE *f;
    int ch;

    f = fopen(CLIP_FILE, "r");
    if (f == NULL) {
        return;
    }
    delete_selection();
    while ((ch = fgetc(f)) != EOF) {
        if (ch == '\n') {
            if (line_count >= MAX_LINES) {
                break;
            }
            enter_key();
        } else if (ch == '\t') {
            insert_tab();
        } else if (ch >= 32 && ch < 127) {
            insert_char(ch);
        }
    }
    fclose(f);
}
#endif

static void select_all(void)
{
    sel_on = 1;
    sel_line = 0;
    sel_col = 0;
    cy = line_count - 1;
    load_edit_line(cy);
    cx = edit_len;
}

/* Edit menu, right-click menu and Ctrl+X/C/V; the caller repaints */
/* word wrap on or off; save: remember it for next time */
static void wrap_set(int on, int save)
{
    int fd;

    wrap_on = on;
    scroll_x = scroll_row = 0;
    if (!save) {
        return;
    }
    fd = open(WRAP_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        write(fd, on ? "on\n" : "off\n", on ? 3 : 4);
        close(fd);
    }
}

static void wrap_load(void)
{
    char buf[4] = "";
    int fd = open(WRAP_FILE, O_RDONLY);

    if (fd >= 0) {
        if (read(fd, buf, 3) < 0) {
            buf[0] = '\0';
        }
        close(fd);
    }
    wrap_set(buf[0] == 'o' && buf[1] == 'n', 0);
}

static void edit_command(int cmd)
{
    unsigned short l1, c1, l2, c2;
    int have = sel_range(&l1, &c1, &l2, &c2);

#if SXLINUX
    /* the preview on or off; anything else goes back to editing first */
    if (cmd == E_PREVIEW) {
        md_on = !md_on;
        if (md_on) {
            md_first = 0;
            md_layout();
        }
        return;         /* the caller redraws */
    }
    md_on = 0;
#endif
    switch (cmd) {
#if SXLINUX
    case E_UNDO:
    case E_REDO:
        undo_step(cmd == E_REDO);
        break;
#endif
    case E_CUT:
        if (have && copy_selection() == 0) {
#if SXLINUX
            undo_begin(U_ONE, 0);
#endif
            delete_selection();
            doc_dirty = 1;
#if SXLINUX
            undo_end();
#endif
        }
        break;
    case E_COPY:
        if (have) {
            copy_selection();
        }
        break;
    case E_PASTE:
#if SXLINUX
        if (SxClipHas(SX_CLIP_TEXT)) {
            undo_begin(U_ONE, 0);
#else
        if (access(CLIP_FILE, R_OK) == 0) {
#endif
            paste_clipboard();
            doc_dirty = 1;
#if SXLINUX
            undo_end();
#endif
        }
        break;
    case E_SELALL:
        select_all();
        break;
    case E_WRAP:
        wrap_set(!wrap_on, 1);
        break;
    }
    keep_cursor_visible();
}

static int handle_key(GR_EVENT_KEYSTROKE *ks)
{
    KeyInfo k;
    unsigned short old_cx;
    unsigned short old_cy;
    unsigned short old_len;
    unsigned short old_line_count;
    int full;

    old_cx = cx;
    old_cy = cy;
    old_len = edit_len;
    old_line_count = line_count;

    paint_set(PAINT_NONE, cy, cx);
    key_old_rows = line_rows(cy);

    k = translate_key(ks);

    /*
     * SX-Linux: Shift with a cursor key selects, from where the cursor
     * was to where it goes, as with a mouse drag. The selection keeps its
     * start while Shift is held; a cursor key without Shift drops it.
     */
#if SXLINUX
    if (k.code == K_UNDO || k.code == K_REDO) {
        undo_key(k.code == K_REDO);
        return 0;
    }
#endif
    if (k.shift && (k.code == K_LEFT || k.code == K_RIGHT || k.code == K_UP ||
                    k.code == K_DOWN || k.code == K_HOME || k.code == K_END ||
                    k.code == K_PGUP || k.code == K_PGDN)) {
        if (!sel_on) {
            sel_on = 1;
            sel_line = cy;
            sel_col = cx;
        }
        switch (k.code) {
        case K_LEFT:  move_left(); break;
        case K_RIGHT: move_right(); break;
        case K_UP:    move_up(); break;
        case K_DOWN:  move_down(); break;
        case K_PGUP:
        case K_PGDN:  page_move(k.code == K_PGDN); break;
        case K_HOME:
            if (wrap_on) {
                wrap_home_end(0);
            } else {
                cx = 0;
            }
            break;
        default:
            ensure_edit_current();
            if (wrap_on) {
                wrap_home_end(1);
            } else {
                cx = edit_len;
            }
            break;
        }
        if (cy == old_cy) {
            if (cx != old_cx) {
                paint_set(PAINT_LINE_TAIL, cy, cx < old_cx ? cx : old_cx);
            }
        } else {
            paint_set(PAINT_FROM_LINE, cy < old_cy ? cy : old_cy, 0);
        }
        keep_cursor_visible();
        return 0;
    }

    /* SX-ELKS: clipboard keys, and keys that replace or drop a selection */
    if (k.code == K_CUT || k.code == K_COPY || k.code == K_PASTE || k.code == K_SELALL) {
        edit_command(k.code == K_CUT ? E_CUT : k.code == K_COPY ? E_COPY :
                     k.code == K_PASTE ? E_PASTE : E_SELALL);
        if (k.code != K_COPY) {
            paint_set(PAINT_FULL, cy, cx);
        }
        return 0;
    }
    full = 0;
#if SXLINUX
    if (k.code == K_TEXT || k.code == K_ENTER || k.code == K_TAB ||
        k.code == K_BS || k.code == K_DEL) {
        undo_begin(k.code == K_TEXT ? U_TYPE : k.code == K_BS ? U_BACK :
                   k.code == K_DEL ? U_DEL : U_ONE, k.ch);
    } else {
        undo_close();
    }
#endif
    if (sel_on && k.code != K_NONE && k.code != K_SAVE && k.code != K_NEW &&
        k.code != K_OPEN) {
        unsigned short l1, c1, l2, c2;

        if (!sel_range(&l1, &c1, &l2, &c2)) {
            sel_on = 0;
        } else if (k.code == K_TEXT || k.code == K_ENTER || k.code == K_TAB ||
                   k.code == K_BS || k.code == K_DEL) {
            delete_selection();
            doc_dirty = 1;
            full = 1;
            if (k.code == K_BS || k.code == K_DEL) {
                paint_set(PAINT_FULL, cy, cx);
#if SXLINUX
                undo_end();
#endif
                keep_cursor_visible();
                return 0;
            }
        } else {
            sel_on = 0;         /* a cursor key: the selection goes */
            full = 1;
        }
    }

    switch (k.code) {
    case K_TEXT:
        insert_char(k.ch);
        if (cx != old_cx || edit_len != old_len) {
            paint_set(PAINT_LINE_TAIL, old_cy, old_cx);
        }
        break;

    case K_SAVE:
        file_command(M_SAVE);
        return 0;

    case K_NEW:
        file_command(M_NEW);
        return 0;

    case K_OPEN:
        file_command(M_OPEN);
        return 0;

    //FIXME arrow keys not working, currently returning ESC [ A etc
    //case K_ESC:
        //return 1;

    case K_LEFT:
        move_left();
        if (cx != old_cx || cy != old_cy) {
            paint_set(PAINT_CURSOR, cy, cx);
        }
        break;

    case K_RIGHT:
        move_right();
        if (cx != old_cx || cy != old_cy) {
            paint_set(PAINT_CURSOR, cy, cx);
        }
        break;

    case K_UP:
        move_up();
        if (cx != old_cx || cy != old_cy) {
            paint_set(PAINT_CURSOR, cy, cx);
        }
        break;

    case K_DOWN:
        move_down();
        if (cx != old_cx || cy != old_cy) {
            paint_set(PAINT_CURSOR, cy, cx);
        }
        break;

    case K_HOME:
        if (wrap_on) {
            wrap_home_end(0);
        } else {
            cx = 0;
        }
        if (cx != old_cx) {
            paint_set(PAINT_CURSOR, cy, cx);
        }
        break;

    case K_END:
        ensure_edit_current();
        if (wrap_on) {
            wrap_home_end(1);
        } else {
            cx = edit_len;
        }
        if (cx != old_cx) {
            paint_set(PAINT_CURSOR, cy, cx);
        }
        break;

    case K_PGUP:
    case K_PGDN:
        page_move(k.code == K_PGDN);
        paint_set(PAINT_CURSOR, cy, cx);
        break;

    case K_BS:
        if (cx > 0) {
            backspace_key();
            if (cx != old_cx || edit_len != old_len) {
                paint_set(PAINT_LINE_TAIL, old_cy,
                          (unsigned short)(old_cx - 1));
            }
        } else if (cy > 0) {
            backspace_key();
            if (line_count != old_line_count || cy != old_cy) {
                paint_set(PAINT_FROM_LINE,
                          (unsigned short)(old_cy - 1), 0);
            }
        }
        break;

    case K_DEL:
        ensure_edit_current();
        old_len = edit_len;
        if (cx < edit_len) {
            delete_key();
            if (edit_len != old_len) {
                paint_set(PAINT_LINE_TAIL, old_cy, old_cx);
            }
        } else if (cy + 1 < line_count) {
            delete_key();
            if (line_count != old_line_count) {
                paint_set(PAINT_FROM_LINE, old_cy, 0);
            }
        }
        break;

    case K_ENTER:
        if (line_count < MAX_LINES) {
            enter_key();
            if (line_count != old_line_count || cy != old_cy) {
                paint_set(PAINT_FROM_LINE, old_cy, 0);
            }
        }
        break;

    case K_TAB:
        insert_tab();
        if (cx != old_cx || edit_len != old_len) {
            paint_set(PAINT_LINE_TAIL, old_cy, old_cx);
        }
        break;

    default:
        break;
    }

#if SXLINUX
    undo_end();
#endif
    if ((k.code == K_TEXT || k.code == K_BS || k.code == K_DEL ||
         k.code == K_ENTER || k.code == K_TAB) &&
        paint_action.mode != PAINT_NONE && !doc_dirty) {
        doc_dirty = 1;
        draw_status();
    }

    if (full) {
        paint_set(PAINT_FULL, cy, cx);
    }
    keep_cursor_visible();
    return 0;
}

/* ---------- SX-ELKS: menu bar, File menu and file dialogs ---------- */

/*
 * The editor window is a frame with a menu bar (File) on top and the text
 * area below. File > New, Open..., Save, Save As... and Exit; Ctrl+N,
 * Ctrl+O and Ctrl+S do the same. Open and Save As show a dialog with the
 * files in a folder and a name field. Unsaved changes are asked about
 * before New, Open and closing. Print... saves the file, then opens
 * the Print window (sxprint: /bin on SX-ELKS, /usr/bin on SX-Linux) on
 * it; without sxprint it says printing isn't on the card.
 */
#define MBAR_H      20
#define C_FACE      GR_RGB(192, 192, 192)
#define C_SHADOW    GR_RGB(128, 128, 128)
#define C_WHITE     GR_RGB(255, 255, 255)
#define C_BLACK     GR_RGB(0, 0, 0)

static GR_WINDOW_ID frame, mbar, fmenu, dlg;
static GR_GC_ID ugc;            /* menus and dialogs, proportional font */
static int ufont_h = 13;
#if SXLINUX
#define gc ugc                  /* the text box draws with this one */
#include "../sxdesk/sxfield.h"
#undef gc
#endif
/* File menu */
static const char *const file_label[M_COUNT] = {
    "New", "Open...", "Save", "Save As...", NULL, "Print...", NULL, "Exit"
};
static const char *const file_accel[M_COUNT] = {
    "Ctrl+N", "Ctrl+O", "Ctrl+S", NULL, NULL, NULL, NULL, NULL
};
/* Edit menu, also the right-click menu */
static const char *const edit_label[E_COUNT] = {
#if SXLINUX
    "Undo", "Redo", NULL,
#endif
    "Cut", "Copy", "Paste", NULL, "Select All", NULL, "Word Wrap",
#if SXLINUX
    "Markdown Preview"
#endif
};
static const char *const edit_accel[E_COUNT] = {
#if SXLINUX
    "Ctrl+Z", "Ctrl+Y", NULL,
#endif
    "Ctrl+X", "Ctrl+C", "Ctrl+V", NULL, "Ctrl+A", NULL, "Ctrl+W",
#if SXLINUX
    "Ctrl+E"
#endif
};
enum { MN_FILE, MN_EDIT, MN_POPUP };
static int fm_which;            /* the open menu */
static const char *const *fm_label = file_label;
static const char *const *fm_accel = file_accel;
static int fm_count = M_COUNT;
static int fm_w;                /* its width, and where the keys start */
static int fm_keys;
#define FM_ITEM_H   18
#define FM_SEP_H    8
static int fm_sel = -1;

/* dialogs */
enum { D_NONE, D_OPEN, D_SAVEAS, D_ASK, D_MSG };
enum { AFTER_NONE, AFTER_NEW, AFTER_OPEN, AFTER_EXIT };
static int dlg_kind = D_NONE;
static int after_ask;           /* what Yes/No in "Save changes?" go on to */
static int quit_now;
static char msg_text[160];
static int msg_h = 80;          /* taller for each line after the first */

#define FD_W        300
#define FD_H        244
#define FD_LIST_X   8
#define FD_LIST_Y   44
#define FD_LIST_W   284
#define FD_ROW_H    13
#define FD_ROWS     10
#define FD_MAXF     64
#define FD_NAMELEN  24
static char fd_dir[80];
static char fd_name[64];
static char fd_names[FD_MAXF][FD_NAMELEN];
static unsigned char fd_isdir[FD_MAXF];
static int fd_n, fd_top, fd_sel = -1;
#if SXLINUX
static struct field fd_f;       /* the box with fd_name */
#endif
static GR_TIMEOUT fd_click_time;
static int fd_click_item = -1;

/* buttons: x, y, w, h */
#define BTN_W       75
#define BTN_H       22

static void ui_fill(GR_WINDOW_ID w, GR_COLOR c, int x, int y, int wd, int ht)
{
    GrSetGCForeground(ugc, c);
    GrFillRect(w, ugc, x, y, wd, ht);
}

static void ui_box(GR_WINDOW_ID w, int x, int y, int wd, int ht,
                   GR_COLOR tl, GR_COLOR br)
{
    GrSetGCForeground(ugc, tl);
    GrLine(w, ugc, x, y, x + wd - 1, y);
    GrLine(w, ugc, x, y, x, y + ht - 1);
    GrSetGCForeground(ugc, br);
    GrLine(w, ugc, x, y + ht - 1, x + wd - 1, y + ht - 1);
    GrLine(w, ugc, x + wd - 1, y, x + wd - 1, y + ht - 1);
}

static void ui_raised(GR_WINDOW_ID w, int x, int y, int wd, int ht)
{
    ui_box(w, x, y, wd, ht, C_WHITE, C_BLACK);
    ui_box(w, x + 1, y + 1, wd - 2, ht - 2, C_FACE, C_SHADOW);
}

static void ui_sunken(GR_WINDOW_ID w, int x, int y, int wd, int ht)
{
    ui_box(w, x, y, wd, ht, C_SHADOW, C_WHITE);
    ui_box(w, x + 1, y + 1, wd - 2, ht - 2, C_BLACK, C_FACE);
}

static void ui_text(GR_WINDOW_ID w, GR_COLOR c, int x, int y, const char *s)
{
    GrSetGCForeground(ugc, c);
    GrText(w, ugc, x, y, (void *)s, strlen(s), GR_TFASCII | GR_TFTOP);
}

static int ui_text_w(const char *s)
{
    GR_SIZE w, h, b;

    GrGetGCTextSize(ugc, (void *)s, strlen(s), GR_TFASCII, &w, &h, &b);
    return w;
}

static void ui_button(GR_WINDOW_ID w, int x, int y, const char *label, int def)
{
    ui_fill(w, C_FACE, x, y, BTN_W, BTN_H);
    if (def) {
        ui_box(w, x, y, BTN_W, BTN_H, C_BLACK, C_BLACK);
        ui_raised(w, x + 1, y + 1, BTN_W - 2, BTN_H - 2);
    } else
        ui_raised(w, x, y, BTN_W, BTN_H);
    ui_text(w, C_BLACK, x + (BTN_W - ui_text_w(label)) / 2,
            y + (BTN_H - ufont_h) / 2, label);
}

static int in_box(int px, int py, int x, int y, int w, int h)
{
    return px >= x && py >= y && px < x + w && py < y + h;
}

static const char *base_name(const char *path)
{
    const char *s = strrchr(path, '/');

    return s ? s + 1 : path;
}

static void set_title(void)
{
    GR_WM_PROPERTIES p;
    char t[64];

    strcpy(t, TITLE);
    if (current_file[0]) {
        strcat(t, " - ");
        strncat(t, base_name(current_file), sizeof(t) - strlen(t) - 1);
    }
    p.flags = GR_WM_FLAGS_TITLE;
    p.title = (char *)t;
    GrSetWMProperties(frame, &p);
}

/* ----- menu bar and File menu ----- */

static void draw_mbar(void)
{
    ui_fill(mbar, C_FACE, 0, 0, WIN_W + SB_W, MBAR_H);
    if (fmenu && fm_which == MN_FILE) {
        ui_box(mbar, 2, 1, 34, MBAR_H - 2, C_SHADOW, C_WHITE);
        ui_text(mbar, C_BLACK, 10, (MBAR_H - ufont_h) / 2 + 1, "File");
    } else
        ui_text(mbar, C_BLACK, 9, (MBAR_H - ufont_h) / 2, "File");
    if (fmenu && fm_which == MN_EDIT) {
        ui_box(mbar, 38, 1, 34, MBAR_H - 2, C_SHADOW, C_WHITE);
        ui_text(mbar, C_BLACK, 46, (MBAR_H - ufont_h) / 2 + 1, "Edit");
    } else
        ui_text(mbar, C_BLACK, 45, (MBAR_H - ufont_h) / 2, "Edit");
}

static int fm_item_top(int i)
{
    int k, y = 3;

    for (k = 0; k < i; k++)
        y += fm_label[k] ? FM_ITEM_H : FM_SEP_H;
    return y;
}

#if SXLINUX
/* Undo and Redo with nothing to undo or redo, Cut and Copy without a
 * selection, Paste with nothing to paste */
static int fm_grey[E_COUNT];

static void fm_look(void)
{
    unsigned short l1, c1, l2, c2;

    memset(fm_grey, 0, sizeof(fm_grey));
    if (fm_which == MN_FILE) {
        return;
    }
    fm_grey[E_CUT] = fm_grey[E_COPY] = !sel_range(&l1, &c1, &l2, &c2);
    fm_grey[E_PASTE] = !SxClipHas(SX_CLIP_TEXT);
    fm_grey[E_UNDO] = !undo_can(0);
    fm_grey[E_REDO] = !undo_can(1);
}
#define FM_GREY(i)      (fm_which != MN_FILE && fm_grey[i])
#else
#define FM_GREY(i)      0
#endif

static void fm_draw_item(int i)
{
    int y = fm_item_top(i);
    GR_COLOR fg = FM_GREY(i) ? C_SHADOW : i == fm_sel ? C_SELTEXT : C_BLACK;

    if (!fm_label[i]) {
        GrSetGCForeground(ugc, C_SHADOW);
        GrLine(fmenu, ugc, 3, y + 3, fm_w - 4, y + 3);
        GrSetGCForeground(ugc, C_WHITE);
        GrLine(fmenu, ugc, 3, y + 4, fm_w - 4, y + 4);
        return;
    }
    ui_fill(fmenu, i == fm_sel && !FM_GREY(i) ? C_SEL : C_FACE, 3, y,
            fm_w - 6, FM_ITEM_H);
    ui_text(fmenu, fg, 20, y + (FM_ITEM_H - ufont_h) / 2, fm_label[i]);
    if (fm_accel[i])
        ui_text(fmenu, fg, fm_keys,
                y + (FM_ITEM_H - ufont_h) / 2, fm_accel[i]);
#if SXLINUX
    if (fm_which != MN_FILE && ((i == E_WRAP && wrap_on) || (i == E_PREVIEW && md_on))) {
#else
    if (fm_which != MN_FILE && i == E_WRAP && wrap_on) {
#endif
        int k, cy0 = y + FM_ITEM_H / 2;     /* a check mark */

        GrSetGCForeground(ugc, i == fm_sel ? C_SELTEXT : C_BLACK);
        for (k = 0; k < 2; k++) {
            GrLine(fmenu, ugc, 7, cy0 - 1 + k, 9, cy0 + 1 + k);
            GrLine(fmenu, ugc, 9, cy0 + 1 + k, 14, cy0 - 4 + k);
        }
    }
}

static void fm_draw(void)
{
    int i, h = fm_item_top(fm_count) + 3;

    ui_fill(fmenu, C_FACE, 0, 0, fm_w, h);
    ui_raised(fmenu, 0, 0, fm_w, h);
    for (i = 0; i < fm_count; i++)
        fm_draw_item(i);
}

/* make the open menu as wide as its longest label and key need */
static void fm_measure(void)
{
    int i, w, label = 0, key = 0;

    for (i = 0; i < fm_count; i++) {
        if (fm_label[i] && (w = ui_text_w(fm_label[i])) > label)
            label = w;
        if (fm_accel[i] && (w = ui_text_w(fm_accel[i])) > key)
            key = w;
    }
    fm_keys = 20 + label + 16;
    fm_w = fm_keys + key + 12;
}

/* open a menu: File or Edit under the menu bar, or the right-click menu
   at x, y in the frame */
static void fm_open_at(int which, int x, int y)
{
    int h;

    if (fmenu || dlg_kind != D_NONE)
        return;
    fm_which = which;
    fm_label = which == MN_FILE ? file_label : edit_label;
    fm_accel = which == MN_FILE ? file_accel : edit_accel;
    fm_count = which == MN_FILE ? M_COUNT : E_COUNT;
    fm_sel = -1;
#if SXLINUX
    fm_look();
#endif
    fm_measure();
    h = fm_item_top(fm_count) + 3;
    if (which == MN_FILE) {
        x = 2;
        y = MBAR_H - 1;
    } else if (which == MN_EDIT) {
        x = 38;
        y = MBAR_H - 1;
    } else {
        if (x + fm_w > WIN_W)
            x = WIN_W - fm_w;
        if (y + h > WIN_H + MBAR_H)
            y -= h;
        if (x < 0)
            x = 0;
        if (y < 0)
            y = 0;
    }
    fmenu = GrNewWindow(frame, x, y, fm_w, h, 0, C_FACE, 0);
    GrSelectEvents(fmenu, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
                   GR_EVENT_MASK_MOUSE_MOTION);
    GrMapWindow(fmenu);
    GrRaiseWindow(fmenu);
    draw_mbar();
}

static void fm_open(void)
{
    fm_open_at(MN_FILE, 0, 0);
}

static void fm_close(void);
static void redraw(void);

/* an item of the open menu was chosen */
static void fm_command(int i)
{
    if (fm_which == MN_FILE) {
        file_command(i);
        return;
    }
    fm_close();
    edit_command(i);
    redraw();
}

static void fm_close(void)
{
    if (!fmenu)
        return;
    GrDestroyWindow(fmenu);
    fmenu = 0;
    draw_mbar();
}

static int fm_hit(int y)
{
    int i;

    for (i = 0; i < fm_count; i++)
        if (fm_label[i] && y >= fm_item_top(i) && y < fm_item_top(i) + FM_ITEM_H)
            return i;
    return -1;
}

static void fm_select(int i)
{
    int old = fm_sel;

    if (i == old)
        return;
    fm_sel = i;
    if (old >= 0)
        fm_draw_item(old);
    if (i >= 0)
        fm_draw_item(i);
}

static void fm_step(int dir)
{
    int i = fm_sel;

    do {
        i += dir;
        if (i < 0)
            i = fm_count - 1;
        if (i >= fm_count)
            i = 0;
    } while (!fm_label[i]);
    fm_select(i);
}

/* ----- dialogs ----- */

static void file_command(int cmd);

static void dlg_open(int kind, int w, int h, const char *title)
{
    GR_WM_PROPERTIES p;
    int x = (WIN_W - w) / 2, y = MBAR_H + (WIN_H - h) / 2;

    fm_close();
    dlg_kind = kind;
    dlg = GrNewWindow(frame, x, y, w, h, 0, C_FACE, 0);
    p.flags = GR_WM_FLAGS_TITLE;
    p.title = (char *)title;
    GrSetWMProperties(dlg, &p);
#if SXLINUX
    /* the wheel too, for the Open list (it reaches only windows that ask) */
    /* BUTTON_UP: for a drag in the text box */
    GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
                   GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_WHEEL);
#else
    GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN);
#endif
    GrMapWindow(dlg);
    GrRaiseWindow(dlg);
}

static void dlg_close(void)
{
    if (dlg)
        GrDestroyWindow(dlg);
    dlg = 0;
    dlg_kind = D_NONE;
}

static void message_box(const char *text)
{
    strncpy(msg_text, text, sizeof(msg_text) - 1);
    msg_text[sizeof(msg_text) - 1] = '\0';
    msg_h = 80;
    for (text = msg_text; (text = strchr(text, '\n')) != NULL; text++)
        msg_h += ufont_h + 2;
    dlg_open(D_MSG, 260, msg_h, "Text Editor");
}

/* "Save changes?" box size and buttons */
#define ASK_W       260
#define ASK_H       90
static const char *const ask_btn[3] = { "Yes", "No", "Cancel" };

static void draw_dlg_frame(int w, int h, const char *title)
{
    ui_fill(dlg, C_FACE, 0, 0, w, h);
    ui_raised(dlg, 0, 0, w, h);
    ui_fill(dlg, C_CAP, 3, 3, w - 6, 18);
    ui_text(dlg, C_CAPTEXT, 8, 3 + (18 - ufont_h) / 2, title);
}

/* the file dialog's list of names, folders first, sorted */
static int fd_cmp(int a, int b)
{
    if (fd_isdir[a] != fd_isdir[b])
        return fd_isdir[b] - fd_isdir[a];
    return strcmp(fd_names[a], fd_names[b]);
}

static void fd_join(char *out, int size, const char *dir, const char *name)
{
    if (name[0] == '/')
        strncpy(out, name, size - 1);
    else if (!strcmp(dir, "/"))
        snprintf(out, size, "/%s", name);
    else
        snprintf(out, size, "%s/%s", dir, name);
    out[size - 1] = '\0';
}

static void fd_scan(void)
{
    DIR *d = opendir(fd_dir);
    struct dirent *e;
    struct stat st;
    char path[120];
    int i, j;

    fd_n = 0;
    fd_top = 0;
    fd_sel = -1;
    if (!d)
        return;
    if (strcmp(fd_dir, "/")) {
        strcpy(fd_names[0], "..");
        fd_isdir[0] = 1;
        fd_n = 1;
    }
    while ((e = readdir(d)) != NULL && fd_n < FD_MAXF) {
#if SXLINUX
        /* config files such as .profile are listed too */
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
#else
        if (e->d_name[0] == '.')
#endif
            continue;
        strncpy(fd_names[fd_n], e->d_name, FD_NAMELEN - 1);
        fd_names[fd_n][FD_NAMELEN - 1] = '\0';
        fd_join(path, sizeof(path), fd_dir, e->d_name);
        fd_isdir[fd_n] = (stat(path, &st) == 0 && S_ISDIR(st.st_mode));
        fd_n++;
    }
    closedir(d);
    /* insertion sort, keeping ".." first */
    for (i = (fd_n && !strcmp(fd_names[0], "..")) ? 2 : 1; i < fd_n; i++) {
        for (j = i; j > 0 && strcmp(fd_names[j - 1], "..") && fd_cmp(j - 1, j) > 0; j--) {
            char t[FD_NAMELEN];
            unsigned char td;

            strcpy(t, fd_names[j]);
            strcpy(fd_names[j], fd_names[j - 1]);
            strcpy(fd_names[j - 1], t);
            td = fd_isdir[j];
            fd_isdir[j] = fd_isdir[j - 1];
            fd_isdir[j - 1] = td;
        }
    }
}

static void fd_draw_list(void)
{
    int i, y;

    ui_fill(dlg, C_WHITE, FD_LIST_X + 2, FD_LIST_Y + 2, FD_LIST_W - 4,
            FD_ROWS * FD_ROW_H + 4);
    for (i = 0; i < FD_ROWS && fd_top + i < fd_n; i++) {
        int k = fd_top + i;
        char buf[FD_NAMELEN + 2];

        y = FD_LIST_Y + 4 + i * FD_ROW_H;
        strcpy(buf, fd_names[k]);
        if (fd_isdir[k])
            strcat(buf, "/");
        if (k == fd_sel) {
            ui_fill(dlg, C_SEL, FD_LIST_X + 3, y, FD_LIST_W - 6, FD_ROW_H);
            ui_text(dlg, C_SELTEXT, FD_LIST_X + 6, y, buf);
        } else
            ui_text(dlg, C_BLACK, FD_LIST_X + 6, y, buf);
    }
    if (fd_n > FD_ROWS) {           /* simple scroll marks */
        if (fd_top > 0)
            ui_text(dlg, C_SHADOW, FD_LIST_X + FD_LIST_W - 14, FD_LIST_Y + 4, "^");
        if (fd_top + FD_ROWS < fd_n)
            ui_text(dlg, C_SHADOW, FD_LIST_X + FD_LIST_W - 14,
                    FD_LIST_Y + 4 + (FD_ROWS - 1) * FD_ROW_H, "v");
    }
}

#define FD_FIELD_Y  (FD_LIST_Y + FD_ROWS * FD_ROW_H + 16)
#define FD_BTN_Y    (FD_H - BTN_H - 10)

#if SXLINUX
static void fd_draw_field(void)
{
    field_draw(&fd_f, dlg, 78, FD_FIELD_Y + 2, FD_W - 76 - 12, 16, 1);
}

/* fd_name has another name in it */
static void fd_new_name(int select_all)
{
    field_init(&fd_f, fd_name, sizeof(fd_name) - 1, select_all);
}
#else
#define fd_new_name(sel)
static void fd_draw_field(void)
{
    int fx = 76, fw = FD_W - fx - 8;
    const char *s = fd_name;

    ui_fill(dlg, C_WHITE, fx + 2, FD_FIELD_Y + 2, fw - 4, 16);
    while (*s && ui_text_w(s) > fw - 12)   /* show the end of a long name */
        s++;
    ui_text(dlg, C_BLACK, fx + 4, FD_FIELD_Y + 4, s);
    GrSetGCForeground(ugc, C_BLACK);        /* text cursor */
    GrLine(dlg, ugc, fx + 5 + ui_text_w(s), FD_FIELD_Y + 4,
           fx + 5 + ui_text_w(s), FD_FIELD_Y + 4 + ufont_h - 1);
}
#endif

static void fd_draw(void)
{
    char look[100];
    int fx = 76, fw = FD_W - fx - 8;

    draw_dlg_frame(FD_W, FD_H, dlg_kind == D_OPEN ? "Open" : "Save As");
    snprintf(look, sizeof(look), "Folder: %s", fd_dir);
    ui_fill(dlg, C_FACE, 8, FD_LIST_Y - 4 - ufont_h, FD_W - 16, ufont_h);
    ui_text(dlg, C_BLACK, 8, FD_LIST_Y - 4 - ufont_h, look);
    ui_sunken(dlg, FD_LIST_X, FD_LIST_Y, FD_LIST_W, FD_ROWS * FD_ROW_H + 8);
    fd_draw_list();
    ui_text(dlg, C_BLACK, 8, FD_FIELD_Y + 4, "File name:");
    ui_sunken(dlg, fx, FD_FIELD_Y, fw, 20);
    fd_draw_field();
    ui_button(dlg, FD_W - 2 * BTN_W - 16, FD_BTN_Y,
              dlg_kind == D_OPEN ? "Open" : "Save", 1);
    ui_button(dlg, FD_W - BTN_W - 8, FD_BTN_Y, "Cancel", 0);
}

static void fd_show(int kind)
{
    char *s;

    /* start in the current file's folder, else /root */
    if (current_file[0] == '/' && (s = strrchr(current_file, '/')) != NULL) {
        int n = s - current_file;

        if (n == 0)
            n = 1;
        if (n > (int)sizeof(fd_dir) - 1)
            n = sizeof(fd_dir) - 1;
        memcpy(fd_dir, current_file, n);
        fd_dir[n] = '\0';
    } else if (!fd_dir[0]) {
        struct stat st;

        const char *h = getenv("HOME");     /* whoever signed in */

        if (!h || h[0] != '/' || strlen(h) >= sizeof(fd_dir))
            h = "/root";
        strcpy(fd_dir, stat(h, &st) == 0 ? h : "/");
    }
    if (kind == D_SAVEAS && current_file[0])
        strncpy(fd_name, base_name(current_file), sizeof(fd_name) - 1);
    else
        fd_name[0] = '\0';
    fd_name[sizeof(fd_name) - 1] = '\0';
    fd_new_name(1);
    fd_scan();
    dlg_open(kind, FD_W, FD_H, kind == D_OPEN ? "Open" : "Save As");
}

static void fd_up(void)
{
    char *s = strrchr(fd_dir, '/');

    if (!s)
        return;
    if (s == fd_dir)
        fd_dir[1] = '\0';
    else
        *s = '\0';
}

static void after_done(void);
static void load_file(const char *name);
static int save_file(void);

static void fd_ok(void)
{
    char path[120];
    struct stat st;

    if (!fd_name[0])
        return;
    if (!strcmp(fd_name, "..")) {
        fd_up();
        fd_name[0] = '\0';
        fd_new_name(0);
        fd_scan();
        fd_draw();
        return;
    }
    fd_join(path, sizeof(path), fd_dir, fd_name);
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {     /* go into it */
        strncpy(fd_dir, path, sizeof(fd_dir) - 1);
        fd_dir[sizeof(fd_dir) - 1] = '\0';
        fd_name[0] = '\0';
        fd_new_name(0);
        fd_scan();
        fd_draw();
        return;
    }
    if (dlg_kind == D_OPEN) {
        if (stat(path, &st) < 0) {
            dlg_close();
            message_box("That file doesn't exist.");
            return;
        }
        dlg_close();
        load_file(path);
        doc_dirty = 0;
        scroll_y = scroll_row = 0;
        scroll_x = 0;
        set_title();
        redraw();
    } else {
        char old[sizeof(current_file)];
#if SXLINUX
        int cut = doc_cut;
#endif

        strcpy(old, current_file);
        strncpy(current_file, path, sizeof(current_file) - 1);
        current_file[sizeof(current_file) - 1] = '\0';
        dlg_close();
#if SXLINUX
        if (strcmp(current_file, old)) {
            doc_cut = 0;        /* another file: the cut lines are lost knowingly */
        }
#endif
        if ((save_rc = save_file()) < 0) {
            strcpy(current_file, old);
#if SXLINUX
            doc_cut = cut;
#endif
            save_failed();
            return;
        }
        doc_dirty = 0;
        set_title();
        draw_status();
        after_done();
    }
}

static void fd_pick(int k, int open_it)
{
    if (k < 0 || k >= fd_n)
        return;
    fd_sel = k;
    strcpy(fd_name, fd_names[k]);
    fd_new_name(0);
    fd_draw_list();
    fd_draw_field();
    if (open_it || fd_isdir[k])
        fd_ok();
}

static void fd_key(int ch)
{
    int len = strlen(fd_name);

    if (ch == MWKEY_ESCAPE || ch == 27) {
        dlg_close();
        after_ask = AFTER_NONE;
    } else if (ch == MWKEY_ENTER || ch == '\r' || ch == '\n') {
        fd_ok();
#if !SXLINUX
    } else if (ch == MWKEY_BACKSPACE || ch == 8) {
        if (len > 0) {
            fd_name[len - 1] = '\0';
            fd_draw_field();
        }
#endif
    } else if (ch == MWKEY_UP || ch == MWKEY_DOWN) {
        int k = fd_sel + (ch == MWKEY_UP ? -1 : 1);

        if (k < 0 || k >= fd_n)
            return;
        if (k < fd_top)
            fd_top = k;
        if (k >= fd_top + FD_ROWS)
            fd_top = k - FD_ROWS + 1;
        fd_sel = k;
        strcpy(fd_name, fd_names[k]);
        fd_new_name(0);
        fd_draw_list();
        fd_draw_field();
#if SXLINUX
    } else if (field_key(&fd_f, ch, NULL)) {
        fd_draw_field();
    }
#else
    } else if (ch >= 32 && ch < 127 && len < (int)sizeof(fd_name) - 1) {
        fd_name[len] = ch;
        fd_name[len + 1] = '\0';
        fd_draw_field();
    }
#endif
}

#if SXLINUX
/* the mouse wheel over the Open / Save As dialog scrolls its list */
static void fd_wheel(int d)
{
    int top = fd_top + d;

    if (top > fd_n - FD_ROWS)
        top = fd_n - FD_ROWS;
    if (top < 0)
        top = 0;
    if (top == fd_top)
        return;
    fd_top = top;
    fd_draw_list();
}
#endif

static void fd_button(int x, int y, GR_TIMEOUT t)
{
    if (in_box(x, y, FD_LIST_X, FD_LIST_Y, FD_LIST_W, FD_ROWS * FD_ROW_H + 8)) {
        int row = (y - FD_LIST_Y - 4) / FD_ROW_H, k = fd_top + row;

        if (fd_n > FD_ROWS && x > FD_LIST_X + FD_LIST_W - 20) {   /* scroll */
            if (row < FD_ROWS / 2 && fd_top > 0)
                fd_top -= FD_ROWS - 1;
            else if (row >= FD_ROWS / 2 && fd_top + FD_ROWS < fd_n)
                fd_top += FD_ROWS - 1;
            if (fd_top > fd_n - FD_ROWS)
                fd_top = fd_n - FD_ROWS;
            if (fd_top < 0)
                fd_top = 0;
            fd_draw_list();
            return;
        }
        if (row >= 0 && row < FD_ROWS && k < fd_n) {
            int dbl = (k == fd_click_item && t - fd_click_time < 600);

            fd_click_item = dbl ? -1 : k;
            fd_click_time = t;
            fd_pick(k, dbl);
        }
#if SXLINUX
    } else if (in_box(x, y, 76, FD_FIELD_Y, FD_W - 76 - 8, 20)) {
        field_click(&fd_f, x - 78);
#endif
    } else if (in_box(x, y, FD_W - 2 * BTN_W - 16, FD_BTN_Y, BTN_W, BTN_H)) {
        fd_ok();
    } else if (in_box(x, y, FD_W - BTN_W - 8, FD_BTN_Y, BTN_W, BTN_H)) {
        dlg_close();
        after_ask = AFTER_NONE;
    }
}

/* ----- "Save changes?" and message boxes ----- */

static void ask_draw(void)
{
    char line[80];
    int i;

    draw_dlg_frame(ASK_W, ASK_H, "Text Editor");
    snprintf(line, sizeof(line), "Save changes to %s?",
             current_file[0] ? base_name(current_file) : "Untitled");
    ui_text(dlg, C_BLACK, 12, 30, line);
    for (i = 0; i < 3; i++)
        ui_button(dlg, 12 + i * (BTN_W + 5), ASK_H - BTN_H - 10, ask_btn[i], i == 0);
}

static void msg_draw(void)
{
    char line[sizeof(msg_text)], *p = msg_text, *e;
    int y = 30;

    draw_dlg_frame(260, msg_h, "Text Editor");
    for (;;) {          /* one line of text for each \n */
        e = strchr(p, '\n');
        if (!e)
            e = p + strlen(p);
        memcpy(line, p, e - p);
        line[e - p] = '\0';
        ui_text(dlg, C_BLACK, 12, y, line);
        if (!*e)
            break;
        p = e + 1;
        y += ufont_h + 2;
    }
    ui_button(dlg, (260 - BTN_W) / 2, msg_h - BTN_H - 8, "OK", 1);
}

static void ask_choose(int i)
{
    dlg_close();
    if (i == 2) {                   /* Cancel */
        after_ask = AFTER_NONE;
        return;
    }
    if (i == 0) {                   /* Yes: save first */
        if (!current_file[0]) {
            fd_show(D_SAVEAS);      /* goes on in after_done() */
            return;
        }
        if ((save_rc = save_file()) < 0) {
            after_ask = AFTER_NONE;
            save_failed();
            return;
        }
        doc_dirty = 0;
    }
#if !SXLINUX
    /* on SX-Linux it stays changed until another file is open, or Cancel
     * in the Open window left a changed text that closing didn't ask about */
    doc_dirty = 0;
#endif
    after_done();
}

/* the New/Open/Exit that waited for "Save changes?" */
static void after_done(void)
{
    int a = after_ask;

    after_ask = AFTER_NONE;
    switch (a) {
    case AFTER_NEW:
        current_file[0] = '\0';
        doc_new_empty();
        doc_dirty = 0;
        scroll_y = scroll_row = 0;
        scroll_x = 0;
        set_title();
        redraw();
        break;
    case AFTER_OPEN:
        fd_show(D_OPEN);
        break;
    case AFTER_EXIT:
        quit_now = 1;
        break;
    }
}

static void file_command(int cmd)
{
    fm_close();
    if (dlg_kind != D_NONE)
        return;
    switch (cmd) {
    case M_NEW:
    case M_OPEN:
    case M_EXIT:
        after_ask = cmd == M_NEW ? AFTER_NEW : cmd == M_OPEN ? AFTER_OPEN : AFTER_EXIT;
        if (doc_dirty)
            dlg_open(D_ASK, ASK_W, ASK_H, "Text Editor");
        else
            after_done();
        break;
    case M_SAVE:
        if (!current_file[0]) {
            fd_show(D_SAVEAS);
            break;
        }
        if ((save_rc = save_file()) < 0)
            save_failed();
        else {
            doc_dirty = 0;
            draw_status();
        }
        break;
    case M_SAVEAS:
        fd_show(D_SAVEAS);
        break;
    case M_PRINT:               /* what is on the screen goes to the printer */
        if (!current_file[0]) {
            message_box("Save the file first, then print it.");
            break;
        }
        if (doc_dirty) {
            if ((save_rc = save_file()) < 0) {
                save_failed();
                break;
            }
            doc_dirty = 0;
            draw_status();
        }
        /* the last Print window, if it has closed (pid_t is unsigned) */
        while ((int)waitpid(-1, NULL, WNOHANG) > 0)
            ;
#if SXLINUX
#define SXPRINT "/usr/bin/sxprint"
        if (access(SXPRINT, X_OK) < 0) {
            message_box("Printing isn't on this card yet.");
            break;
        }
#else
#define SXPRINT "/bin/sxprint"
#endif
        if (vfork() == 0) {
            execl(SXPRINT, "sxprint", current_file, (char *)NULL);
            _exit(1);
        }
        break;
    }
}

static void dlg_expose(void)
{
    if (dlg_kind == D_OPEN || dlg_kind == D_SAVEAS)
        fd_draw();
    else if (dlg_kind == D_ASK)
        ask_draw();
    else if (dlg_kind == D_MSG)
        msg_draw();
}

static void dlg_button(int x, int y, GR_TIMEOUT t)
{
    int i;

    if (dlg_kind == D_OPEN || dlg_kind == D_SAVEAS)
        fd_button(x, y, t);
    else if (dlg_kind == D_ASK) {
        for (i = 0; i < 3; i++)
            if (in_box(x, y, 12 + i * (BTN_W + 5), ASK_H - BTN_H - 10, BTN_W, BTN_H))
                ask_choose(i);
    } else if (dlg_kind == D_MSG) {
        if (in_box(x, y, (260 - BTN_W) / 2, msg_h - BTN_H - 8, BTN_W, BTN_H)) {
            dlg_close();
            after_ask = AFTER_NONE;
        }
    }
}

/* keys while a dialog is up; returns 1 if used */
static int dlg_key(int ch)
{
    switch (dlg_kind) {
    case D_OPEN:
    case D_SAVEAS:
        fd_key(ch);
        return 1;
    case D_ASK:
        if (ch == 'y' || ch == 'Y' || ch == MWKEY_ENTER || ch == '\r')
            ask_choose(0);
        else if (ch == 'n' || ch == 'N')
            ask_choose(1);
        else if (ch == MWKEY_ESCAPE || ch == 27 || ch == 'c' || ch == 'C')
            ask_choose(2);
        return 1;
    case D_MSG:
        if (ch == MWKEY_ENTER || ch == '\r' || ch == MWKEY_ESCAPE || ch == 27) {
            dlg_close();
            after_ask = AFTER_NONE;
        }
        return 1;
    }
    return 0;
}

/* keys while the File menu is open; returns 1 if used */
static int fm_key(int ch)
{
    if (!fmenu)
        return 0;
    if (ch == MWKEY_UP)
        fm_step(-1);
    else if (ch == MWKEY_DOWN)
        fm_step(1);
    else if ((ch == MWKEY_ENTER || ch == '\r') && fm_sel >= 0)
        fm_command(fm_sel);
    else if ((ch == MWKEY_LEFT || ch == MWKEY_RIGHT) && fm_which != MN_POPUP) {
        int other = fm_which == MN_FILE ? MN_EDIT : MN_FILE;

        fm_close();
        fm_open_at(other, 0, 0);
        fm_step(1);
    }
    else if (ch == MWKEY_ESCAPE || ch == 27 || ch == MWKEY_F10)
        fm_close();
    return 1;
}

/* ----- SX-ELKS: mouse in the text: click, drag to select, right-click ----- */

/* BUTTON_UP too: then a press grabs the mouse for the text area, instead
   of passing on to the window manager's frame, and a drag reaches us */
#define TEXT_EVENTS (GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN | \
                     GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_WHEEL)

/* the text position at x, y in the text area, kept inside the document;
   above or below the text it is the line just past the visible ones */
static void text_pos(int x, int y, unsigned short *pl, unsigned short *pc)
{
    int top = TOP_MARGIN - LINE_HEIGHT + 2;
    int line, col, len;

    if (wrap_on) {              /* SX-Linux: find the row's line */
        unsigned short st[WRAP_MAXR];
        int r = scroll_row, n, rows = visible_rows_count();

        line = first_visible_line();
        n = y < top ? -1 : (y - top) / LINE_HEIGHT;
        row_move(&line, &r, n > rows ? rows : n);   /* rows: dragged below */
        n = line_split((unsigned short)line, st, &len);
        col = st[r] + (x - LEFT_MARGIN + CHAR_WIDTH / 2) / CHAR_WIDTH;
        if (col < st[r]) {
            col = st[r];
        }
        if (col > wrap_row_end(st, n, r, len)) {
            col = wrap_row_end(st, n, r, len);
        }
        *pl = (unsigned short)line;
        *pc = (unsigned short)col;
        return;
    }

    if (y < top) {
        line = first_visible_line() - 1;
    } else {
        line = first_visible_line() + (y - top) / LINE_HEIGHT;
        if (line - first_visible_line() >= visible_rows_count()) {
            line = first_visible_line() + visible_rows_count();
        }
    }
    if (line >= (int)line_count) {
        line = line_count - 1;
    }
    if (line < 0) {
        line = 0;
    }
    col = scroll_x + (x - LEFT_MARGIN + CHAR_WIDTH / 2) / CHAR_WIDTH;
    if (x < LEFT_MARGIN) {
        col = scroll_x - 1;     /* dragged off the left: scroll back */
    }
    if (col < 0) {
        col = 0;
    }
    len = c_strlen_u(cache_get_line((unsigned short)line));
    if (col > len) {
        col = len;
    }
    *pl = (unsigned short)line;
    *pc = (unsigned short)col;
}

static void set_cursor(unsigned short l, unsigned short c)
{
#if SXLINUX
    undo_close();
#endif
    cy = l;
    load_edit_line(cy);
    cx = c > edit_len ? edit_len : c;
}

/* clear and draw the visible lines from a to b (either order) */
static void repaint_lines(unsigned short a, unsigned short b)
{
    unsigned short l;

    if (a > b) {
        l = a; a = b; b = l;
    }
    for (l = a; l <= b && l < line_count; l++) {
        if (line_is_visible(l)) {
            if (wrap_on) {
                clear_line_rows(l);
            } else {
                clear_text_row_y(line_baseline_y(l));
            }
            draw_text_line_no_clear(l);
        }
    }
}

static void text_button_down(GR_EVENT_BUTTON *e)
{
    unsigned short l, c, l1, c1, l2, c2;
    unsigned short old_cx = cx, old_cy = cy;
    int had, in_sel = 0;

    if (e->y > WIN_H - LINE_HEIGHT - 4 - SB_W) {
        return;                 /* the bottom scroll bar and the status bar */
    }
    text_pos(e->x, e->y, &l, &c);
    had = sel_range(&l1, &c1, &l2, &c2);
    if (had) {
        in_sel = (l > l1 || (l == l1 && c >= c1)) &&
                 (l < l2 || (l == l2 && c <= c2));
    }
    if (e->changebuttons & GR_BUTTON_R) {
        /* a click outside the selection moves the cursor there first */
        if (!in_sel) {
            sel_on = 0;
            set_cursor(l, c);
            if (had) {
                repaint_lines(l1, l2);
            } else {
                retype_cursor_char_no_rect(old_cy, old_cx);
            }
            draw_cursor();
        }
        fm_open_at(MN_POPUP, e->x, e->y + MBAR_H);
        return;
    }
    if (!(e->changebuttons & GR_BUTTON_L)) {
        return;
    }
    sel_on = 0;
    set_cursor(l, c);
    if (had) {
        repaint_lines(l1, l2);
    } else {
        retype_cursor_char_no_rect(old_cy, old_cx);
    }
    draw_cursor();
    /* a drag from here selects */
    sel_on = 1;
    sel_line = cy;
    sel_col = cx;
    dragging = 1;
    GrSelectEvents(win, TEXT_EVENTS | GR_EVENT_MASK_MOUSE_MOTION);
}

static void text_drag(int x, int y)
{
    unsigned short l, c, old_cy = cy;
    int old_scroll_y = scroll_y, old_row = scroll_row;

    text_pos(x, y, &l, &c);
    if (l == cy && c == cx) {
        return;
    }
    set_cursor(l, c);
    keep_cursor_visible();
    if (scroll_y != old_scroll_y || scroll_row != old_row || scroll_x != drawn_x) {
        redraw();
        return;
    }
    repaint_lines(old_cy, cy);
    draw_cursor();
}

static void text_button_up(void)
{
    unsigned short l1, c1, l2, c2;

    dragging = 0;
    GrSelectEvents(win, TEXT_EVENTS);
    if (!sel_range(&l1, &c1, &l2, &c2)) {
        sel_on = 0;
    }
}

/* ---------- Nano-X setup and main ---------- */

/* ---------- SX-ELKS: scroll bar and mouse wheel ---------- */

static int sb_h;                /* height: the text rows, not the status line */
static int sb_drag = -1;        /* dragging the thumb: where it was taken */
static int sb_rep;              /* an arrow or the track held: lines per step */
static int sb_rep_count;
#define SB_EVENTS   (GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN | \
                     GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_WHEEL)

#if SXLINUX
#include "mdview.c"
#endif

/* the rows the window shows */
static int sb_vis(void)
{
#if SXLINUX
    if (md_on)
        return md_vis();
#endif
    return visible_rows_count();
}

/*
 * The scroll bar's numbers: where the window's top is, the furthest it
 * goes, and the whole text. They count the preview's rows, or the text's
 * lines; with word wrap 16ths of a line, since counting the rows of the
 * whole text would mean reading and splitting all of it.
 */
#define SB_PART     16
static void sb_numbers(long *first, long *max, long *total)
{
    int l, r;

#if SXLINUX
    if (md_on) {
        *first = md_first;
        *total = md_nrows;
        *max = *total - md_vis();
        return;
    }
#endif
    *first = first_visible_line();
    *total = line_count;
    *max = *total - visible_rows_count();
    if (wrap_on) {
        *first = *first * SB_PART + scroll_row * SB_PART /
                 line_rows((unsigned short)*first);
        *total *= SB_PART;
        last_top(&l, &r);
        *max = (long)l * SB_PART + r * SB_PART / line_rows((unsigned short)l);
    }
}

static void sb_thumb(int *ty, int *th)
{
    int track = sb_h - 2 * SB_W;
    long first, max, total;

    *th = 0;
    *ty = SB_W;
    sb_numbers(&first, &max, &total);
    if (max <= 0 || track < 8)
        return;
    *th = track * (total - max) / total;
    if (*th < 8)
        *th = 8;
    if (first > max)
        first = max;
    *ty = SB_W + (track - *th) * first / max;
}

static void sb_raised(int x, int y, int w, int h)
{
#if SXLINUX
    ui_fill(sbar, C_FACE, x + 1, y + 1, w - 3, h - 3);  /* inside the edges */
#else
    ui_fill(sbar, C_FACE, x, y, w, h);
#endif
    GrSetGCForeground(ugc, C_WHITE);
    GrLine(sbar, ugc, x, y, x + w - 2, y);
    GrLine(sbar, ugc, x, y, x, y + h - 2);
    GrSetGCForeground(ugc, C_BLACK);
    GrLine(sbar, ugc, x, y + h - 1, x + w - 1, y + h - 1);
    GrLine(sbar, ugc, x + w - 1, y, x + w - 1, y + h - 1);
    GrSetGCForeground(ugc, C_SHADOW);
    GrLine(sbar, ugc, x + 1, y + h - 2, x + w - 2, y + h - 2);
    GrLine(sbar, ugc, x + w - 2, y + 1, x + w - 2, y + h - 2);
}

/* draw it; unless forced, only when the thumb has moved or changed size */
static void sb_draw(int force)
{
    static int last_ty = -1, last_th = -1;
    int ty, th, k, c = SB_W / 2 - 1;
#if SXLINUX
    int oty = last_ty, oth = last_th, bot = sb_h - SB_W;
#endif

    if (!sbar || sb_h < 2 * SB_W)
        return;
    sb_thumb(&ty, &th);
    if (!force && ty == last_ty && th == last_th)
        return;
    last_ty = ty;
    last_th = th;
#if SXLINUX
    /*
     * Each pixel once, in its final colour (the server may paint between
     * two requests, and a track cleared under the thumb flickered), and
     * when only the thumb moved, only the track where it was: the whole
     * bar for each turn of the wheel was about a fifth of a scroll's
     * time on the laptop.
     */
    if (!force && oth > 0 && th > 0) {
        int a = oty, b = oty + oth;
        if (a < ty)
            ui_fill(sbar, GR_RGB(224, 224, 224), 0, a, SB_W,
                    (b < ty ? b : ty) - a);
        if (b > ty + th) {
            a = a > ty + th ? a : ty + th;
            ui_fill(sbar, GR_RGB(224, 224, 224), 0, a, SB_W, b - a);
        }
        sb_raised(0, ty, SB_W, th);
        return;
    }
    if (!th)
        ui_fill(sbar, GR_RGB(224, 224, 224), 0, SB_W, SB_W, bot - SB_W);
    else {
        if (ty > SB_W)
            ui_fill(sbar, GR_RGB(224, 224, 224), 0, SB_W, SB_W, ty - SB_W);
        if (ty + th < bot)
            ui_fill(sbar, GR_RGB(224, 224, 224), 0, ty + th, SB_W,
                    bot - ty - th);
    }
#else
    ui_fill(sbar, GR_RGB(224, 224, 224), 0, SB_W, SB_W, sb_h - 2 * SB_W);
#endif
    sb_raised(0, 0, SB_W, SB_W);
    sb_raised(0, sb_h - SB_W, SB_W, SB_W);
    GrSetGCForeground(ugc, C_BLACK);
    for (k = 0; k < 4; k++) {
        GrLine(sbar, ugc, c - k, 6 + k, c + k, 6 + k);
        GrLine(sbar, ugc, c - k, sb_h - 7 - k, c + k, sb_h - 7 - k);
    }
    if (th)
        sb_raised(0, ty, SB_W, th);
}

/* show the text from this line and row (the cursor stays where it is) */
static void scroll_to(int line, int row)
{
    int old = first_visible_line(), old_row = scroll_row;

#if SXLINUX
    if (md_on) {
        md_scroll_to(line);
        return;
    }
#endif
    top_set(line, row);
    if (first_visible_line() == old && scroll_row == old_row)
        return;
#if SXLINUX
    if (scroll_copy(old, old_row)) {
        draw_cursor();
        sb_draw(0);
        GrFlush();
        return;
    }
#endif
    redraw();
}

/* move the text by d rows */
static void scroll_by(int d)
{
    int line = first_visible_line(), row = scroll_row;

#if SXLINUX
    if (md_on) {
        md_scroll_to(md_first + d);
        return;
    }
#endif
    row_move(&line, &row, d);
    scroll_to(line, row);
}

static void sb_button_down(int y)
{
    int ty, th, vis = sb_vis();

    sb_rep_count = 0;
    sb_thumb(&ty, &th);
    if (y < SB_W)
        sb_rep = -1;
    else if (y >= sb_h - SB_W)
        sb_rep = 1;
    else if (th && y < ty)
        sb_rep = -(vis - 1);
    else if (th && y >= ty + th)
        sb_rep = vis - 1;
    else if (th) {
        sb_drag = y - ty;       /* motion events only while dragging */
        GrSelectEvents(sbar, SB_EVENTS | GR_EVENT_MASK_MOUSE_MOTION);
        return;
    } else
        return;
    scroll_by(sb_rep);
}

static void sb_motion(int y)
{
    int ty, th, track = sb_h - 2 * SB_W, line;
    long first, max, total;

    sb_thumb(&ty, &th);
    sb_numbers(&first, &max, &total);
    if (max <= 0 || track - th <= 0)
        return;
    first = (y - sb_drag - SB_W) * max / (track - th);
    if (first < 0)
        first = 0;
    if (first > max)
        first = max;
#if SXLINUX
    if (md_on) {
        md_scroll_to((int)first);
        return;
    }
#endif
    if (!wrap_on) {
        scroll_to((int)first, 0);
        return;
    }
    line = (int)(first / SB_PART);
    scroll_to(line, (int)(first % SB_PART) * line_rows((unsigned short)line) / SB_PART);
}

/*
 * SX-ELKS: the bottom scroll bar, for lines longer than the window. It
 * moves the view HSTEP columns per arrow click (each step redraws the
 * text, which is slow on a 386SX), a page per click in the track, or to
 * where the thumb is dragged. Its width is the longest line on screen.
 */
static GR_WINDOW_ID hbar;
static int hb_w;
static int sb_horiz;            /* the held arrow is the bottom bar's */

static int hb_total(void)
{
    int n = long_len + 1;       /* +1: room for the cursor after the end */

    if (wrap_on) {
        return visible_cols_count();    /* nothing to scroll sideways */
    }
    if (n < scroll_x + visible_cols_count())
        n = scroll_x + visible_cols_count();
    return n;
}

static void hb_thumb(int *tx, int *tw)
{
    int vis = visible_cols_count(), track = hb_w - 2 * SB_W;
    int n = hb_total(), max = n - vis;

    *tw = 0;
    *tx = SB_W;
    if (max <= 0 || track < 8)
        return;
    *tw = (long)track * vis / n;
    if (*tw < 8)
        *tw = 8;
    *tx = SB_W + (long)(track - *tw) * scroll_x / max;
}

static void hb_raised(int x, int y, int w, int h)
{
    ui_fill(hbar, C_FACE, x, y, w, h);
    GrSetGCForeground(ugc, C_WHITE);
    GrLine(hbar, ugc, x, y, x + w - 2, y);
    GrLine(hbar, ugc, x, y, x, y + h - 2);
    GrSetGCForeground(ugc, C_BLACK);
    GrLine(hbar, ugc, x, y + h - 1, x + w - 1, y + h - 1);
    GrLine(hbar, ugc, x + w - 1, y, x + w - 1, y + h - 1);
    GrSetGCForeground(ugc, C_SHADOW);
    GrLine(hbar, ugc, x + 1, y + h - 2, x + w - 2, y + h - 2);
    GrLine(hbar, ugc, x + w - 2, y + 1, x + w - 2, y + h - 2);
}

static void hb_draw(int force)
{
    static int last_tx = -1, last_tw = -1;
    int tx, tw, k, c = SB_W / 2 - 1;

    if (!hbar || hb_w < 2 * SB_W)
        return;
    hb_thumb(&tx, &tw);
    if (!force && tx == last_tx && tw == last_tw)
        return;
    last_tx = tx;
    last_tw = tw;
    ui_fill(hbar, GR_RGB(224, 224, 224), SB_W, 0, hb_w - 2 * SB_W, SB_W);
    hb_raised(0, 0, SB_W, SB_W);
    hb_raised(hb_w - SB_W, 0, SB_W, SB_W);
    GrSetGCForeground(ugc, C_BLACK);
    for (k = 0; k < 4; k++) {   /* a left and a right arrow */
        GrLine(hbar, ugc, 6 + k, c - k, 6 + k, c + k);
        GrLine(hbar, ugc, hb_w - 7 - k, c - k, hb_w - 7 - k, c + k);
    }
    if (tw)
        hb_raised(tx, 0, tw, SB_W);
}

/* show the text from column 'first' (the cursor stays where it is) */
static void hscroll_to(int first)
{
    int max = hb_total() - visible_cols_count();

    if (first > max)
        first = max;
    if (first < 0)
        first = 0;
    if (first == scroll_x)
        return;
    scroll_x = first;
    redraw();
}

static void hb_button_down(int x)
{
    int tx, tw, vis = visible_cols_count();

    sb_rep_count = 0;
    hb_thumb(&tx, &tw);
    if (x < SB_W)
        sb_rep = -HSTEP;
    else if (x >= hb_w - SB_W)
        sb_rep = HSTEP;
    else if (tw && x < tx)
        sb_rep = -(vis - HSTEP);
    else if (tw && x >= tx + tw)
        sb_rep = vis - HSTEP;
    else if (tw) {
        sb_drag = x - tx;
        sb_horiz = 1;
        GrSelectEvents(hbar, SB_EVENTS | GR_EVENT_MASK_MOUSE_MOTION);
        return;
    } else
        return;
    sb_horiz = 1;
    hscroll_to(scroll_x + sb_rep);
}

static void hb_motion(int x)
{
    int tx, tw, track = hb_w - 2 * SB_W;
    int max = hb_total() - visible_cols_count();

    hb_thumb(&tx, &tw);
    if (max <= 0 || track - tw <= 0)
        return;
    hscroll_to((int)((long)(x - sb_drag - SB_W) * max / (track - tw)));
}

static void sb_place(void)
{
    /* the text rows' height: above the bottom bar and the status line */
    sb_h = WIN_H - LINE_HEIGHT - 3 - SB_W;
    if (sb_h < 2 * SB_W)
        sb_h = 2 * SB_W;
    GrMoveWindow(sbar, WIN_W, MBAR_H);
    GrResizeWindow(sbar, SB_W, sb_h);
    hb_w = WIN_W;
    GrMoveWindow(hbar, 0, MBAR_H + sb_h);
    GrResizeWindow(hbar, hb_w, SB_W);
}

static int nx_init(void)
{
    GR_FONT_INFO    fi;
    GR_FONT_ID      regFont;

    if (GrOpen() < 0) {
        return -1;
    }
#if SXLINUX
    theme_load();
#endif

    regFont = GrCreateFontEx(GR_FONT_SYSTEM_FIXED, 0, 0, NULL);
    GrGetFontInfo(regFont, &fi);
    CHAR_WIDTH = fi.maxwidth;
    LINE_HEIGHT = fi.height;
#if SXLINUX
    text_ascent = fi.baseline;
#endif
    WIN_W = COLS * CHAR_WIDTH;
    WIN_H = LINES * LINE_HEIGHT;

    /* SX-ELKS: a frame with the menu bar above the text area */
    frame = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, TITLE, GR_ROOT_WINDOW_ID,
        -1, -1, WIN_W + SB_W, WIN_H + MBAR_H, C_FACE);
    mbar = GrNewWindow(frame, 0, 0, WIN_W + SB_W, MBAR_H, 0, C_FACE, 0);
    win = GrNewWindow(frame, 0, MBAR_H, WIN_W, WIN_H, 0, BGCOLOR, 0);
    sb_h = WIN_H - LINE_HEIGHT - 3 - SB_W;
    sbar = GrNewWindow(frame, WIN_W, MBAR_H, SB_W, sb_h, 0, C_FACE, 0);
    hb_w = WIN_W;
    hbar = GrNewWindow(frame, 0, MBAR_H + sb_h, hb_w, SB_W, 0, C_FACE, 0);

    if (frame == 0 || win == 0) {
        GrClose();
        return -1;
    }

    ugc = GrNewGC();
    GrSetGCUseBackground(ugc, GR_FALSE);
    {
        GR_SIZE w, h, b;

        GrGetGCTextSize(ugc, "Ay", 2, GR_TFASCII, &w, &h, &b);
        ufont_h = h;
    }

    gc = GrNewGC();
    if (gc == 0) {
        GrClose();
        return -1;
    }

    GrSetGCFont(gc, regFont);
    GrSetGCForeground(gc, FGCOLOR);
    GrSetGCBackground(gc, BGCOLOR);

    GrSelectEvents(win, TEXT_EVENTS);
    GrSelectEvents(sbar, SB_EVENTS);
    GrSelectEvents(hbar, SB_EVENTS);
    GrSelectEvents(mbar, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN);
    GrSelectEvents(frame, GR_EVENT_MASK_KEY_DOWN | GR_EVENT_MASK_CLOSE_REQ |
                   GR_EVENT_MASK_UPDATE);

    GrMapWindow(win);
    GrMapWindow(sbar);
    GrMapWindow(hbar);
    GrMapWindow(mbar);
    GrMapWindow(frame);
    set_title();
    return 0;
}

int main(int argc, char **argv)
{
    GR_EVENT ev;
    int quit;
    unsigned short old_cx;
    unsigned short old_cy;
    int old_scroll_y, old_row;

    current_file[0] = '\0';

    if (argc > 1) {
        if (strcmp(argv[1], "-h") == 0) {
            printf("nxedit - ELKS/Nano-X swap-backed editor\n");
            printf("Usage: nxedit [file]\n");
            printf("Controls: arrows, Home/End, PgUp/PgDn, Ctrl-N new, Ctrl-O open,\n"
                   "Ctrl-S save, Ctrl-W word wrap, Ctrl-E Markdown preview,\n"
                   "F10 File menu\n");
            return 0;
        }

        strncpy(current_file, argv[1], sizeof(current_file) - 1);
        current_file[sizeof(current_file) - 1] = '\0';
    }

    if (swap_open_file() < 0) {
        fprintf(stderr, "nxedit: cannot open unique swap file\n");
        return 1;
    }
    wrap_load();

    if (current_file[0] != '\0') {
        load_file(current_file);
    } else {
        doc_new_empty();
    }

    if (nx_init() < 0) {
        fprintf(stderr, "nxedit: cannot open Nano-X\n");
        swap_close_file();
        return 1;
    }

    quit = 0;

    while (!quit && !quit_now) {
        if (sb_rep)             /* a scroll arrow held: wait, then repeat */
            GrGetNextEventTimeout(&ev, sb_rep_count ? 60L : 350L);
        else
            GrGetNextEvent(&ev);

        switch (ev.type) {
        case GR_EVENT_TYPE_TIMEOUT:
            if (sb_rep) {
                sb_rep_count++;
                if (sb_horiz)
                    hscroll_to(scroll_x + sb_rep);
                else
                    scroll_by(sb_rep);
            }
            break;

        case GR_EVENT_TYPE_EXPOSURE:
            if (ev.exposure.wid == sbar)
                sb_draw(1);
            else if (ev.exposure.wid == hbar)
                hb_draw(1);
            else if (ev.exposure.wid == win)
                redraw();
            else if (ev.exposure.wid == mbar)
                draw_mbar();
            else if (fmenu && ev.exposure.wid == fmenu)
                fm_draw();
            else if (dlg && ev.exposure.wid == dlg)
                dlg_expose();
            break;

        case GR_EVENT_TYPE_BUTTON_DOWN:
            if (ev.button.changebuttons &
                (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
                /* the wheel: three rows at a time */
                if (dlg_kind == D_NONE && !fmenu)
                    scroll_by((ev.button.changebuttons & GR_BUTTON_SCROLLUP) ? -3 : 3);
#if SXLINUX
                else if (dlg_kind == D_OPEN || dlg_kind == D_SAVEAS)
                    fd_wheel((ev.button.changebuttons & GR_BUTTON_SCROLLUP) ? -3 : 3);
#endif
                break;
            }
            GrSetFocus(frame);          /* a click makes the editor active */
            if (dlg && ev.button.wid == dlg) {
                dlg_button(ev.button.x, ev.button.y, ev.button.time);
            } else if (dlg_kind != D_NONE) {
                break;                  /* the dialog has to be answered */
            } else if (fmenu && ev.button.wid == fmenu) {
                int i = fm_hit(ev.button.y);
                if (i >= 0)
                    fm_command(i);
            } else if (ev.button.wid == mbar) {
                if (fmenu)
                    fm_close();
                else if (ev.button.x < 38)
                    fm_open();
                else if (ev.button.x < 74)
                    fm_open_at(MN_EDIT, 0, 0);
            } else if (ev.button.wid == win) {
                if (fmenu)
                    fm_close();
#if SXLINUX
                else if (md_on) {       /* only the menu, to leave it */
                    if (ev.button.changebuttons & GR_BUTTON_R)
                        fm_open_at(MN_POPUP, ev.button.x, ev.button.y + MBAR_H);
                }
#endif
                else
                    text_button_down(&ev.button);
            } else if (ev.button.wid == sbar) {
                if (fmenu)
                    fm_close();
                else {
                    sb_horiz = 0;
                    sb_button_down(ev.button.y);
                }
            } else if (ev.button.wid == hbar) {
                if (fmenu)
                    fm_close();
                else
                    hb_button_down(ev.button.x);
            }
            break;

        case GR_EVENT_TYPE_BUTTON_UP:
            sb_rep = 0;
            if (sb_drag >= 0) {
                sb_drag = -1;
                GrSelectEvents(sbar, SB_EVENTS);
                GrSelectEvents(hbar, SB_EVENTS);
            }
            if (dragging)
                text_button_up();
            break;

        case GR_EVENT_TYPE_MOUSE_MOTION:
            if (fmenu && ev.mouse.wid == fmenu)
                fm_select(fm_hit(ev.mouse.y));
            else if (dragging && ev.mouse.wid == win)
                text_drag(ev.mouse.x, ev.mouse.y);
            else if (sb_drag >= 0 && ev.mouse.wid == sbar)
                sb_motion(ev.mouse.y);
            else if (sb_drag >= 0 && ev.mouse.wid == hbar)
                hb_motion(ev.mouse.x);
            break;

        case GR_EVENT_TYPE_KEY_DOWN:
            if (dlg_kind != D_NONE) {
                dlg_key(ev.keystroke.ch);
                break;
            }
            if (fm_key(ev.keystroke.ch))
                break;
            if (ev.keystroke.ch == MWKEY_F10) {
                fm_open();
                fm_step(1);
                break;
            }
#if SXLINUX
            if (ev.keystroke.ch == 23 || ev.keystroke.ch == 5) {
                /* Ctrl+W and Ctrl+E, also in the preview */
                edit_command(ev.keystroke.ch == 23 ? E_WRAP : E_PREVIEW);
                redraw();
                break;
            }
            if (md_on) {
                md_key(ev.keystroke.ch);
                break;
            }
#endif
            old_cx = cx;
            old_cy = cy;
            old_scroll_y = scroll_y;
            old_row = scroll_row;
            quit = handle_key(&ev.keystroke);
            repaint_after_key(old_cx, old_cy, old_scroll_y, old_row);
            break;

        case GR_EVENT_TYPE_CLOSE_REQ:
            if (dlg_kind == D_NONE)
                file_command(M_EXIT);
            break;

        case GR_EVENT_TYPE_UPDATE:
            /* maximized, restored or resized by the window manager */
            if (ev.update.wid == frame && ev.update.utype == GR_UPDATE_SIZE &&
                ev.update.height > MBAR_H + 3 * LINE_HEIGHT) {
                WIN_W = ev.update.width - SB_W;
                WIN_H = ev.update.height - MBAR_H;
                if (fmenu)
                    fm_close();
                GrResizeWindow(mbar, WIN_W + SB_W, MBAR_H);
                GrResizeWindow(win, WIN_W, WIN_H);
                sb_place();
                keep_cursor_visible();
#if SXLINUX
                if (md_on)
                    md_layout();        /* rows as wide as the window now */
#endif
                GrClearWindow(win, GR_TRUE);
                draw_mbar();
            }
            break;

        default:
            break;
        }
    }

    flush_edit_line();

    if (gc != 0) {
        GrDestroyGC(gc);
    }

    GrClose();
    swap_close_file();

    return 0;
}