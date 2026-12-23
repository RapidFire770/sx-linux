/*
 * sxmenu.h - a menu bar and pop-up menus in the program's own window, as
 * in Files; Paint has the same.
 *
 * The program has gc, font_h, the C_ colours with sxtheme.h, and before
 * including this: MENU_WIN, MENU_W and MENU_H (its window and size) and
 * MBAR_H. It gives these:
 *
 *   mbars[], NMBARS   the menu bar: struct mbar for each title
 *   item_on(it)       can this item be used now?
 *   item_tick(it)     does it have a check mark?
 *   command(c)        do what the item with cmd c says
 *
 * and passes on the events: a press at y < MBAR_H to mbar_press(), keys to
 * m_key() while menu is not 0, and the menu window's own ones to
 * m_event().
 *
 * Copyright 2026 the SX-ELKS and SX-Linux authors. GPL v2.
 */
#ifndef SXMENU_H
#define SXMENU_H

struct mitem {
	const char *label;		/* NULL: a line between two groups */
	const char *key;
	char cmd;
};
struct mbar {
	const char *title;
	const struct mitem *items;
	int n;
};

#define NITEMS(a)	((int)(sizeof(a) / sizeof((a)[0])))
#define MI_H		18
#define SEP_H		8

static int item_on(const struct mitem *it);
static int item_tick(const struct mitem *it);
static void command(int c);

static GR_WINDOW_ID menu;		/* the open menu, or 0 */
static const struct mitem *m_items;
static int m_n, m_sel = -1, m_w, m_bar = -1;	/* m_bar: which menu bar title */

static void m_fill(GR_COLOR col, int x, int y, int w, int h)
{
	GrSetGCForeground(gc, col);
	GrFillRect(menu, gc, x, y, w, h);
}

static void m_line(GR_COLOR col, int x0, int y0, int x1, int y1)
{
	GrSetGCForeground(gc, col);
	GrLine(menu, gc, x0, y0, x1, y1);
}

static void m_text(GR_WINDOW_ID w, GR_COLOR col, int x, int y, const char *s)
{
	GrSetGCForeground(gc, col);
	GrText(w, gc, x, y, (void *)s, strlen(s), GR_TFASCII | GR_TFTOP);
}

static int m_tw(const char *s)
{
	GR_SIZE w, h, b;

	GrGetGCTextSize(gc, (void *)s, strlen(s), GR_TFASCII, &w, &h, &b);
	return w;
}

static int m_top(int i)
{
	int k, y = 3;

	for (k = 0; k < i; k++)
		y += m_items[k].label ? MI_H : SEP_H;
	return y;
}

static void m_draw_item(int i)
{
	const struct mitem *it = &m_items[i];
	int y = m_top(i), on = item_on(it);
	GR_COLOR fg;

	if (!it->label) {
		m_line(C_DKGRAY, 3, y + 3, m_w - 4, y + 3);
		m_line(C_WHITE, 3, y + 4, m_w - 4, y + 4);
		return;
	}
	m_fill(i == m_sel && on ? C_SEL : C_FACE, 3, y, m_w - 6, MI_H);
	fg = !on ? C_DKGRAY : i == m_sel ? C_SELTEXT : C_BLACK;
	if (!on)
		m_text(menu, C_WHITE, 21, y + (MI_H - font_h) / 2 + 1, it->label);
	m_text(menu, fg, 20, y + (MI_H - font_h) / 2, it->label);
	if (it->key)
		m_text(menu, fg, m_w - 12 - m_tw(it->key), y + (MI_H - font_h) / 2, it->key);
	if (item_tick(it)) {		/* check mark */
		int cx = 8, cy = y + MI_H / 2;

		m_line(fg, cx, cy, cx + 2, cy + 2);
		m_line(fg, cx + 2, cy + 2, cx + 6, cy - 2);
		m_line(fg, cx, cy + 1, cx + 2, cy + 3);
		m_line(fg, cx + 2, cy + 3, cx + 6, cy - 1);
	}
}

static void m_draw(void)
{
	int i, h = m_top(m_n) + 3;

	m_fill(C_FACE, 0, 0, m_w, h);
	m_line(C_WHITE, 0, 0, m_w - 1, 0);
	m_line(C_WHITE, 0, 0, 0, h - 1);
	m_line(C_BLACK, 0, h - 1, m_w - 1, h - 1);
	m_line(C_BLACK, m_w - 1, 0, m_w - 1, h - 1);
	m_line(C_DKGRAY, 1, h - 2, m_w - 2, h - 2);
	m_line(C_DKGRAY, m_w - 2, 1, m_w - 2, h - 2);
	for (i = 0; i < m_n; i++)
		m_draw_item(i);
}

