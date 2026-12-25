/*
 * sxfiles - Files, the SX-ELKS file manager.
 *
 * A window with a menu bar (File, Edit, View), an Up button and the path
 * of the folder, a row of tabs, and the folder's contents as a list
 * (icon, name, size). View > Two Panes shows two folders side by side
 * (off at start, as Josh asked); each tab remembers both folders.
 *
 * Mouse: click selects, double-click opens (a folder opens in place, a
 * text file in the Text Editor, a .jpg in the Image Viewer, a .pdf in the
 * PDF Reader, a .mid in the
 * Music Player if it is installed, a program runs). Right-click a file,
 * a folder, the empty part of the list or a tab for a menu. A .tar
 * package installs with sxpkg (in a Terminal).
 * The wheel scrolls. Click a tab to switch, "+" for a new tab.
 *
 * Keys: Up/Down/PgUp/PgDn/Home/End move, Enter opens, Backspace goes up,
 * Delete deletes, F2 renames, F5 refreshes, Tab switches panes,
 * Ctrl+C/X/V copy, cut and paste, Ctrl+T new tab, Ctrl+W close tab,
 * with Shift the keys that move select on the way, Space marks the file
 * and moves on, Esc clears the marks,
 * F3 two panes or one, Ctrl+H shows or hides the hidden files (.name),
 * Ctrl+L (or a click on the path) goes to a folder you type, a letter
 * jumps to the next name starting with it. (The ELKS keyboard driver has
 * no F-keys or PgUp/PgDn; those are in the menus too.)
 *
 * View > Two Panes is saved in /etc/sxfiles.panes. View > Set as Home
 * Folder makes the folder shown the one Files opens in (kept in
 * /etc/sxfiles.home); the Home button and View > Home Folder go back to
 * it, or to the user's own home folder when none was set.
 *
 * Drag and drop: drag a name onto a folder or into the other pane, and
 * a question offers Move, Copy or Cancel (dnd_motion, dnd_end). A drag
 * that starts beside or under the names marks rows instead, and draws a
 * box from there to the pointer as the desktop does (mbox_*).
 *
 * Copy and Move work on files and whole folders. Delete asks first.
 * Several can be selected (Shift+click, Ctrl+click, Shift with the arrows,
 * drag over the rows, click the icons, Space, Edit > Select All) for Cut,
 * Copy, Paste, Delete and the other pane. A name that is already where
 * they go asks: Yes, Yes to All, No, Cancel. File > Make Tar File...
 * packs the selection with /bin/tar; a .tar that is not a program package
 * unpacks (double-click or Extract Here).
 *
 *   sxfiles [folder]
 *   sxfiles Trash          the Trash (the desktop's Trash icon)
 *   sxfiles EmptyTrash     the Trash, asking to empty it (its right-click menu)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "nano-X.h"
#include "fileicons.h"

#ifndef BINDIR
#if SXLINUX
#define BINDIR		"/usr/bin/"	/* where the programs are */
#else
#define BINDIR		"/bin/"
#endif
#endif

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)

#define PANES_FILE	user_file("sxfiles.panes")	/* "on": two panes at start */
#define HOME_FILE	user_file("sxfiles.home")	/* the folder Files opens in */
#define MUSIC_PLAYER	"/data/bin/sxmusic"	/* the Store's Music Player */

/* layout */
#define WIN_W0		520
#define WIN_H0		340
#define MBAR_H		20
#define TOOL_Y		MBAR_H
#define TOOL_H		26
#define TAB_Y		(TOOL_Y + TOOL_H)
#define TAB_H		20
#define LIST_Y		(TAB_Y + TAB_H)
#define HEAD_H		16		/* column heads, or the folder in two panes */
#define ROW_H		17
#define STAT_H		18
#define SB_W		16		/* scroll bar */
#define UP_X		4
#define UP_W		24
#define HOME_X		(UP_X + UP_W + 2)	/* the Home button, as wide */
#define PATH_X		(HOME_X + UP_W + 6)	/* the path box */
#define SIZE_W		70		/* size column */

#define PATHLEN		96
#define NAMELEN		32
#define MAXENT		256
#define MAXTABS		6
#define TABMAX_W	110

struct ent {
	char name[NAMELEN];
	long size;
	unsigned short mode;
	unsigned char cut;		/* name too long, shown cut short */
	unsigned char mark;		/* one of several selected */
	unsigned short tref;		/* in the Trash: folder (bit 14) and number */
};

struct pane {
	char path[PATHLEN];
	struct ent *e;
	int n, sel, top;
	int nmark;			/* entries marked: 0 = just sel */
	int anchor;			/* where Shift selects from, while nmark */
	int range;			/* marked with Shift or a drag, not one by one */
	int full;			/* more than MAXENT: some not shown */
	int hidden;			/* files left out: their names start with . */
	int x, w;			/* on screen */
};

struct tab {
	char path[2][PATHLEN];
	int sel[2], top[2];
	int act;			/* the active pane */
};

static struct ent ents[2][MAXENT];
static struct pane panes[2];
static struct tab tabs[MAXTABS];
static int ntabs, cur;			/* tabs, the one shown */
static int act;				/* active pane */
static int two;				/* two panes shown */
static int show_hidden;			/* the .names too (Ctrl+H) */
static int win_w = WIN_W0, win_h = WIN_H0;

static GR_WINDOW_ID win, dlg;
static GR_GC_ID gc, gcb;
#include "sxtheme.h"
#include "sxfield.h"
#include "sxpaint.h"
#include "sxopl.h"
#include "sxusb.h"
#include "sxuser.h"
#include "sxtrash.h"
static int font_h = 13;
#define MENU_WIN	win
#define MENU_W		win_w
#define MENU_H		win_h
#define NMBARS		3
#include "sxmenu.h"

/* tar_is_pkg's last answer (reading the file again for every menu
   redraw is slow); load() forgets it */
static char pkg_path[PATHLEN];
static int pkg_is;

#define WIN_EVENTS (GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN | GR_EVENT_MASK_WHEEL | \
	GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN | \
	GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_UPDATE)

/* dragging over rows marks them: the pane and the row it started on */
static int mark_pane = -1, mark_from, mark_to;
static int mark_x, mark_y, mark_out;	/* held above or below the list: it scrolls */
/* the box drawn from where the drag started to the pointer, as on the
   desktop (XOR, so a second time takes it away) */
static int mbox_x, mbox_y;		/* the start; y counts from the first row */
static int mbox_on;			/* drawn now, at: */
static int mbox_x0, mbox_y0, mbox_x1, mbox_y1;

/* double-click */
static GR_TIMEOUT last_time;
static int last_pane = -1, last_row = -1;

/*
 * Drag and drop: a drag that starts on a name takes the selection (the
 * marked entries if it is one of them, else that one) to a folder in the
 * list or to the other pane; on release Files asks Move, Copy or Cancel.
 * A drag that starts beside the names marks rows, as before. While the
 * drag is on, an XOR frame follows the pointer and another one shows
 * where the files would go (drawn twice = gone).
 */
static int dnd_pane = -1;		/* the button went down on a name here */
static int dnd_on;			/* moved far enough to be a drag */
static int dnd_x0, dnd_y0;		/* where it went down */
static int dnd_gx, dnd_gy, dnd_gw;	/* the frame that follows the pointer */
static int dnd_tp = -1, dnd_trow;	/* the target shown: pane, row or -1 */
static char dnd_to[PATHLEN];		/* where the files go, for the question */
static GR_GC_ID gcx;			/* XOR */

/* scroll bar thumb drag */
static int drag_pane = -1, drag_dy;
/* scroll bar arrow or track held down: it repeats */
static int rep_pane = -1, rep_by, rep_count;
static int scr_cols, scr_rows;		/* screen size */

static char status_msg[64];
static char home[PATHLEN];		/* HOME_FILE, "" if not set */

/* ---------- drawing helpers ---------- */

static const char art_keys[16] = "kbgtrmoldBGCRMyw";
static const GR_COLOR art_cols[16] = {
	GR_RGB(0, 0, 0), GR_RGB(0, 0, 128), GR_RGB(0, 128, 0), GR_RGB(0, 128, 128),
	GR_RGB(128, 0, 0), GR_RGB(128, 0, 128), GR_RGB(128, 64, 0), GR_RGB(192, 192, 192),
	GR_RGB(128, 128, 128), GR_RGB(0, 0, 255), GR_RGB(0, 255, 0), GR_RGB(0, 255, 255),
	GR_RGB(255, 0, 0), GR_RGB(255, 0, 255), GR_RGB(255, 255, 0), GR_RGB(255, 255, 255),
};
static signed char lut[128];

static void init_lut(void)
{
	int i;

	memset(lut, -1, sizeof(lut));
	for (i = 0; i < 16; i++)
		lut[(int)art_keys[i]] = i;
}

/* draw 16x16 art at x,y; '.' stays transparent */
static void draw_art(int x, int y, const char *art)
{
	GR_BITMAP bits[16];
	unsigned int seen = 0;
	int c, i, px, py;

	for (i = 0; i < 256; i++) {
		c = lut[art[i] & 0x7f];
		if (c >= 0)
			seen |= 1U << c;
	}
	for (c = 0; c < 16; c++) {
		if (!(seen & (1U << c)))
			continue;
		memset(bits, 0, sizeof(bits));
		for (py = 0, i = 0; py < 16; py++)
			for (px = 0; px < 16; px++, i++)
				if (lut[art[i] & 0x7f] == c)
					bits[py] |= 0x8000 >> px;
		GrSetGCForeground(gcb, art_cols[c]);
		GrBitmap(win, gcb, x, y, 16, 16, bits);
	}
}

static void fill(GR_WINDOW_ID w, GR_COLOR col, int x, int y, int wd, int ht)
{
	GrSetGCForeground(gc, col);
	GrFillRect(w, gc, x, y, wd, ht);
}

static void hline(GR_WINDOW_ID w, GR_COLOR col, int x0, int x1, int y)
{
	GrSetGCForeground(gc, col);
	GrLine(w, gc, x0, y, x1, y);
}

static void vline(GR_WINDOW_ID w, GR_COLOR col, int x, int y0, int y1)
{
	GrSetGCForeground(gc, col);
	GrLine(w, gc, x, y0, x, y1);
}

static void box3d(GR_WINDOW_ID w, int x, int y, int wd, int ht, GR_COLOR tl, GR_COLOR br)
{
	hline(w, tl, x, x + wd - 1, y);
	vline(w, tl, x, y, y + ht - 1);
	hline(w, br, x, x + wd - 1, y + ht - 1);
	vline(w, br, x + wd - 1, y, y + ht - 1);
}

static void raised(GR_WINDOW_ID w, int x, int y, int wd, int ht)
{
	box3d(w, x, y, wd, ht, C_WHITE, C_BLACK);
	box3d(w, x + 1, y + 1, wd - 2, ht - 2, C_FACE, C_DKGRAY);
}

static void sunken(GR_WINDOW_ID w, int x, int y, int wd, int ht)
{
	box3d(w, x, y, wd, ht, C_DKGRAY, C_WHITE);
	box3d(w, x + 1, y + 1, wd - 2, ht - 2, C_BLACK, C_FACE);
}

static int text_width(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, strlen(s), GR_TFASCII, &w, &h, &b);
	return w;
}

static void text(GR_WINDOW_ID w, GR_COLOR col, int x, int y, const char *s)
{
	GrSetGCForeground(gc, col);
	GrText(w, gc, x, y, (void *)s, strlen(s), GR_TFASCII | GR_TFTOP);
}

/* text cut short with "..." to fit in width */
static void text_fit(GR_WINDOW_ID w, GR_COLOR col, int x, int y, const char *s, int width)
{
	char buf[NAMELEN + 4];
	int n = strlen(s);

	if (text_width(s) <= width) {
		text(w, col, x, y, s);
		return;
	}
	if (n > NAMELEN)
		n = NAMELEN;
	while (n > 0) {
		memcpy(buf, s, n);
		strcpy(buf + n, "...");
		if (text_width(buf) <= width)
			break;
		n--;
	}
	if (n > 0)
		text(w, col, x, y, buf);
}

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

/* ---------- paths and folders ---------- */

/* dir + "/" + name into out */
static int join(char *out, const char *dir, const char *name)
{
	int n = strlen(dir);

	if (n + 1 + (int)strlen(name) >= PATHLEN)
		return -1;
	strcpy(out, dir);
	if (n == 0 || dir[n - 1] != '/')
		strcat(out, "/");
	strcat(out, name);
	return 0;
}

/* the last part of a path */
static const char *base(const char *path)
{
	const char *p = strrchr(path, '/');

	if (!p || (p == path && !p[1]))
		return path;
	return p + 1;
}

/* path of the folder above */
static void parent(char *path)
{
	char *p = strrchr(path, '/');

	if (!p)
		return;
	if (p == path)
		path[1] = '\0';
	else
		*p = '\0';
}

static int is_dir(const struct ent *e)
{
	return S_ISDIR(e->mode);
}

static int ent_cmp(const void *a, const void *b)
{
	const struct ent *x = a, *y = b;
	const char *s = x->name, *t = y->name;
	int c1, c2;

	if (is_dir(x) != is_dir(y))
		return is_dir(x) ? -1 : 1;
	for (;; s++, t++) {
		c1 = *s >= 'A' && *s <= 'Z' ? *s + 32 : *s;
		c2 = *t >= 'A' && *t <= 'Z' ? *t + 32 : *t;
		if (c1 != c2 || !c1)
			return c1 - c2;
	}
}

static void load_trash(int p);

/* read the pane's folder; row 0 is ".." except at / */
static void load(int p)
{
	struct pane *pp = &panes[p];
	DIR *d;
	struct dirent *de;
	struct stat st;
	char full[PATHLEN];
	struct ent *e;

	pp->e = ents[p];
	pp->n = 0;
	pp->full = 0;
	pp->hidden = 0;
	pp->nmark = 0;
	memset(ents[p], 0, sizeof(ents[p]));	/* no marks left over */
	pkg_path[0] = '\0';
	if (pp->path[0] != '/') {	/* the Trash */
		load_trash(p);
		return;
	}
	if (strcmp(pp->path, "/")) {
		e = &pp->e[pp->n++];
		strcpy(e->name, "..");
		e->mode = S_IFDIR;
		e->size = 0;
		e->cut = 0;
	}
	d = opendir(pp->path);
	if (!d) {
		snprintf(status_msg, sizeof(status_msg), "Can't open %s", pp->path);
		return;
	}
	while ((de = readdir(d)) != NULL) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
			continue;
		/* the trash folders are shown as the Trash instead */
		if (!strcmp(de->d_name, "trash") &&
		    (!strcmp(pp->path, "/") || !strcmp(pp->path, "/data")))
			continue;
#ifdef SXLINUX
		if (de->d_name[0] == '.' && !show_hidden) {
			pp->hidden++;
			continue;
		}
#endif
		if (pp->n >= MAXENT) {
			pp->full = 1;
			break;
		}
		e = &pp->e[pp->n];
		strncpy(e->name, de->d_name, NAMELEN - 1);
		e->name[NAMELEN - 1] = '\0';
		e->cut = strlen(de->d_name) >= NAMELEN;
		e->mode = 0;
		e->size = 0;
		if (!e->cut && join(full, pp->path, de->d_name) == 0 && stat(full, &st) == 0) {
			e->mode = st.st_mode;
			e->size = st.st_size;
		}
		pp->n++;
	}
	closedir(d);
	if (strcmp(pp->path, "/"))
		qsort(pp->e + 1, pp->n - 1, sizeof(struct ent), ent_cmp);
	else
		qsort(pp->e, pp->n, sizeof(struct ent), ent_cmp);
	if (pp->sel >= pp->n)
		pp->sel = pp->n - 1;
	if (pp->sel < 0)
		pp->sel = 0;
}

/* ---------- layout ---------- */

static int list_rows(void)
{
	int r = (win_h - LIST_Y - HEAD_H - STAT_H - 4) / ROW_H;

	return r < 1 ? 1 : r;
}

static void layout(void)
{
	int w;

	if (two) {
		w = (win_w - 4) / 2;
		panes[0].x = 0;
		panes[0].w = w;
		panes[1].x = w + 4;
		panes[1].w = win_w - w - 4;
	} else {
		panes[0].x = 0;
		panes[0].w = win_w;
	}
}

static int npanes(void)
{
	return two ? 2 : 1;
}

/* keep the selection on screen */
static void scroll_to_sel(int p)
{
	struct pane *pp = &panes[p];
	int rows = list_rows();

	if (pp->sel < pp->top)
		pp->top = pp->sel;
	else if (pp->sel >= pp->top + rows)
		pp->top = pp->sel - rows + 1;
	if (pp->top > pp->n - rows)
		pp->top = pp->n - rows;
	if (pp->top < 0)
		pp->top = 0;
}

/* ---------- drawing ---------- */

#if SXLINUX
/* a picture the Image Viewer (sxview) shows */
static int is_picture(const char *name)
{
	static const char *const ext[] = {
		".jpg", ".jpeg", ".jpe", ".png", ".bmp", ".gif", ".pgm", ".ppm",
		".pbm", ".pnm"
	};
	const char *dot = strrchr(name, '.');
	unsigned i;

	if (dot)
		for (i = 0; i < sizeof(ext) / sizeof(ext[0]); i++)
			if (!strcasecmp(dot, ext[i]))
				return 1;
	return 0;
}

/* a document the PDF Reader (sxread) shows */
static int is_pdf(const char *name)
{
	const char *dot = strrchr(name, '.');

	return dot && !strcasecmp(dot, ".pdf");
}

