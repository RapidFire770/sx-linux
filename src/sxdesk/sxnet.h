/*
 * sxnet.h - open a TCP connection to a server on the network, for the
 * programs that talk to tools/store-server.py on a PC: the Store
 * (sxstore), Backup (sxbackup) and Print (sxprint).
 *
 *   fd = net_server(server, host, sizeof(host));   "host[:port]", 8386
 *   net_write_all(fd, buf, n);                     0, or -1 if cut off
 *   n = net_reply(fd, buf, size, why, sizeof(why)); body bytes so far,
 *                                    or -1 with the server's reason in why
 *   net_code                       the last reply's number, such as 404
 *
 * On ELKS, ktcp gives programs TCP only; names are looked up with
 * in_gethostbyname (an address like 192.168.1.20 works without DNS). The
 * host build (the X11 preview) uses getaddrinfo instead.
 *
 * Include it after <sys/socket.h>, <netinet/in.h>, <arpa/inet.h> (and
 * <netdb.h> on the host).
 */
#ifndef SXNET_H
#define SXNET_H

/* not every program uses every helper */
#define SXNET_FN	static __attribute__((unused))

#ifdef ELKS
static int net_connect(const char *host, int port)
{
	struct sockaddr_in a;
	int fd = socket(AF_INET, SOCK_STREAM, 0);

	if (fd < 0)
		return -1;
	a.sin_family = AF_INET;
	a.sin_port = PORT_ANY;
	a.sin_addr.s_addr = INADDR_ANY;
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0)
		goto error;
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = in_gethostbyname((char *)host);
	if (!a.sin_addr.s_addr)
		goto error;
	if (in_connect(fd, (struct sockaddr *)&a, sizeof(a), 10) < 0)
		goto error;
	return fd;
error:
	close(fd);
	return -1;
}
#else
#include <sys/time.h>

#define NET_CONNECT_SECS	10

static int net_connect(const char *host, int port)
{
	struct addrinfo hints, *res;
	char ps[8];
	int fd;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	snprintf(ps, sizeof(ps), "%d", port);
	if (getaddrinfo(host, ps, &hints, &res))
		return -1;
	fd = socket(AF_INET, SOCK_STREAM, 0);
	/*
	 * Linux keeps trying a PC that doesn't answer for two minutes; the
	 * program can't do anything else meanwhile. SO_SNDTIMEO limits the
	 * connect, then goes back to no limit for the writes.
	 */
	if (fd >= 0) {
		struct timeval tv;

		tv.tv_sec = NET_CONNECT_SECS;
		tv.tv_usec = 0;
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
		if (connect(fd, res->ai_addr, res->ai_addrlen) < 0) {
			close(fd);
			fd = -1;
		} else {
			tv.tv_sec = 0;
			setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
		}
	}
	freeaddrinfo(res);
	return fd;
}
#endif

/* connect to "host[:port]" (port 8386, the store server's); host gets the name */
SXNET_FN int net_server(const char *server, char *host, int hsize)
{
	char *colon;
	int port = 8386;

	strncpy(host, server, hsize - 1);
	host[hsize - 1] = '\0';
	colon = strchr(host, ':');
	if (colon) {
		*colon = '\0';
		port = atoi(colon + 1);
	}
	return net_connect(host, port);
}

SXNET_FN int net_write_all(int fd, const char *p, int n)
{
	int w;

	while (n > 0) {
		w = write(fd, p, n);
		if (w <= 0) {
			if (w < 0 && errno == EINTR)
				continue;
			return -1;
		}
		p += w;
		n -= w;
	}
	return 0;
}

static __attribute__((unused)) int net_code;

/*
 * Read the reply's status line and headers. Whatever of the body came with
 * them is moved to the start of buf; returns its length. If the reply isn't
 * a 200, returns -1 and puts the first line of the server's text (or its
 * status line) in why.
 */
SXNET_FN int net_reply(int fd, char *buf, int size, char *why, int wsize)
{
	int len = 0, n, hlen, code;
	char *p, *e;

	while (len < size - 1 && (n = read(fd, buf + len, size - 1 - len)) > 0) {
		len += n;
		buf[len] = '\0';
		if (strstr(buf, "\r\n\r\n"))
			break;
	}
	buf[len] = '\0';
	net_code = 0;
	p = strstr(buf, "\r\n\r\n");
	if (strncmp(buf, "HTTP/", 5) || !p) {
		snprintf(why, wsize, "The server sent something unexpected");
		return -1;
	}
	hlen = (int)(p - buf) + 4;
	p = strchr(buf, ' ');
	code = net_code = p ? atoi(p + 1) : 0;
	if (code != 200) {
		while (len < size - 1 && (n = read(fd, buf + len, size - 1 - len)) > 0)
			len += n;	/* the rest: the server's own words */
		buf[len] = '\0';
		e = buf + hlen;
		if (!*e) {		/* none: the status line */
			e = p ? p + 1 : buf;
			snprintf(why, wsize, "The server says %s", e);
		} else
			snprintf(why, wsize, "%s", e);
		why[strcspn(why, "\r\n")] = '\0';
		return -1;
	}
	memmove(buf, buf + hlen, len - hlen);
	return len - hlen;
}

#endif
