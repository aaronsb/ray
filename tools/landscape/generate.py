#!/usr/bin/env python3
"""Write a forest valley and all land to its horizon as a Ray scene.

usage: generate.py folder [--trees 1000] [--under 1000] [--seed 1]
       generate.py folder --live | --planet | --models

One unit is a meter. A square kilometer of such forest holds 20,000 to 100,000
trees. terrain.py makes the ground, plants.py grows the models, and place()
decides what stands where.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

import clouds
import plants
import stands
import terrain

# Where a species likes to grow: height in the valley from 0 to 1, how wet the
# ground is from 0 to 1, how much it minds other ground, and how common it is.
HOMES = {"douglas-fir": (.40, .45, .30, 1), "hemlock": (.45, .65, .22, .8), "redcedar": (.12, .85, .20, .8),
         "ponderosa": (.35, .10, .20, .9), "lodgepole": (.70, .25, .20, .8), "subalpine-fir": (.92, .55, .22, 1.2),
         "maple": (.05, .70, .18, .7), "aspen": (.45, .35, .16, .35), "snag": (.6, .4, .5, .05)}


def write_obj(path, library, vertices, groups):
    with open(path, "w") as f:
        f.write(f"mtllib {library}\n")
        f.writelines("v %.4f %.4f %.4f\n" % tuple(v) for v in vertices)
        for material, faces in groups:
            f.write(f"usemtl {material}\n")
            f.writelines("f " + " ".join(str(i + 1) for i in face) + "\n" for face in faces)


# What covers ground without trees of its own: far forest, open land and rock.
COVERS = {"ground": (.17, .13, .07), "forest-0": (.040, .072, .034), "forest-1": (.050, .082, .036), "forest-2": (.034, .060, .032),
          "forest-3": (.150, .120, .035), "meadow-0": (.27, .23, .10), "meadow-1": (.21, .21, .09), "field": (.36, .29, .13),
          "rock-0": (.25, .23, .21), "rock-1": (.18, .17, .16), "snow": (.80, .83, .88)}


def cover(land, x, y, z, slope, near):
    """Which of COVERS a piece of ground shows."""
    names = list(COVERS)
    far = np.hypot(x, z)
    wide, mid = land.band(4096., x, z, 11), land.band(1024., x, z, 12)
    # Bands smaller than a piece of ground would only make it flicker.
    fine = np.zeros(len(x))
    at = far < 9000
    fine[at] = land.band(256., x[at], z[at], 13)
    out = np.full(len(x), names.index("forest-0"))
    tone = wide * .5 + mid + fine
    out[tone > .9] = names.index("forest-1")
    out[tone < -.9] = names.index("forest-2")
    out[(mid + .8 * fine > 1.9) & (y < 900)] = names.index("forest-3")
    low = (y < 260) & (slope < .25) & (wide + .7 * mid > .1)
    out[low] = np.where(tone[low] > .9, names.index("field"), np.where(mid[low] > 0, names.index("meadow-0"), names.index("meadow-1")))
    line = 1350 + 160 * mid + 90 * fine
    out[(y > line) & (slope < .9)] = names.index("meadow-1")
    bare = (slope > 1.05 + .15 * mid) | (y > line + 260)
    out[bare] = np.where(tone[bare] > 0, names.index("rock-0"), names.index("rock-1"))
    out[(y > line + 420 + 350 * np.maximum(0, slope - .5)) & (slope < 1.5)] = names.index("snow")
    out[near] = names.index("ground")
    return out


def place(land, trees, under, seed):
    """What stands where, as (model, x, height, z, scale, turn)."""
    rng = np.random.default_rng([seed, 7])
    patch = lambda k, x, z: .55 * land.band(256., x, z, 20 + k) + .4 * land.band(64., x, z, 20 + k)
    out, taken = [], set()
    names = list(HOMES)
    while len(out) < trees:
        x, z = spread(4 * trees, rng)
        y, _, side = land.height(x, z)
        tall = np.clip((y - 400) / 240, 0, 1)
        slope = (land.height(x, z + 2)[0] - land.height(x, z - 2)[0]) / 4
        # Water gathers at the bottom, and slopes that face the sun dry out.
        wet = np.clip(.95 - 1.1 * side + .25 * patch(20, x, z) + .7 * slope, 0, 1)
        like = np.array([HOMES[n][3] * np.exp(-((tall - HOMES[n][0]) ** 2 + (wet - HOMES[n][1]) ** 2) / (2 * HOMES[n][2] ** 2))
                         * np.exp(1.1 * patch(k, x, z)) for k, n in enumerate(names)])
        kind = np.minimum((np.cumsum(like, 0) < rng.uniform(0, 1, len(x)) * like.sum(0)).sum(0), len(names) - 1)
        stands = rng.uniform(0, 1, len(x)) < np.clip(.8 + .8 * patch(21, x, z), .03, 1)
        # Trees of one age stand together, with some younger ones among them.
        old = np.clip(.5 + .4 * patch(22, x, z) + rng.normal(0, .16, len(x)), 0, .999)
        for i in np.nonzero(stands & (side > .004))[0]:
            name = names[kind[i]]
            count = plants.OTHERS.get(name) or len(plants.SPECIES[name].stems)
            variant = int(old[i] * count)
            # Big trees keep others at a distance.
            room = 2.2 + 1.3 * variant
            cell = (int(x[i] // room), int(z[i] // room), variant)
            if cell in taken or len(out) == trees:
                continue
            taken.add(cell)
            out.append((f"{name}{variant}", x[i], z[i], rng.uniform(.88, 1.12)))
    x, z = rng.uniform(-420, 420, (2, under))
    shade = patch(21, x, z) + rng.normal(0, .4, under)
    for i in range(under):
        name = "grass" if shade[i] < 0 or rng.uniform() < .3 else "fern" if rng.uniform() < .6 else "bush"
        out.append((f"{name}{rng.integers(plants.OTHERS[name])}", x[i], z[i], rng.uniform(.7, 1.4)))
    x, z = np.array([o[1] for o in out]), np.array([o[2] for o in out])
    y = land.height(x, z)[0] - land.drop(x, z) - .1
    return [(name, a, h, b, scale, rng.uniform(0, 360)) for (name, a, b, scale), h in zip(out, y)]


def spread(n, rng):
    """Places for trees: an even square around the valley that thins out."""
    x, z = rng.uniform(-1600, 1600, (2, n))
    keep = rng.uniform(0, 1, n) < thinning(np.hypot(x, z))
    return x[keep], z[keep]


def thinning(r):
    """Share of the trees at a distance that are whole trees, not Gaussians."""
    return 1 - terrain.step(600, 1500, r)


def write_gaussians(path, colors, groups):
    """Colors, then groups: a count and 11 numbers for each Gaussian. They are
    place, shape, the area it would hide, and 0 for cloud or 1 up for a color."""
    with open(path, "wb") as f:
        f.write(np.array([len(colors)], "<u4").tobytes() + np.array(colors, "<f4").tobytes())
        for group in groups:
            f.write(np.array([len(group)], "<u4").tobytes() + group.astype("<f4").tobytes())


def write_ground(path, vertices, normals, groups):
    with open(path, "w") as f:
        f.write("mtllib land.mtl\n")
        np.savetxt(f, vertices, "v %.3f %.3f %.3f")
        np.savetxt(f, normals, "vn %.4f %.4f %.4f")
        for material, faces in groups:
            f.write(f"usemtl {material}\n")
            np.savetxt(f, np.repeat(faces + 1, 2, 1), "f %d//%d %d//%d %d//%d")


def write_plant(job):
    folder, name, variant, seed = job
    vertices, bark, leaves = plants.plant(name, variant, seed)
    write_obj(folder / f"{name}{variant}.obj", "land.mtl", vertices, [(f"bark-{name}", bark), (f"leaf-{name}{variant}", leaves)])
    return f"{name}{variant}", 2 * (len(bark) + len(leaves))


def write_models(folder, seed):
    """The material library and a mesh for each model. Returns their triangles."""
    colors = dict(COVERS)
    for name, variant in plants.models():
        bark, green = plants.colors(name, variant)
        colors |= {f"bark-{name}": bark, f"leaf-{name}{variant}": green}
    (folder / "land.mtl").write_text("".join(
        f"newmtl {m}\nKd {r} {g} {b}\n" + "translucent .6\n" * m.startswith("leaf") for m, (r, g, b) in colors.items()))
    with ProcessPoolExecutor() as pool:
        return dict(pool.map(write_plant, [(folder, *m, seed) for m in plants.models()]))


def tour(land):
    """Keys of a camera path: high above one end with the horizon in view, down
    into the valley, and back up. Heights are above the ground."""
    stops = []
    for px, pz, up, tx, tz, down in ((-60, 760, 330, 0, -400, 130), (50, 340, 75, 0, -100, 40), (75, 200, 62, -20, -300, 32),
                                     (160, 100, 80, -60, -300, 60), (-60, 760, 330, 0, -400, 130)):
        y = float(land.height(px, pz)[0]) + up
        stops.append((px, y, pz, tx, y - down, tz))
    return [" ".join(f"(key {8 * k} {s[i]:.2f} {s[i + 1]:.2f} {s[i + 2]:.2f})" for k, s in enumerate(stops)) for i in (0, 3)]


HEAD = """(physics off)
(background 0.45 0.62 0.85)
(sun (azimuth 218) (elevation 31) (color 1.0 0.83 0.58) (intensity 3.6) (ambient 0.34) (radius 0.27) (haze 0.000025))
"""
TAIL = """(gaussians "far.bin")
""" + (REST := """(wind (speed 9) (azimuth 115))
(render (caustics off) (focal-length 30))
(track eye (loop on) (ease spline) {})
(track look (loop on) (ease spline) {})
(camera (at $eye.x $eye.y $eye.z) (target $look.x $look.y $look.z))
(walk (height 1.8))
""")


# Height of the valley floor where a planet's scene starts, Planet::start.
START = 168


def climb():
    """Keys of a camera path from the forest through the clouds to 400 km, and
    back down. Each key is as many times higher as the one before."""
    ups = [12 * (400000 / 12) ** (k / 9) for k in range(10)]
    ups = ups[:1] + ups + ups[-1:] + ups[-2:0:-1]
    eyes = [(-.2 * up, START + up, 40 + .3 * up) for up in ups]
    looks = [(-.2 * up, START + .9 * up + 8, -160 - .75 * up) for up in ups]
    return [" ".join("(key %d %.1f %.1f %.1f)" % (3 * k, *p) for k, p in enumerate(path + path[:1])) for path in (eyes, looks)]


def live(args, land):
    """A scene whose ground and plants Ray makes around the camera."""
    models = write_models(args.folder, args.seed)
    # A small triangle for each kind of ground, out of sight, brings its color.
    corners = [(k + dx, -5000, dz) for k in range(len(COVERS)) for dx, dz in ((0, 0), (.5, 0), (0, .5))]
    write_obj(args.folder / "covers.obj", "land.mtl", corners, [(name, [(3 * k, 3 * k + 1, 3 * k + 2)]) for k, name in enumerate(COVERS)])
    meshes = '(obj-mesh covers "covers.obj")\n' + "".join(f'(obj-mesh {m} "{m}.obj")\n' for m in models)
    if args.models:
        return
    if args.planet:
        (args.folder / "planet.scene").write_text(f"""; A planet as big as the Earth, from seed {args.seed}.
