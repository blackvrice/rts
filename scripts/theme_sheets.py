#!/usr/bin/env python3
"""Builds the pictures of the kinds of land and of the props, and the Tiled palettes to paint maps with them.

  py scripts/theme_sheets.py

Reads data/terrain.json, art/themes/*_raw.png and art/props/*_raw.png. Writes the pictures next to the raw ones, the
sizes of the props into terrain.json, and data/maps/tilesets/. The meadow is made by terrain_sheets.py.
"""
import collections
import json
import os
import random

from building_sheets import trimmed
from sprite_sheet import CLEAR, Image, oklab, read_png, write_png
from terrain_sheets import EARTH, FOAM, GRASS, STONE, TUFT, doubled
from unit_sheets import ART, OUTLINE, cluster, far, put, recolor, without_specks

THEMES = os.path.join(ART, "themes")
PROPS = os.path.join(ART, "props")
DATA = os.path.join(ART, "..", "data")
TILESETS = os.path.join(DATA, "maps", "tilesets")

SIDE = 64                        # dots of a ground, which repeats
CELL = 8                         # dots of a map cell
OWN_COLORS = 14

# Of a shore: grass, blades over the bank, foam, three of earth from dark to light, two of stone. The first is the
# plain color of the ground. The last three are the liquid: plain, light, dark. The ember has a picture for its lava.
COLORS = {
    "rock":  ("A09686", "857B6D", "C9DDE6", "3B3330", "655B52", "857B6D", "6E6A6B", "B4AC9E", "5F88A8", "79A0BC", "557C9C"),
    "glade": ("74B07E", "5F9A6E", "D9FFF2", "2F2B3A", "53465C", "7A6480", "5E6A78", "96A6AE", "3FB8B0", "7FE0D0", "35A6A2"),
    "swamp": ("8A8150", "6E7A3E", "A9B46A", "2B2618", "4C4128", "6A5A36", "56553C", "7E7B58", "5F7038", "78884A", "546432"),
    "grave": ("8E8A98", "726E7D", "B9A6D8", "2A2433", "4A4254", "655C70", "5C5866", "A29EAC", "54406E", "6E5790", "4A3862"),
    "ember": ("6B5550", "4F3D3B", "FFD267", "2A1A18", "3F2B29", "553D39", "46383A", "7C6862", None, None, None),
    "snow":  ("DDE6EC", "BFCDD9", "F6FCFF", "4A5A70", "7288A0", "9DB3C6", "8093A6", "C4D3DE", "86BCDD", "B4DCF0", "7AB0D4"),
    "sand":  ("DDBE82", "C2A067", "E9FBEA", "6A4526", "98693A", "BC8C52", "8E7352", "CDB083", "3DBDB4", "74DACE", "35ADA8"),
}

# Rows at the foot of a raw prop that go: soil or a lawn which would not belong to the ground it stands on.
FEET = {"cactus": 13, "palm": 6, "dead_tree": 4, "burnt_tree": 5, "giant_mushroom": 4, "blossom_tree": 5,
        "snowy_pine": 5, "bell_flower": 5}

BARE_STONE = ("cairn", "mourner")  # they came with a fringe of violet and green


def rgb(text):
    return tuple(int(text[i:i + 2], 16) for i in (0, 2, 4))


def swapped(im, table):
    return Image(im.width, im.height, [table[p[:3]] + (255,) if p[3] else CLEAR for p in im.pixels])


def shore(colors):
    meadow = read_png(os.path.join(ART, "terrain", "grass_block.png"))
    return swapped(meadow, dict(zip((GRASS, TUFT, FOAM) + EARTH + STONE, map(rgb, colors))))


def liquid(theme, colors):
    if colors[8] is None:
        return read_png(os.path.join(THEMES, theme + "_liquid_raw.png"))
    water = read_png(os.path.join(ART, "terrain", "water_raw.png"))
    plain = [c for c, _ in collections.Counter(p[:3] for p in water.pixels).most_common()]
    light, dark = sorted(plain[1:], key=lambda c: -oklab(c)[0])
    return swapped(water, dict(zip((plain[0], light, dark), map(rgb, colors[8:]))))


