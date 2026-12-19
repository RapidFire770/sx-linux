/*
 * sxlogin - the sign-in window, and the setup of the accounts on the
 * first start of a new card.
 *
 * The console runs it as root under the display server (sxstart: sxwin
 * -p sxlogin). On a card whose root has no password yet, or that has no
 * user account, it first asks for root's password and for the user's
 * name and password, and makes the account: uid 1000 and up, group
 * users, in the group wheel (which may use sudo), home /home/NAME. When
 * /data is there the home is /data/home/NAME, with /home/NAME a link to
 * it, so the user's files don't fill the small root part.
 *
 * Then it asks for a user name and password, and starts the desktop
 * (sxdesk) as that user, with the FM chip's ports already open (ioperm
 * is kept across fork and exec, and only root may ask for it), so the
 * desktop's sounds and the Music Player work without root. When the
 * desktop ends, the sign-in window comes back. The desktop can't turn the
 * computer off as a user: it ends with SXDESK_POWEROFF or SXDESK_REBOOT
 * and this program, still root, does it.
 *
 * Passwords are SHA-256 crypt with 1,000 rounds: the default 5,000 take
 * about 9 s on a 386SX/40, 1,000 about 3 s.
 *
 * On a PC (make CC=gcc CFLAGS='-O2 -DHOSTTEST -DSYSROOT=\"/tmp/sxl\"'),
 * the account files are SYSROOT/etc/..., nothing is chowned and the
 * "desktop" is BINDIR's sxmsg.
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
#include <ctype.h>
#include <signal.h>
#include <grp.h>
#include <syslog.h>
#include <crypt.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/mount.h>
#ifndef HOSTTEST
#include <sys/io.h>
#endif
#include "nano-X.h"

static GR_GC_ID gc;
#include "sxfield.h"

#ifndef SYSROOT
#define SYSROOT		""
#endif
#ifndef BINDIR
#define BINDIR		"/usr/bin/"
#endif
#define PASSWD		SYSROOT "/etc/passwd"
#define SHADOW		SYSROOT "/etc/shadow"
#define GROUP		SYSROOT "/etc/group"
#define LAST_FILE	SYSROOT "/etc/sxlogin.last"	/* the last user name */

#define SXDESK_POWEROFF	10	/* sxdesk's exit codes (sxdesk.c) */
#define SXDESK_REBOOT	11

#define OPL_PORT	0x388	/* the FM chip (sxopl.h) */
#define FIRST_UID	1000
#define USERS_GID	100
#define WHEEL_GID	10

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define C_NAVY		GR_RGB(0, 0, 128)
#define C_RED		GR_RGB(128, 0, 0)

#define LINE		64	/* longest name or password */
#define FIELD_H		20
#define BTN_H		23

/* the window's modes */
enum { M_SIGNIN, M_SETUP, M_POWER };

/* the fields; which are shown depends on the mode */
enum { F_ROOT1, F_ROOT2, F_FULL, F_USER, F_PW1, F_PW2, F_NAME, F_PW, NF };

static struct {
	const char *label;
	int secret;		/* draw as stars */
	char s[LINE + 1];
	struct field f;
	int x, y, w, on;
} fld[NF] = {
	{ "Password:", 1 }, { "Again:", 1 },
	{ "Full name:", 0 }, { "User name:", 0 }, { "Password:", 1 }, { "Again:", 1 },
	{ "User name:", 0 }, { "Password:", 1 },
};

struct button {
	const char *label;
	int x, y, w;
};

static GR_WINDOW_ID win;
static int win_w, win_h, mode, focus, need_root, pressed = -1;
static char status[160];	/* a message under the fields */
static int status_err;
static struct button btn[3];
static int nbtn;
static int ports_ok;		/* ioperm for the FM chip worked */

/* ---------- drawing ---------- */

static void fill(int x, int y, int w, int h, GR_COLOR c)
{
	GrSetGCForeground(gc, c);
	GrFillRect(win, gc, x, y, w, h);
}

static void line(int x1, int y1, int x2, int y2, GR_COLOR c)
{
	GrSetGCForeground(gc, c);
	GrLine(win, gc, x1, y1, x2, y2);
}

