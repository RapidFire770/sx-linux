/*
 * sxacct.h - the account files: /etc/passwd, /etc/shadow, /etc/group and
 * the home folders. Used by sxlogin (Set Up on the first start and the
 * sign-in), sxusers (User Accounts), sxbackup and sxset (who may do what).
 *
 * Accounts are uid 1000 and up, primary group users (100), home
 * /home/NAME; an administrator is a member of the group wheel (10), which
 * sudo and the setuid programs go by.
 *
 * The home folder is /data/home/NAME when /data is there, with /home/NAME
 * a link to it (the root part is small). A card from before 2026-12-22 has
 * a FAT32 /data, which keeps no owners: rcS mounts it for uid 1000, so
 * only that user's home can be there, and any other user gets a real
 * folder in /home.
 *
 * Passwords are SHA-256 crypt with 1,000 rounds: the default 5,000 take
 * about 9 s on a 386SX/40, 1,000 about 3 s.
 *
 * The caller must be root to write, or to read SHADOW. SYSROOT puts the
 * files elsewhere for a test on a PC, and HOSTTEST leaves chown out.
 */
#ifndef SXACCT_H
#define SXACCT_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <ctype.h>
#include <crypt.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#ifndef SYSROOT
#define SYSROOT		""
#endif
#define PASSWD		SYSROOT "/etc/passwd"
#define SHADOW		SYSROOT "/etc/shadow"
#define GROUP		SYSROOT "/etc/group"
#define LAST_FILE	SYSROOT "/etc/sxlogin.last"	/* the last user name */

#define FIRST_UID	1000		/* also a FAT32 /data's owner, see rcS */
#define LAST_UID	59999
#define USERS_GID	100
#define WHEEL_GID	10
#define ACCT_LINE	1024		/* the longest line in these files */

#define ACCT_FN		static __attribute__((unused))

/* ---------- lines and fields ---------- */

/*
 * Field n (from 0) of an account file's line, into out (cut to max).
 * Returns 0 if the line has no such field.
 */
ACCT_FN int line_field(const char *l, int n, char *out, int max)
{
	int len;

	out[0] = '\0';
	while (n-- > 0) {
		l = strchr(l, ':');
		if (!l)
			return 0;
		l++;
	}
	len = strcspn(l, ":\n");
	if (len > max - 1)
		len = max - 1;
	memcpy(out, l, len);
	out[len] = '\0';
	return 1;
}

/* is this NAME's line */
ACCT_FN int line_is(const char *l, const char *name)
{
	int n = strlen(name);

	return !strncmp(l, name, n) && l[n] == ':';
}

/* field n of NAME's line in a file; 0 if there is no such line */
ACCT_FN int get_field(const char *file, const char *name, int n, char *out, int max)
{
	char buf[ACCT_LINE];
	FILE *f = fopen(file, "r");
	int found = 0;

	out[0] = '\0';
	if (!f)
		return 0;
	while (!found && fgets(buf, sizeof(buf), f))
		if (line_is(buf, name)) {
			line_field(buf, n, out, max);
			found = 1;
		}
	fclose(f);
	return found;
}

/*
 * Rewrite an account file: 'edit' gets each line (without its newline,
 * in a buffer of ACCT_LINE) and may change it in place, or empty it to
 * leave it out; 'add' (if not NULL) is put at the end. Written beside
 * and renamed, so a power cut leaves the old file or the new one.
 */
ACCT_FN int rewrite(const char *file, int mode, void (*edit)(char *line, void *arg),
		    void *arg, const char *add)
{
	char tmp[256], buf[ACCT_LINE];
	FILE *in, *out;
	int fd, err = 0;

	snprintf(tmp, sizeof(tmp), "%s+", file);
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0 || !(out = fdopen(fd, "w")))
		return -1;
#ifndef HOSTTEST
	if (fchown(fd, 0, 0) < 0)	/* a setuid program has the user's group */
		err = -1;
#endif
	fchmod(fd, mode);
	if ((in = fopen(file, "r")) != NULL) {
		while (fgets(buf, sizeof(buf) - 1, in)) {
			buf[strcspn(buf, "\n")] = '\0';
			if (buf[0] && edit)
				edit(buf, arg);
			if (buf[0])
				fprintf(out, "%s\n", buf);
		}
		if (ferror(in))
			err = -1;
		fclose(in);
	} else if (errno != ENOENT)
		err = -1;
	if (add)
		fprintf(out, "%s\n", add);
	fflush(out);
	if (ferror(out) || fsync(fd) < 0)
		err = -1;
	if (fclose(out) < 0)
		err = -1;
	if (!err && rename(tmp, file) < 0)
		err = -1;
	if (err)
		unlink(tmp);
	return err;
}

