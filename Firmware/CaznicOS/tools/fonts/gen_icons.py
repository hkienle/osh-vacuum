#!/usr/bin/env python3
"""Generates firmware/components/core/services/icons.c and gfx_icons.h, the icons of the display screens.

    python3 tools/fonts/gen_icons.py [--lucide DIR]

DIR is node_modules/lucide-react/dist/esm/icons (an app dependency). The icons are Lucide (ISC license, see
tools/fonts/LICENSE-Lucide.txt), the icons of the app. A size with a file icons<size>.txt beside this script takes
its icons from there: they are drawn by hand on the pixel grid, as hinting by hand. The other sizes are rasterized
from Lucide with grid fitting (each edge and end on a whole pixel), whole-pixel strokes and no anti-aliasing.
Needs Pillow and fontTools.
"""

import argparse
import json
import math
import os
import re
import sys

from fontTools.pens.basePen import BasePen
from fontTools.svgLib.path import parse_path
from PIL import Image, ImageDraw

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))

# (enum name, id, label, Lucide icon). The first seven keep the ids of the old icons; BOLT is the Battery screen's
# own and stays last, outside the list a screen offers.
ICONS = [
    ("BATTERY", "battery", "Battery", "battery-full"),
    ("TEMPERATURE", "temperature", "Temperature", "thermometer"),
    ("WARNING", "warning", "Warning", "triangle-alert"),
    ("FAN", "fan", "Fan", "fan"),
    ("LIGHT", "light", "Light", "lightbulb"),
    ("CHECK", "check", "Check", "check"),
    ("LOCK", "lock", "Lock", "lock"),
    ("UNLOCK", "unlock", "Unlocked", "lock-open"),
    ("POWER", "power", "Power", "power"),
    ("CHARGE", "charge", "Charge", "zap"),
    ("BATTERY_LOW", "battery_low", "Battery low", "battery-low"),
    ("CHARGING", "charging", "Charging", "battery-charging"),
    ("WIND", "wind", "Air flow", "wind"),
    ("GAUGE", "gauge", "Gauge", "gauge"),
    ("TIMER", "timer", "Timer", "timer"),
    ("CLOCK", "clock", "Clock", "clock"),
    ("WIFI", "wifi", "Wi-Fi", "wifi"),
    ("BLUETOOTH", "bluetooth", "Bluetooth", "bluetooth"),
    ("NFC", "nfc", "NFC", "nfc"),
    ("KEY", "key", "Key", "key-round"),
    ("USER", "user", "User", "user"),
    ("HOME", "home", "Home", "house"),
    ("SETTINGS", "settings", "Settings", "settings"),
    ("INFO", "info", "Info", "info"),
    ("ERROR", "error", "Error", "circle-x"),
    ("OK", "ok", "OK", "circle-check"),
    ("BELL", "bell", "Bell", "bell"),
    ("HEART", "heart", "Heart", "heart"),
    ("STAR", "star", "Star", "star"),
    ("SPARKLES", "sparkles", "Sparkles", "sparkles"),
    ("DROPLET", "droplet", "Droplet", "droplet"),
    ("FILTER", "filter", "Filter", "funnel"),
    ("BIN", "bin", "Bin", "trash-2"),
    ("BRUSH", "brush", "Brush", "brush"),
    ("SUN", "sun", "Sun", "sun"),
    ("MOON", "moon", "Moon", "moon"),
    ("PLAY", "play", "Play", "play"),
    ("PAUSE", "pause", "Pause", "pause"),
    ("PLUS", "plus", "Plus", "plus"),
    ("MINUS", "minus", "Minus", "minus"),
    ("REFRESH", "refresh", "Refresh", "refresh-cw"),
    ("VOLUME", "volume", "Volume", "volume-2"),
    ("BOLT", None, None, "own:bolt"),
]

SIZES = [16, 24, 32, 48, 64]
# Our own shape below a size, where Lucide's blurs: its fan swirl reads only from 48 px.
OWN_BELOW = {"fan": ("own:fan", 48)}
STROKE = {16: 1, 24: 2, 32: 2, 48: 4, 64: 5}  # whole-pixel stroke widths
SS = 16  # supersampling


def own_icons(lucide):
    """Icons of our own in Lucide's form: a fan of four filled blades (Lucide's swirl blurs below 48 px) and the
    filled bolt the Battery screen inverts."""
    blade = [(11.4, 9.6), (11.4, 3.2), (12.4, 2.1), (14.6, 1.8), (16.6, 2.6), (17.5, 4.4), (16.9, 6.4), (15.0, 8.4),
             (13.0, 9.9)]
    fan = []
    for k in range(4):
        pts = blade
        for _ in range(k):
            pts = [(24 - y, x) for x, y in pts]  # a quarter turn about the middle
        fan.append(("polygon", {"points": " ".join(f"{x:.2f},{y:.2f}" for x, y in pts), "fill": "currentColor"}))
    fan.append(("circle", {"cx": "12", "cy": "12", "r": "2"}))
    bolt = [(tag, dict(a, fill="currentColor")) for tag, a in lucide["zap"]]
    return {"own:fan": fan, "own:bolt": bolt}


