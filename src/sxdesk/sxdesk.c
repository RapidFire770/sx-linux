/*
 * sxdesk - the SX-Linux desktop, on the sxwin display server.
 *
 * It came from SX-ELKS, where it ran on Nano-X; sxwin's library has the
 * same calls, so the code is shared and the differences are marked
 * ELKS / SXLINUX. On SX-Linux a program that isn't on the card yet has
 * no Start menu entry or desktop icon (installed()).
 *
 * A Windows 95 style shell: teal desktop with icons (double-click to
 * open), a taskbar with a Start button, a clock and free memory (CPU and
 * memory meters on SX-Linux), a Start
 * menu with a Programs and a Settings submenu, and a Shut Down dialog.
 *
 * Based on the ideas in nxdsktop by Anton Andreev (Microwindows demos),
 * which stays on the card as a fallback.
 *
 * Windows (all children of the root, none decorated by the WM except
 * the Shut Down dialog):
 *   desk   the desktop and its icons, kept at the bottom
 *   bar    the taskbar, raised whenever another window is mapped
 *   menu   the Start menu, made when opened, destroyed when closed
 *   sub    a submenu of the Start menu
 *   dlg    the Shut Down dialog
 *   rdlg   the Run box
 *   cal    the calendar, opened by a click on the clock (on SX-Linux also
 *          the System panel, opened by a click on the CPU and memory meters)
 *
 * The taskbar has a button for each window the WM framed (found by
 * walking the root's children); clicking it brings the window to the
 * front, minimizes it if it already is in front, or restores it.
 *
 * Right-click menus: on the desktop (Open Terminal, Refresh,
 * Properties), on an icon (Open), on a taskbar button (Restore,
 * Minimize, Close) and on the clock (Calendar, Date & Time settings).
 *
 * Keys: with the Start menu open, Up/Down/Left/Right, Enter and Esc
 * work. In the Shut Down dialog, Up/Down pick, Enter is Yes, Esc is No.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <sys/select.h>
#include "nano-X.h"
#ifdef ELKS
#include <sys/ioctl.h>
#include <linuxmt/mem.h>
#endif

#include "icons.h"
#include "sxcat.h"
#include "sxopl.h"
#include "sxconf.h"
#include "sxcpu.h"
#include "sxuser.h"
#include "sxtrash.h"
#ifdef SXLINUX
#include "sxnetconf.h"
#endif

#ifndef BINDIR
#ifdef SXLINUX
#define BINDIR		"/usr/bin/"	/* where the programs are */
#else
#define BINDIR		"/bin/"
#endif
#endif
#ifdef SXLINUX
#define SYSNAME		"SX-Linux"
#else
#define SYSNAME		"SX-ELKS"
#endif

/* the 16 EGA colours used (the VGA driver shows exactly these) */
#define C_BLACK		GR_RGB(0, 0, 0)
#define C_NAVY		GR_RGB(0, 0, 128)
#define C_TEAL		GR_RGB(0, 128, 128)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)

/* taskbar */
#define BAR_H		28
#define START_X		2
#define START_Y		4
#define START_W		56
#define START_H		22

/* desktop icons */
#define CELL_W		76
#define CELL_H		68
#define ICON_TOP	10

/* menus */
#define BANNER_W	21
#define TOP_ITEM_H	26
#define SUB_ITEM_H	20
#define SEP_H		8

/* double-click time, ms */
#define DCLICK_MS	600L

/* ---------- actions ---------- */

enum { A_SEP, A_SUB, A_RUN, A_IMAGE, A_HELP, A_SHUTDOWN, A_RUNBOX,
	A_SETTINGS, A_CALENDAR, A_REFRESH, A_OPEN_ICON, A_TASK_RESTORE,
	A_TASK_MIN, A_TASK_CLOSE, A_APP, A_APP_TERM, A_TRASH, A_ADD_ICON,
	A_REMOVE_ICON, A_LINE_UP, A_EMPTY_TRASH, A_USB, A_NONE };

struct mitem {
	const char *label;
	const char *icon;	/* 16x16 art, or NULL */
	char act;
	char sub;		/* submenu number for A_SUB */
	const char *arg;	/* program, or Settings page */
};

/*
 * The built-in programs and their Start menu category (sxcat.h). Programs
 * installed from the Store come after them in their own category.
 */
static const struct {
	char cat;
	struct mitem it;
} builtin[] = {
	{ CAT_ACCESSORIES, { "Calculator",   ic_calc16,     A_RUN,   0, "nxcalc" } },
	{ CAT_ACCESSORIES, { "Clock",        ic_clock16,    A_RUN,   0, "nxclock" } },
#ifdef SXLINUX
	{ CAT_ACCESSORIES, { "PDF Reader",   ic_read16,     A_RUN,   0, "sxread" } },
#endif
	{ CAT_ACCESSORIES, { "Scan",         ic_scan16,     A_RUN,   0, "sxscan" } },
	{ CAT_ACCESSORIES, { "Text Editor",  ic_editor16,   A_RUN,   0, "nxedit" } },
	{ CAT_ACCESSORIES, { "World Map",    ic_world16,    A_RUN,   0, "nxworld" } },
	{ CAT_GAMES,       { "Minesweeper",  ic_mine16,     A_RUN,   0, "nxmine" } },
	{ CAT_GAMES,       { "Tetris",       ic_tetris16,   A_RUN,   0, "nxtetris" } },
	{ CAT_GRAPHICS,    { "Fractal",      ic_fract16,    A_RUN,   0, "sxfract" } },
	{ CAT_GRAPHICS,    { "Image Viewer", ic_image16,    A_IMAGE, 0, NULL } },
#ifdef SXLINUX
	{ CAT_GRAPHICS,    { "Paint",        ic_paint16,    A_RUN,   0, "sxpaint" } },
#endif
	{ CAT_SYSTEM,      { "Files",        ic_files16,    A_RUN,   0, "sxfiles" } },
	{ CAT_SYSTEM,      { "Terminal",     ic_terminal16, A_RUN,   0, "nxterm" } },
	{ CAT_SYSTEM,      { "Store",        ic_store16,    A_RUN,   0, "sxstore" } },
	{ CAT_SYSTEM,      { "Backup",       ic_backup16,   A_RUN,   0, "sxbackup" } },
#ifdef SXLINUX
	{ CAT_SYSTEM,      { "System Monitor", ic_monit16,  A_RUN,   0, "sxmon" } },
	{ CAT_SYSTEM,      { "User Accounts", ic_users16,   A_RUN,   0, "sxusers" } },
#endif
};

/* each opens the Settings program (sxset) at one of its pages */
static const struct mitem settings_menu[] = {
	{ "Desktop",   ic_desktop16,  A_SETTINGS, 0, "desktop" },
	{ "Appearance", ic_colors16,  A_SETTINGS, 0, "colors" },
	{ "Terminal",  ic_terminal16, A_SETTINGS, 0, "terminal" },
	{ "Mouse",     ic_mouse16,    A_SETTINGS, 0, "mouse" },
	{ "Date & Time", ic_clock16,  A_SETTINGS, 0, "datetime" },
#ifdef SXLINUX
	{ "Network",   ic_net16,      A_SETTINGS, 0, "network" },
	{ "System",    ic_info16,     A_SETTINGS, 0, "system" },
#endif
};

/* right-click on the desktop, on a desktop icon, on a taskbar button */
static const struct mitem desk_menu[] = {
	{ "Open Terminal",  ic_terminal16, A_RUN,      0, "nxterm" },
	{ "Add Icon",       ic_app16,      A_SUB,      2, NULL },
	{ "Line Up Icons",  NULL,          A_LINE_UP,  0, NULL },
	{ "Refresh",        NULL,          A_REFRESH,  0, NULL },
	{ NULL,             NULL,          A_SEP,      0, NULL },
	{ "Properties",     ic_desktop16,  A_SETTINGS, 0, "desktop" },
};

static const struct mitem icon_menu[] = {
	{ "Open",           NULL,          A_OPEN_ICON, 0, NULL },
	{ NULL,             NULL,          A_SEP,       0, NULL },
	{ "Remove from Desktop", NULL,     A_REMOVE_ICON, 0, NULL },
};

static const struct mitem trash_menu[] = {
	{ "Open",           NULL,          A_OPEN_ICON, 0, NULL },
	{ "Empty Trash",    NULL,          A_EMPTY_TRASH, 0, NULL },
	{ NULL,             NULL,          A_SEP,       0, NULL },
	{ "Remove from Desktop", NULL,     A_REMOVE_ICON, 0, NULL },
};

static const struct mitem task_menu[] = {
	{ "Restore",        NULL,          A_TASK_RESTORE, 0, NULL },
	{ "Minimize",       NULL,          A_TASK_MIN,     0, NULL },
	{ NULL,             NULL,          A_SEP,          0, NULL },
	{ "Close",          NULL,          A_TASK_CLOSE,   0, NULL },
};

/* right-click on the clock */
static const struct mitem clock_menu[] = {
	{ "Calendar",          ic_clock16,    A_CALENDAR, 0, NULL },
	{ "Adjust Date/Time",  ic_settings16, A_SETTINGS, 0, "datetime" },
#ifdef SXLINUX
	{ "Network Settings",  ic_net16,      A_SETTINGS, 0, "network" },
#endif
};

/*
 * The Start menu: a submenu for each category that has programs (made by
 * load_apps), then these.
 */
static const struct mitem start_tail[] = {
	{ NULL,            NULL,          A_SEP,      0, NULL },
	{ "Settings",      ic_settings16, A_SUB,      1, NULL },
	{ "Help",          ic_help16,     A_HELP,     0, NULL },
	{ "Run...",        ic_run16,      A_RUNBOX,   0, NULL },
	{ NULL,            NULL,          A_SEP,      0, NULL },
	{ "Shut Down...",  ic_shutdown16, A_SHUTDOWN, 0, NULL },
};

#define NITEMS(a)	((int)(sizeof(a) / sizeof((a)[0])))

/*
 * Programs installed on the data partition by sxpkg: /data/apps/<id>.app
 * files (name=, run=, term=, category= lines). Each goes in its category's
 * submenu after the built-in ones, read at start and again on SIGUSR1
 * (sxpkg sends it). A package can bring its own icons as
 * /data/lib/<id>/icon32.txt and icon16.txt: the same letters as icons.h,
 * one per pixel (see gen_icons.py). Without icon16.txt the small icon is
 * made from the big one.
 *
 * A package with several programs has a line entry=NAME|RUN|ICON for each,
 * and an entry of its own only on a system that doesn't know these lines.
 * ICON is the start of the names of its icons: write32.txt, write16.txt.
 *
 * On SX-Linux each user can have entries of their own as well, which need no
 * administrator: ~/.apps/<id>.app has the same lines, but run= is a command
 * for the shell, and the icon is ~/.apps/<id>.icon, 32 x 32 letters. The
 * library sxui writes them (ui_start_menu()). check_apps() sees a change in
 * either folder by itself.
 */
#define APPS_DIR	"/data/apps"
#define APPS_BIN	"/data/bin/"
#define APPS_LIB	"/data/lib/"
#ifdef SXLINUX
#define MAXAPPS		40
#define MAXINCAT	20		/* what fits on the screen in a menu */
#define APP_ID		30
#define APP_RUN		160
#else
#define MAXAPPS		12
#define MAXINCAT	12
#define APP_ID		8
#define APP_RUN		40
#endif
#define NBUILTIN	NITEMS(builtin)
static int napps;

struct app {
	char id[APP_ID + 1];
	char name[24];
	char run[APP_RUN];
	char art[9];		/* icon32.txt: "icon" */
	char user;		/* from ~/.apps */
	char cat;
	char term;
	char tried32;		/* looked for icon32.txt already */
	char *icon16;		/* malloc'ed art, or NULL */
	char *icon32;
};
static struct app apps[MAXAPPS];

/* every category's programs, one after the other; separators between */
static struct mitem progs[NBUILTIN + NCAT + MAXAPPS];

#define SUB_CAT		3		/* submenu number of the first category */
static struct mitem start_menu[NCAT + NITEMS(start_tail)];
static int nstart;

/* desktop right-click > Add Icon: the programs that have no icon yet */
#ifdef SXLINUX
#define NKNOWN		19
#else
#define NKNOWN		15
#endif
static struct mitem add_menu[NKNOWN + MAXAPPS];

static struct {
	const struct mitem *items;
	int n;
} submenus[SUB_CAT + NCAT] = {
	{ NULL, 0 },
	{ settings_menu, NITEMS(settings_menu) },
	{ add_menu, 0 },
};

struct dicon {
	const char *label;
	const char *icon;	/* 32x32 art */
	const char *icon16;	/* for the Add Icon menu */
	char act;
	const char *arg;
};

/*
 * Programs that can have a desktop icon, besides those installed on /data.
 * The first NDEFAULT are on a new desktop. The user's icons and where they
 * are on the desktop are kept in ICONS_FILE, one "column row name" line
 * each.
 */
static const struct dicon known_icons[] = {
	{ "Terminal",     ic_terminal32, ic_terminal16, A_RUN,   "nxterm" },
	{ "Files",        ic_files32,    ic_files16,    A_RUN,   "sxfiles" },
	{ "Text Editor",  ic_editor32,   ic_editor16,   A_RUN,   "nxedit" },
	{ "Calculator",   ic_calc32,     ic_calc16,     A_RUN,   "nxcalc" },
	{ "Image Viewer", ic_image32,    ic_image16,    A_IMAGE, NULL },
	{ "Minesweeper",  ic_mine32,     ic_mine16,     A_RUN,   "nxmine" },
	{ "Store",        ic_store32,    ic_store16,    A_RUN,   "sxstore" },
	{ "Trash",        ic_trash32,    ic_trash16,    A_TRASH, NULL },
	{ "Clock",        ic_clock32,    ic_clock16,    A_RUN,   "nxclock" },
	{ "World Map",    ic_world32,    ic_world16,    A_RUN,   "nxworld" },
	{ "Tetris",       ic_tetris32,   ic_tetris16,   A_RUN,   "nxtetris" },
	{ "Fractal",      ic_fract32,    ic_fract16,    A_RUN,   "sxfract" },
	{ "Backup",       ic_backup32,   ic_backup16,   A_RUN,   "sxbackup" },
	{ "Scan",         ic_scan32,     ic_scan16,     A_RUN,   "sxscan" },
	{ "USB Stick",    ic_usb32,      ic_usb16,      A_USB,   NULL },
#ifdef SXLINUX
	{ "Paint",        ic_paint32,    ic_paint16,    A_RUN,   "sxpaint" },
	{ "PDF Reader",   ic_read32,     ic_read16,     A_RUN,   "sxread" },
	{ "System Monitor", ic_monit32,  ic_monit16,    A_RUN,   "sxmon" },
	{ "User Accounts", ic_users32,   ic_users16,    A_RUN,   "sxusers" },
#endif
};
/* one too many for NKNOWN was dropped with only a warning once */
_Static_assert(NITEMS(known_icons) == NKNOWN, "NKNOWN is not the number of known_icons");
#define NDEFAULT	8
#define ICONS_FILE	user_file("sxdesk.icons")	/* see sxuser.h */
#define MAXICONS	(NKNOWN + MAXAPPS)

struct dslot {
	struct dicon d;
	signed char col, row;	/* its place on the desktop grid */
	char sel;		/* selected (several can be) */
};
static struct dslot icons[MAXICONS];
static int nicons;

static const char help_text[] =
	SYSNAME " desktop\n"
	"\n"
	"Double-click a desktop icon to open it.\n"
	"Drag icons to move them; drag a box over\n"
	"several to select them, Delete removes.\n"
	"Right-click the desktop to add one, an\n"
	"icon to remove it, or a program in the\n"
	"Start menu to add it.\n"
	"Files shows your folders; right-click a\n"
	"file for Copy, Delete, Rename and more.\n"
	"The Start menu lists programs by kind.\n"
	"Start > Settings changes the wallpaper,\n"
	"colours, Terminal look, mouse and time.\n"
	"Click the clock for a calendar.\n"
#ifdef SXLINUX
	"Alt+F4 closes a window. Ctrl+Alt+Backspace\n"
	"closes the desktop at any time.\n"
	"Start > Shut Down... to turn off safely.\n"
	"\n"
	"At the # prompt, type desktop to come back.";
#else
	"Ctrl+A closes the desktop at any time.\n"
	"Start > Shut Down... to turn off safely.\n"
	"\n"
	"At the # prompt, type sxdesk to come back.";
#endif

/* ---------- state ---------- */

static GR_WINDOW_ID desk, bar, dlg, rdlg, cal;
static GR_GC_ID gc, gcb;		/* gc: text etc, gcb: bitmaps */
static int scr_w, scr_h;

struct menu {
	GR_WINDOW_ID wid;		/* 0 when closed */
	const struct mitem *items;
	int n;
	int x, y, w, h;
	int sel;			/* highlighted item or -1 */
	int banner;			/* top level menu has the banner */
	int item_h;
	int open_sub;			/* item whose submenu is open, or -1 */
};
/*
 * 0 = Start menu (or a pop-up menu), 1 = submenu, 2 = the menu a
 * right-click on a program in the Start menu opens over them
 */
static struct menu menus[3];
static int pop_from;			/* level that menu 2 came from */
/*
 * While the Start menu is open, an invisible input-only window covers the
 * whole screen just under the menus, so a click anywhere outside them
 * (another program's window too) closes the menu, as on Windows 95. The
 * click is used up closing the menu.
 */
static GR_WINDOW_ID catcher;
static GR_WINDOW_ID menu_prev_focus;	/* window to give the keys back to */
static int kbd_level;			/* menu the arrow keys move in */
#define HOVER_MS	300
static int hover_pending;		/* a submenu open/close is waiting */
static int hover_item;			/* item to open, or -1 to close */
static unsigned long hover_due;

static int desk_sel = -1;		/* desktop icon with the keyboard focus;
					 * icons[].sel says which are selected */
static int menu_icon = -1;		/* icon a right-click menu is for */
static int menu_task = -1;		/* taskbar button it is for */
static int last_click_icon = -1;
static GR_TIMEOUT last_click_time;

static int dlg_choice;			/* 0 shut down, 1 restart, 2 exit */
static int dlg_pressed = -1;		/* button held down: 0 yes, 1 no */

static unsigned int mem_free, mem_total;
static int mem_valid;
#ifdef SXLINUX
static unsigned long mem_cache;		/* kB of disk cache (in mem_free) */
#endif
static int last_min = -1;

static signed char lut[128];		/* art letter -> colour index */
static const char art_keys[] = "kbgtrmoldBGCRMyw";
static const GR_COLOR art_cols[16] = {
	GR_RGB(0, 0, 0),       GR_RGB(0, 0, 128),     GR_RGB(0, 128, 0),
	GR_RGB(0, 128, 128),   GR_RGB(128, 0, 0),     GR_RGB(128, 0, 128),
	GR_RGB(128, 64, 0),    GR_RGB(192, 192, 192), GR_RGB(128, 128, 128),
	GR_RGB(0, 0, 255),     GR_RGB(0, 255, 0),     GR_RGB(0, 255, 255),
	GR_RGB(255, 0, 0),     GR_RGB(255, 0, 255),   GR_RGB(255, 255, 0),
	GR_RGB(255, 255, 255),
};

/* ---------- processes ---------- */

#ifdef SXLINUX
/*
 * A user's desktop (started by sxlogin) can't turn the computer off: it
 * ends with one of these and sxlogin, which is root, does it.
 */