struct acct_edit {
	const char *name;	/* whose line */
	int n;			/* which field; -1: leave the line out */
	const char *val;	/* its new value */
};

static void edit_field(char *l, void *arg)
{
	struct acct_edit *e = arg;
	char out[ACCT_LINE], *p = l;
	int i;

	if (!line_is(l, e->name))
		return;
	if (e->n < 0) {
		l[0] = '\0';
		return;
	}
	for (i = 0; i < e->n && p; i++)
		if ((p = strchr(p, ':')) != NULL)
			p++;
	if (!p || strlen(l) + strlen(e->val) >= ACCT_LINE - 2)
		return;
	snprintf(out, sizeof(out), "%.*s%s%s", (int)(p - l), l, e->val, p + strcspn(p, ":"));
	strcpy(l, out);
}

/* give field n of NAME's line a new value (no ':' in it) */
ACCT_FN int set_field(const char *file, int mode, const char *name, int n, const char *val)
{
	struct acct_edit e = { name, n, val };

	return rewrite(file, mode, edit_field, &e, NULL);
}

ACCT_FN int del_line(const char *file, int mode, const char *name)
{
	struct acct_edit e = { name, -1, NULL };

	return rewrite(file, mode, edit_field, &e, NULL);
}

/* ---------- groups ---------- */

/* is NAME in a group's list of members, "ann,bob" */
ACCT_FN int in_list(const char *list, const char *name)
{
	int n = strlen(name);

	while (*list) {
		if (!strncmp(list, name, n) && (list[n] == ',' || !list[n]))
			return 1;
		list += strcspn(list, ",");
		if (*list)
			list++;
	}
	return 0;
}

struct member_edit {
	const char *group, *name;	/* group NULL: every group */
	int on;
};

static void edit_member(char *l, void *arg)
{
	struct member_edit *e = arg;
	char list[ACCT_LINE], *p, *q;
	int n;

	if ((e->group && !line_is(l, e->group)) || !line_field(l, 3, list, sizeof(list)))
		return;
	if (in_list(list, e->name) == e->on)
		return;
	p = l + strlen(l) - strlen(list);	/* where the list starts */
	n = strlen(l);
	if (e->on) {
		if (n + strlen(e->name) < ACCT_LINE - 3)
			sprintf(l + n, "%s%s", list[0] ? "," : "", e->name);
		return;
	}
	*p = '\0';
	for (q = strtok(list, ","); q; q = strtok(NULL, ","))
		if (strcmp(q, e->name))
			sprintf(p + strlen(p), "%s%s", *p ? "," : "", q);
}

/* is NAME an administrator (or root), as the files say now */
ACCT_FN int in_wheel(const char *name)
{
	char list[ACCT_LINE];

	return !strcmp(name, "root") ||
	       (get_field(GROUP, "wheel", 3, list, sizeof(list)) && in_list(list, name));
}

/* the account with this number; 0 if there is none */
ACCT_FN int uid_name(uid_t uid, char *name, int size)
{
	char buf[ACCT_LINE], s[16];
	FILE *f = fopen(PASSWD, "r");

	name[0] = '\0';
	while (f && !name[0] && fgets(buf, sizeof(buf), f))
		if (line_field(buf, 2, s, sizeof(s)) && s[0] && (uid_t)atoi(s) == uid)
			line_field(buf, 0, name, size);
	if (f)
		fclose(f);
	return name[0] != '\0';
}

/* put NAME in a group, or take it out (group NULL: out of all of them) */
ACCT_FN int set_member(const char *group, const char *name, int on)
{
	struct member_edit e = { group, name, on };

	return rewrite(GROUP, 0644, edit_member, &e, NULL);
}

/* make sure the group is there: a card from before the accounts had none */
ACCT_FN int need_group(const char *name, int gid)
{
	char line[64];

	if (get_field(GROUP, name, 0, line, sizeof(line)))
		return 0;
	snprintf(line, sizeof(line), "%s:x:%d:", name, gid);
	return rewrite(GROUP, 0644, NULL, NULL, line);
}

/* ---------- names and numbers ---------- */

ACCT_FN int valid_name(const char *s)
{
	int i;

	if (!s[0] || strlen(s) > 31 || !(islower((unsigned char)s[0]) || s[0] == '_'))
		return 0;
	for (i = 1; s[i]; i++)
		if (!islower((unsigned char)s[i]) && !isdigit((unsigned char)s[i]) &&
		    s[i] != '_' && s[i] != '-')
			return 0;
	return 1;
}

