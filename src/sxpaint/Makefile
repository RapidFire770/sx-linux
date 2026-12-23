# sxpaint: Paint (see sxpaint.c), built against the Nano-X style library
# of ../sxwin, which build.sh builds first, and the Image Viewer's picture
# readers in ../sxview. The letters of its text tool are the PDF Reader's
# (../sxread/fonts, /usr/share/sxread). build.sh passes CC (musl-gcc),
# CFLAGS and DESTDIR. On a PC: make CC=gcc CFLAGS=-O2 LDSTATIC= after
# building ../sxwin the same way, then run it under a headless sxwin (with
# CFLAGS='-O2 -DFONT_DIR=\"../sxread/fonts/\"' to find the fonts there).
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static

SXWIN = ../sxwin
DEFS = -DSXLINUX=1 -I$(SXWIN) -I../sxview
LIBS = $(SXWIN)/libnano-X.a
SRCS = sxpaint.c canvas.c files.c deflate.c text.c ../sxview/tjpgd.c
HDRS = paint.h tools.h ../sxview/tjpgd.h ../sxview/tjpgdcnf.h ../sxview/stb_image.h \
	../sxdesk/sxdraw.h ../sxdesk/sxmenu.h ../sxdesk/sxpan.h ../sxdesk/sxpick.h \
	../sxdesk/sxfield.h ../sxdesk/sxtheme.h ../sxdesk/sxmem.h ../sxdesk/sxmix.h

all: sxpaint

sxpaint: $(SRCS) $(HDRS) $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) -Wall -Wno-unused-function -Wno-format-truncation -o $@ $(SRCS) $(LIBS) -lm

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 sxpaint $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/sxpaint

clean:
	rm -f sxpaint
