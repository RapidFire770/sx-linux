/*
 * sxbackup - Backup: save the laptop's settings and files on the store
 * server (tools/store-server.py on a PC), and put them back.
 *
 * Back Up Now sends one tar file over the network (HTTP PUT, chunked, so
 * it is made as it goes and needs no space on the laptop). It holds:
 *
 *   Settings     /etc, /bootopts and the home folder /root
 *   Files        everything on the data partition /data (your files and
 *                the programs installed from the Store), but not the Trash
 *
 * The server keeps it as backups/<YYMMDD-HHMM>.tar in its folder and lists
 * them in backups.txt. Restore downloads the chosen one and writes each
 * file back where it came from, replacing what is there; files that are
 * not in the backup are left alone. Restart afterwards so every program
 * reads the restored settings.
 *
 * The server is the Store's (/etc/sxstore.conf, set with Server... in the
 * Store).
 *
 * Or the same tar file goes on a USB stick (the choice at the top), as
 * sxbackup/MMDDHHMM.tar: the stick is FAT and ELKS writes 8.3 names only,
 * so the year is in the file's date, which the list shows. Backup mounts
 * the stick itself (sxusb.h) and unmounts it again when done if it wasn't
 * mounted before, so the stick can be pulled out right after.
 *
 * Delete... removes the chosen backup (asks first). On the server it is
 * moved to backups/deleted/ (DELETE /backups/<name>.tar), so a slip can be
 * undone on the PC; on the USB stick the file is removed.
 *
 * Keys: Up/Down choose a backup, Enter restores it and Delete deletes it
 * (both ask first), Ctrl+R (or F5) reads the list again.
 *
 * SX-Linux (#ifdef SXLINUX): there is no /bootopts, so Settings is /etc,
 * /root and the users' homes in /home (with each file's owner, and the
 * links to homes on /data), and the USB stick choice is only there with the USB chip
 * (usb_present()). /etc
 * also holds the start-up scripts, which come with the system (a System
 * Update replaces them): they are not backed up or restored, so an older
 * backup can't undo an update.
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
#include <sys/types.h>
#include <sys/stat.h>
#include <utime.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#ifndef ELKS
#include <netdb.h>
#endif
#include "nano-X.h"

#define CONF_FILE	"/etc/sxstore.conf"	/* the Store's server */
#define PID_ENV		"SXDESK_PID"

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define C_NAVY		GR_RGB(0, 0, 128)

#define WIN_W		440
#define WIN_H		322
#define BTN_W		110
#define BTN_H		24
#define TOP_H		24
#define CHK_Y		54		/* the two check boxes */
#define CHK_H		20
#define BAK_Y		(CHK_Y + 2 * CHK_H + 6)
#define LIST_LBL	(BAK_Y + BTN_H + 14)
#define LIST_Y		(LIST_LBL + 18)
#define ROW_H		18
#define ROWS		6
#define LIST_H		(ROWS * ROW_H + 4)
#define RES_Y		(LIST_Y + LIST_H + 6)
#define STAT_Y		(WIN_H - 18)
#define DEL_X		(16 + BTN_W + 8)	/* Delete... and Refresh, after Restore... */
#define REF_X		(DEL_X + BTN_W + 8)

#define PATHLEN		128
#define MAXBK		24

struct bk {
	char name[26];
	char kb[8];
	char date[18];
	long t;			/* USB: the file's date, for newest first */
};

static GR_WINDOW_ID win, dlg;
static GR_GC_ID gc;
static int font_h = 13;
static char server[48];
static char status[80];
static int want_set = 1, want_data = 1;
static int to_usb;			/* where to: 0 the server, 1 a USB stick */
static struct bk bks[MAXBK];
static int nbk, sel, top;

#include "sxpaint.h"
#include "sxnet.h"
#include "sxusb.h"
#include "sxradio.h"
#include "sxtheme.h"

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