static const char word_processor[] = "/data/bin/sxwrite", spreadsheet[] = "/data/bin/sxsheet",
	presentations[] = "/data/bin/sxshow";

/* the program of the Office package that this is for, or NULL. A .csv file is
 * text too: without the Spreadsheet the Text Editor gets it. */
static const char *office_for(const char *name)
{
	const char *dot = strrchr(name, '.');

	if (!dot)
		return NULL;
	if (!strcasecmp(dot, ".odt") || !strcasecmp(dot, ".docx"))
		return word_processor;
	if (!strcasecmp(dot, ".ods") || !strcasecmp(dot, ".xlsx"))
		return spreadsheet;
	if (!strcasecmp(dot, ".odp") || !strcasecmp(dot, ".pptx") ||
	    !strcasecmp(dot, ".otp") || !strcasecmp(dot, ".ppsx"))
		return presentations;
	return !strcasecmp(dot, ".csv") && access(spreadsheet, X_OK) == 0 ? spreadsheet : NULL;
}
#endif

static const char *icon_for(const struct ent *e)
{
	const char *dot;

	if (!strcmp(e->name, ".."))
		return ic_upfolder16;
	if (is_dir(e))
		return ic_folder16;
	dot = strrchr(e->name, '.');
#if SXLINUX
	if (is_picture(e->name) || (dot && !strcmp(dot, ".sxw")))
		return ic_pic16;
	if (is_pdf(e->name))
		return ic_pdf16;
	if (office_for(e->name))
		return office_for(e->name) == spreadsheet ? ic_sheet16 :
			office_for(e->name) == presentations ? ic_slides16 : ic_letter16;
#else
	if (dot && (!strcmp(dot, ".jpg") || !strcmp(dot, ".jpeg") ||
	            !strcmp(dot, ".JPG") || !strcmp(dot, ".sxw")))
		return ic_pic16;
#endif
	if (e->mode & 0111)
		return ic_exe16;
	if (dot && (!strcmp(dot, ".txt") || !strcmp(dot, ".c") || !strcmp(dot, ".h") ||
	            !strcmp(dot, ".sh") || !strcmp(dot, ".md") || !strcmp(dot, ".cfg") ||
	            !strcmp(dot, ".conf") || !strcmp(dot, ".log") || !strcmp(dot, ".s")))
		return ic_text16;
	return ic_doc16;
}

static void size_text(char *buf, const struct ent *e)
{
	long s = e->size;

	if (is_dir(e))
		strcpy(buf, !strcmp(e->name, "..") ? "" : "Folder");
	else if (s < 10000L)
		sprintf(buf, "%ld bytes", s);
	else if (s < 1024L * 1024L)
		sprintf(buf, "%ld KB", (s + 1023) / 1024);
	else
		sprintf(buf, "%ld.%ld MB", s / (1024L * 1024L), (s % (1024L * 1024L)) * 10 / (1024L * 1024L));
}

static void draw_row(int p, int i)
{
	struct pane *pp = &panes[p];
	int rows = list_rows();
	int y = LIST_Y + HEAD_H + 2 + (i - pp->top) * ROW_H;
	int x = pp->x + 2;
	int w = pp->w - 4 - SB_W;
	int nw = w - SIZE_W - 28;
	char sz[16];
	struct ent *e;
	int on;

	if (i < pp->top || i >= pp->top + rows)
		return;
	fill(win, C_WHITE, x, y, w, ROW_H);
	if (i >= pp->n)
		return;
	e = &pp->e[i];
	on = pp->nmark ? e->mark : i == pp->sel;
	draw_art(x + 3, y, icon_for(e));
	if (on || (pp->nmark && i == pp->sel)) {
		int tw = text_width(e->name) + 4;

		if (tw > nw + 4)
			tw = nw + 4;
		if (on)
			fill(win, (p == act || !two) ? C_SEL : C_DKGRAY, x + 22, y + 1, tw,
			     ROW_H - 2);
		else {		/* several marked: the cursor is a frame */
			GrSetGCForeground(gc, C_DKGRAY);
			GrRect(win, gc, x + 22, y + 1, tw, ROW_H - 2);
		}
	}
	text_fit(win, !on ? C_BLACK : (p == act || !two) ? C_SELTEXT : C_WHITE,
		 x + 24, y + (ROW_H - font_h) / 2, e->name, nw);
	size_text(sz, e);
	text(win, C_BLACK, x + w - 4 - text_width(sz), y + (ROW_H - font_h) / 2, sz);
}

static void draw_scrollbar(int p)
{
	struct pane *pp = &panes[p];
	int rows = list_rows();
	int x = pp->x + pp->w - 2 - SB_W;
	int y = LIST_Y + HEAD_H + 2;
	int h = rows * ROW_H;
	int track = h - 2 * SB_W, th, ty;

	fill(win, C_FACE, x, y, SB_W, h);
	/* the arrows */
	raised(win, x, y, SB_W, SB_W);
	raised(win, x, y + h - SB_W, SB_W, SB_W);
	{
		int cx = x + SB_W / 2 - 1, k;

		for (k = 0; k < 4; k++) {
			hline(win, C_BLACK, cx - k, cx + k, y + 6 + k);
			hline(win, C_BLACK, cx - k, cx + k, y + h - 6 - k - 1);
		}
	}
	if (pp->n <= rows || track < 8)
		return;
	th = track * rows / pp->n;
	if (th < 8)
		th = 8;
	ty = y + SB_W + (long)(track - th) * pp->top / (pp->n - rows);
	fill(win, C_FACE, x, ty, SB_W, th);
	raised(win, x, ty, SB_W, th);
}

/* head: column names, or the folder when there are two panes */
static void draw_head(int p)
{
	struct pane *pp = &panes[p];
	int y = LIST_Y, w = pp->w;

	if (two) {
		fill(win, p == act ? C_CAP : C_DKGRAY, pp->x + 2, y + 2, w - 4, HEAD_H);
		text_fit(win, p == act ? C_CAPTEXT : C_WHITE, pp->x + 6,
			 y + 2 + (HEAD_H - font_h) / 2, pp->path, w - 12);
	} else {
		fill(win, C_FACE, pp->x + 2, y + 2, w - 4, HEAD_H);
		raised(win, pp->x + 2, y + 2, w - 4 - SB_W - SIZE_W, HEAD_H);
		raised(win, pp->x + w - 2 - SB_W - SIZE_W, y + 2, SIZE_W, HEAD_H);
		text(win, C_BLACK, pp->x + 8, y + 2 + (HEAD_H - font_h) / 2, "Name");
		text(win, C_BLACK, pp->x + w - 2 - SB_W - text_width("Size") - 6,
		     y + 2 + (HEAD_H - font_h) / 2, "Size");
	}
}

static void draw_pane(int p)
{
	struct pane *pp = &panes[p];
	int rows = list_rows();
	int y = LIST_Y;
	int i, w = pp->w;
	int lh = HEAD_H + 4 + rows * ROW_H;

	if (!in_paint(pp->x, y, w, lh))
		return;
	sunken(win, pp->x, y, w, lh);
	if (in_paint(pp->x, y, w, HEAD_H + 2))
		draw_head(p);
	for (i = pp->top; i < pp->top + rows; i++)
		if (in_paint(pp->x, y + HEAD_H + 2 + (i - pp->top) * ROW_H, w, ROW_H))
			draw_row(p, i);
	draw_scrollbar(p);
}

static void draw_tool(void)
{
	int y = TOOL_Y + 2;
	struct pane *pp = &panes[act];

	fill(win, C_FACE, 0, TOOL_Y, win_w, TOOL_H);
	raised(win, UP_X, y, UP_W, 22);
	draw_art(UP_X + 4, y + 3, ic_upfolder16);
	raised(win, HOME_X, y, UP_W, 22);
	draw_art(HOME_X + 4, y + 3, ic_home16);
	sunken(win, PATH_X, y, win_w - PATH_X - 4, 22);
	fill(win, C_WHITE, PATH_X + 2, y + 2, win_w - PATH_X - 8, 18);
	text_fit(win, C_BLACK, PATH_X + 6, y + 2 + (18 - font_h) / 2, pp->path,
	         win_w - PATH_X - 18);
}

static void tab_label(int t, char *buf)
{
	const char *p = t == cur ? panes[act].path : tabs[t].path[tabs[t].act];

	strncpy(buf, !strcmp(p, "/") ? "/" : base(p), 15);
	buf[15] = '\0';
}

static int tab_w(int t)
{
	char buf[16];
	int w;

	tab_label(t, buf);
	w = text_width(buf) + 16;
	return w > TABMAX_W ? TABMAX_W : w;
}

/* x of tab t; t == ntabs gives the "+" tab */
static int tab_x(int t)
{
	int i, x = 2;

	for (i = 0; i < t; i++)
		x += tab_w(i) + 1;
	return x;
}

static void draw_tabs(void)
{
	char buf[16];
	int i, x, w, y = TAB_Y;

	fill(win, C_FACE, 0, y, win_w, TAB_H);
	hline(win, C_WHITE, 0, win_w - 1, y + TAB_H - 1);
	for (i = 0; i < ntabs; i++) {
		x = tab_x(i);
		w = tab_w(i);
		tab_label(i, buf);
		if (i == cur) {
			hline(win, C_WHITE, x, x + w - 2, y);
			vline(win, C_WHITE, x, y, y + TAB_H - 1);
			vline(win, C_BLACK, x + w - 1, y + 1, y + TAB_H - 1);
			vline(win, C_DKGRAY, x + w - 2, y + 1, y + TAB_H - 1);
			hline(win, C_FACE, x + 1, x + w - 3, y + TAB_H - 1);
		} else {
			hline(win, C_WHITE, x, x + w - 2, y + 2);
			vline(win, C_WHITE, x, y + 2, y + TAB_H - 2);
			vline(win, C_BLACK, x + w - 1, y + 3, y + TAB_H - 2);
		}
		text_fit(win, C_BLACK, x + 8, y + (TAB_H - font_h) / 2 + (i == cur ? 0 : 1),
		         buf, w - 12);
	}
	if (ntabs < MAXTABS) {
		x = tab_x(ntabs);
		raised(win, x + 2, y + 3, 18, TAB_H - 5);
		hline(win, C_BLACK, x + 7, x + 15, y + 10);
		vline(win, C_BLACK, x + 11, y + 6, y + 14);
	}
}

static void draw_status(void)
{
	struct pane *pp = &panes[act];
	char buf[100], hid[24] = "";
	int y = win_h - STAT_H;
	int files = pp->n - (strcmp(pp->path, "/") && pp->path[0] == '/' ? 1 : 0);

	if (pp->hidden)
		snprintf(hid, sizeof(hid), ", %d hidden", pp->hidden);
	fill(win, C_FACE, 0, y, win_w, STAT_H);
	sunken(win, 2, y + 1, win_w - 4, STAT_H - 2);
	if (status_msg[0])
		strcpy(buf, status_msg);
	else if (pp->nmark > 1)
		snprintf(buf, sizeof(buf), "%d items%s    %d selected", files,
		         pp->full ? " shown" : "", pp->nmark);
	else if (pp->sel >= 0 && pp->sel < pp->n && strcmp(pp->e[pp->sel].name, "..")) {
		char sz[16];

		size_text(sz, &pp->e[pp->sel]);
		snprintf(buf, sizeof(buf), "%d items%s%s    %s  %s", files,
		         pp->full ? " shown" : "", hid, pp->e[pp->sel].name, sz);
	} else
		snprintf(buf, sizeof(buf), "%d items%s%s", files,
		         pp->full ? " shown (the folder has more)" : "", hid);
	text_fit(win, C_BLACK, 6, y + (STAT_H - font_h) / 2, buf, win_w - 12);
}

static void draw_all(void)
{
	int p;

	if (in_paint(0, 0, win_w, MBAR_H))
		mbar_draw();
	if (in_paint(0, TOOL_Y, win_w, TOOL_H))
		draw_tool();
	if (in_paint(0, TAB_Y, win_w, TAB_H))
		draw_tabs();
	if (two)
		fill(win, C_FACE, panes[0].x + panes[0].w, LIST_Y, 4, win_h - LIST_Y - STAT_H);
	for (p = 0; p < npanes(); p++)
		draw_pane(p);
	fill(win, C_FACE, 0, LIST_Y + HEAD_H + 4 + list_rows() * ROW_H, win_w,
	     win_h - STAT_H - (LIST_Y + HEAD_H + 4 + list_rows() * ROW_H));
	if (in_paint(0, win_h - STAT_H, win_w, STAT_H))
		draw_status();
}

static void set_title(void)
{
	GR_WM_PROPERTIES props;
	static char title[48];

	snprintf(title, sizeof(title), "Files - %s", panes[act].path);
	props.flags = GR_WM_FLAGS_TITLE;
	props.title = title;
	GrSetWMProperties(win, &props);
}

/* ---------- tabs and panes ---------- */

static void save_tab(void)
{
	struct tab *t = &tabs[cur];
	int p;

	for (p = 0; p < 2; p++) {
		strcpy(t->path[p], panes[p].path);
		t->sel[p] = panes[p].sel;
		t->top[p] = panes[p].top;
	}
	t->act = act;
}

static void show_tab(int i)
{
	struct tab *t = &tabs[i];
	int p;

	cur = i;
	for (p = 0; p < 2; p++) {
		strcpy(panes[p].path, t->path[p]);
		panes[p].sel = t->sel[p];
		panes[p].top = t->top[p];
		load(p);
	}
	act = two ? t->act : 0;
}

static void switch_tab(int i)
{
	if (i < 0 || i >= ntabs || i == cur)
		return;
	save_tab();
	show_tab(i);
	status_msg[0] = '\0';
	draw_all();
	set_title();
}

static void new_tab(void)
{
	if (ntabs >= MAXTABS) {
		strcpy(status_msg, "No more tabs (6 at most)");
		draw_status();
		return;
	}
	save_tab();
	tabs[ntabs] = tabs[cur];	/* opens on the same folders */
	ntabs++;
	show_tab(ntabs - 1);
	draw_all();
	set_title();
}

static void close_tab(int i)
{
	if (ntabs <= 1)
		return;
	save_tab();
	memmove(&tabs[i], &tabs[i + 1], (ntabs - i - 1) * sizeof(struct tab));
	ntabs--;
	if (cur > i || cur >= ntabs)
		cur = cur > 0 ? cur - 1 : 0;
	show_tab(cur);
	draw_all();
	set_title();
}

static void go(int p, const char *path)
{
	struct pane *pp = &panes[p];
	char old[PATHLEN];

	strcpy(old, pp->path);
	strncpy(pp->path, path, PATHLEN - 1);
	pp->path[PATHLEN - 1] = '\0';
	pp->sel = 0;
	pp->top = 0;
	status_msg[0] = '\0';
	load(p);
	save_tab();
	/* coming up from a folder: select it */
	if (strlen(old) > strlen(pp->path) && !strncmp(old, pp->path, strlen(pp->path))) {
		const char *b = base(old);
		int i;

		for (i = 0; i < pp->n; i++)
			if (!strcmp(pp->e[i].name, b)) {
				pp->sel = i;
				break;
			}
		scroll_to_sel(p);
	}
	draw_all();
	set_title();
}

static void go_up(int p)
{
	char path[PATHLEN];

	if (!strcmp(panes[p].path, "/"))
		return;
	if (panes[p].path[0] != '/') {	/* the Trash: up is / */
		go(p, "/");
		return;
	}
	strcpy(path, panes[p].path);
	parent(path);
	go(p, path);
}

static void refresh(void)
{
	int p;

	for (p = 0; p < npanes(); p++)
		load(p);
	for (p = 0; p < npanes(); p++)
		scroll_to_sel(p);
	draw_all();
}

static void set_active(int p)
{
	int old = act;

	if (p == act || p >= npanes())
		return;
	act = p;
	draw_head(old);		/* the active pane's head and selection are navy */
	draw_head(act);
	draw_row(old, panes[old].sel);
	draw_row(act, panes[act].sel);
	draw_tool();
	draw_tabs();
	draw_status();
	set_title();
}

/*
 * Is this part of the window (window coordinates) on the screen and not
 * under another window or a menu? Then what is drawn there can be moved
 * with GrCopyArea; otherwise the copy would pick up the other window.
 */
static int area_clear(int x, int y, int w, int h)
{
	GR_WINDOW_INFO wi;
	GR_WINDOW_ID id, top;
	int ax = x, ay = y, b;

	GrGetWindowInfo(win, &wi);
	for (id = wi.child; id; id = wi.sibling) {	/* our menus, dialogs */
		GrGetWindowInfo(id, &wi);
		if (wi.realized && wi.x < x + w && wi.x + wi.width > x &&
		    wi.y < y + h && wi.y + wi.height > y)
			return 0;
	}
	for (id = win;; id = wi.parent) {		/* to screen coordinates */
		GrGetWindowInfo(id, &wi);
		ax += wi.x;
		ay += wi.y;
		if (!wi.parent || wi.parent == GR_ROOT_WINDOW_ID)
			break;
	}
	top = id;
	if (ax < 0 || ay < 0 || ax + w > scr_cols || ay + h > scr_rows)
		return 0;
	/* the root's children, top first, down to our frame */
	GrGetWindowInfo(GR_ROOT_WINDOW_ID, &wi);
	for (id = wi.child; id && id != top; id = wi.sibling) {
		GrGetWindowInfo(id, &wi);
		b = wi.bordersize;
		if (wi.realized && wi.x - b < ax + w && wi.x + wi.width + b > ax &&
		    wi.y - b < ay + h && wi.y + wi.height + b > ay)
			return 0;
	}
	return id == top;
}

