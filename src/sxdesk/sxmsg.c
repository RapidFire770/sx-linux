/*
 * sxmsg - a message box, and the other small dialogs for shell scripts.
 *
 *	sxmsg TITLE TEXT		a message with an OK button
 *	sxmsg -b "Yes|No" TITLE TEXT	a question: ends with 0 for the first
 *					button, 1 for the second, ...
 *	sxmsg -i [-v VALUE] TITLE TEXT	asks for a line of text and prints it
 *	sxmsg -o [-k "txt md"] [PATH]	asks for a file to open and prints it
 *	sxmsg -s [-k "txt md"] [PATH]	asks where to save a file
 *	sxmsg -d [PATH]			asks for a folder
 *
 * It ends with 255 when the window is closed or cancelled (for a message, 0),
 * and with 2 for a mistake in the options. \n in TEXT starts a new line. The
 * desktop's Help uses it too.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sxui.h>

#define CANCELLED	255

static int usage(void)
{
	fputs("usage: sxmsg [-b \"Yes|No\"] TITLE TEXT\n"
	      "       sxmsg -i [-v VALUE] TITLE TEXT\n"
	      "       sxmsg -o|-s [-k \"txt md\"] [PATH]\n"
	      "       sxmsg -d [PATH]\n", stderr);
	return 2;
}

/* a shell's "\n" is two characters */
static char *lines(char *s)
{
	char *from = s, *to = s;

	while (*from) {
		if (from[0] == '\\' && from[1] == 'n') {
			*to++ = '\n';
			from += 2;
		} else {
			*to++ = *from++;
		}
	}
	*to = '\0';
	return s;
}

int main(int argc, char **argv)
{
	const char *buttons = NULL, *kinds = NULL;
	char buf[1024] = "";
	int c, what = 0, ok;

	while ((c = getopt(argc, argv, "b:iv:osdk:")) != -1) {
		switch (c) {
		case 'b':
			buttons = optarg;
			break;
		case 'k':
			kinds = optarg;
			break;
		case 'v':
			snprintf(buf, sizeof(buf), "%s", optarg);
			break;
		case 'i': case 'o': case 's': case 'd':
			what = c;
			break;
		default:
			return usage();
		}
	}
	argv += optind;
	argc -= optind;
	if (what && what != 'i') {
		if (argc > 1)
			return usage();
		if (argc)
			snprintf(buf, sizeof(buf), "%s", argv[0]);
	} else if (argc != 2) {
		return usage();
	} else {
		lines(argv[1]);
	}

	switch (what) {
	case 'i':
		ok = ui_prompt(NULL, argv[0], argv[1], buf, sizeof(buf));
		break;
	case 'o':
		ok = ui_open_file(NULL, buf, sizeof(buf), kinds);
		break;
	case 's':
		ok = ui_save_file(NULL, buf, sizeof(buf), kinds);
		break;
	case 'd':
		ok = ui_open_folder(NULL, buf, sizeof(buf));
		break;
	default:
		if (buttons) {
			c = ui_ask(NULL, argv[0], argv[1], buttons);
			return c ? c - 1 : CANCELLED;
		}
		ui_message(NULL, argv[0], argv[1]);
		return 0;
	}
	if (!ok)
		return CANCELLED;
	puts(buf);
	return 0;
}
