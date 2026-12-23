/*
 * sxstore - Store: install programs from a store server on the network.
 *
 * The server is tools/store-server.py on a PC on the LAN. It serves
 * index.txt (one line per package: id|version|name|KB|file|about|category)
 * and the package files. The Store lists the packages by category
 * (sxcat.h), with a heading row for each, and what is installed; Install /
 * Update / Remove run sxpkg, which puts programs on the data partition
 * (/data) and in the Start menu under the same category.
 *
 * The server's address (host:port) is kept in /etc/sxstore.conf; Server...
 * changes it.
 *
 * The System Update replaces the kernel too (on the protected-mode image),
 * so the Store warns first and asks the user to back up (warn_open).
 *
 * Update All updates every installed program that has a newer version
 * (the System Update last, after its warning).
 *
 * The window can be maximized or resized; the list takes the height left
 * and has a scroll bar (sxscroll.h) for mice without a wheel.
 *
 * Keys: Up/Down choose, Enter installs or updates, Delete removes,
 * Ctrl+U updates all, Ctrl+R (or F5) reads the list again.
 *
 * SX-Linux (#ifdef SXLINUX): downloads go to /var on the root, so the
 * System Update works without a data partition (sxpkg says so when a
 * program package needs one), and the System Update always carries the
 * kernel.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#ifndef ELKS
#include <netdb.h>
#endif
#include "nano-X.h"
#include "fileicons.h"
#include "sxcat.h"

#ifndef BINDIR
#ifdef SXLINUX
#define BINDIR		"/usr/bin/"
#else
#define BINDIR		"/bin/"
#endif
#endif
#ifndef DATA
#define DATA		"/data"
#endif

#define CONF_FILE	"/etc/sxstore.conf"
#ifdef SXLINUX
#define DOWNLOAD	"/var/store.tar"
#else
#define DOWNLOAD	DATA "/store.tar"
#endif
#define LOG_FILE	"/tmp/sxstore.log"
#ifndef SYS_VER
#define SYS_VER		"/etc/sxsys.ver"	/* the system's version (sxpkg) */
#endif

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define C_NAVY		GR_RGB(0, 0, 128)

/*
 * The window starts 480 x 320 and can be maximized or resized: the list
 * takes whatever height is left (rows), the columns keep to the right.
 */
#define START_W		480
#define START_H		320
#define TOP_H		30
#define LIST_Y		TOP_H
#define ROW_H		18
#define HEAD_H		16
#define BELOW_H		104		/* about text, buttons, status bar */
#define LIST_H		(HEAD_H + 4 + rows * ROW_H)
#define ROWS_Y		(LIST_Y + 2 + HEAD_H)	/* the first row */
#define ABOUT_Y		(LIST_Y + LIST_H + 4)
#define BTN_Y		(ABOUT_Y + 36)
#define BTN_W		80
#define BTN_H		24
#define STAT_Y		(win_h - 18)

#define MAXPKG		32

struct pkg {
	char id[9];
	char ver[12];
	char name[24];
	char file[13];
	char about[64];
	char inst[12];		/* installed version, "" if not */
	unsigned char installed;
	char cat;
	char hdr;		/* a category heading row, not a package */
	int kb;
};

static struct pkg pkgs[MAXPKG + NCAT];	/* packages and headings */
static int npkgs, sel, top;
static int win_w = START_W, win_h = START_H, rows = 9;
static char server[48];
static char status[80];

static GR_WINDOW_ID win, dlg;
static GR_GC_ID gc, gcb;
#include "sxtheme.h"
#include "sxfield.h"
#include "sxpaint.h"
#ifdef SXLINUX
#define running_pm()	1	/* the System Update's kernel always fits */
#else
#include "sxcpu.h"
#endif
static int font_h = 13;

/* double-click */
static GR_TIMEOUT last_time;
static int last_row = -1;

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

#define art_index(ch)	lut[(ch) & 0x7f]

static void draw_art(int x, int y, const char *art)
{
	GR_BITMAP bits[16];
	int c, i, px, py, any;

	for (c = 0; c < 16; c++) {
		memset(bits, 0, sizeof(bits));
		any = 0;
		for (py = 0, i = 0; py < 16; py++)
			for (px = 0; px < 16; px++, i++)
				if (art_index(art[i]) == c) {
					bits[py] |= 0x8000 >> px;
					any = 1;
				}
		if (!any)
			continue;
		GrSetGCForeground(gcb, art_cols[c]);
		GrBitmap(win, gcb, x, y, 16, 16, bits);
	}
}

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

#include "sxnet.h"
#include "sxscroll.h"

static void set_status(const char *s);

/*
 * GET path from the server into a file (out >= 0) or into buf (max bytes).
 * Returns the bytes of the body, or -1 (status says why).
 */
