/*
 * sxusers - User Accounts, and the permissions of a file or a folder.
 *
 *   sxusers              the accounts and the groups
 *   sxusers PATH         who may read, change and run PATH: its owner,
 *                        its group and the nine permission bits (Files >
 *                        Permissions...)
 *
 * An administrator (root, or a member of the group wheel) can make,
 * change and delete accounts and groups, and give any file away. Any
 * other user can only change their own password and the permissions of
 * their own files.
 *
 * It is installed setuid root (rcS: mode 4755), but works as the user
 * who runs it: main() gives root up first of all, and only as_root(1)
 * takes it back, around the few calls that need it. The first change
 * asks for the user's own password, as sudo does, and it is good for
 * five minutes; root is not asked.
 *
 * The account files are sxacct.h's.
 *
 * On a PC (make CC=gcc CFLAGS='-O2 -DHOSTTEST -DSYSROOT=\"/tmp/sxl\"'
 * CRYPT=-lcrypt) the account files are SYSROOT/etc/..., nothing is
 * chowned, and SXUSERS_UID says which user it is.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <limits.h>
#include <dirent.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include "nano-X.h"

static GR_GC_ID gc;
#include "sxfield.h"
#include "sxpaint.h"
#include "sxradio.h"
#include "sxtheme.h"
#include "sxacct.h"
#define CHOICE_MAX	2
#define CHOICE_VALS	64
#include "sxchoice.h"

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define C_NAVY		GR_RGB(0, 0, 128)
#define C_RED		GR_RGB(128, 0, 0)

#define ROW_H		18
#define BTN_H		23
#define FIELD_H		20
#define LINE		63		/* longest name or password typed */
#define AUTH_TIME	(5 * 60)	/* seconds a password is good for */
#define NOLOGIN		"/bin/false"	/* the shell of an account that is off */
#define FAT_MAGIC	0x4d44

/* the accounts window */
#define WIN_W		470
#define WIN_H		330
#define PANEL_Y		28
#define PANEL_H		246
#define LIST_X		18
#define LIST_Y		38
#define LIST_W		152
#define LIST_ROWS	10
#define LIST_H		(LIST_ROWS * ROW_H + 4)
#define SIDE_X		186
#define SIDE_W		(WIN_W - SIDE_X - 18)
#define FULL_X		(SIDE_X + 62)
#define FULL_Y		74
#define ADMIN_Y		102
#define ON_Y		144
#define OPEN_Y		162
#define UMARK_Y		198		/* the groups of a user */
#define UMARK_ROWS	3
#define GMARK_Y		104		/* the users of a group */
#define GMARK_ROWS	8
#define STAT_Y		(PANEL_Y + PANEL_H + 5)

/* the permissions window */
#define FILE_W		330
#define FILE_H		292
#define BOX_X		76
#define BOX_W		160
#define BOX_H		22
#define OWNER_Y		50
#define GROUP_Y		78
#define GRID_Y		112
#define GRID_X		150		/* the first column's middle */
#define GRID_W		60
#define INSIDE_Y	194
#define MODE_Y		216

enum { P_USERS, P_GROUPS, P_FILE };

static int page;
static GR_WINDOW_ID win;
static int win_w = WIN_W, win_h = WIN_H, font_h = 13;
static char status[120];
static int status_err;

/* who runs this */
static uid_t me;
static char my_name[40];
static int is_admin;
static time_t auth_until;

/* ---------- drawing ---------- */

static void fill(GR_WINDOW_ID w, GR_COLOR c, int x, int y, int wd, int ht)
{
	GrSetGCForeground(gc, c);
	GrFillRect(w, gc, x, y, wd, ht);
}

static void line(GR_WINDOW_ID w, GR_COLOR c, int x0, int y0, int x1, int y1)
{
	GrSetGCForeground(gc, c);
	GrLine(w, gc, x0, y0, x1, y1);
}

static void text(GR_WINDOW_ID w, GR_COLOR c, int x, int y, const char *s)
{
	GrSetGCForeground(gc, c);
	GrText(w, gc, x, y, (void *)s, strlen(s), GR_TFTOP);
}

static int text_w(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, strlen(s), GR_TFTOP, &w, &h, &b);
	font_h = h;
	return w;
}

/* text cut to fit wd pixels, "..." at its start (a path) or its end */
static void text_fit(GR_WINDOW_ID w, GR_COLOR c, int x, int y, const char *s, int wd,
		     int from_end)
{
	char buf[PATH_MAX + 4];
	int n = strlen(s), i;

	if (text_w(s) <= wd) {
		text(w, c, x, y, s);
		return;
	}
	for (i = 1; i < n; i++) {
		if (from_end)
			snprintf(buf, sizeof(buf), "...%s", s + i);
		else
			snprintf(buf, sizeof(buf), "%.*s...", n - i, s);
		if (text_w(buf) <= wd)
			break;
	}
	text(w, c, x, y, buf);
}

static void raised(GR_WINDOW_ID w, int x, int y, int wd, int ht)
{
	line(w, C_WHITE, x, y, x + wd - 2, y);
	line(w, C_WHITE, x, y, x, y + ht - 2);
	line(w, C_DKGRAY, x + 1, y + ht - 2, x + wd - 2, y + ht - 2);
	line(w, C_DKGRAY, x + wd - 2, y + 1, x + wd - 2, y + ht - 2);
	line(w, C_BLACK, x, y + ht - 1, x + wd - 1, y + ht - 1);
	line(w, C_BLACK, x + wd - 1, y, x + wd - 1, y + ht - 1);
}

static void sunken(GR_WINDOW_ID w, int x, int y, int wd, int ht)
{
	line(w, C_DKGRAY, x, y, x + wd - 1, y);
	line(w, C_DKGRAY, x, y, x, y + ht - 1);
	line(w, C_BLACK, x + 1, y + 1, x + wd - 2, y + 1);
	line(w, C_BLACK, x + 1, y + 1, x + 1, y + ht - 2);
	line(w, C_WHITE, x, y + ht - 1, x + wd - 1, y + ht - 1);
	line(w, C_WHITE, x + wd - 1, y, x + wd - 1, y + ht - 1);
}

/* a label that is grey when it can't be used */
static void label(GR_WINDOW_ID w, int x, int y, const char *s, int can)
{
	if (!can)
		text(w, C_WHITE, x + 1, y + 1, s);
	text(w, can ? C_BLACK : C_DKGRAY, x, y, s);
}

static void check(GR_WINDOW_ID w, int x, int y, int on, int can)
{
	int i;

	fill(w, can ? C_WHITE : C_FACE, x + 2, y + 2, 10, 10);
	sunken(w, x, y, 13, 13);
	for (i = 0; on && i < 3; i++) {
		line(w, can ? C_BLACK : C_DKGRAY, x + 3, y + 5 + i, x + 5, y + 7 + i);
		line(w, can ? C_BLACK : C_DKGRAY, x + 5, y + 7 + i, x + 9, y + 3 + i);
	}
}

#include "sxscroll.h"

/* ---------- buttons, for the window and for its dialog ---------- */

enum { B_NONE, B_NEW, B_DEL, B_PW, B_SAVE, B_CLOSE, B_D0, B_D1, B_D2 };

struct button {
	int id, x, y, w, on;
	const char *label;
};

static struct button btns[8], dbtns[3];
static int nbtns, ndbtns, pressed;

static void draw_button(GR_WINDOW_ID w, const struct button *b, int def)
{
	int x = b->x, y = b->y, wd = b->w, ht = BTN_H, d = pressed == b->id;

	fill(w, C_FACE, x, y, wd, ht);
	if (def) {			/* what Enter does: a black frame */
		GrSetGCForeground(gc, C_BLACK);
		GrRect(w, gc, x, y, wd, ht);
		x++, y++, wd -= 2, ht -= 2;
	}
	if (d) {
		GrSetGCForeground(gc, C_DKGRAY);
		GrRect(w, gc, x, y, wd, ht);
	} else
		raised(w, x, y, wd, ht);
	label(w, b->x + (b->w - text_w(b->label)) / 2 + d, b->y + 5 + d, b->label, b->on);
}

static int find_button(const struct button *b, int n, int x, int y)
{
	int i;

	for (i = 0; i < n; i++)
		if (b[i].on && x >= b[i].x && x < b[i].x + b[i].w &&
		    y >= b[i].y && y < b[i].y + BTN_H)
			return b[i].id;
	return B_NONE;
}

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

/* ---------- being root ---------- */

/* take root back for a call that needs it, or give it up again */
static void as_root(int on)
{
#ifndef HOSTTEST
	if (seteuid(on ? 0 : me) < 0 && !on)
		_exit(1);		/* never go on as root by mistake */
#else
	(void)on;
#endif
}

