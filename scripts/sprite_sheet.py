#!/usr/bin/env python3
"""Turns generated pixel art into the sheets the game reads, and measures them.

The game reads one horizontal row of equally sized frames. The numbers below are the
unit spec of docs/15-RACE-DESIGN.md 7.1, docs/16-ART-TEST-ORC-WARRIOR.md and, for units that
fly, docs/18-ART-TEST-PEGASUS.md.

  place  put a still on the canvas with its feet on the anchor (never resizes)
  make   frames, a folder of frames, a grid or a row -> one row, palette colors only
  check  measure finished sheets; exit code 1 when one fails

  py scripts/sprite_sheet.py place still.png orc_warrior_still.png
  py scripts/sprite_sheet.py make attack frames/ orc_warrior_attack.png
  py scripts/sprite_sheet.py check orc_warrior_idle.png orc_warrior_attack.png
  py scripts/sprite_sheet.py make fly frames/ pegasus_fly.png --still pegasus_still.png --palette pegasus

Only the standard library is used, so there is nothing to install.
"""
import argparse
import collections
import functools
import os
import re
import struct
import sys
import zlib

# canvas: frame size in art pixels. foot_x, foot_y: middle between the feet, and the line they stand on.
# height: head to feet, without the weapon.
Spec = collections.namedtuple("Spec", "canvas foot_x foot_y height")
SOLDIER = Spec(96, 48, 88, (42, 50))
# Hooves or claws hang in the air: foot_x is the middle of all of them, foot_y the line under the
# lowest. The height goes up to the tip of the raised wing.
FLYER = Spec(128, 64, 104, (60, 72))
DISPLAY_SCALE = 2                # whole numbers only, or the pixels turn uneven
HEAD_SHARE = 0.4                 # SD proportions: the head is 40% of the height
FOOT_ZONE = 16                   # feet are looked for this far around foot_x
FOOT_ROWS = 5                    # rows of the first frame that are followed as "the feet"
FOOT_SEARCH = 8                  # how far up and down they are followed
FOOT_MATCH = 0.7                 # share of their pixels that has to be found again
MAX_COLORS = 16
TEAM_COLORS = ("2A5685", "3F7FBF", "7FB2E0")
# Same three steps for the other teams. Red is kept away from the orange of the skin colors.
OTHER_TEAMS = {"red": ("8E2436", "D23C48", "F28A86")}
MIN_TEAM_SHARE = 0.20
MIN_TEAM_CHROMA = 0.07           # OKLab: steel measured up to 0.058, blue cloth from 0.080
MAX_FEET_SPREAD = 1
MAX_HEAD_DRIFT = 2
BODY_SEARCH = (6, 12)            # how far sideways and up or down the body of a flyer is followed
BODY_MATCH = 0.55                # share of its front half that has to be found again: 0.60 or more, at a wrong place 0.49
MAX_BOB = 6                      # rise and fall of a flyer's body with its wings. The game adds a little more
FAR_COLOR = 0.12                 # OKLab distance: farther than this is another color, not a shade
MAX_FAR_SHARE = 0.05
LOOP_SECONDS = {"idle": 8 / 6, "move": 8 / 12, "attack": 0.8, "fly": 1.0}
PALETTE_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sprite_palettes")

CLEAR = (0, 0, 0, 0)


class SpriteError(Exception):
    """A problem with the input that the person running the tool has to solve."""


# ----- images ---------------------------------------------------------------------------

