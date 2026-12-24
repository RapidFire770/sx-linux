/*
 * popup.c - what opens over the windows: menus, the lists of ui_choice(),
 * tips.
 *
 * Each is a small window of its own on the screen, so it can be bigger than
 * the program's window. The keys stay where they were: while a pop-up is
 * open the library gives them to it (ui__popup_event). Under a menu or a
 * list lies an invisible window over the whole screen; a click there closes
 * it and does nothing else, as in the desktop's own menus.
 *
 * Copyright 2026 the SX-Linux authors. GPL v2.
 */
#include <stdlib.h>
#include <string.h>

#include "ui.h"

static GR_WINDOW_ID catcher;

/* a window w x h at x, y of the screen */
GR_WINDOW_ID ui__popup(int x, int y, int w, int h, int catch)
{
	GR_WINDOW_ID wid;

	if (catch && !catcher) {
		catcher = GrNewInputWindow(GR_ROOT_WINDOW_ID, 0, 0, 640, 480);
		GrSelectEvents(catcher, GR_EVENT_MASK_BUTTON_DOWN |
			       GR_EVENT_MASK_BUTTON_UP);
		GrMapWindow(catcher);
	}
	wid = GrNewWindowEx(SX_WM_PROPS_POPUP, NULL, GR_ROOT_WINDOW_ID, x, y,
			    w, h, C_FACE);
	GrSelectEvents(wid, GR_EVENT_MASK_EXPOSURE | GR_EVENT_MASK_BUTTON_DOWN |
		       GR_EVENT_MASK_BUTTON_UP | GR_EVENT_MASK_MOUSE_MOTION |
		       GR_EVENT_MASK_WHEEL);
	GrMapWindow(wid);
	GrRaiseWindow(wid);
	return wid;
}

static void uncatch(void)
{
	if (catcher)
		GrDestroyWindow(catcher);
	catcher = 0;
}

/* ---- menus ---- */

#define ITEM_H	18
#define LINE_H	8
#define MBAR_H	20

struct title {
	char *name;
	struct ui_item *items;
	int x, w;
};

/* the menu bar: ui.more */
struct mbar {
	struct title *t;
	int n;
	int open;		/* which title is down, or -1 */
	int x, y;		/* its window on the screen, when it opened */
};
#define M(w)	((struct mbar *)(w)->more)

static struct {
	GR_WINDOW_ID wid;
	struct ui_item *items;
	struct ui *for_;	/* what the functions get */
	struct ui *bar;		/* the menu bar it belongs to, or NULL */
	int n, sel, w, h;
	int x, y;		/* on the screen */
	int moved;		/* the mouse chose something since it opened */
} menu;

static int is_line(const struct ui_item *it)
{
	return it->label[0] == '-' && !it->label[1];
}

static int item_y(int i)
{
	int k, y = 3;

	for (k = 0; k < i; k++)
		y += is_line(&menu.items[k]) ? LINE_H : ITEM_H;
	return y;
}

static void draw_item(int i)
{
	const struct ui_item *it = &menu.items[i];
	int y = item_y(i), on = !(it->flags & UI_OFF), k;
	int ty = y + (ITEM_H - ui__font_h(0)) / 2;
	GR_COLOR c = !on ? C_DKGRAY : i == menu.sel ? C_SELTEXT : C_BLACK;

	ui__use_font(0);
	if (is_line(it)) {
		ui__fill(menu.wid, C_DKGRAY, 3, y + 3, menu.w - 6, 1);
		ui__fill(menu.wid, C_WHITE, 3, y + 4, menu.w - 6, 1);
		return;
	}
	ui__fill(menu.wid, i == menu.sel && on ? C_SEL : C_FACE, 3, y, menu.w - 6, ITEM_H);
	k = it->art ? 44 : 20;
	if (!on)
		ui__text(menu.wid, C_WHITE, k + 1, ty + 1, it->label, -1);
	ui__text(menu.wid, c, k, ty, it->label, -1);
	if (it->key)
		ui__text(menu.wid, c, menu.w - 12 - ui__tw(0, it->key, -1), ty, it->key, -1);
	if (it->art)
		ui__art(menu.wid, 22, y + 1, 16, it->art, !on);
	if (it->flags & UI_TICK)
		for (k = 0; k < 7; k++)
			ui__fill(menu.wid, c, 8 + k, y + (k < 3 ? 8 + k : 12 - k), 1, 2);
}

static void draw_menu(void)
{
	int i;

	ui__raise(menu.wid, 0, 0, menu.w, menu.h, 0);
	for (i = 0; i < menu.n; i++)
		draw_item(i);
}

