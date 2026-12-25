"""A sketch of the pane for light: which part of a star's light becomes which color on the screen.

    python3 spectrum.py FOLDER

Above lies the spectrum that a screen can show, below the light that arrives, and pins join the two. The numbers of
light are worked out: Planck's curve, and the air from a published table in air.csv. The settings are made up.
"""
import io
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

import painters
from painters import Figure, ring
from scope import hatch

LEFT, X0, X1 = 24, 264, 1250
SCREEN, LIGHT = (400, 700), (300, 2500)  # nm
NAMES = ("human eye", "near infrared", "vegetation", "titan", "hydrogen alpha")
GAPS = ((310, "ozone"), (760, "oxygen"), (940, "water"), (1130, "water"), (1400, "water"), (1900, "water"))
SHOWN = (465, 549, 610)  # what the three lights of a screen look like, blue, green and red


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
    rgb = np.array([[3.2406, -1.5372, -.4986], [-.9689, 1.8758, .0415], [.0557, -.2040, 1.0570]]) @ [x, y, z]
    rgb = np.maximum(0, rgb)
    rgb /= rgb.max(0)
    rgb *= .25 + .75 * np.clip(np.minimum((real - 390) / 45, (715 - real) / 60), 0, 1)  # the eye fades at both ends
    return (255 * rgb.T ** (1 / 2.2)).round().astype(int)


def paint(g, x, y, pixels):
    """Pixels with an alpha, at this place of the figure."""
    data = io.BytesIO()
    Image.fromarray(np.asarray(pixels, np.uint8)).save(data, "PNG")
    g.steps.append(("image", round(x), round(y), pixels.shape[1], pixels.shape[0], data.getvalue()))


def on(nm, span):
    return X0 + (nm - span[0]) / (span[1] - span[0]) * (X1 - X0)


class Pin:
    """From a wavelength, with a width and a falloff on both sides, to a wavelength of the screen."""

    def __init__(self, at, to, width=0, falloff=0):
        self.at, self.to, self.width, self.falloff = at, to, width, falloff
        self.name = f"pin {to}"
        painters.DARK[self.name] = painters.LIGHT[self.name] = "#%02x%02x%02x" % tuple(np.maximum(70, color(to)[0]))  # a thin line of pure blue is hard to see

    def takes(self, nm):
        return np.clip((self.width / 2 + self.falloff - abs(nm - self.at)) / max(self.falloff, 1e-6), 0, 1)


def choices(g, x, y, names, chosen, gap=24):
    for name in names:
        wide = 6 * len(name) - 1
        g.text(x, y, name, color="ink" if name == chosen else "thin")
        if name == chosen:
            g.line(x, y + 5, x + wide, y + 5, "accent")
        x += wide + gap


