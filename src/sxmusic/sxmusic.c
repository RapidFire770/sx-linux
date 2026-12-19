/*
 * sxmusic - the Music Player: plays MIDI files (.mid) on the Book386's FM
 * sound chip (OPL3, AdLib compatible, port 0x388).
 *
 * A Store package (id "music"), not part of the image: its Makefile and
 * build.sh pack it with a few sample songs in /data/lib/music. The window
 * lists the .mid files in /data/music (the user's) and /data/lib/music (the
 * samples); Play, Stop and Next, and it goes on to the next song by itself.
 *
 *   sxmusic               the window
 *   sxmusic FILE.mid      the window, playing FILE (Files opens songs so);
 *                         if a player is open already, it plays FILE
 *   sxmusic -t FILE.mid   no window: play FILE in the Terminal, then exit
 *
 * How it plays: the file is read track by track through small buffers (so
 * any size works in a 64K program). The next event of every track is
 * known; the earliest one is played when its time comes. Times come from
 * gettimeofday, which ELKS counts in 10 ms steps: good enough for music.
 * The window's event wait has a timeout of exactly the time to the next
 * note, so nothing spins.
 *
 * The chip has 9 voices (OPL2 mode). Each MIDI note takes the free voice
 * that has been quiet longest, or the oldest playing one. Instruments are
 * the 16 General MIDI families (piano, organ, guitar, strings, ...), each
 * an FM sound made for this player, plus a few drum sounds for MIDI
 * channel 10. Velocity and channel volume set the loudness; pitch bend
 * works (+-2 semitones).
 *
 * The bar under the list shows how far the song has got. Click it or drag
 * its slider (or press Left/Right for 10 s) to jump: the song is read again
 * from the start without sound ("dry") up to that point, so instruments,
 * volumes and tempo are right when it plays on. The song's length comes
 * from one dry read when it starts.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/time.h>

#include "nano-X.h"
#include "sxopl.h"
#include "sxpaint.h"
#include "sxtheme.h"

#define USER_DIR	"/data/music"
#define PKG_DIR		"/data/lib/music"
#define PID_FILE	"/tmp/sxmusic.pid"	/* the player that is open */
#define REQ_FILE	"/tmp/sxmusic.req"	/* a song for it to play */

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)
#define C_NAVY		GR_RGB(0, 0, 128)

#define WIN_W		340
#define ROW_H		18
#define ROWS		10
#define LIST_Y		26
#define LIST_H		(ROWS * ROW_H + 4)
#define BAR_Y		(LIST_Y + LIST_H + 6)	/* the progress bar */
#define BAR_H		18
#define BAR_X		12
#define BAR_W		(WIN_W - 24)
#define KNOB_W		10
#define BTN_Y		(BAR_Y + BAR_H + 6)
#define BTN_W		90
#define BTN_H		24
#define STAT_Y		(BTN_Y + BTN_H + 8)
#define WIN_H		(STAT_Y + 20)

/* ---------- the song list ---------- */

#define MAXSONG		64
#if SXLINUX
#define NAMELEN		64	/* /data has long names */
#else
#define NAMELEN		16
#endif

#define TITLELEN	28

struct song {
	char name[NAMELEN];	/* file name */
	char dir;		/* 0 = USER_DIR, 1 = PKG_DIR, 2 = the path given */
	char title[TITLELEN];	/* the song's own name, if the file has one */
};

static struct song songs[MAXSONG];
static int nsong, sel, top, cur = -1;	/* cur: the song playing */
static char given[128];			/* a file named on the command line */

/* ---------- MIDI file reading ---------- */

#define MAXTRK		24
#define TBUF		96

struct track {
	long pos, end;			/* what is left of it in the file */
	unsigned long tick;		/* time of its next event */
	unsigned char buf[TBUF];
	unsigned char bp, bn;
	unsigned char rs;		/* running status */
	unsigned char on;
};

static struct track trk[MAXTRK];
static int ntrk, mfd = -1;
static unsigned int division;
static unsigned long tempo;		/* us per quarter note */
static int smpte;			/* the file gives times in frames */
static unsigned long cur_tick, cur_us;	/* time of the last event played */
static long start_ms;			/* clock when the song started */
static int playing;
static int dry;				/* reading ahead without sound (a jump) */
static long total_ms;			/* the song's length */

static int tget(struct track *t)
{
	if (t->bp >= t->bn) {
		int n;

		if (t->pos >= t->end)
			return -1;
		n = t->end - t->pos > TBUF ? TBUF : (int)(t->end - t->pos);
		if (lseek(mfd, t->pos, SEEK_SET) < 0 || read(mfd, t->buf, n) != n)
			return -1;
		t->pos += n;
		t->bp = 0;
		t->bn = n;
	}
	return t->buf[t->bp++];
}

static unsigned long tvlq(struct track *t)
{
	unsigned long v = 0;
	int c, i;

	for (i = 0; i < 4; i++) {
		c = tget(t);
		if (c < 0)
			return 0;
		v = (v << 7) | (c & 0x7f);
		if (!(c & 0x80))
			break;
	}
	return v;
}

static void tskip(struct track *t, unsigned long n)
{
	while (n--)
		if (tget(t) < 0)
			return;
}

/* read the time of a track's next event */
static void tnext(struct track *t)
{
	if (t->pos >= t->end && t->bp >= t->bn) {
		t->on = 0;
		return;
	}
	t->tick += tvlq(t);
}

