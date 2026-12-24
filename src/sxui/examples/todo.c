/*
 * todo.c - the To-Do List: things to do, with a check mark for those that
 * are done. An example of a whole small program with sxui: a menu bar, a
 * tool bar, a list, a dialog of its own, a file and a setting.
 *
 * The list is kept in ~/.todo.txt, one thing a line: "x" (done) or "-", the
 * importance (0 high, 1 normal, 2 low), then the text.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sxui.h>

#define MAX	500

struct task {
	char done, level;
	char text[100];
};
static struct task tasks[MAX];
static int count;

static int seen[MAX];		/* the tasks that the list shows */
static int nseen;
static int hide_done;		/* a setting: leave out what is done */

static struct ui *win, *list, *status;

static const char *const levels[] = { "High", "Normal", "Low" };

static const char icon[] =
	"................"
	"....kkkkkk......"
	".kkkkllllkkkkk.."
	".kwwwkkkkwwwwk.."
	".kwwwwwwwwwwwk.."
	".kwwwgwwwwwwwk.."
	".kgwgwwkkkkkwk.."
	".kwgwwwwwwwwwk.."
	".kwwwgwwwwwwwk.."
	".kgwgwwkkkkkwk.."
	".kwgwwwwwwwwwk.."
	".kwwwwwwwwwwwk.."
	".kdddwwkkkkkwk.."
	".kdddwwwwwwwwk.."
	".kwwwwwwwwwwwk.."
	".kkkkkkkkkkkkk..";

/* before each row: a box, with a check mark when it is done */
static const char art_open[] =
	"................"
	"................"
	"..ddddddddddd..."
	"..dkkkkkkkkkw..."
	"..dkwwwwwwwlw..."
	"..dkwwwwwwwlw..."
	"..dkwwwwwwwlw..."
	"..dkwwwwwwwlw..."
	"..dkwwwwwwwlw..."
	"..dkwwwwwwwlw..."
	"..dkwwwwwwwlw..."
	"..dklllllllww..."
	"..dwwwwwwwwww..."
	"................"
	"................"
	"................";
static const char art_done[] =
	"................"
	"................"
	"..ddddddddddd..."
	"..dkkkkkkkkkw..."
	"..dkwwwwwwklw..."
	"..dkwwwwwkklw..."
	"..dkkwwwkkklw..."
	"..dkkkwkkkwlw..."
	"..dkkkkkkwwlw..."
	"..dkwkkkwwwlw..."
	"..dkwwkwwwwlw..."
	"..dklllllllww..."
	"..dwwwwwwwwww..."
	"................"
	"................"
	"................";

/* ---- the file ---- */

static const char *path(void)
{
	static char p[300];

	if (!p[0])
		snprintf(p, sizeof(p), "%s/.todo.txt", getenv("HOME") ? getenv("HOME") : "");
	return p;
}

static void load(void)
{
	FILE *f = fopen(path(), "r");
	char line[sizeof(tasks[0].text) + 4];

	while (f && count < MAX && fgets(line, sizeof(line), f)) {
		struct task *t = &tasks[count];

		line[strcspn(line, "\n")] = 0;
		if (strlen(line) < 5)
			continue;
		t->done = line[0] == 'x';
		t->level = line[2] >= '0' && line[2] <= '2' ? line[2] - '0' : 1;
		snprintf(t->text, sizeof(t->text), "%s", line + 4);
		count++;
	}
	if (f)
		fclose(f);
}

static void save(void)
{
	FILE *f = fopen(path(), "w");
	int i, bad = !f;

	for (i = 0; f && i < count; i++)
		fprintf(f, "%c %d %s\n", tasks[i].done ? 'x' : '-', tasks[i].level,
			tasks[i].text);
	if (f)
		bad = fclose(f);
	if (bad)
		ui_message(win, "To-Do List", "The list can't be saved. Is the card full?");
}

/* ---- the list ---- */

/* the task that is selected, or NULL */
static struct task *selected(void)
{
	int row = ui_value(list);

	return row >= 0 && row < nseen ? &tasks[seen[row]] : NULL;
}

/* fill the list again; the task at "at" is the selected one */
static void show(int at)
{
	int i, left = 0, row = -1;

	nseen = 0;
	for (i = 0; i < count; i++) {
		if (!tasks[i].done)
			left++;
		if (tasks[i].done && hide_done)
			continue;
		if (i <= at)
			row = nseen;
		seen[nseen++] = i;
	}
	ui_clear(list);
	for (i = 0; i < nseen; i++) {
		char s[sizeof(tasks[0].text) + 10];

		snprintf(s, sizeof(s), "%s\t%s", tasks[seen[i]].text,
			 levels[(int)tasks[seen[i]].level]);
		ui_add(list, s);
	}
	ui_set_value(list, row);
	if (!count)
		ui_set_text(status, "Nothing to do. Add something with Add.");
	else
		ui_textf(status, "%d to do, %d done", left, count - left);
}

