"""Reads the bodies of a system, one on a line as JSON, and writes their values for people.

Only this file knows the form that tools/system writes. A quantity that is left out, or has a reason under "none",
does not apply to the body. A null alone is not stated. Of some values only a limit is known, as "least" or "most".
"""
import json
import math
import sys
from pathlib import Path

AU, EARTH_MASS, EARTH_RADIUS = 1.495978707e11, 5.97217e24, 6.371e6

# Where a value comes from, as a sign before it, so that it does not hang on color.
SIGNS = {"stated": "", "drawn": "*", "follows": "="}
FROM_LEAST = "^"                      # follows from a least mass that is given, and the angle of view
LIMITS = {"least": ">", "most": "<"}  # only this limit is given, and no value

# What one unit is in SI. Some units mean another thing for each quantity.
UNITS = {("mass", "earth"): EARTH_MASS, ("radius", "earth"): EARTH_RADIUS, ("light", "earth"): 1, "au": AU, "km": 1e3, "m": 1, "kg": 1,
         "day": 86400, "hour": 3600, "s": 1, "km/s": 1e3, "m/s": 1, "m/s2": 1, "K": 1, "degree": 1}

ALSO = {"distance": "orbit", "balance": "temperature"}  # the name in the data, where it differs
SHORT = {"ice and rock": "ice+rock", "may be liquid": "maybe wet", "boils away": "boils"}  # so that a word fits its column


def printable(text):
    """Text from a file, without signs that a terminal would obey."""
    return "".join(c if c.isprintable() else "\ufffd" for c in str(text))


def digits(v, n=3):
    size = abs(v)
    if v == 0:
        return "0"
    if size >= 1e6 or size < 1e-3:
        e = math.floor(math.log10(size))
        return f"{v / 10 ** e:.{n - 1}f}e{e}"
    return f"{v:,.0f}" if size >= 100 else f"{v:.{max(0, n - 1 - math.floor(math.log10(size)))}f}"


def thousands(v):
    return digits(v / 1e3)


def time(v):
    hours = v / 3600
    return f"{digits(hours)} h" if hours < 48 else f"{digits(hours / 24)} d" if hours < 24000 else f"{digits(hours / 8766)} y"


def degrees(v):
    return digits(v, 2) if v < 10 else f"{v:.0f}"


# Each quantity with the name of its row and the way to write it.
QUANTITIES = {
    "radius": ("radius, km", thousands),
    "mass": ("mass, kg", digits),
    "gravity": ("gravity, m/s²", digits),
    "escape": ("to escape, km/s", thousands),
    "period": ("orbit takes", time),
    "distance": ("distance, km", None),
    "light": ("light, Earth 1", digits),
    "warmth": ("warmth, K", digits),
    "balance": ("no air, K", digits),
    "day": ("turns in", time),
    "tilt": ("tilt, degrees", degrees),
}
WORDS = ("class", "air", "water")
EDGES = ("inner", "outer")  # of a ring, from the middle of the body that it lies around


class Value:
    """A value, or the limit of one: then `value` is None, and only `shown` is there."""

    def __init__(self, what, data):
        origin, self.note = data.get("origin"), data.get("note")
        value, unit = data.get("value"), data.get("unit")
        limits = [limit for limit in LIMITS if data.get(limit) is not None]
        if value is None:
            value, self.sign = data[limits[0]], LIMITS[limits[0]]
        elif origin in SIGNS:
            self.sign = SIGNS[origin]
        else:
            raise ValueError(f"{what} comes from {origin!r}, and only stated, drawn and follows are known")
        if what in WORDS:
            self.shown = self.value = printable(value)
            return
        scale = UNITS.get((what, unit), UNITS.get(unit))
        if scale is None:
            raise ValueError(f"{what} has the unit {unit!r}, which is not known")
        if not isinstance(value, (int, float)) or not math.isfinite(value):
            raise ValueError(f"{what} is no number")
        self.shown = value * scale
        self.value = None if data.get("value") is None else self.shown