static long http_get(const char *path, int out, char *buf, int max)
{
	static char hbuf[512];
	char host[40], msg[64];
	char *colon, *p;
	int port = 80, fd, n, len = 0, hlen;
	long got = 0, next = 0;

	strncpy(host, server, sizeof(host) - 1);
	host[sizeof(host) - 1] = '\0';
	colon = strchr(host, ':');
	if (colon) {
		*colon = '\0';
		port = atoi(colon + 1);
	}
	fd = net_connect(host, port);
	if (fd < 0) {
		snprintf(msg, sizeof(msg), "Can't reach the store at %s", server);
		set_status(msg);
		return -1;
	}
	snprintf(hbuf, sizeof(hbuf), "GET /%s HTTP/1.0\r\nHost: %s\r\n"
	         "User-Agent: sxstore\r\nConnection: close\r\n\r\n", path, host);
	if (write(fd, hbuf, strlen(hbuf)) < 0) {
		close(fd);
		set_status("The store closed the connection");
		return -1;
	}
	/* headers */
	while (len < (int)sizeof(hbuf) - 1 && (n = read(fd, hbuf + len, sizeof(hbuf) - 1 - len)) > 0) {
		len += n;
		hbuf[len] = '\0';
		if (strstr(hbuf, "\r\n\r\n") || strstr(hbuf, "\n\n"))
			break;
	}
	hbuf[len] = '\0';
	p = strstr(hbuf, "\r\n\r\n");
	hlen = p ? (int)(p - hbuf) + 4 : (p = strstr(hbuf, "\n\n")) ? (int)(p - hbuf) + 2 : -1;
	if (strncmp(hbuf, "HTTP/", 5) || hlen < 0) {
		close(fd);
		set_status("The store sent something unexpected");
		return -1;
	}
	p = strchr(hbuf, ' ');
	if (!p || atoi(p + 1) != 200) {
		close(fd);
		snprintf(msg, sizeof(msg), "The store says %.30s", p ? p + 1 : "?");
		if ((p = strchr(msg, '\r')) != NULL)
			*p = '\0';
		set_status(msg);
		return -1;
	}
	/* the body: what came with the headers, then the rest */
	n = len - hlen;
	memmove(hbuf, hbuf + hlen, n);
	do {
		if (n <= 0)
			continue;
		if (out >= 0) {
			if (write(out, hbuf, n) != n) {
				close(fd);
				set_status("Can't write the download (is /data full?)");
				return -1;
			}
		} else {
			if (got + n > max - 1)
				n = max - 1 - got;
			memcpy(buf + got, hbuf, n);
		}
		got += n;
		if (out >= 0 && got >= next) {
			snprintf(msg, sizeof(msg), "Downloading... %ld KB", got / 1024);
			set_status(msg);
			next = got + 8192;
		}
		if (out < 0 && got >= max - 1)
			break;
	} while ((n = read(fd, hbuf, sizeof(hbuf))) > 0);
	close(fd);
	if (out < 0)
		buf[got] = '\0';
	return got;
}

/* ---------- packages ---------- */

static void installed_version(struct pkg *p)
{
	char path[40], text[256], *v, *e;
	int fd, n, sys = !strcmp(p->id, "system");

	p->installed = 0;
	p->inst[0] = '\0';
	if (sys)		/* the System Update: what the card has now */
		strcpy(path, SYS_VER);
	else
		snprintf(path, sizeof(path), DATA "/apps/%s.app", p->id);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return;
	n = read(fd, text, sizeof(text) - 1);
	close(fd);
	text[n > 0 ? n : 0] = '\0';
	p->installed = 1;
	if (sys) {			/* SYS_VER is just the version */
		n = strcspn(text, "\r\n");
		if (n >= (int)sizeof(p->inst))
			n = sizeof(p->inst) - 1;
		memcpy(p->inst, text, n);
		p->inst[n] = '\0';
		return;
	}
	v = strstr(text, "version=");
	if (v && (v == text || v[-1] == '\n')) {
		v += 8;
		e = v + strcspn(v, "\r\n");
		n = e - v < (int)sizeof(p->inst) - 1 ? e - v : (int)sizeof(p->inst) - 1;
		memcpy(p->inst, v, n);
		p->inst[n] = '\0';
	}
}

/* copy the next |-field of s into out; returns the rest */
static char *field(char *s, char *out, int max)
{
	int n = strcspn(s, "|\r\n");

	if (n >= max)
		memcpy(out, s, max - 1), out[max - 1] = '\0';
	else
		memcpy(out, s, n), out[n] = '\0';
	s += n;
	return *s == '|' ? s + 1 : s;
}

static void draw_all(void);
static void draw_list(void);
static void draw_bottom(void);

/* list order: category, then the System Update, then name */
static int pkg_cmp(const struct pkg *a, const struct pkg *b)
{
	int as = !strcmp(a->id, "system"), bs = !strcmp(b->id, "system");

	if (a->cat != b->cat)
		return a->cat - b->cat;
	if (as != bs)
		return bs - as;
	return strcmp(a->name, b->name);
}

static void load_list(void)
{
	static char idx[4096];
	char kb[8], cat[16], *p, *e;
	long n;
	int count = 0, i, k, c;

	npkgs = 0;
	if (!server[0]) {
		strcpy(status, "Click Server... and type the store's address (PC address:port)");
		draw_all();
		return;
	}
	set_status("Reading the list from the store...");
	n = http_get("index.txt", -1, idx, sizeof(idx));
	if (n >= 0) {
		for (p = idx; *p && npkgs < MAXPKG; p = e) {
			struct pkg *k = &pkgs[npkgs];

			e = strchr(p, '\n');
			e = e ? e + 1 : p + strlen(p);
			if (*p == '\n' || *p == '\r' || *p == '#')
				continue;
			memset(k, 0, sizeof(*k));
			p = field(p, k->id, sizeof(k->id));
			p = field(p, k->ver, sizeof(k->ver));
			p = field(p, k->name, sizeof(k->name));
			p = field(p, kb, sizeof(kb));
			p = field(p, k->file, sizeof(k->file));
			p = field(p, k->about, sizeof(k->about));
			field(p, cat, sizeof(cat));
			k->cat = !strcmp(k->id, "system") ? CAT_SYSTEM : cat_find(cat);
			k->kb = atoi(kb);
			if (!k->id[0] || !k->file[0])
				continue;
			installed_version(k);
			npkgs++;
		}
		count = npkgs;
		/* by category, then by name; the System Update first */
		for (i = 1; i < npkgs; i++)
			for (k = i; k > 0 && pkg_cmp(&pkgs[k - 1], &pkgs[k]) > 0; k--) {
				struct pkg t = pkgs[k - 1];

				pkgs[k - 1] = pkgs[k];
				pkgs[k] = t;
			}
		/* a heading before each category's first package */
		for (i = 0, c = -1; i < npkgs; i++) {
			if (pkgs[i].cat == c)
				continue;
			c = pkgs[i].cat;
			memmove(&pkgs[i + 1], &pkgs[i], (npkgs - i) * sizeof(pkgs[0]));
			memset(&pkgs[i], 0, sizeof(pkgs[0]));
			pkgs[i].hdr = 1;
			pkgs[i].cat = c;
			strcpy(pkgs[i].name, cat_label[c]);
			npkgs++;
			i++;
		}
		if (count)
			snprintf(status, sizeof(status), "%d program%s in the store at %s",
			         count, count == 1 ? "" : "s", server);
		else
			snprintf(status, sizeof(status), "The store at %s has no programs yet", server);
	}
	if (sel >= npkgs)
		sel = npkgs - 1;
	if (sel < 0)
		sel = 0;
	if (sel < npkgs && pkgs[sel].hdr)	/* never on a heading */
		sel++;
	top = 0;
	draw_all();
}

