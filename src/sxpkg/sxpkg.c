/*
 * sxpkg - install programs on the card's data partition (/data).
 *
 * The SX-ELKS partition is 64 MB at most (a MINIX v1 limit), so programs
 * that don't come with the system go on the data partition that
 * tools/flash-card.sh adds on the rest of the card:
 *
 *   /data/bin/            the programs (on PATH)
 *   /data/lib/<id>/       files a program needs, if any
 *   /data/apps/<id>.app   what is installed: app.txt plus the file list
 *
 * A package is a plain tar file holding:
 *
 *   app.txt               id=, name=, run=, term=, version=, about= lines
 *   bin/<file>            programs, copied to /data/bin
 *   lib/...               other files, copied to /data/lib/<id>/
 *
 * id is the short name (8 letters or digits at most). run is the command
 * the Start menu runs (a program in /data/bin, maybe with arguments);
 * term=yes runs it in a Terminal (text programs). FAT on ELKS only makes
 * short names, so every name in the package must be 8.3 (name up to 8
 * characters, a dot and up to 3 more).
 *
 *   sxpkg install [-y] FILE.tar    install, or update an installed one
 *   sxpkg remove [-y] ID           remove
 *   sxpkg list                     list what is installed
 *
 * While it copies, /data/apps/<id>.new lists what was copied so far. If the
 * power goes off then, the next install of that package takes those files
 * away first, or it would find its own programs "already there".
 *
 * Without -y it asks before changing anything. Afterwards it tells the
 * desktop (SXDESK_PID) to read the list again, so the program appears in
 * (or leaves) the Start menu, under its category= (see sxdesk/sxcat.h); a
 * package with several programs has an entry=NAME|PROGRAM|ICON for each.
 *
 * A system update is a package whose app.txt says system=yes (and id=system,
 * no run=), holding sys/<path> files: each goes to /<path> on the SX-ELKS
 * partition, replacing the program that is there (written beside it first,
 * so a failed write leaves the old one). Its version is kept in SYS_VER.
 * It can't be removed. The build makes one (tools/post-install.sh).
 *
 * A system update can also carry the kernel, as sys/lib/linux.new (a name
 * older sxpkg programs simply copy to /lib, out of harm's way). Once every
 * other file is in place it becomes /linux, which the boot sector loads by
 * name; the kernel that was there is kept as /linux.old until the next
 * update. The kernel is the protected-mode one, so a card running the
 * real-mode kernel (the -rm image) keeps its own. If the power goes off
 * while the kernel is replaced the card may not start, which is why the
 * Store warns first.
 *
 * SX-Linux (#ifdef SXLINUX): the same, with the kernel as
 * sys/boot/LINUX.NEW. /boot is FAT, which has no links, so the kernel
 * that is there is first copied to /boot/LINUX.OLD (the boot: prompt's
 * "old" starts it) and the new one is then renamed over /boot/LINUX:
 * there is a whole kernel under LINUX at every moment. The update holds
 * plain files only, so a BusyBox program added since the card was
 * written gets no link of its own until the card is written again.
 * Files that are the same as the card's, the kernel included, are left
 * alone (same_body): build.sh makes the same files from the same sources,
 * so an update writes only what really changed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/stat.h>
#include "sxcpu.h"

#ifndef DATA
#define DATA		"/data"
#endif
#define BINDIR		DATA "/bin"
#define LIBDIR		DATA "/lib"
#define APPDIR		DATA "/apps"

#define PATHLEN		128
#ifndef SYSROOT
#define SYSROOT		""		/* a test folder, for trying it on a PC */
#endif
#define SYS_VER		SYSROOT "/etc/sxsys.ver"
#ifdef SXLINUX
#define KERNEL		SYSROOT "/boot/LINUX"
#define KERNEL_OLD	SYSROOT "/boot/LINUX.OLD"
#define KERNEL_NEW	SYSROOT "/boot/LINUX.NEW"
#define KERNEL_ENTRY	"sys/boot/LINUX.NEW"	/* its name in the package */
#else
#define KERNEL		SYSROOT "/linux"
#define KERNEL_OLD	SYSROOT "/linux.old"
#define KERNEL_NEW	SYSROOT "/lib/linux.new"
#define KERNEL_ENTRY	"sys/lib/linux.new"	/* its name in the package */
#endif
#define MAXFILES	64
#define MAXDIRS		16
#define INFOMAX		4096		/* with a line for each of MAXFILES */