/*
 * Show the list from row 'top'. A small move copies the rows still shown
 * up or down and draws only the new ones, much quicker than redrawing
 * every row with its icon.
 */
static void set_top(int p, int top)
{
	struct pane *pp = &panes[p];
	int rows = list_rows(), by = top - pp->top, i;
	int x = pp->x + 2, y0 = LIST_Y + HEAD_H + 2, w = pp->w - 4 - SB_W;

	if (!by)
		return;
	if (by >= rows || -by >= rows || !area_clear(x, y0, w, rows * ROW_H)) {
		pp->top = top;
		draw_pane(p);
		return;
	}
	if (by > 0)
		GrCopyArea(win, gc, x, y0, w, (rows - by) * ROW_H,
		           win, x, y0 + by * ROW_H, MWROP_COPY);
	else
		GrCopyArea(win, gc, x, y0 - by * ROW_H, w, (rows + by) * ROW_H,
		           win, x, y0, MWROP_COPY);
	pp->top = top;
	if (by > 0)
		for (i = top + rows - by; i < top + rows; i++)
			draw_row(p, i);
	else
		for (i = top; i < top - by; i++)
			draw_row(p, i);
	draw_scrollbar(p);
}

static void select_row(int p, int i)
{
	struct pane *pp = &panes[p];
	int old = pp->sel, oldtop = pp->top, top;

	if (i < 0)
		i = 0;
	if (i >= pp->n)
		i = pp->n - 1;
	pp->sel = pp->anchor = i;
	scroll_to_sel(p);
	status_msg[0] = '\0';
	top = pp->top;
	pp->top = oldtop;
	draw_row(p, old);		/* not selected now */
	set_top(p, top);
	draw_row(p, i);
	draw_status();
}

/*
 * Several selected: entries carry a mark. Shift with a click or with the
 * keys that move the cursor marks everything from the anchor (the last
 * row picked without Shift) to there, Ctrl+click one more or one less.
 * The ELKS keyboard gives no Ctrl or Shift state, so marks are also made
 * by dragging over rows, by a click on a file's icon (it toggles), with
 * Space (toggles and moves down) or Edit > Select All. A plain click, or
 * Esc, clears them. An arrow key without Shift clears the marks of Shift
 * or a drag; among marks made one by one it only moves the cursor (a
 * frame then), so Space can mark more.
 */
static int can_mark(struct pane *pp, int i)
{
	return i >= 0 && i < pp->n && strcmp(pp->e[i].name, "..") && !pp->e[i].cut &&
	       pp->path[0] == '/';	/* not in the Trash view */
}

static void unmark(int p)
{
	struct pane *pp = &panes[p];
	int i;

	if (!pp->nmark)
		return;
	pp->nmark = pp->range = 0;
	for (i = 0; i < pp->n; i++)
		if (pp->e[i].mark) {
			pp->e[i].mark = 0;
			draw_row(p, i);
		}
	draw_row(p, pp->sel);
	draw_status();
}

static void mark_toggle(int p, int i)
{
	struct pane *pp = &panes[p];
	int old = pp->sel;

	if (!can_mark(pp, i))
		return;
	if (!pp->nmark && old != i && can_mark(pp, old)) {
		pp->e[old].mark = 1;	/* the one selected so far stays */
		pp->nmark = 1;
	}
	pp->e[i].mark = !pp->e[i].mark;
	pp->nmark += pp->e[i].mark ? 1 : -1;
	pp->sel = pp->anchor = i;
	pp->range = 0;
	status_msg[0] = '\0';
	draw_row(p, old);
	draw_row(p, i);
	draw_status();
}

/* XOR the box of a drag over rows. It belongs to the list, not to the
   window, so it scrolls with the names; sides outside the list aren't
   drawn. Anything that draws in the list has to take it away first. */
static void mbox_draw(void)
{
	struct pane *pp = &panes[mark_pane];
	int lx = pp->x + 2, rx = pp->x + pp->w - 2 - SB_W - 1;
	int ty = LIST_Y + HEAD_H + 2, by = ty + list_rows() * ROW_H - 1;
	int x0 = mbox_x0, y0 = mbox_y0, x1 = mbox_x1, y1 = mbox_y1;
	int top = y0 >= ty, bottom = y1 <= by && y1 > y0;

	if (x0 < lx) x0 = lx;
	if (x1 > rx) x1 = rx;
	if (y0 < ty) y0 = ty;
	if (y1 > by) y1 = by;
	if (x0 > x1 || y0 > y1)
		return;
	if (top)
		GrFillRect(win, gcx, x0, y0, x1 - x0 + 1, 1);
	if (bottom)
		GrFillRect(win, gcx, x0, y1, x1 - x0 + 1, 1);
	y0 += top;
	y1 -= bottom;
	if (y0 > y1)
		return;
	GrFillRect(win, gcx, x0, y0, 1, y1 - y0 + 1);
	if (x1 > x0)
		GrFillRect(win, gcx, x1, y0, 1, y1 - y0 + 1);
}

static void mbox_hide(void)
{
	if (mbox_on)
		mbox_draw();
	mbox_on = 0;
}

static void mbox_show(void)
{
	int y = LIST_Y + HEAD_H + 2 + mbox_y - panes[mark_pane].top * ROW_H;

	mbox_x0 = mbox_x < mark_x ? mbox_x : mark_x;
	mbox_x1 = mbox_x < mark_x ? mark_x : mbox_x;
	mbox_y0 = y < mark_y ? y : mark_y;
	mbox_y1 = y < mark_y ? mark_y : y;
	mbox_draw();
	mbox_on = 1;
}

/* a drag over rows starts at (x, y), on row i */
static void mark_start(int p, int i, int x, int y)
{
	mark_pane = p;
	mark_from = mark_to = i;
	mark_out = 0;
	mbox_x = x;
	mbox_y = y - (LIST_Y + HEAD_H + 2) + panes[p].top * ROW_H;
	GrSelectEvents(win, WIN_EVENTS | GR_EVENT_MASK_MOUSE_MOTION);
}

static void mark_end(void)
{
	if (mark_pane < 0)
		return;
	mbox_hide();
	mark_pane = -1;
	GrSelectEvents(win, WIN_EVENTS);
}

/* mark rows a to b (a drag, Shift), and only those; the cursor goes to b.
   A drag from under the last name has a = n, a row that isn't there. */
static void mark_range(int p, int a, int b)
{
	struct pane *pp = &panes[p];
	int i, m, lo = a < b ? a : b, hi = a < b ? b : a, old = pp->sel;

	pp->nmark = 0;
	pp->range = 1;
	for (i = lo; i <= hi; i++)
		pp->nmark += can_mark(pp, i);
	pp->sel = b;
	for (i = 0; i < pp->n; i++) {
		m = i >= lo && i <= hi && can_mark(pp, i);
		if (m != pp->e[i].mark || i == old || i == b) {
			pp->e[i].mark = m;
			draw_row(p, i);
		}
	}
	draw_status();
}

/* Shift: mark from the anchor to row i, and show that row */
static void select_to(int p, int i)
{
	struct pane *pp = &panes[p];
	int oldtop = pp->top, top;

	if (!pp->n)
		return;
	if (i >= pp->n)
		i = pp->n - 1;
	if (i < 0)
		i = 0;
	if (!pp->nmark)
		pp->anchor = pp->sel;
	status_msg[0] = '\0';
	mark_range(p, pp->anchor, i);
	scroll_to_sel(p);
	top = pp->top;
	pp->top = oldtop;
	set_top(p, top);
}

static void mark_all(int p)
{
	struct pane *pp = &panes[p];
	int i;

	pp->nmark = pp->range = 0;
	for (i = 0; i < pp->n; i++) {
		pp->e[i].mark = can_mark(pp, i);
		pp->nmark += pp->e[i].mark;
	}
	status_msg[0] = '\0';
	draw_pane(p);
	draw_status();
}

/* ---------- running programs ---------- */

static void message(const char *title, const char *msg);

#if SXLINUX
/*
 * SX-Linux gets the SX-ELKS programs one by one, so a menu item whose
 * program isn't on the card yet (the Text Editor, Print, packages) is
 * greyed out, and opening a file with one says so.
 */
static int have_prog(const char *prog)
{
	char path[48];

	snprintf(path, sizeof(path), BINDIR "%s", prog);
	return access(path, X_OK) == 0;
}
#endif

static void run(const char *prog, const char *arg)
{
	char path[48];

	if (prog[0] == '/')
		strncpy(path, prog, sizeof(path) - 1);
	else
		snprintf(path, sizeof(path), BINDIR "%s", prog);
	path[sizeof(path) - 1] = '\0';
#if SXLINUX
	if (access(path, X_OK) < 0) {
		message("Files", "The program for this isn't on this card yet.");
		return;
	}
#endif
	if (vfork() == 0) {
		execl(path, prog, arg, (char *)NULL);
		_exit(1);
	}
}

#if SXLINUX
/* its program makes a PDF of it for the Print window */
static void print_office(const char *path)
{
	const char *program = office_for(path);

	if (vfork() == 0) {
		execl(program, strrchr(program, '/') + 1, "-p", path, (char *)NULL);
		_exit(1);
	}
}
#endif

/* does a file look like text (no NUL bytes in its first 256) */
static int looks_text(const char *path)
{
	char buf[256];
	int fd = open(path, O_RDONLY), n, i;

	if (fd < 0)
		return 0;
	n = read(fd, buf, sizeof(buf));
	close(fd);
	for (i = 0; i < n; i++)
		if (buf[i] == 0)
			return 0;
	return 1;
}

static int tar_is_pkg(const char *path);
static void extract_ask(int always);
static char dlg_target[PATHLEN];	/* what Rename/Delete work on */

static void open_entry(int p, int i, int with_editor)
{
	struct pane *pp = &panes[p];
	struct ent *e = &pp->e[i];
	char path[PATHLEN], cmd[PATHLEN + 8];
	const char *dot;

	if (!strcmp(e->name, "..")) {
		go_up(p);
		return;
	}
	if (pp->path[0] != '/') {
		message("Trash", "Restore it first (right-click, Restore).");
		return;
	}
	if (e->cut || join(path, pp->path, e->name) < 0) {
		message("Files", "The name is too long to open.");
		return;
	}
	if (is_dir(e) && !with_editor) {
		go(p, path);
		return;
	}
	if (with_editor) {
		run("nxedit", path);
		return;
	}
	dot = strrchr(e->name, '.');
#if SXLINUX
	if (is_picture(e->name)) {
		run("sxview", path);
		return;
	}
	if (is_pdf(e->name)) {
		run("sxread", path);
		return;
	}
	if (office_for(e->name)) {
		if (access(office_for(e->name), X_OK) == 0)
			run(office_for(e->name), path);
		else
			message("Files", "To open documents, spreadsheets and "
				"presentations, get Office from the Store.");
		return;
	}
#else
	if (dot && (!strcmp(dot, ".jpg") || !strcmp(dot, ".jpeg") || !strcmp(dot, ".JPG"))) {
		run("nxjpeg", path);
		return;
	}
#endif
	if (dot && (!strcmp(dot, ".mid") || !strcmp(dot, ".MID"))) {
		/* a song: the Music Player, if it is installed from the Store */
		if (access(MUSIC_PLAYER, X_OK) == 0)
			run(MUSIC_PLAYER, path);
		else
			message("Files", "To play songs, get the Music Player from the Store.");
		return;
	}
	if (dot && (!strcmp(dot, ".tar") || !strcmp(dot, ".TAR"))) {
		if (!tar_is_pkg(path)) {	/* plain files: unpack them here */
			strcpy(dlg_target, path);
			extract_ask(1);
			return;
		}
		/* a program package: sxpkg asks, then installs it on /data */
		snprintf(cmd, sizeof(cmd), "sxpkg install \"%s\"", path);
		run("nxterm", cmd);
		return;
	}
	if (dot && !strcmp(dot, ".sh")) {
		snprintf(cmd, sizeof(cmd), "sh \"%s\"", path);
		run("nxterm", cmd);
		return;
	}
	if (e->mode & 0111) {
		/* Nano-X programs start on their own, others in a Terminal */
		if (!strncmp(e->name, "nx", 2) || !strncmp(e->name, "sx", 2))
			run(path, NULL);
		else {
			snprintf(cmd, sizeof(cmd), "\"%s\"", path);
			run("nxterm", cmd);
		}
		return;
	}
	if (looks_text(path))
		run("nxedit", path);
	else
		message("Files", "There is no program to open this file.");
}

/* ---------- dialogs ---------- */

/*
 * One dialog at a time, a child window in the middle of the main window:
 * D_INPUT asks for a name (Rename, New Folder), D_ASK is Yes/No (Delete),
 * D_MSG and D_PROPS just show text with OK.
 */
enum { D_NONE, D_INPUT, D_ASK, D_MSG, D_PROPS, D_REPLACE, D_DROP };
enum { DO_NONE, DO_RENAME, DO_MKDIR, DO_DELETE, DO_NEWFILE, DO_GOTO,
       DO_PURGE, DO_EMPTY, DO_DELMANY, DO_MKTAR, DO_MKTAR2, DO_EXTRACT };
static int dlg_trash = -1;		/* Delete: the trash folder, -1 for good */
static int dlg_kind, dlg_do;
static char dlg_title[32];
static char dlg_text[4][64];		/* lines of text */
static char dlg_in[PATHLEN];		/* the name (or path) typed */
static struct field dlg_f;		/* the text box editing dlg_in */
static int dlg_fy;			/* where the text box is */
static int dlg_w, dlg_h;

#define DLG_BTN_W	(dlg_kind == D_REPLACE ? 76 : 70)
#define DLG_BTN_H	22

static int dlg_buttons(void)
{
	if (dlg_kind == D_REPLACE)
		return 4;		/* Yes, Yes to All, No, Cancel */
	if (dlg_kind == D_DROP)
		return 3;		/* Move, Copy, Cancel */
	return (dlg_kind == D_INPUT || dlg_kind == D_ASK) ? 2 : 1;
}

static int dlg_btn_x(int k)
{
	int n = dlg_buttons();
	int total = n * DLG_BTN_W + (n - 1) * 8;

	return (dlg_w - total) / 2 + k * (DLG_BTN_W + 8);
}

static void dlg_draw(void)
{
	int i, y, k;
	static const char *const lbl[4][4] = { { "OK", "Cancel" }, { "Yes", "No" },
		{ "Yes", "Yes to All", "No", "Cancel" }, { "Move", "Copy", "Cancel" } };

	fill(dlg, C_FACE, 0, 0, dlg_w, dlg_h);
	raised(dlg, 0, 0, dlg_w, dlg_h);
	fill(dlg, C_CAP, 3, 3, dlg_w - 6, 18);
	text(dlg, C_CAPTEXT, 8, 3 + (18 - font_h) / 2, dlg_title);
	y = 30;
	for (i = 0; i < 4; i++) {
		if (dlg_text[i][0]) {
			text_fit(dlg, C_BLACK, 12, y, dlg_text[i], dlg_w - 24);
			y += font_h + 4;
		}
	}
	if (dlg_kind == D_INPUT) {
		dlg_fy = y;
		sunken(dlg, 12, y, dlg_w - 24, 22);
		field_draw(&dlg_f, dlg, 14, y + 2, dlg_w - 28, 18, 1);
	}
	for (k = 0; k < dlg_buttons(); k++) {
		int x = dlg_btn_x(k);
		const char *s = lbl[dlg_kind == D_DROP ? 3 : dlg_kind == D_REPLACE ? 2 :
				    dlg_kind == D_ASK][k];

		if (!k) {	/* what Enter does: a black frame */
			box3d(dlg, x - 1, dlg_h - 34, DLG_BTN_W + 2, DLG_BTN_H + 2,
			      C_BLACK, C_BLACK);
			raised(dlg, x, dlg_h - 33, DLG_BTN_W, DLG_BTN_H);
		} else
			raised(dlg, x - 1, dlg_h - 34, DLG_BTN_W + 2, DLG_BTN_H + 2);
		text(dlg, C_BLACK, x + (DLG_BTN_W - text_width(s)) / 2,
		     dlg_h - 33 + (DLG_BTN_H - font_h) / 2, s);
	}
}

static void dlg_open(int kind, int what, const char *title)
{
	int lines = 0, i;

	if (dlg)
		GrDestroyWindow(dlg);
	dlg_kind = kind;
	dlg_do = what;
	if (kind == D_INPUT)
		field_init(&dlg_f, dlg_in, what == DO_GOTO ? PATHLEN - 1 : NAMELEN - 1, 1);
	strncpy(dlg_title, title, sizeof(dlg_title) - 1);
	for (i = 0; i < 4; i++)
		if (dlg_text[i][0])
			lines++;
	dlg_w = what == DO_GOTO || kind == D_REPLACE ? 380 : 300;
	if (dlg_w > win_w - 8)
		dlg_w = win_w - 8;
	dlg_h = 30 + lines * (font_h + 4) + (kind == D_INPUT ? 28 : 4) + 40;
	dlg = GrNewWindow(win, (win_w - dlg_w) / 2, (win_h - dlg_h) / 2, dlg_w, dlg_h,
	                  0, C_FACE, 0);
	/* BUTTON_UP too, so the click stays with the dialog (Nano-X grab) */
	GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP);
	GrMapWindow(dlg);
	GrRaiseWindow(dlg);
	GrFlush();
	if (kind == D_ASK || kind == D_REPLACE || kind == D_DROP)
		snd_play("question");
	else if (kind == D_MSG)		/* something went wrong */
		snd_play("error");
}

