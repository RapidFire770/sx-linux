/*
 * sxconf.h - desktop settings shared by sxdesk (the desktop) and sxset
 * (the Settings program).
 *
 * Each setting is one word in a small file in /etc:
 *   /etc/sxdesk.wall    wallpaper: a name in WALL_DIR (without .sxw) or "none"
 *   /etc/sxdesk.color   desktop colour: an EGA colour number 0-15, or
 *                       "auto" for the wallpaper's own background colour
 *   /etc/sxdesk.theme   colour scheme for title bars and highlights
 *   /etc/nxterm.look    Terminal colours (read by nxterm): white|black|green
 *   /etc/sxdesk.nettime set the clock from the internet at start: on|off
 *   /etc/sxdesk.sound   desktop sounds on the FM chip: on|off (sxopl.h)
 *   /etc/sxdesk.icons   the desktop icons: "column row name" lines
 *   /bootopts           the mouse (changed by the setmouse script) and the
 *                       time zone (TZ= line, e.g. TZ=EST5; ELKS's libc
 *                       reads only the hours, so no automatic summer time)
 * On SX-Linux instead of /bootopts:
 *   /etc/TZ             the time zone (e.g. EST5), read by /etc/profile
 *   /etc/sxdesk.mouse   both|touchpad|ps2, read by rcS at start-up
 *   /etc/sxwin.drag     outline|full: what a title-bar drag moves (read
 *                       by the display server at each drag)
 * and /etc/sxdesk.nettime says whether rcS starts ntpd.
 *
 * sxdesk puts its process id in the SXDESK_PID environment variable, so
 * programs started from the desktop can tell it to read the files again
 * (SIGUSR1).
 */
#ifndef SXCONF_H
#define SXCONF_H

#define LOOK_FILE	"/etc/nxterm.look"
#define WALL_FILE	"/etc/sxdesk.wall"
#define WALL_DEFAULT	"logo"		/* without WALL_FILE: the quickest to draw */
#define COLOR_FILE	"/etc/sxdesk.color"
#define THEME_FILE	"/etc/sxdesk.theme"
#define NETTIME_FILE	"/etc/sxdesk.nettime"
#define BOOTOPTS	"/bootopts"
#ifdef SXLINUX
#define TZ_FILE		"/etc/TZ"
#define MOUSE_FILE	"/etc/sxdesk.mouse"
#define DRAG_FILE	"/etc/sxwin.drag"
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
 * Colour schemes. "active" is the title bar of the window in front, and
 * the highlight of selected menu items; "inactive" the other title bars.
 */
struct theme {
	const char *name;		/* word in THEME_FILE */
	const char *label;		/* shown in Settings */
	GR_COLOR active, inactive;
};

static const struct theme themes[] = {
	{ "standard", "Standard", GR_RGB(0, 0, 128),   GR_RGB(128, 128, 128) },
	{ "plum",     "Plum",             GR_RGB(128, 0, 128), GR_RGB(128, 128, 128) },
	{ "brick",    "Brick",            GR_RGB(128, 0, 0),   GR_RGB(128, 128, 128) },
	{ "spruce",   "Spruce",           GR_RGB(0, 128, 0),   GR_RGB(128, 128, 128) },
	{ "marine",   "Marine",           GR_RGB(0, 128, 128), GR_RGB(128, 128, 128) },
	{ "midnight", "Midnight",         GR_RGB(0, 0, 0),     GR_RGB(128, 128, 128) },
	{ "bright",   "Bright Blue",      GR_RGB(0, 0, 255),   GR_RGB(0, 0, 128) },
};
#define NTHEMES		((int)(sizeof(themes) / sizeof(themes[0])))

/* first word of a small file into buf, if there is one */
static void load_word(const char *path, char *buf, int size)
{
	char tmp[16];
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

/* make the server draw title bars in a scheme (windows repainted later) */
static void set_theme_colors(int t)
{
	GrSetSysColor(GR_COLOR_ACTIVECAPTION, themes[t].active);
	GrSetSysColor(GR_COLOR_INACTIVECAPTION, themes[t].inactive);
	GrSetSysColor(GR_COLOR_HIGHLIGHT, themes[t].active);
}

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
