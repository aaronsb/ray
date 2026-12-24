#!/usr/bin/env python3
"""Checks the finished files of the town: the meshes and where they stand.

usage: check.py [--ground tool] [--faults]

- Every mesh is closed: each edge belongs to two triangles, which run along it
  in opposite directions. Every solid faces outward, and so do its normals, and
  no surface folds back on itself.
- Textures of masonry, plaster, roofs and paving are in meters, their courses
  are level from the floor up and meet at corners, and streets run on.
- Each window of the cathedral has a flat pane that ends in its walls, and a
  picture over it from 0 to 1, seen from inside.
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

import cathedral
import generate
import plan

SCENES = generate.SCENES


class Mesh:
    def __init__(self, path):
        rows, name, names = {"v": [], "vt": [], "vn": [], "f": []}, "", []
        for line in open(path):
            key, _, rest = line.partition(" ")
            if key in rows:
                rows[key].append(rest)
                if key == "f":
                    names.append(name)
            elif key == "usemtl":
                name = rest.strip()
        self.material = np.array(names)
        self.v = np.array([r.split() for r in rows["v"]], float)
        n = np.array([r.split() for r in rows["vn"]], float)
        t = np.array([r.split() for r in rows["vt"]], float)
        f = np.array([re.split(r"/| ", r.strip()) for r in rows["f"]], int) - 1
        self.f, self.uv, self.n = f[:, ::3], t[f[:, 1::3]], n[f[:, 2::3]]


JOINTS = "limestone-wall", "limestone-floor", "footing-wall", "plaster", "roof-tile", "slate", "cobbles"
PLAIN = "plaster-rib",  # a rib has no courses, and its texture follows the curve


def textured(name, mesh, at=(0, 0, 0), floors=(0.,)):
    """Textures with joints are in meters and level. at is the place of the mesh,
    and floors are the heights of the houses in a row."""
    found = []
    p, uv = mesh.v[mesh.f], mesh.uv
    joints = np.array([m.startswith(JOINTS) and m not in PLAIN for m in mesh.material])
    a, b, c, d = p[:, 1] - p[:, 0], p[:, 2] - p[:, 0], uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0]
    face = np.cross(a, b)
    size = np.linalg.norm(face, axis=1)
    # Rounding turns slivers. Plaster has no joints, so only flat walls count.
    longest = np.sqrt(np.max([(e * e).sum(1) for e in (a, b, b - a)], axis=0))
    n = face / np.maximum(1e-12, size)[:, None]
    smooth = np.array([m.startswith("plaster") for m in mesh.material]) & (np.abs(n).max(1) < .999)
    fair = joints & ~smooth & (size > .15 * longest)
    # What the texture does to the triangle: its two stretches, squared.
    g = np.stack([np.stack([(a * a).sum(1), (a * b).sum(1)], 1), np.stack([(a * b).sum(1), (b * b).sum(1)], 1)], 1)
    h = np.stack([np.stack([(c * c).sum(1), (c * d).sum(1)], 1), np.stack([(c * d).sum(1), (d * d).sum(1)], 1)], 1)
    m = np.linalg.solve(g[fair], h[fair])
    stretch = np.sqrt(np.maximum(0, np.sort(np.linalg.eigvals(m).real, axis=1)))
    # A wall that leans, a curve and a vault may stretch it a little.
    even = np.where(np.abs(n[fair]).max(1) > .999, .02, .35)
    bad = (np.abs(stretch - 1) > even[:, None]).any(1)
    if bad.any():
        found.append(f"{name}: a texture is not in meters on {bad.sum()} triangles")
    upright = joints & (np.abs(n[:, 1]) < 1e-3) & (size > 1e-3) & ~np.array([m.startswith(("roof-tile", "slate")) for m in mesh.material])
    ahead = (p[..., 1] - uv[..., 1])[upright]
    if (np.min([np.abs(ahead - y) for y in floors], axis=0) > .003).any():
        found.append(f"{name}: courses are not level, or do not start at the floor")
    # Around a foundation, joints meet at three of the four corners.
    base = np.nonzero(upright & (mesh.material == "footing-wall"))[0]
    ends = {(mesh.f[i, k], mesh.f[i, (k + 1) % 3]): (i, uv[i, k, 0], uv[i, (k + 1) % 3, 0]) for i in base for k in range(3)}
    meet = [abs(u0 - ends[q, p_][2]) < .003 and abs(u1 - ends[q, p_][1]) < .003 for (p_, q), (i, u0, u1) in ends.items()
            if p_ < q and (q, p_) in ends and abs(n[i] @ n[ends[q, p_][0]]) < .1]
    if meet.count(False) * 3 > meet.count(True):
        found.append(f"{name}: joints do not meet at {meet.count(False)} of {len(meet)} corners")
    flat = mesh.material == "cobbles"
    flat &= n[:, 1] > .8
    if (np.abs(uv[..., 0] - p[..., 0] - at[0])[flat] > .003).any() or (np.abs(uv[..., 1] + p[..., 2] + at[2])[flat] > .003).any():
        found.append(f"{name}: the texture of a street does not run on into the next piece")
    return found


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
    def __init__(self, ground, folder):
        self.ground = ground
        text = (folder / "town-built.inc").read_text()
        files = {m[1]: folder / m[2] for m in re.finditer(r'\(obj-mesh (\S+) "([^"]+)"\)', text)}
        self.meshes = {f: Mesh(f) for f in sorted(set(files.values()))}
        self.stands = [Stand(files[m[1]].stem, self.meshes[files[m[1]]], [float(k) for k in m[2].split()], float(m[3] or 0))
                       for m in re.finditer(r"\(instance (\S+) \(at ([^)]+)\)(?: \(rotate 0 (\S+) 0\))? file-materials\)", text)]
        for m in re.finditer(r"^; (house|floor) ([-0-9. ]+)$", (folder / "town-land.inc").read_text(), re.M):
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
        text = (folder / "town-glass.inc").read_text()
        self.glass = Mesh(folder / re.search(r'obj-mesh \S+ "([^"]+)"', text)[1])
        self.glass_at = [float(k) for m in re.finditer(r"\((?:at|rotate 0) ([^)]+)\)", text) for k in m[1].split()[:3]][:4]
        self.windows = {name: size for name, _, *size in cathedral.windows()}
        self.middle = np.array([0, 9., cathedral.Z0 - (cathedral.CROSS + cathedral.CHOIR) / 2])  # of the church
        self.tries = 12
        self.street_lamps = plan.read_lamps(SCENES / "town-streets.inc")
        self.floods = plan.read_lamps(SCENES / "town-floods.inc")
        self.rooms = plan.read_lamps(folder / "town-rooms.inc")
        self.streets = plan.find_streets(self.street_lamps)
        self.views = [[float(k) for k in m.split()] for name in ("town-views.inc", "town-glass-views.inc") for m in re.findall(r"\(at ([^)]+)\)", (folder / name).read_text())]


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
    first = {s.name: s for s in reversed(town.stands)}
    out = []
    for path, mesh in town.meshes.items():
        s = first[path.stem]
        out += closed(s.name, mesh) + textured(s.name, mesh, s.at, [0., *(p[4] for p in s.parts)])
    return out


def inside(mesh, points):
    """Whether places lie in a solid of a mesh: how often a ray leaves one more
    than it enters."""
    way = np.array([.8138, .3527, .4619])
    way /= np.linalg.norm(way)
    a = np.cross(way, (0, 1, 0))
    a /= np.linalg.norm(a)
    flat = np.stack([a, np.cross(a, way)], 1)
    v, deep = mesh.v @ flat, mesh.v @ way
    p, q, r = (v[mesh.f[:, k]] for k in range(3))
    low, high = np.minimum(np.minimum(p, q), r), np.maximum(np.maximum(p, q), r)
    side = lambda a, b, c: (b[..., 0] - a[..., 0]) * (c[..., 1] - a[..., 1]) - (b[..., 1] - a[..., 1]) * (c[..., 0] - a[..., 0])
    out = []
    for point in points:
        x = point @ flat
        k = np.nonzero((low <= x).all(1) & (high >= x).all(1))[0]
        whole = side(p[k], q[k], r[k])
        with np.errstate(divide="ignore", invalid="ignore"):
            s, t = side(x[None], q[k], r[k]) / whole, side(p[k], x[None], r[k]) / whole
        hit = (s >= 0) & (t >= 0) & (s + t <= 1)
        z = s * deep[mesh.f[k, 0]] + t * deep[mesh.f[k, 1]] + (1 - s - t) * deep[mesh.f[k, 2]]
        out.append(np.sum(np.sign(whole)[hit & (z > point @ way)]) != 0)
    return np.array(out)


def check_glass(town):
    """Each window of the cathedral has a pane that ends in its walls, with one
    picture over it, seen from inside."""
    found, glass = [], town.glass
    church = next(s for s in town.stands if s.name == "cathedral")
    if not np.allclose(church.at, town.glass_at[:3]) or church.turn != town.glass_at[3]:
        found.append("the glass is not where the cathedral is")
    names = sorted(set(glass.material))
    if len(names) != len(town.windows) or set(names) != set(town.windows):
        found.append(f"{len(names)} panes for {len(town.windows)} windows")
    for name in names:
        mine = glass.material == name
        p, uv = glass.v[glass.f[mine]], glass.uv[mine]
        n = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
        a, b = uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0]
        flat = p.reshape(-1, 3)
        facing = n.sum(0) / np.linalg.norm(n.sum(0))
        if np.ptp(flat @ facing) > .002:
            found.append(f"{name} is not flat")
        if (n @ (town.middle - flat.mean(0)) <= 0).any() or (a[:, 0] * b[:, 1] - a[:, 1] * b[:, 0] <= 0).any():
            found.append(f"the picture of {name} is not seen from inside")
        wide, high = town.windows.get(name, (1, 1))
        # The picture ends where the opening does, a few centimeters before the pane.
        rim = np.ptp(flat @ np.cross((0, 1, 0), facing)) / wide - 1, np.ptp(flat[:, 1]) / high - 1
        low, top = uv.reshape(-1, 2).min(0), uv.reshape(-1, 2).max(0)
        if not all(0 < r < .1 for r in rim) or abs(low[0] + rim[0] / 2) > .002 or abs(top[0] - 1 - rim[0] / 2) > .002 or not -.05 < low[1] <= 0 or not 1 <= top[1] < 1.05:
            found.append(f"the picture of {name} does not fill its window of {wide:.2f} x {high:.2f} m")
        edges = {}
        for t in glass.f[mine]:
            for i, j in zip(t, np.roll(t, -1)):
                edges[i, j] = 1
        rim = np.array([(glass.v[i] * (1 - s) + glass.v[j] * s) for i, j in edges if (j, i) not in edges for s in (.01, .5)])
        if town.tries and not inside(church.mesh, rim[:: max(1, len(rim) // town.tries)]).all():
            found.append(f"{name} leaves a gap to its wall")
    return found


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


ALL = (check_meshes, check_glass, check_copies, check_streets, check_places, check_lamps, check_views)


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
    keep = mesh.uv, mesh.material
    mesh.f, mesh.n, mesh.uv, mesh.material = f[1:], n[1:], keep[0][1:], keep[1][1:]
    expect("a triangle left out", "one triangle only")
    mesh.uv, mesh.material = keep
    mesh.f, mesh.n = f.copy(), n
    mesh.f[7] = mesh.f[7][::-1]
    expect("a triangle turned over", "twice in one direction")
    mesh.f, mesh.n = f[:, ::-1], -n[:, ::-1]
    expect("a mesh turned inside out", "face inward")
    mesh.f, mesh.n = f, n.copy()
    mesh.n[5] *= -1
    expect("a normal turned over", "point away")
    mesh.f, mesh.n, v = f, n, mesh.v
    uv = mesh.uv
    wall = int(np.nonzero(mesh.material == "plaster-white")[0][0])
    mesh.uv = uv.copy()
    mesh.uv[wall] *= 1.1
    expect("a texture a tenth too large", "not in meters")
    mesh.uv = uv + np.where(mesh.material == "footing-wall", .1 * (mesh.n[:, 0, 0] > .9), 0)[:, None, None] * (1, 0)
    expect("one wall 10 cm to the side", "joints do not meet")
    mesh.uv = uv + (0, .05)
    expect("courses 5 cm too high", "not level")
    mesh.uv = uv
    # Pull a corner across the edge to the next triangle, if both are level.
    face = np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]])
    a, b, c = next(t for t, n1 in zip(f, face) for u, n2 in zip(f, face) if t[1] in u and t[2] in u and t[0] not in u and n1 @ n2 > .999 * np.linalg.norm(n1) * np.linalg.norm(n2) > 0)
    mesh.v = v.copy()
    mesh.v[a] = 1.2 * (v[b] + v[c]) / 2 - .2 * v[a]
    expect("a corner pulled across its triangle", "folds back")
    mesh.v = v
    path, mesh = next((p, m) for p, m in town_meshes.items() if p.stem == "streets-3")
    town.meshes = {path: mesh}
    uv, mesh.uv = mesh.uv, mesh.uv + (.05, 0)
    expect("a street 5 cm beside the last", "run on")
    mesh.uv = uv
    town.meshes = town_meshes

    part, glass = check_glass, town.glass
    rose, v, uv = glass.material == "glass-rose-west", glass.v, glass.uv
    corners = np.unique(glass.f[rose])
    glass.v = v.copy()
    glass.v[corners] = v[corners].mean(0) + .9 * (v[corners] - v[corners].mean(0))
    expect("a rose 37 cm too small", "leaves a gap")
    tries, town.tries = town.tries, 0  # the others need no rays
    glass.v = v.copy()
    glass.v[corners[0], 2] += .1
    expect("a bent pane", "not flat")
    glass.v, glass.uv = v, uv * (-1, 1) + (1, 0)
    expect("pictures the wrong way round", "not seen from inside")
    glass.uv = uv * 1.1
    expect("pictures a tenth too small", "does not fill")
    glass.uv = uv
    keep, glass.material = glass.material, np.where(rose, "glass-high-south-1", glass.material)
    expect("a window without a pane", "74 panes for 75")
    glass.material, town.tries = keep, tries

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
    for k, name in ((0, "of the town"), (-1, "of the glass")):
        height, town.views[k][1] = town.views[k][1], town.views[k][1] - 74
        expect(f"a view {name} from below the ground", "too close to the ground")
        town.views[k][1] = height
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
    parser.add_argument("--town", type=Path, metavar="folder", default=SCENES / "models" / "town", help="what generate.py wrote")
    parser.add_argument("--faults", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        town = Town(generate.read_ground(folder, args.ground), args.town)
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
