#!/usr/bin/env python3
"""Write a fractal landscape with instanced trees as a Ray scene.

usage: generate.py folder [--trees 1000] [--size 1000] [--seed 1] [--grid 512]
"""
import argparse
from pathlib import Path

import numpy as np

KINDS = 4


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


def frame(d):
    a = np.cross(d, [0, 1, 0] if abs(d[1]) < .9 else [1, 0, 0])
    a /= np.linalg.norm(a)
    return a, np.cross(d, a)


def tree(rng, leaves):
    """Tapered branches and two-triangle leaves, about ten units high."""
    vertices, bark, foliage, tips = [], [], [], []

    def branch(p, d, length, radius, depth):
        steps = 4 if depth == 0 else 3
        sides = max(3, 7 - 2 * depth)
        ring = None
        for s in range(steps + 1):
            r = radius * (1 - .55 * s / steps)
            a, b = frame(d)
            base = len(vertices)
            for k in range(sides):
                w = 2 * np.pi * k / sides
                vertices.append(p + r * (np.cos(w) * a + np.sin(w) * b))
            if ring is not None:
                for k in range(sides):
                    q = (k + 1) % sides
                    bark.append((ring + k, ring + q, base + q))
                    bark.append((ring + k, base + q, base + k))
            ring = base
            if s < steps:
                p = p + d * length / steps
                d = d + rng.normal(0, .10 + .05 * depth, 3) + np.array([0, .05, 0])
                d = d / np.linalg.norm(d)
                if depth > 1:
                    tips.append(p)
                if depth < 3 and (s > 0 or depth):
                    for _ in range(3 if depth == 0 else 2):
                        a, b = frame(d)
                        w, tilt = rng.uniform(0, 2 * np.pi), rng.uniform(.6, 1.1)
                        out = np.cos(tilt) * d + np.sin(tilt) * (np.cos(w) * a + np.sin(w) * b)
                        branch(p, out / np.linalg.norm(out), length * rng.uniform(.45, .62), r * .55, depth + 1)
        tips.append(p)

    branch(np.zeros(3), np.array([0., 1., 0.]), 6.5, .28, 0)
    tips = np.array(tips)
    for t in tips[rng.integers(0, len(tips), leaves)]:
        p = t + rng.normal(0, .33, 3)
        d = rng.normal(0, 1, 3) + np.array([0, .4, 0])
        d /= np.linalg.norm(d)
        a, b = frame(d)
        a, b = a * rng.uniform(.10, .16), b * rng.uniform(.07, .11)
        base = len(vertices)
        vertices.extend((p - a, p - b, p + a, p + b))
        foliage.append((base, base + 1, base + 2, base + 3))
    return np.array(vertices), bark, foliage