; Written by tools/landscape/generate.py.
""" + HEAD + meshes + f"(planet (seed {args.seed}))\n" + REST.format(*climb()))
        return
    puffs = clouds.make(land, args.seed, args.clouds)
    write_gaussians(args.folder / "far.bin", stands.COLORS, puffs)
    (args.folder / "land.scene").write_text(f"""; A landscape that grows around the camera, from seed {args.seed}.
; Written by tools/landscape/generate.py.
""" + HEAD + meshes + f"(land (seed {args.seed}))\n" + TAIL.format(*tour(land)))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--trees", type=int, default=1000)
    parser.add_argument("--under", type=int, default=1000, help="bushes, ferns and grass")
    parser.add_argument("--clouds", type=int, default=170)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--live", action="store_true", help="only models and clouds, and let Ray grow the land around the camera")
    parser.add_argument("--planet", action="store_true", help="only models, and let Ray grow a whole planet with its weather")
    parser.add_argument("--models", action="store_true", help="only the models, as the build does for scenes/planet")
    args = parser.parse_args()
    args.folder.mkdir(parents=True, exist_ok=True)
    land = terrain.Terrain(args.seed)
    if args.live or args.planet or args.models:
        live(args, land)
        return
    vertices, normals, faces = terrain.rings(land)
    middle = vertices[faces].mean(1)
    x, z = middle[:, 0], middle[:, 2]
    flat = np.cross(vertices[faces[:, 1]] - vertices[faces[:, 0]], vertices[faces[:, 2]] - vertices[faces[:, 0]])
    slope = np.hypot(flat[:, 0], flat[:, 2]) / np.maximum(1e-9, np.abs(flat[:, 1]))
    # Soil below the trees, and the look of their crowns where they thin out.
    bare = np.random.default_rng(args.seed).uniform(0, 1, len(x)) > terrain.step(700, 1450, np.hypot(x, z))
    kinds = cover(land, x, middle[:, 1] + land.drop(x, z), z, slope, bare)
    write_ground(args.folder / "ground.obj", vertices, normals, [(name, faces[kinds == k]) for k, name in enumerate(COVERS)])
    triangles = write_models(args.folder, args.seed)
    forest = [k for k, name in enumerate(COVERS) if name.startswith("forest")]

    def forested(x, z):
        y = land.height(x, z)[0]
        d = np.maximum(4, np.hypot(x, z) / 160)
        slope = np.hypot(land.height(x + d, z)[0] - y, land.height(x, z + d)[0] - y) / d
        return np.isin(cover(land, x, y, z, slope, np.zeros(len(x), bool)), forest).astype(float)

    puffs = clouds.make(land, args.seed, args.clouds)
    trees = stands.make(land, forested, thinning, args.seed)
    write_gaussians(args.folder / "far.bin", stands.COLORS, puffs + trees)
    things = place(land, args.trees, args.under, args.seed)
    lines = [f"(instance {name} (at {px:.2f} {h:.2f} {pz:.2f}) (scale {scale:.2f}) (rotate 0 {turn:.0f} 0) file-materials)\n"
             for name, px, h, pz, scale, turn in things]

    scene = args.folder / f"forest-{args.trees}.scene"
    scene.write_text(f"""; A valley and the land to its horizon, with {args.trees} trees and {args.under} smaller plants of {len(triangles)} models.
; Written by tools/landscape/generate.py with seed {args.seed}.
""" + HEAD + """(obj-mesh ground "ground.obj") (instance ground (at 0 0 0) file-materials)
""" + "".join(f'(obj-mesh {m} "{m}.obj")\n' for m in triangles) + "".join(lines) + TAIL.format(*tour(land)))
    total = sum(triangles[t[0]] for t in things)
    print(f"{scene}: {len(things)} plants of {len(triangles)} models. The models have {sum(triangles.values()) / 1e6:.1f} million "
          f"triangles, the scene {total / 1e9:.1f} billion. {len(puffs)} clouds and the far forest are {sum(map(len, puffs + trees)) / 1e6:.2f} million Gaussians.")


if __name__ == "__main__":
    main()
