#!/usr/bin/env python3
"""Draw the sxdesk icons and Start menu banner, write icons.h.

    python3 gen_icons.py            writes icons.h, fileicons.h, ../../tools/pkg-icons/ (if there)
                                    (and icons-preview.png)

Icons are pixel art in the 16 EGA colours. icons.h keeps them as text,
one character per pixel, so small fixes can also be made by hand there:

    .  transparent   k black      b navy      g green     t teal
    r  maroon        m purple     o brown     l ltgray    d dkgray
    B  blue          G lime       C cyan      R red       M magenta
    y  yellow        w white

Needs Pillow; the banner needs a bold TrueType font (FreeSans Bold or
DejaVu Sans Bold).
"""
import os
import sys
from PIL import Image, ImageDraw, ImageFont

PAL = {
    'k': (0, 0, 0), 'b': (0, 0, 128), 'g': (0, 128, 0), 't': (0, 128, 128),
    'r': (128, 0, 0), 'm': (128, 0, 128), 'o': (128, 64, 0), 'l': (192, 192, 192),
    'd': (128, 128, 128), 'B': (0, 0, 255), 'G': (0, 255, 0), 'C': (0, 255, 255),
    'R': (255, 0, 0), 'M': (255, 0, 255), 'y': (255, 255, 0), 'w': (255, 255, 255),
}
KEYS = '.' + ''.join(PAL)          # index 0 is transparent
IDX = {c: i for i, c in enumerate(KEYS)}


class Icon:
    def __init__(self, size):
        self.size = size
        self.im = Image.new('L', (size, size), 0)
        self.d = ImageDraw.Draw(self.im)

    def px(self, c, x, y):
        self.im.putpixel((x, y), IDX[c])

    def fill(self, c, x0, y0, x1, y1):           # inclusive corners
        self.d.rectangle((x0, y0, x1, y1), fill=IDX[c])

    def box(self, c, x0, y0, x1, y1):
        self.d.rectangle((x0, y0, x1, y1), outline=IDX[c])

    def line(self, c, x0, y0, x1, y1):
        self.d.line((x0, y0, x1, y1), fill=IDX[c])

    def oval(self, c, x0, y0, x1, y1, outline=None):
        self.d.ellipse((x0, y0, x1, y1), fill=IDX[c],
                       outline=IDX[outline] if outline else None)

    def poly(self, c, pts, outline=None):
        self.d.polygon(pts, fill=IDX[c], outline=IDX[outline] if outline else None)

    def bevel(self, x0, y0, x1, y1, face='l'):
        """Win95 raised box: white top/left, dkgray+black bottom/right."""
        self.fill(face, x0, y0, x1, y1)
        self.line('w', x0, y0, x1 - 1, y0)
        self.line('w', x0, y0, x0, y1 - 1)
        self.line('k', x0, y1, x1, y1)
        self.line('k', x1, y0, x1, y1)
        self.line('d', x0 + 1, y1 - 1, x1 - 1, y1 - 1)
        self.line('d', x1 - 1, y0 + 1, x1 - 1, y1 - 1)

    def text(self):
        s = self.size
        return [''.join(KEYS[self.im.getpixel((x, y))] for x in range(s))
                for y in range(s)]


# ---------- 32x32 desktop icons ----------

def monitor32(screen='k'):
    i = Icon(32)
    i.bevel(2, 1, 29, 22)
    i.fill('d', 5, 3, 26, 18)              # screen recess
    i.fill(screen, 6, 4, 26, 18)
    i.line('w', 6, 19, 26, 19)
    i.fill('l', 11, 23, 20, 25)            # neck
    i.line('k', 11, 25, 20, 25)
    i.bevel(5, 26, 26, 30)                 # base
    return i


def terminal32():
    i = monitor32('k')
    # "C:\>_" is too wide; a > prompt and cursor in green
    for k in range(3):
        i.line('G', 9 + k, 7 + k, 9 + k, 7 + k)
        i.line('G', 9 + k, 13 - k, 9 + k, 13 - k)
    i.px('G', 12, 10)
    i.px('G', 11, 10)
    i.line('G', 9, 8, 11, 10)
    i.line('G', 9, 12, 11, 10)
    i.fill('G', 15, 13, 19, 14)            # cursor
    i.line('l', 8, 16, 8, 16)
    return i


def editor32():
    i = Icon(32)
    i.fill('w', 6, 4, 26, 30)
    i.box('k', 5, 3, 27, 31)
    i.line('d', 7, 30, 26, 30)
    i.fill('t', 6, 4, 26, 7)               # binding strip
    for x in range(8, 26, 4):              # spiral rings
        i.line('k', x, 1, x, 5)
        i.px('l', x + 1, 2)
    for y in range(11, 29, 3):             # ruled lines
        i.line('B', 8, y, 24, y)
    i.line('R', 10, 9, 10, 29)             # margin
    return i


def calc32():
    i = Icon(32)
    i.bevel(5, 1, 26, 30, face='d')
    i.fill('k', 8, 4, 23, 9)               # display
    i.fill('g', 9, 5, 22, 8)
    i.line('G', 18, 6, 21, 6)
    i.line('G', 18, 7, 21, 7)
    for r in range(4):
        for c in range(3):
            x = 8 + c * 6
            y = 12 + r * 5
            i.fill('l', x, y, x + 3, y + 2)
            i.line('w', x, y, x + 3, y)
            i.line('k', x, y + 3, x + 4, y + 3)
            i.line('k', x + 4, y, x + 4, y + 3)
    return i


def image32():
    i = Icon(32)
    i.fill('o', 2, 4, 29, 27)              # frame
    i.box('k', 1, 3, 30, 28)
    i.line('y', 2, 4, 29, 4)
    i.line('y', 2, 4, 2, 27)
    i.fill('C', 5, 7, 26, 24)              # sky
    i.oval('y', 19, 9, 24, 14)             # sun
    i.poly('G', [(5, 24), (5, 18), (12, 12), (19, 19), (22, 17), (26, 21), (26, 24)])
    i.poly('g', [(5, 24), (5, 21), (11, 17), (17, 24)])
    i.box('k', 4, 6, 27, 25)
    return i