def load(folder, names):
    """The node lists of Lucide icons, read as text from their modules (which import React)."""
    out = {}
    for n in names:
        if n.startswith("own:"):
            continue
        t = open(os.path.join(folder, n + ".mjs"), encoding="utf-8").read()
        alias = re.match(r"export \{ default \} from '\./([\w-]+)\.mjs'", t)  # an old name of an icon
        if alias:
            t = open(os.path.join(folder, alias.group(1) + ".mjs"), encoding="utf-8").read()
        start = t.index("const __iconData = ") + 19
        lit = t[start : t.index("\n};", start) + 2]
        lit = re.sub(r"([{,]\s*)([A-Za-z_][\w-]*)\s*:", r'\1"\2":', lit)  # quote the keys
        out[n] = json.loads(lit)["node"]
    return out


class Flatten(BasePen):
    """Flattens a path into polylines of (x, y, anchor): anchor points are the path's own, the rest lie on curves."""

    def __init__(self):
        super().__init__(None)
        self.paths, self.cur = [], []

    def _moveTo(self, p):
        self._flush()
        self.cur = [(p[0], p[1], True)]

    def _lineTo(self, p):
        self.cur.append((p[0], p[1], True))

    def _curveToOne(self, p1, p2, p3):
        p0 = self.cur[-1]
        for k in range(1, 25):
            t = k / 24
            u = 1 - t
            self.cur.append((u**3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t**3 * p3[0],
                             u**3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t**3 * p3[1], k == 24))

    def _qCurveToOne(self, p1, p2):
        p0 = self.cur[-1]
        for k in range(1, 17):
            t = k / 16
            u = 1 - t
            self.cur.append((u * u * p0[0] + 2 * u * t * p1[0] + t * t * p2[0],
                             u * u * p0[1] + 2 * u * t * p1[1] + t * t * p2[1], k == 16))

    def _closePath(self):
        if self.cur:
            self.cur.append(self.cur[0])
        self._flush()

    def _endPath(self):
        self._flush()

    def _flush(self):
        if self.cur:
            self.paths.append(self.cur)
        self.cur = []

    def done(self):
        self._flush()
        return self.paths


def ellipse_points(cx, cy, rx, ry, n=96):
    pts = [(cx + rx * math.cos(2 * math.pi * k / n), cy + ry * math.sin(2 * math.pi * k / n), False) for k in range(n + 1)]
    return pts


def shapes(node):
    """(polylines, filled, extremes) of a Lucide node list in its 24-unit coordinates. extremes are the x and y
    values the grid fitting snaps (anchors, and the left/right/top/bottom of circles)."""
    lines, fills = [], []
    xs, ys = set(), set()
    for tag, a in node:
        f = lambda k, d=0.0: float(a.get(k, d))
        filled = a.get("fill") not in (None, "none")
        if tag == "path":
            pen = Flatten()
            parse_path(a["d"], pen)
            paths = pen.done()
            lines += paths
            if filled:
                fills += paths
        elif tag in ("circle", "ellipse"):
            rx = f("r") if tag == "circle" else f("rx")
            ry = f("r") if tag == "circle" else f("ry")
            lines.append(ellipse_points(f("cx"), f("cy"), rx, ry))
            xs.update((f("cx") - rx, f("cx") + rx))
            ys.update((f("cy") - ry, f("cy") + ry))
            if filled:
                fills.append(lines[-1])
        elif tag == "line":
            lines.append([(f("x1"), f("y1"), True), (f("x2"), f("y2"), True)])
        elif tag in ("polyline", "polygon"):
            nums = [float(v) for v in a["points"].replace(",", " ").split()]
            pts = [(x, y, True) for x, y in zip(nums[0::2], nums[1::2])]
            if tag == "polygon":
                pts.append(pts[0])
            lines.append(pts)
            if filled:
                fills.append(pts)
        elif tag == "rect":
            x, y, w, h, r = f("x"), f("y"), f("width"), f("height"), f("rx", a.get("ry", 0))
            r = min(r, w / 2, h / 2)
            xs.update((x, x + w))
            ys.update((y, y + h))
            if r <= 0:
                lines.append([(x, y, True), (x + w, y, True), (x + w, y + h, True), (x, y + h, True), (x, y, True)])
            else:
                pts = []
                for cx, cy, a0 in ((x + w - r, y + r, -90), (x + w - r, y + h - r, 0), (x + r, y + h - r, 90), (x + r, y + r, 180)):
                    for k in range(0, 17):
                        ang = math.radians(a0 + 90 * k / 16)
                        pts.append((cx + r * math.cos(ang), cy + r * math.sin(ang), k in (0, 16)))
                pts.append(pts[0])
                lines.append(pts)
        else:
            raise ValueError(f"unknown element {tag}")
    for pts in lines:
        for x, y, anchor in pts:
            if anchor:
                xs.add(x)
                ys.add(y)
    return lines, fills, sorted(xs), sorted(ys)


