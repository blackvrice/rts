#!/usr/bin/env python3
"""Builds the game sheets of whole peoples from the raw frames PixelLab gave.

  py scripts/unit_sheets.py              all units
  py scripts/unit_sheets.py dwarf_miner  only these

Reads art/<unit>/<unit>_<action>_raw.png (one row of frames in the colors as received) and writes
the still, the icon, the sheets of both teams and the shots. Every hand-made change is in this file, so the
pictures can be built again. One unit has 16 colors at most: the outline, the three team colors
and 12 that are chosen from its own frames (docs/22-ART-ROSTER.md). Standard library only.
"""
import collections
import os
import sys

from sprite_sheet import (CLEAR, MIN_TEAM_CHROMA, OTHER_TEAMS, TEAM_COLORS, Image, Snapper, join_row, natural_key,
                          oklab, read_palette, read_png, write_png)

ART = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "art")
OUTLINE = (0x2B, 0x1D, 0x16)
OWN_COLORS = 12
BLUE = [tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) for c in TEAM_COLORS]
MIN_SPECK = 4                    # smaller groups of dots that hang in the air are noise
MIN_FALLEN = 12                  # the same for who falls: sparks and splinters fly around then
MAX_BELOW = 5                    # rows below the feet that who lies there may reach (WorldEffects.cpp)

