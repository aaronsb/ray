"""Fair weather clouds as soft puffs, each a Gaussian of water droplets.

Warm air rises in bubbles. Where it has cooled enough, droplets form, so all
clouds of a day share one flat base. A bubble widens as it climbs and rolls
over, and smaller bubbles bud from its sides and top, down to a few meters
(after Bouthors and Neyret, "Modeling Clouds Shape", 2004).

A few clouds are grown and then placed many times, turned and scaled.
"""
import numpy as np

def unit(v):
    return v / np.linalg.norm(v, axis=-1, keepdims=True)


def grow(seed, wide, tall):
    """One cloud over the origin, its base at height 0: places, radii, shapes."""
    rng = np.random.default_rng([seed, 31])
    at, radius = [], []
    # A few strong columns share a foot of many low ones.
    count = rng.integers(16, 24)
    for k in range(count):
        strong = k < 3 + count // 6
        # A column of bubbles, taller near the middle and leaning with the wind.
        r, around = wide * np.sqrt(rng.uniform()) * (.42 if strong else .74), rng.uniform(0, 2 * np.pi)
        foot = np.array([1.35 * r * np.cos(around), 0, .8 * r * np.sin(around)])
        top = tall * (rng.uniform(.6, 1.05) if strong else rng.uniform(.16, .42) * (1.15 - .7 * r / wide))
        size = min(wide * rng.uniform(.17, .27), .62 * top)
        y = .55 * size
        while y < top:
            now = size * (.85 + .45 * y / max(top, 1)) * np.sqrt(max(.12, 1 - (y / top) ** 3))
            at.append(foot + [y * .22 + rng.normal(0, .12 * now), y, rng.normal(0, .12 * now)])
            radius.append(now)
            y += .62 * now
    at, radius = np.array(at), np.array(radius)
    places, sizes = [at], [radius]
    everything, all_sizes = at, radius
    for level, buds in enumerate((13, 9, 7)):
        # Buds sit on the surface of their parent, more of them above than below.
        d = unit(rng.normal(0, 1, (len(at) * buds, 3)) + [0, .45, 0])
        parent = np.repeat(np.arange(len(at)), buds)
        child = at[parent] + d * (radius[parent] * rng.uniform(.75, 1.0, len(parent)))[:, None]
        small = radius[parent] * rng.uniform(.34, .56, len(parent))
        # Those deep inside another bubble would not show.
        inside = np.zeros(len(child), bool)
        for c, r in zip(everything, all_sizes):
            inside |= np.sum((child - c) ** 2, 1) < (.72 * r) ** 2
        keep = ~inside & (child[:, 1] > .25 * small) & (small > 9)
        at, radius = child[keep], small[keep]
        if not len(at):
            break
        places.append(at)
        sizes.append(radius)
        if level < 1:
            everything, all_sizes = np.concatenate([everything, at]), np.concatenate([all_sizes, radius])
    at, radius = np.concatenate(places), np.concatenate(sizes)
    # Puffs are a little flat, along the surface they roll over. None hangs
    # far below the base.
    normal = unit(at - np.array([0, .3 * tall, 0]) + 1e-6)
    s = .50 * radius
    cov = (s ** 2)[:, None, None] * (1.25 * np.eye(3) - .55 * normal[:, :, None] * normal[:, None, :])
    low = np.clip(at[:, 1] / (1.9 * s), .35, 1)
    squash = np.zeros_like(cov)
    squash[:, 0, 0] = squash[:, 2, 2] = 1
    squash[:, 1, 1] = low
    cov = squash @ cov @ squash
    # Droplets: about 40 m of dense cloud hide what lies behind.
    thick = .028 + .05 * np.exp(-radius / 40)
    mass = thick * (2 * np.pi) ** 1.5 * np.sqrt(np.linalg.det(cov))
    return at, cov, mass


def make(land, seed, count=170, base=1500., reach=42000.):
    """Clouds scattered over the land, each as rows of place, shape, the area
    that its droplets would hide, and 0 for a cloud."""
    rng = np.random.default_rng([seed, 37])
    kinds = [grow(10 * seed + k, w, t) for k, (w, t) in enumerate(((420, 260), (600, 420), (520, 640), (900, 620), (760, 900), (1150, 1050)))]
    out = []
    while len(out) < count:
        x, z = rng.uniform(-reach, reach, 2)
        # They gather over some regions, and leave the valley its sun.
        if np.hypot(x, z) > reach or land.band(8192., np.array([x]), np.array([z]), 41)[0] + .8 * rng.normal() < .7 or np.hypot(x, z) < 1900:
            continue
        at, cov, mass = kinds[rng.choice(6, p=(.24, .24, .16, .16, .12, .08))]
        scale, turn = rng.uniform(.8, 1.35), rng.uniform(-.5, .5) + np.pi * rng.integers(2)
        m = scale * np.array([[np.cos(turn), 0, np.sin(turn)], [0, 1, 0], [-np.sin(turn), 0, np.cos(turn)]])
        p, c = at @ m.T + [x, base - float(land.drop(x, z)), z], m @ cov @ m.T
        out.append(np.column_stack([p, c[:, 0, 0], c[:, 0, 1], c[:, 0, 2], c[:, 1, 1], c[:, 1, 2], c[:, 2, 2], mass * scale ** 2, 0 * mass]))
    return out


if __name__ == "__main__":
    for k, (w, t) in enumerate(((420, 260), (600, 420), (1150, 1050))):
        at, cov, mass = grow(10 + k, w, t)
        print(len(at), "puffs, wide", np.ptp(at[:, 0]).round(), "high", at[:, 1].max().round())
