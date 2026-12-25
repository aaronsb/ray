#!/usr/bin/env python3
"""Shows which part of the light at a body becomes which color on the screen.

Above lies the spectrum that a screen can show, below the light that arrives, and pins join the two. The curve of the
star is Planck's. What the air takes away is known for Earth only, from the table in air.csv.
"""
import io
import json
import math
import re
from collections import namedtuple
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image

import navigator
import painters
from bodies import digits, printable
from painters import Figure, ring
from scope import hatch

HERE = Path(__file__).resolve().parent
LEFT, X0 = 24, 264
NARROWEST = 960
SCREEN, LIGHT = (400, 700), (300, 2500)  # nm
EXPOSURES, STOPS = ("eye", "camera", "fixed"), 4
GAPS = ((310, "ozone"), (760, "oxygen"), (940, "water"), (1130, "water"), (1400, "water"), (1900, "water"))
SHOWN = (610, 549, 465)  # what the three lights of a screen look like, red, green and blue
NAMES = ("red", "green", "blue")
PLAIN = "eye"  # the mapping that needs none

# What nobody sees is always drawn with lines, never filled. Each range has a pattern and a color that stands for it.
# A pattern says with a column and a row whether there is a line. The names are those that makers of cameras use.
UNSEEN = (("near ultraviolet", 300, 400, (150, 92, 255), lambda x, y: (x + y) % 4 == 0),
          ("near infrared", 700, 1000, (226, 52, 84), lambda x, y: (x - y) % 5 == 0),
          ("short-wave infrared", 1000, 1700, (222, 128, 40), lambda x, y: ((x - y) % 8 == 0) | ((x + y) % 8 == 0)),
          ("extended short-wave infrared", 1700, 2500, (166, 172, 92), lambda x, y: y % 4 == 0))
BLEND = 90  # nm over which one pattern goes over into the next
ORDER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]])  # of dots that come first


AIR = np.loadtxt(HERE / "air.csv", delimiter=",", skiprows=3).T  # nm, and the share that arrives


def planck(nm, kelvin):
    """Power for each nm, in any unit."""
    m = np.asarray(nm, float) * 1e-9
    return m ** -5 / np.expm1(.014387769 / (m * kelvin))


def color(nm):
    """The nearest color to a single wavelength that a screen can show. The eye after Wyman, Sloan and Shirley, 2013."""
    real = np.atleast_1d(np.asarray(nm, float))
    nm = np.clip(real, 425, 650)  # beyond these the hue hardly changes, and the formula gets poor
    bell = lambda at, below, above: np.exp(-.5 * ((nm - at) * np.where(nm < at, below, above)) ** 2)
    x = .362 * bell(442, .0624, .0374) + 1.056 * bell(599.8, .0264, .0323) - .065 * bell(501.1, .0490, .0382)
    y = .821 * bell(568.8, .0213, .0247) + .286 * bell(530.9, .0613, .0322)
    z = 1.217 * bell(437, .0845, .0278) + .681 * bell(459, .0385, .0725)
    rgb = np.maximum(0, np.array([[3.2406, -1.5372, -.4986], [-.9689, 1.8758, .0415], [.0557, -.2040, 1.0570]]) @ [x, y, z])
    rgb /= rgb.max(0)
    rgb *= .25 + .75 * np.clip(np.minimum((real - 390) / 45, (715 - real) / 60), 0, 1)  # the eye fades at both ends
    return (255 * rgb.T ** (1 / 2.2)).round().astype(int)


