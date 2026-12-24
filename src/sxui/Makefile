# libsxui.a: windows, buttons, menus and the rest for programs on the
# desktop (see sxui.h and docs/Programming.md), and three example programs.
# build.sh builds it right after ../sxwin and passes CC (musl-gcc), CFLAGS,
# SYSROOT, DESTDIR and PKGDIR; the library and sxui.h go into SYSROOT, so a
# program finds them with -lsxui -lnano-X.
# On a PC: make CC=gcc CFLAGS=-O2 LDSTATIC= after building ../sxwin the same
# way, then run an example under a headless sxwin.
CC ?= cc
AR ?= ar
CFLAGS ?= -Os
DESTDIR ?= /
SYSROOT ?=
PKGDIR ?= $(DESTDIR)/pkg
PKGVERSION ?= 1.0
LDSTATIC ?= -static

SXWIN = ../sxwin
WARN = -Wall -Wextra -Wno-missing-field-initializers -Wno-format-truncation
OBJS = core.o layout.o draw.o basic.o field.o scroll.o slide.o list.o textbox.o \
	canvas.o popup.o dialog.o file.o desk.o sound.o
HDRS = ui.h sxui.h $(SXWIN)/nano-X.h
LIBS = libsxui.a $(SXWIN)/libnano-X.a
EXAMPLES = examples/hello examples/todo examples/timer

all: libsxui.a $(EXAMPLES)

%.o: %.c $(HDRS)
	$(CC) $(CFLAGS) -I$(SXWIN) $(WARN) -c -o $@ $<

libsxui.a: $(OBJS)
	rm -f $@
	$(AR) rcs $@ $(OBJS)

examples/%: examples/%.c $(LIBS) sxui.h
	$(CC) $(LDSTATIC) $(CFLAGS) -I. $(WARN) -o $@ $< $(LIBS)

# the library for other programs, and the Store packages of the examples
install: all
	if [ -n "$(SYSROOT)" ]; then \
		install -d $(SYSROOT)/lib $(SYSROOT)/include; \
		install -m 644 libsxui.a $(SYSROOT)/lib/; \
		install -m 644 sxui.h $(SYSROOT)/include/; \
	fi
	rm -rf $(PKGDIR)/todo $(PKGDIR)/timer
	$(call package,todo,To-Do List,office,A list of things to do)
	$(call package,timer,Timer,accessories,Counts down beside the clock and rings)

# $(call package,ID,NAME,CATEGORY,ABOUT); the small icon is the one in ID.c
define package
	install -d $(PKGDIR)/$(1)/bin $(PKGDIR)/$(1)/lib
	install -m 755 examples/$(1) $(PKGDIR)/$(1)/bin/
	strip $(PKGDIR)/$(1)/bin/$(1)
	install -m 644 examples/$(1)32.txt $(PKGDIR)/$(1)/lib/icon32.txt
	sed -n '/^static const char icon/,/;/s/.*"\(.*\)".*/\1/p' examples/$(1).c \
		> $(PKGDIR)/$(1)/lib/icon16.txt
	printf 'id=$(1)\nname=$(2)\nversion=$(PKGVERSION)\nrun=$(1)\nterm=no\ncategory=$(3)\nabout=$(4)\n' \
		> $(PKGDIR)/$(1)/app.txt
endef

clean:
	rm -f *.o libsxui.a $(EXAMPLES)
