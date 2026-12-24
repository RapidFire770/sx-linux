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
 *
 * SX-Linux (#ifdef SXLINUX): the driver is patches/linux/0005. /dev/usba
 * is only there when the kernel found the chip (usb_present()). Opening
 * it starts the stick and reads its partitions, which makes
 * /dev/usba1.. appear, so usb_mount() holds it open while it tries them.
 * Each part is tried as vfat, then as ext4 (which also reads ext2 and
 * ext3). An ext4 made by a newer Linux can have features this kernel
 * only knows how to read: then it is mounted read-only and usb_readonly
 * is set. Format USB Stick (sxformat) makes FAT32 or ext2 sticks.
 * Only root may mount: a user's programs run the setuid helper sxmount
 * (sxmount.c), which mounts a FAT stick as the user's own, so the user can
 * write to it, and mounts it again for the next user who opens it. What is
 * on a stick is anybody's work: no setuid programs or device files from it.
 */
#ifndef SXUSB_H
#define SXUSB_H

#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#if defined(__ia16__) || (defined(SXLINUX) && defined(__i386__))
#include <sys/mount.h>
#else			/* host preview: no stick */
#define FST_MSDOS	2
#ifdef SXLINUX
static int mount(const char *d, const char *m, const char *t, unsigned long f,
		 const void *o)
{
	(void)d; (void)m; (void)t; (void)f; (void)o;
	errno = ENODEV;
	return -1;
}
#else
static int mount(const char *d, const char *m, int t, int f)
{
	(void)d; (void)m; (void)t; (void)f;
	errno = ENODEV;
	return -1;
}
#endif
static int umount(const char *m) { (void)m; return 0; }
#ifndef MS_RDONLY
#define MS_RDONLY	1
#endif
#endif
#ifdef SXLINUX
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#ifndef MS_NOSUID
#define MS_NOSUID	2
#define MS_NODEV	4
#endif
#endif

#define USB_DIR		"/usb"
#define USB_MAJOR	8	/* the kernel's USB_MAJOR */

static const char *const usb_dev[] = {
	"/dev/usba1", "/dev/usba2", "/dev/usba3", "/dev/usba4",
	"/dev/usba",		/* a stick with no partition table */
	NULL
};

#ifdef SXLINUX
static int usb_readonly;	/* the stick is mounted, but read-only */

/* is there a USB chip (the kernel made /dev/usba for it) */
static int usb_present(void)
{
	return access("/dev/usba", F_OK) == 0;
}
#endif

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

#ifdef SXLINUX
#ifndef SXUSB_DIRECT
#include <sys/wait.h>
/*
 * sxmount does it for a user: it prints OK, RO (mounted read-only) or why
 * not. Its exit status isn't used, since a program's SIGCHLD handler may
 * collect it first.
 */
static const char *usb_helper(const char *arg)
{
	static char msg[200];
	int fd[2], n = 0, r, pid;

	if (pipe(fd) < 0)
		return "The USB stick can't be used now.";
	pid = fork();
	if (pid == 0) {
		close(fd[0]);
		dup2(fd[1], 1);
		execl("/usr/bin/sxmount", "sxmount", arg, (char *)NULL);
		_exit(127);
	}
	close(fd[1]);
	while (pid > 0 && n < (int)sizeof(msg) - 1 &&
	       (r = read(fd[0], msg + n, sizeof(msg) - 1 - n)) != 0) {
		if (r < 0 && errno == EINTR)
			continue;
		if (r < 0)
			break;
		n += r;
	}
	close(fd[0]);
	if (pid > 0)
		waitpid(pid, NULL, 0);
	msg[n] = '\0';
	msg[strcspn(msg, "\n")] = '\0';
	if (!strcmp(msg, "OK"))
		return NULL;
	if (!strcmp(msg, "RO")) {
		usb_readonly = 1;
		return NULL;
	}
	/* sxmount isn't root's program yet: rcS makes it so (System Update) */
	return msg[0] ? msg : "Restart the laptop once, then it can use the USB stick.";
}
#endif

/* is it a FAT stick that was mounted for another user, who alone may write */
static int usb_others(void)
{
	char line[300];
	struct stat st;
	FILE *f;
	int fat = 0;

	if (getuid() == 0 || stat(USB_DIR, &st) < 0 || st.st_uid == getuid() ||
	    !(f = fopen("/proc/mounts", "r")))
		return 0;
	while (fgets(line, sizeof(line), f))
		if (strstr(line, " " USB_DIR " vfat "))
			fat = 1;
	fclose(f);
	return fat;
}

/*
 * A new ext2 to ext4 stick has one empty folder that belongs to root: let
 * every user put files there. One with something on it stays as it is.
 */
static void usb_share(void)
{
	struct dirent *de;
	struct stat st;
	DIR *d;
	int empty = 1;

	if (stat(USB_DIR, &st) < 0 || st.st_uid != 0 || (st.st_mode & 022) ||
	    !(d = opendir(USB_DIR)))
		return;
	while (empty && (de = readdir(d)) != NULL)
		empty = !strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") ||
			!strcmp(de->d_name, "lost+found");
	closedir(d);
	if (empty)
		chmod(USB_DIR, 01777);
}

static const char *usb_mount(void)
{
	const int flags = MS_NOSUID | MS_NODEV;
	char opts[60];
	int i, fd;

	if (usb_mounted() && !usb_others())
		return NULL;
#ifndef SXUSB_DIRECT
	if (geteuid() != 0)
		return usb_helper(NULL);
#else
	if (geteuid() != 0)
		return "Restart the laptop once, then it can use the USB stick.";
#endif
	/* in use by the other user's programs: it can be read as it is */
	if (usb_mounted() && umount(USB_DIR) < 0)
		return NULL;
	/* a FAT stick belongs to the user who asked for it (sxmount) */
	opts[0] = '\0';
	if (getuid() != 0)
		snprintf(opts, sizeof(opts), "uid=%d,gid=%d,umask=022", (int)getuid(),
			 (int)getgid());
	mkdir(USB_DIR, 0755);
	fd = open("/dev/usba", O_RDONLY);	/* starts the stick */
	if (fd < 0) {
		switch (errno) {
		case ENOMEDIUM:
			return "No USB stick found. Plug one in and try again.";
		case EIO:
			return "The stick doesn't answer. Take it out and put it back in.";
		}
		return "There is no USB chip (or no USB driver) on this computer.";
	}
	usb_readonly = 0;
	for (i = 0; usb_dev[i]; i++) {
		if (mount(usb_dev[i], USB_DIR, "vfat", flags, opts[0] ? opts : NULL) < 0) {
			if (mount(usb_dev[i], USB_DIR, "ext4", flags, NULL) == 0)
				usb_share();
			else if (mount(usb_dev[i], USB_DIR, "ext4", flags | MS_RDONLY,
				       NULL) == 0)
				usb_readonly = 1;
			else
				continue;
		}
		close(fd);
		return NULL;
	}
		/* no such partition, or not FAT or ext: try the next */
	close(fd);
	return "The stick has no FAT, FAT32 or ext part this computer reads.";
}
#else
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
#endif

static const char *usb_eject(void)
{
	sync();
	if (!usb_mounted())
		return NULL;
#if defined(SXLINUX) && !defined(SXUSB_DIRECT)
	if (geteuid() != 0)
		return usb_helper("-u");
#endif
	if (umount(USB_DIR) < 0)
		return errno == EBUSY ?
			"A program is still using the USB stick. Close it, then eject again." :
			"The USB stick can't be ejected.";
	sync();
	return NULL;
}

#endif