class Pin:
    """What a mapping takes, first to last in nm with a falloff on both sides, and where it goes on the screen.

    A band goes to one wavelength, a range to as many as lie between two. Of a range, only what the figure has room for
    is drawn. What lies outside of the figure altogether is beyond it.
    """

    def __init__(self, kind, first, last, falloff, to):
        if not (first < last and falloff >= 0 and all(map(math.isfinite, (first, last, falloff, *to)))):
            raise ValueError(f"a {kind} needs two ends, the shorter wave first, and no falloff below 0")
        if kind == "range":
            if to[0] == to[1]:
                raise ValueError("a range needs two colors")
            along = lambda nm, a, b: (nm - a) / (b - a)
            ends = [sorted((along(SCREEN[0], *to), along(SCREEN[1], *to))), [along(nm, first, last) for nm in LIGHT]]
            a, b = max(0, *(e[0] for e in ends)), min(1, *(e[1] for e in ends))
            if a < b:
                first, last, to = first + a * (last - first), first + b * (last - first), [to[0] + s * (to[1] - to[0]) for s in (a, b)]
        self.kind, self.first, self.last, self.falloff = kind, first, last, falloff
        self.to = [min(SCREEN[1], max(SCREEN[0], nm)) for nm in to]
        self.middle = (first + last) / 2
        self.beyond = not LIGHT[0] <= self.middle <= LIGHT[1]
        self.name = f"pin {to[0]:g}"
        painters.DARK[self.name] = painters.LIGHT[self.name] = "#%02x%02x%02x" % tuple(np.maximum(70, color(self.to[0])[0]))  # a thin line of pure blue is hard to see

    def takes(self, nm):
        return np.clip((self.last - self.first + 2 * self.falloff - abs(2 * nm - self.first - self.last)) / max(2 * self.falloff, 1e-6), 0, 1)

    def bands(self):
        """The three wavelengths that stand for a range, as long as the engine counts light in three numbers."""
        a, b = self.to
        return [self.first + (np.clip(nm, min(a, b), max(a, b)) - a) / (b - a) * (self.last - self.first) for nm in SHOWN]


def nested(text):
    """Lists in parentheses, as scenes have them. What follows ; on a line is a remark."""
    out = [[]]
    for remark, quoted, sign, bare in re.findall(r'(;.*)|("[^"\n]*")|([()])|([^\s()";]+)', text):
        if sign == "(":
            out.append([])
        elif sign == ")":
            if len(out) < 2:
                raise ValueError("a ) too many")
            out[-2].append(out.pop())
        elif not remark:
            out[-1].append(bare or quoted[1:-1])
    if len(out) > 1:
        raise ValueError("a ) is missing")
    return out[0]


class Mapping:
    """(mapping NAME "Title" (band (at 850) (width 100) (falloff 20) (to 610)) (range (from 700 1000) (to 450 640))), all in nm."""

    def __init__(self, parts):
        try:
            word, self.id, *parts = parts
            if word != "mapping":
                raise ValueError("no mapping")
            self.title = printable(parts.pop(0)) if parts and isinstance(parts[0], str) else self.id
            self.pins = []
            for kind, *more in parts:
                said = {name: [float(v) for v in values] for name, *values in more}
                fall, to = said.get("falloff", [0])[0], said["to"]
                if kind == "band":
                    at, half = said["at"][0], max(.05, said["width"][0] / 2)
                    self.pins.append(Pin(kind, at - half, at + half, fall, to[:1]))
                elif kind == "range":
                    (first, last), (a, b) = said["from"], to
                    self.pins.append(Pin(kind, first, last, fall, [a, b]))
                else:
                    raise ValueError(f"{kind!r} is neither a band nor a range")
            if not self.pins:
                raise ValueError("it takes nothing")
        except KeyError as e:
            raise ValueError(f"it has no {e}") from None
        except (IndexError, TypeError, AttributeError):
            raise ValueError("it cannot be read") from None

    @property
    def short(self):
        return self.id.replace("-", " ")

    def price(self):
        """What it costs to draw, and at which wavelengths."""
        bands = sum(3 if p.kind == "range" else 1 for p in self.pins)
        text = f"{bands} band{'s' * (bands > 1)}, " + ("as today" if bands <= 3 else f"the light is worked out {math.ceil(bands / 3)} times")
        if len(self.pins) == 1 and self.pins[0].kind == "range" and self.id != PLAIN:
            text += ": " + ", ".join(f"{nm:.0f} nm for {name}" for nm, name in zip(self.pins[0].bands(), NAMES))
        return text


