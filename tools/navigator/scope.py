"""One figure for any scope: a body at the left, what circles it in a line to the right from the inside out, and what
circles those in columns below. Below that, a square for a picture of each.

The figure knows a root, majors and minors, and nothing of stars or planets.
"""
import math
from pathlib import Path

from PIL import Image

import painters
from bodies import AU, digits, explained, label
from painters import Figure, ring

# Kinds, each with a color for the light page and one for the dark. Color alone does not tell six kinds apart for
# everybody, so each has a hatching of its own as well.
KINDS = {
    "star": ("star", "#f2a600", "#d28e05"),
    "rock": ("rock", "#f47230", "#e76624"),
    "air": ("rock that keeps air", "#008a17", "#0aac23"),
    "ice": ("ice and rock", "#257de0", "#338ced"),
    "hull": ("rock in a hull of gas", "#6a4ce2", "#9887ef"),
    "giant": ("giant", "#d6508a", "#e24d8b"),
    "none": ("not stated", "#707070", "#8b939e"),
}

LEFT = 24                    # the margin
NARROWEST = 960
ROOT, ROOT_RADIUS = 140, 96  # the middle of the root, and its largest radius
COLUMNS = 264                # where the columns of the majors begin
POWER, SMALLEST = .4, 3      # sizes follow this power of the radius, and no circle has fewer pixels
TEAR = 64                    # pixels for a cut in the scale
INVENTED = (4, 4)            # the outline of a body that is made up, as technical drawings show what is assumed
MOST_MINORS = 8


def mix(a, b, share):
    return "#" + "".join(f"{round(int(a[i:i + 2], 16) * share + int(b[i:i + 2], 16) * (1 - share)):02x}" for i in (1, 3, 5))


for name, (_, light, dark) in KINDS.items():
    painters.LIGHT[name], painters.LIGHT[name + " tint"] = light, mix(light, painters.LIGHT["page"], .16)
    painters.DARK[name], painters.DARK[name + " tint"] = dark, mix(dark, painters.DARK["page"], .24)


def keeps_air(body):
    return body.get("air") == "can stay"


def kind_of(body):
    if body.kind == "star":
        return "star"
    return {"rock": "air" if keeps_air(body) else "rock", "ice and rock": "ice", "hulled": "hull", "giant": "giant"}.get(body.get("class"), "none")


