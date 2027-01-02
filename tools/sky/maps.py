#!/usr/bin/env python3
"""Draws the kinds of clouds as weather maps, without a graphics card.

    python3 tools/sky/maps.py folder

Reads archived ADR-025 dumps made with Ray 44d34851 or earlier. The
current renderer consumes exported fields. The command
writes planet.png, one map of the region around the start, one for each kind of
weather, and slices through a warm and a cold front. Needs NumPy, SciPy and
Matplotlib.
"""
import sys
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from matplotlib.patches import Patch, Polygon
from scipy import ndimage

NAMES = ["cirrus", "cirrocumulus", "cirrostratus", "altocumulus", "altostratus", "nimbostratus",
         "stratocumulus", "stratus", "cumulus", "cumulonimbus"]
SHORT = ["Ci", "Cc", "Cs", "Ac", "As", "Ns", "Sc", "St", "Cu", "Cb"]
# The kinds of one sheet can be told apart by color-blind readers too. Between
# sheets some are close, so the maps also carry the short names.
COLORS = ["#f47230", "#6a4ce2", "#00b894", "#f2a600", "#257de0", "#a01f5c",
          "#008a17", "#3a62b8", "#ee7fac", "#191919"]
RGB = np.array([[int(c[i:i + 2], 16) / 255 for i in (1, 3, 5)] for c in COLORS])
STATES = ["high", "trades", "tropics", "polar", "warm front", "warm sector", "cold front", "showers", "low", "storm"]
SHEETS = ["Upper sheet", "Middle sheet", "Lower sheet and towers"]
INK, SOFT, PAPER = "#191919", "#666666", "#f7f7f4"
# Thin kinds first, so that those that hide the most end on top.
ORDER = [0, 1, 2, 8, 6, 7, 3, 4, 5, 9]
plt.rcParams.update({"font.size": 11, "text.color": INK, "axes.edgecolor": SOFT, "axes.labelcolor": SOFT,
                     "xtick.color": SOFT, "ytick.color": SOFT, "font.family": "sans-serif"})


def load(path, *shape):
    d = np.fromfile(path, "f4").reshape(*shape, 20)
    return d[..., :4], d[..., 4:].reshape(*shape, 4, 4)


def picture(layers, kinds):
    """Kinds over each other on paper, each as dense as it covers."""
    out = np.ones(layers.shape[:2] + (3,)) * np.array([int(PAPER[i:i + 2], 16) / 255 for i in (1, 3, 5)])
    for g in ORDER:
        if g not in kinds:
            continue
        cover = np.where(layers[..., 0] == g, layers[..., 1], 0).max(-1)[..., None]
        out = out * (1 - cover) + RGB[g] * cover
    return out


def fronts(ax, state, xs, ys, gap, size, where=None):
    """Lines where cold meets warm air: half disks on the side to which warm air
    moves, teeth on the side to which cold air moves."""
    front = ndimage.gaussian_filter(state[..., 1], 1.5)
    if where is not None:
        front = np.where(where, front, np.nan)
    lines = ax.contour(xs, ys, front, [0], colors=INK, linewidths=1.6)
    gy, gx = np.gradient(ndimage.gaussian_filter(state[..., 1], 3), ys, xs)
    for path in lines.allsegs[0]:
        step = np.hypot(*np.diff(path, axis=0).T)
        along = np.concatenate([[0], np.cumsum(step)])
        if along[-1] < gap:
            continue
        for a in np.arange(gap / 2, along[-1], gap):
            x, y = np.interp(a, along, path[:, 0]), np.interp(a, along, path[:, 1])
            j, i = np.abs(ys - y).argmin(), np.abs(xs - x).argmin()
            warm, into = state[j, i, 2], np.array([gx[j, i], gy[j, i]])
            if abs(warm) < .25 or not np.isfinite(into).all() or not into.any():
                continue
            into = into / np.hypot(*into) * (1 if warm > 0 else -1)
            side = np.array([-into[1], into[0]])
            if warm > 0:
                t = np.linspace(0, np.pi, 12)
                shape = [np.array([x, y]) + size * .55 * (np.cos(q) * side + np.sin(q) * into) for q in t]
            else:
                shape = [np.array([x, y]) + size * v for v in (.55 * side, 1.0 * into, -.55 * side)]
            ax.add_patch(Polygon(shape, closed=True, facecolor=INK, edgecolor=PAPER, linewidth=.5, zorder=5))


