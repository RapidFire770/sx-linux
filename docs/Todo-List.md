# To Do List for SX-Linux
## Bugs:
- [x] When running a system update the kernel update warning box doesn't fully go away until the update is done. See image.
- [x] Program icons missing from task bar for image viewer and scan programs.
- [x] Right click on a program in the start menu causes the menu to close and just the right click portion of the menu to stay on screen. See attached image.
- [x] Default opening size for the image viewer is to large. It fills basically the whole screen at startup and the buttons are too large making the text information leave the right side of the window.
- [x] Scan app seemed to freeze up. I could minimize and display it again but it would not let me close it or click on any of the buttons in the application.

## Performance:
- [ ] Look for any more ways to optimization screen drawing and scrolling feel more smooth and seamless. It still feels a bit slow at times compared to something like windows 3.1 on this laptop.
    - In progress 2026-12-19 (PR 41): Josh's new bench showed painting is most of each step (a whole screen 112 of 127 ms), at about 0.8 us a byte against the 0.3 the video bus can do: the copy to the screen was written one byte at a time. The desktop's server now writes 4 bytes at a time, which should make a whole-screen paint about half as long, and menus and scrolling quicker with it. Checked in QEMU (same screens); to be judged on the laptop.
    - In progress 2026-12-19 (PR 40): Josh's `sxdemo bus` test showed the video chip already does 16-bit transfers, so screen writes are only about a third of a whole-screen paint; the rest is the processor. Now: the desktop paints as soon as a program has finished drawing (every click and key waited 20-30 ms before); paints go in bands of 16 rows with all four colour planes at a time, so a window no longer shows odd half-drawn colours while it is painted (the smeary look); scrolling in a window moves the lines that stay inside video memory, all planes at once, instead of painting them again; window moves use the same faster copy. `sxwtest bench` now also says how much of each step was painting. Checked in QEMU (the screen after scrolling matches a full repaint); to be judged on the laptop.
    - 2026-12-19: Josh's `sxwtest bench` on the laptop showed the one-write method slower (whole screen 138 ms against 120, a screen of text 173 against 119): finding the plain areas costs the 386 more than the screen writes it saves. It is off from PR 37; the Text Editor's scrolling change stays. Next speed work cuts the processor's own work.
    - In progress 2026-12-19 (PR 35): plain-coloured areas (window backgrounds, the desktop, the empty part of each line) now go to the screen in one write instead of four, which should cut the time a whole-screen paint takes from about 100 ms to about half (estimated from earlier laptop timings; same pixels in QEMU). The Text Editor scrolls by moving the lines that stay and drawing only the new ones. `sxwtest bench` in the Terminal now prints the timings both ways; to be confirmed on the laptop.

## Features:
- [x] Image viewer should update the zoom percentage display before changing the actual image zoom. Right now when using the scroll wheel it is hard to tell how far your zooming in until after its already trying to change the image
zoom level.
    - Done 2026-12-19 (PR 34): each wheel step (and +, -, Zoom in/out) shows the new percentage at once; the picture is drawn for the last one when the wheel has stopped for a third of a second. Checked in the PC preview.
- [x] Text editor highlighting with the keyboard using shift plus arrow keys.
    - Done 2026-12-19 (PR 34): Shift with the arrows, Home and End selects; Cut, Copy and typing over it work as with a mouse selection. Checked in the PC preview.
- [x] Text editor word wrap with and on and off toggle.
    - Done 2026-12-19 (PR 34): Edit > Word Wrap (with a check mark; also in the right-click menu) wraps long lines after a space, and is remembered in /etc/sxedit.wrap. Arrows, Home/End, the mouse and selections follow the rows. Checked in the PC preview.
- [x] Flesh out the text editor to make sure the it can edit the laptops config files and mark down files with a preview mode.
    - Done 2026-12-19 (PR 36): tabs are kept (shown as spaces, saved as tabs on the lines that had them), CR LF files stay CR LF, lines up to 1,000 characters, a cut line stops Save from writing over the file, and Open lists hidden files. Edit > Markdown Preview shows headings, bold, italic, code, links, lists, quotes, code blocks, rules and tables laid out; Esc goes back to editing. Checked in the PC preview and QEMU.
- [x] Click and drag for files into folders or other panes. Should as the user if they want to move the file or if they want to make a copy.
    - Done 2026-12-19 (PR 34): drag a file by its name onto a folder (also `..`) or into the other pane; a frame follows the pointer and the folder or pane it would go to is framed. On release Files asks Move, Copy or Cancel. Dragging one of several marked files takes them all; a folder can't go inside itself. A drag that starts beside the names still marks rows. Checked in the PC preview (move into a folder, copy of two files to the other pane, a folder into itself refused).