static char info[INFOMAX];		/* app.txt */
static int info_len;
static char id[9];
static char files[MAXFILES][32];	/* "bin/x" or "lib/id/x", as installed */
static int nfiles;
static char dirs[MAXDIRS][32];		/* "lib/id/sub", made by us */
static int ndirs;
static char hdr[512], buf[512];

static void die(const char *msg, const char *what)
{
	fprintf(stderr, "sxpkg: %s%s%s\n", msg, what ? " " : "", what ? what : "");
	exit(1);
}

/* ---------- small helpers ---------- */

/* is /data a different disk from / (the data partition is mounted) */
static void need_data(void)
{
	struct stat r, d;

	if (stat("/", &r) < 0 || stat(DATA, &d) < 0 ||
#ifndef HOSTTEST
	    r.st_dev == d.st_dev)
#else
	    0)
#endif
		die("there is no data partition on /data. tools/flash-card.sh adds"
		    " one when it writes the card.", NULL);
	mkdir(BINDIR, 0755);
	mkdir(LIBDIR, 0755);
	mkdir(APPDIR, 0755);
}

static int ask(const char *q)
{
	char line[16];

	printf("%s (y/n) ", q);
	fflush(stdout);
	if (!fgets(line, sizeof(line), stdin))
		return 0;
	return line[0] == 'y' || line[0] == 'Y';
}

static void lower(char *s)
{
	for (; *s; s++)
		if (*s >= 'A' && *s <= 'Z')
			*s += 32;
}

static int name_char(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

/* one path part: 8.3, letters, digits, _ and - */
static int short_name(const char *s, int len)
{
	int i, dot = -1;

	for (i = 0; i < len; i++) {
		if (s[i] == '.') {
			if (dot >= 0 || i == 0)
				return 0;
			dot = i;
		} else if (!name_char(s[i]))
			return 0;
	}
	if (dot < 0)
		return len >= 1 && len <= 8;
	return dot <= 8 && len - dot - 1 >= 1 && len - dot - 1 <= 3;
}

/* every part of a path is 8.3 */
static int short_path(const char *p)
{
	const char *s;

	while (*p) {
		s = strchr(p, '/');
		if (!s)
			return short_name(p, strlen(p));
		if (!short_name(p, s - p))
			return 0;
		p = s + 1;
	}
	return 1;
}

/* the value of "key=" in app.txt-style text, or "" */
static const char *value(const char *text, const char *key, char *out, int max)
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
			return out;
		}
		p = *e ? e + 1 : e;
	}
	return out;
}

static long octal(const char *s, int n)
{
	long v = 0;

	for (; n > 0 && *s == ' '; n--)
		s++;
	for (; n > 0 && *s >= '0' && *s <= '7'; n--)
		v = v * 8 + (*s++ - '0');
	return v;
}

/* ---------- reading the tar ---------- */

/* next header; 0 at the end. name gets the path (lower case on
 * SX-ELKS, no "./") */
