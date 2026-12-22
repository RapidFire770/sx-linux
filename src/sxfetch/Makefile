# sxfetch: the system's facts in the Terminal, beside a logo (see
# sxfetch.c). build.sh passes CC (musl-gcc), CFLAGS and DESTDIR; on a PC:
# make CC=gcc CFLAGS=-O2 LDSTATIC=
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static

all: sxfetch

sxfetch: sxfetch.c ../sxdesk/sxinfo.h
	$(CC) $(LDSTATIC) $(CFLAGS) -Wall -Wno-format-truncation -o $@ sxfetch.c

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 sxfetch $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/sxfetch

clean:
	rm -f sxfetch
