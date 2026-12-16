# sxdemo: the window-drag smoothness test from the Linux test card.
# build.sh passes CC (musl-gcc), CFLAGS and DESTDIR.
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /

all: sxdemo

sxdemo: sxdemo.c font8x16.h
	$(CC) -static $(CFLAGS) -no-pie -Wall -Wno-unused-function -o $@ sxdemo.c

install: sxdemo
	install -d $(DESTDIR)/usr/bin
	install -m 755 sxdemo $(DESTDIR)/usr/bin/sxdemo
	strip $(DESTDIR)/usr/bin/sxdemo

clean:
	rm -f sxdemo