/* may this user change the accounts (as the files say now) */
static void find_me(void)
{
	char buf[ACCT_LINE], s[16], list[ACCT_LINE];
	FILE *f = fopen(PASSWD, "r");

	my_name[0] = '\0';
	while (f && !my_name[0] && fgets(buf, sizeof(buf), f))
		if (line_field(buf, 2, s, sizeof(s)) && s[0] && (uid_t)atoi(s) == me)
			line_field(buf, 0, my_name, sizeof(my_name));
	if (f)
		fclose(f);
	is_admin = me == 0 || (my_name[0] && get_field(GROUP, "wheel", 3, list, sizeof(list)) &&
			       in_list(list, my_name));
}

/* ---------- the accounts, as the files have them ---------- */

#define MAXU		64
#define MAXG		48

static struct user {
	char name[40], full[LINE + 1];
	int uid;
	int on;				/* may sign in */
	int open;			/* others may look in the home; -1: no home to set */
} us[MAXU];
static int nu;

static struct group {
	char name[40];
	int gid;
	char mem[ACCT_LINE];
} gs[MAXG];
static int ng;

static int sel[2], top[2];		/* the chosen row of each page's list */

static int is_member(int g, int u)
{
	return gs[g].gid == USERS_GID ? us[u].uid != 0 : in_list(gs[g].mem, us[u].name);
}

static int user_admin(int u)
{
	int g;

	if (us[u].uid == 0)
		return 1;
	for (g = 0; g < ng; g++)
		if (gs[g].gid == WHEEL_GID)
			return in_list(gs[g].mem, us[u].name);
	return 0;
}

/* a home folder whose permissions can be set: not one on /data (FAT) */
static int home_open(const char *name)
{
	char path[100];
	struct stat st;

	snprintf(path, sizeof(path), SYSROOT "/home/%s", name);
	if (lstat(path, &st) < 0 || !S_ISDIR(st.st_mode))
		return -1;
	return (st.st_mode & 0055) != 0;
}

static void load_files(void)
{
	char buf[ACCT_LINE], s[80];
	FILE *f;
	int i;

	nu = ng = 0;
	f = fopen(PASSWD, "r");
	while (f && nu < MAXU && fgets(buf, sizeof(buf), f)) {
		struct user *u = &us[nu];

		if (!line_field(buf, 2, s, sizeof(s)) || !s[0])
			continue;
		u->uid = atoi(s);
		if (u->uid != 0 && (u->uid < FIRST_UID || u->uid > LAST_UID))
			continue;
		line_field(buf, 0, u->name, sizeof(u->name));
		line_field(buf, 4, u->full, sizeof(u->full));
		u->full[strcspn(u->full, ",")] = '\0';	/* "Name,room,phone,..." */
		line_field(buf, 6, s, sizeof(s));
		u->on = strcmp(s, NOLOGIN) != 0;
		u->open = u->uid ? home_open(u->name) : 0;
		nu++;
	}
	if (f)
		fclose(f);
	f = fopen(GROUP, "r");
	while (f && ng < MAXG && fgets(buf, sizeof(buf), f)) {
		struct group *g = &gs[ng];

		if (!line_field(buf, 2, s, sizeof(s)) || !s[0])
			continue;
		g->gid = atoi(s);
		line_field(buf, 0, g->name, sizeof(g->name));
		line_field(buf, 3, g->mem, sizeof(g->mem));
		ng++;
	}
	if (f)
		fclose(f);
	for (i = 0; i < 2; i++)
		if (sel[i] < 0)
			sel[i] = 0;
}

/* ---------- the chosen one, as the window shows it ---------- */

static struct field full_f;
static char ed_full[LINE + 1];
static int foc;				/* the full name has the cursor */
static struct edit {
	int admin, on, open;
	char mark[MAXU];		/* each row of the list of ticks */
} ed, was;

static int rows[MAXU], nrows;		/* the list on the left: us[] or gs[] */
static int marks[MAXU], nmarks, mtop;	/* the list of ticks: gs[] or us[] */
static int row_busy;			/* which bar the mouse holds: 1 left, 2 ticks */

static int cur(void)
{
	return nrows ? rows[sel[page]] : -1;
}

/* the lists for this page, and the chosen row's settings */
static void load_page(void)
{
	int i, c;

	nrows = nmarks = mtop = 0;
	if (page == P_USERS) {
		for (i = 0; i < nu; i++)
			rows[nrows++] = i;
		for (i = 0; i < ng; i++)	/* wheel is the Administrator choice */
			if (gs[i].gid >= FIRST_UID && gs[i].gid <= LAST_UID)
				marks[nmarks++] = i;
	} else {
		for (i = 0; i < ng; i++)
			if (gs[i].gid != 0 && gs[i].gid <= LAST_UID)
				rows[nrows++] = i;
		for (i = 0; i < nu; i++)
			if (us[i].uid != 0)
				marks[nmarks++] = i;
	}
	if (sel[page] >= nrows)
		sel[page] = nrows ? nrows - 1 : 0;
	if (top[page] > sel[page])
		top[page] = sel[page];
	if (sel[page] >= top[page] + LIST_ROWS)
		top[page] = sel[page] - LIST_ROWS + 1;
	memset(&was, 0, sizeof(was));
	ed_full[0] = '\0';
	c = cur();
	if (c >= 0 && page == P_USERS) {
		snprintf(ed_full, sizeof(ed_full), "%s", us[c].full);
		was.admin = user_admin(c);
		was.on = us[c].on;
		was.open = us[c].open;
		for (i = 0; i < nmarks; i++)
			was.mark[i] = is_member(marks[i], c);
	} else if (c >= 0)
		for (i = 0; i < nmarks; i++)
			was.mark[i] = is_member(c, marks[i]);
	field_init(&full_f, ed_full, LINE, 0);
	ed = was;
}

/* what can be changed about the chosen one */
static int can_full(void)
{
	return page == P_USERS && is_admin && cur() >= 0 && us[cur()].uid != 0;
}

static int can_type(void)		/* nobody shuts themselves out */
{
	return can_full() && (uid_t)us[cur()].uid != me;
}

static int can_open(void)
{
	return can_full() && was.open >= 0;	/* not for a home on /data */
}

static int can_mark(int i)
{
	int c = cur();

	if (!is_admin || c < 0)
		return 0;
	if (page == P_USERS)
		return us[c].uid != 0;
	return gs[c].gid != USERS_GID &&
	       !(gs[c].gid == WHEEL_GID && (uid_t)us[marks[i]].uid == me);
}

static int can_delete(void)
{
	int c = cur();

	if (!is_admin || c < 0)
		return 0;
	if (page == P_USERS)		/* the last one: Set Up would come back */
		return us[c].uid != 0 && (uid_t)us[c].uid != me && nmarks >= 0 && nu > 2;
	return gs[c].gid >= FIRST_UID;
}

static int can_password(void)
{
	return page == P_USERS && cur() >= 0 && (is_admin || (uid_t)us[cur()].uid == me);
}

static int dirty(void)
{
	int c = cur();

	if (c < 0 || page == P_FILE)
		return 0;
	return memcmp(&ed, &was, sizeof(ed)) ||
	       (page == P_USERS && strcmp(ed_full, us[c].full));
}

/* ---------- the accounts window ---------- */

static void put_button(int id, int x, int y, int w, const char *l, int on)
{
	struct button *b = &btns[nbtns++];

	b->id = id;
	b->x = x;
	b->y = y;
	b->w = w;
	b->label = l;
	b->on = on;
}

static void set_buttons(void)
{
	int y = win_h - BTN_H - 8;

	nbtns = 0;
	if (page == P_FILE) {
		put_button(B_SAVE, win_w - 2 * 81, y, 75, "OK", 1);
		put_button(B_CLOSE, win_w - 81, y, 75, "Cancel", 1);
		return;
	}
	put_button(B_SAVE, win_w - 2 * 83, y, 75, "Save", dirty());
	put_button(B_CLOSE, win_w - 83, y, 75, "Close", 1);
	put_button(B_NEW, LIST_X, LIST_Y + LIST_H + 7, 73, "New...", is_admin);
	put_button(B_DEL, LIST_X + LIST_W - 73, LIST_Y + LIST_H + 7, 73, "Delete...", can_delete());
	if (page == P_USERS)
		put_button(B_PW, 8, y, 128, "Change Password...", can_password());
}

static void draw_buttons(void)
{
	int i;

	set_buttons();
	for (i = 0; i < nbtns; i++)
		draw_button(win, &btns[i], btns[i].id == B_SAVE && btns[i].on);
}

