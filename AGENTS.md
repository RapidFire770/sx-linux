# AGENTS.md

Read this before changing SX-Linux, whether you are a person or an AI agent.
`README.md` is the user manual: what the system does today and how to use
it, without milestones, benchmarks or internals. This file covers the
layout, the build, testing, the hardware and the mistakes that already
cost time.

**Keep this file current.** When a change adds a directory, a tool, a build
step, a rule, a hardware fact or a lesson learned the hard way, update
AGENTS.md in the same pull request. Write down the rule or the fact, not
the story of the PR.

## What SX-Linux is

Linux 3.7.10 with musl, BusyBox, Dropbear and (from milestone 2) a
Windows 95 style desktop on our own display server (`sxwin`), for the **Book386** laptop (386SX/40,
16 MB). It replaces [SX-ELKS](https://github.com/RapidFire770/sx-elks),
whose AGENTS.md holds more hardware history. It is built from one pinned
upstream tree:

- gray386linux: <https://github.com/marmolak/gray386linux> (Linux 3.7.10
  with a trap emulator for CMPXCHG/XADD/BSWAP, musl 1.2.6, BusyBox 1.36.1,
  Dropbear). Mainline Linux dropped the 386 in 3.8.

Plan and milestones: <https://claude.ai/artifact/AecjxvmnCw3xNkhGGzz8CF>.
The repo is meant to be public. Our files are GPL v2.

## Repository layout

