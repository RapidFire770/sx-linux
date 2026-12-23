/*
 * sxformat - Format USB Stick: erase the stick and give it a new
 * partition table and file system.
 *
 * The table is MS-DOS (MBR, which every computer reads) or GPT (what new
 * computers make). Either way there is one partition, from sector 2048 to
 * the end of the stick. Its file system is FAT32 (Windows, Mac and Linux)
 * or ext2 (Linux only).
 *
 * FAT32 is written here, straight through /dev/usba, rather than with
 * BusyBox mkfs.vfat: the CH375 driver moves one sector per command, and
 * mkfs.vfat's 4 KB clusters make 8 MB of FAT on a 4 GB stick. Here the
 * clusters are as big as they can be while the stick still has the
 * 65,525 clusters a FAT32 needs (at most 32 KB), so a 4 GB stick gets
 * about 2 MB of FAT. ext2 is made by BusyBox mke2fs on /dev/usba1 once
 * the kernel has read the new table (BLKRRPART); it gets one inode for
 * each 256 KB (64 KB on sticks under 1 GB) of 128 bytes, so its inode
 * tables stay a few megabytes too.
 *
 *   sxformat                     the window (Files > View > Format USB Stick)
 *   sxformat -t [-g] [-e] [-n NAME] [DEVICE]
 *                                format without the window: -g GPT (else
 *                                MS-DOS), -e ext2 (else FAT32). DEVICE is
 *                                /dev/usba, or a stick image for tests
 *                                (FAT32 only)
 *
 * Keys in the window: typing goes into the name, Enter is Format (twice:
 * the first asks), Esc closes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <ctype.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <linux/fs.h>
#include "nano-X.h"

static GR_GC_ID gc;
#include "sxfield.h"
#include "sxpaint.h"
#include "sxradio.h"
#include "sxusb.h"

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)

#define WIN_W		330
#define WIN_H		260
#define BTN_W		80
#define BTN_H		24
#define TAB_Y		44		/* "Partition table:" */
#define FS_Y		(TAB_Y + 62)	/* "File system:" */
#define NAME_Y		(FS_Y + 64)	/* the name box */
#define NAME_X		70
#define NAME_W		150
#define BTN_Y		(NAME_Y + 34)
#define STAT_Y		(WIN_H - 18)
#define RADIO_H		18

#define START		2048		/* the partition's first sector */
#define CHUNK		64		/* sectors written at a time */
#define NAME_MAX_LEN	11		/* a FAT volume label */

static GR_WINDOW_ID win;
static int font_h = 13;
static int text_mode;
static int gpt, ext2;			/* the choices */
static char name[NAME_MAX_LEN + 1] = "USB STICK";
static struct field nf;
static char status[80];
static char size_text[40];
static int armed;			/* Format was clicked once: asked */
static int done;			/* formatted: the button is Close */

static unsigned char zero[CHUNK * 512];

/* ---------- the stick ---------- */

static int fd = -1;
static uint64_t nsect;			/* sectors on the stick */
static int told;			/* a failure was explained already */

static void say(const char *s);

/* say why it failed */
static void fail(const char *s)
{
	say(s);
	told = 1;
}

static int wr(uint64_t lba, const void *buf, int n)
{
	return pwrite(fd, buf, n * 512L, (off_t)lba * 512) == n * 512L ? 0 : -1;
}

/* zero n sectors from lba; tell the percentage done when what is set */
static int wr_zero(uint64_t lba, uint64_t n, const char *what)
{
	uint64_t i, k;
	int last = -1, pc;
	char buf[60];

	for (i = 0; i < n; i += k) {
		k = n - i > CHUNK ? CHUNK : n - i;
		if (wr(lba + i, zero, (int)k) < 0)
			return -1;
		pc = (int)(i * 100 / n);
		if (what && pc / 10 != last) {
			last = pc / 10;
			snprintf(buf, sizeof(buf), "%s %d%%", what, pc);
			say(buf);
		}
	}
	return 0;
}

static void put16(unsigned char *p, unsigned v) { p[0] = v; p[1] = v >> 8; }
static void put32(unsigned char *p, uint32_t v)
{
	put16(p, v & 0xFFFF);
	put16(p + 2, v >> 16);
}
static void put64(unsigned char *p, uint64_t v)
{
	put32(p, (uint32_t)v);
	put32(p + 4, (uint32_t)(v >> 32));
}