def texts(folder):
    """The files of a folder that hold mappings, each with its name."""
    return tuple((path.name, path.read_text(encoding="utf-8")) for path in sorted(Path(folder).iterdir()) if path.suffix in (".map", ".mapping"))


def mappings(files):
    """All mappings that can be read, the human eye first, and why the others cannot. A file can hold several."""
    found, faults = {}, {}
    for file, text in files:
        try:
            for parts in nested(text):
                try:
                    mapping = Mapping(parts)
                    found.setdefault(mapping.id, mapping)
                except ValueError as e:
                    faults[parts[1] if len(parts) > 1 and isinstance(parts[1], str) else file] = f"{file}: {e}"
        except ValueError as e:
            faults[Path(file).stem] = f"{file}: {e}"
    return sorted(found.values(), key=lambda m: m.id != PLAIN), faults


Place = namedtuple("Place", "star kelvin body light air")  # air: "earth", "none", or "" if it is not known


def place(path, at):
    """The star of a system, and what is known about the light at one of its bodies."""
    bodies = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            data = json.loads(line) if line.strip() else {}
            if "id" in data:
                bodies[data["id"]] = data
    value = lambda body, what: (body.get(what) or {}).get("value")
    star = next((b for b in bodies.values() if b.get("kind") == "star" and value(b, "temperature")), None)
    if not star:
        raise ValueError("no star with a temperature in the data")
    body = bodies.get(at) if at else star
    if not body:
        raise ValueError(f"there is no body {at}")
    around = bodies.get(body.get("parent"), {})
    light = value(body, "light") or value(around, "light")
    air = "earth" if body["id"] == "earth" else "none" if body is star or value(body, "air") == "lost" else ""
    name = lambda b: printable(b.get("name", b["id"]))
    return Place(name(star), value(star, "temperature"), "" if body is star else name(body), light, air)


def area(x0, y0, x1, y1):
    return {"x": round(x0), "y": round(y0), "width": round(x1 - x0), "height": round(y1 - y0)}


def paint(g, x, y, pixels):
    """Pixels with an alpha, at this place of the figure."""
    pixels = np.asarray(pixels, np.uint8)
    g.steps.append(("image", round(x), round(y), pixels.shape[1], pixels.shape[0], packed(pixels.tobytes(), pixels.shape)))


@lru_cache(64)
def packed(data, shape):
    """While somebody drags along the stops, the same parts come again and again."""
    out = io.BytesIO()
    Image.fromarray(np.frombuffer(data, np.uint8).reshape(shape)).save(out, "PNG", compress_level=1)
    return out.getvalue()


def hatching(nm, rows):
    """For each wavelength of a row and each row a color and whether there is a line."""
    x, y = np.meshgrid(np.arange(len(nm)), np.arange(rows))
    paints, lines = np.zeros((rows, len(nm), 3), int), np.zeros((rows, len(nm)), bool)
    dots = (np.kron(ORDER, np.ones((2, 2), int))[y % 8, x % 8] + .5) / 16  # of 2 x 2 pixels, so that they hold pieces of lines
    for i, (_, first, last, paint_, pattern) in enumerate(UNSEEN):
        begins = 1 if i in (0, 1) else np.clip((nm - first) / BLEND + .5, 0, 1)
        here = (nm >= first - (0 if i in (0, 1) else BLEND)) & (dots < begins)
        paints[here], lines[here] = paint_, pattern(x, y)[here]
    return paints, lines


