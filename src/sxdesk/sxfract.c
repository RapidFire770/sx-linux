/*
 * sxfract - Fractal: draws the Mandelbrot set, with the 387 math
 * coprocessor when there is one, and says how long it took.
 *
 * The same sums are done two ways, so the 387 can be compared with what a
 * program gets without one:
 *   - "387": the inner loop is x87 instructions (written below in asm,
 *     since the ELKS compiler has no x87 code of its own);
 *   - "Software": plain C doubles, which the compiler does with its
 *     software floating point routines.
 * Click the picture to zoom in there, right-click to zoom out.
 * Several programs can use the 387 at once since the kernel saves its
 * state for each (patches/elks/0016).
 *
 * SX-Linux (#ifdef SXLINUX): gcc compiles C doubles to x87 instructions
 * and libgcc has no software floating point for the 386, so the second
 * way is "Integer": the same sums in 32-bit fixed point on the CPU alone,
 * which is what a program does for speed without a 387. Without a 387
 * the kernel's math emulator runs the 387 instructions, and the status
 * line says so. The kernel saves the 387's state for each program.
 * The status line shows the time of the sums alone, then the time with
 * the drawing. On the laptop (386SX/40 with a 387SX) the sums are most
 * of it, and the 387 and Integer take about the same time: the 387SX's
 * multiply is no quicker than the 386's 32-bit integer one.
 * Each run first fills the picture grey, so a second run of the same
 * view is seen being drawn again.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#ifdef SXLINUX
#include <stdint.h>
#endif
#include "nano-X.h"

#ifdef __ia16__
#define FPU_ON  ".arch i386\n\t.arch .387\n\t"
#define FPU_OFF "\n\t.arch i8086"
#else
#define FPU_ON  ""
#define FPU_OFF ""
#endif

#define PW		160		/* points across and down; each is 2x2 pixels */
#define PH		100
#define WIN_W		(PW * 2)
#define BAR_H		30
#define WIN_H		(PH * 2 + BAR_H)
#define MAXIT		32
#define BTN_W		90
#define BTN_H		22
#define BTN_Y		(PH * 2 + 4)

#define C_BLACK		GR_RGB(0, 0, 0)
#define C_DKGRAY	GR_RGB(128, 128, 128)
#define C_FACE		GR_RGB(192, 192, 192)
#define C_WHITE		GR_RGB(255, 255, 255)

static const GR_COLOR cols[16] = {
	GR_RGB(0, 0, 128),     GR_RGB(0, 0, 255),     GR_RGB(0, 128, 128),
	GR_RGB(0, 255, 255),   GR_RGB(0, 128, 0),     GR_RGB(0, 255, 0),
	GR_RGB(128, 128, 0),   GR_RGB(255, 255, 0),   GR_RGB(128, 64, 0),
	GR_RGB(255, 0, 0),     GR_RGB(128, 0, 0),     GR_RGB(255, 0, 255),
	GR_RGB(128, 0, 128),   GR_RGB(255, 255, 255), GR_RGB(192, 192, 192),
	GR_RGB(128, 128, 128),
};

static GR_WINDOW_ID win;
static GR_GC_ID gc;
static int font_h = 13;
static unsigned char pic[PH][PW];	/* iteration counts, to repaint */
static int rows_done;			/* rows of pic that are drawn */
static int have_fpu;
static int use_fpu;
static double cx = -0.6, cy = 0.0, span = 3.2;	/* centre, width */
static char status[64];
static const double four = 4.0;

/* ---------- the two ways ---------- */

#ifdef SXLINUX
/* a real 387: the kernel says "fpu : yes" (else it emulates one) */
static int detect(void)
{
	char line[80];
	FILE *f = fopen("/proc/cpuinfo", "r");
	int yes = 0;

	if (!f)
		return 0;
	while (fgets(line, sizeof(line), f))
		if (!strncmp(line, "fpu\t", 4) && strstr(line, ": yes"))
			yes = 1;
	fclose(f);
	return yes;
}
#else
static int detect(void)
{
	unsigned short sw = 0x5a5a, cw = 0x5a5a;

	__asm__ volatile (FPU_ON "fninit\n\tfnstsw %0" FPU_OFF : "=m" (sw));
	if ((sw & 0xff) != 0)
		return 0;
	__asm__ volatile (FPU_ON "fnstcw %0" FPU_OFF : "=m" (cw));
	return (cw & 0x103f) == 0x003f;
}
#endif

