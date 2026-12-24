/*
 * sxopl.h - desktop sounds and FM notes on the Book386's FM chip (an OPL3,
 * AdLib compatible, at port 0x388).
 *
 * The chip makes each note itself once it is started, so a program only
 * sets a few things and carries on; nothing waits while a sound plays.
 * The kernel drives the chip (ALSA's AdLib driver, patches/linux/0006):
 * programs open its device, OPL_DEV, and ask for voices and notes with
 * ioctls, so they need neither root nor the chip's ports. Several
 * programs may have it open, and the kernel lets go of a program's held
 * notes when it closes it or ends, however it ends.
 *
 * An OPL3 has 18 voices: a song (the Music Player) uses 0-8, the desktop
 * sounds 9-17, so a sound doesn't disturb a song. An OPL2 has only the
 * first 9.
 *
 * The sounds are short "bell" notes that fade by themselves. A sequence
 * (the start-up tune) is played with short sleeps between its notes, so
 * keep sequences under half a second.
 *
 *   snd_play("error")   start, ding, question, error, stop
 *
 * The setting sxdesk.sound, each user's own (sxuser.h), says "off" to keep
 * the desktop quiet (Settings > Desktop). Without a chip (or in QEMU without -device adlib) programs
 * just stay silent: snd_play looks for it first, once.
 *
 * Used by sxdesk, sxfiles, sxset, the sxsound command (src/sxsound) and
 * the Music Player (src/sxmusic). SX-ELKS's file of this name wrote the
 * ports directly; the sounds are the same.
 */
#ifndef SXOPL_H
#define SXOPL_H

#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <stdlib.h>
#include <sound/asound_fm.h>
#include "sxuser.h"

#define OPL_DEV		"/dev/snd/hwC0D0"
#define SOUND_PREF	"sxdesk.sound"

static int opl_fd = -1;
static int opl_kind;		/* 2 = OPL2, 3 = OPL3 */
static int opl_ready;		/* -1 no chip, 0 not looked yet, 1 ok */

/* open the chip; 0 = it can't be used, opl_why() says why */
static int opl_start(void)
{
	struct snd_dm_fm_info info;

	if (opl_ready)
		return opl_ready > 0;
	opl_ready = -1;
	opl_fd = open(OPL_DEV, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (opl_fd < 0)
		return 0;
	/* a PC's own sound card may have a device of this name */
	if (ioctl(opl_fd, SNDRV_DM_FM_IOCTL_INFO, &info) < 0) {
		close(opl_fd);
		opl_fd = -1;
		errno = ENODEV;
		return 0;
	}
	/* the driver starts an OPL3 in its 18-voice mode, but has to be told
	   so for each voice's left and right outputs to be on */
	opl_kind = ioctl(opl_fd, SNDRV_DM_FM_IOCTL_SET_MODE,
			 SNDRV_DM_FM_MODE_OPL3) == 0 ? 3 : 2;
	opl_ready = 1;
	return 1;
}

/* why opl_start failed, for the user */
static const char *opl_why(void)
{
	if (access(OPL_DEV, F_OK) == 0)
		return "The FM sound chip can't be opened.";
	if (access("/proc/asound", F_OK) < 0)
		return "No sound driver yet: run the System Update.";
	return "No FM sound chip found (port 0x388).";
}

/*
 * Load an instrument into a voice. d is its registers, two operators
 * (the modulator, then the carrier) for each of the first five pairs:
 * m20 c20 m40 c40 m60 c60 m80 c80 me0 ce0 c0 (see the OPL2 data sheet).
 * att: steps of 0.75 dB softer, 0-63.
 */
static void opl_voice(int v, const unsigned char d[11], int att)
{
	struct snd_dm_fm_voice s;
	int op, tl;

	if (opl_ready <= 0)
		return;
	for (op = 0; op < 2; op++) {
		memset(&s, 0, sizeof(s));
		s.op = op;
		s.voice = v;
		s.am = d[op] >> 7;
		s.vibrato = (d[op] >> 6) & 1;
		s.do_sustain = (d[op] >> 5) & 1;
		s.kbd_scale = (d[op] >> 4) & 1;
		s.harmonic = d[op] & 15;
		s.scale_level = d[2 + op] >> 6;
		tl = d[2 + op] & 63;
		if (op || (d[10] & 1))	/* this operator is heard */
			tl += att;
		s.volume = 63 - (tl > 63 ? 63 : tl);
		s.attack = d[4 + op] >> 4;
		s.decay = d[4 + op] & 15;
		s.sustain = d[6 + op] >> 4;
		s.release = d[6 + op] & 15;
		s.waveform = d[8 + op];
		s.feedback = (d[10] >> 1) & 7;
		s.connection = d[10] & 1;
		s.left = s.right = 1;
		ioctl(opl_fd, SNDRV_DM_FM_IOCTL_SET_VOICE, &s);
	}
}

/* start a voice's note (on = 1), change its pitch, or let go of it */
static void opl_key(int v, int fnum, int block, int on)
{
	struct snd_dm_fm_note n;

	if (opl_ready <= 0)
		return;
	memset(&n, 0, sizeof(n));
	n.voice = v;
	n.fnum = fnum;
	n.octave = block;
	n.key_on = on;
	ioctl(opl_fd, SNDRV_DM_FM_IOCTL_PLAY_NOTE, &n);
}

/* F-numbers of C..B at block 4 (C4 = 261.6 Hz) */
static const unsigned short opl_fnum[12] = {
	0x157, 0x16b, 0x181, 0x198, 0x1b0, 0x1ca,
	0x1e5, 0x202, 0x220, 0x241, 0x263, 0x287
};

/*
 * A bell: sharp attack, and neither operator sustains, so it fades on its
 * own (no key-off needed). The modulator runs at 7 times the note for the
 * bell's shimmer.
 */
static const unsigned char opl_bell[11] = {
	0x07, 0x01, 0x1c, 0x04, 0xf4, 0xf3, 0x55, 0x35, 0, 0, 0x06
};

/* play a MIDI note number (60 = middle C) as a bell on the next voice */
static void opl_note(int note)
{
	static int next;
	int v, f, block;

	if (opl_ready <= 0)
		return;
	v = next + (opl_kind == 3 ? 9 : 0);
	next = (next + 1) % 9;
	f = opl_fnum[note % 12];
	block = note / 12 - 1;		/* the table is octave 4 at block 4 */
	if (block < 0)
		block = 0;
	if (block > 7)
		block = 7;
	opl_key(v, f, block, 0);	/* restart it if it still rings */
	/* our bell again, every note: on an OPL2 a song's instrument may be
	   in the voice */
	opl_voice(v, opl_bell, 0);
	opl_key(v, f, block, 1);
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
	int fd = open(pref_file(SOUND_PREF), O_RDONLY), n;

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