class Body:
    def __init__(self, data):
        self.id, self.kind, self.parent = data["id"], printable(data["kind"]), data.get("parent")
        if not isinstance(self.id, str) or not self.id.isprintable() or not self.id or "/" in self.id:
            raise ValueError(f"{self.id!r} is no id")  # it also names the file of a picture
        self.name = printable(data.get("name", self.id))
        self.values = {}
        for what in (*QUANTITIES, *WORDS):
            name = what if what in data else ALSO.get(what)
            if name not in data or data[name] and data[name].get("none"):
                continue
            given = data[name]
            known = given and any(given.get(key) is not None for key in ("value", *LIMITS))
            self.values[what] = Value(what, given) if known else None
        if "least-mass" in data and self.values.get("mass") and self.values["mass"].sign == SIGNS["follows"]:
            self.values["mass"].sign = FROM_LEAST
        given = {key for key, value in data.items() if isinstance(value, dict) and value.get("origin") == "stated"}
        self.made_up = not given                          # nothing about it is given
        self.placed = bool(given & {"orbit", "period"})  # somebody has found it where it is

    def get(self, what):
        return self.values[what].value if self.values.get(what) else None

    def says(self, what):
        """A value as it stands in a table: its origin, the value, and a ? if its relation is used beyond its range."""
        if what not in self.values:
            return "-"
        value = self.values[what]
        if value is None:
            return "not stated"
        if what in WORDS:
            text = SHORT.get(value.shown, value.shown)
        elif what == "distance":
            text = thousands(value.shown) if self.kind == "moon" else f"{digits(value.shown / AU)} au"
        else:
            text = QUANTITIES[what][1](value.shown)
        return value.sign + text + ("?" if value.note else "")


class Ring(Body):
    """Countless small pieces that circle a body and are kept as one thing. It lies above the equator of that body."""

    def __init__(self, data):
        super().__init__(data)
        if self.parent is None:
            raise ValueError(f"a {self.kind} needs a parent")
        for what in EDGES:
            if not isinstance(data.get(what), dict) or data[what].get("value") is None:
                raise ValueError(f"no {what!r}")
            self.values[what] = Value(what, data[what])
        if not 0 < self.get("inner") <= self.get("outer"):
            raise ValueError(f"the inner edge of a {self.kind} lies outside of its outer one")
        through = (data.get("lets-through") or {}).get("value")
        if through is not None and not (isinstance(through, (int, float)) and 0 <= through <= 1):
            raise ValueError("lets-through is no share between 0 and 1")
        self.through = through or 0

    def reach(self, body):
        """Its edges in radii of the body that it lies around."""
        return tuple(self.get(edge) / body.get("radius") for edge in EDGES)

    def span(self):
        """Its edges in the unit that suits them."""
        inner, outer = (self.get(edge) for edge in EDGES)
        return f"{digits(inner / AU)} to {digits(outer / AU)} au" if outer > 1.5e10 else f"{inner / 1e3:,.0f} to {outer / 1e3:,.0f} km"


class Belt(Ring):
    """Countless bodies that circle a star and are kept as one thing."""


def across(rings, body):
    """From the inmost edge to the outmost one, in radii of the body, as it stands in a table. Each has its own origin."""
    inner, outer = min(rings, key=lambda ring: ring.get("inner")), max(rings, key=lambda ring: ring.get("outer"))
    a, b = f"{inner.reach(body)[0]:.2f}", f"{outer.reach(body)[1]:.2f}"
    first, last = inner.values["inner"].sign, outer.values["outer"].sign
    return first + a if a == b and first == last else f"{first}{a}-{last if last != first else ''}{b}"


def label(what):
    return what if what in WORDS else QUANTITIES[what][0]


def used(bodies):
    """The quantities that at least one body has."""
    return [what for what in (*WORDS, *QUANTITIES) if any(what in b.values for b in bodies)]


