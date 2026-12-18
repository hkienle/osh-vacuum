#!/usr/bin/env python3
"""Generates firmware/components/core/services/fonts.c, the bitmap fonts of the display screens.

    python3 tools/fonts/gen_fonts.py --pixel DIR [--inter DIR] [--out FILE]

Text sizes 2 to 4 and the big digits up to 25 px are Jersey 10, 15, 20 and 25 (The Soft Type Project Authors),
labels are Fusion Pixel 10px (TakWolf): pixel fonts, whose outlines lie on whole pixels at one size, so each glyph
is drawn exactly as designed, with no hinting and no anti-aliasing. Accented letters a font lacks are composed of its
own base letter and a mark taken from another of its letters; the few signs left are Inter at the same cap height.
Big digits from 28 px are Inter Bold, rendered at their size. The small font is the public-domain 5x7 font of
services/font5x7.c with composed accents. All but the 5x7 font are under the SIL Open Font License 1.1
(tools/fonts/LICENSE-*.txt).

--pixel DIR holds the fontsource packages, unpacked: for each of jersey-10, jersey-15, jersey-20, jersey-25 and
fusion-pixel-10px-proportional-tc, `npm pack @fontsource/<name>@5.3.1` and `tar xf` it into DIR/<name>.
--inter DIR holds the Inter WOFF files of @fontsource/inter (an app dependency, default
node_modules/@fontsource/inter/files).

Needs Pillow and fontTools (pip install pillow fonttools). The output is checked in; run this only to change the fonts.
"""

import argparse
import glob
import math
import os
import re
import sys
import unicodedata

from fontTools.pens.recordingPen import RecordingPen
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))

# Code points of the internal text form: printable ASCII, Latin-1 and Latin Extended-A.
TEXT_CPS = list(range(0x20, 0x7F)) + list(range(0xA0, 0x180))

# Pixel fonts: fontsource package and the size (px) at which its outlines lie on whole pixels.
PIXEL = {
    "jersey-10": 1400 / 75,
    "jersey-15": 27,
    "jersey-20": 34,
    "jersey-25": 41,
    "fusion-pixel-10px-proportional-tc": 10,
}

# (name, pixel font, line height, Inter weight for the signs it lacks). Line heights are 8 × the old scale, so
# layouts keep their rows; the label line holds the marks of capitals and the descenders.
TEXT_FONTS = [
    ("Label", "fusion-pixel-10px-proportional-tc", 13, 500),  # labels on tall displays
    ("M", "jersey-10", 16, 700),                              # text_size 2
    ("L", "jersey-15", 24, 700),                              # text_size 3
    ("XL", "jersey-20", 32, 700),                             # text_size 4
]

# Big digits: the pixel fonts' own (the height of "0" in pixels), then Inter Bold at these heights.
DIGIT_PIXEL = ["jersey-10", "jersey-15", "jersey-20", "jersey-25"]
DIGIT_HEIGHTS = [28, 32, 37, 42, 48, 55, 63, 72, 82, 94]
DIGIT_CHARS = "0123456789-+.,:% "

KERN_CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.,-'\"/:;()"


# ---------------------------------------------------------------- Inter

class Inter:
    def __init__(self, folder, weight):
        self.files = [os.path.join(folder, f"inter-{subset}-{weight}-normal.woff") for subset in ("latin", "latin-ext")]
        self.tt = [TTFont(f) for f in self.files]
        self.cmaps = [t.getBestCmap() for t in self.tt]
        self.upem = self.tt[0]["head"].unitsPerEm
        self._kern = {}

    def source(self, cp):
        for k, cmap in enumerate(self.cmaps):
            if cp in cmap:
                return k
        return None

    def pil(self, cp, size):
        k = self.source(cp)
        return None if k is None else ImageFont.truetype(self.files[k], size)

    def kern_units(self, left, right):
        """GPOS pair kerning (font units) of two characters of the latin subset."""
        cmap = self.cmaps[0]
        if left not in cmap or right not in cmap:
            return 0
        a, b = cmap[left], cmap[right]
        gpos = self.tt[0]["GPOS"].table
        total = 0
        lookups = set()
        for fr in gpos.FeatureList.FeatureRecord:
            if fr.FeatureTag == "kern":
                lookups.update(fr.Feature.LookupListIndex)
        for li in sorted(lookups):
            lookup = gpos.LookupList.Lookup[li]
            for st in lookup.SubTable:
                if lookup.LookupType == 9:
                    st = st.ExtSubTable
                if getattr(st, "LookupType", 2) != 2 or a not in st.Coverage.glyphs:
                    continue
                value = None
                if st.Format == 1:
                    ps = st.PairSet[st.Coverage.glyphs.index(a)]
                    for rec in ps.PairValueRecord:
                        if rec.SecondGlyph == b:
                            value = getattr(rec.Value1, "XAdvance", 0) or 0
                            break
                    if value is None:
                        continue  # the next subtable may have the pair
                else:
                    c1 = st.ClassDef1.classDefs.get(a, 0)
                    c2 = st.ClassDef2.classDefs.get(b, 0)
                    rec = st.Class1Record[c1].Class2Record[c2]
                    value = getattr(rec.Value1, "XAdvance", 0) or 0
                total += value
                break  # the first subtable that covers the pair applies
        return total


