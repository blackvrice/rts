#!/usr/bin/env python3
"""Builds the game pictures of buildings from the raw pictures PixelLab gave.

  py scripts/building_sheets.py                all buildings
  py scripts/building_sheets.py human_capital  only these

Reads art/<people>_buildings/<building>_raw.png and writes <building>_blue.png and <building>_red.png next to it.
The grass and the slab most pictures stand on are taken away here, since the game has a ground of its own.
Colors follow the units: the outline, three team colors and 12 of its own (docs/22-ART-ROSTER.md).
"""
import collections
import os
import sys

from sprite_sheet import CLEAR, Image, natural_key, oklab, read_png, write_png
from unit_sheets import ART, CARGO, OUTLINE, copy, is_fae_blue, palette_map, put, recolor, red, without_specks

# The violets of a mana vein. The light one of CARGO would count as team blue.
CRYSTAL = CARGO["mana"][:2] + ((0xE8, 0xCC, 0xFF),)

# The water of the element well: green, so that it is no team color.
WATER = ((0x2A, 0x7A, 0x5C), (0x4F, 0xB5, 0x8C), (0xB4, 0xF0, 0xCC))

VIOLET = ("human_refinery", "dwarf_steam_drill", "fae_mana_spring", "monster_crystal_pit",
          "undead_soul_well", "demon_abyss_mine")                             # these have crystals

LOW = 14                         # rows above the ground in which grass grows

# drop: the first row that goes away as a whole. grass: from this row on, green dots are cleared; above it
# they are blades in front of the wall and take the color over them. None: there is no grass, green is paint. left, right: the columns of the wall.
Base = collections.namedtuple("Base", "drop grass left right")
BUILDINGS = {
    "human_capital": Base(72, 72, 0, 87),
    "human_quarters": Base(48, 48, 0, 47),
    "human_muster": Base(52, 52, 2, 61),
    "human_drill_yard": Base(55, 55, 1, 62),
    "human_armory": Base(58, 58, 6, 57),
    "human_post": Base(54, 54, 7, 56),
    "human_academy": Base(59, 53, 6, 57),
    "human_refinery": Base(41, 41, 4, 43),
    "human_smithy": Base(41, 41, 6, 41),
    "human_spire": Base(58, 51, 8, 30),
    "dwarf_mountain_gate": Base(56, 56, 2, 85),
    "dwarf_miner_lodge": Base(48, 48, 0, 47),
    "dwarf_gate_guard": Base(64, 64, 0, 63),
    "dwarf_steam_drill": Base(52, 52, 0, 47),
    "dwarf_foundry": Base(57, 57, 5, 57),
    "dwarf_refit_bay": Base(64, 64, 0, 63),
    "dwarf_rune_forge": Base(39, 39, 0, 47),
    "dwarf_boiler_house": Base(60, 60, 0, 63),
    "dwarf_airship_dock": Base(64, 64, 0, 63),
    "dwarf_engineering_lab": Base(58, 58, 0, 43),
    "fae_world_tree": Base(64, 64, 0, 87),
    "fae_resonance_stone": Base(40, 40, 0, 47),
    "fae_mana_spring": Base(38, 32, 4, 43),
    "fae_moon_post": Base(64, 64, 0, 63),
    "fae_lantern_garden": Base(54, 47, 5, 57),
    "fae_element_well": Base(64, 64, 0, 63),
    "fae_binding_ring": Base(56, 56, 0, 43),
    "fae_cycle_altar": Base(58, 49, 4, 59),
    "fae_life_tree": Base(48, 48, 0, 47),
    "fae_spirit_shrine": Base(60, 60, 0, 43),
    "monster_den": Base(57, 54, 3, 84),
    "monster_larder": Base(48, 48, 0, 47),
    "monster_hunting_ground": Base(48, 40, 2, 61),
    "monster_beast_lair": Base(55, 51, 1, 62),
    "monster_mire": Base(55, 55, 6, 57),
    "monster_rock_nest": Base(58, 50, 2, 61),
    "monster_wind_cliff": Base(59, 54, 6, 57),
    "monster_crystal_pit": Base(41, 41, 3, 44),
    "monster_evolution_nest": Base(48, 48, 0, 47),
    "monster_dragon_altar": Base(57, 50, 2, 41),
    "undead_belfry": Base(64, None, 0, 87),
    "undead_sealed_tomb": Base(48, None, 0, 47),
    "undead_soul_well": Base(42, 32, 6, 42),
    "undead_graveyard": Base(48, 40, 1, 61),
    "undead_dirge_chapel": Base(64, None, 0, 63),
    "undead_bone_setter": Base(55, 55, 4, 60),
    "undead_red_manor": Base(59, 59, 3, 62),
    "undead_bone_smeltery": Base(39, 39, 4, 43),
    "undead_necro_lab": Base(60, None, 0, 43),       # green jars
    "demon_throne": Base(64, None, 0, 87),
    "demon_oath_stele": Base(48, None, 0, 47),
    "demon_abyss_mine": Base(41, 36, 8, 39),
    "demon_pact_archive": Base(64, None, 0, 63),       # green books
    "demon_rift_gate": Base(48, None, 0, 47),
    "demon_wild_hall": Base(53, 50, 4, 59),
    "demon_thorn_court": Base(64, None, 0, 63),
    "demon_ruin_altar": Base(59, 56, 2, 61),
    "demon_hell_furnace": Base(48, None, 0, 47),
    "demon_cathedral": Base(60, None, 0, 43),
}