def mine32():
    i = Icon(32)
    i.fill('l', 2, 2, 29, 29)
    i.line('w', 2, 2, 29, 2)
    i.line('w', 2, 2, 2, 29)
    i.line('d', 3, 29, 29, 29)
    i.line('d', 29, 3, 29, 29)
    i.line('k', 15, 5, 15, 26)             # spikes
    i.line('k', 16, 5, 16, 26)
    i.line('k', 5, 15, 26, 15)
    i.line('k', 5, 16, 26, 16)
    i.line('k', 8, 8, 23, 23)
    i.line('k', 23, 8, 8, 23)
    i.oval('k', 9, 9, 22, 22)
    i.fill('w', 12, 12, 14, 14)            # shine
    return i


# ---------- 16x16 menu icons ----------

def chip16():
    """Start button logo: a 386SX chip."""
    i = Icon(16)
    for k in range(3, 13, 2):              # pins
        i.line('l', k, 0, k, 2)
        i.line('l', k, 13, k, 15)
        i.line('l', 0, k, 2, k)
        i.line('l', 13, k, 15, k)
    i.fill('k', 2, 2, 13, 13)
    i.fill('d', 3, 3, 12, 12)
    i.fill('k', 4, 4, 11, 11)
    i.fill('o', 5, 5, 10, 10)              # gold die
    i.fill('y', 6, 6, 9, 9)
    i.px('w', 6, 6)
    i.px('k', 3, 3)                        # pin 1 mark
    return i


def radio12(on):
    i = Icon(12)
    i.oval('w', 0, 0, 11, 11)
    # Win95 radio: dkgray/black top-left arc, white/ltgray bottom-right
    i.d.arc((0, 0, 11, 11), 135, 315, fill=IDX['d'])
    i.d.arc((0, 0, 11, 11), 315, 135, fill=IDX['w'])
    i.d.arc((1, 1, 10, 10), 135, 315, fill=IDX['k'])
    i.d.arc((1, 1, 10, 10), 315, 135, fill=IDX['l'])
    if on:
        i.fill('k', 4, 5, 7, 6)
        i.fill('k', 5, 4, 6, 7)
    return i


def computer32():
    i = monitor32('t')
    i.fill('b', 6, 4, 26, 5)               # a window on the screen
    i.fill('w', 9, 7, 22, 15)
    i.box('k', 8, 6, 23, 16)
    i.fill('b', 9, 7, 22, 8)
    return i


def folder16(inner=None):
    i = Icon(16)
    i.fill('y', 1, 3, 6, 4)                # tab
    i.box('k', 0, 2, 7, 4)
    i.fill('y', 1, 5, 14, 13)
    i.box('k', 0, 4, 15, 14)
    i.line('w', 1, 5, 14, 5)
    i.line('o', 1, 13, 14, 13)
    if inner:
        inner(i)
    return i


def programs16():
    def win(i):
        i.fill('w', 5, 7, 13, 12)
        i.box('k', 4, 6, 14, 13)
        i.fill('b', 5, 7, 13, 7)
    return folder16(win)


def settings16():
    def gear(i):
        i.oval('d', 5, 6, 13, 14, outline='k')
        i.fill('k', 8, 5, 10, 15)
        i.fill('k', 4, 9, 14, 11)
        i.fill('d', 8, 6, 10, 14)
        i.fill('d', 5, 9, 13, 11)
        i.oval('y', 7, 8, 11, 12, outline='k')
    return folder16(gear)


def app16():
    """a plain program window, for windows without their own icon"""
    i = Icon(16)
    i.fill('w', 1, 2, 14, 13)
    i.fill('b', 1, 2, 14, 4)
    i.box('k', 0, 1, 15, 14)
    i.px('w', 12, 3)
    i.px('w', 13, 3)
    return i


def run16():
    """a window with an arrow going into it, like Win95's Run"""
    i = Icon(16)
    i.fill('w', 5, 1, 14, 10)
    i.fill('b', 5, 1, 14, 3)
    i.box('k', 4, 0, 15, 11)
    # arrow from bottom left into the window
    i.line('k', 1, 14, 7, 8)
    i.line('k', 2, 14, 8, 8)
    i.line('k', 5, 8, 8, 8)
    i.line('k', 8, 8, 8, 11)
    i.px('k', 6, 9)
    i.px('k', 7, 10)
    return i


def help16():
    i = Icon(16)
    i.fill('w', 3, 2, 14, 13)              # pages
    i.fill('b', 1, 1, 12, 13)              # cover
    i.box('k', 0, 0, 13, 14)
    i.line('k', 1, 15, 14, 15)
    i.line('k', 14, 2, 14, 15)
    i.line('B', 2, 1, 2, 13)
    # yellow question mark
    i.line('y', 5, 4, 8, 4)
    i.line('y', 9, 5, 9, 6)
    i.line('y', 4, 5, 4, 5)
    i.line('y', 7, 7, 8, 7)
    i.line('y', 7, 8, 7, 9)
    i.px('y', 7, 11)
    return i


def monitor16(screen='t'):
    i = Icon(16)
    i.fill('l', 1, 1, 14, 11)
    i.box('k', 0, 0, 15, 12)
    i.line('w', 1, 1, 13, 1)
    i.line('w', 1, 1, 1, 10)
    i.fill(screen, 3, 3, 12, 9)
    i.line('d', 3, 3, 12, 3)
    i.line('d', 3, 3, 3, 9)
    i.fill('l', 5, 13, 10, 13)
    i.fill('l', 2, 14, 13, 15)
    i.box('k', 2, 14, 13, 15)
    i.line('k', 5, 13, 5, 13)
    i.line('k', 10, 13, 10, 13)
    return i


