# SX-Linux

SX-Linux is a small Linux system for the **Book386**, a 386SX/40 laptop
with 16 MB of RAM and a CF card. It follows
[SX-ELKS](https://github.com/RapidFire770/sx-elks) and keeps its goal: a
Windows 95 style desktop that feels quick on this machine.

It is built on [gray386linux](https://github.com/marmolak/gray386linux):
Linux 3.7.10 (the last kernel that runs on a 386) with an emulator for the
486 instructions modern compilers use, the musl C library, BusyBox and
Dropbear.

The plan, the design and the milestones are in the
[plan document](https://claude.ai/artifact/AecjxvmnCw3xNkhGGzz8CF).

## What works now (milestone 1, the base card)

- Boots from the CF card by itself (SYSLINUX). No DOS needed.
- Finds the whole laptop: the 386 and 387, the CF card, the RTL8019AS
  network chip, the keyboard, the PS/2 mouse, the touchpad on COM2, both
  serial ports and the VGA.
- Gets an address from the router (DHCP) and sets the clock from the
  internet (NTP).
- ssh, telnet and FTP into the laptop, with the passwords set on the
  first start (see "User accounts").
- A `/data` partition (ext4) on the rest of the card, for home folders,
  your files and the Store's programs.
- Restart goes back through the BIOS the way DOS's Ctrl+Alt+Del does.
- `sxdemo`: the window-drag test that decided the move to Linux.

## The desktop (milestone 2, in progress)

SX-Linux starts straight into a Windows 95 style desktop, the SX-ELKS one
moved over to SX-Linux's own display server, `sxwin`:

- Wallpaper, a taskbar with a button for each window, and the clock
  (click it for a calendar). Left of the clock, two small meters show how
  busy the processor has been lately (green) and how much memory programs
  use (yellow); click them for the System panel: a CPU graph of the last
  few minutes, the load, the number of processes, the time since
  start-up, and memory split into programs, disk cache and unused.
  Beside them, two small computers show the network: a red cross means
  that the router doesn't answer (it can take half a minute to notice a
  pulled cable). Click it for the address, router, DNS servers and how
  much was received and sent, and for a button to the network settings.
- Desktop icons: double-click one to open it, drag it to move it.
  Drag a box over several to select them (Ctrl+click adds or takes away
  one), then drag them together or press Delete to take them off the
  desktop. Right-click the desktop > Add Icon brings an icon back.
- The Start menu (Start button, or Ctrl+Esc; arrows and Enter work),
  Help, Run... and Shut Down (shut down, restart, or leave the desktop for
  the `#` prompt). Right-click a program in it to open it or add it to
  the desktop; the Start menu stays open under that small menu.
- Windows you can drag, resize, maximize, minimize and close, with the
  touchpad, the PS/2 mouse (and its wheel) and the keyboard. Dragging a
  window by its title bar moves an outline; the window follows when you
  let go of the button. Double-click a title bar to maximize the window
  or bring it back; drag the title bar of a maximized window to give it
  its own size again. The pointer becomes a two-headed arrow over an edge
  or corner you can drag to resize. Drag a window until the pointer
  touches the left or right side of the screen and it fills that half;
  with a window on each half, drag the edge between them to resize both.
  Alt+F4 closes a window. Ctrl+Alt+Backspace leaves the desktop at once.

- The Terminal (Start > System > Terminal, the desktop icon, or
  right-click the desktop > Open Terminal): a shell in a window. Drag its
  edges or maximize it and the programs in it (`vi`, `less`, `top`) use
  the new size. The scroll bar and the mouse wheel show the last 1000
  lines. Drag over text to select it; right-click for Copy and Paste.
  Its colours come from `/etc/nxterm.look` (`white`, `black` or `green`).
  Text programs typed in the Run box open in a Terminal.
  The shell reads `.profile` and then `.bashrc` in your home folder, so
  your own shortcuts go there: a line `alias ll='ls -lha'` in `.bashrc`
  works in every Terminal you open after that. It is BusyBox's shell,
  not bash, so a `.bashrc` copied from a PC may have lines it doesn't
  know.
  Type `sl` to send a steam train across it (`sl -t` also says how many
  steps a second the Terminal kept up with; `sl -h` lists more).

- Files (Start > System > Files, or the desktop icon), the SX-ELKS file
  manager: an Up and a Home button (Home is your home folder, or the
  one you picked with View > Set as Home Folder), tabs, two panes
  (View > Two Panes), copy, cut and paste,
  several files at once, Rename, New Folder, Properties, Permissions
  (see "User accounts" below), tar files (Make
  Tar File, Extract Here), and the Trash (the desktop's Trash icon, or
  View > Trash) with Restore. Opening a file starts the program for it
  (text files open in the Text Editor); right-click > Print... prints
  it. To select several files, click the first and Shift+click the last,
  hold Shift with the arrows (or PgUp, PgDn, Home, End), or drag over
  the rows, starting beside or under the names; Ctrl+click adds or takes
  away one, and Esc or a plain click ends it. Drag a file by its name
  onto a folder, or into the other pane, and Files asks whether to move
  or copy it there; drag one of several selected files and they all go.
  View > USB Stick shows a USB stick as `/usb`: FAT and FAT32
  (long names too), and ext2, ext3 and ext4. An ext4 stick made by a
  newer Linux can often only be read, not changed; Files says so. View >
  Eject USB Stick says when it can come out. View > Format USB Stick...
  erases the stick and gives it an MS-DOS (every computer) or GPT (new
  computers) partition table, with FAT32 (Windows, Mac and Linux) or
  ext2 (Linux only) on it; Format asks once more before it erases.
- The Text Editor (Start > Accessories > Text Editor, the desktop icon,
  or open a text file in Files): File > New, Open, Save, Save As, Edit >
  Cut, Copy, Paste and Select All (also Ctrl+X/C/V, and right-click),
  selecting with the mouse or with Shift and the arrows, Home and End,
  the scroll bars and the wheel, and long lines that wrap onto the next
  rows (Edit > Word Wrap, remembered for next time) or
  that scroll sideways. Files of up to 16,000 lines of up to 1,000
  characters. It shares its clipboard with the Terminal. File >
  Print... saves the file and opens the Print window.
  - Config files: Open lists hidden files (such as `.profile`) too.
    Tabs show as spaces to the next 8th column, and Save puts them back
    as tabs on the lines that had them, so Makefiles and `/etc/fstab`
    keep theirs; Tab in such a file makes a tab too. Files with Windows
    line ends (CR LF) are saved with them. If a line was longer than
    1,000 characters, the editor says so and won't save over the file:
    use Save As.
  - Edit > Markdown Preview shows a Markdown file laid out: headings,
    **bold**, *italic*, `code`, links, lists, quotes, code blocks, rules
    and table rows. The wheel, the scroll bar, the arrows and PgUp/PgDn
    scroll it; Esc (or the menu item again) goes back to editing.
- Settings (Start > Settings, or right-click the desktop > Properties):
  the wallpaper and desktop colour, desktop sounds, the look of windows,
  the Terminal's colours and text size, the mouse, the date, time and
  time zone, the network, and a page about the system. On the Appearance page, a colour scheme colours the title
  bars, their text and selected items (menus, lists, the dialogs of
  Files, the Store and the other programs); "Your own" scheme starts
  from the one you had: click a part (in the picture, or in the list
  under it), then one of the 16 colours. "Large, bold title bars" puts
  window titles in a bigger bold font. Programs that are already open
  get the new colours for their own dialogs when they start again. On
  the Terminal page, Large text is the PC's own 8 x 16 text font, in a
  window of 76 columns, for Terminal windows opened afterwards. The
  scheme is the same for every account. On the Mouse page, "Dragging a window by its title bar
  shows" picks an outline (the default, quicker) or the whole window. "Use
  for pointing" can leave out the touchpad or the PS/2 mouse from the next
  restart. On the Date & Time page, "Set the clock from the internet"
  keeps the clock right while the network is up, and Set now asks once.
  On the Network page, Automatic lets the router give the address (DHCP,
  the default); By hand takes the address, mask, router and one or two
  DNS servers you type. OK or Apply uses them at once, and Connect Again
  starts the network again as it is set. If a wrong address cuts you off,
  choose Automatic again. The System page lists the version of SX-Linux
  and its kernel, the processor, memory, screen, disk, network card,
  sound chip and the room left on each part of the card.
  Left and Right change the page, Up and Down the choice, Enter is OK.
- `sxfetch` in the Terminal prints the System page's facts beside a small
  picture of the laptop, like neofetch (`sxfetch -n`: only the facts).

- Fractal (Start > Graphics > Fractal): draws the Mandelbrot set with
  the 387 and says how long it took: first the sums alone, then the
  time with drawing the picture. Integer does the same sums on the 386
  alone, to compare; on the Book386 the two take about the same time.
  The picture turns grey at the start of each run, so you see it drawn
  again. Click the picture to zoom in, right-click to zoom out.

- The Store (Start > System > Store): installs programs from a store
  server on a PC, and the System Update (see "Updating a card" below).
  Server... sets the PC's address, kept in `/etc/sxstore.conf`.
- Backup (Start > System > Backup): Back Up Now sends the settings
  (`/etc`), the home folders (`/root` and `/home`) and the files on `/data` to the
  store server as one tar file; Restore puts a chosen one back. The
  start-up scripts in `/etc` are left out, so an older backup can't undo
  a System Update. The USB stick choice puts the backups in
  `sxbackup` on the stick instead.
- Print (Files' right-click > Print..., or the Text Editor's File >
  Print...): prints a file on a printer of the PC that runs the store
  server, started with `--print` (`python3 tools/store-server.py --github
  --print`). Pick the printer, the copies, the pages (`1-3,5`; empty
  is all of them) and portrait or landscape. The PC asks the printer
  what else it can do and the window offers that too: colour or black
  and white, one side or both, paper size, paper type, tray, quality,
  scaling (fit to page, fill the page, actual size) and pages per
  sheet. Click a box for its list; the wheel or Up/Down and Enter pick
  from it. Enter prints. Text files print as they are; the PC's own
  programs print the rest. `sxprint -l` lists the printers, `sxprint -O`
  a printer's choices, `sxprint -t [-p PAGES] [-o sides=...] FILE`
  prints without the window. The choices need CUPS (Linux or macOS); a
  Windows PC gives the copies, pages and layout. When the PC's printing has stopped the printer, the Print
  window says so ("PC's printer stopped: ...") instead of "Sent", and
  the store server's window says how to start it again. A printer whose
  security certificate changed (after a firmware update, for example)
  needs its old certificate removed on the PC:
  `sudo rm /etc/cups/ssl/NAME*`, then restart CUPS.
  Tick "Preview first" (or press V) and Print shows the pages before
  they print, laid out by the PC's CUPS as the printer will get them:
  the paper, landscape, pages per sheet, scaling and the pages chosen.
  `<` and `>` (or the arrows, PgUp/PgDn and the wheel) turn the pages;
  Print there prints, Close (Esc) goes back to change the choices. The
  box stays ticked for the next time. The preview needs `cupsfilter`
  and `pdftoppm` on the PC (Alpine: `sudo apk add cups-filters
  poppler-utils`; Debian: `sudo apt install cups-filters
  poppler-utils`); the store server says so when they are missing. It
  shows the first 30 pages, in four greys. `sxprint -v FILE` asks for a
  preview and lists its pages.
  The last entry in the list of printers, "PDF file (on this laptop)",
  needs no printer and no PC: Save PDF makes a PDF of a text file or a
  picture on the laptop itself. Save as says where it goes (beside the
  file, unless you type another name); choose the paper (Letter, A4,
  Legal, or a page as big as the picture), portrait or landscape, and
  the text size. In the Terminal: `sxpdf letter.txt` makes `letter.pdf`
  (`sxpdf -s a4 -l FILE OUT.pdf` for A4 and landscape). JPEG and most
  PNG pictures go into the PDF as they are, so that is quick.
- Scan (Start > Accessories > Scan): scans a page on a scanner on the
  network, such as a printer that scans, through the PC that runs the
  store server, started with `--scan` (`python3 tools/store-server.py
  --github --print --scan`). The PC finds scanners that speak eSCL
  ("AirScan", which most network printers that scan do) by themselves;
  if it finds none, give the scanner's address:
  `--scan http://PRINTER/eSCL`. Choose the glass or the document feeder,
  grey or colour, the resolution, the paper size on the glass (the
  feeder scans each page whole) and PDF or JPEG, then
  Scan (or Enter). The page is saved in `/data/scans` (or `scans` in
  your home folder without a data partition) and shown in grey on the right; Open Folder
  shows it in Files, and Print there prints it. Pages from the feeder
  go into one PDF, or one JPEG each. The PC keeps a copy in its
  `scans` folder. The grey preview needs Pillow on the PC (`pip install
  pillow`, or `apk add py3-pillow` on Alpine). If the PC stops
  answering, Scan says so after a while; Close works all along.
  `sxscan -l` lists the
  scanners and their choices, `sxscan -t [-o res=150 ...]` scans
  without the window.

- Image Viewer (Start > Graphics > Image Viewer, the desktop icon, or
  double-click a picture in Files): shows JPEG, PNG, BMP, GIF and
  PGM/PPM pictures, such as your scans. Open lists the pictures and
  folders (it starts in `/data/scans` or the picture's own folder);
  double-click one, or choose it and press Enter. Zoom in, Zoom out,
  Fit (the whole picture in the window) and 100% are on the tool bar,
  and on the keys +, -, F and 1. The mouse wheel zooms where the
  pointer is (the tool bar shows the new percentage at once, and the
  picture follows once the wheel stops), a double-click zooms in there and the right button zooms
  out. When the picture is bigger than the window, a small overview in
  the bottom right corner shows the whole picture in white and the part
  you see as a blue box: click in it to go there, or hold the button
  and drag. Drag the picture, or use the arrows, Page Up/Down, Home and End,
  to move around in it. Maximize the window for a bigger view. Print
  sends the picture to the Print window, so the PC's printer prints it
  at its own resolution. The screen shows 16 colours, so pictures are
  dithered. A JPEG first opens with just enough detail for the window,
  which takes about 20 to 30 seconds for a 12 megapixel photo or a
  letter page scanned at 300 dpi. When you zoom in further, it reads
  the picture again with more detail (about 35 to 45 seconds) and shows
  how far it is on the tool bar; Esc stops it and keeps the view you
  have. Memory allows up to a quarter of a 4000 x 3000 photo and half
  of a 300 dpi letter scan, so beyond that 100% shows the pixels
  larger, not more detail. JPEGs saved as "progressive" are only shown
  up to about 1400 x 1400, and other kinds of picture can't show their
  progress.
- Calculator (Start > Accessories > Calculator, or the desktop icon):
  click the buttons or type: digits, `.`, `+ - * /` (also on the
  keypad), Enter or `=` for the result, Backspace to rub out a digit,
  Esc, Delete or `C` to clear. It works out each step as you go, like a
  pocket calculator: 2 + 3 * 4 is 20.
- Minesweeper (Start > Games > Minesweeper, or the desktop icon): walk
  from the top left corner to the bottom right without stepping on the
  hidden mines. Click a square next to one you have stood on to step
  there; its number says how many mines are around it. Point at a square
  and press Space to mark a mine. A mine costs a leg; with both gone the
  game is over.
- Tetris (Start > Games > Tetris): press New Game (or N). Left and Right
  (or J and K) move the shape, Up and Down (or D and F) turn it, Space
  drops it, P pauses, Q quits. The buttons under the next shape do the
  same with the mouse.
- The Music Player is in the Store (Store > Music Player; it installs
  on `/data`, so the card needs that partition): it plays MIDI songs
  (`.mid`) on the FM sound chip. Start > Sound > Music Player lists the
  songs in `/data/music` (put yours there; long names are
  fine) and three samples that come with it. Double-click a song or
  press Play (Enter); Stop (Esc); Next (N). It goes on to the next song
  by itself. Click the bar under the list or drag its slider to jump;
  Left and Right jump 10 seconds. Opening a `.mid` in Files plays it.
  `sxmusic -t FILE.mid` plays a song in the Terminal, without the window.
  If it says it finds no FM chip, get the newest one: Store > Update All.

A desktop that was set up before a program came keeps its icons: add the
new one with right-click on the desktop > Add Icon.

Ctrl+Alt+F2 gives a spare shell while the desktop runs (press Enter to
start it), and Ctrl+Alt+F1 goes back to the desktop, which comes back
as you left it. Shut Down turns off any note the sound chip still
plays (`sxsound off`), so no tone rings on through a restart.

## Putting it on a card

On a Linux PC, put the card in the reader and run from this repo:

```sh
tools/flash-card.sh
```

It downloads the newest image from the
[nightly release](https://github.com/RapidFire770/sx-linux/releases/tag/nightly),
finds the card (only removable or USB disks, never the PC's own disk),
asks you to type the card's name, unmounts it, writes and checks it, adds
the `/data` partition on the rest of the card and ejects it. It asks for
your password (sudo) when it writes.

`/data` is ext4, so it keeps who owns each file. A Linux PC can read it; a
Windows PC or a Mac needs extra software, so use FTP, `scp` or a USB
stick there. Cards written before 2026-12-22 have a FAT32 `/data` and go
on working. To switch one over: save everything with Backup (to the
store server or a USB stick), write the card again with this script, go
through Set Up with the same user name, then Restore in Backup and
restart. Writing the card erases all of it, `/data` too.

- `tools/flash-card.sh my.img.gz` writes an image you already have.
- `--device /dev/sdX` picks the card; `--no-data` leaves out `/data`.

Without the script, `gunzip -c sx-linux.img.gz | sudo dd of=/dev/sdX
bs=1M conv=fsync` writes the system without `/data`.

BIOS settings are the same as for SX-ELKS: **Pri Master LBA Mode Off**.

## Updating a card

A card can catch up with the newest build without being written again.
On a PC on the same network, run the store server from this repo:

```sh
python3 tools/store-server.py --github
```

It fetches the System Update and the Store's programs (the Music
Player) of the newest nightly (and checks again at most every 10 minutes) and keeps backups in `store/backups/`. On the
laptop, open the Store, press Server... and type the PC's address (the
server prints it), then choose System Update and Update. The window that
asks first lists what is new since your card's version (the titles of
the changes, by day; scroll it with the wheel or the arrows), so you can
still say Cancel. It replaces the
kernel, the programs and the start-up scripts, but not your settings or
files, and it only writes the ones that changed since your card's
version: the kernel stays when nobody changed it. Restart afterwards.
When it does replace the kernel, the one that was there stays as
`/boot/LINUX.OLD`: if the new one doesn't start, type `old` at the
`boot:` prompt.

A program that BusyBox gained since the card was written needs the card
written again: the update only replaces files that are there.

## User accounts

The first time a new card starts, a Set Up window asks for a password for
root (the administrator) and for your own account: your full name, a
user name (small letters and digits) and a password. Your account may
use `sudo`. When `/data` is there your home folder is `/data/home/NAME`
(`/home/NAME` points to it), so your files don't fill the small system
part and a PC can read them.

After that, every start shows the Sign In window. Type your password and
press Enter; checking it takes about 3 seconds on the laptop. Shut
Down... there turns the laptop off or restarts it. On the desktop, Start
> Shut Down offers Sign out as its third choice, which brings the Sign In
window back.

The desktop runs as you, not as root:

- Settings, the Store, Backup, Format USB Stick and the USB stick work
  as before: they do what needs root by themselves, for the members of
  the group `wheel` (your account).
- In the Terminal, put `sudo` in front of a command to run it as root,
  for example `sudo poweroff`. It asks for your own password, which is
  then good for 5 minutes in that window. `sudo -s` gives a root shell.
- Your desktop icons, Files' panes and home folder, and the Text
  Editor's word wrap are your own settings, in your home folder. Colours,
  wallpaper, the time zone and the mouse are the computer's, set in
  Settings.
- ssh, telnet and FTP ask for a user name and password: yours, or root's.

More accounts, groups and passwords are made in **User Accounts** (Start >
System > User Accounts). The first change asks for your own password,
like `sudo`, and it is good for 5 minutes.

- Users: New... makes an account. Pick one to change its full name, to
  make it an administrator (one who may use Settings, the Store, Backup,
  the USB stick and `sudo`) or a standard user, to stop it from signing
  in, to shut its home folder to others, or to put it in groups. Save
  keeps the changes. Change Password... sets a new password. Delete...
  asks whether the home folder and its files go too; if they stay, a new
  account of the same name gets them back. You can't delete yourself or
  take your own rights away.
- Groups: New..., Delete..., and a tick for each member. A new group
  counts from the member's next sign-in.
- A standard user can open the window too, to change their own password.
- Every home folder is on `/data` (`/data/home/NAME`, also as
  `/home/NAME`). Only its owner can change what is in it. On a card with
  the older FAT32 `/data`, which can't keep files apart by owner, only
  the first account's is; the others are on the small Linux part of the
  card (about 180 MB free for all).

**Permissions...** in Files (right-click a file or folder, or the File
menu) shows who owns it, its group, and who may read, write, and run or
open it: the owner, the group, everyone else. "Everything inside the
folder too" does the whole folder. You can change your own files; an
administrator can change any, and give them to another user or group,
after typing their password. So a folder for a few people is: make a group,
tick its members, then give the folder that group and tick Write for it.
Files on FAT USB sticks (and on a FAT32 `/data`) have no permissions to
change.

A card updated from an older version (no passwords yet) shows the Set Up
window at its next start, and keeps its desktop icons and Files settings.

## Using it

At the `boot:` prompt press Enter, or wait two seconds. You can also type:

| Type | What it does |
| --- | --- |
| `text` | The same system without the desktop: a `#` prompt. |
| `kb` | The same system, if the keyboard does not work. |
| `debug` | Prints every start-up message slowly. Film the screen if it stops. |
| `shell` | A bare shell with nothing started, to repair the system. |
| `old` | The kernel from before the last System Update. |

Once it is up you see the Sign In window. Without it (`boot: text`, or
after stopping the desktop with Ctrl+Alt+Backspace) there is a text
login, and Ctrl+Alt+F2 gives a spare one.

The clock runs in UTC. To show local time, put your time zone in
`/etc/TZ`, for example `echo CST6CDT,M3.2.0,M11.1.0 > /etc/TZ` for US
Central time, then restart.

| Command | What it does |
| --- | --- |
| `sxdemo` | Drag windows and open a Start menu (q quits). |
| `sxdemo bench` | Times drags, a full redraw and the menu. |
| `desktop` | Starts the Sign In window again from a text login (as root, or `sudo desktop`). |
| `sxwin -p sxwtest` | Starts the display server with its test window. Click New for more windows. Alt+F4 closes a window; Ctrl+Alt+Backspace leaves. |
| `sxwin -p sxwtest bench` | Times window drags, a full redraw and a menu through the server, then prints the results. |
| `book386check` | Lists what Linux found on the laptop. |
| `savelog` | Saves the check, the timings and the kernel log as `LINUXLOG.TXT` on the boot partition. |
| `reboot`, `poweroff` | Restart, or stop so the laptop can be switched off. |

Kernel messages also go out of COM1 at 115200 baud. With a null-modem
cable, `tools/serial-log.sh /dev/ttyUSB0` on a Linux PC shows and saves
them with the time.

From a PC on the same network: `ssh NAME@ADDRESS`, `telnet ADDRESS` or an
FTP client, with your password (or root's). The address is in
`ifconfig eth0`.

## Building

On Ubuntu 24.04 (what CI uses):

```sh
sudo apt-get install gcc-multilib flex bison bc autoconf mtools dosfstools \
    syslinux syslinux-common fdisk e2fsprogs fakeroot
./build.sh        # about 2 minutes once GCC 4.9 is there
```

The kernel needs GCC 4.9. `build.sh` gets it from a pinned nixpkgs if
[nix](https://nixos.org/download) is installed, or uses `KERNEL_CC=/path/to/gcc-4.9`.
The image is `out/sx-linux.img`. See [AGENTS.md](AGENTS.md) for how the
project is put together and tested.

## Licence

GPL v2, like Linux and BusyBox. See [LICENSE](LICENSE).