static unsigned long be(const unsigned char *p, int n)
{
	unsigned long v = 0;

	while (n--)
		v = (v << 8) | *p++;
	return v;
}

/* open a MIDI file and find its tracks; 0 = ok, else what is wrong */
static const char *midi_open(const char *path)
{
	unsigned char h[14];
	long pos, len;

	if (mfd >= 0)
		close(mfd);
	mfd = open(path, O_RDONLY);
	if (mfd < 0)
		return "can't open the file";
	if (read(mfd, h, 14) != 14 || memcmp(h, "MThd", 4))
		return "not a MIDI file";
	len = be(h + 4, 4);
	division = be(h + 12, 2);
	smpte = (division & 0x8000) != 0;
	if (smpte) {	/* frames per second x ticks per frame */
		division = (unsigned)(-(signed char)(division >> 8)) * (division & 0xff);
		tempo = 1000000L;
	} else
		tempo = 500000L;	/* 120 beats a minute until it says */
	if (!division)
		return "not a MIDI file";
	pos = 8 + len;
	ntrk = 0;
	while (ntrk < MAXTRK) {
		lseek(mfd, pos, SEEK_SET);
		if (read(mfd, h, 8) != 8)
			break;
		len = be(h + 4, 4);
		if (!memcmp(h, "MTrk", 4)) {
			struct track *t = &trk[ntrk++];

			t->pos = pos + 8;
			t->end = pos + 8 + len;
			t->bp = t->bn = 0;
			t->tick = 0;
			t->rs = 0;
			t->on = 1;
			tnext(t);
		}
		pos += 8 + len;
	}
	if (!ntrk)
		return "the file has no music in it";
	cur_tick = cur_us = 0;
	return NULL;
}

/* ---------- the FM voices ---------- */

/* m20 c20 m40 c40 m60 c60 m80 c80 me0 ce0 c0 (see the OPL2 data sheet) */
static const unsigned char patch[16 + 5][11] = {
	{ 0x01, 0x01, 0x1b, 0x00, 0xf2, 0xf2, 0x54, 0x55, 0, 0, 0x06 }, /* piano */
	{ 0x07, 0x01, 0x20, 0x00, 0xf5, 0xf3, 0x55, 0x55, 0, 0, 0x06 }, /* bells */
	{ 0x22, 0x21, 0x12, 0x02, 0xf0, 0xf0, 0x07, 0x07, 0, 0, 0x01 }, /* organ */
	{ 0x01, 0x01, 0x1e, 0x00, 0xf4, 0xf2, 0x66, 0x45, 1, 0, 0x08 }, /* guitar */
	{ 0x00, 0x01, 0x14, 0x00, 0xf5, 0xf3, 0x57, 0x46, 0, 0, 0x08 }, /* bass */
	{ 0x21, 0x21, 0x1a, 0x00, 0x71, 0x62, 0x15, 0x16, 0, 0, 0x0c }, /* strings */
	{ 0x21, 0x21, 0x1c, 0x00, 0x61, 0x52, 0x15, 0x16, 0, 0, 0x0c }, /* ensemble */
	{ 0x21, 0x21, 0x16, 0x00, 0x82, 0x92, 0x15, 0x16, 0, 0, 0x0e }, /* brass */
	{ 0x31, 0x21, 0x1c, 0x00, 0xa1, 0x92, 0x14, 0x16, 0, 0, 0x0a }, /* reed */
	{ 0x21, 0x21, 0x2c, 0x00, 0x81, 0x91, 0x16, 0x17, 0, 0, 0x02 }, /* flute */
	{ 0x21, 0x21, 0x10, 0x00, 0xf1, 0xf1, 0x05, 0x06, 0, 0, 0x0c }, /* lead */
	{ 0x21, 0x22, 0x1e, 0x00, 0x51, 0x51, 0x13, 0x14, 0, 0, 0x08 }, /* pad */
	{ 0x23, 0x21, 0x18, 0x00, 0x62, 0x71, 0x24, 0x25, 0, 0, 0x0a }, /* effects */
	{ 0x03, 0x01, 0x1a, 0x00, 0xf5, 0xf3, 0x65, 0x55, 0, 0, 0x06 }, /* plucked */
	{ 0x05, 0x01, 0x1c, 0x00, 0xf8, 0xf6, 0x77, 0x66, 0, 0, 0x04 }, /* percussive */
	{ 0x0f, 0x01, 0x06, 0x00, 0xf4, 0xf4, 0x45, 0x45, 0, 0, 0x0e }, /* noises */
	/* drums: kick, snare, closed hi-hat, cymbal, tom */
	{ 0x00, 0x00, 0x0d, 0x00, 0xf8, 0xf7, 0x88, 0x67, 0, 0, 0x00 },
	{ 0x0c, 0x01, 0x00, 0x00, 0xf8, 0xf8, 0x56, 0x56, 0, 0, 0x0e },
	{ 0x0f, 0x0f, 0x00, 0x03, 0xf9, 0xfa, 0x8a, 0x8a, 0, 0, 0x0e },
	{ 0x0f, 0x0e, 0x00, 0x03, 0xf5, 0xf6, 0x35, 0x34, 0, 0, 0x0e },
	{ 0x01, 0x00, 0x10, 0x00, 0xf8, 0xf6, 0x77, 0x66, 0, 0, 0x04 },
};
#define DRUM	16