static int next_entry(int fd, char *name, long *size, int *type)
{
	int n;

	for (;;) {
		n = read(fd, hdr, 512);
		if (n != 512 || !hdr[0])
			return 0;
		memset(name, 0, PATHLEN);
		if (!strncmp(hdr + 257, "ustar", 5) && hdr[345]) {
			strncpy(name, hdr + 345, 60);
			strcat(name, "/");
		}
		strncat(name, hdr, 100 < PATHLEN - 62 ? 100 : PATHLEN - 62);
		*size = octal(hdr + 124, 12);
		*type = hdr[156];
#ifndef SXLINUX		/* ext4 keeps case: /etc/init.d/rcS */
		lower(name);
#endif
		while (!strncmp(name, "./", 2))
			memmove(name, name + 2, strlen(name + 2) + 1);
		n = strlen(name);
		if (n && name[n - 1] == '/')
			name[n - 1] = '\0';
		if (name[0] || *type == '5')
			return 1;
	}
}

/* skip (or with out >= 0, copy) size bytes of data */
static int body(int fd, long size, int out)
{
	long left = (size + 511) & ~511L;
	int n, w;

	while (left > 0) {
		n = read(fd, buf, 512);
		if (n != 512)
			return -1;
		left -= 512;
		if (out >= 0 && size > 0) {
			w = size > 512 ? 512 : (int)size;
			if (write(out, buf, w) != w)
				return -2;
			size -= w;
		}
	}
	return 0;
}

#ifdef SXLINUX
/*
 * Read size bytes of data as body() does, comparing them with the file
 * at path. 1: the same, 0: different (or no such file), -1: the package
 * is cut short.
 */
static char cmpbuf[512];
static int same_body(int fd, long size, const char *path)
{
	long left = (size + 511) & ~511L, rest = size;
	int f = open(path, O_RDONLY), same = f >= 0, w;
	struct stat st;

	if (same && (fstat(f, &st) < 0 || st.st_size != size))
		same = 0;
	while (left > 0) {
		if (read(fd, buf, 512) != 512) {
			if (f >= 0)
				close(f);
			return -1;
		}
		left -= 512;
		if (same && rest > 0) {
			w = rest > 512 ? 512 : (int)rest;
			if (read(f, cmpbuf, w) != w || memcmp(buf, cmpbuf, w))
				same = 0;
			rest -= w;
		}
	}
	if (f >= 0)
		close(f);
	return same;
}

/* the update's files that differ from the card's, by their place in it */
#define MAXSYS		8192
static unsigned char changed[MAXSYS / 8];
#define CHANGED(i)	(changed[(i) >> 3] & (1 << ((i) & 7)))
#endif

/* ---------- the installed list ---------- */

static void app_path(char *out, const char *pid)
{
	snprintf(out, PATHLEN, APPDIR "/%s.app", pid);
}

/* read /data/apps/<pid>.app into info */
static int read_app(const char *pid)
{
	char path[PATHLEN];
	int fd, n;

	app_path(path, pid);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return -1;
	n = read(fd, info, INFOMAX - 1);
	close(fd);
	info[n > 0 ? n : 0] = '\0';
	info_len = n > 0 ? n : 0;
	return 0;
}

static void new_path(char *out, const char *pid)
{
	snprintf(out, PATHLEN, APPDIR "/%s.new", pid);
}

/* one more line in the list of what was copied: on the card before the file */
static void note(const char *what, const char *rel)
{
	char path[PATHLEN], line[48];
	int fd;

	new_path(path, id);
	fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (fd < 0)
		return;
	snprintf(line, sizeof(line), "%s=%s\n", what, rel);
	write(fd, line, strlen(line));
	fsync(fd);
	close(fd);
}