static void dlg_close(void)
{
	if (dlg)
		GrDestroyWindow(dlg);
	dlg = 0;
	dlg_kind = D_NONE;
	memset(dlg_text, 0, sizeof(dlg_text));
}

static void message(const char *title, const char *msg)
{
	int max = (win_w - 8 < 300 ? win_w - 8 : 300) - 24, i, n, cut;

	/* as many lines as it takes, broken at spaces */
	memset(dlg_text, 0, sizeof(dlg_text));
	for (i = 0; i < 4 && *msg; i++) {
		char *t = dlg_text[i];

		for (n = cut = 0; msg[n] && n < (int)sizeof(dlg_text[i]) - 1; n++) {
			t[n] = msg[n];
			if (msg[n] == ' ')
				cut = n;
			if (i < 3 && text_width(t) > max)
				break;
		}
		if (!msg[n] || !cut)		/* the rest, or one long word */
			cut = n;
		memset(t + cut, 0, sizeof(dlg_text[i]) - cut);
		for (msg += cut; *msg == ' '; msg++)
			;
	}
	dlg_open(D_MSG, DO_NONE, title);
}

static void dlg_done(int yes);

static void job_answer(int k);
static void drop_answer(int k);

static void dlg_key(int ch)
{
	if (dlg_kind == D_DROP) {
		int k = -1;

		if (ch == MWKEY_ENTER || ch == '\r' || ch == '\n' || ch == 'm' || ch == 'M')
			k = 0;
		else if (ch == 'c' || ch == 'C')
			k = 1;
		else if (ch == MWKEY_ESCAPE || ch == 27)
			k = 2;
		if (k >= 0) {
			dlg_close();
			drop_answer(k);
		}
		return;
	}
	if (dlg_kind == D_REPLACE) {
		int k = -1;

		if (ch == MWKEY_ENTER || ch == '\r' || ch == '\n' || ch == 'y' || ch == 'Y')
			k = 0;
		else if (ch == 'a' || ch == 'A')
			k = 1;
		else if (ch == 'n' || ch == 'N')
			k = 2;
		else if (ch == MWKEY_ESCAPE || ch == 27)
			k = 3;
		if (k >= 0) {
			dlg_close();
			job_answer(k);
		}
		return;
	}
	if (ch == MWKEY_ENTER || ch == '\r' || ch == '\n') {
		dlg_done(1);
		return;
	}
	if (ch == MWKEY_ESCAPE || ch == 27) {
		dlg_done(0);
		return;
	}
	if (dlg_kind == D_ASK && (ch == 'y' || ch == 'Y')) {
		dlg_done(1);
		return;
	}
	if (dlg_kind == D_ASK && (ch == 'n' || ch == 'N')) {
		dlg_done(0);
		return;
	}
	if (dlg_kind != D_INPUT)
		return;
	if (field_key(&dlg_f, ch, dlg_do == DO_GOTO ? NULL : "/"))
		field_draw(&dlg_f, dlg, 14, dlg_fy + 2, dlg_w - 28, 18, 1);
}

/* a click in the text box puts the cursor there */
static void dlg_press(int x, int y)
{
	if (dlg_kind == D_INPUT && x >= 14 && x < dlg_w - 14 &&
	    y >= dlg_fy && y < dlg_fy + 22) {
		field_click(&dlg_f, x - 14);
		field_draw(&dlg_f, dlg, 14, dlg_fy + 2, dlg_w - 28, 18, 1);
	}
}

static void dlg_button(int x, int y)
{
	int k;

	if (y < dlg_h - 34 || y >= dlg_h - 34 + DLG_BTN_H + 2)
		return;
	for (k = 0; k < dlg_buttons(); k++)
		if (x >= dlg_btn_x(k) && x < dlg_btn_x(k) + DLG_BTN_W) {
			if (dlg_kind == D_REPLACE) {
				dlg_close();
				job_answer(k);
			} else if (dlg_kind == D_DROP) {
				dlg_close();
				drop_answer(k);
			} else
				dlg_done(k == 0);
			return;
		}
}

/* ---------- file operations ---------- */

static char op_err[64];

static int copy_file(const char *from, const char *to, int mode)
{
	char buf[1024];
	int in, out, n;

	in = open(from, O_RDONLY);
	if (in < 0) {
		snprintf(op_err, sizeof(op_err), "Can't read %s", base(from));
		return -1;
	}
	out = open(to, O_WRONLY | O_CREAT | O_TRUNC, mode & 0777);
	if (out < 0) {
		close(in);
		snprintf(op_err, sizeof(op_err), "Can't write %s", base(to));
		return -1;
	}
	while ((n = read(in, buf, sizeof(buf))) > 0)
		if (write(out, buf, n) != n) {
			n = -1;
			break;
		}
	close(in);
	if (close(out) < 0 || n < 0) {
		snprintf(op_err, sizeof(op_err), "Disk full? %s is not complete", base(to));
		return -1;
	}
	return 0;
}

/* copy a file or a whole folder */
static int copy_tree(const char *from, const char *to, int depth)
{
	struct stat st;
	DIR *d;
	struct dirent *de;
	char *a, *b;
	int r = 0;

	if (stat(from, &st) < 0) {
		snprintf(op_err, sizeof(op_err), "%s is gone", base(from));
		return -1;
	}
	if (!S_ISDIR(st.st_mode))
		return copy_file(from, to, st.st_mode);
	if (depth > 8) {
		strcpy(op_err, "Folders nested too deep");
		return -1;
	}
	if (mkdir(to, st.st_mode & 0777) < 0 && errno != EEXIST) {
		snprintf(op_err, sizeof(op_err), "Can't make folder %s", base(to));
		return -1;
	}
	d = opendir(from);
	if (!d)
		return -1;
	a = malloc(2 * PATHLEN);
	if (!a) {
		closedir(d);
		strcpy(op_err, "Out of memory");
		return -1;
	}
	b = a + PATHLEN;
	while (r == 0 && (de = readdir(d)) != NULL) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
			continue;
		if (join(a, from, de->d_name) < 0 || join(b, to, de->d_name) < 0) {
			strcpy(op_err, "A path is too long");
			r = -1;
			break;
		}
		r = copy_tree(a, b, depth + 1);
	}
	free(a);
	closedir(d);
	return r;
}

#ifdef SXLINUX
/*
 * Delete name in the folder dir (AT_FDCWD: name is a path) and all in it.
 * From folder to folder, so it doesn't matter how long the path of what is
 * in there gets. A folder its owner may not write to is made writable: the
 * question whether to delete it has been answered.
 */
static int delete_at(int dir, const char *name, int depth)
{
	struct stat st;
	struct dirent *de;
	DIR *d;
	int fd, r = 0, gone;

	if (fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) < 0)
		return 0;
	if (!S_ISDIR(st.st_mode)) {
		if (unlinkat(dir, name, 0) == 0)
			return 0;
		snprintf(op_err, sizeof(op_err), "Can't delete %s", base(name));
		return -1;
	}
	if (depth > 200) {		/* each one is an open file */
		strcpy(op_err, "Folders nested too deep");
		return -1;
	}
	if ((st.st_mode & 0700) != 0700)
		fchmodat(dir, name, st.st_mode | 0700, 0);
	fd = openat(dir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	d = fd < 0 ? NULL : fdopendir(fd);
	if (!d) {
		if (fd >= 0)
			close(fd);
		/* an empty one that can't be read can still go */
		if (unlinkat(dir, name, AT_REMOVEDIR) == 0)
			return 0;
		snprintf(op_err, sizeof(op_err), "Can't open folder %s", base(name));
		return -1;
	}
	do {			/* again while something went */
		gone = 0;
		rewinddir(d);
		while (r == 0 && (de = readdir(d)) != NULL) {
			if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
				continue;
			r = delete_at(fd, de->d_name, depth + 1);
			gone++;
		}
	} while (r == 0 && gone);
	closedir(d);
	if (r == 0 && unlinkat(dir, name, AT_REMOVEDIR) < 0) {
		snprintf(op_err, sizeof(op_err), "Can't delete folder %s", base(name));
		r = -1;
	}
	return r;
}

/* delete a file or a whole folder */
static int delete_tree(const char *path, int depth)
{
	return delete_at(AT_FDCWD, path, depth);
}
#else
/* delete a file or a whole folder */
static int delete_tree(const char *path, int depth)
{
	struct stat st;
	DIR *d;
	struct dirent *de;
	char *a;
	int r = 0;

	if (lstat(path, &st) < 0)
		return 0;
	if (!S_ISDIR(st.st_mode)) {
		if (unlink(path) < 0) {
			snprintf(op_err, sizeof(op_err), "Can't delete %s", base(path));
			return -1;
		}
		return 0;
	}
	if (depth > 8) {
		strcpy(op_err, "Folders nested too deep");
		return -1;
	}
	d = opendir(path);
	if (!d)
		return -1;
	a = malloc(PATHLEN);
	if (!a) {
		closedir(d);
		strcpy(op_err, "Out of memory");
		return -1;
	}
	while (r == 0 && (de = readdir(d)) != NULL) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
			continue;
		if (join(a, path, de->d_name) < 0) {
			strcpy(op_err, "A path is too long");
			r = -1;
			break;
		}
		r = delete_tree(a, depth + 1);
		if (r == 0) {
			/* the folder changed: read it again from the start */
			closedir(d);
			d = opendir(path);
			if (!d) {
				r = -1;
				break;
			}
		}
	}
	free(a);
	if (d)
		closedir(d);
	if (r == 0 && rmdir(path) < 0) {
		snprintf(op_err, sizeof(op_err), "Can't delete folder %s", base(path));
		r = -1;
	}
	return r;
}
#endif

/* ---------- the Trash ---------- */

/*
 * Delete moves things to a trash folder on the same disk, so it is only a
 * rename: /trash on the SX-ELKS partition, /data/trash on the data
 * partition, and in both a folder for each user on SX-Linux (sxtrash.h).
 * Each item is kept under a number ("17"; FAT on ELKS needs 8.3
 * names), and "17.inf" holds where it came from. Files shows the Trash
 * (View > Trash, or the desktop's Trash icon) with the original names;
 * there things are restored or deleted for good. /tmp (a RAM disk) and
 * other disks have no Trash: deleting there is for good.
 */
#define TRASH_VIEW	"Trash"		/* pane path of the Trash view */

static int in_trash(int p)
{
	return panes[p].path[0] != '/';
}

/* the trash folder (0 or 1) for path's disk, or -1: none */
static int trash_for(const char *path)
{
	struct stat st, r, d;
	int k, n;

	for (k = 0; k < 2; k++) {
		n = strlen(trash_dirs[k]);
		if (!strncmp(path, trash_dirs[k], n) && (path[n] == '/' || !path[n]))
			return -1;
	}
	if (lstat(path, &st) < 0 || stat("/", &r) < 0)
		return -1;
	if (st.st_dev == r.st_dev)
		return 0;
	if (stat("/data", &d) == 0 && d.st_dev != r.st_dev && st.st_dev == d.st_dev)
		return 1;
	return -1;
}

/* the path of trash item 'ref' (and with ".inf", where it came from) */
static void trash_item(char *out, unsigned short ref, int inf)
{
	trash_path(out, ref >> 14, getuid());
	sprintf(out + strlen(out), "/%u%s", ref & 0x3fff, inf ? ".inf" : "");
}

/* read where a trash item came from; -1 if its .inf can't be read */
static int trash_origin(unsigned short ref, char *orig)
{
	char inf[PATHLEN];
	int fd, n;

	trash_item(inf, ref, 1);
	fd = open(inf, O_RDONLY);
	if (fd < 0)
		return -1;
	n = read(fd, orig, PATHLEN - 1);
	close(fd);
	if (n <= 1 || orig[0] != '/')
		return -1;
	orig[n] = '\0';
	orig[strcspn(orig, "\n")] = '\0';
	return 0;
}

static int move_to_trash(const char *path, int k)
{
	char item[PATHLEN], inf[PATHLEN], dir[PATHLEN];
	DIR *d;
	struct dirent *de;
	unsigned int n, max = 0;
	int fd;

#ifdef SXLINUX
	d = trash_make(dir, k) < 0 ? NULL : opendir(dir);
#else
	trash_path(dir, k, 0);
	mkdir(dir, 0755);
	d = opendir(dir);
#endif
	if (!d) {
		strcpy(op_err, "Can't make the Trash folder");
		return -1;
	}
	while ((de = readdir(d)) != NULL) {	/* the next free number */
		n = atoi(de->d_name);
		if (n > max)
			max = n;
	}
	closedir(d);
	if (max >= 0x3fff) {
		strcpy(op_err, "The Trash is full: empty it first");
		return -1;
	}
	trash_item(item, (k << 14) | (max + 1), 0);
	trash_item(inf, (k << 14) | (max + 1), 1);
	fd = open(inf, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		strcpy(op_err, "Can't write to the Trash");
		return -1;
	}
	write(fd, path, strlen(path));
	write(fd, "\n", 1);
	close(fd);
	if (rename(path, item) < 0) {
		unlink(inf);
		snprintf(op_err, sizeof(op_err), "Can't move %s to the Trash", base(path));
		return -1;
	}
	return 0;
}

/*
 * Delete everything in this user's Trash, but not the folders themselves:
 * the ones they are in belong to root. What can't be deleted stays, with
 * its .inf, and doesn't keep the rest from going; -1 if there was any.
 */
static int empty_trash(void)
{
	char dir[PATHLEN], path[PATHLEN], orig[PATHLEN], err[sizeof(op_err)];
	struct dirent *de;
	struct stat st;
	DIR *d;
	char *dot;
	int k, n, gone, r = 0;

	err[0] = '\0';
	for (k = 0; k < 2; k++) {
		trash_path(dir, k, getuid());
		do {	/* again while something went: the folder has changed */
			gone = 0;
			if (!(d = opendir(dir)))
				break;
			while ((de = readdir(d)) != NULL) {
				if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") ||
				    join(path, dir, de->d_name) < 0)
					continue;
				dot = strrchr(path, '.');
				if (dot && !strcmp(dot, ".inf")) {
					*dot = '\0';	/* with its item, below */
					if (lstat(path, &st) == 0)
						continue;
					*dot = '.';
					if (unlink(path) == 0)
						gone++;
					continue;
				}
				op_err[0] = '\0';
				if (delete_tree(path, 0) == 0) {
					strcat(path, ".inf");
					unlink(path);
					gone++;
					continue;
				}
				r = -1;
				n = atoi(de->d_name);
				if (n > 0 && trash_origin((k << 14) | n, orig) == 0)
					snprintf(err, sizeof(err), "Can't delete all of %s", base(orig));
				else
					strcpy(err, op_err);
			}
			closedir(d);
		} while (gone);
	}
	if (r < 0)
		strcpy(op_err, err);
	return r;
}

/* the Trash view: what is in both trash folders, by original name */
static void load_trash(int p)
{
	struct pane *pp = &panes[p];
	char item[PATHLEN], orig[PATHLEN];
	DIR *d;
	struct dirent *de;
	struct stat st;
	struct ent *e;
	const char *dot;
	unsigned short ref;
	int k;

#ifdef SXLINUX
	trash_adopt();
#endif
	for (k = 0; k < 2; k++) {
		trash_path(item, k, getuid());
		d = opendir(item);
		if (!d)
			continue;
		while ((de = readdir(d)) != NULL) {
			dot = strrchr(de->d_name, '.');
			if (!dot || strcmp(dot, ".inf") || atoi(de->d_name) <= 0)
				continue;
			if (pp->n >= MAXENT) {
				pp->full = 1;
				break;
			}
			ref = (k << 14) | (atoi(de->d_name) & 0x3fff);
			trash_item(item, ref, 0);
			if (trash_origin(ref, orig) < 0 || lstat(item, &st) < 0)
				continue;
			e = &pp->e[pp->n++];
			strncpy(e->name, base(orig), NAMELEN - 1);
			e->name[NAMELEN - 1] = '\0';
			e->cut = strlen(base(orig)) >= NAMELEN;
			e->mode = st.st_mode;
			e->size = st.st_size;
			e->tref = ref;
		}
		closedir(d);
	}
	qsort(pp->e, pp->n, sizeof(struct ent), ent_cmp);
	if (pp->sel >= pp->n)
		pp->sel = pp->n - 1;
	if (pp->sel < 0)
		pp->sel = 0;
	if (!pp->n)
		strcpy(status_msg, "The Trash is empty");
}

static void refresh(void);
static void message(const char *title, const char *msg);

/*
 * The 8.3 name the FAT driver can write for a long name from a PC: spaces
 * and extra dots go, 8 letters before the last dot and 3 after ("My
 * Notes.txt" comes back as "MyNotes.txt"). ELKS writes no long names, and
 * moving a file to the Trash drops its long name.
 */
static void short_name(char *out, const char *name)
{
	const char *dot = strrchr(name, '.'), *s;
	int n = 0, k = 0;

	if (dot == name)		/* ".name": no extension */
		dot = NULL;
	for (s = name; *s && s != dot && n < 8; s++)
		if (*s != ' ' && *s != '.')
			out[n++] = *s;
	if (!n)
		out[n++] = '_';
	if (dot)
		for (s = dot + 1; *s && k < 3; s++)
			if (*s != ' ') {
				if (!k++)
					out[n++] = '.';
				out[n++] = *s;
			}
	out[n] = '\0';
}

