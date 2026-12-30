#!/usr/bin/env python3
"""Builds the pictures of the HUD from the raw pictures PixelLab gave.

  py scripts/ui_sheets.py

Reads art/ui/*_raw.png and writes the game pictures next to them. Frames, cursors and the emblem are written with
doubled dots, as large as they are on the screen. Icons keep their 24 dots, the size of a command icon at 1080p.
"""
import os

from building_sheets import trimmed
from sprite_sheet import CLEAR, Image, oklab, read_png, write_png
from terrain_sheets import doubled
from unit_sheets import ART, OUTLINE, copy, put

FOLDER = os.path.join(ART, "ui")
FRAMES = ("panel", "cursor", "emblem")       # every other raw picture is an icon

STONE = (0x26, 0x30, 0x38)                   # dark, so that the light text of the HUD reads well on it
SHADE = (0x1A, 0x22, 0x29)
BRONZE = (0xAE, 0x7D, 0x35)
FACE = ((0x3C, 0x49, 0x55), (0x2C, 0x36, 0x3F))              # of a button: as it is, held down
SHINE = ((0x7C, 0x8A, 0x96), (0x1F, 0x27, 0x2E))             # its upper edge
GREEN = (0x8C, 0xE0, 0x6A)
GOLD = (0xF0, 0xB8, 0x30)

CORNER = 10  # dots; HudWidgets.cpp has them as kPanelCorner
MIDDLE = 32  # dots of the piece that repeats
BUTTON = 24  # dots of a button; kButtonCorner is 4 of them


def panel(raw):
    """One corner of the raw frame on all four sides, and a middle without its cracks."""
    raw = trimmed(raw)
    size = 2 * CORNER + MIDDLE
    out = Image(size, size)
    for y in range(size):
        for x in range(size):
            u, v = (min(i, size - 1 - i) for i in (x, y))
            p = raw.at(u, v)
            if min(u, v) > 4:                # inside the rim
                p = (SHADE if min(u, v) == 5 else STONE) + (255,)
            elif sum(p[:3]) < 40:
                p = OUTLINE + (255,) if p[3] else CLEAR
            put(out, x, y, p)
    return out


def button(held):
    out = Image(BUTTON, BUTTON)
    last = BUTTON - 1
    for y in range(BUTTON):
        for x in range(BUTTON):
            side = min(x, last - x)
            if side == 0 and y in (0, last):
                color = None                 # round corners
            elif side == 0 or y in (0, last):
                color = OUTLINE
            elif y == 1:
                color = SHINE[held]
            elif y == last - 1:
                color = BRONZE
            else:
                color = SHADE if side == 1 else FACE[held]
            put(out, x, y, color + (255,) if color else CLEAR)
    return out


def tinted(im, color):
    """The light dots in another color, as bright as they were."""
    out = copy(im)
    for x, y in im.opaque():
        light = oklab(im.at(x, y)[:3])[0]
        if light > 0.4:
            put(out, x, y, tuple(round(c * min(1, light)) for c in color) + (255,))
    return out


def with_corners(im):
    """The brackets of a selection frame at the lower right of the arrow."""
    out = Image(20, 20)
    for x, y in im.opaque():
        put(out, x, y, im.at(x, y))
    for i in range(4):
        for x, y in ((19 - i, 19), (19, 19 - i)):
            put(out, x, y, GOLD + (255,))
        for x, y in ((18 - i, 18), (18, 18 - i)):
            if not out.at(x, y)[3]:
                put(out, x, y, OUTLINE + (255,))
    return out


def mirrored(im):
    return Image(im.width, im.height, [im.at(im.width - 1 - x, y) for y in range(im.height) for x in range(im.width)])


def load(name):
    raw = read_png(os.path.join(FOLDER, name + "_raw.png"))
    return Image(raw.width, raw.height, [p if p[3] >= 128 else CLEAR for p in raw.pixels])


def main():
    arrow = trimmed(load("cursor"))
    big = {
        "panel": panel(load("panel")),
        "button": button(False),
        "button_held": button(True),
        "emblem": trimmed(load("emblem")),
        "cursor_default": arrow,
        "cursor_move": tinted(arrow, GREEN),
        "cursor_drag": with_corners(arrow),
        "cursor_attack": trimmed(mirrored(load("attack"))),
    }
    for name, im in big.items():
        im = doubled(im)
        write_png(os.path.join(FOLDER, name + ".png"), im)
        print(f"{name:16} {im.width}x{im.height}")
    for file in sorted(os.listdir(FOLDER)):
        name = file.removesuffix("_raw.png")
        if name != file and name not in FRAMES:
            write_png(os.path.join(FOLDER, name + ".png"), load(name))
            print(name)


if __name__ == "__main__":
    main()
