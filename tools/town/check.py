#!/usr/bin/env python3
"""Checks the finished files of the town: the meshes and where they stand.

usage: check.py [--ground tool] [--faults]

- Every mesh is closed: each edge belongs to two triangles, which run along it
  in opposite directions. Every solid faces outward, and so do its normals, and
  no surface folds back on itself.
- No building stands on a street, over a lamp, on a tree or in another building.
- Paving lies on the ground, and each street lamp hangs at a post.
- Every foundation reaches the lowest ground below it, and no ground comes
  through a floor, in each house of a row. No grass grows in a hall.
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
    # Two triangles at an edge that lie on each other, back to back.
    order, other = np.argsort(code), np.argsort(back)
    if len(once) == len(code) and not len(alone):
        unit = face / np.maximum(1e-12, long)[:, None]
        i, j = order // 3, other // 3
        folded = (np.sum(unit[i] * unit[j], 1) < -.9999) & fair[i] & fair[j]
        if folded.any():
            found.append(f"{name}: {folded.sum() // 2} edges where a surface folds back on itself")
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
        self.box = lo[0], lo[2], hi[0], hi[2]
        self.parts = []  # houses of a row: lowest x and z, highest x and z, floor, and foot of the foundation, all from its place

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
        for m in re.finditer(r"^; (house|floor) ([-0-9. ]+)$", (SCENES / "town-land.inc").read_text(), re.M):
            p = [float(k) for k in m[2].split()]
            home = [s for s in houses(self) if s.box[0] < (p[0] + p[2]) / 2 < s.box[2] and s.box[1] < (p[1] + p[3]) / 2 < s.box[3]]
            assert len(home) == 1, f"{len(home)} buildings around {m[0].strip()}"
            v = home[0].mesh.v @ home[0].axes.T + home[0].at
            v = v[(v[:, 0] > p[0] - .01) & (v[:, 0] < p[2] + .01) & (v[:, 2] > p[1] - .01) & (v[:, 2] < p[3] + .01), 1]
            x, y, z = home[0].at
            home[0].parts.append((p[0] - x, p[1] - z, p[2] - x, p[3] - z, p[4] - y, v.min() - y))
        assert all(s.parts for s in self.stands if not s.name.startswith("streets")), "a building that town-land.inc leaves out"
        assert len(self.stands) == text.count("(instance "), "an instance in a form that this script cannot read"
        self.names = re.findall(r"\(instance (\S+)", text)
        self.street_lamps = plan.read_lamps(SCENES / "town-streets.inc")
        self.floods = plan.read_lamps(SCENES / "town-floods.inc")
        self.rooms = plan.read_lamps(SCENES / "town-rooms.inc")
        self.streets = plan.find_streets(self.street_lamps)
        self.views = [[float(k) for k in m.split()] for m in re.findall(r"\(at ([^)]+)\)", (SCENES / "town-views.inc").read_text())]


OPEN = "mast", "square-lamp", "uplight"  # posts without a floor


def say(s):
    return f"{s.name} at {s.at[0]:g} {s.at[2]:g}"


def spot(p):
    return " ".join(f"{k:.1f}" for k in p)


def paving(town):
    return [s for s in town.stands if s.name.startswith("streets")]


def houses(town):
    return [s for s in town.stands if not s.name.startswith("streets")]


def beside(s, p):
    return s.box[0] - 1 < p[0] < s.box[2] + 1 and s.box[1] - 1 < p[2] < s.box[3] + 1


def check_meshes(town):
    return [f for path, mesh in town.meshes.items() for f in closed(path.stem, mesh)]


def check_copies(town):
    return [f"{n} stands there {town.names.count(n)} times, and Ray would draw it as a plant" for n in sorted(set(town.names)) if town.names.count(n) > plan.COPIES]


def check_streets(town):
    found = []
    for s in paving(town):
        v = s.mesh.v @ s.axes.T + s.at
        a, b, c = (v[s.mesh.f[:, k]] for k in range(3))
        face = np.cross(b - a, c - a)
        p = ((a + b + c) / 3)[(face[:, 1] > 1.) & (face[:, 1] > .8 * np.linalg.norm(face, axis=1))]
        over = p[:, 1] - town.ground.at(p[:, 0], p[:, 2])
        if over.max() > .5:
            found.append(f"{say(s)} lies {over.max():.2f} m above the ground")
        if (over < 0).mean() > .01:
            found.append(f"{say(s)} has ground above {100 * (over < 0).mean():.0f} percent of its paving")
    for l in town.street_lamps:
        gap = min((reach(l.at, s.mesh, s.local(l.at)) for s in paving(town) if beside(s, l.at)), default=9.)
        if not .15 < gap < .25:
            found.append(f"the street lamp at {spot(l.at)} is {gap:.2f} m from its post")
    return found


def check_places(town):
    found, trees, stands = [], town.ground.trees, houses(town)
    for i, s in enumerate(stands):
        b = s.box
        for t in stands[:i]:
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
        x, y, z = s.at
        for p in s.parts:
            area, floor, foot = (p[0] + x, p[1] + z, p[2] + x, p[3] + z), p[4] + y, p[5] + y
            h = town.ground.under(area)
            if foot > h.min() - .2:
                found.append(f"{say(s)} floats {foot - h.min():.2f} m above the lowest ground")
            if s.name not in OPEN and floor < h.max() + .1:
                found.append(f"{say(s)} has ground {h.max() - floor:.2f} m above its floor")
            if s.name in plan.HALLS and floor < town.ground.grass(area):
                found.append(f"{say(s)} has a plant that grows {town.ground.grass(area) - floor:.2f} m through its floor")
    return found


def check_lamps(town):
    found, stands = [], houses(town)
    for l in town.floods + town.rooms:
        size = float(re.search(r"\(r ([0-9.]+)\)", l.line)[1])
        for s in stands:
            if beside(s, l.at):
                gap = reach(l.at, s.mesh, s.local(l.at))
                if gap < size + .02:
                    found.append(f"the lamp at {spot(l.at)} is {gap:.2f} m from {say(s)}")
    for l in town.rooms:
        if not any(s.box[0] < l.at[0] < s.box[2] and s.box[1] < l.at[2] < s.box[3] for s in stands):
            found.append(f"the lamp at {spot(l.at)} is in no building")
    return found


def check_views(town):
    found = []
    for v in town.views:
        if v[1] < town.ground.at(v[0], v[2]) + 1.2:
            found.append(f"the view from {spot(v)} is too close to the ground")
        for s in town.stands:
            if beside(s, v) and reach(v, s.mesh, s.local(v)) < .3:
                found.append(f"the view from {spot(v)} is in a wall of {say(s)}")
    return found


ALL = (check_meshes, check_copies, check_streets, check_places, check_lamps, check_views)


def plant_faults(town):
    """Breaks one thing after the other. Returns the faults that went unseen."""
    missed = []

    def expect(what, words):
        seen = [f for f in part(town) if words in f]
        print(f"  {what}: {seen[0] if seen else 'NOT FOUND'}")
        if not seen:
            missed.append(what)

    town_meshes = town.meshes
    part = check_meshes
    path, mesh = next((p, m) for p, m in town.meshes.items() if p.stem == "cottage-a")
    town.meshes = {path: mesh}  # the others passed already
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
    mesh.f, mesh.n, v = f, n, mesh.v
    # Pull a corner across the edge to the next triangle, if both are level.
    face = np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]])
    a, b, c = next(t for t, n1 in zip(f, face) for u, n2 in zip(f, face) if t[1] in u and t[2] in u and t[0] not in u and n1 @ n2 > .999 * np.linalg.norm(n1) * np.linalg.norm(n2) > 0)
    mesh.v = v.copy()
    mesh.v[a] = 1.2 * (v[b] + v[c]) / 2 - .2 * v[a]
    expect("a corner pulled across its triangle", "folds back")
    mesh.v = v
    town.meshes = town_meshes

    part = check_places
    k = next(i for i, s in enumerate(town.stands) if s.name.startswith("gabled"))
    old = town.stands[k]

    def put(x, y, z, k=k):
        new = Stand(town.stands[k].name, town.stands[k].mesh, (x, y, z), town.stands[k].turn)
        new.parts, town.stands[k] = town.stands[k].parts, new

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
    row = next(i for i, s in enumerate(town.stands) if s.name == "terrace-4")
    parts = town.stands[row].parts
    town.stands[row].parts = parts[:-1] + [(*parts[-1][:4], parts[-1][4] - 1.5, parts[-1][5])]
    expect("one house of a row sunk by 1.5 m", "above its floor")
    town.stands[row].parts = parts
    hall = next(i for i, s in enumerate(town.stands) if s.name == "cathedral")
    church = town.stands[hall]
    put(*(church.at - (0, .5, 0)), hall)
    expect("grass in the cathedral", "through its floor")
    town.stands[hall] = church

    part = check_streets
    k = next(i for i, s in enumerate(town.stands) if s.name.startswith("streets"))
    old = town.stands[k]
    town.stands[k] = Stand(old.name, old.mesh, old.at + (0, 1, 0), 0)
    expect("a street lifted by 1 m", "above the ground")
    expect("a post that misses its lamp", "from its post")
    town.stands[k] = Stand(old.name, old.mesh, old.at - (0, .3, 0), 0)
    expect("a street sunk by 30 cm", "has ground above")
    town.stands[k] = old

    part = check_lamps
    lamp = town.rooms[0]
    home = lamp.at
    wall = town.stands[0]
    lamp.at = tuple(wall.mesh.v[wall.mesh.f[0]].mean(0) @ wall.axes.T + wall.at + (0, .05, 0))
    expect("a lamp in a wall", "m from")
    lamp.at = (700., 300., -400.)
    expect("a lamp in the open", "in no building")
    lamp.at = home
    part = check_views
    town.views[0][1] -= 74
    expect("a view from the ground", "too close to the ground")
    town.views[0][1] += 74
    eye = list(town.views[2])
    town.views[2][:] = [float(c) for c in wall.mesh.v[wall.mesh.f[0]].mean(0) @ wall.axes.T + wall.at]
    town.views[2][1] += .1
    expect("a view in a wall", "in a wall")
    town.views[2][:] = eye
    part = check_copies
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
    print(f"{len(houses(town))} buildings and {len(paving(town))} pieces of paving, of {len(town.meshes)} meshes with {sum(len(m.f) for m in town.meshes.values())} triangles, {len(town.rooms)} lamps in rooms, "
          f"{len(town.streets)} pieces of streets, street lamps {min(lamps):.2f} to {max(lamps):.2f} m above the ground")
    found = [f for part in ALL for f in part(town)]
    print("\n".join(found[:40]) or "No faults")
    if args.faults and not found:
        found = plant_faults(town)
        # And with all taken out again.
        found += [f for part in ALL for f in part(town)]
        print(f"{len(found)} faults missed or left behind")
    sys.exit(bool(found))


if __name__ == "__main__":
    main()
