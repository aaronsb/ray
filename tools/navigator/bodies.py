"""Reads the bodies of a system, one on a line as JSON, and writes their values for people.

Only this file knows the form that tools/system writes. A quantity that is left out, or has a reason under "none",
does not apply to the body. A null alone is not stated.
"""
import json
import math
import sys
from pathlib import Path

AU, EARTH_MASS, EARTH_RADIUS = 1.495978707e11, 5.97217e24, 6.371e6

# Where a value comes from, as a sign before it, so that it does not hang on color.
SIGNS = {"stated": "", "drawn": "*", "follows": "="}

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


class Value:
    def __init__(self, what, data):
        self.origin, self.note = data.get("origin"), data.get("note")
        if self.origin not in SIGNS:
            raise ValueError(f"{what} comes from {self.origin!r}, and only stated, drawn and follows are known")
        value, unit = data["value"], data.get("unit")
        if what in WORDS:
            self.value = printable(value)
            return
        scale = UNITS.get((what, unit), UNITS.get(unit))
        if scale is None:
            raise ValueError(f"{what} has the unit {unit!r}, which is not known")
        if not isinstance(value, (int, float)) or not math.isfinite(value):
            raise ValueError(f"{what} is no number")
        self.value = value * scale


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
            self.values[what] = Value(what, given) if given and given.get("value") is not None else None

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
            text = SHORT.get(value.value, value.value)
        elif what == "distance":
            text = thousands(value.value) if self.kind == "moon" else f"{digits(value.value / AU)} au"
        else:
            text = QUANTITIES[what][1](value.value)
        return SIGNS[value.origin] + text + ("?" if value.note else "")


def label(what):
    return what if what in WORDS else QUANTITIES[what][0]


def used(bodies):
    """The quantities that at least one body has."""
    return [what for what in (*WORDS, *QUANTITIES) if any(what in b.values for b in bodies)]


def noted(bodies):
    return any(value and value.note for b in bodies for value in b.values.values())


class System:
    """The bodies of one file, with its title. A line without an id speaks of the whole file."""

    def __init__(self, lines, name=""):
        self.about, self.bodies = {}, []
        for number, line in enumerate(lines, 1):
            if not line.strip():
                continue
            try:
                data = json.loads(line)
                if "id" in data:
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
        if len({b.id for b in self.bodies}) < len(self.bodies):
            raise ValueError("two bodies with one id")
        self.seed = self.about.get("seed")
        title = f"Seed {self.seed}" if self.seed is not None and name in ("", f"seed-{self.seed}") else name
        self.title = printable(self.about.get("title", title + (f", kept {self.about['kept']}" if "kept" in self.about else "")))

    @classmethod
    def read(cls, path):
        if path == "-":
            return cls(sys.stdin)
        with open(path, encoding="utf-8") as f:
            return cls(f, Path(path).stem)

    def around(self, body):
        """What circles a body, from the inside out."""
        return sorted((b for b in self.bodies if b.parent == body.id), key=lambda b: (b.get("distance") or 0, b.id))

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