def centers(ax, state, xs, ys, wide):
    pressure = ndimage.gaussian_filter(state[..., 3], 2)
    ax.contour(xs, ys, pressure, np.arange(-.9, 1, .2), colors=SOFT, linewidths=.6, alpha=.7, linestyles="solid")
    for sign, name in ((1, "H"), (-1, "L")):
        p = sign * pressure
        for j, i in zip(*np.nonzero((p == ndimage.maximum_filter(p, wide)) & (p > .45))):
            if 4 < i < p.shape[1] - 4 and 4 < j < p.shape[0] - 4:
                ax.text(xs[i], ys[j], name, fontsize=17, weight="bold", ha="center", va="center", zorder=7,
                        bbox=dict(boxstyle="circle,pad=.15", fc=PAPER, ec=INK, lw=1))


def names(ax, layers, kinds, xs, ys, least):
    """The short name of a kind on its largest patches."""
    main = np.full(layers.shape[:2], -1)
    for g in ORDER:
        if g in kinds:
            main = np.where((np.where(layers[..., 0] == g, ndimage.uniform_filter(layers[..., 1], (9, 9, 1)), 0)).max(-1) > .4, g, main)
    for g in kinds:
        inside = ndimage.distance_transform_edt(np.pad(main == g, 1))[1:-1, 1:-1]
        for _ in range(3):
            j, i = np.unravel_index(inside.argmax(), inside.shape)
            if inside[j, i] < least:
                break
            ax.text(xs[i], ys[j], SHORT[g], fontsize=10, ha="center", va="center", zorder=6,
                    bbox=dict(boxstyle="round,pad=.2", fc="white", ec="none", alpha=.85))
            r = inside.shape[0] // 4
            inside[max(0, j - r):j + r, max(0, i - r):i + r] = 0


def key(ax, kinds, **more):
    ax.legend(handles=[Patch(color=COLORS[g], label=f"{SHORT[g]}  {NAMES[g]}") for g in kinds], frameon=False, **more)


def planet(folder):
    state, layers = load(folder / "planet.bin", 720, 1440)
    xs, ys = (np.arange(1440) + .5) / 4 - 180, 90 - (np.arange(720) + .5) / 4
    fig, axes = plt.subplots(4, 1, figsize=(16, 34), constrained_layout=True)
    band = np.broadcast_to((np.abs(ys) > 25)[:, None], state.shape[:2])
    for ax, title, kinds in zip(axes, ["All kinds, those that hide the most on top"] + SHEETS, [range(10), range(3), range(3, 6), range(6, 10)]):
        ax.imshow(picture(layers, kinds), extent=[-180, 180, -90, 90], aspect="auto", interpolation="nearest")
        fronts(ax, state, xs, ys, 9, 2.4, band)
        if len(kinds) == 10:
            centers(ax, state, xs, ys, 41)
        ax.set_title(title, loc="left", fontsize=14, weight="bold")
        ax.set_xticks(range(-180, 181, 30)), ax.set_yticks(range(-90, 91, 15))
        ax.set_ylabel("latitude, degrees")
        key(ax, kinds, loc="upper left", bbox_to_anchor=(0, -.03), ncol=len(kinds) if len(kinds) < 10 else 5)
    fig.savefig(folder / "planet.png", dpi=80, facecolor="white")
    plt.close(fig)


def region(folder, name, title, km):
    state, layers = load(folder / f"{name}.bin", 600, 600)
    xs = ((np.arange(600) + .5) / 300 - 1) * km
    ys = -xs
    listed = folder / f"{name}-storms.csv"
    storms = np.array([[float(v) for v in line.split(";")] for line in listed.read_text().split("\n") if line]) if listed.exists() else np.empty(0)
    fig, axes = plt.subplots(2, 2, figsize=(17, 18.6))
    fig.subplots_adjust(left=.05, right=.99, top=.95, bottom=.06, wspace=.1, hspace=.17)
    for ax, sheet, kinds in zip(axes.flat, ["All kinds, those that hide the most on top"] + SHEETS, [range(10), range(3), range(3, 6), range(6, 10)]):
        # Storms stand on their own, so their share of the sky is left out.
        ax.imshow(picture(layers, [g for g in kinds if g != 9 or not storms.size]), extent=[-km, km, -km, km], interpolation="nearest")
        fronts(ax, state, xs, ys, km * .11, km * .028)
        if len(kinds) == 10:
            centers(ax, state, xs, ys, 151)
        names(ax, layers, kinds, xs, ys, 9)
        if len(kinds) != 3 and storms.size:
            # Young storms are small rings, old ones wide and filled.
            ax.scatter(storms[:, 0], storms[:, 1], 5 + 22 * storms[:, 2], c=[(.1, .1, .1, a) for a in storms[:, 2]], edgecolors=INK, linewidths=.7, zorder=6)
            ax.plot([], [], "o", color=INK, label="thunderstorm")
        ax.plot(0, 0, "+", color=INK, ms=14, mew=2, zorder=8)
        ax.set_xlim(-km, km), ax.set_ylim(-km, km)
        ax.set_title(sheet, loc="left", weight="bold")
        ax.set_xlabel("km to the east"), ax.set_ylabel("km to the north")
        key(ax, kinds, loc="upper left", bbox_to_anchor=(0, -.06), ncol=5 if len(kinds) == 10 else len(kinds), fontsize=10, columnspacing=1.2, handlelength=1.4)
    fig.suptitle(title, fontsize=17, weight="bold", x=.03, y=.985, ha="left")
    fig.savefig(folder / f"{name}.png", dpi=75, facecolor="white")
    plt.close(fig)


