#!/usr/bin/env python3
"""Makes the Office programs' fonts (src/sxoffice/fonts), kept in git:

a file NAME.sxf for each family. In it are, for each of its styles,

  - ready-made pictures of the letters, black and white, for each size from
    6 to 26 pixels, drawn by FreeType with hints: the 386 can't do that while
    somebody types, and without hints small letters look ragged
  - the font itself, cut down like the PDF Reader's. Not for Liberation's
    three families: they are the PDF Reader's (/usr/share/sxread)

One file for all styles, since a Store package has room for 64 files.

  tools/mkofficefonts.py NPM_DIR [FAMILY...]

FAMILY is a short name of the lists below; without one, all are made. Needs
freetype-py and fontTools (pip install freetype-py fonttools), the packages
fonts-liberation, fonts-crosextra-carlito, fonts-crosextra-caladea,
fonts-dejavu-core, fonts-dejavu-extra and fonts-texgyre, and in NPM_DIR the
unpacked npm packages @expo-google-fonts/NAME, each in a folder NAME: anton,
comic-relief, eb-garamond, fira-sans, gelasio, inconsolata, lato, montserrat,
open-sans and roboto. The licences are in fonts/LICENSE, which is written by
hand.

The fonts of the second list have no hints that are good for black and white
pictures, so FreeType hints them itself. That makes the stems of many a
regular font 2 pixels wide when they should be 1.4, and it looks bold. So
the outlines are made thinner first, for each size as much as it takes.

An .sxf file: "SXF2", then for the regular, bold, italic and bold italic
style where its .ttf file starts and how long it is, and the same for the
pictures (u32 each, 0: there is none). The pictures: "SXF1", the number of sizes (2 bytes, as all numbers low byte
first), 2 bytes 0; for each size the pixels, ascent and descent (a byte
each), a 0 and where it starts (4 bytes). There: 224 letters, the bytes 32 to
255 of Windows' code page 1252, 7 bytes each: where its picture is (2 bytes,
from the first picture), its width in whole pixels, how far right and how
far up it starts, its columns and rows. Then the pictures, each row in whole
bytes, the leftmost pixel the highest bit.
"""
import io
import math
import os
import struct
import sys
import tempfile

import freetype as ft
from fontTools import subset
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont, newTable
import mkpdfdata

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'src', 'sxoffice', 'fonts')
SIZES = range(6, 27)
STYLES = ('Regular', 'Bold', 'Italic', 'BoldItalic')
FAMILIES = (('liberation/LiberationSans', 'sans'), ('liberation/LiberationSerif', 'serif'),
            ('liberation/LiberationMono', 'mono'), ('crosextra/Carlito', 'carl'),
            ('crosextra/Caladea', 'cala'))
FLAGS = ft.FT_LOAD_RENDER | ft.FT_LOAD_TARGET_MONO
SLANT = math.tan(math.radians(11))


def google(name, own):
    """a regular, bold, italic, bold italic font of an npm package"""
    return ['%s/package/%s/%s_%s.ttf' % (name, s, own, s) for s in
            ('400Regular', '700Bold', '400Regular_Italic', '700Bold_Italic')]


def gyre(name):
    return ['/usr/share/texmf/fonts/opentype/public/tex-gyre/texgyre%s-%s.otf' % (name, s)
            for s in ('regular', 'bold', 'italic', 'bolditalic')]


def dejavu(name):
    return ['/usr/share/fonts/truetype/dejavu/%s%s.ttf' % (name, s)
            for s in ('', '-Bold', '-Oblique', '-BoldOblique')]


# short name, the four fonts, how much wider. None: there is no such style
# (font.c knows which); a number: that font, slanted
OTHERS = (
    ('gela', google('gelasio', 'Gelasio'), 1),
    ('verd', dejavu('DejaVuSans'), 1),
    ('taho', dejavu('DejaVuSansCondensed'), .957),
    ('fira', google('fira-sans', 'FiraSans'), 1),
    ('comi', google('comic-relief', 'ComicRelief')[:2] + [0, 1], 1),
    ('anto', google('anton', 'Anton')[:1] + [None, 0, None], 1),
    ('gara', google('eb-garamond', 'EBGaramond'), 1),
    ('page', gyre('pagella'), 1),
    ('adve', gyre('adventor'), 1),
    ('hecn', gyre('heroscn'), 1),
    ('chor', [gyre('chorus')[0].replace('regular', 'mediumitalic'), None, None, None], 1),
    ('open', google('open-sans', 'OpenSans'), 1),
    ('robo', google('roboto', 'Roboto'), 1),
    ('lato', google('lato', 'Lato'), 1),
    ('mont', google('montserrat', 'Montserrat'), 1),
    # Consolas is a tenth wider
    ('inco', google('inconsolata', 'Inconsolata')[:2] + [0, 1], 1126 / 1024),
)


