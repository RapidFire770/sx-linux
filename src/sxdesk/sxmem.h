/*
 * sxmem.h - how much memory a program may still take. The laptop has no
 * swap, and the kernel says yes to any malloc: a program that then uses
 * more than there is makes the kernel end some program, perhaps the
 * desktop. So the PDF Reader and Paint ask here before they take a lot.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#ifndef SXMEM_H
#define SXMEM_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEEP_FREE	1800		/* KB of the laptop's memory left alone */

/* KB that can be taken now, beyond KEEP_FREE */
static long free_kb(void)
{
	static const char *const nm[] = { "MemFree:", "Buffers:", "Cached:", "Shmem:" };
	char b[1200];
	long sum = 0, v;
	FILE *f = fopen("/proc/meminfo", "r");
	size_t n;
	unsigned i;

	if (!f)
		return 6000;
	n = fread(b, 1, sizeof(b) - 1, f);
	fclose(f);
	b[n] = 0;
	for (i = 0; i < 4; i++) {
		char *p = strstr(b, nm[i]);

		v = p ? strtol(p + strlen(nm[i]), NULL, 10) : 0;
		sum += i < 3 ? v : -v;	/* /tmp's files count as cached */
	}
	return sum > KEEP_FREE ? sum - KEEP_FREE : 0;
}

#endif