static int has_update(const struct pkg *p)
{
	return p->installed && strcmp(p->inst, p->ver) != 0;
}

/* run sxpkg with its output in LOG_FILE; 0 if it worked */
static int run_sxpkg(const char *cmd, const char *arg)
{
	int pid, st = 1, fd;

	pid = fork();
	if (pid == 0) {
		fd = open(LOG_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd >= 0) {
			dup2(fd, 1);
			dup2(fd, 2);
			close(fd);
		}
		execl(BINDIR "sxpkg", "sxpkg", cmd, "-y", arg, (char *)NULL);
		_exit(127);
	}
	if (pid < 0)
		return -1;
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

/* the last line sxpkg printed, for the status bar */
static void log_line(char *out, int max)
{
	char buf[256], *p, *e;
	int fd = open(LOG_FILE, O_RDONLY), n;
	long end;

	out[0] = '\0';
	if (fd < 0)
		return;
	/* the end of the log: a System Update lists every file first */
	end = lseek(fd, 0L, SEEK_END);
	lseek(fd, end > (long)sizeof(buf) - 1 ? end - (long)(sizeof(buf) - 1) : 0L, SEEK_SET);
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return;
	buf[n] = '\0';
	while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
		buf[--n] = '\0';
	p = strrchr(buf, '\n');
	p = p ? p + 1 : buf;
	if (!strncmp(p, "sxpkg: ", 7))
		p += 7;
	e = p + strlen(p);
	if (e - p >= max)
		p[max - 1] = '\0';
	strncpy(out, p, max - 1);
	out[max - 1] = '\0';
}

static void warn_open(void);

static int have_data(void)
{
#ifdef SXLINUX
	return 1;		/* sxpkg says if a package needs /data */
#else
	struct stat st, rs;

	if (stat("/", &rs) < 0 || stat(DATA, &st) < 0
#ifdef ELKS
	    || st.st_dev == rs.st_dev
#endif
	   ) {
		set_status("No data partition on /data: tools/flash-card.sh adds one");
		return 0;
	}
	return 1;
#endif
}

/*
 * Download package i and install it; 0 if it worked. The status bar then
 * has sxpkg's last line.
 */
static int install_one(int i)
{
	struct pkg *p = &pkgs[i];
	char msg[80];
	int fd, r;

	fd = open(DOWNLOAD, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		set_status("Can't write " DOWNLOAD);
		return -1;
	}
	r = http_get(p->file, fd, NULL, 0) < 0;
	if (close(fd) < 0)
		r = 1;
	if (r) {
		unlink(DOWNLOAD);
		return -1;
	}
	snprintf(msg, sizeof(msg), "%s %s...", p->installed ? "Updating" : "Installing", p->name);
	set_status(msg);
	r = run_sxpkg("install", DOWNLOAD);
	unlink(DOWNLOAD);
	installed_version(p);
	log_line(msg, sizeof(msg));
	strcpy(status, r == 0 ? msg : msg[0] ? msg : "That didn't work.");
	return r;
}

/* sure: the user has already said yes to the System Update warning */
static void install_pkg(int sure)
{
	struct pkg *p;

	if (sel < 0 || sel >= npkgs || pkgs[sel].hdr)
		return;
	p = &pkgs[sel];
	if (p->installed && !has_update(p))
		return;
	if (!have_data())
		return;
	if (!sure && !strcmp(p->id, "system") && running_pm()) {
		warn_open();
		return;
	}
	install_one(sel);
	draw_all();
}

static void install(void)
{
	install_pkg(0);
}

static int warn_all;		/* the System Update warning came from Update All */

static int n_updates(void)
{
	int i, n = 0;

	for (i = 0; i < npkgs; i++)
		if (!pkgs[i].hdr && has_update(&pkgs[i]))
			n++;
	return n;
}

/*
 * Update All: every installed program that has a newer version, the
 * System Update last (it may replace the kernel; restart afterwards).
 * sure: 0 = not asked yet, 1 = yes to the System Update warning, -1 = no
 * (then the System Update is left out).
 */
static void update_all(int sure)
{
	int i, pass, k = 0, n = n_updates(), ok = 0, bad = 0, sys = 0;
	char msg[80];

	if (!n || !have_data())
		return;
	for (i = 0; i < npkgs; i++)
		if (!pkgs[i].hdr && has_update(&pkgs[i]) && !strcmp(pkgs[i].id, "system"))
			sys = 1;
	if (sys && !sure && running_pm()) {
		warn_all = 1;
		warn_open();
		return;
	}
	if (sys && sure < 0)
		n--;
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < npkgs; i++) {
			struct pkg *p = &pkgs[i];
			int is_sys = !strcmp(p->id, "system");

			if (p->hdr || !has_update(p) || is_sys != pass || (is_sys && sure < 0))
				continue;
			k++;
			snprintf(msg, sizeof(msg), "Updating %d of %d: %s...", k, n, p->name);
			set_status(msg);
			if (install_one(i) == 0)
				ok++;
			else
				bad++;
			draw_list();
			draw_bottom();
			GrFlush();
		}
	if (!bad && sys && sure >= 0)
		snprintf(status, sizeof(status), "Updated %d. Restart to finish the System Update.", ok);
	else if (!bad && sys)
		snprintf(status, sizeof(status), "Updated %d. The system was not updated.", ok);
	else if (!bad)
		snprintf(status, sizeof(status), "Updated %d program%s.", ok, ok == 1 ? "" : "s");
	else
		snprintf(status, sizeof(status), "Updated %d; %d didn't work (see %s)", ok, bad, LOG_FILE);
	draw_all();
}

