/*
 * sxmon - System Monitor: what runs, and how busy the processor, the
 * memory and the disks are. A program that hangs can be ended here.
 *
 * Every EVERY ms it looks again (sample). That has to cost little on a
 * 386, or the monitor would mostly show itself:
 *   - each process's /proc/PID/stat stays open and is read again from its
 *     start, since looking up and opening the file is much of the cost;
 *     when a process has ended, the read fails;
 *   - /proc is listed only when something was started since the last look
 *     (the "processes" line in /proc/stat counts that) or has ended;
 *   - the kernel's own threads aren't read unless they are shown;
 *   - the windows, whose titles name the programs, are asked for only
 *     when the server says one changed (SxWindowSerial);
 *   - only cells whose value changed are drawn, the graphs too only
 *     where they changed, and nothing while the window is minimized.
 *
 * It runs as the user who starts it, with no rights of its own: what a
 * user may end is up to the kernel. "End" asks first, then sends SIGTERM;
 * a program still there GRACE seconds later can be stopped with SIGKILL.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <dirent.h>
#include <poll.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include "nano-X.h"

static GR_GC_ID gc;
#include "sxpaint.h"
#include "sxtheme.h"

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define C_GREEN		GR_RGB(0, 255, 0)
#define C_YELLOW	GR_RGB(255, 255, 0)
#define C_DKGREEN	GR_RGB(0, 128, 0)

#define EVERY		2000L		/* ms from one look to the next */
#define DISK_EVERY	5		/* the disks at every 5th look */
#define GRACE		3		/* seconds a program gets to end */

/* the window */
#define WIN_W		500
#define WIN_H		372
#define BTN_H		23
#define TOP_Y		8		/* the words over the graphs */
#define GR_Y		25		/* the graphs */
#define GR_W		148
#define GR_H		50
#define CPU_X		11
#define MEM_X		175
#define DISK_X		338
#define DISK_ROW	13
#define HEAD_Y		87		/* the list's headings */
#define HEAD_H		18
#define ROW_H		16
#define LIST_Y		(HEAD_Y + HEAD_H)
#define FOOT_H		36		/* the check box and the button */

static GR_WINDOW_ID win, dlg;
static int win_w = WIN_W, win_h = WIN_H;

/* ---------- drawing ---------- */

static void fill(GR_WINDOW_ID w, GR_COLOR c, int x, int y, int wd, int ht)
{
	GrSetGCForeground(gc, c);
	GrFillRect(w, gc, x, y, wd, ht);
}

/* the ground under several things, but never past the part being painted:
 * what lies outside that part isn't drawn again */
static void ground(GR_COLOR c, int x, int y, int wd, int ht)
{
	int x1 = x + wd, y1 = y + ht;

	x = x < pa_x0 ? pa_x0 : x;
	y = y < pa_y0 ? pa_y0 : y;
	x1 = x1 > pa_x1 ? pa_x1 : x1;
	y1 = y1 > pa_y1 ? pa_y1 : y1;
	if (x < x1 && y < y1)
		fill(win, c, x, y, x1 - x, y1 - y);
}

static void line(GR_WINDOW_ID w, GR_COLOR c, int x0, int y0, int x1, int y1)
{
	GrSetGCForeground(gc, c);
	GrLine(w, gc, x0, y0, x1, y1);
}

static void text(GR_WINDOW_ID w, GR_COLOR c, int x, int y, const char *s)
{
	GrSetGCForeground(gc, c);
	GrText(w, gc, x, y, (void *)s, strlen(s), GR_TFTOP);
}

static int text_w(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, strlen(s), GR_TFTOP, &w, &h, &b);
	return w;
}

/* text cut to fit wd pixels, "..." at its end */
static void text_fit(GR_WINDOW_ID w, GR_COLOR c, int x, int y, const char *s, int wd)
{
	char buf[84];
	int n = strlen(s);

	if (text_w(s) <= wd) {
		text(w, c, x, y, s);
		return;
	}
	while (--n > 0) {
		snprintf(buf, sizeof(buf), "%.*s...", n, s);
		if (text_w(buf) <= wd)
			break;
	}
	text(w, c, x, y, buf);
}

static void raised(GR_WINDOW_ID w, int x, int y, int wd, int ht)
{
	line(w, C_WHITE, x, y, x + wd - 2, y);
	line(w, C_WHITE, x, y, x, y + ht - 2);
	line(w, C_DKGRAY, x + 1, y + ht - 2, x + wd - 2, y + ht - 2);
	line(w, C_DKGRAY, x + wd - 2, y + 1, x + wd - 2, y + ht - 2);
	line(w, C_BLACK, x, y + ht - 1, x + wd - 1, y + ht - 1);
	line(w, C_BLACK, x + wd - 1, y, x + wd - 1, y + ht - 1);
}

/* a frame one pixel wide around something that lies deeper */
static void sunken(GR_WINDOW_ID w, int x, int y, int wd, int ht)
{
	line(w, C_DKGRAY, x, y, x + wd - 1, y);
	line(w, C_DKGRAY, x, y, x, y + ht - 1);
	line(w, C_WHITE, x, y + ht - 1, x + wd - 1, y + ht - 1);
	line(w, C_WHITE, x + wd - 1, y, x + wd - 1, y + ht - 1);
}

#include "sxscroll.h"

/* kB as "1.6G", "11.4M" or "640K", like the desktop's panel */
static void fmt_kb(char *buf, int size, unsigned long kb)
{
	if (kb >= 1000 * 1024UL)
		snprintf(buf, size, "%lu.%luG", kb / 1048576, kb / 1024 % 1024 * 10 / 1024);
	else if (kb >= 100 * 1024UL)
		snprintf(buf, size, "%luM", (kb + 512) / 1024);
	else if (kb >= 1024)
		snprintf(buf, size, "%lu.%luM", kb / 1024, (kb % 1024) * 10 / 1024);
	else
		snprintf(buf, size, "%luK", kb);
}

/* the number at *s, which moves past it: strtoul does a lot more */
static unsigned long num(char **s)
{
	unsigned long v = 0;

	while (**s == ' ')
		++*s;
	while (**s >= '0' && **s <= '9')
		v = v * 10 + (*(*s)++ - '0');
	return v;
}

static long now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

/* ---------- processes ---------- */

#define MAXP		160
#define TITLE		48

