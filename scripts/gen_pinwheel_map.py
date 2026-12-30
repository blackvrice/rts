#!/usr/bin/env python3
"""Generates data/maps/pinwheel.tmx, a map for four players.

  py scripts/gen_pinwheel_map.py [picture.png]

Everything is drawn for the top left corner and turned by a quarter circle three times, so all four places are the same:
a main base on high ground with one ramp down, a second base below it, a third one along the edge, and a small one before
the hill in the middle. The script writes nothing if the turned map is not the same or a way is too narrow.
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

# High ground: the main base, by the corners of its edge, and a hill with eight sides in the middle of the map. The edges
# run straight or at 45 degrees, for which there are pictures.
MAIN = [(-1, -1), (80, -1), (80, 14), (74, 20), (74, 36), (78, 40), (78, 50), (54, 74), (42, 74), (37, 79), (22, 79), (14, 71),
        (-1, 71)]
MAIN_REACH = 80
RAMP_SHIFT, RAMP_HALF, RAMP = 8, 10, (122, 136)                        # y - x of its middle, half its width, from and to x + y
HILL_SIDE, HILL_CORNER, HILL_RAMP, HILL_RAMP_HALF = 22, 32, (17, 27), 7
# Water along lines, this far to each side.
STREAMS = [(4, [(76, 51), (84, 59), (84, 90)])]                        # between the second base and the third
# Woods as (left, top, blocks across, blocks down). A block is 3 by 3 cells, so it can be turned.
WOODS = [(0, 130, 16, 2), (48, 127, 4, 2), (57, 118, 6, 3),            # south of the second base
         (100, 47, 6, 2),                                              # the narrow side of the third base
         (103, 65, 8, 2)]                                              # behind the outpost
# Pairs of 4 by 2 props, a block of 4 by 4, by their top left cell.
ROCKS = [(94, 116)]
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
        for reach, line in STREAMS:
            for (ax, ay), (bx, by) in zip(line, line[1:]):
                dx, dy = bx - ax, by - ay
                share = min(1, max(0, ((x + 0.5 - ax) * dx + (y + 0.5 - ay) * dy) / (dx * dx + dy * dy)))
                if math.hypot(x + 0.5 - ax - dx * share, y + 0.5 - ay - dy * share) < reach + wave * 0.5:
                    return True
        return False

    water = {(x, y) for x in range(SIZE) for y in range(SIZE) if wet(x, y)}
    return {turn(x, y, times, SIZE - 1) for x, y in water for times in range(4)}


def inside(corners, x, y):
    crossed = False
    for (ax, ay), (bx, by) in zip(corners, corners[1:] + corners[:1]):
        if (ay > y) != (by > y) and x < ax + (y - ay) * (bx - ax) / (by - ay):
            crossed = not crossed
    return crossed


def draw_levels():
    """What is high and what is a ramp; every other cell is low."""
    def level(x, y):
        along, across = x + y + 1, y - x                               # in the direction of the ramp, and to its side
        if RAMP[0] <= along < RAMP[1] and abs(across - RAMP_SHIFT) <= RAMP_HALF:
            return "ramp"
        if inside(MAIN, x + 0.5, y + 0.5):
            return "high"
        far, near = sorted((abs(x + 0.5 - SIZE / 2), abs(y + 0.5 - SIZE / 2)), reverse=True)
        if near < HILL_RAMP_HALF and HILL_RAMP[0] < far < HILL_RAMP[1]:
            return "ramp"
        return "high" if far < HILL_SIDE and far + near < HILL_CORNER else None

    return {cell: name for y in range(SIZE) for x in range(SIZE)
            if (name := next(filter(None, (level(*c) for c in turned_back(x, y))), None)) for cell in [(x, y)]}


def cliffs(levels):
    """The cells MapLoader.cpp raiseCliffs blocks: high ones beside low ones and the other way round."""
    def beside(x, y, wanted):
        return any(levels.get((x + i, y + j)) == wanted for i in (-1, 0, 1) for j in (-1, 0, 1)
                   if 0 <= x + i < SIZE and 0 <= y + j < SIZE)
    return {(x, y) for x in range(SIZE) for y in range(SIZE)
            if levels.get((x, y)) != "ramp" and beside(x, y, None if (x, y) in levels else "high")}


def draw_ground():
    """Meadow at home, fairy woods along the edges, bare rock in the middle, one like the other in every corner."""
    bump = waves("pinwheel lands")
    meadow, glade, rock = (THEMES.index(name) for name in ("meadow", "glade", "rock"))

    def land(x, y):
        cell = min(turned_back(x, y), key=lambda c: (math.hypot(c[0] - 36, c[1] - 60), c))
        wave = bump(*cell) * 7
        if math.hypot(x + 0.5 - SIZE / 2, y + 0.5 - SIZE / 2) < 62 + wave:
            return rock
        at_home = any(cx < 80 and cy < 79 for cx, cy in turned_back(x, y))
        return glade if not at_home and any(math.hypot(cx - 98, cy - 24) < 34 + wave for cx, cy in turned_back(x, y)) else meadow

    return [[land(x, y) for x in range(SIZE)] for y in range(SIZE)]


def main():
    ground, levels = draw_ground(), draw_levels()
    rocks, ramps = cliffs(levels), {cell for cell, name in levels.items() if name == "ramp"}
    water = {cell for cell in draw_water() if cell not in levels and cell not in rocks}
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
    if solid & (water | rocks | set(levels)):
        raise SystemExit(f"props stand in the water or on a cliff, such as at {sorted(solid & (water | rocks | set(levels)))[:4]}")

    # Flowers and rubble change nothing, so they lie anywhere.
    lying = {"meadow": ["flowers"], "glade": ["ferns", "glow_mushrooms"], "rock": ["rubble"]}
    for _ in range(190):
        x, y = dice.randrange(4, SIZE - 4), dice.randrange(4, SIZE - 4)
        kind = dice.choice(lying[theme_at(x, y)])
        for _ in range(dice.choice((1, 1, 2, 3))):
            a, b = x + dice.randrange(-4, 5), y + dice.randrange(-3, 4)
            if theme_at(a, b) == PROPS[kind]["theme"] and \
                    all((a + i, b + j) not in water | solid | rocks | ramps for i in range(-2, 3) for j in range(-2, 3)) and \
                    all(math.hypot(a - c, b - d) > 5 for c, d in resources + halls):
                props.append((kind, a * TILE + dice.randrange(TILE), b * TILE + dice.randrange(TILE), dice.random() < 0.5))

    blocked = set(water)
    for kind, x, y, _ in props:
        if "blocks" in PROPS[kind]:
            blocked |= foot(kind, x, y)
    if blocked != water | solid:
        raise SystemExit("the feet of the props are not where they were meant to be")
    check(blocked | rocks, resources, halls, bases, levels)
    write_map("pinwheel.tmx", SIZE, ground, water, things, props, "Pinwheel plateau: four players, each corner the last one turned.",
              "scripts/gen_pinwheel_map.py", players=4, levels=levels)
    print(f"pinwheel.tmx: {len(water)} cells of water, {len(rocks)} of cliff, {len(solid)} under {len(props)} props, {len(resources)} resources")
    if len(sys.argv) > 1:
        picture(sys.argv[1], ground, water, solid, resources, halls, levels, rocks)


def room(blocked, resources):
    """For every cell the distance to the nearest thing in the way, in cells."""
    taken = blocked | {(x + i, y + j) for x, y in resources for i in (-1, 0) for j in (-1, 0)}
    taken |= {(x, y) for x in range(-1, SIZE + 1) for y in (-1, SIZE)} | {(x, y) for y in range(-1, SIZE + 1) for x in (-1, SIZE)}
    # Every cell passes on which of the taken ones is nearest to it. A slanting way is as wide as it looks.
    space, line = {cell: 0 for cell in taken}, collections.deque((cell, cell) for cell in sorted(taken))
    while line:
        (x, y), nearest = line.popleft()
        for i in (-1, 0, 1):
            for j in (-1, 0, 1):
                cell = x + i, y + j
                away = math.dist(cell, nearest)
                if 0 <= cell[0] < SIZE and 0 <= cell[1] < SIZE and away < space.get(cell, SIZE):
                    space[cell] = away
                    line.append((cell, nearest))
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


def check(blocked, resources, halls, bases, levels):
    for (x, y), name in levels.items():
        if any(levels.get(cell) != name for cell in turned_back(x, y)):
            raise SystemExit(f"cell {x}, {y} is not as high in every corner")
    for x, y in blocked:
        if not all(cell in blocked for cell in turned_back(x, y)):
            raise SystemExit(f"cell {x}, {y} is not blocked in every corner")
    space = room(blocked, resources)
    for x, y in resources + [site for _, site in bases] + halls:
        if any((x + i, y + j) in blocked for i in range(-2, 2) for j in range(-2, 2)):
            raise SystemExit(f"{x}, {y} is blocked")
    # An army needs more than the four cells of a single unit. The way out of the main base is the narrowest.
    out = steps(space, halls[0], MAIN_GAP // 2 - 1)
    lost = [site for site in halls + [site for _, site in bases] + [(SIZE // 2, SIZE // 2)] if site not in out]
    if lost:
        raise SystemExit(f"no way {MAIN_GAP - 1} cells wide to {lost}")
    # There is no second way out, not even for one cell: with the ramp closed nobody leaves.
    closed = {cell: 0 if levels.get(cell) == "ramp" else free for cell, free in space.items()}
    if any(x > MAIN_REACH or y > MAIN_REACH for x, y in steps(closed, halls[0], 0)):
        raise SystemExit("the main base has a second way out")
    walk = steps(space, halls[0], 1)
    print("steps from hall to hall, clockwise:", [walk[hall] for hall in halls[1:]])
    for name, site in bases[:3]:
        print(f"  to its {name} base: {walk[site]}")


def picture(path, ground, water, solid, resources, halls, levels, rocks):
    colors = {"meadow": (94, 127, 60), "glade": (78, 138, 92), "rock": (122, 114, 101)}
    marks = {(x + i, y + j): (255, 213, 74) for x, y in resources for i in (-1, 0) for j in (-1, 0)}
    marks |= {(x + i, y + j): (230, 60, 60) for x, y in halls for i in range(-2, 2) for j in range(-2, 2)}
    zoom, rows = 4, b""
    for y in range(SIZE):
        row = b"\0"                                       # no filter
        for x in range(SIZE):
            land = colors[THEMES[ground[y][x]]]
            level = levels.get((x, y))
            land = (196, 160, 104) if level == "ramp" else tuple(min(255, c * 5 // 4) for c in land) if level else land
            color = (72, 50, 42) if (x, y) in rocks else (50, 110, 150) if (x, y) in water else tuple(c // 2 for c in land) if (x, y) in solid else land
            row += bytes(marks.get((x, y), color)) * zoom
        rows += row * zoom

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    with open(path, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE * zoom, SIZE * zoom, 8, 2, 0, 0, 0)) +
                  chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    main()