static void draw_status(void)
{
	int y = page == P_FILE ? win_h - BTN_H - 30 : STAT_Y;

	fill(win, C_FACE, 8, y, win_w - 16, 15);
	if (status[0])
		text_fit(win, status_err ? C_RED : C_BLACK, 10, y, status, win_w - 20, 0);
}

static void say(const char *s, int err)
{
	snprintf(status, sizeof(status), "%s", s);
	status_err = err;
	draw_status();
	GrFlush();
}

static struct sbar list_bar(void)
{
	struct sbar b = { LIST_X + LIST_W - 2 - SB_W, LIST_Y + 2, LIST_H - 4,
			  nrows, LIST_ROWS, top[page] };

	return b;
}

static int mark_y(void)
{
	return page == P_USERS ? UMARK_Y : GMARK_Y;
}

static int mark_rows(void)
{
	return page == P_USERS ? UMARK_ROWS : GMARK_ROWS;
}

static struct sbar mark_bar(void)
{
	struct sbar b = { SIDE_X + SIDE_W - 2 - SB_W, mark_y() + 2, mark_rows() * ROW_H,
			  nmarks, mark_rows(), mtop };

	return b;
}

static void draw_list(void)
{
	struct sbar b = list_bar();
	int i, y, w = LIST_W - 4 - (nrows > LIST_ROWS ? SB_W : 0);
	const char *s;

	sunken(win, LIST_X, LIST_Y, LIST_W, LIST_H);
	for (i = top[page]; i < top[page] + LIST_ROWS; i++) {
		y = LIST_Y + 2 + (i - top[page]) * ROW_H;
		fill(win, i < nrows && i == sel[page] ? C_SEL : C_WHITE, LIST_X + 2, y, w, ROW_H);
		if (i >= nrows)
			continue;
		s = page == P_USERS ? us[rows[i]].name : gs[rows[i]].name;
		text_fit(win, i == sel[page] ? C_SELTEXT : C_BLACK, LIST_X + 6, y + 2, s, w - 8, 0);
	}
	if (nrows > LIST_ROWS)
		sb_draw(win, &b);
}

static void draw_mark(int i)
{
	int y = mark_y() + 2 + (i - mtop) * ROW_H, k = marks[i];
	const char *s = page == P_USERS ? gs[k].name : us[k].name;

	check(win, SIDE_X + 6, y + 2, ed.mark[i], can_mark(i));
	text_fit(win, can_mark(i) ? C_BLACK : C_DKGRAY, SIDE_X + 26, y + 2, s,
		 SIDE_W - 30 - SB_W, 0);
}

static void draw_marks(void)
{
	struct sbar b = mark_bar();
	int i, y = mark_y(), n = mark_rows(), h = n * ROW_H + 4;

	fill(win, C_WHITE, SIDE_X + 2, y + 2, SIDE_W - 4 - (nmarks > n ? SB_W : 0), h - 4);
	sunken(win, SIDE_X, y, SIDE_W, h);
	for (i = mtop; i < nmarks && i < mtop + n; i++)
		draw_mark(i);
	if (nmarks > n)
		sb_draw(win, &b);
	if (!nmarks)
		text(win, C_DKGRAY, SIDE_X + 8, y + 5, page == P_USERS ?
		     "No other groups. The Groups page makes them." : "No users yet.");
}

static void draw_full(void)
{
	if (!can_full()) {
		fill(win, C_FACE, FULL_X + 2, FULL_Y + 2, SIDE_X + SIDE_W - FULL_X - 4, FIELD_H - 4);
		text(win, C_DKGRAY, FULL_X + 5, FULL_Y + 4, ed_full);
	} else
		field_draw(&full_f, win, FULL_X + 2, FULL_Y + 2, SIDE_X + SIDE_W - FULL_X - 4,
			   FIELD_H - 4, foc);
	sunken(win, FULL_X, FULL_Y, SIDE_X + SIDE_W - FULL_X, FIELD_H);
}

static void draw_types(void)
{
	int c = can_type();

	sx_radio(win, gc, SIDE_X, ADMIN_Y, ed.admin);
	label(win, SIDE_X + 20, ADMIN_Y, "Administrator (settings, programs, sudo)", c);
	sx_radio(win, gc, SIDE_X, ADMIN_Y + 19, !ed.admin);
	label(win, SIDE_X + 20, ADMIN_Y + 19, "Standard user", c);
	check(win, SIDE_X, ON_Y, ed.on, c);
	label(win, SIDE_X + 20, ON_Y, "May sign in", c);
	check(win, SIDE_X, OPEN_Y, ed.open != 0, can_open());	/* on /data they may */
	label(win, SIDE_X + 20, OPEN_Y, "Others may look in the home folder", can_open());
}

static void draw_side(void)
{
	char buf[120], home[100];
	int c = cur(), n;

	fill(win, C_FACE, SIDE_X, LIST_Y, SIDE_W, PANEL_Y + PANEL_H - LIST_Y - 4);
	if (c < 0)
		return;
	if (page == P_USERS) {
		snprintf(buf, sizeof(buf), "%s, number %d", us[c].name, us[c].uid);
		text_fit(win, C_NAVY, SIDE_X, LIST_Y, buf, SIDE_W, 0);
		snprintf(buf, sizeof(buf), SYSROOT "/home/%s", us[c].name);
		n = us[c].uid ? readlink(buf, home, sizeof(home) - 1) : -1;
		if (n > 0) {
			home[n] = '\0';
			snprintf(buf, sizeof(buf), "Home folder: %s", home);
		} else if (us[c].uid)
			snprintf(buf, sizeof(buf), "Home folder: /home/%s", us[c].name);
		else
			strcpy(buf, "The system's own account. Home folder: /root");
		text_fit(win, C_BLACK, SIDE_X, LIST_Y + 16, buf, SIDE_W, 0);
		label(win, SIDE_X, FULL_Y + 4, "Full name:", can_full());
		draw_full();
		draw_types();
		text(win, C_BLACK, SIDE_X, UMARK_Y - 16, "Groups:");
	} else {
		snprintf(buf, sizeof(buf), "%s, number %d", gs[c].name, gs[c].gid);
		text_fit(win, C_NAVY, SIDE_X, LIST_Y, buf, SIDE_W, 0);
		text(win, C_BLACK, SIDE_X, LIST_Y + 16,
		     gs[c].gid == WHEEL_GID ? "The administrators. They may use sudo." :
		     gs[c].gid == USERS_GID ? "Every account is in it." :
		     "Files can belong to a group: see Permissions");
		if (gs[c].gid >= FIRST_UID)
			text(win, C_BLACK, SIDE_X, LIST_Y + 30, "in Files, a right-click on a file.");
		text(win, C_BLACK, SIDE_X, GMARK_Y - 16, "Members:");
	}
	draw_marks();
}

static const char *const tab_name[2] = { "Users", "Groups" };
#define TAB_W		62
#define TAB_X(i)	(10 + (i) * TAB_W)

static void draw_tabs(void)
{
	int i, x, y;

	fill(win, C_FACE, 0, 0, WIN_W, PANEL_Y);
	raised(win, 8, PANEL_Y, WIN_W - 16, PANEL_H);
	for (i = 0; i < 2; i++) {
		x = TAB_X(i);
		y = i == page ? 6 : 8;
		line(win, C_WHITE, x + 2, y, x + TAB_W - 4, y);
		line(win, C_WHITE, x, y + 2, x, PANEL_Y - 1);
		line(win, C_DKGRAY, x + TAB_W - 3, y + 1, x + TAB_W - 3, PANEL_Y - 1);
		line(win, C_BLACK, x + TAB_W - 2, y + 2, x + TAB_W - 2, PANEL_Y - 1);
		if (i == page)			/* joined to the panel */
			fill(win, C_FACE, x + 1, PANEL_Y, TAB_W - 4, 1);
		text(win, C_BLACK, x + (TAB_W - text_w(tab_name[i])) / 2, y + 4, tab_name[i]);
		if (i == page)
			text(win, C_BLACK, x + (TAB_W - text_w(tab_name[i])) / 2 + 1, y + 4,
			     tab_name[i]);
	}
}

static void draw_file(void);