static void remove_pkg(void)
{
	struct pkg *p;
	char msg[80];
	int r;

	if (sel < 0 || sel >= npkgs || pkgs[sel].hdr || !pkgs[sel].installed ||
	    !strcmp(pkgs[sel].id, "system"))
		return;
	p = &pkgs[sel];
	snprintf(msg, sizeof(msg), "Removing %s...", p->name);
	set_status(msg);
	r = run_sxpkg("remove", p->id);
	installed_version(p);
	log_line(msg, sizeof(msg));
	strcpy(status, msg[0] ? msg : r == 0 ? "Removed." : "That didn't work.");
	draw_all();
}

/* ---------- the window ---------- */

#define SRV_X		(win_w - 2 * BTN_W - 16)
#define REF_X		(win_w - BTN_W - 8)
#define INST_X		8
#define REM_X		(INST_X + BTN_W + 8)
#define ALL_X		(REM_X + BTN_W + 8)
#define ALL_W		96

static void draw_top(void)
{
	char buf[64];

	fill(win, C_FACE, 0, 0, win_w, TOP_H);
	snprintf(buf, sizeof(buf), "Store: %s", server[0] ? server : "(no server set)");
	text(win, C_BLACK, 8, (TOP_H - font_h) / 2, buf);
	button(win, SRV_X, 3, BTN_W, "Server...", 1);
	button(win, REF_X, 3, BTN_W, "Refresh", 1);
}

#define LIST_R		(win_w - 2 - SB_W)	/* rows end here; the scroll bar */
#define COL_VER		(LIST_R - 228)
#define COL_SIZE	(LIST_R - 158)
#define COL_STATE	(LIST_R - 108)

/* the list's scroll bar as it is now */
static struct sbar list_bar(void)
{
	struct sbar b;

	b.x = LIST_R;
	b.y = ROWS_Y;
	b.h = rows * ROW_H;
	b.n = npkgs;
	b.shown = rows;
	b.top = top;
	return b;
}

static void draw_row(int i)
{
	int y = ROWS_Y + (i - top) * ROW_H;
	struct pkg *p;
	char buf[24];
	GR_COLOR fg;

	if (i < top || i >= top + rows)
		return;
	fill(win, i == sel && i < npkgs ? C_SEL : C_WHITE, 2, y, LIST_R - 2, ROW_H);
	if (i >= npkgs)
		return;
	p = &pkgs[i];
	if (p->hdr) {			/* a category heading */
		text(win, C_NAVY, 8, y + (ROW_H - font_h) / 2, p->name);
		fill(win, C_DKGRAY, 8 + text_width(p->name) + 6, y + ROW_H / 2,
		     LIST_R - 20 - text_width(p->name), 1);
		return;
	}
	fg = i == sel ? C_SELTEXT : C_BLACK;
	draw_art(6, y + 1, p->installed ? ic_exe16 : ic_doc16);
	text(win, fg, 28, y + (ROW_H - font_h) / 2, p->name);
	text(win, fg, COL_VER, y + (ROW_H - font_h) / 2, p->ver);
	snprintf(buf, sizeof(buf), "%d KB", p->kb);
	text(win, fg, COL_SIZE, y + (ROW_H - font_h) / 2, buf);
	if (has_update(p))
		strcpy(buf, "Update");
	else if (p->installed)
		strcpy(buf, "Installed");
	else
		buf[0] = '\0';
	text(win, fg, COL_STATE, y + (ROW_H - font_h) / 2, buf);
}

static void draw_bottom(void)
{
	struct pkg *p = sel < npkgs && !pkgs[sel].hdr ? &pkgs[sel] : NULL;
	char buf[80];

	fill(win, C_FACE, 0, ABOUT_Y, win_w, STAT_Y - ABOUT_Y);
	if (p) {
		if (p->installed && has_update(p))
			snprintf(buf, sizeof(buf), "%s %s (installed: %s)", p->name, p->ver,
			         p->inst[0] ? p->inst : "?");
		else
			snprintf(buf, sizeof(buf), "%s %s", p->name, p->ver);
		text(win, C_BLACK, 8, ABOUT_Y + 2, buf);
		text(win, C_DKGRAY, 8, ABOUT_Y + 4 + font_h, p->about);
	}
	button(win, INST_X, BTN_Y, BTN_W, p && has_update(p) ? "Update" : "Install",
	       p && (!p->installed || has_update(p)));
	button(win, REM_X, BTN_Y, BTN_W, "Remove", p && p->installed &&
	       strcmp(p->id, "system"));
	button(win, ALL_X, BTN_Y, ALL_W, "Update All", n_updates() > 0);
}

static void draw_status(void)
{
	fill(win, C_FACE, 0, STAT_Y, win_w, win_h - STAT_Y);
	sunken(win, 2, STAT_Y + 1, win_w - 4, win_h - STAT_Y - 2);
	text(win, C_BLACK, 6, STAT_Y + (win_h - STAT_Y - font_h) / 2, status);
}

static void set_status(const char *s)
{
	strncpy(status, s, sizeof(status) - 1);
	status[sizeof(status) - 1] = '\0';
	draw_status();
	GrFlush();
}