struct proc {
	int pid;
	int fd;				/* its /proc/PID/stat, or -1 */
	int uid;
	char comm[16];			/* the program's file name */
	char title[TITLE];		/* its window's title, or "" */
	const char *what;		/* what it is for, or NULL */
	unsigned long ticks;		/* processor time so far */
	int cpu;			/* percent since the last look */
	unsigned long kb;		/* memory in use */
	char kernel;			/* a thread of the kernel */
	char listed;			/* in the last listing of /proc */
	char counted;			/* ticks is from an earlier look */
};

static struct proc ps[MAXP];
static int np;
static int regroup;			/* started, ended or renamed: sort again */

/* the system's own programs, in words */
static const struct {
	const char *comm, *what;
} known[] = {
	{ "init",        "Start-up" },
	{ "sxstart",     "Desktop starter" },
	{ "sxwin",       "Display server" },
	{ "sxlogin",     "Sign-in window" },
	{ "sxdesk",      "Desktop" },
	{ "sh",          "Shell" },
	{ "getty",       "Text login" },
	{ "login",       "Text login" },
	{ "ntpd",        "Internet time" },
	{ "udhcpc",      "Network address (DHCP)" },
	{ "syslogd",     "System log" },
	{ "klogd",       "Kernel log" },
	{ "telnetd",     "Telnet logins" },
	{ "tcpsvd",      "File transfer (FTP)" },
	{ "ftpd",        "File transfer (FTP)" },
	{ "dropbear",    "Secure logins (ssh)" },
	{ "inputattach", "Touchpad" },
};

/* user names, kept so /etc/passwd is read once for each user */
static const char *user_name(int uid)
{
	static struct {
		int uid;
		char name[14];
	} u[12];
	static int n;
	struct passwd *pw;
	int i;

	for (i = 0; i < n; i++)
		if (u[i].uid == uid)
			return u[i].name;
	if (n == 12)
		n = 0;
	pw = getpwuid(uid);
	u[n].uid = uid;
	if (pw)
		snprintf(u[n].name, sizeof(u[n].name), "%s", pw->pw_name);
	else
		snprintf(u[n].name, sizeof(u[n].name), "%d", uid);
	return u[n++].name;
}

/* what the list calls it: its window, what it is for, or its file name */
static const char *proc_name(const struct proc *p)
{
	return p->title[0] ? p->title : p->what ? p->what : p->comm;
}

static struct proc *find_pid(int pid)
{
	int i;

	for (i = 0; i < np; i++)
		if (ps[i].pid == pid)
			return &ps[i];
	return NULL;
}

/*
 * Read a process's numbers. Returns 0 once it has ended (also when only
 * its entry is left because its parent hasn't asked for its status).
 */
static int read_proc(struct proc *p)
{
	char buf[400], path[32], *s, *e;
	unsigned long v, ticks = 0;
	int n, i;

	if (p->fd < 0) {
		snprintf(path, sizeof(path), "/proc/%d/stat", p->pid);
		p->fd = open(path, O_RDONLY | O_CLOEXEC);
		if (p->fd < 0)
			return 0;
	}
	n = pread(p->fd, buf, sizeof(buf) - 1, 0);
	if (n <= 0)
		return 0;
	buf[n] = '\0';

	/* "PID (NAME) STATE PPID ...": NAME may hold blanks and brackets */
	s = strchr(buf, '(');
	e = strrchr(buf, ')');
	if (!s || !e || e[1] != ' ' || e[2] == 'Z' || e[2] == 'X')
		return 0;
	*e = '\0';
	if (strcmp(p->comm, s + 1)) {		/* new, or it started another program */
		struct stat st;

		regroup = 1;
		snprintf(p->comm, sizeof(p->comm), "%s", s + 1);
		p->what = NULL;
		for (i = 0; i < (int)(sizeof(known) / sizeof(known[0])); i++)
			if (!strcmp(p->comm, known[i].comm))
				p->what = known[i].what;
		snprintf(path, sizeof(path), "/proc/%d", p->pid);
		if (stat(path, &st) == 0)
			p->uid = st.st_uid;
	}
	/* the fields after the state are numbers: ppid is the 4th, the
	 * processor time the 14th and 15th, the pages in memory the 24th */
	s = e + 4;
	for (i = 4; i <= 24 && *s; i++) {
		if (i == 4 || i == 14 || i == 15 || i == 24) {
			v = num(&s);
			if (i == 4)
				p->kernel = v == 2 || p->pid == 2;
			else if (i == 24)
				p->kb = v * 4;		/* pages of 4 KB */
			else
				ticks += v;
		} else
			while (*s && *s != ' ')
				s++;
		if (*s == ' ')
			s++;
	}
	p->cpu = p->counted ? (int)(ticks - p->ticks) : 0;	/* percent later */
	p->ticks = ticks;
	p->counted = 1;
	return 1;
}

static void drop(struct proc *p)
{
	if (p->fd >= 0)
		close(p->fd);
	*p = ps[--np];
	regroup = 1;
}

/* look for started and ended processes */
static void list_procs(void)
{
	DIR *d = opendir("/proc");
	struct dirent *e;
	struct proc *p;
	int i, pid;

	if (!d)
		return;
	for (i = 0; i < np; i++)
		ps[i].listed = 0;
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] < '1' || e->d_name[0] > '9')
			continue;
		pid = atoi(e->d_name);
		p = find_pid(pid);
		if (!p) {
			if (np == MAXP)
				continue;
			p = &ps[np++];
			memset(p, 0, sizeof(*p));
			p->pid = pid;
			p->fd = -1;
		}
		p->listed = 1;
	}
	closedir(d);
	for (i = np - 1; i >= 0; i--)
		if (!ps[i].listed)
			drop(&ps[i]);
}

/* ---------- the windows ---------- */

static int hidden;			/* this window is minimized */

/* the title of each program's top window, and whether ours is minimized */
static void scan_windows(void)
{
	GR_WINDOW_INFO ri, ci, cl;
	GR_WM_PROPERTIES props;
	GR_WINDOW_ID w;
	struct proc *p;
	int i;

	regroup = 1;
	for (i = 0; i < np; i++)
		ps[i].title[0] = '\0';
	GrGetWindowInfo(GR_ROOT_WINDOW_ID, &ri);
	for (w = ri.child; w; w = ci.sibling) {
		GrGetWindowInfo(w, &ci);
		if (!ci.wid)			/* it closed meanwhile */
			break;
		if (!ci.child)
			continue;
		if (ci.child == win)
			hidden = !ci.mapped;
		GrGetWindowInfo(ci.child, &cl);
		if (!cl.mapped || !(cl.props & GR_WM_PROPS_CAPTION))
			continue;
		p = find_pid(cl.processid);
		if (!p || p->title[0])		/* the first is on top */
			continue;
		GrGetWMProperties(ci.child, &props);
		if (props.title) {
			snprintf(p->title, sizeof(p->title), "%s", props.title);
			free(props.title);
		}
	}
}