struct voice {
	signed char ch;		/* MIDI channel, -1 = free */
	unsigned char note;	/* MIDI note it was started for */
	unsigned char pitch;	/* the note it sounds (drums: fixed) */
	signed char patch;	/* loaded patch, -1 none */
	unsigned char level;	/* velocity x volume, 0..127 */
	unsigned long age;
};

static struct voice vc[9];
static unsigned long vclock;
static unsigned char prog[16], vol[16];
static int bend[16];		/* -8192..8191 */

static void set_patch(int v, int p)
{
	int m = opl_op[v];
	const unsigned char *d = patch[p];

	if (vc[v].patch == p)
		return;
	vc[v].patch = p;
	opl_write(0x20 + m, d[0]);
	opl_write(0x23 + m, d[1]);
	opl_write(0x40 + m, d[2]);
	opl_write(0x60 + m, d[4]);
	opl_write(0x63 + m, d[5]);
	opl_write(0x80 + m, d[6]);
	opl_write(0x83 + m, d[7]);
	opl_write(0xe0 + m, d[8]);
	opl_write(0xe3 + m, d[9]);
	opl_write(0xc0 + v, d[10] | 0x30);	/* both speakers on an OPL3 */
}

/* loudness: the patch's own level less up to 31 steps of 0.75 dB */
static void set_level(int v)
{
	const unsigned char *d = patch[vc[v].patch];
	int att = (127 - vc[v].level) >> 2, tl;

	tl = (d[3] & 0x3f) + att;
	opl_write(0x43 + opl_op[v], (d[3] & 0xc0) | (tl > 63 ? 63 : tl));
	if (d[10] & 1) {	/* both operators are heard */
		tl = (d[2] & 0x3f) + att;
		opl_write(0x40 + opl_op[v], (d[2] & 0xc0) | (tl > 63 ? 63 : tl));
	}
}

/* frequency of a note bent by b (-8192..8191 = -2..+2 semitones) */
static void set_freq(int v, int key)
{
	int n = vc[v].pitch, ch = vc[v].ch, f, block, frac = 0;
	long b = ch >= 0 && ch != 9 ? bend[ch] : 0;

	/* bend in 1/64 semitones */
	b = b * 2 * 64 / 8192;
	n += (int)(b >> 6);		/* whole semitones (rounds down) */
	frac = (int)(b & 63);
	if (n < 12)
		n = 12;
	if (n > 107)
		n = 107;
	f = opl_fnum[n % 12];
	if (frac) {			/* part of the way to the next semitone */
		int f2 = n % 12 == 11 ? opl_fnum[0] * 2 : opl_fnum[n % 12 + 1];

		f += (int)((long)(f2 - f) * frac / 64);
	}
	block = n / 12 - 1;
	if (f > 0x3ff) {
		f >>= 1;
		block++;
	}
	if (block > 7)
		block = 7;
	opl_write(0xa0 + v, f & 0xff);
	opl_write(0xb0 + v, (key ? 0x20 : 0) | (block << 2) | (f >> 8));
}

static void voice_off(int v)
{
	if (vc[v].ch < 0)
		return;
	set_freq(v, 0);
	vc[v].ch = -1;
	vc[v].age = ++vclock;
}

static void all_off(void)
{
	int v;

	for (v = 0; v < 9; v++) {
		voice_off(v);
		opl_write(0xb0 + v, 0);
	}
}

/* which drum sound and pitch for a General MIDI drum note */
static int drum_for(int note, int *pitch)
{
	switch (note) {
	case 35: case 36:		*pitch = 48; return DRUM;
	case 37: case 38: case 39: case 40:
					*pitch = 60; return DRUM + 1;
	case 42: case 44:		*pitch = 84; return DRUM + 2;
	case 46: case 49: case 51: case 52: case 53: case 55: case 57: case 59:
					*pitch = 80; return DRUM + 3;
	case 41: case 43: case 45: case 47: case 48: case 50:
					*pitch = note + 12; return DRUM + 4;
	}
	*pitch = 72;
	return DRUM + 2;
}

static void note_on(int ch, int note, int velo)
{
	int v, best = -1, p, pitch = note;

	if (opl_ready <= 0 || dry)
		return;
	for (v = 0; v < 9; v++)		/* the same note again: restart it */
		if (vc[v].ch == ch && vc[v].note == note) {
			voice_off(v);
			best = v;
			break;
		}
	if (best < 0) {
		unsigned long a = 0xffffffffUL;

		for (v = 0; v < 9; v++)	/* the voice quiet the longest */
			if (vc[v].ch < 0 && vc[v].age < a) {
				a = vc[v].age;
				best = v;
			}
	}
	if (best < 0) {
		unsigned long a = 0xffffffffUL;

		for (v = 0; v < 9; v++)	/* or the note playing the longest */
			if (vc[v].age < a) {
				a = vc[v].age;
				best = v;
			}
		voice_off(best);
	}
	v = best;
	if (ch == 9)
		p = drum_for(note, &pitch);
	else
		p = prog[ch] >> 3;
	opl_write(0xb0 + v, 0);		/* key off first, so it starts again */
	set_patch(v, p);
	vc[v].ch = ch;
	vc[v].note = note;
	vc[v].pitch = pitch;
	vc[v].level = (long)velo * vol[ch] / 127;
	vc[v].age = ++vclock;
	set_level(v);
	set_freq(v, 1);
}

static void note_off(int ch, int note)
{
	int v;

	for (v = 0; v < 9; v++)
		if (vc[v].ch == ch && vc[v].note == note)
			voice_off(v);
}

