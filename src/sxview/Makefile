# sxview: the Image Viewer (see sxview.c), built against the Nano-X style
# library of ../sxwin, which build.sh builds first. tjpgd.c (ChaN's
# TJpgDec R0.03, set up in tjpgdcnf.h) reads JPEGs; stb_image.h (public
# domain) the other kinds. build.sh passes CC (musl-gcc), CFLAGS and
# DESTDIR. On a PC: make CC=gcc CFLAGS=-O2 LDSTATIC= after building
# ../sxwin the same way, then run it under a headless sxwin.
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static

SXWIN = ../sxwin
DEFS = -DSXLINUX=1 -I$(SXWIN)
LIBS = $(SXWIN)/libnano-X.a

all: sxview

sxview: sxview.c tjpgd.c tjpgd.h tjpgdcnf.h stb_image.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) -Wall -Wno-unused-function -Wno-format-truncation -o $@ sxview.c tjpgd.c $(LIBS) -lm

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 sxview $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/sxview

clean:
	rm -f sxview