/* ---------- the whole computer ---------- */

#define HIST		(GR_W / 2)	/* a sample is 2 pixels wide */

static unsigned char cpu_hist[HIST], mem_hist[HIST];	/* percent, oldest first */
static int nhist;
static unsigned long mem_total, mem_used;	/* in KB */
static unsigned long started;		/* processes started since start-up */
static unsigned long up;		/* minutes since then */
static int span;			/* ticks since the last look */

/* read a file in /proc whole; *fd keeps it open for the next time */
static int read_file(const char *path, int *fd, char *buf, int size)
{
	int n;

	buf[0] = '\0';
	if (*fd < 0)
		*fd = open(path, O_RDONLY | O_CLOEXEC);
	if (*fd < 0)
		return 0;
	n = pread(*fd, buf, size - 1, 0);
	buf[n > 0 ? n : 0] = '\0';
	return n > 0;
}

static unsigned long key_num(const char *buf, const char *key)
{
	const char *p = strstr(buf, key);

	return p ? strtoul(p + strlen(key), NULL, 10) : 0;
}

/* processor and memory; returns 1 if a process was started since */
static int read_totals(void)
{
	static unsigned long busy0, total0;
	static int stat_fd = -1, mem_fd = -1;
	char buf[2048], *p;
	unsigned long v, busy = 0, total = 0, n;
	int i, cpu = 0, first = !total0;

	if (read_file("/proc/stat", &stat_fd, buf, sizeof(buf))) {
		/* "cpu  user nice system idle iowait irq softirq steal" */
		p = buf + 4;
		for (i = 0; i < 8; i++) {
			v = num(&p);
			total += v;
			if (i != 3 && i != 4)
				busy += v;
			if (*p != ' ')
				break;
		}
	}
	n = key_num(buf, "\nprocesses ");
	span = (int)(total - total0);
	if (!first && span > 0)
		cpu = (int)((busy - busy0) * 100 / span);
	busy0 = busy;
	total0 = total;

	if (read_file("/proc/meminfo", &mem_fd, buf, sizeof(buf))) {
		/* the disk cache counts as free: Linux gives it back */
		mem_total = key_num(buf, "MemTotal:");
		v = key_num(buf, "MemFree:") + key_num(buf, "Buffers:") +
			key_num(buf, "\nCached:");
		mem_used = v < mem_total ? mem_total - v : 0;
	}
	up = now_ms() / 60000;

	if (!first) {
		if (nhist == HIST) {
			memmove(cpu_hist, cpu_hist + 1, HIST - 1);
			memmove(mem_hist, mem_hist + 1, HIST - 1);
			nhist--;
		}
		cpu_hist[nhist] = cpu > 100 ? 100 : cpu;
		mem_hist[nhist] = mem_total ? mem_used * 100 / mem_total : 0;
		nhist++;
	}
	/* where the count is missing (0) look every time */
	i = !n || n != started;
	started = n;
	return i;
}

/* ---------- the disks ---------- */

#define MAXD		4

enum { D_KNOWN, D_ASK, D_COUNTING };

static struct disk {
	char path[24];
	int state;
	unsigned long total, used;	/* KB */
} disks[MAXD];
static int nd;
static int mounts_fd = -1;

/*
 * A FAT32 stick's free space isn't known until its whole FAT was read
 * once. On this USB chip that keeps the processor busy for a minute or so
 * with a big stick, which also can't be ejected meanwhile. So it is only
 * done when asked for, by a click, and by a child, so the window goes on
 * working. From then on the kernel knows the number and answers at once,
 * until the stick is ejected.
 */
static int counted;
static pid_t counter;			/* the child, or 0 */

static int stick_state(void)
{
	if (counter && waitpid(counter, NULL, WNOHANG) == counter) {
		counter = 0;
		counted = 1;
	}
	return counter ? D_COUNTING : counted ? D_KNOWN : D_ASK;
}

static void count_stick(struct disk *d)
{
	struct statvfs s;
	int fd;

	counter = fork();
	if (counter == 0) {
		/* a copy of the connection would keep the window on the
		 * screen if it is closed meanwhile */
		for (fd = 3; fd < 256; fd++)
			close(fd);
		statvfs(d->path, &s);
		_exit(0);
	}
	if (counter < 0)
		counter = 0;
	else
		d->state = D_COUNTING;
}

/* was something mounted or ejected since the last call */
static int mounts_changed(void)
{
	struct pollfd p = { .fd = mounts_fd, .events = POLLPRI };

	return mounts_fd >= 0 && poll(&p, 1, 0) > 0;
}

static void read_disks(void)
{
	char buf[2048], *l, *next, dev[64], path[64], type[16];
	struct statvfs s;
	struct disk *d;

	nd = 0;
	if (!read_file("/proc/mounts", &mounts_fd, buf, sizeof(buf)))
		return;
	for (l = buf; l && *l && nd < MAXD; l = next) {
		next = strchr(l, '\n');
		if (next)
			*next++ = '\0';
		if (sscanf(l, "%63s %63s %15s", dev, path, type) != 3 || dev[0] != '/')
			continue;
		d = &disks[nd];
		snprintf(d->path, sizeof(d->path), "%s", path);
		d->total = d->used = 0;
		d->state = !strncmp(path, "/usb", 4) && !strcmp(type, "vfat") ?
			   stick_state() : D_KNOWN;
		if (d->state != D_KNOWN) {
			nd++;
			continue;
		}
		if (statvfs(path, &s) < 0 || !s.f_blocks)
			continue;
		d->total = (unsigned long)((unsigned long long)s.f_blocks * s.f_frsize / 1024);
		d->used = (unsigned long)((unsigned long long)(s.f_blocks - s.f_bfree) *
					  s.f_frsize / 1024);
		nd++;
	}
}

/* ---------- the list ---------- */

enum { COL_NAME, COL_COMM, COL_USER, COL_PID, COL_CPU, COL_MEM, NCOL };

static const struct {
	const char *head;
	int w;				/* 0: the rest */
	int right;			/* numbers sit at the right */
} cols[NCOL] = {
	{ "Program", 0, 0 },
	{ "Process", 76, 0 },
	{ "User", 58, 0 },
	{ "ID", 44, 1 },
	{ "CPU", 46, 1 },
	{ "Memory", 64, 1 },
};