class Light:
    """The figure, and what lies where in it."""

    def __init__(self, where, files, chosen, drawn, width):
        self.sun, self.kelvin, self.body, self.at_body, self.air = where
        self.mappings, faults = mappings(files)
        self.mapping = next((m for m in self.mappings if m.id == chosen), None)
        if not self.mapping:
            raise ValueError(faults.get(chosen, f"there is no mapping {chosen}"))
        self.drawn = drawn  # the mapping that Ray draws now
        self.places = []
        self.right = max(NARROWEST, width) - 24
        self.x1 = self.right - 6
        self.nm = np.linspace(*LIGHT, self.x1 - X0 + 1)
        self.sent, self.comes = self.light(self.nm)
        self.g = Figure(self.right + 24, 2000)
        self.heading()
        self.star()
        self.spectra()
        y = self.key(self.base + 62)
        y = self.table(y + 20)
        self.g.height = self.notes(y + 20)
        self.still = len(self.g.steps), len(self.places)

    def set(self, exposure, stops):
        """Draws the controls anew. While somebody drags along the stops, everything else stays as it is."""
        self.exposure, self.stops = exposure, stops
        del self.g.steps[self.still[0]:], self.places[self.still[1]:]
        self.controls(330)
        return self

    def light(self, nm):
        """What the star sends and what arrives, against the peak of the star."""
        kelvin = self.kelvin
        sent = planck(nm, kelvin) / planck(np.clip(2897772 / kelvin, *LIGHT), kelvin)
        if self.air != "earth":
            return sent, sent
        return sent, sent * np.interp(nm, *AIR)

    def shares(self):
        """How much of the light each pin takes, all of them, and an eye, in percent. A band can be narrower than a pixel."""
        nm = np.arange(LIGHT[0], LIGHT[1], .1) + .05
        comes = self.light(nm)[1]
        taken = [p.takes(nm) for p in self.mapping.pins]
        return [100 * (t * comes).sum() / comes.sum() for t in (*taken, np.clip(sum(taken), 0, 1), (nm > 400) & (nm < 700))]

    def screen(self, nm):
        return round(X0 + (nm - SCREEN[0]) / (SCREEN[1] - SCREEN[0]) * (self.x1 - X0))

    def lower(self, nm):
        return round(X0 + (nm - LIGHT[0]) / (LIGHT[1] - LIGHT[0]) * (self.x1 - X0))

    def spot(self, what, x0, y0, x1, y1, to):
        """What one can click, in the form of the navigator's map."""
        self.places.append({"what": what, "to": to} | area(x0, y0, x1, y1))

    def choices(self, x, y, what, names, chosen, gap):
        """Words in a row, the chosen one underlined. names: (id, name)"""
        for id, name in names:
            wide = Figure.wide(name)
            self.g.text(x, y, name, color="ink" if id == chosen else "thin")
            if id == chosen:
                self.g.line(x, y + 5, x + wide, y + 5, "accent")
            self.spot(what, x - gap / 2, y - 16, x + wide + gap / 2, y + 10, id)
            x += wide + gap
        return x

    def heading(self):
        self.g.text(LEFT, 40, "light", style="b", big=2)
        # The chosen one is always there, also if not all have room.
        room, names = self.right - X0 - 60, []
        for m in sorted(self.mappings, key=lambda m: m is not self.mapping):
            room -= Figure.wide(m.short) + 24
            if room > 0:
                names.append(m)
        x = self.choices(X0, 40, "mapping", [(m.id, m.short) for m in self.mappings if m in names], self.mapping.id, 24)
        if len(names) < len(self.mappings):
            self.g.text(x, 40, f"{len(self.mappings) - len(names)} more", color="thin")
        self.g.line(LEFT, 56, self.right, 56, "faint")

    def star(self):
        g, x, y = self.g, 140, 170
        radius = round(min(66, max(30, 62 * (self.kelvin / 5772) ** .9)))  # cooler stars are smaller, as a sign only
        g.path(ring(x, y, radius), "star", fill="star tint")
        hatch(g, x, y, radius, "star")
        for i in range(24):
            turn = 2 * math.pi * i / 24
            g.line(x + (radius + 3) * math.cos(turn), y + (radius + 3) * math.sin(turn), x + (radius + 8) * math.cos(turn), y + (radius + 8) * math.sin(turn), "star")
        peak = f"brightest at {2897772 / self.kelvin:,.0f} nm"
        at = f"{self.body} gets {digits(self.at_body)} x Earth's light" if self.body and self.at_body else self.body
        for i, (line, paint_) in enumerate(((f"{self.sun}, {self.kelvin:,.0f} K", "ink"), (peak, "thin"), (at, "ink"))):
            g.text(x, 262 + 16 * i, line, "middle", paint_)

    def controls(self, y):
        g = self.g
        g.text(LEFT, y, "exposure", color="thin")
        self.choices(LEFT, y + 17, "exposure", [(name, name) for name in EXPOSURES], self.exposure, 18)
        g.text(LEFT, y + 48, "sensitivity, stops", color="thin")
        step = 20
        g.line(LEFT, y + 68, LEFT + 2 * STOPS * step, y + 68)
        for k in range(-STOPS, STOPS + 1):
            x, whole = LEFT + (k + STOPS) * step, k % STOPS == 0
            g.line(x, y + (64 if whole else 66), x, y + 68)
            if whole:
                g.text(x + (4 if k == -STOPS else 0), y + 83, f"{k:+d}" if k else "0", "middle", "thin")
            self.spot("stops", x - step / 2, y + 52, x + step / 2, y + 88, k)
        g.mark("square", LEFT + (min(STOPS, max(-STOPS, self.stops)) + STOPS) * step, y + 60, "accent")
        if self.stops:
            g.text(LEFT + 2 * STOPS * step + 14, y + 71, f"{self.stops:+.1f}".removesuffix(".0"))

    def spectra(self):
        g, nm, wide = self.g, self.nm, self.x1 - X0 + 1
        g.text(X0, 75, "on the screen, nm", color="thin")
        for v in range(400, 701, 50):
            x = self.screen(v)
            g.text(x, 98, str(v), "middle", "thin")
            g.line(x, 104, x, 108)
        g.line(X0, 108, self.x1, 108)
        strip = np.zeros((24, wide, 4), int)
        strip[..., :3], strip[..., 3] = color(np.linspace(*SCREEN, wide)), 255
        paint(g, X0, 112, strip)

        high, base = 306, 446
        self.base, rise = base, base - high - 4
        seen = (nm >= 400) & (nm <= 700)
        height = np.arange(base - high)[::-1, None] - self.comes * rise
        paints, lines = hatching(nm, base - high)
        # A line on top of the hatching gives it its shape, and what the mapping does not take is pale.
        taken = np.clip(sum(p.takes(nm) for p in self.mapping.pins), 0, 1)
        paints = np.where(seen[None, :, None], color(np.clip(nm, 400, 700)) * .8, paints)
        edge = height > -1.2 * np.maximum(1, abs(np.gradient(self.comes * rise)))
        fill = np.zeros((base - high, wide, 4), int)
        fill[..., :3], fill[..., 3] = paints, 255 * ((height < 0) & (seen | lines | edge)) * (.6 + .4 * taken)

        for p in self.mapping.pins:
            if p.kind == "range" and not p.beyond:
                self.flow(p, high)
        paint(g, X0, high, fill)
        g.path([(X0 + i, base - 4 - v * rise) for i, v in enumerate(self.sent)], "star")
        for p in self.mapping.pins:
            if not p.beyond:
                self.pin(p)

        g.line(X0, base, self.x1, base)
        for v in (300, *range(500, 2501, 500)):
            x = self.lower(v)
            g.line(x, base, x, base + 4)
            g.text(x, base + 17, f"{v:,}", "middle", "thin")
        g.text(LEFT, base + 17, "light, nm", color="thin")
        g.text(LEFT, base + 40, "taken out by", color="thin")
        if self.air == "earth":
            for v, name in GAPS:
                x = self.lower(v)
                g.line(x, base + 24, x, base + 29, "thin")
                g.text(x, base + 40, name, "middle", "thin")
        else:
            g.text(X0, base + 40, "nothing, there is no air" if self.air == "none" else "air not known", color="ink" if not self.air else "thin")

    def flow(self, p, high):
        """The light fill between the two ends of a range."""
        (a, b), c, d = (self.screen(nm) for nm in p.to), self.lower(p.first), self.lower(p.last)
        ramp = color(np.linspace(*p.to, 400))
        band = np.zeros((high - 136, self.x1 - X0 + 1, 4), int)
        for i in range(len(band)):
            y = 136 + i
            s = min(1, max(0, (y - 160) / 90))
            l, r = a + s * (c - a), b + s * (d - b)
            x = np.arange(math.ceil(min(l, r)), math.floor(max(l, r)) + 1)
            band[i, x - X0, :3] = ramp[np.clip((x - l) / ((r - l) or 1) * 399, 0, 399).astype(int)]
            band[i, x - X0, 3] = 255 if 266 <= y < 282 else 62
        paint(self.g, X0, 136, band)

    def pin(self, p):
        """A hairline above, one below, and a line that joins them."""
        g = self.g
        ends = zip(p.to, (p.first, p.last)) if p.kind == "range" else [(p.to[0], p.middle)]
        for to, at in ends:
            a, b = self.screen(to), self.lower(at)
            g.line(a, 104, a, 160)
            g.line(a, 160, b, 250, "ink" if p.kind == "range" else p.name)
            g.line(b, 250, b, self.base)
        if p.kind == "band":
            half, soft = max(1, (self.lower(p.last) - self.lower(p.first)) / 2), self.lower(LIGHT[0] + p.falloff) - X0
            g.path([(b - half - soft, 282), (b - half, 266), (b + half, 266), (b + half + soft, 282), (b - half - soft, 282)], p.name, fill=p.name)
            if half > 3:
                g.line(b, 266, b, 282, "page")

    def key(self, y):
        """What the curve, the colors and the lines mean."""
        g, x = self.g, X0
        columns, rows = np.meshgrid(np.arange(32), np.arange(15))
        entries = [("the star's light", None, None), ("seen by an eye", color(np.linspace(*SCREEN, 32)) * .8, np.ones((15, 32)))]
        entries += [(f"{name}, {first:,}-{last:,}", paint_, pattern(columns, rows)) for name, first, last, paint_, pattern in UNSEEN]
        g.text(LEFT, y + 3, "key", color="thin")
        for words, paint_, on in entries:
            wide = 40 + Figure.wide(words)
            if x > X0 and x + wide > self.right:
                x, y = X0, y + 22
            if on is None:
                g.line(x, y, x + 31, y, "star")
            else:
                block = np.zeros((15, 32, 4), int)
                block[..., :3], block[..., 3] = paint_, 255 * on
                paint(g, x, y - 8, block)
            g.text(x + 40, y + 3, words)
            x += wide + 24
        return y

    def table(self, y):
        g, (*each, together, eye) = self.g, self.shares()
        nm = lambda v: f"{v:,.2f}".rstrip("0").rstrip(".")
        share = lambda percent: f"={digits(percent)} %"
        rows = [("", "from, nm", "width, nm", "falloff, nm", "to, nm", "share of the light")]
        pins = self.mapping.pins if self.mapping.id != PLAIN else []
        for i, p in enumerate(pins):
            many = p.kind == "range"
            closest = min(range(3), key=lambda k: abs(SHOWN[k] - p.to[0]))
            rows.append(("a range" if many else NAMES[closest], f"{nm(p.first)}-{nm(p.last)}" if many else nm(p.middle), nm(p.last - p.first), nm(p.falloff),
                         "-".join(map(nm, p.to)), "beyond" if p.beyond else share(each[i])))
        if len(pins) > 1:
            rows.append(("together", "-", "-", "-", "-", share(together)))
        rows.append(("by eye", "400-700", "300", "-", "400-700", share(eye)))
        step = min(190, (self.right - X0 - 80) / max(1, len(rows) - 2))
        g.line(LEFT, y, self.right, y)
        for i, row in enumerate(rows):
            for k, cell in enumerate(row):
                if not i:
                    g.text(LEFT, y + 14 + 17 * k, cell, color="thin")
                    continue
                x = X0 + 40 + step * (i - 1)
                g.text(x, y + 14 + 17 * k, cell, "middle")
                if not k and cell in NAMES:
                    left, pin = round(x - 3 * len(cell)) - 14, pins[i - 1].name
                    g.path([(left, y + 7), (left + 7, y + 7), (left + 7, y + 13), (left, y + 13), (left, y + 7)], pin, fill=pin)
        y += 17 * len(rows[0]) + 6
        g.line(LEFT, y, self.right, y)
        return y

    def notes(self, y):
        g = self.g
        g.text(LEFT, y, "price", color="thin")
        g.text(X0, y, self.mapping.price())
        if self.mapping.id != self.drawn:
            g.text(LEFT, y + 18, "in Ray", color="thin")
            sees = "what the eye sees" if self.drawn == PLAIN else next((m.short for m in self.mappings if m.id == self.drawn), self.drawn)
            g.text(X0, y + 18, f"Ray draws {sees}. Other mappings are for looking at here.")
            y += 18
        air = {"earth": f"The air is that of Earth{'' if self.body.lower() in ('', 'earth') else ' and stands in for the air of ' + self.body}, the sun 42 degrees up, from the table ASTM G173-03.", "none": "", "": "What the air here takes away is not known, so only the light of the star is shown."}
        sees = "arrives" if self.air else "the star sends"
        y += 26
        for text in (self.mapping.title + ".", air[self.air],
                     f"= follows from the others   Curves show power for each nm, against the peak of the star. The share counts what {sees} from 300 to 2,500 nm.",
                     "The colors of the spectrum are the nearest that a screen can show."):
            if text:
                y = g.paragraph(LEFT, y, text, self.right - LEFT, "thin", 16) + 2
        return y + 2

    def map(self):
        return {"format": "ray.light", "version": 1, "width": self.g.width, "height": self.g.height, "mapping": self.mapping.id,
                "exposure": self.exposure, "stops": self.stops, "places": self.places}


