#!/usr/bin/env python3
"""Draws the button prompt icons of the port: PlayStation and Xbox controller buttons and keyboard keycaps.

The game's text draws its prompts as glyphs of its font page (`=` Cross, `~` Triangle, `*` Square, `|` Circle, `@` L1,
`$` R1, `#` L2, `^` R2, the back-quote the right stick, `]` the left stick, `{` `}` `<` `>` the d-pad). This tool
draws new icons from shapes (circles, rounded rectangles, lines): nothing is copied from any game's art. Each icon is
white with a thin dark halo, on transparency, so it reads on any background, at any cell size.

  prompt_icons.py sheet <set> <out.png> [--keys A,B,..] [--cell 96] [--font <ttf>]
      a preview of every icon of the set (`playstation`, `xbox`, `keys`) with its name
  prompt_icons.py page <set> <cells.json> <out.png> --size WxH [--font <ttf>]
      the icons of the cells onto a transparent page of that size. cells.json is a list of
      {"glyph": "=", "x": 0, "y": 0, "w": 32, "h": 32} with an optional "name" that overrides the glyph's default icon
      (for the `keys` set the name is the key's text, e.g. "SPACE"). Only the cells' pixels are written.

Needs Pillow. Output belongs in Packs/ (git-ignored), never in the repository. The default mapping of the d-pad glyphs
is a guess to check against the font page on Windows (see DEFAULT_GLYPHS); the cells say where each glyph is.
"""
import argparse
import json
import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

SUPER = 4           # drawn at 4x, reduced with a box filter
WHITE = (255, 255, 255, 255)
HALO = (0, 0, 0, 200)

# glyph of the game's font page -> icon name of the controller sets
DEFAULT_GLYPHS = {
    "=": "cross", "|": "circle", "*": "square", "~": "triangle",
    "@": "l1", "$": "r1", "#": "l2", "^": "r2",
    "`": "rstick", "]": "lstick",
    "{": "dpad_up", "}": "dpad_down", "<": "dpad_left", ">": "dpad_right",   # unverified guess
}
# the default keyboard controls (AGENTS.md): the key shown for each icon name
DEFAULT_KEYS = {
    "cross": "X", "circle": "C", "square": "Z", "triangle": "V", "l1": "Q", "r1": "E", "l2": "SHIFT", "r2": "SHIFT",
    "lstick": "WASD", "rstick": "IJKL", "dpad_up": "UP", "dpad_down": "DOWN", "dpad_left": "LEFT", "dpad_right": "RIGHT",
}
ICONS = {
    "playstation": ["cross", "circle", "square", "triangle", "l1", "r1", "l2", "r2", "lstick", "rstick",
                    "dpad_up", "dpad_down", "dpad_left", "dpad_right"],
    "xbox": ["a", "b", "x", "y", "lb", "rb", "lt", "rt", "lstick", "rstick",
             "dpad_up", "dpad_down", "dpad_left", "dpad_right"],
}
XBOX_ALIAS = {"cross": "a", "circle": "b", "square": "x", "triangle": "y", "l1": "lb", "r1": "rb", "l2": "lt", "r2": "rt"}
SETS = ("playstation", "xbox", "keys")