static void restore(int p)
{
	struct pane *pp = &panes[p];
	char item[PATHLEN], orig[PATHLEN], inf[PATHLEN], dir[PATHLEN];
	struct ent *e;

	if (pp->sel < 0 || pp->sel >= pp->n)
		return;
	e = &pp->e[pp->sel];
	trash_item(item, e->tref, 0);
	trash_item(inf, e->tref, 1);
	if (trash_origin(e->tref, orig) < 0) {
		message("Trash", "Where it came from is not known.");
		return;
	}
	strcpy(dir, orig);
	parent(dir);
	if (access(orig, F_OK) == 0) {
		snprintf(op_err, sizeof(op_err), "%s is already in %s", base(orig), dir);
		message("Trash", op_err);
		return;
	}
	if (rename(item, orig) < 0) {
		char sname[13];

		/* a long name on the data disk: back under its short name */
		short_name(sname, base(orig));
		if (errno != EINVAL || join(orig, dir, sname) < 0 ||
		    access(orig, F_OK) == 0 || rename(item, orig) < 0) {
			snprintf(op_err, sizeof(op_err), "Can't put it back in %s", dir);
			message("Trash", op_err);
			return;
		}
	}
	unlink(inf);
	refresh();
	snprintf(status_msg, sizeof(status_msg), "Restored %s to %s", base(orig), dir);
	draw_status();
}

static void busy(const char *what)
{
	strncpy(status_msg, what, sizeof(status_msg) - 1);
	draw_status();
	GrFlush();
}

/* ---------- commands ---------- */

enum {
	C_OPEN, C_OPENEDIT, C_PRINT, C_CUT, C_COPY, C_PASTE, C_DELETE, C_RENAME,
	C_PROPS, C_MKDIR, C_NEWFILE, C_REFRESH, C_TERM, C_COPYOTHER, C_MOVEOTHER,
	C_NEWTAB, C_CLOSETAB, C_TWO, C_HIDDEN, C_GOTO, C_INSTALL, C_CLOSE,
	C_TRASH, C_RESTORE, C_PURGE, C_EMPTY, C_HOME, C_SETHOME, C_USB, C_EJECT,
	C_FORMAT, C_PERMS,
	C_SELALL, C_MKTAR, C_EXTRACT, C_PAINT, C_SEP
};

/* the one selected entry; -1 if none, several, or ".." */
static int sel_index(void)
{
	struct pane *pp = &panes[act];
	int i;

	if (pp->nmark > 1)
		return -1;
	if (pp->nmark == 1) {
		for (i = 0; i < pp->n; i++)
			if (pp->e[i].mark)
				return i;
	}
	return pp->sel >= 0 && pp->sel < pp->n ? pp->sel : -1;
}

/* the path of the selected entry; -1 if none (or "..", or several) */
static int sel_path(char *out)
{
	struct pane *pp = &panes[act];
	struct ent *e;
	int i = sel_index();

	if (i < 0 || pp->path[0] != '/')
		return -1;		/* nothing, or in the Trash */
	e = &pp->e[i];
	if (!strcmp(e->name, "..") || e->cut)
		return -1;
	return join(out, pp->path, e->name);
}

/* ---------- copy, move and delete several at once ---------- */

/*
 * The file clipboard is a file in /tmp, so Cut in one Files window and
 * Paste in another works: line 1 "copy" or "cut", line 2 the folder, then
 * one name per line. On SX-Linux it is the clipboard of all programs
 * (clip.c in ../sxwin): Paint pastes a copied picture, and as text the
 * files' full names go into the Text Editor or a text box. A copy, move or delete of several runs as a job:
 * its names go in a file of its own, read one line at a time, so even a
 * folder of 256 files needs no memory. A name that is already where it
 * goes stops the job with a question (Yes, Yes to All, No, Cancel); the
 * answer carries on from that name.
 */
#ifdef SXLINUX
#define clip_open()	SxClipOpen(SX_CLIP_FILES)
#else
#define CLIP_FILE	"/tmp/sxfiles.clp"
#define clip_open()	open(CLIP_FILE, O_RDONLY)
#endif
#define ERR_FILE	"/tmp/sxfiles.err"

enum { J_PASTE = -1, J_COPY, J_MOVE, J_TRASH, J_DELETE };
static struct {
	int on, op, all, replace, done, trash;
	long pos;			/* where the next name starts */
	char from[PATHLEN], to[PATHLEN];
	char name[NAMELEN + 2];		/* the one a question is about */
} job;

static void job_file(char *out)
{
	sprintf(out, "/tmp/sxf%u.job", (unsigned)getpid());
}

/* read the line at *pos into out (no newline); -1 at the end */
static int line_at(int fd, long *pos, char *out, int max)
{
	char buf[PATHLEN + 2];
	int n, i;

	if (lseek(fd, *pos, SEEK_SET) < 0)
		return -1;
	n = read(fd, buf, sizeof(buf) - 1);
	if (n <= 0)
		return -1;
	for (i = 0; i < n && buf[i] != '\n'; i++)
		;
	*pos += i + (i < n);
	if (i >= max)
		i = max - 1;
	memcpy(out, buf, i);
	out[i] = '\0';
	return 0;
}

/* how many are selected: the marked ones, or the one under the cursor */
static int sel_count(int p)
{
	struct pane *pp = &panes[p];

	if (pp->nmark)
		return pp->nmark;
	return can_mark(pp, pp->sel);
}

/* write the selected names to fd, one a line */
static void write_sel(int fd, int p)
{
	struct pane *pp = &panes[p];
	int i;

	for (i = 0; i < pp->n; i++)
		if (pp->nmark ? pp->e[i].mark : (i == pp->sel && can_mark(pp, i))) {
			write(fd, pp->e[i].name, strlen(pp->e[i].name));
			write(fd, "\n", 1);
		}
}

/* is something on the clipboard */
static int clip_full(void)
{
#ifdef SXLINUX
	return SxClipHas(SX_CLIP_FILES);
#else
	return access(CLIP_FILE, F_OK) == 0;
#endif
}

static void clip_empty(void)
{
#ifdef SXLINUX
	SxClipNew();
	SxClipDone();
#else
	unlink(CLIP_FILE);
#endif
}

#ifdef SXLINUX
/* the selected files, as Files wants them and as text */
static int clip_write(int cut)
{
	struct pane *pp = &panes[act];
	int i, k, first = 1;

	SxClipNew();
	SxClipAdd(SX_CLIP_FILES, cut ? "cut\n" : "copy\n", cut ? 4 : 5);
	SxClipAdd(SX_CLIP_FILES, pp->path, strlen(pp->path));
	SxClipAdd(SX_CLIP_FILES, "\n", 1);
	for (k = 0; k < 2; k++)
		for (i = 0; i < pp->n; i++) {
			const char *name = pp->e[i].name;

			if (!(pp->nmark ? pp->e[i].mark : i == pp->sel && can_mark(pp, i)))
				continue;
			if (k == 0) {
				SxClipAdd(SX_CLIP_FILES, name, strlen(name));
				SxClipAdd(SX_CLIP_FILES, "\n", 1);
				continue;
			}
			if (!first)
				SxClipAdd(SX_CLIP_TEXT, "\n", 1);
			first = 0;
			if (strcmp(pp->path, "/"))
				SxClipAdd(SX_CLIP_TEXT, pp->path, strlen(pp->path));
			SxClipAdd(SX_CLIP_TEXT, "/", 1);
			SxClipAdd(SX_CLIP_TEXT, name, strlen(name));
		}
	return SxClipDone();
}
#endif