static void draw_all(void)
{
	if (page == P_FILE) {
		draw_file();
		return;
	}
	if (in_paint(0, 0, WIN_W, PANEL_Y + 1))
		draw_tabs();
	if (in_paint(8, PANEL_Y, LIST_X + LIST_W, PANEL_H)) {
		fill(win, C_FACE, 9, PANEL_Y + 1, SIDE_X - 9, PANEL_H - 3);
		draw_list();
	}
	if (in_paint(SIDE_X, PANEL_Y, SIDE_W, PANEL_H))
		draw_side();
	if (in_paint(0, PANEL_Y + PANEL_H, WIN_W, WIN_H)) {
		fill(win, C_FACE, 0, PANEL_Y + PANEL_H, WIN_W, WIN_H - PANEL_Y - PANEL_H);
		draw_status();
	}
	draw_buttons();
	/* the panel's right edge, which the side's paint may have touched */
	line(win, C_DKGRAY, WIN_W - 10, PANEL_Y + 1, WIN_W - 10, PANEL_Y + PANEL_H - 2);
}

/* the chosen row changed, or what it shows */
static void redraw(void)
{
	draw_list();
	draw_side();
	draw_buttons();
}

/* ---------- a dialog, a child window ---------- */

enum { D_NONE, D_AUTH, D_NEWUSER, D_PASS, D_NEWGROUP, D_DELUSER, D_DELGROUP, D_UNSAVED,
       D_SYSTEM };

#define DF	4			/* fields */
static GR_WINDOW_ID dlg;
static int d_kind, d_w, d_h, d_foc, d_nf, d_nt, d_check;
static const char *d_title, *d_clabel;
static char d_text[3][100], d_say[100];
static int d_err;
static struct {
	const char *label;
	int secret;
	char s[LINE + 1];
	struct field f;
} df[DF];
static void (*after)(void);		/* what waits for the password */

#define D_TITLE		20
#define DF_X		100
#define DF_Y(i)		(D_TITLE + 10 + d_nt * 16 + (i) * 26)

static void d_field(int i)
{
	struct field f = df[i].f;
	char stars[LINE + 1];
	int n = strlen(df[i].s);

	if (df[i].secret) {
		memset(stars, '*', n);
		stars[n] = '\0';
		f.s = stars;
	}
	field_draw(&f, dlg, DF_X + 2, DF_Y(i) + 2, d_w - DF_X - 16, FIELD_H - 4, i == d_foc);
	df[i].f.off = f.off;
	sunken(dlg, DF_X, DF_Y(i), d_w - DF_X - 12, FIELD_H);
}

static int d_check_y(void)
{
	return DF_Y(d_nf) + 2;
}

static void d_status(void)
{
	int y = d_h - BTN_H - 30;

	fill(dlg, C_FACE, 6, y, d_w - 12, 15);
	if (d_say[0])
		text_fit(dlg, d_err ? C_RED : C_BLACK, 12, y, d_say, d_w - 24, 0);
}

static void d_draw(void)
{
	int i;

	fill(dlg, C_FACE, 0, 0, d_w, d_h);
	raised(dlg, 0, 0, d_w, d_h);
	fill(dlg, C_CAP, 3, 3, d_w - 6, D_TITLE - 2);
	text(dlg, C_CAPTEXT, 8, 5, d_title);
	text(dlg, C_CAPTEXT, 9, 5, d_title);
	for (i = 0; i < d_nt; i++)
		text_fit(dlg, C_BLACK, 12, D_TITLE + 10 + i * 16, d_text[i], d_w - 24, 0);
	for (i = 0; i < d_nf; i++) {
		text(dlg, C_BLACK, 12, DF_Y(i) + 4, df[i].label);
		d_field(i);
	}
	if (d_clabel) {
		check(dlg, 12, d_check_y(), d_check, 1);
		text(dlg, C_BLACK, 32, d_check_y(), d_clabel);
	}
	d_status();
	for (i = 0; i < ndbtns; i++)
		draw_button(dlg, &dbtns[i], i == 0);
}

static void d_tell(const char *s, int err)
{
	snprintf(d_say, sizeof(d_say), "%s", s);
	d_err = err;
	d_status();
	GrFlush();
}

static void d_close(void)
{
	int i;

	if (dlg)
		GrDestroyWindow(dlg);
	dlg = 0;
	d_kind = D_NONE;
	for (i = 0; i < DF; i++)
		memset(df[i].s, 0, sizeof(df[i].s));	/* passwords */
	GrSetFocus(win);
}

/* start a dialog: then add its text and fields, and d_open() shows it */
static void d_new(int kind, const char *title)
{
	d_close();
	d_kind = kind;
	d_title = title;
	d_nf = d_nt = d_foc = d_check = 0;
	d_clabel = NULL;
	d_say[0] = '\0';
}

static void d_line(const char *s)
{
	snprintf(d_text[d_nt++], sizeof(d_text[0]), "%s", s);
}

static void d_add(const char *l, int secret)
{
	df[d_nf].label = l;
	df[d_nf].secret = secret;
	df[d_nf].s[0] = '\0';
	field_init(&df[d_nf].f, df[d_nf].s, LINE, 0);
	d_nf++;
}

static void d_open(const char *b0, const char *b1, const char *b2)
{
	const char *l[3] = { b0, b1, b2 };
	int i, x, w;

	d_w = win_w < 340 ? win_w - 16 : 330;
	d_h = d_check_y() + (d_clabel ? 22 : 0) + 24 + BTN_H + 10;
	ndbtns = b2 ? 3 : 2;
	x = d_w - 10;
	for (i = ndbtns - 1; i >= 0; i--) {
		w = text_w(l[i]) + 24;
		if (w < 72)
			w = 72;
		x -= w;
		dbtns[i].id = B_D0 + i;
		dbtns[i].label = l[i];
		dbtns[i].x = x;
		dbtns[i].y = d_h - BTN_H - 9;
		dbtns[i].w = w;
		dbtns[i].on = 1;
		x -= 6;
	}
	dlg = GrNewWindow(win, (win_w - d_w) / 2, (win_h - d_h) / 2 - 8, d_w, d_h, 0, C_FACE, 0);
	/* BUTTON_UP too, so a click stays with the dialog */
	GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN);
	GrMapWindow(dlg);
	GrSetFocus(dlg);
}

/* do fn, after asking for this user's own password if it is time to */
static void with_password(void (*fn)(void))
{
	char buf[100];
	time_t now = time(NULL);

	find_me();
	/* a clock set back must not make the password good for longer */
	if (me == 0 || (now < auth_until && auth_until <= now + AUTH_TIME)) {
		fn();
		return;
	}
	after = fn;
	d_new(D_AUTH, "Your Password");
	snprintf(buf, sizeof(buf), "Type the password of %s, to go on.", my_name);
	d_line(buf);
	d_add("Password:", 1);
	d_open("OK", "Cancel", NULL);
}

static void check_password(void)
{
	void (*fn)(void) = after;
	int ok;

	d_tell("Checking...", 0);
	as_root(1);
	ok = check_pw(my_name, df[0].s);
	as_root(0);
	memset(df[0].s, 0, sizeof(df[0].s));
	field_init(&df[0].f, df[0].s, LINE, 0);
	if (!ok) {
		syslog(LOG_WARNING, "wrong password for %s", my_name);
		sleep(1);
		d_field(0);
		d_tell("The password is wrong. Try again.", 1);
		return;
	}
	auth_until = time(NULL) + AUTH_TIME;
	after = NULL;
	d_close();
	fn();
}

/* ---------- changing a file, or all of a folder ---------- */

struct change {
	int del;
	int uid, gid;			/* -1: as it was */
	int mode;			/* -1: as it was */
};
static int nfail;

/*
 * Change (or delete) name, seen from the open folder at, and everything
 * in it. Links are not followed. A folder's x means "may be opened" and
 * would make every file inside a program, so only programs get it.
 */
static void tree(int at, const char *name, const struct change *c, int first, int inside)
{
	struct stat st;
	struct dirent *e;
	DIR *d = NULL;
	int fd, pass, left, mode;

	if (fstatat(at, name, &st, AT_SYMLINK_NOFOLLOW) < 0) {
		nfail++;
		return;
	}
	if (S_ISDIR(st.st_mode) && inside) {
		fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (fd < 0 && errno == EACCES && c->mode >= 0 &&
		    fchmodat(at, name, c->mode | 0500, 0) == 0)	/* it was shut */
			fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (fd >= 0 && !(d = fdopendir(fd)))
			close(fd);
		if (!d)
			nfail++;
		/* deleting may make readdir() miss some: look again */
		for (pass = 0; d && pass < (c->del ? 10 : 1); pass++) {
			rewinddir(d);
			for (left = 0; (e = readdir(d)) != NULL; )
				if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
					left++;
					tree(dirfd(d), e->d_name, c, 0, 1);
				}
			if (!left || nfail)
				break;
		}
		if (d)
			closedir(d);
	}
	if (c->del) {
		if (unlinkat(at, name, S_ISDIR(st.st_mode) ? AT_REMOVEDIR : 0) < 0)
			nfail++;
		return;
	}