static void midi_reset(void)
{
	int i;

	for (i = 0; i < 16; i++) {
		prog[i] = 0;
		vol[i] = 100;
		bend[i] = 0;
	}
	for (i = 0; i < 9; i++) {
		vc[i].ch = -1;
		vc[i].patch = -1;
		vc[i].age = 0;
	}
	if (opl_ready > 0)
		all_off();
}

/* ---------- playing ---------- */

static long now_ms(void)
{
	static long t0;
	struct timeval tv;

	gettimeofday(&tv, NULL);
	if (!t0)
		t0 = tv.tv_sec;
	return (tv.tv_sec - t0) * 1000L + tv.tv_usec / 1000;
}

static unsigned long ticks_us(unsigned long d)
{
	return d * (tempo / division) + d * (tempo % division) / division;
}

/* play one event of track t (its time has come) */
static void event(struct track *t)
{
	int c = tget(t), st, a, b, ch;
	unsigned long len;

	if (c < 0) {
		t->on = 0;
		return;
	}
	if (c & 0x80) {
		st = c;
		if (st < 0xf0)
			t->rs = st;
		a = st < 0xf0 ? tget(t) : 0;
	} else {
		st = t->rs;
		a = c;
		if (!st) {	/* data with no status: the file is broken */
			t->on = 0;
			return;
		}
	}
	ch = st & 15;
	switch (st & 0xf0) {
	case 0x80:
		tget(t);
		note_off(ch, a);
		break;
	case 0x90:
		b = tget(t);
		if (b)
			note_on(ch, a, b);
		else
			note_off(ch, a);
		break;
	case 0xa0:
		tget(t);
		break;
	case 0xb0:
		b = tget(t);
		if (a == 7)
			vol[ch] = b;
		else if (a == 120 || a == 123) {	/* all notes off */
			int v;

			for (v = 0; v < 9; v++)
				if (vc[v].ch == ch)
					voice_off(v);
		} else if (a == 121) {
			vol[ch] = 100;
			bend[ch] = 0;
		}
		break;
	case 0xc0:
		prog[ch] = a;
		break;
	case 0xd0:
		break;
	case 0xe0: {
		int v;

		b = tget(t);
		bend[ch] = ((b << 7) | a) - 8192;
		for (v = 0; v < 9; v++)
			if (vc[v].ch == ch)
				set_freq(v, 1);
		break;
	}
	case 0xf0:
		if (st == 0xff) {		/* meta event */
			a = tget(t);
			len = tvlq(t);
			if (a == 0x2f) {
				t->on = 0;
				return;
			}
			if (a == 0x51 && len == 3 && !smpte) {
				tempo = (unsigned long)tget(t) << 16;
				tempo |= (unsigned long)tget(t) << 8;
				tempo |= tget(t);
				if (!tempo)
					tempo = 500000L;
			} else
				tskip(t, len);
		} else if (st == 0xf0 || st == 0xf7)
			tskip(t, tvlq(t));	/* system exclusive */
		break;
	}
	tnext(t);
}

/*
 * Play every event whose time has come. Returns the ms until the next
 * one, or -1 when the song is over.
 */
static long play_due(void)
{
	int guard = 0;

	for (;;) {
		struct track *t = NULL;
		unsigned long at;
		long due;
		int i;

		for (i = 0; i < ntrk; i++)
			if (trk[i].on && (!t || trk[i].tick < t->tick))
				t = &trk[i];
		if (!t)
			return -1;
		at = cur_us + ticks_us(t->tick - cur_tick);
		due = start_ms + (long)(at / 1000) - now_ms();
		if (due > 0 && guard < 400)
			return due;
		if (guard++ >= 400)	/* let the window breathe */
			return 0;
		cur_us = at;
		cur_tick = t->tick;
		event(t);
	}
}

static long song_ms(void)
{
	return now_ms() - start_ms;
}

/*
 * Go through the song without sound up to until_ms (programs, volumes and
 * tempo changes still count), or to its end. Returns where it got to.
 */
static long dry_to(long until_ms)
{
	unsigned long until = (unsigned long)until_ms * 1000UL;

	dry = 1;
	for (;;) {
		struct track *t = NULL;
		unsigned long at;
		int i;

		for (i = 0; i < ntrk; i++)
			if (trk[i].on && (!t || trk[i].tick < t->tick))
				t = &trk[i];
		if (!t)
			break;
		at = cur_us + ticks_us(t->tick - cur_tick);
		if (at >= until)
			break;
		cur_us = at;
		cur_tick = t->tick;
		event(t);
	}
	dry = 0;
	return (long)(cur_us / 1000);
}

/*
 * However the player ends, its notes must stop: the chip holds a note
 * until it is told to let go, through Shut Down and Restart too. exit()
 * comes from the Nano-X library when the server goes (Shut Down closes
 * it first), so this runs from atexit() as well as from the signals.
 */
static void quiet(void)
{
	if (opl_ready > 0)
		all_off();
}

/* ---------- text mode ---------- */

static void quit_sig(int sig)
{
	(void)sig;
	if (opl_ready > 0)
		all_off();
	_exit(1);
}

