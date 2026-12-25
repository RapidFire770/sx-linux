# SX-Linux

SX-Linux turns the **Book386**, a small 386SX laptop with 16 MB of RAM,
into a computer with a Windows 95 style desktop, its own programs, and a
connection to your home network. It starts from the CF card by itself and
needs no DOS.

![The SX-Linux desktop, with Files and a Terminal open](docs/images/desktop.png)

What you get:

- **A real desktop**: icons, a taskbar, a Start menu, and windows you can
  drag, resize and snap to half of the screen.
- **Everyday programs**: Files, Terminal, Text Editor, Image Viewer, Paint,
  PDF Reader, System Monitor, Calculator, Settings, Minesweeper, Tetris,
  and a Music Player for the laptop's FM sound chip.
- **A Word Processor, a Spreadsheet and Presentations** that open and save
  LibreOffice, Word, Excel and PowerPoint files.
- **Your network**: ssh, telnet and FTP into the laptop, and printing,
  scanning and backups through a PC.
- **USB sticks**, user accounts with passwords, and updates from the
  built-in Store.

## Contents

- [Install it on a card](#install-it-on-a-card)
- [The first start](#the-first-start)
- [The desktop](#the-desktop)
- [Programs](#programs)
- [Settings](#settings)
- [Connect it to a PC](#connect-it-to-a-pc): the Store, Backup, Print and
  Scan
- [Update the system](#update-the-system)
- [User accounts](#user-accounts)
- [Useful commands](#useful-commands)
- [If something goes wrong](#if-something-goes-wrong)
- [Write your own programs](#write-your-own-programs)
- [Build it yourself](#build-it-yourself)

## Install it on a card

You need a CF card, a card reader, and a PC with Linux. **Writing the card
erases everything on it.**

1. Get this repository:

   ```sh
   git clone https://github.com/RapidFire770/sx-linux
   cd sx-linux
   ```

2. Put the card in the reader and run:

   ```sh
   tools/flash-card.sh
   ```

   It downloads the
   [newest image](https://github.com/RapidFire770/sx-linux/releases/tag/nightly),
   lists the cards it finds (never the PC's own disk), and asks you to type
   the card's name before it writes. Then it checks the card, adds a
   `/data` partition for your files on the rest of it, and ejects it. It
   asks for your PC's password (sudo) when it writes.

3. In the laptop's BIOS, set **Pri Master LBA Mode** to **Off**.

4. Put the card in the laptop and switch it on.

Options for the script:

| Command | What it does |
| --- | --- |
| `tools/flash-card.sh my.img.gz` | Writes an image you already have. |
| `tools/flash-card.sh --device /dev/sdX` | Uses this card instead of asking which one. |
| `tools/flash-card.sh --no-data` | Leaves out the `/data` partition. |

Without the script, `gunzip -c sx-linux.img.gz | sudo dd of=/dev/sdX bs=1M
conv=fsync` writes the system without `/data`. Check the card's name twice,
because `dd` overwrites whatever disk you give it.

`/data` is a Linux partition (ext4). A Linux PC can read it. Windows and Mac
need extra software for that, so use FTP, `scp` or a USB stick there.

## The first start

At the `boot:` prompt press Enter, or wait two seconds. The first time, a
**Set Up** window asks for:

- a password for root, the administrator, and
- your own account: your full name, a user name (small letters and digits)
  and a password.

After that, every start shows the **Sign In** window. Type your password and
press Enter. Checking it takes about 3 seconds.

With a network cable in, the laptop gets its address from your router and
sets its clock from the internet. Pick your time zone in Settings > Date &
Time.

## The desktop

**Start menu.** Click Start, or press Ctrl+Esc and use the arrows and Enter.
Right-click a program in it to open it or to add it to the desktop. Run...
starts a program by name. You can also add
[entries of your own](docs/Programming.md#the-start-menu), which only you see.

**Icons.** Double-click an icon to open it and drag it to move it. To select
several, drag a box over them or Ctrl+click them. Then drag them together, or
press Delete to take them off the desktop. Right-click the desktop > Add Icon
brings one back.

**Windows.**

- Drag the title bar to move a window. An outline moves, and the window
  follows when you let go.
- Drag an edge or a corner to resize it.
- Double-click the title bar to maximize the window or bring it back.
- Drag a window until the pointer touches the left or right side of the
  screen, and it fills that half. With a window on each half, drag the edge
  between them to resize both.
- Close or minimize a window, and the one behind it becomes the active one:
  what you type goes there.

**Cut, copy and paste.** What you cut or copy in one program can be pasted in
any other, until you cut or copy something else or sign out.

- Ctrl+X, Ctrl+C and Ctrl+V cut, copy and paste, and Ctrl+A selects
  everything. In the Terminal hold Shift too: Ctrl+C stops a program there.
- In a text box, such as a file's name or the Run box, select text with the
  mouse, or with Shift and the arrows. A double click selects a word.
- A file copied in Files is pasted as the file in Files, as the picture in
  Paint, and as its name with the folder where text goes.

**Next to the clock.** Click any of these for more:

- The two small meters show how busy the processor is (green) and how much
  memory programs use (yellow).
- The two small computers show the network. A red cross means the router
  doesn't answer. It can take half a minute to notice a pulled cable.
- The clock opens a calendar.
- Some programs put an icon of their own there, such as the Timer. Click it to
  open the program, or right-click it for its menu.

**Leaving.** Start > Shut Down turns the laptop off, restarts it, or signs
you out. When the screen says "System halted", switch the laptop off.

| Keys | What they do |
| --- | --- |
| Ctrl+Esc | Opens the Start menu. |
| Alt+F4 | Closes the window. |
| Ctrl+Alt+F2 | A text login beside the desktop. Ctrl+Alt+F1 goes back. |
| Ctrl+Alt+Backspace | Stops the desktop at once, without saving. |

## Programs

### Files

*Start > System > Files, or the desktop icon*

- **Getting around**: tabs, two panes side by side (F3, or View > Two Panes),
  and Up and Home buttons. View > Set as Home Folder picks another folder for
  the Home button.
- **Hidden files**, whose names start with a dot, are not in the list. Ctrl+H
  or View > Hidden Files shows them, and hides them again.
- **Selecting several files**: click the first and Shift+click the last, hold
  Shift with the arrows, or drag over the rows, starting beside or under the
  names. Ctrl+click adds or takes away one.
- **Copying and moving**: Cut, Copy and Paste, or drag a file by its name
  onto a folder or into the other pane. Files asks whether to move or copy.
- **Trash**: deleted files go there, and you can restore them. Every user has
  their own.
- **Right-click** a file for Print, Rename, Permissions, Properties, and to
  make or extract tar files. A picture also has Edit in Paint.

**USB sticks.** View > USB Stick opens the stick. Use View > Eject USB Stick
before you pull it out. FAT, FAT32, ext2, ext3 and ext4 sticks work, for every
user. An ext4 stick made by a newer Linux can often only be read, and Files
says so. An administrator can also erase a stick and make it new, with View >
Format USB Stick..., as FAT32 (Windows, Mac and Linux) or ext2 (Linux only).

### Terminal

*Start > System > Terminal, or the desktop icon*

A command line in a window. The scroll bar and the mouse wheel go back 1000
lines.

- Select text with the mouse, or with Shift and the arrows, Home and End.
  Ctrl+Shift+C copies it and Ctrl+Shift+V pastes. A right-click has a menu
  with the same.
- In the command you are typing, Delete or Backspace removes what is
  selected, and Ctrl+Shift+X cuts it.
- Ctrl+C stops the program that runs.

Put your own shortcuts in `.bashrc` in your home folder, such as
`alias ll='ls -lha'`. They work in every Terminal you open after that. The
shell is BusyBox's, not bash, so a `.bashrc` from a PC may have lines it
doesn't know.

Type `sl` to send a steam train across the window.

### Text Editor

*Start > Accessories > Text Editor, the desktop icon, or open a text file in
Files*

- Cut, copy and paste with the Edit menu, a right-click or Ctrl+X, C and V.
- Ctrl+Z takes back the last change, a word at a time, and Ctrl+Y does it
  again. It goes back up to 1,000 steps, also past a Save.
- Select with the mouse, or with Shift and the arrows, Home and End. Ctrl+A
  selects everything.
- Page Up and Page Down move a page. The mouse wheel only moves the view.
- Ctrl+W, or Edit > Word Wrap, turns the wrapping of long lines on and off.
- Ctrl+E, or Edit > Markdown Preview, shows a Markdown file laid out, with
  headings, lists and links. Ctrl+E again or Esc goes back to editing.
- Tabs and Windows line ends are kept, so configuration files stay as they
  should be.

It opens files of up to 16,000 lines. Lines can have up to 1,000 characters.
If a file or a line was longer, the editor says so and won't save over the
file. Use Save As then.

### Word Processor

*Install Office from the Store. Then Start > Office > Word Processor, or
double-click a document in Files*

Writes letters and other documents with fonts, headings, lists, tables,
pictures, links, headers and footers. It opens and saves LibreOffice (`.odt`)
and Word (`.docx`) documents, and makes PDFs.

At first you see only the menus and your document. Three small buttons at the
right end of the menu bar open what you need, and close it again:

| Button | Key | What it shows |
| --- | --- | --- |
| Tool bar | F2 | Style, font, size, bold, colours, alignment and lists |
| Side panel | F4 | Letters, paragraph, styles, or the document's headings to jump to |
| Full screen | F11 | Only the document. Esc or F11 brings the rest back |

| To do this | Use |
| --- | --- |
| Make a heading | Pick it in the tool bar's first box, or Ctrl+1, 2 or 3. Ctrl+0 is normal text |
| Start a list | Type `- ` or `1. ` at the start of a line. Enter twice ends it |
| Add a table, a picture or a link | The Insert menu |
| Add rows and columns, or merge cells | The Table menu, or a right-click in the table |
| See whole sheets of paper | F6 |
| Zoom | Ctrl with the mouse wheel, or Ctrl++ and Ctrl+- |
| Find and replace | Ctrl+F and Ctrl+H |
| Move letters closer together or further apart | Format > Letter Spacing... |
| Change the paper or its margins | File > Page Setup... |
| Make a PDF, or print | File > Save as PDF..., or Ctrl+P |
| Take something back | Ctrl+Z, and Ctrl+Y to do it again |

F1 lists all the keys. On a 386 a letter opens in a few seconds and a document of
100 pages in about a minute.

It can't show everything that LibreOffice and Word can do. Drawings, charts,
comments and text in several columns are left out or made simpler. When you
open such a document it says what would be lost, so save it under another name
to keep the original.

The Office programs know the common fonts of Windows and Office: Arial, Arial
Narrow, Book Antiqua, Calibri, Cambria, Century Gothic, Comic Sans, Consolas,
Courier New, Garamond, Georgia, Impact, Monotype Corsiva, Palatino, Segoe UI,
Tahoma, Times New Roman, Trebuchet and Verdana, and also Lato, Montserrat, Open
Sans and Roboto. Most are shown with a free font that looks much the same.
A document keeps the names of its fonts, so on another computer it looks as it
did there, and a font that isn't in the list is shown with the nearest one.

The letters have smooth edges, drawn with the screen's greys. If you like them
plain black, turn off View > Smooth Letters. That is also a little quicker.
Format > Letter Spacing is in the Presentations too.

### Spreadsheet

*Install Office from the Store. Then Start > Office > Spreadsheet, or
double-click a spreadsheet in Files*

Tables with formulas, number formats, colours and borders, sorting, filters
and charts. It opens and saves LibreOffice (`.ods`) and Excel (`.xlsx`) files
and `.csv` tables, and makes PDFs. It knows about 360 functions, by the same
names as in Excel and LibreOffice.

As in the Word Processor, three small buttons at the right end of the menu
bar bring the tool bar (F6), the side panel (F4) and the full screen (F11),
and hide them again. F7 hides the line with the formula.

| To do this | Use |
| --- | --- |
| Write into a cell | Just type. Enter goes down, Tab to the right |
| Change what is in a cell | F2, or a double click |
| Write a formula | Start with `=`, such as `=B2*C2`. Click cells to write their names |
| Add up a column | Alt+=, or the Σ button |
| Look for a function | The side panel's Functions page, or the fx button |
| Copy a formula to the cells below | Drag the small square at the corner of the selected cell, or Ctrl+D |
| Change how numbers and cells look | The side panel, or Ctrl+1 for everything |
| Sort, or show only some rows | The Data menu |
| Draw a chart | Select the numbers, then Insert > Chart... |
| Make a column as wide as its text | Double-click the line at the right of its letter |
| Keep the headings in sight | Right-click a row's number or a column's letter, then Freeze. All rows up to that one stay at the top as you scroll. View > Freeze Top Row does it for the first row. Unfreeze is in the same menus |
| Jump to a cell | Write its name, such as `C120`, in the box at the left and press Enter |
| Change the paper, or how much goes on a page | File > Page Setup... |

F1 lists more keys. A sheet with a few hundred cells opens in a few seconds,
one with 20,000 cells in about a minute.

Pivot tables, macros, pictures, comments and rules that colour cells by
themselves are left out. When a file has something like that, the Spreadsheet
says so as it opens. Save it under another name to keep the original.

### Presentations

*Install Office from the Store. Then Start > Office > Presentations, or
double-click a presentation in Files*

Makes slides with text, lists, pictures, shapes, tables and charts, and shows
them on the whole screen. It opens and saves LibreOffice (`.odp`) and
PowerPoint (`.pptx`) presentations, and makes PDFs.

At first you see the menus, a small list of the slides, and the slide. The
three buttons at the right end of the menu bar bring the tool bar (F2), the
side panel (F4) and the full screen (F11), and hide them again. F6 hides the
list of slides, which gives the slide more room.

| To do this | Use |
| --- | --- |
| Write something | Click a text on the slide and type. Esc when you are done |
| Add a slide | Ctrl+M, or a right-click in the list of slides |
| Pick another layout or design | Slide > Layout and Design |
| Move a slide | Drag it in the list |
| Add a text box, a picture, a shape, a table or a chart | The Insert menu |
| Move or resize something | Drag it, or its corners. The arrow keys move it a little |
| Turn it | Drag the round handle above it |
| Change its colours, lines and place | The side panel |
| Line things up, or put one behind another | The Arrange menu |
| Write notes for yourself | View > Speaker's Notes |
| Start the show | F5. Shift+F5 starts at this slide |
| In the show | Space, Enter or a click goes on, Backspace goes back, Esc ends it |
| Make a PDF, or print | File > Save as PDF..., or Ctrl+P |

F1 lists more keys. During the show the mouse pointer is hidden until you move
the mouse.

Most presentations open in 5 to 15 seconds, and the next slide comes up in a
second or two. Large photos take much longer the first time: a presentation
full of them can need one to three minutes to open. Smaller pictures help.

Animations, the ways slides come and go, films and sounds are left out, and
charts from other programs become drawings, whose numbers can't be changed any
more. When you open such a presentation it says so. Save it under another name
to keep the original.

### Image Viewer

*Start > Graphics > Image Viewer, the desktop icon, or double-click a picture
in Files*

Shows JPEG, PNG, BMP, GIF and PGM/PPM pictures.

| To do this | Use |
| --- | --- |
| Zoom | The mouse wheel, the tool bar, or + and - |
| Show the whole picture | Fit, or F |
| Show it at full size | 100%, or 1 |
| Move around | Drag the picture, use the arrows, or drag the blue box in the small overview in the corner. The picture follows when you let go, and Esc brings the box back |
| Copy the picture | Copy, or Ctrl+C. Paste it in Paint, or in a folder in Files |
| Stop a slow picture | Esc |

A large photo takes a while on a 386: about 20 to 30 seconds for 12
megapixels, and 35 to 45 seconds more when you zoom in and it reads the finer
detail. Very large pictures can't be shown in full detail, because they don't
fit in memory. JPEGs saved as "progressive" work up to about 1400 x 1400.

### Paint

*Start > Graphics > Paint, or right-click a picture in Files > Edit in Paint*

Draws pictures, and changes photos and scans. It opens and saves PNG, JPEG and
BMP, and opens GIF and PGM/PPM too. Save drawings as PNG and photos as JPEG.

Pick a tool on the left and a colour below. The left button draws in the first
colour, the right button in the second.

| To do this | Use |
| --- | --- |
| Draw | Pencil, brush, spray can, eraser, line, curve, box, polygon, ellipse. Shift keeps lines straight, boxes square and ellipses round |
| Fill an area | The paint can. "Near" also fills colours that are close, which is best for photos and scans |
| Write | The text tool: click, then type. Pick the font and size below. Drag the text to move it, and click beside it when it is done |
| Move or copy a part | Select it and drag it. Ctrl+C, Ctrl+X and Ctrl+V copy, cut and paste, also into another Paint window |
| Paste from another program | Ctrl+V. A picture copied in Files or the Image Viewer comes in as a piece you can drag, and text as a new text |
| Take a colour from the picture | The dropper |
| Make another colour | Double-click one of the colours |
| Turn, flip, resize, crop, brighten, or make it grey | The Image menu |
| Zoom | The mouse wheel, or + and -. F shows the whole picture, 1 its full size |
| Move around | Drag the blue box in the small overview in the corner, or hold the middle button or the wheel and drag |
| Take something back | Ctrl+Z, and Ctrl+Y to do it again |

Big photos take time on a 386: about half a minute to open or save one. A
photo that doesn't fit in memory opens smaller, or in grey with more detail if
you choose that. Its file stays as it is, and Save makes a new one.

### PDF Reader

*Start > Accessories > PDF Reader, or double-click a PDF in Files*

Shows PDF documents: your scans, files you printed to PDF, and most others.

| To do this | Use |
| --- | --- |
| Scroll | The mouse wheel or the arrows. At the end of a page it goes on to the next one |
| Turn pages | < and >, or Page Up and Page Down |
| Go to a page | Type its number and press Enter |
| Zoom | - and +, Ctrl with the mouse wheel, or a double-click |
| Fit the width or the whole page | Width (W) or Page (F) |
| Move around a page that is bigger than the window | Drag the page, or drag the blue box in the small overview in the corner |
| Turn a page that lies on its side | Turn, or R |
| Print | Print, or P |

A page of text shows in a few seconds. A scanned page takes longer, up to half
a minute, and appears from the top as it is read. The next page is prepared
while you read.

If a document or a page is too large for the memory that is free, the reader
says so. Closing other programs can help. Documents that need a password can't
be opened.

### Music Player

*Install it from the Store. Then Start > Sound > Music Player*

Plays MIDI songs (`.mid`) on the FM sound chip. Three samples come with it.
Put your own songs in `/data/music`. Double-click a song to play it, and drag
the slider to jump. You can also open a `.mid` file in Files. It needs the
`/data` partition.

### To-Do List and Timer

*Install them from the Store.*

- **To-Do List** (Start > Office): Add puts something on the list, Done gives
  it a check mark. Double-click a task to change it, and move it with Ctrl+Up
  and Ctrl+Down. View > Hide What Is Done leaves only what is still to do.
- **Timer** (Start > Accessories): set the minutes and seconds and press Start.
  You can close the window while it counts: the ring beside the clock shows
  how much time is left, and it rings when the time is up.

### System Monitor

*Start > System > System Monitor, or click the meters next to the clock >
System Monitor...*

Shows how busy the processor is, how much memory is in use, how full the disks
are, and every program that runs. It looks again every two seconds.

| To do this | Use |
| --- | --- |
| Sort the list | Click a heading. CPU puts the busiest program first. Click it again for the other way round |
| End a program | Choose it, then End Program... or Delete. Work in it that isn't saved is lost |
| Stop one that doesn't react | Wait three seconds after End. The monitor then offers to stop it at once |
| See how full a USB stick is | Click *Click to count* beside it. With a big stick this takes a while, and the stick can't be ejected until it is done |
| See the kernel's own work | Show kernel threads, or K |

You can end your own programs. For the system's, an administrator types
`sudo kill` and the number under ID in the Terminal.

### Calculator, Fractal and games

- **Calculator** (Start > Accessories): click the buttons or type. It works
  out each step as you go, like a pocket calculator, so 2 + 3 * 4 is 20.
  Ctrl+C copies the number, and Ctrl+V pastes one.
- **Fractal** (Start > Graphics): draws the Mandelbrot set and says how long
  it took, with the 387 math chip or with the 386 alone. Click to zoom in and
  right-click to zoom out.
- **Minesweeper** (Start > Games): walk from the top left corner to the
  bottom right without stepping on a mine. Click a square next to one you
  have stood on. Its number says how many mines are around it. Space marks a
  mine. You can step on one mine, but the second ends the game.
- **Tetris** (Start > Games): press New Game or N. Left and Right move the
  shape, Up and Down turn it, Space drops it, and P pauses.

## Settings

*Start > Settings, or right-click the desktop > Properties*

| Page | What you can change |
| --- | --- |
| Desktop | The wallpaper, the background colour and the desktop sounds. |
| Appearance | The colour scheme, or your own colours, and larger title bars. |
| Terminal | The Terminal's colours and text size. |
| Mouse | Use the touchpad, the PS/2 mouse or both (from the next restart), and whether dragging a window shows an outline or the whole window. |
| Date & Time | The date, time and time zone, and setting the clock from the internet. |
| Network | An address from the router (DHCP), or one you type yourself. |
| System | Shows the version, the hardware and the free space. For a USB stick it shows the size; System Monitor can count its free space. |

The wallpaper, colours, sounds, Terminal look and window dragging are your
own: every user can choose them, and Backup saves them with your files. A new
user starts with the look that root has.

The clock, the network, and which mouse to use are for the whole laptop. Only
an administrator sees those.

## Connect it to a PC

The Store, Backup, Print and Scan work through a small **store server** on a
PC on the same network. The PC needs Python 3 and this repository:

```sh
python3 tools/store-server.py --github --print --scan
```

- `--github` fetches the newest programs and System Update.
- `--print` lets the laptop use the PC's printers.
- `--scan` lets the laptop use scanners on the network.

Leave out what you don't need. The server prints its address when it starts.
On the laptop, open the Store, click **Server...** and type that address. You
only do this once, and it counts for all four programs.

### Store

*Start > System > Store*

Installs, updates and removes programs. They go on the `/data` partition, so
the card needs one. It offers an update only for what has changed: a new Office, for
example, leaves the system and the other programs as they are.

### Backup

*Start > System > Backup*

**Back Up Now** saves your files to the PC, or to a USB stick if you choose
that. **Restore...** puts a backup back, and **Delete...** takes one off the
list.

- A **standard user** saves their own home folder, with their settings in it.
- An **administrator** ticks what to save: their own files, the other users'
  files, the laptop's settings and accounts, programs from the Store, and
  shared files such as music. Restore asks which of those to put back.
- Everybody sees only their own backups on the PC. Your first backup asks you
  to choose a **backup password**. The laptop remembers it, so you type it
  again only on a new card.
- A backup on a USB stick has no password: whoever has the stick can read it.

On the PC, your backups are in `store/backups/users/NAME/`. They are plain
`.tar` files, so anybody who can open that folder on the PC can read them.
Forgot the password? Delete the file `password` in that folder, and Backup
lets you choose a new one.

Backups from before users had their own are offered to the first administrator
who opens Backup.

### Print

*Right-click a file in Files > Print..., or File > Print... in the Text
Editor or the Office programs*

Choose the printer, the copies and the pages (such as `1-3,5`). The window
also offers what your printer can do, such as colour, two sides, paper size
and tray. Those extra choices need a Linux or Mac PC.

- **Layout** is Portrait or Landscape. The Word Processor and the
  Spreadsheet lay their text out again for the other layout; other PDFs are
  made smaller to fit. On a Linux PC this needs the same packages as
  Preview first.
- **Preview first** shows the pages before they print. A Linux PC needs two
  packages for it: `sudo apt install cups-filters poppler-utils` on Debian
  and Ubuntu, or `sudo apk add cups-filters poppler-utils` on Alpine.
- **PDF file (on this laptop)**, the last printer in the list, makes a PDF
  from a text file or a picture. It needs no printer and no PC. Open then
  shows it in the PDF Reader.

### Scan

*Start > Accessories > Scan*

Scans from the glass or the document feeder, in grey or colour, to PDF or
JPEG. Pages from the feeder go into one PDF. Scans are saved in the `scans`
folder in your home folder. Change... picks another folder, or makes a new
one, and Scan remembers it. The PC keeps a copy. Open shows what you scanned.

It works with network scanners that speak eSCL, also called AirScan, as most
printers with a scanner do. If yours isn't found, start the server with its
address: `--scan http://PRINTER/eSCL`. The picture of the page needs Pillow on
the PC (`pip install pillow`, or `sudo apk add py3-pillow` on Alpine).

## Update the system

You don't have to write the card again to get a newer version.

1. Start the [store server](#connect-it-to-a-pc) on the PC with `--github`. If
   you got it with `git clone`, run `git pull` first, so that it is new too.
2. It's a good idea to make a backup first.
3. On the laptop, open the Store and choose **System Update** > **Update**.
   It lists what is new before it changes anything.
4. Restart the laptop.

Your files and settings stay. If the new version doesn't start, type `old` at
the `boot:` prompt to start with the kernel from before the update.

**Cards written before 22 December 2026** have a FAT32 `/data` partition. They
keep working, but only the first account's home folder can be on `/data`. To
change over, make a backup on the PC or a USB stick, write the card again, go
through Set Up with the same user name, restore the backup, and restart.

## User accounts

*Start > System > User Accounts*

The account you make in Set Up is an **administrator**. It can set the clock
and the network, use the Store, format USB sticks, and back up the whole
laptop. A **standard user** can't, but has their own password, files, desktop,
look and backups.

- **Users**: make, change or delete an account, set its password, make it an
  administrator, stop it from signing in, or close its home folder to others.
- **Groups**: make a group and tick its members. It counts from their next
  sign-in.

The first change asks for your own password.

**Sharing a folder.** Right-click it in Files > **Permissions...** to choose
who may read, write or open it. To share one with a few people, make a group,
give the folder that group, and tick Write for it. FAT USB sticks have no
permissions: whoever opens the stick may change everything on it.

**Working as root.** In the Terminal, put `sudo` in front of a command, such
as `sudo poweroff`, and type your own password.

**Where your files are.** Your home folder is `/data/home/NAME`, also
reachable as `/home/NAME`.

## Useful commands

From a PC on the same network, `ssh NAME@ADDRESS`, `telnet ADDRESS` or an FTP
client gets you into the laptop, with your user name and password. Click the
network icon beside the clock to see the address.

In the Terminal:

| Command | What it does |
| --- | --- |
| `sxfetch` | Shows the version and the hardware beside a picture of the laptop. |
| `sxpdf letter.txt` | Makes `letter.pdf` from a text file or a picture. |
| `sxread letter.pdf 3` | Opens a PDF at page 3. |
| `sxprint -l` | Lists the printers. `sxprint -t FILE` prints without the window. |
| `sxscan -l` | Lists the scanners. `sxscan -t` scans without the window; `-d FOLDER` saves somewhere else once. |
| `sxmusic -t FILE.mid` | Plays a song without the window. |
| `sxmsg "Title" "Text"` | Shows a message on the desktop. It can [ask questions](docs/Programming.md#dialogs-from-a-shell-script) too, for your scripts. |
| `sudo reboot`, `sudo poweroff` | Restarts the laptop, or stops it so you can switch it off. |

## If something goes wrong

At the `boot:` prompt you can type:

| Type | What it does |
| --- | --- |
| `text` | Starts without the desktop, with a text login. |
| `old` | Starts with the kernel from before the last System Update. |
| `kb` | Try this if the keyboard doesn't work. |
| `debug` | Shows every start-up message slowly. Film the screen to see where it stops. |
| `shell` | A bare command line, to repair the system. |

Common problems:

| Problem | What to do |
| --- | --- |
| The laptop doesn't start from the card | Check that **Pri Master LBA Mode** is **Off** in the BIOS. |
| You are at a text login and want the desktop | Sign in and type `sudo desktop`. |
| A program hangs | Click the meters next to the clock > System Monitor..., choose the program and click End Program... |
| A network address you typed cut the laptop off | Settings > Network > Automatic. |
| A new program has no desktop icon | Right-click the desktop > Add Icon. |
| The Music Player finds no FM chip | Store > Update All. |
| Print says the PC's printer stopped | Look at the store server's window on the PC. It says how to start the printer again. |

To report a problem, start with `text`, sign in as root and type `savelog`. It
saves what Linux found on the laptop, with its messages, as `LINUXLOG.TXT` on
the card's boot partition, which any PC can read. The laptop also sends its messages out of COM1 at 115200 baud. With a
null-modem cable, `tools/serial-log.sh /dev/ttyUSB0` shows and saves them on a
Linux PC.

## Write your own programs

A program with a window, buttons and menus takes about 20 lines of C. The kit
in the [nightly release](https://github.com/RapidFire770/sx-linux/releases/tag/nightly),
`sx-linux-sdk.tar.gz`, builds it on a Linux PC and shows it in your browser, on
the laptop's own desktop, before you copy it over.
[Writing programs for SX-Linux](docs/Programming.md) explains it step by step,
from a first window to an icon beside the clock and a package for the Store.

## Build it yourself

On Ubuntu 24.04:

```sh
sudo apt-get install gcc-multilib flex bison bc autoconf mtools dosfstools \
    syslinux syslinux-common fdisk e2fsprogs fakeroot
./build.sh
```

The kernel needs GCC 4.9. `build.sh` gets it by itself if
[nix](https://nixos.org/download) is installed, or you can point to one with
`KERNEL_CC=/path/to/gcc-4.9`. The image is `out/sx-linux.img`.
[AGENTS.md](AGENTS.md) explains how the project is put together and tested.

## Credits and licence

SX-Linux is built on
[gray386linux](https://github.com/marmolak/gray386linux): Linux 3.7.10, from
the last series that runs on a 386, with the musl C library, BusyBox and
Dropbear. Its desktop comes from
[SX-ELKS](https://github.com/RapidFire770/sx-elks), the system for the Book386
that came before it.

GPL v2, like Linux and BusyBox. See [LICENSE](LICENSE). The PDF Reader's fonts
are Liberation and DejaVu, under
[their own licences](src/sxread/fonts/LICENSE). Office adds more free fonts,
under [theirs](src/sxoffice/fonts/LICENSE).
