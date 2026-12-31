#!/usr/bin/env python3
"""Generates data/maps/portfolio.json: a showcase scenario tuned for the
portfolio video (base -> ridge/canyon pathfinding -> central battle -> assault
on the enemy base in the opposite corner).

Re-run after editing layout: python scripts/gen_portfolio_map.py
Coordinates: world units are pixels; tile = 32px; map is 128x128 tiles (4096px).
Walls are authored in TILE space and filled here into blockedTiles.
"""
import json
import os

TILE = 32
W = H = 128                      # tiles
WORLD = W * TILE                 # 4096 px

blocked = set()


def wall(x0, y0, x1, y1, gaps=()):
    """Fill an inclusive tile rectangle, skipping any [gx0, gx1] x-gap (or
    [gy0, gy1] when the wall is vertical) so a chokepoint stays passable."""
    for ty in range(y0, y1 + 1):
        for tx in range(x0, x1 + 1):
            in_gap = False
            for g in gaps:
                axis, lo, hi = g
                v = tx if axis == "x" else ty
                if lo <= v <= hi:
                    in_gap = True
                    break
            if not in_gap:
                blocked.add((tx, ty))


# --- Pathfinding barriers between the player base (bottom-left) and the field.
# Lower ridge just above the player base: one central pass funnels the army out.
wall(17, 94, 75, 96, gaps=[("x", 47, 52)])
# Vertical spur near the centre so routes must weave, not go straight.
wall(63, 64, 65, 91)
# Mid ridge between the centre and the enemy side: pass offset from the lower one.
wall(52, 60, 107, 62, gaps=[("x", 75, 81)])
# Canyon mouth right before the enemy base: tight chokepoint for the final push.
wall(99, 35, 101, 58, gaps=[("y", 48, 52)])
wall(107, 35, 109, 58, gaps=[("y", 48, 52)])
# A few scattered boulders in the open field for obvious avoidance on camera.
for bx, by in [(75, 75), (87, 72), (55, 80), (82, 84), (70, 87)]:
    wall(bx, by, bx + 1, by + 1)

# --- Entities (world pixels) -------------------------------------------------
buildings = [
    # Player base, bottom-left.
    {"start_role": "main_building", "team": "player", "x": 720, "y": 3360},
    {"type": "barracks",  "team": "player", "x": 1088, "y": 3360},
    {"type": "house",     "team": "player", "x": 976, "y": 3168},
    # Enemy base, top-right (the assault objective).
    {"start_role": "main_building", "team": "enemy",  "x": 3360, "y": 640},
    {"type": "barracks",  "team": "enemy",  "x": 2976, "y": 640},
    {"type": "barracks",  "team": "enemy",  "x": 3360, "y": 1024},
    {"type": "house",     "team": "enemy",  "x": 2736, "y": 512},
    {"type": "house",     "team": "enemy",  "x": 2736, "y": 672},
]

