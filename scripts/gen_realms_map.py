#!/usr/bin/env python3
"""Generates data/maps/realms.tmx, a map of all eight lands, and data/maps/template.tmx, an empty one to start from.

  py scripts/gen_realms_map.py

Both open in Tiled with the palettes of data/maps/tilesets (scripts/theme_sheets.py). Whatever blocks the way lies the
same for both players: the map turned by half a circle has the same walls, though of another land.
"""
import collections
import json
import math
import os
import random
from xml.sax.saxutils import quoteattr

TILE = 32
SIZE = 96
HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(HERE, "..", "data")
MAPS = os.path.join(DATA, "maps")

with open(os.path.join(DATA, "terrain.json"), encoding="utf-8") as source:
    TERRAIN = json.load(source)
THEMES = [theme["id"] for theme in TERRAIN["themes"]]
PROPS = {prop["id"]: prop for prop in TERRAIN["props"]}
BLOCK = 4                        # tiles of a theme in ground.png, along both sides
GROUND_COLUMNS = BLOCK * 4
FIRST_GROUND = 1
FIRST_COLLISION = FIRST_GROUND + GROUND_COLUMNS * BLOCK * ((len(THEMES) + 3) // 4)
FIRST_PROP = FIRST_COLLISION + 1
FIRST_HEIGHT = 10001                                    # far behind the props, so that more of them fit in

CENTERS = {"meadow": (18, 77), "ember": (77.5, 18.5), "snow": (19, 20), "sand": (76.5, 75.5), "glade": (27, 49),
           "grave": (68.5, 46.5), "rock": (49, 19), "swamp": (46.5, 76.5)}
LAKES = [(48, 48, 8.5, 4), (30, 15, 4.5, 3), (31, 42, 3, 2.5), (50, 30, 5, 2.5), (9, 37, 3.5, 2.5), (35, 66, 3.5, 2.5)]  # and their mirror images

# Cells that a hall and a pile cover, as in data/buildings.json and resources.json. Neither turns with the map, so places
# beside a hall are counted from the edges.
HALL_FOOT, PILE_FOOT = (8, 4), (4, 2)
GOLD_GAP = 7                     # cells a worker walks between the two


def beside(hall, side, spots, gap=GOLD_GAP):
    """Where piles go on one side of a hall. `side` points there. Each spot is (place in its row, row), the middle being
    place 0. Piles leave three cells between them, or four if the row has no middle one. The second row is six cells
    behind the first, whichever way they lie, so that nobody walks further than others."""
    axis = 0 if side[0] else 1
    lane = PILE_FOOT[1 - axis] + (4 if any(place % 1 for place, _ in spots) else 3)
    places = []
    for place, row in spots:
        away = HALL_FOOT[axis] // 2 + gap + PILE_FOOT[axis] // 2 + row * 6
        along = int(place * lane)
        places.append((hall[0] + side[0] * away - side[1] * along, hall[1] + side[1] * away + side[0] * along))
    return places


HOME_GOLD = [(place, row) for row in (0, 1) for place in (-1, 0, 1)]
PAIR = [(-0.5, 0), (0.5, 0)]
HALL = (24, 78)
GOLD = beside(HALL, (-1, 0), HOME_GOLD)
MANA = beside(HALL, (0, 1), PAIR)
EXTRA_GOLD = [(12, 14), (12, 19), (12, 24), (42, 18), (49, 18)]
EXTRA_MANA = [(18, 8), (50, 11)]


def turned(x, y):
    return SIZE - 1 - x, SIZE - 1 - y


def waves(seed):
    """A smooth bump map of about -1 to 1."""
    dice = random.Random(seed)
    parts = [(dice.uniform(0.05, 0.22), dice.uniform(0, math.tau), dice.uniform(0, math.tau)) for _ in range(6)]
    return lambda x, y: sum(math.sin((x * math.cos(turn) + y * math.sin(turn)) * pace + start)
                            for pace, turn, start in parts) / 3


def tiled_ground(cells, side):
    return [FIRST_GROUND + (cell // 4 * BLOCK + y % BLOCK) * GROUND_COLUMNS + cell % 4 * BLOCK + x % BLOCK
            for y in range(side) for x in range(side) for cell in (cells[y][x],)]


def rows_of(values, side):
    return ",\n".join(",".join(str(v) for v in values[y * side:(y + 1) * side]) for y in range(side))


def write_map(name, side, ground, water, things, props, about, script="scripts/gen_realms_map.py", players=2,
              levels=None):
    owners = ["player", "enemy"] + [f"p{i}" for i in range(3, players + 1)]
    purses = "\n".join(f'  <property name="{owner}{kind}" type="int" value="{amount}"/>'
                       for owner in owners for kind, amount in (("Gold", 500), ("Mana", 0)))
    numbers = iter(range(1, 100000))
    lines = []
    for kind, x, y, values in things:
        lines.append(f'  <object id="{next(numbers)}" class="{kind}" x="{x}" y="{y}">')
        lines.append("   <properties>")
        lines += [f'    <property name="{key}" value={quoteattr(value)}/>' for key, value in values.items()]
        lines += ["   </properties>", "   <point/>", "  </object>"]
    decor = []
    for kind, x, y, flipped in props:
        gid = FIRST_PROP + list(PROPS).index(kind) + (0x80000000 if flipped else 0)
        decor.append(f'  <object id="{next(numbers)}" gid="{gid}" x="{x}" y="{y}" '
                     f'width="{PROPS[kind]["w"]}" height="{PROPS[kind]["h"]}"/>')
    # `levels` says of high cells "high" and of ramps "ramp". Tiled numbers its tiles after all the props.
    height_set = height_layer = ""
    if levels:
        height_set = f'\n <tileset firstgid="{FIRST_HEIGHT}" source="tilesets/height.tsx"/>'
        tiles = [FIRST_HEIGHT + ("high", "ramp").index(levels[x, y]) if (x, y) in levels else 0
                 for y in range(side) for x in range(side)]
        height_layer = (f'\n <layer id="5" name="height" width="{side}" height="{side}" opacity="0.5">\n  <data encoding="csv">\n'
                        f'{rows_of(tiles, side)}\n</data>\n </layer>')
    text = f'''<?xml version="1.0" encoding="UTF-8"?>
<!-- {about}
     Written by {script}. The layers are explained in docs/04-MAP-FORMAT.md chapter 9. -->
<map version="1.10" tiledversion="1.10.2" orientation="orthogonal" renderorder="right-down" width="{side}" height="{side}" tilewidth="{TILE}" tileheight="{TILE}" infinite="0" nextlayerid="{6 if levels else 5}" nextobjectid="{next(numbers)}">
 <properties>
{purses}
 </properties>
 <tileset firstgid="{FIRST_GROUND}" source="tilesets/ground.tsx"/>
 <tileset firstgid="{FIRST_COLLISION}" source="tilesets/collision.tsx"/>
 <tileset firstgid="{FIRST_PROP}" source="tilesets/props.tsx"/>{height_set}
 <layer id="1" name="ground" width="{side}" height="{side}">
  <data encoding="csv">
{rows_of(tiled_ground(ground, side), side)}
</data>
 </layer>
 <layer id="2" name="collision" width="{side}" height="{side}" opacity="0.6">
  <data encoding="csv">
{rows_of([FIRST_COLLISION if (x, y) in water else 0 for y in range(side) for x in range(side)], side)}
</data>
 </layer>{height_layer}
 <objectgroup id="3" name="decor">
{chr(10).join(decor)}
 </objectgroup>
 <objectgroup id="4" name="objects">
{chr(10).join(lines)}
 </objectgroup>
</map>
'''
    with open(os.path.join(MAPS, name), "w", encoding="utf-8", newline="\n") as out:
        out.write(text)


def start_of(team, hall, gold, mana, workers=None):
    """What a player begins with, the workers (in cells) on the side of the gold unless they are given."""
    x, y = (c * TILE for c in hall)
    side = 1 if gold[0][0] > hall[0] else -1
    things = [("building", x, y, {"start_role": "main_building", "team": team})]
    places = [(int(a * TILE), int(b * TILE)) for a, b in workers] if workers else \
        [(x + side * (184 + i // 2 * 56), y + (i % 2 * 2 - 1) * 32) for i in range(4)]
    things += [("unit", a, b, {"start_role": "worker", "team": team}) for a, b in places]
    return things + [("resource", gx * TILE, gy * TILE, {"kind": "gold"}) for gx, gy in gold] + \
        [("resource", mx * TILE, my * TILE, {"kind": "mana"}) for mx, my in mana]


def cells_along(start, length):
    """The cells something covers, rounded as MapLoader.cpp cellsAlong does."""
    first, last = (start + TILE // 2) // TILE, (start + length + TILE // 2) // TILE
    return range(first, last) if last > first else range((start + length // 2) // TILE, (start + length // 2) // TILE + 1)


def feet(kind, x, y):
    """Cells that a solid prop at this place of the world blocks (MapLoader.cpp settleProps). `blocks` counts in 16."""
    wide, deep = (n * 16 for n in PROPS[kind]["blocks"])
    return {(i, j) for i in cells_along(x - wide // 2, wide) for j in cells_along(y - deep, deep)}


def realms():
    bump, side_bump = waves("lands"), waves("lands across")
    ground = [[min(range(len(THEMES)), key=lambda i: math.hypot(
        x + bump(x * 2, y * 2) * 3.5 - CENTERS[THEMES[i]][0], y + side_bump(x * 2, y * 2) * 3.5 - CENTERS[THEMES[i]][1]))
        for x in range(SIZE)] for y in range(SIZE)]

    shore = waves("lakes")
    half = {(x, y) for x in range(SIZE) for y in range(SIZE) for cx, cy, w, h in LAKES
            if math.hypot((x - cx) / w, (y - cy) / h) < 1 + shore(x * 2, y * 2) * 0.25}
    water = half | {turned(x, y) for x, y in half}

    def both(places):
        # Objects stand on corners of cells, so their mirror image is SIZE - x and not SIZE - 1 - x.
        return places + [(SIZE - x, SIZE - y) for x, y in places]

    gold, mana = both(GOLD + EXTRA_GOLD), both(MANA + EXTRA_MANA)
    halls = both([HALL])
    things = start_of("player", HALL, GOLD, MANA)
    things += start_of("enemy", halls[1], [(SIZE - x, SIZE - y) for x, y in GOLD], [(SIZE - x, SIZE - y) for x, y in MANA])
    things += [("resource", x * TILE, y * TILE, {"kind": kind}) for kind, half_places in
               (("gold", EXTRA_GOLD), ("mana", EXTRA_MANA)) for x, y in both(half_places)]

    dice = random.Random("props")
    solid, lying = collections.defaultdict(list), collections.defaultdict(list)
    for prop in PROPS.values():
        (solid if "blocks" in prop else lying)[prop["theme"]].append(prop["id"])
    trees = {"oak", "pine", "giant_mushroom", "blossom_tree", "swamp_tree", "dead_tree", "burnt_tree", "snowy_pine",
             "palm", "cactus", "spire"}

    def free(x, y, room):
        return (3 < x < SIZE - 3 and 5 < y < SIZE - 2 and
                all(math.hypot(x - hx, y - hy) > 12 for hx, hy in halls) and
                all(math.hypot(x - rx, y - ry) > 5 for rx, ry in gold + mana) and
                all((x + i, y + j) not in water for i in range(-room, room + 1) for j in range(-room, room + 1)))

    props, standing = [], []
    for _ in range(3000):
        x, y = dice.randrange(SIZE), dice.randrange(SIZE)
        if len(standing) >= 190 or not free(x, y, 2):
            continue
        # The mirror image stands at (SIZE - x, SIZE - y + depth): there the same cells are blocked.
        if any(abs(x - a) < 5 and abs(y - b) < 4 for a, b in standing):
            continue
        theme = THEMES[ground[y - 1][x]]
        other = THEMES[ground[SIZE - y][SIZE - x]]
        kinds = solid[theme]
        kind = dice.choice([k for k in kinds if k in trees] + kinds)
        shape = PROPS[kind]["blocks"]
        # Something of the same foot, or the two halves would not be as hard to cross.
        twins = [k for k in solid[other] if PROPS[k]["blocks"] == shape]
        if not twins:
            continue
        # The twin lies in the cells across. Its foot is as deep, but its place is the lower edge of that.
        px, py = x * TILE + (TILE // 2 if shape[0] % 4 in (2, 3) else 0), y * TILE
        qx, qy = SIZE * TILE - px, SIZE * TILE - py + shape[1] * 16
        twin = dice.choice(twins)
        if feet(twin, qx, qy) != {turned(*cell) for cell in feet(kind, px, py)}:
            continue
        at = (SIZE - x, SIZE - y + 1)
        if not free(*at, 2) or any(abs(at[0] - a) < 5 and abs(at[1] - b) < 4 for a, b in standing + [(x, y)]):
            continue
        props.append((kind, px, py, dice.random() < 0.5))
        props.append((twin, qx, qy, dice.random() < 0.5))
        standing += [(x, y), at]
    for _ in range(130):                                  # flowers and bones lie in small groups
        x, y = dice.randrange(4, SIZE - 4), dice.randrange(4, SIZE - 4)
        kinds = lying[THEMES[ground[y][x]]]
        kind = dice.choice(kinds) if kinds else None
        for _ in range(dice.choice((1, 2, 2, 3, 4))):
            a, b = x + dice.randrange(-2, 3), y + dice.randrange(-2, 3)
            if kind and THEMES[ground[b][a]] == PROPS[kind]["theme"] and \
                    all((a + i, b + j) not in water for i in range(-1, 2) for j in range(-1, 2)) and \
                    all(math.hypot(a - c, b - d) > 4 for c, d in gold + mana + halls):
                props.append((kind, a * TILE + dice.randrange(TILE), b * TILE + dice.randrange(TILE), dice.random() < 0.5))

    blocked = set(water)
    for kind, x, y, _ in props:
        if "blocks" in PROPS[kind]:
            blocked |= feet(kind, x, y)
    uneven = {cell for cell in blocked if turned(*cell) not in blocked}
    if uneven:
        raise SystemExit(f"{len(uneven)} blocked cells have no mirror image, such as {sorted(uneven)[:4]}")
    check_ways(blocked, [halls[1]] + gold + mana)
    write_map("realms.tmx", SIZE, ground, water, things, props, "Eight lands: a map with every kind of ground and prop.")
    print(f"realms.tmx: {len(water)} cells of liquid, {len(standing)} standing and {len(props) - len(standing)} lying props")


def check_ways(blocked, goals):
    """A unit three cells wide has to reach every goal from the first hall."""
    def open_to(x, y):
        return 1 <= x < SIZE - 1 and 1 <= y < SIZE - 1 and all(
            (x + i, y + j) not in blocked for i in (-1, 0, 1) for j in (-1, 0, 1))
    seen, line = {HALL}, collections.deque([HALL])
    while line:
        x, y = line.popleft()
        for step in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if step not in seen and open_to(*step):
                seen.add(step)
                line.append(step)
    lost = [goal for goal in goals if goal not in seen]
    if lost:
        raise SystemExit(f"no way to {lost}")


def template():
    side, home, away = 64, (20, 50), (44, 14)
    three = [(-1, 0), (0, 0), (1, 0)]
    things = start_of("player", home, beside(home, (-1, 0), three), beside(home, (0, 1), [(0, 0)], 4))
    things += start_of("enemy", away, beside(away, (1, 0), three), beside(away, (0, -1), [(0, 0)], 4))
    write_map("template.tmx", side, [[0] * side for _ in range(side)], set(), things,
              [("oak", 32 * TILE + TILE // 2, 32 * TILE, False)], "An empty meadow with a start for two players. Copy it to make a map.")


if __name__ == "__main__":
    realms()
    template()
