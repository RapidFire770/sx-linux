/*
 * sxchoice.h - Win95 drop-down lists ("combo boxes") for the SX-Linux
 * programs that offer what a device on the PC can do: Print (sxprint) and
 * Scan (sxscan). The store server sends each choice as one line,
 *
 *	KEY|Label|default|value=Name|value=Name|...
 *
 * which choice_parse() adds to ch[]. A program draws each box with
 * choice_draw() where it likes; a click on a box calls choice_popup(),
 * which opens the list as a child window under the box (above it when
 * there is no room below). Then every event goes through choice_event()
 * first: a click, the wheel, or Up/Down and Enter pick from the list, Esc
 * or a click elsewhere closes it.
 *
 * Define CHOICE_MAX (choices) before including it. Include it after
 * nano-X.h and after declaring the GC the program draws with:
 * static GR_GC_ID gc;
 */
#ifndef SXCHOICE_H
#define SXCHOICE_H

#include "sxtheme.h"		/* the selected row: call theme_load() */

#ifndef CHOICE_VALS
#define CHOICE_VALS	16		/* values a choice can have */
#endif
#define CHOICE_ROW	16		/* a row of an open list */
#define CHOICE_ROWS	12		/* rows a list shows at once */
#define CHOICE_SAME	(-2)		/* choice_event(): used, nothing changed */
#define CHOICE_FN	static __attribute__((unused))

struct choice {
	char key[24];
	char label[16];
	int n, cur, def;
	char val[CHOICE_VALS][40];
	char name[CHOICE_VALS][24];
};

static struct choice ch[CHOICE_MAX];
static int nch;
static GR_WINDOW_ID ch_pop;			/* the open list, or 0 */
static int ch_open = -1, ch_top, ch_sel, ch_w, ch_h, ch_fh = 13;

static int ch_tw(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, strlen(s), GR_TFASCII, &w, &h, &b);
	ch_fh = h;
	return w;
}

/* a choice of the program's own; its values come from choice_value() */
CHOICE_FN struct choice *choice_add(const char *key, const char *label)
{
	struct choice *c;

	if (nch >= CHOICE_MAX)
		return NULL;
	c = &ch[nch++];
	memset(c, 0, sizeof(*c));
	snprintf(c->key, sizeof(c->key), "%s", key);
	snprintf(c->label, sizeof(c->label), "%s", label);
	return c;
}

CHOICE_FN void choice_value(struct choice *c, const char *val, const char *name)
{
	if (!c || c->n >= CHOICE_VALS)
		return;
	snprintf(c->val[c->n], sizeof(c->val[0]), "%s", val);
	snprintf(c->name[c->n], sizeof(c->name[0]), "%s", name);
	c->n++;
}

/* one "KEY|Label|default|value=Name|..." line from the server */
CHOICE_FN void choice_parse(char *p)
{
	struct choice *c;
	char *f[3 + CHOICE_VALS], *eq;
	int nf = 0, i;

	p[strcspn(p, "\r\n")] = '\0';
	while (p && nf < 3 + CHOICE_VALS) {
		f[nf++] = p;
		p = strchr(p, '|');
		if (p)
			*p++ = '\0';
	}
	if (nf < 4 || !f[0][0])
		return;
	c = choice_add(f[0], f[1]);
	if (!c)
		return;
	for (i = 3; i < nf; i++) {
		eq = strchr(f[i], '=');
		if (!eq || eq == f[i])
			continue;
		*eq = '\0';
		if (!strcmp(f[i], f[2]))
			c->def = c->n;
		choice_value(c, f[i], eq + 1);
	}
	if (c->n < 1)
		nch--;			/* nothing to choose */
	c->cur = c->def;
}

/* every "KEY|..." line of a server's reply */
CHOICE_FN void choice_parse_all(char *buf)
{
	char *p, *e;

	for (p = buf; *p; p = e) {
		e = strchr(p, '\n');
		if (e)
			*e++ = '\0';
		else
			e = p + strlen(p);
		choice_parse(p);
	}
}

CHOICE_FN int choice_find(const char *key)
{
	int i;

	for (i = 0; i < nch; i++)
		if (!strcmp(ch[i].key, key))
			return i;
	return -1;
}