static void close_menu(void)
{
	if (!menu.wid)
		return;
	GrDestroyWindow(menu.wid);
	menu.wid = 0;
	if (menu.bar) {
		M(menu.bar)->open = -1;
		ui__dirty(menu.bar);
	}
	ui__popup_event = NULL;
	ui__popup_close = NULL;
	uncatch();
}

static void select_item(int i)
{
	int old = menu.sel;

	if (i == old)
		return;
	menu.sel = i;
	if (old >= 0)
		draw_item(old);
	if (i >= 0)
		draw_item(i);
}

static int can_choose(int i)
{
	return i >= 0 && i < menu.n && !is_line(&menu.items[i]) &&
		!(menu.items[i].flags & UI_OFF);
}

static void choose(int i)
{
	ui_fn fn;
	struct ui *w = menu.for_;

	if (!can_choose(i))
		return;
	fn = menu.items[i].fn;
	close_menu();
	ui__call(fn, w);
}

static int item_at(int x, int y)
{
	int i;

	if (x < 0 || x >= menu.w)
		return -1;
	for (i = 0; i < menu.n; i++)
		if (y >= item_y(i) && y < item_y(i + 1))
			return i;
	return -1;
}

static void open_title(struct ui *bar, int i);

/* the next one that can be chosen, from sel in direction d */
static void step_item(int d)
{
	int i = menu.sel, k;

	if (i < 0 && d < 0)
		i = menu.n;
	for (k = 0; k < menu.n; k++) {
		i = (i + d + menu.n) % menu.n;
		if (can_choose(i)) {
			select_item(i);
			return;
		}
	}
}

static void menu_key(int key)
{
	int i, n;

	switch (key) {
	case UI_KEY_ESC:
		close_menu();
		return;
	case UI_KEY_ENTER:
	case ' ':
		choose(menu.sel);
		return;
	case UI_KEY_UP:
		step_item(-1);
		return;
	case UI_KEY_DOWN:
		step_item(1);
		return;
	case UI_KEY_LEFT:
	case UI_KEY_RIGHT:
		if (!menu.bar)
			return;
		n = M(menu.bar)->n;
		i = (M(menu.bar)->open + (key == UI_KEY_LEFT ? n - 1 : 1)) % n;
		open_title(menu.bar, i);
		step_item(1);
		return;
	}
	/* a letter goes to the next item that begins with it */
	for (n = 1; n <= menu.n; n++) {
		i = (menu.sel + n + menu.n) % menu.n;
		if (can_choose(i) && key < 128 && (menu.items[i].label[0] | 32) == (key | 32)) {
			select_item(i);
			return;
		}
	}
}

/*
 * Every event while a menu is open. An item is chosen on the release, so
 * both ways work: click, click; and press on the title, drag, let go.
 */
static int menu_event(GR_EVENT *ev)
{
	int i, mine = ev->general.wid == menu.wid;

	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (!mine)
			return 0;
		draw_menu();
		return 1;
	case GR_EVENT_TYPE_KEY_DOWN:
		menu_key(ev->keystroke.ch);
		return 1;
	case GR_EVENT_TYPE_MOUSE_MOTION:
		if (!mine) {
			/* the drag that opened it belongs to the menu bar */
			GR_WINDOW_ID w = ev->mouse.wid;

			if (!menu.bar || w != WIN(menu.bar->win)->wid)
				return 0;
			menu.bar->ops->drag(menu.bar, ev->mouse.x, ev->mouse.y);
			return 1;
		}
		i = item_at(ev->mouse.x, ev->mouse.y);
		if (i >= 0)
			menu.moved = 1;
		select_item(can_choose(i) ? i : -1);
		return 1;
	case GR_EVENT_TYPE_BUTTON_DOWN:
		if (mine)
			return 1;
		close_menu();
		return 1;
	case GR_EVENT_TYPE_BUTTON_UP:
		if (!mine)
			return 0;
		choose(item_at(ev->button.x, ev->button.y));
		return 1;
	case GR_EVENT_TYPE_FOCUS_OUT:
	case GR_EVENT_TYPE_CLOSE_REQ:
		close_menu();
		return 0;
	}
	return 0;
}

