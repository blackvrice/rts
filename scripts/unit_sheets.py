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

from sprite_sheet import (CLEAR, MIN_TEAM_CHROMA, OTHER_TEAMS, TEAM_COLORS, Image, join_row, natural_key, oklab,
                          read_png, write_png)

ART = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "art")
OUTLINE = (0x2B, 0x1D, 0x16)
OWN_COLORS = 12
BLUE = [tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) for c in TEAM_COLORS]
MIN_SPECK = 4                    # smaller groups of dots that hang in the air are noise

# Frames of the raw sheet that are used, in this order. Loops start where the legs come around again.
Unit = collections.namedtuple("Unit", "clips ground", defaults=(88,))
ALL = tuple(range(8))
UNITS = {
    "dwarf_miner": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL}),
    "dwarf_surveyor": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL}),
    "dwarf_bulwark": Unit({"idle": ALL, "move": range(2, 11), "attack": ALL}),
    "dwarf_musketeer": Unit({"idle": ALL, "move": range(3, 9), "attack": ALL}),
    "dwarf_fitter": Unit({"idle": ALL, "move": range(4, 12), "attack": ALL}),
    "dwarf_rune_golem": Unit({"idle": ALL, "move": range(1, 12), "attack": ALL}),
    "dwarf_chassis": Unit({"attack": ALL, "smoke": ALL}),
    "dwarf_flamer": Unit({"attack": ALL}),
    "dwarf_flak": Unit({"attack": (0, 0, 2, 3, 4, 5, 6, 7)}),     # frame 1 is gold all over
    "dwarf_howitzer": Unit({"attack": ALL}),
    "dwarf_zeppelin": Unit({"attack": ALL}, None),
    "dwarf_clockhawk": Unit({"fly": ALL, "attack": ALL}, None),
}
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


def without_specks(im):
    out = copy(im)
    for group in groups(im):
        if len(group) < MIN_SPECK:
            for x, y in group:
                put(out, x, y, CLEAR)
    return out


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


def palette_map(frames, blues=None):
    counts = collections.Counter(p[:3] for f in frames for p in f.pixels if p[3])
    blue = {c: n for c, n in counts.items() if is_team_blue(c)}
    dark = {c for c in counts if oklab(c)[0] < 0.24 and c not in blue}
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
    "dwarf_bomb": ("...yo..", "...kk..", ".kkkkk.", "kksskkk", "kkskkkk", "kkkkkkk", ".kkkkk."),
}
INK = {"k": OUTLINE, "y": (0xFF, 0xE0, 0x7A), "o": (0xF0, 0x8A, 0x30), "W": (0xC4, 0xC1, 0xBA),
       "c": (0xB5, 0x52, 0x22), "s": (0x56, 0x54, 0x4F), "S": (0x87, 0x85, 0x80)}


def draw_shots():
    os.makedirs(os.path.join(ART, "dwarf_shots"), exist_ok=True)
    for name, rows in SHOTS.items():
        dots = [INK[c] + (255,) if c in INK else CLEAR for row in rows for c in row]
        write_png(os.path.join(ART, "dwarf_shots", name + ".png"), Image(len(rows[0]), len(rows), dots))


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

    # The colors of the cargo come on top of the unit's own: only the miner has them.
    extra = {c: c for steps in CARGO.values() for c in steps} if name == "dwarf_miner" else {}
    plain = [f for clip, frames in clips.items() if clip.partition("_")[2] not in CARGO for f in frames]
    table = palette_map([still] + plain, MACHINE_BLUES if name in MACHINES else None)
    for steps in clips.values():
        for f in steps:
            for p in f.pixels:
                if p[3] and p[:3] not in table and p[:3] in extra:
                    table[p[:3]] = p[:3]
    write_png(os.path.join(folder, f"{name}_still.png"), recolor(still, table))
    write_png(os.path.join(folder, f"{name}_icon.png"), icon(recolor(still, table)))
    for clip, frames in clips.items():
        sheet = join_row([recolor(f, table) for f in frames])
        write_png(os.path.join(folder, f"{name}_{clip}.png"), sheet)
        write_png(os.path.join(folder, f"{name}_{clip}_red.png"), red(sheet))
        measure(name, clip, frames, table)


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
    for name in names or sorted(UNITS, key=natural_key):
        build(name)


if __name__ == "__main__":
    main(sys.argv[1:])