def net16(on=True):
    """two computers on a wire; not connected: grey, with a red cross"""
    i = Icon(16)

    def pc(x, y, screen):
        i.fill('l', x, y, x + 8, y + 6)
        i.box('k', x, y, x + 8, y + 6)
        i.fill(screen, x + 2, y + 2, x + 6, y + 4)
        i.line('d', x + 2, y + 8, x + 6, y + 8)
        i.line('k', x + 1, y + 7, x + 7, y + 7)
    pc(7, 0, 'C' if on else 'd')
    pc(0, 5, 'C' if on else 'd')
    i.line('k', 11, 9, 11, 14)
    i.line('k', 4, 14, 11, 14)
    if not on:
        for k in range(7):
            for w in (0, 1):
                i.px('R', 8 + k + w, 8 + k)
                i.px('R', 14 - k + w, 8 + k)
    return i


def netoff16():
    return net16(False)


def info16():
    i = Icon(16)
    i.oval('w', 1, 1, 14, 14, outline='k')
    i.fill('B', 7, 3, 8, 4)
    i.fill('B', 6, 6, 8, 6)
    i.fill('B', 7, 7, 8, 11)
    i.fill('B', 6, 12, 9, 12)
    return i


def users16():
    """two people, the one behind in blue"""
    i = Icon(16)
    i.oval('y', 8, 1, 13, 6, outline='k')
    i.fill('b', 7, 9, 14, 13)
    i.box('k', 6, 8, 15, 14)
    i.oval('y', 2, 3, 7, 8, outline='k')
    i.fill('R', 1, 11, 8, 14)
    i.box('k', 0, 10, 9, 15)
    return i


def users32():
    i = Icon(32)
    i.oval('y', 17, 2, 26, 12, outline='k')
    i.fill('b', 14, 16, 29, 26)
    i.box('k', 13, 15, 30, 27)
    i.line('B', 14, 16, 29, 16)
    i.oval('y', 5, 6, 14, 16, outline='k')
    i.fill('r', 2, 20, 17, 30)
    i.box('k', 1, 19, 18, 31)
    i.line('R', 2, 20, 17, 20)
    return i


def pulse(i, pts):
    """a green line on a black screen, as System Monitor's graphs"""
    for a, b in zip(pts, pts[1:]):
        i.line('G', a[0], a[1], b[0], b[1])
    return i


def monit16():
    i = Icon(16)
    i.bevel(0, 1, 15, 14)
    i.fill('k', 2, 3, 12, 11)
    return pulse(i, [(2, 8), (4, 8), (6, 4), (8, 10), (10, 7), (12, 7)])


def monit32():
    i = monitor32('k')
    for y in (8, 13):
        i.line('g', 6, y, 26, y)
    return pulse(i, [(6, 12), (10, 12), (13, 5), (16, 16), (19, 9), (21, 12), (26, 12)])


def shutdown16():
    i = monitor16('b')
    # moon
    i.fill('y', 7, 4, 9, 8)
    i.px('y', 8, 3)
    i.px('y', 8, 9)
    i.fill('b', 8, 4, 10, 7)
    return i


def terminal16():
    i = monitor16('k')
    i.px('G', 4, 4)
    i.px('G', 5, 5)
    i.px('G', 4, 6)
    i.line('G', 7, 7, 9, 7)
    return i


def editor16():
    i = Icon(16)
    i.fill('w', 3, 1, 13, 15)
    i.box('k', 2, 0, 14, 15)
    i.fill('t', 3, 1, 13, 2)
    for y in range(5, 15, 2):
        i.line('B', 4, y, 12, y)
    i.line('R', 5, 3, 5, 14)
    return i


def calc16():
    i = Icon(16)
    i.fill('d', 2, 0, 13, 15)
    i.box('k', 2, 0, 13, 15)
    i.line('w', 3, 1, 12, 1)
    i.fill('g', 4, 2, 11, 4)
    i.box('k', 3, 2, 12, 5)
    for r in range(4):
        for c in range(3):
            i.fill('l' if (r, c) != (3, 2) else 'R', 4 + c * 3, 7 + r * 2, 5 + c * 3, 7 + r * 2)
    return i


def clock16():
    i = Icon(16)
    i.oval('w', 0, 0, 15, 15, outline='k')
    i.oval('w', 1, 1, 14, 14, outline='d')
    i.px('k', 7, 2)
    i.px('k', 7, 13)
    i.px('k', 2, 7)
    i.px('k', 13, 7)
    i.line('k', 7, 4, 7, 8)
    i.line('k', 7, 8, 11, 8)
    i.px('R', 8, 7)
    return i


def image16():
    i = Icon(16)
    i.fill('o', 0, 1, 15, 14)
    i.box('k', 0, 1, 15, 14)
    i.fill('C', 2, 3, 13, 12)
    i.oval('y', 9, 4, 12, 7)
    i.poly('G', [(2, 12), (2, 9), (6, 6), (10, 10), (13, 9), (13, 12)])
    i.poly('g', [(2, 12), (2, 11), (5, 9), (8, 12)])
    return i


def world16():
    i = Icon(16)
    i.oval('B', 0, 0, 15, 15, outline='b')
    i.poly('G', [(3, 3), (7, 2), (8, 5), (6, 7), (7, 10), (5, 12), (3, 9), (2, 6)])
    i.poly('G', [(10, 4), (13, 6), (13, 9), (11, 11), (9, 8)])
    i.px('w', 4, 3)
    i.px('w', 5, 3)
    return i


def mine16():
    i = Icon(16)
    i.line('k', 7, 1, 7, 14)
    i.line('k', 1, 7, 14, 7)
    i.line('k', 3, 3, 12, 12)
    i.line('k', 12, 3, 3, 12)
    i.oval('k', 3, 3, 12, 12)
    i.fill('w', 5, 5, 6, 6)
    return i


def tetris16():
    i = Icon(16)
    def blk(c, x, y):
        i.fill(c, x, y, x + 4, y + 4)
        i.line('w', x, y, x + 3, y)
        i.line('w', x, y, x, y + 3)
        i.line('k', x + 4, y, x + 4, y + 4)
        i.line('k', x, y + 4, x + 4, y + 4)
    blk('R', 0, 1)
    blk('R', 5, 1)
    blk('R', 5, 6)
    blk('B', 0, 11)
    blk('B', 5, 11)
    blk('B', 10, 11)
    blk('y', 10, 6)
    return i


