#!/usr/bin/env python3
"""Checks the finished files of the town: the meshes and where they stand.

usage: check.py [--ground tool] [--faults]

- Every mesh is closed: each edge belongs to two triangles, which run along it
  in opposite directions. Every solid faces outward, and so do its normals.
- No building stands on a street, over a lamp, on a tree or in another building.
- Every foundation reaches the lowest ground below it, and no ground comes
  through a floor.
- No lamp of a room touches a wall, and no viewpoint lies in one or underground.

--faults plants one fault after the other and expects to find each. The tool is
ground.cpp, built. Without it, this script builds one.
"""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

import generate
import plan

SCENES = generate.SCENES


class Mesh:
    def __init__(self, path):
        rows = {"v": [], "vn": [], "f": []}
        for line in open(path):
            key, _, rest = line.partition(" ")
            if key in rows:
                rows[key].append(rest)
        self.v = np.array([r.split() for r in rows["v"]], float)
        n = np.array([r.split() for r in rows["vn"]], float)
        f = np.array([re.split(r"//| ", r.strip()) for r in rows["f"]], int) - 1
        self.f, self.n = f[:, ::2], n[f[:, 1::2]]


def closed(name, mesh):
    f, v = mesh.f, mesh.v
    edges = np.stack([f, np.roll(f, -1, 1)], 2).reshape(-1, 2)
    code, back = edges[:, 0] * len(v) + edges[:, 1], edges[:, 1] * len(v) + edges[:, 0]
    found = []
    once = np.unique(code)
    if len(once) != len(code):
        found.append(f"{name}: {len(code) - len(once)} edges run twice in one direction")
    alone = np.setdiff1d(once, back)
    if len(alone):
        found.append(f"{name}: {len(alone)} edges belong to one triangle only")
    # Solids are the pieces that hang together. Follow the smallest corner.
    piece = np.arange(len(v))
    while True:
        low = piece.copy()
        np.minimum.at(low, edges[:, 0], piece[edges[:, 1]])
        low = low[low]
        if np.array_equal(low, piece):
            break
        piece = low
    a, b, c = v[f[:, 0]], v[f[:, 1]], v[f[:, 2]]
    face = np.cross(b - a, c - a)
    middle = np.zeros((len(v), 3))
    size = np.maximum(1, np.bincount(piece[f[:, 0]], minlength=len(v)))
    for k in range(3):
        middle[:, k] = np.bincount(piece[f[:, 0]], a[:, k], len(v)) / size
    volume = np.bincount(piece[f[:, 0]], np.sum((a - middle[piece[f[:, 0]]]) * face, 1), len(v)) / 6
    inward = np.nonzero((np.bincount(piece[f[:, 0]], minlength=len(v)) > 0) & (volume <= 0))[0]
    if len(inward):
        found.append(f"{name}: {len(inward)} solids face inward")
    long = np.linalg.norm(face, axis=1)
    if (long < 1e-7).any():
        found.append(f"{name}: {(long < 1e-7).sum()} triangles without a surface")
    fair = long > 1e-4  # rounding turns the thinnest slivers
    lean = np.einsum("ijk,ik->ij", mesh.n, face / np.maximum(1e-12, long)[:, None])
    if (lean[fair] < .5).any():
        found.append(f"{name}: {(lean[fair] < .5).sum()} normals point away from their triangle")
    return found


def reach(p, mesh, start):
    """Distance from a point to the nearest triangle of a mesh."""
    a, b, c = (mesh.v[mesh.f[:, k]] - start for k in range(3))
    near = (np.minimum(np.minimum(a, b), c) < 3).all(1) & (np.maximum(np.maximum(a, b), c) > -3).all(1)
    a, b, c = a[near], b[near], c[near]
    if not len(a):
        return 3.
    best = np.full(len(a), 1e9)
    for p, q in ((a, b), (b, c), (c, a)):
        d = q - p
        t = np.clip(-np.sum(p * d, 1) / np.maximum(1e-12, np.sum(d * d, 1)), 0, 1)
        best = np.minimum(best, np.linalg.norm(p + t[:, None] * d, axis=1))
    n = np.cross(b - a, c - a)
    n /= np.maximum(1e-12, np.linalg.norm(n, axis=1))[:, None]
    inside = np.ones(len(a), bool)
    for p, q in ((a, b), (b, c), (c, a)):
        inside &= np.sum(np.cross(q - p, -p) * n, 1) >= 0
    return float(np.min(np.where(inside, np.minimum(best, np.abs(np.sum(a * n, 1))), best)))