def explained(bodies, shown=(*WORDS, *QUANTITIES)):
    """The signs that stand at the shown values of these bodies, each with its meaning."""
    values = [b.values[what] for b in bodies for what in shown if b.values.get(what)]
    signs = {value.sign for value in values}
    out = ["no sign: given", "* drawn from the seed", "= follows from the others"]
    if FROM_LEAST in signs:
        out.append(f"{FROM_LEAST} from a least mass that is given")
    if signs & set(LIMITS.values()):
        out.append("> or < only this limit is given")
    out.append("- does not apply")
    if any(value.note for value in values):
        out.append("? its relation is used beyond its range")
    return out


class System:
    """The bodies of one file, with its title. A line without an id speaks of the whole file."""

    def __init__(self, lines, name=""):
        self.about, self.bodies, self.rings, self.belts = {}, [], [], []
        for number, line in enumerate(lines, 1):
            if not line.strip():
                continue
            try:
                data = json.loads(line)
                if "id" in data and data.get("kind") == "ring":
                    self.rings.append(Ring(data))
                elif "id" in data and data.get("kind") == "belt":
                    self.belts.append(Belt(data))
                elif "id" in data:
                    self.bodies.append(Body(data))
                    self.about.setdefault("seed", data.get("seed"))
                else:
                    self.about.update(data)
            except KeyError as e:
                raise ValueError(f"line {number}: no {e}") from None
            except (ValueError, AttributeError) as e:
                raise ValueError(f"line {number}: {e}") from None
        if not self.bodies:
            raise ValueError("no body in the data")
        ids = {b.id for b in self.bodies}
        parts = [*self.rings, *self.belts]
        if len(ids | {part.id for part in parts}) < len(self.bodies) + len(parts):
            raise ValueError("two bodies with one id")
        for part in parts:
            if part.parent not in ids:
                raise ValueError(f"the {part.kind} {part.id} lies around {part.parent}, which is not there")
        self.inside = {}  # what circles each body
        for b in self.bodies:
            self.inside.setdefault(b.parent, []).append(b)
        for around in self.inside.values():
            around.sort(key=lambda b: (b.get("distance") or 0, b.id))
        self.seed = self.about.get("seed")
        title = f"Seed {self.seed}" if self.seed is not None and name in ("", f"seed-{self.seed}") else name
        self.title = printable(self.about.get("title", title + (f", kept {self.about['kept']}" if "kept" in self.about else "")))

    @classmethod
    def read(cls, path):
        if path == "-":
            return cls(sys.stdin)
        with open(path, encoding="utf-8") as f:
            return cls(f, Path(path).stem)

    def credits(self):
        """Whom to thank for the data, as the lists of real stars ask for it."""
        sources = self.about.get("sources", [])
        if not isinstance(sources, list):
            sources = [sources]
        words = [source.get("credit") or source.get("name", "") if isinstance(source, dict) else source for source in sources]
        return [printable(word) for word in words if word]

    def invented(self, body):
        """Whether a body is made up in a system where others are known. Where nothing is known, it would say nothing."""
        return body.made_up and any(b.placed for b in self.bodies)

    def around(self, body):
        """What circles a body, from the inside out."""
        return self.inside.get(body.id, [])

    def rings_of(self, body):
        """The rings of a body, from the inside out."""
        return sorted((ring for ring in self.rings if ring.parent == body.id), key=lambda ring: (ring.get("inner"), ring.id))

    def roots(self):
        ids = {b.id for b in self.bodies}
        return [b for b in self.bodies if b.parent not in ids]

    def by_orbit(self):
        """Each body, and behind it what circles it."""
        def tree(body):
            return [body] + [inner for b in self.around(body) for inner in tree(b)]
        return [b for root in self.roots() for b in tree(root)]

    def by_well(self):
        """From the deepest gravity well to the smallest."""
        return sorted(self.bodies, key=lambda b: (-(b.get("escape") or 0), b.id))