def mouse16():
    i = Icon(16)
    i.oval('w', 3, 2, 12, 15, outline='k')
    i.fill('w', 4, 8, 11, 13)
    i.line('k', 3, 8, 12, 8)
    i.line('k', 7, 2, 7, 8)
    i.fill('d', 8, 3, 10, 7)
    i.line('k', 7, 0, 7, 2)
    return i


def desktop16():
    i = monitor16('t')
    i.fill('y', 9, 4, 11, 5)            # a little sun on the wallpaper
    i.fill('g', 4, 7, 12, 9)            # and hills
    i.px('g', 6, 6)
    i.px('g', 7, 6)
    return i


def colors16():
    i = Icon(16)
    i.oval('l', 0, 2, 15, 14, outline='k')   # painter's palette
    i.oval('.', 9, 9, 12, 12, outline='k')   # thumb hole
    i.fill('R', 3, 5, 4, 6)
    i.fill('y', 6, 4, 7, 5)
    i.fill('G', 10, 4, 11, 5)
    i.fill('B', 3, 9, 4, 10)
    i.fill('M', 6, 10, 7, 11)
    return i


# ---------- Files (sxfiles) ----------

def files32():
    """a big yellow folder with a page sticking out"""
    i = Icon(32)
    i.fill('y', 2, 6, 13, 9)               # tab
    i.box('k', 1, 5, 14, 9)
    i.fill('w', 6, 8, 25, 22)              # a page in the folder
    i.box('k', 5, 7, 26, 23)
    for y in range(11, 20, 3):
        i.line('B', 8, y, 23, y)
    i.poly('y', [(1, 12), (30, 12), (30, 28), (1, 28)], outline='k')
    i.line('w', 2, 13, 29, 13)
    i.line('o', 2, 27, 29, 27)
    i.line('o', 29, 14, 29, 27)
    return i


def files16():
    def page(i):
        i.fill('w', 4, 6, 12, 12)
        i.box('k', 3, 5, 13, 13)
        i.line('B', 5, 8, 11, 8)
        i.line('B', 5, 10, 11, 10)
    return folder16(page)


def upfolder16():
    def arrow(i):
        i.line('g', 8, 7, 8, 12)
        i.line('g', 7, 7, 7, 12)
        i.line('g', 5, 9, 7, 7)
        i.line('g', 10, 9, 8, 7)
    return folder16(arrow)


def home16():
    """a house: Files' Home button"""
    i = Icon(16)
    i.fill('k', 2, 7, 13, 14)                  # walls
    i.fill('w', 3, 7, 12, 13)
    i.fill('R', 11, 2, 12, 4)                  # chimney
    for r in range(7):                         # roof
        i.line('R', 7 - r, 1 + r, 8 + r, 1 + r)
    i.line('k', 7, 0, 0, 7)
    i.line('k', 8, 0, 15, 7)
    i.fill('o', 8, 10, 10, 13)                 # door
    i.fill('C', 4, 9, 5, 10)                   # window
    return i


def doc16():
    """a page with a folded corner"""
    i = Icon(16)
    i.fill('w', 3, 1, 12, 14)
    i.poly('k', [(2, 0), (10, 0), (13, 3), (13, 15), (2, 15)])
    i.poly('w', [(3, 1), (9, 1), (12, 4), (12, 14), (3, 14)])
    i.line('k', 9, 0, 9, 4)
    i.line('k', 9, 4, 13, 4)
    i.fill('l', 10, 1, 10, 3)
    return i


def text16():
    i = doc16()
    for y in range(6, 14, 2):
        i.line('d', 5, y, 10, y)
    return i


# ---------- PDF Reader (sxread) ----------

PDF_LETTERS = {                             # 4 x 5
    'P': ('###.', '#..#', '###.', '#...', '#...'),
    'D': ('###.', '#..#', '#..#', '#..#', '###.'),
    'F': ('####', '#...', '###.', '#...', '#...'),
}


def read32():
    """a page of text with a red band that says PDF"""
    i = Icon(32)
    i.poly('k', [(5, 1), (20, 1), (26, 7), (26, 30), (5, 30)])
    i.poly('w', [(6, 2), (19, 2), (25, 8), (25, 29), (6, 29)])
    i.poly('l', [(20, 2), (20, 7), (25, 7)], outline='k')   # the folded corner
    for y in (6, 8, 10, 12):
        i.line('d', 9, y, 17 if y < 9 else 22, y)
    for y in (25, 27):
        i.line('d', 9, y, 22, y)
    i.fill('r', 2, 14, 29, 22)
    i.box('k', 2, 14, 29, 22)
    for k, c in enumerate('PDF'):
        for y, row in enumerate(PDF_LETTERS[c]):
            for x, on in enumerate(row):
                if on == '#':
                    i.px('w', 8 + k * 6 + x, 16 + y)
    return i


def read16():
    i = doc16()
    i.line('d', 5, 3, 7, 3)
    i.line('d', 5, 5, 10, 5)
    i.fill('r', 0, 7, 15, 13)
    for k, c in enumerate('PDF'):
        for y, row in enumerate(PDF_LETTERS[c]):
            for x, on in enumerate(row):
                if on == '#':
                    i.px('w', 1 + k * 5 + x, 8 + y)
    return i


def letter16():
    """a document of the Word Processor"""
    i = doc16()
    i.fill('b', 4, 3, 7, 4)
    for y in (6, 8, 10, 12):
        i.line('d', 4, y, 10 if y != 12 else 7, y)
    return i


def sheet16():
    """a sheet of the Spreadsheet"""
    i = doc16()
    i.fill('g', 4, 5, 10, 6)
    for y in (4, 7, 9, 11, 13):
        i.line('d', 4, y, 10, y)
    for x in (4, 7, 10):
        i.line('d', x, 4, x, 13)
    return i


def slides16():
    """slides of the Presentations"""
    i = doc16()
    i.fill('r', 4, 4, 9, 5)
    i.line('d', 4, 7, 10, 7)
    i.fill('b', 5, 10, 6, 13)
    i.fill('g', 8, 8, 9, 13)
    return i


# ---------- Store (sxstore) ----------

