#!/usr/bin/env python3
"""Draws the cliffs and ramps of every kind of land, and the Tiled palette to raise land with.

  py scripts/cliff_sheets.py

Writes art/terrain/cliff.png, art/themes/<land>_cliff.png and data/maps/tilesets/height.*. A sheet is SIDE dots wide and
repeats: FACE rows of the rock below high ground, GAP empty ones, then SIDE rows of a ramp. SceneRenderer_Terrain.cpp
cuts it into strips along the edge, so a slanting edge needs no picture of its own.
"""
import os
import random

from sprite_sheet import CLEAR, Image, write_png
from terrain_sheets import EARTH, GRASS, STONE, TUFT, doubled
from theme_sheets import CELL, COLORS, SIDE, THEMES, TILESETS, rgb, write_text
from unit_sheets import ART, put

FACE, GAP = 14, 2


def mixed(a, b, share):
    return tuple(round(x + (y - x) * share) for x, y in zip(a, b))


def face(sheet, dice, blades, earth, stone):
    """Three courses of rough blocks, darker towards the foot, with blades hanging over the top."""
    dark, middle, light = earth
    top = 0
    for course, height in enumerate((5, 5, 4)):
        x = start = dice.randrange(SIDE)
        while x < start + SIDE:
            width = min(dice.choice((5, 6, 7, 8, 9)), start + SIDE - x)
            if start + SIDE - x - width < 4:
                width = start + SIDE - x
            tone = mixed(dice.choice((light, light, stone[0], middle)), dark, course * 0.2)
            for i in range(width):
                for j in range(height):
                    color = tone
                    if i == width - 1 or j == height - 1:
                        color = dark
                    elif j == 0 and i < width - 2:
                        color = mixed(tone, stone[1], 0.55 - course * 0.15)
                    elif i == width - 2 or j == height - 2:
                        color = mixed(tone, dark, 0.4)
                    put(sheet, (x + i) % SIDE, top + j, color + (255,))
            x += width
        top += height
    for x in range(SIDE):
        for y in range(dice.choice((1, 1, 2, 2, 3))):
            put(sheet, x, y, blades + (255,))


def ramp(sheet, dice, ground, earth, stone):
    """Trodden earth with worn steps across, so that it does not look like a road on flat land."""
    base = mixed(ground, earth[2], 0.6)
    top = FACE + GAP
    for y in range(SIDE):
        for x in range(SIDE):
            put(sheet, x, top + y, base + (255,))
    for _ in range(90):
        x, y, tone = dice.randrange(SIDE), dice.randrange(SIDE), dice.choice((mixed(base, earth[1], 0.35), mixed(base, stone[1], 0.4)))
        for i in range(dice.choice((1, 2, 3))):
            put(sheet, (x + i) % SIDE, top + y, tone + (255,))
    for y in range(3, SIDE, 8):
        level = 0
        for x in range(SIDE):
            if x % 5 == 0:
                level = dice.choice((-1, 0, 0, 1)) if x < SIDE - 6 else 0
            if dice.random() < 0.8:
                put(sheet, x, top + (y + level) % SIDE, mixed(base, earth[1], 0.6) + (255,))
                put(sheet, x, top + (y + level - 1) % SIDE, mixed(base, stone[1], 0.45) + (255,))


def sheet_of(name, ground, blades, earth, stone):
    sheet, dice = Image(SIDE, FACE + GAP + SIDE), random.Random("cliff " + name)
    face(sheet, dice, blades, earth, stone)
    ramp(sheet, dice, ground, earth, stone)
    return doubled(sheet)


def palette():
    tile = CELL * 2
    picture = Image(tile * 2, tile)
    for y in range(tile):
        for x in range(tile):
            put(picture, x, y, (0xF2, 0xE6, 0xB8, 150) if (x + y) % 8 < 4 else CLEAR)
            put(picture, tile + x, y, (0xE0, 0x9A, 0x4A, 200) if y % 4 < 2 else CLEAR)
    write_png(os.path.join(TILESETS, "height.png"), picture)
    write_text(os.path.join(TILESETS, "height.tsx"),
               '<?xml version="1.0" encoding="UTF-8"?>\n<!-- Written by scripts/cliff_sheets.py. -->\n'
               f'<tileset version="1.10" tiledversion="1.10.2" name="height" tilewidth="{tile}" tileheight="{tile}" '
               f'tilecount="2" columns="2">\n <image source="height.png" width="{tile * 2}" height="{tile}"/>\n'
               ' <tile id="0" type="high"/>\n <tile id="1" type="ramp"/>\n</tileset>\n')


def main():
    write_png(os.path.join(ART, "terrain", "cliff.png"), sheet_of("meadow", GRASS, TUFT, EARTH, STONE))
    for name, colors in COLORS.items():
        ground, blades, _, *rock = map(rgb, colors[:8])
        write_png(os.path.join(THEMES, name + "_cliff.png"), sheet_of(name, ground, blades, rock[:3], rock[3:]))
    palette()


if __name__ == "__main__":
    main()
