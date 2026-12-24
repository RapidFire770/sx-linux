# sxdesk: the desktop (taskbar, Start menu, icons, wallpaper), sxmsg,
# its message box, sxfiles, Files, sxset, Settings, sxfract, the
# Fractal demo of the 387, sxstore, the Store, sxbackup, Backup, and
# sxprint, Print. They came from SX-ELKS (src/sxdesk there); sxformat,
# Format USB Stick, sxscan, Scan, sxlogin, the sign-in window, sxusers,
# User Accounts, sxmon, System Monitor, and sxmount, the USB stick for
# users, are new on SX-Linux. All use the Nano-X style library of
# ../sxwin, and sxmsg that of ../sxui, which build.sh builds first. build.sh passes CC (musl-gcc),
# CFLAGS and DESTDIR.
# icons.h is made by gen_icons.py and the wallpapers by mkwall.py and
# mkart.py (Pillow); all are kept in git, so the build needs no Python.
# On a PC: make CC=gcc CFLAGS=-O2 LDSTATIC= after building ../sxwin and
# ../sxui the same way, then run with ../sxwin/sxwin in SXWIN_HEADLESS mode.
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static
# -lcrypt on a PC (musl has crypt in libc)
CRYPT ?=

SXWIN = ../sxwin
SXUI = ../sxui
DEFS = -DSXLINUX=1 -DUNIX=1 -I$(SXWIN)
WARN = -Wall -Wno-unused-function -Wno-unused-result -Wno-format-truncation
LIBS = $(SXWIN)/libnano-X.a
WALLPAPERS = earth.sxw mountains.sxw logo.sxw

all: sxdesk sxmsg sxfiles sxset sxfract sxstore sxbackup sxprint sxformat sxscan \
	sxlogin sxmount sxusers sxmon

sxdesk: sxdesk.c icons.h sxconf.h sxcpu.h sxcat.h sxopl.h sxfield.h sxuser.h sxtrash.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxdesk.c $(LIBS)

sxmsg: sxmsg.c $(SXUI)/libsxui.a $(SXUI)/sxui.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) -I$(SXUI) $(WARN) -o $@ sxmsg.c \
		$(SXUI)/libsxui.a $(LIBS)

sxfiles: sxfiles.c fileicons.h sxfield.h sxpaint.h sxopl.h sxusb.h sxuser.h sxtrash.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxfiles.c $(LIBS)

sxset: sxset.c sxconf.h sxuser.h sxacct.h sxfield.h sxpaint.h sxopl.h sxradio.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxset.c $(LIBS) $(CRYPT)

sxfract: sxfract.c $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxfract.c $(LIBS)

sxstore: sxstore.c fileicons.h sxcat.h sxfield.h sxpaint.h sxnet.h sxscroll.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxstore.c $(LIBS)

sxbackup: sxbackup.c bkfiles.c bkfiles.h sxacct.h sxfield.h sxnet.h sxradio.h sxusb.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxbackup.c bkfiles.c $(LIBS) $(CRYPT)

sxprint: sxprint.c sxnet.h sxpaint.h sxfield.h sxchoice.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxprint.c $(LIBS)

sxscan: sxscan.c sxnet.h sxpaint.h sxchoice.h sxdraw.h sxfield.h sxpick.h sxuser.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxscan.c $(LIBS)

sxformat: sxformat.c sxfield.h sxpaint.h sxradio.h sxusb.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxformat.c $(LIBS)

sxlogin: sxlogin.c sxacct.h sxconf.h sxuser.h sxfield.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxlogin.c $(LIBS) $(CRYPT)

sxusers: sxusers.c sxacct.h sxtrash.h sxfield.h sxpaint.h sxradio.h sxscroll.h sxchoice.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxusers.c $(LIBS) $(CRYPT)

sxmon: sxmon.c sxpaint.h sxtheme.h sxscroll.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxmon.c $(LIBS)

sxmount: sxmount.c sxusb.h
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxmount.c

# rcS makes sxstore, sxpkg and sxformat setuid root for the group wheel
# (mode 4750), and sxusers, sxbackup, sxset and sxmount for everybody (4755), at
# every start: see AGENTS.md, User accounts.
install: all
	install -d $(DESTDIR)/usr/bin $(DESTDIR)/usr/share/sxdesk
	install -m 755 sxdesk sxmsg sxfiles sxset sxfract sxstore sxbackup sxprint sxformat sxscan \
		sxlogin sxmount sxusers sxmon $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/sxdesk $(DESTDIR)/usr/bin/sxmsg \
		$(DESTDIR)/usr/bin/sxfiles $(DESTDIR)/usr/bin/sxset $(DESTDIR)/usr/bin/sxfract \
		$(DESTDIR)/usr/bin/sxstore $(DESTDIR)/usr/bin/sxbackup \
		$(DESTDIR)/usr/bin/sxprint $(DESTDIR)/usr/bin/sxformat $(DESTDIR)/usr/bin/sxscan \
		$(DESTDIR)/usr/bin/sxlogin $(DESTDIR)/usr/bin/sxmount \
		$(DESTDIR)/usr/bin/sxusers $(DESTDIR)/usr/bin/sxmon
	install -m 644 $(WALLPAPERS) $(DESTDIR)/usr/share/sxdesk/

clean:
	rm -f sxdesk sxmsg sxfiles sxset sxfract sxstore sxbackup sxprint sxformat sxscan \
		sxlogin sxmount sxusers sxmon