/* delete what an installed program put on /data (info holds its .app) */
static void remove_files(const char *pid)
{
	char path[PATHLEN], line[40];
	const char *p = info, *e;
	int i, n;

	/* file= lines, then dir= lines last to first */
	ndirs = 0;
	while (*p) {
		e = strchr(p, '\n');
		if (!e)
			e = p + strlen(p);
		n = e - p;
		if (n > 0 && p[n - 1] == '\r')
			n--;
		if (n < (int)sizeof(line)) {
			memcpy(line, p, n);
			line[n] = '\0';
			if (!strncmp(line, "file=", 5) && strncmp(line + 5, "..", 2)) {
				snprintf(path, sizeof(path), DATA "/%s", line + 5);
				unlink(path);
			} else if (!strncmp(line, "dir=", 4) && ndirs < MAXDIRS)
				strcpy(dirs[ndirs++], line + 4);
		}
		p = *e ? e + 1 : e;
	}
	for (i = ndirs - 1; i >= 0; i--) {
		snprintf(path, sizeof(path), DATA "/%s", dirs[i]);
		rmdir(path);
	}
	snprintf(path, sizeof(path), LIBDIR "/%s", pid);
	rmdir(path);
	app_path(path, pid);
	unlink(path);
}

static void tell_desktop(void)
{
	char *s = getenv("SXDESK_PID");
	int pid = s ? atoi(s) : 0;

	if (pid > 1)
		kill(pid, SIGUSR1);
}

/* ---------- install ---------- */

/* takes away what an install that was cut off has left */
static void left_over(void)
{
	char path[PATHLEN];
	int fd, n;

	new_path(path, id);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return;
	n = read(fd, info, INFOMAX - 1);
	close(fd);
	info[n > 0 ? n : 0] = '\0';
	remove_files(id);
	new_path(path, id);
	unlink(path);
	printf("The last install of %s was cut off: its files are gone.\n", id);
}

static void undo_install(void)
{
	char path[PATHLEN];
	int i;

	for (i = 0; i < nfiles; i++) {
		snprintf(path, sizeof(path), DATA "/%s", files[i]);
		unlink(path);
	}
	for (i = ndirs - 1; i >= 0; i--) {
		snprintf(path, sizeof(path), DATA "/%s", dirs[i]);
		rmdir(path);
	}
	snprintf(path, sizeof(path), LIBDIR "/%s", id);
	rmdir(path);
}

/* where a package path goes on /data ("bin/x" or "lib/<id>/..."), or -1 */
static int dest(const char *name, char *rel)
{
	if (!strncmp(name, "bin/", 4) && !strchr(name + 4, '/') && name[4]) {
		strcpy(rel, name);
		return 0;
	}
	if (!strncmp(name, "lib/", 4) && name[4]) {
		if (strlen(name) + strlen(id) + 2 > 31)
			return -1;
		snprintf(rel, 32, "lib/%s/%s", id, name + 4);
		return 0;
	}
	return -1;
}

/* make the folders under lib/<id>/ that rel ("lib/<id>/a/b/x") sits in */
static void make_parents(const char *rel)
{
	char path[PATHLEN], part[32];
	const char *s = rel + 4;

	snprintf(path, sizeof(path), LIBDIR "/%s", id);
	mkdir(path, 0755);
	s = strchr(s, '/');		/* past <id> */
	while (s && (s = strchr(s + 1, '/')) != NULL) {
		memcpy(part, rel, s - rel);
		part[s - rel] = '\0';
		snprintf(path, sizeof(path), DATA "/%s", part);
		if (mkdir(path, 0755) == 0 && ndirs < MAXDIRS)
			note("dir", strcpy(dirs[ndirs++], part));
	}
}

/* ---------- system update ---------- */

static void read_line(const char *path, char *out, int max)
{
	int fd = open(path, O_RDONLY), n = 0;

	if (fd >= 0) {
		n = read(fd, out, max - 1);
		close(fd);
	}
	out[n > 0 ? n : 0] = '\0';
	out[strcspn(out, "\r\n")] = '\0';
}

/*
 * Put the new kernel (KERNEL_NEW, already written) in place of /linux.
 * Every step is a link or an unlink, so there is always a whole kernel
 * under /linux or /linux.old, and the old one is put back if a step fails.
 */