static void draw_list(void)
{
	int i;

	sunken(win, 0, LIST_Y, win_w, LIST_H);
	fill(win, C_FACE, 2, LIST_Y + 2, win_w - 4, HEAD_H);
	raised(win, 2, LIST_Y + 2, COL_VER - 6, HEAD_H);
	raised(win, COL_VER - 4, LIST_Y + 2, COL_SIZE - COL_VER, HEAD_H);
	raised(win, COL_SIZE - 4, LIST_Y + 2, COL_STATE - COL_SIZE, HEAD_H);
	raised(win, COL_STATE - 4, LIST_Y + 2, win_w - COL_STATE + 2, HEAD_H);
	if (in_paint(LIST_R, ROWS_Y, SB_W, rows * ROW_H)) {
		struct sbar b = list_bar();

		sb_draw(win, &b);
	}
	text(win, C_BLACK, 8, LIST_Y + 2 + (HEAD_H - font_h) / 2, "Program");
	text(win, C_BLACK, COL_VER, LIST_Y + 2 + (HEAD_H - font_h) / 2, "Version");
	text(win, C_BLACK, COL_SIZE, LIST_Y + 2 + (HEAD_H - font_h) / 2, "Size");
	text(win, C_BLACK, COL_STATE, LIST_Y + 2 + (HEAD_H - font_h) / 2, "On this PC");
	for (i = top; i < top + rows; i++)
		if (in_paint(0, ROWS_Y + (i - top) * ROW_H, LIST_R, ROW_H))
			draw_row(i);
}

static void draw_all(void)
{
	if (in_paint(0, 0, win_w, TOP_H))
		draw_top();
	if (in_paint(0, LIST_Y, win_w, LIST_H))
		draw_list();
	if (in_paint(0, ABOUT_Y, win_w, STAT_Y - ABOUT_Y))
		draw_bottom();
	if (in_paint(0, STAT_Y, win_w, win_h - STAT_Y))
		draw_status();
}

/* show the list from row t on (the scroll bar and the wheel) */
static void set_top(int t)
{
	if (t > npkgs - rows)
		t = npkgs - rows;
	if (t < 0)
		t = 0;
	if (t == top)
		return;
	top = t;
	draw_list();
}

/* the window's size changed: how many rows fit now */
static void layout(void)
{
	rows = (win_h - ROWS_Y - 4 - BELOW_H) / ROW_H;
	if (rows < 3)
		rows = 3;
	if (sel >= top + rows)
		top = sel - rows + 1;
	if (top > npkgs - rows)
		top = npkgs - rows;
	if (top < 0)
		top = 0;
}

static void select_row(int i)
{
	int old = sel, oldtop = top, dir = i < sel ? -1 : 1;

	if (i >= npkgs)
		i = npkgs - 1;
	if (i < 0)
		i = 0;
	/* step over a heading; the first row is always one */
	if (i < npkgs && pkgs[i].hdr) {
		i += dir;
		if (i < 0 || i >= npkgs || pkgs[i].hdr)
			i -= 2 * dir;
		if (i < 0 || i >= npkgs || pkgs[i].hdr)
			return;
	}
	sel = i;
	if (sel < top)
		top = sel;
	if (sel == top && top > 0 && pkgs[top - 1].hdr)
		top--;			/* show its heading too */
	if (sel >= top + rows)
		top = sel - rows + 1;
	if (top != oldtop)
		draw_list();
	else {
		draw_row(old);
		draw_row(sel);
	}
	draw_bottom();
}

/* ---------- the server address dialog, and the System Update warning ---------- */

#define DLG_W		300
#define DLG_H		110
#define WARN_W		380
#define WARN_H		168
static char dlg_in[48];
static struct field dlg_f;
static int dlg_warn;		/* the dialog is the System Update warning */

static const char *const warn_text[] = {
#ifdef SXLINUX
	"This update replaces the system's programs, and",
	"its kernel when that has changed. If the power",
	"goes off or the laptop stops while it does, the",
	"card may not start again and must be written",
	"from a PC, which can wipe your files on it.",
#else
	"This update replaces the system's kernel as well",
	"as its programs. If the power goes off or the",
	"laptop stops while it does, the card may not",
	"start again and must be written from a PC,",
	"which can wipe your files on it.",
#endif
	"Copy your files somewhere safe first.",
};
#define WARN_LINES	(int)(sizeof(warn_text) / sizeof(warn_text[0]))

/*
 * What's new: the store server keeps NAME.txt beside a package NAME.tar
 * (tools/mksysupdate.sh writes sxsys.txt), one "VERSION|change" line per
 * change, newest first. The System Update dialog lists the ones newer
 * than the card's version above its warning, under a heading for each
 * day, wrapped to the list's width; the wheel, the scroll bar's arrows
 * and track, and Up/Down/PgUp/PgDn scroll it. An older server without
 * the file gives the plain warning.
 */
#define NOTES_MAX	16384
#define NROWS_MAX	400
#define NDAYS_MAX	64
#define NOTE_H		(font_h + 2)

struct nrow {
	const char *s;		/* text (in notes, or a day heading) */
	short n;		/* its length */
	char kind;		/* 0 day heading, 1 a change's first row, 2 more */
};
static char *notes;			/* the server's text, NUL-ended */
static struct nrow nrows[NROWS_MAX];
static int nnrows, ntop, nshown;
static char ndays[NDAYS_MAX][20];
static int warn_w = WARN_W, warn_h = WARN_H, notes_h;
static int notes_since;			/* the card has a version to compare */

#define NOTES_X		12
#define NOTES_Y		44
#define NOTES_W		(warn_w - 24)
#define NTEXT_W		(NOTES_W - SB_W - 8)	/* room for the text */

