/*
 * sudo - run a command as root, for the members of the group wheel.
 *
 *   sudo COMMAND [ARGS]   run it as root
 *   sudo -s               a root shell
 *   sudo -i               a root login shell, in /root
 *   sudo -k               forget the password now
 *   sudo -n ...           never ask: fail if a password would be needed
 *
 * BusyBox has no sudo, and SX-Linux's first user (made by sxlogin) should
 * be able to do what root does with their own password, as on most Linux
 * systems. This one is small on purpose: one rule (the group wheel may
 * run anything), asked for the user's own password from the terminal,
 * which is then good for 5 minutes in that terminal's session (a time
 * stamp file in /run/sudo, which is RAM). It is installed setuid root (rcS sets
 * mode 4755 at every start).
 *
 * The command gets a clean environment: TERM, TZ, the display server's
 * socket and the terminal's size are kept; PATH is the system's, HOME is
 * /root, and SUDO_USER says who asked. Every use and every wrong password
 * goes to the system log.
 *
 * On a PC (-DSYSROOT=...) it reads SYSROOT/etc/shadow and runs the
 * command as you, for testing.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <termios.h>
#include <pwd.h>
#include <grp.h>
#include <syslog.h>
#include <crypt.h>
#include <sys/stat.h>

#ifndef SYSROOT
#define SYSROOT		""
#endif
#define SHADOW		SYSROOT "/etc/shadow"
#define STAMP_DIR	"/run/sudo"
#define STAMP_SECS	300		/* the password is good for 5 minutes */
#define TRIES		3
#define WHEEL		"wheel"
#define SAFE_PATH	"/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin:/data/bin"

static const char *me;		/* the user's name */

static void die(const char *msg)
{
	fprintf(stderr, "sudo: %s\n", msg);
	exit(1);
}

/* is the user in the group wheel (as a supplementary group or by name) */
static int in_wheel(struct passwd *pw)
{
	struct group *g = getgrnam(WHEEL);
	gid_t list[64];
	int n, i;
	char **m;

	if (!g)
		return 0;
	if (pw->pw_gid == g->gr_gid)
		return 1;
	for (m = g->gr_mem; m && *m; m++)
		if (!strcmp(*m, pw->pw_name))
			return 1;
	n = getgroups(64, list);
	for (i = 0; i < n; i++)
		if (list[i] == g->gr_gid)
			return 1;
	return 0;
}

/* the user's password hash from the shadow file */
static int get_hash(const char *name, char *out, int max)
{
	char buf[512], *p, *q;
	FILE *f = fopen(SHADOW, "r");
	int len = strlen(name), found = 0;

	if (!f)
		return 0;
	while (fgets(buf, sizeof(buf), f))
		if (!strncmp(buf, name, len) && buf[len] == ':') {
			p = buf + len + 1;
			q = p + strcspn(p, ":\n");
			*q = '\0';
			snprintf(out, max, "%s", p);
			found = 1;
			break;
		}
	fclose(f);
	memset(buf, 0, sizeof(buf));
	return found;
}

/* the time stamp for this user on this terminal */
static void stamp_path(char *out, int max, uid_t uid)
{
	struct stat st;
	long dev = 0;

	if (fstat(0, &st) == 0 && isatty(0))
		dev = (long)st.st_rdev;
	/* and the login session: a new terminal can get an old one's number */
	snprintf(out, max, STAMP_DIR "/%u-%lx-%d", (unsigned)uid, dev, (int)getsid(0));
}

static int stamp_fresh(const char *path)
{
	struct stat st;
	time_t now = time(NULL);

	if (lstat(path, &st) < 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid())
		return 0;
	return st.st_mtime <= now && now - st.st_mtime < STAMP_SECS;
}

static void stamp_set(const char *path)
{
	int fd;

	mkdir(STAMP_DIR, 0700);
	unlink(path);
	fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
	if (fd >= 0)
		close(fd);
}

/* read a password from the terminal without showing it */
static int ask(char *buf, int max)
{
	struct termios t, old;
	int fd = open("/dev/tty", O_RDWR | O_NOCTTY), n = 0, ok;
	char c;

	if (fd < 0)
		return -1;
	dprintf(fd, "[sudo] password for %s: ", me);
	ok = tcgetattr(fd, &old) == 0;
	if (ok) {
		t = old;
		t.c_lflag &= ~(ECHO | ECHONL);
		t.c_lflag |= ICANON;
		tcsetattr(fd, TCSAFLUSH, &t);
	}
	while (read(fd, &c, 1) == 1 && c != '\n' && c != '\r')
		if (n < max - 1)
			buf[n++] = c;
	buf[n] = '\0';
	if (ok)
		tcsetattr(fd, TCSAFLUSH, &old);
	dprintf(fd, "\n");
	close(fd);
	return n;
}

static void usage(void)
{
	fprintf(stderr, "usage: sudo [-n] COMMAND [ARGS]\n"
		"       sudo -s       a root shell\n"
		"       sudo -i       a root login shell\n"
		"       sudo -k       forget the password\n");
	exit(1);
}