#ifdef SXLINUX
/* copy a file through a temporary one beside the copy */
static int copy_file(const char *from, const char *to)
{
	char tmp[PATHLEN];
	int in, out, n, r = 0;

	snprintf(tmp, sizeof(tmp), "%s.TMP", to);
	in = open(from, O_RDONLY);
	if (in < 0)
		return errno == ENOENT ? 0 : -1;	/* nothing to keep */
	out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out < 0) {
		close(in);
		return -1;
	}
	while ((n = read(in, buf, sizeof(buf))) > 0)
		if (write(out, buf, n) != n) {
			r = -1;
			break;
		}
	if (n < 0)
		r = -1;
	close(in);
	if (close(out) < 0)
		r = -1;
	if (r == 0 && rename(tmp, to) < 0)
		r = -1;
	if (r < 0)
		unlink(tmp);
	return r;
}

static int kernel_install(void)
{
	if (copy_file(KERNEL, KERNEL_OLD) < 0) {
		fprintf(stderr, "sxpkg: can't keep the old kernel as %s\n", KERNEL_OLD);
		return -1;
	}
	if (rename(KERNEL_NEW, KERNEL) < 0) {
		fprintf(stderr, "sxpkg: can't put the new kernel in place\n");
		return -1;
	}
	sync();
	return 0;
}
#else
static int kernel_install(void)
{
	unlink(KERNEL_OLD);
	if (link(KERNEL, KERNEL_OLD) < 0 && errno != ENOENT) {
		fprintf(stderr, "sxpkg: can't keep the old kernel as %s\n", KERNEL_OLD);
		return -1;
	}
	unlink(KERNEL);
	if (link(KERNEL_NEW, KERNEL) < 0) {
		fprintf(stderr, "sxpkg: can't put the new kernel in place\n");
		link(KERNEL_OLD, KERNEL);
		return -1;
	}
	unlink(KERNEL_NEW);
	sync();
	return 0;
}
#endif