# Building sites and ruins: <people>_site_<tiles> and <people>_ruin_<tiles>, one for each size of building.
# None: the picture came without grass and slab.
STAGES = {f"{people}_{stage}_{tiles}": None
          for people in ("human", "dwarf", "fae", "monster", "undead", "demon")
          for stage in ("site", "ruin") for tiles in (2, 3, 4)}
STAGES.update({
    "human_site_4": Base(50, 48, 7, 80),
    "human_site_2": Base(31, None, 7, 41),
    "dwarf_site_4": Base(52, None, 13, 77),
    "dwarf_site_3": Base(41, 39, 8, 55),
    "fae_site_2": Base(28, None, 0, 47),
    "monster_site_4": Base(54, 46, 4, 84),
    "monster_site_3": Base(44, 42, 5, 59),
    "monster_site_2": Base(33, 29, 5, 43),
    "demon_site_3": Base(43, None, 4, 60),
})
BUILDINGS.update(STAGES)


def is_green(p):
    return p[3] and p[1] > p[0] + 12 and p[1] > p[2] + 12


def is_dark(p):
    return sum(p[:3]) < 150


def off_the_ground(im, base):
    """The building alone: no grass, no slab, and an outline where they were cut off."""
    def is_grass(p):
        return base.grass is not None and is_green(p)

    def solid(x, y):
        return 0 <= x < im.width and 0 <= y < im.height and im.at(x, y)[3] and not is_grass(im.at(x, y))

    out = copy(im)
    for y in range(max(0, base.drop - LOW), im.height):
        for x in range(im.width):
            p = im.at(x, y)
            if y >= base.drop:
                put(out, x, y, CLEAR)
            elif not base.left <= x <= base.right:
                if y >= base.drop - LOW and (is_grass(p) or is_dark(p)):
                    put(out, x, y, CLEAR)
            elif is_grass(p):
                put(out, x, y, CLEAR if y >= base.grass else out.at(x, y - 1))
            elif base.grass is not None and y >= base.grass and p[3] and is_dark(p) and not all(    # inside a dark gate all are solid
                    solid(x + a, y + b) for a in (-1, 0, 1) for b in (-1, 0, 1)) and not any(
                    solid(x + a, y + b) and not is_dark(im.at(x + a, y + b)) for a in (-1, 0, 1) for b in (-1, 0, 1)):
                put(out, x, y, CLEAR)                     # the outline of the grass
    cut = copy(out)
    for y in range(base.drop - LOW, min(base.drop + 1, im.height)):
        for x in range(im.width):
            if not cut.at(x, y)[3] and cut.at(x, y - 1)[3] and not is_dark(cut.at(x, y - 1)):
                put(out, x, y, OUTLINE + (255,))
    return without_specks(out)


def trimmed(im):
    """Down to the picture. The width stays even, so its middle is a whole dot."""
    xs, ys = zip(*im.opaque())
    left, top, wide = min(xs), min(ys), max(xs) - min(xs) + 1
    out = Image(wide + wide % 2, max(ys) - top + 1)
    for x, y in im.opaque():
        put(out, x - left, y - top, im.at(x, y))
    return out