/*
 * A free number for a user or a group (field 2 of PASSWD or GROUP): one
 * more than the highest, home folders that a deleted user left counted
 * too, so nobody gets another one's files. But if no user has FIRST_UID
 * it is that one, since that user owns /data.
 */
ACCT_FN int free_id(const char *file)
{
	char buf[ACCT_LINE], s[16];
	FILE *f = fopen(file, "r");
	int id = FIRST_UID, first = 0, u, users = !strcmp(file, PASSWD);
	struct dirent *d;
	struct stat st;
	DIR *dir;

	if (!f)
		return id;
	while (fgets(buf, sizeof(buf), f))
		if (line_field(buf, 2, s, sizeof(s))) {
			u = atoi(s);
			if (u == FIRST_UID)
				first = 1;
			if (u >= id && u <= LAST_UID)
				id = u + 1;
		}
	fclose(f);
	if (!users)
		return id;
	if (!first)
		return FIRST_UID;
	for (u = 0; u < 2; u++) {
		const char *homes = u ? SYSROOT "/data/home" : SYSROOT "/home";

		if ((dir = opendir(homes)) == NULL)
			continue;
		while ((d = readdir(dir)) != NULL) {
			snprintf(buf, sizeof(buf), "%s/%s", homes, d->d_name);
			if (d->d_name[0] != '.' && lstat(buf, &st) == 0 &&
			    st.st_uid >= (uid_t)id && st.st_uid < LAST_UID)
				id = st.st_uid + 1;
		}
		closedir(dir);
	}
	return id;
}

/* ---------- passwords ---------- */

static void make_salt(char *out)
{
	static const char abc[] =
		"./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
	unsigned char r[16];
	int i, fd = open("/dev/urandom", O_RDONLY);

	if (fd < 0 || read(fd, r, sizeof(r)) != sizeof(r))
		for (i = 0; i < 16; i++)
			r[i] = (unsigned char)(rand() ^ (time(NULL) >> i));
	if (fd >= 0)
		close(fd);
	strcpy(out, "$5$rounds=1000$");
	for (i = 0; i < 16; i++)
		out[15 + i] = abc[r[i] & 63];
	strcpy(out + 31, "$");
}

/* NULL if it failed */
ACCT_FN const char *hash_pw(const char *pw)
{
	char salt[40];
	const char *h;

	make_salt(salt);
	h = crypt(pw, salt);
	return h && h[0] == '$' ? h : NULL;
}

/* is pw NAME's password; never for an account that is locked or has none */
ACCT_FN int check_pw(const char *name, const char *pw)
{
	char hash[160];
	const char *h;

	if (!get_field(SHADOW, name, 1, hash, sizeof(hash)) || hash[0] != '$')
		return 0;
	h = crypt(pw, hash);
	return h && !strcmp(h, hash);
}

/* ---------- making an account ---------- */

/* is /data a part of its own (the card's data partition) */
ACCT_FN int data_mounted(void)
{
	struct stat a, b;

	return stat(SYSROOT "/data", &a) == 0 && stat(SYSROOT "/", &b) == 0 &&
	       a.st_dev != b.st_dev;
}

/*
 * Is what st describes on a FAT disk? Not from statfs(): that also says how
 * much is free, for which the kernel first reads a FAT32 disk's whole FAT,
 * a minute or so with a big USB stick.
 */
ACCT_FN int on_fat(const struct stat *st)
{
	FILE *f = fopen("/proc/self/mountinfo", "r");
	char line[512], *p;
	unsigned ma, mi;
	int fat = 0;

	if (!f)
		return 0;
	/* "20 1 8:3 / /data rw - vfat /dev/sda3 rw": the type is after " - " */
	while (!fat && fgets(line, sizeof(line), f))
		if (sscanf(line, "%*d %*d %u:%u", &ma, &mi) == 2 &&
		    ma == major(st->st_dev) && mi == minor(st->st_dev)) {
			p = strstr(line, " - ");
			fat = p && (!strncmp(p + 3, "vfat ", 5) ||
				    !strncmp(p + 3, "msdos ", 6));
		}
	fclose(f);
	return fat;
}

/* does /data keep who owns a file (ext4)? FAT32 doesn't */
ACCT_FN int data_owners(void)
{
	struct stat s;

	return data_mounted() && stat(SYSROOT "/data", &s) == 0 && !on_fat(&s);
}

/*
 * Where the home folder of NAME really is: /home/NAME, or what the link
 * there names, if that is where make_home() puts it. -1: neither.
 */