#define SXDESK_POWEROFF	10
#define SXDESK_REBOOT	11
static int exit_code;
#else
#define exit_code	0
#endif

#ifdef SXLINUX
/* a session starts and ends with nothing copied: it may be private, and
 * what is in /tmp takes memory */
static void empty_clipboard(void)
{
	SxClipNew();
	SxClipDone();
}
#endif

static void exitwait(void)
{
	signal(SIGCHLD, SIG_IGN);
	GrClose();
	/* let the programs we started finish before the shell gets the tty */
	while (waitpid(-1, NULL, 0) != -1)
		continue;
#ifdef SXLINUX
	empty_clipboard();
#endif
	exit(exit_code);
}

/* SIGTERM: stop our whole process group (programs and Nano-X), then exit */
static void sigterm(int sig)
{
	signal(SIGTERM, SIG_IGN);
	kill(-getpid(), SIGTERM);
	exitwait();
}

/*
 * Nano-X has gone (Ctrl+A, or /bin/shutdown stopped it). On ELKS the
 * client library doesn't always notice a dead server and can wait for
 * it forever, which left a blank screen and no prompt. So stop our
 * programs and leave as soon as the server process ends.
 */
static void server_gone(void)
{
	signal(SIGCHLD, SIG_DFL);
	signal(SIGTERM, SIG_IGN);
	kill(-getpid(), SIGTERM);
	while (waitpid(-1, NULL, 0) != -1)	/* let scripts that ignore it finish */
		continue;
	_exit(0);
}

/*
 * Process ids are kept in an int: ELKS's pid_t is unsigned, so waitpid's
 * -1 (no children left) would otherwise look like a real process.
 */
static int server_pid = -1;		/* Nano-X, if we started it */

#ifdef SXLINUX
static const char *server_socket(void)
{
	const char *s = getenv("SXWIN_SOCKET");

	return s && *s ? s : GR_NAMED_SOCKET;
}
#else
#define server_socket()	GR_NAMED_SOCKET
#endif

static void reaper(int sig)
{
	int pid;

	signal(SIGCHLD, reaper);
	while ((pid = waitpid(-1, NULL, WNOHANG)) > 0) {
		if (pid == server_pid ||
		    (server_pid < 0 && access(server_socket(), F_OK) < 0))
			server_gone();
	}
}

/* start Nano-X ourselves (not via GrOpen), so we know its process id */
static void start_server(void)
{
	struct timeval tv;
	int i;

	if (access(server_socket(), F_OK) == 0)
		return;			/* already running */
	server_pid = vfork();
	if (server_pid == 0) {
#ifdef SXLINUX
		execl(BINDIR "sxwin", "sxwin", (char *)NULL);
#else
		execl("/bin/nano-x", "nano-x", (char *)NULL);
#endif
		_exit(1);
	}
	if (server_pid < 0)
		return;
	for (i = 0; i < 150 && access(server_socket(), F_OK) < 0; i++) {
		tv.tv_sec = 0;		/* wait up to 15 s for its socket */
		tv.tv_usec = 100000L;
		select(0, NULL, NULL, NULL, &tv);
	}
}

/* start BINDIR/prog with up to one argument */
static void run(const char *prog, const char *arg)
{
	char path[48];

	if (prog[0] == '/')
		strncpy(path, prog, sizeof(path) - 1);
	else
		snprintf(path, sizeof(path), BINDIR "%s", prog);
	path[sizeof(path) - 1] = '\0';
	if (vfork() == 0) {
		execl(path, prog, arg, (char *)NULL);
		_exit(1);
	}
}

/* run a shell command line, without waiting */
static void run_sh(const char *cmd)
{
	if (vfork() == 0) {
		execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
		_exit(1);
	}
}

/*
 * run a shell script. The ELKS kernel can't exec "#!" scripts (only the
 * shell falls back to running them), so start /bin/sh with the script as
 * its argument. $0 is then the script's path, which /bin/shutdown uses to
 * tell shutdown from reboot.
 */
static void run_script(const char *path)
{
	if (vfork() == 0) {
		execl("/bin/sh", "sh", path, (char *)NULL);
		_exit(1);
	}
}

static void message(const char *title, const char *text)
{
	if (vfork() == 0) {
#ifdef SXLINUX
		execl(BINDIR "sxmsg", "sxmsg", title, text, (char *)NULL);
#else
		execl(BINDIR "nxmsg", "nxmsg", "-ta", "1", title, text, (char *)NULL);
#endif
		_exit(1);
	}
}

/*
 * Is the program behind a menu item or icon on the card? SX-Linux gets
 * the SX-ELKS programs one at a time, and an entry that does nothing
 * when clicked is worse than none.
 */
static int prog_there(const char *prog)
{
	char path[48];

	if (prog[0] == '/')
		return access(prog, X_OK) == 0;
	snprintf(path, sizeof(path), BINDIR "%s", prog);
	return access(path, X_OK) == 0;
}

#ifdef SXLINUX
/* is there a USB chip (the kernel made /dev/usba for it); see sxusb.h */
static int usb_present(void)
{
	return access("/dev/usba", F_OK) == 0;
}
#endif

#ifdef SXLINUX
/* may the user change the computer's settings: root and the group wheel */
static int is_admin(void)
{
	gid_t g[64];
	int i, n = getgroups(64, g);

	if (getuid() == 0)
		return 1;
	for (i = 0; i < n; i++)
		if (g[i] == 10)
			return 1;
	return 0;
}
#endif

static int installed(char act, const char *arg)
{
	switch (act) {
	case A_RUN:
		return arg && prog_there(arg);
#ifdef SXLINUX
	case A_USB:			/* only with the USB chip */
		return usb_present() && prog_there("sxfiles");
#endif
	case A_TRASH:
	case A_EMPTY_TRASH:
#ifndef SXLINUX
	case A_USB:
#endif
	case A_OPEN_ICON:
		return act == A_OPEN_ICON || prog_there("sxfiles");
	case A_IMAGE:
#ifdef SXLINUX
		return prog_there("sxview");
#else
		return prog_there("nxselect") && prog_there("nxjpeg");
#endif
	case A_SETTINGS:
#ifdef SXLINUX
		/* the pages that Settings shows administrators only */
		if (arg && (!strcmp(arg, "datetime") || !strcmp(arg, "network")) &&
		    !is_admin())
			return 0;
#endif
		return prog_there("sxset");
	case A_HELP:
#ifdef SXLINUX
		return prog_there("sxmsg");
#else
		return prog_there("nxmsg");
#endif
	case A_APP_TERM:
		return prog_there("nxterm");
	default:
		return 1;
	}
}

static void open_image_viewer(void)
{
#ifdef SXLINUX
	run("sxview", NULL);	/* it has its own Open list */
#else
	/* pick a file with nxselect ("[]" = cancelled), show it with nxjpeg */
	run_sh("f=`" BINDIR "nxselect`; case \"$f\" in ''|'[]') ;; "
	       "*) exec " BINDIR "nxjpeg \"$f\" ;; esac");
#endif
}


/* ---------- drawing helpers ---------- */

static void init_lut(void)
{
	int i;

	memset(lut, -1, sizeof(lut));
	for (i = 0; i < 16; i++)
		lut[(int)art_keys[i]] = i;
}

#ifdef SXLINUX
/*
 * Each art's bitmaps, one for each colour it has, made once: building
 * them looked at every pixel once for each colour, every time an icon
 * was drawn, which was a third of the desktop's work in opening the
 * Start menu (callgrind). Kept by the art's text, size and a hash of it
 * (an icon read from a Store package may be freed and its memory used
 * for another).
 */
#define ART_CACHE 64
static struct art_cache {
	const char *art;
	unsigned long hash;
	short size, n;
	unsigned char col[16];
	GR_BITMAP *bits;	/* n bitmaps of size rows of (size+15)/16 words */
} art_cache[ART_CACHE];
static int art_cached;
#endif

/* draw size x size art (size <= 32) at x,y; '.' stays transparent */
static void draw_art(GR_DRAW_ID id, int x, int y, int size, const char *art)
{
	GR_BITMAP bits[64];
	int words = (size + 15) >> 4;
	int npix = size * size;
	unsigned int seen = 0;
	int c, i, px, py;
#ifdef SXLINUX
	unsigned long h = 5381;
	struct art_cache *ac = NULL;
	int k;

	for (i = 0; i < npix; i++) {
		c = lut[art[i] & 0x7f];
		h = h * 33 + (unsigned char)art[i];
		if (c >= 0)
			seen |= 1U << c;
	}
	for (k = 0; k < art_cached; k++)
		if (art_cache[k].art == art && art_cache[k].size == size &&
		    art_cache[k].hash == h)
			break;
	if (k < art_cached) {
		ac = &art_cache[k];
	} else if (art_cached < ART_CACHE) {
		int n = 0, b = size * words;
		GR_BITMAP *all;
		for (c = 0; c < 16; c++)
			if (seen & (1U << c))
				n++;
		all = calloc(n ? n * b : 1, sizeof(GR_BITMAP));
		if (all) {
			ac = &art_cache[art_cached++];
			ac->art = art;
			ac->hash = h;
			ac->size = size;
			ac->n = n;
			ac->bits = all;
			for (c = 0, n = 0; c < 16; c++)
				if (seen & (1U << c))
					ac->col[n++] = c;
			/* one pass: each pixel's bit in its colour's bitmap */
			for (py = 0, i = 0; py < size; py++)
				for (px = 0; px < size; px++, i++) {
					c = lut[art[i] & 0x7f];
					if (c < 0)
						continue;
					for (k = 0; ac->col[k] != c; k++)
						;
					all[k * b + py * words + (px >> 4)] |=
						0x8000 >> (px & 15);
				}
		}
	}
	if (ac) {
		for (k = 0; k < ac->n; k++) {
			GrSetGCForeground(gcb, art_cols[ac->col[k]]);
			GrBitmap(id, gcb, x, y, size, size,
				 ac->bits + k * size * words);
		}
		return;
	}
	/* the cache is full: build them as before */
#else
	for (i = 0; i < npix; i++) {
		c = lut[art[i] & 0x7f];
		if (c >= 0)
			seen |= 1U << c;
	}
#endif
	for (c = 0; c < 16; c++) {
		if (!(seen & (1U << c)))
			continue;
		memset(bits, 0, sizeof(bits));
		for (py = 0, i = 0; py < size; py++)
			for (px = 0; px < size; px++, i++)
				if (lut[art[i] & 0x7f] == c)
					bits[py * words + (px >> 4)] |= 0x8000 >> (px & 15);
		GrSetGCForeground(gcb, art_cols[c]);
		GrBitmap(id, gcb, x, y, size, size, bits);
	}
}

static void fill(GR_DRAW_ID id, GR_COLOR col, int x, int y, int w, int h)
{
	GrSetGCForeground(gc, col);
	GrFillRect(id, gc, x, y, w, h);
}

static void hline(GR_DRAW_ID id, GR_COLOR col, int x0, int x1, int y)
{
	GrSetGCForeground(gc, col);
	GrLine(id, gc, x0, y, x1, y);
}

static void vline(GR_DRAW_ID id, GR_COLOR col, int x, int y0, int y1)
{
	GrSetGCForeground(gc, col);
	GrLine(id, gc, x, y0, x, y1);
}

/* one line box: tl colour top/left, br colour bottom/right */
static void box3d(GR_DRAW_ID id, int x, int y, int w, int h, GR_COLOR tl, GR_COLOR br)
{
	hline(id, tl, x, x + w - 2, y);
	vline(id, tl, x, y, y + h - 2);
	hline(id, br, x, x + w - 1, y + h - 1);
	vline(id, br, x + w - 1, y, y + h - 1);
}

/* the edge of a window or a menu, as Win95 has it: a grey line, then a white
 * one */
static void window_edge(GR_DRAW_ID id, int x, int y, int w, int h)
{
	box3d(id, x, y, w, h, C_FACE, C_BLACK);
	box3d(id, x + 1, y + 1, w - 2, h - 2, C_WHITE, C_DKGRAY);
}

/* a button's: the white line is the outer one; pressed it is sunken */
static void raised(GR_DRAW_ID id, int x, int y, int w, int h)
{
	box3d(id, x, y, w, h, C_WHITE, C_BLACK);
	box3d(id, x + 1, y + 1, w - 2, h - 2, C_FACE, C_DKGRAY);
}

static void pressed(GR_DRAW_ID id, int x, int y, int w, int h)
{
	box3d(id, x, y, w, h, C_BLACK, C_WHITE);
	box3d(id, x + 1, y + 1, w - 2, h - 2, C_DKGRAY, C_FACE);
}

static int text_width(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, -1, GR_TFASCII, &w, &h, &b);
	return w;
}

static void text(GR_DRAW_ID id, GR_COLOR col, int x, int y, const char *s)
{
	GrSetGCForeground(gc, col);
	GrText(id, gc, x, y, (void *)s, -1, GR_TFASCII | GR_TFTOP);
}

static void bold(GR_DRAW_ID id, GR_COLOR col, int x, int y, const char *s)
{
	text(id, col, x, y, s);
	text(id, col, x + 1, y, s);
}

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

/* ---------- settings ---------- */

/* the files are described in sxconf.h; the Settings program writes them,
 * and a Restore in Backup */
static char wall_name[12] = WALL_DEFAULT;
static int desk_color = -1;		/* 0-15, or -1: the wallpaper's own */
static GR_COLOR hl_col = C_NAVY;	/* selected menu item, from the theme */
static GR_COLOR hl_text = C_WHITE;	/* its text */
static GR_COLOR hl_face = C_NAVY;	/* hl_col, or black if it's too light
					   to read on the grey face */
#define C_SEL		hl_col
#define C_SELTEXT	hl_text
#include "sxfield.h"
static volatile int reload_wanted;	/* SIGUSR1 from the Settings program */

static void load_settings(void)
{
	char word[12];

	strcpy(wall_name, WALL_DEFAULT);
	load_pref(WALL_PREF, wall_name, sizeof(wall_name));
	strcpy(word, "auto");
	load_pref(COLOR_PREF, word, sizeof(word));
	desk_color = parse_color(word);
	{
		unsigned char col[NTCOLS];
#ifdef SXLINUX
		static unsigned char frames_as[NTCOLS + 1];
		unsigned char now[NTCOLS + 1];
#endif

#ifdef SXLINUX
		use_look(col);
#else
		load_theme(col);
		set_theme_colors(col);
#endif
		hl_col = ega_cols[col[TC_SEL]];
		hl_text = ega_cols[col[TC_SELTEXT]];
		hl_face = (((hl_col >> 16) & 0xFF) >= 192 ||
			   ((hl_col >> 8) & 0xFF) >= 192 ||
			   (hl_col & 0xFF) >= 192) ? C_BLACK : hl_col;
#ifdef SXLINUX
		/* the frames in a new scheme; none are open at the start */
		memcpy(now, col, NTCOLS);
		now[NTCOLS] = load_title_font();
		if (bar && memcmp(now, frames_as, sizeof(now)))
			repaint_frames();
		memcpy(frames_as, now, sizeof(now));
#endif
	}

	/* the time zone, which Settings may have changed in /bootopts */
	{
		static char tz[TZ_SIZE + 3];
		char zone[TZ_SIZE];

		load_tz(zone, sizeof(zone));
		if (zone[0]) {
			snprintf(tz, sizeof(tz), "TZ=%s", zone);
			putenv(tz);
			tzset();
		}
	}
}

/* ---------- wallpaper ---------- */

/*
 * A wallpaper is a .sxw file in WALL_DIR, made by mkwall.py or mkart.py:
 * "SXW1", width and height (16 bit little endian), background colour,
 * flags, then rows of 4 bit pixels, two per byte, left pixel in the high
 * nibble, as EGA colour numbers. The desktop is painted in the
 * background colour, and pixels of that colour are not drawn. It is drawn
 * centred (each pixel 2x2 with the WALL_DOUBLE flag, for a full screen
 * picture), straight from the file a strip at a time, and only where the
 * desktop is exposed, so it costs little memory.
 */
#define WALL_STRIP	8
#define WALL_MAXW	320
#define WALL_WORDS	(WALL_MAXW / 16)
#define WALL_STARS	1		/* flag: sprinkle stars round it */
#define WALL_DOUBLE	2		/* flag: draw each pixel 2x2 */
#define NSTARS		90

static int wall_fd = -1;
static int wall_w, wall_h, wall_x, wall_y, wall_bg = 3, wall_flags;
static int wall_fw, wall_sc = 1;	/* width in the file, 1 or 2 times */
static GR_COLOR desk_col = C_TEAL;

static void open_wallpaper(void)
{
	char path[40];
	unsigned char hdr[10];

	if (wall_fd >= 0)
		close(wall_fd);
	wall_fd = -1;
	wall_bg = 3;			/* teal */
	wall_flags = 0;
	if (strcmp(wall_name, "none")) {
		snprintf(path, sizeof(path), WALL_DIR "%s.sxw", wall_name);
		wall_fd = open(path, O_RDONLY);
	}
	if (wall_fd >= 0) {
		if (read(wall_fd, hdr, 10) == 10 && !memcmp(hdr, "SXW1", 4) &&
		    (hdr[4] | (hdr[5] << 8)) <= WALL_MAXW) {
			wall_fw = hdr[4] | (hdr[5] << 8);
			wall_bg = hdr[8] & 15;
			wall_flags = hdr[9];
			wall_sc = (wall_flags & WALL_DOUBLE) ? 2 : 1;
			wall_w = wall_fw * wall_sc;
			wall_h = (hdr[6] | (hdr[7] << 8)) * wall_sc;
			wall_x = (scr_w - wall_w) / 2;
			wall_y = (scr_h - BAR_H - wall_h) / 2;
		} else {
			close(wall_fd);
			wall_fd = -1;
		}
	}
	desk_col = ega_cols[desk_color >= 0 ? desk_color : wall_bg];
	if (desk)
		GrSetWindowBackgroundColor(desk, desk_col);
}

/* the same stars every time: a small fixed pseudo-random sequence */
static void draw_stars(int ex, int ey, int ew, int eh)
{
	unsigned int r = 12345;
	int i, x, y;

	for (i = 0; i < NSTARS; i++) {
		r = r * 25173U + 13849U;
		x = (r >> 4) % scr_w;
		r = r * 25173U + 13849U;
		y = (r >> 4) % (scr_h - BAR_H);
		if (!in_rect(x, y, ex, ey, ew, eh) ||
		    in_rect(x, y, wall_x, wall_y, wall_w, wall_h))
			continue;
		GrSetGCForeground(gc, (i & 3) ? C_DKGRAY : C_WHITE);
		if (i % 7 == 0)
			GrSetGCForeground(gc, C_FACE);
		GrPoint(desk, gc, x, y);
	}
}

