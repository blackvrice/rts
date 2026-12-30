#!/usr/bin/env python3
"""Generates data/maps/pinwheel.tmx, a map for four players.

  py scripts/gen_pinwheel_map.py [picture.png]

Everything is drawn for the top left corner and turned by a quarter circle three times, so all four places are the same:
a main base behind a moat with one narrow way out, a second base before it, a third one along the edge, and a small one at
the plateau in the middle. The script writes nothing if the turned map is not the same or a way is too narrow.
With a path it also saves a picture of the whole map.
"""
import collections
import math
import random
import struct
import sys
import zlib

from gen_realms_map import PROPS, THEMES, TILE, start_of, waves, write_map

SIZE = 256
TEAMS = {"top left": "p3", "top right": "enemy", "bottom right": "p4", "bottom left": "player"}
CORNERS = list(TEAMS)                                     # clockwise, as the turns go

# Places of the top left corner, on corners of cells.
HALL = (36, 36)
GOLD = [(18, 28), (18, 36), (18, 44), (12, 28), (12, 36), (12, 44)]
MANA = [(32, 18), (40, 18)]
# Where a hall fits, and what lies around it.
SECOND = ((32, 102), [(12, 90), (12, 98), (12, 106), (12, 114)], [(28, 120)])
THIRD = ((98, 30), [(88, 10), (96, 10), (104, 10)], [(112, 24)])
OUTPOST = ((112, 88), [(106, 74), (114, 74)], [(124, 78)])

# Water as boxes (left, top, right, bottom; the last two outside) and as ovals.
MOATS = [(72, -9, 80, 78), (-9, 70, 44, 78), (56, 68, 80, 79),        # around the main base, with the way out to the south
         (61, 72, 71, 95)]                                             # the north side of the mouth of the second base
LAKES = [(89, 98, 8, 10)]
# Woods as (left, top, blocks across, blocks down). A block is 3 by 3 cells, so it can be turned.
WOODS = [(0, 130, 16, 2), (48, 127, 4, 2), (57, 118, 3, 3),            # south of the second base
         (100, 47, 6, 2),                                              # the narrow side of the third base
         (103, 65, 8, 2)]                                              # behind the outpost
# Pairs of 4 by 2 props, a block of 4 by 4, by their top left cell.
ROCKS = [(110, 110), (84, 66)]
MAIN_GAP = 12                                                          # cells across the narrowest way


def turn(x, y, times, side=SIZE):
    """A corner of cells after quarter turns clockwise. With side = SIZE - 1 it is a cell."""
    for _ in range(times):
        x, y = side - y, x
    return x, y


def turned_back(x, y):
    """The four cells that lie on each other, as seen from the top left corner."""
    return [turn(x, y, times, SIZE - 1) for times in range(4)]


