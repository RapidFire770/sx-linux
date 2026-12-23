/*
 * input.c: the mouse and the keyboard.
 *
 * Mouse: /dev/input/mice, which merges every mouse Linux knows: the PS/2
 * port and the touchpad on COM2 (rcS attaches it with inputattach). It
 * is switched to the IntelliMouse protocol (4-byte packets) for the
 * wheel. Movements more than 2 counts at once are doubled, as in sxdemo,
 * which felt right on the Book386's touchpad.
 *
 * Keyboard: the console in "medium raw" mode, so the server sees every
 * key press and release as a Linux key code and does the US layout
 * itself. Ctrl+letter gives the control code (as SX-ELKS programs
 * expect). Ctrl+Esc gives MWKEY_LMETA (the Start menu key: the Book386's
 * Windows key sends Up). Ctrl+Alt+Backspace stops the server; Alt+F4
 * closes the active window.
 *
 * Consoles: Ctrl+Alt+F1..F6 switch to that console, as in text mode.
 * The server's console is in VT_PROCESS mode, so the kernel asks before
 * it switches away (SIGUSR1) and says when it is back (SIGUSR2). The
 * signals only write to a pipe that the main loop polls, and the work
 * is done there: on the way out the VGA goes back to text mode (closing
 * vga16fb does that), so the other console's text shows; on the way
 * back the whole screen is painted from the pictures. In between the
 * mouse is read but ignored.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#include "sxwin.h"

int quit_wanted;

static int mfd = -1, kfd = -1;
static int old_kbmode = -1, old_kdmode = -1;
static int our_vt;		/* the console's number (tty1: 1), 0 unknown */
static struct termios old_tio;
static int tio_saved;
static int caps, num;
static int lshift, rshift, lctrl, rctrl, lalt, ralt;
static int vtpipe[2] = { -1, -1 };	/* the console switch signals */
static struct vt_mode old_vtmode;
static int vt_set;

/* ---- mouse ---- */