- [x] System update in the software store should provide notes for the user to see is new / changed since their installed version.
    - Done 2026-12-19 (PR 34): the build writes the change titles (`sxsys.txt`) next to the System Update; the Store's System Update window lists the ones newer than the card's version, under a heading for each day, above the warning, with a scroll bar. The store server fetches the notes with the nightly. Checked in the PC preview with a store server.
- [x] Drag windows to the left and right of the screen to fill half the screen. If two windows are open then you can drag in the center of the two windows to resize them both.
    - Done 2026-12-19 (PR 34): drag a window by its title until the pointer touches the left or right side; an outline shows the half and the window fills it when you let go. Drag a snapped window's title to give it its old size back. With a window on each half, dragging the edge between them resizes both. Checked in the PC preview, with the outline and the whole-window drag.
- [x] Click and drag to highlight multiple desktop icons to move them all around at the same time or using delete button to remove them.
    - Done 2026-12-19 (PR 34): drag a box on the desktop to select the icons it touches (Ctrl+click adds or takes away one). Drag any of them to move them all, keeping their places relative to each other; an icon in the way moves to a place they left. Delete (or right-click > Remove from Desktop) takes them all off. Checked in the PC preview.
- [x] Mouse should change icons when at the edges of a window to one that represents that it can drag to resize.
    - Done 2026-12-19 (PR 34): over a window's edge the pointer is a two-headed arrow (left-right, up-down, or diagonal at the corners, which now reach 16 pixels along each edge). Checked in the PC preview.
- [x] CPU usage and Memory usage indictor icons by the clock that can be clicked on to show more information. (Replaces the basic memory free status line)
    - Done 2026-12-19 (PR 34): two small meters left of the clock, CPU use over the last samples (green, every 2 s) and memory used by programs (yellow), in place of the free memory text. A click on them opens the System panel: a CPU graph of the last 3.5 minutes, load, processes, time since start-up, and memory as programs, disk cache and unused. Checked in the PC preview.
- [x] Click and drag the top bar of a program to un-maximize the window. Double click the bar to maxmize.
    - Done 2026-12-19 (PR 34): dragging a maximized window's title bar gives it its own size back under the pointer and goes on moving it. Double-clicking the title bar maximizes or restores (this already worked). Checked in the PC preview.
- [x] More user customizable theming for things like the Window colors, fonts, etc...
    - Done 2026-12-19 (PR 38): Settings > Appearance (was Colors) has 10 schemes (new: Olive, Sunshine, High Contrast) and "Your own": click a part (title bar, title text, inactive bar and text, selection, selected text), then one of the 16 colours. Programs' own dialog title bars, menus and selected rows (Files, Store, Backup, Print, Scan, Music Player, Image Viewer, Text Editor, Terminal) follow the scheme now, not always navy. "Large, bold title bars" puts window titles in a bigger bold font, and Settings > Terminal has Large text (the PC's 8 x 16 text font, 76 columns). The rest of a window stays grey: every program draws that itself. Checked in the PC preview and in QEMU as a signed-in user, clean e2fsck.
- [x] Print preview the user can turn on to see what the printed document should look like based on their chosen settings.
    - Done 2026-12-19 (PR 38): "Preview first" in the Print window (press V, or click it; it stays on). Print then shows the pages as the PC's CUPS lays them out with the chosen paper, layout, pages per sheet, scaling and pages, one at a time in a Print Preview window (< and >, arrows, wheel); Print there prints, Close goes back. The PC needs cups-filters and poppler-utils for it. Checked on a PC with CUPS's filters and a stand-in printer, and Scan's preview still works.
- [x] Proper user accounts. At a fresh card flash have the user create root password then create a user account with sudo privledges.
     - Create a home section in the /data partition and symlink users home folder there so the small root partition does not get filled up with user files.
    - Done 2026-12-19 (PR 37): on the first start a Set Up window asks for root's password and your name, user name and password; then every start shows a Sign In window, and Start > Shut Down can sign out. Your home folder is /data/home/NAME with /home/NAME pointing to it. `sudo` works with your own password; Settings, the Store, Backup, Format USB Stick and the USB stick work from your account. Your desktop icons and Files settings are your own. ssh, telnet and FTP now ask for a password. Checked in QEMU (set up, sign in, wrong password, sign out, sudo, Settings, a USB stick written as the user, shut down, clean e2fsck); the laptop check is still to do.
- [ ] A system information tab in settings that lists the OS and its version, kernel, hardware specs and storage information, etc. Also a command line version like neofetch and the newer fastfetch.

## New Software:
-- Built Into the OS --
- [ ] PDF reader - If a document is too large warn the user it cannot be opened.
- [ ] Paint and image editor program
- [ ] System monitor application. Shows processes, cpu and memory usage, disk usage. Allow the user to kill an application.
-- Installable from Software Store --
- [ ] Office Software Suite (Word Processor, Spread Sheets, Presentations)
-- Other --
- [ ] Easy to use API for developing software to work with our desktop environment