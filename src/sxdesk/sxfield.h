/*
 * sxfield.h - a one-line text box for the desktop's programs (Files, the
 * Store, the Run box, Paint, ...).
 *
 * Click to put the cursor anywhere, Left/Right/Home/End move it, Backspace
 * deletes before it and Delete after it; typing goes in at the cursor. Text
 * longer than the box scrolls sideways to keep the cursor in view.
 *
 * Shift with those keys, or a drag with the mouse, selects text; a double
 * click selects a word and Ctrl+A everything. Ctrl+X, Ctrl+C and Ctrl+V cut,
 * copy and paste with the clipboard that all programs share (clip.c in
 * ../sxwin). What is typed or pasted replaces what is selected. A field can
 * start with all of its text selected. A password (secret) shows as stars
 * and can't be copied.
 *
 * SX-ELKS's box could only select everything and had no clipboard: this one
 * is SX-Linux's own, with the same calls.
 *
 * Include it after nano-X.h and after declaring the GC every program here
 * draws with:  static GR_GC_ID gc;
 */
#ifndef SXFIELD_H
#define SXFIELD_H

#include <sys/time.h>

struct field {
	char *s;		/* the text */
	int max;		/* most characters it can hold */
	int cur;		/* the cursor: characters before it */
	int off;		/* first character shown */
	int sel;		/* text is selected: from anc to cur */
	int anc;
	int secret;		/* a password; field_init leaves it as it is */
	GR_WINDOW_ID wid;	/* where field_draw drew it last */
	int x, y, w, h;
};

static int field_tw(const char *s, int n)
{
	GR_SIZE w, h, b;

	if (n <= 0)
		return 0;
	GrGetGCTextSize(gc, (void *)s, n, GR_TFASCII, &w, &h, &b);
	return w;
}

/* n characters of the text from 'from', as they are shown */
static const char *field_shown(struct field *f, int from, int n)
{
	static const char stars[] = "********************************"
		"****************************************************************"
		"********************************";

	if (!f->secret)
		return f->s + from;
	return stars + (n < (int)sizeof(stars) - 1 ? sizeof(stars) - 1 - n : 0);
}

static int field_w(struct field *f, int from, int n)
{
	return field_tw(field_shown(f, from, n), n);
}

static void field_init(struct field *f, char *s, int max, int select_all)
{
	f->s = s;
	f->max = max;
	f->cur = strlen(s);
	f->off = 0;
	f->anc = 0;
	f->sel = select_all && s[0];
}

/* the selected part, from *a up to *b; 0 if nothing is selected */
static int field_range(struct field *f, int *a, int *b)
{
	*a = f->anc < f->cur ? f->anc : f->cur;
	*b = f->anc < f->cur ? f->cur : f->anc;
	return f->sel && *a < *b;
}

/* delete the selected text */
static void field_cut(struct field *f)
{
	int a, b;

	if (field_range(f, &a, &b)) {
		memmove(f->s + a, f->s + b, strlen(f->s + b) + 1);
		f->cur = a;
	}
	f->sel = 0;
}

/*
 * May the character go in? 'reject' lists those that may not, or, after a
 * ^, the only ones that may; NULL takes any.
 */
static int field_takes(int c, const char *reject)
{
	if (c < ' ' || c == 127)
		return 0;
	if (!reject)
		return 1;
	if (*reject == '^')
		return strchr(reject + 1, c) != NULL;
	return strchr(reject, c) == NULL;
}

static void field_put(struct field *f, int c)
{
	int n = strlen(f->s);

	if (n >= f->max)
		return;
	memmove(f->s + f->cur + 1, f->s + f->cur, n - f->cur + 1);
	f->s[f->cur++] = (char)c;
}

/* the clipboard's first line goes in at the cursor, in place of what is
 * selected; nothing changes if the field takes none of it */