static int sys_install(const char *file, int yes)
{
	char name[PATHLEN], path[PATHLEN], tmp[PATHLEN], ver[16], old[16], *slash;
	long size, total = 0;
	int fd, type, out, r = 0, count = 0, mode, kernel = 0;
#ifdef SXLINUX
	int idx = 0, all = 0, same;
#endif

	fd = open(file, O_RDONLY);
	if (fd < 0)
		die("can't open", file);
	/* pass 1: check the names */
	while (next_entry(fd, name, &size, &type)) {
		if (!strcmp(name, "app.txt") || type == '5' || !strcmp(name, "sys")) {
			body(fd, size, -1);
			continue;
		}
		if (strncmp(name, "sys/", 4) || strstr(name, "..") || strlen(name) > 60)
			die("a system update holds app.txt and sys/ only, not", name);
		if (type != '0' && type != '\0')
			die("only plain files can be installed, not", name);
#ifdef SXLINUX
		if (idx >= MAXSYS)
			die("too many files in", file);
		if (!strcmp(name, KERNEL_ENTRY))
			strcpy(path, KERNEL);
		else
			snprintf(path, sizeof(path), SYSROOT "%s", name + 3);
		same = same_body(fd, size, path);
		if (same < 0)
			die("the package is cut short:", file);
		all++;
		if (!same) {
			changed[idx >> 3] |= 1 << (idx & 7);
			if (!strcmp(name, KERNEL_ENTRY))
				kernel = 1;
			total += size;
			count++;
		}
		idx++;
#else
		if (!strcmp(name, KERNEL_ENTRY))
			kernel = 1;
		total += size;
		count++;
		if (body(fd, size, -1) < 0)
			die("the package is cut short:", file);
#endif
	}
#ifndef SXLINUX
	if (kernel && !running_pm())
		kernel = -1;		/* real-mode card: it keeps its kernel */
#endif
	value(info, "version", ver, sizeof(ver));
	read_line(SYS_VER, old, sizeof(old));
#ifdef SXLINUX
	printf("System update %s: %d of its %d files differ from this card's,"
	       " %ld KB\n", ver, count, all, (total + 1023) / 1024);
	printf("(system now: version %s)\n", old[0] ? old : "?");
	if (!kernel)
		printf("The kernel is the same: it stays as it is.\n");
#else
	printf("System update %s: %d file%s, %ld KB\n", ver, count,
	       count == 1 ? "" : "s", (total + 1023) / 1024);
	printf("(system now: version %s)\n", old[0] ? old : "?");
#endif
	if (kernel > 0)
		printf("It replaces the kernel too. If the power goes off while it"
		       " does, the card may not start and must be written again:"
		       " copy your files somewhere safe first.\n");
	if (!yes && !ask("Update the system?")) {
		printf("Nothing changed.\n");
		return 1;
	}

	/* pass 2: each file beside the old one, then in its place */
	lseek(fd, 0L, SEEK_SET);
#ifdef SXLINUX
	idx = 0;
#endif
	while (r == 0 && next_entry(fd, name, &size, &type)) {
		if (strncmp(name, "sys/", 4)) {
			body(fd, size, -1);
			continue;
		}
		if (kernel < 0 && !strcmp(name, KERNEL_ENTRY)) {
			body(fd, size, -1);
			continue;
		}
		snprintf(path, sizeof(path), SYSROOT "%s", name + 3);	/* "/bin/x" */
		if (type == '5') {
			mkdir(path, 0755);
			body(fd, size, -1);
			continue;
		}
#ifdef SXLINUX
		same = !CHANGED(idx);
		idx++;
		if (same) {			/* the card has it already */
			body(fd, size, -1);
			continue;
		}
#endif
		strcpy(tmp, path);
		slash = strrchr(tmp, '/');
		strcpy(slash + 1, "sxpkg.tmp");
		mode = (int)octal(hdr + 100, 8) & 0777;
		out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode ? mode : 0755);
		if (out < 0) {
			fprintf(stderr, "sxpkg: can't write %s\n", tmp);
			r = -1;
			break;
		}
		if (body(fd, size, out) < 0 || close(out) < 0) {
			fprintf(stderr, "sxpkg: can't write %s (is the disk full?)\n", path);
			unlink(tmp);
			r = -1;
			break;
		}
		chmod(tmp, mode ? mode : 0755);
		unlink(path);
		if (rename(tmp, path) < 0) {
			fprintf(stderr, "sxpkg: can't replace %s\n", path);
			r = -1;
			break;
		}
		printf("  %s\n", path);
	}
	close(fd);
	if (r < 0) {
		printf("The update stopped part way: the files above are new, the"
		       " rest are as they were.\n");
		return 1;
	}
	if (kernel > 0) {
		if (kernel_install() < 0) {
			unlink(KERNEL_NEW);
			printf("The programs are new; the kernel is the one that was"
			       " there.\n");
			return 1;
		}
		printf("  %s\n", KERNEL);
#ifdef SXLINUX
		printf("If the new kernel doesn't start, type old at the boot:"
		       " prompt to start the one before.\n");
#endif
	} else if (kernel < 0)
		printf("This card runs the real-mode kernel, which stays: write the"
		       " card again to get a new one.\n");
	fd = open(SYS_VER, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		write(fd, ver, strlen(ver));
		write(fd, "\n", 1);
		close(fd);
	}
	sync();
#ifdef SXLINUX
	if (!count) {
		printf("Every file was already as in %s: nothing was written.\n", ver);
		return 0;
	}
#endif
	printf("Updated the system to %s. Restart to use it.\n", ver);
	return 0;
}

