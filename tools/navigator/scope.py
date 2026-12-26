"""One figure for any scope: a body at the left, what circles it in a line to the right from the inside out, and what
circles those in columns below. Below that, a square for a picture of each.

The figure knows a root, majors and minors, and nothing of stars or planets.
"""
import math
from contextlib import contextmanager
from functools import lru_cache
from pathlib import Path

from PIL import Image

import painters
from bodies import AU, across, digits, explained, label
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
ALONE = 150                  # its largest radius if nothing circles it and a window draws it as a ball that turns, with a map beside it
COLUMNS = 264                # where the columns of the majors begin, if no map stands before them
UP, DIAMOND = 20, 16         # the middle of the sign that leads up, and half its width
POWER, SMALLEST = .4, 3      # sizes follow this power of the radius, and no circle has fewer pixels
NARROW = 82                  # a column gets no narrower. What does not fit then lies on a strip that goes on
TEAR = 64                    # pixels for a cut in the scale
INVENTED = (4, 4)            # the outline of a body that is made up, as technical drawings show what is assumed
MOST_MINORS = 8
FLATNESS = .486717           # the height of the map in the Equal Earth projection for its width
LEGEND = 92                  # the height for what the window says about the map
OPEN = .3                    # how far a ring is opened toward the viewer, as the share of its width
WIDEST = 4                   # a ring that reaches further than so many radii is named and not drawn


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


def in_circle(u, v, limit):
    return u * u + v * v <= limit * limit


def in_ring(u, v, angle, side, inner, outer):
    """Whether a place lies on one half of a ring that leans by this angle."""
    c, s = math.cos(angle), math.sin(angle)
    along, up = c * u + s * v, s * u - c * v
    return up * side >= 0 and inner * inner <= along * along + (up / OPEN) ** 2 <= outer * outer


@lru_cache(4096)
def runs(n, way, step, phase, inside, *shape):
    """Slanted lines wherever a place is inside, up to n pixels from the middle. They come again in every picture, so they are kept."""
    out = []
    for c in range(-2 * n, 2 * n + 1):
        if (c + phase) % step:
            continue
        run = []
        for u in range(-n, n + 2):
            if u <= n and inside(u, way * (c - u), *shape):
                run.append(u)
                continue
            if len(run) > 1:
                out.append((run[0], way * (c - run[0]), run[-1], way * (c - run[-1])))
            run = []
    return out


def strokes(g, x, y, n, way, step, color, inside, *shape):
    for a, b, c, d in runs(n, way, step, (x + way * y) % step, inside, *shape):
        g.line(x + a, y + b, x + c, y + d, color)


def hatch(g, x, y, radius, kind, equator=0):
    """Lines of whole pixels inside of a circle, so that both painters show the same.

    A giant has circles of latitude, seen as its rings are. Its equator leans by so many radians."""
    x, y, n = round(x), round(y), int(radius)
    gap = 6 if radius > 12 else 4
    if radius < 5:
        return

    def slanted(way, step, limit):
        strokes(g, x, y, n, way, step, kind, in_circle, limit)

    if kind in ("rock", "air"):
        slanted(1, gap, radius - 1)
    elif kind == "ice":
        slanted(1, gap + 2, radius - 1)
        slanted(-1, gap + 2, radius - 1)
    elif kind == "giant":
        for up in (-.72, -.36, 0, .36, .72) if radius > 12 else (-.6, 0, .6):
            g.path(latitude(x, y, radius, up, equator), kind)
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
    g.path([(x, y), (x + 4, y - 4), (x + 4, y + 4), (x, y)], fill="ink")


def draw_body(g, body, x, y, radius, invented=False):
    kind, dash = kind_of(body), INVENTED if invented else None
    g.path(ring(x, y, radius), kind, dash, kind + " tint")
    hatch(g, x, y, radius, kind, lean(body))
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


def lean(body):
    """How far the equator of a body leans in the figure, in radians. Upside down it leans as the right way up."""
    tilt = (body.get("tilt") or 0) % 180
    return math.radians(tilt if tilt <= 90 else tilt - 180)


