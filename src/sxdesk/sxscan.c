/*
 * sxscan - Scan: scan a page on the network's scanner (a printer that
 * scans, say) and keep it on the laptop.
 *
 * The laptop can't talk to a scanner itself (no USB scanner driver, and a
 * network scanner wants more than this little program should do), so the
 * store server on a PC does it (tools/store-server.py --scan): it finds
 * the scanners (GET /scanners.txt: one "name|" a line), says what one can
 * do (GET /scanopts.txt?scanner=S: "KEY|Label|default|value=Name|..."
 * lines: source, colour, resolution, size, PDF or JPEG), scans (POST
 * /scan?scanner=S&o=KEY=VALUE...&pw=W&ph=H, answered with "Scanned N
 * pages", then "file|bytes" lines and "preview|file") and keeps the files
 * for a GET /scans/<file>. This program saves them in "scans" in the
 * user's home folder, or in the folder that was picked with Change...
 * (kept in ~/.sxscan.dir), and shows the first page in grey, from the
 * server's small picture of it (a PGM; the PC needs Pillow for it).
 *
 *   sxscan                       the Scan window
 *   sxscan -l                    list the scanners and their choices
 *   sxscan -t [-S scanner] [-d folder] [-o KEY=VALUE]...
 *                                scan without the window
 *
 * Change... shows a list of folders (sxpick.h) in place of the choices and
 * the preview, and OK takes the folder that the "Save in" box shows then:
 * the one that is selected, or the one that is open.
 *
 * The scan itself can take a minute: the window stays alive meanwhile
 * (the server's answer comes in as a GrRegisterInput event). Every other
 * wait for the PC goes through wait_fd(), which keeps the window painted
 * and closable and gives up after a while, so a PC that stops answering
 * can't leave a window that won't close.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include "nano-X.h"

#ifndef BINDIR
#define BINDIR		"/usr/bin/"
#endif
#define CONF_FILE	"/etc/sxstore.conf"	/* the Store's server */

#define WIN_W		484
#define ROW_Y		12			/* the first choice */
#define CHOICE_H	30
#define LAB_X		10
#define BOX_X		92
#define BOX_W		188
#define BOX_H		22
#define PV_W		176			/* the preview, inside its frame */
#define PV_H		228
#define PV_X		(WIN_W - PV_W - 12)
#define PV_Y		12
#define SAVE_Y		(PV_Y + PV_H + 12)	/* the folder and Change... */
#define SAVE_W		(WIN_W - 12 - BTN_W - 8 - BOX_X)
#define CHG_X		(WIN_W - BTN_W - 12)
#define BTN_Y		(SAVE_Y + BOX_H + 12)
#define BTN_W		80
#define BTN_H		24
#define OPEN_X		(LAB_X + BTN_W + 8)
#define FOLD_X		(OPEN_X + BTN_W + 8)
#define FOLD_W		100
#define STAT_Y		(BTN_Y + BTN_H + 10)
#define WIN_H		(STAT_Y + 18)
#define CHOICE_MAX	7			/* the scanner and its 6 */

static GR_WINDOW_ID win;
static GR_GC_ID gc;
static char server[48], host[40];
static char msg[120];			/* the status line */
static int text_mode;
static int scan_fd = -1;		/* the scan the server is doing */
static unsigned char pv[PV_W * PV_H];	/* the preview: 0 black .. 3 white */
static int pv_w, pv_h;
static char path[512];			/* the folder for scans (sxpick.h's name) */
static char last[600];			/* the last file saved, with its folder */
static const char *cmd_opts[8];		/* -o in text mode */
static int ncmd_opts;

static void draw_all(void);
static void draw_toolbar(void);

#include "sxnet.h"
#include "sxpaint.h"
#include "sxchoice.h"
#include "sxgrey.h"
#include "sxuser.h"
#include "sxdraw.h"
#include "sxfield.h"

/* the list of folders: from the window's top down to the "Save in" box */
#define TB_H		0
#define win_w		WIN_W
#define win_h		(SAVE_Y - 6)
#define PICK_HINT	"Pick the folder for your scans. A double click opens one"
#define PICK_NONE	"This folder can't be read"
#include "sxpick.h"

static int naming;			/* a new folder's name is being typed */
static char new_name[64];
static struct field new_f;

/* ---------- drawing ---------- */

