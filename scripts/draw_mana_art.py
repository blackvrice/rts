#!/usr/bin/env python3
"""Draws the mana vein and the two mines that stand on it (art/mana/*.png).

  py scripts/draw_mana_art.py

Drawn by code, so the pictures are the project's own. They stand in until the peoples get
buildings of their own (docs/20). Only the standard library is used.
"""
import os
import struct
import zlib

OUT = os.path.join(os.path.dirname(__file__), "..", "art", "mana")
LINE = (38, 28, 62)
CRYSTAL = [(74, 52, 150), (112, 84, 214), (158, 134, 250), (214, 204, 255)]  # dark side to gleam
ROCK = [(70, 66, 84), (98, 94, 112), (130, 126, 144)]
WOOD = [(92, 58, 38), (134, 88, 54), (172, 120, 74)]
STONE = [(104, 106, 124), (142, 146, 164), (180, 184, 200)]
HIDE = [(120, 84, 58), (164, 120, 82), (200, 160, 112)]
TEAMS = {"blue": [(44, 84, 150), (74, 130, 204)], "red": [(150, 44, 52), (212, 78, 78)]}


class Canvas:
    def __init__(self, size):
        self.size = size
        self.px = {}

    def dot(self, x, y, color):
        if 0 <= x < self.size and 0 <= y < self.size:
            self.px[x, y] = color

    def poly(self, points, color):
        """Fills a polygon by pixel centers."""
        for y in range(self.size):
            for x in range(self.size):
                inside = False
                for (ax, ay), (bx, by) in zip(points, points[1:] + points[:1]):
                    if (ay > y + .5) != (by > y + .5) and x + .5 < (bx - ax) * (y + .5 - ay) / (by - ay) + ax:
                        inside = not inside
                if inside:
                    self.px[x, y] = color

    def outline(self):
        for x, y in list(self.px):
            for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if (nx, ny) not in self.px:
                    self.dot(nx, ny, LINE)

    def crystal(self, x, base, width, height, lean=0):
        """A six sided shard: dark right side, light left side, a gleam at the edge."""
        tip = (x + lean, base - height)
        half = width / 2
        shoulder = base - height * .68
        left, right = (x - half + lean * .6, shoulder), (x + half + lean * .6, shoulder)
        foot_l, foot_r = (x - half * .8, base), (x + half * .8, base)
        middle = (x + lean * .6 - half * .1, shoulder + 1)
        self.poly([tip, right, foot_r, foot_l, left], CRYSTAL[1])
        self.poly([tip, right, foot_r, (x, base), middle], CRYSTAL[0])
        self.poly([tip, middle, left], CRYSTAL[2])
        gx, gy = int(left[0]) + 1, int(shoulder)
        for i in range(max(2, height // 4)):
            self.dot(gx, gy + i, CRYSTAL[3])

    def save(self, name):
        rows = b"".join(b"\0" + b"".join(
            bytes(self.px[x, y] + (255,)) if (x, y) in self.px else b"\0\0\0\0" for x in range(self.size))
            for y in range(self.size))
        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
        os.makedirs(OUT, exist_ok=True)
        with open(os.path.join(OUT, name), "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.size, self.size, 8, 6, 0, 0, 0))
                    + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def vein():
    c = Canvas(32)
    c.poly([(3, 27), (6, 22), (12, 20), (22, 20), (28, 23), (30, 27), (26, 30), (7, 30)], ROCK[1])
    c.poly([(3, 27), (30, 27), (26, 30), (7, 30)], ROCK[0])
    c.poly([(6, 23), (12, 21), (15, 23), (9, 25)], ROCK[2])
    c.outline()
    c.crystal(8, 25, 6, 12, -3)
    c.crystal(24, 25, 6, 13, 3)
    c.crystal(16, 25, 9, 22)
    c.crystal(12, 28, 5, 9, -1)
    c.crystal(21, 28, 5, 8, 1)
    c.outline()
    c.save("mana_vein.png")


def flag(c, x, top, team):
    dark, light = TEAMS[team]
    for y in range(top, top + 11):
        c.dot(x, y, WOOD[0])
    c.poly([(x + 1, top), (x + 8, top + 1), (x + 6, top + 3), (x + 8, top + 6), (x + 1, top + 5)], light)
    c.poly([(x + 1, top + 4), (x + 7, top + 5), (x + 8, top + 6), (x + 1, top + 6)], dark)


def refinery(team):
    """Human: a stone ring around the crystals, below a wooden hoist."""
    c = Canvas(40)
    for x in (7, 30):
        c.poly([(x, 9), (x + 3, 9), (x + 3, 32), (x, 32)], WOOD[1])
        c.poly([(x + 2, 9), (x + 3, 9), (x + 3, 32), (x + 2, 32)], WOOD[0])
    c.poly([(4, 13), (20, 4), (36, 13), (36, 16), (20, 8), (4, 16)], TEAMS[team][1])
    c.poly([(20, 4), (36, 13), (36, 16), (20, 8)], TEAMS[team][0])
    c.outline()
    c.crystal(14, 30, 7, 13, -2)
    c.crystal(26, 30, 7, 13, 2)
    c.crystal(20, 30, 9, 19)
    c.outline()
    c.poly([(3, 28), (37, 28), (35, 36), (5, 36)], STONE[1])
    c.poly([(3, 28), (37, 28), (36, 30), (4, 30)], STONE[2])
    for x in range(8, 36, 7):
        for y in (31, 32):
            c.dot(x, y, STONE[0])
            c.dot(x - 4, y + 2, STONE[0])
    c.outline()
    c.save(f"refinery_{team}.png")


def orc_refinery(team):
    """Orc: stakes and a hide roof leaning over the vein."""
    c = Canvas(40)
    for x, lean in ((6, 3), (31, -3)):
        c.poly([(x, 33), (x + 3, 33), (x + 3 + lean, 7), (x + 1 + lean, 7)], WOOD[1])
    c.poly([(3, 15), (12, 8), (28, 7), (37, 14), (30, 17), (20, 13), (9, 18)], HIDE[1])
    c.poly([(12, 8), (28, 7), (24, 10), (13, 11)], HIDE[2])
    c.poly([(28, 7), (37, 14), (30, 17), (26, 11)], HIDE[0])
    c.outline()
    c.crystal(13, 31, 7, 12, -2)
    c.crystal(27, 31, 7, 13, 2)
    c.crystal(20, 31, 9, 17)
    c.outline()
    for i, x in enumerate(range(3, 36, 5)):
        top = 27 + (i % 2) * 2
        c.poly([(x, 36), (x, top + 2), (x + 2, top), (x + 4, top + 2), (x + 4, 36)], WOOD[2 - i % 2])
        c.outline() if i == 6 else None
    flag(c, 29, 0, team)
    c.outline()
    c.save(f"orc_refinery_{team}.png")


if __name__ == "__main__":
    vein()
    for name in TEAMS:
        refinery(name)
        orc_refinery(name)