# ---------- Paint (sxpaint) ----------

def paint32():
    """a palette with colours on it, and a brush"""
    i = Icon(32)
    i.oval('k', 1, 6, 28, 29)
    i.oval('o', 2, 7, 27, 28)
    i.oval('y', 2, 7, 25, 26)
    i.oval('o', 3, 8, 26, 27)
    i.oval('k', 17, 19, 23, 25)             # the thumb's hole
    i.oval('l', 18, 20, 22, 24)
    for c, x, y in (('R', 6, 15), ('b', 11, 21), ('G', 9, 10), ('w', 5, 20)):
        i.oval('k', x - 1, y - 1, x + 4, y + 4)
        i.oval(c, x, y, x + 3, y + 3)
    # the brush, from its tip up to the right
    i.poly('k', [(13, 17), (17, 10), (28, 0), (31, 3), (21, 14), (14, 18)])
    i.poly('r', [(20, 9), (28, 1), (30, 3), (22, 11)])
    i.line('R', 20, 8, 27, 1)
    i.poly('l', [(17, 11), (19, 9), (22, 12), (20, 14)])
    i.poly('C', [(14, 16), (16, 13), (18, 15), (15, 17)])
    return i


def paint16():
    i = Icon(16)
    i.oval('k', 0, 4, 13, 15)
    i.oval('y', 1, 5, 12, 14)
    i.fill('R', 3, 8, 4, 9)
    i.fill('b', 3, 11, 4, 12)
    i.fill('G', 6, 12, 7, 13)
    i.fill('w', 9, 11, 10, 12)
    i.poly('k', [(6, 10), (7, 7), (13, 0), (15, 2), (9, 9)])
    i.line('r', 9, 6, 13, 2)
    i.line('R', 10, 6, 14, 2)
    i.px('C', 7, 8)
    i.px('C', 8, 8)
    i.px('C', 7, 9)
    return i


def store32():
    """a parcel with a green arrow coming down into it"""
    i = Icon(32)
    i.poly('y', [(3, 14), (28, 14), (28, 29), (3, 29)], outline='k')
    i.poly('o', [(3, 14), (7, 9), (24, 9), (28, 14)], outline='k')
    i.line('w', 4, 15, 27, 15)
    i.line('o', 4, 28, 27, 28)
    i.fill('o', 14, 16, 17, 27)            # tape
    i.fill('l', 6, 22, 11, 26)             # label
    i.box('k', 6, 22, 11, 26)
    i.fill('G', 13, 1, 18, 8)              # arrow shaft
    i.poly('G', [(9, 8), (22, 8), (15, 15), (16, 15)])
    i.line('g', 18, 1, 18, 8)
    i.line('k', 12, 0, 19, 0)
    i.line('k', 12, 0, 12, 7)
    i.line('k', 19, 0, 19, 7)
    i.line('k', 8, 8, 12, 8)
    i.line('k', 19, 8, 23, 8)
    i.line('k', 8, 8, 15, 15)
    i.line('k', 23, 8, 16, 15)
    return i


def store16():
    i = Icon(16)
    i.poly('y', [(1, 7), (14, 7), (14, 15), (1, 15)], outline='k')
    i.poly('o', [(1, 7), (3, 5), (12, 5), (14, 7)], outline='k')
    i.fill('o', 7, 8, 8, 14)
    i.fill('G', 6, 0, 9, 4)
    i.poly('G', [(4, 4), (11, 4), (8, 7), (7, 7)])
    i.line('k', 5, 0, 10, 0)
    i.line('k', 5, 0, 5, 3)
    i.line('k', 10, 0, 10, 3)
    i.line('k', 3, 4, 5, 4)
    i.line('k', 10, 4, 12, 4)
    i.line('k', 3, 4, 7, 8)
    i.line('k', 12, 4, 8, 8)
    return i


# ---------- Trash ----------

def trash32():
    """a gray waste bin with a lid"""
    i = Icon(32)
    i.poly('l', [(7, 9), (24, 9), (22, 30), (9, 30)], outline='k')
    i.line('w', 8, 10, 10, 29)
    i.line('d', 23, 10, 21, 29)
    for x in (12, 15, 18):
        i.line('d', x, 12, x + (1 if x > 15 else 0) - (1 if x < 15 else 0), 27)
    i.fill('l', 5, 5, 26, 8)               # lid
    i.box('k', 5, 5, 26, 8)
    i.line('w', 6, 6, 25, 6)
    i.fill('d', 13, 2, 18, 4)              # handle
    i.box('k', 13, 2, 18, 5)
    return i


def trashfull32():
    """the waste bin full of paper, lid off to the side (Trash not empty)"""
    i = Icon(32)
    # paper heaped over the rim
    i.poly('w', [(7, 12), (7, 8), (10, 4), (13, 6), (16, 2), (19, 5), (22, 3),
                 (25, 7), (24, 12)], outline='k')
    i.line('d', 10, 6, 11, 11)
    i.line('d', 16, 4, 15, 11)
    i.line('d', 21, 5, 20, 11)
    i.fill('y', 12, 8, 14, 10)             # a yellow note
    i.line('k', 18, 7, 19, 10)
    # the bin
    i.poly('l', [(7, 12), (24, 12), (22, 30), (9, 30)], outline='k')
    i.line('w', 8, 13, 10, 29)
    i.line('d', 23, 13, 21, 29)
    for x in (12, 15, 18):
        i.line('d', x, 15, x + (1 if x > 15 else 0) - (1 if x < 15 else 0), 27)
    i.line('k', 6, 12, 25, 12)             # rim
    # the lid, leaning on the right side
    i.poly('l', [(26, 9), (29, 10), (29, 29), (26, 30)], outline='k')
    i.line('w', 27, 11, 27, 28)
    return i


def trash16():
    i = Icon(16)
    i.poly('l', [(3, 4), (12, 4), (11, 15), (4, 15)], outline='k')
    i.line('d', 6, 6, 6, 13)
    i.line('d', 9, 6, 9, 13)
    i.fill('l', 2, 2, 13, 3)
    i.box('k', 2, 2, 13, 3)
    i.box('k', 6, 0, 9, 2)
    return i


