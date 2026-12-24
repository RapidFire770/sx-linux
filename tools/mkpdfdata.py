#!/usr/bin/env python3
"""Makes the PDF Reader's data (src/sxread), kept in git:

  names.h        the names of letters with their Unicode numbers, and the
                 encodings a PDF can name (which letter each byte is)
  fonts/*.ttf    the fonts for documents that don't bring their own:
                 Liberation Sans, Serif and Mono (as wide as Helvetica,
                 Times and Courier) and the signs of Symbol and
                 ZapfDingbats from DejaVu Sans, cut down to the letters
                 those documents can use and without hints

  tools/mkpdfdata.py [LIBERATION_DIR [DEJAVU_DIR]]

Needs fontTools (pip install fonttools), fonts-liberation and
fonts-dejavu-core. The fonts' licences don't allow a changed font to keep
its name, so these have none inside; see fonts/LICENSE, which is written by
hand.
"""
import os
import sys

from fontTools import agl, subset
from fontTools.cffLib import cffStandardStrings
from fontTools.encodings.MacRoman import MacRoman
from fontTools.encodings.StandardEncoding import StandardEncoding
from fontTools.ttLib import TTFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'src', 'sxread')

SYMBOL = dict(enumerate('''space exclam universal numbersign existential percent ampersand suchthat
parenleft parenright asteriskmath plus comma minus period slash zero one two three four five six
seven eight nine colon semicolon less equal greater question congruent Alpha Beta Chi Delta Epsilon
Phi Gamma Eta Iota theta1 Kappa Lambda Mu Nu Omicron Pi Theta Rho Sigma Tau Upsilon sigma1 Omega Xi
Psi Zeta bracketleft therefore bracketright perpendicular underscore radicalex alpha beta chi delta
epsilon phi gamma eta iota phi1 kappa lambda mu nu omicron pi theta rho sigma tau upsilon omega1
omega xi psi zeta braceleft bar braceright similar'''.split(), 32))
SYMBOL.update(enumerate('''Euro Upsilon1 minute lessequal fraction infinity florin club diamond heart
spade arrowboth arrowleft arrowup arrowright arrowdown degree plusminus second greaterequal multiply
proportional partialdiff bullet divide notequal equivalence approxequal ellipsis arrowvertex
arrowhorizex carriagereturn aleph Ifraktur Rfraktur weierstrass circlemultiply circleplus emptyset
intersection union propersuperset reflexsuperset notsubset propersubset reflexsubset element
notelement angle gradient registerserif copyrightserif trademarkserif product radical dotmath
logicalnot logicaland logicalor arrowdblboth arrowdblleft arrowdblup arrowdblright arrowdbldown
lozenge angleleft registersans copyrightsans trademarksans summation parenlefttp parenleftex
parenleftbt bracketlefttp bracketleftex bracketleftbt bracelefttp braceleftmid braceleftbt braceex'''
                        .split(), 160))
SYMBOL.update(enumerate('''angleright integral integraltp integralex integralbt parenrighttp
parenrightex parenrightbt bracketrighttp bracketrightex bracketrightbt bracerighttp bracerightmid
bracerightbt'''.split(), 241))

ZAPF = dict(enumerate('''space a1 a2 a202 a3 a4 a5 a119 a118 a117 a11 a12 a13 a14 a15 a16 a105 a17
a18 a19 a20 a21 a22 a23 a24 a25 a26 a27 a28 a6 a7 a8 a9 a10 a29 a30 a31 a32 a33 a34 a35 a36 a37 a38
a39 a40 a41 a42 a43 a44 a45 a46 a47 a48 a49 a50 a51 a52 a53 a54 a55 a56 a57 a58 a59 a60 a61 a62 a63
a64 a65 a66 a67 a68 a69 a70 a71 a72 a73 a74 a203 a75 a204 a76 a77 a78 a79 a81 a82 a83 a84 a97 a98
a99 a100'''.split(), 32))
ZAPF.update(enumerate('''a101 a102 a103 a104 a106 a107 a108 a112 a111 a110 a109 a120 a121 a122 a123
a124 a125 a126 a127 a128 a129 a130 a131 a132 a133 a134 a135 a136 a137 a138 a139 a140 a141 a142 a143
a144 a145 a146 a147 a148 a149 a150 a151 a152 a153 a154 a155 a156 a157 a158 a159 a160 a161 a163 a164
a196 a165 a192 a166 a167 a168 a169 a170 a171 a172 a173 a162 a174 a175 a176 a177 a178 a179 a193 a180
a199 a181 a200 a182'''.split(), 161))
ZAPF.update(enumerate('a201 a183 a184 a197 a185 a194 a198 a186 a195 a187 a188 a189 a190 a191'.split(),
                      241))
