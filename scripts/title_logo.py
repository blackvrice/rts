#!/usr/bin/env python3
"""Draws the name of the game for the first page of the lobby.

  py scripts/title_logo.py

Writes art/ui/title.png. The four syllables are strokes of our own on a grid of 40x40 dots: no font is used, so no
font license applies. The game shows a dot as 3 pixels at 1080p, like the land behind it.
"""
import math
import os

from sprite_sheet import CLEAR, Image, write_png
from unit_sheets import ART, OUTLINE, put

SIZE = 40            # dots of a syllable
GAP, SPACE = 4, 14   # between two syllables, between the two words
EDGE = 3             # around all of it, for the outline and the shadow

SHINE = (0xFF, 0xF6, 0xD0)
# From the top of a syllable to its foot.
METAL = ((0xFF, 0xE3, 0x8A), (0xF7, 0xC9, 0x4C), (0xEC, 0xAE, 0x3A), (0xDA, 0x92, 0x30), (0xBE, 0x74, 0x2A))
FOOT = (0x7E, 0x44, 0x1E)
SHADOW = (0x0A, 0x0C, 0x14)


def bar(x0, x1, y, thick=5, left=True, right=True):
    """A level stroke. Its free ends are cut like the point of a blade."""
    def inside(x, y_):
        d = y_ - y
        if not 0 <= d < thick:
            return False
        return x0 + (d if left else 0) <= x < x1 - (thick - 1 - d if right else 0)
    return inside


def post(x, y0, y1, thick=5, top=True, foot=True):
    """An upright stroke, cut in the same way."""
    def inside(x_, y):
        d = x_ - x
        if not 0 <= d < thick:
            return False
        return y0 + (d if top else 0) <= y < y1 - (thick - 1 - d if foot else 0)
    return inside


def leg(x0, y0, x1, y1, thick=5):
    """A slanted stroke from its upper to its lower end that widens on the way."""
    def inside(x, y):
        if not y0 <= y < y1:
            return False
        t = (y - y0) / (y1 - 1 - y0)
        middle = x0 + (x1 - x0) * t ** 1.25
        half = thick * (0.45 + 0.2 * t)
        return middle - half <= x + 0.5 < middle + half
    return inside


def ring(cx, cy, rx, ry, thick=5):
    def inside(x, y):
        u, v = x + 0.5 - cx, y + 0.5 - cy
        return math.hypot(u / rx, v / ry) <= 1 < math.hypot(u / (rx - thick), v / (ry - thick + 1))
    return inside


TOP = [bar(5, 35, 1), leg(20, 5, 8, 17), leg(20, 5, 32, 17), post(18, 15, 22, top=False, foot=False), bar(1, 39, 20)]
SYLLABLES = {
    "종": TOP + [ring(20, 33, 12, 7)],
    "족": TOP + [bar(8, 32, 28, right=False), post(27, 28, 40, top=False)],
    "전": [bar(1, 25, 3), leg(13, 7, 4, 23), leg(13, 7, 22, 23), bar(22, 32, 11, right=False), post(31, 0, 28),
          post(8, 25, 39, foot=False), bar(8, 38, 34, left=False)],
    "쟁": [bar(0, 21, 3), leg(11, 7, 3, 22), leg(11, 7, 19, 22), post(23, 2, 24), bar(28, 33, 10, left=False, right=False),
          post(33, 0, 26), ring(22, 33, 12, 7)],
}


def mask():
    """The dots of the letters, with the place of each in its syllable."""
    dots, x = {}, EDGE
    for word in ("종족", "전쟁"):
        for syllable in word:
            for v in range(SIZE):
                for u in range(SIZE):
                    if any(stroke(u, v) for stroke in SYLLABLES[syllable]):
                        dots[x + u, EDGE + v] = v
            x += SIZE + GAP
        x += SPACE - GAP
    return dots, x - SPACE + EDGE


def metal(x, y, v):
    # Every second dot of the last row of a band has the next color.
    level = v * len(METAL) / SIZE
    band = int(level)
    if level - band > 0.8 and (x + y) % 2 and band + 1 < len(METAL):
        band += 1
    return METAL[band]


def logo():
    dots, width = mask()
    out = Image(width, SIZE + 2 * EDGE + 2)
    around = [(u, v) for u in (-1, 0, 1) for v in (-1, 0, 1)]
    edge = {(x + u, y + v) for x, y in dots for u, v in around}
    for x, y in edge:
        for down in (1, 2):
            put(out, x, y + down, SHADOW + (255,))
    for x, y in edge:
        put(out, x, y, OUTLINE + (255,))
    for (x, y), v in dots.items():
        if (x, y - 1) not in dots:
            color = SHINE
        elif (x, y + 1) not in dots:
            color = FOOT
        else:
            color = metal(x, y, v)
        put(out, x, y, color + (255,))
    return out


if __name__ == "__main__":
    picture = logo()
    write_png(os.path.join(ART, "ui", "title.png"), picture)
    print(f"title {picture.width}x{picture.height}")
