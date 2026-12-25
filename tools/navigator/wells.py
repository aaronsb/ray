"""All bodies of a system in one row, from the deepest gravity well to the smallest, with all their values, and several
systems below each other on one scale. Both are for tuning the generator."""
import math

import painters
from bodies import digits, label, noted, printable, thousands, used
from painters import Figure, ring

WIDTH, LEFT, RIGHT = 1280, 24, 1256
MOST = 16   # bodies in one row
WELL = 72   # pixels for each ten times in the speed to escape

# What several systems can be compared by, with the title of the scale and its unit in SI.
AXES = {
    "escape": ("speed to escape, km/s", 1e3),
    "radius": ("radius, km", 1e3),
    "mass": ("mass, kg", 1),
    "gravity": ("gravity, m/s²", 1),
    "period": ("orbit takes, days", 86400),
    "distance": ("distance, million km", 1e9),
    "warmth": ("warmth, K", 1),
    "balance": ("warmth without air, K", 1),
    "light": ("light, Earth 1", 1),
    "day": ("turns in, hours", 3600),
}


def disc(radius):
    """The radius of a circle in pixels: ten more for each ten times."""
    return max(2, 10 * (math.log10(radius / 1e3) - 2.4))


def draw_body(g, body, x, y, radius):
    g.path(ring(x, y, radius), fill={"star": "ink", "planet": "page"}.get(body.kind, "thin"))


def escape(body):
    return body.get("escape") or 0


def one_row(system, orbit=False):
    g = Figure(WIDTH, 800)
    deepest = [b for b in system.by_well() if escape(b) > 0]
    shown, rest = deepest[:MOST], deepest[MOST:]
    if not shown:
        raise ValueError("no body has a speed to escape")
    row = [b for b in system.by_orbit() if b in shown] if orbit else shown
    first, column = 126, (RIGHT - 126) / MOST
    at = {b.id: first + column * (i + .5) for i, b in enumerate(row)}
    owners = [b for b in row if b.kind != "star" and any(m.parent == b.id for m in row)]
    top = 110 + 16 * len(owners)
    low, high = math.floor(math.log10(min(map(escape, shown)) / 1e3) + 1e-9), 3

    g.text(LEFT, 40, system.title, style="b", big=2)
    x = RIGHT
    for text, on in (("by orbit", orbit), ("by well", not orbit)):
        g.text(x, 38, text, "end", "ink" if on else "thin", "b" if on else "")
        if on:
            g.line(x - g.wide(text), 43, x, 43, "accent")
        x -= g.wide(text) + 22
    g.text(x, 38, "in order", "end", "thin", "i")
    g.line(LEFT, 54, RIGHT, 54, "faint")

    # A bracket over the row for each planet whose moons are in it. The first one lies lowest, so that no name lies on
    # the line of another.
    for i, owner in enumerate(sorted(owners, key=lambda b: at[b.id], reverse=True)):
        moons = [at[m.id] for m in row if m.parent == owner.id]
        x, y = at[owner.id], top - 30 - 16 * (len(owners) - 1 - i)
        g.line(min([x, *moons]), y, max([x, *moons]), y)
        g.line(x, y - 3, x, top)
        g.mark("square", x, y)
        for moon in moons:
            g.line(moon, y, moon, top - 1, dash=(2, 3))
            g.mark("dot", moon, y)
        name = f"{owner.name}, {len(moons)} moon{'s' * (len(moons) > 1)} shown"
        leftmost = x < min(moons)
        g.text(x - 10 if leftmost else x + 10, y + 4, name, "end" if leftmost else "start")

    for power in range(low, high + 1):
        y = top + WELL * (power - low)
        g.line(first, y, RIGHT, y, "faint")
        g.text(first - 8, y + 4, f"{10. ** power:,g}", "end", "thin")
    for i, text in enumerate(("speed to", "escape,", "km/s")):
        g.text(LEFT, top + 4 + 14 * i, text, color="thin", style="i")
    for body in row:
        x, y, radius = at[body.id], top + WELL * (math.log10(escape(body) / 1e3) - low), disc(body.get("radius"))
        half = column / 2 - 1
        g.path([(x + half * i / 24, top + (y - top) * (1 - math.sqrt(abs(i / 24)))) for i in range(-24, 25)], "thin")
        draw_body(g, body, x, y, radius)
        tilt = body.get("tilt")
        if tilt and tilt >= 1:
            s, c = math.sin(math.radians(tilt)), math.cos(math.radians(tilt))
            for side in (-1, 1):
                a, b = side * (radius + 1), side * (radius + 8)
                g.line(x + a * s, y - a * c, x + b * s, y - b * c)
        if body.kind == "star":
            for i in range(12):
                c, s = math.cos(i * math.pi / 6), math.sin(i * math.pi / 6)
                g.line(x + (radius + 3) * c, y + (radius + 3) * s, x + (radius + 6) * c, y + (radius + 6) * s)

    y = top + WELL * (high - low) + 44
    names = {b.id: b.name for b in system.bodies}
    g.line(LEFT, y - 16, RIGHT, y - 16)
    for body in row:
        g.text(at[body.id], y, body.name, "middle", style="b")
    g.line(LEFT, y + 6, RIGHT, y + 6, "thin")
    y += 25
    rows = [("kind", lambda b: b.kind), ("circles", lambda b: names.get(b.parent, "-"))]
    rows += [(label(what), lambda b, what=what: b.says(what)) for what in used(row)]
    for name, says in rows:
        g.text(LEFT, y, name, color="thin", style="i")
        for body in row:
            said = says(body)
            g.text(at[body.id], y, said, "middle", "thin" if said in ("-", "not stated") else "ink")
        y += 19
    g.line(LEFT, y - 13, RIGHT, y - 13)

    y += 8
    g.text(24, y, "5.97e24  stated")
    g.text(150, y, "*5.97e24  drawn from the seed")
    g.text(360, y, "=5.97e24  follows from the others")
    g.text(600, y, "-  does not apply", color="thin")
    if noted(row):
        g.text(730, y, "5.97e24?  its relation is used beyond its range")
    y += 48
    g.text(LEFT, y, "size, ten pixels more for each ten times", color="thin", style="i")
    x = 300
    for meters in (1e6, 1e7, 1e8):
        radius, text = disc(meters), f"{meters / 1e3:,.0f} km"
        g.path(ring(x, y - 4, radius))
        g.text(x + radius + 6, y, text)
        x += 2 * radius + g.wide(text) + 40
    g.text(x + 10, y, "star full with rays, planet empty, moon gray; strokes at a circle: its tilted axis", color="thin", style="i")
    y += 40
    if rest:
        g.text(LEFT, y, f"{len(rest)} smaller bodies of the data are left out. The deepest of them is {rest[0].name}, "
                        f"{thousands(escape(rest[0]))} km/s to escape.", color="thin")
        y += 16
    if any("balance" in b.values for b in row):
        g.text(LEFT, y, "no air: the warmth that light alone gives without air. For the star it is that of its surface.", color="thin")
        y += 16
    if "sources" in system.about:
        g.text(LEFT, y, f"Sources: {printable(system.about['sources'])}", color="thin")
        y += 16
    g.height = int(y)
    return g


