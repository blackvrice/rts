#!/usr/bin/env python3
"""Makes the moving parts of the land behind the lobby (art/ui/lobby.png).

  py scripts/lobby_motion.py

Fire, smoke and flags come from art/ui/lobby_forge_raw.png and lobby_flags_raw.png: rows of frames that PixelLab
made from a piece of the land. Only the places named below are taken from them, the rest of a frame stays as it is
in the land. The light in the tree, the fireflies and the water are drawn here with the colors of the land.

Each result is a row of frames with nothing but the dots that differ from the land. The game lays it over the land at
the place that data/animations.json gives as its anchor.
"""
import math
import os

from sprite_sheet import Image, Snapper, read_png, write_png
from unit_sheets import ART

UI = os.path.join(ART, "ui")


def rgb(text):
    return tuple(int(text[i:i + 2], 16) for i in (0, 2, 4)) + (255,)


def inside(points, x, y):
    """Is the middle of the dot in this polygon?"""
    x, y, result = x + 0.5, y + 0.5, False
    for (ax, ay), (bx, by) in zip(points, points[1:] + points[:1]):
        if (ay > y) != (by > y) and x < ax + (y - ay) * (bx - ax) / (by - ay):
            result = not result
    return result


def area(polygons, box):
    x0, y0, w, h = box
    return {(x, y) for y in range(y0, y0 + h) for x in range(x0, x0 + w) if any(inside(p, x, y) for p in polygons)}


def row(land, box, frames):
    """frames: for each one the dots that differ, by their place in the land."""
    x0, y0, w, h = box
    out = Image(w * len(frames), h)
    for i, dots in enumerate(frames):
        for (x, y), color in dots.items():
            if color != land.at(x, y):
                out.pixels[(y - y0) * out.width + i * w + x - x0] = color
    return out


# --- What PixelLab moved -------------------------------------------------------------------------------------------
FORGE = (396, 104, 192, 192)
# The gate, the fire on the wall with its smoke, the smoke of the tower and of the chimney.
FIRE = [[(464, 266), (464, 245), (469, 237), (478, 232), (490, 232), (498, 238), (501, 246), (501, 266)],
        [(462, 199), (462, 180), (478, 140), (520, 134), (516, 170), (506, 199)],
        [(414, 177), (412, 150), (430, 116), (476, 110), (476, 134), (444, 158), (434, 177)],
        [(532, 209), (532, 192), (546, 184), (554, 188), (546, 209)]]
FLAGS = (108, 112, 144, 96)
CLOTH = [[(194, 118), (212, 118), (212, 131), (194, 131)], [(158, 152), (173, 152), (173, 164), (158, 164)],
         [(220, 165), (234, 165), (234, 177), (220, 177)], [(130, 182), (143, 182), (143, 194), (130, 194)]]


def painted(land, name, box, polygons):
    sheet = read_png(os.path.join(UI, f"lobby_{name}_raw.png"))
    x0, y0, w, _ = box
    places = area(polygons, box)
    # What it paints in colors of its own comes back to those of the land.
    snapper = Snapper([(c, c) for c in sorted({p[:3] for p in land.pixels})])
    frames = []
    for i in range(sheet.width // w):
        frames.append({(x, y): snapper.nearest(sheet.at(i * w + x - x0, y - y0)[:3])[1] + (255,) for x, y in places})
    return row(land, box, frames)


# --- The tree ------------------------------------------------------------------------------------------------------
TREE = (0, 0, 236, 330)
LIGHT = [rgb(c) for c in ("3D642B", "468D36", "74C648", "D7F398")]
TREE_FRAMES = 32


def fireflies(frame):
    """Dots that wander on closed ways of their own and glow for a part of the time."""
    dots = {}
    for i in range(22):
        t = 2 * math.pi * frame / TREE_FRAMES
        a = i * 2.399963  # the golden angle spreads them evenly
        r = math.sqrt((i + 0.5) / 22)
        x = 120 + 100 * r * math.cos(a) + 5 * math.sin(t + i) + 2 * math.sin(2 * t + 3 * i)
        y = 215 + 95 * r * math.sin(a) + 7 * math.cos(t + 2 * i)
        glow = math.sin(t * (1 + i % 2) + 1.7 * i)
        if glow > -0.1:
            at = int(x), int(y)
            dots[at] = LIGHT[3] if glow > 0.35 else LIGHT[2]
            if glow > 0.6:
                for u, v in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    dots.setdefault((at[0] + u, at[1] + v), LIGHT[1])
    return dots


def tree(land):
    x0, y0, w, h = TREE
    glowing = [(x, y, LIGHT.index(land.at(x, y))) for y in range(y0, y0 + h) for x in range(x0, x0 + w)
               if land.at(x, y) in LIGHT]
    frames = []
    for i in range(TREE_FRAMES):
        dots = {}
        for x, y, level in glowing:
            # A wave of light climbs from the roots. Its edges are bent, or it would be a bar.
            wave = math.sin(2 * math.pi * (i / TREE_FRAMES + (y + 9 * math.sin(x / 17)) / 165))
            if wave > 0.6 and level in (0, 1):
                dots[x, y] = LIGHT[level + 1]
            elif wave < -0.6 and level in (1, 2):
                dots[x, y] = LIGHT[level - 1]
        dots.update({at: c for at, c in fireflies(i).items() if x0 <= at[0] < x0 + w and y0 <= at[1] < y0 + h})
        frames.append(dots)
    return row(land, TREE, frames)


# --- The river -----------------------------------------------------------------------------------------------------
RIVER = (212, 286, 150, 74)
WATER = [[(300, 288), (322, 288), (350, 292), (340, 301), (317, 309), (318, 312), (350, 319), (358, 320), (340, 334),
          (330, 333), (319, 342), (315, 345), (318, 348), (338, 351), (342, 354), (354, 358), (354, 360), (220, 360),
          (214, 352), (234, 346), (236, 341), (254, 339), (276, 333), (276, 331), (308, 325), (313, 323), (308, 321),
          (302, 317), (286, 312), (276, 303), (314, 298), (315, 295)]]
RIVER_FRAMES = 16


def river(land):
    water = area(WATER, RIVER)
    frames = []
    for i in range(RIVER_FRAMES):
        dots = {}
        for x, y in water:
            # Each line of the water swings by itself, wider the nearer it is.
            swing = 1.2 + (y - 286) / 40
            by = round(swing * math.sin(2 * math.pi * (i / RIVER_FRAMES + y * 0.29)))
            if (x + by, y) in water:
                dots[x, y] = land.at(x + by, y)
        frames.append(dots)
    return row(land, RIVER, frames)


def parts(land):
    return {"fire": painted(land, "forge", FORGE, FIRE), "flags": painted(land, "flags", FLAGS, CLOTH),
            "tree": tree(land), "river": river(land)}


if __name__ == "__main__":
    for part, sheet in parts(read_png(os.path.join(UI, "lobby.png"))).items():
        write_png(os.path.join(UI, f"lobby_{part}.png"), sheet)
        print(f"{part} {sheet.width}x{sheet.height}")