static void clip_set(int cut)
{
	struct pane *pp = &panes[act];
#ifndef SXLINUX
	int fd;
#endif
	int n = sel_count(act);

	if (!n || pp->path[0] != '/')
		return;
#ifdef SXLINUX
	if (clip_write(cut) < 0) {
		message("Files", "There isn't enough room to copy that.");
		return;
	}
#else
	fd = open(CLIP_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return;
	write(fd, cut ? "cut\n" : "copy\n", cut ? 4 : 5);
	write(fd, pp->path, strlen(pp->path));
	write(fd, "\n", 1);
	write_sel(fd, act);
	close(fd);
#endif
	if (n == 1 && sel_index() >= 0)
		snprintf(status_msg, sizeof(status_msg), "%s %s - Paste puts it in a folder",
		         cut ? "Cut" : "Copied", pp->e[sel_index()].name);
	else
		snprintf(status_msg, sizeof(status_msg), "%s %d items - Paste puts them in a folder",
		         cut ? "Cut" : "Copied", n);
	draw_status();
}

static void job_run(void);

/* start a job on the selection, or (J_PASTE) on the clipboard */
static void job_start(int op, const char *to, int trash)
{
	char jf[24], line[PATHLEN];
	long pos = 0;
	int fd, in;

	job_file(jf);
	fd = open(jf, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0) {
		message("Files", "Can't write to /tmp.");
		return;
	}
	memset(&job, 0, sizeof(job));
	job.op = op;
	job.trash = trash;
	if (to)
		strcpy(job.to, to);
	if (op == J_PASTE) {
		in = clip_open();
		if (in < 0 || line_at(in, &pos, line, sizeof(line)) < 0 ||
		    line_at(in, &pos, job.from, PATHLEN) < 0) {
			if (in >= 0)
				close(in);
			close(fd);
			return;
		}
		job.op = line[0] == 'c' && line[1] == 'u' ? J_MOVE : J_COPY;
		while (line_at(in, &pos, line, sizeof(line)) == 0) {
			write(fd, line, strlen(line));
			write(fd, "\n", 1);
		}
		close(in);
	} else {
		strcpy(job.from, panes[act].path);
		write_sel(fd, act);
	}
	close(fd);
	job.on = 1;
	job_run();
}

static void job_end(void)
{
	char jf[24];
	int op = job.op, done = job.done;

	job_file(jf);
	unlink(jf);
	job.on = 0;
	status_msg[0] = '\0';
	/* what was cut has gone from where it was: nothing left to paste */
	if (op == J_MOVE && clip_full()) {
		int fd = clip_open();
		char w[4];

		if (fd >= 0 && read(fd, w, 3) == 3 && !memcmp(w, "cut", 3))
			clip_empty();
		if (fd >= 0)
			close(fd);
	}
	refresh();
	if (op_err[0])
		message("Files", op_err);
	else if (done > 1) {
		snprintf(status_msg, sizeof(status_msg), "%s %d items",
		         op == J_COPY ? "Copied" : op == J_MOVE ? "Moved" :
		         op == J_TRASH ? "Moved to the Trash:" : "Deleted", done);
		draw_status();
	}
}

/* the question: is it all right to replace what is there */
static void ask_replace(const char *dst)
{
	struct stat st;
	int dir = stat(dst, &st) == 0 && S_ISDIR(st.st_mode);

	memset(dlg_text, 0, sizeof(dlg_text));
	snprintf(dlg_text[0], sizeof(dlg_text[0]), "There is already a %s named",
	         dir ? "folder" : "file");
	snprintf(dlg_text[1], sizeof(dlg_text[1]), "%s in %s.", job.name, job.to);
	snprintf(dlg_text[2], sizeof(dlg_text[2]), "Replace it%s?",
	         dir ? " and everything in it" : "");
	dlg_open(D_REPLACE, DO_NONE, job.op == J_MOVE ? "Move" : "Copy");
}

/* one copy or move; 1 = stopped for a question */
static int job_one(const char *src, const char *dst)
{
	struct stat st;
	int n = strlen(src), r;

	if (lstat(src, &st) < 0)
		return 0;		/* gone since it was cut or copied */
	if (!strcmp(src, dst)) {
		snprintf(op_err, sizeof(op_err), "%s is already in this folder.", job.name);
		return -1;
	}
	if (!strncmp(dst, src, n) && dst[n] == '/') {
		strcpy(op_err, "A folder can't go inside itself.");
		return -1;
	}
	if (lstat(dst, &st) == 0) {
		n = strlen(dst);
		if (!strncmp(src, dst, n) && src[n] == '/') {
			snprintf(op_err, sizeof(op_err), "Can't replace %s with something in it.",
			         job.name);
			return -1;
		}
		if (!job.all && !job.replace)
			return 1;
		busy("Replacing...");
		if (delete_tree(dst, 0) < 0)
			return -1;
	}
	job.replace = 0;
	busy(job.op == J_MOVE ? "Moving..." : "Copying...");
	if (job.op == J_MOVE && rename(src, dst) == 0)
		return 0;
	r = copy_tree(src, dst, 0);
	if (r == 0 && job.op == J_MOVE)
		r = delete_tree(src, 0);
	return r;
}

/* carry on with the job until it ends or asks */
static void job_run(void)
{
	char jf[24], src[PATHLEN], dst[PATHLEN];
	long at;
	int fd, r = 0;

	op_err[0] = '\0';
	job_file(jf);
	fd = open(jf, O_RDONLY);
	if (fd < 0) {
		job_end();
		return;
	}
	for (;;) {
		at = job.pos;
		if (line_at(fd, &job.pos, job.name, sizeof(job.name)) < 0)
			break;
		if (!job.name[0])
			continue;
		if (join(src, job.from, job.name) < 0 ||
		    (job.op <= J_MOVE && join(dst, job.to, job.name) < 0)) {
			strcpy(op_err, "The path is too long.");
			break;
		}
		if (job.op == J_TRASH) {
			busy("Moving to the Trash...");
			r = move_to_trash(src, job.trash);
		} else if (job.op == J_DELETE) {
			busy("Deleting...");
			r = delete_tree(src, 0);
		} else
			r = job_one(src, dst);
		if (r == 1) {		/* ask, then come back to this name */
			job.pos = at;
			close(fd);
			status_msg[0] = '\0';
			draw_status();
			ask_replace(dst);
			return;
		}
		if (r < 0) {
			if (!op_err[0])
				snprintf(op_err, sizeof(op_err), "Can't do that with %s", job.name);
			break;
		}
		job.done++;
	}
	close(fd);
	job_end();
}

/* the answer to ask_replace: 0 Yes, 1 Yes to All, 2 No, 3 Cancel */
static void job_answer(int k)
{
	char jf[24];
	int fd;

	if (k == 3) {
		job_end();
		return;
	}
	if (k == 0)
		job.replace = 1;
	else if (k == 1)
		job.all = 1;
	else {			/* No: skip this name */
		job_file(jf);
		fd = open(jf, O_RDONLY);
		if (fd >= 0) {
			line_at(fd, &job.pos, job.name, sizeof(job.name));
			close(fd);
		}
	}
	job_run();
}

/* ---------- tar files ---------- */

/* is this .tar a program package (it holds an app.txt) */
static int tar_is_pkg(const char *path)
{
	char h[512];
	const char *nm;
	long size, at = 0;
	int fd, k, found = 0;

#if SXLINUX
	if (!have_prog("sxpkg"))	/* no packages yet: every tar unpacks */
		return 0;
#endif
	if (!strcmp(path, pkg_path))
		return pkg_is;
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return 0;
	for (k = 0; k < 64; k++) {
		if (lseek(fd, at, SEEK_SET) < 0 || read(fd, h, 512) != 512 || !h[0])
			break;
		h[99] = '\0';
		nm = h;
		if (nm[0] == '.' && nm[1] == '/')
			nm += 2;
		if (!strcmp(nm, "app.txt")) {
			found = 1;
			break;
		}
		h[135] = '\0';
		size = strtol(h + 124, NULL, 8);
		at += 512 + ((size + 511) & ~511L);
	}
	close(fd);
	strcpy(pkg_path, path);
	pkg_is = found;
	return found;
}

/* run /bin/tar in a folder and wait; its error goes in op_err */
static int run_tar(const char *dir, char **argv)
{
	int pid, st = 0, fd, n;

	unlink(ERR_FILE);
	pid = vfork();
	if (pid == 0) {
		fd = open(ERR_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd >= 0) {
			dup2(fd, 1);
			dup2(fd, 2);
		}
		if (chdir(dir) == 0)
			execv("/bin/tar", argv);
		_exit(127);
	}
	if (pid < 0) {
		strcpy(op_err, "Can't start tar.");
		return -1;
	}
	while ((int)waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	if (st == 0)
		return 0;
	fd = open(ERR_FILE, O_RDONLY);
	n = fd >= 0 ? read(fd, op_err, sizeof(op_err) - 1) : 0;
	if (fd >= 0)
		close(fd);
	op_err[n > 0 ? n : 0] = '\0';
	for (n = 0; op_err[n]; n++)
		if (op_err[n] == '\n')
			op_err[n] = op_err[n + 1] ? ' ' : '\0';
	if (!op_err[0])
		strcpy(op_err, "tar didn't work.");
	return -1;
}

#define TAR_MAX	40		/* names on one tar command line */

/* make dlg_in (a .tar in this folder) from the selected entries */
static void make_tar(void)
{
	struct pane *pp = &panes[act];
	char *argv[TAR_MAX + 4];
	int i, n = 0;

	argv[n++] = "tar";
	argv[n++] = "cf";
	argv[n++] = dlg_in;
	for (i = 0; i < pp->n && n < TAR_MAX + 3; i++)
		if (pp->nmark ? pp->e[i].mark : (i == pp->sel && can_mark(pp, i)))
			if (strcmp(pp->e[i].name, dlg_in))	/* not into itself */
				argv[n++] = pp->e[i].name;
	argv[n] = NULL;
	if (n == 3)
		return;
	busy("Making the tar file...");
	op_err[0] = '\0';
	if (run_tar(pp->path, argv) < 0)
		unlink(dlg_target);	/* no half-made file left */
	status_msg[0] = '\0';
	refresh();
	for (i = 0; i < panes[act].n; i++)
		if (!strcmp(panes[act].e[i].name, dlg_in)) {
			select_row(act, i);
			break;
		}
	if (op_err[0])
		message("Files", op_err);
}

/* does any top-level name in the tar dlg_target already exist here */
static int tar_clash(void)
{
	struct pane *pp = &panes[act];
	char h[512], *s, full[PATHLEN];
	long size, at = 0;
	int fd = open(dlg_target, O_RDONLY), k, clash = 0;

	if (fd < 0)
		return 0;
	for (k = 0; k < 512 && !clash; k++) {
		if (lseek(fd, at, SEEK_SET) < 0 || read(fd, h, 512) != 512 || !h[0])
			break;
		h[99] = '\0';
		s = h;
		if (s[0] == '.' && s[1] == '/')
			s += 2;
		if (strchr(s, '/'))
			*strchr(s, '/') = '\0';
		if (s[0] && join(full, pp->path, s) == 0 && access(full, F_OK) == 0)
			clash = 1;
		h[135] = '\0';
		size = strtol(h + 124, NULL, 8);
		if (h[156] == '5')
			size = 0;	/* a folder */
		at += 512 + ((size + 511) & ~511L);
	}
	close(fd);
	return clash;
}

/* unpack the tar dlg_target here: ask first if that replaces something
   (or always, when it was opened with a double-click) */
static void extract_tar(void);

static void extract_ask(int always)
{
	memset(dlg_text, 0, sizeof(dlg_text));
	if (tar_clash()) {
		snprintf(dlg_text[0], sizeof(dlg_text[0]), "Some of what is in %s",
		         base(dlg_target));
		strcpy(dlg_text[1], "is in this folder already.");
		strcpy(dlg_text[2], "Replace it with what is in the tar file?");
	} else if (always)
		snprintf(dlg_text[0], sizeof(dlg_text[0]), "Unpack %s into this folder?",
		         base(dlg_target));
	else {
		extract_tar();
		return;
	}
	dlg_open(D_ASK, DO_EXTRACT, "Extract");
}

/* unpack the tar dlg_target into the folder shown */
static void extract_tar(void)
{
	char *argv[4];

	argv[0] = "tar";
	argv[1] = "xf";
	argv[2] = dlg_target;
	argv[3] = NULL;
	busy("Unpacking...");
	op_err[0] = '\0';
	run_tar(panes[act].path, argv);
	status_msg[0] = '\0';
	refresh();
	if (op_err[0])
		message("Files", op_err);
}

static void save_panes(void)
{
	int fd = open(PANES_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);

	if (fd >= 0) {
		write(fd, two ? "on\n" : "off\n", two ? 3 : 4);
		close(fd);
	}
}

/* the home folder from HOME_FILE, if it is still a folder */
static void load_home(void)
{
	struct stat st;
	int fd = open(HOME_FILE, O_RDONLY), n = 0;

	if (fd >= 0) {
		n = read(fd, home, PATHLEN - 1);
		close(fd);
	}
	home[n > 0 ? n : 0] = '\0';
	home[strcspn(home, "\r\n")] = '\0';
	if (home[0] != '/' || stat(home, &st) < 0 || !S_ISDIR(st.st_mode))
		home[0] = '\0';
}

/*
 * Where Home goes: the folder set in Files, else the user's home folder
 * (/home/NAME, a link into /data), else /.
 */
static const char *home_dir(void)
{
	static char buf[PATHLEN];
	const char *h = getenv("HOME");
	struct stat st;

	load_home();
	if (home[0])
		return home;
	if (!h || h[0] != '/' || strlen(h) >= PATHLEN || stat(h, &st) < 0 ||
	    !S_ISDIR(st.st_mode))
		return "/";
	strcpy(buf, h);
	return buf;
}

static void set_home(const char *path)
{
	int fd;

	if (path[0] != '/')		/* the Trash */
		return;
	fd = open(HOME_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0 || write(fd, path, strlen(path)) < 0 || write(fd, "\n", 1) < 0) {
		strcpy(status_msg, "Can't save the home folder");
	} else {
		strcpy(home, path);
		snprintf(status_msg, sizeof(status_msg), "Files now opens in %s", path);
	}
	if (fd >= 0)
		close(fd);
	draw_status();
}

static void toggle_two(void)
{
	save_tab();
	two = !two;
	if (!two)
		act = 0;
	layout();
	show_tab(cur);
	draw_all();
	set_title();
	save_panes();
}

#ifdef SXLINUX
/*
 * Ctrl+H: show the hidden files (.name), or stop it. Each window starts
 * without them. The cursor stays on its file, if that is still there.
 */
static void toggle_hidden(void)
{
	char name[NAMELEN];
	int p, i;

	show_hidden = !show_hidden;
	for (p = 0; p < npanes(); p++) {
		struct pane *pp = &panes[p];

		name[0] = '\0';
		if (pp->sel >= 0 && pp->sel < pp->n)
			strcpy(name, pp->e[pp->sel].name);
		load(p);
		for (i = 0; i < pp->n; i++)
			if (!strcmp(pp->e[i].name, name))
				pp->sel = i;
		scroll_to_sel(p);
	}
	draw_all();
}
#endif

/* before an eject: no pane or tab may stay on the stick */
static int on_usb(const char *path)
{
	int n = strlen(USB_DIR);

	return !strncmp(path, USB_DIR, n) && (path[n] == '/' || !path[n]);
}

static void leave_usb(void)
{
	const char *to;
	int i, k;

	to = home_dir();
	if (on_usb(to))
		to = "/";
	for (i = 0; i < ntabs; i++)
		for (k = 0; k < 2; k++)
			if (on_usb(tabs[i].path[k]))
				strcpy(tabs[i].path[k], to);
	for (k = 0; k < 2; k++)
		if (on_usb(panes[k].path)) {
			if (k == 0 || two)
				go(k, to);
			else
				strcpy(panes[k].path, to);
		}
}

static void command(int c)
{
	struct pane *pp = &panes[act];
	char path[PATHLEN];
	const char *msg;

	switch (c) {
	case C_INSTALL:
	case C_OPEN:
	case C_OPENEDIT:
		if (sel_index() >= 0)
			open_entry(act, sel_index(), c == C_OPENEDIT);
		break;
	case C_PAINT:			/* a picture */
		if (sel_path(path) == 0)
			run("sxpaint", path);
		break;
	case C_PRINT:			/* the Print window (sxprint) */
		if (sel_path(path) == 0) {
#if SXLINUX
			if (office_for(path)) {
				print_office(path);
				break;
			}
#endif
			run("sxprint", path);
		}
		break;
	case C_CUT:
	case C_COPY:
		clip_set(c == C_CUT);
		break;
	case C_PASTE:
		if (clip_full() && !in_trash(act))
			job_start(J_PASTE, pp->path, 0);
		break;
	case C_COPYOTHER:
	case C_MOVEOTHER:
		if (!two || !sel_count(act) || in_trash(!act) || pp->path[0] != '/')
			break;
		job_start(c == C_MOVEOTHER ? J_MOVE : J_COPY, panes[!act].path, 0);
		break;
	case C_SELALL:
		mark_all(act);
		break;
	case C_MKTAR: {
		int i = sel_index();
		char *dot;

		if (!sel_count(act) || pp->path[0] != '/')
			break;
		memset(dlg_text, 0, sizeof(dlg_text));
		if (i >= 0)
			snprintf(dlg_text[0], sizeof(dlg_text[0]), "Put %s in a tar file named:",
			         pp->e[i].name);
		else
			snprintf(dlg_text[0], sizeof(dlg_text[0]), "Put the %d items in a tar file named:",
			         sel_count(act));
		/* 8 letters at most: FAT on SX-ELKS keeps 8.3 names */
		if (i >= 0 && !is_dir(&pp->e[i]) && (dot = strchr(pp->e[i].name, '.')) != NULL &&
		    dot - pp->e[i].name <= 8 && dot != pp->e[i].name) {
			memcpy(dlg_in, pp->e[i].name, dot - pp->e[i].name);
			strcpy(dlg_in + (dot - pp->e[i].name), ".tar");
		} else if (i >= 0 && !strchr(pp->e[i].name, '.') && strlen(pp->e[i].name) <= 8)
			snprintf(dlg_in, sizeof(dlg_in), "%s.tar", pp->e[i].name);
		else
			strcpy(dlg_in, "files.tar");
		dlg_open(D_INPUT, DO_MKTAR, "Make Tar File");
		break;
	}
	case C_EXTRACT:
		if (sel_path(dlg_target) == 0)
			extract_ask(0);
		break;
	case C_DELETE:
		if (in_trash(act)) {
			command(C_PURGE);
			break;
		}
		if (sel_index() < 0 && sel_count(act) > 1) {	/* several */
			int i, dirs = 0, first = -1;

			for (i = 0; i < pp->n; i++)
				if (pp->e[i].mark) {
					dirs |= is_dir(&pp->e[i]);
					if (first < 0)
						first = i;
				}
			/* they are all in this folder, so all on the same disk */
			if (first < 0 || join(dlg_target, pp->path, pp->e[first].name) < 0)
				break;
			memset(dlg_text, 0, sizeof(dlg_text));
			dlg_trash = trash_for(dlg_target);
			if (dlg_trash >= 0)
				snprintf(dlg_text[0], sizeof(dlg_text[0]),
				         "Move these %d items to the Trash?", sel_count(act));
			else {
				snprintf(dlg_text[0], sizeof(dlg_text[0]),
				         "Delete these %d items for good?", sel_count(act));
				strcpy(dlg_text[1], "This disk has no Trash, so it can't be undone.");
				if (dirs)
					strcpy(dlg_text[2], "Everything in the folders is deleted too.");
			}
			dlg_open(D_ASK, DO_DELMANY, "Delete");
			break;
		}
		if (sel_path(dlg_target) < 0)
			break;
		memset(dlg_text, 0, sizeof(dlg_text));
		dlg_trash = trash_for(dlg_target);
		if (dlg_trash >= 0) {
			snprintf(dlg_text[0], sizeof(dlg_text[0]), "Move %s%s to the Trash?",
			         is_dir(&pp->e[sel_index()]) ? "the folder " : "", base(dlg_target));
		} else {
			snprintf(dlg_text[0], sizeof(dlg_text[0]), "Delete %s%s for good?",
			         is_dir(&pp->e[sel_index()]) ? "the folder " : "", base(dlg_target));
			strcpy(dlg_text[1], "This disk has no Trash, so it can't be undone.");
			if (is_dir(&pp->e[sel_index()]))
				strcpy(dlg_text[2], "Everything in it is deleted too.");
		}
		dlg_open(D_ASK, DO_DELETE, "Delete");
		break;
	case C_TRASH:
		go(act, TRASH_VIEW);
		break;
	case C_HOME:
		go(act, home_dir());
		break;
	case C_SETHOME:
		set_home(pp->path);
		break;
	case C_USB:
		busy("Looking for the USB stick...");
		msg = usb_mount();
		status_msg[0] = '\0';
		draw_status();
		if (msg)
			message("USB Stick", msg);
		else
			go(act, USB_DIR);
#if SXLINUX
		if (!msg && usb_readonly)
			message("USB Stick", "A newer Linux made this stick: it can be read, not changed.");
#endif
		break;
	case C_EJECT:
		leave_usb();
		msg = usb_eject();
		message("USB Stick", msg ? msg : "You can take the USB stick out now.");
		break;
#if SXLINUX
	case C_FORMAT:			/* sxformat ejects it, if Files lets go */
		leave_usb();
		run("sxformat", NULL);
		break;
#endif
	case C_RESTORE:
		if (in_trash(act))
			restore(act);
		break;
	case C_PURGE:
		if (!in_trash(act) || pp->sel < 0 || pp->sel >= pp->n)
			break;
		trash_item(dlg_target, pp->e[pp->sel].tref, 0);
		memset(dlg_text, 0, sizeof(dlg_text));
		snprintf(dlg_text[0], sizeof(dlg_text[0]), "Delete %s for good?", pp->e[pp->sel].name);
		strcpy(dlg_text[1], "It can't be restored afterwards.");
		dlg_open(D_ASK, DO_PURGE, "Delete");
		break;
	case C_EMPTY:
		memset(dlg_text, 0, sizeof(dlg_text));
		strcpy(dlg_text[0], "Delete everything in the Trash for good?");
		dlg_open(D_ASK, DO_EMPTY, "Empty Trash");
		break;
	case C_RENAME:
		if (sel_path(dlg_target) < 0)
			break;
		memset(dlg_text, 0, sizeof(dlg_text));
		snprintf(dlg_text[0], sizeof(dlg_text[0]), "New name for %s:", base(dlg_target));
		strcpy(dlg_in, base(dlg_target));
		dlg_open(D_INPUT, DO_RENAME, "Rename");
		break;
	case C_MKDIR:
	case C_NEWFILE:
		memset(dlg_text, 0, sizeof(dlg_text));
		strcpy(dlg_text[0], c == C_MKDIR ? "Name of the new folder:" : "Name of the new file:");
		strcpy(dlg_in, c == C_MKDIR ? "New Folder" : "new.txt");
		dlg_open(D_INPUT, c == C_MKDIR ? DO_MKDIR : DO_NEWFILE,
		         c == C_MKDIR ? "New Folder" : "New Text File");
		break;
	case C_PROPS: {
		struct stat st;
		struct tm *tm;
		char sz[16];

		if (sel_path(path) < 0 || stat(path, &st) < 0)
			break;
		memset(dlg_text, 0, sizeof(dlg_text));
		snprintf(dlg_text[0], sizeof(dlg_text[0]), "Name: %s", base(path));
		snprintf(dlg_text[1], sizeof(dlg_text[1]), "In: %s", pp->path);
		size_text(sz, &pp->e[sel_index()]);
		if (S_ISDIR(st.st_mode))
			strcpy(dlg_text[2], "Type: Folder");
		else if (st.st_size < 10000L)
			snprintf(dlg_text[2], sizeof(dlg_text[2]), "Size: %s%s", sz,
			         (st.st_mode & 0111) ? ", program" : "");
		else
			snprintf(dlg_text[2], sizeof(dlg_text[2]), "Size: %s (%ld bytes)%s", sz,
			         (long)st.st_size, (st.st_mode & 0111) ? ", program" : "");
		tm = localtime(&st.st_mtime);
		if (tm)
			snprintf(dlg_text[3], sizeof(dlg_text[3]),
			         "Changed: %04d-%02d-%02d %02d:%02d", tm->tm_year + 1900,
			         tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min);
		dlg_open(D_PROPS, DO_NONE, "Properties");
		break;
	}
	case C_GOTO:
		memset(dlg_text, 0, sizeof(dlg_text));
		strcpy(dlg_text[0], "Folder to show:");
		strcpy(dlg_in, pp->path);
		dlg_open(D_INPUT, DO_GOTO, "Go To Folder");
		break;
	case C_REFRESH:
		status_msg[0] = '\0';
		refresh();
		break;
#if SXLINUX
	case C_PERMS:
		if (sel_path(path) == 0)
			run("sxusers", path);
		break;
#endif
	case C_TERM: {
		char cmd[PATHLEN + 8];

		snprintf(cmd, sizeof(cmd), "cd \"%s\"", pp->path);
		run("nxterm", cmd);
		break;
	}
	case C_NEWTAB:
		new_tab();
		break;
	case C_CLOSETAB:
		close_tab(cur);
		break;
	case C_TWO:
		toggle_two();
		break;
#ifdef SXLINUX
	case C_HIDDEN:
		toggle_hidden();
		break;
#endif
	case C_CLOSE:
		GrClose();
		exit(0);
	}
}

static void dlg_done(int yes)
{
	int kind = dlg_kind, what = dlg_do;
	char to[PATHLEN];
	int fd, r = 0;

	dlg_close();
	if (!yes || kind == D_MSG || kind == D_PROPS)
		return;
	if (kind == D_INPUT) {		/* no spaces around the name */
		int n = strlen(dlg_in), k = 0;

		while (n > 0 && dlg_in[n - 1] == ' ')
			dlg_in[--n] = '\0';
		while (dlg_in[k] == ' ')
			k++;
		memmove(dlg_in, dlg_in + k, n - k + 1);
	}
	op_err[0] = '\0';
	switch (what) {
	case DO_DELETE:
		busy("Deleting...");
		if (dlg_trash >= 0) {
			r = move_to_trash(dlg_target, dlg_trash);
			status_msg[0] = '\0';
			if (r < 0) {		/* offer to delete it for good */
				memset(dlg_text, 0, sizeof(dlg_text));
				strncpy(dlg_text[0], op_err, sizeof(dlg_text[0]) - 1);
				strcpy(dlg_text[1], "Delete it for good instead?");
				dlg_trash = -1;
				dlg_open(D_ASK, DO_DELETE, "Delete");
				draw_status();
				return;
			}
		} else
			r = delete_tree(dlg_target, 0);
		status_msg[0] = '\0';
		break;
	case DO_DELMANY:
		job_start(dlg_trash >= 0 ? J_TRASH : J_DELETE, NULL, dlg_trash);
		return;
	case DO_EXTRACT:
		extract_tar();
		return;
	case DO_MKTAR:
		if (!dlg_in[0])
			return;
		if (strlen(dlg_in) < 5 || strcmp(dlg_in + strlen(dlg_in) - 4, ".tar"))
			strncat(dlg_in, ".tar", sizeof(dlg_in) - strlen(dlg_in) - 1);
		if (join(dlg_target, panes[act].path, dlg_in) < 0)
			return;
		if (access(dlg_target, F_OK) == 0) {
			memset(dlg_text, 0, sizeof(dlg_text));
			snprintf(dlg_text[0], sizeof(dlg_text[0]), "There is already a %s here.",
			         dlg_in);
			strcpy(dlg_text[1], "Replace it?");
			dlg_open(D_ASK, DO_MKTAR2, "Make Tar File");
			return;
		}
		make_tar();
		return;
	case DO_MKTAR2:
		if (delete_tree(dlg_target, 0) < 0)
			r = -1;
		else {
			make_tar();
			return;
		}
		break;
	case DO_PURGE:
		busy("Deleting...");
		r = delete_tree(dlg_target, 0);
		strcat(dlg_target, ".inf");
		if (r == 0)
			unlink(dlg_target);
		status_msg[0] = '\0';
		break;
	case DO_EMPTY:
		busy("Emptying the Trash...");
		r = empty_trash();
		status_msg[0] = '\0';
		break;
	case DO_RENAME:
		if (!dlg_in[0] || !strcmp(dlg_in, base(dlg_target)))
			return;
		{
			char dir[PATHLEN];

			strcpy(dir, dlg_target);
			parent(dir);
			r = join(to, dir, dlg_in);
		}
		if (r < 0 || rename(dlg_target, to) < 0) {
			snprintf(op_err, sizeof(op_err), "Can't rename to %s", dlg_in);
			r = -1;
		}
		break;
	case DO_GOTO: {
		struct stat st;
		int n = strlen(dlg_in);

		while (n > 1 && dlg_in[n - 1] == '/')
			dlg_in[--n] = '\0';
		if (dlg_in[0] != '/' && join(to, panes[act].path, dlg_in) == 0)
			strcpy(dlg_in, to);
		if (stat(dlg_in, &st) < 0 || !S_ISDIR(st.st_mode)) {
			snprintf(op_err, sizeof(op_err), "There is no folder %s", dlg_in);
			message("Files", op_err);
		} else
			go(act, dlg_in);
		return;
	}
	case DO_MKDIR:
	case DO_NEWFILE:
		if (!dlg_in[0] || join(to, panes[act].path, dlg_in) < 0)
			return;
		if (access(to, F_OK) == 0) {
			snprintf(op_err, sizeof(op_err), "%s already exists", dlg_in);
			r = -1;
		} else if (what == DO_MKDIR) {
			if (mkdir(to, 0755) < 0) {
				snprintf(op_err, sizeof(op_err), "Can't make folder %s", dlg_in);
				r = -1;
			}
		} else {
			fd = open(to, O_WRONLY | O_CREAT | O_EXCL, 0644);
			if (fd < 0) {
				snprintf(op_err, sizeof(op_err), "Can't make %s", dlg_in);
				r = -1;
			} else
				close(fd);
		}
		break;
	}
	refresh();
	/* select what was made or renamed */
	if (r == 0 && (what == DO_RENAME || what == DO_MKDIR || what == DO_NEWFILE)) {
		struct pane *pp = &panes[act];
		int i;

		for (i = 0; i < pp->n; i++)
			if (!strcmp(pp->e[i].name, dlg_in)) {
				select_row(act, i);
				break;
			}
#ifdef SXLINUX
		if (dlg_in[0] == '.' && !show_hidden) {
			snprintf(status_msg, sizeof(status_msg),
			         "%.40s is hidden now, Ctrl+H shows it", dlg_in);
			draw_status();
		}
#endif
	}
	if (r < 0)
		message("Files", op_err[0] ? op_err : "That didn't work.");
}

/* ---------- menus ---------- */

static const struct mitem file_menu[] = {
	{ "Open",           "Enter",  C_OPEN },
	{ "New Folder",     NULL,     C_MKDIR },
	{ "New Text File",  NULL,     C_NEWFILE },
	{ NULL,             NULL,     C_SEP },
	{ "New Tab",        "Ctrl+T", C_NEWTAB },
	{ "Close Tab",      "Ctrl+W", C_CLOSETAB },
	{ NULL,             NULL,     C_SEP },
	{ "Rename",         "F2",     C_RENAME },
	{ "Delete",         "Del",    C_DELETE },
#if SXLINUX
	{ "Permissions...", NULL,     C_PERMS },
#endif
	{ "Properties",     NULL,     C_PROPS },
	{ NULL,             NULL,     C_SEP },
	{ "Make Tar File...", NULL,   C_MKTAR },
	{ "Extract Here",   NULL,     C_EXTRACT },
	{ NULL,             NULL,     C_SEP },
	{ "Empty Trash",    NULL,     C_EMPTY },
	{ "Close",          NULL,     C_CLOSE },
};
static const struct mitem edit_menu[] = {
	{ "Cut",            "Ctrl+X", C_CUT },
	{ "Copy",           "Ctrl+C", C_COPY },
	{ "Paste",          "Ctrl+V", C_PASTE },
	{ NULL,             NULL,     C_SEP },
	{ "Select All",     NULL,     C_SELALL },
	{ NULL,             NULL,     C_SEP },
	{ "Copy to Other Pane", NULL, C_COPYOTHER },
	{ "Move to Other Pane", NULL, C_MOVEOTHER },
};
static const struct mitem view_menu[] = {
#if SXLINUX
	{ "Two Panes",      "F3",     C_TWO },
	{ "Hidden Files",   "Ctrl+H", C_HIDDEN },
#else
	{ "Two Panes",      NULL,     C_TWO },
#endif
	{ "Refresh",        "F5",     C_REFRESH },
	{ "Go To Folder...", "Ctrl+L", C_GOTO },
	{ "Home Folder",    NULL,     C_HOME },
	{ "Set as Home Folder", NULL, C_SETHOME },
	{ "Trash",          NULL,     C_TRASH },
	{ "USB Stick",      NULL,     C_USB },
	{ "Eject USB Stick", NULL,    C_EJECT },
#if SXLINUX
	{ "Format USB Stick...", NULL, C_FORMAT },
#endif
	{ NULL,             NULL,     C_SEP },
	{ "Open Terminal Here", NULL, C_TERM },
};
/* right-click menus */
static const struct mitem item_menu[] = {
	{ "Open",           NULL,     C_OPEN },
	{ "Open with Text Editor", NULL, C_OPENEDIT },
#if SXLINUX
	{ "Edit in Paint",  NULL,     C_PAINT },
#endif
	{ "Print...",       NULL,     C_PRINT },
	{ NULL,             NULL,     C_SEP },
	{ "Cut",            NULL,     C_CUT },
	{ "Copy",           NULL,     C_COPY },
	{ "Copy to Other Pane", NULL, C_COPYOTHER },
	{ "Move to Other Pane", NULL, C_MOVEOTHER },
	{ NULL,             NULL,     C_SEP },
	{ "Delete",         NULL,     C_DELETE },
	{ "Rename",         NULL,     C_RENAME },
	{ NULL,             NULL,     C_SEP },
	{ "Make Tar File...", NULL,   C_MKTAR },
#if SXLINUX
	{ "Permissions...", NULL,     C_PERMS },
#endif
	{ "Properties",     NULL,     C_PROPS },
};
/* right-click on a .tar: a package installs, other files unpack */
static const struct mitem tar_menu[] = {
	{ "Install Program", NULL,    C_INSTALL },
	{ "Extract Here",   NULL,     C_EXTRACT },
	{ NULL,             NULL,     C_SEP },
	{ "Cut",            NULL,     C_CUT },
	{ "Copy",           NULL,     C_COPY },
	{ "Copy to Other Pane", NULL, C_COPYOTHER },
	{ "Move to Other Pane", NULL, C_MOVEOTHER },
	{ NULL,             NULL,     C_SEP },
	{ "Delete",         NULL,     C_DELETE },
	{ "Rename",         NULL,     C_RENAME },
	{ NULL,             NULL,     C_SEP },
#if SXLINUX
	{ "Permissions...", NULL,     C_PERMS },
#endif
	{ "Properties",     NULL,     C_PROPS },
};
static const struct mitem space_menu[] = {
	{ "Paste",          NULL,     C_PASTE },
	{ NULL,             NULL,     C_SEP },
	{ "New Folder",     NULL,     C_MKDIR },
	{ "New Text File",  NULL,     C_NEWFILE },
	{ NULL,             NULL,     C_SEP },
	{ "Open Terminal Here", NULL, C_TERM },
	{ "Refresh",        NULL,     C_REFRESH },
};
/* right-click in the Trash */
static const struct mitem trash_menu[] = {
	{ "Restore",        NULL,     C_RESTORE },
	{ "Delete for Good", NULL,    C_PURGE },
	{ NULL,             NULL,     C_SEP },
	{ "Empty Trash",    NULL,     C_EMPTY },
};
static const struct mitem trash_space_menu[] = {
	{ "Empty Trash",    NULL,     C_EMPTY },
	{ "Refresh",        NULL,     C_REFRESH },
};
static const struct mitem tab_menu[] = {
	{ "New Tab",        NULL,     C_NEWTAB },
	{ "Close Tab",      NULL,     C_CLOSETAB },
};

static const struct mbar mbars[NMBARS] = {
	{ "File", file_menu, NITEMS(file_menu) },
	{ "Edit", edit_menu, NITEMS(edit_menu) },
	{ "View", view_menu, NITEMS(view_menu) },
};

static int item_tick(const struct mitem *it)
{
#ifdef SXLINUX
	if (it->cmd == C_HIDDEN)
		return show_hidden;
#endif
	return it->cmd == C_TWO && two;
}

/* is a menu item usable now */
static int item_on(const struct mitem *it)
{
	char path[PATHLEN];
	int have = sel_path(path) == 0;

	switch (it->cmd) {
#if SXLINUX
	case C_OPENEDIT:
		return have && have_prog("nxedit");
	case C_PAINT:
		return have && is_picture(path) && have_prog("sxpaint") &&
		       !is_dir(&panes[act].e[sel_index()]);
	case C_USB:			/* only with the USB chip */
		return usb_present();
	case C_FORMAT:
		return usb_present() && have_prog("sxformat");
	case C_PERMS:
		return have && have_prog("sxusers");
	case C_RENAME: case C_PROPS:
		return have;
#else
	case C_RENAME: case C_PROPS: case C_OPENEDIT:
		return have;
#endif
	case C_OPEN:
		return sel_index() >= 0;
	case C_PRINT:			/* a file, not a folder */
#if SXLINUX
		if (!have_prog("sxprint") ||
		    (have && office_for(path) && access(office_for(path), X_OK) < 0))
			return 0;
#endif
		return have && !is_dir(&panes[act].e[sel_index()]);
	case C_INSTALL:
		return have && tar_is_pkg(path);
	case C_EXTRACT: {
		const char *dot = strrchr(path, '.');

		return have && !is_dir(&panes[act].e[sel_index()]) && dot &&
		       (!strcmp(dot, ".tar") || !strcmp(dot, ".TAR")) && !tar_is_pkg(path);
	}
	case C_CUT: case C_COPY: case C_MKTAR:
		return sel_count(act) > 0 && !in_trash(act);
	case C_SELALL:
		return !in_trash(act) && panes[act].n > 0;
	case C_PASTE:
		return clip_full() && !in_trash(act);
	case C_COPYOTHER: case C_MOVEOTHER:
		return two && sel_count(act) > 0 && !in_trash(act) && !in_trash(!act);
	case C_RESTORE: case C_PURGE:
		return in_trash(act) && panes[act].sel >= 0 && panes[act].sel < panes[act].n;
	case C_DELETE:
		return sel_count(act) > 0 || (in_trash(act) && panes[act].n > 0);
	case C_EMPTY:
		return in_trash(act) && panes[act].n > 0;
	case C_MKDIR: case C_NEWFILE: case C_TERM: case C_SETHOME:
		return !in_trash(act);
	case C_EJECT:
		return usb_mounted();
	case C_CLOSETAB:
		return ntabs > 1;
	case C_NEWTAB:
		return ntabs < MAXTABS;
	}
	return 1;
}

/* ---------- mouse ---------- */

/* which pane, and row (or -1 for the empty part), is at x, y */
static int pane_at(int x, int y, int *row)
{
	int p, rows = list_rows();
	int ly = LIST_Y + HEAD_H + 2;

	for (p = 0; p < npanes(); p++) {
		struct pane *pp = &panes[p];

		if (x >= pp->x && x < pp->x + pp->w && y >= LIST_Y && y < ly + rows * ROW_H + 2) {
			if (y < ly)
				*row = -2;		/* the head */
			else if (x >= pp->x + pp->w - 2 - SB_W)
				*row = -3;		/* the scroll bar */
			else {
				int r = pp->top + (y - ly) / ROW_H;

				*row = r < pp->n ? r : -1;
			}
			return p;
		}
	}
	return -1;
}

static void scroll(int p, int by)
{
	struct pane *pp = &panes[p];
	int rows = list_rows(), top = pp->top + by;

	if (top > pp->n - rows)
		top = pp->n - rows;
	if (top < 0)
		top = 0;
	set_top(p, top);
}

static void scrollbar_click(int p, int y)
{
	struct pane *pp = &panes[p];
	int rows = list_rows();
	int y0 = LIST_Y + HEAD_H + 2, h = rows * ROW_H;
	int track = h - 2 * SB_W, th, ty;

	rep_count = 0;
	if (y < y0 + SB_W) {
		rep_pane = p;			/* held, it repeats */
		rep_by = -1;
		scroll(p, -1);
		return;
	}
	if (y >= y0 + h - SB_W) {
		rep_pane = p;
		rep_by = 1;
		scroll(p, 1);
		return;
	}
	if (pp->n <= rows)
		return;
	th = track * rows / pp->n;
	if (th < 8)
		th = 8;
	ty = y0 + SB_W + (long)(track - th) * pp->top / (pp->n - rows);
	if (y < ty) {
		rep_pane = p;
		rep_by = -rows;
		scroll(p, -rows);
	} else if (y >= ty + th) {
		rep_pane = p;
		rep_by = rows;
		scroll(p, rows);
	} else {
		drag_pane = p;			/* drag the thumb */
		drag_dy = y - ty;
		GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
		               GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_UPDATE |
		               GR_EVENT_MASK_MOUSE_MOTION);
	}
}


static void thumb_drag(int y)
{
	struct pane *pp = &panes[drag_pane];
	int rows = list_rows();
	int y0 = LIST_Y + HEAD_H + 2, h = rows * ROW_H;
	int track = h - 2 * SB_W, th, top;

	if (pp->n <= rows)
		return;
	th = track * rows / pp->n;
	if (th < 8)
		th = 8;
	if (track - th <= 0)
		return;
	top = (long)(y - drag_dy - y0 - SB_W) * (pp->n - rows) / (track - th);
	scroll(drag_pane, top - pp->top);
}

static void mark_drag(int x, int y);

static void button_down(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y, p, row, i, on_name;
	int right = (e->changebuttons & GR_BUTTON_R) != 0;

	GrSetFocus(win);
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		int by = (e->changebuttons & GR_BUTTON_SCROLLUP) ? -3 : 3;

		p = pane_at(x, y, &row);
		if (mbox_on) {		/* the box goes along */
			mbox_hide();
			scroll(mark_pane, by);
			mark_drag(mark_x, mark_y);
		} else if (p >= 0)
			scroll(p, by);
		return;
	}
	mark_end();
	if (menu) {
		m_close();
		if (y < MBAR_H)
			return;
	}
	if (y < MBAR_H) {				/* menu bar */
		mbar_press(x);
		return;
	}
	if (y < TAB_Y) {				/* Up, Home, the path */
		if (in_rect(x, y, UP_X, TOOL_Y + 2, UP_W, 22))
			go_up(act);
		else if (in_rect(x, y, HOME_X, TOOL_Y + 2, UP_W, 22))
			command(C_HOME);
		else if (x >= PATH_X)
			command(C_GOTO);	/* the path box */
		return;
	}
	if (y < LIST_Y) {				/* tabs */
		for (i = 0; i < ntabs; i++)
			if (x >= tab_x(i) && x < tab_x(i) + tab_w(i))
				break;
		if (i < ntabs) {
			switch_tab(i);
			if (right)
				m_open(tab_menu, NITEMS(tab_menu), x, y, -1);
		} else if (ntabs < MAXTABS && x >= tab_x(ntabs) && x < tab_x(ntabs) + 22)
			new_tab();
		return;
	}
	p = pane_at(x, y, &row);
	if (p < 0)
		return;
	set_active(p);
	if (row == -3) {
		scrollbar_click(p, y);
		return;
	}
	if (row == -2)
		return;
	if (row >= 0) {
		struct pane *pp = &panes[p];

		if (!right && (e->modifiers & MWKMOD_SHIFT)) {
			select_to(p, row);
			last_row = -1;
			return;
		}
		if (!right && ((e->modifiers & MWKMOD_CTRL) || x < pp->x + 24) &&
		    can_mark(pp, row)) {
			mark_toggle(p, row);	/* or the icon: one more or less */
			last_row = -1;
			return;
		}
		if (!right && row == last_row && p == last_pane &&
		    e->time - last_time < 500) {
			last_row = -1;
			open_entry(p, row, 0);
			return;
		}
		if (right && pp->nmark > 1 && pp->e[row].mark) {
			/* the menu is for all the marked ones */
			pp->sel = row;
			m_open(item_menu, NITEMS(item_menu), x, y, -1);
			return;
		}
		on_name = !right && !in_trash(p) && can_mark(pp, row) &&
			!pp->e[row].cut &&
			x < pp->x + 26 + text_width(pp->e[row].name) + 4;
		if (on_name && pp->nmark > 1 && pp->e[row].mark) {
			/* a drag of all the marked ones */
			int old = pp->sel;
			pp->sel = pp->anchor = row;
			draw_row(p, old);
			draw_row(p, row);
		} else {
			unmark(p);
			select_row(p, row);
		}
		if (on_name) {		/* a drag from a name moves or copies */
			dnd_pane = p;
			dnd_on = 0;
			dnd_x0 = x;
			dnd_y0 = y;
			GrSelectEvents(win, WIN_EVENTS | GR_EVENT_MASK_MOUSE_MOTION);
		} else if (!right) {	/* a drag from beside it marks rows */
			mark_start(p, row, x, y);
		}
		last_row = row;
		last_pane = p;
		last_time = e->time;
		if (right) {
			const char *nm = panes[p].e[row].name, *dot = strrchr(nm, '.');

			if (in_trash(p))
				m_open(trash_menu, NITEMS(trash_menu), x, y, -1);
			else if (!strcmp(nm, ".."))
				m_open(space_menu, NITEMS(space_menu), x, y, -1);
			else if (dot && (!strcmp(dot, ".tar") || !strcmp(dot, ".TAR")) &&
			         !is_dir(&panes[p].e[row]))
				m_open(tar_menu, NITEMS(tar_menu), x, y, -1);
			else
				m_open(item_menu, NITEMS(item_menu), x, y, -1);
		}
	} else if (right && in_trash(p))
		m_open(trash_space_menu, NITEMS(trash_space_menu), x, y, -1);
	else if (right)
		m_open(space_menu, NITEMS(space_menu), x, y, -1);
	else {
		unmark(p);
		if (row == -1 && panes[p].n)	/* a drag from under the names, too */
			mark_start(p, panes[p].n, x, y);
	}
}