# Frames of the raw sheet that are used, in this order. Loops start where the legs come around again.
Unit = collections.namedtuple("Unit", "clips ground", defaults=(88,))
ALL = tuple(range(8))
UNITS = {
    "dwarf_miner": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}),
    "dwarf_surveyor": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}),
    "dwarf_bulwark": Unit({"idle": ALL, "move": range(2, 11), "attack": ALL, "death": ALL}),
    "dwarf_musketeer": Unit({"idle": ALL, "move": range(3, 9), "attack": ALL, "death": ALL}),
    "dwarf_fitter": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}),
    "dwarf_rune_golem": Unit({"idle": ALL, "move": range(1, 12), "attack": ALL, "death": ALL}),
    "dwarf_chassis": Unit({"attack": ALL, "smoke": ALL, "death": ALL}),
    "dwarf_flamer": Unit({"attack": ALL, "death": ALL}),
    "dwarf_flak": Unit({"attack": (0, 0, 2, 3, 4, 5, 6, 7), "death": ALL}),     # frame 1 is gold all over
    "dwarf_howitzer": Unit({"attack": ALL, "death": ALL}),
    "dwarf_zeppelin": Unit({"attack": ALL, "death": ALL}, None),
    "dwarf_clockhawk": Unit({"fly": ALL, "attack": ALL, "death": ALL}, None),
    "fae_keeper": Unit({"idle": ALL, "move": range(3, 11), "attack": ALL, "death": ALL}),
    "fae_longbow": Unit({"idle": ALL, "move": range(3, 12), "attack": ALL, "death": ALL}),
    "fae_stag": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}, 104),
    "fae_lantern": Unit({"fly": ALL, "attack": ALL, "death": ALL}, None),
    "fae_pollen": Unit({"fly": ALL, "attack": ALL, "death": ALL}, None),
    "fae_fire": Unit({"idle": ALL, "move": range(2, 11), "attack": ALL, "death": ALL}),
    "fae_water": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}),
    "fae_wind": Unit({"fly": ALL, "attack": ALL, "death": ALL}, None),
    "fae_earth": Unit({"idle": ALL, "move": range(3, 12), "attack": (0, 1, 2, 2, 4, 5, 6, 7), "death": (0, 1, 1, 2, 2, 6, 7, 7)}),  # 3: a green smear
    # The steam swells to twice its size later on: only the first breath is used, there and back.
    "fae_steam": Unit({"idle": (0, 1, 2, 2, 1, 0), "move": ALL, "attack": ALL, "death": ALL}),
    "fae_cinder": Unit({"fly": ALL, "attack": ALL, "death": ALL}, None),
    "fae_magma": Unit({"idle": ALL, "move": range(1, 12), "attack": ALL, "death": ALL}),
    "fae_storm": Unit({"fly": ALL, "attack": ALL, "death": ALL}, None),
    "fae_silt": Unit({"fly": ALL, "attack": ALL, "death": ALL}, None),
    "fae_sand": Unit({"fly": ALL, "attack": ALL, "death": (0, 0, 1, 1, 4, 5, 6, 7)}, None),
    "monster_burrower": Unit({"idle": ALL, "move": range(1, 9), "attack": ALL, "death": ALL}),
    "monster_netter": Unit({"idle": ALL, "move": range(4, 10), "attack": (0, 1, 1, 2, 4, 5, 6, 7), "death": ALL}),  # 3: the open net
    "monster_wolf": Unit({"idle": ALL, "move": range(1, 9), "attack": ALL, "death": ALL}),
    "monster_boar": Unit({"idle": ALL, "move": range(2, 10), "attack": ALL, "death": ALL}, 104),
    "monster_venom": Unit({"idle": ALL, "move": range(1, 10), "attack": ALL, "death": ALL}, 104),
    # The web came before the wind-up, and the log fell before it was lifted: both are put in order.
    "monster_spider": Unit({"idle": ALL, "move": ALL, "attack": (0, 7, 4, 5, 5, 6, 7, 0), "death": ALL}),
    "monster_basalt": Unit({"idle": ALL, "move": range(1, 12), "attack": ALL, "death": ALL}, 104),
    "monster_troll": Unit({"idle": ALL, "move": range(1, 12), "attack": ALL, "death": ALL}),
    "monster_ogre": Unit({"idle": ALL, "move": range(1, 12), "attack": (0, 7, 6, 6, 1, 2, 3, 4), "death": ALL}, 104),
    "monster_harpy": Unit({"fly": ALL, "attack": (0, 3, 3, 3, 4, 5, 6, 7), "death": (0, 1, 2, 4, 5, 6, 7, 7)}, None),
    "monster_wyvern": Unit({"fly": ALL, "attack": (0, 1, 2, 2, 5, 5, 6, 7), "death": ALL}, None),
    "human_citizen": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}),
    "human_recruit": Unit({"idle": ALL, "move": range(1, 10), "attack": ALL, "death": ALL}),
    "human_javelineer": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}, 104),
    "human_shield": Unit({"idle": ALL, "move": range(1, 12), "attack": (0, 1, 2, 4, 4, 5, 6, 7), "death": ALL}),  # 3: a cracked shield
    "human_pike": Unit({"idle": ALL, "move": range(3, 12), "attack": ALL, "death": ALL}, 104),
    "human_arbalest": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}),
    "human_trebuchet": Unit({"idle": ALL, "move": ALL, "attack": (0, 1, 2, 2, 4, 5, 6, 7), "death": ALL}, 104),  # 3: sparks
    "human_courier": Unit({"idle": ALL, "move": range(2, 9), "attack": (0, 1, 2, 2, 4, 5, 6, 7), "death": ALL}, 104),  # 3: white arcs
    "human_knight": Unit({"idle": ALL, "move": range(1, 12), "attack": ALL, "death": ALL}, 104),
    "human_alchemist": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}),
    "human_medic": Unit({"idle": ALL, "move": range(3, 13), "attack": (0, 2, 2, 3, 7, 3, 7, 8), "death": ALL}),  # 1: a smeared face, 4 and 5: a burst of light
    "human_mage": Unit({"idle": ALL, "move": range(1, 9), "attack": (0, 1, 2, 3, 5, 6, 7, 7), "death": (0, 2, 3, 4, 5, 6, 7, 7)}),  # 4: a sun over the hat
    "human_glider": Unit({"fly": ALL, "attack": (0, 1, 2, 5, 5, 6, 7, 0), "death": (1, 1, 2, 2, 3, 5, 7, 7)}, None),
    # Frame 8 of an attack is the still again. Left out are the frames with a bright arc or a smear.
    "undead_digger": Unit({"idle": ALL, "move": range(2, 12), "attack": ALL, "death": ALL}),
    "undead_laborer": Unit({"idle": ALL, "move": range(1, 9), "attack": (0, 1, 3, 4, 5, 7, 7, 8), "death": ALL}),  # 6: sparks
    "undead_cart": Unit({"idle": ALL, "move": ALL, "death": ALL}),
    "undead_bones": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": (0, 2, 3, 4, 5, 6, 7, 7)}),
    "undead_dart": Unit({"idle": ALL, "move": range(3, 12), "attack": ALL, "death": (0, 1, 2, 5, 5, 6, 7, 7)}, 104),
    "undead_ghoul": Unit({"idle": ALL, "move": range(1, 13), "attack": (0, 1, 2, 3, 4, 7, 7, 8), "death": ALL}, 104),
    "undead_cantor": Unit({"idle": ALL, "move": range(1, 11), "attack": (0, 1, 2, 3, 4, 7, 7, 8), "death": ALL}),
    "undead_echo": Unit({"idle": ALL, "move": range(3, 12), "attack": (0, 1, 2, 3, 4, 6, 7, 8), "death": ALL}),
    "undead_giant": Unit({"idle": ALL, "move": range(0, 12), "attack": (0, 1, 1, 2, 4, 5, 6, 7), "death": ALL}, 104),
    "undead_ossuary": Unit({"idle": ALL, "move": ALL, "attack": (0, 0, 0, 2, 4, 5, 6, 7), "death": ALL}, 104),
    "undead_duelist": Unit({"idle": ALL, "move": range(3, 11), "attack": ALL, "death": ALL}, 104),
    "undead_bats": Unit({"fly": ALL, "attack": ALL, "death": ALL}, None),
    "undead_nightcount": Unit({"fly": ALL, "attack": (0, 1, 2, 3, 5, 6, 7, 8), "death": ALL}, None),
    "demon_scribe": Unit({"idle": ALL, "move": range(2, 11), "attack": (0, 1, 2, 3, 4, 6, 7, 8), "death": ALL}),    # 5: a burst of sparks
    "demon_chain": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}),
    "demon_riftbow": Unit({"idle": ALL, "move": range(3, 10), "attack": (0, 1, 2, 3, 4, 7, 7, 8), "death": ALL}),
    "demon_lancer": Unit({"idle": ALL, "move": range(2, 12), "attack": (0, 1, 2, 2, 4, 5, 6, 7), "death": ALL}, 104),
    "demon_binder": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL, "death": ALL}),
    "demon_maw": Unit({"idle": ALL, "move": range(1, 12), "attack": ALL, "death": ALL}, 104),
    "demon_ashray": Unit({"fly": ALL, "attack": (0, 1, 1, 2, 5, 6, 7, 8), "death": ALL}, None),                     # 3 and 4: fire
    "demon_eclipse": Unit({"idle": ALL, "move": range(2, 12), "attack": (0, 1, 2, 3, 4, 5, 6, 8), "death": (1, 1, 2, 3, 4, 5, 6, 7)}, 104),
    "demon_wolfkin": Unit({"idle": ALL, "move": range(1, 12), "attack": (0, 1, 2, 3, 6, 6, 7, 8), "death": ALL}, 104),
    "demon_bearkin": Unit({"idle": ALL, "move": range(1, 12), "attack": ALL, "death": ALL}, 104),
    "demon_hawkkin": Unit({"fly": ALL, "attack": ALL, "death": ALL}, None),
}
# What leaves these is drawn by the game (SHOTS), so it goes out of the frames.
SHOOTERS = ("fae_longbow", "fae_stag", "fae_fire", "fae_water", "fae_wind", "fae_steam", "fae_cinder",
            "fae_storm", "fae_silt", "fae_sand", "monster_venom", "monster_spider", "monster_harpy", "monster_wyvern",
            "human_javelineer", "human_arbalest", "human_alchemist", "human_mage", "undead_dart", "undead_cantor",
            "undead_nightcount", "demon_scribe", "demon_binder", "demon_ashray", "demon_eclipse", "demon_hawkkin")