/* the value chosen for key, or "" */
CHOICE_FN const char *choice_get(const char *key)
{
	int i = choice_find(key);

	return i < 0 ? "" : ch[i].val[ch[i].cur];
}

static void ch_line(GR_WINDOW_ID w, GR_COLOR c, int x0, int y0, int x1, int y1)
{
	GrSetGCForeground(gc, c);
	GrLine(w, gc, x0, y0, x1, y1);
}

/* the sunken box with the value and the arrow button, at x, y (bw x bh) */
CHOICE_FN void choice_draw(GR_WINDOW_ID w, int i, int x, int y, int bw, int bh)
{
	struct choice *c = &ch[i];
	int k, ax = x + bw - 18;

	ch_tw(c->name[c->cur]);
	GrSetGCForeground(gc, GR_RGB(255, 255, 255));
	GrFillRect(w, gc, x + 2, y + 2, bw - 4, bh - 4);
	ch_line(w, GR_RGB(128, 128, 128), x, y, x + bw - 1, y);
	ch_line(w, GR_RGB(128, 128, 128), x, y, x, y + bh - 1);
	ch_line(w, GR_RGB(255, 255, 255), x, y + bh - 1, x + bw - 1, y + bh - 1);
	ch_line(w, GR_RGB(255, 255, 255), x + bw - 1, y, x + bw - 1, y + bh - 1);
	ch_line(w, GR_RGB(0, 0, 0), x + 1, y + 1, x + bw - 2, y + 1);
	ch_line(w, GR_RGB(0, 0, 0), x + 1, y + 1, x + 1, y + bh - 2);
	GrSetGCForeground(gc, GR_RGB(0, 0, 0));
	GrText(w, gc, x + 5, y + (bh - ch_fh) / 2, c->name[c->cur], strlen(c->name[c->cur]),
	       GR_TFASCII | GR_TFTOP);
	/* the arrow button */
	GrSetGCForeground(gc, GR_RGB(192, 192, 192));
	GrFillRect(w, gc, ax, y + 2, 16, bh - 4);
	ch_line(w, GR_RGB(255, 255, 255), ax, y + 2, ax + 15, y + 2);
	ch_line(w, GR_RGB(255, 255, 255), ax, y + 2, ax, y + bh - 3);
	ch_line(w, GR_RGB(0, 0, 0), ax, y + bh - 3, ax + 15, y + bh - 3);
	ch_line(w, GR_RGB(0, 0, 0), ax + 15, y + 2, ax + 15, y + bh - 3);
	for (k = 0; k < 4; k++)
		ch_line(w, GR_RGB(0, 0, 0), ax + 4 + k, y + bh / 2 - 2 + k,
		        ax + 10 - k, y + bh / 2 - 2 + k);
}

static void ch_pop_draw(void)
{
	struct choice *c = &ch[ch_open];
	int i, y;

	GrSetGCForeground(gc, GR_RGB(0, 0, 0));
	GrRect(ch_pop, gc, 0, 0, ch_w, ch_h);
	for (i = ch_top; i < c->n && i < ch_top + CHOICE_ROWS; i++) {
		y = 1 + (i - ch_top) * CHOICE_ROW;
		GrSetGCForeground(gc, i == ch_sel ? C_SEL : GR_RGB(255, 255, 255));
		GrFillRect(ch_pop, gc, 1, y, ch_w - 2, CHOICE_ROW);
		GrSetGCForeground(gc, i == ch_sel ? C_SELTEXT : GR_RGB(0, 0, 0));
		GrText(ch_pop, gc, 5, y + (CHOICE_ROW - ch_fh) / 2, c->name[i], strlen(c->name[i]),
		       GR_TFASCII | GR_TFTOP);
	}
	if (c->n > CHOICE_ROWS) {	/* more above or below: a thin bar shows where */
		int bh = ch_h - 2;

		GrSetGCForeground(gc, GR_RGB(192, 192, 192));
		GrFillRect(ch_pop, gc, ch_w - 5, 1, 4, bh);
		GrSetGCForeground(gc, GR_RGB(128, 128, 128));
		GrFillRect(ch_pop, gc, ch_w - 5, 1 + bh * ch_top / c->n, 4, bh * CHOICE_ROWS / c->n);
	}
}

