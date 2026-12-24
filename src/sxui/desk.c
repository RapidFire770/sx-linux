/*
 * desk.c - what a program shares with the rest of the desktop: its
 * settings, its entry in the Start menu, sounds, other programs, the
 * clipboard.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "ui.h"

static const char *home(void)
{
	const char *h = getenv("HOME");

	return h && h[0] == '/' ? h : "/root";
}

/* ---- settings ---- */

struct setting {
	struct setting *next;
	char *key, *value;
};
static struct setting *settings;
static int loaded;

static void conf_path(char *path, int size, const char *end)
{
	snprintf(path, size, "%s/.%s.conf%s", home(),
		 ui__app_id ? ui__app_id : "sxui", end);
}

static void put(const char *key, const char *value)
{
	struct setting **p, *s;

	for (p = &settings; (s = *p); p = &s->next)
		if (!strcmp(s->key, key))
			break;
	if (!value) {
		if (s) {
			*p = s->next;
			free(s->key);
			free(s->value);
			free(s);
		}
		return;
	}
	value = ui__strdup(value);	/* it may be the old one */
	if (!s) {
		s = *p = ui__alloc(sizeof(*s));
		s->key = ui__strdup(key);
	}
	free(s->value);
	s->value = (char *)value;
}

static void load(void)
{
	char path[300], *line = NULL, *eq;
	size_t cap = 0;
	ssize_t n;
	FILE *f;

	if (loaded)
		return;
	loaded = 1;
	conf_path(path, sizeof(path), "");
	f = fopen(path, "r");
	if (!f)
		return;
	while ((n = getline(&line, &cap, f)) > 0) {
		if (line[n - 1] == '\n')
			line[n - 1] = 0;
		eq = strchr(line, '=');
		if (!eq || line[0] == '#')
			continue;
		*eq++ = 0;
		put(line, eq);
	}
	free(line);
	fclose(f);
}

const char *ui_setting(const char *key, const char *otherwise)
{
	struct setting *s;

	load();
	for (s = settings; s; s = s->next)
		if (!strcmp(s->key, key))
			return s->value;
	return otherwise;
}

int ui_setting_int(const char *key, int otherwise)
{
	const char *s = ui_setting(key, NULL);

	return s && *s ? atoi(s) : otherwise;
}

/* written beside the old file and then renamed: switching the laptop off
 * at the wrong moment leaves the old settings, not half of the new ones */
static int write_file(const char *path, const char *beside, const char *text, int n)
{
	int fd = open(beside, O_WRONLY | O_CREAT | O_TRUNC, 0644), k;

	if (fd < 0)
		return -1;
	while (n > 0) {
		k = write(fd, text, n);
		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			break;
		text += k;
		n -= k;
	}
	if (close(fd) < 0 || n > 0 || rename(beside, path) < 0) {
		unlink(beside);
		return -1;
	}
	return 0;
}

int ui_set_setting(const char *key, const char *value)
{
	const char *old = ui_setting(key, NULL);
	char path[300], beside[300], *text, *p;
	struct setting *s;
	int n = 1;

	if (strpbrk(key, "=\n") || (value && strchr(value, '\n')))
		return -1;
	if (old ? value && !strcmp(old, value) : !value)
		return 0;
	put(key, value);
	for (s = settings; s; s = s->next)
		n += strlen(s->key) + strlen(s->value) + 2;
	p = text = ui__alloc(n);
	for (s = settings; s; s = s->next)
		p += sprintf(p, "%s=%s\n", s->key, s->value);
	conf_path(path, sizeof(path), "");
	conf_path(beside, sizeof(beside), ".new");
	n = write_file(path, beside, text, p - text);
	free(text);
	return n;
}

int ui_set_setting_int(const char *key, int value)
{
	char s[16];

	snprintf(s, sizeof(s), "%d", value);
	return ui_set_setting(key, s);
}

/* ---- the Start menu ---- */

/*
 * ~/.apps/ID.app has the same lines as a Store program's entry
 * (/data/apps), and ID.icon the picture. The desktop looks at the folder
 * every few seconds.
 */
static int entry_path(char *path, int size, const char *id, const char *end)
{
	const char *p;

	for (p = id; *p; p++)
		if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
			    "0123456789-_", *p))
			break;
	if (*p || p == id || p - id > 30)
		return -1;
	snprintf(path, size, "%s/.apps/%s%s", home(), id, end);
	return 0;
}

int ui_start_menu(const struct ui_entry *e)
{
	char dir[260], path[320], beside[320], text[600];
	int n;

	if (!e->id || !e->name || !e->run || strpbrk(e->name, "\n") ||
	    strpbrk(e->run, "\n") || entry_path(path, sizeof(path), e->id, ".icon") < 0)
		return -1;
	snprintf(dir, sizeof(dir), "%s/.apps", home());
	mkdir(dir, 0755);
	entry_path(beside, sizeof(beside), e->id, ".new");
	if (!e->icon)
		unlink(path);
	else if (write_file(path, beside, e->icon, strlen(e->icon)) < 0)
		return -1;
	n = snprintf(text, sizeof(text), "id=%s\nname=%s\nrun=%s\ncategory=%s\nterm=%s\n",
		     e->id, e->name, e->run, e->category ? e->category : "other",
		     e->terminal ? "yes" : "no");
	if (n >= (int)sizeof(text))
		return -1;
	/* last, so the desktop finds the icon already there */
	entry_path(path, sizeof(path), e->id, ".app");
	return write_file(path, beside, text, n);
}

int ui_start_menu_remove(const char *id)
{
	char path[320];

	if (entry_path(path, sizeof(path), id, ".icon") < 0)
		return -1;
	unlink(path);
	entry_path(path, sizeof(path), id, ".app");
	return unlink(path);
}

/* ---- other programs ---- */

int ui_start(const char *command)
{
	pid_t pid = fork();

	if (pid < 0)
		return -1;
	if (!pid) {
		/* a grandchild: nobody has to wait for it, and it goes on when
		 * this program ends */
		if (fork())
			_exit(0);
		setsid();
		execl("/bin/sh", "sh", "-c", command, (char *)NULL);
		_exit(127);
	}
	waitpid(pid, NULL, 0);
	return 0;
}

/* ---- the clipboard ---- */

char *ui_clipboard(void)
{
	return SxClipText(1L << 20);
}

int ui_set_clipboard(const char *text)
{
	return SxClipPutText(text, strlen(text));
}