# ---------- USB stick ----------

def usb32():
    """a USB stick lying on its side: blue body, metal plug on the left"""
    i = Icon(32)
    i.fill('l', 1, 11, 9, 20)              # the metal plug
    i.box('k', 1, 11, 9, 20)
    i.line('w', 2, 12, 8, 12)
    i.fill('k', 3, 14, 4, 15)              # its two square holes
    i.fill('k', 6, 14, 7, 15)
    i.poly('B', [(9, 8), (28, 8), (30, 10), (30, 21), (28, 23), (9, 23)],
           outline='k')                    # the body
    i.line('C', 10, 9, 27, 9)              # shine along the top
    i.line('b', 10, 22, 28, 22)            # shade along the bottom
    i.fill('w', 13, 13, 24, 18)            # the label
    i.box('k', 13, 13, 24, 18)
    i.line('k', 15, 15, 22, 15)
    i.oval('R', 26, 14, 28, 17)            # its light
    return i


def usb16():
    i = Icon(16)
    i.fill('l', 0, 5, 4, 10)
    i.box('k', 0, 5, 4, 10)
    i.px('k', 2, 7)
    i.fill('B', 4, 3, 15, 12)
    i.box('k', 4, 3, 15, 12)
    i.line('C', 5, 4, 14, 4)
    i.fill('w', 7, 6, 12, 9)
    i.box('k', 7, 6, 12, 9)
    return i


def backup32():
    """a floppy disk with a green arrow going up off it (Backup)"""
    i = Icon(32)
    i.fill('b', 4, 8, 27, 31)              # the disk
    i.box('k', 4, 8, 27, 31)
    i.fill('l', 9, 9, 22, 16)              # metal shutter
    i.fill('b', 18, 10, 20, 15)
    i.box('k', 9, 8, 22, 16)
    i.fill('w', 8, 20, 23, 30)             # label
    i.box('k', 8, 20, 23, 30)
    for y in (23, 25, 27):
        i.line('d', 10, y, 21, y)
    i.poly('G', [(22, 0), (30, 8), (26, 8), (26, 14), (18, 14), (18, 8), (14, 8)], outline='k')
    return i


def backup16():
    i = Icon(16)
    i.fill('b', 1, 4, 13, 15)
    i.box('k', 1, 4, 13, 15)
    i.fill('l', 4, 4, 10, 7)
    i.fill('w', 3, 10, 11, 15)
    i.box('k', 3, 10, 11, 15)
    i.poly('G', [(12, 0), (16, 4), (14, 4), (14, 7), (10, 7), (10, 4), (8, 4)], outline='k')
    return i


def scan32():
    """a flatbed scanner with a page coming out and its light (Scan)"""
    i = Icon(32)
    i.poly('w', [(8, 2), (24, 2), (24, 15), (8, 15)], outline='k')    # the page
    for y in (5, 7, 9, 11):
        i.line('d', 11, y, 21, y)
    i.bevel(1, 14, 30, 22)                 # the lid
    i.fill('d', 1, 23, 30, 29)             # the body
    i.box('k', 1, 23, 30, 29)
    i.line('l', 2, 24, 29, 24)
    i.fill('G', 4, 26, 20, 26)             # the scanning light
    i.fill('k', 24, 26, 27, 27)            # its button
    return i


def scan16():
    i = Icon(16)
    i.fill('w', 4, 0, 11, 7)
    i.box('k', 4, 0, 11, 7)
    i.line('d', 6, 2, 9, 2)
    i.line('d', 6, 4, 9, 4)
    i.bevel(0, 7, 15, 11)
    i.fill('d', 0, 12, 15, 15)
    i.box('k', 0, 12, 15, 15)
    i.line('G', 2, 13, 10, 13)
    return i


def print16():
    """a printer with a page in it (Print, on the taskbar)"""
    i = Icon(16)
    i.fill('w', 4, 0, 11, 6)               # the page going in
    i.box('k', 4, 0, 11, 6)
    i.line('d', 6, 2, 9, 2)
    i.line('d', 6, 4, 9, 4)
    i.fill('l', 0, 6, 15, 12)              # the body
    i.box('k', 0, 6, 15, 12)
    i.line('w', 1, 7, 14, 7)
    i.px('G', 12, 9)                       # its light
    i.fill('w', 3, 12, 12, 15)             # the printed page
    i.box('k', 3, 12, 12, 15)
    i.line('k', 5, 14, 10, 14)
    return i


def clock32():
    i = Icon(32)
    i.oval('l', 1, 1, 30, 30, outline='k')
    i.oval('w', 4, 4, 27, 27, outline='d')
    for (x, y) in ((15, 6), (15, 25), (6, 15), (25, 15)):
        i.fill('k', x, y, x + 1, y + 1)
    for (x, y) in ((20, 8), (23, 11), (23, 20), (20, 23), (11, 23), (8, 20), (8, 11), (11, 8)):
        i.px('k', x, y)
    i.line('k', 15, 9, 15, 16)             # hour hand
    i.line('k', 16, 9, 16, 16)
    i.line('k', 16, 16, 22, 16)            # minute hand
    i.line('k', 16, 15, 22, 15)
    i.line('R', 15, 16, 10, 21)            # second hand
    i.fill('R', 15, 15, 16, 16)
    return i


def world32():
    i = Icon(32)
    i.oval('B', 1, 1, 30, 30, outline='b')
    i.poly('G', [(6, 6), (13, 4), (16, 9), (12, 13), (14, 19), (10, 25), (6, 18), (4, 11)],
           outline='g')
    i.poly('G', [(20, 7), (26, 11), (27, 18), (22, 23), (18, 16)], outline='g')
    i.fill('w', 8, 5, 11, 6)
    return i


def tetris32():
    i = Icon(32)
    def blk(c, x, y):
        i.fill(c, x, y, x + 8, y + 8)
        i.line('w', x, y, x + 7, y)
        i.line('w', x, y, x, y + 7)
        i.line('k', x + 8, y, x + 8, y + 8)
        i.line('k', x, y + 8, x + 8, y + 8)
    blk('R', 2, 3)
    blk('R', 11, 3)
    blk('R', 11, 12)
    blk('y', 20, 12)
    blk('B', 2, 21)
    blk('B', 11, 21)
    blk('B', 20, 21)
    return i


