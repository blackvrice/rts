#!/usr/bin/env python3
"""Makes the icon of the game, for its window and for RTS.exe.

  py scripts/game_icon.py

Writes art/ui/game.ico from pictures of the HUD. Every size keeps whole dots: the large ones show the emblem, the
small ones the helmet, as the swords of the emblem would be lost there.
"""
import os
import struct

from sprite_sheet import Image, read_png
from unit_sheets import ART

UI = os.path.join(ART, "ui")
SIZES = (16, 20, 24, 32, 40, 48, 96, 256)


def enlarged(image, by, size):
    """The picture this many times larger, in the middle of a square."""
    out = Image(size, size)
    left, top = (size - image.width * by) // 2, (size - image.height * by) // 2
    for y in range(image.height * by):
        for x in range(image.width * by):
            out.pixels[(top + y) * size + left + x] = image.at(x // by, y // by)
    return out


def pictures():
    drawn = read_png(os.path.join(UI, "emblem.png"))  # its dots are doubled
    emblem = Image(48, 48, [drawn.at(x * 2, y * 2) for y in range(48) for x in range(48)])
    army = read_png(os.path.join(UI, "army.png"))
    helmet = army.crop(4, 2, 16, 20)
    bare = army.crop(4, 6, 16, 16)  # without the spike, to fill 16 dots
    made = {16: (bare, 1), 20: (helmet, 1), 24: (helmet, 1), 32: (bare, 2), 40: (helmet, 2),
            48: (emblem, 1), 96: (emblem, 2), 256: (emblem, 5)}
    return [enlarged(*made[size], size) for size in SIZES]


def bitmap(image):
    """How an icon file holds a picture: from the lowest row up, then a mask of the clear dots."""
    size = image.width
    rows = [image.pixels[y * size:(y + 1) * size] for y in reversed(range(size))]
    colors = b"".join(bytes((b, g, r, a)) for row in rows for r, g, b, a in row)
    stride = (size + 31) // 32 * 4
    mask = b"".join(int("".join("0" if p[3] else "1" for p in row).ljust(stride * 8, "0"), 2).to_bytes(stride, "big")
                    for row in rows)
    return struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(colors) + len(mask), 0, 0, 0, 0) + colors + mask


def icon():
    images = [bitmap(image) for image in pictures()]
    at, head = 6 + 16 * len(images), struct.pack("<HHH", 0, 1, len(images))
    for size, data in zip(SIZES, images):
        head += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(data), at)
        at += len(data)
    return head + b"".join(images)


if __name__ == "__main__":
    data = icon()
    with open(os.path.join(UI, "game.ico"), "wb") as f:
        f.write(data)
    print(f"game.ico {len(data)} bytes, sizes {', '.join(map(str, SIZES))}")
