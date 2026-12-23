# sxread: the PDF Reader (see sxread.c), built against the Nano-X style
# library of ../sxwin, which build.sh builds first, and the Image Viewer's
# JPEG decoders in ../sxview. fonts/*.ttf are what a document that brings
# no fonts of its own is drawn with; tools/mkpdfdata.py makes them and
# names.h, and both are kept in git. build.sh passes CC (musl-gcc), CFLAGS
# and DESTDIR. On a PC: make CC=gcc CFLAGS=-O2 LDSTATIC= after building
# ../sxwin the same way, then run it under a headless sxwin (with
# CFLAGS='-O2 -DFONT_DIR=\"fonts/\"' to find the fonts here).
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
LDSTATIC ?= -static

SXWIN = ../sxwin
DEFS = -DSXLINUX=1 -I$(SXWIN) -I../sxview
LIBS = $(SXWIN)/libnano-X.a
SRCS = sxread.c pdf.c crypt.c stream.c font.c raster.c page.c ../sxview/tjpgd.c
HDRS = pdf.h names.h ../sxview/tjpgd.h ../sxview/tjpgdcnf.h ../sxview/stb_image.h \
	../sxdesk/sxbar.h ../sxdesk/sxpan.h ../sxdesk/sxpick.h ../sxdesk/sxtheme.h

all: sxread

sxread: $(SRCS) $(HDRS) $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) -Wall -Wno-unused-function -Wno-format-truncation -o $@ $(SRCS) $(LIBS) -lm

install: all
	install -d $(DESTDIR)/usr/bin $(DESTDIR)/usr/share/sxread
	install -m 755 sxread $(DESTDIR)/usr/bin/
	strip $(DESTDIR)/usr/bin/sxread
	install -m 644 fonts/*.ttf fonts/LICENSE $(DESTDIR)/usr/share/sxread/

clean:
	rm -f sxread
