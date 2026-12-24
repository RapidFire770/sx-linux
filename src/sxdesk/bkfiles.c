/*
 * bkfiles.c - Backup's work with the files: which file belongs to which part
 * of a backup, writing the parts as a tar file (ustar), and putting them
 * back. See bkfiles.h.
 *
 * In the tar file a home folder is always home/NAME, wherever it is on the
 * card (/data/home/NAME, or /home/NAME without a Linux /data), and root's is
 * root. Backups made before 2026-12-24 have /data/home/NAME as it was on the
 * card, and the link /home/NAME: both are understood (place()).
 *
 * An administrator's Backup is root and goes into folders that belong to
 * other users, who could swap a folder for a link to /etc while it is at
 * work. So nothing here opens a path in one go: each folder is opened from
 * the one above it, and never through a link. A link is saved and put back
 * as what it is.
 *
 * A file is written beside the one it replaces and renamed, so a restore that
 * breaks off leaves every file whole.
 *
 * Owners: the numbers on a new card may differ from the ones in the backup,
 * so the names go into the tar file too, and a file goes back to the account
 * of that name.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include "sxacct.h"
#include "bkfiles.h"

#define TPATH		257	/* a tar header holds 155 + 1 + 100 characters */
#define KEY_NAME	"sxbackup.key"

struct bk_who bk_me;
int bk_nfiles, bk_nbad;

int bk_whoami(void)
{
	char buf[ACCT_LINE], s[16];
	FILE *f = fopen(PASSWD, "r");

	bk_me.uid = getuid();
	bk_me.name[0] = '\0';
	while (f && !bk_me.name[0] && fgets(buf, sizeof(buf), f))
		if (line_field(buf, 2, s, sizeof(s)) && s[0] && (uid_t)atoi(s) == bk_me.uid)
			line_field(buf, 0, bk_me.name, sizeof(bk_me.name));
	if (f)
		fclose(f);
	/* after a System Update the program isn't root until a restart */
	bk_me.admin = bk_me.name[0] && geteuid() == 0 && in_wheel(bk_me.name);
	if (!bk_me.admin && (setgid(getgid()) < 0 || setuid(getuid()) < 0 ||
			     geteuid() != getuid()))
		_exit(1);
	if (!bk_me.name[0])
		return -1;
	if (!strcmp(bk_me.name, "root"))
		strcpy(bk_me.home, SYSROOT "/root");
	else if (home_path(bk_me.name, bk_me.home, sizeof(bk_me.home)) < 0)
		return -1;
	return 0;
}

const char *bk_keyfile(void)
{
	static char path[200];

	if (bk_me.uid == 0)
		return SYSROOT "/etc/" KEY_NAME;
	snprintf(path, sizeof(path), "%s/." KEY_NAME, bk_me.home);
	return path;
}

/* ---------- what is what ---------- */

/* is path the folder dir or in it; where the rest starts */
static const char *under(const char *path, const char *dir)
{
	int n = strlen(dir);

	if (strncmp(path, dir, n) || (path[n] && path[n] != '/'))
		return NULL;
	return path[n] ? path + n + 1 : path + n;
}

/*
 * Files that are never saved or put back: what comes with the system (a
 * System Update brings it, and an old backup mustn't undo that), and the
 * keys to the backups on the server.
 */
static int never(const char *path)
{
	static const char *const sys[] = {
		"etc/init.d", "etc/inittab", "etc/profile", "etc/sxsys.ver",
		"etc/sx-version", "etc/mtab", "etc/" KEY_NAME, "root/." KEY_NAME,
		"data/trash", "data/store.tar", "data/lost+found",
	};
	const char *p;
	unsigned i;

	for (i = 0; i < sizeof(sys) / sizeof(sys[0]); i++)
		if (under(path, sys[i]))
			return 1;
	p = under(path, "home");
	return p && (p = strchr(p, '/')) != NULL && !strcmp(p, "/." KEY_NAME);
}

/*
 * Which part a path in the tar file belongs to; 0 for the folders above the
 * parts (which are always there), -1 for what no backup holds. base gets the
 * folder it is in ("home/NAME", "root", "etc" or "data") and *rest the path
 * from there.
 */