static void open_menu(struct ui_item *items, struct ui *for_, struct ui *bar,
		      int x, int y, int above)
{
	int i, w, k;

	if (ui__popup_close)
		ui__popup_close();
	if (for_->fn_menu)
		ui__call(for_->fn_menu, for_);
	else if (for_->win->fn_menu)
		ui__call(for_->win->fn_menu, for_->win);
	menu.items = items;
	menu.for_ = for_;
	menu.bar = bar;
	menu.sel = -1;
	menu.moved = 0;
	for (i = 0, w = 60; items[i].label; i++) {
		if (is_line(&items[i]))
			continue;
		k = ui__tw(0, items[i].label, -1) + (items[i].art ? 64 : 40);
		if (items[i].key)
			k += ui__tw(0, items[i].key, -1) + 16;
		if (k > w)
			w = k;
	}
	menu.n = i;
	menu.w = w;
	menu.h = item_y(i) + 3;
	if (x + w > SCR_W)
		x = SCR_W - w;
	if (y + menu.h > 480)
		y = above - menu.h;
	menu.x = x < 0 ? 0 : x;
	menu.y = y < 0 ? 0 : y;
	menu.wid = ui__popup(menu.x, menu.y, w, menu.h, 1);
	ui__popup_event = menu_event;
	ui__popup_close = close_menu;
}

/* ---- the menu bar ---- */

/* where the place x, y of a window is on the screen */
static void add_window(GR_WINDOW_ID wid, int *x, int *y)
{
	GR_WINDOW_INFO wi;

	while (wid && wid != GR_ROOT_WINDOW_ID) {
		GrGetWindowInfo(wid, &wi);
		*x += wi.x;
		*y += wi.y;
		wid = wi.parent;
	}
}

/* where a thing is on the screen */
static void on_screen(struct ui *w, int *x, int *y)
{
	*x = w->at[X];
	*y = w->at[Y];
	add_window(WIN(w->win)->wid, x, y);
}

static void bar_measure(struct ui *w)
{
	struct mbar *m = M(w);
	int i, x = 2;

	for (i = 0; i < m->n; i++) {
		m->t[i].x = x;
		m->t[i].w = ui__tw(0, m->t[i].name, -1) + 14;
		x += m->t[i].w;
	}
	if (w->first) {			/* ui_corner() */
		ui__measure(w->first);
		x += w->first->want[X] + 4;
	}
	w->want[X] = w->least[X] = x + 2;
	w->want[Y] = w->least[Y] = MBAR_H;
}

static void bar_place(struct ui *w)
{
	struct ui *c = w->first;

	if (c)
		ui__place(c, w->at[X] + w->size[X] - c->want[X] - 2, w->at[Y] + 1,
			  c->want[X], MBAR_H - 2);
}

static void bar_draw(struct ui *w)
{
	struct mbar *m = M(w);
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int i, x = 0;

	ui__use_font(0);
	for (i = 0; i < m->n; i++) {
		struct title *t = &m->t[i];

		ui__fill(wid, i == m->open ? C_SEL : C_FACE, w->at[X] + t->x, w->at[Y] + 1,
			 t->w, MBAR_H - 2);
		ui__text(wid, i == m->open ? C_SELTEXT : C_BLACK, w->at[X] + t->x + 7,
			 w->at[Y] + (MBAR_H - ui__font_h(0)) / 2, t->name, -1);
		x = t->x + t->w;
	}
	/* the buttons at the end draw themselves */
	ui__fill(wid, C_FACE, w->at[X] + x, w->at[Y] + 1,
		 (w->first ? w->first->at[X] - w->at[X] : w->size[X]) - x, MBAR_H - 2);
	if (w->first)
		ui__fill(wid, C_FACE, w->at[X] + w->size[X] - 2, w->at[Y] + 1, 2, MBAR_H - 2);
}

static void open_title(struct ui *bar, int i)
{
	struct mbar *m = M(bar);
	int x, y;

	on_screen(bar, &x, &y);
	m->x = x - bar->at[X];
	m->y = y - bar->at[Y];
	open_menu(m->t[i].items, bar->win, bar, x + m->t[i].x, y + MBAR_H, y);
	m->open = i;
	ui__dirty(bar);
}

static int title_at(struct ui *w, int x, int y)
{
	struct mbar *m = M(w);
	int i;

	x -= w->at[X];
	y -= w->at[Y];
	for (i = 0; i < m->n; i++)
		if (x >= m->t[i].x && x < m->t[i].x + m->t[i].w && y >= 0 && y < MBAR_H)
			return i;
	return -1;
}

static void bar_press(struct ui *w, const struct ui_mouse *ms)
{
	int i = title_at(w, ms->x, ms->y);

	if (i >= 0)
		open_title(w, i);
}

/* the button is still down since the title was pressed: over another title
 * that one opens, over the menu its items light up */