static void button(int x, int y, int wd, const char *label, int on)
{
	fill(C_FACE, x, y, wd, BTN_H);
	box3d(x, y, wd, BTN_H, C_WHITE, C_BLACK);
	box3d(x + 1, y + 1, wd - 2, BTN_H - 2, C_FACE, C_DKGRAY);
	if (!on)
		text(C_WHITE, x + (wd - text_width(label)) / 2 + 1, y + (BTN_H - font_h) / 2 + 1, label);
	text(on ? C_BLACK : C_DKGRAY, x + (wd - text_width(label)) / 2,
	     y + (BTN_H - font_h) / 2, label);
}

static void draw_status(void)
{
	fill(C_FACE, 0, STAT_Y, WIN_W, WIN_H - STAT_Y);
	box3d(2, STAT_Y + 1, WIN_W - 4, WIN_H - STAT_Y - 2, C_DKGRAY, C_WHITE);
	text(C_BLACK, 6, STAT_Y + (WIN_H - STAT_Y - font_h) / 2, msg);
}

static void say(const char *s)
{
	if (text_mode) {
		printf("%s\n", s);
		return;
	}
	snprintf(msg, sizeof(msg), "%s", s);
	draw_status();
	GrFlush();
}

static void draw_choices(void)
{
	int i;

	fill(C_FACE, 0, 0, PV_X - 4, SAVE_Y);
	for (i = 0; i < nch; i++) {
		char lab[20];

		snprintf(lab, sizeof(lab), "%s:", ch[i].label);
		text(C_BLACK, LAB_X, ROW_Y + i * CHOICE_H + (BOX_H - font_h) / 2, lab);
		choice_draw(win, i, BOX_X, ROW_Y + i * CHOICE_H, BOX_W, BOX_H);
	}
}

/* what shows the last file: the PDF Reader or the Image Viewer */
static const char *viewer(void)
{
	const char *dot = strrchr(last, '.');

	return dot && !strcasecmp(dot, ".pdf") ? BINDIR "sxread" : BINDIR "sxview";
}

static int can_open(void)
{
	return last[0] && scan_fd < 0 && access(viewer(), X_OK) == 0;
}

/* s in a box wd wide: of a long path, the end */
static void draw_path(const char *s, int x, int y, int wd)
{
	char b[sizeof(path) + 4];

	snprintf(b, sizeof(b), "%s", s);
	while (text_width(b) > wd && *s) {
		if (strchr(s + 1, '/'))
			s = strchr(s + 1, '/');		/* less one folder */
		else
			s++;		/* one long name: less one letter */
		snprintf(b, sizeof(b), "...%s", s);
	}
	text(C_BLACK, x, y, b);
}

/* the folder that the list shows as picked: the selected one, or the one
 * that is open */
static const char *picked(void)
{
	static char b[sizeof(ldir) + 260];
	const struct ent *e = lsel < nents ? &ents[lsel] : NULL;

	if (!e || !strcmp(e->name, ".."))
		return ldir;
	snprintf(b, sizeof(b), "%s/%s", strcmp(ldir, "/") ? ldir : "", e->name);
	return b;
}

/* the row under the choices: the folder for scans, or a new one's name */
static void draw_save(void)
{
	int y = SAVE_Y + (BOX_H - font_h) / 2;

	fill(C_FACE, 0, SAVE_Y - 1, WIN_W, BTN_H);
	text(C_BLACK, LAB_X, y, naming ? "New folder:" : "Save in:");
	box3d(BOX_X, SAVE_Y, SAVE_W, BOX_H, C_DKGRAY, C_WHITE);
	if (naming) {
		box3d(BOX_X + 1, SAVE_Y + 1, SAVE_W - 2, BOX_H - 2, C_BLACK, C_FACE);
		field_draw(&new_f, win, BOX_X + 2, SAVE_Y + 2, SAVE_W - 4, BOX_H - 4, 1);
	} else {
		draw_path(listing ? picked() : path, BOX_X + 5, y, SAVE_W - 10);
	}
	if (naming)
		button(CHG_X, SAVE_Y - 1, BTN_W, "Make", 1);
	else if (!listing)
		button(CHG_X, SAVE_Y - 1, BTN_W, "Change...", scan_fd < 0);
}

static void draw_buttons(void)
{
	fill(C_FACE, 0, BTN_Y, WIN_W, BTN_H);
	if (listing) {
		button(LAB_X, BTN_Y, BTN_W, "OK", !naming);
		button(OPEN_X, BTN_Y, BTN_W, "New Folder", !naming);
		button(CHG_X, BTN_Y, BTN_W, "Cancel", 1);
		return;
	}
	button(LAB_X, BTN_Y, BTN_W, scan_fd >= 0 ? "Scanning" : "Scan",
	       scan_fd < 0 && nch > 0);
	button(OPEN_X, BTN_Y, BTN_W, "Open", can_open());
	button(FOLD_X, BTN_Y, FOLD_W, "Open Folder", 1);
	button(CHG_X, BTN_Y, BTN_W, "Close", 1);
}

