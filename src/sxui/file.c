/*
 * file.c - the dialogs for a file to open, a name to save under, a folder.
 *
 * They start in the folder of the path that they are given, or in the home
 * folder. Hidden files (.name) are not shown until Ctrl+H. The sizes and
 * dates come from the card one by one, so only those in sight are looked
 * up.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ui.h"
#include "../sxdesk/fileicons.h"

enum { OPEN, SAVE, FOLDER };

struct ent {
	char *name;
	char dir, known;		/* known: size and time are there */
	long long size;
	time_t time;
};

/* the open dialog; one at a time */
static struct {
	struct ui *d, *where, *list, *name;
	int what, hidden;
	const char *kinds;
	char dir[1024];
	struct ent *e;
	int n;
	char *out;
	int size;
} f;

/* ---- the folder ---- */

static int by_name(const void *a, const void *b)
{
	const struct ent *x = a, *y = b;

	if (x->dir != y->dir)
		return y->dir - x->dir;
	return strcasecmp(x->name, y->name);
}

/* is its ending one of "txt md"? */
static int of_kind(const char *name)
{
	const char *dot = strrchr(name, '.'), *k = f.kinds;
	int n;

	if (!k || !*k)
		return 1;
	if (!dot)
		return 0;
	for (; *k; k += n + strspn(k + n, " ")) {
		n = strcspn(k, " ");
		if ((int)strlen(dot + 1) == n && !strncasecmp(dot + 1, k, n))
			return 1;
		if (!n)
			break;
	}
	return 0;
}

static void path_of(const char *name, char *path, int size)
{
	snprintf(path, size, "%s%s%s", f.dir, f.dir[1] ? "/" : "", name);
}

static int is_folder(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void forget(void)
{
	while (f.n)
		free(f.e[--f.n].name);
	free(f.e);
	f.e = NULL;
}

static const char *cell(struct ui *l, int r, int c)
{
	static char s[32];
	struct ent *e = &f.e[r];
	struct stat st;
	char path[1400];

	(void)l;
	if (!c)
		return e->name;
	if (!e->known) {
		path_of(e->name, path, sizeof(path));
		if (stat(path, &st) == 0) {
			e->size = st.st_size;
			e->time = st.st_mtime;
		}
		e->known = 1;
	}
	if (c == 1) {
		if (e->dir)
			return "";
		if (e->size < 1024)
			snprintf(s, sizeof(s), "%d", (int)e->size);
		else if (e->size < 1024 * 1024 * 10)
			snprintf(s, sizeof(s), "%d KB", (int)((e->size + 1023) / 1024));
		else
			snprintf(s, sizeof(s), "%d MB", (int)(e->size >> 20));
		return s;
	}
	if (!e->time)
		return "";
	strftime(s, sizeof(s), "%Y-%m-%d %H:%M", localtime(&e->time));
	return s;
}

static const char *art(struct ui *l, int r)
{
	(void)l;
	return f.e[r].dir ? ic_folder16 : ic_doc16;
}

/* dir may be f.dir itself */
static void path_copy(const char *dir)
{
	if (dir != f.dir)
		snprintf(f.dir, sizeof(f.dir), "%s", dir);
}

/* Open: the name field has the name of the highlighted file, so that the
 * button opens what the list shows. Save As keeps the name that is there. */
static void take_name(void)
{
	int r = ui_value(f.list), file = r >= 0 && !f.e[r].dir;

	if (f.name && (file || f.what == OPEN))
		ui_set_text(f.name, file ? f.e[r].name : "");
}

/* show folder dir, with the row of the name sel selected; 0: it can't be read */
static int go(const char *dir, const char *sel)
{
	DIR *d = opendir(dir);
	struct dirent *de;
	char *real, path[1400];
	int cap = 0, i, row = -1;

	if (!d) {
		char s[1200];

		snprintf(s, sizeof(s), "Can't open the folder %s: %s.", dir,
			 strerror(errno));
		ui_message(f.d, "Open Folder", s);
		return 0;
	}
	forget();
	real = realpath(dir, NULL);
	path_copy(real ? real : dir);
	free(real);
	while ((de = readdir(d))) {
		struct ent e = { 0 };

		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") ||
		    (de->d_name[0] == '.' && !f.hidden))
			continue;
		if (de->d_type == DT_DIR) {
			e.dir = 1;
		} else if (de->d_type == DT_UNKNOWN || de->d_type == DT_LNK) {
			path_of(de->d_name, path, sizeof(path));
			e.dir = is_folder(path);
		}
		if (!e.dir && (f.what == FOLDER || !of_kind(de->d_name)))
			continue;
		if (f.n == cap) {
			cap = cap * 2 + 64;
			f.e = realloc(f.e, cap * sizeof(*f.e));
			if (!f.e)
				f.e = ui__alloc(cap * sizeof(*f.e));
		}
		e.name = ui__strdup(de->d_name);
		f.e[f.n++] = e;
	}
	closedir(d);
	if (f.n)
		qsort(f.e, f.n, sizeof(*f.e), by_name);
	for (i = 0; i < f.n && row < 0; i++)
		if (sel && !strcmp(f.e[i].name, sel))
			row = i;
	ui_set_value(f.list, -1);
	ui_rows(f.list, f.n, cell);
	ui_set_value(f.list, row >= 0 ? row : f.what == OPEN && f.n ? 0 : -1);
	ui_set_text(f.where, f.dir);
	if (f.what == OPEN)
		take_name();
	return 1;
}