def spread(wanted, widths, right, gap=8):
    """Places for words in one line, in the same order, each as near to its wish as the others allow."""
    offsets = [0]
    for a, b in zip(widths, widths[1:]):
        offsets.append(offsets[-1] + (a + b) / 2 + gap)
    groups = []  # words that push each other share one place, less their offsets
    for want, offset in zip(wanted, offsets):
        groups.append((want - offset, 1))
        while len(groups) > 1 and groups[-2][0] > groups[-1][0]:
            (b, m), (a, n) = groups.pop(), groups.pop()
            groups.append(((a * n + b * m) / (n + m), n + m))
    out = [place + offset for place, offset in zip((place for place, n in groups for _ in range(n)), offsets)]
    for i in reversed(range(len(out))):
        out[i] = min(out[i], right - widths[i] / 2)
        right = out[i] - widths[i] / 2 - gap
    return out


def same(body):
    """What tells that two files speak of the same body."""
    return "star" if body.kind == "star" else body.id


def changes(old, new):
    """What came and went between two rows, in words."""
    out = []
    for word, here, there in (("gone since the row above", old, new), ("new", new, old)):
        lost = [b for id, b in here.items() if id not in there]
        moons = sum(b.kind == "moon" for b in lost)
        words = [b.name for b in lost if b.kind == "planet"] + [f"{moons} moon{'s' * (moons > 1)}"] * bool(moons)
        if words:
            out.append(f"{word}: {', '.join(words)}.")
    return "  ".join(out)