/* for sxpick.h, when it opens the list */
static void draw_toolbar(void)
{
	draw_save();
	draw_buttons();
	draw_status();
}

/* the preview in its frame; each pixel is drawn once, in its colour */
static void draw_preview(void)
{
	int x0, y0;

	box3d(PV_X - 2, PV_Y - 2, PV_W + 4, PV_H + 4, C_DKGRAY, C_WHITE);
	box3d(PV_X - 1, PV_Y - 1, PV_W + 2, PV_H + 2, C_BLACK, C_FACE);
	if (!pv_w) {
		const char *s = "The page shows here";

		fill(C_DKGRAY, PV_X, PV_Y, PV_W, PV_H);
		text(C_FACE, PV_X + (PV_W - text_width(s)) / 2, PV_Y + PV_H / 2 - font_h / 2, s);
		return;
	}
	x0 = PV_X + (PV_W - pv_w) / 2;
	y0 = PV_Y + (PV_H - pv_h) / 2;
	/* the grey around a page smaller than the frame */
	if (pv_h < PV_H) {
		fill(C_DKGRAY, PV_X, PV_Y, PV_W, y0 - PV_Y);
		fill(C_DKGRAY, PV_X, y0 + pv_h, PV_W, PV_Y + PV_H - y0 - pv_h);
	}
	if (pv_w < PV_W) {
		fill(C_DKGRAY, PV_X, y0, x0 - PV_X, pv_h);
		fill(C_DKGRAY, x0 + pv_w, y0, PV_X + PV_W - x0 - pv_w, pv_h);
	}
	grey_draw(win, gc, x0, y0, pv, pv_w, pv_h);
}

static void draw_all(void)
{
	if (listing) {
		if (in_paint(0, 0, WIN_W, SAVE_Y))
			draw_list();
	} else {
		if (in_paint(0, 0, PV_X - 4, SAVE_Y))
			draw_choices();
		if (in_paint(PV_X - 4, 0, WIN_W - PV_X + 4, SAVE_Y)) {
			fill(C_FACE, PV_X - 4, 0, WIN_W - PV_X + 4, PV_Y - 2);
			fill(C_FACE, PV_X - 4, PV_Y - 2, 2, PV_H + 4);
			fill(C_FACE, PV_X + PV_W + 2, PV_Y - 2, WIN_W - PV_X - PV_W - 2,
			     PV_H + 4);
			fill(C_FACE, PV_X - 4, PV_Y + PV_H + 2, WIN_W - PV_X + 4,
			     SAVE_Y - PV_Y - PV_H - 2);
			draw_preview();
		}
	}
	if (in_paint(0, SAVE_Y - 1, WIN_W, BTN_H))
		draw_save();
	if (in_paint(0, BTN_Y, WIN_W, BTN_H))
		draw_buttons();
	if (in_paint(0, STAT_Y, WIN_W, WIN_H - STAT_Y))
		draw_status();
}

/* ---------- the server ---------- */

#define ANSWER_SECS	90	/* for the first scanner list the PC looks around */
#define DATA_SECS	30	/* between two pieces of a file */

static void quit(void)
{
	GrClose();
	exit(0);
}

/*
 * Wait up to secs for something to read on fd: 0 when there is, -1 when
 * the time ran out (said so). The window keeps working meanwhile as far as
 * it can: it repaints, and Close, the close box and Esc end the program.
 */
static int wait_fd(int fd, int secs)
{
	time_t end = time(NULL) + secs;
	GR_EVENT ev;

	if (text_mode) {
		struct pollfd pf;

		pf.fd = fd;
		pf.events = POLLIN;
		if (poll(&pf, 1, secs * 1000) > 0)
			return 0;
	} else {
		GrRegisterInput(fd);
		while (time(NULL) < end) {
			GrGetNextEventTimeout(&ev, ex_on ? EXPOSE_WAIT : 500);
			switch (ev.type) {
			case GR_EVENT_TYPE_FDINPUT:
				if (ev.fdinput.fd == fd) {
					GrUnregisterInput(fd);
					return 0;
				}
				break;
			case GR_EVENT_TYPE_TIMEOUT:
				expose_paint(draw_all);
				break;
			case GR_EVENT_TYPE_EXPOSURE:
				if (ev.exposure.wid == win)
					expose_add(&ev.exposure);
				break;
			case GR_EVENT_TYPE_CLOSE_REQ:
				quit();
				break;
			case GR_EVENT_TYPE_KEY_DOWN:
				if (ev.keystroke.ch == MWKEY_ESCAPE)
					quit();
				break;
			case GR_EVENT_TYPE_BUTTON_DOWN:
				if (ev.button.wid == win &&
				    ev.button.x >= WIN_W - BTN_W - 12 &&
				    ev.button.x < WIN_W - 12 &&
				    ev.button.y >= BTN_Y && ev.button.y < BTN_Y + BTN_H)
					quit();
				break;
			}
		}
		GrUnregisterInput(fd);
		expose_paint(draw_all);
	}
	say("The PC stopped answering. Is the store server still running?");
	return -1;
}

