"""Distant forest as Gaussians: a few for a tree, then one for a whole stand.

Real trees thin out from 600 to 1,500 m. Trees of three Gaussians take their
places, and beyond 3 km each Gaussian is a stand of trees, as wide as a fixed
angle seen from the valley.
"""
import numpy as np

import terrain

# Mean colors of crowns: how the leaves of each kind look from afar.
COLORS = ((.050, .098, .045), (.064, .112, .046), (.042, .080, .040), (.078, .110, .042), (.36, .24, .045), (.27, .27, .060))
FIR, GREEN, DARK, PALE, GOLD, YELLOW = range(6)
ANGLE = 1 / 210  # width of a stand against its distance


def grid(inner, outer, cell, rng):
    """One place in each cell of a square grid between two distances."""
    n = int(np.ceil(outer / cell))
    i, j = np.meshgrid(np.arange(-n, n), np.arange(-n, n), indexing="ij")
    x = (i.ravel() + rng.uniform(.08, .92, i.size)) * cell
    z = (j.ravel() + rng.uniform(.08, .92, i.size)) * cell
    r = np.hypot(x, z)
    keep = (r >= inner) & (r < outer)
    return x[keep], z[keep]


def tint(land, x, z, rng):
    """Which color grows where, in patches with some mixing."""
    a, b = land.band(1024., x, z, 12), land.band(256., x, z, 51)
    t = a + .7 * b + rng.normal(0, .5, len(x))
    kind = np.full(len(x), FIR)
    kind[t > .8] = GREEN
    kind[t < -.8] = DARK
    kind[t > 1.7] = PALE
    kind[a + b + rng.normal(0, .5, len(x)) < -1.9] = GOLD
    kind[(kind == GOLD) & (rng.uniform(size=len(x)) < .4)] = YELLOW
    return kind


def make(land, forested, thinning, seed):
    """Gaussians as rows of place, shape, leaf area and color, in groups.

    forested(x, z) tells where forest grows, from 0 to 1. thinning(r) is the
    share of real trees left at a distance.
    """
    rng = np.random.default_rng([seed, 43])
    rows = []

    def add(x, z, up, wide, tall, area, kind):
        y = land.height(x, z)[0] - land.drop(x, z) + up
        zero = np.zeros(len(x))
        rows.append(np.column_stack([x, y, z, wide ** 2, zero, zero, tall ** 2, zero, wide ** 2, area, kind + 1]))

    # Single trees: a narrow top on a wider middle and foot.
    x, z = grid(600, 3000, 8.5, rng)
    keep = rng.uniform(size=len(x)) < forested(x, z) * (1 - thinning(np.hypot(x, z)))
    x, z = x[keep], z[keep]
    kind = tint(land, x, z, rng)
    high = np.clip(rng.normal(27, 6, len(x)) + 6 * land.band(256., x, z, 52), 9, 46) * np.where(kind >= GOLD, .7, 1)
    crown = high * rng.uniform(.125, .165, len(x)) * np.where(kind >= GOLD, 1.7, 1)
    for up, wide, tall, share in ((.84, .30, .085, .16), (.60, .58, .115, .40), (.36, .72, .105, .44)):
        add(x, z, up * high, wide * crown, tall * high, share * 5.5 * np.pi * crown ** 2, kind)

    # Stands, in rings where all are of one size.
    r = 3000.
    while r < 62000:
        far = r * 1.19
        cell = r * ANGLE
        x, z = grid(r, far, cell, rng)
        share = forested(x, z)
        keep = rng.uniform(size=len(x)) < .15 + .85 * share
        keep &= share > .25
        x, z, share = x[keep], z[keep], share[keep]
        kind = tint(land, x, z, rng)
        # Stands of several trees differ less in height than single trees.
        high = 25 + rng.normal(0, 5.5 / np.sqrt(max(1, cell / 12)), len(x)) + 4 * land.band(1024., x, z, 52)
        add(x, z, .52 * high, np.full(len(x), .46 * cell), .24 * high, 3.6 * share * cell ** 2, kind)
        r = far
    rows = np.concatenate(rows)
    # Groups of neighbors, so that those out of view cost nothing.
    r, turn = np.hypot(rows[:, 0], rows[:, 2]), np.arctan2(rows[:, 2], rows[:, 0])
    ring = np.floor(np.log(r / 500) / np.log(1.32)).astype(int)
    slices = np.where(r < 3000, 48, 40)
    group = ring * 64 + np.floor((turn / (2 * np.pi) + .5) * slices * .9999).astype(int)
    order = np.argsort(group, kind="stable")
    rows, group = rows[order], group[order]
    return np.split(rows, np.nonzero(np.diff(group))[0] + 1)