static void checkbox(int x, int y, int on, const char *label)
{
	fill(win, C_WHITE, x + 2, y + 2, 9, 9);
	sunken(win, x, y, 13, 13);
	if (on) {
		int i;

		for (i = 0; i < 3; i++) {	/* a tick */
			line(win, C_BLACK, x + 3, y + 5 + i, x + 5, y + 7 + i);
			line(win, C_BLACK, x + 5, y + 7 + i, x + 9, y + 3 + i);
		}
	}
	text(win, C_BLACK, x + 20, y + (13 - font_h) / 2, label);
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
	strncpy(status, s, sizeof(status) - 1);
	status[sizeof(status) - 1] = '\0';
	draw_status();
	GrFlush();
}

static void draw_top(void)
{
	char buf[80];

	fill(win, C_FACE, 0, 0, WIN_W, LIST_Y);
	if (server[0])
		snprintf(buf, sizeof(buf), "Server %.30s", server);
	else
		strcpy(buf, "Server (none set yet)");
#ifdef SXLINUX
	if (!usb_present())	/* no USB chip: the server is the only place */
		text(win, C_BLACK, 8, (TOP_H - font_h) / 2 + 2, buf);
	else
#endif
	{
		sx_radio(win, gc, 8, (TOP_H - 12) / 2 + 2, !to_usb);
		text(win, C_BLACK, 26, (TOP_H - font_h) / 2 + 2, buf);
		sx_radio(win, gc, USB_X, (TOP_H - 12) / 2 + 2, to_usb);
		text(win, C_BLACK, USB_X + 18, (TOP_H - font_h) / 2 + 2, "USB stick");
	}
	line(win, C_DKGRAY, 4, TOP_H + 2, WIN_W - 5, TOP_H + 2);
	line(win, C_WHITE, 4, TOP_H + 3, WIN_W - 5, TOP_H + 3);
	text(win, C_BLACK, 8, TOP_H + 10, to_usb ? "Back up to the USB stick:" :
	     "Back up to the server:");
#ifdef SXLINUX
	checkbox(16, CHK_Y, want_set, "Settings (/etc) and the home folders (/root, /home)");
#else
	checkbox(16, CHK_Y, want_set, "Settings (/etc, /bootopts) and the home folder (/root)");
#endif
	checkbox(16, CHK_Y + CHK_H, want_data, "Files on the data partition (/data), not the Trash");
	button(win, 16, BAK_Y, BTN_W, "Back Up Now", (to_usb || server[0]) && (want_set || want_data));
	text(win, C_BLACK, 8, LIST_LBL, to_usb ? "Backups on the USB stick:" :
	     "Backups on the server:");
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
	fg = i == sel ? C_SELTEXT : C_BLACK;
	text(win, fg, 16, y + (ROW_H - font_h) / 2, bks[i].date);
	text(win, fg, 170, y + (ROW_H - font_h) / 2, bks[i].name);
	text(win, fg, WIN_W - 90, y + (ROW_H - font_h) / 2, bks[i].kb);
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
	button(win, 16, RES_Y, BTN_W, "Restore...", sel < nbk);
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

/* ---------- the list of backups ---------- */

static char *field(char *s, char *out, int max)
{
	int n = strcspn(s, "|\r\n");

	if (n >= max)
		n = max - 1;
	memcpy(out, s, n);
	out[n] = '\0';
	s += strcspn(s, "|\r\n");
	return *s == '|' ? s + 1 : s;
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

static void load_usb_list(void)
{
	char path[PATHLEN];
	struct stat st;
	struct tm *tm;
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
		memcpy(b.name, e->d_name, n - 4);
		b.name[n - 4] = '\0';
		snprintf(b.kb, sizeof(b.kb), "%ld KB", (long)((st.st_size + 1023) / 1024));
		b.t = st.st_mtime;
		tm = localtime(&st.st_mtime);
		strftime(b.date, sizeof(b.date), "%Y-%m-%d %H:%M", tm);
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

static void load_list(void)
{
	static char buf[1536];
	char req[128], *p, *e;
	int fd, n, len;

	nbk = 0;
	sel = top = 0;
	if (to_usb) {
		load_usb_list();
		draw_all();
		return;
	}
	if (!server[0]) {
		strcpy(status, "No server yet: set it with Server... in the Store");
		draw_all();
		return;
	}
	set_status("Reading the list of backups...");
	fd = open_server();
	if (fd < 0) {
		draw_all();
		return;
	}
	snprintf(req, sizeof(req), "GET /backups.txt HTTP/1.0\r\nHost: %s\r\n\r\n", host);
	len = -1;
	if (write_all(fd, req, strlen(req)) == 0)
		len = read_reply(fd, buf, sizeof(buf));
	while (len >= 0 && len < (int)sizeof(buf) - 1 &&
	       (n = read(fd, buf + len, sizeof(buf) - 1 - len)) > 0)
		len += n;
	close(fd);
	if (len < 0) {
		draw_all();
		return;
	}
	buf[len] = '\0';
	for (p = buf; *p && nbk < MAXBK; p = e) {
		struct bk *b = &bks[nbk];
		char kb[8];

		e = strchr(p, '\n');
		e = e ? e + 1 : p + strlen(p);
		p = field(p, b->name, sizeof(b->name));
		p = field(p, kb, sizeof(kb));
		field(p, b->date, sizeof(b->date));
		if (!b->name[0])
			continue;
		snprintf(b->kb, sizeof(b->kb), "%s KB", kb);
		nbk++;
	}
	if (nbk)
		snprintf(status, sizeof(status), "%d backup%s on the server", nbk,
		         nbk == 1 ? "" : "s");
	else
		strcpy(status, "No backups on the server yet");
	draw_all();
}

/* ---------- backing up: a tar file, sent as it is made ---------- */

static int sock;			/* the server, or the file on the stick */
static char obuf[1024];
static int olen;
static long sent, next_show;
static int nfiles, nskipped, net_err;

static void flush_chunk(void)
{
	char head[8];

	if (olen == 0 || net_err)
		return;
	if (to_usb) {			/* a plain file */
		if (write_all(sock, obuf, olen) < 0)
			net_err = 1;
		olen = 0;
		return;
	}
	snprintf(head, sizeof(head), "%x\r\n", olen);
	if (write_all(sock, head, strlen(head)) < 0 || write_all(sock, obuf, olen) < 0 ||
	    write_all(sock, "\r\n", 2) < 0)
		net_err = 1;
	olen = 0;
}

static void out(const char *p, int n)
{
	int k;

	sent += n;
	while (n > 0) {
		k = sizeof(obuf) - olen;
		if (k > n)
			k = n;
		memcpy(obuf + olen, p, k);
		olen += k;
		p += k;
		n -= k;
		if (olen == sizeof(obuf))
			flush_chunk();
	}
	if (sent >= next_show) {
		char msg[64];

		snprintf(msg, sizeof(msg), "Backing up... %ld KB, %d files", sent / 1024, nfiles);
		set_status(msg);
		next_show = sent + 16384;
	}
}

static void octal(char *p, int width, unsigned long v)
{
	p[--width] = '\0';
	while (width-- > 0) {
		p[width] = '0' + (v & 7);
		v >>= 3;
	}
}

#ifdef SXLINUX
static const char *tar_link;	/* tar_header: a link to this */
#endif

/* a ustar header for path (without the leading /) */
static int tar_header(const char *path, struct stat *st, int dir)
{
	char h[512];
	unsigned int sum = 0;
	int len = strlen(path), i, cut = 0;

	memset(h, 0, sizeof(h));
	if (len > 99) {			/* the start goes in the prefix field */
		for (i = len - 1; i > 0; i--)
			if (path[i] == '/' && len - i - 1 <= 99 && i <= 155) {
				cut = i;
				break;
			}
		if (!cut)
			return -1;
		memcpy(h + 345, path, cut);
		strcpy(h, path + cut + 1);
	} else
		strcpy(h, path);
	octal(h + 100, 8, st->st_mode & 07777);
#ifdef SXLINUX			/* a user's files stay theirs */
	octal(h + 108, 8, st->st_uid);
	octal(h + 116, 8, st->st_gid);
#else
	octal(h + 108, 8, 0);
	octal(h + 116, 8, 0);
#endif
	octal(h + 124, 12, dir ? 0L : (unsigned long)st->st_size);
	octal(h + 136, 12, (unsigned long)st->st_mtime);
	h[156] = dir ? '5' : '0';
#ifdef SXLINUX
	if (tar_link) {
		h[156] = '2';
		octal(h + 124, 12, 0L);
		strncpy(h + 157, tar_link, 100);
	}
#endif
	memcpy(h + 257, "ustar", 6);
	memcpy(h + 263, "00", 2);
	strcpy(h + 265, "root");
	strcpy(h + 297, "root");
	memset(h + 148, ' ', 8);
	for (i = 0; i < 512; i++)
		sum += (unsigned char)h[i];
	octal(h + 148, 7, sum);
	out(h, 512);
	return 0;
}

static void add_file(const char *path, struct stat *st)
{
	char buf[512];
	long left = st->st_size;
	int fd = open(path, O_RDONLY), n;

	if (fd < 0) {
		nskipped++;
		return;
	}
	if (tar_header(path + 1, st, 0) < 0) {
		close(fd);
		nskipped++;
		return;
	}
	while (left > 0 && !net_err) {
		n = read(fd, buf, sizeof(buf));
		if (n <= 0)		/* shorter than it said: fill with zeros */
			n = 0;
		if (n < (int)sizeof(buf))
			memset(buf + n, 0, sizeof(buf) - n);
		out(buf, 512);		/* whole blocks: the padding comes too */
		left -= 512;
	}
	close(fd);
	nfiles++;
}

#ifdef SXLINUX
/* the system's own files in /etc: a System Update brings them */
static int system_file(const char *path)
{
	return !strcmp(path, "/etc/init.d") || !strncmp(path, "/etc/init.d/", 12) ||
	       !strcmp(path, "/etc/inittab") || !strcmp(path, "/etc/profile") ||
	       !strcmp(path, "/etc/sxsys.ver") || !strcmp(path, "/etc/sx-version");
}
#endif

static int skip_path(const char *path)
{
#ifdef SXLINUX
	if (system_file(path))
		return 1;
#endif
	return !strcmp(path, "/data/trash") || !strcmp(path, "/data/store.tar") ||
	       !strcmp(path, "/etc/mtab");
}

static void walk(char *path)
{
	struct stat st;
	DIR *d;
	struct dirent *e;
	int len;

	if (net_err || skip_path(path) || lstat(path, &st) < 0)
		return;
	if (S_ISREG(st.st_mode)) {
		add_file(path, &st);
		return;
	}
#ifdef SXLINUX
	/* a link: /home/NAME to a home on /data */
	if (S_ISLNK(st.st_mode) && !strncmp(path, "/home/", 6)) {
		char to[100];
		int n = readlink(path, to, sizeof(to) - 1);

		if (n > 0) {
			to[n] = '\0';
			tar_link = to;
			if (tar_header(path + 1, &st, 0) == 0)
				nfiles++;
			tar_link = NULL;
		}
		return;
	}
#endif
	if (!S_ISDIR(st.st_mode))
		return;			/* devices, other links: not needed */
	len = strlen(path);
	if (len + 2 < PATHLEN) {
		path[len] = '/';
		path[len + 1] = '\0';
		tar_header(path + 1, &st, 1);
		path[len] = '\0';
	}
	d = opendir(path);
	if (!d) {
		nskipped++;
		return;
	}
	while (!net_err && (e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		if (len + 1 + (int)strlen(e->d_name) >= PATHLEN) {
			nskipped++;
			continue;
		}
		path[len] = '/';
		strcpy(path + len + 1, e->d_name);
		walk(path);
		path[len] = '\0';
	}
	closedir(d);
}

static int has_data(void)
{
	struct stat r, d;

	return stat("/", &r) == 0 && stat("/data", &d) == 0 && d.st_dev != r.st_dev;
}

static char usb_file[PATHLEN];

/* the backup's file on the stick, never over an older one; -1 if not */
static int usb_create(const struct tm *tm)
{
	char name[16];
	int fd;

	mkdir(USB_BAK, 0755);
	strftime(name, sizeof(name), "%m%d%H%M", tm);
	snprintf(usb_file, sizeof(usb_file), "%s/%s.tar", USB_BAK, name);
	fd = open(usb_file, O_WRONLY | O_CREAT | O_EXCL, 0644);
	if (fd < 0)
		set_status(errno == EEXIST ? "There is a backup from this minute already" :
		           "Can't write on the USB stick");
	return fd;
}

static void back_up(void)
{
	char req[160], name[16], path[PATHLEN], reply[256];
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	int n;

	if ((!to_usb && !server[0]) || (!want_set && !want_data))
		return;
	if (to_usb) {
		if (usb_open() < 0)
			return;
		sock = usb_create(tm);
		if (sock < 0) {
			usb_close();
			return;
		}
		net_err = 0;
	} else {
		strftime(name, sizeof(name), "%y%m%d-%H%M", tm);
		sock = open_server();
		if (sock < 0)
			return;
		snprintf(req, sizeof(req), "PUT /backup/%s.tar HTTP/1.1\r\nHost: %s\r\n"
		         "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n", name, host);
		net_err = write_all(sock, req, strlen(req)) < 0;
	}
	olen = 0;
	sent = next_show = 0;
	nfiles = nskipped = 0;
	if (want_set) {
		strcpy(path, "/etc");
		walk(path);
		strcpy(path, "/bootopts");
		walk(path);
		strcpy(path, "/root");
		walk(path);
#ifdef SXLINUX
		strcpy(path, "/home");
		walk(path);
#endif
	}
	if (want_data && has_data()) {
		strcpy(path, "/data");
		walk(path);
	}
	{
		static const char zero[512];

		out(zero, 512);		/* the end of a tar file: two zero blocks */
		out(zero, 512);
	}
	flush_chunk();
	if (to_usb) {
		if (close(sock) < 0)
			net_err = 1;
		if (net_err) {		/* the stick is full: no half backup */
			unlink(usb_file);
			usb_close();
			set_status("The USB stick is full (or was pulled out): not backed up");
			return;
		}
		usb_close();
		load_list();
		snprintf(status, sizeof(status), "Backed up %d files (%ld KB)%s%s", nfiles,
		         sent / 1024, nskipped ? ", some unread" : "",
		         usb_mounted() ? "" : ". The stick can come out.");
		draw_status();
		return;
	}
	if (!net_err && write_all(sock, "0\r\n\r\n", 5) < 0)
		net_err = 1;
	n = net_err ? -1 : read_reply(sock, reply, sizeof(reply));
	close(sock);
	if (net_err) {
		set_status("The connection to the server broke off: not backed up");
		return;
	}
	if (n < 0)
		return;			/* read_reply said why */
	load_list();
	snprintf(status, sizeof(status), "Backed up %d files (%ld KB)%s", nfiles, sent / 1024,
	         nskipped ? ", some couldn't be read" : "");
	draw_status();
}

/* ---------- restoring ---------- */

static int rfd;
static char rbuf[512];
static int rlen, rpos;

/* the next n bytes of the download into p (p NULL: skip them); 0 if all came */
static int get(char *p, long n)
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
		}
		k = rlen - rpos;
		if (k > n)
			k = n;
		if (p) {
			memcpy(p, rbuf + rpos, k);
			p += k;
		}
		rpos += k;
		n -= k;
	}
	return 0;
}

static unsigned long unoctal(const char *p, int n)
{
	unsigned long v = 0;
	int i = 0;

	while (i < n && p[i] == ' ')
		i++;
	for (; i < n && p[i] >= '0' && p[i] <= '7'; i++)
		v = (v << 3) | (p[i] - '0');
	return v;
}

static int fieldlen(const char *p, int max)
{
	int n = 0;

	while (n < max && p[n])
		n++;
	return n;
}

/* only what Backup saves goes back, and never outside it */
static int allowed(const char *path)
{
	if (strstr(path, ".."))
		return 0;
#ifdef SXLINUX
	if (system_file(path))
		return 0;
#endif
#ifdef SXLINUX
	if (!strncmp(path, "/home/", 6) || !strcmp(path, "/home"))
		return 1;
#endif
	return !strncmp(path, "/etc/", 5) || !strcmp(path, "/bootopts") ||
	       !strncmp(path, "/root/", 6) || !strcmp(path, "/root") ||
	       !strncmp(path, "/data/", 6) || !strcmp(path, "/data") ||
	       !strcmp(path, "/etc");
}

static void make_parents(char *path)
{
	char *s;

	for (s = path + 1; (s = strchr(s, '/')) != NULL; s++) {
		*s = '\0';
		mkdir(path, 0755);
		*s = '/';
	}
}

static void restore(void)
{
	char req[128], h[512], path[PATHLEN + 2], buf[512], msg[80];
	long size;
	int fd, n, files = 0, bad = 0, mode, plen;
	struct utimbuf ut;
	char *pid;

	if (sel >= nbk)
		return;
	if (to_usb) {
		if (usb_open() < 0)
			return;
		snprintf(path, sizeof(path), "%s/%s.tar", USB_BAK, bks[sel].name);
		rfd = open(path, O_RDONLY);
		if (rfd < 0) {
			usb_close();
			set_status("That backup isn't on the USB stick any more");
			return;
		}
		n = 0;
	} else {
		rfd = open_server();
		if (rfd < 0)
			return;
		snprintf(req, sizeof(req), "GET /backups/%s.tar HTTP/1.0\r\nHost: %s\r\n\r\n",
		         bks[sel].name, host);
		if (write_all(rfd, req, strlen(req)) < 0) {
			close(rfd);
			set_status("The server closed the connection");
			return;
		}
		n = read_reply(rfd, rbuf, sizeof(rbuf));
		if (n < 0) {
			close(rfd);
			return;
		}
	}
	rlen = n;
	rpos = 0;
	set_status("Restoring...");
	for (;;) {
		if (get(h, 512) < 0) {
			bad = -1;
			break;
		}
		if (!h[0])
			break;			/* the end */
		size = (long)unoctal(h + 124, 12);
		mode = (int)unoctal(h + 100, 8) & 07777;
		path[0] = '/';
		plen = 1;
		if (h[345] && !memcmp(h + 257, "ustar", 5)) {
			n = fieldlen(h + 345, 155);
			memcpy(path + 1, h + 345, n);
			path[1 + n] = '/';
			plen = n + 2;
		}
		n = fieldlen(h, 100);
		if (plen + n >= PATHLEN) {
			get(NULL, (size + 511) & ~511L);
			bad++;
			continue;
		}
		memcpy(path + plen, h, n);
		path[plen + n] = '\0';
		n = strlen(path);
		if (n > 1 && path[n - 1] == '/')
			path[--n] = '\0';
		if (!allowed(path)) {
			get(NULL, (size + 511) & ~511L);
			bad++;
			continue;
		}
		if (h[156] == '5') {
			make_parents(path);
			mkdir(path, mode ? mode : 0755);
#ifdef SXLINUX
			if (chown(path, unoctal(h + 108, 8), unoctal(h + 116, 8)) < 0)
				;	/* FAT: every file is the mount's */
#endif
			continue;
		}
#ifdef SXLINUX
		if (h[156] == '2') {	/* a home's link to /data */
			char to[101];

			memcpy(to, h + 157, 100);
			to[100] = '\0';
			make_parents(path);
			unlink(path);
			if (symlink(to, path) < 0)
				bad++;
			continue;
		}
#endif
		if (h[156] != '0' && h[156] != '\0') {
			get(NULL, (size + 511) & ~511L);
			continue;
		}
		make_parents(path);
		fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode ? mode : 0644);
		if (fd < 0)
			bad++;
		while (size > 0) {
			if (get(buf, 512) < 0) {
				bad = -1;
				break;
			}
			n = size < 512 ? (int)size : 512;
			if (fd >= 0 && write(fd, buf, n) != n) {
				close(fd);
				fd = -1;
				bad++;
			}
			size -= 512;
		}
		if (fd >= 0) {
#ifdef SXLINUX
			if (fchown(fd, unoctal(h + 108, 8), unoctal(h + 116, 8)) < 0)
				;	/* FAT: every file is the mount's */
#endif
			close(fd);
			/* keep the date the file had when it was backed up */
			ut.actime = ut.modtime = (time_t)unoctal(h + 136, 12);
			utime(path, &ut);
		}
		if (bad < 0)
			break;
		files++;
		if ((files & 15) == 0) {
			snprintf(msg, sizeof(msg), "Restoring... %d files", files);
			set_status(msg);
		}
	}
	close(rfd);
	if (to_usb)
		usb_close();
	sync();
	/* the desktop reads its settings again */
	pid = getenv(PID_ENV);
	if (pid && atoi(pid) > 1)
		kill(atoi(pid), SIGUSR1);
	if (bad < 0)
		snprintf(status, sizeof(status), "The %s broke off after %d files",
		         to_usb ? "backup file" : "download", files);
	else
		snprintf(status, sizeof(status), "Restored %d files%s. Restart to use them.", files,
		         bad ? " (some couldn't be written)" : "");
	draw_status();
}