# names only the drawings of long brackets use, by what they look like
EXTRA = {'arrowvertex': 0x23d0, 'arrowhorizex': 0x23af, 'registersans': 0xae, 'copyrightsans': 0xa9,
         'trademarksans': 0x2122, 'registerserif': 0xae, 'copyrightserif': 0xa9,
         'trademarkserif': 0x2122, 'radicalex': 0x203e, 'parenlefttp': 0x239b,
         'parenleftex': 0x239c, 'parenleftbt': 0x239d, 'bracketlefttp': 0x23a1,
         'bracketleftex': 0x23a2, 'bracketleftbt': 0x23a3, 'bracelefttp': 0x23a7,
         'braceleftmid': 0x23a8, 'braceleftbt': 0x23a9, 'braceex': 0x23aa, 'integralex': 0x23ae,
         'parenrighttp': 0x239e, 'parenrightex': 0x239f, 'parenrightbt': 0x23a0,
         'bracketrighttp': 0x23a4, 'bracketrightex': 0x23a5, 'bracketrightbt': 0x23a6,
         'bracerighttp': 0x23ab, 'bracerightmid': 0x23ac, 'bracerightbt': 0x23ad}

def uni_of(name):
    if name in EXTRA:
        return EXTRA[name]
    s = agl.toUnicode(name)
    if not s and name in ZAPF.values():
        s = agl.toUnicode(name, isZapfDingbats=True)
    return ord(s[0]) if len(s) == 1 and ord(s[0]) < 65536 else 0


def win_names():
    out = {}
    for c in range(32, 256):
        try:
            u = ord(bytes([c]).decode('cp1252'))
        except UnicodeDecodeError:
            u = 0x2022
        out[c] = agl.UV2AGL.get(u, '.notdef')
    out[0x7f] = out[0x81] = 'bullet'
    out[0xa0] = 'space'
    out[0xad] = 'hyphen'
    return out


def mac_names():
    out = {c: n for c, n in enumerate(MacRoman) if c >= 32}
    fix = {'nonbreakingspace': 'space', 'Euro': 'currency', 'mu1': 'mu', 'Ohm': 'Omega',
           'increment': 'Delta'}
    return {c: fix.get(n, n) for c, n in out.items()}


def c_table(f, kind, name, vals, per=16):
    f.write('static const %s %s[%d] = {\n' % (kind, name, len(vals)))
    for i in range(0, len(vals), per):
        f.write('\t' + ' '.join('%d,' % v for v in vals[i:i + per]) + '\n')
    f.write('};\n')


def names_h(letters):
    names = list(cffStandardStrings)
    assert len(names) == 391
    have = set(names)
    encs = [('enc_std', dict(enumerate(StandardEncoding))), ('enc_win', win_names()),
            ('enc_mac', mac_names()), ('enc_sym', SYMBOL), ('enc_zapf', ZAPF)]

    def add(n):
        if n not in have:
            have.add(n)
            names.append(n)
    for _, e in encs:
        for n in e.values():
            add(n)
    for n in sorted(agl.AGL2UV):
        if agl.AGL2UV[n] in letters:
            add(n)
    at, pos = [], 0
    for n in names:
        at.append(pos)
        pos += len(n) + 1
    with open(os.path.join(OUT, 'names.h'), 'w') as f:
        f.write('/* made by tools/mkpdfdata.py: the names of letters. The first 391 are\n'
                ' * those of the CFF font format, in its order. */\n')
        f.write('#define NNAMES %d\n' % len(names))
        f.write('static const char name_text[] =\n')
        line = '\t"'
        for n in names:
            if len(line) + len(n) > 92:
                f.write(line + '"\n')
                line = '\t"'
            line += n + '\\000'
        f.write(line + '";\n')
        c_table(f, 'unsigned short', 'name_at', at)
        c_table(f, 'unsigned short', 'name_uni', [uni_of(n) for n in names], 12)
        c_table(f, 'unsigned short', 'name_sorted',
                sorted(range(len(names)), key=lambda i: names[i].encode()))
        idx = {n: i for i, n in enumerate(names)}
        for t, e in encs:
            c_table(f, 'unsigned short', t, [idx.get(e.get(c, '.notdef'), 0) for c in range(256)])
    print('names.h: %d names' % len(names))


