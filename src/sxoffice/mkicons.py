#!/usr/bin/env python3
"""Writes icons.h: the small pictures of the Office programs' tool bars and
their icons, as letters (see ui_art() in ../sxui/sxui.h). The output is kept
in git: python3 mkicons.py > icons.h; and python3 mkicons.py icons writes the
Store package's NAME32.txt and NAME16.txt."""
import sys

class Pic:
    def __init__(self, n=16):
        self.n = n
        self.a = [['.'] * n for _ in range(n)]
    def box(self, x, y, w, h, c='k'):
        for j in range(y, y + h):
            for i in range(x, x + w):
                if 0 <= i < self.n and 0 <= j < self.n:
                    self.a[j][i] = c
        return self
    def frame(self, x, y, w, h, c='k'):
        self.box(x, y, w, 1, c).box(x, y + h - 1, w, 1, c)
        return self.box(x, y, 1, h, c).box(x + w - 1, y, 1, h, c)
    def dots(self, pts, c='k'):
        for x, y in pts:
            self.a[y][x] = c
        return self
    def art(self, x, y, rows, c='k'):
        for j, r in enumerate(rows):
            for i, ch in enumerate(r):
                if ch != ' ':
                    self.a[y + j][x + i] = c if ch == '#' else ch
        return self

def lines(spec):
    p = Pic()
    for k, (x, w) in enumerate(spec):
        p.box(x, 2 + 2 * k, w, 1)
    return p

icons = {}
# the signs of a list
icons['sign_dot'] = Pic().art(5, 5, [" ### ", "#####", "#####", "#####", " ### "])
icons['sign_ring'] = Pic().art(5, 5, [" ### ", "#   #", "#   #", "#   #", " ### "])
icons['sign_box'] = Pic().box(6, 6, 4, 4)
icons['sign_dash'] = Pic().box(4, 8, 7, 1)
icons['sign_check'] = Pic().art(4, 4, ["       #", "      ##", "     ## ", "#   ##  ",
                                       "## ##   ", " ###    ", "  #     "])
icons['sign_arrow'] = Pic().art(3, 4, ["     #   ", "     ##  ", "######## ", "#########",
                                       "######## ", "     ##  ", "     #   "])
icons['italic'] = Pic().art(4, 3, ["   #####", "     ## ", "     ## ", "    ##  ", "    ##  ",
                                   "    ##  ", "   ##   ", "   ##   ", " #####  "])
icons['under'] = Pic().art(4, 3, ["### ###", " #   # ", " #   # ", " #   # ", " #   # ",
                                  " #   # ", " #   # ", "  ###  ", "       ", "#######"])
icons['bold'] = Pic().art(4, 3, ["#####  ", " ## ## ", " ## ## ", " ####  ", " ## ## ",
                                 " ## ## ", " ## ## ", " ## ## ", "#####  "])
W, S = (2, 12), None
icons['left'] = lines([(2, 12), (2, 8), (2, 12), (2, 7), (2, 12), (2, 9)])
icons['centre'] = lines([(2, 12), (4, 8), (2, 12), (5, 6), (2, 12), (4, 8)])
icons['right'] = lines([(2, 12), (6, 8), (2, 12), (7, 7), (2, 12), (5, 9)])
icons['justify'] = lines([(2, 12)] * 6)
b = Pic()
for y in (2, 7, 12):
    b.box(1, y, 3, 3, 'b').box(6, y + 1, 9, 1)
icons['bullets'] = b
b = Pic().art(1, 1, [" # ", "## ", " # ", "###"], 'b').art(1, 6, ["## ", "  #", " # ", "###"], 'b')
b.art(1, 11, ["###", " ##", "  #", "## "], 'b')
for y in (3, 8, 13):
    b.box(6, y - 1, 9, 1)
icons['numbers'] = b
def dent(arrow):
    p = Pic().box(1, 2, 14, 1).box(7, 5, 8, 1).box(7, 8, 8, 1).box(1, 11, 14, 1)
    return p.art(1, 4, arrow, 'b')