def touched(name, im):
    """Colors that came out wrong: they are not the team's, or not those of the game."""
    out = copy(im)
    for x, y in im.opaque():
        p = im.at(x, y)
        light, a, b = oklab(p[:3])
        if name in VIOLET and a > 0.06 and b < 0:    # crystals
            haze = name == "dwarf_steam_drill" and light < 0.7 and a < 0.1 and b > -0.1    # a gray glow
            put(out, x, y, CRYSTAL[0 if haze or light < 0.5 else 1 if light < 0.75 else 2] + (255,))
        elif name in ("dwarf_steam_drill", "dwarf_miner_lodge") and light < 0.36 and b < -0.06:    # navy outlines
            put(out, x, y, OUTLINE + (255,))
        elif name == "fae_element_well" and y > 20 and b < 0 and (
                light > 0.3 and is_fae_blue(p[:3], False) or a < -0.02):
            gray = round(light * 250)                                  # the water drop, and the steam of the well
            put(out, x, y, (WATER[0 if light < 0.5 else 1 if light < 0.8 else 2] if x > 44 else (gray,) * 3) + (255,))
        elif name == "fae_cycle_altar" and 34 <= x <= 42 and 30 <= y <= 42 and b < 0.01 and light > 0.3:    # the moon
            put(out, x, y, (round(light * 250),) * 3 + (255,))
        elif name == "fae_life_tree" and not all(                      # came without an outline
                0 <= x + i < im.width and 0 <= y + j < im.height and im.at(x + i, y + j)[3]
                for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1))):
            put(out, x, y, OUTLINE + (255,))
        elif name == "monster_larder" and 22 <= x <= 32 and 13 <= y <= 23 and is_fae_blue(p[:3], False):    # fish
            put(out, x, y, (round(light * 220),) * 3 + (255,))
        elif (name == "monster_hunting_ground" and y > 33 and (
                is_fae_blue(p[:3], False) or is_dark(p) and not 3 < x < 49)
              or name == "monster_rock_nest" and y > 48 and (is_fae_blue(p[:3], False) or y > 51 and not 1 < x < 57)):
            put(out, x, y, CLEAR)                                      # weeds and what is left of their outline
        elif name == "monster_site_4" and 24 < x < 56 and y > 47:     # the path to the gate
            put(out, x, y, CLEAR)
        elif name == "monster_site_4" and p[0] > 180 and p[1] < 70:   # a red patch on the hide of both teams
            put(out, x, y, (0x8A, 0x5A, 0x24, 255))
        elif name == "human_refinery" and y > 16 and is_fae_blue(p[:3], False):    # bluish stone
            put(out, x, y, (round(light * 200),) * 3 + (255,))
        elif name == "undead_red_manor" and p[0] > 130 and p[1] < 40:  # crimson looked like the red team's cloth
            put(out, x, y, (0x82, 0x34, 0x24, 255))
        elif name in ("human_spire", "human_capital") and is_green(p):  # green threads on the banner
            put(out, x, y, (0xF0, 0xB8, 0x30, 255))
    return out


def build(name):
    path = os.path.join(ART, name.split("_")[0] + "_buildings", name)
    raw = read_png(path + "_raw.png")
    raw = Image(raw.width, raw.height, [p if p[3] >= 128 else CLEAR for p in raw.pixels])
    base = BUILDINGS[name]
    im = touched(name, trimmed(off_the_ground(raw, base) if base else without_specks(raw)))
    blue = recolor(im, palette_map(name, [im]))
    write_png(path + "_blue.png", blue)
    write_png(path + "_red.png", red(blue))
    dots = [im.at(x, y) for x, y in im.opaque()]
    print(f"{name:20} {im.width}x{im.height}  "
          f"team {100 * sum(is_fae_blue(p[:3], False) for p in dots) / len(dots):.0f}%")


def main(names):
    unknown = [n for n in names if n not in BUILDINGS]
    if unknown:
        sys.exit(f"no such building: {', '.join(unknown)}")
    for name in names or sorted(BUILDINGS, key=natural_key):
        build(name)


if __name__ == "__main__":
    main(sys.argv[1:])
