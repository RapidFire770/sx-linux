/*
 * sxbackup - Backup: save the user's files, and for an administrator the
 * whole laptop's, on the store server (tools/store-server.py on a PC) or a
 * USB stick, and put them back.
 *
 * Every user has backups of their own. A standard user's holds their home
 * folder, with their settings in it. An administrator picks the parts:
 * their own home folder, the other users', /etc, the Store's programs and
 * the rest of /data. bkfiles.c saves and restores the files; its header
 * comment says how that stays safe. The program is setuid root for that
 * (rcS makes it so); bk_whoami() gives root up when a standard user runs it.
 *
 * Back Up Now sends one tar file over the network (HTTP PUT, chunked, so it
 * is made as it goes and needs no space on the laptop). Its name is the date
 * and the letters of its parts (BK_LETTERS): 261224-1915_hospf. Without
 * letters it is from before 2026-12-24, when a backup always was everything.
 *
 * The server keeps each user's backups apart and asks for their password,
 * which the first backup sets. It is asked for once and never stored: what
 * goes to the server (X-Backup-Key), and stays on the laptop in
 * ~/.sxbackup.key (root: /etc/sxbackup.key), is a hash of it. On a new card
 * the server says 401, and Backup asks for the password again. Backups from
 * before the users were everybody's; an administrator is offered to take
 * them over (ask_adopt).
 *
 * On a USB stick, which only administrators can use (sxusb.h), it is
 * sxbackup/NAME-USER.tar, without a password. Backup mounts the stick itself
 * and unmounts it again when done if it wasn't mounted before, so the stick
 * can be pulled out right after.
 *
 * Delete... removes the chosen backup (asks first). The server moves it to a
 * folder deleted, so a slip can be undone on the PC; on the USB stick the
 * file is removed.
 *
 * Keys: Up/Down choose a backup, Enter restores it and Delete deletes it
 * (both ask first), Ctrl+R (or F5) reads the list again.
 *
 * It came from SX-ELKS, where one user (root) saved everything.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <dirent.h>
#include <crypt.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include "nano-X.h"
#include "bkfiles.h"

#define CONF_FILE	"/etc/sxstore.conf"	/* the Store's server */
#define PID_ENV		"SXDESK_PID"

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define C_MAROON	GR_RGB(128, 0, 0)

#define WIN_W		440
#define WIN_H		(STAT_Y + 18)
#define BTN_W		110
#define BTN_H		24
#define TOP_H		24
#define CHK_Y		54		/* the parts, one row each */
#define CHK_H		20
#define BAK_Y		(CHK_Y + (bk_me.admin ? BK_N : 1) * CHK_H + 6)
#define LIST_LBL	(BAK_Y + BTN_H + 14)
#define LIST_Y		(LIST_LBL + 18)
#define ROW_H		18
#define ROWS		6
#define LIST_H		(ROWS * ROW_H + 4)
#define RES_Y		(LIST_Y + LIST_H + 6)
#define STAT_Y		(RES_Y + BTN_H + 8)
#define DEL_X		(16 + BTN_W + 8)	/* Delete... and Refresh, after Restore... */
#define REF_X		(DEL_X + BTN_W + 8)

#define PATHLEN		128
#define MAXBK		60

struct bk {
	char name[64];
	char kb[14];
	char date[18];
	char user[32];		/* USB: whose it is, "" if the name doesn't say */
	int parts;
	long t;			/* USB: the file's date, for newest first */
};

static GR_WINDOW_ID win, dlg;
static GR_GC_ID gc;
static int font_h = 13;
static char server[48];
static char status[80];
static int want = BK_ALL;		/* the parts to save */
static int to_usb;			/* where to: 0 the server, 1 a USB stick */
static struct bk bks[MAXBK];
static int nbk, sel, top;

#include "sxpaint.h"
#include "sxnet.h"
#include "sxusb.h"
#include "sxradio.h"
#include "sxtheme.h"
#include "sxfield.h"

#define USB_BAK		USB_DIR "/sxbackup"
#define USB_X		(WIN_W - 120)	/* the "USB stick" choice */

/* ---------- drawing helpers ---------- */

static void fill(GR_WINDOW_ID w, GR_COLOR col, int x, int y, int wd, int ht)
{
	GrSetGCForeground(gc, col);
	GrFillRect(w, gc, x, y, wd, ht);
}

static void line(GR_WINDOW_ID w, GR_COLOR col, int x0, int y0, int x1, int y1)
{
	GrSetGCForeground(gc, col);
	GrLine(w, gc, x0, y0, x1, y1);
}

