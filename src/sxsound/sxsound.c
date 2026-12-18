/*
 * sxsound - the Book386's FM sound chip from the shell.
 *
 *   sxsound            look for the chip, say what it is, play a chord
 *   sxsound NAME       play one of the desktop sounds (start, ding,
 *                      question, error, stop), even when they are off
 *   sxsound list       the names
 *   sxsound off        let go of every note (shut down does this, so no
 *                      note rings on through Shut Down and Restart: the
 *                      chip keeps playing until it is told to stop)
 *
 * The sounds and the chip code are in ../sxdesk/sxopl.h, shared with the
 * desktop. Exit status 1 when there is no chip.
 *
 * SX-ELKS's, unchanged. On SX-Linux it needs root (ioperm), and
 * /etc/init.d/rcK runs "sxsound off" after the programs are stopped.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sxopl.h"

int main(int ac, char **av)
{
	int i, kind;

	if (ac > 1 && !strcmp(av[1], "list")) {
		for (i = 0; i < (int)(sizeof(snd_list) / sizeof(snd_list[0])); i++)
			printf("%s\n", snd_list[i].name);
		return 0;
	}
	kind = opl_detect();
	if (!kind) {
		printf("No FM sound chip found at port 0x%x.\n", OPL_PORT);
		return 1;
	}
	if (ac > 1 && !strcmp(av[1], "off")) {
		opl_start();		/* all keys off */
		return 0;
	}
	if (ac > 1) {
		snd_play_always(av[1]);
		return 0;
	}
	printf("FM sound chip at port 0x%x: %s\n", OPL_PORT,
	       kind == 3 ? "OPL3 (AdLib compatible)" : "OPL2 (AdLib)");
	printf("Desktop sounds are %s (%s).\n", snd_on() ? "on" : "off", SOUND_FILE);
	opl_start();
	opl_setup();
	opl_note(60);			/* C major chord */
	opl_note(64);
	opl_note(67);
	opl_note(72);
	opl_sleep_ms(1500);		/* let it ring before the shell prompt */
	return 0;
}