static int open_server(void)
{
	char b[80];
	int fd;

	if (!server[0]) {
		say("No server yet: set it with Server... in the Store");
		return -1;
	}
	fd = net_server(server, host, sizeof(host));
	if (fd < 0) {
		snprintf(b, sizeof(b), "Can't reach the server at %s", server);
		say(b);
	}
	return fd;
}

/* URL-encode s onto the end of out */
static void enc(char *out, int size, const char *s)
{
	static const char hex[] = "0123456789ABCDEF";
	int n = strlen(out);

	for (; *s && n < size - 4; s++) {
		unsigned char c = *s;

		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
			out[n++] = c;
		else {
			out[n++] = '%';
			out[n++] = hex[c >> 4];
			out[n++] = hex[c & 15];
		}
	}
	out[n] = '\0';
}

/* send a request; the socket, or -1 (said why) */
static int request(const char *method, const char *url)
{
	char req[640];
	int fd = open_server();

	if (fd < 0)
		return -1;
	snprintf(req, sizeof(req), "%s %s HTTP/1.0\r\nHost: %s\r\nContent-Length: 0\r\n\r\n",
	         method, url, host);
	if (net_write_all(fd, req, strlen(req)) < 0) {
		close(fd);
		say("The server closed the connection");
		return -1;
	}
	return fd;
}

/* the whole answer to a request on fd into buf; its length, or -1 */
static int answer(int fd, char *buf, int size)
{
	char why[72];
	int n, len;

	if (wait_fd(fd, ANSWER_SECS) < 0) {
		close(fd);
		return -1;
	}
	len = net_reply(fd, buf, size, why, sizeof(why));
	while (len >= 0 && len < size - 1) {
		if (wait_fd(fd, DATA_SECS) < 0) {
			close(fd);
			return -1;
		}
		n = read(fd, buf + len, size - 1 - len);
		if (n <= 0)
			break;
		len += n;
	}
	close(fd);
	if (len < 0) {
		say(why);
		return -1;
	}
	buf[len] = '\0';
	return len;
}

/* the scanner's choices, after the scanner one */
static void load_options(void)
{
	static char buf[1536];
	char url[128];
	int fd;

	nch = 1;
	strcpy(url, "/scanopts.txt?scanner=");
	enc(url, sizeof(url), ch[0].val[ch[0].cur]);
	fd = request("GET", url);
	if (fd >= 0 && answer(fd, buf, sizeof(buf)) >= 0)
		choice_parse_all(buf);
}

/* the scanners the PC found */
static void load_scanners(void)
{
	static char buf[768];
	struct choice *c;
	char *p, *e;
	int fd;

	nch = 0;
	fd = request("GET", "/scanners.txt");
	if (fd < 0 || answer(fd, buf, sizeof(buf)) < 0)
		return;
	c = choice_add("scanner", "Scanner");
	for (p = buf; *p; p = e) {
		e = strchr(p, '\n');
		if (e)
			*e++ = '\0';
		else
			e = p + strlen(p);
		p[strcspn(p, "|\r")] = '\0';
		if (*p)
			choice_value(c, p, p);
	}
	if (!c->n) {
		nch = 0;
		say("The PC found no scanner");
		return;
	}
	load_options();
	if (!text_mode)
		say("Put the page on the scanner, then Scan");
}

/* ---------- the folder ---------- */

#define DIR_FILE	user_file("sxscan.dir")	/* only when it isn't ~/scans */

static const char *home_dir(void)
{
	const char *h = getenv("HOME");

	return h && h[0] == '/' ? h : "/root";
}