def several(systems, on="escape", least=1e3):
    """Systems below each other on one scale.

    A line leads from each body to the same one in the next row, and stands upright where nothing changed. Bodies that
    one leaves with less than 1 km/s are left out.
    """
    title, unit = AXES[on]
    first, last, step, moons_below = 190, 1240, 140, 34

    def seen(body):
        return escape(body) >= least and (body.get(on) or 0) > 0

    powers = [math.log10(b.get(on) / unit) for system in systems for b in system.bodies if seen(b)]
    if not powers:
        raise ValueError(f"no body to compare by {on}")
    low, high = math.floor(min(powers) + 1e-9), math.ceil(max(powers) - 1e-9)
    high += high == low

    def across(value):
        return last - (last - first) * (math.log10(value) - low) / (high - low)

    g = Figure(WIDTH, 118 + step * len(systems))
    end = 92 + step * len(systems)
    g.text(LEFT, 40, "Row by row, on one scale", style="b", big=2)
    g.line(LEFT, 54, RIGHT, 54, "faint")
    g.text(LEFT, 74, title, color="thin", style="i")
    for power in range(low, high + 1):
        for m in (1, 2, 5) if power < high and high - low < 5 else (1,):
            value = m * 10. ** power
            x = across(value)
            g.line(x, 80, x, end - 14, "faint", None if m == 1 else (1, 3))
            g.text(x, 74, f"{value:,g}" if value < 1e7 else digits(value, 1), "middle", "thin")

    news, above = [], None
    for i, system in enumerate(systems):
        y = 128 + step * i
        spots = {same(b): (across(b.get(on) / unit), y + moons_below * (b.kind == "moon")) for b in system.bodies if seen(b)}
        everything = {same(b): b for b in system.bodies}
        # Another seed has other bodies, whatever they are called.
        joined = above and not (None not in (above[0].seed, system.seed) and above[0].seed != system.seed) \
            and any(b.kind == "planet" and same(b) in above[2] for b in system.bodies)
        if joined:
            for id, (x, spot) in spots.items():
                if id in above[1]:
                    g.line(*above[1][id], x, spot, "thin", (2, 3) if spot > y else None)
        news.append(changes(above[2], everything) if joined else "")
        above = system, spots, everything

    for i, system in enumerate(systems):  # the bodies over all lines
        y = 128 + step * i
        g.line(first, y, last, y)
        g.line(first, y + moons_below, last, y + moons_below, "faint")
        g.text(LEFT, y - 14, system.title, style="b")
        for kind, lower in (("planet", 4), ("moon", 4 + moons_below)):
            bodies = [b for b in system.bodies if b.kind == kind]
            shown = sum(map(seen, bodies))
            g.text(LEFT, y + lower, f"{len(bodies)} {kind}{'s' * (len(bodies) != 1)}" + (f", {shown} shown" if shown < len(bodies) else ""))
        if news[i]:
            g.text(LEFT, y + 84, news[i])
        for body in filter(seen, system.by_well()):
            draw_body(g, body, across(body.get(on) / unit), y + moons_below * (body.kind == "moon"), disc(body.get("radius")) / 2)
        for moon in (False, True):  # names above the planets and below the moons, each with a line to its own circle
            row = sorted((b for b in system.bodies if seen(b) and (b.kind == "moon") == moon), key=lambda b: -b.get(on))
            way, base = (1, y + moons_below) if moon else (-1, y)
            wishes = [across(b.get(on) / unit) for b in row]
            for body, x, spot in zip(row, wishes, spread(wishes, [g.wide(b.name) for b in row], RIGHT)):
                g.line(x, base + way * (disc(body.get("radius")) / 2 + 2), spot, base + way * 27)
                g.text(spot, base + (38 if moon else -31), body.name, "middle")
    g.text(LEFT, end + 12, f"Shown is what takes {least / 1e3:g} km/s or more to escape. Circles have half the size of the single row.", color="thin")
    return g


def table(system, orbit=False):
    """All values as text, one body on a line."""
    names, quantities = {b.id: b.name for b in system.bodies}, used(system.bodies)
    rows = [["name", "kind", "circles", *(painters.plain(label(what)) for what in quantities)]]
    for b in system.by_orbit() if orbit else system.by_well():
        rows.append([b.name, b.kind, names.get(b.parent, "-"), *map(b.says, quantities)])
    widths = [max(map(len, column)) for column in zip(*rows)]
    lines = ["  ".join(cell.ljust(w) if i < 3 else cell.rjust(w) for i, (cell, w) in enumerate(zip(row, widths))).rstrip() for row in rows]
    return "\n".join([system.title, *lines, "* drawn from the seed, = follows from the others, - does not apply, ? its relation is used beyond its range"])