def foot(kind, x, y):
    """Cells that a solid prop at this place of the world blocks, rounded as MapLoader.cpp cellsAlong does."""
    wide, deep = PROPS[kind]["blocks"]
    left, top = (x - wide * TILE // 2 + TILE // 2) // TILE, (y - deep * TILE + TILE // 2) // TILE
    return {(left + i, top + j) for i in range(wide) for j in range(deep)}


def draw_water():
    shore = waves("pinwheel shore")

    def wet(x, y):
        # The banks move by two cells or so; check() sees to it that the ways stay wide enough.
        wave = shore(x, y) * 1.5 + shore(x * 3, y * 3) * 1.1
        for left, top, right, bottom in MOATS:
            # The distance to a box that is smaller by the rounding of its corners.
            round_by = 3
            across = max(left + round_by - x - 0.5, x + 0.5 - right + round_by, 0)
            along = max(top + round_by - y - 0.5, y + 0.5 - bottom + round_by, 0)
            if math.hypot(across, along) < round_by + wave:
                return True
        return any(math.hypot((x + 0.5 - cx) / w, (y + 0.5 - cy) / h) < 1 + shore(x, y) * 0.22 for cx, cy, w, h in LAKES)

    water = {(x, y) for x in range(SIZE) for y in range(SIZE) if wet(x, y)}
    return {turn(x, y, times, SIZE - 1) for x, y in water for times in range(4)}


def draw_ground():
    """Meadow at home, fairy woods along the edges, bare rock in the middle, one like the other in every corner."""
    bump = waves("pinwheel lands")
    meadow, glade, rock = (THEMES.index(name) for name in ("meadow", "glade", "rock"))

    def land(x, y):
        cell = min(turned_back(x, y), key=lambda c: (math.hypot(c[0] - 36, c[1] - 60), c))
        wave = bump(*cell) * 7
        if math.hypot(x + 0.5 - SIZE / 2, y + 0.5 - SIZE / 2) < 62 + wave:
            return rock
        at_home = any(cx < 76 and cy < 74 for cx, cy in turned_back(x, y))
        return glade if not at_home and any(math.hypot(cx - 98, cy - 24) < 34 + wave for cx, cy in turned_back(x, y)) else meadow

    return [[land(x, y) for x in range(SIZE)] for y in range(SIZE)]


def main():
    ground, water = draw_ground(), draw_water()
    things, resources, halls, bases = [], [], [], []
    starts = {}
    for times, corner in enumerate(CORNERS):
        def all_of(places, times=times):
            return [turn(x, y, times) for x, y in places]
        hall, gold, mana = turn(*HALL, times), all_of(GOLD), all_of(MANA)
        halls.append(hall)
        workers = [turn(HALL[0] - x, HALL[1] + y, times) for x, y in ((7.5, -2), (7.5, 2), (11, -2), (11, 2))]
        starts[TEAMS[corner]] = start_of(TEAMS[corner], hall, gold, mana, workers)
        resources += gold + mana
        for name, (site, gold, mana) in (("second", SECOND), ("third", THIRD), ("outpost", OUTPOST)):
            bases.append((name, turn(*site, times)))
            gold, mana = all_of(gold), all_of(mana)
            resources += gold + mana
            things += [("resource", x * TILE, y * TILE, {"kind": "gold"}) for x, y in gold]
            things += [("resource", x * TILE, y * TILE, {"kind": "mana"}) for x, y in mana]
    # The order of the players, not of the corners.
    things = [thing for team in ("player", "enemy", "p3", "p4") for thing in starts[team]] + things

    dice = random.Random("pinwheel props")
    trees = {"meadow": ["oak", "pine", "oak", "pine", "bush"], "glade": ["giant_mushroom", "blossom_tree", "bell_flower"],
             "rock": ["pine", "pine", "cairn"]}          # rock has no tree of its own
    stones = {"meadow": ["boulder"], "glade": ["spiral_stone"], "rock": ["boulder", "mine_cart"]}
    props = []

    def theme_at(x, y):
        return THEMES[ground[min(max(y, 0), SIZE - 1)][min(max(x, 0), SIZE - 1)]]

    def stand(kind, x, y):
        """A solid prop whose foot has its top left cell here, moved a little within what the loader rounds away."""
        wide, deep = PROPS[kind]["blocks"]
        props.append((kind, x * TILE + wide * TILE // 2 + dice.randrange(-6, 7), (y + deep) * TILE + dice.randrange(-6, 7),
                      dice.random() < 0.5))

    solid = set()
    for times in range(4):
        for left, top, across, down in WOODS:
            for i in range(across):
                for j in range(down):
                    cells = [turn(left + i * 3 + a, top + j * 3 + b, times, SIZE - 1) for a in range(3) for b in range(3)]
                    x, y = min(cells)
                    for row in range(3):
                        stand(dice.choice(trees[theme_at(x + 1, y + row)]), x, y + row)
                    solid |= set(cells)
        for left, top in ROCKS:
            cells = [turn(left + a, top + b, times, SIZE - 1) for a in range(4) for b in range(4)]
            x, y = min(cells)
            for row in (0, 2):
                stand(dice.choice(stones[theme_at(x + 1, y + row)]), x, y + row)
            solid |= set(cells)
    if solid & water:
        raise SystemExit(f"props stand in the water, such as at {sorted(solid & water)[:4]}")

    # Flowers and rubble change nothing, so they lie anywhere.
    lying = {"meadow": ["flowers"], "glade": ["ferns", "glow_mushrooms"], "rock": ["rubble"]}
    for _ in range(190):
        x, y = dice.randrange(4, SIZE - 4), dice.randrange(4, SIZE - 4)
        kind = dice.choice(lying[theme_at(x, y)])
        for _ in range(dice.choice((1, 1, 2, 3))):
            a, b = x + dice.randrange(-4, 5), y + dice.randrange(-3, 4)
            if theme_at(a, b) == PROPS[kind]["theme"] and \
                    all((a + i, b + j) not in water | solid for i in range(-2, 3) for j in range(-2, 3)) and \
                    all(math.hypot(a - c, b - d) > 5 for c, d in resources + halls):
                props.append((kind, a * TILE + dice.randrange(TILE), b * TILE + dice.randrange(TILE), dice.random() < 0.5))

    blocked = set(water)
    for kind, x, y, _ in props:
        if "blocks" in PROPS[kind]:
            blocked |= foot(kind, x, y)
    if blocked != water | solid:
        raise SystemExit("the feet of the props are not where they were meant to be")
    check(blocked, resources, halls, bases)
    write_map("pinwheel.tmx", SIZE, ground, water, things, props, "Pinwheel plateau: four players, each corner the last one turned.",
              "scripts/gen_pinwheel_map.py", players=4)
    print(f"pinwheel.tmx: {len(water)} cells of water, {len(solid)} under {len(props)} props, {len(resources)} resources")
    if len(sys.argv) > 1:
        picture(sys.argv[1], ground, water, solid, resources, halls)


def room(blocked, resources):
    """For every cell the distance to the nearest thing in the way, in cells (straight or diagonal steps count the same)."""
    taken = blocked | {(x + i, y + j) for x, y in resources for i in (-1, 0) for j in (-1, 0)}
    taken |= {(x, y) for x in range(-1, SIZE + 1) for y in (-1, SIZE)} | {(x, y) for y in range(-1, SIZE + 1) for x in (-1, SIZE)}
    space, line = {cell: 0 for cell in taken}, collections.deque(sorted(taken))
    while line:
        x, y = line.popleft()
        for i in (-1, 0, 1):
            for j in (-1, 0, 1):
                cell = x + i, y + j
                if cell not in space and 0 <= cell[0] < SIZE and 0 <= cell[1] < SIZE:
                    space[cell] = space[x, y] + 1
                    line.append(cell)
    return space


def steps(space, start, wide):
    """How far every cell is that something with this much room around it can walk to."""
    far, line = {start: 0}, collections.deque([start])
    while line:
        x, y = line.popleft()
        for cell in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if cell not in far and space.get(cell, 0) > wide:
                far[cell] = far[x, y] + 1
                line.append(cell)
    return far


def check(blocked, resources, halls, bases):
    for x, y in blocked:
        if not all(cell in blocked for cell in turned_back(x, y)):
            raise SystemExit(f"cell {x}, {y} is not blocked in every corner")
    space = room(blocked, resources)
    for x, y in resources + [site for _, site in bases] + halls:
        if any((x + i, y + j) in blocked for i in range(-2, 2) for j in range(-2, 2)):
            raise SystemExit(f"{x}, {y} is blocked")
    # An army needs more than the four cells of a single unit. The way out of the main base is the narrowest.
    out = steps(space, halls[0], MAIN_GAP // 2 - 1)
    lost = [site for site in halls + [site for _, site in bases] if site not in out]
    if lost:
        raise SystemExit(f"no way {MAIN_GAP - 1} cells wide to {lost}")
    # There is no second way out, not even for one cell: with the gap closed nobody leaves.
    closed = {cell: 0 if cell[1] == 74 and 40 <= cell[0] <= 60 else free for cell, free in space.items()}
    if any(x > 80 or y > 80 for x, y in steps(closed, halls[0], 0)):
        raise SystemExit("the main base has a second way out")
    walk = steps(space, halls[0], 1)
    print("steps from hall to hall, clockwise:", [walk[hall] for hall in halls[1:]])
    for name, site in bases[:3]:
        print(f"  to its {name} base: {walk[site]}")


def picture(path, ground, water, solid, resources, halls):
    colors = {"meadow": (94, 127, 60), "glade": (78, 138, 92), "rock": (122, 114, 101)}
    marks = {(x + i, y + j): (255, 213, 74) for x, y in resources for i in (-1, 0) for j in (-1, 0)}
    marks |= {(x + i, y + j): (230, 60, 60) for x, y in halls for i in range(-2, 2) for j in range(-2, 2)}
    zoom, rows = 4, b""
    for y in range(SIZE):
        row = b"\0"                                       # no filter
        for x in range(SIZE):
            land = colors[THEMES[ground[y][x]]]
            color = (50, 110, 150) if (x, y) in water else tuple(c // 2 for c in land) if (x, y) in solid else land
            row += bytes(marks.get((x, y), color)) * zoom
        rows += row * zoom

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    with open(path, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE * zoom, SIZE * zoom, 8, 2, 0, 0, 0)) +
                  chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    main()
