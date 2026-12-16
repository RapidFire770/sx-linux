/*
 * inputattach: makes the Book386 touchpad (a Microsoft serial mouse on
 * COM2) a Linux mouse, so it shows up in /dev/input/mice next to the PS/2
 * mouse. BusyBox 1.36 has no inputattach, and we only need this one case.
 *
 *   inputattach [--daemon] -ms /dev/ttyS1
 *
 * It sets the port to 1200 baud 7N1, switches it to the serio line
 * discipline and tells the kernel's sermouse driver what is attached. The
 * attachment lasts while the port is open, so the program then sleeps.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>

#ifndef N_MOUSE
#define N_MOUSE 2
#endif
#define SPIOCSTYPE _IOW('q', 0x01, unsigned long)
#define SERIO_MS 0x03

int main(int argc, char **argv)
{
	const char *dev = NULL;
	int daemonize = 0, ms = 0, i, fd, ldisc = N_MOUSE;
	unsigned long type = SERIO_MS;
	struct termios t;

	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--daemon") == 0)
			daemonize = 1;
		else if (strcmp(argv[i], "-ms") == 0 || strcmp(argv[i], "--microsoft") == 0)
			ms = 1;
		else
			dev = argv[i];
	}
	if (!ms || !dev) {
		fprintf(stderr, "usage: inputattach [--daemon] -ms DEVICE\n");
		return 2;
	}
	fd = open(dev, O_RDWR | O_NOCTTY);
	if (fd < 0) {
		perror(dev);
		return 1;
	}
	memset(&t, 0, sizeof(t));
	t.c_cflag = CS7 | CREAD | CLOCAL | HUPCL;
	cfsetispeed(&t, B1200);
	cfsetospeed(&t, B1200);
	t.c_cc[VMIN] = 1;
	if (tcsetattr(fd, TCSANOW, &t) < 0 || ioctl(fd, TIOCSETD, &ldisc) < 0 ||
	    ioctl(fd, SPIOCSTYPE, &type) < 0) {
		perror("inputattach: attaching the mouse");
		return 1;
	}
	if (daemonize && daemon(0, 0) < 0) {
		perror("inputattach: daemon");
		return 1;
	}
	/* The line discipline delivers the bytes to the kernel; a read only
	 * returns when the port goes away. */
	for (;;) {
		char c;
		if (read(fd, &c, 1) < 0)
			pause();
	}
}
