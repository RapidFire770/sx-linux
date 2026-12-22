/*
 * sxnetconf.h - the network card's settings and its state, for the
 * desktop's tray icon (sxdesk) and Settings > Network (sxset).
 *
 * The settings are /etc/sxnet.conf, "name=value" lines that the sxnet
 * script (/usr/bin/sxnet, run by rcS at start-up and by Settings after a
 * change) reads:
 *	mode=dhcp|manual
 *	address= mask= router= dns1= dns2=	(manual)
 * Without the file the router gives the address (DHCP).
 *
 * Is it connected? The card's driver can't tell whether a cable is in,
 * so this asks the way that works with any card: net_poke() sends the
 * router one byte (UDP port 9, which means "throw it away"), for which
 * Linux must know the router's hardware address and asks for it (ARP).
 * net_info() then finds in /proc/net/arp whether the router answered.
 * sxnet makes Linux forget an answer after 10 seconds.
 */
#ifndef SXNETCONF_H
#define SXNETCONF_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define NET_IF		"eth0"
#define NET_CONF	"/etc/sxnet.conf"
#define NET_SCRIPT	"/usr/bin/sxnet"
#define NET_FN		static __attribute__((unused))

/* the addresses, in the order Settings shows them */
enum { NA_ADDR, NA_MASK, NA_ROUTER, NA_DNS1, NA_DNS2, NADDRS };

struct netconf {
	int manual;
	char a[NADDRS][16];
};

static const char *const net_keys[NADDRS] = {
	"address", "mask", "router", "dns1", "dns2" };

NET_FN void netconf_load(struct netconf *c)
{
	FILE *f = fopen(NET_CONF, "r");
	char line[64], *v;
	int i;

	memset(c, 0, sizeof(*c));
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = '\0';
		v = strchr(line, '=');
		if (!v)
			continue;
		*v++ = '\0';
		if (!strcmp(line, "mode"))
			c->manual = !strcmp(v, "manual");
		for (i = 0; i < NADDRS; i++)
			if (!strcmp(line, net_keys[i]) && strlen(v) < sizeof(c->a[0]))
				strcpy(c->a[i], v);
	}
	fclose(f);
}

NET_FN int netconf_save(const struct netconf *c)
{
	FILE *f = fopen(NET_CONF ".new", "w");
	int i;

	if (!f)
		return -1;
	fprintf(f, "mode=%s\n", c->manual ? "manual" : "dhcp");
	for (i = 0; i < NADDRS; i++)
		fprintf(f, "%s=%s\n", net_keys[i], c->a[i]);
	fchmod(fileno(f), 0644);
	if (fclose(f))
		return -1;
	return rename(NET_CONF ".new", NET_CONF);
}

/* "192.168.1.20" as a number, or -1 if it isn't four numbers up to 255 */
NET_FN long long net_number(const char *s)
{
	long long v = 0;
	int i, n, d;

	for (i = 0; i < 4; i++) {
		n = 0;
		for (d = 0; *s >= '0' && *s <= '9' && d < 3; d++)
			n = n * 10 + *s++ - '0';
		if (!d || n > 255 || *s != (i < 3 ? '.' : '\0'))
			return -1;
		s++;
		v = v << 8 | n;
	}
	return v;
}

struct netinfo {
	int card;			/* there is one, and it is on */
	char a[NADDRS][16];		/* in use now, "" for none */
	char mac[20];
	unsigned long rx, tx;		/* bytes since start-up */
	int router_ok;			/* 1 answers, 0 doesn't, -1 not known */
};

/* a line of a small file */
static void net_line(const char *path, char *buf, int size)
{
	FILE *f = fopen(path, "r");

	buf[0] = '\0';
	if (!f)
		return;
	if (!fgets(buf, size, f))
		buf[0] = '\0';
	fclose(f);
	buf[strcspn(buf, "\r\n")] = '\0';
}

static void net_ioctl(int s, int req, char *out)
{
	struct ifreq r;

	memset(&r, 0, sizeof(r));
	strcpy(r.ifr_name, NET_IF);
	if (ioctl(s, req, &r) == 0)
		snprintf(out, 16, "%s",
			 inet_ntoa(((struct sockaddr_in *)&r.ifr_addr)->sin_addr));
}