int main(int argc, char **argv)
{
	struct passwd *pw, *rpw;
	char hash[256], pass[128], stamp[80], cmdline[256], uid_s[16], gid_s[16];
	const char *keep[] = { "TERM", "TZ", "SXWIN_SOCKET", "COLUMNS", "LINES",
			       "LANG", "SXDESK_PID", NULL };
	char *kept[8];
	const char *h;
	int i, k, shell = 0, login = 0, never = 0, ok = 0;
	uid_t uid = getuid();

	openlog("sudo", 0, LOG_AUTHPRIV);
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "--")) {
			i++;
			break;
		}
		for (k = 1; argv[i][k]; k++)
			switch (argv[i][k]) {
			case 's': shell = 1; break;
			case 'i': shell = login = 1; break;
			case 'n': never = 1; break;
			case 'k':
				stamp_path(stamp, sizeof(stamp), uid);
				unlink(stamp);
				if (i + 1 >= argc)
					return 0;
				break;
			default: usage();
			}
	}
	if (i >= argc && !shell)
		usage();

	pw = getpwuid(uid);
	if (!pw)
		die("you are not in the user list (/etc/passwd)");
	me = pw->pw_name;
	snprintf(cmdline, sizeof(cmdline), "%s", shell ? (login ? "-i" : "-s") : "");
	for (k = i; k < argc; k++)
		snprintf(cmdline + strlen(cmdline), sizeof(cmdline) - strlen(cmdline),
			 "%s%s", cmdline[0] ? " " : "", argv[k]);

	if (uid != 0) {
		if (!in_wheel(pw)) {
			syslog(LOG_WARNING, "%s may not use sudo: %s", me, cmdline);
			die("you are not an administrator (the group wheel)");
		}
		stamp_path(stamp, sizeof(stamp), uid);
		if (stamp_fresh(stamp))
			ok = 1;
		else if (never)
			die("a password is needed");
		else if (!get_hash(me, hash, sizeof(hash)) || hash[0] != '$')
			die("your account has no password: set one first (as root, passwd)");
		for (k = 0; !ok && k < TRIES; k++) {
			if (ask(pass, sizeof(pass)) < 0)
				die("no terminal to ask for the password");
			h = crypt(pass, hash);
			memset(pass, 0, sizeof(pass));
			if (h && !strcmp(h, hash))
				ok = 1;
			else {
				syslog(LOG_WARNING, "%s: wrong password", me);
				sleep(2);
				fprintf(stderr, "Sorry, try again.\n");
			}
		}
		memset(hash, 0, sizeof(hash));
		if (!ok) {
			syslog(LOG_WARNING, "%s: %d wrong passwords: %s", me, TRIES, cmdline);
			die("3 wrong passwords");
		}
		stamp_set(stamp);
	}
	syslog(LOG_NOTICE, "%s ran: %s", me, cmdline);

	/* the environment: only what is safe and useful */
	for (k = 0; keep[k]; k++) {
		const char *v = getenv(keep[k]);
		kept[k] = NULL;
		if (v && strlen(v) < 200 && asprintf(&kept[k], "%s=%s", keep[k], v) < 0)
			kept[k] = NULL;
	}
	snprintf(uid_s, sizeof(uid_s), "%u", (unsigned)uid);
	snprintf(gid_s, sizeof(gid_s), "%u", (unsigned)getgid());
	clearenv();
	for (k = 0; keep[k]; k++)
		if (kept[k])
			putenv(kept[k]);
	rpw = getpwuid(0);
	setenv("PATH", SAFE_PATH, 1);
	setenv("HOME", rpw ? rpw->pw_dir : "/root", 1);
	setenv("USER", "root", 1);
	setenv("LOGNAME", "root", 1);
	setenv("SHELL", rpw && rpw->pw_shell[0] ? rpw->pw_shell : "/bin/sh", 1);
	setenv("SUDO_USER", me, 1);
	setenv("SUDO_UID", uid_s, 1);
	setenv("SUDO_GID", gid_s, 1);
	setenv("SUDO_COMMAND", cmdline, 1);
	if (!getenv("TERM"))
		setenv("TERM", "linux", 1);

	if (*SYSROOT == '\0' &&	/* not a test on a PC */
	    (setgroups(0, NULL) < 0 || setgid(0) < 0 || setuid(0) < 0))
		die("can't become root (is sudo setuid root?)");
	if (shell) {
		const char *sh = getenv("SHELL");
		if (login) {
			if (chdir(getenv("HOME")) < 0)
				;
			execl(sh, "-sh", (char *)NULL);
		} else if (i < argc) {
			/* sudo -s CMD: the shell runs it */
			execl(sh, "sh", "-c", cmdline + 3, (char *)NULL);
		} else
			execl(sh, "sh", (char *)NULL);
		perror(sh);
		return 127;
	}
	execvp(argv[i], argv + i);
	fprintf(stderr, "sudo: %s: %s\n", argv[i], strerror(errno));
	return errno == ENOENT ? 127 : 126;
}