static void rnd(unsigned char *p, int n)
{
	int r = open("/dev/urandom", O_RDONLY), i;

	if (r < 0 || read(r, p, n) != n) {	/* never mind: the clock */
		srand(time(NULL) ^ getpid());
		for (i = 0; i < n; i++)
			p[i] = rand();
	}
	if (r >= 0)
		close(r);
}

static uint32_t crc32(const unsigned char *p, uint32_t n)
{
	uint32_t c = 0xFFFFFFFF;
	int k;

	while (n--) {
		c ^= *p++;
		for (k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xEDB88320 & -(c & 1));
	}
	return ~c;
}

/* a GUID as text order bytes -> on-disk order (first 3 fields LE) */
static void guid(unsigned char *out, const unsigned char *in)
{
	out[0] = in[3]; out[1] = in[2]; out[2] = in[1]; out[3] = in[0];
	out[4] = in[5]; out[5] = in[4];
	out[6] = in[7]; out[7] = in[6];
	memcpy(out + 8, in + 8, 8);
}

/* Microsoft basic data EBD0A0A2-B9E5-4433-87C0-68B6B72699C7 */
static const unsigned char guid_data[16] = { 0xEB, 0xD0, 0xA0, 0xA2, 0xB9, 0xE5,
	0x44, 0x33, 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7 };
/* Linux file system 0FC63DAF-8483-4772-8E79-3D69D8477DE4 */
static const unsigned char guid_linux[16] = { 0x0F, 0xC6, 0x3D, 0xAF, 0x84, 0x83,
	0x47, 0x72, 0x8E, 0x79, 0x3D, 0x69, 0xD8, 0x47, 0x7D, 0xE4 };

/* the partition: first sector START, this many sectors */
static uint64_t part_len(void)
{
	uint64_t end = gpt ? nsect - 34 : nsect;	/* GPT keeps 33 at the end */

	if (!gpt && end > 0xFFFFFFFFULL)		/* MBR: 32-bit sizes */
		end = 0xFFFFFFFFULL;
	return end - START;
}

/* an MBR entry at p: type t from first for n sectors (CHS left at max) */
static void mbr_entry(unsigned char *p, int t, uint32_t first, uint32_t n)
{
	p[0] = 0;
	p[1] = 0xFE; p[2] = 0xFF; p[3] = 0xFF;	/* "use the LBA" */
	p[4] = t;
	p[5] = 0xFE; p[6] = 0xFF; p[7] = 0xFF;
	put32(p + 8, first);
	put32(p + 12, n);
}

static int write_table(void)
{
	static unsigned char ent[128 * 128];
	unsigned char s[512], h[512], g[16];
	uint64_t len = part_len(), last = START + len - 1;
	int i;
	const char *pn;

	/* old tables at both ends, old file system signatures */
	if (wr_zero(0, 34, NULL) < 0 || wr_zero(nsect - 33, 33, NULL) < 0 ||
	    wr_zero(START, 128, NULL) < 0)
		return -1;

	memset(s, 0, sizeof(s));
	rnd(s + 440, 4);			/* disk signature */
	if (gpt)
		mbr_entry(s + 446, 0xEE, 1,
		          nsect - 1 > 0xFFFFFFFFULL ? 0xFFFFFFFF : (uint32_t)(nsect - 1));
	else
		mbr_entry(s + 446, ext2 ? 0x83 : 0x0C, START, (uint32_t)len);
	s[510] = 0x55;
	s[511] = 0xAA;
	if (wr(0, s, 1) < 0)
		return -1;
	if (!gpt)
		return 0;

	memset(ent, 0, sizeof(ent));
	guid(ent, ext2 ? guid_linux : guid_data);
	rnd(ent + 16, 16);
	ent[16 + 7] = (ent[16 + 7] & 0x0F) | 0x40;	/* version 4 (random) */
	ent[16 + 8] = (ent[16 + 8] & 0x3F) | 0x80;
	put64(ent + 32, START);
	put64(ent + 40, last);
	pn = name[0] ? name : (ext2 ? "Linux" : "Basic data partition");
	for (i = 0; pn[i] && i < 36; i++)		/* UTF-16LE */
		ent[56 + 2 * i] = pn[i];

	memset(h, 0, sizeof(h));
	memcpy(h, "EFI PART", 8);
	put32(h + 8, 0x00010000);
	put32(h + 12, 92);
	put64(h + 24, 1);			/* this header */
	put64(h + 32, nsect - 1);		/* the other */
	put64(h + 40, 34);			/* first usable */
	put64(h + 48, nsect - 34);		/* last usable */
	rnd(g, 16);
	g[7] = (g[7] & 0x0F) | 0x40;
	g[8] = (g[8] & 0x3F) | 0x80;
	memcpy(h + 56, g, 16);
	put64(h + 72, 2);			/* entries */
	put32(h + 80, 128);
	put32(h + 84, 128);
	put32(h + 88, crc32(ent, sizeof(ent)));
	put32(h + 16, crc32(h, 92));
	if (wr(2, ent, 32) < 0 || wr(1, h, 1) < 0)
		return -1;

	/* the backup at the end: entries, then the header in the last sector */
	put32(h + 16, 0);
	put64(h + 24, nsect - 1);
	put64(h + 32, 1);
	put64(h + 72, nsect - 33);
	put32(h + 16, crc32(h, 92));
	if (wr(nsect - 33, ent, 32) < 0 || wr(nsect - 1, h, 1) < 0)
		return -1;
	return 0;
}