/* draw columns cx..cx+cw-1 (cw <= WALL_MAXW), rows y0..y1-1 of the wallpaper */
static void draw_wall_part(int cx, int cw, int y0, int y1)
{
	static unsigned char pix[WALL_STRIP * (WALL_MAXW / 2)];
	static GR_BITMAP bits[16][WALL_STRIP * WALL_WORDS];
	int rb = (wall_fw + 1) / 2;
	int words = (cw + 15) >> 4;
	int y, n, r, x, c, fy0, nrows;
	unsigned int seen;

	for (y = y0; y < y1; y += n) {
		n = y1 - y < WALL_STRIP ? y1 - y : WALL_STRIP;
		fy0 = (y - wall_y) / wall_sc;
		nrows = (y + n - 1 - wall_y) / wall_sc - fy0 + 1;
		lseek(wall_fd, 10L + (long)fy0 * rb, SEEK_SET);
		if (read(wall_fd, pix, nrows * rb) != nrows * rb)
			return;
		/* one pass: each pixel sets a bit in its colour's bitmap */
		seen = 0;
		for (r = 0; r < n; r++) {
			const unsigned char *p = pix + ((y + r - wall_y) / wall_sc - fy0) * rb;
			int base = r * words;
			for (c = 0; c < cw; c++) {
				int v;
				GR_BITMAP *b;
				x = (cx + c - wall_x) / wall_sc;
				v = (x & 1) ? (p[x >> 1] & 15) : (p[x >> 1] >> 4);
				b = bits[v];
				if (!(seen & (1U << v))) {
					seen |= 1U << v;
					memset(b, 0, sizeof(bits[0]));
				}
				b[base + (c >> 4)] |= 0x8000 >> (c & 15);
			}
		}
		seen &= ~(1U << wall_bg);	/* already painted */
		for (c = 0; c < 16; c++) {
			if (!(seen & (1U << c)))
				continue;
			GrSetGCForeground(gcb, ega_cols[c]);
			GrBitmap(desk, gcb, cx, y, cw, n, bits[c]);
		}
	}
}

static void draw_wallpaper(int ex, int ey, int ew, int eh)
{
	int x0 = ex > wall_x ? ex : wall_x;
	int x1 = ex + ew < wall_x + wall_w ? ex + ew : wall_x + wall_w;
	int y0 = ey > wall_y ? ey : wall_y;
	int y1 = ey + eh < wall_y + wall_h ? ey + eh : wall_y + wall_h;
	int cx;

	if (wall_fd < 0)
		return;
	if ((wall_flags & WALL_STARS) && (desk_color < 0 || desk_color == wall_bg))
		draw_stars(ex, ey, ew, eh);
	if (x0 >= x1 || y0 >= y1)
		return;
	/* a strip at most WALL_MAXW wide at a time, so the buffers stay small */
	for (cx = x0; cx < x1; cx += WALL_MAXW)
		draw_wall_part(cx, x1 - cx < WALL_MAXW ? x1 - cx : WALL_MAXW, y0, y1);
}

/* ---------- taskbar ---------- */

static void update_memory(void)
{
#ifdef ELKS
	static int fd = -1, pm = -1;
	struct mem_usage mu;

	if (pm < 0)
		pm = running_pm();
	if (fd < 0)
		fd = open("/dev/kmem", O_RDONLY);
	mem_valid = fd >= 0 && ioctl(fd, MEM_GETUSAGE, &mu) == 0;
	if (mem_valid) {
		mem_total = mu.main_used + mu.main_free;
		mem_free = mu.main_free;
		if (pm) {		/* new programs can go in XMS too */
			mem_total += mu.xms_used + mu.xms_free;
			mem_free += mu.xms_free;
		}
	}
#elif defined(SXLINUX)
	/*
	 * Free memory as programs see it: MemFree plus the disk cache, which
	 * Linux gives back when a program needs it (3.7 has no MemAvailable).
	 */
	char buf[512], *p;
	unsigned long total = 0, avail = 0, cache = 0;
	int fd, n;

	mem_valid = 0;
	fd = open("/proc/meminfo", O_RDONLY);
	if (fd < 0)
		return;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return;
	buf[n] = '\0';
	for (p = buf; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
		if (!strncmp(p, "MemTotal:", 9))
			total = strtoul(p + 9, NULL, 10);
		else if (!strncmp(p, "MemFree:", 8))
			avail += strtoul(p + 8, NULL, 10);
		else if (!strncmp(p, "Buffers:", 8))
			cache += strtoul(p + 8, NULL, 10);
		else if (!strncmp(p, "Cached:", 7))
			cache += strtoul(p + 7, NULL, 10);
	}
	mem_valid = total > 0;
	mem_total = total;
	mem_free = avail + cache;
	mem_cache = cache;
#endif
}

#ifdef SXLINUX
/*
 * CPU use, from /proc/stat's first line (time in each state since boot):
 * the share of the time since the last sample that wasn't idle. Sampled
 * every CPU_EVERY seconds; the last CPU_HIST samples make the graphs.
 */
#define CPU_EVERY	2
#define CPU_HIST	107		/* 2-pixel columns in the panel's graph */
static unsigned char cpu_hist[CPU_HIST];	/* percent, oldest first */
static int cpu_n;			/* samples so far, up to CPU_HIST */
static unsigned long cpu_busy0, cpu_total0;

static void update_cpu(void)
{
	char buf[160], *p;
	unsigned long v, busy = 0, total = 0;
	int fd, n, i, pct;

	fd = open("/proc/stat", O_RDONLY);
	if (fd < 0)
		return;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n < 4 || strncmp(buf, "cpu ", 4))
		return;
	buf[n] = '\0';
	/* user nice system idle iowait irq softirq ...: idle and iowait are
	 * the waiting */
	p = buf + 4;
	for (i = 0; i < 8; i++) {
		v = strtoul(p, &p, 10);
		total += v;
		if (i != 3 && i != 4)
			busy += v;
		if (*p != ' ')
			break;
	}
	if (cpu_total0 && total > cpu_total0) {
		pct = (int)((busy - cpu_busy0) * 100 / (total - cpu_total0));
		if (pct > 100)
			pct = 100;
		if (cpu_n == CPU_HIST)
			memmove(cpu_hist, cpu_hist + 1, CPU_HIST - 1);
		else
			cpu_n++;
		cpu_hist[cpu_n - 1] = pct;
	}
	cpu_busy0 = busy;
	cpu_total0 = total;
}
#endif

static void tray_text(char *buf, int size)
{
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);
	int h = tm->tm_hour % 12;

	if (h == 0)
		h = 12;
#ifdef SXLINUX
	/* the CPU and memory meters beside it say the rest */
	if (1)
		snprintf(buf, size, "%d:%02d %s", h, tm->tm_min,
			tm->tm_hour < 12 ? "AM" : "PM");
	else
#endif
	if (mem_valid && mem_free >= 1024)	/* PM image: e.g. "11.8M free" */
		snprintf(buf, size, "%u.%uM free   %d:%02d %s", mem_free / 1024,
			(mem_free % 1024) * 10 / 1024, h, tm->tm_min,
			tm->tm_hour < 12 ? "AM" : "PM");
	else if (mem_valid)
		snprintf(buf, size, "%uK free   %d:%02d %s", mem_free, h, tm->tm_min,
			tm->tm_hour < 12 ? "AM" : "PM");
	else
		snprintf(buf, size, "%d:%02d %s", h, tm->tm_min,
			tm->tm_hour < 12 ? "AM" : "PM");
	last_min = tm->tm_min;
}

static int tray_x, tray_w;
static int icons_w;		/* of the tray box: what programs' icons take */
#ifdef SXLINUX
static int ntrayicons;
#endif
static int ntasks;			/* open windows on the taskbar */
static void draw_tasks(void);

/* what the pop-up over the tray shows */
enum { POP_CAL, POP_SYS, POP_NET };
static int cal_sys;

#ifdef SXLINUX
/*
 * The tray's two meters, left of the clock: CPU use over the last
 * samples (green columns, newest on the right) and memory in use by
 * programs (a yellow level). A click on either opens the System panel.
 * Each pixel is drawn once, in its final colour (no flicker).
 */
#define METER_W		16
#define METER_H		16
#define NET_X		(6 + METER_W + 3 + METER_W + 4)	/* the network icon */
#define METERS_W	(NET_X + 16 + 3)		/* tray part */
#define METER_Y		(START_Y + 3)
#define C_GREEN		GR_RGB(0, 255, 0)
#define C_YELLOW	GR_RGB(255, 255, 0)

/* all: with their frames; else only the columns that changed since */
static void draw_meters(int all)
{
	static signed char shown[(METER_W - 2) / 2 + 1];
	int x = tray_x + 6, i, k, hgt;

	if (all) {
		memset(shown, -1, sizeof(shown));
		box3d(bar, x, METER_Y, METER_W, METER_H, C_DKGRAY, C_WHITE);
		box3d(bar, x + METER_W + 3, METER_Y, METER_W, METER_H,
			C_DKGRAY, C_WHITE);
	}
	for (i = 0; i < (METER_W - 2) / 2; i++) {
		k = cpu_n - (METER_W - 2) / 2 + i;
		hgt = k >= 0 ? (cpu_hist[k] * (METER_H - 2) + 50) / 100 : 0;
		if (k >= 0 && cpu_hist[k] && !hgt)
			hgt = 1;	/* anything at all shows */
		if (hgt == shown[i])
			continue;
		shown[i] = hgt;
		fill(bar, C_BLACK, x + 1 + 2 * i, METER_Y + 1, 2,
			METER_H - 2 - hgt);
		if (hgt)
			fill(bar, C_GREEN, x + 1 + 2 * i,
				METER_Y + METER_H - 1 - hgt, 2, hgt);
	}
	x += METER_W + 3;
	hgt = mem_valid && mem_total ? (int)((unsigned long)(mem_total -
		mem_free) * (METER_H - 2) / mem_total) : 0;
	if (hgt == shown[i])
		return;
	shown[i] = hgt;
	fill(bar, C_BLACK, x + 1, METER_Y + 1, METER_W - 2, METER_H - 2 - hgt);
	if (hgt)
		fill(bar, C_YELLOW, x + 1, METER_Y + METER_H - 1 - hgt,
			METER_W - 2, hgt);
}

/*
 * The network icon beside them: two computers, grey with a red cross
 * when the router doesn't answer (sxnetconf.h says how that is known).
 * A click opens the Network panel.
 */
#define NET_EVERY	5		/* seconds between looks */
static struct netinfo net;
static int net_on = -1;			/* the icon drawn: 1 connected */
static int net_misses;

static void draw_net_icon(void)
{
	if (!tray_w)			/* the tray isn't laid out yet */
		return;
	draw_art(bar, tray_x + NET_X, METER_Y, 16, net_on ? ic_net16 : ic_netoff16);
}

/* look at the network again; 1 if the icon has to change */
static int update_net(void)
{
	int all = cal && cal_sys == POP_NET, on, ok = net.router_ok;

	net_info(&net, all);
	net_poke(&net);			/* the answer is there next time */
	if (net.router_ok < 0)		/* not asked before: as it was */
		net.router_ok = ok;
	/* one missing answer can be a busy router */
	if (net_state(&net) == NET_NOROUTER && ++net_misses < 2)
		net.router_ok = 1;
	else if (net_state(&net) != NET_NOROUTER)
		net_misses = 0;
	on = net_state(&net) == NET_OK;
	if (on == net_on)
		return 0;
	net_on = on;
	return 1;
}
#else
#define METERS_W	0
#endif

/*
 * The icons that programs put beside the clock are 16 x 16 windows of theirs
 * in the taskbar (SxTray(), ui_tray() in sxui): count them and put them in
 * their places, the newest one at the left. Clicks go to the program.
 */
#ifdef SXLINUX
#define TRAYICON_W	19

static int place_icons(int x, int move)
{
	GR_WINDOW_INFO wi;
	GR_WINDOW_ID w;
	int n = 0;

	GrGetWindowInfo(bar, &wi);
	for (w = wi.child; w; w = wi.sibling) {		/* the newest first */
		GrGetWindowInfo(w, &wi);
		if (wi.wid != w)
			break;
		if (!wi.mapped)
			continue;
		if (move && (wi.x != x + n * TRAYICON_W || wi.y != METER_Y))
			GrMoveWindow(w, x + n * TRAYICON_W, METER_Y);
		n++;
	}
	return n;
}
#endif

static void draw_tray(void)
{
	char buf[40];
	int w, icons = 0, left = tray_x - icons_w;

	tray_text(buf, sizeof(buf));
	w = text_width(buf) + 18 + METERS_W;
#ifdef SXLINUX
	icons = ntrayicons * TRAYICON_W + (ntrayicons ? 3 : 0);
#endif
	if (w != tray_w || icons != icons_w) {
		int was = tray_w;

		tray_w = w;
		tray_x = scr_w - tray_w - 2;
		icons_w = icons;
		if (was && tray_x - icons_w > left)	/* got narrower */
			fill(bar, C_FACE, left, START_Y, tray_x - icons_w - left,
			     START_H);
		if (was && ntasks)
			draw_tasks();
#ifdef SXLINUX
		place_icons(tray_x - icons_w + 6, 1);
#endif
	}
	left = tray_x - icons_w;
	fill(bar, C_FACE, left + 1, START_Y + 1, tray_w + icons_w - 2, START_H - 2);
	box3d(bar, left, START_Y, tray_w + icons_w, START_H, C_DKGRAY, C_WHITE);
	text(bar, C_BLACK, tray_x + 9 + METERS_W, START_Y + 4, buf);
#ifdef SXLINUX
	draw_meters(1);
	draw_net_icon();
#endif
}

/* buttons for the open windows, between the Start button and the tray */
#define MAXTASKS	12		/* the PM image runs up to ~10 programs */
#define TASK_TITLE	24
#define TASK_X0		(START_X + START_W + 4)

struct task {
	GR_WINDOW_ID cont;		/* WM frame, a child of the root */
	GR_WINDOW_ID client;		/* the program's window */
	char mapped;			/* 0 = minimized */
	char title[TASK_TITLE];
	const char *icon;
	char *own;			/* the icon that the program gave it */
	int fit_w;			/* button width fit_len was made for */
	int fit_len;			/* characters of title that fit */
};
static struct task tasks[MAXTASKS];
static GR_WINDOW_ID focus_win;

static const struct {
	const char *title;
	const char *icon;
} title_icons[] = {
	{ "Terminal",    ic_terminal16 },
	{ "Files",       ic_files16 },
	{ "Files - Trash", ic_trash16 },	/* after Files: the last match wins */
	{ "Backup",      ic_backup16 },
	{ "Store",       ic_store16 },
	{ "Text Editor", ic_editor16 },
	{ "Calculator",  ic_calc16 },
	{ "Clock",       ic_clock16 },
	{ "Minesweeper", ic_mine16 },
	{ "Tetris",      ic_tetris16 },
	{ "World",       ic_world16 },
	{ "Fractal",     ic_fract16 },
	{ "Run",         ic_run16 },
	{ "Image Viewer", ic_image16 },
	{ "Scan",        ic_scan16 },
	{ "Print",       ic_print16 },
	{ "Settings",    ic_settings16 },
	{ "Format USB Stick", ic_usb16 },
	{ "Help",        ic_help16 },
#ifdef SXLINUX
	{ "Paint",       ic_paint16 },
	{ "PDF Reader",  ic_read16 },
	{ "System Monitor", ic_monit16 },
	{ "User Accounts", ic_users16 },
	{ "Permissions", ic_users16 },
#endif
};

static int is_ours(GR_WINDOW_ID w);

static int task_button_w(void)
{
	int avail = tray_x - icons_w - 4 - TASK_X0;
	int w;

	if (!ntasks)
		return 0;
	w = (avail - 3 * (ntasks - 1)) / ntasks;
	return w > 150 ? 150 : w;
}

#ifdef SXLINUX
/* a program's menu or list, open for a moment: it may cover the taskbar */
static int is_popup(const GR_WINDOW_INFO *wi)
{
	return (wi->props & SX_WM_PROPS_POPUP) == SX_WM_PROPS_POPUP;
}
#define OWNED		SX_WM_PROPS_OWNED
#else
#define is_popup(wi)	0
#define OWNED		0
#endif

/* the taskbar icon that goes with a window's title */
static const char *title_icon(const char *title)
{
	const char *icon = ic_app16;
	int t;

	for (t = 0; t < NITEMS(title_icons); t++)
		if (!strncmp(title, title_icons[t].title,
		    strlen(title_icons[t].title)))
			icon = title_icons[t].icon;
	for (t = 0; t < napps; t++)	/* a Store program's own icon */
		if (apps[t].icon16 && !apps[t].term &&
		    !strncmp(title, apps[t].name, strlen(apps[t].name)))
			icon = apps[t].icon16;
	return icon;
}

/* a window that covers the whole screen, or a dialog of one: the taskbar
 * stays below it */
static int over_bar(const GR_WINDOW_INFO *wi)
{
#ifdef SXLINUX
	GR_WINDOW_INFO cl;

	if (wi->props & SX_WM_PROPS_FULL)
		return 1;
	if (!wi->child)
		return 0;
	GrGetWindowInfo(wi->child, &cl);
	if (cl.props & SX_WM_PROPS_OWNED) {
		GrGetWindowInfo(SxGetOwner(cl.wid), &cl);
		return (cl.props & SX_WM_PROPS_FULL) != 0;
	}
#else
	(void)wi;
#endif
	return 0;
}

/* find the windows the WM framed; returns 1 if the list changed */
static void raise_bar(void);

static int scan_tasks(void)
{
	struct task nt[MAXTASKS];
	GR_WINDOW_ID cont[MAXTASKS], client[MAXTASKS];
	char mapped[MAXTASKS];
	GR_WINDOW_INFO ri, ci, cl;
	GR_WINDOW_ID w;
	int n = 0, k, i, changed = 0;
	int seen_bar = 0, bar_covered = 0, others = 0;

	GrGetWindowInfo(GR_ROOT_WINDOW_ID, &ri);
	for (w = ri.child; w && n < MAXTASKS; w = ci.sibling) {
		GrGetWindowInfo(w, &ci);
		/* top to bottom: a window above the taskbar that reaches it
		 * (moved, maximized or restored there) covers it */
		if (w == bar)
			seen_bar = 1;
		else if (!seen_bar && !is_ours(w) && ci.mapped &&
		    !is_popup(&ci) && !over_bar(&ci) &&
		    ci.y + ci.height > scr_h - BAR_H)
			bar_covered = 1;
#ifdef SXLINUX
		/* the front window has the whole screen, but the bar came
		 * over it with a menu or a window that is gone now */
		if (w != bar && ci.mapped && !others++ && seen_bar && over_bar(&ci)) {
			if (ci.child && !(ci.props & SX_WM_PROPS_FULL))
				GrRaiseWindow(SxGetOwner(ci.child));
			else
				GrRaiseWindow(w);
		}
#endif
		if (is_ours(w) || !ci.child)
			continue;
		GrGetWindowInfo(ci.child, &cl);
		if (cl.props & OWNED)	/* a dialog: its owner has the button */
			continue;
		/* a minimized frame is unmapped but its program's window isn't */
		if (!cl.mapped || !(cl.props & GR_WM_PROPS_CAPTION) ||
		    ci.child == dlg || ci.child == rdlg)
			continue;
		cont[n] = w;
		client[n] = ci.child;
		mapped[n] = ci.mapped;
		n++;
	}

	/* keep the old order, add new windows at the end */
	k = 0;
	for (i = 0; i < ntasks; i++) {
		int j;
		for (j = 0; j < n; j++)
			if (cont[j] == tasks[i].cont)
				break;
		if (j == n) {
			free(tasks[i].own);
			changed = 1;
			continue;
		}
		nt[k] = tasks[i];
		if (nt[k].mapped != mapped[j])
			changed = 1;
		nt[k].mapped = mapped[j];
		cont[j] = 0;
		k++;
	}
	for (i = 0; i < n; i++) {
		GR_WM_PROPERTIES props;

		if (!cont[i])
			continue;
		changed = 1;
		memset(&nt[k], 0, sizeof(nt[k]));
		nt[k].cont = cont[i];
		nt[k].client = client[i];
		nt[k].mapped = mapped[i];
		GrGetWMProperties(client[i], &props);
		if (props.title) {
			strncpy(nt[k].title, (char *)props.title, TASK_TITLE - 1);
			free(props.title);
		}
		nt[k].icon = title_icon(nt[k].title);
#ifdef SXLINUX
		nt[k].own = malloc(16 * 16);
		if (nt[k].own && SxGetIcon(client[i], nt[k].own)) {
			nt[k].icon = nt[k].own;
		} else {
			free(nt[k].own);
			nt[k].own = NULL;
		}
#endif
		k++;
	}
	if (changed) {
		memcpy(tasks, nt, k * sizeof(nt[0]));
		ntasks = k;
	}
	if (bar_covered)
		raise_bar();
	return changed;
}

