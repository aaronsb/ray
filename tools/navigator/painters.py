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
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image, ImageFont

NAMES = ("page", "ink", "thin", "faint", "accent")
LIGHT = dict(zip(NAMES, ("#ffffff", "#1a1a1a", "#707070", "#cdcdcd", "#b0341e")))
DARK = dict(zip(NAMES, ("#07090d", "#d6d6cc", "#8b939e", "#3d4653", "#ff6b4a")))
FONT = Path(__file__).resolve().parent / "picture_text.h"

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


SIZES = [k / 4 for k in range(4, 13)]  # 1 to 3 in quarters


def larger(map_, size):
    """The map of a figure for a picture that is larger than the figure by this factor."""
    by = lambda o, *names: o | {n: round(o[n] * size, 2) for n in names if isinstance(o.get(n), (int, float))}
    out = by(map_, "width", "height") | {what: [by(p, "x", "y", "width", "height") for p in map_[what]] for what in ("places", "scales") if what in map_}
    out["accents"] = [[math.floor(left * size), math.floor(top * size), math.ceil((right + 1) * size), math.ceil((bottom + 1) * size)] for left, top, right, bottom in map_["accents"]]
    out["width"], out["height"] = round(out["width"]), round(out["height"])
    if out.get("strip"):
        out["strip"] = by(out["strip"], "column", "left", "right")
    return out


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

    def accents(self):
        """Where lines and marks have the accent color: left, top, right and bottom of each, with a pixel around it."""
        boxes = []
        for kind, *step in self.steps:
            if kind == "path" and "accent" in (step[1], step[3]):
                x, y = zip(*step[0])
            elif kind == "mark" and step[3] == "accent":
                x, y = (step[1] - 3, step[1] + 3), (step[2] - 3, step[2] + 3)
            else:
                continue
            boxes.append([math.floor(min(x)) - 1, math.floor(min(y)) - 1, math.ceil(max(x)) + 1, math.ceil(max(y)) + 1])
        return boxes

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

    def paper(self, size=1):
        page = LIGHT["page"]
        out = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {self.width} {self.height}" width="{round(self.width * size)}" height="{round(self.height * size)}" '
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

    def pixels(self, size=1):
        """The dark picture. With a size it is larger by this factor, and everything is drawn for it: the letters get smooth
        edges where a pixel of theirs is no whole number of pixels, and lines stay sharp."""
        colors = {name: tuple(int(value[i:i + 2], 16) for i in (1, 3, 5)) for name, value in DARK.items()}
        wide, high = round(self.width * size), round(self.height * size)
        canvas = np.zeros((high, wide, 3), np.uint8)
        canvas[:] = colors["page"]
        before = None
        for kind, *step in self.steps:
            if kind == "only":
                if step[0] is None:
                    canvas[:, :span[0]], canvas[:, span[1]:] = before[:, :span[0]], before[:, span[1]:]
                else:
                    before, span = canvas.copy(), [round(v * size) for v in step]
                continue
            {"path": self._path, "text": self._text, "mark": self._mark, "image": self._image}[kind](canvas, colors, size, *step)
        return Image.fromarray(canvas)

    def _path(self, canvas, colors, size, points, color, dash, fill):
        high, wide, _ = canvas.shape
        if size != 1:
            points = [(x * size, y * size) for x, y in points]
            dash = dash and tuple(round(d * size) for d in dash)
        left, top = (math.floor(v) for v in points[0])
        shape = tuple((round(x - left, 6), round(y - top, 6)) for x, y in points)
        if fill:
            for y, a, b in rows(shape):
                if 0 <= y + top < high:
                    canvas[y + top, max(0, a + left):max(0, min(wide, b + left))] = colors[fill]
        x, y = outline(shape, dash)
        x, y = x + left, y + top
        for k in range(int(size)):  # as thick as the pixels are whole
            for u, v in ((x + k, y + i) for i in range(int(size))):
                on = (u >= 0) & (u < wide) & (v >= 0) & (v < high)
                canvas[v[on], u[on]] = colors[color]

    def _text(self, canvas, colors, size, x, y, text, anchor, color, _, big):
        text = plain(text)
        wide = (6 * len(text) - 1) * big
        left = round((round(x) - {"start": 0, "middle": wide // 2, "end": wide}[anchor]) * size)
        top = round((round(y) - 7 * big) * size)
        if big == 1:  # lines stop before a word
            canvas[max(0, top - round(size)):max(0, top + round(9 * size)), max(0, left - round(2 * size)):max(0, left + round((wide + 2) * size))] = colors["page"]
        if size * 4 % 4:
            blend(canvas, smooth(text, round(big * size * 4)), left, top, colors[color])
            return
        y, x = word(text, round(big * size))
        x, y = x + left, y + top
        on = (x >= 0) & (x < canvas.shape[1]) & (y >= 0) & (y < canvas.shape[0])
        canvas[y[on], x[on]] = colors[color]

    def _mark(self, canvas, colors, size, kind, x, y, color):
        n = max(1, round(len(MARKS[kind]) * size))
        left, top = round(round(x) * size) - n // 2, round(round(y) * size) - n // 2
        canvas[max(0, top):max(0, top + n), max(0, left):max(0, left + n)] = colors[color]

    def _image(self, canvas, _, size, x, y, width, height, data):
        x, y, width, height = (round(v * size) for v in (x, y, width, height))
        picture = scaled(data, width, height)
        place = (slice(y, y + height), slice(x, x + width))
        under = Image.fromarray(canvas[place]).convert("RGBA")
        under.alpha_composite(picture)
        canvas[place] = np.asarray(under.convert("RGB"))


# The same shapes, words and pictures come again and again, above all while somebody pans. So they are kept, shapes
# from the whole pixel on in which they begin.
@lru_cache(8192)
def outline(shape, dash):
    """Columns and rows of the pixels of a path."""
    on = [cell for i, cell in enumerate(cells(shape)) if not dash or i % sum(dash) < dash[0]]
    return tuple(np.array(on, int).reshape(-1, 2).T)


@lru_cache(2048)
def rows(shape):
    """What a path encloses, as rows with a first pixel and one behind the last."""
    out, heights = [], [y for _, y in shape]
    for y in range(math.floor(min(heights)), math.floor(max(heights)) + 1):
        middle = y + .5
        cuts = sorted(x0 + (middle - y0) * (x1 - x0) / (y1 - y0)
                      for (x0, y0), (x1, y1) in zip(shape, shape[1:] + shape[:1]) if (y0 <= middle) != (y1 <= middle))
        out += [(y, round(a), round(b)) for a, b in zip(cuts[::2], cuts[1::2])]
    return out


@lru_cache(8192)
def word(text, big):
    """Rows and columns of the pixels of a text."""
    if not text:
        return np.zeros((2, 0), int)
    letters = np.concatenate([np.pad(GLYPHS[letter], ((0, 0), (0, 6 - GLYPHS[letter].shape[1]))) for letter in text], 1)
    return np.nonzero(letters.repeat(big, 0).repeat(big, 1))


@lru_cache(8192)
def smooth(text, quarters):
    """How much of each pixel a text covers, 0 to 1, for letters whose pixels are so many quarters wide."""
    letters = np.concatenate([np.pad(GLYPHS[letter], ((0, 0), (0, 6 - GLYPHS[letter].shape[1]))) for letter in text] or [np.zeros((9, 0), bool)], 1)
    fine = letters.repeat(quarters, 0).repeat(quarters, 1).astype(np.float32)
    fine = np.pad(fine, [(0, -n % 4) for n in fine.shape])
    return fine.reshape(fine.shape[0] // 4, 4, fine.shape[1] // 4, 4).mean((1, 3))


def blend(canvas, cover, left, top, color):
    """Puts a color on the canvas where and as far as something covers it."""
    x0, y0 = max(0, -left), max(0, -top)
    cover = cover[y0:max(y0, canvas.shape[0] - top), x0:max(x0, canvas.shape[1] - left), None]
    if cover.size:
        place = (slice(top + y0, top + y0 + cover.shape[0]), slice(left + x0, left + x0 + cover.shape[1]))
        canvas[place] = np.rint(canvas[place] + (np.array(color) - canvas[place]) * cover).astype(np.uint8)


@lru_cache(256)
def scaled(data, width, height):
    return Image.open(io.BytesIO(data)).convert("RGBA").resize((width, height), Image.LANCZOS)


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