static void add_nrow(const char *s, int n, int kind)
{
	if (nnrows < NROWS_MAX) {
		nrows[nnrows].s = s;
		nrows[nnrows].n = n;
		nrows[nnrows].kind = kind;
		nnrows++;
	}
}

/* the width of s[0..n) */
static int text_width_n(const char *s, int n)
{
	char buf[128];

	if (n > (int)sizeof(buf) - 1)
		n = sizeof(buf) - 1;
	memcpy(buf, s, n);
	buf[n] = '\0';
	return text_width(buf);
}

/* the change s[0..n) as rows no wider than w, broken after spaces */
static void wrap_note(const char *s, int n, int w)
{
	int kind = 1;

	while (n > 0) {
		int k = n, sp;
		while (k > 1 && text_width_n(s, k) > w) {
			for (sp = k - 1; sp > 0 && s[sp] != ' '; sp--)
				;
			k = sp > 0 ? sp : k - 1;
		}
		add_nrow(s, k, kind);
		kind = 2;
		while (k < n && s[k] == ' ')
			k++;
		s += k;
		n -= k;
	}
}

/* "261219.0120" -> "December 19" (the server's time, UTC) */
static void day_name(const char *v, char *out, int max)
{
	static const char *const mon[12] = { "January", "February", "March",
		"April", "May", "June", "July", "August", "September",
		"October", "November", "December" };
	int m = (v[2] - '0') * 10 + (v[3] - '0'), d = (v[4] - '0') * 10 + (v[5] - '0');

	if (m < 1 || m > 12)
		snprintf(out, max, "%.6s", v);
	else
		snprintf(out, max, "%s %d", mon[m - 1], d);
}

/* fetch the notes for package p and make the rows of those newer than
 * what the card has; 0 if there are none to show */
static int load_notes(struct pkg *p)
{
	char path[20], keep[sizeof(status)], *s, *e, *bar;
	char lastday[7] = "";
	int nd = 0, n;

	nnrows = ntop = 0;
	notes_since = p->inst[0] != '\0';
	if (!notes && !(notes = malloc(NOTES_MAX)))
		return 0;
	n = strcspn(p->file, ".");
	snprintf(path, sizeof(path), "%.*s.txt", n, p->file);
	strcpy(keep, status);
	if (http_get(path, -1, notes, NOTES_MAX) <= 0) {
		set_status(keep);	/* an older server: no notes */
		return 0;
	}
	for (s = notes; *s; s = e) {
		e = s + strcspn(s, "\n");
		if (*e)
			*e++ = '\0';
		bar = strchr(s, '|');
		if (!bar || bar - s != 11)	/* yymmdd.HHMM| */
			continue;
		if (p->inst[0] && strncmp(s, p->inst, 11) <= 0)
			break;			/* newest first: the rest are older */
		n = strcspn(bar + 1, "\r");
		if (!n)
			continue;
		if (strncmp(s, lastday, 6) && nd < NDAYS_MAX) {
			memcpy(lastday, s, 6);
			day_name(s, ndays[nd], sizeof(ndays[nd]));
			add_nrow(ndays[nd], strlen(ndays[nd]), 0);
			nd++;
		}
		wrap_note(bar + 1, n, NTEXT_W - 12);
	}
	return nnrows > 0;
}

static struct sbar notes_bar(void)
{
	struct sbar b;

	b.x = NOTES_X + NOTES_W - 2 - SB_W;
	b.y = NOTES_Y + 2;
	b.h = notes_h - 4;
	b.n = nnrows;
	b.shown = nshown;
	b.top = ntop;
	return b;
}

static void notes_draw(void)
{
	int i, y = NOTES_Y + 3;
	struct sbar b = notes_bar();

	sunken(dlg, NOTES_X, NOTES_Y, NOTES_W, notes_h);
	for (i = ntop; i < nnrows && i < ntop + nshown; i++, y += NOTE_H) {
		struct nrow *r = &nrows[i];
		char buf[128];
		int n = r->n < (int)sizeof(buf) - 1 ? r->n : (int)sizeof(buf) - 1;

		/* each row's background first, then its text over it */
		fill(dlg, C_WHITE, NOTES_X + 2, y - 1, NOTES_W - 4 - SB_W, NOTE_H);
		memcpy(buf, r->s, n);
		buf[n] = '\0';
		if (r->kind == 0) {		/* a day: navy, drawn twice = bold */
			text(dlg, C_NAVY, NOTES_X + 6, y, buf);
			text(dlg, C_NAVY, NOTES_X + 7, y, buf);
		} else {
			if (r->kind == 1)
				fill(dlg, C_BLACK, NOTES_X + 9, y + font_h / 2 - 1, 3, 3);
			text(dlg, C_BLACK, NOTES_X + 18, y, buf);
		}
	}
	if (y < NOTES_Y + notes_h - 2)
		fill(dlg, C_WHITE, NOTES_X + 2, y - 1, NOTES_W - 4 - SB_W,
			NOTES_Y + notes_h - 1 - y);
	sb_draw(dlg, &b);
}

static void notes_scroll(int d)
{
	int t = ntop + d;

	if (t > nnrows - nshown)
		t = nnrows - nshown;
	if (t < 0)
		t = 0;
	if (t != ntop) {
		ntop = t;
		notes_draw();
	}
}

static void warn_draw(void)
{
	int i, y = 28;

	fill(dlg, C_FACE, 0, 0, warn_w, warn_h);
	raised(dlg, 0, 0, warn_w, warn_h);
	fill(dlg, C_CAP, 3, 3, warn_w - 6, 18);
	text(dlg, C_CAPTEXT, 8, 3 + (18 - font_h) / 2, "System Update");
	if (nnrows) {
		text(dlg, C_BLACK, 12, 26, notes_since ?
			"What's new since your version:" : "What's new:");
		notes_draw();
		y = NOTES_Y + notes_h + 8;
	}
	for (i = 0; i < WARN_LINES; i++)
		text(dlg, C_BLACK, 12, y + i * (font_h + 2), warn_text[i]);
	button(dlg, warn_w / 2 - BTN_W - 4, warn_h - 32, BTN_W, "Update", 1);
	button(dlg, warn_w / 2 + 4, warn_h - 32, BTN_W, "Cancel", 1);
}