def latitude(x, y, radius, up, equator):
    """The part of a circle of latitude that one sees. up: its height above the equator, in radii.

    One looks at the equator from OPEN radii above it, as at the rings. So that of 0 is the front half of a ring at the surface.
    """
    c, s, flat, wide = math.cos(equator), math.sin(equator), math.sqrt(1 - OPEN * OPEN), math.sqrt(1 - up * up)
    begins = math.asin(-up * OPEN / (wide * flat))  # there the ball hides the rest
    out = []
    for i in range(33):
        turn = begins + (math.pi - 2 * begins) * i / 32
        along, rise = radius * wide * math.cos(turn), radius * (up * flat - OPEN * wide * math.sin(turn))
        out.append((x + s * rise + c * along, y - c * rise + s * along))
    return out


def reach(body, rings):
    """Half of the width and of the height that a body takes with its rings, in its radii."""
    out, c, s = max([1, *(ring.reach(body)[1] for ring in rings)]), math.cos(lean(body)), math.sin(lean(body))
    return max(1, out * math.hypot(c, OPEN * s)), max(1, out * math.hypot(s, OPEN * c))


def draw_ring(g, ring, body, x, y, radius, front, invented=False):
    """One half of a ring, the one before the body or the one behind it."""
    x, y, kind, dash = round(x), round(y), kind_of(ring), INVENTED if invented else None
    inner, outer = (edge * radius for edge in ring.reach(body))
    c, s, side = math.cos(lean(body)), math.sin(lean(body)), -1 if front else 1

    def arc(size):
        out = []
        for i in range(41):
            along, up = size * math.cos(math.pi * i / 40), side * OPEN * size * math.sin(math.pi * i / 40)
            out.append((x + s * up + c * along, y - c * up + s * along))
        return out

    if outer - inner < 3:
        g.path(arc((inner + outer) / 2), kind, dash)
        return
    if ring.through < .9:  # a thin one keeps its edges only
        g.path(arc(outer) + arc(inner)[::-1], kind + " tint", fill=kind + " tint")
        for way in {"rock": (1,), "ice": (1, -1)}.get(kind, ()):
            strokes(g, x, y, int(outer), way, 6 if radius > 12 else 4, kind, in_ring, lean(body), side, inner + 1, outer - 1)
    for size in (inner, outer):
        g.path(arc(size), kind, dash)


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


SHOWN = ("class", "air", "water", "radius", "light", "day", "tilt")  # in the table