static int text_play(const char *path)
{
	const char *err;
	long w;

	if (!opl_start()) {
		fprintf(stderr, "sxmusic: no FM sound chip at port 0x%x\n", OPL_PORT);
		return 1;
	}
	err = midi_open(path);
	if (err) {
		fprintf(stderr, "sxmusic: %s: %s\n", path, err);
		return 1;
	}
	signal(SIGINT, quit_sig);
	signal(SIGTERM, quit_sig);
	signal(SIGHUP, quit_sig);	/* the desktop that started it has gone */
	atexit(quiet);
	printf("Playing %s (%d tracks). Ctrl+C stops it.\n", path, ntrk);
	midi_reset();
	start_ms = now_ms();
	while ((w = play_due()) >= 0)
		if (w)
			opl_sleep_ms(w > 500 ? 500 : (int)w);
	opl_sleep_ms(1000);		/* the last notes fade */
	all_off();
	printf("Done: %ld:%02ld\n", song_ms() / 60000L, song_ms() / 1000 % 60);
	return 0;
}

/* ---------- the window ---------- */

static GR_WINDOW_ID win;
static GR_GC_ID gc;
static int font_h = 13;
static char status[64];
static int shown_sec = -1;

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

static void text(GR_COLOR col, int x, int y, const char *s)
{
	GrSetGCForeground(gc, col);
	GrText(win, gc, x, y, (void *)s, strlen(s), GR_TFASCII | GR_TFTOP);
}

static int text_width(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, strlen(s), GR_TFASCII, &w, &h, &b);
	return w;
}

static void button(int x, const char *label, int on)
{
	int tx = x + (BTN_W - text_width(label)) / 2, ty = BTN_Y + (BTN_H - font_h) / 2;

	fill(C_FACE, x, BTN_Y, BTN_W, BTN_H);
	box3d(x, BTN_Y, BTN_W, BTN_H, C_WHITE, C_BLACK);
	box3d(x + 1, BTN_Y + 1, BTN_W - 2, BTN_H - 2, C_FACE, C_DKGRAY);
	if (!on)
		text(C_WHITE, tx + 1, ty + 1, label);
	text(on ? C_BLACK : C_DKGRAY, tx, ty, label);
}

/* the song's name: its own, else the file's without .mid */
static void song_title(char *buf, int i)
{
	const char *n = songs[i].name, *s;
	int k;

	if (songs[i].title[0]) {
		strcpy(buf, songs[i].title);
		return;
	}
	if (songs[i].dir == 2 && (s = strrchr(n, '/')) != NULL)
		n = s + 1;
	for (k = 0; n[k] && n[k] != '.' && k < TITLELEN - 1; k++)
		buf[k] = n[k];
	buf[k] = '\0';
	if (buf[0] >= 'a' && buf[0] <= 'z')
		buf[0] -= 'a' - 'A';
}

static void draw_row(int i)
{
	int y = LIST_Y + 2 + (i - top) * ROW_H;
	char buf[TITLELEN];
	GR_COLOR fg;

	if (i < top || i >= top + ROWS)
		return;
	fill(i == sel && i < nsong ? C_SEL : C_WHITE, 10, y, WIN_W - 20, ROW_H);
	if (i >= nsong) {
		if (i == 0)
			text(C_DKGRAY, 16, y + (ROW_H - font_h) / 2,
			     "No songs: put .mid files in /data/music");
		return;
	}
	fg = i == sel ? C_SELTEXT : C_BLACK;
	song_title(buf, i);
	text(fg, 30, y + (ROW_H - font_h) / 2, buf);
	if (i == cur) {			/* a small "play" arrow */
		int k;

		for (k = 0; k < 5; k++)
			line(fg, 16 + k, y + 4 + k, 16 + k, y + 13 - k);
	}
}

static void draw_list(void)
{
	int i;

	box3d(8, LIST_Y, WIN_W - 16, LIST_H, C_DKGRAY, C_WHITE);
	box3d(9, LIST_Y + 1, WIN_W - 18, LIST_H - 2, C_BLACK, C_FACE);
	for (i = top; i < top + ROWS; i++)
		draw_row(i);
}

static void draw_status(void)
{
	char buf[80];

	fill(C_FACE, 0, STAT_Y, WIN_W, WIN_H - STAT_Y);
	box3d(2, STAT_Y, WIN_W - 4, WIN_H - STAT_Y - 2, C_DKGRAY, C_WHITE);
	if (playing) {
		long s = song_ms() / 1000;

		long t = total_ms / 1000;

		if (s > t)
			s = t;
		snprintf(buf, sizeof(buf), "%s  %ld:%02ld / %ld:%02ld", status, s / 60, s % 60,
		         t / 60, t % 60);
		shown_sec = (int)s;
	} else
		strcpy(buf, status);
	text(C_BLACK, 6, STAT_Y + (WIN_H - STAT_Y - 2 - font_h) / 2, buf);
}

/* the progress bar: a groove, blue as far as the song has got, a slider */
static int bar_drag = -1;		/* the slider held: its x */
static int shown_knob = -1;

static int knob_x(void)
{
	long pos;

	if (bar_drag >= 0)
		return bar_drag;
	if (!playing || total_ms <= 0)
		return BAR_X;
	pos = song_ms();
	if (pos > total_ms)
		pos = total_ms;
	return BAR_X + (int)((long)(BAR_W - KNOB_W) * (pos / 100) / (total_ms / 100 + 1));
}