#ifndef HOSTTEST
	if ((c->uid >= 0 || c->gid >= 0) &&
	    fchownat(at, name, c->uid, c->gid, AT_SYMLINK_NOFOLLOW) < 0) {
		nfail++;
		return;
	}
#endif
	if (S_ISLNK(st.st_mode) || c->mode < 0)
		return;
	mode = c->mode;
	if (!first && !S_ISDIR(st.st_mode))
		mode &= st.st_mode & 0111 ? 0777 : 0666;
	/* the set-user-ID and other extra bits stay, unless it is given away */
	if (c->uid < 0 || c->uid == (int)st.st_uid || S_ISDIR(st.st_mode))
		mode |= st.st_mode & 07000;
	if (fchmodat(at, name, mode, 0) < 0)
		nfail++;
}

/* ---------- what the buttons do to the accounts ---------- */

/* leaving the chosen one, perhaps with changes not saved */
enum { GO_NONE, GO_ROW, GO_PAGE, GO_CLOSE };
static int go_kind, go_to;

static void go(void)
{
	int k = go_kind;

	go_kind = GO_NONE;
	if (k == GO_CLOSE) {
		GrClose();
		exit(0);
	}
	if (k == GO_ROW)
		sel[page] = go_to;
	else if (k == GO_PAGE)
		page = go_to;
	else
		return;
	foc = 0;
	status[0] = '\0';
	load_page();
	if (k == GO_PAGE)
		draw_all();
	else {
		redraw();
		draw_status();
	}
}

static void leave(int kind, int to)
{
	char buf[100];

	go_kind = kind;
	go_to = to;
	if (!dirty()) {
		go();
		return;
	}
	d_new(D_UNSAVED, "Save Changes");
	snprintf(buf, sizeof(buf), "Save the changes to %s first?",
		 page == P_USERS ? us[cur()].name : gs[cur()].name);
	d_line(buf);
	d_open("Save", "Don't Save", "Cancel");
}

/* the files again, with NAME (or whoever was chosen) chosen */
static void reload(const char *name)
{
	char keep[40];
	int i;

	snprintf(keep, sizeof(keep), "%s", name ? name : cur() < 0 ? "" :
		 page == P_USERS ? us[cur()].name : gs[cur()].name);
	find_me();
	load_files();
	load_page();
	for (i = 0; i < nrows; i++)
		if (!strcmp(page == P_USERS ? us[rows[i]].name : gs[rows[i]].name, keep)) {
			sel[page] = i;
			load_page();
			break;
		}
}

static void why(const char *what)
{
	char buf[120];

	snprintf(buf, sizeof(buf), "%s: %s.", what, strerror(errno));
	say(buf, 1);
}

/* let an account sign in, or not: its password and its shell */
static int set_on(const char *name, int on)
{
	char hash[160], neu[170];

	if (!get_field(SHADOW, name, 1, hash, sizeof(hash)))
		return -1;
	if (on)
		snprintf(neu, sizeof(neu), "%s", hash + strspn(hash, "!"));
	else
		snprintf(neu, sizeof(neu), "!%s", hash + strspn(hash, "!"));
	/* the shell stops ssh with a key and telnet too */
	return set_field(SHADOW, 0600, name, 1, neu) < 0 ||
	       set_field(PASSWD, 0644, name, 6, on ? "/bin/sh" : NOLOGIN) < 0 ? -1 : 0;
}

static void save(void)
{
	int c = cur(), i, err = 0, groups = 0;
	char path[100], *p;

	if (!is_admin || c < 0)
		return;
	say("Saving...", 0);
	errno = 0;
	as_root(1);
	if (page == P_USERS) {
		const char *name = us[c].name;

		if (strcmp(ed_full, us[c].full)) {
			for (p = ed_full; *p; p++)
				if (*p == ':' || *p == ',')
					*p = ' ';
			err |= set_field(PASSWD, 0644, name, 4, ed_full);
		}
		if (ed.admin != was.admin && ++groups)
			err |= need_group("wheel", WHEEL_GID) |
			       set_member("wheel", name, ed.admin);
		if (ed.on != was.on)
			err |= set_on(name, ed.on);
		if (ed.open != was.open) {
			struct stat st;

			snprintf(path, sizeof(path), SYSROOT "/home/%s", name);
			if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode))
				err |= chmod(path, ed.open ? 0755 : 0700);
		}
		for (i = 0; i < nmarks; i++)
			if (ed.mark[i] != was.mark[i] && ++groups)
				err |= set_member(gs[marks[i]].name, name, ed.mark[i]);
		syslog(LOG_NOTICE, "%s changed the account %s", my_name, name);
	} else {
		for (i = 0; i < nmarks; i++)
			if (ed.mark[i] != was.mark[i] && ++groups)
				err |= set_member(gs[c].name, us[marks[i]].name, ed.mark[i]);
		syslog(LOG_NOTICE, "%s changed the group %s", my_name, gs[c].name);
	}
	as_root(0);
	sync();
	if (err)
		why("Not everything could be saved");
	else
		say(groups ? "Saved. New groups count from the next sign-in." : "Saved.", 0);
	reload(NULL);
	redraw();
	if (!err)
		go();			/* where the user was going, if anywhere */
	else
		go_kind = GO_NONE;
}

static void ask_new(void)
{
	if (page == P_USERS) {
		d_new(D_NEWUSER, "New User");
		d_add("Full name:", 0);
		d_add("User name:", 0);
		d_add("Password:", 1);
		d_add("Again:", 1);
		d_clabel = "Administrator (settings, programs, sudo)";
	} else {
		d_new(D_NEWGROUP, "New Group");
		d_add("Group name:", 0);
	}
	d_open("Create", "Cancel", NULL);
}

static int d_wrong(int field, const char *s)
{
	int old = d_foc;

	d_foc = field;
	d_field(old);
	d_field(field);
	d_tell(s, 1);
	return 0;
}

/* a new name: right letters, and not taken by a user or a group */
static int name_ok(int i)
{
	char s[8];

	if (!valid_name(df[i].s))
		return d_wrong(i, "Small letters, digits, - and _, a letter first.");
	if (get_field(PASSWD, df[i].s, 0, s, sizeof(s)) ||
	    get_field(GROUP, df[i].s, 0, s, sizeof(s)))
		return d_wrong(i, "That name is taken. Choose another.");
	return 1;
}

static int passwords_ok(int i)
{
	if (!df[i].s[0])
		return d_wrong(i, "Choose a password.");
	if (strcmp(df[i].s, df[i + 1].s))
		return d_wrong(i + 1, "The two passwords are not the same.");
	return 1;
}

static void new_user(void)
{
	char name[LINE + 1], buf[120], path[100];
	int r, uid = 0;

	if (!is_admin || !name_ok(1) || !passwords_ok(2))
		return;
	if (nu >= MAXU) {
		d_tell("There are too many accounts.", 1);
		return;
	}
	d_tell("Making the account. This takes a few seconds...", 0);
	strcpy(name, df[1].s);
	as_root(1);
	r = make_account(name, df[0].s, df[2].s, d_check, &uid);
	if (r == 1) {			/* the files of an earlier one of that name */
		struct change c = { 0, uid, USERS_GID, -1 };

		nfail = 0;
		snprintf(path, sizeof(path), SYSROOT "/home/%s", name);
		tree(AT_FDCWD, path, &c, 1, 1);
	}
	as_root(0);
	sync();
	if (r < 0) {
		snprintf(buf, sizeof(buf), "It could not be made: %s.", strerror(errno));
		d_tell(buf, 1);
		return;
	}
	syslog(LOG_NOTICE, "%s made the account %s (uid %d)", my_name, name, uid);
	d_close();
	reload(name);
	redraw();
	snprintf(buf, sizeof(buf), r == 1 ? "%s can sign in now, with the files that were in /home/%s." :
		 "%s can sign in now.", name, name);
	say(buf, 0);
}

static void new_group(void)
{
	char name[LINE + 1], buf[120];
	int r;

	if (!is_admin || !name_ok(0))
		return;
	if (ng >= MAXG) {
		d_tell("There are too many groups.", 1);
		return;
	}
	strcpy(name, df[0].s);
	snprintf(buf, sizeof(buf), "%s:x:%d:", name, free_id(GROUP));
	as_root(1);
	r = rewrite(GROUP, 0644, NULL, NULL, buf);
	as_root(0);
	if (r < 0) {
		snprintf(buf, sizeof(buf), "It could not be made: %s.", strerror(errno));
		d_tell(buf, 1);
		return;
	}
	syslog(LOG_NOTICE, "%s made the group %s", my_name, name);
	d_close();
	reload(name);
	redraw();
	say("Tick the group's members, then Save.", 0);
}

