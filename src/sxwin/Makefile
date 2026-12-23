# sxwin: the display server, its Nano-X style library (libnano-X.a) and
# sxwtest, a test and benchmark program. build.sh builds this first and
# passes CC (musl-gcc), CFLAGS, SYSROOT and DESTDIR; the library and
# nano-X.h go into SYSROOT so the other programs in src/ can use them.
# On a PC: make CC=gcc CFLAGS=-O2, then run with SXWIN_HEADLESS=1.
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /
SYSROOT ?=
AR ?= ar
LDSTATIC ?= -static

WARN = -Wall -Wno-unused-function
# memcpy and memset as calls to musl's, which move 4 bytes an
# instruction (rep movsl / stosl). Under -Os gcc puts rep movsb inline
# instead: a byte at a time, which made painting (a memcpy to video
# memory per row and plane) take 0.78 us a byte on the laptop's bus
# against 0.30 for musl's memcpy.
STROPS = -mstringop-strategy=libcall
SRV = server.o win.o wm.o pic.o screen.o input.o
HDRS = sxwin.h nano-X.h proto.h common.h fonts.h fast.h

all: sxwin libnano-X.a sxwtest

%.o: %.c $(HDRS)
	$(CC) $(CFLAGS) $(STROPS) $(WARN) -c -o $@ $<

sxwin: $(SRV)
	$(CC) $(LDSTATIC) $(CFLAGS) -o $@ $(SRV)

libnano-X.a: lib.o clip.o
	rm -f $@
	$(AR) rcs $@ lib.o clip.o

sxwtest: sxwtest.o libnano-X.a
	$(CC) $(LDSTATIC) $(CFLAGS) -o $@ sxwtest.o libnano-X.a

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 sxwin $(DESTDIR)/usr/bin/sxwin
	install -m 755 sxwtest $(DESTDIR)/usr/bin/sxwtest
	strip $(DESTDIR)/usr/bin/sxwin $(DESTDIR)/usr/bin/sxwtest
	if [ -n "$(SYSROOT)" ]; then \
		install -d $(SYSROOT)/lib $(SYSROOT)/include; \
		install -m 644 libnano-X.a $(SYSROOT)/lib/libnano-X.a; \
		install -m 644 nano-X.h $(SYSROOT)/include/nano-X.h; \
	fi

clean:
	rm -f *.o sxwin sxwtest libnano-X.a
