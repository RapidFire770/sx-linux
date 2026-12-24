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
 * From SX-ELKS, through the kernel's driver instead of the chip's ports.
 * The kernel lets go of a program's notes when it ends; rcK still runs
 * "sxsound off" after the programs are stopped.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sxopl.h"

int main(int ac, char **av)
{
	int i;

	if (ac > 1 && !strcmp(av[1], "list")) {
		for (i = 0; i < (int)(sizeof(snd_list) / sizeof(snd_list[0])); i++)
			printf("%s\n", snd_list[i].name);
		return 0;
	}
	if (!opl_start()) {
		printf("%s\n", opl_why());
		return 1;
	}
	if (ac > 1 && !strcmp(av[1], "off")) {
		for (i = 0; i < (opl_kind == 3 ? 18 : 9); i++)
			opl_key(i, 0, 0, 0);
		return 0;
	}
	if (ac > 1) {
		snd_play_always(av[1]);
		return 0;
	}
	printf("FM sound chip (%s): %s\n", OPL_DEV,
	       opl_kind == 3 ? "OPL3, 18 voices" : "OPL2, 9 voices");
	printf("Desktop sounds are %s (Settings > Desktop).\n", snd_on() ? "on" : "off");
	for (i = 0; i < 9; i += 3) {	/* a C major chord, rising */
		opl_note(60 + i / 3 * 12);
		opl_note(64 + i / 3 * 12);
		opl_note(67 + i / 3 * 12);
		opl_sleep_ms(400);
	}
	return 0;
}