static int task_active(const struct task *t)
{
	return t->mapped && (focus_win == t->client || focus_win == t->cont);
}

static void draw_tasks(void)
{
	int bw = task_button_w();
	int i, x = TASK_X0;
	char buf[TASK_TITLE + 3];

	fill(bar, C_FACE, TASK_X0, START_Y, tray_x - icons_w - 2 - TASK_X0,
	     START_H);
	if (bw < 24)
		return;
	for (i = 0; i < ntasks; i++, x += bw + 3) {
		struct task *t = &tasks[i];
		int act = task_active(t), d = act ? 1 : 0;
		int room = bw - 26;

		if (act)
			pressed(bar, x, START_Y, bw, START_H);
		else
			raised(bar, x, START_Y, bw, START_H);
		draw_art(bar, x + 4 + d, START_Y + 3 + d, 16, t->icon);
		if (t->fit_w != bw) {	/* trim the title to fit, with "..." */
			int len = strlen(t->title);
			strcpy(buf, t->title);
			while (len > 0 && text_width(buf) > room) {
				len--;
				strcpy(buf + len, "...");
			}
			t->fit_w = bw;
			t->fit_len = len;
		}
		strcpy(buf, t->title);
		if (t->fit_len < (int)strlen(t->title))
			strcpy(buf + t->fit_len, "...");
		if (act)
			bold(bar, C_BLACK, x + 23 + d, START_Y + 4 + d, buf);
		else
			text(bar, C_BLACK, x + 23, START_Y + 4, buf);
	}
}

/*
 * keep the taskbar, and the Start menu if open, above other windows.
 * Only restack what is out of place: raising the bar over an open menu
 * and the menu back over it made the whole menu repaint each time.
 */
static void raise_bar(void)
{
	GR_WINDOW_INFO ri, wi;
	GR_WINDOW_ID w;
	int pos = 0, bar_pos = -1, m0_pos = -1, m1_pos = -1, m2_pos = -1, first_other = -1;
	int cat_pos = -1;

	GrGetWindowInfo(GR_ROOT_WINDOW_ID, &ri);
	for (w = ri.child; w; w = wi.sibling, pos++) {	/* top to bottom */
		GrGetWindowInfo(w, &wi);
		if (menus[0].wid && w == menus[0].wid)
			m0_pos = pos;
		else if (menus[1].wid && w == menus[1].wid)
			m1_pos = pos;
		else if (menus[2].wid && w == menus[2].wid)
			m2_pos = pos;
		else if (catcher && w == catcher)
			cat_pos = pos;
		else if (w == bar)
			bar_pos = pos;
		else if (wi.mapped && first_other < 0 && !is_popup(&wi) &&
			 !over_bar(&wi))
			first_other = pos;
	}
	if (bar_pos < 0 || (first_other >= 0 && first_other < bar_pos)) {
		GrRaiseWindow(bar);
		bar_pos = -1;			/* now above the menus too */
	}
	/* the click catcher goes over the bar, the menus over it */
	if (catcher && (bar_pos < 0 || cat_pos > bar_pos ||
	    (first_other >= 0 && cat_pos > first_other))) {
		GrRaiseWindow(catcher);
		bar_pos = -1;			/* treat as: menus must come up */
	}
	/* the menus go above the bar and all other windows, submenu on top */
	if (menus[0].wid && (bar_pos < 0 || m0_pos > bar_pos ||
	    (first_other >= 0 && m0_pos > first_other))) {
		GrRaiseWindow(menus[0].wid);
		m0_pos = -2;			/* now the top window */
	}
	if (menus[1].wid && (bar_pos < 0 || m1_pos > bar_pos ||
	    (first_other >= 0 && m1_pos > first_other) ||
	    (menus[0].wid && m1_pos > m0_pos))) {
		GrRaiseWindow(menus[1].wid);
		m1_pos = -2;
	}
	if (menus[2].wid && (bar_pos < 0 || m2_pos > bar_pos ||
	    (first_other >= 0 && m2_pos > first_other) ||
	    m2_pos > m0_pos || m2_pos > m1_pos))
		GrRaiseWindow(menus[2].wid);
}

#ifdef SXLINUX
/*
 * The window with the keyboard may be a dialog, inside a program's window or
 * in a window of its own that belongs to it: then the program's window is the
 * active one, and its button the pressed one.
 */
static GR_WINDOW_ID focus_task(GR_WINDOW_ID f)
{
	GR_WINDOW_INFO wi;
	int i;

	while (f && f != GR_ROOT_WINDOW_ID && !is_ours(f)) {
		for (i = 0; i < ntasks; i++)
			if (tasks[i].client == f || tasks[i].cont == f)
				return tasks[i].client;
		GrGetWindowInfo(f, &wi);
		if (wi.wid != f)		/* closed just now */
			break;
		f = wi.props & SX_WM_PROPS_OWNED ? SxGetOwner(f) : wi.parent;
	}
	return f;
}
#endif

/* rescan windows and focus; redraw the buttons if anything changed */
static void update_tasks(int force)
{
	GR_WINDOW_ID f = GrGetFocus();
	int changed = scan_tasks();
	int i;

#ifdef SXLINUX
	f = focus_task(f);
#endif

	/* the window in front may have changed its title (Files does), and
	 * so may the one that was, just before another came to the front
	 * (Paint: Save and Print) */
	for (i = 0; i < ntasks; i++) {
		GR_WM_PROPERTIES props;

		if (tasks[i].client != f && tasks[i].cont != f &&
		    tasks[i].client != focus_win && tasks[i].cont != focus_win)
			continue;
		GrGetWMProperties(tasks[i].client, &props);
		if (props.title) {
			if (strncmp(tasks[i].title, (char *)props.title, TASK_TITLE - 1)) {
				strncpy(tasks[i].title, (char *)props.title, TASK_TITLE - 1);
				tasks[i].fit_w = -1;
				if (!tasks[i].own)
					tasks[i].icon = title_icon(tasks[i].title);
				changed = 1;
			}
			free(props.title);
		}
	}

	if (changed || f != focus_win || force) {
		/* a window clicked to the front may cover the taskbar */
		if (f != focus_win)
			raise_bar();
		focus_win = f;
		draw_tasks();
	}
}

/* the taskbar button at px, or -1 */
static int task_at(int px)
{
	int bw = task_button_w();
	int i;

	if (bw < 24 || px < TASK_X0)
		return -1;
	i = (px - TASK_X0) / (bw + 3);
	if (i >= ntasks || (px - TASK_X0) % (bw + 3) >= bw)
		return -1;
	return i;
}

/* hide a window; the display server makes the one behind it active */
static void minimize(struct task *t)
{
	GrUnmapWindow(t->cont);
#ifndef SXLINUX
	GrSetFocus(desk);
#endif
}

/* the keyboard goes to t's window */
static void focus_to(struct task *t)
{
#ifdef SXLINUX
	GrSetFocus(t->cont);	/* sxwin: to a dialog that is open in it */
#else
	GrSetFocus(t->client);
#endif
}

/* Restore, Minimize or Close from a taskbar button's menu */
static void task_action(char act)
{
	struct task *t;

	if (menu_task < 0 || menu_task >= ntasks)
		return;
	t = &tasks[menu_task];
	switch (act) {
	case A_TASK_RESTORE:
		GrMapWindow(t->cont);
		GrRaiseWindow(t->cont);
		focus_to(t);
		raise_bar();
		break;
	case A_TASK_MIN:
		minimize(t);
		break;
	case A_TASK_CLOSE:
		GrCloseWindow(t->client);	/* the program is asked to close */
		break;
	}
	update_tasks(1);
}

static void task_click(int px)
{
	int i = task_at(px);
	struct task *t;

	if (i < 0)
		return;
	t = &tasks[i];
	if (!t->mapped) {			/* restore */
		GrMapWindow(t->cont);
		GrRaiseWindow(t->cont);
		focus_to(t);
	} else if (task_active(t)) {
		minimize(t);
	} else {				/* bring to the front */
		GrRaiseWindow(t->cont);
		focus_to(t);
	}
	raise_bar();
	update_tasks(1);
}

static void draw_start_button(void)
{
	int down = menus[0].wid != 0 && menus[0].banner;
	int d = down ? 1 : 0;

	fill(bar, C_FACE, START_X, START_Y, START_W, START_H);
	if (down)
		pressed(bar, START_X, START_Y, START_W, START_H);
	else
		raised(bar, START_X, START_Y, START_W, START_H);
	draw_art(bar, START_X + 4 + d, START_Y + 3 + d, 16, ic_chip16);
	bold(bar, C_BLACK, START_X + 23 + d, START_Y + 4 + d, "Start");
}

static void draw_bar(void)
{
	hline(bar, C_FACE, 0, scr_w - 1, 0);
	hline(bar, C_WHITE, 0, scr_w - 1, 1);
	draw_start_button();
	draw_tray();
	draw_tasks();
}

/* ---------- desktop ---------- */

static int grid_rows(void)
{
	return (scr_h - BAR_H - 8) / CELL_H;
}

static int grid_cols(void)
{
	return (scr_w - 8) / CELL_W;
}

static void icon_cell(int i, int *x, int *y)
{
	*x = 4 + icons[i].col * CELL_W;
	*y = 4 + icons[i].row * CELL_H;
}

/*
 * The Trash icon shows whether anything is in this user's Trash
 * (sxtrash.h). Checked every few seconds (check_trash), as Files doesn't
 * tell the desktop.
 */
static int trash_full;

static void clear_cell(int col, int row);

static void check_trash(void)
{
	int i, full = trash_has_items();

	if (full == trash_full)
		return;
	trash_full = full;
	for (i = 0; i < nicons; i++)
		if (icons[i].d.act == A_TRASH)
			clear_cell(icons[i].col, icons[i].row);	/* repainted */
}

static void draw_desk_icon(int i)
{
	int x, y, tw, tx;
	const char *s = icons[i].d.label;
	const char *art = icons[i].d.icon;

	if (icons[i].d.act == A_TRASH && trash_full)
		art = ic_trashfull32;
	icon_cell(i, &x, &y);
	fill(desk, desk_col, x, y + ICON_TOP + 34, CELL_W, 16);
	draw_art(desk, x + (CELL_W - 32) / 2, y + ICON_TOP, 32, art);
	tw = text_width(s);
	tx = x + (CELL_W - tw) / 2;
	if (icons[i].sel) {
		fill(desk, hl_col, tx - 2, y + ICON_TOP + 35, tw + 4, 14);
		/* dotted focus outline would go here; keep it simple */
	}
	text(desk, icons[i].sel ? hl_text : C_WHITE, tx, y + ICON_TOP + 35, s);
}

static void draw_desk(int ex, int ey, int ew, int eh)
{
	int i, x, y;

	draw_wallpaper(ex, ey, ew, eh);
	for (i = 0; i < nicons; i++) {
		icon_cell(i, &x, &y);
		if (x < ex + ew && x + CELL_W > ex && y < ey + eh && y + CELL_H > ey)
			draw_desk_icon(i);
	}
}

static int desk_hit(int px, int py)
{
	int i, x, y;

	for (i = 0; i < nicons; i++) {
		icon_cell(i, &x, &y);
		if (in_rect(px, py, x + (CELL_W - 36) / 2, y + ICON_TOP - 2, 36, 36) ||
		    in_rect(px, py, x, y + ICON_TOP + 34, CELL_W, 16))
			return i;
	}
	return -1;
}

/* select icon i alone (-1: none) */
static void desk_select(int i)
{
	int k;

	desk_sel = i;
	for (k = 0; k < nicons; k++)
		if (icons[k].sel != (k == i)) {
			icons[k].sel = k == i;
			draw_desk_icon(k);
		}
}

static int nselected(void)
{
	int k, n = 0;

	for (k = 0; k < nicons; k++)
		n += icons[k].sel;
	return n;
}

/* ---------- the user's desktop icons ---------- */

static int icon_at(int col, int row)
{
	int i;

	for (i = 0; i < nicons; i++)
		if (icons[i].col == col && icons[i].row == row)
			return i;
	return -1;
}

/* the first empty place, down the columns from the top left */
static int free_cell(int *col, int *row)
{
	int c, r;

	for (c = 0; c < grid_cols(); c++)
		for (r = 0; r < grid_rows(); r++)
			if (icon_at(c, r) < 0) {
				*col = c;
				*row = r;
				return 1;
			}
	return 0;
}

/* keyboard order: down each column, then the next column */
static void sort_icons(void)
{
	int i, k;

	for (i = 1; i < nicons; i++)
		for (k = i; k > 0 && (icons[k - 1].col > icons[k].col ||
		    (icons[k - 1].col == icons[k].col &&
		     icons[k - 1].row > icons[k].row)); k--) {
			struct dslot t = icons[k - 1];

			icons[k - 1] = icons[k];
			icons[k] = t;
			if (desk_sel == k)
				desk_sel = k - 1;
			else if (desk_sel == k - 1)
				desk_sel = k;
		}
}

static const char *app_icon32(struct app *a);

/* a program by its name: a built-in one, or one installed on /data */
static int find_program(const char *name, struct dicon *d)
{
	int i;

	for (i = 0; i < NKNOWN; i++)
		if (!strcmp(known_icons[i].label, name)) {
			*d = known_icons[i];
			return installed(d->act, d->arg);
		}
	for (i = 0; i < napps; i++)
		if (!strcmp(apps[i].name, name)) {
			d->label = apps[i].name;
			d->icon = app_icon32(&apps[i]);
			d->icon16 = apps[i].icon16 ? apps[i].icon16 :
				apps[i].term ? ic_terminal16 : ic_app16;
			d->act = apps[i].term ? A_APP_TERM : A_APP;
			d->arg = apps[i].run;
			return 1;
		}
	return 0;
}

static int has_icon(const char *name)
{
	int i;

	for (i = 0; i < nicons; i++)
		if (!strcmp(icons[i].d.label, name))
			return 1;
	return 0;
}

/* add an icon at col, row; -1 for the first empty place */
static int add_icon(const char *name, int col, int row)
{
	struct dslot *ds;

	if (nicons >= MAXICONS || has_icon(name))
		return -1;
	if (col < 0 || row < 0 || col >= grid_cols() || row >= grid_rows() ||
	    icon_at(col, row) >= 0)
		if (!free_cell(&col, &row))
			return -1;
	ds = &icons[nicons];
	if (!find_program(name, &ds->d))
		return -1;
	ds->col = col;
	ds->row = row;
	ds->sel = 0;
	return nicons++;
}