static void text(int x, int y, const char *s, GR_COLOR c)
{
	GrSetGCForeground(gc, c);
	GrText(win, gc, x, y, (void *)s, strlen(s), GR_TFTOP);
}

static int text_w(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, strlen(s), GR_TFTOP, &w, &h, &b);
	return w;
}

/* a sunken box: the white inside of a text field */
static void sunken(int x, int y, int w, int h)
{
	line(x, y, x + w - 1, y, C_DKGRAY);
	line(x, y, x, y + h - 1, C_DKGRAY);
	line(x + 1, y + 1, x + w - 2, y + 1, C_BLACK);
	line(x + 1, y + 1, x + 1, y + h - 2, C_BLACK);
	line(x, y + h - 1, x + w - 1, y + h - 1, C_WHITE);
	line(x + w - 1, y, x + w - 1, y + h - 1, C_WHITE);
}

static void draw_field(int i)
{
	struct field f = fld[i].f;
	char stars[LINE + 1];
	int n;

	if (!fld[i].on)
		return;
	if (fld[i].secret) {
		n = strlen(fld[i].s);
		memset(stars, '*', n);
		stars[n] = '\0';
		f.s = stars;
	}
	sunken(fld[i].x, fld[i].y, fld[i].w, FIELD_H);
	field_draw(&f, win, fld[i].x + 2, fld[i].y + 2, fld[i].w - 4, FIELD_H - 4,
		   i == focus && mode != M_POWER);
	fld[i].f.off = f.off;
}

static void draw_button(int i)
{
	struct button *b = &btn[i];
	int x = b->x, y = b->y, w = b->w, d = (pressed == i);

	fill(x, y, w, BTN_H, C_FACE);
	if (i == 0) {		/* the default button: a black frame */
		GrSetGCForeground(gc, C_BLACK);
		GrRect(win, gc, x, y, w, BTN_H);
		x++, y++, w -= 2;
	}
	if (d) {
		GrSetGCForeground(gc, C_DKGRAY);
		GrRect(win, gc, x, y, w, BTN_H - (i == 0 ? 2 : 0));
	} else {
		int h = BTN_H - (i == 0 ? 2 : 0);
		line(x, y, x + w - 2, y, C_WHITE);
		line(x, y, x, y + h - 2, C_WHITE);
		line(x + 1, y + h - 2, x + w - 2, y + h - 2, C_DKGRAY);
		line(x + w - 2, y + 1, x + w - 2, y + h - 2, C_DKGRAY);
		line(x, y + h - 1, x + w - 1, y + h - 1, C_BLACK);
		line(x + w - 1, y, x + w - 1, y + h - 1, C_BLACK);
	}
	text(b->x + (b->w - text_w(b->label)) / 2 + d, b->y + 5 + d, b->label, C_BLACK);
}

/* a computer with a key: drawn, so no icon file is needed */
static void draw_icon(int x, int y)
{
	fill(x + 2, y, 28, 20, C_DKGRAY);
	fill(x + 4, y + 2, 24, 16, C_NAVY);
	fill(x + 12, y + 20, 8, 3, C_DKGRAY);
	fill(x + 6, y + 23, 20, 3, C_DKGRAY);
	GrSetGCForeground(gc, GR_RGB(255, 255, 0));
	GrFillEllipse(win, gc, x + 11, y + 9, 3, 3);
	fill(x + 14, y + 8, 9, 2, GR_RGB(255, 255, 0));
	fill(x + 20, y + 10, 2, 3, GR_RGB(255, 255, 0));
}

static void draw_status(void)
{
	int y = win_h - BTN_H - 12 - 22;

	fill(12, y, win_w - 24, 16, C_FACE);
	if (status[0])
		text(12, y, status, status_err ? C_RED : C_BLACK);
}