static int place(const char *path, char *base, const char **rest)
{
	const char *p, *s;
	int n;

	for (p = path; *p; p = s + (*s != '\0')) {	/* no "", "." or ".." */
		s = p + strcspn(p, "/");
		if (s == p || (s - p == 1 && p[0] == '.') ||
		    (s - p == 2 && p[0] == '.' && p[1] == '.') || (*s && !s[1]))
			return -1;
	}
	if ((p = under(path, "root")) != NULL) {
		strcpy(base, "root");
		*rest = p;
		return bk_me.uid == 0 ? BK_ME : BK_HOMES;
	}
	p = under(path, "home");
	if (!p)
		p = under(path, "data/home");
	if (p) {
		n = strcspn(p, "/");
		if (!n)
			return 0;
		if (n > 31)
			return -1;
		sprintf(base, "home/%.*s", n, p);
		*rest = p + n + (p[n] != '\0');
		return strcmp(base + 5, bk_me.name) ? BK_HOMES : BK_ME;
	}
	if ((p = under(path, "etc")) != NULL) {
		strcpy(base, "etc");
		*rest = p;
		return *p ? BK_ETC : 0;
	}
	if ((p = under(path, "data")) != NULL) {
		strcpy(base, "data");
		*rest = p;
		if (!*p)
			return 0;
		return under(p, "bin") || under(p, "lib") || under(p, "apps") ?
			BK_PROGS : BK_FILES;
	}
	return -1;
}

/* ---------- numbers and names of users and groups ---------- */

/* the last one looked up in PASSWD [0] and GROUP [1], by number and by name:
 * most files have the same owner */
static struct id {
	int known;
	int id;			/* -1: no such name */
	char name[33];		/* "": no such number */
} by_id[2], by_name[2];

/* the name of a number, or NULL */
static const char *id_name(int group, int id)
{
	struct id *k = &by_id[group];
	char buf[ACCT_LINE], s[16];
	FILE *f;

	if (!k->known || k->id != id) {
		k->known = 1;
		k->id = id;
		k->name[0] = '\0';
		f = fopen(group ? GROUP : PASSWD, "r");
		while (f && !k->name[0] && fgets(buf, sizeof(buf), f))
			if (line_field(buf, 2, s, sizeof(s)) && s[0] && atoi(s) == id)
				line_field(buf, 0, k->name, 32);
		if (f)
			fclose(f);
	}
	return k->name[0] ? k->name : NULL;
}

/* the number of a name, or -1 */
static int name_id(int group, const char *name)
{
	struct id *k = &by_name[group];
	char s[16];

	if (!k->known || strcmp(k->name, name)) {
		k->known = 1;
		snprintf(k->name, sizeof(k->name), "%s", name);
		k->id = get_field(group ? GROUP : PASSWD, name, 2, s, sizeof(s)) && s[0] ?
			atoi(s) : -1;
	}
	return k->id;
}

/* ---------- saving ---------- */

static int broken;			/* bk_put() or bk_get() said no */

static void put(const char *p, int n)
{
	if (!broken && bk_put(p, n) < 0)
		broken = 1;
}

static void octal(char *p, int width, unsigned long long v)
{
	p[--width] = '\0';
	while (width-- > 0) {
		p[width] = '0' + (v & 7);
		v >>= 3;
	}
}

/* a header for path; link: a link to there. -1: the path is too long */
static int put_header(const char *path, const struct stat *st, const char *link)
{
	char h[512];
	const char *s;
	unsigned sum = 0;
	int len = strlen(path), dir = S_ISDIR(st->st_mode), i, cut = 0;

	memset(h, 0, sizeof(h));
	if (len + dir > 99) {		/* the start goes in the prefix field */
		for (i = len - 1; i > 0; i--)
			if (path[i] == '/' && len + dir - i - 1 <= 99 && i <= 155) {
				cut = i;
				break;
			}
		if (!cut)
			return -1;
		memcpy(h + 345, path, cut);
		path += cut + 1;
	}
	snprintf(h, 100, "%s%s", path, dir ? "/" : "");
	octal(h + 100, 8, st->st_mode & 07777);
	octal(h + 108, 8, st->st_uid);
	octal(h + 116, 8, st->st_gid);
	octal(h + 124, 12, dir || link ? 0 : st->st_size);
	octal(h + 136, 12, st->st_mtime);
	h[156] = dir ? '5' : link ? '2' : '0';
	if (link)
		strncpy(h + 157, link, 100);
	memcpy(h + 257, "ustar", 6);
	memcpy(h + 263, "00", 2);
	if ((s = id_name(0, st->st_uid)) != NULL)
		strcpy(h + 265, s);
	if ((s = id_name(1, st->st_gid)) != NULL)
		strcpy(h + 297, s);
	memset(h + 148, ' ', 8);
	for (i = 0; i < 512; i++)
		sum += (unsigned char)h[i];
	octal(h + 148, 7, sum);
	put(h, 512);
	return 0;
}

