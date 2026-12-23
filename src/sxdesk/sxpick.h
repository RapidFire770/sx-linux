/*
 * sxpick.h - the Open list: the files of a folder that the program can
 * open, and the folders, in the program's own window. The Image Viewer and
 * the PDF Reader share it.
 *
 * The program has sxbar.h, draw_toolbar() and msg[] (what the tool bar
 * says), and gives these:
 *
 *   pick_wanted(name)     is it a kind of file the program opens?
 *   pick_open(file)       open this one
 *   draw_all()            draw the window without the list again
 *   path[]                the file that is open now, or empty
 *
 * and before including this: PICK_HINT (for the tool bar) and PICK_NONE
 * (when a folder has nothing for it). PICK_ABOVE, if it is defined, is
 * room the program keeps for itself above the list, in pixels.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXPICK_H
#define SXPICK_H

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define ROW_H		16
#ifndef PICK_ABOVE
#define PICK_ABOVE	0
#endif
#define LIST_TOP	(TB_H + PICK_ABOVE + 22)

static int pick_wanted(const char *name);
static void pick_open(const char *file);

struct ent {
	char name[256];
	int dir;
};
static int listing;		/* the Open list is showing */
static char ldir[512];
static struct ent *ents;
static int nents, lsel, ltop;

static int ent_cmp(const void *a, const void *b)
{
	const struct ent *x = a, *y = b;

	if (x->dir != y->dir)
		return y->dir - x->dir;
	if (!strcmp(x->name, ".."))
		return -1;
	if (!strcmp(y->name, ".."))
		return 1;
	return strcasecmp(x->name, y->name);
}

static void read_dir(void)
{
	DIR *d = opendir(ldir);
	struct dirent *de;
	int cap = 0;

	free(ents);
	ents = NULL;
	nents = lsel = ltop = 0;
	if (!d)
		return;
	while ((de = readdir(d))) {
		char full[800];
		struct stat st;
		int dir;
		if (!strcmp(de->d_name, ".") || (!strcmp(de->d_name, "..") && !strcmp(ldir, "/")))
			continue;
		if (de->d_name[0] == '.' && strcmp(de->d_name, ".."))
			continue;
		snprintf(full, sizeof(full), "%s/%s", strcmp(ldir, "/") ? ldir : "", de->d_name);
		if (stat(full, &st) < 0)
			continue;
		dir = S_ISDIR(st.st_mode);
		if (!dir && !pick_wanted(de->d_name))
			continue;
		if (nents == cap) {
			struct ent *n = realloc(ents, sizeof(*ents) * (cap = cap ? cap * 2 : 64));
			if (!n)
				break;
			ents = n;
		}
		snprintf(ents[nents].name, sizeof(ents[nents].name), "%s", de->d_name);
		ents[nents].dir = dir;
		nents++;
	}
	closedir(d);
	qsort(ents, nents, sizeof(*ents), ent_cmp);
	/* start on the first file */
	while (lsel < nents - 1 && ents[lsel].dir)
		lsel++;
	if (lsel < nents && ents[lsel].dir)
		lsel = 0;
}

static int list_rows(void)
{
	int n = (win_h - LIST_TOP - 4) / ROW_H;

	return n < 1 ? 1 : n;
}

static void draw_list(void)
{
	int i, rows = list_rows();
	char buf[600];

	fill(C_FACE, 0, TB_H + PICK_ABOVE, win_w, win_h - TB_H - PICK_ABOVE);
	snprintf(buf, sizeof(buf), "Look in: %s", ldir);
	text(C_BLACK, 6, TB_H + PICK_ABOVE + 4, buf);
	fill(C_WHITE, 4, LIST_TOP, win_w - 8, win_h - LIST_TOP - 4);
	box3d(3, LIST_TOP - 1, win_w - 6, win_h - LIST_TOP - 2, C_DKGRAY, C_WHITE);
	if (!nents) {
		text(C_DKGRAY, 10, LIST_TOP + 4, PICK_NONE);
		return;
	}
	for (i = 0; i < rows && ltop + i < nents; i++) {
		const struct ent *e = &ents[ltop + i];
		int y = LIST_TOP + 2 + i * ROW_H, sel = ltop + i == lsel;
		if (sel)
			fill(C_SEL, 6, y, win_w - 12, ROW_H);
		if (!strcmp(e->name, ".."))
			snprintf(buf, sizeof(buf), "[Up one folder]");
		else
			snprintf(buf, sizeof(buf), e->dir ? "[%s]" : "%s", e->name);
		text(sel ? C_SELTEXT : C_BLACK, 10, y + (ROW_H - font_h) / 2, buf);
	}
}