static void ask_pass(void)
{
	char buf[100];

	d_new(D_PASS, "Change Password");
	snprintf(buf, sizeof(buf), "A new password for %s.", us[cur()].name);
	d_line(buf);
	d_add("Password:", 1);
	d_add("Again:", 1);
	d_open("OK", "Cancel", NULL);
}

static void new_pass(void)
{
	char hash[160], neu[170], buf[120], name[40];
	const char *h;
	int r = -1;

	if (!can_password() || !passwords_ok(0))
		return;
	d_tell("This takes a few seconds...", 0);
	h = hash_pw(df[0].s);
	strcpy(name, us[cur()].name);
	errno = EINVAL;
	as_root(1);
	if (h && get_field(SHADOW, name, 1, hash, sizeof(hash))) {
		/* an account that may not sign in stays so */
		snprintf(neu, sizeof(neu), "%s%s", us[cur()].on ? "" : "!", h);
		r = set_field(SHADOW, 0600, name, 1, neu);
		snprintf(buf, sizeof(buf), "%ld", (long)(time(NULL) / 86400));
		if (r == 0)
			set_field(SHADOW, 0600, name, 2, buf);
	}
	as_root(0);
	if (r < 0) {
		snprintf(buf, sizeof(buf), "It could not be changed: %s.", strerror(errno));
		d_tell(buf, 1);
		return;
	}
	syslog(LOG_NOTICE, "%s changed the password of %s", my_name, name);
	d_close();
	snprintf(buf, sizeof(buf), "%s has a new password.", name);
	say(buf, 0);
}

/* is a program of this user running (signed in here, or over the network) */
static int is_running(int uid)
{
	char path[40];
	struct dirent *e;
	struct stat st;
	DIR *d = opendir("/proc");
	int found = 0;

	while (d && !found && (e = readdir(d)) != NULL) {
		if (!isdigit((unsigned char)e->d_name[0]))
			continue;
		snprintf(path, sizeof(path), "/proc/%.20s", e->d_name);
		found = stat(path, &st) == 0 && st.st_uid == (uid_t)uid;
	}
	if (d)
		closedir(d);
	return found;
}

static void ask_del(void)
{
	char buf[100];

	if (page == P_USERS) {
		if (is_running(us[cur()].uid)) {
			snprintf(buf, sizeof(buf), "%s is signed in now, or has a program running.",
				 us[cur()].name);
			say(buf, 1);
			return;
		}
		d_new(D_DELUSER, "Delete User");
		snprintf(buf, sizeof(buf), "Delete the account %s?", us[cur()].name);
		d_line(buf);
		d_clabel = "Delete the home folder and its files too";
	} else {
		d_new(D_DELGROUP, "Delete Group");
		snprintf(buf, sizeof(buf), "Delete the group %s?", gs[cur()].name);
		d_line(buf);
		d_line("Its members and their files stay.");
	}
	d_open("Delete", "Cancel", NULL);
}

/* the home of a user who is gone: a folder in /home, or a link to /data */
static void delete_home(const char *name)
{
	char home[100], to[100], want[100];
	struct change c = { 1, -1, -1, -1 };
	int n;

	snprintf(home, sizeof(home), SYSROOT "/home/%s", name);
	n = readlink(home, to, sizeof(to) - 1);
	if (n > 0) {
		to[n] = '\0';
		snprintf(want, sizeof(want), "/data/home/%s", name);
		if (!strcmp(to, want)) {	/* only where make_home() puts it */
			snprintf(want, sizeof(want), SYSROOT "%s", to);
			tree(AT_FDCWD, want, &c, 1, 1);
		}
	}
	tree(AT_FDCWD, home, &c, 1, 1);
}

static void delete_user(void)
{
	char name[40], buf[120];
	int r, homes = d_check;

	if (!can_delete())
		return;
	strcpy(name, us[cur()].name);
	d_tell(homes ? "Deleting the account and its files..." : "Deleting the account...", 0);
	nfail = 0;
	as_root(1);
	r = del_line(PASSWD, 0644, name) | del_line(SHADOW, 0600, name) |
	    set_member(NULL, name, 0);
	if (!r && homes && valid_name(name))
		delete_home(name);
	as_root(0);
	sync();
	syslog(LOG_NOTICE, "%s deleted the account %s%s", my_name, name,
	       homes ? " and its files" : "");
	d_close();
	if (r)
		why("The account could not be deleted");
	reload(NULL);
	redraw();
	if (r)
		return;
	if (nfail)
		snprintf(buf, sizeof(buf), "%s is gone, but %d files could not be deleted.",
			 name, nfail);
	else if (homes)
		snprintf(buf, sizeof(buf), "%s and the home folder are gone.", name);
	else
		snprintf(buf, sizeof(buf), "%s is gone. The files are still in /home/%s.", name,
			 name);
	say(buf, nfail);
}

static void delete_group(void)
{
	char name[40], buf[120];
	int r;

	if (!can_delete())
		return;
	strcpy(name, gs[cur()].name);
	as_root(1);
	r = del_line(GROUP, 0644, name);
	as_root(0);
	d_close();
	if (r < 0) {
		why("The group could not be deleted");
		return;
	}
	syslog(LOG_NOTICE, "%s deleted the group %s", my_name, name);
	reload(NULL);
	redraw();
	snprintf(buf, sizeof(buf), "The group %s is gone.", name);
	say(buf, 0);
}

/* ---------- the permissions of a file ---------- */

static char path[PATH_MAX];
static struct stat fst;
static int fmode, inside;		/* the bits shown; everything inside too */
static int fat;				/* the file system keeps no permissions */

static int file_mine(void)
{
	return !fat && (is_admin || fst.st_uid == me);
}

static void draw_grid(void)
{
	static const char *const who[3] = { "Owner", "Group", "Everyone else" };
	const char *what[3] = { "Read", "Write", S_ISDIR(fst.st_mode) ? "Open" : "Run" };
	char buf[60], bits[10];
	int i, k, y;

	for (k = 0; k < 3; k++)
		text(win, C_BLACK, GRID_X + k * GRID_W - text_w(what[k]) / 2, GRID_Y, what[k]);
	for (i = 0; i < 3; i++) {
		y = GRID_Y + 19 + i * 19;
		text(win, C_BLACK, 14, y, who[i]);
		for (k = 0; k < 3; k++)
			check(win, GRID_X + k * GRID_W - 6, y, fmode >> (8 - i * 3 - k) & 1,
			      file_mine());
	}
	for (i = 0; i < 9; i++)
		bits[i] = fmode >> (8 - i) & 1 ? "rwx"[i % 3] : '-';
	bits[9] = '\0';
	fill(win, C_FACE, 14, MODE_Y, win_w - 28, 15);
	snprintf(buf, sizeof(buf), "The same as: chmod %o   (%s)",
		 fmode | (fst.st_mode & 07000), bits);
	text(win, C_DKGRAY, 14, MODE_Y, buf);
}

static void draw_file(void)
{
	char buf[60];

	fill(win, C_FACE, 0, 0, win_w, win_h);
	text_fit(win, C_NAVY, 14, 10, path + strlen(SYSROOT), win_w - 28, 1);
	if (S_ISDIR(fst.st_mode))
		strcpy(buf, "Folder");
	else
		snprintf(buf, sizeof(buf), "%s, %ld bytes", fst.st_mode & 0111 ? "Program" : "File",
			 (long)fst.st_size);
	text(win, C_BLACK, 14, 26, buf);
	text(win, C_BLACK, 14, OWNER_Y + 4, "Owner:");
	text(win, C_BLACK, 14, GROUP_Y + 4, "Group:");
	choice_draw(win, 0, BOX_X, OWNER_Y, BOX_W, BOX_H);
	choice_draw(win, 1, BOX_X, GROUP_Y, BOX_W, BOX_H);
	draw_grid();
	if (S_ISDIR(fst.st_mode)) {
		check(win, 14, INSIDE_Y, inside, file_mine());
		label(win, 34, INSIDE_Y, "Everything inside the folder too", file_mine());
	}
	draw_status();
	draw_buttons();
}

/* what the window shows, given to the file; root is taken by the caller */
static void change_file(void)
{
	struct change c = { 0, -1, -1, fmode };
	int uid = atoi(ch[0].val[ch[0].cur]), gid = atoi(ch[1].val[ch[1].cur]);
	char buf[120];

	if (uid != (int)fst.st_uid || inside)
		c.uid = uid;
	if (gid != (int)fst.st_gid || inside)
		c.gid = gid;
	if (me != 0 && !is_admin)	/* can't be given away, so don't try */
		c.uid = -1;
	nfail = 0;
	errno = 0;
	tree(AT_FDCWD, path, &c, 1, inside);
	if (!nfail) {
		GrClose();
		exit(0);
	}
	if (nfail == 1 && !inside)
		snprintf(buf, sizeof(buf), "It could not be changed: %s.", strerror(errno));
	else
		snprintf(buf, sizeof(buf), "%d of them could not be changed.", nfail);
	say(buf, 1);
}

