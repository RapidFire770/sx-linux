#!/usr/bin/env python3
"""Draw the extra sxdesk wallpapers: mountains.sxw and logo.sxw.

    python3 mkart.py [outdir]

Both are drawn here (no photos), in the 16 EGA colours, and written in
the .sxw format described in mkwall.py. The results are committed, so
the build needs no Python.
"""
import os
import random
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

EGA = [
    (0, 0, 0), (0, 0, 128), (0, 128, 0), (0, 128, 128),
    (128, 0, 0), (128, 0, 128), (128, 64, 0), (192, 192, 192),
    (128, 128, 128), (0, 0, 255), (0, 255, 0), (0, 255, 255),
    (255, 0, 0), (255, 0, 255), (255, 255, 0), (255, 255, 255),
]
BLACK, NAVY, GREEN, TEAL, LTGRAY, DKGRAY, BLUE, YELLOW, WHITE = 0, 1, 2, 3, 7, 8, 9, 14, 15
FLAG_STARS = 1
FLAG_DOUBLE = 2     # sxdesk draws each pixel 2x2: 320x226 fills the desktop


def write(path, im, bg, flags):
    """im: 'P' image whose values are EGA colour numbers."""
    w, h = im.size
    data = bytearray(b'SXW1' + struct.pack('<HHBB', w, h, bg, flags))
    px = list(im.tobytes())
    for y in range(h):
        row = px[y * w:(y + 1) * w] + [bg]
        for x in range(0, w, 2):
            data.append((row[x] << 4) | row[x + 1])
    open(path, 'wb').write(data)
    rgb = Image.new('RGB', (w, h))
    rgb.putdata([EGA[v] for v in px])
    rgb.save(os.path.join(os.environ.get('PREVIEW_DIR', '/tmp'),
                          os.path.basename(path) + '.png'))
    print('%s: %d bytes' % (path, len(data)))


def ridge(rnd, w, base, rough, peaks):
    """A mountain skyline: y for each x."""
    ys = []
    for x in range(w):
        y = base
        for px, py, spread in peaks:
            y = min(y, py + abs(x - px) * spread)
        ys.append(y)
    # roughen
    out, d = [], 0
    for y in ys:
        d = max(-rough, min(rough, d + rnd.choice((-1, 0, 1))))
        out.append(y + d)
    return out


def mountains():
    rnd = random.Random(386)
    w, h = 320, 226     # doubled: the 640x452 desktop above the taskbar
    im = Image.new('P', (w, h), NAVY)
    d = ImageDraw.Draw(im)
    # moon
    d.ellipse((236, 20, 266, 50), fill=YELLOW)
    d.ellipse((246, 16, 274, 46), fill=NAVY)
    # a few stars inside the picture (sxdesk draws the rest round it)
    for _ in range(45):
        x, y = rnd.randrange(w), rnd.randrange(100)
        if not (226 < x < 280 and 10 < y < 60):
            im.putpixel((x, y), WHITE if rnd.random() < 0.3 else DKGRAY)
    # far range: grey with snow
    far = ridge(rnd, w, 170, 3, [(60, 80, 0.9), (150, 62, 1.0), (250, 90, 0.8)])
    for x in range(w):
        top = far[x]
        d.line((x, top, x, h), fill=DKGRAY)
        snow = 18 - (top - 62) // 3
        if snow > 0:
            d.line((x, top, x, top + snow), fill=WHITE)
            if snow > 4 and x % 3 == 0:
                d.point((x, top + snow), fill=LTGRAY)
    # near range: dark green forest slopes
    near = ridge(rnd, w, 200, 2, [(20, 135, 0.6), (120, 150, 0.7), (230, 140, 0.5), (310, 155, 0.6)])
    for x in range(w):
        d.line((x, near[x], x, h), fill=GREEN)
    # pine trees along the near slopes
    for x in range(4, w - 4, 9):
        bx = x + rnd.randrange(-2, 3)
        by = near[min(w - 1, max(0, bx))] + rnd.randrange(2, 10)
        th = rnd.randrange(10, 18)
        d.polygon([(bx, by - th), (bx - 4, by), (bx + 4, by)], fill=BLACK)
    # lake at the bottom with the moon's reflection
    d.rectangle((0, 192, w - 1, h - 1), fill=BLUE)
    for y in range(195, h, 3):
        d.line((rnd.randrange(0, 40), y, rnd.randrange(60, 120), y), fill=NAVY)
        d.line((rnd.randrange(160, 200), y, rnd.randrange(220, 300), y), fill=NAVY)
    for y in range(194, h, 2):
        k = (y - 194) // 3
        d.line((247 - k, y, 255 + k, y), fill=YELLOW)
    return im


def find_font(size):
    for f in ['/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf',
              '/usr/share/fonts/truetype/freefont/FreeSansBold.ttf']:
        if os.path.exists(f):
            return ImageFont.truetype(f, size)
    sys.exit('no bold font found')


def logo():
    w, h = 320, 120
    im = Image.new('P', (w, h), TEAL)
    d = ImageDraw.Draw(im)
    big = find_font(54)
    small = find_font(16)
    t = 'SX-Linux'
    l, tp, r, b = big.getbbox(t)
    x = (w - (r - l)) // 2 - l
    # 1 bit text so there are no in-between colours
    mask = Image.new('L', (w, h), 0)
    ImageDraw.Draw(mask).text((x, 8 - tp), t, font=big, fill=255)
    mask = mask.point(lambda v: 255 if v >= 128 else 0)
    shadow = Image.new('L', (w, h), 0)
    shadow.paste(mask, (3, 3))
    im.paste(BLACK, (0, 0), shadow)
    im.paste(WHITE, (0, 0), mask)
    s = 'for the Book386'
    l, tp, r, b = small.getbbox(s)
    sm = Image.new('L', (w, h), 0)
    ImageDraw.Draw(sm).text(((w - (r - l)) // 2 - l, 80 - tp), s, font=small, fill=255)
    im.paste(YELLOW, (0, 0), sm.point(lambda v: 255 if v >= 128 else 0))
    d.line((40, 72, w - 40, 72), fill=WHITE)
    d.line((40, 73, w - 40, 73), fill=BLACK)
    return im


if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
    write(os.path.join(out, 'mountains.sxw'), mountains(), NAVY, FLAG_DOUBLE)
    write(os.path.join(out, 'logo.sxw'), logo(), TEAL, 0)