# Shots that touch the shooter, so they are no loose group: the frame, and from which column on it is
# emptied between two rows.
CUTS = {"fae_longbow": (4, 74, 0, 95), "fae_stag": (5, 99, 0, 127), "fae_storm": (4, 108, 0, 127),
        "monster_venom": (4, 85, 0, 61), "monster_spider": (5, 86, 67, 95), "monster_harpy": (4, 108, 85, 127)}
GATHERERS = ("dwarf_miner", "fae_keeper", "monster_burrower", "human_citizen", "undead_digger",
             "undead_laborer", "demon_scribe")
MACHINES = ("dwarf_chassis", "dwarf_flamer", "dwarf_flak", "dwarf_howitzer")
# The four machines are one chassis, so their armor has to come out the same.
MACHINE_BLUES = [(128,), (173,), (205,)]
CARGO = {"gold": ((0x9A, 0x62, 0x1E), (0xE8, 0xA8, 0x2C), (0xFF, 0xE0, 0x7A)),
         "mana": ((0x4A, 0x34, 0x96), (0x70, 0x54, 0xD6), (0xD6, 0xCC, 0xFF))}


# ----- frames ---------------------------------------------------------------------------

def frames_of(path):
    sheet = read_png(path)
    size = sheet.height
    return [Image(size, size, [p if p[3] >= 128 else CLEAR
                               for y in range(size) for p in sheet.pixels[y * sheet.width + i * size:][:size]])
            for i in range(sheet.width // size)]


def copy(im):
    return Image(im.width, im.height, list(im.pixels))


def put(im, x, y, p):
    if 0 <= x < im.width and 0 <= y < im.height:
        im.pixels[y * im.width + x] = p


def shifted(im, dx, dy):
    out = Image(im.width, im.height)
    for x, y in im.opaque():
        put(out, x + dx, y + dy, im.at(x, y))
    return out


def groups(im):
    """Connected groups of dots, diagonals included."""
    left = set(im.opaque())
    while left:
        group = [left.pop()]
        for x, y in group:
            for near in [(x + a, y + b) for a in (-1, 0, 1) for b in (-1, 0, 1)]:
                if near in left:
                    left.remove(near)
                    group.append(near)
        yield group


def without_specks(im, least=MIN_SPECK):
    out = copy(im)
    for group in groups(im):
        if len(group) < least:
            for x, y in group:
                put(out, x, y, CLEAR)
    return out


def largest_group(im):
    out = Image(im.width, im.height)
    for x, y in max(groups(im), key=len):
        put(out, x, y, im.at(x, y))
    return out


def lying(frames, ground, alone):
    """Who falls: without sparks and splinters, and not below the line the game cuts it off at."""
    ground = ground or (88 if frames[0].width == 96 else 104)
    frames = [largest_group(f) if alone else without_specks(f, MIN_FALLEN) for f in frames]
    lowest = [max(y for _, y in f.opaque()) for f in frames]
    # Some who fly come to lie above the ground: they go down by the rest while they fall.
    rest = max(0, ground - lowest[-1]) if lowest[-1] < ground - 3 else 0
    return [shifted(f, 0, min(rest * min(i, 4) // 4, ground + MAX_BELOW - low))
            for i, (f, low) in enumerate(zip(frames, lowest))]


def head_shift(still, frame):
    """Sideways way of the head from the still, found by laying the top of both over each other."""
    top = min(y for _, y in still.opaque())
    head = [(x, y) for x, y in still.opaque() if y < top + 14]
    def hits(dx, dy):
        return sum(1 for x, y in head if 0 <= x + dx < frame.width and 0 <= y + dy < frame.height
                   and frame.at(x + dx, y + dy) == still.at(x, y))
    return max(((hits(dx, dy), -abs(dx), dx) for dx in range(-5, 6) for dy in range(-5, 6)))[2]


# ----- colors ---------------------------------------------------------------------------

def is_team_blue(rgb):
    """Cloth and paint. Steel is bluish too, but much grayer."""
    light, a, b = oklab(rgb)
    return light > 0.3 and b < -0.03 and a < 0.03 and (a * a + b * b) ** 0.5 >= MIN_TEAM_CHROMA


def far(a, b):
    return sum((p - q) ** 2 for p, q in zip(a, b))


def cluster(counts, k):
    """k-means in OKLab with a fixed start, so the same frames always give the same palette."""
    items = [(oklab(c), n ** 0.5, c) for c, n in sorted(counts.items())]
    centers = [max(items, key=lambda i: i[1])[0]]
    while len(centers) < min(k, len(items)):
        centers.append(max(items, key=lambda i: i[1] * min(far(i[0], c) for c in centers))[0])
    for _ in range(30):
        bins = [[] for _ in centers]
        for i in items:
            bins[min(range(len(centers)), key=lambda c: far(i[0], centers[c]))].append(i)
        fresh = [tuple(sum(i[0][a] * i[1] for i in b) / sum(i[1] for i in b) for a in range(3)) if b else centers[n]
                 for n, b in enumerate(bins)]
        if fresh == centers:
            break
        centers = fresh
    # The palette holds real colors of the picture: the one nearest to each middle.
    return [min(b or items, key=lambda i: far(i[0], centers[n]))[2] for n, b in enumerate(bins)]


def is_fae_blue(rgb, water):
    """The fae wear cyan cloth as well. The water spirit is teal itself: only its royal blue sash counts."""
    light, a, b = oklab(rgb)
    if water:
        return light > 0.3 and b < -0.1
    return is_team_blue(rgb) or (light > 0.3 and a < -0.05 and b < 0)


def palette_map(name, frames, blues=None):
    counts = collections.Counter(p[:3] for f in frames for p in f.pixels if p[3])
    fae = name.startswith(("fae_", "monster_", "human_", "undead_", "demon_"))  # these peoples came with cyan cloth
    blue = {c: n for c, n in counts.items() if (is_fae_blue(c, name == "fae_water") if fae else is_team_blue(c))}
    dark = {c for c in counts if oklab(c)[0] < 0.24 and c not in blue}
    if fae:                                               # navy lines around the cloth are outline too
        dark |= {c for c in counts if c not in blue and oklab(c)[0] < 0.32 and oklab(c)[2] < -0.06}
    rest = {c: n for c, n in counts.items() if c not in blue and c not in dark}
    table = {c: OUTLINE for c in dark}
    own = cluster(rest, OWN_COLORS)
    for c in rest:
        table[c] = min(own, key=lambda o: far(oklab(c), oklab(o)))
    # The blues of every picture spread over the three team colors by their lightness.
    if blue:
        steps = blues or sorted(cluster({(v,) * 3: n for v, n in _grays(blue).items()}, 3))
        for c in blue:
            v = _gray(c)
            table[c] = BLUE[min(range(len(steps)), key=lambda i: abs(steps[i][0] - v)) if len(steps) == 3 else 1]
    return table


def _gray(c):
    return round(oklab(c)[0] * 255)


def _grays(blue):
    out = collections.Counter()
    for c, n in blue.items():
        out[_gray(c)] += n
    return out


def recolor(im, table):
    return Image(im.width, im.height, [table[p[:3]] + (255,) if p[3] else CLEAR for p in im.pixels])


def red(im):
    swap = {b + (255,): tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) + (255,)
            for b, c in zip(BLUE, OTHER_TEAMS["red"])}
    return Image(im.width, im.height, [swap.get(p, p) for p in im.pixels])


# ----- changes made by hand -------------------------------------------------------------

def driving(still):
    """Eight frames of a tank that drives in place: the links run along the track, the hull rattles."""
    left = min(x for x, y in still.opaque() if y >= 86)
    light, middle = (128, 140, 147, 255), (73, 80, 86, 255)
    black = (0, 0, 0, 255)
    out = []
    for i in range(8):
        f = copy(still)
        for x in range(left + 7, left + 43):              # the upper run goes forward
            put(f, x, 77, (black, middle, light, middle)[(x - i) % 4])
        for x in range(left + 10, left + 42):             # the lower one back under the wheels
            for y in (85, 86):
                put(f, x, y, (black, middle, light, middle)[(x + i) % 4])
        for x in range(left + 3, left + 46):
            put(f, x, 88, (black, black, middle, black)[(x + i) % 4])
        out.append(rattled(f) if i % 4 >= 2 else f)
    return out


def rattled(f):
    """Everything above the track one dot higher."""
    out = copy(f)
    for y in range(0, 74):
        for x in range(f.width):
            put(out, x, y, f.at(x, y + 1))
    return out


def with_smoke(frames, smoke, still, dx):
    """The puffs of the chassis over other frames: loose groups above the smokestack."""
    top = min(y for _, y in still.opaque())
    out = []
    for f, s in zip(frames, smoke):
        f = copy(f)
        for group in groups(s):
            if len(group) >= MIN_SPECK and max(y for _, y in group) <= top + 1:
                for x, y in group:
                    put(f, x + dx, y, s.at(x, y))
        out.append(f)
    return out


def cooled(frames, still):
    """The flamer glows white all over while it winds up: only its nozzle may."""
    nozzle = max(x for x, _ in still.opaque()) - 24
    for i in (1, 2):
        f = copy(still)
        for y in range(76):
            for x in range(nozzle, f.width):
                p = frames[i].at(x, y)
                put(f, x, y, p if y < 68 else still.at(x, y))
        frames[i] = f
    return frames


def without_bomb(frames):
    """The airship hovers with the frames of its attack, without what falls out of it."""
    out = []
    for f in frames:
        big = max(groups(f), key=len)
        g = Image(f.width, f.height)
        for x, y in big:
            put(g, x, y, f.at(x, y))
        out.append(g)
    return out


def loaded(frames, cargo):
    """What lies in the miner's basket: the gray dots on its left half. None empties it."""
    out = []
    for f in frames:
        f = copy(f)
        for x, y in f.opaque():
            r, g, b = f.at(x, y)[:3]
            if x < 42 and y < 74 and b > r and max(r, g, b) > 45 and not is_team_blue((r, g, b)):
                step = 0 if g < 90 else 1 if g < 150 else 2
                put(f, x, y, (CARGO[cargo][step] if cargo else OUTLINE) + (255,))
        out.append(f)
    return out


def without_shot(frames, still):
    """Loose groups of dots in front of the shooter: the arrow or the ball that is already on its way."""
    front = max(x for x, _ in still.opaque())
    out = []
    for f in frames:
        g = copy(f)
        body = max(groups(f), key=len)
        for group in groups(f):
            if len(group) < len(body) and min(x for x, _ in group) >= front - 6:
                for x, y in group:
                    put(g, x, y, CLEAR)
        out.append(g)
    return out


def pointed(im, start, end):
    """The jet of water runs out of the canvas: from start to end it narrows to a point."""
    out = copy(im)
    rows = [y for x, y in im.opaque() if x == im.width - 1]
    middle, half = (min(rows) + max(rows)) / 2, (max(rows) - min(rows)) / 2 + 1
    for x, y in im.opaque():
        if x >= start and abs(y - middle) > half * (end - x) / (end - start):
            put(out, x, y, CLEAR)
    return out


# The basket on the still (left, top, right, low), and the heap that lies on it: where, and its dots
# in outline, dark, middle and light. The goblin leans forward, so its heap slants.
BASKETS = {
    "fae_keeper": ((28, 67, 38, 79), (29, 63, ("...kkk...", ".kkmlmkk.", "kmlmdmlmk", "kdmlmmdmk"))),
    "monster_burrower": ((22, 62, 34, 73), (24, 47, ("....kkkk....", "..kkmllmk...", ".kmllkdmlkk.", "kmlmkkmllmk.",
                                                     "kdmmkmllkdmk", ".kkddmmkmllk", "...kkddkmmdk", ".....kkkkkk."))),
    "human_citizen": ((25, 64, 35, 75), (24, 55, ("..kkkk......", ".kmllmkk....", "kmlmkmllkk..", "kdmkmllmkmk.",
                                                  "kdmmlmkdmmlk", ".kkddmmkdmmk", "...kkkddmmdk", "......kkkkk."))),
    # The coffin stands upright on the back: the heap looks out over its upper end.
    "undead_digger": ((20, 49, 36, 60), (22, 44, ("....kkkk.....", "..kkmllmkk...", ".kmllkdmllkk.", "kmlmkkmllmkmk",
                                                  "kdmmkmllkdmmk", "kkddmmkmllkdk", ".kkkkddkmmkk."))),
    # The basket leans back, so its heap slants down to the skull.
    "undead_laborer": ((28, 57, 36, 72), (30, 49, ("...kkkk.......", ".kkmllmkk.....", "kmllmdmllkk...", "kmlmdmllmdlk..",
                                                   "kdmdmllmdmllk.", ".kdmmmdmmlmdmk", "..kddmmdmmdmdk", "....kkddmmmdk.",
                                                   "......kkkkkk.."))),
    "demon_scribe": ((22, 55, 38, 70), (24, 58, ("....mllm.....", "..mllmdmllm..", ".mllmdmllmdm.", "dmlmdmllmdmll",
                                                 "dmmdmllmdmllm", "ddmmdmmdmmlmd", ".ddmmddmmdmd.", "..ddddddddd.."))),
}


def heaped(name, frames, still, cargo):
    """A heap on the basket of a gatherer. The basket is found again in every frame."""
    (left, top, right, low), (heap_x, heap_y, heap) = BASKETS[name]
    basket = [(x, y, still.at(x, y)) for y in range(top, low + 1) for x in range(left, right + 1) if still.at(x, y)[3]]
    dark, middle, light = CARGO[cargo]
    ink = {"k": OUTLINE, "d": dark, "m": middle, "l": light}
    out = []
    for f in frames:
        def misses(way):
            return sum(far(p, f.at(x + way[0], y + way[1])) for x, y, p in basket), abs(way[0]) + abs(way[1])
        dx, dy = min(((a, b) for a in range(-7, 8) for b in range(-7, 8)), key=misses)
        f = copy(f)
        for row, dots in enumerate(heap):
            for column, c in enumerate(dots):
                if c in ink:
                    put(f, heap_x + column + dx, heap_y + row + dy, ink[c] + (255,))
        out.append(f)
    return out


def with_steady_eye(frames, still, low=64):
    """The glow of the eye flared up while it ran, and a spark hid the jaw when it hit: the face of the still,
    down to the row low, is put where the skull is."""
    skull = [(x, y, still.at(x, y)) for y in range(45, 56) for x in range(46, 65) if still.at(x, y)[3]]
    eye = [(x, y, still.at(x, y)) for y in range(55, low + 1) for x in range(53, 67) if still.at(x, y)[3]]
    out = []
    for f in frames:
        def misses(way):
            return sum(far(p, f.at(x + way[0], y + way[1])) for x, y, p in skull), abs(way[0]) + abs(way[1])
        dx, dy = min(((a, b) for a in range(-7, 8) for b in range(-7, 8)), key=misses)
        f = copy(f)
        for x, y in f.opaque():
            r, g, b = f.at(x, y)[:3]
            if g > r + 30 and g > b + 10:
                put(f, x, y, CLEAR)
        for x, y, p in eye:
            put(f, x + dx, y + dy, p)
        out.append(f)
    return out


def without_trail(frames):
    """Only the body: the trail of the pickaxe and the splinters hang loose in the air."""
    out = []
    for f in frames:
        g = Image(f.width, f.height)
        for x, y in max(groups(f), key=len):
            put(g, x, y, f.at(x, y))
        out.append(g)
    return out


def gray_skin(frames):
    """Two demons came with crimson hands and faces, which look like the cloth of the red team: gray skin instead."""
    out = []
    for f in frames:
        f = copy(f)
        for x, y in f.opaque():
            r, g, b = f.at(x, y)[:3]
            if r > 85 and g < 70 and r - g > 60:
                v = 40 + r // 3
                put(f, x, y, (v, v - 8, v - 4, 255))
        out.append(f)
    return out


def icon(still):
    """The still without its margin, on the smallest square: portraits and buttons draw it whole."""
    dots = still.opaque()
    left, right = min(x for x, _ in dots), max(x for x, _ in dots)
    top, low = min(y for _, y in dots), max(y for _, y in dots)
    size = max(right - left, low - top) + 1
    out = Image(size, size)
    for x, y in dots:
        put(out, x - left + (size - 1 - right + left) // 2, y - top + (size - 1 - low + top) // 2, still.at(x, y))
    return out


# ----- shots ----------------------------------------------------------------------------

SHOTS = {
    "dwarf_ball": ("..yyoWWk", ".yooWWWk", "..yyoWWk"),
    "dwarf_shell": ("....kkkkkk..", ".yokccsssSk.", "yoWkccsssSSk", ".yokccssssk.", "....kkkkkk.."),
    "fae_arrow": ("ii.............", ".iwwwwwwwwwwkS.", "kiiiiiiiiiikSWS", ".iwwwwwwwwwwkS.", "ii............."),
    "fae_flame": ("...rroo...", ".rrooyyo..", "r.royyYYyo", ".rooyyYYyo", "r.rooyyyo.", "...rroo..."),
    "fae_drop": ("...ttt...", ".ttgggtt.", "t.tgmmggt", ".tggmmmgt", "t.tggmggt", ".ttgggtt.", "...ttt..."),
    "fae_gust": ("....pppp.", "..ppiiiip", ".p..ppp.p", "pppp.ip.p", "....pp..p", "..piiiip.", "...pppp.."),
    "fae_puff": ("..ppp.pp..", ".pvvvpvvp.", "pvvvvvvvvp", "pvvvvvvvip", ".piivviip.", "..ppppp..."),
    "fae_ember": ("..k.rroo....", "kkrrroooyyo.", ".krrooyyYYYo", "kkrrroooyyo.", "..k.rroo...."),
    "fae_bolt": ("....yYy.......", "...yYYy..yYYYy", ".yYYYYYyyYYy..", "yYy..yYYYYy...", "......yYy....."),
    "fae_mud": ("..kkkk..", ".kbbnbk.", "kbnnnbbk", "kbbnbbdk", "kdbbbddk", ".kddddk.", "..kkkk.."),
    "fae_rock": ("a...kkkk.", ".a.kbnnbk", "aaakbbnbk", ".aakdbbbk", "a...kkkk."),
    "monster_net": ("....s......s....", "...s.s.kk.s.s...", "..s...skks...s..", "kk.s.s.ss.s.s.kk", "kk..s.s..s.s..kk",
                    "..s...skks...s..", "...s.s.kk.s.s...", "....s......s...."),
    "monster_spear": (".............ggg..", "kwwwwwwwwwwkgmmmg.", "kbbbbbbbbbbkgmmmmg", "kwwwwwwwwwwkgmmmg.",
                      ".............ggg.."),
    "monster_web": ("..p.vvvp...", "pvv.pvpvvp.", "..vvvvvpvvp", "pp.vpvvvvvv", "..vvvvpvpvp", "pvv.vpvvvp.", "..p.pvvp..."),
    "monster_feather": ("...kkkkkk..", ".kSSSiiiiik", "ksssSSSSiik", ".kkkkkkkk.."),
    "monster_fire": ("..r.rrooo..", ".rrrooyyyo.", "r.rooyyYYyo", ".rrooyYYYYo", "r.rooyyYYyo", ".rrrooyyyo.", "..r.rrooo.."),
    "human_javelin": ("......................kkk...", "kkkkkkkkkkkkkkkkkkkkkkksSSkk", "wwwwwwwwwwwwwwwwwwwwwwkSSWWk",
                      "kkkkkkkkkkkkkkkkkkkkkkksSSkk", "......................kkk..."),
    "human_bolt": ("ii............", ".iikkkkkkkkkk.", "kwwwwwwwwwkSWk", ".iikkkkkkkkkk.", "ii............"),
    "human_stone": ("...kkkk...", ".kkSSSSkk.", ".kSWWSSSk.", "kSWWSSSSsk", "kSWSSSSssk", "kSSSSSSssk", "kSSSSSsssk",
                    ".kSSssssk.", ".kksssskk.", "...kkkk..."),
    "human_flask": ("...kkk..", "...kwk..", "..kkvkk.", ".kvoookk", "kvoyyook", "kvoyoook", ".koooork", "..kkkkk."),
    "human_spark": ("..o.yyo...", ".o.yYYyyo.", "o.yYYvvYyo", ".oyYvvvvYy", "o.yYYvvYyo", ".o.yYYyyo.", "..o.yyo..."),
    "human_bomb": ("..kkk..", "..kwk..", ".kkkkk.", "kvooook", "kvoyook", "kooyork", ".koork.", "..kkk.."),
    "undead_javelin": (".....................kk....", "kkkkkkkkkkkkkkkkkkkkkkikk..", "iiiiiiiiixxiiiiiiiiikivviik",
                       "kkkkkkkkkkkkkkkkkkkkkkikk..", ".....................kk...."),
    "undead_toll": ("..t....gg..", ".t..t...gmg", "t..t..g..gm", "t.t..gm..gv", "t..t..g..gm", ".t..t...gmg", "..t....gg.."),
    "undead_skull": (".....kkkkkk.....", "...kkivvviikk...", "..kiivvvvviiik..", ".kaiiivvviiiiik.", ".kaiiiiiiiiiiik.",
                     "kaaiikkkiikkkiik", "kaaiikkkiikkkiik", "kaaiiikkiiikkik.", ".kaaiiiiikiiiik.", "..kkaiiiikiiik..",
                     "...kaiiiiiiik...", "...kaikikikik...", "...kkikikikik...", "....kkkkkkkk...."),
    "undead_screech": ("..k...kii..", ".....k..kvi", "..k.i.k..kv", "...k.i.k.kv", "...k.i.k.kv",
                     "..k.i.k..kv", ".....k..kvi", "..k...kii.."),
    "undead_blood": ("..x..xxxx..", ".x.xxxPPxx.", "x..xxPPvPxx", ".xxxxPvvvPx", "x..xxPPvPxx", ".x.xxxPPxx.", "..x..xxxx.."),
    "demon_arrow": ("kk...............", ".kkkkkkkkkkkkro..", "kaaaaaaaaaaakoyYo", ".kkkkkkkkkkkkro..", "kk..............."),
    "demon_rune": ("..oooo..", ".oy..yo.", "oy.rr.yo", "o.r..r.o", "o.r..r.o", "oy.rr.yo", ".oy..yo.", "..oooo.."),
    "demon_ash": ("..s.kkkk...", ".s.kssrrk..", "s.kssroook.", ".sksroyyYok", "s.ksroyYYok", ".sksroyyYok", "s.kssroook.",
                  ".s.kssrrk..", "..s.kkkk..."),
    "demon_sun": ("...r.rr...", ".rrooooor.", ".rokkkkoor", "rokkkkkkor", ".okkkkkkoy", "rokkkkkkoy", "rokkkkkkor", ".rokkkkoor",
                  ".rrooooor.", "...r.rr..."),
    "demon_knife": (".kk.........", "kbnkkkkkkk..", "kbnkWvvvvWkk", "kbnkSWWWWkk.", ".kk.kkkkk..."),
    "dwarf_bomb": ("...yo..", "...kk..", ".kkkkk.", "kksskkk", "kkskkkk", "kkkkkkk", ".kkkkk."),
}
INK = {"k": OUTLINE, "y": (0xFF, 0xE0, 0x7A), "o": (0xF0, 0x8A, 0x30), "W": (0xC4, 0xC1, 0xBA),
       "i": (0xF3, 0xEA, 0xD6), "w": (0xC9, 0xA2, 0x6B), "Y": (0xFF, 0xF6, 0xC8), "r": (0xD8, 0x42, 0x1C),
       "t": (0x1E, 0x7A, 0x5E), "g": (0x46, 0xBE, 0x8E), "m": (0xCE, 0xF6, 0xDC), "p": (0x9A, 0x8F, 0x84),
       "v": (0xFF, 0xFF, 0xFF), "b": (0x7A, 0x56, 0x2C), "n": (0xA8, 0x80, 0x48), "d": (0x54, 0x38, 0x1C),
       "a": (0xE4, 0xB8, 0x58), "x": (0xB4, 0x16, 0x3C), "P": (0xFF, 0x6A, 0x8A),
       "c": (0xB5, 0x52, 0x22), "s": (0x56, 0x54, 0x4F), "S": (0x87, 0x85, 0x80)}


def draw_shots():
    for name, rows in SHOTS.items():
        folder = os.path.join(ART, name.partition("_")[0] + "_shots")
        os.makedirs(folder, exist_ok=True)
        dots = [INK[c] + (255,) if c in INK else CLEAR for row in rows for c in row]
        write_png(os.path.join(folder, name + ".png"), Image(len(rows[0]), len(rows), dots))


# ----- one unit -------------------------------------------------------------------------

def build(name):
    unit = UNITS[name]
    folder = os.path.join(ART, name)
    def raw(owner, clip):
        return frames_of(os.path.join(ART, owner, f"{owner}_{clip}_raw.png"))
    still = raw(name, "still")[0]
    clips = {}
    for clip, picks in unit.clips.items():
        frames = raw(name, clip)
        clips[clip] = [without_specks(frames[i]) for i in picks]
    if "death" in clips:
        clips["death"] = lying(clips["death"], unit.ground, name in ("human_glider", "human_trebuchet", "dwarf_zeppelin"))

    if name == "undead_laborer":
        clips["move"] = without_trail(with_steady_eye(clips["move"], still))
        for f in clips["attack"][5:7]:       # a spark on the ground that touches the foot
            for x, y in f.opaque():
                if x >= 58 and y >= 86:
                    put(f, x, y, CLEAR)
        clips["attack"][5:7] = with_steady_eye(clips["attack"][5:7], still, 67)
        clips["attack"] = without_trail(clips["attack"])

    if name in MACHINES:
        clips["move"] = driving(still)
        clips["idle"] = [rattled(still) if i % 4 >= 2 else copy(still) for i in range(8)]
        if name in ("dwarf_chassis", "dwarf_flamer"):
            smoke = clips.pop("smoke", None) or raw("dwarf_chassis", "smoke")
            origin = raw("dwarf_chassis", "still")[0]
            dx = (min(x for x, y in still.opaque() if y >= 86) - min(x for x, y in origin.opaque() if y >= 86))
            clips["move"] = with_smoke(clips["move"], smoke, still, dx)
        if name == "dwarf_flamer":
            clips["attack"] = cooled(clips["attack"], still)
    elif "move" in clips:
        moved = [shifted(f, -head_shift(still, f), 0) for f in clips["move"]]
        low = max(y for f in moved for _, y in f.opaque())
        clips["move"] = [shifted(f, 0, unit.ground - low) for f in moved]
    if name == "dwarf_zeppelin":
        clips["fly"] = without_bomb(clips["attack"])
    if name == "dwarf_miner":
        for clip in ("idle", "move"):
            for cargo in CARGO:
                clips[f"{clip}_{cargo}"] = loaded(clips[clip], cargo)
            clips[clip] = loaded(clips[clip], None)
    if name in BASKETS:
        for clip in ("idle", "move"):
            for cargo in CARGO:
                clips[f"{clip}_{cargo}"] = heaped(name, clips[clip], still, cargo)
    if name in ("demon_binder", "demon_chain"):
        still = gray_skin([still])[0]
        clips = {clip: gray_skin(frames) for clip, frames in clips.items()}
    if name in SHOOTERS:
        clips["attack"] = without_shot(clips["attack"], still)
    if name in CUTS:
        i, column, top, low = CUTS[name]
        f = clips["attack"][i]
        clips["attack"][i] = Image(f.width, f.height, [CLEAR if n % f.width >= column and top <= n // f.width <= low else p
                                                       for n, p in enumerate(f.pixels)])
    if name == "fae_water":
        clips["attack"][5] = pointed(clips["attack"][5], 76, 88)

    # The colors of the cargo come on top of the unit's own: only who gathers has them.
    extra = {c: c for steps in CARGO.values() for c in steps} if name in GATHERERS else {}
    plain = [f for clip, frames in clips.items() if clip.partition("_")[2] not in CARGO and clip != "death" for f in frames]
    table = palette_map(name, [still] + plain, MACHINE_BLUES if name in MACHINES else None)
    # Who falls keeps the colors of who stood: a new shade takes the place of the nearest one.
    known = list(table.items())
    for c in {p[:3] for f in clips.get("death", ()) for p in f.pixels if p[3]} - table.keys():
        table[c] = min(known, key=lambda k: far(oklab(c), oklab(k[0])))[1]
    for steps in clips.values():
        for f in steps:
            for p in f.pixels:
                if p[3] and p[:3] not in table:
                    table[p[:3]] = extra.get(p[:3], OUTLINE)
    write_png(os.path.join(folder, f"{name}_still.png"), recolor(still, table))
    write_png(os.path.join(folder, f"{name}_icon.png"), icon(recolor(still, table)))
    for clip, frames in clips.items():
        sheet = join_row([recolor(f, table) for f in frames])
        write_png(os.path.join(folder, f"{name}_{clip}.png"), sheet)
        write_png(os.path.join(folder, f"{name}_{clip}_red.png"), red(sheet))
        measure(name, clip, frames, table)


def build_fall_by_palette(name):
    """The other sheets of these two come from sprite_sheet.py, with a palette chosen by hand."""
    folder = os.path.join(ART, name)
    snapper = Snapper(read_palette(name))
    frames = lying(frames_of(os.path.join(folder, f"{name}_death_raw.png")), None, False)
    sheet = join_row([snapper.snap(f) for f in frames])
    write_png(os.path.join(folder, f"{name}_death.png"), sheet)
    write_png(os.path.join(folder, f"{name}_death_red.png"), red(sheet))


def measure(name, clip, frames, table):
    colors = {table[p[:3]] for f in frames for p in f.pixels if p[3]}
    team = sum(table[p[:3]] in BLUE for f in frames for p in f.pixels if p[3])
    dots = sum(bool(p[3]) for f in frames for p in f.pixels)
    size = frames[0].width
    edge = sum(x in (0, size - 1) or y in (0, size - 1) for f in frames for x, y in f.opaque())
    print(f"{name:18}{clip:11}{len(frames):3} frames {len(colors):3} colors  team {100 * team / dots:4.1f}%  edge {edge}")


def main(names):
    unknown = [n for n in names if n not in UNITS]
    if unknown:
        sys.exit(f"no such unit: {', '.join(unknown)}")
    draw_shots()
    for name in ("orc_warrior", "pegasus"):
        build_fall_by_palette(name)
    for name in names or sorted(UNITS, key=natural_key):
        build(name)


if __name__ == "__main__":
    main(sys.argv[1:])
