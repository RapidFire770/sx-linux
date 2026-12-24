/*
 * hello.c - the smallest useful window: a field, a button, a label.
 */
#include <sxui.h>

static struct ui *name, *greeting;

static void greet(struct ui *button)
{
	(void)button;
	ui_textf(greeting, "Hello, %s!", ui_text(name));
}

int main(void)
{
	struct ui *win = ui_window("Hello");

	ui_label(win, "What is your name?");
	name = ui_field(win, "", 40, NULL);
	ui_default(ui_button(win, "Say hello", greet));
	greeting = ui_label(win, "");
	return ui_run();
}
