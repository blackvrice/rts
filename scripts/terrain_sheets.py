#!/usr/bin/env python3
"""Builds the ground, the water, the shore and the gold piles from the raw pictures PixelLab gave.

  py scripts/terrain_sheets.py

Reads art/terrain/*_raw.png and writes the game pictures next to them. The ground, the water and the shore are
written with doubled dots, since the renderer draws them in their own size. Gold is doubled by the game.
"""
import os

from building_sheets import trimmed
from sprite_sheet import CLEAR, Image, oklab, read_png, write_png
from unit_sheets import ART, OUTLINE, palette_map, put, recolor

FOLDER = os.path.join(ART, "terrain")
GOLD_STAGES = 6

GRASS = (0x9C, 0xB8, 0x50)       # the plain color of ground_raw.png, so the shore joins it without a seam
TUFT = (0x87, 0xA6, 0x4C)
FOAM = (0xC4, 0xEE, 0xE2)
EARTH = ((0x3F, 0x26, 0x22), (0x6A, 0x43, 0x35), (0x8E, 0x5E, 0x46))
STONE = ((0x6E, 0x68, 0x66), (0x94, 0x8C, 0x86))

TILE = 32                        # dots of one tile of the shore set
DEEP = 8                         # dots of the shore. A map cell is 8 dots, and only cells next to water have one.
BLOCK = TILE * 3

# Corners of the tiles of shore_raw.png whose border is straight, by the side on which the water is.
SIDES = {"top": (32, 64), "bottom": (96, 0), "left": (96, 64), "right": (32, 0)}


def doubled(im):
    return Image(im.width * 2, im.height * 2,
                 [im.at(x // 2, y // 2) for y in range(im.height * 2) for x in range(im.width * 2)])


def is_water(rgb):
    return rgb[2] > rgb[0] + 30


def is_foam(rgb):
    return is_water(rgb) and rgb[1] > 212


def shore_color(rgb):
    r, g, b = rgb
    light = oklab(rgb)[0]
    if is_foam(rgb):
        return FOAM + (255,)
    if is_water(rgb):
        return CLEAR
    if g > b + 40:
        return GRASS + (255,)
    if r > g + 15:
        return EARTH[0 if light < 0.33 else 1 if light < 0.44 else 2] + (255,)
    if g >= r - 6 and g > b + 8:                          # blades that hang over the bank
        return TUFT + (255,)
    return STONE[0 if light < 0.5 else 1] + (255,)


def strip(raw, side):
    """The shore along one side as rows of DEEP dots, from the water to the land."""
    left, top = SIDES[side]
    rows, wet = [], []
    for along in range(TILE):
        line = {
            "top": lambda d: raw.at(left + along, top + d),
            "bottom": lambda d: raw.at(left + along, top + TILE - 1 - d),
            "left": lambda d: raw.at(left + d, top + along),
            "right": lambda d: raw.at(left + TILE - 1 - d, top + along),
        }[side]
        dots = [line(d)[:3] for d in range(TILE)]
        first = max(d for d in range(TILE) if is_foam(dots[d]) or is_water(dots[d]))     # the last wet dot
        bank = [c for c in dots[first + 1:] if not c[1] > c[2] + 40][:12]
        wet.append(first)
        # The bank wavers by a dot or two, and never fills the cell: grass has to close it.
        wide = min(DEEP - 2, max(4, round(len(bank) * 0.6)))
        bank = [bank[i * len(bank) // wide] for i in range(wide)] if bank else []
        row = [FOAM + (255,)] + [shore_color(c) for c in bank]
        rows.append(row)
    middle = sorted(wet)[TILE // 2]
    return [([CLEAR] * (first > middle) + row + [GRASS + (255,)] * DEEP)[:DEEP] for first, row in zip(wet, rows)]


def grass_block(raw):
    """3x3 tiles of grass with the shore around it. The game cuts the cells next to water from its rim.

    To the right of it are 2x2 tiles with one piece of bank in each corner, for grass that touches water only there.
    """
    sides = {side: strip(raw, side) for side in SIDES}
    out = Image(BLOCK + TILE * 2, BLOCK)
    for i in range(BLOCK * BLOCK):
        put(out, i % BLOCK, i // BLOCK, GRASS + (255,))
    for y in range(TILE * 2):
        for x in range(TILE * 2):
            across, down = min(x, TILE * 2 - 1 - x), min(y, TILE * 2 - 1 - y)
            far = (across * across + down * down) ** 0.5
            if far < DEEP - 2.5:                          # a quarter of a circle joins the banks of both sides
                side = sides["top" if y < TILE else "bottom"]
                p = FOAM + (255,) if across + down == 0 else side[x % TILE][max(1, min(4, round(far)))]
                put(out, BLOCK + x, y, p if p[3] and p != FOAM + (255,) or not across + down else EARTH[0] + (255,))
    for y in range(BLOCK):
        for x in range(BLOCK):
            across, down = min(x, BLOCK - 1 - x), min(y, BLOCK - 1 - y)
            if min(across, down) >= DEEP:
                continue
            if across < down:
                p = sides["left" if x < DEEP else "right"][y % TILE][across]
            else:
                p = sides["top" if y < DEEP else "bottom"][x % TILE][down]
            if across + down < 4 or across + down == 4 and across and down:    # round corners
                p = CLEAR if across + down < 3 else FOAM + (255,) if across + down == 3 else EARTH[0] + (255,)
            put(out, x, y, p)
    return out


def gold(stage):
    raw = read_png(os.path.join(FOLDER, f"gold_{stage}_raw.png"))
    im = trimmed(Image(raw.width, raw.height, [p if p[3] >= 128 else CLEAR for p in raw.pixels]))
    im = recolor(im, palette_map("gold", [im]))
    rim = [(x, y) for x, y in im.opaque() if not all(
        0 <= x + i < im.width and 0 <= y + j < im.height and im.at(x + i, y + j)[3]
        for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1)))]
    for x, y in rim:                                      # some came with an outline of light brown
        put(im, x, y, OUTLINE + (255,))
    return im


def main():
    for name in ("ground", "water"):
        write_png(os.path.join(FOLDER, name + ".png"), doubled(read_png(os.path.join(FOLDER, name + "_raw.png"))))
    write_png(os.path.join(FOLDER, "grass_block.png"),
              doubled(grass_block(read_png(os.path.join(FOLDER, "shore_raw.png")))))
    for stage in range(1, GOLD_STAGES + 1):
        im = gold(stage)
        write_png(os.path.join(FOLDER, f"gold_{stage}.png"), im)
        print(f"gold {stage}: {im.width}x{im.height}")


if __name__ == "__main__":
    main()