static int order[MAXP], nrows;		/* the rows: numbers in ps[] */
static int top;
static int sel_pid;			/* the chosen process, 0 = none */
static int sort_col = COL_NAME, sort_rev;
static int show_kernel;

/* what each row on the screen shows, to draw only what changes */
#define MAXROWS		30
#define CELL		(TITLE + 1)
static struct row {
	char name[CELL], comm[16];
	int uid, pid, cpu;		/* pid 0: an empty row, -1: not drawn */
	unsigned long kb;
	char sel;
} shown[MAXROWS];

static int list_w(void)
{
	return win_w - 16;
}

static int list_h(void)
{
	return win_h - LIST_Y - FOOT_H;
}

static int list_rows(void)
{
	int n = (list_h() - 3) / ROW_H;

	return n < 1 ? 1 : n > MAXROWS ? MAXROWS : n;
}

static int col_x(int c, int *w)
{
	int i, x = 9, rest = list_w() - 2 - SB_W;

	for (i = 0; i < NCOL; i++)
		rest -= cols[i].w;
	for (i = 0; i < c; i++)
		x += cols[i].w ? cols[i].w : rest;
	*w = cols[c].w ? cols[c].w : rest;
	return x;
}

static int compare(const struct proc *a, const struct proc *b)
{
	int r = 0;

	switch (sort_col) {
	case COL_NAME:			/* programs with a window first */
		r = !a->title[0] - !b->title[0];
		if (!r)
			r = a->kernel - b->kernel;
		if (!r)
			r = strcasecmp(proc_name(a), proc_name(b));
		break;
	case COL_COMM:
		r = strcasecmp(a->comm, b->comm);
		break;
	case COL_USER:
		r = strcmp(user_name(a->uid), user_name(b->uid));
		break;
	case COL_CPU:			/* the biggest first */
		r = b->cpu - a->cpu;
		break;
	case COL_MEM:
		r = a->kb < b->kb ? 1 : a->kb > b->kb ? -1 : 0;
		break;
	}
	if (!r)
		r = a->pid < b->pid ? -1 : a->pid > b->pid;
	return sort_rev ? -r : r;
}

/* put the rows in order: an insertion sort, as they mostly are already */
static void sort_rows(void)
{
	static int last[MAXP];		/* the pids in their last order */
	static int nlast;
	int i, j, k, n = 0;
	char have[MAXP];

	memset(have, 0, sizeof(have));
	for (i = 0; i < nlast; i++) {
		struct proc *p = find_pid(last[i]);

		if (p && (!p->kernel || show_kernel)) {
			order[n++] = p - ps;
			have[p - ps] = 1;
		}
	}
	for (i = 0; i < np; i++)
		if (!have[i] && (!ps[i].kernel || show_kernel))
			order[n++] = i;
	nrows = n;
	for (i = 1; i < n; i++) {
		k = order[i];
		for (j = i; j > 0 && compare(&ps[order[j - 1]], &ps[k]) > 0; j--)
			order[j] = order[j - 1];
		order[j] = k;
	}
	for (i = 0; i < n; i++)
		last[i] = ps[order[i]].pid;
	nlast = n;
	if (sel_pid && !find_pid(sel_pid))
		sel_pid = 0;
}

static int sel_row(void)
{
	int i;

	for (i = 0; i < nrows; i++)
		if (ps[order[i]].pid == sel_pid)
			return i;
	return -1;
}

static struct sbar list_bar(void)
{
	struct sbar b = { 8 + list_w() - 1 - SB_W, LIST_Y + 1, list_h() - 2, nrows,
			  list_rows(), top };

	return b;
}

static void clamp_top(void)
{
	if (top > nrows - list_rows())
		top = nrows - list_rows();
	if (top < 0)
		top = 0;
}

static void draw_cell(int row, int c, const char *s, int sel)
{
	int w, x = col_x(c, &w), y = LIST_Y + 1 + row * ROW_H;

	if (!in_paint(x, y, w, ROW_H))
		return;
	fill(win, sel ? C_SEL : C_WHITE, x, y, w, ROW_H);
	if (cols[c].right)
		x += w - 6 - text_w(s);
	else
		x += 4;
	if (s[0])
		text_fit(win, sel ? C_SELTEXT : C_BLACK, x, y + 1, s, w - 8);
}

/* row r, whose list entry is p (NULL: none); all = 0 draws only the cells
 * that changed */
static void draw_row(int r, const struct proc *p, int all)
{
	struct row *o = &shown[r];
	const char *name = p ? proc_name(p) : "";
	char buf[16];
	int sel = p && p->pid == sel_pid;
	unsigned long kb = !p || p->kernel ? 0 : p->kb;

	if (!p) {
		if (all || o->pid)
			fill(win, C_WHITE, 9, LIST_Y + 1 + r * ROW_H, list_w() - 2 - SB_W, ROW_H);
		memset(o, 0, sizeof(*o));
		return;
	}
	if (o->pid <= 0 || o->sel != sel)
		all = 1;
	if (all || strcmp(o->name, name))
		draw_cell(r, COL_NAME, name, sel);
	if (all || strcmp(o->comm, p->comm))
		draw_cell(r, COL_COMM, p->comm, sel);
	if (all || o->uid != p->uid)
		draw_cell(r, COL_USER, user_name(p->uid), sel);
	if (all || o->pid != p->pid) {
		snprintf(buf, sizeof(buf), "%d", p->pid);
		draw_cell(r, COL_PID, buf, sel);
	}
	if (all || o->cpu != p->cpu) {
		snprintf(buf, sizeof(buf), "%d%%", p->cpu);
		draw_cell(r, COL_CPU, buf, sel);
	}
	if (all || o->kb != kb) {
		if (kb)
			fmt_kb(buf, sizeof(buf), kb);
		else			/* a kernel thread's is the kernel's */
			strcpy(buf, "-");
		draw_cell(r, COL_MEM, buf, sel);
	}
	strcpy(o->name, name);
	strcpy(o->comm, p->comm);
	o->uid = p->uid;
	o->pid = p->pid;
	o->cpu = p->cpu;
	o->kb = kb;
	o->sel = sel;
}

static void draw_rows(int all)
{
	static int bar_top = -1, bar_n;
	struct sbar b;
	int r, n = list_rows(), y;

	for (r = 0; r < n; r++)
		if (in_paint(9, LIST_Y + 1 + r * ROW_H, list_w(), ROW_H))
			draw_row(r, top + r < nrows ? &ps[order[top + r]] : NULL, all);
	if (all) {			/* what is left under the last row */
		y = LIST_Y + 1 + n * ROW_H;
		ground(C_WHITE, 9, y, list_w() - 2 - SB_W, LIST_Y + list_h() - 1 - y);
	}
	b = list_bar();
	if (all || bar_top != top || bar_n != nrows) {
		if (in_paint(b.x, b.y, SB_W, b.h))
			sb_draw(win, &b);
		bar_top = top;
		bar_n = nrows;
	}
}