/* path[]: the folder that was picked, or "scans" in the home folder */
static void load_dir(void)
{
	int fd = open(DIR_FILE, O_RDONLY), n = 0;

	if (fd >= 0) {
		n = read(fd, path, sizeof(path) - 1);
		close(fd);
	}
	path[n > 0 ? n : 0] = '\0';
	path[strcspn(path, "\r\n")] = '\0';
	if (path[0] != '/')
		snprintf(path, sizeof(path), "%s/scans", home_dir());
}

static void keep_dir(void)
{
	char b[sizeof(path)];
	int fd;

	snprintf(b, sizeof(b), "%s/scans", home_dir());
	if (!strcmp(path, b)) {
		unlink(DIR_FILE);
		return;
	}
	fd = open(DIR_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return;
	if (write(fd, path, strlen(path)) < 0)
		say("The card is full: the folder is only used this time");
	close(fd);
}

/*
 * Can files be saved in d? The folder of the USB stick is always there: a
 * scan saved in it without the stick would be on the card, and out of sight
 * once a stick is in (only root can write in it then).
 */
static int dir_ok(const char *d)
{
	struct stat st, r;

	return stat(d, &st) == 0 && S_ISDIR(st.st_mode) && access(d, W_OK | X_OK) == 0 &&
	       (strncmp(d, "/usb", 4) || (d[4] && d[4] != '/') ||
	        (stat("/", &r) == 0 && r.st_dev != st.st_dev));
}

/* the folder is there for a scan (~/scans is made); 0 if not, said why */
static int need_dir(void)
{
	char b[sizeof(path)];

	snprintf(b, sizeof(b), "%s/scans", home_dir());
	if (!strcmp(path, b))
		mkdir(path, 0755);
	if (dir_ok(path))
		return 1;
	say(strncmp(path, "/usb", 4) ? "That folder is gone, or you can't save in it: pick another" :
	    "The USB stick isn't in: open it in Files, or pick another folder");
	return 0;
}

/* GET /scans/<name> into the folder; 0 when it arrived whole */
static int fetch(const char *name, long size)
{
	char url[96], file[sizeof(last)], tmp[sizeof(last) + 6], buf[1024], why[72], b[96];
	long got = 0, next = 32768;
	int fd, out, n;

	strcpy(url, "/scans/");
	enc(url, sizeof(url), name);
	fd = request("GET", url);
	if (fd < 0)
		return -1;
	if (wait_fd(fd, ANSWER_SECS) < 0) {
		close(fd);
		return -1;
	}
	n = net_reply(fd, buf, sizeof(buf), why, sizeof(why));
	if (n < 0) {
		close(fd);
		say(why);
		return -1;
	}
	snprintf(file, sizeof(file), "%s/%s", path, name);
	snprintf(tmp, sizeof(tmp), "%s.part", file);
	out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out < 0) {
		close(fd);
		say("Can't save in that folder: pick another, then scan again");
		return -1;
	}
	do {
		if (n > 0 && write(out, buf, n) != n) {
			got = -1;
			break;
		}
		got += n;
		if (got >= next && !text_mode) {
			snprintf(b, sizeof(b), "Saving %s... %ld KB", name, got / 1024);
			say(b);
			next = got + 32768;
		}
		if (wait_fd(fd, DATA_SECS) < 0) {
			got = -2;
			break;
		}
	} while ((n = read(fd, buf, sizeof(buf))) > 0);
	close(fd);
	if (close(out) < 0 || got != size || rename(tmp, file) < 0) {
		unlink(tmp);
		if (got != -2)	/* -2: wait_fd said why */
			say(got < 0 ? "The card is full: the scan wasn't saved" :
			    "The scan didn't arrive whole");
		return -1;
	}
	strcpy(last, file);
	return 0;
}

/* GET the server's PGM of the first page into pv[] */
static void fetch_preview(const char *name)
{
	static char buf[PV_W * PV_H + 64];
	char url[96];
	int fd, len, w, h;

	strcpy(url, "/scans/");
	enc(url, sizeof(url), name);
	fd = request("GET", url);
	if (fd < 0 || (len = answer(fd, buf, sizeof(buf))) < 0)
		return;
	if (grey_pgm(buf, len, pv, PV_W, PV_H, &w, &h) < 0)
		return;
	pv_w = w;
	pv_h = h;
}

