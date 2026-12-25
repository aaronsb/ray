"""A sketch of the command line with entries that open and close.

    printf 'state star.mass 0.6 sun\nquit\n' | ray_line tools/system/kept-190.jsonl --json --shown p12 > line.json
    python3 quiet_line.py line.json PICTURE.png

The bodies and their values come from that file. The settings and the text of the mapping are made up.
"""
import json
import sys

import painters
from painters import Figure

WIDE, LEFT, RIGHT = 1280, 24, 1256
SIGN, TEXT = LEFT + 20, LEFT + 42  # the middle of a sign, and where words begin
ROW, SMALL = 26, 17                # a line of the history, and one of a table
SUN = 332946                       # masses of the Earth
for name, color in (("red", "#ff4646"), ("green", "#46ff46"), ("blue", "#4646ff"), ("row", "#0f1319")):
    painters.DARK[name] = painters.LIGHT[name] = color
BANDS = (("red", 850, 100, 610), ("green", 660, 40, 549), ("blue", 560, 40, 465))
COMMAND = "(mapping vegetation " + " ".join(f"(band (at {at}) (width {width}) (to {to}))" for _, at, width, to in BANDS) + ")"


def bodies(path):
    """All bodies before and after, by name."""
    said = [json.loads(line) for line in open(path)]
    before, after = ({b["id"]: b for b in s["to"]} for s in said if s.get("changed") == "bodies")
    return before, after


def differences(before, after):
    """Which values of which bodies are others now."""
    value = lambda body, what: body[what].get("value") if isinstance(body.get(what), dict) else None
    return {(id, what) for id in before for what in before[id] if value(before[id], what) != value(after[id], what)}


def caret(g, x, y, opened):
    """In a square, so that it is seen as something to press. The whole line can be pressed too."""
    g.path([(x - 9, y - 9), (x + 9, y - 9), (x + 9, y + 9), (x - 9, y + 9), (x - 9, y - 9)], "faint", fill="row")
    for k in range(6):  # rows or columns of 11, 9 ... 1 pixels
        ends = (x - 5 + k, y - 2 + k, x + 5 - k, y - 2 + k) if opened else (x - 2 + k, y - 5 + k, x - 2 + k, y + 5 - k)
        g.line(*ends)


def typed(g, y, words):
    g.text(SIGN - 2, y + 4, ">", color="accent")
    g.text(TEXT, y + 4, words)
    return y + ROW


def chosen(g, y, pane, words, opened=False):
    caret(g, SIGN, y, opened)
    g.text(TEXT, y + 4, pane, color="thin")
    g.text(TEXT + 54, y + 4, words, color="ink" if opened else "thin")
    return y + ROW


def table(g, x, y, heads, rows, columns):
    """The first row is thin. A color before a word is a small square."""
    for i, row in enumerate([heads] + rows):
        for at, cell in zip(columns, row):
            if i and cell in ("red", "green", "blue"):
                g.path([(x + at, y - 3), (x + at + 7, y - 3), (x + at + 7, y + 4), (x + at, y + 4), (x + at, y - 3)], cell, fill=cell)
                g.text(x + at + 14, y + 4, cell)
            else:
                g.text(x + at, y + 4, cell, color="ink" if i else "thin")
        if not i:
            g.line(x, y + 9, x + columns[-1] + 100, y + 9, "faint")
            y += 3
        y += SMALL
    return y