static void draw_head(void)
{
	int c, x, w, k, tx, tw, col_w, down;

	if (!in_paint(8, HEAD_Y, list_w(), HEAD_H))
		return;
	for (c = 0; c < NCOL; c++) {
		x = col_x(c, &col_w);
		w = c == NCOL - 1 ? col_w + SB_W : col_w;
		fill(win, C_FACE, x, HEAD_Y, w, HEAD_H);
		raised(win, x, HEAD_Y, w, HEAD_H);
		tw = text_w(cols[c].head);
		tx = cols[c].right ? x + col_w - 6 - tw : x + 4;
		text(win, C_BLACK, tx, HEAD_Y + 2, cols[c].head);
		if (c != sort_col)
			continue;
		tx += cols[c].right ? -7 : tw + 7;	/* sorted by this one */
		down = sort_rev != (c >= COL_CPU);	/* these start with the biggest */
		for (k = 0; k < 4; k++)
			line(win, C_DKGRAY, tx - k, HEAD_Y + (down ? 10 - k : 6 + k),
			     tx + k, HEAD_Y + (down ? 10 - k : 6 + k));
	}
}

/* ---------- the graphs and the disks ---------- */

/* the height of a sample, in pixels */
static int graph_h(int pct)
{
	int h = (pct * GR_H + 50) / 100;

	return pct && !h ? 1 : h;
}

/* a graph's empty ground at x, from y0 to y1, with its lines at 25, 50 and
 * 75 % */
static void graph_ground(int x, int w, int y0, int y1)
{
	int i, y;

	fill(win, C_BLACK, x, GR_Y + y0, w, y1 - y0);
	for (i = 1; i < 4; i++) {
		y = GR_H * i / 4;
		if (y >= y0 && y < y1)
			fill(win, C_DKGREEN, x, GR_Y + y, w, 1);
	}
}

/*
 * The graph moves 2 pixels to the left with each sample. Copying it there
 * was most of what a look cost: at another bit of a byte every pixel has to
 * be shifted. So each column only grows or shrinks from the height it had
 * (was[]) to its neighbour's.
 */
static void draw_graph(int gx, const unsigned char *hist, unsigned char *was, GR_COLOR c, int all)
{
	int i, h, y, x;

	if (!in_paint(gx, GR_Y, GR_W, GR_H))
		return;
	if (all) {			/* an exposure: again as it was */
		graph_ground(gx, GR_W, 0, GR_H);
		for (i = 0; i < HIST; i++)
			if (was[i])
				fill(win, c, gx + 2 * i, GR_Y + GR_H - was[i], 2, was[i]);
		return;
	}
	for (i = 0; i < HIST; i++) {
		h = i >= HIST - nhist ? graph_h(hist[i - (HIST - nhist)]) : 0;
		if (h == was[i])
			continue;
		x = gx + 2 * i;
		y = GR_H - h;
		if (h > was[i])
			fill(win, c, x, GR_Y + y, 2, h - was[i]);
		else
			graph_ground(x, 2, GR_H - was[i], y);
		was[i] = h;
	}
}

/* the number at the right over a graph, over a cleared strip */
static void draw_value(int x, const char *left, char *last, const char *s, int all)
{
	int lw = text_w(left) + 6;

	if ((!all && !strcmp(last, s)) || !in_paint(x - 1, TOP_Y, GR_W + 2, 15))
		return;
	strcpy(last, s);
	if (all)
		text(win, C_BLACK, x - 1, TOP_Y, left);
	fill(win, C_FACE, x + lw, TOP_Y, GR_W + 1 - lw, 15);
	text(win, C_BLACK, x + GR_W - text_w(s), TOP_Y, s);
}

static void draw_top(int all)
{
	static char last[2][32];
	static unsigned char cpu_was[HIST], mem_was[HIST];
	char buf[32], a[12], b[12];

	if (all && !in_paint(0, 0, win_w, GR_Y + GR_H + 2))
		return;
	snprintf(buf, sizeof(buf), "%d%%", nhist ? cpu_hist[nhist - 1] : 0);
	draw_value(CPU_X, "Processor", last[0], buf, all);
	fmt_kb(a, sizeof(a), mem_used);
	fmt_kb(b, sizeof(b), mem_total);
	snprintf(buf, sizeof(buf), "%s of %s", a, b);
	draw_value(MEM_X, "Memory", last[1], buf, all);
	if (all) {
		sunken(win, CPU_X - 1, GR_Y - 1, GR_W + 2, GR_H + 2);
		sunken(win, MEM_X - 1, GR_Y - 1, GR_W + 2, GR_H + 2);
	}
	draw_graph(CPU_X, cpu_hist, cpu_was, C_GREEN, all);
	draw_graph(MEM_X, mem_hist, mem_was, C_YELLOW, all);
}

static void draw_disks(int all)
{
	static struct disk last[MAXD];
	char buf[40], a[12], b[12];
	int i, y, w = win_w - 8 - DISK_X, u, bx = DISK_X + 38, bw = 36;

	if (!in_paint(DISK_X, 0, win_w - DISK_X, HEAD_Y))
		return;
	if (all)
		text(win, C_BLACK, DISK_X, TOP_Y, "Disks (used)");
	for (i = 0; i < MAXD; i++) {
		struct disk none, *d = i < nd ? &disks[i] : &none;

		memset(&none, 0, sizeof(none));
		if (!all && !strcmp(last[i].path, d->path) && last[i].state == d->state &&
		    last[i].total == d->total && last[i].used == d->used)
			continue;
		last[i] = *d;
		y = GR_Y - 1 + i * DISK_ROW;
		fill(win, C_FACE, DISK_X, y, w, DISK_ROW);
		if (i >= nd)
			continue;
		text_fit(win, C_BLACK, DISK_X, y, d->path, 36);
		if (d->state != D_KNOWN) {
			text(win, C_BLACK, bx, y, d->state == D_ASK ? "Click to count" :
			     "counting...");
			continue;
		}
		u = d->used / (d->total / 100 + 1);
		u = u > 100 ? 100 : u;
		sunken(win, bx, y + 2, bw, 9);
		fill(win, C_WHITE, bx + 1, y + 3, bw - 2, 7);
		fill(win, C_SEL, bx + 1, y + 3, (u * (bw - 2) + 50) / 100, 7);
		fmt_kb(a, sizeof(a), d->used);
		fmt_kb(b, sizeof(b), d->total);
		snprintf(buf, sizeof(buf), "%s of %s", a, b);
		text(win, C_BLACK, bx + bw + 5, y, buf);
	}
}

