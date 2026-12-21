# sl: the steam locomotive that runs across the Terminal, by Toyoda
# Masashi (LICENSE), ELKS's copy as in SX-ELKS's Store. A text program
# without curses (curses.h). build.sh passes CC (musl-gcc), CFLAGS and
# DESTDIR. On a PC: make CC=gcc CFLAGS=-O2 LDSTATIC=
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static

all: sl

sl: sl.c sl.h curses.h
	$(CC) $(LDSTATIC) $(CFLAGS) -Wall -Wno-unused-function -Wno-misleading-indentation -o $@ sl.c

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 sl $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/sl

clean:
	rm -f sl