icons['less'] = dent(["  # ", " ## ", "####", " ## ", "  # "][:5])
icons['more'] = dent([" #  ", " ## ", "####", " ## ", " #  "][:5])
icons['colour'] = Pic().art(4, 1, ["   ##  ", "   ##  ", "  # ## ", "  # ## ", "  # ## ", " ##### ",
                                   " #   ##", "##   ##"]).box(2, 11, 12, 3, 'R')
icons['marker'] = Pic().art(3, 1, ["       ##", "      #yy#", "     #yy# ", "    #yy#  ",
                                   "   #yy#   ", "  ###y#   ", "  ##dd    ", " ##       "]
                            ).box(2, 11, 12, 3, 'y')
# the buttons in the menu bar's corner
icons['tools'] = Pic().frame(1, 2, 14, 12).box(2, 3, 12, 3, 'b').dots([(4, 4), (7, 4), (10, 4)], 'w').box(2, 6, 12, 7, 'w')
p = Pic().frame(1, 2, 14, 12).box(2, 3, 12, 10, 'w').box(10, 3, 4, 10, 'b')
icons['panel'] = p.dots([(11, 5), (12, 5), (11, 7), (12, 7), (11, 9), (12, 9)], 'w')
icons['full'] = Pic().art(2, 2, ["#####  #####", "####    ####", "###      ###", "####    ####", "# ##    ## #",
                                 "            ", "            ", "# ##    ## #", "####    ####",
                                 "###      ###", "####    ####", "#####  #####"])
# the Spreadsheet's
icons['sum'] = Pic().art(4, 3, ["########", " ##    #", "  ##    ", "   ##   ", "    ##  ", "   ##   ",
                                "  ##    ", " ##    #", "########"])
icons['money'] = Pic().art(4, 2, ["   #   ", " ##### ", "## # ##", "## #   ", " ##### ", "   # ##",
                                  "   # ##", "## # ##", " ##### ", "   #   "], 'g')
icons['percent'] = Pic().art(3, 3, [" ##    #", "#  #  # ", "#  # #  ", " ## #   ", "   #  ##", "  # #  #",
                                    " #  #  #", "#    ## "])
def places(rows, arrow):
    zero = [" # ", "# #", "# #", "# #", " # "]
    p = Pic().box(1, 7, 1, 1).box(1, 14, 1, 1)
    for y, n in zip((3, 10), rows):
        for k in range(n):
            p.art(3 + 4 * k, y, zero)
    return p.art(10, 3 if rows[0] < rows[1] else 10, arrow, 'b')
icons['places'] = places((1, 3), [" # ", "  #", "###", "  #", " # "])
icons['fewer'] = places((3, 1), [" # ", "#  ", "###", "#  ", " # "])
icons['merge'] = Pic().frame(1, 3, 14, 10).art(3, 6, [" #      # ", "##      ##", "## #### ##", "##      ##"], 'b')
icons['lines'] = Pic().frame(2, 2, 13, 13).box(8, 2, 1, 13).box(2, 8, 13, 1)
def sort(top, low):
    p = Pic().art(2, 1, top, 'b').art(2, 9, low, 'r')
    return p.box(11, 2, 1, 12).art(9, 11, ["#   #", " # # ", "  #  "])
A, Z = [" ## ", "#  #", "####", "#  #", "#  #", "#  #"], ["####", "   #", "  # ", " #  ", "#   ", "####"]
icons['sortup'] = sort(A, Z)
icons['sortdown'] = sort(Z, A)
icons['chart'] = Pic().box(1, 1, 1, 14).box(1, 14, 14, 1).box(3, 7, 3, 7, 'b').box(7, 3, 3, 11, 'R').box(11, 9, 3, 5, 'g')
# the Presentations'
icons['newslide'] = Pic().frame(1, 3, 12, 10).box(2, 4, 10, 8, 'w').box(4, 6, 6, 1, 'b').box(4, 8, 6, 1, 'd'
    ).art(9, 8, ["  g  ", "  g  ", "ggggg", "  g  ", "  g  "])