/* ---------- the foot of the window ---------- */

enum { B_NONE, B_END, B_D0, B_D1 };

struct button {
	int id, x, y, w, on;
	const char *label;
};

static struct button end_btn = { B_END, 0, 0, 104, 0, "End Program..." };
static struct button dbtns[2];
static int ndbtns, pressed;

static void draw_button(GR_WINDOW_ID w, const struct button *b, int def)
{
	int x = b->x, y = b->y, wd = b->w, ht = BTN_H, d = pressed == b->id;
	int tx = b->x + (b->w - text_w(b->label)) / 2 + d;

	fill(w, C_FACE, x, y, wd, ht);
	if (def) {			/* what Enter does: a black frame */
		GrSetGCForeground(gc, C_BLACK);
		GrRect(w, gc, x, y, wd, ht);
		x++, y++, wd -= 2, ht -= 2;
	}
	if (d) {
		GrSetGCForeground(gc, C_DKGRAY);
		GrRect(w, gc, x, y, wd, ht);
	} else
		raised(w, x, y, wd, ht);
	if (!b->on)
		text(w, C_WHITE, tx + 1, b->y + 6, b->label);
	text(w, b->on ? C_BLACK : C_DKGRAY, tx, b->y + 5 + d, b->label);
}

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

#define CHECK_Y		(win_h - FOOT_H + 11)
#define CHECK_W		150

static void draw_foot(int all)
{
	static char last[64];
	char buf[64];
	const struct proc *p = sel_pid ? find_pid(sel_pid) : NULL;
	int on = p && !p->kernel, i, x = 18 + CHECK_W, w = win_w - 12 - end_btn.w - x;

	if (!in_paint(0, win_h - FOOT_H, win_w, FOOT_H))
		return;
	end_btn.x = win_w - 8 - end_btn.w;
	end_btn.y = win_h - FOOT_H + 7;
	if (all || on != end_btn.on) {
		end_btn.on = on;
		draw_button(win, &end_btn, 0);
	}
	if (all) {
		fill(win, C_WHITE, 9, CHECK_Y + 1, 11, 11);
		sunken(win, 8, CHECK_Y, 13, 13);
		for (i = 0; show_kernel && i < 3; i++) {
			line(win, C_BLACK, 11, CHECK_Y + 5 + i, 13, CHECK_Y + 7 + i);
			line(win, C_BLACK, 13, CHECK_Y + 7 + i, 17, CHECK_Y + 3 + i);
		}
		text(win, C_BLACK, 27, CHECK_Y, "Show kernel threads");
	}
	if (up >= 1440)
		snprintf(buf, sizeof(buf), "%d running, up %lu d %lu h", nrows, up / 1440,
			 up / 60 % 24);
	else
		snprintf(buf, sizeof(buf), "%d running, up %lu:%02lu", nrows, up / 60, up % 60);
	if (all || strcmp(buf, last)) {
		fill(win, C_FACE, x, CHECK_Y, w, 15);
		text_fit(win, C_BLACK, x, CHECK_Y, buf, w);
		strcpy(last, buf);
	}
}

static void draw_all(void)
{
	/* the face around everything else, which draws its own ground */
	ground(C_FACE, 0, 0, win_w, HEAD_Y);
	ground(C_FACE, 0, HEAD_Y, 8, win_h - HEAD_Y);
	ground(C_FACE, win_w - 8, HEAD_Y, 8, win_h - HEAD_Y);
	ground(C_FACE, 0, win_h - FOOT_H, win_w, FOOT_H);
	draw_top(1);
	draw_disks(1);
	draw_head();
	sunken(win, 8, LIST_Y, list_w(), list_h());
	draw_rows(1);
	draw_foot(1);
}

/* ---------- looking again ---------- */

static struct {
	int pid, fd;			/* a program told to end, 0 = none */
	time_t by;			/* when to say that it didn't */
	char name[TITLE];
} ending;

static void not_ended(void);

static void sample(void)
{
	static long serial = -1;
	static int turn;
	long s;
	int i, changed;

	s = SxWindowSerial();
	if (s != serial)
		scan_windows();		/* for "hidden"; the titles come below */
	changed = read_totals();
	if (hidden) {
		serial = s;
		return;
	}
	if (changed)
		list_procs();
	for (i = np - 1; i >= 0; i--) {
		if (ps[i].kernel && !show_kernel && ps[i].fd < 0)
			continue;		/* known from an earlier look */
		if (!read_proc(&ps[i])) {
			drop(&ps[i]);
			continue;
		}
		ps[i].cpu = span > 0 ? (ps[i].cpu * 100 + span / 2) / span : 0;
		if (ps[i].cpu > 100)
			ps[i].cpu = 100;
		if (ps[i].kernel && !show_kernel) {	/* it isn't read again */
			close(ps[i].fd);
			ps[i].fd = -1;
			ps[i].counted = 0;
		}
	}
	if (s != serial || changed)
		scan_windows();
	serial = s;
	if (mounts_changed()) {
		counted = 0;		/* maybe another stick */
		turn = 0;
	}
	if (turn++ % DISK_EVERY == 0 || counter)
		read_disks();
	if (regroup || sort_col >= COL_CPU) {
		sort_rows();
		clamp_top();
		regroup = 0;
	}
	if (ending.pid && !find_pid(ending.pid))
		ending.pid = 0;
}

/* show the new numbers */
static void show(void)
{
	if (hidden)
		return;
	draw_top(0);
	draw_disks(0);
	draw_rows(0);
	draw_foot(0);
	if (ending.pid && time(NULL) >= ending.by && !dlg)
		not_ended();
}

/* ---------- the question ---------- */

#define D_W		330
#define D_LINES		4

static char d_title[24], d_text[D_LINES][84];
static int d_n, d_h;
static void (*d_yes)(void);		/* what the first button does */
static int d_pid;
static char d_name[TITLE];