def fract(size):
    """a small Mandelbrot set in a black frame (the Fractal program)"""
    i = Icon(size)
    m = 1 if size == 16 else 2
    i.box('k', 0, m, size - 1, size - 1 - m)
    cols = 'bBtCgGyoRrM'
    w, h = size - 2, size - 2 - 2 * m
    for y in range(h):
        for x in range(w):
            cr = -2.1 + 2.8 * (x + 0.5) / w
            ci = -1.1 + 2.2 * (y + 0.5) / h
            zr = zi = 0.0
            n = 0
            while n < 24 and zr * zr + zi * zi <= 4:
                zr, zi = zr * zr - zi * zi + cr, 2 * zr * zi + ci
                n += 1
            i.px('k' if n >= 24 else cols[min(n, len(cols) - 1)], x + 1, y + 1 + m)
    return i


def app32():
    """a plain program window, for programs without their own icon"""
    i = Icon(32)
    i.fill('w', 2, 5, 29, 27)
    i.fill('b', 2, 5, 29, 9)
    i.box('k', 1, 4, 30, 28)
    i.line('d', 2, 29, 31, 29)
    i.line('d', 31, 5, 31, 29)
    i.bevel(25, 6, 28, 8)
    i.fill('l', 4, 12, 27, 13)
    i.fill('l', 4, 16, 20, 17)
    i.fill('l', 4, 20, 24, 21)
    return i


# file manager icons go to fileicons.h, not icons.h
FILE_ICONS = [
    ('folder16', folder16), ('upfolder16', upfolder16), ('home16', home16),
    ('doc16', doc16),
    ('text16', text16), ('exe16', lambda: app16()), ('pic16', lambda: image16()),
    ('pdf16', lambda: read16()), ('letter16', lambda: letter16()),
    ('sheet16', lambda: sheet16()),
    ('slides16', lambda: slides16()),
]


ICONS = [
    ('terminal32', terminal32), ('editor32', editor32), ('calc32', calc32),
    ('image32', image32), ('mine32', mine32), ('computer32', computer32),
    ('radio_off12', lambda: radio12(False)), ('radio_on12', lambda: radio12(True)),
    ('chip16', chip16), ('programs16', programs16), ('settings16', settings16),
    ('help16', help16), ('shutdown16', shutdown16), ('terminal16', terminal16),
    ('editor16', editor16), ('calc16', calc16), ('clock16', clock16),
    ('image16', image16), ('world16', world16), ('mine16', mine16),
    ('tetris16', tetris16), ('mouse16', mouse16),
    ('app16', app16), ('run16', run16),
    ('desktop16', desktop16), ('colors16', colors16),
    ('files32', files32), ('files16', files16),
    ('store32', store32), ('store16', store16),
    ('trash32', trash32), ('trash16', trash16), ('trashfull32', trashfull32),
    ('backup32', backup32), ('backup16', backup16),
    ('scan32', scan32), ('scan16', scan16), ('print16', print16),
    ('net16', net16), ('netoff16', netoff16), ('info16', info16),
    ('users32', users32), ('users16', users16),
    ('usb32', usb32), ('usb16', usb16),
    ('read32', read32), ('read16', read16),
    ('paint32', paint32), ('paint16', paint16),
    ('monit32', monit32), ('monit16', monit16),
    ('clock32', clock32), ('world32', world32), ('tetris32', tetris32),
    ('app32', app32),
    ('fract32', lambda: fract(32)), ('fract16', lambda: fract(16)),
]


# ---------- icons for the sample Store packages ----------
# Written to tools/pkg-icons/<id>32.txt; post-install.sh puts each in its
# package as lib/icon32.txt, which the desktop reads (the small one is made
# from it). Package authors can draw theirs the same way, or by hand.

def screen32():
    """a black monitor screen with a frame, for text-mode games"""
    i = Icon(32)
    i.bevel(0, 2, 31, 29)
    i.fill('k', 3, 5, 28, 26)
    return i


def pong32():
    i = screen32()
    i.fill('w', 5, 9, 6, 16)               # paddles
    i.fill('w', 25, 13, 26, 20)
    i.fill('w', 15, 11, 16, 12)            # ball
    for y in range(6, 26, 3):              # the net
        i.px('l', 16, y)
    return i


def invaders32():
    i = screen32()
    i.oval('C', 12, 6, 19, 12)             # a flying saucer: dome
    i.oval('G', 7, 10, 24, 15, outline='g')  # and its rim
    for x in (10, 15, 20):
        i.px('y', x, 12)
    i.fill('C', 14, 23, 18, 24)            # the gun
    i.px('C', 16, 22)
    i.px('w', 16, 18)                      # a shot
    i.px('w', 16, 19)
    return i


def matrix32():
    i = screen32()
    cols = [(5, 6, 14), (9, 10, 22), (13, 5, 11), (17, 12, 25), (21, 7, 19), (25, 9, 15)]
    for x, y0, y1 in cols:
        for y in range(y0, y1, 2):
            i.px('g', x, y)
            i.px('g', x + 1, y)
        i.px('G', x, y1)
        i.px('G', x + 1, y1)
    return i


def bigclock32():
    i = screen32()
    seg = {'0': 'abcdef', '1': 'bc', '2': 'abged', '3': 'abgcd', '4': 'fgbc'}
    def digit(d, x, y):
        on = seg[d]
        if 'a' in on: i.fill('G', x, y, x + 4, y)
        if 'b' in on: i.fill('G', x + 4, y, x + 4, y + 5)
        if 'c' in on: i.fill('G', x + 4, y + 5, x + 4, y + 10)
        if 'd' in on: i.fill('G', x, y + 10, x + 4, y + 10)
        if 'e' in on: i.fill('G', x, y + 5, x, y + 10)
        if 'f' in on: i.fill('G', x, y, x, y + 5)
        if 'g' in on: i.fill('G', x, y + 5, x + 4, y + 5)
    digit('1', 3, 10)
    digit('2', 9, 10)
    i.px('G', 15, 12)
    i.px('G', 15, 18)
    digit('3', 17, 10)
    digit('4', 23, 10)
    return i


