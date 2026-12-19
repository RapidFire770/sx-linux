# sudo: run a command as root, for the group wheel. build.sh passes CC
# (musl-gcc), CFLAGS and DESTDIR. rcS makes it setuid root at every start.
# On a PC: make CC=gcc CFLAGS='-O2 -DSYSROOT=\"/tmp/sxl\"' LDSTATIC= LIBS=-lcrypt (it
# then checks SYSROOT/etc/shadow and runs the command as you).
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static
LIBS ?=

all: sudo

sudo: sudo.c
	$(CC) $(LDSTATIC) $(CFLAGS) -Wall -o $@ sudo.c $(LIBS)

install: sudo
	install -d $(DESTDIR)/usr/bin
	install -m 4755 sudo $(DESTDIR)/usr/bin/sudo
	strip $(DESTDIR)/usr/bin/sudo

clean:
	rm -f sudo