static void m_close(void)
{
	if (menu)
		GrDestroyWindow(menu);
	menu = 0;
	m_bar = -1;
}

static void m_open(const struct mitem *items, int n, int x, int y, int bar)
{
	int i, w, h;

	m_close();
	m_items = items;
	m_n = n;
	m_sel = -1;
	m_bar = bar;
	m_w = 100;
	for (i = 0; i < n; i++) {
		if (!items[i].label)
			continue;
		w = m_tw(items[i].label) + 40 + (items[i].key ? m_tw(items[i].key) + 16 : 0);
		if (w > m_w)
			m_w = w;
	}
	h = m_top(n) + 3;
	if (x + m_w > MENU_W)
		x = MENU_W - m_w;
	if (y + h > MENU_H)
		y = y - h > 0 ? y - h : MENU_H - h;
	if (x < 0)
		x = 0;
	if (y < 0)
		y = 0;
	menu = GrNewWindow(MENU_WIN, x, y, m_w, h, 0, C_FACE, 0);
	GrSelectEvents(menu, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
	               GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_MOTION);
	GrMapWindow(menu);
	GrRaiseWindow(menu);
}

static int m_hit(int y)
{
	int i;

	for (i = 0; i < m_n; i++)
		if (m_items[i].label && y >= m_top(i) && y < m_top(i) + MI_H)
			return i;
	return -1;
}

static void m_select(int i)
{
	int old = m_sel;

	if (i == old)
		return;
	m_sel = i;
	if (old >= 0)
		m_draw_item(old);
	if (i >= 0)
		m_draw_item(i);
}

static void m_choose(int i)
{
	int c;

	if (i < 0 || !item_on(&m_items[i]))
		return;
	c = m_items[i].cmd;
	m_close();
	command(c);
}

/* ---------- the menu bar ---------- */

static const struct mbar mbars[NMBARS];

static int mbar_x(int b)
{
	int x = 8, i;

	for (i = 0; i < b; i++)
		x += m_tw(mbars[i].title) + 16;
	return x;
}

static void mbar_draw(void)
{
	int i;

	GrSetGCForeground(gc, C_FACE);
	GrFillRect(MENU_WIN, gc, 0, 0, MENU_W, MBAR_H - 1);
	for (i = 0; i < NMBARS; i++)
		m_text(MENU_WIN, C_BLACK, mbar_x(i), (MBAR_H - font_h) / 2, mbars[i].title);
	GrSetGCForeground(gc, C_DKGRAY);
	GrLine(MENU_WIN, gc, 0, MBAR_H - 1, MENU_W - 1, MBAR_H - 1);
}

static void mbar_open(int b)
{
	m_open(mbars[b].items, mbars[b].n, mbar_x(b) - 4, MBAR_H - 1, b);
}

static void mbar_press(int x)
{
	int i;

	for (i = 0; i < NMBARS; i++)
		if (x >= mbar_x(i) - 8 && x < mbar_x(i + 1) - 8)
			mbar_open(i);
}

/* ---------- its events ---------- */

static void m_key(int ch)
{
	int i = m_sel, k;

	if (ch == MWKEY_ESCAPE || ch == 27) {
		m_close();
		return;
	}
	if (ch == MWKEY_ENTER || ch == '\r') {
		m_choose(m_sel);
		return;
	}
	if ((ch == MWKEY_LEFT || ch == MWKEY_RIGHT) && m_bar >= 0) {
		mbar_open((m_bar + (ch == MWKEY_LEFT ? NMBARS - 1 : 1)) % NMBARS);
		return;
	}
	if (ch != MWKEY_UP && ch != MWKEY_DOWN)
		return;
	for (k = 0; k < m_n; k++) {
		i += ch == MWKEY_UP ? -1 : 1;
		if (i < 0)
			i = m_n - 1;
		if (i >= m_n)
			i = 0;
		if (m_items[i].label && item_on(&m_items[i]))
			break;
	}
	m_select(i);
}

/* an event of the menu's own window; an item is chosen on the release */
static void m_event(GR_EVENT *ev)
{
	int i;

	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		m_draw();
		break;
	case GR_EVENT_TYPE_BUTTON_UP:
		m_choose(m_hit(ev->button.y));
		break;
	case GR_EVENT_TYPE_MOUSE_MOTION:
		i = m_hit(ev->mouse.y);
		m_select(i >= 0 && item_on(&m_items[i]) ? i : -1);
		break;
	}
}

#endif
