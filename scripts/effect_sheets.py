#!/usr/bin/env python3
"""Builds the strips of the effects from the sheets PixelLab's effect tool gave.

  py scripts/effect_sheets.py

Reads art/effects/*_raw.png, whose frames stand in rows, and writes one row of frames without the empty ones at the
end. The game doubles the dots. Magic comes in three colors.
"""
import os

from sprite_sheet import CLEAR, Image, read_png, write_png
from unit_sheets import ART

FOLDER = os.path.join(ART, "effects")

# Width and height of a frame, in dots.
FRAMES = {
    "flash": (48, 48), "hit": (48, 48), "hit_big": (88, 88),
    "blast": (96, 96), "blast_big": (96, 96),
    "dust": (56, 56), "dust_big": (101, 79), "gather": (36, 36),
    "heal": (56, 72), "descend": (72, 104),
    "fire_1": (32, 44), "fire_2": (32, 44), "fire_3": (32, 44),
    "remains": (28, 28),
}
MAGIC = (64, 80)
MAGIC_COLORS = ((0x1F, 0x4F, 0x7A), (0x2F, 0x9A, 0xC0), (0x6F, 0xE0, 0xE8), (0xE8, 0xFF, 0xFF))
MAGIC_OTHERS = {
    "magic_cyan": MAGIC_COLORS,
    "magic_violet": ((0x3B, 0x24, 0x6E), (0x74, 0x4F, 0xC4), (0xB5, 0x96, 0xF0), (0xF4, 0xEC, 0xFF)),
    "magic_gold": ((0x7A, 0x4A, 0x18), (0xD0, 0x8A, 0x2A), (0xFF, 0xD8, 0x6A), (0xFF, 0xFB, 0xE0)),
}


def frames_in(name, size):
    sheet = read_png(os.path.join(FOLDER, name + "_raw.png"))
    width, height = size
    if sheet.width % width or sheet.height % height:
        raise SystemExit(f"{name}: {sheet.width}x{sheet.height} does not hold frames of {width}x{height}")
    frames = [sheet.crop(x, y, width, height)
              for y in range(0, sheet.height, height) for x in range(0, sheet.width, width)]
    while not any(p[3] for p in frames[-1].pixels):
        frames.pop()
    return frames


def tinted(im, colors):
    """The four colors of the raw picture as four others. The outline is a dark shade of the first and goes with it."""
    def paint(p):
        if not p[3]:
            return CLEAR
        near = min(range(4), key=lambda i: sum((a - b) ** 2 for a, b in zip(p, MAGIC_COLORS[i])))
        if p[:3] == MAGIC_COLORS[near]:
            return colors[near] + (255,)
        share = sum(p[:3]) / sum(MAGIC_COLORS[near])
        return tuple(min(255, round(c * share)) for c in colors[near]) + (255,)
    return Image(im.width, im.height, [paint(p) for p in im.pixels])


def write(name, frames):
    width, height = frames[0].width, frames[0].height
    row = Image(width * len(frames), height,
                [p for y in range(height) for frame in frames for p in frame.pixels[y * width:(y + 1) * width]])
    write_png(os.path.join(FOLDER, name + ".png"), row)
    print(f"{name}: {len(frames)} frames of {frames[0].width}x{frames[0].height}")


def main():
    for name, size in FRAMES.items():
        write(name, frames_in(name, size))
    magic = frames_in("magic", MAGIC)
    for name, colors in MAGIC_OTHERS.items():
        write(name, [tinted(frame, colors) for frame in magic])


if __name__ == "__main__":
    main()
