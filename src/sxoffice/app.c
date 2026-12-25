/*
 * app.c - what the windows of the Office programs have in common, see app.h.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "app.h"
#include "icons.h"

const struct app *app;
struct ui *win;
char file[1024];
int full;
int lie = -1;
static struct ui *place, *b_tools, *b_panel, *b_full;

#define NRECENT	4

/* ---------- what the window says ---------- */

static int saying;			/* a message is there, until the next key */

void tell(const char *s)
{
	if (!saying && strcmp(ui_text(place), s))
		ui_set_text(place, s);
}

void say(const char *s)
{
	ui_set_text(place, s);
	saying = 1;
}

void unsay(void)
{
	saying = 0;
	app->where();
}

int is_saying(void)
{
	return saying;
}

/* something that takes a while: say so before it begins */
void hold_on(const char *s)
{
	say(s);
	ui_draw_now();
}

void app_title(void)
{
	static char was[240];
	char t[240];
	const char *n = strrchr(file, '/');

	if (file[0])
		snprintf(t, sizeof(t), "%s - %.150s%s", app->name, n ? n + 1 : file,
			 *app->changed ? " (modified)" : "");
	else
		snprintf(t, sizeof(t), "%s - New %s%s", app->name, app->thing,
			 *app->changed ? " (modified)" : "");
	if (!strcmp(t, was))
		return;
	strcpy(was, t);
	ui_set_text(win, t);
}

/* ---------- files ---------- */

const char *ending(const char *path)
{
	const char *n = strrchr(path, '/'), *e = strrchr(n ? n : path, '.');

	return e ? e + 1 : "";
}

/* one of the endings that it saves */
static int known(const char *e)
{
	const char *k = app->kinds;
	size_t n = strlen(e);

	while (n && *k) {
		if (!strncasecmp(k, e, n) && (!k[n] || k[n] == ' '))
			return 1;
		k += strcspn(k, " ");
		k += *k == ' ';
	}
	return 0;
}

static void remember(const char *path)
{
	char key[20], *s[NRECENT + 1];
	int i, n = 0;

	s[n++] = strdup(path);
	for (i = 1; i <= NRECENT; i++) {
		const char *v;

		snprintf(key, sizeof(key), "recent%d", i);
		v = ui_setting(key, "");
		if (v[0] && strcmp(v, path) && n < NRECENT)
			s[n++] = strdup(v);
	}
	for (i = 1; i <= n; i++) {
		snprintf(key, sizeof(key), "recent%d", i);
		ui_set_setting(key, s[i - 1]);
		free(s[i - 1]);
	}
}

static void fresh(void)
{
	app->before();
	app->fresh();
	*app->changed = 0;
	file[0] = 0;
	saying = 0;
	app->after();
	app_title();
}

static void warn_lost(void)
{
	char t[1400];

	if (!lost.n)
		return;
	snprintf(t, sizeof(t), "This %s has something that this program can't keep: %s.\n\n"
		 "If you save it, that is gone. Save it under another name to keep the original.",
		 app->thing, lost.s);
	ui_message(win, "Open", t);
}

/* a template is the beginning of something new: Save must not write over it */
static int is_template(const char *path)
{
	static const char *const e[] = { "ott", "dotx", "ots", "xltx", "otp", "potx" };
	unsigned i;

	for (i = 0; i < sizeof(e) / sizeof(*e); i++)
		if (!strcasecmp(ending(path), e[i]))
			return 1;
	return 0;
}

void open_file(const char *path)
{
	const char *why = NULL, *n = strrchr(path, '/');
	struct stat st;
	char t[1400];

	if (stat(path, &st) < 0) {
		why = strerror(errno);
	} else if (S_ISDIR(st.st_mode)) {
		why = "It is a folder.";
	} else if (access(path, R_OK) < 0) {
		why = "You may not read it.";
	}
	if (!why) {
		hold_on("Opening...");
		app->before();
		buf_free(&lost);
		why = app->read(path);
	}
	if (why) {
		snprintf(t, sizeof(t), "%s can't be opened.\n%s", n ? n + 1 : path, why);
		if (!app->any())
			fresh();
		unsay();
		ui_message(win, "Open", t);
		return;
	}
	if (path != file)
		snprintf(file, sizeof(file), "%s", path);
	remember(path);
	if (is_template(path))
		file[0] = 0;
	app->saved();
	saying = 0;
	app->after();
	app_title();
	warn_lost();
}

