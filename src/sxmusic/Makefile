# sxmusic: the Music Player (see sxmusic.c), SX-ELKS's, built against the
# Nano-X style library of ../sxwin. It is not on the card: install puts
# the Store package's files (app.txt, bin/, lib/) in $(PKGDIR)/music,
# which build.sh sets and packs with tools/mkpkg.sh into the Store bundle.
# The sample songs in songs/ come from mksongs.py and are kept in git.
# On a PC: make CC=gcc CFLAGS=-O2 LDSTATIC= after building ../sxwin the
# same way; sxmusic -t FILE.mid plays without a window (it needs the chip).
CC ?= cc
CFLAGS ?= -Os
LDSTATIC ?= -static
PKGDIR ?= pkg
# build.sh sets PKGVERSION to the time of the last change to the sources
# (yymmdd.HHMM), so the Store offers an update whenever the program, or
# what it is linked with, changed.
PKGVERSION ?= 0

SXWIN = ../sxwin
DEFS = -DSXLINUX=1 -I$(SXWIN) -I../sxdesk
LIBS = $(SXWIN)/libnano-X.a

all: sxmusic

sxmusic: sxmusic.c ../sxdesk/sxopl.h ../sxdesk/sxpaint.h $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) -Wall -Wno-unused-function -o $@ sxmusic.c $(LIBS)

install: all
	rm -rf $(PKGDIR)/music
	install -d $(PKGDIR)/music/bin $(PKGDIR)/music/lib
	install -m 755 sxmusic $(PKGDIR)/music/bin/
	strip $(PKGDIR)/music/bin/sxmusic
	install -m 644 songs/*.mid $(PKGDIR)/music/lib/
	install -m 644 icon32.txt icon16.txt $(PKGDIR)/music/lib/
	printf 'id=music\nname=Music Player\nversion=$(PKGVERSION)\nrun=sxmusic\nterm=no\ncategory=sound\nabout=Plays MIDI songs (.mid) on the sound chip\n' \
		> $(PKGDIR)/music/app.txt

clean:
	rm -f sxmusic
	rm -rf pkg