static void d_draw(void)
{
	int i;

	fill(dlg, C_FACE, 0, 0, D_W, d_h);
	raised(dlg, 0, 0, D_W, d_h);
	fill(dlg, C_CAP, 3, 3, D_W - 6, 18);
	text(dlg, C_CAPTEXT, 7, 5, d_title);
	for (i = 0; i < d_n; i++)
		text(dlg, C_BLACK, 12, 31 + i * 17, d_text[i]);
	for (i = 0; i < ndbtns; i++)
		draw_button(dlg, &dbtns[i], i == 0);
}

static void d_line(const char *s)
{
	if (d_n < D_LINES)
		snprintf(d_text[d_n++], sizeof(d_text[0]), "%s", s);
}

static void d_open(const char *title, const char *b0, const char *b1)
{
	const char *l[2] = { b0, b1 };
	int i, x = D_W - 10, w;

	snprintf(d_title, sizeof(d_title), "%s", title);
	d_h = 31 + d_n * 17 + 12 + BTN_H + 10;
	ndbtns = b1 ? 2 : 1;
	for (i = ndbtns - 1; i >= 0; i--) {
		w = text_w(l[i]) + 24;
		if (w < 72)
			w = 72;
		x -= w;
		dbtns[i].id = B_D0 + i;
		dbtns[i].label = l[i];
		dbtns[i].x = x;
		dbtns[i].y = d_h - BTN_H - 9;
		dbtns[i].w = w;
		dbtns[i].on = 1;
		x -= 6;
	}
	dlg = GrNewWindow(win, (win_w - D_W) / 2, (win_h - d_h) / 2, D_W, d_h, 0, C_FACE, 0);
	/* BUTTON_UP too, so a click stays with the dialog */
	GrSelectEvents(dlg, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN);
	GrMapWindow(dlg);
	GrSetFocus(dlg);
}

static void d_close(void)
{
	GrDestroyWindow(dlg);
	dlg = 0;
	d_n = 0;
	d_yes = NULL;
	GrSetFocus(win);
}

/* the chosen process d_pid, if it is still the same one: its open file
 * would fail to read had it ended and its number gone to another */
static struct proc *still_there(void)
{
	struct proc *p = find_pid(d_pid);
	char c;

	return p && p->fd >= 0 && pread(p->fd, &c, 1, 0) == 1 ? p : NULL;
}

static void send(int sig)
{
	struct proc *p = still_there();

	if (!p)
		return;
	if (kill(p->pid, sig) < 0 && errno != ESRCH) {
		char buf[84];

		snprintf(buf, sizeof(buf), "It can't be ended: %s.", strerror(errno));
		d_line(buf);
		d_open("End Program", "OK", NULL);
		return;
	}
	ending.pid = sig == SIGKILL ? 0 : p->pid;
	ending.by = time(NULL) + GRACE;
	snprintf(ending.name, sizeof(ending.name), "%s", d_name);
}

static void send_term(void)
{
	send(SIGTERM);
}

static void send_kill(void)
{
	send(SIGKILL);
}

/* a name in a sentence, short enough for the dialog */
static const char *short_name(const char *s)
{
	static char buf[40];

	snprintf(buf, sizeof(buf), strlen(s) > 34 ? "%.31s..." : "%s", s);
	return buf;
}

static void ask_end(void)
{
	struct proc *p = sel_pid ? find_pid(sel_pid) : NULL;
	char buf[84];

	if (!p || p->kernel || dlg)
		return;
	d_n = 0;
	d_pid = p->pid;
	snprintf(d_name, sizeof(d_name), "%s", proc_name(p));
	if (p->pid == 1) {
		d_line("This is the program that started all the others.");
		d_line("The system can't run without it.");
		d_open("End Program", "OK", NULL);
		return;
	}
	if (kill(p->pid, 0) < 0 && errno == EPERM) {
		snprintf(buf, sizeof(buf), "%s belongs to %s, not to you.",
			 short_name(d_name), user_name(p->uid));
		d_line(buf);
		d_line("An administrator can end it in the Terminal with:");
		snprintf(buf, sizeof(buf), "sudo kill %d", p->pid);
		d_line(buf);
		d_open("End Program", "OK", NULL);
		return;
	}
	snprintf(buf, sizeof(buf), "End %s?", short_name(d_name));
	d_line(buf);
	if (!strcmp(p->comm, "sxdesk") || !strcmp(p->comm, "sxwin") ||
	    !strcmp(p->comm, "sxlogin") || !strcmp(p->comm, "sxstart")) {
		d_line("The desktop closes with it, and every program on it.");
		d_line("Work that isn't saved is lost.");
	} else
		d_line("Work in it that isn't saved is lost.");
	d_yes = send_term;
	d_open("End Program", "End", "Cancel");
}

static void not_ended(void)
{
	char buf[84];

	d_n = 0;
	d_pid = ending.pid;
	snprintf(d_name, sizeof(d_name), "%s", ending.name);
	ending.pid = 0;
	snprintf(buf, sizeof(buf), "%s has not ended.", short_name(d_name));
	d_line(buf);
	d_line("Stop it at once? It gets no chance to tidy up.");
	d_yes = send_kill;
	d_open("End Program", "Stop It", "Cancel");
}

static void d_press(int id)
{
	void (*yes)(void) = id == B_D0 ? d_yes : NULL;

	d_close();
	if (yes)
		yes();
}

/* ---------- events ---------- */

static int drag;			/* the list's thumb */

static void set_top(int t)
{
	int old = top;

	top = t;
	clamp_top();
	if (top != old)
		draw_rows(0);
}

static void select_row(int i)
{
	if (!nrows)
		return;
	if (i < 0)
		i = 0;
	if (i >= nrows)
		i = nrows - 1;
	sel_pid = ps[order[i]].pid;
	if (i < top)
		top = i;
	else if (i >= top + list_rows())
		top = i - list_rows() + 1;
	draw_rows(0);
	draw_foot(0);
}

static void toggle_kernel(void)
{
	show_kernel = !show_kernel;
	regroup = 1;
	sample();
	draw_foot(1);
	show();
}