/* ---------- FAT32 ---------- */

static int make_fat32(void)
{
	unsigned char b[512], fs[512], f[512];
	uint64_t len = part_len();
	uint32_t spc = 1, fatsz, clusters, data, tmp1, tmp2;
	const uint32_t res = 32;
	int i;

	if (len > 0xFFFFFFFFULL)
		len = 0xFFFFFFFFULL;
	while (spc < 64 && len / (spc * 2) >= 131072)
		spc *= 2;
	tmp1 = (uint32_t)len - res;
	tmp2 = (256 * spc + 2) / 2;
	fatsz = (tmp1 + tmp2 - 1) / tmp2;
	data = res + 2 * fatsz;
	clusters = ((uint32_t)len - data) / spc;
	if (clusters < 65525) {
		fail("The stick is too small for FAT32 (it needs 33 MB).");
		return -1;
	}

	memset(b, 0, sizeof(b));
	b[0] = 0xEB; b[1] = 0x58; b[2] = 0x90;
	memcpy(b + 3, "SXLINUX ", 8);
	put16(b + 11, 512);
	b[13] = spc;
	put16(b + 14, res);
	b[16] = 2;				/* FATs */
	b[21] = 0xF8;				/* fixed disk */
	put16(b + 24, 63);
	put16(b + 26, 255);
	put32(b + 28, START);			/* hidden sectors */
	put32(b + 32, (uint32_t)len);
	put32(b + 36, fatsz);
	put32(b + 44, 2);			/* root folder's cluster */
	put16(b + 48, 1);			/* FSInfo */
	put16(b + 50, 6);			/* backup boot sector */
	b[64] = 0x80;
	b[66] = 0x29;
	rnd(b + 67, 4);				/* volume serial number */
	memset(b + 71, ' ', 11);
	memcpy(b + 71, name[0] ? name : "NO NAME", strlen(name[0] ? name : "NO NAME"));
	memcpy(b + 82, "FAT32   ", 8);
	b[90] = 0xCD; b[91] = 0x18;		/* not bootable: INT 18h */
	b[510] = 0x55; b[511] = 0xAA;

	memset(fs, 0, sizeof(fs));
	put32(fs, 0x41615252);
	put32(fs + 484, 0x61417272);
	put32(fs + 488, clusters - 1);		/* free: all but the root */
	put32(fs + 492, 3);			/* next free */
	put32(fs + 508, 0xAA550000);

	say("Making FAT32...");
	if (wr_zero(START, res, NULL) < 0 ||
	    wr(START, b, 1) < 0 || wr(START + 1, fs, 1) < 0 ||
	    wr(START + 6, b, 1) < 0 || wr(START + 7, fs, 1) < 0)
		return -1;
	if (wr_zero(START + res, 2 * (uint64_t)fatsz, "Making FAT32...") < 0)
		return -1;
	memset(f, 0, sizeof(f));
	put32(f, 0x0FFFFFF8);
	put32(f + 4, 0x0FFFFFFF);
	put32(f + 8, 0x0FFFFFFF);		/* the root folder: one cluster */
	for (i = 0; i < 2; i++)
		if (wr(START + res + (uint64_t)i * fatsz, f, 1) < 0)
			return -1;
	if (wr_zero(START + data, spc, NULL) < 0)
		return -1;
	if (name[0]) {				/* the label, as the root's first entry */
		memset(f, 0, sizeof(f));
		memset(f, ' ', 11);
		memcpy(f, name, strlen(name));
		f[11] = 0x08;
		if (wr(START + data, f, 1) < 0)
			return -1;
	}
	return 0;
}

