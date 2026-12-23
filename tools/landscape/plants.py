"""Grow the plants of a western North American forest as triangle meshes.

The trunk's diameter gives a tree its size:

- Crown width follows Bechtold, "Largest-Crown-Width Prediction Models for
  53 Species in the Western United States", 2004, equation 3.
- Height follows a curve that levels off at what the species reaches.
- Foliage covers a measured area of leaf for each area of ground below it.

Branches then grow level by level inside that crown. A branch is as thick as
the twigs it carries need, a twig that gets too little light dies, and some of
the limbs that died below the crown stay on the trunk. The same species, diameter and seed give the same plant.

Units are meters. A piece of foliage is a real leaf for broadleaf trees and a
flat spray of needles for conifers.
"""
from dataclasses import dataclass, field

import numpy as np

GOLDEN = np.radians(137.5)
UP = np.array([0., 1., 0.])
INCH, FOOT = .0254, .3048

# Length of a limb at height t of the crown, 0 at its foot and 1 at its top.
CROWNS = {
    "spire": lambda t: .05 + .95 * (1 - t) ** .85,
    "cone": lambda t: min(1, .62 + 1.6 * t) * (.04 + .96 * (1 - t) ** .75),
    "round": lambda t: max(.12, np.sin(np.pi * (.17 + .76 * t))) ** .7,
    "dome": lambda t: max(.2, np.sin(np.pi * (.27 + .62 * t))),
}


@dataclass
class Species:
    stems: tuple      # diameters in centimeters, one model each
    tallest: float    # where the height curve levels off
    slender: float    # how fast it gets there, per meter of diameter
    width: tuple      # Bechtold's b0, b1, b2, in feet and inches
    bare: tuple       # trunk without limbs, thinnest and thickest model
    crown: str
    limbs: float      # per meter of crown
    tilt: tuple       # degrees between limb and trunk, foot and top of crown
    counts: tuple     # branches on a limb, twigs on a branch
    lift: tuple       # turn toward the sky of limbs, branches and twigs
    flat: float       # 1 for branches that spread like a hand, 0 for a brush
    cover: float      # leaf area over the ground below the crown
    leaf: tuple       # length and width
    bark: tuple
    greens: tuple
    whorl: int = 0    # limbs in a ring, 0 for a spiral
    wander: float = .16
    tuft: float = 0   # 1 to carry leaves only at the ends of twigs
    ratio: tuple = (.42, .5)
    keeps: float = .7 # dead limbs left on the trunk below the crown