static void up(struct ui *b)
{
	char dir[1024], *s;

	(void)b;
	snprintf(dir, sizeof(dir), "%s", f.dir);
	s = strrchr(dir, '/');
	if (!s || !dir[1])
		return;
	*s = 0;
	go(dir[0] ? dir : "/", s + 1);
}

static const char *home(void)
{
	const char *h = getenv("HOME");

	return h && *h ? h : "/";
}

static void go_home(struct ui *b)
{
	(void)b;
	go(home(), NULL);
}

static void go_usb(struct ui *b)
{
	(void)b;
	go("/usb", NULL);
}

static void new_folder(struct ui *b)
{
	char name[200] = "New Folder", path[1400], s[300];

	(void)b;
	if (!ui_prompt(f.d, "New Folder", "Name of the new folder:", name, sizeof(name)) ||
	    !name[0])
		return;
	path_of(name, path, sizeof(path));
	if (mkdir(path, 0755) < 0) {
		snprintf(s, sizeof(s), "Can't make the folder: %s.", strerror(errno));
		ui_message(f.d, "New Folder", s);
		return;
	}
	go(f.dir, name);
}

/* ---- choosing ---- */

static void selected(struct ui *l)
{
	(void)l;
	take_name();
}

/* OK, or Enter: what is in the name field, or the list's row */
static void ok(struct ui *b)
{
	const char *name = f.name ? ui_text(f.name) : "";
	char path[1400], s[1500];
	int r = ui_value(f.list);

	(void)b;
	if (f.what == FOLDER) {
		snprintf(f.out, f.size, "%s", f.dir);
		ui_done(f.d, 1);
		return;
	}
	while (*name == ' ')
		name++;
	if (!*name) {
		if (r >= 0 && f.e[r].dir) {
			path_of(f.e[r].name, path, sizeof(path));
			go(path, NULL);
			return;
		}
		if (r < 0 || f.what == SAVE)
			return;
		name = f.e[r].name;
	}
	if (name[0] == '/')
		snprintf(path, sizeof(path), "%s", name);
	else if (name[0] == '~' && (name[1] == '/' || !name[1]))
		snprintf(path, sizeof(path), "%s%s", home(), name + 1);
	else
		path_of(name, path, sizeof(path));
	if (is_folder(path)) {
		if (go(path, NULL) && f.what == SAVE)
			ui_set_text(f.name, "");
		return;
	}
	if (f.what == OPEN && access(path, F_OK) < 0) {
		snprintf(s, sizeof(s), "There is no file %s.", path);
		ui_message(f.d, "Open", s);
		return;
	}
	if (f.what == SAVE) {
		const char *slash = strrchr(path, '/');

		if (f.kinds && *f.kinds && !strchr(slash, '.')) {
			int n = strlen(path);

			snprintf(path + n, sizeof(path) - n, ".%.*s",
				 (int)strcspn(f.kinds, " "), f.kinds);
		}
		if (access(path, F_OK) == 0) {
			snprintf(s, sizeof(s), "%s is there already. Replace it?",
				 strrchr(path, '/') + 1);
			if (ui_ask(f.d, "Save As", s, "Replace|Cancel") != 1)
				return;
		}
	}
	if ((int)strlen(path) >= f.size) {
		ui_message(f.d, "File", "The name is too long.");
		return;
	}
	strcpy(f.out, path);
	ui_done(f.d, 1);
}