static void save_icons(void)
{
	char line[40];
	int fd, i, n;

	fd = open(ICONS_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return;
	for (i = 0; i < nicons; i++) {
		n = snprintf(line, sizeof(line), "%d %d %s\n",
			icons[i].col, icons[i].row, icons[i].d.label);
		write(fd, line, n);
	}
	close(fd);
}

/* ICONS_FILE, or the first NDEFAULT programs on a new desktop */
static void load_icons(void)
{
	static char text[MAXICONS * 28];
	char *p, *e;
	int fd, n, col, row;

	nicons = 0;
	desk_sel = -1;
	fd = open(ICONS_FILE, O_RDONLY);
	if (fd < 0) {
		for (n = 0; n < NDEFAULT; n++)
			add_icon(known_icons[n].label, -1, -1);
		return;
	}
	n = read(fd, text, sizeof(text) - 1);
	close(fd);
	text[n > 0 ? n : 0] = '\0';
	for (p = text; *p; p = e) {
		e = strchr(p, '\n');
		if (e)
			*e++ = '\0';
		else
			e = p + strlen(p);
		if (*p < '0' || *p > '9')
			continue;
		col = atoi(p);
		while (*p && *p != ' ')
			p++;
		while (*p == ' ')
			p++;
		row = atoi(p);
		while (*p && *p != ' ')
			p++;
		while (*p == ' ')
			p++;
		if (*p && p[strlen(p) - 1] == '\r')
			p[strlen(p) - 1] = '\0';
		/* a program that was removed has no icon now */
		add_icon(p, col, row);
	}
	sort_icons();
}

/* the Add Icon submenu: every program without a desktop icon */
static void build_add_menu(void)
{
	struct mitem *it = add_menu;
	struct dicon d;
	int i;

	for (i = 0; i < NKNOWN + napps; i++) {
		if (i >= NKNOWN) {	/* installed: no big icon needed yet */
			struct app *a = &apps[i - NKNOWN];

			if (has_icon(a->name))
				continue;
			d.label = a->name;
			d.icon16 = a->icon16 ? a->icon16 :
				a->term ? ic_terminal16 : ic_app16;
		} else if (has_icon(known_icons[i].label) ||
			   !installed(known_icons[i].act, known_icons[i].arg))
			continue;
		else
			d = known_icons[i];
		it->label = d.label;
		it->icon = d.icon16;
		it->act = A_ADD_ICON;
		it->sub = 0;
		it->arg = d.label;
		it++;
	}
	if (it == add_menu) {
		it->label = "(all are on the desktop)";
		it->icon = NULL;
		it->act = A_NONE;
		it->sub = 0;
		it->arg = NULL;
		it++;
	}
	submenus[2].n = it - add_menu;
}

/* repaint the place an icon was */
static void clear_cell(int col, int row)
{
	GrClearArea(desk, 4 + col * CELL_W, 4 + row * CELL_H, CELL_W, CELL_H,
		GR_TRUE);
}

static int menu_col, menu_row;		/* where the desktop was right-clicked */

/* take the selected icons off the desktop (the programs stay; Add Icon
 * brings an icon back) */
static void remove_selected(void)
{
	int i, k = 0;

	for (i = 0; i < nicons; i++) {
		if (icons[i].sel)
			clear_cell(icons[i].col, icons[i].row);
		else
			icons[k++] = icons[i];
	}
	if (k == nicons)
		return;
	nicons = k;
	desk_sel = -1;
	save_icons();
}

static void icon_command(char act, const char *arg)
{
	int i;

	switch (act) {
	case A_ADD_ICON:
		i = add_icon(arg, menu_col, menu_row);
		if (i < 0)
			return;
		sort_icons();
		save_icons();
		desk_select(-1);
		for (i = 0; i < nicons; i++)
			if (!strcmp(icons[i].d.label, arg))
				desk_select(i);
		break;
	case A_REMOVE_ICON:
		/* the icon right-clicked, and the others selected with it */
		if (menu_icon < 0 || menu_icon >= nicons)
			return;
		if (!icons[menu_icon].sel)
			desk_select(menu_icon);
		menu_icon = -1;
		remove_selected();
		break;
	case A_LINE_UP:		/* close the gaps, in keyboard order */
		sort_icons();
		for (i = 0; i < nicons; i++) {
			icons[i].col = i / grid_rows();
			icons[i].row = i % grid_rows();
		}
		save_icons();
		GrClearArea(desk, 0, 0, scr_w, scr_h - BAR_H, GR_TRUE);
		break;
	}
}

/*
 * Dragging icons: an outline (drawn with XOR, so drawing it again takes
 * it away) shows the place each selected icon will go; let go to put them
 * there. They keep their places relative to each other. An icon already
 * at one of those places moves to a place they left (one icon dragged
 * onto another swaps the two), or else to the first free place.
 *
 * A drag that starts beside the icons draws a box (XOR too): the icons it
 * touches are selected, as on Windows 95. Ctrl+click adds an icon to the
 * selection or takes it out.
 */
static int drag_icon = -1;		/* icon the left button went down on */
static int dragging;			/* moved far enough to be a drag */
static int drag_alone;			/* a click without a drag selects
					 * drag_icon alone */
static int drag_x0, drag_y0;
static int drag_dc, drag_dr, drag_shown;	/* where the outlines are */
static int band, band_shown;		/* the selection box */
static int band_x0, band_y0, band_x1, band_y1;
static GR_GC_ID gcx;

static void drag_outlines(void)
{
	int i, x, y;

	for (i = 0; i < nicons; i++) {
		if (!icons[i].sel)
			continue;
		x = 4 + (icons[i].col + drag_dc) * CELL_W;
		y = 4 + (icons[i].row + drag_dr) * CELL_H;
		GrRect(desk, gcx, x + (CELL_W - 36) / 2, y + ICON_TOP - 2, 36, 36);
		GrRect(desk, gcx, x + 1, y + ICON_TOP + 34, CELL_W - 2, 16);
	}
}

static void drag_events(int on)
{
	GrSelectEvents(desk, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
		GR_EVENT_MASK_CLOSE_REQ | (on ? GR_EVENT_MASK_MOUSE_MOTION : 0));
}

static void band_rect(void)
{
	int x0 = band_x0 < band_x1 ? band_x0 : band_x1;
	int y0 = band_y0 < band_y1 ? band_y0 : band_y1;
	int w = abs(band_x1 - band_x0) + 1, h = abs(band_y1 - band_y0) + 1;

	GrRect(desk, gcx, x0, y0, w, h);
}

/* the box went to px, py: select the icons it touches */
static void band_motion(int px, int py)
{
	int i, x, y, x0, y0, x1, y1, on;

	if (px < 0)
		px = 0;
	if (py < 0)
		py = 0;
	if (px >= scr_w)
		px = scr_w - 1;
	if (py >= scr_h - BAR_H)
		py = scr_h - BAR_H - 1;
	if (band_shown && px == band_x1 && py == band_y1)
		return;
	if (band_shown)
		band_rect();		/* take the old one away */
	band_x1 = px;
	band_y1 = py;
	x0 = band_x0 < px ? band_x0 : px;
	x1 = band_x0 < px ? px : band_x0;
	y0 = band_y0 < py ? band_y0 : py;
	y1 = band_y0 < py ? py : band_y0;
	for (i = 0; i < nicons; i++) {
		icon_cell(i, &x, &y);
		/* the picture or the name */
		on = (x0 < x + (CELL_W + 36) / 2 && x1 >= x + (CELL_W - 36) / 2 &&
		      y0 < y + ICON_TOP + 34 && y1 >= y + ICON_TOP - 2) ||
		     (x0 < x + CELL_W && x1 >= x &&
		      y0 < y + ICON_TOP + 50 && y1 >= y + ICON_TOP + 34);
		if (icons[i].sel != on) {
			icons[i].sel = on;
			draw_desk_icon(i);
			if (on)
				desk_sel = i;
		}
	}
	band_rect();
	band_shown = 1;
}

static void drag_motion(int px, int py)
{
	int i, col, row, x, y, dc, dr;

	if (band) {
		band_motion(px, py);
		return;
	}
	if (drag_icon < 0)
		return;
	if (!dragging) {
		if (abs(px - drag_x0) < 5 && abs(py - drag_y0) < 5)
			return;
		dragging = 1;
		drag_alone = 0;
		last_click_icon = -1;	/* not a double-click any more */
		drag_shown = 0;
	}
	icon_cell(drag_icon, &x, &y);
	x += px - drag_x0;
	y += py - drag_y0;
	col = x < 4 ? 0 : (x - 4 + CELL_W / 2) / CELL_W;
	row = y < 4 ? 0 : (y - 4 + CELL_H / 2) / CELL_H;
	dc = col - icons[drag_icon].col;
	dr = row - icons[drag_icon].row;
	/* every selected icon stays on the grid */
	for (i = 0; i < nicons; i++) {
		if (!icons[i].sel)
			continue;
		if (icons[i].col + dc < 0)
			dc = -icons[i].col;
		if (icons[i].col + dc >= grid_cols())
			dc = grid_cols() - 1 - icons[i].col;
		if (icons[i].row + dr < 0)
			dr = -icons[i].row;
		if (icons[i].row + dr >= grid_rows())
			dr = grid_rows() - 1 - icons[i].row;
	}
	if (drag_shown && dc == drag_dc && dr == drag_dr)
		return;
	if (drag_shown)
		drag_outlines();	/* take the old ones away */
	drag_dc = dc;
	drag_dr = dr;
	drag_outlines();
	drag_shown = 1;
}

static void drag_end(void)
{
	int i, k, n = 0;
	signed char oc[MAXICONS], orow[MAXICONS];
	char moved[MAXICONS];

	if (band) {
		band = 0;
		drag_events(0);
		if (band_shown)
			band_rect();
		band_shown = 0;
		return;
	}
	i = drag_icon;
	drag_icon = -1;
	drag_events(0);
	if (i < 0)
		return;
	if (!dragging) {
		/* a plain click on one of several selected icons */
		if (drag_alone)
			desk_select(i);
		return;
	}
	dragging = 0;
	if (!drag_shown)
		return;
	drag_outlines();
	if (!drag_dc && !drag_dr)
		return;
	for (k = 0; k < nicons; k++) {
		oc[k] = icons[k].col;
		orow[k] = icons[k].row;
		moved[k] = 0;
		if (icons[k].sel) {
			icons[k].col += drag_dc;
			icons[k].row += drag_dr;
			moved[k] = 1;
		}
	}
	/* icons that were where the selected ones went step aside */
	for (k = 0; k < nicons; k++) {
		if (icons[k].sel)
			continue;
		for (n = 0; n < nicons; n++)
			if (icons[n].sel && icons[n].col == oc[k] &&
			    icons[n].row == orow[k])
				break;
		if (n < nicons) {
			icons[k].col = icons[k].row = -1;
			moved[k] = 2;
		}
	}
	for (k = 0; k < nicons; k++) {
		int c, r;
		if (moved[k] != 2)
			continue;
		/* a place the selected icons left, else the first free one */
		for (n = 0; n < nicons; n++)
			if (icons[n].sel && icon_at(oc[n], orow[n]) < 0)
				break;
		if (n < nicons) {
			icons[k].col = oc[n];
			icons[k].row = orow[n];
		} else if (free_cell(&c, &r)) {
			icons[k].col = c;
			icons[k].row = r;
		} else {
			icons[k].col = oc[k];	/* can't happen: we left places */
			icons[k].row = orow[k];
		}
	}
	for (k = 0; k < nicons; k++)
		if (moved[k]) {
			clear_cell(oc[k], orow[k]);
			clear_cell(icons[k].col, icons[k].row);
		}
	desk_sel = i;
	sort_icons();
	save_icons();
}

/* ---------- actions ---------- */

/* start an installed program: run= names a program in /data/bin, or in a
 * user's own entry it is a command for the shell */
static void run_app(const char *cmd, int term)
{
	char line[APP_RUN + 16];
	int i;

	for (i = 0; i < napps; i++)
		if (apps[i].run == cmd && apps[i].user) {
			if (term)
				run("nxterm", cmd);
			else
				run_sh(cmd);
			return;
		}
	snprintf(line, sizeof(line), APPS_BIN "%s", cmd);
	if (term)
		run("nxterm", line);
	else if (strchr(line, ' '))
		run_sh(line);
	else
		run(line, NULL);
}

/* "key=" from the text of an .app file */
static void app_value(const char *text, const char *key, char *out, int max)
{
	int kl = strlen(key), n;
	const char *p = text, *e;

	out[0] = '\0';
	while (*p) {
		e = strchr(p, '\n');
		if (!e)
			e = p + strlen(p);
		if (!strncmp(p, key, kl) && p[kl] == '=') {
			p += kl + 1;
			n = e - p;
			if (n > 0 && p[n - 1] == '\r')
				n--;
			if (n >= max)
				n = max - 1;
			memcpy(out, p, n);
			out[n] = '\0';
			return;
		}
		p = *e ? e + 1 : e;
	}
}

/* the folder of the user's own entries */
static const char *apps_home(void)
{
	static char path[260];
	const char *h = getenv("HOME");

	if (!path[0])
		snprintf(path, sizeof(path), "%s/.apps", h && *h ? h : "/root");
	return path;
}

/*
 * A package's icon file: size x size art letters (anything else, such as
 * line ends, is skipped). NULL if it is missing, short or out of memory.
 */
static char *load_art(const struct app *a, int size)
{
	char path[300], buf[128];
	int fd, n, i, got = 0, need = size * size;
	char *art;

	if (!a->user)
		snprintf(path, sizeof(path), APPS_LIB "%s/%s%d.txt", a->id, a->art, size);
	else if (size == 32)
		snprintf(path, sizeof(path), "%s/%s.icon", apps_home(), a->id);
	else
		return NULL;
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return NULL;
	art = malloc(need);
	if (!art) {
		close(fd);
		return NULL;
	}
	while (got < need && (n = read(fd, buf, sizeof(buf))) > 0)
		for (i = 0; i < n && got < need; i++)
			if (buf[i] == '.' || lut[buf[i] & 0x7f] >= 0)
				art[got++] = buf[i];
	close(fd);
	if (got < need) {
		free(art);
		return NULL;
	}
	return art;
}

/* the big icon, read the first time it is wanted (most never are) */
static const char *app_icon32(struct app *a)
{
	if (!a->tried32) {
		a->tried32 = 1;
		a->icon32 = load_art(a, 32);
	}
	return a->icon32 ? a->icon32 : a->term ? ic_terminal32 : ic_app32;
}

/* the small icon: icon16.txt, or every other pixel of icon32.txt */
static void load_icon16(struct app *a)
{
	const char *big;
	int x, y, k;

	a->icon16 = load_art(a, 16);
	if (a->icon16)
		return;
	big = app_icon32(a);
	if (!a->icon32)
		return;
	a->icon16 = malloc(16 * 16);
	if (a->icon16) {
		/* each small pixel takes a solid one of its 2x2 block, if any */
		for (y = 0; y < 16; y++)
			for (x = 0; x < 16; x++) {
				const char *p = big + y * 64 + x * 2;
				char c = p[0];

				for (k = 1; c == '.' && k < 4; k++)
					c = p[(k >> 1) * 32 + (k & 1)];
				a->icon16[y * 16 + x] = c;
			}
	}
	/* the big one is read again if it goes on the desktop */
	free(a->icon32);
	a->icon32 = NULL;
	a->tried32 = 0;
}

/* a package's entry= lines; "all" is what they have in common. How many */
static int add_entries(const char *text, struct app all)
{
	const char *p, *e;
	int n = 0;

	for (p = text; p; p = strchr(p, '\n'), p = p ? p + 1 : p) {
		struct app *a = &apps[napps];
		char line[sizeof(a->name) + sizeof(a->run) + sizeof(a->art)];
		char *run, *art;

		if (strncmp(p, "entry=", 6) || napps == MAXAPPS)
			continue;
		p += 6;
		e = p + strcspn(p, "\r\n");
		if (e - p >= (int)sizeof(line))
			continue;
		memcpy(line, p, e - p);
		line[e - p] = '\0';
		run = strchr(line, '|');
		art = run ? strchr(run + 1, '|') : NULL;
		if (!art)
			continue;
		*run++ = '\0';
		*art++ = '\0';
		*a = all;
		snprintf(a->name, sizeof(a->name), "%s", line);
		snprintf(a->run, sizeof(a->run), "%s", run);
		if (!strchr(art, '/'))
			snprintf(a->art, sizeof(a->art), "%s", art);
		load_icon16(a);
		napps++;
		n++;
	}
	return n;
}

/* the entries in one folder */
static void read_apps(const char *dir, int user)
{
	static char text[1024];
	char path[300], val[80];
	DIR *d = opendir(dir);
	struct dirent *de;
	int n, fd, i;

	while (d && (de = readdir(d)) != NULL && napps < MAXAPPS) {
		struct app *a = &apps[napps];

		n = strlen(de->d_name);
		if (n < 5 || n > (user ? APP_ID : 8) + 4 ||
		    strcmp(de->d_name + n - 4, ".app"))
			continue;
		snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
		fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;
		n = read(fd, text, sizeof(text) - 1);
		close(fd);
		text[n > 0 ? n : 0] = '\0';
		app_value(text, "run", a->run, sizeof(a->run));
		if (!a->run[0])
			continue;
		app_value(text, "name", a->name, sizeof(a->name));
		if (!a->name[0])
			memcpy(a->name, a->run, sizeof(a->name) - 1);
		n = strlen(de->d_name) - 4;
		memcpy(a->id, de->d_name, n);
		a->id[n] = '\0';
		/* the user's own one instead of the Store's */
		for (i = 0; i < napps && strcmp(apps[i].id, a->id); i++)
			;
		if (i < napps)
			continue;
		app_value(text, "term", val, sizeof(val));
		a->term = val[0] == 'y';
		app_value(text, "category", val, sizeof(val));
		a->cat = cat_find(val);
		a->user = user;
		strcpy(a->art, "icon");
		if (!user && add_entries(text, *a))
			continue;
		load_icon16(a);
		napps++;
	}
	if (d)
		closedir(d);
}

/* when an entry was last added to a folder or taken away */
static time_t apps_seen[2];

static void apps_changed(time_t *t)
{
	struct stat st;

	t[0] = stat(APPS_DIR, &st) < 0 ? 0 : st.st_mtime;
	t[1] = stat(apps_home(), &st) < 0 ? 0 : st.st_mtime;
}

/*
 * The Start menu and its category submenus: the built-in programs, then
 * what is installed on /data and the user's own entries.
 */
static void load_apps(void)
{
	struct mitem *it;
	int i, k, c, first;

	for (i = 0; i < napps; i++) {	/* again after an install */
		for (k = 0; k < ntasks; k++)
			if (tasks[k].icon == apps[i].icon16)
				tasks[k].icon = ic_app16;
		free(apps[i].icon16);
		free(apps[i].icon32);
	}
	memset(apps, 0, sizeof(apps));
	napps = 0;
#ifdef SXLINUX
	apps_changed(apps_seen);
	read_apps(apps_home(), 1);
#endif
	read_apps(APPS_DIR, 0);
	/* sorted by name */
	for (i = 1; i < napps; i++)
		for (k = i; k > 0 && strcmp(apps[k - 1].name, apps[k].name) > 0; k--) {
			struct app t = apps[k - 1];

			apps[k - 1] = apps[k];
			apps[k] = t;
		}

	it = progs;
	nstart = 0;
	for (c = 0; c < NCAT; c++) {
		submenus[SUB_CAT + c].items = it;
		first = 1;
		for (i = 0; i < NBUILTIN; i++)
			if (builtin[i].cat == c &&
			    installed(builtin[i].it.act, builtin[i].it.arg))
				*it++ = builtin[i].it;
		for (i = 0; i < napps; i++) {
			if (apps[i].cat != c ||
			    it - submenus[SUB_CAT + c].items >= MAXINCAT)
				continue;
			if (first && it != submenus[SUB_CAT + c].items) {
				memset(it, 0, sizeof(*it));
				it->act = A_SEP;	/* then the installed ones */
				it++;
			}
			first = 0;
			it->label = apps[i].name;
			it->icon = apps[i].icon16 ? apps[i].icon16 :
				apps[i].term ? ic_terminal16 : ic_app16;
			it->act = apps[i].term ? A_APP_TERM : A_APP;
			it->sub = 0;
			it->arg = apps[i].run;
			it++;
		}
		submenus[SUB_CAT + c].n = it - submenus[SUB_CAT + c].items;
		if (!submenus[SUB_CAT + c].n)
			continue;
		start_menu[nstart].label = cat_label[c];
		start_menu[nstart].icon = ic_programs16;
		start_menu[nstart].act = A_SUB;
		start_menu[nstart].sub = SUB_CAT + c;
		start_menu[nstart].arg = NULL;
		nstart++;
	}
	memcpy(start_menu + nstart, start_tail, sizeof(start_tail));
	nstart += NITEMS(start_tail);
}

static void open_dialog(void);
static void open_runbox(void);
static void open_calendar(void);
static void task_action(char act);

static void do_action(char act, const char *arg)
{
	switch (act) {
	case A_RUN:
		run(arg, NULL);
		break;
	case A_TRASH:			/* Files, showing the Trash */
		run("sxfiles", "Trash");
		break;
	case A_EMPTY_TRASH:		/* Files asks, then empties it */
		run("sxfiles", "EmptyTrash");
		break;
	case A_USB:			/* Files mounts the stick and shows it */
		run("sxfiles", "/usb");
		break;
	case A_IMAGE:
		open_image_viewer();
		break;
	case A_HELP:
		message("Help", help_text);
		break;
	case A_SHUTDOWN:
		open_dialog();
		break;
	case A_RUNBOX:
		open_runbox();
		break;
	case A_SETTINGS:
		run("sxset", arg);
		break;
	case A_CALENDAR:
		open_calendar();
		break;
	case A_REFRESH:
		GrClearArea(desk, 0, 0, scr_w, scr_h - BAR_H, GR_TRUE);
		update_tasks(1);
		break;
	case A_OPEN_ICON:
		if (menu_icon >= 0 && menu_icon < nicons)
			do_action(icons[menu_icon].d.act, icons[menu_icon].d.arg);
		break;
	case A_ADD_ICON:
	case A_REMOVE_ICON:
	case A_LINE_UP:
		icon_command(act, arg);
		break;
	case A_TASK_RESTORE:
	case A_TASK_MIN:
	case A_TASK_CLOSE:
		task_action(act);
		break;
	case A_APP:
	case A_APP_TERM:
		run_app(arg, act == A_APP_TERM);
		break;
	}
}

/* SIGUSR1: the Settings program saved new settings */
static void sigusr1(int sig)
{
	signal(SIGUSR1, sigusr1);
	reload_wanted = 1;
}

static void close_menu(int level);

#ifdef SXLINUX
/* a program has put an icon in the tray, or taken one away */
static void update_trayicons(void)
{
	int n = place_icons(0, 0);

	if (n != ntrayicons) {
		ntrayicons = n;
		draw_tray();
	} else if (n) {
		place_icons(tray_x - icons_w + 6, 1);
	}
}
#endif

static void reload_settings(void)
{
	reload_wanted = 0;
	close_menu(0);
	load_settings();
	load_apps();			/* sxpkg installed or removed one */
	load_icons();
	open_wallpaper();
	GrClearArea(desk, 0, 0, scr_w, scr_h - BAR_H, GR_TRUE);
	draw_tray();			/* the time zone may have changed */
}

#ifdef SXLINUX
/* has an entry been added or taken away (every 3 s)? */
static void check_apps(void)
{
	time_t t[2], now = time(NULL);
	int i, changed = 0;

	apps_changed(t);
	for (i = 0; i < 2; i++) {
		/* in the last second: there may be more to come */
		if (t[i] >= now - 1 && t[i] <= now)
			return;
		changed |= t[i] != apps_seen[i];
	}
	if (!changed || menus[0].wid || dlg || rdlg)
		return;
	load_apps();
	load_icons();
	GrClearArea(desk, 0, 0, scr_w, scr_h - BAR_H, GR_TRUE);
}
#endif

/* ---------- menus ---------- */

static int item_height(const struct menu *m, int i)
{
	return m->items[i].act == A_SEP ? SEP_H : m->item_h;
}

static int item_top(const struct menu *m, int i)
{
	int y = 3, k;

	for (k = 0; k < i; k++)
		y += item_height(m, k);
	return y;
}

static int menu_hit(const struct menu *m, int px, int py)
{
	int i, y = 3;

	if (px < 3 || px >= m->w - 3)
		return -1;
	for (i = 0; i < m->n; i++) {
		int h = item_height(m, i);
		if (py >= y && py < y + h)
			return m->items[i].act == A_SEP ? -1 : i;
		y += h;
	}
	return -1;
}

static void draw_item(struct menu *m, int i)
{
	const struct mitem *it = &m->items[i];
	int left = 3 + (m->banner ? BANNER_W : 0);
	int y = item_top(m, i);
	int h = item_height(m, i);
	int w = m->w - 3 - left;
	int sel = (i == m->sel);
	GR_COLOR fg = sel ? hl_text : C_BLACK;

	if (it->act == A_SEP) {
		fill(m->wid, C_FACE, left, y, w, h);
		hline(m->wid, C_DKGRAY, left + 1, left + w - 2, y + 3);
		hline(m->wid, C_WHITE, left + 1, left + w - 2, y + 4);
		return;
	}
	fill(m->wid, sel ? hl_col : C_FACE, left, y, w, h);
	if (it->icon)
		draw_art(m->wid, left + 4, y + (h - 16) / 2, 16, it->icon);
	text(m->wid, fg, left + 26, y + (h - 13) / 2, it->label);
	if (it->act == A_SUB) {		/* little right-pointing triangle */
		int ax = left + w - 10, ay = y + h / 2, k;
		for (k = 0; k < 4; k++)
			vline(m->wid, fg, ax + k, ay - 3 + k, ay + 3 - k);
	}
}

/*
 * repaint the part of a menu in the exposed rectangle: a submenu closing
 * over the Start menu, for example, uncovers only a 3-pixel strip of it
 */
static void draw_menu_area(struct menu *m, int ex, int ey, int ew, int eh)
{
	int i;

	if (ex < 3 || ey < 3 || ex + ew > m->w - 3 || ey + eh > m->h - 3)
		window_edge(m->wid, 0, 0, m->w, m->h);	/* frame uncovered */
	if (m->banner && ex < 3 + BANNER_W) {
		fill(m->wid, C_DKGRAY, 3, 3, BANNER_W, m->h - 6);
		GrSetGCForeground(gcb, C_WHITE);
		GrBitmap(m->wid, gcb, 3 + (BANNER_W - 16) / 2 + 1, m->h - 3 - BANNER_H - 4,
			16, BANNER_H, (GR_BITMAP *)banner_bits);
	}
	if (ex + ew <= 3 + (m->banner ? BANNER_W : 0) || ex >= m->w - 3)
		return;				/* items not uncovered */
	for (i = 0; i < m->n; i++) {
		int y = item_top(m, i);
		if (y < ey + eh && y + item_height(m, i) > ey)
			draw_item(m, i);
	}
}

#ifdef SXLINUX
/*
 * A menu or the calendar is about to close: the keyboard goes back to the
 * window that had it, unless another one has taken it already. It has to
 * go before the menu does: when the window with the keyboard closes, the
 * display server gives it to the window in front, but it may have been
 * the desktop that had it.
 */
static void give_back_focus(GR_WINDOW_ID from, GR_WINDOW_ID to)
{
	GR_WINDOW_INFO wi;

	if (!to || GrGetFocus() != from)
		return;
	GrGetWindowInfo(to, &wi);
	if (wi.wid == to && wi.mapped)
		GrSetFocus(to);
}
#endif

static void close_menu(int level)
{
	struct menu *m = &menus[level];

	if (level < 2)
		close_menu(level + 1);	/* the menus over this one first */
	if (level == 0)
		hover_pending = 0;
	if (!m->wid)
		return;
#ifdef SXLINUX
	if (level == 0) {
		give_back_focus(m->wid, menu_prev_focus);
		menu_prev_focus = 0;
	}
#endif
	GrDestroyWindow(m->wid);
	m->wid = 0;
	if (level == 2) {		/* back to the menu it came from */
		if (kbd_level == 2)
			kbd_level = pop_from;
	} else if (level == 1) {
		if (menus[0].wid)
			menus[0].open_sub = -1;
		if (kbd_level == 1)
			kbd_level = 0;
	} else {
		GR_WINDOW_INFO wi;

		kbd_level = 0;
		if (catcher) {
			GrDestroyWindow(catcher);
			catcher = 0;
		}
		draw_start_button();
		/* give the keyboard back to the window that had it */
		if (menu_prev_focus) {
			GrGetWindowInfo(menu_prev_focus, &wi);
			if (wi.wid == menu_prev_focus && wi.mapped)
				GrSetFocus(menu_prev_focus);
			menu_prev_focus = 0;
		}
	}
}

/*
 * The items of a menu that can be used on this card: those whose program
 * is missing are left out, and so are separators that would then be
 * first, last or doubled.
 */
static int usable_items(const struct mitem *items, int n, struct mitem *out)
{
	int i, k = 0;

	for (i = 0; i < n; i++) {
		if (items[i].act == A_SEP) {
			if (k && out[k - 1].act != A_SEP)
				out[k++] = items[i];
		} else if (items[i].act == A_SUB ? submenus[(int)items[i].sub].n > 0 &&
			   (items[i].sub != 1 || prog_there("sxset")) :
			   installed(items[i].act, items[i].arg))
			out[k++] = items[i];
	}
	while (k && out[k - 1].act == A_SEP)
		k--;
	return k;
}

static void open_menu(int level, const struct mitem *items, int n, int x, int y_anchor)
{
	static struct mitem shown[3][NCAT + NBUILTIN + MAXAPPS + 8];
	struct menu *m = &menus[level];
	int i, tw = 0, start = (items == start_menu);

	close_menu(level);
	if (n > NITEMS(shown[0]))
		n = NITEMS(shown[0]);
	n = usable_items(items, n, shown[level]);
	items = shown[level];
	m->items = items;
	m->n = n;
	m->banner = start;
	m->item_h = start ? TOP_ITEM_H : SUB_ITEM_H;
	m->sel = -1;
	m->open_sub = -1;
	for (i = 0; i < n; i++)
		if (items[i].label && text_width(items[i].label) > tw)
			tw = text_width(items[i].label);
	m->w = 6 + (m->banner ? BANNER_W : 0) + 26 + tw + 24;
	m->h = item_top(m, n) + 3;
	if (start) {			/* above the Start button */
		m->x = START_X;
		m->y = scr_h - BAR_H - m->h + 1;
	} else if (level != 1) {	/* a pop-up menu at x, y_anchor */
		m->x = x;
		m->y = y_anchor;
		if (m->x + m->w > scr_w)
			m->x = scr_w - m->w;
		if (m->y + m->h > scr_h - BAR_H)	/* no room below: above */
			m->y = y_anchor - m->h;
		if (m->y < 0)
			m->y = 0;
	} else {			/* beside the item, kept on screen */
		m->x = x;
		m->y = y_anchor;
		if (m->x + m->w > scr_w)
			m->x = scr_w - m->w;
		if (m->y + m->h > scr_h - BAR_H)
			m->y = scr_h - BAR_H - m->h;
	}
	if (level == 0) {
		GR_WM_PROPERTIES p;

		menu_prev_focus = GrGetFocus();
		if (menu_prev_focus == GR_ROOT_WINDOW_ID)
			menu_prev_focus = 0;
		catcher = GrNewInputWindow(GR_ROOT_WINDOW_ID, 0, 0, scr_w, scr_h);
		p.flags = GR_WM_FLAGS_PROPS;	/* no frame from the WM */
		p.props = GR_WM_PROPS_NODECORATE;
		GrSetWMProperties(catcher, &p);
		GrSelectEvents(catcher, GR_EVENT_MASK_BUTTON_DOWN);
		GrMapWindow(catcher);
		GrRaiseWindow(catcher);
	}
	m->wid = GrNewWindowEx(GR_WM_PROPS_NODECORATE, "menu", GR_ROOT_WINDOW_ID,
		m->x, m->y, m->w, m->h, C_FACE);
	GrSelectEvents(m->wid, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		GR_EVENT_MASK_MOUSE_MOTION | GR_EVENT_MASK_KEY_DOWN |
		GR_EVENT_MASK_FOCUS_OUT);
	GrMapWindow(m->wid);
	GrRaiseWindow(m->wid);
	if (level == 0) {
		GrSetFocus(m->wid);
		draw_start_button();
	}
	/* the Start menu keeps the keyboard; the arrows move in this one */
	if (level == 2)
		kbd_level = 2;
}

static void open_submenu(int i)
{
	struct menu *m = &menus[0];
	int s = m->items[i].sub;

	hover_pending = 0;
	if (m->open_sub == i && menus[1].wid)
		return;
	open_menu(1, submenus[s].items, submenus[s].n,
		m->x + m->w - 3, m->y + item_top(m, i) - 3);
	m->open_sub = i;
}

static void menu_select(int level, int i)
{
	struct menu *m = &menus[level];
	int old = m->sel;

	if (old == i)
		return;
	m->sel = i;
	if (old >= 0)
		draw_item(m, old);
	if (i >= 0)
		draw_item(m, i);
}

static void menu_activate(int level, int i)
{
	const struct mitem *it = &menus[level].items[i];

	if (it->act == A_SUB) {
		open_submenu(i);
		return;
	}
	close_menu(0);
	do_action(it->act, it->arg);
}

/*
 * Right-click on a program in the Start menu: a small menu to open it or
 * give it a desktop icon (in the first free place). It opens over the
 * Start menu, which stays as it is until a choice is made, as on
 * Windows 95. A click elsewhere in the Start menu or Esc closes just it.
 */
static struct mitem prog_menu[2];

static int is_program(const struct mitem *it)
{
	return it->act == A_RUN || it->act == A_IMAGE || it->act == A_APP ||
	       it->act == A_APP_TERM;
}

static void prog_popup(int level, const struct mitem *it, int x, int y)
{
	int have = has_icon(it->label);

	prog_menu[0] = *it;
	prog_menu[0].label = "Open";
	prog_menu[1].label = have ? "On the Desktop already" : "Add to Desktop";
	prog_menu[1].icon = ic_desktop16;
	prog_menu[1].act = have ? A_NONE : A_ADD_ICON;
	prog_menu[1].sub = 0;
	prog_menu[1].arg = it->label;	/* builtin[] or apps[]: stays put */
	menu_col = menu_row = -1;	/* the first free place */
	hover_pending = 0;		/* no submenu opens or closes under it */
	pop_from = level;
	open_menu(2, prog_menu, NITEMS(prog_menu), x, y);
}

static int menu_level(GR_WINDOW_ID wid)
{
	if (menus[0].wid && wid == menus[0].wid)
		return 0;
	if (menus[1].wid && wid == menus[1].wid)
		return 1;
	if (menus[2].wid && wid == menus[2].wid)
		return 2;
	return -1;
}

/*
 * Submenus open and close after the pointer rests on an item for a moment,
 * as on Windows 95. Opening them at once made every pass of the pointer over
 * Programs/Settings/Help pop a submenu up and down, and each close had the
 * windows under it repaint.
 */

static unsigned long now_ms(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return tv.tv_sec * 1000UL + tv.tv_usec / 1000;
}

static void hover_run(void)
{
	if (!hover_pending || (long)(now_ms() - hover_due) < 0)
		return;
	hover_pending = 0;
	if (!menus[0].wid || menus[2].wid)
		return;
	if (hover_item >= 0)
		open_submenu(hover_item);
	else
		close_menu(1);
}

static void menu_motion(int level, int x, int y)
{
	int i = menu_hit(&menus[level], x, y);

	if (i < 0)
		return;
	if (level == 2) {		/* the right-click menu */
		menu_select(2, i);
		return;
	}
	if (menus[2].wid)		/* the menus under it stay as they are */
		return;
	kbd_level = level;
	if (level == 1) {
		hover_pending = 0;	/* reached the submenu: keep it */
		menu_select(1, i);
		return;
	}
	if (i == menus[0].sel)		/* same item: nothing changes */
		return;
	menu_select(0, i);
	if (menus[0].items[i].act == A_SUB) {
		if (menus[0].open_sub == i && menus[1].wid) {
			hover_pending = 0;
			return;
		}
		hover_item = i;
	} else {
		if (!menus[1].wid) {
			hover_pending = 0;
			return;
		}
		hover_item = -1;
	}
	hover_pending = 1;
	hover_due = now_ms() + HOVER_MS;
}

static void menu_step(struct menu *m, int dir)
{
	int i = m->sel, k;

	for (k = 0; k < m->n; k++) {
		i = (i < 0 && dir < 0) ? m->n - 1 : (i + dir + m->n) % m->n;
		if (m->items[i].act != A_SEP)
			break;
	}
	menu_select(m - menus, i);
}

static void menu_key(GR_KEY key)
{
	struct menu *m = &menus[kbd_level];

	switch (key) {
	case MWKEY_UP:
		menu_step(m, -1);
		break;
	case MWKEY_DOWN:
		menu_step(m, 1);
		break;
	case MWKEY_RIGHT:
		if (kbd_level == 0 && m->sel >= 0 && m->items[m->sel].act == A_SUB) {
			open_submenu(m->sel);
			kbd_level = 1;
			menu_step(&menus[1], 1);
		}
		break;
	case MWKEY_LEFT:
		if (kbd_level == 1 || kbd_level == 2)
			close_menu(kbd_level);
		break;
	case MWKEY_ENTER:
	case '\n':
		if (m->sel >= 0) {
			if (kbd_level == 0 && m->items[m->sel].act == A_SUB) {
				open_submenu(m->sel);
				kbd_level = 1;
				menu_step(&menus[1], 1);
			} else
				menu_activate(kbd_level, m->sel);
		}
		break;
	case MWKEY_ESCAPE:
		close_menu(kbd_level);
		break;
	}
}

/* ---------- Shut Down dialog ---------- */

#define DLG_W		330
#define DLG_H		150
#define BTN_W		75
#define BTN_H		23
#define BTN_Y		(DLG_H - BTN_H - 12)
#define BTN1_X		(DLG_W / 2 - BTN_W - 4)
#define BTN2_X		(DLG_W / 2 + 4)
#define OPT_X		60
#define OPT_Y		38
#define OPT_H		20

static const char *dlg_opts[] = {
	"Shut down the computer?",
	"Restart the computer?",
	"Close the desktop and go to the # prompt?",
};

static void draw_dlg_button(int which)
{
	int x = which ? BTN2_X : BTN1_X;
	const char *s = which ? "No" : "Yes";
	int d = (dlg_pressed == which);

	fill(dlg, C_FACE, x, BTN_Y, BTN_W, BTN_H);
	if (which == 0) {		/* default button: extra black frame */
		GrSetGCForeground(gc, C_BLACK);
		GrRect(dlg, gc, x, BTN_Y, BTN_W, BTN_H);
		if (d)
			box3d(dlg, x + 1, BTN_Y + 1, BTN_W - 2, BTN_H - 2, C_DKGRAY, C_DKGRAY);
		else
			raised(dlg, x + 1, BTN_Y + 1, BTN_W - 2, BTN_H - 2);
	} else if (d)
		pressed(dlg, x, BTN_Y, BTN_W, BTN_H);
	else
		raised(dlg, x, BTN_Y, BTN_W, BTN_H);
	text(dlg, C_BLACK, x + (BTN_W - text_width(s)) / 2 + d, BTN_Y + 5 + d, s);
}

static void draw_dlg_option(int i)
{
	draw_art(dlg, OPT_X, OPT_Y + i * OPT_H + 1, 12,
		i == dlg_choice ? ic_radio_on12 : ic_radio_off12);
	text(dlg, C_BLACK, OPT_X + 18, OPT_Y + i * OPT_H, dlg_opts[i]);
}

static void draw_dlg(void)
{
	int i;

	draw_art(dlg, 14, 14, 32, ic_computer32);
	text(dlg, C_BLACK, OPT_X, 14, "Are you sure you want to:");
	for (i = 0; i < 3; i++)
		draw_dlg_option(i);
	draw_dlg_button(0);
	draw_dlg_button(1);
}

static void open_dialog(void)
{
	GR_WM_PROPERTIES props;

	if (dlg) {
		GrRaiseWindow(dlg);
		GrSetFocus(dlg);
		return;
	}
	snd_play("question");
	dlg_choice = 0;
	dlg_pressed = -1;
	dlg = GrNewWindowEx(GR_WM_PROPS_APPFRAME | GR_WM_PROPS_CAPTION |
		GR_WM_PROPS_CLOSEBOX | GR_WM_PROPS_NORESIZE, "Shut Down " SYSNAME,
		GR_ROOT_WINDOW_ID, (scr_w - DLG_W) / 2, (scr_h - BAR_H - DLG_H) / 2 - 10,
		DLG_W, DLG_H, C_FACE);
	GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
		GR_EVENT_MASK_CLOSE_REQ);
	GrMapWindow(dlg);
	GrSetFocus(dlg);
	(void)props;
}