/* ---------- ext2 ---------- */

static int make_ext2(void)
{
	char ratio[12];
	int pid, st, i;

	/* the kernel reads the new table and makes /dev/usba1 */
	if (ioctl(fd, BLKRRPART) < 0) {
		fail("The stick's new table can't be read back. Take it out and try again.");
		return -1;
	}
	for (i = 0; i < 50 && access("/dev/usba1", F_OK) < 0; i++)
		usleep(100000);
	snprintf(ratio, sizeof(ratio), "%d",
	         part_len() < 2 * 1024 * 1024 ? 65536 : 262144);
	say("Making ext2... (this takes a minute)");
	pid = fork();
	if (pid == 0) {
		int nul = open("/dev/null", O_WRONLY);

		if (nul >= 0) {
			dup2(nul, 1);
			dup2(nul, 2);
		}
		execlp("mke2fs", "mke2fs", "-F", "-I", "128", "-i", ratio, "-m", "0",
		       "-L", name, "/dev/usba1", (char *)NULL);
		_exit(127);
	}
	if (pid < 0 || waitpid(pid, &st, 0) < 0 || !WIFEXITED(st) || WEXITSTATUS(st)) {
		fail(pid > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 127 ?
		    "mke2fs isn't on this card." : "Making ext2 didn't work.");
		return -1;
	}
	return 0;
}

/* ---------- formatting ---------- */

static int format(const char *dev)
{
	struct stat st;
	uint64_t bytes = 0;
	int r, file;
	char buf[80];

	told = 0;
	if (!strcmp(dev, "/dev/usba") && usb_mounted()) {
		const char *m;

		say("Ejecting the stick first...");
		if ((m = usb_eject()) != NULL) {
			say(m);
			return -1;
		}
	}
	fd = open(dev, O_RDWR);
	if (fd < 0) {
		say(errno == ENOMEDIUM ? "No USB stick found. Plug one in and try again." :
		    errno == EIO ? "The USB stick doesn't answer. Take it out and put it back in." :
		    "There is no USB chip (or no USB driver) on this computer.");
		return -1;
	}
	file = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
	if (file)
		bytes = st.st_size;
	else if (ioctl(fd, BLKGETSIZE64, &bytes) < 0)
		bytes = 0;
	nsect = bytes / 512;
	if (nsect < 2 * 65536) {		/* 64 MB */
		say("The stick is too small (or its size can't be read).");
		close(fd);
		return -1;
	}
	if (file && ext2) {
		say("ext2 needs the real stick, not an image.");
		close(fd);
		return -1;
	}
	say("Writing the partition table...");
	r = write_table();
	if (r == 0)
		r = ext2 ? (fsync(fd), make_ext2()) : make_fat32();
	if (r == 0 && fsync(fd) < 0)
		r = -1;
	if (r == 0 && !file && !ext2)
		ioctl(fd, BLKRRPART);		/* so /dev/usba1 is the new one */
	if (r < 0 && !told)
		say(errno == EIO ? "Writing to the stick failed. Is it write-protected?" :
		    "Formatting didn't work.");
	close(fd);
	fd = -1;
	if (r == 0) {
		snprintf(buf, sizeof(buf), "Done: the stick is %s now.", ext2 ? "ext2" : "FAT32");
		say(buf);
	}
	sync();
	return r;
}

/* ---------- the window ---------- */

static void fill(GR_COLOR col, int x, int y, int wd, int ht)
{
	GrSetGCForeground(gc, col);
	GrFillRect(win, gc, x, y, wd, ht);
}

static void line(GR_COLOR col, int x0, int y0, int x1, int y1)
{
	GrSetGCForeground(gc, col);
	GrLine(win, gc, x0, y0, x1, y1);
}

static void box3d(int x, int y, int wd, int ht, GR_COLOR tl, GR_COLOR br)
{
	line(tl, x, y, x + wd - 1, y);
	line(tl, x, y, x, y + ht - 1);
	line(br, x, y + ht - 1, x + wd - 1, y + ht - 1);
	line(br, x + wd - 1, y, x + wd - 1, y + ht - 1);
}

static void raised(int x, int y, int wd, int ht)
{
	box3d(x, y, wd, ht, C_WHITE, C_BLACK);
	box3d(x + 1, y + 1, wd - 2, ht - 2, C_FACE, C_DKGRAY);
}