def fitter(values, scale, offset):
    """A piecewise-linear map of one axis that puts each value on the pixel grid (on pixel centres for an odd
    stroke, on pixel edges for an even one) and moves everything between with its neighbours, as hinting does."""
    src = [v * scale for v in values]
    dst = [round(v - offset) + offset for v in src]
    for k in range(1, len(dst)):  # keep the order
        dst[k] = max(dst[k], dst[k - 1])

    def f(v):
        x = v * scale
        if not src:
            return x
        if x <= src[0]:
            return x + dst[0] - src[0]
        if x >= src[-1]:
            return x + dst[-1] - src[-1]
        for k in range(1, len(src)):
            if x <= src[k]:
                span = src[k] - src[k - 1]
                t = (x - src[k - 1]) / span if span else 0
                return dst[k - 1] + t * (dst[k] - dst[k - 1])
        return x

    return f


def clean_corners(px, size):
    """Pixel-perfect 1-pixel lines: drops the extra pixel of each stair step (an L of three pixels on a slope),
    keeping real corners, whose two arms both run on."""
    on = lambda x, y: 0 <= x < size and 0 <= y < size and px[y][x]
    drop = []
    for y in range(size):
        for x in range(size):
            if not px[y][x]:
                continue
            nb = [(dx, dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1) if (dx or dy) and on(x + dx, y + dy)]
            if len(nb) != 2:
                continue
            (ax, ay), (bx, by) = nb
            if ax * bx + ay * by != 0 or (ax and ay) or (bx and by):
                continue  # not one horizontal and one vertical neighbour
            if on(x + 2 * ax, y + 2 * ay) and on(x + 2 * bx, y + 2 * by):
                continue  # a corner: both arms run on
            drop.append((x, y))
    for x, y in drop:
        px[y][x] = 0
    return px


def raster(node, size):
    w = STROKE[size]
    lines, fills, xs, ys = shapes(node)
    off = 0.5 if w % 2 else 0.0
    fx, fy = fitter(xs, size / 24.0, off), fitter(ys, size / 24.0, off)
    fit = lambda pts: [(fx(x), fy(y)) for x, y, _ in pts]
    if w == 1:
        img = Image.new("1", (size, size), 0)
        d = ImageDraw.Draw(img)
        for pts in fills:
            d.polygon([(x - 0.5, y - 0.5) for x, y in fit(pts)], fill=1)
        for pts in lines:
            q = [(round(x - 0.5), round(y - 0.5)) for x, y in fit(pts)]
            if len(q) == 1:
                d.point(q[0], fill=1)
            else:
                d.line(q, fill=1, width=1)
        px = [[1 if img.getpixel((x, y)) else 0 for x in range(size)] for y in range(size)]
        return clean_corners(px, size)
    big = size * SS
    img = Image.new("L", (big, big), 0)
    d = ImageDraw.Draw(img)
    sw = w * SS
    for pts in fills:
        d.polygon([(x * SS, y * SS) for x, y in fit(pts)], fill=255)
    for pts in lines:
        q = [(x * SS, y * SS) for x, y in fit(pts)]
        if len(q) > 1:
            d.line(q, fill=255, width=sw, joint="curve")
        for x, y in (q[0], q[-1]) if len(q) > 1 else q:  # round caps
            d.ellipse([x - sw / 2, y - sw / 2, x + sw / 2, y + sw / 2], fill=255)
    small = img.reduce(SS)
    return [[1 if small.getpixel((x, y)) >= 128 else 0 for x in range(size)] for y in range(size)]


