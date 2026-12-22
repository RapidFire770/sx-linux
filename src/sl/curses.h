/*
 * curses.h - the few curses calls sl.c uses, as plain escape sequences,
 * like ELKS's elkscmd/tui/curses.c that SX-ELKS built it with. There is
 * no curses library on the card.
 *
 * Nothing is compared with the screen: sl draws the whole train each
 * step and refresh() sends the step to the terminal in one piece, so how
 * smooth it looks is up to the terminal.
 */
#ifndef SL_CURSES_H
#define SL_CURSES_H

#include <stdio.h>
#include <stdlib.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define TRUE	1
#define FALSE	0
#define OK	0
#define ERR	(-1)

#define noecho()
#define nodelay(w, f)
#define leaveok(w, f)
#define scrollok(w, f)

static int LINES = 25, COLS = 80;
static struct termios tty_old;
static int tty_ok;

/* also from atexit: the cursor and the keys' echo come back */
static void tty_restore(void)
{
	if (!tty_ok)
		return;
	tty_ok = 0;
	fputs("\033[?25h", stdout);
	fflush(stdout);
	tcsetattr(1, TCSAFLUSH, &tty_old);	/* drops what was typed */
}

static void initscr(void)
{
	static char buf[8192];		/* more than a whole step */
	struct winsize ws;
	struct termios t;

	setvbuf(stdout, buf, _IOFBF, sizeof(buf));
	if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col && ws.ws_row) {
		COLS = ws.ws_col;
		LINES = ws.ws_row;
	}
	if (tcgetattr(1, &tty_old) == 0) {
		t = tty_old;
		t.c_lflag &= ~(ICANON | ECHO);
		tcsetattr(1, TCSADRAIN, &t);
		tty_ok = 1;
		atexit(tty_restore);
	}
	fputs("\033[H\033[2J", stdout);
}

static void curs_set(int on)
{
	printf("\033[?25%c", on ? 'h' : 'l');
}

static void mvcur(int oy, int ox, int y, int x)
{
	(void)oy;
	(void)ox;
	printf("\033[%d;%dH", y + 1, x + 1);
}

static void endwin(void)
{
	tty_restore();
	putchar('\n');
	fflush(stdout);
}

static void refresh(void)
{
	fflush(stdout);
}

static void addch(int ch)
{
	putchar(ch);
}

static void mvaddch(int y, int x, int ch)
{
	printf("\033[%d;%dH%c", y + 1, x + 1, ch);
}

#endif