static char tp[TPATH + 256];		/* the path in the tar file, while saving */

static void save_file(int at, const char *name)
{
	static char buf[8192];
	struct stat st;
	long long left;
	int fd, n, want;

	/* O_NONBLOCK: it may have become a pipe by now */
	fd = openat(at, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0 || fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) ||
	    put_header(tp, &st, NULL) < 0) {
		if (fd >= 0)
			close(fd);
		bk_nbad++;
		return;
	}
	for (left = st.st_size; left > 0 && !broken; left -= n) {
		want = left < (int)sizeof(buf) ? (int)left : (int)sizeof(buf);
		n = read(fd, buf, want);
		if (n <= 0) {		/* shorter than it said: fill with zeros */
			memset(buf, 0, want);
			n = want;
		}
		put(buf, n);
	}
	close(fd);
	n = (int)(st.st_size & 511);
	if (n) {
		memset(buf, 0, 512);
		put(buf, 512 - n);
	}
	bk_nfiles++;
}

/* save name, which is in the open folder at and whose path is in tp, with
 * everything in it */
static void save(int at, const char *name)
{
	struct stat st;
	struct dirent *e;
	char to[101];
	DIR *d;
	int fd, n, len = strlen(tp);

	if (broken || never(tp))
		return;
	if (len >= TPATH || fstatat(at, name, &st, AT_SYMLINK_NOFOLLOW) < 0) {
		bk_nbad++;
		return;
	}
	if (S_ISREG(st.st_mode)) {
		save_file(at, name);
		return;
	}
	if (S_ISLNK(st.st_mode)) {
		n = readlinkat(at, name, to, sizeof(to));
		if (n > 0 && n < (int)sizeof(to)) {
			to[n] = '\0';
			if (put_header(tp, &st, to) == 0) {
				bk_nfiles++;
				return;
			}
		}
		bk_nbad++;
		return;
	}
	if (!S_ISDIR(st.st_mode))
		return;			/* a socket, a pipe, a device: not needed */
	fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	d = fd >= 0 ? fdopendir(fd) : NULL;
	if (!d || put_header(tp, &st, NULL) < 0) {
		if (d)
			closedir(d);
		else if (fd >= 0)
			close(fd);
		bk_nbad++;
		return;
	}
	while (!broken && (e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		sprintf(tp + len, "/%s", e->d_name);
		save(dirfd(d), e->d_name);
		tp[len] = '\0';
	}
	closedir(d);
}

static void save_as(const char *path, const char *name)
{
	strcpy(tp, name);
	save(AT_FDCWD, path);
}

/* everybody's home folder but this user's own */
static void save_homes(void)
{
	struct dirent *e;
	struct stat st;
	char path[300], tar[300];
	DIR *d;

	if (bk_me.uid != 0)
		save_as(SYSROOT "/root", "root");
	d = opendir(SYSROOT "/home");
	while (d && (e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.' || !strcmp(e->d_name, bk_me.name))
			continue;
		if (strlen(e->d_name) > 31 || home_path(e->d_name, path, sizeof(path)) < 0) {
			bk_nbad++;
			continue;
		}
		sprintf(tar, "home/%s", e->d_name);
		save_as(path, tar);
	}
	if (d)
		closedir(d);
	/* a deleted account's files, which no longer have a link in /home */
	d = opendir(SYSROOT "/data/home");
	while (d && (e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.' || strlen(e->d_name) > 31 ||
		    !strcmp(e->d_name, "lost+found"))
			continue;
		snprintf(path, sizeof(path), SYSROOT "/home/%s", e->d_name);
		if (lstat(path, &st) == 0)
			continue;
		snprintf(path, sizeof(path), SYSROOT "/data/home/%s", e->d_name);
		sprintf(tar, "home/%s", e->d_name);
		save_as(path, tar);
	}
	if (d)
		closedir(d);
}

/* the parts of /data that are wanted, but not the home folders */
static void save_data(int parts)
{
	struct dirent *e;
	char base[40];
	const char *rest;
	int part;
	DIR *d = opendir(SYSROOT "/data");

	while (d && !broken && (e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") ||
		    !strcmp(e->d_name, "home"))
			continue;
		snprintf(tp, sizeof(tp), "data/%s", e->d_name);
		part = place(tp, base, &rest);
		if (part > 0 && (part & parts))
			save(dirfd(d), e->d_name);
	}
	if (d)
		closedir(d);
}

int bk_save(int parts)
{
	static const char zero[512];
	char tar[40];

	bk_nfiles = bk_nbad = broken = 0;
	if (parts & BK_ETC)		/* first: it says who the owners are */
		save_as(SYSROOT "/etc", "etc");
	if (parts & BK_ME) {
		if (bk_me.uid == 0)
			strcpy(tar, "root");
		else
			sprintf(tar, "home/%s", bk_me.name);
		save_as(bk_me.home, tar);
	}
	if (parts & BK_HOMES)
		save_homes();
	if (parts & (BK_PROGS | BK_FILES))
		save_data(parts);
	put(zero, 512);			/* the end of a tar file: two zero blocks */
	put(zero, 512);
	return broken ? -1 : 0;
}

/* ---------- putting back ---------- */

static struct {
	char base[40];			/* the folder base_fd is, see place() */
	int fd;				/* -1: it can't be opened or made */
	int uid;			/* a home: its account's number now, or -1 */
	int old;			/* and the one it had in the backup */
	char dir[TPATH];		/* the folder in it that dfd is */
	int dfd;
} cur;

static int get(char *p, int n)
{
	if (!broken && bk_get(p, n) < 0)
		broken = 1;
	return broken ? -1 : 0;
}

/* go past what is left of an entry */
static void skip(long long n)
{
	char buf[512];

	for (n = (n + 511) & ~511LL; n > 0 && get(buf, 512) == 0; n -= 512)
		;
}

static unsigned long long unoctal(const char *p, int n)
{
	unsigned long long v = 0;
	int i = 0;

	while (i < n && p[i] == ' ')
		i++;
	for (; i < n && p[i] >= '0' && p[i] <= '7'; i++)
		v = (v << 3) | (p[i] - '0');
	return v;
}

/* a header's text field, which has no zero at its end when it is full */
static char *text_field(const char *h, int at, int max, char *out)
{
	memcpy(out, h + at, max);
	out[max] = '\0';
	return out;
}

/*
 * The number a file's owner (or group) has here now: its name's in the
 * backup, if there is such an account. Without one it keeps its number if
 * that is nobody else's, else it is root's. Backups made before 2026-12-24
 * say "root" for every file: there the number of a home's owner tells.
 */
static int new_id(const char *h, int group)
{
	int id = (int)unoctal(h + (group ? 116 : 108), 8), now;
	char name[33];

	if (!id)
		return 0;
	text_field(h, group ? 297 : 265, 32, name);
	if (!strcmp(name, "root"))
		return !group && cur.uid >= 0 && id == cur.old ? cur.uid : id;
	now = name[0] ? name_id(group, name) : -1;
	if (now >= 0)
		return now;
	return id_name(group, id) ? 0 : id;
}

/* the owner a new file or folder gets; a user's own Backup can't choose */
static void own(int at, const char *name, const char *h, int part)
{
	int uid = 0, gid = 0;

	if (!bk_me.admin)
		return;
	if (part != BK_PROGS) {		/* everybody runs those: always root's */
		uid = new_id(h, 0);
		gid = new_id(h, 1);
	}
#ifndef HOSTTEST
	if (fchownat(at, name, uid, gid, AT_SYMLINK_NOFOLLOW) < 0)
		;			/* FAT: every file is the mount's */
#endif
}

static void drop_dir(void)
{
	if (cur.dfd >= 0 && cur.dfd != cur.fd)
		close(cur.dfd);
	cur.dfd = -1;
}

static void drop_base(void)
{
	drop_dir();
	if (cur.fd >= 0)
		close(cur.fd);
	cur.fd = -1;
	cur.base[0] = '\0';
}

/* open the folder base; a home that isn't there is made */
static int open_base(const char *base, const char *h)
{
	char dir[200];
	const char *user = under(base, "home");

	if (!strcmp(base, cur.base))
		return cur.fd;
	drop_base();
	strcpy(cur.base, base);
	cur.uid = cur.old = -1;
	if (user) {
		cur.uid = name_id(0, user);
		/* the home's own entry comes first, whatever program made it */
		cur.old = (int)unoctal(h + 108, 8);
		if (home_path(user, dir, sizeof(dir)) < 0 &&
		    (!bk_me.admin || home_dir(user, cur.uid >= 0 ? cur.uid : new_id(h, 0),
					      dir, sizeof(dir)) < 0))
			return -1;
	} else
		snprintf(dir, sizeof(dir), SYSROOT "/%s", base);
	cur.fd = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	return cur.fd;
}

/* the folder path (from the base) is in, opened, or made if it's missing */
static int open_dir(const char *path, const char *h, int part)
{
	const char *p, *s, *end = strrchr(path, '/');
	char name[TPATH];
	int fd, next, n = end ? (int)(end - path) : 0;

	if (cur.dfd >= 0 && (int)strlen(cur.dir) == n && !strncmp(cur.dir, path, n))
		return cur.dfd;
	drop_dir();
	fd = cur.fd;
	for (p = path; end && p < end; p = s + 1) {
		s = p + strcspn(p, "/");
		sprintf(name, "%.*s", (int)(s - p), p);
		if (mkdirat(fd, name, 0755) == 0)
			own(fd, name, h, part);
		next = openat(fd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (fd != cur.fd)
			close(fd);
		if (next < 0)
			return -1;
		fd = next;
	}
	sprintf(cur.dir, "%.*s", n, path);
	cur.dfd = fd;
	return fd;
}

/* put a file's contents beside it, then in its place */
static void restore_file(int at, const char *name, const char *h, int part)
{
	static char buf[8192];
	static const char tmp[] = ".sxbackup.new";
	long long size = (long long)unoctal(h + 124, 12), left = size;
	struct timespec tv[2];
	int fd = -1, n, whole;

	if (at >= 0) {
		unlinkat(at, tmp, 0);
		fd = openat(at, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	}
	while (left > 0) {
		n = left < (int)sizeof(buf) ? (int)left : (int)sizeof(buf);
		whole = (n + 511) & ~511;	/* in whole blocks */
		if (get(buf, whole) < 0)
			break;
		if (fd >= 0 && write(fd, buf, n) != n) {
			close(fd);		/* the card is full */
			unlinkat(at, tmp, 0);
			fd = -1;
		}
		left -= n;
	}
	if (fd < 0) {
		bk_nbad++;
		return;
	}
	own(at, tmp, h, part);
	fchmod(fd, unoctal(h + 100, 8) & (part == BK_PROGS ? 0755 : 0777));
	/* keep the date the file had when it was backed up */
	tv[0].tv_sec = tv[1].tv_sec = (time_t)unoctal(h + 136, 12);
	tv[0].tv_nsec = tv[1].tv_nsec = 0;
	futimens(fd, tv);
	if (close(fd) < 0 || broken || renameat(at, tmp, at, name) < 0) {
		unlinkat(at, tmp, 0);
		bk_nbad++;
		return;
	}
	bk_nfiles++;
}

/* one entry that is wanted; rest is its path from the base */
static void restore_entry(const char *base, const char *rest, const char *h, int part)
{
	const char *name = strrchr(rest, '/');
	int at, mode = (int)unoctal(h + 100, 8), type = h[156];
	char to[101];

	name = name ? name + 1 : rest;
	if (!*rest) {
		/* a home folder itself; before 2026-12-24 also its link */
		if (type == '5' && open_base(base, h) >= 0)
			fchmod(cur.fd, (mode & 0777) | 0700);
		skip((long long)unoctal(h + 124, 12));
		return;
	}
	at = open_base(base, h) < 0 ? -1 : open_dir(rest, h, part);
	switch (type) {
	case '0':
	case '\0':
		restore_file(at, name, h, part);
		return;
	case '5':
		/* one that is there stays as it is */
		if (at < 0 || mkdirat(at, name, 0700) < 0) {
			if (at < 0 || errno != EEXIST)
				bk_nbad++;
			return;
		}
		own(at, name, h, part);
		/* a user's own Backup must be able to fill it */
		mode |= bk_me.admin ? 0 : 0700;
		fchmodat(at, name, mode & (part == BK_PROGS ? 0755 : 01777), 0);
		return;
	case '2':
		text_field(h, 157, 100, to);
		if (at >= 0)
			unlinkat(at, name, 0);
		if (at < 0 || symlinkat(to, at, name) < 0) {
			bk_nbad++;
			return;
		}
		own(at, name, h, part);
		bk_nfiles++;
		return;
	}
	skip((long long)unoctal(h + 124, 12));
}

/*
 * The accounts in the backup may have other numbers than the ones here had.
 * What is on the card already then moves to the new numbers, or it would be
 * somebody else's: remember the old ones, put the file with the accounts (or
 * the groups) back, and look at every file of the users.
 */
#define MAXID		64
#define MOVED		100000		/* added to a number that is done */

static struct {
	char name[32];
	int id, now;
} ids[MAXID];
static int nids;

static void old_ids(int group)
{
	char buf[ACCT_LINE], s[16];
	FILE *f = fopen(group ? GROUP : PASSWD, "r");

	nids = 0;
	while (f && nids < MAXID && fgets(buf, sizeof(buf), f)) {
		line_field(buf, 2, s, sizeof(s));
		ids[nids].id = atoi(s);
		line_field(buf, 0, ids[nids].name, sizeof(ids[0].name));
		if (ids[nids].id >= FIRST_UID && ids[nids].id <= LAST_UID)
			nids++;
	}
	if (f)
		fclose(f);
}

/* pass 0: from the old number to the new one + MOVED, 1: take that off. In
 * two passes, a file that has two names isn't moved twice */
static void renumber(int at, const char *name, int group, int pass)
{
	struct stat st;
	struct dirent *e;
	DIR *d;
	int i, id, now, fd;

	if (fstatat(at, name, &st, AT_SYMLINK_NOFOLLOW) < 0)
		return;
	now = id = group ? st.st_gid : st.st_uid;
	if (pass)
		now = id >= MOVED ? id - MOVED : id;
	else
		for (i = 0; i < nids; i++)
			if (ids[i].id == id)
				now = ids[i].now + MOVED;
#ifndef HOSTTEST
	if (now != id && fchownat(at, name, group ? -1 : now, group ? now : -1,
				  AT_SYMLINK_NOFOLLOW) < 0)
		return;			/* FAT: every file is the mount's */
#endif
	if (!S_ISDIR(st.st_mode))
		return;
	fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	d = fd >= 0 ? fdopendir(fd) : NULL;
	while (d && (e = readdir(d)) != NULL)
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
			renumber(dirfd(d), e->d_name, group, pass);
	if (d)
		closedir(d);
}

static void new_ids(int group)
{
	static const char *const top[] = {
		SYSROOT "/home", SYSROOT "/data", SYSROOT "/trash", NULL
	};
	int i, pass, changed = 0;

	for (i = 0; i < nids; i++) {
		ids[i].now = name_id(group, ids[i].name);
		if (ids[i].now < 0)	/* no such account any more */
			ids[i].now = id_name(group, ids[i].id) ? 0 : ids[i].id;
		changed |= ids[i].now != ids[i].id;
	}
	for (pass = 0; changed && pass < 2; pass++)
		for (i = 0; top[i]; i++)
			renumber(AT_FDCWD, top[i], group, pass);
}

int bk_restore(int parts)
{
	char h[512], path[TPATH], name[101], base[40];
	const char *rest;
	int n, part, group;

	bk_nfiles = bk_nbad = broken = 0;
	cur.fd = cur.dfd = -1;
	cur.base[0] = '\0';
	while (get(h, 512) == 0 && h[0]) {	/* a zero block is the end */
		text_field(h, 0, 100, name);
		if (h[345] && !memcmp(h + 257, "ustar", 5)) {
			text_field(h, 345, 155, path);
			strcat(path, "/");
			strcat(path, name);
		} else
			strcpy(path, name);
		n = strlen(path);
		if (n && path[n - 1] == '/')
			path[n - 1] = '\0';
		part = place(path, base, &rest);
		if (part < 0)
			bk_nbad++;
		if (part <= 0 || !(part & parts) || (part != BK_ME && !bk_me.admin) ||
		    never(path)) {
			skip((long long)unoctal(h + 124, 12));
			continue;
		}
		group = !strcmp(rest, "group");
		if (part != BK_ETC || (!group && strcmp(rest, "passwd"))) {
			restore_entry(base, rest, h, part);
			continue;
		}
		old_ids(group);			/* who is who changes here */
		restore_entry(base, rest, h, part);
		by_id[group].known = by_name[group].known = 0;
		new_ids(group);
	}
	drop_base();
	return broken ? -1 : 0;
}