static void draw_all(void)
{
	int i;

	fill(0, 0, win_w, win_h, C_FACE);
	draw_icon(14, 14);
	if (mode == M_SETUP) {
		text(56, 12, "Welcome to SX-Linux. Set up the accounts", C_BLACK);
		text(56, 27, "for this computer.", C_BLACK);
		if (need_root)
			text(14, 54, "root, the administrator:", C_NAVY);
		text(14, need_root ? 120 : 54, "Your account (it may use sudo):", C_NAVY);
	} else if (mode == M_SIGNIN) {
		text(56, 12, "Type your user name and password", C_BLACK);
		text(56, 27, "to sign in to SX-Linux.", C_BLACK);
	} else {
		text(56, 12, "Shut down the computer, or restart it?", C_BLACK);
	}
	for (i = 0; i < NF; i++)
		if (fld[i].on) {
			text(fld[i].x - 8 - text_w(fld[i].label), fld[i].y + 3,
			     fld[i].label, C_BLACK);
			draw_field(i);
		}
	draw_status();
	for (i = 0; i < nbtn; i++)
		draw_button(i);
}

/* ---------- layout ---------- */

static void set_buttons(const char *a, const char *b, const char *c)
{
	const char *l[3] = { a, b, c };
	int i, x, w;

	nbtn = 0;
	for (i = 0; i < 3; i++)
		if (l[i]) {
			btn[nbtn].label = l[i];
			w = text_w(l[i]) + 24;
			btn[nbtn++].w = w < 75 ? 75 : w;
		}
	/* right-aligned, the default button first */
	x = win_w - 12;
	for (i = nbtn - 1; i >= 0; i--) {
		x -= btn[i].w;
		btn[i].x = x;
		btn[i].y = win_h - BTN_H - 12;
		x -= 6;
	}
}

static void place(int i, int y)
{
	fld[i].on = 1;
	fld[i].x = 110;
	fld[i].y = y;
	fld[i].w = win_w - 110 - 14;
}

static void set_mode(int m)
{
	int i, y, h;

	mode = m;
	for (i = 0; i < NF; i++)
		fld[i].on = 0;
	if (m == M_SETUP) {
		y = 74;
		if (need_root) {
			place(F_ROOT1, y);
			place(F_ROOT2, y + 24);
			y += 66;
		}
		place(F_FULL, y);
		place(F_USER, y + 24);
		place(F_PW1, y + 48);
		place(F_PW2, y + 72);
		h = y + 96 + 22 + BTN_H + 12;
		focus = need_root ? F_ROOT1 : F_FULL;
	} else if (m == M_SIGNIN) {
		place(F_NAME, 56);
		place(F_PW, 80);
		h = 104 + 22 + BTN_H + 12;
		focus = fld[F_NAME].s[0] ? F_PW : F_NAME;
	} else
		h = 56 + 22 + BTN_H + 12;
	if (h != win_h) {
		win_h = h;
		GrResizeWindow(win, win_w, win_h);
		GrMoveWindow(win, (640 - win_w) / 2, (480 - win_h) / 2 - 20);
	}
	GrSetWindowTitle(win, m == M_SETUP ? "Set Up SX-Linux" :
			 m == M_POWER ? "Shut Down" : "Sign In");
	if (m == M_SETUP)
		set_buttons("Create Accounts", NULL, NULL);
	else if (m == M_SIGNIN)
		set_buttons("Sign In", "Shut Down...", NULL);
	else
		set_buttons("Shut Down", "Restart", "Cancel");
	pressed = -1;
	draw_all();
}

static void say(const char *s, int err)
{
	snprintf(status, sizeof(status), "%s", s);
	status_err = err;
	draw_status();
	GrFlush();
}

/* ---------- the account files ---------- */

/*
 * Field n (from 0) of NAME's line in an account file, into out. Returns
 * 0 if there is no such line.
 */
static int get_field(const char *file, const char *name, int n, char *out, int max)
{
	char buf[512], *p, *q;
	FILE *f = fopen(file, "r");
	int len = strlen(name), i, found = 0;

	out[0] = '\0';
	if (!f)
		return 0;
	while (fgets(buf, sizeof(buf), f))
		if (!strncmp(buf, name, len) && buf[len] == ':') {
			p = buf;
			for (i = 0; i < n && p; i++)
				if ((p = strchr(p, ':')) != NULL)
					p++;
			if (p) {
				q = p + strcspn(p, ":\n");
				i = q - p < max - 1 ? q - p : max - 1;
				memcpy(out, p, i);
				out[i] = '\0';
			}
			found = 1;
			break;
		}
	fclose(f);
	return found;
}

