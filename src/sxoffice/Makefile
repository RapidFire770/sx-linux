# sxoffice: the Office programs: the Word Processor (sxwrite.c; doc.h and
# write.h say what the other files do), the Spreadsheet (sxsheet.c; sheet.h
# and grid.h) and the Presentations (sxshow.c; slide.h and deck.h), built with
# the desktop's library in ../sxui, the Image Viewer's JPEG decoder and Paint's deflate. They are a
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
SHARED = app.c parts.c util.c zip.c xml.c rels.c font.c pics.c png.c pdfw.c ../sxpaint/deflate.c ../sxview/tjpgd.c
WRITE = sxwrite.c wedit.c wput.c wbars.c finder.c wdialog.c wpage.c view.c place.c doc.c layout.c show.c \
	import.c odf.c odt.c docx.c export.c pdftext.c
SHEET = sxsheet.c gridv.c gedit.c gcmds.c gbars.c gdialog.c celltext.c chart.c paper.c \
	cells.c formula.c calc.c func.c format.c book.c ods.c xlsx.c csv.c
SHOW = sxshow.c slidev.c smouse.c stext.c sedit.c slist.c sbars.c sdialog.c present.c \
	wedit.c finder.c wdialog.c place.c doc.c layout.c import.c pdftext.c odf.c \
	deck.c geo.c geopath.c preset.c designs.c scene.c surf.c deckpdf.c plot.c odfplot.c \
	odp.c odpw.c pptx.c pptxw.c
HDRS = office.h app.h doc.h import.h odf.h view.h place.h write.h sheet.h grid.h func.h book.h celltext.h \
	chart.h paper.h slide.h deck.h geopath.h plot.h icons.h $(SXUI)/sxui.h $(SXWIN)/nano-X.h \
	../sxview/tjpgd.h ../sxview/tjpgdcnf.h ../sxview/stb_image.h

all: sxwrite sxsheet sxshow

sxwrite: $(WRITE) $(SHARED) $(HDRS) $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) -Wall -Wno-unused-function -o $@ $(WRITE) $(SHARED) $(LIBS)

sxsheet: $(SHEET) $(SHARED) $(HDRS) $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) -Wall -Wno-unused-function -o $@ $(SHEET) $(SHARED) $(LIBS) -lm

sxshow: $(SHOW) $(SHARED) $(HDRS) $(LIBS)
	$(CC) $(LDSTATIC) $(CFLAGS) $(DEFS) -Wall -Wno-unused-function -o $@ $(SHOW) $(SHARED) $(LIBS) -lm

install: all
	rm -rf $(PKGDIR)/office
	install -d $(PKGDIR)/office/bin $(PKGDIR)/office/lib
	install -m 755 sxwrite sxsheet sxshow $(PKGDIR)/office/bin/
	strip $(PKGDIR)/office/bin/sxwrite $(PKGDIR)/office/bin/sxsheet $(PKGDIR)/office/bin/sxshow
	install -m 644 fonts/*.sxf fonts/*.ttf write32.txt write16.txt \
		sheet32.txt sheet16.txt show32.txt show16.txt $(PKGDIR)/office/lib/
	install -m 644 fonts/LICENSE $(PKGDIR)/office/lib/license.txt
	install -m 644 write32.txt $(PKGDIR)/office/lib/icon32.txt
	install -m 644 write16.txt $(PKGDIR)/office/lib/icon16.txt
	printf 'id=office\nname=Office\nversion=$(PKGVERSION)\nrun=sxwrite\nterm=no\ncategory=office\nabout=Word Processor (.odt, .docx), Spreadsheet (.ods, .xlsx) and Presentations (.odp, .pptx), with PDF\nentry=Word Processor|sxwrite|write\nentry=Spreadsheet|sxsheet|sheet\nentry=Presentations|sxshow|show\n' \
		> $(PKGDIR)/office/app.txt

clean:
	rm -f sxwrite sxsheet sxshow
	rm -rf pkg