/* ---------- deleting a backup ---------- */

static void delete_backup(void)
{
	static char buf[512];		/* the reply's headers must fit */
	char req[128], msg[80];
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
		fd = open_server();
		if (fd < 0)
			return;
		snprintf(req, sizeof(req), "DELETE /backups/%s.tar HTTP/1.0\r\nHost: %s\r\n\r\n",
		         bks[sel].name, host);
		ok = write_all(fd, req, strlen(req)) == 0 && read_reply(fd, buf, sizeof(buf)) >= 0;
		close(fd);
		if (!ok)
			return;		/* the status says why */
	}
	snprintf(msg, sizeof(msg), "Deleted the backup from %s", bks[sel].date);
	load_list();
	set_status(msg);
}

/* ---------- the restore and delete questions ---------- */

#define DLG_W		360
#define DLG_H		124

static int dlg_del;			/* the dialog asks about Delete, not Restore */

static void dlg_draw(void)
{
	char buf[64];
	const char *what = dlg_del ? "Delete" : "Restore";

	fill(dlg, C_FACE, 0, 0, DLG_W, DLG_H);
	raised(dlg, 0, 0, DLG_W, DLG_H);
	fill(dlg, C_CAP, 3, 3, DLG_W - 6, 18);
	text(dlg, C_CAPTEXT, 8, 3 + (18 - font_h) / 2, what);
	snprintf(buf, sizeof(buf), "%s the backup from %s?", what, sel < nbk ? bks[sel].date : "");
	text(dlg, C_BLACK, 12, 30, buf);
	if (dlg_del && to_usb) {
		text(dlg, C_BLACK, 12, 30 + font_h + 2, "It is removed from the USB stick");
		text(dlg, C_BLACK, 12, 30 + 2 * (font_h + 2), "and can't be restored after this.");
	} else if (dlg_del) {
		text(dlg, C_BLACK, 12, 30 + font_h + 2, "It leaves the list. The server keeps it");
		text(dlg, C_BLACK, 12, 30 + 2 * (font_h + 2), "in its backups/deleted folder.");
	} else {
		text(dlg, C_BLACK, 12, 30 + font_h + 2, "Files with the same names on this laptop");
		text(dlg, C_BLACK, 12, 30 + 2 * (font_h + 2), "are replaced by the ones in the backup.");
	}
	button(dlg, DLG_W / 2 - 84, DLG_H - 32, 80, what, 1);
	button(dlg, DLG_W / 2 + 4, DLG_H - 32, 80, "Cancel", 1);
}

