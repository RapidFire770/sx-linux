/*
 * sxconf.h - desktop settings shared by sxdesk (the desktop) and sxset
 * (the Settings program).
 *
 * Each setting is one word in a small file. Those of one person are
 * ~/.NAME for a user and /etc/NAME for root, whose also count for users who
 * haven't chosen their own (sxuser.h; load_pref() and save_pref() below):
 *   /etc/sxdesk.wall    wallpaper: a name in WALL_DIR (without .sxw) or "none"
 *   /etc/sxdesk.color   desktop colour: an EGA colour number 0-15, or
 *                       "auto" for the wallpaper's own background colour
 *   /etc/sxdesk.theme   colour scheme for title bars and highlights
 *   /etc/sxdesk.custom  the user's own scheme, /etc/sxdesk.title its title
 *                       bars' font: large|normal
 *   /etc/nxterm.look    Terminal colours (read by nxterm): white|black|green
 *   /etc/nxterm.font    its text size: large|small
 *   /etc/sxdesk.sound   desktop sounds on the FM chip: on|off (sxopl.h)
 *   /etc/sxdesk.icons   the desktop icons: "column row name" lines
 *   /etc/sxwin.drag     SX-Linux: outline|full, what a title-bar drag moves
 *                       (the desktop tells the display server)
 * Those of the computer are in /etc for everybody:
 *   /etc/sxdesk.nettime set the clock from the internet at start: on|off
 *   /bootopts           the mouse (changed by the setmouse script) and the
 *                       time zone (TZ= line, e.g. TZ=EST5; ELKS's libc
 *                       reads only the hours, so no automatic summer time)
 * On SX-Linux instead of /bootopts:
 *   /etc/TZ             the time zone (e.g. EST5), read by /etc/profile
 *   /etc/sxdesk.mouse   both|touchpad|ps2, read by rcS at start-up
 * and /etc/sxdesk.nettime says whether rcS starts ntpd.
 *
 * sxdesk puts its process id in the SXDESK_PID environment variable, so
 * programs started from the desktop can tell it to read the files again
 * (SIGUSR1).
 */
#ifndef SXCONF_H
#define SXCONF_H

#include "sxuser.h"

/* a person's settings: names for load_pref() and save_pref() */
#define LOOK_PREF	"nxterm.look"
#define TERMFONT_PREF	"nxterm.font"	/* "large": the 8x16 font */
#define WALL_PREF	"sxdesk.wall"
#define WALL_DEFAULT	"logo"		/* without WALL_PREF: the quickest to draw */
#define COLOR_PREF	"sxdesk.color"
#define THEME_PREF	"sxdesk.theme"	/* a scheme's name, or "custom" */
#define CUSTOM_PREF	"sxdesk.custom"	/* NTCOLS colour numbers */
#define TITLE_PREF	"sxdesk.title"	/* "large": bold title bars */
#define DRAG_PREF	"sxwin.drag"	/* "full": a drag moves the window */
/* the computer's */
#define NETTIME_FILE	"/etc/sxdesk.nettime"
#define BOOTOPTS	"/bootopts"
#define TZ_SIZE		80	/* room for a zone with its summer time rules,
				   e.g. EST5EDT,M3.2.0,M11.1.0: cut short, it
				   still works but is an hour off in winter */
#ifdef SXLINUX
#define TZ_FILE		"/etc/TZ"
#define MOUSE_FILE	"/etc/sxdesk.mouse"
#define NTP_SERVER	"pool.ntp.org"	/* as in rcS */
#endif
#ifdef SXLINUX
#define WALL_DIR	"/usr/share/sxdesk/"
#else
#define WALL_DIR	"/lib/sxdesk/"
#endif
#define PID_ENV		"SXDESK_PID"

/* the 16 EGA colours (the VGA driver shows exactly these) */
static const GR_COLOR ega_cols[16] = {
	GR_RGB(0, 0, 0),       GR_RGB(0, 0, 128),     GR_RGB(0, 128, 0),
	GR_RGB(0, 128, 128),   GR_RGB(128, 0, 0),     GR_RGB(128, 0, 128),
	GR_RGB(128, 64, 0),    GR_RGB(192, 192, 192), GR_RGB(128, 128, 128),
	GR_RGB(0, 0, 255),     GR_RGB(0, 255, 0),     GR_RGB(0, 255, 255),
	GR_RGB(255, 0, 0),     GR_RGB(255, 0, 255),   GR_RGB(255, 255, 0),
	GR_RGB(255, 255, 255),
};