static void dlg_draw(void)
{
	if (dlg_warn) {
		warn_draw();
		return;
	}
	fill(dlg, C_FACE, 0, 0, DLG_W, DLG_H);
	raised(dlg, 0, 0, DLG_W, DLG_H);
	fill(dlg, C_CAP, 3, 3, DLG_W - 6, 18);
	text(dlg, C_CAPTEXT, 8, 3 + (18 - font_h) / 2, "Store Server");
	text(dlg, C_BLACK, 12, 28, "Address of the store (PC address:port):");
	sunken(dlg, 12, 46, DLG_W - 24, 22);
	field_draw(&dlg_f, dlg, 14, 48, DLG_W - 28, 18, 1);
	button(dlg, DLG_W / 2 - BTN_W - 4, DLG_H - 32, BTN_W, "OK", 1);
	button(dlg, DLG_W / 2 + 4, DLG_H - 32, BTN_W, "Cancel", 1);
}

static void dlg_new(int w, int h)
{
	dlg = GrNewWindow(win, (win_w - w) / 2, (win_h - h) / 2, w, h, 0, C_FACE, 0);
	GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP);
	GrMapWindow(dlg);
	GrRaiseWindow(dlg);
}

static void warn_open(void)
{
	int i, fit;

	dlg_warn = 1;
	warn_w = WARN_W;
	warn_h = WARN_H;
	nnrows = 0;
	for (i = 0; i < npkgs; i++)
		if (!pkgs[i].hdr && !strcmp(pkgs[i].id, "system"))
			break;
	warn_w = win_w - 16 < 460 ? win_w - 16 : 460;
	if (warn_w < WARN_W)
		warn_w = WARN_W;
	if (i < npkgs && load_notes(&pkgs[i])) {
		/* as many rows as the window leaves room for, 3 to 10 */
		fit = (win_h - 16 - NOTES_Y - 8 - WARN_LINES * (font_h + 2) - 44 - 6) /
			NOTE_H;
		nshown = fit < 3 ? 3 : fit > 10 ? 10 : fit;
		if (nshown > nnrows)
			nshown = nnrows;
		notes_h = nshown * NOTE_H + 6;
		warn_h = NOTES_Y + notes_h + 8 + WARN_LINES * (font_h + 2) + 44;
	} else
		warn_w = WARN_W;
	dlg_new(warn_w, warn_h);
	if (nnrows)
		GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
			GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_WHEEL);
}

static void warn_done(int ok)
{
	GrDestroyWindow(dlg);
	dlg = 0;
	dlg_warn = 0;
	/*
	 * Paint where the warning was now: the update keeps this program
	 * busy for a minute or more, and the exposure would wait until then.
	 */
	draw_all();
	GrFlush();
	if (warn_all) {
		warn_all = 0;
		update_all(ok ? 1 : -1);
	} else if (ok)
		install_pkg(1);
	else
		set_status("The system was not updated.");
}

static void dlg_open(void)
{
	dlg_warn = 0;
	strcpy(dlg_in, server);
	field_init(&dlg_f, dlg_in, sizeof(dlg_in) - 1, 1);
	dlg_new(DLG_W, DLG_H);
}

static void dlg_done(int ok)
{
	int fd;

	if (dlg_warn) {
		warn_done(ok);
		return;
	}
	GrDestroyWindow(dlg);
	dlg = 0;
	if (!ok || !dlg_in[0])
		return;
	draw_all();		/* before the new list is fetched */
	GrFlush();
	if (!strchr(dlg_in, ':') && strlen(dlg_in) < sizeof(dlg_in) - 6)
		strcat(dlg_in, ":8386");	/* the server's usual port */
	strcpy(server, dlg_in);
	fd = open(CONF_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		write(fd, server, strlen(server));
		write(fd, "\n", 1);
		close(fd);
	}
	draw_top();
	load_list();
}

static void dlg_key(int ch)
{
	if (dlg_warn && nnrows) {
		switch (ch) {
		case MWKEY_UP:       notes_scroll(-1); return;
		case MWKEY_DOWN:     notes_scroll(1); return;
		case MWKEY_PAGEUP:   notes_scroll(-nshown); return;
		case MWKEY_PAGEDOWN: notes_scroll(nshown); return;
		}
	}
	if (ch == MWKEY_ENTER || ch == '\n' || ch == '\r')
		dlg_done(1);
	else if (ch == MWKEY_ESCAPE)
		dlg_done(0);
	else if (dlg_warn)
		return;
	else if (field_key(&dlg_f, ch, " "))
		field_draw(&dlg_f, dlg, 14, 48, DLG_W - 28, 18, 1);
}

/* a click in the text box puts the cursor there; in the System Update's
 * notes, the wheel and the scroll bar scroll */
static void dlg_press(int x, int y, int buttons)
{
	if (dlg_warn) {
		struct sbar b;
		if (!nnrows)
			return;
		if (buttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
			notes_scroll(buttons & GR_BUTTON_SCROLLUP ? -3 : 3);
			return;
		}
		b = notes_bar();
		switch (sb_hit(&b, x, y)) {
		case SB_UP:	notes_scroll(-1); break;
		case SB_DOWN:	notes_scroll(1); break;
		case SB_PGUP:	notes_scroll(-nshown); break;
		case SB_PGDN:	notes_scroll(nshown); break;
		}
		return;
	}
	if (x >= 14 && x < DLG_W - 14 && y >= 46 && y < 68) {
		field_click(&dlg_f, x - 14);
		field_draw(&dlg_f, dlg, 14, 48, DLG_W - 28, 18, 1);
	}
}