def hand_drawn(size):
    """The icons drawn by hand for a size, from icons<size>.txt: {id: rows}, or {} without a file."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), f"icons{size}.txt")
    if not os.path.exists(path):
        return {}
    out, name = {}, None
    for line in open(path, encoding="utf-8"):
        line = line.rstrip("\n")
        m = re.fullmatch(r"\[(\w+)\]", line)
        if m:
            name = m.group(1)
            out[name] = []
        elif name and re.fullmatch(r"[.#]+", line):
            out[name].append([1 if c == "#" else 0 for c in line])
    for name, rows in out.items():
        if len(rows) != size or any(len(r) != size for r in rows):
            raise ValueError(f"icons{size}.txt: [{name}] is not {size} × {size}")
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lucide", default=os.path.join(ROOT, "node_modules/lucide-react/dist/esm/icons"))
    ap.add_argument("--out", default=os.path.join(ROOT, "firmware/components/core/services"))
    args = ap.parse_args()
    nodes = load(args.lucide, sorted({n for *_, n in ICONS} | {"zap"}))
    nodes.update(own_icons(nodes))

    h = [
        "// gfx_icons.h – The icons of the display screens. Generated by tools/fonts/gen_icons.py: do not edit.",
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        "typedef enum {",
    ]
    h += [f"  GFX_ICON_{e}," for e, *_ in ICONS]
    h += ["  GFX_ICON_COUNT", "} gfx_icon_t;", ""]
    offer = sum(1 for _, i, *_ in ICONS if i)
    h += [
        f"enum {{ kGfxIconOffered = {offer} }};  // the icons a screen offers: the first ones, all but the bolt",
        f"enum {{ kGfxIconSizes = {len(SIZES)} }};",
        "",
        "extern const uint8_t        g_gfxIconSize[kGfxIconSizes];  // " + ", ".join(map(str, SIZES)) + " px",
        "extern const char * const   g_gfxIconId[kGfxIconOffered];",
        "extern const char * const   g_gfxIconLabel[kGfxIconOffered];",
        "// Bitmap of icon i at size s: g_gfxIconBits[s] + i × (size × size / 8), rows top first, MSB = leftmost pixel.",
        "extern const uint8_t * const g_gfxIconBits[kGfxIconSizes];",
        "",
    ]
    c = [
        "// icons.c – The icons of the display screens. Generated by tools/fonts/gen_icons.py: do not edit.",
        "// Lucide icons (ISC license, tools/fonts/LICENSE-Lucide.txt): drawn by hand at 16 px (tools/fonts/icons16.txt),",
        "// rasterized with grid fitting at the bigger sizes, without anti-aliasing.",
        '#include "services/gfx_icons.h"',
        "",
        "const uint8_t g_gfxIconSize[kGfxIconSizes] = { " + ", ".join(map(str, SIZES)) + " };",
        "const char * const g_gfxIconId[kGfxIconOffered] = { " + ", ".join(f'"{i}"' for _, i, *_ in ICONS if i) + " };",
        "const char * const g_gfxIconLabel[kGfxIconOffered] = { " + ", ".join(f'"{l}"' for _, i, l, _ in ICONS if i) + " };",
        "",
    ]
    total = 0
    previews = {}
    for size in SIZES:
        hand = hand_drawn(size)
        c.append(f"static const uint8_t kBits{size}[] = {{")
        for e, i, _, name in ICONS:
            own, below = OWN_BELOW.get(name, (name, 0))
            rows = hand.get(i or e.lower()) or raster(nodes[own if size < below else name], size)
            previews[(e, size)] = rows
            data = []
            for row in rows:
                for k in range(0, size, 8):
                    v = 0
                    for b in range(8):
                        v = (v << 1) | row[k + b]
                    data.append(v)
            total += len(data)
            c.append(f"  // {e.lower()}")
            for k in range(0, len(data), 24):
                c.append("  " + ", ".join(f"0x{v:02X}" for v in data[k : k + 24]) + ",")
        c.append("};")
    c.append("const uint8_t * const g_gfxIconBits[kGfxIconSizes] = { " + ", ".join(f"kBits{s}" for s in SIZES) + " };")
    open(os.path.join(args.out, "gfx_icons.h"), "w").write("\n".join(h))
    open(os.path.join(args.out, "icons.c"), "w").write("\n".join(c) + "\n")
    print(f"wrote icons.c, gfx_icons.h: {len(ICONS)} icons, {total} bytes")

    if not os.environ.get("ICON_SHEET_DIR"):
        return
    # With ICON_SHEET_DIR=<folder>, a contact sheet to look at.
    pad = 4
    sheet = Image.new("L", (sum(SIZES) + pad * (len(SIZES) + 1), len(ICONS) * (64 + pad) + pad), 40)
    for r, (e, *_) in enumerate(ICONS):
        x = pad
        for size in SIZES:
            y = pad + r * (64 + pad) + (64 - size) // 2
            for yy, row in enumerate(previews[(e, size)]):
                for xx, v in enumerate(row):
                    sheet.putpixel((x + xx, y + yy), 255 if v else 0)
            x += size + pad
    sheet.save(os.path.join(os.environ["ICON_SHEET_DIR"], "icons.png"))


if __name__ == "__main__":
    sys.exit(main())