class Stand:
    """A mesh at its place in the scene."""

    def __init__(self, name, mesh, at, turn):
        self.name, self.mesh, self.at, self.turn = name, mesh, np.array(at), turn
        c, s = np.cos(np.radians(turn)), np.sin(np.radians(turn))
        self.axes = np.array([(c, 0, s), (0, 1, 0), (-s, 0, c)])
        v = mesh.v @ self.axes.T + self.at
        lo, hi = v.min(0), v.max(0)
        self.box, self.low = (lo[0], lo[2], hi[0], hi[2]), lo[1]

    def local(self, p):
        return (np.asarray(p) - self.at) @ self.axes


class Town:
    def __init__(self, ground):
        self.ground = ground
        text = (SCENES / "town-built.inc").read_text()
        files = {m[1]: SCENES / m[2] for m in re.finditer(r'\(obj-mesh (\S+) "([^"]+)"\)', text)}
        self.meshes = {f: Mesh(f) for f in sorted(set(files.values()))}
        self.stands = [Stand(files[m[1]].stem, self.meshes[files[m[1]]], [float(k) for k in m[2].split()], float(m[3] or 0))
                       for m in re.finditer(r"\(instance (\S+) \(at ([^)]+)\)(?: \(rotate 0 (\S+) 0\))? file-materials\)", text)]
        assert len(self.stands) == text.count("(instance "), "an instance in a form that this script cannot read"
        self.names = re.findall(r"\(instance (\S+)", text)
        self.street_lamps = plan.read_lamps(SCENES / "town-streets.inc")
        self.floods = plan.read_lamps(SCENES / "town-floods.inc")
        self.rooms = plan.read_lamps(SCENES / "town-rooms.inc")
        self.streets = plan.find_streets(self.street_lamps)
        self.views = [[float(k) for k in m.split()] for m in re.findall(r"\(at ([^)]+)\)", (SCENES / "town-views.inc").read_text())]


def check(town):
    found = []
    for path, mesh in town.meshes.items():
        found += closed(path.stem, mesh)
    for n in set(town.names):
        if town.names.count(n) > plan.COPIES:
            found.append(f"{n} stands there {town.names.count(n)} times, and Ray would draw it as a plant")
    say = lambda s: f"{s.name} at {s.at[0]:g} {s.at[2]:g}"
    trees = town.ground.trees
    for i, s in enumerate(town.stands):
        b = s.box
        for t in town.stands[:i]:
            if plan.overlap(b, t.box):
                found.append(f"{say(s)} stands in {say(t)}")
        for street in town.streets:
            if plan.overlap(b, street.box()):
                found.append(f"{say(s)} stands on the street at {street.along} {street.middle}")
        for l in town.street_lamps:
            if b[0] < l.at[0] < b[2] and b[1] < l.at[2] < b[3]:
                found.append(f"{say(s)} stands over the lamp at {l.at[0]} {l.at[2]}")
        if np.any((trees[:, 0] > b[0]) & (trees[:, 0] < b[2]) & (trees[:, 2] > b[1]) & (trees[:, 2] < b[3])):
            found.append(f"{say(s)} stands on a tree")
        h = town.ground.under(b)
        if s.low > h.min() - .2:
            found.append(f"{say(s)} floats {s.low - h.min():.2f} m above the lowest ground")
        if s.name != "mast" and s.at[1] < h.max() + .1:
            found.append(f"{say(s)} has ground {h.max() - s.at[1]:.2f} m above its floor")
    for l in town.floods + town.rooms:
        size = .5 if l in town.floods else .1
        for s in town.stands:
            if s.box[0] - 1 < l.at[0] < s.box[2] + 1 and s.box[1] - 1 < l.at[2] < s.box[3] + 1:
                gap = reach(l.at, s.mesh, s.local(l.at))
                if gap < size + .02:
                    found.append(f"the lamp at {l.at} is {gap:.2f} m from {say(s)}")
    for l in town.rooms:
        if not any(s.box[0] < l.at[0] < s.box[2] and s.box[1] < l.at[2] < s.box[3] for s in town.stands):
            found.append(f"the lamp at {l.at} is in no building")
    for v in town.views:
        if v[1] < town.ground.at(v[0], v[2]) + 1.2:
            found.append(f"the view from {v} is too close to the ground")
        for s in town.stands:
            if s.box[0] - 1 < v[0] < s.box[2] + 1 and s.box[1] - 1 < v[2] < s.box[3] + 1 and reach(v, s.mesh, s.local(v)) < .3:
                found.append(f"the view from {v} is in a wall of {say(s)}")
    return found


