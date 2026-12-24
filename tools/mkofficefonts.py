#!/usr/bin/env python3
"""Makes the Office programs' fonts (src/sxoffice/fonts), kept in git:

  *.sxf   ready-made pictures of the letters, black and white, for each
          size from 6 to 26 pixels, drawn by FreeType with the fonts' hints:
          the 386 can't do that while somebody types, and without hints
          small letters look ragged
  *.ttf   Carlito and Caladea (as wide as Calibri and Cambria) cut down
          like the PDF Reader's fonts; the other three families are the
          PDF Reader's (/usr/share/sxread)

  tools/mkofficefonts.py [FONTS_DIR]

Needs freetype-py and fontTools (pip install freetype-py fonttools),
fonts-liberation, fonts-crosextra-carlito and fonts-crosextra-caladea. The
licences are in fonts/LICENSE, which is written by hand.

An .sxf file: "SXF1", the number of sizes (2 bytes, as all numbers low byte
first), 2 bytes 0; for each size the pixels, ascent and descent (a byte
each), a 0 and where it starts (4 bytes). There: 224 letters, the bytes 32 to
255 of Windows' code page 1252, 7 bytes each: where its picture is (2 bytes,
from the first picture), its width in whole pixels, how far right and how
far up it starts, its columns and rows. Then the pictures, each row in whole
bytes, the leftmost pixel the highest bit.
"""
import os
import struct
import sys

import freetype as ft
import mkpdfdata

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'src', 'sxoffice', 'fonts')
SIZES = range(6, 27)
STYLES = (('Regular', ''), ('Bold', 'b'), ('Italic', 'i'), ('BoldItalic', 'bi'))
FAMILIES = (('liberation/LiberationSans', 'sans'), ('liberation/LiberationSerif', 'serif'),
            ('liberation/LiberationMono', 'mono'), ('crosextra/Carlito', 'carl'),
            ('crosextra/Caladea', 'cala'))
FLAGS = ft.FT_LOAD_RENDER | ft.FT_LOAD_TARGET_MONO


def pictures(src, dst):
    face = ft.Face(src)
    parts, heads = [], []
    at = 8 + 8 * len(SIZES)
    for size in SIZES:
        face.set_pixel_sizes(0, size)
        table, bits, same = b'', b'', {}
        for code in range(32, 256):
            try:
                u = ord(bytes([code]).decode('cp1252'))
            except UnicodeDecodeError:
                u = 0
            if not u or not face.get_char_index(u):
                table += bytes(7)
                continue
            face.load_char(chr(u), FLAGS)
            g, b = face.glyph, face.glyph.bitmap
            wide = (b.width + 7) // 8
            pic = b''.join(bytes(b.buffer[r * b.pitch:r * b.pitch + wide]) for r in range(b.rows))
            if pic not in same:
                same[pic] = len(bits)
                bits += pic
            table += struct.pack('<HBbbBB', same[pic], g.advance.x >> 6, g.bitmap_left,
                                 g.bitmap_top, b.width, b.rows)
        part = table + bits
        up = (face.ascender * size + face.units_per_EM - 1) // face.units_per_EM
        down = (-face.descender * size + face.units_per_EM - 1) // face.units_per_EM
        heads.append(struct.pack('<BBBBI', size, up, down, 0, at))
        parts.append(part)
        at += len(part)
    with open(dst, 'wb') as f:
        f.write(b'SXF1' + struct.pack('<HH', len(SIZES), 0) + b''.join(heads) + b''.join(parts))
    print('%s: %d bytes' % (os.path.basename(dst), at))


def main():
    top = sys.argv[1] if len(sys.argv) > 1 else '/usr/share/fonts/truetype'
    os.makedirs(OUT, exist_ok=True)
    for path, short in FAMILIES:
        for style, s in STYLES:
            src = os.path.join(top, '%s-%s.ttf' % (path, style))
            pictures(src, os.path.join(OUT, short + s + '.sxf'))
            if path.startswith('crosextra'):
                mkpdfdata.cut(src, os.path.join(OUT, short + s + '.ttf'), mkpdfdata.the_letters(),
                              '%s %s' % (path, style))


if __name__ == '__main__':
    main()