static void sunken(int x, int y, int wd, int ht)
{
	box3d(x, y, wd, ht, C_DKGRAY, C_WHITE);
	box3d(x + 1, y + 1, wd - 2, ht - 2, C_BLACK, C_FACE);
}

static int text_width(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, strlen(s), GR_TFASCII, &w, &h, &b);
	return w;
}

static void text(GR_COLOR col, int x, int y, const char *s)
{
	GrSetGCForeground(gc, col);
	GrText(win, gc, x, y, (void *)s, strlen(s), GR_TFASCII | GR_TFTOP);
}

static void button(int x, int y, int wd, const char *label)
{
	fill(C_FACE, x, y, wd, BTN_H);
	raised(x, y, wd, BTN_H);
	text(C_BLACK, x + (wd - text_width(label)) / 2, y + (BTN_H - font_h) / 2, label);
}

static void radio(int x, int y, int on, const char *label)
{
	fill(C_FACE, x, y, WIN_W - x - 8, RADIO_H);
	sx_radio(win, gc, x, y + (RADIO_H - 12) / 2, on);
	text(C_BLACK, x + 20, y + (RADIO_H - font_h) / 2, label);
}

static void draw_status(void)
{
	fill(C_FACE, 0, STAT_Y, WIN_W, WIN_H - STAT_Y);
	sunken(2, STAT_Y + 1, WIN_W - 4, WIN_H - STAT_Y - 2);
	text(C_BLACK, 6, STAT_Y + (WIN_H - STAT_Y - font_h) / 2, status);
}

static void say(const char *s)
{
	if (text_mode) {
		printf("%s\n", s);
		fflush(stdout);
		return;
	}
	strncpy(status, s, sizeof(status) - 1);
	status[sizeof(status) - 1] = '\0';
	draw_status();
	GrFlush();
}

static void draw_choices(void)
{
	radio(24, TAB_Y + 18, !gpt, "MS-DOS (every computer reads it)");
	radio(24, TAB_Y + 18 + RADIO_H, gpt, "GPT (what new computers make)");
	radio(24, FS_Y + 18, !ext2, "FAT32 (Windows, Mac and Linux)");
	radio(24, FS_Y + 18 + RADIO_H, ext2, "ext2 (Linux only)");
}

static void draw_name(void)
{
	sunken(NAME_X, NAME_Y, NAME_W, 22);
	field_draw(&nf, win, NAME_X + 2, NAME_Y + 2, NAME_W - 4, 18, !done);
}

static void draw_buttons(void)
{
	fill(C_FACE, 0, BTN_Y, WIN_W, BTN_H);
	if (!done)
		button(WIN_W - 2 * BTN_W - 18, BTN_Y, BTN_W, armed ? "Erase" : "Format");
	button(WIN_W - BTN_W - 10, BTN_Y, BTN_W, done ? "Close" : "Cancel");
}

static void draw_all(void)
{
	if (in_paint(0, 0, WIN_W, NAME_Y)) {
		fill(C_FACE, 0, 0, WIN_W, NAME_Y);
		text(C_BLACK, 12, 8, "Everything on the USB stick will be erased.");
		if (size_text[0])
			text(C_BLACK, 12, 8 + font_h + 2, size_text);
		text(C_BLACK, 12, TAB_Y, "Partition table:");
		text(C_BLACK, 12, FS_Y, "File system:");
		draw_choices();
	}
	if (in_paint(0, NAME_Y, WIN_W, BTN_Y - NAME_Y)) {
		fill(C_FACE, 0, NAME_Y, WIN_W, BTN_Y - NAME_Y);
		text(C_BLACK, 12, NAME_Y + (22 - font_h) / 2, "Name:");
		draw_name();
	}
	if (in_paint(0, BTN_Y, WIN_W, BTN_H))
		draw_buttons();
	if (in_paint(0, STAT_Y, WIN_W, WIN_H - STAT_Y))
		draw_status();
}

/* the stick's size, so the user sees which stick it is */
static void find_size(void)
{
	uint64_t bytes;
	int f = open("/dev/usba", O_RDONLY);

	if (f < 0) {
		strcpy(status, errno == ENOMEDIUM ? "No USB stick found. Plug one in." :
		       access("/dev/usba", F_OK) ? "This computer has no USB stick driver." :
		       "The USB stick doesn't answer.");
		return;
	}
	if (ioctl(f, BLKGETSIZE64, &bytes) == 0) {
		if (bytes >= 1000000000ULL)
			snprintf(size_text, sizeof(size_text), "The stick holds %u.%u GB.",
			         (unsigned)(bytes / 1000000000ULL),
			         (unsigned)(bytes / 100000000ULL % 10));
		else
			snprintf(size_text, sizeof(size_text), "The stick holds %u MB.",
			         (unsigned)(bytes / 1000000ULL));
	}
	close(f);
}

