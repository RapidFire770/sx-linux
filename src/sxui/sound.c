/*
 * sound.c - the desktop's sounds, for ui_sound(). In a file of its own, so
 * that only a program that uses them has the FM chip's code in it.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#define SXLINUX 1
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../sxdesk/sxopl.h"
#include "sxui.h"

void ui_sound(const char *name)
{
	snd_play(name);
}