/*
 * Rewrite an account file: 'edit' gets each line (without its newline)
 * and may change it in place; 'add' (if not NULL) is put at the end.
 * Written beside and renamed, so a power cut leaves the old or the new.
 */
static int rewrite(const char *file, int mode, void (*edit)(char *line, void *arg),
		   void *arg, const char *add)
{
	char tmp[256], buf[512];
	FILE *in, *out;
	int fd, err = 0;

	snprintf(tmp, sizeof(tmp), "%s+", file);
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
	if (fd < 0 || !(out = fdopen(fd, "w")))
		return -1;
	fchmod(fd, mode);
	if ((in = fopen(file, "r")) != NULL) {
		while (fgets(buf, sizeof(buf) - 1, in)) {
			buf[strcspn(buf, "\n")] = '\0';
			if (!buf[0])
				continue;
			if (edit)
				edit(buf, arg);
			fprintf(out, "%s\n", buf);
		}
		fclose(in);
	}
	if (add)
		fprintf(out, "%s\n", add);
	fflush(out);
	if (ferror(out) || fsync(fd) < 0)
		err = -1;
	if (fclose(out) < 0)
		err = -1;
	if (!err && rename(tmp, file) < 0)
		err = -1;
	if (err)
		unlink(tmp);
	return err;
}

/* root's shadow line gets a new password */
static void edit_root(char *l, void *hash)
{
	char rest[512], *p;

	if (strncmp(l, "root:", 5))
		return;
	p = strchr(l + 5, ':');
	snprintf(rest, sizeof(rest), "%s", p ? p : ":0:0:99999:7:::");
	snprintf(l, 500, "root:%s%s", (char *)hash, rest);
}

/* the group wheel gets a member */
static void edit_wheel(char *l, void *name)
{
	int n = strlen(l);

	if (strncmp(l, "wheel:", 6))
		return;
	snprintf(l + n, 500 - n, "%s%s", l[n - 1] == ':' ? "" : ",", (char *)name);
}

static void make_salt(char *out)
{
	static const char abc[] =
		"./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
	unsigned char r[16];
	int i, fd = open("/dev/urandom", O_RDONLY);

	if (fd < 0 || read(fd, r, sizeof(r)) != sizeof(r))
		for (i = 0; i < 16; i++)
			r[i] = (unsigned char)(rand() ^ (time(NULL) >> i));
	if (fd >= 0)
		close(fd);
	strcpy(out, "$5$rounds=1000$");
	for (i = 0; i < 16; i++)
		out[15 + i] = abc[r[i] & 63];
	strcpy(out + 31, "$");
}

static const char *hash_pw(const char *pw)
{
	char salt[40];

	make_salt(salt);
	return crypt(pw, salt);
}

/* is /data a part of its own (the FAT32 data part) */
static int data_mounted(void)
{
	struct stat a, b;

	return stat(SYSROOT "/data", &a) == 0 && stat(SYSROOT "/", &b) == 0 &&
	       a.st_dev != b.st_dev;
}

/* copy a desktop setting from /etc into the new home, as the user's own */
static void copy_conf(const char *from, const char *home, const char *name,
		      uid_t uid, gid_t gid)
{
	char path[200], buf[512];
	int in, out, n;

	if ((in = open(from, O_RDONLY)) < 0)
		return;
	snprintf(path, sizeof(path), "%s/.%s", home, name);
	out = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
	if (out >= 0) {
		while ((n = read(in, buf, sizeof(buf))) > 0)
			if (write(out, buf, n) != n)
				break;
		close(out);
#ifndef HOSTTEST
		if (chown(path, uid, gid) < 0)
			;
#endif
	}
	close(in);
	(void)uid, (void)gid;
}

static int valid_name(const char *s)
{
	int i;

	if (!s[0] || strlen(s) > 31 || !(islower((unsigned char)s[0]) || s[0] == '_'))
		return 0;
	for (i = 1; s[i]; i++)
		if (!islower((unsigned char)s[i]) && !isdigit((unsigned char)s[i]) &&
		    s[i] != '_' && s[i] != '-')
			return 0;
	return 1;
}

