/*
 * bkfiles.h - what a backup holds: the parts it can have, saving them as a
 * tar file and putting them back (bkfiles.c). sxbackup.c is the window, and
 * brings the tar file to the server or the USB stick and back.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef BKFILES_H
#define BKFILES_H

#include <sys/types.h>

/* the parts, and the letters for them in a backup's name */
#define BK_ME		1	/* the user's own home folder, settings in it too */
#define BK_HOMES	2	/* the other users' home folders, and root's */
#define BK_ETC		4	/* /etc: the laptop's settings and the accounts */
#define BK_PROGS	8	/* programs from the Store: /data/bin, lib, apps */
#define BK_FILES	16	/* the rest of /data, such as music */
#define BK_ALL		31
#define BK_N		5
#define BK_LETTERS	"hospf"

/* who runs the program */
struct bk_who {
	uid_t uid;
	char name[32];
	char home[160];		/* where the home folder really is */
	int admin;		/* may save and restore every part */
};
extern struct bk_who bk_me;

/*
 * Fill bk_me, and give up root for good if this user isn't an administrator:
 * from then on the kernel says what they may read and write. -1: the user
 * has no account or no home folder.
 */
int bk_whoami(void);

/* where the server's password for this user's backups is kept (never saved) */
const char *bk_keyfile(void);

extern int bk_nfiles;		/* files saved or put back so far */
extern int bk_nbad;		/* ... and those that couldn't be */

/* the tar file goes out through bk_put(); -1: it said no */
int bk_save(int parts);

/* it comes in through bk_get(); -1: it broke off */
int bk_restore(int parts);

/* the program's: write or read n bytes, 0 when all of them went */
int bk_put(const char *p, int n);
int bk_get(char *p, int n);

#endif