SPECIES = {
    "douglas-fir": Species((22, 48, 75, 110), 62, 1.55, (5.7753, 1.0639, -.0109), (.12, .48), "cone", 5.5, (104, 48),
                           (16, 8), (.30, -.10, -.25), .85, 6.5, (.21, .085), (.21, .15, .11),
                           ((.10, .20, .08), (.07, .16, .07), (.06, .14, .065), (.065, .14, .06)), whorl=5),
    "hemlock": Species((18, 40, 65), 50, 1.9, (5.0036, 1.1808, -.0107), (.08, .35), "cone", 5.8, (98, 55), (16, 8),
                       (-.28, -.25, -.3), 1, 7, (.17, .085), (.20, .15, .12),
                       ((.11, .22, .08), (.08, .18, .075), (.075, .17, .07))),
    "redcedar": Species((25, 60, 100), 48, 1.35, (8.1993, 1.1134, -.0165), (.04, .22), "cone", 5.2, (92, 45), (15, 8),
                        (-.15, -.8, -1.4), .9, 6.5, (.24, .10), (.30, .19, .13),
                        ((.13, .23, .07), (.11, .20, .065), (.10, .18, .06)), keeps=.4),
    "ponderosa": Species((25, 55, 90), 46, 1.45, (2.3089, 1.1388, -.0089), (.25, .48), "round", 4.6, (92, 50), (12, 6),
                         (.45, .4, .5), .3, 3.2, (.22, .06), (.42, .24, .13),
                         ((.14, .22, .08), (.12, .19, .075), (.11, .18, .07)), whorl=4, wander=.24, tuft=.75, keeps=.3),
    "lodgepole": Species((14, 24, 34), 28, 4.0, (-1.1994, 1.5154, -.0232), (.35, .55), "round", 8, (84, 45), (9, 5),
                         (.35, .3, .3), .4, 3.0, (.13, .05), (.30, .23, .17),
                         ((.13, .20, .06), (.12, .19, .06), (.11, .17, .055)), whorl=4, wander=.2, tuft=.45, keeps=.9),
    "subalpine-fir": Species((12, 26, 42), 32, 2.7, (3.9629, .6469, 0), (.01, .08), "spire", 11, (100, 62), (10, 5),
                             (.05, -.05, 0), .8, 6, (.14, .07), (.33, .32, .29),
                             ((.08, .17, .10), (.065, .145, .085), (.055, .125, .075)), whorl=5, wander=.08),
    "maple": Species((20, 45, 70), 27, 3.2, (10.0915, 1.1139, 0), (.18, .28), "dome", 1.7, (68, 25), (12, 9),
                     (.35, .15, -.1), 0, 4.5, (.21, .19), (.27, .23, .17),
                     ((.22, .32, .07), (.40, .36, .07), (.56, .30, .05)), wander=.3, ratio=(.55, .5), keeps=.15),
    "aspen": Species((10, 20, 32), 25, 5.0, (2.5515, 1.2029, 0), (.35, .55), "round", 5.5, (58, 32), (10, 7),
                     (.25, .1, -.1), 0, 2.8, (.056, .052), (.62, .63, .54),
                     ((.34, .40, .10), (.60, .48, .07), (.64, .43, .05)), wander=.22, keeps=.2),
}
# Dead trees, and what grows below the living ones: how many models of each.
OTHERS = {"snag": 2, "bush": 3, "fern": 2, "grass": 3}
COLORS = {"snag": ((.36, .34, .31), ((0, 0, 0),)), "bush": ((.22, .16, .11), ((.15, .25, .07), (.42, .17, .06), (.26, .29, .08))),
          "fern": ((.2, .2, .1), ((.16, .28, .06), (.36, .28, .08))), "grass": ((.2, .2, .1), ((.38, .36, .14), (.46, .40, .20), (.26, .31, .11)))}


@dataclass
class Mesh:
    vertices: list = field(default_factory=list)  # arrays of points
    bark: list = field(default_factory=list)      # arrays of quads
    leaves: list = field(default_factory=list)
    used: int = 0

    def add(self, quads, points, faces):
        self.vertices.append(points)
        quads.append(faces + self.used)
        self.used += len(points)

    def done(self):
        none = np.zeros((0, 4), int)
        return (np.concatenate(self.vertices), np.concatenate(self.bark or [none]), np.concatenate(self.leaves or [none]))


def unit(v):
    return v / np.maximum(1e-9, np.linalg.norm(v, axis=-1, keepdims=True))


def size(s, stem):
    """Height and crown width of a trunk with this diameter in centimeters."""
    d = stem / 100 / INCH
    return 1.3 + s.tallest * (1 - np.exp(-s.slender * stem / 100)), FOOT * (s.width[0] + s.width[1] * d + s.width[2] * d * d)


def beside(d, angle, around, flat):
    """d tilted by angle to a side: any side, or left and right if flat."""
    a = unit(np.cross(d, UP if abs(d[1]) < .95 else np.array([1., 0, 0])))
    b = np.cross(a, d)
    return unit(np.cos(angle) * d + np.sin(angle) * unit(np.cos(around) * a + np.sin(around) * b * (1 - flat)))


