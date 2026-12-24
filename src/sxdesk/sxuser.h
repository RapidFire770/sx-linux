/*
 * sxuser.h - where a user's own desktop settings are kept.
 *
 * On SX-ELKS everything ran as root and kept its settings in /etc. On
 * SX-Linux the desktop runs as the user who signed in (sxlogin), who
 * can't write /etc: the settings that belong to one person (the desktop
 * icons, Files' panes and home folder, the wallpaper and colours, the
 * Terminal's look, the sounds) are $HOME/.NAME for a user and stay
 * /etc/NAME for root. The settings of the whole computer (time zone,
 * mouse, network) stay in /etc and only Settings writes them, as root.
 * sxlogin copies root's into the first user's home, so a card that had no
 * accounts keeps its desktop.
 *
 *   fd = open(user_file("sxdesk.icons"), O_RDONLY);
 *
 * pref_file() is the file to read a setting of Settings from: as long as
 * a user hasn't chosen anything, root's counts for them. So a new user
 * starts with the look of the laptop, which root can set, and the users of
 * a card from before 2026-12-24, when these were for everybody, keep
 * theirs.
 */
#ifndef SXUSER_H
#define SXUSER_H

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static const char *user_file(const char *name)
{
	static char path[4][200];
	static int k;
	const char *home = getenv("HOME");
	char *p = path[k++ & 3];	/* a few may be in use at once */

#ifdef SXLINUX
	if (getuid() != 0 && home && home[0] == '/')
		snprintf(p, sizeof(path[0]), "%s/.%s", home, name);
	else
#endif
		snprintf(p, sizeof(path[0]), "/etc/%s", name);
	(void)home;
	return p;
}

static __attribute__((unused)) const char *pref_file(const char *name)
{
	const char *p = user_file(name);
	static char path[4][64];
	static int k;

	if (access(p, F_OK) == 0)
		return p;
	k = (k + 1) & 3;
	snprintf(path[k], sizeof(path[0]), "/etc/%s", name);
	return path[k];
}

#endif