static void list_show_sel(void)
{
	int rows = list_rows();

	if (lsel < 0)
		lsel = 0;
	if (lsel >= nents)
		lsel = nents - 1;
	if (lsel < 0)
		lsel = 0;
	if (lsel < ltop)
		ltop = lsel;
	if (lsel >= ltop + rows)
		ltop = lsel - rows + 1;
	if (ltop < 0)
		ltop = 0;
}

static void open_list(void)
{
	struct stat st;

	if (path[0]) {
		char *s;
		snprintf(ldir, sizeof(ldir), "%s", path);
		s = strrchr(ldir, '/');
		if (s && s != ldir)
			*s = 0;
		else if (s || !getcwd(ldir, sizeof(ldir)))
			strcpy(ldir, "/");
	} else if (!ldir[0]) {
		static char hs[200], hh[200];
		const char *start[] = { "/data/scans", "/data", hs, hh };
		const char *h = getenv("HOME");	/* whoever signed in */
		unsigned i;
		struct stat root;
		if (!h || h[0] != '/')
			h = "/root";
		snprintf(hs, sizeof(hs), "%s/scans", h);
		snprintf(hh, sizeof(hh), "%s", h);
		stat("/", &root);
		snprintf(ldir, sizeof(ldir), "%s", h);
		for (i = 0; i < sizeof(start) / sizeof(start[0]); i++)
			if (stat(start[i], &st) == 0 && S_ISDIR(st.st_mode) &&
			    (strncmp(start[i], "/data", 5) || st.st_dev != root.st_dev)) {
				strcpy(ldir, start[i]);
				break;
			}
	}
	listing = 1;
	msg[0] = 0;
	snprintf(msg, sizeof(msg), PICK_HINT);
	read_dir();
	draw_toolbar();
	draw_list();
}

static void close_list(void)
{
	if (!listing)
		return;
	listing = 0;
	msg[0] = 0;
	draw_all();
}

/* Enter or a double-click on entry i */
static void list_open(int i)
{
	char full[800];
	const struct ent *e;

	if (i < 0 || i >= nents)
		return;
	e = &ents[i];
	if (!strcmp(e->name, "..")) {
		char *s = strrchr(ldir, '/'), from[256];
		snprintf(from, sizeof(from), "%s", s ? s + 1 : "");
		if (s && s != ldir)
			*s = 0;
		else
			strcpy(ldir, "/");
		read_dir();
		/* on the folder we came out of */
		for (i = 0; i < nents; i++)
			if (ents[i].dir && !strcmp(ents[i].name, from))
				lsel = i;
		list_show_sel();
		draw_list();
		return;
	} else {
		snprintf(full, sizeof(full), "%s/%s", strcmp(ldir, "/") ? ldir : "", e->name);
		if (!e->dir) {
			pick_open(full);
			return;
		}
		snprintf(ldir, sizeof(ldir), "%s", full);
	}
	read_dir();
	draw_list();
}

static void list_key(GR_KEY k)
{
	int rows = list_rows();

	switch (k) {
	case MWKEY_UP:		lsel--; break;
	case MWKEY_DOWN:	lsel++; break;
	case MWKEY_PAGEUP:	lsel -= rows; break;
	case MWKEY_PAGEDOWN:	lsel += rows; break;
	case MWKEY_HOME:	lsel = 0; break;
	case MWKEY_END:		lsel = nents - 1; break;
	case MWKEY_ENTER:
	case '\n':
		list_open(lsel);
		return;
	case '\b':
		if (nents && !strcmp(ents[0].name, ".."))
			list_open(0);
		return;
	case MWKEY_ESCAPE:
		if (path[0])
			close_list();
		return;
	default:
		return;
	}
	list_show_sel();
	draw_list();
}

static void list_wheel(int up)
{
	ltop += up ? -3 : 3;
	if (ltop > nents - list_rows())
		ltop = nents - list_rows();
	if (ltop < 0)
		ltop = 0;
	draw_list();
}

/* a press at window row y; 1: it was a double-click that opened something */
static int list_click(int y, int dbl)
{
	int r = (y - LIST_TOP - 2) / ROW_H;

	if (y < LIST_TOP || r >= list_rows() || ltop + r >= nents)
		return 0;
	lsel = ltop + r;
	draw_list();
	if (dbl)
		list_open(lsel);
	return dbl;
}

#endif
