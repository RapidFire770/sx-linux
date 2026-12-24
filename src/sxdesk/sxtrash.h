/*
 * sxtrash.h - where the Trash is: shared by Files, which fills and empties
 * it, the desktop, whose icon shows whether anything is in it, and User
 * Accounts, which takes it away with an account.
 *
 * Deleting is only a rename, so each disk has its own Trash: /trash on the
 * root disk, /data/trash on the data partition. On SX-Linux every user has
 * a folder in both, "u1000" with their uid, which only they can look into:
 * the shared folder is sticky (1777), so nobody could take out what
 * somebody else owns, or remove the folder itself. In it an item is kept
 * under a number ("17"), and "17.inf" holds the path it came from.
 *
 * Include it after <stdio.h>, <string.h>, <dirent.h> and <sys/stat.h>.
 */
#ifndef SXTRASH_H
#define SXTRASH_H

#include <stdlib.h>
#include <unistd.h>

#ifndef SYSROOT
#define SYSROOT ""
#endif

#define TRASH_LEN	40		/* room for a trash folder's path */

static const char *const trash_dirs[2] = { SYSROOT "/trash", SYSROOT "/data/trash" };

/* disk k's trash folder of the user uid */
static void trash_path(char *out, int k, unsigned uid)
{
#ifdef SXLINUX
	snprintf(out, TRASH_LEN + sizeof(SYSROOT), "%s/u%u", trash_dirs[k], uid);
#else
	(void)uid;
	strcpy(out, trash_dirs[k]);
#endif
}

#ifdef SXLINUX
/* the highest number of an item in a trash folder */
static int trash_last(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *de;
	int n, max = 0;

	if (!d)
		return 0;
	while ((de = readdir(d)) != NULL)
		if ((n = atoi(de->d_name)) > max)
			max = n;
	closedir(d);
	return max;
}

/*
 * Make this user's folder on disk k and check it: anybody may make one in
 * the shared folder, and what is deleted mustn't end up in somebody else's.
 * (FAT has no owners: there everything belongs to one user.) 0 if it is
 * there and theirs.
 */
static int trash_make(char *out, int k)
{
	struct stat st, up;

	trash_path(out, k, getuid());
	if (lstat(out, &st) < 0) {
		if (stat(trash_dirs[k], &up) < 0 && mkdir(trash_dirs[k], 01777) == 0)
			chmod(trash_dirs[k], 01777);	/* whatever the umask */
		if (mkdir(out, 0700) < 0 || lstat(out, &st) < 0)
			return -1;
	}
	if (!S_ISDIR(st.st_mode) || stat(trash_dirs[k], &up) < 0)
		return -1;
	return st.st_uid == getuid() || st.st_uid == up.st_uid ? 0 : -1;
}

/*
 * Before each user had a folder, everybody's items were in the shared one:
 * this user's move over.
 */
static void trash_adopt(void)
{
	char mine[TRASH_LEN + sizeof(SYSROOT)], from[400], to[400];
	struct dirent *de;
	struct stat st;
	const char *dot;
	DIR *d;
	int k, n, last;

	for (k = 0; k < 2; k++) {
		if (!(d = opendir(trash_dirs[k])))
			continue;
		last = -1;
		while ((de = readdir(d)) != NULL) {
			n = atoi(de->d_name);
			dot = strrchr(de->d_name, '.');
			if (n <= 0 || !dot || strcmp(dot, ".inf"))
				continue;
			snprintf(from, sizeof(from), "%s/%d", trash_dirs[k], n);
			if (lstat(from, &st) < 0 || st.st_uid != getuid())
				continue;
			if (last < 0) {
				if (trash_make(mine, k) < 0)
					break;
				last = trash_last(mine);
			}
			snprintf(to, sizeof(to), "%s/%d", mine, ++last);
			if (rename(from, to) < 0)
				continue;
			strcat(from, ".inf");
			strcat(to, ".inf");
			rename(from, to);
		}
		closedir(d);
	}
}
#endif

/* is anything in this user's Trash */
static int trash_has_items(void)
{
	char dir[TRASH_LEN + sizeof(SYSROOT)];
	struct dirent *de;
	DIR *d;
	int k, found = 0;

	for (k = 0; k < 2 && !found; k++) {
		trash_path(dir, k, getuid());
		d = opendir(dir);
		if (!d)
			continue;
		while (!found && (de = readdir(d)) != NULL)
			found = strcmp(de->d_name, ".") && strcmp(de->d_name, "..");
		closedir(d);
	}
	return found;
}

#endif
