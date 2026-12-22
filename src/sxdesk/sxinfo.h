/*
 * sxinfo.h - facts about this computer and its system, read from /proc
 * and /sys: for Settings > System (sxset) and the sxfetch command, so
 * both say the same.
 *
 *   n = info_get(v, INFO_MAX);	label and text, in the order to show
 *   n = info_disks(d, DISK_MAX);	the mounted file systems on disks
 *
 * What can't be found out is left out. Any user may read all of it.
 */
#ifndef SXINFO_H
#define SXINFO_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define INFO_MAX	14
#define DISK_MAX	5

struct info {
	const char *label;
	char text[72];
};

struct disk {
	char path[24];
	char type[12];
	unsigned long total, avail;	/* in KB */
	int uncounted;			/* avail isn't known */
};

/* the first line of a file, without its end; "" if it can't be read */
static const char *info_line(const char *path, char *buf, int size)
{
	FILE *f = fopen(path, "r");

	buf[0] = '\0';
	if (f) {
		if (!fgets(buf, size, f))
			buf[0] = '\0';
		fclose(f);
	}
	buf[strcspn(buf, "\r\n")] = '\0';
	return buf;
}

/* "key : value" in a file such as /proc/cpuinfo: the value, or "" */
static const char *info_key(const char *path, const char *key, char *buf, int size)
{
	FILE *f = fopen(path, "r");
	int n = strlen(key);
	char line[128], *p;

	buf[0] = '\0';
	if (!f)
		return buf;
	while (fgets(line, sizeof(line), f)) {
		if (strncmp(line, key, n) || !strchr(" \t:", line[n]))
			continue;
		p = strchr(line, ':');
		if (!p)
			continue;
		p += 1 + strspn(p + 1, " \t");
		p[strcspn(p, "\r\n")] = '\0';
		snprintf(buf, size, "%s", p);
		break;
	}
	fclose(f);
	return buf;
}

/* a size in KB as people read it: 512 KB, 13.6 MB, 1.8 GB */
static const char *info_size(unsigned long kb, char *buf, int size)
{
	const char *unit = "MB";
	unsigned long tenths;

	if (kb < 1000) {
		snprintf(buf, size, "%lu KB", kb);
		return buf;
	}
	if (kb >= 1000 * 1024UL) {
		unit = "GB";
		kb /= 1024;
	}
	tenths = (kb * 10 + 512) / 1024;
	if (tenths >= 1000)
		snprintf(buf, size, "%lu %s", (tenths + 5) / 10, unit);
	else
		snprintf(buf, size, "%lu.%lu %s", tenths / 10, tenths % 10, unit);
	return buf;
}

/* the address of a network interface, or "" */
static const char *info_addr(const char *ifname, int req, char *buf, int size)
{
	struct ifreq r;
	int s = socket(AF_INET, SOCK_DGRAM, 0);

	buf[0] = '\0';
	if (s < 0)
		return buf;
	memset(&r, 0, sizeof(r));
	snprintf(r.ifr_name, sizeof(r.ifr_name), "%s", ifname);
	if (ioctl(s, req, &r) == 0)
		snprintf(buf, size, "%s",
			 inet_ntoa(((struct sockaddr_in *)&r.ifr_addr)->sin_addr));
	close(s);
	return buf;
}

#define INFO(l, ...)	do { \
		if (n < max) { \
			v[n].label = l; \
			snprintf(v[n].text, sizeof(v[n].text), __VA_ARGS__); \
			n++; \
		} \
	} while (0)

