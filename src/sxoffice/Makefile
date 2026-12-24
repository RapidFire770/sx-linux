# sxoffice: the Office programs, so far the Word Processor (sxwrite.c; doc.h
# and write.h say what the other files do), built with the desktop's library
# in ../sxui, the Image Viewer's JPEG decoder and Paint's deflate. They are a
# Store package, not part of the card's system: "make install" puts it in
# PKGDIR, and build.sh's image step packs it. fonts/ (tools/mkofficefonts.py)
# and icons.h (mkicons.py) are made and kept in git. On a PC:
#	make CC=gcc CFLAGS='-O2 -DOFFICE_DIR=\"fonts/\" \
#		-DREAD_DIR=\"../sxread/fonts/\"' LDSTATIC=
# after building ../sxwin and ../sxui the same way.
CC ?= cc
CFLAGS ?= -Os
LDSTATIC ?= -static
PKGDIR ?= pkg
PKGVERSION ?= 0

SXWIN = ../sxwin
SXUI = ../sxui
DEFS = -DSXLINUX=1 -I$(SXWIN) -I$(SXUI) -I../sxview
LIBS = $(SXUI)/libsxui.a $(SXWIN)/libnano-X.a
SHARED = util.c zip.c xml.c rels.c font.c pics.c pdfw.c ../sxpaint/deflate.c ../sxview/tjpgd.c
WRITE = sxwrite.c wedit.c wbars.c wdialog.c view.c doc.c layout.c show.c \
	import.c odt.c docx.c export.c
HDRS = office.h doc.h import.h view.h write.h icons.h $(SXUI)/sxui.h $(SXWIN)/nano-X.h \
	../sxview/tjpgd.h ../sxview/tjpgdcnf.h ../sxview/stb_image.h

all: sxwrite

sxwrite: $(WRITE) $(SHARED) $(HDRS) $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) -Wall -Wno-unused-function -o $@ $(WRITE) $(SHARED) $(LIBS)

install: all
	rm -rf $(PKGDIR)/office
	install -d $(PKGDIR)/office/bin $(PKGDIR)/office/lib
	install -m 755 sxwrite $(PKGDIR)/office/bin/
	strip $(PKGDIR)/office/bin/sxwrite
	install -m 644 fonts/*.sxf fonts/*.ttf write32.txt write16.txt $(PKGDIR)/office/lib/
	install -m 644 fonts/LICENSE $(PKGDIR)/office/lib/license.txt
	install -m 644 write32.txt $(PKGDIR)/office/lib/icon32.txt
	install -m 644 write16.txt $(PKGDIR)/office/lib/icon16.txt
	printf 'id=office\nname=Office\nversion=$(PKGVERSION)\nrun=sxwrite\nterm=no\ncategory=office\nabout=Word Processor for .odt and .docx documents, with PDF\nentry=Word Processor|sxwrite|write\n' \
		> $(PKGDIR)/office/app.txt

clean:
	rm -f sxwrite
	rm -rf pkg