static void bar_drag(struct ui *w, int x, int y)
{
	int i = title_at(w, x, y);

	if (i >= 0 && i != M(w)->open) {
		open_title(w, i);
		return;
	}
	if (!menu.wid)
		return;
	i = item_at(M(w)->x + x - menu.x, M(w)->y + y - menu.y);
	if (i >= 0)
		menu.moved = 1;
	select_item(can_choose(i) ? i : -1);
}

static void bar_release(struct ui *w, int x, int y)
{
	(void)x;
	(void)y;
	(void)w;
	if (menu.wid && menu.moved)
		choose(menu.sel);
}

static void bar_free(struct ui *w)
{
	struct mbar *m = M(w);
	int i;

	for (i = 0; i < m->n; i++)
		free(m->t[i].name);
	free(m->t);
}

static const struct ops bar_ops = {
	.name = "a menu bar",
	.flags = F_BOX | F_FILL, .measure = bar_measure, .place = bar_place,
	.draw = bar_draw, .press = bar_press, .drag = bar_drag, .release = bar_release,
	.free = bar_free,
};

/* does the key named in an item ("Ctrl+S", "F5", "Del") mean this one? */
static int same_key(const char *s, int key, int keys)
{
	static const struct {
		const char *name;
		int key;
	} names[] = {
		{ "Del", UI_KEY_DELETE }, { "Delete", UI_KEY_DELETE },
		{ "Ins", UI_KEY_INSERT }, { "Enter", UI_KEY_ENTER },
		{ "Home", UI_KEY_HOME }, { "End", UI_KEY_END },
		{ "PgUp", UI_KEY_PAGEUP }, { "PgDn", UI_KEY_PAGEDOWN },
		{ "Left", UI_KEY_LEFT }, { "Right", UI_KEY_RIGHT },
		{ "Up", UI_KEY_UP }, { "Down", UI_KEY_DOWN },
		{ "Backspace", UI_KEY_BACKSPACE }, { "Space", ' ' },
	};
	int want = 0, k = 0;
	unsigned i;

	for (;;) {
		if (!strncmp(s, "Ctrl+", 5) && s[5])
			want |= UI_CTRL, s += 5;
		else if (!strncmp(s, "Shift+", 6) && s[6])
			want |= UI_SHIFT, s += 6;
		else if (!strncmp(s, "Alt+", 4) && s[4])
			want |= UI_ALT, s += 4;
		else
			break;
	}
	if (s[0] == 'F' && s[1] >= '0' && s[1] <= '9') {
		k = atoi(s + 1);
		k = k == 12 ? MWKEY_F12 : UI_KEY_F1 + k - 1;
	} else if (!s[1]) {
		k = s[0];
	} else {
		for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
			if (!strcmp(s, names[i].name))
				k = names[i].key;
	}
	if (k > ' ' && k < 127) {
		/* Ctrl+S comes as character 19; a plain letter means itself */
		if (want & UI_CTRL && ((k | 32) >= 'a' && (k | 32) <= 'z') &&
		    key == (k & 31))
			key = k;
		else if (!(want & UI_SHIFT))
			keys &= ~UI_SHIFT;	/* "+" is Shift and "=" */
		if ((k | 32) >= 'a' && (k | 32) <= 'z') {
			key |= 32;
			k |= 32;
		}
	}
	return key == k && keys == want;
}

static int bar_key(struct ui *win, int key, int keys)
{
	struct ui *bar = WIN(win)->bar;
	struct mbar *m;
	int i;

	if (!bar)
		return 0;
	m = M(bar);
	if (win->fn_menu)
		ui__call(win->fn_menu, win);
	for (i = 0; i < m->n; i++) {
		struct ui_item *it;

		for (it = m->t[i].items; it->label; it++)
			if (it->key && same_key(it->key, key, keys)) {
				if (!(it->flags & UI_OFF))
					ui__call(it->fn, win);
				return 1;
			}
	}
	if (key == UI_KEY_F1 + 9 && m->n) {
		open_title(bar, 0);
		step_item(1);
		return 1;
	}
	if (keys & UI_ALT)
		for (i = 0; i < m->n; i++)
			if ((m->t[i].name[0] | 32) == (key | 32)) {
				open_title(bar, i);
				step_item(1);
				return 1;
			}
	return 0;
}

static struct window *with_bar(struct ui *win)
{
	struct window *v = WIN(win->win);

	if (!v->bar) {
		v->bar = ui__part(win->win, &bar_ops, sizeof(struct mbar), ORD_BAR);
		M(v->bar)->open = -1;
		ui__menu_key = bar_key;
	}
	return v;
}

struct ui *ui_corner(struct ui *win)
{
	struct window *v = with_bar(win);

