#!/usr/bin/env python3
"""Make src/sxwin/fonts.h from Microwindows' compiled bitmap fonts.

The desktop uses the two fonts SX-ELKS's Nano-X used, so text looks and
measures the same: winFreeSansSerif11x13 (proportional, "System") and
X6x13 (fixed, "SystemFixed"). Microwindows keeps them as C files with an
ASCII picture of every glyph; this keeps only the bits, one 16-bit word
per row (glyphs are at most 16 pixels wide), and the widths.

Usage: tools/mkfonts.py MICROWINDOWS_SRC > src/sxwin/fonts.h
Python 3 standard library only.
"""
import re
import sys


def parse(path, bits_name):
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
        words = [w for o in offs for w in words[o:o + 13]]
    return words, widths


def emit(name, words, widths, w, h, ascent, first, size):
    print("/* %s: %d characters from %d, %d pixels high, ascent %d */"
          % (name, size, first, h, ascent))
    print("static const unsigned short %s_bits[] = {" % name)
    for i in range(0, len(words), 13):
        print("\t" + ", ".join("0x%04x" % x for x in words[i:i + 13]) + ",")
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


def main():
    src = sys.argv[1].rstrip("/") + "/fonts/compiled/"
    print("/*")
    print(" * Bitmap fonts for sxwin, made by tools/mkfonts.py from Microwindows")
    print(" * (https://github.com/ghaerr/microwindows, src/fonts/compiled).")
    print(" * winFreeSansSerif11x13: Free Sans Serif 8, (c) 1999")
    print(" * darran@rimron.co.uk, from Microwindows (MPL/GPL).")
    print(" * X6x13: the X11 misc-fixed 6x13 font, public domain.")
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


main()
