"""Tests of tools/prompt_icons.py (skipped without Pillow)."""

import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))

try:
    from PIL import Image
    import prompt_icons as pi
except ImportError:  # pragma: no cover
    Image = None


def bbox_alpha(img):
    return img.getchannel("A").getbbox()


@unittest.skipIf(Image is None, "Pillow is not installed")
class PromptIconsTest(unittest.TestCase):
    def all_icons(self):
        for s in ("playstation", "xbox"):
            for n in pi.ICONS[s]:
                yield s, n
        for k in ("W", "SPACE", "ENTER", "LEFT"):
            yield "keys", k

    def test_deterministic(self):
        for s, n in self.all_icons():
            a = pi.draw_icon(s, n, 48, 48)
            b = pi.draw_icon(s, n, 48, 48)
            self.assertEqual(a.tobytes(), b.tobytes(), (s, n))

    def test_size_and_transparency(self):
        for size in ((16, 16), (32, 32), (64, 40), (128, 128)):
            for s, n in self.all_icons():
                img = pi.draw_icon(s, n, *size)
                self.assertEqual(img.size, size)
                self.assertEqual(img.mode, "RGBA")
                alpha = img.getchannel("A")
                self.assertGreater(alpha.getextrema()[1], 0, (s, n, size))       # something is drawn
                self.assertEqual(alpha.getpixel((0, 0)), 0)                       # and the corners are clear

    def test_nothing_touches_the_cell_edge(self):
        for s, n in self.all_icons():
            for size in ((32, 32), (96, 96), (96, 48)):
                img = pi.draw_icon(s, n, *size)
                box = bbox_alpha(img)
                self.assertGreater(box[0], 0, (s, n, size))
                self.assertGreater(box[1], 0, (s, n, size))
                self.assertLess(box[2], size[0], (s, n, size))
                self.assertLess(box[3], size[1], (s, n, size))

    def test_white_ink_with_dark_halo(self):
        img = pi.draw_icon("playstation", "cross", 96, 96)
        px = [p for p in img.getdata() if p[3] == 255]
        self.assertTrue(any(p[:3] == (255, 255, 255) for p in px))
        self.assertTrue(any(p[3] > 0 and p[:3] == (0, 0, 0) for p in img.getdata()))

    def test_page_writes_only_the_cells(self):
        cells = [{"glyph": "=", "x": 10, "y": 6, "w": 32, "h": 32}, {"glyph": "|", "x": 60, "y": 40, "w": 24, "h": 24}]
        page = pi.make_page("playstation", cells, (100, 80))
        self.assertEqual(page.size, (100, 80))
        inside = Image.new("L", (100, 80), 0)
        for c in cells:
            inside.paste(255, (c["x"], c["y"], c["x"] + c["w"], c["y"] + c["h"]))
        alpha = page.getchannel("A")
        for i, (a, m) in enumerate(zip(alpha.getdata(), inside.getdata())):
            if m == 0:
                self.assertEqual(a, 0, (i % 100, i // 100))
        for c in cells:   # and each cell holds its icon
            crop = page.crop((c["x"], c["y"], c["x"] + c["w"], c["y"] + c["h"]))
            self.assertIsNotNone(bbox_alpha(crop))

    def test_page_refuses_a_cell_outside(self):
        with self.assertRaises(ValueError):
            pi.make_page("xbox", [{"glyph": "=", "x": 90, "y": 0, "w": 32, "h": 32}], (100, 80))

    def test_glyph_defaults_and_names(self):
        self.assertEqual(pi.icon_name_for("playstation", "="), "cross")
        self.assertEqual(pi.icon_name_for("xbox", "="), "a")
        self.assertEqual(pi.icon_name_for("xbox", "@"), "lb")
        self.assertEqual(pi.icon_name_for("keys", "="), "X")
        self.assertEqual(pi.icon_name_for("keys", "=", "SPACE"), "SPACE")
        with self.assertRaises(ValueError):
            pi.icon_name_for("keys", "?")

    def test_xbox_and_playstation_differ(self):
        a = pi.draw_icon("playstation", "cross", 48, 48)
        b = pi.draw_icon("xbox", "a", 48, 48)
        self.assertNotEqual(a.tobytes(), b.tobytes())

    def test_unknown_icon_and_tiny_cell(self):
        with self.assertRaises(ValueError):
            pi.draw_icon("playstation", "nonsense", 32, 32)
        with self.assertRaises(ValueError):
            pi.draw_icon("playstation", "cross", 4, 4)

    def test_command_line(self):
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "page.png")
            sheet = os.path.join(d, "sheet.png")
            self.assertEqual(pi.main(["sheet", "xbox", sheet]), 0)
            self.assertTrue(os.path.getsize(sheet) > 0)
            cells2 = os.path.join(d, "cells2.json")
            with open(cells2, "w") as f:
                json.dump([{"glyph": "~", "x": 0, "y": 0, "w": 32, "h": 32}, {"glyph": "?", "name": "TAB", "x": 32, "y": 0, "w": 48, "h": 32}], f)
            self.assertEqual(pi.main(["page", "keys", cells2, out, "--size", "96x32"]), 0)
            self.assertEqual(Image.open(out).size, (96, 32))


if __name__ == "__main__":
    unittest.main()