#ifdef MONKEY
const char *tame(const char *path)
{
	static char t[300];

	snprintf(t, sizeof(t), "%s/monkey.%.8s", getenv("HOME"), ending(path));
	return t;
}
#endif

/* 1: it is saved */
static int save_to(const char *path)
{
	const char *e = ending(path), *q;
	int ok;
	char t[1400];

	q = strcasecmp(e, ending(file)) ? app->loses(e) : NULL;
	if (q && ui_ask(win, "Save", q, "Save|Cancel") != 1)
		return 0;
	hold_on("Saving...");
	errno = 0;
	ok = app->write(tame(path));
	unsay();
	if (!ok) {
		snprintf(t, sizeof(t), "It could not be saved: %s.\n%s", strerror(errno ? errno : EIO),
			 errno == ENOSPC ? "The card is full." : "Try another folder or name.");
		ui_sound("error");
		ui_message(win, "Save", t);
		return 0;
	}
	if (path != file)
		snprintf(file, sizeof(file), "%s", path);
	app->saved();
	app_title();
	remember(file);
	return 1;
}

static int save_as(void)
{
	char path[1024], usual[8];

	snprintf(usual, sizeof(usual), ".%.*s", (int)strcspn(app->kinds, " "), app->kinds);
	if (file[0])
		snprintf(path, sizeof(path), "%s", file);
	else
		snprintf(path, sizeof(path), "%c%s%s", app->thing[0] - 32, app->thing + 1, usual);
	if (!ui_save_file(win, path, sizeof(path) - 8, app->kinds))
		return 0;
	if (!known(ending(path))) {
		struct stat st;
		char t[80];

		strcat(path, usual);
		snprintf(t, sizeof(t), "There is a %s of that name. Replace it?", app->thing);
		if (!stat(path, &st) && ui_ask(win, "Save", t, "Replace|Cancel") != 1)
			return 0;
	}
	return save_to(path);
}

static int save(void)
{
	return !file[0] || !known(ending(file)) ? save_as() : save_to(file);
}

int may_go(void)
{
	int a;
	char t[80];

	if (!*app->changed)
		return 1;
	snprintf(t, sizeof(t), "The %s was changed. Save it?", app->thing);
	a = ui_ask(win, app->name, t, "Save|Don't Save|Cancel");
	return a == 1 ? save() : a == 2;
}

static int closing(struct ui *w)
{
	(void)w;
#ifdef MONKEY
	may_go();
	return 0;
#endif
	return may_go();
}

/* there is no memory left: what is written goes to a file of its own */
static void rescue(void)
{
	static int once;
	char path[1100];
	const char *home = getenv("HOME");

	if (once++ || !*app->changed)
		return;
	snprintf(path, sizeof(path), "%s/Rescued.%.*s", home ? home : "/var/tmp",
		 (int)strcspn(app->kinds, " "), app->kinds);
	fprintf(stderr, "%s: no memory left; %s %s\n", app->id, path,
		app->write(path) ? "has what was written" : "could not be written");
}

static int write_pdf(const char *path)
{
	int ok;

	hold_on("Making the PDF...");
	errno = 0;
	ok = app->write(tame(path));
	unsay();
	if (!ok) {
		char t[300];

		snprintf(t, sizeof(t), "The PDF could not be written: %s.",
			 strerror(errno ? errno : EIO));
		ui_message(win, "PDF", t);
	}
	return ok;
}

/* the file's name with another ending, for a PDF */
static void pdf_name(char *o, int size, const char *dir)
{
	const char *n = file[0] ? strrchr(file, '/') : NULL;
	char *e, own[30];

	snprintf(own, sizeof(own), "%c%s", app->thing[0] - 32, app->thing + 1);
	n = n ? n + 1 : file[0] ? file : own;
	if (dir)
		snprintf(o, size - 4, "%s/%.300s", dir, n);
	else
		snprintf(o, size - 4, "%.900s", file[0] ? file : n);
	e = strrchr(o, '.');
	if (e && !strchr(e, '/'))
		*e = 0;
	strcat(o, ".pdf");
}

/* ---------- the menus ---------- */

void c_new(struct ui *w)
{
	(void)w;
	if (may_go())
		fresh();
}

