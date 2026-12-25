"""A figure is a list of plain drawing steps with named colors, and two painters show it.

paper() writes an SVG with serif type and thin lines, for a light page. pixels() sets whole pixels without
smoothing, with the font of Ray's stats plate, for a dark one.
"""
import base64
import io
import math
import re
import subprocess
from contextlib import contextmanager
from pathlib import Path

import numpy as np
from PIL import Image, ImageFont

NAMES = ("page", "ink", "thin", "faint", "accent")
LIGHT = dict(zip(NAMES, ("#ffffff", "#1a1a1a", "#707070", "#cdcdcd", "#b0341e")))
DARK = dict(zip(NAMES, ("#07090d", "#d6d6cc", "#8b939e", "#3d4653", "#ff6b4a")))
FONT = Path(__file__).resolve().parents[2] / "src/apps/ray/picture_text.h"

# Letters that the font of the plate lacks.
PLAIN = {"²": "2", "³": "3", "×": "x", "−": "-", "–": "-", "·": "-", "’": "'", "“": '"', "”": '"', "…": "...", "°": " deg", "›": ">"}

# Marks of whole pixels.
MARKS = {"square": ["#####"] * 5, "dot": ["##", "##"], "speck": ["#"]}


def glyphs():
    """The letters of the plate, which stand as text in its header: 6 rows of 16 letters, each 9 lines high."""
    lines = [l.strip().strip(",").strip('"').split() for l in FONT.read_text().splitlines() if re.match(r'\s*"[.#]{5} ', l)]
    return {chr(32 + 16 * band + column): np.array([[c == "#" for c in lines[9 * band + row][column]] for row in range(9)])
            for band in range(6) for column in range(16) if 16 * band + column < 95}


GLYPHS = glyphs()
serifs = {}


def serif(style=""):
    """The type of the light page, to measure words with, at four times its size."""
    if style not in serifs:
        name = "Libertinus Serif:" + {"": "style=Regular", "i": "style=Italic", "b": "style=Semibold"}[style]
        found = subprocess.run(["fc-match", "-f", "%{file}", name], capture_output=True, text=True, check=True)
        serifs[style] = ImageFont.truetype(found.stdout, 56)
    return serifs[style]


def plain(text):
    """The text in the letters that the font of the plate has."""
    return "".join(c if c in GLYPHS else PLAIN.get(c, "?") for c in text)


def ring(x, y, radius, pieces=80):
    return [(x + radius * math.cos(2 * math.pi * i / pieces), y + radius * math.sin(2 * math.pi * i / pieces)) for i in range(pieces + 1)]