static int open_mouse(void)
{
	static const unsigned char imps2[] = { 0xF3, 200, 0xF3, 100, 0xF3, 80 };
	unsigned char b[32];
	int i;

	mfd = open("/dev/input/mice", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (mfd < 0) {
		mfd = open("/dev/input/mice", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		return mfd;
	}
	if (write(mfd, imps2, sizeof(imps2)) != sizeof(imps2))
		return mfd;
	/* the acknowledgements */
	for (i = 0; i < 10; i++) {
		usleep(10000);
		while (read(mfd, b, sizeof(b)) > 0)
			;
	}
	return mfd;
}

static unsigned char pk[4];
static int pn;

static int accel(int d)
{
	return (d > 2 || d < -2) ? d * 2 : d;
}

static void read_mouse(void)
{
	unsigned char b[128];
	int n, i, mx = ptr_x, my = ptr_y, mb = buttons, moved = 0;

	if (screen_suspended()) {
		/* another console is showing: the desktop gets nothing */
		while (read(mfd, b, sizeof(b)) > 0)
			;
		pn = 0;
		return;
	}
	while ((n = read(mfd, b, sizeof(b))) > 0)
		for (i = 0; i < n; i++) {
			int dx, dy, dz, nb;
			if (pn == 0 && !(b[i] & 8))
				continue;	/* out of step */
			pk[pn++] = b[i];
			if (pn < 4)
				continue;
			pn = 0;
			dx = pk[1] - ((pk[0] << 4) & 0x100);
			dy = pk[2] - ((pk[0] << 3) & 0x100);
			dz = (signed char)pk[3];
			nb = ((pk[0] & 1) ? GR_BUTTON_L : 0) |
			     ((pk[0] & 2) ? GR_BUTTON_R : 0) |
			     ((pk[0] & 4) ? GR_BUTTON_M : 0);
			mx += accel(dx);
			my -= accel(dy);
			if (mx < 0) mx = 0;
			if (my < 0) my = 0;
			if (mx > SW - 1) mx = SW - 1;
			if (my > SH - 1) my = SH - 1;
			moved = 1;
			/* buttons and the wheel go out in order; plain moves
			 * are joined into one */
			if (nb != mb || dz) {
				mouse_event(mx, my, nb |
					    (dz < 0 ? GR_BUTTON_SCROLLUP : 0) |
					    (dz > 0 ? GR_BUTTON_SCROLLDN : 0));
				mb = nb;
				moved = 0;
			}
		}
	if (moved)
		mouse_event(mx, my, mb);
}

/* ---- keyboard ---- */

/* US layout, Linux key codes 0-57 */
static const char plain[58] =
	"\0\033" "1234567890-=\b\t" "qwertyuiop[]\r\0" "asdfghjkl;'`\0\\"
	"zxcvbnm,./\0*\0 ";
static const char shifted[58] =
	"\0\033" "!@#$%^&*()_+\b\t" "QWERTYUIOP{}\r\0" "ASDFGHJKL:\"~\0|"
	"ZXCVBNM<>?\0*\0 ";

static GR_KEYMOD mods(void)
{
	return (lshift ? MWKMOD_LSHIFT : 0) | (rshift ? MWKMOD_RSHIFT : 0) |
	       (lctrl ? MWKMOD_LCTRL : 0) | (rctrl ? MWKMOD_RCTRL : 0) |
	       (lalt ? MWKMOD_LALT : 0) | (ralt ? MWKMOD_RALT : 0) |
	       (caps ? MWKMOD_CAPS : 0) | (num ? MWKMOD_NUM : 0);
}

static int held;		/* the key that is down, the last if several */
static int held_jumps;		/* focus_jumps when it went down */

static void key(int code, int down)
{
	int shift = lshift || rshift, ctrl = lctrl || rctrl, alt = lalt || ralt;
	int repeat = down && code == held;
	GR_KEY k = 0;

	switch (code) {
	case 42: lshift = down; return;
	case 54: rshift = down; return;
	case 29: lctrl = down; return;
	case 97: rctrl = down; return;
	case 56: lalt = down; return;
	case 100: ralt = down; return;
	case 58: if (down) caps = !caps; return;
	case 69: if (down) num = !num; return;
	}
	/*
	 * A key held down repeats. When it closed a window (Esc or Enter in
	 * a message), the repeats are not meant for the window behind it,
	 * where Enter could open a file or start a program.
	 */
	if (repeat) {
		if (focus_jumps != held_jumps)
			return;
	} else if (down) {
		held = code;
		held_jumps = focus_jumps;
	} else if (code == held) {
		held = 0;
	}
	if (code < 58 && plain[code]) {
		k = (unsigned char)(shift ? shifted[code] : plain[code]);
		if (caps && k >= 'a' && k <= 'z')
			k -= 32;
		else if (caps && k >= 'A' && k <= 'Z')
			k += 32;
		if (ctrl && ((k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z')))
			k &= 0x1F;
		if (ctrl && k == 27)
			k = MWKEY_LMETA;	/* Ctrl+Esc: the Start menu */
		if (ctrl && alt && code == 14) {
			if (down)
				quit_wanted = 1;	/* Ctrl+Alt+Backspace */
			return;
		}
	} else if (code >= 59 && code <= 68) {
		if (ctrl && alt) {
			/* Ctrl+Alt+F1..F6: that console */
			if (down && code <= 64)
				ioctl(kfd, VT_ACTIVATE, code - 58);
			return;
		}
		k = MWKEY_F1 + code - 59;
	} else {
		static const struct { unsigned char code; GR_KEY k, numk; } t[] = {
			{ 71, MWKEY_HOME, '7' }, { 72, MWKEY_UP, '8' },
			{ 73, MWKEY_PAGEUP, '9' }, { 74, '-', '-' },
			{ 75, MWKEY_LEFT, '4' }, { 76, 0, '5' },
			{ 77, MWKEY_RIGHT, '6' }, { 78, '+', '+' },
			{ 79, MWKEY_END, '1' }, { 80, MWKEY_DOWN, '2' },
			{ 81, MWKEY_PAGEDOWN, '3' }, { 82, MWKEY_INSERT, '0' },
			{ 83, MWKEY_DELETE, '.' }, { 86, '\\', '\\' },
			{ 87, MWKEY_F11, 0 }, { 88, MWKEY_F12, 0 },
			{ 96, MWKEY_ENTER, MWKEY_ENTER }, { 98, '/', '/' },
			{ 99, MWKEY_PRINT, 0 }, { 102, MWKEY_HOME, 0 },
			{ 103, MWKEY_UP, 0 }, { 104, MWKEY_PAGEUP, 0 },
			{ 105, MWKEY_LEFT, 0 }, { 106, MWKEY_RIGHT, 0 },
			{ 107, MWKEY_END, 0 }, { 108, MWKEY_DOWN, 0 },
			{ 109, MWKEY_PAGEDOWN, 0 }, { 110, MWKEY_INSERT, 0 },
			{ 111, MWKEY_DELETE, 0 }, { 119, MWKEY_PAUSE, 0 },
			{ 125, MWKEY_LMETA, 0 }, { 126, MWKEY_RMETA, 0 },
			{ 127, MWKEY_MENU, 0 },
		};
		unsigned i;
		for (i = 0; i < sizeof(t) / sizeof(t[0]); i++)
			if (t[i].code == code) {
				k = (num && t[i].numk) ? t[i].numk : t[i].k;
				if (code == 86 && shift)
					k = '|';
				break;
			}
	}
	if (!k)
		return;
	if (alt && k == MWKEY_F4) {
		/* Alt+F4: close the active window */
		struct win *f = frame_of(focus);
		if (down && !repeat && f && f->client)
			close_req(f->client);
		return;
	}
	key_event(0, k, mods(), code, down);
}

static void read_keys(void)
{
	unsigned char b[64];
	int n, i;

	while ((n = read(kfd, b, sizeof(b))) > 0)
		for (i = 0; i < n; i++) {
			/* key codes above 127 come as 3 bytes: skip them */
			if ((b[i] & 0x7F) == 0 && i + 2 < n) {
				i += 2;
				continue;
			}
			key(b[i] & 0x7F, !(b[i] & 0x80));
			modifiers = mods();	/* the mouse's events say them too */
		}
}

/* the kernel's console switch signals: only a byte into the pipe */
static void vt_signal(int s)
{
	char c = s == SIGUSR1 ? 'r' : 'a';
	int e = errno;

	if (write(vtpipe[1], &c, 1) < 0)
		;
	errno = e;
}

static void read_vt(void)
{
	char b[16];
	int n, i;

	while ((n = read(vtpipe[0], b, sizeof(b))) > 0)
		for (i = 0; i < n; i++) {
			if (b[i] == 'r') {
				/* another console wants the screen */
				screen_suspend();
				lshift = rshift = lctrl = rctrl = lalt = ralt = 0;
				held = 0;
				modifiers = mods();
				ioctl(kfd, VT_RELDISP, 1);
			} else {
				ioctl(kfd, VT_RELDISP, VT_ACKACQ);
				screen_resume();
			}
		}
}

/* switch consoles only when the server says so (see the top) */
static void setup_vt(void)
{
	struct vt_mode m;
	struct sigaction sa;

	if (ioctl(kfd, VT_GETMODE, &old_vtmode) < 0 || pipe(vtpipe) < 0)
		return;
	fcntl(vtpipe[0], F_SETFL, O_NONBLOCK);
	fcntl(vtpipe[1], F_SETFL, O_NONBLOCK);
	fcntl(vtpipe[0], F_SETFD, FD_CLOEXEC);
	fcntl(vtpipe[1], F_SETFD, FD_CLOEXEC);
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = vt_signal;
	sa.sa_flags = SA_RESTART;
	sigaction(SIGUSR1, &sa, NULL);
	sigaction(SIGUSR2, &sa, NULL);
	m = old_vtmode;
	m.mode = VT_PROCESS;
	m.relsig = SIGUSR1;
	m.acqsig = SIGUSR2;
	m.frsig = 0;
	if (ioctl(kfd, VT_SETMODE, &m) == 0)
		vt_set = 1;
}

static int open_console(void)
{
	struct termios t;
	long m;

	if (isatty(0) && ioctl(0, KDGKBMODE, &m) == 0)
		kfd = 0;
	else
		kfd = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (kfd < 0)
		return -1;
	{
		struct stat st;
		struct vt_stat vs;
		if (fstat(kfd, &st) == 0 && major(st.st_rdev) == 4 &&
		    minor(st.st_rdev) >= 1 && minor(st.st_rdev) <= 63)
			our_vt = minor(st.st_rdev);
		else if (ioctl(kfd, VT_GETSTATE, &vs) == 0)
			our_vt = vs.v_active;
	}
	if (ioctl(kfd, KDGKBMODE, &m) == 0)
		old_kbmode = m;
	if (ioctl(kfd, KDGETMODE, &m) == 0)
		old_kdmode = m;
	ioctl(kfd, KDSETMODE, KD_GRAPHICS);
	if (tcgetattr(kfd, &old_tio) == 0) {
		tio_saved = 1;
		t = old_tio;
		cfmakeraw(&t);
		/* keep output as it was: a program started with -p still
		 * prints lines that show once the text comes back */
		t.c_oflag = old_tio.c_oflag;
		t.c_cc[VMIN] = 0;
		t.c_cc[VTIME] = 0;
		tcsetattr(kfd, TCSANOW, &t);
	}
	if (ioctl(kfd, KDSKBMODE, K_MEDIUMRAW) < 0)
		perror("sxwin: KDSKBMODE");
	fcntl(kfd, F_SETFL, fcntl(kfd, F_GETFL) | O_NONBLOCK);
	setup_vt();
	return 0;
}

int input_open(void)
{
	if (headless)
		return 0;
	if (open_mouse() < 0)
		perror("sxwin: /dev/input/mice");
	if (open_console() < 0)
		perror("sxwin: console");
	return 0;
}

/* the console back as it was: text mode and a working keyboard */
void input_close(void)
{
	if (kfd >= 0) {
		/*
		 * Through a new file of our console: at shutdown init's
		 * TERM ends the shell that started sxwin (sxstart), the
		 * console's session leader, and the kernel hangs the
		 * console up, after which every ioctl on the old file fails
		 * (EIO). The console then stayed in graphics mode and never
		 * showed the shutdown messages: a black screen.
		 */
		int fd = -1;
		if (our_vt) {
			char name[16];
			snprintf(name, sizeof(name), "/dev/tty%d", our_vt);
			fd = open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
		}
		if (fd < 0)
			fd = kfd;
		if (vt_set) {
			old_vtmode.mode = VT_AUTO;
			ioctl(fd, VT_SETMODE, &old_vtmode);
			vt_set = 0;
		}
		ioctl(fd, KDSKBMODE, old_kbmode >= 0 ? old_kbmode : K_XLATE);
		if (tio_saved)
			tcsetattr(fd, TCSANOW, &old_tio);
		ioctl(fd, KDSETMODE, old_kdmode >= 0 ? old_kdmode : KD_TEXT);
		fcntl(kfd, F_SETFL, fcntl(kfd, F_GETFL) & ~O_NONBLOCK);
		if (fd != kfd)
			close(fd);
	}
	kfd = -1;
	if (mfd >= 0)
		close(mfd);
	mfd = -1;
}

int input_fds(int *fds, int max)
{
	int n = 0;

	if (mfd >= 0 && n < max)
		fds[n++] = mfd;
	if (kfd >= 0 && n < max)
		fds[n++] = kfd;
	if (vtpipe[0] >= 0 && n < max)
		fds[n++] = vtpipe[0];
	return n;
}

void input_read(int fd)
{
	if (fd == mfd)
		read_mouse();
	else if (fd == kfd)
		read_keys();
	else if (fd == vtpipe[0])
		read_vt();
}
