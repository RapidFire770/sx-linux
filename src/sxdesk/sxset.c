/*
 * sxset - the SX-ELKS and SX-Linux Settings program.
 *
 * One window with a page for each kind of setting (tabs):
 *   Desktop    wallpaper and desktop colour, with a small picture of
 *              the screen
 *   Colors     colour scheme of title bars and highlights, with a preview
 *   Terminal   the colours new Terminal windows use
 *   Mouse      touchpad, PS/2 mouse or both (from the next restart);
 *              on SX-Linux also what a window drag shows (outline or the
 *              whole window)
 *   Date & Time  date, time, time zone, and setting the clock from the
 *              internet (nettime on SX-ELKS, ntpd on SX-Linux) at start
 *              or now
 *   Network    SX-Linux only: the address from the router (DHCP) or typed
 *              in by hand (/etc/sxnet.conf, sxnetconf.h), and whether it
 *              works now
 *   System     SX-Linux only: the version, the hardware and how full the
 *              disks are (sxinfo.h; the sxfetch command shows the same)
 *
 * OK saves and closes, Apply saves and stays open, Cancel closes without
 * saving. The settings are files described in sxconf.h. After saving,
 * sxset tells the desktop (sxdesk) to read them again; the desktop then
 * has the windows drawn in a new colour scheme.
 *
 * On SX-Linux the wallpaper, the colours, the Terminal's look, the sounds
 * and the window drag are the user's own, in their home folder. Whoever
 * isn't an administrator sees only those, and the System page.
 *
 *   sxset [desktop|colors|terminal|mouse|datetime|network|system]
 *                                                opens at that page
 *
 * Keys: Left/Right change page, Up/Down change the choice on the page,
 * Enter is OK, Esc is Cancel. On the Date & Time page the month and the
 * time zone are drop-down lists, the other numbers can be typed (click
 * one, or Tab), and an arrow held down repeats. On the Network page Tab
 * goes to the next address.
 *
 * SX-Linux differences are under #ifdef SXLINUX: the files of sxconf.h
 * take the place of /bootopts, the clock stays in UTC when the zone
 * changes (ntpd keeps it right), and a test run under a headless sxwin
 * never sets the PC's clock.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <time.h>
#include "nano-X.h"
#include "sxconf.h"
#include "sxpaint.h"
#include "sxopl.h"
#include "sxradio.h"
#ifdef SXLINUX
#include "sxnetconf.h"
#include "sxinfo.h"
#include "sxacct.h"
#include "icons.h"
static GR_GC_ID gc;
#include "sxfield.h"
#endif

#ifndef BINDIR
#ifdef SXLINUX
#define BINDIR		"/usr/bin/"
#else
#define BINDIR		"/bin/"
#endif
#endif

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)

#ifdef SXLINUX
#define WIN_W		424
#else
#define WIN_W		380
#endif
#define WIN_H		(PANEL_Y + PANEL_H + 8 + BTN_H + 8)
#define TAB_Y		6
#define TAB_H		20
#define PANEL_X		6
#define PANEL_Y		(TAB_Y + TAB_H)
#define PANEL_W		(WIN_W - 12)
#define PANEL_H		300
#define BTN_Y		(PANEL_Y + PANEL_H + 8)
#define BTN_W		75
#define BTN_H		23
#define ROW_H		14		/* list box line */

/* Desktop page: the screen picture, 1/5 size */
#define MON_SX		((WIN_W - MON_SW) / 2)
#define MON_SY		40
#define MON_SW		128
#define MON_SH		96
#define WALL_LX		16		/* wallpaper list */
#define WALL_LY		176
#define WALL_LW		150
#define SW_X		(WIN_W - 184)	/* colour swatches */
#define SW_Y		176
#define SW_PITCH	20
#define AUTO_Y		222		/* "wallpaper's colour" check box */
#define SND_Y		240		/* "play sounds" check box */

/* Appearance page */
#define TH_Y		(PANEL_Y + 114)	/* scheme radio buttons, 3 columns */
#define TH_ROW		18
#define TH_COLW		120
#define IT_Y		(PANEL_Y + 212)	/* the parts a custom scheme colours */
#define IT_ROW		16
#define IT_COLW		104
#define CS_X		232		/* their 16 colours */
#define CS_Y		IT_Y
#define CS_PITCH	17
#define TF_Y		(PANEL_Y + 268)	/* "large title bars" check box */

#ifdef SXLINUX
enum { P_DESKTOP, P_COLORS, P_TERMINAL, P_MOUSE, P_DATETIME, P_NETWORK, P_SYSTEM, NPAGES };
#else
enum { P_DESKTOP, P_COLORS, P_TERMINAL, P_MOUSE, P_DATETIME, NPAGES };
#endif
static const char *const page_names[NPAGES] = {
	"desktop", "colors", "terminal", "mouse", "datetime",
#ifdef SXLINUX
	"network", "system",
#endif
};
static const char *const tab_labels[NPAGES] = {
	"Desktop", "Appearance", "Terminal", "Mouse", "Date & Time",
#ifdef SXLINUX
	"Network", "System",
#endif
};
#ifdef SXLINUX
#define TAB_PAD		11		/* beside a tab's label, both sides */
#else
#define TAB_PAD		16
#endif

/* the parts of a scheme, in sxconf.h's TC_ order */
static const char *const part_labels[NTCOLS] = {
	"Title bar", "Title text", "Inactive bar", "Inactive text",
	"Selection", "Selected text" };
static int part;			/* the part the colours change */

/*
 * Time zones. TZ in /bootopts is "<name><hours west>", e.g. EST5, CET-1.
 * ELKS's libc reads only the hours, so summer time is a check box that
 * picks the zone's summer name and one hour less, e.g. EDT4.
 */
struct zone {
	const char *std, *dst;		/* TZ names */
	signed char east;		/* hours east of UTC */
	const char *label;
};
static const struct zone zones[] = {
	{ "HST",  "HDT",  -10, "Hawaii" },
	{ "AKST", "AKDT",  -9, "Alaska" },
	{ "PST",  "PDT",   -8, "Pacific (Vancouver, Los Angeles)" },
	{ "MST",  "MDT",   -7, "Mountain (Calgary, Denver)" },
	{ "CST",  "CDT",   -6, "Central (Winnipeg, Chicago)" },
	{ "EST",  "EDT",   -5, "Eastern (Toronto, New York)" },
	{ "AST",  "ADT",   -4, "Atlantic (Halifax)" },
	{ "BRT",  "BRST",  -3, "Buenos Aires, Sao Paulo" },
	{ "UTC",  "BST",    0, "UTC, London" },
	{ "CET",  "CEST",   1, "Central Europe (Paris, Berlin)" },
	{ "EET",  "EEST",   2, "Eastern Europe (Athens, Kyiv)" },
	{ "MSK",  "MSD",    3, "Moscow, Istanbul" },
	{ "GST",  "GDT",    4, "Dubai" },
	{ "PKT",  "PKST",   5, "Pakistan" },
	{ "ICT",  "ICST",   7, "Bangkok, Jakarta" },
	{ "AWST", "AWDT",   8, "China, Singapore, Perth" },
	{ "JST",  "JDT",    9, "Japan, Korea" },
	{ "AEST", "AEDT",  10, "Sydney, Melbourne" },
	{ "NZST", "NZDT",  12, "New Zealand" },
};
#define NZONES		((int)(sizeof(zones) / sizeof(zones[0])))
#define ZONE_UTC	8

static const char *const mon_names[12] = {
	"January", "February", "March", "April", "May", "June", "July",
	"August", "September", "October", "November", "December" };

static const char *const looks[3] = { "white", "black", "green" };
static const char *const look_labels[3] = {
	"Black text on white", "White text on black", "Green text on black" };
static const GR_COLOR look_fg[3] = { GR_RGB(0, 0, 0), GR_RGB(255, 255, 255), GR_RGB(0, 255, 0) };
static const GR_COLOR look_bg[3] = { GR_RGB(255, 255, 255), GR_RGB(0, 0, 0), GR_RGB(0, 0, 0) };

static const char *const mice[3] = { "both", "touchpad", "ps2" };
static const char *const mouse_labels[3] = {
	"Touchpad and PS/2 mouse", "Touchpad only", "PS/2 mouse only" };

enum { B_OK, B_CANCEL, B_APPLY };
static const char *const btn_labels[3] = { "OK", "Cancel", "Apply" };

#define MAXWALLS	5
static char walls[MAXWALLS][12];	/* walls[0] is "none" */
static int nwalls;

/* the choices on screen, and as last saved */
struct choice {
	int wall, color, theme, look, mouse;
	int zone, dst, net;
	int sound;		/* desktop sounds (sxopl.h) */
	int drag;		/* SX-Linux: 1 = a drag moves the whole window */
	unsigned char cols[NTCOLS];	/* the scheme's colours (sxconf.h) */
	int titlefont;		/* 1: large bold title bars */
	int termfont;		/* 1: the Terminal's large text */
#ifdef SXLINUX
	struct netconf net4;	/* the network card's addresses */
#endif
};
static struct choice cur, saved;

/* the date and time on the Date & Time page; they follow the clock
 * until the user changes one */
static int dt_year, dt_mon, dt_day, dt_hour, dt_min;
static int dt_edited;
static char dt_status[48];

static GR_WINDOW_ID win;
#ifndef SXLINUX
static GR_GC_ID gc;
#endif
static int page;
static int btn_down = -1;		/* button held down */
static int scr_w = 640, scr_h = 480;

/* ---------- drawing helpers ---------- */

static void fill(GR_COLOR col, int x, int y, int w, int h)
{
	GrSetGCForeground(gc, col);
	GrFillRect(win, gc, x, y, w, h);
}

static void hline(GR_COLOR col, int x0, int x1, int y)
{
	GrSetGCForeground(gc, col);
	GrLine(win, gc, x0, y, x1, y);
}

static void vline(GR_COLOR col, int x, int y0, int y1)
{
	GrSetGCForeground(gc, col);
	GrLine(win, gc, x, y0, x, y1);
}

static void box3d(int x, int y, int w, int h, GR_COLOR tl, GR_COLOR br)
{
	hline(tl, x, x + w - 2, y);
	vline(tl, x, y, y + h - 2);
	hline(br, x, x + w - 1, y + h - 1);
	vline(br, x + w - 1, y, y + h - 1);
}

static void window_edge(int x, int y, int w, int h)
{
	box3d(x, y, w, h, C_FACE, C_BLACK);
	box3d(x + 1, y + 1, w - 2, h - 2, C_WHITE, C_DKGRAY);
}

/* a button's: the white line is the outer one */
static void raised(int x, int y, int w, int h)
{
	box3d(x, y, w, h, C_WHITE, C_BLACK);
	box3d(x + 1, y + 1, w - 2, h - 2, C_FACE, C_DKGRAY);
}

static void sunken(int x, int y, int w, int h)
{
	box3d(x, y, w, h, C_DKGRAY, C_WHITE);
	box3d(x + 1, y + 1, w - 2, h - 2, C_BLACK, C_FACE);
}

static int text_width(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, -1, GR_TFASCII, &w, &h, &b);
	return w;
}

static void text(GR_COLOR col, int x, int y, const char *s)
{
	GrSetGCForeground(gc, col);
	GrText(win, gc, x, y, (void *)s, -1, GR_TFASCII | GR_TFTOP);
}

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

/* 12x12 radio button (sxradio.h) */
static void radio(int x, int y, int on)
{
	sx_radio(win, gc, x, y, on);
}

/* a radio button and its label; returns the row's height */
static void radio_item(int x, int y, const char *label, int on)
{
	radio(x, y + 1, on);
	text(C_BLACK, x + 18, y, label);
}

/* 13x13 check box */
static void checkbox(int x, int y, int on)
{
	int k;

	sunken(x, y, 13, 13);
	fill(C_WHITE, x + 2, y + 2, 9, 9);
	if (on) {
		for (k = 0; k < 3; k++)
			vline(C_BLACK, x + 3 + k, y + 5 + k, y + 7 + k);
		for (k = 0; k < 4; k++)
			vline(C_BLACK, x + 6 + k, y + 6 - k, y + 8 - k);
	}
}

/* ---------- who is it ---------- */

#ifdef SXLINUX
static int admin;		/* may change the computer's settings too */

