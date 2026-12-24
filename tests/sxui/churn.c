/*
 * churn.c - a window that changes itself at random with every key and click:
 * texts, sizes, rows, fonts, things that come and go, and calls on the wrong
 * kind of thing. For tests/sxui/run.sh; SEED picks another course.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sxui.h>

enum { LABEL, BOX, LIST, ROWS, PLAIN, CANVAS };		/* the first ones in w[] */
static struct ui *w[40], *place, *extra;
static int n;

static const char *word(void)
{
	static const char *const words[] = {
		"alpha", "a much longer piece of text than the others", "",
		"caf\xc3\xa9", "x", "one\ttwo\tthree",
		"first line\nsecond line\nthird",
		"Really quite long indeed, so that it has to be cut somewhere"
		"\t12345\tmore"
	};

	return words[rand() % 8];
}

static const char *cell(struct ui *l, int row, int column)
{
	static char s[40];

	(void)l;
	snprintf(s, sizeof(s), "%d/%d", row, column);
	return s;
}

static const char *art(struct ui *l, int row)
{
	static char a[256];

	(void)l;
	memset(a, row % 2 ? 'R' : 'G', sizeof(a));
	return row % 3 ? a : NULL;
}

static void draw(struct ui *c, int x, int y, int width, int height)
{
	ui_fill(c, UI_YELLOW, x, y, width, height);
	ui_disc(c, UI_RED, ui_width_of(c) / 2, ui_height_of(c) / 2, 30, 20);
	ui_print(c, UI_BLACK, 5, 5, "canvas");
}

static void churn(struct ui *from);

static void come_or_go(void)
{
	if (extra) {
		ui_close(extra);
		extra = NULL;
		return;
	}
	extra = ui_row(place);
	ui_label(extra, word());
	ui_button(extra, "x", churn);
	ui_choice(extra, "a|b", 0, NULL);
	ui_list(extra, NULL, 2, NULL);
}

static void change(struct ui *t)
{
	char b[200];

	switch (rand() % 22) {
	case 0: ui_set_text(t, word()); break;
	case 1: ui_set_value(t, rand() % 12 - 1); break;
	case 2: ui_enable(t, rand() % 3 > 0); break;
	case 3: ui_show(t, rand() % 4 > 0); break;
	case 4: ui_add(t, word()); break;
	case 5: ui_insert(t, rand() % 10 - 1, word()); break;
	case 6: ui_remove(t, rand() % 10 - 1); break;
	case 7: ui_replace(t, rand() % 10, word()); break;
	case 8: if (rand() % 5 == 0) ui_clear(t); break;
	case 9: ui_append(t, word()); break;
	case 10: ui_font(t, rand() % 4); break;
	case 11: ui_readonly(t, rand() % 3 == 0); break;
	case 12: ui_focus(t); break;
	case 13:
		snprintf(b, sizeof(b), "%s %d\n", word(), rand());
		ui_append(t, b);
		break;
	case 14: ui_redraw(t); break;
	case 15: ui_rows(w[ROWS], rand() % 40, cell); break;
	case 16: ui_extent(w[CANVAS], rand() % 500, rand() % 500); break;
	case 17: ui_scroll_to(w[CANVAS], rand() % 500, rand() % 500); break;
	case 18: come_or_go(); break;
	case 19: ui_row_art(w[LIST], rand() % 2 ? art : NULL); break;
	case 20: if (rand() % 4 == 0) ui_width(t, rand() % 200 + 20); break;
	case 21: if (rand() % 4 == 0) ui_height(t, rand() % 100 + 10); break;
	}
}

static void churn(struct ui *from)
{
	int i;

	(void)from;
	for (i = 0; i < 4; i++)
		change(w[rand() % n]);
}

static int key(struct ui *t, int k, int keys)
{
	(void)k;
	(void)keys;
	churn(t);
	return 1;
}

static void dialog(struct ui *t)
{
	struct ui *d = ui_dialog(ui_window_of(t), "Second");

	ui_label(d, word());
	w[n - 1] = ui_field(d, "in the dialog", 30, NULL);
	ui_ok_cancel(d);
	ui_answer(d);
	w[n - 1] = w[LABEL];
	ui_close(d);
}

static struct ui_item menu[] = {
	{ "Churn", "F2", churn },
	UI_LINE,
	{ "Churn more", 0, churn, UI_TICK },
	UI_END
};

int main(void)
{
	struct ui *win, *r, *g;
	int i;

	srand(getenv("SEED") ? atoi(getenv("SEED")) : 1);
	ui_app("churn", NULL);
	win = ui_window("Churn");
	ui_on_key(win, key);
	ui_menu(win, "Churn", menu);
	ui_menu(win, "More", menu);
	r = ui_toolbar(win);
	for (i = 0; i < 4; i++)
		ui_button(r, "Churn", churn);
	ui_button(r, "Dialog", dialog);

	w[n++] = ui_label(win, "A label");
	r = ui_row(win);
	w[n++] = ui_textbox(r, "Some text\nand more", churn);
	w[n++] = ui_list(r, "One:50|Two>:40|Three", 5, churn);
	ui_context(w[LIST], menu);
	r = ui_row(win);
	w[n++] = ui_list(r, "One:50|Two:40>|Three", 4, NULL);
	w[n++] = ui_list(r, NULL, 4, NULL);
	w[n++] = ui_canvas(r, 80, 60, draw);

	r = ui_row(win);
	g = ui_grid(r, 2);
	ui_label(g, "f");
	w[n++] = ui_field(g, "field", 60, churn);
	ui_label(g, "n");
	w[n++] = ui_number(g, 5, -5, 50, NULL);
	ui_label(g, "c");
	w[n++] = ui_choice(g, "one|two|three and a half", 0, NULL);
	w[n++] = ui_label(g, "lab");
	w[n++] = ui_password(g, 10, NULL);
	w[n++] = g = ui_group(r, "Group");
	w[n++] = ui_check(g, "check", 0, NULL);
	w[n++] = ui_radio(g, "a|b|c", 0, NULL);
	w[n++] = ui_progress(g);
	w[n++] = ui_button(r, "Button", NULL);
	w[n++] = ui_scrollbar(r, 1, churn);
	ui_range(w[n - 1], 100, 10, 1);
	w[n++] = r;
	place = ui_col(win);
	w[n++] = ui_status(win, "status");
	w[n++] = w[LABEL];		/* dialog() puts its field here */
	return ui_run();
}