def load_font(font_path, size):
    size = max(4, int(size))
    if font_path:
        return ImageFont.truetype(font_path, size)
    for name in ("DejaVuSans-Bold.ttf", "arialbd.ttf", "Arial Bold.ttf", "LiberationSans-Bold.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default(size)


class Canvas:
    """A cell drawn at SUPER times its size: `ink` is the white drawing, `halo` is made from it at the end."""

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.W, self.H = w * SUPER, h * SUPER
        self.ink = Image.new("L", (self.W, self.H), 0)
        self.hole = Image.new("L", (self.W, self.H), 0)   # parts cut out of the ink (the inside of outlines)
        self.d = ImageDraw.Draw(self.ink)
        self.m = max(1.0, min(w, h) / 16.0)                # the halo's width, in pixels, also the inner margin

    def u(self, v):
        return v * SUPER

    def finish(self):
        halo_px = max(1, int(round(self.m * 0.7 * SUPER)))
        # a blur and a threshold widen the ink by about halo_px, round and fast (a max filter of that size is slow)
        halo = self.ink.filter(ImageFilter.GaussianBlur(halo_px / 1.4)).point(lambda v: HALO[3] if v > 20 else 0)
        out = Image.new("RGBA", (self.W, self.H), (0, 0, 0, 0))
        out.paste(Image.new("RGBA", (self.W, self.H), HALO[:3] + (255,)), (0, 0), halo)
        out.alpha_composite(Image.merge("RGBA", (self.ink, self.ink, self.ink, self.ink)))
        return out.resize((self.w, self.h), Image.BOX)


def _circle(c, cx, cy, r, width):
    c.d.ellipse([c.u(cx - r), c.u(cy - r), c.u(cx + r), c.u(cy + r)], outline=255, width=max(1, int(c.u(width))))


def _symbol(c, kind, cx, cy, r, width):
    """The four PlayStation symbols as lines, centred at cx, cy, about r in radius."""
    wpx = max(1, int(c.u(width)))
    if kind == "circle":
        _circle(c, cx, cy, r, width)
    elif kind == "cross":
        for a, b in (((-1, -1), (1, 1)), ((-1, 1), (1, -1))):
            c.d.line([c.u(cx + a[0] * r), c.u(cy + a[1] * r), c.u(cx + b[0] * r), c.u(cy + b[1] * r)], fill=255, width=wpx)
    elif kind == "square":
        c.d.rectangle([c.u(cx - r), c.u(cy - r), c.u(cx + r), c.u(cy + r)], outline=255, width=wpx)
    elif kind == "triangle":
        pts = [(cx, cy - r * 1.1), (cx + r * 1.05, cy + r * 0.8), (cx - r * 1.05, cy + r * 0.8)]
        pts = [(c.u(x), c.u(y)) for x, y in pts]
        c.d.line(pts + [pts[0]], fill=255, width=wpx, joint="curve")


def _text(c, text, cx, cy, size, font_path, max_w=None):
    font = load_font(font_path, c.u(size))
    box = c.d.textbbox((0, 0), text, font=font)
    tw, th = box[2] - box[0], box[3] - box[1]
    # shrink to fit the width the cell leaves
    limit = c.u(max_w) if max_w else c.W - 2 * c.u(c.m * 2)
    if tw > limit and tw > 0:
        font = load_font(font_path, c.u(size) * limit / tw)
        box = c.d.textbbox((0, 0), text, font=font)
        tw, th = box[2] - box[0], box[3] - box[1]
    c.d.text((c.u(cx) - tw / 2 - box[0], c.u(cy) - th / 2 - box[1]), text, fill=255, font=font)


def _body(c, label_font=None):
    """The rounded rectangle of a shoulder button or a keycap, as an outline: returns its box in pixels."""
    pad = c.m * 2
    box = (pad, pad, c.w - pad, c.h - pad)
    c.d.rounded_rectangle([c.u(box[0]), c.u(box[1]), c.u(box[2]), c.u(box[3])], radius=c.u(min(c.w, c.h) * 0.18),
                          outline=255, width=max(1, int(c.u(max(1.0, min(c.w, c.h) / 16)))))
    return box


def _arrow(c, cx, cy, r, direction, width):
    """A filled triangle pointing in `direction` (dx, dy)."""
    dx, dy = direction
    px, py = -dy, dx
    tip = (cx + dx * r, cy + dy * r)
    b1 = (cx - dx * r * 0.6 + px * r * 0.8, cy - dy * r * 0.6 + py * r * 0.8)
    b2 = (cx - dx * r * 0.6 - px * r * 0.8, cy - dy * r * 0.6 - py * r * 0.8)
    c.d.polygon([(c.u(x), c.u(y)) for x, y in (tip, b1, b2)], fill=255)


def _stick(c, which, width):
    cx, cy = c.w / 2, c.h / 2
    r = min(c.w, c.h) / 2 - c.m * 2.2
    _circle(c, cx, cy, r, width)                      # the ring
    _circle(c, cx, cy, r * 0.45, width)               # the cap
    if which == "lstick":
        for d in ((0, -1), (0, 1), (-1, 0), (1, 0)):  # arrows all round: the left stick moves
            _arrow(c, cx + d[0] * r * 0.72, cy + d[1] * r * 0.72, r * 0.18, d, width)
    else:                                              # the right stick: a single arrow ring segment, as a dot
        c.d.ellipse([c.u(cx - r * 0.14), c.u(cy - r * 0.14), c.u(cx + r * 0.14), c.u(cy + r * 0.14)], fill=255)


def _dpad(c, direction, width):
    cx, cy = c.w / 2, c.h / 2
    s = min(c.w, c.h) / 2 - c.m * 2.2
    t = s * 0.36                                       # half width of an arm
    arms = [(-t, -s, t, -t), (-t, t, t, s), (-s, -t, -t, t), (t, -t, s, t)]   # up, down, left, right
    pts = [(-t, -s), (t, -s), (t, -t), (s, -t), (s, t), (t, t), (t, s), (-t, s), (-t, t), (-s, t), (-s, -t), (-t, -t)]
    c.d.line([(c.u(cx + x), c.u(cy + y)) for x, y in pts + [pts[0]]], fill=255, width=max(1, int(c.u(width))), joint="curve")
    idx = {"up": 0, "down": 1, "left": 2, "right": 3}[direction]
    a = arms[idx]
    c.d.rectangle([c.u(cx + a[0]), c.u(cy + a[1]), c.u(cx + a[2]), c.u(cy + a[3])], fill=255)   # the pressed arm


def draw_icon(set_name, name, w, h, font_path=None):
    """One icon as an RGBA image of w x h: white with a dark halo on transparency."""
    if set_name not in SETS:
        raise ValueError("unknown set %r" % set_name)
    if w < 8 or h < 8:
        raise ValueError("a cell needs at least 8 x 8 pixels")
    c = Canvas(w, h)
    width = max(1.0, min(w, h) / 14)
    mid_x, mid_y = w / 2, h / 2
    r_all = min(w, h) / 2 - c.m * 2.2
    if set_name == "keys":
        box = _body(c)
        _text(c, str(name).upper(), mid_x, mid_y, min(h * 0.5, (box[3] - box[1]) * 0.6), font_path,
              max_w=(box[2] - box[0]) - c.m * 5)
        return c.finish()
    pad = XBOX_ALIAS.get(name, name) if set_name == "xbox" else name
    if name in ("lstick", "rstick"):
        _stick(c, name, width)
    elif name.startswith("dpad_"):
        _dpad(c, name[5:], width)
    elif set_name == "playstation" and name in ("cross", "circle", "square", "triangle"):
        _circle(c, mid_x, mid_y, r_all, width)
        _symbol(c, name, mid_x, mid_y, r_all * 0.48, width)
    elif set_name == "xbox" and pad in ("a", "b", "x", "y"):
        _circle(c, mid_x, mid_y, r_all, width)
        _text(c, pad.upper(), mid_x, mid_y, r_all * 1.1, font_path)
    elif set_name == "playstation" and name in ("l1", "r1", "l2", "r2"):
        box = _body(c)
        _text(c, name.upper(), mid_x, mid_y, min(h * 0.45, (box[3] - box[1]) * 0.7), font_path,
              max_w=(box[2] - box[0]) - c.m * 5)
    elif set_name == "xbox" and pad in ("lb", "rb", "lt", "rt"):
        box = _body(c)
        _text(c, pad.upper(), mid_x, mid_y, min(h * 0.45, (box[3] - box[1]) * 0.7), font_path,
              max_w=(box[2] - box[0]) - c.m * 5)
    else:
        raise ValueError("no icon %r in the set %r" % (name, set_name))
    return c.finish()


def icon_name_for(set_name, glyph, name=None):
    """The icon (or the key text) a cell shows."""
    if set_name == "keys":
        if name:
            return name
        base = DEFAULT_GLYPHS.get(glyph)
        if base is None:
            raise ValueError("no default key for glyph %r: give the cell a name" % glyph)
        return DEFAULT_KEYS[base]
    if name:
        return name
    base = DEFAULT_GLYPHS.get(glyph)
    if base is None:
        raise ValueError("no default icon for glyph %r: give the cell a name" % glyph)
    return XBOX_ALIAS.get(base, base) if set_name == "xbox" and base in XBOX_ALIAS else base


def make_page(set_name, cells, size, font_path=None):
    """The page: transparent, and only the pixels of the cells are written."""
    page = Image.new("RGBA", size, (0, 0, 0, 0))
    for cell in cells:
        x, y, w, h = int(cell["x"]), int(cell["y"]), int(cell["w"]), int(cell["h"])
        if x < 0 or y < 0 or x + w > size[0] or y + h > size[1]:
            raise ValueError("cell %r is outside the page" % (cell,))
        icon = draw_icon(set_name, icon_name_for(set_name, cell.get("glyph"), cell.get("name")), w, h, font_path)
        page.paste(icon, (x, y))
    return page


def make_sheet(set_name, names, cell=96, font_path=None, columns=7):
    """A preview of the icons, each on a dark and a light square, with its name below."""
    label_h = 18
    cols = min(columns, max(1, len(names)))
    rows = math.ceil(len(names) / cols)
    pad = 10
    sheet = Image.new("RGBA", (cols * (cell + pad) + pad, rows * (cell * 2 + label_h + pad * 2) + pad), (96, 96, 96, 255))
    draw = ImageDraw.Draw(sheet)
    for i, name in enumerate(names):
        col, row = i % cols, i // cols
        x = pad + col * (cell + pad)
        y = pad + row * (cell * 2 + label_h + pad * 2)
        icon = draw_icon(set_name, name, cell, cell, font_path)
        for k, bg in enumerate(((20, 20, 24, 255), (230, 230, 230, 255))):
            sheet.paste(Image.new("RGBA", (cell, cell), bg), (x, y + k * cell))
            sheet.alpha_composite(icon, (x, y + k * cell))
        draw.text((x, y + cell * 2 + 2), str(name), fill=(255, 255, 255, 255), font=load_font(font_path, 11))
    return sheet


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("sheet")
    s.add_argument("set", choices=SETS)
    s.add_argument("out")
    s.add_argument("--keys", default="W,A,S,D,SPACE,ENTER,TAB,ESC,SHIFT,Q,E,X,C,Z,V,UP,DOWN,LEFT,RIGHT",
                   help="key names of the `keys` set")
    s.add_argument("--cell", type=int, default=96)
    s.add_argument("--font")
    s = sub.add_parser("page")
    s.add_argument("set", choices=SETS)
    s.add_argument("cells")
    s.add_argument("out")
    s.add_argument("--size", required=True, help="WxH of the page")
    s.add_argument("--font")
    args = p.parse_args(argv)
    if args.cmd == "sheet":
        names = [k.strip() for k in args.keys.split(",") if k.strip()] if args.set == "keys" else ICONS[args.set]
        make_sheet(args.set, names, args.cell, args.font).save(args.out)
    else:
        w, h = (int(v) for v in args.size.lower().split("x"))
        with open(args.cells, "r", encoding="utf-8") as f:
            cells = json.load(f)
        make_page(args.set, cells, (w, h), args.font).save(args.out)
    print("wrote %s" % args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