/* ---------- drag and drop ---------- */

static int row_y(int p, int i)
{
	return LIST_Y + HEAD_H + 2 + (i - panes[p].top) * ROW_H;
}

/* the XOR frames: the one at the pointer and the target's (twice = gone) */
static void dnd_frames(void)
{
	GrRect(win, gcx, dnd_gx, dnd_gy, dnd_gw, ROW_H);
	if (dnd_tp < 0)
		return;
	if (dnd_trow >= 0) {
		struct pane *tp = &panes[dnd_tp];
		int w = text_width(tp->e[dnd_trow].name) + 26;

		if (w > tp->w - 6 - SB_W)
			w = tp->w - 6 - SB_W;
		GrRect(win, gcx, tp->x + 3, row_y(dnd_tp, dnd_trow), w, ROW_H);
		GrRect(win, gcx, tp->x + 4, row_y(dnd_tp, dnd_trow) + 1, w - 2,
		       ROW_H - 2);
	} else {			/* the whole pane: its folder */
		struct pane *tp = &panes[dnd_tp];
		int h = list_rows() * ROW_H;

		GrRect(win, gcx, tp->x + 3, LIST_Y + HEAD_H + 3, tp->w - 6 - SB_W, h - 2);
		GrRect(win, gcx, tp->x + 4, LIST_Y + HEAD_H + 4, tp->w - 8 - SB_W, h - 4);
	}
}