class Image:
    """RGBA pixels, row by row."""

    def __init__(self, width, height, pixels=None):
        self.width, self.height = width, height
        self.pixels = pixels if pixels is not None else [CLEAR] * (width * height)

    def at(self, x, y):
        return self.pixels[y * self.width + x]

    def crop(self, x0, y0, width, height):
        rows = (self.pixels[y * self.width + x0:y * self.width + x0 + width]
                for y in range(y0, y0 + height))
        return Image(width, height, [p for row in rows for p in row])

    def opaque(self):
        """Coordinates of every visible pixel."""
        width = self.width
        return [(i % width, i // width) for i, p in enumerate(self.pixels) if p[3]]


def read_png(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SpriteError(f"{path}: PNG가 아닙니다. JPG나 화면 캡처는 색이 섞여 쓸 수 없습니다")
    pos, idat, plte, trns, header = 8, b"", b"", b"", None
    while pos + 8 <= len(data):
        size, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + size]
        pos += size + 12
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            plte = body
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    if header is None:
        raise SpriteError(f"{path}: PNG 머리글이 없습니다")
    width, height, depth, color, _, _, interlace = header
    if interlace:
        raise SpriteError(f"{path}: 인터레이스 PNG는 읽지 못합니다. 일반 PNG로 다시 저장하십시오")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color]
    try:
        raw = zlib.decompress(idat)
    except zlib.error as e:
        raise SpriteError(f"{path}: 파일이 깨졌습니다 ({e})") from e
    stride = (width * channels * depth + 7) // 8
    if len(raw) < (stride + 1) * height:
        raise SpriteError(f"{path}: 파일이 중간에 끊겼습니다")
    step = max(1, channels * depth // 8)
    pixels, previous = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        line = bytearray(raw[start + 1:start + 1 + stride])
        unfilter(raw[start], line, previous, step)
        previous = line
        pixels += row_pixels(line, width, channels, depth, color, plte, trns)
    # Invisible pixels may still carry a color, which would hide that art was enlarged.
    return Image(width, height, [p if p[3] else CLEAR for p in pixels])


def unfilter(kind, line, above, step):
    """Undoes a PNG row filter in place."""
    for i in range(len(line)):
        left = line[i - step] if i >= step else 0
        up = above[i]
        if kind == 1:
            line[i] = (line[i] + left) & 255
        elif kind == 2:
            line[i] = (line[i] + up) & 255
        elif kind == 3:
            line[i] = (line[i] + (left + up) // 2) & 255
        elif kind == 4:
            corner = above[i - step] if i >= step else 0
            guess = left + up - corner
            near = min((abs(guess - left), 0, left), (abs(guess - up), 1, up),
                       (abs(guess - corner), 2, corner))
            line[i] = (line[i] + near[2]) & 255


def row_pixels(line, width, channels, depth, color, plte, trns):
    top = (1 << depth) - 1
    if depth == 8:
        samples = line
    elif depth == 16:
        samples = struct.unpack(f">{len(line) // 2}H", line)
    else:
        # Packed samples: several pixels share a byte, the leftmost in the high bits.
        per_byte = 8 // depth
        samples = [(line[i // per_byte] >> (8 - depth * (i % per_byte + 1))) & top for i in range(width)]
    if color == 3:
        return [(*plte[v * 3:v * 3 + 3], trns[v] if v < len(trns) else 255) for v in samples]
    # Without an alpha channel tRNS names the one color that is clear. It is compared before the
    # samples are cut to 8 bits: a 16-bit color next to it must stay visible.
    clear = None
    if color in (0, 2) and len(trns) == channels * 2:
        clear = tuple(v & top for v in struct.unpack(f">{channels}H", trns))
    out = []
    for i in range(0, width * channels, channels):
        sample = tuple(samples[i:i + channels])
        values = [v * 255 // top for v in sample]
        if color in (0, 4):
            values[:1] = values[:1] * 3
        if color in (0, 2):
            values.append(0 if sample == clear else 255)
        out.append(tuple(values))
    return out


def write_png(path, image):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    raw = b"".join(b"\0" + bytes(v for p in image.pixels[y * image.width:(y + 1) * image.width] for v in p)
                   for y in range(image.height))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", image.width, image.height, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def shrink_exact(image):
    """Undoes a whole-number enlargement. Returns (image, factor); 1 when it was not enlarged."""
    for k in range(8, 1, -1):
        if image.width % k or image.height % k:
            continue
        w = image.width
        # Enlarged art is made of k x k blocks of one color, everywhere.
        if all(image.pixels[i] == image.pixels[(i // w // k * k) * w + i % w // k * k]
               for i in range(len(image.pixels))):
            small = [image.at(x, y) for y in range(0, image.height, k) for x in range(0, w, k)]
            return Image(w // k, image.height // k, small), k
    return image, 1


# ----- palette --------------------------------------------------------------------------

def read_palette(name):
    """[(palette color, color of the picture that stands for it)]

    A line may name more colors after its own: those of the picture that must become this one where
    the nearest color would be another part, like the middle blue of a cloth turning into its light.
    """
    path = name if os.path.exists(name) else os.path.join(PALETTE_DIR, name + ".hex")
    if not os.path.exists(path):
        raise SpriteError(f"팔레트가 없습니다: {path}")
    with open(path, encoding="utf-8-sig") as f:
        lines = [line.replace("#", "").split() for line in f if line.strip()]
    bad = [code for line in lines for code in line if not re.fullmatch(r"[0-9A-Fa-f]{6}", code)]
    if bad or not lines:
        raise SpriteError(f"{path}: 한 줄에 RRGGBB 하나씩이어야 합니다 ({bad[:3]})")
    if len({line[0] for line in lines}) > MAX_COLORS:
        raise SpriteError(f"{path}: 한 유닛은 {MAX_COLORS}색 이하입니다 ({len({line[0] for line in lines})}색)")
    return [(tuple(bytes.fromhex(line[0])), tuple(bytes.fromhex(code))) for line in lines for code in line]


def load_palette(name):
    return list(dict.fromkeys(color for color, _ in read_palette(name)))


@functools.lru_cache(maxsize=None)
def oklab(rgb):
    """OKLab keeps equal distances looking equally different, so blue-gray iron does not turn blue."""
    r, g, b = ((v / 255 / 12.92) if v <= 10 else ((v / 255 + 0.055) / 1.055) ** 2.4 for v in rgb)
    l = (0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b) ** (1 / 3)
    m = (0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b) ** (1 / 3)
    s = (0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b) ** (1 / 3)
    return (0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
            1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s)


class Snapper:
    """Moves pixels to the nearest palette color and counts what it had to do."""

    def __init__(self, palette):
        """palette: what read_palette returns"""
        self.palette = [(color, oklab(seen)) for color, seen in palette]
        team = {tuple(bytes.fromhex(c)) for c in TEAM_COLORS}
        self.plain = [entry for entry in self.palette if entry[0] not in team] or self.palette
        self.darkest = min(lab[0] for _, lab in self.palette)
        self.cache = {}
        self.pixels = self.changed = self.far = self.half_clear = 0

    def nearest(self, rgb):
        if rgb not in self.cache:
            light, a, b = oklab(rgb)
            # A black outline is a deeper shade of the darkest color, not a color of its own.
            lab = (max(light, self.darkest), a, b)
            # Cold steel is closest to the light team blue, but must not change with the team.
            choices = self.palette if (a * a + b * b) ** 0.5 >= MIN_TEAM_CHROMA else self.plain
            self.cache[rgb] = min((sum((p - q) ** 2 for p, q in zip(lab, other)) ** 0.5, color)
                                  for color, other in choices)
        return self.cache[rgb]

    def snap(self, image):
        out = []
        for r, g, b, a in image.pixels:
            self.half_clear += 0 < a < 255
            if a < 128:
                out.append(CLEAR)
                continue
            distance, color = self.nearest((r, g, b))
            self.pixels += 1
            self.changed += color != (r, g, b)
            self.far += distance > FAR_COLOR
            out.append((*color, 255))
        return Image(image.width, image.height, out)

    def far_share(self):
        return self.far / self.pixels if self.pixels else 0.0


# ----- frames ---------------------------------------------------------------------------

def natural_key(path):
    """frame_2 before frame_10."""
    return [int(p) if p.isdigit() else p.lower() for p in re.split(r"(\d+)", os.path.basename(path))]


def png_paths(inputs):
    """Every file the inputs stand for: folders are replaced by their PNG files, in frame order."""
    paths = []
    for item in inputs:
        if os.path.isdir(item):
            found = [os.path.join(item, n) for n in os.listdir(item) if n.lower().endswith(".png")]
            paths += sorted(found, key=natural_key)
        else:
            paths.append(item)
    if not paths:
        raise SpriteError("PNG 파일이 없습니다")
    return paths


def load_frames(paths, frame_size, canvas):
    """Frames from separate files, a grid or a row. Returns (frames, notes)."""
    images, notes = [], []
    for path in paths:
        if not os.path.exists(path):
            raise SpriteError(f"파일이 없습니다: {path}")
        image, factor = shrink_exact(read_png(path))
        if factor > 1:
            notes.append(f"{os.path.basename(path)}: {factor}배로 확대된 그림을 1배로 되돌림")
        images.append(image)
    if len(images) > 1:
        if len({(i.width, i.height) for i in images}) > 1:
            raise SpriteError("프레임마다 크기가 다릅니다. 같은 크기로 다시 내려받으십시오")
        return images, notes
    sheet = images[0]
    width, height = frame_size or guess_frame_size(sheet, canvas)
    if sheet.width % width or sheet.height % height:
        raise SpriteError(f"시트 {sheet.width}x{sheet.height}가 프레임 {width}x{height}로 나누어지지 않습니다")
    frames = [sheet.crop(x, y, width, height)
              for y in range(0, sheet.height, height) for x in range(0, sheet.width, width)]
    # Grids are filled left to right, top to bottom; the cells left over at the end are empty.
    while frames and not any(p[3] >= 128 for p in frames[-1].pixels):
        frames.pop()
    return frames, notes


def guess_frame_size(sheet, canvas):
    if sheet.width % canvas == 0 and sheet.height % canvas == 0:
        return canvas, canvas
    if sheet.width % sheet.height == 0:
        return sheet.height, sheet.height
    raise SpriteError(f"시트 {sheet.width}x{sheet.height}의 프레임 크기를 알 수 없습니다. "
                      "--frame 64x64 처럼 알려 주십시오")


def foot_anchor(frame):
    """(middle between the feet, line under them) from the lowest four rows of the figure."""
    points = frame.opaque()
    if not points:
        raise SpriteError("첫 프레임이 비어 있습니다")
    bottom = max(y for _, y in points)
    xs = [x for x, y in points if y > bottom - 4]
    return (min(xs) + max(xs) + 1) // 2, bottom + 1


def moved(frame, dx, dy, canvas):
    """The frame on a canvas-sized cell, moved but never resized. Cut-off pixels are an error."""
    out = Image(canvas, canvas)
    for x, y in frame.opaque():
        nx, ny = x + dx, y + dy
        if not (0 <= nx < canvas and 0 <= ny < canvas):
            raise SpriteError(f"그림이 {canvas}x{canvas} 캔버스 밖으로 나갑니다. 줄이지 말고 더 작게 다시 뽑으십시오")
        out.pixels[ny * canvas + nx] = frame.at(x, y)
    return out


def head_center(frame):
    """Middle of the head. The head rows hold no weapon because it is carried below them."""
    points = frame.opaque()
    if not points:
        return None
    top = min(y for _, y in points)
    rows = round(sum(SOLDIER.height) / 2 * HEAD_SHARE)
    xs = [x for x, y in points if y < top + rows]
    return sum(xs) / len(xs)


def body_shifts(still, frames):
    """[(dx, dy) or None]: how far the body of a flyer is from where it is in the still.

    The wings hide the feet and reach above the head, so the front half of the still is laid over
    the frame: head and forelegs are ahead of the wings and drawn the same, whatever the rider does.
    """
    size = still.width
    border = BODY_SEARCH[1] * size  # rows around the frame, so that no move leaves the list
    points = [(border + y * size + x, still.at(x, y)) for x, y in still.opaque() if x >= FLYER.foot_x]
    shifts = []
    for frame in frames:
        pixels = [CLEAR] * border + frame.pixels + [CLEAR] * border
        found, _, dx, dy = max(
            (sum(pixels[i + dy * size + dx] == color for i, color in points), -abs(dx) - abs(dy), dx, dy)
            for dy in range(-BODY_SEARCH[1], BODY_SEARCH[1] + 1) for dx in range(-BODY_SEARCH[0], BODY_SEARCH[0] + 1))
        shifts.append((dx, dy) if found >= len(points) * BODY_MATCH else None)
    return shifts


def lowest_line(frame):
    """Line under the lowest pixel near the middle. The feet, unless something passes below them."""
    ys = [y for x, y in frame.opaque() if abs(x - SOLDIER.foot_x) <= FOOT_ZONE]
    return max(ys) + 1 if ys else None


def feet_lines(frames):
    """Line under the feet of every frame; None where it cannot be told.

    A weapon or its swing trail may pass below the feet. Only then the boots of the first frame
    are searched for: they are redrawn a little in every frame, so this is the weaker measure.
    """
    line = lowest_line(frames[0])
    if line is None:
        return [None] * len(frames)
    boots = {(x, y): frames[0].at(x, y) for x, y in frames[0].opaque()
             if abs(x - SOLDIER.foot_x) <= FOOT_ZONE and y >= line - FOOT_ROWS}
    # The empty row below belongs to the picture, or long boots would match at any height.
    boots.update({(x, line): CLEAR for x, y in list(boots) if y == line - 1})

    def matches(frame, dx, dy):
        return sum(0 <= x + dx < frame.width and 0 <= y + dy < frame.height and alike(frame.at(x + dx, y + dy), color)
                   for (x, y), color in boots.items())

    lines = []
    for frame in frames:
        lowest = lowest_line(frame)
        if lowest is None or lowest <= line + MAX_FEET_SPREAD:
            lines.append(lowest)
            continue
        # Equal matches: the smallest move is the likely one.
        found, _, dy = max((matches(frame, dx, dy), -abs(dy) - abs(dx), dy)
                           for dy in range(-FOOT_SEARCH, FOOT_SEARCH + 1) for dx in range(-2, 3))
        lines.append(line + dy if found >= len(boots) * FOOT_MATCH else None)
    return lines


def alike(a, b):
    if not a[3] or not b[3]:
        return a[3] == b[3]
    return a == b or sum((p - q) ** 2 for p, q in zip(oklab(a[:3]), oklab(b[:3]))) ** 0.5 <= FAR_COLOR


def join_row(frames):
    size = frames[0].width
    row = Image(size * len(frames), size)
    for y in range(size):
        for i, frame in enumerate(frames):
            start = y * row.width + i * size
            row.pixels[start:start + size] = frame.pixels[y * size:(y + 1) * size]
    return row


# ----- measuring ------------------------------------------------------------------------

def measure(action, sheet, palette, far_share=None):
    """[(name, passed, what was measured)] for the automatic criteria of docs/16 chapter 5.

    passed is None when only a person can tell.
    """
    spec = spec_of(action, sheet.height == FLYER.canvas)
    size = spec.canvas
    if sheet.height != size or sheet.width % size:
        return [("시트 크기", False, f"{sheet.width}x{sheet.height}. 높이 {size}, 폭은 {size}의 배수여야 한다")]
    frames = [sheet.crop(x, 0, size, size) for x in range(0, sheet.width, size)]
    empty = [i + 1 for i, f in enumerate(frames) if not f.opaque()]
    if empty:
        return [("빈 프레임", False, f"{empty}번")]
    results = [("시트 크기", True, f"{sheet.width}x{sheet.height}, {len(frames)}프레임")]

    points = frames[0].opaque()
    line = spec.foot_y if spec is FLYER else lowest_line(frames[0]) or 0
    results.append(height_result(line - min(y for _, y in points), spec))

    if spec is FLYER:
        shifts = body_shifts(frames[0], frames)
        known = [s for s in shifts if s]
        drift = max(x for x, _ in known) - min(x for x, _ in known)
        bob = max(y for _, y in known) - min(y for _, y in known)
        ok = drift <= MAX_HEAD_DRIFT and bob <= MAX_BOB
        if ok and None in shifts:
            ok = None
        rise = " ".join("?" if s is None else str(-s[1]) for s in shifts)
        results.append(("몸 자리", ok, f"가로 {drift}도트 (기준 {MAX_HEAD_DRIFT} 이하), "
                                    f"오른 높이 {rise} (차이 {MAX_BOB} 이하)"))
    elif action != "move":  # a running figure lifts its feet
        lines = feet_lines(frames)
        known = [v for v in lines if v is not None]
        ok = (max(known, default=0) - min(known, default=0) <= MAX_FEET_SPREAD
              and all(abs(v - spec.foot_y) <= MAX_FEET_SPREAD for v in known))
        if ok and None in lines:
            ok = None
        shown = " ".join("?" if v is None else str(v) for v in lines)
        unknown = ". ?는 발 아래로 다른 그림이 지나가 재지 못한 프레임" if None in lines else ""
        results.append(("발바닥 높이", ok, f"{shown} (기준 {spec.foot_y}, 차이 {MAX_FEET_SPREAD} 이하){unknown}"))
    else:
        heads = [head_center(f) for f in frames]
        drift = max(heads) - min(heads)
        results.append(("몸 흔들림", drift <= MAX_HEAD_DRIFT, f"가로 {drift:.1f}도트 (기준 {MAX_HEAD_DRIFT} 이하)"))

    half = sum(0 < p[3] < 255 for p in sheet.pixels)
    results.append(("투명도", half == 0, f"반투명 {half}도트"))

    last = size - 1
    touching = [i + 1 for i, f in enumerate(frames)
                if any(x in (0, last) or y in (0, last) for x, y in f.opaque())]
    results.append(("가장자리", not touching, f"닿은 프레임 {touching}" if touching else "닿은 프레임 없음"))

    solid = [p[:3] for p in sheet.pixels if p[3]]
    extra = set(solid) - set(palette)
    results.append(("팔레트", not extra, f"팔레트 밖의 색 {len(extra)}개"))
    if far_share is not None:
        results.append(("원래 색", far_share <= MAX_FAR_SHARE,
                        f"팔레트와 많이 다른 도트 {far_share:.1%} (기준 {MAX_FAR_SHARE:.0%} 이하)"))

    team = {tuple(bytes.fromhex(c)) for c in TEAM_COLORS}
    share = sum(c in team for c in solid) / len(solid)
    results.append(("팀 색", share >= MIN_TEAM_SHARE, f"{share:.1%} (기준 {MIN_TEAM_SHARE:.0%} 이상)"))
    return results


def height_result(height, spec):
    low, high = spec.height
    return "키", low <= height <= high, f"{height}도트 (기준 {low}~{high})"


def spec_of(action, large=False):
    """Only a flyer attacks on the large canvas."""
    return FLYER if action == "fly" or (action == "attack" and large) else SOLDIER


def report(title, results):
    print(title)
    for name, passed, detail in results:
        mark = {True: "통과", False: "실패", None: "직접 확인"}[passed]
        print(f"  [{mark}] {name}: {detail}")
    return all(passed is not False for _, passed, _ in results)


def action_of(path):
    name = os.path.splitext(os.path.basename(path))[0]
    for action in LOOP_SECONDS:
        if name.endswith("_" + action):
            return action
    raise SpriteError(f"{path}: 파일 이름이 _{', _'.join(LOOP_SECONDS)} 중 하나로 끝나야 합니다")


# ----- commands -------------------------------------------------------------------------

def same_file(a, b):
    return os.path.exists(a) and os.path.exists(b) and os.path.samefile(a, b)


def place(args):
    if same_file(args.input, args.output):
        raise SpriteError("원본을 덮어쓰지 않습니다. 다른 이름을 주십시오")
    image, factor = shrink_exact(read_png(args.input))
    solid = Image(image.width, image.height, [p if p[3] >= 128 else CLEAR for p in image.pixels])
    if len(solid.opaque()) == len(solid.pixels):
        raise SpriteError("배경이 투명하지 않습니다. Remove background를 켜고 다시 뽑으십시오")
    spec = SOLDIER if args.hooves is None else FLYER
    x, y = foot_anchor(solid)
    if spec is FLYER:
        x = args.hooves
    out = moved(solid, spec.foot_x - x, spec.foot_y - y, spec.canvas)
    write_png(args.output, out)
    height = spec.foot_y - min(py for _, py in out.opaque())
    if factor > 1:
        print(f"{factor}배로 확대된 그림을 1배로 되돌렸습니다")
    print(f"{args.output}: 발을 ({spec.foot_x}, {spec.foot_y})에 맞췄습니다")
    return report("기준 그림", [height_result(height, spec)])


def still_on_anchor(path, spec):
    """The placed still, checked to stand where the game expects it."""
    still, _ = shrink_exact(read_png(path))
    size = spec.canvas
    # Where the hooves of a flyer are sideways was told by a person, so only their line is checked.
    if (still.width, still.height) != (size, size) or foot_anchor(still)[spec is FLYER:] != spec[1 + (spec is FLYER):3]:
        raise SpriteError(f"{path}: place로 {size}x{size} 캔버스에 놓은 기준 그림이 아닙니다")
    return still


def make(args):
    spec = spec_of(args.action, bool(args.still))
    if args.still and args.action == "idle":
        raise SpriteError("--still은 이동, 비행, 비행 유닛의 공격에만 씁니다. 나머지는 발로 맞춥니다")
    if spec is FLYER and not args.still:
        raise SpriteError("비행은 몸의 자리를 --still의 기준 그림에 맞춥니다")
    if args.bob is not None and spec is not FLYER:
        raise SpriteError("--bob은 비행 유닛에만 씁니다")
    palette = load_palette(args.palette)
    paths = png_paths(args.inputs)
    if any(same_file(path, args.output) for path in paths):
        raise SpriteError("원본을 덮어쓰지 않습니다. 다른 이름을 주십시오")
    frames, notes = load_frames(paths, args.frame, spec.canvas)
    if args.drop_last:
        frames = frames[:-args.drop_last]
    if not frames:
        raise SpriteError("남은 프레임이 없습니다")
    if args.repeat_first:
        frames = frames + frames[:1]

    snapper = Snapper(read_palette(args.palette))
    frames = [snapper.snap(f) for f in frames]
    if all(len(f.opaque()) == len(f.pixels) for f in frames):
        raise SpriteError("배경이 투명하지 않습니다. Remove background를 켜고 다시 뽑으십시오")

    if spec is FLYER:
        moves = fly_moves(still_on_anchor(args.still, spec), frames, args.bob, args.keep_drift)
    else:
        moves = foot_moves(args, frames)
    frames = [moved(f, x, y, spec.canvas) for f, (x, y) in zip(frames, moves)]
    sheet = join_row(frames)
    write_png(args.output, sheet)

    for note in notes:
        print(note)
    print(f"{args.output}: {len(frames)}프레임을 한 줄로 만들었습니다")
    print("  옮김 " + (" ".join(f"({x:+d}, {y:+d})" for x, y in (moves if len(set(moves)) > 1 else moves[:1]))))
    print(f"  팔레트 색으로 바꾼 도트 {snapper.changed}/{snapper.pixels}, 없앤 반투명 {snapper.half_clear}")
    passed = report("검사", measure(args.action, sheet, palette, snapper.far_share()))
    print_clip(args.action, len(frames), args.output, spec)
    return passed


def foot_moves(args, frames):
    """How far each frame of a unit on the ground is moved to stand on the anchor."""
    # One shift for all frames keeps the motion between them.
    x, y = foot_anchor(frames[0])
    heads = [head_center(f) for f in frames]
    home = heads[0]
    if args.still:
        # A run may start in mid stride, where the lowest boot is far behind the body. The still
        # tells where the head belongs, and the lowest boot of the whole clip where the ground is.
        still = still_on_anchor(args.still, SOLDIER)
        x = SOLDIER.foot_x + round(home - head_center(still))
        y = max(foot_anchor(f)[1] for f in frames if f.opaque())
    dx, dy = SOLDIER.foot_x - x, SOLDIER.foot_y - y
    slides = [0] * len(frames)
    if args.action == "move" and not args.keep_drift:
        # The game moves the unit, so a run that travels across its cell is pulled back.
        slides = [round(home - h) if h is not None else 0 for h in heads]
    return [(dx + s, dy) for s in slides]


def fly_moves(still, frames, bob, keep_drift):
    """How far each frame of a flyer is moved: back over the still, rising no more than bob."""
    if (frames[0].width, frames[0].height) != (still.width, still.height):
        raise SpriteError(f"프레임이 {still.width}x{still.height}가 아닙니다. 기준 그림으로 만든 동작을 주십시오")
    shifts = body_shifts(still, frames)
    if None in shifts:
        lost = [i + 1 for i, s in enumerate(shifts) if s is None]
        raise SpriteError(f"{lost}번 프레임에서 기준 그림의 몸을 찾지 못했습니다. 다른 그림이거나 너무 많이 바뀌었습니다")
    rise = max(abs(y) for _, y in shifts)
    keep = 1 if bob is None or rise <= bob else bob / rise
    return [(0 if keep_drift else -x, round(y * keep) - y) for x, y in shifts]


def team(args):
    """The finished sheet in another team's colors: exactly three colors change."""
    if same_file(args.input, args.output):
        raise SpriteError("원본을 덮어쓰지 않습니다. 다른 이름을 주십시오")
    sheet = read_png(args.input)
    colors = {tuple(bytes.fromhex(a)): tuple(bytes.fromhex(b)) for a, b in zip(TEAM_COLORS, OTHER_TEAMS[args.team])}
    changed = sum(p[3] > 0 and p[:3] in colors for p in sheet.pixels)
    if not changed:
        raise SpriteError(f"{args.input}: 바꿀 팀 색이 없습니다. make로 만든 시트를 주십시오")
    write_png(args.output, Image(sheet.width, sheet.height,
                                 [(*colors.get(p[:3], p[:3]), p[3]) if p[3] else p for p in sheet.pixels]))
    print(f"{args.output}: 팀 색 도트 {changed}개를 {args.team}으로 바꿨습니다")
    return True


def print_clip(action, count, path, spec):
    shown = spec.canvas * DISPLAY_SCALE
    fps = round(count / LOOP_SECONDS[action], 2)
    print("animations.json에 넣을 값 (texture 경로는 넣는 곳에 맞게 고친다)")
    print(f'  {{ "texture": "{os.path.basename(path)}", "frameCount": {count}, "fps": {fps:g}, '
          f'"sourceW": {spec.canvas}, "sourceH": {spec.canvas}, "displayW": {shown}, "displayH": {shown}, '
          f'"anchorX": {spec.foot_x * DISPLAY_SCALE}, "anchorY": {spec.foot_y * DISPLAY_SCALE}, "trim": false }}')


def check(args):
    palette = load_palette(args.palette)
    passed = True
    for path in args.sheets:
        if not os.path.exists(path):
            raise SpriteError(f"파일이 없습니다: {path}")
        passed &= report(path, measure(action_of(path), read_png(path), palette))
    print("눈으로 볼 것: 세 동작이 같은 캐릭터인가 · 검게 칠해도 알아보는가 · 반복할 때 튀지 않는가")
    return passed


def frame_size(text):
    match = re.fullmatch(r"([1-9]\d*)x([1-9]\d*)", text)
    if not match:
        raise argparse.ArgumentTypeError("64x64 처럼 적으십시오")
    return int(match[1]), int(match[2])


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        # A console that cannot show a character must not stop the conversion.
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(errors="replace")
    parser = argparse.ArgumentParser(description="도트 그림을 게임용 한 줄 시트로 바꾸고 합격 기준을 잰다")
    commands = parser.add_subparsers(dest="command", required=True)

    p = commands.add_parser("place", help="기준 그림을 캔버스에 놓는다")
    p.add_argument("input")
    p.add_argument("output")
    p.add_argument("--hooves", type=int, metavar="X",
                   help="비행 유닛: 받은 그림에서 발 모두의 가운데 가로 위치. 128x128 캔버스에 놓는다")
    p.set_defaults(run=place)

    p = commands.add_parser("make", help="프레임, 폴더, 격자를 한 줄 시트로 바꾼다")
    p.add_argument("action", choices=LOOP_SECONDS)
    p.add_argument("inputs", nargs="+", help="PNG 여러 장, 폴더, 또는 시트 한 장")
    p.add_argument("output")
    p.add_argument("--palette", default="orc_warrior", help="sprite_palettes의 이름이나 .hex 파일")
    p.add_argument("--frame", type=frame_size, help="시트의 프레임 크기. 예: 64x64")
    p.add_argument("--drop-last", type=int, default=0, metavar="N", help="끝의 N프레임을 뺀다")
    p.add_argument("--repeat-first", action="store_true", help="첫 프레임을 끝에 한 번 더 넣는다")
    p.add_argument("--still", metavar="PNG", help="자리를 맞출 기준 그림. 비행 유닛의 모든 동작, 그리고 걸음 중간에서 시작하는 이동")
    p.add_argument("--keep-drift", action="store_true", help="이동과 비행 유닛의 가로 위치를 맞추지 않는다")
    p.add_argument("--bob", type=int, metavar="N", help="비행 유닛: 몸이 오르내리는 폭을 N도트로 줄인다")
    p.set_defaults(run=make)

    p = commands.add_parser("team", help="완성된 시트의 파란 팀 색을 다른 팀의 색으로 바꾼다")
    p.add_argument("team", choices=OTHER_TEAMS)
    p.add_argument("input")
    p.add_argument("output")
    p.set_defaults(run=team)

    p = commands.add_parser("check", help="완성된 시트의 합격 기준을 잰다")
    p.add_argument("sheets", nargs="+")
    p.add_argument("--palette", default="orc_warrior")
    p.set_defaults(run=check)

    args = parser.parse_args(argv)
    if getattr(args, "drop_last", 0) < 0:
        parser.error("--drop-last는 0 이상이어야 합니다")
    try:
        return 0 if args.run(args) else 1
    except SpriteError as e:
        print(f"오류: {e}", file=sys.stderr)
        return 2
    except OSError as e:
        print(f"오류: 파일을 읽거나 쓰지 못했습니다 ({e})", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