def ragged(seed):
    """How many dots an edge reaches into the next cell, along SIDE dots that repeat."""
    dice = random.Random(seed)
    depth, out = 2, []
    for _ in range(SIDE):
        if dice.random() < 0.6:
            depth = min(4, max(1, depth + dice.choice((-1, 1))))
        out.append(depth)
    out[-1] = min(4, max(1, (out[-2] + out[0]) // 2))
    return out


def edges(ground, wet, theme):
    """What a land shows on the cells of another next to it: at their top, bottom, left and right, then in their corners.

    Eight pictures of SIDE dots in a row. Every cell of them has the edge, and the game takes the one at its own place.
    The second row is the same for the liquid.
    """
    out = Image(SIDE * 8, SIDE * 2)
    rims = [ragged(f"{theme} {i}") for i in range(4)]
    for row, picture in enumerate((ground, wet)):
        plain = collections.Counter(p[:3] for p in picture.pixels).most_common(1)[0][0]
        dark = tuple(int(c * 0.86) for c in plain)
        for y in range(SIDE):
            for x in range(SIDE):
                cx, cy = x % CELL, y % CELL
                top, bottom, left, right = cy, CELL - 1 - cy, cx, CELL - 1 - cx
                deep = [(top, rims[0][x]), (bottom, rims[1][x]), (left, rims[2][y]), (right, rims[3][y])]
                deep += [(max(a, b) + (a > 1 and b > 1), 3) for a in (top, bottom) for b in (left, right)]
                for i, (inside, reach) in enumerate(deep):
                    if inside < reach:
                        p = picture.at(x, y)[:3] if inside < reach - 1 else dark
                        put(out, SIDE * i + x, SIDE * row + y, p + (255,))
    return out


def prop(name):
    raw = read_png(os.path.join(PROPS, name + "_raw.png"))
    im = trimmed(without_specks(Image(raw.width, raw.height, [p if p[3] >= 128 else CLEAR for p in raw.pixels])))
    if name in FEET:
        im = trimmed(Image(im.width, im.height - FEET[name], im.pixels[:im.width * (im.height - FEET[name])]))
    counts = collections.Counter(p[:3] for p in im.pixels if p[3])
    dark = {c for c in counts if oklab(c)[0] < 0.24}
    rest = {c: n for c, n in counts.items() if c not in dark}
    own = cluster(rest, OWN_COLORS)
    table = {c: OUTLINE for c in dark}
    table.update({c: min(own, key=lambda o: far(oklab(c), oklab(o))) for c in rest})
    if name in BARE_STONE:
        table = {c: o if o == OUTLINE else (sum(o) // 3,) * 3 for c, o in table.items()}
    out = recolor(im, table)
    if name != "lava_crack":                              # light on the ground has no outline
        rim = [(x, y) for x, y in out.opaque() if not all(
            0 <= x + i < out.width and 0 <= y + j < out.height and out.at(x + i, y + j)[3]
            for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1)))]
        for x, y in rim:
            put(out, x, y, OUTLINE + (255,))
    return out


def with_sizes(text, sizes):
    """terrain.json with the sizes of the props in it. Line by line, so that it keeps its form."""
    lines = []
    for line in text.split("\n"):
        body = line.strip().rstrip(",")
        if body.startswith('{"id"') and '"texture"' in body:
            entry = json.loads(body)
            entry["w"], entry["h"] = sizes[entry["id"]]
            line = "    " + json.dumps(entry, ensure_ascii=False) + ("," if line.endswith(",") else "")
        lines.append(line)
    return "\n".join(lines)


def write_text(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as out:
        out.write(text)


def palettes(doc, pictures):
    """What Tiled paints with: 8x8 tiles of every land, one tile for liquid, and the props as pictures of their own."""
    os.makedirs(TILESETS, exist_ok=True)
    tile, block = CELL * 2, SIDE * 2
    themes = doc["themes"]
    ground = Image(block * 4, block * ((len(themes) + 3) // 4))
    kinds = {}
    for i, theme in enumerate(themes):
        picture = read_png(os.path.join(DATA, "..", theme["ground"].removeprefix("../../")))
        left, top = i % 4 * block, i // 4 * block
        for y in range(block):
            for x in range(block):
                put(ground, left + x, top + y, picture.at(x % picture.width, y % picture.height))
        for y in range(block // tile):
            for x in range(block // tile):
                kinds[(top // tile + y) * (ground.width // tile) + left // tile + x] = theme["id"]
    write_png(os.path.join(TILESETS, "ground.png"), ground)
    rows = "".join(f' <tile id="{i}" type="{kinds[i]}"/>\n' for i in sorted(kinds))
    head = '<?xml version="1.0" encoding="UTF-8"?>\n<!-- Written by scripts/theme_sheets.py. -->\n'
    write_text(os.path.join(TILESETS, "ground.tsx"), head +
               f'<tileset version="1.10" tiledversion="1.10.2" name="ground" tilewidth="{tile}" tileheight="{tile}" '
               f'tilecount="{ground.width // tile * (ground.height // tile)}" columns="{ground.width // tile}">\n'
               f' <image source="ground.png" width="{ground.width}" height="{ground.height}"/>\n{rows}</tileset>\n')

    wet = Image(tile, tile, [(0x2C, 0x7F, 0xB8, 170) if (x + y) % 8 < 5 else (0x9A, 0xD8, 0xF0, 200)
                             for y in range(tile) for x in range(tile)])
    write_png(os.path.join(TILESETS, "collision.png"), wet)
    write_text(os.path.join(TILESETS, "collision.tsx"), head +
               f'<tileset version="1.10" tiledversion="1.10.2" name="collision" tilewidth="{tile}" tileheight="{tile}" '
               f'tilecount="1" columns="1">\n <image source="collision.png" width="{tile}" height="{tile}"/>\n</tileset>\n')

    os.makedirs(os.path.join(TILESETS, "props"), exist_ok=True)
    rows = ""
    for i, entry in enumerate(doc["props"]):
        big = doubled(pictures[entry["id"]])
        write_png(os.path.join(TILESETS, "props", entry["id"] + ".png"), big)
        rows += (f' <tile id="{i}" type="{entry["id"]}">\n'
                 f'  <image width="{big.width}" height="{big.height}" source="props/{entry["id"]}.png"/>\n </tile>\n')
    widest = max(p.width for p in pictures.values()) * 2
    tallest = max(p.height for p in pictures.values()) * 2
    # The place of a prop is the middle of its foot, which the game needs too.
    write_text(os.path.join(TILESETS, "props.tsx"), head +
               f'<tileset version="1.10" tiledversion="1.10.2" name="props" tilewidth="{widest}" tileheight="{tallest}" '
               f'tilecount="{len(doc["props"])}" columns="0" objectalignment="bottom">\n'
               f' <grid orientation="orthogonal" width="1" height="1"/>\n{rows}</tileset>\n')


def main():
    path = os.path.join(DATA, "terrain.json")
    with open(path, encoding="utf-8") as source:
        text = source.read()
    doc = json.loads(text)
    for theme, colors in COLORS.items():
        ground = read_png(os.path.join(THEMES, theme + "_ground_raw.png"))
        wet = liquid(theme, colors)
        for name, im in (("ground", ground), ("liquid", wet), ("edges", edges(ground, wet, theme))):
            write_png(os.path.join(THEMES, f"{theme}_{name}.png"), doubled(im))
        write_png(os.path.join(THEMES, f"{theme}_shore.png"), shore(colors))
    pictures = {entry["id"]: prop(entry["id"]) for entry in doc["props"]}
    for name, im in pictures.items():
        write_png(os.path.join(PROPS, name + ".png"), im)
    write_text(path, with_sizes(text, {name: (im.width * 2, im.height * 2) for name, im in pictures.items()}))
    palettes(doc, pictures)
    print(f"{len(COLORS)} lands, {len(pictures)} props")


if __name__ == "__main__":
    main()
