/*
 * timer.c - the Timer: counts down and rings. An example with an icon beside
 * the clock: the program goes on there when its window is closed, and the
 * icon shows how much time is left.
 */
#include <stdio.h>
#include <time.h>

#include <sxui.h>

static struct ui *win, *tray, *left, *minutes, *seconds, *start;
static long total, end;		/* in seconds; end 0: it doesn't run */

static const char icon[] =
	"......kkkk......"
	"......kRRk......"
	".......kk......."
	".....kkkkkk....."
	"...kkwwwwwwkk..."
	"..kwwwwkwwwwwk.."
	"..kwwwwkwwwwwk.."
	".kwwwwwkwwwwwwk."
	".kwwwwwkwwwwwwk."
	".kwwwwwkkkkwwwk."
	".kwwwwwwwwwwwwk."
	".kwwwwwwwwwwwwk."
	"..kwwwwwwwwwwk.."
	"..kwwwwwwwwwwk.."
	"...kkwwwwwwkk..."
	".....kkkkkk.....";

static long now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);	/* setting the clock doesn't matter */
	return t.tv_sec;
}

static long to_go(void)
{
	return end > now() ? end - now() : 0;
}

/* the tray icon: a round dial, blue as far as there is time left */
static void draw_tray(struct ui *c, int x, int y, int w, int h)
{
	/* the 12 places of the hours round the middle, from the top */
	static const signed char px[] = { 0, 2, 4, 5, 4, 2, 0, -3, -5, -6, -5, -3 };
	static const signed char py[] = { -6, -5, -3, 0, 2, 4, 5, 4, 2, 0, -3, -5 };
	int i, lit = end ? (to_go() * 12 + total - 1) / total : 12;

	ui_fill(c, UI_FACE, x, y, w, h);
	for (i = 0; i < 12; i++)
		ui_fill(c, i >= lit ? UI_WHITE : end ? UI_BLUE : UI_GREY,
			7 + px[i], 7 + py[i], 3, 3);
}

static void show(void)
{
	static long shown = -1;
	static int lit;
	long t = end ? to_go() : ui_value(minutes) * 60L + ui_value(seconds);
	int l = end ? (t * 12 + total - 1) / total : -1;

	if (t != shown)
		ui_textf(left, "%ld:%02ld", t / 60, t % 60);
	shown = t;
	if (l != lit)
		ui_redraw(tray);
	lit = l;
}

static void tick(struct ui *w)
{
	(void)w;
	show();
	if (!end || to_go())
		return;
	end = 0;
	ui_stop(tick, NULL);
	ui_set_text(start, "Start");
	show();
	ui_sound("question");
	ui_message(NULL, "Timer", "The time is up.");
}

static void start_stop(struct ui *w)
{
	(void)w;
	total = ui_value(minutes) * 60L + ui_value(seconds);
	if (end) {
		end = 0;
		ui_stop(tick, NULL);
	} else if (total) {
		end = now() + total;
		ui_every(250, tick, NULL);
		ui_set_setting_int("minutes", ui_value(minutes));
		ui_set_setting_int("seconds", ui_value(seconds));
	}
	ui_set_text(start, end ? "Stop" : "Start");
	show();
}

static void changed(struct ui *w)
{
	(void)w;
	show();
}

static void open_window(struct ui *w)
{
	(void)w;
	ui_show(win, 1);
}

/* the window is only hidden while the icon is there and it counts */
static int closing(struct ui *w)
{
	if (!tray || !end)
		ui_quit(0);
	else
		ui_show(w, 0);
	return 0;
}

static struct ui_item tray_menu[] = {
	{ "Open", 0, open_window },
	{ "Start", 0, start_stop },
	UI_LINE,
	{ "Exit", 0, ui_exit },
	UI_END
};

/* before the menu opens */
static void set_menu(struct ui *w)
{
	(void)w;
	tray_menu[1].label = end ? "Stop" : "Start";
}

int main(void)
{
	struct ui *row;

	ui_app("timer", icon);
	win = ui_window("Timer");
	ui_fixed(win);
	ui_on_close(win, closing);

	row = ui_row(win);
	ui_label(row, "Minutes:");
	minutes = ui_number(row, ui_setting_int("minutes", 5), 0, 999, changed);
	ui_label(row, "Seconds:");
	seconds = ui_number(row, ui_setting_int("seconds", 0), 0, 59, changed);
	row = ui_row(win);
	left = ui_label(row, "");
	ui_font(left, UI_LARGE);
	ui_space(row);
	start = ui_button(row, "Start", start_stop);
	ui_default(start);

	/* no icon (NULL) when there is no desktop: all of this does nothing */
	tray = ui_tray(icon, "Timer", open_window);
	ui_on_draw(tray, draw_tray);
	ui_context(tray, tray_menu);
	ui_on_menu(tray, set_menu);

	show();
	return ui_run();
}