static void dlg_open(int del)
{
	if (sel >= nbk)
		return;
	dlg_del = del;
	dlg = GrNewWindow(win, (WIN_W - DLG_W) / 2, (WIN_H - DLG_H) / 2, DLG_W, DLG_H,
	                  0, C_FACE, 0);
	/* BUTTON_UP too, so the click stays with the dialog (Nano-X grab) */
	GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP);
	GrMapWindow(dlg);
	GrRaiseWindow(dlg);
}

static void dlg_done(int ok)
{
	GrDestroyWindow(dlg);
	dlg = 0;
	if (ok) {		/* paint where it was now: a restore takes a while */
		draw_all();
		GrFlush();
	}
	if (ok && dlg_del)
		delete_backup();
	else if (ok)
		restore();
}

static void dlg_click(int x, int y)
{
	if (y < DLG_H - 32 || y >= DLG_H - 32 + BTN_H)
		return;
	if (x >= DLG_W / 2 - 84 && x < DLG_W / 2 - 4)
		dlg_done(1);
	else if (x >= DLG_W / 2 + 4 && x < DLG_W / 2 + 84)
		dlg_done(0);
}

/* ---------- input ---------- */

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y;

	GrSetFocus(win);
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		select_row(sel + ((e->changebuttons & GR_BUTTON_SCROLLUP) ? -1 : 1));
		return;
	}