static void quit(void)
{
	GrClose();
	exit(0);
}

static void set_choice(int *what, int v)
{
	if (*what != v) {
		*what = v;
		armed = 0;
		draw_choices();
		draw_buttons();
	}
}

static void do_format(void)
{
	if (done)
		return;
	if (!armed) {
		armed = 1;
		draw_buttons();
		say("Erase everything on the stick? Click Erase to go on.");
		return;
	}
	armed = 0;
	status[0] = '\0';
	if (format("/dev/usba") == 0) {
		done = 1;
		draw_name();
	}
	draw_buttons();
}

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y;

	GrSetFocus(win);
	if (!done && in_rect(x, y, 20, TAB_Y + 18, WIN_W - 40, 2 * RADIO_H))
		set_choice(&gpt, y >= TAB_Y + 18 + RADIO_H);
	else if (!done && in_rect(x, y, 20, FS_Y + 18, WIN_W - 40, 2 * RADIO_H))
		set_choice(&ext2, y >= FS_Y + 18 + RADIO_H);
	else if (!done && in_rect(x, y, NAME_X, NAME_Y, NAME_W, 22)) {
		field_click(&nf, x - NAME_X - 2);
		draw_name();
	} else if (in_rect(x, y, WIN_W - 2 * BTN_W - 18, BTN_Y, BTN_W, BTN_H))
		do_format();
	else if (in_rect(x, y, WIN_W - BTN_W - 10, BTN_Y, BTN_W, BTN_H))
		quit();
}

static void key(int ch)
{
	if (ch == MWKEY_ESCAPE || ch == 27)
		quit();
	if (ch == MWKEY_ENTER || ch == '\r' || ch == '\n') {
		if (done)
			quit();
		do_format();
		return;
	}
	if (done)
		return;
	if (ch >= 'a' && ch <= 'z')		/* FAT labels are upper case */
		ch = toupper(ch);
	if (field_key(&nf, ch, "*?.,;:/\\|+=<>[]\"")) {
		char *p;

		for (p = name; *p; p++)		/* what was pasted, too */
			*p = toupper((unsigned char)*p);
		if (armed) {
			armed = 0;
			draw_buttons();
		}
		draw_name();
	}
}

static int usage(void)
{
	fprintf(stderr, "usage: sxformat              the window\n"
	        "       sxformat -t [-g] [-e] [-n NAME] [DEVICE]\n");
	return 2;
}

static int text_main(int argc, char **argv)
{
	const char *dev = "/dev/usba";
	int i;

	text_mode = 1;
	for (i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "-g"))
			gpt = 1;
		else if (!strcmp(argv[i], "-e"))
			ext2 = 1;
		else if (!strcmp(argv[i], "-n") && i + 1 < argc) {
			strncpy(name, argv[++i], NAME_MAX_LEN);
			name[NAME_MAX_LEN] = '\0';
		} else if (argv[i][0] != '-')
			dev = argv[i];
		else
			return usage();
	}
	for (i = 0; name[i]; i++)
		name[i] = toupper((unsigned char)name[i]);
	return format(dev) == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
	GR_EVENT ev;

	if (argc > 1 && !strcmp(argv[1], "-t"))
		return text_main(argc, argv);
	if (argc > 1)
		return usage();

	if (GrOpen() < 0) {
		fprintf(stderr, "sxformat: can't open Nano-X\n");
		return 1;
	}
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	{
		GR_SIZE w, h, b;

		GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
		font_h = h;
	}
	field_init(&nf, name, NAME_MAX_LEN, 1);
	find_size();
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE,
	                    "Format USB Stick", GR_ROOT_WINDOW_ID, -1, -1,
	                    WIN_W, WIN_H, C_FACE);
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN |
	               GR_EVENT_MASK_CLOSE_REQ);
	GrMapWindow(win);
	GrSetFocus(win);

	for (;;) {
		if (ex_on)
			GrGetNextEventTimeout(&ev, EXPOSE_WAIT);
		else
			GrGetNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_TIMEOUT:
			expose_paint(draw_all);
			break;
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.wid == win)
				expose_add(&ev.exposure);
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			click(&ev.button);
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			key(ev.keystroke.ch);
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			quit();
		}
	}
}
