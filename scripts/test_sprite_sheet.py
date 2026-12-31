#!/usr/bin/env python3
"""Tests of sprite_sheet.py with a drawn stand-in for the orc.

Run: py scripts/test_sprite_sheet.py
"""
import contextlib
import io
import os
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sprite_sheet as tool  # noqa: E402

C = tool.SOLDIER.canvas
OUTLINE, SKIN, BLUE, IRON, BOOT = "2B1D16", "A06A48", "3F7FBF", "878580", "4A3024"


def rgba(code, alpha=255):
    return (*bytes.fromhex(code), alpha)


def rect(image, x0, y0, x1, y1, color):
    """Fills x0..x1-1, y0..y1-1."""
    for y in range(y0, y1):
        for x in range(x0, x1):
            image.pixels[y * image.width + x] = color


def orc(width=C, height=C, foot=(48, 88), axe=0, skin=SKIN, cloth=BLUE):
    """A 46 pixel tall figure: head, body, waist cloth, two boots and an axe in front."""
    image = tool.Image(width, height)
    x, y = foot
    rect(image, x - 9, y - 46, x + 9, y - 28, rgba(skin))
    rect(image, x - 12, y - 28, x + 12, y - 18, rgba(skin))
    rect(image, x - 11, y - 18, x + 11, y - 5, rgba(cloth))
    rect(image, x - 9, y - 5, x - 2, y, rgba(BOOT))
    rect(image, x + 2, y - 5, x + 9, y, rgba(BOOT))
    rect(image, x + 12, y - 26 + axe, x + 20, y - 16 + axe, rgba(IRON))
    return image


def flyer(dx=0, up=0, wing=0):
    """A rider on a winged body on the flyer canvas: only the wing moves, wing 0 is raised."""
    image = tool.Image(tool.FLYER.canvas, tool.FLYER.canvas)
    x, y = 64 + dx, 104 - up
    rect(image, x - 24, y - 24, x + 24, y - 6, rgba(SKIN))
    rect(image, x - 24, y - 24, x + 14, y - 8, rgba(BLUE))
    rect(image, x - 6, y - 50, x + 10, y - 24, rgba(IRON))
    rect(image, x + 10, y - 40, x + 30, y - 36, rgba(OUTLINE))
    for left, lift in ((-22, 0), (-12, 0), (6, 5), (16, 5)):  # the lowest hooves are not in the middle
        rect(image, x + left, y - 6 - lift, x + left + 6, y - lift, rgba(BOOT))
    rect(image, x - 34, y - 64 + wing, x - 14, y - 24 + wing, rgba("EADFC4"))
    rect(image, x + 3, y - 45, x + 4, y - 44, rgba(OUTLINE))  # an eye of one dot, or it looks like a small figure enlarged
    return image