void c_open(struct ui *w)
{
	char path[1024];

	(void)w;
	if (!may_go())
		return;
	snprintf(path, sizeof(path), "%s", file);
	if (ui_open_file(win, path, sizeof(path), app->kinds))
		open_file(path);
}

void c_save(struct ui *w)
{
	(void)w;
	save();
}

void c_save_as(struct ui *w)
{
	(void)w;
	save_as();
}

void c_pdf(struct ui *w)
{
	char path[1024];

	(void)w;
	pdf_name(path, sizeof(path), NULL);
	if (!ui_save_file(win, path, sizeof(path) - 5, "pdf"))
		return;
	if (strcasecmp(ending(path), "pdf"))
		strcat(path, ".pdf");
	if (write_pdf(path))
		say("The PDF is saved");
}

/* s in quotes for the shell; the end of it, or NULL when there is no room */
static char *quoted(char *o, const char *end, const char *s)
{
	*o++ = '\'';
	for (; *s && o < end - 8; s++)
		if (*s == '\'')
			o += sprintf(o, "'\\''");
		else
			*o++ = *s;
	strcpy(o, "'");
	return *s ? NULL : o + 1;
}

/*
 * The Print window gets a PDF in a folder of its own, and the shell takes it
 * away afterwards: make() writes it. When the user picks the other layout
 * there, sxprint has this program lay the document out again (-cl, -cu),
 * from the file, or from a copy of what is only in the window yet. An older
 * sxprint doesn't know -r and ends with status 2.
 */
static void print(int (*make)(const char *path))
{
	char dir[60], path[400], copy[90], cmd[5000], *o, *end = cmd + sizeof(cmd) - 100;
	const char *from = file;

	snprintf(dir, sizeof(dir), "/var/tmp/print%d", (int)getpid());
	mkdir(dir, 0700);
	pdf_name(path, sizeof(path), dir);
	if (!make(path)) {
		rmdir(dir);
		return;
	}
	if (app->turns && (*app->changed || !file[0] || access(file, R_OK) < 0)) {
		snprintf(copy, sizeof(copy), "%s/copy.%.*s", dir,
			 (int)strcspn(app->kinds, " "), app->kinds);
		from = app->write(copy) ? copy : "";
	}
	o = cmd;
	if (app->turns && from[0]) {
		o += sprintf(o, "sxprint -r %s ", app->id);
		o = quoted(o, end, from);
		if (o) {
			*o++ = ' ';
			o = quoted(o, end, path);
		}
		if (o)
			o += sprintf(o, "; [ $? = 2 ] && ");
		else
			o = cmd;	/* names full of quotes: do without */
	}
	o += sprintf(o, "sxprint ");
	o = quoted(o, end + 90, path);
	if (o)
		sprintf(o, "; rm -r %s", dir);
	if (o)
		ui_start(cmd);
}

void c_print(struct ui *w)
{
	(void)w;
	print(write_pdf);
}

static void open_recent(int i)
{
	char key[20], path[1024];

	snprintf(key, sizeof(key), "recent%d", i);
	snprintf(path, sizeof(path), "%s", ui_setting(key, ""));
	if (path[0] && may_go())
		open_file(path);
}
DO(c_recent1, open_recent(1))
DO(c_recent2, open_recent(2))
DO(c_recent3, open_recent(3))
DO(c_recent4, open_recent(4))

void recent_items(struct ui_item *m)
{
	static const ui_fn fn[] = { c_recent1, c_recent2, c_recent3, c_recent4 };
	static char name[NRECENT][44];
	int i, n = 0;

	for (i = 0; i < NRECENT; i++) {
		char key[20];
		const char *v, *s;

		snprintf(key, sizeof(key), "recent%d", i + 1);
		v = ui_setting(key, "");
		if (!v[0])
			break;
		s = strrchr(v, '/');
		snprintf(name[i], sizeof(name[i]), "%s", s ? s + 1 : v);
		m[n++] = (struct ui_item){ name[i], 0, fn[i], 0, 0 };
	}
	if (i)
		m[n++] = (struct ui_item)UI_LINE;
	m[n++] = (struct ui_item){ "Exit", 0, ui_exit, 0, 0 };
	m[n] = (struct ui_item)UI_END;
}

void flag(struct ui_item *it, int on, int f)
{
	if (on)
		it->flags |= f;
	else
		it->flags &= ~f;
}

