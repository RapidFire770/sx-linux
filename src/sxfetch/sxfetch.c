/*
 * sxfetch - the system's facts in the Terminal, beside a logo, as
 * neofetch and fastfetch show them on bigger computers. The facts come
 * from ../sxdesk/sxinfo.h, the ones Settings > System shows too.
 *
 *   sxfetch        the logo, the facts, the disks and the 16 colours
 *   sxfetch -n     no logo and no colours, one "Label: text" a line
 *
 * Without a terminal (into a file or a pipe) it does as with -n.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <pwd.h>
#include "../sxdesk/sxinfo.h"

/* a laptop with the desktop's two letters on its screen; the letter
 * before each piece of a line is its colour: w the text's own, b red,
 * c cyan (dark ones: they show on a white and on a black Terminal) */
static const char *const logo[] = {
	"w   .--------------------.",
	"w   |  .--------------.  |",
	"w   |  |b  ___  __  __ w|  |",
	"w   |  |b / __| \\ \\/ / w|  |",
	"w   |  |b \\__ \\  >  <  w|  |",
	"w   |  |b |___/ /_/\\_\\ w|  |",
	"w   |  |c  L i n u x   w|  |",
	"w   |  '--------------'  |",
	"w   '--------------------'",
	"w   /::::::::::::::::::::\\",
	"w  /::::::::::::::::::::::\\",
	"w /:::::::::======:::::::::\\",
	"w '------------------------'",
};
#define LOGO_ROWS	(int)(sizeof(logo) / sizeof(logo[0]))
#define LOGO_W		29

static int plain;
static int row;				/* the logo's next line */

static void logo_line(void)
{
	const char *s;
	int w = 0;

	if (plain)
		return;
	if (row < LOGO_ROWS)
		for (s = logo[row]; *s; s++) {
			if (*s == 'w')
				printf("\033[0m");
			else if (*s == 'b')
				printf("\033[31m");
			else if (*s == 'c')
				printf("\033[36m");
			else {
				putchar(*s);
				w++;
			}
		}
	printf("\033[0m%*s", LOGO_W - w, "");
	row++;
}

static void fact(const char *label, const char *text)
{
	logo_line();
	if (plain)
		printf("%s: %s\n", label, text);
	else
		printf("\033[36m%s\033[0m: %s\n", label, text);
}

int main(int argc, char **argv)
{
	static struct info v[INFO_MAX];
	static struct disk d[DISK_MAX];
	char a[24], b[24], line[96];
	struct passwd *pw = getpwuid(getuid());
	struct utsname u;
	int i, n;

	if (argc > 2 || (argc == 2 && strcmp(argv[1], "-n"))) {
		fprintf(stderr, "usage: sxfetch [-n]   (-n: no logo, no colours)\n");
		return 2;
	}
	plain = argc == 2 || !isatty(1);
	uname(&u);
	if (!plain) {
		putchar('\n');
		n = snprintf(line, sizeof(line), "%s@%s", pw ? pw->pw_name : "?", u.nodename);
		logo_line();
		printf("\033[32m%s\033[0m\n", line);
		logo_line();
		while (n-- > 0)
			putchar('-');
		putchar('\n');
	}
	n = info_get(v, INFO_MAX);
	for (i = 0; i < n; i++)
		if (plain || strcmp(v[i].label, "Name"))	/* it is above */
			fact(v[i].label, v[i].text);
	n = info_disks(d, DISK_MAX);
	for (i = 0; i < n; i++) {
		info_size(d[i].total, b, sizeof(b));
		if (d[i].uncounted)
			snprintf(line, sizeof(line), "%s (%s)", b, d[i].type);
		else
			snprintf(line, sizeof(line), "%s of %s free (%s)",
				 info_size(d[i].avail, a, sizeof(a)), b, d[i].type);
		fact(d[i].path, line);
	}
	if (!plain) {
		while (row < LOGO_ROWS - 2) {
			logo_line();
			putchar('\n');
		}
		logo_line();
		for (i = 0; i < 8; i++)
			printf("\033[4%dm   ", i);
		printf("\033[0m\n");
		logo_line();
		for (i = 0; i < 8; i++)
			printf("\033[0;9%d;7m   ", i);
		printf("\033[0m\n\n");
	}
	return 0;
}