	if (!v->bar->first)
		ui__new(v->bar, &ui__row_ops, 0)->gap = 1;
	return v->bar->first;
}

void ui_menu(struct ui *win, const char *title, struct ui_item *items)
{
	struct window *v = with_bar(win);
	struct mbar *m;

	m = M(v->bar);
	m->t = realloc(m->t, (m->n + 1) * sizeof(*m->t));
	if (!m->t)
		m->t = ui__alloc((m->n + 1) * sizeof(*m->t));
	m->t[m->n].name = ui__strdup(title);
	m->t[m->n].items = items;
	m->n++;
	ui__layout(v->bar);
	ui__dirty(v->bar);
}

void ui_on_menu(struct ui *w, ui_fn fn)
{
	if (w)
		w->fn_menu = fn;
}

static void open_context(struct ui *w, int rootx, int rooty)
{
	if (w->ops->flags & F_TRAY) {		/* above the taskbar */
		rootx = 0;
		rooty = -5;
		add_window(ui_window_id(w), &rootx, &rooty);
	}
	open_menu(w->context, w, NULL, rootx, rooty, rooty);
}

void ui_context(struct ui *w, struct ui_item *items)
{
	if (!w)
		return;
	w->context = items;
	ui__context = open_context;
}

void ui_popup(struct ui *w, struct ui_item *items)
{
	GR_SCREEN_INFO si;

	GrGetScreenInfo(&si);
	open_menu(items, w, NULL, si.xpos, si.ypos, si.ypos);
}

void ui_drop(struct ui *w, struct ui_item *items)
{
	int x, y;

	on_screen(w, &x, &y);
	open_menu(items, w, NULL, x, y + w->size[Y], y);
}

static void edit(struct ui *win, int what)
{
	struct ui *f = WIN(win->win)->focus;

	if (f && f->ops->edit)
		f->ops->edit(f, what);
}

void ui_cut(struct ui *win)		{ edit(win, EDIT_CUT); }
void ui_copy(struct ui *win)		{ edit(win, EDIT_COPY); }
void ui_paste(struct ui *win)		{ edit(win, EDIT_PASTE); }
void ui_select_all(struct ui *win)	{ edit(win, EDIT_ALL); }
void ui_undo(struct ui *win)		{ edit(win, EDIT_UNDO); }
void ui_redo(struct ui *win)		{ edit(win, EDIT_REDO); }

/* ---- a choice: a box with an arrow that opens a list ---- */

#define ROW_H	16
#define ROWS	10		/* in sight at once */

struct choice {
	char **row;
	int n, cap;
};
#define C(w)	((struct choice *)(w)->more)

static struct {
	GR_WINDOW_ID wid;
	struct ui *w;
	int sel, top, wide, high, rows;
	struct bar bar;
} list;

static void choice_measure(struct ui *w)
{
	int i, tw;

	w->want[X] = 60;
	for (i = 0; i < C(w)->n; i++) {
		tw = ui__tw(w->font, C(w)->row[i], -1) + 32;
		if (tw > w->want[X])
			w->want[X] = tw;
	}
	w->want[Y] = w->least[Y] = 21;
	w->least[X] = w->want[X] < 60 ? w->want[X] : 60;
}

static void choice_draw(struct ui *w)
{
	GR_WINDOW_ID wid = WIN(w->win)->wid;
	int x = w->at[X], y = w->at[Y], wd = w->size[X], ht = w->size[Y];
	int fh = ui__font_h(w->font), focus = ui__has_focus(w), on = ui__usable(w);
	const char *s = w->value >= 0 && w->value < C(w)->n ? C(w)->row[w->value] : "";
	GR_COLOR paper = !on ? C_FACE : focus ? C_SEL : C_WHITE;

	ui__sink(wid, x, y, wd, ht);
	ui__box(wid, x + 2, y + 2, wd - 20, ht - 4, on ? C_WHITE : C_FACE, on ? C_WHITE : C_FACE);
	ui__fill(wid, paper, x + 3, y + 3, wd - 22, ht - 6);
	ui__text(wid, !on ? C_DKGRAY : focus ? C_SELTEXT : C_BLACK, x + 6,
		 y + (ht - fh) / 2, s, ui__fit(w->font, s, strlen(s), wd - 28));
	x += wd - 18;
	ui__raise(wid, x, y + 2, 16, ht - 4, 0);
	ui__fill(wid, C_FACE, x + 2, y + 4, 12, ht - 8);
	ui__arrow(wid, on ? C_BLACK : C_DKGRAY, x + 7, y + ht / 2, 1);
}