/*
 * Colour schemes: the colours of the title bar of the window in front
 * and its text, of the other title bars and their text, and of selected
 * items (menus, lists) and their text, as numbers of ega_cols[]. The
 * user's own scheme ("custom" in THEME_PREF) keeps its numbers in
 * CUSTOM_PREF; Settings starts it from the scheme that was chosen.
 */
enum { TC_BAR, TC_TEXT, TC_IBAR, TC_ITEXT, TC_SEL, TC_SELTEXT, NTCOLS };

struct theme {
	const char *name;		/* word in THEME_PREF */
	const char *label;		/* shown in Settings */
	unsigned char col[NTCOLS];
};

static const struct theme themes[] = {
	{ "standard", "Standard",	{ 1, 15, 8, 7, 1, 15 } },
	{ "plum",     "Plum",		{ 5, 15, 8, 7, 5, 15 } },
	{ "brick",    "Brick",		{ 4, 15, 8, 7, 4, 15 } },
	{ "spruce",   "Spruce",		{ 2, 15, 8, 7, 2, 15 } },
	{ "marine",   "Marine",		{ 3, 15, 8, 7, 3, 15 } },
	{ "midnight", "Midnight",	{ 0, 15, 8, 7, 0, 15 } },
	{ "bright",   "Bright Blue",	{ 9, 15, 1, 7, 9, 15 } },
	{ "olive",    "Olive",		{ 6, 15, 8, 7, 6, 15 } },
	{ "sunny",    "Sunshine",	{ 14, 0, 8, 7, 14, 0 } },
	{ "contrast", "High Contrast",	{ 0, 14, 15, 0, 1, 14 } },
};
#define NTHEMES		((int)(sizeof(themes) / sizeof(themes[0])))
#define THEME_CUSTOM	NTHEMES		/* the user's own colours */

/* first word of a small file into buf, if there is one */
static void load_word(const char *path, char *buf, int size)
{
	char tmp[TZ_SIZE];
	int fd = open(path, O_RDONLY), n, i;

	if (fd < 0)
		return;
	n = read(fd, tmp, sizeof(tmp) - 1);
	close(fd);
	if (n <= 0)
		return;
	tmp[n] = '\0';
	for (i = 0; i < size - 1 && tmp[i] > ' '; i++)
		buf[i] = tmp[i];
	if (i)
		buf[i] = '\0';
}

static void save_word(const char *path, const char *word)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

	if (fd < 0)
		return;
	write(fd, word, strlen(word));
	write(fd, "\n", 1);
	close(fd);
	sync();
}

static void load_pref(const char *name, char *buf, int size)
{
	load_word(pref_file(name), buf, size);
}

static void save_pref(const char *name, const char *word)
{
	save_word(user_file(name), word);
}

static int find_theme(const char *name)
{
	int i;

	for (i = 0; i < NTHEMES; i++)
		if (!strcmp(themes[i].name, name))
			return i;
	return 0;
}

/* the desktop colour setting: 0-15, or -1 for the wallpaper's own */
static int parse_color(const char *word)
{
	int c;

	if (word[0] < '0' || word[0] > '9')
		return -1;
	c = atoi(word);
	return c >= 0 && c < 16 ? c : -1;
}

/*
 * The scheme in THEME_PREF, its colours into col[]: the theme's number,
 * or THEME_CUSTOM for the user's own (from CUSTOM_PREF, the standard
 * scheme's colours where that file has none).
 */