static int install(const char *file, int yes)
{
	char name[PATHLEN], rel[40], path[PATHLEN], app[40], ver[16], old[16];
	long size, total = 0;
	int fd, type, out, r, count = 0, updating;

	fd = open(file, O_RDONLY);
	if (fd < 0)
		die("can't open", file);

	/* pass 1: read app.txt, check every name */
	info_len = 0;
	while (next_entry(fd, name, &size, &type)) {
		if (!strcmp(name, "app.txt")) {
			if (size >= INFOMAX)
				die("app.txt is too long in", file);
			if (read(fd, info, 512 * ((size + 511) / 512)) < size)
				die("can't read", file);
			info[size] = '\0';
			info_len = size;
			continue;
		}
		if (type == '5' || !strcmp(name, "bin") || !strcmp(name, "lib")) {
			body(fd, size, -1);
			continue;
		}
		if (!strncmp(name, "sys", 3) && (name[3] == '/' || !name[3])) {
			char sys[4];

			value(info, "system", sys, sizeof(sys));
			if (info_len && sys[0] == 'y') {
				close(fd);
				return sys_install(file, yes);
			}
		}
		if (type != '0' && type != '\0')
			die("only plain files can be installed, not", name);
		if (strncmp(name, "bin/", 4) && strncmp(name, "lib/", 4))
			die("a package holds app.txt, bin/ and lib/ only, not", name);
		if (!short_path(name))
			die("names must be 8.3 (up to 8 characters, a dot, up to 3):", name);
		if (strlen(name) + 10 > 31 || (!strncmp(name, "bin/", 4) && strchr(name + 4, '/')))
			die("bin/ can't have folders, and lib/ paths are 21 characters"
			    " at most:", name);
		total += size;
		if (!strncmp(name, "bin/", 4) && count < MAXFILES)
			strcpy(files[count], name);	/* checked below */
		else if (count < MAXFILES)
			files[count][0] = '\0';
		count++;
		if (body(fd, size, -1) < 0)
			die("the package is cut short:", file);
	}
	if (!info_len)
		die("no app.txt in", file);
	value(info, "id", id, sizeof(id));
	lower(id);
	if (!short_name(id, strlen(id)) || strchr(id, '.'))
		die("app.txt needs id= with up to 8 letters or digits", NULL);
	value(info, "name", app, sizeof(app));
	if (!app[0])
		strcpy(app, id);
	value(info, "version", ver, sizeof(ver));
	if (count > MAXFILES)
		die("too many files in", file);

	need_data();
	left_over();
	updating = read_app(id) == 0;
	if (updating)
		value(info, "version", old, sizeof(old));
	/* a program in /data/bin that another package (or someone) put there */
	{
		char want[40];
		int i;

		for (i = 0; i < count && i < MAXFILES; i++) {
			if (!files[i][0])
				continue;
			snprintf(path, sizeof(path), DATA "/%s", files[i]);
			snprintf(want, sizeof(want), "file=%s\n", files[i]);
			if (access(path, F_OK) == 0 && !(updating && strstr(info, want)))
				die("this would replace a program that is already there:", path);
		}
	}
	/* read_app replaced info; read app.txt again below */

	printf("%s %s%s%s: %d file%s, %ld KB, into /data\n", updating ? "Update" : "Install",
	       app, ver[0] ? " " : "", ver, count, count == 1 ? "" : "s", (total + 1023) / 1024);
	if (updating)
		printf("(installed now: version %s)\n", old[0] ? old : "?");
	if (!yes && !ask(updating ? "Update it?" : "Install it?")) {
		printf("Nothing changed.\n");
		return 1;
	}
	if (updating)
		remove_files(id);

	/* pass 2: copy the files */
	lseek(fd, 0L, SEEK_SET);
	nfiles = ndirs = 0;
	r = 0;
	while (r == 0 && next_entry(fd, name, &size, &type)) {
		if (!strcmp(name, "app.txt")) {
			if (read(fd, info, 512 * ((size + 511) / 512)) < size)
				r = -1;
			info[size] = '\0';
			info_len = size;
			continue;
		}
		if (type == '5' || dest(name, rel) < 0) {
			body(fd, size, -1);	/* folders are made as files need them */
			continue;
		}
		if (!strncmp(rel, "lib/", 4))
			make_parents(rel);
		note("file", rel);
		snprintf(path, sizeof(path), DATA "/%s", rel);
		out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
		if (out < 0) {
			fprintf(stderr, "sxpkg: can't write %s\n", path);
			r = -1;
			break;
		}
		strcpy(files[nfiles++], rel);
		if (body(fd, size, out) < 0 || close(out) < 0) {
			fprintf(stderr, "sxpkg: can't write %s (is /data full?)\n", path);
			r = -1;
		}
		printf("  %s\n", path);
	}
	close(fd);

	/* the .app: app.txt, then what we put where */
	if (r == 0) {
		int i;
		FILE *f;

		app_path(path, id);
		f = fopen(path, "w");
		if (!f)
			r = -1;
		else {
			fwrite(info, 1, info_len, f);
			if (info_len && info[info_len - 1] != '\n')
				fputc('\n', f);
			for (i = 0; i < nfiles; i++)
				fprintf(f, "file=%s\n", files[i]);
			for (i = 0; i < ndirs; i++)
				fprintf(f, "dir=%s\n", dirs[i]);
			if (fclose(f) != 0)
				r = -1;
		}
	}
	new_path(path, id);
	unlink(path);
	if (r < 0) {
		undo_install();
		app_path(path, id);
		unlink(path);
		printf("Not installed: nothing was left behind.\n");
		return 1;
	}
	tell_desktop();
	printf("%s %s. It is in the Start menu.\n", updating ? "Updated" : "Installed", app);
	return 0;
}

