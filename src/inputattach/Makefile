# inputattach: the touchpad on COM2 as a Linux mouse.
CC ?= cc
CFLAGS ?= -Os
DESTDIR ?= /

all: inputattach

inputattach: inputattach.c
	$(CC) -static $(CFLAGS) -no-pie -Wall -o $@ inputattach.c

install: inputattach
	install -d $(DESTDIR)/usr/sbin
	install -m 755 inputattach $(DESTDIR)/usr/sbin/inputattach
	strip $(DESTDIR)/usr/sbin/inputattach

clean:
	rm -f inputattach
