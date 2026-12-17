# sxpkg: installs Store packages on the data partition /data, and the
# System Update on the root (see sxpkg.c). It came from SX-ELKS
# (src/sxpkg there). build.sh passes CC (musl-gcc), CFLAGS and DESTDIR.
# On a PC: make CC=gcc CFLAGS='-O2 -DSYSROOT=\"/tmp/sysroot\" -DHOSTTEST'
# LDSTATIC= tries it in a test folder.
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static

DEFS = -DSXLINUX=1 -I../sxdesk
WARN = -Wall -Wno-unused-function -Wno-unused-result -Wno-format-truncation -Wno-stringop-truncation

all: sxpkg

sxpkg: sxpkg.c ../sxdesk/sxcpu.h
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) $(WARN) -o $@ sxpkg.c

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 sxpkg $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/sxpkg

clean:
	rm -f sxpkg
