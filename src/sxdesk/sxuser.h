/*
 * sxuser.h - where a user's own desktop settings are kept.
 *
 * On SX-ELKS everything ran as root and kept its settings in /etc. On
 * SX-Linux the desktop runs as the user who signed in (sxlogin), who
 * can't write /etc: the settings that belong to one person (the desktop
 * icons, Files' panes and home folder) are $HOME/.NAME for a user and
 * stay /etc/NAME for root. The settings of the whole computer (colours,
 * wallpaper, time zone, mouse) stay in /etc and only Settings, which runs
 * as root, writes them. sxlogin copies root's into the first user's
 * home, so a card that had no accounts keeps its desktop.
 *
 *   fd = open(user_file("sxdesk.icons"), O_RDONLY);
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

#endif