static void open_row(struct ui *l)
{
	int r = ui_value(l);
	char path[1400];

	if (r < 0)
		return;
	if (f.e[r].dir) {
		path_of(f.e[r].name, path, sizeof(path));
		go(path, NULL);
		return;
	}
	selected(l);
	ok(l);
}

static int key(struct ui *w, int k, int keys)
{
	(void)keys;
	if (k == UI_KEY_BACKSPACE && w == f.list) {
		up(NULL);
		return 1;
	}
	if (k == 'h' && keys == UI_CTRL) {
		int r = ui_value(f.list);
		char *sel = r >= 0 ? ui__strdup(f.e[r].name) : NULL;

		f.hidden = !f.hidden;
		go(f.dir, sel);
		free(sel);
		return 1;
	}
	return 0;
}

static void cancel(struct ui *b)
{
	ui_done(b, 0);
}

static int run(struct ui *win, int what, char *path, int size, const char *kinds)
{
	static const char *const title[] = { "Open", "Save As", "Choose a Folder" };
	static const char *const go_on[] = { "Open", "Save", "OK" };
	struct ui *row, *b;
	char dir[1024], *s;
	const char *sel = NULL;
	int done;
	struct stat a, z;

	memset(&f, 0, sizeof(f));
	f.what = what;
	f.kinds = kinds;
	f.out = path;
	f.size = size;
	f.d = ui_dialog(win, title[what]);
	row = ui_row(f.d);
	f.where = ui_field(row, "", 0, NULL);
	ui_readonly(f.where, 1);
	b = ui_button(row, "Up", up);
	ui_set_art(b, ic_upfolder16);
	b = ui_button(row, "Home", go_home);
	ui_set_art(b, ic_home16);
	/* a stick only when one is mounted there */
	if (stat("/usb", &a) == 0 && stat("/", &z) == 0 && a.st_dev != z.st_dev)
		ui_button(row, "USB", go_usb);
	f.list = ui_list(f.d, "Name:200|Size:60>|Changed:110", 12, selected);
	ui_width(f.list, 420);
	ui_on_open(f.list, open_row);
	ui_row_art(f.list, art);
	ui_on_key(f.list, key);
	if (what != FOLDER) {
		row = ui_row(f.d);
		ui_label(row, "File name:");
		f.name = ui_field(row, "", 0, NULL);
	}
	row = ui_row(f.d);
	if (what != OPEN)
		ui_button(row, "New Folder...", new_folder);
	ui_space(row);
	ui_default(ui_button(row, go_on[what], ok));
	ui_button(row, "Cancel", cancel);

	/* where to start: the path's folder, with its name selected */
	snprintf(dir, sizeof(dir), "%s", path);
	if (!dir[0] || !is_folder(dir)) {
		s = strrchr(dir, '/');
		sel = s ? s + 1 : dir;
		if (what == SAVE)
			ui_set_text(f.name, sel);
		if (s) {
			memmove(s + 1, s, strlen(s) + 1);	/* "/a" is in "/" */
			sel = s + 2;
			s[1] = 0;
		}
		if (!s || !is_folder(dir))
			snprintf(dir, sizeof(dir), "%s", home());
	}
	s = ui__strdup(sel ? sel : "");
	if (!go(dir, s))
		go("/", NULL);
	free(s);
	ui_focus(what == SAVE ? f.name : f.list);
	done = ui_answer(f.d) == 1;
	ui_close(f.d);
	forget();
	return done;
}

int ui_open_file(struct ui *win, char *path, int size, const char *kinds)
{
	return run(win, OPEN, path, size, kinds);
}

int ui_save_file(struct ui *win, char *path, int size, const char *kinds)
{
	return run(win, SAVE, path, size, kinds);
}

int ui_open_folder(struct ui *win, char *path, int size)
{
	return run(win, FOLDER, path, size, NULL);
}
