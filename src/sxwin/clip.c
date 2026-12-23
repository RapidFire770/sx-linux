/*
 * clip.c: the clipboard, part of libnano-X.a. It holds what was cut or
 * copied last, in any program, until the next cut or copy.
 *
 * It is a folder of the user's own, /tmp/.clip-UID, with a file for each
 * form the content comes in (SX_CLIP_TEXT, ... in nano-X.h): Files, for
 * example, gives the names of the copied files, and as text their paths,
 * so they can be pasted into a letter too. A program that pastes takes the
 * form it likes best. Files instead of something in the display server or
 * in the program that copied, because then a paste still works after that
 * program has ended, and a big picture takes no memory: more than CLIP_RAM
 * goes to /var/tmp, on the card (/tmp is a RAM disk of 2 MB).
 *
 * The folder is only for its user (0700), since what is copied may be
 * private. Programs that run as root for a user (Settings, or any with
 * sudo) use that user's clipboard, and as that user: otherwise the user
 * couldn't replace what they leave there, and a link in the folder could
 * make them read a file that the user may not.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nano-X.h"

#define NFORMS		3
#define CLIP_RAM	(384 * 1024L)

static const char *const place[2] = { "/tmp", "/var/tmp" };
static const char *const form_name[NFORMS] = { "text", "picture", "files" };

/* what SxClipAdd() writes, between SxClipNew() and SxClipDone() */
static int out_fd = -1, out_form, out_place, out_bad;
static long out_len;			/* in the file so far */
static char out_buf[2048];
static int out_n;

/* whose clipboard it is */
static uid_t owner(void)
{
	const char *s;
	uid_t u = getuid();

	if (u == 0 && (s = getenv("SUDO_UID")) && atoi(s) > 0)
		u = atoi(s);
	return u;
}

/* be that user for a while; the return value is for leave() */
static int enter(uid_t *was)
{
	*was = geteuid();
	return *was == owner() || seteuid(owner()) == 0;
}

static void leave(uid_t was)
{
	int e = errno;

	if (geteuid() != was && seteuid(was) < 0)
		_exit(1);		/* never: it was that before */
	errno = e;
}

/* the name of a form's file; "new" while it is being written */
static void file_name(char *b, size_t n, int pl, int form, int new)
{
	snprintf(b, n, "%s/.clip-%u/%s%s", place[pl], (unsigned)owner(),
		 form_name[form], new ? ".new" : "");
}

