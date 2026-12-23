# nxedit: the Text Editor. It is SX-ELKS's Text Editor (Microwindows'
# nxedit with SX-ELKS's patches) built against the Nano-X style library
# of ../sxwin, which build.sh builds first. build.sh passes CC
# (musl-gcc), CFLAGS and DESTDIR.
# On a PC: make CC=gcc CFLAGS=-O2 LDSTATIC= after building ../sxwin the
# same way, then run it with ../sxwin/sxwin in SXWIN_HEADLESS mode.
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static

SXWIN = ../sxwin
DEFS = -DSXLINUX=1 -DUNIX=1 -DLINUX=1 -I$(SXWIN)
# upstream code: only the warnings that point at real mistakes
WARN = -Wall -Wno-unused-function -Wno-unused-result -Wno-unused-variable \
	-Wno-unused-but-set-variable -Wno-format-truncation -Wno-parentheses \
	-Wno-misleading-indentation -Wno-pointer-sign -Wno-char-subscripts
LIBS = $(SXWIN)/libnano-X.a

all: nxedit

nxedit: nxedit.c ../sxdesk/sxfield.h mdview.c undo.c $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ nxedit.c $(LIBS)

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 nxedit $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/nxedit

clean:
	rm -f nxedit