static void draw_bar(void)
{
	int kx = knob_x(), gy = BAR_Y + BAR_H / 2 - 2;

	shown_knob = kx;
	fill(C_FACE, 0, BAR_Y, WIN_W, BAR_H);
	box3d(BAR_X, gy, BAR_W, 4, C_DKGRAY, C_WHITE);
	fill(playing ? C_NAVY : C_FACE, BAR_X + 1, gy + 1, kx - BAR_X, 2);
	if (!playing)
		return;
	fill(C_FACE, kx, BAR_Y, KNOB_W, BAR_H);
	box3d(kx, BAR_Y, KNOB_W, BAR_H, C_WHITE, C_BLACK);
	box3d(kx + 1, BAR_Y + 1, KNOB_W - 2, BAR_H - 2, C_FACE, C_DKGRAY);
}

/* the song time at x on the bar */
static long bar_ms(int x)
{
	x -= BAR_X + KNOB_W / 2;
	if (x < 0)
		x = 0;
	if (x > BAR_W - KNOB_W)
		x = BAR_W - KNOB_W;
	return (total_ms / 100) * x / (BAR_W - KNOB_W) * 100;
}

static void draw_buttons(void)
{
	fill(C_FACE, 0, BTN_Y, WIN_W, BTN_H);
	button(8, "Play", nsong > 0);
	button(8 + BTN_W + 8, "Stop", playing);
	button(8 + 2 * (BTN_W + 8), "Next", nsong > 1);
}

static void draw_all(void)
{
	if (in_paint(0, 0, WIN_W, LIST_Y)) {
		fill(C_FACE, 0, 0, WIN_W, LIST_Y);
		text(C_BLACK, 10, (LIST_Y - font_h) / 2, "Songs:");
	}
	if (in_paint(0, LIST_Y, WIN_W, LIST_H))
		draw_list();
	if (in_paint(0, BAR_Y, WIN_W, BAR_H))
		draw_bar();
	if (in_paint(0, BTN_Y, WIN_W, BTN_H))
		draw_buttons();
	if (in_paint(0, STAT_Y, WIN_W, WIN_H - STAT_Y))
		draw_status();
}

static void select_row(int i)
{
	int old = sel, oldtop = top;

	if (i >= nsong)
		i = nsong - 1;
	if (i < 0)
		i = 0;
	sel = i;
	if (sel < top)
		top = sel;
	if (sel >= top + ROWS)
		top = sel - ROWS + 1;
	if (top != oldtop)
		draw_list();
	else {
		draw_row(old);
		draw_row(sel);
	}
}

static void stop(const char *why)
{
	int old = cur;

	if (opl_ready > 0)
		all_off();
	playing = 0;
	cur = -1;
	if (old >= 0)
		draw_row(old);
	strcpy(status, why);
	bar_drag = -1;
	draw_bar();
	draw_buttons();
	draw_status();
}

static void song_path(char *buf, int len, int i)
{
	if (songs[i].dir == 2)
		snprintf(buf, len, "%s", given);
	else
		snprintf(buf, len, "%s/%s", songs[i].dir ? PKG_DIR : USER_DIR, songs[i].name);
}

static void play(int i)
{
	char path[160], title[TITLELEN];
	const char *err;
	int old = cur;

	if (i < 0 || i >= nsong)
		return;
	if (opl_ready > 0)
		all_off();
	playing = 0;
	cur = -1;
	if (old >= 0)
		draw_row(old);
	if (!opl_start()) {
		stop("No FM sound chip found (port 0x388).");
		return;
	}
	song_path(path, sizeof(path), i);
	err = midi_open(path);
	song_title(title, i);
	if (err) {
		snprintf(status, sizeof(status), "%s: %s", title, err);
		stop(status);
		return;
	}
	midi_reset();
	total_ms = dry_to(0x7fffffffL / 1000);	/* how long it is */
	midi_open(path);
	midi_reset();				/* back to the start's sounds */
	bar_drag = -1;
	cur = i;
	playing = 1;
	start_ms = now_ms();
	snprintf(status, sizeof(status), "Playing %s", title);
	draw_row(i);
	draw_bar();
	draw_buttons();
	draw_status();
}

/* jump to ms into the playing song */
static void seek(long ms)
{
	char path[160];

	if (!playing || cur < 0)
		return;
	if (ms < 0)
		ms = 0;
	if (ms >= total_ms)
		ms = total_ms - 500;
	if (opl_ready > 0)
		all_off();
	song_path(path, sizeof(path), cur);
	if (midi_open(path)) {
		stop("The song can't be read any more.");
		return;
	}
	midi_reset();
	dry_to(ms);
	start_ms = now_ms() - ms;
	bar_drag = -1;
	draw_bar();
	draw_status();
}

/*
 * A MIDI file usually names the song in a "track name" event at the very
 * start of its first track: look for it in the first 128 bytes.
 */
static void read_title(int i)
{
	unsigned char b[128];
	char path[160];
	int fd, n, k, len;

	songs[i].title[0] = '\0';
	song_path(path, sizeof(path), i);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return;
	n = read(fd, b, sizeof(b));
	close(fd);
	for (k = 14; k + 8 < n; k++)
		if (!memcmp(b + k, "MTrk", 4))
			break;
	for (k += 8; k + 3 < n; k++) {
		if (b[k] != 0xff || b[k + 1] != 0x03)
			continue;
		len = b[k + 2];
		if (len < 1 || len >= TITLELEN || k + 3 + len > n)
			return;
		for (n = 0; n < len; n++) {
			int c = b[k + 3 + n];

			songs[i].title[n] = c < ' ' || c > '~' ? ' ' : c;
		}
		songs[i].title[len] = '\0';
		return;
	}
}