/* is the folder there, and really the user's: anybody can write in /tmp */
static int folder(int pl, int make)
{
	char b[64];
	struct stat st;

	snprintf(b, sizeof(b), "%s/.clip-%u", place[pl], (unsigned)owner());
	if (make)
		mkdir(b, 0700);
	return lstat(b, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == owner() &&
	       !(st.st_mode & 077);
}

static void forget(void)
{
	char b[64];
	int i, k;

	for (i = 0; i < 2; i++) {
		if (!folder(i, 0))
			continue;
		for (k = 0; k < 2 * NFORMS; k++) {
			file_name(b, sizeof(b), i, k / 2, k & 1);
			unlink(b);
		}
	}
}

static int write_all(int fd, const char *p, long n)
{
	while (n > 0) {
		ssize_t k = write(fd, p, n);

		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			return -1;
		p += k;
		n -= k;
	}
	return 0;
}

static int start_file(int pl)
{
	char b[64];

	if (!folder(pl, 1))
		return -1;
	file_name(b, sizeof(b), pl, out_form, 1);
	out_place = pl;
	return open(b, O_RDWR | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
}

/* it got too big for the RAM disk: go on in the other place */
static int move_out(void)
{
	char b[64], t[2048];
	int fd = out_fd, n;
	long left = out_len;

	out_fd = start_file(1);
	if (out_fd < 0 || lseek(fd, 0, SEEK_SET) < 0)
		left = -1;
	while (left > 0) {
		n = read(fd, t, left < (long)sizeof(t) ? left : (long)sizeof(t));
		if (n <= 0 || write_all(out_fd, t, n) < 0) {
			left = -1;
			break;
		}
		left -= n;
	}
	close(fd);
	file_name(b, sizeof(b), 0, out_form, 1);
	unlink(b);
	return left < 0 ? -1 : 0;
}

/* write the n bytes at p to the form's file */
static void put(const char *p, long n)
{
	if (out_bad || !n)
		return;
	if (out_fd >= 0 && out_place == 0) {
		if (out_len + n <= CLIP_RAM && write_all(out_fd, p, n) == 0) {
			out_len += n;
			return;
		}
		if (move_out() < 0) {	/* full, or nearly */
			out_bad = 1;
			return;
		}
	}
	if (out_fd < 0 || write_all(out_fd, p, n) < 0)
		out_bad = 1;
	else
		out_len += n;
}

static void end_form(void)
{
	put(out_buf, out_n);
	out_n = 0;
	if (out_fd >= 0)
		close(out_fd);
	out_fd = -1;
}

/* a cut or copy starts: what was there goes */
void SxClipNew(void)
{
	uid_t was;

	if (out_fd >= 0)
		close(out_fd);
	out_fd = -1;
	out_n = 0;
	out_form = -1;
	out_bad = !enter(&was);
	if (!out_bad)
		forget();
	leave(was);
}

/* len more bytes of the content in that form; one form after the other */
void SxClipAdd(int form, const void *data, long len)
{
	uid_t was;

	if (out_bad)
		return;
	if (form == out_form && out_n + len <= (long)sizeof(out_buf)) {
		memcpy(out_buf + out_n, data, len);
		out_n += len;
		return;
	}
	if (!enter(&was)) {
		out_bad = 1;
		leave(was);
		return;
	}
	if (form != out_form) {
		if (out_form >= 0)
			end_form();
		out_form = form;
		out_len = 0;
		out_fd = start_file(0);
		if (out_fd < 0)
			out_bad = 1;
	}
	put(out_buf, out_n);
	out_n = 0;
	if (len <= (long)sizeof(out_buf)) {
		memcpy(out_buf, data, len);
		out_n = len;
	} else {
		put(data, len);
	}
	leave(was);
}

/* the copy is complete: other programs can paste it from now on. -1 if
 * there wasn't room for it; the clipboard is empty then */
int SxClipDone(void)
{
	char a[64], b[64];
	uid_t was;
	int i, k;

	if (!enter(&was)) {
		leave(was);
		return -1;
	}
	if (out_form >= 0)
		end_form();
	out_form = -1;
	for (i = 0; i < 2; i++)
		for (k = 0; k < NFORMS && !out_bad; k++) {
			file_name(a, sizeof(a), i, k, 1);
			file_name(b, sizeof(b), i, k, 0);
			if (rename(a, b) < 0 && errno != ENOENT)
				out_bad = 1;
		}
	if (out_bad)
		forget();
	leave(was);
	return out_bad ? -1 : 0;
}

/* a file to read the content from, in that form; -1 if there is none. The
 * caller closes it */
int SxClipOpen(int form)
{
	char b[64];
	uid_t was;
	int i, fd = -1;

	if (enter(&was))
		for (i = 0; i < 2 && fd < 0; i++) {
			if (!folder(i, 0))
				continue;
			file_name(b, sizeof(b), i, form, 0);
			fd = open(b, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
		}
	leave(was);
	return fd;
}

/* can it be pasted in that form: for a menu's Paste */
int SxClipHas(int form)
{
	int fd = SxClipOpen(form);

	if (fd >= 0)
		close(fd);
	return fd >= 0;
}

/* the text on the clipboard, at most max bytes of it, with \n line ends;
 * NULL if there is none. The caller frees it */
char *SxClipText(long max)
{
	int fd = SxClipOpen(SX_CLIP_TEXT);
	struct stat st;
	char *s;
	long n, i, k = 0;

	if (fd < 0)
		return NULL;
	if (fstat(fd, &st) == 0 && st.st_size < max)
		max = st.st_size;
	s = malloc(max + 1);
	for (n = 0; s && n < max; n += i)
		if ((i = read(fd, s + n, max - n)) <= 0)
			break;
	close(fd);
	if (!s)
		return NULL;
	for (i = 0; i < n; i++)
		if (s[i] && s[i] != '\r')
			s[k++] = s[i];
	s[k] = '\0';
	return s;
}

/* all of a short copy at once; -1 if it can't be done */
int SxClipPutText(const char *s, long len)
{
	SxClipNew();
	SxClipAdd(SX_CLIP_TEXT, s, len);
	return SxClipDone();
}