/* the first free uid from FIRST_UID */
static int free_uid(void)
{
	char buf[512], *p;
	FILE *f = fopen(PASSWD, "r");
	int uid = FIRST_UID, u;

	if (!f)
		return uid;
	while (fgets(buf, sizeof(buf), f))
		if ((p = strchr(buf, ':')) && (p = strchr(p + 1, ':'))) {
			u = atoi(p + 1);
			if (u >= uid && u < 60000)
				uid = u + 1;
		}
	fclose(f);
	return uid;
}

/* is there a user account (uid FIRST_UID up to 59999) */
static int have_user(char *first, int max)
{
	char buf[512], *p;
	FILE *f = fopen(PASSWD, "r");
	int u, found = 0;

	if (!f)
		return 0;
	while (fgets(buf, sizeof(buf), f))
		if ((p = strchr(buf, ':')) && (p = strchr(p + 1, ':'))) {
			u = atoi(p + 1);
			if (u >= FIRST_UID && u < 60000) {
				if (first) {
					int n = strcspn(buf, ":");
					n = n < max - 1 ? n : max - 1;
					memcpy(first, buf, n);
					first[n] = '\0';
				}
				found = 1;
				break;
			}
		}
	fclose(f);
	return found;
}

/* the Create Accounts button: check the fields, then make the accounts */
static void create_accounts(void)
{
	char line[600], home[160], data_home[160], full[LINE + 1];
	const char *name = fld[F_USER].s, *h;
	char *p;
	int uid;
	long days = time(NULL) / 86400;

	if (need_root && !fld[F_ROOT1].s[0]) {
		say("Choose a password for root.", 1);
		focus = F_ROOT1;
		return;
	}
	if (need_root && strcmp(fld[F_ROOT1].s, fld[F_ROOT2].s)) {
		say("The two passwords for root are not the same.", 1);
		focus = F_ROOT2;
		return;
	}
	if (!valid_name(name)) {
		say("User name: small letters, digits, - and _, a letter first.", 1);
		focus = F_USER;
		return;
	}
	if (get_field(PASSWD, name, 0, line, sizeof(line)) || get_field(GROUP, name, 0, line, sizeof(line))) {
		say("That user name is taken. Choose another.", 1);
		focus = F_USER;
		return;
	}
	if (!fld[F_PW1].s[0]) {
		say("Choose a password for your account.", 1);
		focus = F_PW1;
		return;
	}
	if (strcmp(fld[F_PW1].s, fld[F_PW2].s)) {
		say("The two passwords for your account are not the same.", 1);
		focus = F_PW2;
		return;
	}
	/* no ':' or ',' in the full name: they separate the fields */
	snprintf(full, sizeof(full), "%s", fld[F_FULL].s);
	for (p = full; *p; p++)
		if (*p == ':' || *p == ',')
			*p = ' ';

	say("Making the accounts. This takes a few seconds...", 0);
	if (need_root) {
		h = hash_pw(fld[F_ROOT1].s);
		if (!h || h[0] != '$' || rewrite(SHADOW, 0600, edit_root, (void *)h, NULL) < 0)
			goto fail;
	}
	if (!get_field(GROUP, "users", 0, line, sizeof(line)) &&
	    rewrite(GROUP, 0644, NULL, NULL, "users:x:100:") < 0)
		goto fail;
	if (!get_field(GROUP, "wheel", 0, line, sizeof(line)) &&
	    rewrite(GROUP, 0644, NULL, NULL, "wheel:x:10:") < 0)
		goto fail;
	if (rewrite(GROUP, 0644, edit_wheel, (void *)name, NULL) < 0)
		goto fail;

	uid = free_uid();
	snprintf(home, sizeof(home), "/home/%s", name);
	snprintf(line, sizeof(line), "%s:x:%d:%d:%s:%s:/bin/sh", name, uid, USERS_GID,
		 full, home);
	if (rewrite(PASSWD, 0644, NULL, NULL, line) < 0)
		goto fail;
	h = hash_pw(fld[F_PW1].s);
	if (!h || h[0] != '$')
		goto fail;
	snprintf(line, sizeof(line), "%s:%s:%ld:0:99999:7:::", name, h, days);
	if (rewrite(SHADOW, 0600, NULL, NULL, line) < 0)
		goto fail;

	/* the home: on /data when it is there */
	mkdir(SYSROOT "/home", 0755);
	snprintf(home, sizeof(home), SYSROOT "/home/%s", name);
	if (data_mounted()) {
		mkdir(SYSROOT "/data/home", 0755);
		snprintf(data_home, sizeof(data_home), SYSROOT "/data/home/%s", name);
		mkdir(data_home, 0755);
		if (symlink(data_home + strlen(SYSROOT), home) < 0 && errno != EEXIST)
			goto fail;
	} else {
		if (mkdir(home, 0755) < 0 && errno != EEXIST)
			goto fail;
#ifndef HOSTTEST
		if (chown(home, uid, USERS_GID) < 0)
			goto fail;
#endif
	}
	/* the desktop as root had it: icons, Files' panes, word wrap */
	copy_conf(SYSROOT "/etc/sxdesk.icons", home, "sxdesk.icons", uid, USERS_GID);
	copy_conf(SYSROOT "/etc/sxfiles.panes", home, "sxfiles.panes", uid, USERS_GID);
	copy_conf(SYSROOT "/etc/sxedit.wrap", home, "sxedit.wrap", uid, USERS_GID);
	sync();
	syslog(LOG_NOTICE, "made the account %s (uid %d)", name, uid);

	/* on to the sign-in, with the new name filled in */
	snprintf(fld[F_NAME].s, LINE + 1, "%s", name);
	field_init(&fld[F_NAME].f, fld[F_NAME].s, LINE, 0);
	memset(fld[F_ROOT1].s, 0, LINE + 1);
	memset(fld[F_ROOT2].s, 0, LINE + 1);
	memset(fld[F_PW1].s, 0, LINE + 1);
	memset(fld[F_PW2].s, 0, LINE + 1);
	need_root = 0;
	snprintf(status, sizeof(status), "The accounts are ready. Sign in as %s.", name);
	status_err = 0;
	set_mode(M_SIGNIN);
	return;
fail:
	snprintf(status, sizeof(status), "The accounts could not be made: %s.",
		 strerror(errno));
	status_err = 1;
	draw_status();
}