static void close_dialog(void)
{
	if (dlg)
		GrDestroyWindow(dlg);
	dlg = 0;
}

static void dlg_choose(int i)
{
	int old = dlg_choice;

	dlg_choice = i;
	draw_dlg_option(old);
	draw_dlg_option(i);
}

static void dlg_yes(void)
{
	int choice = dlg_choice;

	close_dialog();
	if (choice < 2)
		snd_play("stop");
	switch (choice) {
#ifdef SXLINUX
	case 0:		/* init stops every program (sxwin too), then halts */
	case 1:
		/* sxlogin does it; and never the PC of a preview */
		if (getuid() != 0 || getenv("SXWIN_HEADLESS")) {
			exit_code = choice ? SXDESK_REBOOT : SXDESK_POWEROFF;
			sigterm(SIGTERM);
			break;
		}
		run_sh(choice ? "reboot" : "poweroff");
		break;
#else
	case 0:		/* the scripts close Nano-X, remove its socket, halt/reboot */
		run_script("/bin/shutdown");
		break;
	case 1:
		run_script("/bin/reboot");
		break;
#endif
	case 2:
		sigterm(SIGTERM);
		break;
	}
}

static void dlg_button_down(int x, int y)
{
	int i;

	for (i = 0; i < 3; i++)
		if (in_rect(x, y, OPT_X - 2, OPT_Y + i * OPT_H - 2, DLG_W - OPT_X - 10, OPT_H))
			dlg_choose(i);
	if (in_rect(x, y, BTN1_X, BTN_Y, BTN_W, BTN_H))
		dlg_pressed = 0;
	else if (in_rect(x, y, BTN2_X, BTN_Y, BTN_W, BTN_H))
		dlg_pressed = 1;
	else
		return;
	draw_dlg_button(dlg_pressed);
}