/* what the card has now; all = 0 leaves out what only a panel shows */
NET_FN void net_info(struct netinfo *v, int all)
{
	char line[160], ifn[16], s1[24], s2[24];
	unsigned long dest, gw;
	struct ifreq r;
	struct in_addr ia;
	unsigned fl;
	FILE *f;
	int s, n;

	memset(v, 0, sizeof(*v));
	v->router_ok = -1;
	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0)
		return;
	memset(&r, 0, sizeof(r));
	strcpy(r.ifr_name, NET_IF);
	v->card = ioctl(s, SIOCGIFFLAGS, &r) == 0 && (r.ifr_flags & IFF_UP);
	if (v->card) {
		net_ioctl(s, SIOCGIFADDR, v->a[NA_ADDR]);
		if (v->a[NA_ADDR][0])
			net_ioctl(s, SIOCGIFNETMASK, v->a[NA_MASK]);
	}
	close(s);

	/* the default route: "eth0 00000000 0101A8C0 ..." */
	f = fopen("/proc/net/route", "r");
	while (f && fgets(line, sizeof(line), f))
		if (sscanf(line, "%15s %lx %lx", ifn, &dest, &gw) == 3 &&
		    !strcmp(ifn, NET_IF) && !dest && gw) {
			ia.s_addr = gw;
			snprintf(v->a[NA_ROUTER], 16, "%s", inet_ntoa(ia));
			break;
		}
	if (f)
		fclose(f);
	/* "192.168.1.1  0x1  0x2  52:54:..." : flag 2 is an answer */
	if (v->a[NA_ROUTER][0]) {
		f = fopen("/proc/net/arp", "r");
		while (f && fgets(line, sizeof(line), f))
			if (sscanf(line, "%23s %23s %x", s1, s2, &fl) == 3 &&
			    !strcmp(s1, v->a[NA_ROUTER]))
				v->router_ok = (fl & 2) != 0;
		if (f)
			fclose(f);
	}
	if (!all)
		return;
	n = NA_DNS1;
	f = fopen("/etc/resolv.conf", "r");
	while (f && n < NADDRS && fgets(line, sizeof(line), f))
		if (sscanf(line, "nameserver %15s", v->a[n]) == 1)
			n++;
	if (f)
		fclose(f);
	net_line("/sys/class/net/" NET_IF "/address", v->mac, sizeof(v->mac));
	net_line("/sys/class/net/" NET_IF "/statistics/rx_bytes", line, sizeof(line));
	v->rx = strtoul(line, NULL, 10);
	net_line("/sys/class/net/" NET_IF "/statistics/tx_bytes", line, sizeof(line));
	v->tx = strtoul(line, NULL, 10);
}

/* make Linux look for the router; the next net_info() knows more */
NET_FN void net_poke(const struct netinfo *v)
{
	struct sockaddr_in a;
	int s;

	if (!v->a[NA_ROUTER][0])
		return;
	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0)
		return;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(9);
	a.sin_addr.s_addr = inet_addr(v->a[NA_ROUTER]);
	sendto(s, "", 1, MSG_DONTWAIT, (struct sockaddr *)&a, sizeof(a));
	close(s);
}

enum { NET_NOCARD, NET_NOADDR, NET_NOROUTER, NET_OK };

NET_FN int net_state(const struct netinfo *v)
{
	if (!v->card)
		return NET_NOCARD;
	if (!v->a[NA_ADDR][0])
		return NET_NOADDR;
	return v->router_ok == 0 ? NET_NOROUTER : NET_OK;
}

/* the state in a few words, and what may be wrong */
NET_FN const char *net_words(int state)
{
	static const char *const w[] = {
		"No network card", "Not connected", "Not connected", "Connected" };

	return w[state];
}

NET_FN const char *net_why(int state)
{
	static const char *const w[] = {
		"This computer's network card isn't found.",
		"No address from the router. Is the cable in?",
		"The router doesn't answer. Is the cable in?", "" };

	return w[state];
}

#endif
