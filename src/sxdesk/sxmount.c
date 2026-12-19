/*
 * sxmount - mount the USB stick on /usb for a user, or eject it (-u).
 *
 * Only root may mount. This is installed setuid root and may be run by
 * the group wheel only (mode 4750, rcS sets it at every start). It does
 * exactly what sxusb.h does for root, with the stick's FAT files given to
 * the user who ran it, and prints OK, RO (mounted, read-only) or the
 * reason it couldn't, which sxusb.h shows to the user. It takes no paths
 * or options from the user.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdio.h>
#include <string.h>
#define SXUSB_DIRECT		/* sxusb.h: do it, don't run sxmount */
#include "sxusb.h"

int main(int argc, char **argv)
{
	const char *msg;

	if (argc > 1 && !strcmp(argv[1], "-u"))
		msg = usb_eject();
	else
		msg = usb_mount();
	if (msg) {
		printf("%s\n", msg);
		return 1;
	}
	printf("%s\n", usb_readonly ? "RO" : "OK");
	return 0;
}