def history(g, y, before, after, opened):
    star, sun = before["star"], after["star"]
    here, then = before["p12"], after["p12"]
    number = lambda body, what: body[what]["value"]
    rows = [(id, name, f"{form(number(old, what))}{unit}", f"{form(number(new, what))}{unit}") for id, old, new, what, name, form, unit in (
        ("star", star, sun, "mass", "mass", lambda v: f"{v / SUN:.3f}", " sun"),
        ("star", star, sun, "class", "class", str, ""),
        ("star", star, sun, "temperature", "temperature", lambda v: f"{v:,.0f}", " K"),
        ("star", star, sun, "luminosity", "luminosity", lambda v: f"{v:.3f}", " sun"),
        ("star", star, sun, "radius", "radius", lambda v: f"{v * 6371:,.0f}", " km"),
        ("star", star, sun, "gravity", "gravity", lambda v: f"{v:.0f}", " m/s2"),
        ("p12", here, then, "light", "light", lambda v: f"{v:.3f}", " Earth"),
        ("p12", here, then, "balance", "balance", lambda v: f"{v:.0f}", " K"),
        ("p12", here, then, "period", "period", lambda v: f"{v:.0f}", " days"),
        ("p12", here, then, "day", "day", lambda v: f"{v:.1f}", " hours"),
        ("p12", here, then, "water", "water", str, ""))]
    changed = differences(before, after)
    assert {(r[0], r[1]) for r in rows} <= changed, "a row of the table did not change"
    rest = changed - {(r[0], r[1]) for r in rows}
    more, among = len(rest), len({id for id, _ in rest})

    y = typed(g, y, "go p12 coast")
    g.text(TEXT, y, "Ray shows p12.", color="thin")
    y = typed(g, y + ROW - 4, "state star.mass 0.6 sun")
    caret(g, TEXT + 9, y, opened)
    summary = f"star {number(star, 'class')} to {number(sun, 'class')}, p12 light {number(here, 'light'):.2f} to {number(then, 'light'):.2f}, water {number(then, 'water')}"
    g.text(TEXT + 28, y + 4, summary, color="ink" if opened else "thin")
    if not opened:
        g.text(TEXT + 28 + 6 * len(summary) + 18, y + 4, f"{more + len(rows) - 4} more", color="thin")
    top, y = y, y + ROW
    if opened:
        y = table(g, TEXT + 28, y, ("body", "value", "before", "after"), rows, (0, 60, 170, 290))
        caret(g, TEXT + 37, y + 4, False)
        g.text(TEXT + 56, y + 8, f"{more} more, of {among} bodies", color="thin")
        g.line(TEXT + 9, top + 12, TEXT + 9, y + 4, "faint")
        g.line(TEXT + 9, y + 4, TEXT + 24, y + 4, "faint")
        y += ROW + 6
    y = chosen(g, y, "system", "strip moved to p4")
    y = chosen(g, y, "light", "exposure camera, +1 stop")
    top, y = y, chosen(g, y, "light", "mapping vegetation, 3 bands", opened)
    if opened:
        y = table(g, TEXT + 54, y, ("shown as", "from, nm", "width, nm", "to, nm"), [(c, str(at), str(w), str(to)) for c, at, w, to in BANDS], (0, 90, 170, 250))
        g.text(TEXT + 54, y + 9, COMMAND, color="thin")
        x = TEXT + 54 + 6 * len(COMMAND) + 16
        g.text(x, y + 9, "copy")
        g.line(x, y + 14, x + 23, y + 14, "ink")
        g.line(SIGN, top + 12, SIGN, y + 5, "faint")
        g.line(SIGN, y + 5, TEXT + 48, y + 5, "faint")
        y += ROW + 6
    return y


def part(g, y, title, before, after, opened):
    g.text(LEFT, y, title, color="thin")
    top = y + 12
    y = history(g, top + 20, before, after, opened)
    end = y + 40
    g.path([(LEFT, top), (RIGHT, top), (RIGHT, end), (LEFT, end), (LEFT, top)], "faint")
    g.text(LEFT + 14, y + 18, ">", color="accent", big=2)
    g.text(TEXT, y + 18, "type a word, or help", color="faint", big=2)
    return end


if __name__ == "__main__":
    before, after = bodies(sys.argv[1])
    g = Figure(WIDE, 2000)
    g.text(LEFT, 40, "a quiet line, sketch", style="b", big=2)
    g.line(LEFT, 56, RIGHT, 56, "faint")
    y = part(g, 80, "closed", before, after, False)
    y = part(g, y + 32, "two entries open", before, after, True)
    g.text(LEFT, y + 24, "The bodies and their values are those of system 190. The mapping, its command and the exposure are made up.", color="thin")
    g.height = y + 40
    g.pixels().save(sys.argv[2])