# While somebody drags along the stops, everything else is as it was. The key is what the files say, so a change of theirs shows.
light = lru_cache(4)(Light)


def arguments():
    parser = navigator.Parser(prog="spectrum.py", description=__doc__, allow_abbrev=False)
    parser.add_argument("files", nargs=1, metavar="FILE", help="a system as tools/system prints it, one body on a line as JSON")
    parser.add_argument("--at", metavar="BODY", help="where the light arrives, the star itself if left out")
    parser.add_argument("--mapping", default=PLAIN, metavar="ID", help="the chosen one")
    parser.add_argument("--mappings", default=HERE / "mappings", metavar="FOLDER", help="the files of the mappings, *.map or *.mapping")
    parser.add_argument("--drawn", default=PLAIN, metavar="ID", help="the mapping that Ray draws. For another one the figure says so")
    parser.add_argument("--exposure", choices=EXPOSURES, default="eye")
    parser.add_argument("--stops", type=float, default=0, metavar="N", help="sensitivity, 0 if left out")
    parser.add_argument("--draw", metavar="NAME", help="write NAME-dark.png and NAME-light.png")
    parser.add_argument("--mode", choices=("dark", "light", "svg"), help="only one of the two, or the light one as NAME.svg")
    parser.add_argument("--raw", metavar="FILE", help="write the dark picture as bare bytes, red, green, blue and 255 for each pixel. The map has its size")
    parser.add_argument("--width", type=int, default=1280, metavar="PIXELS")
    parser.add_argument("--map", metavar="FILE", help="what lies where in the picture, as JSON")
    parser.add_argument("--serve", action="store_true", help="stay, and read these options from standard input, as navigator.py does")
    return parser


def draw(options, _=None):
    if not math.isfinite(options.stops):
        raise ValueError("--stops takes a number")
    figure = light(place(options.files[0], options.at), texts(options.mappings), options.mapping, options.drawn, options.width).set(options.exposure, options.stops)
    if options.map:
        navigator.put(options.map, lambda part: part.write_text(json.dumps(figure.map(), indent=1) + "\n", encoding="utf-8"))
    if options.raw:
        navigator.put(options.raw, lambda part: part.write_bytes(figure.g.pixels().convert("RGBA").tobytes()))
    if options.draw:
        navigator.save(figure.g, options.draw, [options.mode] if options.mode else ["dark", "light"])


if __name__ == "__main__":
    navigator.run(arguments(), draw, "spectrum")