def write_obj(path, library, vertices, groups):
    with open(path, "w") as f:
        f.write(f"mtllib {library}\n")
        f.writelines("v %.4f %.4f %.4f\n" % tuple(v) for v in vertices)
        for material, faces in groups:
            f.write(f"usemtl {material}\n")
            f.writelines("f " + " ".join(str(i + 1) for i in face) + "\n" for face in faces)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--trees", type=int, default=1000)
    parser.add_argument("--size", type=float, default=1000)
    parser.add_argument("--grid", type=int, default=512)
    parser.add_argument("--leaves", type=int, default=9000)
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args()
    args.folder.mkdir(parents=True, exist_ok=True)
    n, size = args.grid, args.size

    ground = 70 * (size / 1000) * heights(n, np.random.default_rng(args.seed))
    # A shallow valley runs away from the camera, so that the view is open.
    x = np.linspace(-.5, .5, n + 1)
    ground += 260 * (size / 1000) * np.minimum(np.abs(x[:, None]), .4) ** 2
    vertices = np.stack([np.broadcast_to(x[:, None] * size, ground.shape), ground,
                         np.broadcast_to(x[None] * size, ground.shape)], -1).reshape(-1, 3)
    i, j = np.meshgrid(np.arange(n), np.arange(n), indexing="ij")
    a = (i * (n + 1) + j).ravel()
    faces = np.concatenate([np.stack([a, a + 1, a + n + 2], -1), np.stack([a, a + n + 2, a + n + 1], -1)])
    colors = {"grass": (.20, .27, .09), "bark": (.24, .17, .11)}
    colors.update({f"leaf{k}": c for k, c in enumerate(((.16, .34, .07), (.23, .38, .09), (.12, .28, .09), (.36, .33, .08)))})
    (args.folder / "land.mtl").write_text("".join(f"newmtl {m}\nKd {r} {g} {b}\n" for m, (r, g, b) in colors.items()))
    write_obj(args.folder / "ground.obj", "land.mtl", vertices, [("grass", faces)])
    triangles = 0
    for k in range(KINDS):
        v, bark, leaves = tree(np.random.default_rng(100 * args.seed + k), args.leaves)
        write_obj(args.folder / f"tree{k}.obj", "land.mtl", v, [("bark", bark), (f"leaf{k}", leaves)])
        triangles += len(bark) + 2 * len(leaves)

    def height(px, pz):
        u, w = (px / size + .5) * n, (pz / size + .5) * n
        i, j = np.clip(int(u), 0, n - 1), np.clip(int(w), 0, n - 1)
        fu, fw = u - i, w - j
        h = ground
        if fw > fu:
            return h[i, j] * (1 - fw) + h[i, j + 1] * (fw - fu) + h[i + 1, j + 1] * fu
        return h[i, j] * (1 - fu) + h[i + 1, j] * (fu - fw) + h[i + 1, j + 1] * fw

    rng = np.random.default_rng(args.seed + 7)
    density = heights(64, np.random.default_rng(args.seed + 9))
    lines = []
    while len(lines) < args.trees:
        px, pz = rng.uniform(-.49, .49, 2) * size
        wood = density[int((px / size + .5) * 64), int((pz / size + .5) * 64)]
        if rng.uniform() > np.clip(.5 + 1.5 * wood, .04, 1) or (abs(px) < 9 and pz > .3 * size):
            continue
        lines.append(f"(instance tree{rng.integers(KINDS)} (at {px:.2f} {height(px, pz) - .1:.2f} {pz:.2f}) "
                     f"(scale {rng.uniform(.7, 1.5):.2f}) (rotate 0 {rng.uniform(0, 360):.0f} 0) file-materials)\n")
    eye = np.array([0, 0, .47 * size])
    eye[1] = height(eye[0], eye[2]) + 38
    scene = args.folder / f"forest-{args.trees}.scene"
    scene.write_text(f"""; A fractal landscape {size:g} units wide with {args.trees} trees of {KINDS} kinds.
; Written by tools/landscape/generate.py with seed {args.seed}.
(physics off)
(background 0.45 0.62 0.85)
(sun (azimuth 130) (elevation 38) (color 1.0 0.94 0.84) (intensity 1.1) (ambient 0.28))
(obj-mesh ground "ground.obj") (instance ground (at 0 0 0) file-materials)
""" + "".join(f'(obj-mesh tree{k} "tree{k}.obj")\n' for k in range(KINDS)) + "".join(lines) + f"""(render (caustics off) (focal-length 30))
(track eye (loop on) (ease smooth) (key 0 0 {eye[1]:.2f} {eye[2]:.2f}) (key 20 0 {eye[1] - 12:.2f} {eye[2] - .12 * size:.2f}) (key 40 0 {eye[1]:.2f} {eye[2]:.2f}))
(camera (at $eye.x $eye.y $eye.z) (target 0 {eye[1] - 45:.2f} {.1 * size:.2f}))
(walk (height 1.8))
""")
    print(f"{scene}: {args.trees} trees of about {triangles // KINDS} triangles, ground of {len(faces)}")


if __name__ == "__main__":
    main()