#ifdef SXLINUX
	if (usb_present() && y < TOP_H && (x < USB_X) == to_usb) {
#else
	if (y < TOP_H && (x < USB_X) == to_usb) {
#endif	/* the other place */
		to_usb = x >= USB_X;
		draw_top();
		load_list();
	} else if (in_rect(x, y, 14, CHK_Y - 2, WIN_W - 28, CHK_H)) {
		want_set = !want_set;
		draw_top();
	} else if (in_rect(x, y, 14, CHK_Y + CHK_H - 2, WIN_W - 28, CHK_H)) {
		want_data = !want_data;
		draw_top();
	} else if (in_rect(x, y, 16, BAK_Y, BTN_W, BTN_H))
		back_up();
	else if (in_rect(x, y, 16, RES_Y, BTN_W, BTN_H))
		dlg_open(0);
	else if (in_rect(x, y, DEL_X, RES_Y, BTN_W, BTN_H))
		dlg_open(1);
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
		if (ch == MWKEY_ENTER || ch == '\n' || ch == '\r')
			dlg_done(1);
		else if (ch == MWKEY_ESCAPE)
			dlg_done(0);
		return;
	}
	switch (ch) {
	case MWKEY_UP:       select_row(sel - 1); break;
	case MWKEY_DOWN:     select_row(sel + 1); break;
	case MWKEY_HOME:     select_row(0); break;
	case MWKEY_END:      select_row(nbk - 1); break;
	case MWKEY_ENTER: case '\n':
		dlg_open(0);
		break;
	case MWKEY_DELETE: case 127:
		dlg_open(1);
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
