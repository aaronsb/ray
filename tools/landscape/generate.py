#!/usr/bin/env python3
"""Write a fractal valley with a forest of real species as a Ray scene.

usage: generate.py folder [--trees 1000] [--under 1000] [--size 1000] [--seed 1] [--grid 512]

One unit is a meter. A square kilometer of such forest holds 20,000 to 100,000
trees. plants.py grows the models, and place() decides what stands where.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

import plants

# Where a species likes to grow: height in the valley from 0 to 1, how wet the
# ground is from 0 to 1, how much it minds other ground, and how common it is.
HOMES = {"douglas-fir": (.40, .45, .30, 1), "hemlock": (.45, .65, .22, .8), "redcedar": (.12, .85, .20, .8),
         "ponderosa": (.35, .10, .20, .9), "lodgepole": (.70, .25, .20, .8), "subalpine-fir": (.92, .55, .22, 1.2),
         "maple": (.05, .70, .18, .7), "aspen": (.45, .35, .16, .35), "snag": (.6, .4, .5, .05)}


def heights(n, rng, roughness=.52):
    """Sum of smooth noise at doubling frequencies, tileable, in -1..1."""
    total = np.zeros((n + 1, n + 1))
    x = np.linspace(0, 1, n + 1)
    amplitude, cells = 1., 3
    while cells < n:
        grid = rng.uniform(-1, 1, (cells + 1, cells + 1))
        at = x * cells
        i = np.minimum(at.astype(int), cells - 1)
        f = at - i
        f = f * f * f * (f * (6 * f - 15) + 10)
        rows = grid[i] * (1 - f)[:, None] + grid[i + 1] * f[:, None]
        total += amplitude * (rows[:, i] * (1 - f) + rows[:, i + 1] * f)
        amplitude *= roughness
        cells *= 2
    return total / np.abs(total).max()


def write_obj(path, library, vertices, groups):
    with open(path, "w") as f:
        f.write(f"mtllib {library}\n")
        f.writelines("v %.4f %.4f %.4f\n" % tuple(v) for v in vertices)
        for material, faces in groups:
            f.write(f"usemtl {material}\n")
            f.writelines("f " + " ".join(str(i + 1) for i in face) + "\n" for face in faces)


def sample(field, u, w):
    """A square field at places from 0 to 1."""
    n = field.shape[0] - 1
    x, z = np.clip(u * n, 0, n - 1e-6), np.clip(w * n, 0, n - 1e-6)
    i, j = x.astype(int), z.astype(int)
    f, g = x - i, z - j
    # Along the same diagonal as the triangles of the ground.
    upper = field[i, j] * (1 - g) + field[i, j + 1] * (g - f) + field[i + 1, j + 1] * f
    lower = field[i, j] * (1 - f) + field[i + 1, j] * (f - g) + field[i + 1, j + 1] * g
    return np.where(g > f, upper, lower)


def place(ground, across, size, trees, under, seed):
    """What stands where, as (model, x, height, z, scale, turn)."""
    rng = np.random.default_rng([seed, 7])
    noise = lambda k: heights(64, np.random.default_rng([seed, 9, k]), .6)
    patches = {name: noise(k) for k, name in enumerate(HOMES)}
    age, open_ground, damp = noise(20), noise(21), noise(22)
    lo, hi = ground.min(), ground.max()
    slope = np.gradient(ground, size / (len(ground) - 1), axis=1)
    out, taken = [], set()
    names = list(HOMES)
    while len(out) < trees:
        u, w = rng.uniform(.01, .99, (2, 4 * trees))
        tall = (sample(ground, u, w) - lo) / (hi - lo)
        side = sample(across, u, w)
        # Water gathers at the bottom, and slopes that face the sun dry out.
        wet = np.clip(.95 - 1.3 * side + .5 * sample(damp, u, w) + .7 * sample(slope, u, w), 0, 1)
        like = np.array([HOMES[n][3] * np.exp(-((tall - HOMES[n][0]) ** 2 + (wet - HOMES[n][1]) ** 2) / (2 * HOMES[n][2] ** 2))
                         * np.exp(2.2 * sample(patches[n], u, w)) for n in names])
        kind = (np.cumsum(like, 0) < rng.uniform(0, 1, len(u)) * like.sum(0)).sum(0)
        stands = rng.uniform(0, 1, len(u)) < np.clip(.75 + 1.9 * sample(open_ground, u, w), .03, 1)
        # Trees of one age stand together, with some younger ones among them.
        old = np.clip(.5 + .9 * sample(age, u, w) + rng.normal(0, .16, len(u)), 0, .999)
        for i in np.nonzero(stands & (side > .012))[0]:
            name = names[kind[i]]
            count = plants.OTHERS.get(name) or len(plants.SPECIES[name].stems)
            variant = int(old[i] * count)
            # Big trees keep others at a distance.
            step = 2.2 + 1.3 * variant
            cell = (int(u[i] * size / step), int(w[i] * size / step), variant)
            if cell in taken or len(out) == trees:
                continue
            taken.add(cell)
            out.append((f"{name}{variant}", u[i], w[i], rng.uniform(.88, 1.12)))
    u, w = rng.uniform(.01, .99, (2, under))
    shade = sample(open_ground, u, w) + rng.normal(0, .25, under)
    for i in range(under):
        name = "grass" if shade[i] < 0 or rng.uniform() < .3 else "fern" if rng.uniform() < .6 else "bush"
        out.append((f"{name}{rng.integers(plants.OTHERS[name])}", u[i], w[i], rng.uniform(.7, 1.4)))
    y = sample(ground, np.array([o[1] for o in out]), np.array([o[2] for o in out]))
    return [(name, (u - .5) * size, h, (w - .5) * size, scale, rng.uniform(0, 360)) for (name, u, w, scale), h in zip(out, y)]


def write_plant(job):
    folder, name, variant, seed = job
    vertices, bark, leaves = plants.plant(name, variant, seed)
    write_obj(folder / f"{name}{variant}.obj", "land.mtl", vertices, [(f"bark-{name}", bark), (f"leaf-{name}{variant}", leaves)])
    return f"{name}{variant}", 2 * (len(bark) + len(leaves))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--trees", type=int, default=1000)
    parser.add_argument("--under", type=int, default=1000, help="bushes, ferns and grass")
    parser.add_argument("--size", type=float, default=1000)
    parser.add_argument("--grid", type=int, default=512)
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args()
    args.folder.mkdir(parents=True, exist_ok=True)
    n, size = args.grid, args.size

    # One long valley winds away from the camera between two ridges and falls
    # toward the far end, so that everything from near to far is in view.
    x = np.linspace(-.5, .5, n + 1)
    bend = .07 * np.sin(5 * x + .6)
    across = np.abs(x[:, None] - bend[None])
    side = np.clip((across - .03) / .40, 0, 1)
    side = side * side * (3 - 2 * side)
    ground = size / 1000 * (190 * side + 45 * x[None] + (6 + 38 * side) * heights(n, np.random.default_rng(args.seed), .47))
    vertices = np.stack([np.broadcast_to(x[:, None] * size, ground.shape), ground,
                         np.broadcast_to(x[None] * size, ground.shape)], -1).reshape(-1, 3)
    i, j = np.meshgrid(np.arange(n), np.arange(n), indexing="ij")
    a = (i * (n + 1) + j).ravel()
    faces = np.concatenate([np.stack([a, a + 1, a + n + 2], -1), np.stack([a, a + n + 2, a + n + 1], -1)])
    write_obj(args.folder / "ground.obj", "land.mtl", vertices, [("ground", faces)])
    colors = {"ground": (.20, .15, .08)}
    for name, variant in plants.models():
        bark, green = plants.colors(name, variant)
        colors |= {f"bark-{name}": bark, f"leaf-{name}{variant}": green}
    (args.folder / "land.mtl").write_text("".join(
        f"newmtl {m}\nKd {r} {g} {b}\n" + "translucent .6\n" * m.startswith("leaf") for m, (r, g, b) in colors.items()))
    with ProcessPoolExecutor() as pool:
        triangles = dict(pool.map(write_plant, [(args.folder, *m, args.seed) for m in plants.models()]))
    things = place(ground, across, size, args.trees, args.under, args.seed)
    lines = [f"(instance {name} (at {px:.2f} {h:.2f} {pz:.2f}) (scale {scale:.2f}) (rotate 0 {turn:.0f} 0) file-materials)\n"
             for name, px, h, pz, scale, turn in things]

    # Sweep: over the treetops at one end, down into the valley, and back up.
    stops = []
    for px, pz, up, tx, tz, down in ((-.10, .46, 85, .02, .0, 70), (.05, .34, 70, .0, -.1, 45), (.075, .20, 62, -.02, -.3, 40),
                                     (.16, .10, 80, -.06, -.3, 85), (-.10, .46, 85, .02, .0, 70)):
        y = float(sample(ground, np.array(px + .5), np.array(pz + .5))) + up
        stops.append((px * size, y, pz * size, tx * size, y - down, tz * size))
    keys = [" ".join(f"(key {8 * k} {s[i]:.2f} {s[i + 1]:.2f} {s[i + 2]:.2f})" for k, s in enumerate(stops)) for i in (0, 3)]
    scene = args.folder / f"forest-{args.trees}.scene"
    scene.write_text(f"""; A fractal valley {size:g} m long with {args.trees} trees and {args.under} smaller plants of {len(triangles)} models.
; Written by tools/landscape/generate.py with seed {args.seed}.
(physics off)
(background 0.45 0.62 0.85)
(sun (azimuth 218) (elevation 31) (color 1.0 0.83 0.58) (intensity 3.6) (ambient 0.34) (haze 0.0004))
(obj-mesh ground "ground.obj") (instance ground (at 0 0 0) file-materials)
""" + "".join(f'(obj-mesh {m} "{m}.obj")\n' for m in triangles) + "".join(lines) + f"""(render (caustics off) (focal-length 30))
(track eye (loop on) (ease spline) {keys[0]})
(track look (loop on) (ease spline) {keys[1]})
(camera (at $eye.x $eye.y $eye.z) (target $look.x $look.y $look.z))
(walk (height 1.8))
""")
    total = sum(triangles[t[0]] for t in things)
    print(f"{scene}: {len(things)} plants of {len(triangles)} models. The models have {sum(triangles.values()) / 1e6:.1f} million "
          f"triangles, the scene {total / 1e9:.1f} billion.")


if __name__ == "__main__":
    main()