icons['textbox'] = Pic().frame(1, 2, 14, 12, 'd').box(2, 3, 12, 10, 'w').box(5, 5, 6, 1).box(7, 5, 2, 6)
icons['picture'] = Pic().frame(1, 2, 14, 12).box(2, 3, 12, 10, 'C').box(10, 4, 3, 3, 'y').art(2, 7, [
    "   gg       ", "  gggg   g  ", " gggggg ggg ", "gggggggggggg", "gggggggggggg", "gggggggggggg"])
icons['shapes'] = Pic().box(1, 2, 8, 8, 'b').art(6, 6, ["   RRR   ", " RRRRRRR ", " RRRRRRR ", "RRRRRRRRR",
    "RRRRRRRRR", "RRRRRRRRR", " RRRRRRR ", " RRRRRRR ", "   RRR   "])
icons['fill'] = Pic().art(2, 1, ["     #      ", "    # #     ", "   # w#     ", "  #www w#   ", " #wwwww w#b ",
    "#yyyyyyyy#bb", " #yyyyyy# bb", "  #yyyy#  bb", "   #yy#   b ", "    ##      "]).box(2, 12, 12, 3, 'b')
icons['pen'] = Pic().art(3, 1, ["       ## ", "      #yy#", "     #yy# ", "    #yy#  ", "   #yy#   ", "  #yy#    ",
    "  w##     ", " #w       ", " #        "]).box(2, 12, 12, 2, 'r')
icons['play'] = Pic().frame(1, 1, 14, 11).box(2, 2, 12, 9, 'w').art(6, 3, ["g    ", "ggg  ", "ggggg", "ggggg", "ggg  ", "g    "]
    ).box(7, 12, 2, 2).box(4, 14, 8, 1)
icons['rect'] = Pic().frame(2, 4, 12, 9).box(3, 5, 10, 7, 'B')
icons['round'] = Pic().art(2, 4, [" ########## ", "#BBBBBBBBBB#", "#BBBBBBBBBB#", "#BBBBBBBBBB#", "#BBBBBBBBBB#",
    "#BBBBBBBBBB#", "#BBBBBBBBBB#", "#BBBBBBBBBB#", " ########## "])
icons['oval'] = Pic().art(2, 4, ["   ######   ", " ##BBBBBB## ", "#BBBBBBBBBB#", "#BBBBBBBBBB#", "#BBBBBBBBBB#",
    "#BBBBBBBBBB#", "#BBBBBBBBBB#", " ##BBBBBB## ", "   ######   "])
p = Pic()
for k in range(12):
    p.dots([(2 + k, 13 - k)])
icons['line'] = p
p = Pic()
for k in range(12):
    p.dots([(2 + k, 13 - k)])
icons['arrow'] = p.art(8, 2, ["######", " #####", "  ####", "   ###", "    ##", "     #"])
icons['block'] = Pic().art(2, 3, ["      #     ", "      ##    ", "      #B#   ", "#######BB#  ", "#BBBBBBBBB# ",
    "#BBBBBBBBBB#", "#BBBBBBBBB# ", "#######BB#  ", "      #B#   ", "      ##    ", "      #     "])
icons['star'] = Pic().art(1, 2, ["      #      ", "     #y#     ", "     #y#     ", " ####yyy#### ", " ##yyyyyyy## ",
    "   ##yyy##   ", "   #yyyyy#   ", "  #yyy#yyy#  ", "  #y## ##y#  ", " ###     ### "])
icons['speech'] = Pic().art(2, 3, [" ########## ", "#wwwwwwwwww#", "#wwwwwwwwww#", "#wwwwwwwwww#", "#wwwwwwwwww#",
    " ##www##### ", "  #ww#      ", "  #w#       ", "  ##        "])