units = [
    # Player workers (resource demo).
    {"start_role": "worker", "team": "player", "x": 480, "y": 3296},
    {"start_role": "worker", "team": "player", "x": 544, "y": 3296},
    {"start_role": "worker", "team": "player", "x": 480, "y": 3424},
    {"start_role": "worker", "team": "player", "x": 544, "y": 3424},
    # Player starting army (selection / control / combat demo).
    {"type": "warrior", "team": "player", "x": 720,  "y": 3520},
    {"type": "warrior", "team": "player", "x": 784,  "y": 3520},
    {"type": "warrior", "team": "player", "x": 848,  "y": 3520},
    {"type": "warrior", "team": "player", "x": 912,  "y": 3520},
    {"type": "archer",  "team": "player", "x": 720,  "y": 3600},
    {"type": "archer",  "team": "player", "x": 800,  "y": 3600},
    {"type": "archer",  "team": "player", "x": 880,  "y": 3600},
    {"type": "knight",  "team": "player", "x": 1000, "y": 3520},
    {"type": "knight",  "team": "player", "x": 1064, "y": 3520},
    # Enemy scouting patrol near the centre (first contact, ~1:20 beat).
    {"type": "warrior", "team": "enemy", "x": 2200, "y": 1640},
    {"type": "archer",  "team": "enemy", "x": 2264, "y": 1640},
    # Enemy workers.
    {"start_role": "worker", "team": "enemy", "x": 3560, "y": 560},
    {"start_role": "worker", "team": "enemy", "x": 3616, "y": 640},
    {"start_role": "worker", "team": "enemy", "x": 3560, "y": 720},
    # Enemy garrison (final large-scale battle).
    {"type": "warrior", "team": "enemy", "x": 3260, "y": 820},
    {"type": "warrior", "team": "enemy", "x": 3324, "y": 820},
    {"type": "warrior", "team": "enemy", "x": 3388, "y": 820},
    {"type": "warrior", "team": "enemy", "x": 3452, "y": 820},
    {"type": "archer",  "team": "enemy", "x": 3260, "y": 900},
    {"type": "archer",  "team": "enemy", "x": 3340, "y": 900},
    {"type": "archer",  "team": "enemy", "x": 3420, "y": 900},
    {"type": "knight",  "team": "enemy", "x": 3560, "y": 900},
    {"type": "mage",    "team": "enemy", "x": 3624, "y": 900},
    {"type": "mage",    "team": "enemy", "x": 3688, "y": 900},
]

resources = [
    # Player base: gold and two mana veins.
    {"type": "gold", "x": 288, "y": 3200},
    {"type": "gold", "x": 288, "y": 3360},
    {"type": "gold", "x": 288, "y": 3520},
    {"type": "gold", "x": 96, "y": 3200},
    {"type": "gold", "x": 96, "y": 3360},
    {"type": "gold", "x": 96, "y": 3520},
    {"type": "mana", "x": 608, "y": 3712},
    {"type": "mana", "x": 832, "y": 3712},
    # Contested centre expansion (mid-game economy + objective to fight over).
    {"type": "gold", "x": 2304, "y": 2240},
    {"type": "gold", "x": 2496, "y": 2240},
    {"type": "mana", "x": 2496, "y": 2112},
    {"type": "mana", "x": 2720, "y": 2112},
    # Enemy base economy.
    {"type": "gold", "x": 3792, "y": 480},
    {"type": "gold", "x": 3792, "y": 640},
    {"type": "gold", "x": 3792, "y": 800},
    {"type": "gold", "x": 3984, "y": 480},
    {"type": "gold", "x": 3984, "y": 640},
    {"type": "gold", "x": 3984, "y": 800},
    {"type": "mana", "x": 3248, "y": 288},
    {"type": "mana", "x": 3472, "y": 288},
]


def footprint_tiles(width_t, height_t, px, py):
    """As GameWorld::rebuildStructureOccupancy marks them."""
    left, top = px // TILE - width_t // 2, py // TILE - height_t // 2
    return [(tx, ty) for ty in range(top, top + height_t) for tx in range(left, left + width_t)]


# --- Validation: no entity footprint should sit on a blocked tile -----------
FOOT = {"main_building": (8, 4), "barracks": (6, 4), "house": (4, 2),  # the largest of any race
        "gold": (4, 2), "mana": (4, 2)}
problems = []
taken = set()
for e in buildings + resources:
    fw, fh = FOOT[e.get("start_role") or e["type"]]
    for t in footprint_tiles(fw, fh, e["x"], e["y"]):
        if t in blocked or t in taken:
            problems.append((e, t))
        taken.add(t)