def render(font, ch):
    """Bitmap (list of rows of 0/1), left and top offset from the pen position on the baseline, and the advance.

    The glyph is drawn onto a canvas at a known pen position (getmask2's offsets put some glyphs a row off)."""
    size = font.size
    w, h = 4 * size + 8, 3 * size + 8
    px, py = size, 2 * size  # pen on the baseline
    img = Image.new("1", (w, h), 0)
    d = ImageDraw.Draw(img)
    d.fontmode = "1"
    d.text((px, py), ch, font=font, fill=1, anchor="ls")
    box = img.getbbox()
    adv = int(round(font.getlength(ch)))
    if not box:
        return [], 0, 0, adv
    x0, y0, x1, y1 = box
    rows = [[1 if img.getpixel((x, y)) else 0 for x in range(x0, x1)] for y in range(y0, y1)]
    return rows, x0 - px, y0 - py, adv


# ---------------------------------------------------------------- pixel fonts

class Glyph:
    """The pixels of a glyph, x from the pen and y from the baseline (-1 is the row just above it), and its advance."""

    def __init__(self, px, adv):
        self.px, self.adv = set(px), adv

    def box(self):
        if not self.px:
            return None
        xs = [x for x, _ in self.px]
        ys = [y for _, y in self.px]
        return min(xs), min(ys), max(xs), max(ys)

    def moved(self, dx, dy):
        return {(x + dx, y + dy) for x, y in self.px}

    def rows(self):
        """Rows of the ink box, its left and its top."""
        b = self.box()
        if not b:
            return [], 0, 0
        x0, y0, x1, y1 = b
        return [[1 if (x, y) in self.px else 0 for x in range(x0, x1 + 1)] for y in range(y0, y1 + 1)], x0, y0


def winding(contours, px, py):
    """Whether a point is inside outlines (non-zero winding)."""
    w = 0
    for c in contours:
        for k in range(len(c)):
            (x0, y0), (x1, y1) = c[k], c[(k + 1) % len(c)]
            if (y0 <= py < y1 or y1 <= py < y0) and x0 + (py - y0) * (x1 - x0) / (y1 - y0) > px:
                w += 1 if y1 > y0 else -1
    return w != 0


class PixelFont:
    """A pixel font at the size where its outlines lie on whole pixels: a pixel is on when its centre is inside."""

    def __init__(self, folder, name):
        files = []
        for subset in ("latin", "latin-ext"):
            files += sorted(glob.glob(os.path.join(folder, name, "**", f"{name}-{subset}-400-normal.woff"), recursive=True))
        if not files:
            raise SystemExit(f"{name} is not in {folder} (see the help at the top of this script)")
        self.name = name
        self.tt = [TTFont(f) for f in files]
        self.cmaps = [tt.getBestCmap() for tt in self.tt]

    def glyph(self, cp):
        for tt, cmap in zip(self.tt, self.cmaps):
            if cp in cmap:
                break
        else:
            return None
        s = PIXEL[self.name] / tt["head"].unitsPerEm
        pen = RecordingPen()
        tt.getGlyphSet()[cmap[cp]].draw(pen)
        contours, cur = [], []
        for op, pts in pen.value:
            if op == "moveTo":
                cur = [pts[0]]
            elif op == "lineTo":
                cur.append(pts[0])
            elif op in ("closePath", "endPath"):
                if cur:
                    contours.append([(x * s, -y * s) for x, y in cur])
                cur = []
            else:
                raise SystemExit(f"{self.name} U+{cp:04X}: a curve, not a pixel outline")
        px = set()
        pts = [q for c in contours for q in c]
        for x, y in pts:
            if abs(x - round(x)) > 0.02 or abs(y - round(y)) > 0.02:
                raise SystemExit(f"{self.name} U+{cp:04X}: not on whole pixels at {PIXEL[self.name]} px")
        if pts:
            for y in range(math.floor(min(q[1] for q in pts)), math.ceil(max(q[1] for q in pts))):
                for x in range(math.floor(min(q[0] for q in pts)), math.ceil(max(q[0] for q in pts))):
                    if winding(contours, x + 0.5, y + 0.5):
                        px.add((x, y))
        return Glyph(px, int(round(tt["hmtx"][cmap[cp]][0] * s)))


def decompose(cp):
    """Base letter and marks of the canonical decomposition, every level, or None."""
    parts = unicodedata.decomposition(chr(cp)).split()
    if not parts or parts[0].startswith("<"):
        return None
    base, marks = int(parts[0], 16), [int(q, 16) for q in parts[1:]]
    sub = decompose(base)
    return (sub[0], sub[1] + marks) if sub else (base, marks)


BELOW = {0x0326, 0x0327, 0x0328}  # comma below, cedilla, ogonek