static void dlg_click(int x, int y)
{
	int w = dlg_warn ? warn_w : DLG_W, h = dlg_warn ? warn_h : DLG_H;

	if (y < h - 32 || y >= h - 32 + BTN_H)
		return;
	if (x >= w / 2 - BTN_W - 4 && x < w / 2 - 4)
		dlg_done(1);
	else if (x >= w / 2 + 4 && x < w / 2 + 4 + BTN_W)
		dlg_done(0);
}

/* ---------- input ---------- */

#define WIN_EVENTS (GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN | \
	GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN | GR_EVENT_MASK_CLOSE_REQ | \
	GR_EVENT_MASK_WHEEL | GR_EVENT_MASK_UPDATE)

static int in_btn(int x, int y, int bx, int by)
{
	return x >= bx && x < bx + BTN_W && y >= by && y < by + BTN_H;
}

static void click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y, row;

	GrSetFocus(win);
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		select_row(sel + ((e->changebuttons & GR_BUTTON_SCROLLUP) ? -1 : 1));
		return;
	}
	if (x >= LIST_R && x < LIST_R + SB_W && y >= ROWS_Y && y < ROWS_Y + rows * ROW_H) {
		struct sbar b = list_bar();

		set_top(top + sb_press(&b, x, y));
		if (sb_drag >= 0)		/* follow the mouse until released */
			GrSelectEvents(win, WIN_EVENTS | GR_EVENT_MASK_MOUSE_MOTION);
		return;
	}
	if (in_btn(x, y, SRV_X, 3))
		dlg_open();
	else if (in_btn(x, y, REF_X, 3))
		load_list();
	else if (in_btn(x, y, INST_X, BTN_Y))
		install();
	else if (in_btn(x, y, REM_X, BTN_Y))
		remove_pkg();
	else if (x >= ALL_X && x < ALL_X + ALL_W && y >= BTN_Y && y < BTN_Y + BTN_H)
		update_all(0);
	else if (x < LIST_R && y >= ROWS_Y && y < ROWS_Y + rows * ROW_H) {
		row = top + (y - ROWS_Y) / ROW_H;
		if (row >= npkgs || pkgs[row].hdr)
			return;
		if (row == last_row && e->time - last_time < 500) {
			last_row = -1;
			install();
			return;
		}
		select_row(row);
		last_row = row;
		last_time = e->time;
	}
}

static void key(int ch)
{
	if (dlg) {
		dlg_key(ch);
		return;
	}
	switch (ch) {
	case MWKEY_UP:       select_row(sel - 1); break;
	case MWKEY_DOWN:     select_row(sel + 1); break;
	case MWKEY_HOME:     select_row(0); break;
	case MWKEY_END:      select_row(npkgs - 1); break;
	case MWKEY_ENTER: case '\n':
		install();
		break;
	case MWKEY_DELETE: case 127:
		remove_pkg();
		break;
	case MWKEY_F5: case 18:	/* Ctrl+R */
		load_list();
		break;
	case 21:		/* Ctrl+U */
		update_all(0);
		break;
	}
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	int fd, n, rep_n = 0;

	fd = open(CONF_FILE, O_RDONLY);
	if (fd >= 0) {
		n = read(fd, server, sizeof(server) - 1);
		close(fd);
		server[n > 0 ? n : 0] = '\0';
		server[strcspn(server, " \r\n")] = '\0';
	}
	if (GrOpen() < 0) {
		fprintf(stderr, "sxstore: can't open Nano-X\n");
		return 1;
	}
	theme_load();
	init_lut();
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	gcb = GrNewGC();
	GrSetGCUseBackground(gcb, GR_FALSE);
	{
		GR_SIZE w, h, b;

		GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
		font_h = h;
	}
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, "Store",
	                    GR_ROOT_WINDOW_ID, -1, -1, win_w, win_h, C_FACE);
	GrSelectEvents(win, WIN_EVENTS);
	GrMapWindow(win);
	GrSetFocus(win);
	strcpy(status, "Reading the list from the store...");

	/* read the list once the window is up */
	for (;;) {
		GrGetNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_EXPOSURE && ev.exposure.wid == win)
			break;
		if (ev.type == GR_EVENT_TYPE_CLOSE_REQ)
			return 0;
	}
	draw_all();
	load_list();

	for (;;) {
		if (sb_rep)		/* a scroll arrow held: wait, then repeat */
			GrGetNextEventTimeout(&ev, rep_n ? 50L : 350L);
		else if (ex_on)		/* exposures: paint once they have all come */
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else
			GrGetNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_TIMEOUT:
			if (sb_rep) {
				rep_n++;
				set_top(top + sb_rep);
			}
			expose_paint(draw_all);
			break;
		case GR_EVENT_TYPE_MOUSE_MOTION:
			if (sb_drag >= 0) {
				struct sbar b = list_bar();

				set_top(sb_drag_top(&b, ev.mouse.y));
			}
			break;
		case GR_EVENT_TYPE_UPDATE:
			if (ev.update.wid == win && ev.update.utype == GR_UPDATE_SIZE &&
			    (ev.update.width != win_w || ev.update.height != win_h)) {
				win_w = ev.update.width;
				win_h = ev.update.height;
				layout();
				GrClearWindow(win, GR_TRUE);	/* repaint it all */
			}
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
				dlg_press(ev.button.x, ev.button.y,
					  ev.button.changebuttons);
			break;
		case GR_EVENT_TYPE_BUTTON_UP:
			sb_rep = rep_n = 0;
			if (sb_drag >= 0) {
				sb_drag = -1;
				GrSelectEvents(win, WIN_EVENTS);
			}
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