def plant_faults(town):
    """Breaks one thing after the other. Returns the faults that went unseen."""
    missed = []

    def expect(what, words):
        seen = [f for f in check(town) if words in f]
        print(f"  {what}: {seen[0] if seen else 'NOT FOUND'}")
        if not seen:
            missed.append(what)

    path, mesh = next((p, m) for p, m in town.meshes.items() if p.stem == "cottage-a")
    f, n = mesh.f, mesh.n
    mesh.f, mesh.n = f[1:], n[1:]
    expect("a triangle left out", "one triangle only")
    mesh.f, mesh.n = f.copy(), n
    mesh.f[7] = mesh.f[7][::-1]
    expect("a triangle turned over", "twice in one direction")
    mesh.f, mesh.n = f[:, ::-1], -n[:, ::-1]
    expect("a mesh turned inside out", "face inward")
    mesh.f, mesh.n = f, n.copy()
    mesh.n[5] *= -1
    expect("a normal turned over", "point away")
    mesh.f, mesh.n = f, n

    k = next(i for i, s in enumerate(town.stands) if s.name.startswith("gabled"))
    old = town.stands[k]
    put = lambda x, y, z: town.stands.__setitem__(k, Stand(old.name, old.mesh, (x, y, z), old.turn))
    x, y, z = old.at
    other = next(s for s in town.stands if s is not old and s.name.startswith("villa"))
    put(other.at[0] + 4, other.at[1], other.at[2] + 4)
    expect("a house in another", "stands in")
    lamp = town.street_lamps[100].at
    put(lamp[0], lamp[1], lamp[2])
    expect("a house on a street", "on the street")
    expect("a house over a lamp", "over the lamp")
    tree = town.ground.trees[len(town.ground.trees) // 2]
    put(tree[0], tree[1] + 2, tree[2])
    expect("a house on a tree", "on a tree")
    put(x, y + 5, z)
    expect("a house lifted by 5 m", "floats")
    put(x, y - 1, z)
    expect("a house sunk by 1 m", "above its floor")
    town.stands[k] = old

    lamp = town.rooms[0]
    home = lamp.at
    wall = town.stands[0]
    lamp.at = tuple(wall.mesh.v[wall.mesh.f[0]].mean(0) @ wall.axes.T + wall.at + (0, .05, 0))
    expect("a lamp in a wall", "m from")
    lamp.at = (700., 300., -400.)
    expect("a lamp in the open", "in no building")
    lamp.at = home
    town.views[0][1] -= 74
    expect("a view from the ground", "too close to the ground")
    town.views[0][1] += 74
    eye = list(town.views[2])
    town.views[2][:] = [float(c) for c in wall.mesh.v[wall.mesh.f[0]].mean(0) @ wall.axes.T + wall.at]
    town.views[2][1] += .1
    expect("a view in a wall", "in a wall")
    town.views[2][:] = eye
    names = list(town.names)
    town.names += [names[0]] * plan.COPIES
    expect("a mesh with many copies", "as a plant")
    town.names[:] = names
    return missed


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--ground", type=Path, metavar="tool")
    parser.add_argument("--faults", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        town = Town(generate.read_ground(folder, args.ground))
    lamps = [l.at[1] - float(town.ground.at(l.at[0], l.at[2])) for l in town.street_lamps]
    print(f"{len(town.stands)} buildings of {len(town.meshes)} meshes with {sum(len(m.f) for m in town.meshes.values())} triangles, {len(town.rooms)} lamps in rooms, "
          f"{len(town.streets)} pieces of streets, street lamps {min(lamps):.2f} to {max(lamps):.2f} m above the ground")
    found = check(town)
    print("\n".join(found[:40]) or "No faults")
    if args.faults and not found:
        found = plant_faults(town)
        # And with all taken out again.
        found += check(town)
    sys.exit(bool(found))


if __name__ == "__main__":
    main()