static void change_as_root(void)
{
	if (!is_admin)
		return;
	syslog(LOG_NOTICE, "%s changed the permissions of %s", my_name, path);
	/* change_file() exits when it worked, else it only draws: both are
	 * safe, but give root up again before the next event */
	as_root(1);
	change_file();
	as_root(0);
}

/* a part of the system, where a wrong bit can stop it from starting */
static int is_system(void)
{
	static const char *const safe[] = { "/home/", "/data/", "/usb/", "/root/", "/tmp/",
					    "/trash/", "/mnt/" };
	const char *p = path + strlen(SYSROOT);
	unsigned i;

	for (i = 0; i < sizeof(safe) / sizeof(safe[0]); i++)
		if (!strncmp(p, safe[i], strlen(safe[i])))
			return 0;
	return 1;
}

static void ok_file(void)
{
	int uid = atoi(ch[0].val[ch[0].cur]), gid = atoi(ch[1].val[ch[1].cur]);

	/* their own file needs no root, unless something else is asked */
	if (me != 0 && fst.st_uid == me && uid == (int)fst.st_uid &&
	    gid == (int)fst.st_gid && !(inside && is_admin))
		change_file();
	else if (is_admin)
		with_password(change_as_root);
	else
		change_file();		/* a group of their own: Linux decides */
}

/* the OK button */
static void press_ok(void)
{
	if (!file_mine() || (!inside && atoi(ch[0].val[ch[0].cur]) == (int)fst.st_uid &&
			     atoi(ch[1].val[ch[1].cur]) == (int)fst.st_gid &&
			     fmode == (int)(fst.st_mode & 0777))) {	/* nothing to do */
		GrClose();
		exit(0);
	}
	if (is_system()) {
		d_new(D_SYSTEM, "Part of the System");
		d_line("This is a part of the system. A wrong setting");
		d_line("can stop it from working. Change it anyway?");
		d_open("Change", "Cancel", NULL);
		return;
	}
	ok_file();
}

/* the owners and groups to choose from: only the own groups for a user */
static void file_choices(void)
{
	struct choice *c;
	char num[16], name[40];
	int i, k, found, id;

	for (k = 0; k < 2; k++) {
		c = choice_add(k ? "group" : "owner", k ? "Group" : "Owner");
		id = k ? fst.st_gid : fst.st_uid;
		found = 0;
		for (i = 0; i < (k ? ng : nu); i++) {
			int v = k ? gs[i].gid : us[i].uid;

			if (v != id && !(k ? is_admin || (my_name[0] && (v == USERS_GID ||
					 in_list(gs[i].mem, my_name))) : is_admin))
				continue;
			if (v == id) {
				found = 1;
				c->cur = c->n;
			}
			snprintf(num, sizeof(num), "%d", v);
			choice_value(c, num, k ? gs[i].name : us[i].name);
		}
		if (!found) {			/* a number without a name */
			snprintf(num, sizeof(num), "%d", id);
			snprintf(name, sizeof(name), "number %d", id);
			if (c->n == CHOICE_VALS)
				c->n--;
			c->cur = c->n;
			choice_value(c, num, name);
		}
	}
}

static int open_file(const char *arg)
{
	struct statfs fs;

	if (!realpath(arg, path) || stat(path, &fst) < 0) {
		fprintf(stderr, "sxusers: %s: %s\n", arg, strerror(errno));
		return -1;
	}
	fmode = fst.st_mode & 0777;
	fat = statfs(path, &fs) == 0 && fs.f_type == FAT_MAGIC;
	if (fat)
		strcpy(status, "It is on a FAT disk, which keeps no permissions.");
	else if (!file_mine())
		strcpy(status, "Only its owner or an administrator can change this.");
	file_choices();
	return 0;
}

/* ---------- events ---------- */

static void d_press(int id)
{
	int k = d_kind;

	if (id == B_D2 || (id == B_D1 && k != D_UNSAVED)) {	/* Cancel */
		after = NULL;
		go_kind = GO_NONE;
		d_close();
		return;
	}
	if (id == B_D1) {			/* Don't Save */
		d_close();
		go();
		return;
	}
	switch (k) {
	case D_AUTH:	check_password(); break;
	case D_NEWUSER:	new_user(); break;
	case D_NEWGROUP: new_group(); break;
	case D_PASS:	new_pass(); break;
	case D_DELUSER:	delete_user(); break;
	case D_DELGROUP: delete_group(); break;
	case D_UNSAVED:	d_close(); with_password(save); break;
	case D_SYSTEM:	d_close(); ok_file(); break;
	}
}

static void press(int id)
{
	switch (id) {
	case B_NEW:	with_password(ask_new); break;
	case B_DEL:	with_password(ask_del); break;
	case B_PW:	with_password(ask_pass); break;
	case B_SAVE:
		if (page == P_FILE)
			press_ok();
		else
			with_password(save);
		break;
	case B_CLOSE:
		if (page == P_FILE) {
			GrClose();
			exit(0);
		}
		leave(GO_CLOSE, 0);
		break;
	}
}

static void draw_pressed(int id)
{
	int i;

	for (i = 0; i < ndbtns && dlg; i++)
		if (dbtns[i].id == id)
			draw_button(dlg, &dbtns[i], i == 0);
	for (i = 0; i < nbtns; i++)
		if (btns[i].id == id)
			draw_button(win, &btns[i], id == B_SAVE && btns[i].on);
}

static void d_down(int x, int y)
{
	int i, old = d_foc;

	if ((i = find_button(dbtns, ndbtns, x, y)) != B_NONE) {
		pressed = i;
		draw_pressed(i);
		return;
	}
	if (d_clabel && in_rect(x, y, 8, d_check_y() - 3, d_w - 16, 19)) {
		d_check = !d_check;
		check(dlg, 12, d_check_y(), d_check, 1);
		return;
	}
	for (i = 0; i < d_nf; i++)
		if (in_rect(x, y, DF_X, DF_Y(i), d_w - DF_X - 12, FIELD_H)) {
			d_foc = i;
			field_click(&df[i].f, x - DF_X - 2);
			d_field(old);
			d_field(i);
			return;
		}
}

static void d_key(GR_EVENT_KEYSTROKE *k)
{
	int ch = k->ch, old = d_foc;

	if (ch == MWKEY_ESCAPE) {
		d_press(ndbtns == 3 ? B_D2 : B_D1);
	} else if (ch == '\r' || ch == '\n') {
		if (d_foc < d_nf - 1) {
			d_foc++;
			d_field(old);
			d_field(d_foc);
		} else
			d_press(B_D0);
	} else if (d_nf && (ch == MWKEY_TAB || ch == MWKEY_DOWN || ch == MWKEY_UP)) {
		int up = ch == MWKEY_UP || (k->modifiers & MWKMOD_SHIFT);

		d_foc = (d_foc + (up ? d_nf - 1 : 1)) % d_nf;
		d_field(old);
		d_field(d_foc);
	} else if (d_nf && field_key(&df[d_foc].f, ch, NULL))
		d_field(d_foc);
}

static void set_top(int which, int t)
{
	int n = which == 1 ? nrows - LIST_ROWS : nmarks - mark_rows();

	if (t > n)
		t = n;
	if (t < 0)
		t = 0;
	if (which == 1 && t != top[page]) {
		top[page] = t;
		draw_list();
	} else if (which == 2 && t != mtop) {
		mtop = t;
		draw_marks();
	}
}

/* something in ed changed */
static void changed(void)
{
	if (status[0]) {
		status[0] = '\0';
		draw_status();
	}
	draw_buttons();
}

static void down_file(int x, int y)
{
	int i, k;

	if (!file_mine())
		return;
	for (i = 0; i < 2; i++)
		if (in_rect(x, y, BOX_X, i ? GROUP_Y : OWNER_Y, BOX_W, BOX_H)) {
			choice_popup(win, i, BOX_X, i ? GROUP_Y : OWNER_Y, BOX_W, BOX_H, win_w, win_h);
			return;
		}
	for (i = 0; i < 3; i++)
		for (k = 0; k < 3; k++)
			if (in_rect(x, y, GRID_X + k * GRID_W - 20, GRID_Y + 16 + i * 19, 40, 19)) {
				fmode ^= 1 << (8 - i * 3 - k);
				draw_grid();
				return;
			}
	if (S_ISDIR(fst.st_mode) && in_rect(x, y, 12, INSIDE_Y - 3, win_w - 24, 19)) {
		inside = !inside;
		check(win, 14, INSIDE_Y, inside, 1);
	}
}