static int load_theme(unsigned char *col)
{
	char word[12], buf[40], *p;
	int t, i, fd, n;
	long v;

	strcpy(word, "standard");
	load_pref(THEME_PREF, word, sizeof(word));
	if (strcmp(word, "custom")) {
		t = find_theme(word);
		memcpy(col, themes[t].col, NTCOLS);
		return t;
	}
	memcpy(col, themes[0].col, NTCOLS);
	fd = open(pref_file(CUSTOM_PREF), O_RDONLY);
	if (fd >= 0) {
		n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		buf[n > 0 ? n : 0] = '\0';
		p = buf;
		for (i = 0; i < NTCOLS; i++) {
			char *e;
			v = strtol(p, &e, 10);
			if (e == p || v < 0 || v > 15)
				break;
			col[i] = v;
			p = e;
		}
	}
	return THEME_CUSTOM;
}

static void save_custom(const unsigned char *col)
{
	char buf[40];
	int i, n = 0;
	int fd = open(user_file(CUSTOM_PREF), O_WRONLY | O_CREAT | O_TRUNC, 0644);

	if (fd < 0)
		return;
	for (i = 0; i < NTCOLS; i++)
		n += snprintf(buf + n, sizeof(buf) - n, "%d%c", col[i],
			      i < NTCOLS - 1 ? ' ' : '\n');
	write(fd, buf, n);
	close(fd);
	sync();
}

/* make the server draw title bars in a scheme (windows repainted later) */
static void set_theme_colors(const unsigned char *col)
{
	GrSetSysColor(GR_COLOR_ACTIVECAPTION, ega_cols[col[TC_BAR]]);
	GrSetSysColor(GR_COLOR_ACTIVECAPTIONTEXT, ega_cols[col[TC_TEXT]]);
	GrSetSysColor(GR_COLOR_INACTIVECAPTION, ega_cols[col[TC_IBAR]]);
	GrSetSysColor(GR_COLOR_INACTIVECAPTIONTEXT, ega_cols[col[TC_ITEXT]]);
	GrSetSysColor(GR_COLOR_HIGHLIGHT, ega_cols[col[TC_SEL]]);
	GrSetSysColor(GR_COLOR_HIGHLIGHTTEXT, ega_cols[col[TC_SELTEXT]]);
}

/* title bars in the large bold font, or the normal one */
static int load_title_font(void)
{
	char word[12] = "normal";

	load_pref(TITLE_PREF, word, sizeof(word));
	return !strcmp(word, "large");
}

/* frames are drawn by the window manager: make it paint them again */
static void repaint_frames(void)
{
	GR_WINDOW_INFO ri, ci;
	GR_WINDOW_ID w;

	GrGetWindowInfo(GR_ROOT_WINDOW_ID, &ri);
	for (w = ri.child; w; w = ci.sibling) {
		GrGetWindowInfo(w, &ci);
		if (ci.mapped && ci.child)
			GrClearArea(w, 0, 0, 0, 0, GR_TRUE);
	}
}

#ifdef SXLINUX
/*
 * Tell the display server how this user wants the windows: the colours
 * (into col[] too), the title bars' font and what a drag moves. The server
 * has one look at a time, so the desktop does this when it starts and when
 * the settings changed, and the sign-in window when a user has left.
 */
static void use_look(unsigned char *col)
{
	char word[12] = "outline";

	load_theme(col);
	set_theme_colors(col);
	SxTitleFont(load_title_font());
	load_pref(DRAG_PREF, word, sizeof(word));
	SxFullDrag(!strcmp(word, "full"));
}
#endif

/* the TZ= value in /bootopts into buf ("" if there is none) */
static void load_tz(char *buf, int size)
{
#ifdef SXLINUX
	/* SX-Linux: the first word of /etc/TZ */
	buf[0] = '\0';
	load_word(TZ_FILE, buf, size);
#else
	static char opts[1024];
	char *p;
	int fd = open(BOOTOPTS, O_RDONLY), n, i;

	buf[0] = '\0';
	if (fd < 0)
		return;
	n = read(fd, opts, sizeof(opts) - 1);
	close(fd);
	if (n <= 0)
		return;
	opts[n] = '\0';
	for (p = opts; *p; ) {
		if (!strncmp(p, "TZ=", 3)) {
			p += 3;
			for (i = 0; i < size - 1 && p[i] > ' '; i++)
				buf[i] = p[i];
			buf[i] = '\0';
		}
		while (*p && *p != '\n')
			p++;
		if (*p)
			p++;
	}
#endif
}

#endif