def plain(src, wider, slant):
    """the font with only our letters, each one outline of its own, wider or
    slanted; a PostScript font becomes a TrueType one"""
    f = TTFont(src)
    o = subset.Options()
    o.layout_features = []
    o.notdef_outline = True
    o.hinting = False
    o.drop_tables += ['GPOS', 'GSUB', 'GDEF', 'kern', 'DSIG', 'meta', 'FFTM', 'gasp', 'STAT']
    s = subset.Subsetter(o)
    s.populate(unicodes=mkpdfdata.the_letters())
    s.subset(f)
    letters, order = f.getGlyphSet(), f.getGlyphOrder()
    new = {}
    for n in order:
        rec = DecomposingRecordingPen(letters)
        letters[n].draw(rec)
        pen = TTGlyphPen(None)
        to = Cu2QuPen(pen, f['head'].unitsPerEm / 2000, reverse_direction='CFF ' in f) \
            if 'CFF ' in f else pen
        rec.replay(TransformPen(to, (wider, 0, slant, 1, 0, 0)))
        new[n] = pen.glyph()
    if 'CFF ' in f:
        del f['CFF ']
        for t in ('VORG',):
            if t in f:
                del f[t]
        f.sfntVersion = '\0\1\0\0'
        f['loca'] = newTable('loca')
        m = f['maxp']
        m.tableVersion = 0x10000
        for k in ('maxZones', 'maxTwilightPoints', 'maxStorage', 'maxFunctionDefs',
                  'maxInstructionDefs', 'maxStackElements', 'maxSizeOfInstructions',
                  'maxComponentElements', 'maxComponentDepth', 'maxPoints', 'maxContours',
                  'maxCompositePoints', 'maxCompositeContours'):
            setattr(m, k, 1 if k == 'maxZones' else 0)
        f['post'].formatType = 3
    set_glyphs(f, order, new, wider)
    return f


def set_glyphs(f, order, new, wider=1):
    g = f['glyf'] = newTable('glyf')
    g.glyphs, g.glyphOrder = new, order
    for n in order:
        wide = round(f['hmtx'][n][0] * wider)
        new[n].recalcBounds(g)
        f['hmtx'][n] = (wide, getattr(new[n], 'xMin', 0) if new[n].numberOfContours else 0)


def saved(f):
    b = io.BytesIO()
    f.recalcTimestamp = False
    f.save(b)
    return b.getvalue()


def thinner(data, by):
    """every outline moved in by half of it, in font units"""
    f = TTFont(io.BytesIO(data))
    glyf = f['glyf']
    for n in f.getGlyphOrder():
        g = glyf[n]
        if g.numberOfContours <= 0:
            continue
        at, start = g.coordinates, 0
        moved = []
        for end in g.endPtsOfContours:
            p = [at[i] for i in range(start, end + 1)]
            start = end + 1
            for i, (x, y) in enumerate(p):
                a = next((q for q in p[i - 1::-1] + p[:i:-1] if q != (x, y)), None) if i else \
                    next((q for q in p[::-1] if q != (x, y)), None)
                b = next((q for q in p[i + 1:] + p[:i] if q != (x, y)), None)
                if not a or not b:
                    moved.append((x, y))
                    continue
                ux, uy = x - a[0], y - a[1]
                vx, vy = b[0] - x, b[1] - y
                u, v = math.hypot(ux, uy), math.hypot(vx, vy)
                ux, uy, vx, vy = ux / u, uy / u, vx / v, vy / v
                # the inside is on the right of a TrueType outline
                nx, ny = uy + vy, -ux - vx
                k = 1 + ux * vx + uy * vy
                k = by / 2 / max(k, .3)
                moved.append((round(x + nx * k), round(y + ny * k)))
        for i, q in enumerate(moved):
            at[i] = q
        g.recalcBounds(glyf)
        wide, left = f['hmtx'][n]
        f['hmtx'][n] = (wide, g.xMin)
    return saved(f)