static void down_lists(int x, int y, int wheel)
{
	struct sbar lb = list_bar(), mb = mark_bar();
	int i, on_marks = in_rect(x, y, SIDE_X, mark_y(), SIDE_W, mark_rows() * ROW_H + 4);

	if (wheel) {
		if (on_marks)
			set_top(2, mtop + wheel);
		else
			set_top(1, top[page] + 3 * wheel);
		return;
	}
	for (i = 0; i < 2; i++)
		if (in_rect(x, y, TAB_X(i), 6, TAB_W - 2, PANEL_Y - 6) && i != page) {
			leave(GO_PAGE, i);
			return;
		}
	if (nrows > LIST_ROWS && sb_hit(&lb, x, y)) {
		row_busy = 1;
		set_top(1, top[page] + sb_press(&lb, x, y));
		return;
	}
	if (nmarks > mark_rows() && sb_hit(&mb, x, y)) {
		row_busy = 2;
		set_top(2, mtop + sb_press(&mb, x, y));
		return;
	}
	if (in_rect(x, y, LIST_X, LIST_Y + 2, LIST_W, LIST_H - 4)) {
		i = top[page] + (y - LIST_Y - 2) / ROW_H;
		if (i < nrows && i != sel[page])
			leave(GO_ROW, i);
		return;
	}
	if (on_marks) {
		i = mtop + (y - mark_y() - 2) / ROW_H;
		if (i >= 0 && i < nmarks && i < mtop + mark_rows() && can_mark(i)) {
			ed.mark[i] = !ed.mark[i];
			draw_mark(i);
			changed();
		}
		return;
	}
	if (page != P_USERS)
		return;
	i = foc;
	foc = can_full() && in_rect(x, y, FULL_X, FULL_Y, SIDE_X + SIDE_W - FULL_X, FIELD_H);
	if (foc)
		field_click(&full_f, x - FULL_X - 2);
	if (foc || i)
		draw_full();
	if (can_type() && in_rect(x, y, SIDE_X, ADMIN_Y - 3, SIDE_W, 38)) {
		ed.admin = y < ADMIN_Y + 16;
		draw_types();
		changed();
	} else if (can_type() && in_rect(x, y, SIDE_X, ON_Y - 2, SIDE_W, 17)) {
		ed.on = !ed.on;
		draw_types();
		changed();
	} else if (can_open() && in_rect(x, y, SIDE_X, OPEN_Y - 2, SIDE_W, 17)) {
		ed.open = !ed.open;
		draw_types();
		changed();
	}
}

static void down(int x, int y, int wheel)
{
	int b = wheel ? B_NONE : find_button(btns, nbtns, x, y);

	if (b != B_NONE) {
		pressed = b;
		draw_pressed(b);
	} else if (page != P_FILE)
		down_lists(x, y, wheel);
	else if (!wheel)
		down_file(x, y);
}

static void key(GR_EVENT_KEYSTROKE *k)
{
	int ch = k->ch, i;

	if (ch == MWKEY_ESCAPE) {
		press(B_CLOSE);
	} else if (ch == '\r' || ch == '\n') {
		if (page == P_FILE || dirty())
			press(B_SAVE);
	} else if (page == P_FILE) {
		return;
	} else if (ch == MWKEY_UP || ch == MWKEY_DOWN) {
		i = sel[page] + (ch == MWKEY_UP ? -1 : 1);
		if (i >= 0 && i < nrows)
			leave(GO_ROW, i);
	} else if (ch == MWKEY_TAB && can_full()) {
		foc = !foc;
		draw_full();
	} else if (foc && can_full() && field_key(&full_f, ch, ":,")) {
		draw_full();
		changed();
	}
}

static void button_up(int x, int y)
{
	int id = pressed, over;

	sb_rep = 0;
	sb_drag = -1;
	row_busy = 0;
	if (id == B_NONE)
		return;
	pressed = B_NONE;
	draw_pressed(id);
	over = id >= B_D0 ? find_button(dbtns, ndbtns, x, y) : find_button(btns, nbtns, x, y);
	if (over != id)
		return;
	if (id >= B_D0)
		d_press(id);
	else
		press(id);
}

static void event(GR_EVENT *ev)
{
	int r;

	if (dlg && ev->type == GR_EVENT_TYPE_EXPOSURE && ev->exposure.wid == dlg) {
		d_draw();
		return;
	}
	r = choice_event(ev);
	if (r != -1) {
		if (r >= 0)
			choice_draw(win, r, BOX_X, r ? GROUP_Y : OWNER_Y, BOX_W, BOX_H);
		return;
	}
	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (ev->exposure.wid == win)
			expose_add(&ev->exposure);
		break;
	case GR_EVENT_TYPE_BUTTON_DOWN:
		r = ev->button.changebuttons & GR_BUTTON_SCROLLUP ? -1 :
		    ev->button.changebuttons & GR_BUTTON_SCROLLDN ? 1 : 0;
		if (dlg) {			/* the window waits for its dialog */
			GrSetFocus(dlg);
			if (ev->button.wid == dlg && !r)
				d_down(ev->button.x, ev->button.y);
		} else {
			GrSetFocus(win);
			down(ev->button.x, ev->button.y, r);
		}
		break;
	case GR_EVENT_TYPE_BUTTON_UP:
		button_up(ev->button.x, ev->button.y);
		break;
	case GR_EVENT_TYPE_MOUSE_MOTION:
		if (sb_drag >= 0 && row_busy) {
			struct sbar b = row_busy == 1 ? list_bar() : mark_bar();

			set_top(row_busy, sb_drag_top(&b, ev->mouse.y));
		}
		break;
	case GR_EVENT_TYPE_KEY_DOWN:
		if (dlg)
			d_key(&ev->keystroke);
		else
			key(&ev->keystroke);
		break;
	case GR_EVENT_TYPE_CLOSE_REQ:
		if (page == P_FILE || dlg) {
			GrClose();
			exit(0);
		}
		leave(GO_CLOSE, 0);
		break;
	case GR_EVENT_TYPE_ERROR:
		exit(1);
	}
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	int i, rep_n = 0;

	me = getuid();
#ifdef HOSTTEST
	if (getenv("SXUSERS_UID"))
		me = atoi(getenv("SXUSERS_UID"));
#endif
	as_root(0);			/* from here on the user's own rights */
	umask(022);
	openlog("sxusers", 0, LOG_AUTH);
	srand(time(NULL) ^ getpid());
	if (argc == 2 && argv[1][0] != '-')
		page = P_FILE;
	else if (argc != 1) {
		fprintf(stderr, "usage: sxusers [FILE]\n");
		return 2;
	}
	find_me();
	load_files();
	if (page == P_FILE) {
		win_w = FILE_W;
		win_h = FILE_H;
		if (open_file(argv[1]) < 0)
			return 1;
	} else {
		load_page();
		for (i = 0; i < nrows; i++)	/* start at the user's own account */
			if ((uid_t)us[rows[i]].uid == me)
				sel[P_USERS] = i;
		load_page();
		if (!is_admin)
			strcpy(status, "Only an administrator can change the accounts. "
			       "You can change your password.");
	}

	if (GrOpen() < 0) {
		fprintf(stderr, "sxusers: no display server\n");
		return 1;
	}
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	theme_load();
	text_w("A");
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE,
			    page == P_FILE ? "Permissions" : "User Accounts", GR_ROOT_WINDOW_ID,
			    page == P_FILE ? 150 : 84, page == P_FILE ? 80 : 50, win_w, win_h, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_MOTION |
		       GR_EVENT_MASK_WHEEL | GR_EVENT_MASK_KEY_DOWN | GR_EVENT_MASK_CLOSE_REQ);
	set_buttons();
	GrMapWindow(win);
	GrSetFocus(win);

	for (;;) {
		if (sb_rep)		/* a scroll arrow held: wait, then repeat */
			GrGetNextEventTimeout(&ev, rep_n ? 50L : 350L);
		else if (ex_on)
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else
			GrGetNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_TIMEOUT) {
			if (sb_rep && row_busy) {
				rep_n++;
				set_top(row_busy, (row_busy == 1 ? top[page] : mtop) + sb_rep);
			}
			expose_paint(draw_all);
			continue;
		}
		if (!sb_rep)
			rep_n = 0;
		event(&ev);
	}
}