/* iterations before |z| > 2, on the 387 */
static int iter_387(double cr, double ci)
{
#ifdef __ia16__
	unsigned int n = MAXIT;		/* the loop counter, in cx */
#else
	unsigned long n = MAXIT;	/* host test build: rcx */
#endif

	__asm__ volatile (FPU_ON
		"fldl %2\n\t"			/* ci */
		"fldl %1\n\t"			/* cr ci */
		"fldz\n\t"			/* zi cr ci */
		"fldz\n"			/* zr zi cr ci */
		"1:\n\t"
		"fld %%st(0)\n\t"
		"fmul %%st(0), %%st\n\t"	/* zr2 zr zi cr ci */
		"fld %%st(2)\n\t"
		"fmul %%st(0), %%st\n\t"	/* zi2 zr2 zr zi cr ci */
		"fld %%st(1)\n\t"
		"fadd %%st(1), %%st\n\t"	/* m zi2 zr2 zr zi cr ci */
		"fcompl %3\n\t"			/* zi2 zr2 zr zi cr ci */
		"fnstsw %%ax\n\t"
		"sahf\n\t"
		"ja 2f\n\t"			/* m > 4: out */
		"fchs\n\t"
		"faddp %%st, %%st(1)\n\t"	/* d=zr2-zi2 zr zi cr ci */
		"fxch %%st(1)\n\t"		/* zr d zi cr ci */
		"fmul %%st(2), %%st\n\t"	/* zr*zi d zi cr ci */
		"fadd %%st(0), %%st\n\t"	/* 2*zr*zi */
		"fadd %%st(4), %%st\n\t"	/* new zi */
		"fstp %%st(2)\n\t"		/* d zi cr ci */
		"fadd %%st(2), %%st\n\t"	/* new zr: zr zi cr ci */
		"loop 1b\n\t"
		"jmp 3f\n"
		"2:\n\t"
		"fstp %%st(0)\n\t"
		"fstp %%st(0)\n"
		"3:\n\t"
		"fstp %%st(0)\n\t"
		"fstp %%st(0)\n\t"
		"fstp %%st(0)\n\t"
		"fstp %%st(0)\n\t"
		"fwait"
		FPU_OFF
		: "+c" (n)
		: "m" (cr), "m" (ci), "m" (four)
#ifdef SXLINUX
		/*
		 * The loop needs 7 of the 387's 8 registers. Without these
		 * gcc keeps its own numbers there across the asm, and with
		 * two of them the stack overflows and every sum is a NaN.
		 */
		: "ax", "cc", "memory", "st", "st(1)", "st(2)", "st(3)",
		  "st(4)", "st(5)", "st(6)", "st(7)");
#else
		: "ax", "cc", "memory");
#endif
	return MAXIT - (int)n;
}

#ifdef SXLINUX
/*
 * The same in 32-bit fixed point, 28 bits after the point (numbers up
 * to +-8). The squares are kept in 64 bits: z can reach about 6 in the
 * step before it is found to be outside.
 */
#define FIX		28
static int iter_soft(double crd, double cid)
{
	int32_t cr = (int32_t)(crd * (1 << FIX)), ci = (int32_t)(cid * (1 << FIX));
	int32_t zr = 0, zi = 0;
	int64_t zr2, zi2;
	int n;

	for (n = 0; n < MAXIT; n++) {
		zr2 = ((int64_t)zr * zr) >> FIX;
		zi2 = ((int64_t)zi * zi) >> FIX;
		if (zr2 + zi2 > (4LL << FIX))
			break;
		zi = (int32_t)((((int64_t)zr * zi) >> (FIX - 1)) + ci);
		zr = (int32_t)(zr2 - zi2 + cr);
	}
	return n;
}
#else
/* the same, in C: software floating point */
static int iter_soft(double cr, double ci)
{
	double zr = 0, zi = 0, zr2, zi2;
	int n;

	for (n = 0; n < MAXIT; n++) {
		zr2 = zr * zr;
		zi2 = zi * zi;
		if (zr2 + zi2 > four)
			break;
		zi = 2 * zr * zi + ci;
		zr = zr2 - zi2 + cr;
	}
	return n;
}
#endif

/* ---------- drawing ---------- */

static void fill(GR_COLOR c, int x, int y, int w, int h)
{
	GrSetGCForeground(gc, c);
	GrFillRect(win, gc, x, y, w, h);
}

static void text(GR_COLOR c, int x, int y, const char *s)
{
	GrSetGCForeground(gc, c);
	GrText(win, gc, x, y, (void *)s, strlen(s), GR_TFASCII | GR_TFTOP);
}