/* is entry i one of those being dragged */
static int dragged(int p, int i)
{
	struct pane *pp = &panes[p];

	return p == dnd_pane && (pp->nmark ? pp->e[i].mark : i == pp->sel);
}

static void dnd_motion(int x, int y)
{
	struct pane *pp = &panes[dnd_pane];
	int p, row, tp = -1, trow = -1;

	if (!dnd_on) {
		if (abs(x - dnd_x0) < 5 && abs(y - dnd_y0) < 5)
			return;
		dnd_on = 1;
		last_row = -1;		/* not a double-click */
		if (pp->nmark > 1) {
			char buf[24];
			snprintf(buf, sizeof(buf), "%d items", pp->nmark);
			dnd_gw = text_width(buf) + 26;
		} else
			dnd_gw = text_width(pp->e[pp->sel].name) + 26;
		if (dnd_gw > pp->w - 8)
			dnd_gw = pp->w - 8;
	} else
		dnd_frames();		/* take the old ones away */
	p = pane_at(x, y, &row);
	if (p >= 0 && row >= 0 && is_dir(&panes[p].e[row]) && !dragged(p, row) &&
	    !in_trash(p) && !panes[p].e[row].cut) {
		tp = p;			/* onto a folder */
		trow = row;
	} else if (p >= 0 && p != dnd_pane && !in_trash(p))
		tp = p;			/* into the other pane's folder */
	dnd_tp = tp;
	dnd_trow = trow;
	dnd_gx = x - 10;
	dnd_gy = y - ROW_H / 2;
	dnd_frames();
}

/* the files' new folder is inside one of them (a folder into itself) */
static int into_itself(const char *to)
{
	struct pane *pp = &panes[dnd_pane];
	char src[PATHLEN];
	int i, n;

	for (i = 0; i < pp->n; i++) {
		if (!dragged(dnd_pane, i) || !is_dir(&pp->e[i]))
			continue;
		if (join(src, pp->path, pp->e[i].name) < 0)
			continue;
		n = strlen(src);
		if (!strncmp(to, src, n) && (to[n] == '/' || !to[n]))
			return 1;
	}
	return 0;
}

static void dnd_end(void)
{
	struct pane *pp;
	int p = dnd_pane, n;

	dnd_pane = -1;
	GrSelectEvents(win, WIN_EVENTS);
	if (!dnd_on) {			/* just a click: only this one now */
		unmark(p);
		return;
	}
	dnd_on = 0;
	dnd_frames();
	if (dnd_tp < 0)
		return;
	pp = &panes[p];
	if (dnd_trow >= 0) {
		if (!strcmp(panes[dnd_tp].e[dnd_trow].name, "..")) {
			strcpy(dnd_to, panes[dnd_tp].path);
			parent(dnd_to);
		} else if (join(dnd_to, panes[dnd_tp].path,
				panes[dnd_tp].e[dnd_trow].name) < 0)
			return;
	} else
		strcpy(dnd_to, panes[dnd_tp].path);
	dnd_tp = -1;
	if (!strcmp(dnd_to, pp->path))
		return;			/* where they are already */
	dnd_pane = p;			/* for into_itself and the answer */
	if (into_itself(dnd_to)) {
		dnd_pane = -1;
		message("Files", "A folder can't go inside itself.");
		return;
	}
	n = sel_count(p);
	memset(dlg_text, 0, sizeof(dlg_text));
	if (n > 1)
		snprintf(dlg_text[0], sizeof(dlg_text[0]), "Move or copy %d items to", n);
	else
		snprintf(dlg_text[0], sizeof(dlg_text[0]), "Move or copy %.40s to",
			 pp->e[pp->sel].name);
	snprintf(dlg_text[1], sizeof(dlg_text[1]), "%.60s?", dnd_to);
	dlg_open(D_DROP, DO_NONE, "Move or Copy");
}

/* the answer: 0 Move, 1 Copy, 2 Cancel */
static void drop_answer(int k)
{
	int p = dnd_pane;

	dnd_pane = -1;
	if (p < 0 || k == 2)
		return;
	set_active(p);		/* the job takes the active pane's selection */
	job_start(k == 0 ? J_MOVE : J_COPY, dnd_to, 0);
}

static void dnd_cancel(void)
{
	if (dnd_on)
		dnd_frames();
	dnd_on = 0;
	dnd_pane = -1;
	dnd_tp = -1;
	GrSelectEvents(win, WIN_EVENTS);
}

/* the rows a drag that has come to y marks */
static void mark_rows(int y)
{
	struct pane *pp = &panes[mark_pane];
	int rows = list_rows(), ly = LIST_Y + HEAD_H + 2, r;

	mark_out = y < ly || y >= ly + rows * ROW_H;
	if (y < ly) {			/* above or below the list: scroll */
		scroll(mark_pane, -1);
		r = pp->top;
	} else if (y >= ly + rows * ROW_H) {
		scroll(mark_pane, 1);
		r = pp->top + rows - 1;
	} else
		r = pp->top + (y - ly) / ROW_H;
	if (r >= pp->n)			/* below the last name */
		r = mark_from == pp->n ? pp->n : pp->n - 1;
	if (r < 0 || r == mark_to)
		return;
	mark_to = r;
	if (r == pp->n) {		/* back where it started: none */
		unmark(mark_pane);
		return;
	}
	if (r == mark_from && pp->nmark <= 1) {
		unmark(mark_pane);
		select_row(mark_pane, r);
		return;
	}
	pp->anchor = mark_from < pp->n ? mark_from : pp->n - 1;
	mark_range(mark_pane, mark_from, r);
	last_row = -1;			/* a drag is no double-click */
}

/* the mouse moved while a drag over rows is on */
static void mark_drag(int x, int y)
{
	int top = panes[mark_pane].top;

	if (mbox_on && x == mark_x && y == mark_y &&
	    (!mark_out || (y < LIST_Y + HEAD_H + 2 ? !top :
			   top + list_rows() >= panes[mark_pane].n)))
		return;			/* nothing new, nowhere to scroll */
	mbox_hide();
	mark_x = x;
	mark_y = y;
	mark_rows(y);
	mbox_show();
}

/* ---------- keys ---------- */

/* the cursor to row i of the active pane, with Shift marking on the way */
static void cursor_to(int i, int shift)
{
	if (shift) {
		select_to(act, i);
		return;
	}
	if (panes[act].range)
		unmark(act);
	select_row(act, i);
}

static void key_down(int ch, int mods)
{
	int shift = (mods & MWKMOD_SHIFT) != 0;
	struct pane *pp = &panes[act];
	int rows = list_rows(), i, k, c;

	if (dlg) {
		dlg_key(ch);
		return;
	}
	if (dnd_pane >= 0) {	/* any key stops a drag */
		dnd_cancel();
		return;
	}
	if (mark_pane >= 0) {	/* and one that marks rows: they stay marked */
		mark_end();
		return;
	}
	if (menu) {
		m_key(ch);
		return;
	}
	status_msg[0] = '\0';
	switch (ch) {
	case ' ':			/* mark or unmark, then the next one */
		if (can_mark(pp, pp->sel))
			mark_toggle(act, pp->sel);
		select_row(act, pp->sel + 1);
		return;
	case MWKEY_UP:       cursor_to(pp->sel - 1, shift); return;
	case MWKEY_DOWN:     cursor_to(pp->sel + 1, shift); return;
	case MWKEY_PAGEUP:   cursor_to(pp->sel - rows + 1, shift); return;
	case MWKEY_PAGEDOWN: cursor_to(pp->sel + rows - 1, shift); return;
	case MWKEY_HOME:     cursor_to(0, shift); return;
	case MWKEY_END:      cursor_to(pp->n - 1, shift); return;
	case MWKEY_ENTER: case '\n':
		command(C_OPEN);
		return;
	case MWKEY_BACKSPACE:		/* and Ctrl+H */
#ifdef SXLINUX
		if (mods & MWKMOD_CTRL) {
			command(C_HIDDEN);
			return;
		}
#endif
		go_up(act);
		return;
	case MWKEY_DELETE: case 127:
		command(C_DELETE);
		return;
	case MWKEY_F2:       command(C_RENAME); return;
#ifdef SXLINUX
	case MWKEY_F3:       command(C_TWO); return;
#endif
	case MWKEY_F5:       command(C_REFRESH); return;
	case MWKEY_F10:      mbar_open(0); return;
	case MWKEY_TAB:
		if (two)
			set_active(!act);
		return;
	case 3:  command(C_COPY); return;	/* Ctrl+C */
	case 24: command(C_CUT); return;	/* Ctrl+X */
	case 22: command(C_PASTE); return;	/* Ctrl+V */
	case 20: command(C_NEWTAB); return;	/* Ctrl+T */
	case 23: command(C_CLOSETAB); return;	/* Ctrl+W */
	case 12: command(C_GOTO); return;	/* Ctrl+L */
	case MWKEY_ESCAPE:
		unmark(act);
		return;
	}
	/* a letter: the next name that starts with it */
	if (ch > ' ' && ch < 127) {
		c = ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
		for (k = 1; k <= pp->n; k++) {
			i = (pp->sel + k) % pp->n;
			if ((pp->e[i].name[0] | 32) == c) {
				select_row(act, i);
				break;
			}
		}
	}
}

/* ---------- main ---------- */

int main(int argc, char **argv)
{
	GR_EVENT ev;
	GR_SCREEN_INFO si;
	char start[PATHLEN], word[8];
	int fd, n, empty = 0;
	const char *usb_msg = NULL;

	load_home();
	if (argc > 1 && argv[1][0] == '/')
		strncpy(start, argv[1], PATHLEN - 1);
	else if (argc > 1 && !strcmp(argv[1], TRASH_VIEW))
		strcpy(start, TRASH_VIEW);	/* the desktop's Trash icon */
	else if (argc > 1 && !strcmp(argv[1], "EmptyTrash")) {
		strcpy(start, TRASH_VIEW);	/* its Empty Trash: ask first */
		empty = 1;
	}
	else if (home[0])
		strcpy(start, home);
	else if (!getcwd(start, PATHLEN) || !start[0])
		strcpy(start, "/");
	start[PATHLEN - 1] = '\0';
	if (strcmp(start, "/") && start[strlen(start) - 1] == '/')
		start[strlen(start) - 1] = '\0';
	if (on_usb(start) && (usb_msg = usb_mount()) != NULL)
		strcpy(start, home[0] ? home : "/");

	fd = open(PANES_FILE, O_RDONLY);
	if (fd >= 0) {
		n = read(fd, word, sizeof(word) - 1);
		close(fd);
		two = n >= 2 && word[0] == 'o' && word[1] == 'n';
	}

	if (GrOpen() < 0) {
		fprintf(stderr, "sxfiles: can't open Nano-X\n");
		return 1;
	}
	theme_load();
	GrGetScreenInfo(&si);
	scr_cols = si.cols;
	scr_rows = si.rows;
	if (win_w > si.cols - 20)
		win_w = si.cols - 20;
	if (win_h > si.rows - 60)
		win_h = si.rows - 60;
	init_lut();
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	gcx = GrNewGC();
	GrSetGCForeground(gcx, C_WHITE);
	GrSetGCMode(gcx, GR_MODE_XOR);
	gcb = GrNewGC();
	GrSetGCUseBackground(gcb, GR_FALSE);
	{
		GR_SIZE w, h, b;

		GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
		font_h = h;
	}

	ntabs = 1;
	strcpy(tabs[0].path[0], start);
	strcpy(tabs[0].path[1], "/");
	tabs[0].act = 0;
	layout();
	show_tab(0);

	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, "Files", GR_ROOT_WINDOW_ID,
	                    -1, -1, win_w, win_h, C_FACE);
	GrSelectEvents(win, WIN_EVENTS);
	GrMapWindow(win);
	GrSetFocus(win);
	set_title();
	if (empty)
		command(C_EMPTY);
	if (usb_msg)
		message("USB Stick", usb_msg);

	for (;;) {
		if (rep_pane >= 0)	/* a scroll arrow held: wait, then repeat */
			GrGetNextEventTimeout(&ev, rep_count ? 50L : 350L);
		else if (mark_pane >= 0 && mark_out)
			GrGetNextEventTimeout(&ev, 50L);
		else if (ex_on)		/* exposures: paint once they have all come */
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else
			GrGetNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_TIMEOUT:
			if (rep_pane >= 0) {
				rep_count++;
				scroll(rep_pane, rep_by);
			} else if (mark_pane >= 0 && mark_out)
				mark_drag(mark_x, mark_y);
			if (mbox_on && ex_on) {
				mbox_hide();
				expose_paint(draw_all);
				mbox_show();
			} else
				expose_paint(draw_all);
			break;
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.wid == win)
				expose_add(&ev.exposure);
			else if (menu && ev.exposure.wid == menu)
				m_event(&ev);
			else if (dlg && ev.exposure.wid == dlg)
				dlg_draw();
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			if (dlg) {			/* buttons work on release */
				if (ev.button.wid == dlg)
					dlg_press(ev.button.x, ev.button.y);
				break;
			}
			if (menu && ev.button.wid == menu)
				break;			/* chosen on release */
			button_down(&ev.button);
			break;
		case GR_EVENT_TYPE_BUTTON_UP:
			rep_pane = -1;
			if (dlg) {
				if (ev.button.wid == dlg)
					dlg_button(ev.button.x, ev.button.y);
			} else if (dnd_pane >= 0) {
				dnd_end();
			} else if (mark_pane >= 0) {
				if (mbox_on)
					mark_drag(ev.button.x, ev.button.y);
				mark_end();
			} else if (drag_pane >= 0) {
				drag_pane = -1;
				GrSelectEvents(win, WIN_EVENTS);
			} else if (menu && ev.button.wid == menu)
				m_event(&ev);
			break;
		case GR_EVENT_TYPE_MOUSE_MOTION:
			if (dnd_pane >= 0 && ev.mouse.wid == win && !dlg)
				dnd_motion(ev.mouse.x, ev.mouse.y);
			else if (drag_pane >= 0)
				thumb_drag(ev.mouse.y);
			else if (mark_pane >= 0 && ev.mouse.wid == win) {
				/* only the last of a run of moves is drawn */
				if (GrQueueLength() == 0)
					mark_drag(ev.mouse.x, ev.mouse.y);
			}
			else if (menu && ev.mouse.wid == menu)
				m_event(&ev);
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			key_down(ev.keystroke.ch, ev.keystroke.modifiers);
			break;
		case GR_EVENT_TYPE_UPDATE:
			if (ev.update.wid == win && ev.update.utype == GR_UPDATE_SIZE &&
			    (ev.update.width != win_w || ev.update.height != win_h)) {
				win_w = ev.update.width;
				win_h = ev.update.height;
				mark_end();
				m_close();
				layout();
				for (n = 0; n < npanes(); n++)
					scroll_to_sel(n);
				GrClearWindow(win, GR_TRUE);
			}
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			GrClose();
			return 0;
		}
	}
}