/* send the scan; the socket the answer will come on, or -1 */
static int scan_start(void)
{
	char url[512], kv[72];
	int i, j;

	strcpy(url, "/scan?scanner=");
	enc(url, sizeof(url) - 40, ch[0].val[ch[0].cur]);
	for (i = 1; i < nch; i++) {
		for (j = 0; j < ncmd_opts; j++)	/* -o wins over the choice */
			if (!strncmp(cmd_opts[j], ch[i].key, strlen(ch[i].key)) &&
			    cmd_opts[j][strlen(ch[i].key)] == '=')
				break;
		if (j < ncmd_opts)
			continue;
		snprintf(kv, sizeof(kv), "%s=%s", ch[i].key, ch[i].val[ch[i].cur]);
		strcat(url, "&o=");
		enc(url, sizeof(url) - 40, kv);
	}
	for (i = 0; i < ncmd_opts; i++) {
		strcat(url, "&o=");
		enc(url, sizeof(url) - 40, cmd_opts[i]);
	}
	snprintf(url + strlen(url), 40, "&pw=%d&ph=%d", PV_W, PV_H);
	return request("POST", url);
}

/* the server's answer to a scan: fetch the files and the preview */
static int scan_finish(int fd)
{
	static char buf[1024];
	char head[40], b[sizeof(last) + 40], *p, *e, *bar, preview[48] = "";
	int nfiles = 0, failed = 0;

	if (answer(fd, buf, sizeof(buf)) < 0)
		return -1;
	snprintf(head, sizeof(head), "%.*s", (int)strcspn(buf, "\r\n"), buf);
	p = buf + strcspn(buf, "\n");
	for (; *p; p = e) {
		if (*p == '\n')
			p++;
		e = p + strcspn(p, "\n");
		if (*e)
			*e++ = '\0';
		bar = strchr(p, '|');
		if (!bar)
			continue;
		*bar++ = '\0';
		if (!strcmp(p, "preview")) {
			snprintf(preview, sizeof(preview), "%s", bar);
			continue;
		}
		if (strchr(p, '/') || p[0] == '.' || !p[0])
			continue;	/* only plain names from the server */
		if (!text_mode) {
			snprintf(b, sizeof(b), "%s; saving it...", head);
			say(b);
		}
		if (fetch(p, atol(bar)) == 0)
			nfiles++;
		else
			failed = 1;
	}
	if (failed)
		return -1;		/* the status says why */
	if (!nfiles) {
		say("The server sent no file");
		return -1;
	}
	if (preview[0] && !text_mode) {
		say("Making the preview...");
		fetch_preview(preview);
		draw_preview();
	}
	if (nfiles == 1)
		snprintf(b, sizeof(b), "Saved %s", text_mode ? last : strrchr(last, '/') + 1);
	else
		snprintf(b, sizeof(b), "Saved %d files in %s", nfiles, path);
	if (preview[0] == '\0' && !text_mode)
		strncat(b, " (no preview)", sizeof(b) - strlen(b) - 1);
	say(b);
	return 0;
}

/* ---------- text mode ---------- */

static int usage(void)
{
	fprintf(stderr, "usage: sxscan                   the Scan window\n"
	                "       sxscan -l                list the scanners and their choices\n"
	                "       sxscan -t [-S scanner] [-d folder] [-o KEY=VALUE]...  scan\n");
	return 2;
}

static int text_main(int argc, char **argv)
{
	const char *want = NULL;
	int i, j, list = !strcmp(argv[1], "-l"), fd;

	text_mode = 1;
	for (i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "-S") && i + 1 < argc)
			want = argv[++i];
		else if (!strcmp(argv[i], "-d") && i + 1 < argc)
			snprintf(path, sizeof(path), "%s", argv[++i]);
		else if (!strcmp(argv[i], "-o") && i + 1 < argc && ncmd_opts < 8)
			cmd_opts[ncmd_opts++] = argv[++i];
		else
			return usage();
	}
	load_scanners();
	if (!nch)
		return 1;
	if (want) {
		for (i = 0; i < ch[0].n && strcmp(ch[0].val[i], want); i++)
			;
		if (i == ch[0].n) {
			fprintf(stderr, "sxscan: no scanner called %s\n", want);
			return 1;
		}
		ch[0].cur = i;
		load_options();
	}
	if (list) {
		for (i = 0; i < nch; i++) {
			printf("%s (%s):", ch[i].label, ch[i].key);
			for (j = 0; j < ch[i].n; j++)
				printf(" %s%s", ch[i].val[j], j == ch[i].def ? "*" : "");
			printf("\n");
		}
		return 0;
	}
	if (!need_dir())
		return 1;
	printf("Scanning...\n");
	fflush(stdout);
	fd = scan_start();
	return fd < 0 || scan_finish(fd) < 0;
}