static int has_mid(const char *n)
{
	const char *d = strrchr(n, '.');

	return d && (!strcmp(d, ".mid") || !strcmp(d, ".MID") || !strcmp(d, ".midi"));
}

/* the file given first, then the user's songs, then the samples */
static int song_rank(const struct song *s)
{
	return s->dir == 2 ? 0 : s->dir == 0 ? 1 : 2;
}

static int song_cmp(const void *a, const void *b)
{
	const struct song *x = a, *y = b;

	if (x->dir != y->dir)
		return song_rank(x) - song_rank(y);
	return strcmp(x->name, y->name);
}

static void scan(const char *dir, int which)
{
	DIR *d = opendir(dir);
	struct dirent *e;

	if (!d)
		return;
	while ((e = readdir(d)) != NULL && nsong < MAXSONG) {
		char path[160];

		if (!has_mid(e->d_name) || strlen(e->d_name) >= NAMELEN)
			continue;
		snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
		if (!strcmp(path, given))
			continue;	/* already first in the list */
		strcpy(songs[nsong].name, e->d_name);
		songs[nsong].dir = which;
		nsong++;
	}
	closedir(d);
}

static void load_songs(void)
{
	nsong = 0;
	if (given[0]) {
		const char *s = strrchr(given, '/');

		strncpy(songs[0].name, s ? s + 1 : given, NAMELEN - 1);
		songs[0].name[NAMELEN - 1] = '\0';
		songs[0].dir = 2;
		nsong = 1;
	}
	scan(USER_DIR, 0);
	scan(PKG_DIR, 1);
	qsort(songs, nsong, sizeof(songs[0]), song_cmp);
	{
		int i;

		for (i = 0; i < nsong; i++)
			read_title(i);
	}
}

#define WIN_EVENTS	(GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN | \
			 GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_KEY_DOWN | \
			 GR_EVENT_MASK_CLOSE_REQ | GR_EVENT_MASK_WHEEL)

static int in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void click(GR_EVENT_BUTTON *e)
{
	int x = e->x, y = e->y;
	static long last_ms;
	static int last_row = -1;

	GrSetFocus(win);
	if (e->changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
		select_row(sel + ((e->changebuttons & GR_BUTTON_SCROLLUP) ? -1 : 1));
		return;
	}
	if (in_rect(x, y, BAR_X - 4, BAR_Y, BAR_W + 8, BAR_H)) {
		if (!playing)
			return;
		/* hold the slider: it follows the mouse, the jump is on release */
		bar_drag = x - KNOB_W / 2;
		if (bar_drag < BAR_X)
			bar_drag = BAR_X;
		if (bar_drag > BAR_X + BAR_W - KNOB_W)
			bar_drag = BAR_X + BAR_W - KNOB_W;
		draw_bar();
		GrSelectEvents(win, WIN_EVENTS | GR_EVENT_MASK_MOUSE_MOTION);
	} else if (in_rect(x, y, 8, BTN_Y, BTN_W, BTN_H))
		play(sel);
	else if (in_rect(x, y, 8 + BTN_W + 8, BTN_Y, BTN_W, BTN_H))
		stop("Stopped.");
	else if (in_rect(x, y, 8 + 2 * (BTN_W + 8), BTN_Y, BTN_W, BTN_H)) {
		if (nsong) {
			select_row(((cur >= 0 ? cur : sel) + 1) % nsong);
			play(sel);
		}
	} else if (in_rect(x, y, 10, LIST_Y + 2, WIN_W - 20, ROWS * ROW_H)) {
		int row = top + (y - LIST_Y - 2) / ROW_H;

		if (row < nsong) {
			select_row(row);
			if (row == last_row && now_ms() - last_ms < 500)
				play(row);	/* double click */
			last_row = row;
			last_ms = now_ms();
		}
	}
}

static void key(int ch)
{
	switch (ch) {
	case MWKEY_UP:		select_row(sel - 1); break;
	case MWKEY_DOWN:	select_row(sel + 1); break;
	case MWKEY_HOME:	select_row(0); break;
	case MWKEY_END:		select_row(nsong - 1); break;
	case MWKEY_ENTER: case '\n': case ' ':
		play(sel);
		break;
	case MWKEY_ESCAPE: case 's':
		stop("Stopped.");
		break;
	case MWKEY_LEFT:	seek(song_ms() - 10000L); break;
	case MWKEY_RIGHT:	seek(song_ms() + 10000L); break;
	case 'n':
		if (nsong) {
			select_row(((cur >= 0 ? cur : sel) + 1) % nsong);
			play(sel);
		}
		break;
	}
}

/* the song is over: the next one, or stop after the last */
static void song_done(void)
{
	int next = cur + 1;

	if (next < nsong) {
		select_row(next);
		play(next);
	} else
		stop("Done.");
}

/*
 * One player at a time: a second one (say Files opening a song) hands
 * the song to the open player through REQ_FILE and SIGUSR1, and goes.
 */
static volatile int got_req;

static void req_sig(int sig)
{
	signal(SIGUSR1, req_sig);	/* ELKS resets handlers */
	(void)sig;
	got_req = 1;
}

static void end_sig(int sig)
{
	(void)sig;
	if (opl_ready > 0)
		all_off();
	unlink(PID_FILE);
	_exit(0);
}

