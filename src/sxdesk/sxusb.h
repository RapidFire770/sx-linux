/*
 * sxusb.h - the USB stick: mount it on /usb, eject it.
 *
 * The kernel's CH375 driver (patches/elks/0020) gives the stick as
 * /dev/usba and its partitions as /dev/usba1..4. Only FAT (FAT16/FAT32)
 * sticks can be mounted, which is what almost every stick comes with.
 * Opening the device starts the stick, so the first mount takes a second
 * or two. Used by Files (View > USB Stick) and the desktop.
 *
 *   msg = usb_mount();    NULL when /usb is the stick, else why not
 *   msg = usb_eject();    NULL when it can be pulled out
 */
#ifndef SXUSB_H
#define SXUSB_H

#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#ifdef __ia16__
#include <sys/mount.h>
#else			/* host preview: no stick */
#define FST_MSDOS	2
static int mount(const char *d, const char *m, int t, int f)
{
	(void)d; (void)m; (void)t; (void)f;
	errno = ENODEV;
	return -1;
}
static int umount(const char *m) { (void)m; return 0; }
#endif

#define USB_DIR		"/usb"
#define USB_MAJOR	8	/* the kernel's USB_MAJOR */

static const char *const usb_dev[] = {
	"/dev/usba1", "/dev/usba2", "/dev/usba3", "/dev/usba4",
	"/dev/usba",		/* a stick with no partition table */
	NULL
};

/* is the stick mounted on /usb (a different device from the root) */
static int usb_mounted(void)
{
	struct stat a, b;

	if (stat(USB_DIR, &a) < 0 || stat("/", &b) < 0)
		return 0;
	return a.st_dev != b.st_dev;
}

/*
 * A card flashed before the driver and brought up to date by System Update
 * has the new kernel but not the device files: make them.
 */
static void usb_nodes(void)
{
	struct stat st;
	int i;

	for (i = 0; usb_dev[i]; i++)
		if (stat(usb_dev[i], &st) < 0) {
#ifdef __ia16__			/* never on the host preview's /dev */
			mknod(usb_dev[i], S_IFBLK | 0644,
				(USB_MAJOR << 8) | (i < 4 ? i + 1 : 0));
#endif
		}
}

static const char *usb_mount(void)
{
	int i;

	if (usb_mounted())
		return NULL;
	mkdir(USB_DIR, 0755);
	usb_nodes();
	for (i = 0; usb_dev[i]; i++) {
		if (mount(usb_dev[i], USB_DIR, FST_MSDOS, 0) == 0)
			return NULL;
		switch (errno) {
		case ENODEV:
			return "There is no USB chip (or no USB driver) on this computer.";
		case ENODATA:		/* the driver: no stick in */
			return "No USB stick found. Plug one in and try again.";
		case EIO:
			return "The USB stick doesn't answer. Take it out, put it back in and try again.";
		}
		/* no such partition, or not FAT: try the next */
	}
	return "The USB stick has no FAT or FAT32 part that this computer can read.";
}

static const char *usb_eject(void)
{
	sync();
	if (!usb_mounted())
		return NULL;
	if (umount(USB_DIR) < 0)
		return errno == EBUSY ?
			"A program is still using the USB stick. Close it, then eject again." :
			"The USB stick can't be ejected.";
	sync();
	return NULL;
}

#endif
