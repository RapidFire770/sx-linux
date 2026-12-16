#!/usr/bin/env python3
"""Make the sxdesk wallpaper earth.sxw from the Microwindows earth photo.

    python3 mkwall.py <earth.jpg> [out.sxw] [preview.png]

earth.jpg is extapps/microwindows/src/demos/nanox/images/earth.jpg in the
ELKS tree. The result is committed, so the build needs no Python imaging.

.sxw format (read by sxdesk.c):
    "SXW1", width, height (16 bit little endian), background colour,
    flags (bit 0: draw stars), then rows of 4 bit EGA colour numbers, two
    pixels per byte, left pixel in the high nibble. Pixels of the
    background colour are not drawn; sxdesk paints the desktop in it.
"""
import math
import struct
import sys

from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

# the VGA 16 colour palette as Nano-X sets it (engine/devpal4.c)
EGA = [
    (0, 0, 0), (0, 0, 128), (0, 128, 0), (0, 128, 128),
    (128, 0, 0), (128, 0, 128), (128, 64, 0), (192, 192, 192),
    (128, 128, 128), (0, 0, 255), (0, 255, 0), (0, 255, 255),
    (255, 0, 0), (255, 0, 255), (255, 255, 0), (255, 255, 255),
]
BLACK, NAVY, TEAL, LTGRAY, DKGRAY, BLUE, CYAN, WHITE = 0, 1, 3, 7, 8, 9, 11, 15
# colours the globe may use (no reds, magentas or yellow)
GLOBE = [BLACK, NAVY, 2, TEAL, 6, LTGRAY, DKGRAY, BLUE, CYAN, WHITE]

SIZE = 300          # wallpaper square, globe plus glow
GLOBE_D = 280       # globe diameter
FLAG_STARS = 1


def make(src):
    photo = Image.open(src).convert('RGB')
    # the photo's globe is about 392 px across, centred
    w, h = photo.size
    d = min(w, h) - 6
    photo = photo.crop(((w - d) // 2, (h - d) // 2, (w + d) // 2, (h + d) // 2))
    photo = photo.resize((GLOBE_D, GLOBE_D), Image.LANCZOS)
    photo = ImageEnhance.Brightness(photo).enhance(1.25)
    photo = ImageEnhance.Color(photo).enhance(1.4)
    # tint the dark sea blue, as in the design concept
    sea = Image.new('RGB', photo.size, (0, 50, 170))
    lum = photo.convert('L').point(lambda v: 255 - min(255, v * 4))
    photo = Image.composite(sea, photo, lum.point(lambda v: v * 9 // 10))

    img = Image.new('RGB', (SIZE, SIZE), (0, 0, 0))
    off = (SIZE - GLOBE_D) // 2
    mask = Image.new('L', (GLOBE_D, GLOBE_D), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, GLOBE_D - 1, GLOBE_D - 1), fill=255)
    img.paste(photo, (off, off), mask)

    # blue glow: rings round the globe, brightest at the edge
    glow = Image.new('RGB', (SIZE, SIZE), (0, 0, 0))
    gd = ImageDraw.Draw(glow)
    c = SIZE / 2
    for i in range(9, 0, -1):
        r = GLOBE_D / 2 + i
        k = (10 - i) / 10
        gd.ellipse((c - r, c - r, c + r, c + r),
                   outline=(int(40 * k), int(110 * k), int(255 * k)), width=1)
    glow = glow.filter(ImageFilter.GaussianBlur(1.2))
    outside = Image.new('L', (SIZE, SIZE), 255)
    ImageDraw.Draw(outside).ellipse((off, off, off + GLOBE_D - 1, off + GLOBE_D - 1), fill=0)
    img.paste(glow, (0, 0), outside)
    # lit rim on the globe edge
    rim = Image.new('L', (SIZE, SIZE), 0)
    ImageDraw.Draw(rim).ellipse((off, off, off + GLOBE_D - 1, off + GLOBE_D - 1),
                                outline=255, width=3)
    img = Image.composite(Image.new('RGB', img.size, (60, 140, 255)), img,
                          rim.filter(ImageFilter.GaussianBlur(1)).point(lambda v: v * 7 // 10))

    pal = Image.new('P', (1, 1))
    flat = []
    for i in range(256):
        flat += EGA[GLOBE[i]] if i < len(GLOBE) else EGA[0]
    pal.putpalette(flat)
    q = img.quantize(palette=pal, dither=Image.FLOYDSTEINBERG)
    px = [GLOBE[v] if v < len(GLOBE) else 0 for v in q.tobytes()]
    # outside the glow is pure background (no dither specks)
    for y in range(SIZE):
        for x in range(SIZE):
            if math.hypot(x + 0.5 - c, y + 0.5 - c) > GLOBE_D / 2 + 9:
                px[y * SIZE + x] = BLACK
    return px


def write(px, out, preview):
    data = bytearray(b'SXW1' + struct.pack('<HHBB', SIZE, SIZE, BLACK, FLAG_STARS))
    for y in range(SIZE):
        row = px[y * SIZE:(y + 1) * SIZE] + [BLACK]
        for x in range(0, SIZE, 2):
            data.append((row[x] << 4) | row[x + 1])
    open(out, 'wb').write(data)
    if preview:
        im = Image.new('RGB', (SIZE, SIZE))
        im.putdata([EGA[v] for v in px])
        im.save(preview)
    print('%s: %d bytes' % (out, len(data)))


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    write(make(sys.argv[1]), sys.argv[2] if len(sys.argv) > 2 else 'earth.sxw',
          sys.argv[3] if len(sys.argv) > 3 else None)