| Path | What |
| --- | --- |
| `build.sh` | The whole build: `fetch` (gray386linux at the pinned commit, our patches), `userland` (kernel headers, musl, BusyBox, Dropbear, `src/*`), `kernel`, `image`. No argument = all four. Each `src/*` Makefile gets `PKGDIR=work/pkg` too: a Store package's program puts its package folder there instead of in the root, and `image` packs each folder with `mkpkg.sh` into `out/<id>.tar`. |
| `versions.env` | Pinned gray386linux and nixpkgs commits. |
| `config/kernel.fragment` | Our kernel options, merged over gray386linux's `.config` (`merge_config` in `build.sh`). |
| `config/busybox.fragment` | Our BusyBox applets, merged the same way (`mke2fs` is there for Format USB Stick). |
| `config/dropbear-localoptions.h` | Dropbear options (password logins on). |
| `patches/linux/NNNN-*.patch` | Our kernel changes, `patch -p1` in `linux-3.7.10`. Preamble first, then `diff --git a/... b/...`. |
| `rootfs/` | Files copied over the root file system: `etc/inittab`, `etc/init.d/rcS` (start-up), `rcK` (shut down), `fstab`, `passwd`, `profile`, helper scripts in `usr/bin` (`sxnet start\|stop\|restart`, the network by DHCP or by hand; `sxstart`, what tty1 runs: the sign-in window once, then text logins; `desktop` starts the sign-in window again, as root). |
| `boot/syslinux.cfg` | The `boot:` menu and the kernel command lines. |
| `src/<program>/` | Our programs, each with a `Makefile` that `build.sh` runs with `CC` (musl-gcc), `CFLAGS` and `DESTDIR`, target `install`. |
| `src/sxdemo/` | The window-drag test: vga16fb + VGA registers via `ioperm`, planar window pictures, latch copies, menu save-under. Base for the desktop work. `sxdemo bus` (as root, at a text console such as Ctrl+Alt+F2, not under sxwin, which owns the screen) times byte, word and dword writes and reads to video memory, latch copies and port writes, and prints the Cirrus chip's bus settings (SR08 bit 6 = no 16-bit memory transfers, SR0F, SR17, SR1F MCLK); `sxdemo bus 16` turns 16-bit transfers on for a second try if they are off, then puts the register back. In QEMU the times mean nothing. |
| `src/sxwin/` | The display server and its library (see "The display server" below): `sxwin` (server: `server.c` requests and clients, `win.c` the window tree and events, `wm.c` the Win95 frames, `pic.c` drawing into pictures, `screen.c` the VGA, `input.c` mouse and keyboard), `libnano-X.a` + `nano-X.h` (`lib.c`, Nano-X names; `clip.c`, the clipboard, see "The clipboard"), `proto.h` (the protocol), `common.h` (palette, fonts), `fast.h` (`fill8`/`copy8`: inline fills and copies 4 bytes an instruction), `fonts.h` (generated), `sxwtest` (test app and benchmark; `sxwtest remote` is how the kit's preview works the mouse and keys). Built before the other programs. |
| `src/sxdesk/` | The desktop, ported from SX-ELKS's `src/sxdesk`: `sxdesk` (desktop, taskbar, Start menu, Run box, calendar, Shut Down; the tray's CPU and memory meters (`/proc/stat` every 2 s, `/proc/meminfo`) open the System panel, whose button starts `sxmon`, and the network icon (`update_net`, every 5 s; two answers must be missing before it shows the red cross) the Network panel; both share the calendar's pop-up window (`cal_sys`: `POP_CAL`, `POP_SYS`, `POP_NET`); `known_icons[]` are the programs the Add Icon menu offers, and a new one needs `NKNOWN` raised, which the compiler checks; desktop icons have a `sel` flag each, so several can be selected with a box or Ctrl+click, dragged together and removed with Delete; `menus[]` has three levels: the Start menu or another pop-up, a submenu, and a program's right-click menu, which opens over the other two and leaves them as they are), `sxmsg` (message box, used for Help, and questions and file lists for shell scripts, made with `src/sxui`; `draw_art` keeps each icon's per-colour bitmaps, `art_cache`, keyed by the art's address, size and a hash of its text, so drawing an icon doesn't scan its pixels once for each colour), `sxfract` (Fractal: the 387 against 32-bit fixed point, since gcc makes x87 code of C doubles and libgcc has no soft float for the 386; x87 asm must list `st`...`st(7)` as clobbered, or gcc keeps its own numbers on the 8-register 387 stack across the asm and it overflows into NaNs; the status line shows the sums' time apart from the drawing; on the laptop the sums are most of it, about 6 s for the default view, and the 387SX is no faster than 32-bit integer sums (Josh, 2026-12-18); each run fills the picture grey first), `sxstore` (Store; downloads go to `/var/store.tar` on the root, so the System Update needs no `/data`; the System Update's warning lists the server's `sxsys.txt` lines newer than `/etc/sxsys.ver`, wrapped, with a heading for each day), `sxbackup` (Backup, SX-Linux's own by now: `sxbackup.c` is the window, `bkfiles.c` the files; see "Backups"), `sxprint` (Print: a file to a printer on the store server's PC, `store-server.py --print`; SX-ELKS's window plus Pages and the printer's own choices from `GET /options.txt`, each a drop-down list, a child window that selects `BUTTON_UP` too; only choices that differ from the printer's default are sent, as `&o=KEY=VALUE`; "Preview first" (`~/.sxprint.preview`) makes Print send the file to `PUT /preview/` instead and open a Print Preview window that fetches one page at a time; the drawing helpers draw in `win`, so `swap_win()` points them at the preview window; Layout starts as the file's own pages lie, `pdf_wide`, and `layout=` is sent only when the user picks the other one; with `-r PROGRAM DOC FILE.pdf`, which the Office programs' `print()` uses, `PROGRAM -cl DOC NEW` (`-cu`) lays the document out again for it, `lay_again`; an sxprint that doesn't know an option must go on ending with status 2, since a newer Office package then does without it; the list's last entry is always the PDF file (`prs[].pdf`, made by `sxpdf`), there at once while a child process asks the PC for its printers, `ask_printers`, since a PC that is off takes 10 s: such a child must be killed before the program ends (`leave`), or its copy of the sxwin connection keeps the window on the screen; once a PDF file is made the buttons are Open, which starts `sxread`, and Close, until something is changed: `saved`), `sxscan` (Scan: through `store-server.py --scan`; the server's answer comes as a `GrRegisterInput` event so the window keeps working during a scan, and every other wait for the PC goes through `wait_fd()`, which repaints, keeps Close and Esc working and gives up after 90 s (30 s between pieces of a file): a blocking read on a PC that stopped answering left a window that couldn't be closed; files to `$HOME/scans`, or the folder picked with Change..., kept in `~/.sxscan.dir` (root: `/etc/sxscan.dir`); the folder is checked before a scan, `need_dir`, not after the minute it takes, and `/usb` counts only with a stick mounted on it; the folder list is `sxpick.h` with folders only; the preview is the server's PGM, ordered-dithered to the four greys the 16 colours have and drawn with one `GrBitmap` per grey per 16 rows, so each pixel is drawn once; Open shows the last scan with `sxread` or `sxview`), `sxformat` (Format USB Stick, from Files > View: one partition at sector 2048 in a new MBR or GPT; FAT32 written by itself through `/dev/usba` with clusters up to 32 KB, so a 4 GB stick needs about 2 MB of FAT instead of mkfs.vfat's 8 MB, since the CH375 moves one sector per command; ext2 by BusyBox `mke2fs -I 128 -i 262144` on `/dev/usba1` after `BLKRRPART`, to keep the inode tables small; `sxformat -t [-g] [-e] [-n NAME] [IMAGE]` formats without the window, and an image file stands in for the stick on a PC, FAT32 only), `sxlogin` (the sign-in window and the first start's Set Up, see "User accounts"), `sxusers` (User Accounts, and with a path the Permissions window that Files opens; see "User accounts"), `sxmount` (setuid helper for every user: mounts or ejects the USB stick, through `sxusb.h`), `sxmon` (System Monitor, no rights of its own: what may be ended is up to the kernel's `kill()`. Its header comment lists what keeps a look, every 2 s, cheap: each `/proc/PID/stat` stays open and is read again with `pread` (`ESRCH` once the process has ended), `/proc` is listed only when `/proc/stat`'s `processes` count changed, kernel threads aren't read unless shown, window titles come only after `SxWindowSerial` changed, and `shown[]` keeps each row's values, as numbers, so only changed cells are drawn. The graphs don't scroll with `GrCopyArea`: 2 pixels is another bit of a byte, so the server shifted every pixel, most of what a look cost; instead each column grows or shrinks to its neighbour's height. `ground()` clears only the exposed part: what lies outside it isn't drawn again. A FAT32 stick's `statvfs` reads the whole FAT the first time after a mount: a minute or so of 100 % processor on the CH375 for a big stick, which can't be unmounted meanwhile. So it is done only after a click on the stick's row, by a child (`count_stick`); don't call `statvfs` or `statfs` on `/usb` anywhere else, not even for the file system's type: Settings > System and `sxfetch` show only the size (`info_disks`, from `/proc/partitions`), and `on_fat` in `sxacct.h` finds the type in `/proc/self/mountinfo`. `poll()` on `/proc/mounts` says when something was mounted or ejected), `sxset` (Settings; each user's own look, and the computer's settings for administrators only, see "User accounts"; its files are listed in `sxconf.h`, with `/etc/TZ` and `/etc/sxdesk.mouse` instead of `/bootopts`; the Appearance page (page name `colors`) sets a scheme's six colours, `themes[]` in `sxconf.h` as palette numbers in `TC_` order, or the user's own in `sxdesk.custom` with `custom` in `sxdesk.theme`, and `sxdesk.title`; the Terminal page `nxterm.look` and `nxterm.font`; the Network page (page name `network`) `/etc/sxnet.conf`, then runs `sxnet restart` as root with a clean environment; the System page (`system`) shows `sxinfo.h`'s facts; only the desktop gives the look to the server, `use_look` in `sxconf.h`, when it starts and after `SIGUSR1` from Settings or a Restore, and then has the frames painted again; the sign-in window does the same with root's look when a user has left) and `sxfiles` (Files; its Trash is each user's own folder in `/trash` and `/data/trash`, see `sxtrash.h`; `delete_at` deletes a tree with `openat`/`unlinkat`, so a path's length doesn't matter, and goes on past what it can't delete; names that start with a dot are left out of a pane unless `pp->hidden`, so whatever makes or renames a file has to say so when the result isn't in the list; a drag from a name is drag and drop (XOR frames for the pointer and the target folder or pane, then Move / Copy / Cancel, which runs the same job as Copy/Move to the other pane), a drag from beside or under the names marks rows and draws the desktop's selection box (`mbox_*`: an XOR frame clipped to the pane's list, whose start is counted from the first row so it scrolls along; call `mbox_hide` before anything draws in the list and `mbox_show` after it, or pieces of the frame stay behind; a run of waiting moves is drawn once), and Shift with a click or a cursor key marks from `anchor` (`select_to`; `range` says the marks came that way, and a plain arrow key then clears them, while marks made one by one with Space or Ctrl+click stay); menu items whose program isn't on the card are greyed out with `have_prog()`, and the USB stick items without `/dev/usba`; "Edit in Paint" is for pictures only). Shared headers as on SX-ELKS (`sxconf.h` settings files, `sxcat.h` categories, `sxopl.h` FM sounds, `sxfield.h` text box (SX-Linux's own: selecting, cut, copy and paste; a drag is followed with `SxTrackMouse`, so its window must select `BUTTON_UP`; `reject` starting with `^` lists the only characters it takes; `secret` for passwords; include it after `C_SEL` and `C_SELTEXT` are defined, or it selects in navy), `sxpaint.h`, `sxradio.h` radio button, `sxnet.h` HTTP to the store server (a connect gives up after 10 s: `SO_SNDTIMEO`, set back to none for the writes), `sxchoice.h` drop-down lists filled from the server's `KEY|Label|default|value=Name|...` lines (Print and Scan), `sxscroll.h` scroll bar, `sxbar.h` a tool bar of text buttons with a line of text beside them, `sxpan.h` a picture bigger than its window with the overview box, `sxpick.h` the Open list of files and folders in the program's window, which starts in the user's home folder (Josh, 2026-12-23), not in a folder all users share (all three from the Image Viewer, shared with the PDF Reader and Paint, and `sxpick.h` with Scan; each starts with what the program must give it), `sxmenu.h` a menu bar and pop-up menus in the program's window (Files and Paint), `sxdraw.h` the C_ colours, `fill`, `line`, `box3d` and text drawing those need, `sxmem.h` `free_kb()`: what a program may take without pushing the others out (there is no swap: past it, the kernel ends a program), `sxmix.h` the 16 colours and which of them together look like another one (`mix`, a 4 x 4 dither; PDF Reader and Paint), `sxgrey.h` the PC's grey page pictures (PGM) in the screen's four greys, ordered-dithered, one `GrBitmap` per grey per 16 rows (Scan's and Print's previews), `sxtheme.h` the colour scheme's title bar and selection colours (`C_CAP`, `C_CAPTEXT`, `C_SEL`, `C_SELTEXT`, from the server by `theme_load()` after `GrOpen`) for programs that draw their own dialog title bars, menus and list selections; a new one should use them, not navy, `sxuser.h` `user_file()`: a user's own settings are `$HOME/.NAME`, root's `/etc/NAME`, and `pref_file()`: where to read one of Settings' from, root's as long as the user has none, `sxacct.h` the account files and home folders (sxlogin, sxusers, sxbackup, sxset), `sxinfo.h` what the computer is (Settings > System, `sxfetch`), `sxnetconf.h` the network's settings file and state (Settings, the desktop), `sxusb.h` mounts the USB stick on `/usb` and ejects it: each partition is tried as vfat, then ext4 (which also reads ext2 and ext3), then ext4 read-only, `usb_readonly`, since a modern `mkfs.ext4` sets features 3.7 can only read, such as `huge_file` without `CONFIG_LBDAF`; always `nosuid,nodev`), `sxtrash.h` where a user's Trash is (Files, the desktop's icon, User Accounts); `icons.h`/`fileicons.h` from `gen_icons.py`, wallpapers `*.sxw` from `mkwall.py`/`mkart.py`, all kept in git. SX-Linux differences are under `#ifdef SXLINUX`, so the files can be compared with SX-ELKS's. Links `../sxwin/libnano-X.a`. |
| `src/nxterm/` | The Terminal: SX-ELKS's (Microwindows' `nxterm` at d2bbf97 with SX-ELKS's Microwindows patches 0003, 0006, 0008, 0009, 0015, 0016, 0019, 0022), built against `libnano-X.a`; SX-Linux changes under `#if SXLINUX` (`~/.nxterm.font`, see `sxuser.h`, or `NXTERM_FONT` `large`: `Fixed8x16` and 76 columns, so the window fits the screen; Shift with the cursor keys selects, `sel_key`; Copy joins the rows of a line that was longer than the window, `sh_wr`, which also has to know how the shell itself breaks a long command: CR CR LF; Cut and Delete work on the command being typed, `sel_typed`: only when the shell's line editor has the terminal, by sending it cursor keys and Backspaces, which it ignores at the prompt; a long paste goes in pieces between reading the output, `paste_feed`, or the pty loses the rest). The name stays `nxterm` because sxdesk starts it by that name. |
| `src/nxedit/` | The Text Editor: SX-ELKS's (Microwindows' `nxedit` at d2bbf97 with SX-ELKS's Microwindows patches 0003, 0006, 0008, 0009, 0015, 0018, 0024, 0025), built against `libnano-X.a`; SX-Linux changes under `#if SXLINUX` (16,000 lines, 64 cached lines, Print only when `sxprint` is there; Shift with the arrows, Home and End selects, through the same `sel_on`/`sel_line`/`sel_col` as a mouse drag; sxwin sends the Shift state in `modifiers`; Edit > Word Wrap, kept in `/etc/sxedit.wrap`: `wrap_split` breaks a line into rows after its last space, and everything in the window works in rows: its top is row `scroll_row` of line `scroll_y`, since a line can be longer than the window (it once had to be a line's start, and the end of a file with long lines could never be reached). `row_move` goes some rows up or down from a place, `last_top` is the last top with a full window under it, and the scroll bar counts 16ths of a line (`SB_PART`), because counting the rows would mean wrapping the whole file; a key that changes the cursor line's number of rows redraws from that line down; a scroll (wheel, scroll bar, PgUp/PgDn, which take the cursor along (`page_move`), the cursor leaving the window) copies the rows that stay with `GrCopyArea` and draws only the new ones, `scroll_copy`, whose row bands start at the baseline less the font's ascent so descenders go along; a row is cleared from `ROW_TOP`, or the tails of g and y are cut off or left behind; lines up to 1,000 characters; tabs become spaces to the next 8th column on opening and each line that had one keeps a `tabs` flag in its `LineRef`, which Enter, joins and Tab (in a file with tabs) carry along, and Save writes spaces ending at a tab stop back as tabs on those lines (`put_tabbed`; two or more spaces only, so a one-space tab comes back as a space); CR LF files are saved CR LF; a line or a file cut on opening (`doc_cut`) makes Save refuse with a message, Save As to another name is allowed; Open lists dot files; Edit > Markdown Preview is `mdview.c`, included by `nxedit.c`: `md_layout` turns the whole document into rows of styled pieces (headings, emphasis, code, links, lists, quotes, fenced code, rules, `|` table rows as they are) wrapped with the fonts' width tables, `md_draw` draws only the rows in the window, and the scroll bar goes through `sb_vis`/`sb_first`/`sb_total`). It keeps the text in a swap file that only grows, and `line_table` says where each line's newest text is: the first 512 KB are `/tmp/NX<pid>.SWP` (memory), the rest a file without a name in `/var/tmp` on the card (`swap_append_line`). Undo and Redo (`undo.c`) build on that: a step is the line table's entries of the lines a change touched, as they were, and going back swaps them with the ones in the table, so a step costs 12 bytes a line and no text. A new command that changes the text needs `undo_begin()` before and `undo_end()` after it, and may only change the selection's lines or the cursor's line and the one it is joined with; letters are one step a word, a run of Backspaces or Deletes one step. `usaved` is the step at which the file was saved, which clears "(modified)" when Undo gets back there. Test a change with random edits against a simple model of the text, `nxedit.c` included in the test with the `Gr*` calls stubbed out: after every Undo and Redo the text must be the one it was at that step. And with random keys in a headless window: a shot after an Undo must equal one after Markdown Preview was switched on and off, which draws everything (but for the bottom scroll bar, which goes by the longest line seen). |
| `src/nxcalc/`, `src/nxmine/`, `src/nxtetris/` | Calculator, Minesweeper (Landmine) and Tetris: SX-ELKS's (Microwindows' demos at d2bbf97 with SX-ELKS's Microwindows patches 0003, 0008 and, for the Calculator, 0023), built against `libnano-X.a` like the Terminal; SX-Linux changes under `#if SXLINUX` (no `GrReqShmCmds`; Tetris gets the seven colours it uses from `nxcolors.h` and loses the handheld keys `MWKEY_CANCEL`/`MWKEY_APP1`). Tetris starts stopped: New Game (N) starts it. sxdesk already lists them. |
| `src/sxview/` | The Image Viewer (`sxview [FILE]`): JPEG through ChaN's TJpgDec R0.03 (`tjpgd.c`, settings in `tjpgdcnf.h`; a copy from Bodmer/TJpg_Decoder with its byte-swap change taken out), which can scale by 1/2, 1/4 or 1/8 as it decodes. `sxread` uses it too. A JPEG opens at the smallest reduction with at least 1/1.25 of a pixel per screen pixel at the fit zoom (`want_sc`), and is read again with more detail when a zoom or a bigger window asks for it (`more_detail`), never past what fits `BASE_MAX` (3 MB). Huffman decoding is most of a 1/8 read and can't be skipped (baseline JPEG): about 33 s for a 12 MP photo at the laptop's speed (QEMU `-icount shift=8`), 46 s for the re-read at 1/4. During a read `jpg_rows`, called once for each row of blocks, puts "N%  Esc stops" on the tool bar every 0.5 s and reads events (Esc stops, a resize waits in `pending_size`). Of `tjpgd.c` only the headers, tables, restart markers and the 8 x 8 IDCT are still upstream's; the rest is ours, about twice as quick, and its comments say how: `load_block` keeps the bits in registers and takes two bytes at once (never past a marker: `end`), 1/2 and 1/4 add each coefficient straight into one of 16 or 4 sums with a factor from a table (`comp_tables`), `put_grey` and `put_colour` write into the caller's picture (`jd->px`), and red, green and blue are summed in one 32-bit number (`rgb_y`...). A subsampled colour block keeps twice the detail. After a change compare it with the version before it (both in one program, on pictures of all sizes, samplings, qualities and restart intervals, at all four scales) and with Pillow's; the mean error against Pillow's must not grow. Then try damaged pictures on a `-fsanitize=address,undefined` build: only the IDCT's multiplications may overflow. `sxview -T FILE [ZOOM%]` prints the read times without a window; run it under callgrind on an `-m32 -march=i386` build, or in QEMU with `-icount shift=8`. The other formats: PNG, BMP, GIF, PNM and progressive JPEG through `stb_image.h` (public domain), whole (up to `RAW_MAX`, 6 MB), then box-shrunk. Halved copies under the base (mipmaps) give the zoomed-out views. Grey pixels are ordered-dithered between the four greys (near-white snaps to white, or scanned paper looks speckled), colour ones to the nearest of the 16 after a Bayer offset; the dither is anchored to the picture, so a pan copies the screen (`GrCopyArea`) and draws only the new edges. Moving around and the overview are `../sxdesk/sxpan.h`, the Open list `sxpick.h`. A drag in the overview moves only its outline (`ov_aim`), on the last of the waiting moves, and the picture goes there on release (`ov_drop`; a key, the wheel or a resize puts the outline back): with the picture following each step the pointer froze for seconds on the laptop (Josh, 2026-12-22). A jump is drawn and shown in bands of 32 rows (`pan_to`). `render` is the cost of every view, about 25 instructions a colour pixel and 11 a grey one (it was 53 and 25): the ordered dither repeats every 4 pixels, so each of the 4 columns runs on its own with tables that hold the dither step (`glut`, `dlut`); after a change compare its output with the old one's on random views (a harness that includes both, as for `tjpgd.c`). The overview (`ov_*`) sits flush in the view's bottom right corner when the picture is bigger than the view; `copy_view` copies the parts above and left of it, so it never moves with a pan, and `show_pic` never draws under it. Test it by panning, a shot, `o` twice (the Open list and back draws everything from `fb`) and a second shot: they must be the same. Its own Open list (pictures and folders). Copy puts the picture's file on the clipboard, as Files does, so it needs no memory and Paint reads it at the size it can take. Zoom steps (wheel, + and -, the zoom buttons) only change the tool bar's percentage at first; the picture is drawn for the last one once no step has come for 350 ms (`zpend`, `zoom_apply`), and any other event draws it first. It opens at 480 x 340, with tool bar buttons as wide as their labels, so the zoom and size text fits beside them. Print runs `sxprint FILE`. Files opens pictures with it and sxdesk's Image Viewer entry starts it. |
| `src/sxread/` | The PDF Reader (`sxread [FILE [PAGE]]`), our own, since no PDF library fits a 386 with 16 MB. `sxread.c` is the window, `pdf.h` says what the other files do: `pdf.c` objects, pages and counted memory, `crypt.c` documents locked without a password (RC4, AES), `stream.c` Flate, LZW, fax and the like, `font.c` TrueType, CFF and Type 1, `raster.c` shapes and the 16 colours, `page.c` the drawing commands. The file is `mmap`ed and never parsed into a tree: a value is a pointer to its text (`struct ob`), so size on the card doesn't matter, only what the page needs. All memory goes through `mget`/`mtry`, which refuse more than `mem_max`, set from what the laptop has free (`KEEP_FREE` is left alone): then `fail()` jumps to the nearest `trap` and the window says that the document, or the page, is too large. A `trap` must look its page up again after `doc_trim()`. During long work `tick()` calls the program's `host_tick()`, which shows what is new and handles events; events only change what is wanted, and `host_tick()` stops a drawing that is no longer it. Pictures: JPEG through `../sxview/tjpgd.c` at 1/2, 1/4 or 1/8, shown while it is read (`place_part`), progressive and CMYK ones through `stb_image.h` (its `stbi__sx_cmyk` is ours: CMYK comes out as RGB); a picture that doesn't fit is read with less detail. Not done: JBIG2, JPEG 2000 (a grey box, and the tool bar says so), mesh shadings, documents that need a password, links, search. `names.h` and `fonts/` (the standard fonts a PDF may leave out, `/usr/share/sxread`) come from `tools/mkpdfdata.py`. At the laptop's speed (QEMU `-icount shift=8`) a text page takes 1 to 3.5 s, a letter page scanned at 300 dpi in grey about 18 s, one at 200 dpi in colour about 28 s; the next page is drawn ahead. `sxread -T FILE [PAGE [DPI [OUT.ppm]]]` draws without a window and prints the times; run it under callgrind on an `-m32 -march=i386` build. Check a change against `pdftoppm -r DPI -png` on many documents (the test files in the PyMuPDF, pypdf and pikepdf source packages on PyPI, TeX's documentation, and PDFs from Chrome, Ghostscript, our own `sxpdf` and Scan), and run damaged copies through a `-fsanitize=address,undefined` build. The window: random clicks and keys with a pause in `host_tick()`, then a shot must equal one after the whole window is drawn again. |
| `src/sxpaint/` | Paint (`sxpaint [FILE]`), our own, after Windows 95's. `sxpaint.c` is the window, `paint.h` says what the other files do: `canvas.c` the picture, undo, shapes, fill, the floating piece and resizing; `files.c` reading (through `../sxview/tjpgd.c` and `stb_image.h`) and writing PNG, JPEG and BMP; `deflate.c` packs PNGs; `text.c` letters from the PDF Reader's fonts (`/usr/share/sxread`); `tools.h` the tools' pictures. The picture `P` is one block, 3 bytes a pixel, or 1 when it is all grey (a scan: a third of the memory). Undo keeps 32 x 32 tiles, saved by `touch()` before a tool changes them; a command that makes a new picture keeps the old one whole. The oldest steps go when memory runs low, and a change that can't be kept says so. What a tool draws goes through `step_begin()` ... `step_end()`; only the tiles it touched are shown (`show_dirty`). The selected piece, a paste and a text float above the picture (`F`) and go into it when they are put down (`put_down()`, which every command calls first). Paste takes a picture from the clipboard, or else the one picture file that was copied, or else text, which starts the text tool. The view (`fb`) is made by `zoom_row`, 7 to 80 instructions a pixel, and a view is 170,000 pixels: `look_at` answers from a table for 4096 colours, and the screen's own colours and the greys, which must stay exact, take the slower `look_of`. A place in the view must come out the same whichever part of it is drawn, or a partial redraw leaves specks. At the laptop's speed (QEMU `-icount shift=8`) a 1024 x 683 photo opens in 15 s and shows in 1.5 s zoomed out or 2 s at full size; `sxpaint -T FILE` prints such times without a window. After a change to `files.c` or `deflate.c` read what it writes with Pillow: PNG and BMP must be exact, and a JPEG's error no greater than Pillow's at quality 90. After a change to the window: random clicks, drags and keys on a `-fsanitize=address,undefined` build under a headless sxwin, then a shot must equal one after everything is redrawn, undoing everything must give the first picture back, and redoing it the last. sxwin's button numbers for that are 1 left, 2 right, 0x10 middle. |
| `src/sxui/` | `libsxui.a` + `sxui.h`: the library for new programs, in one C call for each thing (`docs/Programming.md` is its guide). Built right after `sxwin` (`build.sh`) and put in the musl sysroot. The parts are `core.c` (windows, events, focus, painting), `layout.c`, `draw.c`, `basic.c` (labels, buttons, choices), `field.c`, `textbox.c`, `list.c`, `scroll.c`, `canvas.c`, `popup.c` (menus, drop-down lists, tips), `dialog.c`, `file.c` (Open, Save), `desk.c` (tray, Start menu, settings), `sound.c`; `ui.h` is what they share. See "The library for programs". `examples/`: `hello`, and `todo` and `timer`, which are Store packages only (`PKGDIR`, `PKGVERSION`, as the Music Player); their small icon is the one in the C file. `sxmsg` uses the library; the other programs of the desktop are older and draw for themselves. |
| `src/sxoffice/` | The Office programs, a Store package (`office`) only: `sxwrite` is the Word Processor for `.odt` and `.docx` (see "The Word Processor"), `sxsheet` the Spreadsheet for `.ods`, `.xlsx` and `.csv` (see "The Spreadsheet"), `sxshow` the Presentations for `.odp` and `.pptx` (see "The Presentations"). `office.h` says what the parts are that all of them use (zip, XML, letters, pictures, PDF), `app.h` what their windows share (the file, Save As, printing, the three buttons), `parts.c` a few things of the side panels, `doc.h` the Word Processor's parts, `sheet.h` and `grid.h` the Spreadsheet's, `deck.h` and `slide.h` the Presentations'. The Presentations' text is the Word Processor's: both have `layout.c`, `place.c` (letters on the screen), `odf.c` (text in LibreOffice's files), `wedit.c`, `finder.c`, `wdialog.c`. `icons.h` is written by `mkicons.py`, `fonts/` by `tools/mkofficefonts.py`; both outputs are kept in git. The Makefile's `install` makes the package, with a line `entry=NAME\|PROGRAM\|ICON` in `app.txt` for each program: `add_entries` in `sxdesk.c` makes a Start menu entry of each. |
| `src/sxsound/` | `sxsound` (from SX-ELKS): says what FM chip the kernel found, plays three chords or a desktop sound, `sxsound off` keys every note off (`rcK` runs it). |
| `src/sxpdf/` | `sxpdf`, makes a PDF of a text file (Courier, not embedded; UTF-8 or Latin-1 to code page 1252) or a picture, run by the Print window's "PDF file" entry and from the Terminal. JPEGs go in whole (`DCTDecode`) and PNGs without interlace or see-through parts as their own `IDAT` data (`FlateDecode` with `Predictor 15`), so nothing is decoded; the rest through `../sxview/stb_image.h` and a small deflate that only tries runs and the row above (`z_picture`). One line of output: `Saved NAME (N pages)` or the reason. Check a change by comparing `pdfimages -png` output with the original, and with `pdftotext -layout`. |
| `src/sxfetch/` | `sxfetch`, the System page's facts beside a picture of the laptop, like neofetch; `-n` (or output that is not a terminal) plain. The facts are `../sxdesk/sxinfo.h`'s. |
| `src/sl/` | `sl`, the steam locomotive (Toyoda Masashi's 5.03, ELKS's copy, as in SX-ELKS's Store; `LICENSE`), to look at how the Terminal refreshes: every step redraws the whole train, sent in one write (`curses.h` is a small stand-in that never compares with the screen; it writes from its own buffer to the terminal with `OPOST` off, because `printf` and the terminal's look at each character were a quarter of a step's work). 25 steps a second at most. `sl -t` prints the steps, time and steps a second it got, `sl -ft` without the 40 ms pause. |
| `src/sxmusic/` | The Music Player (`sxmusic`), SX-ELKS's, a Store package (`music`) only: its `install` puts `app.txt`, `bin/` and `lib/` (the songs from `mksongs.py`, kept in git, and `icon32.txt`/`icon16.txt`) in `$(PKGDIR)/music`, not on the card. Plays through `sxopl.h`. `build.sh image` writes its version, and every other package's (`tools/keepver.sh`, see "Versions and updates"); the package's `app.txt` only needs a `version=` line. A package may have 64 files at most (`MAXFILES` in `sxpkg.c`). Song names up to 63 characters on SX-Linux (`/data` has long names). Files plays a `.mid` with `/data/bin/sxmusic`. |
| `src/sxpkg/` | `sxpkg`, the package installer (from SX-ELKS): Store packages go to `/data/bin`, `/data/lib/<id>`, `/data/apps/<id>.app` (8.3 lower-case names, as on SX-ELKS); a `system=yes` package is the System Update, whose `sys/<path>` files replace `/<path>` (written beside, then renamed; names keep their case on SX-Linux) and whose `sys/boot/LINUX.NEW` becomes `/boot/LINUX` last, after the old kernel is copied to `/boot/LINUX.OLD` (FAT has no links; `boot: old` starts it). Files the same as the card's (the kernel against `/boot/LINUX`) are compared first and left alone (`same_body`), so only changed files are written. Version in `/etc/sxsys.ver`. While a package is copied, `/data/apps/<id>.new` lists its files, so that the next install can clear away one that was cut off (`left_over`). Plain files only (older sxpkg programs refuse anything else, so the update can't carry links): `build.sh image` lists the root's symbolic links (BusyBox and Dropbear commands) in `/usr/share/sxsys/links.txt`, and `rcS` makes the missing ones once for each `/etc/sxsys.ver` (`/var/lib/sxlinks`), with shell built-ins and `/bin/busybox` only. |
| `src/sudo/` | `sudo` (our own; BusyBox has none): the group `wheel` may run anything as root with its own password, good for 5 minutes per terminal session (`/run/sudo`); clean environment; logs to syslog. `-s`, `-i`, `-k`, `-n`. |
| `src/inputattach/` | Makes the COM2 touchpad a Linux mouse (BusyBox 1.36 has no `inputattach`). |
| `tools/mkfonts.py` | Writes `src/sxwin/fonts.h` from Microwindows' compiled fonts and Linux's VGA font (`tools/mkfonts.py MICROWINDOWS_SRC work/gray386linux/src/linux-3.7.10 > src/sxwin/fonts.h`). The output is kept in git. |
| `tools/mkpdfdata.py` | Writes the PDF Reader's `names.h` (letter names and encodings) and `fonts/*.ttf` (Liberation and DejaVu cut down to the letters a PDF can name, no hints, no names) with fontTools. The output is kept in git; `fonts/LICENSE` is written by hand. |
| `tools/mkofficefonts.py` | Writes the Office programs' fonts (`src/sxoffice/fonts`) with FreeType and fontTools: a `.sxf` for each family, with the four styles as black and white pictures of the letters at 6 to 26 pixels, drawn with the fonts' hints or FreeType's, and the fonts themselves cut down (one file for all, because of sxpkg's 64 files). Its header says where the fonts come from (Ubuntu packages, npm packages of Google's fonts); with names behind the folder it makes only those. Fonts that FreeType hints itself come out bold at 14 to 20 pixels, so their outlines are made thinner first (`hinted`); look at each size of a new font. A new family also needs a line in `families[]`, `known[]` and perhaps `font_list[]` in `font.c`. The output is kept in git; `fonts/LICENSE` is written by hand. |
| `tools/mkimage.sh` | Makes the 256 MB card image from the staged root and the kernel. Writes `/etc/sx-version` (git describe) and `/etc/sxsys.ver` (the System Update version, a commit's time, UTC, `yymmdd.HHMM`; see "Versions and updates"). |
| `tools/keepver.sh` | Decides what the laptop has to update: a package that is byte for byte the last nightly's keeps its version (see "Versions and updates"). `tests/keepver.sh` checks it. |
| `tools/mksysupdate.sh` | Run by `build.sh image`, in two steps (`files`, then `pack` once the version is known): `out/sxsys.txt`, the Store's notes (`VERSION\|title` per change, newest first: each first-parent merge's commits with the merge's time, so a change shows if it reached `main` after the card's version; `Docs:`, `CI:`, `Build:`, `Tests:` titles left out, and commits that changed only a Store package, `notes_paths`; CI's checkout keeps the whole history for it; outside `sxsys.tar`, since sxpkg refuses anything there but `app.txt` and `sys/`), `out/sxsys.tar`, the System Update (every plain file of the staged root except `/etc`, plus `rcS`, `rcK`, `inittab`, `profile`, the kernel as `sys/boot/LINUX.NEW` and `SYSLINUX.CFG`), and `out/sx-linux-store.tar.gz` holding it and the Store packages (`out/<id>.tar`, the Music Player), which CI uploads to the nightly release; `store-server.py --github` takes every `.tar` and `.txt` in it. |
| `tools/store-server.py` | The store server for a PC (from SX-ELKS): serves the Store's packages (`index.txt`), keeps each user's backups with their password (see "Backups"; `tests/backup-server.py` checks it), `--github` fetches `sx-linux-store.tar.gz` from the nightly, `--print` prints. Port 8386. `GET /options.txt?printer=P` gives the printer's choices, one line each, `KEY|Label|default|value=Label|...`: an IPP Get-Printer-Attributes to `ipp://localhost/printers/P` (cupsd), or, for a queue CUPS made by itself from DNS-SD, to the printer (its address from `avahi-browse -rpt`); `print-scaling` and `number-up` always, since CUPS does them for any printer. The `o=` options and `pages=` of a print are checked against that list before they reach `lp -o ... -P`. CUPS takes a job and only then stops the printer's queue (no printer, or `cups-pki-changed`: an `ipps` printer's certificate differs from the one saved in `/etc/cups/ssl`, after a firmware update or reset), so the server reads `lpstat -l -p` before `lp` and for up to 8 s after, and answers the laptop with the reason instead of "Sent". On Josh's Pi only removing the saved certificate and restarting `cupsd` fixed it; `sudo lpadmin` answered "Forbidden" there, and its Brother queue is one CUPS makes by itself (`printers.conf` is empty), which `lpstat -p` shows only once something was printed. `--scan [URL]` scans through eSCL (AirScan): scanners from `--scan URL`, DNS-SD (`_uscan._tcp`, `_uscans._tcp` with `rs=` from the TXT record) and `http://HOST/eSCL` for each CUPS device URI's host, checked with `GET ScannerCapabilities`; `GET /scanners.txt`, `GET /scanopts.txt?scanner=S`, `POST /scan?scanner=S&o=...&pw=&ph=` (answers `Scanned N pages`, `file|bytes` lines, `preview|file.pgm`), files kept in `FOLDER/scans`. `ScanSettings` elements go in the eSCL schema's order (`Version`, `ScanRegions`, `InputSource`, `ColorMode`, `DocumentFormat`, `DocumentFormatExt`, `X/YResolution`, `Duplex`). A feeder request has no `ScanRegions` and no `DocumentFormatExt`, only `Duplex` (true or false): Josh's Brother DCP-L2640DW scanned the glass when a feeder request had them (as sane-airscan sends it; the element order made no difference) and pulled the page in without them. The glass gets the chosen size as a region and `DocumentFormatExt` if the scanner lists it. 1 s between feeder pages (sane-airscan's Brother quirk). To try a scanner by hand: `curl -si -X POST -H 'Content-Type: text/xml' --data-binary SETTINGS http://PRINTER/eSCL/ScanJobs`, then `curl -o p.jpg LOCATION/NextDocument` straight away (the scan starts there, and the scanner answers 503 to a new job until then). It always asks the scanner for JPEGs and makes the PDF itself (DCTDecode, no packages); only the preview needs Pillow. LAN requests go through `ProxyHandler({})`: a proxy in the environment would otherwise get them. Print preview (`--print`): `PUT /preview/NAME` with a print's query plus `pw`/`ph` runs `cupsfilter -p PPD -m application/vnd.cups-pdf` with the same `-o` choices (`-P` becomes `page-ranges`) and `pdftoppm -gray -scale-to-x` (by height if the page is taller than the box); answers `N pages of M` and `page|NAME.pgm` lines, fetched with `GET /previews/NAME.pgm`, kept in a temporary folder for 15 minutes. cupsfilter needs a PPD (without one it looks for `laserjet.ppd` and fails): the queue's `/etc/cups/ppd/P.ppd` when readable and no paper is known, else one written for the chosen or default `media` (its size from the IPP name, 12-point margins). Landscape: never `-o landscape` for a finished PDF: cups-filters 1.x (1.28, for one) turns it twice, so that it comes out upside down on an upright sheet, and 2.x shrinks it and lays it on its side. A PDF with wide pages is printed right by both without any option, so `lay_out` makes one of the file first: a PDF's pages go on the other sheet with `pdftocairo` (which swaps `-paperw` and `-paperh` for pages that are wide), a text or a picture through `cupsfilter` with a PPD whose paper lies sideways (`orientation-requested=3`, or 1.x turns a wide picture). The printed sheets are always upright with wide pages lying in them: `turns` says how the preview's pictures must be turned to be read, and `number-up-layout=btlr` gives wide pages the right order on a sheet. Check a change with both versions of the filters, all of 1, 2, 4, 6 and 9 a sheet, and a PDF with pages of both kinds. |
| `tools/mksdk.sh`, `tools/sdk/` | The kit for writing programs on a PC, `out/sx-linux-sdk.tar.gz` (nightly release): `sxcc` (the PC's gcc with musl, our libraries and libgcc from the kit, so no gcc-multilib), `sxicon` (a picture to icon letters), `sxpreview` (Python: runs the card's own i386 `sxwin` headless with `sxdesk`, and shows it on a page at 127.0.0.1 under a name that can't be guessed; mouse, keys and pictures go through `sxwtest remote`), the guide and the examples. With `SXWIN_HEADLESS` set, sxdesk's Shut Down only ends the desktop, or a preview run as root would switch the PC off. |
| `tools/mkpkg.sh` | Makes a Store package (`app.txt`, `bin/`, `lib/`) for sxpkg; its header lists the lines of `app.txt`. |
| `tools/flash-card.sh` | Josh's card writer: downloads the nightly (or takes an image), finds removable cards (never a system disk), asks for the card's name, unmounts, writes, reads back with `cmp`, adds the ext4 `/data`, ejects. A plain file as `--device` stands in for a card in tests. |
| `tools/serial-log.sh` | Shows and saves the laptop's COM1 output (kernel messages, 115200 baud) on a PC with a USB null-modem cable, a time in front of each line. |
| `tests/qemu-run.py` | Boots a kernel in QEMU with an HMP monitor (keys, mouse, screenshots). |
| `tests/backup-server.py` | Checks the backup part of `store-server.py` on a free port, as a laptop and as a stranger. Run it after a change there. |
| `tests/fake-escl.py` | A pretend eSCL scanner (Pillow): a glass and, with `--feeder N`, a document feeder with N pages; `--busy` answers 503. For `store-server.py --scan http://127.0.0.1:8399/eSCL`. |
| `tests/sxui/` | Random clicks and keys for the library sxui on a PC: `run.sh [ROUNDS] [SEED]`, about a minute (see "The library for programs"). |
| `tests/sxoffice/` | Random changes, clicks and keys for the Office programs on a PC: `run.sh [ROUNDS] [SEED] [DOCUMENT...]`, about four minutes. `edits.c` changes documents, `sheets.c` spreadsheets and `slides.c` presentations without a window. |
| `tests/ch375/` | A CH375B model for QEMU (`ch375.c`, an ISA device backed by a raw stick image) and `build-qemu.sh`, which builds a QEMU with it and with `tests/m6117/` (the M6117 chipset's watchdog). Both from SX-ELKS. Stock QEMU has no CH375, so this is how the USB driver is tested. |
| `docs/` | `Todo-List.md`, `Programming.md` (the guide for writing programs; it is in the kit too: a change to `sxui.h` belongs there as well), and `images/` with the guide's picture and the README's screenshot: the nightly in QEMU, taken with the monitor's `screendump` (640x480, a PNG of 16 colours), with a made-up user. Take a new one when the desktop's look changes. |
| `.github/workflows/build.yml` | CI: builds the image on every push that changes something besides documentation (`paths-ignore`: `**.md` and `docs/**`, so README, AGENTS.md and `docs/Todo-List.md` edits don't use Actions minutes; Actions > build > Run workflow builds by hand) and keeps `sx-linux.img.gz` and `sx-linux-store.tar.gz` as the run's artifacts (a branch's Store packages can be tried with `store-server.py --github file://...`); on `main` a second job, `publish`, puts `sx-linux.img.gz`, `LINUX` and `sx-linux-store.tar.gz` (the System Update) in the `nightly` release. A newer push stops the build of an older one on the same branch, but never `publish`: two uploads at once, or one cut off, leave a mixed or incomplete nightly. |
| `work/`, `out/` | Build tree and output. Git-ignored. |

## Building

```sh
sudo apt-get install gcc-multilib flex bison bc autoconf mtools dosfstools \
    syslinux syslinux-common fdisk e2fsprogs fakeroot
./build.sh               # everything, about 2 minutes after the first run
./build.sh userland      # after changing rootfs/, src/ or the BusyBox config
./build.sh kernel        # after changing the kernel config or patches
./build.sh image         # only the card image
```

- The kernel needs **GCC 4.9**; newer GCCs can't build Linux 3.7. Set
  `KERNEL_CC`, or have nix: `build.sh` git-fetches the pinned nixpkgs and
  runs `nix-build -A gcc49` (from the binary cache). GitHub archive
  tarballs are blocked in cloud containers; git fetches of a commit work.
- Everything that runs on the laptop is built with the host GCC and
  `-m32 -march=i386 -mtune=i386 -fcf-protection=none -fno-pic -Os` against
  musl. `build.sh` writes `musl-*` wrapper scripts (`as --32`,
  `ld -m elf_i386`) and patches `musl-gcc` (`-m32`) and its specs
  (`-m elf_i386`). Write wrappers as new files: writing through a symlink
  to `/usr/bin/as` once replaced the host assembler with a script that
  called itself.
- `merge_config` replaces a symbol's line instead of appending, because
  BusyBox's kconfig ignores a second assignment ("trying to reassign").
- Programs are static for now. `build.sh` passes `-static` through each
  `src/*/Makefile`.
- The same sources give the same files, byte for byte, so the System
  Update can leave unchanged files (above all the kernel) alone:
  `input_time` in `build.sh` gives the time of the last commit that
  changed a part's inputs, which the kernel (`KBUILD_BUILD_TIMESTAMP`,
  with fixed `KBUILD_BUILD_VERSION`, `_USER`, `_HOST`) and BusyBox
  (`SOURCE_DATE_EPOCH`) stamp instead of the build's time. Don't add
  `__DATE__`, `__TIME__` or the build's path to anything on the card.
  Check: two clean builds give the same `out/LINUX` and the same
  `sha1sum` of every file in `work/rootfs`. (An incremental kernel build
  over objects from other sources differs; CI always builds clean.)
- `src/sxwin` is built first: its `install` puts `libnano-X.a` and
  `nano-X.h` in the musl sysroot (`SYSROOT`), where desktop programs find
  them with `-lnano-X`.
- `build.sh userland` runs `make clean` in each `src/*` first, because a
  host test build there leaves 64-bit objects the musl link can't use.
- The root file system is ext4 made by `mke2fs -d` (needs e2fsprogs 1.43+)
  with the features Linux 3.7 can't mount turned off (`metadata_csum`,
  `metadata_csum_seed`, `orphan_file`, `64bit`, `huge_file`). The files
  must belong to root: `mkimage.sh` uses `fakeroot` when not run as root.

## Versions and updates

The Store offers an update when a package's version isn't the one on the
laptop. An update takes minutes there, so only what changed may get a new
version (Josh, 2026-12-25).

- `build.sh image` compares each Store package, and the files of the System
  Update, with those in the last nightly (`SX_PREV_STORE`, which CI
  downloads; by default the bundle in `out/` from the build before). The same
  bytes keep their version, anything else gets the commit's time
  (`tools/keepver.sh`). `/etc/sxsys.ver` on a new card is the System Update's.
- Don't go by which source files changed. Until 2026-12-25 a package's
  version was the time of the last commit to its sources or the shared
  libraries, and the system's that of the last commit at all: a change to the
  Word Processor brought updates for everything.
- So nothing in a package or the system may differ from build to build: no
  build time, commit or version except in `app.txt`, `/etc/sxsys.ver` and
  `/etc/sx-version`.
- A change to `src/sxui`, `src/sxwin` or a shared header still reaches the
  programs that have the changed code in them, and these do need the update.
- The runner's compiler writes its own version into every program, so a new
  one means an update for everything, once.
- A new Store package's folder also goes in `notes_paths` in
  `tools/mksysupdate.sh`, or the System Update lists its changes as its own.

## Card layout

16 heads, 63 sectors a track, as the Book386 BIOS sees the card with LBA
off.

| Sectors | What |
| --- | --- |
| 0 | MBR with SYSLINUX's `mbr.bin` |
| 63 - 65519 | Partition 1, FAT16 `SXBOOT`, `/boot`: `LINUX` (the kernel), `SYSLINUX.CFG`, `ldlinux.*` |
| 65520 - 524159 | Partition 2, ext4 `sxroot`, `/` |
| 524160 - end | Partition 3, ext4 `sxdata`, `/data` (added by `flash-card.sh`; FAT32 `SXDATA` on cards written before 2026-12-22) |

`/data` was FAT32 so that any PC could read it; Josh chose a Linux file
system (2026-12-21) because FAT keeps no owners, so only one user's home
could be there. `rcS` tries ext4 first, then FAT32: old cards must keep
working, since a System Update can't change the partition.
`flash-card.sh` names every ext4 feature itself (`-O none,...`): only
those 3.7 has, whatever the PC's `mkfs.ext4` turns on, and no
`uninit_bg`, or the laptop would write the inode tables in its first
hours.

The BIOS (and so SYSLINUX) only reaches the first 504 MB with LBA off;
keep `/boot` there. Linux reads the whole card through `pata_legacy`.

## How the system starts and stops

- SYSLINUX loads `LINUX` with `root=/dev/sda2 rw`. `devtmpfs` is mounted
  on `/dev` by the kernel; there is no initramfs.
- BusyBox init runs `rcS`: `/proc`, `/sys`, devpts, tmpfs on `/tmp`
  (2 MB) and `/run`, `mount -a` (`/boot`), `/data` if present,
  `inputattach` for the touchpad (not when `/etc/sxdesk.mouse` says
  `ps2`; `touchpad` unbinds the i8042 AUX port through its serio
  `drvctl`), `sxnet start` (see "The network"), `ntpd` (not when
  `/etc/sxdesk.nettime` says `off`), `syslogd` (to `/tmp/messages`, so
  the card isn't written), `telnetd -l /bin/login`,
  FTP through `tcpsvd`, `dropbear -R -B`.
- tty1 runs `sxstart`: `rcS` writes `/tmp/.autodesk` unless the kernel
  line has `desktop=off` (`boot: text`); `sxstart` removes it and runs
  `sxwin -p sxlogin` (the sign-in window, as root), then, when the
  display server is stopped and every time after, `getty` (a text
  login). tty2 and tty3 are `getty` logins too (Ctrl+Alt+F2 from the
  desktop: sxwin switches consoles itself, see "The display server").
- Shut Down in the desktop: root's desktop runs `poweroff` / `reboot`; a
  user's can't, and ends with status 10 or 11 instead, and `sxlogin`
  (root) runs them. init's TERM ends sxwin, which puts the text console
  back (through a new file of the console, see the display server's
  pitfalls) and the shutdown messages and "System halted" show.
- The clock is UTC. `/etc/TZ` (a POSIX TZ string, read by `profile`) sets
  the local time for the shell and the desktop. Settings writes it (e.g.
  `EST5`, `EDT4` with its summer time box) and leaves UTC alone when the
  zone changes; SX-ELKS moved UTC instead, to keep the clock face. A
  zone with rules, written by hand (`EST5EDT,M3.2.0,M11.1.0`), works
  too: read it into `TZ_SIZE` bytes (`sxconf.h`), since one cut short
  is still a valid zone, but an hour off for part of the year.
- The shell is BusyBox's ash. A login shell (the Terminal, ssh, a text
  console) reads `/etc/profile`, `~/.profile` and then the file named in
  `ENV`; another interactive shell only that one. It never looks for
  `~/.bashrc` by itself: `/etc/profile` sets `ENV` to it. `alias` and `[`
  are built-ins of ours (`config/busybox.fragment`).
- The clock interrupt comes 100 times a second (`CONFIG_HZ`): one is
  about 2,700 instructions, and gray386linux's 250 took a sixth of the
  laptop's time, whatever it did. So sleeps, `poll()` time-outs and
  `msleep(1)` end on a 10 ms step, up to 10 ms late (`msleep(1)` takes
  10 to 20). Something that repeats keeps a plan of when each step is
  due, as `cycle()` in `src/sl/sl.c` does, or every step gets longer.
- `reboot`/`poweroff` run `rcK` (TERM to everything, `umount -a -r`).
  `poweroff` ends at "System halted"; the laptop is then switched off by
  hand. `rcK` runs `sxsound off` (`src/sxsound`, SX-ELKS's) after the
  TERM: the FM chip holds a note until it is keyed off, even through a
  restart. (The kernel's driver also lets go of a program's notes when it
  ends, see "The FM chip".)
- The kernel restarts with `reboot=bios,warm`: a soft jump back into the
  BIOS, like DOS's Ctrl+Alt+Del. Every hard reset (keyboard controller,
  the M6117 watchdog, a triple fault) can leave this AMIBIOS hanging
  after "Pri Master" on the next boot, until the laptop is switched off
  and on. Linux's own jump into the BIOS (`arch/x86/realmode/rm/reboot.S`)
  set CR0's 486 cache bits (CD, NW) and ran `wbinvd` if they read back
  set. The 386's unused CR0 bits read back as 1 (the Book386 reads
  `fffffffb`), so `wbinvd` always ran; on a 386 it is an invalid opcode,
  and with the real-mode IDT loaded that is a triple fault. So every
  restart was a hard reset and hung now and then, more often as time went
  on. `patches/linux/0004` leaves the cache bits alone and runs no
  `wbinvd`: this fixed the hang (Josh, 2026-12-18: 10 of 10 restarts,
  and every restart from the desktop).
- **No 486 instructions in anything that runs on the laptop**, above all
  in kernel, real-mode or assembly code: the trap emulator only handles
  user programs. QEMU's oldest CPU is a 486, so it can't show this kind
  of bug; 86Box or the laptop can.
- Hardware facts found on the way: the BIOS clears all memory on a
  `reboot=bios,warm` restart too, and the clock resets whenever the
  laptop is switched off (see the RTC row below), so the laptop can't
  tell after a boot whether the last restart hung.
- `patches/linux/0003` adds `sxskip=` (floppy, parport, rtc, eisa,
  i8042, ne, fb, serial, ata2 = pata_legacy's 0x170/IRQ 15 probe; `usb`
  from patch 0005, `snd` from 0006) to keep drivers from starting, for when a driver is
  suspected of trouble: type it after a label, e.g. `boot: sx sxskip=usb`.
- Every kernel line has `console=ttyS0,115200 console=tty0`: kernel
  messages go to COM1 too, and `/dev/console` stays the screen (the last
  `console=` wins). The BIOS prints nothing to the serial port.

## User accounts

Josh chose (2026-12-19) a sign-in window at every start, with root's
password and the first user made on the first start.

- `sxlogin` (src/sxdesk) runs as root under sxwin. With root's shadow
  password empty, or no account with uid 1000-59999, it shows Set Up:
  root's password (only when empty), full name, user name, password. The
  account files are `sxacct.h`'s, which `sxusers` shares: `/etc/passwd`,
  `/etc/shadow` (0600) and `/etc/group` are written beside, then
  renamed: uid 1000 up, primary group `users` (100), administrators are
  members of `wheel` (10), home `/home/NAME`. Set Up copies root's per-user
  settings (`/etc/sxdesk.icons`, `sxfiles.panes`, `sxedit.wrap`) into the
  home, so an updated card keeps its desktop. `/etc/sxlogin.last` holds
  the last user name.
- Passwords are `$5$rounds=1000$` (SHA-256 crypt). musl's default 5000
  rounds are about 55 million instructions (~9 s on the 386SX, callgrind
  on the i386 build); 1000 rounds about 21 million (~3 s: musl also
  hashes a test key on each call). BusyBox `passwd` uses sha256 with
  5000 (`CONFIG_FEATURE_DEFAULT_PASSWD_ALGO`); both are read by
  `crypt()`.
- The session: `sxlogin` forks, `initgroups`/`setgid`/`setuid`, a clean
  environment (HOME, USER, SHELL, PATH, TZ from `/etc/TZ`, the socket),
  and runs `sxdesk`, then waits; the window comes back when it ends.
- What a user's desktop needs root for goes through setuid programs,
  whose mode `rcS` sets at every start (a System Update or a restore writes
  them as plain files, and `strip` drops the bits): `sxstore`, `sxpkg` and
  `sxformat` are 4750 root:wheel, for administrators; `sudo`, `sxusers`,
  `sxbackup`, `sxset` and `sxmount` are 4755, for everybody.
- `sxmount` mounts and ejects the USB stick for `sxusb.h`, and prints `OK`,
  `RO` or the reason: not the exit status, which a program's SIGCHLD
  handler may take. A FAT stick has no owners, so it is mounted as the
  caller's, and mounted again when the next user opens it, unless it is in
  use. A new, empty ext2 stick's top folder is root's: it is made 1777.
  Setuid programs see the user's `getuid()`: code that asks "am I root"
  must ask `geteuid()`.
- Settings (Josh, 2026-12-24: every user has their own look): wallpaper,
  colours, title bars, Terminal look, sounds and what a window drag shows
  belong to a person: `save_pref()` writes `~/.NAME`, `load_pref()` reads
  it or, as long as the user has none, `/etc/NAME`, which only root's own
  Settings (or `sudo sxset`) writes. So Backup has them with the home. The
  clock, the network and the choice of mouse are the computer's:
  `page_there()` hides those pages from a standard user, and `installed()`
  in `sxdesk.c` the menu items and buttons that lead there. `who_is_it()`,
  first in `main()`, gives root up, for good unless an administrator runs
  it; then `as_root(1)` goes around each thing that needs it. A new setting
  must be put on one of the two sides.
- `/data` (ext4) is root:users 1775, and `music` and `trash` in it are
  1777 (and `scans` on cards from before 2026-12-23, when scans went
  there): every user may add files, only the owner removes them.
  `bin`, `lib`, `apps` (the Store's programs, on everybody's PATH) and
  `home` are root's. `rcS` makes them so, and again after a restore from
  a FAT32 card, where all of `/data` was uid 1000's. A FAT32 `/data` is
  mounted `uid=1000,gid=100,umask=022`: the first user owns it, root
  writes anyway.
- `/trash` is 1777, and so is `/tmp` (`mode=1777` on its tmpfs: without
  it a user's Text Editor couldn't make its swap file, nor Files its
  clipboard).
- In `/trash` and `/data/trash` each user has a folder `uUID` (0700), which
  Files makes. In the shared, sticky folder nobody but root can remove the
  folder itself or what somebody else owns, so Empty Trash failed there.
  What a user had in the shared folder moves to theirs when they sign in
  (`trash_adopt`). An account deleted with its files loses its Trash too,
  or the next account with that number would get it.
- Homes are `/data/home/NAME`, with `/home/NAME` a link to it
  (`home_dir`, `make_home`, `home_path` in `sxacct.h`), mode 0755, or 0700 without
  "Others may look". With a FAT32 `/data` (`data_owners()` says no) only
  uid 1000's is there and anyone else gets a real `/home/NAME` on the
  root partition; `rcS` moves such a home to `/data` once that is ext4.
  `free_id` never gives a new account a uid that a home folder left
  behind still has.
- `sxusers` (User Accounts; `sxusers PATH` is the Permissions window) is
  setuid root, 4755, since every user may change their own password. It
  gives root up first of all in `main()`; only `as_root(1)` takes it
  back, around single calls, and `with_password()` asks for the user's
  own password first (good for 5 minutes; root isn't asked). Someone who
  isn't in `wheel` can only change their own password and their own
  files' permissions. A switched-off account has `!` before its hash and
  `/bin/false` as its shell, so ssh keys don't get in either. Deleting
  an account whose programs still run is refused.
- `rcS` sets `protected_hardlinks` and `protected_symlinks`: 3.7 has
  them off, and with more than one user a hard link to `/etc/shadow` or
  a link planted in `/tmp` would matter.
- To try it on a PC: build with `-DHOSTTEST -DSYSROOT=\"/tmp/sxl\"` as for
  the sign-in window (see the end of this file); `SXUSERS_UID=1000` says
  who runs it.

## Backups

Josh chose (2026-12-24): each user has their own backups, a standard user
saves only their home, an administrator picks parts, and a password keeps
one user's backups on the PC from the others.

- `sxbackup` is setuid root for everybody (4755). `bk_whoami()`, first in
  `main()`, gives root up for good unless the user is root or in `wheel`,
  so for a standard user the kernel draws the line. Everybody may back up
  to a USB stick too. The parts (`BK_ME`, `BK_HOMES`, `BK_ETC`, `BK_PROGS`,
  `BK_FILES`) and their letters are in `bkfiles.h`; `place()` says which
  part a path belongs to, for saving and restoring alike. `never()` lists
  what stays out: the start-up scripts and version files in `/etc`, the
  Trash, the backup keys. A new system file in `/etc` that a System Update
  brings belongs there too.
- An administrator's Backup is root inside other users' folders. Open
  nothing by its whole path there: `openat()` from the folder above with
  `O_NOFOLLOW`, or a user's link leads root to `/etc`. A restored file is
  written beside the old one and renamed. Extra mode bits (setuid) don't
  come back.
- In the tar a home is always `home/NAME`, and each entry names its owner:
  on a card with other numbers the files go to the account of that name
  (`new_id`). Older backups have `data/home/NAME`, the `/home` links and
  `root` as every name; `place()` and `new_id()` read both. A folder that is
  there already keeps its owner and mode, except a home itself.
- When the accounts come back (`/etc/passwd`, `/etc/group`) and give a user
  another number, `new_ids()` moves that user's files that are on the card
  already to the new number: without it they would belong to whoever has
  the old one now.
- A backup's name is `YYMMDD-HHMM_LETTERS` on the server, at most 24
  characters (`BACKUP_NAME`), with `-USER` behind it on a USB stick. No
  letters: from before the parts, so everything.
- Server: `/backups/USER/list.txt`, `/backups/USER/NAME.tar` (PUT, GET,
  DELETE) and `POST /backups/USER/adopt`, kept in `backups/users/USER/`.
  The laptop sends `X-Backup-Key`, SHA-256 crypt of the password with the
  user's name as the salt, so that it comes out the same on a new card; it
  is kept in `~/.sxbackup.key` (root: `/etc/sxbackup.key`). The server keeps
  a salted hash in the user's file `password`, takes the first key it gets
  when there is none, and answers 401 a second late to a wrong one. HTTP
  isn't encrypted: this keeps users apart, not somebody who listens on the
  network.
- `backups/` must never go out as plain files: `send_head` refuses all of
  it, however the path is spelled.
- The older way without users (`/backup/NAME.tar`, `/backups.txt`) stays for
  laptops not updated yet. An administrator's Backup offers to take such
  backups over (`adopt`).
- An older store server answers 404 to `list.txt`, and Backup says so. A
  change to the laptop's side of this must keep working with the server of
  the version before, or say what to do.

## The network

- `/etc/sxnet.conf` (`src/sxdesk/sxnetconf.h` has the names) says DHCP or
  an address by hand; without it, DHCP. `sxnet start|stop|restart`
  applies it: `rcS` at start-up, Settings > Network after a change (as
  root, with a clean environment).
- The NE2000 can't tell whether a cable is in. So the desktop asks the
  router: `net_poke()` sends it a byte on UDP port 9, for which Linux
  needs its hardware address (ARP), and `net_info()` looks in
  `/proc/net/arp` for the answer. `sxnet` makes Linux ask again after
  10 seconds (`base_reachable_time`), so the tray's icon follows a pulled
  cable within about half a minute.
- QEMU: `set_link n0 off` (the netdev's id) in the monitor pulls the
  cable, `on` puts it back.

## The FM chip (ALSA)

- The kernel's `snd-adlib` (`patches/linux/0006`; about 34 KB of kernel)
  finds the OPL3 at 0x388 and gives `/dev/snd/hwC0D0`, made 0666 by
  `rcS`. Programs use it through `src/sxdesk/sxopl.h` (`opl_start`,
  `opl_voice`, `opl_key`, `snd_play`) with the `SNDRV_DM_FM_IOCTL_*`
  ioctls of `<sound/asound_fm.h>`. Nothing on the card writes the
  chip's ports itself.
- The driver puts an OPL3 in its 18-voice mode at start-up, where a
  voice is silent unless its left and right bits are set, and it only
  sets them after `SET_MODE` 3: `opl_start` does that.
- Our patch lets several programs open it at once (upstream: one, and a
  close resets the chip) and, when one closes it or ends in any way,
  keys off the notes it holds that would sustain. Notes that fade by
  themselves (the desktop's sounds) ring on. The Music Player uses
  voices 0-8, the desktop's sounds 9-17.
- QEMU: `-audiodev wav,id=a0,path=F.wav -device adlib,audiodev=a0`. Its
  chip is an OPL2 that looks like an OPL3, and voices 9-17 land on 0-8
  there. The WAV's header is written only when QEMU ends: read the
  samples after byte 44 (44.1 kHz, stereo, 16 bit).

## The display server (sxwin)

Josh chose our own server over Nano-X (2026-12-16). Programs use the
Nano-X calls (`Gr*`, `GR_EVENT`, `MWKEY_*`) from our `libnano-X.a`, so
SX-ELKS programs port with small changes; the server underneath is new.

- Start it with `sxwin -p PROGRAM ARGS`: it runs the program and ends
  when that program ends. Ctrl+Alt+Backspace stops it; Alt+F4 closes the
  active window.
- Consoles (`input.c`): sxwin's console is in `VT_PROCESS` mode, so
  Ctrl+Alt+F1..F6 (`VT_ACTIVATE`; the keyboard is raw, so the kernel
  doesn't see them) make the kernel ask first (SIGUSR1) and say when
  it is back (SIGUSR2). The handlers only write to a pipe the main loop
  polls. Going: `screen_suspend` closes `/dev/fb0` (vga16fb puts the
  text mode back), then `VT_RELDISP 1`; while away nothing is drawn and
  the mouse is ignored, but programs draw into their pictures as ever.
  Back: `VT_ACKACQ`, `screen_resume` reopens it and paints everything.
  `/dev/fb0` must be opened `O_CLOEXEC`: vga16fb restores text mode
  only when its last user closes it, and the programs sxwin started
  held it open, so the other console stayed in graphics (its text
  memory reads `0xFF`, the screen is black).
- `GrArea(..., MWPF_PALETTE)`: one byte a pixel, the 16 colour numbers
  of `sx_palette` in `common.h` (`SX_AREA`, `pic_area`), sent in bands
  of about 16 KB. The Image Viewer draws with it. `pic_area` turns 8
  pixels at a time into a byte for each plane (a table of 16 longs), 6
  instructions a pixel; it was 32.
- Every top-level window (a child of the root) and the root have a
  *picture*: four planes in the screen's byte alignment (`struct pic`).
  Drawing goes into the picture (children through clip lists), and only
  the damaged parts of the screen are painted from the pictures. A covered
  window never redraws itself when uncovered: the server has its pixels.
- A move by a multiple of 8 pixels with both places fully on screen is a
  VGA latch copy (write mode 1); a title-bar drag snaps to 8-pixel steps
  sideways for that reason.
- A title-bar drag moves an XOR outline (`scr_outline`, as for resizing)
  and the window jumps there on release, as on SX-ELKS. Moving the whole
  window at every step smeared on the laptop's LCD panel (its pixels
  change slowly), which Josh found hard to look at (2026-12-16).
  Settings > Mouse brings the live drag back for a user: their desktop
  tells the server (`SxFullDrag`). `SXWIN_FULLDRAG=1` (or `0`) in sxwin's
  environment wins over that; `sxwtest bench` measures live moves either
  way.
- Frame edges (`frame_edges` in `wm.c`): the 3-pixel border, plus 16
  pixels along an edge from each corner for the diagonal resize. The
  pointer's shape (`screen_set_pointer`: the arrow or one of four resize
  arrows, each with a hot spot) follows `wm_pointer` on every mouse event
  and stays as it was for the whole of a resize. Headless shots show
  the pointer with `SXWIN_SHOTPTR=1`.
- Maximized and snapped windows keep their old place in `rx`..`rh`. A
  title drag of either restores that size once the pointer has moved 4
  pixels, under the point where the button went down. A title drag that
  reaches x 0 or 639 shows the half's outline and snaps there on release
  (`snapped` 1 or 2); a whole-window drag stops moving the window while
  that outline is up, since a latch copy would copy the XOR outline too.
  `is_snapped` checks the geometry is still a half's, so anything else
  that moved the window ends it. Two snapped windows that meet share the
  inner edge: a resize there resizes both, each kept at least `MINW`.
- `GrClearArea` on a frame redraws the frame (`wm_draw`) instead of
  filling it: Settings does that to every window after a new colour
  scheme (`GrSetSysColor`), as Nano-X's window manager did.
- Clients choose their own window ids (`(slot+1) << 20` upwards, from the
  HELLO reply); the server's frames start at 2. GCs and fonts live in the
  client, and each drawing request carries its colours and font, so
  drawing never waits for a reply. Only calls that return something
  (`GrGetWindowInfo`, `GrGetSysColor`, ...) wait.
- Copied Nano-X behaviour that programs rely on: the first child is on
  top; the implicit mouse grab goes to the first window up the tree that
  selects both `BUTTON_DOWN` and `BUTTON_UP`; the wheel is a
  `BUTTON_DOWN` with `MWBUTTON_SCROLLUP/DN` that only reaches windows that
  select `GR_EVENT_MASK_WHEEL`; a minimized window is a frame that is
  unmapped with its client still mapped (sxdesk's taskbar uses this);
  `GrGrabKey` hotkeys work (Ctrl+Esc sends `MWKEY_LMETA`).
- Not Nano-X's: when the window with the keyboard is closed, minimized or
  hidden, the one behind it becomes active (`focus_next` in `win.c`): the
  top framed window still shown, and in it the child that had the keyboard
  last (`keys`), such as a dialog; with none left the bottom window, the
  desktop. So a program doesn't pass the focus on when it closes a window.
  One that wants it back in a certain place (sxdesk after a menu:
  `give_back_focus`) must set it *before* it destroys its own window, or a
  title bar lights up for nothing. The repeats of a key that was held
  while the focus moved this way are dropped (`held` in `input.c`), so one
  Enter or Alt+F4 doesn't go on into the next window.
- A frame remembers which window in it had the keyboard last (`keys`), and
  `typed_in` gives it back to that one: after a click on the window, in
  `focus_next`, and for `GrSetFocus` with the frame's id, which sxdesk's
  taskbar uses. With the program's window id a dialog open in it would lose
  the keyboard. The other way round, `GrGetFocus` may answer with a dialog
  inside a window: `focus_task` in `sxdesk.c` finds the window it is in.
- Four fonts (`sx_fonts[]` in `common.h`; a request's font is its index,
  a GrCreateFontEx id is the index + 1): `System` (Microwindows'
  winFreeSansSerif 11x13, MPL/GPL), `SystemFixed` (X 6x13, public
  domain), `SystemBold` (winFreeSystem14x16, for large title bars,
  `SxTitleFont(1)`) and `Fixed8x16` (Linux's VGA font, GPL, for the
  Terminal's large text). Text is Latin-1; UTF-8 strings are converted.
  `mkfonts.py` moves the VGA font from code page 437 to Latin-1 and gives
  it X6x13's DEC line-drawing characters at 1-31. Every program links
  the fonts statically (about 28 KB).
- Colour 6 of the palette is olive. SX-ELKS programs call it (128, 64, 0),
  the EGA's brown, which is as near maroon as olive, so `sx_pixel` maps
  that exact value to 6.
- Input: `/dev/input/mice` switched to ImPS/2 (wheel), the console in
  `K_MEDIUMRAW` with our own US keymap; keys with only a modifier send
  nothing, but set `modifiers`, which the mouse's events carry too
  (Shift+click, Ctrl+click). To try those in QEMU: the monitor's
  `sendkey shift 1500` holds the key while `sxwtest click` runs.
- `GrRegisterInput(fd)` adds a file (a terminal's pty) to the wait in
  `GrGetNextEvent`, which returns `GR_EVENT_TYPE_FDINPUT` for it; server
  events go first. `GrNewCursor` is accepted but the pointer stays the
  arrow. `MWINCLUDECOLORS` gives Microwindows' colour names (`BLACK`,
  `LTGRAY`, ...).
- Pacing (`server.c`): requests are handled in slices of at most 40 ms,
  the mouse and keyboard are read first in every round, and damage is
  painted once programs have been quiet for 20 ms or 100 ms after it
  came, not after every batch; the pointer moves at once. Painting a
  whole window is tens of milliseconds of VGA writes on the laptop, so
  painting after each batch of a terminal's output froze the desktop.
  But a program that has finished drawing says so: the library sends
  `SX_IDLE` when `GrGetNextEvent` is about to block after requests
  (not when its socket or a registered file is already readable), and
  once every client that drew since the last paint is idle
  (`all_waiting`), the server paints at once. `SX_IDLE` carries how many
  events the program has read, and counts only if that is every event
  sent to it (`nev`): a menu's window is mapped, the program waits, and
  its exposure is still on the way, so painting then showed the empty
  menu and painted it twice. Without it every click
  and key waited the 20 ms, 30 with the kernel's 10 ms ticks.
  A program sent an exposure that hasn't answered it yet (`exposing`,
  cleared by an `SX_IDLE` that counts that event) holds all painting
  for up to 300 ms (`PAINT_EXPOSE_MS`, `expose_until`): the library
  keeps a program's requests until it waits for events, so the server
  hears nothing while a menu is drawn, and the 20 ms rule painted the
  Start menu as an empty grey box before its items on the laptop.
  A program that goes on drawing without ever waiting says where one
  picture ends with `SxFrame()` (`SX_FRAME`): the server paints it right
  there, before the requests of the next one, and answers `SX_PAINTED`;
  the program calls `SxFrameWait()` before it draws again, so it never
  runs ahead. The screen rests as long as the last paint took (50 ms at
  most) between two frames. Without it the Terminal was never idle while
  a program wrote to it, so the server painted only by the 100 ms rule,
  every 320 ms at the laptop's speed: `sl` showed 42 of its 163 steps.
- The library's socket is close-on-exec: a program started by another
  (Files starting the Text Editor) kept its parent's connection open,
  so the parent's windows stayed on the screen after it ended, until
  the child ended too.
- Drawing speed (`pic.c`), measured with callgrind on the i386 build:
  text is put together a row of the whole string at a time and written
  plane by plane (`text_plane`: column by column, since most of a
  terminal's text is short runs and the edges in a row's loop cost most
  of them; planes 0-2 in one go when both colours are black, white or a
  grey, `copy_cols3`). The Terminal's 6-pixel font goes together four
  characters at a time from tables of ready-shifted glyphs (`g6_text`:
  four characters are three whole bytes). About 80 instructions a
  character in all; it was 250 on 2026-12-21, 570 and 1600 before. And
  copies whose source and destination start at the same bit of a byte
  are worked out once for the block (`copy_rows`: edge masks and the
  run of whole bytes), then each column of edge bytes and the run
  between them copied from top to bottom (a scroll).
  Bitmaps (`GrBitmap`: icons, the Word Processor's lines) go the same way:
  moved to the picture's bytes in one go, then written like text
  (`put_rows`); 16 pixels at a time they were 7 times the work.
  A glyph row that fits in two bytes (any glyph up to 9 pixels wide)
  is put together without a 32-bit shift. Check new drawing code the
  same way: a 386SX runs roughly 3-5 million instructions a second. A
  copy inside one picture with several clip rectangles goes through a
  temporary picture that starts at the source's bit of a byte, so it
  stays a byte copy (bit by bit it was most of an editor scroll); the
  server first cuts a copy's clip list down to the rectangles it lands
  in, so a window with a child elsewhere (the Text Editor's text window
  has one below it) still has one. An editor wheel step was about
  610,000 instructions in the server through the temporary picture and
  a repaint, 435,000 after these (callgrind, 20 steps of
  `sxwtest click 300 250 64` on `nxedit`).
- Byte runs: `src/sxwin` is compiled with `-mstringop-strategy=libcall`
  (`STROPS` in its Makefile), since under `-Os` gcc puts `memcpy` and
  `memset` of unknown size inline as `rep movsb` / `rep stosb`, a byte
  at a time; and the hot paths (painting rows, fills, text) use
  `fill8`/`copy8` from `fast.h`, or for many equal rows `fill_run`,
  `copy_run` and `same_run`, which work out once how a row splits into
  bytes and dwords: inline `rep stosl` / `movsl` / `cmpsl`, because a
  call to musl's costs as much as a short run (a menu row is about 20
  bytes a plane). Painting ran at 0.78 us a byte on the laptop with byte
  copies, 0.66 with musl's (whole screen 112 and 95 ms of painting,
  `sxwtest bench`, 2026-12-19); the bus does 0.30. On 2026-12-22, with
  the merged planes below, it was 44 ms, a screen of text 59. Check with
  `objdump -d` that no `rep movsb` / `rep stosb` is left in the
  server's objects except `latch_copy`'s, which must read bytes.
  musl's backwards `memmove` is `rep movsb` too.
- Drawing into pictures (`pic.c`): `fill_rect` fills a rectangle plane
  by plane with masked edge bytes and `fill_run` between them, and `put8`
  (and `put8fb`, foreground and background bits in one pass, for
  bitmaps and text) has a branch-free path for `GR_MODE_COPY`. A Start
  menu open and close was about 1.9 million instructions in the server
  and 0.6 million in the desktop (callgrind on the i386 build, headless,
  `callgrind_control -z` after start-up, then `sxwtest click 30 467`
  twice); measure the same way after a change. In QEMU the per-process
  CPU times (`/proc/PID/stat`) didn't follow these changes, so don't
  judge drawing speed there.
- Painting (`blit` in `screen.c`): in bands of 16 rows, all four planes
  of a band before the next (plane by plane over a whole window showed
  each plane's half-way colours for several frames, which looked smeary
  on the laptop). Planes that are the same in the band are written in
  one pass through the map mask: 0-2 in black, white and the greys, all
  four in black and white. `same_run` finds out in main memory, about
  0.08 us a byte against the 0.3 of the write it saves.
  (`SXWIN_MERGE=0` turns it off.) An earlier way, runs of 32 or more
  pixels of one colour through the VGA's set/reset, was slower than
  plane by plane on the laptop (whole screen 138 ms against 120): looking
  for the runs cost more CPU than the saved writes gave back.
  `damage()` rounds to whole bytes, since a partial byte is a read, a
  write and four port writes, and joins rectangles that are near each
  other. `sxwtest bench` prints both ways, with and without the merged
  planes, then how much of each step the server spent painting and
  handling requests (`SxServerStats`; the rest is the kernel, round
  trips and other programs); check any change there with it on the
  laptop, not in QEMU.
- The laptop's bus (`sxdemo bus`, 2026-12-19): 16-bit transfers work
  (SR08 bit 6 clear); a video byte costs 0.27 us written as words or
  dwords, 0.51 as bytes, 0.9-1.3 read; `memcpy` from RAM 0.30, a latch
  copy (read + write) 0.78, RAM to RAM 0.09, a port write 2.2 us. So a
  whole screen plane by plane is about 43 ms of bus, and a `volatile`
  C loop of ~7 instructions takes 2.1 us a turn (about 3 MIPS with
  memory operands): the CPU, not the bus, is most of the rest. Cirrus
  CR27 = 0x88, memory clock 41 MHz. BIOS Advanced Chipset Setup: AT Bus
  Clock 14.318/2 (7.16 MHz; PCLK2/3 to /12 offered), 16Bit ISA Insert
  Wait and ISA Write cycle end Insert Wait enabled.
- Scrolls (`scroll_ok`, `scroll_copy` in `screen.c`): a `GrCopyArea`
  inside one top-level window with one clip rectangle, the same bit of
  a byte at both ends and no other window above either place is also
  done on the screen with the latches (all four planes a byte, 0.78 us
  against 4 x 0.30, and no half-drawn colours), after painting what was
  waiting so the screen matches the picture; only the partial bytes at
  the sides are painted from the picture. Latch copies (this and
  `move_top`) are `rep movsb` (`std` for backwards): a C loop was
  slower, and a word read would leave only its second byte in the
  latches. Check a change by comparing a screen shot with one after
  Ctrl+Alt+F2 and back, which repaints everything from the pictures.
- The VGA's ports are opened with `iopl(3)`, not `ioperm`: with
  `ioperm` the 386 looks each port write up in a map (25 clocks instead
  of 5) and Linux copies the map at each switch between programs. This
  kernel hands both on to child processes, so a program the server
  starts gives it up first (`screen_child`).
- A second `sxwin` refuses to start while one answers on the socket; a
  socket left by a killed server is replaced.
- `SXWIN_HEADLESS=1` keeps the screen in memory (no VGA, no input) so the
  server runs on any Linux PC; `SXWIN_SOCKET` moves the socket from
  `/tmp/.sxwin`. Drive it with `sxwtest click X Y`, `key TEXT`, `shot
  FILE.ppm`.

Pitfalls:

- A child window (a dialog) draws into its parent's picture. When it
  closes, the parent gets an exposure and has to paint that part again;
  a program that goes straight on to a long job (the Store's System
  Update, Backup's restore) leaves a hole there until it is done. Paint
  the window before the job (`draw_all(); GrFlush();`).
- sxdesk's taskbar finds a window's icon by the start of its title
  (`title_icons` in `sxdesk.c`); a new program needs a line there or it
  gets the plain window icon.
- Terminal: a character in the last column must leave the cursor there
  and wrap only before the next character (VT100 "pending wrap"), or a
  line exactly as wide as the window plus a newline leaves a blank line
  (`top` showed gaps). A maximized Terminal is 103 columns wide, so the
  numbers in escape sequences have three digits (they were cut to two, and
  `sl`'s front stood at column 10), and programs send numbers far past the
  screen on purpose (`ESC[999;999H` to find its size): limit them, don't
  mask them. To check such a change, run random sequences through the
  Terminal and through Python's `pyte` (103 x 32) and compare a shot with
  one of `pyte`'s screen printed plainly. `pyte` 0.8 loses rows in
  `delete_lines` when a row was never written: read `screen.buffer[y]` for
  every row first. The Terminal's pty gets the window size
  (`TIOCSWINSZ`) at start and on every resize, so the kernel sends
  `SIGWINCH`; `COLUMNS`/`LINES` are not set, since they would go stale.
  Drawing in pieces: while the Terminal handles a piece of output it only
  changes its copy of the screen, and at the end draws the cells that
  differ from what the window shows (a second copy, `sh_sch`/`sh_sat`).
  Output already waiting in the pty joins the piece (up to 32 KB). After
  a big erase (`top`'s clear-and-rewrite, `clear`, an editor) it waits up
  to 150 ms for the rest while more keeps coming within 20 ms, so the
  window never shows the erased screen. After 8 scrolls in one piece
  only the copy scrolls (jump scroll). Steps of an animation that arrive
  in one piece are shown one by one: text about to replace other text of
  the same frame (`sh_replaces`, with a frame number for each cell) sends
  what is there first (`sh_step`), one in 30 ms on average at most, so a
  fast counter isn't slowed down. A long piece (2 KB or more) is held for
  10 ms before its end is drawn (`sh_held`): the pty holds about 4 KB, so
  its end is in the middle of a step. Check with `sl` in QEMU at
  `-icount shift=8`, about the laptop's speed: every step in sight,
  60-140 ms apart. Under sxwin it never asks the
  server whether it is covered (`term_covered`): each question was a
  round trip. Before its first drawing it waits up to 250 ms for the
  shell's prompt (`first_output`), so the window appears once with its
  text instead of empty first; `/etc/profile` uses shell built-ins only
  (`read` for `/etc/TZ`, not `$(cat)`), since each command it runs is a
  fork and an exec on the 386 every time a Terminal opens.
  BusyBox `less` wraps long lines itself and adds an empty line after
  one exactly as wide as the window, on any terminal.
- The server can paint the screen between any two requests of a client.
  Draw each pixel once in its final colour (no "clear, then draw on top")
  or the half-drawn state flickers: the Terminal's scroll bar thumb
  vanished while the wheel scrolled until the track was drawn around it.
  When only a scroll bar's thumb moved, the Text Editor and the Terminal
  fill the track just where the old thumb was, then draw the new one:
  the whole bar for each wheel step was about a fifth of the step.
- At shutdown init's TERM also ends `sxstart`, the shell that started
  sxwin and the console's session leader, so the kernel hangs the
  console up and every ioctl on sxwin's console file fails with EIO.
  `input_close` opens `/dev/ttyN` again to put back text mode and the
  keyboard; through the old file the console stayed in graphics mode
  and the shutdown messages never showed (a black screen with a
  cursor, on the laptop and in QEMU).
- Switch the console to `KD_GRAPHICS` **before** vga16fb changes the
  mode. The console saves its text when it goes to graphics; in graphics
  mode the text memory reads `0xFF` and the shell comes back as white
  blocks. On the way out, close `/dev/fb0` (vga16fb puts text mode back)
  before `KD_TEXT`, which redraws the text.
- `GrCopyArea` inside one picture with several clip rectangles goes
  through a temporary picture, or it reads pixels it has already written.
- A window above a moving one is damaged only where it overlaps the old
  and new places; damaging all of it repainted the taskbar on every drag
  step.
- Input-only windows have no pixels: mapping, unmapping, raising or
  lowering one damages nothing. sxdesk's menus put a full-screen one
  under them to catch the click that closes the menu, and its unmap
  repainted the whole screen (about 100 ms on the laptop) every time a
  menu closed. A raise damages only where the windows that were above
  overlap the window, a lower only where those that were under it do.
  Count what a change paints: a counter of `blit_band`'s bytes printed
  in `screen_update`, with the desktop run headless.
- Every live move step (full drag, or `GrMoveWindow` from a program)
  sends `GR_UPDATE_MOVE` to whoever selects
  `CHLD_UPDATE` on the root (the desktop). A client that answers it with
  calls that wait for a reply (`GrGetWindowInfo`, ...) costs each step
  about 5 ms a round trip on the laptop: sxdesk's taskbar scan did 7 a
  step and made drags visibly slower than sxdemo. sxdesk now ignores
  MOVE and SIZE updates; its half-second idle look catches a window
  left over the taskbar. That look is one question, `SxWindowSerial()`
  (a number that changes when any window does: `win_serial++` in every
  function of `win.c` and `wm.c` that changes one), and only a new
  answer starts the scan: the scan every half second was 100,000
  instructions, 25 ms, and a hitch in whatever else was moving.

## The library for programs (sxui)

- A window of the library is one window of the server. The things in it are
  rectangles the library draws itself; only a canvas is a child window.
  Dialogs are windows of their own that belong to another one, menus and
  lists are top-level pop-ups, so they may reach past the program's window.
- `layout.c` works out what everything wants and the least it can do with
  (`want`, `least`), and gives out the room. What finds no room is `cut`: not
  drawn, and not reachable by mouse or keyboard.
- A program changes things at any time; the library notes what has to be laid
  out or painted and does it once the program's function has returned.
- Anything may be closed inside its own function, so a thing is only marked
  `dead` and freed by the main loop. Look at `dead` after each call into the
  program.
- A call on the wrong kind of thing says so on stderr and does nothing
  (`ui__wrong`).
- Copies on the screen go through `ui__copy()` (a program: `ui_copy_area()`),
  not `GrCopyArea()`: the server may have cleared a part that the exposure for
  it hasn't told yet, and the copy then moves the hole along. So for 2 s after
  a copy any exposure counts for the whole window (`after_copy`).
- What the server got for it, all at the end of `proto.h`'s list: a window's
  owner (`SxSetOwner`: the dialog stays above it, is minimized with it and has
  no button on the taskbar; modal ones keep the clicks from it), its smallest
  size, its icon for the taskbar, and the tray (`SxTray`, `SxSetTray`: a
  program's 16 x 16 window is a child of the desktop's taskbar).
  `SX_WM_PROPS_POPUP` marks menus, which may cover the taskbar.
- **New requests only go at the end of the list in `proto.h`,** and old ones
  keep their meaning: programs carry the library in them, so a user's or the
  Store's program may be older than the server, or newer. `SX_VERSION`, in the
  answer to HELLO, says what the server can do.
- `ui_full` (`SxFullScreen`, `SX_FULL`, server version 2) puts the window's
  frame outside the screen and marks it `SX_WM_PROPS_FULL`, so that sxdesk
  keeps the taskbar under it. While it is on top, the pointer goes away with a
  key and is back when the mouse is used (`pointer_away` in `win.c`).
- A user's own Start menu entries are `~/.apps/ID.app`, with the lines of a
  Store package's entry, but `run=` is a shell command; the icon is
  `~/.apps/ID.icon`. sxdesk looks at the folder's time every 3 s.
- After a change: random clicks, keys, wheel turns and resizes under a headless
  sxwin, on an address and undefined-behaviour sanitizer build, with a window
  that has one of everything and with one that changes itself all the time. A
  shot must equal one after `GrClearArea` with exposure on every window.
  `tests/sxui/run.sh` does this.

## The Word Processor

`src/sxoffice`. The head of each file says what it does; this is what goes
across them.

- Josh (2026-12-24): like LibreOffice, but the screen is small, so tool bars
  and panels must open and close. So everything but the menu bar and the
  document is hidden at first, and the three buttons that bring it back are
  in the menu bar (`ui_corner`). Keep that in the other Office programs.
- Lengths are 1/1280 point (`PT`), on paper. Lines and pages break by the
  TrueType widths at that size, so they break at the same place on the
  screen, at any zoom, and in the PDF. `place.c` then gives the letters their
  places on the screen (see "Letters on the screen").
- A document changes only through `doc.c`: `put_row()` replaces paragraphs,
  `own()` gives a copy that may be written to. Whatever changes a paragraph in
  another way breaks Undo, and the layout, which looks only at the paragraphs
  from `touched_a` to `touched_b`. List numbers are counted again only when
  `numbers_new` says so.
- `view_update()` after a change finds out by itself what looks different
  (`compare`, a sum over each line). So all that decides how a line looks has
  to be in that sum (`item_line`), and everything a line draws inside the
  item's box, or it stays behind on the screen.
  The letters of closely spaced lines reach past their line: a line may be in
  sight only by that (`reach` in `show.c`).
- What a document has that can't be kept is told once, when it is opened:
  `lose("comments")` and so on in `odt.c` and `docx.c`. Text is never dropped
  without a word.
- `sxwrite -c DOCUMENT NEW.odt|.docx|.pdf|.txt` makes one of another without
  a window (`-cl` with its pages sideways, `-cu` upright), on a PC too: to compare with LibreOffice, `soffice --headless
  --convert-to pdf` and `pdftotext -bbox` on both PDFs. `sxwrite -p DOCUMENT`
  opens the Print window, which gets a PDF.
- On a PC build it with `-DREAD_DIR` and `-DOFFICE_DIR` (see the Makefile),
  since the fonts aren't in `/data/lib/office` there.
- Cost, i386 instructions in callgrind (2026-12-25): a small `.docx` opens in
  29 million, a 99-page `.odt` in 200 million; a typed letter is 130,000 to
  200,000 and 85,000 to 120,000 more in the server, an arrow key 50,000, Page
  Down 2.4 and 1.1 million.
- After a change: `tests/sxoffice/run.sh`, with a few real documents (the test
  files in the python-docx, odfpy, pandoc and Apache POI sources). Then
  damaged copies of them through a sanitizer build: a reader may refuse a
  file, never crash.

## Letters on the screen

For all three Office programs, `font.c`, `place.c` and `letters_show()` in
`parts.c`. Josh (2026-12-25) missed a normal desktop's smooth letters; View >
Smooth Letters (`smooth_text`, setting `smooth`) turns them off.

- Smooth: four steps, white, light grey, grey and black on white, as two bits a
  pixel (`bits` and `more` in `struct glyph`). They are drawn from the outlines
  when first needed. The line they stand on and the tops of x and H are moved to
  whole pixels (`height()`), or all of it looks blurred.
- Big smooth letters (more than `FITTED`, 26, pixels) are drawn at each quarter
  of a pixel and stand exactly where they do on paper.
- Small smooth letters are fitted to the pixels first (`fit.c`), as FreeType's
  autofitter does it: each stroke becomes a whole number of pixels wide and
  stands on whole ones, so only curves and slants are grey. Without it a stroke
  about a pixel wide mostly fell on two and was grey all over, which Josh found
  really blurry on the laptop's panel (2026-12-25). Look at samples of all the
  families, bold and italic ones with accents too, at 9 to 26 pixels after a
  change there: a rule that helps one letter easily breaks another. They are
  whole pixels wide (`pix_whole()`), so they are placed as the crisp ones are.
- Crisp: ready pictures, whole pixels wide. `pix_fit()` takes them a pixel
  smaller where most letters are wider than on paper, and `spread()` gives what
  is left to the spaces, evenly between two tabs. Without the first, words ran
  into each other ("Testinthe"). `pix_space()` is the least a space gets
  while the line has room.
- Letters that touch on whole pixels, though they don't on paper (`tt`, `rm`,
  Cambria's serifs), get a dot between them: `pix_gap()`, which keeps what it
  found for each pair. The spaces pay for it (`spread()`), and `fit_width()`
  counts it, so a font may come out narrower. Only on the screen: lines and
  prints stay as they are. Typewriter fonts, digits beside each other and the
  script font are left alone. Whatever measures a text on the screen has to
  count these dots, as `text_wide()` in `gridv.c` does. After a change count
  over a long English text, for all fonts at 11 to 20 pixels, how many pairs
  touch and what is left for the spaces: some looked fine only at one size.
- On another colour than white the steps are the nearest of the 16 colours
  (`step_of`).
- Black on white goes to the server as two bitmaps, the second one with
  `GR_MODE_XOR` and colour 8, which changes only one plane: `xor_rows` in
  `src/sxwin/pic.c` is there for it. Only with the ground (`solid`), since a
  second time over the same letters would turn them back.
- Letter spacing (`space` in `struct look`, twips; Format > Letter Spacing) is
  added to each letter's width in `layout.c`. Where letters are whole pixels
  wide all get the same number of pixels, rounded, and the spaces take the rest:
  with a pixel more for only some of them a word looks uneven.
- Cost against the crisp ones (callgrind, both programs together): a typed
  letter 15 to 25 % more, Page Down 30 %, a sheet up to 30 %, a slide 8 %, and
  about 40,000 instructions once for each new letter of a font and size.
- The random tests give every other window the crisp ones.

## The Spreadsheet

`src/sxoffice` too: `sheet.h` lists the parts of the document, `grid.h` those
of the window. What goes across them:

- `SH` is the sheet in sight, `sheets[now]`: a local variable called `now`
  breaks it.
- A column is an array of its cells, sorted by row. So walk through the cells
  there are (`rows_start`, or an index for each column as `find_next` does):
  a loop over rows and columns with `cell_at` takes minutes when one cell is
  at row 1,048,576.
- Everything that changes cells goes through `cells.c`, between
  `step_begin()` and `step_end()`, or Undo misses it. `calc_area()` marks what
  depends on an area, `calc_now()` works it out.
- A formula is kept as code with relative references, so the cells of a
  filled column share one (`formula.c`). Three spellings: the user's, `.ods`
  and `.xlsx` (`P_USER`, `P_ODS`, `P_XLSX`).
- `grid_update()` works out for each cell in sight what it looks like, as a
  sum (`struct spot`), scrolls what stays with `ui_copy_area()` and draws the
  cells whose sum is another one. So all that a cell shows has to be in its
  sum, and `vw` has to say what is on the screen: whoever measures for another
  reason puts it back (`grid_see`). What was drawn over is told with
  `grid_uncover()`.
- `ui_font()` while drawing asks for another drawing: never there.
- What can't be kept is told once, `lose()`, as in the Word Processor.
- `sxsheet -c FILE NEW.ods|.xlsx|.csv|.pdf` works without a window. Functions
  and number formats were compared with LibreOffice this way: a file of
  formulas through both, then the two `.csv`.
- Cost, i386 instructions in callgrind, program and server together
  (2026-12-24): a typed letter 220,000, an arrow key 340,000, a step that
  scrolls 540,000, Page Down 930,000, Enter after a number 550,000; with 3,000
  formulas below each other in the sheet 1.8 million. Opening 18,000 cells
  takes 120 million, saving them 190 million.
- After a change: `tests/sxoffice/run.sh`, with real files too (the test files
  in the ezodf, pandas, pylightxl and xlrd sources), then damaged copies
  through a sanitizer build. A loop that takes too long shows up there as
  "drawn wrong" with half of the picture missing.

## The Presentations

`src/sxoffice` too: `deck.h` lists the parts of the presentation, `slide.h`
those of the window. What goes across them:

- Lengths are twips, from the slide's top left corner; the letters' are `PT`
  (64 a twip). A slide is 14,400 or 19,200 x 10,800.
- A step of Undo is a copy of the row of slides, and everything is shared and
  counted. So first `deck_step()`, then `own_slide()`, `own_shape()`,
  `own_grid()`, and only what these return may be changed.
- The text that the caret is in is the Word Processor's `story[BODY]` for that
  time, with its Undo. While it is open nothing may happen to the slides:
  `text_close()` first, or `text_pause()` and `text_resume()`.
- `scene.c` says what is drawn for a slide, a `struct brush` draws it: `surf.c`
  pixels (window, show, list), `deckpdf.c` a PDF. New things are drawn there
  once, for all of them.
- The window puts a slide together in memory (`pic`) and sends the screen the
  tiles that differ from what it has (`shown`). So nobody has to say what
  changed; but whatever draws on the window past `slidev.c` stays there.
- `ui_full()` works before a window is on the screen, too: the show opens so.
- What can't be kept is told once, `lose()`, as in the Word Processor. Charts
  of a file become shapes (`plot.c`), PowerPoint's outlines are the formulas of
  `preset.c`, LibreOffice's those in the file (`geopath.c`).
- A file named as a template (`is_template()`) opens as a new one without a
  name.
- `sxshow -c FILE NEW.odp|.pptx|.pdf` works without a window. To check a change
  to the files: FILE to a PDF, and FILE to the other kind and that to a PDF;
  then compare the pages' pictures.
- Pictures (`pics.c`, all three programs): PNGs are read a row at a time
  (`png.c`; those stored interlaced by `stb_image.h`, whole), JPEGs smaller by
  `tjpgd.c`. A big one is then kept as large as the screen can show it, 2
  bytes a pixel (`make_base`), and every size is made of that. Check a change
  against the version before: both in one folder of pictures, all kinds of
  PNGs, damaged ones on a sanitizer build.
- `colour_of()` picks the nearest of the 16 colours for letters and lines, but
  rather one of the same kind: orange is red, pink isn't grey.
- Cost, i386 instructions in callgrind, program and server together
  (2026-12-25), on slides with a full HD photo behind them: a typed letter
  610,000, the caret 260,000, a step of a drag 390,000, putting it down 1.7
  million, the next slide in the show 7 million, F5 73 million. A full HD PNG
  takes 50 to 70 million to read and 20 to scale. LibreOffice's templates open
  in 4 to 15 s at the laptop's speed, those full of photos in 50 to 190 s, most
  of it for unpacking and scaling the pictures.
- After a change: `tests/sxoffice/run.sh`, with real files (the test files in
  the python-pptx, odfpy, odfdo and Apache POI sources, LibreOffice's
  templates), then damaged copies through a sanitizer build.

## The clipboard

`src/sxwin/clip.c`, in `libnano-X.a`: one for all programs, for each user.

- It is a folder, `/tmp/.clip-UID` (0700), with a file for each form of what
  was copied: `text`, `picture` (`struct sx_clip_pic`, then the pixels) and
  `files` ("copy" or "cut", the folder, the names). Past 384 KB, or when
  `/tmp` is full, a form goes to `/var/tmp/.clip-UID` on the card. So a
  paste works after the program that copied has ended, and no program or
  server holds the content in memory.
- To copy: `SxClipNew`, `SxClipAdd` for one form after the other,
  `SxClipDone` (-1: no room; say so). Give every form that makes sense:
  Files adds the names as text, Paint the letters of a text. To paste:
  `SxClipOpen` or `SxClipText`, the best form first; `SxClipHas` greys a
  menu's Paste.
- A program that is root for a user (setuid, or `sudo` through `SUDO_UID`)
  uses that user's clipboard, with `seteuid` around each call: files left
  there by root would block the user's next copy.
- `sxdesk` empties it when a session starts and ends.
- Keys: Ctrl+X, Ctrl+C, Ctrl+V and Ctrl+A arrive as the characters 24, 3, 22
  and 1. The Terminal takes them only with Shift, since Ctrl+C stops a
  program there (Josh, 2026-12-23).
- Text boxes: `src/sxdesk/sxfield.h` does all of it for the program.
- `SxKeyMods()` says whether Shift, Ctrl or Alt was down at the last key or
  click; `SxTrackMouse()` follows a drag until the button is let go, and
  takes the release out of the queue, or it would press what is under it.
- To try it: a program linked with `clip.c` that copies its standard input
  is enough as the other side. The Terminal's Cut was checked with random
  commands, longer than the window too, and selections against a model,
  with the card's own BusyBox bound over `/bin/dash` in a mount namespace
  on a PC.

## Testing

Nothing is done until it has been seen working.

1. **QEMU.** `qemu-system-i386 -m 16 -cpu 486 -vga cirrus -drive
   file=out/sx-linux.img,format=raw,if=ide -netdev user,id=n0,hostfwd=tcp::2222-:22,hostfwd=tcp::2323-:23
   -device ne2k_isa,netdev=n0,iobase=0x300,irq=9 -chardev msmouse,id=ms0
   -device isa-serial,chardev=ms0,index=1 -monitor unix:mon.sock,server,nowait
   -no-reboot`. ssh/telnet go through the forwarded ports; `-no-reboot`
   makes QEMU exit on a working restart. A card bigger than 64 MB with
   `/data` needs `-device ide-hd,...,cyls=N,heads=16,secs=63,bios-chs-trans=none`
   (see SX-ELKS's AGENTS.md). `tests/qemu-run.py` boots `out/sx-linux.img`
   and runs steps (`keys:`, `mouse:`, `btn:`, `shot:`, `raw:`/`print:`
   HMP commands).
   - Desktop: log in as root at a text prompt (`boot: text`, or
     Ctrl+Alt+F2) and type `sxwin -p sxwtest`. QEMU's mouse
     accelerates; take a `shot:` to see where the pointer is before a
     `btn:1`. `sxwtest bench` gives the drag, full-screen, text-screen
     and menu timings to compare with the laptop, twice: sxwin's way and
     with every byte written plane by plane (`SxMerge(0)`). It waits for
     each paint with `SxPaintSync`: `GrSync` returns before the paint,
     which comes after 20 ms without requests, so bench numbers from
     before 2026-12-19 left the paint out after the pacing came in.
     In QEMU VGA writes cost nothing, so there it shows only the CPU
     side.
   - The image boots to Set Up (a new card) or Sign In, then the
     desktop. Ctrl+Esc opens the Start menu,
     arrows and Enter work in it; Start > Run... starts `sxwtest`.
     `boot: text` (type it at the `boot:` prompt) gives a plain prompt.
   - Most server logic can be tried faster on the host:
     `make -C src/sxwin CC=gcc CFLAGS="-O2 -g" LDSTATIC=`, then
     `SXWIN_HEADLESS=1 SXWIN_SOCKET=/tmp/s src/sxwin/sxwin -p src/sxwin/sxwtest &`
     and the `sxwtest` click/key/shot commands with the same variables.
     The desktop too: build `src/sxui`, then `src/sxdesk` the same way with
     `CFLAGS='-O2 -g -DBINDIR=\"/tmp/sxbin/\"'` (the programs it may
     start, such as `sxmsg`, go in `/tmp/sxbin`), copy the `.sxw` files
     to `/usr/share/sxdesk/`, and run `sxwin -p src/sxdesk/sxdesk`.
     `make clean` in all of them before `build.sh`, or the musl link sees host
     objects (build.sh cleans, but a host build after it doesn't).
   - `QEMU_EXTRA="-icount shift=7,sleep=on"` runs the CPU at about a
     386SX's speed (boot takes about 90 s). VGA writes still cost
     nothing there, so compare CPU time (`/proc/PID/stat` fields 14 and
     15) between builds rather than how fast the screen looks. To see
     where the time goes, the kernel's too, count instructions with a
     small TCG plugin (`-plugin`): a callback for each block, the
     block's bytes compared with the programs' ELF files to tell them
     apart, and `System.map` for the kernel. A sampling profiler
     misleads there, since the virtual CPU runs faster than its clock.
   - QEMU's oldest CPU is a 486, so the 486-instruction emulator never
     runs there. QEMU sends mouse events to the last mouse added.
   - Store and Backup: run `tools/store-server.py FOLDER` on the host;
     the guest reaches it as `10.0.2.2:8386` (write that to
     `/etc/sxstore.conf`). To try a System Update, make one newer than
     the image's `/etc/sxsys.ver`: `sed -i
     's/^version=.*/version=991231.2359/' work/sxsys/app.txt`, then
     `tools/mksysupdate.sh pack work/sxsys FOLDER`. sxpkg built on the host with
     `CFLAGS='-O2 -DSYSROOT=\"/tmp/sysroot\" -DHOSTTEST'` installs into
     a test folder instead of `/`. Don't run Backup on a PC as it is: it
     walks the PC's own `/etc` and `/root`. In a folder made like a card
     it works, setuid too: `unshare -m`, a tmpfs with its own `etc`,
     `root`, `home` and `data`, static builds of `sxwin` (headless) and
     `sxbackup`, and `chroot --userspec=UID:100 --groups=100,10`.
   - Print without a printer: put small `lpstat` (`-e` lists names, `-d`
     says `system default destination: NAME`, `-r` says `scheduler is
     running`) and `lp` (copies its last argument somewhere) scripts first
     in the PATH of `store-server.py --print`; `sxprint -l` and
     `sxprint -t FILE` then show what the server got. For the choices,
     run a real `cupsd` with a `cups-pdf` queue (`printer-driver-cups-pdf`;
     a PPD such as cups-filters' `HP-Color_LaserJet_CM3530_MFP-PDF.ppd`
     offers colour, two-sided and trays); its PDFs land in `/root/PDF`,
     where `pdfinfo` shows the pages and paper size. `ippeveprinter` and
     DNS-SD don't work in a cloud container. An `lpstat -l -p`
     answer of `printer NAME disabled since ...`, a reason line and
     `Alerts: cups-pki-invalid` tries the stopped-printer messages.
   - Print preview: `apt-get install cups cups-filters` (and
     `poppler-utils` if `pdftoppm` is missing) is enough, no `cupsd`:
     with the fake `lpstat`/`lp` above, `sxprint -v FILE` or the window's
     "Preview first" against `store-server.py --print`; `pdfinfo` on
     `cupsfilter`'s output checks the pages and paper.
   - Scan without a scanner: `tests/fake-escl.py --feeder 3 &`, then
     `store-server.py --scan http://127.0.0.1:8399/eSCL`; from QEMU the
     laptop reaches that server at `10.0.2.2`. `sxscan -t` and the
     window both work against it; `pdfinfo` and `pdftoppm` check the
     PDF. For a test card with `/data`: `truncate -s 1000M card.img`,
     `tools/flash-card.sh --device card.img --yes IMAGE`, and boot it
     with the `ide-hd` geometry above (`cyls=2031`).
   - USB stick: build our QEMU once with `tests/ch375/build-qemu.sh`
     (needs `libslirp-dev`; about 10 minutes), then run that binary
     with `-L /usr/share/seabios -L /usr/share/qemu -device
     ch375,iobase=0x260,file=stick.img` (no `file=`: no stick in). A
     stick like Josh's: `truncate -s 64M stick.img`, `sfdisk` with
     `label: gpt` and one partition at 2048, `mkfs.fat -F 32 --offset
     2048`; afterwards `fsck.fat -n` on the partition and `mdir`/`mtype`
     with `-i stick.img@@$((2048*512))`. `CH375_TRACE=1` prints every
     command the driver sends (`cmd 05` is the reset at restart). A blank
     `truncate -s 256M` stick is enough for `sxformat`; check its table
     with `sfdisk -V` and the file system with `fsck.fat -n` or `e2fsck
     -fn` on the partition (`dd skip=2048`). For a stick from a newer
     Linux, `mkfs.ext4` an image with defaults and `dd` it in at sector
     2048 behind an `sfdisk` table: it mounts read-only.
2. **86Box** (Josh's VM, a real 386SX instruction set): the check for
   missing-instruction crashes before a card goes to the laptop.
3. **The Book386** (only Josh): speed, the CF card, the BIOS restart, the
   touchpad. Hardware items are only confirmed when Josh says so.

Check before calling a PR ready: CI is green; the image boots in QEMU to
a prompt with the network up; `e2fsck -fn` on partition 2 is clean after a
`poweroff`.

## Book386 hardware under Linux 3.7

Confirmed on the laptop on 2026-12-15 (test card, `savelog`) and
2026-12-16 (first nightly: up in 12.4 s, DHCP, ssh from a PC).

| Part | Facts that matter |
| --- | --- |
| CPU | 386SX/40 in an ALi M6117. Linux: "CPU: 386", 6.30 BogoMIPS. |
| FPU | 387SX present (`fpu: yes`). `CONFIG_MATH_EMULATION` is on for machines without one. Fractal sums, default view: 387 6.6 s, 32-bit integer 6.1 s; zoomed out 2.5 s and 2.8 s (Josh, 2026-12-18). |
| RAM | 16 MB; 13.6 MB total and about 11.4 MB free at a prompt. |
| BIOS | AMIBIOS HiFlex 1.16. **Pri Master LBA Mode Off.** Starting Linux from DOS with LOADLIN resets the laptop while loading (with or without HIMEM/EMM386), so the system boots with SYSLINUX from its own card. Hard resets hang the next boot after "Pri Master" (see above). The RTC has no battery of its own: it starts again at 2001-01-01 every time the laptop is switched off (Josh, 2026-12-17). NTP sets the clock. |
| Disk | CF "CF 2GB" on the primary IDE port, `pata_legacy` at 0x1F0 IRQ 14, PIO. Without PCI, `pata_legacy` also probed 0x1E0/IRQ 8 and 0x160/IRQ 12 and stole the PS/2 mouse's IRQ: `patches/linux/0001`. |
| Network | RTL8019AS (NE2000) at 0x300 IRQ 9 (`netdev=9,0x300,eth0`), MAC `52:54:4c:...`. It is also ISA Plug and Play ("TOPSTAR Plug & Play Ethernet Card"): with `CONFIG_ISAPNP` on, `ne.c` activated it a second time at 0x220 IRQ 5. |
| Keyboard, PS/2 mouse | i8042 at 0x60/0x64, keyboard IRQ 1, mouse IRQ 12 (ImPS/2 wheel mouse). `i8042.dumbkbd=1` (`boot: kb`) if the keyboard ever stops working. |
| Touchpad | Microsoft serial mouse on COM2 (`/dev/ttyS1`, IRQ 3), 1200 baud 7N1. `inputattach -ms /dev/ttyS1` makes it a Linux mouse, merged into `/dev/input/mice`. |
| Serial | ttyS0 0x3F8 IRQ 4 and ttyS1 0x2F8 IRQ 3, both 16550A. |
| Video | Cirrus GD542x on ISA. Linux 3.7's `cirrusfb` is PCI/Zorro only, so the desktop uses `vga16fb` (640x480, 16 colours, planar) plus the VGA registers directly. Laptop timings from `sxdemo bench`: a 320x224 window drag 27 ms a step (35 a second), a full-screen fill 77 ms, Start menu open 33 ms / close 18 ms. `sxwtest bench` through sxwin (2026-12-16): drag 37.6 ms a step, of which about 5 ms is the client's round trip (`GrMoveWindow` + `GrSync`; a drag by the title bar has none), full screen 99 ms, menu 20 / 21 ms. The panel places the picture by the line sync: with vga16fb's default timing it sat 16 pixels to the right (black bar at the left, right edge cut). sxwin and sxdemo now ask vga16fb for the BIOS's mode 12h timing (margins 32/32, sync 96; 32/11, sync 2): CRTC `5F 4F 4F 82 54 80 0B 3E ... EA 0C DF`. |
| Sound | OPL3 FM at 0x388: ALSA's `snd-adlib`, `/dev/snd/hwC0D0` (see "The FM chip"). Nothing else that plays: no PCM, no mixer. |
| USB | CH375B at 0x260 (data 0x260, commands 0x261, bit 7 of 0x261 = its INT# line, polled, no IRQ). `patches/linux/0005` (`drivers/block/ch375.c`, from SX-ELKS's ELKS driver): `/dev/usba` exists only when the chip answers at boot; the first open (with nothing open) starts the stick and has the kernel read its GPT or MBR, so `/dev/usba1`.. appear only then. Open `/dev/usba` and keep it open while mounting a partition, as `sxusb.h` does. No stick: `ENOMEDIUM`. One sector per command, as on SX-ELKS. Once a stick was used, the chip gets `RESET_ALL` at restart and power off. Josh's stick is GPT with one FAT32 partition (`CONFIG_EFI_PARTITION`). A 4 GB FAT32 stick worked on the laptop, and Format USB Stick made one FAT32 in about a minute (Josh, 2026-12-18). The kernel has no exFAT (Linux got it in 5.7); NTFS would be read-only. |
| Floppy | The BIOS needs drive A set to 1.44 MB; Linux finds an 82077 controller. |

## Coding standards

- C: Linux kernel style (tabs, K&R braces, `/* */`), `static` for
  everything file-local. Each file starts with a comment saying what it
  is and why. Comments explain why, in plain English.
- Shell on the laptop: BusyBox `ash`. Host scripts: `set -euo pipefail`
  (bash) and no tools beyond those listed in their header.
- Text the user sees (README, messages, commit titles): plain language,
  short sentences, what the user notices. Commit titles look like
  `Network: get an address by DHCP at start-up`.

## Workflow rules

- Never write `[skip ci]` into a commit message, not even in a work in
  progress: a squash merge copies it into `main`'s message, and then the
  nightly isn't built (it happened with PR 69). Push less often instead.
- **Josh merges PRs himself, usually fast.** Before pushing more commits
  to a branch, check whether its PR is already merged; if so, start a new
  branch from `main`.
- Small, focused PRs with what changed and how it was tested (QEMU, 86Box,
  laptop). Wait for CI before calling a PR ready.
- Design decisions Josh has made (don't reverse without asking): Linux
  3.7 from gray386linux instead of ELKS; boot from the card with SYSLINUX,
  not DOS; our own display server with Nano-X style calls, not Nano-X; a
  sign-in window at every start, with root's password and a sudo user
  made on the first start (this replaced "root has no password",
  2026-12-19); SX-ELKS is archived once SX-Linux covers daily use.
- Don't put private details (home network addresses, router setup,
  accounts) in the repo.

## Notes for AI agents in cloud containers

- `nix` may be installed (`/nix/var/nix/profiles/default/bin`); the
  binary cache works, GitHub archive downloads don't.
- `apt-get install qemu-system-x86` for QEMU. ssh isn't installed; talk to
  the guest over the forwarded telnet port with a few lines of Python,
  which now has to answer `login:` and `Password:`. A new test image
  stops at Set Up: type the fields with HMP `sendkey` (`tab` between
  them, `ret` at the end).
- The sign-in window on a PC: build `src/sxdesk` with
  `CFLAGS='-O2 -DHOSTTEST -DSYSROOT=\"/tmp/sxl\" -DBINDIR=\"DIR/\"' CRYPT=-lcrypt`,
  put copies of `rootfs/etc/{passwd,shadow,group}` in `/tmp/sxl/etc`,
  and run `sxwin -p sxlogin` headless; the "desktop" it starts is
  `sxmsg`.
- A cloud session can't create GitHub repos or launch 86Box.
- Leave this file better than you found it.