class Figure:
    def __init__(self, width, height):
        self.width, self.height, self.steps = width, height, []

    def path(self, points, color="ink", dash=None, fill=None):
        self.steps.append(("path", list(points), color, dash, fill))

    @contextmanager
    def only(self, left, right):
        """What is drawn inside of this stays between two upright lines."""
        self.steps.append(("only", round(left), round(right)))
        yield
        self.steps.append(("only", None, None))

    def line(self, x0, y0, x1, y1, color="ink", dash=None):
        self.path([(x0, y0), (x1, y1)], color, dash)

    def text(self, x, y, text, anchor="start", color="ink", style="", big=1):
        self.steps.append(("text", x, y, text, anchor, color, style, big))

    def mark(self, kind, x, y, color="ink"):
        self.steps.append(("mark", kind, x, y, color))

    def image(self, x, y, width, height, path):
        self.steps.append(("image", x, y, width, height, Path(path).read_bytes()))

    @staticmethod
    def wide(text):
        """The room a word needs with either painter."""
        return max(serif().getlength(text) / 4, 6 * len(plain(text)))

    def paragraph(self, x, y, text, wide, color="ink", step=15):
        """Text in lines of this width. Gives back where the next line would stand."""
        line = ""
        for word in text.split(" "):  # wider gaps stay
            if line and self.wide(f"{line} {word}") > wide:
                self.text(x, y, line, color=color)
                y, line = y + step, ""
            line = f"{line} {word}" if line else word
        if line:
            self.text(x, y, line, color=color)
            y += step
        return y

    def paper(self):
        page = LIGHT["page"]
        out = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {self.width} {self.height}" width="{self.width}" height="{self.height}" '
               f'font-family="Libertinus Serif,serif"><rect width="{self.width}" height="{self.height}" fill="{page}"/>']
        for number, (kind, *step) in enumerate(self.steps):
            if kind == "only":
                left, right = step
                out.append("</g>" if left is None else f'<clipPath id="only{number}"><rect x="{left}" y="0" width="{right - left}" height="{self.height}"/></clipPath>'
                           f'<g clip-path="url(#only{number})">')
            elif kind == "path":
                points, color, dash, fill = step
                dashes = f' stroke-dasharray="{" ".join(map(str, dash))}"' if dash else ""
                out.append(f'<path d="M{" L".join(f"{x:.2f} {y:.2f}" for x, y in points)}" fill="{LIGHT[fill] if fill else "none"}" '
                           f'stroke="{LIGHT[color]}" stroke-width="0.8"{dashes}/>')
            elif kind == "text":
                x, y, text, anchor, color, style, big = step
                look = {"": "", "i": ' font-style="italic"', "b": ' font-weight="600"'}[style]
                text = text.replace("&", "&amp;").replace("<", "&lt;").replace("  ", "\u00a0 ").replace("  ", "\u00a0 ")  # an SVG drops double spaces
                out.append(f'<text x="{x:.1f}" y="{y:.1f}" font-size="{14 * (1.45 if big > 1 else 1)}" text-anchor="{anchor}" fill="{LIGHT[color]}"{look} '
                           f'paint-order="stroke" stroke="{page}" stroke-width="2.5">{text}</text>')
            elif kind == "mark":
                mark, x, y, color = step
                if mark == "square":
                    out.append(f'<rect x="{x - 3}" y="{y - 3}" width="6" height="6" fill="{LIGHT[color]}"/>')
                else:
                    out.append(f'<circle cx="{x}" cy="{y}" r="{1.4 if mark == "dot" else .8}" fill="{LIGHT[color]}"/>')
            else:
                x, y, width, height, data = step
                out.append(f'<image x="{x}" y="{y}" width="{width}" height="{height}" href="data:image/png;base64,{base64.b64encode(data).decode()}"/>')
        return "\n".join(out) + "</svg>"

    def pixels(self):
        colors = {name: tuple(int(value[i:i + 2], 16) for i in (1, 3, 5)) for name, value in DARK.items()}
        canvas = np.zeros((self.height, self.width, 3), np.uint8)
        canvas[:] = colors["page"]
        before = None
        for kind, *step in self.steps:
            if kind == "only":
                if step[0] is None:
                    canvas[:, :span[0]], canvas[:, span[1]:] = before[:, :span[0]], before[:, span[1]:]
                else:
                    before, span = canvas.copy(), step
                continue
            {"path": self._path, "text": self._text, "mark": self._mark, "image": self._image}[kind](canvas, colors, *step)
        return Image.fromarray(canvas)

    def _path(self, canvas, colors, points, color, dash, fill):
        if fill:
            heights = [y for _, y in points]
            for y in range(max(0, int(min(heights))), min(self.height, int(max(heights)) + 1)):
                middle = y + .5
                cuts = sorted(x0 + (middle - y0) * (x1 - x0) / (y1 - y0)
                              for (x0, y0), (x1, y1) in zip(points, points[1:] + points[:1]) if (y0 <= middle) != (y1 <= middle))
                for a, b in zip(cuts[::2], cuts[1::2]):
                    canvas[y, max(0, round(a)):min(self.width, round(b))] = colors[fill]
        for i, (x, y) in enumerate(cells(points)):
            on = not dash or i % sum(dash) < dash[0]
            if on and 0 <= x < self.width and 0 <= y < self.height:
                canvas[y, x] = colors[color]

    def _text(self, canvas, colors, x, y, text, anchor, color, _, big):
        text = plain(text)
        wide = (6 * len(text) - 1) * big
        left = round(x) - {"start": 0, "middle": wide // 2, "end": wide}[anchor]
        top = round(y) - 7 * big
        if big == 1:  # lines stop before a word
            canvas[max(0, top - 1):max(0, top + 9), max(0, left - 2):max(0, left + wide + 2)] = colors["page"]
        for i, letter in enumerate(text):
            for row, column in np.argwhere(GLYPHS[letter].repeat(big, 0).repeat(big, 1)):
                px, py = left + 6 * big * i + column, top + row
                if 0 <= px < self.width and 0 <= py < self.height:
                    canvas[py, px] = colors[color]

    def _mark(self, canvas, colors, kind, x, y, color):
        shape = MARKS[kind]
        left, top = round(x) - len(shape[0]) // 2, round(y) - len(shape) // 2
        canvas[max(0, top):max(0, top + len(shape)), max(0, left):max(0, left + len(shape[0]))] = colors[color]

    def _image(self, canvas, _, x, y, width, height, data):
        picture = Image.open(io.BytesIO(data)).convert("RGBA").resize((width, height), Image.LANCZOS)
        place = (slice(y, y + height), slice(x, x + width))
        under = Image.fromarray(canvas[place]).convert("RGBA")
        under.alpha_composite(picture)
        canvas[place] = np.asarray(under.convert("RGB"))


def cells(points):
    """The pixels of a path, one wide: one in each column where it runs more across than up, else one in each row.

    So the pixels follow from the curve alone and not from where it starts, and a line that turns slowly does not flicker.
    """
    out = []

    def add(cell):
        if out and out[-1] == cell:
            return
        out.append(cell)
        if len(out) > 2 and max(abs(cell[0] - out[-3][0]), abs(cell[1] - out[-3][1])) == 1:
            del out[-2]  # no corners

    def whole(v):
        return math.floor(v + .5)

    def bridge(a, b):
        steps = max(abs(b[0] - a[0]), abs(b[1] - a[1]), 1)
        return [(whole(a[0] + (b[0] - a[0]) * i / steps), whole(a[1] + (b[1] - a[1]) * i / steps)) for i in range(steps + 1)]

    if len(points) < 8:  # straight pieces, whose ends are whole pixels
        for a, b in zip(points, points[1:]):
            for cell in bridge(tuple(map(whole, a)), tuple(map(whole, b))):
                add(cell)
        return out
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        across = abs(x1 - x0) >= abs(y1 - y0)
        a, b, u, v = (x0, x1, y0, y1) if across else (y0, y1, x0, x1)
        if a == b:
            continue
        for k in range(math.floor(a) + 1, math.floor(b) + 1) if b > a else range(math.ceil(a) - 1, math.ceil(b) - 1, -1):
            w = whole(u + (v - u) * (k - a) / (b - a))
            cell = (k, w) if across else (w, k)
            if out and max(abs(cell[0] - out[-1][0]), abs(cell[1] - out[-1][1])) > 1:  # where across turns into up
                for between in bridge(out[-1], cell)[1:-1]:
                    add(between)
            add(cell)
    if len(out) > 2 and math.dist(points[0], points[-1]) < .01:  # a closed curve ends where it began
        for between in bridge(out[-1], out[0])[1:-1]:
            add(between)
    return out