static void row_draw(int i)
{
	int y = 1 + (i - list.top) * ROW_H, sel = i == list.sel;
	int wd = list.wide - 2 - (list.bar.len ? BAR_W : 0);
	const char *s;

	if (i < list.top || i >= list.top + list.rows)
		return;
	s = C(list.w)->row[i];
	ui__use_font(list.w->font);
	ui__fill(list.wid, sel ? C_SEL : C_WHITE, 1, y, wd, ROW_H);
	ui__text(list.wid, sel ? C_SELTEXT : C_BLACK, 5,
		 y + (ROW_H - ui__font_h(list.w->font)) / 2, s,
		 ui__fit(list.w->font, s, strlen(s), wd - 6));
}

static void rows_draw(void)
{
	int i;

	for (i = list.top; i < list.top + list.rows; i++)
		row_draw(i);
	if (list.bar.len) {
		list.bar.pos = list.top;
		ui__bar_draw(list.wid, &list.bar, 1);
	}
}

static void close_list(void)
{
	if (!list.wid)
		return;
	GrDestroyWindow(list.wid);
	list.wid = 0;
	ui__popup_event = NULL;
	ui__popup_close = NULL;
	uncatch();
}

static void pick(int i)
{
	struct ui *w = list.w;

	close_list();
	if (i < 0 || i >= C(w)->n || i == w->value)
		return;
	w->value = i;
	ui__dirty(w);
	ui__change(w);
}

static void list_to(int i)
{
	int old = list.sel, top = list.top;

	if (i >= C(list.w)->n)
		i = C(list.w)->n - 1;
	if (i < 0)
		i = 0;
	list.sel = i;
	if (i < list.top)
		list.top = i;
	if (i >= list.top + list.rows)
		list.top = i - list.rows + 1;
	if (list.top != top) {
		rows_draw();
	} else if (old != i) {
		row_draw(old);
		row_draw(i);
	}
}

static int list_event(GR_EVENT *ev)
{
	int mine = ev->general.wid == list.wid, i;

	switch (ev->type) {
	case GR_EVENT_TYPE_EXPOSURE:
		if (!mine)
			return 0;
		ui__box(list.wid, 0, 0, list.wide, list.high, C_BLACK, C_BLACK);
		if (list.bar.len)
			ui__bar_draw(list.wid, &list.bar, 0);
		rows_draw();
		return 1;
	case GR_EVENT_TYPE_KEY_DOWN:
		switch (ev->keystroke.ch) {
		case UI_KEY_UP:		list_to(list.sel - 1); break;
		case UI_KEY_DOWN:	list_to(list.sel + 1); break;
		case UI_KEY_PAGEUP:	list_to(list.sel - list.rows); break;
		case UI_KEY_PAGEDOWN:	list_to(list.sel + list.rows); break;
		case UI_KEY_HOME:	list_to(0); break;
		case UI_KEY_END:	list_to(C(list.w)->n - 1); break;
		case UI_KEY_ENTER:
		case ' ':		pick(list.sel); break;
		case UI_KEY_ESC:
		case UI_KEY_TAB:	close_list(); break;
		default:
			for (i = 1; i <= C(list.w)->n; i++) {
				int k = (list.sel + i) % C(list.w)->n;

				if ((C(list.w)->row[k][0] | 32) == (ev->keystroke.ch | 32)) {
					list_to(k);
					break;
				}
			}
		}
		return 1;
	case GR_EVENT_TYPE_BUTTON_DOWN:
		if (!mine) {
			close_list();
			return 1;
		}
		if (ev->button.changebuttons & (GR_BUTTON_SCROLLUP | GR_BUTTON_SCROLLDN)) {
			int most = C(list.w)->n - list.rows, top = list.top;

			list.top += ev->button.changebuttons & GR_BUTTON_SCROLLUP ? -3 : 3;
			list.top = list.top > most ? most : list.top;
			list.top = list.top < 0 ? 0 : list.top;
			if (list.top != top)
				rows_draw();
			return 1;
		}
		list.bar.drag = -1;
		if (list.bar.len && ui__bar_hit(&list.bar, ev->button.x, ev->button.y)) {
			list.bar.pos = list.top;
			if (ui__bar_press(&list.bar, ev->button.x, ev->button.y)) {
				list.top = list.bar.pos;
				rows_draw();
			}
		}
		return 1;
	case GR_EVENT_TYPE_BUTTON_UP:
		if (!mine)
			return 0;
		if (list.bar.drag >= 0 || (list.bar.len && ev->button.x >= list.bar.x)) {
			list.bar.drag = -1;
			return 1;
		}
		if (ev->button.y >= 1 && ev->button.y < list.high - 1 &&
		    ev->button.x >= 0 && ev->button.x < list.wide)
			pick(list.top + (ev->button.y - 1) / ROW_H);
		return 1;
	case GR_EVENT_TYPE_MOUSE_MOTION:
		if (!mine)
			return 0;
		if (list.bar.drag >= 0) {
			if (ui__bar_drag(&list.bar, ev->mouse.x, ev->mouse.y)) {
				list.top = list.bar.pos;
				rows_draw();
			}
			return 1;
		}
		i = list.top + (ev->mouse.y - 1) / ROW_H;
		if (ev->mouse.y >= 1 && i < list.top + list.rows &&
		    !(list.bar.len && ev->mouse.x >= list.bar.x))
			list_to(i);
		return 1;
	case GR_EVENT_TYPE_FOCUS_OUT:
	case GR_EVENT_TYPE_CLOSE_REQ:
		close_list();
		return 0;
	}
	return 0;
}