class Scope:
    """The figure. Bodies in `hide` are left out, and those in `back` step back: they stay in their places, but pale.

    If the majors do not all fit, the figure shows a part of a longer strip, from the place `start` on, which counts
    in columns. Sizes and heights follow from the whole strip, so that nothing jumps while somebody pans.

    valued: something beside the figure shows the values, so a body that stands alone does without its table. Several
    keep theirs, since it compares them.

    turning: a window draws the root itself, as a ball that turns, and its whole surface beside it as a map if nothing
    circles it. The figure leaves room for them, and the map says where: the places `globe`, `atlas` and `legend`.
    atlas: whether that map shows, True or False, whatever circles the root. `drawer` is the handle for it.
    """

    def __init__(self, system, at=None, plates=None, above=False, width=1280, start=0, hide=(), back=(), valued=False, turning=False, atlas=None):
        if width < NARROWEST:
            raise ValueError(f"the figure needs a width of {NARROWEST} pixels or more")
        self.right = width - LEFT
        self.system, self.plates, self.guesses = system, Path(plates) if plates else None, []
        by_id = {b.id: b for b in system.bodies}
        self.part = next((part for part in (*system.rings, *system.belts) if part.id == at), None)  # a ring or a belt, shown at the body it lies around
        if self.part:
            at = self.part.parent
        if at is not None and at not in by_id:
            raise ValueError(f"no body {at}. There are {', '.join(by_id)}")
        self.root = by_id[at] if at else system.roots()[0]
        found = [self.root, *system.around(self.root)]
        self.majors = [b for b in found[1:] if b.id not in hide]
        self.minors = {b.id: [m for m in system.around(b) if m.id not in hide] for b in self.majors}
        inside = [m for b in found[1:] for m in system.around(b)]
        self.hidden = len(found) - 1 + len(inside) - len(self.majors) - sum(map(len, self.minors.values()))
        around = [belt for belt in system.belts if belt.parent == self.root.id]
        self.belts = [belt for belt in around if belt.id not in hide]
        self.hidden += len(around) - len(self.belts)
        self.back = set(back) - {self.root.id}  # all else is seen from the root, so it never steps back
        self.chain = [self.root]
        while self.chain[0].parent in by_id:
            self.chain.insert(0, by_id[self.chain[0].parent])
        self.rings, self.far = {}, []  # the rings that are drawn, and those that reach too far
        for body in (self.root, *self.majors, *(b for around in self.minors.values() for b in around)):
            self.rings[body.id] = []
            for ring in system.rings_of(body):
                (self.rings[body.id] if ring.reach(body)[1] <= WIDEST else self.far).append(ring)

        for body in (self.root, *self.majors, *(b for around in self.minors.values() for b in around)):
            if not body.get("radius"):
                raise ValueError(f"{body.name} has no radius, and this figure draws sizes. The table needs none")

        self.turning = turning and self.root.kind != "star"
        self.alone = self.turning and not self.majors
        self.atlas = self.turning and (self.alone if atlas is None else atlas)
        self.words = self.turning and (self.atlas or keeps_air(self.root))  # what the regions are based on, wherever they show
        self.begins = COLUMNS
        if self.atlas and self.majors:  # it slides in between
            self.begins += min(2 * ROOT_RADIUS / FLATNESS, (self.right - COLUMNS) * .45) + 34
        self.g, self.places, self.moves = Figure(width, 800), [], False
        self.column = max(NARROW, min(330, (self.right - self.begins) / max(1, len(self.majors))))
        self.count = min(len(self.majors), (self.right - self.begins) / self.column)  # of the columns in view
        self.start = min(max(0, start), len(self.majors) - self.count)
        self.is_strip = self.count < len(self.majors)
        if self.is_strip:
            self.start = round(self.start * self.column) / self.column  # by whole pixels, as the painter sets them
        self.xs = [self.begins + self.column * (i + .5 - self.start) for i in range(len(self.majors))]
        self.seen = [(body, x) for body, x in zip(self.majors, self.xs) if self.begins - self.column / 2 < x < self.right + self.column / 2]
        self.middle = ROOT  # of the root
        if self.alone:
            size = min(ALONE, (self.right - UP) / 4 / self.reach(self.root)[0])
            self.middle = round(UP + DIAMOND + 18 + size * self.reach(self.root)[0])
            self.scale = size / self.root.get("radius") ** POWER
        else:
            self.scale = min(ROOT_RADIUS, (COLUMNS - ROOT - 20) / self.reach(self.root)[0]) / self.root.get("radius") ** POWER
        if self.majors:
            largest = max(b.get("radius") for b in self.majors)
            self.scale = min(self.scale, (min(self.column, 130) / 2 - 13) / largest ** POWER)
            # Rings may reach into the next column, but not to what stands there.
            wide = [0] + [self.reach(b)[0] * b.get("radius") ** POWER if self.rings[b.id] else 0 for b in self.majors] + [0]
            for i, body in enumerate(self.majors, 1):
                if wide[i]:
                    for beside in (i - 1, i + 1):
                        there = wide[beside] or (self.majors[beside - 1].get("radius") ** POWER if 0 < beside <= len(self.majors) else 0)
                        room = self.column - 16 if there else self.column / 2 - 4
                        self.scale = min(self.scale, room / (wide[i] + there))

        self.heading()
        y = 74
        if above:
            y = self.squares(y + 6) + 14
        y = self.lines(y) + 10
        if self.alone:  # the square stands beside the map, or below the map's words
            self.squares(y - 10 - 34 - self.size(self.root) * max(1, self.reach(self.root)[1]) - 65, self.right - 66)
            y += LEGEND - 14 if self.atlas else 0
        elif not above:
            y = self.squares(y) + 6
        if self.words and self.majors:
            self.place("legend", LEFT, y + 14, self.right, y + 14 + LEGEND, of=self.root.id)
            y += LEGEND + 10
        self.shown = [what for what in SHOWN if what != "water" or any(what in b.values for b in (self.root, *self.majors))]
        y = self.table(y) if self.majors or not valued else y + 20
        if self.is_strip:
            self.edges(74, y - 27)
        self.g.height = int(self.legend(y) + 16)

    @contextmanager
    def window(self):
        """The part of the figure in which the strip moves."""
        if not self.is_strip:
            yield
            return
        self.moves = True
        with self.g.only(self.begins - 8, self.right):
            yield
        self.moves = False

    def columns(self):
        """Each body in view with the middle of its column, the root first and the others inside the window."""
        yield self.root, self.middle
        with self.window():
            yield from self.seen

    def edges(self, top, bottom):
        """Torn edges where the strip goes on, with the number of bodies that lie there."""
        for x, count, side in ((self.begins - 8, sum(x < self.begins for x in self.xs), "before"), (self.right - 1, sum(x > self.right for x in self.xs), "behind")):
            if side == "before" and self.start <= 0 or side == "behind" and self.start + self.count >= len(self.majors):
                continue
            pieces = round((bottom - top) / 14)
            self.g.path([(x + u, top + (bottom - top) * (14 * i + v) / (14 * pieces)) for i in range(pieces)
                         for u, v in ((0, 0), (4, 3), (-3, 7), (3, 11))] + [(x, bottom)], "ink")
            self.place("edge", x - 6, top, min(x + 6, self.g.width), bottom, side=side, count=count)

    def size(self, body):
        return max(SMALLEST, self.scale * body.get("radius") ** POWER)

    def reach(self, body):
        return reach(body, self.rings[body.id])

    def draw(self, body, x, y):
        """A body with its rings, half of each behind it and half before it."""
        radius, rings, invented = self.size(body), self.rings[body.id], self.system.invented(body)
        if body.id in self.back:
            self.g.path(painters.ring(x, y, radius), "faint")
            self.place_body(body, x, y)
            return
        for ring in rings:
            draw_ring(self.g, ring, body, x, y, radius, False, invented and ring.made_up)
        draw_body(self.g, body, x, y, radius, invented)
        for ring in rings:
            draw_ring(self.g, ring, body, x, y, radius, True, invented and ring.made_up)
        for ring in sorted(rings, key=lambda ring: ring.get("inner") - ring.get("outer")):  # narrow ones on top
            inner, outer = ring.reach(body)
            middle, half = (max(inner, 1.1) + outer) / 2 * radius, max(4, (outer - inner) / 2 * radius)
            for side in (-1, 1):
                a, b = x + side * middle * math.cos(lean(body)), y + side * middle * math.sin(lean(body))
                self.place("ring", a - half, b - half, a + half, b + half, body=ring.id)
        self.place_body(body, x, y)

    def place(self, what, x0, y0, x1, y1, **more):
        """Notes what one can click, in whole pixels. What comes later lies on top."""
        if self.moves:
            x0, x1 = max(x0, self.begins - 1), min(x1, self.right - 8)  # an edge can be clicked, too
            if x1 - x0 < 4:
                return
        x, y = max(0, math.floor(x0)), max(0, math.floor(y0))
        self.places.append({"what": what, **more, "x": x, "y": y, "width": math.ceil(x1) - x, "height": math.ceil(y1) - y})

    def place_body(self, body, x, y):
        around = max(9, self.size(body) + 4)
        self.place("body", x - around, y - around, x + around, y + around, body=body.id)

    def heading(self):
        """The title, and the way back up."""
        g, x = self.g, LEFT
        g.text(x, 40, self.system.title, style="b", big=2)
        x += 12 * len(painters.plain(self.system.title)) + 18
        chain = self.chain + ([self.part] if self.part else [])
        for body in chain:
            here, wide = body is chain[-1], g.wide(body.name)
            g.text(x, 40, "›", color="thin")
            x += 14
            g.text(x, 40, body.name, color="ink" if here else "thin", style="b" if here else "")
            if here:
                g.line(x, 45, x + wide, 45, "accent")
            self.place("breadcrumb", x - 4, 24, x + wide + 4, 48, body=body.id)
            x += wide + 10
        g.line(LEFT, 56, self.right, 56, "faint")

    def squares(self, top, only=None):
        """A square for the picture of each body in the line. One without a file stays empty. only: where that of the root stands, if it is the only one."""
        g, y, side = self.g, round(top), int(min(self.column - 8, 130))
        for body, x in self.columns() if only is None else [(self.root, only)]:
            left, guessed = round(x - side / 2), ""
            path = self.plates / f"{body.id}.png" if self.plates and body.id not in self.back else None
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
        largest = max([self.size(b) * self.reach(b)[1] for b in self.majors] + [20])
        radius = self.size(self.root) * self.reach(self.root)[1]
        line = max(y + 92 + largest, y + 44 + radius) if self.majors else y + 34 + max(ROOT_RADIUS, radius)
        if self.majors:
            self.distances(y, line)

        self.way_up(line)
        if self.turning:
            self.ball(line)
        else:
            self.draw(self.root, self.middle, line)
            draw_turning(g, self.root, self.middle, line, self.size(self.root))
        g.text(self.middle, line + max(radius, 60) + 24, self.root.name, "middle", style="b")
        lowest = line + max(radius, 60) + 34
        spots = {}
        for body in self.majors:
            spots[body.id], below = [], line + largest + 14
            for minor in self.minors[body.id][:MOST_MINORS]:
                high = self.size(minor) * self.reach(minor)[1]
                spots[body.id].append(below + high + 12)
                below = spots[body.id][-1] + high
            lowest = max(lowest, below + (30 if len(self.minors[body.id]) > MOST_MINORS else 16))
        with self.window():
            for belt in self.belts:
                self.belt(belt, y + 76, line, min(48, largest))
            for body, x in self.seen:
                self.major(body, x, line, spots[body.id])
        return lowest

    def belt(self, belt, names, line, half):
        """A cloud of dots between the columns of its neighbors, or behind the last. It has no size to compare, and no column."""
        g, kind = self.g, "faint" if belt.id in self.back else kind_of(belt)
        i = sum((b.get("distance") or 0) < math.sqrt(belt.get("inner") * belt.get("outer")) for b in self.majors)
        x = self.begins + self.column * (i - self.start) - (10 if i == len(self.majors) else 0)
        for k in range(44):  # evenly without a pattern, by two steps that never meet, and denser toward the middle
            across, up = (k * .7548777 % 1) * 2 - 1, (k * .5698403 % 1) * 2 - 1
            a, b = x + 8 * across * abs(across) ** .3, line + half * up
            g.path([(a, b), (a + 1, b), (a + 1, b + 1), (a, b + 1), (a, b)], kind, fill=kind)
        self.place("belt", x - 10, line - half, x + 10, line + half, body=belt.id)
        wide = g.wide(belt.name) / 2 + 3
        beside = [g.wide(self.majors[j].name) / 2 for j in (i - 1, i) if 0 <= j < len(self.majors)]
        if i < len(self.majors) and wide + max(beside) < self.column / 2:  # else the card says it
            g.text(x, names, belt.name, "middle", "faint" if belt.id in self.back else "thin")
            self.place("name", x - wide, names - 13, x + wide, names + 5, body=belt.id)

    def ball(self, line):
        """Where a window draws the root as a ball that turns, and what it has to know for that."""
        body, x, size, kind = self.root, self.middle, self.size(self.root), kind_of(self.root)
        colors = lambda kind: {"light": painters.LIGHT[kind], "dark": painters.DARK[kind]}
        rings = [{"body": ring.id, "inner": inner, "outer": outer, "color": colors(kind_of(ring)), "made up": self.system.invented(body) and ring.made_up}
                 for ring in self.rings[body.id] for inner, outer in [ring.reach(body)]]
        self.place("globe", x - size, line - size, x + size, line + size, of=body.id, kind=kind, color=colors(kind), tilt=body.get("tilt"),
                   turns=bool(body.get("day")) and not locked(body), locked=locked(body), rings=rings)
        self.place_body(body, x, line)
        left = x + size * self.reach(body)[0] + 40 if self.alone else COLUMNS + 6
        handle = left - 22
        if self.atlas:
            wide = min(2 * ALONE / FLATNESS, self.right - left - 182) if self.alone else self.begins - left - 34
            high = wide * FLATNESS
            self.place("atlas", left, line - high / 2, left + wide, line + high / 2, of=body.id)
            if self.alone:
                self.place("legend", left, line + ALONE + 14, self.right, line + ALONE + 14 + LEGEND, of=body.id)
            handle = left + wide + 12
        elif self.alone and self.words:
            self.place("legend", handle + 34, line - LEGEND / 2, self.right - 154, line + LEGEND / 2, of=body.id)
        # The handle: a narrow edge that stays, with an arrow for the way the map goes.
        g, half, way, middle = self.g, max(30, size * .4), -1 if self.atlas else 1, handle + 5
        g.path([(handle, line - half), (handle + 10, line - half), (handle + 10, line + half), (handle, line + half), (handle, line - half)], "thin", fill="page")
        g.path([(middle - 2 * way, line - 4), (middle + 2 * way, line), (middle - 2 * way, line + 4), (middle - 2 * way, line - 4)], fill="ink")
        self.place("drawer", handle - 5, line - half - 4, handle + 15, line + half + 4, of=body.id, open=self.atlas, others=bool(self.majors))

    def way_up(self, line):
        """A diamond left of the root for what it circles. A click on it leads there."""
        chain = self.chain + ([self.part] if self.part else [])
        if len(chain) < 2:
            return
        g, up, kind = self.g, chain[-2], kind_of(chain[-2])
        g.line(UP + DIAMOND, line, self.middle - self.size(self.root), line, "thin")
        g.path([(UP - DIAMOND, line), (UP, line - DIAMOND), (UP + DIAMOND, line), (UP, line + DIAMOND), (UP - DIAMOND, line)], kind, fill=kind)
        wide = g.wide(up.name)
        g.text(max(4, UP - wide / 2), line + DIAMOND + 16, up.name)
        self.place("up", 0, line - DIAMOND - 6, max(UP + DIAMOND + 4, 8 + wide), line + DIAMOND + 22, body=up.id)

    def major(self, body, x, line, spots):
        """A body of the line with those below it."""
        g, minors = self.g, self.minors[body.id]
        if spots:
            g.line(x, line + self.size(body), x, spots[-1], "faint" if body.id in self.back else "thin")
        self.draw(body, x, line)
        if body.id not in self.back:
            draw_turning(g, body, x, line, self.size(body))
        for minor, spot in zip(minors, spots):
            size, name = self.size(minor) * self.reach(minor)[0], minor.name.rsplit(".", 1)[-1]
            self.draw(minor, x, spot)
            self.place("name", x + size + 5, spot - 8, x + size + 9 + g.wide(name), spot + 8, body=minor.id)
            g.text(x + size + 7, spot + 4, name, color="faint" if minor.id in self.back else "ink")
        if len(minors) > len(spots):
            below = spots[-1] + self.size(minors[len(spots) - 1]) * self.reach(minors[len(spots) - 1])[1]
            g.text(x, below + 16, f"+{len(minors) - len(spots)} more", "middle", "thin")

    def distances(self, y, line):
        """A scale that is true but for its cuts, with a line from each place on it to the column of the body.

        It holds the part of the strip in view. At an edge between two bodies it ends between their distances.
        """
        g, ruler = self.g, y + 34
        everywhere = [0] + [b.get("distance") or 0 for b in self.majors]

        def at(column):
            """The distance at a place on the strip. A body stands in the middle of its column."""
            i = min(int(column + .5), len(everywhere) - 1)
            share = column / .5 if i == 0 else column + .5 - i
            return everywhere[i] + share * (everywhere[min(i + 1, len(everywhere) - 1)] - everywhere[i])

        inside = [i for i in range(len(self.majors)) if self.start < i + .5 < self.start + self.count]
        points, bodies, places = [at(self.start)] + [everywhere[i + 1] for i in inside], [self.majors[i] for i in inside], [self.xs[i] for i in inside]
        if at(self.start + self.count) > points[-1]:
            points.append(at(self.start + self.count))
        self.gone = cuts([p - points[0] for p in points[1:]], width=self.right - 10 - self.begins)
        far = everywhere[-1] > 1.5e10
        unit = AU if far else 1e3

        def length(v):
            return f"{digits(v / AU)} au" if far else f"{float(f'{v / 1e3:.3g}'):,.0f} km"

        rest = points[-1] - points[0] - sum(points[i + 1] - points[i] for i in self.gone) or 1
        per_meter = (self.right - 10 - self.begins - TEAR * len(self.gone)) / rest
        title = f"distance in {'au' if far else 'km'}, true " + ("but for the cuts" if self.gone else "to scale")
        g.text(LEFT, y, title, color="thin", style="i")
        before, behind = sum(x < self.begins for x in self.xs), sum(x > self.right for x in self.xs)
        if self.is_strip and before:
            g.text(LEFT, y + 17, f"{before:,} before", color="ink")

        edges = [self.begins]
        for i in range(len(points) - 1):
            edges.append(edges[-1] + (TEAR if i in self.gone else (points[i + 1] - points[i]) * per_meter))
        tears = [edges[i] + TEAR / 2 for i in self.gone]
        if self.is_strip and behind:
            more, x = f"{behind:,} more", self.right - 12
            for tear in reversed(tears):  # not over the words above a cut
                if x > tear - 28 and x - g.wide(more) < tear + 28:
                    x = tear - 34
            g.text(x, y, more, "end", "ink")
        step = round_step(rest / 6 / unit) * unit
        for i in range(len(points) - 1):
            a, b, start, end = edges[i], edges[i + 1], points[i], points[i + 1]
            body = bodies[i] if i < len(bodies) else self.majors[inside[-1] + 1]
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
        for body, spot, x in zip(bodies, edges[1:], places):
            pale = body.id in self.back
            g.mark("dot", spot, ruler)
            g.line(spot, ruler + 3, x, ruler + 30, "faint" if pale else "thin")
        with self.window():
            for body, x in self.seen:
                half = g.wide(body.name) / 2 + 3
                g.text(x, ruler + 42, body.name, "middle", "faint" if body.id in self.back else "ink", "b")
                self.place("name", x - half, ruler + 29, x + half, ruler + 47, body=body.id)

        g.line(ROOT, line, min(self.right, self.xs[-1]), line, "thin")
        for i in self.gone:
            if i == len(bodies) or i == 0 and self.start > 0:
                continue  # one of its ends lies beyond the edge
            before = places[i - 1] if i else ROOT + ROOT_RADIUS + 8
            after = places[i] if i else places[0] - self.column / 2
            middle = (before + after) / 2
            torn(g, middle, line - 14, line + 14)
            self.place("torn", middle - 8, line - 16, middle + 8, line + 16, before=bodies[i].id, cut=points[i + 1] - points[i])

    def table(self, y):
        g = self.g
        g.line(LEFT, y + 4, self.right, y + 4)
        y += 18

        def write(said, x, body, plain):
            g.text(x, y, said, "middle", "faint" if body.id in self.back else "thin" if plain else "ink")

        for body, x in self.columns():
            g.text(x, y, body.name, "middle", "faint" if body.id in self.back else "ink", "b")
        for what in self.shown:
            y += 17
            g.text(LEFT, y, label(what), color="thin", style="i")
            for body, x in self.columns():
                write(body.says(what), x, body, body.says(what) in ("-", "not stated"))
        if any(self.rings[body.id] for body in (self.root, *self.majors)):
            y += 17
            g.text(LEFT, y, "ring, radii", color="thin", style="i")
            for body, x in self.columns():
                rings = self.rings[body.id]
                write(across(rings, body) if rings else "-", x, body, not rings)
        g.line(LEFT, y + 6, self.right, y + 6)
        return y + 33

    def legend(self, y):
        """How to read the figure: only the kinds and signs that it holds."""
        g, x = self.g, 36
        minors = [b for around in self.minors.values() for b in around]
        rings = [ring for around in self.rings.values() for ring in around]
        present = {kind_of(b) for b in (self.root, *self.majors, *minors, *rings, *self.belts)}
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
        if rings:
            x, y = room(38, "ring above the equator")
            for size in (8, 14):
                g.path([(x + 14 + size * math.cos(i * math.pi / 20), y - 3 + OPEN * size * math.sin(i * math.pi / 20)) for i in range(41)])
            x = explain(38, "ring above the equator")
        if self.belts:
            x, y = room(24, "belt of small bodies")
            for a, b in ((0, 0), (5, -7), (10, -2), (3, 5), (14, -9), (13, 4), (8, 2)):
                g.path([(x + a, y - 2 + b), (x + a + 1, y - 2 + b), (x + a + 1, y - 1 + b), (x + a, y - 1 + b), (x + a, y - 2 + b)], fill="ink")
            x = explain(24, "belt of small bodies")
        if any(map(self.system.invented, [b for b in (*self.majors, *minors) if b.made_up][:1])):
            x, y = room(24, "not known, made up")
            g.path(ring(x + 8, y - 3, 8), dash=INVENTED)
            x = explain(24, "not known, made up")
        if self.majors and self.gone:
            x, y = room(20, "distance cut out")
            torn(g, x + 6, y - 11, y + 5)
            explain(20, "distance cut out")

        y += 26
        rule = "" if self.alone else f"size: ten times as large is drawn {10 ** POWER:.1f} times as large"
        if any(self.scale * b.get("radius") ** POWER < SMALLEST for b in (*self.majors, *minors)):
            rule += f", but nothing below {2 * SMALLEST} pixels"
        g.text(LEFT, y + 2, rule, color="thin", style="i")
        x, lowest = LEFT + g.wide(rule) + 24, 0
        for meters in () if self.alone else (1e5, 1e6, 1e7, 1e8):
            radius, text = self.scale * meters ** POWER, f"{meters / 1e3:,.0f} km"
            if SMALLEST <= radius <= 26:
                g.path(ring(x + radius, y - 2 + max(0, radius - 10), radius), "thin")
                g.text(x + 2 * radius + 6, y + 2, text, color="thin")
                x += 2 * radius + 30 + g.wide(text)
                lowest = max(lowest, 2 * radius - 20)

        y += 22 + lowest if rule else 0  # one body has nothing to compare its size with
        y = g.paragraph(LEFT, y, "   ".join(explained([self.root, *self.majors], self.shown)), self.right - LEFT, "thin") - 15
        if not self.plates:
            y += 18
            g.text(LEFT, y, "The empty squares wait for their pictures.", color="thin")
        if self.far:
            named = ", ".join(f"{ring.name}, {ring.span()}" for ring in self.far)
            y = g.paragraph(LEFT, y + 18, f"Too wide to draw at this size: {named}.", self.right - LEFT, "thin") - 15
        if self.hidden:
            y += 18
            g.text(LEFT, y, f"{self.hidden:,} hidden, since they do not match.")
        if self.is_strip and self.plates and not self.guesses:
            y += 18  # so that the height stays while one pans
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
        bodies = [{"id": b.id, "name": b.name, "kind": b.kind, "parent": b.parent, "around": len(self.system.around(b))} | ({"back": True} if b.id in self.back else {})
                  for b in (*self.system.bodies, *self.system.rings, *self.system.belts) if b.id in shown]
        outward = self.root.id if self.part else self.chain[-2].id if len(self.chain) > 1 else None
        strip = {"from": self.start, "columns": self.count, "of": len(self.majors), "column": self.column, "left": self.begins, "right": self.right}
        return {"format": "ray.map", "version": 1, "width": self.g.width, "height": self.g.height, "at": (self.part or self.root).id, "outward": outward,
                "strip": strip if self.is_strip else None, "hidden": self.hidden, "bodies": bodies, "places": self.places, "accents": self.g.accents()}