CHOICE_FN void choice_close(void)
{
	if (ch_pop)
		GrDestroyWindow(ch_pop);
	ch_pop = 0;
	ch_open = -1;
}

/*
 * Open choice i's list under its box (x, y, bw x bh) in parent, a window
 * win_w x win_h, so the list stays inside it.
 */
CHOICE_FN void choice_popup(GR_WINDOW_ID parent, int i, int x, int y, int bw, int bh,
                            int win_w, int win_h)
{
	struct choice *c = &ch[i];
	int k, w, rows = c->n < CHOICE_ROWS ? c->n : CHOICE_ROWS, px, py;

	choice_close();
	ch_open = i;
	ch_sel = c->cur;
	ch_top = ch_sel >= CHOICE_ROWS ? ch_sel - CHOICE_ROWS + 1 : 0;
	ch_w = bw;
	for (k = 0; k < c->n; k++) {
		w = ch_tw(c->name[k]) + 16;
		if (w > ch_w)
			ch_w = w;
	}
	ch_h = rows * CHOICE_ROW + 2;
	px = x;
	if (px + ch_w > win_w - 2)
		px = win_w - 2 - ch_w;
	py = y + bh;
	if (py + ch_h > win_h)		/* no room below: above */
		py = y - ch_h;
	if (py < 0)
		py = 0;
	ch_pop = GrNewWindow(parent, px, py, ch_w, ch_h, 0, GR_RGB(255, 255, 255), 0);
	/* BUTTON_UP too, so the click stays with the list */
	GrSelectEvents(ch_pop, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_WHEEL);
	GrMapWindow(ch_pop);
	GrRaiseWindow(ch_pop);
}

static int ch_choose(int k)
{
	int i = ch_open;

	choice_close();
	if (k < 0 || k >= ch[i].n)
		return CHOICE_SAME;
	ch[i].cur = k;
	return i;
}

static void ch_move(int d)
{
	ch_sel += d;
	if (ch_sel >= ch[ch_open].n)
		ch_sel = ch[ch_open].n - 1;
	if (ch_sel < 0)
		ch_sel = 0;
	if (ch_sel < ch_top)
		ch_top = ch_sel;
	if (ch_sel >= ch_top + CHOICE_ROWS)
		ch_top = ch_sel - CHOICE_ROWS + 1;
	ch_pop_draw();
}

/*
 * Every event, while a list is open. Returns -1 when the event isn't the
 * list's business, CHOICE_SAME when the list used it, or the number of
 * the choice whose value was just picked (redraw its box).
 */
CHOICE_FN int choice_event(GR_EVENT *ev)
{
	if (!ch_pop)
		return -1;
	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (ev->exposure.wid != ch_pop)
			return -1;
		ch_pop_draw();
		return CHOICE_SAME;
	case GR_EVENT_TYPE_BUTTON_DOWN:
		if (ev->button.wid != ch_pop) {	/* a click elsewhere closes it */
			choice_close();
			return CHOICE_SAME;
		}
		if (ev->button.changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
			int d = (ev->button.changebuttons & GR_BUTTON_SCROLLUP) ? -1 : 1;
			int max = ch[ch_open].n - CHOICE_ROWS;

			ch_top += d;
			if (ch_top > max)
				ch_top = max;
			if (ch_top < 0)
				ch_top = 0;
			ch_pop_draw();
			return CHOICE_SAME;
		}
		return ch_choose(ch_top + (ev->button.y - 1) / CHOICE_ROW);
	case GR_EVENT_TYPE_BUTTON_UP:
		return ev->button.wid == ch_pop ? CHOICE_SAME : -1;
	case GR_EVENT_TYPE_KEY_DOWN:
		switch (ev->keystroke.ch) {
		case MWKEY_UP:		ch_move(-1); break;
		case MWKEY_DOWN:	ch_move(1); break;
		case MWKEY_ENTER: case '\n': case ' ':
			return ch_choose(ch_sel);
		case MWKEY_ESCAPE:	choice_close(); break;
		}
		return CHOICE_SAME;
	}
	return -1;
}

#endif