static void choice_open(struct ui *w)
{
	int x, y, i, tw;

	if (!C(w)->n)
		return;
	if (ui__popup_close)
		ui__popup_close();
	list.w = w;
	list.rows = C(w)->n < ROWS ? C(w)->n : ROWS;
	list.sel = w->value < 0 ? 0 : w->value;
	list.top = list.sel - list.rows / 2;
	if (list.top > C(w)->n - list.rows)
		list.top = C(w)->n - list.rows;
	if (list.top < 0)
		list.top = 0;
	list.wide = w->size[X];
	for (i = 0; i < C(w)->n; i++) {
		tw = ui__tw(w->font, C(w)->row[i], -1) + 12 + (C(w)->n > ROWS ? BAR_W : 0);
		if (tw > list.wide)
			list.wide = tw;
	}
	if (list.wide > SCR_W)
		list.wide = SCR_W;
	list.high = list.rows * ROW_H + 2;
	memset(&list.bar, 0, sizeof(list.bar));
	list.bar.drag = -1;
	if (C(w)->n > ROWS) {
		list.bar.dir = Y;
		list.bar.x = list.wide - 1 - BAR_W;
		list.bar.y = 1;
		list.bar.len = list.high - 2;
		list.bar.all = C(w)->n;
		list.bar.page = list.rows;
		list.bar.pos = list.top;
		list.bar.step = 1;
	}
	on_screen(w, &x, &y);
	if (x + list.wide > SCR_W)
		x = SCR_W - list.wide;
	y = y + w->size[Y] + list.high > 480 ? y - list.high : y + w->size[Y];
	list.wid = ui__popup(x < 0 ? 0 : x, y < 0 ? 0 : y, list.wide, list.high, 1);
	ui__popup_event = list_event;
	ui__popup_close = close_list;
}

static void choice_press(struct ui *w, const struct ui_mouse *m)
{
	(void)m;
	choice_open(w);
}

static void choice_to(struct ui *w, int i)
{
	if (i < 0 || i >= C(w)->n || i == w->value)
		return;
	w->value = i;
	ui__dirty(w);
	ui__change(w);
}

static int choice_key(struct ui *w, int key, int keys)
{
	int i, k;

	(void)keys;
	switch (key) {
	case UI_KEY_UP:
	case UI_KEY_LEFT:
		choice_to(w, w->value - 1);
		return 1;
	case UI_KEY_DOWN:
	case UI_KEY_RIGHT:
		choice_to(w, w->value + 1);
		return 1;
	case ' ':
		choice_open(w);
		return 1;
	}
	if (key > ' ' && key < 127 && C(w)->n)
		for (i = 1; i <= C(w)->n; i++) {
			k = (w->value + i + C(w)->n) % C(w)->n;
			if ((C(w)->row[k][0] | 32) == (key | 32)) {
				choice_to(w, k);
				return 1;
			}
		}
	return 0;
}

static void choice_wheel(struct ui *w, int d)
{
	if (ui__has_focus(w))
		choice_to(w, w->value + d);
}

static const char *choice_text(struct ui *w)
{
	return w->value >= 0 && w->value < C(w)->n ? C(w)->row[w->value] : "";
}

/* the row with this text */
static void choice_set_text(struct ui *w, const char *s)
{
	int i;

	for (i = 0; i < C(w)->n; i++)
		if (!strcmp(C(w)->row[i], s)) {
			ui_set_value(w, i);
			return;
		}
}

