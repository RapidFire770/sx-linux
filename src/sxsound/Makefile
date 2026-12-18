# sxsound: the FM sound chip from the shell (see sxsound.c), SX-ELKS's.
# rcK runs "sxsound off" at shut down. build.sh passes CC (musl-gcc),
# CFLAGS and DESTDIR. On a PC: make CC=gcc CFLAGS=-O2 LDSTATIC= (as root
# it then talks to a real chip at 0x388, if the PC has one).
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static

all: sxsound

sxsound: sxsound.c ../sxdesk/sxopl.h
	$(CC) $(LDSTATIC) $(CFLAGS) -DSXLINUX=1 -I../sxdesk -Wall -Wno-unused-function -o $@ sxsound.c

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 sxsound $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/sxsound

clean:
	rm -f sxsound