/* ---------- signing in ---------- */

static void save_last(const char *name)
{
	int fd = open(LAST_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);

	if (fd >= 0) {
		if (write(fd, name, strlen(name)) < 0)
			;
		close(fd);
	}
}

/* the desktop as the user; returns its exit status */
static int run_session(const char *name)
{
	char uid_s[16], gid_s[16], home[160], shell[80], tz[80];
	int fd, n, st, pid;
	uid_t uid;
	gid_t gid;

	get_field(PASSWD, name, 2, uid_s, sizeof(uid_s));
	get_field(PASSWD, name, 3, gid_s, sizeof(gid_s));
	get_field(PASSWD, name, 5, home, sizeof(home));
	get_field(PASSWD, name, 6, shell, sizeof(shell));
	uid = atoi(uid_s);
	gid = atoi(gid_s);
	if (!home[0])
		strcpy(home, "/");
	if (!shell[0])
		strcpy(shell, "/bin/sh");
	tz[0] = '\0';
	if ((fd = open(SYSROOT "/etc/TZ", O_RDONLY)) >= 0) {
		n = read(fd, tz, sizeof(tz) - 1);
		tz[n > 0 ? n : 0] = '\0';
		tz[strcspn(tz, "\n")] = '\0';
		close(fd);
	}

	pid = fork();
	if (pid < 0)
		return -1;
	if (pid == 0) {
		const char *sock = getenv("SXWIN_SOCKET");
		const char *hl = getenv("SXWIN_HEADLESS");
		char s1[160], s2[16];

		snprintf(s1, sizeof(s1), "%s", sock ? sock : "");
		snprintf(s2, sizeof(s2), "%s", hl ? hl : "");
#ifndef HOSTTEST
		if (initgroups(name, gid) < 0 || setgid(gid) < 0 || setuid(uid) < 0)
			_exit(126);
#else
		(void)uid, (void)gid;
#endif
		if (chdir(home) < 0 && chdir("/") < 0)
			;
		clearenv();
		setenv("HOME", home, 1);
		setenv("USER", name, 1);
		setenv("LOGNAME", name, 1);
		setenv("SHELL", shell, 1);
		setenv("TERM", "linux", 1);
		setenv("PATH", "/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin:/data/bin", 1);
		if (tz[0])
			setenv("TZ", tz, 1);
		if (s1[0])
			setenv("SXWIN_SOCKET", s1, 1);
		if (s2[0])
			setenv("SXWIN_HEADLESS", s2, 1);
		if (ports_ok)
			setenv("SXOPL_PORTS", "1", 1);	/* sxopl.h: ioperm is done */
#ifdef HOSTTEST
		execl(BINDIR "sxmsg", "sxmsg", "Desktop", name, (char *)NULL);
#else
		execl(BINDIR "sxdesk", "sxdesk", (char *)NULL);
#endif
		_exit(127);
	}
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		continue;
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void power(int reboot)
{
	say(reboot ? "Restarting..." : "Shutting down...", 0);
	sync();
#ifdef HOSTTEST
	printf("sxlogin: %s\n", reboot ? "reboot" : "poweroff");
	exit(0);
#else
	/* init stops every program (sxwin and this one too), then halts */
	if (fork() == 0) {
		execl(reboot ? "/sbin/reboot" : "/sbin/poweroff",
		      reboot ? "reboot" : "poweroff", (char *)NULL);
		_exit(127);
	}
	for (;;)
		pause();
#endif
}

static void sign_in(void)
{
	char hash[160], *name = fld[F_NAME].s;
	const char *h;
	int r;

	if (!name[0]) {
		say("Type your user name.", 1);
		focus = F_NAME;
		return;
	}
	say("Checking...", 0);
	hash[0] = '\0';
	h = NULL;
	if (get_field(PASSWD, name, 0, hash, sizeof(hash)) &&
	    get_field(SHADOW, name, 1, hash, sizeof(hash)) &&
	    hash[0] == '$')			/* locked ('!', '*') or empty: no */
		h = crypt(fld[F_PW].s, hash);
	memset(fld[F_PW].s, 0, LINE + 1);
	field_init(&fld[F_PW].f, fld[F_PW].s, LINE, 0);
	if (!h || strcmp(h, hash)) {
		syslog(LOG_WARNING, "failed sign-in as %s", name);
		sleep(1);
		say("The user name or password is wrong. Try again.", 1);
		focus = F_PW;
		draw_field(F_PW);
		return;
	}
	syslog(LOG_NOTICE, "%s signed in", name);
	save_last(name);
	status[0] = '\0';
	GrUnmapWindow(win);
	GrFlush();
	r = run_session(name);
	syslog(LOG_NOTICE, "%s signed out", name);
	if (r == SXDESK_POWEROFF || r == SXDESK_REBOOT) {
		GrMapWindow(win);
		set_mode(M_SIGNIN);
		power(r == SXDESK_REBOOT);
	}
	if (r == 126)
		say("That account can't start the desktop.", 1);
	else if (r == 127)
		say("The desktop (sxdesk) isn't on this card.", 1);
	GrMapWindow(win);
	GrSetFocus(win);
	set_mode(M_SIGNIN);
}

/* ---------- events ---------- */

static void press(int i)
{
	if (mode == M_SETUP)
		create_accounts();
	else if (mode == M_SIGNIN) {
		if (i == 0)
			sign_in();
		else {
			status[0] = '\0';
			set_mode(M_POWER);
		}
	} else if (i == 2) {
		status[0] = '\0';
		set_mode(M_SIGNIN);
	} else
		power(i == 1);
	draw_all();
}

static void next_field(int dir)
{
	int i = focus;

	do
		i = (i + dir + NF) % NF;
	while (!fld[i].on);
	focus = i;
}

static void key(GR_EVENT_KEYSTROKE *k)
{
	int old = focus, ch = k->ch;

	if (mode == M_POWER) {
		if (ch == 27)
			press(2);
		else if (ch == '\r' || ch == '\n')
			press(0);
		return;
	}
	if (ch == MWKEY_TAB || ch == MWKEY_DOWN || ch == MWKEY_UP) {
		next_field((ch == MWKEY_UP || (k->modifiers & MWKMOD_SHIFT)) ? -1 : 1);
	} else if (ch == '\r' || ch == '\n') {
		int last = focus;
		next_field(1);
		/* Enter in the last field (or with all filled in) presses OK */
		if (focus <= last || (mode == M_SIGNIN && fld[F_NAME].s[0] && last == F_PW)) {
			focus = last;
			press(0);
			return;
		}
	} else if (field_key(&fld[focus].f, ch, mode == M_SETUP && focus == F_USER ?
			     " :,/" : NULL)) {
		draw_field(focus);
		return;
	} else
		return;
	draw_field(old);
	draw_field(focus);
}

static int hit_button(int x, int y)
{
	int i;

	for (i = 0; i < nbtn; i++)
		if (x >= btn[i].x && x < btn[i].x + btn[i].w &&
		    y >= btn[i].y && y < btn[i].y + BTN_H)
			return i;
	return -1;
}

static void button_down(int x, int y)
{
	int i, old = focus;

	GrSetFocus(win);
	if ((i = hit_button(x, y)) >= 0) {
		pressed = i;
		draw_button(i);
		return;
	}
	for (i = 0; i < NF; i++)
		if (fld[i].on && x >= fld[i].x && x < fld[i].x + fld[i].w &&
		    y >= fld[i].y && y < fld[i].y + FIELD_H) {
			focus = i;
			field_click(&fld[i].f, x - fld[i].x - 2);
			draw_field(old);
			draw_field(i);
			return;
		}
}

static void button_up(int x, int y)
{
	int i = pressed;

	if (i < 0)
		return;
	pressed = -1;
	draw_button(i);
	if (hit_button(x, y) == i)
		press(i);
}

int main(void)
{
	GR_EVENT ev;
	char hash[160];
	int i;

	openlog("sxlogin", 0, LOG_AUTH);
	signal(SIGCHLD, SIG_DFL);
	srand(time(NULL) ^ getpid());
#ifndef HOSTTEST
	/* the FM chip's ports, for the desktop's programs (see the top) */
	ports_ok = ioperm(OPL_PORT, 2, 1) == 0;
#endif
	if (GrOpen() < 0) {
		fprintf(stderr, "sxlogin: no display server\n");
		return 1;
	}
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	for (i = 0; i < NF; i++)
		field_init(&fld[i].f, fld[i].s, LINE, 0);

	/* a new card: root has no password, or there is no user yet */
	need_root = !get_field(SHADOW, "root", 1, hash, sizeof(hash)) || !hash[0];
	if (!have_user(NULL, 0))
		mode = M_SETUP;
	else {
		need_root = 0;
		mode = M_SIGNIN;
		/* the last user's name is filled in (the first user's at first) */
		if ((i = open(LAST_FILE, O_RDONLY)) >= 0) {
			int n = read(i, fld[F_NAME].s, LINE);
			fld[F_NAME].s[n > 0 ? n : 0] = '\0';
			fld[F_NAME].s[strcspn(fld[F_NAME].s, "\n")] = '\0';
			close(i);
		}
		if (!fld[F_NAME].s[0])
			have_user(fld[F_NAME].s, LINE + 1);
		field_init(&fld[F_NAME].f, fld[F_NAME].s, LINE, 0);
	}

	win_w = 380;
	win_h = 200;
	win = GrNewWindowEx(GR_WM_PROPS_APPFRAME | GR_WM_PROPS_CAPTION |
		GR_WM_PROPS_NORESIZE, mode == M_SETUP ? "Set Up SX-Linux" : "Sign In",
		GR_ROOT_WINDOW_ID, (640 - win_w) / 2, (480 - win_h) / 2,
		win_w, win_h, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN);
	win_h = 0;			/* set_mode sizes it */
	set_mode(mode);
	GrMapWindow(win);
	GrSetFocus(win);

	for (;;) {
		GrGetNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.wid == win)
				draw_all();
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			button_down(ev.button.x, ev.button.y);
			break;
		case GR_EVENT_TYPE_BUTTON_UP:
			button_up(ev.button.x, ev.button.y);
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			key(&ev.keystroke);
			break;
		case GR_EVENT_TYPE_ERROR:
			return 1;
		}
	}
}