/*
 * Is the player in PID_FILE still open? Its window must be on the screen
 * (a frame whose program window belongs to that process): ELKS has no
 * kill(pid, 0), and a signal to a stale pid could hit another program.
 * Then bring it up (restore it if minimized) and hand it the song.
 */
static int pass_on(void)
{
	char buf[12];
	int fd = open(PID_FILE, O_RDONLY), n, pid;
	GR_WINDOW_INFO ri, ci, cl;
	GR_WINDOW_ID w, frame = 0;

	if (fd < 0)
		return 0;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	buf[n > 0 ? n : 0] = '\0';
	pid = atoi(buf);
	if (pid <= 1 || pid == getpid())
		return 0;
	GrGetWindowInfo(GR_ROOT_WINDOW_ID, &ri);
	for (w = ri.child; w && !frame; w = ci.sibling) {
		GrGetWindowInfo(w, &ci);
		if (!ci.child)
			continue;
		GrGetWindowInfo(ci.child, &cl);
		if (cl.processid == pid)
			frame = w;
	}
	if (!frame)
		return 0;
	GrMapWindow(frame);
	GrRaiseWindow(frame);
	GrFlush();
	if (!given[0])
		return 1;
	fd = open(REQ_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return 0;
	write(fd, given, strlen(given));
	close(fd);
	return kill(pid, SIGUSR1) == 0;
}

static void take_req(void)
{
	int fd = open(REQ_FILE, O_RDONLY), n;

	got_req = 0;
	if (fd >= 0) {
		n = read(fd, given, sizeof(given) - 1);
		close(fd);
		unlink(REQ_FILE);
		given[n > 0 ? n : 0] = '\0';
	}
	GrSetFocus(win);
	if (fd < 0 || !given[0])
		return;
	stop("");
	load_songs();
	sel = top = 0;
	draw_list();
	play(0);
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	char buf[12];
	int fd;

	if (argc > 2 && !strcmp(argv[1], "-t"))
		return text_play(argv[2]);
	if (argc > 1 && argv[1][0] == '-') {
		fprintf(stderr, "usage: sxmusic [FILE.mid]   or   sxmusic -t FILE.mid\n");
		return 1;
	}
	if (argc > 1)
		strncpy(given, argv[1], sizeof(given) - 1);
	if (GrOpen() < 0) {
		fprintf(stderr, "sxmusic: can't open Nano-X\n");
		return 1;
	}
	theme_load();
	if (pass_on()) {
		GrClose();
		return 0;
	}
	signal(SIGUSR1, req_sig);
	signal(SIGTERM, end_sig);
	signal(SIGHUP, end_sig);
	atexit(quiet);
	fd = open(PID_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		snprintf(buf, sizeof(buf), "%d", getpid());
		write(fd, buf, strlen(buf));
		close(fd);
	}
	load_songs();
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	{
		GR_SIZE w, h, b;

		GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
		font_h = h;
	}
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE, "Music Player",
	                    GR_ROOT_WINDOW_ID, -1, -1, WIN_W, WIN_H, C_FACE);
	GrSelectEvents(win, WIN_EVENTS);
	GrMapWindow(win);
	GrSetFocus(win);
	strcpy(status, nsong ? "Pick a song and press Play." : "");
	for (;;) {			/* wait for the window to be up */
		GrGetNextEvent(&ev);
		if (ev.type == GR_EVENT_TYPE_EXPOSURE && ev.exposure.wid == win)
			break;
		if (ev.type == GR_EVENT_TYPE_CLOSE_REQ)
			end_sig(0);
	}
	draw_all();
	if (given[0])
		play(0);

	for (;;) {
		long wait = 0;

		if (playing) {
			wait = play_due();
			if (wait < 0) {
				song_done();
				continue;
			}
			if (song_ms() / 1000 != shown_sec)
				draw_status();
			if (knob_x() != shown_knob)
				draw_bar();
			/* wake for the next note, and each second for the clock */
			if (wait > 1000 - song_ms() % 1000)
				wait = 1000 - song_ms() % 1000;
			if (wait < 1)
				wait = 1;
		}
		if (got_req) {
			take_req();
			continue;
		}
		if (ex_on && (!wait || wait > EXPOSE_WAIT))
			wait = EXPOSE_WAIT;
		if (!wait)		/* look for a handed-on song now and then */
			wait = 500;
		GrGetNextEventTimeout(&ev, wait);
		switch (ev.type) {
		case GR_EVENT_TYPE_TIMEOUT:
			if (ex_on)
				expose_paint(draw_all);
			break;
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.wid == win)
				expose_add(&ev.exposure);
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			click(&ev.button);
			break;
		case GR_EVENT_TYPE_MOUSE_MOTION:
			if (bar_drag >= 0) {
				int x = ev.mouse.x - KNOB_W / 2;

				if (x < BAR_X)
					x = BAR_X;
				if (x > BAR_X + BAR_W - KNOB_W)
					x = BAR_X + BAR_W - KNOB_W;
				if (x != bar_drag) {
					bar_drag = x;
					draw_bar();
				}
			}
			break;
		case GR_EVENT_TYPE_BUTTON_UP:
			GrSelectEvents(win, WIN_EVENTS);	/* no more motion */
			if (bar_drag >= 0)
				seek(bar_ms(bar_drag + KNOB_W / 2));
			break;
		case GR_EVENT_TYPE_KEY_DOWN:
			key(ev.keystroke.ch);
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			if (opl_ready > 0)
				all_off();
			unlink(PID_FILE);
			GrClose();
			return 0;
		}
	}
}
