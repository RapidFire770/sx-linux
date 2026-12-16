/*
 * sxcpu.h - which kernel is running: the protected-mode one (the main
 * image) or the 8086 real-mode one (the -rm image, for the 86Box VM).
 *
 * The desktop's taskbar uses it to count extended memory, and sxpkg and
 * the Store to know whether a System Update's kernel fits this card: the
 * update carries the protected-mode kernel, so a real-mode card keeps its
 * own. Header only, like sxpaint.h.
 */
#ifndef SXCPU_H
#define SXCPU_H

/*
 * 1 when the kernel runs in protected mode, where programs are also loaded
 * into extended memory (XMS). The real-mode kernel uses XMS only for its
 * disk cache and /tmp, so there programs get main memory only.
 */
static int running_pm(void)
{
#ifdef ELKS
	unsigned int flags, msw;

	/* FLAGS bits 12-15 stay set on an 8086/8088/V20: no SMSW there */
	__asm__ __volatile__ (
		"pushf\n\t"
		"pushf\n\t"
		"pop %%ax\n\t"
		"and $0x0fff, %%ax\n\t"
		"push %%ax\n\t"
		"popf\n\t"
		"pushf\n\t"
		"pop %%ax\n\t"
		"popf"
		: "=a" (flags) : : "cc");
	if ((flags & 0xF000) == 0xF000)
		return 0;
	__asm__ __volatile__ (".byte 0x0f, 0x01, 0xe0"	/* smsw %ax */
		: "=a" (msw));
	return msw & 1;
#else
	return 0;
#endif
}

#endif