def slices(folder):
    fig, axes = plt.subplots(2, 1, figsize=(17, 13), constrained_layout=True)
    for ax, name, title in zip(axes, ["warm-front", "cold-front"], ["Through a warm front, which moves to the right", "Through a cold front, which moves to the left"]):
        state, layers = load(folder / f"slice-{name}.bin", 1600)
        x = (np.arange(1600) + .5) * 1.25 - 500
        ax.axhspan(0, 18, color=PAPER, zorder=0)
        for s in range(4):
            for g in range(10):
                on = layers[:, s, 0] == g
                if on.any():
                    ax.bar(x[on], (layers[on, s, 3] - layers[on, s, 2]) / 1000, 1.25, layers[on, s, 2] / 1000, color=np.c_[np.tile(RGB[g], (on.sum(), 1)), layers[on, s, 1]], linewidth=0)
        for g in range(10):
            seen = ndimage.uniform_filter1d(np.where(layers[..., 0] == g, layers[..., 1], 0).max(-1), 41)
            if seen.max() > .3:
                i = seen.argmax()
                s = np.where(layers[i, :, 0] == g, layers[i, :, 1], 0).argmax()
                ax.annotate(SHORT[g], (x[i], layers[i, s, 3] / 1000), (0, 7), textcoords="offset points", ha="center", weight="bold", bbox=dict(boxstyle="round,pad=.15", fc="white", ec="none", alpha=.9))
        if name == "warm-front":
            ax.plot([0, 1300], [0, 1300 / 150], color=INK, lw=1.6)
            ax.annotate("top of the cold air, 1 in 150", (1020, 1020 / 150), (12, -16), textcoords="offset points", color=SOFT)
        ax.axvline(0, color=INK, lw=1.6, ls=(0, (4, 3)))
        ax.annotate("front", (0, 16.8), (6, 0), textcoords="offset points", color=SOFT)
        ax.text(-490, 16.8, "warm air", color=SOFT), ax.text(1490, 16.8, "cold air", color=SOFT, ha="right")
        ax.set_xlim(-500, 1500), ax.set_ylim(0, 18)
        ax.set_title(title, loc="left", weight="bold")
        ax.set_xlabel("km from the front"), ax.set_ylabel("height, km")
        key(ax, range(10), loc="upper left", bbox_to_anchor=(0, -.1), ncol=5)
    fig.savefig(folder / "slices.png", dpi=80, facecolor="white")
    plt.close(fig)


def zones(folder):
    rows = [line.split(";") for line in (folder / "zones.csv").read_text().split("\n")[1:] if line]
    kinds = list(dict.fromkeys(r[0] for r in rows))
    fig, axes = plt.subplots(2, 3, figsize=(16, 8.5), constrained_layout=True)
    for ax, kind in zip(axes.flat, kinds):
        lat, here, ships = np.array([[float(v) for v in r[1:]] for r in rows if r[0] == kind]).T
        ax.plot(lat, here, color="#257de0", lw=2, marker="o", ms=6, label="Ray, seed 1")
        ax.plot(lat, ships, color="#f47230", lw=2, marker="s", ms=6, label="Ships, over the ocean, autumn (Warren and others 1988, fig. 11 d)")
        ax.set_title(kind, loc="left", weight="bold"), ax.set_ylim(0), ax.set_xlim(-65, 80)
        ax.grid(axis="y", color="#e4e4e0", lw=.8), ax.set_axisbelow(True)
        ax.spines[["top", "right"]].set_visible(False)
        ax.set_xlabel("latitude, degrees"), ax.set_ylabel("share of the sky, %")
    fig.legend(*axes[0, 0].get_legend_handles_labels(), loc="outside lower left", ncol=2, frameon=False)
    fig.savefig(folder / "zones.png", dpi=80, facecolor="white")
    plt.close(fig)


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    planet(folder), slices(folder), zones(folder)
    region(folder, "start", "2,000 km around the start", 2000), region(folder, "start-near", "100 km around the start", 100)
    for line in (folder / "places.csv").read_text().split("\n"):
        if line:
            name, lat, lon = line.split(";")
            region(folder, name, f"{name.replace('-', ' ').capitalize()}, at {lat} degrees north, {lon} east", 1200 if name == "storm" else 1500)