/*
 * Settings is setuid root, for everybody (rcS). The first thing it does is
 * to give root up: for good, unless root or a member of wheel runs it. For
 * those as_root(1) takes it back around what only root may do; a person's
 * own settings are always written with their own rights, in their home.
 */
static void as_root(int on)
{
	if (admin && seteuid(on ? 0 : getuid()) < 0 && !on)
		_exit(1);		/* never go on as root by mistake */
}

static void who_is_it(void)
{
	char name[40];

	admin = geteuid() == 0 &&
		(getuid() == 0 || (uid_name(getuid(), name, sizeof(name)) && in_wheel(name)));
	if (!admin && (setgid(getgid()) < 0 || setuid(getuid()) < 0 ||
		       geteuid() != getuid()))
		_exit(1);
	as_root(0);
}

/* the clock and the network are the computer's: only administrators see
 * those pages */
static int page_there(int p)
{
	return p >= 0 && p < NPAGES && (admin || (p != P_DATETIME && p != P_NETWORK));
}
#else
#define admin		1
#define as_root(on)	((void)0)
#define page_there(p)	((p) >= 0 && (p) < NPAGES)
#endif

/* ---------- settings files ---------- */

static int word_index(const char *word, const char *const *list, int n)
{
	int i;

	for (i = 0; i < n; i++)
		if (!strcmp(word, list[i]))
			return i;
	return 0;
}

static void find_walls(void)
{
	DIR *d;
	struct dirent *e;
	int n;

	strcpy(walls[0], "none");
	nwalls = 1;
	d = opendir(WALL_DIR);
	if (!d)
		return;
	while ((e = readdir(d)) != NULL && nwalls < MAXWALLS) {
		n = strlen(e->d_name);
		if (n > 4 && n - 4 < (int)sizeof(walls[0]) &&
		    !strcmp(e->d_name + n - 4, ".sxw")) {
			char name[12];
			int k;
			memcpy(name, e->d_name, n - 4);
			name[n - 4] = '\0';
			/* keep them in alphabetical order */
			for (k = nwalls; k > 1 && strcmp(walls[k - 1], name) > 0; k--)
				strcpy(walls[k], walls[k - 1]);
			strcpy(walls[k], name);
			nwalls++;
		}
	}
	closedir(d);
}

/* which mouse /bootopts asks for, as setmouse writes it */
static int read_mouse(void)
{
#ifdef SXLINUX
	char word[12] = "both";

	load_word(MOUSE_FILE, word, sizeof(word));
	return word_index(word, mice, 3);
#else
	static char buf[1024];
	char *p;
	int fd = open("/bootopts", O_RDONLY), n, m = 0;

	if (fd < 0)
		return 0;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return 0;
	buf[n] = '\0';
	for (p = buf; *p; ) {
		if (!strncmp(p, "MOUSE_PS2=none", 14))
			m = 1;
		else if (!strncmp(p, "MOUSE_TYPE=ps2", 14))
			m = 2;
		while (*p && *p != '\n')
			p++;
		if (*p)
			p++;
	}
	return m;
#endif
}

/* which zone the TZ= in /bootopts is; UTC when there is none */
static void load_zone(void)
{
	char tz[TZ_SIZE], name[8];
	int i, n, k;

	cur.zone = ZONE_UTC;
	cur.dst = 0;
	load_tz(tz, sizeof(tz));
	if (!tz[0])
		return;
	{
		/* show times in it, whoever started us */
		static char env[TZ_SIZE + 3];
		snprintf(env, sizeof(env), "TZ=%s", tz);
		putenv(env);
		tzset();
	}
	for (k = 0; k < 7 && ((tz[k] >= 'A' && tz[k] <= 'Z') || (tz[k] >= 'a' && tz[k] <= 'z')); k++)
		name[k] = tz[k];
	name[k] = '\0';
	n = atoi(tz + k);
	for (i = 0; i < NZONES; i++) {
		if (!strcmp(name, zones[i].std) && n == -zones[i].east) {
			cur.zone = i;
			return;
		}
		if (!strcmp(name, zones[i].dst) && n == -zones[i].east - 1) {
			cur.zone = i;
			cur.dst = 1;
			return;
		}
	}
	for (i = 0; i < NZONES; i++)	/* a name we don't know: by the hours */
		if (n == -zones[i].east)
			cur.zone = i;
}

static void zone_tz(const struct choice *c, char *buf, int size)
{
	const struct zone *z = &zones[c->zone];

	if (c->dst)
		snprintf(buf, size, "%s%d", z->dst, -z->east - 1);
	else
		snprintf(buf, size, "%s%d", z->std, -z->east);
}

/* replace (or add) the TZ= line in /bootopts */
static int save_tz(const char *tz)
{
#ifdef SXLINUX
	save_word(TZ_FILE, tz);		/* /etc/profile reads it */
	return 0;
#else
	static char in[1024], out[1100];
	char *p, *e;
	int fd, n, len = 0, done = 0;

	fd = open(BOOTOPTS, O_RDONLY);
	if (fd < 0)
		return -1;
	n = read(fd, in, sizeof(in) - 1);
	close(fd);
	if (n < 0)
		return -1;
	in[n] = '\0';
	for (p = in; *p; p = e) {
		e = strchr(p, '\n');
		e = e ? e + 1 : p + strlen(p);
		if (!done && (!strncmp(p, "TZ=", 3) || !strncmp(p, "#TZ=", 4))) {
			len += snprintf(out + len, sizeof(out) - len, "TZ=%s\n", tz);
			done = 1;
			continue;
		}
		if (!strncmp(p, "TZ=", 3))
			continue;		/* only one */
		memcpy(out + len, p, e - p);
		len += e - p;
	}
	if (!done)
		len += snprintf(out + len, sizeof(out) - len, "TZ=%s\n", tz);
	if (len > 1023)			/* the kernel reads at most 1023 bytes */
		return -1;
	fd = open(BOOTOPTS, O_WRONLY | O_TRUNC);
	if (fd < 0)
		return -1;
	write(fd, out, len);
	close(fd);
	sync();
	return 0;
#endif
}

static void set_tz_env(const struct choice *c)
{
	static char env[28];

	strcpy(env, "TZ=");
	zone_tz(c, env + 3, sizeof(env) - 3);
	putenv(env);
	tzset();
}

/* the date and time fields from the clock */
static void dt_from_clock(void)
{
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);

	dt_year = tm->tm_year + 1900;
	dt_mon = tm->tm_mon;
	dt_day = tm->tm_mday;
	dt_hour = tm->tm_hour;
	dt_min = tm->tm_min;
}