static void field_paste(struct field *f, const char *reject)
{
	char *t = SxClipText(1024), *p = t;
	int first = 1;

	if (!t)
		return;
	while (*p == '\n')
		p++;
	for (; *p && *p != '\n'; p++) {
		int c = *p == '\t' ? ' ' : (unsigned char)*p;
		if (!field_takes(c, reject))
			continue;
		if (first)
			field_cut(f);
		first = 0;
		field_put(f, c);
	}
	free(t);
}

/* the cursor goes to 'to'; with Shift it selects on the way */
static void field_move(struct field *f, int to, int shift)
{
	if (shift && !f->sel)
		f->anc = f->cur;
	f->cur = to;
	f->sel = shift && f->anc != f->cur;
}

/*
 * A key for the field. 'reject' lists characters it doesn't take (or NULL,
 * or see field_takes). Returns 1 when it used the key (redraw the field),
 * 0 when it didn't.
 */
static int field_key(struct field *f, unsigned int ch, const char *reject)
{
	int n = strlen(f->s), a, b, sel = field_range(f, &a, &b);
	int shift = (SxKeyMods() & MWKMOD_SHIFT) != 0;

	switch (ch) {
	case MWKEY_LEFT:
		field_move(f, sel && !shift ? a : f->cur > 0 ? f->cur - 1 : 0, shift);
		return 1;
	case MWKEY_RIGHT:
		field_move(f, sel && !shift ? b : f->cur < n ? f->cur + 1 : n, shift);
		return 1;
	case MWKEY_HOME:
		field_move(f, 0, shift);
		return 1;
	case MWKEY_END:
		field_move(f, n, shift);
		return 1;
	case MWKEY_BACKSPACE:
	case MWKEY_DELETE:
	case 127:
		if (sel) {
			field_cut(f);
		} else if (ch == MWKEY_BACKSPACE && f->cur > 0) {
			memmove(f->s + f->cur - 1, f->s + f->cur, n - f->cur + 1);
			f->cur--;
		} else if (ch != MWKEY_BACKSPACE && f->cur < n) {
			memmove(f->s + f->cur, f->s + f->cur + 1, n - f->cur);
		}
		return 1;
	case 1:				/* Ctrl+A */
		f->anc = 0;
		f->cur = n;
		f->sel = n > 0;
		return 1;
	case 3:				/* Ctrl+C */
	case 24:			/* Ctrl+X */
		if (sel && !f->secret &&
		    SxClipPutText(f->s + a, b - a) == 0 && ch == 24)
			field_cut(f);
		return 1;
	case 22:			/* Ctrl+V */
		field_paste(f, reject);
		return 1;
	}
	if (ch >= 127 || !field_takes(ch, reject))
		return 0;
	field_cut(f);
	field_put(f, ch);
	return 1;
}

/* keep the cursor in view in a box w pixels wide */
static void field_scroll(struct field *f, int w)
{
	int n = strlen(f->s);

	if (f->cur > n)
		f->cur = n;
	if (f->anc > n)
		f->anc = n;
	if (f->off > f->cur)
		f->off = f->cur;
	while (f->off < f->cur && field_w(f, f->off, f->cur - f->off) > w - 6)
		f->off++;
	/* room to spare on the right: show more of the start */
	while (f->off > 0 && field_w(f, f->off - 1, n - f->off + 1) <= w - 6)
		f->off--;
}

/*
 * Draw the white inside of the box at x, y (w x h). 'focus' draws the
 * cursor and what is selected.
 */