static void dlg_button_up(int x, int y)
{
	int p = dlg_pressed;

	if (p < 0)
		return;
	dlg_pressed = -1;
	draw_dlg_button(p);
	if (!in_rect(x, y, p ? BTN2_X : BTN1_X, BTN_Y, BTN_W, BTN_H))
		return;
	if (p == 0)
		dlg_yes();
	else
		close_dialog();
}

static void dlg_key(GR_KEY key)
{
	switch (key) {
	case MWKEY_UP:
		dlg_choose((dlg_choice + 2) % 3);
		break;
	case MWKEY_DOWN:
		dlg_choose((dlg_choice + 1) % 3);
		break;
	case MWKEY_ENTER:
	case '\n':
		dlg_yes();
		break;
	case MWKEY_ESCAPE:
		close_dialog();
		break;
	}
}

/* ---------- Run box ---------- */

#define RUN_W		340
#define RUN_H		124
#define RUN_FX		58		/* edit field */
#define RUN_FY		52
#define RUN_FW		(RUN_W - RUN_FX - 14)
#define RUN_FH		21
#define RUN_BY		(RUN_H - 34)	/* buttons */
#define RUN_B1X		(RUN_W - 2 * BTN_W - 20)
#define RUN_B2X		(RUN_W - BTN_W - 14)
#define RUN_MAX		64

static char run_line[RUN_MAX + 1];
static struct field run_f;		/* the text box editing run_line */
static int run_pressed = -1;		/* 0 OK, 1 Cancel */

static void draw_run_button(int which)
{
	int x = which ? RUN_B2X : RUN_B1X;
	const char *s = which ? "Cancel" : "OK";
	int d = (run_pressed == which);

	fill(rdlg, C_FACE, x, RUN_BY, BTN_W, BTN_H);
	if (which == 0) {
		GrSetGCForeground(gc, C_BLACK);
		GrRect(rdlg, gc, x, RUN_BY, BTN_W, BTN_H);
		if (d)
			box3d(rdlg, x + 1, RUN_BY + 1, BTN_W - 2, BTN_H - 2, C_DKGRAY, C_DKGRAY);
		else
			raised(rdlg, x + 1, RUN_BY + 1, BTN_W - 2, BTN_H - 2);
	} else if (d)
		pressed(rdlg, x, RUN_BY, BTN_W, BTN_H);
	else
		raised(rdlg, x, RUN_BY, BTN_W, BTN_H);
	text(rdlg, C_BLACK, x + (BTN_W - text_width(s)) / 2 + d, RUN_BY + 5 + d, s);
}

static void draw_run_field(void)
{
	/* sunken white field, Win95 style: 2 pixel bevel */
	box3d(rdlg, RUN_FX, RUN_FY, RUN_FW, RUN_FH, C_DKGRAY, C_WHITE);
	box3d(rdlg, RUN_FX + 1, RUN_FY + 1, RUN_FW - 2, RUN_FH - 2, C_BLACK, C_FACE);
	field_draw(&run_f, rdlg, RUN_FX + 2, RUN_FY + 2, RUN_FW - 4, RUN_FH - 4, 1);
}

static void draw_run(void)
{
	draw_art(rdlg, 14, 12, 16, ic_run16);
	text(rdlg, C_BLACK, 42, 8, "Type the name of a program, and");
	text(rdlg, C_BLACK, 42, 24, SYSNAME " will open it for you.");
	text(rdlg, C_BLACK, 14, RUN_FY + 4, "Open:");
	draw_run_field();
	draw_run_button(0);
	draw_run_button(1);
}

static void open_runbox(void)
{
	if (rdlg) {
		GrRaiseWindow(rdlg);
		GrSetFocus(rdlg);
		return;
	}
	run_pressed = -1;
	field_init(&run_f, run_line, RUN_MAX, 1);	/* last command, selected */
	rdlg = GrNewWindowEx(GR_WM_PROPS_APPFRAME | GR_WM_PROPS_CAPTION |
		GR_WM_PROPS_CLOSEBOX | GR_WM_PROPS_NORESIZE, "Run",
		GR_ROOT_WINDOW_ID, 8, scr_h - BAR_H - RUN_H - 40,
		RUN_W, RUN_H, C_FACE);
	GrSelectEvents(rdlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
		GR_EVENT_MASK_CLOSE_REQ);
	GrMapWindow(rdlg);
	GrSetFocus(rdlg);
}

static void close_runbox(void)
{
	if (rdlg)
		GrDestroyWindow(rdlg);
	rdlg = 0;
#ifndef SXLINUX
	GrSetFocus(desk);
#endif
}

/*
 * Programs whose name starts with "nx" (or "sx" on SX-Linux) are
 * graphical: start them as they are. Anything else is a text command, so
 * open a Terminal and type it there, where its output can be seen; with
 * no Terminal on the card yet, it is started as it is too.
 */
static int graphical(const char *p)
{
	const char *base = strrchr(p, '/'), *sp = strchr(p, ' ');

	if (!base || (sp && base > sp))
		base = p;
	else
		base++;
#ifdef SXLINUX
	if (!strncmp(base, "sx", 2) || !prog_there("nxterm"))
		return 1;
#endif
	return !strncmp(base, "nx", 2);
}

static void run_ok(void)
{
	char cmd[RUN_MAX + 8];
	const char *p = run_line;

	while (*p == ' ')
		p++;
	if (!*p)
		return;
	if (graphical(p)) {
		snprintf(cmd, sizeof(cmd), "exec %s", p);
		run_sh(cmd);
	} else
		run("nxterm", p);
	close_runbox();			/* the text stays for next time */
}

static void run_button_down(int x, int y)
{
	if (in_rect(x, y, RUN_FX, RUN_FY, RUN_FW, RUN_FH)) {
		field_click(&run_f, x - RUN_FX - 2);
		draw_run_field();
		return;
	}
	if (in_rect(x, y, RUN_B1X, RUN_BY, BTN_W, BTN_H))
		run_pressed = 0;
	else if (in_rect(x, y, RUN_B2X, RUN_BY, BTN_W, BTN_H))
		run_pressed = 1;
	else
		return;
	draw_run_button(run_pressed);
}

static void run_button_up(int x, int y)
{
	int p = run_pressed;

	if (p < 0)
		return;
	run_pressed = -1;
	draw_run_button(p);
	if (!in_rect(x, y, p ? RUN_B2X : RUN_B1X, RUN_BY, BTN_W, BTN_H))
		return;
	if (p == 0)
		run_ok();
	else
		close_runbox();
}

static void run_key(GR_KEY key)
{
	switch (key) {
	case MWKEY_ENTER:
	case '\n':
		run_ok();
		return;
	case MWKEY_ESCAPE:
		close_runbox();
		return;
	default:
		if (field_key(&run_f, key, NULL))
			draw_run_field();
		break;
	}
}

/* ---------- events ---------- */

/* ---------- calendar (click on the clock) ---------- */

#define CAL_W		200
#define CAL_H		216
#define CAL_COLW	26
#define CAL_ROWH	18
#define CAL_X0		9
#define CAL_GRID_Y	52
#define CAL_BTN_X	36
#define CAL_BTN_Y	188
#define CAL_BTN_W	128
#define CAL_BTN_H	22

static int cal_year, cal_mon;		/* month shown, cal_mon 0-11 */
static GR_WINDOW_ID cal_prev_focus;

static const char *const mon_names[12] = {
	"January", "February", "March", "April", "May", "June", "July",
	"August", "September", "October", "November", "December" };
static const char *const day_names[7] = {
	"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",
	"Saturday" };

static int days_in(int y, int m)
{
	static const char d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

	if (m == 1 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
		return 29;
	return d[m];
}

/* 0 = Sunday; m is 0-11 */
static int weekday(int y, int m, int d)
{
	static const char t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };

	if (m < 2)
		y--;
	return (y + y / 4 - y / 100 + y / 400 + t[m] + d) % 7;
}

static void cal_arrow(int x, int left)
{
	int k, cx = x + 8, cy = 15;

	raised(cal, x, 6, 20, 18);
	for (k = 0; k < 4; k++) {
		if (left)
			vline(cal, C_BLACK, cx + k, cy - k, cy + k);
		else
			vline(cal, C_BLACK, cx + 3 - k, cy - k, cy + k);
	}
}

#ifdef SXLINUX
static void draw_sys(int all);
static void draw_net(int all);
#endif

static void draw_cal(void)
{
	char buf[40];
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	int first, n, d, x, y, i;

#ifdef SXLINUX
	if (cal_sys == POP_SYS) {
		draw_sys(1);
		return;
	}
	if (cal_sys == POP_NET) {
		draw_net(1);
		return;
	}
#endif
	fill(cal, C_FACE, 0, 0, CAL_W, CAL_H);
	window_edge(cal, 0, 0, CAL_W, CAL_H);
	cal_arrow(8, 1);
	cal_arrow(CAL_W - 28, 0);
	snprintf(buf, sizeof(buf), "%s %d", mon_names[cal_mon], cal_year);
	bold(cal, C_BLACK, (CAL_W - text_width(buf)) / 2, 8, buf);

	for (i = 0; i < 7; i++) {
		buf[0] = day_names[i][0];
		buf[1] = '\0';
		text(cal, hl_face, CAL_X0 + i * CAL_COLW + (CAL_COLW - text_width(buf)) / 2,
			32, buf);
	}
	hline(cal, C_DKGRAY, 6, CAL_W - 7, 48);
	hline(cal, C_WHITE, 6, CAL_W - 7, 49);

	first = weekday(cal_year, cal_mon, 1);
	n = days_in(cal_year, cal_mon);
	for (d = 1; d <= n; d++) {
		int today = (d == tm->tm_mday && cal_mon == tm->tm_mon &&
			cal_year == tm->tm_year + 1900);
		i = first + d - 1;
		x = CAL_X0 + (i % 7) * CAL_COLW;
		y = CAL_GRID_Y + (i / 7) * CAL_ROWH;
		snprintf(buf, sizeof(buf), "%d", d);
		if (today)
			fill(cal, hl_col, x + 2, y, CAL_COLW - 3, CAL_ROWH - 1);
		text(cal, today ? hl_text : C_BLACK,
			x + CAL_COLW - 6 - text_width(buf), y + 2, buf);
	}

	y = CAL_GRID_Y + 6 * CAL_ROWH + 2;
	hline(cal, C_DKGRAY, 6, CAL_W - 7, y);
	hline(cal, C_WHITE, 6, CAL_W - 7, y + 1);
	snprintf(buf, sizeof(buf), "%s, %s %d", day_names[tm->tm_wday],
		mon_names[tm->tm_mon], tm->tm_mday);
	text(cal, C_BLACK, (CAL_W - text_width(buf)) / 2, y + 6, buf);

	if (!installed(A_SETTINGS, "datetime"))
		return;
	raised(cal, CAL_BTN_X, CAL_BTN_Y, CAL_BTN_W, CAL_BTN_H);
	text(cal, C_BLACK, CAL_BTN_X + (CAL_BTN_W - text_width("Date & Time...")) / 2,
		CAL_BTN_Y + 5, "Date & Time...");
}

static void cal_today(void)
{
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);

	cal_year = tm->tm_year + 1900;
	cal_mon = tm->tm_mon;
}

#ifdef SXLINUX
/*
 * The System panel, opened by a click on the tray's meters: CPU use
 * over the last few minutes, the load, the number of processes and the
 * time since start-up; then memory, split into programs, disk cache
 * (which Linux gives back when a program needs it) and free; and a
 * button for System Monitor (sxmon), which has the rest. It uses the
 * calendar's pop-up window (cal, with cal_sys set) and is redrawn with
 * each CPU sample while open.
 */
#define SYS_W		(2 * CPU_HIST + 22)
#define SYS_H		236
#define SYS_GX		11
#define SYS_GY		29
#define SYS_GH		48
#define SYS_BAR_Y	150
#define SYS_BTN_Y	(SYS_H - 32)
#define SYS_BTN_W	140
#define SYS_BTN_X	((SYS_W - SYS_BTN_W) / 2)

/* kB as "11.4M" or "640K" */
static void fmt_kb(char *buf, int size, unsigned long kb)
{
	if (kb >= 1024)
		snprintf(buf, size, "%lu.%luM", kb / 1024, (kb % 1024) * 10 / 1024);
	else
		snprintf(buf, size, "%luK", kb);
}

/* a line of text over a cleared strip, so a shorter one leaves nothing */
static void sys_line(int y, const char *left, const char *right, int isbold)
{
	fill(cal, C_FACE, 6, y - 1, SYS_W - 12, 16);
	if (isbold)
		bold(cal, C_BLACK, 10, y, left);
	else
		text(cal, C_BLACK, 10, y, left);
	if (right)
		text(cal, C_BLACK, SYS_W - 10 - text_width(right), y, right);
}

static void legend(int x, int y, GR_COLOR col, const char *s)
{
	fill(cal, C_BLACK, x, y + 3, 9, 9);
	fill(cal, col, x + 1, y + 4, 7, 7);
	text(cal, C_BLACK, x + 13, y, s);
}

static void draw_sys(int all)
{
	char buf[64], a[16], b[16], c[16];
	char la[3][8];
	unsigned long prog, up = 0;
	int i, k, hgt, x, fd, n, nproc = 0, w1, w2;

	if (all) {
		fill(cal, C_FACE, 0, 0, SYS_W, SYS_H);
		window_edge(cal, 0, 0, SYS_W, SYS_H);
		box3d(cal, SYS_GX - 1, SYS_GY - 1, 2 * CPU_HIST + 2, SYS_GH + 2,
			C_DKGRAY, C_WHITE);
		box3d(cal, SYS_GX - 1, SYS_BAR_Y - 1, 2 * CPU_HIST + 2, 16,
			C_DKGRAY, C_WHITE);
		hline(cal, C_DKGRAY, 6, SYS_W - 7, 122);
		hline(cal, C_WHITE, 6, SYS_W - 7, 123);
		if (prog_there("sxmon")) {
			raised(cal, SYS_BTN_X, SYS_BTN_Y, SYS_BTN_W, 22);
			text(cal, C_BLACK, SYS_BTN_X + (SYS_BTN_W -
				text_width("System Monitor...")) / 2,
				SYS_BTN_Y + 5, "System Monitor...");
		}
	}
	snprintf(buf, sizeof(buf), "%d%% in use", cpu_n ? cpu_hist[cpu_n - 1] : 0);
	sys_line(8, "CPU", buf, 1);
	/* the graph, newest on the right, one column per sample */
	for (i = 0; i < CPU_HIST; i++) {
		k = cpu_n - CPU_HIST + i;
		hgt = k >= 0 ? (cpu_hist[k] * SYS_GH + 50) / 100 : 0;
		if (k >= 0 && cpu_hist[k] && !hgt)
			hgt = 1;
		x = SYS_GX + 2 * i;
		fill(cal, C_BLACK, x, SYS_GY, 2, SYS_GH - hgt);
		if (hgt)
			fill(cal, C_GREEN, x, SYS_GY + SYS_GH - hgt, 2, hgt);
	}

	/* /proc/loadavg: "0.08 0.03 0.01 1/41 123", /proc/uptime: seconds */
	strcpy(la[0], "?");
	strcpy(la[1], "?");
	strcpy(la[2], "?");
	fd = open("/proc/loadavg", O_RDONLY);
	if (fd >= 0) {
		n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		buf[n > 0 ? n : 0] = '\0';
		if (sscanf(buf, "%7s %7s %7s %*d/%d", la[0], la[1], la[2],
			   &nproc) < 4)
			nproc = 0;
	}
	fd = open("/proc/uptime", O_RDONLY);
	if (fd >= 0) {
		n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		buf[n > 0 ? n : 0] = '\0';
		up = strtoul(buf, NULL, 10);
	}
	snprintf(buf, sizeof(buf), "Load %s  %s  %s", la[0], la[1], la[2]);
	snprintf(a, sizeof(a), "%d processes", nproc);
	sys_line(SYS_GY + SYS_GH + 6, buf, a, 0);
	if (up >= 86400)
		snprintf(buf, sizeof(buf), "Up %lu d %lu h %lu min", up / 86400,
			up / 3600 % 24, up / 60 % 60);
	else
		snprintf(buf, sizeof(buf), "Up %lu h %lu min", up / 3600,
			up / 60 % 60);
	sys_line(SYS_GY + SYS_GH + 22, buf, NULL, 0);

	/* memory: programs | disk cache | free */
	if (!mem_valid || !mem_total)
		return;
	prog = mem_total - mem_free;
	fmt_kb(a, sizeof(a), mem_free);
	snprintf(buf, sizeof(buf), "%s free", a);
	sys_line(130, "Memory", buf, 1);
	w1 = (int)(prog * (2 * CPU_HIST) / mem_total);
	w2 = (int)(mem_cache * (2 * CPU_HIST) / mem_total);
	if (w1 + w2 > 2 * CPU_HIST)
		w2 = 2 * CPU_HIST - w1;
	fill(cal, C_NAVY, SYS_GX, SYS_BAR_Y, w1, 14);
	fill(cal, C_TEAL, SYS_GX + w1, SYS_BAR_Y, w2, 14);
	fill(cal, C_WHITE, SYS_GX + w1 + w2, SYS_BAR_Y,
		2 * CPU_HIST - w1 - w2, 14);
	fmt_kb(a, sizeof(a), prog);
	fmt_kb(b, sizeof(b), mem_cache);
	fmt_kb(c, sizeof(c), mem_free - mem_cache);
	fill(cal, C_FACE, 6, 168, SYS_W - 12, 32);
	snprintf(buf, sizeof(buf), "Programs %s", a);
	legend(10, 168, C_NAVY, buf);
	snprintf(buf, sizeof(buf), "Disk cache %s", b);
	legend(SYS_W / 2 + 4, 168, C_TEAL, buf);
	snprintf(buf, sizeof(buf), "Unused %s", c);
	legend(10, 184, C_WHITE, buf);
	fmt_kb(a, sizeof(a), mem_total);
	snprintf(buf, sizeof(buf), "Total %s", a);
	text(cal, C_BLACK, SYS_W / 2 + 17, 184, buf);
}

/*
 * The Network panel, opened by a click on the tray's network icon: is it
 * connected, the addresses in use, and a button for Settings > Network.
 * Also in the calendar's window, as wide as the System panel.
 */
#define NETP_H		206
#define NETP_BTN_Y	(NETP_H - 32)
#define NETP_BTN_W	140
#define NETP_BTN_X	((SYS_W - NETP_BTN_W) / 2)

static void draw_net(int all)
{
	static const char *const label[NADDRS] = {
		"Address", "Mask", "Router", "DNS server", "Second DNS" };
	struct netconf c;
	char buf[64], a[16], b[16];
	int i, y = 52, st = net_state(&net);

	if (all) {
		fill(cal, C_FACE, 0, 0, SYS_W, NETP_H);
		window_edge(cal, 0, 0, SYS_W, NETP_H);
		hline(cal, C_DKGRAY, 6, SYS_W - 7, 46);
		hline(cal, C_WHITE, 6, SYS_W - 7, 47);
		if (installed(A_SETTINGS, "network")) {
			raised(cal, NETP_BTN_X, NETP_BTN_Y, NETP_BTN_W, 22);
			text(cal, C_BLACK, NETP_BTN_X + (NETP_BTN_W -
				text_width("Network Settings...")) / 2,
				NETP_BTN_Y + 5, "Network Settings...");
		}
	}
	netconf_load(&c);
	sys_line(8, "Network", net_words(st), 1);
	if (st == NET_OK)
		sys_line(27, c.manual ? "The address was set by hand." :
			 "The router gave the address (DHCP).", NULL, 0);
	else
		sys_line(27, net_why(st), NULL, 0);
	for (i = 0; i < NADDRS; i++)
		if (i < NA_DNS2 || net.a[i][0]) {
			sys_line(y, label[i], net.a[i][0] ? net.a[i] : "none", 0);
			y += 16;
		}
	sys_line(y, "Card (MAC)", net.mac[0] ? net.mac : "none", 0);
	fmt_kb(a, sizeof(a), net.rx / 1024);
	fmt_kb(b, sizeof(b), net.tx / 1024);
	snprintf(buf, sizeof(buf), "%s / %s", a, b);
	sys_line(y + 16, "Received / sent", buf, 0);
}
#endif