def hatch(g, x, y, radius, kind):
    """Lines of whole pixels inside of a circle, so that both painters show the same."""
    x, y, n = round(x), round(y), int(radius)
    gap = 6 if radius > 12 else 4
    if radius < 5:
        return

    def slanted(way, step, limit):
        for c in range(-2 * n, 2 * n + 1):
            if (c + x + way * y) % step:
                continue
            inside = [u for u in range(-n, n + 1) if u * u + (c - u) ** 2 <= limit * limit]
            if len(inside) > 1:
                a, b = inside[0], inside[-1]
                g.line(x + a, y + way * (c - a), x + b, y + way * (c - b), kind)

    if kind in ("rock", "air"):
        slanted(1, gap, radius - 1)
    elif kind == "ice":
        slanted(1, gap + 2, radius - 1)
        slanted(-1, gap + 2, radius - 1)
    elif kind == "giant":
        for v in range(-n, n + 1):
            half = int(math.sqrt(max(0, (radius - 1) ** 2 - v * v)))
            if v % gap == 0 and half:
                g.line(x - half, y + v, x + half, y + v, kind)
    elif kind == "hull":
        g.path(ring(x, y, round(radius * .6)), kind)
        slanted(1, gap, radius * .6 - 1)
    elif kind == "star":
        for v in range(-n, n + 1, 6):
            for u in range(-n, n + 1, 6):
                w = u + (3 if (v // 6) % 2 else 0)
                if w * w + v * v <= (radius - 3) ** 2:
                    g.mark("speck", x + w, y + v, kind)


def locked(body):
    """Whether it always turns the same side to what it circles."""
    day, year = body.get("day"), body.get("period")
    return bool(day and year and abs(day / year - 1) < .01)


def arrow_left(g, x, y):
    """The sign for a body that always turns one side to what it circles."""
    for i in range(5):
        g.line(x + i, y - i, x + i, y + i)


def draw_body(g, body, x, y, radius, invented=False):
    kind, dash = kind_of(body), INVENTED if invented else None
    g.path(ring(x, y, radius), kind, dash, kind + " tint")
    hatch(g, x, y, radius, kind)
    if keeps_air(body) and radius >= 5:
        g.path(ring(x, y, radius + 3), kind, dash)
    if kind == "star":
        for i in range(24):
            c, s = math.cos(i * math.pi / 12), math.sin(i * math.pi / 12)
            g.line(x + (radius + 3) * c, y + (radius + 3) * s, x + (radius + 7) * c, y + (radius + 7) * s, kind)


def draw_turning(g, body, x, y, radius):
    """The axis, with an arrow for the way the near side moves. Beyond 90 degrees it turns backward by itself."""
    edge = radius + (5 if keeps_air(body) else 2)
    if locked(body):
        arrow_left(g, x - edge - 5, y)
        return
    if body.get("tilt") is None:
        return
    tilt = math.radians(body.get("tilt"))

    def at(up, along):
        return x + math.sin(tilt) * up + math.cos(tilt) * along, y - math.cos(tilt) * up + math.sin(tilt) * along

    g.path([at(edge, 0), at(edge + 10, 0)])
    g.path([at(-edge, 0), at(-edge - 6, 0)])
    if body.get("day"):
        g.path([at(edge + 7, -6), at(edge + 7, 7)])
        g.path([at(edge + 10, 4), at(edge + 7, 7), at(edge + 4, 4)])


def torn(g, x, top, bottom):
    """The torn edges of a technical drawing where a length is cut out."""
    zigzag = [(0, 0), (4, 3), (-3, 7), (3, 11), (-2, 14)]
    pieces = max(1, round((bottom - top) / 14))
    for side in (-3, 3):
        g.path([(x + side + u, top + (bottom - top) * (14 * i + v) / (14 * pieces))
                for i in range(pieces) for u, v in (zigzag if i == pieces - 1 else zigzag[:-1])])


def cuts(distances, share=.4, width=980, tight=30):
    """Which gaps are cut out of the scale.

    The widest one goes as long as it takes more than this share of what is left, and as long as two others would
    stand closer together than one can tell apart.
    """
    points = [0, *distances]
    gaps = {i: points[i + 1] - points[i] for i in range(len(points) - 1)}
    out = []
    while len(gaps) > 2:
        widest, whole = max(gaps, key=gaps.get), sum(gaps.values())
        if gaps[widest] <= share * whole or min(gaps.values()) / whole * width >= tight:
            break
        out.append(widest)
        del gaps[widest]
    return sorted(out)


def round_step(v):
    """The step nearest to v among 1, 2, 5 and 10 times a power of ten."""
    power = 10 ** math.floor(math.log10(v))
    return min((k * power for k in (1, 2, 5, 10)), key=lambda step: abs(step - v))


class Scope:
    def __init__(self, system, at=None, plates=None, above=False, width=1280):
        if width < NARROWEST:
            raise ValueError(f"the figure needs a width of {NARROWEST} pixels or more")
        self.right = width - LEFT
        self.system, self.plates, self.guesses = system, Path(plates) if plates else None, []
        by_id = {b.id: b for b in system.bodies}
        if at is not None and at not in by_id:
            raise ValueError(f"no body {at}. There are {', '.join(by_id)}")
        self.root = by_id[at] if at else system.roots()[0]
        self.majors = system.around(self.root)
        self.minors = {b.id: system.around(b) for b in self.majors}
        self.chain = [self.root]
        while self.chain[0].parent in by_id:
            self.chain.insert(0, by_id[self.chain[0].parent])

        self.g, self.places = Figure(width, 800), []
        self.column = min(330, (self.right - COLUMNS) / max(1, len(self.majors)))
        self.xs = [COLUMNS + self.column * (i + .5) for i in range(len(self.majors))]
        self.columns = [(self.root, ROOT), *zip(self.majors, self.xs)]
        self.scale = ROOT_RADIUS / self.root.get("radius") ** POWER
        if self.majors:
            largest = max(b.get("radius") for b in self.majors)
            self.scale = min(self.scale, (min(self.column, 130) / 2 - 13) / largest ** POWER)

        self.heading()
        y = 74
        if above:
            y = self.squares(y + 6) + 14
        y = self.lines(y) + 10
        if not above:
            y = self.squares(y) + 6
        self.g.height = int(self.legend(self.table(y)) + 16)

    def size(self, body):
        return max(SMALLEST, self.scale * body.get("radius") ** POWER)

    def place(self, what, x0, y0, x1, y1, **more):
        """Notes what one can click, in whole pixels. What comes later lies on top."""
        x, y = max(0, math.floor(x0)), max(0, math.floor(y0))
        self.places.append({"what": what, **more, "x": x, "y": y, "width": math.ceil(x1) - x, "height": math.ceil(y1) - y})

    def place_body(self, body, x, y):
        reach = max(9, self.size(body) + 4)
        self.place("body", x - reach, y - reach, x + reach, y + reach, body=body.id)

    def heading(self):
        """The title, and the way back up."""
        g, x = self.g, LEFT
        g.text(x, 40, self.system.title, style="b", big=2)
        x += 12 * len(painters.plain(self.system.title)) + 18
        for body in self.chain:
            here, wide = body is self.root, g.wide(body.name)
            g.text(x, 40, "›", color="thin")
            x += 14
            g.text(x, 40, body.name, color="ink" if here else "thin", style="b" if here else "")
            if here:
                g.line(x, 45, x + wide, 45, "accent")
            self.place("breadcrumb", x - 4, 24, x + wide + 4, 48, body=body.id)
            x += wide + 10
        g.line(LEFT, 56, self.right, 56, "faint")

    def squares(self, top):
        """A square for the picture of each body in the line. One without a file stays empty."""
        g, y, side = self.g, round(top), int(min(self.column - 8, 130))
        for body, x in self.columns:
            left, guessed = round(x - side / 2), ""
            path = self.plates / f"{body.id}.png" if self.plates else None
            if path and path.exists():
                g.image(left, y, side, side, path)
                with Image.open(path) as picture:
                    guessed = "".join(c for c in str(picture.info.get("guessed", "")) if c.isprintable())[:80]
                self.guesses += [g for g in guessed.split(", ") if g and g not in self.guesses]
            else:
                g.path(ring(x, y + side / 2, side * .42), "faint", (2, 4))
            frame = [(left - 1, y - 1), (left + side, y - 1), (left + side, y + side), (left - 1, y + side), (left - 1, y - 1)]
            g.path(frame, "ink" if guessed else "thin", (3, 5) if guessed else None)
            more = {"file": f"{body.id}.png", "drawn": bool(path and path.exists())} | ({"guessed": guessed} if guessed else {})
            self.place("plate", left, y, left + side, y + side, body=body.id, **more)
        return y + side

    def lines(self, y):
        """The scale of distances, the bodies in their columns, and the minors below them."""
        g = self.g
        largest = max([self.size(b) for b in self.majors] + [20])
        line = max(y + 92 + largest, y + 44 + self.size(self.root)) if self.majors else y + 34 + ROOT_RADIUS
        if self.majors:
            self.distances(y, line)
        else:
            g.text(COLUMNS, line, f"Nothing circles {self.root.name}.", color="thin")

        radius = self.size(self.root)
        draw_body(g, self.root, ROOT, line, radius, self.system.invented(self.root))
        draw_turning(g, self.root, ROOT, line, radius)
        self.place_body(self.root, ROOT, line)
        g.text(ROOT, line + max(radius, 60) + 24, self.root.name, "middle", style="b")
        lowest = line + max(radius, 60) + 34
        for body, x in zip(self.majors, self.xs):
            minors = self.minors[body.id]
            shown, spots, below = minors[:MOST_MINORS], [], line + largest + 14
            for minor in shown:
                spots.append(below + self.size(minor) + 12)
                below = spots[-1] + self.size(minor)
            if shown:
                g.line(x, line + self.size(body), x, spots[-1], "thin")
            draw_body(g, body, x, line, self.size(body), self.system.invented(body))
            draw_turning(g, body, x, line, self.size(body))
            self.place_body(body, x, line)
            for minor, spot in zip(shown, spots):
                size, name = self.size(minor), minor.name.rsplit(".", 1)[-1]
                draw_body(g, minor, x, spot, size, self.system.invented(minor))
                self.place_body(minor, x, spot)
                self.place("name", x + size + 5, spot - 8, x + size + 9 + g.wide(name), spot + 8, body=minor.id)
                g.text(x + size + 7, spot + 4, name)
            if len(minors) > len(shown):
                g.text(x, below + 16, f"+{len(minors) - len(shown)} more", "middle", "thin")
                below += 14
            lowest = max(lowest, below + 16)
        return lowest

    def distances(self, y, line):
        """A scale that is true but for its cuts, with a line from each place on it to the column of the body."""
        g, ruler = self.g, y + 34
        points = [0] + [b.get("distance") or 0 for b in self.majors]
        self.gone = cuts(points[1:], width=self.right - 10 - COLUMNS)
        far = points[-1] > 1.5e10
        unit = AU if far else 1e3

        def length(v):
            return f"{digits(v / AU)} au" if far else f"{float(f'{v / 1e3:.3g}'):,.0f} km"

        rest = points[-1] - sum(points[i + 1] - points[i] for i in self.gone)
        per_meter = (self.right - 10 - COLUMNS - TEAR * len(self.gone)) / rest
        title = f"distance in {'au' if far else 'km'}, true to scale" + (" but for the cuts" if self.gone else "")
        g.text(LEFT, y, title, color="thin", style="i")

        edges = [COLUMNS]
        for i in range(len(self.majors)):
            edges.append(edges[-1] + (TEAR if i in self.gone else (points[i + 1] - points[i]) * per_meter))
        tears = [edges[i] + TEAR / 2 for i in self.gone]
        step = round_step(rest / 6 / unit) * unit
        for i, body in enumerate(self.majors):
            a, b, start, end = edges[i], edges[i + 1], points[i], points[i + 1]
            if i in self.gone:
                middle = a + TEAR / 2
                torn(g, middle, ruler - 7, ruler + 7)
                g.line(a, ruler, middle - 8, ruler)
                g.line(middle + 8, ruler, b, ruler)
                g.text(middle, ruler - 26, "cut", "middle", "thin", "i")
                g.text(middle, ruler - 13, length(end - start), "middle")
                self.place("torn", a + 2, ruler - 38, b - 2, ruler + 10, before=body.id, cut=end - start)
                continue
            g.line(a, ruler, b, ruler)
            for t in range(math.ceil(start / step - 1e-9), math.floor(end / step + 1e-9) + 1):
                x = a + (t * step - start) * per_meter
                g.line(x, ruler - 5, x, ruler)
                if all(abs(x - tear) > 66 for tear in tears):
                    g.text(x, ruler - 9, f"{t * step / unit:,.10g}", "middle", "thin")
        for body, spot, x in zip(self.majors, edges[1:], self.xs):
            half = g.wide(body.name) / 2 + 3
            g.mark("dot", spot, ruler)
            g.line(spot, ruler + 3, x, ruler + 30, "thin")
            g.text(x, ruler + 42, body.name, "middle", style="b")
            self.place("name", x - half, ruler + 29, x + half, ruler + 47, body=body.id)

        g.line(ROOT, line, self.xs[-1], line, "thin")
        for i in self.gone:
            before = self.xs[i - 1] if i else ROOT + ROOT_RADIUS + 8
            after = self.xs[i] if i else self.xs[0] - self.column / 2
            middle = (before + after) / 2
            torn(g, middle, line - 14, line + 14)
            self.place("torn", middle - 8, line - 16, middle + 8, line + 16, before=self.majors[i].id, cut=points[i + 1] - points[i])

    def table(self, y):
        g = self.g
        g.line(LEFT, y + 4, self.right, y + 4)
        y += 18
        self.shown = ["class", "air", "water", "radius", "light", "day", "tilt"]
        if not any("water" in body.values for body, _ in self.columns):
            self.shown.remove("water")
        for body, x in self.columns:
            g.text(x, y, body.name, "middle", style="b")
        for what in self.shown:
            y += 17
            g.text(LEFT, y, label(what), color="thin", style="i")
            for body, x in self.columns:
                said = body.says(what)
                g.text(x, y, said, "middle", "thin" if said in ("-", "not stated") else "ink")
        g.line(LEFT, y + 6, self.right, y + 6)
        return y + 33

    def legend(self, y):
        """How to read the figure: only the kinds and signs that it holds."""
        g, x = self.g, 36
        minors = [b for around in self.minors.values() for b in around]
        present = {kind_of(b) for b in (self.root, *self.majors, *minors)}
        for kind in (k for k in KINDS if k in present):
            g.path(ring(x, y, 10), kind, fill=kind + " tint")
            hatch(g, x, y, 10, kind)
            if kind == "air":
                g.path(ring(x, y, 13), kind)
            g.text(x + 19, y + 4, KINDS[kind][0])
            x += 55 + g.wide(KINDS[kind][0])

        y, x = y + 34, 30

        def explain(offset, text):
            g.text(x + offset, y + 2, text)
            return x + offset + g.wide(text) + 28

        def room(offset, text):
            """Where the next sign goes: on a new line if this one is full."""
            return (30, y + 22) if x + offset + g.wide(text) > self.right else (x, y)

        g.line(x + 6, y - 12, x + 6, y + 6)
        g.line(x, y - 9, x + 13, y - 9)
        g.path([(x + 10, y - 12), (x + 13, y - 9), (x + 10, y - 6)])
        x = explain(22, "axis, and the way the near side turns")
        arrow_left(g, x, y - 3)
        x = explain(12, "always one side toward what it circles")
        g.path(ring(x + 8, y - 3, 6))
        g.path(ring(x + 8, y - 3, 9))
        x = explain(24, "air can stay")
        if any(map(self.system.invented, (*self.majors, *minors))):
            x, y = room(24, "not known, made up")
            g.path(ring(x + 8, y - 3, 8), dash=INVENTED)
            x = explain(24, "not known, made up")
        if self.majors and self.gone:
            x, y = room(20, "distance cut out")
            torn(g, x + 6, y - 11, y + 5)
            explain(20, "distance cut out")

        y += 26
        rule = f"size: ten times as large is drawn {10 ** POWER:.1f} times as large"
        if any(self.scale * b.get("radius") ** POWER < SMALLEST for b in (*self.majors, *minors)):
            rule += f", but nothing below {2 * SMALLEST} pixels"
        g.text(LEFT, y + 2, rule, color="thin", style="i")
        x, lowest = LEFT + g.wide(rule) + 24, 0
        for meters in (1e5, 1e6, 1e7, 1e8):
            radius, text = self.scale * meters ** POWER, f"{meters / 1e3:,.0f} km"
            if SMALLEST <= radius <= 26:
                g.path(ring(x + radius, y - 2 + max(0, radius - 10), radius), "thin")
                g.text(x + 2 * radius + 6, y + 2, text, color="thin")
                x += 2 * radius + 30 + g.wide(text)
                lowest = max(lowest, 2 * radius - 20)

        y += 22 + lowest
        y = g.paragraph(LEFT, y, "   ".join(explained([body for body, _ in self.columns], self.shown)), self.right - LEFT, "thin") - 15
        if not self.plates:
            y += 18
            g.text(LEFT, y, "The empty squares wait for their pictures.", color="thin")
        if self.guesses:
            y += 18
            g.text(LEFT, y, f"A picture in a broken square frame shows more than the data say. Guessed there: {', '.join(self.guesses)}.", color="thin")
        y += 18
        for credit in self.system.credits():
            y = g.paragraph(LEFT, y, f"Data: {credit}", self.right - LEFT, "thin")
        y -= 18
        return y

    def map(self):
        """What lies where in the picture, for a window that wants to know what somebody clicked."""
        shown = {place["body"] for place in self.places if "body" in place}
        bodies = [{"id": b.id, "name": b.name, "kind": b.kind, "parent": b.parent, "around": len(self.system.around(b))}
                  for b in self.system.bodies if b.id in shown]
        outward = self.chain[-2].id if len(self.chain) > 1 else None
        return {"format": "ray.map", "version": 1, "width": self.g.width, "height": self.g.height, "at": self.root.id, "outward": outward,
                "bodies": bodies, "places": self.places}