static void field_draw(struct field *f, GR_WINDOW_ID wid, int x, int y, int w, int h,
                       int focus)
{
	GR_SIZE tw, th, tb;
	int vis, ty, cx, a, b, e, i, p[4];

	f->wid = wid;
	f->x = x;
	f->y = y;
	f->w = w;
	f->h = h;
	field_scroll(f, w);
	vis = strlen(f->s) - f->off;
	while (vis > 0 && field_w(f, f->off, vis) > w - 4)
		vis--;
	GrGetGCTextSize(gc, "Ag", 2, GR_TFASCII, &tw, &th, &tb);
	ty = y + (h - th) / 2;
	GrSetGCForeground(gc, GR_RGB(255, 255, 255));
	GrFillRect(wid, gc, x, y, w, h);

	/* what is before the selection, the selection, and what is after */
	e = f->off + vis;
	if (!field_range(f, &a, &b) || !focus)
		a = b = e;
	p[0] = f->off;
	p[1] = a < f->off ? f->off : a > e ? e : a;
	p[2] = b < f->off ? f->off : b > e ? e : b;
	p[3] = e;
	for (i = 0, cx = x + 3; i < 3; i++) {
		int n = p[i + 1] - p[i], pw = field_w(f, p[i], n);

		if (!n)
			continue;
		if (i == 1) {
#ifdef C_SEL
			GrSetGCForeground(gc, C_SEL);
			GrFillRect(wid, gc, cx, ty - 1, pw, th + 2);
			GrSetGCForeground(gc, C_SELTEXT);
#else
			GrSetGCForeground(gc, GR_RGB(0, 0, 128));
			GrFillRect(wid, gc, cx, ty - 1, pw, th + 2);
			GrSetGCForeground(gc, GR_RGB(255, 255, 255));
#endif
		} else {
			GrSetGCForeground(gc, GR_RGB(0, 0, 0));
		}
		GrText(wid, gc, cx, ty, (void *)field_shown(f, p[i], n), n,
		       GR_TFASCII | GR_TFTOP);
		cx += pw;
	}
	if (focus && a == b) {
		cx = x + 3 + field_w(f, f->off, f->cur - f->off);
		if (cx > x + w - 2)
			cx = x + w - 2;
		GrSetGCForeground(gc, GR_RGB(0, 0, 0));
		GrLine(wid, gc, cx, ty - 1, cx, ty + th);
	}
}

/* the place in the text at px pixels from the box's left edge */
static int field_at(struct field *f, int px)
{
	int n = strlen(f->s), i, a = 0, b;

	px -= 3;
	if (px < 0)
		return f->off > 0 ? f->off - 1 : 0;	/* a drag scrolls */
	for (i = f->off; i < n; i++, a = b) {
		b = field_w(f, f->off, i - f->off + 1);
		if (px < (a + b) / 2)
			break;
	}
	return i;
}

/*
 * A click at px pixels from the box's left edge puts the cursor there; with
 * Shift it selects up to there. Twice in the same place: the word. Then it
 * follows the mouse until the button is let go, and selects.
 */
static void field_click(struct field *f, int px)
{
	static struct field *last;
	static struct timeval then;
	static int at;
	struct timeval now;
	GR_COORD x, y;
	int i = field_at(f, px), n = strlen(f->s), twice;
	long ms;

	gettimeofday(&now, NULL);
	ms = (now.tv_sec - then.tv_sec) * 1000L + (now.tv_usec - then.tv_usec) / 1000;
	twice = last == f && at == i && ms >= 0 && ms < 400 && n > 0;
	last = twice ? NULL : f;
	then = now;
	at = i;
	field_move(f, i, (SxKeyMods() & MWKMOD_SHIFT) != 0);
	if (twice && f->secret) {
		f->anc = 0;
		f->cur = n;
		f->sel = 1;
	} else if (twice) {
		for (f->anc = i; f->anc > 0 && f->s[f->anc - 1] != ' '; f->anc--)
			;
		while (f->cur < n && f->s[f->cur] != ' ')
			f->cur++;
		f->sel = f->anc != f->cur;
	}
	if (!f->wid)
		return;
	field_draw(f, f->wid, f->x, f->y, f->w, f->h, 1);
	if (!f->sel)
		f->anc = i;
	while (SxTrackMouse(f->wid, &x, &y)) {
		i = field_at(f, x - f->x);
		if (i == f->cur || twice)
			continue;
		f->cur = i;
		f->sel = f->anc != i;
		field_draw(f, f->wid, f->x, f->y, f->w, f->h, 1);
	}
}

#endif
