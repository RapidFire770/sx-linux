# sxpdf: makes a PDF file of a text file or a picture (see sxpdf.c). The
# Print window's "PDF file" runs it. stb_image.h (public domain) comes from
# ../sxview. build.sh passes CC (musl-gcc), CFLAGS and DESTDIR; on a PC:
# make CC=gcc CFLAGS=-O2 LDSTATIC=
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static

all: sxpdf

sxpdf: sxpdf.c ../sxview/stb_image.h
	$(CC) $(LDSTATIC) $(CFLAGS) -I../sxview -Wall -Wno-unused-function -o $@ sxpdf.c

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 sxpdf $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/sxpdf

clean:
	rm -f sxpdf