/* ---------- the buttons in the menu bar ---------- */

void show_buttons(void)
{
	ui_set_value(b_tools, app->tools(-1));
	ui_set_value(b_panel, app->panel(-1));
}

void press_tools(struct ui *w)
{
	(void)w;
	app->tools(!app->tools(-1));
	show_buttons();
	ui_set_setting_int("tools", app->tools(-1));
	app->focus();
}

void press_panel(struct ui *w)
{
	(void)w;
	app->panel(!app->panel(-1));
	show_buttons();
	ui_set_setting_int("panel", app->panel(-1));
	app->focus();
}

void press_full(struct ui *w)
{
	(void)w;
	full = !full;
	ui_set_value(b_full, full);
	ui_full(win, full);
	if (app->full)
		app->full();
	app->focus();
}

static struct ui *corner(const char *art, const char *tip, ui_fn fn)
{
	struct ui *w = ui_toggle(ui_corner(win), "", 0, fn);

	ui_set_art(w, art);
	ui_tip(w, tip);
	return w;
}

void app_buttons(int wide)
{
	static char tip[30];

	snprintf(tip, sizeof(tip), "Tool bar (%s)", app->tools_key ? app->tools_key : "F2");
	place = ui_label(ui_corner(win), "");
	ui_width(place, wide);
	b_tools = corner(art_tools, tip, press_tools);
	b_panel = corner(art_panel, "Side panel (F4)", press_panel);
	b_full = corner(art_full, "Full screen (F11)", press_full);
}

/* ---------- the start ---------- */

/*
 * Without a window: -c DOCUMENT NEW makes a file of another kind of it, -cl
 * and -cu with its pages sideways or upright, -p DOCUMENT opens the Print
 * window for it (Files does).
 */
int app_start(const struct app *a, int argc, char **argv, int *status)
{
	const char *why;
	int out = argc > 1 && argv[1][1] == 'c';

	app = a;
	if (argc < 2 || argv[1][0] != '-') {
		no_memory = rescue;
		ui_app(app->id, app->art);
		return 0;
	}
	*status = 1;
	if (argc != 3 + out || (!out && argv[1][1] != 'p')) {
		fprintf(stderr, "usage: %s [FILE]\n"
			"       %s -c FILE NEW\n"
			"       %s -p FILE\n"
			"-c makes a file of another kind: %s pdf\n"
			"  (-cl with its pages sideways, -cu upright)\n-p prints it\n",
			app->id, app->id, app->id, app->kinds);
		return 1;
	}
	if (out && argv[1][2])
		lie = argv[1][2] == 'l';
	why = access(argv[2], R_OK) < 0 ? strerror(errno) : app->read(argv[2]);
	if (why) {
		fprintf(stderr, "%s: %s\n", argv[2], why);
		return 1;
	}
	if (!out) {
		snprintf(file, sizeof(file), "%s", argv[2]);
		print(app->write);
	} else {
		errno = 0;
		if (!app->write(argv[3])) {
			fprintf(stderr, "%s: %s\n", argv[3], strerror(errno ? errno : EIO));
			return 1;
		}
	}
	*status = 0;
	return 1;
}

void app_window(int w, int h)
{
	win = ui_window(app->name);
	ui_size(win, w, h);
	ui_gaps(win, 0, 0);
	ui_on_close(win, closing);
}

static char first[1024];		/* the file it was started with */

/* once the window is there, so that it says "Opening..." */
static void open_first(struct ui *w)
{
	(void)w;
	open_file(first);
}

int app_run(int argc, char **argv)
{
	if (ui_setting_int("tools", 0))
		press_tools(NULL);
	if (ui_setting_int("panel", 0))
		press_panel(NULL);
	fresh();
	if (argc > 1) {
		if (argv[1][0] == '/' || !getcwd(first, sizeof(first) - 2)) {
			snprintf(first, sizeof(first), "%s", argv[1]);
		} else {
			size_t n = strlen(first);

			snprintf(first + n, sizeof(first) - n, "/%s", argv[1]);
		}
		if (access(first, F_OK) < 0 && errno == ENOENT) {
			snprintf(file, sizeof(file), "%s", first);	/* a new one */
			app_title();
		} else {
			ui_after(1, open_first, NULL);
		}
	}
	return ui_run();
}