/* ---------- the window ---------- */

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void do_scan(void)
{
	if (scan_fd >= 0 || !nch || !need_dir())
		return;
	say("Scanning... the scanner is working");
	scan_fd = scan_start();
	if (scan_fd < 0)
		return;
	GrRegisterInput(scan_fd);
	draw_save();
	draw_buttons();
}

static void scan_done(void)
{
	int fd = scan_fd;

	GrUnregisterInput(fd);
	scan_fd = -1;
	scan_finish(fd);
	draw_save();
	draw_buttons();
}

/* what was scanned last: a PDF in the PDF Reader, a picture in the Image
 * Viewer */
static void open_last(void)
{
	const char *prog = viewer();

	if (!can_open())
		return;
	if (vfork() == 0) {
		execl(prog, prog, last, (char *)NULL);
		_exit(1);
	}
}

static void open_folder(void)
{
	if (!need_dir())
		return;
	if (vfork() == 0) {
		execl(BINDIR "sxfiles", "sxfiles", path, (char *)NULL);
		_exit(1);
	}
}

/* ---------- Change...: another folder ---------- */

static int pick_wanted(const char *name)
{
	(void)name;
	return 0;			/* folders only */
}

static void pick_open(const char *file)
{
	(void)file;			/* there are no files to open */
}

/* select the folder called name in the list */
static void select_name(const char *name)
{
	int i;

	for (i = 0; i < nents; i++)
		if (!strcmp(ents[i].name, name))
			lsel = i;
	list_show_sel();
}

static char was_msg[sizeof(msg)];	/* the status line before the list */

/* the list opens beside the folder that is used now, which is selected */
static void change_dir(void)
{
	char keep[sizeof(path)], *s;
	struct stat st;

	if (scan_fd >= 0)
		return;
	strcpy(keep, path);
	strcpy(was_msg, msg);
	if (stat(path, &st) < 0) {	/* sxpick.h then starts in the home folder */
		path[0] = '\0';
		ldir[0] = '\0';
	}
	naming = 0;
	open_list();
	strcpy(path, keep);
	s = strrchr(keep, '/');
	if (stat(path, &st) == 0 && s && s[1])
		select_name(s + 1);
	draw_list();
	draw_save();
}

static void change_end(int use)
{
	if (use) {
		const char *p = picked();

		if (strlen(p) >= sizeof(path) || !dir_ok(p)) {
			say("You can't save in that folder: pick another");
			return;
		}
		strcpy(path, p);
		keep_dir();
	}
	naming = 0;
	listing = 0;
	draw_all();
	say(use ? "Scans are saved there from now on" : was_msg);
}

/* a new folder in the one that is open */
static void name_start(void)
{
	naming = 1;
	new_name[0] = '\0';
	field_init(&new_f, new_name, sizeof(new_name) - 1, 0);
	say("Type the new folder's name, then Make");
	draw_save();
	draw_buttons();
}

static void name_end(int make)
{
	char full[sizeof(ldir) + sizeof(new_name) + 2];

	if (make) {
		if (!new_name[0])
			return;
		snprintf(full, sizeof(full), "%s/%s", strcmp(ldir, "/") ? ldir : "", new_name);
		if (new_name[0] == '.') {
			say("A folder whose name starts with a dot is hidden: use another");
			return;
		}
		if (mkdir(full, 0755) < 0) {
			say(errno == EEXIST ? "That name is there already" :
			    errno == ENOSPC ? "The card is full" :
			    "You can't make a folder here");
			return;
		}
		read_dir();
		select_name(new_name);
		draw_list();
	}
	naming = 0;
	say(PICK_HINT);
	draw_save();
	draw_buttons();
}

static void list_mouse(GR_EVENT_BUTTON *e)
{
	static GR_TIMEOUT then;
	static int row = -1;
	int x = e->x, y = e->y, dbl;

	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		if (!naming)
			list_wheel((e->changebuttons & GR_BUTTON_SCROLLUP) != 0);
		return;
	}
	if (in_rect(x, y, CHG_X, BTN_Y, BTN_W, BTN_H)) {
		if (naming)
			name_end(0);
		else
			change_end(0);
	} else if (naming) {
		if (in_rect(x, y, CHG_X, SAVE_Y - 1, BTN_W, BTN_H))
			name_end(1);
		else if (in_rect(x, y, BOX_X, SAVE_Y, SAVE_W, BOX_H))
			field_click(&new_f, x - BOX_X - 2);
	} else if (in_rect(x, y, LAB_X, BTN_Y, BTN_W, BTN_H)) {
		change_end(1);
	} else if (in_rect(x, y, OPEN_X, BTN_Y, BTN_W, BTN_H)) {
		name_start();
	} else if (y < win_h) {
		int r = ltop + (y - LIST_TOP - 2) / ROW_H;

		dbl = r == row && e->time - then < 500;
		then = e->time;
		row = list_click(y, dbl) ? -1 : r;
		draw_save();
	}
}