def grid(frames, columns):
    w, h = frames[0].width, frames[0].height
    rows = -(-len(frames) // columns)
    sheet = tool.Image(w * columns, h * rows)
    for i, frame in enumerate(frames):
        for x, y in frame.opaque():
            sheet.pixels[(i // columns * h + y) * sheet.width + i % columns * w + x] = frame.at(x, y)
    return sheet


def enlarged(image, k):
    return tool.Image(image.width * k, image.height * k,
                      [image.at(x // k, y // k) for y in range(image.height * k) for x in range(image.width * k)])


def png_bytes(width, height, depth, color, rows, extra=b""):
    """A PNG written by hand, to cover the formats write_png does not produce."""
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, color, 0, 0, 0))
            + extra + chunk(b"IDAT", zlib.compress(b"".join(rows))) + chunk(b"IEND", b"")), chunk


class SpriteSheetTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.dir = folder.name

    def path(self, name):
        return os.path.join(self.dir, name)

    def save(self, name, image):
        os.makedirs(os.path.dirname(self.path(name)), exist_ok=True)
        tool.write_png(self.path(name), image)
        return self.path(name)

    def run_tool(self, *args):
        """(exit code, everything printed)"""
        text = io.StringIO()
        with contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = tool.main([str(a) for a in args])
        return code, text.getvalue()

    def assert_failed(self, output, *names):
        failed = [line.split("] ")[1].split(":")[0] for line in output.splitlines() if "[실패]" in line]
        self.assertEqual(sorted(names), sorted(failed), output)

    # ----- reading ------------------------------------------------------------------

    def test_png_round_trip(self):
        image = orc()
        image.pixels[5] = rgba(SKIN, 77)
        self.assertEqual(image.pixels, tool.read_png(self.save("a.png", image)).pixels)

    def test_reads_every_row_filter(self):
        rows = [bytes((x * 40 + y * 23 + c * 9) % 256 if c < 3 else 255 for x in range(5) for c in range(4))
                for y in range(5)]
        encoded, above = [], bytes(20)
        for kind, row in enumerate(rows):
            out = bytearray()
            for i, value in enumerate(row):
                left = row[i - 4] if i >= 4 else 0
                corner = above[i - 4] if i >= 4 else 0
                guess = left + above[i] - corner
                paeth = min((left, above[i], corner), key=lambda v: abs(guess - v))
                out.append((value - (0, left, above[i], (left + above[i]) // 2, paeth)[kind]) % 256)
            encoded.append(bytes([kind]) + bytes(out))
            above = row
        with open(self.path("f.png"), "wb") as f:
            f.write(png_bytes(5, 5, 8, 6, encoded)[0])
        self.assertEqual([tuple(r[i:i + 4]) for r in rows for i in range(0, 20, 4)],
                         tool.read_png(self.path("f.png")).pixels)

    def test_reads_packed_palette_png(self):
        chunk = png_bytes(1, 1, 8, 6, [b"\0" * 5])[1]
        colors = chunk(b"PLTE", bytes.fromhex("000000" + SKIN + BLUE)) + chunk(b"tRNS", b"\0")
        # 2 bits per pixel, three pixels: 0, 1, 2
        with open(self.path("p.png"), "wb") as f:
            f.write(png_bytes(3, 1, 2, 3, [b"\0" + bytes([0b00011000])], colors)[0])
        self.assertEqual([tool.CLEAR, rgba(SKIN), rgba(BLUE)], tool.read_png(self.path("p.png")).pixels)

    def test_reads_the_clear_color_of_png_without_alpha(self):
        chunk = png_bytes(1, 1, 8, 6, [b"\0" * 5])[1]
        magenta, almost = (0xFF00, 0x0000, 0xFF00), (0xFF00, 0x0000, 0xFF01)
        cases = [
            # name, depth, color type, one row, tRNS, expected
            ("rgb", 8, 2, bytes([255, 0, 255]) + bytes.fromhex(SKIN), struct.pack(">3H", 255, 0, 255),
             [tool.CLEAR, rgba(SKIN)]),
            ("rgb 16 bit", 16, 2, struct.pack(">6H", *magenta, *almost), struct.pack(">3H", *magenta),
             [tool.CLEAR, (254, 0, 254, 255)]),
            ("gray", 8, 0, bytes([7, 8]), struct.pack(">H", 7), [tool.CLEAR, (8, 8, 8, 255)]),
            ("gray 2 bit", 2, 0, bytes([0b11010000]), struct.pack(">H", 3), [tool.CLEAR, (85, 85, 85, 255)]),
            ("no clear color", 8, 2, bytes([255, 0, 255]) + bytes.fromhex(SKIN), None,
             [(255, 0, 255, 255), rgba(SKIN)]),
        ]
        for name, depth, color, row, clear, expected in cases:
            with self.subTest(name):
                extra = chunk(b"tRNS", clear) if clear else b""
                with open(self.path("k.png"), "wb") as f:
                    f.write(png_bytes(2, 1, depth, color, [b"\0" + row], extra)[0])
                self.assertEqual(expected, tool.read_png(self.path("k.png")).pixels)

    def test_rejects_other_files(self):
        with open(self.path("a.png"), "wb") as f:
            f.write(b"\xff\xd8\xff\xe0 a jpg with the wrong name")
        code, output = self.run_tool("make", "idle", self.path("a.png"), self.path("o.png"))
        self.assertEqual(2, code)
        self.assertIn("PNG가 아닙니다", output)

    # ----- place --------------------------------------------------------------------

    def test_place_moves_feet_to_the_anchor(self):
        still = self.save("still.png", orc(56, 56, foot=(25, 53)))
        code, output = self.run_tool("place", still, self.path("o.png"))
        self.assertEqual(0, code, output)
        self.assertEqual(orc().pixels, tool.read_png(self.path("o.png")).pixels)

    def test_place_undoes_enlargement(self):
        still = enlarged(orc(56, 56, foot=(25, 53)), 4)
        # Some tools leave a color behind in invisible pixels.
        still.pixels[0] = (255, 255, 255, 0)
        code, output = self.run_tool("place", self.save("still.png", still), self.path("o.png"))
        self.assertEqual(0, code, output)
        self.assertEqual(orc().pixels, tool.read_png(self.path("o.png")).pixels)

    def test_place_rejects_opaque_background(self):
        still = orc()
        still.pixels = [p if p[3] else (255, 255, 255, 255) for p in still.pixels]
        code, output = self.run_tool("place", self.save("s.png", still), self.path("o.png"))
        self.assertEqual(2, code)
        self.assertIn("배경이 투명하지 않습니다", output)

    def test_never_overwrites_the_source(self):
        still = self.save("s.png", orc())
        self.assertEqual(2, self.run_tool("place", still, still)[0])
        self.assertEqual(2, self.run_tool("make", "idle", still, still)[0])

    def test_never_overwrites_a_frame_of_a_source_folder(self):
        for i in range(2):
            self.save(f"frames/frame_{i}.png", orc(axe=i))
        first = self.path("frames/frame_0.png")
        code, output = self.run_tool("make", "attack", self.path("frames"), first)
        self.assertEqual(2, code)
        self.assertIn("원본을 덮어쓰지 않습니다", output)
        self.assertEqual(orc().pixels, tool.read_png(first).pixels)

    # ----- make ---------------------------------------------------------------------

    def test_folder_grid_and_row_give_the_same_sheet(self):
        frames = [orc(axe=i % 5) for i in range(12)]
        for i, frame in enumerate(frames):
            self.save(f"frames/frame_{i}.png", frame)  # frame_10 must come after frame_9
        sources = [self.path("frames"), self.save("grid.png", grid(frames, 5)), self.save("row.png", grid(frames, 12))]
        expected = grid(frames, 12).pixels
        for source in sources:
            code, output = self.run_tool("make", "attack", source, self.path("o.png"))
            self.assertEqual(0, code, output)
            self.assertEqual(expected, tool.read_png(self.path("o.png")).pixels, source)

    def test_smaller_frames_need_their_size(self):
        frames = [orc(64, 64, foot=(30, 60), axe=i) for i in range(8)]
        source = self.save("grid.png", grid(frames, 4))
        self.assertEqual(2, self.run_tool("make", "attack", source, self.path("o.png"), "--frame", "60x60")[0])
        code, output = self.run_tool("make", "attack", source, self.path("o.png"), "--frame", "64x64")
        self.assertEqual(0, code, output)
        self.assertEqual(grid([orc(axe=i) for i in range(8)], 8).pixels, tool.read_png(self.path("o.png")).pixels)

    def test_colors_snap_and_keep_their_meaning(self):
        frame = orc(skin="A56E4A", cloth="4482C4")
        # Cold iron must stay iron: team recoloring would tint it otherwise.
        rect(frame, 60, 62, 68, 72, rgba("80868C"))
        frame.pixels[0] = rgba(SKIN, 60)
        code, output = self.run_tool("make", "idle", self.save("a.png", frame), self.path("o.png"))
        self.assertEqual(0, code, output)
        self.assertEqual(orc().pixels, tool.read_png(self.path("o.png")).pixels)

    def test_steel_never_takes_a_team_color(self):
        # Colors PixelLab drew: axe edges first, then waist cloths.
        snapper = tool.Snapper(tool.read_palette("orc_warrior"))
        team = {tuple(bytes.fromhex(c)) for c in tool.TEAM_COLORS}
        for code in ("A3B7C9", "90A5B9", "9FACBA", "5A819A"):
            self.assertNotIn(snapper.nearest(tuple(bytes.fromhex(code)))[1], team, code)
        for code in ("1D3267", "264D8B", "3B80DC", "71C2EB"):
            self.assertIn(snapper.nearest(tuple(bytes.fromhex(code)))[1], team, code)

    def test_black_outline_is_a_shade_not_a_wrong_color(self):
        frame = orc()
        rect(frame, 36, 60, 60, 70, rgba("000000"))
        source = self.save("a.png", frame)
        self.assertNotIn("[실패] 원래 색", self.run_tool("make", "idle", source, self.path("o.png"))[1])

    def test_team_changes_only_the_team_colors(self):
        source = self.save("blue.png", grid([orc(axe=i) for i in range(8)], 8))
        code, output = self.run_tool("team", "red", source, self.path("red.png"))
        self.assertEqual(0, code, output)
        self.assertEqual(grid([orc(axe=i, cloth=tool.OTHER_TEAMS["red"][1]) for i in range(8)], 8).pixels,
                         tool.read_png(self.path("red.png")).pixels)
        code, output = self.run_tool("team", "red", self.path("red.png"), self.path("again.png"))
        self.assertEqual(2, code, output)
        self.assertEqual(2, self.run_tool("team", "red", source, source)[0])

    def test_reports_a_wrong_skin_color(self):
        source = self.save("a.png", orc(skin="5FA843"))
        code, output = self.run_tool("make", "idle", source, self.path("o.png"))
        self.assertEqual(1, code)
        self.assert_failed(output, "원래 색")

    def test_move_is_pulled_back_in_place(self):
        source = self.save("row.png", grid([orc(foot=(40 + i * 3, 88)) for i in range(8)], 8))
        code, output = self.run_tool("make", "move", source, self.path("o.png"))
        self.assertEqual(0, code, output)
        self.assertEqual(grid([orc()] * 8, 8).pixels, tool.read_png(self.path("o.png")).pixels)
        code, output = self.run_tool("make", "move", source, self.path("o.png"), "--keep-drift")
        self.assertEqual(1, code)
        self.assert_failed(output, "몸 흔들림")

    def test_run_starting_in_mid_stride_is_placed_by_the_still(self):
        def stride(x, lift):
            """Both boots off the body: one far behind on the ground, one lifted in front."""
            image = orc(foot=(x, 88))
            rect(image, x - 9, 83, x + 9, 88, tool.CLEAR)
            rect(image, x - 20, 83 - lift, x - 13, 88 - lift, rgba(BOOT))
            rect(image, x + 10, 78, x + 17, 83, rgba(BOOT))
            return image
        still = self.save("still.png", orc())
        source = self.save("row.png", grid([stride(47, 2)] + [stride(49, 0)] * 7, 8))
        code, output = self.run_tool("make", "move", source, self.path("o.png"), "--still", still)
        self.assertEqual(0, code, output)
        made = tool.read_png(self.path("o.png"))
        self.assertEqual(grid([stride(48, 2)] + [stride(48, 0)] * 7, 8).pixels, made.pixels)
        for args in (("move", "--still", self.save("off.png", orc(foot=(40, 88)))), ("attack", "--still", still),
                     ("idle", "--still", still)):
            code, output = self.run_tool("make", args[0], source, self.path("bad.png"), *args[1:])
            self.assertEqual(2, code, output)
            self.assertFalse(os.path.exists(self.path("bad.png")))

    def test_loop_helpers_change_the_frame_count(self):
        source = self.save("row.png", grid([orc(axe=i) for i in range(8)], 8))
        code, output = self.run_tool("make", "attack", source, self.path("o.png"), "--drop-last", 2, "--repeat-first")
        self.assertEqual(0, code, output)
        self.assertEqual(grid([orc(axe=i) for i in (0, 1, 2, 3, 4, 5, 0)], 7).pixels,
                         tool.read_png(self.path("o.png")).pixels)
        self.assertIn('"frameCount": 7, "fps": 8.75', output)

    def test_art_outside_the_canvas_is_an_error(self):
        frame = orc(200, 200, foot=(100, 150))
        rect(frame, 100, 20, 104, 60, rgba(IRON))
        code, output = self.run_tool("make", "attack", self.save("a.png", frame), self.path("o.png"),
                                     "--frame", "200x200")
        self.assertEqual(2, code)
        self.assertIn("밖으로 나갑니다", output)
        self.assertFalse(os.path.exists(self.path("o.png")))

    # ----- units that fly -----------------------------------------------------------

    def test_place_puts_hooves_told_by_hand_on_the_flyer_anchor(self):
        drawn = flyer(dx=-10, up=20)
        code, output = self.run_tool("place", self.save("s.png", drawn), self.path("o.png"), "--hooves", 54)
        self.assertEqual(0, code, output)
        self.assertEqual(flyer().pixels, tool.read_png(self.path("o.png")).pixels)

    def fly(self, frames, *more):
        still = self.save("still.png", flyer())
        return self.run_tool("make", "fly", self.save("row.png", grid(frames, len(frames))), self.path("o.png"),
                             "--still", still, *more)

    def test_flight_is_laid_over_the_still_whatever_the_wings_do(self):
        # The wing ends below the hooves and above the head, so neither can tell where the body is.
        beat = [(0, 0, 0), (2, 2, 20), (4, 4, 50), (-3, 2, 20)]
        code, output = self.fly([flyer(dx, up, wing) for dx, up, wing in beat])
        self.assertEqual(0, code, output)
        self.assertEqual(grid([flyer(0, up, wing) for _, up, wing in beat], 4).pixels,
                         tool.read_png(self.path("o.png")).pixels)
        self.assertIn('"displayW": 256, "displayH": 256, "anchorX": 128, "anchorY": 208', output)
        code, output = self.fly([flyer(dx, up, wing) for dx, up, wing in beat], "--keep-drift")
        self.assertEqual(1, code)
        self.assert_failed(output, "몸 자리")

    def test_bob_lowers_the_rise_and_fall(self):
        frames = [flyer(0, up, up * 5) for up in (0, 4, 8, 4)]
        code, output = self.fly(frames)
        self.assert_failed(output, "몸 자리")
        self.assertIn("오른 높이 0 4 8 4", output)
        code, output = self.fly(frames, "--bob", 4)
        self.assertEqual(0, code, output)
        self.assertEqual(grid([flyer(0, up // 2, up * 5) for up in (0, 4, 8, 4)], 4).pixels,
                         tool.read_png(self.path("o.png")).pixels)
        code, output = self.fly(frames[:2], "--bob", 4)  # low enough already
        self.assertIn("오른 높이 0 4", output)

    def test_attack_of_a_flyer_is_placed_by_its_still(self):
        """The rider leans back and lifts a long spear: only the half ahead of the wings stays the same."""
        def throwing(dx, lean, wing):
            image = flyer(dx, 0, wing)
            rect(image, 58 + dx, 54, 64 + dx, 80, tool.CLEAR)
            rect(image, 58 + dx - lean, 54, 64 + dx - lean, 80, rgba(IRON))
            rect(image, 40 + dx - lean, 24, 43 + dx - lean, 70, rgba(OUTLINE))
            return image
        moves = [(2, 8, 20), (-1, 12, 40)]
        still = self.save("still.png", flyer())
        row = self.save("row.png", grid([flyer()] + [throwing(*m) for m in moves], 3))
        code, output = self.run_tool("make", "attack", row, self.path("pegasus_attack.png"), "--still", still)
        self.assertEqual(0, code, output)
        self.assertEqual(grid([flyer()] + [throwing(0, lean, wing) for _, lean, wing in moves], 3).pixels,
                         tool.read_png(self.path("pegasus_attack.png")).pixels)
        self.assertIn('"sourceW": 128, "sourceH": 128, "displayW": 256', output)
        code, output = self.run_tool("check", self.path("pegasus_attack.png"))
        self.assertEqual(0, code, output)
        self.assertIn("오른 높이 0 0 0", output)

    def test_flight_needs_its_own_still(self):
        row = self.save("row.png", grid([flyer()] * 2, 2))
        cases = [("no still", ()), ("a soldier", ("--still", self.save("orc.png", orc()))),
                 ("not placed", ("--still", self.save("high.png", flyer(up=3)))),
                 ("another figure", ("--still", self.save("wing.png", self.other_flyer())))]
        for name, more in cases:
            with self.subTest(name):
                code, output = self.run_tool("make", "fly", row, self.path("bad.png"), *more)
                self.assertEqual(2, code, output)
                self.assertFalse(os.path.exists(self.path("bad.png")))
        code, output = self.run_tool("make", "idle", self.save("i.png", orc()), self.path("bad.png"), "--bob", 3)
        self.assertEqual(2, code, output)

    @staticmethod
    def other_flyer():
        image = tool.Image(tool.FLYER.canvas, tool.FLYER.canvas)
        rect(image, 40, 44, 90, 104, rgba("878580"))
        rect(image, 41, 43, 42, 44, rgba("878580"))
        return image

    def test_palette_line_may_name_colors_of_the_picture(self):
        """Without the second color the middle blue of a bright cloth turns into the light one."""
        def snapped(line):
            with open(self.path("p.hex"), "w") as f:
                f.write("\n".join(["2B1D16", "2A5685", line, "7FB2E0"]))
            picture = tool.Image(1, 1, [rgba("00A1F4")])
            return tool.Snapper(tool.read_palette(self.path("p.hex"))).snap(picture).pixels[0]
        self.assertEqual(rgba("7FB2E0"), snapped("3F7FBF"))
        self.assertEqual(rgba("3F7FBF"), snapped("3F7FBF 00A1F4"))
        self.assertEqual(4, len(tool.load_palette(self.path("p.hex"))))

    # ----- check --------------------------------------------------------------------

    def check(self, action, frames):
        return self.run_tool("check", self.save(f"orc_{action}.png", grid(frames, len(frames))))

    def test_check_passes_good_sheets(self):
        for action in ("idle", "move", "attack"):
            code, output = self.check(action, [orc(axe=i % 3) for i in range(8)])
            self.assertEqual(0, code, output)

    def test_check_finds_each_fault(self):
        half = orc()
        half.pixels[C * 50 + 48] = rgba(SKIN, 128)
        edge = orc()
        rect(edge, 90, 60, 96, 62, rgba(IRON))
        tall = orc()
        rect(tall, 44, 34, 52, 42, rgba(SKIN))
        off_palette = orc()
        off_palette.pixels[C * 50 + 48] = rgba("00FF00")
        cases = [("발바닥 높이", [orc(), orc(foot=(48, 85))]), ("투명도", [half]), ("가장자리", [orc(), edge]),
                 ("키", [tall]), ("팔레트", [off_palette]), ("팀 색", [orc(cloth=SKIN)]),
                 ("빈 프레임", [orc(), tool.Image(C, C)])]
        for name, frames in cases:
            with self.subTest(name):
                code, output = self.check("idle", frames)
                self.assertEqual(1, code)
                self.assert_failed(output, name)

    def test_feet_check_ignores_a_swing_below_the_feet(self):
        frames = [orc(), orc(), orc(foot=(48, 91))]
        for frame in frames[1:]:
            rect(frame, 30, 91, 78, 94, rgba(IRON))
        self.assertEqual(0, self.check("attack", frames[:2])[0])
        # A real step down is still found behind the same trail.
        code, output = self.check("attack", frames)
        self.assert_failed(output, "발바닥 높이")
        self.assertIn("88 88 91", output)

    def test_feet_check_asks_a_person_when_it_cannot_tell(self):
        covered = orc()
        rect(covered, 30, 80, 70, 94, rgba(IRON))
        code, output = self.check("attack", [orc(), covered])
        self.assertEqual(0, code, output)
        self.assertIn("[직접 확인] 발바닥 높이: 88 ?", output)

    def test_feet_check_follows_long_boots(self):
        # Boots of one color look the same a little higher up, so their lower end has to count.
        frames = [orc(), orc(foot=(48, 91))]
        for frame, y in zip(frames, (88, 91)):
            rect(frame, 39, y - 16, 46, y, rgba(BOOT))
            rect(frame, 50, y - 16, 57, y, rgba(BOOT))
        self.assertIn("88 91", self.check("attack", frames)[1])

    def test_feet_check_accepts_redrawn_boots(self):
        frame = orc()
        for x in range(39, 57, 3):  # every third column of the boots in another shade
            rect(frame, x, 84, x + 1, 88, rgba(OUTLINE))
        self.assertIn("88 88", self.check("attack", [orc(), frame])[1])

    def test_shipped_palettes_are_valid(self):
        for name in os.listdir(tool.PALETTE_DIR):
            with self.subTest(name):
                colors = tool.load_palette(os.path.join(tool.PALETTE_DIR, name))
                self.assertTrue({tuple(bytes.fromhex(c)) for c in tool.TEAM_COLORS} <= set(colors))


class GameIcon(unittest.TestCase):
    def test_the_file_is_what_the_script_makes(self):
        import game_icon
        with open(os.path.join(game_icon.UI, "game.ico"), "rb") as f:
            self.assertEqual(f.read(), game_icon.icon())

    def test_every_size_shows_something_whole(self):
        import game_icon
        for size, picture in zip(game_icon.SIZES, game_icon.pictures()):
            with self.subTest(size):
                self.assertEqual((picture.width, picture.height, len(picture.pixels)), (size, size, size * size))
                rows = [y for y in range(size) if any(picture.at(x, y)[3] for x in range(size))]
                self.assertGreaterEqual(rows[-1] - rows[0] + 1, size * 0.8)


class TitleLogo(unittest.TestCase):
    def test_the_file_is_what_the_script_draws(self):
        import title_logo
        drawn = title_logo.logo()
        saved = tool.read_png(os.path.join(title_logo.ART, "ui", "title.png"))
        self.assertEqual((saved.width, saved.height, list(saved.pixels)), (drawn.width, drawn.height, list(drawn.pixels)))

    def test_no_letter_touches_the_edge(self):
        import title_logo
        dots, width = title_logo.mask()
        self.assertTrue(all(title_logo.EDGE <= x < width - title_logo.EDGE for x, _ in dots))


class LobbyMotion(unittest.TestCase):
    def test_the_files_fit_the_land_and_the_game(self):
        import json
        import lobby_motion
        land = tool.read_png(os.path.join(lobby_motion.UI, "lobby.png"))
        colors = set(land.pixels)
        with open(os.path.join(lobby_motion.ART, "..", "data", "animations.json"), encoding="utf-8") as f:
            text = f.read()
        clips = json.loads(text)
        clips = clips.get("sprites", clips)
        boxes = {"fire": lobby_motion.FORGE, "flags": lobby_motion.FLAGS, "tree": lobby_motion.TREE, "river": lobby_motion.RIVER}
        for part, drawn in lobby_motion.parts(land).items():
            with self.subTest(part):
                saved = tool.read_png(os.path.join(lobby_motion.UI, f"lobby_{part}.png"))
                self.assertEqual((saved.width, saved.height, saved.pixels), (drawn.width, drawn.height, drawn.pixels))
                self.assertTrue({p for p in saved.pixels if p[3]} <= colors)
                clip = clips[f"lobby.background.{part}"]
                self.assertEqual((-clip["anchorX"], -clip["anchorY"], clip["sourceW"], clip["sourceH"]), boxes[part])
                self.assertEqual((clip["sourceW"] * clip["frameCount"], clip["sourceH"]), (saved.width, saved.height))


if __name__ == "__main__":
    unittest.main()