def stem(face, size, flags):
    """how wide an l is in its middle, in pixels, and as the outline has it"""
    face.set_pixel_sizes(0, size)
    face.load_char('l', flags)
    b = face.glyph.bitmap
    if not b.rows:
        return 0
    r = b.rows // 2 * b.pitch
    if flags & ft.FT_LOAD_TARGET_MONO:
        return sum(bin(b.buffer[r + i]).count('1') for i in range((b.width + 7) // 8))
    return sum(b.buffer[r + i] for i in range(b.width)) / 255


def barred(face, size):
    """does the f have its bar? Without it Anton's fox is a lox"""
    face.set_pixel_sizes(0, size)
    face.load_char('f', FLAGS | ft.FT_LOAD_FORCE_AUTOHINT)
    b = face.glyph.bitmap
    dots = [sum(bin(b.buffer[r * b.pitch + i]).count('1') for i in range((b.width + 7) // 8))
            for r in range(b.rows)]
    return b.rows < 4 or max(dots[2:-1]) > dots[-1]


def hinted(src, wider, slant, regular):
    """gives the face that draws a size"""
    data = saved(plain(src, wider, slant))
    whole = ft.Face(io.BytesIO(data))
    if not regular:
        faces = {}
        for size in SIZES:
            for by in (0, .2, .3, .4, .5, .6, .8, 1):
                face = ft.Face(io.BytesIO(thinner(data, by / size * whole.units_per_EM))) \
                    if by else whole
                if by == 0 or barred(face, size):
                    faces[size] = face
                if barred(face, size):
                    break
        return data, lambda size: faces[size]
    real = stem(whole, 1000, ft.FT_LOAD_RENDER | ft.FT_LOAD_NO_HINTING) / 1000
    faces = {}
    for size in SIZES:
        faces[size] = whole
        if real * size >= 1.7:
            continue
        if stem(whole, size, FLAGS | ft.FT_LOAD_FORCE_AUTOHINT) < 2:
            continue
        for want in (1.25, 1.1, .95, .8):
            thin = ft.Face(io.BytesIO(thinner(data, (real - want / size) * whole.units_per_EM)))
            faces[size] = thin
            if stem(thin, size, FLAGS | ft.FT_LOAD_FORCE_AUTOHINT) < 2:
                break
    return data, lambda size: faces[size]


def pictures(face_of, flags):
    parts, heads = [], []
    at = 8 + 8 * len(SIZES)
    for size in SIZES:
        face = face_of(size)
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
            face.load_char(chr(u), flags)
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
    return b'SXF1' + struct.pack('<HH', len(SIZES), 0) + b''.join(heads) + b''.join(parts)


def cut(src, title):
    with tempfile.TemporaryDirectory() as d:
        mkpdfdata.cut(src, d + '/ttf', mkpdfdata.the_letters(), title)
        with open(d + '/ttf', 'rb') as f:
            return f.read()


def write(short, styles):
    """styles: a .ttf and the pictures, or None, for each of the four"""
    head, body = b'SXF2', b''
    for pair in styles:
        for part in pair or (b'', b''):
            head += struct.pack('<II', 68 + len(body) if part else 0, len(part))
            body += part + bytes(-len(part) % 4)
    with open(os.path.join(OUT, short + '.sxf'), 'wb') as f:
        f.write(head + body)
    print('%s.sxf: %d bytes' % (short, 68 + len(body)))


def main():
    npm, only = sys.argv[1], sys.argv[2:]
    top = '/usr/share/fonts/truetype'
    os.makedirs(OUT, exist_ok=True)
    for path, short in FAMILIES:
        if only and short not in only:
            continue
        styles = []
        for style in STYLES:
            src = os.path.join(top, '%s-%s.ttf' % (path, style))
            face = ft.Face(src)
            styles.append((cut(src, style) if path.startswith('crosextra') else b'',
                           pictures(lambda size: face, FLAGS)))
        write(short, styles)
    for short, fonts, wider in OTHERS:
        if only and short not in only:
            continue
        styles = []
        for i, style in enumerate(STYLES):
            src, slant = fonts[i], 0
            if src is None:
                styles.append(None)
                continue
            if isinstance(src, int):
                src, slant = fonts[src], SLANT
            data, face_of = hinted(os.path.join(npm, src), wider, slant,
                                   i % 2 == 0 and short != 'anto')
            styles.append((cut(io.BytesIO(data), style),
                           pictures(face_of, FLAGS | ft.FT_LOAD_FORCE_AUTOHINT)))
        write(short, styles)


if __name__ == '__main__':
    main()