static void list_type(int k)
{
	if (naming) {
		if (k == MWKEY_ENTER || k == '\n')
			name_end(1);
		else if (k == MWKEY_ESCAPE)
			name_end(0);
		else if (field_key(&new_f, k, "/"))
			draw_save();
	} else if (k == MWKEY_ESCAPE) {
		change_end(0);
	} else if (k == 'n' || k == 'N') {
		name_start();
	} else if (k == ' ') {
		change_end(1);
	} else {
		list_key(k);
		draw_save();
	}
}

static void click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y, i;

	GrSetFocus(win);
	if (listing) {
		list_mouse(e);
		return;
	}
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN))
		return;
	for (i = 0; i < nch; i++)
		if (in_rect(x, y, BOX_X, ROW_Y + i * CHOICE_H, BOX_W, BOX_H)) {
			if (scan_fd < 0)
				choice_popup(win, i, BOX_X, ROW_Y + i * CHOICE_H, BOX_W, BOX_H,
				             WIN_W, WIN_H);
			return;
		}
	if (in_rect(x, y, LAB_X, BTN_Y, BTN_W, BTN_H))
		do_scan();
	else if (in_rect(x, y, OPEN_X, BTN_Y, BTN_W, BTN_H))
		open_last();
	else if (in_rect(x, y, FOLD_X, BTN_Y, FOLD_W, BTN_H))
		open_folder();
	else if (in_rect(x, y, CHG_X, SAVE_Y - 1, BTN_W, BTN_H))
		change_dir();
	else if (in_rect(x, y, CHG_X, BTN_Y, BTN_W, BTN_H))
		quit();
}

static void key(int k)
{
	if (listing) {
		list_type(k);
		return;
	}
	switch (k) {
	case 'c': case 'C':
		change_dir();
		break;
	case MWKEY_ENTER: case '\n': case ' ':
		do_scan();
		break;
	case MWKEY_ESCAPE:
		quit();
	}
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	int fd, n;

	signal(SIGCHLD, SIG_IGN);	/* Files, from Open Folder */
	signal(SIGPIPE, SIG_IGN);
	fd = open(CONF_FILE, O_RDONLY);
	if (fd >= 0) {
		n = read(fd, server, sizeof(server) - 1);
		close(fd);
		server[n > 0 ? n : 0] = '\0';
		server[strcspn(server, " \r\n")] = '\0';
	}
	load_dir();
	if (argc > 1 && (!strcmp(argv[1], "-t") || !strcmp(argv[1], "-l")))
		return text_main(argc, argv);
	if (argc > 1)
		return usage();

	if (GrOpen() < 0) {
		fprintf(stderr, "sxscan: can't open Nano-X\n");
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
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE, "Scan",
	                    GR_ROOT_WINDOW_ID, -1, -1, WIN_W, WIN_H, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
	               GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_WHEEL);
	GrMapWindow(win);
	GrSetFocus(win);
	strcpy(msg, "Asking the PC for its scanners...");
	for (;;) {			/* the list once the window is up */
		GrGetNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_EXPOSURE && ev.exposure.wid == win)
			break;
		if (ev.type == GR_EVENT_TYPE_CLOSE_REQ)
			return 0;
	}
	draw_all();
	GrFlush();
	load_scanners();
	draw_choices();
	draw_buttons();

	for (;;) {
		if (ex_on)
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else
			GrGetNextEvent(&ev);
		n = choice_event(&ev);
		if (n >= 0) {		/* a new value from a list */
			if (n == 0) {	/* another scanner: its own choices */
				say("Asking the PC what this scanner can do...");
				load_options();
				draw_choices();
				say("Put the page on the scanner, then Scan");
			} else
				choice_draw(win, n, BOX_X, ROW_Y + n * CHOICE_H, BOX_W, BOX_H);
		}
		if (n != -1)
			continue;
		switch (ev.type) {
		case GR_EVENT_TYPE_TIMEOUT:
			expose_paint(draw_all);
			break;
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.wid == win)
				expose_add(&ev.exposure);
			break;
		case GR_EVENT_TYPE_FDINPUT:
			if (ev.fdinput.fd == scan_fd)
				scan_done();
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			click(&ev.button);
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