# a screen on a stand, with a chart
def screen(n):
    p = Pic(n)
    if n == 16:
        p.box(1, 1, 14, 1).frame(2, 2, 12, 9).box(3, 3, 10, 7, 'w').box(4, 7, 2, 3, 'b').box(7, 5, 2, 5, 'R').box(10, 6, 2, 4, 'g')
        return p.art(4, 11, ["   ##   ", "  #  #  ", " #    # ", "#      #"])
    p.box(3, 5, 28, 17, 'd').box(1, 2, 30, 3).box(2, 3, 28, 1, 'd').frame(3, 5, 26, 16).box(4, 6, 24, 14, 'w')
    p.box(7, 8, 12, 2, 'b').box(7, 14, 4, 5, 'b').box(13, 11, 4, 8, 'R').box(19, 13, 4, 6, 'g')
    p.box(6, 19, 20, 1)
    for k in range(9):
        p.box(14 - k, 21 + k, 2, 1).box(16 + k, 21 + k, 2, 1)
    return p.box(15, 21, 2, 8)
icons['show'] = screen(16)
# the Word Processor: a sheet with a corner turned down, and a pen
def sheet(n):
    p = Pic(n)
    if n == 16:
        p.frame(2, 0, 11, 16).box(3, 1, 9, 14, 'w').box(10, 0, 3, 3, '.').dots([(10, 1), (11, 2), (12, 3)], 'k')
        p.box(9, 0, 1, 4).box(9, 3, 4, 1).box(5, 3, 3, 1, 'b')
        for y in (6, 8, 10, 12):
            p.box(4, y, 7 if y != 12 else 4, 1, 'b')
        return p
    p.box(7, 3, 19, 28, 'd').frame(5, 1, 19, 28).box(6, 2, 17, 26, 'w')
    for k in range(6):
        p.box(18 + k, 1, 7, 1 + k, '.')
    p.box(18, 1, 1, 6).box(18, 6, 6, 1).box(24, 3, 2, 4, '.')
    for k in range(5):
        p.dots([(19 + k, 2 + k)], 'k')
        p.box(19, 2 + k, k, 1, 'l') if k else None
    p.art(8, 4, ["#   #   #", "#   #   #", "#  # #  #", " # # # # ", " # # # # ", " ##   ## ", "  #   #  "], 'b')
    for y in range(13, 26, 3):
        p.box(8, y, 13 if y < 25 else 8, 1, 'b')
    return p
icons['write'] = sheet(16)
# the Spreadsheet: a table with its headings, and a chart on it
def table(n):
    p = Pic(n)
    if n == 16:
        p.frame(1, 1, 14, 14).box(2, 2, 12, 12, 'w').box(2, 2, 12, 2, 'g').box(2, 4, 3, 10, 'l')
        for y in (4, 7, 10):
            p.box(2, y, 12, 1, 'd')
        for x in (5, 9):
            p.box(x, 2, 1, 12, 'd')
        return p.box(6, 11, 3, 3, 'b').box(10, 8, 4, 6, 'R')
    p.box(4, 5, 26, 25, 'd').frame(2, 3, 26, 25).box(3, 4, 24, 23, 'w').box(3, 4, 24, 4, 'g').box(3, 8, 5, 19, 'l')
    for y in (8, 12, 16, 20, 24):
        p.box(3, y, 24, 1, 'd')
    for x in (8, 14, 20):
        p.box(x, 4, 1, 23, 'd')
    p.box(10, 21, 4, 6, 'b').box(15, 14, 4, 13, 'R').box(20, 18, 4, 9, 'y')
    for y in (10, 14, 18, 22):
        p.box(4, y, 3, 1)
    return p
icons['sheet'] = table(16)
big = {'write': sheet(32), 'sheet': table(32), 'show': screen(32)}

if len(sys.argv) > 1:
    for k, p in big.items():
        for n, q in ((32, p), (16, icons[k])):
            with open(f"{k}{n}.txt", "w") as f:
                f.write("".join("".join(r) + "\n" for r in q.a))
else:
    print("/* made by mkicons.py: letters as for ui_art() */")
    for k, p in icons.items():
        print(f"static const char art_{k}[] =")
        print("\n".join('\t"' + "".join(r) + '"' for r in p.a) + ";")