static const char *row_art(struct ui *w, int row)
{
	(void)w;
	return row < nseen && tasks[seen[row]].done ? art_done : art_open;
}

/* ---- what the buttons and the menus do ---- */

/* the dialog for a new task and for changing one; 1: OK */
static int ask(const char *title, struct task *t)
{
	struct ui *d = ui_dialog(win, title), *grid = ui_grid(d, 2), *text, *level;
	int ok;

	ui_label(grid, "What:");
	text = ui_field(grid, t->text, sizeof(t->text) - 1, NULL);
	ui_width(text, 260);
	ui_label(grid, "Importance:");
	level = ui_choice(grid, "High|Normal|Low", t->level, NULL);
	ui_ok_cancel(d);
	ok = ui_answer(d) && ui_text(text)[0];
	if (ok) {
		snprintf(t->text, sizeof(t->text), "%s", ui_text(text));
		t->level = ui_value(level);
	}
	ui_close(d);
	return ok;
}

static void add(struct ui *w)
{
	struct task t = { 0, 1, "" };

	(void)w;
	if (count == MAX) {
		ui_message(win, "To-Do List", "The list is full. Remove something first.");
		return;
	}
	if (!ask("Add a Task", &t))
		return;
	tasks[count++] = t;
	save();
	show(count - 1);
}

static void change(struct ui *w)
{
	struct task *t = selected();

	(void)w;
	if (t && ask("Change the Task", t)) {
		save();
		show(t - tasks);
	}
}

static void done(struct ui *w)
{
	struct task *t = selected();

	(void)w;
	if (!t)
		return;
	t->done = !t->done;
	save();
	show(t - tasks);
}

static void drop(struct ui *w)
{
	struct task *t = selected();
	int i = t - tasks;

	(void)w;
	if (!t)
		return;
	if (!t->done && ui_ask(win, "To-Do List", "This isn't done yet. Remove it?",
			       "Remove|Cancel") != 1)
		return;
	memmove(t, t + 1, (--count - i) * sizeof(*t));
	save();
	show(i < count ? i : count - 1);
}

/* past the next task in sight */
static void move(int by)
{
	int row = ui_value(list), a, b;
	struct task t;

	if (!selected() || row + by < 0 || row + by >= nseen)
		return;
	a = seen[row];
	b = seen[row + by];
	t = tasks[a];
	tasks[a] = tasks[b];
	tasks[b] = t;
	save();
	show(b);
}

static void up(struct ui *w)	{ (void)w; move(-1); }
static void down(struct ui *w)	{ (void)w; move(1); }

static void hide(struct ui *w)
{
	struct task *t = selected();

	(void)w;
	hide_done = !hide_done;
	ui_set_setting_int("hide", hide_done);
	show(t ? t - tasks : 0);
}

static void about(struct ui *w)
{
	(void)w;
	ui_message(win, "About To-Do List",
		   "Things to do, kept in the file .todo.txt in your home "
		   "folder.\n\nAn example program of the sxui library.");
}

static struct ui_item file_menu[] = {
	{ "Exit", "Ctrl+Q", ui_exit },
	UI_END
};
static struct ui_item task_menu[] = {
	{ "Add...", "Ctrl+N", add },
	{ "Change...", "F2", change },
	{ "Done", "Ctrl+D", done },
	{ "Remove", "Del", drop },
	UI_LINE,
	{ "Move Up", "Ctrl+Up", up },
	{ "Move Down", "Ctrl+Down", down },
	UI_END
};
static struct ui_item view_menu[] = {
	{ "Hide What Is Done", "Ctrl+H", hide },
	UI_END
};
static struct ui_item help_menu[] = {
	{ "About To-Do List", "F1", about },
	UI_END
};

/* before a menu opens: what can be chosen now */
static void set_menus(struct ui *w)
{
	struct task *t = selected();
	int i, off = t ? 0 : UI_OFF;

	(void)w;
	for (i = 1; task_menu[i].label; i++)
		task_menu[i].flags = off;
	if (t && t->done)
		task_menu[2].flags = UI_TICK;
	view_menu[0].flags = hide_done ? UI_TICK : 0;
}

int main(void)
{
	struct ui *bar;

	ui_app("todo", icon);
	hide_done = ui_setting_int("hide", 0);
	load();

	win = ui_window("To-Do List");
	ui_menu(win, "File", file_menu);
	ui_menu(win, "Task", task_menu);
	ui_menu(win, "View", view_menu);
	ui_menu(win, "Help", help_menu);
	ui_on_menu(win, set_menus);

	bar = ui_toolbar(win);
	ui_tip(ui_button(bar, "Add", add), "Add something to do");
	ui_tip(ui_button(bar, "Done", done), "Set or take away the check mark");
	ui_tip(ui_button(bar, "Remove", drop), "Take it off the list");

	list = ui_list(win, "Task:240|Importance:80", 10, NULL);
	ui_row_art(list, row_art);
	ui_on_open(list, change);
	ui_context(list, task_menu);

	status = ui_status(win, "");
	show(0);
	return ui_run();
}