static int info_get(struct info *v, int max)
{
	char a[72], b[72], c[24];
	struct utsname u;
	unsigned long total, avail, mins;
	int n = 0, k;
	DIR *d;

	/* yymmdd.HHMM: the time of the last change in this system */
	info_line("/etc/sxsys.ver", a, sizeof(a));
	if (strlen(a) == 11 && a[6] == '.')
		INFO("System", "SX-Linux %s (20%.2s-%.2s-%.2s)", a, a, a + 2, a + 4);
	else
		INFO("System", "SX-Linux");
	memset(&u, 0, sizeof(u));
	uname(&u);
	INFO("Kernel", "%s %s (%s)", u.sysname, u.release, u.machine);
	INFO("Name", "%s", u.nodename);
	if (sscanf(info_line("/proc/uptime", a, sizeof(a)), "%lu", &mins) == 1) {
		mins /= 60;
		if (mins >= 24 * 60)
			INFO("Up for", "%lu day%s, %lu h %lu min", mins / 1440,
			     mins < 2880 ? "" : "s", mins / 60 % 24, mins % 60);
		else if (mins >= 60)
			INFO("Up for", "%lu h %lu min", mins / 60, mins % 60);
		else
			INFO("Up for", "%lu min", mins);
	}

	/* a 386 has no name of its own to ask for */
	info_key("/proc/cpuinfo", "cpu family", c, sizeof(c));
	k = atoi(c);
	if (k == 3 || k == 4)
		snprintf(a, sizeof(a), "%d86", k);
	else
		info_key("/proc/cpuinfo", "model name", a, 48);
	info_key("/proc/cpuinfo", "fpu", c, sizeof(c));
	info_key("/proc/cpuinfo", "bogomips", b, 16);
	if (k == 3)
		INFO("Processor", "%s, %s, %s BogoMIPS", a,
		     !strcmp(c, "yes") ? "with a 387" : "no 387", b);
	else
		INFO("Processor", "%s, %s BogoMIPS", a, b);

	total = strtoul(info_key("/proc/meminfo", "MemTotal", a, sizeof(a)), NULL, 10);
	/* what programs could still get: free, and the disk cache */
	avail = strtoul(info_key("/proc/meminfo", "MemFree", a, sizeof(a)), NULL, 10) +
		strtoul(info_key("/proc/meminfo", "Buffers", a, sizeof(a)), NULL, 10) +
		strtoul(info_key("/proc/meminfo", "Cached", a, sizeof(a)), NULL, 10);
	if (total)
		INFO("Memory", "%s, %s free", info_size(total, a, sizeof(a)),
		     info_size(avail < total ? avail : total, b, 24));
	total = strtoul(info_key("/proc/meminfo", "SwapTotal", a, sizeof(a)), NULL, 10);
	if (total)
		INFO("Swap", "%s", info_size(total, a, sizeof(a)));

	INFO("Screen", "VGA, 640 x 480, 16 colours");
	info_line("/sys/block/sda/device/model", a, 48);
	for (k = strlen(a); k > 0 && a[k - 1] == ' '; k--)
		a[k - 1] = '\0';
	total = strtoul(info_line("/sys/block/sda/size", b, sizeof(b)), NULL, 10) / 2;
	if (total)
		INFO("Disk", "%s%s%s", a, a[0] ? ", " : "", info_size(total, b, 24));

	info_addr("eth0", SIOCGIFADDR, a, sizeof(a));
	info_line("/sys/class/net/eth0/address", b, 24);
	if (b[0])
		INFO("Network", "%s (card %s)", a[0] ? a : "no address", b);
	if (access("/dev/snd/hwC0D0", F_OK) == 0)
		INFO("Sound", "FM chip (OPL)");

	k = 0;
	d = opendir("/data/apps");
	if (d) {
		struct dirent *e;

		while ((e = readdir(d)) != NULL) {
			const char *dot = strrchr(e->d_name, '.');
			k += dot && !strcmp(dot, ".app");
		}
		closedir(d);
	}
	if (k)
		INFO("Store", "%d program%s installed", k, k == 1 ? "" : "s");
	return n;
}

/* the size of a disk or a partition ("/dev/usba1") in KB, 0 if unknown */
static unsigned long info_part_kb(const char *dev)
{
	FILE *f = fopen("/proc/partitions", "r");
	char line[96], name[32];
	unsigned long kb = 0, k;

	if (!f)
		return 0;
	while (!kb && fgets(line, sizeof(line), f))
		if (sscanf(line, "%*u %*u %lu %31s", &k, name) == 2 &&
		    !strncmp(dev, "/dev/", 5) && !strcmp(dev + 5, name))
			kb = k;
	fclose(f);
	return kb;
}

/*
 * The file systems on the card and on sticks, from /proc/mounts. A FAT
 * stick's free space isn't asked for: the kernel then reads the stick's
 * whole FAT first, which can take a minute on this USB chip. System
 * Monitor counts it when asked to.
 */
static int info_disks(struct disk *v, int max)
{
	FILE *f = fopen("/proc/mounts", "r");
	char line[256], dev[64], path[64], type[16];
	struct statvfs s;
	int n = 0;

	if (!f)
		return 0;
	while (n < max && fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%63s %63s %15s", dev, path, type) != 3 || dev[0] != '/')
			continue;
		v[n].uncounted = !strncmp(path, "/usb", 4) && !strcmp(type, "vfat");
		if (v[n].uncounted) {
			v[n].total = info_part_kb(dev);
			v[n].avail = 0;
		} else if (statvfs(path, &s) < 0 || !s.f_blocks) {
			continue;
		} else {
			v[n].total = (unsigned long)((double)s.f_blocks * s.f_frsize / 1024);
			v[n].avail = (unsigned long)((double)s.f_bavail * s.f_frsize / 1024);
		}
		snprintf(v[n].path, sizeof(v[n].path), "%s", path);
		snprintf(v[n].type, sizeof(v[n].type), "%s", type);
		n++;
	}
	fclose(f);
	return n;
}

#endif