static void choice_row(struct ui *w, int at, const char *s, int insert)
{
	struct choice *c = C(w);

	if (!s && at < 0) {
		while (c->n)
			free(c->row[--c->n]);
		w->value = 0;
	} else if (!s) {
		free(c->row[at]);
		memmove(c->row + at, c->row + at + 1, (--c->n - at) * sizeof(*c->row));
		if (w->value > at || w->value >= c->n)
			w->value--;
	} else if (!insert) {
		free(c->row[at]);
		c->row[at] = ui__strdup(s);
	} else {
		if (c->n == c->cap) {
			char **t = ui__alloc((c->cap = c->cap * 2 + 8) * sizeof(*t));

			if (c->n)
				memcpy(t, c->row, c->n * sizeof(*t));
			free(c->row);
			c->row = t;
		}
		if (at < 0)
			at = c->n;
		memmove(c->row + at + 1, c->row + at, (c->n++ - at) * sizeof(*c->row));
		c->row[at] = ui__strdup(s);
	}
	ui__layout(w);
	ui__dirty(w);
}

static int choice_count(struct ui *w)
{
	return C(w)->n;
}

static const char *choice_row_text(struct ui *w, int at)
{
	return C(w)->row[at];
}

static void choice_free(struct ui *w)
{
	while (C(w)->n)
		free(C(w)->row[--C(w)->n]);
	free(C(w)->row);
}

static const struct ops choice_ops = {
	.name = "a drop-down list",
	.flags = F_KEYS, .measure = choice_measure, .draw = choice_draw,
	.press = choice_press, .key = choice_key, .wheel = choice_wheel,
	.text = choice_text, .set_text = choice_set_text, .row = choice_row,
	.count = choice_count, .row_text = choice_row_text, .free = choice_free,
};

struct ui *ui_choice(struct ui *in, const char *choices, int now, ui_fn changed)
{
	struct ui *w = ui__new(in, &choice_ops, sizeof(struct choice));
	char *s = ui__strdup(choices ? choices : ""), *p = s, *e;

	while (p && *p) {
		e = strchr(p, '|');
		if (e)
			*e++ = 0;
		choice_row(w, -1, p, 1);
		p = e;
	}
	free(s);
	w->value = now;
	w->fn = changed;
	return w;
}

/* ---- tips ---- */

#define TIP_MS	600

static struct {
	GR_WINDOW_ID wid;
	struct ui *w;		/* the pointer rests on it */
	int x, y, wide;
	int done;		/* it was there already, or a click came */
} tip;

static int tip_event(GR_EVENT *ev)
{
	if (ev->general.wid != tip.wid || !tip.wid)
		return 0;
	if (ev->type == GR_EVENT_TYPE_EXPOSURE) {
		int h = ui__font_h(0) + 6;

		ui__use_font(0);
		ui__box(tip.wid, 0, 0, tip.wide, h, C_BLACK, C_BLACK);
		ui__fill(tip.wid, GR_RGB(255, 255, 255), 1, 1, tip.wide - 2, h - 2);
		ui__text(tip.wid, C_BLACK, 5, 3, tip.w->tip, -1);
	}
	return 1;
}

static void close_tip(void)
{
	if (!tip.wid)
		return;
	GrDestroyWindow(tip.wid);
	tip.wid = 0;
	ui__popup_event = NULL;
}

static void open_tip(struct ui *w)
{
	int h = ui__font_h(0) + 6, x, y;

	if (w != tip.w || tip.wid || ui__popup_event || !ui__shown(w))
		return;
	tip.wide = ui__tw(0, w->tip, -1) + 10;
	x = tip.x + tip.wide > SCR_W ? SCR_W - tip.wide : tip.x;
	y = tip.y + 18 + h > 480 ? tip.y - h - 6 : tip.y + 18;
	tip.wid = ui__popup(x, y, tip.wide, h, 0);
	ui__popup_event = tip_event;
	tip.done = 1;
}

/* the pointer is over w, or over nothing that has a tip; NULL also after a
 * click or a key */
static void tip_over(struct ui *w, int rootx, int rooty)
{
	if (w == tip.w && w && tip.done)
		return;
	if (w != tip.w) {
		close_tip();
		if (tip.w)
			ui_stop(open_tip, tip.w);
		tip.w = w;
		tip.done = 0;
	}
	if (!w || ui__popup_event)
		return;
	tip.x = rootx;
	tip.y = rooty;
	ui_after(TIP_MS, open_tip, w);
}

void ui_tip(struct ui *w, const char *text)
{
	if (!w)
		return;
	if (tip.w == w)
		tip_over(NULL, 0, 0);
	free(w->tip);
	w->tip = text ? ui__strdup(text) : NULL;
	ui__tip = tip_over;
	ui__has_tips(w);
}
