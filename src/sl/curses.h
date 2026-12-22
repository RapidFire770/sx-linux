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

/*
 * The step so far. Characters go straight in here and the terminal gets
 * them as they are (OPOST off): with printf(), putchar() and the
 * terminal's own look at every character for newlines, the train took a
 * quarter of the laptop's time, which the Terminal then didn't have.
 */
static char out[8192];			/* more than a whole step */
static int out_n;

static void refresh(void)
{
	int i, n;

	for (i = 0; i < out_n; i += n)
		if ((n = write(1, out + i, out_n - i)) <= 0)
			break;
	out_n = 0;
}

static inline void addch(int ch)
{
	if (out_n == sizeof(out))
		refresh();
	out[out_n++] = ch;
}

static void outs(const char *s)
{
	while (*s)
		addch(*s++);
}

static void outnum(int n)
{
	if (n > 9)
		outnum(n / 10);
	addch('0' + n % 10);
}

static void mvcur(int oy, int ox, int y, int x)
{
	(void)oy;
	(void)ox;
	outs("\033[");
	outnum(y < 0 ? 0 : y + 1);
	addch(';');
	outnum(x < 0 ? 0 : x + 1);
	addch('H');
}

static void mvaddch(int y, int x, int ch)
{
	mvcur(0, 0, y, x);
	addch(ch);
}

/* also from atexit: the cursor and the keys' echo come back */
static void tty_restore(void)
{
	if (!tty_ok)
		return;
	tty_ok = 0;
	outs("\033[?25h");
	refresh();
	tcsetattr(1, TCSAFLUSH, &tty_old);	/* drops what was typed */
}

static void initscr(void)
{
	struct winsize ws;
	struct termios t;

	if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col && ws.ws_row) {
		COLS = ws.ws_col;
		LINES = ws.ws_row;
	}
	if (tcgetattr(1, &tty_old) == 0) {
		t = tty_old;
		t.c_lflag &= ~(ICANON | ECHO);
		t.c_oflag &= ~OPOST;
		tcsetattr(1, TCSADRAIN, &t);
		tty_ok = 1;
		atexit(tty_restore);
	}
	outs("\033[H\033[2J");
}

static void curs_set(int on)
{
	outs(on ? "\033[?25h" : "\033[?25l");
}

static void endwin(void)
{
	refresh();
	tty_restore();
	putchar('\n');
	fflush(stdout);
}

#endif
