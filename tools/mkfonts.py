#!/usr/bin/env python3
"""Make src/sxwin/fonts.h from Microwindows' compiled bitmap fonts.

The desktop uses the two fonts SX-ELKS's Nano-X used, so text looks and
measures the same: winFreeSansSerif11x13 (proportional, "System") and
X6x13 (fixed, "SystemFixed"). Microwindows keeps them as C files with an
ASCII picture of every glyph; this keeps only the bits, one 16-bit word
per row (glyphs are at most 16 pixels wide), and the widths.

Two more for Settings' choices: winFreeSystem14x16 (bold, "SystemBold"),
for large title bars, and the PC's 8x16 VGA font ("Fixed8x16") from
Linux's drivers/video/console/font_8x16.c, for a large Terminal. That one
is in the PC's code page 437, so its glyphs are moved to Latin-1, the
code sxwin's text uses, and 1-31 get the DEC line-drawing characters
that X6x13 has there (the Terminal draws boxes with them).

Usage: tools/mkfonts.py MICROWINDOWS_SRC LINUX_SRC > src/sxwin/fonts.h
(LINUX_SRC: work/gray386linux/src/linux-3.7.10 after build.sh fetch.)
Python 3 standard library only.
"""
import re
import sys


def parse(path, bits_name, height=13):
    text = open(path, encoding="latin-1").read()
    # drop the glyph pictures (comments) first
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    m = re.search(r"%s\[\]\s*=\s*\{(.*?)\};" % re.escape(bits_name), text, re.S)
    words = [int(w, 16) for w in re.findall(r"0x[0-9a-fA-F]+", m.group(1))]
    widths = None
    m = re.search(r"_width\[\]\s*=\s*\{(.*?)\};", text, re.S)
    if m:
        widths = [int(w) for w in re.findall(r"\d+", m.group(1))]
    # glyphs that share bits (a character->glyph table): give each its own
    m = re.search(r"_offset\[\]\s*=\s*\{(.*?)\};", text, re.S)
    if m:
        offs = [int(w) for w in re.findall(r"\d+", m.group(1))]
        words = [w for o in offs for w in words[o:o + height]]
    return words, widths


def emit(name, words, widths, w, h, ascent, first, size):
    print("/* %s: %d characters from %d, %d pixels high, ascent %d */"
          % (name, size, first, h, ascent))
    print("static const unsigned short %s_bits[] = {" % name)
    for i in range(0, len(words), h):
        print("\t" + ", ".join("0x%04x" % x for x in words[i:i + h]) + ",")
    print("};")
    if widths:
        print("static const unsigned char %s_width[] = {" % name)
        for i in range(0, len(widths), 16):
            print("\t" + ", ".join(str(x) for x in widths[i:i + 16]) + ",")
        print("};")
    print("static const struct sxfont %s = { \"%s\", %d, %d, %d, %d, %d, %s_bits, %s };"
          % (name, name, w, h, ascent, first, size, name,
             (name + "_width") if widths else "0"))
    print()


# X6x13's characters 1-31: DEC special graphics, as Unicode
DEC = ("\u25c6\u2592\u2409\u240c\u240d\u240a\u00b0\u00b1\u2424\u240b"
       "\u2518\u2510\u250c\u2514\u253c\u23ba\u23bb\u2500\u23bc\u23bd"
       "\u251c\u2524\u2534\u252c\u2502\u2264\u2265\u03c0\u2260\u00a3"
       "\u00b7")
# what code page 437 lacks: the nearest it has
NEAR = {"\u23ba": "\u2500", "\u23bb": "\u2500", "\u23bc": "\u2500",
        "\u23bd": "_", "\u2409": "\u2192", "\u240c": "\u2193",
        "\u240d": "\u2190", "\u240a": "\u2193", "\u2424": "\u2193",
        "\u240b": "\u2191", "\u2260": "\u2261", "\u00b8": ",",
        "\u00a4": "o", "\u00a8": '"', "\u00a9": "c", "\u00ad": "-",
        "\u00ae": "R", "\u00af": "-", "\u00b3": "3", "\u00b4": "'",
        "\u00b9": "1", "\u00be": "?", "\u00d7": "x"}


def vga_font(linux):
    """Linux's 8x16 VGA font, moved to Latin-1 (256 glyphs)."""
    path = linux.rstrip("/") + "/drivers/video/console/font_8x16.c"
    text = re.sub(r"/\*.*?\*/", "", open(path, encoding="latin-1").read(), flags=re.S)
    m = re.search(r"fontdata_8x16\[FONTDATAMAX\]\s*=\s*\{(.*?)\};", text, re.S)
    data = [int(w, 16) for w in re.findall(r"0x[0-9a-fA-F]+", m.group(1))]
    assert len(data) == 4096, len(data)
    words = []
    for ch in range(256):
        if ch == 0 or ch == 127:
            u = " "
        elif ch < 32:
            u = DEC[ch - 1]
        elif 0x80 <= ch < 0xa0:
            u = " "		# C1 controls: nothing to show
        else:
            u = bytes([ch]).decode("latin-1")
        u = NEAR.get(u, u)
        try:
            g = u.encode("cp437")[0]
        except UnicodeEncodeError:
            g = ord("?")
        words += [b << 8 for b in data[g * 16:g * 16 + 16]]
    return words


def main():
    src = sys.argv[1].rstrip("/") + "/fonts/compiled/"
    print("/*")
    print(" * Bitmap fonts for sxwin, made by tools/mkfonts.py from Microwindows")
    print(" * (https://github.com/ghaerr/microwindows, src/fonts/compiled).")
    print(" * winFreeSansSerif11x13: Free Sans Serif 8, (c) 1999")
    print(" * darran@rimron.co.uk, from Microwindows (MPL/GPL).")
    print(" * X6x13: the X11 misc-fixed 6x13 font, public domain.")
    print(" * winFreeSystem14x16: Free System 10, (c) 1999 darran@rimron.co.uk,")
    print(" * from Microwindows (MPL/GPL).")
    print(" * Fixed8x16: the VGA 8x16 font from Linux 3.7's")
    print(" * drivers/video/console/font_8x16.c (GPL v2), moved to Latin-1.")
    print(" * One 16-bit word per glyph row, leftmost pixel in bit 15.")
    print(" */")
    print()
    words, widths = parse(src + "winFreeSansSerif11x13.c",
                          "winFreeSansSerif11x13_bits")
    assert len(words) == 224 * 13 and len(widths) == 224, (len(words), len(widths))
    emit("font_sans", words, widths, 11, 13, 11, 32, 224)
    words, widths = parse(src + "X6x13.c", "_X6x13_bits")
    assert len(words) == 256 * 13, len(words)
    emit("font_fixed", words, None, 6, 13, 11, 0, 256)
    words, widths = parse(src + "winFreeSystem14x16.c",
                          "winFreeSystem14x16_bits", 16)
    assert len(words) == 224 * 16 and len(widths) == 224, (len(words), len(widths))
    emit("font_bold", words, widths, 14, 16, 13, 32, 224)
    emit("font_fixed16", vga_font(sys.argv[2]), None, 8, 16, 12, 0, 256)


main()