for u in units:
    t = (u["x"] // TILE, u["y"] // TILE)
    if t in blocked or t in taken:
        problems.append((u, t))
for e in buildings + units + resources:
    if not (0 <= e["x"] < WORLD and 0 <= e["y"] < WORLD):
        problems.append((e, "out-of-bounds"))

if problems:
    print("VALIDATION PROBLEMS:")
    for p in problems:
        print("  ", p)
    raise SystemExit(1)

START_RES = {"player": {"gold": 350, "mana": 100},
             "enemy":  {"gold": 600, "mana": 200}}

maps_dir = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", "data", "maps"))

doc = {
    "_comment": "Portfolio showcase scenario (auto-generated by scripts/gen_portfolio_map.py). "
                "Player base bottom-left, enemy base top-right; canyon chokepoints "
                "between them for the pathfinding demo. Edit the script, not this file.",
    "width": W,
    "height": H,
    "tileSize": TILE,
    "startResources": START_RES,
    "buildings": buildings,
    "units": units,
    "resources": resources,
    "blockedTiles": [[x, y] for (x, y) in sorted(blocked)],
}

json_path = os.path.join(maps_dir, "portfolio.json")
with open(json_path, "w", encoding="utf-8") as f:
    json.dump(doc, f, indent=2)
    f.write("\n")


def write_tmx():
    """Emit a Tiled .tmx with the same scenario: a CSV 'collision' tile layer
    (1 = blocked) plus a point-object group (class building/unit/resource with
    kind/team properties), matching what core/map/MapLoader's TMX path reads.
    A tiny embedded tileset (firstgid=1) keeps Tiled happy; tmxlite only stores
    the image path and never opens it, so the placeholder source is harmless."""
    # Collision CSV: one row per grid line, 1 for blocked cells.
    rows = []
    for y in range(H):
        rows.append(",".join("1" if (x, y) in blocked else "0" for x in range(W)))
    csv_body = ",\n".join(rows)

    obj_lines = []
    oid = 1

    def emit(cls, x, y, props):
        nonlocal oid
        obj_lines.append(f'  <object id="{oid}" class="{cls}" x="{x}" y="{y}">')
        obj_lines.append('   <properties>')
        for k, v in props:
            obj_lines.append(f'    <property name="{k}" value="{v}"/>')
        obj_lines.append('   </properties>')
        obj_lines.append('   <point/>')
        obj_lines.append('  </object>')
        oid += 1

    def named(e):
        return ("start_role", e["start_role"]) if "start_role" in e else ("kind", e["type"])

    for b in buildings:
        emit("building", b["x"], b["y"], [named(b), ("team", b["team"])])
    for u in units:
        emit("unit", u["x"], u["y"], [named(u), ("team", u["team"])])
    for r in resources:
        emit("resource", r["x"], r["y"], [("kind", r["type"])])

    next_object_id = oid
    sr = START_RES
    tmx = f'''<?xml version="1.0" encoding="UTF-8"?>
<!-- Portfolio showcase scenario (auto-generated by scripts/gen_portfolio_map.py).
     Edit the script and re-run, not this file. Object class = building|unit|resource;
     "kind"/"team" are custom properties. The "collision" tile layer marks blocked
     cells (any non-zero tile). -->
<map version="1.10" tiledversion="1.10.2" orientation="orthogonal" renderorder="right-down" width="{W}" height="{H}" tilewidth="{TILE}" tileheight="{TILE}" infinite="0" nextlayerid="3" nextobjectid="{next_object_id}">
 <properties>
  <property name="playerGold" type="int" value="{sr['player']['gold']}"/>
  <property name="playerMana" type="int" value="{sr['player']['mana']}"/>
  <property name="enemyGold" type="int" value="{sr['enemy']['gold']}"/>
  <property name="enemyMana" type="int" value="{sr['enemy']['mana']}"/>
 </properties>
 <tileset firstgid="1" name="collision" tilewidth="{TILE}" tileheight="{TILE}" tilecount="1" columns="1">
  <image source="collision.png" width="{TILE}" height="{TILE}"/>
 </tileset>
 <layer id="1" name="collision" width="{W}" height="{H}">
  <data encoding="csv">
{csv_body}
</data>
 </layer>
 <objectgroup id="2" name="objects">
{chr(10).join(obj_lines)}
 </objectgroup>
</map>
'''
    tmx_path = os.path.join(maps_dir, "portfolio.tmx")
    with open(tmx_path, "w", encoding="utf-8") as f:
        f.write(tmx)
    return tmx_path


tmx_path = write_tmx()

print(f"wrote {json_path}")
print(f"wrote {tmx_path}")
print(f"  buildings={len(buildings)} units={len(units)} resources={len(resources)} "
      f"blockedTiles={len(blocked)}")