def figure(mapping, pins, star, kelvin, radius, exposure, sensitivity, note):
    """pins: a range takes two, bands one each."""
    is_range = pins[0].width == 0
    g = Figure(1280, 712)
    g.text(LEFT, 40, "light", style="b", big=2)
    choices(g, X0, 40, NAMES, mapping)
    g.line(LEFT, 56, 1256, 56, "faint")

    # The star
    middle, top = 140, 178
    g.path(ring(middle, top, radius), "star", fill="star tint")
    hatch(g, middle, top, radius, "star")
    for i in range(24):
        turn = 2 * math.pi * i / 24
        g.line(*(middle + (radius + r) * math.cos(turn) for r in (3,)), top + (radius + 3) * math.sin(turn), middle + (radius + 8) * math.cos(turn), top + (radius + 8) * math.sin(turn), "star")
    for i, line in enumerate((star, f"{kelvin:,} K", f"brightest at {2897772 / kelvin:,.0f} nm")):
        g.text(middle, 262 + 16 * i, line, "middle", "thin" if i == 2 else "ink")

    # The spectrum of the screen
    g.text(X0, 75, "on the screen, nm", color="thin")
    for nm in range(400, 701, 50):
        x = round(on(nm, SCREEN))
        g.text(x, 98, str(nm), "middle", "thin")
        g.line(x, 104, x, 108)
    g.line(X0, 108, X1, 108)
    strip = np.dstack([np.broadcast_to(color(np.linspace(*SCREEN, X1 - X0 + 1)), (24, X1 - X0 + 1, 3)), np.full((24, X1 - X0 + 1), 255)])
    paint(g, X0, 112, strip)

    # The light that arrives
    high, base = 306, 446
    nm = np.linspace(*LIGHT, X1 - X0 + 1)
    table = np.loadtxt(Path(__file__).with_name("air.csv"), delimiter=",", skiprows=3)
    sent = planck(nm, kelvin) / planck(2897772 / kelvin, kelvin)
    here = sent * np.interp(nm, *table.T)
    fill = np.zeros((base - high, len(nm), 4), int)
    seen = (nm >= 400) & (nm <= 700)
    paints = np.where(seen[:, None], color(np.clip(nm, 400, 700)) * .8, [92, 100, 112])
    up = np.arange(base - high)[::-1, None] < here * (base - high - 4)
    fill[..., :3], fill[..., 3] = paints, 255 * up

    # What the pins take, and how it goes up to the screen
    top_end, bottom, box = 160, 250, 282  # the slanted lines lie between the first two, and what a pin takes stands on the third
    ends = [(on(p.to, SCREEN), on(p.at, LIGHT)) for p in pins]
    if is_range:
        (a, c), (b, d) = ends
        share = np.linspace(0, 1, 400)
        ramp = color(pins[0].to + share * (pins[1].to - pins[0].to))
        rows = np.arange(136, high)
        band = np.zeros((len(rows), X1 - X0 + 1, 4), int)
        for i, y in enumerate(rows):
            s = min(1, max(0, (y - top_end) / (bottom - top_end)))
            l, r = a + s * (c - a), b + s * (d - b)
            x = np.arange(math.ceil(l), math.floor(r) + 1)
            band[i, x - X0, :3] = ramp[np.clip((x - l) / (r - l) * 399, 0, 399).astype(int)]
            band[i, x - X0, 3] = 255 if box - 16 <= y < box else 62
        paint(g, X0, 136, band)
        inside = (nm >= pins[0].at) & (nm <= pins[1].at)
        fill[..., :3] = np.where(inside[None, :, None], np.minimum(255, fill[..., :3] * 1.6), fill[..., :3])
    paint(g, X0, high, fill)
    g.path([(X0 + i, base - 4 - v * (base - high - 4)) for i, v in enumerate(sent)], "star")
    for p, (a, b) in zip(pins, ends):
        a, b = round(a), round(b)
        ink = "ink" if is_range else p.name
        g.line(a, 104, a, top_end, "ink")
        g.line(a, top_end, b, bottom, ink)
        g.line(b, bottom, b, base, "ink")
        if not is_range:
            half, soft = (v * (X1 - X0) / (LIGHT[1] - LIGHT[0]) for v in (p.width / 2, p.falloff))
            g.path([(b - half - soft, box), (b - half, box - 16), (b + half, box - 16), (b + half + soft, box), (b - half - soft, box)], p.name, fill=p.name)
            g.line(b, box - 16, b, box, "page")
    g.line(X0, base, X1, base)
    for v in range(500, 2501, 500):
        x = round(on(v, LIGHT))
        g.line(x, base, x, base + 4)
        g.text(x, base + 17, f"{v:,}", "middle", "thin")
    g.text(X0, base + 17, "300", "middle", "thin")
    for v, name in GAPS:
        x = round(on(v, LIGHT))
        g.line(x, base + 24, x, base + 29, "thin")
        g.text(x, base + 40, name, "middle", "thin")
    g.text(LEFT, base + 17, "light, nm", color="thin")
    g.text(LEFT, base + 40, "taken out by", color="thin")
    # Words for the two curves, at the right where they are low
    x = 950
    g.line(x, 322, x + 20, 322, "star")
    g.text(x + 28, 325, "what the star sends")
    block = np.zeros((9, 21, 4), int)
    block[..., :3], block[..., 3] = [92, 100, 112], 255
    paint(g, x, 334, block)
    g.text(x + 28, 342, "what arrives through the air")
    block = np.zeros((9, 21, 4), int)
    block[..., :3], block[..., 3] = color(np.linspace(400, 700, 21)) * .8, 255
    paint(g, x, 351, block)
    g.text(x + 28, 359, "the part that an eye sees")

    # The controls
    g.text(LEFT, 330, "exposure", color="thin")
    choices(g, LEFT, 347, ("eye", "camera", "fixed"), exposure, 18)
    g.text(LEFT, 378, "sensitivity, stops", color="thin")
    a, b = LEFT, LEFT + 160
    g.line(a, 398, b, 398)
    for k in range(-4, 5):
        x = a + (k + 4) * 20
        g.line(x, 394 if k % 4 == 0 else 396, x, 398)
        if k % 4 == 0:
            g.text(x + (4 if k == -4 else 0), 413, f"{k:+d}" if k else "0", "middle", "thin")
    g.mark("square", a + (sensitivity + 4) * 20, 390, "accent")

    # The table
    whole = here.sum()
    parts = [100 * (p.takes(nm) * here).sum() / whole for p in pins]
    both = 100 * here[(nm >= pins[0].at) & (nm <= pins[-1].at)].sum() / whole if is_range else sum(parts)
    y = 502
    places = [X0 + 40 + 190 * i for i in range(len(pins) + 2)]
    g.line(LEFT, y, 1256, y)
    heads = (["blue end", "red end", "the range"] if is_range else ["red", "green", "blue", "together"]) + ["by eye"]
    taken = [p.name for p in pins] + [None, None]
    lines = [("from, nm", [f"{p.at:,}" for p in pins] + (["700-1,000"] if is_range else ["-"]) + ["400-700"]),
             ("width, nm", ["-" if is_range else str(p.width) for p in pins] + [str(pins[1].at - pins[0].at) if is_range else "-", "300"]),
             ("falloff, nm", ["-" if is_range else str(p.falloff) for p in pins] + ["-", "-"]),
             ("to, nm", [str(p.to) for p in pins] + ([f"{pins[0].to}-{pins[1].to}"] if is_range else ["-"]) + ["400-700"]),
             ("share of the light", (["-", "-"] if is_range else [f"={v:.1f} %" for v in parts]) + [f"={both:.1f} %", f"={100 * here[seen].sum() / whole:.1f} %"])]
    for x, name, swatch in zip(places, heads, taken):
        g.text(x, y + 14, name, "middle")
        if swatch:
            left = round(x - 3 * len(name)) - 14
            g.path([(left, y + 7), (left + 7, y + 7), (left + 7, y + 13), (left, y + 13), (left, y + 7)], swatch, fill=swatch)
    for i, (name, values) in enumerate(lines):
        g.text(LEFT, y + 31 + 17 * i, name, color="thin")
        for x, value in zip(places, values):
            g.text(x, y + 31 + 17 * i, value, "middle")
    y += 31 + 17 * len(lines) - 8
    g.line(LEFT, y, 1256, y)
    g.text(LEFT, y + 20, "price", color="thin")
    g.text(X0, y + 20, "3 bands, as today" + note[0])
    y += 44
    for line in note[1:] + (f"no sign: given   = follows from the others   Both curves show power for each nm, against the peak of the star. The share counts what arrives from 300 to 2,500 nm.",
                            "The air is that of Earth, the sun 42 degrees up, from the table ASTM G173-03. The colors of the spectrum are the nearest that a screen can show.",):
        g.text(LEFT, y, line, color="thin")
        y += 18
    g.height = y + 4
    return g


def near_infrared():
    pins = [Pin(700, 450), Pin(1000, 640)]
    at = [700 + (v - 450) / 190 * 300 for v in reversed(SHOWN)]
    return figure("near infrared", pins, "star of system 190", 5747, 62, "eye", 0,
                  (f": {at[0]:.0f} nm for red, {at[1]:.0f} for green, {at[2]:.0f} for blue",
                   "The long end stays red: 1,000 nm becomes 640, and 700 nm becomes 450. So the order is that of the rainbow, and the lines do not cross."))


def vegetation():
    pins = [Pin(850, 610, 100, 20), Pin(660, 549, 40, 10), Pin(560, 465, 40, 10)]
    return figure("vegetation", pins, "a red dwarf", 3300, 36, "camera", 1,
                  ("", "Leaves send back far more light beyond 700 nm than below, so plants turn red."))


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    folder.mkdir(parents=True, exist_ok=True)
    for name, make in (("near-infrared", near_infrared), ("vegetation", vegetation)):
        make().pixels().save(folder / f"spectrum-{name}-dark.png")