ACCT_FN int home_path(const char *name, char *out, int size)
{
	char to[100], want[100];
	struct stat st;
	int n;

	snprintf(out, size, SYSROOT "/home/%s", name);
	n = readlink(out, to, sizeof(to) - 1);
	if (n > 0) {
		to[n] = '\0';
		snprintf(want, sizeof(want), "/data/home/%s", name);
		if (strcmp(to, want))
			return -1;
		snprintf(out, size, SYSROOT "%s", want);
	}
	return lstat(out, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
}

/* copy a desktop setting from /etc into the new home, as the user's own */
static void copy_conf(const char *home, const char *name, int uid)
{
	char path[200], from[80], buf[512];
	int in, out, n;

	snprintf(from, sizeof(from), SYSROOT "/etc/%s", name);
	if ((in = open(from, O_RDONLY)) < 0)
		return;
	snprintf(path, sizeof(path), "%s/.%s", home, name);
	out = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
	if (out >= 0) {
		while ((n = read(in, buf, sizeof(buf))) > 0)
			if (write(out, buf, n) != n)
				break;
#ifndef HOSTTEST
		if (fchown(out, uid, USERS_GID) < 0)
			;
#endif
		close(out);
	}
	close(in);
	(void)uid;
}

/*
 * The home folder, /home/NAME; dir gets where it really is. Returns -1 if it
 * can't be made, 1 if a real folder was there already (an account of that
 * name was deleted, its files kept: they still have the old number), else 0.
 */
static int home_dir(const char *name, int uid, char *dir, int size)
{
	char home[160];
	struct stat st;
	int old = 0, owners = data_owners(), there;

	mkdir(SYSROOT "/home", 0755);
	snprintf(home, sizeof(home), SYSROOT "/home/%s", name);
	there = lstat(home, &st) == 0;
	if (there && !S_ISDIR(st.st_mode)) {
		unlink(home);		/* an earlier account's link */
		there = 0;
	}
	if (!there && data_mounted() && (owners || uid == FIRST_UID)) {
		mkdir(SYSROOT "/data/home", 0755);
		snprintf(dir, size, SYSROOT "/data/home/%s", name);
		if (symlink(dir + strlen(SYSROOT), home) < 0)
			return -1;
	} else {
		snprintf(dir, size, "%s", home);
		owners = 1;
	}
	if (mkdir(dir, 0755) < 0) {
		if (errno != EEXIST)
			return -1;
		old = owners;
	}
#ifndef HOSTTEST
	if (owners && chown(dir, uid, USERS_GID) < 0)
		return -1;
#endif
	return old;
}

/* a new account's home folder, with some settings in it; as home_dir() */
static int make_home(const char *name, int uid)
{
	char dir[160];
	int old = home_dir(name, uid, dir, sizeof(dir));

	if (old < 0)
		return -1;
	/* the desktop as root has it: icons, Files' panes, word wrap */
	copy_conf(dir, "sxdesk.icons", uid);
	copy_conf(dir, "sxfiles.panes", uid);
	copy_conf(dir, "sxedit.wrap", uid);
	return old;
}

/*
 * Make the account: its lines, its place in wheel if it is an
 * administrator, and its home. full loses its ':' and ','. Returns -1
 * (errno says why) or what make_home() said; the new uid in *uidp.
 */
ACCT_FN int make_account(const char *name, char *full, const char *pw, int admin, int *uidp)
{
	char line[ACCT_LINE];
	const char *h;
	char *p;
	int uid;

	for (p = full; *p; p++)
		if (*p == ':' || *p == ',')
			*p = ' ';
	h = hash_pw(pw);
	if (!h) {
		errno = EINVAL;
		return -1;
	}
	if (need_group("users", USERS_GID) < 0 || need_group("wheel", WHEEL_GID) < 0)
		return -1;
	*uidp = uid = free_id(PASSWD);
	snprintf(line, sizeof(line), "%s:%s:%ld:0:99999:7:::", name, h,
		 (long)(time(NULL) / 86400));
	/* one left from a passwd file put back by hand would win */
	if (del_line(SHADOW, 0600, name) < 0 || rewrite(SHADOW, 0600, NULL, NULL, line) < 0)
		return -1;
	snprintf(line, sizeof(line), "%s:x:%d:%d:%s:/home/%s:/bin/sh", name, uid, USERS_GID,
		 full, name);
	if (rewrite(PASSWD, 0644, NULL, NULL, line) < 0)
		return -1;
	if (admin && set_member("wheel", name, 1) < 0)
		return -1;
	return make_home(name, uid);
}

#endif