def grow(s, height, width, bare, rng):
    """Chains of points as (points, level, parent chain, place on the parent)."""
    chains = []
    last = 3

    def chain(p, d, length, level, parent, place):
        steps = (14, 6, 4, 2)[level]
        points = [p]
        for _ in range(steps):
            d = unit(d + rng.normal(0, s.wander * (.12 if level == 0 else 1) / np.sqrt(steps), 3)
                     + UP * ((s.lift[level - 1] if level else .4) / steps))
            p = p + d * length / steps
            points.append(p)
        points = np.array(points)
        me = len(chains)
        chains.append((points, level, parent, place))
        if level == last:
            return
        n = max(8, int(s.limbs * height * (1 - bare))) if level == 0 else max(2, round(s.counts[level - 1] * rng.uniform(.75, 1.25)))
        spin = rng.uniform(0, 2 * np.pi)
        for i in range(n):
            t = (i + rng.uniform(.1, .9)) / n
            around = spin + i * GOLDEN + rng.normal(0, .25)
            if level == 0 and s.whorl:
                rings = max(1, n // s.whorl)
                t = min(1, (i // s.whorl + rng.normal(.5, .22)) / rings)
                around = spin + i // s.whorl * 2.4 + 2 * np.pi * (i % s.whorl) / s.whorl + rng.normal(0, .3)
            t = np.clip(t, 0, .995)
            along = bare + (1 - bare) * t if level == 0 else .2 + .8 * t
            k = int(along * steps)
            start = points[k] + (points[k + 1] - points[k]) * (along * steps - k)
            heading = unit(points[k + 1] - points[k])
            if level == 0:
                angle = np.radians(s.tilt[0] + (s.tilt[1] - s.tilt[0]) * t + rng.normal(0, 6))
                reach = width / 2 * CROWNS[s.crown](t) * rng.uniform(.75, 1.12)
                chain(start, beside(heading, angle, around, 0), reach, 1, me, along)
            else:
                around = np.pi * (i % 2) + rng.normal(0, .25) if s.flat > .5 else around
                reach = length * s.ratio[level - 1] * (1.2 - .75 * t) * rng.uniform(.75, 1.2)
                chain(start, beside(heading, np.radians(rng.uniform(38, 62)), around, s.flat), reach, level + 1, me, along)

    chain(np.array([0., -.2, 0]), UP, height, 0, -1, 0)
    # Bring the crown to its measured width and the trunk to its height.
    tips = np.array([c[0][-1] for c in chains if c[1] > 0])
    wide = np.percentile(np.hypot(tips[:, 0], tips[:, 2]), 97)
    fit = np.array([width / 2 / wide, height / tips[:, 1].max(), width / 2 / wide])
    return [(c[0] * fit, *c[1:]) for c in chains]


def light(at, area, cell):
    """Part of the sky's light that reaches each point through the leaves above."""
    lo = at.min(0)
    i = ((at - lo) / cell).astype(int)
    grid = np.zeros(i.max(0) + 3)
    np.add.at(grid, tuple((i + 1).T), area / cell ** 2)
    above = np.cumsum(grid[:, ::-1], 1)[:, ::-1] - .5 * grid
    # Light comes from around the zenith too, so columns share their shade.
    wide = sum(np.roll(above, (a, b), (0, 2)) for a in (-1, 0, 1) for b in (-1, 0, 1)) / 9
    return np.exp(-.5 * wide[tuple((i + 1).T)])


def survive(chains, twigs, area, least):
    """Which chains live: twigs with enough light, and all that carry one."""
    middle = np.array([chains[i][0].mean(0) for i in twigs])
    lit = light(middle, np.full(len(twigs), area / len(twigs)), .8)
    alive = np.zeros(len(chains), bool)
    alive[np.array(twigs)[lit > least]] = True
    for i in reversed(range(len(chains))):
        if alive[i] and chains[i][2] >= 0:
            alive[chains[i][2]] = True
    alive[0] = True
    return alive


def thickness(chains, alive, trunk):
    """Radius along each chain, from the twigs that hang beyond each point."""
    load = [np.zeros(len(c[0])) for c in chains]
    for i in reversed(range(len(chains))):
        points, _, parent, place = chains[i]
        if alive[i]:
            load[i] = np.maximum.accumulate((load[i] + np.linspace(1, .3, len(points)))[::-1])[::-1]
            if parent >= 0:
                load[parent][:int(place * (len(load[parent]) - 1)) + 1] += load[i][0]
    radius = [.0022 * np.maximum(l, .2) ** .5 for l in load]
    # Below the crown a trunk tapers slowly, whatever it carries.
    y = chains[0][0][:, 1] / chains[0][0][-1, 1]
    radius[0] = trunk * np.clip(1.06 - y, .02, 1) ** .8
    radius[0][0] *= 1.4
    for i in range(1, len(chains)):
        radius[i] = np.minimum(radius[i], .5 * np.interp(chains[i][3], np.linspace(0, 1, len(radius[chains[i][2]])), radius[chains[i][2]]))
    return radius


def tube(mesh, points, radius, n):
    d = unit(np.gradient(points, axis=0))
    a = np.cross(d, UP if abs(d[0, 1]) < .9 else np.array([1., 0, 0]))
    a = unit(a)
    b = np.cross(d, a)
    w = 2 * np.pi * np.arange(n) / n
    rings = points[:, None] + radius[:, None, None] * (np.cos(w)[None, :, None] * a[:, None] + np.sin(w)[None, :, None] * b[:, None])
    i, k = np.meshgrid(np.arange(len(points) - 1), np.arange(n), indexing="ij")
    q = (k + 1) % n
    mesh.add(mesh.bark, rings.reshape(-1, 3), np.stack([i * n + k, i * n + q, (i + 1) * n + q, (i + 1) * n + k], -1).reshape(-1, 4))


def dead_limbs(s, mesh, trunk, bare, width, rng):
    """Limbs the crown has outgrown: broken, drooping, fewer toward the ground."""
    steps = len(trunk) - 1
    for _ in range(int(s.limbs * trunk[-1, 1] * bare * s.keeps)):
        t = rng.uniform(.04, 1.05)
        if rng.uniform() > t ** 1.3:
            continue
        at = t * bare * steps
        start = trunk[int(at)] + (trunk[int(at) + 1] - trunk[int(at)]) * (at % 1)
        around, whole = rng.uniform(0, 2 * np.pi), rng.uniform() < .5 * t
        out = np.array([np.cos(around), rng.uniform(-.35, .1), np.sin(around)])
        length = width / 2 * t ** .5 * (rng.uniform(.6, .95) if whole else rng.uniform(.08, .5))
        r = np.linspace(0, 1, 5)[:, None]
        limb = start + length * (r * out - .22 * r * r * UP) + rng.normal(0, .02, (5, 3)) * r * length
        thick = .008 + .006 * width / 2 * t
        tube(mesh, limb, np.linspace(thick, .3 * thick if whole else .7 * thick, 5), 4)
        for k in range(rng.integers(3, 9) if whole else rng.integers(0, 3)):
            root = limb[rng.integers(1, 5)]
            side = unit(np.cross(out, UP)) * (1 if k % 2 else -1) + .6 * out - UP * rng.uniform(0, .5)
            twig = root + np.linspace(0, 1, 3)[:, None] * side * length * rng.uniform(.12, .35)
            tube(mesh, twig, np.array([.4, .3, .15]) * thick, 3)


def leaves(mesh, p, axis, facing, length, width):
    side = unit(np.cross(axis, facing))
    middle = p + axis * (length * .45)[:, None]
    corners = np.stack([p, middle - side * width[:, None] / 2, p + axis * length[:, None], middle + side * width[:, None] / 2], 1)
    mesh.add(mesh.leaves, corners.reshape(-1, 3), np.arange(4 * len(p)).reshape(-1, 4))


def foliage(s, mesh, twigs, area, rng):
    """Cover the twigs with this much leaf, by their length."""
    a, b = np.array([t[0] for t in twigs]), np.array([t[-1] for t in twigs])
    n = int(area / (.5 * s.leaf[0] * s.leaf[1]))
    long = np.linalg.norm(b - a, axis=1)
    which = rng.choice(len(twigs), n, p=long / long.sum())
    d = unit(b - a)[which]
    along = rng.uniform(0, 1, n)
    along = s.tuft * (1 - .3 * along ** 2) + (1 - s.tuft) * along
    p = a[which] + (b - a)[which] * along[:, None]
    side = unit(np.cross(d, UP) + 1e-6)
    up = np.cross(side, d)
    around = rng.uniform(0, 2 * np.pi, n)
    out = np.cos(around)[:, None] * side + (np.sin(around) * (1 - .8 * s.flat))[:, None] * up
    axis = unit(d * rng.uniform(.5, 1.1, n)[:, None] + unit(out))
    facing = unit(.8 * UP + rng.normal(0, 1, (n, 3)))
    scale = rng.uniform(.75, 1.22, n)
    leaves(mesh, p, axis, facing, s.leaf[0] * scale, s.leaf[1] * scale)


def tree(name, variant, seed):
    s, rng, mesh = SPECIES[name], np.random.default_rng(seed), Mesh()
    stem = s.stems[variant]
    height, width = size(s, stem)
    bare = np.interp(stem, (s.stems[0], s.stems[-1]), s.bare)
    chains = grow(s, height, width, bare, rng)
    area = s.cover * np.pi / 4 * width ** 2
    twigs = [i for i, c in enumerate(chains) if c[1] == 3]
    alive = survive(chains, twigs, area, .008)
    radius = thickness(chains, alive, stem / 200)
    for i, (points, level, _, _) in enumerate(chains):
        if alive[i] and radius[i][0] > .004:
            tube(mesh, points, radius[i], (12, 5, 3, 3)[level])
    dead_limbs(s, mesh, chains[0][0], bare, width, rng)
    foliage(s, mesh, [chains[i][0] for i in twigs if alive[i]], area, rng)
    return mesh


def snag(rng):
    """A dead conifer: a broken trunk and stubs of limbs."""
    s, mesh = SPECIES["douglas-fir"], Mesh()
    height, width = size(s, 45)
    chains = [c for c in grow(s, height, width * .7, .25, rng) if c[1] < 2]
    top = rng.uniform(.5, .8) * height
    for points, level, _, _ in chains:
        if points[0, 1] > top or level and rng.uniform() < .45:
            continue
        if level == 0:
            points = points[points[:, 1] < top]
            tube(mesh, points, .22 * np.clip(1.06 - points[:, 1] / height, .1, 1), 9)
        else:
            points = points[:rng.integers(3, len(points) + 1)]
            tube(mesh, points, np.linspace(.035, .008, len(points)), 4)
    return mesh


def bush(rng):
    mesh = Mesh()
    s = Species((1,), 1, 1, (0, 0, 0), (0, 0), "dome", 1, (0, 0), (0, 0), (0, 0, 0), .2, 3.2, (.075, .045), (), ())
    ends = []
    for i in range(16):
        around, lean = i * GOLDEN, rng.uniform(.15, 1.1)
        d = np.array([np.cos(around) * np.sin(lean), np.cos(lean), np.sin(around) * np.sin(lean)])
        bend = d * rng.uniform(1.1, 1.9) + UP * .25
        stem = np.linspace(0, 1, 5)[:, None] * bend + rng.normal(0, .03, (5, 3)) - UP * .08
        tube(mesh, stem, np.linspace(.014, .004, 5), 3)
        for _ in range(16):
            at = stem[rng.integers(1, 5)]
            ends.append(np.array([at, at + unit(rng.normal(0, 1, 3) + d + UP * .3) * rng.uniform(.2, .55)]))
    foliage(s, mesh, ends, 3.2 * 5, rng)
    return mesh


def fern(rng):
    """A sword fern: arching fronds with leaflets on both sides."""
    mesh = Mesh()
    for i in range(18):
        around = i * GOLDEN + rng.normal(0, .2)
        out, across = np.array([np.cos(around), 0, np.sin(around)]), np.array([-np.sin(around), 0, np.cos(around)])
        # Keep 44 quads per frond. Fifteen join the root to the tip, 28
        # carry paired leaflets, and the last one caps the tip.
        n, length, rise = 15, rng.uniform(.7, 1.2), rng.uniform(.7, 1.25)
        t = np.linspace(0, 1, n + 1)
        angle = rise - 1.7 * t
        d = np.cos(angle)[:, None] * out + np.sin(angle)[:, None] * UP
        p = np.vstack([np.zeros(3), np.cumsum((d[1:] + d[:-1]) * (.5 * length / n), axis=0)])
        half = (.0045 - .003 * t)[:, None] * across
        ribbon = np.stack([p - half, p + half], axis=1).reshape(-1, 3)
        mesh.add(mesh.leaves, ribbon, 2 * np.arange(n)[:, None] + [0, 1, 3, 2])

        # The leaflets share the stem's centerline. Roll the two ranks
        # toward one another and turn the last few toward the tip.
        u, tangent = t[1:-1], d[1:-1]
        normal = unit(np.cross(across, tangent))
        width = length / n * (.64 + .19 * np.sin(np.pi * u))
        for way in (-1, 1):
            lean = .24 + .58 * u ** 3 + rng.normal(0, .065, len(u))
            lift = .14 + .12 * np.sin(5 * u + i) + rng.normal(0, .07, len(u))
            axis = unit(way * across + tangent * lean[:, None] + normal * lift[:, None])
            span = .143 * np.sin(np.pi * u) ** .62 * rng.uniform(.88, 1.08, len(u))
            leaves(mesh, p[1:-1], axis, normal, span, width)
        leaves(mesh, p[-1:], d[-1:], normal[-1:], np.array([.087]), np.array([.035]))
    return mesh


def grass(rng):
    """A tuft of bent blades, about as wide as a step."""
    mesh = Mesh()
    n = 160
    around = rng.uniform(0, 2 * np.pi, n)
    out = np.stack([np.cos(around), 0 * around, np.sin(around)], 1)
    across = np.stack([-np.sin(around), 0 * around, np.cos(around)], 1)
    p = rng.normal(0, .16, (n, 3)) * (1, 0, 1) - UP * .02
    angle, bend, length = rng.uniform(1.1, 1.55, n), rng.uniform(.3, 1.2, n), rng.uniform(.3, .75, n)
    points = [p]
    for k in range(3):
        a = angle - bend * k / 2
        points.append(points[-1] + (np.cos(a)[:, None] * out + np.sin(a)[:, None] * UP) * length[:, None] / 3)
    for k in range(3):
        w = .004 * np.array([1, .85, .55, .08])[[k, k + 1]]
        corners = np.stack([points[k] - across * w[0], points[k] + across * w[0], points[k + 1] + across * w[1], points[k + 1] - across * w[1]], 1)
        mesh.add(mesh.leaves, corners.reshape(-1, 3), np.arange(4 * n).reshape(-1, 4))
    return mesh


def models():
    """Every plant as (name, variant)."""
    return [(n, k) for n, s in SPECIES.items() for k in range(len(s.stems))] + [(n, k) for n, count in OTHERS.items() for k in range(count)]


def colors(name, variant):
    bark, greens = (SPECIES[name].bark, SPECIES[name].greens) if name in SPECIES else COLORS[name]
    return bark, greens[variant % len(greens)]


def plant(name, variant, seed=1):
    """Vertices, quads of bark and quads of leaves."""
    seed = [seed, variant, *name.encode()]
    if name in SPECIES:
        return tree(name, variant, seed).done()
    return {"snag": snag, "bush": bush, "fern": fern, "grass": grass}[name](np.random.default_rng(seed)).done()
