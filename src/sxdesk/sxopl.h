/*
 * sxopl.h - desktop sounds on the Book386's FM chip (an OPL3, AdLib
 * compatible, at port 0x388).
 *
 * The chip makes each note itself once it is started, so a program only
 * writes a few registers and carries on; nothing waits while a sound
 * plays. ELKS lets programs use I/O ports directly, so no driver is
 * needed. The chip is used in its OPL2 (AdLib) mode, which every OPL3
 * also has.
 *
 * The sounds are short "bell" notes that fade by themselves. Each note
 * loads the bell into its channel first, because other programs (the
 * Music Player) leave their own instruments there. A sequence
 * (the start-up tune) is played with short sleeps between its notes, so
 * keep sequences under half a second.
 *
 *   snd_play("error")   start, ding, question, error, stop
 *
 * /etc/sxdesk.sound says "off" to keep the desktop quiet (Settings >
 * Desktop). Programs that have no chip (or QEMU without -device adlib)
 * just stay silent: snd_play checks for the chip first, once.
 *
 * Used by sxdesk, sxfiles and the sxsound command (src/sxsound).
 */
#ifndef SXOPL_H
#define SXOPL_H

#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <stdlib.h>

#define OPL_PORT	0x388
#define SOUND_FILE	"/etc/sxdesk.sound"

#ifdef __ia16__
static unsigned char opl_inb(unsigned port)
{
	unsigned char v;

	__asm__ volatile ("inb %%dx,%%al" : "=a" (v) : "d" (port));
	return v;
}

static void opl_outb(unsigned char v, unsigned port)
{
	__asm__ volatile ("outb %%al,%%dx" : : "a" (v), "d" (port));
}
#elif defined(SXLINUX)
#include <sys/io.h>
/*
 * Linux: root may use the ports once ioperm allows them. A user's
 * desktop can't ask for them, but sxlogin (root) did before it started
 * the desktop, and ioperm is kept across fork and exec: SXOPL_PORTS says
 * so.
 */
static int opl_ports(void)
{
	static int ok;

	if (!ok)
		ok = ioperm(OPL_PORT, 2, 1) == 0 || getenv("SXOPL_PORTS") ? 1 : -1;
	return ok > 0;
}

static unsigned char opl_inb(unsigned port)
{
	return opl_ports() ? inb(port) : 0xff;
}

static void opl_outb(unsigned char v, unsigned port)
{
	if (opl_ports())
		outb(v, port);
}
#else			/* host preview: no chip */
static unsigned char opl_inb(unsigned port) { (void)port; return 0xff; }
static void opl_outb(unsigned char v, unsigned port) { (void)v; (void)port; }
#endif

/*
 * The OPL2 needs 3.3 us after the register number and 23 us after the
 * value; each read of the status port takes about 1 us on the ISA bus.
 */
static void opl_write(int reg, int val)
{
	int i;

	opl_outb(reg, OPL_PORT);
	for (i = 0; i < 6; i++)
		opl_inb(OPL_PORT);
	opl_outb(val, OPL_PORT + 1);
	for (i = 0; i < 35; i++)
		opl_inb(OPL_PORT);
}

/*
 * The usual AdLib test: start timer 1 and see its flag come up in the
 * status port. 0 = no chip, 2 = OPL2, 3 = OPL3 (whose status port reads
 * 0 in the low bits, where an OPL2 reads 6).
 */
static int opl_detect(void)
{
	int s1, s2, i;

	opl_write(4, 0x60);		/* reset both timers */
	opl_write(4, 0x80);		/* and the flags */
	s1 = opl_inb(OPL_PORT);
	opl_write(2, 0xff);		/* timer 1: 80 us */
	opl_write(4, 0x21);		/* start it */
	for (i = 0; i < 200; i++)	/* wait well over 80 us */
		opl_inb(OPL_PORT);
	s2 = opl_inb(OPL_PORT);
	opl_write(4, 0x60);
	opl_write(4, 0x80);
	if ((s1 & 0xe0) != 0 || (s2 & 0xe0) != 0xc0)
		return 0;
	return (s2 & 0x06) ? 2 : 3;
}

/* the modulator operator of each of the 9 channels; the carrier is +3 */
static const unsigned char opl_op[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };

/* F-numbers of C..B at block 4 (C4 = 261.6 Hz) */
static const unsigned short opl_fnum[12] = {
	0x157, 0x16b, 0x181, 0x198, 0x1b0, 0x1ca,
	0x1e5, 0x202, 0x220, 0x241, 0x263, 0x287
};

