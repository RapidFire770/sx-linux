# Writing programs for SX-Linux

A program for the desktop is a small C program that uses the library
`sxui`. You say what is in the window; the library places it, draws it and
calls your functions when something is clicked. The same library puts an
icon beside the clock and an entry in the Start menu, and remembers
settings.

- [What you need](#what-you-need)
- [A first program](#a-first-program)
- [Try it on the PC](#try-it-on-the-pc)
- [Put it on the laptop](#put-it-on-the-laptop)
- [Windows and where things go](#windows-and-where-things-go)
- [Things in a window](#things-in-a-window)
- [Lists](#lists)
- [Menus](#menus)
- [Dialogs](#dialogs)
- [Drawing](#drawing)
- [An icon beside the clock](#an-icon-beside-the-clock)
- [The Start menu](#the-start-menu)
- [Settings, sounds and the clipboard](#settings-sounds-and-the-clipboard)
- [Time, long work and other programs](#time-long-work-and-other-programs)
- [Icons](#icons)
- [A package for the Store](#a-package-for-the-store)
- [Dialogs from a shell script](#dialogs-from-a-shell-script)
- [What the laptop can do](#what-the-laptop-can-do)

Every call is listed in `include/sxui.h`, with a line about each. The
folder `examples` has three whole programs: `hello.c`, `todo.c` (a To-Do
list: menus, a list, its own dialog, a file) and `timer.c` (a Timer that
goes on beside the clock when its window is closed). The last two are in
the Store, so you can see them on the laptop first.

## What you need

A Linux PC with an Intel or AMD processor, and `gcc` and `python3`:

```sh
sudo apt install gcc python3
```

Then the kit, `sx-linux-sdk.tar.gz`, from the
[nightly release](https://github.com/RapidFire770/sx-linux/releases/tag/nightly):

```sh
tar xf sx-linux-sdk.tar.gz
export PATH=$PWD/sx-linux-sdk/bin:$PATH
```

| Command | What it does |
| --- | --- |
| `sxcc` | builds a program for the laptop |
| `sxpreview` | runs it on the PC, on the laptop's desktop, in your browser |
| `sxicon` | turns a picture into an icon |
| `mkpkg` | makes a package for the Store |

## A first program

`hello.c`:

```c
#include <sxui.h>

static struct ui *name, *greeting;

static void greet(struct ui *button)
{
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
```

```sh
sxcc -o hello hello.c
```

![The Hello window](images/hello.png)

`ui_window` makes the window. Each thing is made *in* something, here the
window, and goes under the one before it. `ui_run` shows the window and
waits; it returns when the window is closed. `greet` is called when the
button is pressed, with the button as its argument. `ui_default` makes
Enter press the button.

## Try it on the PC

```sh
sxpreview hello
```

opens the desktop in your browser with the program in it: the same display
server and desktop as on the laptop, at 640 x 480 and with its 16 colours.
What the program prints with `printf` comes out in the terminal. After a
change, build it again and press Enter in the terminal; Ctrl+C ends the
preview.

A program that crashes says so there. To find out where, build it with
`sxcc -g` and run it in `gdb`; `sxcc -Wall` finds many mistakes before
that.

The programs' home folder in the preview is `~/.local/share/sx-preview`.
It is a fast PC: see [what the laptop can do](#what-the-laptop-can-do).

## Put it on the laptop

The program is one file with everything in it. Copy it over the network
(the laptop's address is in Settings > Network) and start it from a
Terminal:

```sh
scp -O hello josh@192.168.1.50:          # on the PC
./hello                                  # on the laptop
```

To start it from the Start menu, see [below](#the-start-menu). To give it to
everybody who uses the laptop, make
[a package](#a-package-for-the-store).

## Windows and where things go

You never say where something goes or how big it is. Things stand under one
another; `ui_row`, `ui_col` and `ui_grid` change that, and they go into one
another:

```c
struct ui *grid = ui_grid(win, 2);	/* two columns */

ui_label(grid, "Name:");
name = ui_field(grid, "", 40, NULL);
ui_label(grid, "Colour:");
colour = ui_choice(grid, "Red|Green|Blue", 0, NULL);

struct ui *row = ui_row(win);
ui_space(row);				/* what follows goes to the right */
ui_button(row, "Save", save);
ui_button(row, "Close", ui_exit);
```

The window gets the size all of it needs, and can't be made smaller than
that. When the user makes it bigger, lists, text boxes and drawings grow
with it, and fields get wider. `ui_grow(w, 1)` makes something else grow,
`ui_grow(w, 0)` stops it.

| Call | |
| --- | --- |
| `ui_row`, `ui_col`, `ui_grid(in, columns)` | side by side, under one another, a table |
| `ui_group(in, "Title")` | a frame with a title around things |
| `ui_tabs(in)`, `ui_tab(tabs, "Title")` | pages with tabs |
| `ui_toolbar(win)`, `ui_status(win, "text")` | a bar of buttons at the top, a line at the bottom |
| `ui_space(in)`, `ui_rule(in)` | takes the room that is left, a line across |
| `ui_width(w, 200)`, `ui_height(w, 80)` | at least this big |
| `ui_size(win, 400, 300)`, `ui_fixed(win)` | the window's first size, a window that can't be resized |

`ui_full(win, 1)` gives the window the whole screen, without its title and
the taskbar, and `ui_full(win, 0)` takes it back. Leave the user a way out,
such as Esc. The mouse pointer goes away there with the next key, and is back
when the mouse moves.

A program can have several windows. `ui_on_close(win, fn)` asks `fn` before
the user closes one: return 0 to keep it open ("Save the changes first?").

## Things in a window

| Call | What it is | `ui_value` | `ui_text` |
| --- | --- | --- | --- |
| `ui_label(in, "text")` | text; `ui_wrap` breaks long lines | | the text |
| `ui_button(in, "OK", fn)` | a button | | its label |
| `ui_check(in, "Sound", 1, fn)` | a check box | 0 or 1 | its label |
| `ui_toggle(in, "Bold", 0, fn)` | a button that stays pressed until the next click | 0 or 1 | its label |
| `ui_radio(in, "Small\|Large", 0, fn)` | one of several | which one, from 0 | |
| `ui_choice(in, "Red\|Blue", 0, fn)` | the same, as a drop-down list | which one | its text |
| `ui_field(in, "", 40, fn)` | a line of text, up to 40 letters | | what is typed |
| `ui_password(in, 40, fn)` | the same, shown as stars | | |
| `ui_number(in, 5, 0, 99, fn)` | a number with arrows | the number | |
| `ui_textbox(in, "", fn)` | many lines of text, with undo | | the text |
| `ui_list(in, columns, rows, fn)` | see [below](#lists) | the selected row | its text |
| `ui_progress(in)` | a progress bar | 0 to 100 | |
| `ui_scrollbar(in, 1, fn)` | a scroll bar on its own, upright or (0) sideways; `ui_range(w, all, page, step)` says how much there is | the first in sight | |
| `ui_picture(in, 32, art)` | an [icon](#icons) | | |
| `ui_canvas(in, w, h, draw)` | a place to [draw](#drawing) | | |

`fn` is called when the user changed something, and may be `NULL`.
`ui_set_value` and `ui_set_text` change it from the program (without calling
`fn`), `ui_textf` works like `printf`.

For all of them: `ui_enable(w, 0)` greys one out, `ui_show(w, 0)` takes it
out of the window, `ui_focus(w)` sends the keyboard there
(`ui_focused(win)` says where it goes now), `ui_tip(w, "text")` explains it
when the pointer rests on it, and `ui_set_data(w, p)` keeps a pointer of
yours, which `ui_data(w)` gives back.

Tab, the cursor keys, Space, cut, copy and paste work by themselves.

## Lists

```c
struct ui *list = ui_list(win, "Name:160|Size:60>|Date", 8, selected);

ui_add(list, "notes.txt\t2 KB\t24 Dec");
```

The second argument has the columns with their widths (`>` puts one to the
right, the last one takes what is left), or `NULL` for a plain list; `8` is
how many rows are in sight at first. `\t` stands between the cells.
`ui_insert`, `ui_replace`, `ui_remove` and `ui_clear` change the rows.
`selected` is called for a click on the row that is highlighted already,
too.

- `ui_on_open(list, fn)`: a double click, or Enter.
- `ui_on_heading(list, fn)`: a click on a heading, to sort.
- `ui_row_art(list, fn)`: a picture before each row, such as a check mark
  (`todo.c` does that).
- For thousands of rows, `ui_rows(list, count, cell)`: the program keeps
  them, and the list asks for the ones in sight.

## Menus

```c
static struct ui_item file_menu[] = {
	{ "Open...", "Ctrl+O", open_file },
	{ "Save", "Ctrl+S", save },
	UI_LINE,
	{ "Exit", "Ctrl+Q", ui_exit },
	UI_END
};
static struct ui_item edit_menu[] = {
	{ "Undo", "Ctrl+Z", ui_undo },
	UI_LINE,
	{ "Cut", "Ctrl+X", ui_cut },
	{ "Copy", "Ctrl+C", ui_copy },
	{ "Paste", "Ctrl+V", ui_paste },
	UI_END
};

ui_menu(win, "File", file_menu);
ui_menu(win, "Edit", edit_menu);
```

The key works whether the menu is open or not. The functions get the
window. To grey an item out or give it a check mark, set its `flags` to
`UI_OFF` or `UI_TICK`; `ui_on_menu(win, fn)` calls `fn` just before that
matters, so one function can set them all.

`ui_context(w, items)` is the menu of a right click on something, and
`ui_drop(button, items)` opens one under a button. An item's last part, after
the flags, can be a 16 x 16 [icon](#icons) that stands before its name.

`ui_corner(win)` is a place at the right end of the menu bar for a few small
buttons, such as the one that hides your tool bar: they stay in sight.

## Dialogs

These wait for the answer:

```c
ui_message(win, "Notes", "The file is saved.");

if (ui_ask(win, "Notes", "Save the changes?", "Save|Don't Save|Cancel") == 1)
	save();					/* 0: Esc */

char path[300] = "";
if (ui_open_file(win, path, sizeof(path), "txt md"))
	load(path);

char who[40] = "";
if (ui_prompt(win, "Name", "Who is it for?", who, sizeof(who)))
	...
```

`ui_save_file` and `ui_open_folder` are like `ui_open_file`. A dialog of
your own is a window you make, fill, ask and close:

```c
struct ui *d = ui_dialog(win, "Settings");
struct ui *sound = ui_check(d, "Play a sound", 1, NULL);

ui_ok_cancel(d);
if (ui_answer(d))
	play = ui_value(sound);
ui_close(d);
```

## Drawing

```c
static void draw(struct ui *c, int x, int y, int w, int h)
{
	ui_fill(c, UI_WHITE, x, y, w, h);
	ui_line(c, UI_BLUE, 0, 0, 100, 50);
	ui_print(c, UI_BLACK, 10, 60, "Hello");
}

struct ui *c = ui_canvas(win, 200, 120, draw);
```

`draw` is called when a part of the canvas has to be drawn: at first, and
after `ui_redraw(c)` or `ui_redraw_area(c, x, y, w, h)`. Draw everything
that touches that part, and nothing at other times. (A program may
move what is on the screen with `ui_copy_area`; it asks `ui_undrawn` first
which part isn't there yet.) There are `ui_frame`,
`ui_disc`, `ui_ring`, `ui_art` (an icon) and `ui_pixels` (a picture) too.

The colours are the 16 of the screen, `UI_BLACK` to `UI_WHITE`, and those
of the user's colour scheme: `UI_SELECT`, `UI_TITLE` and their text colours.

`ui_on_mouse(c, fn)` and `ui_on_key(c, fn)` tell you what the user does
there; the wheel with Ctrl comes as `UI_WHEEL`, to zoom.
`ui_extent(c, 1000, 800)` makes the drawing bigger than the canvas: scroll
bars appear, and your coordinates stay those of the whole drawing.
`ui_on_resize(c, fn)` tells you that the canvas has another size now.

## An icon beside the clock

```c
struct ui *tray = ui_tray(icon, "Timer", open_window);

ui_context(tray, tray_menu);			/* the right click's menu */
```

`open_window` is called for a click. The program goes on as long as the
icon is there, even when all its windows are closed: `ui_show(win, 0)` in
`ui_on_close` hides a window, `ui_show(win, 1)` brings it back. `ui_exit` as
a menu item ends the program.

`ui_set_art` changes the icon, `ui_on_draw` lets you draw it (16 x 16
pixels), and `ui_tip` changes its tip. `timer.c` does all of this. Without
a desktop `ui_tray` returns `NULL`, and all of these calls do nothing.

## The Start menu

Each user has their own entries, and needs no administrator for them. Put a
file with these lines in the folder `.apps` in your home folder, named
`hello.app`:

```
name=Hello
run=/home/josh/hello
category=games
```

It is in the Start menu a few seconds later. `run` is a command as you would
type it in the Terminal; with the line `term=yes` it runs in a Terminal
window. The categories are `accessories`, `development`, `games`,
`graphics`, `internet`, `office`, `sound` and `system`; without one it is
under Other. A picture goes in `hello.icon`: `sxicon -t -s 32 picture.png`
makes one. Delete the files to take the entry away.

A program can do it by itself, for the user who runs it:

```c
struct ui_entry e = { "hello", "Hello", "/home/josh/hello", "games", icon32 };

ui_start_menu(&e);
ui_start_menu_remove("hello");
```

A program from the Store is in everybody's Start menu without this.

## Settings, sounds and the clipboard

```c
ui_app("notes", icon);				/* first in main() */

wrap = ui_setting_int("wrap", 1);		/* 1: when it was never set */
ui_set_setting_int("wrap", wrap);
```

`ui_app` gives the program its short name and its icon on the taskbar. The
settings are kept in `~/.notes.conf`; `ui_setting` and `ui_set_setting` do
the same with text. Backup saves the file with the rest of the home folder.

`ui_sound("ding")` plays one of the desktop's sounds (`ding`, `question`,
`error`, `start`, `stop`) if the user has sounds switched on.
`ui_clipboard()` and `ui_set_clipboard(text)` are the clipboard; text boxes
and fields use it by themselves.

## Time, long work and other programs

- `ui_every(1000, fn, w)` calls `fn(w)` every second, `ui_after` once.
  `ui_stop(fn, w)` ends it.
- While one of your functions runs, the window can't do anything else. In a
  long piece of work call `ui_tick()` often: it keeps the window alive, and
  returns 0 when the user has closed it, so stop then.
- `ui_draw_now()` draws what you changed at once, and doesn't look at the
  mouse and the keyboard: for "Opening..." before work that can't be stopped.
- `ui_watch(fd, fn)` calls `fn(fd)` when there is something to read from a
  file: a network connection, a pipe from another program.
- `ui_start("sxview photo.jpg")` starts another program.

## Icons

An icon is text, one letter for a pixel:

```c
static const char icon[] =
	"................"
	"....kkkkkkkk...."
	"....kyyyyyyk...."
	...
```

`.` is nothing, `k` black, `w` white, `l` light grey, `d` dark grey, `R` red,
`G` lime, `B` blue, `y` yellow, `C` cyan, `M` magenta; the dark ones are `r`
maroon, `g` green, `b` navy, `o` olive, `t` teal, `m` purple. 16 x 16 is for
the taskbar, menus and the clock, 32 x 32 for the desktop and the Start
menu's files.

Paint can draw one: make a picture of 16 x 16 pixels, save it as PNG, and
`sxicon picture.png` prints the letters.

## A package for the Store

A package is a folder with these files, made into one by `mkpkg`:

```
hello/app.txt           id=hello
                        name=Hello
                        version=1.0
                        run=hello
                        category=games
                        about=Says hello
hello/bin/hello         the program
hello/lib/icon32.txt    sxicon -t -s 32 picture.png
hello/lib/icon16.txt    sxicon -t picture.png
```

```sh
mkpkg hello hello.tar
```

Names have at most 8 letters, lower case. Put `hello.tar` in the store
server's folder and it is in the Store; or copy it to the laptop and
right-click it in Files > Install Program. It goes to `/data`, for all users;
`lib` arrives as `/data/lib/hello`. A package with several programs has a line
`entry=Word Processor|sxwrite|write` for each in `app.txt`: its name, the
command, and its icon (`lib/write32.txt` and `lib/write16.txt`). Give it a higher `version` each time, or
the Store doesn't offer the update.

## Dialogs from a shell script

`sxmsg` shows the library's dialogs without a program:

```sh
sxmsg "Backup" "All done."
sxmsg -b "Yes|No" "Backup" "Start now?" && start_it
name=$(sxmsg -i "Backup" "What should it be called?") || exit
file=$(sxmsg -o -k "txt md")
```

`-b` ends with 0 for the first button, 1 for the second. `-i` asks for a
line of text, `-o` for a file to open, `-s` for a file to save, `-d` for a
folder; they print the answer, and fail when the user cancels.

## What the laptop can do

- The processor does about 3 to 5 million instructions a second, some
  thousand times less than the PC. Draw only what changed, don't work on
  every letter typed, and do long work in pieces with `ui_tick()`.
- There are 16 MB of memory for everything and no more on the card. Ask for
  what you need and check what `malloc` says.
- Whole numbers are as fast as `double`; `float` and `double` are fine for a
  few sums.
- The screen is 640 x 480, the taskbar takes 26 lines of it. The letters are
  those of Western Europe (Latin-1); text is UTF-8.
- There is no `https` library in the kit, only plain network connections.
- The C library is [musl](https://musl.libc.org). Programs for other Linux
  systems don't run on the laptop, but what only needs a terminal can often
  be built with `sxcc`.

Everything is done with the display server's own calls underneath, those of
Nano-X. `ui_window_id`, `ui_gc` and `include/nano-X.h` give you those when
the library can't do something.