def train32():
    i = Icon(32)
    i.fill('d', 0, 27, 31, 27)             # the rails
    i.fill('k', 3, 13, 22, 23)             # boiler
    i.fill('k', 21, 7, 29, 23)             # cab
    i.fill('y', 23, 9, 27, 13)             # window
    i.fill('k', 5, 7, 8, 12)               # chimney
    i.oval('l', 2, 1, 9, 6)                # smoke
    i.fill('R', 1, 21, 30, 22)
    for x in (4, 12, 22):
        i.oval('d', x, 21, x + 6, 27, outline='k')
    return i


def music32():
    i = Icon(32)
    i.oval('B', 3, 21, 12, 28, outline='b')    # two notes joined by a beam
    i.oval('B', 18, 18, 27, 25, outline='b')
    i.fill('b', 11, 6, 12, 24)                 # stems
    i.fill('b', 26, 3, 27, 21)
    i.poly('b', [(11, 6), (27, 2), (27, 6), (11, 10)])
    i.line('w', 5, 23, 7, 22)                  # shine
    i.line('w', 20, 20, 22, 19)
    return i


def music16():
    i = Icon(16)
    i.fill('k', 5, 3, 5, 12)                   # stems and beam
    i.fill('k', 12, 1, 12, 10)
    i.poly('k', [(5, 3), (12, 1), (12, 3), (5, 5)])
    i.fill('B', 2, 11, 5, 13)                  # note heads, bright so they
    i.fill('B', 1, 12, 6, 12)                  # show on a selected menu item
    i.fill('B', 9, 9, 12, 11)
    i.fill('B', 8, 10, 13, 10)
    i.px('w', 2, 11)
    i.px('w', 9, 9)
    return i


PKG_ICONS = [
    ('pong', pong32), ('invaders', invaders32), ('matrix', matrix32),
    ('ttyclock', bigclock32), ('sl', train32), ('music', music32),
]
PKG_ICONS16 = [('music', music16)]


def find_font(size):
    for f in ['/usr/share/fonts/truetype/freefont/FreeSansBold.ttf',
              '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf']:
        if os.path.exists(f):
            return ImageFont.truetype(f, size)
    sys.exit('no bold font found for the banner')


def banner(text, width):
    """Text rotated to read bottom to top, 1 bit, `width` pixels wide.
    Returns (height, rows of int bits, MSB = leftmost)."""
    font = find_font(17)
    l, t, r, b = font.getbbox(text)
    im = Image.new('L', (r - l + 2, width), 0)
    ImageDraw.Draw(im).text((1 - l, (width - (b - t)) // 2 - t), text, font=font, fill=255)
    im = im.point(lambda v: 255 if v >= 110 else 0).rotate(90, expand=True)
    rows = []
    for y in range(im.height):
        bits = 0
        for x in range(width):
            if im.getpixel((x, y)):
                bits |= 1 << (15 - x)
        rows.append(bits)
    return im.height, rows


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out = ['/* Generated by gen_icons.py: sxdesk icons, one character per pixel.',
           ' * See gen_icons.py for the colour letters. */', '']
    previews = []
    for name, fn in ICONS:
        ic = fn()
        out.append('static const char ic_%s[] =' % name)
        for row in ic.text():
            out.append('\t"%s"' % row)
        out[-1] += ';'
        out.append('')
        previews.append(ic)
    h, rows = banner('SX-Linux', 16)
    out.append('/* Start menu banner, 16 pixels wide, text reads bottom to top */')
    out.append('#define BANNER_H %d' % h)
    out.append('static const unsigned short banner_bits[BANNER_H] = {')
    for k in range(0, h, 8):
        out.append('\t' + ' '.join('0x%04x,' % v for v in rows[k:k + 8]))
    out.append('};')
    with open(os.path.join(here, 'icons.h'), 'w') as f:
        f.write('\n'.join(out) + '\n')
    fout = ['/* Generated by gen_icons.py: icons for Files (sxfiles), one character',
            ' * per pixel. See gen_icons.py for the colour letters. */', '']
    for name, fn in FILE_ICONS:
        ic = fn()
        fout.append('static const char ic_%s[] =' % name)
        for row in ic.text():
            fout.append('\t"%s"' % row)
        fout[-1] += ';'
        fout.append('')
        previews.append(ic)
    with open(os.path.join(here, 'fileicons.h'), 'w') as f:
        f.write('\n'.join(fout) + '\n')
    # Store package icons: only where the repository has that folder
    pkgdir = os.path.join(here, '..', '..', 'tools', 'pkg-icons')
    if not os.path.isdir(pkgdir):
        PKG_ICONS[:] = []
        PKG_ICONS16[:] = []
    for name, fn in PKG_ICONS:
        ic = fn()
        with open(os.path.join(pkgdir, name + '32.txt'), 'w') as f:
            f.write('\n'.join(ic.text()) + '\n')
        previews.append(ic)
    for name, fn in PKG_ICONS16:
        with open(os.path.join(pkgdir, name + '16.txt'), 'w') as f:
            f.write('\n'.join(fn().text()) + '\n')

    # preview sheet, 4x zoom
    sheet = Image.new('RGB', (len(previews) * 36, 36), (192, 192, 192))
    for k, ic in enumerate(previews):
        rgb = Image.new('RGB', (ic.size, ic.size), (192, 192, 192))
        for y in range(ic.size):
            for x in range(ic.size):
                v = ic.im.getpixel((x, y))
                if v:
                    rgb.putpixel((x, y), PAL[KEYS[v]])
        sheet.paste(rgb, (k * 36 + 2, 2))
    sheet = sheet.resize((sheet.width * 4, sheet.height * 4), Image.NEAREST)
    sheet.save(os.path.join(os.environ.get('PREVIEW_DIR', '/tmp'), 'icons-preview.png'))


if __name__ == '__main__':
    main()