/* a bell: sharp attack, fades on its own (no key-off needed) */
static void opl_bell(int ch)
{
	int m = opl_op[ch];

	opl_write(0x20 + m, 0x07);	/* modulator: x7 for the bell's shimmer */
	opl_write(0x40 + m, 0x1c);	/* fairly soft */
	opl_write(0x60 + m, 0xf4);
	opl_write(0x80 + m, 0x55);
	opl_write(0xe0 + m, 0);
	opl_write(0x23 + m, 0x01);	/* carrier: not sustained, so it fades */
	opl_write(0x43 + m, 0x04);	/* loudness of the note */
	opl_write(0x63 + m, 0xf3);
	opl_write(0x83 + m, 0x35);
	opl_write(0xe3 + m, 0);
	opl_write(0xc0 + ch, 0x36);	/* feedback 3, FM; both speakers on an OPL3 */
}

static int opl_ready;			/* -1 no chip, 0 not looked yet, 1 ok */
static int opl_next;			/* the channel for the next note */

static int opl_start(void)
{
	int ch;

	if (opl_ready)
		return opl_ready > 0;
	opl_ready = -1;
	if (!opl_detect())
		return 0;
	for (ch = 0; ch < 9; ch++)
		opl_write(0xb0 + ch, 0);	/* all keys off */
	opl_ready = 1;
	return 1;
}

/*
 * Before each sound: put back the chip-wide settings. Another program (the
 * Music Player) may have changed them, e.g. turned on the drum mode.
 */
static void opl_setup(void)
{
	opl_write(1, 0x20);		/* allow waveform select */
	opl_write(8, 0);
	opl_write(0xbd, 0);		/* melodic mode, no drums */
}

/* play a MIDI note number (60 = middle C) on the next free-ish channel */
static void opl_note(int note)
{
	int ch = opl_next, oct = note / 12 - 1, f, block;

	opl_next = (opl_next + 1) % 9;
	f = opl_fnum[note % 12];
	block = oct;			/* the table is octave 4 at block 4 */
	if (block < 0)
		block = 0;
	if (block > 7)
		block = 7;
	opl_write(0xb0 + ch, 0);	/* restart it if it still rings */
	/*
	 * Our bell again, every note: the Music Player leaves its own
	 * instruments in the channels, held ones among them, and a held note
	 * we never key off rang on until the power went (on Shut Down).
	 */
	opl_bell(ch);
	opl_write(0xa0 + ch, f & 0xff);
	opl_write(0xb0 + ch, 0x20 | (block << 2) | (f >> 8));
}

static void opl_sleep_ms(int ms)
{
	struct timeval tv;

	tv.tv_sec = 0;
	tv.tv_usec = ms * 1000L;
	select(0, NULL, NULL, NULL, &tv);
}

/*
 * The sounds: notes (MIDI numbers), 0 = wait 60 ms, -1 = the end.
 * Notes next to each other sound together (a chord).
 */
static const struct {
	const char *name;
	signed char notes[12];
} snd_list[] = {
	{ "start",    { 72, 0, 76, 0, 79, 0, 84, 79, -1 } },
	{ "ding",     { 88, -1 } },
	{ "question", { 79, 0, 0, 84, -1 } },
	{ "error",    { 57, 60, 0, 0, 53, 57, -1 } },
	{ "stop",     { 84, 0, 79, 0, 76, 0, 72, 60, -1 } },
};

/* is the desktop allowed to make sounds? (Settings > Desktop) */
static int snd_on(void)
{
	char buf[4];
	int fd = open(SOUND_FILE, O_RDONLY), n;

	if (fd < 0)
		return 1;		/* on unless turned off */
	n = read(fd, buf, sizeof(buf));
	close(fd);
	return !(n >= 3 && !strncmp(buf, "off", 3));
}

/* play one of snd_list by name; quietly nothing without a chip */
static void snd_play_always(const char *name)
{
	int i, k;

	for (i = 0; i < (int)(sizeof(snd_list) / sizeof(snd_list[0])); i++) {
		if (strcmp(snd_list[i].name, name))
			continue;
		if (!opl_start())
			return;
		opl_setup();
		for (k = 0; snd_list[i].notes[k] >= 0; k++)
			if (snd_list[i].notes[k])
				opl_note(snd_list[i].notes[k]);
			else
				opl_sleep_ms(60);
		return;
	}
}

static void snd_play(const char *name)
{
	if (snd_on())
		snd_play_always(name);
}

#endif
