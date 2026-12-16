/*
 * sxfield.h - a one-line text box for the SX-ELKS programs (sxfiles,
 * sxstore, the desktop's Run box).
 *
 * Click to put the cursor anywhere, Left/Right/Home/End move it, Backspace
 * deletes before it and Delete after it; typing goes in at the cursor. Text
 * longer than the box scrolls sideways to keep the cursor in view. A field
 * can start "selected" (shown highlighted): the first key typed replaces it,
 * Left/Home or Right/End keep it and move to its start or end.
 *
 * Include it after nano-X.h and after declaring the GC every program here
 * draws with:  static GR_GC_ID gc;
 */
#ifndef SXFIELD_H
#define SXFIELD_H

struct field {
	char *s;		/* the text */
	int max;		/* most characters it can hold */
	int cur;		/* the cursor: characters before it */
	int off;		/* first character shown */
	int sel;		/* all selected: a key typed replaces it */
};

static int field_tw(const char *s, int n)
{
	GR_SIZE w, h, b;

	if (n <= 0)
		return 0;
	GrGetGCTextSize(gc, (void *)s, n, GR_TFASCII, &w, &h, &b);
	return w;
}

static void field_init(struct field *f, char *s, int max, int select_all)
{
	f->s = s;
	f->max = max;
	f->cur = strlen(s);
	f->off = 0;
	f->sel = select_all && s[0];
}

/*
 * A key for the field. 'reject' lists characters it doesn't take (or NULL).
 * Returns 1 when it used the key (redraw the field), 0 when it didn't.
 */
static int field_key(struct field *f, unsigned int ch, const char *reject)
{
	int n = strlen(f->s);

	if (ch == MWKEY_LEFT || ch == MWKEY_HOME) {
		if (f->sel || ch == MWKEY_HOME)
			f->cur = 0;
		else if (f->cur > 0)
			f->cur--;
		f->sel = 0;
		return 1;
	}
	if (ch == MWKEY_RIGHT || ch == MWKEY_END) {
		if (f->sel || ch == MWKEY_END)
			f->cur = n;
		else if (f->cur < n)
			f->cur++;
		f->sel = 0;
		return 1;
	}
	/* Backspace is 8 and the Delete key 127, on ELKS and on X11 */
	if (ch == MWKEY_BACKSPACE || ch == 8 || ch == MWKEY_DELETE || ch == 127) {
		if (f->sel) {
			f->s[0] = '\0';
			f->cur = f->off = f->sel = 0;
		} else if ((ch == MWKEY_BACKSPACE || ch == 8) && f->cur > 0) {
			memmove(f->s + f->cur - 1, f->s + f->cur, n - f->cur + 1);
			f->cur--;
		} else if ((ch == MWKEY_DELETE || ch == 127) && f->cur < n)
			memmove(f->s + f->cur, f->s + f->cur + 1, n - f->cur);
		return 1;
	}
	if (ch < ' ' || ch >= 127 || (reject && strchr(reject, (int)ch)))
		return 0;
	if (f->sel) {
		f->s[0] = '\0';
		f->cur = f->off = f->sel = n = 0;
	}
	if (n >= f->max)
		return 1;
	memmove(f->s + f->cur + 1, f->s + f->cur, n - f->cur + 1);
	f->s[f->cur++] = (char)ch;
	return 1;
}

/* keep the cursor in view in a box w pixels wide */
static void field_scroll(struct field *f, int w)
{
	int n = strlen(f->s);

	if (f->cur > n)
		f->cur = n;
	if (f->off > f->cur)
		f->off = f->cur;
	while (f->off < f->cur && field_tw(f->s + f->off, f->cur - f->off) > w - 6)
		f->off++;
	/* room to spare on the right: show more of the start */
	while (f->off > 0 && field_tw(f->s + f->off - 1, n - f->off + 1) <= w - 6)
		f->off--;
}

/*
 * Draw the white inside of the box at x, y (w x h). 'focus' draws the
 * cursor.
 */
static void field_draw(struct field *f, GR_WINDOW_ID wid, int x, int y, int w, int h,
                       int focus)
{
	GR_SIZE tw, th, tb;
	int n, vis, ty, cx;

	field_scroll(f, w);
	n = strlen(f->s) - f->off;
	vis = n;
	while (vis > 0 && field_tw(f->s + f->off, vis) > w - 4)
		vis--;
	GrGetGCTextSize(gc, "Ag", 2, GR_TFASCII, &tw, &th, &tb);
	ty = y + (h - th) / 2;
	GrSetGCForeground(gc, GR_RGB(255, 255, 255));
	GrFillRect(wid, gc, x, y, w, h);
	if (f->sel && vis) {
		GrSetGCForeground(gc, GR_RGB(0, 0, 128));
		GrFillRect(wid, gc, x + 2, ty - 1, field_tw(f->s + f->off, vis) + 2, th + 2);
		GrSetGCForeground(gc, GR_RGB(255, 255, 255));
	} else
		GrSetGCForeground(gc, GR_RGB(0, 0, 0));
	if (vis)
		GrText(wid, gc, x + 3, ty, (void *)(f->s + f->off), vis,
		       GR_TFASCII | GR_TFTOP);
	if (focus && !f->sel) {
		cx = x + 3 + field_tw(f->s + f->off, f->cur - f->off);
		if (cx > x + w - 2)
			cx = x + w - 2;
		GrSetGCForeground(gc, GR_RGB(0, 0, 0));
		GrLine(wid, gc, cx, ty - 1, cx, ty + th);
	}
}

/* a click at px pixels from the box's left edge puts the cursor there */
static void field_click(struct field *f, int px)
{
	int n = strlen(f->s), i, a, b;

	f->sel = 0;
	px -= 3;
	for (i = f->off; i < n; i++) {
		a = field_tw(f->s + f->off, i - f->off);
		b = field_tw(f->s + f->off, i - f->off + 1);
		if (px < (a + b) / 2)
			break;
	}
	f->cur = i;
}

#endif