static void button(int x, const char *label, int on)
{
	int w = BTN_W, y = BTN_Y, h = BTN_H;
	GR_SIZE tw, th, tb;

	fill(C_FACE, x, y, w, h);
	GrSetGCForeground(gc, C_WHITE);
	GrLine(win, gc, x, y, x + w - 2, y);
	GrLine(win, gc, x, y, x, y + h - 2);
	GrSetGCForeground(gc, C_BLACK);
	GrLine(win, gc, x, y + h - 1, x + w - 1, y + h - 1);
	GrLine(win, gc, x + w - 1, y, x + w - 1, y + h - 1);
	GrSetGCForeground(gc, C_DKGRAY);
	GrLine(win, gc, x + 1, y + h - 2, x + w - 2, y + h - 2);
	GrLine(win, gc, x + w - 2, y + 1, x + w - 2, y + h - 2);
	GrGetGCTextSize(gc, (void *)label, strlen(label), GR_TFASCII, &tw, &th, &tb);
	text(on ? C_BLACK : C_DKGRAY, x + (w - tw) / 2, y + (h - font_h) / 2, label);
}

#ifdef SXLINUX
static void show_status(void);
#endif

static void draw_bar(void)
{
	fill(C_FACE, 0, PH * 2, WIN_W, BAR_H);
#ifdef SXLINUX
	button(4, "387", 1);		/* emulated by the kernel without one */
	button(4 + BTN_W + 4, "Integer", 1);
	show_status();
#else
	button(4, "387", have_fpu);
	button(4 + BTN_W + 4, "Software", 1);
	text(C_BLACK, 4 + 2 * (BTN_W + 4) + 4, BTN_Y + (BTN_H - font_h) / 2, status);
#endif
}

#ifdef SXLINUX
/* the status, one line or two split at a newline, beside the buttons */
static void show_status(void)
{
	int x = 4 + 2 * (BTN_W + 4) + 4;
	char *nl = strchr(status, '\n');

	if (!nl) {
		text(C_BLACK, x, BTN_Y + (BTN_H - font_h) / 2, status);
		return;
	}
	*nl = 0;
	text(C_BLACK, x, PH * 2 + 2, status);
	text(C_BLACK, x, PH * 2 + 2 + font_h + 1, nl + 1);
	*nl = '\n';
}
#endif

static void set_status(const char *s)
{
	strncpy(status, s, sizeof(status) - 1);
#ifdef SXLINUX
	fill(C_FACE, 4 + 2 * (BTN_W + 4), PH * 2 + 1, WIN_W - 2 * (BTN_W + 4) - 4, BAR_H - 2);
	show_status();
#else
	fill(C_FACE, 4 + 2 * (BTN_W + 4), BTN_Y, WIN_W - 2 * (BTN_W + 4) - 4, BTN_H);
	text(C_BLACK, 4 + 2 * (BTN_W + 4) + 4, BTN_Y + (BTN_H - font_h) / 2, status);
#endif
	GrFlush();
}

/* one row of points, as runs of one colour */
static void draw_row(int r)
{
	int x, s;
	unsigned char v;

	for (x = 0; x < PW; x = s) {
		v = pic[r][x];
		for (s = x + 1; s < PW && pic[r][s] == v; s++)
			continue;
		fill(v >= MAXIT ? C_BLACK : cols[v & 15], x * 2, r * 2, (s - x) * 2, 2);
	}
}

static void draw_picture(int y0, int y1)
{
	int r;

	for (r = y0 / 2; r < rows_done && r * 2 < y1; r++)
		draw_row(r);
}

static unsigned long now_ms(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return tv.tv_sec * 1000UL + tv.tv_usec / 1000;
}

/*
 * Compute and draw the picture. Events are looked at after each row: a
 * click or a close stops it (the event is kept in *ev for the caller).
 * Returns 1 if it finished.
 */