def cut(src, dst, unis, title):
    o = subset.Options()
    o.hinting = False
    o.layout_features = []
    o.name_IDs = []
    o.notdef_outline = False
    o.glyph_names = False
    o.drop_tables += ['GPOS', 'GSUB', 'GDEF', 'kern', 'DSIG', 'meta', 'FFTM', 'post', 'gasp',
                      'OS/2']
    f = TTFont(src)
    s = subset.Subsetter(o)
    s.populate(unicodes=unis)
    s.subset(f)
    del f['name']
    t = f['cmap']
    t.tables = [x for x in t.tables if x.platformID == 3 and x.platEncID == 1][:1]
    f['head'].modified = f['head'].created
    f.recalcTimestamp = False
    f.save(dst)
    print('%s: %s, %d letters, %d bytes' % (os.path.basename(dst), title, len(f.getGlyphOrder()),
                                            os.path.getsize(dst)))


def the_letters():
    """the ones the fonts keep; tools/mkofficefonts.py uses it too"""
    some = set(range(0x20, 0x7f)) | set(range(0xa0, 0x180)) | {0x192, 0x218, 0x219, 0x21a, 0x21b}
    some |= set(range(0x2c6, 0x2de)) | set(range(0x391, 0x3ca)) | {0x3d1, 0x3d2, 0x3d5, 0x3d6}
    some |= set(range(0x2010, 0x2027)) | {0x2030, 0x2032, 0x2033, 0x2039, 0x203a, 0x203e, 0x2044}
    some |= {0x20ac, 0x2116, 0x2122, 0x2126, 0x2190, 0x2191, 0x2192, 0x2193, 0x2194, 0x2202,
                0x2206, 0x220f, 0x2211, 0x2212, 0x2215, 0x2219, 0x221a, 0x221e, 0x222b, 0x2248,
                0x2260, 0x2261, 0x2264, 0x2265, 0x25a0, 0x25a1, 0x25aa, 0x25ab, 0x25ba, 0x25ca,
                0x25cb, 0x25cf, 0xfb01, 0xfb02}
    return some


def main():
    lib = sys.argv[1] if len(sys.argv) > 1 else '/usr/share/fonts/truetype/liberation'
    dej = sys.argv[2] if len(sys.argv) > 2 else '/usr/share/fonts/truetype/dejavu'
    letters = the_letters()
    signs = {uni_of(n) for n in list(SYMBOL.values()) + list(ZAPF.values())} - {0}
    names_h(letters | signs)
    os.makedirs(os.path.join(OUT, 'fonts'), exist_ok=True)
    for fam, short in (('Sans', 'sans'), ('Serif', 'serif'), ('Mono', 'mono')):
        for style, s in (('Regular', ''), ('Bold', 'b'), ('Italic', 'i'), ('BoldItalic', 'bi')):
            cut(os.path.join(lib, 'Liberation%s-%s.ttf' % (fam, style)),
                os.path.join(OUT, 'fonts', short + s + '.ttf'), letters, 'SX %s %s' % (fam, style))
    cut(os.path.join(dej, 'DejaVuSans.ttf'), os.path.join(OUT, 'fonts', 'signs.ttf'), signs,
        'SX Signs')


if __name__ == '__main__':
    main()