static void close_calendar(int give_back)
{
	GR_WINDOW_INFO wi;

	if (!cal)
		return;
#ifdef SXLINUX
	give_back_focus(cal, cal_prev_focus);
	cal_prev_focus = 0;
#endif
	GrDestroyWindow(cal);
	cal = 0;
	if (give_back && cal_prev_focus) {
		GrGetWindowInfo(cal_prev_focus, &wi);
		if (wi.wid == cal_prev_focus && wi.mapped)
			GrSetFocus(cal_prev_focus);
	}
	cal_prev_focus = 0;
}

/* the calendar, the System or the Network panel pops up above the clock */
static void open_popup(int sys)
{
	int w = CAL_W, h = CAL_H, x;

#ifdef SXLINUX
	if (sys != POP_CAL)
		w = SYS_W;
	if (sys == POP_SYS) {
		h = SYS_H;
		update_memory();
	} else if (sys == POP_NET)
		h = NETP_H;
#endif
	x = scr_w - w - 2;
	if (cal)
		return;
	close_menu(0);
	cal_sys = sys;
	cal_today();
	cal_prev_focus = GrGetFocus();
	if (cal_prev_focus == GR_ROOT_WINDOW_ID)
		cal_prev_focus = 0;
	cal = GrNewWindowEx(GR_WM_PROPS_NODECORATE, "calendar", GR_ROOT_WINDOW_ID,
		x, scr_h - BAR_H - h, w, h, C_FACE);
	GrSelectEvents(cal, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		GR_EVENT_MASK_KEY_DOWN | GR_EVENT_MASK_FOCUS_OUT);
#ifdef SXLINUX
	if (sys == POP_NET)
		update_net();		/* all of it, for the panel */
#endif
	GrMapWindow(cal);
	GrRaiseWindow(cal);
	GrSetFocus(cal);
}

static void open_calendar(void)
{
	open_popup(POP_CAL);
}

static void cal_step(int dir)
{
	cal_mon += dir;
	if (cal_mon < 0) {
		cal_mon = 11;
		cal_year--;
	} else if (cal_mon > 11) {
		cal_mon = 0;
		cal_year++;
	}
	draw_cal();
}

static void cal_button(int x, int y)
{
#ifdef SXLINUX
	if (cal_sys == POP_SYS) {
		if (in_rect(x, y, SYS_BTN_X, SYS_BTN_Y, SYS_BTN_W, 22) &&
		    prog_there("sxmon")) {
			pressed(cal, SYS_BTN_X, SYS_BTN_Y, SYS_BTN_W, 22);
			close_calendar(0);
			run("sxmon", NULL);
		}
		return;
	}
	if (cal_sys == POP_NET) {
		if (in_rect(x, y, NETP_BTN_X, NETP_BTN_Y, NETP_BTN_W, 22) &&
		    installed(A_SETTINGS, "network")) {
			pressed(cal, NETP_BTN_X, NETP_BTN_Y, NETP_BTN_W, 22);
			close_calendar(0);
			run("sxset", "network");
		}
		return;
	}
#endif
	if (in_rect(x, y, 8, 6, 20, 18))
		cal_step(-1);
	else if (in_rect(x, y, CAL_W - 28, 6, 20, 18))
		cal_step(1);
	else if (in_rect(x, y, 30, 4, CAL_W - 60, 20)) {
		cal_today();			/* the title: back to this month */
		draw_cal();
	} else if (in_rect(x, y, CAL_BTN_X, CAL_BTN_Y, CAL_BTN_W, CAL_BTN_H) &&
		   installed(A_SETTINGS, "datetime")) {
		pressed(cal, CAL_BTN_X, CAL_BTN_Y, CAL_BTN_W, CAL_BTN_H);
		close_calendar(0);
		run("sxset", "datetime");
	}
}

static void cal_key(GR_KEY key)
{
	if (cal_sys && key != MWKEY_ESCAPE && key != '\r' && key != '\n')
		return;
	switch (key) {
	case MWKEY_LEFT:
	case MWKEY_PAGEUP:
		cal_step(-1);
		break;
	case MWKEY_RIGHT:
	case MWKEY_PAGEDOWN:
		cal_step(1);
		break;
	case MWKEY_ESCAPE:
	case '\r':
	case '\n':
		close_calendar(1);
		break;
	}
}

static void desk_button(GR_EVENT_BUTTON *e)
{
	int i = desk_hit(e->x, e->y);
	int ctrl = (e->modifiers & MWKMOD_CTRL) != 0;

	close_menu(0);
	GrSetFocus(desk);
	if (ctrl && i >= 0 && (e->changebuttons & GR_BUTTON_L)) {
		/* Ctrl+click: in or out of the selection */
		icons[i].sel = !icons[i].sel;
		desk_sel = i;
		draw_desk_icon(i);
		last_click_icon = -1;
		return;
	}
	/* a click on one of several selected icons keeps them all (for a
	 * drag or the right-click menu) until the button comes up */
	drag_alone = i >= 0 && icons[i].sel && nselected() > 1;
	if (drag_alone)
		desk_sel = i;
	else if (!ctrl)
		desk_select(i);
	if (e->changebuttons & GR_BUTTON_R) {
		drag_alone = 0;
		/* a menu for the icon, or for the desktop */
		menu_icon = i;
		menu_col = (e->x - 4) / CELL_W;
		menu_row = (e->y - 4) / CELL_H;
		build_add_menu();
		if (i >= 0 && icons[i].d.act == A_TRASH)
			open_menu(0, trash_menu, NITEMS(trash_menu), e->x, e->y);
		else if (i >= 0)
			open_menu(0, icon_menu, NITEMS(icon_menu), e->x, e->y);
		else
			open_menu(0, desk_menu, NITEMS(desk_menu), e->x, e->y);
		return;
	}
	if (i >= 0 && i == last_click_icon &&
	    e->time - last_click_time < (GR_TIMEOUT)DCLICK_MS) {
		last_click_icon = -1;
		do_action(icons[i].d.act, icons[i].d.arg);
		return;
	}
	last_click_icon = i;
	last_click_time = e->time;
	if (i >= 0 && (e->changebuttons & GR_BUTTON_L)) {
		drag_icon = i;
		dragging = 0;
		drag_x0 = e->x;
		drag_y0 = e->y;
		drag_events(1);
	} else if (i < 0 && (e->changebuttons & GR_BUTTON_L)) {
		band = 1;
		band_shown = 0;
		band_x0 = band_x1 = e->x;
		band_y0 = band_y1 = e->y;
		drag_events(1);
	}
}

static void desk_key(GR_KEY key)
{
	switch (key) {
	case MWKEY_UP:
	case MWKEY_LEFT:
		if (nicons)
			desk_select(desk_sel <= 0 ? nicons - 1 : desk_sel - 1);
		break;
	case MWKEY_DOWN:
	case MWKEY_RIGHT:
		if (nicons)
			desk_select(desk_sel < 0 ? 0 : (desk_sel + 1) % nicons);
		break;
	case MWKEY_ENTER:
	case '\n':
		if (desk_sel >= 0)
			do_action(icons[desk_sel].d.act, icons[desk_sel].d.arg);
		break;
	case MWKEY_DELETE:
	case 127:
		remove_selected();
		break;
	case ' ':			/* Space opens the Start menu */
		open_menu(0, start_menu, nstart, 0, 0);
		break;
	}
}

/* the Windows key (or Ctrl+Esc) opens the Start menu, or closes it */
static void start_key(void)
{
	if (menus[0].wid) {
		close_menu(0);
		return;
	}
	if (dlg || rdlg)
		return;
	raise_bar();
	open_menu(0, start_menu, nstart, 0, 0);
	menu_step(&menus[0], 1);	/* highlight the first item */
}

static void bar_button(GR_EVENT_BUTTON *e)
{
	if (in_rect(e->x, e->y, tray_x, START_Y, tray_w, START_H)) {
		/* the clock: calendar, or a menu on a right-click */
		if (e->changebuttons & GR_BUTTON_R) {
			close_calendar(0);
			if (menus[0].wid)
				close_menu(0);
			else
				open_menu(0, clock_menu, NITEMS(clock_menu),
					tray_x, scr_h - BAR_H);
		} else {
			/* the meters open the System panel, the network
			 * icon its own, the clock the calendar; a click on
			 * what is open closes it */
			int sys = POP_CAL;
			int was = cal ? cal_sys : -1;

#ifdef SXLINUX
			if (e->x < tray_x + NET_X - 2)
				sys = POP_SYS;
			else if (e->x < tray_x + METERS_W)
				sys = POP_NET;
#endif
			close_calendar(cal != 0);
			if (was != sys)
				open_popup(sys);
		}
		return;
	}
	close_calendar(0);
	if ((e->changebuttons & GR_BUTTON_R) && task_at(e->x) >= 0) {
		menu_task = task_at(e->x);
		if (menus[0].wid)
			close_menu(0);
		open_menu(0, task_menu, NITEMS(task_menu), e->x, scr_h - BAR_H);
		return;
	}
	if (in_rect(e->x, e->y, START_X, START_Y, START_W, START_H)) {
		if (menus[0].wid)
			close_menu(0);
		else
			open_menu(0, start_menu, nstart, 0, 0);
	} else {
		close_menu(0);
		task_click(e->x);
	}
}

static int is_ours(GR_WINDOW_ID w)
{
	return w == desk || w == bar || w == menus[0].wid || w == menus[1].wid ||
		(menus[2].wid && w == menus[2].wid) ||
		(catcher && w == catcher) || (cal && w == cal);
}

static void handle(GR_EVENT *ev)
{
	int level;

	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (ev->exposure.wid == desk)
			draw_desk(ev->exposure.x, ev->exposure.y,
				ev->exposure.width, ev->exposure.height);
		else if (ev->exposure.wid == bar)
			draw_bar();
		else if (dlg && ev->exposure.wid == dlg)
			draw_dlg();
		else if (rdlg && ev->exposure.wid == rdlg)
			draw_run();
		else if (cal && ev->exposure.wid == cal)
			draw_cal();
		else if ((level = menu_level(ev->exposure.wid)) >= 0)
			draw_menu_area(&menus[level], ev->exposure.x, ev->exposure.y,
				ev->exposure.width, ev->exposure.height);
		break;

	case GR_EVENT_TYPE_BUTTON_DOWN:
		if (catcher && ev->button.wid == catcher) {
			/* a click outside the menus; on the Start button too */
			close_menu(0);
		} else if (ev->button.wid == desk)
			desk_button(&ev->button);
		else if (ev->button.wid == bar)
			bar_button(&ev->button);
		else if (dlg && ev->button.wid == dlg)
			dlg_button_down(ev->button.x, ev->button.y);
		else if (rdlg && ev->button.wid == rdlg)
			run_button_down(ev->button.x, ev->button.y);
		else if (cal && ev->button.wid == cal)
			cal_button(ev->button.x, ev->button.y);
		else if ((level = menu_level(ev->button.wid)) >= 0) {
			int i = menu_hit(&menus[level], ev->button.x, ev->button.y);

			if (level < 2 && menus[2].wid)
				close_menu(2);	/* a click beside the right-click menu */
			else if (i >= 0 && level < 2 &&
			    (ev->button.changebuttons & GR_BUTTON_R) &&
			    menus[0].banner &&
			    is_program(&menus[level].items[i]))
				prog_popup(level, &menus[level].items[i], ev->button.rootx,
					ev->button.rooty);
			else if (i >= 0)
				menu_activate(level, i);
		}
		break;

	case GR_EVENT_TYPE_BUTTON_UP:
		if (ev->button.wid == desk)
			drag_end();
		else if (dlg && ev->button.wid == dlg)
			dlg_button_up(ev->button.x, ev->button.y);
		else if (rdlg && ev->button.wid == rdlg)
			run_button_up(ev->button.x, ev->button.y);
		break;

	case GR_EVENT_TYPE_MOUSE_MOTION:
		if (ev->mouse.wid == desk)
			drag_motion(ev->mouse.x, ev->mouse.y);
		else if ((level = menu_level(ev->mouse.wid)) >= 0)
			menu_motion(level, ev->mouse.x, ev->mouse.y);
		break;

	case GR_EVENT_TYPE_KEY_DOWN:
		if (ev->keystroke.ch == MWKEY_LMETA) {
			/* Windows key or Ctrl+Esc, from any window */
			start_key();
		} else if (menus[0].wid)
			menu_key(ev->keystroke.ch);
		else if (dlg && ev->keystroke.wid == dlg)
			dlg_key(ev->keystroke.ch);
		else if (rdlg && ev->keystroke.wid == rdlg)
			run_key(ev->keystroke.ch);
		else if (cal && ev->keystroke.wid == cal)
			cal_key(ev->keystroke.ch);
		else if (ev->keystroke.wid == desk)
			desk_key(ev->keystroke.ch);
		break;

	case GR_EVENT_TYPE_FOCUS_OUT:
		/* another window was clicked: close the Start menu */
		if (menus[0].wid && ev->general.wid == menus[0].wid)
			close_menu(0);
		else if (cal && ev->general.wid == cal)
			close_calendar(0);
		break;

	case GR_EVENT_TYPE_CHLD_UPDATE:
#ifdef SXLINUX
		if (ev->update.wid == bar) {	/* a program's tray icon */
			update_trayicons();
			break;
		}
#endif
		/* a new window appeared: keep the taskbar (and menus) on top */
		if (ev->update.utype == GR_UPDATE_MAP && !is_ours(ev->update.subwid))
			raise_bar();
		/*
		 * A window being dragged sends a MOVE for every step, and
		 * scan_tasks asks the server about every window: answering
		 * that between steps made drags visibly slower. Moves and
		 * size changes don't change the taskbar.
		 */
		if (ev->update.utype != GR_UPDATE_MOVE &&
		    ev->update.utype != GR_UPDATE_SIZE)
			update_tasks(0);
		break;

	case GR_EVENT_TYPE_CLOSE_REQ:
		if (dlg && ev->general.wid == dlg)
			close_dialog();
		else if (rdlg && ev->general.wid == rdlg)
			close_runbox();
		break;
	}
}

int main(int argc, char **argv)
{
	GR_SCREEN_INFO si;
	GR_EVENT ev;
	time_t next_mem = 0, next_trash = 0;
#ifdef SXLINUX
	time_t next_cpu = 0, next_net = 0;
#endif

	signal(SIGCHLD, reaper);
	signal(SIGTERM, sigterm);
	signal(SIGUSR1, sigusr1);
	signal(SIGHUP, SIG_IGN);
	setsid();
#ifdef SXLINUX
	if (getuid() != 0)		/* sxlogin's sign-in window comes back */
		dlg_opts[2] = "Sign out, so someone else can sign in?";
#endif
	start_server();

	if (GrOpen() < 0) {
		fprintf(stderr, "sxdesk: cannot open Nano-X\n");
		return 1;
	}
	init_lut();
	GrGetScreenInfo(&si);
	scr_w = si.cols;
	scr_h = si.rows;
	{
		/* so the Settings program can tell us to read the files again */
		static char env[24];
		snprintf(env, sizeof(env), PID_ENV "=%d", (int)getpid());
		putenv(env);
	}
#ifdef SXLINUX
	empty_clipboard();
#endif
	load_settings();
	load_apps();
	load_icons();
#ifdef SXLINUX
	trash_adopt();
#endif
	trash_full = trash_has_items();
	open_wallpaper();

	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	gcb = GrNewGC();
	GrSetGCUseBackground(gcb, GR_FALSE);
	gcx = GrNewGC();
	GrSetGCForeground(gcx, GR_RGB(255, 255, 255));
	GrSetGCMode(gcx, GR_MODE_XOR);

	desk = GrNewWindowEx(GR_WM_PROPS_NODECORATE, "desktop", GR_ROOT_WINDOW_ID,
		0, 0, scr_w, scr_h - BAR_H, desk_col);
	drag_events(0);
	bar = GrNewWindowEx(GR_WM_PROPS_NODECORATE, "taskbar", GR_ROOT_WINDOW_ID,
		0, scr_h - BAR_H, scr_w, BAR_H, C_FACE);
#ifdef SXLINUX
	GrSelectEvents(bar, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		GR_EVENT_MASK_CHLD_UPDATE);
	SxSetTray(bar);
#else
	GrSelectEvents(bar, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN);
#endif
	GrSelectEvents(GR_ROOT_WINDOW_ID, GR_EVENT_MASK_CHLD_UPDATE);

	GrMapWindow(desk);
	GrLowerWindow(desk);
	GrMapWindow(bar);
	GrSetFocus(desk);
	GrFlush();
	snd_play("start");
	/* Windows key / Ctrl+Esc: the kernel sends ESC [ W, Nano-X makes it LMETA */
	GrGrabKey(bar, MWKEY_LMETA, GR_GRAB_HOTKEY_EXCLUSIVE);

	/* set the clock from the internet, if the network is up (Settings) */
#ifndef SXLINUX			/* SX-Linux has ntpd for that */
	{
		char word[8] = "on";
		load_word(NETTIME_FILE, word, sizeof(word));
		if (strcmp(word, "off"))
			run("nettime", "-q");
	}
#endif

	for (;;) {
		time_t now;

		GrGetNextEventTimeout(&ev, hover_pending ? 50L : 500L);
		if (reload_wanted)
			reload_settings();
		if (ev.type != GR_EVENT_TYPE_TIMEOUT && ev.type != GR_EVENT_TYPE_NONE)
			handle(&ev);
		else if (!hover_pending) {
			/* focus or minimize changed? */
#ifdef SXLINUX
			static long seen = -1;
			long n = SxWindowSerial();

			/*
			 * Asking about every window took 25 ms of the
			 * laptop's time twice a second, a hitch in
			 * whatever else was moving.
			 */
			if (n != seen)
				update_tasks(0);
			seen = n;
#else
			update_tasks(0);
#endif
		}
		hover_run();

		now = time(NULL);
		if (now >= next_trash) {
			check_trash();
#ifdef SXLINUX
			check_apps();
#endif
			next_trash = now + 3;
		}
#ifdef SXLINUX
		if (now >= next_cpu) {
			update_cpu();
			next_cpu = now + CPU_EVERY;
			if (cal && cal_sys == POP_SYS) {
				update_memory();
				draw_sys(0);
			}
			draw_meters(0);
		}
		if (now >= next_net) {
			if (update_net())
				draw_net_icon();
			next_net = now + NET_EVERY;
			if (cal && cal_sys == POP_NET)
				draw_net(0);
		}
#endif
		if (now >= next_mem) {
			update_memory();
			next_mem = now + 10;
			draw_tray();
		} else {
			struct tm *tm = localtime(&now);
			if (tm->tm_min != last_min)
				draw_tray();
		}
	}
	return 0;
}