static int days_in(int y, int m)
{
	static const char d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

	if (m == 1 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
		return 29;
	return d[m];
}

/*
 * set the system clock (and the hardware clock, in UTC). Only on ELKS:
 * a test build on a PC must not change the PC's clock.
 */
static int run_wait(const char *path, const char *a1, const char *a2);
static void set_system_time(long t)
{
#ifdef ELKS
	struct timeval tv;

	tv.tv_sec = t;
	tv.tv_usec = 0;
	if (settimeofday(&tv, NULL) == 0)
		run_wait("/bin/clock", "-w", "-u");
#elif defined(SXLINUX)
	struct timeval tv;

	if (getenv("SXWIN_HEADLESS")) {	/* a test run on a PC */
		fprintf(stderr, "sxset: would set the clock to %ld\n", t);
		return;
	}
	tv.tv_sec = t;
	tv.tv_usec = 0;
	if (settimeofday(&tv, NULL) == 0)
		run_wait("/sbin/hwclock", "-w", "-u");
#else
	fprintf(stderr, "sxset: would set the clock to %ld\n", t);
#endif
}

/* days from 1970-01-01 to y-m-d, m 1-12 */
static long days_from_civil(int y, int m, int d)
{
	long era, yoe, doy, doe;

	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097L + doe - 719468L;
}

/* run a program and wait for it; its output goes nowhere */
static int run_wait(const char *path, const char *a1, const char *a2)
{
	int pid = vfork(), st = -1;

	if (pid == 0) {
		int fd = open("/dev/null", O_WRONLY);
		if (fd >= 0) {
			dup2(fd, 1);
			dup2(fd, 2);
		}
		execl(path, path, a1, a2, (char *)NULL);
		_exit(127);
	}
	if (pid < 0)
		return -1;
	if (waitpid(pid, &st, 0) < 0)
		return -1;
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* set the clock to the date and time fields, in the chosen zone */
static void set_clock(void)
{
#ifdef SXLINUX
	/* the C library knows when a zone with rules has summer time */
	struct tm tm;

	memset(&tm, 0, sizeof(tm));
	tm.tm_year = dt_year - 1900;
	tm.tm_mon = dt_mon;
	tm.tm_mday = dt_day;
	tm.tm_hour = dt_hour;
	tm.tm_min = dt_min;
	tm.tm_isdst = -1;
	set_system_time(mktime(&tm));
#else
	int east = zones[cur.zone].east + (cur.dst ? 1 : 0);

	set_system_time(days_from_civil(dt_year, dt_mon + 1, dt_day) * 86400L +
		dt_hour * 3600L + dt_min * 60L - east * 3600L);
#endif
}

static void load(void)
{
	char word[12];
	int i;

	find_walls();
	strcpy(word, WALL_DEFAULT);
	load_pref(WALL_PREF, word, sizeof(word));
	cur.wall = 0;
	for (i = 0; i < nwalls; i++)
		if (!strcmp(word, walls[i]))
			cur.wall = i;
	strcpy(word, "auto");
	load_pref(COLOR_PREF, word, sizeof(word));
	cur.color = parse_color(word);
	cur.theme = load_theme(cur.cols);
	cur.titlefont = load_title_font();
	strcpy(word, "small");
	load_pref(TERMFONT_PREF, word, sizeof(word));
	cur.termfont = !strcmp(word, "large");
	strcpy(word, "white");
	load_pref(LOOK_PREF, word, sizeof(word));
	cur.look = word_index(word, looks, 3);
	cur.mouse = read_mouse();
	load_zone();
	strcpy(word, "on");
	load_word(NETTIME_FILE, word, sizeof(word));
	cur.net = strcmp(word, "off") != 0;
	cur.sound = snd_on();
#ifdef SXLINUX
	strcpy(word, "outline");
	load_pref(DRAG_PREF, word, sizeof(word));
	cur.drag = !strcmp(word, "full");
	netconf_load(&cur.net4);
#endif
	saved = cur;
}

static int changed(void)
{
	return memcmp(&cur, &saved, sizeof(cur)) != 0 || dt_edited;
}

#ifdef SXLINUX
static void redraw_time_fields(void);
static void net_apply(void);
#endif

static void apply(void)
{
	char num[8];
	char *pid;

	if (!dt_edited)
		dt_from_clock();	/* in the zone that was in use */

	if (cur.wall != saved.wall)
		save_pref(WALL_PREF, walls[cur.wall]);
	if (cur.color != saved.color) {
		if (cur.color < 0)
			save_pref(COLOR_PREF, "auto");
		else {
			snprintf(num, sizeof(num), "%d", cur.color);
			save_pref(COLOR_PREF, num);
		}
	}
	if (cur.look != saved.look)
		save_pref(LOOK_PREF, looks[cur.look]);
#ifdef SXLINUX
	if (cur.mouse != saved.mouse) {
		as_root(1);
		save_word(MOUSE_FILE, mice[cur.mouse]);	/* rcS reads it */
		as_root(0);
	}
	if (cur.drag != saved.drag)
		save_pref(DRAG_PREF, cur.drag ? "full" : "outline");
	if (memcmp(&cur.net4, &saved.net4, sizeof(cur.net4)))
		net_apply();
#else
	if (cur.mouse != saved.mouse) {
		/* setmouse is a script: the kernel can't exec it, sh can */
		int pidm = vfork();
		if (pidm == 0) {
			int fd = open("/dev/null", O_WRONLY);
			if (fd >= 0) {
				dup2(fd, 1);
				dup2(fd, 2);
			}
			execl("/bin/sh", "sh", BINDIR "setmouse", mice[cur.mouse], (char *)NULL);
			_exit(1);
		}
		if (pidm > 0)
			waitpid(pidm, NULL, 0);
	}
#endif
	if (cur.theme != saved.theme || memcmp(cur.cols, saved.cols, NTCOLS) ||
	    cur.titlefont != saved.titlefont) {
		if (cur.theme == THEME_CUSTOM) {
			save_custom(cur.cols);
			save_pref(THEME_PREF, "custom");
		} else
			save_pref(THEME_PREF, themes[cur.theme].name);
		save_pref(TITLE_PREF, cur.titlefont ? "large" : "normal");
#ifndef SXLINUX			/* the desktop does it, see below */
		set_theme_colors(cur.cols);
		repaint_frames();
#endif
	}
	if (cur.sound != saved.sound) {
		save_pref(SOUND_PREF, cur.sound ? "on" : "off");
		if (cur.sound)
			snd_play("ding");	/* so the user hears it works */
	}
	if (cur.termfont != saved.termfont)
		save_pref(TERMFONT_PREF, cur.termfont ? "large" : "small");
	as_root(1);
	if (cur.net != saved.net) {
		save_word(NETTIME_FILE, cur.net ? "on" : "off");
#ifdef SXLINUX
		/* ntpd keeps the clock right while it runs: start or stop it */
		if (!getenv("SXWIN_HEADLESS")) {
			if (cur.net)
				run_wait("/usr/sbin/ntpd", "-p", NTP_SERVER);
			else
				run_wait("/usr/bin/killall", "ntpd", NULL);
		}
#endif
	}
	if (cur.zone != saved.zone || cur.dst != saved.dst) {
		char tz[16];
		zone_tz(&cur, tz, sizeof(tz));
		save_tz(tz);
		set_tz_env(&cur);
	}
	/*
	 * A new time, or a new zone: the clock is set so that the time shown
	 * (which the user sees and may have changed) is right in the zone.
	 */
	if (dt_edited)
		set_clock();
#ifndef SXLINUX			/* SX-Linux's clock is UTC, kept right by ntpd */
	else if (cur.zone != saved.zone || cur.dst != saved.dst) {
		/* same time on the clock face: move UTC by the zone change */
		int old_east = zones[saved.zone].east + saved.dst;
		int new_east = zones[cur.zone].east + cur.dst;
		set_system_time(time(NULL) + (old_east - new_east) * 3600L);
	}
#endif
	as_root(0);
	dt_edited = 0;
#ifdef SXLINUX
	/* the same UTC in another zone: show the new local time */
	if (page == P_DATETIME) {
		dt_from_clock();
		redraw_time_fields();
	}
#endif
	/* the desktop reads the files again */
	pid = getenv(PID_ENV);
	if (pid && atoi(pid) > 1)
		kill(atoi(pid), SIGUSR1);
	saved = cur;
}

/* ---------- Desktop page ---------- */

/* a wallpaper's header: size, background colour, flags; 0 if none */
static int wall_header(int i, int *w, int *h, int *bg, int *flags)
{
	char path[40];
	unsigned char hdr[10];
	int fd, ok = 0;

	*bg = 3;			/* teal, as the desktop uses */
	*flags = 0;
	if (i <= 0)
		return -1;
	snprintf(path, sizeof(path), WALL_DIR "%s.sxw", walls[i]);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return -1;
	if (read(fd, hdr, 10) == 10 && !memcmp(hdr, "SXW1", 4)) {
		*w = hdr[4] | (hdr[5] << 8);
		*h = hdr[6] | (hdr[7] << 8);
		*bg = hdr[8] & 15;
		*flags = hdr[9];
		ok = 1;
	}
	if (!ok) {
		close(fd);
		return -1;
	}
	return fd;
}

/* the desktop colour number a choice gives */
static int desk_color_num(const struct choice *c)
{
	int w, h, bg, flags, fd;

	if (c->color >= 0)
		return c->color;
	fd = wall_header(c->wall, &w, &h, &bg, &flags);
	if (fd >= 0)
		close(fd);
	return bg;
}

static GR_COLOR desk_color_of(const struct choice *c)
{
	return ega_cols[desk_color_num(c)];
}

/*
 * the wallpaper at 1/5 size: every 5th pixel of every 5th row (of a
 * wallpaper drawn 2x2, every 5th half pixel)
 */
#define PIC_WORDS	(MON_SW / 16)
static void draw_screen_picture(void)
{
	static unsigned char row[160];
	static GR_BITMAP bits[16][8 * PIC_WORDS];
	int w, h, bg, flags, fd, sc;
	int scale = scr_w / MON_SW;
	int pw, ph, px0, py0, rb, y, n, r, x, c;
	unsigned int seen;

	if (scale < 1)
		scale = 1;
	fill(desk_color_of(&cur), MON_SX, MON_SY, MON_SW, MON_SH);
	fd = wall_header(cur.wall, &w, &h, &bg, &flags);
	if (fd >= 0) {
		/* stars, as sxdesk draws them, when the background is the wallpaper's */
		if ((flags & 1) && (cur.color < 0 || cur.color == bg)) {
			unsigned int rr = 12345;
			int i, sx, sy;
			for (i = 0; i < 90; i++) {
				rr = rr * 25173U + 13849U;
				sx = (rr >> 4) % scr_w;
				rr = rr * 25173U + 13849U;
				sy = (rr >> 4) % (scr_h - 28);
				GrSetGCForeground(gc, (i & 3) ? C_DKGRAY : C_WHITE);
				GrPoint(win, gc, MON_SX + sx / scale, MON_SY + sy / scale);
			}
		}
		sc = (flags & 2) ? 2 : 1;
		pw = w * sc / scale;
		ph = h * sc / scale;
		rb = (w + 1) / 2;
		px0 = MON_SX + (scr_w - w * sc) / 2 / scale;
		py0 = MON_SY + (scr_h - 28 - h * sc) / 2 / scale;
		if (pw > MON_SW)
			pw = MON_SW;
		if (rb > (int)sizeof(row))
			ph = 0;
		for (y = 0; y < ph; y += n) {
			n = ph - y < 8 ? ph - y : 8;
			seen = 0;
			for (r = 0; r < n; r++) {
				lseek(fd, 10L + (long)((y + r) * scale / sc) * rb, SEEK_SET);
				if (read(fd, row, rb) != rb)
					break;
				for (x = 0; x < pw; x++) {
					int sx = x * scale / sc;
					int v = (sx & 1) ? (row[sx >> 1] & 15) : (row[sx >> 1] >> 4);
					if (!(seen & (1U << v))) {
						seen |= 1U << v;
						memset(bits[v], 0, sizeof(bits[0]));
					}
					bits[v][r * PIC_WORDS + (x >> 4)] |= 0x8000 >> (x & 15);
				}
			}
			seen &= ~(1U << bg);	/* the desktop colour shows there */
			for (c = 0; c < 16; c++) {
				if (!(seen & (1U << c)))
					continue;
				GrSetGCForeground(gc, ega_cols[c]);
				GrBitmap(win, gc, px0, py0 + y, MON_SW, n, bits[c]);
			}
		}
		close(fd);
	}
	/* the taskbar and its Start button */
	fill(C_FACE, MON_SX, MON_SY + MON_SH - 6, MON_SW, 6);
	hline(C_WHITE, MON_SX, MON_SX + MON_SW - 1, MON_SY + MON_SH - 6);
	fill(C_DKGRAY, MON_SX + 1, MON_SY + MON_SH - 4, 11, 3);
}

static void draw_monitor(void)
{
	/* case, screen, stand */
	window_edge(MON_SX - 10, MON_SY - 8, MON_SW + 20, MON_SH + 18);
	sunken(MON_SX - 2, MON_SY - 2, MON_SW + 4, MON_SH + 4);
	fill(C_FACE, MON_SX + MON_SW / 2 - 20, MON_SY + MON_SH + 10, 40, 4);
	window_edge(MON_SX + MON_SW / 2 - 34, MON_SY + MON_SH + 14, 68, 6);
	draw_screen_picture();
}

static void draw_wall_list(void)
{
	int i, y;
	char label[12];
	GR_COLOR hl = ega_cols[saved.cols[TC_SEL]];

	sunken(WALL_LX, WALL_LY, WALL_LW, MAXWALLS * ROW_H + 4);
	fill(C_WHITE, WALL_LX + 2, WALL_LY + 2, WALL_LW - 4, MAXWALLS * ROW_H);
	for (i = 0; i < nwalls; i++) {
		y = WALL_LY + 2 + i * ROW_H;
		strcpy(label, i ? walls[i] : "(None)");
		if (label[0] >= 'a' && label[0] <= 'z')
			label[0] -= 'a' - 'A';
		if (i == cur.wall)
			fill(hl, WALL_LX + 2, y, WALL_LW - 4, ROW_H);
		text(i == cur.wall ? ega_cols[saved.cols[TC_SELTEXT]] : C_BLACK,
		     WALL_LX + 5, y, label);
	}
}

static void draw_swatches(void)
{
	int c, x, y;

	for (c = 0; c < 16; c++) {
		x = SW_X + (c & 7) * SW_PITCH;
		y = SW_Y + (c >> 3) * SW_PITCH;
		/* the chosen one has a black frame round it */
		box3d(x - 2, y - 2, 20, 20, c == cur.color ? C_BLACK : C_FACE,
			c == cur.color ? C_BLACK : C_FACE);
		sunken(x, y, 16, 16);
		fill(ega_cols[c], x + 2, y + 2, 12, 12);
	}
	checkbox(SW_X, AUTO_Y, cur.color < 0);
	text(C_BLACK, SW_X + 19, AUTO_Y, "Wallpaper's own colour");
}

static void draw_sound_box(void)
{
	checkbox(SW_X, SND_Y, cur.sound);
	text(C_BLACK, SW_X + 19, SND_Y, "Play desktop sounds");
}

static void draw_desktop_page(void)
{
	draw_monitor();
	text(C_BLACK, WALL_LX, WALL_LY - 16, "Wallpaper:");
	draw_wall_list();
	text(C_BLACK, SW_X - 2, SW_Y - 16, "Background colour:");
	draw_swatches();
	draw_sound_box();
}

/* ---------- Appearance page ---------- */

#ifdef SXLINUX
static GR_FONT_ID bold_font;		/* SystemBold, for large title bars */
#endif

static void mini_window(int x, int y, int w, int h, GR_COLOR cap, GR_COLOR capt,
	const char *title)
{
	window_edge(x, y, w, h);
	fill(C_FACE, x + 2, y + 2, w - 4, h - 4);
	fill(cap, x + 3, y + 3, w - 6, 16);
#ifdef SXLINUX
	if (cur.titlefont) {
		GrSetGCFont(gc, bold_font);
		text(capt, x + 6, y + 3, title);
		GrSetGCFont(gc, 0);
		return;
	}
#endif
	text(capt, x + 6, y + 4, title);
	text(capt, x + 7, y + 4, title);
}

#define PV_Y		(PANEL_Y + 8)	/* the preview */
#define PV_H		84
#define PV_AX		110		/* the active window in it */
#define PV_AY		(PV_Y + 22)
#define PV_AW		230

static GR_COLOR part_col(int p)
{
	return ega_cols[cur.cols[p]];
}

static void draw_colors_preview(void)
{
	sunken(16, PV_Y, PANEL_W - 20, PV_H);
	fill(desk_color_of(&saved), 18, PV_Y + 2, PANEL_W - 24, PV_H - 4);
	mini_window(30, PV_Y + 4, 200, 44, part_col(TC_IBAR), part_col(TC_ITEXT),
		"Inactive window");
	mini_window(PV_AX, PV_AY, PV_AW, 56, part_col(TC_BAR), part_col(TC_TEXT),
		"Active window");
	sunken(PV_AX + 6, PV_AY + 21, PV_AW - 12, 31);
	fill(C_WHITE, PV_AX + 8, PV_AY + 23, PV_AW - 16, 27);
	text(C_BLACK, PV_AX + 12, PV_AY + 23, "Normal text");
	fill(part_col(TC_SEL), PV_AX + 8, PV_AY + 37, PV_AW - 16, 13);
	text(part_col(TC_SELTEXT), PV_AX + 12, PV_AY + 37, "Selected item");
}

/* the part of the preview at (x, y), or -1 */
static int preview_part(int x, int y)
{
	if (in_rect(x, y, PV_AX + 8, PV_AY + 37, PV_AW - 16, 13))
		return TC_SEL;
	if (in_rect(x, y, PV_AX + 3, PV_AY + 3, PV_AW - 6, 16))
		return TC_BAR;
	if (in_rect(x, y, 33, PV_Y + 7, 194, 16) && !in_rect(x, y, PV_AX, PV_AY, PV_AW, 56))
		return TC_IBAR;
	return -1;
}

static void theme_pos(int i, int *x, int *y)
{
	*x = 20 + (i / 4) * TH_COLW;
	*y = TH_Y + (i % 4) * TH_ROW;
}

static void draw_theme_list(void)
{
	int i, x, y;

	fill(C_FACE, 16, TH_Y - 2, PANEL_W - 20, 4 * TH_ROW);
	for (i = 0; i <= NTHEMES; i++) {
		const unsigned char *c = i < NTHEMES ? themes[i].col : cur.cols;

		theme_pos(i, &x, &y);
		/* a chip of the scheme's title bar colour, then its name */
		radio(x, y + 1, i == cur.theme);
		sunken(x + 18, y, 14, 14);
		fill(ega_cols[c[TC_BAR]], x + 20, y + 2, 10, 10);
		text(C_BLACK, x + 38, y, i < NTHEMES ? themes[i].label : "Your own");
	}
}

static void part_pos(int i, int *x, int *y)
{
	*x = 20 + (i & 1) * IT_COLW;
	*y = IT_Y + (i >> 1) * IT_ROW;
}

static void swatch_pos(int c, int *x, int *y)
{
	*x = CS_X + (c & 7) * CS_PITCH;
	*y = CS_Y + (c >> 3) * (CS_PITCH + 1);
}

/* the parts and the colours: the chosen part's colour has a black frame */
static void draw_parts(void)
{
	int i, x, y;

	fill(C_FACE, 16, IT_Y - 2, PANEL_W - 20, 3 * IT_ROW + 4);
	for (i = 0; i < NTCOLS; i++) {
		part_pos(i, &x, &y);
		radio_item(x, y + 1, part_labels[i], i == part);
	}
	for (i = 0; i < 16; i++) {
		swatch_pos(i, &x, &y);
		if (i == cur.cols[part]) {
			GrSetGCForeground(gc, C_BLACK);
			GrRect(win, gc, x - 2, y - 2, 18, 18);
		}
		sunken(x, y, 14, 14);
		fill(ega_cols[i], x + 2, y + 2, 10, 10);
	}
}

static void draw_title_box(void)
{
	fill(C_FACE, 16, TF_Y - 2, PANEL_W - 20, 18);
	checkbox(20, TF_Y, cur.titlefont);
	text(C_BLACK, 40, TF_Y, "Large, bold title bars");
}

static void draw_colors_page(void)
{
	draw_colors_preview();
	text(C_BLACK, 16, TH_Y - 17, "Colour scheme:");
	draw_theme_list();
	text(C_BLACK, 16, IT_Y - 19, "Your own: click a part, then a colour.");
	draw_parts();
	draw_title_box();
}

/* a click on the Appearance page */
static void colors_click(int x, int y)
{
	int i, px, py;

	i = preview_part(x, y);
	if (i >= 0 && i != part) {
		part = i;
		draw_parts();
		return;
	}
	for (i = 0; i <= NTHEMES; i++) {
		theme_pos(i, &px, &py);
		if (in_rect(x, y, px, py - 2, TH_COLW - 4, TH_ROW)) {
			cur.theme = i;
			if (i < NTHEMES)
				memcpy(cur.cols, themes[i].col, NTCOLS);
		}
	}
	for (i = 0; i < NTCOLS; i++) {
		part_pos(i, &px, &py);
		if (in_rect(x, y, px, py - 1, IT_COLW - 4, IT_ROW) && i != part) {
			part = i;
			draw_parts();
			return;
		}
	}
	for (i = 0; i < 16; i++) {
		swatch_pos(i, &px, &py);
		if (in_rect(x, y, px - 1, py - 1, CS_PITCH, CS_PITCH + 1) &&
		    cur.cols[part] != i) {
			cur.cols[part] = i;
			cur.theme = THEME_CUSTOM;
		}
	}
	if (in_rect(x, y, 18, TF_Y - 2, 180, 17))
		cur.titlefont = !cur.titlefont;
}

/* ---------- Terminal and Mouse pages ---------- */

#define LOOK_Y		(PANEL_Y + 20)
#define LOOK_ROW	50

#ifdef SXLINUX
#define TS_Y		(LOOK_Y + 3 * LOOK_ROW + 8)	/* text size */
#define TS_ROW		38
static const char *const size_labels[2] = { "Small text", "Large text" };
static const char *const size_notes[2] = {
	"6 x 13, 80 columns", "8 x 16, 76 columns" };
static GR_FONT_ID term_fonts[2];	/* SystemFixed, Fixed8x16 */

static void draw_size_choice(void)
{
	int i, y;

	for (i = 0; i < 2; i++) {
		y = TS_Y + i * TS_ROW;
		fill(C_FACE, 16, y, 190, TS_ROW - 4);
		radio_item(24, y + 2, size_labels[i], i == cur.termfont);
		text(C_DKGRAY, 42, y + 16, size_notes[i]);
		sunken(210, y, 140, TS_ROW - 4);
		fill(look_bg[cur.look], 212, y + 2, 136, TS_ROW - 8);
		GrSetGCFont(gc, term_fonts[i]);
		text(look_fg[cur.look], 216, y + 4, "# ls /bin");
		GrSetGCFont(gc, 0);
	}
}
#endif

static void draw_terminal_page(void)
{
	int i, y;

	for (i = 0; i < 3; i++) {
		y = LOOK_Y + i * LOOK_ROW;
		radio_item(24, y + 10, look_labels[i], i == cur.look);
		sunken(210, y, 140, 36);
		fill(look_bg[i], 212, y + 2, 136, 32);
		text(look_fg[i], 216, y + 4, "# ls /bin");
		text(look_fg[i], 216, y + 18, "cat  cp  date  ls");
	}
#ifdef SXLINUX
	draw_size_choice();
	text(C_BLACK, 24, PANEL_Y + PANEL_H - 42, "Terminal windows opened from now on");
	text(C_BLACK, 24, PANEL_Y + PANEL_H - 26, "use the colours and the size you pick.");
#else
	text(C_BLACK, 24, PANEL_Y + PANEL_H - 50, "Terminal windows opened from now on");
	text(C_BLACK, 24, PANEL_Y + PANEL_H - 34, "use the colours you pick.");
#endif
}

#define MOUSE_Y		(PANEL_Y + 24)
#define MOUSE_ROW	26

#ifdef SXLINUX
#define DRAG_Y		(MOUSE_Y + (admin ? 150 : 22))	/* "Dragging a window
							   shows" choices */
#define DRAG_ROW	22
static const char *const drag_labels[2] = {
	"An outline (quicker)", "The whole window" };
#endif

static void draw_mouse_page(void)
{
	int i;

	if (admin) {
		text(C_BLACK, 24, MOUSE_Y, "Use for pointing:");
		for (i = 0; i < 3; i++)
			radio_item(32, MOUSE_Y + 26 + i * MOUSE_ROW, mouse_labels[i],
				   i == cur.mouse);
	}
#ifdef SXLINUX
	if (admin) {
		text(C_BLACK, 24, MOUSE_Y + 100,
		     "The pointing choice counts from the next restart.");
		hline(C_DKGRAY, 16, PANEL_X + PANEL_W - 12, DRAG_Y - 34);
		hline(C_WHITE, 16, PANEL_X + PANEL_W - 12, DRAG_Y - 33);
	}
	text(C_BLACK, 24, DRAG_Y - 22, "Dragging a window by its title bar shows:");
	for (i = 0; i < 2; i++)
		radio_item(32, DRAG_Y + i * DRAG_ROW, drag_labels[i], i == cur.drag);
#else
	text(C_BLACK, 24, MOUSE_Y + 120, "The mouse setting is used from the next");
	text(C_BLACK, 24, MOUSE_Y + 136, "restart (Start > Shut Down... > Restart).");
	text(C_BLACK, 24, MOUSE_Y + 160, "\"Touchpad only\" frees the PS/2 port.");
#endif
}

/* ---------- Date & Time page ---------- */

#define DT_Y0		(PANEL_Y + 16)
#define SPIN_H		20
#define NSPINS		7
enum { S_MON, S_DAY, S_YEAR, S_HOUR, S_MIN, S_AMPM, S_ZONE };
static const short spin_x[NSPINS] = { 70, 180, 226, 70, 124, 174, 20 };
static const short spin_y[NSPINS] = { 0, 0, 0, 30, 30, 30, 84 };
static const short spin_w[NSPINS] = { 104, 40, 60, 46, 46, 50, 330 };
#define IS_LIST(i)	((i) == S_MON || (i) == S_ZONE)	/* drop-down lists */
#define DST_Y		(DT_Y0 + 112)
#define NET_Y		(DT_Y0 + 150)
#define NOW_X		268
#define NOW_W		80
#define SB_W		16		/* drop-down list scroll bar */
#define REP_SCROLL	NSPINS		/* rep_f: a scroll bar arrow held */

/* the events the window gets; the mouse moves too while a list is open */
#define EVMASK	(GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN | GR_EVENT_MASK_WHEEL | \
	GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN | GR_EVENT_MASK_CLOSE_REQ)

/* a number being typed into a field */
static int edit_f = -1;			/* the field, -1 none */
static char edit_buf[6];
static int edit_fresh;			/* the next digit replaces the number */

/* the open drop-down list */
static int drop_f = -1;			/* S_MON or S_ZONE, -1 closed */
static int drop_top;			/* first item shown */
static int drop_hl;			/* highlighted item */
static int drop_drag = -1;		/* dragging the thumb: offset in it */

/* an arrow held down repeats */
static int rep_f = -1, rep_dir, rep_count;

static int apply_drawn = -1;		/* Apply drawn enabled (1) or grey */

static void draw_page(void);
#ifdef SXLINUX
static void set_page(int p);
static void draw_network_page(void);
#endif
static void draw_button(int b);

/* Apply turns grey or black only when that changes */
static void update_apply(void)
{
	if (changed() != apply_drawn)
		draw_button(B_APPLY);
}

static void zone_label(int z, char *buf, int size)
{
	int east = zones[z].east;

	snprintf(buf, size, "(UTC%c%02d:00) %s", east < 0 ? '-' : '+',
		east < 0 ? -east : east, zones[z].label);
}

static void field_string(int i, char *buf, int size)
{
	switch (i) {
	case S_MON:	snprintf(buf, size, "%s", mon_names[dt_mon]); break;
	case S_DAY:	snprintf(buf, size, "%d", dt_day); break;
	case S_YEAR:	snprintf(buf, size, "%d", dt_year); break;
	case S_HOUR:	snprintf(buf, size, "%d", dt_hour % 12 ? dt_hour % 12 : 12); break;
	case S_MIN:	snprintf(buf, size, "%02d", dt_min); break;
	case S_AMPM:	snprintf(buf, size, "%s", dt_hour < 12 ? "AM" : "PM"); break;
	case S_ZONE:	zone_label(cur.zone, buf, size); break;
	}
}

/* a small black triangle, pointing up or down, centred in a 16 wide box */
static void triangle(int x, int y, int up)
{
	int k;

	for (k = 0; k < 4; k++)
		hline(C_BLACK, x + 8 - (up ? k : 3 - k), x + 8 + (up ? k : 3 - k), y + k);
}

static void small_arrow(int x, int y, int up)
{
	int k;

	raised(x, y, 14, 9);
	for (k = 0; k < 3; k++)
		hline(C_BLACK, x + 4 + k, x + 9 - k, up ? y + 6 - k : y + 2 + k);
}

/* the white part of a field: its value, or the number being typed */
static void field_text(int i)
{
	int x = spin_x[i], y = DT_Y0 + spin_y[i];
	int iw = spin_w[i] - (IS_LIST(i) ? 20 : 18);
	char buf[48];

	fill(C_WHITE, x + 2, y + 2, iw, SPIN_H - 4);
	if (i == edit_f && !edit_fresh) {
		if (edit_buf[0])
			text(C_BLACK, x + 5, y + 3, edit_buf);
		vline(C_BLACK, x + 6 + text_width(edit_buf), y + 4, y + SPIN_H - 5);
		return;
	}
	field_string(i, buf, sizeof(buf));
	if (i == edit_f) {		/* selected: typing replaces it */
		fill(ega_cols[saved.cols[TC_SEL]], x + 3, y + 3, text_width(buf) + 4, SPIN_H - 6);
		text(ega_cols[saved.cols[TC_SELTEXT]], x + 5, y + 3, buf);
	} else
		text(C_BLACK, x + 5, y + 3, buf);
}

/* the whole field: frame, value, and its arrows or drop-down button */
static void draw_field(int i)
{
	int x = spin_x[i], y = DT_Y0 + spin_y[i], w = spin_w[i];

	sunken(x, y, w, SPIN_H);
	if (IS_LIST(i)) {
		fill(C_FACE, x + w - 18, y + 2, 16, SPIN_H - 4);
		raised(x + w - 18, y + 2, 16, SPIN_H - 4);
		triangle(x + w - 18, y + 7, 0);
	} else {
		small_arrow(x + w - 16, y + 1, 1);
		small_arrow(x + w - 16, y + 10, 0);
	}
	field_text(i);
}

static void draw_datetime_page(void)
{
	int i;

	if (!dt_edited)
		dt_from_clock();
	text(C_BLACK, 20, DT_Y0 + 3, "Date:");
	text(C_BLACK, 20, DT_Y0 + 33, "Time:");
	text(C_BLACK, 118, DT_Y0 + 33, ":");
	text(C_BLACK, 20, DT_Y0 + 66, "Time zone:");
	for (i = 0; i < NSPINS; i++)
		draw_field(i);
	checkbox(20, DST_Y, cur.dst);
	text(C_BLACK, 39, DST_Y, "Summer time (clock one hour ahead)");

	hline(C_DKGRAY, 16, PANEL_X + PANEL_W - 12, NET_Y - 12);
	hline(C_WHITE, 16, PANEL_X + PANEL_W - 12, NET_Y - 11);
	checkbox(20, NET_Y, cur.net);
	text(C_BLACK, 39, NET_Y, "Set the clock from the internet");
#ifdef SXLINUX
	text(C_BLACK, 39, NET_Y + 15, "and keep it right");
#else
	text(C_BLACK, 39, NET_Y + 15, "when the desktop starts");
#endif
	raised(NOW_X, NET_Y - 2, NOW_W, 23);
	text(C_BLACK, NOW_X + (NOW_W - text_width("Set now")) / 2, NET_Y + 3, "Set now");
	text(C_BLACK, 20, NET_Y + 40, dt_status);
}

/* the date and time fields show the clock again (it moved, or was set) */
static void redraw_time_fields(void)
{
	int i;

	for (i = S_MON; i <= S_AMPM; i++)
		field_text(i);
}

static void spin(int i, int dir)
{
	switch (i) {
	case S_MON:	dt_mon = (dt_mon + dir + 12) % 12; break;
	case S_DAY:
		dt_day += dir;
		if (dt_day < 1)
			dt_day = days_in(dt_year, dt_mon);
		else if (dt_day > days_in(dt_year, dt_mon))
			dt_day = 1;
		break;
	case S_YEAR:
		dt_year += dir;
		if (dt_year < 2000)
			dt_year = 2099;
		else if (dt_year > 2099)
			dt_year = 2000;
		break;
	case S_HOUR:	dt_hour = (dt_hour + dir + 24) % 24; break;
	case S_MIN:	dt_min = (dt_min + dir + 60) % 60; break;
	case S_AMPM:	dt_hour = (dt_hour + 12) % 24; break;
	case S_ZONE:
		if (cur.zone + dir >= 0 && cur.zone + dir < NZONES)
			cur.zone += dir;
		return;
	}
	if (dt_day > days_in(dt_year, dt_mon))
		dt_day = days_in(dt_year, dt_mon);
	dt_edited = 1;
}

/* ---------- typing a number into a field ---------- */

static void commit_edit(void)
{
	int i = edit_f, n;

	if (i < 0)
		return;
	edit_f = -1;
	if (!edit_fresh && edit_buf[0]) {
		n = atoi(edit_buf);
		switch (i) {
		case S_DAY:
			if (n < 1)
				n = 1;
			if (n > days_in(dt_year, dt_mon))
				n = days_in(dt_year, dt_mon);
			dt_day = n;
			break;
		case S_YEAR:
			if (n < 100)		/* "26" is 2026 */
				n += 2000;
			if (n < 2000)
				n = 2000;
			if (n > 2099)
				n = 2099;
			dt_year = n;
			if (dt_day > days_in(dt_year, dt_mon)) {
				dt_day = days_in(dt_year, dt_mon);
				field_text(S_DAY);
			}
			break;
		case S_HOUR:
			if (n > 23)
				n = 23;
			if (n == 0 || n > 12)	/* 0-23 as on a 24 hour clock */
				dt_hour = n;
			else			/* 1-12 keeps AM or PM */
				dt_hour = n % 12 + (dt_hour >= 12 ? 12 : 0);
			field_text(S_AMPM);
			break;
		case S_MIN:
			dt_min = n > 59 ? 59 : n;
			break;
		}
		dt_edited = 1;
	}
	field_text(i);
	update_apply();
}

/* click in a number: it is selected, and typing replaces it */
static void start_edit(int i)
{
	commit_edit();
	if (!dt_edited)
		dt_from_clock();
	edit_f = i;
	edit_fresh = 1;
	edit_buf[0] = '\0';
	field_text(i);
}

static void cancel_edit(void)
{
	int i = edit_f;

	edit_f = -1;
	if (i >= 0)
		field_text(i);
}

/* a key while typing a number; 1 if it was used */
static int edit_key(int ch)
{
	static const char next[NSPINS] = { 0, S_YEAR, S_HOUR, S_MIN, S_DAY, 0, 0 };
	int i = edit_f, len;

	if (i < 0)
		return 0;
	len = strlen(edit_buf);
	if (ch >= '0' && ch <= '9') {
		if (edit_fresh) {
			edit_fresh = 0;
			len = 0;
		}
		if (len < (i == S_YEAR ? 4 : 2)) {
			edit_buf[len] = ch;
			edit_buf[len + 1] = '\0';
		}
		field_text(i);
		return 1;
	}
	switch (ch) {
	case MWKEY_BACKSPACE:
	case 127:
		if (edit_fresh) {		/* clears the number */
			edit_fresh = 0;
			edit_buf[0] = '\0';
		} else if (len)
			edit_buf[len - 1] = '\0';
		field_text(i);
		return 1;
	case MWKEY_ENTER:
	case '\n':
		commit_edit();
		return 1;
	case MWKEY_TAB:
		commit_edit();
		start_edit(next[i]);
		return 1;
	case MWKEY_ESCAPE:
		cancel_edit();
		return 1;
	case MWKEY_UP:
	case MWKEY_DOWN:
		commit_edit();
		spin(i, ch == MWKEY_UP ? 1 : -1);
		start_edit(i);
		if (i == S_HOUR)
			field_text(S_AMPM);
		field_text(S_DAY);
		update_apply();
		return 1;
	}
	return 0;
}

/* ---------- drop-down lists (month, time zone) ---------- */

static int drop_n(void)
{
	return drop_f == S_MON ? 12 : NZONES;
}

static int drop_rows(void)
{
	return drop_f == S_MON ? 12 : 10;
}

/* the list's box, just under its field */
static void drop_box(int *x, int *y, int *w, int *h)
{
	*x = spin_x[drop_f];
	*y = DT_Y0 + spin_y[drop_f] + SPIN_H;
	*w = spin_w[drop_f];
	*h = drop_rows() * ROW_H + 2;
}

static int drop_sb(void)		/* scroll bar width, 0 if all fit */
{
	return drop_n() > drop_rows() ? SB_W : 0;
}

static void drop_row(int k)
{
	int x, y, w, h;
	char buf[48];
	int on = (k == drop_hl);

	if (k < drop_top || k >= drop_top + drop_rows())
		return;
	drop_box(&x, &y, &w, &h);
	y += 1 + (k - drop_top) * ROW_H;
	if (drop_f == S_MON)
		snprintf(buf, sizeof(buf), "%s", mon_names[k]);
	else
		zone_label(k, buf, sizeof(buf));
	fill(on ? ega_cols[saved.cols[TC_SEL]] : C_WHITE, x + 1, y, w - 2 - drop_sb(), ROW_H);
	text(on ? ega_cols[saved.cols[TC_SELTEXT]] : C_BLACK, x + 4, y, buf);
}

/* thumb position and size in the scroll bar's track */
static void drop_thumb(int *ty, int *th, int *tp, int *tl)
{
	int x, y, w, h, n = drop_n(), rows = drop_rows();

	drop_box(&x, &y, &w, &h);
	*ty = y + 1 + SB_W;
	*th = h - 2 - 2 * SB_W;
	*tl = *th * rows / n;
	if (*tl < 8)
		*tl = 8;
	*tp = *ty + (*th - *tl) * drop_top / (n - rows);
}

static void drop_scrollbar(void)
{
	int x, y, w, h, sx, ty, th, tp, tl;

	if (!drop_sb())
		return;
	drop_box(&x, &y, &w, &h);
	sx = x + w - 1 - SB_W;
	fill(C_FACE, sx, y + 1, SB_W, SB_W);
	raised(sx, y + 1, SB_W, SB_W);
	triangle(sx, y + 6, 1);
	fill(C_FACE, sx, y + h - 1 - SB_W, SB_W, SB_W);
	raised(sx, y + h - 1 - SB_W, SB_W, SB_W);
	triangle(sx, y + h - 1 - SB_W + 6, 0);
	drop_thumb(&ty, &th, &tp, &tl);
	fill(C_WHITE, sx, ty, SB_W, th);
	fill(C_FACE, sx, tp, SB_W, tl);
	raised(sx, tp, SB_W, tl);
}

static void drop_rows_draw(void)
{
	int k;

	for (k = drop_top; k < drop_top + drop_rows(); k++)
		drop_row(k);
}

static void drop_scroll_to(int top)
{
	int max = drop_n() - drop_rows();

	if (top > max)
		top = max;
	if (top < 0)
		top = 0;
	if (top == drop_top)
		return;
	drop_top = top;
	drop_rows_draw();
	drop_scrollbar();
}

static void open_drop(int f)
{
	int x, y, w, h;

	commit_edit();
	if (!dt_edited)
		dt_from_clock();
	drop_f = f;
	drop_hl = f == S_MON ? dt_mon : cur.zone;
	drop_top = drop_hl - drop_rows() / 2;	/* the chosen item in the middle */
	if (drop_top > drop_n() - drop_rows())
		drop_top = drop_n() - drop_rows();
	if (drop_top < 0)
		drop_top = 0;
	drop_box(&x, &y, &w, &h);
	box3d(x, y, w, h, C_BLACK, C_BLACK);
	drop_rows_draw();
	drop_scrollbar();
	GrSelectEvents(win, EVMASK | GR_EVENT_MASK_MOUSE_MOTION);
}

/* close the list without painting (another page is coming) */
static void drop_forget(void)
{
	if (drop_f < 0)
		return;
	drop_f = -1;
	drop_drag = -1;
	GrSelectEvents(win, EVMASK);
}

/* close the list and paint what it covered */
static void close_drop(void)
{
	int f = drop_f, b;

	drop_forget();
	draw_page();
	if (f == S_ZONE) {	/* the time zone list reaches the buttons */
		window_edge(PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
		fill(C_FACE, 0, PANEL_Y + PANEL_H, WIN_W, WIN_H - PANEL_Y - PANEL_H);
		for (b = 0; b < 3; b++)
			draw_button(b);
	}
}

static void drop_pick(int k)
{
	if (drop_f == S_MON) {
		dt_mon = k;
		if (dt_day > days_in(dt_year, dt_mon))
			dt_day = days_in(dt_year, dt_mon);
		dt_edited = 1;
	} else
		cur.zone = k;
	close_drop();
	update_apply();
}

static void drop_highlight(int k)
{
	int old = drop_hl;

	if (k < 0)
		k = 0;
	if (k >= drop_n())
		k = drop_n() - 1;
	if (k == old)
		return;
	drop_hl = k;
	if (k < drop_top)
		drop_scroll_to(k);
	else if (k >= drop_top + drop_rows())
		drop_scroll_to(k - drop_rows() + 1);
	drop_row(old);
	drop_row(k);
}

/* item under the pointer, or -1 */
static int drop_item_at(int px, int py)
{
	int x, y, w, h;

	drop_box(&x, &y, &w, &h);
	if (!in_rect(px, py, x + 1, y + 1, w - 2 - drop_sb(), h - 2))
		return -1;
	return drop_top + (py - y - 1) / ROW_H;
}

static void drop_click(int px, int py)
{
	int x, y, w, h, sx, ty, th, tp, tl, k;

	drop_box(&x, &y, &w, &h);
	k = drop_item_at(px, py);
	if (k >= 0) {
		drop_pick(k);
		return;
	}
	sx = x + w - 1 - SB_W;
	if (drop_sb() && in_rect(px, py, sx, y + 1, SB_W, h - 2)) {
		drop_thumb(&ty, &th, &tp, &tl);
		if (py < ty || py >= ty + th) {	/* an arrow: held, it repeats */
			rep_f = REP_SCROLL;
			rep_dir = py < ty ? -1 : 1;
			rep_count = 0;
			drop_scroll_to(drop_top + rep_dir);
		} else if (py < tp)
			drop_scroll_to(drop_top - drop_rows());
		else if (py >= tp + tl)
			drop_scroll_to(drop_top + drop_rows());
		else
			drop_drag = py - tp;
		return;
	}
	close_drop();		/* a click anywhere else closes it */
}

static void drop_motion(int px, int py)
{
	int ty, th, tp, tl, k, range = drop_n() - drop_rows();

	if (drop_drag >= 0) {
		drop_thumb(&ty, &th, &tp, &tl);
		if (th > tl)
			drop_scroll_to((int)(((long)(py - drop_drag - ty) * range +
				(th - tl) / 2) / (th - tl)));
		return;
	}
	k = drop_item_at(px, py);
	if (k >= 0)
		drop_highlight(k);
}

static void drop_key(int ch)
{
	switch (ch) {
	case MWKEY_UP:		drop_highlight(drop_hl - 1); break;
	case MWKEY_DOWN:	drop_highlight(drop_hl + 1); break;
	case MWKEY_PAGEUP:	drop_highlight(drop_hl - drop_rows() + 1); break;
	case MWKEY_PAGEDOWN:	drop_highlight(drop_hl + drop_rows() - 1); break;
	case MWKEY_HOME:	drop_highlight(0); break;
	case MWKEY_END:		drop_highlight(drop_n() - 1); break;
	case MWKEY_ENTER:
	case '\n':		drop_pick(drop_hl); break;
	case MWKEY_ESCAPE:	close_drop(); break;
	}
}

/* ---------- the rest of the page ---------- */

/* an arrow or a value changed: paint only the fields that show it */
static void spin_field(int i, int dir)
{
	int day = dt_day, hour = dt_hour;

	if (edit_f >= 0)
		commit_edit();
	if (!dt_edited)
		dt_from_clock();
	spin(i, dir);
	field_text(i);
	if (dt_day != day && i != S_DAY)
		field_text(S_DAY);
	if ((dt_hour < 12) != (hour < 12))
		field_text(S_AMPM);
	update_apply();
}

#ifdef SXLINUX
/*
 * Set the clock once from the internet: "ntpd -q" quits when the clock is
 * set. It keeps trying while there is no answer (or no network), so it is
 * stopped after NTP_WAIT seconds. 0 = set, 1 = no answer, as nettime.
 */
#define NTP_WAIT	15
static int ntp_once(void)
{
	int pid, st, i;

	if (getenv("SXWIN_HEADLESS"))	/* a test run on a PC */
		return 1;
	pid = fork();
	if (pid == 0) {
		int fd = open("/dev/null", O_WRONLY);
		if (fd >= 0) {
			dup2(fd, 1);
			dup2(fd, 2);
		}
		execl("/usr/sbin/ntpd", "ntpd", "-n", "-q", "-p", NTP_SERVER,
		      (char *)NULL);
		_exit(127);
	}
	if (pid < 0)
		return -1;
	for (i = 0; i < NTP_WAIT * 10; i++) {
		if (waitpid(pid, &st, WNOHANG) == pid)
			return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : 1;
		usleep(100000);
	}
	kill(pid, SIGTERM);
	waitpid(pid, &st, 0);
	return 1;
}
#endif

static void set_now(void)
{
	int r;

	commit_edit();
	strcpy(dt_status, "Asking the internet for the time...");
	fill(C_FACE, 16, NET_Y + 38, PANEL_W - 20, 16);
	text(C_BLACK, 20, NET_Y + 40, dt_status);
	GrFlush();
#ifdef SXLINUX
	as_root(1);
	r = ntp_once();
	as_root(0);
#else
	r = run_wait(BINDIR "nettime", "-q", NULL);
#endif
	if (r == 0) {
		strcpy(dt_status, "The clock was set from the internet.");
		dt_edited = 0;
		dt_from_clock();
		redraw_time_fields();
	} else if (r == 1)
		strcpy(dt_status, "No answer. Is the network connected?");
	else
		snprintf(dt_status, sizeof(dt_status), "The time could not be set (%d).", r);
	fill(C_FACE, 16, NET_Y + 38, PANEL_W - 20, 16);
	text(C_BLACK, 20, NET_Y + 40, dt_status);
	update_apply();
}

/* a click on the Date & Time page */
static void datetime_click(int x, int y)
{
	int i, fx, fy, fw;

	for (i = 0; i < NSPINS; i++) {
		fx = spin_x[i];
		fy = DT_Y0 + spin_y[i];
		fw = spin_w[i];
		if (!in_rect(x, y, fx, fy, fw, SPIN_H))
			continue;
		if (IS_LIST(i)) {
			open_drop(i);
		} else if (x >= fx + fw - 16) {	/* the arrows; held, they repeat */
			rep_f = i;
			rep_dir = y < fy + SPIN_H / 2 ? 1 : -1;
			rep_count = 0;
			spin_field(i, rep_dir);
		} else if (i == S_AMPM)
			spin_field(i, 1);
		else
			start_edit(i);
		return;
	}
	commit_edit();
	if (in_rect(x, y, 16, DST_Y - 2, 260, 17)) {
		cur.dst = !cur.dst;
		checkbox(20, DST_Y, cur.dst);
	} else if (in_rect(x, y, NOW_X, NET_Y - 2, NOW_W, 23)) {
		set_now();
	} else if (in_rect(x, y, 16, NET_Y - 2, 240, 32)) {
		cur.net = !cur.net;
		checkbox(20, NET_Y, cur.net);
	}
	update_apply();
}

/* held arrow: called again and again while the button is down */
static void repeat_tick(void)
{
	if (rep_f == REP_SCROLL) {
		if (drop_f >= 0)
			drop_scroll_to(drop_top + rep_dir);
	} else if (rep_f >= 0 && page == P_DATETIME)
		spin_field(rep_f, rep_dir);
}

#ifdef SXLINUX
/* ---------- Network page ---------- */

#define NT_Y		(PANEL_Y + 16)
#define NT_FY		(NT_Y + 46)	/* the addresses */
#define NT_ROW		24
#define NT_FX		130
#define NT_FW		130
#define NT_FH		20
#define NT_NOW		(NT_FY + NADDRS * NT_ROW + 12)	/* "Now" */
#define NT_BX		(PANEL_X + PANEL_W - 116)	/* Connect Again */
#define NT_BW		104

static const char *const net_labels[NADDRS] = {
	"Address:", "Mask:", "Router:", "DNS server:", "Second DNS:" };
static int net_f = -1;			/* the address typed into */
static struct field net_field;
static const char *net_msg;		/* what is wrong with them */
static struct netinfo net_now;
static int net_known;			/* net_now was read */
static pid_t net_pid;			/* sxnet at work */
static int net_wait = -1;		/* seconds since it began, or -1 */

/* restart the network with the settings in /etc/sxnet.conf */
static void net_restart(void)
{
	static char *const env[] = { "PATH=/sbin:/bin:/usr/sbin:/usr/bin", NULL };

	if (net_pid > 0 || getenv("SXWIN_HEADLESS"))
		return;
	net_pid = fork();
	if (net_pid == 0) {
		int fd = open("/dev/null", O_RDWR);

		/* root for real: a shell may drop a setuid program's rights */
		as_root(1);
		setsid();
		setgid(0);
		setuid(0);
		if (fd >= 0) {
			dup2(fd, 0);
			dup2(fd, 1);
			dup2(fd, 2);
		}
		execle("/bin/sh", "sh", NET_SCRIPT, "restart", (char *)NULL, env);
		_exit(1);
	}
	net_wait = 0;
}

static void net_apply(void)
{
	as_root(1);
	if (netconf_save(&cur.net4) == 0)
		net_restart();
	as_root(0);
}

/* are the addresses right? If not, show the page and say which isn't */
static int net_check(void)
{
	const struct netconf *c = &cur.net4;
	long long ad, ma, ro;
	int i, bad = -1;

	if (!c->manual || !memcmp(c, &saved.net4, sizeof(*c)))
		return 1;
	ad = net_number(c->a[NA_ADDR]);
	ma = net_number(c->a[NA_MASK]);
	ro = net_number(c->a[NA_ROUTER]);
	net_msg = "An address is four numbers up to 255, such as 192.168.1.20";
	for (i = NADDRS - 1; i >= 0; i--)
		if (i <= NA_MASK || c->a[i][0])		/* the rest may be empty */
			if (net_number(c->a[i]) <= 0)
				bad = i;
	if (bad < 0 && ((~ma & 0xffffffffLL) & ((~ma & 0xffffffffLL) + 1))) {
		bad = NA_MASK;
		net_msg = "The mask is usually 255.255.255.0";
	}
	if (bad < 0 && c->a[NA_ROUTER][0] && ((ad ^ ro) & ma)) {
		bad = NA_ROUTER;
		net_msg = "The router's address must begin like this computer's";
	}
	if (bad < 0) {
		net_msg = NULL;
		return 1;
	}
	if (page != P_NETWORK) {
		const char *m = net_msg;

		set_page(P_NETWORK);
		net_msg = m;
	}
	net_f = bad;
	field_init(&net_field, cur.net4.a[bad], sizeof(cur.net4.a[0]) - 1, 0);
	draw_network_page();
	return 0;
}

static void draw_net_field(int i)
{
	int y = NT_FY + i * NT_ROW;
	/* with DHCP: what the router gave, in grey */
	const char *s = net_now.a[i];

	sunken(NT_FX, y, NT_FW, NT_FH);
	if (cur.net4.manual && i == net_f) {
		field_draw(&net_field, win, NT_FX + 2, y + 2, NT_FW - 4, NT_FH - 4, 1);
		return;
	}
	fill(cur.net4.manual ? C_WHITE : C_FACE, NT_FX + 2, y + 2, NT_FW - 4, NT_FH - 4);
	if (cur.net4.manual)
		text(C_BLACK, NT_FX + 5, y + 4, cur.net4.a[i]);
	else if (net_known)
		text(C_DKGRAY, NT_FX + 5, y + 4, s);
}

/* the lower part: does it work now? */
static void draw_net_now(void)
{
	char buf[80], a[24], b[24];
	int st = net_state(&net_now), y = NT_NOW + 12;

	fill(C_FACE, 20, y, NT_BX - 24, 16);
	fill(C_FACE, 20, y + 16, PANEL_W - 24, 34);
	if (!net_known)
		return;
	if (net_wait >= 0)
		strcpy(buf, cur.net4.manual ? "Setting the address..." :
		       "Asking the router for an address...");
	else if (st == NET_OK)
		snprintf(buf, sizeof(buf), "Connected as %s", net_now.a[NA_ADDR]);
	else
		snprintf(buf, sizeof(buf), "%s", net_words(st));
	text(C_BLACK, 20, y, buf);
	text(C_BLACK, 21, y, buf);
	if (net_msg)
		text(GR_RGB(128, 0, 0), 20, y + 16, net_msg);
	else if (net_wait < 0 && st != NET_OK)
		text(C_BLACK, 20, y + 16, net_why(st));
	else if (net_now.card) {
		snprintf(buf, sizeof(buf), "Received %s, sent %s since start-up",
			 info_size(net_now.rx / 1024, a, sizeof(a)),
			 info_size(net_now.tx / 1024, b, sizeof(b)));
		text(C_BLACK, 20, y + 16, buf);
	}
	if (net_now.mac[0]) {
		snprintf(buf, sizeof(buf), "The card's own number (MAC): %s", net_now.mac);
		text(C_BLACK, 20, y + 32, buf);
	}
}

static void draw_net_button(void)
{
	raised(NT_BX, NT_NOW + 6, NT_BW, 22);
	text(net_wait >= 0 ? C_DKGRAY : C_BLACK,
	     NT_BX + (NT_BW - text_width("Connect Again")) / 2, NT_NOW + 11, "Connect Again");
}

static void draw_network_page(void)
{
	int i;

	if (!net_known) {
		net_info(&net_now, 1);
		net_poke(&net_now);
		net_known = 1;
	}
	fill(C_FACE, PANEL_X + 2, PANEL_Y + 2, PANEL_W - 4, PANEL_H - 4);
	radio_item(20, NT_Y, "Automatic: the router gives the address (DHCP)",
		   !cur.net4.manual);
	radio_item(20, NT_Y + 22, "By hand:", cur.net4.manual);
	for (i = 0; i < NADDRS; i++) {
		text(cur.net4.manual ? C_BLACK : C_DKGRAY, 42, NT_FY + i * NT_ROW + 4,
		     net_labels[i]);
		draw_net_field(i);
	}
	hline(C_DKGRAY, 16, WIN_W - 17, NT_NOW);
	hline(C_WHITE, 16, WIN_W - 17, NT_NOW + 1);
	draw_net_now();
	draw_net_button();
}

/* a second passed */
static void net_tick(void)
{
	static int n;
	struct netinfo old = net_now;

	if (net_pid > 0 && waitpid(net_pid, NULL, WNOHANG) != 0)
		net_pid = 0;
	if (net_wait >= 0) {
		net_wait++;
		if (net_pid <= 0 && net_wait >= 2) {
			net_wait = -1;
			draw_net_button();
			n = 1;
		}
	}
	if (n++ % 4 == 0)
		net_poke(&net_now);
	net_info(&net_now, 1);
	if (net_now.router_ok < 0)
		net_now.router_ok = old.router_ok;
	draw_net_now();
	if (!cur.net4.manual && memcmp(old.a, net_now.a, sizeof(old.a))) {
		int i;

		for (i = 0; i < NADDRS; i++)
			draw_net_field(i);
	}
}

/* Automatic or By hand; by hand starts from what the router gave */
static void net_manual(int on)
{
	struct netconf *c = &cur.net4;

	if (c->manual == on)
		return;
	c->manual = on;
	net_f = -1;
	net_msg = NULL;
	if (on && !c->a[NA_ADDR][0])
		memcpy(c->a, net_now.a, sizeof(c->a));
	draw_network_page();
	draw_button(B_APPLY);
}

static void net_focus(int f)
{
	int old = net_f;

	net_f = f;
	if (f >= 0)
		field_init(&net_field, cur.net4.a[f], sizeof(cur.net4.a[0]) - 1, 0);
	if (old >= 0 && old != f)
		draw_net_field(old);
	if (f >= 0)
		draw_net_field(f);
}

static void network_click(int x, int y)
{
	int i;

	if (in_rect(x, y, 18, NT_Y - 3, 300, 20))
		net_manual(0);
	else if (in_rect(x, y, 18, NT_Y + 19, 100, 20))
		net_manual(1);
	else if (in_rect(x, y, NT_BX, NT_NOW + 6, NT_BW, 22) && net_wait < 0) {
		net_restart();		/* with the saved settings */
		net_msg = NULL;
		draw_net_button();
		draw_net_now();
	} else {
		for (i = 0; i < NADDRS; i++)
			if (in_rect(x, y, NT_FX, NT_FY + i * NT_ROW, NT_FW, NT_FH)) {
				net_manual(1);
				net_focus(i);
				field_click(&net_field, x - NT_FX - 2);
				draw_net_field(i);
			}
	}
}

/* a key on the page; 1 if it was used */
static int network_key(int ch)
{
	char *s;
	int n;

	if (ch == MWKEY_TAB && cur.net4.manual) {
		net_focus((net_f + 1) % NADDRS);
		return 1;
	}
	if (net_f < 0 || ch == '\r' || ch == '\n' || ch == MWKEY_ESCAPE)
		return 0;
	if (ch == MWKEY_UP || ch == MWKEY_DOWN) {
		n = net_f + (ch == MWKEY_UP ? -1 : 1);
		if (n >= 0 && n < NADDRS)
			net_focus(n);
		return 1;
	}
	if (ch == ',' || ch == ' ')
		ch = '.';
	if (ch > ' ' && ch < 127 && ch != '.' && (ch < '0' || ch > '9'))
		return 1;
	if (field_key(&net_field, ch, "^0123456789.")) {
		/* nothing after the end: changed() compares all of it */
		s = cur.net4.a[net_f];
		n = strlen(s);
		memset(s + n, 0, sizeof(cur.net4.a[0]) - n);
		draw_net_field(net_f);
		update_apply();
	}
	return 1;
}

/* ---------- System page ---------- */

#define SI_Y		(PANEL_Y + 12)
#define SI_ROW		15
#define SI_VX		104		/* the facts' column */
#define SI_BAR_W	110

/* an icon from icons.h, in runs of one colour */
static void draw_icon(int x, int y, int size, const char *art)
{
	static const char pal[] = "kbgtrmoldBGCRMyw";
	int r, c, n;

	for (r = 0; r < size; r++, art += size)
		for (c = 0; c < size; c += n) {
			const char *p = strchr(pal, art[c]);

			for (n = 1; c + n < size && art[c + n] == art[c]; n++)
				;
			if (p)
				fill(ega_cols[p - pal], x + c, y + r, n, 1);
		}
}

static void draw_system_page(void)
{
	static struct info v[INFO_MAX];
	static struct disk d[DISK_MAX];
	char buf[80], a[24], b[24];
	int i, n, y = SI_Y, w;
	GR_FONT_ID f;

	n = info_get(v, INFO_MAX);
	draw_icon(20, y, 32, ic_computer32);
	f = bold_font;
	GrSetGCFont(gc, f);
	text(C_BLACK, 62, y, "SX-Linux");
	GrSetGCFont(gc, 0);
	text(C_BLACK, 62, y + 18, v[0].text);
	y += 42;
	for (i = 1; i < n; i++, y += SI_ROW) {
		text(C_DKGRAY, 20, y, v[i].label);
		text(C_BLACK, SI_VX, y, v[i].text);
	}
	y += 4;
	hline(C_DKGRAY, 16, WIN_W - 17, y);
	hline(C_WHITE, 16, WIN_W - 17, y + 1);
	y += 7;
	n = info_disks(d, DISK_MAX);
	for (i = 0; i < n && y + 14 < PANEL_Y + PANEL_H; i++, y += 17) {
		text(C_DKGRAY, 20, y, d[i].path);
		if (d[i].uncounted) {
			snprintf(buf, sizeof(buf), "%s. System Monitor can count its free space",
				 info_size(d[i].total, a, sizeof(a)));
			text(C_BLACK, SI_VX, y, buf);
			continue;
		}
		/* in use, in the selection's colour, and free */
		w = d[i].total ? (int)((double)(d[i].total - d[i].avail) *
				       (SI_BAR_W - 2) / d[i].total + 0.5) : 0;
		box3d(SI_VX, y, SI_BAR_W, 13, C_DKGRAY, C_WHITE);
		fill(GR_RGB(0, 0, 128), SI_VX + 1, y + 1, w, 11);
		fill(C_WHITE, SI_VX + 1 + w, y + 1, SI_BAR_W - 2 - w, 11);
		snprintf(buf, sizeof(buf), "%s of %s free",
			 info_size(d[i].avail, a, sizeof(a)),
			 info_size(d[i].total, b, sizeof(b)));
		text(C_BLACK, SI_VX + SI_BAR_W + 8, y, buf);
	}
}
#endif

/* ---------- frame: tabs, panel, buttons ---------- */

static int tab_x(int i, int *w)
{
	int x = PANEL_X + 2, k;

	for (k = 0; k < i; k++)
		if (page_there(k))
			x += text_width(tab_labels[k]) + TAB_PAD;
	*w = text_width(tab_labels[i]) + TAB_PAD;
	return x;
}

static void draw_tabs(void)
{
	int i, x, w;

	fill(C_FACE, 0, 0, WIN_W, PANEL_Y);
	for (i = 0; i < NPAGES; i++) {
		x = tab_x(i, &w);
		if (i == page || !page_there(i))
			continue;
		hline(C_WHITE, x + 2, x + w - 3, TAB_Y + 2);
		vline(C_WHITE, x, TAB_Y + 4, PANEL_Y - 1);
		GrPoint(win, gc, x + 1, TAB_Y + 3);
		vline(C_DKGRAY, x + w - 2, TAB_Y + 3, PANEL_Y - 1);
		vline(C_BLACK, x + w - 1, TAB_Y + 4, PANEL_Y - 1);
		text(C_BLACK, x + TAB_PAD / 2, TAB_Y + 5, tab_labels[i]);
	}
}

static void draw_panel(void)
{
	int x, w;

	window_edge(PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
	/* the chosen tab, a little bigger, joined to the panel */
	x = tab_x(page, &w) - 2;
	w += 4;
	hline(C_WHITE, x + 2, x + w - 3, TAB_Y);
	vline(C_WHITE, x, TAB_Y + 2, PANEL_Y);
	GrPoint(win, gc, x + 1, TAB_Y + 1);
	vline(C_DKGRAY, x + w - 2, TAB_Y + 1, PANEL_Y);
	vline(C_BLACK, x + w - 1, TAB_Y + 2, PANEL_Y - 1);
	fill(C_FACE, x + 1, TAB_Y + 1, w - 3, TAB_H + 1);
	text(C_BLACK, x + TAB_PAD / 2 + 2, TAB_Y + 3, tab_labels[page]);
	text(C_BLACK, x + TAB_PAD / 2 + 3, TAB_Y + 3, tab_labels[page]);
}

static int btn_x(int b)
{
	return WIN_W - 6 - (3 - b) * (BTN_W + 6);
}

static void draw_button(int b)
{
	int x = btn_x(b), down = (b == btn_down);
	int grey = (b == B_APPLY && !changed());

	if (b == B_APPLY)
		apply_drawn = !grey;
	const char *s = btn_labels[b];
	int tx = x + (BTN_W - text_width(s)) / 2 + down;
	int ty = BTN_Y + 5 + down;

	fill(C_FACE, x, BTN_Y, BTN_W, BTN_H);
	if (down) {
		box3d(x, BTN_Y, BTN_W, BTN_H, C_BLACK, C_BLACK);
		box3d(x + 1, BTN_Y + 1, BTN_W - 2, BTN_H - 2, C_DKGRAY, C_DKGRAY);
	} else if (b == B_OK) {		/* the default button has a black rim */
		box3d(x, BTN_Y, BTN_W, BTN_H, C_BLACK, C_BLACK);
		raised(x + 1, BTN_Y + 1, BTN_W - 2, BTN_H - 2);
	} else
		raised(x, BTN_Y, BTN_W, BTN_H);
	if (grey) {
		text(C_WHITE, tx + 1, ty + 1, s);
		text(C_DKGRAY, tx, ty, s);
	} else
		text(C_BLACK, tx, ty, s);
}

static void draw_page(void)
{
	fill(C_FACE, PANEL_X + 2, PANEL_Y + 2, PANEL_W - 4, PANEL_H - 4);
	switch (page) {
	case P_DESKTOP:		draw_desktop_page(); break;
	case P_COLORS:		draw_colors_page(); break;
	case P_TERMINAL:	draw_terminal_page(); break;
	case P_MOUSE:		draw_mouse_page(); break;
	case P_DATETIME:	draw_datetime_page(); break;
#ifdef SXLINUX
	case P_NETWORK:		draw_network_page(); break;
	case P_SYSTEM:		draw_system_page(); break;
#endif
	}
}

static void draw_all(void)
{
	int b;

	if (in_paint(0, 0, WIN_W, PANEL_Y + PANEL_H)) {
		draw_tabs();
		draw_panel();	/* the frame and the chosen tab: quick */
	}
	if (in_paint(PANEL_X + 2, PANEL_Y + 2, PANEL_W - 4, PANEL_H - 4))
		draw_page();
	if (in_paint(0, PANEL_Y + PANEL_H, WIN_W, WIN_H - PANEL_Y - PANEL_H)) {
		fill(C_FACE, 0, PANEL_Y + PANEL_H, WIN_W, WIN_H - PANEL_Y - PANEL_H);
		for (b = 0; b < 3; b++)
			draw_button(b);
	}
}

/* Left and Right: the page beside this one */
static int next_page(int dir)
{
	int p = page + dir;

	while (p > 0 && p < NPAGES - 1 && !page_there(p))
		p += dir;
	return p;
}

static void set_page(int p)
{
	if (!page_there(p) || p == page)
		return;
	commit_edit();
	drop_forget();
	page = p;
#ifdef SXLINUX
	net_f = -1;
	net_msg = NULL;
#endif
	draw_tabs();
	draw_panel();
	draw_page();
}

/*
 * Something on the page changed (old is the choice before): redraw only
 * the parts that show it, not the whole page. On the Desktop page the
 * little screen picture is the slow part; it is drawn only when the
 * wallpaper or the colour changed.
 */
static void choice_changed(const struct choice *old)
{
	switch (page) {
	case P_DESKTOP:
		if (old->wall != cur.wall)
			draw_wall_list();
		if (old->color != cur.color)
			draw_swatches();
		if (old->sound != cur.sound)
			draw_sound_box();
		if (desk_color_of(old) != desk_color_of(&cur) || old->wall != cur.wall)
			draw_screen_picture();
		break;
	case P_COLORS:
		if (old->theme != cur.theme || memcmp(old->cols, cur.cols, NTCOLS))
			draw_theme_list();
		if (memcmp(old->cols, cur.cols, NTCOLS))
			draw_parts();
		if (old->titlefont != cur.titlefont)
			draw_title_box();
		draw_colors_preview();
		break;
	case P_TERMINAL:
		radio(24, LOOK_Y + old->look * LOOK_ROW + 11, 0);
		radio(24, LOOK_Y + cur.look * LOOK_ROW + 11, 1);
#ifdef SXLINUX
		draw_size_choice();	/* its samples show the look too */
#endif
		break;
	case P_MOUSE:
		if (admin) {
			radio(32, MOUSE_Y + 27 + old->mouse * MOUSE_ROW, 0);
			radio(32, MOUSE_Y + 27 + cur.mouse * MOUSE_ROW, 1);
		}
#ifdef SXLINUX
		radio(32, DRAG_Y + 1 + old->drag * DRAG_ROW, 0);
		radio(32, DRAG_Y + 1 + cur.drag * DRAG_ROW, 1);
#endif
		break;
	default:
		draw_page();
	}
	draw_button(B_APPLY);
}

/* ---------- input ---------- */

static void page_click(int x, int y)
{
	int i;
	struct choice old = cur;

	switch (page) {
	case P_DESKTOP:
		if (in_rect(x, y, WALL_LX, WALL_LY + 2, WALL_LW, nwalls * ROW_H))
			cur.wall = (y - WALL_LY - 2) / ROW_H;
		for (i = 0; i < 16; i++)
			if (in_rect(x, y, SW_X + (i & 7) * SW_PITCH - 2,
			    SW_Y + (i >> 3) * SW_PITCH - 2, SW_PITCH, SW_PITCH))
				cur.color = i;
		if (in_rect(x, y, SW_X, AUTO_Y - 2, 180, 17))
			cur.color = cur.color < 0 ? desk_color_num(&cur) : -1;
		if (in_rect(x, y, SW_X, SND_Y - 2, 180, 17))
			cur.sound = !cur.sound;
		break;
	case P_COLORS:
		colors_click(x, y);
		break;
	case P_TERMINAL:
		for (i = 0; i < 3; i++)
			if (in_rect(x, y, 16, LOOK_Y + i * LOOK_ROW, PANEL_W - 20, 40))
				cur.look = i;
#ifdef SXLINUX
		for (i = 0; i < 2; i++)
			if (in_rect(x, y, 16, TS_Y + i * TS_ROW, PANEL_W - 20, TS_ROW - 4))
				cur.termfont = i;
#endif
		break;
	case P_MOUSE:
		for (i = 0; i < 3 && admin; i++)
			if (in_rect(x, y, 28, MOUSE_Y + 24 + i * MOUSE_ROW, 240, MOUSE_ROW - 4))
				cur.mouse = i;
#ifdef SXLINUX
		for (i = 0; i < 2; i++)
			if (in_rect(x, y, 28, DRAG_Y - 2 + i * DRAG_ROW, 240, DRAG_ROW - 2))
				cur.drag = i;
#endif
		break;
	case P_DATETIME:
		datetime_click(x, y);
		return;
#ifdef SXLINUX
	case P_NETWORK:
		network_click(x, y);
		return;
#endif
	}
	if (memcmp(&old, &cur, sizeof(cur)))
		choice_changed(&old);
}

/*
 * Up/Down move the page's choice. "dir" is -1 or 1.
 */
static void page_key(int dir)
{
	int *v = NULL, n = 0;
	struct choice old;

	switch (page) {
	case P_DESKTOP:	v = &cur.wall;	n = nwalls;	break;
	case P_COLORS:	v = &cur.theme;	n = NTHEMES + 1; break;
	case P_TERMINAL: v = &cur.look;	n = 3;		break;
	case P_MOUSE:	v = &cur.mouse;	n = 3;
#ifdef SXLINUX
		if (!admin)
			v = &cur.drag, n = 2;
#endif
		break;
	case P_DATETIME:	/* the time zone, without painting the page */
		spin_field(S_ZONE, dir);
		return;
#ifdef SXLINUX
	case P_NETWORK:
		net_manual(dir > 0);
		return;
#endif
	default:
		return;
	}
	if (*v + dir < 0 || *v + dir >= n)
		return;
	old = cur;
	*v += dir;
	if (page == P_COLORS && cur.theme < NTHEMES)
		memcpy(cur.cols, themes[cur.theme].col, NTCOLS);
	choice_changed(&old);
}

static void button_action(int b)
{
	commit_edit();
	if (b == B_APPLY && !changed())
		return;
#ifdef SXLINUX
	if (b != B_CANCEL && !net_check())
		return;			/* the Network page says what is wrong */
#endif
	if (b != B_CANCEL && changed())
		apply();
	if (b == B_APPLY) {
		draw_button(B_APPLY);
		if (page == P_DESKTOP)
			draw_wall_list();	/* in the saved highlight colour */
		else if (page == P_COLORS)
			draw_colors_preview();	/* on the saved desktop colour */
#ifdef SXLINUX
		else if (page == P_NETWORK)
			draw_network_page();
#endif
		return;
	}
	GrClose();
	exit(0);
}

static void button_down(int x, int y)
{
	int b, w;

	if (drop_f >= 0) {		/* an open list takes the click */
		drop_click(x, y);
		return;
	}
	for (b = 0; b < NPAGES; b++) {
		/*
		 * tab_x() first, on its own: the order a call's arguments
		 * are worked out in is not fixed, and the ELKS compiler read
		 * w before tab_x() had set it, so the tab clicks went wrong.
		 */
		int tx = tab_x(b, &w);

		if (page_there(b) && in_rect(x, y, tx, TAB_Y, w, TAB_H)) {
			set_page(b);
			return;
		}
	}
	for (b = 0; b < 3; b++)
		if (in_rect(x, y, btn_x(b), BTN_Y, BTN_W, BTN_H)) {
			commit_edit();
			if (b == B_APPLY && !changed())
				return;
			btn_down = b;
			draw_button(b);
			return;
		}
	if (in_rect(x, y, PANEL_X, PANEL_Y, PANEL_W, PANEL_H))
		page_click(x, y);
}

static void button_up(int x, int y)
{
	int b = btn_down;

	if (b < 0)
		return;
	btn_down = -1;
	draw_button(b);
	if (in_rect(x, y, btn_x(b), BTN_Y, BTN_W, BTN_H))
		button_action(b);
}

/* another Settings window open already? bring it to the front instead */
static int raise_other(void)
{
	GR_WINDOW_INFO ri, ci;
	GR_WM_PROPERTIES props;
	GR_WINDOW_ID w;
	int found = 0;

	GrGetWindowInfo(GR_ROOT_WINDOW_ID, &ri);
	for (w = ri.child; w && !found; w = ci.sibling) {
		GrGetWindowInfo(w, &ci);
		if (!ci.child)
			continue;
		GrGetWMProperties(ci.child, &props);
		if (props.title) {
			if (!strcmp((char *)props.title, "Settings")) {
				GrMapWindow(w);
				GrRaiseWindow(w);
				GrSetFocus(ci.child);
				found = 1;
			}
			free(props.title);
		}
	}
	return found;
}

int main(int argc, char **argv)
{
	GR_SCREEN_INFO si;
	GR_EVENT ev;
	int i;

#ifdef SXLINUX
	who_is_it();
	umask(022);
#endif
	if (GrOpen() < 0) {
		fprintf(stderr, "sxset: cannot open Nano-X\n");
		return 1;
	}
	if (raise_other()) {
		GrClose();
		return 0;
	}
	if (argc > 1)
		for (i = 0; i < NPAGES; i++)
			if (!strcmp(argv[1], page_names[i]) && page_there(i))
				page = i;
	GrGetScreenInfo(&si);
	scr_w = si.cols;
	scr_h = si.rows;
	load();

	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
#ifdef SXLINUX
	bold_font = GrCreateFontEx("SystemBold", 0, 0, NULL);
	term_fonts[0] = GrCreateFontEx(GR_FONT_SYSTEM_FIXED, 0, 0, NULL);
	term_fonts[1] = GrCreateFontEx("Fixed8x16", 0, 0, NULL);
#endif
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE, "Settings",
		GR_ROOT_WINDOW_ID, (scr_w - WIN_W) / 2, (scr_h - 28 - WIN_H) / 2 - 10,
		WIN_W, WIN_H, C_FACE);
	GrSelectEvents(win, EVMASK);
	GrMapWindow(win);
	GrSetFocus(win);

	for (;;) {
		/* exposures come in pieces: paint once they have all arrived */
		if (rep_f >= 0)		/* an arrow held down: first wait, then repeat */
			GrGetNextEventTimeout(&ev, rep_count ? 70L : 400L);
		else if (ex_on)
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else if (page == P_DATETIME && !dt_edited && edit_f < 0 && drop_f < 0)
			GrGetNextEventTimeout(&ev, 1000L);	/* the clock moves */
#ifdef SXLINUX
		else if (page == P_NETWORK)
			GrGetNextEventTimeout(&ev, 1000L);	/* so does the cable */
#endif
		else
			GrGetNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_TIMEOUT:
			if (rep_f >= 0) {
				rep_count++;
				repeat_tick();
			}
			if (ex_on && drop_f >= 0) {
				drop_forget();	/* a whole repaint covers the list */
				ex_on = 0;
				draw_all();
			} else if (ex_on)
				expose_paint(draw_all);	/* only what was uncovered */
			else if (page == P_DATETIME && !dt_edited && edit_f < 0 &&
			    drop_f < 0 && rep_f < 0) {
				int m = dt_min;
				dt_from_clock();
				if (m != dt_min)
					redraw_time_fields();
			}
#ifdef SXLINUX
			else if (page == P_NETWORK)
				net_tick();
#endif
			break;
		case GR_EVENT_TYPE_EXPOSURE:
			expose_add(&ev.exposure);
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			GrSetFocus(win);
			if (ev.button.changebuttons &
			    (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
				/* the wheel scrolls an open drop-down list */
				if (drop_f >= 0)
					drop_scroll_to(drop_top +
						((ev.button.changebuttons & GR_BUTTON_SCROLLUP) ? -3 : 3));
				break;
			}
			button_down(ev.button.x, ev.button.y);
			break;
		case GR_EVENT_TYPE_BUTTON_UP:
			rep_f = -1;
			drop_drag = -1;
			button_up(ev.button.x, ev.button.y);
			break;
		case GR_EVENT_TYPE_MOUSE_MOTION:
			if (drop_f >= 0)
				drop_motion(ev.mouse.x, ev.mouse.y);
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			if (drop_f >= 0) {
				drop_key(ev.keystroke.ch);
				break;
			}
			if (edit_key(ev.keystroke.ch))
				break;
#ifdef SXLINUX
			if (page == P_NETWORK && network_key(ev.keystroke.ch))
				break;
#endif
			switch (ev.keystroke.ch) {
			case MWKEY_TAB:		/* type into the date and time */
				if (page == P_DATETIME)
					start_edit(S_DAY);
				break;
			case MWKEY_LEFT:	set_page(next_page(-1)); break;
			case MWKEY_RIGHT:	set_page(next_page(1)); break;
			case MWKEY_UP:		page_key(-1); break;
			case MWKEY_DOWN:	page_key(1); break;
			case '\r':
			case '\n':		button_action(B_OK); break;
			case MWKEY_ESCAPE:	button_action(B_CANCEL); break;
			}
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			GrClose();
			return 0;
		}
	}
}