static void box3d(GR_WINDOW_ID w, int x, int y, int wd, int ht, GR_COLOR tl, GR_COLOR br)
{
	line(w, tl, x, y, x + wd - 1, y);
	line(w, tl, x, y, x, y + ht - 1);
	line(w, br, x, y + ht - 1, x + wd - 1, y + ht - 1);
	line(w, br, x + wd - 1, y, x + wd - 1, y + ht - 1);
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

static void button(GR_WINDOW_ID w, int x, int y, int wd, const char *label, int on)
{
	fill(w, C_FACE, x, y, wd, BTN_H);
	raised(w, x, y, wd, BTN_H);
	if (!on)
		text(w, C_WHITE, x + (wd - text_width(label)) / 2 + 1, y + (BTN_H - font_h) / 2 + 1, label);
	text(w, on ? C_BLACK : C_DKGRAY, x + (wd - text_width(label)) / 2,
	     y + (BTN_H - font_h) / 2, label);
}

static void checkbox(GR_WINDOW_ID w, int x, int y, int on, const char *label)
{
	fill(w, C_WHITE, x + 2, y + 2, 9, 9);
	sunken(w, x, y, 13, 13);
	if (on) {
		int i;

		for (i = 0; i < 3; i++) {	/* a tick */
			line(w, C_BLACK, x + 3, y + 5 + i, x + 5, y + 7 + i);
			line(w, C_BLACK, x + 5, y + 7 + i, x + 9, y + 3 + i);
		}
	}
	text(w, C_BLACK, x + 20, y + (13 - font_h) / 2, label);
}

/* ---------- the parts of a backup ---------- */

/* a part (0 to BK_N - 1) in words, beside its check box */
static const char *part_label(int i)
{
	static char buf[80];

	switch (1 << i) {
	case BK_ME:
		if (bk_me.uid == 0)
			return "My files (/root)";
		snprintf(buf, sizeof(buf), "My settings and files (/home/%s)", bk_me.name);
		return buf;
	case BK_HOMES:
		return bk_me.uid == 0 ? "The users' settings and files (/home)" :
			"The other users' settings and files (/home, /root)";
	case BK_ETC:
		return "The laptop's settings and the accounts (/etc)";
	case BK_PROGS:
		return "Programs from the Store";
	}
	return "Shared files, such as music (/data), not the Trash";
}

/* what a backup holds, for the list */
static const char *parts_text(const struct bk *b)
{
	static const char *const name[BK_N] = {
		"my files", "others' files", "settings", "programs", "shared files"
	};
	static char buf[100];
	int i, n = 0, off = 0;

	for (i = 0; i < BK_N; i++) {
		n += b->parts >> i & 1;
		if (!(b->parts >> i & 1))
			off = i;
	}
	if (n == BK_N)
		return "Everything";
	if (n == BK_N - 1) {
		snprintf(buf, sizeof(buf), "All but %s", name[off]);
		return buf;
	}
	if (b->parts == BK_HOMES && b->user[0] && strcmp(b->user, bk_me.name)) {
		snprintf(buf, sizeof(buf), "%s's files", b->user);
		return buf;
	}
	buf[0] = '\0';
	for (i = 0; i < BK_N; i++)
		if (b->parts >> i & 1)
			sprintf(buf + strlen(buf), "%s%s", buf[0] ? ", " : "", name[i]);
	if (buf[0] >= 'a')
		buf[0] -= 'a' - 'A';
	return buf;
}

/* the parts, from the letters in a backup's name */
static void read_name(struct bk *b)
{
	const char *p = strchr(b->name, '_'), *l;

	b->parts = 0;
	b->user[0] = '\0';
	while (p && *++p && (l = strchr(BK_LETTERS, *p)) != NULL)
		b->parts |= 1 << (l - BK_LETTERS);
	if (!b->parts)			/* from before the parts */
		b->parts = BK_ALL;
	else if (to_usb && *p == '-') {
		snprintf(b->user, sizeof(b->user), "%.31s", p + 1);
		if (strcmp(b->user, bk_me.name)) {
			/* their "my" and "others'" files are not this user's */
			if (b->parts & BK_HOMES)
				b->parts |= BK_ME;
			else if (b->parts & BK_ME)
				b->parts ^= BK_ME | BK_HOMES;
		}
	}
	if (!bk_me.admin)		/* made when this user was one */
		b->parts &= BK_ME;
}

/* ---------- the window ---------- */

static void draw_status(void)
{
	fill(win, C_FACE, 0, STAT_Y, WIN_W, WIN_H - STAT_Y);
	sunken(win, 2, STAT_Y + 1, WIN_W - 4, WIN_H - STAT_Y - 2);
	text(win, C_BLACK, 6, STAT_Y + (WIN_H - STAT_Y - font_h) / 2, status);
}

static void set_status(const char *s)
{
	snprintf(status, sizeof(status), "%s", s);
	draw_status();
	GrFlush();
}

static void draw_top(void)
{
	char buf[80];
	int i;

	fill(win, C_FACE, 0, 0, WIN_W, LIST_Y);
	if (server[0])
		snprintf(buf, sizeof(buf), "Server %.30s", server);
	else
		strcpy(buf, "Server (none set yet)");
	if (!bk_me.admin || !usb_present())	/* the server is the only place */
		text(win, C_BLACK, 8, (TOP_H - font_h) / 2 + 2, buf);
	else {
		sx_radio(win, gc, 8, (TOP_H - 12) / 2 + 2, !to_usb);
		text(win, C_BLACK, 26, (TOP_H - font_h) / 2 + 2, buf);
		sx_radio(win, gc, USB_X, (TOP_H - 12) / 2 + 2, to_usb);
		text(win, C_BLACK, USB_X + 18, (TOP_H - font_h) / 2 + 2, "USB stick");
	}
	line(win, C_DKGRAY, 4, TOP_H + 2, WIN_W - 5, TOP_H + 2);
	line(win, C_WHITE, 4, TOP_H + 3, WIN_W - 5, TOP_H + 3);
	text(win, C_BLACK, 8, TOP_H + 10, to_usb ? "Back up to the USB stick:" :
	     "Back up to the server:");
	if (bk_me.admin)
		for (i = 0; i < BK_N; i++)
			checkbox(win, 16, CHK_Y + i * CHK_H, want >> i & 1, part_label(i));
	else				/* nothing to choose */
		text(win, C_BLACK, 16, CHK_Y + (13 - font_h) / 2, part_label(0));
	button(win, 16, BAK_Y, BTN_W, "Back Up Now", (to_usb || server[0]) && want);
	text(win, C_BLACK, 8, LIST_LBL, to_usb ? "Backups on the USB stick:" :
	     "My backups on the server:");
}

static void draw_row(int i)
{
	int y = LIST_Y + 2 + (i - top) * ROW_H;
	GR_COLOR fg;

	if (i < top || i >= top + ROWS)
		return;
	fill(win, i == sel && i < nbk ? C_SEL : C_WHITE, 10, y, WIN_W - 20, ROW_H);
	if (i >= nbk)
		return;
	y += (ROW_H - font_h) / 2;
	fg = i == sel ? C_SELTEXT : C_BLACK;
	text(win, fg, 16, y, bks[i].date);
	text(win, fg, 126, y, bks[i].parts ? parts_text(&bks[i]) : "Not my files");
	text(win, fg, WIN_W - 18 - text_width(bks[i].kb), y, bks[i].kb);
}

static void draw_list(void)
{
	int i;

	sunken(win, 8, LIST_Y, WIN_W - 16, LIST_H);
	for (i = top; i < top + ROWS; i++)
		draw_row(i);
}

static void draw_bottom(void)
{
	fill(win, C_FACE, 0, RES_Y, WIN_W, STAT_Y - RES_Y);
	button(win, 16, RES_Y, BTN_W, "Restore...", sel < nbk && bks[sel].parts);
	button(win, DEL_X, RES_Y, BTN_W, "Delete...", sel < nbk);
	button(win, REF_X, RES_Y, BTN_W, "Refresh", to_usb || server[0]);
}

static void draw_all(void)
{
	if (in_paint(0, 0, WIN_W, LIST_Y))
		draw_top();
	if (in_paint(0, LIST_Y, WIN_W, LIST_H))
		draw_list();
	if (in_paint(0, RES_Y, WIN_W, STAT_Y - RES_Y))
		draw_bottom();
	if (in_paint(0, STAT_Y, WIN_W, WIN_H - STAT_Y))
		draw_status();
}

static void select_row(int i)
{
	int old = sel, oldtop = top;

	if (i >= nbk)
		i = nbk - 1;
	if (i < 0)
		i = 0;
	sel = i;
	if (sel < top)
		top = sel;
	if (sel >= top + ROWS)
		top = sel - ROWS + 1;
	if (top != oldtop)
		draw_list();
	else {
		draw_row(old);
		draw_row(sel);
	}
	draw_bottom();
}

/* ---------- the password for the backups on the server ---------- */

static char bkey[64];			/* what the server gets; "" if not known */

/* the key file is the user's: as root, reading it could follow a link */
static void as_user(int on)
{
	if (bk_me.admin && seteuid(on ? bk_me.uid : 0) < 0)
		_exit(1);
}

static void load_key(void)
{
	int fd, n = 0;

	as_user(1);
	fd = open(bk_keyfile(), O_RDONLY | O_NOFOLLOW);
	if (fd >= 0) {
		n = read(fd, bkey, sizeof(bkey) - 1);
		close(fd);
	}
	as_user(0);
	bkey[n > 0 ? n : 0] = '\0';
	bkey[strspn(bkey, "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz")] = '\0';
}

static void save_key(void)
{
	int fd;

	as_user(1);
	unlink(bk_keyfile());
	fd = open(bk_keyfile(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
	if (fd >= 0) {
		if (write(fd, bkey, strlen(bkey)) < 0)
			;		/* no room: it is asked for again */
		close(fd);
	}
	as_user(0);
}

/*
 * The key for a password: SHA-256 crypt as for signing in, about 3 s on the
 * laptop. The user's name is the salt, so that the same password gives the
 * same key on a new card.
 */
static void make_key(const char *pw, char *out)
{
	char salt[40];
	const char *h;
	char *p;

	snprintf(salt, sizeof(salt), "$5$rounds=1000$bk%.14s$", bk_me.name);
	for (p = salt + 15; *p; p++)	/* only letters, digits, . and / */
		if (*p == '_' || *p == '-')
			*p = *p == '_' ? '.' : '/';
	h = crypt(pw, salt);
	h = h ? strrchr(h, '$') : NULL;
	snprintf(out, sizeof(bkey), "%s", h ? h + 1 : "");
}

/* ---------- HTTP ---------- */

static char host[40];

static int open_server(void)
{
	int fd = net_server(server, host, sizeof(host));

	if (fd < 0) {
		char msg[80];

		snprintf(msg, sizeof(msg), "Can't reach the server at %s", server);
		set_status(msg);
	}
	return fd;
}

#define write_all	net_write_all

/* the reply's headers; the body so far is left in buf (-1: status says why) */
static int read_reply(int fd, char *buf, int size)
{
	char why[64];
	int n = net_reply(fd, buf, size, why, sizeof(why));

	if (n < 0)
		set_status(why);
	return n;
}

/* ask for something of this user's; the connection, or -1 (status says why) */
static int request(const char *what, const char *name, const char *more)
{
	char req[320];
	int fd = open_server();

	if (fd < 0)
		return -1;
	snprintf(req, sizeof(req), "%s /backups/%s/%s HTTP/1.%d\r\nHost: %s\r\n%s%s%s%s\r\n",
	         what, bk_me.name, name, !strcmp(what, "PUT"), host,
	         bkey[0] ? "X-Backup-Key: " : "", bkey, bkey[0] ? "\r\n" : "", more);
	if (write_all(fd, req, strlen(req)) < 0) {
		close(fd);
		set_status("The server closed the connection");
		return -1;
	}
	return fd;
}

/* ---------- the USB stick ---------- */

static int usb_ours;			/* Backup mounted it, so unmount it after */

/* mount the stick for a moment; 0 if it is there, else the status says why */
static int usb_open(void)
{
	const char *msg;

	usb_ours = !usb_mounted();
	set_status("Looking for the USB stick...");
	msg = usb_mount();
	if (msg) {
		set_status(msg);
		usb_ours = 0;
		return -1;
	}
	return 0;
}

/* done with it: unmount it again if it wasn't mounted before */
static void usb_close(void)
{
	sync();
	if (usb_ours)
		usb_eject();
	usb_ours = 0;
}

/* ---------- the list of backups ---------- */

static int nold;			/* backups there from before the users */
static int answers;			/* the server gave the list the last time */

static char *field(char *s, char *out, int max)
{
	int n = strcspn(s, "|\r\n");

	snprintf(out, max, "%.*s", n, s);
	return s[n] == '|' ? s + n + 1 : s + n;
}

static void size_text(char *out, int max, long kb)
{
	if (kb < 10000)
		snprintf(out, max, "%ld KB", kb);
	else
		snprintf(out, max, "%ld MB", (kb + 512) / 1024);
}

static void load_usb_list(void)
{
	char path[PATHLEN];
	struct stat st;
	struct bk b;
	DIR *d;
	struct dirent *e;
	int n, i;

	if (usb_open() < 0)
		return;
	d = opendir(USB_BAK);
	while (d && (e = readdir(d)) != NULL && nbk < MAXBK) {
		n = strlen(e->d_name);
		if (n < 5 || n - 4 >= (int)sizeof(b.name) || strcmp(e->d_name + n - 4, ".tar"))
			continue;
		snprintf(path, sizeof(path), "%s/%s", USB_BAK, e->d_name);
		if (stat(path, &st) < 0)
			continue;
		snprintf(b.name, sizeof(b.name), "%.*s", n - 4, e->d_name);
		size_text(b.kb, sizeof(b.kb), (long)((st.st_size + 1023) / 1024));
		b.t = st.st_mtime;
		strftime(b.date, sizeof(b.date), "%Y-%m-%d %H:%M", localtime(&st.st_mtime));
		read_name(&b);
		for (i = nbk; i > 0 && bks[i - 1].t < b.t; i--)	/* newest first */
			bks[i] = bks[i - 1];
		bks[i] = b;
		nbk++;
	}
	if (d)
		closedir(d);
	usb_close();
	if (nbk)
		snprintf(status, sizeof(status), "%d backup%s on the USB stick%s", nbk,
		         nbk == 1 ? "" : "s", usb_mounted() ? "" : " (it can come out)");
	else
		strcpy(status, "No backups on the USB stick yet");
}

/* read this user's list from the server; status says how it went */
enum { L_FAILED, L_OK, L_PASSWORD };	/* L_PASSWORD: bkey is wrong or missing */

static int fetch_list(void)
{
	static char buf[4096];
	char kb[14], *p, *e;
	int fd, n, len;

	nbk = nold = answers = 0;
	set_status("Reading the list of backups...");
	fd = request("GET", "list.txt", "");
	if (fd < 0)
		return L_FAILED;
	len = read_reply(fd, buf, sizeof(buf));
	while (len >= 0 && len < (int)sizeof(buf) - 1 &&
	       (n = read(fd, buf + len, sizeof(buf) - 1 - len)) > 0)
		len += n;
	close(fd);
	if (len < 0 && net_code == 401)
		return L_PASSWORD;
	if (len >= 0)
		buf[len] = '\0';
	if (net_code == 404 || (len >= 0 && strncmp(buf, "?|", 2))) {
		set_status("The store server on the PC is too old: update it there");
		return L_FAILED;
	}
	if (len < 0)
		return L_FAILED;
	for (p = buf; *p && nbk < MAXBK; p = e) {
		struct bk *b = &bks[nbk];

		e = strchr(p, '\n');
		if (!e)			/* cut off: the list is longer than buf */
			break;
		e++;
		p = field(p, b->name, sizeof(b->name));
		p = field(p, kb, sizeof(kb));
		field(p, b->date, sizeof(b->date));
		if (!strcmp(b->name, "?"))	/* the first line: see store-server.py */
			nold = atoi(b->date);
		else if (b->name[0]) {
			size_text(b->kb, sizeof(b->kb), atol(kb));
			read_name(b);
			nbk++;
		}
	}
	if (nbk)
		snprintf(status, sizeof(status), "%d backup%s on the server", nbk,
		         nbk == 1 ? "" : "s");
	else
		strcpy(status, "No backups on the server yet");
	answers = 1;
	return L_OK;
}

static void ask_password(int choose, void (*then)(void));
static void ask_adopt(void);

static void load_list(void)
{
	int r = L_FAILED;

	nbk = sel = top = 0;
	if (to_usb)
		load_usb_list();
	else if (!server[0])
		strcpy(status, "No server yet: set it with Server... in the Store");
	else
		r = fetch_list();
	if (r == L_PASSWORD)
		strcpy(status, "Your backups on the server have a password");
	draw_all();
	if (r == L_PASSWORD)
		ask_password(0, load_list);
	else if (r == L_OK && nold && bk_me.admin)
		ask_adopt();
}

/*
 * Is the server there, and a key for it? Without a key ask for the password,
 * or for a new one if the server has none yet, and call then() once there is.
 */
static int have_key(void (*then)(void))
{
	int r;

	if (bkey[0] && answers)
		return 1;
	r = fetch_list();
	draw_all();
	if (r == L_OK && bkey[0])
		return 1;
	if (r != L_FAILED)
		ask_password(r == L_OK, then);
	return 0;
}

/* ---------- backing up: a tar file, sent as it is made ---------- */

static int sock;			/* the server, or the file on the stick */
static char obuf[8 + 8192 + 2];		/* a chunk: its size, the data, CR LF */
static int olen;
static long long moved;			/* bytes of the tar file so far */
static struct timeval shown;		/* when the status said so last */

/* say how far it is, twice a second at most */
static void progress(const char *what)
{
	struct timeval now;
	char msg[80];

	gettimeofday(&now, NULL);
	if (now.tv_sec == shown.tv_sec && now.tv_usec / 500000 == shown.tv_usec / 500000)
		return;
	shown = now;
	snprintf(msg, sizeof(msg), "%s... %lld KB, %d files", what, moved / 1024, bk_nfiles);
	set_status(msg);
}

static int send_chunk(void)
{
	char head[9];
	int n = olen;

	olen = 0;
	if (!n)
		return 0;
	if (to_usb)			/* a plain file */
		return write_all(sock, obuf + 8, n);
	snprintf(head, sizeof(head), "%06x\r\n", n);
	memcpy(obuf, head, 8);
	memcpy(obuf + 8 + n, "\r\n", 2);
	return write_all(sock, obuf, n + 10);
}

int bk_put(const char *p, int n)
{
	int k;

	moved += n;
	while (n > 0) {
		k = 8192 - olen;
		if (k > n)
			k = n;
		memcpy(obuf + 8 + olen, p, k);
		olen += k;
		p += k;
		n -= k;
		if (olen == 8192) {
			if (send_chunk() < 0)
				return -1;
			progress("Backing up");
		}
	}
	return 0;
}

static char usb_file[PATHLEN];

/* the backup's file on the stick, never over an older one; -1 if not */
static int usb_create(const char *name)
{
	int fd;

	mkdir(USB_BAK, 0755);
	snprintf(usb_file, sizeof(usb_file), "%s/%s-%s.tar", USB_BAK, name, bk_me.name);
	fd = open(usb_file, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
	if (fd < 0)
		set_status(errno == EEXIST ? "There is a backup from this minute already" :
		           "Can't write on the USB stick");
	return fd;
}

/* the backup is there: what it came to */
static void saved(void)
{
	char kb[14];

	load_list();
	if (dlg)
		return;
	size_text(kb, sizeof(kb), (long)((moved + 1023) / 1024));
	snprintf(status, sizeof(status), "Backed up %d files (%s)", bk_nfiles, kb);
	if (bk_nbad)
		snprintf(status + strlen(status), sizeof(status) - strlen(status),
		         ", %d couldn't be read", bk_nbad);
	else if (to_usb && !usb_mounted())
		strcat(status, ". The stick can come out.");
	draw_status();
}

static void back_up(void)
{
	char name[24], reply[256];
	time_t now = time(NULL);
	int i, n, bad;

	if ((!to_usb && !server[0]) || !want)
		return;
	if (!to_usb && !have_key(back_up))
		return;
	n = strftime(name, sizeof(name), "%y%m%d-%H%M_", localtime(&now));
	for (i = 0; i < BK_N; i++)
		if (want >> i & 1)
			name[n++] = BK_LETTERS[i];
	name[n] = '\0';
	if (to_usb) {
		if (usb_open() < 0)
			return;
		sock = usb_create(name);
		if (sock < 0) {
			usb_close();
			return;
		}
	} else {
		strcat(name, ".tar");
		sock = request("PUT", name, "Transfer-Encoding: chunked\r\nConnection: close\r\n");
		if (sock < 0)
			return;
	}
	olen = 0;
	moved = 0;
	shown.tv_sec = 0;
	set_status("Backing up...");
	bad = bk_save(want) < 0 || send_chunk() < 0;
	if (to_usb) {
		if (close(sock) < 0)
			bad = 1;
		if (bad)		/* the stick is full: no half backup */
			unlink(usb_file);
		usb_close();
		if (bad)
			set_status("The USB stick is full (or was pulled out): not backed up");
		else
			saved();
		return;
	}
	if (!bad && write_all(sock, "0\r\n\r\n", 5) < 0)
		bad = 1;
	n = bad ? -1 : read_reply(sock, reply, sizeof(reply));
	close(sock);
	if (bad)
		set_status("The connection to the server broke off: not backed up");
	else if (n >= 0)		/* else read_reply said why not */
		saved();
}

/* ---------- restoring ---------- */

static int rfd;
static char rbuf[8192];
static int rlen, rpos;

int bk_get(char *p, int n)
{
	int k;

	while (n > 0) {
		if (rpos == rlen) {
			rlen = read(rfd, rbuf, sizeof(rbuf));
			rpos = 0;
			if (rlen <= 0) {
				rlen = 0;
				return -1;
			}
			moved += rlen;
			progress("Restoring");
		}
		k = rlen - rpos;
		if (k > n)
			k = n;
		memcpy(p, rbuf + rpos, k);
		p += k;
		rpos += k;
		n -= k;
	}
	return 0;
}

static void restore(int parts)
{
	char name[PATHLEN + 8], bad[40];
	const char *pid;
	int r;

	if (sel >= nbk)
		return;
	rlen = rpos = 0;
	if (to_usb) {
		if (usb_open() < 0)
			return;
		snprintf(name, sizeof(name), "%s/%s.tar", USB_BAK, bks[sel].name);
		rfd = open(name, O_RDONLY);
		if (rfd < 0) {
			usb_close();
			set_status("That backup isn't on the USB stick any more");
			return;
		}
	} else {
		snprintf(name, sizeof(name), "%s.tar", bks[sel].name);
		rfd = request("GET", name, "");
		if (rfd < 0)
			return;
		rlen = read_reply(rfd, rbuf, sizeof(rbuf));
		if (rlen < 0) {
			close(rfd);
			return;
		}
	}
	moved = rlen;
	shown.tv_sec = 0;
	set_status("Restoring...");
	r = bk_restore(parts);
	close(rfd);
	if (to_usb)
		usb_close();
	sync();
	/* the desktop reads its settings again */
	pid = getenv(PID_ENV);
	if (pid && atoi(pid) > 1) {
		as_user(1);
		kill(atoi(pid), SIGUSR1);
		as_user(0);
	}
	bad[0] = '\0';
	if (bk_nbad)
		snprintf(bad, sizeof(bad), ", %d couldn't be written", bk_nbad);
	if (r < 0)
		snprintf(status, sizeof(status), "The %s broke off after %d files",
		         to_usb ? "backup file" : "download", bk_nfiles);
	else
		snprintf(status, sizeof(status), "Restored %d files%s. %s", bk_nfiles, bad,
		         parts & ~(BK_ME | BK_FILES) ? "Restart to use them." : "");
	draw_status();
}

/* ---------- deleting a backup, taking over the older ones ---------- */

static void delete_backup(void)
{
	static char buf[512];		/* the reply's headers must fit */
	char msg[80];
	int fd, ok;

	if (sel >= nbk)
		return;
	if (to_usb) {
		if (usb_open() < 0)
			return;
		snprintf(buf, sizeof(buf), "%s/%s.tar", USB_BAK, bks[sel].name);
		ok = unlink(buf) == 0;
		usb_close();
		if (!ok) {
			set_status("Couldn't delete it from the USB stick");
			return;
		}
	} else {
		set_status("Deleting...");
		snprintf(buf, sizeof(buf), "%s.tar", bks[sel].name);
		fd = request("DELETE", buf, "");
		if (fd < 0)
			return;
		ok = read_reply(fd, buf, sizeof(buf)) >= 0;
		close(fd);
		if (!ok)
			return;		/* the status says why */
	}
	snprintf(msg, sizeof(msg), "Deleted the backup from %s", bks[sel].date);
	load_list();
	if (!dlg)
		set_status(msg);
}

static void adopt(void)
{
	char buf[512];
	int fd, ok;

	if (!have_key(adopt))
		return;
	fd = request("POST", "adopt", "Content-Length: 0\r\n");
	if (fd < 0)
		return;
	ok = read_reply(fd, buf, sizeof(buf)) >= 0;
	close(fd);
	if (ok)
		load_list();
}

/* ---------- the questions ---------- */

#define DLG_W		370
#define DQ_X		12
#define DQ_LINE		(font_h + 3)
#define DQ_TOP		30		/* the first line of text */
#define DQ_CHK		(DQ_TOP + dq.nline * DQ_LINE + 4)
#define DQ_FLD(i)	(DQ_CHK + (i) * 26)
#define DQ_FX		90		/* the text boxes */
#define DQ_FW		(DLG_W - DQ_FX - 14)

enum { Q_RESTORE, Q_DELETE, Q_ADOPT, Q_CHOOSE, Q_PASSWORD };

static struct {
	int kind;
	const char *title, *yes, *no;
	char lines[4][64];
	int nline;
	int have, parts;		/* Q_RESTORE: what there is, and what to restore */
	int nbox;			/* rows of check boxes */
	int nf, foc;			/* the text boxes, and the one with the cursor */
	struct field f[2];
	char s[2][64];
	const char *say;		/* what is wrong, or going on */
	int h;
	void (*then)(void);
} dq;

static void dq_line(const char *s)
{
	snprintf(dq.lines[dq.nline++], sizeof(dq.lines[0]), "%s", s);
}

static void dq_say(const char *s)
{
	int y = dq.h - 32 - DQ_LINE - 4;

	dq.say = s;
	fill(dlg, C_FACE, DQ_X, y, DLG_W - 2 * DQ_X, DQ_LINE);
	if (s)
		text(dlg, C_MAROON, DQ_X, y, s);
}

static void dq_field(int i)
{
	field_draw(&dq.f[i], dlg, DQ_FX + 2, DQ_FLD(i) + 2, DQ_FW - 4, 16, i == dq.foc);
}

/* the parts of the backup, one below the other; the y of part i, or -1 */
static int box_y(int i)
{
	int k, y = DQ_CHK;

	if (!dq.nbox || !(dq.have >> i & 1))
		return -1;
	for (k = 0; k < i; k++)
		y += dq.have >> k & 1 ? CHK_H : 0;
	return y;
}

static void dlg_buttons(void)
{
	button(dlg, DLG_W / 2 - 84, dq.h - 32, 80, dq.yes, dq.kind != Q_RESTORE || dq.parts);
	button(dlg, DLG_W / 2 + 4, dq.h - 32, 80, dq.no, 1);
}

static void dlg_draw(void)
{
	int i;

	fill(dlg, C_FACE, 0, 0, DLG_W, dq.h);
	raised(dlg, 0, 0, DLG_W, dq.h);
	fill(dlg, C_CAP, 3, 3, DLG_W - 6, 18);
	text(dlg, C_CAPTEXT, 8, 3 + (18 - font_h) / 2, dq.title);
	for (i = 0; i < dq.nline; i++)
		text(dlg, C_BLACK, DQ_X, DQ_TOP + i * DQ_LINE, dq.lines[i]);
	for (i = 0; i < BK_N; i++)
		if (box_y(i) >= 0)
			checkbox(dlg, DQ_X, box_y(i), dq.parts >> i & 1, part_label(i));
	for (i = 0; i < dq.nf; i++) {
		text(dlg, C_BLACK, DQ_X, DQ_FLD(i) + (20 - font_h) / 2, i ? "Again:" : "Password:");
		sunken(dlg, DQ_FX, DQ_FLD(i), DQ_FW, 20);
		dq_field(i);
	}
	if (dq.say)
		dq_say(dq.say);
	dlg_buttons();
}

/* a new question: its lines follow, then dlg_show() */
static void dlg_new(int kind, const char *title, const char *yes)
{
	if (dlg)
		GrDestroyWindow(dlg);
	dlg = 0;
	memset(&dq, 0, sizeof(dq));
	dq.kind = kind;
	dq.title = title;
	dq.yes = yes;
	dq.no = "Cancel";
}

static void dlg_show(void)
{
	dq.h = DQ_CHK + dq.nbox * CHK_H + dq.nf * 26 + (dq.nf ? DQ_LINE : 0) + 6 + 32;
	dlg = GrNewWindow(win, (WIN_W - DLG_W) / 2, (WIN_H - dq.h) / 2, DLG_W, dq.h,
	                  0, C_FACE, 0);
	/* BUTTON_UP too, so the click stays with the dialog (Nano-X grab) */
	GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP);
	GrMapWindow(dlg);
	GrRaiseWindow(dlg);
}

static void dlg_close(void)
{
	memset(dq.s, 0, sizeof(dq.s));
	GrDestroyWindow(dlg);
	dlg = 0;
	draw_all();		/* where it was, now: the work after it takes a while */
	GrFlush();
}

static void ask_restore(void)
{
	char buf[64];
	int i;

	if (sel >= nbk || !bks[sel].parts || (!to_usb && !have_key(ask_restore)))
		return;
	dlg_new(Q_RESTORE, "Restore", "Restore");
	snprintf(buf, sizeof(buf), "Restore the backup from %s?", bks[sel].date);
	dq_line(buf);
	dq_line("Files with the same names on this laptop");
	dq_line("are replaced by the ones in the backup.");
	dq.have = dq.parts = bks[sel].parts;
	for (i = 0; i < BK_N; i++)
		dq.nbox += dq.have >> i & 1;
	if (dq.nbox == 1)		/* nothing to choose */
		dq.nbox = 0;
	dlg_show();
}

static void ask_delete(void)
{
	char buf[64];

	if (sel >= nbk || (!to_usb && !have_key(ask_delete)))
		return;
	dlg_new(Q_DELETE, "Delete", "Delete");
	snprintf(buf, sizeof(buf), "Delete the backup from %s?", bks[sel].date);
	dq_line(buf);
	if (to_usb) {
		dq_line("It is removed from the USB stick");
		dq_line("and can't be restored after this.");
	} else {
		dq_line("It leaves the list. The PC keeps it");
		dq_line("in the deleted folder of your backups.");
	}
	dlg_show();
}

/* the server has backups from when all users shared them */
static void ask_adopt(void)
{
	static int asked;
	char buf[64];

	if (asked)
		return;
	asked = 1;
	dlg_new(Q_ADOPT, "Older Backups", "Yes");
	dq.no = "Not Now";
	snprintf(buf, sizeof(buf), "The server has %d backup%s from before each", nold,
	         nold == 1 ? "" : "s");
	dq_line(buf);
	dq_line("user had their own, without a password.");
	dq_line(nold == 1 ? "Add it to yours, so that only you can see it?" :
	        "Add them to yours, so that only you can see them?");
	dlg_show();
}

/* choose: a new password for this user's backups, else the one they have */
static void ask_password(int choose, void (*then)(void))
{
	char buf[64];
	int i;

	dlg_new(choose ? Q_CHOOSE : Q_PASSWORD,
	        choose ? "Choose a Backup Password" : "Backup Password", "OK");
	if (choose) {
		dq_line("It keeps your backups on the server for you alone.");
		dq_line("The laptop remembers it: you need it again only on");
		dq_line("a new card. It can be the one you sign in with.");
	} else {
		dq_line("Your backups on the server have a password.");
		snprintf(buf, sizeof(buf), "Type the backup password of %s.", bk_me.name);
		dq_line(buf);
	}
	dq.nf = choose ? 2 : 1;
	dq.then = then;
	for (i = 0; i < dq.nf; i++) {
		dq.f[i].secret = 1;
		field_init(&dq.f[i], dq.s[i], sizeof(dq.s[0]) - 1, 0);
	}
	dlg_show();
}

static void password_ok(void)
{
	char old[sizeof(bkey)];
	void (*then)(void) = dq.then;
	int r;

	if (!dq.s[0][0] || (dq.kind == Q_CHOOSE && strcmp(dq.s[0], dq.s[1]))) {
		dq_say(!dq.s[0][0] ? "Type a password." : "The two passwords are not the same.");
		dq.foc = dq.s[0][0] != '\0';
		dq_field(0);
		if (dq.nf > 1)
			dq_field(1);
		return;
	}
	dq_say("One moment...");
	GrFlush();
	strcpy(old, bkey);
	make_key(dq.s[0], bkey);
	if (dq.kind == Q_PASSWORD) {
		r = fetch_list();
		if (r == L_PASSWORD) {
			strcpy(bkey, old);
			memset(dq.s[0], 0, sizeof(dq.s[0]));
			field_init(&dq.f[0], dq.s[0], sizeof(dq.s[0]) - 1, 0);
			dq_field(0);
			dq_say("That is not the password. Try again.");
			return;
		}
		if (r == L_FAILED) {	/* the status says why */
			strcpy(bkey, old);
			dlg_close();
			return;
		}
	}
	save_key();
	dlg_close();
	then();
}

static void dlg_done(int ok)
{
	int kind = dq.kind, parts = dq.parts;

	if (ok && kind == Q_RESTORE && !parts)
		return;
	if (ok && (kind == Q_CHOOSE || kind == Q_PASSWORD)) {
		password_ok();
		return;
	}
	dlg_close();
	if (!ok)
		return;
	if (kind == Q_RESTORE)
		restore(parts);
	else if (kind == Q_DELETE)
		delete_backup();
	else
		adopt();
}

/* ---------- input ---------- */

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

/* the button went down in a question: its boxes */
static void dlg_press(int x, int y)
{
	int i;

	for (i = 0; i < BK_N; i++)
		if (box_y(i) >= 0 && in_rect(x, y, DQ_X - 2, box_y(i) - 2, DLG_W - 2 * DQ_X, CHK_H)) {
			dq.parts ^= 1 << i;
			checkbox(dlg, DQ_X, box_y(i), dq.parts >> i & 1, part_label(i));
			dlg_buttons();
			return;
		}
	for (i = 0; i < dq.nf; i++)
		if (in_rect(x, y, DQ_FX, DQ_FLD(i), DQ_FW, 20)) {
			dq.foc = i;
			if (dq.nf > 1)
				dq_field(!i);
			field_click(&dq.f[i], x - DQ_FX - 2);
			dq_field(i);
			return;
		}
}

/* ... and up again: its buttons */
static void dlg_click(int x, int y)
{
	if (in_rect(x, y, DLG_W / 2 - 84, dq.h - 32, 80, BTN_H))
		dlg_done(1);
	else if (in_rect(x, y, DLG_W / 2 + 4, dq.h - 32, 80, BTN_H))
		dlg_done(0);
}

static void click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y;

	GrSetFocus(win);
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		select_row(sel + ((e->changebuttons & GR_BUTTON_SCROLLUP) ? -1 : 1));
		return;
	}
	if (bk_me.admin && usb_present() && y < TOP_H && (x < USB_X) == to_usb) {
		to_usb = x >= USB_X;	/* the other place */
		nbk = sel = top = 0;
		draw_top();
		load_list();
	} else if (bk_me.admin && in_rect(x, y, 14, CHK_Y - 2, WIN_W - 28, BK_N * CHK_H)) {
		want ^= 1 << (y - CHK_Y + 2) / CHK_H;
		draw_top();
	} else if (in_rect(x, y, 16, BAK_Y, BTN_W, BTN_H))
		back_up();
	else if (in_rect(x, y, 16, RES_Y, BTN_W, BTN_H))
		ask_restore();
	else if (in_rect(x, y, DEL_X, RES_Y, BTN_W, BTN_H))
		ask_delete();
	else if (in_rect(x, y, REF_X, RES_Y, BTN_W, BTN_H))
		load_list();
	else if (in_rect(x, y, 10, LIST_Y + 2, WIN_W - 20, ROWS * ROW_H)) {
		int row = top + (y - LIST_Y - 2) / ROW_H;

		if (row < nbk)
			select_row(row);
	}
}

static void key(int ch)
{
	if (dlg) {
		if (ch == MWKEY_ENTER || ch == '\n' || ch == '\r') {
			if (dq.foc < dq.nf - 1) {	/* on to the second box */
				dq_field(dq.foc++);
				dq_field(0);
				dq_field(1);
			} else
				dlg_done(1);
		} else if (ch == MWKEY_ESCAPE)
			dlg_done(0);
		else if (dq.nf > 1 && (ch == MWKEY_TAB || ch == MWKEY_UP || ch == MWKEY_DOWN)) {
			dq.foc = !dq.foc;
			dq_field(0);
			dq_field(1);
		} else if (dq.nf && field_key(&dq.f[dq.foc], ch, NULL))
			dq_field(dq.foc);
		return;
	}
	switch (ch) {
	case MWKEY_UP:       select_row(sel - 1); break;
	case MWKEY_DOWN:     select_row(sel + 1); break;
	case MWKEY_HOME:     select_row(0); break;
	case MWKEY_END:      select_row(nbk - 1); break;
	case MWKEY_ENTER: case '\n':
		ask_restore();
		break;
	case MWKEY_DELETE: case 127:
		ask_delete();
		break;
	case MWKEY_F5: case 18:	/* Ctrl+R */
		load_list();
		break;
	}
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	int fd, n;

	if (bk_whoami() < 0) {
		fprintf(stderr, "sxbackup: this user has no home folder\n");
		return 1;
	}
	if (!bk_me.admin)
		want = BK_ME;
	umask(022);
	signal(SIGPIPE, SIG_IGN);	/* a server that goes away is an error */
	load_key();
	fd = open(CONF_FILE, O_RDONLY);
	if (fd >= 0) {
		n = read(fd, server, sizeof(server) - 1);
		close(fd);
		server[n > 0 ? n : 0] = '\0';
		server[strcspn(server, " \r\n")] = '\0';
	}
	if (GrOpen() < 0) {
		fprintf(stderr, "sxbackup: can't open Nano-X\n");
		return 1;
	}
	theme_load();
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	{
		GR_SIZE w, h, b;

		GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
		font_h = h;
	}
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE, "Backup",
	                    GR_ROOT_WINDOW_ID, -1, -1, WIN_W, WIN_H, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
	               GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_WHEEL);
	GrMapWindow(win);
	GrSetFocus(win);
	strcpy(status, server[0] ? "Reading the list of backups..." : "");

	for (;;) {			/* the list once the window is up */
		GrGetNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_EXPOSURE && ev.exposure.wid == win)
			break;
		if (ev.type == GR_EVENT_TYPE_CLOSE_REQ)
			return 0;
	}
	draw_all();
	load_list();

	for (;;) {
		if (ex_on)
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else
			GrGetNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_TIMEOUT:
			expose_paint(draw_all);
			break;
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.wid == win)
				expose_add(&ev.exposure);
			else if (dlg && ev.exposure.wid == dlg)
				dlg_draw();
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			if (!dlg)
				click(&ev.button);
			else if (ev.button.wid == dlg)
				dlg_press(ev.button.x, ev.button.y);
			break;
		case GR_EVENT_TYPE_BUTTON_UP:
			if (dlg && ev.button.wid == dlg)
				dlg_click(ev.button.x, ev.button.y);
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			key(ev.keystroke.ch);
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			GrClose();
			return 0;
		}
	}
}