def top_span(px):
    """Left and right of the top quarter of a letter (at least its two top rows)."""
    y0 = min(y for _, y in px)
    y1 = max(y for _, y in px)
    rows = max(2, (y1 - y0 + 1) // 4)
    xs = [x for x, y in px if y < y0 + rows]
    return min(xs), max(xs)


def touches(a, b):
    return any((x + dx, y + dy) in b for x, y in a for dx in (-1, 0, 1) for dy in (-1, 0, 1))


class Composer:
    """The glyphs of a text font: the pixel font's own, then accented letters composed of its own base letter and a
    mark taken from another of its letters, a few signs built of its own glyphs, then Inter at the same cap height."""

    def __init__(self, font, fallback, superscript):
        self.font, self.fallback, self.superscript = font, fallback, superscript
        self.own = {}
        for cp in TEXT_CPS + [0x0131, 0x2019]:
            g = font.glyph(cp)
            if g is not None:
                self.own[cp] = g
        self.cap_top = self.own[ord("H")].box()[1]
        # A few fonts (Fusion Pixel's Chinese cut) give Latin signs a whole em: give them their ink and a pixel each side.
        em = round(PIXEL[font.name])
        for cp, g in self.own.items():
            b = g.box()
            if b and cp < 0x2000 and g.adv >= em and b[2] - b[0] + 1 <= g.adv // 2:
                self.own[cp] = Glyph(g.moved(1 - b[0], 0), b[2] - b[0] + 3)
        if self.own[0x20].adv > em // 2:
            self.own[0x20] = Glyph(set(), (em + 1) // 3 + 1)
        self.how = {}

    def get(self, cp):
        if cp in self.own:
            self.how[cp] = "own"
            return self.own[cp]
        g = self.compose(cp)
        if g is not None:
            self.how[cp] = "composed"
            return g
        g = self.fallback(cp)
        if g is not None:
            self.how[cp] = "Inter"
        return g

    def letter(self, cp):
        if cp in self.own:
            return self.own[cp]
        return self.compose(cp)

    def dotless(self, cp):
        """ı or ȷ: the font's own, or i or j without its dot (the top part, apart from the stem)."""
        if cp == ord("i") and 0x0131 in self.own:
            return self.own[0x0131]
        g = self.own[cp]
        parts = []
        left = set(g.px)
        while left:
            stack, part = [left.pop()], set()
            while stack:
                x, y = stack.pop()
                part.add((x, y))
                for d in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)):
                    q = (x + d[0], y + d[1])
                    if q in left:
                        left.discard(q)
                        stack.append(q)
            parts.append(part)
        if len(parts) < 2:
            return g
        top = min(parts, key=lambda q: min(y for _, y in q))
        return Glyph(g.px - top, g.adv)

    def apostrophe(self):
        """The lighter of ’ and ' (a pixel font may draw ’ as a heavy comma)."""
        q = [g for g in (self.own.get(0x2019), self.own.get(0x27)) if g is not None and g.px]
        return min(q, key=lambda g: len(g.px))

    def donor_mark(self, mark, upper):
        """(mark pixels, box of the base they were on) from a letter of the font with this mark, of the case asked
        for when there is one."""
        found = []
        for cp, g in self.own.items():
            d = decompose(cp)
            if not d or d[1] != [mark] or d[0] not in self.own:
                continue
            base = self.dotless(d[0]) if chr(d[0]) in "ij" and mark not in BELOW else self.own[d[0]]
            bb = base.box()
            if mark in BELOW:
                px = {(x, y) for x, y in g.px - base.px if y > max(0, bb[3]) - 1}
            else:
                px = {(x, y) for x, y in g.px - base.px if y < bb[1]}
            if px:
                found.append((chr(d[0]).isupper() != upper, cp, px, bb, base))
        if not found:
            return None
        _, _, px, bb, base = min(found, key=lambda q: q[:2])
        self.donor_base = base.px
        return px, bb

    def compose(self, cp):
        o = self.own
        if cp == 0x00AD:
            return o.get(ord("-"))
        if cp == 0x0131:
            return self.dotless(ord("i"))
        if cp in (0x00B9, 0x00B2, 0x00B3):
            s = self.superscript(cp)
            b = s.box()
            lsb = o[ord("1")].box()[0]
            return Glyph(s.moved(lsb - b[0], self.cap_top - b[1]), b[2] - b[0] + 2 + lsb)
        if cp in (0x0132, 0x0133):  # Ĳ ĳ
            a, b = (o[ord("I")], o[ord("J")]) if cp == 0x0132 else (o[ord("i")], o[ord("j")])
            return Glyph(a.px | b.moved(a.adv, 0), a.adv + b.adv)
        if cp == 0x0149:  # ŉ
            a, n = self.apostrophe(), o[ord("n")]
            dx = a.box()[2] + 2 - n.box()[0]
            return Glyph(a.px | n.moved(dx, 0), dx + n.adv)
        if cp in (0x013F, 0x0140):  # Ŀ ŀ: L and l with a middle dot
            base, dot = o[ord("L" if cp == 0x013F else "l")], o[0xB7]
            top = base.box()[1]
            right = max(x for x, y in base.px if y <= top + 1)
            db = dot.box()
            dx = right + 2 - db[0]
            return Glyph(base.px | dot.moved(dx, 0), max(base.adv, dx + db[2] + 2))
        if cp == 0x00B5:  # µ: u with its left stem down to the descenders
            u, p = o[ord("u")], o[ord("p")]
            ub = u.box()
            stem = [x for x in range(ub[0], ub[2] + 1) if (x, ub[1]) in u.px]
            stem = [x for x in stem if x - stem[0] < len(stem) and all(s in stem for s in range(stem[0], x + 1))]
            depth = p.box()[3]
            return Glyph(u.px | {(x, y) for x in stem for y in range(0, depth + 1)}, u.adv)
        if cp == 0x00B1:  # ±
            plus = o[ord("+")]
            b = plus.box()
            th = sum(1 for y in range(b[1], b[3] + 1) if all((x, y) in plus.px for x in range(b[0], b[2] + 1)))
            bar = {(x, b[3] + 1 + th + k) for x in range(b[0], b[2] + 1) for k in range(th)}
            g = plus.px | bar
            lift = max(y for _, y in g) + 1
            return Glyph({(x, y - lift) for x, y in g}, plus.adv)
        if cp == 0x00AC:  # ¬
            m = o[ord("-")]
            b = m.box()
            th = b[3] - b[1] + 1
            return Glyph(m.px | {(x, y) for x in range(b[2] - th + 1, b[2] + 1) for y in range(b[3] + 1, b[3] + 1 + 2 * th)},
                         m.adv)
        if cp in (0x0141, 0x0142):  # Ł ł: a stroke through the stem
            base = o[ord("L" if cp == 0x0141 else "l")]
            b = base.box()
            col = {}
            for x, y in base.px:
                col[x] = col.get(x, 0) + 1
            sx = max(col, key=lambda x: (col[x], -x))
            mid = (b[1] + b[3]) // 2 + (1 if cp == 0x0141 else 0)
            return Glyph(base.px | {(sx - 1, mid + 1), (sx + 1, mid - 1)}, base.adv)
        d = decompose(cp)
        if not d:
            return None
        base_cp, marks = d
        if base_cp not in o:
            return None
        if cp == 0x0123:  # ģ: its cedilla is a turned comma above, here an acute
            marks = [0x0301]
        g = self.dotless(base_cp) if chr(base_cp) in "ij" and any(m not in BELOW for m in marks) else o[base_cp]
        px = set(g.px)
        adv = g.adv
        for mark in marks:
            bb = Glyph(px, adv).box()
            if mark == 0x030C and chr(base_cp) in "dltL":  # the caron of ď ľ ť Ľ is an apostrophe beside the stem
                a = self.apostrophe()
                ab = a.box()
                right = max(x for x, y in px if y <= bb[1] + 1)
                dx = right + 2 - ab[0]
                px |= a.moved(dx, bb[1] - ab[1])
                adv = max(adv, dx + ab[2] + 2)
                continue
            upper = chr(base_cp).isupper() or bb[1] <= self.cap_top
            found = self.donor_mark(mark, upper)
            if found is None and mark == 0x030B:  # double acute: two acutes
                acute = self.donor_mark(0x0301, upper)
                if acute:
                    m, dbb = acute
                    w = max(x for x, _ in m) - min(x for x, _ in m) + 1
                    found = ({(x + s, y) for x, y in m for s in (-(w // 2 + 1), w // 2 + 1)}, dbb)
            if found is None and mark == 0x0328:  # ogonek
                found = ({(bb[2] - 1, bb[3] + 1), (bb[2], bb[3] + 2)}, bb)
            if found is None:
                return None
            m, dbb = found
            if mark == 0x0328:
                dx = bb[2] - dbb[2]
            elif mark in BELOW:
                dx = ((bb[0] + bb[2]) - (dbb[0] + dbb[2]) + 1) // 2
            else:  # over the top of the letter: the stem of J, ĥ and ĵ, the apex of Â
                dx = (sum(top_span(px)) - sum(top_span(self.donor_base)) + 1) // 2
            dy = (bb[3] - dbb[3]) if mark in BELOW else (bb[1] - dbb[1])
            m = {(x + dx, y + dy) for x, y in m}
            for _ in range(3):  # keep a mark above off its letter
                if mark in BELOW or not touches(m, px):
                    break
                m = {(x, y - 1) for x, y in m}
            px |= m
        return Glyph(px, adv)


def inter_glyph(inter, cap_h):
    """Inter at the size whose capitals are cap_h pixels tall, as a fallback for the signs a pixel font lacks."""
    size = cap_h
    while len(render(inter.pil(ord("H"), size), "H")[0]) < cap_h:
        size += 1
    if len(render(inter.pil(ord("H"), size), "H")[0]) > cap_h:
        size -= 1

    def get(cp):
        pil = inter.pil(cp, size)
        if pil is None:
            return None
        rows, ox, oy, adv = render(pil, chr(cp))
        return Glyph({(ox + x, oy + y) for y, r in enumerate(rows) for x, v in enumerate(r) if v}, adv)

    return get


# ---------------------------------------------------------------- small font (5x7 + composed accents)

def load_5x7():
    src = open(os.path.join(ROOT, "firmware/components/core/services/font5x7.c"), encoding="utf-8").read()
    body = src[src.index("g_font5x7[][5] = {") :]
    glyphs = [[int(v, 16) for v in m.group(1).split(",")] for m in re.finditer(r"\{\s*(0x[^}]*)\}", body)]
    assert len(glyphs) == 96, len(glyphs)
    return {0x20 + k: [[(cols[x] >> y) & 1 for x in range(5)] for y in range(8)] for k, cols in enumerate(glyphs)}


def pattern(*lines):
    return [[1 if c == "#" else 0 for c in line] for line in lines]


MARKS_ABOVE = {
    0x0300: pattern(".#...", "..#.."),  # grave
    0x0301: pattern("...#.", "..#.."),  # acute
    0x0302: pattern("..#..", ".#.#."),  # circumflex
    0x0303: pattern(".##.#", "#..#."),  # tilde
    0x0304: pattern(".###."),           # macron
    0x0306: pattern("#...#", ".###."),  # breve
    0x0307: pattern("..#.."),           # dot above
    0x0308: pattern(".#.#."),           # diaeresis
    0x030A: pattern("..#..", ".#.#."),  # ring above (closed by the letter's top)
    0x030B: pattern("..#.#", ".#.#."),  # double acute
    0x030C: pattern(".#.#.", "..#.."),  # caron
}
MARKS_BELOW = {0x0327: (2, 1), 0x0328: (3, 1), 0x0326: (2, 1)}  # cedilla, ogonek, comma below: column, rows

# Letters without a canonical decomposition (and a few signs), 5 columns × 8 rows, row 7 below the baseline.
SPECIAL = {
    0x00A0: pattern("....."),
    0x00AD: pattern(".....", ".....", ".....", "#####"),
    0x00A1: pattern("..#..", ".....", "..#..", "..#..", "..#..", "..#..", "..#.."),
    0x00BF: pattern("..#..", ".....", "..#..", "...#.", "....#", "#...#", ".###."),
    0x00A2: pattern("..#..", ".####", "#.#..", "#.#..", "#.#..", ".####", "..#.."),
    0x00A3: pattern("..##.", ".#..#", ".#...", "###..", ".#...", ".#..#", "#.##."),
    0x00A5: pattern("#...#", ".#.#.", "#####", "..#..", "#####", "..#..", "..#.."),
    0x00A7: pattern(".###.", "#....", ".##..", "#..#.", ".##..", "...#.", "###.."),
    0x00A9: pattern(".###.", "#...#", "#.#.#", "##..#", "#.#.#", "#...#", ".###."),
    0x00AE: pattern(".###.", "#...#", "##.##", "#.#.#", "##.##", "#...#", ".###."),
    0x00AB: pattern(".....", "..#.#", ".#.#.", "#.#..", ".#.#.", "..#.#"),
    0x00BB: pattern(".....", "#.#..", ".#.#.", "..#.#", ".#.#.", "#.#.."),
    0x00B1: pattern("..#..", "..#..", "#####", "..#..", "..#..", ".....", "#####"),
    0x00B2: pattern(".##..", "...#.", "..#..", ".#...", ".###."),
    0x00B3: pattern(".##..", "...#.", "..#..", "...#.", ".##.."),
    0x00B9: pattern("..#..", ".##..", "..#..", "..#..", ".###."),
    0x00B5: pattern(".....", ".....", "#...#", "#...#", "#...#", "#..##", "##.#.", "#...."),
    0x00B7: pattern(".....", ".....", ".....", "..#.."),
    0x00B4: pattern("...#.", "..#.."),
    0x00A8: pattern(".#.#."),
    0x00AF: pattern("#####"),
    0x00B8: pattern(".....", ".....", ".....", ".....", ".....", ".....", ".....", "..##."),
    0x00AC: pattern(".....", ".....", "#####", "....#", "....#"),
    0x00D7: pattern(".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#"),
    0x00F7: pattern(".....", "..#..", ".....", "#####", ".....", "..#.."),
    0x00C6: pattern(".####", "#.#..", "#.#..", "#####", "#.#..", "#.#..", "#.###"),
    0x00E6: pattern(".....", ".....", "##.#.", "..#.#", ".####", "#.#..", ".#.##"),
    0x0152: pattern(".####", "#.#..", "#.#..", "#.###", "#.#..", "#.#..", ".####"),
    0x0153: pattern(".....", ".....", ".#.#.", "#.#.#", "#.###", "#.#..", ".#.##"),
    0x00D8: pattern(".####", "#..##", "#.#.#", "#.#.#", "#.#.#", "##..#", "####."),
    0x00F8: pattern(".....", "....#", ".###.", "#.#.#", "#.#.#", "##..#", "####."),
    0x00DF: pattern(".##..", "#..#.", "#.#..", "#..#.", "#...#", "#...#", "#.##."),
    0x00D0: pattern("###..", "#..#.", "#...#", "###.#", "#...#", "#..#.", "###.."),
    0x0110: pattern("###..", "#..#.", "#...#", "###.#", "#...#", "#..#.", "###.."),
    0x00F0: pattern(".#.#.", "..#..", ".#.#.", "....#", ".####", "#...#", ".###."),
    0x0111: pattern("...#.", "..###", "...#.", ".###.", "#..#.", "#..#.", ".###."),
    0x00DE: pattern("#....", "####.", "#...#", "#...#", "####.", "#....", "#...."),
    0x00FE: pattern("#....", "#....", "####.", "#...#", "#...#", "####.", "#....", "#...."),
    0x0126: pattern("#...#", "#####", "#...#", "#####", "#...#", "#...#", "#...#"),
    0x0127: pattern(".#...", "###..", ".#...", ".###.", ".#..#", ".#..#", ".#..#"),
    0x0131: pattern(".....", ".....", ".##..", "..#..", "..#..", "..#..", ".###."),
    0x0138: pattern(".....", ".....", "#..#.", "#.#..", "##...", "#.#..", "#..#."),
    0x0141: pattern(".#...", ".#...", ".#.#.", ".##..", "##...", ".#...", ".####"),
    0x0142: pattern(".##..", "..#..", "..#.#", "..##.", ".##..", "#.#..", ".###."),
    0x013F: pattern("#....", "#....", "#....", "#..#.", "#....", "#....", "#####"),
    0x0140: pattern(".##..", "..#..", "..#..", "..#.#", "..#..", "..#..", ".###."),
    0x0166: pattern("#####", "..#..", "..#..", ".###.", "..#..", "..#..", "..#.."),
    0x0167: pattern(".#...", ".#...", "###..", ".#...", "###..", ".#..#", "..##."),
    0x014A: pattern("#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#", "#.##.", "..#.."),
    0x014B: pattern(".....", ".....", "#.##.", "##..#", "#...#", "#...#", "#...#", "..##."),
    0x017F: pattern("..##.", ".#...", ".#...", ".#...", ".#...", ".#...", ".#..."),
    0x0149: pattern("#....", "#....", "#.##.", ".#..#", ".#..#", ".#..#", ".#..#"),
}


# Superscript one, two and three of the label font and text_size 2, 3 × 5.
TINY_SUP = {
    0xB9: pattern(".#.", "##.", ".#.", ".#.", "###"),
    0xB2: pattern("##.", "..#", ".#.", "#..", "###"),
    0xB3: pattern("##.", "..#", ".#.", "..#", "##."),
}


def top_row(g):
    for y, row in enumerate(g):
        if any(row):
            return y
    return 8


def squash(g):
    """The seven rows of a capital in five (rows 2–6), dropping the two rows that lose the least of its shape."""
    rows = g[:7]
    best = None
    for a in range(1, 6):
        for b in range(a + 1, 6):
            cost = 0
            for r in (a, b):
                same = rows[r] == rows[r - 1] or rows[r] == rows[r + 1]
                cost += 0 if same else 2 if any(rows[r]) else 1
            cost += 1 if b == a + 1 else 0
            if best is None or cost < best[0]:
                best = (cost, a, b)
    kept = [rows[r] for r in range(7) if r not in best[1:]]
    return [[0] * 5, [0] * 5] + kept + [g[7]]


def compose(base_cp, marks, font):
    if base_cp == ord("i"):
        base = SPECIAL[0x0131]
    elif base_cp == ord("j"):
        base = pattern(".....", ".....", "...#.", "....#", "....#", "#...#", ".###.")
    else:
        base = font.get(base_cp)
    if base is None:
        return None
    g = [list(r) for r in base] + [[0] * 5 for _ in range(8 - len(base))]
    for mark in marks:
        if mark in MARKS_BELOW:
            col, _ = MARKS_BELOW[mark]
            g[7][col] = 1
            if mark == 0x0328:
                g[7][col + 1 if col < 4 else col] = 1
            continue
        if mark not in MARKS_ABOVE:
            return None
        m = MARKS_ABOVE[mark]
        if mark == 0x030C and chr(base_cp) in "dltL":  # the caron of ď ľ ť Ľ is an apostrophe
            g[0][4] = g[1][4] = 1
            continue
        top = top_row(g)
        if len(m) <= top - 1:
            bottom = top - 2
        elif len(m) <= top:
            bottom = top - 1
        else:
            g = squash(g)
            bottom = top_row(g) - 1
        for k, row in enumerate(m):
            y = bottom - (len(m) - 1) + k
            for x in range(5):
                if row[x] and y >= 0:
                    g[y][x] = 1
    return g


def small_glyph(cp, font):
    if cp in SPECIAL:
        g = SPECIAL[cp]
        return [list(r) for r in g] + [[0] * 5 for _ in range(8 - len(g))]
    if cp in font and cp < 0x7F:
        return font[cp]
    if cp == 0x00B0:
        return font[0x7F]
    parts = unicodedata.decomposition(chr(cp)).split()
    if not parts or parts[0].startswith("<"):
        return None
    base = int(parts[0], 16)
    marks = [int(p, 16) for p in parts[1:]]
    # A decomposition may decompose again (ǖ → ü + macron); the range here needs one level.
    sub = unicodedata.decomposition(chr(base)).split()
    if sub and not sub[0].startswith("<") and base > 0x7F:
        marks = [int(p, 16) for p in sub[1:]] + marks
        base = int(sub[0], 16)
    return compose(base, marks, font)


# ---------------------------------------------------------------- output

class Font:
    def __init__(self, name, line_h, baseline):
        self.name, self.line_h, self.baseline = name, line_h, baseline
        self.glyphs = []  # (cp, rows, x, y_top, adv)
        self.kern = []    # (left, right, dx)

    def add(self, cp, rows, x, y_top, adv):
        self.glyphs.append((cp, rows, x, y_top, adv))


def emit(fonts, digit_fonts, kern_base, out):
    lines = [
        "// fonts.c – Bitmap fonts of the display screens. Generated by tools/fonts/gen_fonts.py: do not edit.",
        "// Drawn from Jersey 10/15/20/25 (The Soft Type Project Authors), Fusion Pixel 10px (TakWolf) and Inter (The Inter",
        "// Project Authors), all SIL Open Font License 1.1 (tools/fonts/LICENSE-*.txt), with accents composed where a font",
        "// has none; the small font is the public-domain 5×7 font with composed accents.",
        '#include "services/gfx_fonts.h"',
        "",
    ]
    total = 0

    def one(f):
        nonlocal total
        bits = []
        glyphs = []
        for cp, rows, x, y, adv in sorted(f.glyphs):
            off = len(bits)
            h = len(rows)
            w = len(rows[0]) if rows else 0
            acc, n = 0, 0
            for row in rows:
                for v in row:
                    acc = (acc << 1) | v
                    n += 1
                    if n == 8:
                        bits.append(acc)
                        acc, n = 0, 0
            if n:
                bits.append(acc << (8 - n))
            assert 0 <= w < 256 and 0 <= h < 256 and -128 <= x < 128 and -128 <= y < 128 and 0 <= adv < 256
            glyphs.append(f"  {{ 0x{cp:04X}, {off}, {w}, {h}, {adv}, {x}, {y} }},")
        assert len(bits) < 65536
        n = f.name
        lines.append(f"static const uint8_t kBits{n}[] = {{")
        for k in range(0, len(bits), 24):
            lines.append("  " + ", ".join(f"0x{b:02X}" for b in bits[k : k + 24]) + ",")
        lines.append("};")
        lines.append(f"static const gfx_glyph_t kGlyphs{n}[] = {{  // code point, bits, w, h, advance, x, y")
        lines.extend(glyphs)
        lines.append("};")
        kern = "NULL"
        if f.kern:
            lines.append(f"static const gfx_kern_t kKern{n}[] = {{")
            row = []
            for a, b, dx in sorted(f.kern):
                row.append(f"{{ 0x{a:02X}, 0x{b:02X}, {dx} }}")
            for k in range(0, len(row), 6):
                lines.append("  " + ", ".join(row[k : k + 6]) + ",")
            lines.append("};")
            kern = f"kKern{n}"
        lines.append(
            f"const gfx_font_t g_gfxFont{n} = {{ {f.line_h}, {f.baseline}, {f.cap_h}, {len(glyphs)}, {len(f.kern)}, "
            f"kGlyphs{n}, kBits{n}, {kern} }};"
        )
        lines.append("")
        total += len(bits) + 10 * len(glyphs) + 3 * len(f.kern) + 16

    for f in fonts + digit_fonts:
        one(f)
    lines.append("const gfx_font_t * const g_gfxDigitFonts[] = { " + ", ".join(f"&g_gfxFont{f.name}" for f in digit_fonts) + " };")
    lines.append(f"const uint8_t g_gfxDigitFontCount = {len(digit_fonts)};")
    lines.append("")
    lines.append("// The ASCII letter whose kerning an accented letter uses (0: none), for U+00C0 … U+017F.")
    lines.append("const uint8_t g_gfxKernBase[0x180 - 0xC0] = {")
    vals = [kern_base.get(cp, 0) for cp in range(0xC0, 0x180)]
    for k in range(0, len(vals), 16):
        lines.append("  " + ", ".join(f"0x{v:02X}" for v in vals[k : k + 16]) + ",")
    lines.append("};")
    open(out, "w", encoding="utf-8").write("\n".join(lines) + "\n")
    return total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pixel", required=True, help="folder of the unpacked fontsource pixel font packages")
    ap.add_argument("--inter", default=os.path.join(ROOT, "node_modules/@fontsource/inter/files"))
    ap.add_argument("--out", default=os.path.join(ROOT, "firmware/components/core/services/fonts.c"))
    args = ap.parse_args()

    fonts = []
    missing = []

    # Small font.
    f5 = load_5x7()
    small = Font("Small", 8, 7)
    small.cap_h = 7
    for cp in TEXT_CPS:
        g = small_glyph(cp, f5)
        if g is None:
            missing.append(("Small", cp))
            continue
        h = max([y + 1 for y in range(8) if any(g[y])] or [0])
        small.add(cp, [row[:5] for row in g[:h]] if h else [], 0, 0, 6)
    fonts.append(small)

    kern_base = {}
    for cp in range(0xC0, 0x180):
        parts = unicodedata.decomposition(chr(cp)).split()
        if parts and not parts[0].startswith("<") and int(parts[0], 16) < 0x80:
            kern_base[cp] = int(parts[0], 16)

    pixel = {}

    def pixel_font(name):
        if name not in pixel:
            pixel[name] = PixelFont(args.pixel, name)
        return pixel[name]

    def from_rows(rows, x=0, y=0):
        return Glyph({(x + i, y + j) for j, r in enumerate(rows) for i, v in enumerate(r) if v}, 0)

    # Superscripts: the digits of a smaller font (tiny ones for the two smallest).
    def sup_m(cp):
        return pixel_font("jersey-10").glyph(ord("0") + {0xB9: 1, 0xB2: 2, 0xB3: 3}[cp])

    sups = {"Label": lambda cp: from_rows(TINY_SUP[cp]), "M": lambda cp: from_rows(TINY_SUP[cp]), "L": sup_m, "XL": sup_m}

    for name, source, line_h, weight in TEXT_FONTS:
        pf = pixel_font(source)
        cap_h = -pf.glyph(ord("H")).box()[1]
        comp = Composer(pf, inter_glyph(Inter(args.inter, weight), cap_h), sups[name])
        glyphs = {}
        for cp in TEXT_CPS:
            g = comp.get(cp)
            if g is None:
                missing.append((name, cp))
            else:
                glyphs[cp] = g
        descent = max(glyphs[ord(c)].box()[3] + 1 for c in "gjpqy")
        baseline = line_h - descent
        f = Font(name, line_h, baseline)
        f.cap_h = cap_h
        over = []  # glyphs whose marks reach out of the line box, as letters do in any font
        for cp, g in glyphs.items():
            rows, x, y = g.rows()
            top = baseline + y
            if top < 0 or top + len(rows) > line_h:
                over.append(chr(cp))
            f.add(cp, rows, x, top, g.adv)
        fonts.append(f)
        how = lambda k: "".join(chr(c) for c in TEXT_CPS if comp.how.get(c) == k)
        print(f"{name} ({source}): cap {cap_h}, baseline {baseline}/{line_h}; composed {how('composed')}; "
              f"Inter {how('Inter')}; out of the line box {''.join(over)}")

    digit_fonts = []

    def digits_font(height, rendered, gap):
        f = Font(f"D{height}", height, height)
        f.cap_h = height
        cell = max(rendered[c].adv for c in "0123456789")
        cell = max(cell, max(rendered[c].box()[2] - rendered[c].box()[0] + 1 for c in "0123456789") + gap)
        for c in DIGIT_CHARS:
            g = rendered[c]
            rows, ox, oy = g.rows()
            adv = g.adv
            if c in "0123456789":  # tabular: every digit in the same cell, centred
                ox = (cell - len(rows[0])) // 2
                adv = cell
            elif c in ".,:":
                ox = gap
                adv = len(rows[0]) + 2 * gap
            f.add(ord(c), rows, ox, height + oy, adv)
        digit_fonts.append(f)

    for source in DIGIT_PIXEL:
        pf = pixel_font(source)
        rendered = {c: pf.glyph(ord(c)) for c in DIGIT_CHARS}
        height = -rendered["0"].box()[1]
        digits_font(height, rendered, max(1, height // 10))

    inter = Inter(args.inter, 700)
    for height in DIGIT_HEIGHTS:
        size = height
        while True:
            rows, _, _, _ = render(inter.pil(ord("0"), size), "0")
            if len(rows) >= height:
                break
            size += 1
        if len(rows) > height:
            size -= 1
        pil = inter.pil(ord("0"), size)
        rendered = {}
        for c in DIGIT_CHARS:
            rows, ox, oy, adv = render(pil, c)
            rendered[c] = Glyph({(ox + x, oy + y) for y, r in enumerate(rows) for x, v in enumerate(r) if v}, adv)
        digits_font(height, rendered, max(1, size // 10))

    total = emit(fonts, digit_fonts, kern_base, args.out)
    print(f"wrote {os.path.relpath(args.out, ROOT)}: about {total} bytes of tables")
    if missing:
        print("no glyph:", ", ".join(f"{n} U+{cp:04X}" for n, cp in missing))


if __name__ == "__main__":
    sys.exit(main())