static int compute(GR_EVENT *ev)
{
	unsigned long t0 = now_ms(), ms;
#ifdef SXLINUX
	unsigned long sums = 0, t1;	/* time in the sums alone */
#endif
	double step = span / PW, cr, ci;
	int r, x;
	char buf[64];

	rows_done = 0;
#ifdef SXLINUX
	fill(C_DKGRAY, 0, 0, WIN_W, PH * 2);
	set_status(use_fpu ? "Drawing with\nthe 387..." : "Drawing in\nintegers...");
#else
	set_status(use_fpu ? "Drawing with the 387..." : "Drawing in software...");
#endif
	for (r = 0; r < PH; r++) {
		ci = cy + (r - PH / 2) * step;
#ifdef SXLINUX
		t1 = now_ms();
#endif
		for (x = 0; x < PW; x++) {
			cr = cx + (x - PW / 2) * step;
			pic[r][x] = use_fpu ? iter_387(cr, ci) : iter_soft(cr, ci);
		}
#ifdef SXLINUX
		sums += now_ms() - t1;
#endif
		rows_done = r + 1;
		draw_row(r);
#ifdef SXLINUX
		SxFrame();		/* the row shows while the next one */
		GrCheckNextEvent(ev);	/* is worked out: no waiting */
#else
		GrGetNextEventTimeout(ev, 1L);
#endif
		if (ev->type == GR_EVENT_TYPE_EXPOSURE) {
			if (ev->exposure.y >= PH * 2 - 1 || ev->exposure.y + ev->exposure.height > PH * 2)
				draw_bar();
			draw_picture(ev->exposure.y, ev->exposure.y + ev->exposure.height);
		} else if (ev->type == GR_EVENT_TYPE_BUTTON_DOWN ||
			   ev->type == GR_EVENT_TYPE_CLOSE_REQ) {
			set_status("Stopped.");
			return 0;
		}
	}
	ms = now_ms() - t0;
#ifdef SXLINUX
	snprintf(buf, sizeof(buf), "%s: %lu.%lu s\n%lu.%lu s with drawing",
		!use_fpu ? "Integer" : have_fpu ? "387" : "Emulated",
		sums / 1000, (sums % 1000) / 100, ms / 1000, (ms % 1000) / 100);
#else
	snprintf(buf, sizeof(buf), "%lu.%lu s %s", ms / 1000, (ms % 1000) / 100,
		use_fpu ? "with the 387" : have_fpu ? "in software" :
		"in software (no 387)");
#endif
	set_status(buf);
	return 1;
}

static void click(GR_EVENT_BUTTON *b, int *again)
{
	if (b->y >= PH * 2) {
		if (b->y < BTN_Y || b->y >= BTN_Y + BTN_H)
			return;
#ifdef SXLINUX
		if (b->x >= 4 && b->x < 4 + BTN_W) {
#else
		if (b->x >= 4 && b->x < 4 + BTN_W && have_fpu) {
#endif
			use_fpu = 1;
			*again = 1;
		} else if (b->x >= 8 + BTN_W && b->x < 8 + 2 * BTN_W) {
			use_fpu = 0;
			*again = 1;
		}
		return;
	}
	/* zoom in at the point, or out */
	cx += (b->x / 2 - PW / 2) * (span / PW);
	cy += (b->y / 2 - PH / 2) * (span / PW);
	if (b->changebuttons & GR_BUTTON_R)
		span *= 2;
	else
		span /= 2;
	*again = 1;
}

int main(int argc, char **argv)
{
	GR_EVENT ev;
	int again = 1, pending = 0;

	if (GrOpen() < 0) {
		fprintf(stderr, "sxfract: can't reach the desktop\n");
		return 1;
	}
	have_fpu = detect();
#ifdef SXLINUX
	use_fpu = 1;
#else
	use_fpu = have_fpu;
#endif
	win = GrNewWindowEx(GR_WM_PROPS_APPWINDOW | GR_WM_PROPS_NORESIZE, "Fractal",
	                    GR_ROOT_WINDOW_ID, -1, -1, WIN_W, WIN_H, C_BLACK);
	gc = GrNewGC();
	GrSetGCUseBackground(gc, GR_FALSE);
	{
		GR_SIZE w, h, b;

		GrGetGCTextSize(gc, "Ay", 2, GR_TFASCII, &w, &h, &b);
		font_h = h;
	}
	GrSelectEvents(win, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_CLOSE_REQ);
	GrMapWindow(win);
#ifdef SXLINUX
	strcpy(status, have_fpu ? "387 found" : "No 387: the kernel emulates it");
#else
	strcpy(status, have_fpu ? "387 found" : "No 387: software only");
#endif

	for (;;) {
		if (pending)
			pending = 0;		/* the event that stopped a drawing */
		else
			GrGetNextEvent(&ev);
		switch (ev.type) {
		case GR_EVENT_TYPE_EXPOSURE:
			if (ev.exposure.y + ev.exposure.height > PH * 2)
				draw_bar();
			draw_picture(ev.exposure.y, ev.exposure.y + ev.exposure.height);
			break;
		case GR_EVENT_TYPE_BUTTON_DOWN:
			GrSetFocus(win);
			click(&ev.button, &again);
			break;
		case GR_EVENT_TYPE_CLOSE_REQ:
			GrClose();
			return 0;
		}
		if (again) {
			again = 0;
			draw_bar();
			if (!compute(&ev))
				pending = 1;	/* handle what stopped it */
		}
	}
}