static void down(int x, int y, int wheel)
{
	static int last_pid;
	static long last_ms;
	struct sbar b = list_bar();
	int c, w, cx, i;

	if (wheel) {
		set_top(top + 3 * wheel);
		return;
	}
	if (in_rect(x, y, b.x, b.y, SB_W, b.h)) {
		i = sb_press(&b, x, y);
		drag = sb_drag >= 0;
		if (i)
			set_top(top + i);
	} else if (in_rect(x, y, 9, HEAD_Y, list_w() - 2, HEAD_H)) {
		for (c = NCOL - 1; c > 0; c--) {
			cx = col_x(c, &w);
			if (x >= cx)
				break;
		}
		sort_rev = c == sort_col ? !sort_rev : 0;
		sort_col = c;
		top = 0;
		sort_rows();
		draw_head();
		draw_rows(0);
	} else if (in_rect(x, y, 9, LIST_Y + 1, list_w() - 2 - SB_W, list_rows() * ROW_H)) {
		i = top + (y - LIST_Y - 1) / ROW_H;
		if (i >= nrows)
			return;
		select_row(i);
		if (last_pid == sel_pid && now_ms() - last_ms < 600)
			ask_end();
		last_pid = sel_pid;
		last_ms = now_ms();
	} else if (in_rect(x, y, DISK_X, GR_Y - 1, win_w - 8 - DISK_X, nd * DISK_ROW)) {
		i = (y - GR_Y + 1) / DISK_ROW;
		if (disks[i].state == D_ASK) {
			count_stick(&disks[i]);
			draw_disks(0);
		}
	} else if (in_rect(x, y, 8, CHECK_Y - 2, CHECK_W, 18)) {
		toggle_kernel();
	} else if (end_btn.on && in_rect(x, y, end_btn.x, end_btn.y, end_btn.w, BTN_H)) {
		pressed = B_END;
		draw_button(win, &end_btn, 0);
	}
}

static void button_up(int x, int y)
{
	int id = pressed, i;

	sb_rep = 0;
	sb_drag = -1;
	drag = 0;
	if (!id)
		return;
	pressed = B_NONE;
	if (id == B_END) {
		draw_button(win, &end_btn, 0);
		if (in_rect(x, y, end_btn.x, end_btn.y, end_btn.w, BTN_H))
			ask_end();
		return;
	}
	i = id - B_D0;
	if (!dlg)
		return;
	draw_button(dlg, &dbtns[i], i == 0);
	if (in_rect(x, y, dbtns[i].x, dbtns[i].y, dbtns[i].w, BTN_H))
		d_press(id);
}

static void key(int ch)
{
	int i = sel_row(), n = list_rows();

	if (dlg) {
		if (ch == MWKEY_ESCAPE)
			d_press(B_D1);
		else if (ch == '\r' || ch == '\n')
			d_press(B_D0);
		return;
	}
	switch (ch) {
	case MWKEY_UP:		select_row(i < 0 ? 0 : i - 1); break;
	case MWKEY_DOWN:	select_row(i + 1); break;
	case MWKEY_PAGEUP:	select_row(i - (n - 1)); break;
	case MWKEY_PAGEDOWN:	select_row(i + n - 1); break;
	case MWKEY_HOME:	select_row(0); break;
	case MWKEY_END:		select_row(nrows - 1); break;
	case MWKEY_DELETE:
	case '\r':
	case '\n':
		ask_end();
		break;
	case 'k':
	case 'K':
		toggle_kernel();
		break;
	}
}

static void event(GR_EVENT *ev)
{
	int r, i;

	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (dlg && ev->exposure.wid == dlg)
			d_draw();
		else if (ev->exposure.wid == win)
			expose_add(&ev->exposure);
		break;
	case GR_EVENT_TYPE_BUTTON_DOWN:
		r = ev->button.changebuttons & GR_BUTTON_SCROLLUP ? -1 :
		    ev->button.changebuttons & GR_BUTTON_SCROLLDN ? 1 : 0;
		if (!dlg) {
			GrSetFocus(win);
			down(ev->button.x, ev->button.y, r);
			break;
		}
		GrSetFocus(dlg);		/* the window waits for its dialog */
		if (ev->button.wid != dlg || r)
			break;
		for (i = 0; i < ndbtns; i++)
			if (in_rect(ev->button.x, ev->button.y, dbtns[i].x, dbtns[i].y,
				    dbtns[i].w, BTN_H)) {
				pressed = dbtns[i].id;
				draw_button(dlg, &dbtns[i], i == 0);
			}
		break;
	case GR_EVENT_TYPE_BUTTON_UP:
		button_up(ev->button.x, ev->button.y);
		break;
	case GR_EVENT_TYPE_MOUSE_MOTION:
		if (drag && sb_drag >= 0) {
			struct sbar b = list_bar();

			set_top(sb_drag_top(&b, ev->mouse.y));
		}
		break;
	case GR_EVENT_TYPE_KEY_DOWN:
		key(ev->keystroke.ch);
		break;
	case GR_EVENT_TYPE_UPDATE:
		if (ev->update.wid == win && ev->update.utype == GR_UPDATE_SIZE &&
		    (ev->update.width != win_w || ev->update.height != win_h)) {
			win_w = ev->update.width < 440 ? 440 : ev->update.width;
			win_h = ev->update.height < 200 ? 200 : ev->update.height;
			clamp_top();
			GrClearWindow(win, GR_TRUE);
		}
		break;
	case GR_EVENT_TYPE_CLOSE_REQ:
		GrClose();
		exit(0);
	case GR_EVENT_TYPE_ERROR:
		exit(1);
	}
}

int main(void)
{
	GR_EVENT ev;
	long due, wait;
	int reps = 0, i;

	if (GrOpen() < 0) {
		fprintf(stderr, "sxmon: no display server\n");
		return 1;
	}
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	theme_load();
	for (i = 0; i < MAXROWS; i++)
		shown[i].pid = -1;
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW, "System Monitor", GR_ROOT_WINDOW_ID,
			    70, 34, win_w, win_h, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_MOTION |
		       GR_EVENT_MASK_WHEEL | GR_EVENT_MASK_KEY_DOWN |
		       GR_EVENT_MASK_UPDATE | GR_EVENT_MASK_CLOSE_REQ);
	sample();
	GrMapWindow(win);
	GrSetFocus(win);

	due = now_ms() + EVERY / 2;	/* the first numbers a bit sooner */
	for (;;) {
		wait = due - now_ms();
		if (wait <= 0) {
			sample();
			show();
			due += EVERY;
			if (due < now_ms() + EVERY / 2)		/* it fell behind */
				due = now_ms() + EVERY;
			continue;
		}
		if (ex_on && wait > EXPOSE_WAIT)
			wait = EXPOSE_WAIT;
		if (sb_rep && wait > (reps ? 50L : 350L))
			wait = reps ? 50L : 350L;
		GrGetNextEventTimeout(&ev, wait);
		if (ev.type != GR_EVENT_TYPE_TIMEOUT) {
			if (!sb_rep)
				reps = 0;
			event(&ev);
			continue;
		}
		expose_paint(draw_all);
		if (sb_rep) {
			reps++;
			set_top(top + sb_rep);
		}
	}
}