/* ---------- remove and list ---------- */

static int remove_app(const char *pid_in, int yes)
{
	char pid[9], app[40];

	strncpy(pid, pid_in, 8);
	pid[8] = '\0';
	lower(pid);
	if (!strcmp(pid, "system"))
		die("the system can't be removed", NULL);
	need_data();
	if (read_app(pid) < 0)
		die("nothing installed called", pid);
	value(info, "name", app, sizeof(app));
	printf("Remove %s (%s) from /data\n", app[0] ? app : pid, pid);
	if (!yes && !ask("Remove it?")) {
		printf("Nothing changed.\n");
		return 1;
	}
	remove_files(pid);
	tell_desktop();
	printf("Removed %s.\n", app[0] ? app : pid);
	return 0;
}

static int list(void)
{
	DIR *d;
	struct dirent *de;
	char pid[9], app[40], ver[16];
	int n, count = 0;

	need_data();
	d = opendir(APPDIR);
	if (!d)
		die("can't read", APPDIR);
	while ((de = readdir(d)) != NULL) {
		n = strlen(de->d_name);
		if (n < 5 || n > 12 || strcmp(de->d_name + n - 4, ".app"))
			continue;
		memcpy(pid, de->d_name, n - 4);
		pid[n - 4] = '\0';
		if (read_app(pid) < 0)
			continue;
		value(info, "name", app, sizeof(app));
		value(info, "version", ver, sizeof(ver));
		printf("%-8s  %-8s  %s\n", pid, ver, app);
		count++;
	}
	closedir(d);
	if (!count)
		printf("Nothing installed on /data yet.\n");
	return 0;
}

int main(int argc, char **argv)
{
	int yes = 0, i = 2;

	if (argc > 2 && !strcmp(argv[2], "-y")) {
		yes = 1;
		i = 3;
	}
	if (argc >= 2 && !strcmp(argv[1], "list"))
		return list();
	if (argc == i + 1 && !strcmp(argv[1], "install"))
		return install(argv[i], yes);
	if (argc == i + 1 && !strcmp(argv[1], "remove"))
		return remove_app(argv[i], yes);
	fprintf(stderr, "usage: sxpkg install [-y] FILE.tar | remove [-y] ID | list\n"
	        "Installs programs on the data partition (/data).\n");
	return 1;
}
